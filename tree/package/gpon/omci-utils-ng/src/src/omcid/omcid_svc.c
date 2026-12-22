/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_svc.h"
#include "omcid_place.h"
#include "omcid_present.h"
#include "omcid_overlay.h"
#include "omcid.h"
#include "omcid_rbjson.h"
#include "omcid_oltreq.h"
#include "omcid_untag.h"
#include "omcid_pm.h"      /* the bridge-port totals */
#include "omcid_mcc.h"     /* the channels the multicast core holds */
#include "omcid_persona.h" /* the classes that state a service (the trigger) */
#include "omcid_tv.h"      /*... the TV channels among its groups (omcid_tv_channels) */
#include "omcid_qos.h"
#include "omcid_alu.h"
#include "../common/omng_status.h"
#include "sysglue/omcid_rb.h"
#include <stdio.h>
#include <string.h>
#if defined(__mips__)
#include "slog/slog.h"
#include <syslog.h>
#include <unistd.h>
#endif

#define SVC_QUIET_MS 1000u
#define SVC_READS_MS 10000u
#define SVC_MC_READ_MS 10000u
#define SVC_MC_WRITE_MS 60000u
#define SVC_MC_SEEN_FRAMES 1000u
#define SVC_MC_MAX OMCID_PL_SVC_MAX   /* one entry per service the map can hold */
struct svc_mc_ev {
	bool used, based, ok, seen;
	u16 me47;
	u64 base_good, base_disc, fwd, arr;
	u64 wfwd, warr;          /* what the last written document showed */
	u32 since_s, checked_s;
};
static struct svc_mc_ev g_mc[SVC_MC_MAX];
static bool g_mc_has_gen, g_mc_read;
static u32 g_mc_gen, g_mc_last_read, g_mc_last_write;
static u32 g_mc_wchan;   /* the channels the last written document showed */
struct svc_un_ev {
	bool used, based, ok, seen;
	u16 me47;
	u64 base_rx, base_tx, rx, tx;
	u64 wrx, wtx;            /* what the last written document showed */
	u32 since_s, checked_s;
};
static struct svc_un_ev g_un[SVC_MC_MAX];
static bool g_un_has_gen, g_un_read;
static u32 g_un_gen, g_un_last_read, g_un_last_write;

static struct omcid_intent g_intent;   /* the intent in force (the last omcid_svc_intent_set) */
static u32 g_frames, g_seen;            /* the OLT's frames msg_handle counted / the count the tick last saw */
static u32 g_writes, g_wseen;           /* ... its writes to a placement class (and MIB resets), the same way */
static u32 g_write_since;               /* the tick that last saw one */
static u32 g_quiet_since;
static bool g_dirty;                    /* a write to a placement class (or a MIB rebuild) since the last compile */
static bool g_has_gen;
static u32 g_gen;
static bool g_started;                  /* the start's intent_set has run (a later one is a reload) */
static u32 g_check_since_s;             /* the CLOCK_MONOTONIC second the service-level check was armed (0 = never) */
enum { SVC_ARM_NONE, SVC_ARM_START, SVC_ARM_REREG, SVC_ARM_ROUTER };
static u8 g_check_by;
static const char *g_doc = OMCID_SVC_DOC;
/* the document's header: the writer's pid (the daemon sets it; 0 = unknown: null) and updated_s, the
 * CLOCK_MONOTONIC second of the compile that made the map (omcid_oltreq_mono: the daemon's mono_s hook) — so a reader has the
 * map's AGE (`omng agent get doc:service_map` answers age_s) without the u32 compiled_ms, which wraps at 49.7 days */
static u32 g_pid, g_updated_s;
void omcid_svc_set_pid(u32 pid) { g_pid = pid; }

static bool placement_class(u16 cls)
{
	static const u16 c[] = { 11, 45, 47, 78, 79, 82, 84, 130, 134, 171, 256, 262, 266, 268, 277, 278, 280, 281, 309, 310,
				 329, 65282, 65531 };
	for (u32 i = 0; i < ARRAY_LEN(c); i++)
		if (c[i] == cls)
			return true;
	return omcid_persona_service_class(cls);   /* a class the model in force states a service in */
}


/* ---- the document ---- */
/* a local setting's state: why (plain words) and carried (yes / no / unknown; null when not in force) */
static void local_st_json(const struct omcid_rb_ops *rb, const struct omcid_pl_local *st)
{
	static const char *const cw[3] = { "no", "yes", "unknown" };
	omcid_rb_kstr(rb, "why", st->why);
	if (st->why[0] && st->reason)
		rb->str(rb->u, "reason", st->reason);   /* the state as a code (omcid_place.h OMCID_PL_R_*) */
	else
		rb->null(rb->u, "reason");
	if (st->carried >= 0 && st->carried <= 2)
		rb->str(rb->u, "carried", cw[st->carried]);
	else
		rb->null(rb->u, "carried");
}

static void vid_json(const struct omcid_rb_ops *rb, const char *name, s32 v)
{
	if (v == OMCID_PL_VID_UNTAGGED)
		rb->str(rb->u, name, "untagged");
	else if (v == OMCID_PL_VID_ANY)
		rb->str(rb->u, name, "any");
	else if (v < 0)
		rb->null(rb->u, name);
	else
		rb->u32(rb->u, name, (u32)v);
}

static void ety_json(const struct omcid_rb_ops *rb, u8 ety)
{
	static const char *const nm[6] = { NULL, "ipv4", "pppoe", "arp", "ipv6", "eapol" };
	char b[12];
	if (ety >= 1 && ety < 6) {
		rb->str(rb->u, "ethertype", nm[ety]);
		return;
	}
	snprintf(b, sizeof b, "code %u", (unsigned)ety);
	rb->str(rb->u, "ethertype", b);
}

/* a service's plan — the UNI-side point the OLT bound its bridge to, its operator VLANs, the pairs the OLT's
 * own rows at the router point give it */
static void plan_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	rb->table_open(rb->u, "plan");
	if (s->plan.has_point) {
		rb->table_open(rb->u, "point");
		rb->u32(rb->u, "class", s->plan.point_cls);
		rb->u32(rb->u, "inst", s->plan.point_inst);
		rb->boolean(rb->u, "present", s->plan.point_present);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "point");
	}
	/* the operator VIDs its ANI port's filter admits ([] with any: it takes every VID; [] alone: none, or not read) */
	rb->boolean(rb->u, "any", s->plan.any);
	rb->array_open(rb->u, "vids");
	for (u8 k = 0; !s->plan.any && k < s->plan.nvids; k++)
		rb->u32(rb->u, NULL, s->plan.vids[k]);
	rb->array_close(rb->u);
	rb->array_open(rb->u, "olt");
	for (u8 k = 0; k < s->plan.nolt; k++) {
		rb->table_open(rb->u, NULL);
		vid_json(rb, "router_vid", s->plan.olt[k].router_vid);
		vid_json(rb, "olt_vid", s->plan.olt[k].olt_vid);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->table_close(rb->u);
}

/* what the router sends for a delivered service (null: not delivered); vid null: a downstream-only service that reaches the
 * router on several VLANs (its pairs say each) */
static void router_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	if (s->r_vid == OMCID_PL_VID_NULL) {
		rb->null(rb->u, "router");
		return;
	}
	rb->table_open(rb->u, "router");
	vid_json(rb, "vid", s->r_vid);
	if (s->r_pcp >= 0)
		rb->u32(rb->u, "pcp", (u32)s->r_pcp);
	else
		rb->null(rb->u, "pcp");
	rb->table_close(rb->u);
}

static void delivery_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	rb->table_open(rb->u, "delivery");
	if (s->d_choice)
		rb->str(rb->u, "choice", s->d_choice);
	else
		rb->null(rb->u, "choice");
	rb->str(rb->u, "by", s->d_by ? s->d_by : "engine");
	if (s->d_olt_vid >= 0)
		rb->u32(rb->u, "olt_vid", (u32)s->d_olt_vid);
	else
		rb->null(rb->u, "olt_vid");
	if (s->d_outer)
		rb->u32(rb->u, "outer", s->d_outer);
	else
		rb->null(rb->u, "outer");
	rb->table_close(rb->u);
}

static void gap_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	if (!s->gap.has) {
		rb->null(rb->u, "pbit_gap");
		return;
	}
	rb->table_open(rb->u, "pbit_gap");
	rb->u32(rb->u, "pbit", s->gap.pbit);
	rb->array_open(rb->u, "slots");
	for (u8 b = 0; b < 8; b++)
		if (s->gap.slots & (1u << b))
			rb->u32(rb->u, NULL, b);
	rb->array_close(rb->u);
	if (s->gap.to_pbit >= 0)
		rb->u32(rb->u, "to_pbit", (u32)s->gap.to_pbit);
	else
		rb->null(rb->u, "to_pbit");
	vid_json(rb, "router_vid", s->gap.router_vid);
	rb->boolean(rb->u, "router_own", s->gap.router_own);
	rb->boolean(rb->u, "unmarked", s->gap.unmarked);
	rb->table_close(rb->u);
}

/* the IP host the OLT ends one of the service's VLANs at, and what the router needs for it (null: none) */
static void host_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	char mac[18];
	if (!s->host.has) {
		rb->null(rb->u, "ip_host");
		return;
	}
	rb->table_open(rb->u, "ip_host");
	rb->u32(rb->u, "port", s->host.port);
	rb->u32(rb->u, "class", s->host.cls);
	rb->u32(rb->u, "inst", s->host.inst);
	if (s->host.vid)
		rb->u32(rb->u, "vid", s->host.vid);
	else
		rb->null(rb->u, "vid");
	rb->boolean(rb->u, "passed", s->host.passed);
	if (s->host.kept)
		rb->str(rb->u, "kept", s->host.kept);
	else
		rb->null(rb->u, "kept");
	if (s->host.address)
		rb->str(rb->u, "address", s->host.address);
	else
		rb->null(rb->u, "address");
	rb->boolean(rb->u, "sip", s->host.sip);
	if (s->host.has_mac) {
		snprintf(mac, sizeof mac, "%02x:%02x:%02x:%02x:%02x:%02x", s->host.mac[0], s->host.mac[1], s->host.mac[2],
			 s->host.mac[3], s->host.mac[4], s->host.mac[5]);
		rb->str(rb->u, "mac", mac);
	} else {
		rb->null(rb->u, "mac");
	}
	rb->table_close(rb->u);
}

/* the router's untagged frames — the rule in force and whose it is (reported: the module never chooses one) */
static void untagged_json(const struct omcid_rb_ops *rb, const struct omcid_pl_map *m)
{
	static const char *const src[3] = { "none", "olt", "owner" };
	const struct omcid_pl_untag *u = &m->ut;
	if (!m->compiled) {
		rb->null(rb->u, "untagged");
		return;
	}
	rb->table_open(rb->u, "untagged");
	rb->str(rb->u, "source", u->source <= OMCID_PL_UT_OWNER ? src[u->source] : "none");
	vid_json(rb, "olt_vid", u->vid);
	if (u->pcp >= 0)
		rb->u32(rb->u, "pcp", (u32)u->pcp);
	else
		rb->null(rb->u, "pcp");
	omcid_rb_kstr(rb, "why", u->why);
	rb->table_close(rb->u);
}

static void check_json(const struct omcid_rb_ops *rb, const struct omcid_pl_map *m)
{
	static const char *const cs[6] = { "off", "watching", "answered", "unanswered", "no_request", "unavailable" };
	static const char *const pr[3] = { NULL, "dhcp", "pppoe" };
	static const char *const by[4] = { NULL, "start", "reregistration", "router_setting" };
	const struct omcid_ut_state *t = omcid_ut_state();
	if (!m->compiled) {
		rb->null(rb->u, "service_check");
		return;
	}
	rb->table_open(rb->u, "service_check");
	rb->str(rb->u, "state", t->check <= OMCID_UT_C_UNAVAILABLE ? cs[t->check] : "off");
	if (t->check_proto >= 1 && t->check_proto <= 2)
		rb->str(rb->u, "proto", pr[t->check_proto]);
	else
		rb->null(rb->u, "proto");
	if (t->check == OMCID_UT_C_ANSWERED)
		vid_json(rb, "vid", t->check_vid);
	else
		rb->null(rb->u, "vid");
	rb->u32(rb->u, "requests", t->check_requests);
	rb->u32(rb->u, "answers", t->check_answers);
	if (t->check != OMCID_UT_C_OFF && g_check_since_s)
		rb->u32(rb->u, "since_s", g_check_since_s);
	else
		rb->null(rb->u, "since_s");
	if (t->check != OMCID_UT_C_OFF && g_check_by > SVC_ARM_NONE && g_check_by <= SVC_ARM_ROUTER)
		rb->str(rb->u, "armed_by", by[g_check_by]);
	else
		rb->null(rb->u, "armed_by");
	rb->boolean(rb->u, "watch_on", omcid_ut_exc_on());
	if (t->check_reason == OMCID_UT_REASON_OBSERVER)
		rb->str(rb->u, "reason", "observer_unavailable");
	else
		rb->null(rb->u, "reason");
	rb->table_close(rb->u);
}

/* a multicast service's subscriber and profile (null for any other role) */
static void igmp_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	const struct omcid_pl_igmp *g = &s->igmp;
	if (!s->mc) {
		rb->null(rb->u, "igmp");
		return;
	}
	rb->table_open(rb->u, "igmp");
	if (g->has_sub)
		rb->u32(rb->u, "subscriber", g->sub);
	else
		rb->null(rb->u, "subscriber");
	if (g->has_prof) {
		rb->table_open(rb->u, "profile");
		rb->u32(rb->u, "class", g->prof_cls);
		rb->u32(rb->u, "inst", g->prof_inst);
		rb->table_close(rb->u);
		rb->u32(rb->u, "version", g->version);
		rb->u32(rb->u, "us_ctrl", g->us_ctrl);
		rb->u32(rb->u, "ds_ctrl", g->ds_ctrl);
	} else {
		rb->null(rb->u, "profile");
		rb->null(rb->u, "version");
		rb->null(rb->u, "us_ctrl");
		rb->null(rb->u, "ds_ctrl");
	}
	rb->u32(rb->u, "groups", g->groups);
	if (g->has_prof && g->alu) {
		rb->table_open(rb->u, "by");
		if (g->alu & OMCID_ALU_US) {
			rb->table_open(rb->u, "us");
			rb->u32(rb->u, "class", 65297);
			rb->u32(rb->u, "inst", g->alu_us);
			rb->table_close(rb->u);
		}
		if (g->alu & OMCID_ALU_DS) {
			rb->table_open(rb->u, "ds");
			rb->u32(rb->u, "class", 65305);
			rb->u32(rb->u, "inst", g->alu_ds);
			rb->table_close(rb->u);
		}
		rb->table_close(rb->u);
	}
	rb->table_close(rb->u);
}

/* the router's channels the multicast core holds now (joined, not aged out), over its LAN ports.
 * only its TV CHANNELS (omcid_tv_not_tv: not link-local, not a protocol's group, inside the
 * OLT's channel list when it gave one) — the router's own ff02::2 / ff02::16 / SSDP joins were counted, and mc.tv warned "the
 * module holds 6 channels for the router, yet none passes" before any channel was asked for */
static struct mib *g_mc_mib;   /* the MIB the last init / tick saw (the document is written from a tick or a ubus call) */
static u32 mc_channels(void)
{
	return omcid_tv_channels(g_mc_mib);
}

static struct svc_mc_ev *mc_ev_find(u16 me47)
{
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		if (g_mc[i].used && g_mc[i].me47 == me47)
			return &g_mc[i];
	return NULL;
}

/* a service `traffic` counts: multicast, on a bridge port (an `mc:` service has none; an RF one is not multicast) */
static bool mc_counted(const struct omcid_pl_svc *s)
{
	return s->mc && !s->unbridged && !s->video;
}

/* a service `traffic` counts on its GEM ports — unicast, placed nowhere (absent_uni, not delivered), with GEM ports */
static bool un_counted(const struct omcid_pl_svc *s)
{
	return !s->mc && !s->video && !s->unbridged && s->absent_uni && s->ngem > 0 && s->role && !strcmp(s->role, "unicast") &&
	       s->delivered && !strcmp(s->delivered, "no");
}

static struct svc_un_ev *un_ev_find(u16 me47)
{
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		if (g_un[i].used && g_un[i].me47 == me47)
			return &g_un[i];
	return NULL;
}

/* `traffic` of a service placed nowhere — the frames on its GEM ports (forwarded / channels: null, a multicast count) */
static void un_traffic_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	const struct svc_un_ev *e = (g_un_has_gen && g_un_gen == omcid_place_map()->mib_gen) ? un_ev_find(s->me47) : NULL;
	rb->table_open(rb->u, "traffic");
	rb->str(rb->u, "state", (e && e->seen) ? "seen" : (e && e->ok) ? "not_seen" : "unknown");
	if (e && e->ok)
		rb->null(rb->u, "reason");
	else
		rb->str(rb->u, "reason", e ? "read_failed" : "not_read");
	rb->null(rb->u, "forwarded");
	if (e && e->based) {
		rb->u64(rb->u, "arrived", e->rx);
		rb->u64(rb->u, "sent", e->tx);
		rb->u32(rb->u, "since_s", e->since_s);
		rb->u32(rb->u, "checked_s", e->checked_s);
	} else {
		rb->null(rb->u, "arrived");
		rb->null(rb->u, "sent");
		rb->null(rb->u, "since_s");
		rb->null(rb->u, "checked_s");
	}
	rb->null(rb->u, "channels");
	rb->table_close(rb->u);
}

/* `traffic`: a multicast service's frames toward the router and a unicast service's placed
 * nowhere, on its GEM ports; null otherwise */
static void traffic_json(const struct omcid_rb_ops *rb, const struct omcid_pl_svc *s)
{
	const struct svc_mc_ev *e = (mc_counted(s) && g_mc_has_gen && g_mc_gen == omcid_place_map()->mib_gen) ? mc_ev_find(s->me47)
										     : NULL;   /* (an older generation's: not this map's) */
	if (un_counted(s)) {
		un_traffic_json(rb, s);
		return;
	}
	if (!s->mc) {
		rb->null(rb->u, "traffic");
		return;
	}
	rb->table_open(rb->u, "traffic");
	rb->str(rb->u, "state", (e && e->seen) ? "seen" : (e && e->ok) ? "not_seen" : "unknown");
	if (e && e->ok)
		rb->null(rb->u, "reason");
	else   /* (seen and the last read failed: the counts below are the last good ones) */
		rb->str(rb->u, "reason", !mc_counted(s) ? "no_bridge_port" : e ? "read_failed" : "not_read");
	if (e && e->based) {
		rb->u64(rb->u, "forwarded", e->fwd);
		rb->u64(rb->u, "arrived", e->arr);
	} else {
		rb->null(rb->u, "forwarded");
		rb->null(rb->u, "arrived");
	}
	rb->null(rb->u, "sent");   /* one shape with the placed-nowhere kind (a bridge-port count has no upstream side) */
	if (e && e->based) {
		rb->u32(rb->u, "since_s", e->since_s);
		rb->u32(rb->u, "checked_s", e->checked_s);
	} else {
		rb->null(rb->u, "since_s");
		rb->null(rb->u, "checked_s");
	}
	if (mc_counted(s))
		rb->u32(rb->u, "channels", mc_channels());
	else
		rb->null(rb->u, "channels");
	rb->table_close(rb->u);
}

static void rate_json(const struct omcid_rb_ops *rb, const char *name, bool has, const struct omcid_pl_rate *r)
{
	if (!has) {
		rb->null(rb->u, name);
		return;
	}
	rb->table_open(rb->u, name);
	rb->u32(rb->u, "cir", r->cir);
	rb->u32(rb->u, "pir", r->pir);
	rb->u32(rb->u, "pir_kbps", omcid_td_kbit(r->pir, omcid_td_unit_now()->kbit));
	rb->table_close(rb->u);
}

/* one GEM port of a service as the OLT provisioned it */
static void gem_json(const struct omcid_rb_ops *rb, const struct omcid_pl_gem *g)
{
	static const char *const dir[4] = { NULL, "up", "down", "both" };
	rb->table_open(rb->u, NULL);
	rb->u32(rb->u, "id", g->id);
	rb->u32(rb->u, "ctp", g->ctp);
	if (g->dir >= 1 && g->dir <= 3)
		rb->str(rb->u, "direction", dir[g->dir]);
	else
		rb->null(rb->u, "direction");
	if (g->has_tcont) {
		rb->table_open(rb->u, "tcont");
		rb->u32(rb->u, "inst", g->tcont);
		if (g->has_alloc)
			rb->u32(rb->u, "alloc_id", g->alloc);
		else
			rb->null(rb->u, "alloc_id");
		if (g->tcont_olt >= 0)
			rb->u32(rb->u, "olt_inst", (u32)g->tcont_olt);
		else
			rb->null(rb->u, "olt_inst");
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "tcont");
	}
	/* the mapper's p-bits that select it; [] = the service has no 802.1p mapper (a mapper's GEM port has at least one) */
	rb->array_open(rb->u, "pbits");
	for (u8 p = 0; g->has_pbits && p < 8; p++)
		if (g->pbits & (1u << p))
			rb->u32(rb->u, NULL, p);
	rb->array_close(rb->u);
	if (g->has_queue) {
		rb->table_open(rb->u, "queue");
		rb->u32(rb->u, "inst", g->queue);
		rb->u32(rb->u, "priority", g->q_prio);
		rb->u32(rb->u, "weight", g->q_weight);
		if (g->q_policy == 1 || g->q_policy == 2)
			rb->str(rb->u, "policy", g->q_policy == 1 ? "strict" : "weighted");
		else
			rb->null(rb->u, "policy");
		if (g->queue_olt >= 0)
			rb->u32(rb->u, "olt_inst", (u32)g->queue_olt);
		else
			rb->null(rb->u, "olt_inst");
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "queue");
	}
	rate_json(rb, "rate_up", g->has_up, &g->up);
	rate_json(rb, "rate_down", g->has_down, &g->down);
	rb->table_close(rb->u);
}

/* conflicts[].source, indexed by OMCID_PL_BY_* (omcid_place.h) */
static const char *const CONF_BY[] = { [OMCID_PL_BY_OLT] = "olt", [OMCID_PL_BY_OWNER] = "owner", [OMCID_PL_BY_MODULE] = "module" };

static void map_json(const struct omcid_rb_ops *rb)
{
	const struct omcid_pl_map *m = omcid_place_map();
	char id[24];
	rb->str(rb->u, "tool", "service_map");
	rb->u32(rb->u, "v", 1);
	if (g_pid)
		rb->u32(rb->u, "pid", g_pid);
	else
		rb->null(rb->u, "pid");
	if (!m->compiled) {
		rb->null(rb->u, "mib_gen");
		rb->null(rb->u, "compiled_ms");
	} else {
		rb->u32(rb->u, "mib_gen", m->mib_gen);
		rb->u32(rb->u, "compiled_ms", m->compiled_ms);
	}
	if (m->compiled && m->has_p) {
		static const char *const src[4] = { NULL, "plan", "routed", "module" };
		rb->table_open(rb->u, "router_point");
		rb->u32(rb->u, "class", m->p_cls);
		rb->u32(rb->u, "inst", m->p_inst);
		/* how it was chosen */
		if (m->p_src >= 1 && m->p_src <= 3)
			rb->str(rb->u, "source", src[m->p_src]);
		else
			rb->null(rb->u, "source");
		rb->boolean(rb->u, "held", m->p_held);
		omcid_rb_kstr(rb, "why", m->p_why);
		rb->array_open(rb->u, "plan");
		for (u32 i = 0; i < m->nplan; i++) {
			const struct omcid_pl_plan *p = &m->plan[i];
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "port", p->port);
			rb->u32(rb->u, "bridge", p->bridge);
			rb->u32(rb->u, "class", p->cls);
			rb->u32(rb->u, "inst", p->inst);
			rb->boolean(rb->u, "present", p->present);
			rb->u32(rb->u, "services", p->services);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "router_point");
	}
	if (m->compiled && m->has_lan) {
		char r[4];
		snprintf(r, sizeof r, "R%u", (unsigned)m->lan_rule);
		rb->table_open(rb->u, "lan");
		rb->u32(rb->u, "bridge", m->lan_bridge);
		rb->u32(rb->u, "port", m->lan_port);
		rb->str(rb->u, "rule", r);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "lan");
	}
	untagged_json(rb, m);
	if (m->compiled && m->dbl)
		rb->str(rb->u, "double_tagged", m->dbl);
	else
		rb->null(rb->u, "double_tagged");
	check_json(rb, m);
	omcid_present_not_run_render(rb);
	omcid_td_unit_render(rb, "td_unit");
	rb->array_open(rb->u, "services");
	for (u32 i = 0; m->compiled && i < m->nsvc; i++) {
		const struct omcid_pl_svc *s = &m->svc[i];
		rb->table_open(rb->u, NULL);
		/* a multicast GEM IW TP on no bridge is its own service, named by its ME 281 */
		/* an RF video UNI the OLT set up is one too, named by its ME 82 (no bridge, no ANI side) */
		snprintf(id, sizeof id, s->video ? "video:0x%04x" : !s->unbridged ? "bp:0x%04x" : s->mc ? "mc:0x%04x" :
			 s->tp_cls == 268 ? "ctp:0x%04x" : "tp:0x%04x", (unsigned)(s->video || s->unbridged ? s->tp_inst : s->me47));
		rb->str(rb->u, "id", id);
		if (s->unbridged || s->video)
			rb->null(rb->u, "bridge");
		else
			rb->u32(rb->u, "bridge", s->bridge);
		if (s->video) {
			rb->null(rb->u, "ani");
		} else {
			rb->table_open(rb->u, "ani");
			if (s->unbridged) {
				rb->null(rb->u, "me47");
				rb->null(rb->u, "port_num");
			} else {
				rb->u32(rb->u, "me47", s->me47);
				rb->u32(rb->u, "port_num", s->port_num);
			}
			rb->u32(rb->u, "class", s->tp_cls);
			rb->u32(rb->u, "inst", s->tp_inst);
			rb->table_close(rb->u);
		}
		rb->array_open(rb->u, "gems");
		for (u8 k = 0; k < s->ngem; k++)
			rb->u32(rb->u, NULL, s->gem[k].id);
		rb->array_close(rb->u);
		rb->array_open(rb->u, "gem_ports");
		for (u8 k = 0; k < s->ngem; k++)
			gem_json(rb, &s->gem[k]);
		rb->array_close(rb->u);
		rb->boolean(rb->u, "mc", s->mc);
		rb->array_open(rb->u, "us");
		for (u8 k = 0; k < s->nus; k++) {
			rb->table_open(rb->u, NULL);
			vid_json(rb, "router_vid", s->us[k].router_vid);
			vid_json(rb, "olt_vid", s->us[k].olt_vid);
			if (s->us[k].pcp >= 0)
				rb->u32(rb->u, "pcp", (u32)s->us[k].pcp);
			else
				rb->null(rb->u, "pcp");
			if (s->us[k].ety)   /* only when the row filters on an Ethertype */
				ety_json(rb, s->us[k].ety);
			if (s->us[k].rpcp >= 0)   /* only when the row keys on the router's priority */
				rb->u32(rb->u, "router_pcp", (u32)s->us[k].rpcp);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->array_open(rb->u, "ds");
		for (u8 k = 0; k < s->nds; k++) {
			rb->table_open(rb->u, NULL);
			vid_json(rb, "olt_vid", s->ds[k].olt_vid);
			vid_json(rb, "router_vid", s->ds[k].router_vid);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->array_open(rb->u, "stacked");
		for (u8 k = 0; k < s->nstk; k++) {
			rb->table_open(rb->u, NULL);
			vid_json(rb, "router_outer", s->stk[k].router_outer);
			vid_json(rb, "olt_outer", s->stk[k].olt_outer);
			vid_json(rb, "inner", s->stk[k].inner);
			if (s->stk[k].tpid >= 0)
				rb->u32(rb->u, "tpid", (u32)s->stk[k].tpid);
			else
				rb->null(rb->u, "tpid");
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->str(rb->u, "role", s->role);
		rb->str(rb->u, "delivered", s->delivered);
		omcid_rb_kstr(rb, "why", s->why);
		rb->array_open(rb->u, "rules");
		for (u8 r = 0; r < 9; r++)
			if (s->rules & (1u << r)) {
				char rn[4];
				snprintf(rn, sizeof rn, "R%u", (unsigned)(r + 1u));
				rb->str(rb->u, NULL, rn);
			}
		rb->array_close(rb->u);
		rb->boolean(rb->u, "absent_uni", s->absent_uni);
		igmp_json(rb, s);
		traffic_json(rb, s);
		/* the three columns — the OLT's plan, the decision, what the router gets */
		rb->boolean(rb->u, "stored", s->stored);
		plan_json(rb, s);
		if (s->decision)
			rb->str(rb->u, "decision", s->decision);
		else
			rb->null(rb->u, "decision");
		if (s->reason)
			rb->str(rb->u, "reason", s->reason);
		else
			rb->null(rb->u, "reason");
		rb->str(rb->u, "purpose", s->purpose ? s->purpose : "unknown");
		if (s->purpose_src)
			rb->str(rb->u, "purpose_src", s->purpose_src);
		else
			rb->null(rb->u, "purpose_src");
		router_json(rb, s);
		delivery_json(rb, s);
		host_json(rb, s);
		gap_json(rb, s);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* the T-CONTs with an Alloc-ID outside every service (and the GEM ports on them, outside every service too) */
	rb->array_open(rb->u, "tconts");
	for (u32 i = 0; m->compiled && i < m->ntc; i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "inst", m->tc[i].inst);
		rb->u32(rb->u, "alloc_id", m->tc[i].alloc);
		rb->array_open(rb->u, "gems");
		for (u8 k = 0; k < m->tc[i].ngem; k++)
			rb->u32(rb->u, NULL, m->tc[i].gems[k]);
		rb->array_close(rb->u);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* the local intent and whether each part was placed */
	rb->table_open(rb->u, "local");
	if (m->compiled && m->intent.has_untag) {
		rb->table_open(rb->u, "untag");
		rb->str(rb->u, "router_vid", "untagged");
		if (m->intent.untag.to_pcp == 15)
			rb->str(rb->u, "olt_vid", "untagged");
		else
			rb->u32(rb->u, "olt_vid", m->intent.untag.to_vid);
		rb->boolean(rb->u, "placed", m->untag_placed);
		local_st_json(rb, &m->untag_st);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "untag");
	}
	rb->array_open(rb->u, "tvlan");
	for (u32 i = 0; m->compiled && i < m->intent.n_tr; i++) {
		const struct omcid_vid_map *t = &m->intent.tr[i];
		rb->table_open(rb->u, NULL);
		if (omcid_vid_map_off(t))
			rb->str(rb->u, "router_vid", "none");   /* "x:V", not delivered */
		else if (omcid_vid_map_wrapped(t))
			rb->str(rb->u, "router_vid", "untagged");   /* "u:V.R": the router's side is untagged */
		else
			rb->u32(rb->u, "router_vid", t->from_vid);
		if (omcid_vid_map_stacked(t))
			rb->u32(rb->u, "router_outer", t->outer);
		else
			rb->null(rb->u, "router_outer");
		if (t->from_pcp >= 0)
			rb->u32(rb->u, "router_pcp", (u32)t->from_pcp);
		else
			rb->null(rb->u, "router_pcp");
		/* "R:S.R" / "u:S.R": the operator's frame is [S, R] — olt_vid its inner tag R, olt_outer S (null for every other pair) */
		if (t->to_pcp == 15)
			rb->str(rb->u, "olt_vid", "untagged");
		else
			rb->u32(rb->u, "olt_vid", omcid_vid_map_nested(t) ? t->from_vid : omcid_vid_map_wrapped(t) ? t->inner : t->to_vid);
		if (t->to_pcp >= 0 && t->to_pcp < 8)
			rb->u32(rb->u, "olt_pcp", (u32)t->to_pcp);
		else
			rb->null(rb->u, "olt_pcp");
		rb->boolean(rb->u, "placed", (m->tr_placed >> i) & 1u);
		if (i < OMCID_INTENT_TR_MAX)
			local_st_json(rb, &m->tr_st[i]);
		if (omcid_vid_map_nested(t) || omcid_vid_map_wrapped(t))
			rb->u32(rb->u, "olt_outer", t->to_vid);
		else
			rb->null(rb->u, "olt_outer");
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	if (m->compiled && m->intent.mgmt_vid)
		rb->u32(rb->u, "mgmt_vid", m->intent.mgmt_vid);
	else
		rb->null(rb->u, "mgmt_vid");
	if (m->compiled && m->mgmt_delivered >= 0)
		rb->boolean(rb->u, "mgmt_delivered", m->mgmt_delivered > 0);
	else
		rb->null(rb->u, "mgmt_delivered");
	/* the management VLAN in force (its IP-host port, ext-VLAN and row as the handlers hold them) and where it stands */
	if (m->compiled && m->intent.mgmt_vid) {
		rb->boolean(rb->u, "mgmt_placed", m->mgmt_placed);
		omcid_rb_kstr(rb, "mgmt_why", m->mgmt_st.why);
		if (m->mgmt_st.why[0] && m->mgmt_st.reason)
			rb->str(rb->u, "mgmt_reason", m->mgmt_st.reason);
		else
			rb->null(rb->u, "mgmt_reason");
	} else {
		rb->null(rb->u, "mgmt_placed");
		rb->null(rb->u, "mgmt_why");
		rb->null(rb->u, "mgmt_reason");
	}
	/* the owner's TV delivery (gpon.onu.mc_vlan) — ONLY while the option is set (absent otherwise: an unset
	 * choice leaves every earlier document as it was) */
	if (m->compiled && m->intent.has_mc) {
		rb->table_open(rb->u, "tv");
		if (m->intent.mc_off)
			rb->str(rb->u, "router_vid", "none");   /* "x", the TV not delivered */
		else if (m->intent.mc_untag)
			rb->str(rb->u, "router_vid", "untagged");
		else
			rb->u32(rb->u, "router_vid", m->intent.mc_vid);
		rb->boolean(rb->u, "placed", m->tv_placed || m->tv_off);
		if (m->tv_placed)
			vid_json(rb, "join_vid", m->tv_join);
		else
			rb->null(rb->u, "join_vid");
		local_st_json(rb, &m->tv_st);
		rb->table_close(rb->u);
	}
	/* what of the option texts was not used (a refused text, a 17th translation pair) */
	rb->array_open(rb->u, "refused");
	for (u32 i = 0; m->compiled && i < m->intent.n_ref && i < OMCID_INTENT_REF_MAX; i++) {
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "option", m->intent.ref[i].opt);
		omcid_rb_kstr(rb, "text", m->intent.ref[i].text);
		omcid_rb_kstr(rb, "why", m->intent.ref[i].why);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->table_close(rb->u);
	rb->array_open(rb->u, "overlay");
	for (u32 i = 0; m->compiled && i < omcid_overlay_count(); i++) {
		const struct omcid_ov *e = omcid_overlay_at(i);
		char r[4];
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "op", e->op == OMCID_OV_ATTR ? "attr" : e->op == OMCID_OV_ROW ? "row" : "local");
		rb->u32(rb->u, "class", e->cls);
		rb->u32(rb->u, "inst", e->inst);
		if (e->op == OMCID_OV_LOCAL)
			rb->null(rb->u, "attr");
		else
			rb->u32(rb->u, "attr", e->attr);
		snprintf(r, sizeof r, "R%u", (unsigned)e->rule);
		rb->str(rb->u, "rule", r);
		omcid_rb_kstr(rb, "note", e->note);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->array_open(rb->u, "conflicts");
	for (u32 i = 0; m->compiled && i < m->nconf; i++) {
		char r[4];
		rb->table_open(rb->u, NULL);
		snprintf(r, sizeof r, "R%u", (unsigned)m->conf[i].rule);
		if (m->conf[i].rule)
			rb->str(rb->u, "rule", r);
		else
			rb->null(rb->u, "rule");
		if (m->conf[i].src < ARRAY_LEN(CONF_BY))   /* who set it (out of range: null, which the schema refuses) */
			rb->str(rb->u, "source", CONF_BY[m->conf[i].src]);
		else
			rb->null(rb->u, "source");
		rb->str(rb->u, "text", m->conf[i].text);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->array_open(rb->u, "unknown");
	for (u32 i = 0; m->compiled && i < m->nunk; i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", m->unk[i].cls);
		rb->u32(rb->u, "inst", m->unk[i].inst);
		rb->str(rb->u, "field", m->unk[i].field);
		rb->u32(rb->u, "raw", m->unk[i].raw);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* (the header's time LAST, as an envelope's: before the first compile null) */
	if (m->compiled)
		rb->u32(rb->u, "updated_s", g_updated_s);
	else
		rb->null(rb->u, "updated_s");
}

void omcid_svc_ubus(const struct omcid_rb_ops *rb)
{
	map_json(rb);
}

/* the document as one JSON object (the file, the tests) into buf: its length, 0 = it did not fit */
u32 omcid_svc_doc(char *buf, u32 cap)
{
	struct omcid_rbjson j;
	strbuf sb;
	sb_init(&sb, buf, cap);
	sb_putc(&sb, '{');
	map_json(omcid_rbjson_init(&j, &sb, false));
	sb_puts(&sb, "}\n");
	return sb.overflow ? 0u : sb.len;
}

/* the document's last write failed (the file holds an older state): the tick writes it again, at most once a second */
static bool g_doc_due;
static u32 g_doc_try_s;                 /* the second of the last write (omcid_oltreq_mono) */

void omcid_svc_doc_at(const char *path) { g_doc = path; }

static void doc_write(void)
{
#if defined(__mips__)
	_Static_assert(OMCID_SVC_DOC_CAP <= OMCID_DOC_SCRATCH_MAX, "the Service Map's bound fits the documents' array");
	char *const buf = omcid_doc_scratch;   /* (omcid_rbjson.h: shared with the other status files' writers) */
	u32 n;
	if (!g_doc)
		return;
	n = omcid_svc_doc(buf, OMCID_SVC_DOC_CAP);
	g_doc_try_s = omcid_oltreq_mono();
	g_doc_due = false;
	if (n) {
		g_doc_due = omng_status_write(g_doc, buf, n) != 0;
	} else {
		(void)unlink(g_doc);
		slog(LOG_ERR, "[omcid] the Service Map is larger than %u bytes: not written, %s removed", (unsigned)OMCID_SVC_DOC_CAP,
		     g_doc);
	}
#endif
}

static int compile(struct omci_ctx *ctx, u32 now_ms)
{
	int rc = omcid_place_compile(ctx, &g_intent, now_ms);
	g_updated_s = omcid_oltreq_mono();
	doc_write();
	return rc;
}

/* do two intents differ in what the router's frames meet (uvlan, tvlan, mgmt_vlan)? */
static bool router_side_differs(const struct omcid_intent *a, const struct omcid_intent *b)
{
	if (a->has_untag != b->has_untag || a->n_tr != b->n_tr || a->mgmt_vid != b->mgmt_vid)
		return true;
	if (a->has_untag && memcmp(&a->untag, &b->untag, sizeof a->untag))
		return true;
	return a->n_tr && memcmp(a->tr, b->tr, a->n_tr * sizeof a->tr[0]);
}

/* the service-level check armed now (omcid_untag.h: it watches whether the router's own DHCP / PPPoE requests get answered; it
 * OBSERVES only — nothing is reverted, no answer to the OLT changes) */
static void check_arm(u32 now_ms, u8 by)
{
	omcid_ut_check_arm(now_ms);
	g_check_since_s = omcid_oltreq_mono();
	g_check_by = by;
}

int omcid_svc_intent_set(struct omci_ctx *ctx, const struct omcid_intent *in)
{
	struct omcid_intent prev = g_intent;
	u32 now = ctx && ctx->run.now_ms ? (u32)ctx->run.now_ms() : 0u;
	if (in)
		g_intent = *in;
	else
		memset(&g_intent, 0, sizeof g_intent);
	if (!g_started)
		check_arm(now, SVC_ARM_START);
	else if (router_side_differs(&prev, &g_intent))
		check_arm(now, SVC_ARM_ROUTER);
	g_started = true;
	if (!ctx || !ctx->mib)
		return 0;
	g_dirty = false;
	return compile(ctx, now) < 0 ? -1 : 0;
}

void omcid_svc_line_restarted(struct omci_ctx *ctx)
{
	check_arm(ctx && ctx->run.now_ms ? (u32)ctx->run.now_ms() : 0u, SVC_ARM_REREG);
}

/* read each counted multicast service's bridge-port totals (every SVC_MC_READ_MS, after the first compile)
 * -> true when what the document shows changed enough to write it again: a state at once, the counts / channels at most once
 * a minute. A new MIB generation starts every service over (its bridge ports were made again); a service no longer in the map
 * is forgotten. A total that went DOWN (its port made again inside a generation) is a new baseline; SEEN stays. */
static bool mc_poll(struct omci_ctx *ctx, u32 now_ms)
{
	const struct omcid_pl_map *m = omcid_place_map();
	bool state_moved = false, shown_moved;
	u32 chan;
	if (!m->compiled)
		return false;
	if (g_mc_read && (u32)(now_ms - g_mc_last_read) < SVC_MC_READ_MS)
		return false;
	if (!g_mc_has_gen || g_mc_gen != m->mib_gen) {
		memset(g_mc, 0, sizeof g_mc);
		g_mc_has_gen = true;
		g_mc_gen = m->mib_gen;
	}
	for (u32 i = 0; i < SVC_MC_MAX; i++) {   /* forget a service the map no longer has */
		bool in = false;
		for (u32 k = 0; g_mc[i].used && k < m->nsvc && !in; k++)
			in = mc_counted(&m->svc[k]) && m->svc[k].me47 == g_mc[i].me47;
		if (g_mc[i].used && !in)
			memset(&g_mc[i], 0, sizeof g_mc[i]);
	}
	g_mc_read = true;
	g_mc_last_read = now_ms;
	for (u32 k = 0; k < m->nsvc; k++) {
		const struct omcid_pl_svc *s = &m->svc[k];
		struct svc_mc_ev *e;
		u64 good = 0, disc = 0;
		bool was_ok, was_seen;
		if (!mc_counted(s))
			continue;
		e = mc_ev_find(s->me47);
		for (u32 i = 0; !e && i < SVC_MC_MAX; i++)
			if (!g_mc[i].used) {
				e = &g_mc[i];
				e->used = true;
				e->me47 = s->me47;
				state_moved = true;   /* (not_read -> what the first read found, a refusal included) */
			}
		if (!e)
			continue;   /* more than SVC_MC_MAX multicast services: the rest stay unknown */
		was_ok = e->ok;
		was_seen = e->seen;
		e->ok = omci_api_mac_bridge_port_total_get(ctx, s->me47, &good, &disc) == 0;
		if (e->ok) {
			if (!e->based || good < e->base_good || disc < e->base_disc) {
				e->base_good = good;
				e->base_disc = disc;
				if (!e->based)
					e->since_s = omcid_oltreq_mono();
				e->based = true;
			}
			e->arr = good - e->base_good;   /* (two counters read at once by the driver: discards past the arrivals count as all) */
			e->fwd = e->arr - (disc - e->base_disc < e->arr ? disc - e->base_disc : e->arr);
			e->checked_s = omcid_oltreq_mono();
			if (e->fwd >= SVC_MC_SEEN_FRAMES)
				e->seen = true;
		}
		state_moved |= was_ok != e->ok || was_seen != e->seen;
	}
	chan = mc_channels();
	shown_moved = chan != g_mc_wchan;
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		shown_moved |= g_mc[i].used && (g_mc[i].fwd != g_mc[i].wfwd || g_mc[i].arr != g_mc[i].warr);
	if (!state_moved && (!shown_moved || (u32)(now_ms - g_mc_last_write) < SVC_MC_WRITE_MS))
		return false;
	for (u32 i = 0; i < SVC_MC_MAX; i++) {
		g_mc[i].wfwd = g_mc[i].fwd;
		g_mc[i].warr = g_mc[i].arr;
	}
	g_mc_wchan = chan;
	g_mc_last_write = now_ms;
	return true;
}

/* read each placed-nowhere service's GEM-port totals (every SVC_MC_READ_MS; the first read of a MIB
 * generation at once, so the baseline is the compile's) -> true when the document must be written again: a state at once, the
 * counts at most once a minute. A new generation starts every service over; a service no longer counted is forgotten; a total
 * that went DOWN (a GEM port made again) is a new baseline, SEEN stays. Every GEM port must read: one that fails leaves the
 * service UNKNOWN (read_failed), never a partial sum */
static bool un_poll(struct omci_ctx *ctx, u32 now_ms)
{
	const struct omcid_pl_map *m = omcid_place_map();
	bool state_moved = false, shown_moved = false;
	if (!m->compiled)
		return false;
	if (!g_un_has_gen || g_un_gen != m->mib_gen) {
		memset(g_un, 0, sizeof g_un);
		g_un_has_gen = true;
		g_un_gen = m->mib_gen;
		g_un_read = false;
	}
	if (g_un_read && (u32)(now_ms - g_un_last_read) < SVC_MC_READ_MS)
		return false;
	for (u32 i = 0; i < SVC_MC_MAX; i++) {   /* forget a service the map no longer counts */
		bool in = false;
		for (u32 k = 0; g_un[i].used && k < m->nsvc && !in; k++)
			in = un_counted(&m->svc[k]) && m->svc[k].me47 == g_un[i].me47;
		if (g_un[i].used && !in)
			memset(&g_un[i], 0, sizeof g_un[i]);
	}
	g_un_read = true;
	g_un_last_read = now_ms;
	for (u32 k = 0; k < m->nsvc; k++) {
		const struct omcid_pl_svc *s = &m->svc[k];
		struct svc_un_ev *e;
		u64 rx = 0, tx = 0;
		bool ok = true, was_ok, was_seen;
		if (!un_counted(s))
			continue;
		e = un_ev_find(s->me47);
		for (u32 i = 0; !e && i < SVC_MC_MAX; i++)
			if (!g_un[i].used) {
				e = &g_un[i];
				e->used = true;
				e->me47 = s->me47;
				state_moved = true;   /* (not_read -> what the first read found, a refusal included) */
			}
		if (!e)
			continue;   /* (more services than the map holds: cannot happen, SVC_MC_MAX = OMCID_PL_SVC_MAX) */
		for (u8 g = 0; ok && g < s->ngem; g++) {
			u32 gpix = 0;
			u64 r = 0, t = 0;
			ok = omci_pm_gemctp_gpix(ctx, s->gem[g].ctp, &gpix) == 0 && omci_api_gem_frames_total_get(ctx, gpix, &r, &t) == 0;
			rx += r;
			tx += t;
		}
		was_ok = e->ok;
		was_seen = e->seen;
		e->ok = ok;
		if (ok) {
			if (!e->based || rx < e->base_rx || tx < e->base_tx) {
				e->base_rx = rx;
				e->base_tx = tx;
				if (!e->based)
					e->since_s = omcid_oltreq_mono();
				e->based = true;
			}
			e->rx = rx - e->base_rx;
			e->tx = tx - e->base_tx;
			e->checked_s = omcid_oltreq_mono();
			if (e->rx || e->tx)
				e->seen = true;
		}
		state_moved |= was_ok != e->ok || was_seen != e->seen;
	}
	for (u32 i = 0; i < SVC_MC_MAX; i++)
		shown_moved |= g_un[i].used && (g_un[i].rx != g_un[i].wrx || g_un[i].tx != g_un[i].wtx);
	if (!state_moved && (!shown_moved || (u32)(now_ms - g_un_last_write) < SVC_MC_WRITE_MS))
		return false;
	for (u32 i = 0; i < SVC_MC_MAX; i++) {
		g_un[i].wrx = g_un[i].rx;
		g_un[i].wtx = g_un[i].tx;
	}
	g_un_last_write = now_ms;
	return true;
}

void omcid_svc_init(struct omci_ctx *ctx)
{
	memset(g_mc, 0, sizeof g_mc);
	g_mc_has_gen = g_mc_read = false;
	g_mc_gen = g_mc_last_read = g_mc_last_write = g_mc_wchan = 0;
	memset(g_un, 0, sizeof g_un);
	g_un_has_gen = g_un_read = false;
	g_un_gen = g_un_last_read = g_un_last_write = 0;
	memset(&g_intent, 0, sizeof g_intent);
	g_started = false;
	g_check_since_s = 0;
	g_check_by = SVC_ARM_NONE;
	omcid_ut_reset();
	omcid_overlay_clear();
	omcid_place_reset();
	omcid_place_forget();
	g_frames = g_seen = g_quiet_since = 0;
	g_writes = g_wseen = g_write_since = 0;
	g_dirty = false;
	g_has_gen = ctx && ctx->mib;
	g_gen = g_has_gen ? ctx->mib->gen : 0;
	g_mc_mib = ctx ? ctx->mib : NULL;
}

void omcid_svc_olt_frame(u16 cls, u8 action)
{
	g_frames++;
	if (action == OMCI_ACT_MIB_RESET ||
	    ((action == OMCI_ACT_CREATE || action == OMCI_ACT_DELETE || action == OMCI_ACT_SET ||
	      action == OMCI_ACT_SET_TABLE) && placement_class(cls))) {
		g_dirty = true;
		g_writes++;
	}
}

void omcid_svc_tick(struct omci_ctx *ctx, u32 now_ms)
{
	if (!ctx || !ctx->mib)
		return;
	g_mc_mib = ctx->mib;
	if (!g_has_gen || ctx->mib->gen != g_gen) {   /* the MIB was rebuilt: nothing of the overlay is left; compile again */
		g_has_gen = true;
		g_gen = ctx->mib->gen;
		omcid_overlay_clear();
		omcid_place_reset();
		omcid_place_forget();
		g_dirty = true;
		g_quiet_since = g_write_since = now_ms;
	}
	if (g_frames != g_seen) {
		g_seen = g_frames;
		g_quiet_since = now_ms;
	}
	if (g_writes != g_wseen) {
		g_wseen = g_writes;
		g_write_since = now_ms;
	}
	/* the router-frame observer's timers (omcid_untag.h): its published state moved -> the document again */
	if ((omcid_ut_tick(ctx, now_ms) & 2u) && !g_dirty)
		doc_write();
	if (!g_dirty && (mc_poll(ctx, now_ms) | un_poll(ctx, now_ms)))
		doc_write();
	if (g_doc_due && !g_dirty && omcid_oltreq_mono() != g_doc_try_s)   /* (while a compile is due, it writes) */
		doc_write();
	if (!g_dirty || ((u32)(now_ms - g_quiet_since) < SVC_QUIET_MS && (u32)(now_ms - g_write_since) < SVC_READS_MS))
		return;
	g_dirty = false;
	(void)compile(ctx, now_ms);
}
