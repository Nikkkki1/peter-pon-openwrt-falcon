/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_misc.h"
#include "base/base.h"
#include <string.h>

/* ================================================================ shared bridge / bridge-port table helpers == */
static int bp_bridge_index_get(struct omci_ctx *ctx, u32 bp, u32 *bridge_idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*bridge_idx = gte_get(&e, BP_BRIDGE_INDEX);
	return OMCI_API_SUCCESS;
}

static int bridge_slots_get(struct omci_ctx *ctx, u32 bridge_idx, u8 slot[OMCID_BRIDGE_FLOOD_SLOTS])
{
	struct gpe_table_entry e;
	u32 en;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, bridge_idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++)
		slot[i] = (u8)(gte_bridge_egress_get(&e, i) | ((en & (1u << i)) ? 0x80u : 0u));
	return OMCI_API_SUCCESS;
}

int omci_api_mac_mc_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, const u8 mac[6])
{
	struct gpe_mac_mc_port_modify m;
	memset(&m, 0, sizeof m);
	m.bridge_index = bridge_idx & 0xffu;
	m.port_map_index = slot & 0xffu;      /* `zeb a2` */
	m.port_add = port_add & 0xffu;        /* `zeb a3` */
	m.fid = 0;
	m.igmp = igmp & 0xffu;                /* arg 5's low byte */
	memcpy(m.mc_mac, mac, 6);
	return omci_api_issue(ctx, OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY, &m, OMCID_SZ_MAC_MC_PORT_MODIFY);
}

static int bp_egress_filter_modify(struct omci_ctx *ctx, u32 bp, u32 set, u32 clear)
{
	struct gpe_table_entry e;
	u32 old;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	old = gte_get(&e, BP_EGRESS_FILTER_MASK);
	gte_set(&e, BP_EGRESS_FILTER_MASK, (old | set) & ~clear & 0x3ffu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static int bp_filter_assign(struct omci_ctx *ctx, u32 bp, u8 is_sa, u32 list_id, u8 mode)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	if (is_sa) {
		gte_set(&e, BP_SA_FILTER_MODE, mode);
		gte_set(&e, BP_SA_FILTER_POINTER, list_id);
	} else {
		gte_set(&e, BP_DA_FILTER_MODE, mode);
		gte_set(&e, BP_DA_FILTER_POINTER, list_id);
	}
	return omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e);
}

static const u8 preassign_bit[10] = { 1, 2, 0, 7, 5, 8, 4, 9, 6, 3 };
static const u8 netbios_mac[6] = { 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 };

int omci_api_mac_bridge_port_filter_preassign_table_update(struct omci_ctx *ctx, u16 me_id, const u8 f[10])
{
	u32 bp = 0, bridge_idx = 0, set = 0, clear = 0;
	u8 slot[OMCID_BRIDGE_FLOOD_SLOTS];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (bp_bridge_index_get(ctx, bp, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	rc = bridge_slots_get(ctx, bridge_idx, slot);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		if (!(slot[i] & 0x80u) || (u32)(slot[i] & 0x7fu) != bp)
			continue;
		rc = omci_api_mac_mc_port_modify(ctx, bridge_idx, i, f[5] == 0, 0, netbios_mac);
		if (rc != 0)
			return rc;
		break;
	}
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	for (u32 k = 0; k < 10; k++) {
		if (f[k])
			set |= 1u << preassign_bit[k];
		else
			clear |= 1u << preassign_bit[k];
	}
	return bp_egress_filter_modify(ctx, bp, set, clear);
}

int omci_api_mac_bridge_port_filter_preassign_table_destroy(struct omci_ctx *ctx, u16 me_id)
{
	static const u8 zero[10];
	return omci_api_mac_bridge_port_filter_preassign_table_update(ctx, me_id, zero);
}

int omci_api_mac_bridge_port_filter_table_entry_add(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
						     u32 *list_out)
{
	struct gpe_mac_filter_io io;
	int rc;
	(void)me_id;
	memset(&io, 0, sizeof io);
	io.index = list_in;
	memcpy(io.mac, mac, 6);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_MAC_FILTER_ADD, &io, OMCID_SZ_MAC_FILTER_IN);
	if (rc != 0)
		return rc;
	*list_out = io.index;
	return OMCI_API_SUCCESS;
}

int omci_api_mac_bridge_port_filter_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
							u32 *list_out)
{
	struct gpe_mac_filter_io io;
	u32 row;
	int rc;
	(void)me_id;
	memset(&io, 0, sizeof io);
	io.index = list_in;
	memcpy(io.mac, mac, 6);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_MAC_FILTER_DELETE, &io, OMCID_SZ_MAC_FILTER_IN);
	if (rc != 0)
		return rc;
	memcpy(&row, io.mac, 4);         /* the reply's word 1 (bytes 4-7 of the buffer): the row the MAC was found at */
	*list_out = io.index == 0 && row == 0 ? list_in : io.index;
	return OMCI_API_SUCCESS;
}

int omci_api_mac_bridge_port_filter_assign(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id, u32 list_id, u8 is_sa,
					   u8 mode)
{
	u32 bridge_idx = 0, bp = 0;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	return bp_filter_assign(ctx, bp, is_sa, list_id, mode);
}

static const u8 bridge_table_skip[6][6] = {
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x00 }, { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x03 },
	{ 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e }, { 0x03, 0x00, 0x00, 0x00, 0x00, 0x01 },
	{ 0x09, 0x00, 0x1b, 0xff, 0xff, 0xff }, { 0x09, 0x00, 0x4e, 0x00, 0x00, 0x02 },
};

int omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id,
								u8 *out, u32 cap, u32 *count)
{
	u32 bridge_idx = 0, bp = 0, n = 0;
	struct gpe_table_entry e;
	*count = 0;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, bridge_me_id, &bridge_idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < OMCID_BRIDGE_TABLE_ROWS && (n + 1u) * 8u <= cap; i++) {
		u8 mac[6];
		u32 hi, lo, age, info;
		bool skip = false;
		int rc;
		memset(&e, 0, sizeof e);
		e.id = OMCID_GPE_TBL_SHORT_FWD_MAC;
		e.instance = 1;
		e.index = i;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TABLE_ENTRY_READ, &e, 32u);
		if (rc != 0)
			return rc;
		if (gte_get(&e, SFM_BRIDGE_INDEX) != bridge_idx || gte_get(&e, SFM_BRIDGE_PORT_INDEX) != bp ||
		    !gte_get(&e, SFM_VALID) || (gte_get(&e, SFM_KEY_CODE) & 0xdu) == 0x4u)
			continue;
		hi = gte_get(&e, SFM_MAC_HIGH);
		lo = gte_get(&e, SFM_MAC_LOW);
		mac[0] = (u8)(hi >> 8); mac[1] = (u8)hi;
		mac[2] = (u8)(lo >> 24); mac[3] = (u8)(lo >> 16); mac[4] = (u8)(lo >> 8); mac[5] = (u8)lo;
		for (u32 k = 0; k < ARRAY_LEN(bridge_table_skip) && !skip; k++)
			skip = memcmp(mac, bridge_table_skip[k], 6) == 0;
		if (skip)
			continue;
		info = gte_get(&e, SFM_DYNAMIC_EN) << 2;
		e.id = OMCID_GPE_TBL_SHORT_FWD_MAC;
		e.instance = 1;
		e.index = i;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_AGE_GET, &e, (u32)sizeof e);
		if (rc != 0)
			return rc;
		age = e.instance;   /* the 8-B reply {ticks, age} lands on the entry's first two words: age = word 1 */
		if (age >= 4096u)
			age = 4095u;
		info = (info & 0xfu) | (age << 4);
		out[n * 8u + 0] = (u8)(info >> 8);
		out[n * 8u + 1] = (u8)info;
		memcpy(out + n * 8u + 2, mac, 6);
		n++;
	}
	*count = n;
	return OMCI_API_SUCCESS;
}

int omci_api_mac_bridge_port_bridge_table_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx; (void)me_id;
	return OMCI_API_SUCCESS;
}

int omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(struct omci_ctx *ctx, u16 me_id, u8 enable, u8 action,
						   u8 admin_dirs, u16 quiet, u16 server_timeout)
{
	struct lan_port_802_1x_auth_cfg cfg;
	u32 lan = 0;
	int rc;
	(void)admin_dirs; (void)quiet; (void)server_timeout;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (enable && action != 3 && (u8)(action - 1u) >= 2u)
		return OMCI_API_ERROR;
	cfg.lport = lan;
	cfg.state = 0;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_802_1X_AUTH_CFG_SET, &cfg, (u32)sizeof cfg);
}

int omci_api_dot1_rate_limiter_update(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx; (void)me_id;
	return OMCI_API_SUCCESS;
}
