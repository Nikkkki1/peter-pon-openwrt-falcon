/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_table.h"
#include "omcid_loopdet.h"
#include "omcid_alarm.h"
#include "omcid_lct.h"
#include "omcid_qos.h"
#include "omcid_uni.h"     /* FIO_LAN_PORT_ENABLE / _DISABLE */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

#define LD_CLASS   65528u
#define LD_ROWS    4u
#define LD_ROW_LEN 7u

struct ld_tmr { u32 id; u64 due; };
struct ld_row {
	u8  e[LD_ROW_LEN];
	u16 freq;
	struct ld_tmr send;     /* node+8: the packet-send timer */
	struct ld_tmr rec;      /* node+12: the recovery timer */
};
static struct ld_state {
	bool used;
	u32 n;
	struct ld_row row[LD_ROWS];
} g_ld;
static u32 g_ld_tid;        /* our timer ids (never 0) */
static u64 g_ld_now;        /* the last tick's time (the clock when ctx has none) */


static u64 ld_now(const struct omci_ctx *ctx)
{
	return ctx && ctx->run.now_ms ? ctx->run.now_ms() : g_ld_now;
}

static void tmr_arm(const struct omci_ctx *ctx, struct ld_tmr *t, u32 ms)
{
	if (++g_ld_tid == 0)
		g_ld_tid = 1;
	t->id = g_ld_tid;
	t->due = ld_now(ctx) + ms;
	if (t->due == 0)
		t->due = 1;
}

static void tmr_remove(struct ld_tmr *t)
{
	t->id = 0;
	t->due = 0;
}

static u32 send_period(u16 freq)
{
	u32 p;
	if (!freq)
		return 1000u;
	p = 1000u / freq;
	return p < 50u ? 50u : p;
}

/* ================================================================================================ omci_api == */
static int ld_api_create(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_table_entry e;
	(void)me_id;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_EXC_ETHERTYPE;
	e.index = 1;
	((u8 *)e.data)[0] = (u8)(OMCID_LOOPDET_ETHERTYPE >> 8);   /* entry byte 16, big-endian */
	((u8 *)e.data)[1] = (u8)OMCID_LOOPDET_ETHERTYPE;
	return omci_api_table_write(ctx, 2, &e);
}

static int ld_api_update(struct omci_ctx *ctx, u16 me_id, u16 uni_me_id, u32 enable, u32 autosd)
{
	u32 lan = 0, c[3];
	int rc;
	(void)me_id;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, uni_me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lan_exception_setup(ctx, (u8)lan, 0, 0x200000u, 0, 0, 0);
	if (rc != 0)
		return rc;
	c[0] = lan;
	c[1] = enable != 0;
	c[2] = autosd != 0;
	return omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_DETECTION_CFG_SET, c, (u32)sizeof c);
}

static int ld_api_packet_send(struct omci_ctx *ctx, u16 me_id, u16 svlan, u16 cvlan, u16 uni_me_id)
{
	struct { u32 lan; u16 svlan, cvlan; } p;
	u32 lan = 0;
	int rc;
	(void)me_id;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, uni_me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	p.lan = lan;
	p.svlan = svlan;
	p.cvlan = cvlan;
	return omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_DETECTION_PKT_SEND, &p, 8u);
}

static int ld_api_uni_port_enable(struct omci_ctx *ctx, u16 uni_me_id, u8 enable)
{
	u8 lport = 0;
	u32 w;
	int rc = omci_api_uni2lan(ctx, uni_me_id, &lport);
	if (rc != 0)
		return rc;
	w = lport;
	return omci_api_issue(ctx, enable ? OMCID_IOC_LAN_PORT_ENABLE : OMCID_IOC_LAN_PORT_DISABLE, &w, 4u);
}

/* ===================================================================================== the class hooks == */
static enum omci_result ld_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	u16 a2 = get_be16(d + 4), a3 = get_be16(d + 6);
	(void)mib; (void)me;
	if (a2 != 2 && a2 != 1)
		*exec |= 0x4000u;
	if (a3 != 0 && a3 != 1)
		*exec |= 0x2000u;
	return OMCI_MR_OK;
}

static enum omci_result ld_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *d, u16 mask)
{
	u32 enable, autosd;
	if (!g_ld.used)
		return OMCI_MR_PROC_ERR;
	if (mask & 0x0400u) {
		const u8 *row = d + 12;
		bool found = false;
		if (row[0] >= 4u)
			return OMCI_MR_PARAM_ERR;
		if (!mib_me_find(mib, 11, get_be16(row + 1)))
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < g_ld.n; i++)
			if (g_ld.row[i].e[0] == row[0]) {
				memcpy(g_ld.row[i].e, row, LD_ROW_LEN);
				found = true;
			}
		if (!found && g_ld.n < LD_ROWS) {
			memset(&g_ld.row[g_ld.n], 0, sizeof g_ld.row[0]);
			memcpy(g_ld.row[g_ld.n].e, row, LD_ROW_LEN);
			g_ld.n++;
		}
	}
	for (u32 i = 0; i < g_ld.n; i++)
		g_ld.row[i].freq = get_be16(d + 8);
	enable = get_be16(d + 4) == 2;
	autosd = get_be16(d + 6) == 1;
	for (u32 i = 0; i < g_ld.n; i++) {
		struct ld_row *r = &g_ld.row[i];
		if (ld_api_update(ctx, me->instance, get_be16(r->e + 1), enable, autosd) != 0)
			return OMCI_MR_PROC_ERR;
		if (enable && r->freq) {
			if (!r->send.id)
				tmr_arm(ctx, &r->send, send_period(r->freq));
		} else if (r->send.id) {
			tmr_remove(&r->send);
		}
	}
	return OMCI_MR_OK;
}

static enum omci_result ld_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	(void)ctx; (void)mib; (void)me;
	if (attr != 6)
		return OMCI_MR_PARAM_ERR;
	*size = 0;
	for (u32 i = 0; i < g_ld.n && *size + LD_ROW_LEN <= cap; i++) {
		memcpy(buf + *size, g_ld.row[i].e, LD_ROW_LEN);
		*size += LD_ROW_LEN;
	}
	return OMCI_MR_OK;
}

static const struct omci_tbl_class ld_tbl = { .tbl_mask = 0x0400, .copy = ld_copy, .update = NULL, .ops = NULL };

static enum omci_result ld_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data, u16 *exec)
{
	u8 img[OMCID_ME_DATA_MAX];
	enum omci_result r;
	u16 v = 0;
	if (me->instance != 0)
		return OMCI_MR_PROC_ERR;
	memset(&g_ld, 0, sizeof g_ld);
	g_ld.used = true;
	memset(img, 0, sizeof img);
	if (init_data)
		memcpy(img, init_data, 19);
	(void)ld_validate(mib, me, img, &v);
	if (v & 0xf800u) {
		*exec = (u16)(v & 0xf800u);
		return OMCI_MR_PARAM_ERR;
	}
	r = ld_update(ctx, mib, me, img, 0xf800u);
	if (r != OMCI_MR_OK)
		return r;
	memcpy(me->data, img, 19);
	if (ld_api_create(ctx, me->instance) != 0)
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}

static enum omci_result ld_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u16 exec = 0;
	return ld_init(ctx, mib, me, init_data, &exec);
}

static enum omci_result ld_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 d[OMCID_ME_DATA_MAX];
	u16 exec = 0;
	enum omci_result r;
	me_validate_fn vf = omcid_class_validate(me->cls);
	memcpy(d, me->data, sizeof d);
	dp_sbc_parse(me->cls, req, d);
	if (vf) {
		u16 v = 0;
		if (vf(mib, me, d, &v) != OMCI_MR_OK) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
			return OMCI_MR_PROC_ERR;
		}
		v &= dp_sbc_layout(me->cls);   /* (the attributes the Create's content carried) */
		if (v) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PARAM_ERR, v);
			return OMCI_MR_PARAM_ERR;
		}
	}
	r = ld_init(ctx, mib, me, d, &exec);
	if (r == OMCI_MR_PROC_ERR && me->instance != 0)
		r = OMCI_MR_PARAM_ERR;   /* the init's -12 (instance != 0) -> 3 */
	if (r != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, r, exec);
		return r;
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void ld_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx; (void)mib;
	if (me->instance != 0)
		return;
	memset(&g_ld, 0, sizeof g_ld);
}

static enum omci_result ld_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)req;
	return dp_delete_common(mib, me, rsp);
}

/* ======================================================================== timers and the loop event == */
static void ld_send_due(struct omci_ctx *ctx, struct ld_row *r)
{
	if (ld_api_packet_send(ctx, 0, get_be16(r->e + 3), get_be16(r->e + 5), get_be16(r->e + 1)) != 0)
		return;
	if (r->send.id)
		tmr_arm(ctx, &r->send, send_period(r->freq));
}

static void ld_recovery_due(struct omci_ctx *ctx, struct ld_row *r)
{
	struct mib *mib = ctx->mib;
	struct me *uni, *me;
	u8 a2[2];
	mib_lock(mib);
	r->rec.id = 0;
	uni = mib_me_find(mib, 11, get_be16(r->e + 1));
	if (!uni || omcid_me_refresh(ctx, mib, uni) != OMCI_MR_OK)
		goto out;
	me = mib_me_find(mib, LD_CLASS, 0);
	if (!me || omcid_me_attr_get(ctx, mib, me, 2, a2, 2) != 0)
		goto out;
	if (omcid_alarm_set(ctx, me, r->e[0], false) < 0)
		goto out;
	if (get_be16(a2))
		tmr_arm(ctx, &r->send, send_period(r->freq));
out:
	mib_unlock(mib);
}

void omcid_loopdet_tick(struct omci_ctx *ctx, u64 now_ms)
{
	g_ld_now = now_ms;
	if (!ctx || !ctx->mib || !g_ld.used)
		return;
	for (u32 i = 0; i < g_ld.n && g_ld.used; i++) {
		struct ld_row *r = &g_ld.row[i];
		if (r->send.due && now_ms >= r->send.due) {
			r->send.due = 0;
			ld_send_due(ctx, r);
		}
		if (g_ld.used && r->rec.due && now_ms >= r->rec.due) {
			r->rec.due = 0;
			ld_recovery_due(ctx, r);
		}
	}
}

u64 omcid_loopdet_next_deadline(void)
{
	u64 d = 0;
	if (!g_ld.used)
		return 0;
	for (u32 i = 0; i < g_ld.n; i++) {
		if (g_ld.row[i].send.due && (!d || g_ld.row[i].send.due < d))
			d = g_ld.row[i].send.due;
		if (g_ld.row[i].rec.due && (!d || g_ld.row[i].rec.due < d))
			d = g_ld.row[i].rec.due;
	}
	return d;
}

int omcid_loopdet_event(struct omci_ctx *ctx, u16 instance, u16 uni_me_id)
{
	struct mib *mib;
	struct me *me;
	struct ld_row *r = NULL;
	u8 a3[2], a5[2];
	int rc = 0;
	if (!ctx || !ctx->mib)
		return -3;
	mib = ctx->mib;
	mib_lock(mib);
	me = mib_me_find(mib, LD_CLASS, instance);
	if (!me || !g_ld.used)
		goto out;
	for (u32 i = 0; i < g_ld.n && !r; i++)
		if (get_be16(g_ld.row[i].e + 1) == uni_me_id)
			r = &g_ld.row[i];
	if (!r)
		goto out;
	if (omcid_me_attr_get(ctx, mib, me, 3, a3, 2) != 0) {
		rc = -1;
		goto out;
	}
	if (get_be16(a3) != 1)
		goto out;
	rc = omcid_alarm_set(ctx, me, r->e[0], true);
	if (rc < 0)
		goto out;
	rc = 0;
	if (omcid_me_attr_get(ctx, mib, me, 5, a5, 2) != 0) {
		rc = -1;
		goto out;
	}
	if (r->send.id)
		tmr_remove(&r->send);
	if (ld_api_uni_port_enable(ctx, uni_me_id, 0) != 0) {
		rc = -13;
		goto out;
	}
	if (get_be16(a5)) {
		if (r->rec.id)
			tmr_remove(&r->rec);
		tmr_arm(ctx, &r->rec, (u32)get_be16(a5) * 1000u);
	}
out:
	mib_unlock(mib);
	return rc;
}

/* ================================================================================================ the class == */
static const struct me_attr ld_attrs[] = {
	{ .number = 1, .size = 4, .offset = 0,  .readable = 1, .writable = 0, .name = "Operator id" },
	{ .number = 2, .size = 2, .offset = 4,  .readable = 1, .writable = 1, .name = "Loop detection management" },
	{ .number = 3, .size = 2, .offset = 6,  .readable = 1, .writable = 1, .name = "Loop port down" },
	{ .number = 4, .size = 2, .offset = 8,  .readable = 1, .writable = 1, .name = "Loop detection message frequency" },
	{ .number = 5, .size = 2, .offset = 10, .readable = 1, .writable = 1, .name = "Loop recovery interval" },
	{ .number = 6, .size = 7, .offset = 12, .readable = 1, .writable = 1, .name = "Port and VLAN table" },
};

static const struct me_class me_loopdet = {
	.class_id = LD_CLASS, .name = "ONU loop detection",
	.attrs = ld_attrs, .nattr = (u8)ARRAY_LEN(ld_attrs), .data_size = 19,
	.sbc_mask = 0xf800,   /* attrs 1-5 (model prop 'S') */
	.validate = ld_validate,
	.tbl = &ld_tbl,
	.init_ex = ld_init_ex,
	.update_ex = ld_update,
	.shutdown_ex = ld_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = ld_create,
		[OMCI_ACT_DELETE] = ld_delete,
		[OMCI_ACT_SET]    = omci_tbl_set,
		[OMCI_ACT_GET]    = omci_tbl_get,
	},
};

static const struct me_class *const loopdet_classes[] = { &me_loopdet };

static void loopdet_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(&g_ld, 0, sizeof g_ld);
}

static const struct omcid_group loopdet_group = {
	"loopdet", loopdet_classes, (u32)ARRAY_LEN(loopdet_classes), NULL, 0, loopdet_reset
};
OMCID_GROUP(loopdet_group);
