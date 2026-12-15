/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_UNI_H
#define OMCID_UNI_H
#include "omcid.h"
#include "omcid_misc.h"

#define OMCID_IOC_LAN_PORT_CFG_SET   0x80340703u
#define OMCID_IOC_LAN_PORT_CFG_GET   0xc0340704u
#define OMCID_IOC_LAN_PORT_ENABLE    0x80040705u
#define OMCID_IOC_LAN_PORT_DISABLE   0x80040706u
#define OMCID_IOC_LAN_LOOP_CFG_SET   0x80200707u
#define OMCID_IOC_LAN_LOOP_CFG_GET   0xc0200708u
#define OMCID_IOC_LAN_PORT_STATUS_GET 0xc0140709u
#define OMCID_IOC_LAN_PORT_CAP_SET   0x80240719u
#define OMCID_IOC_LAN_PORT_CAP_GET   0xc024071au
#define OMCID_IOC_LAN_802_1X_AUTH_SET 0x80080725u
#define OMCID_IOC_ONU_PORTMAP_GET    0x400c0111u

struct lan_port_cfg_751 {        /* 52 B */
	u32 index;
	u32 uni_port_en;
	s32 mdio_dev_addr;
	u32 gmux_mode;
	u32 mode;                    /* 0x10 enum lan_mode_interface: 0 OFF, 14 TBI_MAC, 15 TBI_PHY */
	u32 duplex_mode;             /* 0x14 enum lan_mode_duplex: 0 AUTO, 1 FULL, 2 HALF */
	u32 flow_control_mode;
	u32 speed_mode;              /* 0x1c enum lan_mode_speed: 0 AUTO 1 10 2 100 3 200 4 1000 5 2500 */
	u8  tx_clk_dly;
	u8  rx_clk_dly;
	u16 max_frame_size;          /* 0x22 */
	u32 lpi_enable;
	u32 autoneg_mode;            /* 0x28 */
	u32 invtx;
	u32 invrx;
};
struct lan_port_capability_cfg { /* 36 B */
	u32 index, full_duplex, half_duplex, mbit_10, mbit_100, mbit_1000, sym_pause, asym_pause, eee;
};
struct lan_loop_cfg {            /* 32 B */
	u32 index, mac_egress_loop_en, mii_ingress_loop_en, sgmii_ingress_loop_en, phy_ingress_loop_en,
	    phy_egress_loop_en, lan_port_ingress_loop_en, mac_swap_en;
};
struct lan_port_status {         /* 20 B */
	u32 index, mode, uni_port_en, link_status, phy_duplex;
};
struct lan_port_index { u32 index; };
/* struct lan_port_802_1x_auth_cfg {u32 lport; u32 state;} (8 B) and the dot1x update live in omcid_misc.h (one copy) */
struct onu_portmap { u8 cnt_lport; u8 map[11]; };           /* 12 B */

#define OMCID_GPE_TBL_LAN_PORT   67u
#define OMCID_GPE_SZ_LAN_PORT    32u
#define LP_VALID           0, 31, 0x1u
#define LP_QUEUE_MARKING   2,  0, 0x7u
#define LP_DOT1X_STATE     4, 28, 0x1u
#define LP_PPPOE_FILTER    4, 26, 0x1u
#define LP_BASE_QUEUE      4,  8, 0xffu
#define LP_IW_OPTION       4,  7, 0x1u
#define LP_IW_INDEX        4,  0, 0x7fu
#define LP_W5_B27          5, 27, 0x1u

enum omcid_uni_map { OMCID_UNI_MAP_LCT = 0, OMCID_UNI_MAP_VEIP, OMCID_UNI_MAP_XDSL,
		    OMCID_UNI_MAP_LCT_METER,
		    OMCID_UNI_MAPS };

#define OMCID_ME_F_HIDDEN       0x00000100u

/* G.988 action 18 = Test (omcid.h's OMCI_ACT_TEST is 16 — that is Alarm; reported, not edited). */
#define OMCID_UNI_ACT_TEST 18u

#include "omcid_net_cfg.h"   /* the request's options (omcid_net_ops.h) and their builders; omcid_v6_fmt */
#include "base/base.h"
struct omcid_uni_host {
	void *user;
	long (*uci_get)(void *user, const char *path, char *out, u32 cap); /* `uci -q get`: value length, <0 = none */
	/* netifd's dynamic interface `name` with these options (`network add_dynamic`, replacing one of that name): 0 queued */
	int  (*net_set)(void *user, const char *name, const struct omcid_net_opt *o, u32 n);
	int  (*net_remove)(void *user, const char *name);                /* `network.interface.<name> remove`: 0 queued */
	int  (*if_hwaddr)(void *user, const char *ifname, u8 mac[6]);       /* SIOCGIFHWADDR; 0 ok */
	int  (*if_addr4)(void *user, const char *ifname, int netmask, u8 out[4]); /* SIOCGIFADDR / SIOCGIFNETMASK */
	int  (*if_ll6)(void *user, const char *ifname, u8 out[16]);         /* the interface's IPv6 link-local address */
	long (*read_file)(void *user, const char *path, char *buf, u32 cap);/* /proc/net/route, /etc/resolv.conf */
};
void omcid_iphost_link_up(struct mib *mib);
struct me *omcid_iphost_me(struct mib *mib);
struct me *omcid_iphost_pick(struct mib *mib);
void omcid_iphost_settle(struct omci_ctx *ctx, struct mib *mib);
void omcid_ip6host_link_up(struct mib *mib);
/* THE IP host's MAC (omcid_me_uni.c): the host netdev's own, as ME 134 attribute 2 reads it — the one source of ME 134's MAC and
 * of ME 47 TP type 4's destination-MAC filter. 0 = read; -1 = no host netdev (mac zeroed) */
int omcid_iphost_netdev_mac(u8 mac[6]);
void omcid_uni_host_set(const struct omcid_uni_host *h);   /* NULL = no host (every hook "failed") */
const struct omcid_uni_host *omcid_uni_host_get(void);

/* ============================================================================== omcid_api_uni.c — omci_api (PURE) */
int  omci_api_uni_portmap_init(struct omci_ctx *ctx);
/* this group's private maps (28 / 30 / 31) */
int  omcid_uni_map_index_get(enum omcid_uni_map t, u32 id, u32 *idx);
int  omcid_uni_map_explicit(enum omcid_uni_map t, u32 id, u32 idx);
int  omcid_uni_map_id_remove(enum omcid_uni_map t, u32 id);
void omcid_uni_api_reset(void);
/* GPE LAN-port table helpers (PE 67) */
int omci_api_lan_port_valid_set(struct omci_ctx *ctx, u16 lan, u8 valid);
int omci_api_lan_port_w5b27_set(struct omci_ctx *ctx, u16 lan, u8 v);
int omci_api_lan_port_dot1x_state_set(struct omci_ctx *ctx, u16 lan, u8 v);
int omci_api_lan_port_pppoe_modify(struct omci_ctx *ctx, u16 lan, u8 enable);
int omci_api_lan_port_queue_marking_modify(struct omci_ctx *ctx, u16 lan, u8 cm);
int omci_api_lan_port_interworking_modify(struct omci_ctx *ctx, u16 lan, u8 base_queue, u8 option, u8 index);
/* PPTP Ethernet UNI (11) */
int omci_api_pptp_ethernet_uni_lan_is_available(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_ethernet_uni_create(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_ethernet_uni_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_ethernet_uni_update(struct omci_ctx *ctx, u16 me_id, u8 expected_type, u8 auto_detect_cfg,
				      u8 ethernet_loopback, u16 max_frame_size, u8 dte_dce_ind, u16 pause_time,
				      u8 bridged_ip_ind, u8 pppoe_filter, u8 power_control);
#define OMCID_OUTER_TAG_BYTES 4u
int omci_api_lan_frame_extra_set(struct omci_ctx *ctx, u32 lan, u32 extra);
int omci_api_pptp_ethernet_uni_enabled(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_ethernet_uni_disabled(struct omci_ctx *ctx, u16 me_id);
int omci_api_uni_host_link_keep(struct omci_ctx *ctx);   /* LAN_PORT_ENABLE of the host link's port at exit */
int omci_api_pptp_ethernet_uni_oper_state_get(struct omci_ctx *ctx, u16 me_id, u8 *oper);
int omci_api_pptp_ethernet_uni_sensed_type_get(struct omci_ctx *ctx, u16 me_id, u8 *sensed);
/* VEIP (329) */
int omci_api_veip_create(struct omci_ctx *ctx, u16 me_id);
int omci_api_veip_destroy(struct omci_ctx *ctx, u16 me_id);

/* ===================================== the MAC-bridge-port legs this group fills (bodies in omcid_api_bridge.c) */
int omci_api_mac_bridge_port_config_data_ip_host(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id);
int omci_api_mac_bridge_port_config_data_xdsl(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id,
					      u16 tp_ptr);
int omci_api_mac_bridge_port_config_data_veip(struct omci_ctx *ctx, u16 bridge_me_id, u16 bp_me_id,
					      u16 tp_ptr);

void omcid_uni_refresh(struct omci_ctx *ctx, struct mib *mib);
void omcid_uni_refresh_me(struct omci_ctx *ctx, struct mib *mib, struct me *me);

#endif
