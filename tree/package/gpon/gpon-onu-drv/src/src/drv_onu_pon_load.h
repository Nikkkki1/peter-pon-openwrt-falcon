/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef _drv_onu_pon_load_h
#define _drv_onu_pon_load_h

struct seq_file;

/** gtc_frm_reset's read of GTC_FRM_RANGE, folded with every short window the engine cut out of the PSM period: returns
    the whole period's [MIN SSTART, MAX SSTOP] as if nothing else had reset the trackers (its envelope stays exact), or
    the hardware word itself when nothing valid was seen (0xFFFF0000 = no BW map). Called by the PSM thread only. */
uint32_t onu_pon_load_take_frm_period(uint32_t hw_word);

/** start / stop the engine: onu_init and onu_exit, on the island */
void onu_pon_load_init(void);
void onu_pon_load_exit(void);

/** /proc/driver/onu/pon_load */
void onu_pon_load_dump(struct seq_file *s);


/** what the sweep let in from other homes' Port-IDs, per counter, since that counter was last zeroed (modulo 2^32) */
struct onu_pon_load_bias {
	uint32_t frames;	/* GEM_RXFCNT */
	uint32_t bytes;		/* GEM_RXBCNT (no software writer: never zeroed) */
	uint32_t reasserr;	/* ICTRLG REASSERR */
};
extern struct onu_pon_load_bias onu_pon_load_bias;
/** the three counters as they were when the open slice started (before its first row write): what a reader is answered
    while rows are open */
extern struct onu_pon_load_bias onu_pon_load_open_snap;

/** true while a slice holds rows of the Port-ID filter open */
extern bool onu_pon_load_rows_open;

/** the counter a software reset zeroes (onu_pon_load_before_counter_zero) */
enum { PON_LOAD_CNT_FRAMES, PON_LOAD_CNT_REASSERR };

void onu_pon_load_close_for_pid(void);
uint32_t onu_pon_load_rxpid_unmask(uint32_t group, uint32_t rd);
void onu_pon_load_before_counter_zero(unsigned int which);

/** before writing the Port-ID filter: open rows are restored first */
static inline void onu_pon_load_before_pid_write(void)
{
	if (unlikely(READ_ONCE(onu_pon_load_rows_open)))
		onu_pon_load_close_for_pid();
}

/** a Port-ID RAM row as read from RXPID_RD, without the nibbles an open slice added */
static inline uint32_t onu_pon_load_pid_read(const uint32_t group, const uint32_t rd)
{
	return unlikely(READ_ONCE(onu_pon_load_rows_open)) ? onu_pon_load_rxpid_unmask(group, rd) : rd;
}

static inline uint32_t onu_pon_load_comp(const uint32_t raw, const uint32_t *snap, const uint32_t *bias)
{
	return (unlikely(READ_ONCE(onu_pon_load_rows_open)) ? READ_ONCE(*snap) : raw) - READ_ONCE(*bias);
}
#define onu_pon_load_comp_frames(raw)	onu_pon_load_comp((raw), &onu_pon_load_open_snap.frames, &onu_pon_load_bias.frames)
#define onu_pon_load_comp_bytes(raw)	onu_pon_load_comp((raw), &onu_pon_load_open_snap.bytes, &onu_pon_load_bias.bytes)
#define onu_pon_load_comp_reasserr(raw)	\
	onu_pon_load_comp((raw), &onu_pon_load_open_snap.reasserr, &onu_pon_load_bias.reasserr)

#endif /* _drv_onu_pon_load_h */
