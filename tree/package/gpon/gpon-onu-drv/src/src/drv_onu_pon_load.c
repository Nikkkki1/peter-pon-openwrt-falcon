/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_abi751.h"		/* psm_fsm_state_get */
#include "drv_onu_pon_load.h"
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/ktime.h>
#include <linux/math64.h>
#include <linux/moduleparam.h>
#include <linux/preempt.h>
#include <linux/random.h>
#include <linux/seq_file.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>
#include <gpon_island.h>

#define PON_LOAD_US_FRAME_B		19440U		/* upstream bytes per 125-us frame (1.24416 Gbit/s) */
#define PON_LOAD_TICK_MIN_MS		110U		/* the tick: 110 + 0..30 ms, mean 125 ms (jittered) */
#define PON_LOAD_TICK_JITTER_MS		31U
#define PON_LOAD_US_SLEEP_MIN_US	250U		/* the window: two to three frames */
#define PON_LOAD_US_SLEEP_MAX_US	375U
#define PON_LOAD_US_WINDOW_MAX_NS	500000ULL	/* a window longer than four frames is not counted */
#define PON_LOAD_FRM_EMPTY		0xFFFF0000U	/* MIN 0xFFFF / MAX 0: no allocation since the reset */

#define PL_ROWS			64U		/* rows per slice: 64 x 8 = 512 Port-IDs */
#define PL_SLICES		8U		/* 8 slices cover the 512 rows */
#define PL_DWELL_US		4000U		/* a look's longest dwell: [4,000, 4,500] us (a window ranges over D + D / 8) */
#define PL_EXPOSURE_MAX_NS	25000000ULL	/* rows open (first write to last restore) beyond 25 ms: trip */
#define PL_GAP_MIN_NS		80000000ULL	/* a slice opens after 80 ms closed since the last close (or the run's start) */
#define PL_REJOIN_QUIET_NS	60000000000ULL	/* after any PLOAM state change seen outside a slice: 60 s before the next one */
#define PL_SIGN_N		64U		/* a sign window: the last 64 judged slices, one bit each */
#define PL_SIGN_HITS		58U		/* it trips when 58 of them went against the dwell (a fair coin does that with
						   probability 4.6e-12) */
#define PL_WIN_LATE_US		500U		/* a control or a dwell past its range by more than this (CPU0 woke the work
						   late): not judged — 5 ms for a full window */
#define PL_FSQM_MIN		4096U		/* free buffer segments below which no slice opens */
#define PL_FSQM_FALL_MIN	256U		/* a fall of free segments the sweep could cause beyond max(256, an eighth): trip */
/* THE INTAKE BUDGET. What a look lets in, ICTRLG holds in packet buffers until it discards it; the buffer
   wire allows a look a fall of max(256, an eighth of the free count at the open). A look's BUDGET is half of that
   (pl_budget: 256 at the 4,096-segment gate, ~1,150 on a pool of ~18,400), the other half the margin for
   what arrives after the poll that ends a look (a step's overshoot, the close's 64 restores). Two parts:
   - the BOUND: the dwell reads the counters after every step and ends as soon as the bracket's intake (pl_segs: 64-byte
     segments rounded up + one per frame, the wire's own measure) reaches the budget; a step is at most PL_POLL_US x the
     share of the budget still left (never under PL_POLL_MIN_US): the design rate is a budget per PL_POLL_US, 9 segments
     a microsecond on such a pool — more than the whole downstream;
   - the PLAN: each slice's dwell is chosen from the rate its looks saw (the last one's, or half the slice's previous
     plan rate, whichever is higher) to take in a third of the budget (PL_PLAN_MIN_US.. PL_DWELL_US), and its control is
     slept the same length — so the bound rarely ends a look, and a planned look's length does not depend on what that
     look sees: a look ended on what it saw is biased (the host model, a 256 budget: every look ended on it, no plan, read a
     Poisson neighbour +14 %; with a plan, one look in two ended on it read a micro-bursty one +37 %). */
#define PL_PLAN_MIN_US		100U
#define PL_POLL_US		128U
#define PL_POLL_MIN_US		25U		/* the shortest step */
#define PL_SETTLE_US		125U		/* after the last restore, one frame time for frames already let in to reach
						   REASSERR before the bracket's end is read (a busy wait: nothing else runs) */
#define PL_BRACKET_MAX_F	(1U << 22)	/* more frames / bytes than a 1-s bracket could see: a counter was reset */
#define PL_BRACKET_MAX_B	(1U << 29)

/* the downstream SIGNAL (family 1: before the Port-ID filter — frame sync, loss of signal, BIP-based fail / degrade): the
   sweep cannot cause it; it holds the sweep off and is counted, never latched */
#define PL_SIGNAL_BAD(d)	((((d) & GTC_DSSTAT_1_STATE_MASK) != GTC_DSSTAT_1_STATE_SYNC) || \
				 ((d) & (GTC_DSSTAT_1_DLOS | GTC_DSSTAT_1_SF | GTC_DSSTAT_1_SD)))
#define PL_DFIFO_BAD(d)		((d) & (GTC_DSSTAT_1_DFIFO_FULL | GTC_DSSTAT_1_DFIFO_OFL))	/* family 3 */
#define PL_ICTRLG_IRN_BAD	(ICTRLG_IRNCR_DMAWOOF | ICTRLG_IRNCR_DMAWTMO | ICTRLG_IRNCR_ACTCHAN | \
				 ICTRLG_IRNCR_REASSERR)	/* INVGPIX is the sweep's own, never a trip; DMAWOOM: the buffer wire */
#define PL_FSQM_IRN_BAD		(FSQM_IRNCR_ALLNIL | FSQM_IRNCR_FROVLO_A2X | FSQM_IRNCR_FRMEM | FSQM_IRNCR_ACCMEM)

/* the trip reasons (sweep_last_trip), in the words of the log line */
#define PL_TRIP_LINE		0x001U
/* 0x002 retired (the downstream signal is before the filter — it holds the sweep off, it never latches it) */
#define PL_TRIP_ICTRLG		0x004U
#define PL_TRIP_FSQM		0x008U
#define PL_TRIP_RXERR		0x010U
/* 0x020 retired (the threshold-alert wire, removed); unused so every other bit keeps its value */
#define PL_TRIP_OWN		0x040U
#define PL_TRIP_OVERRUN		0x080U
#define PL_TRIP_RXPID		0x100U		/* a wait for the Port-ID RAM timed out */
#define PL_TRIP_IRQCTX		0x200U
#define PL_TRIP_READBACK	0x400U		/* a restored row read back different (split from 0x100) */

/* the CLAUSE that fired, finer than the trip bits (sweep_trip_clauses); a COUNT clause keeps the number it judged before /
   after and its limit, a BIT clause the bits that rose (sweep_trip_before / _after / _limit / _bits: the first of each) */
#define PL_C_LINE_STATE		0x00001U	/* count: the PLOAM state at the close (before O5, limit O5) */
#define PL_C_LINE_FSM		0x00002U	/* count: PLOAM state changes between the open and the close */
#define PL_C_ERR_DFIFO		0x00004U	/* sign: downstream data FIFO full / overflow (judged / against, limit 58) */
#define PL_C_ERR_ICTRLG		0x00008U	/* sign: ICTRLG fault bits */
#define PL_C_ERR_DMAW		0x00010U	/* sign: DMAWERR */
#define PL_C_FSQM_LOW		0x00020U	/* count: free segments (limit 2,048), the sweep's share could explain it */
#define PL_C_FSQM_FALL		0x00040U	/* count: free segments (limit the fall allowed), the sweep's share alone past it */
#define PL_C_FSQM_IRN		0x00080U	/* bits: FSQM error bits (and ICTRLG's DMAWOOM) that rose, the sweep could explain */
#define PL_C_ERR_HEC		0x00100U	/* sign: GEM frames dropped for header errors / an unsupported PTI (HERR_2) */
/* 0x00200 retired (FEC uncorrectable is before the filter — family 1, never a trip) */
#define PL_C_ERR_FCS		0x00400U	/* sign: ICTRLG FCS errors */
#define PL_C_ERR_OMCI		0x00800U	/* sign: bad OMCI */
#define PL_C_OWN		0x01000U	/* sign: our own traffic */
#define PL_C_OVERRUN		0x02000U	/* count: rows open, ns (limit 25 ms) */
#define PL_C_RXPID		0x04000U	/* count: RAM wait timeouts since load */
#define PL_C_IRQCTX		0x08000U	/* a Port-ID write from interrupt context while rows were open */
#define PL_C_READBACK		0x10000U	/* count: read-back mismatches since load */
#define PL_C_BITS		PL_C_FSQM_IRN

/* family 3 — AFTER the filter: errors a line makes by itself and harm the sweep could do look alike, so each is judged by a
   sign window against the control: did it move in the dwell and not in the control, or the other way round */
enum { PL_ERR_HEC, PL_ERR_FCS, PL_ERR_OMCI, PL_ERR_DMAW, PL_ERR_ICTRLG, PL_ERR_DFIFO, PL_ERR_N };
static const uint32_t pl_err_clause[PL_ERR_N] = {
	PL_C_ERR_HEC, PL_C_ERR_FCS, PL_C_ERR_OMCI, PL_C_ERR_DMAW, PL_C_ERR_ICTRLG, PL_C_ERR_DFIFO
};
static const char *const pl_err_name[PL_ERR_N] = { "hec", "fcs", "omci", "dmaw", "ictrlg", "dfifo" };	/* the view */
static const uint32_t pl_err_trip[PL_ERR_N] = {	/* the DFIFO feeds the GEM receiver: its trip says so */
	PL_TRIP_RXERR, PL_TRIP_RXERR, PL_TRIP_RXERR, PL_TRIP_ICTRLG, PL_TRIP_ICTRLG, PL_TRIP_ICTRLG
};
static const char *const pl_trip_why[] = {
	"the line left its working state", NULL, "the GEM receiver reported a fault",
	"packet buffers ran low", "receive errors appeared", NULL,
	"this module's own traffic fell", "the filter stayed open too long", "the Port-ID filter did not respond",
	"the Port-ID filter was changed from an interrupt", "a restored Port-ID row read back wrong",
};

enum { SL_IDLE, SL_OPENING, SL_DWELL, SL_CLOSING };
enum { PL_CLOSE_DONE, PL_CLOSE_ABORT, PL_CLOSE_TRIP };
enum { PL_MODE_OFF, PL_MODE_ON, PL_MODE_ONCE, PL_MODE_SLICE };

struct onu_pon_load_bias onu_pon_load_bias, onu_pon_load_open_snap;
bool onu_pon_load_rows_open;

/* the counters a slice is judged by: GTC frames and payload bytes, REASSERR, own GPIX bytes and their set, the time */
struct pl_cnt {
	uint32_t f, b, r, gen;
	uint64_t ib;
	u64 ns;
};

/* one slice's own-traffic evidence: what our GEM ports got in the dwell and in its control, and how long each ran; the
   wire's window after it (judged slices in it, of which the dwell had less) */
struct pl_own_ev {
	uint64_t dwell_b, ctrl_b;
	u64 dwell_ns, ctrl_ns;
	uint32_t win_n, win_short;
};

/* a sign window (for the own-traffic wire and for family 3): the last PL_SIGN_N judged slices, newest in bit 0
   (1 = it went against the dwell), how many there are, and the slices judged / against since load */
struct pl_sign {
	uint64_t win;
	uint32_t n;
	uint64_t judged, hits;
};

/* family 3's counters, read around the control and around the dwell (the same reads, the same sleep) */
struct pl_err {
	uint32_t herr2, fcs, badomci, dmaw, irn, dsstat;
};

/* a trip's evidence (the view): the clauses that fired, the first count clause's numbers, the first bit clause's bits, and
   what the last slice let in from other homes over its bracket (first write to last restore) */
struct pl_trip_ev {
	uint32_t clauses, bits, frames, bytes;
	uint64_t before, after, limit;
};

/* the line's health, before and after a slice */
struct pl_health {
	uint32_t dsstat, irn, dmaw, herr2, fuerr, fcs, badomci, ofsc, fsqm_irn;
};

static struct {
	/* the PSM period's envelope, folded across the windows; STATIC initialiser: take() may run before init */
	uint16_t frm_min;
	uint16_t frm_max;
	uint32_t frm_gen;		/* PSM periods closed (take() calls) */
	/* the view's cumulative counters */
	uint64_t frm_resets;		/* range resets issued: the PSM's (take) + the windows' */
	uint64_t us_samples;
	uint64_t us_extent_pm_sum;
	uint64_t us_window_ns_sum;
	uint64_t us_skipped;
	uint64_t us_empty;		/* counted windows with no allocation at all (extent 0) */
	/* the last counters the view read in wrap mode */
	uint32_t ds_rx_frames;
	uint32_t ds_rx_bytes;
	bool live;
} pl = { .frm_min = 0xFFFFU };

static struct {
	uint8_t state;			/* SL_*: changed only with interrupts off */
	uint8_t mode;			/* PL_MODE_* (sweep_mode) */
	bool latched;			/* a tripwire switched it off: only `reset` clears it */
	uint32_t trips, last_trip;
	uint64_t sweeps, slices, aborts, deferred;
	uint64_t budget_ends;		/* looks ended on the intake budget */
	uint32_t intake_max;		/* the most any closed bracket took in since load, in pl_segs */
	uint32_t plan_rate[PL_SLICES];	/* each slice's plan rate, pl_segs a millisecond (0: none — a full dwell; kept across
					   restarts: a hint, the bound does not need it) */
	uint64_t foreign_bps_sum, closed_bytes, closed_ns;	/* over the FIGURES (`sweeps` counts them) */
	/* the run in progress: `run` false = start a new closed interval before the next slice */
	bool run;
	struct pl_cnt ref;		/* the closed interval's start: the last close, or the run's start */
	uint8_t next_slice, seen_mask;	/* the slices with a figure in this run */
	uint64_t slice_bps[PL_SLICES];	/* each slice's latest foreign rate — never printed: only their sum leaves */
	uint64_t cur_closed_bytes, cur_closed_ns;	/* closed intervals since the last figure */
	/* the line (family 2): PLOAM state changes at the slice's open (a change before its close latches), the last count
	   seen outside a slice and the end of the quiet that follows one, the changes counted and the ticks held */
	uint32_t open_fsm_n, fsm_seen;
	u64 quiet_until_ns;
	uint64_t line_changes, hold_rejoin;
	/* family 1 (before the filter): ticks a due slice was held for a bad signal; slices whose figure was dropped because
	   the signal went bad or FEC-uncorrectable blocks came during them */
	uint64_t hold_signal, drop_signal, drop_fec;
	uint32_t pending_trip;
	/* the own-traffic wire: the control taken for the next slice (rows closed; valid only for the work run that took it),
	   its sign window (1 = the dwell had less of our traffic than its control), the slices not judged, and the evidence of
	   the last slice and of the one that tripped (the view) */
	bool ctl_ok;
	uint32_t ctl_gen, ctl_dwell_us, ctl_budget;	/* ... the dwell it planned (the slice sleeps it) and the budget */
	uint64_t ctl_b;
	u64 ctl_ns;
	struct pl_sign own;
	uint64_t own_not_judged;
	struct pl_own_ev own_last, own_trip;
	/* family 3: what moved in the control (bit per PL_ERR_*), and per clause the sign window and the slices whose control /
	   dwell it moved in since load */
	uint32_t ctl_err;
	struct pl_sign err[PL_ERR_N];
	uint64_t err_ctrl[PL_ERR_N], err_dwell[PL_ERR_N];
	/* the open slice */
	uint32_t row_lo, n_rows;
	uint32_t saved[PL_ROWS], open_bits[PL_ROWS];
	bool budget_gone;		/* a wait for the RAM timed out in this slice */
	uint32_t io_trip;
	/* the Port-ID RAM, every slice since load (the view): row accesses whose flag was not there at the first look after
	   their select / re-select, waits that timed out while opening / while restoring, restored rows that read back
	   different */
	uint64_t rx_slow, rx_timeout_open, rx_timeout_restore, rx_mismatch;
	struct pl_cnt b0;		/* the bracket's start: before the first row was written */
	uint32_t br_frames, br_bytes;	/* what the last close committed: other homes' frames and bytes over its bracket */
	/* the buffer wire: slices whose buffers fell, ran low or raised an error bit beyond what the sweep let in could
	   explain (not a trip); the clauses being judged (the work's own context) and the last trip's evidence */
	uint64_t fsqm_not_ours;
	struct pl_trip_ev ev, trip_ev;
} sw;

static struct hrtimer pon_load_timer;
static void pon_load_work_fn(struct work_struct *w);
static DECLARE_WORK(pon_load_work, pon_load_work_fn);

/* =============================== upstream: the short windows =============================== */

static void pon_load_fold(const uint32_t w)
{
	const uint16_t smin = (uint16_t)(w >> 16), smax = (uint16_t)w;

	if (smin > smax || smax >= PON_LOAD_US_FRAME_B)
		return;		/* 0xFFFF0000 (no map) or not a range */
	if (smin < pl.frm_min)
		pl.frm_min = smin;
	if (smax > pl.frm_max)
		pl.frm_max = smax;
}

uint32_t onu_pon_load_take_frm_period(const uint32_t hw_word)
{
	uint32_t out = hw_word;

	pon_load_fold(hw_word);
	if (pl.frm_min <= pl.frm_max)	/* something valid was folded (the reset values are MIN 0xFFFF > MAX 0) */
		out = ((uint32_t)pl.frm_min << 16) | pl.frm_max;
	pl.frm_min = 0xFFFFU;
	pl.frm_max = 0U;
	pl.frm_gen++;
	pl.frm_resets++;
	return out;
}

/* PLOAM O5 and the PSM FSM idle or active (no power saving) */
static bool pon_load_us_allowed(void)
{
	uint32_t psm[2] = { 0, 0 };

	if (READ_ONCE(onu_control[0].ploam_ctx.curr_state) != PLOAM_STATE_O5)
		return false;
	(void)psm_fsm_state_get(NULL, psm);
	return psm[0] <= 1U;
}

/* one window; returns true when CPU0 woke the work late (the window ran longer than four frames) */
static bool pon_load_us_sample(void)
{
	const uint32_t gen0 = pl.frm_gen;
	uint32_t w, smin, smax, pm;
	u64 t0, t1;

	pon_load_fold(gtc_r32(upstr_gtc_frm_range));	/* the period's maps since the last reset */
	gtc_w32_mask(0, GTC_BWMT_CTRL_RST_MIN | GTC_BWMT_CTRL_RST_MAX, upstr_gtc_bwmt_ctrl);	/* gtc_frm_reset's write */
	t0 = ktime_get_ns();
	pl.frm_resets++;

	usleep_range(PON_LOAD_US_SLEEP_MIN_US, PON_LOAD_US_SLEEP_MAX_US);

	t1 = ktime_get_ns();
	w = gtc_r32(upstr_gtc_frm_range);
	pon_load_fold(w);		/* the window's maps belong to the period whatever happens to the sample */
	if (t1 - t0 > PON_LOAD_US_WINDOW_MAX_NS) {
		pl.us_skipped++;	/* CPU0 woke us late */
		return true;
	}
	if (pl.frm_gen != gen0 || !READ_ONCE(pl.live) || !pon_load_us_allowed()) {
		pl.us_skipped++;	/* the PSM reset fell inside, or the line left O5 / ACTIVE */
		return false;
	}
	smin = w >> 16;
	smax = w & 0xFFFFU;
	if (w == PON_LOAD_FRM_EMPTY) {
		pm = 0;			/* no allocation to anyone in the window */
		pl.us_empty++;
	} else if (smin > smax || smax >= PON_LOAD_US_FRAME_B) {
		pl.us_skipped++;	/* not a range */
		return false;
	} else {
		pm = ((smax + 1U) * 1000U) / PON_LOAD_US_FRAME_B;	/* 19,440 x 1000 < 2^32 */
	}
	pl.us_samples++;
	pl.us_extent_pm_sum += pm;
	pl.us_window_ns_sum += t1 - t0;
	return false;
}

/* =============================== the sweep: rows of the Port-ID filter =============================== */

/* the row value with the nibbles the slice opened (open_bits) cleared where they still hold the slice's value (VALID only) */
static uint32_t pl_merge(const uint32_t cur, const uint32_t open_bits)
{
	uint32_t out = cur, j;

	for (j = 0; j < 8U; j++)
		if ((open_bits >> (4U * j)) & 0x8U && ((cur >> (4U * j)) & 0xFU) == 0x8U)
			out &= ~(0xFU << (4U * j));
	return out;
}

/* a wait for the Port-ID RAM timed out: no more waits in this slice, a trip, counted where it happened */
static void pl_timeout(uint64_t *where)
{
	sw.budget_gone = true;
	sw.io_trip |= PL_TRIP_RXPID;
	(*where)++;
}

/* interrupts off: one access, self-contained — the read (select, wait for its flag, RD), or the write (WR, strobe, re-select,
   wait, *rb = RD); false = its wait timed out. A slice whose wait timed out makes no further access but blind writes. */
static bool pl_access(const int r, uint64_t *where)
{
	if (r < 0) {
		pl_timeout(where);
		return false;
	}
	if (r > 0)
		sw.rx_slow++;
	return true;
}

static bool pl_row_read(const uint32_t g, uint32_t *val, uint64_t *where)
{
	return pl_access(gtc_rxpid_row_get(g, val), where);
}

static bool pl_row_write(const uint32_t g, const uint32_t val, uint32_t *rb, uint64_t *where)
{
	return pl_access(gtc_rxpid_row_set(g, val, rb), where);
}

/* interrupts off: read row k, open its unused foreign entries (VALID only), keep the snapshot; nothing is written to a row
   that could not be read; a row whose write's wait timed out is restored blind from the snapshot */
static void pl_row_open(const uint32_t k)
{
	const uint32_t g = sw.row_lo + k;
	uint32_t cur, bits = 0, j, rb;

	if (!pl_row_read(g, &cur, &sw.rx_timeout_open))
		return;
	for (j = 0; j < 8U; j++) {
		const uint32_t pid = g * 8U + j;

		if (pid == 0U || ((cur >> (4U * j)) & 0xFU) != 0U || ictrlg_gem_port_is_valid(pid))
			continue;	/* Port-ID 0, an entry in use here, or a GEM port of ours */
		bits |= 0x8U << (4U * j);
	}
	sw.saved[k] = cur;
	sw.open_bits[k] = bits;
	sw.n_rows = k + 1U;
	if (bits != 0U)
		(void)pl_row_write(g, cur | bits, &rb, &sw.rx_timeout_open);
}

/* restore row k, in one interrupt-off section: clear only what the slice opened and still holds; the write's re-select is
   the read-back, and a row that did not take it is written once more (a trip). The RAM not answering (a wait in this
   slice timed out): the snapshot, blind. */
static void pl_row_restore(const uint32_t k)
{
	const uint32_t g = sw.row_lo + k;
	unsigned long fl;
	uint32_t cur, want, rb;

	local_irq_save(fl);
	if (sw.budget_gone || !pl_row_read(g, &cur, &sw.rx_timeout_restore)) {
		(void)gtc_rxpid_row_set(g, sw.saved[k], NULL);
		local_irq_restore(fl);
		return;
	}
	want = pl_merge(cur, sw.open_bits[k]);
	if (want != cur && pl_row_write(g, want, &rb, &sw.rx_timeout_restore) && rb != want) {
		sw.io_trip |= PL_TRIP_READBACK;
		sw.rx_mismatch++;
		(void)pl_row_write(g, want, &rb, &sw.rx_timeout_restore);
	}
	local_irq_restore(fl);
}

static void pl_cnt_read(struct pl_cnt *c)
{
	c->f = gtc_r32(downstr_gem_rxfcnt);
	c->b = gtc_r32(downstr_gem_rxbcnt);
	c->r = ictrlg_r32(reasserr);
	ictrlg_ds_rx_bytes_get(&c->ib, NULL, &c->gen);
	c->ns = ktime_get_ns();
}

static void pl_health_read(struct pl_health *h)
{
	h->dsstat = gtc_r32(downstr_gtc_dsstat_1);
	h->herr2 = gtc_r32(downstr_gem_herr_2);
	h->fuerr = gtc_r32(downstr_gtc_fuerrcnt);
	h->irn = ictrlg_r32(irnicr);
	h->dmaw = ictrlg_r32(dmawerr);
	h->fcs = ictrlg_r32(fcserr);
	h->badomci = ictrlg_r32(badomci);
	h->ofsc = (fsqm_r32(ofsc) & FSQM_OFSC_FSC_MASK) >> FSQM_OFSC_FSC_OFFSET;
	h->fsqm_irn = fsqm_r32(irnicr);
}

/* What the counters took in from other homes between two reads: frames (REASSERR, never more than GEM_RXFCNT moved; none
   when a counter went back — a reset nobody hooked) and bytes (GEM_RXBCNT minus what ICTRLG delivered to our GEM ports;
   all of it when our GPIX set moved: nothing tells ours from theirs). The close commits it; the dwell's poll budgets it. */
static void pl_foreign(const struct pl_cnt *a, const struct pl_cnt *e, uint32_t *frames, uint32_t *bytes)
{
	const uint32_t df = e->f - a->f, db = e->b - a->b;
	const uint64_t dib = e->ib - a->ib;
	uint32_t dr = e->r - a->r;

	if (df > PL_BRACKET_MAX_F || dr > PL_BRACKET_MAX_F)
		dr = 0;
	else if (dr > df)
		dr = df;
	*frames = dr;
	if (db > PL_BRACKET_MAX_B)
		*bytes = 0;
	else if (e->gen != a->gen)
		*bytes = db;
	else
		*bytes = (uint64_t)db > dib ? db - (uint32_t)dib : 0U;
}

/* the buffer wire's measure of an intake: a frame ICTRLG discards holds at most ceil(bytes / 64) of the 64-byte segments
   (ONU_GPE_BUFFER_SEGMENT_SIZE) until it is dropped, so a bracket's frames and bytes hold at most bytes / 64 rounded up +
   frames */
static uint32_t pl_segs(const uint32_t frames, const uint32_t bytes)
{
	return (bytes + ONU_GPE_BUFFER_SEGMENT_SIZE - 1U) / ONU_GPE_BUFFER_SEGMENT_SIZE + frames;
}

/* Close the open slice (any context): restore every row it touched, commit what the counters took in from other homes over
   the whole bracket (first write to last restore), bounded by what each counter moved; the closed interval restarts. */
static void pl_close(const int why)
{
	struct pl_cnt e;
	unsigned long fl;
	uint32_t k, dr, fb, seg;

	local_irq_save(fl);
	if (sw.state != SL_OPENING && sw.state != SL_DWELL) {
		local_irq_restore(fl);
		return;		/* nothing open, or a close is already running underneath us */
	}
	sw.state = SL_CLOSING;
	local_irq_restore(fl);

	for (k = 0; k < sw.n_rows; k++)
		if (sw.open_bits[k] != 0U)
			pl_row_restore(k);
	udelay(PL_SETTLE_US);	/* ICTRLG counts a frame after the GTC did: let the last ones arrive inside the bracket */

	pl_cnt_read(&e);
	pl_foreign(&sw.b0, &e, &dr, &fb);
	seg = pl_segs(dr, fb);

	local_irq_save(fl);
	if (seg > sw.intake_max)
		sw.intake_max = seg;
	onu_pon_load_bias.frames += dr;
	onu_pon_load_bias.reasserr += dr;
	onu_pon_load_bias.bytes += fb;
	sw.br_frames = dr;
	sw.br_bytes = fb;
	sw.ref = e;
	sw.state = SL_IDLE;
	WRITE_ONCE(onu_pon_load_rows_open, false);
	local_irq_restore(fl);
	if (why == PL_CLOSE_ABORT) {
		sw.aborts++;
		sw.pending_trip |= sw.io_trip;	/* a restore the RAM did not take: nobody else will look */
	}
}

/* a new closed interval before the next slice; the run's slices are dropped — no figure until all eight are seen again (the
   sign windows are not: their slices stay valid evidence) */
static void pl_restart(void)
{
	sw.run = false;
	sw.seen_mask = 0;
	sw.next_slice = 0;
	memset(sw.slice_bps, 0, sizeof(sw.slice_bps));
	sw.cur_closed_bytes = sw.cur_closed_ns = 0;
}

/* a clause fired: its numbers go into the evidence the trip publishes — the first count clause's and the first bit
   clause's (the clause mask says which) */
static void pl_count_clause(const uint32_t c, const uint64_t before, const uint64_t after, const uint64_t limit)
{
	if (!(sw.ev.clauses & ~(PL_C_BITS | PL_C_IRQCTX))) {
		sw.ev.before = before;
		sw.ev.after = after;
		sw.ev.limit = limit;
	}
	sw.ev.clauses |= c;
}

static void pl_bit_clause(const uint32_t c, const uint32_t bits)
{
	if (!(sw.ev.clauses & PL_C_BITS))
		sw.ev.bits = bits;
	sw.ev.clauses |= c;
}

static void pl_trip(const uint32_t bits)
{
	char why[256];
	uint32_t i;

	pl_close(PL_CLOSE_TRIP);
	if (bits & PL_TRIP_RXPID)
		pl_count_clause(PL_C_RXPID, 0, sw.rx_timeout_open + sw.rx_timeout_restore, 0);
	if (bits & PL_TRIP_IRQCTX)
		sw.ev.clauses |= PL_C_IRQCTX;
	if (bits & PL_TRIP_READBACK)
		pl_count_clause(PL_C_READBACK, 0, sw.rx_mismatch, 0);
	sw.ev.frames = sw.br_frames;
	sw.ev.bytes = sw.br_bytes;
	sw.trip_ev = sw.ev;
	memset(&sw.ev, 0, sizeof(sw.ev));
	sw.trips++;
	sw.last_trip = bits;
	sw.latched = true;
	sw.mode = PL_MODE_OFF;
	pl_restart();
	why[0] = '\0';
	for (i = 0; i < ARRAY_SIZE(pl_trip_why); i++) {
		if (!(bits & (1U << i)) || pl_trip_why[i] == NULL)
			continue;
		if (why[0] != '\0')
			strlcat(why, ", ", sizeof(why));
		strlcat(why, pl_trip_why[i], sizeof(why));
	}
	ONU_DEBUG_ERR("shared-fibre sweep switched itself off: %s", why);
}

/* Family 2, the line wire (0x001), at the close: PLOAM out of O5, or its state machine moved between the slice's open and
   its close — the rows were open then, so the sweep is a suspect. A change at any other time is pl_tick's: counted, and a
   quiet period before the next slice. */
static uint32_t pl_line_judge(void)
{
	const uint32_t st = READ_ONCE(onu_control[0].ploam_ctx.curr_state), n = READ_ONCE(onu_lofev.fsm_n);
	uint32_t trip = 0;

	if (st != PLOAM_STATE_O5) {
		pl_count_clause(PL_C_LINE_STATE, PLOAM_STATE_O5, st, PLOAM_STATE_O5);
		trip = PL_TRIP_LINE;
	}
	if (n != sw.open_fsm_n) {
		pl_count_clause(PL_C_LINE_FSM, sw.open_fsm_n, n, 0);
		trip = PL_TRIP_LINE;
	}
	return trip;
}

static uint32_t pl_fsqm_judge(const struct pl_health *h0, const struct pl_health *h1, bool *skip)
{
	const uint32_t cap = pl_segs(sw.br_frames, sw.br_bytes);
	const uint32_t fall = h0->ofsc > h1->ofsc ? h0->ofsc - h1->ofsc : 0U;
	const uint32_t share = min(fall, cap), lim = max(PL_FSQM_FALL_MIN, h0->ofsc / 8U);
	const uint32_t rose = ((h1->fsqm_irn & ~h0->fsqm_irn) & PL_FSQM_IRN_BAD) |
			      ((h1->irn & ~h0->irn) & ICTRLG_IRNCR_DMAWOOM);	/* distinct bits: FSQM's and ICTRLG's */
	const uint32_t nil = FSQM_IRNCR_ALLNIL | ICTRLG_IRNCR_DMAWOOM;
	const uint32_t rose_ours = ((rose & nil) && cap >= h0->ofsc ? rose & nil : 0U) |
				   (sw.br_frames > 0U ? rose & ~nil : 0U);
	uint32_t trip = 0;
	bool other = false;

	*skip = false;
	if (h1->ofsc < PL_FSQM_MIN / 2U) {
		if (h1->ofsc + share >= PL_FSQM_MIN / 2U) {
			pl_count_clause(PL_C_FSQM_LOW, h0->ofsc, h1->ofsc, PL_FSQM_MIN / 2U);
			trip = PL_TRIP_FSQM;
		} else {
			other = true;
		}
	}
	if (fall > lim) {
		if (share > lim) {
			pl_count_clause(PL_C_FSQM_FALL, h0->ofsc, h1->ofsc, lim);
			trip = PL_TRIP_FSQM;
		} else {
			other = true;
		}
	}
	if (rose != 0U) {
		if (rose_ours != 0U) {
			pl_bit_clause(PL_C_FSQM_IRN, rose);
			trip = PL_TRIP_FSQM;
		} else {
			other = true;
			*skip = true;
		}
	}
	if (other && trip == 0U)
		sw.fsqm_not_ours++;
	return trip;
}

/* the counters can be read: a GEM receiver, FSQM, and the GTC counters in wrap mode (in saturation mode a read would clear
   them under the PM path) */
static bool pl_counters_readable(void)
{
	return ictrlg != NULL && fsqm != NULL && ictrlg_is_enabled() &&
	       !(gtc_r32(downstr_gtc_dscon_1) & GTC_DSCON_1_CM);
}

/* one judged slice into a sign window; true when PL_SIGN_HITS of the last PL_SIGN_N went against the dwell */
static bool pl_sign_add(struct pl_sign *g, const bool against)
{
	g->judged++;
	g->win <<= 1;
	if (against) {
		g->win |= 1U;
		g->hits++;
	}
	if (g->n < PL_SIGN_N)
		g->n++;
	return hweight64(g->win) >= PL_SIGN_HITS;
}

/* family 3's counters: GEM frames dropped for header errors (HERR_2), FCS errors, bad OMCI, DMA write errors, the ICTRLG
   fault bits, DSSTAT_1 (its data-FIFO flags) */
static void pl_err_read(struct pl_err *e)
{
	e->herr2 = gtc_r32(downstr_gem_herr_2);
	e->fcs = ictrlg_r32(fcserr);
	e->badomci = ictrlg_r32(badomci);
	e->dmaw = ictrlg_r32(dmawerr);
	e->irn = ictrlg_r32(irnicr);
	e->dsstat = gtc_r32(downstr_gtc_dsstat_1);
}

/* which family-3 clauses moved between two reads (a bit per PL_ERR_*): a counter that changed, a fault bit that rose, the
   data FIFO full or overflowing at the window's end */
static uint32_t pl_err_moved(const struct pl_err *a, const struct pl_err *b)
{
	return (a->herr2 != b->herr2 ? 1U << PL_ERR_HEC : 0U) | (a->fcs != b->fcs ? 1U << PL_ERR_FCS : 0U) |
	       (a->badomci != b->badomci ? 1U << PL_ERR_OMCI : 0U) | (a->dmaw != b->dmaw ? 1U << PL_ERR_DMAW : 0U) |
	       (((b->irn & ~a->irn) & PL_ICTRLG_IRN_BAD) ? 1U << PL_ERR_ICTRLG : 0U) |
	       (PL_DFIFO_BAD(b->dsstat) ? 1U << PL_ERR_DFIFO : 0U);
}

/* Family 3's verdicts: per clause, its dwell against its control — judged when it moved in exactly one of the two (a
   line's own errors come in either, a fair coin; harm comes in the dwell); a trip when PL_SIGN_HITS of the last PL_SIGN_N
   judged slices had it in the dwell. Returns the trip bits. */
static uint32_t pl_err_judge(const uint32_t dwell)
{
	uint32_t i, trip = 0;

	for (i = 0; i < PL_ERR_N; i++) {
		const bool c = (sw.ctl_err >> i) & 1U, d = (dwell >> i) & 1U;
		struct pl_sign *g = &sw.err[i];

		sw.err_ctrl[i] += c ? 1U : 0U;
		sw.err_dwell[i] += d ? 1U : 0U;
		if (c == d || !pl_sign_add(g, d))
			continue;
		pl_count_clause(pl_err_clause[i], g->n, hweight64(g->win), PL_SIGN_HITS);
		trip |= pl_err_trip[i];
	}
	return trip;
}

/* half the fall the buffer wire allows a look that opens with free_segs segments free: its intake budget */
static uint32_t pl_budget(const uint32_t free_segs)
{
	return max(PL_FSQM_FALL_MIN, free_segs / 8U) / 2U;
}

static bool pl_window(const u64 t0, const uint32_t d_us, const bool poll, const uint32_t budget, uint32_t taken)
{
	const u64 end_min = t0 + d_us * 1000ULL, end_max = end_min + (d_us / 8U) * 1000ULL;
	struct pl_cnt p;
	uint32_t f, b;

	for (;;) {
		const u64 now = ktime_get_ns();
		const uint32_t step = max(PL_POLL_US * (budget - min(taken, budget)) / budget, PL_POLL_MIN_US);
		uint32_t to_max;

		if (now >= end_max)
			return false;		/* woke late: the window is over */
		to_max = (uint32_t)(end_max - now) / 1000U;	/* < 4,500 us: no 64-bit division */
		if (to_max <= step) {
			usleep_range(now < end_min ? (uint32_t)(end_min - now) / 1000U : 0U, to_max);
			return false;
		}
		usleep_range(step, step + step / 8U);
		if (!poll)
			continue;
		if (READ_ONCE(sw.state) != SL_DWELL)
			return false;		/* closed while we slept */
		pl_cnt_read(&p);
		pl_foreign(&sw.b0, &p, &f, &b);
		taken = pl_segs(f, b);
		if (taken >= budget)
			return true;
	}
}

/* a control or a dwell that ran past its range by more than PL_WIN_LATE_US (CPU0 woke the work late): not judged */
static bool pl_win_late(const u64 ns)
{
	return ns > (sw.ctl_dwell_us + sw.ctl_dwell_us / 8U + PL_WIN_LATE_US) * 1000ULL;
}

/* The own-traffic wire's CONTROL for the slice this work run may open: our GEM ports' bytes over one window of the slice's
   planned dwell, slept as the dwell is (pl_window), every row closed, just before the opening. Taken only when a slice is
   due; pl_tick opens none without it. The PLAN: the dwell that takes in a third of the budget the free count allows
   now, at the slice's plan rate. */
static void pl_own_control(void)
{
	struct pl_err e0, e1;
	uint64_t b1;
	uint32_t g1, rate;
	u64 t0;

	sw.ctl_ok = false;
	if (sw.mode == PL_MODE_OFF || sw.latched || !sw.run || ktime_get_ns() - sw.ref.ns < PL_GAP_MIN_NS ||
	    !pl_counters_readable())
		return;
	sw.ctl_budget = pl_budget((fsqm_r32(ofsc) & FSQM_OFSC_FSC_MASK) >> FSQM_OFSC_FSC_OFFSET);
	rate = sw.plan_rate[sw.next_slice];
	sw.ctl_dwell_us = rate == 0U ? PL_DWELL_US :
			  min(max(sw.ctl_budget / 3U * 1000U / rate, PL_PLAN_MIN_US), PL_DWELL_US);
	pl_err_read(&e0);
	ictrlg_ds_rx_bytes_get(&sw.ctl_b, NULL, &sw.ctl_gen);
	t0 = ktime_get_ns();
	(void)pl_window(t0, sw.ctl_dwell_us, false, sw.ctl_budget, 0U);
	ictrlg_ds_rx_bytes_get(&b1, NULL, &g1);
	sw.ctl_ns = ktime_get_ns() - t0;
	pl_err_read(&e1);
	sw.ctl_b = b1 - sw.ctl_b;
	sw.ctl_err = pl_err_moved(&e0, &e1);
	sw.ctl_ok = g1 == sw.ctl_gen;
}

/* One slice's own-traffic verdict: did our GEM ports get fewer bytes in the dwell (rows open) than in its control (rows
   closed, the same sleep)? With no harm the two windows are exchangeable, so a judged slice is a fair coin whatever the
   traffic's shape: bursty traffic makes single slices noisy, never one-sided. Not judged: equal bytes (mostly none of
   ours in either), a window that ran long, our GPIX set moving, a dwell the intake budget ended (shorter than its
   control by the budget, not by chance). True = trip: PL_SIGN_HITS of the last PL_SIGN_N judged slices were short. */
static bool pl_own_pair(const uint64_t dwell_b, const u64 dwell_ns, const bool comparable)
{
	struct pl_own_ev *e = &sw.own_last;
	bool trip = false;

	e->dwell_b = dwell_b;
	e->dwell_ns = dwell_ns;
	e->ctrl_b = sw.ctl_b;
	e->ctrl_ns = sw.ctl_ns;
	if (!comparable || dwell_b == sw.ctl_b || pl_win_late(dwell_ns) || pl_win_late(sw.ctl_ns))
		sw.own_not_judged++;
	else
		trip = pl_sign_add(&sw.own, dwell_b < sw.ctl_b);
	e->win_n = sw.own.n;
	e->win_short = (uint32_t)hweight64(sw.own.win);
	return trip;
}

/* one slice: open, dwell, close, judge; the work's own context */
static void pl_slice(void)
{
	struct pl_health h0, h1;
	struct pl_cnt d0, d1;
	struct pl_err e0, e1;
	const uint32_t s = sw.next_slice;
	uint32_t k, trip, gap_f, gap_b, of, ob;
	unsigned long fl;
	u64 gap_ns, dwell_ns, rate;
	bool skip, pre, budget, fig = false;

	memset(&sw.ev, 0, sizeof(sw.ev));
	pl_health_read(&h0);
	sw.open_fsm_n = READ_ONCE(onu_lofev.fsm_n);
	pl_cnt_read(&sw.b0);
	gap_f = sw.b0.f - sw.ref.f;	/* the closed interval just ended: our traffic only */
	gap_b = sw.b0.b - sw.ref.b;
	gap_ns = sw.b0.ns - sw.ref.ns;

	sw.row_lo = s * PL_ROWS;
	sw.n_rows = 0;
	sw.budget_gone = false;
	sw.io_trip = 0;
	local_irq_save(fl);
	/* what a reader of the compensated counters is answered until the close: the counters before any row opens */
	WRITE_ONCE(onu_pon_load_open_snap.frames, sw.b0.f);
	WRITE_ONCE(onu_pon_load_open_snap.bytes, sw.b0.b);
	WRITE_ONCE(onu_pon_load_open_snap.reasserr, sw.b0.r);
	sw.state = SL_OPENING;
	WRITE_ONCE(onu_pon_load_rows_open, true);
	local_irq_restore(fl);
	for (k = 0; k < PL_ROWS && !sw.budget_gone; k++) {
		local_irq_save(fl);
		if (sw.state != SL_OPENING) {
			local_irq_restore(fl);
			break;	/* closed under us (a Port-ID write in interrupt context) */
		}
		pl_row_open(k);
		local_irq_restore(fl);
	}
	if (sw.io_trip != 0U) {
		pl_trip(sw.io_trip);
		return;
	}
	pl_err_read(&e0);	/* family 3's dwell window: the control's reads, the control's sleep, rows open */
	pl_cnt_read(&d0);
	local_irq_save(fl);
	if (sw.state != SL_OPENING) {
		local_irq_restore(fl);
		return;
	}
	sw.state = SL_DWELL;
	local_irq_restore(fl);

	pl_foreign(&sw.b0, &d0, &of, &ob);	/* what the opening already let in sizes the first step */
	budget = pl_window(d0.ns, sw.ctl_dwell_us, true, min(sw.ctl_budget, pl_budget(h0.ofsc)), pl_segs(of, ob));

	if (READ_ONCE(sw.state) != SL_DWELL)
		return;		/* closed while we slept: a Port-ID write, a counter reset, the parameter */
	if (budget)
		sw.budget_ends++;
	pl_cnt_read(&d1);
	pl_err_read(&e1);
	pl_close(PL_CLOSE_DONE);
	pl_health_read(&h1);

	/* family 1 — before the filter (frame sync, loss of signal, BIP-based fail / degrade, FEC-uncorrectable blocks): the
	   sweep cannot cause it; never a trip, the slice's figure dropped and counted */
	pre = false;
	if (PL_SIGNAL_BAD(h1.dsstat)) {
		sw.drop_signal++;
		pre = true;
	}
	if (h1.fuerr != h0.fuerr) {
		sw.drop_fec++;
		pre = true;
	}
	trip = pl_line_judge();		/* family 2: the line, with the rows open */
	trip |= pl_fsqm_judge(&h0, &h1, &skip);
	if (sw.ref.ns - sw.b0.ns > PL_EXPOSURE_MAX_NS) {
		pl_count_clause(PL_C_OVERRUN, 0, sw.ref.ns - sw.b0.ns, PL_EXPOSURE_MAX_NS);
		trip |= PL_TRIP_OVERRUN;
	}
	trip |= sw.io_trip;
	if (trip != 0U) {
		pl_trip(trip);
		return;
	}

	sw.slices++;
	dwell_ns = d1.ns - d0.ns;
	pl_foreign(&d0, &d1, &of, &ob);	/* the dwell's own window: every row open */
	/* the PLAN: this slice's plan rate — the rate this look saw, or half the previous plan rate if that is higher
	   (a look that saw little after one that saw much keeps its next dwell short for a look or two) */
	if (dwell_ns != 0U) {
		rate = div64_u64((u64)pl_segs(of, ob) * 1000000ULL, dwell_ns);
		sw.plan_rate[s] = (uint32_t)max(rate, (u64)(sw.plan_rate[s] / 2U));
	}
	if (!skip && !pre && d1.gen == d0.gen && dwell_ns > 0) {
		/* the slice's figure: other homes' frames (REASSERR, bounded by GEM_RXFCNT) and bytes (GEM_RXBCNT minus what
		   ICTRLG delivered to our GEM ports), as bits per second with 5 header bytes per frame, over the ns the rows
		   were open: a dwell the plan sized, or the budget ended */
		sw.slice_bps[s] = div64_u64((5ULL * of + ob) * 8ULL * NSEC_PER_SEC, dwell_ns);
		sw.cur_closed_bytes += 5ULL * gap_f + gap_b;
		sw.cur_closed_ns += gap_ns;
		sw.seen_mask |= (uint8_t)(1U << s);
		sw.next_slice = (uint8_t)((s + 1U) % PL_SLICES);
		fig = true;
	}
	if (!skip && dwell_ns > 0) {
		/* the sign windows: the own-traffic wire and family 3, this dwell against its control — not a dwell the
		   budget ended (shorter than its control by the budget, not by chance: neither wire judges it) */
		if (pl_own_pair(d1.ib - d0.ib, dwell_ns, d1.gen == d0.gen && sw.ctl_gen == d0.gen && !budget)) {
			sw.own_trip = sw.own_last;
			pl_count_clause(PL_C_OWN, sw.own_last.win_n, sw.own_last.win_short, PL_SIGN_HITS);
			trip |= PL_TRIP_OWN;
		}
		if (!budget && !pl_win_late(dwell_ns) && !pl_win_late(sw.ctl_ns))
			trip |= pl_err_judge(pl_err_moved(&e0, &e1));
		if (trip != 0U) {
			pl_trip(trip);
			return;
		}
	}
	if (fig && sw.seen_mask == (1U << PL_SLICES) - 1U) {
		/* a FIGURE: every slice's latest foreign rate, summed — the whole tree as last seen, at most
		   eight slices (~1 s) old — after every counted slice once all eight have one; `sweeps` counts the figures */
		uint64_t sum = 0;

		for (k = 0; k < PL_SLICES; k++)
			sum += sw.slice_bps[k];
		sw.sweeps++;
		sw.foreign_bps_sum += sum;
		sw.closed_bytes += sw.cur_closed_bytes;
		sw.closed_ns += sw.cur_closed_ns;
		sw.cur_closed_bytes = sw.cur_closed_ns = 0;
		if (sw.mode == PL_MODE_ONCE)
			sw.mode = PL_MODE_OFF;
	}
	if (sw.mode == PL_MODE_SLICE)
		sw.mode = PL_MODE_OFF;
}

/* the sweep's part of a tick (O5, PSM 0/1, after the window): a line change counted and its quiet, then maybe one slice */
static void pl_tick(const bool late)
{
	struct pl_cnt now;
	uint32_t ds, n;

	if (sw.mode == PL_MODE_OFF || sw.latched)
		return;
	n = READ_ONCE(onu_lofev.fsm_n);
	if (n != sw.fsm_seen) {
		/* family 2: the line changed state outside a slice — counted, and a quiet period while the OLT re-provisions */
		sw.line_changes += n - sw.fsm_seen;
		sw.fsm_seen = n;
		sw.quiet_until_ns = ktime_get_ns() + PL_REJOIN_QUIET_NS;
		pl_restart();
		return;
	}
	if (ktime_get_ns() < sw.quiet_until_ns) {
		sw.hold_rejoin++;
		return;
	}
	if (!pl_counters_readable()) {
		/* no GEM receiver, or the GTC counters in saturation mode (a read would clear them under the PM path):
		   nothing is read and nothing opens */
		sw.deferred++;
		pl_restart();
		return;
	}
	pl_cnt_read(&now);
	if (!sw.run || now.gen != sw.ref.gen) {
		pl_restart();
		sw.run = true;		/* the closed interval starts now */
		sw.ref = now;
		return;
	}
	if (now.ns - sw.ref.ns < PL_GAP_MIN_NS || !sw.ctl_ok)
		return;		/* not due, or due only after this run's control point (or our GPIX set moved in it) */
	ds = gtc_r32(downstr_gtc_dsstat_1);
	if (PL_SIGNAL_BAD(ds))
		sw.hold_signal++;	/* family 1 holds the sweep off while it stands */
	if (PL_SIGNAL_BAD(ds) || PL_DFIFO_BAD(ds) || late ||
	    ((fsqm_r32(ofsc) & FSQM_OFSC_FSC_MASK) >> FSQM_OFSC_FSC_OFFSET) < PL_FSQM_MIN) {
		sw.deferred++;		/* the signal is bad, the data FIFO full, CPU0 busy, or few free buffers */
		return;
	}
	pl_slice();
}

static void pon_load_work_fn(struct work_struct *w)
{
	bool late;

	(void)w;
	gpon_island_assert("onu pon_load work");
	if (!READ_ONCE(pl.live) || gtc == NULL)
		return;
	if (sw.pending_trip != 0U) {
		const uint32_t b = sw.pending_trip;

		sw.pending_trip = 0;
		pl_trip(b);
	}
	if (!pon_load_us_allowed()) {
		pl_restart();		/* resumes with a new closed interval */
		return;
	}
	pl_own_control();	/* when a slice is due: its control window (sleeps) */
	late = pon_load_us_sample();
	if (!READ_ONCE(pl.live) || !pon_load_us_allowed()) {
		pl_restart();
		return;
	}
	pl_tick(late);
}

/* ---- the hooks (drv_onu_pon_load.h) ---- */

void onu_pon_load_close_for_pid(void)
{
	if (!in_task() && (READ_ONCE(sw.state) == SL_OPENING || READ_ONCE(sw.state) == SL_DWELL))
		sw.pending_trip |= PL_TRIP_IRQCTX;	/* the work trips at its next run */
	pl_close(PL_CLOSE_ABORT);
}

uint32_t onu_pon_load_rxpid_unmask(const uint32_t group, const uint32_t rd)
{
	if (group < sw.row_lo || group >= sw.row_lo + sw.n_rows)
		return rd;
	return pl_merge(rd, sw.open_bits[group - sw.row_lo]);
}

void onu_pon_load_before_counter_zero(const unsigned int which)
{
	pl_close(PL_CLOSE_ABORT);
	if (which == PON_LOAD_CNT_FRAMES)
		onu_pon_load_bias.frames = 0;
	else
		onu_pon_load_bias.reasserr = 0;
	pl_restart();		/* the closed interval spans the reset */
}

/* ---- lifecycle ---- */

static enum hrtimer_restart pon_load_timer_fn(struct hrtimer *t)
{
	gpon_island_assert("onu pon_load timer");
	if (!READ_ONCE(pl.live))
		return HRTIMER_NORESTART;
	(void)queue_work_on(GPON_ISLAND_CPU, system_highpri_wq, &pon_load_work);
	hrtimer_forward_now(t, ms_to_ktime(PON_LOAD_TICK_MIN_MS + get_random_u32_below(PON_LOAD_TICK_JITTER_MS)));
	return HRTIMER_RESTART;
}

void onu_pon_load_init(void)
{
	gpon_island_assert("onu pon_load init");
	hrtimer_setup(&pon_load_timer, pon_load_timer_fn, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
	WRITE_ONCE(pl.live, true);
	hrtimer_start(&pon_load_timer, ms_to_ktime(PON_LOAD_TICK_MIN_MS), HRTIMER_MODE_REL_PINNED_SOFT);	/* gpon cpu0 island */
}

void onu_pon_load_exit(void)
{
	WRITE_ONCE(pl.live, false);	/* the callback re-arms nothing, the work returns at once */
	hrtimer_cancel(&pon_load_timer);
	cancel_work_sync(&pon_load_work);	/* a running pass finishes its slice (restored) first */
	pl_close(PL_CLOSE_ABORT);		/* never leave the module with rows open */
}

/* ---- the switch: /sys/module/mod_onu/parameters/pon_load_sweep ---- */

static long pl_param_apply(void *arg)
{
	const int m = *(const int *)arg;

	if (m < 0) {			/* reset: clears the latch and the sign windows (own traffic, family 3) */
		uint32_t i;

		sw.latched = false;
		sw.own.win = 0;
		sw.own.n = 0;
		for (i = 0; i < PL_ERR_N; i++) {
			sw.err[i].win = 0;
			sw.err[i].n = 0;
		}
		return 0;
	}
	if (m != PL_MODE_OFF && sw.latched)
		return -EBUSY;		/* a tripwire switched it off: `reset` first */
	if (m == PL_MODE_OFF) {
		pl_close(PL_CLOSE_ABORT);
		pl_restart();
	} else if (sw.mode == PL_MODE_OFF) {
		pl_restart();		/* a start: a closed interval before the first slice */
		sw.fsm_seen = READ_ONCE(onu_lofev.fsm_n);	/* line changes count from now; no quiet at a start */
		sw.quiet_until_ns = 0;
	}
	sw.mode = (uint8_t)m;
	return 0;
}

static int pl_param_set(const char *val, const struct kernel_param *kp)
{
	int m;

	(void)kp;
	if (sysfs_streq(val, "0"))
		m = PL_MODE_OFF;
	else if (sysfs_streq(val, "1"))
		m = PL_MODE_ON;
	else if (sysfs_streq(val, "once"))
		m = PL_MODE_ONCE;
	else if (sysfs_streq(val, "slice"))
		m = PL_MODE_SLICE;
	else if (sysfs_streq(val, "reset"))
		m = -1;
	else
		return -EINVAL;
	return (int)gpon_island_call(pl_param_apply, &m, "onu pon_load_sweep");
}

static int pl_param_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%u\n", (uint32_t)READ_ONCE(sw.mode));
}

static const struct kernel_param_ops pl_param_ops = {
	.set = pl_param_set,
	.get = pl_param_get,
};
module_param_cb(pon_load_sweep, &pl_param_ops, NULL, 0644);
MODULE_PARM_DESC(pon_load_sweep,
	"Measure the whole fibre's downstream load by briefly letting other homes' traffic into the receive filter, where it "
	"is counted and dropped: 0 (default, off), 1 (continuously), once (one sweep), slice (one slice), reset (allow it "
	"again after a safety check switched it off)");

/* ---- the view ---- */

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
void onu_pon_load_dump(struct seq_file *s)
{
	uint64_t mc_bytes = 0;
	uint32_t mc_gen = 0, ds_fec = 0, i;

	if (gtc != NULL) {
		ds_fec = (gtc_r32(downstr_gtc_dsstat_1) & GTC_DSSTAT_1_DSFEC) ? 1U : 0U;
		if ((gtc_r32(downstr_gtc_dscon_1) & GTC_DSCON_1_CM) == 0U) {	/* wrap mode: a read clears nothing */
			pl.ds_rx_frames = gtc_gem_rxfcnt_get();
			pl.ds_rx_bytes = gtc_gem_rxbcnt_get();
		}
	}
	ictrlg_ds_rx_bytes_get(NULL, &mc_bytes, &mc_gen);

	seq_printf(s, "pon_load_version=2\nploam_state=%u\nds_fec=%u\n",
		   (uint32_t)READ_ONCE(onu_control[0].ploam_ctx.curr_state), ds_fec);
	seq_printf(s, "us_samples=%llu\nus_extent_pm_sum=%llu\nus_skipped=%llu\nfrm_resets=%llu\n"
		   "us_window_ns_sum=%llu\nus_empty=%llu\n",
		   (unsigned long long)pl.us_samples, (unsigned long long)pl.us_extent_pm_sum,
		   (unsigned long long)pl.us_skipped, (unsigned long long)pl.frm_resets,
		   (unsigned long long)pl.us_window_ns_sum, (unsigned long long)pl.us_empty);
	seq_printf(s, "ds_rx_frames=%u\nds_rx_bytes=%u\nds_mc_bytes=%llu\nds_mc_gen=%u\n",
		   pl.ds_rx_frames, pl.ds_rx_bytes, (unsigned long long)mc_bytes, mc_gen);
	seq_printf(s, "sweep_mode=%u\nsweep_latched=%u\nsweep_trips=%u\nsweep_last_trip=0x%x\nsweeps=%llu\n"
		   "ds_foreign_bps_sum=%llu\nds_closed_bytes=%llu\nds_closed_ns=%llu\n",
		   (uint32_t)sw.mode, sw.latched ? 1U : 0U, sw.trips, sw.last_trip, (unsigned long long)sw.sweeps,
		   (unsigned long long)sw.foreign_bps_sum, (unsigned long long)sw.closed_bytes,
		   (unsigned long long)sw.closed_ns);
	seq_printf(s, "sweep_slices=%llu\nsweep_aborts=%llu\nsweep_deferred=%llu\nsweep_budget_ends=%llu\nsweep_intake_max=%u\n"
		   "ds_bias_frames=%u\nds_bias_bytes=%u\nds_bias_reasserr=%u\n",
		   (unsigned long long)sw.slices, (unsigned long long)sw.aborts, (unsigned long long)sw.deferred,
		   (unsigned long long)sw.budget_ends, sw.intake_max,
		   onu_pon_load_bias.frames, onu_pon_load_bias.bytes, onu_pon_load_bias.reasserr);
	seq_printf(s, "rxpid_slow_reads=%llu\nrxpid_timeouts_open=%llu\nrxpid_timeouts_restore=%llu\nrxpid_mismatches=%llu\n",
		   (unsigned long long)sw.rx_slow, (unsigned long long)sw.rx_timeout_open,
		   (unsigned long long)sw.rx_timeout_restore, (unsigned long long)sw.rx_mismatch);
	seq_printf(s, "sweep_own_judged=%llu\nsweep_own_short=%llu\nsweep_own_not_judged=%llu\n"
		   "sweep_own_window=%u\nsweep_own_window_short=%u\n"
		   "sweep_own_last_dwell_bytes=%llu\nsweep_own_last_ctrl_bytes=%llu\n"
		   "sweep_own_last_dwell_ns=%llu\nsweep_own_last_ctrl_ns=%llu\n",
		   (unsigned long long)sw.own.judged, (unsigned long long)sw.own.hits,
		   (unsigned long long)sw.own_not_judged, sw.own.n, (uint32_t)hweight64(sw.own.win),
		   (unsigned long long)sw.own_last.dwell_b, (unsigned long long)sw.own_last.ctrl_b,
		   (unsigned long long)sw.own_last.dwell_ns, (unsigned long long)sw.own_last.ctrl_ns);
	seq_printf(s, "sweep_fsqm_not_ours=%llu\nsweep_trip_clauses=0x%x\nsweep_trip_before=%llu\nsweep_trip_after=%llu\n"
		   "sweep_trip_limit=%llu\nsweep_trip_bits=0x%x\nsweep_trip_foreign_frames=%u\nsweep_trip_foreign_bytes=%u\n",
		   (unsigned long long)sw.fsqm_not_ours, sw.trip_ev.clauses, (unsigned long long)sw.trip_ev.before,
		   (unsigned long long)sw.trip_ev.after, (unsigned long long)sw.trip_ev.limit, sw.trip_ev.bits,
		   sw.trip_ev.frames, sw.trip_ev.bytes);
	seq_printf(s, "sweep_own_trip_dwell_bytes=%llu\nsweep_own_trip_ctrl_bytes=%llu\n"
		   "sweep_own_trip_dwell_ns=%llu\nsweep_own_trip_ctrl_ns=%llu\n"
		   "sweep_own_trip_window=%u\nsweep_own_trip_window_short=%u\n",
		   (unsigned long long)sw.own_trip.dwell_b, (unsigned long long)sw.own_trip.ctrl_b,
		   (unsigned long long)sw.own_trip.dwell_ns, (unsigned long long)sw.own_trip.ctrl_ns,
		   sw.own_trip.win_n, sw.own_trip.win_short);
	seq_printf(s, "sweep_line_changes=%llu\nsweep_hold_rejoin=%llu\nsweep_hold_signal=%llu\nsweep_drop_signal=%llu\n"
		   "sweep_drop_fec=%llu\n",
		   (unsigned long long)sw.line_changes, (unsigned long long)sw.hold_rejoin,
		   (unsigned long long)sw.hold_signal, (unsigned long long)sw.drop_signal, (unsigned long long)sw.drop_fec);
	for (i = 0; i < PL_ERR_N; i++)
		seq_printf(s, "sweep_err_%s_ctrl=%llu\nsweep_err_%s_dwell=%llu\nsweep_err_%s_judged=%llu\n"
			   "sweep_err_%s_against=%llu\n", pl_err_name[i], (unsigned long long)sw.err_ctrl[i], pl_err_name[i],
			   (unsigned long long)sw.err_dwell[i], pl_err_name[i], (unsigned long long)sw.err[i].judged,
			   pl_err_name[i], (unsigned long long)sw.err[i].hits);
}
#endif
