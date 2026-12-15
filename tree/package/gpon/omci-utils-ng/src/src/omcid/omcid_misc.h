/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_MISC_H
#define OMCID_MISC_H
#include "omcid.h"
#include "base/base.h"

enum omci_result omcid_rdebug_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				  struct omci_rsp *rsp);

/* ================================================================================ ioctl ids (DATA) ========== */
#define OMCID_IOC_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY 0x801a0528u
#define OMCID_IOC_GPE_MAC_FILTER_ADD    0xc00a0540u
#define OMCID_IOC_GPE_MAC_FILTER_DELETE 0xc00a0541u
#define OMCID_IOC_GPE_TABLE_ENTRY_READ  0xc0540504u
#define OMCID_IOC_GPE_AGE_GET           0xc008051du
#define OMCID_IOC_LAN_PORT_802_1X_AUTH_CFG_SET 0x80080725u

#define OMCID_GPE_TBL_SHORT_FWD_MAC 10u

/* ================================================================================ driver structs (DATA) ===== */
struct gpe_mac_mc_port_modify {
	u32 bridge_index;
	u32 port_map_index;
	u32 port_add;
	u32 fid;
	u32 igmp;
	u8  mc_mac[6];
	u8  pad_[2];          /* ours: alignment only, never passed (size 26) */
};
#define OMCID_SZ_MAC_MC_PORT_MODIFY 26u
struct gpe_mac_filter_io {
	u32 index;
	u8  mac[6];
	u8  pad_[2];          /* ours: alignment; the driver's 8-B reply fits in 12 */
};
#define OMCID_SZ_MAC_FILTER_IN 10u
/* LAN_PORT_802_1X_AUTH_CFG_SET in (8 B; our drv_onu_gpe.c lan_port_802_1x_auth_cfg_set: i[0] lport, i[1] state) */
struct lan_port_802_1x_auth_cfg {
	u32 lport;
	u32 state;
};
#define SFM_MAC_LOW            0,  0, 0xffffffffu
#define SFM_KEY_CODE           1, 28, 0xfu
#define SFM_BRIDGE_INDEX       1, 24, 0x7u
#define SFM_MAC_HIGH           1,  0, 0xffffu
#define SFM_DYNAMIC_EN         2, 10, 0x1u
#define SFM_BRIDGE_PORT_INDEX  2,  0, 0x7fu
#define SFM_VALID              3, 31, 0x1u
#define BP_EGRESS_FILTER_MASK  1, 16, 0x3ffu
#define BP_DA_FILTER_POINTER   2,  8, 0xffu
#define BP_SA_FILTER_POINTER   2,  0, 0xffu
#define BP_DA_FILTER_MODE      3, 23, 0x3u
#define BP_SA_FILTER_MODE      3, 21, 0x3u

/* ================================================================================ omcid_api_misc.c ========== */
int omci_api_mac_mc_port_modify(struct omci_ctx *ctx, u32 bridge_idx, u32 slot, u32 port_add, u32 igmp, const u8 mac[6]);
u32  omcid_bridge_iphost_list_get(void);
void omcid_bridge_iphost_list_set(u32 v);
int  omcid_bridge_iphost_follow(struct omci_ctx *ctx, struct mib *mib);
int omci_api_mac_bridge_port_filter_preassign_table_update(struct omci_ctx *ctx, u16 me_id, const u8 f[10]);
int omci_api_mac_bridge_port_filter_preassign_table_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_mac_bridge_port_filter_table_entry_add(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
						     u32 *list_out);
int omci_api_mac_bridge_port_filter_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 list_in, const u8 mac[6],
							u32 *list_out);
int omci_api_mac_bridge_port_filter_assign(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id, u32 list_id, u8 is_sa,
					   u8 mode);
#define OMCID_BRIDGE_TABLE_ROWS 1024u
int omci_api_mac_bridge_port_bridge_table_data_bridge_table_get(struct omci_ctx *ctx, u16 me_id, u16 bridge_me_id,
								u8 *out, u32 cap, u32 *count);
int omci_api_mac_bridge_port_bridge_table_data_destroy(struct omci_ctx *ctx, u16 me_id);   /* stock: print, 0 */
int omci_api_dotx_port_ext_pkg_pptp_eth_uni_update(struct omci_ctx *ctx, u16 me_id, u8 enable, u8 action,
						   u8 admin_dirs, u16 quiet, u16 server_timeout);
int omci_api_dot1_rate_limiter_update(struct omci_ctx *ctx, u16 me_id);

/* ================================================================================ omcid_me_misc.c =========== */
typedef int (*omcid_uboot_get_fn)(const char *name, char *out, u32 len);
void omcid_misc_set_uboot_get(omcid_uboot_get_fn fn);
bool omcid_misc_read_hook(struct mib *mib, const struct me *me, u8 *data);
u8 omcid_misc_credentials_status(void);

#endif /* OMCID_MISC_H */
