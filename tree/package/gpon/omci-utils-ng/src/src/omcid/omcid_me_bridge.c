/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_uni.h"
#include "omcid_place.h" /* omcid_bridge_pmapper_resolve's contract */
#include "omcid_overlay.h" /* a LOCAL bridge port is not counted for the OLT */
#include "omcid_misc.h"  /* the ME 49 filter APIs + the ME 79 preassign */
#include "omcid_persona.h" /* the model's bytes in the module's own companion (46) */
#include "base/base.h"
#include <string.h>


/* =================================================== 45 MAC bridge service profile ======================== */
static const struct me_attr msbp_attrs[] = {
	{ .number = 1,  .size = 1, .offset = 0,  .readable = 1, .writable = 1, .name = "Spanning tree ind" },
	{ .number = 2,  .size = 1, .offset = 1,  .readable = 1, .writable = 1, .name = "Learning ind" },
	{ .number = 3,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Port bridging ind" },
	{ .number = 4,  .size = 2, .offset = 3,  .readable = 1, .writable = 1, .name = "Priority" },
	{ .number = 5,  .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Max age" },
	{ .number = 6,  .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Hello time" },
	{ .number = 7,  .size = 2, .offset = 9,  .readable = 1, .writable = 1, .name = "Forward delay" },
	{ .number = 8,  .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "Unknown MAC address discard" },
	{ .number = 9,  .size = 1, .offset = 12, .readable = 1, .writable = 1, .name = "MAC learning depth" },
	{ .number = 10, .size = 4, .offset = 13, .readable = 1, .writable = 1, .name = "Dynamic filtering ageing time" },
};

static void msbp_mbp_collect(struct mib *mib, u16 bridge_me_id, struct omci_mbp_list *l)
{
	memset(l, 0, sizeof *l);
	l->bridge_me_id = bridge_me_id;
	for (struct me *p = mib_me_next(mib, 47, NULL); p; p = mib_me_next(mib, 47, p)) {
		struct omci_mbp_port *e;
		if (get_be16(p->data) != bridge_me_id || l->count >= OMCID_MBP_REFRESH_PORTS)
			continue;
		e = &l->port[l->count++];
		e->me_id = p->instance;
		e->tp_type = p->data[3];
		e->tp_ptr = get_be16(p->data + 4);
		e->mac_learning_depth = p->data[23];
	}
}

static enum omci_result msbp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	if (omci_api_mac_bridge_service_profile_update(ctx, me->instance, d[1], d[2], d[11], d[12],
						       get_be32(d + 13)) != 0)
		return OMCI_MR_PROC_ERR;
	if (d[1] == 1) {
		struct omci_mbp_list l;
		msbp_mbp_collect(mib, me->instance, &l);
		(void)omci_api_refresh_mbp_mac_learning_depth(ctx, &l);
	}
	return OMCI_MR_OK;
}

static void msbp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (omci_api_mac_bridge_service_profile_destroy(ctx, me->instance) != 0)
		return;
	(void)mib_me_delete(mib, 46, me->instance);
}

static enum omci_result msbp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result = OMCI_MR_OK;
	dp_sbc_parse(me->cls, req, me->data);
	if (omci_api_mac_bridge_service_profile_init(ctx, me->instance) != 0)
		result = OMCI_MR_PROC_ERR;
	if (result == OMCI_MR_OK)
		result = msbp_update(ctx, mib, me);
	if (result == OMCI_MR_OK) {
		struct me *bcd = mib_me_create(mib, 46, me->instance, NULL);
		if (!bcd)
			result = OMCI_MR_PROC_ERR;
		else   /* the model's bytes in the module's own companion (omcid_persona.c THE MODULE'S OWN COMPANIONS) */
			omcid_persona_companion_lay(mib, bcd, bcd->data);
	}
	if (result != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* its shutdown (msbp_shutdown) runs there */
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* ================================================ 46 MAC bridge configuration data ========================== */
static const struct me_attr mbcd_attrs[] = {
	{ .number = 1, .size = 6, .offset = 0,  .readable = 1, .writable = 0, .name = "Bridge MAC address" },
	{ .number = 2, .size = 2, .offset = 6,  .readable = 1, .writable = 0, .name = "Bridge priority" },
	{ .number = 3, .size = 8, .offset = 8,  .readable = 1, .writable = 0, .name = "Designated root" },
	{ .number = 4, .size = 4, .offset = 16, .readable = 1, .writable = 0, .name = "Root path cost" },
	{ .number = 5, .size = 1, .offset = 20, .readable = 1, .writable = 0, .name = "Bridge port count" },
	{ .number = 6, .size = 2, .offset = 21, .readable = 1, .writable = 0, .name = "Root port num" },
	{ .number = 7, .size = 2, .offset = 23, .readable = 1, .writable = 0, .name = "Hello time" },
	{ .number = 8, .size = 2, .offset = 25, .readable = 1, .writable = 0, .name = "Forward delay" },
};

static int mbcd_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	struct me *parent = mib_me_find(mib, 45, me->instance);
	u8 count = 0;
	if (!parent)
		return -11;
	memcpy(data + 6, parent->data + 3, 2);
	if (omci_api_bridge_port_count_get(ctx, me->instance, &count) != 0)
		return -13;
	/* the overlay's LOCAL ports are the GPE's but never the OLT's — the count it reads is its own */
	for (struct me *p = mib_me_next(mib, 47, NULL); p && count; p = mib_me_next(mib, 47, p))
		if (get_be16(p->data) == me->instance && omcid_overlay_is_local(47, p->instance))
			count--;
	data[20] = count;
	return 0;
}

/* ============================================ 47 MAC bridge port configuration data ========================== */
static const struct me_attr mbpcd_attrs[] = {
	{ .number = 1,  .size = 2, .offset = 0,  .readable = 1, .writable = 1, .name = "Bridge id pointer" },
	{ .number = 2,  .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Port num" },
	{ .number = 3,  .size = 1, .offset = 3,  .readable = 1, .writable = 1, .name = "TP type" },
	{ .number = 4,  .size = 2, .offset = 4,  .readable = 1, .writable = 1, .name = "TP pointer" },
	{ .number = 5,  .size = 2, .offset = 6,  .readable = 1, .writable = 1, .name = "Port priority" },
	{ .number = 6,  .size = 2, .offset = 8,  .readable = 1, .writable = 1, .name = "Port path cost" },
	{ .number = 7,  .size = 1, .offset = 10, .readable = 1, .writable = 1, .name = "Port spanning tree ind" },
	{ .number = 8,  .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "Deprecated 1" },
	{ .number = 9,  .size = 1, .offset = 12, .readable = 1, .writable = 1, .name = "Deprecated 2" },
	{ .number = 10, .size = 6, .offset = 13, .readable = 1, .writable = 0, .name = "Port MAC address" },
	{ .number = 11, .size = 2, .offset = 19, .readable = 1, .writable = 1, .name = "Outbound TD pointer" },
	{ .number = 12, .size = 2, .offset = 21, .readable = 1, .writable = 1, .name = "Inbound TD pointer" },
	{ .number = 13, .size = 1, .offset = 23, .readable = 1, .writable = 1, .name = "MAC learning depth" },
};

static void mbpcd_bridge_walker(struct omci_ctx *ctx, struct mib *mib, u16 bridge_me_id)
{
	u32 seen = 0;
	for (struct me *p = mib_me_next(mib, 47, NULL); p && seen < 16u; p = mib_me_next(mib, 47, p)) {
		if (get_be16(p->data) != bridge_me_id)
			continue;
		seen++;
		switch (p->data[3]) {
		case 1:
			(void)omci_api_mac_bridge_port_config_data_uni(ctx, bridge_me_id, p->instance, get_be16(p->data + 4));
			break;
		case 4:
			(void)omci_api_mac_bridge_port_config_data_ip_host(ctx, bridge_me_id, p->instance);
			break;
		case 7:
			(void)omci_api_mac_bridge_port_config_data_xdsl(ctx, bridge_me_id, p->instance, get_be16(p->data + 4));
			break;
		case 11:
			(void)omci_api_mac_bridge_port_config_data_veip(ctx, bridge_me_id, p->instance, get_be16(p->data + 4));
			break;
		default:
			break;
		}
	}
}

static enum omci_result mbpcd_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	if (omci_api_mac_bridge_port_config_data_update(ctx, me->instance, get_be16(d), d[2], d[3], get_be16(d + 4),
							get_be16(d + 19), get_be16(d + 21), d[23], 1, 1) != 0)
		return OMCI_MR_PROC_ERR;
	if (d[3] == 3)
		mbpcd_bridge_walker(ctx, mib, get_be16(d));
	return OMCI_MR_OK;
}


static u32 iphost_filter_list = 0xffffffffu;
static u8 iphost_held[6];
static bool iphost_held_ok;

static void iphost_macs(u8 mac[12])
{
	if (iphost_held_ok && iphost_filter_list != 0xffffffffu)
		memcpy(mac, iphost_held, 6);
	else
		(void)omcid_iphost_netdev_mac(mac);
	memset(mac + 6, 0xff, 6);
}

static int iphost_filter_add(struct omci_ctx *ctx, struct mib *mib, u16 bridge_me_id, u16 me_id)
{
	static const u8 f[10] = { 1, 1, 1, 1, 1, 1, 1, 1, 0, 1 };
	u8 mac[12];
	u32 list_out = 0xffffffffu;
	(void)omcid_bridge_iphost_follow(ctx, mib);   /* (nothing when no list is held or the MAC is the same; a failure keeps it) */
	iphost_macs(mac);
	for (u32 i = 0; i < 2u; i++) {
		if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, me_id, iphost_filter_list, mac + 6u * i,
								    &list_out) != 0)
			return -1;
		if (i == 0) {
			memcpy(iphost_held, mac, 6);
			iphost_held_ok = true;
		}
		if (iphost_filter_list != list_out &&
		    omci_api_mac_bridge_port_filter_assign(ctx, me_id, bridge_me_id, list_out, 0, 3) != 0)
			return -1;
		iphost_filter_list = list_out;
	}
	return omci_api_mac_bridge_port_filter_preassign_table_update(ctx, me_id, f) != 0 ? -1 : 0;
}

static int iphost_filter_remove(struct omci_ctx *ctx, u16 bridge_me_id, u16 me_id)
{
	u8 mac[12];
	u32 list = iphost_filter_list, list_out = 0xffffffffu;
	iphost_macs(mac);
	for (u32 i = 0; i < 2u; i++) {
		u8 mode;
		if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, me_id, list, mac + 6u * i, &list_out) != 0)
			return -1;
		if (list == list_out)
			continue;
		iphost_filter_list = list_out;
		list = list_out + 1u == 0 ? 0 : list_out;
		mode = list_out + 1u == 0 ? 0 : 3;
		if (omci_api_mac_bridge_port_filter_assign(ctx, me_id, bridge_me_id, list, 0, mode) != 0)
			return -1;
	}
	if (iphost_filter_list == 0xffffffffu)
		iphost_held_ok = false;          /* the list emptied: it holds no host MAC any more */
	return 0;
}

static int iphost_assign_all(struct omci_ctx *ctx, struct mib *mib, u32 list, u8 mode)
{
	for (struct me *m = mib ? mib_me_next(mib, 47, NULL) : NULL; m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 4 && omci_api_mac_bridge_port_filter_assign(ctx, m->instance, get_be16(m->data), list, 0, mode) != 0)
			return -1;
	return 0;
}

int omcid_bridge_iphost_follow(struct omci_ctx *ctx, struct mib *mib)
{
	u8 now[6];
	u32 list = iphost_filter_list, out = 0xffffffffu;
	u16 any = 0xffffu;
	if (!iphost_held_ok || list == 0xffffffffu)
		return 0;                        /* no IP-host filter is made: the next port's add takes the netdev's MAC */
	if (omcid_iphost_netdev_mac(now) != 0)
		return -2;                       /* the netdev's MAC not read: never a change to a MAC nobody read; the list keeps its own */
	if (!memcmp(now, iphost_held, 6))
		return 0;
	for (struct me *m = mib ? mib_me_next(mib, 47, NULL) : NULL; m; m = mib_me_next(mib, 47, m))
		if (m->data[3] == 4) {
			any = m->instance;
			break;
		}
	if (omci_api_mac_bridge_port_filter_table_entry_add(ctx, any, list, now, &out) != 0)
		return -1;
	if (omci_api_mac_bridge_port_filter_table_entry_remove(ctx, any, list, iphost_held, &out) != 0)
		return -1;                       /* (the held MAC stays: the next ifup swaps again; the new one's row is found) */
	memcpy(iphost_held, now, 6);
	if (out != list) {
		const bool empty = out == 0xffffffffu;
		iphost_filter_list = out;
		iphost_held_ok = !empty;
		if (iphost_assign_all(ctx, mib, empty ? 0 : out, empty ? 0 : 3) != 0)
			return -1;
	}
	return 1;
}

u32 omcid_bridge_iphost_list_get(void) { return iphost_filter_list; }
void omcid_bridge_iphost_list_set(u32 v) { iphost_filter_list = v; }

static void mbpcd_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (me->data[3] == 4)
		(void)iphost_filter_remove(ctx, get_be16(me->data), me->instance);
	omcid_misc_bp_children_teardown(ctx, mib, me->instance);
	(void)omci_api_mac_bridge_port_config_data_destroy(ctx, me->instance, me->data[3], get_be16(me->data + 4));
}

static enum omci_result mbpcd_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result;
	dp_sbc_parse(me->cls, req, me->data);
	result = mbpcd_update(ctx, mib, me);
	if (result == OMCI_MR_OK)
		result = omcid_misc_bp_children_create(ctx, mib, me->instance);
	if (result != OMCI_MR_OK) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* its shutdown (mbpcd_shutdown) runs there */
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	if (me->data[3] == 4)
		(void)iphost_filter_add(ctx, mib, get_be16(me->data), me->instance);
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

/* ================================================== 130 IEEE 802.1p mapper service profile ================== */
static const struct me_attr d1pm_attrs[] = {
	{ .number = 1,  .size = 2,  .offset = 0,  .readable = 1, .writable = 1, .name = "TP pointer" },
	{ .number = 2,  .size = 2,  .offset = 2,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 0" },
	{ .number = 3,  .size = 2,  .offset = 4,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 1" },
	{ .number = 4,  .size = 2,  .offset = 6,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 2" },
	{ .number = 5,  .size = 2,  .offset = 8,  .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 3" },
	{ .number = 6,  .size = 2,  .offset = 10, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 4" },
	{ .number = 7,  .size = 2,  .offset = 12, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 5" },
	{ .number = 8,  .size = 2,  .offset = 14, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 6" },
	{ .number = 9,  .size = 2,  .offset = 16, .readable = 1, .writable = 1, .name = "Interwork TP pointer for P-bit priority 7" },
	{ .number = 10, .size = 1,  .offset = 18, .readable = 1, .writable = 1, .name = "Unmarked frame option" },
	{ .number = 11, .size = 24, .offset = 19, .readable = 1, .writable = 1, .name = "DSCP to P-bit mapping" },
	{ .number = 12, .size = 1,  .offset = 43, .readable = 1, .writable = 1, .name = "Default P-bit assumption" },
	{ .number = 13, .size = 1,  .offset = 44, .readable = 1, .writable = 1, .name = "TP type" },
};

static enum omci_result d1pm_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec_mask)
{
	u16 tp_ptr = get_be16(d);
	bool bad;
	(void)me;
	if (d[18] > 1)
		*exec_mask |= 0x0040u;    /* attr 10 */
	if (d[44] > 6)
		*exec_mask |= 0x0008u;    /* attr 13 */
	switch (d[44]) {
	case 0:  bad = tp_ptr != 0xffffu; break;
	case 1:  bad = !mib_me_find(mib, 11, tp_ptr); break;
	case 2:  bad = !mib_me_find(mib, 134, tp_ptr); break;
	case 3:  bad = !mib_me_find(mib, 286, tp_ptr); break;
	case 4:  bad = !mib_me_find(mib, 98, tp_ptr); break;
	case 5:  bad = !mib_me_find(mib, 91, tp_ptr); break;
	case 6:  bad = !mib_me_find(mib, 162, tp_ptr); break;
	default: bad = true; break;
	}
	if (bad)
		*exec_mask |= 0x8008u;
	return OMCI_MR_OK;
}

static void d1pm_walker(struct omci_ctx *ctx, struct mib *mib, u16 me_id)
{
	u16 bridge[8], port[8];
	u32 n = 0;
	for (struct me *p = mib_me_next(mib, 47, NULL); p && n < 8u; p = mib_me_next(mib, 47, p)) {
		if (p->data[3] != 3 || get_be16(p->data + 4) != me_id)
			continue;
		bridge[n] = get_be16(p->data);
		port[n] = p->instance;
		n++;
	}
	for (u32 k = 0; k < n; k++) {
		u32 seen = 0;
		for (struct me *p = mib_me_next(mib, 47, NULL); p && seen < 16u; p = mib_me_next(mib, 47, p)) {
			if (get_be16(p->data) != bridge[k])
				continue;
			seen++;
			switch (p->data[3]) {
			case 1:
				(void)omci_api_mac_bridge_port_config_data_uni(ctx, bridge[k], p->instance,
									       get_be16(p->data + 4));
				break;
			case 3:
				(void)omci_api_mac_bridge_port_config_data_pmapper(ctx, bridge[k], port[k], me_id);
				break;
			case 7:
				(void)omci_api_mac_bridge_port_config_data_xdsl(ctx, bridge[k], p->instance,
										 get_be16(p->data + 4));
				break;
			case 11:
				(void)omci_api_mac_bridge_port_config_data_veip(ctx, bridge[k], p->instance,
										 get_be16(p->data + 4));
				break;
			default:
				break;
			}
		}
	}
}

#define D1PM_OPEN_MAX 16u
static u16 d1pm_open[D1PM_OPEN_MAX];
static u32 d1pm_nopen;

static bool d1pm_resolved(struct omci_ctx *ctx, const u8 *d)
{
	for (u32 i = 0; i < 8; i++) {
		u16 p = (u16)get_be16(d + 2 + 2 * i);
		u32 gpix;
		if (p != 0xffffu && omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, p, &gpix) != OMCI_API_SUCCESS)
			return false;
	}
	return true;
}

static void d1pm_note(u16 id, bool open)
{
	u32 k;
	for (k = 0; k < d1pm_nopen && d1pm_open[k] != id; k++)
		;
	if (open && k == d1pm_nopen && d1pm_nopen < D1PM_OPEN_MAX)
		d1pm_open[d1pm_nopen++] = id;
	else if (!open && k < d1pm_nopen)
		d1pm_open[k] = d1pm_open[--d1pm_nopen];
}

/* does the mapper's GPE row already hold the gpix of every non-null pointer (only then is a re-run of its update a no-op) */
static bool d1pm_row_complete(struct omci_ctx *ctx, const struct me *me)
{
	struct gpe_table_entry e;
	u32 pm = 0;
	if (omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me->instance, &pm) != OMCI_API_SUCCESS ||
	    omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0 || !gte_get(&e, PM_VALID))
		return false;
	for (u32 i = 0; i < 8; i++) {
		u16 p = (u16)get_be16(me->data + 2 + 2 * i);
		u32 gpix;
		if (p == 0xffffu)
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, p, &gpix) != OMCI_API_SUCCESS ||
		    gte_pm_itp_get(&e, i) != (gpix & 0xffu))
			return false;
	}
	return true;
}

u32 omcid_bridge_pmapper_resolve(struct omci_ctx *ctx, struct mib *mib)
{
	u32 n = 0;
	for (u32 k = d1pm_nopen; k-- > 0;) {
		struct me *me = mib_me_find(mib, 130, d1pm_open[k]);
		if (!me) {
			d1pm_note(d1pm_open[k], false);
			continue;
		}
		if (!d1pm_resolved(ctx, me->data))
			continue;
		if (d1pm_row_complete(ctx, me)) {   /* another path filled the row meanwhile: nothing to re-run */
			d1pm_note(d1pm_open[k], false);
			continue;
		}
		(void)omcid_me_refresh(ctx, mib, me);   /* its update: the mapper row with every GEM, the bridge ports re-wired */
		n++;
	}
	return n;
}

static enum omci_result d1pm_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const u8 *d = me->data;
	u16 gem[8];
	d1pm_note(me->instance, !d1pm_resolved(ctx, d));
	for (u32 i = 0; i < 8; i++)
		gem[i] = get_be16(d + 2 + 2 * i);
	if (omci_api_8021p_mapper_service_profile_update(ctx, me->instance, get_be16(d), gem, d[18], d + 19, d[43],
							 d[44]) != 0)
		return OMCI_MR_PROC_ERR;
	d1pm_walker(ctx, mib, me->instance);
	return OMCI_MR_OK;
}

static void d1pm_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_8021p_mapper_service_profile_destroy(ctx, me->instance, 0, me->data[44]);
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_msbp = {
	.class_id = 45, .name = "MAC bridge service profile",
	.attrs = msbp_attrs, .nattr = (u8)ARRAY_LEN(msbp_attrs), .data_size = 17,
	.sbc_mask = 0xFFC0,   /* set-by-create attrs 1-10 (DATA: model prop 'S' on every attribute) */
	.update = msbp_update,
	.shutdown_ex = msbp_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = msbp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_mbcd = {
	.class_id = 46, .name = "MAC bridge configuration data",
	.attrs = mbcd_attrs, .nattr = (u8)ARRAY_LEN(mbcd_attrs), .data_size = 27,
	.sbc_mask = 0,        /* ONU-created by ME 45 (the vendor's class has Set + Get only) */
	.update = NULL,
	.data_read = mbcd_data_read,
	.actions = {
		[OMCI_ACT_SET] = dp_set,       /* every attribute read-only -> ATTR_FAILED, as the generic set */
		[OMCI_ACT_GET] = omcid_me_getters_get,
	},
};

static const struct me_class me_mbpcd = {
	.class_id = 47, .name = "MAC bridge port configuration data",
	.attrs = mbpcd_attrs, .nattr = (u8)ARRAY_LEN(mbpcd_attrs), .data_size = 24,
	.sbc_mask = 0xFF88,   /* set-by-create attrs 1-9, 13 (DATA: model prop 'S') */
	.update = mbpcd_update,
	.shutdown_ex = mbpcd_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = mbpcd_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_d1pm = {
	.class_id = 130, .name = "IEEE 802.1p mapper service profile",
	.attrs = d1pm_attrs, .nattr = (u8)ARRAY_LEN(d1pm_attrs), .data_size = 45,
	.sbc_mask = 0xFFD8,   /* set-by-create attrs 1-10, 12, 13 (DATA: model prop 'S'; attr 11 DSCP map is RW only) */
	.validate = d1pm_validate,
	.update = d1pm_update,
	.shutdown_ex = d1pm_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class *const bridge_classes[] = { &me_msbp, &me_mbcd, &me_mbpcd, &me_d1pm };

/* registered, not auto-instantiated (ME 46 is created by ME 45); its state lives in ctx->api (the base group's hook) */
static void bridge_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	d1pm_nopen = 0;
}

static const struct omcid_group bridge_group = { "bridge", bridge_classes, (u32)ARRAY_LEN(bridge_classes), NULL, 0,
						 bridge_reset };
OMCID_GROUP(bridge_group);
