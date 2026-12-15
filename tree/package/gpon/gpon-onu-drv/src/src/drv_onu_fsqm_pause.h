/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef _drv_onu_fsqm_pause_h
#define _drv_onu_fsqm_pause_h

#define FSQM_PAUSE_THR_MAX	0x7FFFu		/* the threshold registers' field (FSQM_FSQT1_FSQT_MASK) */

/* the register a write goes to: its offset in the FSQM block (drv_onu_ll_fsqm.c asserts them against struct onu_reg_fsqm) */
#define FSQM_PAUSE_REG_ASSERT	0x70u		/* FSQT1: pause_1 asserted while OFSC is below it */
#define FSQM_PAUSE_REG_RELEASE	0xF0u		/* FSQT3: pause_1 released when OFSC rises above it */

/* the switch (gpon.onu.us_pause, the module parameter us_pause): auto writes the thresholds only while the router's lane runs
   at 2.5 Gbit/s — at 1 Gbit/s a download faster than the router's link fills the packet memory by itself, and a PAUSE would
   then stop that download's acknowledgements; on writes them at any speed; off never */
enum fsqm_pause_mode { FSQM_PAUSE_OFF = 0, FSQM_PAUSE_ON, FSQM_PAUSE_AUTO };

static inline bool fsqm_pause_in_force(const enum fsqm_pause_mode mode, const bool lane_2500)
{
	return mode == FSQM_PAUSE_ON || (mode == FSQM_PAUSE_AUTO && lane_2500);
}

/* why marks were refused (0 = taken) */
enum fsqm_pause_why {
	FSQM_PAUSE_OK = 0,
	FSQM_PAUSE_NO_POOL,		/* the free list's size is not known yet (or out of the field) */
	FSQM_PAUSE_ZERO,		/* a mark of 0 segments */
	FSQM_PAUSE_EQUAL,		/* the two marks equal: no hysteresis */
	FSQM_PAUSE_REVERSED,		/* the release mark above the assert mark */
	FSQM_PAUSE_BEYOND,		/* the assert mark at or beyond the pool */
};

/* the marks (segments in use) -> the thresholds (free segments): assert = pool - assert_used, release = pool - release_used */
static inline enum fsqm_pause_why fsqm_pause_marks(const uint32_t pool, const uint32_t assert_used, const uint32_t release_used,
						   uint32_t *thr_assert, uint32_t *thr_release)
{
	*thr_assert = 0;
	*thr_release = 0;
	if (pool == 0 || pool > FSQM_PAUSE_THR_MAX)
		return FSQM_PAUSE_NO_POOL;
	if (assert_used == 0 || release_used == 0)
		return FSQM_PAUSE_ZERO;
	if (assert_used == release_used)
		return FSQM_PAUSE_EQUAL;
	if (release_used > assert_used)
		return FSQM_PAUSE_REVERSED;
	if (assert_used >= pool)
		return FSQM_PAUSE_BEYOND;
	*thr_assert = pool - assert_used;
	*thr_release = pool - release_used;
	return FSQM_PAUSE_OK;
}

struct fsqm_pause_write {
	uint32_t reg;			/* FSQM_PAUSE_REG_* */
	uint32_t val;
};

/* the two writes in their order: on = the thresholds (release first), off = zeros (assert first) */
static inline void fsqm_pause_writes(const bool on, const uint32_t thr_assert, const uint32_t thr_release,
				     struct fsqm_pause_write w[2])
{
	if (on) {
		w[0].reg = FSQM_PAUSE_REG_RELEASE;
		w[0].val = thr_release;
		w[1].reg = FSQM_PAUSE_REG_ASSERT;
		w[1].val = thr_assert;
	} else {
		w[0].reg = FSQM_PAUSE_REG_ASSERT;
		w[0].val = 0;
		w[1].reg = FSQM_PAUSE_REG_RELEASE;
		w[1].val = 0;
	}
}

#endif /* _drv_onu_fsqm_pause_h */
