/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_pots.h"
#include "omcid_table.h"   /* omci_tbl_set */
#include "omcid_alarm.h"   /* omcid_arc_interval_set, omcid_avc_send, omcid_class_avc_mask */
#include "omcid_equip.h"   /* omcid_omcc_supports */
#include "omcid_pool.h"     /* the pending steps past the static part */
#include "base/base.h"
#include <string.h>

#define POTS_ADMIN_BIT 0x8000u   /* attribute 1 */
#define POTS_ARC_MASK  0x3000u

static struct pots_sd { bool used; u16 inst; } g_sd_base[OMCID_MIB_POOL];
static struct omcid_pool g_sd = OMCID_POOL_OVER(g_sd_base, struct pots_sd, used, "ME 53: a shutting-down step");
static struct pots_sd *sd_at(u32 i) { return omcid_pool_at(&g_sd, i); }
static u32 g_sd_n;   /* the steps pending: 0, as nearly always, and no pass of the daemon's loop reads the pool */

static struct pots_sd *sd_find(u16 inst)
{
	for (u32 i = 0; g_sd_n && i < omcid_pool_cap(&g_sd); i++)
		if (sd_at(i)->used && sd_at(i)->inst == inst)
			return sd_at(i);
	return NULL;
}

static void sd_drop(struct pots_sd *s)
{
	memset(s, 0, sizeof *s);
	g_sd_n--;
}

static void sd_stop(u16 inst)
{
	struct pots_sd *s = sd_find(inst);
	if (s)
		sd_drop(s);
}

static enum omci_result sd_start(u16 inst)
{
	struct pots_sd *free_slot;
	if (sd_find(inst))
		return OMCI_MR_PROC_ERR;
	free_slot = omcid_pool_take(&g_sd, NULL);
	if (!free_slot)
		return OMCI_MR_PROC_ERR;
	free_slot->used = true;
	g_sd_n++;
	free_slot->inst = inst;
	return OMCI_MR_OK;
}

/* ================================================================================================ the hooks == */
static enum omci_result pots_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)mib; (void)me;
	if (data[0] >= 2u && (data[0] != 2u || !omcid_omcc_supports(0x300u)))
		*exec |= POTS_ADMIN_BIT;
	return OMCI_MR_OK;
}

static enum omci_result pots_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	(void)mib;
	if (mask & POTS_ARC_MASK) {
		me->data[3] = nd[3];
		if (omcid_arc_interval_set(ctx, me, nd[4]) != 0)
			return OMCI_MR_PROC_ERR;
	}
	if (!(mask & POTS_ADMIN_BIT))
		return OMCI_MR_OK;
	if (nd[0] == 1)
		return OMCI_MR_OK;
	sd_stop(me->instance);
	if (nd[0] == 2)
		return sd_start(me->instance);
	return OMCI_MR_OK;
}

static void pots_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx; (void)mib;
	sd_stop(me->instance);
}

static enum omci_result pots_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib; (void)me; (void)req;
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

/* ============================================================================ the "pots_sd" thread, as a step == */
static int sd_admin_lock(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 image[OMCID_ME_DATA_MAX];
	u16 upd, exec = 0;
	omcid_me_data_read(ctx, mib, me, image);
	image[0] = 1;
	upd = omcid_me_changed(me, image, POTS_ADMIN_BIT);
	if (!upd)
		return 0;
	(void)omcid_me_validate(ctx, mib, me, image, &exec);
	if (exec & POTS_ADMIN_BIT)
		return -7;
	if (me->flags & OMCI_ME_F_INACTIVE)
		memcpy(me->data, image, OMCID_ME_DATA_MAX);
	else if (omcid_me_update(ctx, mib, me, image, POTS_ADMIN_BIT) != OMCI_MR_OK)
		return -13;
	if (omcid_class_avc_mask(me->class_id) & upd & POTS_ADMIN_BIT)
		return omcid_avc_send(ctx, me, 1);
	return 0;
}

void omcid_pots_tick(struct omci_ctx *ctx, u64 now_ms)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	(void)now_ms;
	if (!mib)
		return;
	for (u32 i = 0; g_sd_n && i < omcid_pool_cap(&g_sd); i++) {   /* (in the pool's order, until none is left) */
		struct me *me;
		u16 inst;
		if (!sd_at(i)->used)
			continue;
		inst = sd_at(i)->inst;
		sd_drop(sd_at(i));   /* the thread ends ("CoreThread - Bye") */
		me = mib_me_find(mib, OMCID_POTS_CLASS, inst);
		if (!me)
			continue;
		mib_lock(mib);
		(void)sd_admin_lock(ctx, mib, me);
		mib_unlock(mib);
	}
}

u64 omcid_pots_next_deadline(void)
{
	return g_sd_n ? 1 : 0;   /* due at once */
}

/* ================================================================================================ the class == */
/* attribute 10 (Hook state) has no get hook here: a Get answers the stored byte, through the generic Get */
static const struct me_attr pots_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 1, .name = "Administrative state" },
	{ .number = 2,  .size = 2, .offset = 1,  .readable = 1, .writable = 1, .name = "Deprecated" },
	{ .number = 3,  .size = 1, .offset = 3,  .readable = 1, .writable = 1, .name = "ARC" },
	{ .number = 4,  .size = 1, .offset = 4,  .readable = 1, .writable = 1, .name = "ARC interval" },
	{ .number = 5,  .size = 1, .offset = 5,  .readable = 1, .writable = 1, .name = "Impedance" },
	{ .number = 6,  .size = 1, .offset = 6,  .readable = 1, .writable = 1, .name = "Transmission path" },
	{ .number = 7,  .size = 1, .offset = 7,  .readable = 1, .writable = 1, .name = "Rx gain" },
	{ .number = 8,  .size = 1, .offset = 8,  .readable = 1, .writable = 1, .name = "Tx gain" },
	{ .number = 9,  .size = 1, .offset = 9,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 10, .size = 1, .offset = 10, .readable = 1, .writable = 0, .name = "Hook state" },
	{ .number = 11, .size = 2, .offset = 11, .readable = 1, .writable = 1, .name = "POTS holdover time" },
	{ .number = 12, .size = 1, .offset = 13, .readable = 1, .writable = 1, .name = "Nominal feed voltage" },
};

static const struct me_class me_pots = {
	.class_id = OMCID_POTS_CLASS, .name = "Physical path termination point POTS UNI",
	.attrs = pots_attrs, .nattr = (u8)ARRAY_LEN(pots_attrs), .data_size = 14,
	.validate = pots_validate,
	.update_ex = pots_update,
	.shutdown_ex = pots_shutdown,
	.actions = {
		[OMCI_ACT_SET] = omci_tbl_set,   /* the generic Set: validate, update_ex with the Set mask, commit */
		[OMCI_ACT_GET] = omci_generic_get,
		[OMCI_ACT_TEST] = pots_test,
	},
};

static const struct me_class *const pots_classes[] = { &me_pots };

static void pots_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(g_sd_base, 0, sizeof g_sd_base);
	g_sd_n = 0;
	omcid_pool_release(&g_sd);   /* the grown steps given back */
}

static const struct omcid_group pots_group = {
	"pots", pots_classes, (u32)ARRAY_LEN(pots_classes), NULL, 0, pots_reset
};
OMCID_GROUP(pots_group);
