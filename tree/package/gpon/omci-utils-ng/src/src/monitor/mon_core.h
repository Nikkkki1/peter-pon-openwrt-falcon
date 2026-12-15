/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MON_CORE_H
#define MON_CORE_H

#include "base/base.h"
#include "ucf/ucf.h"
#include <signal.h>
#include "ucf/ucf.h"

/* ------------------------------------------------------------------------------------------------- config */
#define MON_LOS_EVENTS 5
#define MON_LOS_WINDOW_DEFAULT 600    /* default 10 min */
#define MON_LOS_WINDOW_MIN 10
#define MON_LOS_WINDOW_MAX 86400
#define MON_LOS_CONFIRM_S 10          /* signal must stay back this long; a new loss inside it cancels */
#define MON_FIFO_THRESHOLD 25
#define MON_COP_THRESHOLD (-4000)
#define MON_TX_BACKOFF_MAX 60
#define MON_ENV_RECHECK_CHECKS 60     /* O5 checks between two env re-reads of reboottry (60 x 5 ticks) */

enum mon_fifo_action { MON_FIFO_RESTART, MON_FIFO_REBOOT, MON_FIFO_LOG };
#define MON_FIFO_RESTART_GAP_S 300    /* at most one omcid restart per 5 min; lines meanwhile wait for the next one */

#define MON_STUCK_S 20u
#define MON_STUCK_MSGS 5u
#define MON_STUCK_READ_S 5u
#define MON_STUCK_AGE_S 10u
#define MON_STUCK_DL_S 900u
struct mon_stuck_in {
	u32 down;                     /* downstream messages omcid read (all four AR/AK classes) */
	u32 req;                      /* of which requests (AR set, AK clear) */
	u32 rsp;                      /* upstream responses omcid sent (AK set, AR clear) + failed sends */
	u32 dl_start, dl_end;         /* Start / End software download requests */
};
struct mon_stuck {
	bool armed;                   /* a page was seen: tracking */
	bool moved;                   /* the page's downstream count moved while this instance ran */
	bool base_ok;                 /* A: drv0 holds the driver count read after the page stood still */
	bool full;                    /* A: the driver count reached drv0 + MON_STUCK_MSGS at the read at full_at */
	bool fired;                   /* A: this episode got its verdict */
	bool rq_full;                 /* B: MON_STUCK_MSGS requests read since the last response, first seen at rq_full_at */
	bool fired_b;                 /* B: this episode got its verdict */
	u32 inst;                     /* the instance the episodes belong to (0 = no omcid known) */
	u32 pg, pg_since;             /* the page's downstream count, and since when it stands */
	u32 rs, rs_since, rq0;        /* B: the response count, since when it stands, the request count at that time */
	u32 dl_start, dl_start_at;    /* the page's Start software download count, and when it last changed */
	u32 drv0, drv_at, drv_n;      /* A: the base, when the driver was last read, the frames counted at the verdict */
	u32 full_at, rq_full_at, rq_n;/* rq_n: B's requests at its verdict */
};
enum mon_stk { MON_STK_NONE, MON_STK_READ, MON_STK_DEAF };
/* One step per monitor tick with the page (page_ok false: no page / invalid; p may then be NULL) and the omcid instance.
 * MON_STK_READ: read the driver's OMCI count now and hand it to mon_stuck_drv. MON_STK_DEAF: verdict B — act once
 * (s->rq_n requests, unanswered for now - s->rs_since s). */
enum mon_stk mon_stuck_page(struct mon_stuck *s, u32 now, bool o5, bool page_ok, u32 inst, const struct mon_stuck_in *p);
/* The driver's OMCI downstream count read at `now` (wrap-safe; a count that went BACK — the module reloaded — is a new
 * base). true = verdict A: act once (s->drv_n frames). */
bool mon_stuck_drv(struct mon_stuck *s, u32 now, u32 drv);
bool mon_stuck_doc(const char *doc, u32 len, struct mon_stuck_in *in, s32 *pid);
/* mod_onu's /proc/driver/onu/status text (NUL-terminated) -> "OMCI downstream = N" (onu_proc_status_get prints a u32 with a
 * signed %d: read back as u32). false: no such line */
bool mon_onu_status_omci_down(const char *text, u32 *v);

#define MON_AW_EXITS 3u
#define MON_AW_WINDOW_S 600u
#define MON_AW_GAP_S 120u
#define MON_AW_HOLD_S 60u
struct mon_aw {
	int prev;                     /* the last state read (-1 = none yet) */
	u32 exit_at[MON_AW_EXITS];    /* the newest O5 exits, a ring */
	u32 nexit;                    /* exits recorded (saturating at MON_AW_EXITS) */
	u32 head;
	u32 o5_since;                 /* the current O5 session's start */
	bool held_woken;              /* this O5 session's hold wake is spent */
	bool woke;                    /* a wake was given (last_wake valid) */
	u32 last_wake;
};
enum { MON_AW_NONE = 0, MON_AW_LOOP = 1, MON_AW_HOLD = 2 };
/* one step per second with the PLOAM state (0-9, -1 unread) -> MON_AW_NONE / _LOOP / _HOLD (wake the assistant now) */
int mon_aw_step(struct mon_aw *w, u32 now, int state);

struct mon_cfg {
	/* stock options (gpon.onu.*), with stock's exact truth rules */
	bool vlandebug;               /* == "1" (shell_is_enabled) */
	bool lct_restart_try;         /* == "1" */
	s32 total_lct_wait;           /* atoi, "" -> 0 */
	s32 total_lct_try;
	char trackip1[64], trackip2[64];
	bool rebootlog;               /* == "1" */
	bool tryreboot;               /* == "1" */
	s32 totalrebootwait;          /* atoi */
	s32 totalreboottry;
	bool sigstatus;
	bool txstatus;
	/* NEW options (all default OFF / stock-on-hardware behaviour) */
	bool los_restore;             /* gpon.onu.los_restore == "1" arms the 5-LOS restore gesture */
	u32 los_window_s;             /* gpon.onu.los_restore_window seconds, default 600, clamped 10..86400 */
	bool cop_reboot;              /* gpon.onu.cop_reboot == "1": act on gpetr errorcode < -4000 (stock never does) */
	u8 fifo_action;               /* enum mon_fifo_action (gpon.onu.fifo_overflow_action) */
	bool fifo_action_bad;         /* the option holds something else: the default (restart) applies, logged once */
};
void mon_cfg_defaults(struct mon_cfg *c);
/* Fill from a loaded `gpon` package (section 'onu'); a missing section leaves the defaults. */
void mon_cfg_from_uci(struct mon_cfg *c, const ucf_pkg *p);
/* C atoi(): optional spaces, optional sign, leading digits; garbage -> 0; saturates instead of overflowing. */
s32 mon_atoi(const char *s);

enum mon_los_state { MON_LOS_IDLE, MON_LOS_ARMED, MON_LOS_CONFIRM };
struct mon_los {
	u32 ev[MON_LOS_EVENTS];       /* ring of the most recent signal->LOS edge times */
	u32 n, head;
	enum mon_los_state st;
	u32 t_first;                  /* oldest edge of the armed series */
	u32 t_confirm;                /* when the signal came back while armed */
	u32 total;                    /* edges since start (status) */
	u32 t_last;                   /* time of the previous step (a confirmation needs unbroken 1-s samples) */
	bool stepped;                 /* t_last is valid */
};
/* result bits of one step */
#define MON_LA_EDGE 0x01              /* a signal->LOS edge was counted */
#define MON_LA_ARMED 0x02             /* 5 edges inside the window, restore enabled: waiting for the signal */
#define MON_LA_CONFIRMING 0x04        /* armed and the signal is back: confirmation period started */
#define MON_LA_CANCEL 0x08            /* a loss during confirmation (or restore switched off) cancelled it */
#define MON_LA_EXPIRED 0x10           /* armed, but the signal did not return inside the window */
#define MON_LA_RESTORE 0x20           /* confirmed: the caller restores defaults now */
#define MON_LA_IGNORED 0x40           /* 5 edges inside the window but restore is disabled: logged, series reset */
#define MON_LA_UNKNOWN 0x80           /* the CANCEL came from an unreadable sample or a sampling gap during confirmation */
#define MON_LOS_GAP_S 2               /* during confirmation, two samples further apart than this = not observed = cancel */
void mon_los_init(struct mon_los *g);
/* One 1-second sample. prev/cur: loss_of_signal (0 = signal present, 1 = loss), -1 = unknown (driver error).
 * An unknown sample is NEVER "signal present": during the confirmation it cancels the gesture. */
u32 mon_los_step(struct mon_los *g, u32 now, int prev, int cur, bool enabled, u32 window_s, u32 confirm_s);
/* The LOS check is switched off (disable_sigstatus): an armed or confirming gesture is CANCELLED (MON_LA_CANCEL) and
 * the edge series is cleared, so nothing can fire when the check comes back. Returns 0 when idle. */
u32 mon_los_off(struct mon_los *g);
u32 mon_los_in_window(const struct mon_los *g, u32 now, u32 window_s);

/* Which TX-off periods the monitor may undo. An off period is classified ONCE, at its first off sample:
 * DRIVER TX was seen on, and at the first off sample the PLOAM state is O7 (the OLT's emergency stop) or the
 * driver's power-save FSM is in a laser-off state (psm_state > MON_PSM_ACTIVE_MAX: ASLEEP, WATCH,...).
 * Not re-enabled while that cause lasts; re-enabled (with back-off) only if TX is still off after it ended.
 * HOLD_START TX has not been seen on since the monitor started (origin unknown, e.g. a disable made before a procd
 * restart): never re-enabled.
 * HOLD_DELIBERATE TX was seen on and went off with the PLOAM and PSM states known and neither explains it: someone
 * switched the laser off on purpose (`optic bosa_tx_disable`, a tool). Never re-enabled.
 * HOLD_UNKNOWN as DELIBERATE, but the PLOAM or PSM state was unreadable at the first off sample: never re-enabled.
 * A HOLD ends only when TX is seen on again (whoever switched it on). */
#define MON_TX_STABLE_S 60            /* TX must stay on this long before the back-off is forgotten */
#define MON_PSM_ACTIVE_MAX 3          /* PSM states 0 IDLE, 1 ACTIVE, 2 ACTIVE_HELD, 3 ACTIVE_FREE: laser under normal control */
enum mon_txd { MON_TXD_UNKNOWN_TX, MON_TXD_ON, MON_TXD_HOLD, MON_TXD_UNKNOWN_STATE, MON_TXD_O7, MON_TXD_PSM, MON_TXD_BACKOFF,
	       MON_TXD_ENABLE };
enum mon_txc { MON_TXC_NONE, MON_TXC_DRIVER, MON_TXC_HOLD_START, MON_TXC_HOLD_DELIBERATE, MON_TXC_HOLD_UNKNOWN };
struct mon_tx {
	u32 next_try, backoff;
	u32 attempts;                 /* re-enables issued since start (status) */
	u32 on_since;                 /* start of the current TX-on run */
	bool seen_on, on_run;
	enum mon_txc cause;           /* classification of the current off period (NONE while TX is on) */
	enum mon_txd last;            /* the previous decision (the caller logs a change once) */
};
void mon_tx_init(struct mon_tx *t);
/* true when the power-save FSM state is one in which the driver may hold the laser off on purpose */
bool mon_psm_laser_off(int psm_state);
/* tx_enable / ploam_state / psm_state: -1 = unknown (the caller reads the two states only while TX is off).
 * MON_TXD_ENABLE means: issue FIO_BOSA_TX_ENABLE and log it. */
enum mon_txd mon_tx_decide(struct mon_tx *t, u32 now, int tx_enable, int ploam_state, int psm_state);

/* ------------------------------------------------------------------------------------------------ parsers */
/* copreboot's parse: the integer after the FIRST '=' up to the next space (atoi). false if there is no '='. */
bool mon_cli_errorcode(const char *reply, s32 *out);
/* The monitor's kernel-log counts, fed with raw bytes of /dev/kmsg records or of `dmesg` text (both line-based).
 * A line is counted once per pattern it contains. In kmsg mode (/dev/kmsg records) continuation lines (leading ' ')
 * are skipped and each matching record's sequence number goes to `ks` when set; `dmesg` text counts every line. */
#define MON_KP_FIFO 0x01
#define MON_KP_FSM_O5 0x02
#define MON_KP_PLOAM_LOST 0x04
#define MON_KSEQ_CAP 1024             /* matching records remembered by the incremental reader */
struct mon_kseq {                     /* matching records still in the kernel ring, in sequence order */
	u32 seq[MON_KSEQ_CAP];
	u8 pat[MON_KSEQ_CAP];
	u32 head, n;                  /* ring of n entries ending before head */
	u32 last;                     /* highest sequence number seen */
	bool have_last;
	bool overflow;                /* more than MON_KSEQ_CAP matching records, or one without a parsable sequence
					 number: the counts are no longer exact and the caller must count the whole ring */
};
struct mon_kcount {
	u32 fifo_overflow;            /* "FIFO[device] overflow"   (monitomcid onustatus) */
	u32 fsm_o5;                   /* "FSM O5"                  (vlanexec oltstatus1) */
	u32 ploam_lost;               /* "PLOAM Rx - message lost" (vlanexec oltstatus2) */
	u32 lines;
	char part[1024];              /* carry of an unterminated line between feeds (longer lines: tail dropped) */
	u32 plen;
	bool part_trunc;
	bool kmsg;                    /* input is /dev/kmsg records (set after mon_kcount_init) */
	struct mon_kseq *ks;          /* kmsg mode: where matching records' sequence numbers go (may be NULL) */
};
void mon_kcount_init(struct mon_kcount *k);
void mon_kcount_feed(struct mon_kcount *k, const char *buf, u32 n);
void mon_kcount_end(struct mon_kcount *k);
void mon_kseq_init(struct mon_kseq *s);
/* the sequence number of the /dev/kmsg record header "pri,seq,ts,flags;..." at s (n bytes); false if none */
bool mon_kmsg_seq(const char *s, u32 n, u32 *seq);
/* forget every record older than `oldest` (the first record a fresh /dev/kmsg reader gets): the ring rolled */
void mon_kseq_retire(struct mon_kseq *s, u32 oldest);
/* the whole-ring counts: how many remembered records carry each pattern */
void mon_kseq_counts(const struct mon_kseq *s, u32 *fifo, u32 *fsm_o5, u32 *ploam_lost);
/* the remembered records carrying `pat` whose sequence number is after `after` (wrap-safe) — the lines that are NEW
 * since an action; and the highest remembered sequence number carrying `pat` (false: none) */
u32 mon_kseq_count_after(const struct mon_kseq *s, u8 pat, u32 after);
bool mon_kseq_last(const struct mon_kseq *s, u8 pat, u32 *seq);
bool mon_ping_all_lost(const char *out);
/* An IPv4 dotted quad (the only form the LuCI validator stores); refuses anything that could be an option. */
bool mon_ipv4_ok(const char *s);
/* Trim spaces, tabs, CR, LF at both ends in place (shell_trim). */
void mon_trim(char *s);

#endif
