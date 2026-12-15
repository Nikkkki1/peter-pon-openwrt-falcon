/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_qos.h"
#include "omcid_olt.h"
#include "omcid_config.h"
#include "omcid_equip.h"
#include "omcid_oltreq.h"
#include "sysglue/omcid_rb.h"
#include "base/base.h"
#include <stdio.h>
#include <string.h>

static u32 q32(const u8 *d, u16 off)
{
	return (u32)d[off] << 24 | (u32)d[off + 1] << 16 | (u32)d[off + 2] << 8 | d[off + 3];
}

/* ================================================================================ 280 Traffic descriptor ===== */
static const struct me_attr td_attrs[] = {
	{ .number = 1, .size = 4, .offset = 0,  .readable = 1, .writable = 1, .name = "CIR" },
	{ .number = 2, .size = 4, .offset = 4,  .readable = 1, .writable = 1, .name = "PIR" },
	{ .number = 3, .size = 4, .offset = 8,  .readable = 1, .writable = 1, .name = "CBS" },
	{ .number = 4, .size = 4, .offset = 12, .readable = 1, .writable = 1, .name = "PBS" },
	{ .number = 5, .size = 1, .offset = 16, .readable = 1, .writable = 1, .name = "Colour mode" },
	{ .number = 6, .size = 1, .offset = 17, .readable = 1, .writable = 1, .name = "Ingress colour marking" },
	{ .number = 7, .size = 1, .offset = 18, .readable = 1, .writable = 1, .name = "Egress colour marking" },
	{ .number = 8, .size = 1, .offset = 19, .readable = 1, .writable = 1, .name = "Meter type" },
};

static u32 td_kbit_to_bytes(u32 kbit)
{
	u64 b = (u64)kbit * 125u;
	return b > 0xffffffffu ? 0xffffffffu : (u32)b;
}

static int td_program(struct omci_ctx *ctx, const struct me *me, bool kbit)
{
	const u8 *d = me->data;
	u32 cir = q32(d, 0), pir = q32(d, 4);
	if (kbit) {
		cir = td_kbit_to_bytes(cir);
		pir = td_kbit_to_bytes(pir);
	}
	return omci_api_traffic_descriptor_update(ctx, me->instance, cir, pir, q32(d, 8), q32(d, 12), d[16], d[17], d[18],
						  d[19]);
}

static const u8 HWTC[4] = { 'H', 'W', 'T', 'C' };
static struct omcid_td_unit g_tdu;   /* the decision the MIB's descriptors were last programmed under */
static bool g_tdu_set;               /* a decision was made since the MIB was built or reset (the documents: null until then) */

bool omcid_td_unit_rule(bool olt_known, const u8 *olt, u8 omcc, const u8 *onu, u32 largest, u8 *why)
{
	if (largest > OMCID_TD_KBIT_MAX) {   /* no kbit/s rate is that large: this OLT counts bytes (1 Gbit/s is 125,000,000) */
		*why = OMCID_TDU_WHY_TOO_LARGE;
		return false;
	}
	if (!olt_known) {
		*why = OMCID_TDU_WHY_DEFAULT;
		return false;
	}
	if (memcmp(olt, HWTC, 4)) {
		*why = OMCID_TDU_WHY_OTHER_OLT;
		return false;
	}
	if (omcc == 0x85u || omcc == 0xA0u) {
		*why = OMCID_TDU_WHY_HUAWEI_OMCC;
		return false;
	}
	if (omcc != 0x80u) {                    /* no line recorded at this version: the standard's unit (OPEN) */
		*why = OMCID_TDU_WHY_HUAWEI_OMCC_OPEN;
		return false;
	}
	if (memcmp(onu, HWTC, 4)) {   /* a Huawei OLT sends bytes/s to a PTIN ONT at 0x80 */
		*why = OMCID_TDU_WHY_HUAWEI_VENDOR;
		return false;
	}
	*why = OMCID_TDU_WHY_HUAWEI_KBIT;
	return true;
}

static u32 td_largest(const struct me *me)
{
	u32 c = q32(me->data, 0), p = q32(me->data, 4);
	return c > p ? c : p;
}

void omcid_td_unit_decide(struct omci_ctx *ctx, struct mib *mib, const struct me *extra, struct omcid_td_unit *u)
{
	struct omcid_olt_id olt;
	struct me *g, *x = NULL;
	u8 why = OMCID_TDU_WHY_DEFAULT;
	bool k;
	memset(u, 0, sizeof *u);
	memset(u->onu, ' ', sizeof u->onu);
	u->omcc = omcid_omcc_presented();
	if (mib && (g = mib_me_find(mib, 256, 0)) != NULL)
		memcpy(u->onu, g->data, 4);           /* ONU-G attr 1: what the OLT reads */
	omcid_olt_named(mib, &olt, NULL);         /* (this MIB session's: blank until the OLT's OLT-G Set names a vendor) */
	u->olt_known = olt.known;
	if (olt.known)
		memcpy(u->olt, olt.vendor, 4);
	while (mib && (x = mib_me_next(mib, 280, x)) != NULL)
		if (td_largest(x) > u->largest)
			u->largest = td_largest(x);
	if (extra && td_largest(extra) > u->largest)
		u->largest = td_largest(extra);
	if (ctx && ctx->iop_by == OMCID_IOP_BY_OWNER && omcid_iop_isset(ctx, 0x10u)) {   /* the owner's switch wins */
		u->by = OMCID_TDU_BY_OWNER;
		u->why = OMCID_TDU_WHY_STATED;
		u->kbit = true;
		return;
	}
	k = omcid_td_unit_rule(u->olt_known, u->olt, u->omcc, u->onu, u->largest, &why);
	if (why != OMCID_TDU_WHY_DEFAULT) {               /* what the line shows */
		u->by = OMCID_TDU_BY_LINE;
		u->why = why;
		u->kbit = k;
		return;
	}
	if (ctx && ctx->iop_by == OMCID_IOP_BY_MODEL && omcid_iop_isset(ctx, 0x10u)) {   /* the model's statement */
		u->by = OMCID_TDU_BY_MODEL;
		u->why = OMCID_TDU_WHY_STATED;
		u->kbit = true;
		return;
	}
	u->by = OMCID_TDU_BY_DEFAULT;                     /* G.988: bytes per second */
	u->why = OMCID_TDU_WHY_DEFAULT;
}

/* decide (extra: the descriptor being created or set — perhaps not listed yet); a changed unit re-programs every other
 * descriptor of mib at once and says so in one log line */
static void tdu_refresh(struct omci_ctx *ctx, struct mib *mib, const struct me *extra)
{
	struct omcid_td_unit u;
	struct me *x = NULL;
	bool flip;
	char t[160];
	omcid_td_unit_decide(ctx, mib, extra, &u);
	flip = u.kbit != g_tdu.kbit;
	g_tdu = u;
	g_tdu_set = true;
	if (!flip)
		return;
	omcid_td_unit_text(&u, t, sizeof t);
	omcid_oltreq_log(OMCID_LOG_NOTICE, "The OLT's speed limits are read in %s from now on: %s",
			 u.kbit ? "kbit/s" : "bytes per second", t);
	while (mib && (x = mib_me_next(mib, 280, x)) != NULL)
		if (x != extra && td_program(ctx, x, u.kbit) != 0)
			omcid_oltreq_log(OMCID_LOG_NOTICE, "Traffic descriptor 0x%04x could not be re-programmed in the new unit",
					 x->instance);
}

void omcid_td_unit_refresh(struct omci_ctx *ctx, struct mib *mib)
{
	tdu_refresh(ctx, mib, NULL);
}

const struct omcid_td_unit *omcid_td_unit_now(void)
{
	return &g_tdu;
}

u32 omcid_td_kbit(u32 rate, bool kbit)
{
	return kbit ? rate : (u32)((u64)rate * 8u / 1000u);
}

const char *omcid_td_unit_by_name(u8 by)
{
	static const char *const N[] = { "default", "model", "line", "owner" };
	return by < ARRAY_LEN(N) ? N[by] : "default";
}

const char *omcid_td_unit_why_name(u8 why)
{
	static const char *const N[] = { "default", "stated", "huawei_kbit", "huawei_omcc", "huawei_omcc_open", "huawei_vendor",
					 "other_olt", "too_large" };
	return why < ARRAY_LEN(N) ? N[why] : "default";
}

static void vid4(const u8 *v, char *out)   /* a vendor id as text: its printable bytes, '?' for any other */
{
	for (u32 i = 0; i < 4u; i++)
		out[i] = (v[i] > 0x20u && v[i] < 0x7fu) ? (char)v[i] : '?';
	out[4] = 0;
}

void omcid_td_unit_text(const struct omcid_td_unit *u, char *out, u32 cap)
{
	char o[5], n[5];
	vid4(u->olt, o);
	vid4(u->onu, n);
	switch (u->why) {
	case OMCID_TDU_WHY_HUAWEI_KBIT:
		snprintf(out, cap, "the OLT names itself Huawei and the module presents a Huawei ONT (HWTC) at OMCC 0x80: a Huawei OLT "
			 "sends kbit/s to it");
		break;
	case OMCID_TDU_WHY_HUAWEI_VENDOR:
		if (!memcmp(u->onu, "PTIN", 4))
			snprintf(out, cap, "the OLT names itself Huawei and the module presents a PTIN ONT at OMCC 0x80: a Huawei OLT sends "
				 "bytes per second to it");
		else
			snprintf(out, cap, "the OLT names itself Huawei and the module presents an ONT of another maker (%s) at OMCC 0x80: "
				 "bytes per second, recorded only for PTIN on one OLT", n);
		break;
	case OMCID_TDU_WHY_HUAWEI_OMCC:
		snprintf(out, cap, "the OLT names itself Huawei, OMCC 0x%02x: a Huawei OLT sends bytes per second there", u->omcc);
		break;
	case OMCID_TDU_WHY_HUAWEI_OMCC_OPEN:
		snprintf(out, cap, "the OLT names itself Huawei, OMCC 0x%02x: no line is recorded at this version, so the standard's unit "
			 "(not yet proven)", u->omcc);
		break;
	case OMCID_TDU_WHY_OTHER_OLT:
		snprintf(out, cap, "the OLT (%s) is not Huawei's (the standard's unit)", o);
		break;
	case OMCID_TDU_WHY_TOO_LARGE:
		snprintf(out, cap, "the OLT sent a limit of %u, too large to be kbit/s", u->largest);
		break;
	case OMCID_TDU_WHY_STATED:
		snprintf(out, cap, "%s", u->by == OMCID_TDU_BY_OWNER ? "set by the owner (the compatibility switch of the custom profile)"
			 : "stated by the model in force");
		break;
	default:
		snprintf(out, cap, "the OLT has not named itself yet (the standard's unit)");
		break;
	}
}

void omcid_td_unit_render(const struct omcid_rb_ops *rb, const char *name)
{
	const struct omcid_td_unit *u = &g_tdu;
	char t[160], v[5];
	if (!g_tdu_set) {   /* nothing decided since the MIB was built or reset: no OLT has named itself, no descriptor came */
		rb->null(rb->u, name);
		return;
	}
	rb->table_open(rb->u, name);
	rb->str(rb->u, "unit", u->kbit ? "kbit" : "bytes");
	rb->str(rb->u, "by", omcid_td_unit_by_name(u->by));
	rb->str(rb->u, "why", omcid_td_unit_why_name(u->why));
	omcid_td_unit_text(u, t, sizeof t);
	rb->str(rb->u, "text", t);
	if (u->olt_known) {
		vid4(u->olt, v);
		rb->str(rb->u, "olt_vendor", v);
	} else {
		rb->null(rb->u, "olt_vendor");
	}
	vid4(u->onu, v);
	rb->str(rb->u, "onu_vendor", v);
	rb->u32(rb->u, "omcc", u->omcc);
	rb->u32(rb->u, "largest", u->largest);
	rb->table_close(rb->u);
}

static enum omci_result td_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	tdu_refresh(ctx, mib, me);   /* (this descriptor's unit; the others re-programmed when it changed) */
	return td_program(ctx, me, g_tdu.kbit) ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}


/* ================================================================================= 278 Traffic scheduler ===== */
static const struct me_attr ts_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 0, .name = "T-CONT pointer" },
	{ .number = 2, .size = 2, .offset = 2, .readable = 1, .writable = 0, .name = "Traffic scheduler pointer" },
	{ .number = 3, .size = 1, .offset = 4, .readable = 1, .writable = 0, .name = "Policy" },
	{ .number = 4, .size = 1, .offset = 5, .readable = 1, .writable = 1, .name = "Priority/weight" },
};

static enum omci_result ts_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	u16 t = get_be16(data), s = get_be16(data + 2);
	(void)me;
	if ((u16)(t - 1u) < 0xfffeu && !mib_me_find(mib, 262, t))
		*exec_mask |= 0x8000u;
	if ((u16)(s - 1u) < 0xfffeu && !mib_me_find(mib, 278, s))
		*exec_mask |= 0x4000u;
	return OMCI_MR_OK;
}

static enum omci_result ts_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	int rc;
	(void)mib;
	if (!(me->flags & OMCI_ME_F_INITIALIZED)) {
		rc = omci_api_traffic_scheduler_create(ctx, me->instance, get_be16(d), get_be16(d + 2), d[4], d[5]);
		me->flags |= OMCI_ME_F_INITIALIZED;
	} else {
		rc = omci_api_traffic_scheduler_update(ctx, me->instance, get_be16(d), get_be16(d + 2), d[4], d[5]);
	}
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* =================================================================================== 277 Priority queue ===== */
static const struct me_attr pq_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 0, .name = "Queue configuration option" },
	{ .number = 2,  .size = 2, .offset = 1,  .readable = 1, .writable = 0, .name = "Maximum queue size" },
	{ .number = 3,  .size = 2, .offset = 3,  .readable = 1, .writable = 1, .name = "Allocated queue size" },
	{ .number = 4,  .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Discard-block counter reset interval" },
	{ .number = 5,  .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Threshold value for discarded blocks due to buffer overflow" },
	{ .number = 6,  .size = 4, .offset = 9,  .readable = 1, .writable = 1, .name = "Related port" },
	{ .number = 7,  .size = 2, .offset = 13, .readable = 1, .writable = 1, .name = "Traffic scheduler pointer" },
	{ .number = 8,  .size = 1, .offset = 15, .readable = 1, .writable = 1, .name = "Weight" },
	{ .number = 9,  .size = 2, .offset = 16, .readable = 1, .writable = 1, .name = "Back pressure operation" },
	{ .number = 10, .size = 4, .offset = 18, .readable = 1, .writable = 1, .name = "Back pressure time" },
	{ .number = 11, .size = 2, .offset = 22, .readable = 1, .writable = 1, .name = "Back pressure occur queue threshold" },
	{ .number = 12, .size = 2, .offset = 24, .readable = 1, .writable = 1, .name = "Back pressure clear queue threshold" },
	{ .number = 13, .size = 8, .offset = 26, .readable = 1, .writable = 1, .name = "Packet drop queue thresholds" },
	{ .number = 14, .size = 2, .offset = 34, .readable = 1, .writable = 1, .name = "Packet drop max_p" },
	{ .number = 15, .size = 1, .offset = 36, .readable = 1, .writable = 1, .name = "Queue drop w_q" },
	{ .number = 16, .size = 1, .offset = 37, .readable = 1, .writable = 1, .name = "Drop precedence colour marking" },
};

static u16 pq_upd_mask = 0xFFFFu;

static void pq_params(const u8 *d, struct omci_pq_params *p)
{
	p->discard_block_cnt_reset_interval = get_be16(d + 5);
	p->discard_block_thr = get_be16(d + 7);
	p->weight = d[15];
	p->back_pressure_oper = get_be16(d + 16);
	p->back_pressure_time = q32(d, 18);
	p->back_pressure_occur_thr = get_be16(d + 22);
	p->back_pressure_clear_thr = get_be16(d + 24);
	p->green_min = get_be16(d + 26);
	p->green_max = get_be16(d + 28);
	p->yellow_min = get_be16(d + 30);
	p->yellow_max = get_be16(d + 32);
	p->prob_green = d[34];
	p->prob_yellow = d[35];
	p->avg_coef = d[36];
	p->dpcm = d[37];
}

static void pq_dpcm_refresh(struct omci_ctx *ctx, struct mib *mib, u16 me_id, u32 related_port, u8 dpcm)
{
	bool up = (me_id >> 15) != 0;
	u8 lan = 0, end = 3;
	struct me *bp[128];
	u32 n = 0;
	if (!up) {
		if (omci_api_uni2lan(ctx, (u16)(related_port >> 16), &lan) != 0)
			return;
		end = lan;
	}
	for (; lan <= end; lan++)
		if (omci_api_priority_queue_drop_precedence_color_marking_set(ctx, up ? 1u : 2u, lan, dpcm) != 0)
			return;
	for (struct me *m = mib_me_next(mib, 47, NULL); m; m = mib_me_next(mib, 47, m)) {
		bp[n++] = m;
		if (n >= 128u)
			return;   /* the walker's -1 at 128 aborts the walk: no refresh */
	}
	for (u32 i = 0; i < n; i++)
		(void)omcid_me_refresh(ctx, mib, bp[i]);   /* me_refresh; "Refresh error %d" only logged */
}

static enum omci_result pq_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 *d = me->data;
	struct omci_pq_params p;
	int rc;
	if (!(me->flags & OMCI_ME_F_INITIALIZED)) {
		pq_params(d, &p);
		rc = omci_api_priority_queue_create(ctx, me->instance, q32(d, 9), get_be16(d + 13), &p);
		me->flags |= OMCI_ME_F_INITIALIZED;
	} else {
		if (get_be16(d + 13) == 0)
			d[15] = 0;
		pq_params(d, &p);
		rc = omci_api_priority_queue_update(ctx, me->instance, &p);
	}
	if (omcid_omcc_isset(ctx, 1020u) && (pq_upd_mask & 0x0001u))
		pq_dpcm_refresh(ctx, mib, me->instance, q32(d, 9), d[37]);
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

static enum omci_result pq_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	pq_upd_mask = req->content_len >= 2 ? (u16)((u32)req->content[0] << 8 | req->content[1]) : 0u;
	r = dp_set(ctx, mib, me, req, rsp);
	pq_upd_mask = 0xFFFFu;
	return r;
}

static enum omci_result pq_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			       const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	u16 mask, failed = 0;
	u32 used = 0, max;
	if (req->content_len < 2)
		return omci_generic_get(ctx, mib, me, req, rsp);
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	tmp = *me;
	for (u8 a = 1; a <= 16; a++) {          /* one whole-ME read per requested attribute that fits */
		const struct me_attr *at = NULL;
		bool bad = false;
		if (!(mask & (0x8000u >> (a - 1))))
			continue;
		for (u8 i = 0; i < me->cls->nattr; i++)
			if (me->cls->attrs[i].number == a)
				at = &me->cls->attrs[i];
		if (at && used + at->size > max)   /* an attribute the class lacks: size 0, still read (omcid_get_read_count) */
			break;
		for (u8 n = 2; n <= 3; n++) {
			u16 v = 0;
			if (omci_api_priority_queue_alloc_size_get(ctx, me->instance, &v) != 0) {
				bad = true;
				break;
			}
			tmp.data[n == 2 ? 1 : 3] = (u8)(v >> 8);
			tmp.data[n == 2 ? 2 : 4] = (u8)v;
		}
		if (bad)
			failed |= (u16)(0x8000u >> (a - 1));
		else
			used += at ? at->size : 0u;
	}
	return omci_generic_get_failed(ctx, mib, &tmp, req, rsp, failed);
}

static int pq_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	(void)mib;
	for (u8 n = 2; n <= 3; n++) {
		u16 v = 0;
		if (omci_api_priority_queue_alloc_size_get(ctx, me->instance, &v) != 0)
			continue;
		data[n == 2 ? 1 : 3] = (u8)(v >> 8);
		data[n == 2 ? 2 : 4] = (u8)v;
	}
	return 0;
}

/* ================================================================================ shutdowns (ctx-carrying) == */
void omcid_qos_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)omcid_qos_me_shutdown(ctx, mib, me);
}

enum omci_result omcid_qos_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	int rc;
	switch (me->class_id) {
	case 262: return omcid_tcont_shutdown(ctx, mib, me);
	case 268: return omcid_gemctp_shutdown(ctx, mib, me);
	case 277: rc = omci_api_priority_queue_destroy(ctx, me->instance); break;
	case 278: rc = omci_api_traffic_scheduler_destroy(ctx, me->instance); break;
	case 280: rc = omci_api_traffic_descriptor_destroy(ctx, me->instance); break;
	default:  return OMCI_MR_UNKNOWN_ME;
	}
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_pq = {
	.class_id = 277, .name = "Priority queue",
	.attrs = pq_attrs, .nattr = (u8)ARRAY_LEN(pq_attrs), .data_size = 38,
	.sbc_mask = 0,   /* ONU-created from the MIB template (no 'S' in the model) */
	.update = pq_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.data_read = pq_data_read,
	.actions = {
		[OMCI_ACT_GET] = pq_get,
		[OMCI_ACT_SET] = pq_set,
	},
};

static const struct me_class me_ts = {
	.class_id = 278, .name = "Traffic scheduler",
	.attrs = ts_attrs, .nattr = (u8)ARRAY_LEN(ts_attrs), .data_size = 6,
	.sbc_mask = 0,   /* ONU-created from the MIB template */
	.validate = ts_validate,
	.update = ts_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.actions = {
		[OMCI_ACT_GET] = omci_generic_get,
		[OMCI_ACT_SET] = dp_set,
	},
};

static const struct me_class me_td = {
	.class_id = 280, .name = "Traffic descriptor",
	.attrs = td_attrs, .nattr = (u8)ARRAY_LEN(td_attrs), .data_size = 20,
	.sbc_mask = 0xFF00,   /* set-by-create attrs 1-8 (DATA: model prop 'S') */
	.update = td_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class *const qos_classes[] = { &me_pq, &me_ts, &me_td };

static void qos_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(&g_tdu, 0, sizeof g_tdu);
	g_tdu_set = false;
}

/* registered, not auto-instantiated; its state lives in ctx->api.qos (emptied by the base group's MIB-Reset hook) and the unit's
 * decision (qos_reset) */
static const struct omcid_group qos_group = { "qos", qos_classes, (u32)ARRAY_LEN(qos_classes), NULL, 0, qos_reset };
OMCID_GROUP(qos_group);
