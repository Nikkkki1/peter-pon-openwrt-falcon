/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_selfdesc.h"
#include "base/base.h"
#include <string.h>
#include <unistd.h>

#define SD_CLASS  287u
#define MED_CLASS 288u
#define ATT_CLASS 289u

static const struct omcid_sd_class *sd_rec(u16 cid)
{
	u32 lo = 0, hi = omcid_sd_nclasses;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		if (omcid_sd_classes[mid].class_id == cid)
			return &omcid_sd_classes[mid];
		if (omcid_sd_classes[mid].class_id < cid)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}


/* ======================================================================================================== 287 == */
static enum omci_result sd_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				u32 *size)
{
	(void)ctx; (void)me;
	if (attr == 1)
		*size = omcid_selfdesc_me_type_table(mib, buf, cap);
	else if (attr == 2)
		*size = omcid_selfdesc_msg_type_table(buf, cap);
	else
		return OMCI_MR_PROC_ERR;
	return OMCI_MR_OK;
}

static const struct omci_tbl_class sd_tbl = { .tbl_mask = 0xC000u, .copy = sd_copy, .update = NULL, .ops = NULL };

static const struct me_attr sd_attrs[] = {
	{ 1, 2, 0, 1, 0, "ME type table" },
	{ 2, 1, 2, 1, 0, "Message type table" },
};

static const struct me_class me_omci = {
	.class_id = SD_CLASS, .name = "OMCI",
	.attrs = sd_attrs, .nattr = (u8)ARRAY_LEN(sd_attrs), .data_size = 3,
	.tbl = &sd_tbl,
	.actions = { [OMCI_ACT_GET] = omci_tbl_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next },
};

/* ======================================================================================================== 288 == */
static u32 attr_count(const struct omcid_model_class *mc)
{
	u32 n = 0;
	while (n < 16u && omcid_model_attr(mc, (u8)(n + 1)))
		n++;
	return n;
}

static u32 attr_ids(const struct omcid_model_class *mc, u16 cid, u8 *buf, u32 cap, u32 at)
{
	u32 n = attr_count(mc);
	for (u32 i = 0; i < n && at + 2 <= cap; i++, at += 2)
		set_be16(buf + at, (u16)(i << 12 | (cid & 0xfffu)));
	return at;
}

static enum omci_result med_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				 u32 *size)
{
	u16 cid = me->instance;
	bool norec = (u16)(cid - 287u) < 2u || (cid & 0xfffu) == ATT_CLASS;
	const struct omcid_model_class *mc = omcid_model_find(cid);
	const struct omcid_sd_class *sc = sd_rec(cid);
	u32 n = 0;
	(void)ctx;
	*size = 0;
	switch (attr) {
	case 2:
		if (!norec && mc)
			n = attr_ids(mc, cid, buf, cap, 0);
		break;
	case 4:
		if (!norec && sc)
			for (u32 i = 0; i < sc->nalarm && n < cap; i++)
				buf[n++] = sc->alarms[i];
		break;
	case 5:
		if (!norec && mc)
			for (u8 a = 1; a <= 16 && n < cap; a++) {
				const struct omcid_model_attr *ma = omcid_model_attr(mc, a);
				if (ma && (ma->prop & OMCID_AP_AVC))
					buf[n++] = a;
			}
		break;
	case 7:
		if (cid == SD_CLASS) {
			if (cap >= 2) {
				set_be16(buf, 0);
				n = 2;
			}
		} else if (cid == MED_CLASS) {
			n = omcid_selfdesc_me_type_table(mib, buf, cap);
		} else if ((cid & 0xfffu) == ATT_CLASS) {
			for (u32 k = 0; k < omcid_vendor_class_order_n; k++) {
				u16 c = omcid_vendor_class_order[k];
				bool dup = false;
				for (u32 j = 0; j < k; j++)
					dup = dup || omcid_vendor_class_order[j] == c;
				if (!dup && mib_me_next(mib, c, NULL))
					n = attr_ids(omcid_model_find(c), c, buf, cap, n);
			}
		} else {
			for (struct me *p = mib_me_next(mib, cid, NULL); p && n + 2 <= cap; p = mib_me_next(mib, cid, p), n += 2)
				set_be16(buf + n, p->instance);
		}
		break;
	default:
		return OMCI_MR_PARAM_ERR;
	}
	*size = n;
	return OMCI_MR_OK;
}

static const struct omci_tbl_class med_tbl = { .tbl_mask = 0x5A00u, .copy = med_copy, .update = NULL, .ops = NULL };

static const struct me_attr med_attrs[] = {
	{ 1, 25, 0,  1, 0, "Name" },
	{ 2, 2,  25, 1, 0, "Attributes table" },
	{ 3, 1,  27, 1, 0, "Access" },
	{ 4, 1,  28, 1, 0, "Alarms table" },
	{ 5, 1,  29, 1, 0, "AVCs table" },
	{ 6, 4,  30, 1, 0, "Actions" },
	{ 7, 2,  34, 1, 0, "Instances table" },
	{ 8, 1,  36, 1, 0, "Support" },
};

static enum omci_result med_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp = *me;
	const struct omcid_model_class *mc = omcid_model_find(me->instance);
	const struct omcid_sd_class *sc = sd_rec(me->instance);
	memset(tmp.data, 0, 37);
	if (sc && sc->name)   /* the class's wire name (omcid_selfdesc_tbl.c), not the model's display name */
		memcpy(tmp.data, sc->name, strnlen(sc->name, 25));
	if (sc) {
		tmp.data[27] = sc->access;
		tmp.data[36] = sc->support;
	}
	if (mc) {
		u32 a = mc->stock_actions & 0x3fffffffu;
		tmp.data[30] = (u8)(a >> 24); tmp.data[31] = (u8)(a >> 16);
		tmp.data[32] = (u8)(a >> 8);  tmp.data[33] = (u8)a;
	}
	return omci_tbl_get(ctx, mib, &tmp, req, rsp);
}

static const struct me_class me_med = {
	.class_id = MED_CLASS, .name = "Managed entity",
	.attrs = med_attrs, .nattr = (u8)ARRAY_LEN(med_attrs), .data_size = 37,
	.tbl = &med_tbl,
	.actions = { [OMCI_ACT_GET] = med_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next },
};

/* ======================================================================================================== 289 == */
static enum omci_result att_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				 u32 *size)
{
	u16 cid = (u16)(me->instance & 0xfffu);
	u8 n = (u8)((me->instance >> 12) + 1u);
	const struct omcid_model_attr *ma = omcid_model_attr(omcid_model_find(cid), n);
	const struct omcid_sd_class *sc = sd_rec(cid);
	(void)ctx; (void)mib;
	*size = 0;
	if (attr != 8 || !ma || ma->fmt != OMCID_FMT_ENUM || !sc)
		return OMCI_MR_PARAM_ERR;
	for (u8 i = 0; i < sc->ncp; i++)
		if (sc->cp[i].attr == n) {
			for (u8 k = 0; k < sc->cp[i].n && *size + 2 <= cap; k++, *size += 2)
				set_be16(buf + *size, sc->cp[i].v[k]);
			return OMCI_MR_OK;
		}
	return OMCI_MR_PARAM_ERR;
}

static const struct omci_tbl_class att_tbl = { .tbl_mask = 0x0100u, .copy = att_copy, .update = NULL, .ops = NULL };

static const struct me_attr att_attrs[] = {
	{ 1, 25, 0,  1, 0, "Name" },
	{ 2, 2,  25, 1, 0, "Size" },
	{ 3, 1,  27, 1, 0, "Access" },
	{ 4, 1,  28, 1, 0, "Format" },
	{ 5, 4,  29, 1, 0, "Lower limit" },
	{ 6, 4,  33, 1, 0, "Upper limit" },
	{ 7, 4,  37, 1, 0, "Bit field" },
	{ 8, 2,  41, 1, 0, "Code points table" },
	{ 9, 1,  43, 1, 0, "Support" },
};

static enum omci_result att_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	static const u8 zero[OMCI_BASELINE_GET_VALUES_MAX];
	u16 mask, exec = 0;
	u32 used = 0;
	if (req->content_len < 2)
		return omci_tbl_get(ctx, mib, me, req, rsp);
	mask = (u16)((u16)req->content[0] << 8 | req->content[1]);
	if (mask & 0x0100u)
		return omci_tbl_get(ctx, mib, me, req, rsp);   /* attribute 8, the code points */
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at = omci_tbl_attr(me->cls, n);
		if (!(mask & omci_attr_bit(n)))
			continue;
		if (!at) {
			exec |= omci_attr_bit(n);
			continue;
		}
		if (!req->extended && used + at->size > OMCI_BASELINE_GET_VALUES_MAX)
			break;
		used += at->size;
		exec |= omci_attr_bit(n);
	}
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_ATTR_FAILED);
	omci_rsp_put_be16(rsp, 0);
	if (req->extended) {
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, exec);
	} else {
		omci_rsp_put_bytes(rsp, zero, sizeof zero);
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, exec);
	}
	return OMCI_MR_ATTR_FAILED;
}

static const struct me_class me_att = {
	.class_id = ATT_CLASS, .name = "Attribute",
	.attrs = att_attrs, .nattr = (u8)ARRAY_LEN(att_attrs), .data_size = 44,
	.tbl = &att_tbl,
	.actions = { [OMCI_ACT_GET] = att_get, [OMCI_ACT_GET_NEXT] = omci_tbl_get_next },
};

/* ===================================================================================== the transient instance == */
bool omcid_selfdesc_transient(const struct me_class *cls, u16 class_id, u16 instance, struct me *out)
{
	const struct omci_tbl_class *own = class_id == SD_CLASS ? &sd_tbl : class_id == MED_CLASS ? &med_tbl : &att_tbl;
	if (!cls || cls->tbl != own)
		return false;
	if (class_id == SD_CLASS) {
		if (instance != 0)
			return false;
	} else if (class_id == MED_CLASS) {
		if (!omcid_model_find(instance))
			return false;
	} else if (class_id == ATT_CLASS) {
		if (!omcid_model_attr(omcid_model_find((u16)(instance & 0xfffu)), (u8)((instance >> 12) + 1u)))
			return false;
	} else {
		return false;
	}
	memset(out, 0, sizeof *out);
	out->class_id = class_id;
	out->instance = instance;
	out->cls = cls;
	return true;
}

static const struct me_class *const sd_classes[] = { &me_omci, &me_med, &me_att };
static const struct omcid_group sd_group = { "selfdesc", sd_classes, (u32)ARRAY_LEN(sd_classes), NULL, 0, NULL };
OMCID_GROUP(sd_group);
