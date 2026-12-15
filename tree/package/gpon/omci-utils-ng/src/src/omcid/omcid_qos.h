/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_QOS_H
#define OMCID_QOS_H
#include "omcid.h"
#include "base/base.h"

/* ================================================================================ ioctl ids (DATA) ========== */
#define OMCID_IOC_GPE_STATUS_GET           0x40140403u /* GE nr 0x03, gpe_status 20 B */
#define OMCID_IOC_GPE_EQUEUE_CREATE        0x800c0407u
#define OMCID_IOC_GPE_EQUEUE_DELETE        0x80040408u /* GE nr 0x08, gpe_equeue 4 B */
#define OMCID_IOC_GPE_EQUEUE_CFG_SET       0x80400409u /* GE nr 0x09, gpe_equeue_cfg 64 B: issued only once per priority-queue create / update, after a CFG_GET of the same queue, as the vendor's daemon does */
#define OMCID_IOC_GPE_EQUEUE_CFG_GET       0xc040040au /* GE nr 0x0a, in 4 / out 64 */
#define OMCID_IOC_GPE_SCHED_CFG_SET        0x800c040eu /* GE nr 0x0e, gpe_scheduler_cfg 12 B */
#define OMCID_IOC_GPE_SCHED_CFG_GET        0xc00c040fu /* GE nr 0x0f, in 4 / out 12 */
#define OMCID_IOC_GPE_METER_CREATE         0x40040410u /* GE nr 0x10, gpe_meter 4 B out */
#define OMCID_IOC_GPE_METER_DELETE         0x80040411u /* GE nr 0x11, gpe_meter 4 B */
#define OMCID_IOC_GPE_METER_CFG_SET        0x801c0412u /* GE nr 0x12, gpe_meter_cfg 28 B */
#define OMCID_IOC_GPE_SCHED_CREATE         0x8024041fu /* GE nr 0x1f, gpe_sched_create 36 B */
#define OMCID_IOC_GPE_SCHED_DELETE         0x80040420u /* GE nr 0x20, gpe_scheduler_idx 4 B */
#define OMCID_IOC_GPE_TBS_CFG_SET          0x801c0422u /* GE nr 0x22, gpe_token_bucket_shaper_cfg 28 B */
#define OMCID_IOC_GPE_TBS_CREATE           0x80080446u /* GE nr 0x46, gpe_token_bucket_shaper 8 B */
#define OMCID_IOC_GPE_TBS_DELETE           0x80080447u /* GE nr 0x47, gpe_token_bucket_shaper 8 B */
#define OMCID_IOC_GPE_EQUEUE_GET           0xc00c044au /* GE nr 0x4a, in 4 / out gpe_equeue_create 12 */
#define OMCID_IOC_GPE_SCHED_GET            0xc024044bu /* GE nr 0x4b, in 4 / out gpe_sched_create 36 */
#define OMCID_IOC_GPE_EQUEUE_PATH_GET      0xc1380455u /* GE nr 0x55, in 4 / out gpe_equeue_path 312 */
#define OMCID_IOC_GPE_EGRESS_PORT_ENABLE   0x80040462u /* GE nr 0x62, gpe_epn 4 B */
#define OMCID_IOC_GPE_SCE_CONSTANTS_GET    0x40b00524u /* GE TABLE nr 0x24, gpe_sce_constants 176 B */
#define OMCID_IOC_GPE_SCE_CONSTANTS_SET    0x80b00525u /* GE TABLE nr 0x25, 176 B */
#define OMCID_IOC_GPE_ANI_EXC_CFG_SET      0x800c0545u /* GE TABLE nr 0x45, gpe_ani_exception_cfg 12 B */
#define OMCID_IOC_GPE_ANI_EXC_CFG_GET      0xc00c0546u /* GE TABLE nr 0x46, in 4 / out 12 */
#define OMCID_IOC_GPE_EXC_PROFILE_CFG_SET  0x800c0549u /* GE TABLE nr 0x49, gpe_exception_profile_cfg 12 B */
#define OMCID_IOC_GPE_EXC_PROFILE_CFG_GET  0xc00c054au /* GE TABLE nr 0x4a, in 4 / out 12 */

#define OMCID_GPE_TBL_US_GEM_PORT_ID 33u

/* constants (DATA) */
#define OMCID_SCHED_INDEX_TCONT      93u
#define OMCID_SCHED_DS_TBS           67u
#define OMCID_SCHED_DS_TBS_ID        128u
#define OMCID_TBS_DS_INPUT           0x218u
#define OMCID_TBS_DRIVER_FIRST       64u
#define OMCID_TBS_DRIVER_LAST        66u
#define OMCID_UNI3_EGRESS_PORT       67u
#define OMCID_EQ_RESERVATION_THR     40u
#define OMCID_TD_RATE_MAX            312500000u /* CIR/PIR bound — 2.5 Gbit/s in bytes/s */
#define OMCID_TD_BURST_MAX           0x000fffffu/* CBS/PBS bound */
#define OMCID_TBS_CLEAN_RATE         312500000u /* shaper_clean cir/pir */
#define OMCID_TBS_CLEAN_BURST        16000000u  /* shaper_clean cbs/pbs */
#define OMCID_EXC_PROFILE_GEM        5u         /* the GEM ports' exception profile, both directions */
#define OMCID_EXC_IGMP_MLD           0x00800000u/* the mcc exception bit */
#define OMCID_API_NOT_AVAIL          (-3)       /* DATA: the `-3` the colour-marking / port-map helpers return */

/* ============================================================================= driver structs (DATA: DWARF) == */
struct gpe_equeue_create {     /* 12 B (also FIO_GPE_EGRESS_QUEUE_GET's output) */
	u32 index;
	u32 egress_port_number;
	u32 scheduler_input;
};
struct gpe_equeue_cfg {        /* 64 B */
	u32 index, enable, sbin_enable, weight, wred_enable, avg_weight, size, reservation_threshold;
	u32 drop_threshold_red, drop_threshold_green_max, drop_threshold_green_min;
	u32 drop_threshold_yellow_max, drop_threshold_yellow_min;
	u32 drop_probability_green, drop_probability_yellow, coloring_mode;
};
struct gpe_equeue_path_level { /* 32 B */
	u32 sbid, leaf, sie, sit, iwgt, qsid, soe, lvl;
};
struct gpe_equeue_path {       /* 312 B */
	u32 lvl, sbid, qe, epn, omid, epe;
	struct gpe_equeue_path_level info[9];
};
struct gpe_sched_create {      /* 36 B (also FIO_GPE_SCHEDULER_GET's output) */
	u32 index, use_tcont, level, scheduler_id, port_idx, connected_scheduler_index, use_regular;
	u32 scheduler_policy, priority_weight;
};
struct gpe_scheduler_cfg {     /* 12 B */
	u32 index, output_enable, weight;
};
struct gpe_meter_cfg {         /* 28 B */
	u32 index, cir, pir, cbs, pbs, color_aware, mode;
};
struct gpe_token_bucket_shaper_cfg { /* 28 B */
	u32 index, enable, mode, cir, pir, cbs, pbs;
};
struct gpe_token_bucket_shaper {     /* 8 B */
	u32 index, tbs_scheduler_block_input;
};
struct gpe_exception_profile_cfg {   /* 12 B */
	u32 exception_profile, ingress_exception_mask, egress_exception_mask;
};
struct gpe_ani_exception_cfg {       /* 12 B */
	u32 gem_port_index, ds_exception_profile, us_exception_profile;
};
#define OMCID_SCE_CONSTANTS_WORDS   44u  /* gpe_sce_constants, 176 B */
#define OMCID_SCE_ANI_PCP_EN_WORD   28u

/* table-entry fields this group adds ({data word, shift, mask} from OUR DWARF, as omcid.h) */
#define USG_EGRESS_QUEUE_INDEX  0,  0, 0xffu
#define USG_METER_EN            0, 31, 0x1u
#define USG_METER_ID            1,  0, 0x1ffu
#define DSG_METER_EN            2,  9, 0x1u
#define DSG_METER_ID            2,  0, 0x1ffu
#define DSG_QUEUE_SEL_MODE      3, 21, 0x1u
#define DSG_EGRESS_QUEUE_OFF    3,  3, 0x7u

/* ================================================================================= the group's maps ========== */
enum omci_qos_map { QOS_MAP_TCONT, QOS_MAP_GEMCTP, QOS_MAP_DS_METER, QOS_MAP_US_METER, QOS_MAP_PQ_TBS };
int  omci_qos_map_index_get(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 *idx);
int  omci_qos_map_explicit(struct omci_ctx *ctx, enum omci_qos_map t, u32 id, u32 idx);
int  omci_qos_map_id_remove(struct omci_ctx *ctx, enum omci_qos_map t, u32 id);

/* ========================================================================= daemon options / MIB reads ======== */
u32  omcid_omcc_mask(const struct omci_ctx *ctx);
bool omcid_omcc_isset(const struct omci_ctx *ctx, u32 attr_omcc_mask);
bool omcid_iop_isset(const struct omci_ctx *ctx, u32 mask);
u8   omcid_traffic_management_opt(struct omci_ctx *ctx);   /* ONU-G (256,0) attr 4, read through the MIB */

#define OMCID_TD_KBIT_MAX    2500000u     /* the largest rate a kbit/s reading allows: x125 = 312,500,000 B/s (OMCID_TD_RATE_MAX,
					   * 2.5 Gbit/s), above every GPON line rate */
enum { OMCID_TDU_BY_DEFAULT = 0, OMCID_TDU_BY_MODEL, OMCID_TDU_BY_LINE, OMCID_TDU_BY_OWNER };
enum {
	OMCID_TDU_WHY_DEFAULT = 0,     /* nothing tells: G.988's bytes per second */
	OMCID_TDU_WHY_STATED,          /* the owner's or the model's mask (bit 0x10) */
	OMCID_TDU_WHY_HUAWEI_KBIT,     /* a Huawei OLT, OMCC 0x80, ONU-G HWTC, no rate above OMCID_TD_KBIT_MAX: kbit/s */
	OMCID_TDU_WHY_HUAWEI_OMCC,     /* a Huawei OLT, OMCC 0x85 or 0xA0 (recorded): bytes per second */
	OMCID_TDU_WHY_HUAWEI_OMCC_OPEN,/* a Huawei OLT, an OMCC version no line shows (0x81-0x84, …): bytes per second, OPEN */
	OMCID_TDU_WHY_HUAWEI_VENDOR,   /* a Huawei OLT, OMCC 0x80, another ONU-G vendor id: bytes per second (PTIN recorded) */
	OMCID_TDU_WHY_OTHER_OLT,       /* an OLT of another maker: bytes per second */
	OMCID_TDU_WHY_TOO_LARGE,       /* a rate above OMCID_TD_KBIT_MAX: bytes per second */
};
struct omcid_td_unit {
	bool kbit;                     /* CIR / PIR read as kbit/s (x125) */
	u8   by, why;                  /* OMCID_TDU_BY_* / OMCID_TDU_WHY_* */
	bool olt_known;                /* the OLT named a vendor id this MIB session (omcid_olt_named) */
	u8   olt[4];                   /* that vendor id */
	u8   onu[4];                   /* ONU-G attribute 1 as the OLT reads it */
	u8   omcc;                     /* ONU2-G attribute 2 as the OLT reads it */
	u32  largest;                  /* the largest CIR / PIR of the MIB's descriptors, as sent */
};
/* THE RULE (pure): what the line shows — *why one of HUAWEI_KBIT / HUAWEI_OMCC / HUAWEI_OMCC_OPEN / HUAWEI_VENDOR / OTHER_OLT /
 * TOO_LARGE, or DEFAULT when nothing tells (no OLT named, no rate too large for kbit/s). true = kbit/s */
bool omcid_td_unit_rule(bool olt_known, const u8 *olt, u8 omcc, const u8 *onu, u32 largest, u8 *why);
/* the decision for ctx / mib (the precedence above); extra = a descriptor not yet in mib's list (NULL: none) */
void omcid_td_unit_decide(struct omci_ctx *ctx, struct mib *mib, const struct me *extra, struct omcid_td_unit *u);
/* decide again; a changed unit re-programs every ME 280 of mib (an OLT-G Set, the CLI's ims) */
void omcid_td_unit_refresh(struct omci_ctx *ctx, struct mib *mib);
const struct omcid_td_unit *omcid_td_unit_now(void);   /* the decision the descriptors were last programmed under (all zero =
							* bytes per second, by default, after a MIB build or reset) */
u32  omcid_td_kbit(u32 rate, bool kbit);               /* a rate as programmed, in kbit/s (bytes/s x 8 / 1000, rounded down) */
const char *omcid_td_unit_by_name(u8 by);              /* owner | line | model | default */
const char *omcid_td_unit_why_name(u8 why);            /* the word of a why */
/* one line, English: why the unit is what it is (omcid.json / the Service Map `text`; the page shows it) — into out */
void omcid_td_unit_text(const struct omcid_td_unit *u, char *out, u32 cap);
struct omcid_rb_ops;
void omcid_td_unit_render(const struct omcid_rb_ops *rb, const char *name);   /* the `td_unit` table; null before a decision */

/* ================================================================================== omci_api: TD (280) ====== */
int omci_api_traffic_descriptor_update(struct omci_ctx *ctx, u16 me_id, u32 cir, u32 pir, u32 cbs, u32 pbs,
				       u8 color_mode, u8 ingress_color_marking, u8 egress_color_marking, u8 meter_type);
int omci_api_traffic_descriptor_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_traffic_descriptor_get(struct omci_ctx *ctx, u32 td_idx, struct omci_qos_td *out);
int omci_api_traffic_descriptor_meter_attach(struct omci_ctx *ctx, u32 td_idx, u8 meter_idx);
int omci_api_traffic_descriptor_meter_detach(struct omci_ctx *ctx, u8 meter_idx);
int omci_api_traffic_descriptor_shaper_attach(struct omci_ctx *ctx, u32 td_idx, u8 shaper_idx);
int omci_api_traffic_descriptor_shaper_detach(struct omci_ctx *ctx, u32 td_idx);
int omci_api_shaper_set(struct omci_ctx *ctx, u32 td_idx, u32 shaper_idx);
int omci_api_shaper_clean(struct omci_ctx *ctx, u32 td_idx);
int omci_api_meter_create(struct omci_ctx *ctx, u32 *meter_idx);
int omci_api_meter_delete(struct omci_ctx *ctx, u8 meter_idx);
int omci_api_meter_set(struct omci_ctx *ctx, u16 meter_idx, const struct omci_qos_td *td);

/* ======================================================================== omci_api: scheduler (278) ======== */
int omci_api_traffic_scheduler_create(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight);
int omci_api_traffic_scheduler_update(struct omci_ctx *ctx, u16 me_id, u16 tcont_ptr, u16 sched_ptr, u8 policy,
				      u8 priority_weight);
int omci_api_traffic_scheduler_destroy(struct omci_ctx *ctx, u16 me_id);

/* ================================================================== omci_api: priority queue (277) ========== */
struct omci_pq_params {
	u16 discard_block_cnt_reset_interval;
	u16 discard_block_thr;                  /* attr 5 — idem */
	u8  weight;                             /* attr 8 */
	u16 back_pressure_oper;                 /* attr 9  — passed, unused */
	u32 back_pressure_time;                 /* attr 10 — passed, unused */
	u16 back_pressure_occur_thr;            /* attr 11 — passed, unused */
	u16 back_pressure_clear_thr;            /* attr 12 — passed, unused */
	u16 green_min, green_max, yellow_min, yellow_max;   /* attr 13, OMCI units */
	u8  prob_green, prob_yellow;            /* attr 14 */
	u8  avg_coef;                           /* attr 15 */
	u8  dpcm;                               /* attr 16, drop precedence colour marking */
};
int omci_api_priority_queue_create(struct omci_ctx *ctx, u16 me_id, u32 related_port, u16 sched_ptr,
				   const struct omci_pq_params *p);
int omci_api_priority_queue_update(struct omci_ctx *ctx, u16 me_id, const struct omci_pq_params *p);
int omci_api_priority_queue_destroy(struct omci_ctx *ctx, u16 me_id);
int omci_api_priority_queue_alloc_size_get(struct omci_ctx *ctx, u16 me_id, u16 *size);
int omci_api_priority_scale_get(struct omci_ctx *ctx, u32 *scale);
int omci_api_priority_queue_drop_precedence_color_marking_set(struct omci_ctx *ctx, u8 dir, u8 lan, u8 cm);
int omci_api_uni2lan(struct omci_ctx *ctx, u16 uni_me_id, u8 *lport);
int omci_api_lport2port(struct omci_ctx *ctx, u8 lport, u8 *pport);

/* ======================================================== omci_api: T-CONT legs (group 1 deferred) ========== */
int omci_api_tcont_set(struct omci_ctx *ctx, u16 me_id, u16 alloc_id);
int omci_api_tcont_delete(struct omci_ctx *ctx, u16 me_id);

/* ====================================================== omci_api: GEM-port legs (group 1 deferred) ========== */
int omci_api_gem_port_us_add(struct omci_ctx *ctx, u16 gpix, u8 egress_queue_index);
int omci_api_gem_port_us_delete(struct omci_ctx *ctx, u16 gpix);
int omci_api_gem_port_ds_delete(struct omci_ctx *ctx, u16 gpix);
int omci_api_gem_port_ds_ingress_color_marking_set(struct omci_ctx *ctx, u16 gpix, u8 marking);
int omci_api_gem_port_ds_prio_selection_modify(struct omci_ctx *ctx, u16 gpix, u8 enable, u16 prio);
int omci_api_ani_exception_setup(struct omci_ctx *ctx, u8 gpix, u32 dir, u8 profile, u32 ing_set, u32 ing_clr,
				 u32 eg_set, u32 eg_clr);
int omci_api_gemport_meter_add(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id, u16 td_ptr);
int omci_api_gemport_meter_delete(struct omci_ctx *ctx, u32 dir, u16 gpix, u16 me_id);
int omci_api_gem_port_shaper_add(struct omci_ctx *ctx, u16 gpix, u16 queue_ptr, u16 td_ptr);
int omci_api_gemport_shaper_delete(struct omci_ctx *ctx, u16 gpix, u16 td_ptr);
int omci_api_ani_pcp_set(struct omci_ctx *ctx, u8 enable);
/* the full 7.5.1 GEM-CTP destroy (group 1's 3-argument prototype in omcid.h forwards here with td_ptr 0xffff) */
int omci_api_gem_port_network_ctp_destroy(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 us_td_ptr);

/* ===================================================== omci_api: MAC bridge port meters (group 2 legs) ====== */
int omci_api_bridge_port_meter_attach(struct omci_ctx *ctx, u32 td_idx, u16 me_id, bool ingress, u32 *meter_idx);

/* ======================================================================== ME level (omcid_me_qos.c) ========= */
enum omci_result omcid_qos_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);
void omcid_qos_shutdown_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me);   /* the me_class.shutdown_ex form */
enum omci_result omcid_tcont_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);    /* omcid_me_datapath.c */
enum omci_result omcid_gemctp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);   /* omcid_me_datapath.c */
enum omci_result omcid_gemctp_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
/* THE UPSTREAM QUEUE OF A GEM PORT (omcid_me_datapath.c): the priority-queue pointer the module hands the driver for the GEM
 * port on CTP me (ME 268), by the traffic management option the module runs, the direction and the two pointers — read by the
 * programming (take true: option 1's allocator takes a queue) and by the Service Map (take false: read only). *pq = that
 * pointer (unchanged on NONE). Above OMCID_USQ_DOWN = an upstream queue */
enum omcid_usq {
	OMCID_USQ_NONE,          /* option 1's allocator has no queue for it */
	OMCID_USQ_DOWN,          /* the direction carries no upstream traffic (no upstream row is written) */
	OMCID_USQ_STORED,        /* attr 4 as the OLT wrote it */
	OMCID_USQ_ALLOC,         /* option 1, both directions: the allocator's queue */
	OMCID_USQ_TCONT_FIRST,   /* option 2, both directions, attr 4 == attr 2: the T-CONT's first upstream queue */
	OMCID_USQ_CARRIED
};
enum omcid_usq omcid_gemctp_us_queue(struct omci_ctx *ctx, struct mib *mib, const struct me *me, bool take, u16 *pq);

#endif /* OMCID_QOS_H */
