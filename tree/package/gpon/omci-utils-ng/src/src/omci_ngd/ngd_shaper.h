/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_SHAPER_H
#define NGD_SHAPER_H

#include "base/base.h"
#include "ngd_live.h"

#define NGD_SH_MAX 32u                 /* shapers listed (and read every SLOW tick) at most */
#define NGD_SH_SHAPERS 256u            /* ONU_GPE_MAX_SHAPER: our gpetbssg refuses >= 256 (-5) — the read-only bound */
#define NGD_SH_QUEUES 256u             /* EGRESS_QUEUE_ID_MAX walk (qos_hw: 0..255) */
#define NGD_SH_TCONTS 32u              /* ONU_GPE_MAX_TCONT */
#define NGD_SH_SBINS 1024u             /* scheduler inputs: 128 schedulers x 8 */
#define NGD_SH_EPORTS 72u              /* ONU_GPE_MAX_EGRESS_PORT */
#define NGD_SH_ALLOC_NONE 255u         /* gpe_tcont_get's alloc_id of a T-CONT that is not valid (qos_hw) */
#define NGD_SH_RATE_MAX 312500000u
#define NGD_SH_WINDOW 60u              /* the *_1h counters: the last 60 SLOW ticks (1 h at 60 s) */
#define NGD_SH_RESCAN_TICKS 10u        /* a scan at least every 10 SLOW ticks (10 min) */
#define NGD_SH_RESCAN_AFTER_RESET 3u   /* after an OMCI MIB reset, a scan at each of the next 3 SLOW ticks (provisioning follows) */
#define NGD_SH_MAX_ERRORS 8u

/* the status reply's nine words after `index`, in the reply's order */
enum { NGD_SH_PASS0 = 0, NGD_SH_PASS1, NGD_SH_SRC0, NGD_SH_SRC1, NGD_SH_TBC0, NGD_SH_TBC1, NGD_SH_COL, NGD_SH_QOSL, NGD_SH_TS,
       NGD_SH_NW };
extern const char *const ngd_sh_words[NGD_SH_NW];   /* their reply field names (pass0 … ts_tacc) */

/* the CLI transport: one command, its reply (NUL-terminated) in reply[cap]. The reply length, -EIO = the driver refused the
 * command (no reply text), another -errno = the transport failed (the tick stops sending there). */
typedef long (*ngd_sh_call_fn)(void *ctx, const char *cmd, char *reply, u32 cap);

struct ngd_sh_ent {
	u16 idx, sbin;
	s16 queue, tcont;              /* -1 = none / unknown */
	u32 mode, cir, pir, cbs, pbs;  /* gpetbscg (the driver's units: bytes/s and bytes — INFERENCE from its header) */
	bool have;                     /* the last tick's status read answered (w valid) */
	s8 thr;                        /* the last tick: 1 throttling, 0 not, -1 null (no answer, or not measurable) */
	u32 w[NGD_SH_NW];
	u32 samples, throttled;        /* since the daemon started: ticks with a verdict / with "throttling" */
	u64 hs, ht;                    /* the last NGD_SH_WINDOW ticks (bit 0 = the newest): a verdict / throttling */
};

/* a scan's scratch (the enabled shapers before the selection; the queue at each scheduler input) */
struct ngd_sh_cand { u16 idx, sbin; u32 mode, cir, pir, cbs, pbs; };

struct ngd_sh {
	/* transport */
	ngd_sh_call_fn call;
	void *ctx;
	char *reply;
	u32 cap;
	bool dead;                     /* the transport failed during this tick */
	/* the list */
	u32 n;
	struct ngd_sh_ent e[NGD_SH_MAX];
	u32 enabled, skipped;          /* the last good scan: enabled shapers, listed-but-over-the-cap ones */
	/* schedule */
	bool scanned;                  /* a scan completed */
	u32 scans, ticks, since_scan, rescan_owed;
	u64 t_ms, scan_t_ms;           /* the last tick / the last completed scan (CLOCK_MONOTONIC ms); valid when ticks / scans */
	/* the enabled queues' directions (NGD_QD_*) of the last complete scan; qmap = there was one */
	u8 qdir[NGD_SH_QUEUES];
	bool qmap;
	/* the last tick */
	s8 measurable;               /* 1 some reply measurable, 0 replies but every one 7.5.1's all-zero stub, -1 no reply */
	bool scanned_now;              /* this tick ran a scan */
	u32 calls, cost_us;            /* commands sent this tick; its wall time (set by the caller) */
	u32 nerr;
	char err[NGD_SH_MAX_ERRORS][32];
	/* scratch */
	u32 ncand;
	struct ngd_sh_cand cand[NGD_SH_SHAPERS];
	s16 q_at[NGD_SH_SBINS];
	s16 q_tcont[NGD_SH_QUEUES];
	u8 q_dir[NGD_SH_QUEUES];
	bool tc_valid[NGD_SH_TCONTS];
	u32 tc_reg[NGD_SH_TCONTS], tc_pre[NGD_SH_TCONTS];
};

/* "<verb> <arg>" into buf: its length, or -1 = refused (a verb not in the table, a never-list verb, an index out of its
 * table's range — gpe_tcont_get < 32, every other verb < 256 — or no room) */
int ngd_sh_cmd(char *buf, u32 cap, const char *verb, u32 arg);
int ngd_sh_throttling(const u32 w[NGD_SH_NW]);
void ngd_sh_init(struct ngd_sh *S, ngd_sh_call_fn call, void *ctx, char *reply, u32 cap);
/* a scan at each of the next `ticks` ticks (an OMCI MIB reset: NGD_SH_RESCAN_AFTER_RESET) */
void ngd_sh_rescan(struct ngd_sh *S, u32 ticks);
/* one SLOW tick at now_ms: the scan when due, then one status read per listed shaper, the counters */
void ngd_sh_tick(struct ngd_sh *S, u64 now_ms);
/* the value of "shaper_state" through the chunked sink */
void ngd_sh_body(struct ngd_live_out *o, const struct ngd_sh *S);
/* the same, as ngd_live's slow_extra hook (arg = the struct ngd_sh) */
void ngd_sh_body_hook(struct ngd_live_out *o, const void *arg);

#endif
