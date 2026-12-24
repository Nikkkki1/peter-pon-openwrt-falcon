/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef _drv_onu_o1_h
#define _drv_onu_o1_h

#define ONU_O1_LOOK_MS		(10)	/* from one look to the next */
#define ONU_O1_HOLD_S		(5)	/* less than this since the line was in O2 or higher, or broke off since: 7.5.1's way */

struct onu_o1 {
	uint32_t left;		/* while hold is set: when the line fell from O2 or higher, or its signal last broke off in O1 */
	uint32_t reset_due;	/* without sync, no reset before this */
	uint8_t hold;
};

enum onu_o1_act {
	ONU_O1_FIRST,		/* in sync for the first time: reset the receiver, set the latch, look again */
	ONU_O1_SYNCED,		/* in sync again: O2 */
	ONU_O1_RESET,		/* not in sync: look again, reset the receiver */
	ONU_O1_WAIT		/* not in sync: look again, leave the receiver alone */
};

/* true = the looks are 10 ms apart; false = 7.5.1's way */
static inline bool onu_o1_fast(struct onu_o1 *o, const uint32_t now, const uint32_t hz)
{
	if (o->hold && now - o->left >= ONU_O1_HOLD_S * hz)
		o->hold = 0;
	return !o->hold;
}

/* every PLOAM state change, right after it: prev -> curr */
static inline void onu_o1_state(struct onu_o1 *o, const uint32_t prev, const uint32_t curr, const uint32_t now, const uint32_t hz)
{
	if (prev >= 2 && curr < 2) {
		o->left = now;
		o->hold = 1;
	}
	if (curr == 1)
		o->reset_due = now + hz;
}

/* one look in O1. fast: onu_o1_fast's answer; irq: the interrupt's pass, not the timer's; without sync it says that the signal has just gone */
static inline enum onu_o1_act onu_o1_look(struct onu_o1 *o, const bool fast, const bool in_sync, const bool latch,
					  const bool irq, const uint32_t now, const uint32_t hz)
{
	if (in_sync && latch)
		return ONU_O1_SYNCED;
	if (!in_sync && fast && (int32_t)(now - o->reset_due) < 0)
		return ONU_O1_WAIT;
	if (!in_sync && !fast && irq)
		o->left = now;
	o->reset_due = now + hz;
	return in_sync ? ONU_O1_FIRST : ONU_O1_RESET;
}

#if defined(LINUX) && defined(__KERNEL__)
/* Two stays in O1 kept for reading (/proc/driver/onu/gtc_alarm, o1_first and o1_last): the first since the start and the latest.
   Stamps as the lof_events ones (onu_lofev_now: the CP0 Count and jiffies, no call), converted when read. Written in process
   context on CPU0, as the state machine itself */
struct onu_o1_rec {
	struct onu_lofev_t enter;	/* the entry to O1 */
	struct onu_lofev_t sync;	/* the first look in sync */
	struct onu_lofev_t lost;	/* the last look after it that was not: the receiver had not locked again yet */
	struct onu_lofev_t back;	/* the look that found the sync back: O2 */
	uint32_t looks;
	uint32_t resets;
	uint8_t fast;			/* the entry's way: 1 = 10 ms looks */
	uint8_t got;			/* bit 0..3: enter, sync, lost, back are set */
};
extern struct onu_o1 onu_o1;
extern struct onu_o1_rec onu_o1_rec[2];
extern uint8_t onu_o1_cur;		/* the latest stay's place */

static __always_inline void onu_o1_note_enter(const bool fast)
{
	struct onu_o1_rec *r;

	if (onu_o1_rec[0].got)
		onu_o1_cur = 1;
	r = &onu_o1_rec[onu_o1_cur];
	r->got = 0;
	onu_lofev_now(&r->enter);
	r->looks = 0;
	r->resets = 0;
	r->fast = fast;
	r->got = 1;
}
static __always_inline void onu_o1_note_look(const enum onu_o1_act act)
{
	struct onu_o1_rec *r = &onu_o1_rec[onu_o1_cur];

	r->looks++;
	if (act == ONU_O1_FIRST || act == ONU_O1_RESET)
		r->resets++;
	if (act == ONU_O1_FIRST) {
		onu_lofev_now(&r->sync);
		r->got |= 2;
	} else if (act == ONU_O1_SYNCED) {
		onu_lofev_now(&r->back);
		r->got |= 8;
	} else if (r->got & 2) {
		onu_lofev_now(&r->lost);
		r->got |= 4;
	}
}
#endif

#endif
