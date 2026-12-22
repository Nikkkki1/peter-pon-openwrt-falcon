/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_alarm.h"   /* the ONU-data Get-all-alarms handlers */
#include "omcid_equip.h"   /* the ONU-G / ONU2-G hooks (handler group "equip", omcid_me_equip.c) */
#include "omcid_kb_ids.h"   /* the OLT vendor ids, generated from src/kb/kb.json */
#include "omcid_persona.h"   /* the stock ONT's attribute access (ME 278 Policy) */
#include "omcid_present.h"
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

/* ---- ONU-Data (class 2) — attr 1 MIB-data-sync (DATA: model class 2) --------------------------------------- */
static const struct me_attr onu_data_attrs[] = {
	{ 1, 1, 0, 1, 1, "MIB data sync" },   /* prop RW: readable + writable */
};

/* ---- ONU-G (class 256) — 13 attrs (DATA: model class 256; sizes 4,14,8,1,1,1,1,1,1,24,12,1,2) --------------- */
static const struct me_attr onu_g_attrs[] = {
	{  1,  4,  0, 1, 0, "Vendor id" },
	{  2, 14,  4, 1, 0, "Version" },
	{  3,  8, 18, 1, 0, "Serial number" },
	{  4,  1, 26, 1, 0, "Traffic management option" },
	{  5,  1, 27, 1, 0, "Deprecated" },
	{  6,  1, 28, 1, 1, "Battery backup" },
	{  7,  1, 29, 1, 1, "Administrative state" },
	{  8,  1, 30, 1, 0, "Operational state" },
	{  9,  1, 31, 1, 0, "ONU survival time" },
	{ 10, 24, 32, 1, 0, "Logical ONU ID" },
	{ 11, 12, 56, 1, 0, "Logical password" },
	{ 12,  1, 68, 1, 1, "Credentials status" },
	{ 13,  2, 69, 1, 0, "Extended TC-layer options" },
};

/* ---- ONU2-G (class 257) — 14 attrs (DATA: model class 257; sizes 20,1,2,1,1,2,1,1,2,4,2,1,2,2) --------------- */
static const struct me_attr onu2_g_attrs[] = {
	{  1, 20,  0, 1, 0, "Equipment id" },
	{  2,  1, 20, 1, 0, "OMCC version" },
	{  3,  2, 21, 1, 0, "Vendor product code" },
	{  4,  1, 23, 1, 0, "Security capability" },
	{  5,  1, 24, 1, 1, "Security mode" },
	{  6,  2, 25, 1, 0, "Total priority queue number" },
	{  7,  1, 27, 1, 0, "Total traffic scheduler number" },
	{  8,  1, 28, 1, 0, "Deprecated" },
	{  9,  2, 29, 1, 0, "Total GEM port-ID number" },
	{ 10,  4, 31, 1, 0, "SysUpTime" },
	{ 11,  2, 35, 1, 0, "Connectivity capability" },
	{ 12,  1, 37, 1, 1, "Current connectivity mode" },
	{ 13,  2, 38, 1, 0, "QoS configuration flexibility" },
	{ 14,  2, 40, 1, 1, "Priority queue scale factor" },
};

/* ---- init hooks: reported defaults only (the real me_update -> omci_api_* is a later subsystem) ------------- */
static void onu_g_init(struct mib *mib, struct me *me)
{
	memcpy(me->data + 0, KB_VENDOR_HWTC, 4);     /* Vendor id (INFERENCE default: the unit's vendor) */
	memcpy(me->data + 4, "MA5671A", 7);  /* Version (rest zero-filled) */
	me->data[26] = 1;                        /* Traffic management option = 1 (rate-controlled) */
	me->data[30] = 1;                        /* Operational state = enabled */
	omcid_onu_g_init(mib, me);
}

static enum omci_result onu_g_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, omcid_onu_g_init);
}

static enum omci_result onu2_g_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, omcid_onu2_g_init);
}

static void onu2_g_init(struct mib *mib, struct me *me)
{
	me->data[25] = 0x00; me->data[26] = 0x08; /* Total priority queue number = 8 (attr 6, offset 25) */
	me->data[27] = 0x04;                      /* Total traffic scheduler number = 4 (attr 7) */
	me->data[40] = 0x00; me->data[41] = 0x01; /* Priority queue scale factor = 1 (attr 14) */
	me->data[23] = 1;
	me->data[24] = 1;
	me->data[28] = 1;
	omcid_onu2_g_init(mib, me);
}

/* ========================================================================= generic action handlers (shared) */
static const struct me_attr *attr_by_number(const struct me_class *cls, u8 number)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == number)
			return &cls->attrs[i];
	return NULL;
}

u8 omcid_get_result(u16 mask, u16 undef, u16 failed, u16 *amask, u16 *opt, u16 *exec)
{
	*opt = 0;
	*exec = failed;
	if (!undef && !failed)
		return (u8)OMCI_MR_OK;
	u8 gu = omcid_persona_slot(OMCID_POL_GET_UNDEFINED);   /* ONE slot, one word */
	if (undef && gu == OMCID_GU_9_MASKS) {
		*amask = (u16)(*amask & ~failed);
		*opt = undef;
		*exec = (u16)(mask & ~undef & ~*amask);
		return (u8)OMCI_MR_ATTR_FAILED;
	}
	*amask = 0;
	if (!undef)
		return (u8)OMCI_MR_ATTR_FAILED;
	switch (gu) {
	case OMCID_GU_1:
		*exec = 0;
		return (u8)OMCI_MR_PROC_ERR;
	case OMCID_GU_9_BARE:
		*exec = 0;
		return (u8)OMCI_MR_ATTR_FAILED;
	case OMCID_GU_3:
		*exec = 0;
		return (u8)OMCI_MR_PARAM_ERR;
	default:
		break;
	}
	*opt = undef;
	return (u8)OMCI_MR_ATTR_FAILED;
}

enum omci_result omci_generic_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	return omci_generic_get_failed(ctx, mib, me, req, rsp, 0);
}

enum omci_result omci_generic_get_failed(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp, u16 failed)
{
	u16 mask, amask = 0, exec = 0, undef = 0, opt;
	u8 vals[OMCI_EXT_CONTENT_MAX];
	u32 nv = 0, max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	u8 result;
	u16 valid = mib ? omcid_me_valid_mask(mib, me->cls) : 0xFFFFu;
	bool masked = omcid_persona_slot(OMCID_POL_GET_UNDEFINED) == OMCID_GU_9_MASKS;   /* the answer names what it returns */
	(void)ctx;
	if (req->content_len < 2) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
		return OMCI_MR_PROC_ERR;
	}
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *at;
		if (!(mask & bit))
			continue;
		at = attr_by_number(me->cls, n);
		if (!at || !(valid & bit)) {        /* undefined: the class lacks it, or the OMCC version gates it */
			undef |= bit;
		} else {
			struct omcid_attr_shown sh;
			omcid_attr_shown(mib, me->cls, n, &sh);
			if (!sh.defined || !sh.readable)
				exec |= bit;
		}
	}
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *at;
		if (!(mask & bit))
			continue;
		at = attr_by_number(me->cls, n);
		if (!at)
			continue;                       /* its zero-size read fails: flagged above */
		if (masked && ((undef | exec) & bit))
			continue;                       /* MecMgr's walk takes only the valid attributes (validSet) */
		if (nv + at->size > max)
			break;                          /* the rest is not read, not reported */
		if (failed & bit) {
			exec |= bit;                    /* its read failed: no value, no offset */
			continue;
		}
		{
			/* an attribute the stock ONT's record holds unsupported — no byte of it in the answer (the
			 * stock sends no value of an attribute it does not serve): zeros where an absent one's bytes would stand */
			struct omcid_attr_shown hs;
			omcid_attr_shown(mib, me->cls, n, &hs);
			if (hs.held)
				memset(vals + nv, 0, at->size);
			else
				memcpy(vals + nv, me->data + at->offset, at->size);
		}
		nv += at->size;
		amask |= bit;
	}
	result = omcid_get_result(mask, undef, exec, &amask, &opt, &exec);
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, amask);
	if (req->extended) {
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		omci_rsp_put_bytes(rsp, vals, nv);
	} else {
		static const u8 pad[OMCI_BASELINE_GET_VALUES_MAX];
		omci_rsp_put_bytes(rsp, vals, nv);
		omci_rsp_put_bytes(rsp, pad, OMCI_BASELINE_GET_VALUES_MAX - nv);
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
	}
	return (enum omci_result)result;
}

void omcid_set_rsp(struct omci_rsp *rsp, enum omci_result r, u16 opt, u16 exec)
{
	omci_rsp_put_u8(rsp, (u8)r);
	omci_rsp_put_be16(rsp, opt);
	omci_rsp_put_be16(rsp, exec);
}

u16 omcid_me_nsup_mask(const struct mib *mib, const struct me_class *cls)
{
	u16 m = 0;
	for (u8 i = 0; cls && i < cls->nattr; i++) {
		struct omcid_attr_shown sh;
		u8 n = cls->attrs[i].number;
		omcid_attr_shown(NULL, cls, n, &sh);
		if (!sh.defined)
			m |= (u16)(0x8000u >> (n - 1));
	}
	(void)mib;
	return m;
}

bool omcid_set_perm(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		    u16 *mask_out, enum omci_result *res)
{
	u16 mask, valid, nsup = omcid_me_nsup_mask(mib, me->cls), wr = 0;
	if (req->content_len < 2) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
		*res = OMCI_MR_PROC_ERR;
		return false;
	}
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	valid = mib ? omcid_me_valid_mask(mib, me->cls) : 0xFFFFu;
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *at = attr_by_number(me->cls, n);
		struct omcid_attr_shown sh;
		if (!at) {
			valid &= (u16)~bit;
			continue;
		}
		omcid_attr_shown(mib, me->cls, n, &sh);
		if (sh.writable)
			wr |= bit;
	}
	if ((mask & (u16)~valid) || (mask & nsup)) {
		omcid_set_rsp(rsp, OMCI_MR_ATTR_FAILED, (u16)(~mask & nsup), mask);
		*res = OMCI_MR_ATTR_FAILED;
		return false;
	}
	if (mib && mib->origin == OMCID_ORIGIN_OLT) {
		s16 vr = omcid_persona_value_refusal(me, req);
		if (vr >= 0) {
			omcid_set_rsp(rsp, (enum omci_result)vr, 0, 0);
			*res = (enum omci_result)vr;
			return false;
		}
	}
	if (mask & (u16)~wr) {
		omcid_set_rsp(rsp, OMCI_MR_ATTR_FAILED, (u16)(~mask & nsup), mask);
		*res = OMCI_MR_ATTR_FAILED;
		return false;
	}
	*mask_out = mask;
	return true;
}

bool omcid_set_front(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		     u16 *mask_out, u8 *stage, enum omci_result *res)
{
	u16 mask;
	u32 cur = 2;
	if (!omcid_set_perm(mib, me, req, rsp, &mask, res))
		return false;
	memcpy(stage, me->data, OMCID_ME_DATA_MAX);
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at;
		if (!(mask & (0x8000u >> (n - 1))))
			continue;
		at = attr_by_number(me->cls, n);
		if (cur + at->size > req->content_len) {
			omcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);
			*res = OMCI_MR_PROC_ERR;
			return false;
		}
		memcpy(stage + at->offset, req->content + cur, at->size);
		cur += at->size;
	}
	*mask_out = mask;
	return true;
}

/* ========================================================================= ONU-Data (2) specific handlers */
/* The MIB-data-sync lives in struct mib (one source of truth across a reset); ONU-Data's Get/Set read/write it. */
static enum omci_result onu_data_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp = *me;
	tmp.data[0] = mib_data_sync_get(mib);
	return omci_generic_get(ctx, mib, &tmp, req, rsp);
}

static enum omci_result onu_data_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 mask;
	u8 stage[OMCID_ME_DATA_MAX];
	enum omci_result r;
	(void)ctx;
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &r))
		return r;
	if (mask & 0x8000u)
		mib_data_sync_set(mib, stage[0]);
	omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);   /* the generic Set's answer: result, optional mask, execution mask */
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static enum omci_result onu_data_mib_reset(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					   const struct omci_msg *req, struct omci_rsp *rsp)
{
	int rc;
	(void)me; (void)req;
	rc = mib_reset_ex(ctx, mib, false);
	omci_rsp_put_u8(rsp, rc ? (u8)OMCI_MR_PROC_ERR : (u8)OMCI_MR_OK);
	return rc ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* a snapshot whose copy failed (at the MIB reset or at the last upload) is taken again, whatever the data sync */
static enum omci_result onu_data_mib_upload(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					    const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)me;
	if ((mib->mib_data_sync != 0 || mib->copy_failed) && mib_copy_ex(ctx, mib) != 0)
		rsp->mt = (u8)(rsp->mt & ~OMCI_MT_AK);   /* no reply (main sends only AK responses) */
	omcid_present_upload_seen();
	omci_rsp_put_be16(rsp, req->extended ? mib->copy_num_ext : (u16)mib->copy_num);
	if (mib->copy_num == 0)
		return OMCI_MR_PROC_ERR;
	mib_copy_arm(ctx, mib);
	return OMCI_MR_OK;
}

/* MIB upload next: an empty snapshot (never taken, or cleared by the timeout) -> "MIB upload next timeout",
 * nothing written (baseline: an all-zero content). Baseline: entry seq = class, instance, mask, its 26 value bytes
 * (zero-padded); past the end: all zero. Extended: mib_upload_next_ext. Both re-arm the timeout. */
static enum omci_result onu_data_mib_upload_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
						 const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 seq;
	(void)me;
	if (mib->copy_num == 0)
		return OMCI_MR_OK;
	if (req->content_len < 2)
		return OMCI_MR_PARAM_ERR;
	seq = (u16)((u32)req->content[0] << 8 | req->content[1]);
	if (req->extended) {
		static u8 buf[OMCID_EXT_UPLOAD_BUDGET];
		u32 n = mib_upload_next_ext(mib, seq, buf, sizeof buf);
		omci_rsp_put_bytes(rsp, buf, n);
	} else {
		const struct mib_copy_entry *e = mib_copy_at(mib, seq);
		if (e) {
			omci_rsp_put_be16(rsp, e->class_id);
			omci_rsp_put_be16(rsp, e->instance);
			omci_rsp_put_be16(rsp, e->attr_mask);
			omci_rsp_put_bytes(rsp, e->values, OMCID_MIB_COPY_VALUES);
		}
	}
	mib_copy_arm(ctx, mib);
	return OMCI_MR_OK;
}

/* ========================================================================= the static me_class table ------- */
static const struct me_class me_onu_data = {
	.class_id = 2, .name = "ONU data",
	.attrs = onu_data_attrs, .nattr = (u8)ARRAY_LEN(onu_data_attrs), .data_size = 1,
	.init = NULL, .shutdown = NULL, .validate = NULL, .update = NULL,
	.actions = {
		[OMCI_ACT_GET]             = onu_data_get,
		[OMCI_ACT_SET]             = onu_data_set,
		[OMCI_ACT_MIB_RESET]       = onu_data_mib_reset,
		[OMCI_ACT_MIB_UPLOAD]      = onu_data_mib_upload,
		[OMCI_ACT_MIB_UPLOAD_NEXT] = onu_data_mib_upload_next,
		[OMCI_ACT_GET_ALL_ALARMS]  = omcid_alarm_action_get_all_alarms,        /* the alarm group */
		[OMCI_ACT_GET_ALL_ALARMS_NEXT] = omcid_alarm_action_get_all_alarms_next,
	},
};

static const struct me_class me_onu_g = {
	.class_id = 256, .name = "ONU-G",
	.attrs = onu_g_attrs, .nattr = (u8)ARRAY_LEN(onu_g_attrs), .data_size = 71,
	.init = onu_g_init, .shutdown = NULL, .validate = omcid_onu_g_validate, .update = omcid_onu_g_update,
	.init_ex = onu_g_init_ex,
	.actions = {
		[OMCI_ACT_GET]       = omcid_onu_g_get,         /* serial (3) and Extended TC-layer options (13) read live */
		[OMCI_ACT_SET]       = omcid_onu_g_set,
		[OMCID_MT_TEST]      = omcid_onu_g_test,        /* actions[18] (G.988 Test = 18) */
		[OMCI_ACT_SYNC_TIME] = omcid_onu_g_sync_time,   /* actions[24] */
		[OMCI_ACT_REBOOT]    = omcid_reboot,            /* actions[25] (generic) */
	},
};

static const struct me_class me_onu2_g = {
	.class_id = 257, .name = "ONU2-G",
	.attrs = onu2_g_attrs, .nattr = (u8)ARRAY_LEN(onu2_g_attrs), .data_size = 42,
	.init = onu2_g_init, .shutdown = omcid_onu2_g_shutdown, .validate = omcid_onu2_g_validate,
	.update = omcid_onu2_g_update,
	.init_ex = onu2_g_init_ex,
	.actions = {
		[OMCI_ACT_GET] = omcid_onu2_g_get,              /* OMCC version (2) and SysUpTime (10) read live */
		[OMCI_ACT_SET] = omcid_onu2_g_set,
	},
};

static const struct me_class *const supported[] = { &me_onu_data, &me_onu_g, &me_onu2_g };
static const u16 default_classes[] = { 2, 256, 257 };

/* The omci_api id<->index maps + the bridge/DSCP state (ctx->api, used by the datapath and bridge groups) belong to
 * the MEs a MIB-Reset drops (4.5.0 omci_api_mapper_reset = mapper_shutdown + mapper_init). At MIB build ctx is NULL
 * and ctx->api is already empty (omci_ctx_open / the test's memset). */
static void base_reset(struct omci_ctx *ctx)
{
	if (ctx)
		omci_api_mapper_reset(ctx);
}

static const struct omcid_group base_group = {
	"base", supported, (u32)ARRAY_LEN(supported), default_classes, (u32)ARRAY_LEN(default_classes), base_reset
};
OMCID_GROUP(base_group);
