/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_EV_H
#define NGD_EV_H

#include "base/base.h"
#include "str/str.h"
#include "omng_status.h"

enum {
	NGD_ONU_EV_HARDWARE = 0, NGD_ONU_EV_PLOAM_DS = 1, NGD_ONU_EV_PLOAM_US = 2, NGD_ONU_EV_STATE = 3,
	NGD_ONU_EV_OMCI_RX = 4, NGD_ONU_EV_GTC_TCA = 5, NGD_ONU_EV_GPE_TCA = 6, NGD_ONU_EV_LAN_TCA = 7,
	NGD_ONU_EV_GTC_STATUS = 8, NGD_ONU_EV_SCE_BP = 9, NGD_ONU_EV_BWMAP = 10, NGD_ONU_EV_OMCI_TX = 11,
	NGD_ONU_EV_IOCTL_TRACE = 12, NGD_ONU_EV_LINK = 13, NGD_ONU_EV_15MIN = 14, NGD_ONU_EV_EXCEPTION = 15,
	NGD_ONU_EV_BRIDGE_TCA = 16, NGD_ONU_EV_BRIDGE_PORT_TCA = 17, NGD_ONU_EV_ALARM = 18, NGD_ONU_EV_TOD = 19,
	NGD_ONU_EV_LAN_PORT_INIT = 20, NGD_ONU_EV_LOOP = 21,
};
#define NGD_ONU_EV_IDS 22u

#define NGD_ONU_EV_MASK ((1u << NGD_ONU_EV_PLOAM_DS) | (1u << NGD_ONU_EV_PLOAM_US) | (1u << NGD_ONU_EV_STATE) |      \
			 (1u << NGD_ONU_EV_GTC_TCA) | (1u << NGD_ONU_EV_GPE_TCA) | (1u << NGD_ONU_EV_LAN_TCA) |         \
			 (1u << NGD_ONU_EV_GTC_STATUS) | (1u << NGD_ONU_EV_LINK) | (1u << NGD_ONU_EV_15MIN) |          \
			 (1u << NGD_ONU_EV_EXCEPTION) | (1u << NGD_ONU_EV_BRIDGE_TCA) |                                 \
			 (1u << NGD_ONU_EV_BRIDGE_PORT_TCA) | (1u << NGD_ONU_EV_ALARM) |                               \
			 (1u << NGD_ONU_EV_LAN_PORT_INIT) | (1u << NGD_ONU_EV_LOOP))
/* The FIFO the driver allocates for a mask (onu_event_enable_set's ladder, both drivers). */
u32 ngd_onu_fifo_bytes(u32 mask);

/* ---- optic event ids (drv_optic_event_interface.h; the optic device has no mask: every event goes to every
 *      enabled handle, the servo tick (3) included) ---- */
enum {
	NGD_OPT_EV_EXIT = 0, NGD_OPT_EV_STATE = 1, NGD_OPT_EV_TABLE = 2, NGD_OPT_EV_SERVO = 3, NGD_OPT_EV_ALARM = 4,
	NGD_OPT_EV_TIMESTAMP = 5, NGD_OPT_EV_TX_DISABLE = 7, NGD_OPT_EV_TX_FAULT = 8,
};

#define NGD_FIO_GOI_EXT_STATUS_GET 0x405cc90fu   /* 92 B: [3] = the current optics FSM state, [0x1a] = mode */
#define NGD_FIO_CAL_LASER_AGE_GET  0x4004d005u
#define NGD_FIO_BOSA_LOOPMODE_GET  0x4004cf0bu   /* 4 B: config.bosa.loop_mode (0 none, 1 open, 2 dual, 3 combi) */
#define NGD_FIO_OPTIC_PIN_CFG_GET  0x4008dc04u   /* 8 B: u32 TX_DISABLE gpio, u32 TX_FAULT gpio (0xff = not wired) */
#define NGD_OPT_EXT_LEN 92u
#define NGD_OPT_MODE_BOSA 2u
#define NGD_OPT_STATE_RUN 9u
/* One seeding read: each getter's reply bytes (big-endian, as the driver wrote them) and whether it answered (rc 0). */
struct ngd_opt_seed {
	bool ext_ok, age_ok, loop_ok, pin_ok;
	u8 ext[NGD_OPT_EXT_LEN], age[4], loop[4], pin[8];
	s32 err;                  /* the first failure (-errno of the transport, or 1 = the driver's error code); 0 = none */
};
#define NGD_OPT_EV_IDS 9u
#define NGD_OPT_FIFO_BYTES 512u

#ifdef NGD_SANDBOX
#define NGD_EV_LAZY_MS 12000u   /* tests only: the same rule on a scale the sandbox can wait for (> 2 x NGD_PUB_MIN_MS, so a
                                 * test can tell the two apart) */
#else
#define NGD_EV_LAZY_MS 60000u
#endif

/* ---- ring sizes (entries); the worst-case document is measured in ngd_ev_test (t_size) against NGD_EV_JSON_CAP ---- */
#define NGD_EV_TL_N 32u     /* PLOAM O-state timeline */
#define NGD_EV_PL_N 48u     /* PLOAM message log (a run of the same direction + type is ONE entry with a count) */
#define NGD_EV_PL_CHAT 4u   /* periodic chatter (Upstream_Overhead, Extended_Burst_Length, BER_Interval, REI) joins its entry among the newest 4 */
#define NGD_EV_PL_BEFORE 8u
#define NGD_EV_PL_AFTER 8u
#define NGD_EV_PLK_N 32u
#define NGD_EV_AL_N 32u     /* ONU + optic alarms */
#define NGD_EV_LK_N 32u     /* link / LAN port / loop / TCA / 15-min / GTC status */
#define NGD_EV_OS_N 8u      /* optic FSM states */
#define NGD_EV_GAP_N 8u
enum { NGD_GAP_OVERFLOW = 0, NGD_GAP_STALL = 1, NGD_GAP_UNSUBSCRIBED = 2 };
#define NGD_DIP_N 8u                   /* entries kept (the oldest out first, counted in lost.rx_dips) */
#define NGD_DIP_RATIO_X10000 7079u     /* 10^(-1.5/10) = 0.70795 truncated: below it is MORE than 1.5 dB under (the borrowed
                                          threshold, unchanged) */
#define NGD_DIP_MIN_SAMPLES 30u        /* half an hour of in-service minutes: fewer is a line just come up — a level, not a mean
                                          (the borrowed rule's own minimum) */
#define NGD_DIP_SETTLE_MS 180000u      /* see ELIGIBLE above */
#define NGD_DIP_WINDOW_MS 86400000u    /* 24 h: the whole SLOW ring (NGD_LIVE_SLOW_CAP x 60 s) — and no older sample a ring
                                          restored after a long pause may still hold */
#define NGD_DIP_GAP_MS 3600000u        /* at most one entry an hour: a lasting step down repeats hourly until the mean has
                                          followed it to within 1.5 dB (the borrowed rule's limit) */
struct ngd_ev_dip { u64 t_ms; u32 rx_nw, mean_nw, samples, pad_; };
struct ngd_live_ring;
struct ngd_ev_gap { u64 from_ms, to_ms; u8 dev, cause, open, pad_; };
#define NGD_NB_N 128u
#define NGD_NB_MAGIC 0x4e47424eu         /* "NGBN" */
#define NGD_NB_VERSION 1u
#define NGD_NB_MORE "more"
struct ngd_nb {
	u32 magic, version, size, n;     /* n: neighbours named so far (<= NGD_NB_N) */
	u8 key[32];
	u64 tag[NGD_NB_N];
};
#define NGD_EV_JSON_CAP 57344u
#define NGD_EV_SERVO_ACTIVE_MS 5000u   /* a servo tick within this window counts as an active servo (see servo_active) */

#define NGD_EV_INFO 48u
#define NGD_EV_IDENT 8u
#define NGD_EV_CRED 10u            /* the longest credential: the PLOAM password (10 bytes); a key fragment is 8 */

enum { NGD_DIR_DS = 0, NGD_DIR_US = 1 };
enum { NGD_IDENT_NONE = 0, NGD_IDENT_SN = 1, NGD_IDENT_TEXT = 2 };
enum { NGD_CRED_NONE = 0, NGD_CRED_PASSWORD = 1, NGD_CRED_KEY = 2 };

struct ngd_ev_tl { u64 t_ms; u32 state, prev, elapsed; u8 initial, pad_[3]; u32 pl_seq; };
struct ngd_ev_pl {
	u64 t_ms, last_ms;
	u32 count;
	u8 dir, id, onu_id, secret, has_onu, ident_kind, ident_len, cred_kind;   /* secret: a credential entry (cred_kind) */
	u8 ident[NGD_EV_IDENT];
	char info[NGD_EV_INFO];
	u8 cred_len, cred[NGD_EV_CRED];                /* the credential bytes (class secret), only when secret */
	u8 has_maker, maker[4];
};
enum { NGD_AL_ONU = 0, NGD_AL_OPTIC = 1 };
enum { NGD_ALK_ALARM = 0, NGD_ALK_TX_FAULT = 1, NGD_ALK_TX_DISABLE = 2 };
struct ngd_ev_al { u64 t_ms; u32 code; u8 source, kind, set, pad_; };
enum {
	NGD_LK_LINK = 0, NGD_LK_LAN_PORT_INIT, NGD_LK_LOOP, NGD_LK_GTC_TCA, NGD_LK_GPE_TCA, NGD_LK_LAN_TCA,
	NGD_LK_BRIDGE_TCA, NGD_LK_BRIDGE_PORT_TCA, NGD_LK_15MIN, NGD_LK_GTC_STATUS, NGD_LK_KINDS
};
#define NGD_LK_HAS_PORT 1u
#define NGD_LK_HAS_INDEX 2u
#define NGD_LK_HAS_OLDNEW 4u   /* old + new */
#define NGD_LK_HAS_NEW 8u      /* new only */
#define NGD_LK_HAS_SPEED 16u   /* speed + duplex */
struct ngd_ev_lk { u64 t_ms; u32 port, index, old, nw, speed, duplex; u8 kind, has, pad_[2]; };
struct ngd_ev_os { u64 t_ms; u32 state; };

/* the last GTC status (ONU_EVENT_GTC_STATUS_CHANGE, struct gtc_status: 11 u32, 44 B) */
struct ngd_ev_gtc { u64 t_ms; u32 w[11]; bool valid; };

struct ngd_ev_dev {           /* per device: subscription + counters */
	bool subscribed;
	s32 error;                /* last open/enable/read failure (-errno or the driver's code); has_error */
	bool has_error;
	u32 mask;                 /* ONU: the mask the driver reports for our handle */
	u64 since_ms;
	u32 events, malformed, unknown, overflows, overflow_reads;
	bool last_overflow;       /* the previous read carried the overflow flag */
	u32 by_id[NGD_ONU_EV_IDS];
};

enum { NGD_DOC_NGD = 0, NGD_DOC_EVENTS = 1, NGD_DOC_N = 2 };
#define NGD_WAKE_SLOW_MS 500u          /* a wake-up this long is counted (wake_slow) and logged */
struct ngd_ev_daemon {
	u32 wakes;                         /* poll() returns that started a wake-up */
	u32 renders[NGD_DOC_N];            /* documents rendered (ngd.json, events.json) */
	u32 writes[NGD_DOC_N];             /* of them, written (the content differed) */
	u32 wake_last_ms, wake_max_ms, wake_slow;
	u64 wake_max_at_ms;                /* CLOCK_MONOTONIC ms the longest one began */
	const char *wake_max_phase;        /* its longest part (a static name; NULL before any wake-up) */
	u32 wake_max_phase_ms;
};

struct ngd_ev {
	struct ngd_ev_dev onu, opt;
	/* optic scalars */
	u32 servo_ticks;
	u64 servo_last_ms;
	bool servo_active;
	bool has_opt_state, has_laser_age, has_tx_fault, has_tx_disable;
	u32 opt_state, laser_age_s, tx_fault, tx_disable;
	u64 opt_state_ms;
	bool opt_state_seeded;    /* the current state came from the seeding getter, not from an event */
	/* the seed (ngd_ev_seed_optic): once per optic subscription */
	bool has_opt_mode, has_loop_mode, has_pins, has_seed;
	u32 opt_mode, loop_mode, pin_tx_disable, pin_tx_fault;   /* pins: 0xff = not wired */
	u64 seed_ms;
	s32 seed_err;
	/* the stall guardian (omci_ngd.c): a child process sharing the handles that stops the drivers cloning into them
	 * when the daemon has not read for NGD_EV_STALL_MS (an overflow of OUR ONU handle prints the line stock's monitor
	 * reboots on) */
	bool guard_running;
	u32 guard_starts, suspends;
	u64 suspended_ms;
	u32 ovf_trips;            /* ONU overflow episodes this boot (the daemon's own trip, NGD_EV_OVF_MAX) */
	u8 own_sn[8];             /* this ONU's serial, from its last upstream Serial_Number_ONU */
	bool has_own_sn;
	struct ngd_nb nb;         /* the neighbours' pseudonyms (above); ngd_nb_init gives it its key */
	bool ovf_blocked;         /* the ONU handle was given up for the rest of the boot */
	struct ngd_ev_gtc gtc;
	/* rings: next write index + total pushed (lost = pushed - N when larger) */
	struct ngd_ev_tl tl[NGD_EV_TL_N];
	struct ngd_ev_pl pl[NGD_EV_PL_N];
	struct ngd_ev_al al[NGD_EV_AL_N];
	struct ngd_ev_lk lk[NGD_EV_LK_N];
	struct ngd_ev_os os[NGD_EV_OS_N];
	struct ngd_ev_pl plk[NGD_EV_PLK_N];
	u32 tl_n, pl_n, al_n, lk_n, os_n, plk_n;  /* pushed so far (the newest is [(n-1) % N]) */
	struct ngd_ev_gap gap[NGD_EV_GAP_N];      /* the windows a device's events were not read (above) */
	u32 gap_n;
	struct ngd_ev_dip dip[NGD_DIP_N];         /* the Rx dips (above) */
	u32 dip_n;
	bool dirty;
	bool lazy;
	struct ngd_ev_daemon dmn;
};

void ngd_ev_init(struct ngd_ev *m);
/* a fresh pseudonym table with this key (32 bytes: the boot's random key) — and the check a table read back from
 * NGD_NB_PATH must pass before it is used (magic, version, size, count within its cap) */
void ngd_nb_init(struct ngd_nb *nb, const u8 key[32]);
bool ngd_nb_valid(const struct ngd_nb *nb);
/* the pseudonym of a serial that is not this ONU's own: its letter(s), the table grown when it is new (out: >= 5 bytes) */
void ngd_nb_name(struct ngd_nb *nb, const u8 sn[8], char out[8]);

/* One ONU FIFO element (onu_fifo_header {u32 id, u32 len} + payload, big-endian as the driver wrote it), exactly as
 * FIO_ONU_EVENT_FIFO returned it: len = the exchange length, overflow = the exchange's error == 1 (the driver's
 * per-handle overflow flag). The element is validated (header length == len - 8, the payload size the drivers emit
 * for that id); a failing one is counted (malformed / unknown) and recorded nowhere. el is WRITTEN: the payload bytes
 * of a credential-carrying PLOAM message are zeroed before this returns. Returns true when the model changed. */
bool ngd_ev_onu(struct ngd_ev *m, u64 now_ms, u8 *el, u32 len, bool overflow);

/* One optic FIFO element (optic_fifo_header {u32 id, u32 len} + payload). Returns true when the model changed
 * (a servo tick only counts: it changes nothing the document must be rewritten for). */
bool ngd_ev_optic(struct ngd_ev *m, u64 now_ms, const u8 *el, u32 len);

/* a device's gap (dev = NGD_DEV_ONU 0 / NGD_DEV_OPTIC 1, cause NGD_GAP_*). open: starts one at from_ms unless the device
 * has one open (then nothing); close: ends the device's open one at to_ms (none open: nothing); add: a window already over,
 * [from_ms, to_ms], unless the device has one open (it is inside it). Each sets dirty when it records something. */
void ngd_ev_gap_open(struct ngd_ev *m, u32 dev, u32 cause, u64 from_ms);
void ngd_ev_gap_close(struct ngd_ev *m, u32 dev, u64 to_ms);
void ngd_ev_gap_add(struct ngd_ev *m, u32 dev, u32 cause, u64 from_ms, u64 to_ms);

/* The PLOAM state read with FIO_PLOAM_STATE_GET right after subscribing: the timeline's first ("initial") entry. */
void ngd_ev_seed_state(struct ngd_ev *m, u64 now_ms, u32 curr, u32 prev, u32 elapsed_ms);

/* The optic getters' replies read right after an optic subscription (omci_ngd.c subscribe; again on every re-subscribe):
 * state (+ state_ms = now, state source "getter"), laser age, mode, loop mode, pin wiring; a getter that did not answer
 * leaves its field as it was. tx_fault / tx_disable_pin have NO getter and stay event-only. Re-evaluates
 * servo_active; sets dirty. */
void ngd_ev_seed_optic(struct ngd_ev *m, u64 now_ms, const struct ngd_opt_seed *s);

/* the Rx-dip rule (above) over the SLOW ring R right after its newest sample was pushed — c_rx / c_state: the
 * ring's columns of optic.rx_nw and pon.state (>= R->ncol: absent, nothing is judged). Returns true (dirty set) when it
 * recorded a dip; the newest entry (m->dip[(m->dip_n - 1) % NGD_DIP_N]) is that dip. */
bool ngd_ev_rx_dip(struct ngd_ev *m, const struct ngd_live_ring *R, u32 c_rx, u32 c_state);

/* Re-evaluate servo_active at time now; returns true (and sets dirty) when it flipped. */
bool ngd_ev_tick(struct ngd_ev *m, u64 now_ms);

#define NGD_DRV_MS_SKEW 300000u
#define NGD_DRV_MS_SLACK 1000u
bool ngd_ev_driver_mono(u32 driver_ms, u64 read_ms, u64 *out);

/* Names (static strings; "unknown" for an id outside the tables). */
const char *ngd_ploam_name(u32 dir, u32 id);
const char *ngd_optic_state_name(u32 st);
const char *ngd_alarm_name(u32 source, u32 kind, u32 code);
const char *ngd_link_kind_name(u32 kind);

/* The events.json BODY: the envelope head and the "ngd_events" section (omng_env_close adds the tail). */
#define NGD_EV_TOOL "ngd_events"
void ngd_ev_json_body(strbuf *sb, const struct ngd_ev *m, const char *version, s32 pid);

#endif
