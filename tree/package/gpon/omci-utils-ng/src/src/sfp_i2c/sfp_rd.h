/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_RD_H
#define SFP_RD_H

#include "base/base.h"

#define SFP_RD_NB_MAX 3
struct sfp_rd_bucket { const char *name; u16 lo, hi; };          /* offsets [lo, hi) */
extern const struct sfp_rd_bucket sfp_rd_buckets[2][SFP_RD_NB_MAX];
extern const u8 sfp_rd_nb[2];                                    /* buckets per minor: 2 (A0), 3 (A2) */

struct sfp_rd_bstate {
	u32 present;          /* offsets of this bucket set in the LAST successful drain */
	u32 drains_seen;      /* successful drains that had >= 1 bit in this bucket */
	u32 last_seen_s;      /* uptime second (the envelope's updated_s clock) of the last such drain; valid iff drains_seen */
};
struct sfp_rd_minor {
	bool valid;           /* the LAST drain succeeded (false before the first one, and after a failed one: published null) */
	u32 drains;           /* successful drains since start */
	struct sfp_rd_bstate b[SFP_RD_NB_MAX];
};

/* One drain of `minor` (0 = A0, 1 = A2): rc = the ioctl's result (non-zero = failed: the minor becomes null, its history is
 * kept), flags = the driver's 256 reply bytes (0/1 per offset; any non-zero byte counts as set), now_s = uptime second. */
void sfp_rd_account(struct sfp_rd_minor *m, int minor, int rc, const u8 flags[256], u32 now_s);
/* `"host_reads": { "a0": <minor 0 | null>, "a2": <minor 1 | null> }` (no newline, no comma). Returns the length, 0 if it did
 * not fit (out is then not usable). */
u32 sfp_rd_fmt(char *out, u32 cap, const struct sfp_rd_minor m[2]);

/* ---- /proc/driver/sfp_i2c/stats ---- */
struct sfp_vpe1 { bool present, consistent; u32 busy_ticks, txn, seq, count_hz; bool have_wp; u32 wp_refused;
                  bool have_away; u32 aways, away_peak; int margin_min; };
/* the view's text -> out. 0 = parsed (present or not), -1 = not the view's format (no `state:` line, or a present view
 * without its five numbers). */
int sfp_vpe1_parse(const char *txt, struct sfp_vpe1 *out);

struct sfp_vpe1_track {
	int state;            /* -1 = the view could not be read / parsed (published null), 0 = not present, 1 = present */
	struct sfp_vpe1 cur;
	bool have_prev;       /* a consistent present sample to take the next delta from */
	u32 prev_busy, prev_txn;
	u64 prev_ms;
	bool have_delta;      /* the delta between the last two consistent present samples */
	u32 d_ms, d_busy, d_txn;
};
/* One sample: rd = io_read_file's result (< 0: unreadable), txt = the text, now_ms = monotonic ms. busy_ticks deltas are
 * modulo 2^32 (the engine's counter wraps after 2^32 Count ticks of BUSY time, ~21 s at a 200 MHz Count — exact as
 * long as samples are closer than one wrap); a txn that went BACKWARDS (module or image reloaded) restarts the baseline. */
void sfp_vpe1_update(struct sfp_vpe1_track *t, long rd, const char *txt, u64 now_ms);
/* `"vpe1": null | { "present": …, "busy_ticks": …, "txn": …, "consistent": …, "count_hz": …, "delta": null | { "ms": …,
 * "busy_ticks": …, "txn": …, "busy_permille": … } }` (no newline, no comma). Returns the length, 0 if it did not fit. */
u32 sfp_vpe1_fmt(char *out, u32 cap, const struct sfp_vpe1_track *t);

/* WHERE the engine runs: the view's `engine:` line — `engine: tc (TC2 on VPE1, shared with Linux CPU)` from our
 * thread-context engine (drv_sfp_i2c.c sfp_tc_stats_show; ", shared …" only on an SMP kernel, where the VPE is a Linux
 * CPU's). 0 = parsed, -1 = no `engine:` line, or not that format. */
struct sfp_engine { char kind[4]; int tc, vpe; bool shared; };
int sfp_engine_parse(const char *txt, struct sfp_engine *out);

enum { SFP_CENSUS_UNKNOWN = 0, SFP_CENSUS_FREE, SFP_CENSUS_OCCUPIED };
struct sfp_census { bool ran, nodrive, a0_read, have_loaded, have_bank; int v[2]; bool loaded[2]; u32 contention[2], foreign_ack[2];
                    u8 bank[2]; };
int sfp_census_parse(const char *txt, struct sfp_census *out);
/* `"engine": null | { "kind": "tc", "tc": 2, "vpe": 1, "shared": true }` (no newline, no comma); have = a parsed sample.
 * Returns the length, 0 if it did not fit. */
u32 sfp_engine_fmt(char *out, u32 cap, const struct sfp_engine *e, bool have);

#endif
