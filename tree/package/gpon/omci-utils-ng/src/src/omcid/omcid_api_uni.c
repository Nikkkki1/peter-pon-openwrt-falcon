/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_uni.h"
#include "omcid_misc.h"   /* omci_api_dotx_port_ext_pkg_pptp_eth_uni_update (one copy) */
#include "omcid_qos.h"   /* omci_api_uni2lan / omci_api_lport2port (one copy) */
#include "../common/omng_host_lane.h"
#include "base/base.h"
#include <string.h>

/* ============================================================================================ the host seam == */
static struct omcid_uni_host g_host;
static bool g_host_set;

void omcid_uni_host_set(const struct omcid_uni_host *h)
{
	if (h) {
		g_host = *h;
		g_host_set = true;
	} else {
		memset(&g_host, 0, sizeof g_host);
		g_host_set = false;
	}
}

const struct omcid_uni_host *omcid_uni_host_get(void)
{
	return g_host_set ? &g_host : NULL;
}


/* ===================================================================================== portmap + uni2lan == */

int omci_api_uni_portmap_init(struct omci_ctx *ctx)
{
	struct onu_portmap pm;
	int rc;
	memset(&pm, 0, sizeof pm);
	rc = omci_api_issue(ctx, OMCID_IOC_ONU_PORTMAP_GET, &pm, (u32)sizeof pm);
	if (rc != 0)
		return rc;
	_Static_assert(sizeof pm == sizeof ctx->portmap, "onu_portmap == omcid_portmap");
	memcpy(&ctx->portmap, &pm, sizeof pm);
	if (ctx->portmap.cnt_lport > sizeof ctx->portmap.map)
		ctx->portmap.cnt_lport = (u8)sizeof ctx->portmap.map;   /* ours: the map holds 11 (the driver clamps to 11 too) */
	return 0;
}

/* ==================================================================================== the private maps == */
static struct omci_map g_map[OMCID_UNI_MAPS];

static int umap_find_id(const struct omci_map *m, u32 id)
{
	for (u32 i = 0; i < m->n; i++)
		if (m->id[i] == id)
			return (int)i;
	return -1;
}

int omcid_uni_map_index_get(enum omcid_uni_map t, u32 id, u32 *idx)
{
	int pos;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	pos = umap_find_id(&g_map[t], id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	*idx = g_map[t].idx[pos];
	return OMCI_API_SUCCESS;
}

/* DATA shape (4.5.0 explicit_map, as omci_map_explicit): both keys free, else an error. */
int omcid_uni_map_explicit(enum omcid_uni_map t, u32 id, u32 idx)
{
	struct omci_map *m;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	m = &g_map[t];
	if (umap_find_id(m, id) >= 0 || m->n >= OMCID_MAP_CAP)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < m->n; i++)
		if (m->idx[i] == idx)
			return OMCI_API_ERROR;
	m->id[m->n] = id;
	m->idx[m->n] = idx;
	m->n++;
	return OMCI_API_SUCCESS;
}

int omcid_uni_map_id_remove(enum omcid_uni_map t, u32 id)
{
	struct omci_map *m;
	int pos;
	if ((u32)t >= OMCID_UNI_MAPS)
		return OMCI_API_ERROR;
	m = &g_map[t];
	pos = umap_find_id(m, id);
	if (pos < 0)
		return OMCI_API_NOT_FOUND;
	m->n--;
	m->id[pos] = m->id[m->n];
	m->idx[pos] = m->idx[m->n];
	return OMCI_API_SUCCESS;
}

/* MIB build / MIB reset (4.5.0 omci_api_mapper_reset empties every map). The portmap is init-time capability: kept. */
void omcid_uni_api_reset(void)
{
	memset(g_map, 0, sizeof g_map);
}

/* ========================================================================== GPE LAN-port table (PE 67) == */
static int lp_rmw(struct omci_ctx *ctx, u16 lan, u32 w, u32 shift, u32 mask, u32 v)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, w, shift, mask, v);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

int omci_api_lan_port_valid_set(struct omci_ctx *ctx, u16 lan, u8 valid)
{
	return lp_rmw(ctx, lan, LP_VALID, valid & 1u);
}

int omci_api_lan_port_w5b27_set(struct omci_ctx *ctx, u16 lan, u8 v)
{
	return lp_rmw(ctx, lan, LP_W5_B27, v & 1u);
}

int omci_api_lan_port_dot1x_state_set(struct omci_ctx *ctx, u16 lan, u8 v)
{
	return lp_rmw(ctx, lan, LP_DOT1X_STATE, v == 0 ? 1u : 0u);
}

int omci_api_lan_port_pppoe_modify(struct omci_ctx *ctx, u16 lan, u8 enable)
{
	return lp_rmw(ctx, lan, LP_PPPOE_FILTER, enable & 1u);
}

int omci_api_lan_port_queue_marking_modify(struct omci_ctx *ctx, u16 lan, u8 cm)
{
	return lp_rmw(ctx, lan, LP_QUEUE_MARKING, cm & 7u);
}

int omci_api_lan_port_interworking_modify(struct omci_ctx *ctx, u16 lan, u8 base_queue, u8 option, u8 index)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_BASE_QUEUE, base_queue);
	gte_set(&e, LP_IW_OPTION, option & 1u);
	gte_set(&e, LP_IW_INDEX, index & 0x7fu);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

/* ===================================================================================== PPTP Ethernet UNI == */
static int lan_cfg_get(struct omci_ctx *ctx, u8 port, struct lan_port_cfg_751 *c)
{
	memset(c, 0, sizeof *c);
	c->index = port;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_GET, c, (u32)sizeof *c);
}

#define LAN_FS_PORTS 4u        /* (ONU_GPE_MAX_ETH_UNI) */
#define LAN_FS_MAX   9990u     /* (mod_onu's ONU_GPE_MAX_ETHERNET_FRAME_LENGTH: lan_port_cfg_set refuses more) */
static struct { bool known; u16 base; u8 extra; } g_lan_fs[LAN_FS_PORTS];

static u16 lan_frame_size(u32 lan, u16 base)
{
	u32 v = base;
	if (lan < LAN_FS_PORTS) {
		g_lan_fs[lan].known = true;
		g_lan_fs[lan].base = base;
		v += g_lan_fs[lan].extra;
	}
	return (u16)(v > LAN_FS_MAX && base <= LAN_FS_MAX ? LAN_FS_MAX : v);
}

int omci_api_lan_frame_extra_set(struct omci_ctx *ctx, u32 lan, u32 extra)
{
	struct lan_port_cfg_751 cfg;
	u8 port;
	int rc;
	if (lan >= LAN_FS_PORTS || g_lan_fs[lan].extra == extra)
		return 0;
	g_lan_fs[lan].extra = (u8)extra;
	if (!g_lan_fs[lan].known)
		return 0;   /* (ME 11 has not configured the port yet: its configuration carries it) */
	rc = omci_api_lport2port(ctx, (u8)lan, &port);
	if (rc == 0)
		rc = lan_cfg_get(ctx, port, &cfg);
	if (rc != 0 || cfg.mode == 0)
		return rc;   /* (a port not configured yet: pptp_config skips it too) */
	cfg.max_frame_size = lan_frame_size(lan, g_lan_fs[lan].base);
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg, (u32)sizeof cfg);
}

static int lan_status_get(struct omci_ctx *ctx, u8 port, struct lan_port_status *s)
{
	memset(s, 0, sizeof *s);
	s->index = port;
	return omci_api_issue(ctx, OMCID_IOC_LAN_PORT_STATUS_GET, s, (u32)sizeof *s);
}

static int lan_port_idx_issue(struct omci_ctx *ctx, u32 cmd, u8 port)
{
	struct lan_port_index i = { port };
	return omci_api_issue(ctx, cmd, &i, (u32)sizeof i);
}

static u8 host_port(struct omci_ctx *ctx)
{
	u8 port = 0;
	if (omci_api_lport2port(ctx, 0, &port) != 0)
		port = 0;
	return port;
}

int omci_api_uni_host_link_keep(struct omci_ctx *ctx)
{
	return lan_port_idx_issue(ctx, OMCID_IOC_LAN_PORT_ENABLE, host_port(ctx));
}

int omci_api_pptp_ethernet_uni_lan_is_available(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_cfg_751 c;
	u8 lan, port;
	if (omci_api_uni2lan(ctx, me_id, &lan) != 0)
		return 0;
	if (omci_api_lport2port(ctx, lan, &port) != 0)
		return 1;
	if (lan_cfg_get(ctx, port, &c) != 0)
		return 0;
	return c.mode != 0 ? 1 : 0;
}

int omci_api_pptp_ethernet_uni_create(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_api_uni2lan(ctx, me_id, &lan);
	if (rc != 0)
		return rc;
	return omci_map_explicit(ctx, OMCI_MAP_PPTPETHUNI, me_id, lan);
}

int omci_api_pptp_ethernet_uni_destroy(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_cfg_751 c;
	u32 idx = 0;
	u8 port;
	int rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return rc;
	if (port == host_port(ctx))
		return omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);
	(void)omci_api_lan_port_valid_set(ctx, (u16)idx, 0);
	rc = lan_cfg_get(ctx, port, &c);
	if (rc != 0)
		return rc;
	if (c.mode != 0) {
		c.uni_port_en = 0;
		rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &c, (u32)sizeof c);
		if (rc != 0)
			return rc;
	}
	return omci_map_id_remove(ctx, OMCI_MAP_PPTPETHUNI, me_id);
}

static int pptp_config(struct omci_ctx *ctx, u8 lan, u8 expected, u8 auto_detect, u8 loopback, u16 max_frame, u8 pppoe)
{
	struct lan_port_capability_cfg cap_old, cap;
	struct lan_port_cfg_751 cfg_old, cfg;
	struct lan_loop_cfg loop_old, loop;
	struct gpe_cfg gpe_old, gpe;
	u8 port;
	bool ok, host;
	int rc = omci_api_lport2port(ctx, lan, &port);
	if (rc != 0)
		return rc;
	memset(&cap_old, 0, sizeof cap_old);
	cap_old.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_GET, &cap_old, (u32)sizeof cap_old);
	if (rc != 0)
		return rc;
	cap = cap_old;
	rc = lan_cfg_get(ctx, port, &cfg_old);
	if (rc != 0)
		return rc;
	cfg = cfg_old;
	if (cfg.mode == 0)
		return 0;                       /* "lan port %d isn't configured yet, skip configuration" */
	memset(&loop_old, 0, sizeof loop_old);
	loop_old.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_GET, &loop_old, (u32)sizeof loop_old);
	if (rc != 0)
		return rc;
	loop = loop_old;
	memset(&gpe_old, 0, sizeof gpe_old);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_GET, &gpe_old, (u32)sizeof gpe_old);
	if (rc != 0)
		return rc;
	gpe = gpe_old;

	if (loopback == 0 || loopback == 3) {
		u32 v = loopback == 3 ? 1u : 0u;
		if (cfg.mode == 5) {
			loop.mac_egress_loop_en = v;
		} else {
			loop.phy_egress_loop_en = v;
			loop.mac_swap_en = v;
		}
	} else {
		return -1;                      /* "loopback error" */
	}

	switch (expected) {
	case 0:  ok = true; break;
	case 22: ok = cfg.speed_mode == 1; break;
	case 23: ok = cfg.speed_mode - 2u < 2u; break;
	case 24: ok = cfg.speed_mode - 1u < 2u; break;
	case 47: ok = cfg.speed_mode - 1u < 2u || cfg.speed_mode - 4u < 2u; break;
	default: return -1;                 /* "unsupported expected type" */
	}
	if (!ok)
		return -1;                      /* "expected type %d mismatches speed %d" */

#define CAP5(f, h, m10, m100, m1000) \
	do { cap.full_duplex = (f); cap.half_duplex = (h); cap.mbit_10 = (m10); cap.mbit_100 = (m100); cap.mbit_1000 = (m1000); } while (0)
#define LANE_TBI_AUTO() \
	do { cfg.gmux_mode = OMNG_HOST_LANE_GMUX; cfg.mode = OMNG_HOST_LANE_MODE; cfg.duplex_mode = OMNG_HOST_LANE_DUPLEX; \
	     cfg.flow_control_mode = OMNG_HOST_LANE_FLOW_NONE; cfg.speed_mode = OMNG_HOST_LANE_SPEED; \
	     cfg.autoneg_mode = OMNG_HOST_LANE_ANEG; } while (0)
	host = port == host_port(ctx);
	switch (auto_detect) {
	case 0x00:
		CAP5(1, 1, 1, 1, 1);
		LANE_TBI_AUTO();
		break;
	case 0x01: CAP5(1, 0, 1, 0, 0); break;
	case 0x02: CAP5(1, 0, 0, 1, 0); break;
	case 0x03:
		CAP5(1, 0, 0, 0, 1);
		cfg.gmux_mode = 4; cfg.mode = 14; cfg.duplex_mode = 1; cfg.flow_control_mode = 4; cfg.speed_mode = 4;
		cfg.autoneg_mode = 0;
		break;
	case 0x04: CAP5(1, 0, 1, 1, 1); break;
	case 0x10: CAP5(1, 1, 1, 0, 0); break;
	case 0x11: CAP5(0, 1, 1, 0, 0); break;
	case 0x12: CAP5(0, 1, 0, 1, 0); break;
	case 0x13: CAP5(0, 1, 0, 0, 1); break;
	case 0x14: CAP5(0, 1, 1, 1, 1); break;
	case 0x20: CAP5(1, 1, 0, 0, 1); break;
	case 0x30: CAP5(1, 1, 0, 1, 0); break;
	default:   return -1;               /* "auto_detect_cfg error" */
	}
#undef CAP5
	if (host) {
		cfg.gmux_mode = cfg_old.gmux_mode;
		cfg.mode = cfg_old.mode;
		cfg.duplex_mode = cfg_old.duplex_mode;
		cfg.flow_control_mode = cfg_old.flow_control_mode;
		cfg.speed_mode = cfg_old.speed_mode;
		cfg.autoneg_mode = cfg_old.autoneg_mode;
	}
#undef LANE_TBI_AUTO

	(void)omci_api_lan_port_pppoe_modify(ctx, lan, pppoe);
	cfg.max_frame_size = lan_frame_size(lan, max_frame);
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg, (u32)sizeof cfg);
	if (rc != 0)
		goto restore_cfg;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_SET, &cap, (u32)sizeof cap);
	if (rc != 0 && rc != -6006)
		goto restore_cfg;
	gpe.pdu_size_max_eth = max_frame;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_SET, &gpe, (u32)sizeof gpe);
	if (rc != 0) {
		(void)omci_api_issue(ctx, OMCID_IOC_GPE_CFG_SET, &gpe_old, (u32)sizeof gpe_old);
		(void)omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CAP_SET, &cap_old, (u32)sizeof cap_old);
		goto restore_cfg;
	}
	loop.index = port;
	rc = omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_SET, &loop, (u32)sizeof loop);
	if (rc != 0)
		goto restore_loop;
	return 0;
restore_cfg:
	(void)omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_SET, &cfg_old, (u32)sizeof cfg_old);
restore_loop:
	(void)omci_api_issue(ctx, OMCID_IOC_LAN_LOOP_CFG_SET, &loop_old, (u32)sizeof loop_old);
	return rc;
}

int omci_api_pptp_ethernet_uni_update(struct omci_ctx *ctx, u16 me_id, u8 expected_type, u8 auto_detect_cfg,
				      u8 ethernet_loopback, u16 max_frame_size, u8 dte_dce_ind, u16 pause_time,
				      u8 bridged_ip_ind, u8 pppoe_filter, u8 power_control)
{
	u32 idx = 0;
	int rc;
	(void)dte_dce_ind; (void)pause_time; (void)bridged_ip_ind; (void)power_control;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return pptp_config(ctx, (u8)idx, expected_type, auto_detect_cfg, ethernet_loopback, max_frame_size, pppoe_filter);
}

int omci_api_pptp_ethernet_uni_enabled(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_status st;
	u32 idx = 0;
	u8 port;
	int rc;
	if (!omci_api_pptp_ethernet_uni_lan_is_available(ctx, me_id))
		return 0;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return rc;
	rc = lan_status_get(ctx, port, &st);
	if (rc != 0)
		return rc;
	if (st.uni_port_en == 0) {
		rc = lan_port_idx_issue(ctx, OMCID_IOC_LAN_PORT_ENABLE, port);
		if (rc != 0)
			return rc;
	}
	rc = omci_api_lan_port_valid_set(ctx, (u16)idx, 1);
	if (rc != 0)
		return rc;
	return omci_api_lan_port_w5b27_set(ctx, (u16)idx, 0);
}

int omci_api_pptp_ethernet_uni_disabled(struct omci_ctx *ctx, u16 me_id)
{
	struct lan_port_status st;
	u32 idx = 0, lct = 0;
	int rc_lct, rc;
	u8 port;
	if (!omci_api_pptp_ethernet_uni_lan_is_available(ctx, me_id))
		return 0;
	rc_lct = omcid_uni_map_index_get(OMCID_UNI_MAP_LCT, me_id, &lct);
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	if (rc_lct == OMCI_API_SUCCESS)
		return omci_api_lan_port_w5b27_set(ctx, (u16)idx, 1);
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return rc;
	rc = lan_status_get(ctx, port, &st);
	if (rc != 0)
		return rc;
	if (st.uni_port_en != 0) {
		rc = lan_port_idx_issue(ctx, OMCID_IOC_LAN_PORT_DISABLE, port);
		if (rc != 0)
			return rc;
	}
	return omci_api_lan_port_valid_set(ctx, (u16)idx, 0);
}

int omci_api_pptp_ethernet_uni_oper_state_get(struct omci_ctx *ctx, u16 me_id, u8 *oper)
{
	struct lan_port_cfg_751 c;
	u32 idx = 0;
	u8 port;
	int rc;
	*oper = 1;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return rc;
	rc = lan_cfg_get(ctx, port, &c);
	if (rc != 0)
		return rc == -6012 ? 0 : -1;
	*oper = c.mode == 0 ? 1 : 0;
	return 0;
}

int omci_api_pptp_ethernet_uni_sensed_type_get(struct omci_ctx *ctx, u16 me_id, u8 *sensed)
{
	struct lan_port_cfg_751 c;
	u32 idx = 0;
	u8 port;
	int rc;
	*sensed = 0;
	rc = omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &idx);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = omci_api_lport2port(ctx, (u8)idx, &port);
	if (rc != 0)
		return rc;
	rc = lan_cfg_get(ctx, port, &c);
	if (rc != 0)
		return rc == -6012 ? 0 : rc;
	switch (c.speed_mode) {
	case 1: *sensed = 22; break;
	case 2: case 3: *sensed = 23; break;
	case 4: case 5: *sensed = 47; break;
	case 0:
		*sensed = (c.mode == 2 || c.mode - 6u < 2u || c.mode - 10u < 4u) ? 24 : 47;
		break;
	default:
		return -1;
	}
	return 0;
}


/* ================================================================================================= VEIP == */
int omci_api_veip_create(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_api_uni2lan(ctx, me_id, &lan);
	(void)ctx;
	if (rc != 0)
		return rc;
	return omcid_uni_map_explicit(OMCID_UNI_MAP_VEIP, me_id, lan);
}

int omci_api_veip_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx;
	return omcid_uni_map_id_remove(OMCID_UNI_MAP_VEIP, me_id);
}

void omcid_uni_maps_visit(omci_map_visit_fn fn, void *user)
{
	static const u32 stype[OMCID_UNI_MAPS] = { 28, 30, 31, 29 };   /* LCT, VEIP, xDSL, LCT meter */
	if (!fn)
		return;
	for (u32 t = 0; t < OMCID_UNI_MAPS; t++)
		for (u32 i = 0; i < g_map[t].n; i++)
			fn(user, stype[t], g_map[t].id[i], g_map[t].idx[i]);
}
