/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_place.h"
#include "omcid_present.h"
#include "omcid_overlay.h"
#include "omcid_svc.h"
#include "omcid.h"
#include "omcid_uni.h"   /* the VEIP -> LAN map */
#include "omcid_mcast.h" /* the multicast handlers' own state (the subscriber's LAN, the ACL rows) */
#include "omcid_mcc.h"   /* the joins' client VID back to the OLT's (omci_mcc_tv_cvid_set) */
#include "omcid_vlan.h"  /* the ME 84 forward operation's table (omcid_tf_op_mask) */
#include "omcid_equip.h" /* ... and the OMCC version's bit that picks it */
#include "omcid_persona.h"
#include "omcid_qos.h"     /* the GEM port network CTP map (the hysteresis reads its GEM ports' counters) */
#include "omcid_pm.h"
#include "omcid_ubusapi.h" /* omcid_mib_origin: the touch of R1 runs under origin policy */
#include "omcid_alu.h"
#include <stdio.h>
#include <string.h>

#define PL_PORTS 48u
#define PL_EVS   16u
#define PL_ROWS  64u
#define PL_LOCAL_R3   0xF000u   /* the LOCAL ids by role (omcid_overlay.h: the range no corpus MIB uses) */
#define PL_LOCAL_MGMT 0xF001u
#define PL_LOCAL_P171 0xF000u
#define PL_LOCAL_M171 0xF001u
#define PL_LOCAL_R6   0xF010u
#define PL_LOCAL_SVC  0xF020u   /* the bridge ports of the services a class names (place_class_svc) */
#define PL_LOCAL_MC   0xF030u   /* TV281: the bridge ports of the multicast GEM IW TPs a service profile pointer attaches (place_mc_attach) */
#define PL_FILTER_MAX 12u       /* G.988 9.3.11: a VLAN tagging filter (ME 84) lists 12 TCIs at most */
#define PL_ADM_MAX    (PL_PORTS * PL_FILTER_MAX)   /* the exit rule's set: every unicast port's list, whole */

/* the rest is what the compile read behind the port, ONCE (port_read, ports_unread): 0 not read yet, else 1 + the answer — bcast a
 * downstream broadcast GEM port, gems a GEM port, f84 a ME 84, with its list, count and forward operation. The rules ask them for
 * every VLAN of every port */
struct pl_port { u16 me, bridge, ptr, svid; u8 pn, tp, own; u8 bcast, gems, f84, f_cnt, f_op, f_list[24]; };
struct pl_ev { u16 me, ptr; u8 assoc; };
/* one of the OLT's UNI-side bridge ports — a point of the plan. kind: AT = on a point of the module that is realised
 * on the LAN P0 is (R1 can bind it as it is) · RE = on another point the module has (another LAN, or a VEIP id the MIB lacks
 * that resolves to the module's only VEIP: R2 re-points it) · ROUTE = on a point the module lacks (R5 routes its bridge) */
enum { PK_AT = 1, PK_RE, PK_ROUTE };
struct pl_cand { u16 me, bridge, cls, inst; u8 kind, svc; };

static struct omcid_pl_map g_map;
static struct omcid_ov_set g_want;

const struct omcid_pl_map *omcid_place_map(void) { return &g_map; }

void omcid_place_reset(void)
{
	memset(&g_map, 0, sizeof g_map);
	g_map.mgmt_delivered = -1;
	g_map.ut.vid = OMCID_PL_VID_NULL;
	g_map.ut.pcp = -1;
	g_map.untag_st.carried = g_map.mgmt_st.carried = g_map.tv_st.carried = g_map.tv_can.carried = -1;
	g_map.tv_join = g_map.tv_now = g_map.tv_s = OMCID_PL_VID_NULL;
	for (u32 i = 0; i < OMCID_INTENT_TR_MAX; i++)
		g_map.tr_st[i].carried = -1;
}

/* ---- the OLT's view of the MIB ---- */
static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; cls && i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static void olt_bytes(const struct me *me, u8 attr, u8 *out, u32 size)
{
	const struct me_attr *at = attr_of(me->cls, attr);
	memset(out, 0, size);
	if (!at)
		return;
	memcpy(out, me->data + at->offset, size < at->size ? size : at->size);
	(void)omcid_overlay_olt_value(me->class_id, me->instance, attr, out, size);
}

static u32 olt_num(const struct me *me, u8 attr)
{
	const struct me_attr *at = attr_of(me->cls, attr);
	u8 b[4];
	u32 v = 0;
	if (!at || at->size > 4)
		return 0;
	olt_bytes(me, attr, b, at->size);
	for (u8 i = 0; i < at->size; i++)
		v = v << 8 | b[i];
	return v;
}

/* the OLT's MEs of a class, in instance order (a LOCAL instance is not the OLT's) */
static struct me *olt_next(struct mib *mib, u16 cls, struct me *prev)
{
	struct me *me = mib_me_next(mib, cls, prev);
	while (me && omcid_overlay_is_local(cls, me->instance))
		me = mib_me_next(mib, cls, me);
	return me;
}

static struct me *olt_find(struct mib *mib, u16 cls, u16 inst)
{
	return omcid_overlay_is_local(cls, inst) ? NULL : mib_me_find(mib, cls, inst);
}

static struct me *p_default(struct mib *mib, u16 *cls)
{
	struct me *me;
	u16 pr = omcid_persona_router();
	if (pr && (me = olt_next(mib, pr, NULL)) != NULL) {
		*cls = pr;
		return me;
	}
	if ((me = olt_next(mib, 329, NULL)) != NULL) {
		*cls = 329;
		return me;
	}
	if ((me = olt_next(mib, 11, NULL)) != NULL) {
		*cls = 11;
		return me;
	}
	return NULL;
}

/* ---- the model of one compile ---- */
static struct {
	struct mib *mib;
	struct omci_ctx *ctx;
	u16 p_cls, p_inst;
	u8  p_tp, p_assoc;                 /* ME 47 TP type / ME 171 association type naming P */
	bool has_p;                        /* the module has a point of its own (P0): nothing is placed without one */
	u16 p0_cls, p0_inst;               /* P0 (p_default) */
	/* the plan's points (the OLT's UNI-side ports) and the choice */
	u32 ncand;
	struct pl_cand cand[PL_PORTS];
	const struct pl_cand *pick;        /* the point the LAN follows (NULL: none of the OLT's) */
	u8  src;                           /* OMCID_PL_SRC_* */
	bool held;                         /* the choice was kept: traffic has passed on it */
	u32 nport;
	struct pl_port port[PL_PORTS];
	bool reading;                      /* a compile runs: what its ports hold is kept in port[] (outside one the MIB moves) */
	u32 nev;
	struct pl_ev ev[PL_EVS];
	/* decisions */
	bool has_lan;
	u16 lan_me, lan_bridge;
	u8  lan_rule;
	/* R5: how the routed point's VLAN operation becomes the LAN's (RO_*, route_how) and the ME that holds the
	 * LAN's slot when it is the OLT's (class << 16 | instance) */
	u8  route;
	u32 route_key;
	bool has_p171, p171_local;
	u16 p171;
	bool has_m78;
	u16 m78;
	u32 m78_lan, nm78, nm78_drop;
	u8  m78_rows[OMCID_INTENT_TR_MAX + 1][16];
	u16 m78_drop[OMCID_INTENT_TR_MAX];   /* the operator VLANs the owner turned off (tvlan x:V), cut at the ME 78's head */
	u32 nrow;                          /* P's rows as they will be (the OLT's, then the overlay's in place) */
	u8  row[PL_ROWS][16];
	u8  row_rule[PL_ROWS];
	u8  row_olt[PL_ROWS][16];          /* R6: the OLT's row a kept row came from */
	u32 nr6b;
	u16 r6b[PL_PORTS];                 /* the bridge ports R6 put a LOCAL ME 171 behind (DISCARD defaults) */
	u16 r6id[PL_PORTS];                /* ... and that LOCAL ME 171 (one per port, every R6 row naming it in it) */
	struct omcid_ov *r6e[PL_PORTS];    /* ... its want (its note names the translation, or how many it holds) */
	u8  r6n[PL_PORTS];
	u16 mgmt_port, mgmt_ev;            /* the management VLAN's LOCAL ME 47 / ME 171 (0 = not placed) */
	/* P's rows as the OLT made them (before any of the overlay's: the Service Map's plan.olt) */
	u32 nrow0;
	u8  row0[PL_ROWS][16];
	/* THE ROUTER PORT'S ADMITTED SET (omcid_place.h R8, the exit rule: exit_read computes it, place_admit writes it): each VID a
	 * unicast service of P's bridge carries that P's own port, as the OLT made it, does not admit — the port that carries it
	 * first (ani), the OLT's IP-host port in P's bridge that takes it (port, 0 none: reported only), why it stays out (kept,
	 * HK_PASS = admitted) and whether the owner's entry lifted a held-back one (owner) */
	u32 nadm;
	struct pl_adm { u16 vid, port, ani; u8 kept; bool owner; } adm[PL_ADM_MAX];
} M;

/* the entry of bridge port `me47` that keeps what this compile reads of it, NULL = none (no compile, a port not in the model). The
 * rules walk the ports in order, ask several things of each and compare it with the router's: the search starts at the last one
 * found, the router's port has its own start */
static struct pl_port *port_read(u16 me47)
{
	static u32 at[2];
	u32 *a = &at[me47 == M.lan_me];
	if (!M.reading)
		return NULL;
	if (*a >= M.nport)
		*a = 0;
	for (u32 i = 0, k = *a; i < M.nport; i++) {
		if (M.port[k].me == me47) {
			*a = k;
			return &M.port[k];
		}
		if (++k == M.nport)
			k = 0;
	}
	return NULL;
}

/* the overlay was written: read every port again */
static void ports_unread(void)
{
	for (u32 i = 0; i < M.nport; i++)
		M.port[i].bcast = M.port[i].gems = M.port[i].f84 = 0;
}

static void conflict(u8 rule, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void conflict(u8 rule, const char *fmt, ...)
{
	va_list ap;
	if (g_map.nconf >= OMCID_PL_CONF_MAX)
		return;
	g_map.conf[g_map.nconf].rule = rule;
	/* whose intent (omcid_pl_map.conf's comment) */
	g_map.conf[g_map.nconf].src = rule == 7 ? OMCID_PL_BY_OWNER : (rule == 8 || rule == 0) ? OMCID_PL_BY_MODULE : OMCID_PL_BY_OLT;
	va_start(ap, fmt);
	vsnprintf(g_map.conf[g_map.nconf].text, sizeof g_map.conf[0].text, fmt, ap);
	va_end(ap);
	g_map.nconf++;
}

static void unknown(u16 cls, u16 inst, const char *field, u32 raw)
{
	if (g_map.nunk >= OMCID_PL_UNK_MAX)
		return;
	g_map.unk[g_map.nunk].cls = cls;
	g_map.unk[g_map.nunk].inst = inst;
	snprintf(g_map.unk[g_map.nunk].field, sizeof g_map.unk[0].field, "%s", field);
	g_map.unk[g_map.nunk].raw = raw;
	g_map.nunk++;
}

static struct omcid_ov *want_same(u8 op, u16 cls, u16 inst, u8 attr, const u8 *row)
{
	for (u32 i = 0; i < g_want.n; i++) {
		struct omcid_ov *e = &g_want.e[i];
		if (e->op == op && e->cls == cls && e->inst == inst &&
		    (op == OMCID_OV_ATTR ? e->attr == attr : op == OMCID_OV_ROW && !omcid_ev_row_key_cmp(e->val, row)))
			return e;
	}
	return NULL;
}

static struct omcid_ov *want_add(u8 op, u8 rule, u16 cls, u16 inst, u8 attr, const char *note)
{
	struct omcid_ov *e;
	if (g_want.n >= OMCID_OV_MAX) {
		conflict(rule, "the overlay is full (%u entries): R%u's entry for ME %u 0x%04x not placed", (unsigned)OMCID_OV_MAX,
			 (unsigned)rule, (unsigned)cls, (unsigned)inst);
		return NULL;
	}
	e = &g_want.e[g_want.n++];
	memset(e, 0, sizeof *e);
	e->op = op;
	e->rule = rule;
	e->cls = cls;
	e->inst = inst;
	e->attr = attr;
	snprintf(e->note, sizeof e->note, "%s", note ? note : "");
	return e;
}

static void want_attr(u8 rule, u16 cls, u16 inst, u8 attr, const u8 *val, u8 len, const char *note)
{
	struct omcid_ov *e = want_same(OMCID_OV_ATTR, cls, inst, attr, NULL);
	struct pl_port *p = cls == 84 ? port_read(inst) : NULL;
	if (p)
		p->f84 = 0;   /* (filter_now lays this want over the OLT's) */
	if (e) {
		e->rule = rule;
		snprintf(e->note, sizeof e->note, "%s", note ? note : "");
	} else if (!(e = want_add(OMCID_OV_ATTR, rule, cls, inst, attr, note))) {
		return;
	}
	e->len = len < OMCID_OV_VAL ? len : (u8)OMCID_OV_VAL;
	memset(e->val, 0, sizeof e->val);
	memcpy(e->val, val, e->len);
}

static void want_row(u8 rule, u16 inst, const u8 *row, const char *note)
{
	struct omcid_ov *e = want_same(OMCID_OV_ROW, 171, inst, 6, row);
	if (e) {
		e->rule = rule;
		snprintf(e->note, sizeof e->note, "%s", note ? note : "");
	} else if (!(e = want_add(OMCID_OV_ROW, rule, 171, inst, 6, note))) {
		return;
	}
	e->len = 16;
	memcpy(e->val, row, 16);
}

/* a LOCAL create (its image set by img_set / img_bytes: mec's create, hidden); ident: what it is (struct omcid_ov) */
static struct omcid_ov *want_local(u8 rule, u16 cls, u16 inst, u32 ident, const char *note)
{
	struct omcid_ov *e = want_add(OMCID_OV_LOCAL, rule, cls, inst, 0, note);
	if (e)
		e->ident = ident;
	return e;
}

/* attribute n of a LOCAL create's image (the class's own layout, big-endian as the wire) */
static void img_set(struct omcid_ov *e, u8 n, u32 v)
{
	const struct me_class *c = e ? mib_class_lookup(M.mib, e->cls) : NULL;
	const struct me_attr *at = attr_of(c, n);
	if (!at || at->offset + at->size > OMCID_OV_IMG || at->size > 4)
		return;
	for (u8 i = 0; i < at->size; i++)
		e->img[at->offset + i] = (u8)(v >> (8u * (at->size - 1u - i)));
}

static void img_bytes(struct omcid_ov *e, u8 n, const u8 *b, u32 len)
{
	const struct me_class *c = e ? mib_class_lookup(M.mib, e->cls) : NULL;
	const struct me_attr *at = attr_of(c, n);
	if (!at || at->offset + at->size > OMCID_OV_IMG || len > at->size)
		return;
	memcpy(e->img + at->offset, b, len);
}

/* a LOCAL bridge port: attributes 1-9 = <bridge> <pn> <tp> <ptr> 0 1 <span> 1 1 */
static void img_port(struct omcid_ov *e, u16 bridge, u8 pn, u8 tp, u16 ptr, u8 span)
{
	img_set(e, 1, bridge);
	img_set(e, 2, pn);
	img_set(e, 3, tp);
	img_set(e, 4, ptr);
	img_set(e, 5, 0);
	img_set(e, 6, 1);
	img_set(e, 7, span);
	img_set(e, 8, 1);
	img_set(e, 9, 1);
}

/* a LOCAL instance of this compile already holds (cls, id) */
static bool id_claimed(u16 cls, u16 id)
{
	for (u32 i = 0; i < g_want.n; i++)
		if (g_want.e[i].op == OMCID_OV_LOCAL && g_want.e[i].cls == cls && g_want.e[i].inst == id)
			return true;
	return false;
}

static u16 local_id(u16 cls, u16 base, u32 ident)
{
	const struct omcid_ov *e;
	for (u32 i = 0; (e = omcid_overlay_at(i)) != NULL; i++)
		if (e->op == OMCID_OV_LOCAL && e->cls == cls && e->ident == ident && !id_claimed(cls, e->inst))
			return e->inst;
	for (u32 id = base; id <= OMCID_OV_LOCAL_HI; id++)
		if (!mib_me_find(M.mib, cls, (u16)id) && !(cls == 47 && mib_me_find(M.mib, 84, (u16)id)) && !id_claimed(cls, (u16)id))
			return (u16)id;
	return 0;
}

/* ---- the rows of the intent ---- */
void omcid_place_row_discard_untagged(u8 row[16])
{
	static const u8 r[16] = { 0xf8, 0, 0, 0, 0xf8, 0, 0, 0, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0, 0 };   /* untagged frames: discard */
	memcpy(row, r, 16);
}

/* uvlan_set: "u" -> the untagged pass row; N -> untagged in, a tag VID N priority 0 added (TCI N * 8 + 4) */
bool omcid_place_row_untag(const struct omcid_vid_map *m, u8 row[16])
{
	static const u8 head[8] = { 0xf8, 0, 0, 0, 0xf8, 0, 0, 0 };
	u32 t;
	memcpy(row, head, 8);
	if (m->to_pcp == 15) {
		static const u8 pass[8] = { 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 };
		memcpy(row + 8, pass, 8);
		return true;
	}
	if (m->to_vid > 4094)
		return false;
	t = (u32)m->to_vid * 8u + 4u;
	row[8] = 0;
	row[9] = 0x0f;
	row[10] = 0x80;
	row[11] = 0;
	row[12] = 0;
	row[13] = 0;
	row[14] = (u8)(t >> 8);
	row[15] = (u8)t;
	return true;
}

/* vt_row: "a[@pa]:b[@pb]" -> filter: no outer, inner priority pa (8 = any) VID a; treatment: remove 1, no outer, inner
 * priority pb (8 = copy) VID b — or no tag for b = "u" (to_pcp 15) */
bool omcid_place_row_tvlan(const struct omcid_vid_map *m, u8 row[16])
{
	u32 pa = m->from_pcp < 0 ? 8u : (u32)m->from_pcp;
	u32 va = (u32)m->from_vid * 8u, vb = 0, bp = 15;
	if (omcid_vid_map_off(m) || m->from_vid > 4094)
		return false;
	if (omcid_vid_map_wrapped(m)) {
		/* "u:V.R": G.988 9.3.13 "untagged (the untagged default row's filter) -> remove none, add two tags: outer V and inner
		 * R, each with priority 0 and TPID 0x8100" — the vendor table's rule 8 ("Insert two full tags (outer=Y, inner=X)",
		 * default flow). Its upstream action is the table's own; the downstream one (both tags removed from [V, R]) is
		 * omcid_me_vlan.c's, since the table's inverse of this rule removes both tags of ANY double-tagged frame */
		u32 vo = (u32)m->to_vid * 8u + 4u, vi = (u32)m->inner * 8u + 4u;   /* (treatment TPID code 4 = 0x8100) */
		if (m->to_vid < 1 || m->to_vid > 4094 || m->inner > 4094)
			return false;
		memset(row, 0, 16);
		row[0] = 0xf8;
		row[4] = 0xf8;
		row[10] = (u8)(vo >> 8);
		row[11] = (u8)vo;
		row[14] = (u8)(vi >> 8);
		row[15] = (u8)vi;
		return true;
	}
	if (omcid_vid_map_nested(m)) {
		/* "R:S.R": G.988 9.3.13 "one tag, VID R (any priority, no TPID filter) -> remove none, add one tag S with the priority
		 * copied from the received tag and TPID 0x8100" — the router's tag kept inside S. Its upstream action is the vendor
		 * table's own; the downstream one (S removed from [S, R]) is omcid_me_vlan.c's, since the table's inverse of this rule
		 * removes S over ANY inner tag */
		u32 vs = (u32)m->to_vid * 8u + 4u;   /* (treatment TPID code 4 = 0x8100) */
		if (m->to_vid < 1 || m->to_vid > 4094 || m->from_vid < 1)
			return false;
		memset(row, 0, 16);
		row[0] = 0xf8;
		row[4] = (u8)(8u << 4 | ((va >> 12) & 0xfu));
		row[5] = (u8)(va >> 4);
		row[6] = (u8)((va & 0xfu) << 4);
		row[9] = 0x0f;
		row[13] = 0x08;
		row[14] = (u8)(vs >> 8);
		row[15] = (u8)vs;
		return true;
	}
	if (omcid_vid_map_stacked(m)) {
		u32 vs = (u32)m->outer * 8u;
		if (m->outer > 4094)
			return false;
		memset(row, 0, 16);
		row[0] = (u8)(8u << 4 | ((vs >> 12) & 0xfu));
		row[1] = (u8)(vs >> 4);
		row[2] = (u8)((vs & 0xfu) << 4);
		row[4] = (u8)(8u << 4 | ((va >> 12) & 0xfu));
		row[5] = (u8)(va >> 4);
		row[6] = (u8)((va & 0xfu) << 4);
		row[8] = 0x40;
		row[9] = 0x0f;
		row[13] = 0x0f;
		return true;
	}
	if (m->to_pcp != 15) {
		vb = (u32)m->to_vid * 8u;
		bp = m->to_pcp < 0 ? 8u : (u32)m->to_pcp;
	}
	row[0] = 0xf8;
	row[1] = row[2] = row[3] = 0;
	row[4] = (u8)(pa << 4 | ((va >> 12) & 0xfu));
	row[5] = (u8)(va >> 4);
	row[6] = (u8)((va & 0xfu) << 4);
	row[7] = 0;
	row[8] = 0x40;
	row[9] = 0x0f;
	row[10] = row[11] = row[12] = 0;
	row[13] = (u8)bp;
	row[14] = (u8)(vb >> 8);
	row[15] = (u8)vb;
	return true;
}

/* ---- the model ---- */
/* P (and the TP type / association type that name it) */
static void p_set(u16 cls, u16 inst)
{
	M.p_cls = cls;
	M.p_inst = inst;
	M.p_tp = cls == 329 ? 11 : 1;
	M.p_assoc = cls == 329 ? 10 : 2;
}

static void model_read(struct mib *mib)
{
	struct me *me;
	u16 pc = 0;
	memset(&M, 0, sizeof M);
	M.mib = mib;
	if ((me = p_default(mib, &pc)) != NULL) {
		M.has_p = true;
		M.p0_cls = pc;
		M.p0_inst = me->instance;
		p_set(pc, me->instance);   /* until the plan is read (plan_choose) */
		M.src = OMCID_PL_SRC_MODULE;   /* (no bridge yet: the plan is not read) */
	}
	for (me = olt_next(mib, 47, NULL); me; me = olt_next(mib, 47, me)) {
		struct pl_port *p;
		if (M.nport >= PL_PORTS) {
			conflict(0, "more than %u bridge ports: ME 47 0x%04x and later not read", (unsigned)PL_PORTS,
				 (unsigned)me->instance);
			break;
		}
		p = &M.port[M.nport++];
		p->me = me->instance;
		p->bridge = (u16)olt_num(me, 1);
		p->pn = (u8)olt_num(me, 2);
		p->tp = (u8)olt_num(me, 3);
		p->ptr = (u16)olt_num(me, 4);
	}
	for (me = olt_next(mib, 171, NULL); me; me = olt_next(mib, 171, me)) {
		if (M.nev >= PL_EVS)
			break;
		M.ev[M.nev].me = me->instance;
		M.ev[M.nev].assoc = (u8)olt_num(me, 1);
		M.ev[M.nev].ptr = (u16)olt_num(me, 7);
		M.nev++;
	}
}

static bool uni_side(u8 tp) { return tp == 1 || tp == 11; }
static bool ani_side(u8 tp) { return tp == 3 || tp == 5 || tp == 6; }

static const struct pl_port *port_of(u16 me47)
{
	for (u32 i = 0; i < M.nport; i++)
		if (M.port[i].me == me47)
			return &M.port[i];
	return NULL;
}

static u8 bridge_max_pn(u16 bridge)
{
	u8 pn = 0;
	for (u32 i = 0; i < M.nport; i++)
		if (M.port[i].bridge == bridge && M.port[i].pn > pn)
			pn = M.port[i].pn;
	return pn;
}

static u8 span_of(u16 bridge)
{
	struct me *b = olt_find(M.mib, 45, bridge);
	return b ? (u8)olt_num(b, 1) : 0;
}

/* ---- R1-R3, R5: which bridge port is the LAN's ---- */
static u8 gems_of(const struct pl_port *p, struct omcid_pl_gem *gem, u8 max);
static bool uni_point_has(u16 cls, u16 ptr, u16 self)
{
	u16 v;
	if (cls == 11)
		return olt_find(M.mib, 11, ptr) != NULL;
	if (cls == 329)
		return olt_find(M.mib, 329, ptr) != NULL || (M.p0_cls == 329 && omcid_place_veip_fallback(M.mib, self, ptr, &v));
	return false;
}

/* R2's / R4's test: a port on a UNI-side point the module has */
static bool r2_candidate(const struct pl_port *p)
{
	return p->tp == 1 ? uni_point_has(11, p->ptr, 0xffffu) : p->tp == 11 && uni_point_has(329, p->ptr, 0xffffu);
}

/* the LAN a point of the module is realised on (its PPTP UNI map / VEIP map): false = the module lacks it, or it maps none */
static bool point_lan(u16 cls, u16 inst, u32 *lan)
{
	struct omci_ctx *c = M.ctx ? M.ctx : M.mib->ctx;
	if (!olt_find(M.mib, cls, inst))
		return false;
	return cls == 11 ? c && omci_map_index_get(c, OMCI_MAP_PPTPETHUNI, inst, lan) == OMCI_API_SUCCESS :
	       omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, inst, lan) == OMCI_API_SUCCESS;
}

/* is a downstream broadcast GEM port behind an ANI-side port (GEM IW TP interworking option 6)? */
static bool port_bcast(const struct pl_port *q)
{
	struct pl_port *p = port_read(q->me);
	struct me *gi;
	bool is;
	if (p && p->bcast)
		return p->bcast == 2;
	gi = q->tp == 5 ? olt_find(M.mib, 266, q->ptr) : NULL;
	is = gi && olt_num(gi, 2) == 6;
	if (p)
		p->bcast = is ? 2 : 1;
	return is;
}

/* the OLT's unicast services on a bridge: its ANI-side ports on a mapper or a GEM IW TP with a GEM port behind them (a downstream
 * broadcast GEM and multicast excluded) — the Service Map's unicast services of that bridge */
static u8 bridge_unicast(u16 bridge)
{
	struct omcid_pl_gem g[OMCID_PL_GEMS];
	u32 n = 0;
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		if (q->bridge != bridge || (q->tp != 3 && q->tp != 5) || omcid_overlay_is_local(47, q->me) || port_bcast(q))
			continue;
		if (gems_of(q, g, OMCID_PL_GEMS))
			n++;
	}
	return n > 255u ? 255u : (u8)n;
}

/* the plan's points — every UNI-side bridge port of the OLT's, its kind and its bridge's unicast services */
static void plan_read(void)
{
	u32 p0lan = 0xffffffffu;
	bool p0map = M.has_p && point_lan(M.p0_cls, M.p0_inst, &p0lan);
	M.ncand = 0;
	for (u32 i = 0; i < M.nport && M.ncand < PL_PORTS; i++) {
		const struct pl_port *p = &M.port[i];
		struct pl_cand *c;
		u32 lan;
		if (!uni_side(p->tp) || omcid_overlay_is_local(47, p->me))
			continue;
		c = &M.cand[M.ncand++];
		c->me = p->me;
		c->bridge = p->bridge;
		c->cls = p->tp == 1 ? 11 : 329;
		c->inst = p->ptr;
		c->svc = bridge_unicast(p->bridge);
		c->kind = p0map && point_lan(c->cls, c->inst, &lan) && lan == p0lan ? PK_AT : r2_candidate(p) ? PK_RE : PK_ROUTE;
	}
}

static bool cand_better(const struct pl_cand *a, const struct pl_cand *b)
{
	if (a->svc != b->svc)
		return a->svc > b->svc;
	if (a->kind != b->kind)
		return a->kind < b->kind;
	if ((a->cls == M.p0_cls && a->inst == M.p0_inst) != (b->cls == M.p0_cls && b->inst == M.p0_inst))
		return a->cls == M.p0_cls && a->inst == M.p0_inst;
	return a->me < b->me;
}

/* ---- R5, THE ROUTER'S BRIDGE: the routed point's VLAN operation is the LAN's, whichever ME holds the slot ---- */
static u8 filter_of(u16 me47, u16 *vid, u8 max, bool *has);
/* the ME 171 the OLT associated with the routed point (association 2 / 10 to it, or 0 to its bridge port) — in the MIB, or (a
 * Create the module refused: its TP names no ME) in the default policy's store; NULL = none */
static bool route_ev_names(const struct me *e, const struct pl_cand *c)
{
	u8 as = (u8)olt_num(e, 1);
	u16 ptr = (u16)olt_num(e, 7);
	return (as == (c->cls == 329 ? 10 : 2) && ptr == c->inst) || (as == 0 && ptr == c->me);
}

static const struct me *route_ev(const struct pl_cand *c, bool *stored)
{
	const struct me *e;
	*stored = false;
	for (struct me *m = olt_next(M.mib, 171, NULL); m; m = olt_next(M.mib, 171, m))
		if (route_ev_names(m, c))
			return m;
	for (e = omcid_accept_created_next(171, NULL); e; e = omcid_accept_created_next(171, e))
		if (route_ev_names(e, c)) {
			*stored = true;
			return e;
		}
	return NULL;
}

static u32 route_rows(const struct me *src, bool stored, u8 (*rows)[16])
{
	const u8 *r;
	u32 n = 0, len;
	if (!stored)
		return omcid_ev_olt_rows(src->instance, rows, PL_ROWS);
	for (u32 i = 0; (r = omcid_accept_row_at(src, 6, i, &len)) != NULL; i++) {
		u32 k = 0;
		if (len != 16)
			continue;
		while (k < n && omcid_ev_row_key_cmp(rows[k], r))
			k++;
		if (omcid_ev_row_is_delete(r)) {
			if (k < n) {
				memmove(rows[k], rows[k + 1], (n - k - 1u) * 16u);
				n--;
			}
		} else if (k < n) {
			memcpy(rows[k], r, 16);
		} else if (n < PL_ROWS) {
			memcpy(rows[n++], r, 16);
		}
	}
	return n;
}

/* one of the three rows every ME 171 holds from its create (G.988 9.3.13: untagged / single- / double-tagged frames no
 * explicit row names) — by its filter, as the table merges rows */
static const u8 pl_defaults[3][16] = {
	{ 0xf8, 0, 0, 0, 0xf8, 0, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
	{ 0xf8, 0, 0, 0, 0xe8, 0, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
	{ 0xe8, 0, 0, 0, 0xe8, 0, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
};

/* ---- THE JUDGE: R5's operation laid over another point's holder is in force only where the table the LAN then
 * runs gives EVERY frame what the routed point's rows alone give ----
 * The two tables are compared as PROGRAMS — the actions their builder issues (omcid_ev_prog_over: the vendor arm's order, its
 * IOP rules, recorded, nothing written): `copy` = the point's rows on a fresh table (what the LOCAL copy runs on a free slot),
 * `over` = the holder's own rows with the point's written over them as the overlay writes them. The same program, rule for
 * rule, gives every frame the same result: in force. Otherwise every frame CLASS is walked through both (first match, as the
 * GPE: omcid_ev_prog_walk), both ways. The matcher reads a frame only through its tag count, its Ethertype class (0-5), and
 * per tag its VID and priority compared for EQUALITY with an action's filter constants; a treatment sets constants or copies a
 * field. So the classes are complete: every tag count; every Ethertype class; per tag every VID / priority any action of
 * either program names (in a filter or a treatment), plus two values none names (two, so a treatment copying one tag's value
 * into another position is told from one keeping it: the pair equal and the pair different are both walked). A frame of any
 * other value behaves as one of these with its value substituted. Refused (and said, naming the frame):
 * RB_FORM a frame leaves differently (VIDs, priorities, tag count, the added tags' TPID codes, which received tag is kept);
 * RB_TAKES a rule of the holder's own (an action the copy lacks) takes a frame, even with the same result — a row of the
 * point's compiled later (R8's identity rows) would not reach that frame on the holder; on the copy it would;
 * RB_UNSURE a walk cannot follow the frame on either side (a copy from a tag the frame lacks, a third tag; a priority the walk
 * cannot tell) unless both ran the byte-identical rule on it — cannot tell = changed;
 * RB_TPID the programs differ and a rule of either filters a TPID or the DE bit, which the walk does not model;
 * RB_ROOM a program cannot be built (a filter its builder refuses, a 65th rule, more rows than the judge holds) or more
 * frame classes than the judge walks (never a walk of part of them).
 * Behind a ME 78 (`tail`: the direction its own mode programs) the point's rows are the HEAD of the ME 78's set and the ME 78's
 * own rules follow, unmodelled: there a frame must be taken by a non-default rule of the head (else RB_UNSURE); a direction
 * the ME 78 leaves at mode 0 has no rules of its own, so the head is the whole set there. */
enum { RB_NONE = 0, RB_FORM, RB_TAKES, RB_UNSURE, RB_TPID, RB_ROOM };
struct ro_bad {
	u8 why;                            /* RB_* */
	u8 ds;                             /* the frame's direction: 0 the router's (upstream), 1 the OLT's */
	struct omcid_ev_frame f;
	u8 any_vid, any_pcp;               /* bit t: tag t's VID / priority is a value no rule names */
};
#define RO_VALS  96u
#define RO_FRAMES 2100u
struct ro_vals { u16 v[RO_VALS + 2u]; u32 nv, nvc; u8 p[10]; u32 np, npc; };

static bool ro_addv(struct ro_vals *s, u16 x)
{
	for (u32 i = 0; i < s->nv; i++)
		if (s->v[i] == x)
			return true;
	if (s->nv >= RO_VALS)
		return false;
	s->v[s->nv++] = x;
	return true;
}

static void ro_addp(struct ro_vals *s, u8 x)
{
	for (u32 i = 0; i < s->np; i++)
		if (s->p[i] == x)
			return;
	s->p[s->np++] = x;
}

/* every constant the matcher compares or a treatment sets, of every action in a list -> false: more VIDs than RO_VALS */
static bool ro_collect(const u8 (*a)[EVA_SIZE], u32 n, struct ro_vals *s)
{
	static const u8 tsel[2] = { EVA_TA, EVA_TB }, vsel[2] = { EVA_TA_VID, EVA_TB_VID };
	for (u32 i = 0; i < n; i++) {
		if (a[i][EVA_O_VID_EN] && !ro_addv(s, get_be16(a[i] + EVA_O_VID) & 0x0fffu))
			return false;
		if (a[i][EVA_I_VID_EN] && !ro_addv(s, get_be16(a[i] + EVA_I_VID) & 0x0fffu))
			return false;
		if (a[i][EVA_O_PRIO_EN])
			ro_addp(s, a[i][EVA_O_PRIO] & 7u);
		if (a[i][EVA_I_PRIO_EN])
			ro_addp(s, a[i][EVA_I_PRIO] & 7u);
		for (u32 t = 0; t < 2; t++) {
			u8 tr = a[i][tsel[t]] & 15u;
			u16 vc = get_be16(a[i] + vsel[t]) & 0x1fffu;
			if (tr <= 7)
				ro_addp(s, tr);
			if (tr <= 10 && vc <= 4094 && !ro_addv(s, vc))
				return false;
		}
	}
	return true;
}

/* the two values no rule names, after the constants (nvc / npc = the constants' count) */
static void ro_fresh(struct ro_vals *s)
{
	s->nvc = s->nv;
	s->npc = s->np;
	for (u16 x = 4094; x > 0 && s->nv < s->nvc + 2u; x--) {
		bool named = false;
		for (u32 i = 0; i < s->nvc && !named; i++)
			named = s->v[i] == x;
		if (!named)
			s->v[s->nv++] = x;
	}
	for (u8 x = 0; x < 8 && s->np < s->npc + 2u; x++) {
		bool named = false;
		for (u32 i = 0; i < s->npc && !named; i++)
			named = s->p[i] == x;
		if (!named)
			s->p[s->np++] = x;
	}
}

/* a rule that filters a TPID or the DE bit (the walk matches neither) */
static bool ro_tpid(const u8 (*a)[EVA_SIZE], u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (a[i][EVA_O_DE_EN] || a[i][EVA_O_REG_TPID] || a[i][EVA_O_IN_TPID] || a[i][EVA_I_DE_EN] || a[i][EVA_I_REG_TPID] ||
		    a[i][EVA_I_IN_TPID])
			return true;
	return false;
}

static bool ro_has(const u8 (*a)[EVA_SIZE], u32 n, const u8 *x)
{
	for (u32 i = 0; i < n; i++)
		if (!memcmp(a[i], x, EVA_SIZE))
			return true;
	return false;
}

struct ro_out { int k; struct omcid_ev_frame f; const u8 *hit; };

/* where each tag the frame leaves with comes from: added by the rule (0x100 | its TPID code) or received and kept (0x200 | its
 * position) — ev_act_treat's order */
static u32 ro_origin(const struct ro_out *o, const struct omcid_ev_frame *in, u16 sig[4])
{
	static const u8 tsel[2] = { EVA_TA, EVA_TB }, psel[2] = { EVA_TA_TPID, EVA_TB_TPID };
	u32 n = 0;
	if (!o->hit) {
		for (u8 t = 0; t < in->ntags && t < 2; t++)
			sig[n++] = (u16)(0x200u | t);
		return n;
	}
	for (u32 t = 0; t < 2; t++)
		if ((o->hit[tsel[t]] & 15u) <= 10)
			sig[n++] = (u16)(0x100u | (o->hit[psel[t]] & 7u));
	if (in->ntags >= 1 && !o->hit[EVA_OUTER_NOT_GEN])
		sig[n++] = 0x200u;
	if (in->ntags >= 2 && !o->hit[EVA_INNER_NOT_GEN])
		sig[n++] = 0x201u;
	return n;
}

static u8 ro_cmp(const struct ro_out *a, const struct ro_out *b, const struct omcid_ev_frame *in)
{
	u16 sa[4], sb[4];
	u32 na, nb;
	if (a->k <= -2 || b->k <= -2)   /* (a walk that cannot follow the frame: the same only where both ran the same rule on it) */
		return a->k == b->k && a->hit && b->hit && !memcmp(a->hit, b->hit, EVA_SIZE) ? RB_NONE : RB_UNSURE;
	if (a->k == -1 || b->k == -1)
		return a->k == b->k ? RB_NONE : RB_FORM;
	if (a->f.ntags != b->f.ntags)
		return RB_FORM;
	for (u8 t = 0; t < a->f.ntags && t < 2; t++) {
		if (a->f.vid[t] != b->f.vid[t])
			return RB_FORM;
		if (a->f.pcp[t] == OMCID_EV_PCP_UNKNOWN || b->f.pcp[t] == OMCID_EV_PCP_UNKNOWN) {
			/* a priority the walk cannot tell: the same only under the same treatment */
			if (!a->hit || !b->hit || memcmp(a->hit + EVA_TB_TPID, b->hit + EVA_TB_TPID, EVA_SIZE - EVA_TB_TPID))
				return RB_UNSURE;
		} else if (a->f.pcp[t] != b->f.pcp[t]) {
			return RB_FORM;
		}
	}
	na = ro_origin(a, in, sa);
	nb = ro_origin(b, in, sb);
	return na != nb || memcmp(sa, sb, na * sizeof sa[0]) ? RB_FORM : RB_NONE;
}

/* how `over` is read in a direction: a holder's table (its own rules may not take a frame), a ME 78's head that is the whole set
 * (mode 0 there), a ME 78's head before its own rules (only a non-default rule of the head decides) */
enum { RJ_HOLDER = 0, RJ_HEAD, RJ_TAIL };
/* one frame through both programs -> RB_* (RB_NONE: the same) */
static u8 ro_frame(const struct omcid_ev_prog *pc, const struct omcid_ev_prog *po, u8 ds, u8 how, const struct omcid_ev_frame *f)
{
	const u8 (*ao)[EVA_SIZE] = ds ? (const u8 (*)[EVA_SIZE])pc->ds : (const u8 (*)[EVA_SIZE])pc->us;
	u32 nao = ds ? pc->nds : pc->nus;
	struct ro_out a, b;
	memset(&a, 0, sizeof a);
	memset(&b, 0, sizeof b);
	a.k = omcid_ev_prog_walk(pc, ds, f, &a.f, &a.hit);
	b.k = omcid_ev_prog_walk(po, ds, f, &b.f, &b.hit);
	if (how == RJ_TAIL && (!b.hit || b.hit[EVA_DEF]))
		return RB_UNSURE;   /* (behind a ME 78's own rules: what they do is not modelled) */
	if (how == RJ_HOLDER && b.hit && !ro_has(ao, nao, b.hit))
		return RB_TAKES;
	return ro_cmp(&a, &b, f);
}

static u8 ro_judge(const struct omcid_ev_prog *pc, const struct omcid_ev_prog *po, const u8 how[2], struct ro_bad *bad)
{
	static struct ro_vals s;
	struct omcid_ev_frame f;
	for (u8 ds = 0; ds < 2; ds++) {
		const u8 (*ac)[EVA_SIZE] = ds ? (const u8 (*)[EVA_SIZE])pc->ds : (const u8 (*)[EVA_SIZE])pc->us;
		const u8 (*ao)[EVA_SIZE] = ds ? (const u8 (*)[EVA_SIZE])po->ds : (const u8 (*)[EVA_SIZE])po->us;
		u32 nc = ds ? pc->nds : pc->nus, no = ds ? po->nds : po->nus, nf;
		bad->ds = ds;
		if (how[ds] != RJ_TAIL && nc == no && !memcmp(ac, ao, nc * EVA_SIZE))
			continue;   /* the same program, rule for rule: the same result for every frame */
		if (ro_tpid(ac, nc) || ro_tpid(ao, no))
			return bad->why = RB_TPID;
		memset(&s, 0, sizeof s);
		if (!ro_collect(ac, nc, &s) || !ro_collect(ao, no, &s))
			return bad->why = RB_ROOM;
		ro_fresh(&s);
		nf = 6u * (1u + s.nv * s.np + s.nv * s.nv * s.np * s.np);
		if (nf > RO_FRAMES)
			return bad->why = RB_ROOM;
		/* single-tagged first (the services' own forms), then untagged, then double-tagged */
		for (u8 nt = 1, k = 0; k < 3; k++, nt = k == 1 ? 0 : 2)
			for (u8 e = 0; e < 6; e++)
				for (u32 v0 = 0; v0 < (nt ? s.nv : 1u); v0++)
					for (u32 p0 = 0; p0 < (nt ? s.np : 1u); p0++)
						for (u32 v1 = 0; v1 < (nt == 2 ? s.nv : 1u); v1++)
							for (u32 p1 = 0; p1 < (nt == 2 ? s.np : 1u); p1++) {
								u8 r;
								memset(&f, 0, sizeof f);
								f.ntags = nt;
								f.ety = e;
								if (nt) {
									f.vid[0] = s.v[v0];
									f.pcp[0] = s.p[p0];
								}
								if (nt == 2) {
									f.vid[1] = s.v[v1];
									f.pcp[1] = s.p[p1];
								}
								if ((r = ro_frame(pc, po, ds, how[ds], &f)) == RB_NONE)
									continue;
								bad->why = r;
								bad->f = f;
								bad->any_vid = (u8)((nt && v0 >= s.nvc ? 1u : 0u) |
										    (nt == 2 && v1 >= s.nvc ? 2u : 0u));
								bad->any_pcp = (u8)((nt && p0 >= s.npc ? 1u : 0u) |
										    (nt == 2 && p1 >= s.npc ? 2u : 0u));
								return r;
							}
	}
	return bad->why = RB_NONE;
}

/* the frame a refusal names, in words: "the router's VLAN 500 prio 5 frames", "the OLT's untagged IPv4 frames" */
static void ro_form_text(const struct ro_bad *b, char *t, u32 cap)
{
	static const char *const ety[6] = { "", " IPv4", " PPPoE", " ARP", " IPv6", " EAPOL" };
	int n = snprintf(t, cap, "%s ", b->ds ? "the OLT's" : "the router's");
	char v[2][8], p[2][4];
	for (u8 i = 0; i < 2; i++) {
		if (b->any_vid >> i & 1u)
			snprintf(v[i], sizeof v[i], "other");
		else
			snprintf(v[i], sizeof v[i], "%u", (unsigned)b->f.vid[i]);
		snprintf(p[i], sizeof p[i], "%u", (unsigned)b->f.pcp[i]);
	}
	if (b->f.ntags == 0)
		n += snprintf(t + n, cap - (u32)n, "untagged");
	else if (b->f.ntags == 1)
		n += snprintf(t + n, cap - (u32)n, "VLAN %s%s%s", v[0], b->any_pcp & 1u ? "" : " prio ", b->any_pcp & 1u ? "" : p[0]);
	else
		n += snprintf(t + n, cap - (u32)n, "VLAN %s/%s%s%s%s%s", v[0], v[1], (b->any_pcp & 3u) == 3u ? "" : " prio ",
			      (b->any_pcp & 3u) == 3u ? "" : (b->any_pcp & 1u ? "any" : p[0]), (b->any_pcp & 3u) == 3u ? "" : "/",
			      (b->any_pcp & 3u) == 3u ? "" : (b->any_pcp & 2u ? "any" : p[1]));
	if (n > 0 && (u32)n < cap)
		snprintf(t + n, cap - (u32)n, "%s frames", ety[b->f.ety < 6 ? b->f.ety : 0]);
}

enum { RO_NONE = 0, RO_COPY, RO_OVER, RO_M78, RO_REFUSED };
static bool ev_assoc_lan(struct omci_ctx *ctx, struct mib *mib, u16 self, u8 assoc, u16 ptr, u32 *lan);
/* is LAN port `lan`'s ext-VLAN slot taken by the OLT — by a ME that holds it by its own association? A LOCAL ME 171, or one of
 * the OLT's that R4 moved there, holds it by our doing: the realisation takes that back before it makes anything. Asked before
 * the realisation (*key: whoever holds it), of the OLT's own values: a bridge port's table (type 0) never takes the slot itself */
static bool olt_holds(struct mib *mib, u32 lan, u32 *key)
{
	struct omci_ctx *c = M.ctx ? M.ctx : mib->ctx;
	const struct me *me;
	u32 own;
	if (!omcid_ev_lan_held(lan, key) || omcid_overlay_is_local((u16)(*key >> 16), (u16)*key))
		return false;
	if (*key >> 16 != 171 || !(me = mib_me_find(mib, 171, (u16)*key)))
		return true;
	return olt_num(me, 1) != 0 && ev_assoc_lan(c, mib, me->instance, (u8)olt_num(me, 1), (u16)olt_num(me, 7), &own) && own == lan;
}

static u8 route_how(const struct pl_cand *c, const struct omcid_intent *in, u32 *key, struct ro_bad *bad)
{
	static u8 own[PL_ROWS][16];
	static struct omcid_ev_prog pc, po;
	const struct me *src, *h;
	bool stored;
	u32 n, lan = 0;
	u8 dsm;
	*key = 0;
	memset(bad, 0, sizeof *bad);
	if (!point_lan(M.p0_cls, M.p0_inst, &lan))
		return RO_REFUSED;
	if (!olt_holds(M.mib, lan, key))
		return RO_COPY;
	src = route_ev(c, &stored);
	n = src ? route_rows(src, stored, own) : 0;
	dsm = src ? (u8)olt_num(src, 5) : 0;   /* (the copy's and the overlay's downstream mode: c's attribute 5) */
	if (*key >> 16 == 171 && (h = olt_find(M.mib, 171, (u16)*key)) != NULL) {
		u16 hid = h->instance;
		static const u8 how[2] = { RJ_HOLDER, RJ_HOLDER };
		if (omcid_ev_prog_over(M.ctx, NULL, dsm, (const u8 (*)[16])own, n, &pc) != 0 ||
		    omcid_ev_prog_over(M.ctx, &hid, src ? dsm : (u8)olt_num(h, 5), (const u8 (*)[16])own, n, &po) != 0) {
			bad->why = RB_ROOM;
			return RO_REFUSED;
		}
		return ro_judge(&pc, &po, how, bad) ? RO_REFUSED : RO_OVER;
	}
	if (*key >> 16 == 78 && (h = olt_find(M.mib, 78, (u16)*key)) != NULL && olt_num(h, 1) <= 2 && olt_num(h, 3) <= 1) {
		u32 owner = (in->has_untag ? 1u : 0u) + (in->n_tr < OMCID_INTENT_TR_MAX ? in->n_tr : OMCID_INTENT_TR_MAX);
		u8 how[2] = { olt_num(h, 1) ? RJ_TAIL : RJ_HEAD, olt_num(h, 3) ? RJ_TAIL : RJ_HEAD };
		if (n + owner > OMCID_INTENT_TR_MAX + 1u || omcid_ev_prog_over(M.ctx, NULL, dsm, (const u8 (*)[16])own, n, &pc) != 0 ||
		    omcid_ev_prog_rows(M.ctx, (const u8 (*)[16])own, n, &po) != 0) {
			bad->why = RB_ROOM;   /* (the merge holds the owner's rows and c's: no room; or a row its builder refuses) */
			return RO_REFUSED;
		}
		return ro_judge(&pc, &po, how, bad) ? RO_REFUSED : RO_M78;
	}
	bad->why = RB_ROOM;
	return RO_REFUSED;
}

/* the conflict of a routed point whose VLAN operation cannot be the LAN's (the plan's choice falls back to the module's own
 * points: what reaches the router then is said per service). 128 bytes, the frame last: the longest form ("the router's VLAN
 * other/other prio 5/7 PPPoE frames", 51) fits every text */
static void route_refused(const struct pl_cand *c, u32 key, const struct ro_bad *bad)
{
	char pt[48], form[64];
	snprintf(pt, sizeof pt, "bridge 0x%04x (%s 0x%04x)", (unsigned)c->bridge, c->cls == 329 ? "VEIP" : "UNI", (unsigned)c->inst);
	ro_form_text(bad, form, sizeof form);
	if (!key)
		conflict(5, "%s not routed: the router point is on no LAN port yet", pt);
	else if (bad->why == RB_FORM)
		conflict(5, "%s not routed: its rules over ME %u 0x%04x change %s", pt, (unsigned)(key >> 16),
			 (unsigned)(key & 0xffffu), form);
	else if (bad->why == RB_TAKES)
		conflict(5, "%s not routed: ME %u 0x%04x has a rule for %s", pt, (unsigned)(key >> 16), (unsigned)(key & 0xffffu),
			 form);
	else if (bad->why == RB_UNSURE)
		conflict(5, "%s not routed: ME %u 0x%04x, result unknown for %s", pt, (unsigned)(key >> 16),
			 (unsigned)(key & 0xffffu), form);
	else if (bad->why == RB_TPID)
		conflict(5, "%s not routed: ME %u 0x%04x filters a TPID or DE bit (result unknown)", pt, (unsigned)(key >> 16),
			 (unsigned)(key & 0xffffu));
	else
		conflict(5, "%s not routed: ME %u 0x%04x holds the router port's VLAN slot and cannot take its rules", pt,
			 (unsigned)(key >> 16), (unsigned)(key & 0xffffu));
}

/* what the last compile of this MIB chose: the LAN owner R1 answers for, and the choice the hysteresis keeps */
static struct {
	bool valid;
	u32 gen;
	bool has_owner;
	u16 owner;                         /* the LAN port it named (the OLT's, or a LOCAL one) */
	bool has_pick;
	u16 pick, bridge;                  /* the plan's point it followed: the OLT's UNI-side port and its bridge */
	bool traffic;                      /* traffic has passed on that bridge's services (sticky for this choice) */
} g_dec;
static struct { bool any; u32 gen; u16 bp; } g_bound;   /* the port that last wrote the LAN port's own row */

/* has traffic passed on a bridge's unicast services? Their GEM ports' frame counters, both ways, the current and the previous
 * interval (read, never cleared: reset 0). The compile's only driver read, made only when a later plan would move a choice */
static bool bridge_traffic(u16 bridge)
{
	struct omci_ctx *c = M.ctx ? M.ctx : M.mib->ctx;
	struct omcid_pl_gem g[OMCID_PL_GEMS];
	if (!c)
		return false;
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		u8 n;
		if (q->bridge != bridge || (q->tp != 3 && q->tp != 5) || omcid_overlay_is_local(47, q->me) || port_bcast(q))
			continue;
		n = gems_of(q, g, OMCID_PL_GEMS);
		for (u8 k = 0; k < n; k++) {
			u32 v = 0;
			if (omci_qos_map_index_get(c, QOS_MAP_GEMCTP, g[k].ctp, &v) != OMCI_API_SUCCESS)
				continue;
			for (int cur = 1; cur >= 0; cur--) {
				u64 tx = 0, rx = 0;
				if (omci_api_gem_port_pmhd_cnt_get(c, v & 0xffffu, false, cur != 0, &tx, &rx, NULL, NULL, NULL) == 0 &&
				    (tx || rx))
					return true;
			}
		}
	}
	return false;
}

static void plan_choose(const struct omcid_intent *in)
{
	const struct pl_cand *best = NULL, *judged = NULL;   /* the candidate route_how last judged, its answer and key: route_how */
	u32 key = 0;                                          /* reads only the MIB, the overlay and the intent, none of which the */
	u8 ro = RO_NONE;                                      /* choice below changes — one judgement per candidate (an outside */
	struct ro_bad bad;                                    /* review, 2026-11: the same `best` was walked twice) */
	M.pick = NULL;
	M.held = false;
	M.route = RO_NONE;
	M.route_key = 0;
	for (u32 i = 0; i < M.ncand; i++)
		if (!best || cand_better(&M.cand[i], best))
			best = &M.cand[i];
	if (best && best->svc && best->kind == PK_ROUTE) {
		judged = best;
		ro = route_how(best, in, &key, &bad);
	}
	if (judged && ro == RO_REFUSED) {
		route_refused(best, key, &bad);
		best = NULL;
		for (u32 i = 0; i < M.ncand; i++)   /* the best of the module's own points */
			if (M.cand[i].kind != PK_ROUTE && (!best || cand_better(&M.cand[i], best)))
				best = &M.cand[i];
	}
	if (best && !best->svc && best->kind == PK_ROUTE)
		best = NULL;   /* only points the module lacks, none with a service: the OLT is building its line its own way */
	if (g_dec.valid && g_dec.gen == M.mib->gen && g_dec.has_pick && (!best || best->me != g_dec.pick)) {
		const struct pl_cand *prev = NULL;
		for (u32 i = 0; i < M.ncand && !prev; i++)
			if (M.cand[i].me == g_dec.pick && M.cand[i].bridge == g_dec.bridge && M.cand[i].svc)
				prev = &M.cand[i];
		bool ok = prev && prev->kind != PK_ROUTE;
		if (prev && !ok) {
			judged = prev;
			ro = route_how(prev, in, &key, &bad);
			ok = ro == RO_COPY;
		}
		if (ok && (g_dec.traffic || bridge_traffic(prev->bridge))) {
			g_dec.traffic = true;
			best = prev;
			M.held = true;
		}
	}
	M.pick = best;
	if (best && best->svc && best->kind == PK_ROUTE) {   /* (never RO_REFUSED here: a refused one was not kept) */
		if (best != judged) {
			judged = best;
			ro = route_how(best, in, &key, &bad);
		}
		M.route = ro;
		M.route_key = key;
	}
	if (best && best->kind == PK_AT)
		p_set(best->cls, best->inst);
	else if (M.has_p)
		p_set(M.p0_cls, M.p0_inst);
	M.src = best && best->svc ? (best->kind == PK_AT ? OMCID_PL_SRC_PLAN : OMCID_PL_SRC_ROUTED) : OMCID_PL_SRC_MODULE;
}

static void place_lan(void)
{
	const struct pl_cand *c = M.pick;
	if (c && c->kind == PK_AT) {
		M.has_lan = true;
		M.lan_me = c->me;
		M.lan_bridge = c->bridge;
		M.lan_rule = 1;
		return;
	}
	if (c && c->kind == PK_RE) {
		/* R2: the port is realised at P (ME 47 attrs 3 / 4); its own point is the module's, so the OLT's value stays
		 * realisable when the override goes */
		u8 v[2] = { (u8)(M.p_inst >> 8), (u8)M.p_inst };
		char note[OMCID_OV_NOTE];
		snprintf(note, sizeof note, "bridge port 0x%04x (TP %s 0x%04x) placed at the router point", (unsigned)c->me,
			 c->cls == 329 ? "VEIP" : "PPTP", (unsigned)c->inst);
		want_attr(2, 47, c->me, 3, &M.p_tp, 1, note);
		want_attr(2, 47, c->me, 4, v, 2, note);
		M.has_lan = true;
		M.lan_me = c->me;
		M.lan_bridge = c->bridge;
		M.lan_rule = 2;
		return;
	}
	/* R3: no port on a UNI-side point at all — ours, in the bridge that carries the ANI ports (the most of them). R5: the OLT's
	 * services are on a point the module lacks — ours, in that point's bridge (the OLT's own port there is never realised: its
	 * TP names no ME). The OLT made UNI-side ports only on points the module lacks, none with a service: it is building the
	 * line its own way — nothing placed */
	if (!c && M.ncand)
		return;
	{
		u16 best = 0;
		u32 bestn = 0;
		u16 id;
		u8 rule = c ? 5 : 3;
		struct omcid_ov *e;
		if (c) {
			best = c->bridge;
			bestn = c->svc;
		}
		for (struct me *b = c ? NULL : olt_next(M.mib, 45, NULL); b; b = olt_next(M.mib, 45, b)) {
			u32 n = 0;
			for (u32 i = 0; i < M.nport; i++)
				if (M.port[i].bridge == b->instance && ani_side(M.port[i].tp))
					n++;
			if (n > bestn) {
				bestn = n;
				best = b->instance;
			}
		}
		if (!bestn)
			return;
		id = local_id(47, PL_LOCAL_R3, (u32)M.p_tp << 16 | best);
		if (!id) {
			conflict(rule, "no free LOCAL ME 47 id: the router point gets no bridge port");
			return;
		}
		{
			u8 pn = bridge_max_pn(best);
			char note[OMCID_OV_NOTE];
			pn = pn >= 255 ? 255 : (u8)(pn + 1u);
			if (c)
				snprintf(note, sizeof note, "the router point's bridge port (the OLT's services are on %s 0x%04x)",
					 c->cls == 329 ? "VEIP" : "UNI", (unsigned)c->inst);
			else
				snprintf(note, sizeof note, "the router point's bridge port (the OLT made none on a UNI-side point)");
			e = want_local(rule, 47, id, (u32)M.p_tp << 16 | best, note);
			img_port(e, best, pn, M.p_tp, M.p_inst, span_of(best));
			/* (the port is in the model from here: a later LOCAL port numbers after it) */
			if (M.nport < PL_PORTS) {
				M.port[M.nport].me = id;
				M.port[M.nport].bridge = best;
				M.port[M.nport].pn = pn;
				M.port[M.nport].tp = M.p_tp;
				M.port[M.nport].ptr = M.p_inst;
				M.nport++;
			}
		}
		M.has_lan = true;
		M.lan_me = id;
		M.lan_bridge = best;
		M.lan_rule = rule;
	}
}

/* is ME 171 `e` associated with P (by its OLT values)? */
static bool ev_at_p(const struct pl_ev *e)
{
	u16 v;
	if (e->assoc == M.p_assoc && e->ptr == M.p_inst)
		return true;
	if (e->assoc == 10 && M.p_cls == 329 && !mib_me_find(M.mib, 329, e->ptr) &&
	    omcid_place_veip_fallback(M.mib, e->me, e->ptr, &v) && v == M.p_inst) {
		conflict(4, "ext-VLAN 0x%04x names VEIP 0x%04x, which the module lacks: bound to its VEIP 0x%04x", (unsigned)e->me,
			 (unsigned)e->ptr, (unsigned)v);
		return true;
	}
	if (e->assoc == 0) {
		const struct pl_port *p = port_of(e->ptr);
		return p && p->tp == M.p_tp && p->ptr == M.p_inst;
	}
	return false;
}

static bool ev_uni_side(const struct pl_ev *e)
{
	if (e->assoc == 2 || e->assoc == 10)
		return uni_point_has(e->assoc == 2 ? 11 : 329, e->ptr, e->me);
	if (e->assoc == 0) {
		const struct pl_port *p = port_of(e->ptr);
		return p && r2_candidate(p);
	}
	return false;
}

/* R4: P's ext-VLAN ME */
static void place_ext_vlan(void)
{
	const struct pl_ev *at = NULL, *cand = NULL;
	u32 lan = 0, key = 0;
	bool held = point_lan(M.p_cls, M.p_inst, &lan) && omcid_ev_lan_held(lan, &key);
	for (u32 i = 0; i < M.nev; i++) {
		bool holds = held && key == omci_ext_vlan_key(171, M.ev[i].me);   /* (of two of the OLT's there: the one in force) */
		if ((!at || holds) && ev_at_p(&M.ev[i]))
			at = &M.ev[i];
		if (!cand && ev_uni_side(&M.ev[i]))
			cand = &M.ev[i];
	}
	if (at) {
		M.has_p171 = true;
		M.p171 = at->me;
		return;
	}
	if (cand) {
		u8 v[2] = { (u8)(M.p_inst >> 8), (u8)M.p_inst };
		char note[OMCID_OV_NOTE];
		snprintf(note, sizeof note, "ext-VLAN 0x%04x (association %u -> 0x%04x) placed at the router point",
			 (unsigned)cand->me, (unsigned)cand->assoc, (unsigned)cand->ptr);
		want_attr(4, 171, cand->me, 1, &M.p_assoc, 1, note);
		want_attr(4, 171, cand->me, 7, v, 2, note);
		M.has_p171 = true;
		M.p171 = cand->me;
	}
}

static void row_model(const u8 *row, u8 rule);
/* P's rows as the OLT wrote them (none for a LOCAL ME 171) */
static void rows_read(void)
{
	static u8 rows[PL_ROWS][16];
	u32 n;
	M.nrow = 0;
	if (!M.has_p171 || M.p171_local)
		return;
	n = omcid_ev_olt_rows(M.p171, rows, PL_ROWS);
	for (u32 i = 0; i < n; i++) {
		memcpy(M.row[M.nrow], rows[i], 16);
		M.row_rule[M.nrow] = 0;
		M.nrow++;
	}
	/* (a table on a model's sink has none until R4 moves it to P: it gets the create's defaults with that) */
	for (u32 d = 0; !n && d < 3u; d++)
		row_model(pl_defaults[d], 0);
	memcpy(M.row0, M.row, sizeof M.row0);
	M.nrow0 = M.nrow;
}

static bool row_held(const u8 *row)
{
	for (u32 i = 0; i < M.nrow; i++)
		if (!memcmp(M.row[i], row, 16))
			return true;
	return false;
}

/* a row the overlay puts on P: replaces the model's row of the same filter (8 bytes) or is added */
static void row_model(const u8 *row, u8 rule)
{
	for (u32 i = 0; i < M.nrow; i++)
		if (!memcmp(M.row[i], row, 8)) {
			memcpy(M.row[i], row, 16);
			M.row_rule[i] = rule;
			return;
		}
	if (M.nrow < PL_ROWS) {
		memcpy(M.row[M.nrow], row, 16);
		M.row_rule[M.nrow] = rule;
		M.nrow++;
	}
}

/* the LAN port P is mapped to (the PPTP UNI map, or the VEIP map): false = not mapped (yet) */
static bool p_lan(u32 *lan)
{
	struct omci_ctx *c = M.ctx ? M.ctx : M.mib->ctx;
	if (!M.has_p)
		return false;
	return M.p_cls == 11 ? c && omci_map_index_get(c, OMCI_MAP_PPTPETHUNI, M.p_inst, lan) == OMCI_API_SUCCESS :
	       omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, M.p_inst, lan) == OMCI_API_SUCCESS;
}

static void intent_why(const struct omcid_intent *in, const char *reason, const char *fmt, ...) ATTR_PRINTF(3, 4);
static void intent_why(const struct omcid_intent *in, const char *reason, const char *fmt, ...)
{
	char b[sizeof g_map.untag_st.why];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	if (in->has_untag) {
		snprintf(g_map.untag_st.why, sizeof g_map.untag_st.why, "%s", b);
		g_map.untag_st.reason = reason;
	}
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++) {
		snprintf(g_map.tr_st[i].why, sizeof g_map.tr_st[i].why, "%s", b);
		g_map.tr_st[i].reason = reason;
	}
}

/* a local setting's state: its code and its sentence together */
static void st_why(struct omcid_pl_local *st, const char *reason, const char *fmt, ...) ATTR_PRINTF(3, 4);
static void st_why(struct omcid_pl_local *st, const char *reason, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(st->why, sizeof st->why, fmt, ap);
	va_end(ap);
	st->reason = reason;
}

/* ... and the management VLAN's */
static void mgmt_why(const char *reason, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void mgmt_why(const char *reason, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(g_map.mgmt_st.why, sizeof g_map.mgmt_st.why, fmt, ap);
	va_end(ap);
	g_map.mgmt_st.reason = reason;
}

static u32 route_n;
static u8 route_own[PL_ROWS][16];   /* the routed point's rows, as route_rows read them */

/* the model's rows (M.row): the three a ME 171 holds from its create, then `rows` merged in (row_model) */
static void rows_created(const u8 (*rows)[16], u32 n)
{
	M.nrow = 0;
	for (u32 d = 0; d < 3u; d++)
		row_model(pl_defaults[d], 0);
	for (u32 i = 0; i < n; i++)
		row_model(rows[i], 0);
}

static void place_route_ev(void)
{
	const struct me *src, *h = NULL;
	struct omcid_ov *e = NULL;
	char note[OMCID_OV_NOTE];
	u8 b[24], o[24];
	bool stored;
	u16 id = 0;
	route_n = 0;
	if (!M.pick || M.lan_rule != 5)
		return;
	if (!(src = route_ev(M.pick, &stored))) {
		/* the OLT made no VLAN operation there: frames cross P unchanged (R7 may still place the intent's) — over a holder, its
		 * own rows are what they cross (route_how's judge proved they leave every frame as it is): the model, no operation */
		if (M.route == RO_OVER && (h = olt_find(M.mib, 171, (u16)M.route_key)) != NULL) {
			M.has_p171 = true;
			M.p171 = h->instance;
			M.p171_local = false;
			rows_created(NULL, 0);
			memcpy(M.row0, M.row, sizeof M.row0);
			M.nrow0 = 0;   /* (the OLT's own operation for that point: none — the map's plan.olt) */
		}
		return;
	}
	route_n = route_rows(src, stored, route_own);
	if (M.route == RO_M78) {
		u32 lan = 0;
		(void)point_lan(M.p0_cls, M.p0_inst, &lan);
		M.has_m78 = true;
		M.m78 = (u16)M.route_key;
		M.m78_lan = lan;
		M.nm78 = 0;   /* (the owner's rows first: m78_route_rows adds these after them) */
	} else if (M.route == RO_OVER) {
		h = olt_find(M.mib, 171, (u16)M.route_key);
		if (!h)
			return;
		id = h->instance;
		snprintf(note, sizeof note, "the VLAN operation of %s 0x%04x (ME 171 0x%04x) over ME 171 0x%04x",
			 M.pick->cls == 329 ? "VEIP" : "UNI", (unsigned)M.pick->inst, (unsigned)src->instance, (unsigned)id);
	} else {
		id = local_id(171, PL_LOCAL_P171, (u32)M.p_assoc << 16 | M.p_inst);
		if (!id) {
			conflict(5, "no free LOCAL ME 171 id: the VLAN operation of %s 0x%04x is not realised at the router point",
				 M.pick->cls == 329 ? "VEIP" : "UNI", (unsigned)M.pick->inst);
			return;
		}
		snprintf(note, sizeof note, "the VLAN operation of %s 0x%04x (ME 171 0x%04x) at the router point",
			 M.pick->cls == 329 ? "VEIP" : "UNI", (unsigned)M.pick->inst, (unsigned)src->instance);
		e = want_local(5, 171, id, (u32)M.p_assoc << 16 | M.p_inst, note);
		img_set(e, 1, M.p_assoc);
		img_set(e, 7, M.p_inst);
	}
	if (id) {
		static const u8 an[4] = { 3, 4, 5, 8 }, as[4] = { 2, 2, 1, 24 };
		for (u32 k = 0; k < 4; k++) {
			if (!attr_of(src->cls, an[k]))
				continue;
			olt_bytes(src, an[k], b, as[k]);
			if (h) {
				olt_bytes(h, an[k], o, as[k]);
				if (!memcmp(o, b, as[k]))
					continue;   /* (the holder has it already: no entry) */
			}
			want_attr(5, 171, id, an[k], b, as[k], note);
		}
	}
	/* the model of the rows the LAN runs: P's — the create's three defaults, then c's in place (over a holder too: its rows
	 * give every frame what c's give, route_how's judge); a row the table holds already, byte for byte, is not written */
	static u8 hold[PL_ROWS][16];
	u32 nh = h ? omcid_ev_olt_rows(h->instance, hold, PL_ROWS) : 0;
	rows_created(NULL, 0);
	if (h) {
		M.has_p171 = true;
		M.p171 = id;
		M.p171_local = false;
	} else if (id) {
		M.has_p171 = true;
		M.p171 = id;
		M.p171_local = true;
	}
	for (u32 i = 0; i < route_n; i++) {
		struct omcid_ev_fields f;
		bool there = false;
		for (u32 k = 0; k < nh && !there; k++)
			there = !memcmp(hold[k], route_own[i], 16);
		if (id && !(h ? there : row_held(route_own[i])))
			want_row(5, id, route_own[i], note);
		row_model(route_own[i], 0);
		omcid_ev_row_decode(route_own[i], &f);
		if (f.pad)
			unknown(171, src->instance, "row padding", f.pad);   /* R6's per-port binding is not made on a routed copy */
	}
	/* (the OLT's own operation for that point: the map's plan.olt — its rows alone, over the create's defaults) */
	{
		u32 n0 = M.nrow;
		static u8 keep[PL_ROWS][16];
		static u8 krule[PL_ROWS];
		memcpy(keep, M.row, sizeof keep);
		memcpy(krule, M.row_rule, sizeof krule);
		rows_created((const u8 (*)[16])route_own, route_n);
		memcpy(M.row0, M.row, sizeof M.row0);
		M.nrow0 = M.nrow;
		memcpy(M.row, keep, sizeof keep);
		memcpy(M.row_rule, krule, sizeof krule);
		M.nrow = n0;
	}
}

static void m78_route_rows(void)
{
	if (M.route != RO_M78 || !M.has_m78)
		return;
	for (u32 i = 0; i < route_n; i++) {
		bool owned = false;
		for (u32 k = 0; k < M.nm78 && !owned; k++)
			owned = !omcid_ev_row_key_cmp(M.m78_rows[k], route_own[i]);
		if (!owned && M.nm78 < OMCID_INTENT_TR_MAX + 1)
			memcpy(M.m78_rows[M.nm78++], route_own[i], 16);
	}
}

static bool port_takes(u16 me47, u16 t);
static bool port_takes_v(u16 me47, s32 t);
static bool m78_holds(const u8 *row);
static bool m78_in_force(void);
static s32 olt_side(const struct omcid_vid_map *m);
static u8 filter_of(u16 me47, u16 *vid, u8 max, bool *has);
static bool rows_take(u16 vid, bool olt);
static bool port_filter(u16 me47, u16 *v, u8 *n, u16 *mask, u8 *fl);
static bool port_any(u16 me47);
static u32 r6_takers(u16 t);
static bool r6_bound(u16 me47);
static bool filter_now(u16 me47, u8 list[24], u8 *cnt, u8 *op);
#define PL_OUT_UNTAGGED (-1)   /* leaves untagged */
#define PL_OUT_DISCARD  (-2)
#define PL_OUT_OTHER    (-3)   /* another shape (a second tag, a copied VID with no tag to copy) */
#define PL_OUT_UNKNOWN  (-4)   /* no state to walk (another ME holds P's slot, P not mapped yet, a ME 78 rule not the owner's) */
/* the row of P's (M.row) a frame from the router takes: untagged (vid < 0) or single-tagged VID vid with priority 0, of
 * Ethertype class ety (G.988 9.3.13: 0 any, 1 IPoE, 2 PPPoE, 3 ARP, 4 IPv6). The most specific filter first — a VID over any
 * VID, a priority over any priority, an Ethertype over none — then the default row of its tag count. -1 = no row */
static int row_take(s32 vid, u8 ety)
{
	int best = -1, bscore = -1, dflt = -1;
	for (u32 r = 0; r < M.nrow; r++) {
		struct omcid_ev_fields f;
		int sc = 0;
		omcid_ev_row_decode(M.row[r], &f);
		if (f.f_o_prio != 15 || (f.f_ety && f.f_ety != ety))
			continue;
		if (vid < 0) {
			if (f.f_i_prio != 15)
				continue;
			sc = f.f_ety ? 1 : 0;
			if (!f.f_ety) {
				dflt = (int)r;
				continue;
			}
		} else {
			if (f.f_i_prio == 15)
				continue;
			if (f.f_i_prio == 14) {
				dflt = (int)r;
				continue;
			}
			if (f.f_i_prio != 8 && f.f_i_prio != 0)
				continue;
			if (f.f_i_vid != 4096 && (s32)f.f_i_vid != vid)
				continue;
			sc = (f.f_i_vid != 4096 ? 4 : 0) + (f.f_i_prio != 8 ? 2 : 0) + (f.f_ety ? 1 : 0);
		}
		if (sc > bscore) {
			bscore = sc;
			best = (int)r;
		}
	}
	return best >= 0 ? best : dflt;
}

/* what row r does to that frame: a VID, PL_OUT_UNTAGGED, PL_OUT_DISCARD or PL_OUT_OTHER */
static s32 row_out(int r, s32 vid)
{
	struct omcid_ev_fields f;
	if (r < 0)
		return vid < 0 ? PL_OUT_UNTAGGED : vid;
	omcid_ev_row_decode(M.row[r], &f);
	if (f.t_remove == 3)
		return PL_OUT_DISCARD;
	if (f.t_o_prio != 15)
		return PL_OUT_OTHER;
	if (vid < 0)
		return f.t_i_prio == 15 ? PL_OUT_UNTAGGED : f.t_i_vid < 4096 ? (s32)f.t_i_vid : PL_OUT_OTHER;
	if (!f.t_remove)
		return f.t_i_prio == 15 ? vid : PL_OUT_OTHER;
	if (f.t_i_prio == 15)
		return PL_OUT_UNTAGGED;
	return f.t_i_vid < 4096 ? (s32)f.t_i_vid : f.t_i_vid == 4096 ? vid : PL_OUT_OTHER;
}

/* a unicast port of P's bridge (the OLT's mapper / GEM IW TP, not a downstream broadcast GEM, with a GEM port) */
static bool unicast_port(const struct pl_port *q)
{
	struct omcid_pl_gem g[OMCID_PL_GEMS];
	struct pl_port *p;
	bool has;
	if (q->bridge != M.lan_bridge || (q->tp != 3 && q->tp != 5) || (!q->own && omcid_overlay_is_local(47, q->me)) || port_bcast(q))
		return false;
	p = port_read(q->me);
	if (p && p->gems)
		return p->gems == 2;
	has = gems_of(q, g, OMCID_PL_GEMS) > 0;
	if (p)
		p->gems = has ? 2 : 1;
	return has;
}

/* does what the router point sends (ov: a VID, or untagged) reach a unicast service of P's bridge (P's own port admits it —
 * its ME 84 sees the treated frame — and the service's port takes it)? */
static bool svc_takes(s32 ov)
{
	if (ov == PL_OUT_DISCARD || ov == PL_OUT_OTHER || !port_takes_v(M.lan_me, ov))
		return false;
	for (u32 i = 0; i < M.nport; i++)
		if (unicast_port(&M.port[i]) && port_takes_v(M.port[i].me, ov))
			return true;
	return false;
}

/* R9: P's untagged rule as the OLT made it reaches a service (the plain untagged row, or one for IPoE / PPPoE frames: what a
 * router's DHCP / PPPoE request is); *ov = what the plain row sends the OLT */
static bool untag_reaches(s32 *ov)
{
	static const u8 ety[3] = { 0, 1, 2 };
	bool any = false;
	*ov = row_out(row_take(-1, 0), -1);
	for (u32 k = 0; k < 3; k++)
		any = any || svc_takes(row_out(row_take(-1, ety[k]), -1));
	return any;
}

/* an OLT ME 78 runs P's VLAN operation (place_intent_rows' test): the OLT's rule stands for the untagged frames too */
static const struct me *p_me78(void)
{
	for (struct me *t = olt_next(M.mib, 78, NULL); t; t = olt_next(M.mib, 78, t)) {
		u8 as = (u8)olt_num(t, 4);
		u16 ptr = (u16)olt_num(t, 5);
		if ((as == 10 && M.p_cls == 11 && ptr == M.p_inst) || (as == 11 && M.p_cls == 329 && ptr == M.p_inst) ||
		    (as == 3 && M.has_lan && ptr == M.lan_me))
			return t;
	}
	return NULL;
}

static void place_untag_choice(const struct omcid_intent *in)
{
	struct omcid_pl_untag *u = &g_map.ut;
	const struct me *t78;
	s32 ov = OMCID_PL_VID_NULL;
	bool reach;
	u->source = OMCID_PL_UT_NONE;
	u->vid = OMCID_PL_VID_NULL;
	u->pcp = -1;
	if (!M.has_lan) {
		snprintf(u->why, sizeof u->why, "the router's port is on no bridge of the OLT's yet");
		return;
	}
	if (!M.has_p171 && (t78 = p_me78()) != NULL) {
		u->source = OMCID_PL_UT_OLT;
		snprintf(u->why, sizeof u->why, "the OLT sets the router port's VLAN handling with the older VLAN tagging ME 78 (0x%04x)",
			 (unsigned)t78->instance);
		return;
	}
	if (in->has_untag) {
		u->source = OMCID_PL_UT_OWNER;
		u->vid = in->untag.to_pcp == 15 ? OMCID_PL_VID_UNTAGGED : (s32)in->untag.to_vid;
		u->pcp = in->untag.to_pcp == 15 ? -1 : in->untag.to_pcp;
		snprintf(u->why, sizeof u->why, "the PVID setting decides");
		return;
	}
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if (omcid_vid_map_wrapped(&in->tr[i])) {
			/* the owner's u:V.R pair: the OLT receives them as [V, R] — olt_vid V, the outer tag */
			u->source = OMCID_PL_UT_OWNER;
			u->vid = (s32)in->tr[i].to_vid;
			u->pcp = in->tr[i].to_pcp;
			snprintf(u->why, sizeof u->why, "the VLAN translation pair u:%u.%u decides: inside VLAN %u as VLAN %u",
				 (unsigned)in->tr[i].to_vid, (unsigned)in->tr[i].inner, (unsigned)in->tr[i].to_vid, (unsigned)in->tr[i].inner);
			return;
		}
	reach = !M.has_p171 ? svc_takes(PL_OUT_UNTAGGED) : untag_reaches(&ov);
	if (!M.has_p171)
		ov = PL_OUT_UNTAGGED;
	u->source = OMCID_PL_UT_OLT;
	u->vid = ov >= 0 || ov == PL_OUT_UNTAGGED ? ov : OMCID_PL_VID_NULL;
	if (reach)
		snprintf(u->why, sizeof u->why, "the OLT's own rule for untagged frames reaches a service");
	else if (!M.has_p171)
		snprintf(u->why, sizeof u->why, "no VLAN operation at the router's port: untagged frames cross unchanged, and no service "
			 "of the OLT's takes them; the OLT's VLANs reach the router as it sent them");
	else
		snprintf(u->why, sizeof u->why, "as the OLT set up the router's port: its rule for untagged frames reaches no service; "
			 "the OLT's VLANs reach the router as it sent them");
}

_Static_assert(OMCID_EV_OWN_MAX == OMCID_INTENT_TR_MAX + 1u, "the uvlan row and every tvlan row");
static struct { bool valid; u32 gen; u16 inst; u32 n, ndrop; u8 rows[OMCID_EV_OWN_MAX][16]; u16 drop[OMCID_INTENT_TR_MAX]; }
	g_own, g_own_done;

u32 omcid_place_owner_rows(const struct mib *mib, u16 inst, u8 (*rows)[16], u32 max)
{
	u32 n;
	if (!g_own.valid || !mib || mib->gen != g_own.gen || inst != g_own.inst)
		return 0;
	n = g_own.n < max ? g_own.n : max;
	memcpy(rows, g_own.rows, n * 16u);
	return n;
}

/* the VLANs the owner turned off that this compile cuts on ME 171 inst (omcid_place.h) */
u32 omcid_place_owner_drops(const struct mib *mib, u16 inst, u16 *vids, u32 max)
{
	u32 n;
	if (!g_own.valid || !mib || mib->gen != g_own.gen || inst != g_own.inst)
		return 0;
	n = g_own.ndrop < max ? g_own.ndrop : max;
	memcpy(vids, g_own.drop, n * sizeof vids[0]);
	return n;
}

static struct { u32 n; u8 rows[OMCID_INTENT_TR_MAX][16]; } g_outer;
static struct { bool on; u32 lan; } g_outer_lan;

bool omcid_place_outer_row(const u8 *row, u16 *outer, u16 *inner)
{
	for (u32 i = 0; i < g_outer.n; i++)
		if (!memcmp(g_outer.rows[i], row, 16)) {
			struct omcid_ev_fields f;
			omcid_ev_row_decode(row, &f);
			if (outer)
				*outer = f.f_o_vid;
			if (inner)
				*inner = f.f_i_vid;
			return true;
		}
	return false;
}

static void outer_row(const u8 *row)
{
	if (g_outer.n < OMCID_INTENT_TR_MAX && !omcid_place_outer_row(row, NULL, NULL))
		memcpy(g_outer.rows[g_outer.n++], row, 16);
}

/* the owner's outer tag S over operator VID v (a "S.V:V" pair: omng_intent.c leaves one per VLAN); 0 = none. placed: only one
 * local_judge found in force */
static u16 owner_outer(const struct omcid_intent *in, s32 v, bool placed)
{
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if (omcid_vid_map_stacked(&in->tr[i]) && (s32)in->tr[i].to_vid == v && (!placed || (g_map.tr_placed & (1u << i))))
			return in->tr[i].outer;
	return 0;
}

static struct { u32 n; u8 rows[OMCID_INTENT_TR_MAX][16]; } g_nested;

bool omcid_place_nested_row(const u8 *row, u16 *outer, u16 *inner)
{
	for (u32 i = 0; i < g_nested.n; i++)
		if (!memcmp(g_nested.rows[i], row, 16)) {
			struct omcid_ev_fields f;
			omcid_ev_row_decode(row, &f);
			if (outer)
				*outer = f.t_i_vid;
			if (inner)
				*inner = f.f_i_vid;
			return true;
		}
	return false;
}

static void nested_row(const u8 *row)
{
	if (g_nested.n < OMCID_INTENT_TR_MAX && !omcid_place_nested_row(row, NULL, NULL))
		memcpy(g_nested.rows[g_nested.n++], row, 16);
}

static int owner_nested(const struct omcid_intent *in, s32 v, bool placed)
{
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if (omcid_vid_map_nested(&in->tr[i]) && (s32)in->tr[i].to_vid == v && (!placed || (g_map.tr_placed & (1u << i))))
			return (int)i;
	return -1;
}

/* the rows of the owner's u:V.R pair this compile placed (on P's ME 171 or in the ME 78 merge): the program of each takes both
 * tags off the operator's [V, R] downstream (omcid_me_vlan.c) — keyed on THIS compile's rows, never on a row's shape: an OLT row
 * of the same shape keeps the vendor's own downstream rule */
static struct { u32 n; u8 rows[OMCID_INTENT_TR_MAX][16]; } g_wrapped;

bool omcid_place_wrapped_row(const u8 *row, u16 *outer, u16 *inner)
{
	for (u32 i = 0; i < g_wrapped.n; i++)
		if (!memcmp(g_wrapped.rows[i], row, 16)) {
			struct omcid_ev_fields f;
			omcid_ev_row_decode(row, &f);
			if (outer)
				*outer = f.t_o_vid;
			if (inner)
				*inner = f.t_i_vid;
			return true;
		}
	return false;
}

static void wrapped_row(const u8 *row)
{
	if (g_wrapped.n < OMCID_INTENT_TR_MAX && !omcid_place_wrapped_row(row, NULL, NULL))
		memcpy(g_wrapped.rows[g_wrapped.n++], row, 16);
}

/* the owner's u:V.R pair for operator VID v = V (omng_intent.c leaves at most one): its index, -1 = none. placed: only one
 * local_judge found in force */
static int owner_wrapped(const struct omcid_intent *in, s32 v, bool placed)
{
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if (omcid_vid_map_wrapped(&in->tr[i]) && (s32)in->tr[i].to_vid == v && (!placed || (g_map.tr_placed & (1u << i))))
			return (int)i;
	return -1;
}

/* is router VID r the router side of an owner's "R:S.R" pair (its rule takes the router's frames of r) */
static bool owner_nested_router(const struct omcid_intent *in, s32 r)
{
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if (omcid_vid_map_nested(&in->tr[i]) && (s32)in->tr[i].from_vid == r)
			return true;
	return false;
}

static void size_realise(struct omci_ctx *ctx)
{
	u32 lan = 0;
	bool on = g_outer.n > 0 && p_lan(&lan);
	if (g_outer_lan.on && (!on || g_outer_lan.lan != lan))
		(void)omci_api_lan_frame_extra_set(ctx, g_outer_lan.lan, 0);
	if (on)
		(void)omci_api_lan_frame_extra_set(ctx, lan, OMCID_OUTER_TAG_BYTES);
	g_outer_lan.on = on;
	g_outer_lan.lan = lan;
}

/* is operator VID v one the owner turned off (tvlan x:v — omng_intent.c leaves no delivery of v beside it) */
static bool owner_off(const struct omcid_intent *in, s32 v)
{
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if (omcid_vid_map_off(&in->tr[i]) && (s32)in->tr[i].to_vid == v)
			return true;
	return false;
}

static void own_row(const u8 *row)
{
	for (u32 i = 0; i < g_own.n; i++)
		if (!omcid_ev_row_key_cmp(g_own.rows[i], row)) {   /* a later row of the same filter replaces it, as on the ME */
			memcpy(g_own.rows[i], row, 16);
			return;
		}
	if (g_own.n < OMCID_EV_OWN_MAX)
		memcpy(g_own.rows[g_own.n++], row, 16);
}

/* after the overlay's realisation: the ME 171 that holds the owner's rows now (and the one that held them before, when it
 * changed) programmed with them first — no write where it already is */
static void own_realise(struct omci_ctx *ctx, struct mib *mib)
{
	if (g_own_done.valid && g_own_done.gen == mib->gen && (!g_own.valid || g_own_done.inst != g_own.inst))
		omcid_ev_owner_sync(ctx, g_own_done.inst);
	if (g_own.valid)
		omcid_ev_owner_sync(ctx, g_own.inst);
	g_own_done = g_own;
}

/* R7: the intent's rows at P (a LOCAL ME 171 at P when the OLT made none) */
/* one owner's row into the ME 78 merge — a later row with the same filter replaces an earlier one (the VLAN
 * group's own merge rule, omcid_ev_row_key_cmp), as on a ME 171 */
static void m78_row(const u8 *row)
{
	for (u32 i = 0; i < M.nm78; i++)
		if (!omcid_ev_row_key_cmp(M.m78_rows[i], row)) {
			memcpy(M.m78_rows[i], row, 16);
			return;
		}
	if (M.nm78 < OMCID_INTENT_TR_MAX + 1)
		memcpy(M.m78_rows[M.nm78++], row, 16);
}

static void place_intent_rows(const struct omcid_intent *in)
{
	u8 row[16];
	if (!in->has_untag && !in->n_tr)
		return;
	if (!M.has_p171) {
		u16 id;
		{
			u32 lan = 0, key = 0;
			struct me *t78;
			if (p_lan(&lan) && omcid_ev_lan_held(lan, &key) && key / 65536u == 78u &&
			    (t78 = olt_find(M.mib, 78, (u16)(key % 65536u))) != NULL && olt_num(t78, 1) <= 2 && olt_num(t78, 3) <= 1) {
				M.has_m78 = true;
				M.m78 = t78->instance;
				M.m78_lan = lan;
				if (in->has_untag && omcid_place_row_untag(&in->untag, row))
					m78_row(row);
				for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
					if (omcid_vid_map_off(&in->tr[i]))
						M.m78_drop[M.nm78_drop++] = in->tr[i].to_vid;
					else if (omcid_place_row_tvlan(&in->tr[i], row)) {
						m78_row(row);
						if (omcid_vid_map_stacked(&in->tr[i]))
							outer_row(row);
						if (omcid_vid_map_nested(&in->tr[i]))
							nested_row(row);  /* (its downstream removal of S is the merge's too) */
						if (omcid_vid_map_wrapped(&in->tr[i]))
							wrapped_row(row); /* (and its downstream removal of both tags) */
					}
				return;
			}
		}
		for (struct me *t = olt_next(M.mib, 78, NULL); t; t = olt_next(M.mib, 78, t)) {
			u8 as = (u8)olt_num(t, 4);
			u16 ptr = (u16)olt_num(t, 5);
			if ((as == 10 && M.p_cls == 11 && ptr == M.p_inst) || (as == 11 && M.p_cls == 329 && ptr == M.p_inst) ||
			    (as == 3 && M.has_lan && ptr == M.lan_me)) {
				conflict(7, "uvlan / tvlan not placed: the OLT sets the router point's VLAN operation with ME 78 0x%04x "
					 "(G.988 9.3.12), whose rows stand", (unsigned)t->instance);
				intent_why(in, OMCID_PL_R_OLT_ME78, "not in force: the OLT sets the VLAN handling of the router port with the older VLAN tagging "
					   "ME 78 (0x%04x), and the module keeps the OLT's rule there", (unsigned)t->instance);
				return;
			}
		}
		{
			u32 lan = 0, key = 0;
			if (p_lan(&lan) && olt_holds(M.mib, lan, &key)) {
				conflict(7, "uvlan / tvlan not placed: LAN %u's VLAN operation slot is held by ME %u 0x%04x",
					 (unsigned)lan, (unsigned)(key / 65536u), (unsigned)(key % 65536u));
				intent_why(in, OMCID_PL_R_LAN_SLOT_HELD, "not in force: the VLAN handling of the router's port (LAN %u) is already taken by ME %u 0x%04x "
					   "of the OLT's", (unsigned)lan, (unsigned)(key / 65536u), (unsigned)(key % 65536u));
				return;
			}
		}
		id = local_id(171, PL_LOCAL_P171, (u32)M.p_assoc << 16 | M.p_inst);
		struct omcid_ov *e;
		static const u8 tpid[2] = { 0x81, 0x00 }, ds0 = 0;
		if (!id) {
			conflict(7, "no free LOCAL ME 171 id: uvlan / tvlan not placed");
			intent_why(in, OMCID_PL_R_NO_LOCAL_ID, "not in force: the module has no free instance for its own VLAN rule");
			return;
		}
		e = want_local(7, 171, id, (u32)M.p_assoc << 16 | M.p_inst,
			       "the router point's ext-VLAN (the OLT made none): uvlan / tvlan");
		img_set(e, 1, M.p_assoc);
		img_set(e, 7, M.p_inst);
		want_attr(7, 171, id, 3, tpid, 2, "TPIDs and downstream mode");
		want_attr(7, 171, id, 4, tpid, 2, "TPIDs and downstream mode");
		want_attr(7, 171, id, 5, &ds0, 1, "TPIDs and downstream mode");
		M.has_p171 = true;
		M.p171 = id;
		M.p171_local = true;
		M.nrow = 0;
		for (u32 d = 0; d < 3; d++)
			row_model(pl_defaults[d], 0);
	}
	g_own.valid = true;   /* the program of M.p171 puts these rows first (omcid_place_owner_rows) */
	g_own.gen = M.mib->gen;
	g_own.inst = M.p171;
	g_own.n = 0;
	g_own.ndrop = 0;
	if (in->has_untag && omcid_place_row_untag(&in->untag, row)) {
		if (!row_held(row))
			want_row(7, M.p171, row, "uvlan");
		row_model(row, 7);
		own_row(row);
		g_map.untag_placed = true;
	}
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if (omcid_vid_map_off(&in->tr[i])) {
			g_own.drop[g_own.ndrop++] = in->tr[i].to_vid;   /* cut first in P's program (local_judge judges it) */
		} else if (omcid_place_row_tvlan(&in->tr[i], row)) {
			char note[OMCID_OV_NOTE];
			snprintf(note, sizeof note, "tvlan %u", (unsigned)(i + 1));
			if (!row_held(row))
				want_row(7, M.p171, row, note);
			row_model(row, 7);
			own_row(row);
			if (omcid_vid_map_stacked(&in->tr[i]))
				outer_row(row);
			if (omcid_vid_map_nested(&in->tr[i]))
				nested_row(row);  /* P's program takes S off the operator's [S, R] for it (omcid_me_vlan.c) */
			if (omcid_vid_map_wrapped(&in->tr[i]))
				wrapped_row(row); /* P's program takes both tags off the operator's [V, R] for it (omcid_me_vlan.c) */
			g_map.tr_placed |= (u16)(1u << i);
		}
}

/* R8: the OLT's service VLANs no row of P's carries pass to the router as they are (omcid_place.h) */
static void place_pass(const struct omcid_intent *in)
{
	s32 uv;
	bool any_done = false;
	if (!M.has_lan || !M.has_p171)
		return;   /* no VLAN operation at P: frames cross it unchanged both ways already */
	uv = row_out(row_take(-1, 0), -1);   /* what the router's untagged frames become (the OLT's or the owner's row) */
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		u16 v[12], mask;
		u8 n, fl;
		if (!unicast_port(q) || r6_bound(q->me))
			continue;   /* (a port R6 put a LOCAL ME 171 behind drops every VID but its rows': nothing to pass to it) */
		if (!port_filter(q->me, v, &n, &mask, &fl) || (fl & 0x80u) || !(mask & 0x0fffu) || !(fl & 0x20u)) {
			/* a port that takes every VID (no filter; tagged frames passed; the VID not compared; negative filtering):
			 * the row a tagged frame of a VID no explicit row names takes, if it discards, passes it instead */
			int r = row_take(4095, 0);
			u8 row[16];
			char note[OMCID_OV_NOTE];
			static const u8 pass[8] = { 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 };
			if (any_done || !port_any(q->me) || !port_any(M.lan_me) || r < 0 || row_out(r, 4095) != PL_OUT_DISCARD)
				continue;
			memcpy(row, M.row[r], 8);
			memcpy(row + 8, pass, 8);
			snprintf(note, sizeof note, "tagged frames pass to the router as they are (bridge port 0x%04x takes every VLAN)",
				 (unsigned)q->me);
			want_row(8, M.p171, row, note);
			memcpy(M.row[r], row, 16);
			M.row_rule[r] = 8;
			any_done = true;
			continue;
		}
		for (u8 k = 0; k < n; k++) {
			struct omcid_vid_map m = { v[k], v[k], -1, -1, 0, 0, 0 };
			u8 row[16];
			char note[OMCID_OV_NOTE];
			s32 o;
			/* (the owner's tvlan rows are placed already: rows_take sees their OLT side, row_take their router side) */
			/* (nor the router-side VLAN R of an owner's "R:S.R": its row takes the router's frames of R into S — an identity row
			 * of R would have the same filter and take its place) */
			if (!port_takes(q->me, v[k]) || !port_takes(M.lan_me, v[k]) || v[k] == in->mgmt_vid || (s32)v[k] == uv ||
			    owner_off(in, (s32)v[k]) || owner_outer(in, (s32)v[k], false) || owner_nested_router(in, (s32)v[k]) ||
			    rows_take(v[k], true))
				continue;
			o = row_out(row_take(v[k], 0), v[k]);
			/* not passed (the service's plan.vids and its empty router side say so; conflicts[] is for what could not be
			 * realised): a row (the default included) carries it already; two services take it — passed as it is it would go
			 * up both (a duplicate upstream), only a row per GEM port (R6, from the OLT's padding) could steer it; a row of the
			 * OLT's takes the router's VLAN of that number elsewhere */
			if (o == (s32)v[k] || r6_takers(v[k]) > 1 || o >= 0)
				continue;
			if (!omcid_place_row_tvlan(&m, row))
				continue;
			snprintf(note, sizeof note, "VLAN %u passes to the router as it is (bridge port 0x%04x)", (unsigned)v[k],
				 (unsigned)q->me);
			if (!row_held(row))
				want_row(8, M.p171, row, note);
			row_model(row, 8);
		}
	}
}

/* ---- THE EXIT RULE (omcid_place.h R8): every VLAN a unicast service of P's bridge carries leaves at the router's port —
 * ONE function computes the router port's admitted set (exit_read), ONE placement writes it (place_admit) ---- */
/* why a VID stays out of the router's port (HK_PASS: admitted). Held back (clause 3, the owner's uvlan / tvlan naming it lifts
 * it): HK_MGMT the management VLAN the module terminates · HK_ADDR an IP host the OLT addressed itself. Cannot be done (clause 4):
 * HK_DUP two unicast services take it · HK_FILTER the router's filter does not select by the VLAN alone · HK_FULL it lists 12.
 * HK_BRIDGE: svc_host's own (an IP host on another bridge). The service's ip_host.kept for an IP-host VID — a full list reads as
 * the filter's, router_filter */
enum { HK_PASS = 0, HK_MGMT, HK_ADDR, HK_DUP, HK_FILTER, HK_BRIDGE, HK_FULL, HK_OFF };
static const char *const host_kept[] = { NULL, "mgmt_vlan", "olt_address", "two_services", "router_filter", "other_bridge",
					 "router_filter", "owner_off" };

/* the IP host an IP-host bridge port names (G.988 9.3.4, TP type 4: an IP host config data, ME 134 — or an IPv6 host config
 * data, ME 347, when no ME 134 has that id) -> the ME (NULL: neither), *cls its class */
static struct me *host_me(u16 ptr, u16 *cls)
{
	struct me *m = olt_find(M.mib, 134, ptr);
	*cls = 134;
	if (!m && (m = olt_find(M.mib, 347, ptr)) != NULL)
		*cls = 347;
	return m;
}

/* the OLT's IP-host bridge port (TP type 4, not ours) in `bridge` that takes VID v */
static const struct pl_port *host_port_of(u16 bridge, u16 v)
{
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		if (q->bridge == bridge && q->tp == 4 && !omcid_overlay_is_local(47, q->me) && port_takes(q->me, v))
			return q;
	}
	return NULL;
}

/* can P's own port take one VID more by its list? Its filter is a positive list compared on the VID alone (G.988 9.3.11: the
 * forward operation's TCI mask 0x0fff, a match passes, tagged frames neither all dropped nor all passed) — a TCI list would
 * admit the VID at one priority only (voice runs at another), a negative list or a tagged-frame drop is the OLT's statement
 * about the port, which the module does not change (its operation stays as the OLT set it) */
static bool router_open(void)
{
	u16 v[12], mask;
	u8 n, fl;
	return port_filter(M.lan_me, v, &n, &mask, &fl) && (fl & 0x20u) && !(fl & 0xc0u) && mask == 0x0fffu;
}

/* the unicast ports of P's bridge (the OLT's mapper / GEM IW TP with a GEM port) that take VID v: how many, *first the first */
static u32 uni_takers(u16 v, u16 *first)
{
	u32 n = 0;
	for (u32 i = 0; i < M.nport; i++)
		if (unicast_port(&M.port[i]) && port_takes(M.port[i].me, v) && !n++)
			*first = M.port[i].me;
	return n;
}

static bool owner_names(const struct omcid_intent *in, u16 v)
{
	u8 row[16], rj[16];
	if (in->has_untag && olt_side(&in->untag) == (s32)v)
		return true;
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++) {
		bool later = false;
		if (olt_side(&in->tr[i]) != (s32)v || !omcid_place_row_tvlan(&in->tr[i], row))
			continue;
		for (u32 j = i + 1u; j < in->n_tr && j < OMCID_INTENT_TR_MAX && !later; j++)
			later = omcid_place_row_tvlan(&in->tr[j], rj) && !memcmp(rj, row, 8);
		if (!later)
			return true;
	}
	return false;
}

/* THE ADMITTED SET of the router's port, from the OLT's list (P's own ME 84 as the OLT made it: nothing of this compile has
 * touched it yet), the services' VIDs (each unicast port of P's bridge: its ME 84 list), the held-back set and the owner's
 * entries: every VID a unicast service of P's bridge carries that P's own port does not admit, once, with the port that
 * carries it first, the OLT's IP-host port in P's bridge that takes it (0: none — who else the OLT gave it to decides nothing,
 * it is only reported, ip_host) and why it stays out, if it does. A port that admits every VID lists none: nothing to add */
/* THE SERVICE A CLASS NAMES — a model's class entry states (`service` {tp_attr, vid_attr, pcp_attr}: omcid_persona.h)
 * which attributes of an instance give a service's GEM interworking TP and its VLAN; an OLT that ends such a service inside its own
 * ONT (an HGU's WAN) creates that TP and no MAC bridge port for it. For each instance of each such class in force — in the MIB (a
 * row's instance the OLT set), in the default policy's store (an instance the module does not hold), or shown (a QoS-free shown
 * entry of the presentation) — whose TP is an OLT GEM IW TP (not broadcast: option 6) with its GEM port network CTP, that no bridge
 * port and no 802.1p mapper of the OLT names, and whose VLAN is 1..4094: a LOCAL bridge port (TP type 5 -> the TP) in the router's
 * bridge with a LOCAL ME 84 admitting that VLAN alone (forward operation 0x10, the OLT's own on its service ports of these lines),
 * entered in the plan as a SERVICE PORT (pl_port.own) — so the rules after it read it as the OLT's: R8 admits the VLAN at the
 * router's port through its one writer (place_admit) with every one of its checks, and the Service Map lists the service. Any
 * number of such services, each its own port (its identity: the TP); no class number and no maker in the code — the model's data
 * engages it, a model that states none builds as before */
static bool svc_inst(const struct omcid_lib_class *lc, const struct me *me, u16 *tp, u16 *vid, s32 *pcp)
{
	const struct me_attr *a = attr_of(me->cls, lc->svc_tp), *b = attr_of(me->cls, lc->svc_vid);
	if (!a || !b || a->size != 2 || b->size != 2)
		return false;
	*tp = (u16)olt_num(me, lc->svc_tp);
	*vid = (u16)(olt_num(me, lc->svc_vid) & 0x0fffu);
	*pcp = lc->svc_pcp && attr_of(me->cls, lc->svc_pcp) ? (s32)olt_num(me, lc->svc_pcp) : -1;
	return true;
}

static void svc_port(const struct omcid_lib_class *lc, const struct me *me)
{
	u16 tp, vid, port;
	s32 pcp;
	u8 pn, list[24], op = 0x10, n1 = 1;
	char note[OMCID_OV_NOTE];
	struct me *gi;
	struct omcid_ov *e;
	if (!svc_inst(lc, me, &tp, &vid, &pcp) || tp == 0 || tp == 0xffffu)
		return;
	gi = olt_find(M.mib, 266, tp);
	if (!gi || olt_num(gi, 2) == 6 || !olt_find(M.mib, 268, (u16)olt_num(gi, 1)))
		return;   /* (not a unicast GEM IW TP with its GEM port: nothing of the module's to join) */
	for (u32 i = 0; i < M.nport; i++)
		if (M.port[i].tp == 5 && M.port[i].ptr == tp)
			return;   /* the OLT bridges it itself (or another instance named it first): its set-up stands */
	for (struct me *pm = olt_next(M.mib, 130, NULL); pm; pm = olt_next(M.mib, 130, pm))
		for (u8 a = 2; a <= 9; a++)
			if ((u16)olt_num(pm, a) == tp)
				return;
	if (vid == 0 || vid == 0x0fffu) {
		conflict(8, "the service class %u 0x%04x names GEM IW TP 0x%04x with no VLAN: not placed", (unsigned)lc->cls.class_id,
			 (unsigned)me->instance, (unsigned)tp);
		return;
	}
	if (!M.has_lan) {
		conflict(8, "the service class %u 0x%04x names: the router point has no bridge", (unsigned)lc->cls.class_id,
			 (unsigned)me->instance);
		return;
	}
	if (M.nport >= PL_PORTS || !(port = local_id(47, PL_LOCAL_SVC, 5u << 16 | tp))) {
		conflict(8, "the service class %u 0x%04x names (GEM IW TP 0x%04x): no free LOCAL id", (unsigned)lc->cls.class_id,
			 (unsigned)me->instance, (unsigned)tp);
		return;
	}
	pn = bridge_max_pn(M.lan_bridge);
	pn = pn >= 255 ? 255 : (u8)(pn + 1u);
	snprintf(note, sizeof note, "a service class %u 0x%04x names: GEM IW TP 0x%04x joined to the router's bridge",
		 (unsigned)lc->cls.class_id, (unsigned)me->instance, (unsigned)tp);
	e = want_local(8, 47, port, 5u << 16 | tp, note);
	img_port(e, M.lan_bridge, pn, 5, tp, span_of(M.lan_bridge));
	memset(list, 0, sizeof list);
	list[0] = (u8)(((pcp >= 0 && pcp <= 7 ? (u32)pcp : 0u) << 5) | (vid >> 8));
	list[1] = (u8)vid;
	snprintf(note, sizeof note, "the service's port admits VLAN %u alone (forward operation 0x10)", (unsigned)vid);
	e = want_local(8, 84, port, 0, note);
	img_bytes(e, 1, list, sizeof list);
	img_set(e, 2, op);
	img_set(e, 3, n1);
	want_attr(8, 84, port, 1, list, 24, note);
	want_attr(8, 84, port, 2, &op, 1, note);
	want_attr(8, 84, port, 3, &n1, 1, note);
	M.port[M.nport].me = port;
	M.port[M.nport].bridge = M.lan_bridge;
	M.port[M.nport].pn = pn;
	M.port[M.nport].tp = 5;
	M.port[M.nport].ptr = tp;
	M.port[M.nport].own = 1;
	M.port[M.nport].svid = vid;
	M.nport++;
}

static void place_class_svc(void)
{
	const struct omcid_lib_class *lcs[16];
	u32 n = omcid_persona_service_classes(lcs, ARRAY_LEN(lcs));
	for (u32 k = 0; k < n; k++) {
		const struct omcid_lib_class *lc = lcs[k];
		const u16 c = lc->cls.class_id;
		for (struct me *me = mib_me_next(M.mib, c, NULL); me; me = mib_me_next(M.mib, c, me))
			svc_port(lc, me);
		for (const struct me *me = omcid_accept_written_next(c, NULL); me; me = omcid_accept_written_next(c, me))
			svc_port(lc, me);
		for (u32 i = 0; i < omcid_present_count(); i++) {
			const struct omcid_present_ent *pe = omcid_present_at(i);
			if (pe && pe->kind == OMCID_PRESENT_SHOWN && pe->me.class_id == c && pe->me.cls)
				svc_port(lc, &pe->me);
		}
	}
}

static bool mc_named(u16 mgi)
{
	for (u32 i = 0; i < M.nport; i++)
		if (M.port[i].tp == 6 && M.port[i].ptr == mgi)
			return true;
	for (const struct me *e = omcid_accept_created_next(47, NULL); e; e = omcid_accept_created_next(47, e))
		if ((u8)olt_num(e, 3) == 6 && (u16)olt_num(e, 4) == mgi)
			return true;
	return false;
}

/* the id of the LOCAL TP-6 port of ME 281 mgi in bridge br: the one in force for that TP while it is in br, else a fresh one */
static u16 mc_port_id(u16 mgi, u16 br)
{
	const u32 ident = 6u << 16 | mgi;
	u16 id = local_id(47, PL_LOCAL_MC, ident);
	const struct omcid_ov *e;
	const struct me *p = id ? mib_me_find(M.mib, 47, id) : NULL;
	for (u32 i = 0; p && (e = omcid_overlay_at(i)) != NULL; i++)
		if (e->op == OMCID_OV_LOCAL && e->cls == 47 && e->inst == id && e->ident == ident && get_be16(p->data) != br) {
			for (u32 k = PL_LOCAL_MC; k <= OMCID_OV_LOCAL_HI; k++)   /* (local_id's second walk: the id in force stays taken) */
				if (!mib_me_find(M.mib, 47, (u16)k) && !mib_me_find(M.mib, 84, (u16)k) && !id_claimed(47, (u16)k))
					return (u16)k;
			return 0;
		}
	return id;
}

static void place_mc_attach(void)
{
	for (struct me *mg = olt_next(M.mib, 281, NULL); mg; mg = olt_next(M.mib, 281, mg)) {
		u16 br = (u16)olt_num(mg, 3), id;
		u8 pn;
		char note[OMCID_OV_NOTE];
		struct omcid_ov *e;
		if (olt_num(mg, 2) != 1 || !olt_find(M.mib, 45, br) || !olt_find(M.mib, 268, (u16)olt_num(mg, 1)) || mc_named(mg->instance))
			continue;
		if (M.nport >= PL_PORTS || !(id = mc_port_id(mg->instance, br))) {
			conflict(8, "the multicast GEM IW TP 0x%04x its service profile pointer joins to bridge 0x%04x: no free LOCAL id",
				 (unsigned)mg->instance, (unsigned)br);
			continue;
		}
		pn = bridge_max_pn(br);
		pn = pn >= 255 ? 255 : (u8)(pn + 1u);
		snprintf(note, sizeof note, "ME 281 0x%04x joined to bridge 0x%04x by its service profile pointer", (unsigned)mg->instance,
			 (unsigned)br);
		if (!(e = want_local(8, 47, id, 6u << 16 | mg->instance, note)))
			continue;
		img_port(e, br, pn, 6, mg->instance, span_of(br));
		M.port[M.nport].me = id;
		M.port[M.nport].bridge = br;
		M.port[M.nport].pn = pn;
		M.port[M.nport].tp = 6;
		M.port[M.nport].ptr = mg->instance;
		M.port[M.nport].own = 1;
		M.port[M.nport].svid = 0;
		M.nport++;
	}
}

static void exit_read(const struct omcid_intent *in)
{
	bool open = router_open();
	M.nadm = 0;
	if (!M.has_lan)
		return;
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		u16 v[12];
		bool has;
		u8 k;
		if (!unicast_port(q))
			continue;
		k = filter_of(q->me, v, 12, &has);
		if (q->own) {   /* its service's VLAN, as the class states it (its ME 84 may not be made yet) */
			v[0] = q->svid;
			k = 1;
		}
		for (u8 j = 0; j < k; j++) {
			const struct pl_port *h;
			struct pl_adm *e;
			struct me *hm = NULL;
			bool seen = false;
			u16 hc, first = q->me;
			u32 takers;
			if (!port_takes(q->me, v[j]) || port_takes(M.lan_me, v[j]))
				continue;   /* clause 1: the OLT's provisioning stands */
			for (u32 a = 0; a < M.nadm && !seen; a++)
				seen = M.adm[a].vid == v[j];
			if (seen || M.nadm >= PL_ADM_MAX)
				continue;   /* (the bound covers every port's 12: PL_PORTS x PL_FILTER_MAX) */
			takers = uni_takers(v[j], &first);
			h = host_port_of(M.lan_bridge, v[j]);
			if (h)
				hm = host_me(h->ptr, &hc);
			e = &M.adm[M.nadm++];
			e->vid = v[j];
			e->port = h ? h->me : 0;
			e->ani = first;
			e->owner = false;
			e->kept = owner_off(in, (s32)v[j]) ? HK_OFF : v[j] == in->mgmt_vid ? HK_MGMT :
				  hm && (hm->flags & OMCI_ME_F_OLT_ADDR) ? HK_ADDR : HK_PASS;
			if (e->kept != HK_PASS && owner_names(in, v[j])) {
				e->kept = HK_PASS;
				e->owner = true;
			}
			/* clause 4: cannot be done with one port (said, never guessed) */
			if (e->kept == HK_PASS)
				e->kept = takers > 1 ? HK_DUP : !open ? HK_FILTER : HK_PASS;
		}
	}
}

/* the admission entry of VID v (NULL: P's own port as the OLT made it admits v, or no unicast service carries it) */
static const struct pl_adm *adm_of(u16 v)
{
	for (u32 k = 0; k < M.nadm; k++)
		if (M.adm[k].vid == v)
			return &M.adm[k];
	return NULL;
}

/* why a VID a service carries cannot be admitted, in words (an owner's entry's why, the conflict) — NULL: it is admitted, held
 * back (not a refusal: its service's reason says it), or not one of the set */
static const char *adm_words(u16 v)
{
	const struct pl_adm *a = adm_of(v);
	switch (a ? a->kept : HK_PASS) {
	case HK_DUP:
		return "two services of the router's bridge take it";
	case HK_FILTER:
		return "it does not select by the VLAN alone";
	case HK_FULL:
		return "it already lists 12 VLANs";
	default:
		return NULL;
	}
}

/* ONE PLACEMENT: the admitted VIDs into P's own port's ME 84 list (attributes 1 / 3: a LOCAL overlay — the OLT reads back its
 * own list), after the OLT's; a VID the list has no room for is kept out (HK_FULL) — never a partial entry. The entry is the
 * module's (R8) unless an owner's entry lifted a held-back VID into it (R7: the owner's settings). A VID that cannot be done is
 * a conflict of the module's. Each compile places them again, so the OLT's MIB reset or a re-created ME 84 gets them back, and
 * a cause that leaves (the service, the owner's entry) leaves the OLT's list as it wrote it */
static void place_admit(void)
{
	u8 list[24], cnt, op, n0;
	char note[OMCID_OV_NOTE];
	u8 rule = 8;
	bool host_only = true;
	u16 port = 0;
	if (!M.nadm || !filter_now(M.lan_me, list, &cnt, &op))
		return;
	n0 = cnt;
	for (u32 i = 0; i < M.nadm; i++) {
		struct pl_adm *h = &M.adm[i];
		if (h->kept != HK_PASS)
			continue;
		if (cnt >= PL_FILTER_MAX) {
			h->kept = HK_FULL;
			continue;
		}
		list[2u * cnt] = (u8)(h->vid >> 8);
		list[2u * cnt + 1u] = (u8)h->vid;
		cnt++;
		if (h->owner)
			rule = 7;
		if (!h->port)
			host_only = false;
		else if (!port)
			port = h->port;
	}
	for (u32 i = 0; i < M.nadm; i++)
		if (adm_words(M.adm[i].vid))
			conflict(8, "VLAN %u of bridge port 0x%04x is not admitted at the router's port 0x%04x: %s",
				 (unsigned)M.adm[i].vid, (unsigned)M.adm[i].ani, (unsigned)M.lan_me, adm_words(M.adm[i].vid));
	if (cnt == n0)
		return;
	if (rule == 7)
		snprintf(note, sizeof note, "the router's port also admits the VLANs the owner's uvlan / tvlan name");
	else if (host_only)
		snprintf(note, sizeof note, "the router's port also admits the VLANs the OLT ends at the module's IP host "
			 "(bridge port 0x%04x)", (unsigned)port);
	else
		snprintf(note, sizeof note, "the router's port also admits the VLANs the OLT gave no port there");
	want_attr(rule, 84, M.lan_me, 1, list, 24, note);
	want_attr(rule, 84, M.lan_me, 3, &cnt, 1, note);
}

static u8 svc_exit(const struct pl_port *p, u8 *kept)
{
	u16 v[12];
	bool has;
	u8 k = p ? filter_of(p->me, v, 12, &has) : 0, by = 0;
	*kept = HK_PASS;
	for (u8 j = 0; j < k; j++) {
		const struct pl_adm *a = port_takes(p->me, v[j]) ? adm_of(v[j]) : NULL;
		if (!a)
			continue;
		if (a->kept == HK_PASS)
			by = a->owner ? 2 : by > 1 ? by : 1;
		else if (*kept == HK_PASS)
			*kept = a->kept;
	}
	return by;
}

static void place_mgmt(const struct omcid_intent *in)
{
	u16 port, ev;
	u8 pn, list[24], v1 = 1, op = 0x16, n1 = 1, row[16], ihp[2];
	char note47[80], note171[80], note7[64];
	const struct me *ih;
	struct omcid_ov *e;
	static const u8 tpid[2] = { 0x81, 0x00 }, ds0 = 0, assoc3 = 3;
	static const u8 f79[] = { 1, 2, 4, 5, 6, 7, 8, 10 };
	struct omcid_vid_map m;
	if (!in->mgmt_vid)
		return;
	for (u32 i = 0; i < M.nport; i++)
		if (M.port[i].tp == 4 && !omcid_overlay_is_local(47, M.port[i].me)) {
			conflict(7, "mgmt_vlan %u not placed: the OLT provisions the IP host port itself (ME 47 0x%04x)",
				 (unsigned)in->mgmt_vid, (unsigned)M.port[i].me);
			mgmt_why(OMCID_PL_R_OLT_MGMT_PORT, "not in force: the OLT sets up the module's own management port itself (ME 47 0x%04x), and "
				 "its setup stands", (unsigned)M.port[i].me);
			return;
		}
	if (!M.has_lan) {
		conflict(7, "mgmt_vlan %u not placed: the router point has no bridge", (unsigned)in->mgmt_vid);
		mgmt_why(OMCID_PL_R_NO_BRIDGE, "not in force: the OLT has put the router's port on no bridge yet");
		return;
	}
	ih = omcid_iphost_me(M.mib);
	if (!ih || omcid_overlay_is_local(134, ih->instance)) {
		conflict(7, "mgmt_vlan %u not placed: the MIB has no IP host config data bound to the host interface", (unsigned)in->mgmt_vid);
		mgmt_why(OMCID_PL_R_NO_IP_HOST, "not in force: the MIB file in use has no IP host of the module to terminate the VLAN on");
		return;
	}
	ihp[0] = (u8)(ih->instance >> 8);
	ihp[1] = (u8)ih->instance;
	snprintf(note47, sizeof note47, "mgmt_vlan: the IP host's bridge port (TP type 4 -> ME 134 %u)", (unsigned)ih->instance);
	snprintf(note171, sizeof note171, "mgmt_vlan: the IP host's ext-VLAN (association 3 -> ME 134 %u)", (unsigned)ih->instance);
	snprintf(note7, sizeof note7, "associated ME: IP host config data %u", (unsigned)ih->instance);
	port = local_id(47, PL_LOCAL_MGMT, 4u << 16 | M.lan_bridge);
	ev = local_id(171, PL_LOCAL_M171, 3u << 16);
	if (!port || !ev) {
		conflict(7, "mgmt_vlan %u not placed: no free LOCAL id", (unsigned)in->mgmt_vid);
		mgmt_why(OMCID_PL_R_NO_LOCAL_ID, "not in force: the module has no free instance for its management port");
		return;
	}
	pn = bridge_max_pn(M.lan_bridge);
	pn = pn >= 255 ? 255 : (u8)(pn + 1u);
	e = want_local(7, 47, port, 4u << 16 | M.lan_bridge, note47);
	img_port(e, M.lan_bridge, pn, 4, ih->instance, span_of(M.lan_bridge));
	memset(list, 0, sizeof list);
	list[0] = (u8)((in->mgmt_vid & 0x0fffu) >> 8);
	list[1] = (u8)in->mgmt_vid;
	e = want_local(7, 84, port, 0, "mgmt_vlan: the IP host port admits the VID on egress (forward operation 0x16)");
	img_bytes(e, 1, list, sizeof list);
	img_set(e, 2, op);
	img_set(e, 3, n1);
	want_attr(7, 84, port, 1, list, 24, "mgmt_vlan: the filter list");
	want_attr(7, 84, port, 2, &op, 1, "mgmt_vlan: forward operation 0x16");
	want_attr(7, 84, port, 3, &n1, 1, "mgmt_vlan: one entry");
	e = want_local(7, 171, ev, 3u << 16, note171);
	img_set(e, 1, 3);
	img_set(e, 7, ih->instance);
	want_attr(7, 171, ev, 3, tpid, 2, "TPIDs and downstream mode");
	want_attr(7, 171, ev, 4, tpid, 2, "TPIDs and downstream mode");
	want_attr(7, 171, ev, 5, &ds0, 1, "TPIDs and downstream mode");
	omcid_place_row_discard_untagged(row);
	want_row(7, ev, row, "untagged frames discarded");
	want_attr(7, 171, ev, 1, &assoc3, 1, "association type 3 (IP host)");
	want_attr(7, 171, ev, 7, ihp, 2, note7);
	memset(&m, 0, sizeof m);
	m.to_vid = in->mgmt_vid;
	(void)omcid_place_row_untag(&m, row);
	want_row(7, ev, row, "mgmt_vlan: the VID added upstream, removed downstream");
	for (u32 i = 0; i < sizeof f79; i++)
		want_attr(7, 79, port, f79[i], &v1, 1, "mgmt_vlan: IPv4 broadcast and ARP forwarded, the rest filtered");
	g_map.mgmt_placed = true;
	M.mgmt_port = port;
	M.mgmt_ev = ev;
	if (M.nport < PL_PORTS) {
		M.port[M.nport].me = port;
		M.port[M.nport].bridge = M.lan_bridge;
		M.port[M.nport].pn = pn;
		M.port[M.nport].tp = 4;
		M.nport++;
	}
}

static void gem_read(struct me *ctp, struct omcid_pl_gem *g)
{
	struct omci_ctx *c = M.ctx ? M.ctx : M.mib->ctx;
	struct me *t, *q, *d;
	u16 v, pq = 0;
	g->id = (u16)olt_num(ctp, 1);
	g->ctp = ctp->instance;
	g->tcont_olt = g->queue_olt = -1;
	g->dir = (u8)olt_num(ctp, 3);
	if ((t = olt_find(M.mib, 262, (u16)olt_num(ctp, 2))) != NULL) {
		g->has_tcont = true;
		g->tcont = t->instance;
		g->tcont_olt = omcid_present_olt_id(262, t->instance);
		v = (u16)olt_num(t, 1);
		g->has_alloc = v != 0x00ffu && v != 0xffffu;
		g->alloc = g->has_alloc ? v : 0;
	}
	if (omcid_gemctp_us_queue(c, M.mib, ctp, false, &pq) > OMCID_USQ_DOWN && (q = olt_find(M.mib, 277, pq)) != NULL) {
		u32 rp = olt_num(q, 6);
		struct me *sc = olt_find(M.mib, 278, (u16)olt_num(q, 7));
		struct me *qt = (q->instance & 0x8000u) ? olt_find(M.mib, 262, (u16)(rp >> 16)) : NULL;
		g->has_queue = true;
		g->queue = q->instance;
		g->queue_olt = omcid_present_olt_id(277, q->instance);
		g->q_prio = (u16)rp;
		g->q_weight = (u8)olt_num(q, 8);
		g->q_policy = sc ? (u8)olt_num(sc, 3) : qt ? (u8)olt_num(qt, 3) : 0;
	}
	if ((d = olt_find(M.mib, 280, (u16)olt_num(ctp, 5))) != NULL) {
		g->has_up = true;
		g->up.cir = olt_num(d, 1);
		g->up.pir = olt_num(d, 2);
	}
	if ((d = olt_find(M.mib, 280, (u16)olt_num(ctp, 9))) != NULL) {
		g->has_down = true;
		g->down.cir = olt_num(d, 1);
		g->down.pir = olt_num(d, 2);
	}
}

/* the CTP into the list (one entry per GEM port id; a mapper's p-bit `pbit` >= 0 selects it) */
static void gem_add(struct me *ctp, int pbit, bool mapper, struct omcid_pl_gem *gem, u8 *n, u8 max)
{
	u16 id = (u16)olt_num(ctp, 1);
	struct omcid_pl_gem *g = NULL;
	for (u8 j = 0; j < *n && !g; j++)
		if (gem[j].id == id)
			g = &gem[j];
	if (!g) {
		if (*n >= max)
			return;
		g = &gem[(*n)++];
		memset(g, 0, sizeof *g);
		gem_read(ctp, g);
	}
	if (mapper) {
		g->has_pbits = true;
		if (pbit >= 0)
			g->pbits |= (u8)(1u << pbit);
	}
}

/* the GEM ports behind a bridge port's TP (mapper -> GEM IW TPs -> CTPs, with the p-bits that select each; GEM IW TP -> CTP;
 * multicast GEM IW TP -> CTP), sorted by GEM port id */
static u8 gems_of(const struct pl_port *p, struct omcid_pl_gem *gem, u8 max)
{
	u8 n = 0;
	if (p->tp == 3) {
		struct me *pm = olt_find(M.mib, 130, p->ptr);
		for (u8 a = 2; pm && a <= 9; a++) {
			u16 v = (u16)olt_num(pm, a);
			struct me *gi = v != 0xffffu ? olt_find(M.mib, 266, v) : NULL;
			struct me *ctp = gi ? olt_find(M.mib, 268, (u16)olt_num(gi, 1)) : NULL;
			if (ctp)
				gem_add(ctp, a - 2, true, gem, &n, max);
		}
	} else if (p->tp == 5 || p->tp == 6) {
		struct me *gi = olt_find(M.mib, p->tp == 5 ? 266 : 281, p->ptr);
		struct me *ctp = gi ? olt_find(M.mib, 268, (u16)olt_num(gi, 1)) : NULL;
		if (ctp)
			gem_add(ctp, -1, false, gem, &n, max);
	}
	for (u8 i = 1; i < n; i++)
		for (u8 j = i; j > 0 && gem[j - 1].id > gem[j].id; j--) {
			struct omcid_pl_gem t = gem[j];
			gem[j] = gem[j - 1];
			gem[j - 1] = t;
		}
	return n;
}

/* the T-CONTs with an Alloc-ID no service's GEM port uses, and the GEM ports on them (those are outside every service) */
static void tconts_outside(void)
{
	g_map.ntc = 0;
	for (struct me *t = olt_next(M.mib, 262, NULL); t; t = olt_next(M.mib, 262, t)) {
		u16 a = (u16)olt_num(t, 1);
		bool used = false;
		if (a == 0x00ffu || a == 0xffffu)
			continue;
		for (u32 i = 0; i < g_map.nsvc && !used; i++)
			for (u8 k = 0; k < g_map.svc[i].ngem && !used; k++)
				used = g_map.svc[i].gem[k].has_tcont && g_map.svc[i].gem[k].tcont == t->instance;
		if (used)
			continue;
		if (g_map.ntc >= OMCID_PL_TC_MAX)
			break;
		g_map.tc[g_map.ntc].inst = t->instance;
		g_map.tc[g_map.ntc].alloc = a;
		g_map.tc[g_map.ntc].ngem = 0;
		for (struct me *c = olt_next(M.mib, 268, NULL); c; c = olt_next(M.mib, 268, c))
			if ((u16)olt_num(c, 2) == t->instance && g_map.tc[g_map.ntc].ngem < OMCID_PL_GEMS)
				g_map.tc[g_map.ntc].gems[g_map.tc[g_map.ntc].ngem++] = (u16)olt_num(c, 1);
		g_map.ntc++;
	}
}

/* a bridge port's ME 84 as this compile leaves it: the OLT's list, count and forward operation (its view) with what this compile
 * already wants for them in — false = no ME 84 */
static bool filter_now(u16 me47, u8 list[24], u8 *cnt, u8 *op)
{
	struct pl_port *p = port_read(me47);
	struct me *f;
	if (p && p->f84) {
		if (p->f84 == 1)
			return false;
		memcpy(list, p->f_list, 24);
		*cnt = p->f_cnt;
		*op = p->f_op;
		return true;
	}
	f = mib_me_find(M.mib, 84, me47);
	if (p)
		p->f84 = f ? 2 : 1;
	if (!f)
		return false;
	olt_bytes(f, 1, list, 24);
	*cnt = (u8)olt_num(f, 3);
	*op = (u8)olt_num(f, 2);
	for (u32 i = 0; i < g_want.n; i++)
		if (g_want.e[i].op == OMCID_OV_ATTR && g_want.e[i].cls == 84 && g_want.e[i].inst == me47) {
			if (g_want.e[i].attr == 1)
				memcpy(list, g_want.e[i].val, 24);
			else if (g_want.e[i].attr == 3)
				*cnt = g_want.e[i].val[0];
			else if (g_want.e[i].attr == 2)
				*op = g_want.e[i].val[0];
		}
	if (p) {
		memcpy(p->f_list, list, 24);
		p->f_cnt = *cnt;
		p->f_op = *op;
	}
	return true;
}

static u8 filter_op(u16 me47, u16 *vid, u8 max, bool *has, u8 *op)
{
	u8 list[24], n, k = 0, fop;
	*has = false;
	if (op)
		*op = 0;
	if (!filter_now(me47, list, &n, &fop))
		return 0;
	if (op)
		*op = fop;
	if (n > 12)
		n = 12;
	*has = n > 0;
	for (u8 i = 0; i < n && k < max; i++) {
		u16 v = (u16)(((u32)list[2 * i] << 8 | list[2 * i + 1]) & 0x0fffu);
		if (v)
			vid[k++] = v;
	}
	return k;
}

static u8 filter_of(u16 me47, u16 *vid, u8 max, bool *has)
{
	return filter_op(me47, vid, max, has, NULL);
}

static bool port_takes(u16 me47, u16 t);

/* R6's need: how many unicast ANI-side ports of P's bridge take treated VID t (a downstream broadcast GEM never counts) */
static u32 r6_takers(u16 t)
{
	u32 takers = 0;
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		if (q->bridge == M.lan_bridge && (q->tp == 3 || q->tp == 5) && !port_bcast(q) && port_takes(q->me, t))
			takers++;
	}
	return takers;
}

/* R6: rows of P's ME 171 whose padding names an ANI-side port of P's bridge */
static void place_r6(void)
{
	u32 nrow = M.nrow;
	if (!M.has_p171 || M.p171_local || M.route || !M.has_lan)
		return;   /* (R5's rows are another point's: their padding is listed under `unknown`, place_route_ev) */
	for (u32 r = 0; r < nrow; r++) {
		struct omcid_ev_fields f;
		const struct pl_port *ap = NULL;
		struct me *pm;
		u8 keep[16], list[24], n;
		bool has84;
		u16 vids[12];
		omcid_ev_row_decode(M.row[r], &f);
		if (!f.pad)
			continue;
		for (u32 i = 0; i < M.nport && !ap; i++)
			if (M.port[i].bridge == M.lan_bridge && ani_side(M.port[i].tp) && M.port[i].pn == f.pad)
				ap = &M.port[i];
		if (!ap) {
			unknown(171, M.p171, "row padding", f.pad);
			continue;
		}
		/* R6 is needed only where the OLT's own filters cannot steer the row: its treated VID reaching more than
		 * one unicast ANI port of P's bridge. A row whose output leads with one defined tag that one port alone takes is
		 * delivered as the OLT made it, whatever its shape: the bridge port filters test the outermost tag, so the frame
		 * reaches the port the padding names without any per-GEM rule. "Leads with one defined tag" means the row adds
		 * exactly one tag (no second, outer tag added, not a discard) and that added tag ends up outermost: either the
		 * frame had at most one tag, or it had two and the row removes the outer one (or both). A two-tag row that
		 * removes nothing would leave three tags; it keeps the shape test and stays a conflict. Tested BEFORE the shape
		 * test, which would otherwise call such rows conflicts. An output that is untagged or not one defined VID keeps
		 * the shape test first (a VID filter cannot steer it) */
		if ((f.f_o_prio == 15 || f.t_remove == 1 || f.t_remove == 2) && f.t_o_prio == 15 && f.t_remove != 3 &&
		    f.t_i_prio != 15 &&
		    (f.t_i_vid < 4096 || (f.t_i_vid == 4096 && f.f_i_prio < 14 && f.f_i_vid < 4096)) &&
		    r6_takers(f.t_i_vid < 4096 ? f.t_i_vid : f.f_i_vid) <= 1)
			continue;
		M.row_rule[r] = 6;
		memcpy(M.row_olt[r], M.row[r], 16);
		if (ap->tp != 3 || f.f_o_prio != 15 || f.f_i_prio == 15 || f.f_i_prio == 14 || f.f_i_vid >= 4096 ||
		    f.t_remove != 1 || f.t_i_prio == 15) {
			conflict(6, "row %02x%02x%02x%02x… names port %u (ME 47 0x%04x) but is not a single-tag VID translation on a "
				 "mapper: reported, not realised", M.row[r][0], M.row[r][1], M.row[r][2], M.row[r][3], (unsigned)ap->pn,
				 (unsigned)ap->me);
			continue;
		}
		pm = olt_find(M.mib, 130, ap->ptr);
		if (!pm)
			continue;
		if (r6_takers(f.t_i_vid < 4096 ? f.t_i_vid : f.f_i_vid) <= 1) {
			M.row_rule[r] = 0;
			continue;
		}
		if (!OMCID_PLACE_R6_REALISE)
			continue;
		memcpy(keep, M.row[r], 16);
		if (f.t_i_prio == 8 || f.t_i_prio == 9) {
			static const u8 pass[8] = { 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 };
			memcpy(keep + 8, pass, 8);
		} else {
			u32 w = (u32)f.f_i_vid << 3 | f.t_i_tpid;
			keep[14] = (u8)(w >> 8);
			keep[15] = (u8)w;
		}
		{
			char note[OMCID_OV_NOTE];
			snprintf(note, sizeof note, "row VID %u (padding %u): VID %u kept at the router point", (unsigned)f.f_i_vid,
				 (unsigned)f.pad, (unsigned)f.f_i_vid);
			want_row(6, M.p171, keep, note);
			memcpy(M.row[r], keep, 16);
		}
		{
			static const u8 tpid[2] = { 0x81, 0x00 }, ds0 = 0;
			static const u8 dis[3][16] = {
				{ 0xf8, 0, 0, 0, 0xf8, 0, 0, 0, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
				{ 0xf8, 0, 0, 0, 0xe8, 0, 0, 0, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
				{ 0xe8, 0, 0, 0, 0xe8, 0, 0, 0, 0xc0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
			};
			u16 id = 0;
			u32 b;
			for (b = 0; b < M.nr6b && M.r6b[b] != ap->me; b++) {}
			if (b < M.nr6b) {
				/* the port's LOCAL ME 171 of this compile: one more translation in it */
				id = M.r6id[b];
				if (M.r6n[b] < 255)
					M.r6n[b]++;
				if (M.r6e[b])
					snprintf(M.r6e[b]->note, sizeof M.r6e[b]->note,
						 "association 1 on p-mapper 0x%04x: %u translations, DISCARD defaults", (unsigned)ap->ptr,
						 (unsigned)M.r6n[b]);
				want_row(6, id, M.row_olt[r], "the OLT's translation, at the GEMs");
			} else {
				struct omcid_ov *e;
				char note[OMCID_OV_NOTE];
				id = local_id(171, (u16)(PL_LOCAL_R6 + (u16)r), 1u << 16 | ap->ptr);
				if (!id) {
					conflict(6, "no free LOCAL ME 171 id for port %u", (unsigned)ap->pn);
					continue;
				}
				snprintf(note, sizeof note, "association 1 on p-mapper 0x%04x: %u <-> %u, DISCARD defaults", (unsigned)ap->ptr,
					 (unsigned)f.f_i_vid, (unsigned)f.t_i_vid);
				if (!(e = want_local(6, 171, id, 1u << 16 | ap->ptr, note)))
					continue;
				if (M.nr6b < PL_PORTS) {
					M.r6b[M.nr6b] = ap->me;
					M.r6id[M.nr6b] = id;
					M.r6e[M.nr6b] = e;
					M.r6n[M.nr6b] = 1;
					M.nr6b++;
				}
				img_set(e, 1, 1);
				img_set(e, 7, ap->ptr);
				want_attr(6, 171, id, 3, tpid, 2, "TPIDs and downstream mode");
				want_attr(6, 171, id, 4, tpid, 2, "TPIDs and downstream mode");
				want_attr(6, 171, id, 5, &ds0, 1, "TPIDs and downstream mode");
				want_row(6, id, M.row_olt[r], "the OLT's translation, at the GEMs");
				for (u32 d = 0; d < 3; d++)
					want_row(6, id, dis[d], "DISCARD default");
			}
		}
		{
			u8 cnt, fop, nn;
			if (filter_now(ap->me, list, &cnt, &fop) && cnt > 0 && cnt < 12) {
				bool in_list = false;
				n = filter_of(ap->me, vids, 12, &has84);
				for (u8 i = 0; i < n; i++)
					in_list = in_list || vids[i] == f.f_i_vid;
				if (!in_list) {
					char note[OMCID_OV_NOTE];
					memmove(list + 2, list, 22);
					list[0] = (u8)(f.f_i_vid >> 8);
					list[1] = (u8)f.f_i_vid;
					nn = (u8)(cnt + 1u);
					snprintf(note, sizeof note, "filter of bridge port 0x%04x admits VID %u", (unsigned)ap->me,
						 (unsigned)f.f_i_vid);
					want_attr(6, 84, ap->me, 1, list, 24, note);
					want_attr(6, 84, ap->me, 3, &nn, 1, note);
				}
			}
		}
	}
}

static void note_r5(void)
{
	u16 have[48], nh = 0;
	if (!M.has_lan)
		return;
	for (u32 i = 0; i < M.nport; i++) {
		u16 v[12];
		bool has;
		u8 n;
		if (M.port[i].bridge != M.lan_bridge || !ani_side(M.port[i].tp))
			continue;
		n = filter_of(M.port[i].me, v, 12, &has);
		for (u8 k = 0; k < n && nh < 48; k++)
			have[nh++] = v[k];
	}
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *u = &M.port[i];
		if (u->bridge == M.lan_bridge || !uni_side(u->tp))
			continue;
		for (u32 j = 0; j < M.nport; j++) {
			u16 v[12];
			bool has;
			u8 n;
			if (M.port[j].bridge != u->bridge || !ani_side(M.port[j].tp))
				continue;
			n = filter_of(M.port[j].me, v, 12, &has);
			for (u8 k = 0; k < n; k++) {
				bool found = false;
				for (u16 h = 0; h < nh && !found; h++)
					found = have[h] == v[k];
				if (!found) {
					conflict(5, "bridge 0x%04x (UNI-side port 0x%04x) carries VID %u on port 0x%04x, which the router "
						 "point's bridge 0x%04x lacks: R5 (merge) is not built", (unsigned)u->bridge, (unsigned)u->me,
						 (unsigned)v[k], (unsigned)M.port[j].me, (unsigned)M.lan_bridge);
					return;
				}
			}
		}
	}
}

/* ---- the Service Map's services ---- */
static struct omcid_pl_vid *svc_vid_ety(struct omcid_pl_vid *a, u8 *n, s32 router, s32 olt, s8 pcp, u8 ety)
{
	for (u8 i = 0; i < *n; i++)
		if (a[i].router_vid == router && a[i].olt_vid == olt && a[i].ety == ety)
			return &a[i];
	if (*n < OMCID_PL_VIDS) {
		a[*n].router_vid = router;
		a[*n].olt_vid = olt;
		a[*n].pcp = pcp;
		a[*n].rpcp = -1;
		a[*n].ety = ety;
		return &a[(*n)++];
	}
	return NULL;
}

static void svc_vid(struct omcid_pl_vid *a, u8 *n, s32 router, s32 olt, s8 pcp)
{
	svc_vid_ety(a, n, router, olt, pcp, 0);
}

/* a bridge port's programmed filter as the GPE applies it — the forward operation's TCI mask and flags from the
 * update's own table (omcid_tf_op_mask). false = no filter programmed (no ME 84, or a count of 0) */
static bool port_filter(u16 me47, u16 *v, u8 *n, u16 *mask, u8 *fl)
{
	bool has;
	u8 op;
	*n = filter_op(me47, v, 12, &has, &op);
	if (!has)
		return false;
	*mask = omcid_tf_op_mask(op, omcid_omcc_bit(), fl);
	return true;
}

static bool port_takes(u16 me47, u16 t)
{
	u16 v[12], mask;
	u8 n, fl;
	bool match = false;
	if (!port_filter(me47, v, &n, &mask, &fl))
		return true;
	if (fl & 0x40u)
		return false;
	if ((fl & 0x80u) || !(mask & 0x0fffu))
		return true;
	for (u8 i = 0; i < n; i++)
		match = match || (v[i] & mask & 0x0fffu) == (t & mask & 0x0fffu);
	return match ? (fl & 0x20u) != 0 : !(fl & 0x20u);
}

static bool form_reaches(s32 rv, s32 ov, u8 pcp, u8 ety);
static s32 p_walk1(u8 ds, s32 v, u8 pcp, u8 ety);
static s32 p_walk(u8 ds, s32 v, s8 pcp);

static void svc_vids_unicast(struct omcid_pl_svc *s, const struct pl_port *p)
{
	for (u32 r = 0; r < M.nrow; r++) {
		struct omcid_ev_fields f;
		const u8 *row = M.row_rule[r] == 6 ? M.row_olt[r] : M.row[r];
		s32 rv, ov;
		s8 pcp;
		omcid_ev_row_decode(row, &f);
		if (f.t_remove == 3 || f.f_o_prio != 15 || f.f_i_prio == 14)
			continue;   /* a discard, a double-tag filter, a default rule */
		rv = f.f_i_prio == 15 ? OMCID_PL_VID_UNTAGGED : f.f_i_vid < 4096 ? (s32)f.f_i_vid : OMCID_PL_VID_NULL;
		if (rv == OMCID_PL_VID_NULL) {
			/* a row that passes a tagged frame of ANY VID unchanged (an any-VID row turned into a pass) reaches
			 * a port that takes every VID as {any -> any} */
			if (f.f_i_vid == 4096 && f.f_i_prio != 15 && !f.t_remove && f.t_i_prio == 15 && port_any(p->me) &&
			    port_any(M.lan_me)) {
				svc_vid(s->us, &s->nus, OMCID_PL_VID_ANY, OMCID_PL_VID_ANY, -1);
				svc_vid(s->ds, &s->nds, OMCID_PL_VID_ANY, OMCID_PL_VID_ANY, -1);
				if (M.row_rule[r] >= 7)
					s->rules |= (u16)(1u << (M.row_rule[r] - 1u));
			}
			continue;
		}
		if (f.t_i_prio == 15)
			ov = f.t_remove ? OMCID_PL_VID_UNTAGGED : rv;
		else
			ov = f.t_i_vid < 4096 ? (s32)f.t_i_vid : f.t_i_vid == 4096 ? rv : OMCID_PL_VID_NULL;
		pcp = f.t_i_prio < 8 ? (s8)f.t_i_prio : -1;
		if (M.row_rule[r] != 6 && omcid_place_wrapped_row(row, NULL, NULL)) {
			ov = (s32)f.t_o_vid;   /* the owner's u:V.R pair: the bridge sees V, the outer of the two tags it adds */
			pcp = f.t_o_prio < 8 ? (s8)f.t_o_prio : -1;
		}
		if (M.row_rule[r] == 6) {
			if (f.pad != p->pn || (rv >= 0 && !port_takes(M.lan_me, (u16)rv)))
				continue;
			s->rules |= 1u << 5;
		} else if (ov < 0 || !port_takes(p->me, (u16)ov) || !port_takes(M.lan_me, (u16)ov)) {
			continue;
		}
		if (M.row_rule[r] >= 7)
			s->rules |= (u16)(1u << (M.row_rule[r] - 1u));
		/* the router's frame of this form is listed only when it reaches this service: P's handling matches first, so an
		 * earlier row (an owner's untagged row ahead of the OLT's) may take every frame of that form elsewhere. A row
		 * that names this port by its padding is translated at the port itself and is listed as written */
		if (M.row_rule[r] == 6 || form_reaches(rv, ov, f.f_i_prio < 8 ? (u8)f.f_i_prio : 0, f.f_ety)) {
			struct omcid_pl_vid *e = svc_vid_ety(s->us, &s->nus, rv, ov, pcp, f.f_ety);
			if (e && f.f_i_prio < 8 && rv >= 0)
				e->rpcp = (s8)f.f_i_prio;   /* the row keys on the router's priority */
		}
		svc_vid(s->ds, &s->nds, rv, ov, -1);
	}
}

/* the router's frame of form rv (a VID with priority pcp, or untagged; ety a G.988 Ethertype filter code, 0 = any) leaves P's
 * VLAN handling, first match, as operator form ov. A walk that cannot tell (no state, another shape, IPoE and PPPoE treated
 * apart) leaves the row's word standing */
static bool form_reaches(s32 rv, s32 ov, u8 pcp, u8 ety)
{
	s32 got = ety ? p_walk1(0, rv, pcp, ety) : p_walk(0, rv, (s8)pcp);
	if (got == PL_OUT_UNKNOWN || got == PL_OUT_OTHER)
		return true;
	return got == ov;
}

static u32 svc_vids_broadcast(struct omcid_pl_svc *s, const struct pl_port *p)
{
	u32 cand = 0;
	for (u32 r = 0; r < M.nrow; r++) {
		struct omcid_ev_fields f;
		s32 rv, ov;
		omcid_ev_row_decode(M.row[r], &f);
		if (f.t_remove == 3 || f.f_o_prio != 15 || f.f_i_prio == 14)
			continue;
		rv = f.f_i_prio == 15 ? OMCID_PL_VID_UNTAGGED : f.f_i_vid < 4096 ? (s32)f.f_i_vid : OMCID_PL_VID_NULL;
		if (rv == OMCID_PL_VID_NULL)
			continue;
		if (f.t_i_prio == 15)
			ov = f.t_remove ? OMCID_PL_VID_UNTAGGED : rv;
		else
			ov = f.t_i_vid < 4096 ? (s32)f.t_i_vid : f.t_i_vid == 4096 ? rv : OMCID_PL_VID_NULL;
		if (ov < 0)
			continue;
		cand++;
		if (port_takes(p->me, (u16)ov) && port_takes(M.lan_me, (u16)ov))
			svc_vid(s->ds, &s->nds, rv, ov, -1);
	}
	return cand;
}

/* the VLAN operation in force at the router point — the ME that holds P's LAN port's ext-VLAN slot (omcid's own
 * handler state, as place_intent_rows reads it): P's ME 171 rows (the OLT's, or the overlay's) · NONE (the slot is free: no
 * VLAN operation, frames cross P unchanged, G.988 9.3.13 / 9.3.12 both absent) · a ME 78 (G.988 9.3.12, *t78) · OTHER (another
 * ME holds it, or P is not mapped to a LAN port yet: nothing to judge by) */
enum { PV_ROWS, PV_NONE, PV_78, PV_OTHER };
static u8 p_vlan_op(struct me **t78, u32 *held)
{
	u32 lan = 0, key = 0;
	*t78 = NULL;
	*held = 0;
	if (M.has_p171 || M.route == RO_M78)
		return PV_ROWS;   /* (R5 over a ME 78: the routed point's rows decide each of its services' forms, route_how) */
	if (!p_lan(&lan))
		return PV_OTHER;
	if (!omcid_ev_lan_held(lan, &key))
		return PV_NONE;
	*held = key;
	/* a ME 78 holds it (its handler bound it to P's LAN port: association 0 / 10 / 11 by its own id, 3 by the
	 * bridge port — omci_api_vlan_tagging_operation_conf_data_update), and it is in the MIB */
	if (key >> 16 == 78 && (*t78 = olt_find(M.mib, 78, (u16)key)) != NULL)
		return PV_78;
	return PV_OTHER;
}

/* does a bridge port's effective filter pass every tagged VID (no ME 84 programmed: a count of 0 programs none —
 * omci_api_vlan_tagging_filter_data_update) */
static bool port_any(u16 me47)
{
	u16 v[12], mask;
	u8 n, fl;
	if (!port_filter(me47, v, &n, &mask, &fl))
		return true;
	/* tagged frames passed, the VID not compared, or negative filtering (every VID but the listed: "any" is
	 * the nearest the pairs can say) */
	return !(fl & 0x40u) && ((fl & 0x80u) || !(mask & 0x0fffu) || !(fl & 0x20u));
}

static bool port_takes_untagged(u16 me47)
{
	u16 v[12], mask;
	u8 n, fl;
	return !port_filter(me47, v, &n, &mask, &fl) || (fl & 0x04u);
}

/* a VID of the map (an int, OMCID_PL_VID_UNTAGGED or OMCID_PL_VID_ANY) through a bridge port */
static bool port_takes_v(u16 me47, s32 t)
{
	if (t == OMCID_PL_VID_UNTAGGED)
		return port_takes_untagged(me47);
	if (t == OMCID_PL_VID_ANY)
		return port_any(me47);
	return t >= 0 && port_takes(me47, (u16)t);
}

/* the tagged VIDs that cross unchanged between P's own bridge port (the router-side admission) and port p: those both admit
 * (the list of whichever restricts, p's first) into v[]; true (and n 0) = every VID ("any": neither filters) */
static bool cand_vids(const struct pl_port *p, u16 *v, u8 *n)
{
	u16 c[12];
	bool has;
	u8 k;
	*n = 0;
	if (port_any(p->me) && port_any(M.lan_me))
		return true;
	k = filter_of(port_any(p->me) ? M.lan_me : p->me, c, 12, &has);
	for (u8 i = 0; i < k; i++)
		if (port_takes(p->me, c[i]) && port_takes(M.lan_me, c[i]))
			v[(*n)++] = c[i];
	return false;
}

/* no VLAN operation at P — frames cross the router point unchanged both ways, so a VID reaches this port when
 * both P's own bridge port (the router-side admission) and this one admit it: {v -> v} for each such VID; "any" when
 * neither filters; untagged when both pass untagged frames. us_too false = a downstream broadcast port (ds only). The
 * number of entries */
static u8 svc_vids_open(struct omcid_pl_svc *s, const struct pl_port *p, bool us_too)
{
	u16 v[12];
	u8 n;
	if (cand_vids(p, v, &n)) {
		if (us_too)
			svc_vid(s->us, &s->nus, OMCID_PL_VID_ANY, OMCID_PL_VID_ANY, -1);
		svc_vid(s->ds, &s->nds, OMCID_PL_VID_ANY, OMCID_PL_VID_ANY, -1);
	}
	for (u8 i = 0; i < n; i++) {
		if (us_too)
			svc_vid(s->us, &s->nus, v[i], v[i], -1);
		svc_vid(s->ds, &s->nds, v[i], v[i], -1);
	}
	if (port_takes_untagged(p->me) && port_takes_untagged(M.lan_me)) {
		if (us_too)
			svc_vid(s->us, &s->nus, OMCID_PL_VID_UNTAGGED, OMCID_PL_VID_UNTAGGED, -1);
		svc_vid(s->ds, &s->nds, OMCID_PL_VID_UNTAGGED, OMCID_PL_VID_UNTAGGED, -1);
	}
	return us_too ? s->nus : s->nds;
}

/* the router point's VLAN operation is a ME 78 (G.988 9.3.12; the modes as its handler realises them, omcid_api_vlan.c
 * ev78_us_mode_1 / _2 / ev78_ds_mode_1). Tagging sits farther from the bridge than filtering (9.3.12), so P's own bridge port
 * (ME 84) and this port see the TREATED frame upstream. Upstream mode 0 — frames as sent: what crosses unchanged (as G6);
 * 1 — every frame (untagged or single-tagged) tagged / overwritten with attr 2's TCI: {untagged -> V} and {"any" -> V}, the
 * TCI's priority, when both ports admit V; 2 — attr 2's tag added: {untagged -> V} (a tagged frame leaves double-tagged — not a
 * pair: the why says so). Downstream mode 0 — as received (the OLT's VID reaches the router); 1 — the outer tag removed
 * (untagged at the router). us_too false = a downstream broadcast port (ds only). The number of entries */
static u8 svc_vids_78(struct omcid_pl_svc *s, const struct pl_port *p, const struct me *t78, bool us_too)
{
	u8 us = (u8)olt_num(t78, 1), ds = (u8)olt_num(t78, 3);
	u16 tci = (u16)olt_num(t78, 2), V = tci & 0x0fffu, v[12];
	s8 pcp = (s8)(tci >> 13);
	u8 n;
	bool any;
	bool ou = false;   /* the owner's PVID merged: the router's untagged frames are the owner's */
	if (us > 2 || ds > 1)
		return 0;   /* not a mode the handler realises (the validate refuses it) */
	/* the owner's rows at the head of the ME 78's table — their pairs first, R7 */
	if (M.has_m78 && M.m78 == t78->instance && m78_in_force()) {
		const struct omcid_intent *in = &g_map.intent;
		u8 r[16];
		if (in->has_untag && port_takes_v(p->me, olt_side(&in->untag)) && port_takes_v(M.lan_me, olt_side(&in->untag))) {
			if (us_too)
				svc_vid(s->us, &s->nus, OMCID_PL_VID_UNTAGGED, olt_side(&in->untag), 0);
			svc_vid(s->ds, &s->nds, OMCID_PL_VID_UNTAGGED, olt_side(&in->untag), -1);
			s->rules |= 1u << 6;
		}
		ou = in->has_untag;
		for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++) {
			s32 ov = olt_side(&in->tr[i]), rv;
			ou = ou || omcid_vid_map_wrapped(&in->tr[i]);   /* (the router's untagged frames are the owner's u:V.R pair) */
			if (!omcid_place_row_tvlan(&in->tr[i], r) || !m78_holds(r) || !port_takes_v(p->me, ov) ||
			    !port_takes_v(M.lan_me, ov))
				continue;
			rv = omcid_vid_map_wrapped(&in->tr[i]) ? OMCID_PL_VID_UNTAGGED : (s32)in->tr[i].from_vid;
			if (us_too)
				svc_vid(s->us, &s->nus, rv, ov, in->tr[i].to_pcp < 8 ? in->tr[i].to_pcp : -1);
			svc_vid(s->ds, &s->nds, rv, ov, -1);
			s->rules |= 1u << 6;
		}
	}
	if (!us_too || us == 0) {
		/* what reaches the port unchanged (a broadcast port downstream: its frames before the strip) */
		any = cand_vids(p, v, &n);
		if (any) {
			if (us_too)
				svc_vid(s->us, &s->nus, OMCID_PL_VID_ANY, OMCID_PL_VID_ANY, -1);
			svc_vid(s->ds, &s->nds, OMCID_PL_VID_ANY, ds ? OMCID_PL_VID_UNTAGGED : OMCID_PL_VID_ANY, -1);
		}
		for (u8 i = 0; i < n; i++) {
			if (us_too)
				svc_vid(s->us, &s->nus, v[i], v[i], -1);
			svc_vid(s->ds, &s->nds, ds ? OMCID_PL_VID_UNTAGGED : (s32)v[i], v[i], -1);
		}
		if (!ou && port_takes_untagged(p->me) && port_takes_untagged(M.lan_me)) {
			if (us_too)
				svc_vid(s->us, &s->nus, OMCID_PL_VID_UNTAGGED, OMCID_PL_VID_UNTAGGED, -1);
			svc_vid(s->ds, &s->nds, OMCID_PL_VID_UNTAGGED, OMCID_PL_VID_UNTAGGED, -1);
		}
		return us_too ? s->nus : s->nds;
	}
	if (!port_takes(p->me, V) || !port_takes(M.lan_me, V))
		return 0;
	if (!ou)
		svc_vid(s->us, &s->nus, OMCID_PL_VID_UNTAGGED, V, pcp);
	if (us == 1)
		svc_vid(s->us, &s->nus, OMCID_PL_VID_ANY, V, pcp);
	svc_vid(s->ds, &s->nds, ds ? OMCID_PL_VID_UNTAGGED : (s32)V, V, -1);
	return s->nus;
}

/* the why of a ME 78 router point */
static void why_78(char *b, u32 n, const struct me *t78, bool bcast, bool none)
{
	static const char *const usw[3] = { "frames pass as sent", "frames tagged with VID %u", "VID %u added" };
	u8 us = (u8)olt_num(t78, 1), ds = (u8)olt_num(t78, 3);
	u16 V = (u16)olt_num(t78, 2) & 0x0fffu;
	char up[40];
	if (us > 2 || ds > 1) {
		snprintf(b, n, "the router point's VLAN operation (ME 78 0x%04x) has modes omcid does not realise (%u / %u)",
			 (unsigned)t78->instance, (unsigned)us, (unsigned)ds);
		return;
	}
	snprintf(up, sizeof up, usw[us], (unsigned)V);
	if (none)
		snprintf(b, n, "%sthe router point's VLAN operation (ME 78 0x%04x: %s upstream) leaves no VLAN both its filter "
			 "and the router's bridge port's admit", bcast ? "downstream only; " : "", (unsigned)t78->instance, up);
	else
		snprintf(b, n, "%sthe router point's VLAN operation (ME 78 0x%04x): %s upstream, %s downstream%s",
			 bcast ? "downstream only; " : "", (unsigned)t78->instance, up,
			 ds ? "the outer tag removed" : "frames as received", us == 2 && !bcast ? " (a tagged frame gets a second tag)" : "");
}

/* is bridge port me47 one R6 put a LOCAL ME 171 behind (its DISCARD defaults drop every frame but the row's)? */
static bool r6_bound(u16 me47)
{
	for (u32 i = 0; i < M.nr6b; i++)
		if (M.r6b[i] == me47)
			return true;
	return false;
}

/* P's rows other than the defaults (the ones a frame is tested against first): `vid` >= 0 = does one's single-tag
 * filter take tagged VID vid (its VID, or any VID); olt true = does one send `vid` to the OLT (its treated VID — downstream, a
 * frame of that VID meets that row's inverse, not the default) */
static bool rows_take(u16 vid, bool olt)
{
	for (u32 r = 0; r < M.nrow; r++) {
		struct omcid_ev_fields f;
		const u8 *row = M.row_rule[r] == 6 ? M.row_olt[r] : M.row[r];
		u16 wo;
		omcid_ev_row_decode(row, &f);
		if (f.f_o_prio != 15 || f.f_i_prio == 14 || f.t_remove == 3)
			continue;   /* a double-tag row, the tagged defaults, a discard */
		if (!olt) {
			if (f.f_i_prio < 14 && (f.f_i_vid == vid || f.f_i_vid == 4096))
				return true;
			continue;
		}
		if (omcid_place_wrapped_row(row, &wo, NULL)) {
			if (wo == vid)
				return true;   /* the owner's u:V.R pair sends V, its outer tag */
			continue;
		}
		/* the OLT side (the untagged rows count: their inverse takes the VID back downstream) */
		if (f.t_i_prio != 15 && (f.t_i_vid == vid || (f.t_i_vid == 4096 && f.f_i_prio < 14 && f.f_i_vid == vid)))
			return true;
		if (f.t_i_prio == 15 && !f.t_remove && f.f_i_prio < 14 && f.f_i_vid == vid)
			return true;
	}
	return false;
}

/* another unicast port of P's bridge (the OLT's, not a downstream broadcast GEM) that passes VID t upstream */
static bool other_takes(const struct pl_port *p, s32 t)
{
	for (u32 j = 0; j < M.nport; j++) {
		const struct pl_port *q = &M.port[j];
		struct me *gi;
		if (q == p || q->bridge != M.lan_bridge || (q->tp != 3 && q->tp != 5) || omcid_overlay_is_local(47, q->me))
			continue;
		gi = q->tp == 5 ? olt_find(M.mib, 266, q->ptr) : NULL;
		if (gi && olt_num(gi, 2) == 6)
			continue;
		if (t == OMCID_PL_VID_ANY || port_takes_v(q->me, t))
			return true;   /* (for "any": any other unicast port at all makes it ambiguous) */
	}
	return false;
}

/* P's default rule for single-tagged frames (G.988 9.3.13: filter outer priority 15, inner 14 — a tagged frame no
 * other row takes) when it PASSES them unchanged (nothing removed and nothing added, or the tag removed and re-added as
 * copied): the router's tagged VLANs other than the rows' cross P as they are. Upstream, {v -> v} for each VID P's own bridge
 * port and this port admit that no other row takes and that reaches no other unicast port of P's bridge (an ambiguous VID is
 * left out: never a duplicate made from a default); "any" only for the bridge's one unicast port when neither filters; none
 * behind an R6 LOCAL ME 171 (its DISCARD defaults drop them). Downstream {v -> v} where no row sends v to the OLT (that row's
 * inverse takes it back). Tagged frames only: an untagged OLT side says nothing about one port. us_too false = a
 * downstream broadcast port. The number of entries added */
static u8 svc_vids_default(struct omcid_pl_svc *s, const struct pl_port *p, bool us_too)
{
	struct omcid_ev_fields d;
	bool found = false;
	u8 added = 0, n;
	u16 v[12];
	for (u32 r = 0; r < M.nrow && !found; r++) {
		omcid_ev_row_decode(M.row[r], &d);
		found = d.f_o_prio == 15 && d.f_i_prio == 14;
	}
	if (!found || d.t_o_prio != 15 ||
	    !((d.t_remove == 0 && d.t_i_prio == 15) || (d.t_remove == 1 && d.t_i_prio == 8 && d.t_i_vid == 4096)))
		return 0;
	if (us_too && r6_bound(p->me))
		return 0;
	for (u32 r = 0; r < M.nrow; r++) {
		struct omcid_ev_fields f;
		omcid_ev_row_decode(M.row_rule[r] == 6 ? M.row_olt[r] : M.row[r], &f);
		if (f.f_o_prio == 15 && f.f_i_prio < 14 && f.f_i_vid == 4096 && f.t_remove != 3)
			return 0;   /* a row takes every tagged VID: the default never applies */
	}
	if (cand_vids(p, v, &n)) {
		if (!us_too || !other_takes(p, OMCID_PL_VID_ANY)) {
			if (us_too)
				svc_vid(s->us, &s->nus, OMCID_PL_VID_ANY, OMCID_PL_VID_ANY, -1);
			svc_vid(s->ds, &s->nds, OMCID_PL_VID_ANY, OMCID_PL_VID_ANY, -1);
			added++;
		}
		return added;
	}
	for (u8 i = 0; i < n; i++) {
		bool ds = !rows_take(v[i], true);
		if (us_too && (rows_take(v[i], false) || other_takes(p, v[i])))
			continue;
		if (us_too)
			svc_vid(s->us, &s->nus, v[i], v[i], -1);
		if (ds)
			svc_vid(s->ds, &s->nds, v[i], v[i], -1);
		if (us_too || ds)
			added++;
	}
	return added;
}

/* does bridge `bridge` (not P's) serve only UNIs the module does not have — at least one UNI-side port, and every
 * one of them on a PPTP / VEIP the MIB lacks (the R2 test, r2_candidate)? The first such port into *u */
static bool bridge_absent_uni(u16 bridge, const struct pl_port **u)
{
	bool any = false;
	*u = NULL;
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		if (q->bridge != bridge || !uni_side(q->tp))
			continue;
		if (r2_candidate(q))
			return false;
		if (!*u)
			*u = q;
		any = true;
	}
	return any;
}

static s32 mc_ds_router(u8 ctrl, u16 tci, s32 ani)
{
	if (ctrl == 0)
		return ani;
	if (ctrl == 1)
		return OMCID_PL_VID_UNTAGGED;
	if (ctrl <= 7)
		return (s32)(tci & 0x0fffu);
	return OMCID_PL_VID_NULL;   /* not a control omcid realises (the update fails) */
}

static const char *mc_proto(u8 v, char *b, u32 n)
{
	if (v == 16 || v == 17)
		snprintf(b, n, "MLDv%u", (unsigned)(v - 15u));
	else
		snprintf(b, n, "IGMPv%u", (unsigned)v);
	return b;
}

/* the router's multicast subscriber (the ME 310 of the router's bridge port, G.988 9.3.28: its instance is the bridge
 * port's) into *sub (NULL = none) and its profile — the first package row's profile pointer, else attribute 2: msc_update's
 * choice (ME 309, else 65531; NULL = none) */
static struct me *mc_sub_prof(struct me **sub)
{
	const struct omci_msc_inst *mi;
	struct me *prof;
	u16 pid;
	*sub = M.has_lan ? olt_find(M.mib, 310, M.lan_me) : NULL;
	if (!*sub)
		return NULL;
	mi = omci_mcast_msc((*sub)->instance);
	pid = mi && mi->n ? get_be16(mi->pkg[0] + 10) : (u16)olt_num(*sub, 2);
	if ((prof = mib_me_find(M.mib, 309, pid)) == NULL)
		prof = mib_me_find(M.mib, 65531, pid);
	return prof;
}

static void mc_prof_read(const struct me *prof, u16 sub, struct omcid_pl_igmp *g)
{
	bool ext = prof->class_id != 309;
	const u8 *pd = prof->data, *t = pd + (ext ? EMOP_D_DS_TCI : MOP_D_DS_TCI);
	g->version = pd[MOP_D_VERSION];
	g->us_ctrl = pd[MOP_D_US_CTRL];
	g->us_tci = get_be16(pd + MOP_D_US_TCI);
	g->zte = mib_me_find(M.mib, 65282, prof->instance) != NULL;
	g->ds_ctrl = g->zte ? 0 : t[0];
	g->ds_tci = g->zte ? 0 : get_be16(t + 1);
	g->alu = g->zte ? 0 : omcid_alu_mc_tags(M.mib, sub, &g->us_ctrl, &g->ds_ctrl, &g->ds_tci, &g->alu_us, &g->alu_ds);
	if (!ext) {
		const struct omci_mop_inst *in = omci_mcast_mop(prof->instance);
		g->groups = in ? in->nd : 0;
	} else {
		const struct omci_emop_inst *in = omci_mcast_emop(prof->instance);
		g->groups = in ? in->nd : 0;
	}
}

static void mc_vid_add(s32 *v, u8 *n, u8 max, s32 x)
{
	for (u8 i = 0; i < *n; i++)
		if (v[i] == x)
			return;
	if (*n < max)
		v[(*n)++] = x;
}

/* the VIDs a multicast service's frames come from the OLT with: its profile's dynamic ACL rows (0 = an untagged flow), then
 * its multicast port's ME 84; none = every VID (OMCID_PL_VID_ANY). At most max, each once, in that order */
static u8 mc_ani_vids(const struct me *prof, const struct pl_port *p, s32 *v, u8 max)
{
	u8 n = 0;
	if (prof && prof->class_id == 309) {
		const struct omci_mop_inst *in = omci_mcast_mop(prof->instance);
		for (u32 i = 0; in && i < in->nd; i++)
			if (in->d[i].have[0]) {
				u16 x = get_be16(in->d[i].part[0] + 4) & 0x0fffu;
				mc_vid_add(v, &n, max, x ? (s32)x : OMCID_PL_VID_UNTAGGED);
			}
	} else if (prof) {
		const struct omci_emop_inst *in = omci_mcast_emop(prof->instance);
		for (u32 i = 0; in && i < in->nd; i++) {
			u16 x = get_be16(in->d[i].part[0] + 4) & 0x0fffu;
			mc_vid_add(v, &n, max, x ? (s32)x : OMCID_PL_VID_UNTAGGED);
		}
	}
	if (p) {
		u16 f[12];
		bool has;
		u8 k = filter_of(p->me, f, 12, &has);
		for (u8 i = 0; i < k; i++)
			mc_vid_add(v, &n, max, f[i]);
	}
	if (!n)
		mc_vid_add(v, &n, max, OMCID_PL_VID_ANY);
	return n;
}

enum { TV_UNTAG = 1, TV_ONE, TV_MANY, TV_UNKNOWN, TV_TWO };
struct tv_tag { u8 kind; u16 vid; s8 pcp; };   /* pcp -1 = the router's own (kept) */

static struct { bool valid; u32 gen; u16 sub; u8 us_ctrl, ds_ctrl; u16 us_tci, ds_tci; } g_tv;   /* what msc_update is told */

bool omcid_place_mc_tags(const struct mib *mib, u16 sub, u8 *us_ctrl, u16 *us_tci, u8 *ds_ctrl, u16 *ds_tci)
{
	if (!g_tv.valid || !mib || mib->gen != g_tv.gen || sub != g_tv.sub)
		return false;
	*us_ctrl = g_tv.us_ctrl;
	*us_tci = g_tv.us_tci;
	*ds_ctrl = g_tv.ds_ctrl;
	*ds_tci = g_tv.ds_tci;
	return true;
}

static void tv_why(const char *reason, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void tv_why(const char *reason, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(g_map.tv_st.why, sizeof g_map.tv_st.why, fmt, ap);
	va_end(ap);
	g_map.tv_st.reason = reason;
}

/* the checks' verdict for the router's port, a choice set or not (g_map.tv_can: tv.json `choosable`): false + the reason a
 * choice would be refused with, in plain words without "not in force" (the setting's own state says that) */
static bool tv_cannot(const char *reason, const char *fmt, ...) ATTR_PRINTF(2, 3);
static bool tv_cannot(const char *reason, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(g_map.tv_can.why, sizeof g_map.tv_can.why, fmt, ap);
	va_end(ap);
	g_map.tv_can.reason = reason;
	g_map.tv_can_ok = false;
	return false;
}

/* S, the VIDs the TV comes with, as one tag shape: every VID (or none named) = unknown; untagged only; one VID only; several */
static struct tv_tag tv_shape(const s32 *v, u8 n)
{
	struct tv_tag t = { TV_UNKNOWN, 0, -1 };
	bool untag = false, many = false;
	u8 ntag = 0;
	for (u8 i = 0; i < n; i++) {
		if (v[i] == OMCID_PL_VID_ANY || v[i] < OMCID_PL_VID_UNTAGGED)
			return t;
		if (v[i] == OMCID_PL_VID_UNTAGGED)
			untag = true;
		else if (!ntag++)
			t.vid = (u16)v[i];
		else if ((u16)v[i] != t.vid)
			many = true;
	}
	t.kind = many || (untag && ntag) ? TV_MANY : untag ? TV_UNTAG : ntag ? TV_ONE : TV_UNKNOWN;
	return t;
}

/* "untagged" / "on VLAN N" */
static void tv_words(s32 v, char *b, u32 n)
{
	if (v == OMCID_PL_VID_UNTAGGED)
		snprintf(b, n, "untagged");
	else
		snprintf(b, n, "on VLAN %d", (int)v);
}

enum { TV_PLAIN_NONE = 0, TV_PLAIN_ROWS, TV_PLAIN_78, TV_PLAIN_OTHER };
static u8 tv_plain(const struct me **t78)
{
	struct me *t = NULL;
	u32 held = 0;
	u8 pv;
	*t78 = NULL;
	if (M.has_p171)
		return TV_PLAIN_ROWS;
	pv = M.has_lan ? p_vlan_op(&t, &held) : PV_OTHER;
	*t78 = t;
	return pv == PV_NONE ? TV_PLAIN_NONE : pv == PV_78 && t ? TV_PLAIN_78 : TV_PLAIN_OTHER;
}

static struct tv_tag tv_of_out(s32 o, struct tv_tag in)
{
	if (o == PL_OUT_UNTAGGED)
		return (struct tv_tag){ TV_UNTAG, 0, -1 };
	if (o >= 0)
		return (struct tv_tag){ TV_ONE, (u16)o, in.kind == TV_ONE ? in.pcp : (s8)0 };
	return (struct tv_tag){ TV_UNKNOWN, 0, -1 };
}

/* upstream: what a join tagged t (an IPv4 frame) leaves P's plain VLAN handling as */
static struct tv_tag plain_us(struct tv_tag t)
{
	const struct me *t78;
	u8 k = tv_plain(&t78);
	if (t.kind != TV_UNTAG && t.kind != TV_ONE)
		return (struct tv_tag){ TV_UNKNOWN, 0, -1 };
	if (k == TV_PLAIN_NONE)
		return t;
	if (k == TV_PLAIN_ROWS) {
		s32 v = t.kind == TV_UNTAG ? OMCID_PL_VID_UNTAGGED : (s32)t.vid;
		return tv_of_out(row_out(row_take(v, 1), v), t);
	}
	if (k == TV_PLAIN_78) {   /* G.988 9.3.12 attr 1 as its handler realises it: 1 every frame tagged the TCI, 2 a tag added */
		u8 m = (u8)olt_num(t78, 1);
		u16 tci = (u16)olt_num(t78, 2);
		if (m == 0)
			return t;
		if (m == 1 || t.kind == TV_UNTAG)
			return (struct tv_tag){ TV_ONE, tci & 0x0fffu, (s8)(tci >> 13) };
		return (struct tv_tag){ TV_TWO, 0, -1 };
	}
	return (struct tv_tag){ TV_UNKNOWN, 0, -1 };
}

/* downstream: what the router gets for TV frames of shape S through P's plain VLAN handling — a ME 171's inverse (the router
 * VID whose upstream row sends S's VID; none = S unchanged, INFERENCE: the default rows pass), a ME 78's downstream mode */
static struct tv_tag plain_ds(struct tv_tag S)
{
	const struct me *t78;
	u8 k = tv_plain(&t78);
	if (k == TV_PLAIN_78)
		return olt_num(t78, 3) == 1 ? (struct tv_tag){ TV_UNTAG, 0, -1 } : S;
	if (k == TV_PLAIN_OTHER)
		return (struct tv_tag){ TV_UNKNOWN, 0, -1 };
	if (k == TV_PLAIN_ROWS && S.kind == TV_ONE) {
		for (u32 r = 0; r < M.nrow; r++) {
			struct omcid_ev_fields f;
			s32 v;
			omcid_ev_row_decode(M.row[r], &f);
			if (f.f_o_prio != 15)
				continue;
			v = f.f_i_prio == 15 ? OMCID_PL_VID_UNTAGGED : (f.f_i_prio == 14 || f.f_i_vid >= 4096) ? -9 : (s32)f.f_i_vid;
			if (v == -9)
				continue;
			if (row_out((int)r, v) == (s32)S.vid)
				return v == OMCID_PL_VID_UNTAGGED ? (struct tv_tag){ TV_UNTAG, 0, -1 } : (struct tv_tag){ TV_ONE, (u16)v, -1 };
		}
	}
	return S;
}

struct tv_eval { struct me *sub; const struct omci_msc_inst *mi; struct omcid_pl_igmp g; struct tv_tag S, R, J; bool nosub; u8 lan; };

/* the router's port has no subscriber — refused where the OLT set up a profile anyway, or P's bridge port leads to no
 * LAN port; else ok, the arm's LAN and the TV's VID (S, when the multicast port names one). Whether the joins reach the operator,
 * the plain egress set and `now` are judged after the realisation (tv_nosub_dry) */
static bool tv_nosub_check(struct tv_eval *e, const struct pl_port *mp)
{
	static const u16 mcls[3] = { 309, 65531, 65282 };
	struct omci_ctx *c = M.ctx ? M.ctx : M.mib->ctx;
	struct me *bp = olt_find(M.mib, 47, M.lan_me);
	s32 v[OMCID_PL_VIDS];
	for (u32 k = 0; k < 3; k++)
		if (olt_next(M.mib, mcls[k], NULL))
			return tv_cannot(OMCID_PL_R_PROFILE_NO_SUBSCRIBER, "the OLT set up a multicast profile (ME %u) but no subscriber for "
					 "the router's port", (unsigned)mcls[k]);
	if (!bp || (bp->data[3] != 1 && bp->data[3] != 11 && bp->data[3] != 7) || !c ||
	    omci_api_uni2lan(c, get_be16(bp->data + 4), &e->lan) != 0)
		return tv_cannot(OMCID_PL_R_NO_TV, "the router's bridge port 0x%04x leads to no LAN port the module can set the TV's tag "
				 "on", (unsigned)M.lan_me);
	e->nosub = true;
	e->S = tv_shape(v, mc_ani_vids(NULL, mp, v, OMCID_PL_VIDS));
	g_map.tv_nosub = true;
	g_map.tv_lan = e->lan;
	g_map.tv_s = e->S.kind == TV_UNTAG ? OMCID_PL_VID_UNTAGGED : e->S.kind == TV_ONE ? (s32)e->S.vid : OMCID_PL_VID_NULL;
	g_map.tv_can_ok = true;
	snprintf(g_map.tv_can.why, sizeof g_map.tv_can.why, "the module can deliver the TV untagged or on a VLAN of the owner's "
		 "choice; the router's channel requests cross as the router port's VLAN rules send them");
	g_map.tv_can.reason = NULL;
	return true;
}

/* "do not deliver" needs only a TV service reaching the router's port and that port's LAN (the multicast core's port
 * number: the subscriber's binding, else the router's bridge port's TP) — none of the tag checks below */
static void tv_off_check(const struct me *sub)
{
	const struct omci_msc_inst *mi = sub ? omci_mcast_msc(sub->instance) : NULL;
	struct omci_ctx *c = M.ctx ? M.ctx : M.mib->ctx;
	struct me *bp = olt_find(M.mib, 47, M.lan_me);
	u8 lan = 0;
	if (mi && mi->lan >= 0)
		lan = (u8)mi->lan;
	else if (!bp || (bp->data[3] != 1 && bp->data[3] != 11 && bp->data[3] != 7) || !c ||
		 omci_api_uni2lan(c, get_be16(bp->data + 4), &lan) != 0)
		return;
	g_map.tv_can_off = true;
	g_map.tv_off_lan = lan;
}

static bool tv_check(struct tv_eval *e)
{
	struct me *prof;
	const struct pl_port *mp = NULL;
	s32 v[OMCID_PL_VIDS];
	u8 n;
	memset(e, 0, sizeof *e);
	for (u32 i = 0; i < M.nport && !mp; i++)   /* (TV281: the TP-6 port of a service profile pointer is a service port: own) */
		if (M.port[i].tp == 6 && M.has_lan && M.port[i].bridge == M.lan_bridge &&
		    (M.port[i].own || !omcid_overlay_is_local(47, M.port[i].me)))
			mp = &M.port[i];
	if (!mp)
		return tv_cannot(OMCID_PL_R_NO_TV, "the OLT has set up no TV (multicast) service that reaches the router's port");
	prof = mc_sub_prof(&e->sub);
	tv_off_check(e->sub);
	if (!e->sub)
		return tv_nosub_check(e, mp);
	e->mi = omci_mcast_msc(e->sub->instance);
	if (!prof || !e->mi || e->mi->lan < 0)
		return tv_cannot(OMCID_PL_R_NO_TV, "the OLT's multicast subscriber for the router's port (ME 310 0x%04x) %s",
				 (unsigned)e->sub->instance, !prof ? "names no multicast profile" : "is bound to no LAN port");
	mc_prof_read(prof, e->sub->instance, &e->g);
	if (e->g.zte)
		return tv_cannot(OMCID_PL_R_ZTE_TAGS, "the OLT sets the TV's tags towards the router itself (ZTE ME 65282 0x%04x)",
				 (unsigned)prof->instance);
	if (e->g.ds_ctrl > 7 || e->g.us_ctrl > 3)
		return tv_cannot(OMCID_PL_R_OLT_CONTROL, "the OLT's multicast profile (ME %u 0x%04x) names a tag control the module does "
				 "not carry out", (unsigned)prof->class_id, (unsigned)prof->instance);
	n = mc_ani_vids(prof, mp, v, OMCID_PL_VIDS);
	e->S = tv_shape(v, n);
	/* R: the router's side as the OLT set it — its downstream control (5-7 realised as 2-4); control 0 leaves the multicast
	 * egress set off, so the TV frames meet P's plain VLAN handling */
	if (e->g.ds_ctrl == 1)
		e->R = (struct tv_tag){ TV_UNTAG, 0, -1 };
	else if (e->g.ds_ctrl >= 2)
		e->R = (struct tv_tag){ TV_ONE, e->g.ds_tci & 0x0fffu, -1 };
	else
		e->R = plain_ds(e->S);
	g_map.tv_now = e->R.kind == TV_UNTAG ? OMCID_PL_VID_UNTAGGED : e->R.kind == TV_ONE ? (s32)e->R.vid : OMCID_PL_VID_NULL;
	/* J: the joins as the OLT's design has them leave the module — its upstream control on a join tagged R (the multicast
	 * ingress set, in place of P's plain one); control 0 leaves that set off, so the joins meet P's plain VLAN
	 * handling (a join the router sends on its own VLAN leaves on the line's VLAN through P's own row) */
	{
		const struct omcid_pl_igmp *g = &e->g;
		const struct tv_tag R = e->R;
		if (g->us_ctrl == 1)
			e->J = R.kind == TV_UNTAG ? (struct tv_tag){ TV_ONE, g->us_tci & 0x0fffu, (s8)(g->us_tci >> 13) } :
			       R.kind == TV_ONE ? (struct tv_tag){ TV_TWO, 0, -1 } : (struct tv_tag){ TV_UNKNOWN, 0, -1 };
		else if (g->us_ctrl == 2)
			e->J = (struct tv_tag){ TV_ONE, g->us_tci & 0x0fffu, (s8)(g->us_tci >> 13) };
		else if (g->us_ctrl == 3)
			e->J = (struct tv_tag){ TV_ONE, g->us_tci & 0x0fffu, R.kind == TV_UNTAG ? (s8)(g->us_tci >> 13) : (s8)-1 };
		else
			e->J = plain_us(R);
	}
	if (e->J.kind == TV_TWO)
		return tv_cannot(OMCID_PL_R_TWO_TAGS, "the OLT expects the router's channel requests with two tags, which the module "
				 "cannot add");
	if (e->J.kind != TV_UNTAG && e->J.kind != TV_ONE)
		return tv_cannot(OMCID_PL_R_JOIN_VLAN_UNKNOWN, "the module cannot tell which VLAN the OLT expects the router's channel "
				 "requests on (it names no single VLAN for its TV, or the router port's VLAN handling does not carry them)");
	g_map.tv_can_ok = true;
	snprintf(g_map.tv_can.why, sizeof g_map.tv_can.why, "the module can deliver the TV untagged or on a VLAN of the owner's "
		 "choice, its channel requests going back as the OLT expects them");
	g_map.tv_can.reason = NULL;
	return true;
}

/* R7's TV arm: the checks always (the dry evaluation); with a choice, its controls — or its refusal, the checks' reason */
static void place_tv(const struct omcid_intent *in)
{
	struct tv_eval e;
	struct tv_tag J, R;
	u8 us, ds;
	u16 utci = 0, dtci = 0;
	bool ok = tv_check(&e);
	g_map.tv_join = OMCID_PL_VID_NULL;
	if (!in->has_mc)
		return;
	if (in->mc_off) {   /* nothing of the TV's tags changes; the joins are held back at the realisation (tv_realise) */
		if (g_map.tv_can_off)
			g_map.tv_off_want = true;
		else
			tv_why(g_map.tv_can.reason ? g_map.tv_can.reason : OMCID_PL_R_NO_TV, "not in force: %s", g_map.tv_can.why[0] ?
			       g_map.tv_can.why : "the router's port leads to no LAN port");
		return;
	}
	if (!ok) {
		tv_why(g_map.tv_can.reason, "not in force: %s", g_map.tv_can.why);
		return;
	}
	if (e.nosub) {   /* the multicast egress set alone (strip, or replace the VID), realised by tv_realise */
		g_map.tv_want = true;
		g_map.tv_sub = M.lan_me;
		g_map.tv_ds_ctrl = in->mc_untag ? 1u : 4u;
		g_map.tv_ds_tci = in->mc_untag ? 0u : in->mc_vid;
		return;
	}
	J = e.J;
	R = e.R;
	/* downstream to X — the multicast egress set always ON while the choice is in force (a control 0 would hand the frames
	 * to P's plain VLAN handling): strip (a no-op on an untagged frame), or replace the VID (an untagged frame gets the tag) */
	if (in->mc_untag) {
		ds = 1;
	} else {
		ds = 4;
		dtci = (u16)(((e.g.ds_ctrl >= 2 ? (u32)(e.g.ds_tci >> 13) : 0u) << 13) | in->mc_vid);
	}
	/* upstream from X to J — the multicast ingress set always ON likewise: J untagged = strip (ours; a no-op on an untagged
	 * join); J one tag = add it (X untagged), the OLT's TCI (a priority the OLT's design fixes), else replace the VID */
	if (J.kind == TV_UNTAG) {
		us = OMCID_MC_US_STRIP;
	} else if (in->mc_untag) {
		us = 1;
		utci = (u16)(((J.pcp >= 0 ? (u32)J.pcp : 0u) << 13) | J.vid);
	} else if (J.pcp >= 0) {
		us = 2;
		utci = (u16)(((u32)J.pcp << 13) | J.vid);
	} else {
		us = 3;
		utci = J.vid;
	}
	g_map.tv_want = true;
	g_map.tv_sub = e.sub->instance;
	g_map.tv_us_ctrl = us;
	g_map.tv_us_tci = utci;
	g_map.tv_ds_ctrl = ds;
	g_map.tv_ds_tci = dtci;
	g_map.tv_join = J.kind == TV_UNTAG ? OMCID_PL_VID_UNTAGGED : (s32)J.vid;
	/* the joins' client VID back to R (the package rows' VID UNI; 4096 = untagged, the exception header's) */
	omci_mcc_tv_cvid_set(R.kind == TV_UNTAG || R.kind == TV_ONE, (u8)e.mi->lan, in->mc_untag ? 4096u : in->mc_vid,
			     R.kind == TV_ONE ? R.vid : 4096u);
}

static bool tv_pair_ours(struct omci_ctx *ctx, const struct omci_msc_inst *mi, u16 sub)
{
	return mi && mi->bound && mi->lan >= 0 &&
	       omci_api_mcast_ext_vlan_check(ctx, sub, (u16)mi->lan, mi->us_ctrl, mi->ds_ctrl) == 1;
}

static s32 p_walk1(u8 ds, s32 v, u8 pcp, u8 ety);

/* a walk's result as the map's VID: a VID, untagged; dropped or not followed = not established */
static s32 tv_form(s32 o)
{
	return o >= 0 ? o : o == PL_OUT_UNTAGGED ? OMCID_PL_VID_UNTAGGED : OMCID_PL_VID_NULL;
}

static void tv_nosub_dry(struct omci_ctx *ctx)
{
	if (!g_map.tv_nosub || !g_map.tv_can_ok)
		return;
	if (omci_api_lan_port_plain_egress_on(ctx, g_map.tv_lan) != 1) {
		(void)tv_cannot(OMCID_PL_R_NO_PORT_VLAN_SET, "the router's port has no VLAN handling of its own on this line, so the "
				"module cannot change the TV's tag alone");
		return;
	}
	if (g_map.tv_s != OMCID_PL_VID_NULL)
		g_map.tv_now = tv_form(p_walk1(1, g_map.tv_s, 0, 1));
}

/* the choice on the no-subscriber shape — the joins on X as P's plain rules send them (an IGMP join is IPv4) must
 * reach a service; then the multicast egress set, judged in force by the LAN row read back. Anything refused: nothing held */
static void tv_nosub_realise(struct omci_ctx *ctx, struct mib *mib, const struct omcid_intent *in)
{
	s32 x = in->mc_untag ? OMCID_PL_VID_UNTAGGED : (s32)in->mc_vid, j;
	char xw[24], jw[24];
	tv_words(x, xw, sizeof xw);
	j = g_map.tv_can_ok ? p_walk1(0, x, 0, 1) : PL_OUT_UNKNOWN;
	if (!g_map.tv_can_ok)
		tv_why(g_map.tv_can.reason, "not in force: %s", g_map.tv_can.why);
	else if (j == PL_OUT_UNKNOWN || j == PL_OUT_OTHER)
		tv_why(OMCID_PL_R_JOIN_VLAN_UNKNOWN, "not in force: the module cannot tell where the router's channel requests %s go", xw);
	else if (j == PL_OUT_DISCARD || !svc_takes(j))
		tv_why(OMCID_PL_R_JOINS_DROPPED, "not in force: the router's channel requests %s would not reach the operator (the router "
		       "port's VLAN rules drop them, or no service takes them)", xw);
	else
		g_map.tv_join = j;
	if (g_map.tv_join == OMCID_PL_VID_NULL) {
		(void)omci_mcast_port_tv_clear(ctx);
		return;
	}
	if (omci_mcast_port_tv_set(ctx, mib, g_map.tv_sub, g_map.tv_lan, g_map.tv_ds_ctrl, g_map.tv_ds_tci) == 0 &&
	    omci_api_mcast_ext_vlan_check(ctx, g_map.tv_sub, g_map.tv_lan, 0, g_map.tv_ds_ctrl) == 1) {
		g_map.tv_placed = true;
		tv_words(g_map.tv_join, jw, sizeof jw);
		tv_why(OMCID_PL_R_IN_FORCE, "in force: the router gets the TV %s; its channel requests leave the module %s, as the router "
		       "port's VLAN rules send them", xw, jw);
	} else {
		tv_why(OMCID_PL_R_WRITE_FAILED, "not in force: the module could not write the TV's tag handling on the router's port");
	}
}

static void tv_realise(struct omci_ctx *ctx, struct mib *mib, const struct omcid_intent *in)
{
	const struct omci_msc_inst *mi;
	bool was = g_tv.valid, nosub = g_map.tv_want && g_map.tv_nosub;
	u16 old_sub = g_tv.sub;
	tv_nosub_dry(ctx);
	if (!nosub)
		(void)omci_mcast_port_tv_clear(ctx);   /* (one program per LAN: the router port's own goes first) */
	if (g_map.tv_want && !nosub) {
		g_tv.valid = true;
		g_tv.gen = mib->gen;
		g_tv.sub = g_map.tv_sub;
		g_tv.us_ctrl = g_map.tv_us_ctrl;
		g_tv.us_tci = g_map.tv_us_tci;
		g_tv.ds_ctrl = g_map.tv_ds_ctrl;
		g_tv.ds_tci = g_map.tv_ds_tci;
	} else {
		memset(&g_tv, 0, sizeof g_tv);
		omci_mcc_tv_cvid_set(false, 0, 0, 0);
	}
	/* the choice gone (or moved): the subscriber it was on takes its profile's controls back */
	if (was && (!g_tv.valid || old_sub != g_tv.sub)) {
		mi = omci_mcast_msc(old_sub);
		if (mi && mi->owner)
			(void)omci_mcast_msc_retag(ctx, mib, old_sub);
	}
	/* the TV not delivered — the multicast core passes none of the router's joins on
	 * and drops the groups it holds for it, so no channel's forwarding entry exists for the router's port; the TV's tags stay as
	 * the OLT set them (the profile's controls, above) */
	omci_mcc_tv_block_set(ctx, g_map.tv_off_want, g_map.tv_off_want ? g_map.tv_off_lan : 0u);
	if (g_map.tv_off_want) {
		g_map.tv_off = true;
		tv_why(OMCID_PL_R_IN_FORCE, "in force: the TV is not delivered; the router's channel requests are not passed on, so no "
		       "channel reaches the router");
		return;
	}
	if (nosub) {
		tv_nosub_realise(ctx, mib, in);
		return;
	}
	if (!g_tv.valid)
		return;
	mi = omci_mcast_msc(g_tv.sub);
	if (mi && (!mi->tags || !mi->owner || mi->rc != 0 || mi->us_ctrl != g_tv.us_ctrl || mi->us_tci != g_tv.us_tci ||
		   mi->ds_ctrl != g_tv.ds_ctrl || mi->ds_tci != g_tv.ds_tci || !tv_pair_ours(ctx, mi, g_tv.sub))) {
		u8 prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
		(void)omci_mcast_msc_retag(ctx, mib, g_tv.sub);
		omcid_mib_origin(mib, prev);
	}
	mi = omci_mcast_msc(g_tv.sub);
	g_map.tv_placed = mi && mi->tags && mi->owner && mi->rc == 0 && mi->us_ctrl == g_tv.us_ctrl && mi->us_tci == g_tv.us_tci &&
			  mi->ds_ctrl == g_tv.ds_ctrl && mi->ds_tci == g_tv.ds_tci && tv_pair_ours(ctx, mi, g_tv.sub);
	if (g_map.tv_placed) {
		char xw[24], jw[24];
		tv_words(in->mc_untag ? OMCID_PL_VID_UNTAGGED : (s32)in->mc_vid, xw, sizeof xw);
		tv_words(g_map.tv_join, jw, sizeof jw);
		tv_why(OMCID_PL_R_IN_FORCE, "in force: the router gets the TV %s; its channel requests leave the module %s, as the OLT "
		       "expects them", xw, jw);
	} else {
		tv_why(OMCID_PL_R_WRITE_FAILED, "not in force: the module could not write the TV's tag handling on the router's port");
	}
}

static struct { bool valid; u32 gen; u16 inst; u32 lan, n, ndrop; u8 rows[OMCID_INTENT_TR_MAX + 1][16];
		u16 drop[OMCID_INTENT_TR_MAX]; } g_m78, g_m78_done;

bool omcid_place_me78_rows(const struct mib *mib, u16 inst, u8 (*rows)[16], u32 max, u32 *n, u32 *lan, u16 *drop, u32 *ndrop)
{
	*n = *ndrop = 0;
	if (!g_m78.valid || !mib || mib->gen != g_m78.gen || inst != g_m78.inst)
		return false;
	for (u32 i = 0; i < g_m78.n && i < max; i++)
		memcpy(rows[i], g_m78.rows[i], 16);
	*n = g_m78.n < max ? g_m78.n : max;
	*lan = g_m78.lan;
	*ndrop = g_m78.ndrop;
	memcpy(drop, g_m78.drop, g_m78.ndrop * sizeof drop[0]);
	return true;
}

static void m78_refresh(struct omci_ctx *ctx, struct mib *mib, u16 inst)
{
	struct me *t = mib_me_find(mib, 78, inst);
	if (t) {
		u8 prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
		if (omcid_me_refresh(ctx, mib, t) != OMCI_MR_OK)
			conflict(7, "ME 78 0x%04x could not take the owner's VLAN rows: its update was refused", (unsigned)inst);
		omcid_mib_origin(mib, prev);
	}
}

/* after the overlay's realisation: the ME 78 holds the rows this compile named (or, none named any more, its own operation
 * alone again); its update re-run only when they changed */
static void m78_realise(struct omci_ctx *ctx, struct mib *mib)
{
	bool was = g_m78_done.valid && g_m78_done.gen == mib->gen;
	u16 old = g_m78_done.inst;
	u32 nr = 0;
	int rc = 0;
	memset(&g_m78, 0, sizeof g_m78);
	if (M.has_m78 && (M.nm78 || M.nm78_drop)) {
		g_m78.valid = true;
		g_m78.gen = mib->gen;
		g_m78.inst = M.m78;
		g_m78.lan = M.m78_lan;
		g_m78.n = M.nm78;
		memcpy(g_m78.rows, M.m78_rows, sizeof g_m78.rows);
		g_m78.ndrop = M.nm78_drop;
		memcpy(g_m78.drop, M.m78_drop, sizeof g_m78.drop);
	}
	if (was && (!g_m78.valid || old != g_m78.inst))
		m78_refresh(ctx, mib, old);   /* the merge gone from that ME 78: its own operation alone */
	if (g_m78.valid && (!was || old != g_m78.inst || g_m78_done.n != g_m78.n || g_m78_done.ndrop != g_m78.ndrop ||
			    memcmp(g_m78_done.rows, g_m78.rows, g_m78.n * 16u) ||
			    memcmp(g_m78_done.drop, g_m78.drop, g_m78.ndrop * sizeof g_m78.drop[0]) ||
			    !omcid_me78_merged(g_m78.inst, &nr, &rc) || rc))
		m78_refresh(ctx, mib, g_m78.inst);
	g_m78_done = g_m78;
}

/* the merge holds this row (as named: a later pair with the same filter replaced it otherwise) */
static bool m78_holds(const u8 *row)
{
	for (u32 i = 0; i < M.nm78; i++)
		if (!memcmp(M.m78_rows[i], row, 16))
			return true;
	return false;
}

/* in force: the ME 78 holds the merge with every row named, written */
static bool m78_in_force(void)
{
	u32 nr = 0;
	int rc = -1;
	return M.has_m78 && g_m78.valid && omcid_me78_merged(M.m78, &nr, &rc) && rc == 0 && nr == g_m78.n + g_m78.ndrop;
}

/* the TV lane where no subscriber sets a downstream control — the TV meets P's plain egress set, so each OLT VID is
 * walked (P's handling not walked: as sent). With no VID named (every VID), also each OLT VID P's own rows send, so the lane says
 * where a TV on one of those VLANs arrives (the reseller's line: [any -> any, 41 -> 131, 2001 -> untagged]) */
static void tv_lane_plain(struct omcid_pl_svc *s)
{
	if (s->nds == 1 && s->ds[0].olt_vid == OMCID_PL_VID_ANY && M.has_p171)
		for (u32 r = 0; r < M.nrow; r++) {
			struct omcid_ev_fields f;
			s32 v, o;
			omcid_ev_row_decode(M.row[r], &f);
			if (f.f_o_prio != 15 || f.f_i_prio == 14 || (f.f_i_prio != 15 && f.f_i_vid >= 4096))
				continue;   /* (rows on one tag or none, a VID named) */
			v = f.f_i_prio == 15 ? OMCID_PL_VID_UNTAGGED : (s32)f.f_i_vid;
			if ((o = row_out((int)r, v)) >= 0)
				svc_vid(s->ds, &s->nds, OMCID_PL_VID_NULL, o, -1);
		}
	for (u8 i = 0; i < s->nds; i++) {
		s32 v = s->ds[i].olt_vid, o = v == OMCID_PL_VID_ANY ? PL_OUT_UNKNOWN : p_walk1(1, v, 0, 1);
		s->ds[i].router_vid = o == PL_OUT_UNKNOWN ? v : tv_form(o);
	}
}

/* a multicast service. The subscriber is the ME 310 of the router's bridge port (G.988 9.3.28: its instance is the
 * bridge port's); its profile, the first package row's profile pointer, else attr 2 — msc_update's choice. Downstream: the ANI
 * VIDs of the dynamic access control list (0 = an untagged flow) and of the multicast port's ME 84 (none = every VID), each
 * with the router-side VID the profile's downstream control gives. Upstream: one entry, the IGMP joins as the router sent them
 * and as the profile's upstream control tags them (they ride the unicast path). delivered: STRUCTURAL — the port in P's
 * bridge, a subscriber with a profile, bound by its handler to a LAN port */
static void mc_describe(struct omcid_pl_svc *s, const struct pl_port *p)
{
	struct omcid_pl_igmp *g = &s->igmp;
	struct me *sub = NULL, *prof = mc_sub_prof(&sub);
	const struct omci_msc_inst *mi = sub ? omci_mcast_msc(sub->instance) : NULL;
	char pr[8];
	if (sub) {
		g->has_sub = true;
		g->sub = sub->instance;
	}
	if (prof) {
		g->has_prof = true;
		g->prof_cls = prof->class_id;
		g->prof_inst = prof->instance;
		mc_prof_read(prof, sub->instance, g);
	}
	{
		s32 v[OMCID_PL_VIDS];
		u8 n = mc_ani_vids(prof, p, v, OMCID_PL_VIDS);
		for (u8 i = 0; i < n; i++)
			svc_vid(s->ds, &s->nds, OMCID_PL_VID_NULL, v[i], -1);
	}
	if (!sub && p && M.has_lan && p->bridge == M.lan_bridge)
		tv_lane_plain(s);
	else
		for (u8 i = 0; i < s->nds; i++)
			s->ds[i].router_vid = !prof || g->zte ? OMCID_PL_VID_NULL :
					      g->ds_ctrl == 0 ? s->ds[i].olt_vid : mc_ds_router(g->ds_ctrl, g->ds_tci, s->ds[i].olt_vid);
	if (prof)
		svc_vid(s->us, &s->nus, OMCID_PL_VID_ANY,
			g->us_ctrl == 0 ? OMCID_PL_VID_ANY : g->us_ctrl <= 3 ? (s32)(g->us_tci & 0x0fffu) : OMCID_PL_VID_NULL,
			(g->us_ctrl == 1 || g->us_ctrl == 2) ? (s8)(g->us_tci >> 13) : -1);
	/* the owner's TV delivery in force on this subscriber — the pairs are what the module realises (R7) */
	if (g_map.tv_placed && (sub ? sub->instance == g_map.tv_sub && !g_map.tv_nosub : g_map.tv_nosub) && p && M.has_lan &&
	    p->bridge == M.lan_bridge) {
		s32 rv = g_map.intent.mc_untag ? OMCID_PL_VID_UNTAGGED : (s32)g_map.intent.mc_vid;
		for (u8 i = 0; i < s->nds; i++)
			s->ds[i].router_vid = mc_ds_router(g_map.tv_ds_ctrl, g_map.tv_ds_tci, s->ds[i].olt_vid);
		s->nus = 0;
		svc_vid(s->us, &s->nus, rv, g_map.tv_join,
			(g_map.tv_us_ctrl == 1 || g_map.tv_us_ctrl == 2) ? (s8)(g_map.tv_us_tci >> 13) : -1);
		s->rules |= 1u << 6;
	}
	/* delivered */
	if (!p) {
		s->delivered = "unknown";
		snprintf(s->why, sizeof s->why, "the multicast GEM port is on no bridge (no bridge port of TP type 6)");
	} else if (p->bridge != M.lan_bridge || !M.has_lan) {
		s->delivered = "no";
		snprintf(s->why, sizeof s->why, "its bridge 0x%04x holds no port at the router point", (unsigned)p->bridge);
	} else if (!s->ngem) {
		s->delivered = "no";
		snprintf(s->why, sizeof s->why, "no GEM port behind its TP");
	} else if (!sub) {
		s->delivered = "yes";
		if (p->own)   /* TV281: how the TV is attached, where the OLT made no TP-6 port (the overlay entry's note says the same) */
			snprintf(s->why, sizeof s->why, "attached to bridge 0x%04x by its service profile pointer; no multicast subscriber "
				 "(ME 310): the router's joins are not restricted", (unsigned)p->bridge);
		else
			snprintf(s->why, sizeof s->why, "the OLT set up no multicast subscriber (ME 310) for the router's bridge port 0x%04x: "
				 "the module does not restrict the router's joins", (unsigned)M.lan_me);
	} else if (!prof) {
		s->delivered = "no";
		snprintf(s->why, sizeof s->why, "its multicast subscriber (ME 310 0x%04x) names no multicast operations profile",
			 (unsigned)sub->instance);
	} else if (!mi || mi->lan < 0) {
		s->delivered = "no";
		snprintf(s->why, sizeof s->why, "its multicast subscriber (ME 310 0x%04x) is bound to no LAN port",
			 (unsigned)sub->instance);
	} else if (g->zte) {
		s->delivered = "yes";
		snprintf(s->why, sizeof s->why, "%s (ME %u 0x%04x); downstream tags as the OLT's ME 65282 0x%04x sets them",
			 mc_proto(g->version, pr, sizeof pr), (unsigned)g->prof_cls, (unsigned)g->prof_inst, (unsigned)g->prof_inst);
	} else {
		static const char *const dsw[] = { "tags as sent", "outer tag stripped", "a tag added", "the tag replaced",
						   "the VID replaced" };
		u8 c = g->ds_ctrl;
		s->delivered = "yes";
		if (c >= 5 && c <= 7)   /* what omcid does (the package row's VID (UNI) is not used) */
			snprintf(s->why, sizeof s->why, "%s (ME %u 0x%04x); downstream: %s (control %u, realised as control %u)",
				 mc_proto(g->version, pr, sizeof pr), (unsigned)g->prof_cls, (unsigned)g->prof_inst, dsw[c - 3u],
				 (unsigned)c, (unsigned)(c - 3u));
		else
			snprintf(s->why, sizeof s->why, "%s (ME %u 0x%04x); downstream: %s", mc_proto(g->version, pr, sizeof pr),
				 (unsigned)g->prof_cls, (unsigned)g->prof_inst, c <= 4 ? dsw[c] : "a control omcid does not realise");
	}
	/* the owner turned the TV off, in force — set up by the OLT as above, not delivered by the owner's choice */
	if (g_map.tv_off && p && M.has_lan && p->bridge == M.lan_bridge && !strcmp(s->delivered, "yes")) {
		s->nus = s->nds = 0;
		s->delivered = "no";
		s->reason = "owner_off";
		s->rules |= 1u << 6;
		snprintf(s->why, sizeof s->why, "turned off in the module's settings (mc_vlan x): the router's channel requests are not "
			 "passed on, so no channel reaches the router");
	}
}

/* the duplicate-upstream test of a unicast service judged yes: an upstream VID of it that another unicast port of the same
 * bridge also passes -> no + why. An untagged / "any" side is judged only where the pairs are the whole service (`whole`:
 * a transparent router point or a ME 78 one) */
static void dup_check(struct omcid_pl_svc *s, const struct pl_port *p, bool whole)
{
	for (u8 k = 0; k < s->nus; k++) {
		s32 t = s->us[k].olt_vid;
		bool judge;
		if (s->rules & (1u << 5))
			t = s->us[k].router_vid;   /* kept at P: the bridge sees the router's VID */
		judge = t >= 0 || (whole && (t == OMCID_PL_VID_UNTAGGED || t == OMCID_PL_VID_ANY));
		for (u32 j = 0; j < M.nport && judge; j++) {
			const struct pl_port *q = &M.port[j];
			if (q->me == p->me || q->bridge != p->bridge || (q->tp != 3 && q->tp != 5) || omcid_overlay_is_local(47, q->me))
				continue;
			if (q->tp == 5) {
				struct me *gi = olt_find(M.mib, 266, q->ptr);
				if (gi && olt_num(gi, 2) == 6)
					continue;   /* a downstream broadcast GEM: never upstream */
			}
			if (port_takes_v(q->me, t)) {
				s->delivered = "no";
				s->reason = "duplicate_upstream";
				if (t >= 0)
					snprintf(s->why, sizeof s->why, "VID %d also reaches bridge port 0x%04x (a duplicate upstream)",
						 (int)t, (unsigned)q->me);
				else
					snprintf(s->why, sizeof s->why, "%s also reach bridge port 0x%04x (a duplicate upstream)",
						 t == OMCID_PL_VID_ANY ? "frames of every VLAN" : "untagged frames", (unsigned)q->me);
				break;
			}
		}
	}
}

/* a port whose filter lists VIDs (positive) none of which the router point's own bridge port admits (the treated frame
 * meets that filter: whatever P's rows do, a frame of the service's VLANs never leaves the router's port) */
static bool p_admits_none(const struct pl_port *p)
{
	u16 v[12], mask;
	u8 n, fl;
	if (!M.has_lan || !port_filter(p->me, v, &n, &mask, &fl) || !n || (fl & 0x80u) || !(mask & 0x0fffu) || !(fl & 0x20u))
		return false;
	for (u8 k = 0; k < n; k++)
		if (port_takes(p->me, v[k]) && port_takes(M.lan_me, v[k]))
			return false;
	return true;
}

/* is GEM IW TP inst on the map already — named by a bridge port of the MIB (TP type 5), by an 802.1p
 * mapper's p-bit pointer, or by a bridge port the default policy stored (svc_stored lists that one) */
static bool iwtp_named(u16 inst)
{
	for (u32 i = 0; i < M.nport; i++)
		if (M.port[i].tp == 5 && M.port[i].ptr == inst)
			return true;
	for (struct me *pm = olt_next(M.mib, 130, NULL); pm; pm = olt_next(M.mib, 130, pm))
		for (u8 a = 2; a <= 9; a++)
			if ((u16)olt_num(pm, a) == inst)
				return true;
	for (const struct me *e = omcid_accept_created_next(47, NULL); e; e = omcid_accept_created_next(47, e))
		if ((u8)olt_num(e, 3) == 5 && (u16)olt_num(e, 4) == inst)
			return true;
	return false;
}

/* ... and GEM port network CTP inst: named by a GEM IW TP or multicast GEM IW TP of the MIB, or by a GEM IW TP the default policy
 * stored (svc_stored lists that one with its GEM port) */
static bool ctp_named(u16 inst)
{
	for (struct me *t = olt_next(M.mib, 266, NULL); t; t = olt_next(M.mib, 266, t))
		if ((u16)olt_num(t, 1) == inst)
			return true;
	for (struct me *t = olt_next(M.mib, 281, NULL); t; t = olt_next(M.mib, 281, t))
		if ((u16)olt_num(t, 1) == inst)
			return true;
	for (const struct me *e = omcid_accept_created_next(266, NULL); e; e = omcid_accept_created_next(266, e))
		if ((u16)olt_num(e, 1) == inst)
			return true;
	return false;
}

static void services(void)
{
	struct me *t78 = NULL;
	u32 held = 0;
	u8 pv = M.has_lan ? p_vlan_op(&t78, &held) : PV_OTHER;
	bool open = pv == PV_NONE || pv == PV_78;   /* the pairs below are the whole service (no rows of P to add to) */
	g_map.nsvc = 0;
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *p = &M.port[i];
		struct omcid_pl_svc *s;
		struct me *tp;
		const struct pl_port *u;
		u32 bcand = 0;
		u8 rows_n = 0;
		bool dflt = false;            /* P's default rule passes tagged frames to it */
		if (!ani_side(p->tp) || (omcid_overlay_is_local(47, p->me) && !p->own))
			continue;
		if (g_map.nsvc >= OMCID_PL_SVC_MAX)
			break;
		s = &g_map.svc[g_map.nsvc++];
		memset(s, 0, sizeof *s);
		s->me47 = p->me;
		s->bridge = p->bridge;
		s->port_num = p->pn;
		s->tp_cls = p->tp == 3 ? 130 : p->tp == 5 ? 266 : 281;
		s->tp_inst = p->ptr;
		s->mc = p->tp == 6;
		s->ngem = gems_of(p, s->gem, OMCID_PL_GEMS);
		tp = p->tp == 5 ? olt_find(M.mib, 266, p->ptr) : NULL;
		s->role = s->mc ? "multicast" : tp && olt_num(tp, 2) == 6 ? "broadcast" : "unicast";
		if (p->bridge != M.lan_bridge && bridge_absent_uni(p->bridge, &u)) {
			/* a service of a UNI the module lacks (an ALCL OLT's UNI-1 bridge on a VEIP layout): not
			 * delivered, and not a fault of this line — the page and the assistant set it apart */
			if (s->mc)
				mc_describe(s, p);   /* its subscriber and profile as for any multicast port; the verdict is this */
			s->absent_uni = true;
			s->delivered = "no";
			snprintf(s->why, sizeof s->why, "it serves %s 0x%04x, which this module does not have",
				 u->tp == 11 ? "VEIP" : "UNI", (unsigned)u->ptr);
			continue;
		}
		if (s->mc) {
			mc_describe(s, p);
			continue;
		}
		if (p->bridge == M.lan_bridge && M.has_lan) {
			if (pv == PV_78) {
				bcand = svc_vids_78(s, p, t78, strcmp(s->role, "broadcast") != 0);
			} else if (open) {
				bcand = svc_vids_open(s, p, strcmp(s->role, "broadcast") != 0);
			} else if (!strcmp(s->role, "broadcast")) {
				bcand = svc_vids_broadcast(s, p);
				bcand += svc_vids_default(s, p, false);
			} else {
				svc_vids_unicast(s, p);
				rows_n = s->nus;
				dflt = svc_vids_default(s, p, true) > 0;
			}
		}
		/* delivered: structural */
		if (p->bridge != M.lan_bridge || !M.has_lan) {
			s->delivered = "no";
			snprintf(s->why, sizeof s->why, "its bridge 0x%04x holds no port at the router point", (unsigned)p->bridge);
		} else if (!s->ngem) {
			s->delivered = "no";
			snprintf(s->why, sizeof s->why, "no GEM port behind its TP");
		} else if (pv == PV_78) {
			bool bc = !strcmp(s->role, "broadcast");
			s->delivered = bcand ? "yes" : "no";
			why_78(s->why, sizeof s->why, t78, bc, !bcand);
			if (bcand && !bc)
				dup_check(s, p, true);
		} else if (open && !bcand) {
			s->delivered = "no";
			snprintf(s->why, sizeof s->why, "%sno VLAN operation at the router point, and no VLAN passes both its filter "
				 "and the router's bridge port's", strcmp(s->role, "broadcast") ? "" : "downstream only (a broadcast GEM "
				 "port); ");
		} else if (open && !strcmp(s->role, "broadcast")) {
			s->delivered = "yes";
			snprintf(s->why, sizeof s->why, "downstream only (a broadcast GEM port); no VLAN operation at the router "
				 "point: frames pass unchanged");
		} else if (!strcmp(s->role, "broadcast")) {
			if (!bcand) {
				s->delivered = "unknown";
				snprintf(s->why, sizeof s->why, "downstream only (a broadcast GEM port); no VLAN row of the router "
					 "point's ext-VLAN to judge it by");
			} else if (s->nds) {
				s->delivered = "yes";
				snprintf(s->why, sizeof s->why, "downstream only (a broadcast GEM port): its filter admits the router "
					 "point's VLANs listed");
			} else {
				s->delivered = "no";
				snprintf(s->why, sizeof s->why, "downstream only (a broadcast GEM port): its filter admits none of the "
					 "router point's VLANs");
			}
		} else if (!s->nus && pv == PV_OTHER && held) {
			s->delivered = "unknown";
			snprintf(s->why, sizeof s->why, "the router point's VLAN operation slot is held by ME %u 0x%04x, which the map "
				 "cannot read", (unsigned)(held >> 16), (unsigned)(held & 0xffffu));
		} else if (!s->nus && p_admits_none(p)) {
			s->delivered = "no";
			snprintf(s->why, sizeof s->why, "the router's bridge port 0x%04x admits none of its VLANs", (unsigned)M.lan_me);
		} else if (!s->nus) {
			s->delivered = "unknown";
			snprintf(s->why, sizeof s->why, "no row of the router point's ext-VLAN reaches it");
		} else {
			s->delivered = "yes";
			snprintf(s->why, sizeof s->why, "%s", s->rules & (1u << 5) ? "R6: the router point's row names this port" :
				 open ? "no VLAN operation at the router point: frames pass unchanged both ways" :
				 dflt && !rows_n ? "the router point's default rule passes tagged frames unchanged" :
				 "reachable from the router point both ways");
			dup_check(s, p, open);
		}
	}
	/* a multicast GEM IW TP (ME 281) that no bridge port names — its own service, mc:0x<281 inst> */
	for (struct me *mg = olt_next(M.mib, 281, NULL); mg; mg = olt_next(M.mib, 281, mg)) {
		struct omcid_pl_svc *s;
		struct me *ctp;
		bool named = false;
		for (u32 i = 0; i < M.nport && !named; i++)
			named = M.port[i].tp == 6 && M.port[i].ptr == mg->instance;
		if (named)
			continue;
		if (g_map.nsvc >= OMCID_PL_SVC_MAX)
			break;
		s = &g_map.svc[g_map.nsvc++];
		memset(s, 0, sizeof *s);
		s->unbridged = true;
		s->tp_cls = 281;
		s->tp_inst = mg->instance;
		s->mc = true;
		s->role = "multicast";
		if ((ctp = olt_find(M.mib, 268, (u16)olt_num(mg, 1))) != NULL)
			gem_add(ctp, -1, false, s->gem, &s->ngem, OMCID_PL_GEMS);
		mc_describe(s, NULL);
	}
	/* a unicast GEM IW TP (ME 266, any option but 6) that no bridge port and no 802.1p mapper names — a
	 * service the OLT set up that reaches no bridge: its own service tp:0x<266 inst>, not delivered (reason no_bridge) */
	for (struct me *gi = olt_next(M.mib, 266, NULL); gi; gi = olt_next(M.mib, 266, gi)) {
		struct omcid_pl_svc *s;
		struct me *ctp;
		if (olt_num(gi, 2) == 6 || iwtp_named(gi->instance))
			continue;
		if (g_map.nsvc >= OMCID_PL_SVC_MAX)
			break;
		s = &g_map.svc[g_map.nsvc++];
		memset(s, 0, sizeof *s);
		s->unbridged = true;
		s->tp_cls = 266;
		s->tp_inst = gi->instance;
		s->role = "unicast";
		if ((ctp = olt_find(M.mib, 268, (u16)olt_num(gi, 1))) != NULL)
			gem_add(ctp, -1, false, s->gem, &s->ngem, OMCID_PL_GEMS);
		s->delivered = "no";
		snprintf(s->why, sizeof s->why, "the OLT gave this GEM port no bridge port, so nothing carries it to the router");
	}
}

/* the OLT's own UNI-side port in a bridge (the plan's pick first): its point */
static void svc_point(struct omcid_pl_svc *s)
{
	const struct pl_port *u = NULL;
	if (M.pick && M.pick->bridge == s->bridge)
		u = port_of(M.pick->me);
	for (u32 i = 0; i < M.nport && !u; i++)
		if (M.port[i].bridge == s->bridge && uni_side(M.port[i].tp) && !omcid_overlay_is_local(47, M.port[i].me))
			u = &M.port[i];
	if (!u)
		return;
	s->plan.has_point = true;
	s->plan.point_cls = u->tp == 1 ? 11 : 329;
	s->plan.point_inst = u->ptr;
	s->plan.point_present = r2_candidate(u);
}

/* the pairs the OLT's own rows at P (M.row0: before the overlay's) give one port */
static void svc_olt_pairs(struct omcid_pl_svc *s, const struct pl_port *p)
{
	for (u32 r = 0; r < M.nrow0 && s->plan.nolt < OMCID_PL_VIDS; r++) {
		struct omcid_ev_fields f;
		s32 rv, ov;
		bool dup = false;
		omcid_ev_row_decode(M.row0[r], &f);
		if (f.t_remove == 3 || f.f_o_prio != 15 || f.f_i_prio == 14)
			continue;
		rv = f.f_i_prio == 15 ? OMCID_PL_VID_UNTAGGED : f.f_i_vid < 4096 ? (s32)f.f_i_vid : OMCID_PL_VID_NULL;
		if (rv == OMCID_PL_VID_NULL)
			continue;
		if (f.t_o_prio != 15)
			continue;
		ov = f.t_i_prio == 15 ? (f.t_remove ? OMCID_PL_VID_UNTAGGED : rv) :
		     f.t_i_vid < 4096 ? (s32)f.t_i_vid : f.t_i_vid == 4096 ? rv : OMCID_PL_VID_NULL;
		if (ov == OMCID_PL_VID_NULL || !port_takes_v(p->me, ov))
			continue;
		for (u8 k = 0; k < s->plan.nolt && !dup; k++)
			dup = s->plan.olt[k].router_vid == rv && s->plan.olt[k].olt_vid == ov;
		if (!dup) {
			s->plan.olt[s->plan.nolt].router_vid = rv;
			s->plan.olt[s->plan.nolt].olt_vid = ov;
			s->plan.nolt++;
		}
	}
}

static void svc_host(struct omcid_pl_svc *s, const struct pl_port *p)
{
	const struct pl_port *h = NULL;
	struct me *hm;
	u16 hv = 0;
	u8 kept = HK_BRIDGE;
	memset(&s->host, 0, sizeof s->host);
	if (!p)
		return;
	if (M.has_lan && p->bridge == M.lan_bridge) {
		for (u32 i = 0; i < M.nadm && !h; i++)
			if (M.adm[i].port && (M.adm[i].ani == p->me || port_takes(p->me, M.adm[i].vid))) {   /* (two takers: each one's) */
				h = port_of(M.adm[i].port);
				hv = M.adm[i].vid;
				kept = M.adm[i].kept;
			}
	} else {
		u16 v[12];
		bool has;
		u8 k = filter_of(p->me, v, 12, &has);
		for (u32 i = 0; i < M.nport; i++) {
			const struct pl_port *q = &M.port[i];
			if (q->bridge != p->bridge || omcid_overlay_is_local(47, q->me))
				continue;
			if (uni_side(q->tp))
				return;
			if (q->tp == 4 && !h)
				h = q;
		}
		for (u8 j = 0; h && j < k && !hv; j++)
			if (port_takes(p->me, v[j]) && port_takes(h->me, v[j]))
				hv = v[j];
	}
	if (!h)
		return;
	s->host.has = true;
	s->host.port = h->me;
	s->host.inst = h->ptr;
	s->host.vid = hv;
	s->host.passed = kept == HK_PASS;
	s->host.kept = host_kept[kept];
	/* a SIP agent / SIP user of the OLT's: in the MIB (a template that models them) or, omcid modelling neither class, the
	 * OLT's Create the default policy stored — the MIB alone never saw one */
	s->host.sip = olt_next(M.mib, 150, NULL) || olt_next(M.mib, 153, NULL) || omcid_accept_class_held(150) ||
		      omcid_accept_class_held(153);
	hm = host_me(h->ptr, &s->host.cls);
	if (hm && (hm->flags & OMCI_ME_F_OLT_ADDR)) {
		u8 b[1];
		/* IP options: ME 134 bit 0 DHCP; ME 347 bits 1-2 DHCPv6 (omcid_net_cfg.c: the builders' own reading) */
		olt_bytes(hm, 1, b, 1);
		s->host.address = (b[0] & (s->host.cls == 134 ? 1u : 6u)) ? "dhcp" : "static";
	}
	if (hm && s->host.cls == 134) {
		u8 b[6];
		olt_bytes(hm, 2, b, 6);
		s->host.has_mac = !!(b[0] | b[1] | b[2] | b[3] | b[4] | b[5]);
		if (s->host.has_mac)
			memcpy(s->host.mac, b, 6);
	}
}

static int p_walk_frame(u8 ds, const struct omcid_ev_frame *f, struct omcid_ev_frame *o)
{
	struct me *t78;
	u32 held;
	int r;
	if (M.has_m78) {
		/* the VLANs turned off head the ME 78's sets (omcid_me_vlan.c m78_merge): one tag V both ways (a frame's outer
		 * tag); upstream every frame where the ME 78 tags them all with a VLAN turned off (attribute 1 = 1 / 2) */
		for (u32 d = 0; d < M.nm78_drop; d++)
			if ((f->ntags && f->vid[0] == M.m78_drop[d]) ||
			    (!ds && (t78 = olt_find(M.mib, 78, M.m78)) != NULL && (olt_num(t78, 1) == 1 || olt_num(t78, 1) == 2) &&
			     (olt_num(t78, 2) & 0x0fffu) == M.m78_drop[d]))
				return -1;
		r = omcid_ev_walk_rows(M.ctx, (const u8 (*)[16])M.m78_rows, M.nm78, ds, f, o);
		return r == 0 ? -3 : r;      /* (0: the ME 78's own operation — its builder's sets are not walked) */
	}
	if (M.has_p171)
		return omcid_ev_walk(M.ctx, M.p171, ds, f, o);
	if (p_vlan_op(&t78, &held) != PV_NONE)
		return -3;
	*o = *f;
	return 2;                            /* no VLAN operation at P: frames cross it unchanged */
}

static s32 p_walk1(u8 ds, s32 v, u8 pcp, u8 ety)
{
	struct omcid_ev_frame f, o;
	int r;
	memset(&f, 0, sizeof f);
	f.ety = ety;
	if (v >= 0) {
		f.ntags = 1;
		f.vid[0] = (u16)v;
		f.pcp[0] = pcp;
	}
	r = p_walk_frame(ds, &f, &o);
	if (r == 2)
		return v;
	if (r == -1)
		return PL_OUT_DISCARD;
	if (r < 0)
		return r == -3 ? PL_OUT_UNKNOWN : PL_OUT_OTHER;
	if (o.ntags == 0)
		return PL_OUT_UNTAGGED;
	if (o.ntags == 1)
		return ds && o.vid[0] == 0 ? PL_OUT_UNTAGGED : (s32)o.vid[0];   /* (downstream VID 0: priority-tagged = untagged) */
	return PL_OUT_OTHER;
}

/* what P does to frame form v (a VID with priority pcp, or PL_OUT_UNTAGGED): ds 1 an OLT frame towards the router (what the
 * router RECEIVES), 0 the router's frame towards the OLT -> a VID, PL_OUT_UNTAGGED, PL_OUT_DISCARD, PL_OUT_OTHER (two tags out,
 * a treatment the walk cannot follow, IPoE and PPPoE treated apart), PL_OUT_UNKNOWN */
static s32 p_walk(u8 ds, s32 v, s8 pcp)
{
	u8 p = pcp >= 0 && pcp < 8 ? (u8)pcp : 0;
	s32 a = p_walk1(ds, v, p, 1), b = p_walk1(ds, v, p, 2);
	return a == b ? a : PL_OUT_OTHER;
}

/* the router side `r` of a setting is what the walk gives (downstream a priority tag is the router's untagged) */
static bool form_is(s32 got, s32 r, u8 ds)
{
	return got == r || (ds && got == PL_OUT_UNTAGGED && r == 0);
}

/* an owner's setting for operator VLAN `olt` (a VID, or PL_OUT_UNTAGGED) giving the router form `r` with priorities rp / op:
 * 1 the router receives `olt` as `r` and its `r` frames reach `olt` · 0 not (*rx / *tx what the walk gives) · -1 unknown */
static int owner_delivers(s32 r, s8 rp, s32 olt, s8 op, s32 *rx, s32 *tx)
{
	*rx = p_walk(1, olt, op);
	*tx = p_walk(0, r, rp);
	if (*rx == PL_OUT_UNKNOWN || *tx == PL_OUT_UNKNOWN)
		return -1;
	return form_is(*rx, r, 1) && *tx == olt;
}

/* the owner's setting IN FORCE (local_judge's verdict) for operator VID v: true + *r the router form it gives, *rp / *op the
 * router-side and OLT-side priorities local_judge walked it with (received()) */
static bool owner_for(const struct omcid_intent *in, s32 v, s32 *r, s8 *rp, s8 *op)
{
	if (in->has_untag && g_map.untag_placed && in->untag.to_pcp != 15 && (s32)in->untag.to_vid == v) {
		*r = OMCID_PL_VID_UNTAGGED;
		*rp = -1;
		*op = in->untag.to_pcp;
		return true;
	}
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if ((g_map.tr_placed & (1u << i)) && !omcid_vid_map_off(&in->tr[i]) && in->tr[i].to_pcp != 15 &&
		    (s32)in->tr[i].to_vid == v) {
			*r = omcid_vid_map_wrapped(&in->tr[i]) ? OMCID_PL_VID_UNTAGGED : (s32)in->tr[i].from_vid;
			*rp = in->tr[i].from_pcp;
			*op = in->tr[i].to_pcp;
			return true;
		}
	return false;
}

/* the owner turned operator VID v off and the cut is in force (local_judge) */
static bool owner_off_placed(const struct omcid_intent *in, s32 v)
{
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++)
		if ((g_map.tr_placed & (1u << i)) && omcid_vid_map_off(&in->tr[i]) && (s32)in->tr[i].to_vid == v)
			return true;
	return false;
}

/* the operator VID an owner's choice keys on (P's bridge only: the owner's uvlan / tvlan act at P; the
 * service's one VID, which no other unicast service of the bridge takes) */
static void svc_olt_vid(struct omcid_pl_svc *s, const struct pl_port *p)
{
	s->d_olt_vid = OMCID_PL_VID_NULL;
	if (p && M.has_lan && p->bridge == M.lan_bridge && !s->mc && !strcmp(s->role, "unicast") && !s->plan.any &&
	    s->plan.nvids == 1 && !other_takes(p, s->plan.vids[0]))
		s->d_olt_vid = s->plan.vids[0];
}

static s32 svc_walk(const struct omcid_pl_svc *s)
{
	s32 v = s->d_olt_vid, rx = PL_OUT_UNKNOWN;
	bool down = false, up = false;
	for (u8 k = 0; k < s->nus; k++) {
		s32 one;
		if (s->us[k].olt_vid != v || s->us[k].pcp < 0 || s->us[k].pcp > 7)
			continue;
		one = p_walk(1, v, s->us[k].pcp);   /* the OLT's frame of V with the priority this pair sends it */
		if (down && one != rx)
			return PL_OUT_UNKNOWN;
		rx = one;
		down = true;
	}
	if (!down)
		rx = p_walk(1, v, -1);
	if (rx < 0 && rx != PL_OUT_UNTAGGED)
		return PL_OUT_UNKNOWN;
	for (u8 k = 0; k < s->nus; k++) {
		if (s->us[k].olt_vid != v || s->us[k].router_vid != rx)
			continue;
		if (p_walk(0, rx, s->us[k].rpcp) != v)   /* the router's frame with the priority this pair takes */
			return PL_OUT_UNKNOWN;
		up = true;
	}
	return up || p_walk(0, rx, -1) == v ? rx : PL_OUT_UNKNOWN;
}

/* a downstream-only service (a broadcast GEM port: no upstream pair): the form the router RECEIVES each operator VLAN of its
 * pairs in, walked downstream as for a service of one VID (p_walk: first match, priority 0); a VLAN the walk cannot follow, or
 * every VID, keeps the router side of its first pair. The operator's untagged frames reaching the router untagged change no
 * VLAN's form and take no part in it (a transparent point's {any, untagged} reads any); they are its form only when nothing
 * else is carried. -> *form the router's one form when every VLAN reaches it in the same one (a VID, untagged, any),
 * OMCID_PL_VID_SEVERAL when they reach it in several, NULL when none was read; *word: tagged (every VLAN as itself) ·
 * untagged · vlan (as another VID) · any · mixed (VLANs in different ones of those), NULL when none was read; *changed: a
 * VLAN reaches the router changed (untagged, another VID) */
static void bcast_walk(const struct omcid_pl_svc *s, s32 *form, const char **word, bool *changed)
{
	bool plain = false;   /* untagged -> untagged seen */
	*form = OMCID_PL_VID_NULL;
	*word = NULL;
	*changed = false;
	for (u8 k = 0; k < s->nds; k++) {
		s32 v = s->ds[k].olt_vid, rx = PL_OUT_UNKNOWN;
		const char *w;
		bool seen = false;
		for (u8 j = 0; j < k && !seen; j++)
			seen = s->ds[j].olt_vid == v;
		if (seen)
			continue;
		if (v >= 0 || v == OMCID_PL_VID_UNTAGGED)
			rx = p_walk(1, v, -1);
		if (rx < 0 && rx != PL_OUT_UNTAGGED)
			rx = s->ds[k].router_vid;   /* the walk cannot follow it: its pair's router side */
		if (v == OMCID_PL_VID_UNTAGGED && rx == OMCID_PL_VID_UNTAGGED) {
			plain = true;            /* untagged frames as they are: no VLAN's form */
			continue;
		}
		if (rx == OMCID_PL_VID_UNTAGGED)
			w = "untagged";
		else if (rx == OMCID_PL_VID_ANY)
			w = "any";
		else if (rx >= 0)
			w = rx == v ? "tagged" : "vlan";
		else
			continue;
		*changed = *changed || rx != v;
		*form = *form == OMCID_PL_VID_NULL || *form == rx ? rx : OMCID_PL_VID_SEVERAL;
		*word = !*word || !strcmp(*word, w) ? w : "mixed";
	}
	if (!*word && plain) {
		*form = OMCID_PL_VID_UNTAGGED;
		*word = "untagged";
	}
}

static void svc_delivery(struct omcid_pl_svc *s, bool yes, const struct omcid_intent *in)
{
	s32 own = OMCID_PL_VID_NULL;
	s8 orp = -1, oop = -1;
	bool mine = s->d_olt_vid >= 0 && owner_for(in, s->d_olt_vid, &own, &orp, &oop);
	if (s->reason && !strcmp(s->reason, "owner_off")) {   /* the owner turned it off, in force (svc_columns) */
		s->d_by = "owner";
		s->d_choice = "none";
		return;
	}
	s->d_by = (s->d_olt_vid >= 0 ? mine : (s->rules & (1u << 6)) != 0) ? "owner" : "engine";
	if (yes && s->d_olt_vid >= 0 && strcmp(s->delivered, "unknown")) {
		s32 rx = PL_OUT_UNKNOWN, orx, otx;
		u16 so = mine ? owner_outer(in, s->d_olt_vid, true) : 0;
		int ni, wi;
		if (so) {
			u8 k = 0;
			s->r_vid = s->d_olt_vid;
			s->r_pcp = -1;
			s->d_choice = "stacked";
			s->d_by = "owner";
			s->d_outer = so;
			s->rules |= 1u << 6;   /* R7: the owner's setting shapes it (its two-tag row gives no single-tag pair) */
			for (u8 j = 0; j < s->nds; j++)
				if (s->ds[j].olt_vid != s->d_olt_vid || s->ds[j].router_vid == s->d_olt_vid)
					s->ds[k++] = s->ds[j];
			s->nds = k;
			if (s->nstk >= OMCID_PL_STK_MAX)
				s->nstk = OMCID_PL_STK_MAX - 1u;
			memmove(&s->stk[1], &s->stk[0], s->nstk * sizeof s->stk[0]);
			s->stk[0].router_outer = so;
			s->stk[0].olt_outer = OMCID_PL_VID_NULL;
			s->stk[0].inner = s->d_olt_vid;
			s->stk[0].tpid = 0x8100;
			s->nstk++;
			return;
		}
		if (mine && (ni = owner_nested(in, s->d_olt_vid, true)) >= 0) {
			struct omcid_pl_stk e = { OMCID_PL_VID_NULL, s->d_olt_vid, (s32)in->tr[ni].from_vid, 0x8100 };
			u8 k = 0, at = s->nstk;
			s->r_vid = (s32)in->tr[ni].from_vid;
			s->r_pcp = -1;
			s->d_choice = "nested";
			s->d_by = "owner";
			s->d_outer = 0;
			s->rules |= 1u << 6;
			for (u8 j = 0; j < s->nds; j++)
				if (s->ds[j].olt_vid != s->d_olt_vid || s->ds[j].router_vid == s->r_vid)
					s->ds[k++] = s->ds[j];
			s->nds = k;
			for (u8 j = 0; j < s->nstk && at == s->nstk; j++)
				if (s->stk[j].router_outer == e.router_outer && s->stk[j].olt_outer == e.olt_outer && s->stk[j].inner == e.inner)
					at = j;
			if (at < s->nstk) {
				e = s->stk[at];
				memmove(&s->stk[1], &s->stk[0], at * sizeof s->stk[0]);
			} else {
				if (s->nstk >= OMCID_PL_STK_MAX)
					s->nstk = OMCID_PL_STK_MAX - 1u;
				memmove(&s->stk[1], &s->stk[0], s->nstk * sizeof s->stk[0]);
				s->nstk++;
			}
			s->stk[0] = e;
			return;
		}
		if (mine && (wi = owner_wrapped(in, s->d_olt_vid, true)) >= 0) {
			/* the owner's u:V.R pair in force (local_judge walked it both ways: wrapped_delivers): the router sends and receives
			 * untagged frames, the operator [V, R] — the downstream pairs of V: the owner's form alone (the program dropped the
			 * others); its two-tag form leads stacked[], the inner R being the tag the module adds */
			struct omcid_pl_stk e = { OMCID_PL_VID_NULL, s->d_olt_vid, (s32)in->tr[wi].inner, 0x8100 };
			u8 k = 0;
			s->r_vid = OMCID_PL_VID_UNTAGGED;
			s->r_pcp = -1;
			s->d_choice = "wrapped";
			s->d_by = "owner";
			s->d_outer = 0;
			s->rules |= 1u << 6;
			for (u8 j = 0; j < s->nds; j++)
				if (s->ds[j].olt_vid != s->d_olt_vid || s->ds[j].router_vid == OMCID_PL_VID_UNTAGGED)
					s->ds[k++] = s->ds[j];
			s->nds = k;
			k = 0;
			for (u8 j = 0; j < s->nstk; j++)
				if (memcmp(&s->stk[j], &e, sizeof e))
					s->stk[k++] = s->stk[j];
			s->nstk = k < OMCID_PL_STK_MAX ? k : OMCID_PL_STK_MAX - 1u;
			memmove(&s->stk[1], &s->stk[0], s->nstk * sizeof s->stk[0]);
			s->stk[0] = e;
			s->nstk++;
			return;
		}
		if (!mine)
			rx = svc_walk(s);
		else if (owner_delivers(own, orp, s->d_olt_vid, oop, &orx, &otx) == 1)
			rx = orx;
		if (rx >= 0 || rx == PL_OUT_UNTAGGED) {
			if (s->r_vid != rx)
				s->r_pcp = -1;
			s->r_vid = rx;
			s->d_choice = rx == PL_OUT_UNTAGGED ? "untagged" : rx == s->d_olt_vid ? "tagged" : "vlan";
			s->d_by = mine && form_is(rx, own, 1) ? "owner" : "engine";
			if (mine) {   /* the downstream pairs of V: the owner's form alone (the program dropped the others) */
				u8 k = 0;
				for (u8 j = 0; j < s->nds; j++)
					if (s->ds[j].olt_vid != s->d_olt_vid || s->ds[j].router_vid == own)
						s->ds[k++] = s->ds[j];
				s->nds = k;
			}
			return;
		}
	}
	if (!strcmp(s->delivered, "unknown")) {
		s->d_choice = NULL;
	} else if (yes && !s->mc && !s->nus && !strcmp(s->role, "broadcast") && s->r_vid != OMCID_PL_VID_NULL) {
		s32 form;
		bool changed;
		bcast_walk(s, &form, &s->d_choice, &changed);   /* downstream only: each VLAN as the router receives it */
	} else if (!yes || s->r_vid == OMCID_PL_VID_NULL) {
		s->d_choice = "none";
	} else if (s->r_vid == OMCID_PL_VID_UNTAGGED) {
		s->d_choice = "untagged";
	} else if (s->r_vid == OMCID_PL_VID_ANY) {
		s->d_choice = "any";
	} else {
		const struct omcid_pl_vid *a = s->mc ? s->ds : s->us;
		u8 n = s->mc ? s->nds : s->nus;
		s->d_choice = "vlan";
		for (u8 k = 0; k < n; k++)
			if (a[k].router_vid == s->r_vid) {
				s->d_choice = a[k].olt_vid == s->r_vid ? "tagged" : "vlan";
				break;
			}
	}
}

static int gap_pbit(const struct me *pm, s32 rv, u8 rp, bool *unmarked)
{
	int pb = -1;
	for (u8 ety = 1; ety <= 2; ety++) {
		struct omcid_ev_frame f, o;
		int b;
		bool um = false;
		memset(&f, 0, sizeof f);
		f.ety = ety;
		if (rv >= 0) {
			f.ntags = 1;
			f.vid[0] = (u16)rv;
			f.pcp[0] = rp;
		}
		if (p_walk_frame(0, &f, &o) < 0 || o.ntags > 1)
			return -1;
		if (o.ntags == 1) {
			if (o.pcp[0] > 7u)
				return -1;
			b = o.pcp[0];
		} else if (olt_num(pm, 10) == 1u) {
			b = (int)(olt_num(pm, 12) & 7u);
			um = true;
		} else {
			u8 map[24];
			olt_bytes(pm, 11, map, sizeof map);
			b = map[0] >> 5;
			um = true;
		}
		if (pb >= 0 && b != pb)
			return -1;
		pb = b;
		*unmarked = um;
	}
	return pb;
}

static void svc_pbit_gap(struct omcid_pl_svc *s, const struct pl_port *p)
{
	const struct me *pm;
	u8 slots = 0, rp;
	int pb, other;
	bool um = false, um2 = false;
	memset(&s->gap, 0, sizeof s->gap);
	if (!p || p->tp != 3 || s->mc || strcmp(s->role, "unicast") || strcmp(s->delivered, "yes") || !M.has_lan ||
	    p->bridge != M.lan_bridge || (s->rules & (1u << 5)) || r6_bound(p->me) || !s->d_choice ||
	    (strcmp(s->d_choice, "tagged") && strcmp(s->d_choice, "vlan") && strcmp(s->d_choice, "untagged")) ||
	    (s->r_vid < 0 && s->r_vid != OMCID_PL_VID_UNTAGGED) || !s->ngem || (pm = olt_find(M.mib, 130, p->ptr)) == NULL)
		return;
	for (u8 k = 0; k < s->ngem; k++)
		if (s->gem[k].has_pbits && (s->gem[k].dir & 1u))
			slots |= s->gem[k].pbits;
	rp = s->r_pcp >= 0 && s->r_pcp < 8 ? (u8)s->r_pcp : 0;
	pb = gap_pbit(pm, s->r_vid, rp, &um);
	if (pb < 0 || (slots & (1u << pb)))
		return;
	s->gap.has = true;
	s->gap.pbit = (u8)pb;
	s->gap.slots = slots;
	s->gap.unmarked = um;
	s->gap.router_vid = s->r_vid;
	/* the router's own priority: a frame sent with another one reaches the mapper with that other one */
	other = s->r_vid >= 0 ? gap_pbit(pm, s->r_vid, (u8)((rp + 1u) & 7u), &um2) : -1;
	s->gap.router_own = other >= 0 && other != pb;
	s->gap.to_pbit = -1;
	for (u8 k = 0; k < s->nus && s->gap.to_pbit < 0; k++)   /* a priority the OLT's own rows give the service, with a GEM port */
		if (s->us[k].pcp >= 0 && s->us[k].pcp < 8 && (slots & (1u << s->us[k].pcp)) &&
		    (s->d_olt_vid < 0 || s->us[k].olt_vid == s->d_olt_vid))
			s->gap.to_pbit = s->us[k].pcp;
	for (u8 b = 0; b < 8 && s->gap.to_pbit < 0; b++)
		if (slots & (1u << b))
			s->gap.to_pbit = (s8)b;
	s->delivered = "no";
	s->reason = OMCID_PL_REASON_PBIT_GAP;
	s->decision = "not_delivered";
	s->d_choice = "none";
	s->r_vid = OMCID_PL_VID_NULL;
	s->r_pcp = -1;
	if (slots) {
		char w[24];
		u32 n = 0;
		for (u8 b = 0; b < 8; b++)
			if (slots & (1u << b))
				n += (u32)snprintf(w + n, sizeof w - n, "%s%u", n ? "," : "", (unsigned)b);
		snprintf(s->why, sizeof s->why, "upstream frames reach mapper 0x%04x with p-bit %u, which has no GEM port (p-bits %s "
			 "have one): the OLT never receives them", (unsigned)pm->instance, (unsigned)pb, w);
	} else {
		snprintf(s->why, sizeof s->why, "mapper 0x%04x has no upstream GEM port on any p-bit: the OLT never receives the "
			 "router's frames", (unsigned)pm->instance);
	}
}

/* a service of a bridge that is not the router's (the router's port is in ONE bridge, R5). Every VLAN it carries
 * taken in the router's bridge by a port of its role (unicast, downstream broadcast, multicast) -> the first such port (its
 * reason `same_vlan`: the router gets that VLAN once, from there); a VLAN no port of the router's bridge takes, or a port that
 * takes every VLAN -> 0 (`other_bridge`: a second bridge does not reach the router — joining it into the router's bridge is
 * not built) */
static u16 twin_of(const struct pl_port *p, const struct omcid_pl_svc *s)
{
	u16 v[12], first = 0;
	bool has, bc = !strcmp(s->role, "broadcast");
	u8 k = filter_of(p->me, v, 12, &has);
	if (!has || !k || port_any(p->me))
		return 0;
	for (u8 j = 0; j < k; j++) {
		u16 t = 0;
		if (!port_takes(p->me, v[j]))
			continue;
		for (u32 i = 0; i < M.nport && !t; i++) {
			const struct pl_port *q = &M.port[i];
			bool role = s->mc ? q->tp == 6 && q->bridge == M.lan_bridge && (q->own || !omcid_overlay_is_local(47, q->me)) :
				    bc ? q->bridge == M.lan_bridge && port_bcast(q) && !omcid_overlay_is_local(47, q->me) : unicast_port(q);
			if (role && port_takes(q->me, v[j]))
				t = q->me;
		}
		if (!t)
			return 0;
		if (!first)
			first = t;
	}
	return first;
}

/* ... its reason and its why (plain words: the Connection assistant shows a why as it is; the ids in parentheses) */
static void svc_other_bridge(struct omcid_pl_svc *s, const struct pl_port *p)
{
	u16 tw = twin_of(p, s);
	const struct omcid_pl_svc *t = NULL;
	bool many = s->plan.nvids > 1;
	char vl[40];
	u32 n = 0;
	if (!tw) {
		s->reason = "other_bridge";
		snprintf(s->why, sizeof s->why, "the OLT set it up for another port of its own device. The module's one router port carries "
			 "other services, so it does not reach the router");
		return;
	}
	for (u32 i = 0; i < g_map.nsvc && !t; i++)
		if (!g_map.svc[i].unbridged && !g_map.svc[i].stored && g_map.svc[i].me47 == tw)
			t = &g_map.svc[i];
	if (s->plan.nvids <= 3)
		for (u8 j = 0; j < s->plan.nvids; j++)
			n += (u32)snprintf(vl + n, sizeof vl - n, "%s%u", j ? ", " : (many ? "VLANs " : "VLAN "), (unsigned)s->plan.vids[j]);
	else
		snprintf(vl, sizeof vl, "its VLANs");
	s->reason = "same_vlan";
	if (t && !strcmp(t->delivered, "yes"))
		snprintf(s->why, sizeof s->why, "the router already gets %s from another service (bridge port 0x%04x). The OLT set %s up for two "
			 "ports of its own device", vl, (unsigned)tw, many ? "them" : "it");
	else
		snprintf(s->why, sizeof s->why, "%s %s to another service (bridge port 0x%04x). The OLT set %s up for two ports of its own "
			 "device", vl, many ? "belong" : "belongs", (unsigned)tw, many ? "them" : "it");
}

#define STK_ANY_VID 4095u
static struct omcid_pl_stk g_stk[2u * OMCID_PL_STK_MAX];
static u32 g_nstk;
static struct omcid_ev_prog g_stk_prog;   /* P's ME 171 program, built once per compile (stk_collect) */

static s32 stk_tpid(const u8 *hit)
{
	struct me *e;
	u8 code;
	u32 t;
	if (!hit)
		return -1;
	if ((hit[EVA_TA] & 15u) <= 10u)
		code = hit[EVA_TA_TPID] & 7u;
	else if ((hit[EVA_TB] & 15u) <= 10u)
		code = hit[EVA_TB_TPID] & 7u;
	else
		return -1;
	if (code == 4u)
		return 0x8100;
	if (code != 2u && code != 3u && code != 6u && code != 7u)
		return -1;
	e = olt_find(M.mib, 171, M.p171);
	t = e ? olt_num(e, 4) : 0u;
	return t ? (s32)t : 0x8100;
}

/* frame `in` through the program `p` (NULL: P's handling, p_walk_frame) upstream for both IPoE and PPPoE (an Ethertype filter:
 * that class alone), as p_walk does: the walk code when both give the same frame, else -2 (the classes are treated apart); *hit
 * (p only) the action that took the IPoE frame */
static int stk_up(const struct omcid_ev_prog *p, const struct omcid_ev_frame *in, u8 ety, struct omcid_ev_frame *up,
		  const u8 **hit)
{
	struct omcid_ev_frame f = *in, o2;
	int k, k2;
	f.ety = ety ? ety : 1u;
	k = p ? omcid_ev_prog_walk(p, 0, &f, up, hit) : p_walk_frame(0, &f, up);
	if (ety)
		return k;
	f.ety = 2u;
	k2 = p ? omcid_ev_prog_walk(p, 0, &f, &o2, NULL) : p_walk_frame(0, &f, &o2);
	if (k2 != k)
		return -2;
	if (k < 0)
		return k;                            /* (a discard, or no walk: no frame to compare) */
	if (o2.ntags != up->ntags || (up->ntags && o2.vid[0] != up->vid[0]) || (up->ntags > 1 && o2.vid[1] != up->vid[1]))
		return -2;
	return k;
}

/* the forms P's rows name, walked both ways -> g_stk */
static void stk_collect(void)
{
	g_nstk = 0;
	if (!M.has_lan || !M.has_p171 || M.has_m78 || M.lan_rule == 5 || omcid_ev_prog_of(M.ctx, M.p171, &g_stk_prog) != 0)
		return;   /* (R5's copy and a ME 78: their walks are another point's / not of P's ME 171 alone) */
	for (u32 r = 0; r < M.nrow && g_nstk < ARRAY_LEN(g_stk); r++) {
		struct omcid_ev_fields f;
		struct omcid_ev_frame in, up, back;
		struct omcid_pl_stk e;
		const u8 *hit = NULL;
		bool any, dup = false;
		int k;
		omcid_ev_row_decode(M.row[r], &f);
		if (f.t_remove == 3)
			continue;
		memset(&in, 0, sizeof in);
		if (f.f_o_prio < 14) {               /* a row that filters an outer tag of a VID */
			if (f.f_o_vid >= 4096)
				continue;
			in.ntags = 2;
			in.vid[0] = f.f_o_vid;
			in.pcp[0] = f.f_o_prio < 8 ? f.f_o_prio : 0;
		} else if (f.f_o_prio == 15 && f.f_i_prio != 15) {
			in.ntags = 1;                    /* a row that filters one tag: does it leave two? */
		} else {
			continue;                        /* untagged, or the double-tag default (double_tagged says what it does) */
		}
		any = !(f.f_i_prio < 14 && f.f_i_vid < 4096);
		in.vid[in.ntags - 1] = any ? (u16)STK_ANY_VID : f.f_i_vid;
		in.pcp[in.ntags - 1] = f.f_i_prio < 8 ? f.f_i_prio : 0;
		k = stk_up(&g_stk_prog, &in, f.f_ety, &up, &hit);
		if (k != 1 || up.ntags != 2 || up.vid[1] != in.vid[in.ntags - 1] || up.vid[0] >= 4095)
			continue;                        /* not two tags out with the router's innermost tag kept as the inner */
		k = omcid_ev_prog_walk(&g_stk_prog, 1, &up, &back, NULL);
		if (k < 0 || back.ntags != in.ntags || back.vid[0] != in.vid[0] || (in.ntags > 1 && back.vid[1] != in.vid[1]))
			continue;                        /* the OLT's frame does not come back to the router in that form */
		e.router_outer = in.ntags == 2 ? (s32)in.vid[0] : OMCID_PL_VID_NULL;
		e.olt_outer = up.vid[0];
		e.inner = any ? OMCID_PL_VID_ANY : (s32)in.vid[in.ntags - 1];
		e.tpid = stk_tpid(hit);
		for (u32 j = 0; j < g_nstk && !dup; j++)
			dup = !memcmp(&g_stk[j], &e, sizeof e);
		if (!dup)
			g_stk[g_nstk++] = e;
	}
}

/* the service's two-tag forms: those whose outer VID reaches it upstream (P's own port and the service's port admit it, no
 * other unicast port takes it) */
static void svc_stacked(struct omcid_pl_svc *s, const struct pl_port *p)
{
	s->nstk = 0;
	if (!p || s->mc || strcmp(s->role, "unicast") || p->bridge != M.lan_bridge)
		return;
	for (u32 j = 0; j < g_nstk && s->nstk < OMCID_PL_STK_MAX; j++) {
		u16 v = (u16)g_stk[j].olt_outer;
		if (port_takes(M.lan_me, v) && port_takes(p->me, v) && !other_takes(p, v))
			s->stk[s->nstk++] = g_stk[j];
	}
}

/* the router's double-tagged frames of VLANs no row names, upstream (map.dbl) */
static const char *dbl_walk(void)
{
	struct omcid_ev_frame in, up;
	int k;
	if (!M.has_lan || M.lan_rule == 5)
		return NULL;
	memset(&in, 0, sizeof in);
	in.ntags = 2;
	in.vid[0] = in.vid[1] = (u16)STK_ANY_VID;
	k = stk_up(NULL, &in, 0, &up, NULL);
	if (k == -1)
		return "dropped";
	if (k == -3)
		return NULL;
	if (k >= 0 && up.ntags == 2 && up.vid[0] == in.vid[0] && up.vid[1] == in.vid[1])
		return "passed";
	return "other";
}

static void svc_columns(const struct omcid_intent *in)
{
	struct omcid_pl_svc *only = NULL;
	u32 nuni = 0;
	stk_collect();
	g_map.dbl = dbl_walk();
	for (u32 i = 0; i < g_map.nsvc; i++) {
		struct omcid_pl_svc *s = &g_map.svc[i];
		const struct pl_port *p;
		bool yes, host;
		s32 own;
		s8 orp, oop;
		u8 exit_by = 0, kept = HK_PASS;
		bool bchg = false;   /* a downstream-only service: a VLAN reaches the router changed (bcast_walk) */
		s->r_vid = OMCID_PL_VID_NULL;
		s->r_pcp = -1;
		if (s->video) {   /* an RF video UNI — no bridge, no VLAN: the point it names, a TV service, not delivered */
			s->plan.has_point = true;
			s->plan.point_cls = s->tp_cls;
			s->plan.point_inst = s->tp_inst;
			s->plan.point_present = false;
			s->purpose = "tv";
			s->purpose_src = "rf_video";
			s->decision = "not_delivered";
			s->d_olt_vid = OMCID_PL_VID_NULL;
			s->d_choice = "none";
			s->d_by = "engine";
			continue;
		}
		p = s->unbridged || s->stored ? NULL : port_of(s->me47);
		yes = !strcmp(s->delivered, "yes");
		if (p && M.has_lan && p->bridge == M.lan_bridge && !s->mc && !strcmp(s->role, "unicast"))
			exit_by = svc_exit(p, &kept);   /* R8, the exit rule: how its exit at the router's port came about */
		svc_host(s, p);
		host = s->host.has;
		if (!s->unbridged)
			svc_point(s);
		if (p) {
			bool has;
			s->plan.any = port_any(p->me);
			if (!s->plan.any)
				s->plan.nvids = filter_of(p->me, s->plan.vids, 12, &has);
			if (M.has_lan && p->bridge == M.lan_bridge)
				svc_olt_pairs(s, p);
		}
		/* the purpose */
		s->purpose = "unknown";
		s->purpose_src = NULL;
		if (s->mc) {
			s->purpose = "tv";
			s->purpose_src = "multicast";
		} else if (host && s->host.sip) {
			s->purpose = "voice";
			s->purpose_src = "sip";
		} else if (host && s->host.kept == host_kept[HK_MGMT]) {
			s->purpose = "management";
			s->purpose_src = "mgmt_vlan";
		} else if (in->mgmt_vid && g_map.mgmt_placed && p && p->bridge == M.lan_bridge && port_takes(p->me, in->mgmt_vid)) {
			s->purpose = "management";
			s->purpose_src = "mgmt_vlan";
		}
		/* what the router sends */
		if (yes && !s->mc) {
			for (u8 k = 0; k < s->nus; k++)
				if (s->us[k].router_vid == OMCID_PL_VID_UNTAGGED) {
					s->r_vid = OMCID_PL_VID_UNTAGGED;
					s->r_pcp = -1;
					break;
				} else if (s->r_vid == OMCID_PL_VID_NULL && s->us[k].router_vid >= 0) {
					s->r_vid = s->us[k].router_vid;
					s->r_pcp = s->us[k].rpcp;
				} else if (s->r_vid == OMCID_PL_VID_NULL && s->us[k].router_vid == OMCID_PL_VID_ANY) {
					s->r_vid = OMCID_PL_VID_ANY;
				}
			if (!strcmp(s->role, "broadcast") && !s->nus && s->nds) {
				const char *w;
				bcast_walk(s, &s->r_vid, &w, &bchg);   /* downstream only: each VLAN as the router receives it */
			}
		} else if (yes && s->nds) {
			s->r_vid = s->ds[0].router_vid;   /* multicast: what the router receives */
		}
		/* The internet is named only when no choice is made: the line's ONE delivered unicast service that nothing the OLT
		 * created names (below, after the loop). Which service takes the router's untagged frames says how the router reaches
		 * it, not what it is, so it names nothing; with two or more unnamed services none is called the internet and each is
		 * shown by what the OLT configured (its router form). A VLAN the OLT ends at the IP host is never counted, nor is a
		 * service whose exit the module made (the OLT gave it no port at the router's point, so the operator's own ONT ends
		 * it inside itself) */
		if (yes && !host && !exit_by && !strcmp(s->role, "unicast") && !strcmp(s->purpose, "unknown")) {
			nuni++;
			only = s;
		}
		if (yes && exit_by == 1)
			s->rules |= 1u << 7;   /* R8, the exit rule: the module admitted its VLAN at the router's port */
		svc_olt_vid(s, p);
		/* a service of one VLAN the owner turned off, the cut in force (local_judge): not delivered, by the owner */
		if (s->d_olt_vid >= 0 && owner_off_placed(in, s->d_olt_vid)) {
			s->nus = s->nds = 0;
			s->delivered = "no";
			s->reason = "owner_off";
			s->rules |= 1u << 6;
			s->r_vid = OMCID_PL_VID_NULL;
			snprintf(s->why, sizeof s->why, "turned off in the module's settings (tvlan x:%d): VLAN %d does not reach the router",
				 (int)s->d_olt_vid, (int)s->d_olt_vid);
			yes = false;
		}
		/* the decision and, not delivered, the reason */
		if (s->stored) {
			s->decision = "stored_only";
			s->reason = "not_realised";
		} else if (!yes) {
			s->decision = s->reason && !strcmp(s->reason, "owner_off") ? "owner_override" : "not_delivered";
			if (s->reason)
				;   /* set where it was judged (a duplicate upstream) */
			else if (host && !s->host.passed)
				s->reason = s->host.sip ? "needs_phone" : "module_ip_host";
			else if (p && M.has_lan && s->bridge != M.lan_bridge)
				svc_other_bridge(s, p);   /* same_vlan / other_bridge (needs_uni / no_router_point: no router port) */
			else if (s->absent_uni)
				s->reason = "needs_uni";
			else if (s->unbridged)
				s->reason = "no_bridge";
			else if (!M.has_lan || s->bridge != M.lan_bridge)
				s->reason = "no_router_point";
			else if (!s->ngem)
				s->reason = "no_gem_port";
			else if (s->mc)
				s->reason = "olt_incomplete";
			else if (!strcmp(s->delivered, "unknown"))
				s->reason = "unknown";
			else if (s->plan.nolt && (g_map.untag_placed || g_map.tr_placed))
				s->reason = "owner_setting";
			else if (kept == HK_MGMT)
				s->reason = "mgmt_vlan";            /* held back: the module ends the owner's management VLAN */
			else if (kept == HK_DUP)
				s->reason = "duplicate_upstream";   /* cannot be done: two services take its VLAN */
			else if (kept == HK_FILTER || kept == HK_FULL)
				s->reason = "router_filter";        /* cannot be done: the router port's filter cannot take it */
			else if (kept == HK_OFF)
				s->reason = "owner_off";            /* held back at the exit, the owner turned its VLAN off */
			else
				s->reason = "no_vlan_match";
		} else if (M.lan_rule == 5 && s->bridge == M.lan_bridge) {
			s->decision = "routed";
		} else if (s->d_olt_vid >= 0 ? owner_for(in, s->d_olt_vid, &own, &orp, &oop) : (s->rules & (1u << 6)) != 0) {
			s->decision = "owner_override";
		} else if (exit_by) {
			s->decision = "admitted";         /* R8, the exit rule: the OLT gave it no port at the router's point */
		} else {
			bool tr = (s->rules & (1u << 5)) != 0 || bchg;
			for (u8 k = 0; k < s->nus && !tr; k++)
				tr = s->us[k].router_vid != s->us[k].olt_vid;
			s->decision = tr ? "translated" : "passed";
		}
		svc_stacked(s, p);
		svc_delivery(s, yes, in);
		svc_pbit_gap(s, p);
	}
	if (nuni == 1 && only) {
		only->purpose = "internet";
		only->purpose_src = "only_service";
	}
}

/* the bridge ports the OLT created that the module only STORED (omcid_accept: the default policy answered done) —
 * on the map as services that are not realised, so the page lists every service the OLT set up */
static void svc_stored(void)
{
	for (const struct me *e = omcid_accept_created_next(47, NULL); e; e = omcid_accept_created_next(47, e)) {
		struct omcid_pl_svc *s;
		u8 tp = e->data[3];
		if (!ani_side(tp))
			continue;
		if (g_map.nsvc >= OMCID_PL_SVC_MAX)
			break;
		s = &g_map.svc[g_map.nsvc++];
		memset(s, 0, sizeof *s);
		s->stored = true;
		s->me47 = e->instance;
		s->bridge = get_be16(e->data);
		s->port_num = e->data[2];
		s->tp_cls = tp == 3 ? 130 : tp == 5 ? 266 : 281;
		s->tp_inst = get_be16(e->data + 4);
		s->mc = tp == 6;
		s->role = s->mc ? "multicast" : "unicast";
		s->delivered = "no";
		snprintf(s->why, sizeof s->why, "the OLT asked for this bridge port; the module answered done and kept the request, but "
			 "could not carry it out");
	}
	/* the GEM IW TPs and GEM port network CTPs the OLT created that the module only stored (the default
	 * policy, or the record under a model's `success` rule) — the start of a service the OLT set up and the module never built,
	 * listed once: a stored TP no bridge port names (tp:0x<266 inst>; its GEM port from its CTP, in the MIB or stored — a stored
	 * one by its port id alone: nothing of it is programmed), a stored CTP no TP names (ctp:0x<268 inst>). Not delivered,
	 * decision stored_only, reason not_realised (svc_columns) */
	for (u16 c = 266; c == 266 || c == 268; c = c == 266 ? 268 : 0) {
		for (const struct me *e = omcid_accept_created_next(c, NULL); e; e = omcid_accept_created_next(c, e)) {
			struct omcid_pl_svc *s;
			struct me *ctp;
			const struct me *sc = NULL;
			u16 cp = c == 266 ? (u16)olt_num(e, 1) : e->instance;
			if (c == 266 ? iwtp_named(e->instance) : ctp_named(e->instance))
				continue;
			if (g_map.nsvc >= OMCID_PL_SVC_MAX)
				return;
			s = &g_map.svc[g_map.nsvc++];
			memset(s, 0, sizeof *s);
			s->stored = true;
			s->unbridged = true;
			s->tp_cls = c;
			s->tp_inst = e->instance;
			s->role = c == 266 && olt_num(e, 2) == 6 ? "broadcast" : "unicast";
			if (c == 266 && (ctp = olt_find(M.mib, 268, cp)) != NULL) {
				gem_add(ctp, -1, false, s->gem, &s->ngem, OMCID_PL_GEMS);
			} else {
				for (const struct me *x = omcid_accept_created_next(268, NULL); x && !sc; x = omcid_accept_created_next(268, x))
					if (x->instance == cp)
						sc = x;
				if (sc) {
					s->gem[0].id = (u16)olt_num(sc, 1);
					s->gem[0].ctp = sc->instance;
					s->gem[0].tcont_olt = s->gem[0].queue_olt = -1;
					s->gem[0].dir = (u8)olt_num(sc, 3);
					s->ngem = 1;
				}
			}
			s->delivered = "no";
			snprintf(s->why, sizeof s->why, "the OLT set up this GEM %s; the module answered done and kept the request, but "
				 "could not carry it out", c == 266 ? "interworking point" : "port");
		}
	}
}

static void svc_video_add(u16 inst)
{
	struct omcid_pl_svc *s;
	for (u32 i = 0; i < g_map.nsvc; i++)
		if (g_map.svc[i].video && g_map.svc[i].tp_inst == inst)
			return;
	if (g_map.nsvc >= OMCID_PL_SVC_MAX)
		return;
	s = &g_map.svc[g_map.nsvc++];
	memset(s, 0, sizeof *s);
	s->video = true;
	s->absent_uni = true;   /* (a UNI of the OLT's ONT model the module does not have: never counted by the assistant) */
	s->tp_cls = 82;
	s->tp_inst = inst;
	s->role = "rf";
	s->delivered = "no";
	s->reason = "needs_rf";
	snprintf(s->why, sizeof s->why, "the OLT set up an RF video output (TV on the fibre's separate video wavelength); the "
		 "module has none");
}

static void svc_video(void)
{
	s32 admin;
	for (struct me *v = olt_next(M.mib, 82, NULL); v; v = olt_next(M.mib, 82, v))
		if (attr_of(v->cls, 1) && olt_num(v, 1) == 0)
			svc_video_add(v->instance);
	for (s32 i = omcid_accept_configured_next(82, -1, &admin); i >= 0; i = omcid_accept_configured_next(82, i, &admin))
		if (admin != 1)   /* (1 = locked: the OLT switched it off) */
			svc_video_add((u16)i);
}

/* a placed management VLAN is DELIVERED only when an ANI port of the router point's bridge (the OLT's, a mapper or
 * a unicast GEM IW TP) passes the VID: the IP host port sits in that bridge, and the OLT reaches it only through such a port */
static bool mgmt_carried(u16 vid)
{
	for (u32 i = 0; i < M.nport; i++) {
		const struct pl_port *q = &M.port[i];
		struct me *gi;
		if (q->bridge != M.lan_bridge || (q->tp != 3 && q->tp != 5) || omcid_overlay_is_local(47, q->me))
			continue;
		gi = q->tp == 5 ? olt_find(M.mib, 266, q->ptr) : NULL;
		if (gi && olt_num(gi, 2) == 6)
			continue;   /* a downstream broadcast GEM: never upstream */
		if (port_takes(q->me, vid))
			return true;
	}
	return false;
}

/* is `row` in force on ME 171 inst (the row of its filter there is this one: the overlay's, or the OLT's own equal row) */
static bool row_in_force(u16 inst, const u8 *row)
{
	struct omcid_ev_rowinfo ri;
	return omcid_ev_row_find(inst, row, &ri) && !memcmp(ri.data, row, 16);
}

/* the management VLAN's IP-host port, its ext-VLAN and its row are in force (a refused write leaves it half-made: not placed) */
static bool mgmt_in_force(u16 vid)
{
	struct omcid_vid_map m;
	u8 row[16];
	if (!M.mgmt_port || !mib_me_find(M.mib, 47, M.mgmt_port) || !omcid_overlay_is_local(47, M.mgmt_port))
		return false;
	memset(&m, 0, sizeof m);
	m.to_vid = vid;
	return omcid_place_row_untag(&m, row) && row_in_force(M.mgmt_ev, row);
}

static const char *vid_words(s32 v, char *b, u32 n)
{
	if (v == OMCID_PL_VID_UNTAGGED)
		snprintf(b, n, "untagged frames");
	else
		snprintf(b, n, "VLAN %d", (int)v);
	return b;
}

static bool judge_carried(struct omcid_pl_local *st, s32 ov, u16 p171)
{
	char w[24];
	const char *kept;
	u16 behind = 0;
	const struct omcid_pl_svc *by = NULL;
	(void)vid_words(ov, w, sizeof w);
	if (!M.has_lan) {
		st->carried = 0;
		st_why(st, OMCID_PL_R_NO_BRIDGE, "in force on ME 171 0x%04x, but the router's port is on no bridge: nothing reaches "
			 "the OLT", (unsigned)p171);
		return true;
	}
	for (u32 i = 0; i < g_map.nsvc && !by; i++) {
		const struct omcid_pl_svc *s = &g_map.svc[i];
		if (s->mc || s->unbridged || s->absent_uni || strcmp(s->role, "unicast") || s->bridge != M.lan_bridge || !s->ngem ||
		    !port_takes_v(s->me47, ov))
			continue;
		if (r6_bound(s->me47)) {
			if (!behind)
				behind = s->me47;
			continue;
		}
		by = s;
	}
	if (!by && !behind && g_map.nsvc < OMCID_PL_SVC_MAX) {
		st->carried = 0;
		st_why(st, OMCID_PL_R_NOT_CARRIED, "in force, but no service of the OLT carries %s: no port towards the OLT in the "
			 "router's bridge 0x%04x admits it", w, (unsigned)M.lan_bridge);
		return true;
	}
	if (!port_takes_v(M.lan_me, ov)) {
		st->carried = -1;
		kept = ov >= 0 ? adm_words((u16)ov) : NULL;
		st_why(st, OMCID_PL_R_FILTER_REFUSES, "not in force: the VLAN filter of the router's bridge port 0x%04x does not admit "
			 "%s%s%s", (unsigned)M.lan_me, w, kept ? ", and cannot take it: " : "", kept ? kept : "");
		return false;
	}
	if (by) {
		st->carried = 1;
		st_why(st, OMCID_PL_R_IN_FORCE, "in force; service bp:0x%04x carries %s to the OLT", (unsigned)by->me47, w);
	} else if (behind) {
		st->carried = 2;
		st_why(st, OMCID_PL_R_PER_GEM_RULE, "in force; only bridge port 0x%04x takes %s, and its own per-GEM VLAN rule decides "
			 "whether they pass", (unsigned)behind, w);
	} else {
		st->carried = 2;
		st_why(st, OMCID_PL_R_MAP_FULL, "in force; no service the map lists carries %s, and the OLT set up more services "
			 "than the map holds", w);
	}
	return true;
}

/* a walk's result in words */
static const char *walk_words(s32 v, char *b, u32 n)
{
	if (v == PL_OUT_DISCARD)
		snprintf(b, n, "nothing (dropped)");
	else if (v == PL_OUT_OTHER)
		snprintf(b, n, "another form");
	else if (v == PL_OUT_UNTAGGED)
		snprintf(b, n, "untagged");
	else
		snprintf(b, n, "VLAN %d", (int)v);
	return b;
}

static bool received(struct omcid_pl_local *st, s32 r, s8 rp, s32 olt, s8 op)
{
	char a[24], b[24], c[24];
	s32 rx, tx;
	if (owner_delivers(r, rp, olt, op, &rx, &tx) != 0)
		return true;
	if (!form_is(rx, r, 1))
		st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router receives %s as %s, not %s (another rule for it comes "
		       "first)", vid_words(olt, a, sizeof a), walk_words(rx, b, sizeof b), walk_words(r, c, sizeof c));
	else
		st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router's %s frames reach the OLT as %s, not %s",
		       walk_words(r, a, sizeof a), walk_words(tx, b, sizeof b), vid_words(olt, c, sizeof c));
	return false;
}

static const char *frame_words(int r, const struct omcid_ev_frame *o, char *b, u32 n)
{
	if (r == -1 || r == -2)
		return walk_words(r == -1 ? PL_OUT_DISCARD : PL_OUT_OTHER, b, n);
	if (o->ntags == 2)
		snprintf(b, n, "VLAN %u inside VLAN %u", (unsigned)o->vid[1], (unsigned)o->vid[0]);
	else
		(void)walk_words(o->ntags ? (s32)o->vid[0] : PL_OUT_UNTAGGED, b, n);
	return b;
}

static int outer_delivers(struct omcid_pl_local *st, u16 s, u16 v)
{
	for (u8 ety = 1; ety <= 2; ety++) {
		struct omcid_ev_frame d, u, rx, tx;
		int a, b;
		char w[40];
		memset(&d, 0, sizeof d);
		memset(&u, 0, sizeof u);
		d.ntags = 1;
		d.vid[0] = v;
		d.ety = u.ety = ety;
		u.ntags = 2;
		u.vid[0] = s;
		u.vid[1] = v;
		a = p_walk_frame(1, &d, &rx);
		b = p_walk_frame(0, &u, &tx);
		if (a == -3 || b == -3)
			return -1;
		if (a < 0 || rx.ntags != 2 || rx.vid[0] != s || rx.vid[1] != v) {
			if (st)
				st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router receives VLAN %u as %s, not inside VLAN %u "
				       "(another rule for it comes first)", (unsigned)v, frame_words(a, &rx, w, sizeof w), (unsigned)s);
			return 0;
		}
		if (b < 0 || tx.ntags != 1 || tx.vid[0] != v) {
			if (st)
				st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router's frames of VLAN %u inside VLAN %u reach the OLT "
				       "as %s, not VLAN %u", (unsigned)v, (unsigned)s, frame_words(b, &tx, w, sizeof w), (unsigned)v);
			return 0;
		}
	}
	return 1;
}

static int nested_delivers(struct omcid_pl_local *st, u16 s, u16 r)
{
	for (u8 ety = 1; ety <= 2; ety++) {
		struct omcid_ev_frame d, u, rx, tx;
		int a, b;
		char w[40];
		memset(&d, 0, sizeof d);
		memset(&u, 0, sizeof u);
		d.ntags = 2;
		d.vid[0] = s;
		d.vid[1] = r;
		d.ety = u.ety = ety;
		u.ntags = 1;
		u.vid[0] = r;
		a = p_walk_frame(1, &d, &rx);
		b = p_walk_frame(0, &u, &tx);
		if (a == -3 || b == -3)
			return -1;
		if (a < 0 || rx.ntags != 1 || rx.vid[0] != r) {
			if (st)
				st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router receives VLAN %u inside VLAN %u as %s, not VLAN %u "
				       "(another rule for it comes first)", (unsigned)r, (unsigned)s, frame_words(a, &rx, w, sizeof w),
				       (unsigned)r);
			return 0;
		}
		if (b < 0 || tx.ntags != 2 || tx.vid[0] != s || tx.vid[1] != r) {
			if (st)
				st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router's frames of VLAN %u reach the OLT as %s, not inside "
				       "VLAN %u", (unsigned)r, frame_words(b, &tx, w, sizeof w), (unsigned)s);
			return 0;
		}
	}
	return 1;
}

/* the owner's u:V.R pair (the router's untagged frames carried as [v, r]), walked as the GPE matches it (p_walk_frame, first match):
 * the router's untagged frame reaches the OLT as [v, r] and the OLT's [v, r] reaches the router untagged (a priority tag counts as
 * untagged) — IPoE and PPPoE alike, as p_walk. 1 yes · 0 no (the why into st when given, reason not_received) · -1 no state */
static int wrapped_delivers(struct omcid_pl_local *st, u16 v, u16 r)
{
	for (u8 ety = 1; ety <= 2; ety++) {
		struct omcid_ev_frame d, u, rx, tx;
		int a, b;
		char w[40];
		memset(&d, 0, sizeof d);
		memset(&u, 0, sizeof u);
		d.ntags = 2;
		d.vid[0] = v;
		d.vid[1] = r;
		d.ety = u.ety = ety;
		a = p_walk_frame(1, &d, &rx);
		b = p_walk_frame(0, &u, &tx);
		if (a == -3 || b == -3)
			return -1;
		if (a < 0 || !(rx.ntags == 0 || (rx.ntags == 1 && rx.vid[0] == 0))) {
			if (st)
				st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router receives VLAN %u inside VLAN %u as %s, not untagged "
				       "(another rule for it comes first)", (unsigned)r, (unsigned)v, frame_words(a, &rx, w, sizeof w));
			return 0;
		}
		if (b < 0 || tx.ntags != 2 || tx.vid[0] != v || tx.vid[1] != r) {
			if (st)
				st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: the router's untagged frames reach the OLT as %s, not VLAN %u "
				       "inside VLAN %u", frame_words(b, &tx, w, sizeof w), (unsigned)r, (unsigned)v);
			return 0;
		}
	}
	return 1;
}

/* the OLT side of a mapping: the VID it sends (OMCID_PL_VID_UNTAGGED for "u") */
static s32 olt_side(const struct omcid_vid_map *m)
{
	return m->to_pcp == 15 ? OMCID_PL_VID_UNTAGGED : (s32)m->to_vid;
}

static u16 r6_behind(u16 v)
{
	for (u32 i = 0; M.has_p171 && M.has_lan && i < M.nport; i++)
		if (M.port[i].bridge == M.lan_bridge && r6_bound(M.port[i].me) && port_takes(M.port[i].me, v))
			return M.port[i].me;
	return 0;
}

static void own_drops_r6(void)
{
	u32 k = 0;
	for (u32 d = 0; d < g_own.ndrop; d++)
		if (!r6_behind(g_own.drop[d]))
			g_own.drop[k++] = g_own.drop[d];
	g_own.ndrop = k;
}

static bool judge_off(struct omcid_pl_local *st, u16 v, bool m78)
{
	char w[24];
	bool placed = false;
	s32 dn, up;
	const struct omcid_pl_svc *by = NULL;
	u16 r6p = r6_behind(v);
	(void)vid_words((s32)v, w, sizeof w);
	if (r6p) {
		st_why(st, OMCID_PL_R_PER_GEM_RULE, "not in force: bridge port 0x%04x changes %s with its own per-GEM VLAN rule before "
		       "the router's port, so the module cannot turn it off there", (unsigned)r6p, w);
		return false;
	}
	for (u32 d = 0; M.has_p171 && d < g_own.ndrop && !placed; d++)
		placed = g_own.drop[d] == v;
	for (u32 d = 0; M.has_m78 && m78 && d < M.nm78_drop && !placed; d++)
		placed = M.m78_drop[d] == v;
	if (!placed) {
		if (!st->why[0])
			st_why(st, OMCID_PL_R_WRITE_FAILED, "not in force: the module could not write the rule on the router port's VLAN "
			       "handling (ME %u 0x%04x)", M.has_m78 ? 78u : 171u, (unsigned)(M.has_m78 ? M.m78 : M.p171));
		return false;
	}
	dn = p_walk(1, (s32)v, -1);
	up = p_walk(0, (s32)v, -1);
	if (dn != PL_OUT_DISCARD || up != PL_OUT_DISCARD) {
		char b[24];
		st_why(st, OMCID_PL_R_NOT_RECEIVED, "not in force: %s still crosses the router's port (%s)", w,
		       walk_words(dn != PL_OUT_DISCARD ? dn : up, b, sizeof b));
		return false;
	}
	for (u32 i = 0; i < g_map.nsvc && !by; i++) {
		const struct omcid_pl_svc *s = &g_map.svc[i];
		if (!s->mc && !s->unbridged && !s->absent_uni && !strcmp(s->role, "unicast") && M.has_lan && s->bridge == M.lan_bridge &&
		    s->ngem && port_takes_v(s->me47, (s32)v))
			by = s;
	}
	st->carried = by ? 1 : 0;
	if (by)
		st_why(st, OMCID_PL_R_IN_FORCE, "in force: service bp:0x%04x on %s does not reach the router", (unsigned)by->me47, w);
	else
		st_why(st, OMCID_PL_R_NOT_CARRIED, "in force, but no service of the OLT carries %s in the router's bridge", w);
	return true;
}

static void local_judge(const struct omcid_intent *in)
{
	u8 row[16];
	bool m78 = m78_in_force();   /* the rows are in force in the ME 78's table */
	if (in->has_untag) {
		g_map.untag_placed = (M.has_p171 && omcid_place_row_untag(&in->untag, row) && row_in_force(M.p171, row)) ||
				     (M.has_m78 && m78);
		if (g_map.untag_placed && !received(&g_map.untag_st, OMCID_PL_VID_UNTAGGED, -1, olt_side(&in->untag),
						   in->untag.to_pcp))
			g_map.untag_placed = false;
		else if (g_map.untag_placed && !judge_carried(&g_map.untag_st, olt_side(&in->untag), M.has_m78 ? M.m78 : M.p171))
			g_map.untag_placed = false;   /* the router's port refuses what it sends (its why says so) */
		else if (!g_map.untag_st.why[0])
			st_why(&g_map.untag_st, OMCID_PL_R_WRITE_FAILED, "not in force: the module could not write the rule on "
				 "the router port's VLAN handling (ME %u 0x%04x)", M.has_m78 ? 78u : 171u,
				 (unsigned)(M.has_m78 ? M.m78 : M.p171));
	}
	for (u32 i = 0; i < in->n_tr && i < OMCID_INTENT_TR_MAX; i++) {
		struct omcid_pl_local *st = &g_map.tr_st[i];
		if (omcid_vid_map_off(&in->tr[i])) {   /* in force = the walk of what P's sets hold drops V both ways */
			if (judge_off(st, in->tr[i].to_vid, m78))
				g_map.tr_placed |= (u16)(1u << i);
			else
				g_map.tr_placed &= (u16)~(1u << i);
			continue;
		}
		bool on = (M.has_p171 && omcid_place_row_tvlan(&in->tr[i], row) && row_in_force(M.p171, row)) ||
			  (M.has_m78 && m78 && omcid_place_row_tvlan(&in->tr[i], row) && m78_holds(row));
		if (on && (omcid_vid_map_stacked(&in->tr[i]) ? outer_delivers(st, in->tr[i].outer, in->tr[i].to_vid) == 0 :
			   omcid_vid_map_nested(&in->tr[i]) ? nested_delivers(st, in->tr[i].to_vid, in->tr[i].from_vid) == 0 :
			   omcid_vid_map_wrapped(&in->tr[i]) ? wrapped_delivers(st, in->tr[i].to_vid, in->tr[i].inner) == 0 :
			   !received(st, in->tr[i].from_vid, in->tr[i].from_pcp, olt_side(&in->tr[i]), in->tr[i].to_pcp)))
			on = false;
		if (on && !judge_carried(st, olt_side(&in->tr[i]), M.has_m78 ? M.m78 : M.p171))
			on = false;   /* the router's port refuses what it sends (its why says so) */
		if (on)
			g_map.tr_placed |= (u16)(1u << i);
		else
			g_map.tr_placed &= (u16)~(1u << i);
		if (on || st->why[0])
			continue;   /* in force, or refused with its reason (received, judge_carried, intent_why) */
		/* a later pair with the same router VLAN and priority (the same filter) replaces this one's row */
		for (u32 j = in->n_tr; j-- > i + 1;) {
			u8 rj[16];
			if (j < OMCID_INTENT_TR_MAX && omcid_place_row_tvlan(&in->tr[j], rj) && !memcmp(rj, row, 8)) {
				st_why(st, OMCID_PL_R_PAIR_REPLACED, "not in force: pair %u has the same router VLAN and priority, and the later "
					 "pair is the one used", (unsigned)(j + 1));
				break;
			}
		}
		if (!st->why[0])
			st_why(st, OMCID_PL_R_WRITE_FAILED, "not in force: the module could not write the rule on the router port's VLAN "
				 "handling (ME %u 0x%04x)", M.has_m78 ? 78u : 171u, (unsigned)(M.has_m78 ? M.m78 : M.p171));
	}
	if (in->mgmt_vid) {
		if (!g_map.mgmt_placed) {
			if (!g_map.mgmt_st.why[0])
				mgmt_why(OMCID_PL_R_WRITE_FAILED, "not in force: the module could not create its management port");
		} else if (g_map.mgmt_delivered > 0) {
			mgmt_why(OMCID_PL_R_IN_FORCE, "in force; a port towards the OLT in the router's bridge 0x%04x admits VLAN %u", (unsigned)M.lan_bridge,
				 (unsigned)in->mgmt_vid);
		} else {
			mgmt_why(OMCID_PL_R_NOT_CARRIED, "in force, but no service of the OLT carries VLAN %u: no port towards the OLT in the router's bridge "
				 "0x%04x admits it", (unsigned)in->mgmt_vid, (unsigned)M.lan_bridge);
		}
	}
}

/* ---- the router point in the map: how it was chosen, and the plan's points ---- */
static void plan_describe(void)
{
	const struct pl_cand *c = M.pick;
	const char *pk = c && c->cls == 329 ? "VEIP" : "UNI";
	g_map.p_src = M.src;
	g_map.p_held = M.held;
	g_map.nplan = 0;
	for (u32 i = 0; i < M.ncand && g_map.nplan < OMCID_PL_PLAN_MAX; i++) {
		struct omcid_pl_plan *p = &g_map.plan[g_map.nplan++];
		p->port = M.cand[i].me;
		p->bridge = M.cand[i].bridge;
		p->cls = M.cand[i].cls;
		p->inst = M.cand[i].inst;
		p->present = M.cand[i].kind != PK_ROUTE;
		p->services = M.cand[i].svc;
	}
	if (!M.has_p)
		snprintf(g_map.p_why, sizeof g_map.p_why, "the MIB file in use has no Ethernet UNI or VEIP for the router");
	else if (c && c->svc && c->kind == PK_AT)
		snprintf(g_map.p_why, sizeof g_map.p_why, "the OLT's services (%u) are on bridge 0x%04x, whose port 0x%04x is on this "
			 "point%s", (unsigned)c->svc, (unsigned)c->bridge, (unsigned)c->me,
			 M.held ? "; kept because traffic has passed on them" : "");
	else if (c && c->svc && c->kind == PK_ROUTE)
		snprintf(g_map.p_why, sizeof g_map.p_why, "the OLT put its services (%u) on %s 0x%04x, which this module does not have: "
			 "they reach the router through this point%s", (unsigned)c->svc, pk, (unsigned)c->inst,
			 M.held ? "; kept because traffic has passed on them" : "");
	else if (c && c->svc)
		snprintf(g_map.p_why, sizeof g_map.p_why, "the OLT put its services (%u) on %s 0x%04x of this module, which is not the "
			 "router's port: they reach the router through this point%s", (unsigned)c->svc, pk, (unsigned)c->inst,
			 M.held ? "; kept because traffic has passed on them" : "");
	else if (M.has_lan && M.lan_rule == 3)
		snprintf(g_map.p_why, sizeof g_map.p_why, "the OLT made no port on an Ethernet UNI or VEIP: the module's own point, "
			 "with a port of the module's in bridge 0x%04x", (unsigned)M.lan_bridge);
	else if (M.has_lan)
		snprintf(g_map.p_why, sizeof g_map.p_why, "no service of the OLT's is on a bridge with an Ethernet UNI or VEIP yet: "
			 "the module's own point");
	else
		snprintf(g_map.p_why, sizeof g_map.p_why, "the module's own point: the OLT has bridged no service to the router yet");
}

void omcid_place_forget(void)
{
	memset(&g_dec, 0, sizeof g_dec);
	memset(&g_bound, 0, sizeof g_bound);
	memset(&g_own, 0, sizeof g_own);        /* (a MIB rebuilt: every ME 171 of the old one is gone with it) */
	memset(&g_outer, 0, sizeof g_outer);
	memset(&g_nested, 0, sizeof g_nested);
	memset(&g_wrapped, 0, sizeof g_wrapped);
	memset(&g_own_done, 0, sizeof g_own_done);
}

bool omcid_place_lan_owner(struct omci_ctx *ctx, u16 bp_inst)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	struct me *bp, *p0;
	u16 pc;
	u8 tp;
	if (!mib || !(p0 = p_default(mib, &pc)) || !(bp = mib_me_find(mib, 47, bp_inst)))
		return true;
	if (g_dec.valid && g_dec.gen == mib->gen && g_dec.has_owner)
		return bp_inst == g_dec.owner;
	tp = bp->data[3];   /* the EFFECTIVE TP (an R2 override included): what the handler realises */
	return get_be16(bp->data + 4) == p0->instance && ((pc == 329 && tp == 11) || (pc == 11 && tp == 1));
}

void omcid_place_lan_bound(struct omci_ctx *ctx, u16 bp_inst)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	g_bound.any = true;
	g_bound.gen = mib ? mib->gen : 0;
	g_bound.bp = bp_inst;
}

/* the LAN an ME 171 association names (omci_api_ext_vlan_cfg_data_update's: 2 the PPTP UNI map, 10 the VEIP map — or the
 * module's only VEIP for one it lacks —, 3 the IP host's LAN 4, 0 a UNI-side bridge port's point) */
static bool ev_assoc_lan(struct omci_ctx *ctx, struct mib *mib, u16 self, u8 assoc, u16 ptr, u32 *lan)
{
	struct me *bp;
	u16 v;
	switch (assoc) {
	case 2:
		return omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, ptr, lan) == OMCI_API_SUCCESS;
	case 10:
		if (!mib_me_find(mib, 329, ptr) && omcid_place_veip_fallback(mib, self, ptr, &v))
			ptr = v;
		return omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, ptr, lan) == OMCI_API_SUCCESS;
	case 3:
		*lan = 4;
		return true;
	case 0:
		if (!(bp = mib_me_find(mib, 47, ptr)))
			return false;
		return bp->data[3] == 1 ? omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, get_be16(bp->data + 4), lan) == OMCI_API_SUCCESS :
		       bp->data[3] == 11 && omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, get_be16(bp->data + 4), lan) == OMCI_API_SUCCESS;
	default:
		return false;
	}
}

/* the OLT gives LAN port `lan` a VLAN operation of its own, ME `cls` 0x`inst`: one there by the module's doing makes room */
static void olt_takes(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 lan)
{
	u32 key = 0;
	if (olt_holds(mib, lan, &key) || key >> 16 != 171 || (cls == 171 && (u16)key == inst))
		return;
	if (omcid_overlay_is_local(171, (u16)key))
		omcid_overlay_yield(ctx, mib, 171, (u16)key);
	else
		omcid_overlay_give_back(ctx, mib, 171, (u16)key);   /* the OLT's own ME there by R4: back where the OLT has it */
}

/* ... with a Create of the older ME 78 (G.988 9.3.12): the LAN its handler binds — association 0 / 10 the UNI and 11 the VEIP of
 * its own id, 3 a bridge port's. Refused for our table's sake, the OLT's operation was only stored */
void omcid_place_olt_78(struct omci_ctx *ctx, struct mib *mib, u16 inst, const u8 *content, u32 len)
{
	u32 lan = 0;
	if (!ctx || !mib || len < 7 || mib_me_find(mib, 78, inst))
		return;
	if (content[4] == 0 || content[4] == 10 ? ev_assoc_lan(ctx, mib, 0xffffu, 2, inst, &lan) :
	    content[4] == 11 ? omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, inst, &lan) == OMCI_API_SUCCESS :
	    content[4] == 3 && ev_assoc_lan(ctx, mib, 0xffffu, 0, (u16)get_be16(content + 5), &lan))
		olt_takes(ctx, mib, 78, inst, lan);
}

void omcid_place_olt_ev(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 inst, const u8 *content, u32 len)
{
	struct me *me = mib ? mib_me_find(mib, 171, inst) : NULL;
	u8 assoc;
	u16 ptr;
	u32 lan = 0, key = 0;
	if (!ctx || !mib)
		return;
	if (action == OMCI_ACT_CREATE) {
		if (len < 3)
			return;
		assoc = content[0];
		ptr = (u16)get_be16(content + 1);
	} else if (action == OMCI_ACT_SET && me && len >= 2) {
		/* a Set naming attribute 1 or 7: the values it brings over the ME's (attributes 1..7 in order: 1, 2, 2, 2, 1, 16, 2) */
		static const u8 sz[7] = { 1, 2, 2, 2, 1, 16, 2 };
		u16 mask = (u16)get_be16(content);
		u32 off = 2;
		if (!(mask & 0x8200u))
			return;
		assoc = (u8)olt_num(me, 1);   /* (the Set runs on the OLT's image: omcid_overlay_set_begin) */
		ptr = (u16)olt_num(me, 7);
		for (u8 a = 1; a <= 7; a++) {
			if (!(mask & (0x8000u >> (a - 1u))))
				continue;
			if (off + sz[a - 1] > len)
				return;
			if (a == 1)
				assoc = content[off];
			else if (a == 7)
				ptr = (u16)get_be16(content + off);
			off += sz[a - 1];
		}
	} else {
		return;
	}
	if (!ev_assoc_lan(ctx, mib, inst, assoc, ptr, &lan))
		return;
	if (olt_holds(mib, lan, &key)) {
		/* the only VEIP's own table: one there by the fallback gives the place up, as it would have been refused it afterwards */
		const struct me *h = key >> 16 == 171 && (u16)key != inst ? mib_me_find(mib, 171, (u16)key) : NULL;
		if (h && assoc == 10 && mib_me_find(mib, 329, ptr) && olt_num(h, 1) == 10 && !mib_me_find(mib, 329, (u16)olt_num(h, 7)))
			omcid_ev_leave(ctx, h->instance);
		return;
	}
	olt_takes(ctx, mib, 171, inst, lan);
}

void omcid_place_olt_bp(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 inst, const u8 *content, u32 len)
{
	static const u8 sz[4] = { 2, 1, 1, 2 };   /* ME 47 attributes 1-4 (omcid_me_bridge.c mbpcd_attrs) */
	struct me *me = mib ? mib_me_find(mib, 47, inst) : NULL;
	const struct omcid_ov *e;
	u8 tp;
	u16 ptr;
	if (!ctx || !mib)
		return;
	if (action == OMCI_ACT_CREATE) {
		if (len < 6)
			return;
		tp = content[3];
		ptr = (u16)get_be16(content + 4);
	} else if (action == OMCI_ACT_SET && me && len >= 2) {
		u16 mask = (u16)get_be16(content);
		u32 off = 2;
		if (!(mask & 0x3000u))
			return;
		tp = (u8)olt_num(me, 3);
		ptr = (u16)olt_num(me, 4);
		for (u8 a = 1; a <= 4; a++) {
			if (!(mask & (0x8000u >> (a - 1u))))
				continue;
			if (off + sz[a - 1] > len)
				return;
			if (a == 3)
				tp = content[off];
			else if (a == 4)
				ptr = (u16)get_be16(content + off);
			off += sz[a - 1];
		}
	} else {
		return;
	}
	if (tp != 6)
		return;
	for (u32 i = 0; (e = omcid_overlay_at(i)) != NULL; i++)
		if (e->op == OMCID_OV_LOCAL && e->cls == 47 && e->ident == (6u << 16 | ptr) && e->inst != inst) {
			omcid_overlay_yield(ctx, mib, 47, e->inst);
			return;
		}
}

/* has the OLT a VLAN table for VEIP `ptr` — by its id, or on a bridge port of it — in the MIB, or kept by the default policy because
 * the module refused its Create? */
static bool veip_has_table(struct mib *mib, u16 ptr)
{
	for (u8 kept = 0; kept < 2; kept++) {
		const struct me *e = kept ? omcid_accept_created_next(171, NULL) : olt_next(mib, 171, NULL);
		while (e) {
			u8 as = (u8)olt_num(e, 1);
			u16 p = (u16)olt_num(e, 7);
			const struct me *bp = as == 0 ? olt_find(mib, 47, p) : NULL;
			if ((as == 10 && p == ptr) || (bp && olt_num(bp, 3) == 11 && (u16)olt_num(bp, 4) == ptr))
				return true;
			e = kept ? omcid_accept_created_next(171, e) : olt_next(mib, 171, (struct me *)e);
		}
	}
	return false;
}

bool omcid_place_veip_fallback(struct mib *mib, u16 self, u16 ptr, u16 *veip)
{
	struct omci_ctx *c = M.ctx ? M.ctx : mib ? mib->ctx : NULL;
	struct me *v, *e;
	u32 n = 0, lan = 0, l;
	u16 only = 0;
	bool own;
	if (!mib)
		return false;
	for (v = mib_me_next(mib, 329, NULL); v; v = mib_me_next(mib, 329, v)) {
		only = v->instance;
		n++;
	}
	if (n != 1 || ptr == only)
		return false;
	/* the OLT's own values: an ext-VLAN ME the placement moved there (R4, R7) is this rule's effect, not a reason against it —
	 * read as the OLT's it refused the rule at the next compile, which then undid it, and so on at every write of the OLT's */
	/* a table on the UNI that shares the VEIP's LAN port has the port's one table too: where VEIP `ptr` has a table of its own the two
	 * cannot be one point's — it is a point the module lacks, and R5 lays its table over that one (or says why not) */
	own = c && veip_has_table(mib, ptr) && omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, only, &lan) == OMCI_API_SUCCESS;
	for (e = olt_next(mib, 171, NULL); e; e = olt_next(mib, 171, e)) {
		if (e->instance == self)
			continue;
		if (olt_num(e, 1) == 10 && (u16)olt_num(e, 7) == only)
			return false;
		if (own && olt_num(e, 1) == 2 && omci_map_index_get(c, OMCI_MAP_PPTPETHUNI, (u16)olt_num(e, 7), &l) == OMCI_API_SUCCESS &&
		    l == lan)
			return false;
	}
	*veip = only;
	return true;
}

/* ---- the compile ---- */
int omcid_place_compile(struct omci_ctx *ctx, const struct omcid_intent *in, u32 now_ms)
{
	static const struct omcid_intent none;
	struct mib *mib = ctx ? ctx->mib : NULL;
	int rc;
	if (!mib)
		return -1;
	if (!in)
		in = &none;
	omcid_place_reset();
	g_map.intent = *in;
	g_want.n = 0;
	memset(&g_own, 0, sizeof g_own);
	memset(&g_outer, 0, sizeof g_outer);
	memset(&g_nested, 0, sizeof g_nested);   /* (named again by place_intent_rows) */
	memset(&g_wrapped, 0, sizeof g_wrapped);   /* (named again by place_intent_rows) */
	(void)omcid_bridge_pmapper_resolve(ctx, mib);
	{
		u8 prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
		omcid_ev_ports_sync(ctx, mib);   /* (a table whose port the OLT moved holds the LAN's slot no longer) */
		omcid_mib_origin(mib, prev);
	}
	model_read(mib);
	M.ctx = ctx;
	M.reading = true;
	if (g_dec.valid && g_dec.gen != mib->gen)
		memset(&g_dec, 0, sizeof g_dec);   /* a MIB rebuilt: nothing of the last choice is there */
	/* nothing to place before the OLT made a bridge: the overlay is empty then (what was in force is undone) */
	if (M.has_p && olt_next(mib, 45, NULL)) {
		plan_read();
		plan_choose(in);
		place_lan();
		if (M.lan_rule != 5)
			place_ext_vlan();
		rows_read();
		if (M.lan_rule == 5)
			place_route_ev();   /* (after rows_read: P's rows are the copy's) */
		place_class_svc();                /* a service a class names joins the router's bridge (read by R8) */
		place_mc_attach();                /* TV281: a multicast GEM IW TP its service profile pointer attaches (read by the TV arm) */
		exit_read(in);                    /* R8, the exit rule: read from P's port as the OLT made it, ... */
		place_admit();                    /* ... placed before R9 and R8's rows (which then see the VIDs) */
		place_untag_choice(in);           /* R9: reported as the OLT (or the owner's uvlan) has it */
		place_intent_rows(in);
		m78_route_rows();                 /* R5 over a ME 78: the routed point's rows after the owner's */
		place_mgmt(in);
		place_r6();
		own_drops_r6();
		place_pass(in);                   /* R8: after the untagged row (its VID is not passed) and R6 (a port it binds is not) */
		note_r5();
		place_tv(in);                     /* R7's TV arm — last: it reads P's rows as every rule left them (R6's kept
						   * rows: what a join meets), adds none; realised after the overlay (tv_realise) */
	} else {
		snprintf(g_map.ut.why, sizeof g_map.ut.why, "%s", M.has_p ? "the OLT has set up no bridge yet" :
			 "the MIB file in use has no Ethernet UNI or VEIP for the router");
		if (in->has_untag || in->n_tr || in->mgmt_vid || in->has_mc) {
			conflict(7, "%s: the local intent waits for the OLT's bridge", M.has_p ? "no MAC bridge yet" :
				 "no router point (no PPTP UNI or VEIP in the MIB)");
			intent_why(in, M.has_p ? OMCID_PL_R_NO_BRIDGE : OMCID_PL_R_NO_ROUTER_POINT, "%s", M.has_p ?
				   "waiting: the OLT has set up no bridge yet" :
				   "not in force: the MIB file in use has no Ethernet UNI or VEIP for the router");
			mgmt_why(M.has_p ? OMCID_PL_R_NO_BRIDGE : OMCID_PL_R_NO_ROUTER_POINT, "%s", M.has_p ?
				 "waiting: the OLT has set up no bridge yet" :
				 "not in force: the MIB file in use has no Ethernet UNI or VEIP for the router");
		}
		if (in->has_mc)
			tv_why(M.has_p ? OMCID_PL_R_NO_BRIDGE : OMCID_PL_R_NO_ROUTER_POINT, "%s", M.has_p ?
			       "waiting: the OLT has set up no bridge yet" :
			       "not in force: the MIB file in use has no Ethernet UNI or VEIP for the router");
		/* (the TV checks' own dry verdict says so too — tv.json `choosable`) */
		(void)tv_cannot(M.has_p ? OMCID_PL_R_NO_BRIDGE : OMCID_PL_R_NO_ROUTER_POINT, "%s", M.has_p ?
				"the OLT has set up no bridge yet" : "the MIB file in use has no Ethernet UNI or VEIP for the router");
	}
	/* the choice R1 answers for from here (the realisation below asks it for every UNI-side port it writes) */
	{
		bool same = g_dec.valid && g_dec.has_pick && M.pick && g_dec.pick == M.pick->me && g_dec.bridge == M.pick->bridge;
		bool traffic = same && g_dec.traffic;
		g_dec.valid = true;
		g_dec.gen = mib->gen;
		g_dec.has_owner = M.has_lan;
		g_dec.owner = M.lan_me;
		g_dec.has_pick = M.pick && M.pick->svc;
		g_dec.pick = M.pick ? M.pick->me : 0;
		g_dec.bridge = M.pick ? M.pick->bridge : 0;
		g_dec.traffic = traffic;
	}
	rc = omcid_overlay_apply(ctx, mib, &g_want);
	ports_unread();
	if (rc < 0) {
		struct omcid_ov_refusal rf;
		if (omcid_overlay_refusal(&rf))
			conflict(rf.rule, "the overlay's %s of ME %u 0x%04x%s was refused (%d): the entries in force are listed in overlay[]",
				 rf.op == OMCID_OV_LOCAL ? "create" : rf.op == OMCID_OV_ROW ? "row" : "attribute", (unsigned)rf.cls,
				 (unsigned)rf.inst, rf.op == OMCID_OV_ATTR ? " (an attribute)" : "", rf.rc);
		else
			conflict(0, "a write of the overlay was refused: the entries in force are listed in overlay[]");
	}
	if (M.has_lan && M.lan_rule == 1 && (!g_bound.any || g_bound.gen != mib->gen || g_bound.bp != M.lan_me)) {
		struct me *bp = mib_me_find(mib, 47, M.lan_me);
		if (bp) {
			u8 prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
			if (omcid_me_refresh(ctx, mib, bp) != OMCI_MR_OK)
				conflict(1, "bridge port 0x%04x could not take the router's LAN port: its update was refused",
					 (unsigned)M.lan_me);
			omcid_mib_origin(mib, prev);
		}
	}
	{
		u8 prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
		omci_mcast_lan_owner_sync(ctx, mib);
		omcid_mib_origin(mib, prev);
	}
	/* the VLAN tables where the finished plan has them: one on a bridge port follows its port; the router port's row names the
	 * router point's own table — another table of the OLT's for the same LAN port may have written it since (the last one wins) */
	{
		u32 lan = 0;
		struct me *t;
		u8 prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
		omcid_ev_ports_sync(ctx, mib);
		t = M.has_p171 && p_lan(&lan) && omcid_ev_lan_runs(lan) != omci_ext_vlan_key(171, M.p171) ?
			    mib_me_find(mib, 171, M.p171) : NULL;
		if (t && omcid_me_update(ctx, mib, t, NULL, 0x8200u) != OMCI_MR_OK)
			conflict(4, "ext-VLAN 0x%04x could not take the router's LAN port: its update was refused", (unsigned)M.p171);
		omcid_mib_origin(mib, prev);
	}
	m78_realise(ctx, mib);      /* the owner's rows in the ME 78's own table (or out of it) */
	own_realise(ctx, mib);      /* the owner's rows first in P's ME 171 program (or no longer) */
	size_realise(ctx);
	tv_realise(ctx, mib, in);   /* the router's subscriber with the owner's TV controls (or its profile's back) */
	g_map.compiled = true;
	g_map.mib_gen = mib->gen;
	g_map.compiled_ms = now_ms;
	g_map.has_p = M.has_p;
	g_map.p_cls = M.p_cls;
	g_map.p_inst = M.p_inst;
	g_map.has_lan = M.has_lan;
	g_map.lan_bridge = M.lan_bridge;
	g_map.lan_port = M.lan_me;
	g_map.lan_rule = M.lan_rule;
	plan_describe();
	services();
	svc_stored();
	svc_video();
	tconts_outside();
	/* placed -> carried or not; not placed -> null (conflicts[] says why) */
	g_map.mgmt_placed = g_map.mgmt_placed && mgmt_in_force(in->mgmt_vid);
	g_map.mgmt_delivered = g_map.mgmt_placed ? (mgmt_carried(in->mgmt_vid) ? 1 : 0) : -1;
	local_judge(in);
	svc_columns(in);
	M.reading = false;
	return rc < 0 ? rc : (int)omcid_overlay_count();
}
