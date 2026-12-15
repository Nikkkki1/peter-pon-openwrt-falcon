/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_cli.h"
#include "omcid_uni.h"     /* omcid_iphost_link_up, OMCID_NET_IPHOST */
#include "omcid_alarm.h"   /* omcid_avc_send, omcid_class_avc_mask */
#include "omcid_misc.h"    /* omcid_bridge_iphost_follow */
#include "str/str.h"
#include <string.h>

/* ============================================================================================ the event's fields */
bool omcid_ubus_iface_event(const char *type, const char *iface, const char *action, char *ifname, u32 ifcap, bool *up)
{
	if (!type || !str_eq(type, "network.interface"))
		return false;
	if (!iface || !action || !ifcap)
		return false;
	{
		u32 n = 0;
		while (n < 16u && n + 1u < ifcap && iface[n])
			ifname[n] = iface[n], n++;
		ifname[n] = 0;
	}
	*up = str_eq(action, "ifup");
	return true;
}

/* ============================================================================== the event's effect on ME 134 */
#define IF_FIRST 9u
#define IF_LAST  15u
static struct {
	bool valid;
	u16 inst;                            /* the instance the values are THE IP host's of */
	u8 v[IF_LAST - IF_FIRST + 1][25];
} g_shadow;

static void shadow_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(&g_shadow, 0, sizeof g_shadow);
}

/* a class-less registration: only the reset hook (MIB build with ctx NULL, every MIB reset) */
static const struct omcid_group ifevent_group = { "ifevent", NULL, 0, NULL, 0, shadow_reset };
OMCID_GROUP(ifevent_group);

static const struct me_attr *attr_of(const struct me *me, u8 n)
{
	for (u8 i = 0; me->cls && i < me->cls->nattr; i++)
		if (me->cls->attrs[i].number == n)
			return &me->cls->attrs[i];
	return NULL;
}

static u8 *shadow_of(struct mib *mib, const struct me *me, u8 n)
{
	if (!me || me != omcid_iphost_me(mib) || n < IF_FIRST || n > IF_LAST)
		return NULL;                                     /* THE IP host's alone (omcid_me_uni.c) */
	if (!g_shadow.valid || g_shadow.inst != me->instance) {
		memset(g_shadow.v, 0, sizeof g_shadow.v);       /* the init image (see the file head) */
		g_shadow.valid = true;
		g_shadow.inst = me->instance;
	}
	return g_shadow.v[n - IF_FIRST];
}

void omcid_ifevent_stored(struct mib *mib, const struct me *me, const u8 *image)
{
	if (me != omcid_iphost_me(mib))
		return;
	for (u8 n = IF_FIRST; n <= IF_LAST; n++) {
		const struct me_attr *a = attr_of(me, n);
		u8 *s = shadow_of(mib, me, n);
		if (a && s && a->size <= 25u && a->offset + a->size <= OMCID_ME_DATA_MAX)
			memcpy(s, image + a->offset, a->size);
	}
}

static int attr_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 n)
{
	static u8 image[OMCID_ME_DATA_MAX];
	const struct me_attr *a = attr_of(me, n);
	u8 live[25], *s = shadow_of(mib, me, n);
	u16 bit = (u16)(0x8000u >> (n - 1u)), exec = 0;
	if (!a || !s || a->size > sizeof live)
		return -7;
	if (omcid_me_attr_get(ctx, mib, me, n, live, a->size) != 0)
		return -7;
	if (memcmp(live, s, a->size) == 0)
		return 0;
	memcpy(image, me->data, OMCID_ME_DATA_MAX);
	memcpy(image + a->offset, live, a->size);
	(void)omcid_me_validate(ctx, mib, me, image, &exec);
	if (exec & bit)
		return -7;
	if (omcid_me_update(ctx, mib, me, image, bit) != OMCI_MR_OK)
		return -1;
	memcpy(s, live, a->size);
	if (omcid_class_avc_mask(me->class_id) & bit)
		(void)omcid_avc_send(ctx, me, n);
	return 0;
}

int omcid_ifevent(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up)
{
	struct me *me;
	u8 opt = 0;
	if (!up)
		return 0;
	if (str_eq(ifname, "host"))
		omcid_iphost_link_up(mib);
	else if (!str_eq(ifname, OMCID_NET_IPHOST))
		return -16;                                      /* -> 0xffff -> -16 */
	me = omcid_iphost_me(mib);
	if (!me)
		return -11;
	if (omcid_me_attr_get(ctx, mib, me, 1, &opt, 1) != 0)
		return -7;
	if (!(opt & 1u))
		return 0;                                        /* DHCP off: the static attributes are the OLT's */
	for (u8 n = IF_FIRST; n <= IF_LAST; n++) {
		int rc = attr_update(ctx, mib, me, n);
		if (rc)
			return rc;
	}
	return 0;
}

int omcid_ifevent_follow(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up)
{
	if (!up || !str_eq(ifname, "host"))
		return 0;
	return omcid_bridge_iphost_follow(ctx, mib);
}
