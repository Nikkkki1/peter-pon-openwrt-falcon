/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_lct.h"
#include "omcid_qos.h"
#include "omcid_table.h"
#include "omcid_uni.h"
#include "base/base.h"
#include <string.h>

/* ========================================================================================== omci_api (PURE) == */
int omci_api_lan_exception_setup(struct omci_ctx *ctx, u8 lport, u8 profile, u32 ing_set, u32 ing_clr, u32 eg_set,
				 u32 eg_clr)
{
	struct gpe_exception_profile_cfg p;
	struct gpe_lan_exception_cfg_751 l;
	int rc;
	memset(&p, 0, sizeof p);
	p.exception_profile = profile;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_GET, &p, sizeof p);
	if (rc != 0)
		return rc;
	p.ingress_exception_mask = (p.ingress_exception_mask | ing_set) & ~ing_clr;
	p.egress_exception_mask = (p.egress_exception_mask | eg_set) & ~eg_clr;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXC_PROFILE_CFG_SET, &p, sizeof p);
	if (rc != 0 || lport == OMCID_LAN_EXC_NO_PORT)
		return rc;
	memset(&l, 0, sizeof l);
	l.lan_port_index = lport;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l);
	if (rc != 0)
		return rc;
	l.lan_port_index = lport;
	l.exception_profile = profile;
	return omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_SET, &l, sizeof l);
}

int omci_api_lan_exception_meter_setup(struct omci_ctx *ctx, u8 lport, u32 meter, u32 enable)
{
	struct gpe_lan_exception_cfg_751 l;
	int rc;
	memset(&l, 0, sizeof l);
	l.lan_port_index = lport;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l);
	if (rc != 0)
		return rc;
	l.lan_port_index = lport;
	l.uni_except_meter_id = meter;
	l.uni_except_meter_enable = enable;
	return omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_SET, &l, sizeof l);
}

/* uni2lan (error -> returned); explicit_map 28 (me_id -> lport; error -> returned); a meter already mapped (29)
 * -> 0; else METER_CREATE ("lan lct meter create failed"), explicit_map 29, METER_CFG_SET ("... config failed"), then the
 * LAN port's exception meter enabled ("... setup failed"). Each failure is returned as the call gave it. */
int omci_api_pptp_lct_uni_create(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_meter_cfg m;
	u32 meter = 0;
	u8 lport = 0;
	int rc;
	rc = omci_api_uni2lan(ctx, me_id, &lport);
	if (rc != 0)
		return rc;
	rc = omcid_uni_map_explicit(OMCID_UNI_MAP_LCT, me_id, lport);
	if (rc != 0)
		return rc;
	if (omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, me_id, &meter) == OMCI_API_SUCCESS)
		return 0;
	rc = omci_api_meter_create(ctx, &meter);
	if (rc != 0)
		return rc;
	rc = omcid_uni_map_explicit(OMCID_UNI_MAP_LCT_METER, me_id, meter);
	if (rc != 0)
		return rc;
	memset(&m, 0, sizeof m);
	m.index = meter;
	m.cir = m.pir = OMCID_LCT_METER_RATE;
	m.cbs = m.pbs = OMCID_LCT_METER_BURST;
	m.color_aware = 0;
	m.mode = OMCID_LCT_METER_MODE;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_METER_CFG_SET, &m, sizeof m);
	if (rc != 0)
		return rc;
	return omci_api_lan_exception_meter_setup(ctx, lport, meter, 1);
}

int omci_api_pptp_lct_uni_update(struct omci_ctx *ctx, u16 me_id, u8 admin_state)
{
	u8 lport = 0;
	int rc = omci_api_uni2lan(ctx, me_id, &lport);
	if (rc != 0)
		return rc;
	return omci_api_lan_exception_setup(ctx, lport, OMCID_LCT_EXC_PROFILE,
					    admin_state == 0 ? OMCID_LCT_EXC_MASK : 0u,
					    admin_state == 0 ? 0u : OMCID_LCT_EXC_MASK, 0, 0);
}

int omci_api_pptp_lct_uni_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 lport = 0, meter = 0;
	int rc = omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, me_id, &lport);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (omcid_uni_map_index_get(OMCID_UNI_MAP_LCT_METER, me_id, &meter) == OMCI_API_SUCCESS) {
		rc = omci_api_lan_exception_meter_setup(ctx, (u8)lport, meter, 0);   /* the low byte */
		if (rc != 0)
			return rc;
		rc = omci_api_meter_delete(ctx, (u8)meter);
		if (rc != 0)
			return rc;
		rc = omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT_METER, me_id);
		if (rc != 0)
			return rc;
	}
	return omcid_uni_map_id_remove(OMCID_UNI_MAP_LCT, me_id);
}

/* ================================================================================================ ME 83 == */
static int lct_related_prop_set(struct mib *mib, const struct me *me, u32 set, u32 clear)
{
	static const u16 opt_class[] = { 264, 290 };
	struct me *x = mib_me_find(mib, 329, me->instance);
	if (!x)
		x = mib_me_find(mib, 11, me->instance);
	if (!x)
		return -1;
	x->flags = (x->flags | set) & ~clear;
	for (u32 i = 0; i < ARRAY_LEN(opt_class); i++) {
		x = mib_me_find(mib, opt_class[i], me->instance);
		if (x)
			x->flags = (x->flags | set) & ~clear;
	}
	return 0;
}

/* default_me_validate on this class: attribute 1 is a UINT with max 1 (DATA: its descriptor) — 0 unlocked / 1 locked;
 * anything else fails attribute 1. */
static enum omci_result lct_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib; (void)me;
	if (data[0] > 1)
		*exec_mask |= 0x8000u;
	return OMCI_MR_OK;
}

/* me_init: the PPTP of this instance must exist (find error -> returned); when it is hidden the VEIP of this
 * instance must exist instead (-16) and the VEIPs are counted, else the PPTPs — the VISIBLE ones (the walk's test:
 * flags bit 0 clear); two or more -> this port's UNI is hidden from the OLT (related_prop_set(set = hidden)); then the
 * driver legs (create; "API ERR(%d) LCT UNI create failed" -> -13) and me_data_write of the one-byte image (the template's
 * first byte, else 0) with every attribute: validate + update (unlocked -> the exception bits set). */
static enum omci_result lct_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	u8 img[OMCID_ME_DATA_MAX];
	u16 walk_class = 11;
	u32 visible = 0;
	struct me *p = mib_me_find(mib, 11, me->instance);
	if (!p)
		return OMCI_MR_PROC_ERR;
	if (p->flags & OMCID_ME_F_HIDDEN) {
		if (!mib_me_find(mib, 329, me->instance))
			return OMCI_MR_PROC_ERR;
		walk_class = 329;
	}
	for (p = mib_me_next(mib, walk_class, NULL); p; p = mib_me_next(mib, walk_class, p))
		if (!(p->flags & OMCID_ME_F_HIDDEN))
			visible++;
	if (visible >= 2 && lct_related_prop_set(mib, me, OMCID_ME_F_HIDDEN, 0) != 0)
		return OMCI_MR_PROC_ERR;
	memset(img, 0, sizeof img);
	img[0] = init_data ? init_data[0] : 0;
	if (omci_api_pptp_lct_uni_create(ctx, me->instance) != 0)
		return OMCI_MR_PROC_ERR;
	return mib_me_default_init(ctx, mib, me, img);
}

static enum omci_result lct_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	u16 held;
	if (!(mask & 0x8000u))
		return OMCI_MR_OK;
	held = omcid_me_hold(mib, me, nd[0] == 1 ? 0x8000u : 0);
	return omci_api_pptp_lct_uni_update(ctx, me->instance, held ? 0 : nd[0]) != 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

static void lct_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (omci_api_pptp_lct_uni_destroy(ctx, me->instance) != 0)
		return;
	if (me->flags & OMCI_ME_F_INITIALIZED)
		(void)lct_related_prop_set(mib, me, 0, OMCID_ME_F_HIDDEN);
}

static const struct me_attr lct_attrs[] = {
	{ 1, 1, 0, 1, 1, "Administrative state" },
};

static const struct me_class me_pptp_lct = {
	.class_id = 83, .name = "Physical path termination point LCT UNI",
	.attrs = lct_attrs, .nattr = (u8)ARRAY_LEN(lct_attrs), .data_size = 1,
	.validate = lct_validate,
	.actions = { [OMCI_ACT_SET] = omci_tbl_set, [OMCI_ACT_GET] = omci_generic_get },
	.init_ex = lct_init_ex, .update_ex = lct_update_ex, .shutdown_ex = lct_shutdown_ex,
};

static const struct me_class *const lct_classes[] = { &me_pptp_lct };

/* the group's maps (28 / 29) live with the UNI group's and are emptied by its reset hook */
static const struct omcid_group lct_group = { "lct", lct_classes, (u32)ARRAY_LEN(lct_classes), NULL, 0, NULL };
OMCID_GROUP(lct_group);
