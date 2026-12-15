/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_mpd.h
*/
#ifndef _drv_optic_mpd_h
#define _drv_optic_mpd_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"
#include "drv_optic_ll_mpd.h"

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_MPD_INTERNAL MPD Module - Internal
   @{
*/
enum optic_errorcode optic_mpd_init ( struct optic_control *p_ctrl );
enum optic_errorcode optic_mpd_codeword_set ( struct optic_control *p_ctrl,
                                              bool p0 );
enum optic_errorcode optic_mpd_biasmod_average ( struct optic_control *p_ctrl,
					         const enum optic_current_type
					         type );
enum optic_errorcode optic_mpd_regulation_get ( struct optic_control *p_ctrl,
						const enum optic_current_type type,
						bool *update,
 						uint16_t *average);
enum optic_errorcode optic_mpd_stable_get ( struct optic_control *p_ctrl,
					    const enum optic_current_type type,
					    const uint16_t average,
					    bool *reset);
enum optic_errorcode optic_mpd_biasmod_update ( struct optic_control *p_ctrl,
						const enum optic_current_type
						type );
enum optic_errorcode optic_mpd_p0_correct ( struct optic_control *p_ctrl);
enum optic_errorcode optic_mpd_biasmod_learn ( struct optic_control *p_ctrl,
					       const enum optic_current_type
					       type,
					       bool *learn );
void optic_mpd_regulation_reset(void);
enum optic_errorcode optic_mpd_mpd_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc );

enum optic_errorcode optic_mpd_cfr_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc );

enum optic_errorcode optic_mpd_p_calibration ( struct optic_control *p_ctrl,
                                               const int8_t idx,
                                               const uint32_t offs );

enum optic_errorcode optic_mpd_ota_calibration ( struct optic_control *p_ctrl );
enum optic_errorcode optic_mpd_integration ( struct optic_control *p_ctrl,
					     const enum optic_current_type type,
					     bool *learn );

typedef enum optic_errorcode (*optic_current_measure_fn) ( struct optic_control *p_ctrl,
                                                           const bool init,
                                                           uint16_t *p_current );

enum optic_errorcode optic_target_level_find ( struct optic_control *p_ctrl,
                                               const uint16_t bias_current,
                                               const uint16_t mod_current,
                                               const uint16_t bias_target,
                                               const uint16_t mod_target,
                                               int16_t *p_level_p0,
                                               int16_t *p_level_p1 );
enum optic_errorcode optic_target_level_search ( struct optic_control *p_ctrl,
                                                 const uint16_t target,
                                                 const enum optic_current_type which,
                                                 optic_current_measure_fn measure,
                                                 const int32_t scale,
                                                 const uint16_t corrfactor,
                                                 const enum optic_dac_type dac_sel,
                                                 int16_t *p_level );

/** 999p — measure the actual P0/P1 MPD levels, restoring the DACs afterwards.
    ⛔ NEVER from atomic context: holds an IFXOS mutex across two multi-second level searches.
    ⚠ A FAILED SEARCH RETURNS 0 and signals only through a SENTINEL written to all three of that
      channel's outputs (±32700 / +32767 / -32768), and +32767 is ambiguous between
      "comparator silent" and "channel deselected".  See the body comment before consuming it. */
enum optic_errorcode optic_mpd_actual_levels ( struct optic_control *p_ctrl,
                                               const uint32_t bfd_current,
                                               const uint32_t cal_mode,
                                               int16_t *p0_coarse,
                                               int16_t *p0_fine,
                                               int16_t *p0_level,
                                               int16_t *p1_coarse,
                                               int16_t *p1_fine,
                                               int16_t *p1_level );
enum optic_errorcode optic_mpd_saturation_set ( struct optic_control *p_ctrl,
				                const uint16_t bias_sat,
				                const uint16_t mod_sat );
enum optic_errorcode optic_mpd_bias_set ( struct optic_control *p_ctrl,
					  const uint16_t ibias );
enum optic_errorcode optic_mpd_biaslowsat_set ( struct optic_control *p_ctrl,
					  const uint16_t ibias );
enum optic_errorcode optic_mpd_biaslowsat_update ( struct optic_control *p_ctrl );
enum optic_errorcode optic_mpd_bias_get ( struct optic_control *p_ctrl,
					  const bool init,
					  uint16_t *bias );
enum optic_errorcode optic_mpd_mod_set ( struct optic_control *p_ctrl,
                                         const uint16_t imod );
enum optic_errorcode optic_mpd_mod_get ( struct optic_control *p_ctrl,
					 const bool init,
					 uint16_t *mod );
enum optic_errorcode optic_mpd_cint_set ( struct optic_control *p_ctrl,
					  const enum optic_current_type type,
                                          const uint8_t intcoeff );
enum optic_errorcode optic_mpd_loopmode ( struct optic_control *p_ctrl );
enum optic_errorcode optic_mpd_tia_offset_set ( struct optic_control *p_ctrl,
						const enum optic_gainbank
						gainbank );

/*! @} */

/*! @} */

EXTERN_C_END

#endif
