/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, MPD Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_MPD_INTERNAL MPD Interface - Internal
   @{
*/

#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_register.h"
#include "drv_optic_calc.h"
#include "drv_optic_ll_bert.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_reg_pma.h"
#include "drv_optic_reg_pma_inttx.h"

/* dual loop default values */
#define DEFAULT_DUAL_LOOP_MIN_AZ	15
#define DEFAULT_DUAL_LOOP_MIN_DET_BITS	1
#define DEFAULT_DUAL_LOOP_CAPTURE_WIDTH 0x7
#define DEFAULT_DUAL_LOOP_CAPTURE_DELAY 0x3
#define DEFAULT_DUAL_LOOP_AZ_DELAY	0x1

#define OPTIC_BFD_DATA_DELAY_DATA_DELAY 0
#define OPTIC_BFD_DATA_DELAY_BURST_CUT_A21 6
#define OPTIC_BFD_DATA_DELAY_BURST_CUT_OFFSET_A21 2

#define PMA_P0_DUAL_LOOP_P0_CALIB 0x80000000
#define PMA_P1_DUAL_LOOP_P1_CALIB 0x80000000

/**
	Initilized MPD module

	Note: All MPD DAC accessing routines have to block access via dac_lock!
*/
enum optic_errorcode optic_ll_mpd_init ( const struct optic_config_monitor
					 *monitor,
					 const enum optic_bosa_loop_mode
					 loop_mode)
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_errorcode dret;
	uint32_t reg;	/* mod_thr/bias_thr removed: unused */

	pma_w32 ( 0, gpon_bfd_slice_pdi_dual_loop_mod_status );
	pma_w32 ( 0, gpon_bfd_slice_pdi_dual_loop_bias_status );

#define OPTIC_MPD_DUAL_LOOP_PRESET_OLDCAL  0x001E31DAu
#define OPTIC_MPD_DUAL_LOOP_PRESET_DEFAULT 0x000270DEu
	reg = (monitor->old_cal_dualloop_reg == OPTIC_ENABLE) ?
	       OPTIC_MPD_DUAL_LOOP_PRESET_OLDCAL :
	       OPTIC_MPD_DUAL_LOOP_PRESET_DEFAULT;

	pma_w32 ( reg, gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32 ( reg, gpon_bfd_slice_pdi_p1_dual_loop );

	pma_w32 ( OPTIC_BFD_DATA_DELAY_DATA_DELAY |
		  (OPTIC_BFD_DATA_DELAY_BURST_CUT_A21 <<
		   OPTIC_BFD_DATA_DELAY_BURST_CUT_OFFSET_A21),
		  gpon_bfd_slice_pdi_data_delay );

        /* configure the regulation speed parameters */
	reg = /* PMA_LOOP_REGULATION_BIAS_MOD_COMP | */
	      ((256 << PMA_LOOP_REGULATION_BIAS_C_SAT_OFFSET) &
	               PMA_LOOP_REGULATION_BIAS_C_SAT_MASK) |
	      ((4 << PMA_LOOP_REGULATION_BIAS_C_ALPHA_OFFSET) &
		     PMA_LOOP_REGULATION_BIAS_C_ALPHA_MASK) |
	      ((32 << PMA_LOOP_REGULATION_BIAS_C_FAST_OFFSET) &
	              PMA_LOOP_REGULATION_BIAS_C_FAST_MASK);

	if (loop_mode == OPTIC_BOSA_DUALLOOP) {
		reg |= ((1 << PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_OFFSET) &
			      PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK);
	}

	pma_w32 ( reg, gpon_bfd_slice_pdi_loop_regulation_bias );

	reg = /* PMA_LOOP_REGULATION_MODULATION_RESERVED | */
	      ((256 << PMA_LOOP_REGULATION_MODULATION_C_SAT_OFFSET) &
	               PMA_LOOP_REGULATION_MODULATION_C_SAT_MASK) |
	      ((4 << PMA_LOOP_REGULATION_MODULATION_C_ALPHA_OFFSET) &
		     PMA_LOOP_REGULATION_MODULATION_C_ALPHA_MASK) |
	      ((32 << PMA_LOOP_REGULATION_MODULATION_C_FAST_OFFSET) &
	              PMA_LOOP_REGULATION_MODULATION_C_FAST_MASK);

	if (loop_mode == OPTIC_BOSA_DUALLOOP) {
		reg |= ((1 <<
			PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_OFFSET) &
			PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK);
	}

	pma_w32 ( reg, gpon_bfd_slice_pdi_loop_regulation_modulation );


	/* force to power up 1mA bias & modulation current DAC */
	reg = ((0x0
	        << PMA_POWERSAVE_BIAS_PD_OFFSET) &
		   PMA_POWERSAVE_BIAS_PD_MASK) |
	      ((0x0
	        << PMA_POWERSAVE_MODULATION_PD_OFFSET) &
		   PMA_POWERSAVE_MODULATION_PD_MASK) |
	      ((monitor->powersave == OPTIC_ENABLE)?
	       PMA_POWERSAVE_POWER_UP_EN : PMA_POWERSAVE_POWER_UP_OVR);
	pma_w32 ( reg, gpon_bfd_slice_pdi_powersave );

	reg = ((3 << PMA_DAC_CTRL_BIAS_EN_OFFSET) &
	             PMA_DAC_CTRL_BIAS_EN_MASK) |
	      ((3 << PMA_DAC_CTRL_MODULATION_EN_OFFSET) &
	             PMA_DAC_CTRL_MODULATION_EN_MASK);
	pma_w32 ( reg, gpon_bfd_slice_pdi_dac_ctrl );



	pma_w32 ( PMA_P0_DATAPATH_P0_FLIP, gpon_bfd_slice_pdi_p0_datapath );
	pma_w32 ( PMA_P1_DATAPATH_P1_FLIP, gpon_bfd_slice_pdi_p1_datapath );
	optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, 1, 1 );
	dret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, 0, 0 );
	if (dret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_WRN("%s: MPD offset DAC set failed! (%d)",
				__func__, dret);
	optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 1, 1 );
	dret = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 0, 0 );
	if (dret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_WRN("%s: P0 level DAC set failed! (%d)",
				__func__, dret);
	optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 1, 1 );
	dret = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 0, 0 );
	if (dret != OPTIC_STATUS_OK)
		OPTIC_DEBUG_WRN("%s: P1 level DAC set failed! (%d)",
				__func__, dret);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_MPD == ACTIVE))
	optic_ll_mpd_dump ();
#endif

	return ret;
}

enum optic_errorcode optic_ll_mpd_exit ( const uint32_t dualloop_sel )
{
	enum optic_errorcode ret, r;
	const uint32_t reg = (dualloop_sel == 1) ?
			     OPTIC_MPD_DUAL_LOOP_PRESET_OLDCAL :
			     OPTIC_MPD_DUAL_LOOP_PRESET_DEFAULT;

	pma_w32 ( reg, gpon_bfd_slice_pdi_p0_dual_loop );		/* +0x1b8 */
	pma_w32 ( reg, gpon_bfd_slice_pdi_p1_dual_loop );		/* +0x1c0 */
	pma_w32 ( LOOP_REGULATION_BIAS_RESET,
		  gpon_bfd_slice_pdi_loop_regulation_bias );		/* +0x1a0 */
	pma_w32 ( LOOP_REGULATION_MODULATION_RESET,
	          gpon_bfd_slice_pdi_loop_regulation_modulation );	/* +0x1a4 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_comparepattern );		/* +0x1c4 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_powersave );			/* +0x1d4 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_dac_ctrl );			/* +0x1e4 */

	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, 0, 0 );
	r = optic_ll_mpd_dac_set ( OPTIC_DAC_P0_LEVEL, 0, 0 );
	if (r != OPTIC_STATUS_OK)
		ret = r;
	r = optic_ll_mpd_dac_set ( OPTIC_DAC_P1_LEVEL, 0, 0 );
	if (r != OPTIC_STATUS_OK)
		ret = r;

	pma_w32 ( 1, gpon_bfd_slice_pdi_dual_loop_mod_init );		/* +0x190 */
	pma_w32 ( 1, gpon_bfd_slice_pdi_dual_loop_bias_init );		/* +0x194 */
	pma_w32 ( 0, gpon_bfd_slice_pdi_gain_ctrl );			/* +0x1e8 */

	return ret;
}
#if 0
enum optic_errorcode optic_ll_mpd_level_get ( const enum optic_search_type type,
					      int16_t *level )
{
	uint32_t reg;
	switch (type) {
	case OPTIC_SEARCH_OFFSET_COARSE:
		reg=pma_r32 (gpon_bfd_slice_pdi_tiaoffset);
		reg=(reg&PMA_TIAOFFSET_OFFSETCOARSE_MASK)>>PMA_TIAOFFSET_OFFSETCOARSE_OFFSET;
		break;
	case OPTIC_SEARCH_OFFSET_FINE:
		reg=pma_r32 (gpon_bfd_slice_pdi_tiaoffset);
		reg=(reg&PMA_TIAOFFSET_OFFSETFINE_MASK)>>PMA_TIAOFFSET_OFFSETFINE_OFFSET;
		break;
	case OPTIC_SEARCH_P0_COARSE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p0level);
		reg=(reg&PMA_P0LEVEL_LEVELCOARSE_MASK)>>PMA_P0LEVEL_LEVELCOARSE_OFFSET;
		break;
	case OPTIC_SEARCH_P0_FINE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p0level);
		reg=(reg&PMA_P0LEVEL_LEVELFINE_MASK)>>PMA_P0LEVEL_LEVELFINE_OFFSET;
		break;
	case OPTIC_SEARCH_P1_COARSE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p1level);
		reg=(reg&PMA_P1LEVEL_LEVELCOARSE_MASK)>>PMA_P1LEVEL_LEVELCOARSE_OFFSET;
		break;
	case OPTIC_SEARCH_P1_FINE:
		reg=pma_r32 (gpon_bfd_slice_pdi_p1level);
		reg=(reg&PMA_P1LEVEL_LEVELFINE_MASK)>>PMA_P1LEVEL_LEVELFINE_OFFSET;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}
	if (reg & 0x100)
		*level =-abs(reg & 0xff);
	else
		*level = abs(reg & 0xff);

	return OPTIC_STATUS_OK;
}
#endif


enum optic_errorcode optic_ll_mpd_disable_powersave(void) {
	/* set MPD to no power save, part of GPONSW-593,
	 * just in case via CLI powersave was enabled */
	pma_w32 ( 0, gpon_bfd_slice_pdi_p0_bfd_powersave );
	pma_w32 ( 0, gpon_bfd_slice_pdi_p1_bfd_powersave );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_loop_set ( const struct optic_config_monitor
					     *monitor,
					     enum optic_loop_mode *loopmode,
					     const enum optic_loop_mode
					     loopmode_p0,
					     const enum optic_loop_mode
					     loopmode_p1 )
{

	(void) monitor;

	switch (loopmode_p0) {
	case OPTIC_LOOPMODE_INTRABURST:
	case OPTIC_LOOPMODE_INTERBURST:
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, (0 <<
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_OFFSET) &
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK,
			       gpon_bfd_slice_pdi_loop_regulation_bias );
		break;
	case OPTIC_LOOPMODE_DUALLOOP:
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, (1 <<
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_OFFSET) &
		               PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK,
			       gpon_bfd_slice_pdi_loop_regulation_bias );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	switch (loopmode_p1) {
	case OPTIC_LOOPMODE_INTRABURST:
	case OPTIC_LOOPMODE_INTERBURST:
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		        (0 <<PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_OFFSET)
			& PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
			gpon_bfd_slice_pdi_loop_regulation_modulation );
		break;
	case OPTIC_LOOPMODE_DUALLOOP:
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
			(1 <<PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_OFFSET)
			& PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
			gpon_bfd_slice_pdi_loop_regulation_modulation );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}
	loopmode[0] = loopmode_p0;
	loopmode[1] = loopmode_p1;

    	return OPTIC_STATUS_OK;
}

/**
	Sets the integration coefficient for Bias/Modulation.
*/
enum optic_errorcode optic_ll_mpd_cint_set ( const enum optic_current_type
                                             type,
                                             const uint8_t intcoeff,
                                             const uint16_t saturation )
{
	uint32_t reg;

	switch (type) {
	case OPTIC_BIAS:
		reg = ((intcoeff << PMA_LOOP_REGULATION_BIAS_C_INT_OFFSET_A21) &
				    PMA_LOOP_REGULATION_BIAS_C_INT_MASK_A21) |
		      ((saturation << PMA_LOOP_REGULATION_BIAS_C_SAT_OFFSET) &
		                      PMA_LOOP_REGULATION_BIAS_C_SAT_MASK_A21);

		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_C_INT_MASK_A21 |
		               PMA_LOOP_REGULATION_BIAS_C_SAT_MASK_A21, reg,
			       gpon_bfd_slice_pdi_loop_regulation_bias );
		break;
	case OPTIC_MOD:
		reg = ((intcoeff <<
				PMA_LOOP_REGULATION_MODULATION_C_INT_OFFSET_A21) &
				PMA_LOOP_REGULATION_MODULATION_C_INT_MASK_A21) |
		      ((saturation <<
		      		PMA_LOOP_REGULATION_MODULATION_C_SAT_OFFSET) &
				PMA_LOOP_REGULATION_MODULATION_C_SAT_MASK_A21);

		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_C_INT_MASK_A21 |
		               PMA_LOOP_REGULATION_MODULATION_C_SAT_MASK_A21, reg,
			       gpon_bfd_slice_pdi_loop_regulation_modulation );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/**
	Sets the DAC values coarse/fine for TIA offset and P0 / P1 level DAC.

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is not done in this routine - so all calling routines
	      have to care about!
*/
enum optic_errorcode optic_ll_mpd_cf_code ( const int16_t coarse,
                                            const int16_t fine,
                                            const struct optic_ll_mpd_dac_layout
                                            *layout,
                                            uint32_t *code )
{
	int32_t c = coarse;
	int32_t f = fine;
	uint32_t mag_c = abs (c);
	uint32_t mag_f = abs (f);
	uint32_t sign = 0;

	if (c < 0) {
		sign = 1u << layout->coarse_sign_bit;
		if (f == 0)
			sign |= 1u << layout->fine_sign_bit;
	}
	if (f < 0) {
		sign |= 1u << layout->fine_sign_bit;
		if (c == 0)
			sign |= 1u << layout->coarse_sign_bit;
	}

	if ((mag_c >= 0x100) || (mag_f >= 0x100)) {
		OPTIC_DEBUG_ERR("%s: out of limits! (coarse=%d fine=%d)",
		                __func__, c, f);
		return OPTIC_STATUS_INVAL;
	}

	*code = (mag_f << layout->fine_shift) |
	        (mag_c << layout->coarse_shift) | sign;

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode optic_ll_mpd_cfratio_code ( const int16_t level,
                                                        const uint16_t cfratio,
                                                        const struct
                                                        optic_ll_mpd_dac_layout
                                                        *layout,
                                                        uint32_t *code )
{
	int32_t l = level;
	uint32_t mag;
	uint32_t sign = 0;
	uint32_t q, p, r, fine;
	enum optic_errorcode ret;

	if (l < 0) {
		sign = (1u << layout->fine_sign_bit) |
		       (1u << layout->coarse_sign_bit);
		mag = (uint32_t) (-l);
	} else {
		mag = (uint32_t) l;
	}

	q = optic_shift_u32 ( mag, 9, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (cfratio == 0)
		return OPTIC_STATUS_ERR;

	q = q / cfratio;
	if (q >= 0x100)
		q = 0xff;

	p = optic_mult_u32 ( q, cfratio, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	r = optic_div_round_u32 ( p, 0x200, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	fine = mag - (r & 0xffff);
	if (fine >= 0x100)
		fine = 0xff;

	*code = (q << layout->coarse_shift) | sign |
	        (fine << layout->fine_shift);

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode optic_ll_mpd_duty_measure ( const struct
                                                        optic_ll_mpd_dac_layout
                                                        *layout,
                                                        const int16_t rounds,
                                                        const uint32_t code,
                                                        uint8_t *result )
{
	uint32_t *code_reg = (uint32_t *) layout->code_reg;
	uint32_t *stat_reg = (uint32_t *) layout->status_reg; /* see the patch header */
	uint32_t last, cur, reg;
	uint32_t p, v;
	int32_t i;
	uint8_t k, hits, budget;
	enum optic_errorcode ret;

#ifdef __KERNEL__
	cond_resched ();
#endif

	last = ((reg_r32 ( stat_reg ) & layout->change_mask) >>
	        layout->change_shift) & 0xffff;

	reg_w32 ( code, code_reg );

	*result = 0;

	for (i = 0; i < (int32_t) rounds; i++) {
		hits = 0;
		for (k = 5; k != 0; k--) {
			reg = reg_r32 ( stat_reg );
			budget = 0xff;
			for (;;) {
				cur = ((reg & layout->change_mask) >>
				       layout->change_shift) & 0xffff;
				budget--;
				if (cur != last)
					break;
				if (budget == 0)
					return OPTIC_STATUS_MPD_COMPTIMEOUT;
				optic_udelay ( 1 );
				reg = reg_r32 ( stat_reg );
			}

			if ((((reg & layout->comp_mask) >>
			      layout->comp_shift) & 0xffff) != 0)
				hits++;
		}

		if (hits >= 3)
			(*result)++;

		last = cur;
	}

	p = optic_mult_u32 ( *result, 0xff, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	v = optic_div_round_u32 ( p, (uint32_t) rounds, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*result = (uint8_t) (v & 0xff);

	if (layout->invert == 0)
		*result = (uint8_t) ~(*result);

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_level_search_fine ( const struct
                                                      optic_ll_mpd_dac_layout
                                                      *layout,
                                                      const uint32_t cfratio_sel,
                                                      const int16_t coarse,
                                                      const uint16_t weight,
                                                      const int16_t max_index,
                                                      const int16_t start_index,
                                                      const uint8_t settle,
                                                      int16_t *out_index )
{
	int32_t a = coarse;
	uint16_t n1 = (uint16_t) (weight + 1);
	int16_t eff = 32;
	uint16_t cfratio = (uint16_t) cfratio_sel;
	int32_t limit;
	int32_t idx;
	int32_t lo = 0;
	int32_t armed = 0;
	uint32_t avg = 0;
	uint32_t prod, num, v;
	uint32_t code;
	uint8_t sample;
	enum optic_errorcode ret;

	/* settle == 0 keeps the default of 32. */
	if (settle != 0)
		eff = (int16_t) settle;

	if (abs (a) >= 0x100)
		OPTIC_DEBUG_ERR("%s,%d: invalid coarse: %d)", __func__,
		                499, a);

	*out_index = start_index;
	limit = (int32_t) max_index + (int32_t) (int16_t) n1;
	idx = start_index;

	while (idx <= limit) {
		prod = optic_mult_u32 ( weight, avg, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		idx = *out_index;

		if (max_index < idx) {
			num = prod + 0xff;
		} else {
			if (cfratio_sel == 0)
				ret = optic_ll_mpd_cf_code ( coarse,
				                             (int16_t) idx,
				                             layout, &code );
			else
				ret = optic_ll_mpd_cfratio_code ( (int16_t) idx,
				                                  cfratio,
				                                  layout, &code );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			ret = optic_ll_mpd_duty_measure ( layout, eff, code,
			                                  &sample );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			num = prod + sample;
		}

		v = optic_div_round_u32 ( num, n1, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		avg = v & 0xff;

		if (armed == 0) {
			if (avg >= 0x66) {
				lo = *out_index;
				armed = 1;
			}
		} else {
			if (avg >= 0x9a) {
				int32_t mid = (int32_t) *out_index - 1 + lo;

				/* rounds TOWARD ZERO — not >>1 */
				mid = mid / 2;
				*out_index = (int16_t) (mid - (int32_t) n1);
				return OPTIC_STATUS_OK;
			}
			armed = 1;
		}

		*out_index = (int16_t) (*out_index + 1);
		idx = *out_index;
	}

	OPTIC_DEBUG_ERR("%s,%d: no level found (p_level=%d level=%d)",
	                __func__, 553, layout->cfr_sel, idx);

	return OPTIC_STATUS_MPD_LEVEL_NOT_FOUND;
}

static enum optic_errorcode optic_ll_mpd_layout_build ( const uint32_t ch,
                                                        const uint32_t sel,
                                                        struct optic_ll_mpd_dac_layout
                                                        *layout )
{
	layout->coarse_shift   = 0;
	layout->coarse_sign_bit = 8;
	layout->fine_shift     = 9;
	layout->fine_sign_bit  = 0x11;

	switch (ch) {
	case 0:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_tiaoffset;
		layout->comp_mask    = 0x1f;
		layout->comp_shift   = 0;
		layout->change_mask  = 0x7fe0;
		layout->change_shift = 5;
		layout->cfr_sel      = 0;
		layout->invert       = 0;
		break;
	case 1:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_tiaoffset;
		layout->comp_mask    = 0xf8000;
		layout->comp_shift   = 15;
		layout->change_mask  = 0x3ff00000;
		layout->change_shift = 20;
		layout->cfr_sel      = 0;
		layout->invert       = 1;
		break;
	case 2:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_p0level;
		layout->comp_mask    = 0x1f;
		layout->comp_shift   = 0;
		layout->change_mask  = 0x7fe0;
		layout->change_shift = 5;
		layout->cfr_sel      = 0;
		layout->invert       = 1;
		break;
	case 3:
		layout->code_reg     = (void *) &pma->gpon_bfd_slice_pdi_p1level;
		layout->comp_mask    = 0xf8000;
		layout->comp_shift   = 15;
		layout->change_mask  = 0x3ff00000;
		layout->change_shift = 20;
		layout->cfr_sel      = 1;
		layout->invert       = 0;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	if (sel == 1)
		layout->status_reg =
			(void *) &pma->gpon_bfd_slice_pdi_comparator_statusib;
	else if (sel == 0)
		layout->status_reg =
			(void *) &pma->gpon_bfd_slice_pdi_comparator_status;
	else
		return OPTIC_STATUS_POOR;

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode optic_ll_mpd_probe ( const struct optic_ll_mpd_dac_layout *layout,
                                                 const int16_t level,
                                                 const uint16_t cfratio,
                                                 const int16_t rounds,
                                                 uint8_t *duty )
{
	uint32_t code;
	enum optic_errorcode ret;

	ret = optic_ll_mpd_cfratio_code ( level, cfratio, layout, &code );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return optic_ll_mpd_duty_measure ( layout, rounds, code, duty );
}

enum optic_errorcode optic_ll_mpd_level_find ( const uint32_t sel,
                                               const uint32_t ch,
                                               const uint32_t cfratio,
                                               const uint32_t steps,
                                               const uint8_t settle,
                                               const uint32_t quiet,
                                               int16_t *level )
{
	struct optic_ll_mpd_dac_layout layout;
	enum optic_debug_levels lvl;
	int16_t result[3];
	int32_t max_level;
	uint16_t cfr = (uint16_t) cfratio;
	uint16_t step = (uint16_t) steps;
	uint8_t duty_neg = 0, duty_pos = 0, duty = 0;
	enum optic_errorcode ret;
	uint32_t pass;

	ret = optic_ll_mpd_layout_build ( ch, sel, &layout );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* 🔴 ours: a zero cfratio is refused up front (the vendor's driver divides by it). */
	if (cfr == 0) {
		OPTIC_DEBUG_ERR("%s: cfratio is 0 — refusing (the vendor's driver would divide by it)",
		                __func__);
		return OPTIC_STATUS_ERR;
	}

	max_level = (int32_t) (int16_t) ((uint16_t)
	            ((((cfratio * 255) >> 9) + 255) & 0xffff));

	/* B3/B4 — the two fixed extreme probes, rounds 5 each. */
	ret = optic_ll_mpd_probe ( &layout, (int16_t) (-max_level), cfr, 5, &duty_neg );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_probe ( &layout, (int16_t) max_level, cfr, 5, &duty_pos );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* arg6 != 0 DOWNGRADES to WRN — inverted relative to intuition, see the header. */
	lvl = (quiet != 0) ? OPTIC_DBG_WRN : OPTIC_DBG_ERR;

	/* B5 */
	if ((duty_neg >= 179) && (duty_pos >= 179)) {
		optic_debug_print ( lvl, "%s: level too low for comparator", __func__ );
		optic_debug_print ( lvl, "dac_id = %d level = %d / %d",
		                    (int) ch, (int) duty_neg, (int) duty_pos );
		return OPTIC_STATUS_MPD_LEVEL_TOO_LOW;
	}
	/* B6 */
	if ((duty_neg < 77) && (duty_pos < 77)) {
		optic_debug_print ( lvl, "%s: level too high for comparator", __func__ );
		optic_debug_print ( lvl, "dac_id = %d level = %d / %d",
		                    (int) ch, (int) duty_neg, (int) duty_pos );
		return OPTIC_STATUS_MPD_LEVEL_TOO_HIGH;
	}
	/* B7 — comparator polarity inverted.  Literal -1, and NO print. */
	if ((duty_neg >= 179) && (duty_pos < 77))
		return OPTIC_STATUS_ERR;

	for (pass = 0; pass < 3; pass++) {
		int32_t lo = -max_level;
		int32_t hi = max_level;
		/* m10 == 1 (channel 3 only) starts at the LOWER golden point. */
		int32_t k = (layout.cfr_sel == 1) ? 782 : 1266;
		int32_t stagnation = 0;
		int32_t probe;
		int32_t span;
		int16_t found;
		bool recheck_hi = false, recheck_lo = false;
		bool grown_hi = false, grown_lo = false;
		uint32_t rounds_guard = 0;

		span = (int32_t) (uint16_t) (hi - lo);

		while ((span > (int32_t) (2 * step)) && (stagnation < 4)) {
			if (++rounds_guard > OPTIC_LL_LEVEL_FIND_MAX_ROUNDS)
				break;

			if (recheck_hi) {
				/* BRH — re-measure the HI bound, rounds 5. */
				ret = optic_ll_mpd_probe ( &layout, (int16_t) hi, cfr, 5,
				                           &duty );
				if (ret != OPTIC_STATUS_OK)
					return ret;
				if (duty < 229) {
					hi += step;
					if (hi > max_level)
						hi = max_level;
					grown_hi = true;
					recheck_lo = false;
				} else {
					if (grown_hi) {
						recheck_lo = true;  /* hand off to BRL */
						recheck_hi = false;
						hi += step;
						if (hi > max_level)
							hi = max_level;
					}
					hi -= step;   /* unconditional on both arms */
					if (recheck_lo)
						break;
				}
			} else if (recheck_lo) {
				/* BRL — the exact mirror, rounds 5. */
				ret = optic_ll_mpd_probe ( &layout, (int16_t) lo, cfr, 5,
				                           &duty );
				if (ret != OPTIC_STATUS_OK)
					return ret;
				if (duty >= 27) {
					lo -= step;
					if (lo < -max_level)
						lo = -max_level;
					grown_lo = true;
					recheck_hi = false;
				} else {
					if (grown_lo) {
						recheck_hi = true;  /* leave the bisection */
						lo -= step;
						if (lo < -max_level)
							lo = -max_level;
					}
					lo += step;   /* unconditional on both arms */
					if (recheck_hi)
						break;
				}
			} else {
				/* BP — the golden-section probe point. */
				int32_t delta = optic_mult_i32 ( k, span, &ret );

				if (ret != OPTIC_STATUS_OK)
					return ret;
				delta = optic_div_round_i32 ( delta, 2048, &ret );
				if (ret != OPTIC_STATUS_OK)
					return ret;
				probe = (int16_t) (((uint16_t) lo) + (uint16_t) delta);

				if (k < 1024) {
					/* BL — lower probe (rounds 3), then hi (rounds 5). */
					ret = optic_ll_mpd_probe ( &layout, (int16_t) probe,
					                           cfr, 3, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					stagnation++;
					if (duty < 128) {
						grown_lo = false;
						stagnation = 0;
					} else {
						probe = lo;  /* discard the probe */
					}

					ret = optic_ll_mpd_probe ( &layout, (int16_t) hi,
					                           cfr, 5, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					if (duty < 229) {
						hi += step;
						if (hi > max_level)
							hi = max_level;
						grown_hi = true;
					} else if (grown_hi) {
						recheck_lo = true;
						hi += step;
						if (hi > max_level)
							hi = max_level;
					}

					lo = probe;
					k = 1266;
					recheck_hi = false;
				} else {
					/* BU — upper probe (rounds 3), then lo (rounds 5). */
					ret = optic_ll_mpd_probe ( &layout, (int16_t) probe,
					                           cfr, 3, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					stagnation++;
					if (duty >= 128) {
						hi = probe;
						grown_hi = false;
						stagnation = 0;
					}

					ret = optic_ll_mpd_probe ( &layout, (int16_t) lo,
					                           cfr, 5, &duty );
					if (ret != OPTIC_STATUS_OK)
						return ret;
					if (duty >= 27) {
						lo -= step;
						if (lo < -max_level)
							lo = -max_level;
						grown_lo = true;
						recheck_hi = false;
					} else if (grown_lo) {
						recheck_hi = true;
						lo -= step;
						if (lo < -max_level)
							lo = -max_level;
					}

					/* the golden toggle: 1266 <-> 782 */
					k = (k != 1266) ? 1266 : 782;
					recheck_lo = false;
				}
			}

			span = (int32_t) (uint16_t) (hi - lo);
		}

		/* ---- phase 2: walk both bounds out, rounds 7 ---- */
		while (lo > -max_level) {
			int32_t next;

			ret = optic_ll_mpd_probe ( &layout, (int16_t) lo, cfr, 7, &duty );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			next = lo - step;
			if (next < -max_level)
				next = -max_level;
			if (duty < 27)
				break;
			lo = (int16_t) next;
		}

		while (hi < max_level) {
			int32_t next;

			ret = optic_ll_mpd_probe ( &layout, (int16_t) hi, cfr, 7, &duty );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			next = hi + step;
			if (next > max_level)
				next = max_level;
			if (duty >= 229)
				break;
			hi = (int16_t) next;
		}

		/* ---- BSF: one fine sweep over the widened bracket ---- */
		{
			int32_t start = lo - (int32_t) (2 * step);
			int32_t end = hi + (int32_t) (2 * step);

			if (start < -max_level)
				start = -max_level;
			if (end > max_level)
				end = max_level;

			found = 0;
			ret = optic_ll_mpd_level_search_fine ( &layout, cfratio, 0,
			                                       step, (int16_t) end,
			                                       (int16_t) start, settle,
			                                       &found );
			if (ret != OPTIC_STATUS_OK)
				return ret;
			result[pass] = found;
		}
	}

	/* ---- BM: median of three, all SIGNED ---- */
	{
		int16_t a = result[0], b = result[1], c = result[2];
		int16_t med;

		if (b >= a) {
			if (a >= c)
				med = a;
			else if (a < b)
				med = (b < c) ? b : c;
			else
				med = a;
		} else {
			if (c >= a)
				med = a;
			else
				med = (b < c) ? c : b;
		}
		*level = med;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_cfratio_p_find ( struct optic_control *p_ctrl,
                                                   const uint32_t sel,
                                                   const uint32_t dac,
                                                   uint16_t *p_cfratio,
                                                   int16_t *p_coarse,
                                                   int16_t *p_fine,
                                                   const uint8_t skip_coarse )
{
	struct optic_ll_mpd_dac_layout layout;
	uint8_t powerlevel = p_ctrl->calibrate.powerlevel;
	uint16_t seed_cfr;
	int16_t seed_c, seed_f;
	int16_t level_a = 0, level_b = 0, level_t = 0;
	int16_t dac_coarse = 0, dac_fine = 0;
	int16_t target, start;
	int16_t result[3];
	int32_t k, v, num, step;
	uint32_t prod;
	int32_t retries;
	enum optic_errorcode ret;

	if ((dac != OPTIC_LL_LEVEL_FIND_CH_P0) && (dac != OPTIC_LL_LEVEL_FIND_CH_P1)) {
		OPTIC_DEBUG_ERR("%s: wrong DAC (%d)", __func__, (int) dac);
		return OPTIC_STATUS_POOR;
	}
	/* layout_build re-validates dac and sel and returns the same -4001; the `sel`
	   path is silent on both sides. */
	ret = optic_ll_mpd_layout_build ( dac, sel, &layout );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	layout.cfr_sel = 1;

	k = (int32_t) optic_float_init ( 478, 199, 9 );

	if (skip_coarse != 0)
		goto sweeps;

	/* ---- seed ---- */
	if (p_ctrl->config.debug_mode == true) {
		seed_cfr = p_ctrl->dbg_coarse_fine_ratio_mpd;
		seed_c   = p_ctrl->calibrate.dbg_dac_offset_tia_c;
		seed_f   = p_ctrl->calibrate.dbg_dac_offset_tia_f;
	} else {
		seed_cfr = p_ctrl->coarse_fine_ratio_mpd[powerlevel];
		seed_c   = p_ctrl->calibrate.dac_offset_tia_c[powerlevel];
		seed_f   = p_ctrl->calibrate.dac_offset_tia_f[powerlevel];
	}

	/* ⭐ the first call optic_ll_mpd_cf_to_level has ever had in our tree */
	ret = optic_ll_mpd_cf_to_level ( seed_c, seed_f, seed_cfr, &level_a );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, seed_c, seed_f );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_t );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	v = optic_shift_i32 ( level_t, 9, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	v = optic_div_round_i32 ( v, k, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	level_a = (int16_t) ((uint16_t) level_a - (uint16_t) v);

	ret = optic_ll_mpd_level_to_cf ( level_a, seed_cfr, p_coarse, p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_b );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* step = round(21 * cfratio / 512) kept for the secant; target starts at
	   level_a + round(21 * cfratio / K) */
	num = optic_mult_i32 ( 21, *p_cfratio, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	step = optic_div_round_i32 ( num, 0x200, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	v = optic_div_round_i32 ( num, k, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	target = (int16_t) (v + (uint16_t) level_a);

	ret = optic_ll_mpd_level_to_cf ( target, seed_cfr, p_coarse, p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_t );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_to_cf ( level_t, *p_cfratio, &dac_coarse, &dac_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* ---- the secant search: at most 10 rounds, decrement is UNCONDITIONAL ---- */
	retries = 10;
	for (;;) {
		retries = (retries - 1) & 0xff;

		/* UNSIGNED window: dac_coarse in [18, 24] inclusive */
		if ((uint16_t) ((uint16_t) dac_coarse - 18) < 7)
			break;

		if (retries == 0) {
			OPTIC_DEBUG_ERR("%s: coarse range not found", __func__);
			OPTIC_DEBUG_ERR("dac_coarse=%d", (int) dac_coarse);
			break;
		}

		num = optic_mult_i32 ( step - level_t, target - level_a, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		v = optic_div_round_i32 ( num, level_t - level_b, &ret );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		target = (int16_t) (v + target);

		ret = optic_ll_mpd_level_to_cf ( target, seed_cfr, p_coarse, p_fine );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
		                                p_ctrl->calibrate.mpd_settle,
		                                p_ctrl->config.debug_mode, &level_t );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		ret = optic_ll_mpd_level_to_cf ( level_t, *p_cfratio, &dac_coarse,
		                                 &dac_fine );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}
	goto common;

sweeps:
	/* SHORT path — the caller supplied the coarse/fine pair already. */
	ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, *p_coarse, *p_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_find ( sel, dac, *p_cfratio, 21,
	                                p_ctrl->calibrate.mpd_settle,
	                                p_ctrl->config.debug_mode, &level_t );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	ret = optic_ll_mpd_level_to_cf ( level_t, *p_cfratio, &dac_coarse, &dac_fine );
	if (ret != OPTIC_STATUS_OK)
		return ret;

common:
	dac_coarse = (int16_t) ((uint16_t) dac_coarse - 0xb);

	prod = optic_mult_u32 ( 0xb, *p_cfratio, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	start = (int16_t) optic_div_round_i32 ( (int32_t) prod, 0x400, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	{
		uint8_t i;

		for (i = 0; i < 3; i++) {
			ret = optic_ll_mpd_level_search_fine ( &layout, 0, dac_coarse,
			                                       21, 0xff, start,
			                                       p_ctrl->calibrate.mpd_settle,
			                                       &(result[i]) );
			if (ret != OPTIC_STATUS_OK)
				return ret;
		}
	}

	{
		int16_t a = result[0], b = result[1], c = result[2];

		if (b >= a) {
			if (a >= c)
				level_t = a;
			else if (a < b)
				level_t = (b < c) ? b : c;
			else
				level_t = a;
		} else {
			if (c >= a)
				level_t = a;
			else
				level_t = (b < c) ? c : b;
		}
	}

	v = (int32_t) optic_shift_u32 ( (uint32_t) (level_t - dac_fine), 9, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	v = (int32_t) optic_div_round_u32 ( (uint32_t) v, 0xb, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*p_cfratio = (uint16_t) v;

	if ((uint16_t) v >= 0xfe01) {
		OPTIC_DEBUG_ERR("%s: coarse/fine ratio limited to maximum", __func__);
		*p_cfratio = 0xfe00;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_cfratio_mpd_find ( struct optic_control *p_ctrl,
                                                     const uint32_t sel,
                                                     uint16_t *p_cfratio )
{
	int16_t level_cp = 0, level_cn = 0, level_fp = 0, level_fn = 0;
	uint16_t cfr;
	int32_t num, den, quot, res;
	enum optic_errorcode ret;

	if (p_ctrl->config.debug_mode == true)
		cfr = p_ctrl->calibrate.dbg_ratio_p0;
	else
		cfr = p_ctrl->calibrate.ratio_p0[p_ctrl->calibrate.powerlevel];

#define OPTIC_CFR_MPD_MEASURE(coarse, fine, out)                                     \
	do {                                                                         \
		ret = optic_ll_mpd_dac_set ( OPTIC_DAC_TIA_OFFSET, (coarse), (fine) );\
		if (ret != OPTIC_STATUS_OK)                                          \
			return ret;                                                  \
		ret = optic_ll_mpd_level_find ( sel,                                 \
		                                OPTIC_LL_LEVEL_FIND_CH_P0,           \
		                                cfr, 21,                             \
		                                p_ctrl->calibrate.mpd_settle,        \
		                                p_ctrl->config.debug_mode,           \
		                                &(out) );                            \
		if (ret != OPTIC_STATUS_OK)                                          \
			return ret;                                                  \
	} while (0)

	OPTIC_CFR_MPD_MEASURE (    8,      0, level_cp );
	OPTIC_CFR_MPD_MEASURE (   -8,      0, level_cn );
	OPTIC_CFR_MPD_MEASURE (    0,  0x0ff, level_fp );
	OPTIC_CFR_MPD_MEASURE (    0, -0x0ff, level_fn );

#undef OPTIC_CFR_MPD_MEASURE

	/* num = ((L(+8) - L(-8)) * 255) << 7 */
	num = optic_mult_i32 ( (int32_t) level_cp - (int32_t) level_cn, 0xff, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	num = optic_shift_i32 ( num, 7, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	/* den = (L(+255) - L(-255)) * 8 */
	den = optic_mult_i32 ( (int32_t) level_fp - (int32_t) level_fn, 8, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	quot = optic_div_round_i32 ( num, den, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;
	res = optic_shift_i32 ( quot, 2, &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*p_cfratio = (uint16_t) (res & 0xffff);

	if ((uint16_t) res >= 0xfe01) {
		OPTIC_DEBUG_ERR("%s: coarse/fine ratio limited to maximum", __func__);
		*p_cfratio = 0xfe00;
	}

	return OPTIC_STATUS_OK;
}

__attribute__((noipa))
enum optic_errorcode optic_ll_mpd_dac_set ( enum optic_dac_type dac,
                                            const int16_t coarse,
					    const int16_t fine )
{
	uint16_t sign_c, sign_f;
	int16_t val_coarse = coarse, val_fine = fine;
	uint32_t reg;


	if (dac != OPTIC_DAC_TIA_OFFSET && dac != OPTIC_DAC_P0_LEVEL &&
	    dac != OPTIC_DAC_P1_LEVEL)
		return OPTIC_STATUS_POOR;
	if (dac != OPTIC_DAC_TIA_OFFSET &&
	    ((int32_t)val_coarse * (int32_t)val_fine) < 0)
		return OPTIC_STATUS_DAC_SIGN_CONFLICT;

	if (((uint32_t)abs(val_coarse) >= 0x100u) ||
	    ((uint32_t)abs(val_fine)   >= 0x100u)) {
		OPTIC_DEBUG_ERR("%s: out of limits! (coarse=%d fine=%d)",
		                "optic_ll_mpd_cf_code", (int)val_coarse, (int)val_fine);
		return OPTIC_STATUS_INVAL;
	}

	sign_c = ((val_coarse < 0) || ((val_coarse == 0) && (val_fine < 0)))
		 ? (1 << 8) : 0;
	sign_f = ((val_fine < 0) || ((val_fine == 0) && (val_coarse < 0)))
		 ? (1 << 8) : 0;
	switch (dac) {
	case OPTIC_DAC_TIA_OFFSET:
		reg = (((sign_f | abs(val_fine)) <<
			PMA_TIAOFFSET_OFFSETFINE_OFFSET) &
			PMA_TIAOFFSET_OFFSETFINE_MASK) |
		      (((sign_c | abs(val_coarse)) <<
		      	PMA_TIAOFFSET_OFFSETCOARSE_OFFSET) &
			PMA_TIAOFFSET_OFFSETCOARSE_MASK);
		pma_w32 ( reg, gpon_bfd_slice_pdi_tiaoffset );
		break;
	case OPTIC_DAC_P0_LEVEL:
		reg = (((sign_f | abs(val_fine)) <<
			PMA_P0LEVEL_LEVELFINE_OFFSET) &
			PMA_P0LEVEL_LEVELFINE_MASK) |
		      (((sign_c | abs(val_coarse)) <<
		      	PMA_P0LEVEL_LEVELCOARSE_OFFSET) &
			PMA_P0LEVEL_LEVELCOARSE_MASK);
		pma_w32 ( reg, gpon_bfd_slice_pdi_p0level );


		break;
	case OPTIC_DAC_P1_LEVEL:
		reg = (((sign_f | abs(val_fine)) <<
			PMA_P1LEVEL_LEVELFINE_OFFSET) &
			PMA_P1LEVEL_LEVELFINE_MASK) |
		      (((sign_c | abs(val_coarse)) <<
		      	PMA_P1LEVEL_LEVELCOARSE_OFFSET) &
			PMA_P1LEVEL_LEVELCOARSE_MASK);
		pma_w32 ( reg, gpon_bfd_slice_pdi_p1level );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/**
	Reads back the DAC values coarse/fine of TIA offset and
	P0 / P1 level DAC.

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is not done in this routine - so all calling routines
	      have to care about!
*/
enum optic_errorcode optic_ll_mpd_cf_to_level ( const int16_t coarse,
                                                const int16_t fine,
                                                const uint16_t cfratio,
                                                int16_t *level )
{
	enum optic_errorcode err = OPTIC_STATUS_OK;
	int32_t c = coarse;
	int32_t f = fine;
	int32_t product, shifted;
	bool in_range;

	in_range = ((c > 0) ? ((uint32_t)c < 0x100)
	                    : ((uint32_t)(-c) < 0x100)) &&
	           ((f > 0) ? ((uint32_t)f < 0x100)
	                    : ((uint32_t)(-f) < 0x100));
	if (!in_range) {
		OPTIC_DEBUG_ERR("%s: out of limits! (coarse=%d fine=%d)",
		                __func__, c, f);
		return OPTIC_STATUS_INVAL;
	}

	product = optic_mult_i32 ( cfratio, c, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	shifted = optic_shift_i32 ( f, 9, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	/* UNCONDITIONAL store, then return the divide's own error — see the header
	   comment.  optic_div_round_i32(x, 512) is NOT x >> 9. */
	*level = (int16_t) optic_div_round_i32 ( shifted + product, 0x200, &err );

	return err;
}

enum optic_errorcode optic_ll_mpd_dac_get ( enum optic_dac_type dac,
                                            int16_t *off_c,
					    int16_t *off_f )
{
	uint32_t reg;

	switch (dac) {
	case OPTIC_DAC_TIA_OFFSET:
		reg = pma_r32 ( gpon_bfd_slice_pdi_tiaoffset );

		*off_f = ((reg & PMA_TIAOFFSET_OFFSETFINE_MASK) >>
	                         PMA_TIAOFFSET_OFFSETFINE_OFFSET);
		*off_c = ((reg & PMA_TIAOFFSET_OFFSETCOARSE_MASK) >>
	                         PMA_TIAOFFSET_OFFSETCOARSE_OFFSET);
		break;
	case OPTIC_DAC_P0_LEVEL:
		reg = pma_r32 ( gpon_bfd_slice_pdi_p0level );

		*off_f = ((reg & PMA_P0LEVEL_LEVELFINE_MASK) >>
	                         PMA_P0LEVEL_LEVELFINE_OFFSET);
		*off_c = ((reg & PMA_P0LEVEL_LEVELCOARSE_MASK) >>
	                         PMA_P0LEVEL_LEVELCOARSE_OFFSET);
		if (!!(reg & (1u << (PMA_P0LEVEL_LEVELFINE_OFFSET + 8))) !=
		    !!(reg & (1u << (PMA_P0LEVEL_LEVELCOARSE_OFFSET + 8))))
			OPTIC_DEBUG_WRN("%s: different signs in P0 DAC", __func__);
		break;
	case OPTIC_DAC_P1_LEVEL:
		reg = pma_r32 ( gpon_bfd_slice_pdi_p1level );

		*off_f = ((reg & PMA_P1LEVEL_LEVELFINE_MASK) >>
	                         PMA_P1LEVEL_LEVELFINE_OFFSET);
		*off_c = ((reg & PMA_P1LEVEL_LEVELCOARSE_MASK) >>
	                         PMA_P1LEVEL_LEVELCOARSE_OFFSET);
		if (!!(reg & (1u << (PMA_P1LEVEL_LEVELFINE_OFFSET + 8))) !=
		    !!(reg & (1u << (PMA_P1LEVEL_LEVELCOARSE_OFFSET + 8))))
			OPTIC_DEBUG_WRN("%s: different signs in P1 DAC", __func__);
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	/* sign correction */
	if (*off_f & (1<<8))
		*off_f = (*off_f & 0xFF) * (-1);

	if (*off_c & (1<<8))
		*off_c = (*off_c & 0xFF) * (-1);

	return OPTIC_STATUS_OK;
}

/**
	Reads back the trace registers

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is not done in this routine - so all calling routines
	      have to care about!
*/
enum optic_errorcode optic_ll_mpd_level_to_cf ( const int16_t level,
                                                const uint16_t cfratio,
                                                int16_t *coarse,
                                                int16_t *fine )
{
	enum optic_errorcode err = OPTIC_STATUS_OK;
	int32_t l = level;
	int32_t shifted, c, clamped, product, rounded, f;

	shifted = optic_shift_i32 ( l, 9, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	/* TRUNCATING divide, and it must stay truncating — round_i32 here would move
	   the coarse step and the fine remainder would absorb the difference. */
	c = (int16_t) optic_div_unround_i32 ( shifted, cfratio, &err );
	*coarse = (int16_t) c;                  /* UNCONDITIONAL, before the test */
	if (err != OPTIC_STATUS_OK)
		return err;

	/* SILENT clamp */
	if (c >= 0x100) {
		*coarse = 0xff;
		clamped = 0xff;
	} else if (c < -0xff) {
		*coarse = -0xff;
		clamped = -0xff;
	} else {
		clamped = c;
	}

	product = optic_mult_i32 ( cfratio, clamped, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	rounded = optic_div_round_i32 ( product, 0x200, &err );
	if (err != OPTIC_STATUS_OK)
		return err;

	f = (int16_t) (l - rounded);
	*fine = (int16_t) f;                    /* UNCONDITIONAL */

	if (f >= 0x100) {
		OPTIC_DEBUG_WRN("%s: out of limits! (fine=%d)", __func__, f);
		*fine = 0xff;
	} else if (f < -0xff) {
		OPTIC_DEBUG_WRN("%s: out of limits! (fine=%d)", __func__, f);
		*fine = -0xff;
	}

	return err;
}

enum optic_errorcode optic_ll_mpd_trace_get ( uint16_t *correlator_trace_p0,
					      uint16_t *correlator_trace_p1,
					      uint16_t *trace_pattern_p0,
					      uint16_t *trace_pattern_p1 )
{
	uint32_t reg;

	if ((correlator_trace_p0 == NULL) || (trace_pattern_p0 == NULL))
		return OPTIC_STATUS_ERR;
	if ((correlator_trace_p0 == NULL) || (trace_pattern_p1 == NULL))
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_trace );
	*trace_pattern_p0    = (reg & PMA_P0_TRACE_TRACE_MASK) >>
				      PMA_P0_TRACE_TRACE_OFFSET;
	*correlator_trace_p0 = (reg & PMA_P0_TRACE_CORR_TRACE_MASK) >>
				      PMA_P0_TRACE_CORR_TRACE_OFFSET;


	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_trace );
	*trace_pattern_p1    = (reg & PMA_P1_TRACE_TRACE_MASK) >>
	 			      PMA_P1_TRACE_TRACE_OFFSET;
	*correlator_trace_p1 = (reg & PMA_P1_TRACE_CORR_TRACE_MASK) >>
				      PMA_P1_TRACE_CORR_TRACE_OFFSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_update_get ( const enum optic_current_type
					       type,
					       const uint8_t int_coeff,
					       bool *update )
{
	static uint16_t bfd_cnt[2] = { 0, 0 };
	uint16_t bfd_cnt_new[2];
	uint16_t diff;

	uint32_t reg = pma_r32 ( gpon_bfd_slice_pdi_comparator_status );

	switch (type) {
	case OPTIC_BIAS:
		bfd_cnt_new[OPTIC_BIAS] =
			(reg & PMA_COMPARATOR_STATUS_P0_BFD_CNT_MASK)
			    >> PMA_COMPARATOR_STATUS_P0_BFD_CNT_OFFSET;
		break;
	case OPTIC_MOD:
		bfd_cnt_new[OPTIC_MOD]  =
			(reg & PMA_COMPARATOR_STATUS_P1_BFD_CNT_MASK)
			    >> PMA_COMPARATOR_STATUS_P1_BFD_CNT_OFFSET;
		break;
	default:
		return OPTIC_STATUS_ERR;
	}

	if (bfd_cnt_new[type] >= bfd_cnt[type]) {
		diff = bfd_cnt_new[type] - bfd_cnt[type];
	} else {
		/* 10 bit counters! */
		diff = bfd_cnt_new[type] + (0x400 - bfd_cnt[type]);
	}

	if (diff >= ((int_coeff >= 10) ? 0x3FF : (1 << int_coeff))) {
		bfd_cnt[type] = bfd_cnt_new[type];
		*update = true;
	} else {
		*update = false;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_saturation_write ( const uint16_t bias_sat,
					             const uint16_t mod_sat )
{
	uint32_t reg;

	reg = ((bias_sat << PMA_SATURATION_BIAS_SAT_OFFSET) &
	                    PMA_SATURATION_BIAS_SAT_MASK) |
	      ((mod_sat << PMA_SATURATION_MODULATION_SAT_OFFSET) &
	                   PMA_SATURATION_MODULATION_SAT_MASK);

	pma_w32 ( reg, gpon_bfd_slice_pdi_saturation );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_saturation_read ( uint16_t *bias_sat,
					            uint16_t *mod_sat )
{
	uint32_t reg;

	if ((bias_sat == NULL) || (mod_sat == NULL))
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_saturation );

	if (bias_sat != NULL)
		*bias_sat = (reg & PMA_SATURATION_BIAS_SAT_MASK) >>
					PMA_SATURATION_BIAS_SAT_OFFSET;

	if (mod_sat != NULL)
		*mod_sat = (reg & PMA_SATURATION_MODULATION_SAT_MASK) >>
					PMA_SATURATION_MODULATION_SAT_OFFSET;

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_mpd_bias_write ( const uint16_t dbias )
{
	uint32_t reg;

	reg = (dbias << PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_OFFSET) &
	                PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_MASK;
	pma_w32 ( reg, gpon_bfd_slice_pdi_dual_loop_bias_init );

	return OPTIC_STATUS_OK;
}
enum optic_errorcode optic_ll_mpd_biaslowsat_write ( const uint16_t dbias )
{
	uint32_t reg;

	reg = (dbias << PMA_DUAL_LOOP_BIASLOWSAT_CTRL_BIASLOW_SAT_OFFSET) &
					PMA_DUAL_LOOP_BIASLOWSAT_CTRL_BIASLOW_SAT_MASK;
	pma_w32 ( reg, gpon_bfd_slice_pdi_biaslowsat_ctrl );

	return OPTIC_STATUS_OK;
}

#if 0
enum optic_errorcode optic_ll_mpd_gain_toggle ()
{
	uint32_t gain_tia;
	uint32_t bfd_calib;
	uint32_t reg, reg_save;
	uint16_t a=100;
	reg_save = pma_r32 ( gpon_bfd_slice_pdi_gain_ctrl );
	reg=reg_save;
	gain_tia = (reg & PMA_GAIN_CTRL_GAIN_TIA_MASK);
	bfd_calib = (reg & PMA_GAIN_CTRL_BFD_CALIBRATION_MASK)>>PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET;
	while (a--){
		if (gain_tia==0)
			reg=(reg & ~PMA_GAIN_CTRL_GAIN_TIA_MASK)| 0x1;
		else
			reg=(reg & ~PMA_GAIN_CTRL_GAIN_TIA_MASK)| 0x1;
		if (bfd_calib==0)
			reg=(reg & ~PMA_GAIN_CTRL_BFD_CALIBRATION_MASK)| 0x1 << PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET;
		else
			reg=(reg & ~PMA_GAIN_CTRL_BFD_CALIBRATION_MASK)| 0x0 << PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET;
	}
	pma_w32 ( (reg_save & ~PMA_GAIN_CTRL_GAIN_TIA_MASK), gpon_bfd_slice_pdi_gain_ctrl );

	return OPTIC_STATUS_OK;
}
# endif
enum optic_errorcode optic_ll_mpd_bias_read ( uint16_t *dbias )
{
	uint32_t reg;

	if (dbias == NULL)
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_status );

	*dbias = (reg & PMA_DUAL_LOOP_BIAS_STATUS_ACTUAL_BIAS_MASK) >>
		        PMA_DUAL_LOOP_BIAS_STATUS_ACTUAL_BIAS_OFFSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_bias_check ( bool *update )
{
	uint32_t reg;

	*update = false;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_init );

	if (((reg & PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_MASK) >>
	            PMA_DUAL_LOOP_BIAS_INIT_INIT_BIAS_OFFSET) == 0)
		*update = true;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_mod_write ( const uint16_t dmod )
{
	uint32_t reg;

	reg = (dmod << PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_OFFSET) &
		       PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_MASK;
	pma_w32 ( reg, gpon_bfd_slice_pdi_dual_loop_mod_init );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_mod_read ( uint16_t *dmod )
{
	uint32_t reg;

	if (dmod == NULL)
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_status );

	*dmod = (reg & PMA_DUAL_LOOP_MOD_STATUS_ACTUAL_MODULATION_MASK) >>
		       PMA_DUAL_LOOP_MOD_STATUS_ACTUAL_MODULATION_OFFSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_mod_check ( bool *update )
{
	uint32_t reg;

	*update = false;

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_init );

	if (((reg & PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_MASK) >>
	            PMA_DUAL_LOOP_MOD_INIT_INIT_MODULATION_OFFSET) == 0)
		*update = true;

	return OPTIC_STATUS_OK;
}


noinline enum optic_errorcode optic_ll_mpd_powersave_set ( const enum optic_activation
                                                  powersave )
{
	if (powersave == OPTIC_ENABLE) {
		pma_w32_mask ( PMA_POWERSAVE_POWER_UP_OVR,
		               PMA_POWERSAVE_POWER_UP_EN,
	                       gpon_bfd_slice_pdi_powersave );

	} else {
		pma_w32_mask ( PMA_POWERSAVE_POWER_UP_EN,
		               PMA_POWERSAVE_POWER_UP_OVR,
	                       gpon_bfd_slice_pdi_powersave );

		pma_w32_mask ( PMA_GAIN_CTRL_PD_AUTO_DEMUX_ON |
		               PMA_GAIN_CTRL_PD_AUTO_P0LA_ON |
		               PMA_GAIN_CTRL_PD_AUTO_P1LA_ON, 0,
		               gpon_bfd_slice_pdi_gain_ctrl );
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_mpd_powersave_get ( enum optic_activation
						  *powerdown )
{
	uint32_t reg;

	if (powerdown == NULL)
		return OPTIC_STATUS_ERR;

	reg = pma_r32 ( gpon_bfd_slice_pdi_powersave );

	if ((reg & PMA_POWERSAVE_POWER_UP_EN) &&
	    !(reg & PMA_POWERSAVE_POWER_UP_OVR))
		*powerdown = OPTIC_ENABLE;
	else
	if (!(reg & PMA_POWERSAVE_POWER_UP_EN) &&
	    (reg & PMA_POWERSAVE_POWER_UP_OVR))
		*powerdown = OPTIC_DISABLE;
	else {
		return OPTIC_STATUS_ERR;
	}

	return OPTIC_STATUS_OK;
}

void optic_ll_mpd_gain_tia_set ( const uint32_t tia_gain_selector )
{
	pma_w32_mask ( PMA_GAIN_CTRL_GAIN_TIA_MASK,
	               (tia_gain_selector << PMA_GAIN_CTRL_GAIN_TIA_OFFSET) &
	                        PMA_GAIN_CTRL_GAIN_TIA_MASK,
	               gpon_bfd_slice_pdi_gain_ctrl );
}

void optic_ll_mpd_bfd_calibration_set ( const uint32_t calibration_current )
{
	pma_w32_mask ( PMA_GAIN_CTRL_BFD_CALIBRATION_MASK,
	               (calibration_current <<
	                        PMA_GAIN_CTRL_BFD_CALIBRATION_OFFSET) &
	                        PMA_GAIN_CTRL_BFD_CALIBRATION_MASK,
	               gpon_bfd_slice_pdi_gain_ctrl );
}

void optic_ll_mpd_thresholds_set ( const uint16_t bias_thr,
                                   const uint16_t modulation_thr,
                                   const uint32_t sum_thr )
{
	pma_w32 ( 0xFFFE, gpon_bfd_slice_pdi_threshold_sum_persistency );

	pma_w32 ( ((bias_thr << PMA_THRESHOLD_CTRL_BIAS_THR_OFFSET) &
	                        PMA_THRESHOLD_CTRL_BIAS_THR_MASK) |
	          ((modulation_thr <<
	                        PMA_THRESHOLD_CTRL_MODULATION_THR_OFFSET) &
	                        PMA_THRESHOLD_CTRL_MODULATION_THR_MASK),
	          gpon_bfd_slice_pdi_threshold_ctrl );

	pma_w32 ( sum_thr << PMA_THRESHOLD_SUMCTRL_SUM_THR_OFFSET,
	          gpon_bfd_slice_pdi_threshold_sumctrl );
}

enum optic_errorcode optic_ll_mpd_force_dac_transfer ( const uint32_t channel )
{
	if (channel == 0) {
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, 0,
		               gpon_bfd_slice_pdi_loop_regulation_bias );
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, 1,
		               gpon_bfd_slice_pdi_loop_regulation_bias );
	} else {
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		               0,
		               gpon_bfd_slice_pdi_loop_regulation_modulation );
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		               1,
		               gpon_bfd_slice_pdi_loop_regulation_modulation );
	}

	return OPTIC_STATUS_OK;
}


void optic_ll_mpd_az_delay_set (uint8_t p0_az, uint8_t p1_az)
{
	pma_w32_mask ( PMA_P0_DUAL_LOOP_P0_AZ_DELAY_MASK,
			((p0_az << PMA_P0_DUAL_LOOP_P0_AZ_DELAY_OFFSET) &
			PMA_P0_DUAL_LOOP_P0_AZ_DELAY_MASK),
			gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32_mask ( PMA_P1_DUAL_LOOP_P1_AZ_DELAY_MASK,
			((p1_az << PMA_P1_DUAL_LOOP_P1_AZ_DELAY_OFFSET) &
			PMA_P1_DUAL_LOOP_P1_AZ_DELAY_MASK),
			gpon_bfd_slice_pdi_p1_dual_loop );
}

enum optic_errorcode optic_ll_mpd_az_delay_get (uint8_t *p0_az, uint8_t *p1_az)
{
	uint32_t reg;

	OPTIC_ASSERT_RETURN (p0_az != NULL, OPTIC_STATUS_ERR);
	OPTIC_ASSERT_RETURN (p1_az != NULL, OPTIC_STATUS_ERR);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_dual_loop );
	*p0_az = (reg & PMA_P0_DUAL_LOOP_P0_AZ_DELAY_MASK) >>
			PMA_P0_DUAL_LOOP_P0_AZ_DELAY_OFFSET;
	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_dual_loop );
	*p1_az = (reg & PMA_P1_DUAL_LOOP_P1_AZ_DELAY_MASK) >>
			PMA_P1_DUAL_LOOP_P1_AZ_DELAY_OFFSET;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_set_calibration_mode ( struct optic_control
                                                     *p_ctrl,
                                                     const uint32_t mode,
                                                     uint32_t *state )
{
	struct optic_calibration_shadow *shadow = &(p_ctrl->calib_shadow);
	uint32_t p0_dual_loop, p1_dual_loop;

	if (IFXOS_MutexGet (&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	/* from here on the mutex is HELD on every exit */

	if (p_ctrl->config.monitor.powersave == OPTIC_ENABLE)
		optic_ll_mpd_powersave_set ( OPTIC_DISABLE );

	optic_ll_mpd_disable_powersave ();

	if ((p_ctrl->config.monitor.rogue_interburst) ||
	    (p_ctrl->config.monitor.rogue_intraburst))
		optic_ll_mpd_rogue_int_set ( OPTIC_DISABLE, OPTIC_DISABLE );

	shadow->loop_regulation_bias =
		pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_bias );
	shadow->loop_regulation_modulation =
		pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_modulation );
	p0_dual_loop = pma_r32 ( gpon_bfd_slice_pdi_p0_dual_loop );
	shadow->p0_dual_loop = p0_dual_loop;
	p1_dual_loop = pma_r32 ( gpon_bfd_slice_pdi_p1_dual_loop );
	shadow->p1_dual_loop = p1_dual_loop;
	shadow->p0_datapath = pma_r32 ( gpon_bfd_slice_pdi_p0_datapath );

	/* clears ONLY min_det_bits — 0xFFFE1FFF */
	p0_dual_loop &= ~PMA_P0_DUAL_LOOP_P0_MIN_DET_BITS_MASK;
	p1_dual_loop &= ~PMA_P1_DUAL_LOOP_P1_MIN_DET_BITS_MASK;

	if (mode == 2) {
		p0_dual_loop |= PMA_P0_DUAL_LOOP_P0_CALIB;
		p1_dual_loop |= PMA_P1_DUAL_LOOP_P1_CALIB;
		*state = 1;
	} else {
		/* Runs for EVERY mode except 2, INCLUDING the invalid ones. */
		pma_w32_mask ( PMA_LOOP_REGULATION_BIAS_CONTROL_TYPE_MASK, 0,
		               gpon_bfd_slice_pdi_loop_regulation_bias );
		pma_w32_mask ( PMA_LOOP_REGULATION_MODULATION_CONTROL_TYPE_MASK,
		               0,
		               gpon_bfd_slice_pdi_loop_regulation_modulation );

		if (mode == 0) {
			*state = 0;
		} else if (mode == 1) {
			p0_dual_loop |= PMA_P0_DUAL_LOOP_P0_IB_CHECK;
			p1_dual_loop |= PMA_P1_DUAL_LOOP_P1_IB_CHECK;
			*state = mode;
		} else {
			return OPTIC_STATUS_POOR;
		}
	}

	pma_w32 ( p0_dual_loop, gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32 ( p1_dual_loop, gpon_bfd_slice_pdi_p1_dual_loop );

	if (*state == 1)
		pma_w32_mask ( 0, PMA_P0_DATAPATH_P0_INV,
		               gpon_bfd_slice_pdi_p0_datapath );

	return OPTIC_STATUS_OK;
}

/** Enable or disable rogue alarms

\param iba_mode Inter-Burst Alarm on or off
\param ba_mode Intra-Burst Alarm on or off
\remark Calling this function assumes that power save is not set
*/
void optic_ll_mpd_rogue_int_set (
	const enum optic_activation iba_mode,
	const enum optic_activation ba_mode)
{
	uint32_t reg;

	optic_disable_irq (FALCON_IRQ_PMA_TX);
	/* reset internal state machine to clear interrupt sources */
	pma_w32_mask (PMA_P0_BFD_POWERSAVE_P0_POWER_SAVE_BFD_EN,
		PMA_P0_BFD_POWERSAVE_P0_POWER_SAVE_BFD_EN,
		gpon_bfd_slice_pdi_p0_bfd_powersave);
	/* wait at least on 311 MHz period */
	/* to reset the alarm, in A21 a 0 in the p0_alarm is sufficient
	 * That's why this is done at this position (for all chip versions)!*/
	pma_w32_mask (PMA_P0_DUAL_LOOP_P0_ALARM_MASK, 0,
		gpon_bfd_slice_pdi_p0_dual_loop);

	if (iba_mode == OPTIC_ENABLE || ba_mode == OPTIC_ENABLE)
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_ALARM_MASK, 0,
			gpon_bfd_slice_pdi_p0_dual_loop);

	/* reset power save */
	pma_w32_mask (PMA_P0_BFD_POWERSAVE_P0_POWER_SAVE_BFD_EN, 0,
		gpon_bfd_slice_pdi_p0_bfd_powersave);
	/* Inter-Burst Alarm */
	if (iba_mode == OPTIC_ENABLE) {
		/* enable the interrupt */
		pma_inttx_w32_mask ( 0, PMA_INTTX_IRNEN_BP0IBA_EN, irnen);
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_IB_CHECK,
			PMA_P0_DUAL_LOOP_P0_IB_CHECK,
			gpon_bfd_slice_pdi_p0_dual_loop);
	} else {
		pma_inttx_w32_mask ( PMA_INTTX_IRNEN_BP0IBA_EN, 0, irnen);
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_IB_CHECK, 0,
			gpon_bfd_slice_pdi_p0_dual_loop);
		pma_w32_mask (PMA_P0_DUAL_LOOP_P0_IB_CHECK, 0,
			gpon_bfd_slice_pdi_p0_dual_loop);
	}
	/* Intra-Burst Alarm */
	if (ba_mode == OPTIC_ENABLE) {
		pma_inttx_w32_mask (0, PMA_INTTX_IRNEN_BP0BA_EN, irnen);
	} else {
		pma_inttx_w32_mask ( PMA_INTTX_IRNEN_BP0BA_EN, 0, irnen);
	}
	/* acknowledge any interrupts */
	reg = pma_inttx_r32 (irncr);
	/* did we miss anything? */
	pma_inttx_w32 ( reg, irncr);
	optic_enable_irq (FALCON_IRQ_PMA_TX);
}

enum optic_errorcode optic_ll_reset_calibration_mode ( struct optic_control
                                                       *p_ctrl )
{
	struct optic_calibration_shadow *shadow = &(p_ctrl->calib_shadow);

	/* 0x1bc FIRST — it carries the calibration trigger */
	pma_w32 ( shadow->p0_datapath, gpon_bfd_slice_pdi_p0_datapath );
	pma_w32 ( shadow->p0_dual_loop, gpon_bfd_slice_pdi_p0_dual_loop );
	pma_w32 ( shadow->p1_dual_loop, gpon_bfd_slice_pdi_p1_dual_loop );
	pma_w32 ( shadow->loop_regulation_bias,
	          gpon_bfd_slice_pdi_loop_regulation_bias );
	pma_w32 ( shadow->loop_regulation_modulation,
	          gpon_bfd_slice_pdi_loop_regulation_modulation );

	if (p_ctrl->state.current_state == OPTIC_STATE_RUN) {
		if ((p_ctrl->config.monitor.rogue_interburst) ||
		    (p_ctrl->config.monitor.rogue_intraburst))
			optic_ll_mpd_rogue_int_set (
				p_ctrl->config.monitor.rogue_interburst,
				p_ctrl->config.monitor.rogue_intraburst);
	}

	if (p_ctrl->config.monitor.powersave == OPTIC_ENABLE)
		optic_ll_mpd_powersave_set ( OPTIC_ENABLE );

	return (IFXOS_MutexRelease (&p_ctrl->access.dac_lock) == IFX_SUCCESS) ?
	       OPTIC_STATUS_OK : OPTIC_STATUS_ERR;
}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_MPD == ACTIVE))
enum optic_errorcode optic_ll_mpd_dump ( void )
{
	uint32_t reg;

	reg = pma_r32 ( gpon_bfd_slice_pdi_threshold_ctrl );
	OPTIC_DEBUG_WRN("MPD THRESHOLD_CTRL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_threshold_sumctrl );
	OPTIC_DEBUG_WRN("MPD THRESHOLD_SUMCTRL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_threshold_sum_persistency );
	OPTIC_DEBUG_WRN("MPD THRESHOLD_SUM_PERSISTENCY: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_saturation );
	OPTIC_DEBUG_WRN("MPD SATURATION: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_init );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_MOD_INIT: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_init );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_BIAS_INIT: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_mod_status );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_MOD_STATUS: 0x%08X", reg);

 	reg = pma_r32 ( gpon_bfd_slice_pdi_dual_loop_bias_status );
	OPTIC_DEBUG_WRN("MPD DUAL_LOOP_BIAS_STATUS: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_bias );
	OPTIC_DEBUG_WRN("MPD LOOP_REGULATION_BIAS: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_loop_regulation_modulation );
	OPTIC_DEBUG_WRN("MPD LOOP_REGULATION_MODULATION: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_tiaoffset );
	OPTIC_DEBUG_WRN("MPD TIAOFFSET: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0level );
	OPTIC_DEBUG_WRN("MPD P0LEVEL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1level );
	OPTIC_DEBUG_WRN("MPD P1LEVEL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_comparator_status );
	OPTIC_DEBUG_WRN("MPD COMPARATOR_STATUS: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_dual_loop );
	OPTIC_DEBUG_WRN("MPD P0_DUAL_LOOP: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_datapath );
	OPTIC_DEBUG_WRN("MPD P0_DATAPATH: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_dual_loop );
	OPTIC_DEBUG_WRN("MPD P1_DUAL_LOOP: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_comparepattern );
	OPTIC_DEBUG_WRN("MPD COMPAREPATTERN: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_datapath );
	OPTIC_DEBUG_WRN("MPD P1_DATAPATH: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_bfd_powersave );
	OPTIC_DEBUG_WRN("MPD P1_BFD_POWERSAVE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_bfd_powersave );
	OPTIC_DEBUG_WRN("MPD P0_BFD_POWERSAVE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_powersave );
	OPTIC_DEBUG_WRN("MPD POWERSAVE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p0_trace );
	OPTIC_DEBUG_WRN("MPD P0_TRACE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_p1_trace );
	OPTIC_DEBUG_WRN("MPD P1_TRACE: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_data_delay );
	OPTIC_DEBUG_WRN("MPD DATA_DELAY: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_dac_ctrl );
	OPTIC_DEBUG_WRN("MPD DAC_CTRL: 0x%08X", reg);

	reg = pma_r32 ( gpon_bfd_slice_pdi_gain_ctrl );
	OPTIC_DEBUG_WRN("MPD GAIN_CTRL: 0x%08X", reg);

	return OPTIC_STATUS_OK;
}
#endif

/*! @} */
/*! @} */
