/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, MPD Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_MPD_INTERNAL MPD Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_mpd_interface.h"
#include "drv_optic_mpd.h"

#include "drv_optic_calc.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_bert.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_dcdc_apd.h"
#include "drv_optic_ll_int.h"

typedef char optic_mpd_config_is_100_bytes[
	(sizeof(struct optic_mpd_config) == 100) ? 1 : -1];
typedef char optic_mpd_cfg_loop_bounds_agree[
	(OPTIC_MPD_WIRE_GAINBANKS == 3 && OPTIC_POWERLEVEL_MAX == 3) ? 1 : -1];

/**
   Read MPD configuration data into the context.
*/
enum optic_errorcode mpd_cfg_set ( struct optic_device *p_dev,
                                   const struct optic_mpd_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint8_t gb, pl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	for (gb = 0; gb < OPTIC_MPD_WIRE_GAINBANKS; gb++) {
		pl = gb;
		if (param->tia_gain_selector[gb] > 3)
			return OPTIC_STATUS_POOR;

		monitor->tia_gain_selector[gb] = param->tia_gain_selector[gb];
		monitor->tia_gain_selector_quality[gb]  = OPTIC_QUALITY_CONFIG;

		if ((param->cal_current[gb] != OPTIC_CAL_100UA) &&
		    (param->cal_current[gb] != OPTIC_CAL_1MA))
			return OPTIC_STATUS_POOR;

		monitor->cal_current[gb]         = param->cal_current[gb];
		monitor->cal_current_quality[gb] = OPTIC_QUALITY_CONFIG;

		if (param->scalefactor_mod[pl] == 0)
			return OPTIC_STATUS_INVAL;
		monitor->scalefactor_mod[pl]  = param->scalefactor_mod[pl];

		monitor->dcal_ref_p0[pl]      = (int16_t) param->dcal_ref_p0[pl];
		monitor->dcal_ref_p1[pl]      = (int16_t) param->dcal_ref_p1[pl];
		monitor->dref_p0[pl]          = (int16_t) param->dref_p0[pl];
		monitor->dref_p1[pl]          = (int16_t) param->dref_p1[pl];
		monitor->dref_quality[pl]     = OPTIC_QUALITY_CONFIG;

		monitor->mpd_xt[pl]           = param->mpd_xt[pl];
		monitor->imodref[pl]          = param->imodref[pl];
	}

	monitor->powersave         = param->powersave;

	monitor->rogue_interburst = param->rogue_interburst;
	monitor->rogue_intraburst = 0;

	monitor->old_cal_dualloop_reg = param->old_cal_dualloop_reg;
	monitor->old_cal_offset_subst = param->old_cal_offset_subst;
	monitor->old_gain_correction  = param->old_gain_correction;
	monitor->old_cal_fcsi_bfd_reg = param->old_cal_fcsi_bfd_reg;

	p_ctrl->calibrate.p1_delta_offset =
		(param->old_cal_offset_subst != OPTIC_ENABLE) ? 1 : 0;


	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_MPD] != false)
		return optic_mpd_init ( p_ctrl );

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_MPD] = true;
	(void) optic_init_mpdcf ( p_ctrl, OPTIC_POWERLEVEL_MAX );
	optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return OPTIC_STATUS_OK;
}

/**
   Returns MPD configuration.
*/
enum optic_errorcode mpd_cfg_get ( struct optic_device *p_dev,
				   struct optic_mpd_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint8_t gb, pl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_mpd_config) );

	/* monitor -- THREE gain banks on the 7.5.1 wire, not OPTIC_GAINBANK_MAX(4) */
	for (gb=0; gb<OPTIC_MPD_WIRE_GAINBANKS; gb++) {
		param->tia_gain_selector[gb] = monitor->tia_gain_selector[gb];
		param->cal_current[gb]       = monitor->cal_current[gb];
	}

	for (pl=0; pl<OPTIC_POWERLEVEL_MAX; pl++) {
		param->scalefactor_mod[pl]  = monitor->scalefactor_mod[pl];

		param->dcal_ref_p0[pl]      = monitor->dcal_ref_p0[pl];
		param->dcal_ref_p1[pl]      = monitor->dcal_ref_p1[pl];
		param->dref_p0[pl]          = monitor->dref_p0[pl];
		param->dref_p1[pl]          = monitor->dref_p1[pl];

		param->mpd_xt[pl]           = monitor->mpd_xt[pl];
		param->imodref[pl]          = monitor->imodref[pl];
	}

	param->powersave         = monitor->powersave;

	param->rogue_interburst  = monitor->rogue_interburst;
	param->rogue_intraburst  = monitor->rogue_intraburst;

	param->old_cal_dualloop_reg = monitor->old_cal_dualloop_reg;
	param->old_cal_offset_subst = monitor->old_cal_offset_subst;
	param->old_gain_correction  = monitor->old_gain_correction;
	param->old_cal_fcsi_bfd_reg = monitor->old_cal_fcsi_bfd_reg;

	return OPTIC_STATUS_OK;
}

/**
   Returns MPD trace register.
*/
enum optic_errorcode mpd_trace_get ( struct optic_device *p_dev,
			             struct optic_mpd_trace *param )

{
	(void) p_dev;

 	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_mpd_trace) );

	return optic_ll_mpd_trace_get ( &(param->correlator_trace_p0),
					&(param->correlator_trace_p1),
					&(param->trace_pattern_p0),
					&(param->trace_pattern_p1) );
}

/* ----------------------------- NON IOCTL ---------------------------------- */

enum optic_errorcode optic_mpd_init ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	struct optic_config_monitor *p_mon = &(p_ctrl->config.monitor);

	p_ctrl->mpd_comp_reads = 0;
	p_ctrl->calibrate.mpd_settle = 0;

	if ((p_mon->oc_ibias_thr == 0) || (p_mon->oc_imod_thr == 0) ||
	    (p_mon->oc_ibias_thr > OPTIC_CALC_BIASMAX) ||
	    (p_mon->oc_imod_thr > OPTIC_CALC_MODMAX)) {
		return OPTIC_STATUS_INVAL_OCTHR;
	}

	ret = optic_ll_mpd_init (p_mon, p_ctrl->config.bosa.loop_mode);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	p_ctrl->calibrate.digit_codeword_p0 = (int16_t) p_mon->dref_p0[0];
	p_ctrl->calibrate.digit_codeword_p1 = (int16_t) p_mon->dref_p1[0];

	{
		struct optic_fuses *p_fus = &(p_ctrl->config.fuses);
		enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
		uint16_t d_ibias = 0, d_imod = 0, d_sum_bias = 0, d_sum_mod = 0;
		uint16_t sf;

		sf = p_mon->scalefactor_mod[pl];

		ret = optic_calc_bias2reg ( p_fus->gain_dac_bias,
					    p_mon->oc_ibias_thr <<
					    OPTIC_FLOAT2INTSHIFT_CURRENT,
					    &d_ibias );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_calc_mod2reg ( p_fus->gain_dac_bias, sf,
					   p_mon->oc_imod_thr <<
					   OPTIC_FLOAT2INTSHIFT_CURRENT,
					   &d_imod );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_calc_bias2reg ( p_fus->gain_dac_bias,
					    (p_mon->oc_ibias_imod_thr >> 1) <<
					    OPTIC_FLOAT2INTSHIFT_CURRENT,
					    &d_sum_bias );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		ret = optic_calc_mod2reg ( p_fus->gain_dac_bias, sf,
					   (p_mon->oc_ibias_imod_thr >> 1) <<
					   OPTIC_FLOAT2INTSHIFT_CURRENT,
					   &d_sum_mod );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		optic_ll_mpd_thresholds_set ( d_ibias, d_imod,
					      (72 * d_sum_bias) +
					      (88 * d_sum_mod) );
	}

	ret = optic_mpd_saturation_set ( p_ctrl,
					 p_ctrl->config.range.ibias_max,
					 p_ctrl->config.range.imod_max );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}


/**
	Calibrate the MPD.

	Note: All MPD DAC accessing routines have to block access via dac_lock!

	- coarse / fine DAC offset cancellation for TIA and P1
	- configure gain, iref dependent of power level
	- measure DAC coarse/fine for P0, P1
	- calculate gain_correction = (coarse * ratio + fine) / Dcalref
	  for P0, P1
	- calculate D (digital codeword) for P0, P1
	  D = MPD_resp_corr[Tbosa] * gain_correct * Dref
	- calculate coarse/fine level DAC setting and reconfigure:
	  optic_ll_mpd_codeword_set()
	- NOTE: DUAL LOOP hast to been restarted afterwards

	\return
	- OPTIC_STATUS_OK - MPD successfully calibrated,
	- OPTIC_STATUS_ERR - MPD not calibrated
*/

/**
	Calibrate the MPD.

	Note: All MPD DAC accessing routines have to block access via dac_lock!

	- coarse / fine DAC offset cancellation for TIA and P1
	- configure gain, iref dependent of power level
	- measure DAC coarse/fine for P0, P1
	- calculate gain_correction = (coarse * ratio + fine) / Dcalref
	  for P0, P1
	- calculate D (digital codeword) for P0, P1
	  D = MPD_resp_corr[Tbosa] * gain_correct * Dref
	- calculate coarse/fine level DAC setting and reconfigure:
	  optic_ll_mpd_codeword_set()
	- NOTE: DUAL LOOP hast to been restarted afterwards

	\return
	- OPTIC_STATUS_OK - MPD successfully calibrated,
	- OPTIC_STATUS_ERR - MPD not calibrated
*/

static const char * const optic_mpd_level_msg[2][4] = {
	{ "%s: P0 level too low",
	  "%s: P0 level too high",
	  "%s: P0 level comparator not counting",
	  "%s: P0 level not found!" },
	{ "%s: P1 level too low",
	  "%s: P1 level too high",
	  "%s: P1 level comparator not counting",
	  "%s: P1 level not found!" },
};

static void optic_mpd_level_sentinel ( const enum optic_errorcode err,
                                       const unsigned int chan,
                                       const char *func,
                                       int16_t *coarse,
                                       int16_t *fine,
                                       int16_t *level )
{
	int16_t sentinel;
	enum optic_debug_levels lvl;
	unsigned int what;

	switch (err) {
	case OPTIC_STATUS_MPD_LEVEL_TOO_LOW:            /* -4310 */
		sentinel = -32700;
		lvl = OPTIC_DBG_MSG;
		what = 0;
		break;
	case OPTIC_STATUS_MPD_LEVEL_TOO_HIGH:           /* -4309 */
		sentinel = 32700;
		lvl = OPTIC_DBG_MSG;
		what = 1;
		break;
	case OPTIC_STATUS_MPD_COMPTIMEOUT:              /* -4302 */
		sentinel = 32767;
		lvl = OPTIC_DBG_WRN;
		what = 2;
		break;
	default:
		sentinel = -32768;
		lvl = OPTIC_DBG_ERR;
		what = 3;
		break;
	}

	*coarse = sentinel;
	*fine = sentinel;
	*level = sentinel;

	optic_debug_print ( lvl, optic_mpd_level_msg[chan][what], func );
}


enum optic_errorcode optic_mpd_actual_levels ( struct optic_control *p_ctrl,
                                               const uint32_t bfd_current,
                                               const uint32_t cal_mode,
                                               int16_t *p0_coarse,
                                               int16_t *p0_fine,
                                               int16_t *p0_level,
                                               int16_t *p1_coarse,
                                               int16_t *p1_fine,
                                               int16_t *p1_level )
{
	uint16_t cfr_p0, cfr_p1;
	int16_t dac_p0_c = 0, dac_p0_f = 0, dac_p1_c = 0, dac_p1_f = 0;
	uint32_t cal_state = 0;
	enum optic_errorcode ret;
	enum optic_errorcode held = OPTIC_STATUS_OK;

	if (p_ctrl->config.debug_mode == true) {
		cfr_p0 = p_ctrl->calibrate.dbg_ratio_p0;
		cfr_p1 = p_ctrl->calibrate.dbg_ratio_p1;
	} else {
		cfr_p0 = p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel];
		cfr_p1 = p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel];
	}

	/* B3..B6 — snapshot both level DACs BEFORE anything perturbs them.
	   ⚠ These take `enum optic_dac_type`, NOT the level_find channel ids. */
	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P0_LEVEL, &dac_p0_c, &dac_p0_f );
	if (ret != OPTIC_STATUS_OK)
		return ret;             /* no mutex held yet */
	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P1_LEVEL, &dac_p1_c, &dac_p1_f );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* B7 — ACQUIRES the mutex. */
	held = optic_ll_set_calibration_mode ( p_ctrl, cal_mode, &cal_state );
	if (held != OPTIC_STATUS_OK)
		goto release;

	/* B9 — return DISCARDED, faithfully. */
	(void) optic_ll_mpd_bfd_calibration_set ( bfd_current );

	/* ---------------- P0 ---------------- */
	if (p_ctrl->bert_mode == 1) {
		/* B26 SKIP_P0 — silent, and NO DAC restore. */
		*p0_coarse = *p0_fine = *p0_level = 32767;
	} else {
		ret = optic_ll_mpd_level_find ( cal_state,
		                                OPTIC_LL_LEVEL_FIND_CH_P0,
		                                cfr_p0, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode,
		                                p0_level );
		if (ret != OPTIC_STATUS_OK) {
			optic_mpd_level_sentinel ( ret, 0, __func__,
			                           p0_coarse, p0_fine, p0_level );
		} else {
			held = optic_ll_mpd_level_to_cf ( *p0_level, cfr_p0,
			                                  p0_coarse, p0_fine );
			if (held != OPTIC_STATUS_OK)
				goto release;
		}

		/* B23 RESTORE_P0 — reached from success AND from every sentinel arm. */
		held = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, dac_p0_c, dac_p0_f );
		if (held != OPTIC_STATUS_OK)
			goto release;
	}

	/* ---------------- P1 ---------------- */
	if (p_ctrl->bert_mode == 0) {
		/* B44 SKIP_P1 — silent, and NO DAC restore. */
		*p1_coarse = *p1_fine = *p1_level = 32767;
	} else {
		ret = optic_ll_mpd_level_find ( cal_state,
		                                OPTIC_LL_LEVEL_FIND_CH_P1,
		                                cfr_p1, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode,
		                                p1_level );
		if (ret != OPTIC_STATUS_OK) {
			optic_mpd_level_sentinel ( ret, 1, __func__,
			                           p1_coarse, p1_fine, p1_level );
		} else {
			held = optic_ll_mpd_level_to_cf ( *p1_level, cfr_p1,
			                                  p1_coarse, p1_fine );
			if (held != OPTIC_STATUS_OK)
				goto release;
		}

		held = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, dac_p1_c, dac_p1_f );
		if (held != OPTIC_STATUS_OK)
			goto release;
	}

	/* B45/B46 — the teardown is CONDITIONAL on the argument, and its return is DISCARDED. */
	if (bfd_current != 0)
		(void) optic_ll_mpd_bfd_calibration_set ( 0 );

release:
	/* B43 / B47 — the ONLY release site, on every path past the acquire. */
	(void) optic_ll_reset_calibration_mode ( p_ctrl );

	return held;
}

enum optic_errorcode optic_mpd_mpd_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc )
{
	int16_t level = 0, coarse = 0, fine = 0;
	uint8_t pl = p_ctrl->calibrate.powerlevel;
	uint16_t cfr;
	enum optic_errorcode st = OPTIC_STATUS_OK;
	enum optic_errorcode ret;

	/* ⚠ `!= 0` for the SEED; the STORE below tests `== 1`. */
	if (p_ctrl->config.debug_mode != false)
		cfr = p_ctrl->dbg_coarse_fine_ratio_mpd;
	else
		cfr = p_ctrl->coarse_fine_ratio_mpd[pl];

	/* zero BOTH level DACs — `enum optic_dac_type` vocabulary */
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 0, 0 );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 0, 0 );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* measurement 1 — TIA input MPD.  `level_find` vocabulary. */
	st = optic_ll_mpd_level_find ( offs_canc, OPTIC_LL_LEVEL_FIND_CH_TIA_MPD, cfr, 21,
	                               p_ctrl->calibrate.mpd_settle,
	                               p_ctrl->config.debug_mode, &level );
	if (st != OPTIC_STATUS_OK)
		goto restore_and_program;

	if (p_ctrl->calibrate.p1_delta_offset != 0) {
		int16_t first = level;
		int32_t sum;

		ret = optic_ll_mpd_level_find ( offs_canc,
		                                OPTIC_LL_LEVEL_FIND_CH_TIA_OPEN, cfr, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode, &level );

		sum = (int32_t) level + (int32_t) first;
		/* rounds TOWARD ZERO — not >>1 — and is stored even when ret != 0. */
		level = (int16_t) ((sum + (int32_t) ((uint32_t) sum >> 31)) >> 1);

		if (ret != OPTIC_STATUS_OK) {
			st = ret;
			goto restore_and_program;
		}
	}

	ret = optic_ll_mpd_level_to_cf ( level, cfr, &coarse, &fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ⚠ `== 1` here, deliberately. */
	if (p_ctrl->config.debug_mode == 1) {
		p_ctrl->calibrate.dbg_dac_offset_tia_c = coarse;
		p_ctrl->calibrate.dbg_dac_offset_tia_f = fine;
	} else {
		p_ctrl->calibrate.dac_offset_tia_c[pl] = coarse;
		p_ctrl->calibrate.dac_offset_tia_f[pl] = fine;
	}
	goto program;

restore_and_program:
	OPTIC_DEBUG_ERR("%s: MPD OTA's offset not found! (%d)", __func__, (int) st);
	if (p_ctrl->config.debug_mode == 1) {
		coarse = p_ctrl->calibrate.dbg_dac_offset_tia_c;
		fine   = p_ctrl->calibrate.dbg_dac_offset_tia_f;
	} else {
		coarse = p_ctrl->calibrate.dac_offset_tia_c[pl];
		fine   = p_ctrl->calibrate.dac_offset_tia_f[pl];
	}
	/* fall through — the DAC IS still programmed on the failure path */

program:
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, coarse, fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (st != OPTIC_STATUS_OK)
		return OPTIC_STATUS_MPD_OFFSET_NOT_FOUND;   /* -4315 */

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_mpd_cfr_calibration ( struct optic_control *p_ctrl,
                                                 const uint32_t offs_canc )
{
#define OPTIC_CFR_CAL_SAMPLES 5      /* level channels: 2 primers + 3 loop passes + the live one */
#define OPTIC_CFR_CAL_MPD_SAMPLES 4  /* MPD channel */

	uint16_t p0s[OPTIC_CFR_CAL_SAMPLES - 1];
	uint16_t p1s[OPTIC_CFR_CAL_SAMPLES - 1];
	uint16_t scratch_a, scratch_b, scratch_c, scratch_d;
	uint16_t r_p0, r_p1, r_mpd;
	uint16_t sum0, sum1;
	uint32_t sum_mpd;
	uint8_t pl = p_ctrl->calibrate.powerlevel;
	enum optic_errorcode st0 = OPTIC_STATUS_OK, st1 = OPTIC_STATUS_OK;
	enum optic_errorcode ret;
	bool ok0, ok1;
	uint8_t i;

	/* ---- S1: seed the three ratios.  NOTE `!= 0` here, `== 1` on every write-back. ---- */
	if (p_ctrl->config.debug_mode != false) {
		r_p0  = p_ctrl->calibrate.dbg_ratio_p0;
		r_p1  = p_ctrl->calibrate.dbg_ratio_p1;
		r_mpd = p_ctrl->dbg_coarse_fine_ratio_mpd;
	} else {
		r_p0  = p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel];
		r_p1  = p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel];
		r_mpd = p_ctrl->coarse_fine_ratio_mpd[pl];
	}

	/* ---- S2: one UNFLAGGED find per channel.  Failures are printed and DROPPED. ---- */
	ret = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P0,
	                                    &r_p0, &scratch_a, &scratch_b, 0 );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_ERR("%s: P0 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) ret);
	else if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p0 = r_p0;
	else
		p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel] = r_p0;

	ret = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P1,
	                                    &r_p1, &scratch_c, &scratch_d, 0 );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_ERR("%s: P1 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) ret);
	else if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p1 = r_p1;
	else
		p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel] = r_p1;

	ret = optic_ll_mpd_cfratio_mpd_find ( p_ctrl, offs_canc, &r_mpd );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_ERR("%s: MPD OTA offset DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) ret);
	else if (p_ctrl->config.debug_mode == 1)
		p_ctrl->dbg_coarse_fine_ratio_mpd = r_mpd;
	else
		p_ctrl->coarse_fine_ratio_mpd[pl] = r_mpd;

	/* ---- S3: the two primer samples, this time FLAGGED. ---- */
	st0 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P0,
	                                    &r_p0, &scratch_a, &scratch_b, 1 );
	ok0 = (st0 == OPTIC_STATUS_OK);
	if (!ok0)
		OPTIC_DEBUG_ERR("%s: P0 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) st0);

	st1 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc, OPTIC_LL_LEVEL_FIND_CH_P1,
	                                    &r_p1, &scratch_c, &scratch_d, 1 );
	ok1 = (st1 == OPTIC_STATUS_OK);
	if (!ok1)
		OPTIC_DEBUG_ERR("%s: P1 level DAC's coarse fine ratio not found! (%d)",
		                __func__, (int) st1);

	for (i = 0; i < (OPTIC_CFR_CAL_SAMPLES - 1); i++) {
		if (!ok0 || !ok1)
			goto mpd_only;

		p0s[i] = r_p0;
		st0 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc,
		                                    OPTIC_LL_LEVEL_FIND_CH_P0, &p0s[i], &scratch_a, &scratch_b, 1 );
		ok0 = (st0 == OPTIC_STATUS_OK);
		if (!ok0)
			OPTIC_DEBUG_ERR("%s: P0 level DAC's coarse fine ratio not found! (%d)",
			                __func__, (int) st0);

		p1s[i] = r_p1;
		st1 = optic_ll_mpd_cfratio_p_find ( p_ctrl, offs_canc,
		                                    OPTIC_LL_LEVEL_FIND_CH_P1, &p1s[i], &scratch_c, &scratch_d, 1 );
		ok1 = (st1 == OPTIC_STATUS_OK);
		if (!ok1)
			OPTIC_DEBUG_ERR("%s: P1 level DAC's coarse fine ratio not found! (%d)",
			                __func__, (int) st1);
	}

	if (!ok0 || !ok1)
		goto mpd_only;

	/* ---- S5: average FIVE per level channel.  ⚠ 16-BIT accumulator, deliberately. ---- */
	sum0 = r_p0;
	sum1 = r_p1;
	for (i = 0; i < (OPTIC_CFR_CAL_SAMPLES - 1); i++) {
		sum0 = (uint16_t) (sum0 + p0s[i]);
		sum1 = (uint16_t) (sum1 + p1s[i]);
	}

	r_p0 = (uint16_t) optic_div_round_i32 ( sum0, OPTIC_CFR_CAL_SAMPLES, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p0 = r_p0;
	else
		p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel] = r_p0;

	r_p1 = (uint16_t) optic_div_round_i32 ( sum1, OPTIC_CFR_CAL_SAMPLES, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	if (p_ctrl->config.debug_mode == 1)
		p_ctrl->calibrate.dbg_ratio_p1 = r_p1;
	else
		p_ctrl->calibrate.ratio_p1[p_ctrl->calibrate.powerlevel] = r_p1;

mpd_only:
	/* ---- S6: FOUR MPD finds.  ⚠ 32-BIT accumulator here, NO masking. ---- */
	for (i = 0; i < OPTIC_CFR_CAL_MPD_SAMPLES; i++) {
		ret = optic_ll_mpd_cfratio_mpd_find ( p_ctrl, offs_canc, &(p0s[i]) );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("%s: MPD OTA offset DAC's coarse fine ratio not "
			                "found! (%d)", __func__, (int) ret);
			if ((st0 != OPTIC_STATUS_OK) || (st1 != OPTIC_STATUS_OK))
				return OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND;   /* -4314 */
			return OPTIC_STATUS_MPD_OFFSET_NOT_FOUND;              /* -4315 */
		}
	}

	sum_mpd = 0;
	for (i = 0; i < OPTIC_CFR_CAL_MPD_SAMPLES; i++)
		sum_mpd += p0s[i];

	r_mpd = (uint16_t) optic_div_round_i32 ( (int32_t) sum_mpd,
	                                         OPTIC_CFR_CAL_MPD_SAMPLES, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	if (p_ctrl->config.debug_mode == 1)
		p_ctrl->dbg_coarse_fine_ratio_mpd = r_mpd;
	else
		p_ctrl->coarse_fine_ratio_mpd[pl] = r_mpd;

	if ((st0 != OPTIC_STATUS_OK) || (st1 != OPTIC_STATUS_OK))
		return OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND;   /* -4314 */

	return OPTIC_STATUS_OK;

#undef OPTIC_CFR_CAL_SAMPLES
#undef OPTIC_CFR_CAL_MPD_SAMPLES
}

enum optic_errorcode optic_mpd_p_calibration ( struct optic_control *p_ctrl,
                                               const int8_t idx,
                                               const uint32_t offs )
{
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config *cfg = &(p_ctrl->config);
	enum optic_errorcode err = OPTIC_STATUS_OK;
	uint32_t pl = cal->powerlevel;
	uint32_t ch;
	enum optic_dac_type dac;
	uint32_t cal_current;
	int32_t divisor, dref, gain, dbg;
	uint16_t cfr;
	int16_t off_level = 0, coarse = 0, fine = 0, lvl = 0, ref = 0;
	int32_t first_st = 0, soft_fail = 0, st;
	int32_t acc, avg, delta;
	uint8_t n;

	/* ---- PHASE 0 — unity gain (2048, Q11) and the power level ---------- */
	gain = optic_float_init ( 100, 100, 11 );

	/* ---- PHASE 1 — pick the P0/P1 parameter set, normal or debug ------- */
	dbg = (int32_t) cfg->debug_mode;
	if (idx == 0) {
		ch  = OPTIC_LL_LEVEL_FIND_CH_P0;
		dac = OPTIC_DAC_P0_LEVEL;               /* NOT 2 */
		if (dbg) {
			divisor     = cfg->debug.dcal_ref_p0;
			dref        = cfg->debug.dref_p0;
			cfr         = cal->dbg_ratio_p0;
			cal_current = (uint32_t) cfg->debug.cal_current;
		} else {
			divisor     = cfg->monitor.dcal_ref_p0[pl];
			dref        = cfg->monitor.dref_p0[pl];
			cfr         = cal->ratio_p0[pl];
			cal_current = (uint32_t) cfg->monitor.cal_current[pl];
			dbg         = 0;
		}
	} else {
		ch  = OPTIC_LL_LEVEL_FIND_CH_P1;
		dac = OPTIC_DAC_P1_LEVEL;               /* NOT 3 */
		if (dbg) {
			divisor     = cfg->debug.dcal_ref_p1;
			dref        = cfg->debug.dref_p1;
			cfr         = cal->dbg_ratio_p1;
			cal_current = (uint32_t) cfg->debug.cal_current;
		} else {
			divisor     = cfg->monitor.dcal_ref_p1[pl];
			dref        = cfg->monitor.dref_p1[pl];
			cfr         = cal->ratio_p1[pl];
			cal_current = (uint32_t) cfg->monitor.cal_current[pl];
			dbg         = 0;
		}
	}

	/* ---- PHASE 2 — establish the level OFFSET -------------------------- */
	if (cal->p1_delta_offset != 0) {
		first_st = (int32_t) optic_ll_mpd_level_find ( offs, ch, cfr, 21,
		                                              cal->mpd_settle,
		                                              (uint32_t) dbg, &lvl );
		if (first_st == 0) {
			off_level = lvl;
			err = optic_ll_mpd_level_to_cf ( lvl, cfr, &coarse, &fine );
			if (err != OPTIC_STATUS_OK)
				return err;
		} else {
			OPTIC_DEBUG_ERR("%s: P%d level offset not found! (%d)",
					"optic_mpd_p_calibration", idx, first_st);
			if (dbg == 1) {
				if (idx == 0) {
					coarse = cal->dbg_dac_offset_delta_p0_c;
					fine   = cal->dbg_dac_offset_delta_p0_f;
				} else {
					coarse = cal->dbg_dac_offset_delta_p1_c;
					fine   = cal->dbg_dac_offset_delta_p1_f;
				}
			} else {
				if (idx == 0) {
					coarse = cal->dac_offset_delta_p0_c[pl];
					fine   = cal->dac_offset_delta_p0_f[pl];
				} else {
					coarse = cal->dac_offset_delta_p1_c[pl];
					fine   = cal->dac_offset_delta_p1_f[pl];
				}
			}
			err = optic_ll_mpd_cf_to_level ( coarse, fine, cfr, &off_level );
			if (err != OPTIC_STATUS_OK)
				return err;
		}
		dbg = (int32_t) cfg->debug_mode;
	} else {
		coarse = 0; fine = 0; off_level = 0; first_st = 0;
		/* dbg keeps PHASE 1's (possibly forced-0) value */
	}

	/* ---- PHASE 3 — write coarse/fine back ----------------------------- */
	if (dbg) {
		if (idx == 0) {
			cal->dbg_dac_offset_delta_p0_c = coarse;
			cal->dbg_dac_offset_delta_p0_f = fine;
		} else {
			cal->dbg_dac_offset_delta_p1_c = coarse;
			cal->dbg_dac_offset_delta_p1_f = fine;
		}
	} else {
		if (idx == 0) {
			cal->dac_offset_delta_p0_c[pl] = coarse;
			cal->dac_offset_delta_p0_f[pl] = fine;
		} else {
			cal->dac_offset_delta_p1_c[pl] = coarse;
			cal->dac_offset_delta_p1_f[pl] = fine;
		}
	}

	/* ---- PHASE 4 GATE ------------------------------- */
	if (((idx == 0) ? cal->p0_gain_cal : cal->p1_gain_cal) == 0)
		goto use_stored;

	/* ---- PHASE 4 — arm the BFD, average 5 level_find results ---------- */
	optic_ll_mpd_bfd_calibration_set ( cal_current );
	acc = 0;
	n   = 5;
	do {
		soft_fail = (int32_t) optic_ll_mpd_level_find ( offs, ch, cfr, 21,
		                                               cal->mpd_settle,
		                                               (uint32_t) cfg->debug_mode,
		                                               &lvl );
		n = (uint8_t) (n - 1);
		if (soft_fail != 0)
			goto loop_failed;
		acc += lvl;
	} while (n);
	optic_ll_mpd_bfd_calibration_set ( 1 );

	avg = optic_div_round_i32 ( acc, 5, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	delta = (int16_t) (avg - (uint16_t) off_level);
	lvl   = (int16_t) delta;

	if (delta <= 0) {
		if (dbg == 1)
			OPTIC_DEBUG_WRN("%s: Negative P%d current reference level!",
					"optic_mpd_p_calibration", idx);
		else
			OPTIC_DEBUG_ERR("%s: Negative P%d current reference level!",
					"optic_mpd_p_calibration", idx);
		dbg       = (int32_t) cfg->debug_mode;
		soft_fail = -1;
		if (idx == 0) {
			ref = (int16_t) cal->digit_codeword_p0;
			goto store_p0;
		}
		ref = (int16_t) cal->digit_codeword_p1;
		goto store_p1;
	}

	/* ---- PHASE 5 — the gain correction -------------------------------- */
	if ((idx == 1) && ((int32_t) cfg->monitor.old_gain_correction == (int32_t) idx)) {
		gain = dbg ? cal->dbg_gain_correct_p0 : cal->gain_correct_p0[pl];
	} else {
		int32_t t = optic_shift_i32 ( delta, 11, &err );
		if (err != OPTIC_STATUS_OK)
			return err;
		gain = optic_div_round_i32 ( t, divisor, &err );
		if (err != OPTIC_STATUS_OK)
			return err;
	}

	st = (int32_t) optic_calc_target ( p_ctrl, (int16_t) dref,
					   (uint32_t) (idx == 0),
					   (int16_t) gain, &lvl );
	if (st == 0)
		goto st_ok;

	OPTIC_DEBUG_ERR("%s: P%d gain correction not possible!",
			"optic_mpd_p_calibration", idx);
	dbg = (int32_t) cfg->debug_mode;
	if (idx == 0) {
		gain = dbg ? cal->dbg_gain_correct_p0 : cal->gain_correct_p0[pl];
		ref  = (int16_t) cal->digit_codeword_p0;
		goto store_p0;
	}
	gain = dbg ? cal->dbg_gain_correct_p1 : cal->gain_correct_p1[pl];
	ref  = (int16_t) cal->digit_codeword_p1;
	goto store_p1;

use_stored:
	lvl  = (int16_t) (uint16_t) ((idx == 0) ? cal->digit_codeword_p0
	                                        : cal->digit_codeword_p1);
	gain = optic_float_init ( 100, 100, 11 );        /* 2048 AGAIN */
	/* falls through */
st_ok:
	dbg       = (int32_t) cfg->debug_mode;
	ref       = (int16_t) lvl;
	soft_fail = 0;
	if (idx != 0)
		goto store_p1;
store_p0:
	if (dbg)
		cal->dbg_gain_correct_p0 = (uint16_t) gain;
	else
		cal->gain_correct_p0[pl] = (uint16_t) gain;
	cal->digit_codeword_p0 = ref;
	goto tail;
store_p1:
	if (dbg)
		cal->dbg_gain_correct_p1 = (uint16_t) gain;
	else
		cal->gain_correct_p1[pl] = (uint16_t) gain;
	cal->digit_codeword_p1 = ref;
tail:
	lvl = (int16_t) (ref + (uint16_t) off_level);
	err = optic_ll_mpd_level_to_cf ( lvl, cfr, &coarse, &fine );
	if (err != OPTIC_STATUS_OK)
		return err;
	err = optic_ll_mpd_dac_set ( dac, coarse, fine );
	if (err != OPTIC_STATUS_OK)
		return err;

	if (first_st != 0)
		return OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND;            /* -4314 */

	return soft_fail ? OPTIC_STATUS_MPD_GAIN_CORR_IMPOSSIBLE     /* +4313, POSITIVE */
	                 : OPTIC_STATUS_OK;

loop_failed:
	optic_ll_mpd_bfd_calibration_set ( 1 );
	if (dbg == 1)
		OPTIC_DEBUG_WRN("%s: P%d current reference level not found! (%d)",
				"optic_mpd_p_calibration", idx, soft_fail);
	else
		OPTIC_DEBUG_ERR("%s: P%d current reference level not found! (%d)",
				"optic_mpd_p_calibration", idx, soft_fail);
	dbg = (int32_t) cfg->debug_mode;
	gain = dbg ? cal->dbg_gain_correct_p0 : cal->gain_correct_p0[pl];
	if (idx == 0) {
		ref = (int16_t) cal->digit_codeword_p0;
		goto store_p0;
	}
	st = (int32_t) optic_calc_target ( p_ctrl, (int16_t) dref, 0,
					   (int16_t) gain, &lvl );
	if (st == 0) {
		ref = (int16_t) lvl;
		goto store_p1;
	}
	dbg  = (int32_t) cfg->debug_mode;
	gain = dbg ? cal->dbg_gain_correct_p1 : cal->gain_correct_p1[pl];
	ref  = (int16_t) cal->digit_codeword_p1;
	goto store_p1;
}

enum optic_errorcode optic_mpd_ota_calibration ( struct optic_control *p_ctrl )
{
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_errorcode r;
	uint32_t mode_out = 0;
	int32_t s_cfr, s_mpd, s_p0, s_p1;

	r = optic_ll_set_calibration_mode ( p_ctrl, 2, &mode_out );
	if (r != OPTIC_STATUS_OK) {
		(void) optic_ll_reset_calibration_mode ( p_ctrl );
		return r;
	}

	optic_ll_mpd_bfd_calibration_set ( 1 );

	s_cfr = (int32_t) optic_mpd_cfr_calibration ( p_ctrl, mode_out );
	s_mpd = (int32_t) optic_mpd_mpd_calibration ( p_ctrl, mode_out );
	s_p0  = (int32_t) optic_mpd_p_calibration ( p_ctrl, 0, mode_out );
	s_p1  = (int32_t) optic_mpd_p_calibration ( p_ctrl, 1, mode_out );

	optic_ll_mpd_bfd_calibration_set ( 0 );
	(void) optic_ll_reset_calibration_mode ( p_ctrl );

	if (s_p0 == 0)
		s_p0 = s_p1;
	if (s_cfr == 0) {
		s_cfr = s_mpd;
		if (s_mpd == 0)
			s_cfr = s_p0;
	}

	cal->temperature_int_ota = cal->temperature_int;

	return (enum optic_errorcode) s_cfr;
}

#define OPTIC_TLF_IN_RANGE(v) \
	((uint16_t)((uint16_t)(v) + 0x7fbb) < 0xff77)
#define OPTIC_TLF_ERR(line, fmt, val) \
	OPTIC_DEBUG_ERR("%s (%d): " fmt, "optic_target_level_find", (line), (val))
#define OPTIC_TLF_WRN(fmt, val) \
	OPTIC_DEBUG_WRN("%s: " fmt, "optic_target_level_find", (val))

enum optic_errorcode optic_target_level_find ( struct optic_control *p_ctrl,
                                               const uint16_t bias_current,
                                               const uint16_t mod_current,
                                               const uint16_t bias_target,
                                               const uint16_t mod_target,
                                               int16_t *p_level_p0,
                                               int16_t *p_level_p1 )
{
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	bool bert_was_on = false;
	uint16_t saved_bias = 0, saved_mod = 0;
	int16_t dac2_lo = 0, dac2_hi = 0, dac3_lo = 0, dac3_hi = 0;
	int16_t lvl_p0 = 0, lvl_p1 = 0;
	uint32_t scale = 0;
	int32_t cal2, cal3, cal4, cal5;
	uint16_t cfr_p0, cfr_p1;
	int32_t corr_p0, corr_p1;
	uint32_t dbg_on_entry, saved_bert_mode;
	enum optic_bosa_loop_mode saved_loopmode;
	uint32_t pl = (uint32_t) cal->powerlevel;

	/* ---- PHASE A — snapshot the parameter set and the instrument state ------ */
	if (p_ctrl->config.debug_mode) {
		cal2    = (int16_t) cal->dbg_dac_offset_delta_p0_c;
		cal3    = (int16_t) cal->dbg_dac_offset_delta_p0_f;
		cal4    = (int16_t) cal->dbg_dac_offset_delta_p1_c;
		cal5    = (int16_t) cal->dbg_dac_offset_delta_p1_f;
		cfr_p0  = cal->dbg_ratio_p0;
		cfr_p1  = cal->dbg_ratio_p1;
		corr_p0 = (int16_t) cal->dbg_gain_correct_p0;
		corr_p1 = (int16_t) cal->dbg_gain_correct_p1;
	} else {
		cal2    = (int16_t) cal->dac_offset_delta_p0_c[pl];
		cal3    = (int16_t) cal->dac_offset_delta_p0_f[pl];
		cal4    = (int16_t) cal->dac_offset_delta_p1_c[pl];
		cal5    = (int16_t) cal->dac_offset_delta_p1_f[pl];
		cfr_p0  = cal->ratio_p0[pl];
		cfr_p1  = cal->ratio_p1[pl];
		corr_p0 = (int16_t) cal->gain_correct_p0[pl];
		corr_p1 = (int16_t) cal->gain_correct_p1[pl];
	}

	*p_level_p0 = (int16_t) 0x8000;		/* the NOT-FOUND sentinel */
	*p_level_p1 = (int16_t) 0x8000;

	dbg_on_entry    = (uint32_t) p_ctrl->config.debug_mode;
	saved_loopmode  = p_ctrl->config.bosa.loop_mode;
	(void) optic_ll_tx_path_bert_get ( &bert_was_on );	/* rc DISCARDED */
	saved_bert_mode = p_ctrl->bert_mode;

	ret = optic_mpd_bias_get ( p_ctrl, false, &saved_bias );
	if (ret != OPTIC_STATUS_OK)
		return ret;				/* NO teardown — A6 */
	ret = optic_mpd_mod_get ( p_ctrl, false, &saved_mod );
	if (ret != OPTIC_STATUS_OK)
		return ret;				/* NO teardown — A7 */

	if (dbg_on_entry == 0) {
		ret = optic_debug_switch ( p_ctrl, true );
		if (ret != OPTIC_STATUS_OK)
			return ret;			/* NO teardown — A8 */
	}

	/* ---- PHASE B — instrument setup; every failure below goes to teardown --- */
	ret = optic_bert_mode_set ( p_ctrl, 0x1f );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1064, "failed to set BERT mode (%d)", ret);
		goto teardown;
	}
	ret = bert_start ( p_ctrl );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1067, "failed to enable BERT (%d)", ret);
		goto teardown;
	}
	ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
				      OPTIC_LOOPMODE_INTERBURST,
				      OPTIC_LOOPMODE_INTERBURST );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1073, "failed to set open-loop mode (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_bias_set ( p_ctrl, bias_current );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1077, "failed to set bias current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_mod_set ( p_ctrl, mod_current );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1079, "failed to set modulation current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_actual_levels ( p_ctrl, 0, 0, &dac2_lo, &dac2_hi, &lvl_p0,
					&dac3_lo, &dac3_hi, &lvl_p1 );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1083, "failed to read levels (%d)", ret);
		goto teardown;
	}

	/* ---- PHASE C — plausibility gates and the DAC scale --------------------- */
	if (!(lvl_p0 < lvl_p1)) {
		OPTIC_TLF_ERR(1087, "p0 target >= p1 target (%d)", (int) 0xffff8000);
		goto teardown;
	}
	if (!OPTIC_TLF_IN_RANGE(lvl_p0) || !OPTIC_TLF_IN_RANGE(lvl_p1)) {
		OPTIC_TLF_ERR(1090, "bad bias or modulation current (%d)", (int) 0xffff8000);
		goto teardown;
	}
	ret = optic_mpd_mod_get ( p_ctrl, false, &saved_mod );	/* RE-READ, same slot */
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1094, "failed to read modulation current (%d)", ret);
		goto teardown;
	}
	scale = optic_div_round_u32 ( (uint32_t) saved_mod << 3,
				      (uint32_t) ((int32_t) lvl_p1 - (int32_t) lvl_p0),
				      &ret );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1098, "division failure (%d)", ret);
		goto teardown;
	}

	/* ---- PHASE D — retarget, re-read the DACs, take the lock ---------------- */
	ret = optic_mpd_bias_set ( p_ctrl, bias_target );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1102, "failed to set bias current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_mod_set ( p_ctrl, mod_target );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1106, "failed to set modulation current (%d)", ret);
		goto teardown;
	}
	ret = optic_mpd_actual_levels ( p_ctrl, 0, 0, &dac2_lo, &dac2_hi, &lvl_p0,
					&dac3_lo, &dac3_hi, &lvl_p1 );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1110, "failed to read levels (%d)", ret);
		goto teardown;
	}

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P0_LEVEL, &dac2_lo, &dac2_hi );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1119, "failed to read DAC settings (%d)", ret);
		goto unlock;
	}
	ret = optic_ll_mpd_dac_get ( OPTIC_DAC_P1_LEVEL, &dac3_lo, &dac3_hi );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_TLF_ERR(1123, "failed to read DAC settings (%d)", ret);
		goto unlock;
	}

	/* ---- PHASE E — search round 1 ------------------------------------------- */
	*p_level_p0 = lvl_p0;			/* UNCONDITIONAL, before the range test */
	if (OPTIC_TLF_IN_RANGE(lvl_p0)) {
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
					      OPTIC_LOOPMODE_DUALLOOP,
					      OPTIC_LOOPMODE_INTERBURST );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1131, "failed to set single-loop mode (%d)", ret);
			goto unlock;
		}
		ret = optic_target_level_search ( p_ctrl, bias_target, OPTIC_BIAS,
						  optic_mpd_bias_get, (int32_t) scale,
						  cfr_p0, OPTIC_DAC_P0_LEVEL, p_level_p0 );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1136, "P0 target level search failed (%d)", ret);
			goto unlock;
		}
	}
	*p_level_p1 = lvl_p1;			/* UNCONDITIONAL, before the range test */
	if (OPTIC_TLF_IN_RANGE(lvl_p1)) {
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
					      OPTIC_LOOPMODE_INTERBURST,
					      OPTIC_LOOPMODE_DUALLOOP );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1145, "failed to set single-loop mode (%d)", ret);
			goto unlock;
		}
		ret = optic_target_level_search ( p_ctrl, mod_target, OPTIC_MOD,
						  optic_mpd_mod_get, (int32_t) scale,
						  cfr_p1, OPTIC_DAC_P1_LEVEL, p_level_p1 );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1150, "P1 target level search failed (%d)", ret);
			goto unlock;
		}
	}

	/* ---- PHASE F — round 2, BOTH loops closed.  Gate re-tests the LOCALS. --- */
	if (OPTIC_TLF_IN_RANGE(lvl_p0) && OPTIC_TLF_IN_RANGE(lvl_p1)) {
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor), cal->loopmode,
					      OPTIC_LOOPMODE_DUALLOOP,
					      OPTIC_LOOPMODE_DUALLOOP );
		ret = optic_target_level_search ( p_ctrl, bias_target, OPTIC_BIAS,
						  optic_mpd_bias_get, (int32_t) scale,
						  cfr_p0, OPTIC_DAC_P0_LEVEL, p_level_p0 );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_TLF_ERR(1164, "P0 target level search failed (%d)", ret);
			goto unlock;
		}
		ret = optic_target_level_search ( p_ctrl, mod_target, OPTIC_MOD,
						  optic_mpd_mod_get, (int32_t) scale,
						  cfr_p1, OPTIC_DAC_P1_LEVEL, p_level_p1 );
		if (ret != OPTIC_STATUS_OK)
			OPTIC_TLF_ERR(1170, "P1 target level search failed (%d)", ret);
	}

unlock:						/* ---- PHASE G ---- */
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, dac2_lo, dac2_hi );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("P0 DAC set failed (%d)", ret);
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, dac3_lo, dac3_hi );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("P1 DAC set failed (%d)", ret);
	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

teardown:					/* ---- PHASE H ---- */
	p_ctrl->config.bosa.loop_mode = saved_loopmode;
	ret = optic_mpd_loopmode ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set loop mode (%d)", ret);
	ret = optic_mpd_bias_set ( p_ctrl, saved_bias );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set bias current (%d)", ret);
	ret = optic_mpd_mod_set ( p_ctrl, saved_mod );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set modulation current (%d)", ret);
	ret = optic_bert_mode_set ( p_ctrl, saved_bert_mode );
	if (ret != OPTIC_STATUS_OK)
		OPTIC_TLF_WRN("failed to set BERT mode (%d)", ret);
	if (!bert_was_on)
		(void) bert_stop ( p_ctrl );		/* rc fully discarded */
	if (dbg_on_entry == 0)
		ret = optic_debug_switch ( p_ctrl, false );
	OPTIC_TLF_WRN("failed to disable manual mode (%d)", ret);

	/* ---- PHASE I — level -> corrected level --------------------------------- */
	if (OPTIC_TLF_IN_RANGE(*p_level_p0)) {
		int16_t cf;
		int32_t t;

		ret = optic_ll_mpd_cf_to_level ( (int16_t) cal2, (int16_t) cal3,
						 cfr_p0, &cf );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		*p_level_p0 = (int16_t) ((uint16_t) *p_level_p0 - (uint16_t) cf);
		t = optic_shift_i32 ( *p_level_p0, 11, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		/* the store happens even on the error path */
		*p_level_p0 = (int16_t) optic_div_round_i32 ( t, corr_p0, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	if (OPTIC_TLF_IN_RANGE(*p_level_p1)) {
		int16_t cf;
		int32_t t;

		ret = optic_ll_mpd_cf_to_level ( (int16_t) cal4, (int16_t) cal5,
						 cfr_p1, &cf );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		*p_level_p1 = (int16_t) ((uint16_t) *p_level_p1 - (uint16_t) cf);
		t = optic_shift_i32 ( *p_level_p1, 11, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		*p_level_p1 = (int16_t) optic_div_round_i32 ( t, corr_p1, &ret );
		return ret;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_target_level_search ( struct optic_control *p_ctrl,
                                                 const uint16_t target,
                                                 const enum optic_current_type which,
                                                 optic_current_measure_fn measure,
                                                 const int32_t scale,
                                                 const uint16_t corrfactor,
                                                 const enum optic_dac_type dac_sel,
                                                 int16_t *p_level )
{
	static const char tls[] = "optic_target_level_search";
	enum optic_errorcode err = OPTIC_STATUS_OK;
	int16_t cf_hi = 0, cf_lo = 0;
	uint16_t meas = 0;
	int32_t bound_a = 0, bound_b = 0;
	int16_t level = *p_level;
	int32_t tol, delta;
	int32_t budget1, budget2;
	int16_t probe;
	int32_t dir, flag_a, flag_b;
	const int16_t lmax = (int16_t) ((((int32_t) corrfactor * 255) >> 9) + 255);
	uint16_t cur_min = 0;
	int32_t cur_limit;
	int16_t pinned = 0;

	switch (which) {
	case OPTIC_BIAS:
		(void) optic_calc_reg2bias ( p_ctrl->config.fuses.gain_dac_bias,
					     OPTIC_CALC_BIASMAX, 1, &cur_min );
		cur_limit = (int32_t) p_ctrl->config.range.ibias_max;
		break;
	case OPTIC_MOD:
		(void) optic_calc_reg2mod ( p_ctrl->config.fuses.gain_dac_drive,
					    p_ctrl->config.monitor.scalefactor_mod[
						p_ctrl->calibrate.powerlevel],
					    OPTIC_CALC_MODMAX, 1, &cur_min );
		cur_limit = (int32_t) p_ctrl->config.range.imod_max;
		break;
	default:
		OPTIC_DEBUG_ERR("%s: unknown current type (%d)", tls, (int) which);
		return OPTIC_STATUS_POOR;
	}

	(void) optic_mpd_cint_set ( p_ctrl, which, 2 );

	if (level > lmax) {
		OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
		level = lmax;
	} else if (level < 0) {
		level = 0;
	}
	err = optic_ll_mpd_level_to_cf ( level, corrfactor, &cf_hi, &cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	optic_udelay ( 20 );
	err = measure ( p_ctrl, false, &meas );
	if (err != OPTIC_STATUS_OK)
		return err;

	level = (int16_t) (level + optic_div_round_i32 (
				((int32_t) target - (int32_t) meas) << 3, scale, &err ));
	if (err != OPTIC_STATUS_OK)
		return err;
	if (level > lmax) {
		OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
		level = lmax;
	} else if (level < 0) {
		level = 0;
	}

	err = optic_ll_mpd_level_to_cf ( level, corrfactor, &cf_hi, &cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
	if (err != OPTIC_STATUS_OK)
		return err;
	optic_udelay ( 20 );
	err = measure ( p_ctrl, false, &meas );
	if (err != OPTIC_STATUS_OK)
		return err;

	budget1 = 51;
	tol     = 3 * scale;
	delta   = (int32_t) target - (int32_t) meas;

	for (;;) {
		int32_t mag = (delta < 0) ? -delta : delta;
		int32_t out_of_tol = ((uint32_t) tol < (uint32_t) mag);

		budget1--;

		if (!out_of_tol)
			break;

		if (budget1 == 0) {
			OPTIC_DEBUG_ERR("%s: coarse target level not found!", tls);
			*p_level = -32768;
			return OPTIC_STATUS_OK;
		}

		level = (int16_t) (level + optic_div_round_i32 ( delta << 2,
								scale, &err ));
		if (err != OPTIC_STATUS_OK)
			return err;
		if (level > lmax) {
			OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
			level = lmax;
		} else if (level < -lmax) {
			OPTIC_DEBUG_WRN("%s: target level too low (%d)", tls, level);
			level = (int16_t) -lmax;
		}
		err = optic_ll_mpd_level_to_cf ( level, corrfactor, &cf_hi, &cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		optic_udelay ( 20 );
		err = measure ( p_ctrl, false, &meas );
		if (err != OPTIC_STATUS_OK)
			return err;
		delta = (int32_t) target - (int32_t) meas;

		pinned = 0;
		if (delta > 0) {
			if ((int32_t) meas > cur_limit - 10) {
				OPTIC_DEBUG_WRN("%s: maximum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (level == lmax) {
				OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, level);
				pinned = 0x7fbc;
			}
		} else if (delta < 0) {
			if ((int32_t) meas < (int32_t) cur_min + 10) {
				OPTIC_DEBUG_WRN("%s: minimum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (level == (int16_t) -lmax) {
				OPTIC_DEBUG_WRN("%s: target level too low (%d)", tls, level);
				pinned = -0x7fbc;
			}
		}
	}

	if (pinned != 0)
		level = pinned;
	if (!OPTIC_TLF_IN_RANGE(level)) {
		*p_level = level;
		return OPTIC_STATUS_OK;
	}

	/* P2 — integrator to its SLOW/precise setting.  Return DISCARDED. */
	(void) optic_mpd_cint_set ( p_ctrl, which, 7 );

	if (delta > 0) {
		probe = (int16_t) (level + 1);
		dir   = 1;
	} else {
		probe = (int16_t) (level - 1);
		dir   = -1;
	}
	budget2 = 2001;
	flag_a  = 0;
	flag_b  = 0;
	bound_a = 0;
	bound_b = 0;

	for (;;) {
		budget2--;              /* exactly once per iteration, both paths */
		if (budget2 == 0) {
			OPTIC_DEBUG_ERR("%s: target level not found!", tls);
			*p_level = -32768;
			return OPTIC_STATUS_OK;
		}
		err = optic_ll_mpd_level_to_cf ( probe, corrfactor, &cf_hi, &cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		err = optic_ll_mpd_dac_set ( dac_sel, cf_hi, cf_lo );
		if (err != OPTIC_STATUS_OK)
			return err;
		optic_udelay ( 200 );
		err = measure ( p_ctrl, false, &meas );
		if (err != OPTIC_STATUS_OK)
			return err;

		delta = (int32_t) target - (int32_t) meas;
		if (delta > 0) {
			if ((int32_t) meas > cur_limit - 10) {
				OPTIC_DEBUG_WRN("%s: maximum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (probe >= lmax) {
				OPTIC_DEBUG_WRN("%s: target level too high (%d)", tls, probe);
				*p_level = 0x7fbc;
				return OPTIC_STATUS_OK;
			}
			if (dir == -1) {
				bound_a = probe;
				flag_a  = 1;
				dir     = 1;
			}
			probe = (int16_t) (probe + 1);   /* UNCONDITIONAL */
		} else {
			if ((delta < 0) && ((int32_t) meas < (int32_t) cur_min + 10)) {
				OPTIC_DEBUG_WRN("%s: minimum current reached", tls);
				*p_level = -32768;
				return OPTIC_STATUS_OK;
			}
			if (probe <= (int16_t) -lmax) {
				OPTIC_DEBUG_WRN("%s: target level too low (%d)", tls, probe);
				*p_level = -0x7fbc;
				return OPTIC_STATUS_OK;
			}
			if (dir == 1) {
				bound_b = probe;
				flag_b  = 1;
				dir     = -1;
			}
			probe = (int16_t) (probe - 1);   /* UNCONDITIONAL */
		}
		if (!flag_b)
			continue;
		if (!flag_a)
			continue;
		break;
	}

	if (!OPTIC_TLF_IN_RANGE(probe)) {
		*p_level = probe;
		return OPTIC_STATUS_OK;
	}

	*p_level = (int16_t) ((bound_a + bound_b) / 2);

	return OPTIC_STATUS_OK;
}
enum optic_errorcode optic_mpd_codeword_set ( struct optic_control *p_ctrl,
                                              bool p0 )
{
	enum optic_errorcode ret;
	int16_t dac_coarse, dac_fine;
	int16_t dac_offset_delta_coarse, dac_offset_delta_fine;
	uint8_t powerlevel = p_ctrl->calibrate.powerlevel;
	uint16_t ratio;
	enum optic_dac_type dac;
	int16_t cw_off_level = 0, cw_base, cw_level;

	if (p0 == true) {
		dac = OPTIC_DAC_P0_LEVEL;

		if (p_ctrl->config.debug_mode == true) {
			dac_offset_delta_coarse = p_ctrl->calibrate.
						dbg_dac_offset_delta_p0_c;
			dac_offset_delta_fine = p_ctrl->calibrate.
						dbg_dac_offset_delta_p0_f;
			ratio = p_ctrl->calibrate.dbg_ratio_p0;
		} else {
			dac_offset_delta_coarse = p_ctrl->calibrate.
					dac_offset_delta_p0_c[powerlevel];
			dac_offset_delta_fine = p_ctrl->calibrate.
					dac_offset_delta_p0_f[powerlevel];
			ratio = p_ctrl->calibrate.ratio_p0[powerlevel];
		}

		cw_base = (int16_t) p_ctrl->calibrate.digit_codeword_p0;
	} else {
		dac = OPTIC_DAC_P1_LEVEL;	/* NOT 3 */

		/* !! P1 offset !! */
		if (p_ctrl->config.debug_mode == true) {
			dac_offset_delta_coarse = p_ctrl->calibrate.
						dbg_dac_offset_delta_p1_c;
			dac_offset_delta_fine = p_ctrl->calibrate.
						dbg_dac_offset_delta_p1_f;
			ratio = p_ctrl->calibrate.dbg_ratio_p1;
		} else {
			dac_offset_delta_coarse = p_ctrl->calibrate.
					dac_offset_delta_p1_c[powerlevel];
			dac_offset_delta_fine = p_ctrl->calibrate.
					dac_offset_delta_p1_f[powerlevel];
			ratio = p_ctrl->calibrate.ratio_p1[powerlevel];
		}

		cw_base = (int16_t) p_ctrl->calibrate.digit_codeword_p1;

	}

	ret = optic_ll_mpd_cf_to_level ( dac_offset_delta_coarse,
					 dac_offset_delta_fine, ratio,
					 &cw_off_level );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	cw_level = (int16_t) (cw_base + (uint16_t) cw_off_level);

	ret = optic_ll_mpd_level_to_cf ( cw_level, ratio, &dac_coarse, &dac_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return optic_ll_mpd_dac_set ( dac, dac_coarse, dac_fine );
}

enum optic_errorcode optic_mpd_biasmod_average ( struct optic_control *p_ctrl,
					         const enum optic_current_type
					         type )
{
	enum optic_errorcode ret;
	uint32_t temp;
	uint16_t abias, amod;

	switch (type) {
	case OPTIC_BIAS:
		/* read new amod value */
		ret = optic_mpd_bias_get ( p_ctrl, false, &abias );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		temp = p_ctrl->calibrate.abias_average * 80;
		temp += (abias * 20);

		p_ctrl->calibrate.abias_average =
					optic_div_round_u32 ( temp, 100, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		break;
	case OPTIC_MOD:
		/* read new amod value */
		ret = optic_mpd_mod_get ( p_ctrl, false, &amod );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		temp = p_ctrl->calibrate.amod_average * 80;
		temp += (amod * 20);

		p_ctrl->calibrate.amod_average = optic_div_round_u32 ( temp, 100,
								       &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		break;
	default:
		return OPTIC_STATUS_ERR;
	}

	return OPTIC_STATUS_OK;
}



/**
	decide about stable criteria for bias and modulation current
*/
enum optic_errorcode optic_mpd_stable_get ( struct optic_control *p_ctrl,
					    const enum optic_current_type type,
					    const uint16_t average,
					    bool *reset)
{
	enum optic_errorcode ret;
	uint16_t abias_average_new = 0, amod_average_new = 0;
	uint16_t ibias, imod, temp_index;
	uint32_t temp;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
					     cal->temperature_ext,
					     &temp_index );

	if (reset == NULL)
		return OPTIC_STATUS_ERR;

	*reset = false;

	switch (type) {
	case OPTIC_BIAS:
		/* get current average value */
		abias_average_new = average;
		ibias = table[temp_index].ibiasimod.ibias[pl];

		/* variation new average <-> init value */
		temp = abs(abias_average_new - ibias);
		temp = optic_div_round_u32 ( temp * 100, ibias, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*   abs(abias - ibias)      Reset threshold
		     ------------------  =   ---------------
		              ibias              100
		*/

		/* variation new average / init value <-> reset threshold */
		if (temp > p_ctrl->config.bosa.resetthreshold[OPTIC_BIAS]) {
			cal->stable[OPTIC_BIAS] = false;
			cal->err_cnt[OPTIC_BIAS]++;
			*reset = true;
			OPTIC_DEBUG_MSG("bias out of range (%d percentage)", temp);
		} else if (cal->abias_average_prev == 0) {
			cal->stable[OPTIC_BIAS] = true;
		} else {
			/* variation new average <-> old average */
			temp = abs(abias_average_new - cal->abias_average_prev);
			temp = optic_div_round_u32 ( temp * 100,
						     cal->abias_average_prev, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			/*   abs(abias_new - abias_old)      stable threshold
			     --------------------------  =   ----------------
				      abias_old                    100
			*/

			/* variation new average / old average
			   <-> stable threshold */
			if (temp >
			    p_ctrl->config.bosa.stablethreshold[OPTIC_BIAS]) {
				cal->stable[OPTIC_BIAS] = false;
			} else {
				cal->stable[OPTIC_BIAS] = true;
			}
		}

		cal->abias_average_prev = abias_average_new;
		break;
	case OPTIC_MOD:
		/* get current average value */
		amod_average_new = average;
		imod = table[temp_index].ibiasimod.imod[pl];

		/* variation new average <-> init value */
		temp = abs(amod_average_new - imod);
		temp = optic_div_round_u32 ( temp * 100, imod, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		/*   abs(amod - imod)      Reset threshold
		     ------------------  =   ---------------
		              imod              100
		*/

		/* variation new average / init value <-> reset threshold */
		if (temp > p_ctrl->config.bosa.resetthreshold[OPTIC_MOD]) {
			cal->stable[OPTIC_MOD] = false;
			cal->err_cnt[OPTIC_MOD]++;
			*reset = true;
			OPTIC_DEBUG_MSG("mod out of range (%d percentage)", temp);
		} else if (cal->amod_average_prev == 0) {
			cal->stable[OPTIC_MOD] = true;
		} else {
			/* variation new average <-> old average */
			temp = abs(amod_average_new - cal->amod_average_prev);
			temp = optic_div_round_u32 ( temp * 100,
						     cal->amod_average_prev, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			/*   abs(amod_new - amod_old)        stable threshold
			     --------------------------  =   ----------------
				      amod_old                    100
			*/

			/* variation new average / old average
			   <-> stable threshold */
			if (temp >
			    p_ctrl->config.bosa.stablethreshold[OPTIC_MOD]) {
				cal->stable[OPTIC_MOD] = false;
			} else {
				cal->stable[OPTIC_MOD] = true;
			}
		}

		cal->amod_average_prev = amod_average_new;
		break;
	}

	return OPTIC_STATUS_OK;
}

static uint8_t abias_index = 0, amod_index = 0;
static uint16_t abias_average_old = 0, amod_average_old = 0;
static uint32_t abias_sum = 0, amod_sum = 0;
static uint16_t abias_noupdate_cnt = 0, amod_noupdate_cnt = 0;

void optic_mpd_regulation_reset(void)
{
	abias_index = 0;
	amod_index = 0;
	abias_average_old = 0;
	amod_average_old = 0;
	abias_sum = 0;
	amod_sum = 0;
	abias_noupdate_cnt = 0;
	amod_noupdate_cnt = 0;
}

enum optic_errorcode optic_mpd_regulation_get ( struct optic_control *p_ctrl,
						const enum optic_current_type
					        type,
						bool *update,
 						uint16_t *average)
{
	enum optic_errorcode ret;
	uint16_t sample;

	ret = optic_ll_mpd_update_get ( type,
				p_ctrl->calibrate.intcoeff[type],
				update );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	switch (type) {
	case OPTIC_BIAS:
		if (*update == false) {
			abias_noupdate_cnt++;
			if (abias_noupdate_cnt >= OPTIC_NOUPDATE_MAX) {
				abias_noupdate_cnt = 0;
				*average = abias_average_old;
				return OPTIC_STATUS_MPD_NOUPDATE_TIMEOUT;
			}
		} else {
			abias_noupdate_cnt = 0;
		}

		ret = optic_mpd_bias_get ( p_ctrl, false, &sample );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		abias_sum += sample;
		abias_index++;
		if (abias_index < OPTIC_DUALLOOP_STABLE_DEPTH) {
			if (abias_average_old == 0)
				abias_average_old = sample;
			*average = abias_average_old;
			return OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE;
		}

		*average = (uint16_t) optic_div_round_u32 ( abias_sum, abias_index, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		abias_average_old = *average;
		abias_index = 0;
		abias_sum = 0;
		return OPTIC_STATUS_OK;

	case OPTIC_MOD:
		if (*update == false) {
			amod_noupdate_cnt++;
			if (amod_noupdate_cnt >= OPTIC_NOUPDATE_MAX) {
				amod_noupdate_cnt = 0;
				*average = amod_average_old;
				return OPTIC_STATUS_MPD_NOUPDATE_TIMEOUT;
			}
		} else {
			amod_noupdate_cnt = 0;
		}

		ret = optic_mpd_mod_get ( p_ctrl, false, &sample );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		amod_sum += sample;
		amod_index++;
		if (amod_index < OPTIC_DUALLOOP_STABLE_DEPTH) {
			if (amod_average_old == 0)
				amod_average_old = sample;
			*average = amod_average_old;
			return OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE;
		}

		*average = (uint16_t) optic_div_round_u32 ( amod_sum, amod_index, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		amod_average_old = *average;
		amod_index = 0;
		amod_sum = 0;
		return OPTIC_STATUS_OK;

	default:
		return OPTIC_STATUS_ERR;
	}
}


/**
	set Ibias/Imod dependent of difference between actual bias/mod and
	configured Ibias/Imod (for given temperature and power level) -
	according update threshold setting
*/
enum optic_errorcode optic_mpd_biasmod_update ( struct optic_control *p_ctrl,
						const enum optic_current_type
						type )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t temp_index = 0, ibias, imod, abias, amod;
	uint32_t temp, temp_percentage;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
						  cal->temperature_ext,
						  &temp_index );

	switch (type) {
	case OPTIC_BIAS:
		ibias = table[temp_index].ibiasimod.ibias[pl];
		/* use average bias current */
		abias = p_ctrl->calibrate.abias_average;

		/*
			abs (abias-ibias)      update threshold
			-----------------   =  ----------------
			    ibias                    100
		*/

		temp = abs(abias-ibias) * 100;
		temp_percentage = bosa->updatethreshold[OPTIC_BIAS] * ibias;

		if (temp > temp_percentage) {
			ret = optic_mpd_bias_set ( p_ctrl, ibias );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else
			return OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED;
		break;
	case OPTIC_MOD:
		imod = table[temp_index].ibiasimod.imod[pl];
		/* use average mod current */
		amod = p_ctrl->calibrate.amod_average;

		/*
			abs (amod-imod)        update trheshold
			-----------------   =  ----------------
			    imod                    100
		*/

		temp = abs(amod-imod) * 100;
		temp_percentage = bosa->updatethreshold[OPTIC_MOD] * imod;

		if (temp > temp_percentage) {
			ret = optic_mpd_mod_set ( p_ctrl, imod );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else
			return OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return ret;
}


/**
	GPONSW-593
	This function is a workaround in case BIAS current drops below
	"ResetThreshold_Bias" limit from goi_config
	(add OPTIC_DUALLOOP_ZERO_P0INC fine DAC steps to P0 DAC in monitor path)
*/
enum optic_errorcode optic_mpd_p0_correct ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	p_ctrl->calibrate.digit_codeword_p0 =
		(int16_t) (p_ctrl->calibrate.digit_codeword_p0 + OPTIC_DUALLOOP_ZERO_P0INC);
	ret = optic_mpd_codeword_set ( p_ctrl, true);

	IFXOS_MutexRelease (&p_ctrl->access.dac_lock);

	return ret;
}

/**
	update Ibias/Imod lookup table entry dependent of difference between
	actual bias/mod and configured Ibias/Imod
	(for given temperature and power level) - according learn
	threshold setting
*/
enum optic_errorcode optic_mpd_biasmod_learn ( struct optic_control *p_ctrl,
					       const enum optic_current_type
					       type,
					       bool *learn )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t temp_index = 0, ibias, imod;
	uint32_t temp, temp_percentage;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	struct optic_table_temperature_corr *table =
						p_ctrl->table_temperature_corr;

	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
					    cal->temperature_ext,
					    &temp_index );

	/* GPONSW-908, disable selflearning */
	if(bosa->learnthreshold[OPTIC_BIAS] > bosa->resetthreshold[OPTIC_BIAS] ||
	   bosa->learnthreshold[OPTIC_MOD] > bosa->resetthreshold[OPTIC_MOD] ) {
		*learn = false;
		return ret;
	}

	switch (type) {
	case OPTIC_BIAS:
		ibias = table[temp_index].ibiasimod.ibias[pl];

		/*
			abs (learn_value-ibias)      learn treshold
			-----------------------   =  ----------------
			        ibias                    100
		*/

		temp = abs(p_ctrl->calibrate.abias_average - ibias) * 100;
		temp_percentage = bosa->learnthreshold[OPTIC_BIAS] * ibias;

		if (learn != NULL)
			*learn = (temp > temp_percentage)? true : false;

		break;
	case OPTIC_MOD:
		imod = table[temp_index].ibiasimod.imod[pl];

		/*
			abs (learn_value - imod)      learn treshold
			-----------------------   =  ----------------
			        imod                      100
		*/

		temp = abs(p_ctrl->calibrate.amod_average - imod) * 100;
		temp_percentage = bosa->learnthreshold[OPTIC_MOD] * imod;

		if (learn != NULL)
			*learn = (temp > temp_percentage)? true : false;

		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return ret;
}


/**
	Calculate Bias (init) current to register value
	and write register.

	\param ibias - write bias current
*/
enum optic_errorcode optic_mpd_saturation_set ( struct optic_control *p_ctrl,
				                const uint16_t bias_sat,
				                const uint16_t mod_sat )
{
	enum optic_errorcode ret;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint16_t dbias_sat, dmod_sat, sf;

	ret = optic_calc_bias2reg ( fuses->gain_dac_bias,
				    bias_sat, &dbias_sat );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	if (p_ctrl->config.debug_mode != false)
		sf = p_ctrl->config.debug.scalefactor_mod;
	else
		sf = monitor->scalefactor_mod[powerlevel];

	ret = optic_calc_mod2reg ( fuses->gain_dac_drive,
				   sf,
				   mod_sat, &dmod_sat );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_saturation_write ( dbias_sat, dmod_sat );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	return OPTIC_STATUS_OK;
}



/**
	Calculate Bias (init) current to register value
	and write register.

	\param ibias - write bias current
*/
enum optic_errorcode optic_mpd_bias_set ( struct optic_control *p_ctrl,
				          const uint16_t ibias )
{
	enum optic_errorcode ret;
	uint16_t dbias;

	ret = optic_calc_bias2reg ( p_ctrl->config.fuses.gain_dac_bias,
				    ibias, &dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_bias_write ( dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.dbias = dbias;

	return OPTIC_STATUS_OK;
}
enum optic_errorcode optic_mpd_biaslowsat_update ( struct optic_control *p_ctrl )
{
	static uint16_t biaslowsat_temp_old;
	uint16_t temp_index = 0;
	uint16_t temp_ext;
	uint32_t ibias;
	enum optic_errorcode ret;

	ret = optic_rangecheck_etemp_corr ( &(p_ctrl->config.range),
	                                    p_ctrl->calibrate.temperature_ext,
	                                    &temp_index );

	temp_ext = p_ctrl->calibrate.temperature_ext;
	if (biaslowsat_temp_old == temp_ext)
		return OPTIC_STATUS_OK;

	ibias = p_ctrl->table_temperature_corr[temp_index].ibiasimod.ibias
						[p_ctrl->calibrate.powerlevel];

	ibias = optic_div_round_u32 ( ibias *
			p_ctrl->config.bosa.resetthreshold[OPTIC_BIAS], 100, &ret );
	biaslowsat_temp_old = temp_ext;
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ibias = optic_div_round_u32 ( ibias * 90, 100, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return optic_mpd_biaslowsat_set ( p_ctrl, (uint16_t) ibias );
}


enum optic_errorcode optic_mpd_biaslowsat_set ( struct optic_control *p_ctrl,
				          const uint16_t ibias )
{
	enum optic_errorcode ret;
	uint16_t dbias;

	ret = optic_calc_bias2reg ( p_ctrl->config.fuses.gain_dac_bias,
				    ibias, &dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_biaslowsat_write ( dbias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.dbias = dbias;

	return OPTIC_STATUS_OK;
}


/**
	read bias current

	\param init - select reading init or current bias current
	\param mod - read bias current
*/
enum optic_errorcode optic_mpd_bias_get ( struct optic_control *p_ctrl,
					  const bool init,
					  uint16_t *bias )
{
	enum optic_errorcode ret;
	uint16_t dbias;

	if (bias == NULL)
		return OPTIC_STATUS_ERR;

	if (init == true) {
		dbias = p_ctrl->calibrate.dbias;
	} else {
		if (p_ctrl->state.interrupts.tx_p0_interburst_alarm == false) {
			ret = optic_ll_mpd_bias_read ( &dbias );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else {
			*bias = 0;
			return OPTIC_STATUS_OK;
		}
	}

	ret = optic_calc_reg2bias ( p_ctrl->config.fuses.gain_dac_bias,
				    OPTIC_CALC_BIASMAX,
				    dbias, bias );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	return OPTIC_STATUS_OK;
}

/**
	Calculate Modulation (init) current to register value
	and write register.

	\param imod - write modulation current
*/
enum optic_errorcode optic_mpd_mod_set ( struct optic_control *p_ctrl,
                                         const uint16_t imod )
{
	enum optic_errorcode ret;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint16_t dmod, sf;

	if (p_ctrl->config.debug_mode != false)
		sf = p_ctrl->config.debug.scalefactor_mod;
	else
		/* same unreachable powerlevel bound as in optic_mpd_saturation_set, dropped for the same
		   reason: optic_bosa_powerlevel_set is the only writer and it rejects >= 3 on both sides. */
		sf = monitor->scalefactor_mod[powerlevel];

	ret = optic_calc_mod2reg ( fuses->gain_dac_drive,
				   sf,
				   imod, &dmod );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	ret = optic_ll_mpd_mod_write ( dmod );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.dmod = dmod;

	return OPTIC_STATUS_OK;
}

/**
	read modulation current

	\param init - select reading init or current modulation current
	\param mod - read modulation current
*/
enum optic_errorcode optic_mpd_mod_get ( struct optic_control *p_ctrl,
					 const bool init,
					 uint16_t *mod )
{
	enum optic_errorcode ret;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_fuses *fuses = &(p_ctrl->config.fuses);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	uint16_t dmod, sf;

	if (mod == NULL)
		return OPTIC_STATUS_ERR;

	if (init == true) {
		dmod = p_ctrl->calibrate.dmod;
	} else {
		if (p_ctrl->state.interrupts.tx_p0_interburst_alarm == false) {
			ret = optic_ll_mpd_mod_read ( &dmod );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else {
			*mod = 0;
			return OPTIC_STATUS_OK;
		}
	}

	if ((init == false) && (p_ctrl->config.debug_mode != false))
		sf = p_ctrl->config.debug.scalefactor_mod;
	else
		sf = monitor->scalefactor_mod[powerlevel];

	ret = optic_calc_reg2mod ( fuses->gain_dac_drive,
				   sf,
				   OPTIC_CALC_MODMAX,
				   dmod, mod );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	return OPTIC_STATUS_OK;
}


/**
	Sets the integration coefficient for Bias/Modulation.
*/
enum optic_errorcode optic_mpd_cint_set ( struct optic_control *p_ctrl,
					  const enum optic_current_type type,
                                          const uint8_t intcoeff )
{
	enum optic_errorcode ret;
	uint16_t saturation;

	if (intcoeff > 10)
		return OPTIC_STATUS_OK;
	saturation = 1 << (10 - intcoeff);
	if (saturation > 32)
		saturation = 32;

	ret = optic_ll_mpd_cint_set ( type, intcoeff, saturation );
	if (ret != OPTIC_STATUS_OK)
	 	return ret;

	p_ctrl->calibrate.intcoeff[type] = intcoeff;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_mpd_integration ( struct optic_control *p_ctrl,
					     const enum optic_current_type type,
					     bool *learn )
{
	enum optic_errorcode ret;

	if (p_ctrl->calibrate.stable[type] == true) {
		/* integration coefficient increasable ? */
		if (p_ctrl->calibrate.intcoeff[type] <
		    p_ctrl->config.range.intcoeff_max[type]) {
			ret = optic_mpd_cint_set ( p_ctrl, type,
					p_ctrl->calibrate.intcoeff[type] + 1 );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		} else {
			/* Abias/Amod <-> LUT (learn -> LUT): TRY to learn, if the
			   learn thresholds are exceeded */
			ret = optic_mpd_biasmod_learn ( p_ctrl, type, learn );
			if (ret != OPTIC_STATUS_OK)
				return OPTIC_STATUS_MPD_LEARN_REPORTED;
		}
	} else {
		/* integration coefficient decreasable ? */
		if (p_ctrl->calibrate.intcoeff[type] >
		    p_ctrl->config.bosa.intcoeff_init[type]) {
			ret = optic_mpd_cint_set ( p_ctrl, type,
					p_ctrl->calibrate.intcoeff[type] - 1 );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_mpd_loopmode ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	uint16_t relatch = 0;
	uint16_t temp, temp_index = 0;
	uint16_t ibias, imod;

	switch (bosa->loop_mode) {
	case OPTIC_BOSA_NOLOOP:
	case OPTIC_BOSA_OPENLOOP:
		if (optic_ll_mpd_bias_read ( &relatch ) == OPTIC_STATUS_OK)
			(void) optic_ll_mpd_bias_write ( relatch );
		if (optic_ll_mpd_mod_read ( &relatch ) == OPTIC_STATUS_OK)
			(void) optic_ll_mpd_mod_write ( relatch );

		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor),
					      p_ctrl->calibrate.loopmode,
					      OPTIC_LOOPMODE_INTERBURST,
					      OPTIC_LOOPMODE_INTERBURST );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		if ((cal->intcoeff[OPTIC_BIAS] != 0) ||
		    (cal->intcoeff[OPTIC_MOD] != 0)) {
			if (cal->intcoeff[OPTIC_BIAS] < 11) {
				ret = optic_mpd_cint_set ( p_ctrl, OPTIC_BIAS,
							   cal->intcoeff[OPTIC_BIAS] );
				if (ret != OPTIC_STATUS_OK)
					return ret;
			}
			if (cal->intcoeff[OPTIC_MOD] < 11) {
				ret = optic_mpd_cint_set ( p_ctrl, OPTIC_MOD,
							   cal->intcoeff[OPTIC_MOD] );
				if (ret != OPTIC_STATUS_OK)
					return ret;
			}
		}
		break;
	case OPTIC_BOSA_DUALLOOP:
		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor),
					      p_ctrl->calibrate.loopmode,
					      OPTIC_LOOPMODE_DUALLOOP,
					      OPTIC_LOOPMODE_DUALLOOP );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		if (bosa->intcoeff_init[OPTIC_BIAS] < 11) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_BIAS,
						   bosa->intcoeff_init[OPTIC_BIAS] );
			if ( ret != OPTIC_STATUS_OK)
				return ret;
		}
		if (bosa->intcoeff_init[OPTIC_MOD] < 11) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_MOD,
						   bosa->intcoeff_init[OPTIC_MOD] );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
		break;
	case OPTIC_BOSA_COMBILOOP:
		if (optic_ll_mpd_bias_read ( &relatch ) == OPTIC_STATUS_OK)
			(void) optic_ll_mpd_bias_write ( relatch );

		ret = optic_ll_mpd_loop_set ( &(p_ctrl->config.monitor),
					      p_ctrl->calibrate.loopmode,
					      OPTIC_LOOPMODE_INTERBURST,
					      OPTIC_LOOPMODE_DUALLOOP );
		if ( ret != OPTIC_STATUS_OK)
			return ret;

		if ((cal->intcoeff[OPTIC_BIAS] >= 1) &&
		    (cal->intcoeff[OPTIC_BIAS] <= 10)) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_BIAS,
						   cal->intcoeff[OPTIC_BIAS] );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
		if (bosa->intcoeff_init[OPTIC_MOD] < 11) {
			ret = optic_mpd_cint_set ( p_ctrl, OPTIC_MOD,
						   bosa->intcoeff_init[OPTIC_MOD] );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
		break;
	}

	if (p_ctrl->state.current_state == OPTIC_STATE_RUN) {
		temp = cal->temperature_ext;
	} else {
		temp = (uint16_t) optic_shift_u32 ( p_ctrl->config.temp_ref,
						    OPTIC_FLOAT2INTSHIFT_TEMPERATURE,
						    &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	/* return DISCARDED on purpose — see the header block */
	(void) optic_rangecheck_etemp_corr ( &(p_ctrl->config.range), temp, &temp_index );

	if (p_ctrl->table_temperature_corr == NULL)
		return ret;

	ibias = p_ctrl->table_temperature_corr[temp_index].ibiasimod.ibias
			[cal->powerlevel];
	imod  = p_ctrl->table_temperature_corr[temp_index].ibiasimod.imod
			[cal->powerlevel];

	if (ibias != 0) {
		ret = optic_mpd_bias_set ( p_ctrl, ibias );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	if (imod != 0)
		ret = optic_mpd_mod_set ( p_ctrl, imod );

	return ret;
}

enum optic_errorcode optic_mpd_tia_offset_set ( struct optic_control *p_ctrl,
						const enum optic_gainbank
						gainbank )
{
	enum optic_errorcode ret;
	struct optic_calibrate *cal= &(p_ctrl->calibrate);
	int16_t dac_offset_tia_coarse, dac_offset_tia_fine;

	if (p_ctrl->config.debug_mode == true) {
		dac_offset_tia_coarse = cal->dbg_dac_offset_tia_c;
		dac_offset_tia_fine = cal->dbg_dac_offset_tia_f;
	} else {
		dac_offset_tia_coarse = cal->dac_offset_tia_c[gainbank];
		dac_offset_tia_fine = cal->dac_offset_tia_f[gainbank];
	}

	ret =  optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET,
				      dac_offset_tia_coarse,
				      dac_offset_tia_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;


	return ret;
}

/* ------------------------------------------------------------------------- */

enum optic_errorcode mpd_param_set ( struct optic_device *p_dev,
				     struct optic_mpd_param *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	p_ctrl->mpd_comp_reads = param->comp_reads;
	p_ctrl->calibrate.mpd_settle = (uint8_t) (param->comp_reads & 0xff);

	return OPTIC_STATUS_OK;
}

const struct optic_entry mpd_function_table[OPTIC_MPD_MAX] =
{
/*  0 */  TE1in  (FIO_MPD_CFG_SET,     sizeof(struct optic_mpd_config),         mpd_cfg_set),
/*  1 */  TE1out (FIO_MPD_CFG_GET,     sizeof(struct optic_mpd_config),         mpd_cfg_get),
/*  2 */  TE1out (FIO_MPD_TRACE_GET,   sizeof(struct optic_mpd_trace),          mpd_trace_get),
/*  3 */  TE1in  (FIO_MPD_PARAM_SET,   sizeof(struct optic_mpd_param),          mpd_param_set),
};

/*! @} */

/*! @} */
