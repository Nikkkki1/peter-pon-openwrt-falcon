/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_table.h"
#include "omcid_rows.h"
#include "omcid_persona.h"   /* the persona OEM's answer to a Get with a table attribute and others */
#include "base/base.h"
#include <stdio.h>
#include <string.h>

/* ============================================================================================ the copy store == */
struct tbl_copy {
	u16 class_id;
	u16 instance;
	u8  attr;
	bool valid;
	bool armed;
	u32 size;
	u64 expires;
	u8  *buf;                    /* the copy: data, or big's mapping */
	struct omcid_rows big;       /* a copy larger than data[] (the class's `need`), given back when the slot
	                              * expires, is reset or holds a copy that fits data[] again */
	u8  data[OMCID_TBL_COPY_MAX];
};
static struct tbl_copy copies[OMCID_TBL_COPY_NUM];
static u64 (*tbl_now)(void);

void omci_tbl_clock_set(u64 (*now_ms)(void)) { tbl_now = now_ms; }

void omci_tbl_copy_reset(void)
{
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM; i++)
		omcid_rows_free(&copies[i].big);
	memset(copies, 0, sizeof copies);
}

static void tbl_expire(void)
{
	u64 now;
	if (!tbl_now)
		return;
	now = tbl_now();
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM; i++)
		if (copies[i].valid && copies[i].armed && now >= copies[i].expires) {
			copies[i].valid = false;
			copies[i].armed = false;
			copies[i].size = 0;
			omcid_rows_free(&copies[i].big);
		}
}

static void tbl_arm(struct tbl_copy *c)
{
	c->armed = tbl_now != NULL;
	c->expires = tbl_now ? tbl_now() + OMCID_TBL_COPY_TIMEOUT_MS : 0;
}

static struct tbl_copy *tbl_slot(u16 class_id, u16 instance, u8 attr)
{
	struct tbl_copy *c = NULL;
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM && !c; i++)
		if (copies[i].class_id == class_id && copies[i].instance == instance && copies[i].attr == attr)
			c = &copies[i];
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM && !c; i++)
		if (!copies[i].valid)
			c = &copies[i];   /* (its timeout is not pending: only tbl_expire makes a slot invalid, and it disarms) */
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM && !c; i++)
		if (copies[i].valid) {
			c = &copies[i];
			c->armed = false;   /* evicted: its timeout removed */
		}
	if (c) {
		c->class_id = class_id;
		c->instance = instance;
		c->attr = attr;
		c->size = 0;
		c->valid = true;
	}
	return c;
}

/* the buffer a copy of `need` bytes is made in: the slot's static data when it fits (a mapping the slot held is given back),
 * else its mapping grown to need under the memory floor (omcid_rows.h); NULL = refused. *cap = the buffer's size. */
static u8 *copy_buf(struct tbl_copy *c, u32 need, u32 *cap)
{
	char what[40];
	if (need <= sizeof c->data) {
		omcid_rows_free(&c->big);
		*cap = sizeof c->data;
		return c->data;
	}
	snprintf(what, sizeof what, "ME %u 0x%04x attribute %u copy", (unsigned)c->class_id, (unsigned)c->instance,
		 (unsigned)c->attr);
	if (omcid_rows_fit(&c->big, need, what) != 0)
		return NULL;
	*cap = c->big.bytes;
	return c->big.p;
}

static struct tbl_copy *tbl_find(u16 class_id, u16 instance, u8 attr)
{
	for (u32 i = 0; i < OMCID_TBL_COPY_NUM; i++)
		if (copies[i].class_id == class_id && copies[i].instance == instance && copies[i].attr == attr)
			return copies[i].valid ? &copies[i] : NULL;
	return NULL;
}

const struct me_attr *omci_tbl_attr(const struct me_class *cls, u8 number)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == number)
			return &cls->attrs[i];
	return NULL;
}


static void put32(struct omci_rsp *rsp, u32 v)
{
	omci_rsp_put_be16(rsp, (u16)(v >> 16));
	omci_rsp_put_be16(rsp, (u16)v);
}

static enum omci_result short_ext(struct omci_rsp *rsp)
{
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
	return OMCI_MR_PROC_ERR;
}

/* ======================================================================================================= Get == */
u8 omci_tbl_get_attr(struct mib *mib, const struct me *me, u16 mask)
{
	const struct me_class *cls = me->cls;
	const u16 valid = mib ? omcid_me_valid_mask(mib, cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = omci_attr_bit(n);
		const struct me_attr *at;
		struct omcid_attr_shown sh;
		if (!(mask & bit))
			continue;
		at = omci_tbl_attr(cls, n);
		if (!at || !(valid & bit))
			continue;
		omcid_attr_shown(mib, cls, n, &sh);   /* what the OLT is shown */
		if (!sh.defined || !sh.readable)
			continue;
		if (cls->tbl && (cls->tbl->tbl_mask & bit))
			return n;
	}
	return 0;
}

enum omci_result omci_tbl_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct me_class *cls = me->cls;
	u16 mask, exec = 0, opt = 0, mask_rsp = 0;
	u8 tattr = 0, result = OMCI_MR_OK;
	u32 size = 0, cap = 0;

	if (req->extended && req->content_len < 2)
		return short_ext(rsp);
	if (req->content_len < 2)
		return OMCI_MR_PARAM_ERR;
	mask = get_be16(req->content);
	const u16 valid = mib ? omcid_me_valid_mask(mib, cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = omci_attr_bit(n);
		const struct me_attr *at;
		struct omcid_attr_shown sh;
		if (!(mask & bit))
			continue;
		at = omci_tbl_attr(cls, n);
		if (at && (valid & bit))
			omcid_attr_shown(mib, cls, n, &sh);   /* what the OLT is shown */
		if (!at || !(valid & bit) || !sh.defined || !sh.readable) {
			exec |= bit;
			continue;
		}
		if (cls->tbl && (cls->tbl->tbl_mask & bit)) {
			if (tattr == 0)
				tattr = n;
			else
				exec |= bit;
		}
	}
	if (tattr == 0)
		return omci_generic_get(ctx, mib, me, req, rsp);   /* the non-table core is the base group's */

	/* the table get */
	tbl_expire();
	if (!cls->tbl->copy) {
		result = OMCI_MR_ATTR_FAILED;
		exec = omci_attr_bit(tattr);
	} else {
		struct tbl_copy *c = tbl_slot(me->class_id, me->instance, tattr);
		if (!c) {
			result = OMCI_MR_DEVICE_BUSY;
		} else if (!(c->buf = copy_buf(c, cls->tbl->need ? cls->tbl->need(ctx, me, tattr) : 0u, &cap)) ||
			   cls->tbl->copy(ctx, mib, me, tattr, c->buf, cap, &c->size) != OMCI_MR_OK || c->size > cap) {
			c->size = 0;
			result = OMCI_MR_ATTR_FAILED;
			exec = omci_attr_bit(tattr);
		} else {
			tbl_arm(c);
			mask_rsp = omci_attr_bit(tattr);
			size = c->size;
		}
	}
	if (result == OMCI_MR_OK && !req->extended && omcid_persona_slot(OMCID_POL_TABLE_WITH_OTHERS) == OMCID_TW_ALL &&
	    (mask & (u16)~mask_rsp & (u16)~exec)) {
		u8 vals[OMCI_BASELINE_GET_VALUES_MAX];
		u32 nv = 0;
		u16 am = 0;
		for (u8 n = 1; n <= 16; n++) {
			u16 bit = omci_attr_bit(n);
			const struct me_attr *at = omci_tbl_attr(cls, n);
			u32 sz = n == tattr ? 4u : at ? at->size : 0u;
			if (!(mask & bit) || (exec & bit) || !at || nv + sz > sizeof vals)
				continue;
			if (n == tattr) {
				vals[nv] = (u8)(size >> 24);
				vals[nv + 1] = (u8)(size >> 16);
				vals[nv + 2] = (u8)(size >> 8);
				vals[nv + 3] = (u8)size;
			} else {
				memcpy(vals + nv, me->data + at->offset, sz);
			}
			nv += sz;
			am |= bit;
		}
		omci_rsp_put_u8(rsp, result);
		omci_rsp_put_be16(rsp, am);
		omci_rsp_put_bytes(rsp, vals, nv);
		{
			static const u8 zero[OMCI_BASELINE_GET_VALUES_MAX];
			omci_rsp_put_bytes(rsp, zero, OMCI_BASELINE_GET_VALUES_MAX - nv);
		}
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		return (enum omci_result)result;
	}
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, mask_rsp);
	if (req->extended) {
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		put32(rsp, size);
	} else {
		static const u8 zero[21];
		put32(rsp, size);
		omci_rsp_put_bytes(rsp, zero, sizeof zero);
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
	}
	return (enum omci_result)result;
}

/* ================================================================================================== Get-Next == */
enum omci_result omci_tbl_get_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 mask, seq;
	u8 attr = 0, result = OMCI_MR_OK;
	u32 cap = req->extended ? OMCID_TBL_NEXT_EXTENDED : OMCID_TBL_NEXT_BASELINE;
	u32 size = 0;
	const u8 *src = NULL;
	struct tbl_copy *c;
	(void)ctx; (void)mib;

	if (req->content_len < 4) {
		if (req->extended)
			return short_ext(rsp);
		return OMCI_MR_PARAM_ERR;   /* unreachable: a baseline content is 32 bytes */
	}
	mask = get_be16(req->content);
	seq = get_be16(req->content + 2);
	for (u8 n = 1; n <= 16; n++)
		if (mask & omci_attr_bit(n)) {
			if (attr) {
				attr = 0xff;
				break;
			}
			attr = n;
		}
	tbl_expire();
	c = (attr && attr != 0xff) ? tbl_find(me->class_id, me->instance, attr) : NULL;
	if (!c) {
		result = OMCI_MR_PARAM_ERR;
	} else {
		u64 off = (u64)seq * cap;
		if (off + cap <= c->size)
			size = cap;
		else if (off < c->size)
			size = (u32)(c->size - off);
		if (size == 0) {
			result = OMCI_MR_PARAM_ERR;
		} else {
			src = c->buf + off;
			tbl_arm(c);
		}
	}
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, mask);
	if (src)
		omci_rsp_put_bytes(rsp, src, size);
	return (enum omci_result)result;
}

/* ======================================================================================================= Set == */
static void set_rsp(struct omci_rsp *rsp, u8 result, u16 exec)
{
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, 0);      /* optional-attribute mask: no class here declares an unsupported optional attribute */
	omci_rsp_put_be16(rsp, exec);
}

/* stage the attributes named by mask from values (vlen bytes) over a copy of me->data; DATA shape 4.5.0 me_data_fetch */
static bool stage_values(const struct me *me, u16 mask, const u8 *values, u32 vlen, u8 *stage)
{
	u32 cur = 0;
	memcpy(stage, me->data, OMCID_ME_DATA_MAX);
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at;
		if (!(mask & omci_attr_bit(n)))
			continue;
		at = omci_tbl_attr(me->cls, n);
		if (!at || cur + at->size > vlen)
			return false;
		memcpy(stage + at->offset, values + cur, at->size);
		cur += at->size;
	}
	return true;
}

/* validate + update + commit, shared by Set and each Set-table row. Returns the result byte; *exec = the execution mask. */
static u8 apply(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *stage, u16 mask, u16 *exec, bool skip_same,
		u16 *vexec)
{
	const struct me_class *cls = me->cls;
	u16 held = me->held;
	*exec = 0;
	if (skip_same && omcid_me_changed(me, stage, mask) == 0)
		return OMCI_MR_OK;
	if (omcid_class_validate(cls)) {
		u16 v = 0;
		if (omcid_class_validate(cls)(mib, me, stage, &v) != OMCI_MR_OK && skip_same)
			return OMCI_MR_PROC_ERR;
		if (v & mask) {
			*exec = (u16)(v & mask);
			if (vexec)
				*vexec = v;     /* the validate's whole execution mask (the Set answer's optional mask) */
			return OMCI_MR_PARAM_ERR;
		}
	}
	me->held &= (u16)~mask;
	/* me_update with the staged image: a class's update_ex (the framework hook, omcid.h) or the table framework's own */
	if (cls->update_ex ? cls->update_ex(ctx, mib, me, stage, mask) != OMCI_MR_OK
			   : (cls->tbl && cls->tbl->update && cls->tbl->update(ctx, mib, me, stage, mask) != 0)) {
		me->held = held;
		*exec = mask;
		return OMCI_MR_PARAM_ERR;
	}
	memcpy(me->data, stage, OMCID_ME_DATA_MAX);
	return OMCI_MR_OK;
}

enum omci_result omci_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, exec = 0, vexec = 0xFFFFu;
	u8 result;
	enum omci_result r;

	if (!omcid_set_perm(mib, me, req, rsp, &mask, &r))
		return r;
	if (!stage_values(me, mask, req->content + 2, (u32)req->content_len - 2u, stage)) {
		set_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	result = apply(ctx, mib, me, stage, mask, &exec, true, &vexec);
	omcid_set_rsp(rsp, (enum omci_result)result, result == OMCI_MR_PARAM_ERR ? (u16)(~vexec & omcid_me_nsup_mask(mib, me->cls)) : 0,
		      exec);
	if (result == OMCI_MR_OK)
		mib_data_sync_bump(mib);   /* 4.5.0 action thread l.818-822: a successful Create/Delete/Set bumps the sync */
	return (enum omci_result)result;
}

/* ================================================================================================= Set-table == */
enum omci_result omci_tbl_set_table(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct me_attr *at;
	u16 mask, exec;
	u8 attr = 0, result = OMCI_MR_OK;
	u32 left, size;
	const u8 *row;

	if (!req->extended) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_NOT_SUPPORTED);
		return OMCI_MR_NOT_SUPPORTED;
	}
	if (req->content_len < 2)
		return short_ext(rsp);
	mask = get_be16(req->content);
	for (u8 n = 1; n <= 16; n++)
		if (mask & omci_attr_bit(n)) {
			if (attr) {
				attr = 0;
				break;
			}
			attr = n;
		}
	at = attr ? omci_tbl_attr(me->cls, attr) : NULL;
	if (!at || !me->cls->tbl || !(me->cls->tbl->tbl_mask & omci_attr_bit(attr)) || at->size == 0) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);
		return OMCI_MR_PARAM_ERR;
	}
	size = (u32)req->content_len - 2u;
	if (size > OMCID_TBL_SET_TABLE_MAX)
		size = OMCID_TBL_SET_TABLE_MAX;
	if (size % at->size) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);    /* DATA: "Received malformed SET table message", result 1 */
		return OMCI_MR_PROC_ERR;
	}
	for (left = size, row = req->content + 2; left; left -= at->size, row += at->size) {
		u8 stage[OMCID_ME_DATA_MAX];
		memcpy(stage, me->data, sizeof stage);
		memcpy(stage + at->offset, row, at->size);
		if (apply(ctx, mib, me, stage, omci_attr_bit(attr), &exec, false, NULL) != OMCI_MR_OK) {
			result = OMCI_MR_PARAM_ERR;
			break;
		}
	}
	omci_rsp_put_u8(rsp, result);
	return (enum omci_result)result;
}
