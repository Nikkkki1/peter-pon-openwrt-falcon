/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd_live.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include "crc32/crc32.h"
#include <string.h>
#include <stdio.h>

#define R(id, kind, src, w, per, op, fl, mul, div, key, cli) { id, kind, src, w, per, op, fl, { 0, 0 }, mul, div, key, cli }
#define G NGD_LK_GAUGE
#define RT NGD_LK_RATE
#define ST NGD_LK_STATE
#define F NGD_LIVE_PER_FAST
#define M NGD_LIVE_PER_MID
#define S NGD_LIVE_PER_SLOW
#define K NGD_LIVE_F_SLOW
#define W64 NGD_LIVE_W64
#define W32 NGD_LIVE_W32

static const struct ngd_live_cli c_lanpsg = { NGD_LIVE_DEV_ONU, 1, -1, 0, "lanpsg", { 0, 0, 0, 0 }, "link_status" };  /* NONE */
static const struct ngd_live_cli c_lantcg = { NGD_LIVE_DEV_ONU, 1, -1, 0, "lantcg", { 0, 0, 0, 0 }, "rx_bytes" };     /* MBX, no reset */
static const struct ngd_live_cli c_gtctcg = { NGD_LIVE_DEV_ONU, 0, -1, 0, "gtctcg", { 0, 0, 0, 0 }, "bip" };          /* NONE */
static const struct ngd_live_cli c_gtcrg = { NGD_LIVE_DEV_ONU, 0, -1, 0, "gtcrg", { 0, 0, 0, 0 }, "ranged_delay" };   /* NONE */
static const struct ngd_live_cli c_gpeigsg = { NGD_LIVE_DEV_ONU, 0, -1, 0, "gpeigsg", { 0, 0, 0, 0 }, "gocc" };       /* NONE */
static const struct ngd_live_cli c_gpetgsg = { NGD_LIVE_DEV_ONU, 0, -1, 0, "gpetgsg", { 0, 0, 0, 0 }, "gocc" };       /* NONE */
static const struct ngd_live_cli c_sce_exc = { NGD_LIVE_DEV_ONU, 2, -1, 0, "gpe_sce_counter_get", { 10, 0, 0, 0 },    /* MBX */
					       "counter" };
const struct ngd_live_cli ngd_live_cli_scesg = { NGD_LIVE_DEV_ONU, 0, -1, 0, "scesg", { 0, 0, 0, 0 }, "terr" };     /* NONE */
const struct ngd_live_cli ngd_live_cli_gtcsg = { NGD_LIVE_DEV_ONU, 0, -1, 0, "gtcsg", { 0, 0, 0, 0 }, "onu_id" };   /* COR(o), B27 */
const struct ngd_live_cli ngd_live_cli_gpesg = { NGD_LIVE_DEV_ONU, 0, -1, 0, "gpesg", { 0, 0, 0, 0 }, "num_pe" };   /* NONE */
const struct ngd_live_cli ngd_live_cli_opticvg = { NGD_LIVE_DEV_OPTIC, 0, -1, 0, "opticvg", { 0, 0, 0, 0 }, "version" }; /* NONE */
/* the template of sce.discard_ps's nine calls (args[1] = the ingress queue, 0..8) */
const struct ngd_live_cli ngd_live_cli_sce_discard = { NGD_LIVE_DEV_ONU, 2, -1, 0, "gpe_sce_counter_get", { 3, 0, 0, 0 },
						       "counter" };
/* the template of the queue discard reads: `gpetcg 0 <q>` = gpe_tmu_counter_get, counter type 0 (an egress queue), IND (QMTC
 * 0x270 written, QDCT read; no reset argument, and a read does not clear the count). args[1] = the queue */
const struct ngd_live_cli ngd_live_cli_qdrop = { NGD_LIVE_DEV_ONU, 2, -1, 0, "gpetcg", { 0, 0, 0, 0 }, "dropped_frames" };
#define GEMC(i) { NGD_LIVE_DEV_ONU, 1, -1, 0, "gpegtcg", { i, 0, 0, 0 }, "rx_bytes" }
const struct ngd_live_cli ngd_live_cli_gpegtcg[NGD_LIVE_GEMS] = { GEMC(0), GEMC(1), GEMC(2), GEMC(3), GEMC(4), GEMC(5), GEMC(6),
								  GEMC(7), GEMC(8), GEMC(9), GEMC(10), GEMC(11), GEMC(12),
								  GEMC(13), GEMC(14), GEMC(15) };
#undef GEMC

const struct ngd_live_row ngd_live_rows[] = {
	/* phase 1: every row kept in the SLOW ring */
	R("cpu.util_pm",    NGD_LK_RATIO, NGD_LS_CPU,        W64, F, 0, K, 1, 1, NULL, NULL),
	R("cpu.util0_pm",   NGD_LK_RATIO, NGD_LS_CPU,        W64, F, 0, K, 1, 1, "cpu0", NULL),
	R("cpu.util1_pm",   NGD_LK_RATIO, NGD_LS_CPU,        W64, F, 0, K, 1, 1, "cpu1", NULL),
	R("cpu.load1_x100", G,  NGD_LS_LOAD1,      0, F, 0, K, 1, 1, NULL, NULL),
	R("cpu.ctxt_hz",    RT, NGD_LS_CTXT,       W64, F, 0, K, 1, 1, NULL, NULL),
	R("cpu.irq_hz",     RT, NGD_LS_INTR,       W64, F, 0, K, 1, 1, NULL, NULL),
	R("mem.avail_kb",   G,  NGD_LS_MEMINFO,    0, F, 0, K, 1, 1, "MemAvailable", NULL),
	R("mem.free_kb",    G,  NGD_LS_MEMINFO,    0, F, 0, K, 1, 1, "MemFree", NULL),
	R("mem.cached_kb",  G,  NGD_LS_MEMINFO,    0, F, 0, K, 1, 1, "Cached", NULL),
	R("mem.shmem_kb",   G,  NGD_LS_MEMINFO,    0, F, 0, K, 1, 1, "Shmem", NULL),
	R("net.conntrack",  G,  NGD_LS_CONNTRACK,  0, F, 0, K, 1, 1, NULL, NULL),
	R("pon.state",      ST, NGD_LS_PLOAM_CUR,  0, F, 0, K, 1, 1, NULL, NULL),
	R("pon.prev_state", ST, NGD_LS_PLOAM_PREV, 0, F, 0, K, 1, 1, NULL, NULL),
	R("live.sample_us", G,  NGD_LS_SELF,       0, F, 0, K, 1, 1, NULL, NULL),
	R("pon.los",          ST, NGD_LS_BOSA_RX, 0, F, NGD_OP_LOS, K, 1, 1, NULL, NULL),
	R("pon.lol",          ST, NGD_LS_BOSA_RX, 0, F, NGD_OP_LOL, 0, 1, 1, NULL, NULL),
	R("optic.rx_nw",      G,  NGD_LS_BOSA_RX, 0, F, NGD_OP_RX_NW, K, 1, 1, NULL, NULL),
	R("optic.tx_nw",      G,  NGD_LS_BOSA_TX, 0, F, NGD_OP_TX_NW, K, 1, 1, NULL, NULL),
	R("optic.tx_on",      ST, NGD_LS_BOSA_TX, 0, F, NGD_OP_TX_ON, 0, 1, 1, NULL, NULL),
	R("optic.bias_ua",    G,  NGD_LS_BOSA_TX, 0, F, NGD_OP_BIAS, K, 1, 1, NULL, NULL),
	R("optic.mod_ua",     G,  NGD_LS_BOSA_TX, 0, F, NGD_OP_MOD, 0, 1, 1, NULL, NULL),
	R("optic.laser_c100", G,  NGD_LS_LASER_T, 0, F, 0, K, 1, 1, NULL, NULL),
	R("soc.die_c100",     G,  NGD_LS_DIE_T,   0, F, 0, K, 1, 1, NULL, NULL),
	R("optic.vcc_mv",     G,  NGD_LS_VCC,     0, F, 0, K, 1, 1, NULL, NULL),
	R("uni.link",    ST, NGD_LS_CLI, 0, F, NGD_OP_INT, K, 1, 1, "link_status", &c_lanpsg),
	R("uni.duplex",  ST, NGD_LS_CLI, 0, F, NGD_OP_INT, 0, 1, 1, "phy_duplex", &c_lanpsg),
	/* bytes: 64-bit hardware counters (ictrll rxbcntl/h, octrll txbcntl/h — DATA, our driver's ictrll/octrll_counter_get);
	 * frames: 32-bit registers (rxpcnt, txpcnt) zero-extended. kbit/s = bytes x 8 / 1000 */
	R("uni.rx_kbps", RT, NGD_LS_CLI, W64, F, NGD_OP_INT, K, 8, 1000, "rx_bytes", &c_lantcg),
	R("uni.tx_kbps", RT, NGD_LS_CLI, W64, F, NGD_OP_INT, K, 8, 1000, "tx_bytes", &c_lantcg),
	R("uni.rx_pps",  RT, NGD_LS_CLI, W32, F, NGD_OP_INT, K, 1, 1, "rx_frames", &c_lantcg),
	R("uni.tx_pps",  RT, NGD_LS_CLI, W32, F, NGD_OP_INT, K, 1, 1, "tx_frames", &c_lantcg),
	R("irq.gtc_ds_hz", RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "gtc_ds", NULL),
	R("irq.gtc_us_hz", RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "gtc_us", NULL),
	R("irq.fsqm_hz",   RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "fsqm", NULL),
	R("irq.tmu_hz",    RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "tmu", NULL),
	R("irq.link_hz",   RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "link", NULL),
	R("irq.config_hz", RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "config", NULL),
	R("irq.pma_rx_hz", RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "pma_rx", NULL),
	R("irq.pma_tx_hz", RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "pma_tx", NULL),
	R("irq.timer_hz",  RT, NGD_LS_IRQ, W32, F, 0, 0, 1, 1, "timer", NULL),
	R("gtc.hec_corr_ps",   RT, NGD_LS_CLI, W32, M, NGD_OP_INT, K, 1000, 1, "hec_error_corr", &c_gtctcg),
	R("gtc.hec_uncorr_ps", RT, NGD_LS_CLI, W32, M, NGD_OP_INT, K, 1000, 1, "hec_error_uncorr", &c_gtctcg),
	R("gtc.bip_ps",        RT, NGD_LS_CLI, W32, M, NGD_OP_INT, K, 1000, 1, "bip", &c_gtctcg),
	R("gtc.fec_corr_ps",   RT, NGD_LS_CLI, W32, M, NGD_OP_INT, K, 1000, 1, "fec_error_corr", &c_gtctcg),
	R("gtc.fec_uncorr_ps", RT, NGD_LS_CLI, W32, M, NGD_OP_INT, K, 1000, 1, "fec_words_uncorr", &c_gtctcg),
	R("gtc.drop_ps",       RT, NGD_LS_CLI, W32, M, NGD_OP_INT, K, 1000, 1, "rx_gem_frames_dropped", &c_gtctcg),
	R("gtc.eqd",           G,  NGD_LS_CLI, 0, S, NGD_OP_INT, K, 1, 1, "ranged_delay", &c_gtcrg),
	R("psm.state",         ST, NGD_LS_PSM, 0, S, 0, 0, 1, 1, NULL, NULL),
	R("pe.busy_pm",   G, NGD_LS_PE, 0, F, NGD_OP_PE_BUSY, K, 1, 1, NULL, NULL),
	R("pe.0.busy_pm", G, NGD_LS_PE, 0, F, NGD_OP_PE_BUSY_P, 0, 1, 1, "0", NULL),
	R("pe.1.busy_pm", G, NGD_LS_PE, 0, F, NGD_OP_PE_BUSY_P, 0, 1, 1, "1", NULL),
	R("pe.2.busy_pm", G, NGD_LS_PE, 0, F, NGD_OP_PE_BUSY_P, 0, 1, 1, "2", NULL),
	R("pe.3.busy_pm", G, NGD_LS_PE, 0, F, NGD_OP_PE_BUSY_P, 0, 1, 1, "3", NULL),
	R("pe.4.busy_pm", G, NGD_LS_PE, 0, F, NGD_OP_PE_BUSY_P, 0, 1, 1, "4", NULL),   /* PEs 4 and 5: null unless they run */
	R("pe.5.busy_pm", G, NGD_LS_PE, 0, F, NGD_OP_PE_BUSY_P, 0, 1, 1, "5", NULL),
	R("pe.pool_free", G, NGD_LS_PE, 0, F, NGD_OP_PE_FREE, K, 1, 1, NULL, NULL),
	R("pe.view_us",   G, NGD_LS_PE, 0, F, NGD_OP_PE_VIEW_US, 0, 1, 1, NULL, NULL),
	R("iqm.q0_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "0", NULL),
	R("iqm.q1_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "1", NULL),
	R("iqm.q2_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "2", NULL),
	R("iqm.q3_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "3", NULL),
	R("iqm.q4_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "4", NULL),
	R("iqm.q5_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "5", NULL),
	R("iqm.q6_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "6", NULL),
	R("iqm.q7_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "7", NULL),
	R("iqm.q8_pps", RT, NGD_LS_PE, W32, F, NGD_OP_PE_IQT, 0, 1, 1, "8", NULL),
	R("iqm.occ",      G,  NGD_LS_CLI, 0, M, NGD_OP_INT, 0, 1, 1, "gocc", &c_gpeigsg),
	R("iqm.drop_ps",  RT, NGD_LS_CLI, W32, M, NGD_OP_INT, K, 1000, 1, "gpdc", &c_gpeigsg),
	R("tmu.occ",      G,  NGD_LS_CLI, 0, M, NGD_OP_INT, 0, 1, 1, "gocc", &c_gpetgsg),
	R("tmu.free_pdu", G,  NGD_LS_CLI, 0, M, NGD_OP_INT, 0, 1, 1, "fpcr", &c_gpetgsg),
	R("tmu.drop_ps",  RT, NGD_LS_CLI, W64, M, NGD_OP_SUM, K, 1000, 1, "gpdc", &c_gpetgsg),
	R("pe.health",    ST, NGD_LS_CLI, 0, S, NGD_OP_HEALTH, K, 1, 1, NULL, &ngd_live_cli_scesg),
	R("sce.exc_lost_ps", RT, NGD_LS_CLI, W32, S, NGD_OP_INT, K, 1000, 1, "counter", &c_sce_exc),
	R("sce.discard_ps",  RT, NGD_LS_SCE_DISCARD, W64, S, 0, K, 1000, 1, NULL, &ngd_live_cli_sce_discard),
#define GEM(i, k) R("gem." #i ".rx_kbps", RT, NGD_LS_CLI, W64, F, NGD_OP_INT, k | NGD_LIVE_F_GEM | NGD_LIVE_F_PEAK, 8, 1000, \
		 "rx_bytes", &ngd_live_cli_gpegtcg[i]), \
	       R("gem." #i ".tx_kbps", RT, NGD_LS_CLI, W64, F, NGD_OP_INT, k | NGD_LIVE_F_GEM | NGD_LIVE_F_PEAK, 8, 1000, \
		 "tx_bytes", &ngd_live_cli_gpegtcg[i])
	GEM(0, K), GEM(1, K), GEM(2, K), GEM(3, K), GEM(4, K), GEM(5, K), GEM(6, K), GEM(7, K),
	GEM(8, 0), GEM(9, 0), GEM(10, 0), GEM(11, 0), GEM(12, 0), GEM(13, 0), GEM(14, 0), GEM(15, 0),
#undef GEM
	/* numbers that had been filed as "not measurable" and are
	 * already readable with no driver change.
	 * the irq + softirq share of the CPU (/proc/stat, tick-sampled: CONFIG_IRQ_TIME_ACCOUNTING is off) */
	R("cpu.irq_pm",        NGD_LK_RATIO, NGD_LS_CPU, W64, F, NGD_OP_CPU_IRQ, 0, 1, 1, NULL, NULL),
	R("uni.speed_mbps",    ST, NGD_LS_CLI, 0, F, NGD_OP_SPEED, K, 1, 1, "link_status", &c_lanpsg),
	R("pon.us_grant_kbps", RT, NGD_LS_CLI, W32, F, NGD_OP_INT, K | NGD_LIVE_F_PEAK, 8, 1000, "tx_gem_bytes_total", &c_gtctcg),
	R("pon.us_alloc_ps",   RT, NGD_LS_CLI, W32, M, NGD_OP_INT, 0, 1000, 1, "allocations_total", &c_gtctcg),
	/* per GPON ISR thread — the driver's since-load worst run (µs, /proc/driver/onu/status, no read effect) and the thread's
	 * CPU share (per mille; /proc/<pid>/stat utime + stime in USER_HZ = 100 ticks: x 10 x 1000 / ms) */
#define IRQS(n) R("irq." n ".max_us", G, NGD_LS_ONU_STATUS, 0, S, 0, 0, 1, 1, n, NULL), \
		R("irq." n ".cpu_pm", RT, NGD_LS_IRQ_THREAD, W64, M, 0, 0, 10, 1, n, NULL)
	IRQS("gtc_ds"), IRQS("gtc_us"), IRQS("tmu"), IRQS("link"), IRQS("config"),
#undef IRQS
#define TSE(n) R("tse." n ".busy_pm", G, NGD_LS_PE, 0, F, NGD_OP_PE_TSE, 0, 1, 1, n, NULL)
	TSE("0"), TSE("1"), TSE("2"), TSE("3"), TSE("4"), TSE("5"),
#undef TSE
	/* the FSQM pool's peak occupancy since the ratchet was armed (segments of 64 bytes). STATE, not GAUGE: a ratchet
	 * value whose SLOW sample must be the value at the minute's end (a mean would understate a peak reached mid-minute) */
	R("fsqm.peak_used",  ST, NGD_LS_PE, 0, F, NGD_OP_PE_FSQM_USED, K, 1, 1, NULL, NULL),
	R("fsqm.min_free",   ST, NGD_LS_PE, 0, F, NGD_OP_PE_FSQM_MIN, 0, 1, 1, NULL, NULL),
	R("fsqm.pool",       ST, NGD_LS_PE, 0, F, NGD_OP_PE_FSQM_POOL, 0, 1, 1, NULL, NULL),
	R("fsqm.peak_state", ST, NGD_LS_PE, 0, F, NGD_OP_PE_FSQM_STATE, 0, 1, 1, NULL, NULL),
	R("fsqm.t4u_irqs",   ST, NGD_LS_PE, 0, F, NGD_OP_PE_FSQM_IRQS, 0, 1, 1, NULL, NULL),
	/* the gtcag alarm set without its acknowledge. alarm.<f> = the field NOW (0/1); alarm.<f>.sets = acks + latch
	 * (mod 2^31), a since-GTC-init count of the times f was set — the page's "set since T" is alarm.<f>.sets(now) >
	 * alarm.<f>.sets(T) (exact unless alarm.latch_resets moved in between); counts, not per-interval deltas, so the
	 * answer is the difference of two samples of ANY ring (a SLOW STATE sample = the minute's last value) and survives a page
	 * that was closed in between. alarm.any and alarm.sets are kept 24 h */
	R("alarm.any", ST, NGD_LS_GTC_ALARM, 0, F, NGD_OP_GA_ANY, K, 1, 1, NULL, NULL),
#define GAL(id, f) R("alarm." id, ST, NGD_LS_GTC_ALARM, 0, F, NGD_OP_GA_LVL, 0, 1, 1, f, NULL)
#define GAS(id, f) R("alarm." id ".sets", ST, NGD_LS_GTC_ALARM, 0, F, NGD_OP_GA_SETS, 0, 1, 1, f, NULL)
#define GA2(X) X("sig_fail", "sig_fail"), X("sig_degrade", "sig_degrade"), X("loss_of_signal", "loss_of_signal"), \
	X("gem_lof", "loss_of_gem_frame"), X("gem_stv", "gem_frame_starvation"), X("gtc_lof", "loss_of_gtc_frame"), \
	X("gtc_lsf", "loss_of_gtc_superframe"), X("ploam_rx_error", "ploam_rx_error"), \
	X("ploam_rx_buffer_error", "ploam_rx_buffer_error"), X("ploam_tx_buffer_error", "ploam_tx_buffer_error"), \
	X("counter_overflow", "counter_overflow"), X("plen_warning", "plen_warning"), X("plen_error", "plen_error"), \
	X("loss_of_allocation", "loss_of_allocation")
	GA2(GAL),
	GAL("ploam_dis", "ploam_dis"), GAL("ploam_dact", "ploam_dact"), GAL("ploam_mis", "ploam_mis"), GAL("ploam_mem", "ploam_mem"),
	GAL("ploam_suf", "ploam_suf"),
	GA2(GAS),
#undef GA2
#undef GAL
#undef GAS
	R("alarm.sets",         ST, NGD_LS_GTC_ALARM, 0, F, NGD_OP_GA_SETS_ALL, K, 1, 1, NULL, NULL),
	R("alarm.latch_resets", ST, NGD_LS_GTC_ALARM, 0, F, NGD_OP_GA_RESETS, 0, 1, 1, NULL, NULL),
	R("pon.tree_us_pm",     G,  NGD_LS_TREE, 0, F, NGD_OP_TREE_NOW, 0, 1, 1, NULL, NULL),
	R("pon.tree_us_max_pm", ST, NGD_LS_TREE, 0, F, NGD_OP_TREE_MAX, K, 1, 1, NULL, NULL),
	R("pon.tree_us_class",  ST, NGD_LS_TREE, 0, F, NGD_OP_TREE_CLASS, K, 1, 1, NULL, NULL),
	/* /proc/driver/onu/pon_load's raw cumulative counters, differenced between two samples (ngd_live.h
	 * struct ngd_pl_state, one pure function per row), read in the same sample as the three rows above (the class gates the
	 * upstream mean). The B55 rows above keep their meaning. Kept 24 h: the upstream mean, the module's own downstream and the
	 * whole fibre's downstream (a SLOW sample = the minute's mean of them while a page watches, else the minute's own figure) */
	R("pon.tree_us_mean_pm",  G,  NGD_LS_TREE, 0, F, NGD_OP_PL_US_MEAN, K, 1, 1, NULL, NULL),
	R("pon.own_ds_kbps",      G,  NGD_LS_TREE, 0, F, NGD_OP_PL_OWN_DS, K, 1, 1, NULL, NULL),
	R("pon.mc_ds_kbps",       G,  NGD_LS_TREE, 0, F, NGD_OP_PL_MC_DS, 0, 1, 1, NULL, NULL),
	R("pon.tree_ds_pm",       G,  NGD_LS_TREE, 0, F, NGD_OP_PL_TREE_DS, K, 1, 1, NULL, NULL),
	R("pon.tree_ds_max_pm",   ST, NGD_LS_TREE, 0, F, NGD_OP_PL_TREE_DS_MAX, 0, 1, 1, NULL, NULL),
	R("pon.sweep_state",      ST, NGD_LS_TREE, 0, F, NGD_OP_PL_SWEEP, 0, 1, 1, NULL, NULL),
	R("pon.ds_ports",       ST, NGD_LS_GEM_PORTS, 0, S, NGD_OP_GP_DS, 0, 1, 1, NULL, NULL),
	R("pon.ds_ports_enc",   ST, NGD_LS_GEM_PORTS, 0, S, NGD_OP_GP_DS_ENC, 0, 1, 1, NULL, NULL),
	/* upstream allocations the module's GTC rejected (gtctcg allocations_lost = GTC REJ_TC 0x2F8, 32-bit): the SAME reply as
	 * pon.us_alloc_ps, read in the same sample (cli_get: one gtctcg per sample) — no new driver call */
	R("pon.us_refused_ps",  RT, NGD_LS_CLI, W32, M, NGD_OP_INT, 0, 1000, 1, "allocations_lost", &c_gtctcg),
	/* the router lane (/proc/driver/onu/host_lane, memory only): 8b/10b receive errors per second (milli-events, as every _ps),
	 * losses of sync absorbed before the link was taken down, losses that took it down (counts since the driver loaded) */
	R("lane.rx_err_ps",     RT, NGD_LS_HOST_LANE, W32, F, NGD_OP_HL_RX_ERR, 0, 1000, 1, NULL, NULL),
	R("lane.loss_absorbed", ST, NGD_LS_HOST_LANE, 0, F, NGD_OP_HL_ABSORBED, 0, 1, 1, NULL, NULL),
	R("lane.loss_down",     ST, NGD_LS_HOST_LANE, 0, F, NGD_OP_HL_DOWN, 0, 1, 1, NULL, NULL),
	/* the upstream pause (/proc/driver/onu/us_pause): off, accepted, sent unasked, declined, not at this speed, waiting, refused
	 * marks — ngd_up_state */
	R("lane.pause",         ST, NGD_LS_US_PAUSE, 0, F, NGD_OP_UP_STATE, 0, 1, 1, NULL, NULL),
	/* the egress queues' own discards per direction (milli-frames per second, as every _ps): what tmu.drop_ps does not see — that
	 * row sums the GLOBAL-threshold discards, which stay 0 while one queue tail-drops. MID, not FAST: one `gpetcg` per queue
	 * (~50-95 µs each, like the other indirect TMU reads), and a line with two T-CONTs has 16 upstream queues + 8 downstream,
	 * over a millisecond per read. Kept 24 h. Never a drop-recorder column: a saturated upload drops by design */
	R("tmu.us_drop_ps",     RT, NGD_LS_QDROP, W64, M, NGD_OP_QD_UP, K, 1000, 1, NULL, &ngd_live_cli_qdrop),
	R("tmu.ds_drop_ps",     RT, NGD_LS_QDROP, W64, M, NGD_OP_QD_DOWN, K, 1000, 1, NULL, &ngd_live_cli_qdrop),
	/* the downstream capacity pon.tree_ds_pm is a share of (FEC on / off as the same read of pon_load says): the fibre bars
	 * divide this module's own downstream and the TV by it, so the three parts are shares of one capacity. Not kept 24 h */
	R("pon.ds_cap_kbps",    ST, NGD_LS_TREE, 0, F, NGD_OP_PL_DS_CAP, 0, 1, 1, NULL, NULL),
};
_Static_assert(sizeof ngd_live_rows / sizeof ngd_live_rows[0] == NGD_LIVE_N, "NGD_LIVE_N = the registry's rows");
#undef R
#undef G
#undef RT
#undef ST
#undef F
#undef M
#undef S
#undef K
#undef W64
#undef W32

static const char *const never_verbs[] = {
	"gtcag", "gtc_alarm_get", "gtc_counter_get", "gpegcg", "gpe_gem_counter_get", "lan_counter_get", "psm_counter_get",
	"gpe_bridge_counter_get", "gpe_bridge_port_counter_get", "gtctcr", "gtc_total_counter_reset", "lanplsg",
	"lan_port_lpi_status_get", "calmr1490g", "cal_measure_rssi_1490_get", "gtccg", "gtc_cfg_get", "gtcpg", "gtc_password_get",
	"wolcg", "onurg", "onu_register_get",
};

bool ngd_live_verb_forbidden(const char *verb)
{
	for (u32 i = 0; i < ARRAY_LEN(never_verbs); i++)
		if (str_eq(verb, never_verbs[i])) return true;
	/* every *_counter_reset, every cal_*_find */
	size_t n = strlen(verb);
	if (n >= 14 && str_eq(verb + n - 14, "_counter_reset")) return true;
	if (str_startswith(verb, "cal_") && n >= 5 && str_eq(verb + n - 5, "_find")) return true;
	return false;
}

/* ============================================================================================ the PON tree */
s32 ngd_tree_extent_pm(u32 word)
{
	u32 mn = word >> 16, mx = word & 0xffffu;
	if (mn > mx || mx >= NGD_TREE_FRAME_B) return NGD_LIVE_NULL;
	return (s32)((mx + 1u) * 1000u / NGD_TREE_FRAME_B);
}

void ngd_tree_feed(struct ngd_tree *T, u64 t_ms, s32 ploam, bool have, u32 word, u32 age_ms)
{
	s32 pm;
	T->now_pm = NGD_LIVE_NULL;
	if (ploam < 0) return;                            /* the state is unknown: neither a value nor the end of a session */
	if (ploam != 5) {                                 /* out of O5: the session ends (a new one starts at the next O5 sample) */
		memset(T, 0, sizeof *T);
		T->now_pm = NGD_LIVE_NULL;
		return;
	}
	T->in_o5 = true;
	if (!have || age_ms > NGD_TREE_FRESH_MS) return; /* no latch, or the driver stopped resetting: the latch only ages */
	if ((pm = ngd_tree_extent_pm(word)) == NGD_LIVE_NULL) return;
	T->now_pm = pm;
	if (!T->n_valid) T->first_ms = t_ms;
	T->last_ms = t_ms;
	if (T->n_valid < 0xffffffffu) T->n_valid++;
	if (pm < (s32)NGD_TREE_FLOOR_PM && T->n_low < 0xffffffffu) T->n_low++;
	T->t[T->head] = t_ms;
	T->pm[T->head] = (u16)pm;
	T->head = (T->head + 1u) % NGD_TREE_RING;
	if (T->n < NGD_TREE_RING) T->n++;
}

s32 ngd_tree_max_pm(const struct ngd_tree *T, u64 now_ms)
{
	s32 best = NGD_LIVE_NULL;
	for (u32 k = 0; k < T->n; k++) {
		u32 i = (T->head + NGD_TREE_RING - 1u - k) % NGD_TREE_RING;
		if (T->t[i] > now_ms || now_ms - T->t[i] >= NGD_TREE_WIN_MS) continue;
		if (best == NGD_LIVE_NULL || (s32)T->pm[i] > best) best = T->pm[i];
	}
	return best;
}

s32 ngd_tree_class(const struct ngd_tree *T)
{
	if (!T->in_o5) return NGD_LIVE_NULL;
	if (T->n_low) return NGD_TREE_VARIES;
	if (T->n_valid >= NGD_TREE_PIN_N && T->last_ms - T->first_ms >= NGD_TREE_PIN_MS) return NGD_TREE_PINNED;
	return NGD_TREE_UNKNOWN;
}

/* ============================================================================================ the shared fibre */
const char *const ngd_pl_keys[NGD_PL_N] = {
	[NGD_PL_PLOAM] = "ploam_state", [NGD_PL_FEC] = "ds_fec", [NGD_PL_US_SAMPLES] = "us_samples",
	[NGD_PL_US_EXT_SUM] = "us_extent_pm_sum", [NGD_PL_US_SKIPPED] = "us_skipped", [NGD_PL_FRM_RESETS] = "frm_resets",
	[NGD_PL_RX_FRAMES] = "ds_rx_frames", [NGD_PL_RX_BYTES] = "ds_rx_bytes", [NGD_PL_MC_BYTES] = "ds_mc_bytes",
	[NGD_PL_MC_GEN] = "ds_mc_gen", [NGD_PL_SWEEP_MODE] = "sweep_mode", [NGD_PL_SWEEP_LATCHED] = "sweep_latched",
	[NGD_PL_SWEEP_TRIPS] = "sweep_trips", [NGD_PL_SWEEP_LAST_TRIP] = "sweep_last_trip", [NGD_PL_SWEEPS] = "sweeps",
	[NGD_PL_FOREIGN_SUM] = "ds_foreign_bps_sum", [NGD_PL_CLOSED_BYTES] = "ds_closed_bytes", [NGD_PL_CLOSED_NS] = "ds_closed_ns",
};
#define PLB(k) (1u << (k))

static bool pl_ws(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* the largest value a field may hold (the 32-bit registers, the 0/1 flags, the sweep's four modes) */
static u64 pl_max(u32 k)
{
	switch (k) {
	case NGD_PL_FEC: case NGD_PL_SWEEP_LATCHED: return 1u;
	case NGD_PL_SWEEP_MODE: return 3u;
	case NGD_PL_RX_FRAMES: case NGD_PL_RX_BYTES: return 0xffffffffu;
	default: return ~(u64)0;
	}
}

void ngd_pl_parse(const char *s, u32 n, u64 t_ms, struct ngd_pl *p)
{
	bool ver = false;
	memset(p, 0, sizeof *p);
	p->t_ms = t_ms;
	for (u32 i = 0; i < n;) {
		u32 j;
		const char *eq, *e;
		u64 x;
		while (i < n && pl_ws(s[i])) i++;
		for (j = i; j < n && !pl_ws(s[j]); j++) {}
		if (j >= n) break;                            /* no whitespace after it: the read was cut short */
		eq = memchr(s + i, '=', j - i);
		if (eq && eq > s + i && parse_u64(eq + 1, &e, 0, &x) == 0 && e == s + j) {
			u32 kl = (u32)(eq - (s + i));
			if (kl == 16 && !memcmp(s + i, "pon_load_version", 16)) {
				ver = x == NGD_PL_VERSION;
			} else {
				for (u32 k = 0; k < NGD_PL_N; k++) {
					if (strlen(ngd_pl_keys[k]) != kl || memcmp(s + i, ngd_pl_keys[k], kl)) continue;
					if (x <= pl_max(k)) {
						p->v[k] = x;
						p->have |= PLB(k);
					} else {
						p->have &= ~PLB(k);
					}
					break;
				}
			}
		}
		i = j;
	}
	p->ok = ver;
	if (!ver) p->have = 0;                            /* a view of another version: none of its fields is read */
}

void ngd_pl_init(struct ngd_pl_state *S)
{
	memset(S, 0, sizeof *S);
	S->us_mean_pm = S->own_ds_kbps = S->mc_ds_kbps = S->tree_ds_pm = S->tree_ds_max_pm = S->sweep_state = S->ds_cap_kbps =
		NGD_LIVE_NULL;
	S->tree_v = NGD_LIVE_NULL;
}

/* the one difference of a 32-bit counter whose true difference is at most `up`: (cur - prev) mod 2^32 when it is <= up and the
 * next candidate (one wrap more) is above up; false when it is above up (a reset) or a wrap more fits (ambiguous) */
static bool pl_w32_only(u32 prev, u32 cur, u64 up, u64 *d)
{
	u64 d0 = (u32)(cur - prev);
	if (d0 > up || d0 + 0x100000000ull <= up) return false;
	*d = d0;
	return true;
}

/* carry frames / bytes from the last read to this one (t_ms; f, b the registers); false: a new epoch */
static bool pl_carry(struct ngd_pl_state *S, u64 t_ms, u32 f, u32 b)
{
	u64 dt, df, db, up;
	if (t_ms < S->ext_t) return false;
	dt = t_ms - S->ext_t + NGD_PL_SLACK_MS;
	if (!pl_w32_only(S->raw_f, f, dt * (NGD_PL_LINE_BPMS / NGD_PL_FRAME_MIN), &df)) return false;
	up = dt * NGD_PL_LINE_BPMS;                       /* the line's bytes in the interval, or the frames' payload if fewer */
	if ((df + NGD_PL_FRAME_SLACK) * NGD_PL_PAYLOAD_MAX < up) up = (df + NGD_PL_FRAME_SLACK) * NGD_PL_PAYLOAD_MAX;
	if (!pl_w32_only(S->raw_b, b, up, &db)) return false;
	S->ext_f += df;
	S->ext_b += db;
	return true;
}

void ngd_pl_extend(struct ngd_pl_state *S, struct ngd_pl *p)
{
	const u32 need = PLB(NGD_PL_RX_FRAMES) | PLB(NGD_PL_RX_BYTES);
	u32 f, b;
	p->ext = false;
	if (!p->ok || (p->have & need) != need) {
		S->ext_have = false;                          /* the next read starts a new epoch */
		return;
	}
	f = (u32)p->v[NGD_PL_RX_FRAMES];
	b = (u32)p->v[NGD_PL_RX_BYTES];
	if (!S->ext_have || !pl_carry(S, p->t_ms, f, b)) {
		S->epoch++;
		S->ext_f = f;
		S->ext_b = b;
	}
	S->ext_have = true;
	S->raw_f = f;
	S->raw_b = b;
	S->ext_t = p->t_ms;
	p->ext = true;
	p->epoch = S->epoch;
	p->frames = S->ext_f;
	p->bytes = S->ext_b;
}

/* both reads are version 2 with the fields `need`, b later than a */
static bool pl_pair(const struct ngd_pl *a, const struct ngd_pl *b, u32 need)
{
	return a && b && a->ok && b->ok && (a->have & need) == need && (b->have & need) == need && b->t_ms > a->t_ms;
}

/* b - a of a cumulative field; false when it went back */
static bool pl_d(const struct ngd_pl *a, const struct ngd_pl *b, u32 k, u64 *d)
{
	if (b->v[k] < a->v[k]) return false;
	*d = b->v[k] - a->v[k];
	return true;
}

/* d bytes over dt_ms in kbit/s; false above the line rate */
static bool pl_kbps(u64 d, u64 dt_ms, u64 *k)
{
	if (!dt_ms || d > ((u64)1 << 50)) return false;
	*k = d * 8u / dt_ms;
	return *k <= NGD_PL_RATE_MAX_KBPS;
}

/* the bytes this module accepted (payload + 5 per GEM frame) between a and b; false across two epochs */
static bool pl_rx(const struct ngd_pl *a, const struct ngd_pl *b, u64 *d)
{
	if (!a->ext || !b->ext || a->epoch != b->epoch || b->frames < a->frames || b->bytes < a->bytes) return false;
	*d = b->bytes - a->bytes + NGD_PL_FRAME_MIN * (b->frames - a->frames);
	return true;
}

/* the shared multicast bytes between a and b; false when the set of multicast ports changed (ds_mc_gen moved) */
static bool pl_mc(const struct ngd_pl *a, const struct ngd_pl *b, u64 *d)
{
	return a->v[NGD_PL_MC_GEN] == b->v[NGD_PL_MC_GEN] && pl_d(a, b, NGD_PL_MC_BYTES, d);
}

/* pon.tree_us_mean_pm: the mean extent of the driver's short upstream windows between a and b; null with no window sampled, or
 * while the OLT hands out the whole upstream frame all the time (the class is pinned: no load figure exists there) */
s32 ngd_pl_us_mean_pm(const struct ngd_pl *a, const struct ngd_pl *b, s32 tree_class)
{
	u64 ds, de;
	if (tree_class == NGD_TREE_PINNED || !pl_pair(a, b, PLB(NGD_PL_US_SAMPLES) | PLB(NGD_PL_US_EXT_SUM))) return NGD_LIVE_NULL;
	if (!pl_d(a, b, NGD_PL_US_SAMPLES, &ds) || !pl_d(a, b, NGD_PL_US_EXT_SUM, &de) || !ds || de > ds * 1000u)
		return NGD_LIVE_NULL;
	return (s32)(de / ds);
}

/* pon.own_ds_kbps: this module's own downstream — what it accepted (payload + 5 per frame) less the shared multicast */
s32 ngd_pl_own_ds_kbps(const struct ngd_pl *a, const struct ngd_pl *b)
{
	u64 rx, mc, k;
	if (!pl_pair(a, b, PLB(NGD_PL_MC_BYTES) | PLB(NGD_PL_MC_GEN)) || !pl_rx(a, b, &rx) || !pl_mc(a, b, &mc)) return NGD_LIVE_NULL;
	if (!pl_kbps(rx, b->t_ms - a->t_ms, &k) || !pl_kbps(mc, b->t_ms - a->t_ms, &k)) return NGD_LIVE_NULL;
	if (mc > rx)                                      /* the two are counted at two places (GTC payload, the multicast port's PDUs) */
		return (mc - rx) * NGD_PL_MC_SLACK <= mc ? 0 : NGD_LIVE_NULL;
	(void)pl_kbps(rx - mc, b->t_ms - a->t_ms, &k);
	return (s32)k;
}

/* pon.mc_ds_kbps: the shared multicast this module receives */
s32 ngd_pl_mc_ds_kbps(const struct ngd_pl *a, const struct ngd_pl *b)
{
	u64 mc, k;
	if (!pl_pair(a, b, PLB(NGD_PL_MC_BYTES) | PLB(NGD_PL_MC_GEN)) || !pl_mc(a, b, &mc) ||
	    !pl_kbps(mc, b->t_ms - a->t_ms, &k))
		return NGD_LIVE_NULL;
	return (s32)k;
}

s32 ngd_pl_tree_ds_pm(const struct ngd_pl *a, const struct ngd_pl *b)
{
	const u32 need = PLB(NGD_PL_FEC) | PLB(NGD_PL_SWEEPS) | PLB(NGD_PL_FOREIGN_SUM) | PLB(NGD_PL_CLOSED_BYTES) |
			 PLB(NGD_PL_CLOSED_NS);
	u64 sw, fs, cb, cn, kb, pm;
	if (!pl_pair(a, b, need) || a->v[NGD_PL_FEC] != b->v[NGD_PL_FEC] || !pl_d(a, b, NGD_PL_SWEEPS, &sw) || !sw ||
	    !pl_d(a, b, NGD_PL_FOREIGN_SUM, &fs) || !pl_d(a, b, NGD_PL_CLOSED_BYTES, &cb) || !pl_d(a, b, NGD_PL_CLOSED_NS, &cn) ||
	    !cn || cb > ((u64)1 << 40))
		return NGD_LIVE_NULL;
	kb = cb * 8000000u / cn + fs / sw / 1000u;       /* kbit/s: bytes x 8 x 1e9 / ns / 1000 + bit/s / 1000 */
	if (kb > NGD_PL_RATE_MAX_KBPS) return NGD_LIVE_NULL;
	pm = kb * 1000u / (u32)ngd_pl_ds_cap_kbps(b);
	return (s32)(pm > 1000u ? 1000u : pm);
}

/* pon.ds_cap_kbps: the downstream capacity at b — FEC on 2,329,728 kbit/s, off 2,486,400 (the contract's figures); null without
 * the FEC state. The ONE home of the choice: pon.tree_ds_pm divides by it, and the fibre bars divide this module's own
 * downstream and the TV by the published row */
s32 ngd_pl_ds_cap_kbps(const struct ngd_pl *b)
{
	if (!b || !b->ok || !(b->have & PLB(NGD_PL_FEC))) return NGD_LIVE_NULL;
	return (s32)(b->v[NGD_PL_FEC] ? NGD_PL_CAP_FEC_KBPS : NGD_PL_CAP_NOFEC_KBPS);
}

/* pon.sweep_state: 0 off · 1 measuring · 2 switched off by a safety check (latched until the owner switches it on again) */
s32 ngd_pl_sweep_state(const struct ngd_pl *b)
{
	if (!b || !b->ok || (b->have & (PLB(NGD_PL_SWEEP_MODE) | PLB(NGD_PL_SWEEP_LATCHED))) !=
	    (PLB(NGD_PL_SWEEP_MODE) | PLB(NGD_PL_SWEEP_LATCHED)))
		return NGD_LIVE_NULL;
	return b->v[NGD_PL_SWEEP_LATCHED] ? 2 : b->v[NGD_PL_SWEEP_MODE] ? 1 : 0;
}

/* pon.tree_ds_max_pm: the highest pon.tree_ds_pm of the last NGD_TREE_WIN_MS */
s32 ngd_pl_tree_ds_max_pm(const struct ngd_pl_state *S, u64 now_ms)
{
	s32 best = NGD_LIVE_NULL;
	for (u32 k = 0; k < S->n; k++) {
		u32 i = (S->head + NGD_TREE_RING - 1u - k) % NGD_TREE_RING;
		if (S->t[i] > now_ms || now_ms - S->t[i] >= NGD_TREE_WIN_MS) continue;
		if (best == NGD_LIVE_NULL || (s32)S->pm[i] > best) best = S->pm[i];
	}
	return best;
}

/* pon.tree_ds_pm HELD: the figure is computed over the reads since the one the last figure was computed to,
 * when this read brings new ones (`sweeps` moved); a read that brings none keeps the last figure until it is
 * NGD_PL_TREE_HOLD_MS old, then null — a one-second read used to find no complete sweep in ~7 % of seconds and showed null.
 * A read out of O5 or with the sweep not measuring shows nothing and holds nothing for later: the figure is null there (what it
 * held never comes back) and the next one is computed from that read on; a held figure also ends when FEC switched (it is a
 * share of the other capacity). True in *fresh when this read computed it. */
static bool pl_measuring(const struct ngd_pl *p)
{
	return p->ok && (p->have & PLB(NGD_PL_PLOAM)) && p->v[NGD_PL_PLOAM] == 5u && ngd_pl_sweep_state(p) == 1;
}

static s32 pl_tree_held(struct ngd_pl_state *S, const struct ngd_pl *p, bool *fresh)
{
	*fresh = false;
	if (!pl_measuring(p)) {
		S->tree_v = NGD_LIVE_NULL;
		S->tree_a = *p;
		S->have_tree_a = p->ok;
		return NGD_LIVE_NULL;
	}
	if (S->have_tree_a && pl_pair(&S->tree_a, p, PLB(NGD_PL_SWEEPS)) &&
	    p->v[NGD_PL_SWEEPS] == S->tree_a.v[NGD_PL_SWEEPS])
		return S->tree_v != NGD_LIVE_NULL && p->t_ms - S->tree_t <= NGD_PL_TREE_HOLD_MS &&
		       ngd_pl_ds_cap_kbps(p) == ngd_pl_ds_cap_kbps(&S->tree_a) ? S->tree_v : NGD_LIVE_NULL;
	S->tree_v = ngd_pl_tree_ds_pm(S->have_tree_a ? &S->tree_a : NULL, p);
	S->tree_t = p->t_ms;
	S->tree_a = *p;
	S->have_tree_a = p->ok;
	*fresh = S->tree_v != NGD_LIVE_NULL;
	return S->tree_v;
}

void ngd_pl_sample(struct ngd_pl_state *S, struct ngd_pl *p, s32 tree_class)
{
	const struct ngd_pl *a = S->have_prev ? &S->prev : NULL;
	bool fresh;
	ngd_pl_extend(S, p);
	S->us_mean_pm = ngd_pl_us_mean_pm(a, p, tree_class);
	S->own_ds_kbps = ngd_pl_own_ds_kbps(a, p);
	S->mc_ds_kbps = ngd_pl_mc_ds_kbps(a, p);
	S->tree_ds_pm = pl_tree_held(S, p, &fresh);
	S->sweep_state = ngd_pl_sweep_state(p);
	S->ds_cap_kbps = ngd_pl_ds_cap_kbps(p);
	if (fresh) {
		S->t[S->head] = p->t_ms;
		S->pm[S->head] = (u16)S->tree_ds_pm;
		S->head = (S->head + 1u) % NGD_TREE_RING;
		if (S->n < NGD_TREE_RING) S->n++;
	}
	S->tree_ds_max_pm = ngd_pl_tree_ds_max_pm(S, p->t_ms);
	S->prev = *p;
	S->have_prev = p->ok;
}

void ngd_pl_keep(struct ngd_pl_state *S, struct ngd_pl *p)
{
	ngd_pl_extend(S, p);
}
#undef PLB

/* ============================================================================================ init */
void ngd_live_init(struct ngd_live *L, const struct ngd_live_row *rows, u32 nrow, u64 *fast_t, s32 *fast_v,
		   u64 *slow_t, s32 *slow_v, u64 now_ms)
{
	memset(L, 0, sizeof *L);
	L->row = rows;
	L->nrow = nrow > NGD_LIVE_MAX ? NGD_LIVE_MAX : nrow;
	L->fast.cap = NGD_LIVE_FAST_CAP;
	L->fast.t = fast_t;
	L->fast.v = fast_v;
	for (u32 r = 0; r < L->nrow; r++) L->fast.col[L->fast.ncol++] = (u8)r;
	L->slow.cap = NGD_LIVE_SLOW_CAP;
	L->slow.t = slow_t;
	L->slow.v = slow_v;
	for (u32 r = 0; r < L->nrow && L->slow.ncol < NGD_LIVE_SLOW_COLS; r++)
		if (rows[r].fl & NGD_LIVE_F_SLOW) L->slow.col[L->slow.ncol++] = (u8)r;
	L->slow_due = now_ms + NGD_LIVE_SLOW_MS;
	L->inv_seq = 0;
}

/* ============================================================================================ counters */
int ngd_live_delta(u8 width, u64 prev, u64 cur, u64 *d)
{
	if (width == NGD_LIVE_W32) {
		u32 p = (u32)prev, c = (u32)cur, m = c - p;       /* modular */
		if (c >= p) { *d = m; return 1; }
		if (m < 0x80000000u) { *d = m; return 1; }       /* a wrap: the counter passed 2^32 */
		return -1;                                        /* it went back by more than half the range: reset */
	}
	if (cur >= prev) { *d = cur - prev; return 1; }
	return -1;
}

static s32 sat(u64 q)
{
	return q > 0x7fffffffull ? 0x7fffffff : (s32)q;
}

static s32 sat_s(s64 q)
{
	if (q > 0x7fffffffll) return 0x7fffffff;
	if (q <= -0x7fffffffll) return -0x7fffffff;              /* never NGD_LIVE_NULL */
	return (s32)q;
}

/* num * k / den rounded half up, null when den is 0 or the product would overflow */
static s32 ratio(u64 num, u64 k, u64 den)
{
	if (!den || (num && k > ~0ull / num)) return NGD_LIVE_NULL;
	u64 p = num * k;
	if (p > ~0ull - den / 2u) return NGD_LIVE_NULL;
	return sat((p + den / 2u) / den);
}

/* s64 mean rounded half away from zero */
static s32 mean(s64 sum, u32 n)
{
	if (!n) return NGD_LIVE_NULL;
	s64 q = sum >= 0 ? (sum + (s64)(n / 2u)) / (s64)n : -((-sum + (s64)(n / 2u)) / (s64)n);
	return sat_s(q);
}

void ngd_live_compute(struct ngd_live *L, const struct ngd_live_raw *raw, s32 out[NGD_LIVE_MAX])
{
	struct ngd_live_acc *A = &L->acc;
	L->any_reset = false;
	L->peak_changed = false;
	for (u32 r = 0; r < NGD_LIVE_MAX; r++) {
		out[r] = NGD_LIVE_NULL;
		L->reset[r] = false;
	}
	for (u32 r = 0; r < L->nrow; r++) {
		const struct ngd_live_row *w = &L->row[r];
		if (!raw->ok[r]) {                                /* not read: the previous value stays the base */
			if (w->per != NGD_LIVE_PER_FAST && L->carry_have[r]) out[r] = L->carry[r];   /* MID / SLOW: its last */
			continue;
		}
		L->carry_have[r] = true;
		if (w->kind == NGD_LK_GAUGE || w->kind == NGD_LK_STATE) {
			s64 v = (s64)raw->a[r];
			if (w->mul != 1u || w->div != 1u) v = w->div ? v * (s64)w->mul / (s64)w->div : 0;
			out[r] = sat_s(v);
			if (w->kind == NGD_LK_GAUGE) { A->sum[r] += out[r]; A->cnt[r]++; }
			A->last[r] = out[r];
			A->cnt[r] += w->kind == NGD_LK_STATE;
			L->carry[r] = out[r];
			continue;
		}
		if (L->have[r]) {
			u64 da, db;
			int ka = ngd_live_delta(w->width, L->pa[r], raw->a[r], &da), kb = 1;
			if (w->kind == NGD_LK_RATIO) kb = ngd_live_delta(w->width, L->pb[r], raw->b[r], &db);
			else db = raw->t_ms - L->pt[r];               /* the interval, ms */
			if (ka < 0 || kb < 0) {
				L->reset[r] = L->any_reset = true;        /* a decrease that is not a wrap: re-base */
				L->resets++;
			} else if (w->kind == NGD_LK_RATIO) {
				out[r] = ratio(da, 1000u, db);
				if (out[r] != NGD_LIVE_NULL) { A->num[r] += da; A->den[r] += db; }
			} else {
				u64 den = db * (w->div ? w->div : 1u);
				if (w->mul && da > ~0ull / w->mul) out[r] = NGD_LIVE_NULL;
				else out[r] = ratio(da * w->mul, 1000u, den);
				if (out[r] != NGD_LIVE_NULL) { A->num[r] += da * w->mul; A->den[r] += den; }
				if (out[r] != NGD_LIVE_NULL && (w->fl & NGD_LIVE_F_PEAK) && db >= NGD_LIVE_PEAK_MIN_WIN_MS &&
				    (!L->peak_have[r] || out[r] > L->peak_v[r])) {
					L->peak_have[r] = true;
					L->peak_v[r] = out[r];
					L->peak_t[r] = raw->t_ms;
					L->peak_win[r] = db > 0xffffffffull ? 0xffffffffu : (u32)db;
					L->peak_changed = true;
				}
			}
		}
		L->carry[r] = out[r];
		L->have[r] = true;
		L->pa[r] = raw->a[r];
		L->pb[r] = raw->b[r];
		L->pt[r] = raw->t_ms;
	}
	A->reads++;
}

bool ngd_live_acc_take(struct ngd_live *L, s32 out[NGD_LIVE_MAX])
{
	struct ngd_live_acc *A = &L->acc;
	bool any = A->reads > 0;
	for (u32 r = 0; r < NGD_LIVE_MAX; r++) out[r] = NGD_LIVE_NULL;
	for (u32 r = 0; r < L->nrow && any; r++) {
		switch (L->row[r].kind) {
		case NGD_LK_GAUGE: out[r] = mean(A->sum[r], A->cnt[r]); break;
		case NGD_LK_STATE: out[r] = A->cnt[r] ? A->last[r] : NGD_LIVE_NULL; break;
		default:           out[r] = A->den[r] ? ratio(A->num[r], 1000u, A->den[r]) : NGD_LIVE_NULL; break;
		}
	}
	memset(A, 0, sizeof *A);
	return any;
}

/* ============================================================================================ rings */
#ifdef NGD_LIVE_PUSH_PROBE
void NGD_LIVE_PUSH_PROBE(const struct ngd_live_ring *R, u32 i);   /* TEST BUILD ONLY: defined by ngd_live_test */
#endif

u32 ngd_live_push(struct ngd_live_ring *R, u64 t_ms, const s32 v[NGD_LIVE_MAX])
{
	u32 i = R->head;
	s32 *d = R->v + (size_t)i * R->ncol;
	R->t[i] = NGD_LIVE_T_TORN;
	__atomic_signal_fence(__ATOMIC_SEQ_CST);
	for (u32 c = 0; c < R->ncol; c++) d[c] = v[R->col[c]];
#ifdef NGD_LIVE_PUSH_PROBE
	NGD_LIVE_PUSH_PROBE(R, i);                          /* TEST BUILD ONLY (ngd_live_test): the record before its time */
#endif
	__atomic_signal_fence(__ATOMIC_SEQ_CST);
	R->t[i] = t_ms;
	R->head = (i + 1u) % R->cap;
	if (R->n < R->cap) R->n++;
	R->seq++;
	return R->seq;
}

u32 ngd_live_slot(const struct ngd_live_ring *R, u32 k)
{
	return (R->head + R->cap - R->n + k) % R->cap;
}

/* ============================================================================================ tier */
int ngd_live_want(struct ngd_live *L, u64 now_ms)
{
	bool want = L->want_ms && now_ms - L->want_ms < NGD_LIVE_WANT_MS;
	if (want && !L->fast_on) {
		L->fast_on = true;
		L->fast_due = now_ms;                 /* the first FAST sample at once */
		return NGD_LIVE_START;
	}
	if (!want && L->fast_on) {
		L->fast_on = false;
		return NGD_LIVE_STOP;
	}
	return NGD_LIVE_NONE;
}

void ngd_live_touch(struct ngd_live *L, u64 now_ms)
{
	L->want_ms = now_ms ? now_ms : 1u;
}

bool ngd_live_window(const struct ngd_live_ring *R, bool have_since, u32 since, u32 page, u32 *last, u32 *skip)
{
	u32 oldest, first, cnt;
	*last = *skip = 0;
	if (!R->n || !page) return false;
	oldest = R->seq - R->n + 1u;
	if (!have_since || since >= R->seq - 1u) first = R->seq;          /* no cursor, or nothing older wanted: the newest */
	else first = since + 1u < oldest ? oldest : since + 1u;           /* (since < seq - 1 here: no wrap) */
	cnt = R->seq - first + 1u;
	if (cnt > page) cnt = page;
	*last = cnt;
	*skip = R->seq - (first + cnt - 1u);
	return *skip != 0;
}

u64 ngd_live_due(const struct ngd_live *L)
{
	u64 d = L->slow_due;
	if (L->fast_on && L->fast_due < d) d = L->fast_due;
	if (L->fast_on && L->want_ms + NGD_LIVE_WANT_MS < d) d = L->want_ms + NGD_LIVE_WANT_MS;   /* the stop, on time */
	if (!L->fast_on && L->peak_watch && L->peak_due < d) d = L->peak_due;                     /* the peak-only read */
	return d;
}

void ngd_live_cost(struct ngd_live *L, u32 us)
{
	if (us > L->cost_max) L->cost_max = us;
	L->cost_sum += us;
	L->cost_ticks++;
}

/* ============================================================================================ rendering */
void ngd_live_room(struct ngd_live_out *o, u32 need)
{
	if (o->sb.cap - o->sb.len > need + 1u || o->err) return;
	if (o->flush) {
		int r = o->flush(o);
		if (r < 0) o->err = r;
	}
}

static const char dig2[201] = "00010203040506070809101112131415161718192021222324252627282930313233343536373839"
			       "40414243444546474849505152535455565758596061626364656667686970717273747576777879"
			       "8081828384858687888990919293949596979899";

static inline __attribute__((always_inline)) u32 dec32(char *out, u32 v)
{
	char tmp[10], *p = tmp + sizeof tmp;
	u32 n;
	while (v >= 100u) {                          /* two digits per step */
		/* v / 100 by multiply-high (exact for every u32: 0x51EB851F = ceil(2^37 / 100)). Written out because -Os
		 * emits `divu` for a constant divisor, and the 34Kc's divider takes tens of cycles */
		u32 q = (u32)(((u64)v * 0x51EB851Fu) >> 37), r = v - q * 100u;
		p -= 2;
		p[0] = dig2[2u * r];
		p[1] = dig2[2u * r + 1u];
		v = q;
	}
	if (v >= 10u) {
		p -= 2;
		p[0] = dig2[2u * v];
		p[1] = dig2[2u * v + 1u];
	} else {
		*--p = (char)('0' + v);
	}
	n = (u32)(tmp + sizeof tmp - p);
	for (u32 i = 0; i < n; i++) out[i] = p[i];
	return n;
}

static void put_raw(struct ngd_live_out *o, const char *s, u32 n)
{
	if (o->sb.overflow || o->sb.cap - o->sb.len <= n) {      /* no room even after ngd_live_room: latch like strbuf */
		o->sb.overflow = true;
		return;
	}
	memcpy(o->sb.buf + o->sb.len, s, n);
	o->sb.len += n;
	o->sb.buf[o->sb.len] = 0;
}

static void put_u64(struct ngd_live_out *o, u64 v, bool comma)
{
	char b[24];
	u32 n = 0;
	ngd_live_room(o, 24);
	if (comma) b[n++] = ',';
	if (!(v >> 32)) {
		n += dec32(b + n, (u32)v);
	} else {
		u64 hi = v / 1000000000u;
		u32 lo = (u32)(v - hi * 1000000000u), k;
		char d9[10];
		n += hi >> 32 ? (u32)snprintf(b + n, sizeof b - n, "%llu", (unsigned long long)hi) : dec32(b + n, (u32)hi);
		k = dec32(d9, lo);
		for (u32 z = k; z < 9u; z++) b[n++] = '0';
		memcpy(b + n, d9, k);
		n += k;
	}
	put_raw(o, b, n);
}


/* one column of a ring (samples k0..n-1) as comma-separated integers / null: the hot loop of every file (a full SLOW ring is
 * ~55,000 values). The buffer position lives in a local (a char store could otherwise alias sb.len and force a reload per
 * byte) and the digits are written backwards straight into place (their count first) — no formatter, no copy. */
static void put_col(struct ngd_live_out *o, const struct ngd_live_ring *R, u32 c, u32 k0, u32 n)
{
	char *base = o->sb.buf;
	u32 len = o->sb.len, cap = o->sb.cap, s = ngd_live_slot(R, k0), nc = R->ncol;
	const s32 *v = R->v;
	for (u32 k = k0; k < n; k++, s = s + 1u == R->cap ? 0u : s + 1u) {
		if (cap - len <= 16u) {                       /* flush through the sink, then continue in the (emptied) buffer */
			o->sb.len = len;
			base[len] = 0;
			ngd_live_room(o, 16);
			base = o->sb.buf;
			len = o->sb.len;
			cap = o->sb.cap;
			if (o->sb.overflow || cap - len <= 16u) {
				o->sb.overflow = true;
				return;
			}
		}
		char *p = base + len;
		s32 x = v[(size_t)s * nc + c];
		if (k > k0) *p++ = ',';
		if (x == NGD_LIVE_NULL) {
			p[0] = 'n'; p[1] = 'u'; p[2] = 'l'; p[3] = 'l';
			p += 4;
		} else {
			u32 u = (u32)x, d;
			if (x < 0) { *p++ = '-'; u = (u32)0 - u; }
			d = u < 10u ? 1u : u < 100u ? 2u : u < 1000u ? 3u : u < 10000u ? 4u : u < 100000u ? 5u : u < 1000000u ? 6u :
			    u < 10000000u ? 7u : u < 100000000u ? 8u : u < 1000000000u ? 9u : 10u;
			char *e = p + d;
			p = e;
			while (u >= 100u) {
				u32 q = (u32)(((u64)u * 0x51EB851Fu) >> 37), r = u - q * 100u;   /* u / 100: see dec32 */
				e -= 2;
				e[0] = dig2[2u * r];
				e[1] = dig2[2u * r + 1u];
				u = q;
			}
			if (u >= 10u) {
				e -= 2;
				e[0] = dig2[2u * u];
				e[1] = dig2[2u * u + 1u];
			} else {
				*--e = (char)('0' + u);
			}
		}
		len = (u32)(p - base);
	}
	o->sb.len = len;
	base[len] = 0;
}

/* the body over a WINDOW of the ring — `last` samples ending `skip` samples before the newest (skip 0:
 * the files' bodies, byte for byte: the same code); "seq" is the newest sample IN the document, so a reader's
 * seq - len(t) + 1 stays the first one's number (rpcd live_pick, pp_live.js) */
void ngd_live_body_win(struct ngd_live_out *o, const struct ngd_live *L, int ring, u32 last, u32 skip, bool tier_fast,
		       u32 period_ms)
{
	const struct ngd_live_ring *R = ring == NGD_LIVE_RING_SLOW ? &L->slow : &L->fast;
	u32 n = R->n, k0 = 0;
	if (skip > n) skip = n;
	n -= skip;
	if (last && last < n) k0 = n - last;
	ngd_live_room(o, 200);
	sb_printf(&o->sb, "{\"seq\":%u,\"ring\":\"%s\",\"tier\":\"%s\",\"period_ms\":%u,\"inv_seq\":%u,\"cost\":{\"max_us\":%u,"
		     "\"mean_us\":%u,\"ticks\":%u},\"t\":[", R->seq - skip, ring == NGD_LIVE_RING_SLOW ? "slow" : "fast",
		     tier_fast ? "fast" : "slow", period_ms, L->inv_seq, L->cost_max,
		     L->cost_ticks ? (u32)(L->cost_sum / L->cost_ticks) : 0u, L->cost_ticks);
	for (u32 k = k0; k < n; k++) put_u64(o, R->t[ngd_live_slot(R, k)], k > k0);
	sb_puts(&o->sb, "],\"m\":{");
	for (u32 c = 0; c < R->ncol; c++) {
		const char *id = L->row[R->col[c]].id;       /* a registry id: [a-z0-9._] only, no escaping needed */
		u32 il = (u32)strlen(id);
		ngd_live_room(o, il + 8u);
		if (c) sb_putc(&o->sb, ',');
		sb_putc(&o->sb, '"');
		sb_putn(&o->sb, id, il);
		sb_puts(&o->sb, "\":[");
		put_col(o, R, c, k0, n);
		sb_putc(&o->sb, ']');
	}
	/* "peak" — columnar like "m", only the F_PEAK rows that hold one (an unused GEM index costs nothing) */
	ngd_live_room(o, 32);
	sb_puts(&o->sb, "},\"peak\":{\"id\":[");
	for (int pass = 0; pass < 4; pass++) {
		bool first = true;
		if (pass) {
			ngd_live_room(o, 16);
			sb_puts(&o->sb, pass == 1 ? "],\"v\":[" : pass == 2 ? "],\"t_ms\":[" : "],\"win_ms\":[");
		}
		for (u32 r = 0; r < L->nrow; r++) {
			if (!(L->row[r].fl & NGD_LIVE_F_PEAK) || !L->peak_have[r]) continue;
			ngd_live_room(o, 48);
			if (pass == 0) {
				sb_printf(&o->sb, first ? "\"%s\"" : ",\"%s\"", L->row[r].id);   /* [a-z0-9._]: no escaping */
			} else if (pass == 2) {
				put_u64(o, L->peak_t[r], !first);
			} else if (pass == 1) {
				sb_printf(&o->sb, first ? "%d" : ",%d", (int)L->peak_v[r]);
			} else {
				sb_printf(&o->sb, first ? "%u" : ",%u", L->peak_win[r]);
			}
			first = false;
		}
	}
	ngd_live_room(o, 24);
	sb_puts(&o->sb, "]}");
	if (ring == NGD_LIVE_RING_SLOW) {               /* the upload shapers' state, sampled at the SLOW tick */
		sb_puts(&o->sb, ",\"shaper_state\":");
		if (L->slow_extra) L->slow_extra(o, L->slow_extra_arg);
		else sb_puts(&o->sb, "null");
		ngd_live_room(o, 24);
		sb_puts(&o->sb, ",\"tcont_grant\":");      /* the grant per Alloc-ID, read just before the SLOW tick */
		if (L->slow_tcg) L->slow_tcg(o, L->slow_tcg_arg);
		else sb_puts(&o->sb, "null");
		ngd_live_room(o, 24);
		sb_puts(&o->sb, ",\"gtc_totals\":");       /* the GTC error counters since boot, as of the newest read */
		if (L->slow_gtot) L->slow_gtot(o, L->slow_gtot_arg);
		else sb_puts(&o->sb, "null");
		ngd_live_room(o, 4);
	}
	sb_putc(&o->sb, '}');
}

/* ============================================================================================ live_peak.bin */
static u32 peak_ids_crc(const struct ngd_live *L)
{
	u32 c = 0;
	for (u32 r = 0; r < L->nrow; r++)
		if (L->row[r].fl & NGD_LIVE_F_PEAK) c = crc32_ieee(c, L->row[r].id, strlen(L->row[r].id) + 1u);
	return c;
}

static u32 peak_rows(const struct ngd_live *L)
{
	u32 n = 0;
	for (u32 r = 0; r < L->nrow; r++) n += (L->row[r].fl & NGD_LIVE_F_PEAK) != 0;
	return n;
}

static void put_w(struct ngd_live_out *o, u32 v)
{
	ngd_live_room(o, 8);
	sb_putn(&o->sb, &v, 4);                  /* native endian: the file never leaves the unit */
}

void ngd_live_peak_write(struct ngd_live_out *o, const struct ngd_live *L)
{
	put_w(o, NGD_LIVE_PEAK_MAGIC);
	put_w(o, NGD_LIVE_PEAK_VERSION);
	put_w(o, peak_ids_crc(L));
	put_w(o, peak_rows(L));
	for (u32 r = 0; r < L->nrow; r++) {
		if (!(L->row[r].fl & NGD_LIVE_F_PEAK)) continue;
		put_w(o, L->peak_have[r] ? (u32)L->peak_v[r] : (u32)NGD_LIVE_NULL);
		put_w(o, L->peak_have[r] ? L->peak_win[r] : 0u);
		put_w(o, L->peak_have[r] ? (u32)(L->peak_t[r] >> 32) : 0u);
		put_w(o, L->peak_have[r] ? (u32)L->peak_t[r] : 0u);
	}
}

static u32 rd_w(const u8 *p)
{
	u32 v;
	memcpy(&v, p, 4);
	return v;
}

bool ngd_live_peak_restore(struct ngd_live *L, const u8 *buf, u32 len, u64 now_ms)
{
	u32 n = peak_rows(L), k = 0;
	if (len < NGD_LIVE_PEAK_HDR || rd_w(buf) != NGD_LIVE_PEAK_MAGIC || rd_w(buf + 4) != NGD_LIVE_PEAK_VERSION ||
	    rd_w(buf + 8) != peak_ids_crc(L) || rd_w(buf + 12) != n || (u64)len != NGD_LIVE_PEAK_HDR + 16ull * n)
		return false;
	for (u32 i = 0; i < n; i++) {                 /* validate every record before touching the state */
		const u8 *p = buf + NGD_LIVE_PEAK_HDR + 16u * i;
		u64 t = (u64)rd_w(p + 8) << 32 | rd_w(p + 12);
		if ((s32)rd_w(p) != NGD_LIVE_NULL && (t > now_ms || (s32)rd_w(p) < 0)) return false;
	}
	for (u32 r = 0; r < L->nrow; r++) {
		if (!(L->row[r].fl & NGD_LIVE_F_PEAK)) continue;
		const u8 *p = buf + NGD_LIVE_PEAK_HDR + 16u * k++;
		L->peak_have[r] = (s32)rd_w(p) != NGD_LIVE_NULL;
		L->peak_v[r] = L->peak_have[r] ? (s32)rd_w(p) : 0;
		L->peak_win[r] = L->peak_have[r] ? rd_w(p + 4) : 0u;
		L->peak_t[r] = L->peak_have[r] ? (u64)rd_w(p + 8) << 32 | rd_w(p + 12) : 0u;
	}
	return true;
}

/* ============================================================================================ live_slow.bin */
u32 ngd_live_ids_crc(const struct ngd_live *L)
{
	u32 c = 0;
	for (u32 k = 0; k < L->slow.ncol; k++) {
		const struct ngd_live_row *w = &L->row[L->slow.col[k]];
		c = crc32_ieee(c, w->id, strlen(w->id) + 1u);
		c = crc32_ieee(c, &w->kind, 1);
	}
	return c;
}

/* ============================================================================================ live_slow.bin, version 2 */
u32 ngd_live_bin2_size(const struct ngd_live *L)
{
	const struct ngd_live_ring *R = &L->slow;
	return NGD_LIVE_BIN2_HDR + R->cap * 8u + R->cap * R->ncol * 4u;
}

void ngd_live_bin2_format(u8 *map, const struct ngd_live *L)
{
	struct ngd_live_bin2 *h = (struct ngd_live_bin2 *)map;
	memset(h, 0, sizeof *h);
	h->magic = NGD_LIVE_BIN_MAGIC;
	h->version = NGD_LIVE_BIN_VERSION2;
	h->ncol = L->slow.ncol;
	h->ids_crc = ngd_live_ids_crc(L);
	h->cap = L->slow.cap;
}

int ngd_live_bin2_attach(struct ngd_live *L, u8 *map, u32 len, u64 now_ms)
{
	struct ngd_live_ring *R = &L->slow;
	const struct ngd_live_bin2 *h = (const struct ngd_live_bin2 *)map;
	u64 *t = (u64 *)(map + NGD_LIVE_BIN2_HDR), prev = 0;
	u32 n, head, seq, gen;
	if (len != ngd_live_bin2_size(L) || h->magic != NGD_LIVE_BIN_MAGIC || h->version != NGD_LIVE_BIN_VERSION2 ||
	    h->ncol != R->ncol || h->ids_crc != ngd_live_ids_crc(L) || h->cap != R->cap)
		return -1;
	gen = __atomic_load_n(&h->gen, __ATOMIC_ACQUIRE);
	n = h->n;
	head = h->head;
	seq = h->seq;
	if ((gen & 1u) || n > R->cap || head >= R->cap || seq < n) return -1;
	if (n == R->cap && n > 1) {                     /* full: the oldest slot is the one a push overwrites (head) */
		u64 a = t[head], b = t[(head + 1u) % R->cap];
		if (a > b) n--;          /* torn (NGD_LIVE_T_TORN is the largest value) or overtaken by an uncommitted sample */
	}
	for (u32 k = 0; k < n; k++) {
		u64 x = t[(head + R->cap - n + k) % R->cap];
		if (x == NGD_LIVE_T_TORN || x < prev || x > now_ms) return -1;   /* torn, out of order, or not this boot's */
		prev = x;
	}
	R->t = t;
	R->v = (s32 *)(map + NGD_LIVE_BIN2_HDR + R->cap * 8u);
	R->n = n;
	R->head = head;
	R->seq = seq;
	if (!n) return 0;
	{
		u64 due = prev + NGD_LIVE_SLOW_MS;
		L->slow_due = due > now_ms ? due : now_ms + NGD_LIVE_SLOW_MS;
	}
	return 1;
}

void ngd_live_bin2_commit(u8 *map, const struct ngd_live_ring *R)
{
	struct ngd_live_bin2 *h = (struct ngd_live_bin2 *)map;
	u32 g = h->gen | 1u;
	__atomic_store_n(&h->gen, g, __ATOMIC_RELAXED);
	__atomic_signal_fence(__ATOMIC_SEQ_CST);
	h->n = R->n;
	h->head = R->head;
	h->seq = R->seq;
	__atomic_signal_fence(__ATOMIC_SEQ_CST);
	__atomic_store_n(&h->gen, g + 1u, __ATOMIC_RELEASE);
}

/* ============================================================================================ parsers */
/* the line of s[0..n) that starts with key (followed by white space or ':'); returns a pointer after the key, or NULL */
static const char *line_at(const char *s, u32 n, const char *key, const char **end)
{
	u32 kl = (u32)strlen(key);
	for (u32 i = 0; i < n;) {
		u32 j = i;
		while (j < n && s[j] != '\n') j++;
		if (j - i > kl && !memcmp(s + i, key, kl) && (s[i + kl] == ' ' || s[i + kl] == '\t' || s[i + kl] == ':')) {
			*end = s + j;
			return s + i + kl;
		}
		i = j + 1u;
	}
	return NULL;
}

/* the next unsigned decimal in [*p, end): skips blanks (and one ':'); false if none */
static bool next_u64(const char **p, const char *end, u64 *v)
{
	const char *q = *p;
	u64 x = 0;
	bool any = false;
	while (q < end && (*q == ' ' || *q == '\t' || *q == ':')) q++;
	while (q < end && *q >= '0' && *q <= '9') {
		u32 dgt = (u32)(*q - '0');
		if (x > (~0ull - dgt) / 10u) return false;
		x = x * 10u + dgt;
		q++;
		any = true;
	}
	if (!any || (q < end && *q != ' ' && *q != '\t' && *q != '\r')) return false;
	*p = q;
	*v = x;
	return true;
}

/* the same for one /proc/stat cpu line by name: "cpu" (all CPUs) or "cpuN" (one CPU — absent on a kernel without CPU N: false) */
bool ngd_live_stat_cpu_line(const char *s, u32 n, const char *line, u64 *busy, u64 *total)
{
	const char *e, *p = line_at(s, n, line, &e);
	u64 f[8], tot = 0;
	if (!p) return false;
	for (u32 i = 0; i < 8; i++) {                 /* user nice system idle iowait irq softirq steal (guest is in user) */
		if (!next_u64(&p, e, &f[i])) {
			if (i < 4) return false;
			f[i] = 0;
			for (u32 j = i + 1; j < 8; j++) f[j] = 0;
			break;
		}
	}
	for (u32 i = 0; i < 8; i++) {
		if (tot > ~0ull - f[i]) return false;
		tot += f[i];
	}
	*total = tot;
	*busy = tot - f[3] - f[4];
	return true;
}

bool ngd_live_stat_u64(const char *s, u32 n, const char *key, u64 *v)
{
	const char *e, *p = line_at(s, n, key, &e);
	return p && next_u64(&p, e, v);
}

/* irq (field 6) + softirq (field 7) of the "cpu " line, and its total; a kernel without those columns: false */
bool ngd_live_stat_cpu_irq(const char *s, u32 n, u64 *irq, u64 *total)
{
	const char *e, *p = line_at(s, n, "cpu", &e);
	u64 f[8], tot = 0;
	u32 got = 0;
	if (!p) return false;
	while (got < 8 && next_u64(&p, e, &f[got])) got++;
	if (got < 7) return false;
	for (u32 i = got; i < 8; i++) f[i] = 0;
	for (u32 i = 0; i < 8; i++) {
		if (tot > ~0ull - f[i]) return false;
		tot += f[i];
	}
	*irq = f[5] + f[6];
	*total = tot;
	return true;
}

/* LAN_PHY_STATUS_* (drv_onu_types.h) -> Mbit/s */
bool ngd_live_link_mbps(s64 link_status, s64 *mbps)
{
	static const s32 m[6] = { 0, 0, 10, 100, 1000, 2500 };   /* OFF, DOWN, 10_UP, 100_UP, 1000_UP, 2500_UP */
	if (link_status < 0 || link_status > 5) return false;
	*mbps = m[link_status];
	return true;
}

bool ngd_live_isr_max_us(const char *s, u32 n, const char *name, u64 *us)
{
	static const char tag[] = "-isr max duration =";
	u32 nl = (u32)strlen(name), tl = (u32)sizeof tag - 1u;
	if (!nl) return false;
	for (u32 i = 0; i < n;) {
		u32 j = i, b = i;
		while (j < n && s[j] != '\n') j++;
		while (b < j && s[b] == ' ') b++;                 /* %7s right-aligns the name */
		if (j - b > nl + tl && !memcmp(s + b, name, nl) && !memcmp(s + b + nl, tag, tl)) {
			const char *p = s + b + nl + tl, *e = s + j;
			u64 ticks, v;
			if (!next_u64(&p, e, &ticks)) return false;
			while (p < e && *p == ' ') p++;
			if (e - p < 7 || memcmp(p, "ticks (", 7)) return false;
			p += 7;
			while (p < e && *p == ' ') p++;             /* "(%5u usec)": the number is right-aligned */
			if (!next_u64(&p, e, &v)) return false;
			while (p < e && *p == ' ') p++;
			if (e - p < 5 || memcmp(p, "usec)", 5)) return false;
			*us = v;
			return true;
		}
		i = j + 1u;
	}
	return false;
}

/* "<pid> (<comm>) <state> <ppid> … <utime> <stime> …" — utime/stime are the 12th/13th fields after the ')' */
bool ngd_live_pid_stat(const char *s, u32 n, char *comm, u32 cap, u64 *ticks)
{
	u32 a = 0, z = n, k = 0;
	u64 ut = 0, st = 0;
	while (a < n && s[a] != '(') a++;
	while (z > a && s[z - 1] != ')') z--;
	if (a >= n || z <= a + 1 || !cap) return false;
	for (u32 i = a + 1; i + 1 < z && k + 1 < cap; i++) comm[k++] = s[i];
	comm[k] = 0;
	const char *p = s + z, *e = s + n;
	for (u32 f = 3; f <= 15; f++) {                       /* field 3 = state (a letter), 4.. numbers */
		while (p < e && *p == ' ') p++;
		if (p >= e) return false;
		if (f == 3) {
			while (p < e && *p != ' ') p++;
			continue;
		}
		u64 v = 0;
		bool neg = *p == '-';
		if (neg) p++;
		if (!next_u64(&p, e, &v)) return false;
		if (f == 14) ut = v;
		if (f == 15) st = v;
	}
	*ticks = ut + st;
	return true;
}

bool ngd_live_irq_comm(const char *comm, const char *name)
{
	const char *p = comm;
	if (memcmp(p, "irq/", 4)) return false;
	p += 4;
	if (*p < '0' || *p > '9') return false;
	while (*p >= '0' && *p <= '9') p++;
	return *p == '-' && *name && str_eq(p + 1, name);
}

bool ngd_live_dec100(const char *s, s64 *v)
{
	u64 ip = 0;
	u32 frac = 0, fd = 0;
	bool any = false;
	while (*s == ' ' || *s == '\t') s++;
	while (*s >= '0' && *s <= '9') {
		if (ip > 1000000000000ull) return false;
		ip = ip * 10u + (u32)(*s++ - '0');
		any = true;
	}
	if (*s == '.') {
		s++;
		while (*s >= '0' && *s <= '9') {
			if (fd < 2) { frac = frac * 10u + (u32)(*s - '0'); fd++; }
			s++;
			any = true;
		}
	}
	if (!any || (*s && *s != ' ' && *s != '\t' && *s != '\n' && *s != '\r')) return false;
	while (fd < 2) { frac *= 10u; fd++; }
	*v = (s64)(ip * 100u + frac);
	return true;
}

bool ngd_live_load1(const char *s, u32 n, s64 *v)
{
	char b[32];
	u32 i = 0;
	while (i < n && i < sizeof b - 1 && s[i] != ' ' && s[i] != '\n') { b[i] = s[i]; i++; }
	b[i] = 0;
	return i > 0 && ngd_live_dec100(b, v);
}

bool ngd_live_meminfo(const char *s, u32 n, const char *key, s64 *v)
{
	const char *e, *p = line_at(s, n, key, &e);
	u64 x;
	if (!p || *p != ':') return false;
	p++;
	if (!next_u64(&p, e, &x) || x > 0x7fffffffull) return false;
	*v = (s64)x;
	return true;
}

bool ngd_live_int_file(const char *s, u32 n, s64 *v)
{
	u64 x = 0;
	u32 i = 0;
	while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
	if (i == n || s[i] < '0' || s[i] > '9') return false;
	while (i < n && s[i] >= '0' && s[i] <= '9') {
		if (x > 0x7fffffffull) return false;
		x = x * 10u + (u32)(s[i++] - '0');
	}
	while (i < n && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r')) i++;
	if (i != n || x > 0x7fffffffull) return false;
	*v = (s64)x;
	return true;
}

static bool is_sep(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ',' || c == ';'; }

bool ngd_live_cli_field(const char *reply, const char *field, s64 *v)
{
	u32 fl = (u32)strlen(field);
	if (!fl) return false;
	for (const char *p = reply; (p = strstr(p, field)) != NULL; p += fl) {
		if (p != reply && !is_sep(p[-1])) continue;         /* "xfield=" is not "field=" */
		if (p[fl] != '=') continue;
		const char *q = p + fl + 1, *end;
		bool neg = false;
		u64 x = 0;
		int base = 10;
		if (*q == '-' || *q == '+') neg = *q++ == '-';
		if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) { base = 16; q += 2; }
		end = q;
		while (*end) {
			u32 dgt;
			char c = *end;
			if (c >= '0' && c <= '9') dgt = (u32)(c - '0');
			else if (base == 16 && c >= 'a' && c <= 'f') dgt = (u32)(c - 'a' + 10);
			else if (base == 16 && c >= 'A' && c <= 'F') dgt = (u32)(c - 'A' + 10);
			else break;
			if (x > (0x7fffffffffffffffull - dgt) / (u32)base) return false;
			x = x * (u32)base + dgt;
			end++;
		}
		if (end == q || (*end && !is_sep(*end))) return false;   /* the first `field=` decides: no guessing past it */
		*v = neg ? -(s64)x : (s64)x;
		return true;
	}
	return false;
}

/* the value after ` <field>=` (the same token rule as ngd_live_cli_field), or NULL */
static const char *field_at(const char *reply, const char *field)
{
	u32 fl = (u32)strlen(field);
	if (!fl) return NULL;
	for (const char *p = reply; (p = strstr(p, field)) != NULL; p += fl) {
		if (p != reply && !is_sep(p[-1])) continue;
		if (p[fl] != '=') continue;
		return p + fl + 1;
	}
	return NULL;
}

bool ngd_live_cli_sum(const char *reply, const char *field, s64 *v)
{
	const char *q = field_at(reply, field);
	s64 sum = 0;
	u32 n = 0;
	if (!q || *q != '"') return false;
	q++;
	for (;;) {
		u64 x = 0;
		int base = 10;
		const char *d;
		while (*q == ' ') q++;
		if (*q == '"') break;
		if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) { base = 16; q += 2; }
		d = q;
		for (;; q++) {
			u32 dg;
			if (*q >= '0' && *q <= '9') dg = (u32)(*q - '0');
			else if (base == 16 && *q >= 'a' && *q <= 'f') dg = (u32)(*q - 'a' + 10);
			else if (base == 16 && *q >= 'A' && *q <= 'F') dg = (u32)(*q - 'A' + 10);
			else break;
			if (x > 0xffffffffull) return false;          /* each element is a u32 */
			x = x * (u32)base + dg;
		}
		if (q == d || (*q != ' ' && *q != '"') || x > 0xffffffffull) return false;
		sum += (s64)x;
		n++;
	}
	if (!n) return false;
	*v = sum;
	return true;
}

bool ngd_live_cli_str(const char *reply, const char *field, char *out, u32 cap)
{
	const char *q = field_at(reply, field);
	u32 k = 0;
	if (!q || *q != '"' || !cap) return false;
	for (q++; *q && *q != '"'; q++)
		if (k + 1 < cap) out[k++] = (*q >= 0x20 && *q < 0x7f) ? *q : '?';
	if (*q != '"') return false;
	out[k] = 0;
	return true;
}

bool ngd_live_sce_health(const char *reply, s64 *v)
{
	s64 terr, bstat0, tdebug0;
	if (!ngd_live_cli_field(reply, "terr", &terr) || !ngd_live_cli_field(reply, "bstat0", &bstat0) ||
	    !ngd_live_cli_field(reply, "tdebug0", &tdebug0))
		return false;
	*v = (terr != 0) | (bstat0 != 0) << 1 | (tdebug0 != 0) << 2;
	return true;
}

bool ngd_live_bosa_rx(const u8 b[32], int op, s64 *v)
{
	/* struct optic_bosa_rx_status (monitor.c): rx_enable @0, meas_power_1490_rssi @4, 4 x u16 @8, loss_of_signal @16,
	 * loss_of_lock @20 */
	switch (op) {
	case NGD_OP_LOS: *v = get_be32(b + 16) != 0; return true;
	case NGD_OP_LOL: *v = get_be32(b + 20) != 0; return true;
	case NGD_OP_RX_NW: *v = (s64)(((u64)get_be32(b + 4) * 1000000u + (1u << 16)) >> 17); return true;   /* x 10^6 / 2^17 */
	}
	return false;
}

bool ngd_live_bosa_tx(const u8 b[24], int op, s64 *v)
{
	/* struct optic_bosa_tx_status: tx_enable @0, bias_current @4 (u16, mA x 256), modulation_current @6, power @8,
	 * laser_threshold @12, slope_efficiency @14 */
	u32 en = get_be32(b), bias = get_be16(b + 4), mod = get_be16(b + 6), thr = get_be16(b + 12), slope = get_be16(b + 14);
	switch (op) {
	case NGD_OP_TX_ON: *v = en == 1u; return true;
	case NGD_OP_BIAS: *v = (s64)(((u64)bias * 1000u + 128u) / 256u); return true;
	case NGD_OP_MOD: *v = (s64)(((u64)mod * 1000u + 128u) / 256u); return true;
	case NGD_OP_TX_NW: {
		/* ddm_measure: 10 x slope/64 x (bias/256 + mod/256 x 0.5 - thr/256) in 0.1 uW => nW = slope x (2 bias + mod -
		 * 2 thr) x 1000 / 32768 */
		s64 u = 2 * (s64)bias + (s64)mod - 2 * (s64)thr;
		if (en != 1u) return false;
		if (slope == 0xffffu) return false;    /* the laser's temperature is not measured yet: its threshold and slope are not known */
		*v = u <= 0 ? 0 : ((s64)slope * u * 1000 + 16384) / 32768;
		return true;
	}
	}
	return false;
}

s64 ngd_live_kelvin_c100(const u8 b[2])
{
	return (s64)(s16)get_be16(b) * 100 - 27315;
}

s64 ngd_live_vcc_mv(const u8 b[4])
{
	return (s64)(((u64)get_be16(b + 2) * 1000u + 8192u) / 16384u);   /* x 2^-14 V */
}

bool ngd_live_irq(const char *s, u32 n, const char *name, u64 *v)
{
	u32 nl = (u32)strlen(name);
	for (u32 i = 0; i < n;) {
		u32 j = i, e;
		while (j < n && s[j] != '\n') j++;
		e = j;
		while (e > i && (s[e - 1] == ' ' || s[e - 1] == '\r')) e--;
		if (e - i > nl && !memcmp(s + e - nl, name, nl) && (s[e - nl - 1] == ' ' || s[e - nl - 1] == '\t')) {
			const char *p = s + i;
			while (p < s + e && *p != ':') p++;            /* " 101:       123  icu 101  gtc_ds" */
			if (p < s + e) {
				u64 c, sum = 0;
				bool any = false;
				p++;
				while (next_u64(&p, s + e, &c)) {
					sum += c;
					any = true;
				}
				if (any) {
					*v = sum;
					return true;
				}
			}
		}
		i = j + 1u;
	}
	return false;
}

void ngd_live_pe_parse(const char *s, u32 n, struct ngd_live_pe *pe)
{
	memset(pe, 0, sizeof *pe);
	for (u32 i = 0; i < n;) {
		char line[48];
		u32 j = i, k = 0;
		const char *e;
		u64 x;
		while (j < n && s[j] != '\n') j++;
		if (j >= n) break;                            /* a last line without its '\n' was cut by the read: not parsed */
		while (i < j && k + 1 < sizeof line) line[k++] = s[i++];
		line[k] = 0;
		i = j + 1u;
		const char *eq = strchr(line, '=');
		if (!eq) continue;
		e = eq + 1;
		if (parse_u64(e, &e, 0, &x) || *e || x > 0xffffffffull) continue;
		u32 kl = (u32)(eq - line), val = (u32)x;
		if (kl == 7 && !memcmp(line, "samples", 7)) { pe->samples = val; pe->have_samples = true; }
		else if (kl == 12 && !memcmp(line, "window_ticks", 12)) { pe->window_ticks = val; pe->have_window = true; }
		else if (kl == 6 && !memcmp(line, "tctrl0", 6)) { pe->tctrl0 = val; pe->have_tctrl = true; }
		else if (kl == 9 && !memcmp(line, "fsqm_free", 9)) { pe->fsqm_free = val; pe->have_free = true; }
		else if (kl == 6 && !memcmp(line, "iqt4_", 5) && line[5] >= '0' && line[5] <= '8') {
			u32 q = (u32)(line[5] - '0');
			pe->iqt[q] = val;
			pe->iqt_have |= 1u << q;
		} else if (kl == 7 && line[0] == 'p' && line[1] == 'e' && line[2] >= '0' && line[2] <= '5' && line[3] == '_' &&
			   line[4] == 'v' && line[5] == 'm' && line[6] >= '0' && line[6] <= '3') {
			u32 b = (u32)(line[2] - '0') * 4u + (u32)(line[6] - '0');     /* "pe<p>_vm<v>" = TSTAT0 bit 4p+v */
			pe->vm[b] = val;
			pe->vm_have |= 1u << b;
		} else if (kl == 11 && !memcmp(line, "tse_samples", 11)) { pe->tse_samples = val; pe->have_tse = true; }
		else if (kl == 9 && !memcmp(line, "tse", 3) && line[3] >= '0' && line[3] <= '5' && !memcmp(line + 4, "_idle", 5)) {
			u32 t = (u32)(line[3] - '0');
			pe->tse_idle[t] = val;
			pe->tse_have |= 1u << t;
		} else {
			static const struct { const char *k; u8 n, i; } fq[] = {
				{ "fsqm_peak_state", 15, NGD_LIVE_FQ_STATE }, { "fsqm_pool", 9, NGD_LIVE_FQ_POOL },
				{ "fsqm_min_free", 13, NGD_LIVE_FQ_MIN }, { "fsqm_peak_used", 14, NGD_LIVE_FQ_USED },
				{ "fsqm_t4u_irqs", 13, NGD_LIVE_FQ_IRQS } };
			for (u32 f = 0; f < ARRAY_LEN(fq); f++)
				if (kl == fq[f].n && !memcmp(line, fq[f].k, kl)) {
					pe->fsqm[fq[f].i] = val;
					pe->fsqm_have |= 1u << fq[f].i;
				}
		}
	}
}

void ngd_live_pe_keep(struct ngd_live_pe_ring *r, struct ngd_live_pe *pe, u64 t_ms)
{
	struct ngd_live_pe_win *w = &r->w[r->next];
	memset(w, 0, sizeof *w);
	w->t_ms = t_ms;
	if (pe->have_samples) w->samples = pe->samples;
	w->vm_have = pe->vm_have;
	memcpy(w->vm, pe->vm, sizeof w->vm);
	if (pe->have_tse) w->tse_samples = pe->tse_samples;
	w->tse_have = pe->tse_have;
	memcpy(w->tse_idle, pe->tse_idle, sizeof w->tse_idle);
	r->next = (r->next + 1u) % NGD_LIVE_PE_WINS;
	if (r->n < NGD_LIVE_PE_WINS) r->n++;
	pe->ring = r;
}

/* the i-th newest window of r when it counts for a mean (parsed at most NGD_LIVE_PE_WIN_MS before the newest), else NULL */
static const struct ngd_live_pe_win *pe_win(const struct ngd_live_pe_ring *r, u32 i)
{
	const struct ngd_live_pe_win *nw = &r->w[(r->next + NGD_LIVE_PE_WINS - 1u) % NGD_LIVE_PE_WINS], *w;
	if (i >= r->n) return NULL;
	w = &r->w[(r->next + 2u * NGD_LIVE_PE_WINS - 1u - i) % NGD_LIVE_PE_WINS];
	if (w->t_ms > nw->t_ms || nw->t_ms - w->t_ms > NGD_LIVE_PE_WIN_MS) return NULL;
	return w;
}

/* VM bit b's busy per mille: this window alone, or (pe->ring) the mean over the ring's counted windows that have its line */
static u64 pe_vm_pm(const struct ngd_live_pe *pe, u32 b)
{
	u64 c = pe->vm[b], n = pe->samples;
	if (pe->ring) {
		const struct ngd_live_pe_win *w;
		c = n = 0;
		for (u32 i = 0; (w = pe_win(pe->ring, i)); i++)
			if (w->samples && (w->vm_have & (1u << b))) { c += w->vm[b]; n += w->samples; }
	}
	return n ? (c * 1000u + n / 2u) / n : 0;
}

/* TSE t's busy per mille, the same way; an older window with idle > samples (malformed) is not counted */
static u64 pe_tse_pm(const struct ngd_live_pe *pe, u32 t)
{
	u64 c = pe->tse_samples - pe->tse_idle[t], n = pe->tse_samples;
	if (pe->ring) {
		const struct ngd_live_pe_win *w;
		c = n = 0;
		for (u32 i = 0; (w = pe_win(pe->ring, i)); i++)
			if (w->tse_samples && (w->tse_have & (1u << t)) && w->tse_idle[t] <= w->tse_samples) {
				c += w->tse_samples - w->tse_idle[t];
				n += w->tse_samples;
			}
	}
	return n ? (c * 1000u + n / 2u) / n : 0;
}

bool ngd_live_pe_value(const struct ngd_live_pe *pe, int op, const char *key, s64 *v)
{
	switch (op) {
	case NGD_OP_PE_FREE:
		if (!pe->have_free) return false;
		*v = pe->fsqm_free & 0x7fffu;
		return true;
	case NGD_OP_PE_VIEW_US:
		if (!pe->have_window || !pe->samples) return false;
		*v = (s64)((pe->window_ticks + 100u) / 200u);
		return true;
	case NGD_OP_PE_IQT: {
		u32 q = key ? (u32)(key[0] - '0') : 99u;
		if (q > 8 || !(pe->iqt_have & (1u << q))) return false;
		*v = pe->iqt[q];
		return true;
	}
	case NGD_OP_PE_TSE: {
		/* absent (no tse* line) = the PCTRL loop did not run; an idle count above the samples is malformed */
		u32 t = key ? (u32)(key[0] - '0') : 99u, ns = pe->tse_samples;
		if (t >= NGD_LIVE_PES || !pe->have_tse || !ns || !(pe->tse_have & (1u << t)) || pe->tse_idle[t] > ns) return false;
		*v = (s64)pe_tse_pm(pe, t);
		return true;
	}
	case NGD_OP_PE_FSQM_STATE:
		if (!(pe->fsqm_have & (1u << NGD_LIVE_FQ_STATE)) || pe->fsqm[NGD_LIVE_FQ_STATE] > 4u) return false;
		*v = pe->fsqm[NGD_LIVE_FQ_STATE];
		return true;
	case NGD_OP_PE_FSQM_POOL: case NGD_OP_PE_FSQM_MIN: case NGD_OP_PE_FSQM_USED: case NGD_OP_PE_FSQM_IRQS: {
		/* fsqm_pool 0 = never armed (state OFF): then no reading exists — null, not 0 */
		u32 i = op == NGD_OP_PE_FSQM_POOL ? NGD_LIVE_FQ_POOL : op == NGD_OP_PE_FSQM_MIN ? NGD_LIVE_FQ_MIN :
			op == NGD_OP_PE_FSQM_USED ? NGD_LIVE_FQ_USED : NGD_LIVE_FQ_IRQS;
		u32 need = 1u << NGD_LIVE_FQ_STATE | 1u << NGD_LIVE_FQ_POOL | 1u << i;
		if ((pe->fsqm_have & need) != need || !pe->fsqm[NGD_LIVE_FQ_STATE] || !pe->fsqm[NGD_LIVE_FQ_POOL] ||
		    pe->fsqm[i] > 0x7fffffffu)
			return false;
		*v = pe->fsqm[i];
		return true;
	}
	case NGD_OP_PE_BUSY: case NGD_OP_PE_BUSY_P: {
		u32 p = op == NGD_OP_PE_BUSY_P && key ? (u32)(key[0] - '0') : 99u, npe = 0;
		u64 sum = 0;
		if (!pe->have_samples || !pe->samples) return false;
		for (u32 q = 0; q < NGD_LIVE_PES; q++) {
			u64 mx = 0;
			bool run = false;
			if (op == NGD_OP_PE_BUSY_P && q != p) continue;
			for (u32 b = 4u * q; b < 4u * q + 4u; b++) {
				if (!(pe->vm_have & (1u << b))) continue;
				u64 pm = pe_vm_pm(pe, b);
				if (pm > mx) mx = pm;
				run = true;
			}
			if (!run) continue;
			sum += mx;
			npe++;
		}
		if (!npe) return false;                           /* no running PE (or that PE is off): null */
		*v = (s64)((sum + npe / 2u) / npe);
		return true;
	}
	}
	return false;
}

/* /proc/driver/onu/gtc_alarm. The field names are gtcag's, in its order; the first NGD_LIVE_GA_LATCHED have
 * a `_latch` / `_acks` pair. */
const char *const ngd_live_ga_names[NGD_LIVE_GA_FIELDS] = {
	"sig_fail", "sig_degrade", "loss_of_signal", "loss_of_gem_frame", "gem_frame_starvation", "loss_of_gtc_frame",
	"loss_of_gtc_superframe", "ploam_rx_error", "ploam_rx_buffer_error", "ploam_tx_buffer_error", "counter_overflow",
	"plen_warning", "plen_error", "loss_of_allocation", "ploam_dis", "ploam_dact", "ploam_mis", "ploam_mem", "ploam_suf",
};

/* the names' lengths (a length compare first: the parse runs ~50 lines x 19 names every FAST second; checked by ngd_live_test) */
const u8 ngd_live_ga_len[NGD_LIVE_GA_FIELDS] = { 8, 11, 14, 17, 20, 17, 22, 14, 21, 21, 16, 12, 10, 18, 9, 10, 9, 9, 9 };

static int ga_index(const char *k, u32 kl)
{
	for (u32 f = 0; f < NGD_LIVE_GA_FIELDS; f++)
		if (ngd_live_ga_len[f] == kl && !memcmp(k, ngd_live_ga_names[f], kl)) return (int)f;
	return -1;
}

/* the frm_range_<name> lines, index NGD_LIVE_GA_FRM_* */
static int ga_frm_index(const char *k, u32 kl)
{
	static const char *const names[NGD_LIVE_GA_FRM_N] = { "last", "last_age_ms", "resets", "now" };
	for (u32 f = 0; f < NGD_LIVE_GA_FRM_N; f++)
		if (strlen(names[f]) == kl && !memcmp(k, names[f], kl)) return (int)f;
	return -1;
}

/* One '\n'-terminated line of a key=value driver view, copied into line[cap] without its '\n': true = a line, false = the
 * end. The one walk of gtc_alarm and host_lane. */
static bool kv_view_line(const char *s, u32 n, u32 *at, char *line, u32 cap)
{
	for (u32 i = *at; i < n;) {
		u32 j = i;
		while (j < n && s[j] != '\n') j++;
		if (j >= n) break;                            /* a last line without its '\n': cut by the read, not parsed */
		if (j - i >= cap) { i = j + 1u; continue; }   /* longer than any line of the format: not ours */
		memcpy(line, s + i, j - i);
		line[j - i] = 0;
		*at = j + 1u;
		return true;
	}
	*at = n;
	return false;
}

void ngd_live_ga_parse(const char *s, u32 n, struct ngd_live_ga *ga)
{
	char line[64];
	memset(ga, 0, sizeof *ga);
	for (u32 i = 0; kv_view_line(s, n, &i, line, sizeof line);) {
		u32 kl;
		const char *e, *eq;
		u64 x;
		int f;
		if (!(eq = strchr(line, '='))) continue;
		e = eq + 1;
		if (parse_u64(e, &e, 0, &x) || *e || x > 0xffffffffull) continue;
		kl = (u32)(eq - line);
		if (kl == 5 && !memcmp(line, "alarm", 5)) { ga->any = (u32)x; ga->have_any = true; }
		else if (kl > 10 && !memcmp(line, "frm_range_", 10) && (f = ga_frm_index(line + 10, kl - 10)) >= 0) {
			ga->frm[f] = (u32)x;
			ga->frm_have |= 1u << f;
		}
		else if (kl == 12 && !memcmp(line, "latch_resets", 12)) { ga->resets = (u32)x; ga->have_resets = true; }
		else if ((f = ga_index(line, kl)) >= 0) { ga->lvl[f] = (u32)x; ga->lvl_have |= 1u << f; }
		else if (kl > 6 && !memcmp(line + kl - 6, "_latch", 6) && (f = ga_index(line, kl - 6)) >= 0 &&
			 (u32)f < NGD_LIVE_GA_LATCHED) { ga->latch[f] = (u32)x; ga->latch_have |= 1u << f; }
		else if (kl > 5 && !memcmp(line + kl - 5, "_acks", 5) && (f = ga_index(line, kl - 5)) >= 0 &&
			 (u32)f < NGD_LIVE_GA_LATCHED) { ga->acks[f] = (u32)x; ga->acks_have |= 1u << f; }
	}
}

/* field f's sets: acks + (latch != 0), mod 2^31 (a u32 acks wrap stays a +1 step: 2^32 is a multiple of 2^31) */
static bool ga_sets(const struct ngd_live_ga *ga, u32 f, u32 *v)
{
	if (f >= NGD_LIVE_GA_LATCHED || !(ga->latch_have & ga->acks_have & (1u << f))) return false;
	*v = (ga->acks[f] + (ga->latch[f] ? 1u : 0u)) & 0x7fffffffu;
	return true;
}

bool ngd_live_ga_value(const struct ngd_live_ga *ga, int op, const char *key, s64 *v)
{
	int f = key ? ga_index(key, (u32)strlen(key)) : -1;
	u32 x, sum = 0;
	switch (op) {
	case NGD_OP_GA_ANY:
		if (!ga->have_any) return false;
		*v = ga->any != 0;
		return true;
	case NGD_OP_GA_LVL:
		if (f < 0 || !(ga->lvl_have & (1u << f))) return false;
		*v = ga->lvl[f] != 0;                         /* loss_of_allocation prints the whole BWMSTAT word */
		return true;
	case NGD_OP_GA_SETS:
		if (f < 0 || !ga_sets(ga, (u32)f, &x)) return false;
		*v = x;
		return true;
	case NGD_OP_GA_SETS_ALL:
		for (u32 i = 0; i < NGD_LIVE_GA_LATCHED; i++) {
			if (!ga_sets(ga, i, &x)) return false;
			sum = (sum + x) & 0x7fffffffu;
		}
		*v = sum;
		return true;
	case NGD_OP_GA_RESETS:
		if (!ga->have_resets) return false;
		*v = ga->resets & 0x7fffffffu;
		return true;
	}
	return false;
}

/* /proc/driver/onu/gpe_gem_port (ngd_live.h). The view is 7.5.1's gpe_gem_port_dump (the driver's
 * drv_onu_gpe_tables.c): every Port-ID whose ICTRLG GPT entry is valid, its GPIX, the OMCI / multicast flags of that GPIX, the
 * Port-ID filter's decryption bit (gtc_port_id_get, RXPID_RD CR) and the GPIX direction. Counts only. */
void ngd_gp_parse(const char *s, u32 n, u32 cap, struct ngd_gp *g)
{
	static const char head[] = "GEM PORT ID";
	u32 ds = 0, enc = 0, i;
	memset(g, 0, sizeof *g);
	if (!s || !n || (cap && n >= cap - 1u) || s[n - 1] != '\n' || n < sizeof head - 1u || memcmp(s, head, sizeof head - 1u))
		return;
	for (i = 0; i < n && s[i] != '\n'; i++) ;
	for (i++; i < n;) {
		char line[96];
		u32 j = i, k;
		u64 f[6];
		const char *p;
		while (j < n && s[j] != '\n') j++;
		if (j - i >= sizeof line) return;             /* longer than any line of the format */
		memcpy(line, s + i, j - i);
		line[j - i] = 0;
		i = j + 1u;
		p = line;
		for (k = 0; k < 6; k++)
			if (parse_u64(p, &p, 10, &f[k]) || f[k] > 0xffffffffull || (*p && *p != ' ')) return;
		while (*p == ' ') p++;
		if (*p || f[2] > 1u || f[3] > 1u || f[4] > 1u || f[5] < 1u || f[5] > 3u) return;
		if ((f[5] & 2u) && !f[2] && !f[3]) {          /* downstream; not the OMCI channel, not the multicast port */
			ds++;
			enc += f[4] != 0;
		}
	}
	g->ds = ds;
	g->ds_enc = enc;
	g->have = true;
}

/* /proc/driver/onu/host_lane (ngd_live.h) */
void ngd_hl_parse(const char *s, u32 n, struct ngd_hl *h)
{
	static const char *const down[3] = { "loss_down_1s", "loss_down_10s", "loss_down_longer" };
	bool port = false, poll = false;
	char line[64];
	memset(h, 0, sizeof *h);
	for (u32 i = 0; kv_view_line(s, n, &i, line, sizeof line);) {
		u32 kl;
		const char *e, *eq;
		u64 x;
		if (!(eq = strchr(line, '='))) continue;
		kl = (u32)(eq - line);
		e = eq + 1;
		if (kl == 4 && !memcmp(line, "poll", 4)) { poll = *e && strcmp(e, "none") != 0; continue; }
		if (kl == 4 && !memcmp(line, "port", 4)) { port = *e >= '0' && *e <= '9'; continue; }   /* -1 = no host lane */
		if (parse_u64(e, &e, 10, &x) || *e || x > 0xffffffffull) continue;
		if (kl == 14 && !memcmp(line, "rx_code_errors", 14)) { h->rx_err = (u32)x; h->have_err = true; }
		else if (kl > 10 && !memcmp(line, "loss_gone_", 10)) {
			h->gone += (u32)x;                    /* every class: the immediate second read and each look */
			if (kl == 16 && !memcmp(line + 10, "reread", 6)) h->have_gone = true;
		} else {
			for (u32 d = 0; d < 3; d++)
				if (kl == strlen(down[d]) && !memcmp(line, down[d], kl)) { h->down[d] = (u32)x; h->down_have |= 1u << d; }
		}
	}
	h->lane = port && poll;
}

bool ngd_hl_value(const struct ngd_hl *h, int op, s64 *v)
{
	if (!h->lane) return false;
	switch (op) {
	case NGD_OP_HL_RX_ERR:
		if (!h->have_err) return false;
		*v = h->rx_err;                               /* a 32-bit counter: the row's W32 delta takes its wrap */
		return true;
	case NGD_OP_HL_ABSORBED:
		if (!h->have_gone) return false;
		*v = h->gone & 0x7fffffffu;
		return true;
	case NGD_OP_HL_DOWN:
		if (h->down_have != 7u) return false;
		*v = (h->down[0] + h->down[1] + h->down[2]) & 0x7fffffffu;
		return true;
	}
	return false;
}

/* /proc/driver/onu/us_pause (ngd_live.h) */
int ngd_up_state(const char *s, u32 n)
{
	char line[64], mode[8] = "", why[16] = "", link[20] = "", flow[8] = "";
	int ver = -1, in_force = -1;
	if (!s) return -1;
	for (u32 i = 0; kv_view_line(s, n, &i, line, sizeof line);) {
		const char *eq = strchr(line, '=');
		char *dst = NULL;
		u32 cap = 0, kl;
		if (!eq) continue;
		kl = (u32)(eq - line);
		if (kl == 16 && !memcmp(line, "us_pause_version", 16)) { ver = !strcmp(eq + 1, "1") ? 1 : 0; continue; }
		if (kl == 8 && !memcmp(line, "in_force", 8)) { in_force = !strcmp(eq + 1, "1") ? 1 : !strcmp(eq + 1, "0") ? 0 : -1; continue; }
		if (kl == 4 && !memcmp(line, "mode", 4)) { dst = mode; cap = sizeof mode; }
		else if (kl == 3 && !memcmp(line, "why", 3)) { dst = why; cap = sizeof why; }
		else if (kl == 4 && !memcmp(line, "link", 4)) { dst = link; cap = sizeof link; }
		else if (kl == 8 && !memcmp(line, "flow_mac", 8)) { dst = flow; cap = sizeof flow; }
		if (dst && strlen(eq + 1) < cap) strcpy(dst, eq + 1);
	}
	if (ver != 1 || !mode[0] || in_force < 0) return -1;
	if (!strcmp(mode, "off")) return 0;
	if (in_force == 0) return !strcmp(why, "1g") ? 4 : !strcmp(why, "marks") ? 6 : -1;
	if (!strcmp(link, "negotiated")) return !strcmp(flow, "tx") ? 1 : -1;
	if (!strcmp(link, "not_negotiated")) return !strcmp(flow, "tx") ? 2 : -1;
	if (!strcmp(link, "router_declined")) return 3;
	if (!strcmp(link, "none")) return 5;
	return -1;
}

/* ---- the egress queues' discards (contract: ngd_live.h struct ngd_qd) ---- */
bool ngd_qd_feed(struct ngd_qd *A, const u8 *dir, u8 want, const u8 *ok, const u64 *cnt)
{
	u32 n = 0, failed = 0;
	for (u32 q = 0; q < NGD_QD_QUEUES; q++) {
		if (dir[q] != want) {
			A->have[q] = 0;                       /* not (or no longer) of this direction: a later return starts from its count */
			continue;
		}
		n++;
		if (!ok[q]) {
			failed++;                             /* its base stays: the next read's increase spans the gap */
			continue;
		}
		if (A->have[q] && cnt[q] >= A->last[q]) A->total += cnt[q] - A->last[q];
		A->last[q] = cnt[q];                          /* the first read, or a count that went back: a new base */
		A->have[q] = 1;
	}
	return n > 0 && failed == 0;
}

enum { TCG_SAMPLES, TCG_WINDOW, TCG_NONZERO, TCG_TORN, TCG_INVALID, TCG_REPEAT, TCG_DROPPED, TCG_USED, TCG_CHANGED, TCG_IDS,
       TCG_NHDR };
static const char *const tcg_hdr[TCG_NHDR] = { "samples", "window_ns", "entries_nonzero", "entries_torn", "entries_invalid",
					      "entries_repeat", "ids_dropped", "tcont_used", "tcont_changed", "ids" };
enum { TCR_ALLOC, TCR_SLOT, TCR_OMCC, TCR_HITS, TCR_BYTES, TCR_BPS, TCR_IDX, TCR_FLAGS, TCR_N,
       TCR_SS0 = TCR_N, TCR_SS1, TCR_SP0, TCR_SP1, TCR_ALL };
static const char *const tcg_rec[TCR_ALL] = { "alloc", "slot", "omcc", "hits", "bytes", "bytes_per_s", "idx_mask", "flags_or",
					     "sstart_min", "sstart_max", "sstop_min", "sstop_max" };
static const u64 tcg_rec_max[TCR_ALL] = { 4095u, 32u, 1u, 0xffffffffu, ~0ull, ~0ull, 0xffffffffu, 0xfffu,
					  NGD_TCG_SS_MAX, NGD_TCG_SS_MAX, NGD_TCG_SS_MAX, NGD_TCG_SS_MAX };

/* one `key=value` token [p, e): its key index in names (or -1), its value */
static int tcg_kv(const char *p, const char *e, const char *const *names, u32 nn, u64 *v)
{
	const char *eq = p, *q;
	while (eq < e && *eq != '=') eq++;
	if (eq == e || eq == p) return -2;
	q = eq + 1;
	if (q == e || parse_u64(q, &q, 0, v) || q != e) return -2;   /* the value is the whole rest of the token */
	for (u32 k = 0; k < nn; k++)
		if (strlen(names[k]) == (size_t)(eq - p) && !memcmp(p, names[k], (size_t)(eq - p))) return (int)k;
	return -1;
}

bool ngd_tcg_parse(const char *s, u32 n, struct ngd_tcg *g)
{
	u32 hdr = 0;
	u64 h[TCG_NHDR] = { 0 };
	memset(g, 0, sizeof *g);
	for (u32 i = 0; i < n;) {
		char line[NGD_TCG_LINE];
		u32 j = i, len;
		u64 v;
		int k;
		while (j < n && s[j] != '\n') j++;
		if (j >= n || j - i >= sizeof line) return false;   /* cut by the read, or not this format */
		len = j - i;
		memcpy(line, s + i, len);
		line[len] = 0;
		i = j + 1u;
		if (len >= 6 && !memcmp(line, "alloc=", 6)) {
			struct ngd_tcg_rec *r;
			u32 have = 0;
			u64 x[TCR_ALL] = { 0 };
			if (hdr != (1u << TCG_NHDR) - 1u || g->n >= NGD_TCG_MAX) return false;
			for (const char *p = line, *e; *p; p = *e ? e + 1 : e) {
				for (e = p; *e && *e != ' '; e++) {}
				k = tcg_kv(p, e, tcg_rec, TCR_ALL, &v);
				if (k == -2) return false;
				if (k < 0) continue;
				if (v > tcg_rec_max[k] || (have >> k & 1u)) return false;
				x[k] = v;
				have |= 1u << k;
			}
			if ((have & ((1u << TCR_N) - 1u)) != (1u << TCR_N) - 1u) return false;
			if (have >> TCR_N && (have >> TCR_N != 0xfu || !x[TCR_HITS] || x[TCR_SS0] > x[TCR_SS1] || x[TCR_SP0] > x[TCR_SP1]))
				return false;                      /* the range: all four keys of a record with hits, min <= max */
			r = &g->r[g->n++];
			r->alloc = (u32)x[TCR_ALLOC];
			r->slot = (u32)x[TCR_SLOT];
			r->omcc = x[TCR_OMCC] != 0;
			r->hits = (u32)x[TCR_HITS];
			r->bytes = x[TCR_BYTES];
			r->bytes_per_s = x[TCR_BPS];
			r->idx_mask = (u32)x[TCR_IDX];
			r->flags_or = (u32)x[TCR_FLAGS];
			r->have_range = have >> TCR_N != 0;
			r->sstart_min = (u32)x[TCR_SS0];
			r->sstart_max = (u32)x[TCR_SS1];
			r->sstop_min = (u32)x[TCR_SP0];
			r->sstop_max = (u32)x[TCR_SP1];
			continue;
		}
		if (g->n) return false;                        /* a header line after a record */
		k = tcg_kv(line, line + len, tcg_hdr, TCG_NHDR, &v);
		if (k == -2) return false;
		if (k < 0) continue;
		if ((hdr >> k & 1u) || (k != TCG_WINDOW && v > 0xffffffffu) || (k == TCG_CHANGED && v > 1u)) return false;
		h[k] = v;
		hdr |= 1u << k;
	}
	if (hdr != (1u << TCG_NHDR) - 1u || !h[TCG_SAMPLES] || h[TCG_IDS] != g->n) return false;
	g->samples = (u32)h[TCG_SAMPLES];
	g->window_ns = h[TCG_WINDOW];
	g->nonzero = (u32)h[TCG_NONZERO];
	g->torn = (u32)h[TCG_TORN];
	g->invalid = (u32)h[TCG_INVALID];
	g->repeat = (u32)h[TCG_REPEAT];
	g->dropped = (u32)h[TCG_DROPPED];
	g->used = (u32)h[TCG_USED];
	g->changed = h[TCG_CHANGED] != 0;
	g->ids = (u32)h[TCG_IDS];
	return true;
}

/* bytes/s -> kbit/s, rounded (pon.us_grant_kbps's unit) */
static u64 tcg_kbps(u64 bps)
{
	return bps > (~0ull - 500u) / 8u ? ~0ull / 1000u : (bps * 8u + 500u) / 1000u;
}

void ngd_tcg_body(struct ngd_live_out *o, const struct ngd_tcg *g, u64 t_ms, u32 read_ms)
{
	u64 sum = 0;
	ngd_live_room(o, 400);
	sb_printf(&o->sb, "{\"t_ms\":%llu,\"read_ms\":%u,\"samples\":%u,\"window_us\":%llu,\"entries_nonzero\":%u,"
		     "\"entries_torn\":%u,\"entries_invalid\":%u,\"entries_repeat\":%u,\"ids_dropped\":%u,\"tcont_used\":%u,"
		     "\"tcont_changed\":%s,\"allocs\":[", (unsigned long long)t_ms, read_ms, g->samples,
		     (unsigned long long)(g->window_ns / 1000u), g->nonzero, g->torn, g->invalid, g->repeat, g->dropped, g->used,
		     g->changed ? "true" : "false");
	for (u32 i = 0; i < g->n && i < NGD_TCG_MAX; i++) {
		const struct ngd_tcg_rec *r = &g->r[i];
		u64 kb = tcg_kbps(r->bytes_per_s);
		sum += kb;
		ngd_live_room(o, 400);
		sb_printf(&o->sb, "%s{\"alloc\":%u,\"slot\":", i ? "," : "", r->alloc);
		if (r->slot < 32u) sb_printf(&o->sb, "%u", r->slot);
		else sb_puts(&o->sb, "null");
		sb_printf(&o->sb, ",\"omcc\":%s,\"hits\":%u,\"share_pm\":%llu,\"kbps\":%llu,\"bytes\":%llu,\"idx_mask\":%u,"
			     "\"flags_or\":%u", r->omcc ? "true" : "false", r->hits,
			     (unsigned long long)(g->samples ? ((u64)r->hits * 1000u + g->samples / 2u) / g->samples : 0u),
			     (unsigned long long)kb,
			     (unsigned long long)r->bytes, r->idx_mask, r->flags_or);
		if (r->have_range)                            /* the driver's SStart / SStop range over the hits */
			sb_printf(&o->sb, ",\"sstart_min\":%u,\"sstart_max\":%u,\"sstop_min\":%u,\"sstop_max\":%u}", r->sstart_min,
				  r->sstart_max, r->sstop_min, r->sstop_max);
		else
			sb_puts(&o->sb, ",\"sstart_min\":null,\"sstart_max\":null,\"sstop_min\":null,\"sstop_max\":null}");
	}
	ngd_live_room(o, 48);
	sb_printf(&o->sb, "],\"sum_kbps\":%llu}", (unsigned long long)sum);
}

bool ngd_live_gem_used(const char *reply, bool *used)
{
	s64 e, rf, tf;
	if (!ngd_live_cli_field(reply, "errorcode", &e) || e != 0 || !ngd_live_cli_field(reply, "rx_frames", &rf) ||
	    !ngd_live_cli_field(reply, "tx_frames", &tf))
		return false;
	*used = rf != 0 || tf != 0;
	return true;
}

int ngd_live_cli_cmd(const struct ngd_live_cli *c, char *buf, u32 cap)
{
	strbuf sb;
	if (!c->verb || !c->verb[0] || c->nargs > 4 || !c->field || !c->field[0]) return -1;
	if (ngd_live_verb_forbidden(c->verb)) return -1;
	for (const char *p = c->verb; *p; p++)
		if (!((*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') || *p == '_')) return -1;
	if (c->reset_arg >= (s8)c->nargs) return -1;
	if (c->reset_arg >= 0 && c->args[(u8)c->reset_arg] != 0) return -1;
	sb_init(&sb, buf, cap);
	sb_puts(&sb, c->verb);
	for (u32 i = 0; i < c->nargs; i++) {
		if ((s8)i == c->reset_arg) sb_puts(&sb, " 0");       /* written as the literal 0, whatever args[] says */
		else sb_printf(&sb, " %u", c->args[i]);
	}
	return sb_ok(&sb) ? (int)sb.len : -1;
}

/* ============================================================================================ inventory */
bool ngd_live_cpuinfo(const char *s, u32 n, const char *key, char *out, u32 cap)
{
	const char *e, *p = line_at(s, n, key, &e);
	u32 k = 0;
	if (!p || !cap) return false;
	while (p < e && (*p == ' ' || *p == '\t')) p++;
	if (p >= e || *p != ':') return false;
	p++;
	while (p < e && (*p == ' ' || *p == '\t')) p++;
	while (e > p && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
	while (p < e && k + 1 < cap) out[k++] = *p++;
	out[k] = 0;
	return true;
}

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

static bool name_secret(const char *s, u32 n)
{
	static const char *const bad[] = { "loid", "passw", "pwd", "goi", "secret", "psk", "key" };
	for (u32 b = 0; b < ARRAY_LEN(bad); b++) {
		u32 bl = (u32)strlen(bad[b]);
		for (u32 i = 0; i + bl <= n; i++) {
			u32 j = 0;
			while (j < bl && lower(s[i + j]) == bad[b][j]) j++;
			if (j == bl) return true;
		}
	}
	return false;
}

static bool hex_run(const char *s, u32 n)
{
	u32 run = 0;
	for (u32 i = 0; i < n; i++) {
		char c = lower(s[i]);
		run = ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')) ? run + 1 : 0;
		if (run >= 16) return true;
	}
	return false;
}

/* one whole token of cmdline into sb (or nothing, when it does not fit: never a cut token) */
static void put_token(strbuf *sb, const char *t, u32 n)
{
	if (sb->len + (sb->len ? 1u : 0u) + n + 1u > sb->cap) return;
	if (sb->len) sb_putc(sb, ' ');
	sb_putn(sb, t, n);
}

void ngd_live_cmdline_clean(const char *in, u32 n, char *out, u32 cap, char *sec, u32 scap)
{
	strbuf sb, ss;
	u32 i = 0;
	bool first = true;
	sb_init(&sb, out, cap);
	if (sec) sb_init(&ss, sec, scap);
	while (i < n) {
		while (i < n && (in[i] == ' ' || in[i] == '\t' || in[i] == '\n' || in[i] == '\r' || in[i] == 0)) i++;
		u32 b = i;
		while (i < n && in[i] != ' ' && in[i] != '\t' && in[i] != '\n' && in[i] != '\r' && in[i] != 0) i++;
		if (i == b) break;
		u32 eq = b;
		while (eq < i && in[eq] != '=') eq++;
		if (!first) sb_putc(&sb, ' ');
		first = false;
		if (name_secret(in + b, eq - b) || hex_run(in + b, i - b)) {
			sb_putn(&sb, in + b, eq - b);
			sb_puts(&sb, eq < i ? "=*" : "*");
			if (sec) put_token(&ss, in + b, i - b);
		} else {
			sb_putn(&sb, in + b, i - b);
		}
	}
	if (!sb_ok(&sb) && cap) {                    /* never a cut token: drop the last partial one */
		char *sp = strrchr(out, ' ');
		if (sp) *sp = 0;
		else out[0] = 0;
	}
}

static void str_or_null(strbuf *sb, const char *s, bool have)
{
	if (have) omng_json_str(sb, s);
	else sb_puts(sb, "null");
}

static void int_or_null(strbuf *sb, s64 v)
{
	if (v < 0) sb_puts(sb, "null");
	else sb_printf(sb, "%lld", (long long)v);
}

/* a tri-state flag: v < 0 -> null (unknown), 0 -> false, else true */
static void bool_or_null(strbuf *sb, s64 v)
{
	sb_puts(sb, v < 0 ? "null" : (v ? "true" : "false"));
}

void ngd_live_inv_body(strbuf *sb, const struct ngd_live_inv *inv, u32 inv_seq)
{
	sb_printf(sb, "{\"inv_seq\":%u,\"kernel\":", inv_seq);
	str_or_null(sb, inv->kernel, inv->kernel[0] != 0);
	sb_puts(sb, ",\"cmdline\":");
	str_or_null(sb, inv->cmdline, inv->have_cmdline);
	sb_puts(sb, ",\"cmdline_credentials\":");        /* class secret: the tokens `cmdline` replaced */
	if (inv->have_cmdline && inv->cmdline_credentials[0]) {
		sb_puts(sb, "{\"secret\":true,\"text\":");
		omng_json_str(sb, inv->cmdline_credentials);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	sb_printf(sb, ",\"start_uptime_s\":%u,\"mem_total_kb\":", inv->start_uptime_s);
	int_or_null(sb, inv->mem_total_kb);
	sb_puts(sb, ",\"cpu_model\":");
	str_or_null(sb, inv->cpu_model, inv->cpu_model[0] != 0);
	sb_puts(sb, ",\"bogomips_x100\":");
	int_or_null(sb, inv->bogomips_x100);
	sb_puts(sb, ",\"onu_version\":");
	str_or_null(sb, inv->onu_version, inv->onu_version[0] != 0);
	sb_puts(sb, ",\"pe_fw_version\":");
	str_or_null(sb, inv->pe_fw_version, inv->pe_fw_version[0] != 0);
	sb_puts(sb, ",\"cop_versions\":");
	str_or_null(sb, inv->cop_versions, inv->cop_versions[0] != 0);
	sb_puts(sb, ",\"optic_version\":");
	str_or_null(sb, inv->optic_version, inv->optic_version[0] != 0);
	sb_puts(sb, ",\"onu_id\":");
	int_or_null(sb, inv->onu_id);
	sb_puts(sb, ",\"ds_fec\":");                       /* gtcsg ds_fec_enable / us_fec_enable (same reply, B27) */
	bool_or_null(sb, inv->ds_fec);
	sb_puts(sb, ",\"us_fec\":");
	bool_or_null(sb, inv->us_fec);
	sb_puts(sb, ",\"response_time\":");                /* gtcsg onu_response_time (ns) */
	int_or_null(sb, inv->response_time);
	sb_puts(sb, ",\"pe_count\":");
	int_or_null(sb, inv->pe_count);
	sb_puts(sb, ",\"pe_vms\":");
	int_or_null(sb, inv->pe_vms);
	sb_puts(sb, ",\"pool_segments\":");
	int_or_null(sb, inv->pool_segments);
	sb_puts(sb, ",\"gem_in_use\":[");                   /* phase 5: the GEM port indices the gem.<i> rows read */
	for (u32 i = 0, n = 0; i < NGD_LIVE_GEMS; i++)
		if ((inv->gem_in_use >> i) & 1u) sb_printf(sb, n++ ? ",%u" : "%u", i);
	sb_puts(sb, "]}");
}

const struct ngd_gtot_field ngd_gtot_fields[NGD_GTOT_N] = {
	{ "bip", "bip", 64 },                                         /* BIP-8 errors in the downstream frames */
	{ "hec_corrected", "hec_error_corr", 32 },                    /* GEM headers whose HEC error was corrected */
	{ "hec_uncorrected", "hec_error_uncorr", 32 },                /* GEM frames dropped: an uncorrectable header (or PTI) */
	{ "fec_corrected_bytes", "fec_error_corr", 32 },              /* bytes the downstream FEC corrected */
	{ "fec_corrected_codewords", "fec_words_corr", 24 },          /* FEC codewords with errors, corrected */
	{ "fec_uncorrectable_codewords", "fec_words_uncorr", 24 },    /* FEC codewords with errors it could not correct */
};

static u64 gtot_mask(u8 width)
{
	return width >= 64u ? ~0ull : (1ull << width) - 1u;
}

bool ngd_gtot_feed(struct ngd_gtot *g, const char *reply, u64 t_ms)
{
	s64 e, x;
	u64 v[NGD_GTOT_N];
	if (!reply || !ngd_live_cli_field(reply, "errorcode", &e) || e != 0) return false;
	for (u32 i = 0; i < NGD_GTOT_N; i++) {
		if (!ngd_live_cli_field(reply, ngd_gtot_fields[i].field, &x)) return false;
		v[i] = (u64)x & gtot_mask(ngd_gtot_fields[i].width);
	}
	g->changed = !g->have;
	if (!g->have) {                                    /* this boot's first read: the registers count from the SoC reset */
		for (u32 i = 0; i < NGD_GTOT_N; i++) g->total[i] = v[i];
		g->since_ms = t_ms;
		g->have = true;
	} else {
		bool reset = false;
		for (u32 i = 0; i < NGD_GTOT_N; i++) {
			u8 w = ngd_gtot_fields[i].width;
			u64 m = gtot_mask(w), d = (v[i] - g->last[i]) & m;
			if (v[i] < g->last[i] && (w >= 64u || d > (m >> 1))) {   /* not a wrap: the driver's counters were reset */
				d = v[i];
				reset = true;
			}
			if (d) g->changed = true;
			g->total[i] += d;
		}
		if (reset) {
			g->driver_resets++;
			g->changed = true;
		}
	}
	for (u32 i = 0; i < NGD_GTOT_N; i++) g->last[i] = v[i];
	g->reads++;
	g->t_ms = t_ms;
	return true;
}

void ngd_gtot_body(struct ngd_live_out *o, const struct ngd_gtot *g)
{
	ngd_live_room(o, 480);
	if (!g || !g->have) {
		sb_puts(&o->sb, "null");
		return;
	}
	sb_printf(&o->sb, "{\"t_ms\":%llu,\"since_ms\":%llu,\"reads\":%u,\"restored\":%s,\"driver_resets\":%u",
		  (unsigned long long)g->t_ms, (unsigned long long)g->since_ms, g->reads, g->restored ? "true" : "false",
		  g->driver_resets);
	for (u32 i = 0; i < NGD_GTOT_N; i++)
		sb_printf(&o->sb, ",\"%s\":%llu", ngd_gtot_fields[i].name, (unsigned long long)g->total[i]);
	sb_putc(&o->sb, '}');
}

u32 ngd_gtot_save(char *buf, u32 cap, const struct ngd_gtot *g, const char *boot_id)
{
	strbuf sb;
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "gtc_totals 1 %s %llu %llu %u %u", boot_id[0] ? boot_id : "-", (unsigned long long)g->since_ms,
		  (unsigned long long)g->t_ms, g->reads, g->driver_resets);
	for (u32 i = 0; i < NGD_GTOT_N; i++) sb_printf(&sb, " %llu", (unsigned long long)g->last[i]);
	for (u32 i = 0; i < NGD_GTOT_N; i++) sb_printf(&sb, " %llu", (unsigned long long)g->total[i]);
	sb_putc(&sb, '\n');
	return sb_ok(&sb) ? sb.len : 0u;
}

/* one decimal u64 token at *p, followed by one space or the line's '\n' (not consumed), advancing *p past the space */
static bool gtot_tok(const char **p, const char *end, u64 *v)
{
	const char *s = *p;
	u64 r = 0;
	if (s >= end || *s < '0' || *s > '9') return false;
	for (; s < end && *s >= '0' && *s <= '9'; s++) {
		if (r > (~0ull - 9u) / 10u) return false;
		r = r * 10u + (u64)(*s - '0');
	}
	if (s >= end || (*s != ' ' && *s != '\n')) return false;
	*p = *s == ' ' ? s + 1 : s;
	*v = r;
	return true;
}

bool ngd_gtot_restore(struct ngd_gtot *g, const char *buf, u32 n, const char *boot_id)
{
	static const char head[] = "gtc_totals 1 ";
	const char *p = buf, *end = buf + n, *b;
	struct ngd_gtot t;
	u64 x;
	u32 bl;
	if (n <= sizeof head - 1u || memcmp(p, head, sizeof head - 1u)) return false;
	p += sizeof head - 1u;
	for (b = p; p < end && *p != ' ' && *p != '\n'; p++)
		;
	bl = (u32)(p - b);
	if (p >= end || *p != ' ') return false;
	if (!(boot_id[0] ? strlen(boot_id) == bl && !memcmp(b, boot_id, bl) : bl == 1u && *b == '-')) return false;
	p++;
	memset(&t, 0, sizeof t);
	if (!gtot_tok(&p, end, &t.since_ms) || !gtot_tok(&p, end, &t.t_ms) || t.t_ms < t.since_ms || !gtot_tok(&p, end, &x) ||
	    x > 0xffffffffull)
		return false;
	t.reads = (u32)x;
	if (!gtot_tok(&p, end, &x) || x > 0xffffffffull) return false;
	t.driver_resets = (u32)x;
	for (u32 i = 0; i < NGD_GTOT_N; i++)
		if (!gtot_tok(&p, end, &t.last[i]) || t.last[i] > gtot_mask(ngd_gtot_fields[i].width)) return false;
	for (u32 i = 0; i < NGD_GTOT_N; i++)                 /* (a total never falls below its register: total - last only grows) */
		if (!gtot_tok(&p, end, &t.total[i]) || t.total[i] < t.last[i]) return false;
	if (p >= end || *p != '\n' || p + 1 != end) return false;
	t.have = true;
	t.restored = true;
	*g = t;
	return true;
}
