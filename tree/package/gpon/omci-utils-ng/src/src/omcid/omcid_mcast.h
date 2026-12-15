/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_MCAST_H
#define OMCID_MCAST_H
#include "omcid.h"
#include "omcid_table.h"
#include "omcid_mcc.h"
#include "omcid_rows.h"
#include "base/base.h"

/* ============================================================================================ ioctl ids (DATA) */
#define OMCID_IOC_GPE_IPV4_MC_PORT_ADD       0x8014052cu
#define OMCID_IOC_GPE_IPV4_MC_PORT_DELETE    0x8014052du
#define OMCID_IOC_GPE_IPV4_MC_PORT_ACTIVITY  0xc014052fu
#define OMCID_IOC_GPE_IPV4_MC_FILTER_ADD     0x80c00530u
#define OMCID_IOC_GPE_IPV6_MC_PORT_ADD       0x80200536u
#define OMCID_IOC_GPE_IPV6_MC_PORT_DELETE    0x80200537u
#define OMCID_IOC_GPE_IPV6_MC_FILTER_ADD     0x80cc0539u
#define OMCID_IOC_GPE_IPV6_MC_PORT_ACTIVITY  0xc020053au
#define OMCID_IOC_GPE_VLAN_FID_ADD           0xc0040529u
#define OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET 0x80140543u
#define OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_GET 0xc0140544u
#define OMCID_IOC_GPE_METER_CFG_GET          0xc01c0413u
/* the meter and SCE-constant ids come from omcid_qos.h / omcid_vlan.h (the same GE() ids) */

#define OMCID_MCC_EXC_INDEX  23u
#define OMCID_MCC_EXC_QUEUE  176u

/* ============================================================================================ ME data layouts (DATA) */
/* 281 Multicast GEM interworking TP: 48 B */
#define MGI_D_CTP        0   /* attr 1, 2 B */
#define MGI_D_IWOPT      2   /* attr 2, 1 B */
#define MGI_D_OPSTATE    8
#define MGI_D_V4ROW     12   /* attr 9, 12 B: GEM port id 2, secondary index 2, range start 4, range stop 4 */
#define MGI_D_V6ROW     24   /* attr 10, 24 B: GEM 2, secondary 2, start LSB 4, stop LSB 4, the 12 MSBs */
#define MGI_SIZE        48
/* 309 Multicast operations profile: 89 B */
#define MOP_D_VERSION    0
#define MOP_D_FUNCTION   1
#define MOP_D_IMMLEAVE   2
#define MOP_D_US_TCI     3   /* 2 B */
#define MOP_D_US_CTRL    5
#define MOP_D_US_RATE    6   /* 4 B */
#define MOP_D_DACL      10   /* 24 B */
#define MOP_D_SACL      34   /* 24 B */
#define MOP_D_LGL       58   /* 10 B */
#define MOP_D_ROBUST    68
#define MOP_D_QUERIER   69   /* 4 B */
#define MOP_D_QI        73   /* 4 B, seconds */
#define MOP_D_QMRT      77   /* 4 B, tenths */
#define MOP_D_LMQI      81   /* 4 B, tenths */
#define MOP_D_UNAUTH    85
#define MOP_D_DS_TCI    86   /* 3 B: control, TCI */
#define MOP_SIZE        89
#define MOP_ROW         24u
/* 65531 Extended multicast operations profile: 119 B (ACL rows 30 B, lost groups 16 B, querier 16 B) */
#define EMOP_D_DACL     10   /* 30 B */
#define EMOP_D_SACL     40   /* 30 B */
#define EMOP_D_LGL      70   /* 16 B */
#define EMOP_D_ROBUST   86
#define EMOP_D_QUERIER  87   /* 16 B */
#define EMOP_D_QI      103
#define EMOP_D_QMRT    107
#define EMOP_D_LMQI    111
#define EMOP_D_UNAUTH  115
#define EMOP_D_DS_TCI  116
#define EMOP_SIZE      119
#define EMOP_ROW        30u
#define MSC_D_TYPE       0
#define MSC_D_MOP        1   /* 2 B */
#define MSC_D_MAXGRP     3   /* 2 B */
#define MSC_D_MAXBW      5   /* 4 B */
#define MSC_D_BWENF      9
#define MSC_D_PKG       10   /* 20 B: control 2, VID(UNI) 2, max groups 2, max bandwidth 4, MOP ptr 2, reserved 8 */
#define MSC_D_PREVIEW   30   /* 22 B: attribute 7 Allowed preview groups table (one row's image; no rows are kept) */
#define MSC_SIZE        52
#define MSC_ROW         20u
/* 311 Multicast subscriber monitor: 95 B */
#define MSM_D_TYPE       0
#define MSM_D_CURBW      1
#define MSM_D_JOINS      5
#define MSM_D_BWEXC      9
#define MSM_SIZE        95

#define OMCID_MC_INST_BASE    8u    /* instances per multicast class held in the static part (was the bound: OMCID_MC_INST_MAX) */
/* the key spaces that bound a table now (INFERENCE from the row formats — a Set REPLACES the row of its key): 281 rows are keyed by
 * (GEM port id, secondary index), 32 bits — only memory bounds them; 310 package rows by a 10-bit key (1,024) */
#define OMCID_MSC_PKG_KEYS 1024u    /* 310: the 10-bit row key (byte 0 bits 1..0, byte 1) */
#define OMCID_MOP_KEYS      16384u  /* 309, non-extended rows: the 14-bit row key (byte 0 bits 5..0, byte 1) */
#define OMCID_MOP_EXT_KEYS   1024u  /* 309, OMCC 0x300 rows: the 10-bit row key (byte 0 bits 1..0, byte 1) */
#define OMCID_EMOP_KEYS       512u  /* 65531: the 9-bit row key (byte 0 bit 0, byte 1) */
#define OMCID_MCAST_ERR_MEM  (-4)
#define OMCID_MCAST_ERR_INVAL (-14)
#define OMCID_MCAST_ERR_DRV  (-13)  /* OMCI_ERROR_DRV ("DRV ERR(%d) ...") */
#define OMCID_MCAST_ERR_ATTR (-7)   /* OMCI_ERROR_INVALID_ME_ATTR (tbl_copy of a non-table attribute) */

struct omci_mop_node { u8 part[3][24]; u8 have[3]; };
struct omci_emop_node { u8 part[4][30]; };

struct omci_mgi_inst {    /* 281: two lists, IPv4 and IPv6 */
	bool used; u16 me_id;
	u32 n4, n6;
	u8 (*v4)[12];
	u8 (*v6)[24];
	struct omcid_rows v4mem, v6mem;   /* their storage (omcid_rows.h): given back when the list empties or the ME goes */
};
struct omci_mop_inst {    /* 309: the DACL and SACL lists and the refresh timer */
	bool used; u16 me_id;
	u32 nd, ns;                 /* nodes per list */
	u32 rows_d, rows_s;         /* stock's "rows num": row parts held (the tbl_copy size is rows * 24) */
	bool timer;                 /* the 1-s subscriber-refresh timer is pending */
	u64 timer_due;
	struct omci_mop_node *d, *s;      /* nd / ns nodes, in list order (= dmem.p / smem.p; NULL while empty) */
	struct omcid_rows dmem, smem;     /* their storage (omcid_rows.h): given back when the list is cleared or the ME deleted */
};
struct omci_emop_inst {   /* 65531: the DACL and SACL lists and a timer */
	bool used; u16 me_id;
	u32 nd, ns;
	bool timer;
	u64 timer_due;
	struct omci_emop_node *d, *s;     /* as 309's */
	struct omcid_rows dmem, smem;
};
struct omci_msc_inst {    /* 310: the LAN port (-1 none) and a list */
	bool used; u16 me_id;
	s32 lan;
	u32 n;
	u8 (*pkg)[20];
	struct omcid_rows pkgmem;
	/* what the last msc_update programmed into the LAN port's multicast ext-VLAN — tags = it ran
	 * past the profile lookup (a profile, no ZTE ME 65282), owner = the controls were the placement's (the owner's TV choice,
	 * omcid_place_mc_tags) instead of the profile's, rc = omci_api_mcast_ext_vlan_set's answer */
	bool tags, owner;
	u8 us_ctrl, ds_ctrl;
	u16 us_tci, ds_tci;
	int rc;
	bool bound;
};

/* the MCC's view of the ME tables (omcid_me_mcast.c): pointers into the group state, NULL when the ME has none.
 * These replace the vendor daemon's per-class table iterators for the MCC (the ops slot below returns the same rows). */
const struct omci_mgi_inst  *omci_mcast_mgi(u16 me_id);
const struct omci_mop_inst  *omci_mcast_mop(u16 me_id);
const struct omci_emop_inst *omci_mcast_emop(u16 me_id);
const struct omci_msc_inst  *omci_mcast_msc(u16 me_id);

struct omci_mcast_tbl_ops {
	u32 data_size;
	const void *(*get)(const struct me *me, const void *prev);
};

/* ========================================================================== the omci_api layer (omcid_api_mcast.c)
 * Return OMCI_API_SUCCESS (0) or < 0 (OMCI_API_ERROR / OMCI_API_NOT_FOUND / an ioctl's -errno), as the other groups. */
int omci_api_multicast_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 ctp_ptr);
int omci_api_multicast_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_multicast_gem_interworking_tp_mc_addr_add(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx,
						       u32 start, u32 stop);
int omci_api_multicast_gem_interworking_tp_mc_addr_remove(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 sec_idx);
int omci_api_gem_interworking_tp_op_state_get(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 *state);
int omci_mcast_map22_get(u16 mc_iwtp_me_id, u32 *ctp_me_id);
int omci_api_ani_exception_meter_create(struct omci_ctx *ctx);
int omci_api_ani_exception_meter_reset(struct omci_ctx *ctx);
int omci_api_ani_exception_meter_rate_update(struct omci_ctx *ctx, u32 rate);
int omci_api_ani_exception_meter_adopt(struct omci_ctx *ctx);
bool omci_api_ani_exception_meter_avail(u32 *idx);   /* the record (tests, the state audit): available, its meter index */
/* upstream control 4 = the outer tag of the router's IGMP / MLD frames removed — no G.988 control
 * (attribute 5 has 0-3); the owner's TV choice needs it where the OLT expects the joins untagged and the router sends them tagged */
#define OMCID_MC_US_STRIP 4u
int omci_api_mcast_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u16 us_tci, u8 ds_ctrl, u16 ds_tci);
int omci_api_mcast_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan);
/* the pair READ BACK from the LAN port's row — 1 = its four fields are what the set above with these
 * controls leaves for key 309 << 16 | me_id (the pair is this subscriber's), 0 = not, < 0 = the row could not be read */
int omci_api_mcast_ext_vlan_check(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 us_ctrl, u8 ds_ctrl);
int omci_api_mcast_zte_ext_vlan_clear(struct omci_ctx *ctx, u16 me_id, u16 lan);
int omci_api_mcast_zte_ext_vlan_set(struct omci_ctx *ctx, u16 me_id, u16 lan, u8 ctrl, u8 n, const u8 *rows);
int omci_api_lan_port_ext_vlan_mc_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				      u8 ingress_idx);
int omci_api_lan_port_ext_vlan_mc_egress_set(struct omci_ctx *ctx, u32 lan, u8 en, u8 idx);
void omci_api_mcast_reset(void);   /* map 22 + the ANI exception meter state back to empty (process start / tests) */

int omci_api_ext_vlan_idx_release(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx);
/*... its read-only look-up: the index mapped for (key, dir), nothing created; OMCI_API_NOT_FOUND = none */
int omci_api_ext_vlan_idx_lookup(u32 key, u8 ds, u32 *idx);

void omci_mcast_timers_run(struct omci_ctx *ctx, u64 now_ms);
/* run ME 310 inst's update again with an empty mask (as the profile's refresh timer does: the SACL
 * re-applied, the LAN port's multicast ext-VLAN set again — the TV choice the placement names now), no port reset. 0, or the
 * update's error; -11 no such ME 310 */
int omci_mcast_msc_retag(struct omci_ctx *ctx, struct mib *mib, u16 inst);
void omci_mcast_lan_owner_sync(struct omci_ctx *ctx, struct mib *mib);
int  omci_mcast_port_tv_set(struct omci_ctx *ctx, struct mib *mib, u16 bp, u16 lan, u8 ds_ctrl, u16 ds_tci);
int  omci_mcast_port_tv_clear(struct omci_ctx *ctx);
/* ... the LAN port's PLAIN egress set read back from its row: 1 on, 0 off, < 0 the row could not be read (omcid_api_mcast.c) */
int  omci_api_lan_port_plain_egress_on(struct omci_ctx *ctx, u16 lan);
s64  omci_mcast_timers_next(void);   /* the earliest due time, -1 = none */

#endif
