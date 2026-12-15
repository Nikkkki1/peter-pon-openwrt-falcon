/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifndef _drv_onu_fsqm_h
#define _drv_onu_fsqm_h

/** \addtogroup ONU_LL_REFERENCE GPON Low-level Functions
   @{
*/

/** \addtogroup ONU_LL_FSQM Free Segment Queue Manager Low-level Functions

   Low-level functions to access the Free Segment Queue Manager (FSQM).
   @{
*/

/**
   This structure is used to hold the priority control attributes.
*/
struct fsqm_prio {
	uint8_t pcpu;
	uint8_t pictrl;
	uint8_t ppctrl;
	uint8_t poctrl;
	uint8_t piqm;
	uint8_t rr;
};

struct fsq {
	uint16_t head;
	uint16_t tail;
	uint16_t init_status;
};

/**
   Set Activate / Deactivate switch for FSQM state machines.
*/
void fsqm_enable(bool act);

/**
   Get Activate / Deactivate switch of  FSQM state machines.
*/
bool fsqm_is_enabled(void);

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
/**
   Set Soft Reset switch for FSQM state machines.
*/
void fsqm_reset_set(bool res);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
/**
   Get Soft Reset switch of  FSQM state machines.
*/
void fsqm_reset_get(bool *res);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
/**
   Set Priority Control for FSQM arbiter.
*/
void fsqm_prio_set(struct fsqm_prio * prio);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
/**
   Get Priority Control for FSQM arbiter.
*/
void fsqm_prio_get(struct fsqm_prio * prio);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

/**
   Initialize the FSQM block.
*/
void fsqm_init(struct fsq *p_fsq);

void fsqm_free_segment_threshold_set(const uint32_t threshold[5]);

void fsqm_free_segment_threshold_get(uint32_t threshold[5]);

#define FSQM_PEAK_OFF		0	/* never armed (no FSQM init yet) */
#define FSQM_PEAK_ARMED		1
#define FSQM_PEAK_FLOOR		2	/* the free count reached 0: exact and final */
#define FSQM_PEAK_STOPPED	3	/* the storm guard tripped */
#define FSQM_PEAK_USER		4	/* userland wrote the thresholds: FSQT4 is theirs */
struct fsqm_peak {
	uint32_t state;		/* FSQM_PEAK_* */
	uint32_t pool;		/* OFSC when armed (segments) */
	uint32_t min_free;	/* lowest free count proven since arming */
	uint32_t threshold;	/* the armed FSQT4 (ARMED), else 0 */
	uint32_t irqs;		/* T4U handled since arming */
	uint32_t unconfirmed;	/* of those, OFSC already >= threshold when read */
	uint32_t arms;		/* armings since module load */
};
void fsqm_peak_get(struct fsqm_peak *out);

struct fsqm_pause_state {
	bool ready;			/* fsqm_init has run */
	uint32_t pool;			/* the free list's size it built (segments) */
	uint32_t thr_assert, thr_release;	/* as written */
	uint32_t rd_assert, rd_release;	/* as read back */
	uint32_t free_now;		/* OFSC */
};
void fsqm_pause_write(bool on, uint32_t thr_assert, uint32_t thr_release);
void fsqm_pause_state(struct fsqm_pause_state *out);

uint16_t fsqm_segment_alloc(void);

void fsqm_segment_free(const uint16_t tlsa,
		       const uint16_t hlsa, const uint16_t seg_len, const uint16_t hdr_seg_len);

uint16_t fsqm_llt_read(const uint16_t idx);

void fsqm_llt_write(const uint16_t idx, const uint32_t val);

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_enable_set(const uint32_t mask);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_enable_get(uint32_t *mask);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_control_set(const uint32_t ctrl);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_interrupt_control_get(uint32_t *ctrl);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_fsqm_interrupt_capture_set(const uint32_t capt);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

#ifdef INCLUDE_UNUSED_LL_FUNCTIONS
void fsqm_fsqm_interrupt_capture_get(uint32_t *capt);
#endif /* #ifdef INCLUDE_UNUSED_LL_FUNCTIONS*/

bool fsqm_check(uint32_t len_arg);

#if defined(INCLUDE_DUMP)

/**
   Dump the FSQM register block.
*/
void fsqm_dump(struct seq_file *s);
int fsqm_llt(struct seq_file *s, int pos);
int fsqm_rcnt(struct seq_file *s, int pos);

void fsqm_irq_handle(uint32_t is_err);

#endif

/*! @} */

/*! @} */

#endif
