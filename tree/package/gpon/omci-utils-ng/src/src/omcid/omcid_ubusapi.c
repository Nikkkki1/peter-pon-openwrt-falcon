/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_ubusapi.h"
#include "omcid_rbjson.h"
#include "omcid_cli.h"
#include "omcid_equip.h"     /* omcid_omcc_version */
#include "omcid_alarm.h"     /* omcid_notify_enabled */
#include "omcid_hook.h"    /* omio_inproc_tap*: the omcid.omci events the hook's record points call */
#include "omcid_svc.h"     /* the `services` method's document */
#include "omcid_tv.h"      /* the `tv` method's document */
#include "omcid_asked.h"   /* the `olt_asked` method's document */
#include "omcid_uni.h"
#include "omcid_present.h"
#include "omcid_olt.h"     /* omcid.json olt, the OLT's identity's one owner */
#include "omcid_soe.h"
#include "omcid_qos.h"
#include "omci_cred.h"    /* the recorder's credential rule (omio_tr_whole) — ONE rule for the ring, the dump, the events */
#include "../common/omci_cli.h"   /* the `cli` method's contract */
#include "../common/omng_draft.h"   /* the draft's bound (the glue's copy is OMCID_API_SET_MAX) */
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/mman.h>

_Static_assert(OMCID_API_SET_MAX == OMNG_DRAFT_TEXT_MAX, "the glue's draft bound is the draft reader's");
static const struct omcid_api_env *g_env;
static const struct omcid_ev_sink *g_sink;
static u32 g_ev[OMCID_EV_OBJ_N];                  /* "ev": +1 per notification this object meant to send */
static struct {
	u32 served, busy;
	u32 max_ms, last_ms;
	int last_kind, max_kind;
} g_srv;

void omcid_api_set_env(const struct omcid_api_env *env) { g_env = env; }
void omcid_api_set_sink(const struct omcid_ev_sink *sink) { g_sink = sink; }

static struct {
	bool ploam_known;
	u32 ploam, ploam_prev;
	u64 ploam_ms;
	u32 resets[OMCID_RESET_BY_N];
} g_facts;

static struct {
	u32 down;                        /* downstream messages (every AR / AK class) */
	u32 requests;                    /* of which AR set, AK clear: the OLT's requests */
	u32 answers;                     /* upstream AK set, AR clear: omcid's answers the driver took */
	u32 send_failed;                 /* sends the driver refused (rc < 0) */
	u32 dl_start, dl_end;            /* downstream Start / End software download (actions 19 / 21) */
} g_omci;

void omcid_api_omci_count(u32 dir, const u8 *m, u32 len)
{
	u32 ar;
	if (!m || len < 8u || (m[3] != OMCI_DEV_BASELINE && m[3] != OMCI_DEV_EXTENDED))
		return;
	ar = ((u32)m[2] >> 5) & 3u;                   /* omio_count's arak index: 1 AK only, 2 AR only */
	if (dir == 0u) {                              /* OMIO_DIR_DOWN */
		g_omci.down++;
		if (ar == 2u) g_omci.requests++;
		if ((m[2] & 0x1fu) == 19u) g_omci.dl_start++;
		else if ((m[2] & 0x1fu) == 21u) g_omci.dl_end++;
	} else if (ar == 1u) {
		g_omci.answers++;
	}
}

void omcid_api_omci_send_failed(void)
{
	g_omci.send_failed++;
}

static void cli_held_drop(void);
void omcid_api_reset_state(void)
{
	cli_held_drop();
	memset(g_ev, 0, sizeof g_ev);
	memset(&g_srv, 0, sizeof g_srv);
	memset(&g_facts, 0, sizeof g_facts);
	memset(&g_omci, 0, sizeof g_omci);
}

static u64 now_ms(void) { return g_env && g_env->now_ms ? g_env->now_ms() : 0; }

static const char *const g_origin_name[OMCID_RESET_BY_N] = {
	"onu", "template", "olt", "cli", "policy", "start", "reregister",
};
const char *omcid_origin_name(u8 o) { return o < OMCID_ORIGIN_N ? g_origin_name[o] : "onu"; }
const char *omcid_reset_by_name(u8 by) { return by < OMCID_RESET_BY_N ? g_origin_name[by] : "onu"; }

static const char *const g_kind_name[OMCID_API__N] = {
	"", "status", "mib.state", "mib.dump", "me.get", "cli", "services", "tv", "olt_asked", "profile_export", "profile_resolve",
	"unit_cells",
};

u8 omcid_mib_origin(struct mib *m, u8 origin)
{
	u8 prev = m->origin;
	m->origin = origin;
	return prev;
}

/* ====================================================================================== the events: a builder */
static const struct omcid_rb_ops *ev_begin(int obj)
{
	const struct omcid_rb_ops *rb;
	if (!g_sink || !g_sink->has_subs || !g_sink->has_subs(obj))
		return NULL;                 /* nobody listens: nothing built, nothing counted (notify only then) */
	rb = g_sink->begin(obj);
	if (!rb)
		return NULL;
	rb->u32(rb->u, "ev", ++g_ev[obj]);
	return rb;
}

static void ev_send(int obj, const char *type)
{
	g_sink->send(obj, type);
}

static const char *const g_op_name[] = { "", "create", "delete", "set", "table", "other" };

/* ===================================================================================== the generation pair */
void omcid_mib_event(struct mib *m, int op, u16 cls, u16 inst, u16 mask);

void omcid_mib_touch(struct mib *m, int op, u16 cls, u16 inst, u16 mask)
{
	m->seq++;
	omcid_mib_event(m, op, cls, inst, mask);
}

void omcid_mib_event(struct mib *m, int op, u16 cls, u16 inst, u16 mask)
{
	const struct omcid_rb_ops *rb;
	if (op == OMCID_CHG_NONE || !(rb = ev_begin(OMCID_EV_OBJ_MAIN)))
		return;
	rb->u32(rb->u, "gen", m->gen);
	rb->u32(rb->u, "seq", m->seq);
	rb->str(rb->u, "op", op > 0 && op <= OMCID_CHG_OTHER ? g_op_name[op] : "other");
	rb->u32(rb->u, "class", cls);
	rb->u32(rb->u, "inst", inst);
	rb->u32(rb->u, "mask", mask);
	rb->str(rb->u, "origin", omcid_origin_name(m->origin));
	rb->u32(rb->u, "data_sync", m->mib_data_sync);
	ev_send(OMCID_EV_OBJ_MAIN, "mib.change");
}

void omcid_mib_built(struct mib *m)
{
	const struct omcid_rb_ops *rb;
	m->gen++;
	m->seq = 0;
	if (!(rb = ev_begin(OMCID_EV_OBJ_MAIN)))
		return;
	rb->u32(rb->u, "gen", m->gen);
	rb->str(rb->u, "by", omcid_reset_by_name(m->last_reset_by));
	rb->u32(rb->u, "data_sync", m->mib_data_sync);
	rb->u64(rb->u, "mono_ms", m->last_reset_ms);
	rb->boolean(rb->u, "rebuilt", true);
	ev_send(OMCID_EV_OBJ_MAIN, "mib.reset");
}

void omcid_mib_reset_kept(struct mib *m)
{
	const struct omcid_rb_ops *rb = ev_begin(OMCID_EV_OBJ_MAIN);
	if (!rb)
		return;
	rb->u32(rb->u, "gen", m->gen);
	rb->str(rb->u, "by", omcid_reset_by_name(m->last_reset_by));
	rb->u32(rb->u, "data_sync", m->mib_data_sync);
	rb->u64(rb->u, "mono_ms", m->last_reset_ms);
	rb->boolean(rb->u, "rebuilt", false);
	ev_send(OMCID_EV_OBJ_MAIN, "mib.reset");
}

void omcid_mib_reset_noted(struct mib *m, u64 t)
{
	m->last_reset_by = m->reset_hint ? m->reset_hint : m->origin;
	m->last_reset_ms = t ? t : now_ms();
	if (m->last_reset_by < OMCID_RESET_BY_N)
		g_facts.resets[m->last_reset_by]++;      /* mib_state.resets (omcid.json) */
}

/* ================================================================================== the facts omcid.json publishes */
/* the facts as members of the omcid section: "session":{…},"mib_state":{…},"olt":{…},"omci":{…} and the
 * detectors — through the reply builder: the file's text and `status` from this one renderer */
void omcid_api_facts_render(const struct omcid_rb_ops *rb, const struct mib *mib)
{
	rb->table_open(rb->u, "session");
	if (g_facts.ploam_known) {
		rb->u32(rb->u, "ploam_state", g_facts.ploam);
		rb->u32(rb->u, "ploam_prev", g_facts.ploam_prev);
		omcid_rb_unum(rb, "since_mono_ms", g_facts.ploam_ms);
	} else {
		rb->null(rb->u, "ploam_state");
		rb->null(rb->u, "ploam_prev");
		rb->null(rb->u, "since_mono_ms");
	}
	rb->table_close(rb->u);
	rb->table_open(rb->u, "mib_state");
	rb->u32(rb->u, "gen", mib->gen);
	rb->u32(rb->u, "data_sync", mib->mib_data_sync);
	rb->u32(rb->u, "me_count", mib->me_count);
	rb->table_open(rb->u, "resets");
	rb->u32(rb->u, "olt", g_facts.resets[OMCID_ORIGIN_OLT]);
	rb->u32(rb->u, "cli", g_facts.resets[OMCID_ORIGIN_CLI]);
	rb->u32(rb->u, "reregister", g_facts.resets[OMCID_RESET_BY_REREGISTER]);
	rb->table_close(rb->u);
	rb->table_open(rb->u, "last_reset");
	omcid_rb_unum(rb, "mono_ms", mib->last_reset_ms);
	rb->str(rb->u, "by", omcid_reset_by_name(mib->last_reset_by));
	rb->table_close(rb->u);
	rb->table_open(rb->u, "upload");
	rb->boolean(rb->u, "active", mib->copy_num != 0 && mib->copy_expire_ms != 0);
	omcid_rb_unum(rb, "last_mono_ms", mib->upload_ms);
	rb->table_close(rb->u);
	rb->table_close(rb->u);
	omcid_olt_facts_render(rb);   /* the OLT's identity's one owner (omcid_olt.h) */
	omcid_soe_render(rb);         /* the upstream grant scheme's starting point (omcid_soe.h) */
	omcid_td_unit_render(rb, "td_unit");
	rb->table_open(rb->u, "omci");
	rb->u32(rb->u, "down", g_omci.down);
	rb->u32(rb->u, "requests", g_omci.requests);
	rb->u32(rb->u, "answers", g_omci.answers);
	rb->u32(rb->u, "send_failed", g_omci.send_failed);
	rb->table_open(rb->u, "sw_download");
	rb->u32(rb->u, "start", g_omci.dl_start);
	rb->u32(rb->u, "end", g_omci.dl_end);
	rb->table_close(rb->u);
	rb->table_close(rb->u);
	if (g_env && g_env->facts_detect) {
		rb->table_open(rb->u, "detect");
		g_env->facts_detect(rb);
		rb->table_close(rb->u);
	}
}

/* the facts as JSON text members (no braces) — omcid_main.c's change detector between two writes of the file */
void omcid_api_facts_text(strbuf *sb, const struct mib *mib)
{
	struct omcid_rbjson j;
	omcid_api_facts_render(omcid_rbjson_init(&j, sb, false), mib);
}

/* ============================================================================ a frame's events and B1 */
static bool action_reads(u8 act)
{
	return act == OMCI_ACT_GET || act == OMCI_ACT_GET_NEXT || act == OMCI_ACT_GET_CURRENT || act == OMCI_ACT_MIB_UPLOAD ||
	       act == OMCI_ACT_MIB_UPLOAD_NEXT || act == OMCI_ACT_GET_ALL_ALARMS || act == OMCI_ACT_GET_ALL_ALARMS_NEXT;
}

static void ev_upload(struct mib *mib, const char *phase)
{
	const struct omcid_rb_ops *rb = ev_begin(OMCID_EV_OBJ_MAIN);
	u32 mes = 0;
	if (!rb)
		return;
	for (u32 i = 0; i < mib->copy_num; i++) {
		const struct mib_copy_entry *e = mib_copy_at(mib, i), *p = i ? mib_copy_at(mib, i - 1u) : NULL;
		if (!p || e->class_id != p->class_id || e->instance != p->instance)
			mes++;
	}
	rb->str(rb->u, "phase", phase);
	rb->u32(rb->u, "gen", mib->gen);
	rb->u32(rb->u, "mes", mes);
	rb->u32(rb->u, "commands", mib->copy_num);
	rb->u32(rb->u, "commands_ext", mib->copy_num_ext);
	rb->u64(rb->u, "mono_ms", now_ms());
	ev_send(OMCID_EV_OBJ_MAIN, "mib.upload");
}

static void ev_olt_identity(struct mib *mib, u16 inst, u16 mask)
{
	const struct omcid_rb_ops *rb;
	struct omcid_olt_id id;
	u8 equip[20];
	if (!mib_me_find(mib, 131, inst) || !(rb = ev_begin(OMCID_EV_OBJ_MAIN)))
		return;
	omcid_olt_named(mib, &id, equip);
	rb->hex(rb->u, "vendor_id", id.vendor, sizeof id.vendor);
	rb->hex(rb->u, "equipment_id", equip, sizeof equip);
	rb->hex(rb->u, "version", id.version, sizeof id.version);
	rb->u32(rb->u, "inst", inst);
	rb->u32(rb->u, "mask", mask);
	rb->u64(rb->u, "mono_ms", now_ms());
	rb->str(rb->u, "origin", omcid_origin_name(mib->origin));
	rb->boolean(rb->u, "known", omcid_olt_facts_known());
	ev_send(OMCID_EV_OBJ_MAIN, "olt.identity");
}

void omcid_api_frame_done(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 len, const u8 *rsp, int rlen)
{
	u8 act, result = 0xFF;
	bool ext, ok;
	u16 cls, inst, mask = 0;
	u32 c0;
	(void)ctx;
	if (!mib || len < 8)
		return;
	act = req[2] & OMCI_MT_ACTION;
	ext = req[3] == OMCI_DEV_EXTENDED;
	c0 = ext ? 10u : 8u;
	cls = (u16)((u32)req[4] << 8 | req[5]);
	inst = (u16)((u32)req[6] << 8 | req[7]);
	if (rsp && rlen > (int)c0)
		result = rsp[c0];
	ok = result == OMCI_MR_OK;
	if (act == OMCI_ACT_MIB_UPLOAD || act == OMCI_ACT_MIB_UPLOAD_NEXT) {
		mib->upload_ms = now_ms();
		if (cls == 2 && act == OMCI_ACT_MIB_UPLOAD && rsp && rlen > 0)
			ev_upload(mib, "begin");
		else if (cls == 2 && act == OMCI_ACT_MIB_UPLOAD_NEXT && len >= c0 + 2u) {
			u32 seq = (u32)req[c0] << 8 | req[c0 + 1u];
			u32 last = ext ? mib->copy_num_ext : mib->copy_num;
			if (last && seq + 1u == last)
				ev_upload(mib, "end");
		}
	}
	if (action_reads(act) || act == OMCI_ACT_MIB_RESET)
		return;                                   /* reads move nothing; a reset moved gen */
	/* every other action may store — seq moves whatever the result, mib.change for a write that
	 * succeeded */
	if (len >= c0 + 2u && (act == OMCI_ACT_SET || act == OMCI_ACT_SET_TABLE))
		mask = (u16)((u32)req[c0] << 8 | req[c0 + 1u]);
	omcid_mib_touch(mib, !ok ? OMCID_CHG_NONE : act == OMCI_ACT_CREATE ? OMCID_CHG_CREATE :
				  act == OMCI_ACT_DELETE ? OMCID_CHG_DELETE : act == OMCI_ACT_SET ? OMCID_CHG_SET :
				  act == OMCI_ACT_SET_TABLE ? OMCID_CHG_TABLE : OMCID_CHG_NONE, cls, inst, mask);
	if (cls == 131 && act == OMCI_ACT_SET) {
		/* what the ENGINE took of the Set (omcid_olt_g_frame: a request of its own class; the attributes its
		 * identity now holds as the OLT wrote them), never "an answer 0 went out" — a Set answered 0 that nothing kept said
		 * "known" with the module's four spaces. A Set naming none of 1-3 counts when it was answered 0 (the newest Set) */
		u16 held = 0;
		bool taken = omcid_olt_g_frame(&held);
		if (taken && (ok || held)) {
			/* omcid.json olt — kept whether or not anybody listens, from the OLT's own frames only (the frames the
			 * in-process hook sees: an rmr / simulate replay is the CLI's, not the provider's) */
			if (mib->origin == OMCID_ORIGIN_OLT)
				omcid_olt_facts_note(mib, held, now_ms());
			ev_olt_identity(mib, inst, mask);
		}
	}
}

/* ==================================================================================== renderer helpers */
const char *omcid_api_errname(int code)
{
	switch (code) {
	case -8:  return "no_class";
	case -11: return "no_me";
	case -7:  return "no_attr";
	case -14: return "param";
	case -10: return "exists";
	case -13: return "driver";
	case -4:  return "memory";
	case -2:  return "bounds";
	case -3:  return "no_bitmap";
	default:  return "error";
	}
}

static void fail(const struct omcid_rb_ops *rb, const char *err, int code, const char *detail)
{
	rb->boolean(rb->u, "ok", false);
	rb->str(rb->u, "error", err);
	if (code)
		rb->s32(rb->u, "errorcode", code);
	if (detail)
		rb->str(rb->u, "detail", detail);
}

static void fail_code(const struct omcid_rb_ops *rb, int code)
{
	static const char *const why[] = { "the class is not in the MIB", "no such managed entity", "no such attribute",
					   "a value or parameter omcid refuses", "the instance exists",
					   "the driver refused it" };
	const char *d = code == -8 ? why[0] : code == -11 ? why[1] : code == -7 ? why[2] : code == -14 ? why[3] :
			code == -10 ? why[4] : code == -13 ? why[5] : NULL;
	fail(rb, omcid_api_errname(code), code, d);
}

static void render_value(const struct omcid_rb_ops *rb, const struct omcid_mer *r, const struct omcid_mer_attr *a)
{
	char key[4];
	snprintf(key, sizeof key, "%u", (unsigned)a->n);
	rb->table_open(rb->u, key);
	if (a->prop & OMCID_AP_TABLE) {
		if (a->kind == OMCID_MER_TBLERR) {
			rb->str(rb->u, "error", "table get error(-1)");
		} else {
			const u8 *t = r->tbl + a->toff;
			u32 step = a->size ? a->size : (a->tlen ? a->tlen : 1u);
			rb->array_open(rb->u, "rows");
			for (u32 o = 0; o < a->tlen; o += step)
				rb->hex(rb->u, NULL, t + o, a->tlen - o < step ? a->tlen - o : step);
			rb->array_close(rb->u);
			if (a->skipped)
				rb->boolean(rb->u, "skipped", true);
		}
	} else {
		rb->hex(rb->u, "raw", r->data + a->off, a->size);
	}
	rb->table_close(rb->u);
}

static void render_me(const struct omcid_rb_ops *rb, const struct omcid_mer *r, u16 want, bool values)
{
	rb->u32(rb->u, "class", r->class_id);
	rb->u32(rb->u, "inst", r->inst);
	rb->str(rb->u, "upload", r->upload);
	rb->str(rb->u, "origin", omcid_origin_name(r->me ? r->me->origin : 0));
	if (!values)
		return;
	if (r->has_alarms)
		rb->hex(rb->u, "alarms", r->alarms, OMCID_ALARM_BITMAP_SIZE);
	else
		rb->null(rb->u, "alarms");
	rb->table_open(rb->u, "attrs");
	for (u32 k = 0; k < r->nattr; k++)
		if (want & (0x8000u >> (r->at[k].n - 1u)))
			render_value(rb, r, &r->at[k]);
	rb->table_close(rb->u);
}

static void render_class(const struct omcid_rb_ops *rb, const struct omcid_mer *r)
{
	char key[8], ps[12];
	snprintf(key, sizeof key, "%u", (unsigned)r->class_id);
	rb->table_open(rb->u, key);
	rb->str(rb->u, "name", r->name ? r->name : "");
	rb->u32(rb->u, "flags", r->cprop);
	rb->u32(rb->u, "layout", r->layout);
	rb->array_open(rb->u, "added");
	for (u8 n = 1; n <= 16; n++)
		if (r->added & omci_attr_bit(n))
			rb->u32(rb->u, NULL, n);
	rb->array_close(rb->u);
	rb->array_open(rb->u, "attrs");
	for (u32 k = 0; k < r->nattr; k++) {
		const struct omcid_mer_attr *a = &r->at[k];
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "n", a->n);
		rb->str(rb->u, "name", a->name);
		rb->u32(rb->u, "size", a->size);
		rb->str(rb->u, "fmt", omcid_mer_type_name(a->fmt));
		omcid_mer_props(a->prop, ps);
		rb->str(rb->u, "props", ps);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->table_close(rb->u);
}

static void head(const struct omcid_rb_ops *rb, struct mib *mib)
{
	rb->boolean(rb->u, "ok", true);
	rb->u32(rb->u, "gen", mib->gen);
	rb->u32(rb->u, "seq", mib->seq);
}

/* ======================================================================================= mib.state */
static void m_mib_state(struct mib *mib, const struct omcid_rb_ops *rb)
{
	u64 t = now_ms();
	head(rb, mib);
	rb->u32(rb->u, "data_sync", mib->mib_data_sync);
	rb->u32(rb->u, "me_count", mib->me_count);
	rb->u32(rb->u, "omcc", omcid_omcc_version());
	rb->u64(rb->u, "quiet_ms", t >= mib->last_reset_ms ? t - mib->last_reset_ms : 0);
	rb->table_open(rb->u, "last_reset");
	rb->u64(rb->u, "mono_ms", mib->last_reset_ms);
	rb->str(rb->u, "by", omcid_reset_by_name(mib->last_reset_by));
	rb->table_close(rb->u);
	rb->table_open(rb->u, "upload");
	rb->boolean(rb->u, "active", mib->copy_num != 0 && mib->copy_expire_ms != 0);
	rb->u64(rb->u, "last_mono_ms", mib->upload_ms);
	rb->table_close(rb->u);
	{
		const struct me *ih = omcid_iphost_me(mib);
		if (ih)
			rb->u32(rb->u, "iphost", ih->instance);
		else
			rb->null(rb->u, "iphost");
	}
}

/* ======================================================================================= mib.dump */
#define DUMP_SLACK 256u        /* "next", the closes, the ubus framing's share */

static bool parse_cursor(const char *s, u32 *g, u32 *q, u32 *i)
{
	u32 v[3] = { 0, 0, 0 }, k = 0;
	bool any = false;
	for (; *s; s++) {
		if (*s == ':') {
			if (!any || ++k > 2)
				return false;
			any = false;
			continue;
		}
		if (*s < '0' || *s > '9' || v[k] > 429496728u)
			return false;
		v[k] = v[k] * 10u + (u32)(*s - '0');
		any = true;
	}
	if (k != 2 || !any)
		return false;
	*g = v[0], *q = v[1], *i = v[2];
	return true;
}

static bool class_wanted(const struct omcid_api_req *r, u16 cls)
{
	if (!(r->have & OMCID_AH_CLASSES))
		return true;
	for (u32 i = 0; i < r->nclasses; i++)
		if (r->classes[i] == cls)
			return true;
	return false;
}

static void m_mib_dump(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_req *r, const struct omcid_rb_ops *rb)
{
	static u16 page_cls[OMCID_MIB_CLASSES];
	struct omcid_mer *rec = omcid_mer_scratch();
	u32 start = 0, idx = 0, ncls = 0, meta_bytes = 0, kept = 0, next = 0;
	u32 maxb = (r->have & OMCID_AH_CURSOR) || r->max_bytes ? r->max_bytes : OMCID_API_PAGE_DEF;
	bool values = r->values, meta = r->meta, stopped = false;
	struct omcid_rb_mark mk;
	if (!maxb)
		maxb = OMCID_API_PAGE_DEF;
	if (maxb < OMCID_API_PAGE_MIN || maxb > OMCID_API_PAGE_MAX) {
		fail(rb, "invalid", 0, "max_bytes outside 4096..786432");
		return;
	}
	if (r->have & OMCID_AH_CURSOR) {
		u32 g, q;
		if (!parse_cursor(r->cursor, &g, &q, &start)) {
			fail(rb, "invalid", 0, "cursor is not <gen>:<seq>:<index>");
			return;
		}
		if (g != mib->gen || q != mib->seq) {
			fail(rb, "changed", 0, NULL);
			rb->u32(rb->u, "gen", mib->gen);
			rb->u32(rb->u, "seq", mib->seq);
			return;
		}
	}
	head(rb, mib);
	rb->u32(rb->u, "data_sync", mib->mib_data_sync);
	rb->u32(rb->u, "omcc", omcid_omcc_version());
	rb->u32(rb->u, "me_count", mib->me_count);
	rb->array_open(rb->u, "mes");
	for (struct me *me = omcid_mib_walk(mib, NULL); me; me = omcid_mib_walk(mib, me), idx++) {
		u32 extra = 0, i;
		bool newc = true;
		if (idx < start || !class_wanted(r, me->class_id))
			continue;
		rb->mark(rb->u, &mk);
		(void)omcid_mer_collect(ctx, mib, me->class_id, me->instance, 0, 0xFFFFu, values, rec);
		rb->table_open(rb->u, NULL);
		render_me(rb, rec, 0xFFFFu, values);
		rb->table_close(rb->u);
		for (i = 0; i < ncls; i++)
			if (page_cls[i] == me->class_id)
				newc = false;
		if (meta && newc) {
			/* the class's metadata goes into "classes" at the end: measured here (rendered and cut back) so the
			 * page's budget holds it */
			struct omcid_rb_mark m2;
			u32 before = rb->size(rb->u);
			rb->mark(rb->u, &m2);
			render_class(rb, rec);
			extra = rb->size(rb->u) - before;
			rb->rewind(rb->u, &m2);
		}
		if (kept && rb->size(rb->u) + meta_bytes + extra + DUMP_SLACK > maxb) {
			rb->rewind(rb->u, &mk);           /* this ME starts the next page */
			stopped = true;
			next = idx;
			break;
		}
		kept++;
		if (newc && ncls < ARRAY_LEN(page_cls)) {
			page_cls[ncls++] = me->class_id;
			meta_bytes += extra;
		}
	}
	/* shown: then the SHOWN entities (omcid_present.h: ids the model states and the MIB does not hold), each marked, with what
	 * the OLT reads of it; the cursor's index runs on past the MIB's instances into them */
	for (u32 j = 0; !stopped && r->shown && j < omcid_present_count(); j++, idx++) {
		struct omcid_present_ent *e = omcid_present_find(omcid_present_at(j)->me.class_id, omcid_present_at(j)->me.instance);
		if (idx < start || !e || e->kind != OMCID_PRESENT_SHOWN || !class_wanted(r, e->me.class_id))
			continue;
		rb->mark(rb->u, &mk);
		(void)omcid_mer_collect_shown(ctx, mib, e, 0xFFFFu, values, rec);
		rb->table_open(rb->u, NULL);
		render_me(rb, rec, 0xFFFFu, values);
		rb->boolean(rb->u, "shown", true);
		rb->table_close(rb->u);
		if (kept && rb->size(rb->u) + meta_bytes + DUMP_SLACK > maxb) {
			rb->rewind(rb->u, &mk);
			stopped = true;
			next = idx;
			break;
		}
		kept++;
	}
	rb->array_close(rb->u);
	if (meta) {
		rb->table_open(rb->u, "classes");
		for (u32 i = 0; i < ncls; i++) {
			struct me *any = mib_me_next(mib, page_cls[i], NULL);
			if (!any)
				continue;
			(void)omcid_mer_collect(ctx, mib, page_cls[i], any->instance, 0, 0, false, rec);
			render_class(rb, rec);
		}
		rb->table_close(rb->u);
	}
	if (stopped) {
		char cur[OMCID_API_CURSOR_MAX + 1];
		snprintf(cur, sizeof cur, "%u:%u:%u", mib->gen, mib->seq, next);
		rb->str(rb->u, "next", cur);
	} else {
		rb->null(rb->u, "next");
	}
}

/* ============================================================================================ me.get */
static void m_me_get(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_req *r, const struct omcid_rb_ops *rb)
{
	struct omcid_mer *rec = omcid_mer_scratch();
	u16 want = 0xFFFFu;
	int rc;
	if ((r->have & OMCID_AH_INTERVAL) && r->interval > 2u) {
		fail_code(rb, -14);
		return;
	}
	if (r->have & OMCID_AH_ATTRS) {
		want = 0;
		for (u32 i = 0; i < r->nattrs; i++)
			if (r->attrs[i] >= 1u && r->attrs[i] <= 16u)
				want |= (u16)(0x8000u >> (r->attrs[i] - 1u));
	}
	rc = omcid_mer_collect(ctx, mib, (u16)r->cls, (u16)r->inst, r->interval, want, true, rec);
	/* shown: an instance the MIB does not hold may be a SHOWN entity (omcid_present.h): what the OLT reads of it */
	struct omcid_present_ent *sh = NULL;
	if (rc && r->shown && r->interval < 3u && (sh = omcid_present_find((u16)r->cls, (u16)r->inst)) && sh->kind == OMCID_PRESENT_SHOWN)
		rc = omcid_mer_collect_shown(ctx, mib, sh, want, true, rec);
	else
		sh = NULL;
	if (rc) {
		fail_code(rb, rc);
		return;
	}
	head(rb, mib);
	rb->str(rb->u, "name", rec->name ? rec->name : "");
	render_me(rb, rec, want, true);
	if (r->shown)
		rb->boolean(rb->u, "shown", sh != NULL);
	if (r->have & OMCID_AH_ATTRS) {
		/* an attribute asked for that the dump does not print: meadg's own answer for it (-7 not in the class / -14 not
		 * valid at this OMCC) */
		bool any = false;
		for (u32 i = 0; i < r->nattrs; i++) {
			u32 a = r->attrs[i];
			bool printed = false;
			for (u32 k = 0; k < rec->nattr; k++)
				printed |= rec->at[k].n == a;
			if (printed)
				continue;
			if (!any)
				rb->table_open(rb->u, "refused");
			any = true;
			{
				char key[12];
				int e = sh ? -7 : omcid_core_attr_check(ctx, mib, (u16)r->cls, (u16)r->inst, a);
				snprintf(key, sizeof key, "%u", (unsigned)a);
				rb->table_open(rb->u, key);
				rb->str(rb->u, "error", e == -14 ? "not_valid" : omcid_api_errname(e ? e : -7));
				rb->s32(rb->u, "errorcode", e ? e : -7);
				rb->table_close(rb->u);
			}
		}
		if (any)
			rb->table_close(rb->u);
	}
}

void omcid_api_ev_provisioned(u32 cycle, u32 quiet_ms, u64 reset_ms)
{
	const struct omcid_rb_ops *rb = ev_begin(OMCID_EV_OBJ_MAIN);
	if (!rb)
		return;
	rb->u32(rb->u, "cycle", cycle);
	rb->u32(rb->u, "quiet_ms", quiet_ms);
	rb->u64(rb->u, "reset_mono_ms", reset_ms);
	rb->u64(rb->u, "mono_ms", now_ms());
	ev_send(OMCID_EV_OBJ_MAIN, "omci.provisioned");
}

void omcid_api_ev_refused(u16 cls, u16 inst, u8 action, u8 result, bool fresh)
{
	const struct omcid_rb_ops *rb = ev_begin(OMCID_EV_OBJ_MAIN);
	if (!rb)
		return;
	rb->u32(rb->u, "class", cls);
	rb->u32(rb->u, "instance", inst);
	rb->u32(rb->u, "action", action);
	rb->u32(rb->u, "result", result);
	rb->boolean(rb->u, "fresh", fresh);
	rb->u64(rb->u, "mono_ms", now_ms());
	ev_send(OMCID_EV_OBJ_MAIN, "omci.refused");
}

void omcid_api_ev_stall(const char *kind, bool routine, u32 silent_ms)
{
	const struct omcid_rb_ops *rb = ev_begin(OMCID_EV_OBJ_MAIN);
	if (!rb)
		return;
	rb->str(rb->u, "kind", kind);
	rb->boolean(rb->u, "routine", routine);
	rb->u32(rb->u, "silent_ms", silent_ms);
	rb->u64(rb->u, "mono_ms", now_ms());
	ev_send(OMCID_EV_OBJ_MAIN, "omci.stall");
}

/* ============================================================================================ status */
static void m_status(const struct omcid_rb_ops *rb)
{
	static const char *const obj_name[OMCID_EV_OBJ_N] = { "omcid", "omcid.omci" };
	struct omcid_ev_counts c[OMCID_EV_OBJ_N];
	if (!g_env || !g_env->status) {
		fail(rb, "error", 0, "the status section is not wired in this build");
		return;
	}
	g_env->status(rb);
	memset(c, 0, sizeof c);
	if (g_env->ev_counts)
		g_env->ev_counts(c);
	rb->table_open(rb->u, "events");
	for (u32 i = 0; i < OMCID_EV_OBJ_N; i++) {
		rb->table_open(rb->u, obj_name[i]);
		rb->u32(rb->u, "ev", g_ev[i]);
		rb->u32(rb->u, "sent", c[i].sent);
		rb->u32(rb->u, "dropped", c[i].dropped);
		rb->u32(rb->u, "failed", c[i].failed);
		rb->u32(rb->u, "outq_unknown", c[i].outq_unknown);
		rb->table_close(rb->u);
	}
	rb->table_close(rb->u);
	/* R4: how long the loop spent on one API request (the longest = the most an OMCI frame waited behind one) */
	rb->table_open(rb->u, "api");
	rb->u32(rb->u, "served", g_srv.served);
	rb->u32(rb->u, "busy", g_srv.busy);
	rb->u32(rb->u, "max_ms", g_srv.max_ms);
	rb->str(rb->u, "max_method", g_kind_name[g_srv.max_kind > 0 && g_srv.max_kind < OMCID_API__N ? g_srv.max_kind : 0]);
	rb->u32(rb->u, "last_ms", g_srv.last_ms);
	rb->str(rb->u, "last_method", g_kind_name[g_srv.last_kind > 0 && g_srv.last_kind < OMCID_API__N ? g_srv.last_kind : 0]);
	rb->table_close(rb->u);
}

void omcid_api_served(int kind, u32 ms)
{
	g_srv.served++;
	g_srv.last_ms = ms;
	g_srv.last_kind = kind;
	if (ms >= g_srv.max_ms) {
		g_srv.max_ms = ms;
		g_srv.max_kind = kind;
	}
}

/* ============================================================================================ cli */
static struct {
	char *buf;             /* OMCI_CLI_REPLY_CAP mmap'd, NULL = nothing kept */
	u32 len, off;          /* the text's length; the next page starts at off */
	u32 ticket;            /* the `more` a caller names */
	u64 due;               /* freed at this time unless its next page is asked for */
} g_held;
static u32 g_ticket;
static char g_line[OMCI_CLI_LINE_MAX + 2];   /* the request, writable (omcid_cli_request cuts it in place) + its NUL */

static void cli_held_drop(void)
{
	if (g_held.buf)
		(void)munmap(g_held.buf, OMCI_CLI_REPLY_CAP);
	memset(&g_held, 0, sizeof g_held);
}

static void cli_log(const char *fmt, int v)
{
	if (g_env && g_env->log)
		g_env->log(fmt, v);
}

/* the next page of the kept reply: {"ok": true, ["more": T, "left": N,] "text": …}; the last page frees it */
static void cli_page(const struct omcid_rb_ops *rb)
{
	u32 n = g_held.len - g_held.off;
	char keep;
	if (n > OMCI_CLI_PAGE)
		n = OMCI_CLI_PAGE;
	rb->boolean(rb->u, "ok", true);
	if (g_held.off + n < g_held.len) {
		rb->u32(rb->u, "more", g_held.ticket);
		rb->u32(rb->u, "left", g_held.len - g_held.off - n);
	}
	keep = g_held.buf[g_held.off + n];         /* buf[len] is the strbuf's NUL: the cut is always inside the mapping */
	g_held.buf[g_held.off + n] = '\0';
	rb->str(rb->u, "text", g_held.buf + g_held.off);
	g_held.buf[g_held.off + n] = keep;
	g_held.off += n;
	if (g_held.off >= g_held.len)
		cli_held_drop();
	else
		g_held.due = now_ms() + OMCI_CLI_HOLD_MS;
}

static void m_cli(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_req *r, const struct omcid_rb_ops *rb)
{
	strbuf sb;
	char *buf;
	u32 len;
	if (r->have & OMCID_AH_MORE) {
		if (g_held.buf && now_ms() >= g_held.due)
			cli_held_drop();
		if (!g_held.buf || r->more != g_held.ticket) {
			fail(rb, "gone", 0, "the rest of that answer is no longer kept: run the command again");
			return;
		}
		cli_page(rb);
		return;
	}
	if (!(r->have & OMCID_AH_LINE) || !r->ptext || r->ptext_len > OMCI_CLI_LINE_MAX) {
		fail(rb, "invalid", 0, "cli takes a line (the command) or more (the next page)");
		return;
	}
	buf = mmap(NULL, OMCI_CLI_REPLY_CAP, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (buf == MAP_FAILED) {
		fail(rb, "memory", -4, "no memory for the answer");
		return;
	}
	memcpy(g_line, r->ptext, r->ptext_len);
	g_line[r->ptext_len] = '\0';
	sb_init(&sb, buf, OMCI_CLI_REPLY_CAP);
	omcid_cli_request(ctx, mib, g_line, r->ptext_len, &sb);
	if (!sb_ok(&sb))
		cli_log("[omcid] cli: the answer was cut at %d bytes", (int)sb.len);
	len = (u32)strlen(buf);
	if (len != sb.len)
		cli_log("[omcid] cli: the answer holds a NUL byte at %d: cut there", (int)len);
	if (len <= OMCI_CLI_PAGE) {                /* the usual case: one message, nothing kept */
		rb->boolean(rb->u, "ok", true);
		rb->str(rb->u, "text", buf);
		(void)munmap(buf, OMCI_CLI_REPLY_CAP);
		return;
	}
	cli_held_drop();                           /* a newer long reply replaces the one kept */
	g_held.buf = buf;
	g_held.len = len;
	g_ticket = g_ticket >= 0x7fffffffu ? 1u : g_ticket + 1u;   /* never 0, and an INT32 on the wire */
	g_held.ticket = g_ticket;
	cli_page(rb);
}

u64 omcid_api_cli_due(void)
{
	return g_held.buf ? g_held.due : 0;
}

void omcid_api_cli_tick(u64 now)
{
	if (g_held.buf && now >= g_held.due)
		cli_held_drop();
}

void omcid_api_busy(const struct omcid_rb_ops *rb)
{
	g_srv.busy++;
	fail(rb, "busy", 0, "the request queue is full");
}

void omcid_api_run(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_req *r, const struct omcid_rb_ops *rb)
{
	if (r->bad) {
		fail(rb, "invalid", 0, r->why[0] ? r->why : "an argument the method cannot take");
		return;
	}
	switch (r->kind) {
	case OMCID_API_STATUS:      m_status(rb); break;
	case OMCID_API_MIB_STATE:   m_mib_state(mib, rb); break;
	case OMCID_API_MIB_DUMP:    m_mib_dump(ctx, mib, r, rb); break;
	case OMCID_API_ME_GET:      m_me_get(ctx, mib, r, rb); break;
	case OMCID_API_CLI:          m_cli(ctx, mib, r, rb); break;
	case OMCID_API_SERVICES:     omcid_svc_ubus(rb); break;       /* the Service Map document */
	case OMCID_API_TV:           omcid_tv_ubus(rb); break;        /* the TV / multicast overview (tv.json's members) */
	case OMCID_API_OLT_ASKED:    omcid_asked_ubus(rb); break;     /* olt_asked.json's section, from memory */
	case OMCID_API_UNIT_CELLS:   omcid_present_unit_render(ctx, mib, rb); break;
	case OMCID_API_PROFILE_EXPORT: {                              /* the applied profile as an export */
		char why[200] = "";
		if (!g_env || !g_env->profile_export)
			fail(rb, "error", 0, "the profile export is not wired in this build");
		else if (!g_env->profile_export(rb, why, sizeof why))
			fail(rb, "refused", 0, why);
		break;
	}
	case OMCID_API_PROFILE_RESOLVE: {                             /* what the OLT would see with a draft */
		char why[200] = "";
		if (!g_env || !g_env->profile_resolve)
			fail(rb, "error", 0, "the profile preview is not wired in this build");
		else if (!(r->have & OMCID_AH_SET) || !r->ptext)
			fail(rb, "invalid", 0, "profile_resolve takes set: the options of the draft and their values");
		else if (!g_env->profile_resolve(rb, r->ptext, r->ptext_len, why, sizeof why))
			fail(rb, "refused", 0, why);
		break;
	}
	default:
		fail(rb, "invalid", 0, "unknown method");
		break;
	}
}

/* ============================================================================================ events */
void omcid_api_ev_session(u32 cur, u32 prev)
{
	const struct omcid_rb_ops *rb;
	g_facts.ploam_known = true;                   /* omcid.json session (kept whether or not anybody listens) */
	g_facts.ploam = cur;
	g_facts.ploam_prev = prev;
	g_facts.ploam_ms = now_ms();
	if (g_env && g_env->session)
		g_env->session(cur, prev);
	rb = ev_begin(OMCID_EV_OBJ_MAIN);
	if (!rb)
		return;
	rb->u32(rb->u, "state", cur);
	rb->u32(rb->u, "prev", prev);
	rb->u64(rb->u, "mono_ms", now_ms());
	ev_send(OMCID_EV_OBJ_MAIN, "session.state");
}

void omcid_api_ev_notify(const u8 *f, u32 len)
{
	const struct omcid_rb_ops *rb;
	u8 act;
	bool ext;
	u32 c0, n;
	if (!f || len < 8)
		return;
	act = f[2] & OMCI_MT_ACTION;
	if ((act != OMCI_MT_ALARM && act != OMCI_MT_AVC) || !(rb = ev_begin(OMCID_EV_OBJ_MAIN)))
		return;
	ext = f[3] == OMCI_DEV_EXTENDED;
	c0 = ext ? 10u : 8u;
	rb->u32(rb->u, "class", (u32)f[4] << 8 | f[5]);
	rb->u32(rb->u, "inst", (u32)f[6] << 8 | f[7]);
	if (act == OMCI_MT_ALARM) {
		if (len >= c0 + OMCID_ALARM_BITMAP_SIZE)
			rb->hex(rb->u, "bitmap", f + c0, OMCID_ALARM_BITMAP_SIZE);
		if (!ext && len >= 44u)
			rb->u32(rb->u, "seq", f[43]);
		ev_send(OMCID_EV_OBJ_MAIN, "notify.alarm");
		return;
	}
	if (len >= c0 + 2u)
		rb->u32(rb->u, "mask", (u32)f[c0] << 8 | f[c0 + 1u]);
	n = len < OMIO_TRACE_MSG ? len : OMIO_TRACE_MSG;
	if (len > c0 + 2u && n > c0 + 2u)
		rb->hex(rb->u, "hex", f + c0 + 2u, (ext ? n : (n < 40u ? n : 40u)) - c0 - 2u);
	ev_send(OMCID_EV_OBJ_MAIN, "notify.avc");
}

void omcid_api_ev_applied(const char *const *keys, u32 nkeys, bool rereg, const char *by, const char *result)
{
	const struct omcid_rb_ops *rb = ev_begin(OMCID_EV_OBJ_MAIN);
	if (rb) {
		rb->array_open(rb->u, "keys");
		for (u32 i = 0; i < nkeys; i++)
			rb->str(rb->u, NULL, keys[i] ? keys[i] : "");
		rb->array_close(rb->u);
		rb->boolean(rb->u, "reregistered", rereg);
		rb->str(rb->u, "by", by ? by : "");
		rb->str(rb->u, "result", result ? result : "");
		ev_send(OMCID_EV_OBJ_MAIN, "config.applied");
	}
	if (rereg)
		omcid_api_ev_rereg("end", by, result ? result : "");
}

void omcid_api_ev_rereg(const char *phase, const char *by, const char *result)
{
	const struct omcid_rb_ops *rb = ev_begin(OMCID_EV_OBJ_MAIN);
	if (!rb)
		return;
	rb->str(rb->u, "phase", phase);
	rb->str(rb->u, "by", by ? by : "");
	if (result)
		rb->str(rb->u, "result", result);
	rb->u64(rb->u, "mono_ms", now_ms());
	ev_send(OMCID_EV_OBJ_MAIN, "session.reregister");
}

bool omcid_api_omci_wanted(void)
{
	return g_sink && g_sink->has_subs && g_sink->has_subs(OMCID_EV_OBJ_OMCI);
}

/* the OMCI recording's record points call these (declared in omcid_hook.h; the caller is omcid_sys_log.c omio_record) */
bool omio_inproc_tap_on(void) { return omcid_api_omci_wanted(); }
void omio_inproc_tap(u32 dir, const u8 *m, u32 len, u32 flags, s32 n)
{
	omcid_api_omci_event(dir, m, len, flags, n);
}

void omcid_api_omci_event(u32 dir, const u8 *m, u32 len, u32 flags, s32 ring_n)
{
	const struct omcid_rb_ops *rb;
	u32 c0;
	if (!m || len < 8 || !(rb = ev_begin(OMCID_EV_OBJ_OMCI)))
		return;
	c0 = m[3] == OMCI_DEV_EXTENDED ? 10u : 8u;
	if (ring_n >= 0)
		rb->u32(rb->u, "n", (u32)ring_n);
	rb->u64(rb->u, "mono_ms", now_ms());
	rb->u32(rb->u, "dev", m[3]);
	rb->u32(rb->u, "tci", (u32)m[0] << 8 | m[1]);
	rb->u32(rb->u, "mt", m[2]);
	rb->u32(rb->u, "action", m[2] & OMCI_MT_ACTION);
	rb->u32(rb->u, "class", (u32)m[4] << 8 | m[5]);
	rb->u32(rb->u, "inst", (u32)m[6] << 8 | m[7]);
	rb->u32(rb->u, "len", len);
	rb->hex(rb->u, "hex", m, len);
	rb->array_open(rb->u, "flags");
	if (flags & OMIO_TRF_DROPPED)
		rb->str(rb->u, NULL, "held");
	if (flags & OMIO_TRF_INTERNAL)
		rb->str(rb->u, NULL, "internal");
	rb->array_close(rb->u);
	(void)c0;
	ev_send(OMCID_EV_OBJ_OMCI, dir == OMIO_DIR_DOWN ? "rx" : "tx");
}

