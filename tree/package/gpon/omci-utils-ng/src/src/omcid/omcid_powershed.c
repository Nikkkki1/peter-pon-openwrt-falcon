/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_powershed.h"
#include "omcid_alarm.h"   /* omcid_avc_send / omcid_class_avc_mask: me_attr_write's AVC */
#include "base/base.h"
#include <string.h>

#define PS_TIMERS 16u
enum { PS_SHED = 1, PS_RESTORE = 2 };
static struct { u64 due; u8 kind; } g_t[PS_TIMERS];
static u64 g_now;

void omcid_powershed_reset(void)
{
	memset(g_t, 0, sizeof g_t);
	g_now = 0;
}

static int timer_add(u32 ms, u8 kind)
{
	for (u32 i = 0; i < PS_TIMERS; i++)
		if (!g_t[i].kind) {
			g_t[i].kind = kind;
			g_t[i].due = g_now + ms;
			return 0;
		}
	return -4;
}

u64 omcid_powershed_next_deadline(void)
{
	u64 d = 0;
	for (u32 i = 0; i < PS_TIMERS; i++)
		if (g_t[i].kind && (!d || g_t[i].due < d))
			d = g_t[i].due;
	return d;
}

static int rd16(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u16 *v)
{
	u8 b[2];
	int rc = omcid_me_attr_get(ctx, mib, me, attr, b, 2);   /* me_attr_read: the getters, then the bytes */
	if (rc == 0)
		*v = (u16)((u32)b[0] << 8 | b[1]);
	return rc;
}

/* me_attr_write -> me_data_write for one attribute: the whole ME through its getters, the value put in,
 * validate + the class's update with that attribute's mask when it changed, stored, an AVC for an AVC attribute (the same
 * path the command pipe's meads takes, omcid_cli.c) */
static int attr_write(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, const u8 *val, u32 size)
{
	static u8 image[OMCID_ME_DATA_MAX];
	const struct me_attr *ma = NULL;
	u16 bit, upd, exec = 0;
	for (u8 i = 0; me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == attr)
			ma = &me->cls->attrs[i];
	if (!ma || ma->size != size || (u32)ma->offset + size > OMCID_ME_DATA_MAX)
		return -7;
	omcid_me_data_read(ctx, mib, me, image);
	memcpy(image + ma->offset, val, size);
	bit = (u16)(0x8000u >> (attr - 1u));
	upd = omcid_me_changed(me, image, bit);
	if (!upd)
		return 0;
	(void)omcid_me_validate(ctx, mib, me, image, &exec);
	if (exec & bit)
		return -7;
	if (me->flags & OMCI_ME_F_INACTIVE) {
		memcpy(me->data, image, OMCID_ME_DATA_MAX);
	} else if (omcid_me_update(ctx, mib, me, image, bit) != OMCI_MR_OK) {
		return -13;
	}
	if (omcid_class_avc_mask(me->class_id) & upd & bit)
		return omcid_avc_send(ctx, me, attr);
	return 0;
}

/* for one PPTP Ethernet UNI (type 47 -> attribute 5) */
static int shed_uni(struct omci_ctx *ctx, struct mib *mib, struct me *pptp, u8 lock)
{
	struct me *cp = NULL;
	u8 ov[4], t;
	u32 bits;
	for (struct me *p = mib_me_next(mib, 6, NULL); p && !cp; p = mib_me_next(mib, 6, p)) {
		int rc = omcid_me_attr_get(ctx, mib, p, 1, &t, 1);
		if (rc != 0)
			return rc;                                  /* the walker's read error ends the walk */
		if (t == 47u)
			cp = p;
	}
	if (!cp)
		return -11;                                         /* "Can't find related circuit pack for shedding override" */
	if (omcid_me_attr_get(ctx, mib, cp, 14, ov, 4) != 0)
		return -1;                                          /* "Can't read shedding override" */
	bits = (u32)ov[0] << 24 | (u32)ov[1] << 16 | (u32)ov[2] << 8 | ov[3];
	if (bits & (1u << ((0u - (u32)pptp->instance) & 31u)))
		return 0;
	return attr_write(ctx, mib, pptp, 5, &lock, 1);
}

static int shed_all(struct omci_ctx *ctx, struct mib *mib, u8 lock)
{
	for (struct me *u = mib_me_next(mib, 11, NULL); u; u = mib_me_next(mib, 11, u)) {
		int rc = shed_uni(ctx, mib, u, lock);
		if (rc != 0)
			return rc;                                  /* mib_walk_by_class stops at a callback's error */
	}
	return 0;
}

/* lock / unlock: the walk, then the Shedding status (| 0x8000 / := 0) */
static int shed_run(struct omci_ctx *ctx, bool shed)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	struct me *ps;
	u16 st = 0;
	u8 b[2];
	int rc;
	if (!mib)
		return -1;
	mib_lock(mib);
	ps = mib_me_find(mib, 133, 0);
	if (!ps) {
		mib_unlock(mib);
		return -11;                                         /* "ERROR(%d) Can't find Power Shedding ME" */
	}
	if (shed && (rc = rd16(ctx, mib, ps, 11, &st)) != 0) {
		mib_unlock(mib);
		return rc;                                          /* "Can't get shedding status" */
	}
	rc = shed_all(ctx, mib, shed ? 1u : 0u);
	if (rc == 0) {
		st = shed ? (u16)(st | 0x8000u) : 0u;
		b[0] = (u8)(st >> 8);
		b[1] = (u8)st;
		rc = attr_write(ctx, mib, ps, 11, b, 2);           /* "Can't update shedding status" */
	}
	mib_unlock(mib);
	return rc;
}

void omcid_powershed_tick(struct omci_ctx *ctx, u64 now_ms)
{
	g_now = now_ms;
	for (u32 i = 0; i < PS_TIMERS; i++) {
		u8 kind = g_t[i].kind;
		if (!kind || now_ms < g_t[i].due)
			continue;
		g_t[i].kind = 0;
		(void)shed_run(ctx, kind == PS_SHED);               /* the timeout thread only logs a handler's error */
	}
}

static int ac_power(struct omci_ctx *ctx, bool off)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	struct me *ps;
	u16 v = 0;
	int rc;
	if (!mib)
		return -1;
	mib_lock(mib);
	ps = mib_me_find(mib, 133, 0);
	if (!ps) {
		mib_unlock(mib);
		return -11;
	}
	rc = rd16(ctx, mib, ps, off ? 2 : 1, &v);
	if (rc == 0) {
		if (!off)
			rc = timer_add((u32)v * 1000u, PS_RESTORE);    /* n x 1000, no special case */
		else if (v != 0)
			rc = timer_add(v == 1 ? 0u : (u32)v * 1000u, PS_SHED);
	}
	mib_unlock(mib);
	return rc;
}

int omcid_power_ac_off(struct omci_ctx *ctx) { return ac_power(ctx, true); }
int omcid_power_ac_on(struct omci_ctx *ctx) { return ac_power(ctx, false); }
