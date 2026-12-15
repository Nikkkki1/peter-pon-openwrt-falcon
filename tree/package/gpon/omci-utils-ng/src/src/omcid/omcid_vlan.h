/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_VLAN_H
#define OMCID_VLAN_H
#include "omcid.h"
#include "omcid_table.h"
#include "base/base.h"

/* ============================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GPE_EXT_VLAN_GET        0xc4140508u
#define OMCID_IOC_GPE_EXT_VLAN_SET        0x84120509u
#define OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET 0x80200514u
#define OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET 0x4020051au
#define OMCID_IOC_GPE_PARSER_CFG_SET      0x8014054bu
#define OMCID_IOC_GPE_PARSER_CFG_GET      0x4014054cu
#define OMCID_IOC_GPE_TAGGING_FILTER_CREATE 0xc118055bu /* GE nr 0x5b, IOWR 280 (out 4 = the new filter index) */
#define OMCID_IOC_GPE_TAGGING_FILTER_DELETE 0x8004055cu
#define OMCID_IOC_GPE_SCE_CONSTANTS_GET   0x40b00524u
#define OMCID_IOC_GPE_SCE_CONSTANTS_SET   0x80b00525u

#define OMCID_GPE_TBL_LAN_PORT    67u
#define OMCID_GPE_SZ_LAN_PORT     32u
#define LP_EXT_VLAN_INCREMENTAL   3, 20, 0x1u
#define LP_EXT_VLAN_ENABLE_EGRESS 3, 15, 0x1u
#define LP_EXT_VLAN_INDEX_EGRESS  3,  8, 0x7fu
#define LP_EXT_VLAN_ENABLE_INGRESS 3, 7, 0x1u
#define LP_EXT_VLAN_INDEX_INGRESS 3,  0, 0x7fu
#define LP_EXT_VLAN_MC_INDEX_EGRESS  2, 19, 0x7fu
#define LP_EXT_VLAN_MC_INDEX_INGRESS 2,  6, 0x7fu
#define LP_EXT_VLAN_MC_EN_INGRESS    3, 31, 0x1u
#define LP_EXT_VLAN_MC_EN_EGRESS     4, 27, 0x1u
#define USG_EXT_VLAN_INCREMENTAL  0, 19, 0x1u
#define USG_EXT_VLAN_ENABLE       0, 15, 0x1u
#define USG_EXT_VLAN_INDEX        0,  8, 0x7fu
#define DSG_EXT_VLAN_ENABLE       2, 20, 0x1u
#define DSG_EXT_VLAN_INDEX        2, 13, 0x7fu
#define BP_TAGGING_FILTER_EGRESS  1,  0, 0x7fu
#define BP_TAGGING_FILTER_INGRESS 2, 16, 0x7fu
#define BP_EGRESS_UNTAGGED_DROP   3,  7, 0x1u
#define BP_TAGGING_EGRESS_EN      3,  6, 0x1u
#define BP_INGRESS_UNTAGGED_DROP  3,  2, 0x1u
#define BP_TAGGING_INGRESS_EN     3,  1, 0x1u

/* ============================================================================================== driver structs */
#define OMCID_EXT_VLAN_BUF        1044u
#define OMCID_EXT_VLAN_RULES      64u
#define OMCID_EXT_VLAN_ENTRIES    128u
#define EV_OFF_INDEX      0u
#define EV_OFF_MAX_VLANS  4u
#define EV_OFF_OUT_TPID   8u     /* u16: extended_vlan_tbl word0 bits 31..16 */
#define EV_OFF_IN_TPID    10u    /* u16: word0 bits 15..0 */
#define EV_OFF_W1         12u    /* word1: valid b31, rule pointer b29..16, dscp pointer b2..0 */
#define EV_OFF_RULE(i)    (16u + 8u * (i))
#define EV_OFF_TREAT(i)   (16u + 512u + 8u * (i))
#define EV_OFF_NUM_VALID  1040u

#define EVA_SIZE 42u
enum {
	EVA_VALID = 0, EVA_DEF = 2, EVA_TWO = 3, EVA_ONE = 4, EVA_ZERO = 5,
	EVA_O_DE_FILTER = 6, EVA_O_DE_EN = 7, EVA_O_REG_TPID = 8, EVA_O_IN_TPID = 9,
	EVA_O_VID = 10 /* u16 */, EVA_O_VID_EN = 12, EVA_O_PRIO = 13, EVA_O_PRIO_EN = 14,
	EVA_I_DE_FILTER = 15, EVA_I_DE_EN = 16, EVA_I_REG_TPID = 17, EVA_I_IN_TPID = 18,
	EVA_I_VID = 20 /* u16 */, EVA_I_VID_EN = 22, EVA_I_PRIO = 23, EVA_I_PRIO_EN = 24,
	EVA_ETY1 = 25, EVA_ETY2 = 26, EVA_ETY3 = 27, EVA_ETY4 = 28, EVA_ETY5 = 29,
	EVA_TB_TPID = 30, EVA_TB_VID = 32 /* u16 */, EVA_TB = 34,
	EVA_TA_TPID = 35, EVA_TA_VID = 36 /* u16 */, EVA_TA = 38,
	EVA_INNER_NOT_GEN = 39, EVA_OUTER_NOT_GEN = 40, EVA_DISCARD = 41
};

/* a ME 171 table's program as its builder issues it, recorded instead of written (omcid_me_vlan.c: the placement's walk and
 * R5's judge, omcid_overlay.h omcid_ev_prog_*): the upstream and downstream actions in issue order */
struct omcid_ev_prog { u32 nus, nds; u8 us[OMCID_EXT_VLAN_RULES][EVA_SIZE], ds[OMCID_EXT_VLAN_RULES][EVA_SIZE]; };

/* the OMCI filter as the vendor's rule matcher sees it: the 16-byte RX VLAN table row split into 14 values */
enum {
	EVF_O_PRIO, EVF_O_VID, EVF_O_TPID, EVF_I_PRIO, EVF_I_VID, EVF_I_TPID, EVF_ETYPE,
	EVF_T_REMOVE, EVF_T_O_PRIO, EVF_T_O_VID, EVF_T_O_TPID, EVF_T_I_PRIO, EVF_T_I_VID, EVF_T_I_TPID, EVF_NUM
};

static inline u32 omci_ext_vlan_key(u16 class_id, u16 me_id) { return (u32)class_id << 16 | me_id; }

/* ====================================================================== the ext-VLAN omci_api layer (PURE) ======
 * Return OMCI_API_SUCCESS (0), OMCI_API_ERROR (-1), OMCI_API_NOT_FOUND (-2) or an ioctl's -errno. */
void omci_vlan_api_reset(struct omci_ctx *ctx);   /* the group's maps + held DSCP references back to empty */
int omci_api_ext_vlan_idx_get(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx);
int omci_api_ext_vlan_delete(struct omci_ctx *ctx, u32 idx);
int omci_api_ext_vlan_rule_clear(struct omci_ctx *ctx, u8 ds, u32 idx);
int omci_api_ext_vlan_rule_delete(struct omci_ctx *ctx, u32 key, u8 ds, u32 rule);
int omci_api_ext_vlan_filter2action(struct omci_ctx *ctx, u8 ds_mode, const u32 f[EVF_NUM], u8 ds[EVA_SIZE], u8 us[EVA_SIZE]);
int omci_api_ext_vlan_action_add(struct omci_ctx *ctx, u32 key, u8 ds, u32 entry, const u8 a[EVA_SIZE]);
int omci_api_ext_vlan_find_rule(const u32 f[EVF_NUM]);
int omci_api_ext_vlan_rules_open(struct omci_ctx *ctx, u32 key, u8 ds, u32 k, u32 *idx);
int omci_api_ext_vlan_rules_close(struct omci_ctx *ctx, u32 key, u8 ds, u32 k);
/* the owner's rows merged into ME 78 inst's own table (omcid_me_vlan.c vtocd_update): true = a merge is in force,
 * *rows the owner's rows it holds, *rc the last merge's result (0 = written) */
bool omcid_me78_merged(u16 inst, u32 *rows, int *rc);
int omci_api_lan_port_ext_vlan_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				   u8 ingress_idx, u8 incremental);
int omci_api_us_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx, u8 incremental);
int omci_api_ds_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx);
u8   omci_api_dscp_profile_create(struct omci_ctx *ctx, const u8 map[24]);
void omci_api_dscp_profile_delete(struct omci_ctx *ctx, u8 profile);
int  omci_api_dscp_profile_add(struct omci_ctx *ctx, u8 profile);

int omci_api_ext_vlan_cfg_data_update(struct omci_ctx *ctx, u8 assoc, u16 me_id, u16 ptr, u16 in_tpid, u16 out_tpid,
				      const u8 dscp_map[24], u8 ds_mode);
int omci_api_ext_vlan_cfg_data_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_ext_vlan_tag_oper_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 entry, u8 ds_mode);
int omci_api_ext_vlan_tag_oper_table_clear(struct omci_ctx *ctx, u16 me_id, u8 ds_mode);
/* the forward operation's TCI mask (the return) and flag byte (*flags; NULL = not wanted) from the update's own
 * table (two by OMCC version: omcc_mask bit 0x380): flags bit 2 untagged frames pass, 3 / 4 ingress / egress filtering, 5
 * pass on a list match, 6 tagged frames dropped, 7 tagged frames passed. PURE */
u16 omcid_tf_op_mask(u8 fwd_op, u32 omcc_mask, u8 *flags);
int omci_api_vlan_tagging_filter_data_update(struct omci_ctx *ctx, u16 me_id, const u8 *tci_be, u8 count, u8 fwd_op,
					     u32 omcc_mask);
int omci_api_vlan_tagging_filter_data_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_vlan_tagging_operation_conf_data_update(struct omci_ctx *ctx, u16 me_id, u8 us_mode, u16 us_tci,
						     u8 ds_mode, u8 assoc, u16 ptr);
int omci_api_vlan_tagging_operation_conf_data_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_sce_common_ip_handling(struct omci_ctx *ctx, u8 en);

bool omci_olt_vendor_is(struct omci_ctx *ctx, const char *four);

/* the ME 171 group state (omcid_me_vlan.c) */
#define OMCID_EV_INST_MAX  16u


#endif
