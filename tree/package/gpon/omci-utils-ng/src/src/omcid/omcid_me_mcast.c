/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_mcast.h"
#include "omcid_qos.h"     /* omci_api_uni2lan, omcid_iop_isset */
#include "omcid_equip.h"   /* omcid_omcc_supports */
#include "omcid_vlan.h"
#include "omcid_kb_ids.h"   /* the OLT vendor ids, generated from src/kb/kb.json */
#include "omcid_pool.h"     /* the instances past the static part */
#include "omcid_place.h"    /* the owner's TV tags (omcid_place_mc_tags) */
#include "omcid_alu.h"
#include "base/base.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>


/* ======================================================================================== the group's state == */
static struct omci_mgi_inst  mgi_base[OMCID_MC_INST_BASE];
static struct omci_mop_inst  mop_base[OMCID_MC_INST_BASE];
static struct omci_emop_inst emop_base[OMCID_MC_INST_BASE];
static struct omci_msc_inst  msc_base[OMCID_MC_INST_BASE];
static struct omcid_pool mgi_tab  = OMCID_POOL_OVER(mgi_base, struct omci_mgi_inst, used, "ME 281: an instance");
static struct omcid_pool mop_tab  = OMCID_POOL_OVER(mop_base, struct omci_mop_inst, used, "ME 309: an instance");
static struct omcid_pool emop_tab = OMCID_POOL_OVER(emop_base, struct omci_emop_inst, used, "ME 65531: an instance");
static struct omcid_pool msc_tab  = OMCID_POOL_OVER(msc_base, struct omci_msc_inst, used, "ME 310: an instance");

#define ZTE_CLASS 65282u
#define ZTE_TIMER_MS 1000u
struct zte_tmr { bool used; u16 inst; bool armed; u64 due; };
static struct zte_tmr zte_base[OMCID_MIB_POOL];   /* then chunks — the MIB's ME count is not bounded */
static struct omcid_pool zte_tab = OMCID_POOL_OVER(zte_base, struct zte_tmr, used, "ME 65282: an instance");
static struct zte_tmr *zte_at(u32 i) { return omcid_pool_at(&zte_tab, i); }
static void zte_timers_run(struct omci_ctx *ctx, struct mib *mib, u64 now_ms);
static s64 zte_timers_next(void);

/* the instance of me_id in one table (NULL none); every instance struct starts {bool used; u16 me_id; …} */
#define SLOT_OF(tab, type, id) ((type *)slot_of(&(tab), (u32)offsetof(type, me_id), (id)))
static void *slot_of(const struct omcid_pool *t, u32 id_off, u16 id)
{
	for (u32 i = 0; i < omcid_pool_cap(t); i++) {
		void *e = omcid_pool_at(t, i);
		if (omcid_pool_used(t, e) && *(const u16 *)(const void *)((const u8 *)e + id_off) == id)
			return e;
	}
	return NULL;
}
static struct omci_mgi_inst *mgi_inst(u16 id) { return SLOT_OF(mgi_tab, struct omci_mgi_inst, id); }
static struct omci_mop_inst *mop_inst(u16 id) { return SLOT_OF(mop_tab, struct omci_mop_inst, id); }
static struct omci_emop_inst *emop_inst(u16 id) { return SLOT_OF(emop_tab, struct omci_emop_inst, id); }
static struct omci_msc_inst *msc_inst(u16 id) { return SLOT_OF(msc_tab, struct omci_msc_inst, id); }
const struct omci_mgi_inst  *omci_mcast_mgi(u16 me_id)  { return mgi_inst(me_id); }
const struct omci_mop_inst  *omci_mcast_mop(u16 me_id)  { return mop_inst(me_id); }
const struct omci_emop_inst *omci_mcast_emop(u16 me_id) { return emop_inst(me_id); }
const struct omci_msc_inst  *omci_mcast_msc(u16 me_id)  { return msc_inst(me_id); }

#define ALLOC_INST(tab, type, id) do { \
		type *e_ = omcid_pool_take(&(tab), NULL); \
		if (!e_) \
			return NULL; \
		memset(e_, 0, sizeof *e_); \
		e_->used = true; \
		e_->me_id = (id); \
		return e_; \
	} while (0)
static struct omci_mgi_inst *mgi_alloc(u16 id) { ALLOC_INST(mgi_tab, struct omci_mgi_inst, id); }
static struct omci_mop_inst *mop_alloc(u16 id) { ALLOC_INST(mop_tab, struct omci_mop_inst, id); }
static struct omci_emop_inst *emop_alloc(u16 id) { ALLOC_INST(emop_tab, struct omci_emop_inst, id); }
static struct omci_msc_inst *msc_alloc(u16 id) { ALLOC_INST(msc_tab, struct omci_msc_inst, id); }

/* ================================================================================ the create / delete glue == */
/* default_me_validate's checks (INFERENCE, as the VLAN and bridge groups: an ENUM outside its code points or
 * a UINT above its maximum — the class descriptors' lists — flags its attribute) */
static void enum_check(u16 *exec, u8 attr, u32 v, const u8 *ok, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (ok[i] == v)
			return;
	*exec |= omci_attr_bit(attr);
}
static void max_check(u16 *exec, u8 attr, u32 v, u32 max)
{
	if (v > max)
		*exec |= omci_attr_bit(attr);
}

/* an init failure inside mib_me_create: the class's shutdown runs, then the ME is freed */
static enum omci_result create_fail(struct mib *mib, struct me *me, struct omci_rsp *rsp, enum omci_result r, u16 exec)
{
	(void)mib_me_delete(mib, me->class_id, me->instance);
	dp_create_rsp(rsp, r, exec);
	return r;
}

static enum omci_result create_refuse(struct mib *mib, struct me *me, struct omci_rsp *rsp, enum omci_result r, u16 exec)
{
	(void)mib_me_discard(mib, me->class_id, me->instance);
	dp_create_rsp(rsp, r, exec);
	return r;
}

static enum omci_result create_validate(struct mib *mib, struct me *me, struct omci_rsp *rsp)
{
	u16 exec = 0;
	enum omci_result r;
	me_validate_fn vf = omcid_class_validate(me->cls);
	if (!vf)
		return OMCI_MR_OK;
	r = vf(mib, me, me->data, &exec);
	if (r == OMCI_MR_OK && (exec & dp_sbc_layout(me->cls)))   /* (the attributes the Create's content carried) */
		return create_refuse(mib, me, rsp, OMCI_MR_PARAM_ERR, (u16)(exec & dp_sbc_layout(me->cls)));
	if (r != OMCI_MR_OK || exec)
		return create_refuse(mib, me, rsp, OMCI_MR_PROC_ERR, 0);
	return OMCI_MR_OK;
}

static enum omci_result create_ok(struct mib *mib, struct omci_rsp *rsp)
{
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* a get hook's failure: stock's Get answers that attribute failed (result 9) — the framework's generic Get carries no
 * execution mask, so the result byte is what changes (INFERENCE: the 4.5.0 get_action_handle "attr_exec_mask |= bit") */
static enum omci_result hooked_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				   struct omci_rsp *rsp, bool failed)
{
	enum omci_result r = omci_tbl_get(ctx, mib, me, req, rsp);
	if (failed && rsp->clen > 0 && r == OMCI_MR_OK) {
		rsp->content[0] = (u8)OMCI_MR_ATTR_FAILED;
		r = OMCI_MR_ATTR_FAILED;
	}
	return r;
}

/* ======================================================================== 281 Multicast GEM interworking TP ===== */
static const struct me_attr mgi_attrs[] = {
	{ .number = 1,  .size = 2,  .offset = 0,  .readable = 1, .writable = 1, .name = "GEM port network CTP connectivity pointer" },
	{ .number = 2,  .size = 1,  .offset = 2,  .readable = 1, .writable = 1, .name = "Interworking option" },
	{ .number = 3,  .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "Service profile pointer" },
	{ .number = 4,  .size = 2,  .offset = 5,  .readable = 1, .writable = 1, .name = "Not used 1" },
	{ .number = 5,  .size = 1,  .offset = 7,  .readable = 1, .writable = 0, .name = "PPTP counter" },
	{ .number = 6,  .size = 1,  .offset = 8,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 7,  .size = 2,  .offset = 9,  .readable = 1, .writable = 1, .name = "GAL profile pointer" },
	{ .number = 8,  .size = 1,  .offset = 11, .readable = 1, .writable = 1, .name = "Not used 2" },
	{ .number = 9,  .size = 12, .offset = 12, .readable = 1, .writable = 1, .name = "IPv4 multicast address table" },
	{ .number = 10, .size = 24, .offset = 24, .readable = 1, .writable = 1, .name = "IPv6 multicast address table" },
};
#define MGI_TBL_V4 0x0080u
#define MGI_TBL_V6 0x0040u

/* room for row n + 1 of a list (esize bytes a row) — its mapping grown under the memory floor; 0 or -4 */
static int rows_room(struct omcid_rows *mem, u32 n, u32 esize, u16 cls, u16 id, const char *tbl)
{
	char what[64];
	snprintf(what, sizeof what, "ME %u 0x%04x %s", (unsigned)cls, (unsigned)id, tbl);
	if (omcid_rows_fit(mem, (n + 1u) * esize, what) != 0)
		return OMCID_MCAST_ERR_MEM;
	return 0;
}
static void mgi_v4_free(struct omci_mgi_inst *in) { omcid_rows_free(&in->v4mem); in->v4 = NULL; in->n4 = 0; }
static void mgi_v6_free(struct omci_mgi_inst *in) { omcid_rows_free(&in->v6mem); in->v6 = NULL; in->n6 = 0; }

static enum omci_result mgi_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	static const u8 iwo[] = { 0, 1, 3, 5 };
	(void)me;
	enum_check(exec, 2, d[MGI_D_IWOPT], iwo, sizeof iwo);
	if (!mib_me_find(mib, 268, get_be16(d + MGI_D_CTP)))
		*exec |= omci_attr_bit(1);
	return OMCI_MR_OK;
}

static int mgi_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_mgi_inst *in = mgi_inst(me->instance);
	(void)mib;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if (mask & MGI_TBL_V4) {
		const u8 *r = nd + MGI_D_V4ROW;
		u16 gem = get_be16(r), sec = get_be16(r + 2);
		if (get_be32(r + 4) == 0 && get_be32(r + 8) == 0) {
			u32 w = 0;
			bool found = false;
			if (omci_api_multicast_gem_interworking_tp_mc_addr_remove(ctx, me->instance, gem, sec) != 0)
				return OMCID_MCAST_ERR_DRV;
			for (u32 i = 0; i < in->n4; i++) {
				if (get_be16(in->v4[i]) == gem && get_be16(in->v4[i] + 2) == sec) {
					found = true;
					continue;
				}
				memcpy(in->v4[w++], in->v4[i], 12);
			}
			in->n4 = w;
			if (!w)
				mgi_v4_free(in);   /* the list emptied: its mapping given back (the vendor's omcid frees each node) */
			return found ? 0 : OMCID_MCAST_ERR_INVAL;
		}
		if (omci_api_multicast_gem_interworking_tp_mc_addr_add(ctx, me->instance, gem, sec, get_be32(r + 4), get_be32(r + 8)) != 0)
			return OMCID_MCAST_ERR_DRV;
		for (u32 i = 0; i < in->n4; i++)
			if (get_be32(in->v4[i]) == get_be32(r)) {
				memcpy(in->v4[i], r, 12);
				return 0;
			}
		if (rows_room(&in->v4mem, in->n4, 12u, 281, in->me_id, "IPv4 address table") != 0)
			return OMCID_MCAST_ERR_MEM;
		in->v4 = in->v4mem.p;
		memcpy(in->v4[in->n4++], r, 12);
		return 0;
	}
	if (mask & MGI_TBL_V6) {
		static const u8 zero[12];
		const u8 *r = nd + MGI_D_V6ROW;
		if (get_be32(r + 4) == 0 && get_be32(r + 8) == 0 && memcmp(r + 12, zero, 12) == 0) {
			u32 w = 0;
			bool found = false;
			for (u32 i = 0; i < in->n6; i++) {
				if (get_be32(in->v6[i]) == get_be32(r)) {
					found = true;
					continue;
				}
				memcpy(in->v6[w++], in->v6[i], 24);
			}
			in->n6 = w;
			if (!w)
				mgi_v6_free(in);
			return found ? 0 : OMCID_MCAST_ERR_INVAL;
		}
		for (u32 i = 0; i < in->n6; i++)
			if (get_be32(in->v6[i]) == get_be32(r)) {
				memcpy(in->v6[i], r, 24);
				return 0;
			}
		if (rows_room(&in->v6mem, in->n6, 24u, 281, in->me_id, "IPv6 address table") != 0)
			return OMCID_MCAST_ERR_MEM;
		in->v6 = in->v6mem.p;
		memcpy(in->v6[in->n6++], r, 24);
		return 0;
	}
	return omci_api_multicast_gem_interworking_tp_update(ctx, me->instance, get_be16(nd + MGI_D_CTP)) != 0
		? OMCID_MCAST_ERR_DRV : 0;
}

static int mgi_teardown(struct omci_ctx *ctx, struct omci_mgi_inst *in)
{
	u16 id = in->me_id;
	for (u32 i = 0; i < in->n4; i++)
		(void)omci_api_multicast_gem_interworking_tp_mc_addr_remove(ctx, id, get_be16(in->v4[i]), get_be16(in->v4[i] + 2));
	mgi_v4_free(in);
	mgi_v6_free(in);
	memset(in, 0, sizeof *in);
	return omci_api_multicast_gem_interworking_tp_destroy(ctx, id) != 0 ? OMCID_MCAST_ERR_DRV : 0;
}

static enum omci_result mgi_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_mgi_inst *in = mgi_inst(me->instance);
	(void)ctx; (void)mib;
	*size = 0;
	if (!in || (attr != 9 && attr != 10))
		return OMCI_MR_PROC_ERR;
	if (attr == 9) {
		if (in->n4 * 12u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < in->n4; i++)
			memcpy(buf + 12u * i, in->v4[i], 12);
		*size = in->n4 * 12u;
	} else {
		if (in->n6 * 24u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < in->n6; i++)
			memcpy(buf + 24u * i, in->v6[i], 24);
		*size = in->n6 * 24u;
	}
	return OMCI_MR_OK;
}

static enum omci_result mgi_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct omci_mgi_inst *in;
	enum omci_result r;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	if (me->instance == 0xffffu)
		return create_fail(mib, me, rsp, OMCI_MR_PARAM_ERR, 0);
	if (!(in = mgi_alloc(me->instance)))
		return create_fail(mib, me, rsp, OMCI_MR_DEVICE_BUSY, 0);
	if (mgi_update(ctx, mib, me, me->data, 0) != 0)
		return create_fail(mib, me, rsp, OMCI_MR_PROC_ERR, 0);   /* its shutdown (mgi_shutdown) runs there */
	return create_ok(mib, rsp);
}

/* the class shutdown: mgi_teardown for an instance with internal data. A Delete (the generic
 * one), a failed init, a MIB reset and the SIGTERM shutdown all reach it through mib_me_delete. */
static void mgi_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct omci_mgi_inst *in = mgi_inst(me->instance);
	(void)mib;
	if (in)
		(void)mgi_teardown(ctx, in);   /* an error is only logged: the delete goes on */
}

static enum omci_result mgi_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	bool failed = false;
	u16 mask = req->content_len >= 2 ? get_be16(req->content) : 0;
	u32 n = omcid_get_read_count(me, mask, req->extended);
	struct me *ctp;
	/* a Get of a TABLE attribute (9 / 10) takes the vendor's table path: no attribute getter runs, so no op-state read
	 * (ours issued GEM_PORT_GET + a DS row read, the vendor's omcid none) */
	if (omci_tbl_get_attr(mib, me, mask))
		n = 0;
	ctp = n ? mib_me_find(mib, 268, get_be16(me->data + MGI_D_CTP)) : NULL;
	for (u32 i = 0; i < n; i++) {
		u8 st = 1;
		if (!ctp || omci_api_gem_interworking_tp_op_state_get(ctx, me->instance, get_be16(ctp->data), &st) != 0)
			failed = (mask & omci_attr_bit(6)) != 0;   /* fails attribute 6 only, as before (INFERENCE) */
		else
			me->data[MGI_D_OPSTATE] = st;
	}
	return hooked_get(ctx, mib, me, req, rsp, failed);
}

static u32 mgi_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_mgi_inst *in = mgi_inst(me->instance);
	if (!in)
		return 0;
	return attr == 9 ? in->n4 * 12u : attr == 10 ? in->n6 * 24u : 0u;
}

static int mgi_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	struct me *ctp = mib_me_find(mib, 268, get_be16(me->data + MGI_D_CTP));
	u8 st = 1;
	if (ctp && omci_api_gem_interworking_tp_op_state_get(ctx, me->instance, get_be16(ctp->data), &st) == 0)
		data[MGI_D_OPSTATE] = st;
	return 0;
}

static const struct omci_tbl_class mgi_tbl = {
	.tbl_mask = MGI_TBL_V4 | MGI_TBL_V6, .copy = mgi_copy, .update = mgi_update, .ops = NULL, .need = mgi_need,
};

/* ===================================================== 309 / 65531 Multicast operations profile (+ the extended one) == */
static const struct me_attr mop_attrs[] = {
	{ .number = 1,  .size = 1,  .offset = 0,  .readable = 1, .writable = 1, .name = "IGMP version" },
	{ .number = 2,  .size = 1,  .offset = 1,  .readable = 1, .writable = 1, .name = "IGMP function" },
	{ .number = 3,  .size = 1,  .offset = 2,  .readable = 1, .writable = 1, .name = "Immediate leave" },
	{ .number = 4,  .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "Upstream IGMP TCI" },
	{ .number = 5,  .size = 1,  .offset = 5,  .readable = 1, .writable = 1, .name = "Upstream IGMP tag control" },
	{ .number = 6,  .size = 4,  .offset = 6,  .readable = 1, .writable = 1, .name = "Upstream IGMP rate" },
	{ .number = 7,  .size = 24, .offset = 10, .readable = 1, .writable = 1, .name = "Dynamic access control list table" },
	{ .number = 8,  .size = 24, .offset = 34, .readable = 1, .writable = 1, .name = "Static access control list table" },
	{ .number = 9,  .size = 10, .offset = 58, .readable = 1, .writable = 0, .name = "Lost groups list table" },
	{ .number = 10, .size = 1,  .offset = 68, .readable = 1, .writable = 1, .name = "Robustness" },
	{ .number = 11, .size = 4,  .offset = 69, .readable = 1, .writable = 1, .name = "Querier IP address" },
	{ .number = 12, .size = 4,  .offset = 73, .readable = 1, .writable = 1, .name = "Query interval" },
	{ .number = 13, .size = 4,  .offset = 77, .readable = 1, .writable = 1, .name = "Query max response time" },
	{ .number = 14, .size = 4,  .offset = 81, .readable = 1, .writable = 1, .name = "Last member query interval" },
	{ .number = 15, .size = 1,  .offset = 85, .readable = 1, .writable = 1, .name = "Unauthorized join request behaviour" },
	{ .number = 16, .size = 3,  .offset = 86, .readable = 1, .writable = 1, .name = "Downstream IGMP and multicast TCI" },
};
static const struct me_attr emop_attrs[] = {
	{ .number = 1,  .size = 1,  .offset = 0,   .readable = 1, .writable = 1, .name = "IGMP version" },
	{ .number = 2,  .size = 1,  .offset = 1,   .readable = 1, .writable = 1, .name = "IGMP function" },
	{ .number = 3,  .size = 1,  .offset = 2,   .readable = 1, .writable = 1, .name = "Immediate leave" },
	{ .number = 4,  .size = 2,  .offset = 3,   .readable = 1, .writable = 1, .name = "Upstream IGMP TCI" },
	{ .number = 5,  .size = 1,  .offset = 5,   .readable = 1, .writable = 1, .name = "Upstream IGMP tag control" },
	{ .number = 6,  .size = 4,  .offset = 6,   .readable = 1, .writable = 1, .name = "Upstream IGMP rate" },
	{ .number = 7,  .size = 30, .offset = 10,  .readable = 1, .writable = 1, .name = "Dynamic access control list table" },
	{ .number = 8,  .size = 30, .offset = 40,  .readable = 1, .writable = 1, .name = "Static access control list table" },
	{ .number = 9,  .size = 16, .offset = 70,  .readable = 1, .writable = 0, .name = "Lost groups list table" },
	{ .number = 10, .size = 1,  .offset = 86,  .readable = 1, .writable = 1, .name = "Robustness" },
	{ .number = 11, .size = 16, .offset = 87,  .readable = 1, .writable = 1, .name = "Querier IP address" },
	{ .number = 12, .size = 4,  .offset = 103, .readable = 1, .writable = 1, .name = "Query interval" },
	{ .number = 13, .size = 4,  .offset = 107, .readable = 1, .writable = 1, .name = "Query max response time" },
	{ .number = 14, .size = 4,  .offset = 111, .readable = 1, .writable = 1, .name = "Last member query interval" },
	{ .number = 15, .size = 1,  .offset = 115, .readable = 1, .writable = 1, .name = "Unauthorized join request behaviour" },
	{ .number = 16, .size = 3,  .offset = 116, .readable = 1, .writable = 1, .name = "Downstream IGMP and multicast TCI" },
};
#define MOP_TBL_DACL 0x0200u
#define MOP_TBL_SACL 0x0100u
#define MOP_TBL_LGL  0x0080u
#define MOP_RATE_BIT 0x0400u
#define MOP_REFRESH_MASK 0x1901u
#define MOP_REFRESH_MS 1000u

static enum omci_result mop_validate_common(const u8 *d, u16 *exec, bool ext)
{
	static const u8 v309[] = { 1, 2, 3, 16, 17 }, v65531[] = { 2, 3, 16, 17 };
	if (ext)
		enum_check(exec, 1, d[MOP_D_VERSION], v65531, sizeof v65531);
	else
		enum_check(exec, 1, d[MOP_D_VERSION], v309, sizeof v309);
	max_check(exec, 2, d[MOP_D_FUNCTION], 3);
	max_check(exec, 3, d[MOP_D_IMMLEAVE], 1);
	max_check(exec, 5, d[MOP_D_US_CTRL], 3);
	max_check(exec, 15, d[ext ? EMOP_D_UNAUTH : MOP_D_UNAUTH], 1);
	return OMCI_MR_OK;
}
static enum omci_result mop_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{ (void)mib; (void)me; return mop_validate_common(d, exec, false); }
static enum omci_result emop_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{ (void)mib; (void)me; return mop_validate_common(d, exec, true); }

static void acl_fwd_rem(struct omci_ctx *ctx, struct mib *mib, u16 prof_id, const u8 *da_s, const u8 *da_e,
			const u8 *sa, u16 svid, bool is_static)
{
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m)) {
		const struct omci_msc_inst *in = msc_inst(m->instance);
		struct omci_mcc_flow_range r;
		bool hit = false;
		memset(&r, 0, sizeof r);
		if (get_be16(m->data + MSC_D_MOP) == prof_id) {
			r.cvid = 0xffffu;
			hit = true;
		} else {
			for (u32 i = 0; in && i < in->n && !hit; i++)
				if (get_be16(in->pkg[i] + 10) == prof_id) {
					r.cvid = get_be16(in->pkg[i] + 2);
					hit = true;
				}
		}
		if (!hit)
			continue;
		r.svid = svid;
		memcpy(r.da_s, da_s, 16);
		memcpy(r.da_e, da_e, 16);
		memcpy(r.sa, sa, 16);
		if (is_static)
			(void)omci_mcc_port_static_flow_range_delete(ctx, m->instance, &r);
		else
			(void)omci_mcc_port_dynamic_flow_range_delete(ctx, m->instance, &r);
	}
}

static void mop_node_rem(struct omci_ctx *ctx, struct mib *mib, u16 prof_id, const struct omci_mop_node *n, bool is_static)
{
	u8 s[16] = { 0 }, e[16] = { 0 }, sa[16] = { 0 };
	if (!n->have[0])
		return;
	memcpy(s + 12, n->part[0] + 10, 4);
	memcpy(e + 12, n->part[0] + 14, 4);
	memcpy(sa + 12, n->part[0] + 6, 4);
	if (n->have[1])
		memcpy(sa, n->part[1] + 2, 12);
	if (n->have[2]) {
		memcpy(s, n->part[2] + 2, 12);
		memcpy(e, n->part[2] + 2, 12);
	}
	acl_fwd_rem(ctx, mib, prof_id, s, e, sa, get_be16(n->part[0] + 4), is_static);
}

static void emop_node_rem(struct omci_ctx *ctx, struct mib *mib, u16 prof_id, const struct omci_emop_node *n, bool is_static)
{
	static const u8 zero[16];
	const u8 *b = n->part[0];
	acl_fwd_rem(ctx, mib, prof_id, b + 32, b + 62, zero, get_be16(b + 4), is_static);
}

static u32 mop_parts(const struct omci_mop_node *n) { return (u32)n->have[0] + n->have[1] + n->have[2]; }

static int acl_room(struct omcid_rows *mem, u32 n, u32 esize, u16 cls, u16 id, bool sacl)
{
	char what[40];
	snprintf(what, sizeof what, "ME %u 0x%04x %s", (unsigned)cls, (unsigned)id, sacl ? "SACL" : "DACL");
	return omcid_rows_fit(mem, (n + 1u) * esize, what) != 0 ? OMCID_MCAST_ERR_MEM : 0;
}
/* the list pointers re-read from their stores (after a growth or a release: NULL while a list has no mapping) */
static void mop_lists(struct omci_mop_inst *in)
{
	in->d = (struct omci_mop_node *)in->dmem.p;
	in->s = (struct omci_mop_node *)in->smem.p;
}
static void emop_lists(struct omci_emop_inst *in)
{
	in->d = (struct omci_emop_node *)in->dmem.p;
	in->s = (struct omci_emop_node *)in->smem.p;
}

static bool mop_key10(const struct omci_mop_node *n, u16 key)
{
	for (u32 p = 0; p < 3; p++)
		if (n->have[p] && (u16)((n->part[p][0] & 3u) << 8 | n->part[p][1]) == key)
			return true;
	return false;
}

static bool mop_key14(const struct omci_mop_node *n, const u8 *row)
{
	return n->have[0] && (u16)((n->part[0][0] & 0x3fu) << 8 | n->part[0][1]) == (u16)((row[0] & 0x3fu) << 8 | row[1]);
}

static int mop_acl_set(struct omci_ctx *ctx, struct mib *mib, struct omci_mop_inst *in, bool sacl, const u8 *row_in)
{
	struct omci_mop_node *nodes = sacl ? in->s : in->d;
	u32 *nn = sacl ? &in->ns : &in->nd, *rows = sacl ? &in->rows_s : &in->rows_d;
	struct omcid_rows *mem = sacl ? &in->smem : &in->dmem;
	bool ext = omcid_omcc_supports(0x300u);
	u8 row[MOP_ROW];
	u32 part, op;
	memcpy(row, row_in, MOP_ROW);
	part = ext ? (u32)(row[0] >> 3) & 7u : 0u;
	op = row[0] & 0xc0u;
	if (op == 0xc0u) {
		for (u32 i = 0; i < *nn; i++)
			mop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
		*nn = 0;
		*rows = 0;
		omcid_rows_free(mem);   /* a list emptied: its mapping given back (the vendor's omcid frees every node) */
		mop_lists(in);
		return 0;
	}
	if (op == 0x80u) {
		u16 k10 = (u16)((row[0] & 3u) << 8 | row[1]);
		u32 w = 0;
		bool found = false;
		for (u32 i = 0; i < *nn; i++) {
			if (ext ? mop_key10(&nodes[i], k10) : mop_key14(&nodes[i], row)) {
				mop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
				*rows -= mop_parts(&nodes[i]);
				found = true;
				continue;
			}
			if (w != i)
				nodes[w] = nodes[i];
			w++;
		}
		*nn = w;
		if (!w)
			omcid_rows_free(mem);   /* a list emptied: its mapping given back (the vendor's omcid frees every node) */
		mop_lists(in);
		return found ? 0 : OMCID_MCAST_ERR_INVAL;
	}
	if (op != 0x40u)
		return OMCID_MCAST_ERR_INVAL;
	row[0] &= 0x3fu;
	if (ext)
		row[0] &= (u8)~4u;
	if ((!ext || (row[0] & 0x38u) == 0) && memcmp(row + 10, row + 14, 4) > 0)
		return OMCID_MCAST_ERR_INVAL;                    /* "DACL range invalid" */
	{
		u16 k10 = (u16)((row[0] & 3u) << 8 | row[1]);
		struct omci_mop_node *n = NULL;
		for (u32 i = 0; i < *nn && !n; i++)
			if (ext ? mop_key10(&nodes[i], k10) : mop_key14(&nodes[i], row))
				n = &nodes[i];
		if (part > 2)
			return OMCID_MCAST_ERR_INVAL;                /* "DACL row ID %u unhandled" (a new node is dropped) */
		if (!n) {
			if (acl_room(mem, *nn, (u32)sizeof *nodes, 309, in->me_id, sacl) != 0)
				return OMCID_MCAST_ERR_MEM;
			mop_lists(in);
			nodes = sacl ? in->s : in->d;
			n = &nodes[(*nn)++];
			memset(n, 0, sizeof *n);
		}
		if (!n->have[part]) {
			n->have[part] = 1;
			(*rows)++;
		}
		memcpy(n->part[part], row, MOP_ROW);
	}
	return 0;
}

static int emop_key(const struct omci_emop_node *n, const u8 *row)
{
	u32 p = (row[0] & 0x30u) >> 4;
	const u8 *q = n->part[p];
	if ((q[0] & 0x30u) != (row[0] & 0x30u))
		return -1;
	return (u16)((q[0] & 1u) << 8 | q[1]) == (get_be16(row) & 0x1ffu) ? (int)p : -1;
}

static int emop_acl_set(struct omci_ctx *ctx, struct mib *mib, struct omci_emop_inst *in, bool sacl, const u8 *row_in)
{
	struct omci_emop_node *nodes = sacl ? in->s : in->d;
	u32 *nn = sacl ? &in->ns : &in->nd;
	struct omcid_rows *mem = sacl ? &in->smem : &in->dmem;
	u8 row[EMOP_ROW];
	u32 op;
	memcpy(row, row_in, EMOP_ROW);
	op = row[0] & 0xc0u;
	if (op == 0xc0u) {
		for (u32 i = 0; i < *nn; i++)
			emop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
		*nn = 0;
		omcid_rows_free(mem);
		emop_lists(in);
		return 0;
	}
	if (op == 0x80u) {
		u32 w = 0;
		bool found = false;
		for (u32 i = 0; i < *nn; i++) {
			if (emop_key(&nodes[i], row) >= 0) {
				emop_node_rem(ctx, mib, in->me_id, &nodes[i], sacl);
				found = true;
				continue;
			}
			if (w != i)
				nodes[w] = nodes[i];
			w++;
		}
		*nn = w;
		if (!w)
			omcid_rows_free(mem);
		emop_lists(in);
		return found ? 0 : OMCID_MCAST_ERR_INVAL;
	}
	if (op != 0x40u)
		return OMCID_MCAST_ERR_INVAL;
	row[0] &= 0x3fu;
	{
		bool over = false;
		u32 p = (row[0] & 0x30u) >> 4;
		u16 k9 = get_be16(row) & 0x1ffu;
		for (u32 i = 0; i < *nn; i++)
			if (emop_key(&nodes[i], row) >= 0) {
				memcpy(nodes[i].part[p], row, EMOP_ROW);
				over = true;
			}
		if (over)
			return 0;
		if (acl_room(mem, *nn, (u32)sizeof *nodes, 65531, in->me_id, sacl) != 0)
			return OMCID_MCAST_ERR_MEM;
		emop_lists(in);
		nodes = sacl ? in->s : in->d;
		{
			struct omci_emop_node *n = &nodes[(*nn)++];
			memset(n, 0, sizeof *n);
			for (u32 k = 0; k < 4; k++) {
				n->part[k][0] = (u8)((k << 4) | (k9 >> 8));
				n->part[k][1] = (u8)k9;
			}
			memcpy(n->part[p], row, EMOP_ROW);
		}
	}
	return 0;
}

static void timer_arm(bool *on, u64 *due)
{
	*on = true;
	*due = omci_mcc_now_ms() + MOP_REFRESH_MS;
}

static bool mcc_dacl_rows(void)
{
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		const struct omci_mop_inst *e = omcid_pool_at(&mop_tab, i);
		if (omcid_pool_used(&mop_tab, e) && e->nd)
			return true;
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		const struct omci_emop_inst *e = omcid_pool_at(&emop_tab, i);
		if (omcid_pool_used(&emop_tab, e) && e->nd)
			return true;
	}
	return false;
}
static u8 mcc_mode_wanted(struct omci_ctx *ctx)
{
	if (omcid_iop_isset(ctx, 0x01u) || omci_olt_vendor_is(ctx, KB_VENDOR_ALCL))
		return OMCI_MCC_VLAN_UNAWARE;
	return mcc_dacl_rows() ? OMCI_MCC_VLAN_AWARE : OMCI_MCC_VLAN_UNAWARE;
}
static int mcc_mode_follow(struct omci_ctx *ctx)
{
	u8 m = mcc_mode_wanted(ctx);
	return m == omci_mcc_vlan_mode_get() ? 0 : omci_mcc_vlan_mode_set(ctx, m);
}

static int mop_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_mop_inst *in = mop_inst(me->instance);
	int rc;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if ((mask & MOP_RATE_BIT) && omci_api_ani_exception_meter_rate_update(ctx, get_be32(nd + MOP_D_US_RATE)) != 0)
		return OMCID_MCAST_ERR_DRV;
	if (mask & MOP_TBL_DACL) {
		rc = mop_acl_set(ctx, mib, in, false, nd + MOP_D_DACL);
		if (rc == 0)
			rc = mcc_mode_follow(ctx);
		if (rc != 0)
			return rc;
	}
	if (mask & MOP_TBL_SACL) {
		rc = mop_acl_set(ctx, mib, in, true, nd + MOP_D_SACL);
		if (rc != 0)
			return rc;
	}
	if (mask & MOP_REFRESH_MASK)
		timer_arm(&in->timer, &in->timer_due);
	return 0;
}

static int emop_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_emop_inst *in = emop_inst(me->instance);
	int rc = 0;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if ((mask & MOP_RATE_BIT) && omci_api_ani_exception_meter_rate_update(ctx, get_be32(nd + MOP_D_US_RATE)) != 0)
		return OMCID_MCAST_ERR_DRV;
	if (mask & MOP_TBL_DACL) {
		rc = emop_acl_set(ctx, mib, in, false, nd + EMOP_D_DACL);
		if (rc == 0)
			rc = mcc_mode_follow(ctx);
	} else if (mask & MOP_TBL_SACL)
		rc = emop_acl_set(ctx, mib, in, true, nd + EMOP_D_SACL);
	if (rc != 0)
		return rc;
	if (mask & MOP_REFRESH_MASK)
		timer_arm(&in->timer, &in->timer_due);
	return 0;
}

static enum omci_result mop_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_mop_inst *in = mop_inst(me->instance);
	(void)mib;
	*size = 0;
	if (!in)
		return OMCI_MR_PROC_ERR;
	if (attr == 7 || attr == 8) {
		const struct omci_mop_node *nodes = attr == 8 ? in->s : in->d;
		u32 n = attr == 8 ? in->ns : in->nd, rows = attr == 8 ? in->rows_s : in->rows_d, o = 0;
		bool ext = omcid_omcc_supports(0x300u);
		if (rows * MOP_ROW > cap)
			return OMCI_MR_PROC_ERR;
		memset(buf, 0, rows * MOP_ROW);
		for (u32 i = 0; i < n && o + MOP_ROW <= rows * MOP_ROW; i++) {
			if (nodes[i].have[0]) {
				memcpy(buf + o, nodes[i].part[0], 22);
				o += MOP_ROW;
			}
			if (!ext)
				continue;
			if (nodes[i].have[1] && o + MOP_ROW <= rows * MOP_ROW) {
				memcpy(buf + o, nodes[i].part[1], 22);
				o += MOP_ROW;
			}
			if (nodes[i].have[2] && o + MOP_ROW <= rows * MOP_ROW) {
				memcpy(buf + o, nodes[i].part[2], 14);
				o += MOP_ROW;
			}
		}
		*size = rows * MOP_ROW;
		return OMCI_MR_OK;
	}
	if (attr == 9) {
		u8 lgl[OMCID_TBL_COPY_MAX];
		u32 num = 0;
		if (omci_mcc_policy_lgl_get(ctx, 309, me->instance, lgl, sizeof lgl, &num) != 0 || num * 10u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < num; i++) {
			const u8 *g = lgl + 22u * i;
			memcpy(buf + 10u * i, g, 6);          /* VLAN, source */
			memcpy(buf + 10u * i + 6, g + 18, 4); /* the destination's low 4 bytes */
		}
		*size = num * 10u;
		return OMCI_MR_OK;
	}
	return OMCI_MR_PROC_ERR;
}

static enum omci_result emop_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_emop_inst *in = emop_inst(me->instance);
	(void)mib;
	*size = 0;
	if (!in)
		return OMCI_MR_PROC_ERR;
	if (attr == 7 || attr == 8) {
		const struct omci_emop_node *nodes = attr == 8 ? in->s : in->d;
		u32 n = attr == 8 ? in->ns : in->nd;
		if (n * 120u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < n; i++)
			memcpy(buf + 120u * i, nodes[i].part, 120);
		*size = n * 120u;
		return OMCI_MR_OK;
	}
	if (attr == 9) {
		u8 lgl[OMCID_TBL_COPY_MAX];
		u32 num = 0;
		if (omci_mcc_policy_lgl_get(ctx, 65531, me->instance, lgl, sizeof lgl, &num) != 0 || num * 16u > cap)
			return OMCI_MR_PROC_ERR;
		for (u32 i = 0; i < num; i++)
			memcpy(buf + 16u * i, lgl + 22u * i + 6, 16);
		*size = num * 16u;
		return OMCI_MR_OK;
	}
	return OMCI_MR_PROC_ERR;
}

static void mop_teardown(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id);

static enum omci_result mop_create_common(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					  const struct omci_msg *req, struct omci_rsp *rsp, bool ext)
{
	enum omci_result r;
	int rc;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	if (ext ? !emop_alloc(me->instance) : !mop_alloc(me->instance))
		return create_fail(mib, me, rsp, OMCI_MR_DEVICE_BUSY, 0);
	rc = omci_mcc_vlan_mode_set(ctx, mcc_mode_wanted(ctx));
	if (rc == 0)   /* (me_data_write of the attributes the Create's content carried: dp_sbc_layout) */
		rc = ext ? emop_update(ctx, mib, me, me->data, dp_sbc_layout(me->cls))
			 : mop_update(ctx, mib, me, me->data, dp_sbc_layout(me->cls));
	if (rc != 0)
		return create_fail(mib, me, rsp, OMCI_MR_PROC_ERR, 0);
	return create_ok(mib, rsp);
}
static enum omci_result mop_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{ return mop_create_common(ctx, mib, me, req, rsp, false); }
static enum omci_result emop_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{ return mop_create_common(ctx, mib, me, req, rsp, true); }

static u32 class_count(struct mib *mib, u16 cls)
{
	u32 n = 0;
	for (struct me *m = mib_me_next(mib, cls, NULL); m; m = mib_me_next(mib, cls, m))
		n++;
	return n;
}

static void mop_teardown_lists(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id);
static void mop_teardown(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id)
{
	bool last = class_count(mib, cls) <= 1;
	if (last)
		(void)omci_mcc_vlan_mode_set(ctx, OMCI_MCC_VLAN_UNAWARE);
	mop_teardown_lists(ctx, mib, cls, id);
	if (!last)
		(void)mcc_mode_follow(ctx);
}
static void mop_teardown_lists(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 id)
{
	if (cls == 309) {
		struct omci_mop_inst *in = mop_inst(id);
		if (!in)
			return;
		for (u32 i = 0; i < in->nd; i++)
			mop_node_rem(ctx, mib, id, &in->d[i], false);
		for (u32 i = 0; i < in->ns; i++)
			mop_node_rem(ctx, mib, id, &in->s[i], true);
		omcid_rows_free(&in->dmem);
		omcid_rows_free(&in->smem);
		mop_lists(in);
		in->nd = in->ns = in->rows_d = in->rows_s = 0;
		in->used = false;
	} else {
		struct omci_emop_inst *in = emop_inst(id);
		if (!in)
			return;
		for (u32 i = 0; i < in->nd; i++)
			emop_node_rem(ctx, mib, id, &in->d[i], false);
		for (u32 i = 0; i < in->ns; i++)
			emop_node_rem(ctx, mib, id, &in->s[i], true);
		omcid_rows_free(&in->dmem);
		omcid_rows_free(&in->smem);
		emop_lists(in);
		in->nd = in->ns = 0;
		in->used = false;
	}
}

/* the class shutdown of 309 and 65531: reached through mib_me_delete from a Delete, a
 * failed init, a MIB reset and the SIGTERM shutdown — the ME is still listed, so class_count counts it */
static void mop_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	mop_teardown(ctx, mib, me->class_id, me->instance);
}

static u32 mop_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_mop_inst *in = mop_inst(me->instance);
	if (!in || (attr != 7 && attr != 8))
		return 0;
	return (attr == 8 ? in->rows_s : in->rows_d) * MOP_ROW;
}
static u32 emop_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_emop_inst *in = emop_inst(me->instance);
	if (!in || (attr != 7 && attr != 8))
		return 0;
	return (attr == 8 ? in->ns : in->nd) * 120u;
}

static const struct omci_tbl_class mop_tbl = {
	.tbl_mask = MOP_TBL_DACL | MOP_TBL_SACL | MOP_TBL_LGL, .copy = mop_copy, .update = mop_update, .ops = NULL,
	.need = mop_need,
};
static const struct omci_tbl_class emop_tbl = {
	.tbl_mask = MOP_TBL_DACL | MOP_TBL_SACL | MOP_TBL_LGL, .copy = emop_copy, .update = emop_update, .ops = NULL,
	.need = emop_need,
};

/* =========================================================================== 310 Multicast subscriber config info === */
static const struct me_attr msc_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 1, .name = "ME type" },
	{ .number = 2, .size = 2,  .offset = 1,  .readable = 1, .writable = 1, .name = "Multicast operations profile pointer" },
	{ .number = 3, .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "Max simultaneous groups" },
	{ .number = 4, .size = 4,  .offset = 5,  .readable = 1, .writable = 1, .name = "Max multicast bandwidth" },
	{ .number = 5, .size = 1,  .offset = 9,  .readable = 1, .writable = 1, .name = "Bandwidth enforcement" },
	{ .number = 6, .size = 20, .offset = 10, .readable = 1, .writable = 1, .name = "Multicast service package table" },
	{ .number = 7, .size = 22, .offset = 30, .readable = 1, .writable = 1, .name = "Allowed preview groups table" },
};
#define MSC_TBL_PKG 0x0400u
#define MSC_TBL_PREVIEW 0x0200u
#define MSC_MOP_BIT 0x4000u

static enum omci_result msc_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	(void)mib; (void)me;
	max_check(exec, 1, d[MSC_D_TYPE], 1);
	max_check(exec, 5, d[MSC_D_BWENF], 1);
	return OMCI_MR_OK;
}

static void profile_sacl_apply(struct omci_ctx *ctx, struct mib *mib, struct omci_msc_inst *msc, bool add, u16 prof_id)
{
	static const u8 zero[12];
	struct me *prof;
	u32 nrows;
	if (msc->lan < 0)
		return;
	prof = mib_me_find(mib, 309, prof_id);
	if (!prof)
		prof = mib_me_find(mib, 65531, prof_id);
	if (!prof)
		return;
	if (prof->class_id == 309) {
		const struct omci_mop_inst *in = mop_inst(prof_id);
		nrows = in ? in->ns : 0;
	} else {
		const struct omci_emop_inst *in = emop_inst(prof_id);
		nrows = in ? in->ns : 0;
	}
	for (u32 i = 0; i < nrows; i++) {
		struct omci_mcc_flow f;
		u8 s[16] = { 0 }, e[16] = { 0 }, sa[16] = { 0 };
		u16 vid;
		if (prof->class_id == 309) {
			const struct omci_mop_node *n = &mop_inst(prof_id)->s[i];
			if (n->have[0]) {
				memcpy(s + 12, n->part[0] + 10, 4);
				memcpy(e + 12, n->part[0] + 14, 4);
				memcpy(sa + 12, n->part[0] + 6, 4);
			}
			if (n->have[1])
				memcpy(sa, n->part[1] + 2, 12);
			if (n->have[2]) {
				memcpy(s, n->part[2] + 2, 12);
				memcpy(e, n->part[2] + 2, 12);
			}
			vid = n->have[0] ? get_be16(n->part[0] + 4) : 0;
		} else {
			const u8 *b = emop_inst(prof_id)->s[i].part[0];
			if (memcmp(b + 32, zero, 12) == 0)
				memcpy(s + 12, b + 44, 4);
			else
				memcpy(s, b + 32, 16);
			if (memcmp(b + 62, zero, 12) == 0)
				memcpy(e + 12, b + 74, 4);
			else
				memcpy(e, b + 62, 16);
			vid = get_be16(b + 4);
		}
		for (u64 a = get_be32(s + 12); a <= get_be32(e + 12); a++) {
			int rc;
			memset(&f, 0, sizeof f);
			f.cvid = 0xffffu;
			f.svid = vid;
			memcpy(f.da, s, 16);
			set_be32(f.da + 12, (u32)a);
			memcpy(f.sa, sa, 16);
			memset(f.ca, 0x0f, 16);
			rc = add ? omci_mcc_port_static_flow_create(ctx, msc->me_id, &f)
				 : omci_mcc_port_static_flow_delete(ctx, msc->me_id, &f);
			if (add && rc == OMCID_MCAST_ERR_MEM)
				break;
		}
	}
}

static void msc_pkg_free(struct omci_msc_inst *in) { omcid_rows_free(&in->pkgmem); in->pkg = NULL; in->n = 0; }

static int msc_pkg_set(struct omci_msc_inst *in, const u8 *row_in)
{
	u8 row[MSC_ROW];
	u16 key;
	u32 op;
	memcpy(row, row_in, MSC_ROW);
	op = row[0] & 0xc0u;
	key = (u16)((row[0] & 3u) << 8 | row[1]);
	if (op == 0xc0u) {
		msc_pkg_free(in);
		return 0;
	}
	if (op == 0x80u) {
		u32 w = 0;
		bool found = false;
		for (u32 i = 0; i < in->n; i++) {
			if ((get_be16(in->pkg[i]) & 0x3ffu) == key) {
				found = true;
				continue;
			}
			if (w != i)
				memcpy(in->pkg[w], in->pkg[i], MSC_ROW);
			w++;
		}
		in->n = w;
		if (!w)
			msc_pkg_free(in);
		return found ? 0 : OMCID_MCAST_ERR_INVAL;
	}
	if (op != 0x40u)
		return OMCID_MCAST_ERR_INVAL;
	row[0] &= 0x3fu;
	{
		bool over = false;
		for (u32 i = 0; i < in->n; i++)
			if ((get_be16(in->pkg[i]) & 0x3ffu) == key) {
				memcpy(in->pkg[i], row, MSC_ROW);
				over = true;
			}
		if (over)
			return 0;
	}
	if (rows_room(&in->pkgmem, in->n, MSC_ROW, 310, in->me_id, "service package table") != 0)
		return OMCID_MCAST_ERR_MEM;
	in->pkg = in->pkgmem.p;
	memcpy(in->pkg[in->n++], row, MSC_ROW);
	return 0;
}

static int msc_unbind(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct omci_msc_inst *in)
{
	int rc = 0;
	if (!in->bound)
		return 0;
	for (u32 i = 0; i < in->n; i++)
		profile_sacl_apply(ctx, mib, in, false, get_be16(in->pkg[i] + 10));
	profile_sacl_apply(ctx, mib, in, false, get_be16(me->data + MSC_D_MOP));
	if (in->lan >= 0 && (omci_api_mcast_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0 ||
			     omci_api_mcast_zte_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0))
		rc = OMCID_MCAST_ERR_DRV;
	in->bound = in->tags = in->owner = false;
	return rc;
}

/* ... every OTHER subscriber holding LAN lan's pair gives it up (the owner is about to program it: one pair, one holder) */
static void msc_unbind_others(struct omci_ctx *ctx, struct mib *mib, s32 lan, u16 self)
{
	for (u32 i = 0; i < omcid_pool_cap(&msc_tab); i++) {
		struct omci_msc_inst *o = omcid_pool_at(&msc_tab, i);
		struct me *m;
		if (!o->used || !o->bound || o->lan != lan || o->me_id == self)
			continue;
		if ((m = mib_me_find(mib, 310, o->me_id)) != NULL)
			(void)msc_unbind(ctx, mib, m, o);
		else
			o->bound = false;
	}
}

static struct { bool held; u16 bp, lan; u8 ds_ctrl; u16 ds_tci; int rc; } g_port;

int omci_mcast_port_tv_clear(struct omci_ctx *ctx)
{
	int rc;
	if (!g_port.held)
		return 0;
	rc = omci_api_mcast_ext_vlan_clear(ctx, g_port.bp, g_port.lan);
	if (rc == 0)
		memset(&g_port, 0, sizeof g_port);   /* (a failed clear is tried again by the next compile) */
	return rc;
}

int omci_mcast_port_tv_set(struct omci_ctx *ctx, struct mib *mib, u16 bp, u16 lan, u8 ds_ctrl, u16 ds_tci)
{
	if (g_port.held && (g_port.bp != bp || g_port.lan != lan) && omci_mcast_port_tv_clear(ctx) != 0)
		return OMCID_MCAST_ERR_DRV;
	if (mib)
		msc_unbind_others(ctx, mib, (s32)lan, bp);
	if (g_port.held && g_port.rc == 0 && g_port.ds_ctrl == ds_ctrl && g_port.ds_tci == ds_tci &&
	    omci_api_mcast_ext_vlan_check(ctx, bp, lan, 0, ds_ctrl) == 1)
		return 0;   /* held and read back: nothing to write again */
	g_port.held = true;   /* (from the first request on: an entry may be mapped under the key) */
	g_port.bp = bp;
	g_port.lan = lan;
	g_port.ds_ctrl = ds_ctrl;
	g_port.ds_tci = ds_tci;
	g_port.rc = omci_api_mcast_ext_vlan_set(ctx, bp, lan, 0, 0, ds_ctrl, ds_tci);
	return g_port.rc;
}

static int msc_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct omci_msc_inst *in = msc_inst(me->instance);
	struct me *prof, *zte;
	u16 prof_id;
	u8 ds_ctrl, us_ctrl;
	u16 ds_tci, us_tci;
	const u8 *pd;
	bool ext;
	int rc;
	if (!in)
		return OMCID_MCAST_ERR_MEM;
	if (mask & MSC_TBL_PKG) {
		rc = msc_pkg_set(in, nd + MSC_D_PKG);
		if (rc != 0)
			return rc;
	}
	if (in->lan >= 0 && !omcid_place_lan_owner(ctx, me->instance)) {
		in->tags = in->owner = false;
		return msc_unbind(ctx, mib, me, in);
	}
	if (in->lan >= 0) {
		msc_unbind_others(ctx, mib, in->lan, me->instance);
		if (g_port.held && g_port.lan == (u16)in->lan)
			(void)omci_mcast_port_tv_clear(ctx);
	}
	prof_id =in->n ? get_be16(in->pkg[0] + 10) : get_be16(nd + MSC_D_MOP);
	prof = mib_me_find(mib, 309, prof_id);
	if (!prof)
		prof = mib_me_find(mib, 65531, prof_id);
	in->tags = in->owner = false;
	if (!prof)
		return 0;
	in->bound = in->lan >= 0;       /* from here this subscriber writes its LAN's pair and static flows */
	profile_sacl_apply(ctx, mib, in, true, prof_id);
	ext = prof->class_id != 309;
	pd = prof->data;
	us_ctrl = pd[MOP_D_US_CTRL];
	us_tci = get_be16(pd + MOP_D_US_TCI);
	zte = mib_me_find(mib, ZTE_CLASS, prof_id);
	if (zte) {
		ds_ctrl = 0;
		ds_tci = 0;
	} else {
		const u8 *t = pd + (ext ? EMOP_D_DS_TCI : MOP_D_DS_TCI);
		ds_ctrl = t[0];
		ds_tci = get_be16(t + 1);
		(void)omcid_alu_mc_tags(mib, me->instance, &us_ctrl, &ds_ctrl, &ds_tci, NULL, NULL);
	}
	in->owner = !zte && omcid_place_mc_tags(mib, me->instance, &us_ctrl, &us_tci, &ds_ctrl, &ds_tci);
	in->tags = true;
	in->us_ctrl = us_ctrl;
	in->us_tci = us_tci;
	in->ds_ctrl = ds_ctrl;
	in->ds_tci = ds_tci;
	in->rc = omci_api_mcast_ext_vlan_set(ctx, me->instance, (u16)in->lan, us_ctrl, us_tci, ds_ctrl, ds_tci);
	if (in->rc != 0)
		return OMCID_MCAST_ERR_DRV;
	if (zte) {
		u8 zd[OMCID_ME_DATA_MAX];
		omcid_me_data_read(ctx, mib, zte, zd);
		if (omci_api_mcast_zte_ext_vlan_set(ctx, me->instance, (u16)in->lan, zd[0], zd[1], zd + 2) != 0)
			return OMCID_MCAST_ERR_DRV;
	}
	if (mask & MSC_MOP_BIT)
		return omci_mcc_port_reset(ctx, me->instance);
	return 0;
}

int omci_mcast_msc_retag(struct omci_ctx *ctx, struct mib *mib, u16 inst)
{
	struct me *m = mib ? mib_me_find(mib, 310, inst) : NULL;
	if (!m)
		return -11;
	return msc_update(ctx, mib, m, m->data, 0);
}

void omci_mcast_lan_owner_sync(struct omci_ctx *ctx, struct mib *mib)
{
	if (!mib)
		return;
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m)) {
		struct omci_msc_inst *in = msc_inst(m->instance);
		if (in && in->lan >= 0 && in->bound != omcid_place_lan_owner(ctx, m->instance))
			(void)msc_update(ctx, mib, m, m->data, 0);
	}
}

static enum omci_result msc_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct omci_msc_inst *in = msc_inst(me->instance);
	(void)ctx; (void)mib;
	*size = 0;
	if (in && attr == 7)
		return OMCI_MR_OK;
	if (!in || attr != 6 || in->n * MSC_ROW > cap)
		return OMCI_MR_PROC_ERR;
	for (u32 i = 0; i < in->n; i++) {
		memcpy(buf + MSC_ROW * i, in->pkg[i], 12);
		memset(buf + MSC_ROW * i + 12, 0, 8);
	}
	*size = in->n * MSC_ROW;
	return OMCI_MR_OK;
}

static int msc_teardown(struct omci_ctx *ctx, struct mib *mib, struct me *me, struct omci_msc_inst *in)
{
	if (!in->bound) {
		msc_pkg_free(in);
		in->used = false;
		return 0;
	}
	in->bound = false;
	for (u32 i = 0; i < in->n; i++)
		profile_sacl_apply(ctx, mib, in, false, get_be16(in->pkg[i] + 10));
	msc_pkg_free(in);
	profile_sacl_apply(ctx, mib, in, false, get_be16(me->data + MSC_D_MOP));
	if (in->lan >= 0 && (omci_api_mcast_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0 ||
			     omci_api_mcast_zte_ext_vlan_clear(ctx, me->instance, (u16)in->lan) != 0))
		return OMCID_MCAST_ERR_DRV;
	in->used = false;
	return omci_mcc_port_reset(ctx, me->instance);
}

static enum omci_result msc_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct omci_msc_inst *in;
	struct me *bp;
	enum omci_result r;
	u8 lan;
	int rc = 0;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	in = msc_alloc(me->instance);
	if (!in)
		return create_fail(mib, me, rsp, OMCI_MR_DEVICE_BUSY, 0);
	in->lan = -1;
	bp = mib_me_find(mib, 47, me->instance);
	if (me->data[MSC_D_TYPE] != 0)
		rc = OMCI_API_ERROR;
	else if (!bp)
		rc = -11;                                               /* mib_me_find's error: the create worker answers 3 */
	else if (bp->data[3] != 1 && bp->data[3] != 11 && bp->data[3] != 7)
		rc = OMCID_MCAST_ERR_INVAL;
	else if (omci_api_uni2lan(ctx, get_be16(bp->data + 4), &lan) != 0)
		rc = OMCI_API_ERROR;
	if (rc == 0) {
		in->lan = lan;
		rc = msc_update(ctx, mib, me, me->data, dp_sbc_layout(me->cls));   /* (the Create's layout) */
	}
	if (rc == 0 && omcid_place_lan_owner(ctx, me->instance))
		rc = omci_mcc_port_reset(ctx, me->instance);          /* non-owner's (the LAN's joins are the owner's) */
	if (rc != 0)   /* the create worker's mapping: -12 / -11 -> 3, -4 -> 6, any other -> 1 */
		return create_fail(mib, me, rsp, (rc == -11 || rc == -12) ? OMCI_MR_PARAM_ERR :
				   rc == -4 ? OMCI_MR_DEVICE_BUSY : OMCI_MR_PROC_ERR, 0);   /* its shutdown (msc_shutdown) runs there */
	return create_ok(mib, rsp);
}

/* the class shutdown: msc_teardown for an instance with internal data, the data freed. A
 * Delete (the generic one), a failed init, a MIB reset and the SIGTERM shutdown all reach it through mib_me_delete. */
static void msc_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct omci_msc_inst *in = msc_inst(me->instance);
	if (in) {
		(void)msc_teardown(ctx, mib, me, in);
		in->used = false;
	}
}

static u32 msc_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct omci_msc_inst *in = msc_inst(me->instance);
	return in && attr == 6 ? in->n * MSC_ROW : 0u;
}

static const struct omci_tbl_class msc_tbl = { .tbl_mask = MSC_TBL_PKG | MSC_TBL_PREVIEW, .copy = msc_copy, .update = msc_update,
					      .ops = NULL, .need = msc_need };

/* =============================================================================== 311 Multicast subscriber monitor === */
static const struct me_attr msm_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 1, .name = "ME type" },
	{ .number = 2, .size = 4,  .offset = 1,  .readable = 1, .writable = 0, .name = "Current multicast bandwidth" },
	{ .number = 3, .size = 4,  .offset = 5,  .readable = 1, .writable = 0, .name = "Join messages counter" },
	{ .number = 4, .size = 4,  .offset = 9,  .readable = 1, .writable = 0, .name = "Bandwidth exceeded counter" },
	{ .number = 5, .size = 24, .offset = 13, .readable = 1, .writable = 0, .name = "IPv4 active group list table" },
	{ .number = 6, .size = 58, .offset = 37, .readable = 1, .writable = 0, .name = "IPv6 active group list table" },
};

static enum omci_result msm_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	(void)mib; (void)me;
	max_check(exec, 1, d[MSM_D_TYPE], 1);
	return OMCI_MR_OK;
}

static enum omci_result msm_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	u32 row = attr == 5 ? 24u : 58u, num = 0;
	(void)mib;
	*size = 0;
	if (attr != 5 && attr != 6)
		return OMCI_MR_PROC_ERR;
	if (omci_mcc_port_agl_get(ctx, me->instance, row, NULL, 0, &num) != 0 || num * row > cap)
		return OMCI_MR_PROC_ERR;
	if (num && omci_mcc_port_agl_get(ctx, me->instance, row, buf, num * row, &num) != 0)
		return OMCI_MR_PROC_ERR;
	*size = num * row;
	return OMCI_MR_OK;
}

static enum omci_result msm_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	bool failed = false;
	if (req->content_len >= 2) {
		u16 mask = get_be16(req->content);
		static const u8 attr[3] = { 2, 3, 4 }, off[3] = { MSM_D_CURBW, MSM_D_JOINS, MSM_D_BWEXC };
		for (u8 t = 0; t < 3; t++) {
			u32 v = 0;
			if (!(mask & omci_attr_bit(attr[t])))
				continue;
			if (omci_mcc_port_monitor_data_get(ctx, me->instance, t, &v) != 0)
				failed = true;
			else
				set_be32(me->data + off[t], v);
		}
	}
	return hooked_get(ctx, mib, me, req, rsp, failed);
}

static int msm_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	static const u8 off[3] = { MSM_D_CURBW, MSM_D_JOINS, MSM_D_BWEXC };
	(void)mib;
	for (u8 t = 0; t < 3; t++) {
		u32 v = 0;
		if (omci_mcc_port_monitor_data_get(ctx, me->instance, t, &v) == 0)
			set_be32(data + off[t], v);
	}
	return 0;
}

static enum omci_result msm_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	(void)ctx;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	if (me->data[MSM_D_TYPE] != 0)                /* init: -1 -> 1 */
		return create_fail(mib, me, rsp, OMCI_MR_PROC_ERR, 0);
	if (!mib_me_find(mib, 47, me->instance))      /* mib_me_find's -11 -> 3 (the create worker) */
		return create_fail(mib, me, rsp, OMCI_MR_PARAM_ERR, 0);
	return create_ok(mib, rsp);
}


static u32 msm_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	u32 row = attr == 5 ? 24u : 58u, num = 0;
	if ((attr != 5 && attr != 6) || omci_mcc_port_agl_get(ctx, me->instance, row, NULL, 0, &num) != 0)
		return 0;
	return num * row;
}

static const struct omci_tbl_class msm_tbl = { .tbl_mask = 0x0c00u, .copy = msm_copy, .update = NULL, .ops = NULL,
					      .need = msm_need };

/* =============================================================================== the timers (daemon hook) ====== */
static struct mib *timer_mib;   /* the MIB the timers refresh (the last one a Create / Set / reset saw) */

void omci_mcast_timers_run(struct omci_ctx *ctx, u64 now_ms)
{
	u32 fired = 0;
	struct mib *mib = ctx && ctx->mib ? ctx->mib : timer_mib;
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		struct omci_mop_inst *t = omcid_pool_at(&mop_tab, i);
		if (t->used && t->timer && now_ms >= t->timer_due) {
			t->timer = false;
			fired++;
		}
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		struct omci_emop_inst *t = omcid_pool_at(&emop_tab, i);
		if (t->used && t->timer && now_ms >= t->timer_due) {
			t->timer = false;
			fired++;
		}
	}
	if (!mib)
		return;
	while (fired--)   /* one refresh of every ME 310 per expired timer, as stock's one handler run per timer */
		for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m))
			(void)msc_update(ctx, mib, m, m->data, 0);
	zte_timers_run(ctx, mib, now_ms);   /* ME 65282's 1-s timers */
}

s64 omci_mcast_timers_next(void)
{
	s64 best = -1;
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		const struct omci_mop_inst *t = omcid_pool_at(&mop_tab, i);
		if (t->used && t->timer && (best < 0 || (s64)t->timer_due < best))
			best = (s64)t->timer_due;
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		const struct omci_emop_inst *t = omcid_pool_at(&emop_tab, i);
		if (t->used && t->timer && (best < 0 || (s64)t->timer_due < best))
			best = (s64)t->timer_due;
	}
	{
		s64 z = zte_timers_next();
		if (z >= 0 && (best < 0 || z < best))
			best = z;
	}
	return best;
}

/* ============================================================================= 65282 ZTE extended multicast operations profile (ZTE OLTs) */
/* The class (DATA): Create / Delete / Set / Get (the
 * generic handlers), init, shutdown, validate = default_me_validate (attr 1 ENUM {0, 1, 2}, attr 2
 * UINT 0..6), update; no get hook, no table attribute; data 26 B = 1 Control mode (1) · 2 Number of translation
 * entries (1) · 3 VLAN translation table (24 = 6 rows of 4 B), all set-by-create.
 * What it does (INFERENCE from the code below): every Create / changed Set (re)arms a 1-s timer; when it fires, every ME 310
 * re-runs its update with an empty mask — which re-programs the MC ext-VLAN with the DS control zeroed and, because this ME
 * exists, the ZTE DS translation (msc_update). So a 65282 change reaches the hardware 1 s later, once per burst. */
static struct zte_tmr *zte_slot(u16 inst, bool alloc)
{
	struct zte_tmr *free_slot;
	for (u32 i = 0; i < omcid_pool_cap(&zte_tab); i++)
		if (zte_at(i)->used && zte_at(i)->inst == inst)
			return zte_at(i);
	if (!alloc || !(free_slot = omcid_pool_take(&zte_tab, NULL)))
		return NULL;
	memset(free_slot, 0, sizeof *free_slot);
	free_slot->used = true;
	free_slot->inst = inst;
	return free_slot;
}

static enum omci_result zte_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct zte_tmr *t = zte_slot(me->instance, true);
	(void)ctx; (void)mib;
	if (!t)
		return OMCI_MR_PROC_ERR;   /* the vendor's failed malloc of the 4-B internal (the memory floor refused a chunk) */
	t->armed = true;
	t->due = omci_mcc_now_ms() + ZTE_TIMER_MS;
	return OMCI_MR_OK;
}

static void zte_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct zte_tmr *t = zte_slot(me->instance, false);
	(void)ctx; (void)mib;
	if (t)
		memset(t, 0, sizeof *t);
}

static void zte_fire(struct omci_ctx *ctx, struct mib *mib, struct zte_tmr *t)
{
	t->armed = false;
	if (!mib || !mib_me_find(mib, ZTE_CLASS, t->inst))
		return;
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m)) {
		if (m->flags & OMCI_ME_F_INACTIVE) {
			if (ctx && ctx->run.hook)
				ctx->run.hook(ctx, "update", m->class_id, m->instance);
			continue;
		}
		if (omcid_me_update(ctx, mib, m, NULL, 0) != OMCI_MR_OK)
			break;
	}
}

static void zte_timers_run(struct omci_ctx *ctx, struct mib *mib, u64 now_ms)
{
	for (;;) {
		struct zte_tmr *first = NULL;
		for (u32 i = 0; i < omcid_pool_cap(&zte_tab); i++)
			if (zte_at(i)->used && zte_at(i)->armed && now_ms >= zte_at(i)->due &&
			    (!first || zte_at(i)->due < first->due))
				first = zte_at(i);
		if (!first)
			return;
		zte_fire(ctx, mib, first);   /* the earliest first, as the vendor's timeout list fires them */
	}
}

static s64 zte_timers_next(void)
{
	s64 best = -1;
	for (u32 i = 0; i < omcid_pool_cap(&zte_tab); i++)
		if (zte_at(i)->used && zte_at(i)->armed && (best < 0 || (s64)zte_at(i)->due < best))
			best = (s64)zte_at(i)->due;
	return best;
}

static const struct me_attr zte_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0, .readable = 1, .writable = 1, .name = "Control mode" },
	{ .number = 2, .size = 1,  .offset = 1, .readable = 1, .writable = 1, .name = "Number of translation entries" },
	{ .number = 3, .size = 24, .offset = 2, .readable = 1, .writable = 1, .name = "VLAN translation table" },
};

/* ================================================================================ the static me_class tables = */
static const struct me_class me_mgi = {
	.class_id = 281, .name = "Multicast GEM interworking termination point",
	.attrs = mgi_attrs, .nattr = (u8)ARRAY_LEN(mgi_attrs), .data_size = MGI_SIZE,
	.sbc_mask = 0xF300,   /* attrs 1-4, 7, 8 (DATA: model prop 'S') */
	.validate = mgi_validate,
	.data_read = mgi_data_read,
	.shutdown_ex = mgi_shutdown,
	.tbl = &mgi_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = mgi_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = mgi_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
	},
};

static const struct me_class me_mop = {
	.class_id = 309, .name = "Multicast operations profile",
	.attrs = mop_attrs, .nattr = (u8)ARRAY_LEN(mop_attrs), .data_size = MOP_SIZE,
	.sbc_mask = 0xFC79,   /* attrs 1-6, 10-13, 16 */
	.validate = mop_validate,
	.shutdown_ex = mop_shutdown,
	.tbl = &mop_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = mop_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
	},
};

static const struct me_class me_emop = {
	.class_id = 65531, .name = "Extended multicast operations profile",
	.attrs = emop_attrs, .nattr = (u8)ARRAY_LEN(emop_attrs), .data_size = EMOP_SIZE,
	.sbc_mask = 0xFC59,   /* attrs 1-6, 10, 12, 13, 16 */
	.validate = emop_validate,
	.shutdown_ex = mop_shutdown,
	.tbl = &emop_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = emop_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
	},
};

static const struct me_class me_msc = {
	.class_id = 310, .name = "Multicast subscriber config info",
	.attrs = msc_attrs, .nattr = (u8)ARRAY_LEN(msc_attrs), .data_size = MSC_SIZE,
	.sbc_mask = 0xF800,   /* attrs 1-5 */
	.validate = msc_validate,
	.shutdown_ex = msc_shutdown,
	.tbl = &msc_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = msc_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
		[OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};

static const struct me_class me_msm = {
	.class_id = 311, .name = "Multicast subscriber monitor",
	.attrs = msm_attrs, .nattr = (u8)ARRAY_LEN(msm_attrs), .data_size = MSM_SIZE,
	.sbc_mask = 0x8000,   /* attr 1 */
	.validate = msm_validate,
	.data_read = msm_data_read,
	.tbl = &msm_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = msm_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = omci_tbl_set,
		[OMCI_ACT_GET] = msm_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next,
	},
};

/* 65282: Create = the generic create worker (validate, then mib_me_create + the init: the internal, then me_data_write
 * = validate again + the update above, which arms the timer) — dp_create's shape; Set / Get / Delete the generic ones. */
static const struct me_class me_zte = {
	.class_id = ZTE_CLASS, .name = "ZTE extended multicast operations profile",
	.attrs = zte_attrs, .nattr = (u8)ARRAY_LEN(zte_attrs), .data_size = 26,
	.sbc_mask = 0xE000,   /* attrs 1-3 (model prop 'S') */
	.update = zte_update,
	.shutdown_ex = zte_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = omcid_generic_delete, [OMCI_ACT_SET] = dp_set,
		[OMCI_ACT_GET] = omci_generic_get,
	},
};

static const struct me_class *const mcast_classes[] = { &me_mgi, &me_mop, &me_msc, &me_msm, &me_emop, &me_zte };

static void mcast_reset(struct omci_ctx *ctx)
{
	if (ctx) {
		omci_mcc_ports_forget(ctx);            /* (a group joined on a port no ME 310 names) */
		(void)omci_mcast_port_tv_clear(ctx);   /* no ME owns the router port's own TV program — cleared here */
		timer_mib = ctx->mib;
	} else {
		omci_api_mcast_reset();
		omci_mcc_reset();
		memset(&g_port, 0, sizeof g_port);
		timer_mib = NULL;
	}
	for (u32 i = 0; i < omcid_pool_cap(&mop_tab); i++) {
		struct omci_mop_inst *t = omcid_pool_at(&mop_tab, i);
		omcid_rows_free(&t->dmem);
		omcid_rows_free(&t->smem);
	}
	for (u32 i = 0; i < omcid_pool_cap(&emop_tab); i++) {
		struct omci_emop_inst *t = omcid_pool_at(&emop_tab, i);
		omcid_rows_free(&t->dmem);
		omcid_rows_free(&t->smem);
	}
	for (u32 i = 0; i < omcid_pool_cap(&mgi_tab); i++) {
		struct omci_mgi_inst *t = omcid_pool_at(&mgi_tab, i);
		omcid_rows_free(&t->v4mem);
		omcid_rows_free(&t->v6mem);
	}
	for (u32 i = 0; i < omcid_pool_cap(&msc_tab); i++)
		omcid_rows_free(&((struct omci_msc_inst *)omcid_pool_at(&msc_tab, i))->pkgmem);
	omcid_pool_release(&mgi_tab);
	omcid_pool_release(&mop_tab);
	omcid_pool_release(&emop_tab);
	omcid_pool_release(&msc_tab);
	omcid_pool_release(&zte_tab);
	memset(mgi_base, 0, sizeof mgi_base);
	memset(mop_base, 0, sizeof mop_base);
	memset(emop_base, 0, sizeof emop_base);
	memset(msc_base, 0, sizeof msc_base);
	memset(zte_base, 0, sizeof zte_base);
}

static const struct omcid_group mcast_group = {
	"mcast", mcast_classes, (u32)ARRAY_LEN(mcast_classes), NULL, 0, mcast_reset
};
OMCID_GROUP(mcast_group);
