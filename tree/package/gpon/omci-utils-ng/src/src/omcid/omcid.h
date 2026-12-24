/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_H
#define OMCID_H

#include "base/base.h"
#include "str/str.h"
#include <sys/socket.h>

#define OMCID_IOC_OMCI_SEND    0x87c00424u
#define OMCID_IOC_EVENT_FIFO   0x400802c8u
#define OMCID_IOC_EVENT_ENABLE 0x800402c9u
#define OMCID_IOC_EVENT_GETEN  0x400402cau
#define OMCID_EV_OMCI          4u
#define OMCID_DEV_ONU   "/dev/onu0"
#define OMCID_DEV_OPTIC "/dev/optic0"

#define OMCID_IOC_GPE_CFG_SET      0x80200401u
#define OMCID_IOC_GPE_CFG_GET      0x40200402u
#define OMCID_IOC_GPE_TCONT_CREATE 0x8008041bu
#define OMCID_IOC_GPE_TCONT_SET    0x8010041cu
#define OMCID_IOC_GPE_TCONT_GET    0xc010041du
#define OMCID_IOC_GPE_TCONT_DELETE 0x8004041eu  /* DATA: abi751 GPE nr 0x1e, IOW, tcont_idx 4 B */
#define OMCID_IOC_GPE_GEM_PORT_ADD    0xc01c0404u
#define OMCID_IOC_GPE_GEM_PORT_DELETE 0x80040405u
#define OMCID_IOC_GPE_GEM_PORT_GET    0xc01c0406u /* DATA: abi751 GPE nr 0x06, IOWR, gpe_gem_port 28 B */
#define OMCID_IOC_GPE_GEM_PORT_SET    0x801c045cu

#define OMCID_IOC_GPE_TABLE_ENTRY_SET 0x80540500u
#define OMCID_IOC_GPE_TABLE_ENTRY_GET 0xc0540501u
#define OMCID_IOC_GPE_AGING_TIME_SET  0x8004051bu

#define OMCID_GPE_PE_TABLE_MIN          64u
#define OMCID_GPE_TBL_LEARNING_LIMIT    11u
#define OMCID_GPE_TBL_DS_GEM_PORT       25u
#define OMCID_GPE_TBL_US_GEM_PORT       33u
#define OMCID_GPE_TBL_BRIDGE_PORT       65u
#define OMCID_GPE_TBL_PMAPPER           66u
#define OMCID_GPE_TBL_DSCP_DECODING     70u
#define OMCID_GPE_TBL_BRIDGE            76u
#define OMCID_GPE_SZ_LEARNING_LIMIT  4u
#define OMCID_GPE_SZ_DS_GEM_PORT    16u
#define OMCID_GPE_SZ_US_GEM_PORT     8u
#define OMCID_GPE_SZ_BRIDGE_PORT    16u
#define OMCID_GPE_SZ_PMAPPER        12u
#define OMCID_GPE_SZ_DSCP_DECODING   1u
#define OMCID_GPE_SZ_BRIDGE         32u
#define OMCID_GPE_MAX_BRIDGES        8u
#define OMCID_GPE_PMAPPER_TABLE_SIZE 32u
#define OMCID_BRIDGE_FLOOD_SLOTS    16u  /* OMCI_API_MAX_BRIDGE_PORT: egress_bridge_port_index0..15 */
#define OMCID_GPE_MAX_UNI            4u

struct gpe_tcont_cfg {
	u32 epn;
	u32 policy;
};
struct gpe_tcont {       /* 16 B — GPE_TCONT_SET/GET (DATA: DWARF gpe_tcont byte_size=16) */
	u32 tcont_idx;        /* 0x00 T-CONT index == the related T-CONT ME id (DATA: DWARF comment) */
	u32 alloc_id;         /* 0x04 allocation ID */
	u32 reg_egress_port;
	u32 pre_egress_port;  /* 0x0c preempting egress port */
};
struct gpe_gem_port {    /* 28 B — GPE_GEM_PORT_ADD/GET/SET (DATA: DWARF gpe_gem_port byte_size=28) */
	u32 gem_port_id;      /* 0x00 */
	u32 gem_port_index;   /* 0x04 gpix (driver-assigned) */
	u32 gem_port_is_omci; /* 0x08 */
	u32 gem_port_is_mc;   /* 0x0c */
	u32 data_direction;   /* 0x10 1=US, 2=DS, 3=both (enum gpe_direction; bitmask per 4.5.0) */
	u32 gem_port_enable;  /* 0x14 */
	u32 encryption_enable;/* 0x18 */
};
struct gpe_cfg {         /* 32 B — GPE_CFG_GET/SET (DATA: DWARF gpe_cfg byte_size=32) */
	u32 gem_blk_len;          /* 0x00 */
	u32 gem_payload_size_max; /* 0x04 the sole attribute GAL-Ethernet-profile drives */
	u32 pdu_size_max_eth;     /* 0x08 */
	u32 pdu_size_max_omci;    /* 0x0c */
	u32 pdu_size_max_ip;      /* 0x10 */
	u32 pdu_size_max_mpls;    /* 0x14 */
	u32 dbru_dbg_mode;        /* 0x18 */
	u32 aging_time;           /* 0x1c */
};
#define OMCID_GEM_PAYLOAD_SIZE_MAX 4095u  /* DATA: 4.5.0 gal_ethernet_profile gn_gem_payload_size_max cap */

struct gpe_table_entry {
	u32 id;
	u32 instance;
	u32 index;
	u32 nil;
	u32 data[8];
	u32 hashdata[8];
	u32 result;
};
#define BP_VALID              0, 31, 0x1u
#define BP_TP_TYPE            0,  8, 0x3u
#define BP_TP_POINTER         0,  0, 0xffu
#define BP_METER_ID_EGRESS    1,  7, 0x1ffu
#define BP_METER_ID_INGRESS   2, 23, 0x1ffu
#define BP_EGRESS_COLOR       3, 28, 0x7u
#define BP_INGRESS_COLOR      3, 25, 0x7u
#define BP_BRIDGE_INDEX       3, 16, 0x7u
#define BP_FORWARDING_METHOD  3, 12, 0xfu
#define BP_UMC_FLOOD_DIS_IPV6 3, 10, 0x1u
#define BP_METER_EGRESS_EN    3,  9, 0x1u
#define BP_LOCAL_SWITCHING    3,  8, 0x1u
#define BP_METER_INGRESS_EN   3,  5, 0x1u
#define BP_UMC_FLOOD_DIS      3,  4, 0x1u
#define BP_UUC_FLOOD_DIS      3,  3, 0x1u
#define BP_LEARNING_EN        3,  0, 0x1u
/* gpe_bridge_table (32 B): egress_bridge_port_index<i> = word 5 - i/4, shift (i%4)*8, 7 bits (gte_bridge_egress_*) */
#define BR_FLOODING_EN        6, 16, 0xffffu
/* gpe_learning_limitation_table (4 B) */
#define LL_LEARNING_LIMIT     0, 16, 0xffffu
/* gpe_ds_gem_port_table (16 B): bridge_port_index<i>, i<4: word 0, shift i*8; 4<=i<8: word 1, shift (i-4)*8; 7 bits */
#define DSG_INGRESS_COLOR     2, 26, 0x7u
#define DSG_VALID             3, 31, 0x1u
#define DSG_GEM_PORT_TYPE     3, 20, 0x1u
#define DSG_LAN_PORT_INDEX    3, 17, 0x7u
#define DSG_MAX_BRIDGE_INDEX  3, 12, 0x7u
#define DSG_INTERWORKING_OPT  3,  0, 0x7u
/* gpe_us_gem_port_table (8 B) */
#define USG_QUEUE_MARKING     0, 22, 0x7u
#define USG_VALID             1, 31, 0x1u
/* gpe_pmapper_table (12 B): itp_id<i>, i<4: word 2, shift i*8; 4<=i<8: word 1, shift (i-4)*8; 8 bits */
#define PM_VALID              0, 31, 0x1u
#define PM_UNMARKED_OPT       0, 30, 0x1u
#define PM_DEFAULT_PCP        0,  3, 0x7u
#define PM_DSCP_TABLE_PTR     0,  0, 0x7u
/* gpe_dscp_decoding_table (1 B, u8 bitfields: the byte is the top byte of data word 0) */
#define DSCP_COLOR            0, 28, 0x3u
#define DSCP_DE               0, 27, 0x1u
#define DSCP_PCP              0, 24, 0x7u

static inline u32 gte_get(const struct gpe_table_entry *e, u32 w, u32 shift, u32 mask)
{
	return (e->data[w] >> shift) & mask;
}
static inline void gte_set(struct gpe_table_entry *e, u32 w, u32 shift, u32 mask, u32 v)
{
	e->data[w] = (e->data[w] & ~(mask << shift)) | ((v & mask) << shift);
}
/* indexed fields: entry i of an array of 7- or 8-bit fields packed four to a table word, as the driver lays it out */
static inline u32 gte_bridge_egress_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, 5 - i / 4u, (i % 4u) * 8u, 0x7fu); }
static inline void gte_bridge_egress_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, 5 - i / 4u, (i % 4u) * 8u, 0x7fu, v); }
static inline u32 gte_dsg_bp_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, i / 4u, (i % 4u) * 8u, 0x7fu); }
static inline void gte_dsg_bp_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, i / 4u, (i % 4u) * 8u, 0x7fu, v); }
static inline u32 gte_pm_itp_get(const struct gpe_table_entry *e, u32 i)
{ return gte_get(e, 2 - i / 4u, (i % 4u) * 8u, 0xffu); }
static inline void gte_pm_itp_set(struct gpe_table_entry *e, u32 i, u32 v)
{ gte_set(e, 2 - i / 4u, (i % 4u) * 8u, 0xffu, v); }

#define OMCI_API_SUCCESS     0
#define OMCI_API_ERROR     (-1)   /* DATA: 4.5.0 include/omci_api.h enum omci_api_return */
#define OMCI_API_NOT_FOUND (-2)
enum omci_map_type {
	OMCI_MAP_MACBRIDGE = 0,
	OMCI_MAP_MACBRIDGEPORT,
	OMCI_MAP_DOT1PMAPPER,
	OMCI_MAP_GEMITP_GPIX,
	OMCI_MAP_PPTPETHUNI,
	OMCI_MAP_TRAFFDESCR,
	OMCI_MAP_BP_INGRESS_METER,
	OMCI_MAP_BP_EGRESS_METER,
	OMCI_MAP_TYPES
};
#define OMCID_MAP_CAP 256u
struct omci_map {
	u32 n;                        /* live pairs */
	u32 id[OMCID_MAP_CAP];
	u32 idx[OMCID_MAP_CAP];
};
struct omci_bridge_data {
	u8 learning_ind;
	u8 port_bridging_ind;
	u8 unknown_mac_discard;
	u8 mac_learning_depth;
	u8 valid;
	u8 direction;
};
#define OMCID_DSCP_PROFILES 8u
struct omci_dscp_profile {
	u8 ref;
	u8 map[24];
};
#define OMCID_QOS_TD_MAX       64u
#define OMCID_QOS_TD_SLOTS     32u
#define OMCID_QOS_GEM2PQ_MAX   64u
struct omci_qos_td {
	u8  valid;
	u32 cir, pir, cbs, pbs;      /* +4 +8 +12 +16 (bytes/s and bytes, as the ME handler passes them) */
	u8  color_mode;              /* +20 (meter color_aware) */
	u8  meter_type;              /* +21 (meter / shaper mode) */
	u8  meter_idx[OMCID_QOS_TD_SLOTS], meter_en[OMCID_QOS_TD_SLOTS];    /* +24: {u8 index, u8 enable} x 32 */
	u8  shaper_idx[OMCID_QOS_TD_SLOTS], shaper_en[OMCID_QOS_TD_SLOTS];  /* +88: {u8 index, u8 enable} x 32 */
};
struct omci_qos_gem2pq {             /* DATA: one map_gem2pqueue entry, 6 B: pqueue_id@0, gem_port_id@2, mapped@4 */
	u16 pqueue_id;
	u16 gem_port_id;
	u8  mapped;
};
struct omci_qos_state {
	struct omci_qos_td td[OMCID_QOS_TD_MAX];
	struct omci_map tcont;       /* ME 262 -> T-CONT index 0..31          [type 0]  */
	struct omci_map gemctp;      /* ME 268 -> gem_port_id<<16 | gpix      [type 19] */
	struct omci_map ds_meter;    /* ME 268 -> DS GEM meter index          [type 20] */
	struct omci_map us_meter;    /* ME 268 -> US GEM meter index          [type 21] */
	struct omci_map pq_tbs;      /* ME 277 (US) / 0x80 -> token-bucket shaper index 0..255 [type 48] */
	struct omci_qos_gem2pq gem2pq[OMCID_QOS_GEM2PQ_MAX];
	u8 ani_pcp_enabled;
};
struct omci_api_state {
	struct omci_map map[OMCI_MAP_TYPES];
	struct omci_bridge_data bridge[OMCID_GPE_MAX_BRIDGES];
	struct omci_dscp_profile dscp[OMCID_DSCP_PROFILES];
	u8 pcp[OMCID_DSCP_PROFILES][64];
	u8 color_marking_us[OMCID_GPE_MAX_UNI];
	u8 color_marking_ds[OMCID_GPE_MAX_UNI];
	u8 pmapper_dscp_ref[OMCID_GPE_PMAPPER_TABLE_SIZE];
	/* the QoS group's state (struct omci_qos_state above; omcid_api_qos.c) */
	struct omci_qos_state qos;
};

#define OMCI_DEV_BASELINE 0x0Au
#define OMCI_DEV_EXTENDED 0x0Bu
#define OMCI_MT_DB     0x80u
#define OMCI_MT_AR     0x40u
#define OMCI_MT_AK     0x20u
#define OMCI_MT_ACTION 0x1Fu

#define OMCI_ACT_CREATE          4u
#define OMCI_ACT_DELETE          6u
#define OMCI_ACT_SET             8u
#define OMCI_ACT_GET             9u
#define OMCI_ACT_GET_ALL_ALARMS  11u
#define OMCI_ACT_GET_ALL_ALARMS_NEXT 12u
#define OMCI_ACT_MIB_UPLOAD      13u
#define OMCI_ACT_MIB_UPLOAD_NEXT 14u
#define OMCI_ACT_MIB_RESET       15u
#define OMCI_MT_ALARM            16u   /* ONU -> OLT (outbound only) */
#define OMCI_MT_AVC              17u   /* ONU -> OLT (outbound only) */
#define OMCI_ACT_TEST            18u
#define OMCI_ACT_SW_DL_START     19u
#define OMCI_ACT_SW_DL_SECTION   20u
#define OMCI_ACT_SW_DL_END       21u
#define OMCI_ACT_SW_ACTIVATE     22u
#define OMCI_ACT_SW_COMMIT       23u
#define OMCI_ACT_SYNC_TIME       24u
#define OMCI_ACT_REBOOT          25u
#define OMCI_ACT_GET_NEXT        26u
#define OMCI_MT_TEST_RESULT      27u   /* ONU -> OLT (outbound only) */
#define OMCI_ACT_GET_CURRENT     28u
#define OMCI_ACT_SET_TABLE       29u
#define OMCI_ACTION_MIN          4u
#define OMCI_ACTION_MAX          29u
#define OMCI_ACTIONS_NUM         32u  /* the 5-bit action space; actions[] is indexed by (mt & 0x1F) */

#define OMCI_BASELINE_LEN     48u
#define OMCI_HDR_LEN          8u
#define OMCI_BASELINE_CONTENT 32u   /* content bytes 8..39 */
#define OMCI_BASELINE_TRAILER 0x00000028u  /* bytes 40..43 */
#define OMCI_MIC_LEN          4u
/* Baseline Get response: content[0]=result, content[1..2]=mask, content[3..27]=values (<=25 B),
 * content[28..29]=optional-attr mask, content[30..31]=attr-exec mask. */
#define OMCI_BASELINE_GET_VALUES_MAX 25u
#define OMCI_EXT_HDR_LEN      10u
#define OMCI_EXT_CONTENT_MAX  1980u
#define OMCI_FRAME_MAX        (OMCI_EXT_HDR_LEN + OMCI_EXT_CONTENT_MAX + OMCI_MIC_LEN)

enum omci_result {
	OMCI_MR_OK              = 0,  /* command processed successfully */
	OMCI_MR_PROC_ERR        = 1,  /* command processing error */
	OMCI_MR_NOT_SUPPORTED   = 2,  /* command not supported */
	OMCI_MR_PARAM_ERR       = 3,  /* parameter error */
	OMCI_MR_UNKNOWN_ME      = 4,  /* unknown managed entity (class not supported) */
	OMCI_MR_UNKNOWN_ME_INST = 5,  /* unknown managed entity instance */
	OMCI_MR_DEVICE_BUSY     = 6,  /* device busy */
	OMCI_MR_INSTANCE_EXISTS = 7,  /* instance exists */
	OMCI_MR_ATTR_FAILED     = 9   /* attribute(s) failed or unknown */
};
#define OMCI_RESULT_NO_REPLY ((enum omci_result)0x100)

/* =============================================================================== the decoded OMCI message (codec)
 * omcid_omci.c decodes the wire into this (native fields; pointers reference the caller's buffer). The wire is
 * big-endian; the codec is endian-independent so the host test (little-endian) is faithful. */
struct omci_msg {
	u16 tci;
	u8  mt;            /* raw MT byte, flags included */
	u8  dev_id;        /* 0x0A or 0x0B */
	u16 class_id;
	u16 instance;
	u8  action;        /* mt & OMCI_MT_ACTION */
	bool ar, ak, db;
	bool extended;
	const u8 *content; /* -> content start (baseline: byte 8; extended: byte 10) */
	u16 content_len;   /* usable content bytes (baseline: 32; extended: the length field) */
	bool mic_bad;
};

/* The response builder. Handlers write result + attribute bytes into content[]; omci_rsp_finalize lays out the
 * frame (header, trailer, MIC) for the format the request used. */
struct omci_rsp {
	u16 tci;
	u8  mt;            /* response MT (action | AK), AR cleared */
	u8  dev_id;        /* mirrors the request (0x0A/0x0B) */
	u16 class_id;
	u16 instance;
	bool extended;
	u8  content[OMCI_EXT_CONTENT_MAX];
	u32 clen;          /* content bytes staged so far */
	bool overflow;     /* a put that did not fit latched this (checked once at finalize) */
};

/* ============================================================== the MIB (class array -> sorted instance list) */
#define OMCID_ME_DATA_MAX  400u
#define OMCID_MIB_POOL     512u
#define OMCID_MIB_ALARM_WORDS 5u  /* the alarm record's room in each MIB node: 40 B (omcid_alarm.c asserts it fits) */
#define OMCID_MODULE_CLASSES_MAX 128u
#define OMCID_MIB_CLASSES  672u   /* registered classes: A MODEL CAN NEVER COST THE MODULE A CLASS — a model's classes
                                   * of its own (one table document's entries, OMCID_LIB_TABLE_CLASSES_MAX, and the model's own,
                                   * OMCID_LIB_CLASSES_MAX: every one may be a number omcid lacks, and they register FIRST) beside the
                                   * module's own (OMCID_MODULE_CLASSES_MAX): 512 + 32 + 128, asserted in omcid_mib.c. A class is
                                   * looked up by binary search over the classes REGISTERED (mib_class_lookup), so the room costs no
                                   * request time; it costs struct mib 12 bytes a slot on the unit (416 slots: 4,992 bytes, once) */

struct me {
	u16 class_id;
	u16 instance;
	const struct me_class *cls;
	u32 flags;                    /* ME-private provisioning state (OMCI_ME_F_*); 0 on create (memset) */
	u8  data[OMCID_ME_DATA_MAX];  /* attribute store, laid out by the class's me_attr offsets */
	u8  origin;
	u16 held;                     /* the attributes (mask bits) the MIB build stored but kept from the hardware (omcid_me_hold) */
};
enum { OMCID_ORIGIN_ONU = 0, OMCID_ORIGIN_TEMPLATE, OMCID_ORIGIN_OLT, OMCID_ORIGIN_CLI, OMCID_ORIGIN_POLICY, OMCID_ORIGIN_N };
/* who asked for a MIB rebuild (mib.last_reset_by): the origin of the moment, or the start / a re-registration */
enum { OMCID_RESET_BY_ORIGIN = 0, OMCID_RESET_BY_START = OMCID_ORIGIN_N, OMCID_RESET_BY_REREGISTER, OMCID_RESET_BY_N };
/* me.flags bits. INITIALIZED = the first me_update ran (drives the T-CONT create-vs-update split:
 * first me_update -> omci_api_tcont_create(policy); later -> the set / delete on alloc_id, omcid_me_datapath.c). */
#define OMCI_ME_F_INITIALIZED 0x1u

struct mib;
struct omci_ctx;   /* forward: the typedefs below take a ctx pointer; the full definition is near the end */
typedef enum omci_result (*me_action_fn)(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp);
typedef void (*me_init_fn)(struct mib *mib, struct me *me);
typedef void (*me_shutdown_fn)(struct mib *mib, struct me *me);
/* validate (DATA shape: 4.5.0 me_validate(context, me_class, &exec_mask, data), run by the generic Create/Set handlers on
 * the CANDIDATE attribute data before it is stored): set a bit in *exec_mask for each attribute that fails; return
 * OMCI_MR_OK unless the check itself could not run. dp_create/dp_set (omcid_me_datapath.c) honour it: a failed
 * set-by-create (Create) or requested (Set) attribute -> PARAM_ERR + the attribute execution mask, nothing applied. */
typedef enum omci_result (*me_validate_fn)(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);
typedef enum omci_result (*me_update_fn)(struct omci_ctx *ctx, struct mib *mib, struct me *me);

struct me_attr {
	u8  number;   /* OMCI attribute number (1..16); attribute n selects mask bit (0x8000 >> (n-1)) */
	u8  size;     /* bytes in the data store */
	u16 offset;   /* offset into me.data[] */
	u8  readable; /* 1 if a Get may return it (prop position 0 'R') */
	u8  writable; /* 1 if a Set may write it (prop position 1 'W') */
	const char *name;
};

struct me_class {
	u16 class_id;
	const char *name;
	const struct me_attr *attrs;
	u8  nattr;
	u16 data_size;              /* sum of the attribute sizes */
	u16 sbc_mask;               /* set-by-create attribute mask: bit for attr n = 0x8000>>(n-1); DATA: model prop 'S'.
	                             * The CLASS's own; a Create's content is read by dp_sbc_layout (the accessor, which
	                             * reads this where no class table in force states the class). 0 for non-creatable
	                             * classes. */
	me_init_fn     init;        /* set defaults on Create / MIB build */
	me_shutdown_fn shutdown;    /* releases what the ME holds in the driver: run for an active ME that a Delete or a MIB
	                             * rebuild drops, and when its init fails; NULL = nothing to release (shutdown_ex, when
	                             * set, runs instead) */
	me_validate_fn validate;    /* candidate-data check run by dp_create/dp_set (NULL = none); first user: ME 130 */
	me_update_fn   update;      /* programs the hardware through omci_api from the ME's data after a Create or a Set
	                             * (a refused update leaves the ME's data as it was); NULL = no hardware behind the class
	                             * (update_ex or the table framework's update, when set, runs instead) */
	me_action_fn   actions[OMCI_ACTIONS_NUM];
	const struct omci_tbl_class *tbl;
	enum omci_result (*init_ex)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data);
	int (*data_read)(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data);
	enum omci_result (*update_ex)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data,
				      u16 attr_mask);
	enum omci_result (*validate_ex)(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
					u16 *exec_mask);
	void (*shutdown_ex)(struct omci_ctx *ctx, struct mib *mib, struct me *me);
	bool persona_gated;
	/* the class's own answer to an OLT request BEFORE the instance is looked up — the message-level checks a stock ONT's
	 * parser runs first (Nokia's: a Create of a class without set-by-create attributes, a Delete of a class that is not
	 * deletable, a Set or Set table naming an attribute outside the writable mask, whatever the instance). true = answered
	 * (rsp built, nothing carried out); NULL / false = the normal path. OLT frames only */
	bool (*front)(const struct omci_msg *req, struct omci_rsp *rsp);
};

#define OMCID_MIB_COPY_VALUES 26u
#define OMCID_MIB_COPY_MAX    1024u
struct mib_copy_entry {
	u16 class_id;
	u16 instance;
	u16 attr_mask;
	u8  nvalues;
	u8  values[OMCID_MIB_COPY_VALUES];
};

struct mib_lock { int depth; };

#define MIB_NODE_UNLINKED (-2)   /* struct mib_node.next of a node taken for an ME not in its class list yet */

struct mib {
	struct mib_class {
		u16 class_id;
		const struct me_class *cls;
		int head;      /* index of the first instance node (sorted by instance), or -1 */
	} classes[OMCID_MIB_CLASSES];
	u32 nclass;
	u32 nclass_lost;   /* classes the build could not register (the table full) — never 0 silently: the
	                    * build says it in the log; 0 by the bound above for every model the loader admits */

	struct mib_node {
		struct me me;
		int next;      /* next node index in this class's sorted list, -1 at its end; MIB_NODE_UNLINKED = taken, not linked yet */
		bool used;
		u64 alarm[OMCID_MIB_ALARM_WORDS];
	} pool[OMCID_MIB_POOL];
	u32 pool_free_lo;      /* every pool[] node below this index is used (the allocator's scan starts here) */
	u32 me_count;

	u8  mib_data_sync;

	struct mib_copy_entry copy[OMCID_MIB_COPY_MAX];
	u32 copy_num;          /* entries latched by MIB-Upload; 0 = no snapshot */

	struct mib_lock lock;

	u16 copy_num_ext;
	u64 copy_expire_ms;
	bool reset_in_progress;
	bool copy_failed;      /* the last snapshot's copy failed: none is held, and a MIB upload takes one again */
	struct omci_ctx *ctx;
	u32 gen, seq;
	u8  origin;            /* OMCID_ORIGIN_* of the work being done now (each caller sets it around its work) */
	u8  reset_hint;        /* OMCID_RESET_BY_* for the next rebuild (0 = from origin) */
	u8  last_reset_by;     /* OMCID_ORIGIN_* / OMCID_RESET_BY_* of the newest MIB reset (rebuilt or not) */
	u64 last_reset_ms;     /* its monotonic ms (0 = none since the process started: the start's build counts) */
	u64 upload_ms;         /* the newest MIB upload / upload next answered (0 = none) */
	u16 create_refused;
	u16 refused_exec;
	const struct me *refusing;
	u16 iphost;
	bool iphost_bound;
	bool teardown;
	bool iphost_handed;
};

struct omcid_run {
	/* (the OMCC version / its bit, the IOP mask and the port map are NOT here: ONE store each — the OMCC version + bit
	 * in the equipment group (omcid_omcc_version_set / omcid_omcc_version / omcid_omcc_bit, omcid_equip.h) mirrored
	 * into ctx->omcc_mask by omcid_omcc_set, ctx->iop_mask and ctx->portmap (the QoS members below)) */
	u8  lct_port;
	u8  emerg_stop;
	u32 cap[7];
#define OMCID_CAP_MAX_BRIDGE_PORT 4u
	u32 mic_bad;
	int (*tmpl_load)(struct omci_ctx *ctx, struct mib *mib);
	const char *tmpl_path;
	/* told of an INACTIVE ('*') ME's init / update / shutdown, which no handler of its class sees. NULL = not called. */
	void (*hook)(struct omci_ctx *ctx, const char *what, u16 class_id, u16 instance);
	/* monotonic milliseconds (the MIB-upload snapshot timeout); NULL = no timeout armed */
	u64 (*now_ms)(void);
	/* called right before a start enables the PON line, never for a line that is up already (omcid_laser.h); NULL = nothing */
	void (*before_line)(struct omci_ctx *ctx);
	u64 line_ms;                     /* when omci_api_start had enabled the line (now_ms); 0 = it was up already */
};

/* ============================================================== the omci_api context (4 fds)
 * /dev/onu0 + /dev/optic0, each blocking (ioctls) and non-blocking (the event thread select()s the _nfc copies). */
struct omci_ctx {
	int onu_fd;        /* /dev/onu0, blocking — provisioning ioctls + OMCI TX */
	int onu_fd_nfc;    /* /dev/onu0, non-blocking — the event FIFO wait/read */
	int optic_fd;      /* /dev/optic0, blocking */
	int optic_fd_nfc;  /* /dev/optic0, non-blocking */
	struct mib *mib;   /* the live MIB this daemon serves */
	/* The driver-ioctl seam (PURE): every omci_api_* body issues its driver ioctls through omci_api_issue, which
	 * routes HERE when dev_issue is set. The daemon wires it to the real dev_ctl on /dev/onu0 at omci_ctx_open
	 * (MIPS); the unit test wires a capture shim (no device, brief item 2a); NULL = a no-op (returns 0). */
	int  (*dev_issue)(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
	/* the same seam for /dev/optic0 (omci_api_issue_optic): ANI-G's optical levels/thresholds are mod_optic ioctls.
	 * Its magics overlap /dev/onu0's numerically, so the DEVICE is chosen by the call site, never by the ioctl id. */
	int  (*dev_issue_optic)(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
	void  *dev_user;   /* opaque for dev_issue / dev_issue_optic (the test's capture buffer) */
	struct omci_api_state api;
	u32 iop_mask;
	u32 omcc_mask;
	struct omcid_portmap { u8 cnt_lport; u8 map[11]; } portmap;
	u8  iop_by;   /* enum { OMCID_IOP_BY_NONE, OMCID_IOP_BY_MODEL, OMCID_IOP_BY_OWNER } below */
	int  (*dev_issue_fd)(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size);
	struct omcid_run run;
};
#define OMCID_CTX_IOP_BY 1
enum { OMCID_IOP_BY_NONE = 0, OMCID_IOP_BY_MODEL = 1, OMCID_IOP_BY_OWNER = 2 };

/* ================================================================================ omcid_omci.c — the OMCI codec */
int omci_parse(const u8 *buf, u32 len, struct omci_msg *m);
/* The baseline MIC over buf[0..43] (DATA: lib/crc32/crc32.h crc32_aal5 IS the OMCI baseline MIC). */
u32 omci_mic_baseline(const u8 *buf44);
/* Build a full 48-byte baseline frame into buf48 (header + content padded to 32 + trailer + MIC). content may be
 * NULL when clen==0. Returns OMCI_BASELINE_LEN, or -EINVAL if clen > 32. Used for requests (tests) and the
 * baseline leg of omci_rsp_finalize. */
int omci_frame_baseline(u8 *buf48, u16 tci, u8 mt, u16 class_id, u16 instance, const u8 *content, u32 clen);

/* Start a response from a request: echo TCI/class/instance, mt = action | AK (AR cleared), dev_id mirrored. */
void omci_rsp_start(struct omci_rsp *rsp, const struct omci_msg *req);
/* Append to the staged content (latch overflow if it would exceed the format's content capacity). */
void omci_rsp_put_u8(struct omci_rsp *rsp, u8 v);
void omci_rsp_put_be16(struct omci_rsp *rsp, u16 v);
void omci_rsp_put_bytes(struct omci_rsp *rsp, const u8 *p, u32 n);
/* Lay out the staged response into buf/cap for the request's format; *out_len = bytes written. Returns 0 or -errno. */
int omci_rsp_finalize(const struct omci_rsp *rsp, u8 *buf, u32 cap, u32 *out_len);

/* ================================================================================ omcid_mib.c — the MIB */
void mib_init(struct mib *m);                 /* register the supported classes + create the default instances */
void mib_reset(struct mib *m);                /* MIB-Reset: tear everything down, re-create defaults, data_sync=0 */
struct me *mib_me_find(struct mib *m, u16 class_id, u16 instance);
struct me *mib_me_create(struct mib *m, u16 class_id, u16 instance, enum omci_result *why);
enum omci_result mib_me_delete(struct mib *m, u16 class_id, u16 instance);
struct me *mib_me_next(struct mib *m, u16 class_id, const struct me *prev);
const struct me_class *mib_class_lookup(struct mib *m, u16 class_id);  /* NULL if the class is not supported */
/* the class the MIB creates class_id's next MEs with becomes cls (a persona class's entry for the OLT's release; the
 * MEs already there keep theirs). False = the class is not registered */
bool mib_class_repoint(struct mib *m, u16 class_id, const struct me_class *cls);
u8   mib_data_sync_get(const struct mib *m);
void mib_data_sync_bump(struct mib *m);       /* ++ on a MIB-affecting change; 255 -> 1 (skip 0) */
/* MIB-Upload snapshot */
u32  mib_copy_latch(struct mib *m);           /* flatten the live MIB into copy[]; returns the entry count */
const struct mib_copy_entry *mib_copy_at(const struct mib *m, u32 index);  /* NULL if out of range */
/* the MIB's nodes as one index space (the static pool[] then the grown chunks — omcid_mib.c) */
u32  mib_node_cap(const struct mib *m);                         /* node indices that exist now */
struct mib_node *mib_node_at(struct mib *m, u32 n);             /* node n (used or not), NULL past mib_node_cap */
int  mib_me_node(const struct mib *m, const struct me *me);     /* the node index of a LIVE ME of m, -1 = none */
u32  mib_nodes_grown(const struct mib *m);                      /* grown nodes held (0 = only the static part) */
void mib_free(struct mib *m);                                   /* the grown parts given back (a MIB no longer used) */
/* the lock: a depth counter that checks lock and unlock pair up (omcid_mib.c) */
void mib_lock(struct mib *m);
void mib_unlock(struct mib *m);

struct omcid_group {
	const char *name;
	const struct me_class *const *classes;
	u32 nclasses;
	const u16 *default_ids;              /* instance 0 of each is created at MIB build and MIB-Reset (NULL/0 = none) */
	u32 ndefault;
	void (*reset)(struct omci_ctx *ctx); /* MIB build (ctx NULL) and MIB-Reset (ctx set): drop the group's state; may be NULL */
};
#define OMCID_GROUP(g) \
	static const struct omcid_group *const omcid_group_ref_##g \
	__attribute__((used, section("omcid_groups"), aligned(sizeof(void *)))) = &(g)
u32 omcid_group_count(void);
const struct omcid_group *omcid_group_at(u32 i);           /* NULL past the end */
const struct me_class *omci_me_class_find(u16 class_id);  /* any registered group's me_class, or NULL */
bool omcid_class_is_capability(u16 class_id);            /* a persona_gated group's class (ME 441) */
void omcid_groups_reset(struct omci_ctx *ctx);            /* every group's reset hook (ctx NULL at MIB build) */
enum omci_result omci_generic_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				  const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omci_generic_get_failed(struct omci_ctx *ctx, struct mib *mib, struct me *me,
					 const struct omci_msg *req, struct omci_rsp *rsp, u16 failed);
bool omcid_set_perm(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		    u16 *mask_out, enum omci_result *res);
bool omcid_set_front(struct mib *mib, const struct me *me, const struct omci_msg *req, struct omci_rsp *rsp,
		     u16 *mask_out, u8 *stage, enum omci_result *res);
void omcid_set_rsp(struct omci_rsp *rsp, enum omci_result r, u16 opt, u16 exec);
u16  omcid_me_nsup_mask(const struct mib *mib, const struct me_class *cls);
/* THE result of a Get / Get current data — undef = the requested attributes the class does not define or the
 * session's OMCC version gates, failed = the flagged ones it defines; the stock ONT's answer by the persona's quirk */
u8   omcid_get_result(u16 mask, u16 undef, u16 failed, u16 *amask, u16 *opt, u16 *exec);

/* The SHARED generic provisioning handlers the per-ME groups wire into their me_class.actions[] (group 1 defined them;
 * the bridge group reuses them). dp_sbc_layout = THE CREATE'S LAYOUT, the attributes a Create's content carries: the
 * accessor's set_by_create of each (omcid_attr_shown — the class table in force where the profile states the class, else
 * omcid's class); every reader of a Create's layout takes it (the parse, the set-by-create refusal of a class's validator,
 * a Create's update mask, the owner's mec). dp_sbc_parse copies those attributes from a Create's content into data[]
 * (attribute-number order; a short content leaves the rest as-is). dp_create = parse + validate + me_update; dp_set =
 * stage + validate + store + me_update; dp_delete_common = remove the instance + respond. */
u16  dp_sbc_layout(const struct me_class *cls);
void dp_sbc_parse(const struct me_class *cls, const struct omci_msg *req, u8 *data);
void dp_create_rsp(struct omci_rsp *rsp, enum omci_result result, u16 exec_mask);   /* result + exec mask */
enum omci_result dp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			   const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result dp_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result dp_delete_common(struct mib *mib, struct me *me, struct omci_rsp *rsp);

/* ============================================================== omcid_me_bridge.c — the MAC-bridge group
 * MAC bridge service profile(45) [+ its auto-created child MAC bridge configuration data(46)], MAC bridge port
 * configuration data(47), IEEE 802.1p mapper service profile(130). Registered (OMCID_GROUP), not auto-instantiated. */

/* =========================================================== omcid_api_gem.c — the datapath omci_api layer (PURE)
 * One struct-build + driver ioctl per hardware action. The ioctl id/size and struct layout are the DATA pinned in
 * the ioctl-ABI block near the top. These compile on host AND mips: the actual ioctl is reached only through
 * ctx->dev_issue (omci_api_issue), so the pure test build needs no device code. Return 0 on success, <0 (-errno)
 * on an ioctl error. me_id is the OMCI instance id. */
int omci_api_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);
int omci_api_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size);   /* /dev/optic0 (ANI-G) */
/* how many /dev/onu0 requests have failed so far, the last one's id in *cmd (NULL: not wanted) */
u32 omci_api_issue_failed(u32 *cmd);
/* T-CONT (262) — create(policy); ME 262's update dispatches set vs delete on alloc_id 0xff/0xffff itself */
int omci_api_tcont_create(struct omci_ctx *ctx, u16 me_id, u16 policy);
int omci_api_tcont_destroy(struct omci_ctx *ctx, u16 me_id);
/* GEM port network CTP (268) */
int omci_api_gem_port_network_ctp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 tcont_ptr,
					 u8 direction, u16 us_tm_ptr, u16 us_td_ptr, u16 ds_pq_ptr, u16 ds_td_ptr);
#define OMCID_IWTP_PORTS 16u
struct omcid_iwtp_ports {
	u16 bridge_me_id;
	u16 count;
	struct { u16 me_id; u8 tp_type; u16 tp_ptr; } e[OMCID_IWTP_PORTS];
};
int omci_api_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 iw_option,
					u16 svc_profile_ptr, u16 iwtp_ptr, u8 gal_loopback,
					const struct omcid_iwtp_ports *ports);
void omci_api_mac_bridge_direction_set(struct omci_ctx *ctx, u32 bridge_idx, u8 dir);
int omci_api_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id);
/* GAL Ethernet profile (272) */
int omci_api_gal_ethernet_profile_update(struct omci_ctx *ctx, u16 me_id, u16 max_gem_payload_size);
int omci_api_gal_ethernet_profile_destroy(struct omci_ctx *ctx, u16 me_id);

/* ==================================================== omcid_api_bridge.c — the bridge-group omci_api layer (PURE)
 * Same seam as omcid_api_gem.c: every driver access is one GPE table-entry ioctl through omci_api_issue. Return
 * OMCI_API_SUCCESS (0), OMCI_API_ERROR (-1), OMCI_API_NOT_FOUND (-2, a mapper miss) or an ioctl's -errno. */
/* the mapper (any type; NULL ctx = OMCI_API_ERROR) */
int  omci_map_index_get(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx);
int  omci_map_id_get(struct omci_ctx *ctx, enum omci_map_type t, u32 *id, u32 idx);
int  omci_map_id_map(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 *idx);
int  omci_map_explicit(struct omci_ctx *ctx, enum omci_map_type t, u32 id, u32 idx);
int  omci_map_id_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 id);
int  omci_map_index_remove(struct omci_ctx *ctx, enum omci_map_type t, u32 idx);
void omci_api_mapper_reset(struct omci_ctx *ctx);   /* all maps + the bridge/DSCP state back to empty (MIB-Reset) */
typedef void (*omci_map_visit_fn)(void *user, u32 stock_type, u32 id, u32 idx);
void omci_api_maps_visit(struct omci_ctx *ctx, omci_map_visit_fn fn, void *user);
void omcid_uni_maps_visit(omci_map_visit_fn fn, void *user);
void omci_mcast_maps_visit(omci_map_visit_fn fn, void *user);
int omci_api_table_read(struct omci_ctx *ctx, u32 id, u32 idx, u32 size, struct gpe_table_entry *e);
int omci_api_table_write(struct omci_ctx *ctx, u32 size, struct gpe_table_entry *e);
/* MAC bridge service profile (45) */
int omci_api_mac_bridge_service_profile_init(struct omci_ctx *ctx, u16 me_id);
int omci_api_mac_bridge_service_profile_update(struct omci_ctx *ctx, u16 me_id, u8 learning_ind, u8 port_bridging_ind,
					       u8 unknown_mac_discard, u8 mac_learning_depth, u32 mac_aging_time);
int omci_api_mac_bridge_service_profile_destroy(struct omci_ctx *ctx, u16 me_id);
#define OMCID_MBP_REFRESH_PORTS 16u
struct omci_mbp_port { u16 me_id; u8 tp_type; u16 tp_ptr; u8 mac_learning_depth; };
struct omci_mbp_list { u16 bridge_me_id; u16 count; struct omci_mbp_port port[OMCID_MBP_REFRESH_PORTS]; };
int omci_api_refresh_mbp_mac_learning_depth(struct omci_ctx *ctx, const struct omci_mbp_list *l);
/* MAC bridge configuration data (46) */
int omci_api_bridge_port_count_get(struct omci_ctx *ctx, u16 bridge_me_id, u8 *count);
/* MAC bridge port configuration data (47) */
int omci_api_mac_bridge_port_config_data_update(struct omci_ctx *ctx, u16 me_id, u16 bridge_id_ptr, u8 port_num,
						u8 tp_type, u16 tp_ptr, u16 outbound_td_ptr, u16 inbound_td_ptr,
						u8 mac_learning_depth, u8 mcc_ipv4_enabled, u8 mcc_ipv6_enabled);
int omci_api_mac_bridge_port_config_data_destroy(struct omci_ctx *ctx, u16 me_id, u8 tp_type, u16 tp_ptr);
int omci_api_mac_bridge_port_config_data_pmapper(struct omci_ctx *ctx, u16 bridge_me_id, u16 bridge_port_me_id,
						 u16 pmapper_me_id);
int omci_api_mac_bridge_port_config_data_uni(struct omci_ctx *ctx, u16 bridge_me_id, u16 bridge_port_me_id,
					     u16 tp_ptr);   /* the PPTP-UNI map miss only, until the UNI group */
/* IEEE 802.1p mapper service profile (130) */
int omci_api_8021p_mapper_service_profile_update(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, const u16 gem_port_id[8],
						 u8 unmarked_frame_opt, const u8 dscp_prio_map[24],
						 u8 default_priority_marking, u8 tp_type);
int omci_api_8021p_mapper_service_profile_destroy(struct omci_ctx *ctx, u16 me_id, u16 tp_ptr, u8 tp_type);

enum omci_result omcid_misc_bp_children_create(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id);
void omcid_misc_bp_children_teardown(struct omci_ctx *ctx, struct mib *mib, u16 bp_me_id);

/* ================================================================================ omcid_dispatch.c */
int msg_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 req_len, u8 *rsp, u32 rsp_cap);
bool omcid_retx_lookup(const u8 *req, u32 req_len, const u8 **out, u32 *out_len);
void omcid_retx_store(const u8 *req, u32 req_len, const u8 *rsp, u32 rsp_len);
void omcid_retx_clear(void);
bool omcid_msg_handle_failed(void);

#define OMCID_CORE_MSG_MAX 1976u
typedef int (*omcid_core_tx_fn)(struct omci_ctx *ctx, const u8 *frame, u32 len);
typedef void (*omcid_core_log_fn)(const char *fmt, int v);
int  omcid_core_rx(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		   omcid_core_log_fn log);
int  omcid_core_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		       omcid_core_log_fn log);
int  omcid_core_queue(const u8 *frame, u32 len);
u32  omcid_core_drain(struct omci_ctx *ctx, struct mib *mib, omcid_core_tx_fn tx, omcid_core_log_fn log);
typedef void (*omcid_core_held_fn)(const u8 *wire, u32 len);
void omcid_core_set_held(omcid_core_held_fn fn);
bool omcid_core_injection_tci(u16 tci);
u32  omcid_core_queued(void);
u32  omcid_core_session_drop(void);   /* a re-registration's step 4: the queued frames + pool slots dropped */
u32  omcid_core_pool_size(void);
void omcid_core_failsafe_set(bool on);
bool omcid_core_failsafe(void);
void omcid_core_reset(void);

/* ================================================================================ omcid_api.c (MIPS only) */
#if defined(__mips__)
int dev_ctl(u8 remote, int fd, u32 cmd, void *p_data, u32 data_sz);
int omci_ctx_open(struct omci_ctx *ctx, struct mib *mib);   /* open the 4 fds, enable the OMCI event */
void omci_ctx_close(struct omci_ctx *ctx);
/* RX: pop one event-FIFO element, any id: 4 = an OMCI frame, the others' payload for their subsystem (PM 14, alarm
 * 13/18/20/21) — see omcid_api.c; and the optic FIFO's (FIO_OPTIC_EVENT_FIFO, 16-B elements, id 4 = an alarm) */
int omci_rx_event(struct omci_ctx *ctx, u32 *id, u8 *out, u32 cap, u32 *out_len);
#define OMCID_IOC_OPTIC_EVENT_FIFO 0x4010dc00u
int omci_rx_optic_event(struct omci_ctx *ctx, u32 *id, u8 out[8], u32 *out_len);
/* TX: send one built OMCI frame (msg,len) down FIO_GPE_OMCI_SEND. Returns 0 or -errno. */
int omci_tx(struct omci_ctx *ctx, const u8 *msg, u32 len);
#endif


#define OMCID_FMT_PTR  1u
#define OMCID_FMT_BF   2u
#define OMCID_FMT_SINT 3u
#define OMCID_FMT_UINT 4u
#define OMCID_FMT_STR  5u
#define OMCID_FMT_ENUM 6u
#define OMCID_FMT_TBL  7u
#define OMCID_AP_RD        0x001u
#define OMCID_AP_WR        0x002u
#define OMCID_AP_SBC       0x004u
#define OMCID_AP_AVC       0x008u
#define OMCID_AP_OPTIONAL  0x010u
#define OMCID_AP_NO_UPLOAD 0x020u
#define OMCID_AP_TABLE     0x040u
#define OMCID_AP_NO_SWAP   0x080u
#define OMCID_AP_NOT_SUPP  0x100u
#define OMCID_AP_TEMPLATE  0x200u
#define OMCID_AP_PARTLY    0x400u
#define OMCID_MP_NO_UPLOAD   0x0001u
#define OMCID_MP_HAS_ALARMS  0x0002u
#define OMCID_MP_HAS_ARC     0x0004u
#define OMCID_MP_PM          0x0008u
#define OMCID_MP_PM_INTERNAL 0x0010u
struct omcid_model_attr {
	u8  n;          /* attribute number 1..16 */
	u8  size;       /* bytes (a table attribute: one row) */
	u8  fmt;        /* OMCID_FMT_* */
	u16 prop;       /* OMCID_AP_* */
	u16 omcc_mask;
	const char *name;
};
struct omcid_model_class {
	u16 class_id;
	u16 flags;                    /* OMCID_MP_* (+0x8000 "review") */
	u16 data_size;
	u8  nattr;
	u32 stock_actions;
	const struct omcid_model_attr *attrs;
	const struct me_class *fallback;   /* the generated store-only stand-in */
	const char *name;
	u8  stock_shutdown;
};
extern const struct omcid_model_class omcid_model_classes[];   /* sorted by class id */
extern const u32 omcid_model_nclasses;
extern const struct omcid_model_class omcid_model_a4[];
extern const u32 omcid_model_a4_n;
bool omcid_omcc_a4(void);
bool omcid_omcc_is_a4(u8 v);
u8 omcid_class_nlayouts(u16 class_id);
const struct omcid_model_class *omcid_model_layout(u16 class_id, u8 n);
const struct me_class *omcid_class_layout(u16 class_id, u8 n);
u8 omcid_layout_of(u16 class_id, const struct me_class *on);
u8 omcid_layout_stated(u16 class_id);
u8 omcid_layout_now(u16 class_id);
u8 omcid_layout_under(u16 class_id, u8 stated, u8 omcc);
u8 omcid_layout_behaviour(u16 class_id, bool dyn_pwr_later);
/* ME 336 is registered in its later (12-attribute) layout — omcid_layout_now(336) == 2 (omcid_me_equip.c) */
bool omcid_dyn_pwr_later(void);
/* the class the MIB registers for a handler group's class: its variant of omcid_layout_now's layout (ME 336's second,
 * omcid_me_equip.c), else cls itself; omcid_class_variant_at: the group's class of layout n, NULL where it has none */
const struct me_class *omcid_class_variant(const struct me_class *cls);
const struct me_class *omcid_class_variant_at(const struct me_class *cls, u8 n);
extern const u16 omcid_vendor_class_order[];
extern const u32 omcid_vendor_class_order_n;
const struct omcid_model_class *omcid_model_find(u16 class_id);           /* NULL if not a model class */
const struct omcid_model_class *omcid_model_of(const struct me_class *cls);
const struct omcid_model_attr *omcid_model_attr(const struct omcid_model_class *mc, u8 n);
const struct me_class *omcid_class_resolve(u16 class_id);
/* handlers the generated fallback tables name (omcid_fallback.c) */
enum omci_result omcid_fb_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp);

/* ---- ME flags beyond the groups' low 16 bits ---- */
#define OMCI_ME_F_NO_UPLOAD 0x00000100u
#define OMCI_ME_F_INACTIVE  0x00020000u
#define OMCI_ME_F_NO_IF     0x00080000u
#define OMCI_ME_F_OLT_ADDR  0x00100000u
#define OMCID_MECREATE_ACTIVE 0x4000u
#define OMCID_MECREATE_HIDDEN 0x0001u
/* OURS: the instance gets OMCI_ME_F_NO_IF before its init runs (gpon.onu.ip_hosts' added ME 134 instances) */
#define OMCID_MECREATE_NO_IF  0x00010000u

struct me *mib_me_create_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance, u32 flags,
			    const u8 *init_data, int *err);
enum omci_result mib_me_default_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data);
enum omci_result omcid_me_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me);
/* A TEMPLATE NEVER TAKES THE MODULE AWAY FROM ITS OWNER. The router's LAN port is also the only way to the module's own pages, and
 * a template (a shared profile, a file placed by hand, a model of an ONT that ships locked) may state a value that shuts it: an
 * administrative lock, a loopback, a filter, a frame size nothing fits in. While the MIB is built such a value is STORED — the OLT
 * reads what the original ONT shows — and the hardware gets the value that leaves the port open, so a lock the OLT had set before
 * its MIB reset is lifted as by a template that says "unlocked". It stays so until somebody WRITES the attribute: a Set of the
 * OLT's drives the hardware as ever, one that repeats the stored value too (omcid_me_changed).
 * Called by the update hook of a class that has such attributes; `shuts` = those whose value in the image would shut the port: a
 * build's creation holds them. Returns the ME's held attributes (me->held): the hook drives the open value for each. A writer
 * clears those it writes before the hook runs, and puts them back when the hook fails. */
u16 omcid_me_hold(const struct mib *mib, struct me *me, u16 shuts);
int omcid_me_attr_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 size);
int omcid_me_data_read(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 *data);
enum omci_result omcid_me_getters_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp);
u32 omcid_get_read_count(const struct me *me, u16 mask, bool extended);
bool omcid_selfdesc_transient(const struct me_class *cls, u16 class_id, u16 instance, struct me *out);
/* mib_me_delete with the shutdown hooks run under THIS ctx (NULL = the MIB's own, mib->ctx) */
enum omci_result mib_me_delete_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance);
enum omci_result mib_me_discard(struct mib *m, u16 class_id, u16 instance);
enum omci_result omcid_generic_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp);
enum omci_result mib_me_init_patched(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data,
				     me_init_fn patch);
enum omci_result omcid_me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask);
enum omci_result omcid_me_validate(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
				   u16 *exec_mask);
void omcid_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me);
me_validate_fn omcid_class_validate(const struct me_class *cls);
u16  omcid_me_changed(const struct me *me, const u8 *data, u16 attr_mask);
bool omcid_attr_valid(const struct omci_ctx *ctx, u16 class_id, u8 n);
u16  omcid_me_valid_mask(const struct mib *mib, const struct me_class *cls);
u16  omcid_me_drive_mask(const struct mib *mib, const struct me_class *cls);
struct omcid_attr_shown {
	bool defined, readable, writable, set_by_create, uploaded;
	bool held;   /* the stock ONT's record holds it unsupported — absent for the OLT, kept by the module */
};
void omcid_attr_shown(const struct mib *mib, const struct me_class *cls, u8 n, struct omcid_attr_shown *out);
int  mib_init_ex(struct omci_ctx *ctx, struct mib *m);
int  mib_reset_ex(struct omci_ctx *ctx, struct mib *m, bool force);
int  mib_destroy_ex(struct omci_ctx *ctx, struct mib *m);
int  mib_lct_create(struct omci_ctx *ctx, struct mib *m);
int  mib_copy_ex(struct omci_ctx *ctx, struct mib *m);         /* mib_copy: 0, or <0 = snapshot aborted */
bool omcid_me_upload_held(struct mib *m, const struct me *me);
bool omcid_me_uploaded(struct mib *m, const struct me *me);
void mib_data_sync_set(struct mib *m, u8 v);
void mib_copy_arm(struct omci_ctx *ctx, struct mib *m);        /* (re)arm the snapshot's 60-s clean timeout */
bool mib_copy_expire(struct mib *m, u64 now_ms);               /* the vendor's mib_copy_clean_timeout_handle */
u32  mib_upload_next_ext(const struct mib *m, u16 seq, u8 *out, u32 cap);
#define OMCID_EXT_UPLOAD_BUDGET 1966u
#define OMCID_COPY_TIMEOUT_MS   60000u

struct omcid_mibfile_res {
	u32 lines;
	u32 created;      /* MEs created */
	u32 unsupported;  /* lines skipped: class not in the MIB ("Pass non-supported Managed Entity") */
	u32 inactive;     /* '*' lines */
	u32 err_line;     /* the line that stopped the load (0 = read to the end) */
	int err;
	u32 sections;     /* mode section headers read (omcid_mibfile_section) */
	u32 mode_skipped; /* lines of a section that is not the mode in force's */
	char msg[160];
};
int omcid_mibfile_load(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res);
/* a MIB text's MODE SECTION header — a line whose first character is '[' (len bytes, no newline needed):
 * [common] the lines below hold in every mode
 * [mode A B...]... in those of p's modes (1-8 names)
 * 1 = the lines below load in mode (the index in p's modes), 0 = they do not, -1 = not a header this loader reads (another
 * word, no ']', a name p lacks — p NULL or without modes: every name —, none, more than 8): a typo never loads two sections */
struct omcid_persona;
int omcid_mibfile_section(const char *line, u32 len, const struct omcid_persona *p, int mode);
struct omcid_mib_xform;
int omcid_mibfile_load_x(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res,
			 struct omcid_mib_xform *xf);
int omcid_mibfile_line(struct omci_ctx *ctx, struct mib *m, char *line, struct omcid_mibfile_res *res, u16 *cls,
		       u16 *inst, u32 *flags, u8 *data);
/* the instance of the first line of class cls a MIB text states (read as the loader reads a line, any
 * section); -1 = the text states no line of the class */
long omcid_mibfile_text_inst(const char *text, u32 len, u16 cls);

struct omcid_opts {
	const char *mib_path;  /* -p (%1024s); NULL = "/etc/mib.ini" */
	u32  omcc;             /* -o (%u); 0 when not given (-> version 0x82, mask 4) */
	u32  iop_mask;         /* -i (%i) */
	u8   lct_port;         /* -g (%u, stored as a byte); 0xFF = none */
	int  dbg_level;        /* -d (%d); -1 = not given */
	const char *log_path;  /* -l (%1024s) */
	bool console;          /* -c */
	bool trace;            /* -t: accepted, no effect (DATA: jump-table slot = default) */
	u32  given;
};
int omcid_opts_parse(struct omcid_opts *o, int argc, char *const argv[], strbuf *out);
/* -v prints the build record (src/common/omng_build.h: omci-utils-ng's version, release and git commit). The daemon reads it
 * and hands it in before the parse; NULL (or never called) = none found. The pointer is kept. */
void omcid_opts_build_record(const char *rec);

/* ---- startup (omcid_startup.c): omci_init / omci_api_init / omci_api_start ---- */
#define OMCID_FD_ONU      0
#define OMCID_FD_OPTIC    1
#define OMCID_FD_ONU_EV   2
#define OMCID_FD_OPTIC_EV 3
int  omci_api_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size);
void omcid_run_defaults(struct omci_ctx *ctx);     /* lct 0xFF, notify dev 0x0A (the OMCC is omcid_omcc_set's) */
void omcid_omcc_set(struct omci_ctx *ctx, u32 omcc);
int  omci_api_init_seq(struct omci_ctx *ctx);      /* CAPABILITY, PORTMAP, GTC_CFG, then the event start */
int  omci_api_event_start(struct omci_ctx *ctx);   /* event mask, OMCI MT mask, optic event, test mode */
int  omci_api_start(struct omci_ctx *ctx);         /* the GPE bring-up */
int  omci_api_start_resume(struct omci_ctx *ctx);  /* its arm when the line is already up: the meter record + SCE */
int  omci_api_mib_destroy_tail(struct omci_ctx *ctx);   /* mib_destroy's api part (FWD cleanup, the two meter resets) */
#define OMCID_IOC_GPE_CAPABILITY_GET      0x401c0461u
#define OMCID_IOC_ONU_PORTMAP_GET         0x400c0111u
#define OMCID_IOC_GTC_CFG_GET             0x403a0302u
#define OMCID_IOC_GTC_CFG_SET             0x803a0301u
#define OMCID_IOC_GPE_OMCI_MT_ENABLE_SET  0x80040478u
#define OMCID_IOC_OPTIC_EVENT_SET         0x8004dc01u
#define OMCID_IOC_ONU_TEST_MODE_SET       0x8020010bu
#define OMCID_IOC_GPE_FWD_TABLES_CLEANUP  0x20000531u
#define OMCID_IOC_GPE_SCE_VERSION_GET     0xc008054fu
#define OMCID_IOC_ONU_LINE_ENABLE_GET     0x40040108u
#define OMCID_IOC_ONU_LINE_ENABLE_SET     0x80040107u
#define OMCID_IOC_GPE_LL_MODULES_ENABLE   0x80340445u
#define OMCID_IOC_GPE_EXC_QUEUE_CFG_SET   0x80140543u
#define OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET 0xc040040au
#define OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET 0x80400409u
#define OMCID_IOC_GPE_EGRESS_PORT_CFG_GET 0xc018042cu
#define OMCID_IOC_GPE_EGRESS_PORT_CFG_SET 0x8018042bu
#define OMCID_IOC_GPE_METER_CREATE        0x40040410u
#define OMCID_IOC_GPE_METER_DELETE        0x80040411u
#define OMCID_IOC_GPE_METER_CFG_SET       0x801c0412u
#define OMCID_IOC_GPE_METER_CFG_GET       0xc01c0413u
#define OMCID_IOC_GPE_SCE_CONSTANTS_GET   0x40b00524u
#define OMCID_IOC_GPE_SCE_CONSTANTS_SET   0x80b00525u
#define OMCID_EVENT_MASK                  0x00346018u
#define OMCID_SCE_CONSTANTS_SIZE          176u

/* ---- transport helpers (omcid_omci.c) ---- */
u32  omci_tx_wire_len(const u8 *frame, u32 len);
bool omci_rsp_wants_reply(const u8 *frame, u32 len);
#define OMCI_ME_F_ALARM 0x80000000u

#endif /* OMCID_H */
