/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_uni.h"
#include "omcid_alarm.h"
#include "omcid_equip.h"   /* the ONE OMCC store (omcid_omcc_supports) */
#include "omcid_persona.h" /* a template device's upload decides ME 347's */
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <sys/socket.h>

/* ================================================================================= attribute tables (DATA) */
static const struct me_attr pptp_attrs[] = {
	{  1, 1,  0, 1, 1, "Expected type" },
	{  2, 1,  1, 1, 0, "Sensed type" },
	{  3, 1,  2, 1, 1, "Auto detection configuration" },
	{  4, 1,  3, 1, 1, "Ethernet loopback configuration" },
	{  5, 1,  4, 1, 1, "Administrative state" },
	{  6, 1,  5, 1, 0, "Operational state" },
	{  7, 1,  6, 1, 0, "Configuration ind" },
	{  8, 2,  7, 1, 1, "Max frame size" },
	{  9, 1,  9, 1, 1, "DTE or DCE ind" },
	{ 10, 2, 10, 1, 1, "Pause time" },
	{ 11, 1, 12, 1, 1, "Bridged or IP ind" },
	{ 12, 1, 13, 1, 1, "ARC" },
	{ 13, 1, 14, 1, 1, "ARC interval" },
	{ 14, 1, 15, 1, 1, "PPPoE filter" },
	{ 15, 1, 16, 1, 1, "Power control" },
};
static const struct me_attr unig_attrs[] = {
	{ 1, 2, 0, 1, 1, "Deprecated" },
	{ 2, 1, 2, 1, 1, "Administrative state" },
	{ 3, 1, 3, 1, 0, "Management capability" },
	{ 4, 2, 4, 1, 1, "Non-OMCI management identifier" },
};
static const struct me_attr veip_attrs[] = {
	{ 1,  1,  0, 1, 1, "Administrative state" },
	{ 2,  1,  1, 1, 0, "Operational state" },
	{ 3, 25,  2, 1, 1, "Interdomain name" },
	{ 4,  2, 27, 1, 1, "TCP/UDP pointer" },
	{ 5,  2, 29, 1, 0, "IANA assigned port" },
};
static const struct me_attr iph_attrs[] = {
	{  1,  1,   0, 1, 1, "IP options" },
	{  2,  6,   1, 1, 1, "MAC address" },
	{  3, 25,   7, 1, 1, "ONU identifier" },
	{  4,  4,  32, 1, 1, "IP address" },
	{  5,  4,  36, 1, 1, "Mask" },
	{  6,  4,  40, 1, 1, "Gateway" },
	{  7,  4,  44, 1, 1, "Primary DNS" },
	{  8,  4,  48, 1, 1, "Secondary DNS" },
	{  9,  4,  52, 1, 0, "Current address" },
	{ 10,  4,  56, 1, 0, "Current mask" },
	{ 11,  4,  60, 1, 0, "Current gateway" },
	{ 12,  4,  64, 1, 0, "Current primary DNS" },
	{ 13,  4,  68, 1, 0, "Current secondary DNS" },
	{ 14, 25,  72, 1, 0, "Domain name" },
	{ 15, 25,  97, 1, 0, "Host name" },
};
static const struct me_attr tcpudp_attrs[] = {
	{ 1, 2, 0, 1, 1, "Port id" },
	{ 2, 1, 2, 1, 1, "Protocol" },
	{ 3, 1, 3, 1, 1, "TOS/diffserv field" },
	{ 4, 2, 4, 1, 1, "IP host pointer" },
};
static const struct me_attr netaddr_attrs[] = {
	{ 1, 2, 0, 1, 1, "Security pointer" },
	{ 2, 2, 2, 1, 1, "Address pointer" },
};
static const struct me_attr ip6h_attrs[] = {
	{  1,  1,   0, 1, 1, "IP options" },
	{  2,  6,   1, 1, 0, "MAC address" },
	{  3, 25,   7, 1, 1, "ONU identifier" },
	{  4, 16,  32, 1, 0, "IPv6 link local address" },
	{  5, 16,  48, 1, 1, "IPv6 address" },
	{  6, 16,  64, 1, 1, "Default router" },
	{  7, 16,  80, 1, 1, "Primary DNS" },
	{  8, 16,  96, 1, 1, "Secondary DNS" },
	{  9, 24, 112, 1, 0, "Current address table" },
	{ 10, 16, 136, 1, 0, "Current default router table" },
	{ 11, 16, 152, 1, 0, "Current DNS table" },
	{ 12, 25, 168, 1, 0, "DUID" },
	{ 13, 17, 193, 1, 1, "On-link prefix" },
	{ 14, 26, 210, 1, 0, "Current on-link prefix table" },
	{ 15,  2, 236, 1, 1, "Relay agent options" },
};

enum { VR_UINT = 1, VR_ENUM, VR_BF };
struct vrule { u8 attr, kind; u16 max; const u16 *cp; u8 ncp; };
static const u16 cp_type[]   = { 0, 22, 23, 24, 47, 243, 244, 245, 246, 247, 248, 249 };
static const u16 cp_auto[]   = { 0, 1, 2, 3, 4, 16, 17, 18, 19, 20, 32, 48 };
static const u16 cp_loop[]   = { 0, 3 };
static const u16 cp_cfgind[] = { 0, 1, 2, 3, 17, 18, 19 };
static const u16 cp_dte[]    = { 0, 1 };
static const u16 cp_brip[]   = { 0, 1, 2 };
#define CP(t) t, (u8)ARRAY_LEN(t)
static const struct vrule pptp_rules[] = {
	{ 1, VR_ENUM, 0, CP(cp_type) }, { 2, VR_ENUM, 0, CP(cp_type) }, { 3, VR_ENUM, 0, CP(cp_auto) },
	{ 4, VR_ENUM, 0, CP(cp_loop) }, { 5, VR_UINT, 1, NULL, 0 }, { 6, VR_UINT, 1, NULL, 0 },
	{ 7, VR_ENUM, 0, CP(cp_cfgind) }, { 9, VR_ENUM, 0, CP(cp_dte) }, { 11, VR_ENUM, 0, CP(cp_brip) },
	{ 12, VR_UINT, 1, NULL, 0 }, { 13, VR_UINT, 0xff, NULL, 0 }, { 14, VR_UINT, 1, NULL, 0 },
	{ 15, VR_UINT, 1, NULL, 0 },
};
static const struct vrule unig_rules[] = {
	{ 1, VR_BF, 0x7000, NULL, 0 }, { 2, VR_UINT, 1, NULL, 0 }, { 3, VR_UINT, 2, NULL, 0 },
};
static const struct vrule iph_rules[] = { { 1, VR_BF, 0x0f, NULL, 0 } };
static const struct vrule ip6h_rules[] = { { 1, VR_UINT, 0x0f, NULL, 0 } };

static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static u16 vrules_check(const struct me_class *cls, const struct vrule *r, u32 nr, const u8 *d)
{
	u16 bad = 0;
	for (u32 i = 0; i < nr; i++) {
		const struct me_attr *at = attr_of(cls, r[i].attr);
		u32 v;
		bool ok = true;
		if (!at)
			continue;
		v = at->size == 2 ? get_be16(d + at->offset) : d[at->offset];
		if (r[i].kind == VR_UINT) {
			ok = v <= r[i].max;
		} else if (r[i].kind == VR_BF) {
			ok = (v & ~(u32)r[i].max) == 0;
		} else {
			ok = false;
			for (u8 k = 0; k < r[i].ncp; k++)
				if (r[i].cp[k] == v)
					ok = true;
		}
		if (!ok)
			bad |= (u16)(0x8000u >> (r[i].attr - 1));
	}
	return bad;
}

/* ================================================================================ the group's per-class ops */
struct uni_ops {
	u16 class_id;
	int  (*init)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init);
	int  (*update)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing);
	void (*shutdown)(struct omci_ctx *ctx, struct mib *mib, struct me *me);
	void (*refresh)(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask);   /* the get hooks */
	const struct vrule *rules;
	u32 nrules;
	bool no_validate;
};
static const struct uni_ops *ops_of(u16 class_id);
static enum omci_result uni_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data);
static void uni_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me);
static enum omci_result uni_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask);

static u16 all_attrs_mask(const struct me_class *cls)
{
	u16 m = 0;
	for (u8 i = 0; i < cls->nattr; i++)
		m |= (u16)(0x8000u >> (cls->attrs[i].number - 1));
	return m;
}

static int uni_data_write(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing,
			  u16 *exec)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	const struct me_class *cls = me->cls;
	u16 held = me->held;
	int rc = 0;
	*exec = 0;
	if (!ops || !cls)
		return -1;
	if (!initializing && omcid_me_changed(me, nd, mask) == 0)
		return 0;   /* is_data_updated false: no update, nothing stored */
	if (!ops->no_validate) {
		u16 bad = vrules_check(cls, ops->rules, ops->nrules, nd) & mask;
		if (bad) {
			*exec = bad;
			return -7;
		}
	}
	me->held &= (u16)~mask;
	if (ops->update)
		rc = ops->update(ctx, mib, me, nd, mask, initializing);
	if (rc != 0) {
		me->held = held;
		return rc;
	}
	memcpy(me->data, nd, cls->data_size);
	return 0;
}

static enum omci_result uni_validate_ex(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
					u16 *exec_mask)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	u16 bad;
	(void)ctx;
	(void)mib;
	if (!ops || ops->no_validate || !me->cls)
		return OMCI_MR_OK;
	bad = vrules_check(me->cls, ops->rules, ops->nrules, data);
	*exec_mask |= bad;
	return bad ? OMCI_MR_PARAM_ERR : OMCI_MR_OK;
}

static void set_rsp(struct omci_rsp *rsp, enum omci_result r, u16 exec)
{
	omci_rsp_put_u8(rsp, (u8)r);
	omci_rsp_put_be16(rsp, 0);
	omci_rsp_put_be16(rsp, exec);
}

/* Set for the ONU-created classes: the shared Set front (an invalid / not-supported / read-only attribute -> ATTR_FAILED with
 * the requested mask, a short message -> PROC_ERR), then uni_data_write; a validate failure -> PARAM_ERR + the failing attributes, an
 * update failure -> PROC_ERR (4.5.0 set_action_handle: OMCI_MR_CMD_ERROR); success bumps the MIB data sync. */
static enum omci_result uni_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, exec = 0;
	enum omci_result r;
	int rc;
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &r))
		return r;
	rc = uni_data_write(ctx, mib, me, stage, mask, false, &exec);
	if (rc == -7) {
		set_rsp(rsp, OMCI_MR_PARAM_ERR, exec);
		return OMCI_MR_PARAM_ERR;
	}
	if (rc != 0) {
		set_rsp(rsp, OMCI_MR_PARAM_ERR, mask);
		return OMCI_MR_PARAM_ERR;
	}
	set_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* Get: run the class's get hooks for the requested attributes (into me.data), then the generic Get. A failed hook keeps
 * the stored value (INFERENCE: stock answers the attribute as failed; the value it would carry is not decoded). */
static enum omci_result uni_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				const struct omci_msg *req, struct omci_rsp *rsp)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	if (ops && ops->refresh && req->content_len >= 2)
		for (u32 i = omcid_get_read_count(me, get_be16(req->content), req->extended); i > 0; i--)
			ops->refresh(ctx, mib, me, 0xffffu);
	return omci_generic_get(ctx, mib, me, req, rsp);
}

static enum omci_result uni_test(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)mib; (void)me; (void)req;
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	return OMCI_MR_OK;
}

static bool circuit_pack_admin(struct omci_ctx *ctx, struct mib *mib, u8 type, u8 *admin)
{
	struct me *hit = NULL;
	for (struct me *p = mib_me_next(mib, 6, NULL); p; p = mib_me_next(mib, 6, p)) {
		u8 t = 0;
		if (omcid_me_attr_get(ctx, mib, p, 1, &t, 1) == 0 && t == type && !hit)
			hit = p;
	}
	if (!hit)
		return false;
	if (omcid_me_attr_get(ctx, mib, hit, 6, admin, 1) != 0)
		return false;
	if (hit->held & 0x0400u)
		*admin = 0;
	return true;
}

/* ============================================================================ 11 PPTP Ethernet UNI ========= */
#define PPTP_FRAME_FULL 1518u
static int pptp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	u16 frame = get_be16(nd + 7), held;
	(void)initializing;
	if ((mask & 0xb9ffu) == 0)
		return 0;
	held = omcid_me_hold(mib, me, (u16)((nd[3] ? 0x1000u : 0) | (nd[4] == 1 ? 0x0800u : 0) | (frame < PPTP_FRAME_FULL ? 0x0100u : 0) |
					    (nd[15] ? 0x0004u : 0)));
	if (omci_api_pptp_ethernet_uni_update(ctx, me->instance, nd[0], nd[2], held & 0x1000u ? 0 : nd[3],
					      held & 0x0100u ? PPTP_FRAME_FULL : frame, nd[9], get_be16(nd + 10), nd[12],
					      held & 0x0004u ? 0 : nd[15], nd[16]) != 0)
		return -13;
	if (mask & 0x0800u) {
		if (nd[4] == 1 && !(held & 0x0800u)) {
			if (omci_api_pptp_ethernet_uni_disabled(ctx, me->instance) != 0)
				return -13;   /* "Can't lock port" */
		} else {
			u8 unig_admin = 0, cp_admin = 0;
			struct me *g = mib_me_find(mib, 264, me->instance);
			if (g)
				(void)omcid_me_attr_get(ctx, mib, g, 2, &unig_admin, 1);
			if (g && (g->held & 0x4000u))
				unig_admin = 0;
			(void)circuit_pack_admin(ctx, mib, 47, &cp_admin);
			if (unig_admin == 0 && cp_admin == 0 &&
			    omci_api_pptp_ethernet_uni_enabled(ctx, me->instance) != 0)
				return -13;   /* "Can't unlock port" */
		}
	}
	if (mask & 0x0018u) {
		me->data[13] = nd[13];
		return omcid_arc_interval_set(ctx, me, nd[14]);
	}
	return 0;
}

static int pptp_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	u16 exec;
	int rc;
	if (!init)
		return -3;
	if (!omci_api_pptp_ethernet_uni_lan_is_available(ctx, me->instance))
		me->flags |= OMCID_ME_F_HIDDEN;
	if (omci_api_pptp_ethernet_uni_create(ctx, me->instance) != 0)
		return -13;
	rc = uni_data_write(ctx, mib, me, init, all_attrs_mask(me->cls), true, &exec);
	if (rc != 0)
		return rc;
	if (omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(ctx, me->instance, 0, 3, 0, 0, 0) != 0)
		return -13;
	return 0;
}

static void pptp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_pptp_ethernet_uni_destroy(ctx, me->instance);
}

static void pptp_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask)
{
	u8 v;
	(void)mib;
	if (mask & 0x4000u) {
		if (me->data[0] != 0)
			me->data[1] = me->data[0];
		else if (omci_api_pptp_ethernet_uni_sensed_type_get(ctx, me->instance, &v) == 0)
			me->data[1] = v;
	}
	if ((mask & 0x0400u) && omci_api_pptp_ethernet_uni_oper_state_get(ctx, me->instance, &v) == 0)
		me->data[5] = v;
}

/* ===================================================================================== 264 UNI-G ============ */
static int unig_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	struct me *p;
	u16 held;
	(void)initializing;
	if (!(mask & 0x4000u))
		return 0;
	held = omcid_me_hold(mib, me, nd[2] == 1 ? 0x4000u : 0);
	me->data[2] = nd[2];
	p = mib_me_find(mib, 11, me->instance);
	if (p) {
		if (nd[2] == 1 && !held) {
			if (omci_api_pptp_ethernet_uni_disabled(ctx, p->instance) != 0)
				return -13;
		} else {
			int rc = pptp_update(ctx, mib, p, p->data, all_attrs_mask(p->cls), false);
			if (rc != 0)
				return rc;
		}
	}
	p = mib_me_find(mib, 53, me->instance);
	if (p && nd[2] != 1 && omcid_me_refresh(ctx, mib, p) != OMCI_MR_OK)
		return -13;
	return 0;
}

static int default_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	u8 buf[OMCID_ME_DATA_MAX];
	u16 exec;
	memset(buf, 0, sizeof buf);
	if (init)
		memcpy(buf, init, me->cls->data_size);
	return uni_data_write(ctx, mib, me, buf, all_attrs_mask(me->cls), true, &exec);
}

/* ======================================================================================= 329 VEIP ========== */
static int veip_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	(void)initializing;
	if (!(mask & 0x8000u))
		return 0;
	if (!omcid_me_hold(mib, me, nd[0] == 1 ? 0x8000u : 0) && nd[0] == 1)   /* (a template's lock: not driven) */
		return omci_api_pptp_ethernet_uni_disabled(ctx, me->instance) != 0 ? -13 : 0;
	{
		u8 cp_admin = 0;
		(void)circuit_pack_admin(ctx, mib, 48, &cp_admin);
		if (cp_admin != 0)
			return 0;
	}
	return omci_api_pptp_ethernet_uni_enabled(ctx, me->instance) != 0 ? -13 : 0;
}

static int veip_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	int rc = default_init(ctx, mib, me, init);
	if (rc != 0)
		return rc;
	return omci_api_veip_create(ctx, me->instance) != 0 ? -13 : 0;
}

static void veip_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_veip_destroy(ctx, me->instance);
}

/* =================================================================== the UCI read and netifd helpers (134 and 347) == */
static bool iph_can_bind(const struct me *me)
{
	return me && me->class_id == 134u && !(me->flags & (OMCI_ME_F_NO_IF | OMCI_ME_F_INACTIVE));
}

/* a ranks before b (both can bind): the one shown first, then the lower number */
static bool iph_before(struct mib *mib, const struct me *a, const struct me *b)
{
	bool sa = omcid_me_uploaded(mib, a), sb = omcid_me_uploaded(mib, b);
	return sa != sb ? sa : a->instance < b->instance;
}

/* THE RULE over the MIB as it stands (`skip`, an instance going away, left out) */
static struct me *iph_pick(struct mib *mib, const struct me *skip)
{
	struct me *best = NULL;
	for (struct me *me = mib_me_next(mib, 134, NULL); me; me = mib_me_next(mib, 134, me))
		if (me != skip && iph_can_bind(me) && (!best || iph_before(mib, me, best)))
			best = me;
	return best;
}

struct me *omcid_iphost_pick(struct mib *mib)
{
	return mib ? iph_pick(mib, NULL) : NULL;
}

struct me *omcid_iphost_me(struct mib *mib)
{
	struct me *me = mib && mib->iphost_bound ? mib_me_find(mib, 134, mib->iphost) : NULL;
	return iph_can_bind(me) ? me : NULL;
}

static void iph_bind(struct mib *mib, const struct me *me)
{
	mib->iphost_bound = me != NULL;
	mib->iphost = me ? me->instance : 0;
}

/* "host" for THE IP host, NULL for every other instance (no interface) */
static const char *iph_ifname(const struct mib *mib, const struct me *me)
{
	return mib && mib->iphost_bound && iph_can_bind(me) && me->instance == mib->iphost ? "host" : NULL;
}

static void net_set(const char *name, const struct omcid_net_opt *o, u32 n)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (h && h->net_set)
		(void)h->net_set(h->user, name, o, n);   /* a refusal is logged by the daemon's hook (omcid_sys_uni.c) */
}

static void net_remove(const char *name)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (h && h->net_remove)
		(void)h->net_remove(h->user, name);
}

static long host_uci_get(const char *path, char *out, u32 cap)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	out[0] = 0;
	if (!h || !h->uci_get)
		return -1;
	return h->uci_get(h->user, path, out, cap);
}

static bool parse_quad(const char *s, u8 out[4])
{
	u32 v[4] = { 0 };
	for (int i = 0; i < 4; i++) {
		u32 n = 0, digits = 0;
		while (*s >= '0' && *s <= '9') {
			n = n * 10u + (u32)(*s - '0');
			s++;
			if (++digits > 3)
				return false;
		}
		if (!digits || n > 255)
			return false;
		v[i] = n;
		if (i < 3) {
			if (*s != '.')
				return false;
			s++;
		}
	}
	if (*s && *s != '/' && *s != ' ')
		return false;
	for (int i = 0; i < 4; i++)
		out[i] = (u8)v[i];
	return true;
}

/* ============================================================================== 134 IP host config data ==== */
/* The OLT's IPv4 addressing of THE IP host as netifd options: omcid_iph_cfg_build (omcid_net_cfg.c — the options, their
 * offsets, the client id's form). */

static void iph_apply(struct mib *mib, const u8 *nd)
{
	struct omcid_iph_cfg c;
	mib->iphost_handed = omcid_iph_cfg_build(&c, nd);
	if (mib->iphost_handed)
		net_set(OMCID_NET_IPHOST, c.o, c.n);
	else
		net_remove(OMCID_NET_IPHOST);
}

/* the OLT's interface removed (THE IP host goes, or moves): nothing of the OLT's addressing is in force */
static void iph_unhand(struct mib *mib)
{
	net_remove(OMCID_NET_IPHOST);
	mib->iphost_handed = false;
}

/* THE IP host's stored addressing handed to netifd (nothing when it holds none): the host's carrier back while it is in force,
 * and a pass-on (iph_shutdown) */
static void iph_hand_stored(struct mib *mib, const struct me *me)
{
	struct omcid_iph_cfg c;
	if (omcid_iph_cfg_build(&c, me->data)) {
		net_set(OMCID_NET_IPHOST, c.o, c.n);
		mib->iphost_handed = true;
	}
}

static int iph_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	(void)ctx;
	/* whether the OLT itself configured this IP host's addressing — its Set naming IP options (attr 1) or
	 * the IP address (attr 4) left DHCP on or an address — the addressing the builder hands netifd, omcid_iph_addressed —
	 * (OMCI_ME_F_OLT_ADDR, read by the placement: omcid_place.h R8; ME 347's on the same terms, ip6h_update). Before the
	 * interface test: an instance with no interface is still the OLT's to address */
	if (!initializing && mib && mib->origin == OMCID_ORIGIN_OLT && (mask & 0x9000u)) {
		if (omcid_iph_addressed(nd))
			me->flags |= OMCI_ME_F_OLT_ADDR;
		else
			me->flags &= ~OMCI_ME_F_OLT_ADDR;
	}
	if (!iph_ifname(mib, me))
		return 0;
	if ((mask & 0xbf06u) == 0)
		return 0;
	if (initializing)
		return 0;
	iph_apply(mib, nd);
	return 0;
}

void omcid_iphost_link_up(struct mib *mib)
{
	struct me *me = omcid_iphost_me(mib);   /* THE IP host (above) */
	if (me && mib->iphost_handed)
		iph_hand_stored(mib, me);
	omcid_ip6host_link_up(mib);
}

static int iph_image(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 buf[OMCID_ME_DATA_MAX];
	const char *ifn = iph_ifname(mib, me);
	u16 exec;
	memset(buf, 0, sizeof buf);
	if (ifn) {
		static const struct { const char *opt; u16 off; } q[] = { { "ipaddr", 32 }, { "netmask", 36 }, { "gateway", 40 } };
		char path[64], val[96];
		for (u32 i = 0; i < ARRAY_LEN(q); i++) {
			snprintf(path, sizeof path, "network.%s.%s", ifn, q[i].opt);
			if (host_uci_get(path, val, sizeof val) >= 0)
				(void)parse_quad(val, buf + q[i].off);
		}
		snprintf(path, sizeof path, "network.%s.host_name", ifn);
		if (host_uci_get(path, val, sizeof val) >= 0)
			memcpy(buf + 97, val, strnlen(val, 25));
		snprintf(path, sizeof path, "network.%s.clientid", ifn);
		if (host_uci_get(path, val, sizeof val) >= 0)
			memcpy(buf + 7, val, strnlen(val, 25));
	}
	return uni_data_write(ctx, mib, me, buf, all_attrs_mask(me->cls), true, &exec);
}

static void iph_move(struct omci_ctx *ctx, struct mib *mib, struct me *to)
{
	struct me *from = omcid_iphost_me(mib);
	iph_bind(mib, to);
	if (!from || from == to)
		return;
	if (mib->iphost_handed)
		iph_unhand(mib);
	(void)iph_image(ctx, mib, from);   /* (unbound now: iph_ifname reads no interface) */
}

static int iph_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	struct me *cur = omcid_iphost_me(mib);
	(void)init;
	if (mib && iph_can_bind(me) && (!cur || iph_before(mib, me, cur)))
		iph_move(ctx, mib, me);   /* THE IP HOST claimed (above) */
	return iph_image(ctx, mib, me);
}

void omcid_iphost_settle(struct omci_ctx *ctx, struct mib *mib)
{
	struct me *want = iph_pick(mib, NULL);
	if (want == omcid_iphost_me(mib) && (want != NULL) == mib->iphost_bound)
		return;
	iph_move(ctx, mib, want);
	if (want)
		(void)iph_image(ctx, mib, want);
}

static void iph_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx;
	if (!iph_ifname(mib, me))
		return;
	iph_unhand(mib);
	if (mib->teardown) {
		iph_bind(mib, NULL);
		return;
	}
	me = iph_pick(mib, me);
	iph_bind(mib, me);
	if (me)
		iph_hand_stored(mib, me);
}

static bool next_line(const char **p, const char *end, char *line, u32 cap)
{
	u32 n = 0;
	if (*p >= end)
		return false;
	while (*p < end && **p != '\n') {
		if (n + 1 < cap)
			line[n++] = **p;
		(*p)++;
	}
	if (*p < end)
		(*p)++;
	line[n] = 0;
	return true;
}

static bool word_eq(const char *s, const char *w)
{
	u32 n = (u32)strlen(w);
	return memcmp(s, w, n) == 0 && (s[n] == 0 || s[n] == ' ' || s[n] == '\t');
}

static const char *after_prefix(const char *s, const char *pfx)
{
	u32 n = (u32)strlen(pfx);
	if (memcmp(s, pfx, n) != 0)
		return NULL;
	s += n;
	while (*s == ' ' || *s == '\t')
		s++;
	return s;
}

static long host_read(const char *path, char *buf, u32 cap)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (!h || !h->read_file)
		return -1;
	return h->read_file(h->user, path, buf, cap);
}

static void resolv_dns(const char *ifn, u32 index, u8 out[4])
{
	static char file[4096];
	char line[128];
	const char *p, *end, *w;
	long n = host_read("/etc/resolv.conf", file, sizeof file);
	bool hdr = false;
	u32 cnt = 0;
	memset(out, 0, 4);
	if (n <= 0)
		return;
	p = file;
	end = file + n;
	while (next_line(&p, end, line, sizeof line)) {
		if (!hdr) {
			w = after_prefix(line, "# Interface");
			if (w && word_eq(w, ifn))
				hdr = true;
			continue;
		}
		w = after_prefix(line, "nameserver");
		if (w && parse_quad(w, out)) {
			cnt++;
			if ((cnt == 1 && index == 0) || (cnt == 2 && index != 0))
				return;
			memset(out, 0, 4);
		}
	}
	memset(out, 0, 4);
}

static void resolv_domain(const char *ifn, u8 out[25])
{
	static char file[4096];
	char line[128];
	const char *p, *end, *w;
	long n = host_read("/etc/resolv.conf", file, sizeof file);
	bool hdr = false;
	memset(out, 0, 25);
	if (n <= 0)
		return;
	p = file;
	end = file + n;
	while (next_line(&p, end, line, sizeof line)) {
		if (!hdr) {
			w = after_prefix(line, "# Interface");
			if (w && word_eq(w, ifn))
				hdr = true;
			continue;
		}
		w = after_prefix(line, "search");
		if (w && *w) {
			u32 k = 0;
			while (w[k] && w[k] != ' ' && w[k] != '\t' && k < 25)
				k++;
			memcpy(out, w, k);
			return;
		}
	}
}


static void route_gw(const char *ifn, u8 out[4])
{
	static char file[4096];
	char line[256];
	const char *p, *end;
	long n = host_read("/proc/net/route", file, sizeof file);
	bool first = true;
	memset(out, 0, 4);
	if (n <= 0)
		return;
	p = file;
	end = file + n;
	while (next_line(&p, end, line, sizeof line)) {
		const char *s = line, *g;
		u32 k = 0;
		if (first) {
			first = false;
			continue;
		}
		while (s[k] && s[k] != '\t' && s[k] != ' ')
			k++;
		if (k != strlen(ifn) || memcmp(s, ifn, k) != 0)
			continue;
		g = s + k;
		for (int f = 0; f < 2; f++) {           /* skip the separator + the destination field */
			while (*g == '\t' || *g == ' ')
				g++;
			if (f == 0)
				while (*g && *g != '\t' && *g != ' ')
					g++;
		}
		for (int i = 0; i < 4; i++) {
			int hi = hex_digit(g[2 * i]), lo = hi >= 0 ? hex_digit(g[2 * i + 1]) : -1;
			if (hi < 0 || lo < 0) {
				memset(out, 0, 4);
				return;
			}
			out[i] = (u8)(hi << 4 | lo);
		}
		return;
	}
}

int omcid_iphost_netdev_mac(u8 mac[6])
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	if (h && h->if_hwaddr && h->if_hwaddr(h->user, "host", mac) == 0)
		return 0;
	memset(mac, 0, 6);
	return -1;
}

static void iph_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	const char *ifn = iph_ifname(mib, me);
	u8 *d = me->data;
	bool dhcp = (d[0] & 1u) != 0;
	(void)ctx;
	if (!ifn)
		return;
	if (mask & 0x4000u) {
		u8 mac[6];
		if (omcid_iphost_netdev_mac(mac) == 0)   /* (ifn is "host": iph_ifname's one interface) */
			memcpy(d + 1, mac, 6);
	}
	for (int which = 0; which < 2; which++) {
		u16 bit = which ? 0x0040u : 0x0080u;
		if (!(mask & bit))
			continue;
		if (!dhcp) {
			memcpy(d + 52 + 4 * which, d + 32 + 4 * which, 4);
		} else {
			u8 a[4] = { 0, 0, 0, 0 };
			if (!h || !h->if_addr4 || h->if_addr4(h->user, ifn, which, a) != 0)
				memset(a, 0, 4);
			memcpy(d + 52 + 4 * which, a, 4);
		}
	}
	if (mask & 0x0020u) {
		if (dhcp)
			route_gw(ifn, d + 60);
		else
			memcpy(d + 60, d + 40, 4);
	}
	if (mask & 0x0010u) {
		if (dhcp)
			resolv_dns(OMCID_NET_IPHOST, 0, d + 64);   /* netifd's block of the OLT's interface */
		else
			memcpy(d + 64, d + 44, 4);
	}
	if (mask & 0x0008u) {
		if (dhcp)
			resolv_dns(OMCID_NET_IPHOST, 1, d + 68);
		else
			memcpy(d + 68, d + 48, 4);
	}
	if (mask & 0x0004u)
		resolv_domain(OMCID_NET_IPHOST, d + 72);
	if (mask & 0x0002u)
		memset(d + 97, 0, 25);
}

/* ============================================================================== 347 IPv6 host config data == */
/* an IPv6 address from its text (what omcid_v6_fmt, omcid_net_cfg.c, prints; the UCI values the init reads) */
static bool v6_parse(const char *s, u8 out[16])
{
	u16 w[8];
	int n = 0, dbl = -1;
	memset(w, 0, sizeof w);
	if (s[0] == ':' && s[1] == ':') {
		dbl = 0;
		s += 2;
	}
	while (*s && *s != '/' && *s != ' ') {
		u32 v = 0;
		int k = 0;
		while (hex_digit(*s) >= 0 && k < 4) {
			v = v << 4 | (u32)hex_digit(*s);
			s++;
			k++;
		}
		if (!k || n >= 8)
			return false;
		w[n++] = (u16)v;
		if (*s == ':') {
			s++;
			if (*s == ':') {
				if (dbl >= 0)
					return false;
				dbl = n;
				s++;
			}
		} else if (*s && *s != '/' && *s != ' ') {
			return false;
		}
	}
	if (dbl >= 0) {
		int tail = n - dbl;
		for (int i = 0; i < tail; i++)
			w[7 - i] = w[n - 1 - i];
		for (int i = dbl; i < 8 - tail; i++)
			w[i] = 0;
	} else if (n != 8) {
		return false;
	}
	for (int i = 0; i < 8; i++) {
		out[2 * i] = (u8)(w[i] >> 8);
		out[2 * i + 1] = (u8)w[i];
	}
	return true;
}

/* the first (index 0) or second token of a uci list value ("a b c") */
static bool list_token(const char *v, u32 index, char *tok, u32 cap)
{
	u32 i = 0;
	while (*v) {
		u32 k = 0;
		while (*v == ' ')
			v++;
		if (!*v)
			break;
		while (v[k] && v[k] != ' ')
			k++;
		if (i == index) {
			if (k >= cap)
				return false;
			memcpy(tok, v, k);
			tok[k] = 0;
			return true;
		}
		v += k;
		i++;
	}
	return false;
}

static int ip6h_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	u8 buf[OMCID_ME_DATA_MAX];
	char val[256], tok[64];
	u16 exec;
	(void)init;
	(void)h;
	if (!omcid_omcc_supports(0x300u) && !omcid_persona_shape_in_force())
		me->flags |= OMCID_ME_F_HIDDEN;
	memset(buf, 0, sizeof buf);
	if (host_uci_get("network.host6.ip6addr", val, sizeof val) >= 0 && list_token(val, 0, tok, sizeof tok))
		(void)v6_parse(tok, buf + 48);
	if (host_uci_get("network.host6.ip6prefix", val, sizeof val) >= 0 && list_token(val, 0, tok, sizeof tok) &&
	    v6_parse(tok, buf + 194)) {
		const char *sl = tok;
		u32 len = 128;
		while (*sl && *sl != '/')
			sl++;
		if (*sl == '/') {
			len = 0;
			for (sl++; *sl >= '0' && *sl <= '9'; sl++)
				len = len * 10u + (u32)(*sl - '0');
		}
		buf[193] = (u8)len;   /* the ucimap ip struct's prefix byte (+16); 128 when no "/n" (INFERENCE) */
	}
	if (host_uci_get("network.host6.ip6gw", val, sizeof val) >= 0 && list_token(val, 0, tok, sizeof tok))
		(void)v6_parse(tok, buf + 64);
	if (host_uci_get("network.host6.dns", val, sizeof val) >= 0) {
		if (list_token(val, 0, tok, sizeof tok))
			(void)v6_parse(tok, buf + 80);
		if (list_token(val, 1, tok, sizeof tok))
			(void)v6_parse(tok, buf + 96);
	}
	return uni_data_write(ctx, mib, me, buf, all_attrs_mask(me->cls), true, &exec);
}

static int ip6h_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask, bool initializing)
{
	struct omcid_ip6h_cfg c;
	(void)ctx;
	if (!initializing && mib && mib->origin == OMCID_ORIGIN_OLT && (mask & 0x8800u)) {
		if (omcid_ip6h_addressed(nd))
			me->flags |= OMCI_ME_F_OLT_ADDR;
		else
			me->flags &= ~OMCI_ME_F_OLT_ADDR;
	}
	if ((mask & 0xaf08u) == 0)
		return 0;
	if (initializing)
		return 0;
	if (omcid_ip6h_cfg_build(&c, nd))
		net_set(OMCID_NET_IPHOST6, c.o, c.n);
	else
		net_remove(OMCID_NET_IPHOST6);
	return 0;
}

/* `host` up again (omcid_iphost_link_up): the OLT's IPv6 addressing handed over again from the first ME 347 that holds one */
void omcid_ip6host_link_up(struct mib *mib)
{
	struct omcid_ip6h_cfg c;
	for (struct me *me = mib_me_next(mib, 347, NULL); me; me = mib_me_next(mib, 347, me))
		if (omcid_ip6h_cfg_build(&c, me->data)) {
			net_set(OMCID_NET_IPHOST6, c.o, c.n);
			return;
		}
}

static void ip6h_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)ctx; (void)mib; (void)me;
	net_remove(OMCID_NET_IPHOST6);
}

static void ip6h_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me, u16 mask)
{
	const struct omcid_uni_host *h = omcid_uni_host_get();
	u8 *d = me->data;
	(void)ctx; (void)mib;
	if (mask & 0x4000u) {
		u8 mac[6];
		if (omcid_iphost_netdev_mac(mac) == 0)
			memcpy(d + 1, mac, 6);
	}
	if ((mask & 0x1000u) && h && h->if_ll6) {
		u8 ll[16];
		if (h->if_ll6(h->user, "host", ll) == 0)
			memcpy(d + 32, ll, 16);
	}
	if (mask & 0x0010u) {
		char val[96];
		long n = host_uci_get("network.host6.clientid", val, sizeof val);
		if (n >= 0) {
			if (n < 26) {
				memset(d + 168, 0, 25);
				memcpy(d + 168, val, strnlen(val, 25));
			}
		} else {
			u8 duid[25];
			memset(duid, 0, sizeof duid);
			duid[1] = 3;
			duid[3] = 1;
			if (omcid_iphost_netdev_mac(duid + 4) == 0)
				memcpy(d + 168, duid, 25);
		}
	}
}

/* ============================================================================= 136 / 137 / 157 (OLT-created) == */
#if OMCID_ME_DATA_MAX >= 376
static const struct vrule ls_rules[] = { { 1, VR_UINT, 0x0f, NULL, 0 } };    /* Large string "Number of parts" max 15 */
static enum omci_result ls_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)mib;
	*exec_mask |= vrules_check(me->cls, ls_rules, ARRAY_LEN(ls_rules), data);
	return OMCI_MR_OK;
}
#endif

/* ===================================================================================== the me_class tables == */
static enum omci_result olt_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)req;
	return dp_delete_common(mib, me, rsp);
}

static const struct me_class me_pptp = {
	.class_id = 11, .name = "Physical path termination point Ethernet UNI",
	.attrs = pptp_attrs, .nattr = (u8)ARRAY_LEN(pptp_attrs), .data_size = 17,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_unig = {
	.class_id = 264, .name = "UNI-G",
	.attrs = unig_attrs, .nattr = (u8)ARRAY_LEN(unig_attrs), .data_size = 6,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_veip = {
	.class_id = 329, .name = "Virtual Ethernet interface point",
	.attrs = veip_attrs, .nattr = (u8)ARRAY_LEN(veip_attrs), .data_size = 31,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_iph = {
	.class_id = 134, .name = "IP host config data",
	.attrs = iph_attrs, .nattr = (u8)ARRAY_LEN(iph_attrs), .data_size = 122,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get, [OMCID_UNI_ACT_TEST] = uni_test },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};
static const struct me_class me_tcpudp = {
	.class_id = 136, .name = "TCP/UDP config data",
	.attrs = tcpudp_attrs, .nattr = (u8)ARRAY_LEN(tcpudp_attrs), .data_size = 6,
	.sbc_mask = 0xF000,   /* attrs 1-4 set-by-create (DATA: model prop 'S') */
	.actions = { [OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = olt_delete, [OMCI_ACT_SET] = dp_set,
		     [OMCI_ACT_GET] = omci_generic_get },
};
static const struct me_class me_netaddr = {
	.class_id = 137, .name = "Network address",
	.attrs = netaddr_attrs, .nattr = (u8)ARRAY_LEN(netaddr_attrs), .data_size = 4,
	.sbc_mask = 0xC000,   /* attrs 1-2 set-by-create (DATA: model prop 'S') */
	.actions = { [OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = olt_delete, [OMCI_ACT_SET] = dp_set,
		     [OMCI_ACT_GET] = omci_generic_get },
};
static const struct me_class me_ip6h = {
	.class_id = 347, .name = "IPv6 host config data",
	.attrs = ip6h_attrs, .nattr = (u8)ARRAY_LEN(ip6h_attrs), .data_size = 238,
	.actions = { [OMCI_ACT_SET] = uni_set, [OMCI_ACT_GET] = uni_get, [OMCID_UNI_ACT_TEST] = uni_test },
	.init_ex = uni_init_ex, .shutdown_ex = uni_shutdown_ex, .update_ex = uni_update_ex, .validate_ex = uni_validate_ex,
};

/* 157 Large string: 1 + 15 x 25 = 376 data bytes (DATA: 0x178) — wider than OMCID_ME_DATA_MAX (256) in
 * today's omcid.h. It registers only once the shared constant is raised (a shared change, reported): until then a 157
 * Create answers UNKNOWN_ME, as for any unsupported class. */
#if OMCID_ME_DATA_MAX >= 376
static const struct me_attr ls_attrs[] = {
	{  1,  1,   0, 1, 1, "Number of parts" },
	{  2, 25,   1, 1, 1, "Part 1" },  {  3, 25,  26, 1, 1, "Part 2" },  {  4, 25,  51, 1, 1, "Part 3" },
	{  5, 25,  76, 1, 1, "Part 4" },  {  6, 25, 101, 1, 1, "Part 5" },  {  7, 25, 126, 1, 1, "Part 6" },
	{  8, 25, 151, 1, 1, "Part 7" },  {  9, 25, 176, 1, 1, "Part 8" },  { 10, 25, 201, 1, 1, "Part 9" },
	{ 11, 25, 226, 1, 1, "Part 10" }, { 12, 25, 251, 1, 1, "Part 11" }, { 13, 25, 276, 1, 1, "Part 12" },
	{ 14, 25, 301, 1, 1, "Part 13" }, { 15, 25, 326, 1, 1, "Part 14" }, { 16, 25, 351, 1, 1, "Part 15" },
};
static const struct me_class me_ls = {
	.class_id = 157, .name = "Large string",
	.attrs = ls_attrs, .nattr = (u8)ARRAY_LEN(ls_attrs), .data_size = 376,
	.sbc_mask = 0,        /* no set-by-create attribute (DATA: model) */
	.validate = ls_validate,
	.actions = { [OMCI_ACT_CREATE] = dp_create, [OMCI_ACT_DELETE] = olt_delete, [OMCI_ACT_SET] = dp_set,
		     [OMCI_ACT_GET] = omci_generic_get },
};
#define UNI_HAVE_157 1
#else
#define UNI_HAVE_157 0
#endif

/* the per-class ops */
static const struct uni_ops uni_ops_tab[] = {
	{ 11, pptp_init, pptp_update, pptp_shutdown, pptp_refresh, pptp_rules, ARRAY_LEN(pptp_rules), false },
	{ 134, iph_init, iph_update, iph_shutdown, iph_refresh, iph_rules, ARRAY_LEN(iph_rules), false },
	{ 264, default_init, unig_update, NULL, NULL, unig_rules, ARRAY_LEN(unig_rules), false },
	{ 329, veip_init, veip_update, veip_shutdown, NULL, NULL, 0, true },
	{ 347, ip6h_init, ip6h_update, ip6h_shutdown, ip6h_refresh, ip6h_rules, ARRAY_LEN(ip6h_rules), false },
};

static const struct uni_ops *ops_of(u16 class_id)
{
	for (u32 i = 0; i < ARRAY_LEN(uni_ops_tab); i++)
		if (uni_ops_tab[i].class_id == class_id)
			return &uni_ops_tab[i];
	return NULL;
}

static enum omci_result uni_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	u8 buf[OMCID_ME_DATA_MAX];
	if (!ops || !ops->init)
		return mib_me_default_init(ctx, mib, me, init_data);
	memset(buf, 0, sizeof buf);
	if (init_data)
		memcpy(buf, init_data, me->cls->data_size);
	return ops->init(ctx, mib, me, init_data ? buf : NULL) != 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

static void uni_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	if (ops && ops->shutdown)
		ops->shutdown(ctx, mib, me);
}

static enum omci_result uni_update_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	const struct uni_ops *ops = ops_of(me->class_id);
	if (!ops || !ops->update)
		return OMCI_MR_OK;
	return ops->update(ctx, mib, me, nd, mask, false) != 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* ================================================================================== the exported entries == */
void omcid_uni_refresh_me(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const struct uni_ops *ops = me ? ops_of(me->class_id) : NULL;
	if (ops && ops->refresh)
		ops->refresh(ctx, mib, me, 0xffffu);
}

void omcid_uni_refresh(struct omci_ctx *ctx, struct mib *mib)
{
	for (u32 i = 0; i < ARRAY_LEN(uni_ops_tab); i++) {
		if (!uni_ops_tab[i].refresh)
			continue;
		for (struct me *p = mib_me_next(mib, uni_ops_tab[i].class_id, NULL); p;
		     p = mib_me_next(mib, uni_ops_tab[i].class_id, p))
			uni_ops_tab[i].refresh(ctx, mib, p, 0xffffu);
	}
}

/* ====================================================================================== registration === */
static const struct me_class *const uni_classes[] = {
	&me_pptp, &me_iph, &me_tcpudp, &me_netaddr,
#if UNI_HAVE_157
	&me_ls,
#endif
	&me_unig, &me_veip, &me_ip6h,
};

/* the group's private state (the VEIP / LCT / xDSL maps) belongs to the MEs a MIB build / MIB reset drops */
static void uni_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	omcid_uni_api_reset();
}

static const struct omcid_group uni_group = {
	"uni", uni_classes, (u32)ARRAY_LEN(uni_classes), NULL, 0, uni_reset
};
OMCID_GROUP(uni_group);
