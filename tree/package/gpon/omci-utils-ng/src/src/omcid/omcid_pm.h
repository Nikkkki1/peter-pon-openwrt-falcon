/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_PM_H
#define OMCID_PM_H

#include "omcid.h"
#include "base/base.h"
#include <sys/socket.h>

/* ========================================================================================= the PM class ids (DATA) */
#define PM_CLS_ETH_PMHD      24u
#define PM_CLS_BRIDGE_PMHD   51u
#define PM_CLS_BP_PMHD       52u
#define PM_CLS_ETH_PMHD2     89u
#define PM_CLS_IPHOST_MON   135u
#define PM_CLS_GEM_PMHD     267u
#define PM_CLS_THR1         273u
#define PM_CLS_THR2         274u
#define PM_CLS_GAL_PMHD     276u
#define PM_CLS_ETH_PMHD3    296u
#define PM_CLS_FEC_PMHD     312u
#define PM_CLS_EFR_DS       321u
#define PM_CLS_EFR_US       322u
#define PM_CLS_EXT_PMHD     334u
#define PM_CLS_CTP_PMHD     341u
#define PM_CLS_ENERGY_PMHD  343u
#define PM_CLS_EXT_PMHD64   425u

/* ============================================================================================ the ioctls (DATA) */
/* LAN magic 7 */
#define PM_IOC_LAN_COUNTER_GET        0xc180070au
#define PM_IOC_LAN_COUNTER_RESET      0x8010070bu
#define PM_IOC_LAN_THRESHOLD_SET      0x8174070cu
#define PM_IOC_LAN_THRESHOLD_GET      0xc174070du
#define PM_IOC_LAN_TOTAL_COUNTER_GET  0xc1740724u
/* GPE magic 4 */
#define PM_IOC_BRIDGE_COUNTER_GET     0xc0140416u
#define PM_IOC_BRIDGE_THRESHOLD_SET   0x800c0417u
#define PM_IOC_BRIDGE_THRESHOLD_GET   0xc00c0418u
#define PM_IOC_TMU_COUNTER_GET        0xc0180421u
#define PM_IOC_GEM_COUNTER_GET        0xc02c042fu
#define PM_IOC_GEM_THRESHOLD_SET      0x80240430u
#define PM_IOC_GEM_THRESHOLD_GET      0xc0240431u
#define PM_IOC_GEM_COUNTER_RESET      0x800c0433u
#define PM_IOC_BP_COUNTER_GET         0xc0340465u
#define PM_IOC_SCE_COUNTER_GET        0xc00c046au
#define PM_IOC_GEM_TOTAL_COUNTER_GET  0xc024046du
#define PM_IOC_BP_TOTAL_COUNTER_GET   0xc02c046fu /* nr 0x6f IOWR 44 */
/* GTC magic 3 */
#define PM_IOC_GTC_STATUS_GET         0x402c0304u
#define PM_IOC_GTC_COUNTER_GET        0xc0b0030eu
#define PM_IOC_GTC_THRESHOLD_SET      0x80a8030fu
#define PM_IOC_GTC_THRESHOLD_GET      0x40a80310u
#define PM_IOC_GTC_COUNTER_RESET      0x80080312u
/* PSM magic 8 (drv_onu_psm.c) */
#define PM_IOC_PSM_COUNTER_GET        0xc020080cu
/* ONU magic 1 */
#define PM_IOC_ONU_SYNC_TIME_SET      0x80080109u

/* ================================================================== driver struct word layouts (DATA: OUR DWARF) */
/* union lan_counter_get_u (384 B = 96 words): in = lan_cnt_interval {index@w0, reset_mask u64 @w1, curr@w3}; out =
 * lan_counters {interval (16 B), val@w4}. lan_cnt_val: rx ictrll_counter @+0x00, sce sce_lan_counter @+0x70, tx
 * octrll_counter @+0xa8, mac mac_counter @+0xf0, tx_drop_events @+0x168. */
#define PM_LAN_GET_WORDS   96u
#define PM_LAN_THR_WORDS   93u   /* lan_cnt_threshold {index, lan_cnt_val} = 372 B; the val starts at w1 */
#define PM_LAN_VAL_RX         0x000u
#define PM_LAN_VAL_SCE        0x070u
#define PM_LAN_VAL_TX         0x0a8u
#define PM_LAN_VAL_MAC        0x0f0u
#define PM_LAN_VAL_TX_DROP    0x168u
/* byte offsets of the u64 fields inside lan_cnt_val */
#define LAN_RX_FRAMES      (PM_LAN_VAL_RX + 0x00u)
#define LAN_RX_BYTES       (PM_LAN_VAL_RX + 0x08u)
#define LAN_RX_UNDERSIZED  (PM_LAN_VAL_RX + 0x10u)
#define LAN_RX_OVERSIZED   (PM_LAN_VAL_RX + 0x18u)
#define LAN_RX64           (PM_LAN_VAL_RX + 0x20u)   /* rx64, rx65, rx128, rx256, rx512, rx1024: +8 each */
#define LAN_RX_BUF_OVF     (PM_LAN_VAL_RX + 0x58u)
#define LAN_RX_MAC_ERROR   (PM_LAN_VAL_RX + 0x68u)
#define LAN_SCE_RX_BC      (PM_LAN_VAL_SCE + 0x00u)
#define LAN_SCE_RX_MC      (PM_LAN_VAL_SCE + 0x08u)
#define LAN_SCE_NON_PPPOE  (PM_LAN_VAL_SCE + 0x18u)
#define LAN_SCE_TX_MC      (PM_LAN_VAL_SCE + 0x20u)
#define LAN_SCE_TX_BC      (PM_LAN_VAL_SCE + 0x28u)
#define LAN_TX_FRAMES      (PM_LAN_VAL_TX + 0x00u)
#define LAN_TX_BYTES       (PM_LAN_VAL_TX + 0x08u)
#define LAN_TX64           (PM_LAN_VAL_TX + 0x10u)   /* tx64..tx1024 +8 each, tx1519 @+0x40 */
#define LAN_TX1519         (PM_LAN_VAL_TX + 0x40u)
#define LAN_MAC_FCS        (PM_LAN_VAL_MAC + 0x00u)
#define LAN_MAC_ALGN       (PM_LAN_VAL_MAC + 0x08u)
#define LAN_MAC_RX_FRAG    (PM_LAN_VAL_MAC + 0x10u)
#define LAN_MAC_TX_BUF_OVF (PM_LAN_VAL_MAC + 0x28u)
#define LAN_MAC_TX_MAC_ERR (PM_LAN_VAL_MAC + 0x30u)
#define LAN_MAC_EXC_COL    (PM_LAN_VAL_MAC + 0x40u)
#define LAN_MAC_LATE_COL   (PM_LAN_VAL_MAC + 0x48u)
#define LAN_MAC_SGL_COL    (PM_LAN_VAL_MAC + 0x50u)
#define LAN_MAC_MUL_COL    (PM_LAN_VAL_MAC + 0x58u)
#define LAN_MAC_DEF_TRANS  (PM_LAN_VAL_MAC + 0x60u)
#define LAN_MAC_CARRIER    (PM_LAN_VAL_MAC + 0x68u)
#define LAN_MAC_SQE        (PM_LAN_VAL_MAC + 0x70u)
#define LAN_TX_DROP        PM_LAN_VAL_TX_DROP
/* gtc_cnt_value (168 B) u64 offsets; gtc_counters = {gtc_cnt_interval {reset_mask, curr} (8 B), val} (176 B) */
#define GTC_FEC_ERROR_CORR    0x28u
#define GTC_FEC_WORDS_CORR    0x30u
#define GTC_FEC_WORDS_UNCORR  0x38u
#define GTC_FEC_WORDS_TOTAL   0x40u
#define GTC_FEC_SECONDS       0x48u
#define GTC_RX_GEM_DROPPED    0x78u
#define GTC_DROP              0x88u
/* gpe_cnt_gem_val (32 B): rx {frames, bytes}, tx {frames, bytes} */
#define GEM_RX_FRAMES 0x00u
#define GEM_RX_BYTES  0x08u
#define GEM_TX_FRAMES 0x10u
#define GEM_TX_BYTES  0x18u
/* gpe_cnt_bridge_port_val (40 B) */
#define BPC_LEARNING_DISCARD 0x00u
#define BPC_IBP_GOOD         0x08u
#define BPC_IBP_DISCARD      0x10u
#define BPC_EBP_GOOD         0x18u

#define OMCID_EV_INTERVAL_END 14u
#define OMCID_STOCK_EVENT_MASK 0x00346018u

/* ================================================================== the PM core API (the main loop / ONU-G call it) */
void omcid_pm_tick(struct omci_ctx *ctx, struct mib *mib, u32 elapsed_ms);
void omcid_pm_interval_end_event(struct omci_ctx *ctx, struct mib *mib);
int  omcid_pm_interval_end(struct omci_ctx *ctx, struct mib *mib, u8 interval_end_time);
int omcid_pm_sync_time(struct omci_ctx *ctx, struct mib *mib);
void omcid_pm_sync_reset(struct omci_ctx *ctx, struct mib *mib);
u8 omcid_pm_interval_end_time(void);

/* the OUTBOUND seam: a Threshold-Crossing Alert is a finished OMCI frame (MIC included) handed to this hook. The alarms/AVC
 * group wires it to omci_tx; the test captures it. NULL = dropped. Returns 0 or <0. */
typedef int (*omcid_pm_notify_fn)(struct omci_ctx *ctx, const u8 *frame, u32 len, void *user);
void omcid_pm_set_notify(omcid_pm_notify_fn fn, void *user, bool extended);
int omcid_pm_tca_frame(u8 *buf, u32 cap, bool extended, u16 class_id, u16 instance, const u8 bitmap[28]);

typedef int (*omcid_pm_iphost_fn)(u16 iphost_me, u32 out[6], void *user);
void omcid_pm_set_iphost_source(omcid_pm_iphost_fn fn, void *user);
struct omcid_pm_iphost_files {
	long (*read)(const char *path, char *buf, u32 cap, void *user);
	void *user;
};
int omcid_pm_iphost_proc(u16 iphost_me, u32 out[6], void *user);
int omcid_pm_proc_counter(const char *text, const char *prefix, const char *name, u32 *out);

enum { OMCID_PMSRC_NONE = 0, OMCID_PMSRC_GEM_RXF_SUM, OMCID_PMSRC_GEM_TXF_SUM, OMCID_PMSRC__N };
const char *omcid_pm_source_word(u8 id);          /* the word of source id (1 ..), NULL for 0 and past the last */
void omcid_pm_persona_class(struct me_class *cls); /* the PM group's actions + shutdown on a persona's PM class (the loader) */

/* ================================================================================ the omci_api PM layer (PURE) */
/* Return 0 or <0 (-errno from the device, OMCI_API_ERROR / OMCI_API_NOT_FOUND from a mapper miss); every out pointer is a
 * u64. curr = 1 for the current interval (Get-current-data), 0 for the previous one (Get). */
int omci_api_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[14]);
int omci_api_ethernet_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_ethernet_pmhd2_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *pppoe);
int omci_api_ethernet_pmhd2_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_ethernet_pmhd3_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_pmhd3_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]);
int omci_api_ethernet_ds_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_ds_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_ethernet_us_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14]);
int omci_api_ethernet_us_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4]);
int omci_api_ethernet_us_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id);
int omci_api_mac_bridge_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 *learn_discard);
int omci_api_mac_bridge_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_mac_bridge_port_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *fwd, u64 *delay,
					   u64 *recv, u64 *recv_discard);
int omci_api_mac_bridge_port_total_get(struct omci_ctx *ctx, u16 me_id, u64 *in_good, u64 *in_discard);
/* a GEM port's received totals (frames, bytes) and a LAN port's multicast frames sent toward the router,
 * both 64-bit since the driver loaded and never cleared by the read (omcid_api_pm.c). 0, or < 0 */
int omci_api_gem_rx_total_get(struct omci_ctx *ctx, u32 gpix, u64 *frames, u64 *bytes);
int omci_api_lan_tx_mc_total_get(struct omci_ctx *ctx, u32 lan, u64 *mc);
/* a GEM port's frame totals both ways (received from the OLT, sent to it) — the same 64-bit totals since the
 * driver loaded, never cleared by the read. 0, or < 0 */
int omci_api_gem_frames_total_get(struct omci_ctx *ctx, u32 gpix, u64 *rx_frames, u64 *tx_frames);
int omci_api_mac_bridge_port_eth_pmhd_mtu_exceeded_discard_cnt_get(struct omci_ctx *ctx, u16 pptp_me_id, bool curr,
								    bool reset, u64 *cnt);
int omci_api_gem_port_pmhd_cnt_get(struct omci_ctx *ctx, u32 gpix, bool reset, bool curr, u64 *tx_frames,
				   u64 *rx_frames, u64 *rx_bytes, u64 *tx_bytes, u32 *lost);
int omci_api_gem_port_pmhd_thr_set(struct omci_ctx *ctx, u32 gpix, u32 a, u32 b, u32 c, u32 d, u32 e);
#define OMCID_PM_GPIX_NONE 0xffffffffu   /* the PMHD's CTP is gone: the GTC reset only */
int omci_api_gem_port_pmhd_cnt_reset(struct omci_ctx *ctx, u32 gpix);
int omci_api_fec_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 out[4], u16 *fec_seconds);
int omci_api_fec_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[5]);
int omci_api_gal_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *discarded);
int omci_api_gal_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0);
int omci_api_energy_consumption_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *doze,
					     u64 *cyclic);
#define PM_EXT_UNAVAILABLE 4
int omci_api_eth_ext_pmhd_total_cnt_get(struct omci_ctx *ctx, u16 parent_class, u16 parent_me, u8 dir, u64 out[14]);

int omci_pm_bp_lan_get(struct omci_ctx *ctx, u16 bp_me_id, u8 *lan);
int omci_pm_gemctp_gpix(struct omci_ctx *ctx, u16 ctp_me_id, u32 *gpix);

#endif /* OMCID_PM_H */
