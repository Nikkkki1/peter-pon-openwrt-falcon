
/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_ll_mpd.h
*/
#ifndef _drv_optic_ll_mpd_h
#define _drv_optic_ll_mpd_h

#ifndef SYSTEM_SIMULATION
#include "drv_optic_api.h"
#include "drv_optic_common.h"
#else
#include "drv_optic_simu.h"
#endif


EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_MPD_INTERNAL MPD Interface - Internal
   @{
*/

#define LOOP_REGULATION_BIAS_RESET          0x42002080
#define LOOP_REGULATION_MODULATION_RESET    0x42002080



enum optic_dac_type {
	OPTIC_DAC_TIA_OFFSET,
	OPTIC_DAC_P0_LEVEL,
	OPTIC_DAC_P1_LEVEL,
	OPTIC_DAC_MAX
};

struct optic_ll_mpd_dac_layout {
	/** m0 — the CODE register written by the sweep engine */
	void *code_reg;
	/** m1 — left shift applied to abs(coarse) */
	uint32_t coarse_shift;
	/** m2 — bit position of the coarse SIGN flag */
	uint32_t coarse_sign_bit;
	/** m3 — left shift applied to abs(fine) */
	uint32_t fine_shift;
	/** m4 — bit position of the fine SIGN flag */
	uint32_t fine_sign_bit;
	/** m5 — the STATUS register read/polled by the sweep engine */
	void *status_reg;
	/** m6 — mask of the 5-bit comparator field inside m5 */
	uint32_t comp_mask;
	/** m7 — right shift for m6 */
	uint32_t comp_shift;
	/** m8 — mask of the 10-bit change/sequence field inside m5 */
	uint32_t change_mask;
	/** m9 — right shift for m8 */
	uint32_t change_shift;
	/** m10 — forwarded to cf_code arg13; no decoded code reads it. Value 1. */
	uint32_t cfr_sel;
	uint32_t invert;
};

enum optic_p_type {
	OPTIC_P0,
	OPTIC_P1
};

enum optic_errorcode optic_ll_mpd_init ( const struct optic_config_monitor
					 *monitor,
					 const enum optic_bosa_loop_mode
					 loop_mode );
enum optic_errorcode optic_ll_mpd_exit ( const uint32_t dualloop_sel );	/* uncalled, as in 7.5.1 */
enum optic_errorcode optic_ll_mpd_disable_powersave(void);
enum optic_errorcode optic_ll_mpd_loop_set ( const struct optic_config_monitor
					     *monitor,
					     enum optic_loop_mode *loopmode,
					     const enum optic_loop_mode
					     loopmode_p0,
					     const enum optic_loop_mode
					     loopmode_p1 );
enum optic_errorcode optic_ll_mpd_cint_set ( const enum optic_current_type
                                             type,
                                             const uint8_t intcoeff,
                                             const uint16_t saturation );
enum optic_errorcode optic_ll_mpd_dac_set ( enum optic_dac_type dac,
                                            const int16_t coarse,
					    const int16_t fine );

enum optic_errorcode optic_ll_mpd_cf_code ( const int16_t coarse,
                                            const int16_t fine,
                                            const struct optic_ll_mpd_dac_layout
                                            *layout,
                                            uint32_t *code );
enum optic_errorcode optic_ll_mpd_cf_to_level ( const int16_t coarse,
                                                const int16_t fine,
                                                const uint16_t cfratio,
                                                int16_t *level );
enum optic_errorcode optic_ll_mpd_cfratio_p_find ( struct optic_control *p_ctrl,
                                                   const uint32_t sel,
                                                   const uint32_t dac,
                                                   uint16_t *p_cfratio,
                                                   int16_t *p_coarse,
                                                   int16_t *p_fine,
                                                   const uint8_t skip_coarse );

enum optic_errorcode optic_ll_mpd_cfratio_mpd_find ( struct optic_control *p_ctrl,
                                                     const uint32_t sel,
                                                     uint16_t *p_cfratio );

#define OPTIC_LL_LEVEL_FIND_CH_P0 2
#define OPTIC_LL_LEVEL_FIND_CH_P1 3
#define OPTIC_LL_LEVEL_FIND_CH_TIA_MPD  0
#define OPTIC_LL_LEVEL_FIND_CH_TIA_OPEN 1

#define OPTIC_LL_LEVEL_FIND_MAX_ROUNDS 512

enum optic_errorcode optic_ll_mpd_level_find ( const uint32_t sel,
                                               const uint32_t ch,
                                               const uint32_t cfratio,
                                               const uint32_t steps,
                                               const uint8_t settle,
                                               const uint32_t quiet,
                                               int16_t *level );

enum optic_errorcode optic_ll_mpd_level_search_fine ( const struct
                                                      optic_ll_mpd_dac_layout
                                                      *layout,
                                                      const uint32_t cfratio_sel,
                                                      const int16_t coarse,
                                                      const uint16_t weight,
                                                      const int16_t max_index,
                                                      const int16_t start_index,
                                                      const uint8_t settle,
                                                      int16_t *out_index );
enum optic_errorcode optic_ll_mpd_level_to_cf ( const int16_t level,
                                                const uint16_t cfratio,
                                                int16_t *coarse,
                                                int16_t *fine );
enum optic_errorcode optic_ll_mpd_dac_get ( enum optic_dac_type dac,
                                            int16_t *off_c,
					    int16_t *off_f );
enum optic_errorcode optic_ll_mpd_trace_get ( uint16_t *correlator_trace_p0,
					      uint16_t *correlator_trace_p1,
					      uint16_t *trace_pattern_p0,
					      uint16_t *trace_pattern_p1 );
enum optic_errorcode optic_ll_mpd_update_get ( const enum optic_current_type
					       type,
					       const uint8_t int_coeff,
					       bool *update );
enum optic_errorcode optic_ll_mpd_saturation_write ( const uint16_t bias_sat,
					             const uint16_t mod_sat );
enum optic_errorcode optic_ll_mpd_saturation_read ( uint16_t *bias_sat,
					            uint16_t *mod_sat );
enum optic_errorcode optic_ll_mpd_bias_write ( const uint16_t dbias );
enum optic_errorcode optic_ll_mpd_biaslowsat_write ( const uint16_t dbias );
enum optic_errorcode optic_ll_mpd_bias_read ( uint16_t *dbias );
#if 0
enum optic_errorcode optic_ll_mpd_gain_toggle (void);
#endif
enum optic_errorcode optic_ll_mpd_bias_check ( bool *update );
enum optic_errorcode optic_ll_mpd_mod_write ( const uint16_t dmod );
enum optic_errorcode optic_ll_mpd_mod_read ( uint16_t *dmod );
enum optic_errorcode optic_ll_mpd_mod_check ( bool *update );
enum optic_errorcode optic_ll_mpd_powersave_set ( const enum optic_activation
                                                  powerdown );
enum optic_errorcode optic_ll_mpd_powersave_get ( enum optic_activation
						  *powerdown );
void optic_ll_mpd_gain_tia_set ( const uint32_t tia_gain_selector );
void optic_ll_mpd_bfd_calibration_set ( const uint32_t calibration_current );
void optic_ll_mpd_thresholds_set ( const uint16_t bias_thr,
                                   const uint16_t modulation_thr,
                                   const uint32_t sum_thr );
enum optic_errorcode optic_ll_mpd_force_dac_transfer ( const uint32_t
                                                       channel );
void optic_ll_mpd_az_delay_set (uint8_t p0_az, uint8_t p1_az);
enum optic_errorcode optic_ll_mpd_az_delay_get (uint8_t *p0_az,
	uint8_t *p1_az);
void optic_ll_mpd_rogue_int_set ( const enum optic_activation iba_mode,
	const enum optic_activation ba_mode);

enum optic_errorcode optic_ll_set_calibration_mode ( struct optic_control
                                                     *p_ctrl,
                                                     const uint32_t mode,
                                                     uint32_t *state );
enum optic_errorcode optic_ll_reset_calibration_mode ( struct optic_control
                                                       *p_ctrl );

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_MPD == ACTIVE))
enum optic_errorcode optic_ll_mpd_dump ( void );
#endif

/*! @} */

/*! @} */

EXTERN_C_END

#endif

