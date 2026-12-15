/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_ll_rx.h
*/
#ifndef _drv_optic_ll_rx_h
#define _drv_optic_ll_rx_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"
#include "drv_optic_common.h"
#include "drv_optic_interface.h"

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_RX_INTERNAL Receiver Module - Internal
   @{
*/

#define OPTIC_RX_READ_CYCLES_LOL  8
#define OPTIC_RX_DSM_CTRL_OFFS  0xF0ECB3
#define OPTIC_RX_ASYN_CNT 20 /* check GTC status in 20*50ms = 1000ms raster */

enum optic_rx_type {
	OPTIC_RX_DATA_LOW,
	OPTIC_RX_DATA_HIGH,
	OPTIC_RX_EDGE_FALL,
	OPTIC_RX_EDGE_RISE,
	OPTIC_RX_MONITOR,
	OPTIC_RX_XTALK,
	OPTIC_RX_DFECTRL_OFF
};

enum optic_errorcode optic_ll_rx_cdr_init ( const bool bosa,
					    const bool dead_zone_elimination );
enum optic_errorcode optic_ll_rx_cdr_bpd ( const enum optic_activation mode );
enum optic_errorcode optic_ll_rx_lolalarm_thresh_set ( const uint8_t limit_low,
                                                       const uint8_t
							limit_high );
enum optic_errorcode optic_ll_rx_lolalarm_thresh_get ( uint8_t *limit_low,
                                                       uint8_t *limit_high );
enum optic_errorcode optic_ll_rx_flipinvert_set ( const enum optic_rx_type type,
                                                  const bool flip,
                                                  const bool invert );
enum optic_errorcode optic_ll_rx_flipinvert_get ( const enum optic_rx_type type,
                                                  bool *flip,
                                                  bool *invert );
enum optic_errorcode optic_ll_rx_afectrl_config ( const uint16_t rterm,
                                                  const uint8_t emp );
enum optic_errorcode optic_ll_rx_afectrl_set ( const enum optic_activation
                                               mode,
                                               const bool calibration );
enum optic_errorcode optic_ll_rx_dac_set ( const enum optic_rx_type type,
					   const bool positive,
                                           const uint8_t level_coarse,
                                           const uint8_t level_fine );
enum optic_errorcode optic_ll_rx_dac_get ( const enum optic_rx_type type,
					   bool *positive,
                                           uint8_t *level_coarse,
                                           uint8_t *level_fine );
enum optic_errorcode optic_ll_rx_dac_sel ( const enum optic_rx_type type );
enum optic_errorcode optic_ll_rx_lol_get ( bool *lol );
enum optic_errorcode optic_ll_rx_offset_cancel ( const enum optic_rx_type type,
						 int32_t *rx_offset );

enum optic_errorcode optic_ll_rx_dsm_reset (uint8_t lol_set, uint8_t lol_clear);
enum optic_errorcode optic_ll_rx_dsm_switch (const enum optic_activation mode);

#if defined(LINUX) && defined(__KERNEL__)
#include <linux/seqlock.h>
#include <linux/timekeeping.h>

enum optic_rx_event_kind {
	OPTIC_RXEV_DSM_RESET,	/* optic_ll_rx_dsm_reset pulsed DSM_CTRL_EN: val = DSM reading, low, high */
	OPTIC_RXEV_ITEMP_RANGE,	/* optic_mm_calculate: iTemp range error: val = rc, temperature_int, min, max */
	OPTIC_RXEV_APD_OFF,	/* ... and that switched the APD converter OFF: val = temperature_int */
	OPTIC_RXEV_APD_ON,	/* optic_mm_calculate's in-range arm switched it back ON: val = temperature_int */
	OPTIC_RXEV_INTRX_LOL,	/* PMA INTRX loss-of-lock interrupt: val = the capture word (irncr) */
	OPTIC_RXEV_LOL_RECHECK,	/* optic_ll_int_lol_recheck found LOL captured again while masked: val = irncr */
	OPTIC_RXEV_N
};
#define OPTIC_RXEV_RING 8
struct optic_rx_event_data {
	uint32_t count;		/* events since the module loaded */
	uint32_t checks;	/* dsm_reset only: measure passes that read the DSM (the check ran) */
	uint32_t seen;		/* dsm_reset only: min / max hold a reading */
	int32_t min, max;	/* dsm_reset only: the lowest / highest DSM reading of those passes */
	int32_t val[4];		/* the newest event's values (per kind, above) */
	uint64_t ring_ns[OPTIC_RXEV_RING];	/* the newest events' CLOCK_MONOTONIC ns, slot (count-1) % RING */
	int32_t ring_val[OPTIC_RXEV_RING];	/* their val[0] */
};
struct optic_rx_event {
	seqcount_t seq;
	struct optic_rx_event_data d;
};
extern struct optic_rx_event optic_rx_events[OPTIC_RXEV_N];

static inline void optic_rx_event_note ( const enum optic_rx_event_kind k, const int32_t v0,
					const int32_t v1, const int32_t v2, const int32_t v3 )
{
	struct optic_rx_event *e = &optic_rx_events[k];
	const uint64_t now = ktime_get_ns();
	unsigned int slot;

	raw_write_seqcount_begin(&e->seq);
	slot = e->d.count % OPTIC_RXEV_RING;
	e->d.count++;
	e->d.val[0] = v0;
	e->d.val[1] = v1;
	e->d.val[2] = v2;
	e->d.val[3] = v3;
	e->d.ring_ns[slot] = now;
	e->d.ring_val[slot] = v0;
	raw_write_seqcount_end(&e->seq);
}

/* every measure pass that read the DSM: the reading's range, and the event when the pulse fired */
static inline void optic_rx_event_dsm ( const int32_t reading, const int32_t low, const int32_t high,
				       const bool fired )
{
	struct optic_rx_event *e = &optic_rx_events[OPTIC_RXEV_DSM_RESET];

	raw_write_seqcount_begin(&e->seq);
	e->d.checks++;
	if (!e->d.seen || reading < e->d.min)
		e->d.min = reading;
	if (!e->d.seen || reading > e->d.max)
		e->d.max = reading;
	e->d.seen = 1;
	raw_write_seqcount_end(&e->seq);
	if (fired)
		optic_rx_event_note ( OPTIC_RXEV_DSM_RESET, reading, low, high, 0 );
}
#else
#define optic_rx_event_note(k, v0, v1, v2, v3) do { } while (0)
#define optic_rx_event_dsm(r, l, h, f) do { } while (0)
#endif

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_RX == ACTIVE))
enum optic_errorcode optic_ll_rx_dump ( void );
#endif


/*! @} */

/*! @} */

EXTERN_C_END

#endif
