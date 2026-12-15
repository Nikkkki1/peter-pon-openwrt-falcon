/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_place.h"
#include "omcid_overlay.h"
#include "omcid_qos.h"   /* the QoS group's TD records + meter calls the bridge-port meter legs use */
#include "omcid_uni.h"   /* the UNI group's LAN-port table helpers + the tp 4/7/11 legs */
#include "omcid_mcast.h" /* map 22 (multicast GEM IWTP -> CTP) for the TP type 6 leg */
#include "omcid_misc.h"
#include "base/base.h"
#include <string.h>

/* ================================================================================================ the mapper == */
static struct omci_map *map_of(struct omci_ctx *ctx, enum omci_map_type t)
{
	if (!ctx || (u32)t >= OMCI_MAP_TYPES)
		return NULL;
	return &ctx->api.map[t];
}

static u32 map_max_idx(const struct omci_ctx *ctx, enum omci_map_type t)
{
	switch (t) {
	case OMCI_MAP_MACBRIDGE:     return OMCID_GPE_MAX_BRIDGES - 1u;
	case OMCI_MAP_MACBRIDGEPORT: return ctx->run.cap[OMCID_CAP_MAX_BRIDGE_PORT] - 1u;
	case OMCI_MAP_DOT1PMAPPER:   return OMCID_GPE_PMAPPER_TABLE_SIZE - 1u;
	case OMCI_MAP_TRAFFDESCR:    return 0x20u;
	default:                     return 0xffffu;
	}
}

static int map_find_id(const struct omci_map *m, u32 id)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->id[i] == id)
			return (int)i;
	return -1;
}

static int map_find_idx(const struct omci_map *m, u32 idx)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] == idx)
			return (int)i;
	return -1;
}

static int map_add(struct omci_map *m, u32 id, u32 idx)
{
	if (m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

static void map_drop(struct omci_map *m, u32 pos)
{
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
}

int omci_map_index_get(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;   /* DATA: 4.5.0 index_get "is not found" -> OMCI_API_NOT_FOUND */
	*idx = m->idx[pos];
	return OMCI_API_SUCCESS;
}

int omci_map_id_get(struct omci_ctx *ctx, enum omci_map_type t, u32 *id, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_idx(m, idx);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*id = m->id[pos];
	return OMCI_API_SUCCESS;
}

/* DATA (4.5.0 id_map + free_key_find): an id already mapped is an error; the index is the LOWEST free one. */
int omci_map_id_map(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx)
{
	struct omci_map *m = map_of(ctx, t);
	u32 max;
	if (!m || map_find_id(m, id) >= 0)
		return OMCI_API_ERROR;
	max = map_max_idx(ctx, t);
	for (u32 v = 0; v <= max; v++)
		if (map_find_idx(m, v) < 0) {
			if (map_add(m, id, v) != OMCI_API_SUCCESS)
				return OMCI_API_ERROR;
			*idx = v;
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_ERROR;           /* no free index (4.5.0 "No free key") */
}

/* DATA (4.5.0 explicit_map): both keys must be free and the index in range. */
int omci_map_explicit(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	if (!m || idx > map_max_idx(ctx, t) || map_find_id(m, id) >= 0 || map_find_idx(m, idx) >= 0)
		return OMCI_API_ERROR;
	return map_add(m, id, idx);
}

int omci_map_id_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 id)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	map_drop(m, (u32)pos);
	return OMCI_API_SUCCESS;
}

int omci_map_index_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 idx)
{
	struct omci_map *m = map_of(ctx, t);
	int pos;
	if (!m)
		return OMCI_API_ERROR;
	pos = map_find_idx(m, idx);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	map_drop(m, (u32)pos);
	return OMCI_API_SUCCESS;
}

void omci_api_mapper_reset(struct omci_ctx *ctx)
{
	if (ctx)
		memset(&ctx->api, 0, sizeof ctx->api);
}

/* ===================================================================================== generic table access == */
static u32 table_xlen(u32 size)
{
	return size <= (u32)sizeof(struct gpe_table_entry) - 16u ? 16u + size : (u32)sizeof(struct gpe_table_entry);
}

int omci_api_table_read(struct omci_ctx *ctx, u32 id, u32 idx, u32 size, struct gpe_table_entry *e)
{
	memset(e, 0, sizeof *e);
	e->id = id;
	e->instance = id >= OMCID_GPE_PE_TABLE_MIN ? 1u : 0u;
	e->index = idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_GET, e, table_xlen(size));
}

int omci_api_table_write(struct omci_ctx *ctx, u32 size, struct gpe_table_entry *e)
{
	e->instance = e->id >= OMCID_GPE_PE_TABLE_MIN ? 0x3Fu : 0u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_SET, e, table_xlen(size));
}

/* ============================================================ the well-known multicast forwarding entries == */

#define OMCID_IOC_GPE_SHORT_FWD_DELETE          0x80540511u
#define OMCID_IOC_GPE_LONG_FWD_DELETE           0x8030050eu
#define OMCID_IOC_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY 0x801c052eu
#define OMCID_IOC_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY  0x80240538u
#define OMCID_SZ_SHORT_FWD_DELETE   32u
#define OMCID_SZ_LONG_FWD_DELETE    48u
#define OMCID_SZ_IPV4_MC_PORT_MOD   28u
#define OMCID_SZ_IPV6_MC_PORT_MOD   36u

struct gpe_ipv4_mc_port_modify {
	u32 dir;
	u32 bridge_index;
	u32 port_map_index;
	u32 port_add;
	u32 fid;
	u32 igmp;
	u8  ip[4];
};
struct gpe_ipv6_mc_port_modify {
	u32 dir;
	u32 bridge_index;
	u32 port_map_index;
	u32 fid;
	u32 igmp;
	u8  ip[16];
};

static const u8 wk_ipv4[16][5] = {
	{ 0xe0, 0x00, 0x00, 0x01, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x02, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x16, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x16, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x04, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x04, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x05, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x05, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x06, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x06, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x09, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x09, 0x02 },
	{ 0xe0, 0x00, 0x00, 0x0d, 0x01 },
	{ 0xe0, 0x00, 0x00, 0x0d, 0x02 },
	{ 0xe0, 0x00, 0x01, 0x01, 0x01 },
	{ 0xe0, 0x00, 0x01, 0x01, 0x02 },
};
static const u8 wk_ipv6[12][18] = {
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x02, 0x00 },
	{ 0xff, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x16, 0x01, 0x00 },
};
static const u8 wk_mac[6][6] = {
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 },
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x03 },
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e },
	{ 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 },
	{ 0x09, 0x00, 0x1b, 0xff, 0xff, 0xff },
	{ 0x09, 0x00, 0x4e, 0x00, 0x00, 0x02 },
};

static int wk_mac_delete(struct omci_ctx *ctx, u32 bridge_idx, const u8 mac[6])
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.data[0] = (u32)mac[2] << 24 | (u32)mac[3] << 16 | (u32)mac[4] << 8 | mac[5];
	e.data[1] = (bridge_idx & 7u) << 24 | (u32)mac[0] << 8 | mac[1];
	e.data[2] = 0x00200081u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_DELETE, &e, OMCID_SZ_SHORT_FWD_DELETE);
}

static void wk_entries_delete(struct omci_ctx *ctx, u32 bridge_idx)
{
	struct gpe_table_entry e;
	for (u32 i = 0; i < 16u; i++) {
		memset(&e, 0, sizeof e);
		e.data[0] = (u32)wk_ipv4[i][0] << 24 | (u32)wk_ipv4[i][1] << 16 | (u32)wk_ipv4[i][2] << 8 | wk_ipv4[i][3];
		e.data[1] = ((bridge_idx & 7u) | 0x40u) << 24;
		e.data[2] = 0x81u;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_DELETE, &e, OMCID_SZ_SHORT_FWD_DELETE);
	}
	for (u32 i = 0; i < 12u; i++) {
		memset(&e, 0, sizeof e);
		e.instance = bridge_idx & 0xffu;
		memcpy(&e.data[4], wk_ipv6[i], 16);
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_LONG_FWD_DELETE, &e, OMCID_SZ_LONG_FWD_DELETE);
	}
	for (u32 i = 0; i < 6u; i++)
		(void)wk_mac_delete(ctx, bridge_idx & 0xffu, wk_mac[i]);
}

static int wk_ipv4_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, u32 dir,
			       const u8 ip[4])
{
	struct gpe_ipv4_mc_port_modify m;
	memset(&m, 0, sizeof m);
	m.dir = dir & 0xffu;
	m.bridge_index = bridge_idx & 0xffu;
	m.port_map_index = slot & 0xffu;
	m.port_add = port_add & 0xffu;
	m.fid = 0;
	m.igmp = igmp & 0xffu;
	memcpy(m.ip, ip, 4);
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY, &m, OMCID_SZ_IPV4_MC_PORT_MOD);
}

static void wk_entries_add(struct omci_ctx *ctx, u32 bridge_idx, u32 slot)
{
	struct gpe_ipv6_mc_port_modify m6;
	for (u32 i = 0; i < 16u; i++)
		(void)wk_ipv4_port_modify(ctx, bridge_idx, slot, 1, 0, wk_ipv4[i][4], wk_ipv4[i]);
	for (u32 i = 0; i < 12u; i++) {
		memset(&m6, 0, sizeof m6);
		m6.dir = wk_ipv6[i][16];
		m6.bridge_index = bridge_idx & 0xffu;
		m6.port_map_index = slot;
		m6.fid = 0;
		m6.igmp = 0;
		memcpy(m6.ip, wk_ipv6[i], 16);
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY, &m6, OMCID_SZ_IPV6_MC_PORT_MOD);
	}
	for (u32 i = 0; i < 6u; i++)
		(void)omci_api_mac_mc_port_modify(ctx, bridge_idx, slot, 1, 0, wk_mac[i]);
}

/* ============================================================================= bridge table (PE 76) helpers == */
static int bridge_init(struct omci_ctx *ctx, u32 bridge_idx, bool internal)
{
	struct gpe_table_entry e;
	int ret;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BR_FLOODING_EN, 0);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++)
		gte_bridge_egress_set(&e, i, internal ? i : 127u);
	ret = omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	wk_entries_delete(ctx, bridge_idx);
	return ret;
}

static int bridge_get(struct omci_ctx *ctx, u32 bridge_idx, u8 port[OMCID_BRIDGE_FLOOD_SLOTS])
{
	struct gpe_table_entry e;
	u32 en;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		port[i] = (u8)gte_bridge_egress_get(&e, i);
		if (en & (1u << i))
			port[i] |= 0x80u;
	}
	return OMCI_API_SUCCESS;
}

static int bridge_flooding_modify(struct omci_ctx *ctx, bool is_uni, u8 lan_port, u32 bridge_idx, u32 bp_idx)
{
	struct gpe_table_entry e;
	u32 s, last, en;
	int empty = -1, ret;
	if (is_uni && lan_port >= OMCID_GPE_MAX_UNI)
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	s = is_uni ? lan_port : OMCID_GPE_MAX_UNI;
	last = is_uni ? lan_port : OMCID_BRIDGE_FLOOD_SLOTS - 1u;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = s; i <= last; i++) {
		if (en & (1u << i)) {
			if (gte_bridge_egress_get(&e, i) == bp_idx)
				return OMCI_API_SUCCESS;
			continue;
		}
		empty = (int)i;
		break;
	}
	if (empty < 0)
		return OMCI_API_ERROR;
	gte_bridge_egress_set(&e, (u32)empty, bp_idx & 0xffu);
	gte_set(&e, BR_FLOODING_EN, en | (1u << empty));
	ret = omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	wk_entries_add(ctx, bridge_idx, (u32)empty);
	return ret;
}

static void lan_slot_take(struct omci_ctx *ctx, u8 lan, u32 bridge_idx)
{
	for (u32 b = 0; b < OMCID_GPE_MAX_BRIDGES; b++) {
		struct gpe_table_entry e;
		u32 en;
		if (b == bridge_idx || omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, b, OMCID_GPE_SZ_BRIDGE, &e) != 0)
			continue;
		en = gte_get(&e, BR_FLOODING_EN);
		if (!(en & (1u << lan)))
			continue;
		gte_bridge_egress_set(&e, lan, 127u);
		gte_set(&e, BR_FLOODING_EN, en & ~(1u << lan));
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE, &e);
	}
}

/* ======================================================================== bridge-port table (PE 65) helpers == */
static int bp_read(struct omci_ctx *ctx, u32 bp_idx, struct gpe_table_entry *e)
{
	return omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp_idx, OMCID_GPE_SZ_BRIDGE_PORT, e) != 0
		? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

static void bp_update_owned(struct gpe_table_entry *e)
{
	gte_set(e, BP_TP_TYPE, 0);              /* the TP-type helpers */
	gte_set(e, BP_TP_POINTER, 0);
	gte_set(e, BP_METER_ID_EGRESS, 0);      /* bp_meter_add, both directions */
	gte_set(e, BP_METER_EGRESS_EN, 0);
	gte_set(e, BP_METER_ID_INGRESS, 0);
	gte_set(e, BP_METER_INGRESS_EN, 0);
	gte_set(e, BP_INGRESS_COLOR, 0);        /* the UNI-like and p-mapper helpers */
	gte_set(e, BP_LEARNING_EN, 0);          /* the four calls after the switch */
	gte_set(e, BP_LOCAL_SWITCHING, 0);
	gte_set(e, BP_UUC_FLOOD_DIS, 0);
	gte_set(e, BP_UMC_FLOOD_DIS, 0);
	gte_set(e, BP_UMC_FLOOD_DIS_IPV6, 0);
}

static int bridge_port_add(struct omci_ctx *ctx, u32 bp_idx, u32 bridge_idx, const struct gpe_table_entry *keep)
{
	struct gpe_table_entry e;
	if (keep) {
		e = *keep;
		bp_update_owned(&e);
	} else {
		memset(&e, 0, sizeof e);
	}
	e.id = OMCID_GPE_TBL_BRIDGE_PORT;
	e.index = bp_idx;
	gte_set(&e, BP_VALID, 1);
	gte_set(&e, BP_BRIDGE_INDEX, bridge_idx);
	gte_set(&e, BP_FORWARDING_METHOD, 0);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0 ? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

static int bridge_port_delete(struct omci_ctx *ctx, u32 bp_idx)
{
	struct gpe_table_entry e;
	memset(&e, 0, sizeof e);
	e.id = OMCID_GPE_TBL_BRIDGE_PORT;
	e.index = bp_idx;
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0 ? OMCI_API_ERROR : OMCI_API_SUCCESS;
}

static int bp_learning_limitation_modify(struct omci_ctx *ctx, u32 bp_idx, u8 learning_ind, u8 depth)
{
	struct gpe_table_entry e;
	u32 limit = learning_ind ? (depth ? depth : 0x3ffu) : 0x3ffu;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LEARNING_LIMIT, bp_idx, OMCID_GPE_SZ_LEARNING_LIMIT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LL_LEARNING_LIMIT, limit);
	if (omci_api_table_write(ctx, OMCID_GPE_SZ_LEARNING_LIMIT, &e) != 0)
		return OMCI_API_ERROR;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_LEARNING_EN, learning_ind);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_local_switching_modify(struct omci_ctx *ctx, u32 bp_idx, u8 port_bridging_ind)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_LOCAL_SWITCHING, port_bridging_ind);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_uuc_mac_flood_modify(struct omci_ctx *ctx, u32 bp_idx, u8 unknown_mac_discard)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_UUC_FLOOD_DIS, unknown_mac_discard ? 1u : 0u);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_umc_mac_flood_modify(struct omci_ctx *ctx, u32 bp_idx, u8 flag1, u8 flag2)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_UMC_FLOOD_DIS, flag1 ? 1u : 0u);
	gte_set(&e, BP_UMC_FLOOD_DIS_IPV6, flag2 ? 1u : 0u);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_tp_modify(struct omci_ctx *ctx, u32 bp_idx, u32 tp_type, u32 tp_pointer)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_TP_TYPE, tp_type);
	gte_set(&e, BP_TP_POINTER, tp_pointer);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_ingress_color_marking_modify(struct omci_ctx *ctx, u32 bp_idx, u8 color_marking)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, BP_INGRESS_COLOR, color_marking);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_meter_set(struct omci_ctx *ctx, u32 bp_idx, bool ingress, u8 idx, u8 enable)
{
	struct gpe_table_entry e;
	if (bp_read(ctx, bp_idx, &e) != 0)
		return OMCI_API_ERROR;
	if (ingress) {
		gte_set(&e, BP_METER_ID_INGRESS, idx);
		gte_set(&e, BP_METER_INGRESS_EN, enable);
	} else {
		gte_set(&e, BP_METER_ID_EGRESS, idx);
		gte_set(&e, BP_METER_EGRESS_EN, enable);
	}
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_meter_delete(struct omci_ctx *ctx, u32 bp_idx, u16 me_id, bool ingress)
{
	u32 meter;
	enum omci_map_type t = ingress ? OMCI_MAP_BP_INGRESS_METER : OMCI_MAP_BP_EGRESS_METER;
	int rc = bp_meter_set(ctx, bp_idx, ingress, 0, 0);
	if (rc != 0)
		return rc;
	rc = omci_map_index_get(ctx, t, me_id, &meter);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)omci_api_traffic_descriptor_meter_detach(ctx, (u8)meter);
	(void)omci_api_meter_delete(ctx, (u8)meter);
	(void)omci_map_id_remove(ctx, t, me_id);
	return OMCI_API_SUCCESS;
}

static int bp_meter_add(struct omci_ctx *ctx, u32 bp_idx, u16 me_id, u16 td_ptr, bool ingress)
{
	u32 td, meter = 0;
	struct omci_qos_td rec;
	int rc = omci_map_index_get(ctx, OMCI_MAP_TRAFFDESCR, td_ptr, &td);
	if (rc != OMCI_API_SUCCESS) {
		(void)bp_meter_delete(ctx, bp_idx, me_id, ingress);
		return rc;
	}
	rc = omci_api_traffic_descriptor_get(ctx, td, &rec);
	if (rc != 0)
		return rc;
	rc = omci_api_bridge_port_meter_attach(ctx, td, me_id, ingress, &meter);
	if (rc != 0)
		return rc;
	rc = bp_meter_set(ctx, bp_idx, ingress, (u8)(meter & 0xffu), 1);
	if (rc != 0)
		return rc;
	return omci_api_meter_set(ctx, (u16)meter, &rec);
}

/* ========================================================================== GEM-port table (COP) helpers ===== */
static int gem_port_interworking_modify(struct omci_ctx *ctx, u32 gpix, u32 iwo, u8 gem_port_type, u8 port_index)
{
	struct gpe_table_entry e;
	if (!(iwo == 1 || iwo == 5 || iwo == 6))
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INTERWORKING_OPT, iwo);
	gte_set(&e, DSG_GEM_PORT_TYPE, gem_port_type);
	if (iwo == 1) {
		gte_dsg_bp_set(&e, 0, port_index);
		gte_set(&e, DSG_MAX_BRIDGE_INDEX, 0);
	} else if (iwo == 5) {
		gte_set(&e, DSG_LAN_PORT_INDEX, port_index);
	} else {
		bool add = true;
		u32 max = 0;
		if (gte_get(&e, DSG_VALID)) {
			u32 n = gte_get(&e, DSG_MAX_BRIDGE_INDEX) + 1u;
			for (u32 i = 0; i < n; i++)
				if (gte_dsg_bp_get(&e, i) == port_index) {
					add = false;
					break;
				}
			max = n;   /* the max_bridge_index after the append (3-bit field: 8 wraps to 0, see above) */
		}
		if (add) {
			gte_set(&e, DSG_MAX_BRIDGE_INDEX, max);
			gte_dsg_bp_set(&e, gte_get(&e, DSG_MAX_BRIDGE_INDEX), port_index);
		}
	}
	gte_set(&e, DSG_VALID, 1);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e) == 0 ? OMCI_API_SUCCESS : OMCI_API_ERROR;
}

static int gem_port_us_info_get(struct omci_ctx *ctx, u32 gpix, u8 *valid)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*valid = (u8)gte_get(&e, USG_VALID);
	return OMCI_API_SUCCESS;
}

static int gem_port_ds_ingress_color_marking_modify(struct omci_ctx *ctx, u32 gpix, u8 cm)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_INGRESS_COLOR, cm);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

static int gem_port_us_queue_marking_mode_modify(struct omci_ctx *ctx, u32 gpix, u8 mode)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, USG_QUEUE_MARKING, mode);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

static int color_marking_get(struct omci_ctx *ctx, u8 dir, u8 lan, u8 *cm)
{
	if (!ctx || lan >= OMCID_GPE_MAX_UNI)
		return -3;
	if (dir == 1)
		*cm = ctx->api.color_marking_us[lan];
	else if (dir == 2)
		*cm = ctx->api.color_marking_ds[lan];
	else
		return -3;
	return OMCI_API_SUCCESS;
}

/* =================================================================================== per-bridge data (ctx) == */
static int mac_bridge_data_set(struct omci_ctx *ctx, u32 bridge_idx, u8 learning_ind, u8 port_bridging_ind,
			       u8 unknown_mac_discard, u8 mac_learning_depth)
{
	struct omci_bridge_data *b;
	u8 port[OMCID_BRIDGE_FLOOD_SLOTS];
	if (!ctx || bridge_idx >= OMCID_GPE_MAX_BRIDGES)
		return OMCI_API_ERROR;
	b = &ctx->api.bridge[bridge_idx];
	b->learning_ind = learning_ind;
	b->port_bridging_ind = port_bridging_ind;
	b->unknown_mac_discard = unknown_mac_discard;
	b->mac_learning_depth = mac_learning_depth;
	b->valid = 1;
	if (bridge_get(ctx, bridge_idx, port) != 0)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		u32 bp;
		if (!(port[i] & 0x80u))
			continue;
		bp = port[i] & 0x7fu;
		(void)bp_learning_limitation_modify(ctx, bp, learning_ind, mac_learning_depth);
		(void)bp_local_switching_modify(ctx, bp, port_bridging_ind);
		(void)bp_uuc_mac_flood_modify(ctx, bp, unknown_mac_discard);
	}
	return OMCI_API_SUCCESS;
}

static int mac_bridge_data_get(struct omci_ctx *ctx, u32 bridge_idx, u8 *learning_ind, u8 *port_bridging_ind,
			       u8 *unknown_mac_discard, u8 *mac_learning_depth)
{
	const struct omci_bridge_data *b;
	if (!ctx || bridge_idx >= OMCID_GPE_MAX_BRIDGES || !ctx->api.bridge[bridge_idx].valid)
		return OMCI_API_ERROR;
	b = &ctx->api.bridge[bridge_idx];
	*learning_ind = b->learning_ind;
	*port_bridging_ind = b->port_bridging_ind;
	*unknown_mac_discard = b->unknown_mac_discard;
	*mac_learning_depth = b->mac_learning_depth;
	return OMCI_API_SUCCESS;
}

static int mac_bridge_data_clear(struct omci_ctx *ctx, u32 bridge_idx)
{
	if (!ctx || bridge_idx >= OMCID_GPE_MAX_BRIDGES)
		return OMCI_API_ERROR;
	ctx->api.bridge[bridge_idx].direction = 0;
	ctx->api.bridge[bridge_idx].valid = 0;
	return OMCI_API_SUCCESS;
}

static void mac_bridge_direction_set(struct omci_ctx *ctx, u32 bridge_idx, u8 dir)
{
	if (ctx && bridge_idx < OMCID_GPE_MAX_BRIDGES)
		ctx->api.bridge[bridge_idx].direction |= dir;
}

void omci_api_mac_bridge_direction_set(struct omci_ctx *ctx, u32 bridge_idx, u8 dir)
{
	mac_bridge_direction_set(ctx, bridge_idx, dir);
}

static int bridge_idx_get(struct omci_ctx *ctx, u16 bridge_me_id, u32 *bridge_idx)
{
	return omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id, bridge_idx) == OMCI_API_SUCCESS
		? OMCI_API_SUCCESS : OMCI_API_ERROR;
}

/* ================================================================ MAC bridge service profile (45) — api ====== */
int omci_api_mac_bridge_service_profile_init(struct omci_ctx *ctx, u16 me_id)
{
	u32 bridge_idx = 0;
	bool internal = me_id == 0x8000u;
	int rc;
	if (internal) {
		bridge_idx = 7u;
		rc = omci_map_explicit(ctx, OMCI_MAP_MACBRIDGE, 0x8000u, 7u);
	} else {
		rc = omci_map_id_map(ctx, OMCI_MAP_MACBRIDGE, me_id, &bridge_idx);
	}
	if (rc != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	(void)bridge_init(ctx, bridge_idx, internal);
	return OMCI_API_SUCCESS;
}

int omci_api_mac_bridge_service_profile_update(struct omci_ctx *ctx, u16 me_id, u8 learning_ind, u8 port_bridging_ind,
					       u8 unknown_mac_discard, u8 mac_learning_depth, u32 mac_aging_time)
{
	u32 bridge_idx = 0;
	u32 aging;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = mac_bridge_data_set(ctx, bridge_idx, learning_ind, port_bridging_ind, unknown_mac_discard,
				 mac_learning_depth);
	if (rc != 0)
		return rc;
	aging = mac_aging_time ? mac_aging_time : 300u;   /* struct sce_aging_time { u32 aging_time; } (DWARF 4 B) */
	return omci_api_issue(ctx, OMCID_IOC_GPE_AGING_TIME_SET, &aging, (u32)sizeof aging);
}

int omci_api_mac_bridge_service_profile_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 bridge_idx = 0;
	int rc;
	if (bridge_idx_get(ctx, me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = mac_bridge_data_clear(ctx, bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return omci_map_id_remove(ctx, OMCI_MAP_MACBRIDGE, me_id);
}

int omci_api_refresh_mbp_mac_learning_depth(struct omci_ctx *ctx, const struct omci_mbp_list *l)
{
	u32 bridge_idx = 0;
	u8 li, pb, umd, depth;
	u8 gp_valid = 1;
	if (bridge_idx_get(ctx, l->bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (mac_bridge_data_get(ctx, bridge_idx, &li, &pb, &umd, &depth) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (!li)
		return OMCI_API_SUCCESS;
	for (u32 i = 0; i < l->count && i < OMCID_MBP_REFRESH_PORTS; i++) {
		const struct omci_mbp_port *p = &l->port[i];
		u32 bp = 0, gpix = 0;
		u8 learning;
		if (!p->mac_learning_depth)
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, p->me_id, &bp) != OMCI_API_SUCCESS)
			continue;
		if (p->tp_type == 5) {
			if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, p->tp_ptr, &gpix) != OMCI_API_SUCCESS)
				continue;
			(void)gem_port_us_info_get(ctx, gpix & 0xffffu, &gp_valid);
			learning = gp_valid;
		} else {
			learning = p->tp_type != 6 ? 1u : 0u;
		}
		(void)bp_learning_limitation_modify(ctx, bp & 0xffffu, learning, p->mac_learning_depth);
	}
	return OMCI_API_SUCCESS;
}

/* ================================================================== MAC bridge configuration data (46) ===== */
int omci_api_bridge_port_count_get(struct omci_ctx *ctx, u16 bridge_me_id, u8 *count)
{
	u32 bridge_idx = 0, k = 0;
	struct gpe_table_entry e;
	if (bridge_idx_get(ctx, bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 128u; i++) {
		if (bp_read(ctx, i, &e) != 0)
			continue;
		if (!gte_get(&e, BP_VALID))
			continue;
		if (gte_get(&e, BP_BRIDGE_INDEX) == bridge_idx)
			k++;
	}
	*count = (u8)k;
	return OMCI_API_SUCCESS;
}

/* ========================================================= MAC bridge port configuration data (47) — api ==== */
static int bp_idx_get_or_map(struct omci_ctx *ctx, u16 me_id, u32 *bp_idx)
{
	int rc = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, bp_idx);
	if (rc != OMCI_API_NOT_FOUND)
		return rc;
	if (me_id == 0x081Fu) {
		*bp_idx = 31u;
		return omci_map_explicit(ctx, OMCI_MAP_MACBRIDGEPORT, 0x081Fu, 31u);
	}
	return omci_map_id_map(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, bp_idx);
}

static int bp_uni_core(struct omci_ctx *ctx, u32 bridge_idx, u32 bp, u32 lan, u32 base_queue, u16 bp_me_id)
{
	u8 cm_us = 0, cm_ds = 0;
	u8 dir = bridge_idx < OMCID_GPE_MAX_BRIDGES ? ctx->api.bridge[bridge_idx].direction : 0;
	bool owner = omcid_place_lan_owner(ctx, bp_me_id);
	if (dir == 3 && owner)
		(void)omci_api_lan_port_interworking_modify(ctx, (u16)lan, (u8)base_queue, 0, (u8)bp);
	(void)bp_tp_modify(ctx, bp & 0xffffu, 0, lan & 0xffffu);
	if (owner) {
		if (lan < OMCID_GPE_MAX_UNI)
			lan_slot_take(ctx, (u8)lan, bridge_idx);
		(void)bridge_flooding_modify(ctx, true, (u8)lan, bridge_idx & 0xffffu, bp);
	}
	if (color_marking_get(ctx, 1, (u8)lan, &cm_us) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;   /* "US Color Marking get failed, lport=0x%02X, ret=%d" */
	if (color_marking_get(ctx, 2, (u8)lan, &cm_ds) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;   /* "DS Color Marking get failed ..." */
	if (owner) {
		(void)omci_api_lan_port_queue_marking_modify(ctx, (u16)lan, cm_ds);
		omcid_place_lan_bound(ctx, bp_me_id);   /* the compile re-runs the port it names when another holds the LAN */
	}
	(void)bp_ingress_color_marking_modify(ctx, bp, cm_us);
	return OMCI_API_SUCCESS;
}

int omci_api_mac_bridge_port_config_data_uni(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id, u16 tp_ptr)
{
	u32 lan = 0, bridge_idx = 0, bp = 0;
	int rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, tp_ptr, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return bp_uni_core(ctx, bridge_idx, bp, lan, (lan + 16u) << 3, bp_me_id);
}

int omci_api_mac_bridge_port_config_data_xdsl(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id, u16 tp_ptr)
{
	u32 lan = 0, bridge_idx = 0, bp = 0;
	int rc = omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, tp_ptr, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return bp_uni_core(ctx, bridge_idx, bp, lan, (lan + 16u) << 3, bp_me_id);
}

int omci_api_mac_bridge_port_config_data_veip(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id, u16 tp_ptr)
{
	u32 lan = 0, bridge_idx = 0, bp = 0;
	int rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, tp_ptr, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)bp_uni_core(ctx, bridge_idx, bp, lan, (lan + 16u) << 3, bp_me_id);
	return rc;
}

int omci_api_mac_bridge_port_config_data_ip_host(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id)
{
	u32 bridge_idx = 0, bp = 0;
	int rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bp_idx_get_or_map(ctx, bp_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	(void)bp_tp_modify(ctx, bp & 0xffffu, 0, 4);
	(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx & 0xffffu, bp & 0xffffu);
	if (bridge_idx >= OMCID_GPE_MAX_BRIDGES || ctx->api.bridge[bridge_idx].direction != 3)
		return OMCI_API_SUCCESS;
	(void)omci_api_lan_port_interworking_modify(ctx, 4, 160, 0, (u8)bp);
	(void)omci_api_lan_port_valid_set(ctx, 4, 1);
	(void)omci_api_lan_port_dot1x_state_set(ctx, 4, 0);
	return OMCI_API_SUCCESS;
}

int omci_api_mac_bridge_port_config_data_pmapper(struct omci_ctx *ctx, u16 bridge_me_id, u16 bridge_port_me_id,
						 u16 pmapper_me_id)
{
	u32 bp = 0, pm = 0, bridge_idx = 0, uni = 0, gpix[8];
	u8 lan, cm_us = 0, cm_ds = 0;
	struct gpe_table_entry e;
	int rc;
	rc = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bridge_port_me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, pmapper_me_id, &pm);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = bridge_idx_get(ctx, bridge_me_id, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	for (lan = 0; lan < OMCID_GPE_MAX_UNI; lan++) {
		rc = omci_map_id_get(ctx, OMCI_MAP_PPTPETHUNI, &uni, lan);
		if (rc == OMCI_API_SUCCESS)
			break;
	}
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (color_marking_get(ctx, 1, lan, &cm_us) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (color_marking_get(ctx, 2, lan, &cm_ds) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	(void)bp_tp_modify(ctx, bp, 2, pm);
	(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx, bp);
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) == 0 &&
	    gte_get(&e, PM_VALID)) {
		for (u32 i = 0; i < 8; i++)
			gpix[i] = gte_pm_itp_get(&e, i);
		for (u32 i = 0; i < 8; i++) {
			if (gpix[i] == 255u)
				continue;
			(void)gem_port_interworking_modify(ctx, gpix[i] & 0xffffu, 6, 0, (u8)bp);
			(void)gem_port_ds_ingress_color_marking_modify(ctx, gpix[i], 3);
			(void)gem_port_us_queue_marking_mode_modify(ctx, gpix[i], cm_us);
		}
	}
	(void)bp_ingress_color_marking_modify(ctx, bp, cm_ds);
	return OMCI_API_SUCCESS;
}

int omci_api_mac_bridge_port_config_data_update(struct omci_ctx *ctx, u16 me_id, u16 bridge_id_ptr, u8 port_num,
						u8 tp_type, u16 tp_ptr, u16 outbound_td_ptr, u16 inbound_td_ptr,
						u8 mac_learning_depth, u8 mcc_ipv4_enabled, u8 mcc_ipv6_enabled)
{
	u32 bridge_idx = 0, bp = 0, gpix = 0;
	u8 gp_valid = 1, no_learning = 0, umc1 = 0, umc2 = 0;
	u8 li = 0, pb = 0, umd = 0, depth = 0;
	struct gpe_table_entry old;
	bool keep, existed;
	int rc;
	(void)port_num;
	rc = bridge_idx_get(ctx, bridge_id_ptr, &bridge_idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	existed = omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) == OMCI_API_SUCCESS;
	rc = bp_idx_get_or_map(ctx, me_id, &bp);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	keep = existed && bp_read(ctx, bp, &old) == OMCI_API_SUCCESS && gte_get(&old, BP_VALID);
	(void)bridge_port_add(ctx, bp, bridge_idx, keep ? &old : NULL);
	(void)bp_meter_add(ctx, bp, me_id, inbound_td_ptr, true);
	(void)bp_meter_add(ctx, bp, me_id, outbound_td_ptr, false);
	switch (tp_type) {
	case 1:     /* PPTP Ethernet UNI */
		(void)omci_api_mac_bridge_port_config_data_uni(ctx, bridge_id_ptr, me_id, tp_ptr);
		break;
	case 3:     /* IEEE 802.1p mapper service profile */
		(void)omci_api_mac_bridge_port_config_data_pmapper(ctx, bridge_id_ptr, me_id, tp_ptr);
		mac_bridge_direction_set(ctx, bridge_idx, 3);
		break;
	case 4:
		(void)omci_api_mac_bridge_port_config_data_ip_host(ctx, bridge_id_ptr, me_id);
		break;
	case 5:
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, tp_ptr, &gpix) == OMCI_API_SUCCESS) {
			gpix &= 0xffffu;
			(void)gem_port_interworking_modify(ctx, gpix, 6, 0, (u8)bp);
			(void)bp_tp_modify(ctx, bp, 3, gpix);
			(void)gem_port_us_info_get(ctx, gpix, &gp_valid);
			no_learning = gp_valid != 1 ? 1u : 0u;
			(void)bridge_flooding_modify(ctx, false, 0xff, bridge_idx, bp);
		}
		break;
	case 6: {
		u32 ctp = 0, gp = 0;
		struct gpe_gem_port g;
		if (omci_mcast_map22_get(tp_ptr, &ctp) != OMCI_API_SUCCESS ||
		    omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp, &gp) != OMCI_API_SUCCESS)
			break;
		memset(&g, 0, sizeof g);
		g.gem_port_id = gp >> 16;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, (u32)sizeof g) != 0)
			break;
		g.gem_port_is_mc = 1;
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_SET, &g, (u32)sizeof g);
		(void)gem_port_interworking_modify(ctx, gp & 0xffffu, 6, 1, (u8)bp);
		umc1 = mcc_ipv4_enabled != 0 ? 1u : 0u;
		umc2 = mcc_ipv6_enabled != 0 ? 1u : 0u;
		(void)bp_tp_modify(ctx, bp & 0xffffu, 3, gp & 0xffffu);
		no_learning = 1;
		break;
	}
	case 7:
		(void)omci_api_mac_bridge_port_config_data_xdsl(ctx, bridge_id_ptr, me_id, tp_ptr);
		break;
	case 11:
		(void)omci_api_mac_bridge_port_config_data_veip(ctx, bridge_id_ptr, me_id, tp_ptr);
		break;
	case 0xFF:
		mac_bridge_direction_set(ctx, bridge_idx, 3);
		(void)bridge_flooding_modify(ctx, true, 2, bridge_idx, bp);
		(void)bp_tp_modify(ctx, bp, 1, 0);
		break;
	default:
		break;
	}
	if (mac_bridge_data_get(ctx, bridge_idx, &li, &pb, &umd, &depth) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (no_learning)
		li = 0;
	(void)bp_learning_limitation_modify(ctx, bp, li, mac_learning_depth);
	(void)bp_local_switching_modify(ctx, bp, pb);
	(void)bp_uuc_mac_flood_modify(ctx, bp, umd);
	(void)bp_umc_mac_flood_modify(ctx, bp, umc1, umc2);
	return OMCI_API_SUCCESS;
}

static void gem_port_bp_unlist(struct omci_ctx *ctx, u32 bp)
{
	struct gpe_table_entry b, e;
	u32 gpix, n, w = 0, keep[8];
	if (bp_read(ctx, bp, &b) != OMCI_API_SUCCESS || !gte_get(&b, BP_VALID) || gte_get(&b, BP_TP_TYPE) != 3)
		return;
	gpix = gte_get(&b, BP_TP_POINTER);
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0 || !gte_get(&e, DSG_VALID) ||
	    gte_get(&e, DSG_INTERWORKING_OPT) != 6)
		return;
	n = gte_get(&e, DSG_MAX_BRIDGE_INDEX) + 1u;
	for (u32 i = 0; i < n; i++)
		if (gte_dsg_bp_get(&e, i) != bp)
			keep[w++] = gte_dsg_bp_get(&e, i);
	if (w == n)
		return;   /* (not listed: nothing to take out) */
	for (u32 i = 0; i < 8u; i++)
		gte_dsg_bp_set(&e, i, i < w ? keep[i] : 0);
	gte_set(&e, DSG_MAX_BRIDGE_INDEX, w ? w - 1u : 0);
	if (!w)
		gte_set(&e, DSG_VALID, 0);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

int omci_api_mac_bridge_port_config_data_destroy(struct omci_ctx *ctx, u16 me_id, u8 tp_type, u16 tp_ptr)
{
	u32 bp = 0;
	(void)tp_ptr;   /* forwarded to meter_delete by stock, which never reads it */
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (tp_type == 6 && omcid_overlay_is_local(47, me_id))
		gem_port_bp_unlist(ctx, bp);
	(void)bp_meter_delete(ctx, bp, me_id, true);
	(void)bp_meter_delete(ctx, bp, me_id, false);
	(void)bridge_port_delete(ctx, bp);
	if (omci_map_index_remove(ctx, OMCI_MAP_MACBRIDGEPORT, bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	return OMCI_API_SUCCESS;
}

/* ============================================================= IEEE 802.1p mapper service profile (130) ==== */
static int pmapper_add(struct omci_ctx *ctx, u32 pm, const u32 gpix[8], u8 unmarked, u8 default_pcp, u8 dscp_idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, PM_VALID, 1);
	for (u32 i = 0; i < 8; i++)
		gte_pm_itp_set(&e, i, gpix[i]);
	gte_set(&e, PM_UNMARKED_OPT, unmarked);
	gte_set(&e, PM_DEFAULT_PCP, default_pcp);
	gte_set(&e, PM_DSCP_TABLE_PTR, dscp_idx);
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_PMAPPER, &e);
	return OMCI_API_SUCCESS;
}

static int pmapper_remove(struct omci_ctx *ctx, u32 pm)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e) != 0)
		return OMCI_API_ERROR;
	e.data[0] = e.data[1] = e.data[2] = 0;
	(void)omci_api_table_write(ctx, OMCID_GPE_SZ_PMAPPER, &e);
	return OMCI_API_SUCCESS;
}

static u8 dscp_profile_create(struct omci_ctx *ctx, const u8 map[24])
{
	u8 free_idx = 255;
	for (u32 i = 0; i < OMCID_DSCP_PROFILES; i++) {
		struct omci_dscp_profile *p = &ctx->api.dscp[i];
		if (p->ref == 0) {
			if (free_idx == 255)
				free_idx = (u8)i;
		} else if (memcmp(map, p->map, 24) == 0) {
			p->ref++;
			return (u8)i;
		}
	}
	if (free_idx == 255)
		return 255;
	ctx->api.dscp[free_idx].ref = 1;
	memcpy(ctx->api.dscp[free_idx].map, map, 24);
	for (u32 g = 0; g < 64; g++) {
		u32 bit = g * 3u;
		u8 v = 0;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 4;
		bit++;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 2;
		bit++;
		if (map[bit / 8u] & (0x80u >> (bit % 8u)))
			v |= 1;
		ctx->api.pcp[free_idx][g] = v;
	}
	return free_idx;
}

static void dscp_profile_delete(struct omci_ctx *ctx, u8 profile)
{
	if (profile < OMCID_DSCP_PROFILES && ctx->api.dscp[profile].ref)
		ctx->api.dscp[profile].ref--;
}

static int dscp_profile_add(struct omci_ctx *ctx, u8 profile, const u8 pcp[64])
{
	struct gpe_table_entry e;
	for (u32 i = 0; i < 64; i++) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DSCP_DECODING, ((u32)profile << 6) | i,
					OMCID_GPE_SZ_DSCP_DECODING, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSCP_PCP, pcp[i]);
		gte_set(&e, DSCP_COLOR, 0);
		gte_set(&e, DSCP_DE, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DSCP_DECODING, &e);
	}
	return OMCI_API_SUCCESS;
}

static void pmapper_dscp_ref_set(struct omci_ctx *ctx, u32 pm, u8 profile)
{
	u8 old;
	if (pm >= OMCID_GPE_PMAPPER_TABLE_SIZE)
		return;
	old = ctx->api.pmapper_dscp_ref[pm];
	ctx->api.pmapper_dscp_ref[pm] = profile < OMCID_DSCP_PROFILES ? (u8)(profile + 1u) : 0u;
	if (old)
		dscp_profile_delete(ctx, (u8)(old - 1u));
}

int omci_api_8021p_mapper_service_profile_update(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, const u16 gem_port_id[8],
						 u8 unmarked_frame_opt, const u8 dscp_prio_map[24],
						 u8 default_priority_marking, u8 tp_type)
{
	u32 pm = 0, gpix[8];
	u8 profile = 0;
	int rc;
	(void)tp_ptr;
	if (!ctx || tp_type != 0)
		return OMCI_API_ERROR;
	rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me_id, &pm);
	if (rc == OMCI_API_NOT_FOUND) {
		rc = omci_map_id_map(ctx, OMCI_MAP_DOT1PMAPPER, me_id, &pm);
		if (rc != OMCI_API_SUCCESS)
			return rc;
	}
	for (u32 i = 0; i < 8; i++) {
		u32 tmp;
		gpix[i] = 0xffffu;
		if (gem_port_id[i] == 0xffffu)
			continue;
		if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, gem_port_id[i], &tmp) == OMCI_API_SUCCESS)
			gpix[i] = tmp;
	}
	if (unmarked_frame_opt == 0) {
		profile = dscp_profile_create(ctx, dscp_prio_map);
		if (profile < OMCID_DSCP_PROFILES)
			(void)dscp_profile_add(ctx, profile, ctx->api.pcp[profile]);
		/* else the vendor's daemon logs "no more free dscp entries" and writes 255 & 7 */
		pmapper_dscp_ref_set(ctx, pm, profile);
	} else {
		pmapper_dscp_ref_set(ctx, pm, 255);
	}
	(void)pmapper_add(ctx, pm, gpix, unmarked_frame_opt, default_priority_marking, profile);
	return OMCI_API_SUCCESS;
}

int omci_api_8021p_mapper_service_profile_destroy(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, u8 tp_type)
{
	u32 pm = 0;
	int rc;
	(void)tp_ptr; (void)tp_type;
	rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, me_id, &pm);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	{
		struct gpe_table_entry e;
		(void)omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm, OMCID_GPE_SZ_PMAPPER, &e);
	}
	pmapper_dscp_ref_set(ctx, pm, 255);
	(void)pmapper_remove(ctx, pm);
	return omci_map_index_remove(ctx, OMCI_MAP_DOT1PMAPPER, pm);
}

void omci_api_maps_visit(struct omci_ctx *ctx, omci_map_visit_fn fn, void *user)
{
	static const u32 central[OMCI_MAP_TYPES] = { 10, 1, 16, 42, 27, 24, 13, 14 };
	static const u32 qtype[5] = { 0, 19, 20, 21, 48 };                              /* omcid.h struct omci_qos_state */
	const struct omci_map *qos[5];
	if (!ctx || !fn)
		return;
	for (u32 t = 0; t < OMCI_MAP_TYPES; t++)
		for (u32 i = 0; i < ctx->api.map[t].n; i++)
			fn(user, central[t], ctx->api.map[t].id[i], ctx->api.map[t].idx[i]);
	qos[0] = &ctx->api.qos.tcont;
	qos[1] = &ctx->api.qos.gemctp;
	qos[2] = &ctx->api.qos.ds_meter;
	qos[3] = &ctx->api.qos.us_meter;
	qos[4] = &ctx->api.qos.pq_tbs;
	for (u32 t = 0; t < 5; t++)
		for (u32 i = 0; i < qos[t]->n; i++)
			fn(user, qtype[t], qos[t]->id[i], qos[t]->idx[i]);
}
