/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UG_H
#define UG_H

#include "base/base.h"
#include "str/str.h"
#include <fcntl.h>

#define UG_VERSION            "1"
#define UG_LINE_BYTES_PS      155520000u   /* GPON upstream 1.24416 Gbit/s in bytes per second */
#define UG_LINE_KBPS          1244160u
#define UG_FRAMES_PS          8000u        /* one 125 us frame */
#define UG_IDLE_FRAME_BYTES   5u
#define UG_INTERVAL_MS        200u
#define UG_WINDOW_DEF_MS      10000u
#define UG_WINDOW_MIN_MS      3000u        /* shorter cannot hold UG_PLATEAU_MIN_BUCKETS one-second buckets */
#define UG_WINDOW_MAX_MS      20000u
#define UG_STALL_US           20000000u    /* an interval longer than this may hide a second txtcnt wrap: never summed */
#define UG_FULL_IDLE_PM       50u          /* the STRICT tier: an interval is FULL when idle fill <= 5 % of the grant */
#define UG_BUCKET_US          1000000u
#define UG_LOADED_DATA_PM     850u
#define UG_PLATEAU_SPREAD_PM  50u
#define UG_PLATEAU_MIN_BUCKETS 3u
#define UG_MAX_BUCKETS        32u          /* UG_WINDOW_MAX_MS / UG_BUCKET_US = 20, with room */
#define UG_MAX_IDS            24u          /* tcont_grant prints at most 24 Alloc-IDs (patch 99z8 GTC_TCG_IDS) */
#define UG_NO_SLOT            32u          /* tcont_grant's "not in GTC_TCONT" */

/* one sample of /proc/driver/onu/octrlg */
struct ug_ctr {
	u32 ctrl, txtpcnt, txttcnt, txticnt, txtcnt, txtbcntl;
};
/* 0 parsed · UG_PARSE_INACTIVE "octrlg not activated" · UG_PARSE_MISSING a field absent / not hex */
enum { UG_PARSE_OK = 0, UG_PARSE_INACTIVE = 1, UG_PARSE_MISSING = 2 };
int ug_parse_octrlg(const char *text, struct ug_ctr *c);

/* one bucket: consecutive valid intervals summing to >= UG_BUCKET_US */
struct ug_bucket {
	u64 grant, data, idle, dt_us, start_us;           /* start_us: offset from the window's first sample */
	bool gap_before;                                  /* a dropped interval separates it from the previous bucket */
};
/* the window's accumulator */
struct ug_acc {
	u32 valid, full, stalled, implausible, octrlg_off;
	u64 grant, payload, idle, allocs, dt_us;          /* sums over the VALID intervals */
	u32 min_kbps, max_kbps;                           /* spread of the valid intervals' grant rate */
	u64 seen_us;                                      /* every interval's duration, dropped ones included */
	u32 n_buckets;
	struct ug_bucket b[UG_MAX_BUCKETS];
	struct ug_bucket open;                            /* the bucket being filled (< UG_BUCKET_US: never judged) */
	bool gap;                                         /* a dropped interval since the last closed bucket */
};
/* the plateau (the cap): first bucket, count, the run's sums and its grant spread */
struct ug_plateau {
	u32 first, count;
	u64 grant, data, idle, dt_us;
	u32 min_kbps, max_kbps;
};
/* true and *p filled when the window holds a plateau of >= UG_PLATEAU_MIN_BUCKETS loaded, stable buckets */
bool ug_plateau_find(const struct ug_acc *a, struct ug_plateau *p);
/* a bucket is LOADED: data >= UG_LOADED_DATA_PM of its grant */
bool ug_bucket_loaded(const struct ug_bucket *b);
void ug_acc_init(struct ug_acc *a);
/* add the interval prev -> cur that lasted dt_us. Returns UG_IV_* */
enum { UG_IV_VALID = 0, UG_IV_STALLED = 1, UG_IV_IMPLAUSIBLE = 2, UG_IV_OFF = 3, UG_IV_EMPTY = 4 };
int ug_acc_add(struct ug_acc *a, const struct ug_ctr *prev, const struct ug_ctr *cur, u64 dt_us);
/* bytes over dt_us -> kbit/s, rounded */
u64 ug_kbps(u64 bytes, u64 dt_us);

struct ug_id {
	u32 alloc, slot, omcc, hits;
	u64 bytes;
};
/* 0 parsed (n rows, possibly 0) · -1 not the view's shape */
int ug_parse_tcont_grant(const char *text, struct ug_id *ids, u32 cap, u32 *n);
int ug_parse_lost(const char *text, u64 *v);

/* what the program saw, besides the counters */
#define UG_E_NO_OCTRLG      0x0001u   /* /proc/driver/onu/octrlg unreadable */
#define UG_E_INACTIVE       0x0002u   /* "octrlg not activated" */
#define UG_E_PARSE          0x0004u   /* a field missing */
#define UG_E_OCTRLG_OFF     0x0008u   /* ctrl bit 0 clear: the counters read zero (7.5.1 octrlg_counter_get) */
#define UG_E_NO_STATUS      0x0010u   /* the PLOAM state was not readable */
#define UG_E_NOT_O5         0x0020u
#define UG_E_STALLED        0x0040u
#define UG_E_IMPLAUSIBLE    0x0080u
#define UG_E_INTERRUPTED    0x0100u
#define UG_E_NO_SPLIT       0x0200u   /* tcont_grant unreadable */
#define UG_E_SPLIT_PARSE    0x0400u
#define UG_E_LOST           0x0800u   /* octrlg became unreadable mid-window */
#define UG_E_TOO_SHORT      0x1000u   /* no valid interval */
#define UG_E_NO_LOST        0x2000u   /* the refused-allocation count was not readable at both ends, or went back (an interval
                                       * reset): refused and capped cannot be told apart */
struct ug_run {
	u32 window_ms;
	u64 elapsed_us;            /* first sample -> last sample */
	int state0, state1;        /* -1 unknown */
	u32 errors;
	bool lost_have;            /* lost_allocs is a reading */
	u64 lost_allocs;           /* allocations the module refused during the window */
	bool split_wanted;
	bool split_read;           /* tcont_grant read and parsed: alloc_ids[] comes from it */
	u32 n_ids;
	struct ug_id ids[UG_MAX_IDS];
	u64 cost_ms;
};
/* the load verdict of a window (a static string), or NULL when there is none to give */
const char *ug_load(const struct ug_acc *a, const struct ug_run *r);
/* the section's value: {"version":1,…} */
void ug_render(strbuf *sb, const struct ug_acc *a, const struct ug_run *r);

#endif
