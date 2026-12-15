/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_misc.h"
#include "omcid_config.h"  /* the LOID pair from the configuration */
#include "omcid_table.h"  /* Set-table (29) on 49 / 301 through the generic framework */
#include "omcid_pool.h"     /* the tables past the static parts */
#include "omcid_oltreq.h"   /* the OLT's LOID verdict, recorded and said */
#include "omcid_persona.h"  /* the model's bytes in the module's own companions (79 / 48 / 49 / 50, 303 / 304) */
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>


struct misc_cls {
	u16 class_id;
	void (*hook)(struct mib *mib, const struct me *me, u8 *data);   /* constant / computed get hooks, applied to a copy */
	/* a table attribute's Set (49 attr 1, 301 attr 5); OMCI_MR_OK or the Set's failure result */
	enum omci_result (*tbl_set)(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, const u8 *val);
};
static const struct misc_cls *misc_cls_of(u16 class_id);

static u16 tbl_mask_of(const struct me *me) { return me->cls && me->cls->tbl ? me->cls->tbl->tbl_mask : 0; }

static bool misc_hook_read(struct mib *mib, const struct me *me, u8 *data)
{
	const struct misc_cls *mc = misc_cls_of(me->class_id);
	if (!mc || !mc->hook)
		return false;
	mc->hook(mib, me, data);
	omcid_persona_companion_present(mib, me, data);
	return true;
}

static enum omci_result misc_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	if (req->content_len >= 2 && omci_tbl_get_attr(mib, me, get_be16(req->content)))
		return omci_tbl_get(ctx, mib, me, req, rsp);
	tmp = *me;
	if (misc_hook_read(mib, me, tmp.data))
		return omci_generic_get(ctx, mib, &tmp, req, rsp);
	return omci_generic_get(ctx, mib, me, req, rsp);
}

static enum omci_result misc_set_tbl(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct misc_cls *mc = misc_cls_of(me->class_id);
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask;
	enum omci_result result = OMCI_MR_OK;
	if (!mc) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, 0);
		return OMCI_MR_PARAM_ERR;
	}
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &result))
		return result;
	if (omcid_me_changed(me, stage, mask) == 0) {        /* is_data_updated false: 0, no validate, no update */
		omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);
		mib_data_sync_bump(mib);
		return OMCI_MR_OK;
	}
	if (omcid_class_validate(me->cls)) {
		u16 v = 0;
		if (omcid_class_validate(me->cls)(mib, me, stage, &v) != OMCI_MR_OK) {
			omcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);
			return OMCI_MR_PROC_ERR;
		}
		if (v & mask) {
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, (u16)(~v & omcid_me_nsup_mask(mib, me->cls)), (u16)(v & mask));
			return OMCI_MR_PARAM_ERR;
		}
	}
	for (u8 i = 0; i < me->cls->nattr; i++) {               /* me_update's table leg(s), from the staged image */
		const struct me_attr *at = &me->cls->attrs[i];
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if ((mask & bit & tbl_mask_of(me)) && mc->tbl_set &&
		    mc->tbl_set(ctx, mib, me, at->number, stage + at->offset) != OMCI_MR_OK) {
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, mask);
			return OMCI_MR_PARAM_ERR;
		}
	}
	memcpy(me->data, stage, sizeof stage);
	omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static bool g_in_set_table;

static int misc_tbl_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 mask)
{
	const struct misc_cls *mc = misc_cls_of(me->class_id);
	if (!g_in_set_table || !mc || !mc->tbl_set)
		return 0;
	for (u8 i = 0; i < me->cls->nattr; i++) {
		const struct me_attr *at = &me->cls->attrs[i];
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if ((mask & bit & tbl_mask_of(me)) && mc->tbl_set(ctx, mib, me, at->number, new_data + at->offset) != OMCI_MR_OK)
			return -1;
	}
	return 0;
}

static enum omci_result misc_set_table(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				       const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	g_in_set_table = true;
	r = omci_tbl_set_table(ctx, mib, me, req, rsp);
	g_in_set_table = false;
	return r;
}


/* Delete = the generic delete_action_handle (every Delete-capable class here): the ME's shutdown hook runs inside
 * mib_me_delete; the response is the result byte. */
static enum omci_result misc_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)req;
	return dp_delete_common(mib, me, rsp);
}

/* ============================================================= 48 MAC bridge port designation data (Get only) == */
static const struct me_attr bpdd_attrs[] = {
	{ .number = 1, .size = 24, .offset = 0,  .readable = 1, .writable = 0, .name = "Designated bridge root cost port" },
	{ .number = 2, .size = 1,  .offset = 24, .readable = 1, .writable = 0, .name = "Port state" },
};
static void bpdd_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib; (void)me;
	d[24] = 0;
}

/* ====================================================== 49 MAC bridge port filter table data (the MAC filter) == */
static const struct me_attr bpft_attrs[] = {
	{ .number = 1, .size = 8, .offset = 0, .readable = 1, .writable = 1, .name = "MAC filter table" },   /* TBL */
};

#define MF_STATES 128u   /* >= the 126 bridge ports */
#define MF_ROWS   256u
static struct mf_state {
	bool used;
	u16 instance;
	u32 sa_count, sa_id, da_count, da_id, bridge;
} mf_state_base[MF_STATES];
static struct mf_row {
	bool used;
	u16 instance;
	u32 seq;
	u8 e[8];           /* {index, filter byte, mac[6]} */
} mf_row_base[MF_ROWS];
static struct omcid_pool mf_states = OMCID_POOL_OVER(mf_state_base, struct mf_state, used, "ME 49: an instance");
static struct omcid_pool mf_rows = OMCID_POOL_OVER(mf_row_base, struct mf_row, used, "ME 49: a MAC filter row");
#define MFS(i) ((struct mf_state *)omcid_pool_at(&mf_states, (i)))
#define MFR(i) ((struct mf_row *)omcid_pool_at(&mf_rows, (i)))
static u32 mf_seq;

static struct mf_state *mf_state_of(u16 instance, bool create)
{
	struct mf_state *free_st;
	for (u32 i = 0; i < omcid_pool_cap(&mf_states); i++)
		if (MFS(i)->used && MFS(i)->instance == instance)
			return MFS(i);
	if (!create || !(free_st = omcid_pool_take(&mf_states, NULL)))
		return NULL;
	memset(free_st, 0, sizeof *free_st);
	free_st->used = true;
	free_st->instance = instance;
	free_st->sa_id = free_st->da_id = free_st->bridge = 0xffffffffu;
	return free_st;
}

static void mf_forget(u16 instance)
{
	struct mf_state *st = mf_state_of(instance, false);
	if (st)
		st->used = false;
	for (u32 i = 0; i < omcid_pool_cap(&mf_rows); i++)
		if (MFR(i)->used && MFR(i)->instance == instance)
			MFR(i)->used = false;
}

/* the instance's rows in list order: the first row after seq `after` (0 = from the head) */
static struct mf_row *mf_next(u16 instance, u32 after)
{
	struct mf_row *best = NULL;
	for (u32 i = 0; i < omcid_pool_cap(&mf_rows); i++)
		if (MFR(i)->used && MFR(i)->instance == instance && MFR(i)->seq > after &&
		    (!best || MFR(i)->seq < best->seq))
			best = MFR(i);
	return best;
}

static int mf_remove(struct omci_ctx *ctx, struct mf_state *st, struct mf_row *r)
{
	u8 sa = (u8)((r->e[1] >> 1) & 1u);
	u32 cur = sa ? st->sa_id : st->da_id, nid = 0;
	if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, st->instance, cur, r->e + 2, &nid) != 0)
		return -13;
	if (nid != cur) {
		bool gone = nid == 0xffffffffu;
		u8 mode = gone ? 0 : (u8)(2u + ((r->e[1] & 1u) == 0));
		if (omci_api_mac_bridge_port_filter_assign(ctx, st->instance, (u16)st->bridge, gone ? 0 : nid, sa, mode) != 0)
			return -13;
	}
	if (sa) {
		st->sa_count--;
		st->sa_id = nid;
	} else {
		st->da_count--;
		st->da_id = nid;
	}
	r->used = false;
	return 0;
}

static int mf_clear_all(struct omci_ctx *ctx, struct mf_state *st)
{
	for (struct mf_row *r = mf_next(st->instance, 0); r; r = mf_next(st->instance, 0)) {
		int rc = mf_remove(ctx, st, r);
		if (rc != 0)
			return rc;
	}
	return 0;
}

static enum omci_result bpft_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, const u8 *e)
{
	struct mf_state *st = mf_state_of(me->instance, true);
	struct mf_row *r = NULL, *nr = NULL;
	u8 fb = e[1], sa;
	u32 cur, nid = 0;
	(void)attr;
	if (!st)
		return OMCI_MR_PROC_ERR;                         /* no state slot = stock's malloc failure (-4) */
	if (st->bridge == 0xffffffffu) {
		struct me *bp = mib_me_find(mib, 47, me->instance);
		if (!bp)
			return OMCI_MR_PROC_ERR;
		st->bridge = get_be16(bp->data);
	}
	if ((fb & 0x80u) && (fb & 0x40u))
		return OMCI_MR_PROC_ERR;
	if (fb & 0x40u)
		return mf_clear_all(ctx, st) == 0 ? OMCI_MR_OK : OMCI_MR_PROC_ERR;
	for (u32 i = 0; i < omcid_pool_cap(&mf_rows) && !r; i++)
		if (MFR(i)->used && MFR(i)->instance == me->instance && MFR(i)->e[0] == e[0])
			r = MFR(i);
	if (r) {
		if (mf_remove(ctx, st, r) != 0)
			return OMCI_MR_PROC_ERR;
	} else if ((fb & 0xc0u) == 0) {
		return OMCI_MR_PROC_ERR;
	}
	if (!(fb & 0x80u))
		return OMCI_MR_OK;
	nr = omcid_pool_take(&mf_rows, NULL);
	if (!nr)
		return OMCI_MR_PROC_ERR;
	sa = (u8)((fb >> 1) & 1u);
	cur = sa ? (st->sa_count ? st->sa_id : 0xffffffffu) : (st->da_count ? st->da_id : 0xffffffffu);
	if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, me->instance, cur, e + 2, &nid) != 0)
		return OMCI_MR_PROC_ERR;
	if (nid != cur &&
	    omci_api_mac_bridge_port_filter_assign(ctx, me->instance, (u16)st->bridge, nid, sa,
						   (u8)(2u + ((fb & 1u) == 0))) != 0)
		return OMCI_MR_PROC_ERR;
	if (sa) {
		st->sa_count++;
		st->sa_id = nid;
	} else {
		st->da_count++;
		st->da_id = nid;
	}
	nr->used = true;
	nr->instance = me->instance;
	nr->seq = ++mf_seq;
	memcpy(nr->e, e, 8);
	return OMCI_MR_OK;
}

static u32 bpft_want(const struct me *me)
{
	const struct mf_state *st = mf_state_of(me->instance, false);
	return st ? (st->sa_count + st->da_count) * 8u : 0;
}

static u32 bpft_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	return attr == 1 ? bpft_want(me) : 0;
}

static enum omci_result bpft_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	u32 n = 0, want, seq = 0;
	(void)ctx; (void)mib;
	*len = 0;
	if (attr != 1)
		return OMCI_MR_PROC_ERR;
	want = bpft_want(me);
	if (want > cap)
		return OMCI_MR_PROC_ERR;   /* never: bpft_need sized it */
	for (struct mf_row *r = mf_next(me->instance, 0); r && n + 8u <= want; r = mf_next(me->instance, seq)) {
		memcpy(out + n, r->e, 8);
		n += 8;
		seq = r->seq;
	}
	*len = n;
	return OMCI_MR_OK;
}
static const struct omci_tbl_class bpft_tbl = {
	.tbl_mask = 0x8000, .copy = bpft_copy, .update = misc_tbl_update, .ops = NULL, .need = bpft_need,
};

static void bpft_init(struct mib *mib, struct me *me)
{
	(void)mib;
	mf_forget(me->instance);
}

static void bpft_shutdown(struct mib *mib, struct me *me)
{
	(void)mib;
	mf_forget(me->instance);
}

/* ============================================================= 50 MAC bridge port bridge table data ========== */
static const struct me_attr bptd_attrs[] = {
	{ .number = 1, .size = 8, .offset = 0, .readable = 1, .writable = 0, .name = "Bridge table" },   /* TBL */
};

static enum omci_result bptd_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	struct me *bp = mib_me_find(mib, 47, me->instance);
	u32 count = 0;
	*len = 0;
	if (!bp || attr != 1)
		return OMCI_MR_PROC_ERR;   /* stock: the ME 47 lookup's error / -7 */
	if (omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(ctx, me->instance, get_be16(bp->data), out, cap,
									&count) != 0)
		return OMCI_MR_PROC_ERR;   /* -13 */
	*len = count * 8u;
	return OMCI_MR_OK;
}

static u32 bptd_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx; (void)me;
	return attr == 1 ? OMCID_BRIDGE_TABLE_ROWS * 8u : 0;
}
static const struct omci_tbl_class bptd_tbl = {
	.tbl_mask = 0x8000, .copy = bptd_copy, .update = NULL, .ops = NULL, .need = bptd_need,
};

/* ====================================================== 79 MAC bridge port filter preassign table =========== */
static const struct me_attr bpfp_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0, .readable = 1, .writable = 1, .name = "IPv4 multicast filtering" },
	{ .number = 2,  .size = 1, .offset = 1, .readable = 1, .writable = 1, .name = "IPv6 multicast filtering" },
	{ .number = 3,  .size = 1, .offset = 2, .readable = 1, .writable = 1, .name = "IPv4 broadcast filtering" },
	{ .number = 4,  .size = 1, .offset = 3, .readable = 1, .writable = 1, .name = "RARP filtering" },
	{ .number = 5,  .size = 1, .offset = 4, .readable = 1, .writable = 1, .name = "IPX filtering" },
	{ .number = 6,  .size = 1, .offset = 5, .readable = 1, .writable = 1, .name = "NetBEUI filtering" },
	{ .number = 7,  .size = 1, .offset = 6, .readable = 1, .writable = 1, .name = "AppleTalk filtering" },
	{ .number = 8,  .size = 1, .offset = 7, .readable = 1, .writable = 1, .name = "Bridge management information filtering" },
	{ .number = 9,  .size = 1, .offset = 8, .readable = 1, .writable = 1, .name = "ARP filtering" },
	{ .number = 10, .size = 1, .offset = 9, .readable = 1, .writable = 1, .name = "PPPoE broadcast filtering" },
};

static void bpfp_init(struct mib *mib, struct me *me)
{
	(void)mib;
	me->flags |= OMCI_ME_F_INITIALIZED;
}

static enum omci_result bpfp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	if (!(me->flags & OMCI_ME_F_INITIALIZED))
		return OMCI_MR_OK;
	return omci_api_mac_bridge_port_filter_preassign_table_update(ctx, me->instance, me->data) == 0
		? OMCI_MR_OK : OMCI_MR_PROC_ERR;
}

enum omci_result omcid_misc_bp_children_create(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id)
{
	static const u16 order[4] = { 79, 48, 49, 50 };
	for (u32 k = 0; k < ARRAY_LEN(order); k++) {
		enum omci_result why = OMCI_MR_OK;
		struct me *c = mib_me_create(mib, order[k], bp_me_id, &why);
		if (c) {
			/* the model's bytes in the module's own companion (omcid_persona.c THE MODULE'S OWN COMPANIONS) */
			omcid_persona_companion_lay(mib, c, c->data);
			continue;
		}
		while (k-- > 0) {
			if (order[k] == 79)
				(void)omci_api_mac_bridge_port_filter_preassign_table_destroy(ctx, bp_me_id);
			(void)mib_me_delete(mib, order[k], bp_me_id);
		}
		/* the outer create maps it (4.5.0 create_action_handle l.866-880): out of memory -> DEVICE_BUSY, else
		 * CMD_ERROR (an existing child included) */
		return why == OMCI_MR_DEVICE_BUSY ? OMCI_MR_DEVICE_BUSY : OMCI_MR_PROC_ERR;
	}
	return OMCI_MR_OK;
}

void omcid_misc_bp_children_teardown(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id)
{
	if (mib_me_find(mib, 79, bp_me_id)) {
		(void)omci_api_mac_bridge_port_filter_preassign_table_destroy(ctx, bp_me_id);
		(void)mib_me_delete(mib, 79, bp_me_id);
	}
	if (mib_me_find(mib, 48, bp_me_id))
		(void)mib_me_delete(mib, 48, bp_me_id);
	if (mib_me_find(mib, 49, bp_me_id)) {
		struct mf_state *st = mf_state_of(bp_me_id, false);
		if (st)
			(void)mf_clear_all(ctx, st);
		(void)mib_me_delete(mib, 49, bp_me_id);
	}
	if (mib_me_find(mib, 50, bp_me_id)) {
		(void)omci_api_mac_bridge_port_bridge_table_data_destroy(ctx, bp_me_id);
		(void)mib_me_delete(mib, 50, bp_me_id);
	}
}

/* =========================================== 158 ONU remote debug — accepted, NEVER executed, logged ====== */
static const struct me_attr ord_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 0, .name = "Command format" },
	{ .number = 2, .size = 25, .offset = 1,  .readable = 0, .writable = 1, .name = "Command" },
	{ .number = 3, .size = 1,  .offset = 26, .readable = 1, .writable = 0, .name = "Reply table" },   /* TBL */
};

static enum omci_result ord_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	(void)ctx; (void)mib; (void)me; (void)out; (void)cap;
	*len = 0;
	if (attr != 3)
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}
static const struct omci_tbl_class ord_tbl = { .tbl_mask = 0x2000, .copy = ord_copy, .update = NULL, .ops = NULL };

static enum omci_result ord_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	if (!init_data || me->instance != 0)
		return OMCI_MR_PROC_ERR;
	memset(img, 0, sizeof img);
	memcpy(img, init_data, me->cls->data_size);
	memset(img + 1, 0, 25);
	return mib_me_default_init(ctx, mib, me, img);
}

/* ====================================================== 290 Dot1X port extension package =================== */
static const struct me_attr dot1x_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 1, .name = "Dot1X enable" },
	{ .number = 2,  .size = 1, .offset = 1,  .readable = 0, .writable = 1, .name = "Action register" },
	{ .number = 3,  .size = 1, .offset = 2,  .readable = 1, .writable = 0, .name = "Authenticator PAE state" },
	{ .number = 4,  .size = 1, .offset = 3,  .readable = 1, .writable = 0, .name = "Backend authentication state" },
	{ .number = 5,  .size = 1, .offset = 4,  .readable = 1, .writable = 1, .name = "Admin controlled directions" },
	{ .number = 6,  .size = 1, .offset = 5,  .readable = 1, .writable = 0, .name = "Operational controlled directions" },
	{ .number = 7,  .size = 1, .offset = 6,  .readable = 1, .writable = 0, .name = "Authenticator controlled port status" },
	{ .number = 8,  .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Quiet period" },
	{ .number = 9,  .size = 2, .offset = 9,  .readable = 1, .writable = 1, .name = "Server timeout period" },
	{ .number = 10, .size = 2, .offset = 11, .readable = 1, .writable = 0, .name = "Re-authentication period" },
	{ .number = 11, .size = 1, .offset = 13, .readable = 1, .writable = 0, .name = "Re-authentication enabled" },
	{ .number = 12, .size = 1, .offset = 14, .readable = 1, .writable = 1, .name = "Key transmission enabled" },
};

static enum omci_result dot1x_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	memset(img, 0, sizeof img);
	if (init_data)
		memcpy(img, init_data, me->cls->data_size);
	else
		img[1] = 3;
	return mib_me_default_init(ctx, mib, me, img);
}

static enum omci_result dot1x_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	(void)mib;
	return omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(ctx, me->instance, d[0] != 0, d[1], d[4], get_be16(d + 7),
							      get_be16(d + 9)) == 0 ? OMCI_MR_OK : OMCI_MR_PROC_ERR;
}

static void dot1x_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib;
	d[6] = me->data[0] == 0 ? 2 : (u8)(2 - (me->data[1] == 3));
}

/* ========================================================================= 298 Dot1 rate limiter ========== */
static const struct me_attr d1rl_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 1, .name = "Parent ME pointer" },
	{ .number = 2, .size = 1, .offset = 2, .readable = 1, .writable = 1, .name = "TP type" },
	{ .number = 3, .size = 2, .offset = 3, .readable = 1, .writable = 1, .name = "Upstream unicast flood rate pointer" },
	{ .number = 4, .size = 2, .offset = 5, .readable = 1, .writable = 1, .name = "Upstream broadcast rate pointer" },
	{ .number = 5, .size = 2, .offset = 7, .readable = 1, .writable = 1, .name = "Upstream multicast payload rate pointer" },
};

static enum omci_result d1rl_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec_mask)
{
	u16 parent = get_be16(d);
	bool ok;
	(void)me;
	switch (d[2]) {
	case 1:  ok = mib_me_find(mib, 46, parent) != NULL; break;
	case 2:  ok = mib_me_find(mib, 130, parent) != NULL; break;
	default: ok = false; break;
	}
	if (!ok)
		*exec_mask |= 0xC000u;
	return OMCI_MR_OK;
}

static enum omci_result d1rl_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return omci_api_dot1_rate_limiter_update(ctx, me->instance) == 0 ? OMCI_MR_OK : OMCI_MR_PROC_ERR;
}

/* ============================================================ 301 Dot1ag default MD level (the table) ======= */
static const struct me_attr ddml_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0, .readable = 1, .writable = 0, .name = "Layer 2 type" },
	{ .number = 2, .size = 1,  .offset = 1, .readable = 1, .writable = 1, .name = "Catchall level" },
	{ .number = 3, .size = 1,  .offset = 2, .readable = 1, .writable = 1, .name = "Catchall MHF creation" },
	{ .number = 4, .size = 1,  .offset = 3, .readable = 1, .writable = 1, .name = "Catchall sender id permission" },
	{ .number = 5, .size = 29, .offset = 4, .readable = 1, .writable = 1, .name = "Default MD level table" },   /* TBL */
};

#define MD_ROWS        512u
#define MD_ROWS_PER_ME 256u
static struct md_row {
	bool used;
	u16 instance;
	u32 seq;
	u8 e[29];
} md_row_base[MD_ROWS];
static struct omcid_pool md_rows = OMCID_POOL_OVER(md_row_base, struct md_row, used, "ME 301: a row");
#define MDR(i) ((struct md_row *)omcid_pool_at(&md_rows, (i)))
static u32 md_seq;

static void md_forget(u16 instance)
{
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++)
		if (MDR(i)->used && MDR(i)->instance == instance)
			MDR(i)->used = false;
}

static struct md_row *md_next(u16 instance, u32 after)
{
	struct md_row *best = NULL;
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++)
		if (MDR(i)->used && MDR(i)->instance == instance && MDR(i)->seq > after &&
		    (!best || MDR(i)->seq < best->seq))
			best = MDR(i);
	return best;
}

static enum omci_result ddml_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, const u8 *e)
{
	u16 key = get_be16(e);
	u32 count = 0;
	struct md_row *hit = NULL, *fr = NULL;
	(void)ctx; (void)mib; (void)attr;
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++) {
		if (!MDR(i)->used) {
			if (!fr)
				fr = MDR(i);
			continue;
		}
		if (MDR(i)->instance != me->instance)
			continue;
		count++;
		if (!hit && get_be16(MDR(i)->e) == key)
			hit = MDR(i);
	}
	switch (e[2]) {
	case 1:
		if (((u8)(e[4] - 8u) < 247u) || e[5] >= 5 || e[6] >= 6)
			return OMCI_MR_PROC_ERR;
		if (hit) {
			memcpy(hit->e, e, 29);
			return OMCI_MR_OK;
		}
		if (count >= MD_ROWS_PER_ME)          /* full (-1, the vendor's bound) */
			return OMCI_MR_PROC_ERR;
		if (!fr && !(fr = omcid_pool_take(&md_rows, NULL)))
			return OMCI_MR_PROC_ERR;          /* the floor refused a chunk (stock: malloc -4) */
		fr->used = true;
		fr->instance = me->instance;
		fr->seq = ++md_seq;
		memcpy(fr->e, e, 29);
		return OMCI_MR_OK;
	case 2:
		if (!hit)
			return OMCI_MR_PROC_ERR;
		hit->used = false;
		return OMCI_MR_OK;
	case 3:
		md_forget(me->instance);
		return OMCI_MR_OK;
	default:
		return OMCI_MR_PROC_ERR;
	}
}

static u32 ddml_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	u32 n = 0;
	(void)ctx;
	if (attr != 5)
		return 0;
	for (u32 i = 0; i < omcid_pool_cap(&md_rows); i++)
		n += MDR(i)->used && MDR(i)->instance == me->instance;
	return n * 29u;
}

static enum omci_result ddml_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	u32 n = 0, seq = 0;
	(void)mib;
	*len = 0;
	if (attr != 5 || ddml_need(ctx, me, attr) > cap)
		return OMCI_MR_PROC_ERR;   /* (the second: never, ddml_need sized it) */
	for (struct md_row *r = md_next(me->instance, 0); r; r = md_next(me->instance, seq)) {
		memcpy(out + n, r->e, 29);
		n += 29;
		seq = r->seq;
	}
	*len = n;
	return OMCI_MR_OK;
}
static const struct omci_tbl_class ddml_tbl = {
	.tbl_mask = 0x0800, .copy = ddml_copy, .update = misc_tbl_update, .ops = NULL, .need = ddml_need,
};

static enum omci_result ddml_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	md_forget(me->instance);
	memset(img, 0, sizeof img);
	if (init_data) {
		memcpy(img, init_data, me->cls->data_size);
	} else {
		img[2] = 1;
		img[3] = 1;
	}
	return mib_me_default_init(ctx, mib, me, img);
}

static void ddml_init(struct mib *mib, struct me *me)
{
	(void)mib;
	md_forget(me->instance);
}

static void ddml_shutdown(struct mib *mib, struct me *me)
{
	(void)mib;
	md_forget(me->instance);
}

/* ================================================ 302 Dot1ag MEP (+ its children 303 / 304) ================= */
static const struct me_attr mep_attrs[] = {
	{ .number = 1,  .size = 2,  .offset = 0,  .readable = 1, .writable = 1, .name = "Layer 2 entity pointer" },
	{ .number = 2,  .size = 1,  .offset = 2,  .readable = 1, .writable = 1, .name = "Layer 2 type" },
	{ .number = 3,  .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "MA pointer" },
	{ .number = 4,  .size = 2,  .offset = 5,  .readable = 1, .writable = 1, .name = "MEP ID" },
	{ .number = 5,  .size = 1,  .offset = 7,  .readable = 1, .writable = 1, .name = "MEP control" },
	{ .number = 6,  .size = 2,  .offset = 8,  .readable = 1, .writable = 1, .name = "Primary VLAN" },
	{ .number = 7,  .size = 1,  .offset = 10, .readable = 1, .writable = 1, .name = "Administrative state" },
	{ .number = 8,  .size = 1,  .offset = 11, .readable = 1, .writable = 1, .name = "CCM and LTM priority" },
	{ .number = 9,  .size = 8,  .offset = 12, .readable = 1, .writable = 1, .name = "Egress identifier" },
	{ .number = 10, .size = 24, .offset = 20, .readable = 1, .writable = 1, .name = "Peer MEP IDs" },
	{ .number = 11, .size = 1,  .offset = 44, .readable = 1, .writable = 1, .name = "ETH AIS control" },
	{ .number = 12, .size = 1,  .offset = 45, .readable = 1, .writable = 1, .name = "Fault alarm threshold" },
	{ .number = 13, .size = 2,  .offset = 46, .readable = 1, .writable = 1, .name = "Alarm declaration soak time" },
	{ .number = 14, .size = 2,  .offset = 48, .readable = 1, .writable = 1, .name = "Alarm clear soak time" },
};

static enum omci_result mep_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result why = OMCI_MR_OK;
	struct me *st = NULL, *db = NULL;
	(void)ctx;
	dp_sbc_parse(me->cls, req, me->data);
	me->data[10] = 1;
	set_be16(me->data + 46, 0x00FA);
	set_be16(me->data + 48, 0x00FA);
	if (!(st = mib_me_create(mib, 303, me->instance, &why)) || !(db = mib_me_create(mib, 304, me->instance, &why))) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* the shutdown hook removes 303 if it was made */
		dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	/* the model's bytes in the module's own companions (omcid_persona.c THE MODULE'S OWN COMPANIONS) */
	omcid_persona_companion_lay(mib, st, st->data);
	omcid_persona_companion_lay(mib, db, db->data);
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void mep_shutdown(struct mib *mib, struct me *me)
{
	if (mib_me_find(mib, 303, me->instance))
		(void)mib_me_delete(mib, 303, me->instance);
	if (mib_me_find(mib, 304, me->instance))
		(void)mib_me_delete(mib, 304, me->instance);
}

static const struct me_attr meps_attrs[] = {
	{ .number = 1,  .size = 6, .offset = 0,  .readable = 1, .writable = 0, .name = "MEP MAC address" },
	{ .number = 2,  .size = 1, .offset = 6,  .readable = 1, .writable = 0, .name = "Fault notification generator state" },
	{ .number = 3,  .size = 1, .offset = 7,  .readable = 1, .writable = 0, .name = "Highest priority defect observed" },
	{ .number = 4,  .size = 1, .offset = 8,  .readable = 1, .writable = 0, .name = "Current defects" },
	{ .number = 5,  .size = 1, .offset = 9,  .readable = 1, .writable = 0, .name = "Last received errored CCM table" },    /* TBL */
	{ .number = 6,  .size = 1, .offset = 10, .readable = 1, .writable = 0, .name = "Last received xcon CCM table" },   /* TBL */
	{ .number = 7,  .size = 4, .offset = 11, .readable = 1, .writable = 0, .name = "Out of sequence CCMs count" },
	{ .number = 8,  .size = 4, .offset = 15, .readable = 1, .writable = 0, .name = "CCMs transmitted count" },
	{ .number = 9,  .size = 4, .offset = 19, .readable = 1, .writable = 0, .name = "Unexpected LTRs count" },
	{ .number = 10, .size = 4, .offset = 23, .readable = 1, .writable = 0, .name = "LBRs transmitted count" },
	{ .number = 11, .size = 4, .offset = 27, .readable = 1, .writable = 0, .name = "Next loopback transaction identifier" },
	{ .number = 12, .size = 4, .offset = 31, .readable = 1, .writable = 0, .name = "Next link trace transaction identifier" },
};
static void meps_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib; (void)me;
	memset(d, 0, 35);
	d[6] = 1;
}

static enum omci_result empty_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 cap, u32 *len)
{
	(void)ctx; (void)mib; (void)out; (void)cap;
	*len = 0;
	if (attr < 1 || attr > 16 || !(tbl_mask_of(me) & omci_attr_bit(attr)))
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}
static const struct omci_tbl_class meps_tbl = { .tbl_mask = 0x0C00, .copy = empty_copy, .update = NULL, .ops = NULL };
static const struct omci_tbl_class ccmdb_tbl = { .tbl_mask = 0xFFF0, .copy = empty_copy, .update = NULL, .ops = NULL };
static const struct omci_tbl_class cfms_tbl = { .tbl_mask = 0x6000, .copy = empty_copy, .update = NULL, .ops = NULL };

static const struct me_attr ccmdb_attrs[] = {
	{ .number = 1,  .size = 17, .offset = 0,   .readable = 1, .writable = 0, .name = "RMEP 1 database table" },    /* TBL */
	{ .number = 2,  .size = 17, .offset = 17,  .readable = 1, .writable = 0, .name = "RMEP 2 database table" },    /* TBL */
	{ .number = 3,  .size = 17, .offset = 34,  .readable = 1, .writable = 0, .name = "RMEP 3 database table" },    /* TBL */
	{ .number = 4,  .size = 17, .offset = 51,  .readable = 1, .writable = 0, .name = "RMEP 4 database table" },    /* TBL */
	{ .number = 5,  .size = 17, .offset = 68,  .readable = 1, .writable = 0, .name = "RMEP 5 database table" },    /* TBL */
	{ .number = 6,  .size = 17, .offset = 85,  .readable = 1, .writable = 0, .name = "RMEP 6 database table" },    /* TBL */
	{ .number = 7,  .size = 17, .offset = 102, .readable = 1, .writable = 0, .name = "RMEP 7 database table" },    /* TBL */
	{ .number = 8,  .size = 17, .offset = 119, .readable = 1, .writable = 0, .name = "RMEP 8 database table" },    /* TBL */
	{ .number = 9,  .size = 17, .offset = 136, .readable = 1, .writable = 0, .name = "RMEP 9 database table" },    /* TBL */
	{ .number = 10, .size = 17, .offset = 153, .readable = 1, .writable = 0, .name = "RMEP 10 database table" },   /* TBL */
	{ .number = 11, .size = 17, .offset = 170, .readable = 1, .writable = 0, .name = "RMEP 11 database table" },   /* TBL */
	{ .number = 12, .size = 17, .offset = 187, .readable = 1, .writable = 0, .name = "RMEP 12 database table" },   /* TBL */
};

static const struct me_attr cfms_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 0, .name = "Layer 2 type" },
	{ .number = 2, .size = 18, .offset = 1,  .readable = 1, .writable = 0, .name = "MP status table" },      /* TBL */
	{ .number = 3, .size = 5,  .offset = 19, .readable = 1, .writable = 0, .name = "Configuration error list table" },   /* TBL */
};

/* ============================================================================= 349 PoE control ============== */
static const struct me_attr poe_attrs[] = {
	{ .number = 1,  .size = 2, .offset = 0,  .readable = 1, .writable = 0, .name = "PoE capabilities" },
	{ .number = 2,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Power pair pinout control" },
	{ .number = 3,  .size = 1, .offset = 3,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 4,  .size = 1, .offset = 4,  .readable = 1, .writable = 0, .name = "Power detection status" },
	{ .number = 5,  .size = 1, .offset = 5,  .readable = 1, .writable = 0, .name = "Power classification status" },
	{ .number = 6,  .size = 1, .offset = 6,  .readable = 1, .writable = 1, .name = "Power priority" },
	{ .number = 7,  .size = 2, .offset = 7,  .readable = 1, .writable = 0, .name = "Invalid signature counter" },
	{ .number = 8,  .size = 2, .offset = 9,  .readable = 1, .writable = 0, .name = "Power denied counter" },
	{ .number = 9,  .size = 2, .offset = 11, .readable = 1, .writable = 0, .name = "Overload counter" },
	{ .number = 10, .size = 2, .offset = 13, .readable = 1, .writable = 0, .name = "Short counter" },
	{ .number = 11, .size = 2, .offset = 15, .readable = 1, .writable = 0, .name = "MPS absent counter" },
	{ .number = 12, .size = 1, .offset = 17, .readable = 1, .writable = 1, .name = "PSE class control" },
};
static void poe_hook(struct mib *mib, const struct me *me, u8 *d)
{
	(void)mib; (void)me;
	d[3] = 1;
}

/* ================================================================================= 65530 LOID =============== */
static const struct me_attr loid_attrs[] = {
	{ .number = 1, .size = 4,  .offset = 0,  .readable = 1, .writable = 1, .name = "Operator id" },
	{ .number = 2, .size = 24, .offset = 4,  .readable = 1, .writable = 0, .name = "Logical ONU ID" },
	{ .number = 3, .size = 12, .offset = 28, .readable = 1, .writable = 0, .name = "Logical password" },
	{ .number = 4, .size = 1,  .offset = 40, .readable = 1, .writable = 1, .name = "Credentials status" },
};

static omcid_uboot_get_fn misc_uboot_get;
static u8 misc_cred_status;
#define MISC_ME_F_INIT_FAILED 0x00040000u

void omcid_misc_set_uboot_get(omcid_uboot_get_fn fn) { misc_uboot_get = fn; }
u8 omcid_misc_credentials_status(void) { return misc_cred_status; }

static int misc_env(const char *name, char *buf, u32 cap)
{
	memset(buf, 0, cap);
	if (omcid_ident_cred_read(name, buf, cap))
		return 0;
	return misc_uboot_get ? misc_uboot_get(name, buf, cap - 1u) : -16;
}

static int loid_cfg_get(const char *name, u8 *dst, u32 len)
{
	char buf[256];
	int rc = misc_env(name, buf, sizeof buf);
	if (rc == -16)
		return 0;
	if (rc != 0)
		return rc;
	for (u32 i = 0, z = 0; i < len; i++) {
		if (!buf[i])
			z = 1;
		dst[i] = z ? 0 : (u8)buf[i];
	}
	return 0;
}

static void loid_init(struct mib *mib, struct me *me)
{
	char scratch[256];
	int rc;
	(void)mib;
	me->data[40] = misc_cred_status;
	rc = misc_env("omci_loid", scratch, sizeof scratch);
	if (rc == 0 || rc == -16) {
		rc = misc_env("omci_lpwd", scratch, sizeof scratch);
		if (rc == -16)
			rc = 0;
	}
	if (rc == 0)
		rc = loid_cfg_get("omci_loid", me->data + 4, 24);
	if (rc != 0) {
		me->flags |= MISC_ME_F_INIT_FAILED;
		return;
	}
	(void)loid_cfg_get("omci_lpwd", me->data + 28, 12);
}

static enum omci_result loid_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	if (init_data)
		memcpy(me->data, init_data, 41);
	loid_init(mib, me);
	if (me->flags & MISC_ME_F_INIT_FAILED)
		return OMCI_MR_PROC_ERR;
	return mib_me_default_init(ctx, mib, me, me->data);
}

static enum omci_result loid_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 was = misc_cred_status;
	(void)ctx;
	misc_cred_status = me->data[40];
	if (mib && mib->origin == OMCID_ORIGIN_OLT && me->data[40] != was)
		omcid_oltreq_loid(me->data[40]);
	return OMCI_MR_OK;
}

/* Create (generic create -> init): an init that failed drops the ME (PROC_ERR); else the set-by-create parse (none
 * — no 'S' attribute) + update, as dp_create. */
static enum omci_result loid_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	if (me->flags & MISC_ME_F_INIT_FAILED) {
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	return dp_create(ctx, mib, me, req, rsp);
}

/* ================================================================================== the class tables ======= */
static const struct me_class me_bpdd = {
	.class_id = 48, .name = "MAC bridge port designation data",
	.attrs = bpdd_attrs, .nattr = (u8)ARRAY_LEN(bpdd_attrs), .data_size = 25,
	.actions = { [OMCI_ACT_GET] = misc_get },   /* Get only */
};
static const struct me_class me_bpft = {
	.class_id = 49, .name = "MAC bridge port filter table data",
	.attrs = bpft_attrs, .nattr = (u8)ARRAY_LEN(bpft_attrs), .data_size = 8,
	.init = bpft_init, .shutdown = bpft_shutdown,
	.tbl = &bpft_tbl,
	.actions = {   /* Set, Get, Get-Next, Set-Table */
		[OMCI_ACT_SET] = misc_set_tbl, [OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
		[OMCI_ACT_SET_TABLE] = misc_set_table,
	},
};
static const struct me_class me_bptd = {
	.class_id = 50, .name = "MAC bridge port bridge table data",
	.attrs = bptd_attrs, .nattr = (u8)ARRAY_LEN(bptd_attrs), .data_size = 8,
	.tbl = &bptd_tbl,
	.actions = {   /* Set, Get, Get-Next (the only attribute is read-only: a Set is ATTR_FAILED) */
		[OMCI_ACT_SET] = dp_set, [OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};
static const struct me_class me_bpfp = {
	.class_id = 79, .name = "MAC bridge port filter pre-assign table",
	.attrs = bpfp_attrs, .nattr = (u8)ARRAY_LEN(bpfp_attrs), .data_size = 10,
	.init = bpfp_init, .update = bpfp_update,
	.actions = { [OMCI_ACT_SET] = dp_set, [OMCI_ACT_GET] = omci_generic_get },   /* Set, Get */
};
static const struct me_class me_ord = {
	.class_id = 158, .name = "ONU remote debug",
	.attrs = ord_attrs, .nattr = (u8)ARRAY_LEN(ord_attrs), .data_size = 27,
	.init_ex = ord_init_ex,
	.tbl = &ord_tbl,
	.actions = {   /* Set, Get, Get-Next — the Set records the command, runs nothing */
		[OMCI_ACT_SET] = omcid_rdebug_set, [OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};
static const struct me_class me_dot1x = {
	.class_id = 290, .name = "Dot1X port extension package",
	.attrs = dot1x_attrs, .nattr = (u8)ARRAY_LEN(dot1x_attrs), .data_size = 15,
	.init_ex = dot1x_init_ex,
	.update = dot1x_update,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_d1rl = {
	.class_id = 298, .name = "Dot1 rate limiter",
	.attrs = d1rl_attrs, .nattr = (u8)ARRAY_LEN(d1rl_attrs), .data_size = 9,
	.sbc_mask = 0xF800,   /* attrs 1-5 (model prop 'S') */
	.validate = d1rl_validate, .update = d1rl_update,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};
static const struct me_class me_ddml = {
	.class_id = 301, .name = "Dot1ag default MD level",
	.attrs = ddml_attrs, .nattr = (u8)ARRAY_LEN(ddml_attrs), .data_size = 33,
	.init = ddml_init, .init_ex = ddml_init_ex, .shutdown = ddml_shutdown,
	.tbl = &ddml_tbl,
	.actions = {   /* Create, Delete, Set, Get, Get-Next, Set-Table */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = misc_set_tbl,
		[OMCI_ACT_GET] = misc_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = misc_set_table,
	},
};
static const struct me_class me_mep = {
	.class_id = 302, .name = "Dot1ag MEP",
	.attrs = mep_attrs, .nattr = (u8)ARRAY_LEN(mep_attrs), .data_size = 50,
	.sbc_mask = 0xFDB0,   /* attrs 1-6, 8, 9, 11, 12 (model prop 'S') */
	.shutdown = mep_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = mep_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};
static const struct me_class me_meps = {
	.class_id = 303, .name = "Dot1ag MEP status",
	.attrs = meps_attrs, .nattr = (u8)ARRAY_LEN(meps_attrs), .data_size = 35,
	.tbl = &meps_tbl,
	.actions = {   /* Create, Delete, Set, Get (no Get-Next) */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_ccmdb = {
	.class_id = 304, .name = "Dot1ag MEP CCM database",
	.attrs = ccmdb_attrs, .nattr = (u8)ARRAY_LEN(ccmdb_attrs), .data_size = 204,
	.tbl = &ccmdb_tbl,
	.actions = {   /* Create, Delete, Set, Get (no Get-Next) */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_cfms = {
	.class_id = 305, .name = "Dot1ag CFM stack",
	.attrs = cfms_attrs, .nattr = (u8)ARRAY_LEN(cfms_attrs), .data_size = 24,
	.tbl = &cfms_tbl,
	.actions = {   /* Create, Delete, Set, Get, Get-Next */
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
		[OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};
static const struct me_class me_poe = {
	.class_id = 349, .name = "PoE control",
	.attrs = poe_attrs, .nattr = (u8)ARRAY_LEN(poe_attrs), .data_size = 18,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = misc_get,
	},
};
static const struct me_class me_loid = {
	.class_id = 65530, .name = "LOID authentication",
	.attrs = loid_attrs, .nattr = (u8)ARRAY_LEN(loid_attrs), .data_size = 41,
	.init = loid_init, .update = loid_update, .init_ex = loid_init_ex,
	.actions = {
		[OMCI_ACT_CREATE] = loid_create, [OMCI_ACT_DELETE] = misc_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};

/* the classes' get hooks and table Set legs (misc_get / misc_set_tbl); their table copies are each class's `.tbl` */
static const struct misc_cls misc_classes[] = {
	{ .class_id = 48,  .hook = bpdd_hook },
	{ .class_id = 49,  .tbl_set = bpft_tbl_set },
	{ .class_id = 290, .hook = dot1x_hook },
	{ .class_id = 301, .tbl_set = ddml_tbl_set },
	{ .class_id = 303, .hook = meps_hook },
	{ .class_id = 349, .hook = poe_hook },
};

static const struct misc_cls *misc_cls_of(u16 class_id)
{
	for (u32 i = 0; i < ARRAY_LEN(misc_classes); i++)
		if (misc_classes[i].class_id == class_id)
			return &misc_classes[i];
	return NULL;
}

bool omcid_misc_read_hook(struct mib *mib, const struct me *me, u8 *data)
{
	return misc_hook_read(mib, me, data);
}

static const struct me_class *const misc_group_classes[] = {
	&me_bpdd, &me_bpft, &me_bptd, &me_bpfp, &me_ord, &me_dot1x, &me_d1rl, &me_ddml, &me_mep, &me_meps, &me_ccmdb,
	&me_cfms, &me_poe, &me_loid,
};

static void misc_reset(struct omci_ctx *ctx)
{
	memset(mf_row_base, 0, sizeof mf_row_base);
	memset(md_row_base, 0, sizeof md_row_base);
	memset(mf_state_base, 0, sizeof mf_state_base);
	omcid_pool_release(&mf_rows);   /* the grown chunks given back */
	omcid_pool_release(&md_rows);
	omcid_pool_release(&mf_states);
	if (!ctx)
		misc_cred_status = 0;
}

static const struct omcid_group misc_group = {
	"misc", misc_group_classes, (u32)ARRAY_LEN(misc_group_classes), NULL, 0, misc_reset
};
OMCID_GROUP(misc_group);
