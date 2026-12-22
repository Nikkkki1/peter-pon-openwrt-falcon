/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_LIVE_H
#define NGD_LIVE_H

#include "base/base.h"
#include "str/str.h"

/* ---- timing (the sandbox build runs SLOW 10x faster so a scenario sees several SLOW ticks) ---- */
#define NGD_LIVE_FAST_MS 1000u
#ifdef NGD_SANDBOX
#define NGD_LIVE_SLOW_MS 6000u
#else
#define NGD_LIVE_SLOW_MS 60000u
#endif
#define NGD_LIVE_WANT_MS 10000u        /* FAST stops this long after the last heartbeat */
#define NGD_LIVE_FAST_CAP 300u         /* 5 min at 1 s */
#define NGD_LIVE_SLOW_CAP 1440u        /* 24 h at 60 s */
#define NGD_LIVE_MAX 186u
#define NGD_LIVE_SLOW_COLS 68u
#define NGD_LIVE_MID_EVERY 5u
#define NGD_LIVE_NULL ((s32)0x80000000)

/* ---- the registry: one row per metric id ---- */
enum ngd_live_kind {
	NGD_LK_GAUGE = 0,   /* the value read (mean in a SLOW aggregate) */
	NGD_LK_RATE,        /* a counter: delta * mul * 1000 / (dt_ms * div) per second */
	NGD_LK_RATIO,       /* two counters: delta(a) * 1000 / delta(b) (per mille) */
	NGD_LK_STATE,       /* the value read (the last in a SLOW aggregate) */
};
enum ngd_live_src {
	NGD_LS_CPU = 0,     /* /proc/stat "cpu": a = busy jiffies, b = total jiffies (idle + iowait count as idle) */
	NGD_LS_CTXT,        /* /proc/stat "ctxt" */
	NGD_LS_INTR,        /* /proc/stat "intr" (its first number: the total) */
	NGD_LS_LOAD1,       /* /proc/loadavg first field x 100 */
	NGD_LS_MEMINFO,     /* /proc/meminfo <key> in kB (row.key) */
	NGD_LS_CONNTRACK,   /* /proc/sys/net/netfilter/nf_conntrack_count */
	NGD_LS_PLOAM_CUR,   /* FIO_PLOAM_STATE_GET 0x400c0604: curr_state */
	NGD_LS_PLOAM_PREV,  /* FIO_PLOAM_STATE_GET: previous_state */
	NGD_LS_SELF,        /* the sampler's own read time of this sample, us */
	NGD_LS_CLI,         /* a driver CLI verb through gpon_cli() and one field of its reply (row.cli, row.key, row.op) */
	NGD_LS_IRQ,         /* /proc/interrupts: the line whose LAST token is row.key; its count (32-bit) */
	NGD_LS_BOSA_RX,     /* FIO_BOSA_RX_STATUS_GET 0x4020cf0c (32 B): row.op NGD_OP_LOS / _LOL / _RX_NW */
	NGD_LS_BOSA_TX,     /* FIO_BOSA_TX_STATUS_GET 0x4018cf0d (24 B): row.op NGD_OP_TX_ON / _BIAS / _MOD / _TX_NW */
	NGD_LS_LASER_T,     /* FIO_MM_LASER_TEMPERATURE_GET 0x4002cb03 (2 B, Kelvin): °C x 100 */
	NGD_LS_DIE_T,       /* FIO_MM_DIE_TEMPERATURE_GET 0x4002cb02 (2 B, Kelvin): °C x 100 */
	NGD_LS_VCC,         /* FIO_MM_DDMI_ELECTRICAL_VOLTAGE_GET 0x4004cb0a (4 B): mV */
	NGD_LS_PSM,         /* FIO_PSM_FSM_STATE_GET 0x40080802 (8 B): state_curr */
	NGD_LS_PE,
	NGD_LS_SCE_DISCARD, /* Σ over ingress queues 0..8 of `gpe_sce_counter_get 3 <q>` counter (MBX, SLOW) */
	NGD_LS_ONU_STATUS,
	NGD_LS_IRQ_THREAD,  /* /proc/<pid>/stat utime + stime (USER_HZ = 100 ticks) of the kthread `irq/<n>-<row.key>` */
	NGD_LS_GTC_ALARM,
	NGD_LS_TREE,
	NGD_LS_GEM_PORTS,   /* /proc/driver/onu/gpe_gem_port (7.5.1's own view, gpe_gem_port_dump): the module's GEM ports and the
	                       Port-ID filter's decryption bit of each, COUNTED (struct ngd_gp) — row.op NGD_OP_GP_*. No Port-ID leaves
	                       the parser */
	NGD_LS_HOST_LANE,
	NGD_LS_QDROP,       /* the egress queues' discards of one direction (struct ngd_qd): `gpetcg 0 <q>` for every queue of the
	                       shaper sampler's last scan, one read per queue per sample — row.op NGD_OP_QD_UP / _DOWN */
	NGD_LS_US_PAUSE,
};
/* row.op: which field of the source */
enum {
	NGD_OP_INT = 0,     /* cli: the ` <key>=` integer */
	NGD_OP_SUM,         /* cli: the ` <key>="a b c"` list, summed */
	NGD_OP_HEALTH,      /* cli scesg: bit 0 terr != 0, bit 1 bstat0 != 0, bit 2 tdebug0 != 0 */
	NGD_OP_LOS, NGD_OP_LOL, NGD_OP_RX_NW,
	NGD_OP_TX_ON, NGD_OP_BIAS, NGD_OP_MOD, NGD_OP_TX_NW,
	NGD_OP_PE_BUSY,
	NGD_OP_PE_BUSY_P,   /* pe_live: PE row.key[0]-'0' (0..5): the max busy per mille of its VMs (the same means); null when it
			       runs none */
	NGD_OP_PE_FREE,     /* pe_live fsqm_free */
	NGD_OP_PE_VIEW_US,  /* pe_live window_ticks / 200 (CP0 Count at 200 MHz: INFERENCE, the patch header) */
	NGD_OP_PE_IQT,      /* pe_live iqt4_<key> */
	NGD_OP_SPEED,       /* cli lanpsg link_status -> the lane rate in Mbit/s: 2 10, 3 100, 4 1000, 5 2500; 0 OFF / 1 DOWN
	                       -> 0; anything else (255 = unknown) -> null */
	NGD_OP_CPU_IRQ,     /* NGD_LS_CPU: a = irq + softirq jiffies of the "cpu " line instead of busy (b = total, as cpu.util_pm) */
	NGD_OP_PE_TSE,      /* pe_live: TSE row.key[0]-'0' (0..5) busy per mille = Σ(tse_samples - tse<n>_idle) x 1000 / Σ tse_samples
			       over the last windows */
	NGD_OP_PE_FSQM_STATE,   /* pe_live fsqm_peak_state 0..4 (OFF ARMED FLOOR STOPPED USER) */
	NGD_OP_PE_FSQM_POOL,    /* pe_live fsqm_pool, segments — null while never armed (state OFF or pool 0), as the three below */
	NGD_OP_PE_FSQM_MIN,     /* pe_live fsqm_min_free, segments (an upper bound of the true minimum since arming) */
	NGD_OP_PE_FSQM_USED,    /* pe_live fsqm_peak_used, segments x 64 = bytes (a lower bound of the true peak since arming) */
	NGD_OP_PE_FSQM_IRQS,    /* pe_live fsqm_t4u_irqs: T4U interrupts since arming */
	NGD_OP_GA_ANY,      /* gtc_alarm `alarm` (gtcag's summary) as 0/1 */
	NGD_OP_GA_LVL,      /* gtc_alarm `<key>` NOW as 0/1 (loss_of_allocation: the BWMSTAT word != 0) */
	NGD_OP_GA_SETS,     /* gtc_alarm `<key>_acks` + `<key>_latch`, mod 2^31: the times the alarm was SET since the last GTC
	                       init (an acknowledged latch counted once, an unacknowledged one once); "set since T" = it rose */
	NGD_OP_GA_SETS_ALL, /* the sum of the 14 NGD_OP_GA_SETS values, mod 2^31 (null unless all 14 are readable) */
	NGD_OP_GA_RESETS,   /* gtc_alarm latch_resets, mod 2^31: blind latch clears (a GTC init, an O5 entry for BWMSTAT) — while it
	                       moves, a "set since" over that interval may be short by the latches cleared unseen */
	NGD_OP_TREE_NOW,    /* the extent of the last finished FRM_RANGE period, per mille (null: not counted) */
	NGD_OP_TREE_MAX,    /* the highest extent of the last NGD_TREE_WIN_MS (STATE: a SLOW sample = the minute's highest) */
	NGD_OP_TREE_CLASS,  /* NGD_TREE_UNKNOWN / _VARIES / _PINNED, null outside O5 */
	/* the shared-fibre view /proc/driver/onu/pon_load (struct ngd_pl_state; one pure function per row) */
	NGD_OP_PL_US_MEAN,  /* ngd_pl_us_mean_pm */
	NGD_OP_PL_OWN_DS,   /* ngd_pl_own_ds_kbps */
	NGD_OP_PL_MC_DS,    /* ngd_pl_mc_ds_kbps */
	NGD_OP_PL_TREE_DS,  /* ngd_pl_tree_ds_pm */
	NGD_OP_PL_TREE_DS_MAX,  /* ngd_pl_tree_ds_max_pm */
	NGD_OP_PL_SWEEP,    /* ngd_pl_sweep_state */
	NGD_OP_PL_DS_CAP,   /* ngd_pl_ds_cap_kbps */
	NGD_OP_GP_DS,       /* gpe_gem_port: the module's own downstream DATA ports (the downstream direction; not the OMCI channel,
	                       not the multicast port) */
	NGD_OP_GP_DS_ENC,   /* of those, the ones the Port-ID filter decrypts (set by the OLT's Encrypted_Port-ID) */
	NGD_OP_HL_RX_ERR,   /* host_lane rx_code_errors (8b/10b receive errors summed by the driver's polls; 32-bit) */
	NGD_OP_HL_ABSORBED, /* host_lane: the sum of loss_gone_* (losses of sync over before the router's link was taken down) */
	NGD_OP_HL_DOWN,     /* host_lane: the sum of loss_down_1s / _10s / _longer (losses that took the link down, counted when
	                       the sync came back) */
	NGD_OP_QD_UP,       /* NGD_LS_QDROP: the upstream queues (those of the T-CONTs) */
	NGD_OP_QD_DOWN,     /* NGD_LS_QDROP: the downstream queues of the LAN port */
	NGD_OP_UP_STATE,    /* NGD_LS_US_PAUSE: the state code (ngd_up_state) */
};
/* row.per: how often the row is read while FAST runs (without FAST, every row is read at the SLOW tick) */
enum { NGD_LIVE_PER_FAST = 0, NGD_LIVE_PER_MID = 1, NGD_LIVE_PER_SLOW = 2 };
#define NGD_LIVE_DUE_ALL 7u
#define NGD_LIVE_F_SLOW 1u             /* row.fl: kept in the SLOW (24 h) ring and its files */
#define NGD_LIVE_F_GEM 2u
#define NGD_LIVE_F_PEAK 4u
#define NGD_LIVE_PEAK_MS 1000u         /* while no page watches (FAST off), the peak rows alone are read at this period so a
                                          peak is a 1 s rate whether or not a page was open (FAST reads them every 1 s too) */
#define NGD_LIVE_PEAK_MIN_WIN_MS 500u  /* a rate over a shorter interval never becomes a peak (two reads close together, e.g. a
                                          FAST start right after a peak-only read, would turn counter granularity into a spike) */
#define NGD_LIVE_PES 6u                /* pe_live's PEs (ONU_GPE_NUMBER_OF_PE_MAX; TSTAT0/TCTRL0 bits 4p+v, p 0..5) */
#define NGD_LIVE_GEMS 16u
enum { NGD_LIVE_W64 = 0, NGD_LIVE_W32 = 1 };   /* counter width (RATE / RATIO) */
enum { NGD_LIVE_DEV_ONU = 0, NGD_LIVE_DEV_OPTIC = 1 };

struct ngd_live_cli {
	u8 dev;             /* NGD_LIVE_DEV_* */
	u8 nargs;           /* 0..4 */
	s8 reset_arg;       /* index into args of a reset mask, -1 = none */
	u8 pad_;
	const char *verb;   /* a bare verb: [a-z0-9_] only */
	u32 args[4];
	const char *field;  /* the reply's `field=` token */
};

struct ngd_live_row {
	const char *id;     /* dotted id, the key in "m" (and in status_schema_v1.json tools.live.m) */
	u8 kind, src, width, per, op, fl, pad_[2];
	u32 mul, div;       /* RATE: value = delta * mul * 1000 / (dt_ms * div); GAUGE: v * mul / div */
	const char *key;    /* MEMINFO key · IRQ name · CLI field · PE queue / PE index */
	const struct ngd_live_cli *cli;
};

#define NGD_LIVE_N 185u
#define NGD_LIVE_IRQ_SRCS 5u
extern const struct ngd_live_row ngd_live_rows[];
/* the inventory's commands (ngd_live_sys.c sends them at every SLOW tick) */
extern const struct ngd_live_cli ngd_live_cli_gtcsg, ngd_live_cli_gpesg, ngd_live_cli_scesg, ngd_live_cli_opticvg,
	ngd_live_cli_sce_discard;
/* `gpegtcg <i>` for GEM port index i (NONE: the ictrlg/octrlg 64-bit totals): the gem.<i> rows' source and the inventory's
 * gem_in_use probe */
extern const struct ngd_live_cli ngd_live_cli_gpegtcg[NGD_LIVE_GEMS];
bool ngd_live_verb_forbidden(const char *verb);

/* ---- one read of every source ---- */
struct ngd_live_raw {
	u64 t_ms;                   /* CLOCK_MONOTONIC ms of the read (= uptime ms on these units) */
	u8 ok[NGD_LIVE_MAX];        /* row r was read */
	u64 a[NGD_LIVE_MAX], b[NGD_LIVE_MAX];   /* GAUGE/STATE: a = the value (as s64); RATE: a = counter; RATIO: a, b */
};

/* a ring of samples over a column set (col[c] = the row of column c): t[cap], v[cap * ncol];
 * seq = the number of the newest sample (0 = none yet) */
struct ngd_live_ring {
	u32 cap, n, head, seq, ncol;  /* head = the slot the next sample goes to */
	u64 *t;
	s32 *v;
	u8 col[NGD_LIVE_MAX];
};

/* the SLOW aggregate of the reads since the last SLOW sample */
struct ngd_live_acc {
	u32 reads;
	s64 sum[NGD_LIVE_MAX];
	u32 cnt[NGD_LIVE_MAX];
	u64 num[NGD_LIVE_MAX], den[NGD_LIVE_MAX];
	s32 last[NGD_LIVE_MAX];
};

struct ngd_live_out;

struct ngd_live {
	const struct ngd_live_row *row;
	u32 nrow;
	/* previous raw values, per row (a row that failed keeps its last good value: the next delta spans the gap) */
	bool have[NGD_LIVE_MAX];
	u64 pa[NGD_LIVE_MAX], pb[NGD_LIVE_MAX], pt[NGD_LIVE_MAX];
	u32 resets;                 /* counter resets seen (all rows, all time) */
	bool reset[NGD_LIVE_MAX];   /* rows whose counter reset in the LAST computed sample (the caller logs them) */
	bool any_reset;
	/* the last value of each MID / SLOW row, published in the FAST samples between two reads of it */
	s32 carry[NGD_LIVE_MAX];
	bool carry_have[NGD_LIVE_MAX];
	u32 fast_k;                 /* FAST samples taken (the MID phase) */
	struct ngd_live_ring fast, slow;
	struct ngd_live_acc acc;
	/* tier */
	bool fast_on;
	u64 want_ms;                /* monotonic ms of the last `live` call (the heartbeat); 0 = none */
	u64 fast_due, slow_due;
	/* cost of the sampler's work per tick, us */
	u32 cost_max, cost_ticks;
	u64 cost_sum;
	u32 inv_seq;
	/* since-boot peaks of the NGD_LIVE_F_PEAK rows (the highest non-null rate value, the uptime ms that sample ended,
	 * the interval it spans) */
	bool peak_have[NGD_LIVE_MAX];
	s32 peak_v[NGD_LIVE_MAX];
	u32 peak_win[NGD_LIVE_MAX];
	u64 peak_t[NGD_LIVE_MAX];
	bool peak_changed;          /* a peak moved in the last computed sample (the caller persists them) */
	bool peak_watch;            /* the caller: some peak row is readable now (a GEM index in use, the line in O5) */
	u64 peak_due;               /* the next peak-only read while FAST is off */
	/* renders the value of the SLOW files' "shaper_state" (ngd_shaper.c's ngd_sh_body_hook over the
	 * daemon's struct ngd_sh); NULL renders null (a program linking ngd_live.c without the shaper sampler) */
	void (*slow_extra)(struct ngd_live_out *o, const void *arg);
	const void *slow_extra_arg;
	void (*slow_tcg)(struct ngd_live_out *o, const void *arg);
	const void *slow_tcg_arg;
	/* renders the value of the SLOW documents' "gtc_totals" (ngd_gtot_body over the daemon's struct
	 * ngd_gtot); NULL renders null */
	void (*slow_gtot)(struct ngd_live_out *o, const void *arg);
	const void *slow_gtot_arg;
};

/* Initialise over caller storage (fast: NGD_LIVE_FAST_CAP samples, slow: NGD_LIVE_SLOW_CAP). now_ms: the first SLOW
 * sample is due one SLOW period later. */
/* fast_v holds NGD_LIVE_FAST_CAP x nrow values, slow_v NGD_LIVE_SLOW_CAP x NGD_LIVE_SLOW_COLS; the SLOW ring's columns are
 * the rows with NGD_LIVE_F_SLOW (at most NGD_LIVE_SLOW_COLS). */
void ngd_live_init(struct ngd_live *L, const struct ngd_live_row *rows, u32 nrow, u64 *fast_t, s32 *fast_v,
		   u64 *slow_t, s32 *slow_v, u64 now_ms);

/* ---- counters ---- */
/* delta of a counter from prev to cur: 1 = *d valid (a 32-bit counter's wrap included: cur < prev with a modular delta
 * below 2^31), -1 = a reset (a decrease that is not a wrap; every decrease of a 64-bit counter). */
int ngd_live_delta(u8 width, u64 prev, u64 cur, u64 *d);

/* ---- samples ---- */
/* Turn one read into a sample (out[r] for every row) using the previous read of each row, and feed the SLOW aggregate.
 * Rates/ratios are null for a row's first read, a zero interval and a reset (reset[r] set). A MID / SLOW row NOT read in
 * this sample publishes its last value (carry) and feeds nothing; a FAST row not read is null. */
void ngd_live_compute(struct ngd_live *L, const struct ngd_live_raw *raw, s32 out[NGD_LIVE_MAX]);
/* The SLOW sample of the aggregate (out) and reset the aggregate; false when no read was fed (then out is all null). */
bool ngd_live_acc_take(struct ngd_live *L, s32 out[NGD_LIVE_MAX]);
/* Append a sample (v indexed by ROW) to a ring (the oldest drops out when full); returns its seq. */
u32 ngd_live_push(struct ngd_live_ring *R, u64 t_ms, const s32 v[NGD_LIVE_MAX]);
/* which rows a sample reads: bit (1 << row.per) of the mask */
static inline bool ngd_live_due_row(const struct ngd_live_row *w, u32 mask) { return (mask >> w->per) & 1u; }
/* The k-th oldest sample held (0 <= k < R->n): its slot. */
u32 ngd_live_slot(const struct ngd_live_ring *R, u32 k);

/* ---- tier ---- */
enum { NGD_LIVE_NONE = 0, NGD_LIVE_START = 1, NGD_LIVE_STOP = 2 };
int ngd_live_want(struct ngd_live *L, u64 now_ms);
/* a `live` method call at now_ms — the heartbeat: FAST starts at the next ngd_live_want and
 * stops NGD_LIVE_WANT_MS after the last call */
void ngd_live_touch(struct ngd_live *L, u64 now_ms);
/* The next monotonic ms the daemon must wake for the sampler. */
u64 ngd_live_due(const struct ngd_live *L);
/* Cost bookkeeping of one tick. */
void ngd_live_cost(struct ngd_live *L, u32 us);

/* ---- rendering: a chunked sink (the SLOW ring is ~100 KB of JSON; it is written through an 8 KB buffer) ---- */
struct ngd_live_out {
	strbuf sb;
	int (*flush)(struct ngd_live_out *o);   /* write sb's bytes somewhere and empty it; < 0 latches err */
	void *ctx;
	int err;
};
/* make room for `need` bytes (flushing when needed) */
void ngd_live_room(struct ngd_live_out *o, u32 need);
enum { NGD_LIVE_RING_FAST = 0, NGD_LIVE_RING_SLOW = 1 };
void ngd_live_body_win(struct ngd_live_out *o, const struct ngd_live *L, int ring, u32 last, u32 skip, bool tier_fast,
		       u32 period_ms);
bool ngd_live_window(const struct ngd_live_ring *R, bool have_since, u32 since, u32 page, u32 *last, u32 *skip);

#define NGD_LIVE_PEAK_MAGIC 0x4F4D4C50u    /* 'OMLP' */
#define NGD_LIVE_PEAK_VERSION 1u
#define NGD_LIVE_PEAK_HDR 16u              /* magic, version, crc of the peak rows' ids, count; then per peak row in registry
                                              order {s32 v (NGD_LIVE_NULL = none), u32 win_ms, u32 t_hi, u32 t_lo} */
void ngd_live_peak_write(struct ngd_live_out *o, const struct ngd_live *L);
/* true = restored: the same peak rows (crc) and every stamp <= now_ms (this boot's: uptime only grows) */
bool ngd_live_peak_restore(struct ngd_live *L, const u8 *buf, u32 len, u64 now_ms);
/* the next peak-only read is due (FAST off, peak_watch): ngd_live_due includes it */

/* ---- the SLOW ring's restart memory (live_slow.bin, native endian) ---- */
#define NGD_LIVE_BIN_MAGIC 0x4F4D4C53u     /* 'OMLS' */
/* CRC-32 of the SLOW ring's id list (NUL-separated) and row kinds: a registry change makes an old file not restorable. */
u32 ngd_live_ids_crc(const struct ngd_live *L);

#define NGD_LIVE_BIN_VERSION2 2u
#define NGD_LIVE_BIN2_HDR 64u
#define NGD_LIVE_T_TORN 0xffffffffffffffffull
struct ngd_live_bin2 {
	u32 magic, version, ncol, ids_crc, cap;
	u32 gen;                    /* even = the header is consistent; odd = being updated */
	u32 n, head, seq;
	u32 pad[7];
};
_Static_assert(sizeof(struct ngd_live_bin2) == NGD_LIVE_BIN2_HDR, "live_slow.bin v2 header");
/* the file's size for this registry */
u32 ngd_live_bin2_size(const struct ngd_live *L);
/* a new, empty ring in map (len = ngd_live_bin2_size) */
void ngd_live_bin2_format(u8 *map, const struct ngd_live *L);
/* Point L's SLOW ring at map when it holds a valid version-2 ring of this registry and this boot (every time <= now_ms,
 * oldest first non-decreasing; a torn / overtaken oldest record of a full ring dropped): 1 = attached with samples (the next
 * SLOW sample due one period after the newest), 0 = attached empty, -1 = not valid (nothing changed) */
int ngd_live_bin2_attach(struct ngd_live *L, u8 *map, u32 len, u64 now_ms);
/* after every push into the mapped ring: the header's n, head, seq (gen odd while they change) */
void ngd_live_bin2_commit(u8 *map, const struct ngd_live_ring *R);

/* ---- parsers (pure; each returns false when the source text does not hold the value) ---- */
/* one cpu line of /proc/stat by name ("cpu" = all, "cpu0", "cpu1" = one CPU, the per-CPU rows' key): busy / total jiffies
 * (busy = total - idle - iowait); ngd_live_stat_u64: "ctxt", the first number of "intr" */
bool ngd_live_stat_cpu_line(const char *s, u32 n, const char *line, u64 *busy, u64 *total);
bool ngd_live_stat_u64(const char *s, u32 n, const char *key, u64 *v);
/* /proc/loadavg: the first field x 100 ("0.52" -> 52), no floating point */
bool ngd_live_load1(const char *s, u32 n, s64 *v);
/* /proc/meminfo "<key>:  <n> kB" */
bool ngd_live_meminfo(const char *s, u32 n, const char *key, s64 *v);
/* a decimal integer file (conntrack count) */
bool ngd_live_int_file(const char *s, u32 n, s64 *v);
/* the `cli` reply: the first token `<field>=<signed integer>` (at the start or after white space / ',' / ';', the value
 * ending at white space, ',', ';' or the end); decimal, or hex with 0x */
bool ngd_live_cli_field(const char *reply, const char *field, s64 *v);
/* the cli reply's ` <field>="a b c"` list (decimal or 0x hex elements): their sum; false when absent or malformed */
bool ngd_live_cli_sum(const char *reply, const char *field, s64 *v);
/* the cli reply's ` <field>="text"`: the text (printable ASCII only; others become '?'), false when absent */
bool ngd_live_cli_str(const char *reply, const char *field, char *out, u32 cap);
/* scesg's health bits (NGD_OP_HEALTH) */
bool ngd_live_sce_health(const char *reply, s64 *v);
/* ---- the typed getters' decoders (big-endian buffers, as the MIPS driver writes them; sfp_daemon.c ddm_measure) ---- */
/* bosa_rx: los / lol (0/1), rx power in nW = meas_power_1490_rssi x 10^6 / 2^17 */
bool ngd_live_bosa_rx(const u8 b[32], int op, s64 *v);
/* bosa_tx: tx_on (tx_enable == 1), bias / mod in uA (8.8 mA x 1000), TX power in nW by the SFF formula of ddm_measure
 * (slope / 64 x (bias + mod / 2 - threshold) / 256 mW); false (null) for TX power while tx_enable != 1 */
bool ngd_live_bosa_tx(const u8 b[24], int op, s64 *v);
/* Kelvin (s16) -> °C x 100; the supply voltage (x 2^-14 V) -> mV */
s64 ngd_live_kelvin_c100(const u8 b[2]);
s64 ngd_live_vcc_mv(const u8 b[4]);
/* /proc/interrupts: the count of the line whose last token is name (the first CPU column), false if absent */
bool ngd_live_irq(const char *s, u32 n, const char *name, u64 *v);
/* /proc/stat "cpu " line: irq + softirq (fields 6, 7) and the total (as ngd_live_stat_cpu_line) — NGD_OP_CPU_IRQ */
bool ngd_live_stat_cpu_irq(const char *s, u32 n, u64 *irq, u64 *total);
/* lanpsg's link_status -> Mbit/s (NGD_OP_SPEED); false = unknown */
bool ngd_live_link_mbps(s64 link_status, s64 *mbps);
/* /proc/driver/onu/status: the "(<us> usec)" of the line `<spaces><name>-isr max duration = <ticks> ticks (<us> usec)` */
bool ngd_live_isr_max_us(const char *s, u32 n, const char *name, u64 *us);
/* /proc/<pid>/stat: the comm (between the first '(' and the LAST ')', at most cap - 1 bytes) and utime + stime (fields 14,
 * 15); false when malformed */
bool ngd_live_pid_stat(const char *s, u32 n, char *comm, u32 cap, u64 *ticks);
/* comm is exactly "irq/<decimal>-<name>" (a primary irq thread of that action; "irq/<n>-s-<name>" is a secondary and does
 * not match) */
bool ngd_live_irq_comm(const char *comm, const char *name);
struct ngd_live_pe {
	bool have_samples, have_window, have_tctrl, have_free;
	u32 samples, window_ticks, tctrl0, fsqm_free;
	u32 vm[24];                 /* the pe<p>_vm<v> counts, index 4p+v */
	u32 vm_have;                /* bit 4p+v: its line was present */
	u32 iqt[9];
	u32 iqt_have;
	/* B38 — TSESTAT sampling; B40 — the FSQM pool peak */
	bool have_tse;
	u32 tse_samples;
	u32 tse_idle[NGD_LIVE_PES];
	u32 tse_have;               /* bit n: tse<n>_idle was present */
	u32 fsqm_have;              /* bit NGD_LIVE_FQ_*: its line was present */
	u32 fsqm[5];                /* index NGD_LIVE_FQ_* */
	const struct ngd_live_pe_ring *ring;   /* set by ngd_live_pe_keep (this window is that ring's newest); parse clears it */
};
enum { NGD_LIVE_FQ_STATE = 0, NGD_LIVE_FQ_POOL, NGD_LIVE_FQ_MIN, NGD_LIVE_FQ_USED, NGD_LIVE_FQ_IRQS };
#define NGD_LIVE_PE_WINS 5u
#define NGD_LIVE_PE_WIN_MS 10000u
struct ngd_live_pe_win {
	u64 t_ms;                   /* the daemon's monotonic ms when it was parsed */
	u32 samples;                /* 0 = no samples line */
	u32 vm_have, vm[24];
	u32 tse_samples;            /* 0 = no tse_samples line */
	u32 tse_have, tse_idle[NGD_LIVE_PES];
};
struct ngd_live_pe_ring {
	struct ngd_live_pe_win w[NGD_LIVE_PE_WINS];
	u32 n, next;                /* windows held; the slot the next one goes into */
};
void ngd_live_pe_parse(const char *s, u32 n, struct ngd_live_pe *pe);
/* the window just parsed into pe enters r (call it ONCE per parse) and pe's busy values become r's means */
void ngd_live_pe_keep(struct ngd_live_pe_ring *r, struct ngd_live_pe *pe, u64 t_ms);
bool ngd_live_pe_value(const struct ngd_live_pe *pe, int op, const char *key, s64 *v);
#define NGD_LIVE_GA_LATCHED 14u        /* the latch-backed fields: the first 14 of ngd_live_ga_names (gtcag's order) */
#define NGD_LIVE_GA_FRM_N 4u           /* the four frm_range_* lines */
#define NGD_LIVE_GA_FIELDS 19u         /* + ploam_dis ploam_dact ploam_mis ploam_mem ploam_suf (physical_equipment_error is
                                          always 0 — gtc_alarm_get never writes it — and has no row) */
extern const char *const ngd_live_ga_names[NGD_LIVE_GA_FIELDS];
extern const u8 ngd_live_ga_len[NGD_LIVE_GA_FIELDS];   /* strlen of each name */
struct ngd_live_ga {
	bool have_any, have_resets;
	u32 any, resets;
	u32 lvl[NGD_LIVE_GA_FIELDS], latch[NGD_LIVE_GA_LATCHED], acks[NGD_LIVE_GA_LATCHED];
	u32 lvl_have, latch_have, acks_have;   /* bit i: that line of field i was present */
	/* the driver's FRM_RANGE latch — frm_range_last (the word gtc_frm_reset read right before its
	 * reset: one whole finished period), frm_range_last_age_ms, frm_range_resets, frm_range_now (the running period). A
	 * driver without the latch prints none; one whose PSM thread has not reset yet prints no _last / _last_age_ms */
	u32 frm[NGD_LIVE_GA_FRM_N];
	u32 frm_have;               /* bit NGD_LIVE_GA_FRM_*: its line was present */
};
enum { NGD_LIVE_GA_FRM_LAST = 0, NGD_LIVE_GA_FRM_AGE, NGD_LIVE_GA_FRM_RESETS, NGD_LIVE_GA_FRM_NOW };
void ngd_live_ga_parse(const char *s, u32 n, struct ngd_live_ga *ga);
bool ngd_live_ga_value(const struct ngd_live_ga *ga, int op, const char *key, s64 *v);
#define NGD_TREE_FRAME_B 19440u        /* bytes per 125 us upstream frame at 1.24416 Gbit/s (0x4BEF = the last byte index) */
#define NGD_TREE_FLOOR_PM 990u         /* "at the frame end": every pinned signature on fibre is >= 993 */
#define NGD_TREE_FRESH_MS 2500u
#define NGD_TREE_PIN_N 2u
#ifdef NGD_SANDBOX                     /* the sandbox runs 10x faster, as its SLOW tick */
#define NGD_TREE_PIN_MS 3000u
#define NGD_TREE_WIN_MS 6000u
#else
#define NGD_TREE_PIN_MS 30000u
#define NGD_TREE_WIN_MS 60000u         /* the rolling window of pon.tree_us_max_pm */
#endif
#define NGD_TREE_RING 64u              /* values held for the window: one a second while a page watches */
enum { NGD_TREE_UNKNOWN = 0, NGD_TREE_VARIES = 1, NGD_TREE_PINNED = 2 };
struct ngd_tree {
	bool in_o5;                 /* the session is open (the last known PLOAM state was O5) */
	u32 n_valid, n_low;         /* counted values of the session; of them below the floor */
	u64 first_ms, last_ms;      /* the first / last counted value */
	u32 head, n;
	u64 t[NGD_TREE_RING];
	u16 pm[NGD_TREE_RING];
	s32 now_pm;                 /* this sample's extent, NGD_LIVE_NULL when it did not count */
};
s32 ngd_tree_extent_pm(u32 word);
/* one sample at t_ms: ploam = the PLOAM state read in the same sample (-1 = unknown: the sample is ignored, the session kept);
 * have = gtc_alarm printed the latch (frm_range_last and frm_range_last_age_ms); word / age_ms = those two values */
void ngd_tree_feed(struct ngd_tree *T, u64 t_ms, s32 ploam, bool have, u32 word, u32 age_ms);
s32 ngd_tree_max_pm(const struct ngd_tree *T, u64 now_ms);   /* over the values of the last NGD_TREE_WIN_MS; null if none */
s32 ngd_tree_class(const struct ngd_tree *T);                 /* NGD_TREE_*; null outside O5 */
#define NGD_PL_VERSION 2u
#define NGD_PL_FILE 8192u
#define NGD_PL_TREE_HOLD_MS 5000u
#define NGD_PL_LINE_BPMS 311040u       /* downstream line bytes per ms: 2,488,320 kbit/s / 8 */
#define NGD_PL_FRAME_MIN 5u            /* a GEM frame is at least its 5-byte header ... */
#define NGD_PL_PAYLOAD_MAX 4095u       /* ... and carries at most 4095 payload bytes (the 12-bit PLI) */
#define NGD_PL_FRAME_SLACK 8u          /* frames and bytes are two register reads: the bytes may run a few frames ahead */
#define NGD_PL_SLACK_MS 250u           /* a read's time stamp is taken before the file is read */
#define NGD_PL_RATE_MAX_KBPS 2612736u  /* the downstream line rate x 1.05: a rate above it is impossible -> null */
#define NGD_PL_CAP_FEC_KBPS 2329728u   /* the downstream capacity tree_ds_pm is a share of, FEC on ... */
#define NGD_PL_CAP_NOFEC_KBPS 2486400u /* ... and FEC off (the contract's figures) */
#define NGD_PL_MC_SLACK 20u            /* multicast above the accepted total by at most 1/20 is the two units' difference: own 0 */
enum {
	NGD_PL_PLOAM = 0, NGD_PL_FEC, NGD_PL_US_SAMPLES, NGD_PL_US_EXT_SUM, NGD_PL_US_SKIPPED, NGD_PL_FRM_RESETS,
	NGD_PL_RX_FRAMES, NGD_PL_RX_BYTES, NGD_PL_MC_BYTES, NGD_PL_MC_GEN, NGD_PL_SWEEP_MODE, NGD_PL_SWEEP_LATCHED,
	NGD_PL_SWEEP_TRIPS, NGD_PL_SWEEP_LAST_TRIP, NGD_PL_SWEEPS, NGD_PL_FOREIGN_SUM, NGD_PL_CLOSED_BYTES, NGD_PL_CLOSED_NS,
	NGD_PL_N
};
extern const char *const ngd_pl_keys[NGD_PL_N];   /* the view's key of each NGD_PL_* field */
struct ngd_pl {
	u64 t_ms;                   /* the read's uptime ms */
	bool ok;                    /* the view was read and says pon_load_version=2 */
	u32 have;                   /* bit NGD_PL_*: its line was present and in range */
	u64 v[NGD_PL_N];
	/* ngd_pl_extend: ds_rx_frames / ds_rx_bytes carried on in 64 bits within an epoch */
	bool ext;
	u32 epoch;
	u64 frames, bytes;
};
/* Parse one read (s, n bytes) taken at t_ms. Whitespace-separated `key=value` tokens, decimal or 0x hex; an unknown key or a
 * token without '=' is ignored; a last token with no whitespace after it is ignored (a read cut short) */
void ngd_pl_parse(const char *s, u32 n, u64 t_ms, struct ngd_pl *p);
struct ngd_pl_state {
	/* the extender (every read) */
	bool ext_have;
	u32 epoch, raw_f, raw_b;
	u64 ext_t, ext_f, ext_b;
	/* the previous SAMPLE's read */
	bool have_prev;
	struct ngd_pl prev;
	/* this sample's row values (NGD_LIVE_NULL = null) */
	s32 us_mean_pm, own_ds_kbps, mc_ds_kbps, tree_ds_pm, tree_ds_max_pm, sweep_state, ds_cap_kbps;
	/* tree_ds_pm, held: the read the last figure was computed to, the figure, its time */
	bool have_tree_a;
	struct ngd_pl tree_a;
	s32 tree_v;
	u64 tree_t;
	/* tree_ds_pm's values of the last NGD_TREE_WIN_MS */
	u32 head, n;
	u64 t[NGD_TREE_RING];
	u16 pm[NGD_TREE_RING];
};
void ngd_pl_init(struct ngd_pl_state *S);
/* carry ds_rx_frames / ds_rx_bytes of p on (p->ext, epoch, frames, bytes) */
void ngd_pl_extend(struct ngd_pl_state *S, struct ngd_pl *p);
/* the rows (a = the previous sample's read, b = this one) */
s32 ngd_pl_us_mean_pm(const struct ngd_pl *a, const struct ngd_pl *b, s32 tree_class);  /* null while tree_class is pinned */
s32 ngd_pl_own_ds_kbps(const struct ngd_pl *a, const struct ngd_pl *b);
s32 ngd_pl_mc_ds_kbps(const struct ngd_pl *a, const struct ngd_pl *b);
s32 ngd_pl_tree_ds_pm(const struct ngd_pl *a, const struct ngd_pl *b);
s32 ngd_pl_sweep_state(const struct ngd_pl *b);              /* 0 off · 1 measuring · 2 switched off by a safety check */
s32 ngd_pl_ds_cap_kbps(const struct ngd_pl *b);              /* the capacity tree_ds_pm is a share of at b (its FEC state) */
s32 ngd_pl_tree_ds_max_pm(const struct ngd_pl_state *S, u64 now_ms);
/* a sample: extend p, compute every row against the previous sample's read, keep p as that read */
void ngd_pl_sample(struct ngd_pl_state *S, struct ngd_pl *p, s32 tree_class);
/* a read between two samples (the peak-only reads): extend only */
void ngd_pl_keep(struct ngd_pl_state *S, struct ngd_pl *p);
#define NGD_TCG_MAX 24u                /* the driver's table: <= 8 T-CONTs + the OMCC on a real ONU */
#define NGD_TCG_LINE 256u              /* the driver's longest record line is 175 bytes */
#define NGD_TCG_FILE 8192u             /* the read buffer; the driver's worst case is 24 x 175 + 184 = 4,384 bytes */
#define NGD_TCG_SS_MAX 0x4befu         /* SSTART / SSTOP: a byte index in the 19,440-byte frame (the driver's validity bound) */
struct ngd_tcg_rec {
	u32 alloc, slot, hits, idx_mask, flags_or;   /* slot 32 = not in GTC_TCONT (seen only in the BW map) */
	u32 sstart_min, sstart_max, sstop_min, sstop_max;   /* over its hits, valid when have_range */
	bool omcc, have_range;
	u64 bytes, bytes_per_s;
};
struct ngd_tcg {
	u32 samples, nonzero, torn, invalid, repeat, dropped, used, ids, n;
	bool changed;
	u64 window_ns;
	struct ngd_tcg_rec r[NGD_TCG_MAX];
};
bool ngd_tcg_parse(const char *s, u32 n, struct ngd_tcg *g);
/* The "tcont_grant" object: t_ms = the uptime ms the read ended, read_ms = how long the read
 * blocked its reader */
void ngd_tcg_body(struct ngd_live_out *o, const struct ngd_tcg *g, u64 t_ms, u32 read_ms);
#define NGD_GTOT_N 6u
struct ngd_gtot_field { const char *name, *field; u8 width; };
extern const struct ngd_gtot_field ngd_gtot_fields[NGD_GTOT_N];
struct ngd_gtot {
	bool have;                  /* a read was counted (or carried over from a previous daemon of this boot) */
	bool restored;              /* the totals were carried over from a previous daemon of this boot */
	bool changed;               /* the last feed moved a total, or was the first (the caller persists) */
	u32 reads, driver_resets;
	u64 t_ms, since_ms;         /* uptime ms of the last counted read · of the first one this boot */
	u64 last[NGD_GTOT_N], total[NGD_GTOT_N];
};
/* Count one gtctcg reply read at t_ms: false (nothing counted) for a reply without errorcode=0 or without every field */
bool ngd_gtot_feed(struct ngd_gtot *g, const char *reply, u64 t_ms);
/* The "gtc_totals" object ({t_ms, since_ms, reads, restored, driver_resets, <name>: total ...}), null before the first read */
void ngd_gtot_body(struct ngd_live_out *o, const struct ngd_gtot *g);
/* The restart memory: one line "gtc_totals 1 BOOT since_ms t_ms reads driver_resets last[6] total[6]\n" (BOOT "-" when the
 * boot id is unreadable; its length, 0 = no room);
 * restore = true only for a well-formed line of THIS boot (boot_id as read; "" matches "") */
u32 ngd_gtot_save(char *buf, u32 cap, const struct ngd_gtot *g, const char *boot_id);
bool ngd_gtot_restore(struct ngd_gtot *g, const char *buf, u32 n, const char *boot_id);
/* a gpegtcg reply: true = answered and parsed; *used = rx_frames or tx_frames non-zero (the GEM port index has carried
 * traffic since its counters last started) */
bool ngd_live_gem_used(const char *reply, bool *used);
/* a row's read gate: false for a NGD_LIVE_F_GEM row whose index is not in gem_mask */
static inline bool ngd_live_row_gem_ok(const struct ngd_live_row *w, u32 gem_mask)
{
	return !(w->fl & NGD_LIVE_F_GEM) || (w->cli && w->cli->args[0] < 32u && ((gem_mask >> w->cli->args[0]) & 1u));
}
/* Build a `cli` row's command into buf. -1 = refused: a verb that is not [a-z0-9_]+, more than 4 args, or ⛔ a non-zero
 * value declared at reset_arg (a counter-reset mask is ALWAYS 0: the reset would steal counts from omcid's PM reports).
 * Otherwise the length. */
int ngd_live_cli_cmd(const struct ngd_live_cli *c, char *buf, u32 cap);

#define NGD_GP_FILE 16384u             /* 256 GEM ports at most (the GPIX space) x 50 bytes + the header: 12.9 KB */
struct ngd_gp {
	bool have;
	u32 ds, ds_enc;
};
/* n = the bytes read, cap = the buffer's size (n >= cap - 1: possibly cut, null) */
void ngd_gp_parse(const char *s, u32 n, u32 cap, struct ngd_gp *g);
struct ngd_hl {
	bool lane;                  /* `port=` >= 0 and `poll=` other than none */
	bool have_err, have_gone;
	u32 rx_err, gone;
	u32 down_have;              /* bit d: loss_down_{1s,10s,longer}[d] was present */
	u32 down[3];
};
void ngd_hl_parse(const char *s, u32 n, struct ngd_hl *h);
bool ngd_hl_value(const struct ngd_hl *h, int op, s64 *v);

int ngd_up_state(const char *s, u32 n);

/* ---- the egress queues' discards: frames a queue dropped because its own threshold was exceeded (`gpetcg 0 <q>`, the four
 * colours summed). The queues are those of the shaper sampler's last complete scan (ngd_shaper.h): upstream = a queue on a valid
 * T-CONT's egress port, downstream = a queue on a LAN port's egress port (the module's one LAN port is the router's). Each
 * queue's count is cumulative (a read does not clear it); the total adds each queue's increase since it joined its direction,
 * so a queue entering or leaving the set never shows as a burst, and a count that went back (a driver reload, a 32-bit colour
 * counter that wrapped) is re-based instead of counted ---- */
#define NGD_QD_QUEUES 256u
#define NGD_QD_EPN_LAN0 64u            /* a LAN port's egress port is 64 + its physical port (OCTRLL CFG.EPN reads 64..67) */
#define NGD_QD_LAN_PORTS 4u
enum { NGD_QD_NONE = 0, NGD_QD_UP = 1, NGD_QD_DOWN = 2 };
/* a queue's direction from its egress port and whether that port is a valid T-CONT's (qos_hw and the sampler share it) */
static inline u8 ngd_qd_dir(bool on_tcont, u32 epn)
{
	return on_tcont ? NGD_QD_UP : epn - NGD_QD_EPN_LAN0 < NGD_QD_LAN_PORTS ? NGD_QD_DOWN : NGD_QD_NONE;
}
struct ngd_qd {
	u64 total;                  /* the running sum (only grows) */
	u64 last[NGD_QD_QUEUES];    /* each member's count at its last read */
	u8 have[NGD_QD_QUEUES];     /* last[q] is a base */
};
/* one sample of direction `want`: dir[q] the scan's direction of each queue, ok[q] / cnt[q] this sample's read of it. True when
 * at least one queue has that direction and every one of them was read (A->total is then this sample's value); false = null
 * (no such queue, or a read failed — the queues that answered are still counted, so the next value spans the gap) */
bool ngd_qd_feed(struct ngd_qd *A, const u8 *dir, u8 want, const u8 *ok, const u64 *cnt);
/* the command template of the reads (args[1] = the queue) */
extern const struct ngd_live_cli ngd_live_cli_qdrop;

/* ---- inventory (live_inv.json) ---- */
struct ngd_live_inv {
	char kernel[80];            /* /proc/sys/kernel/osrelease; "" = unknown (null) */
	char cmdline[512];          /* /proc/cmdline, credential-like values replaced (ngd_live_cmdline_clean) */
	char cmdline_credentials[512];
	char cpu_model[80];         /* /proc/cpuinfo "cpu model" */
	s64 mem_total_kb, bogomips_x100;   /* -1 = unknown */
	u32 start_uptime_s;         /* the daemon's start, CLOCK_MONOTONIC s */
	bool have_cmdline;
	char onu_version[80], pe_fw_version[80], cop_versions[80], optic_version[80];   /* onu_version_get · opticvg */
	s64 onu_id, pe_count, pe_vms, pool_segments;   /* gtcsg onu_id · gpesg num_pe · scesg tctrl0 (PE 0's VMs) · gpesg ssb_size */
	/* same gtcsg reply as onu_id (no extra COR(o) call, B27): ds_fec/us_fec = *_fec_enable (0/1; -1 = unknown -> null,
	 * rendered bool), response_time = onu_response_time ns (-1 = unknown/absent -> null) */
	s64 ds_fec, us_fec, response_time;
	u32 gem_in_use;
};
/* /proc/cpuinfo "<key>\t: value" -> out (trimmed); false if absent */
bool ngd_live_cpuinfo(const char *s, u32 n, const char *key, char *out, u32 cap);
/* "265.42" -> 26542 */
bool ngd_live_dec100(const char *s, s64 *v);
void ngd_live_cmdline_clean(const char *in, u32 n, char *out, u32 cap, char *sec, u32 scap);
/* the inventory section body; "changed" is decided on the body rendered with inv_seq 0 (ngd_live_sys.c) */
void ngd_live_inv_body(strbuf *sb, const struct ngd_live_inv *inv, u32 inv_seq);

#if defined(__mips__)
/* ---- the daemon's side (ngd_live_sys.c): reads, files, the tick. omci_ngd.c calls exactly these. The sampler opens its
 * OWN /dev/onu0 and /dev/optic0 handles (no event mask on them, so the drivers keep no FIFO for them): its sources stay
 * readable when the event handles are down (the overflow cap gives the ONU one up for the boot). ---- */
typedef void (*ngd_live_logf)(int pri, const char *fmt, ...) ATTR_PRINTF(2, 3);
/* At daemon start, after the device subscription: the baseline read, the SLOW ring restored from live_slow.bin when it
 * belongs to this boot, the inventory, and every file published once (so live_get answers from the first second). */
void ngd_live_begin(u64 now_ms, s32 pid, ngd_live_logf log);
/* A hook the writer calls after every 8 KiB chunk it writes (and between two files): omci_ngd beats the stall guardian and
 * drains a pending ONU FIFO there, so even the largest write (the full SLOW ring, ~100-220 KB of JSON once a minute)
 * never holds a driver element longer than one chunk's rendering. Never called while a source is being read. */
void ngd_live_set_yield(void (*fn)(void));
/* The next monotonic ms the sampler needs a wake-up (joins the loop's `wake`; the drop recorder's 5-s read included). */
u64 ngd_live_next(void);
/* where the drop recorder's samples go — kind 5: the 5-s read of ngd_drop_cols (its own context, every
 * NGD_DROP_S5_MS, always), kind 60: the SLOW sample's values of the same columns; v in ngd_drop_cols order */
void ngd_live_set_drop(void (*fn)(u32 kind, u64 t_ms, const s32 *v));
/* called after every SLOW sample is pushed, with the SLOW ring and its columns of optic.rx_nw and
 * pon.state (NGD_LIVE_MAX: not in the ring) — omci_ngd's Rx-dip rule (ngd_ev_rx_dip) reads its history there */
void ngd_live_set_slow(void (*fn)(const struct ngd_live_ring *R, u32 c_rx, u32 c_state));
bool ngd_live_watched(void);
void ngd_live_tick(u64 now_ms, bool dump);
struct ngd_ub_call;
struct ngd_ub_rb;
int ngd_live_api_live(const struct ngd_ub_call *c, const struct ngd_ub_rb *rb);
int ngd_live_api_inventory(const struct ngd_ub_call *c, const struct ngd_ub_rb *rb);
u32 ngd_live_inv_seq(void);                       /* the inventory's version now (the `inventory` event) */
/* an OMCI MIB reset was seen — the shaper sampler re-scans the shaper / queue configuration at each of the next
 * NGD_SH_RESCAN_AFTER_RESET SLOW ticks (the OLT provisions after it) */
void ngd_live_shaper_rescan(void);
#define NGD_TCG_LEAD_MS 1500u          /* the read is requested this long before each SLOW tick: its ~64-130 ms sleep is over by
                                          then, so the SLOW sample carries a read ≤ ~1.5 s old */
#endif

#endif
