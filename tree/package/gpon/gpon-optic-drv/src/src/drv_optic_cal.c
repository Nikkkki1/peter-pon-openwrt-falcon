/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, Calibration Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_CAL_INTERNAL Calibration and Debug Interface - Internal
   @{
*/


#include "drv_optic_api.h"
#include "drv_optic_common.h"
#if (OPTIC_OCAL_SUPPORT == ACTIVE)
#include "drv_optic_cal_interface.h"

#include "drv_optic_calc.h"
#include "drv_optic_fcsi.h"
#include "drv_optic_dcdc_apd.h"
#include "drv_optic_dcdc_core.h"
#include "drv_optic_dcdc_ddr.h"
#include "drv_optic_mpd.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_status.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_dcdc_apd.h"
#include "drv_optic_ll_dcdc_core.h"
#include "drv_optic_ll_dcdc_ddr.h"
#include "ifxos_memory_alloc.h"

/**
	Activates debug mode. Now special debug setting is used instead of
	powerlevel depending configuration
*/
enum optic_errorcode optic_debug_switch ( struct optic_control *p_ctrl,
                                          const uint32_t mode )
{
	const bool enable = (mode == 1);
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	const enum optic_gainbank gainbank_active = (enum optic_gainbank) powerlevel;

	p_ctrl->config.debug_mode = enable;

	if (enable) {
		/* ---- ENABLE: seed all 19 shadows, unconditionally ---------------- */
		debug->tia_gain_selector = monitor->tia_gain_selector[gainbank_active];
		debug->cal_current       = (uint8_t) monitor->cal_current[gainbank_active];
		debug->scalefactor_mod   = monitor->scalefactor_mod[powerlevel];
		debug->dcal_ref_p0       = (int16_t) monitor->dcal_ref_p0[powerlevel];
		debug->dcal_ref_p1       = (int16_t) monitor->dcal_ref_p1[powerlevel];
		debug->dref_p0           = (int16_t) monitor->dref_p0[powerlevel];
		debug->dref_p1           = (int16_t) monitor->dref_p1[powerlevel];
		debug->mpd_xt            = monitor->mpd_xt[powerlevel];

		if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
			return OPTIC_STATUS_OK;

		/* GPONSW-818 */
		cal->dbg_dac_offset_tia_c      = cal->dac_offset_tia_c[gainbank_active];
		cal->dbg_dac_offset_tia_f      = cal->dac_offset_tia_f[gainbank_active];
		cal->dbg_dac_offset_delta_p0_c = cal->dac_offset_delta_p0_c[gainbank_active];
		cal->dbg_dac_offset_delta_p0_f = cal->dac_offset_delta_p0_f[gainbank_active];
		cal->dbg_dac_offset_delta_p1_c = cal->dac_offset_delta_p1_c[gainbank_active];
		cal->dbg_dac_offset_delta_p1_f = cal->dac_offset_delta_p1_f[gainbank_active];
		p_ctrl->dbg_coarse_fine_ratio_mpd =
					p_ctrl->coarse_fine_ratio_mpd[powerlevel];
		cal->dbg_ratio_p0              = cal->ratio_p0[powerlevel];
		cal->dbg_ratio_p1              = cal->ratio_p1[powerlevel];
		cal->dbg_gain_correct_p0       = cal->gain_correct_p0[powerlevel];
		cal->dbg_gain_correct_p1       = cal->gain_correct_p1[powerlevel];
		/* GPONSW-818 end */

		(void) optic_mpd_tia_offset_set ( p_ctrl, gainbank_active );

		IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

		return OPTIC_STATUS_OK;
	}

	/* ---- DISABLE: clear all 19, and ONE of them is 0xFF ---------------------- */
	debug->tia_gain_selector       = 0xFF;	/* NOT 0: 0 would read as a valid TIA gain selector */
	debug->cal_current             = 0;	/* 0x715 */
	debug->scalefactor_mod         = 0;	/* 0x716 */
	debug->dcal_ref_p0             = 0;	/* 0x718 */
	debug->dcal_ref_p1             = 0;	/* 0x71a */
	debug->dref_p0                 = 0;	/* 0x71c */
	debug->dref_p1                 = 0;	/* 0x71e */
	debug->mpd_xt                  = 0;	/* 0x720 */

	cal->dbg_dac_offset_tia_c      = 0;	/* 0x532 */
	cal->dbg_dac_offset_tia_f      = 0;	/* 0x534 */
	cal->dbg_dac_offset_delta_p0_c = 0;	/* 0x536 */
	cal->dbg_dac_offset_delta_p0_f = 0;	/* 0x538 */
	cal->dbg_dac_offset_delta_p1_c = 0;	/* 0x53a */
	cal->dbg_dac_offset_delta_p1_f = 0;	/* 0x53c */
	p_ctrl->dbg_coarse_fine_ratio_mpd = 0;	/* 0x53e */
	cal->dbg_ratio_p0              = 0;	/* 0x540 */
	cal->dbg_ratio_p1              = 0;	/* 0x542 */
	cal->dbg_gain_correct_p0       = 0;	/* 0x544 */
	cal->dbg_gain_correct_p1       = 0;	/* 0x546 */

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_OK;

	optic_ll_mpd_gain_tia_set ( monitor->tia_gain_selector[gainbank_active] );

	(void) optic_mpd_tia_offset_set ( p_ctrl, gainbank_active );

	/* ⛔⛔ BEFORE the tail call: optic_mpd_ota_calibration takes dac_lock again (an uninterruptible
	   down()), so releasing it after the call would deadlock. */
	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

	return optic_mpd_ota_calibration ( p_ctrl );
}

enum optic_errorcode cal_debug_enable ( struct optic_device *p_dev )
{
	if (((struct optic_control *) p_dev->p_ctrl)->config.debug_mode == true)
		return OPTIC_STATUS_OK;

	return optic_debug_switch ( p_dev->p_ctrl, true );
}

/**
	Deactivates debug mode. In normal mode power level depending
	configuration is used.
*/
enum optic_errorcode cal_debug_disable ( struct optic_device *p_dev )
{
	if (((struct optic_control *) p_dev->p_ctrl)->config.debug_mode == false)
		return OPTIC_STATUS_OK;

	return optic_debug_switch ( p_dev->p_ctrl, false );
}

/**
	Re-activates background measurement cycle
*/
enum optic_errorcode cal_mm_enable ( struct optic_device *p_dev )
{
#if (OPTIC_MM_MEASUREMENT_LOOP == ACTIVE)
	optic_timer_start ( OPTIC_TIMER_ID_MEASURE, 
		((struct optic_control *)p_dev->p_ctrl)->mm_interval);
	return OPTIC_STATUS_OK;
#else
	return OPTIC_STATUS_ERR;
#endif
}

/**
	Deactivates background measurement cycle
*/
enum optic_errorcode cal_mm_disable ( struct optic_device *p_dev )
{
	(void) p_dev;

	optic_timer_stop (OPTIC_TIMER_ID_MEASURE);
	return OPTIC_STATUS_OK;
}

/**
	Reads back, if debug mode was activated (true) or not (false).
*/
enum optic_errorcode cal_debug_status_get ( struct optic_device *p_dev,
					    struct optic_debug_status *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	param->debug_enable = p_ctrl->config.debug_mode;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the laser age / system timestamp in seconds
*/
enum optic_errorcode cal_laser_age_get ( struct optic_device *p_dev,
				         struct optic_timestamp *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_timestamp) );

	param->seconds = p_ctrl->calibrate.timestamp;

	return OPTIC_STATUS_OK;
}

/**
	Sets the Ibias/Imod tupel + timestamp for a specified corrected
	external temperature and the specified power level.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_CURRENT to use integer format.
*/
enum optic_errorcode cal_ibiasimod_table_set ( struct optic_device *p_dev,
					       const struct optic_ibiasimod_set
					       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_IBIASIMOD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (param->powerlevel >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_POOR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extcorr_min) ||
	    (param->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	if (param->ibias > range->ibias_max)
	    	return OPTIC_STATUS_POOR;

	if (param->imod > range->imod_max)
	    	return OPTIC_STATUS_POOR;

	if ((param->ibias + param->imod) > range->ibiasimod_max)
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extcorr_min;

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_IBIASIMOD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);
	tab->ibiasimod.ibias[param->powerlevel] = param->ibias;
	tab->ibiasimod.imod[param->powerlevel] = param->imod;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the Ibias/Imod tupel + timestamp and quality flag of a
	specified corrected external temperature and the specified power level.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_CURRENT to use integer format.
*/
enum optic_errorcode cal_ibiasimod_table_get ( struct optic_device *p_dev,
					       const struct
					       optic_ibiasimod_get_in
					       *param_in,
					       struct optic_ibiasimod_get_out
					       *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	uint8_t pl;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_IBIASIMOD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	if (param_in->powerlevel >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_POOR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extcorr_min) ||
	    (param_in->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extcorr_min;
	pl = param_in->powerlevel;

	memset ( param_out, 0, sizeof(struct optic_ibiasimod_get_out) );

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_IBIASIMOD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	param_out->ibias   = tab->ibiasimod.ibias[pl];
	param_out->imod    = tab->ibiasimod.imod[pl];
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Sets the Ith/SE tupel + timestamp for a specified corrected
	external temperature.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY to use integer format.
*/
enum optic_errorcode cal_laserref_table_set ( struct optic_device *p_dev,
					      const struct optic_laserref_set
					      *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_LASERREF -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extcorr_min) ||
	    (param->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extcorr_min;

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_LASERREF -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	tab->laserref.ith = param->ith;
	tab->laserref.se = param->se;
	tab->laserref.age = p_ctrl->calibrate.timestamp;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	/* synchronize Ibias/Imod tables (for all power levels)  */
	ret = optic_calc_ibiasimod ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

/**
	Reads back the Ith/SE tupel + timestamp and quality flag of a
	specified corrected external temperature.

	Note: Ibias and Imod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      and OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY to use integer format.
*/
enum optic_errorcode cal_laserref_table_get ( struct optic_device *p_dev,
					      const struct optic_laserref_get_in
					      *param_in,
					      struct optic_laserref_get_out
					      *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_LASERREF -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extcorr_min) ||
	    (param_in->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extcorr_min;

	memset ( param_out, 0, sizeof(struct optic_laserref_get_out) );

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_LASERREF -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	param_out->ith  = tab->laserref.ith;
	param_out->se   = tab->laserref.se;
	param_out->age  = tab->laserref.age;
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Sets the VAPD value for a specified corrected external temperature.

	Note: VAPD values are shiftet by OPTIC_TABLETYPE_VAPD to use
	      integer format.
*/
enum optic_errorcode cal_vapd_table_set ( struct optic_device *p_dev,
					  const struct optic_vapd_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_VAPD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.dcdc_apd.enable == 0)
		return OPTIC_STATUS_DCDC_APD_DISABLED;		/* +4505 */

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extcorr_min) ||
	    (param->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	if ((param->vref < range->vapd_min) || (param->vref > range->vapd_max))
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extcorr_min;

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_VAPD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);
	tab->vapd.vref  = param->vref;
	tab->vapd.sat   = param->sat;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the VAPD value of a specified corrected external temperature.

	Note: VAPD values are shiftet by OPTIC_TABLETYPE_VAPD to use
	      integer format.
*/
enum optic_errorcode cal_vapd_table_get ( struct optic_device *p_dev,
					  const struct optic_vapd_get_in
					  *param_in,
					  struct optic_vapd_get_out
					  *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_corr *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_VAPD -
		    OPTIC_TABLETYPE_TEMP_CORR_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.dcdc_apd.enable == 0) {
		param_out->vref = 0;
		param_out->sat = 0;
		param_out->quality = (enum optic_tableval_quality) -1;
		return OPTIC_STATUS_DCDC_APD_DISABLED;		/* +4505 */
	}

	if (p_ctrl->state.config_read[OPTIC_CONFIGTYPE_RANGE] == false)
	    	return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extcorr_min) ||
	    (param_in->temperature > range->tabletemp_extcorr_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extcorr_min;

	memset ( param_out, 0, sizeof(struct optic_vapd_get_out) );

	if (p_ctrl->state.table_read[OPTIC_TABLETYPE_VAPD -
	    OPTIC_TABLETYPE_INTERN_MIN] == false)
	    	return OPTIC_STATUS_ERR;

	tab = &(p_ctrl->table_temperature_corr[temp]);

	param_out->vref    = tab->vapd.vref;
	param_out->sat     = tab->vapd.sat;
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Sets the correction factor for a specified table and a corrected
	external temperature.

	Note: correction factors are shiftet by
	      OPTIC_FLOAT2INTSHIFT_CORRFACTOR to use integer format.
*/
enum optic_errorcode cal_corr_table_set ( struct optic_device *p_dev,
					  const struct optic_corr_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	return optic_cfactor_table_set ( p_ctrl, param->type,
					 param->temperature,
					 param->corr_factor );
}

/**
	Reads back the correction factor of a specified table and a corrected
	external temperature.

	Note: correction factors are shiftet by
	      OPTIC_FLOAT2INTSHIFT_CORRFACTOR to use integer format.
*/
enum optic_errorcode cal_corr_table_get ( struct optic_device *p_dev,
				          const struct optic_corr_get_in
					  *param_in,
					  struct optic_corr_get_out
					  *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temperature;
	enum optic_cfactor type;

	temperature = param_in->temperature;
	type = param_in->type;

	memset ( param_out, 0, sizeof(struct optic_corr_get_out) );

	return optic_cfactor_table_get ( p_ctrl, type, temperature,
					 &(param_out->corr_factor),
					 &(param_out->quality) );
}

/**
	Sets the corrected external temparature in the translation table
	for a specified nominal external temperature.

	Note: Temperatures are not shiftet to use integer format.
*/
enum optic_errorcode cal_tcorrext_table_set ( struct optic_device *p_dev,
					      const struct optic_tcorrext_set
					      *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_nom *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_TEMPTRANS -
		    OPTIC_TABLETYPE_TEMP_NOM_MIN;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if ((param->temperature < range->tabletemp_extnom_min) ||
	    (param->temperature > range->tabletemp_extnom_max))
	    	return OPTIC_STATUS_POOR;

	if ((param->temp_corr < range->tabletemp_extcorr_min) ||
	    (param->temp_corr > range->tabletemp_extnom_max))
	    	return OPTIC_STATUS_POOR;

	temp = param->temperature - range->tabletemp_extnom_min;
	if (p_ctrl->table_temperature_nom == NULL)
		return OPTIC_STATUS_ERR;
	tab = &(p_ctrl->table_temperature_nom[temp]);
	tab->temptrans.temp_corr = param->temp_corr;
	tab->quality[t] = OPTIC_TABLEQUAL_FIXSET;

	return OPTIC_STATUS_OK;
}

/**
	Reads back the corrected external temparature from the
	translation table of a specified nominal external temperature.

	Note: Temperatures are not shiftet to use integer format.
*/
enum optic_errorcode cal_tcorrext_table_get ( struct optic_device *p_dev,
					      const struct optic_tcorrext_get_in
					      *param_in,
					      struct optic_tcorrext_get_out
					      *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint16_t temp;
	struct optic_table_temperature_nom *tab;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint8_t t = OPTIC_TABLETYPE_TEMPTRANS -
		    OPTIC_TABLETYPE_TEMP_NOM_MIN;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	if ((param_in->temperature < range->tabletemp_extnom_min) ||
	    (param_in->temperature > range->tabletemp_extnom_max))
	    	return OPTIC_STATUS_POOR;

	temp = param_in->temperature - range->tabletemp_extnom_min;

	memset ( param_out, 0, sizeof(struct optic_tcorrext_get_out) );

	if (p_ctrl->table_temperature_nom == NULL)
		return OPTIC_STATUS_ERR;
	tab = &(p_ctrl->table_temperature_nom[temp]);

	param_out->temp_corr = tab->temptrans.temp_corr;
	param_out->quality = tab->quality[t];

	return OPTIC_STATUS_OK;
}

/**
	Writes the initial bias current directly into MPD module.

	Note: Ibias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_bias_current_set ( struct optic_device *p_dev,
			 		         const struct optic_bias
			 		         *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	return optic_mpd_bias_set ( p_ctrl, param->bias_current );
}

/**
	Reads back the initial bias current directly from MPD module.

	Note: Ibias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_bias_current_get ( struct optic_device *p_dev,
					         struct optic_bias *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bias) );

	/* read (init) bias current */
	return optic_mpd_bias_get ( p_ctrl, true, &(param->bias_current) );
}

/**
	Writes the initial modulation current directly into MPD module.

	Note: Ibias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_mod_current_set ( struct optic_device *p_dev,
					        const struct optic_mod *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	return optic_mpd_mod_set ( p_ctrl, param->modulation_current );
}

/**
	Reads back the initial modulation current directly from MPD module.

	Note: Mod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_init_mod_current_get ( struct optic_device *p_dev,
				    	        struct optic_mod *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;


	/* read (init) modulation current */
	return optic_mpd_mod_get ( p_ctrl, true, &(param->modulation_current) );
}

/**
	Reads back the actual modulation current directly from MPD module.

	Note: Bias values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_actual_bias_current_get ( struct optic_device *p_dev,
					           struct optic_bias *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_activation predrv = OPTIC_DISABLE;
	enum optic_errorcode ret;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bias) );

	ret = optic_ll_fcsi_predriver_switch_get ( &predrv );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_OK;
	if (predrv == OPTIC_DISABLE)
		return OPTIC_STATUS_OK;

	/* read (actual) bias current */
	return optic_mpd_bias_get ( p_ctrl, false, &(param->bias_current) );
}

/**
	Reads back the actual modulation current directly from MPD module.

	Note: AMod values are shiftet by OPTIC_FLOAT2INTSHIFT_CURRENT
	      to use integer format.
*/
enum optic_errorcode cal_actual_mod_current_get ( struct optic_device *p_dev,
					          struct optic_mod *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_activation predrv = OPTIC_DISABLE;
	enum optic_errorcode ret;

	if (param == NULL)
		return OPTIC_STATUS_ERR;


	ret = optic_ll_fcsi_predriver_switch_get ( &predrv );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_OK;
	if (predrv == OPTIC_DISABLE)
		return OPTIC_STATUS_OK;

	/* read (actual) modulation current */
	return optic_mpd_mod_get ( p_ctrl, false,
					   &(param->modulation_current) );
}


/**
	Configures the TIA gain selector for the specified power level
	or global setting.

	Note: Tia gain selector specifies one of 4 fcsi settings
*/
enum optic_errorcode cal_mpd_gain_set ( struct optic_device *p_dev,
				        const struct optic_gain_set
				        *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	struct optic_config_monitor *monitor = &p_ctrl->config.monitor;
	enum optic_gainbank gainbank;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	gainbank =  param->gainbank;

	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;

	if (param->tia_gain_selector > 3)
		return OPTIC_STATUS_POOR;

	monitor->tia_gain_selector[gainbank] = param->tia_gain_selector;
	monitor->tia_gain_selector_quality[gainbank]= OPTIC_QUALITY_CALIBRATION;

	(void) optic_init_mpdcf ( p_ctrl, (uint8_t) gainbank );
	if ((p_ctrl->config.debug_mode == false) &&
	    ((uint32_t) powerlevel == (uint32_t) gainbank))
		optic_ll_mpd_gain_tia_set ( monitor->tia_gain_selector[gainbank] );
	return OPTIC_STATUS_OK;
}

/**
	Reads back the TIA gain selector of the specified power level or
	global setting.

	Note: Tia gain selector specifies one of 4 fcsi settings
*/
enum optic_errorcode cal_mpd_gain_get ( struct optic_device *p_dev,
					const struct optic_gain_get_in
					*param_in,
					struct optic_gain_get_out
					*param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_monitor *monitor = &p_ctrl->config.monitor;
	enum optic_gainbank gainbank;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	gainbank = param_in->gainbank;

	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;

	memset ( param_out, 0, sizeof(struct optic_gain_get_out) );

	param_out->tia_gain_selector = monitor->tia_gain_selector[gainbank];
	param_out->quality = monitor->tia_gain_selector_quality[gainbank];

	return OPTIC_STATUS_OK;
}

/**
	Configures the TIA gain selector specially for the debug mode.
	Debug mode can be deaktivated for this.

	Note: Tia gain selector specifies one of 4 fcsi settings
*/
enum optic_errorcode cal_mpd_dbg_gain_set ( struct optic_device *p_dev,
					       const struct
					       optic_dbg_gain *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;

	if (param->tia_gain_selector > 3)
		return OPTIC_STATUS_POOR;

	p_ctrl->config.debug.tia_gain_selector = param->tia_gain_selector;

	(void) optic_init_mpdcf ( p_ctrl, 0xFF );

	optic_ll_mpd_gain_tia_set ( p_ctrl->config.debug.tia_gain_selector );

	return OPTIC_STATUS_OK;
}

/**
	Reads back the TIA gain selector and the calibration current
	specially of the debug mode. Debug mode can be deaktivated for this.

	Note: Tia gain selector specifies one of 4 fcsi settings,
	      range of calibration current is limited to 2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_dbg_gain_get ( struct optic_device *p_dev,
					    struct optic_dbg_gain *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);

	if (param== NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_gain) );

	param->tia_gain_selector = debug->tia_gain_selector;

	return OPTIC_STATUS_OK;
}

/**
	Configures the calibration current for the specified power level
	or global setting.

	Note: range of calibration current is limited to 1 (open),
	      2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_cal_current_set ( struct optic_device *p_dev,
				               const struct optic_cal_set
				               *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_gainbank gainbank;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	gainbank =  param->gainbank;

	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;

	if ((param->cal_current != OPTIC_CAL_100UA) &&
	    (param->cal_current != OPTIC_CAL_1MA))
		return OPTIC_STATUS_POOR;

	p_ctrl->config.monitor.cal_current[gainbank] = param->cal_current;
	p_ctrl->config.monitor.cal_current_quality[gainbank] =
						OPTIC_QUALITY_CALIBRATION;

	return OPTIC_STATUS_OK;
}


/**
	Reads back the calibration current of the specified power level
	or global setting.

	Note: range of calibration current is limited to 1 (open),
	      2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_cal_current_get ( struct optic_device *p_dev,
				               const struct optic_cal_get_in
				               *param_in,
				               struct optic_cal_get_out
				               *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_gainbank gainbank;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	gainbank = param_in->gainbank;

	if (gainbank >= OPTIC_MPD_WIRE_GAINBANKS)
		return OPTIC_STATUS_POOR;

	memset ( param_out, 0, sizeof(struct optic_cal_get_out) );

	param_out->cal_current = p_ctrl->config.monitor.cal_current[gainbank];
	param_out->quality =
			p_ctrl->config.monitor.cal_current_quality[gainbank];

	return OPTIC_STATUS_OK;
}

/**
	Configures the calibration current specially for the debug mode.
	Debug mode can be deaktivated for this.

	Note: range of calibration current is limited to 1 (open),
	      2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_dbg_cal_current_set ( struct optic_device *p_dev,
					           const struct optic_dbg_cal
					           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;

	if ((param->cal_current != OPTIC_CAL_100UA) &&
	    (param->cal_current != OPTIC_CAL_1MA))
		return OPTIC_STATUS_POOR;

	p_ctrl->config.debug.cal_current = param->cal_current;

	return OPTIC_STATUS_OK;
}


/**
	Reads back the TIA gain selector and the calibration current
	specially of the debug mode. Debug mode can be deaktivated for this.

	Note: range of calibration current is limited to 2 (100uA) and 3 (1mA).
*/
enum optic_errorcode cal_mpd_dbg_cal_current_get ( struct optic_device *p_dev,
					           struct optic_dbg_cal *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);

	if (param== NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_cal) );

	param->cal_current = debug->cal_current;

	return OPTIC_STATUS_OK;
}

/**
	Sets the reference codewords Dref and Dcal_ref for P0 and P1 for
	the specified power level.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_ref_codeword_set ( struct optic_device *p_dev,
					        const struct
					        optic_refcw_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel powerlevel_set;
	enum optic_powerlevel powerlevel_act = p_ctrl->calibrate.powerlevel;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	powerlevel_set = param->powerlevel;

	if (powerlevel_set >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_ERR;

	p_ctrl->config.monitor.dcal_ref_p0[powerlevel_set] = (int16_t) param->dcal_ref_p0;
	p_ctrl->config.monitor.dcal_ref_p1[powerlevel_set] = (int16_t) param->dcal_ref_p1;
	p_ctrl->config.monitor.dref_p0[powerlevel_set] =     (int16_t) param->dref_p0;
	p_ctrl->config.monitor.dref_p1[powerlevel_set] =     (int16_t) param->dref_p1;

	p_ctrl->config.monitor.dref_quality[powerlevel_set] =
						OPTIC_QUALITY_CALIBRATION;

	if ((p_ctrl->config.debug_mode == false) &&
	    (powerlevel_set == powerlevel_act)) {
		return optic_mpd_ota_calibration ( p_ctrl );
	}

	return OPTIC_STATUS_OK;
}

/**
	Reads back the reference codewords Dref and Dcal_ref for P0 and P1 of
	the specified power level.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_ref_codeword_get ( struct optic_device *p_dev,
					        const struct optic_refcw_get_in
					        *param_in,
					        struct optic_refcw_get_out
					        *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel powerlevel;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	powerlevel = param_in->powerlevel;

	if (powerlevel >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_ERR;

	memset ( param_out, 0, sizeof(struct optic_refcw_get_out) );

	param_out->dcal_ref_p0 = p_ctrl->config.monitor.dcal_ref_p0[powerlevel];
	param_out->dcal_ref_p1 = p_ctrl->config.monitor.dcal_ref_p1[powerlevel];
	param_out->dref_p0 =     p_ctrl->config.monitor.dref_p0[powerlevel];
	param_out->dref_p1 =     p_ctrl->config.monitor.dref_p1[powerlevel];

	return OPTIC_STATUS_OK;
}

/**
	Sets the reference codewords Dref and Dcal_ref for P0 and P1
	specially for the debug mode. Debug mode can be deaktivated for this.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_ref_codeword_set ( struct optic_device *p_dev,
					            const struct optic_dbg_refcw
					            *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;		/* +4801 */

	p_ctrl->config.debug.dcal_ref_p0 = (int16_t) param->dcal_ref_p0;
	p_ctrl->config.debug.dcal_ref_p1 = (int16_t) param->dcal_ref_p1;
	p_ctrl->config.debug.dref_p0 =     (int16_t) param->dref_p0;
	p_ctrl->config.debug.dref_p1 =     (int16_t) param->dref_p1;

	return optic_mpd_ota_calibration ( p_ctrl );
}

/**
	Reads back the reference codewords Dref and Dcal_ref for P0 and P1
	specially of the debug mode. Debug mode can be deaktivated for this.

	Note: Reference codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_ref_codeword_get ( struct optic_device *p_dev,
					            struct optic_dbg_refcw
					            *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_debug *debug = &(p_ctrl->config.debug);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_refcw) );

	param->dcal_ref_p0 = debug->dcal_ref_p0;
	param->dcal_ref_p1 = debug->dcal_ref_p1;
	param->dref_p0 =     debug->dref_p0;
	param->dref_p1 =     debug->dref_p1;

	return OPTIC_STATUS_OK;
}

/**
	Sets the TIA offset and P1 offset delta for the specified power level
	or the global setting (used for coarse/fine ratio calculation).
	Offsets can be measured by driver by offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_offset_set ( struct optic_device *p_dev,
					      const struct optic_tia_offset_set
					      *param )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_powerlevel powerlevel = p_ctrl->calibrate.powerlevel;
	enum optic_gainbank gainbank, gainbank_active;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	gainbank =  param->gainbank;

	if (gainbank >= OPTIC_GAINBANK_MAX)
		return OPTIC_STATUS_POOR;

	ret = optic_powerlevel2gainbank ( powerlevel, &gainbank_active );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	cal->dac_offset_tia_c[gainbank] =      param->mpd_offset_coarse;
	cal->dac_offset_tia_f[gainbank] =      param->mpd_offset_fine;
	/* 999o — the P0 delta.  THIS IS THE WRITER THAT MAKES THE READ IN
	   optic_mpd_codeword_set NON-VACUOUS; see the patch header. */
	cal->dac_offset_delta_p0_c[gainbank] = param->delta_offset_p0_coarse;
	cal->dac_offset_delta_p0_f[gainbank] = param->delta_offset_p0_fine;
	cal->dac_offset_delta_p1_c[gainbank] = param->delta_offset_p1_coarse;
	cal->dac_offset_delta_p1_f[gainbank] = param->delta_offset_p1_fine;

	if ((p_ctrl->config.debug_mode == false) &&
	    (gainbank == gainbank_active)) {
		ret = optic_mpd_tia_offset_set ( p_ctrl, gainbank );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	return OPTIC_STATUS_OK;
}

/**
	Reads back the TIA offset and P1 offset delta of the specified
	powerlevel or the global setting (used for coarse/fine ratio
	calculation).
	Offsets can be measured by driver by offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_offset_get ( struct optic_device *p_dev,
					      const struct
					      optic_tia_offset_get_in
					      *param_in,
					      struct optic_tia_offset_get_out
					      *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	enum optic_gainbank gainbank;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	gainbank = param_in->gainbank;

	if (gainbank >= OPTIC_GAINBANK_MAX)
		return OPTIC_STATUS_ERR;

	memset ( param_out, 0, sizeof(struct optic_tia_offset_get_out) );

	param_out->mpd_offset_coarse =    cal->dac_offset_tia_c[gainbank];
	param_out->mpd_offset_fine =      cal->dac_offset_tia_f[gainbank];
	param_out->delta_offset_p0_coarse = cal->dac_offset_delta_p0_c[gainbank];
	param_out->delta_offset_p0_fine =   cal->dac_offset_delta_p0_f[gainbank];
	param_out->delta_offset_p1_coarse = cal->dac_offset_delta_p1_c[gainbank];
	param_out->delta_offset_p1_fine =   cal->dac_offset_delta_p1_f[gainbank];

	return OPTIC_STATUS_OK;
}

/**
	Sets the TIA offset and P1 offset delta specially for the debug mode.
	Offsets can be measured by driver via offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_offset_set ( struct optic_device *p_dev,
					          const struct
					          optic_dbg_tia_offset *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;

	cal->dbg_dac_offset_tia_c =      param->mpd_offset_coarse;
	cal->dbg_dac_offset_tia_f =      param->mpd_offset_fine;
	cal->dbg_dac_offset_delta_p0_c = param->delta_offset_p0_coarse;
	cal->dbg_dac_offset_delta_p0_f = param->delta_offset_p0_fine;
	cal->dbg_dac_offset_delta_p1_c = param->delta_offset_p1_coarse;
	cal->dbg_dac_offset_delta_p1_f = param->delta_offset_p1_fine;

	return optic_mpd_tia_offset_set ( p_ctrl, OPTIC_GAINBANK_MAX );
}

/**
	Reads back the TIA offset and P1 offset delta specially of
	the debug mode.
	Offsets can be measured by driver via offset cancellation.

	Note: Offset values are not shifted to use integer format.
*/
enum optic_errorcode cal_mpd_dbg_offset_get ( struct optic_device *p_dev,
					          struct optic_dbg_tia_offset
					          *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_tia_offset) );

	param->mpd_offset_coarse =    cal->dbg_dac_offset_tia_c;
	param->mpd_offset_fine =      cal->dbg_dac_offset_tia_f;
	param->delta_offset_p0_coarse = cal->dbg_dac_offset_delta_p0_c;
	param->delta_offset_p0_fine =   cal->dbg_dac_offset_delta_p0_f;
	param->delta_offset_p1_coarse = cal->dbg_dac_offset_delta_p1_c;
	param->delta_offset_p1_fine =   cal->dbg_dac_offset_delta_p1_f;

	return OPTIC_STATUS_OK;
}

/**
	Starts the offset cancellation.
	In case of debug mode: TIA offset and P1 offset delta are measured
	for corresponding debug TIA gain / calibration current.
	In case of normal mode: TIA offset and P1 offset delta are measured
	for all 3 power level and the global TIA gain / calibration current
	(global offset is used for coarse/fineratio calculation)

	Note: In normal mode offset cancellation is always followed by
	      new DAC level configuration, so offset cancellation don't
	      care about recovering level DAC.
	      Therefore calibration/debug start of offset cancellation have
	      to recover DAC level setting.
	Note: All MPD DAC accessing routines have to block access via dac_lock!
*/
enum optic_errorcode cal_mpd_offset_find ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_ERR;

	return optic_mpd_ota_calibration ( p_ctrl );
}
/**
	Sets the level DAC codeword for P0 or P1 level DAC.
	Level DAC codewords can be measured by driver via MPD calibration.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
	Note: All MPD DAC accessing routines have to block access via dac_lock!
*/
enum optic_errorcode cal_mpd_level_set ( struct optic_device *p_dev,
					 const struct optic_level_set *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	bool p0;

	switch (param->level_select) {
	case 0:
		p_ctrl->calibrate.digit_codeword_p0 = (int16_t) param->mpd_target;
		p0 = true;
		break;
	case 1:
		p_ctrl->calibrate.digit_codeword_p1 = (int16_t) param->mpd_target;
		p0 = false;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_ERR;

	ret = optic_mpd_codeword_set ( p_ctrl, p0 );

	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);

	return ret;
}

/**
	Reads back the level DAC codeword of P0 or P1 level DAC.
	Level DAC codewords can be measured by driver via MPD calibration.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_DREF
	      to use integer format.
*/
enum optic_errorcode cal_mpd_level_get ( struct optic_device *p_dev,
					 const struct optic_level_get_in
					 *param_in,
					 struct optic_level_get_out
					 *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint8_t level_select;
	uint8_t pl = p_ctrl->calibrate.powerlevel;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	level_select = param_in->level_select;

	memset ( param_out, 0, sizeof(struct optic_level_get_out) );

	switch (level_select) {
	case 0:
		param_out->gain_correction = (p_ctrl->config.debug_mode == true)
			? p_ctrl->calibrate.dbg_gain_correct_p0
			: p_ctrl->calibrate.gain_correct_p0[pl];
		param_out->mpd_target =
			(int16_t) p_ctrl->calibrate.digit_codeword_p0;
		param_out->mpd_actual = p_ctrl->calibrate.mpd_actual_p0;
		param_out->variation  = p_ctrl->calibrate.variation_p0;
		break;
	case 1:
		param_out->gain_correction = (p_ctrl->config.debug_mode == true)
			? p_ctrl->calibrate.dbg_gain_correct_p1
			: p_ctrl->calibrate.gain_correct_p1[pl];
		param_out->mpd_target =
			(int16_t) p_ctrl->calibrate.digit_codeword_p1;
		param_out->mpd_actual = p_ctrl->calibrate.mpd_actual_p1;
		param_out->variation  = p_ctrl->calibrate.variation_p1;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

/**
	Starts the MPD calibration to calculate and set P0 and P1 level DAC
	codewords.
	Starting with offset cancelation (like in internal flow) is optional.

	Note: All MPD DAC accessing routines have to block access via dac_lock!
	      This is covered by internal routine optic_ll_mpd_calibrate()
*/
enum optic_errorcode cal_mpd_level_find ( struct optic_device *p_dev,
				          const struct optic_level_find_in
					  *param_in,
					  struct optic_level_find_out
					  *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint32_t offset_cancellation, tia_input, burst;
	int16_t p0_coarse = 0, p0_fine = 0, p1_coarse = 0, p1_fine = 0;
	int16_t d_p0_c, d_p0_f, d_p1_c, d_p1_f;
	uint16_t cfr_p0, cfr_p1, corr;
	uint8_t pl = p_ctrl->calibrate.powerlevel;

	if (p_ctrl->config.debug_mode == true) {
		d_p0_c = p_ctrl->calibrate.dbg_dac_offset_delta_p0_c;
		d_p0_f = p_ctrl->calibrate.dbg_dac_offset_delta_p0_f;
		cfr_p0 = p_ctrl->calibrate.dbg_ratio_p0;
		d_p1_c = p_ctrl->calibrate.dbg_dac_offset_delta_p1_c;
		d_p1_f = p_ctrl->calibrate.dbg_dac_offset_delta_p1_f;
		cfr_p1 = p_ctrl->calibrate.dbg_ratio_p1;
	} else {
		d_p0_c = p_ctrl->calibrate.dac_offset_delta_p0_c[pl];
		d_p0_f = p_ctrl->calibrate.dac_offset_delta_p0_f[pl];
		cfr_p0 = p_ctrl->calibrate.ratio_p0[pl];
		d_p1_c = p_ctrl->calibrate.dac_offset_delta_p1_c[pl];
		d_p1_f = p_ctrl->calibrate.dac_offset_delta_p1_f[pl];
		cfr_p1 = p_ctrl->calibrate.ratio_p1[pl];
	}

	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_ERR;

	offset_cancellation = param_in->offset_cancellation;
	tia_input           = param_in->tia_input;
	burst               = param_in->burst;

	memset ( param_out, 0, sizeof(struct optic_level_find_out) );

	if (offset_cancellation != 0) {
		ret = optic_mpd_ota_calibration ( p_ctrl );
		if (ret != OPTIC_STATUS_OK)
			OPTIC_DEBUG_ERR("MPD OTA calibration failed! (%d)", ret);
	}

	ret = optic_mpd_actual_levels ( p_ctrl, tia_input, burst,
					&p0_coarse, &p0_fine,
					&(param_out->level_p0),
					&p1_coarse, &p1_fine,
					&(param_out->level_p1) );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = OPTIC_STATUS_OK;
	if (!OPTIC_LEVEL_IS_VALID(param_out->level_p0) &&
	    !OPTIC_LEVEL_IS_VALID(param_out->level_p1))
		ret = OPTIC_STATUS_MPD_LEVEL_NOT_FOUND;

	if (OPTIC_LEVEL_IN_CORRECTION_RANGE(param_out->level_p0)) {
		enum optic_errorcode c;
		int16_t lvl = 0;
		c = optic_ll_mpd_cf_to_level ( d_p0_c, d_p0_f, cfr_p0, &lvl );
		if (c != OPTIC_STATUS_OK)
			return c;
		corr = (uint16_t) lvl;
		param_out->level_p0 =
			(int16_t)((uint16_t)param_out->level_p0 - corr);
	}
	if (OPTIC_LEVEL_IN_CORRECTION_RANGE(param_out->level_p1)) {
		enum optic_errorcode c;
		int16_t lvl = 0;
		c = optic_ll_mpd_cf_to_level ( d_p1_c, d_p1_f, cfr_p1, &lvl );
		if (c != OPTIC_STATUS_OK)
			return c;
		corr = (uint16_t) lvl;
		param_out->level_p1 =
			(int16_t)((uint16_t)param_out->level_p1 - corr);
	}

	return ret;
}

/**
	Sets the coarse/fine ratio of the MPD OTA offset DAC and the P0/P1 level DAC, for
	the transmit power level given in the payload.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO
	      to use integer format.
*/
enum optic_errorcode cal_cfratio_set ( struct optic_device *p_dev,
				       const struct optic_cfratio_set
				       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint32_t pl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	pl = (uint32_t) param->pl;

	if (pl >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_POOR;		/* -4001 */

	p_ctrl->coarse_fine_ratio_mpd[pl] = param->coarse_fine_ratio_mpd;	/* 0x514[pl] */
	p_ctrl->calibrate.ratio_p0[pl]    = param->coarse_fine_ratio_p0;	/* 0x51a[pl] */
	p_ctrl->calibrate.ratio_p1[pl]    = param->coarse_fine_ratio_p1;	/* 0x520[pl] */

	return OPTIC_STATUS_OK;
}

/**
	Reads back the coarse/fine ratio of the MPD OTA offset DAC and the P0/P1 level DAC,
	for the transmit power level given in the payload.

	Note: codewords are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO
	      to use integer format.
*/
enum optic_errorcode cal_cfratio_get ( struct optic_device *p_dev,
				       const struct optic_cfratio_get_in
				       *param_in,
				       struct optic_cfratio *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint32_t pl;

	/* Both pointers are checked and both give the SAME -1. */
	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	pl = (uint32_t) param_in->pl;

	memset ( param_out, 0, sizeof(struct optic_cfratio) );

	/* 🔴 BENCH_DEVIATION, same call and same reasoning as cal_cfratio_set above — this
	   direction is an out-of-bounds READ rather than a write.  See that comment for the
	   cost and the re-eval trigger. */
	if (pl >= OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_ERR;

	param_out->coarse_fine_ratio_mpd = p_ctrl->coarse_fine_ratio_mpd[pl];	/* 0x514[pl] */
	param_out->coarse_fine_ratio_p0  = p_ctrl->calibrate.ratio_p0[pl];	/* 0x51a[pl] */
	param_out->coarse_fine_ratio_p1  = p_ctrl->calibrate.ratio_p1[pl];	/* 0x520[pl] */

	return OPTIC_STATUS_OK;
}

/**
	Sets the DEBUG coarse/fine ratio shadows for the MPD OTA offset DAC and the P0/P1
	level DACs. Debug mode has to be activated for this.

	Note: ratios are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO to use integer
	      format.
*/
enum optic_errorcode cal_dbg_cfratio_set ( struct optic_device *p_dev,
					   const struct optic_cfratio
					   *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;

	p_ctrl->dbg_coarse_fine_ratio_mpd = param->coarse_fine_ratio_mpd;	/* 0x53e */
	p_ctrl->calibrate.dbg_ratio_p0    = param->coarse_fine_ratio_p0;	/* 0x540 */
	p_ctrl->calibrate.dbg_ratio_p1    = param->coarse_fine_ratio_p1;	/* 0x542 */

	return OPTIC_STATUS_OK;
}

/**
	Reads back the DEBUG coarse/fine ratio shadows for the MPD OTA offset DAC and the
	P0/P1 level DACs.

	Note: ratios are shifted by OPTIC_FLOAT2INTSHIFT_COARSEFINERATIO to use integer
	      format.
*/
enum optic_errorcode cal_dbg_cfratio_get ( struct optic_device *p_dev,
					   struct optic_cfratio *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_cfratio) );

	/* ⚠⚠ THE OWNER TRAP: the _mpd cell is a DIRECT struct optic_control member while
	     the two _p cells live under .calibrate.  Grepping the field name finds them; it
	     does not tell you the owner. */
	param->coarse_fine_ratio_mpd = p_ctrl->dbg_coarse_fine_ratio_mpd;	/* 0x53e */
	param->coarse_fine_ratio_p0  = p_ctrl->calibrate.dbg_ratio_p0;		/* 0x540 */
	param->coarse_fine_ratio_p1  = p_ctrl->calibrate.dbg_ratio_p1;		/* 0x542 */

	return OPTIC_STATUS_OK;
}


enum optic_errorcode cal_mpd_powersave_set ( struct optic_device *p_dev,
					     const struct optic_powersave
					     *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	p_ctrl->config.monitor.powersave = param->powersave;

	return optic_powersave_set ( p_ctrl );
}

enum optic_errorcode cal_mpd_powersave_get ( struct optic_device *p_dev,
					     struct optic_powersave *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_activation powerdown;
	enum optic_errorcode ret;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_powersave) );

	param->powersave = p_ctrl->config.monitor.powersave;

	ret = optic_ll_mpd_powersave_get ( &powerdown );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (p_ctrl->config.monitor.powersave != powerdown)
		return OPTIC_STATUS_ERR;

	return OPTIC_STATUS_OK;
}


enum optic_errorcode cal_dcdc_apd_voltage_set ( struct optic_device *p_dev,
					        const struct optic_voltage
					        *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t vapd = param->voltage_val;

	if ((vapd < p_ctrl->config.range.vapd_min) ||
	    (vapd > p_ctrl->config.range.vapd_max)) {
		OPTIC_DEBUG_ERR("APD voltage range %d < %d < %d",
				p_ctrl->config.range.vapd_min, vapd,
				p_ctrl->config.range.vapd_max);
		return OPTIC_STATUS_DCDC_APD_RANGE;			/* -4504 */
	}
#ifdef __KERNEL__
	local_bh_disable ();
#endif
	p_ctrl->calibrate.vapd_target = vapd;
	ret = optic_dcdc_apd_voltage_set ( p_ctrl, vapd, p_ctrl->calibrate.sat_target );
#ifdef __KERNEL__
	local_bh_enable ();
#endif
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return ret;
}

enum optic_errorcode cal_dcdc_apd_voltage_get ( struct optic_device *p_dev,
					        struct optic_voltage *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t voltage;
	int16_t reg_error;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_voltage) );

	ret = optic_dcdc_apd_voltage_get ( p_ctrl, &voltage, &reg_error );

	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->voltage_val = voltage;
	return ret;
}

enum optic_errorcode cal_fusing_get ( struct optic_device *p_dev,
				      struct optic_fusing *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_fusing) );

	param->format           = optic_ll_fuse_format_get ();

	param->vcal_mm20        = p_ctrl->config.fuses.vcal_mm20;
	param->vcal_mm100       = p_ctrl->config.fuses.vcal_mm100;
	param->vcal_mm400       = p_ctrl->config.fuses.vcal_mm400;
	param->rcal_mm          = p_ctrl->config.fuses.rcal_mm;
	param->temp_mm          = p_ctrl->config.fuses.temp_mm;
	param->tbgp             = p_ctrl->config.fuses.tbgp;
	param->vbgp             = p_ctrl->config.fuses.vbgp;
	param->irefbgp          = p_ctrl->config.fuses.irefbgp;
	param->gain_dac_drive   = p_ctrl->config.fuses.gain_dac_drive;
	param->gain_dac_bias    = p_ctrl->config.fuses.gain_dac_bias;
	param->offset_dcdc_ddr  = p_ctrl->config.fuses.offset_dcdc_ddr;
	param->gain_dcdc_ddr    = p_ctrl->config.fuses.gain_dcdc_ddr;
	param->offset_dcdc_core = p_ctrl->config.fuses.offset_dcdc_core;
	param->gain_dcdc_core   = p_ctrl->config.fuses.gain_dcdc_core;
	param->offset_dcdc_apd  = p_ctrl->config.fuses.offset_dcdc_apd;
	param->gain_dcdc_apd    = p_ctrl->config.fuses.gain_dcdc_apd;

	return OPTIC_STATUS_OK;
}

#ifdef __KERNEL__
/* one sweep at a time: the sweep's buffer, event and sample count belong to the device, not to the caller */
static unsigned long optic_rssi_sweep_busy;
#endif

enum optic_errorcode cal_measure_rssi_1490_get ( struct optic_device *p_dev,
	const struct optic_measure_rssi_1490_get_in *param_in,
	struct optic_measure_rssi_1490_get_out *param_out )

{
	uint8_t i;
	uint16_t rssi1490_current;
	int32_t sum = 0;
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config_measurement *meas = &(p_ctrl->config.measurement);
	struct optic_ocal *ocal = &(p_ctrl->calibrate.measurement.ocal);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_errorcode sweep_ret;

	if (param_in->number == 0)
		return OPTIC_STATUS_INVAL;
	if (p_ctrl->state.buffer[p_ctrl->state.index_buffer] != OPTIC_STATE_RUN)
		return OPTIC_STATUS_WRONG_STATE;
#ifdef __KERNEL__
	/* a sweep is running: refused, "try again" */
	if (test_and_set_bit_lock ( 0, &optic_rssi_sweep_busy ))
		return OPTIC_STATUS_MODESET_FAIL;
#endif
#ifndef OPTIC_LIBRARY
	if (IFXOS_EventInit ( &(ocal->event_measure) ) != IFX_SUCCESS ) {
#ifdef __KERNEL__
		clear_bit_unlock ( 0, &optic_rssi_sweep_busy );
#endif
		return OPTIC_STATUS_INIT_FAIL;
	}
	ocal->measure_buffer = (uint16_t*) IFXOS_MemAlloc( sizeof(uint16_t) *
							   param_in->number );
	if (ocal->measure_buffer == NULL) {
		IFXOS_EventDelete ( &(ocal->event_measure) );
#ifdef __KERNEL__
		clear_bit_unlock ( 0, &optic_rssi_sweep_busy );
#endif
		return OPTIC_STATUS_ALLOC_ERR;
	}
#endif

	ocal->measure_number = param_in->number;
	ocal->measure_index = 0;
	p_ctrl->calibrate.measurement.mode = OPTIC_MEASUREMODE_OCAL;

#ifndef OPTIC_LIBRARY
	/* wait for Activating */
	if (IFXOS_EventWait ( &(ocal->event_measure), 10000, NULL )
		!= IFX_SUCCESS) {

		ret = optic_state_set ( p_ctrl, OPTIC_STATE_RUN );
		p_ctrl->calibrate.measurement.mode = OPTIC_MEASUREMODE_INIT;
		if ((int32_t) ret >= 0)
			ret = OPTIC_STATUS_ERR;

		goto RSSI_1490_GET_END;
	}
#endif

	for (i=0; i<ocal->measure_number; i++) {
		ret = optic_calc_current_1490 ( meas->rssi_1490_mode,
						ocal->measure_buffer[i],
						p_ctrl->config.dcdc_apd.ext_att,
						meas->rssi_1490_shunt_res,
	                    cal->current_offset,
	                    &(p_ctrl->config.fuses),
						&rssi1490_current );
		sum += rssi1490_current;

		if (param_in->p_data != NULL)
			param_in->p_data[i] = rssi1490_current;

		if (ret != OPTIC_STATUS_OK)
			break;
	}

#ifndef OPTIC_LIBRARY
RSSI_1490_GET_END:
	{
		uint16_t *buf = ocal->measure_buffer;

		ocal->measure_buffer = NULL;
		IFXOS_MemFree (buf);
	}
	IFXOS_EventDelete ( &(ocal->event_measure) );
#ifdef __KERNEL__
	clear_bit_unlock ( 0, &optic_rssi_sweep_busy );
#endif
#endif
	sweep_ret = ret;
	param_out->average = (uint16_t) optic_div_round_u32 ( abs(sum),
						      ocal->measure_number,
						      &ret );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return (sweep_ret != OPTIC_STATUS_OK) ? sweep_ret : ret;
}

enum optic_errorcode cal_current_offset_get( struct optic_device *p_dev,
				             struct optic_current_fine *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_current_fine) );

	param->current_fine_val = p_ctrl->calibrate.current_offset;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode cal_rx_offset_set ( struct optic_device *p_dev,
					 const struct optic_rx_offset *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	p_ctrl->calibrate.rx_offset = param->rx_offset;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode cal_rx_offset_get ( struct optic_device *p_dev,
					 struct optic_rx_offset *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_rx_offset) );

	param->rx_offset = p_ctrl->calibrate.rx_offset;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode cal_rx_offset_find ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;

	switch (p_ctrl->config.mode) {
	case OPTIC_OMU:
		ret = optic_ll_rx_offset_cancel ( OPTIC_RX_DATA_HIGH,
						  &(p_ctrl->calibrate.
								   rx_offset) );
		break;
	case OPTIC_BOSA:
		ret = optic_ll_rx_offset_cancel ( OPTIC_RX_DATA_LOW,
						  &(p_ctrl->calibrate.
								   rx_offset) );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_ll_rx_offset_cancel: %d", ret);
		return ret;
	}

	return ret;
}


/* ------------------------------------------------------------------------- */

typedef char optic_level_set_is_5[(sizeof (struct optic_level_set) == 5) ? 1 : -1];
typedef char optic_level_get_out_is_12[
	(sizeof (struct optic_level_get_out) == 12) ? 1 : -1];

enum optic_errorcode cal_dbg_gain_correction_get ( struct optic_device *p_dev,
						   struct optic_gain_correction_dbg
						   *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_gain_correction_dbg) );

	param->corrfactor_p0 = p_ctrl->calibrate.dbg_gain_correct_p0;	/* 0x544 */
	param->corrfactor_p1 = p_ctrl->calibrate.dbg_gain_correct_p1;	/* 0x546 */

	return OPTIC_STATUS_OK;
}

/**
	Configures the P0/P1 gain correction factors specially for the debug mode.
	Debug mode has to be activated for this.
*/
enum optic_errorcode cal_dbg_gain_correction_set ( struct optic_device *p_dev,
						   const struct
						   optic_gain_correction_dbg
						   *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;

	p_ctrl->calibrate.dbg_gain_correct_p0 = param->corrfactor_p0;	/* 0x544 */
	p_ctrl->calibrate.dbg_gain_correct_p1 = param->corrfactor_p1;	/* 0x546 */

	return OPTIC_STATUS_OK;
}

/**
	Configures the P0 gain correction factor of the specified power level.

	Note: The wire payload also carries corrfactor_p1, which 7.5.1 does NOT apply.
*/
enum optic_errorcode cal_gain_correction_set ( struct optic_device *p_dev,
					       const struct
					       optic_gain_correction_set
					       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel pl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	pl = param->pl;

	if (pl >= OPTIC_POWERLEVEL_MAX)			/* BENCH_DEVIATION, see the block above */
		return OPTIC_STATUS_POOR;		/* -4001 */

	p_ctrl->calibrate.gain_correct_p0[pl] = param->corrfactor_p0;	/* 0x526 + 2*pl */

	return OPTIC_STATUS_OK;
}

/**
	Reads back the P0/P1 gain correction factors of the specified power level.
*/
enum optic_errorcode cal_gain_correction_get ( struct optic_device *p_dev,
					       const struct
					       optic_gain_correction_get_in
					       *param_in,
					       struct
					       optic_gain_correction_get_out
					       *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_powerlevel pl;

	if ((param_in == NULL) || (param_out == NULL))
		return OPTIC_STATUS_ERR;

	pl = param_in->pl;

	/* `-1', not `-4001': the getter convention. Full rationale in
	   cal_cfratio_get above; the two SETTERS in this family correctly keep -4001. */
	if (pl >= OPTIC_POWERLEVEL_MAX)			/* BENCH_DEVIATION, see the block above */
		return OPTIC_STATUS_ERR;

	memset ( param_out, 0, sizeof(struct optic_gain_correction_get_out) );

	param_out->corrfactor_p0 = p_ctrl->calibrate.gain_correct_p0[pl];	/* 0x526+2pl */
	param_out->corrfactor_p1 = p_ctrl->calibrate.gain_correct_p1[pl];	/* 0x52c+2pl */

	return OPTIC_STATUS_OK;
}

/**
	Starts the MPD target-level calibration for the P0 and P1 levels from a given
	bias/modulation current and target pair.

	Note: This is a LONG operation: its MPD sweeps busy-wait for minutes.
*/
enum optic_errorcode cal_target_level_find ( struct optic_device *p_dev,
					     const struct
					     optic_target_level_find_in
					     *param_in,
					     struct optic_level_find_out
					     *param_out )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint16_t bias_current, mod_current, bias_target, mod_target;


	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_ERR;

	bias_current = param_in->bias_current;
	mod_current  = param_in->mod_current;
	bias_target  = param_in->bias_target;
	mod_target   = param_in->mod_target;

	memset ( param_out, 0, sizeof(struct optic_level_find_out) );

	ret = optic_target_level_find ( p_ctrl, bias_current, mod_current,
					bias_target, mod_target,
					&param_out->level_p0,
					&param_out->level_p1 );

	if (ret != OPTIC_STATUS_OK)
		return ret;

	if (OPTIC_LEVEL_IS_VALID(param_out->level_p0))
		return OPTIC_STATUS_OK;
	if (OPTIC_LEVEL_IS_VALID(param_out->level_p1))
		return OPTIC_STATUS_OK;

	return OPTIC_STATUS_MPD_LEVEL_NOT_FOUND;
}


/**
	Reads back the MPD crosstalk debug override.
*/
enum optic_errorcode cal_dbg_mpdxt_get ( struct optic_device *p_dev,
					 struct optic_dbg_mpdxt *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_mpdxt) );

	param->mpd_xt = p_ctrl->config.debug.mpd_xt;		/* 0x720 */

	/* ⛔ NO debug gate on the GET side.  Verified absence; all 8 module sites of the +4801
	   literal are SETTERS.  Do not "normalise" this against its setter twin. */
	return OPTIC_STATUS_OK;
}

/**
	Configures the MPD crosstalk override for the debug mode.
	Debug mode has to be activated for this.
*/
enum optic_errorcode cal_dbg_mpdxt_set ( struct optic_device *p_dev,
					 const struct optic_dbg_mpdxt *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;

	p_ctrl->config.debug.mpd_xt = param->mpd_xt;		/* 0x720 */

	return OPTIC_STATUS_OK;
}

/**
	Reads back the Imod scale-factor debug override.
*/
enum optic_errorcode cal_dbg_scalefactor_get ( struct optic_device *p_dev,
					       struct optic_dbg_scalefactor *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_dbg_scalefactor) );

	/* ⛔ RAW, NOT SHIFTED.  The cell is Q11 but the ioctl carries the stored uint16_t; the
	   /proc printer is where optic_float2int(v, 11, 1000) belongs. */
	param->scalefactor_mod = p_ctrl->config.debug.scalefactor_mod;	/* 0x716 */

	return OPTIC_STATUS_OK;
}

/**
	Configures the Imod scale factor specially for the debug mode.
	Debug mode has to be activated for this.
*/
enum optic_errorcode cal_dbg_scalefactor_set ( struct optic_device *p_dev,
					       const struct optic_dbg_scalefactor
					       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	if (p_ctrl->config.debug_mode == false)
		return OPTIC_STATUS_CAL_DEBUG_DISABLED;

	p_ctrl->config.debug.scalefactor_mod = param->scalefactor_mod;	/* 0x716 */

	return OPTIC_STATUS_OK;
}

/**
	Sets the laser age (system timestamp) and notifies the application.
*/
enum optic_errorcode cal_laser_age_set ( struct optic_device *p_dev,
					 const struct optic_timestamp *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	cal->timestamp = param->seconds;

#ifndef OPTIC_LIBRARY
	(void) optic_fifo_write ( &(p_ctrl->event_worker),
				  &p_ctrl->fifo_worker,
				  OPTIC_FIFO_TIMESTAMP,
				  (void*) &(cal->timestamp),
				  sizeof(cal->timestamp) );
#endif

	return OPTIC_STATUS_OK;
}

/**
	Reads back the MPD trimming flags.
*/
enum optic_errorcode cal_mpd_trimming_get ( struct optic_device *p_dev,
					    struct optic_mpd_trimming *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	param->p0_gain_cal     = cal->p0_gain_cal;	/* 0x5b8 */
	param->p1_gain_cal     = cal->p1_gain_cal;	/* 0x5bc */
	param->tia_offset_cal  = cal->tia_offset_cal;	/* 0x5c0 */
	param->p1_delta_offset = cal->p1_delta_offset;	/* 0x5c8 -- note the hole at 0x5c4 */
	param->p0_mpdxt_cal    = cal->p0_mpdxt_cal;	/* 0x5cc */

	return OPTIC_STATUS_OK;
}

/**
	Configures the MPD trimming flags.
*/
enum optic_errorcode cal_mpd_trimming_set ( struct optic_device *p_dev,
					    const struct optic_mpd_trimming
					    *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	cal->p0_gain_cal     = param->p0_gain_cal;
	cal->p1_gain_cal     = param->p1_gain_cal;
	cal->tia_offset_cal  = param->tia_offset_cal;
	cal->p1_delta_offset = param->p1_delta_offset;
	cal->p0_mpdxt_cal    = param->p0_mpdxt_cal;

	return OPTIC_STATUS_OK;
}

typedef char optic_dbg_mpdxt_is_2[(sizeof (struct optic_dbg_mpdxt) == 2) ? 1 : -1];
typedef char optic_dbg_scalefactor_is_2[
	(sizeof (struct optic_dbg_scalefactor) == 2) ? 1 : -1];
typedef char optic_mpd_trimming_is_20[(sizeof (struct optic_mpd_trimming) == 20) ? 1 : -1];
typedef char optic_timestamp_is_4[(sizeof (struct optic_timestamp) == 4) ? 1 : -1];
/* The gain-correction / target-level payload sizes.  The two UNION asserts matter as
   much as the struct ones: the _IOWR ids for slots 61 and 63 encode max(in,out), so a union
   that drifts produces an id stock userland will not match. */
typedef char optic751_gain_correction_dbg_is_4[
	(sizeof (struct optic_gain_correction_dbg) == 4) ? 1 : -1];
typedef char optic751_gain_correction_set_is_8[
	(sizeof (struct optic_gain_correction_set) == 8) ? 1 : -1];
typedef char optic751_gain_correction_get_in_is_4[
	(sizeof (struct optic_gain_correction_get_in) == 4) ? 1 : -1];
typedef char optic751_gain_correction_get_out_is_4[
	(sizeof (struct optic_gain_correction_get_out) == 4) ? 1 : -1];
typedef char optic751_gain_correction_get_is_4[
	(sizeof (union optic_gain_correction_get) == 4) ? 1 : -1];
typedef char optic751_target_level_find_in_is_8[
	(sizeof (struct optic_target_level_find_in) == 8) ? 1 : -1];
typedef char optic751_target_level_find_union_is_8[
	(sizeof (union optic_target_level_find) == 8) ? 1 : -1];
/* The cfratio payload sizes.  struct optic_cfratio serves THREE slots (55 OUT,
   56 IN, 57 OUT) and its ids 0xc006d037 / 0x8006d038 / 0x4006d039 all encode 6 in the 13
   size bits at bit 16, so a drift here is a wire-ABI break at three verbs at once.
   ⭐ optic_cfratio_set == 10 is only reachable with NO padding: naturally aligned that
     struct would be 12, so this assert is what makes __PACKED__ load-bearing rather than
     decorative. */
typedef char optic751_cfratio_is_6[(sizeof (struct optic_cfratio) == 6) ? 1 : -1];
typedef char optic751_cfratio_set_is_10[
	(sizeof (struct optic_cfratio_set) == 10) ? 1 : -1];
typedef char optic751_cfratio_get_in_is_4[
	(sizeof (struct optic_cfratio_get_in) == 4) ? 1 : -1];
typedef char optic751_cfratio_get_is_6[
	(sizeof (union optic_cfratio_get) == 6) ? 1 : -1];

const struct optic_entry cal_function_table[OPTIC_CAL_MAX] =
{
/*  0 */  TE0    (FIO_CAL_DEBUG_ENABLE,                 cal_debug_enable),
/*  1 */  TE0    (FIO_CAL_DEBUG_DISABLE,                cal_debug_disable),
/*  2 */  TE0    (FIO_CAL_MM_ENABLE,                    cal_mm_enable),
/*  3 */  TE0    (FIO_CAL_MM_DISABLE,                   cal_mm_disable),
/*  4 */  TE1out (FIO_CAL_DEBUG_STATUS_GET,             sizeof(struct optic_debug_status),
							cal_debug_status_get),
/*  5 */  TE1out (FIO_CAL_LASER_AGE_GET,                sizeof(struct optic_timestamp),
                                        	        cal_laser_age_get),
/*  6 */  TE1in  (FIO_CAL_LASERREF_TABLE_SET,           sizeof(struct optic_laserref_set),
                                        		cal_laserref_table_set),
/*  7 */  TE2    (FIO_CAL_LASERREF_TABLE_GET,           sizeof(struct optic_laserref_get_in),
						        sizeof(struct optic_laserref_get_out),
							cal_laserref_table_get),
/*  8 */  TE1in  (FIO_CAL_IBIASIMOD_TABLE_SET,          sizeof(struct optic_ibiasimod_set),
                                        		cal_ibiasimod_table_set),
/*  9 */  TE2    (FIO_CAL_IBIASIMOD_TABLE_GET,          sizeof(struct optic_ibiasimod_get_in),
						        sizeof(struct optic_ibiasimod_get_out),
							cal_ibiasimod_table_get),
/* 10 */  TE1in  (FIO_CAL_VAPD_TABLE_SET,               sizeof(struct optic_vapd_set),
                                        		cal_vapd_table_set),
/* 11 */  TE2    (FIO_CAL_VAPD_TABLE_GET,               sizeof(struct optic_vapd_get_in),
						        sizeof(struct optic_vapd_get_out),
							cal_vapd_table_get),
/* 12 */  TE1in  (FIO_CAL_CORR_TABLE_SET,               sizeof(struct optic_corr_set),
                                        		cal_corr_table_set),
/* 13 */  TE2    (FIO_CAL_CORR_TABLE_GET,               sizeof(struct optic_corr_get_in),
						        sizeof(struct optic_corr_get_out),
							cal_corr_table_get),
/* 14 */  TE1in  (FIO_CAL_TCORREXT_TABLE_SET,           sizeof(struct optic_tcorrext_set),
                                        		cal_tcorrext_table_set),
/* 15 */  TE2    (FIO_CAL_TCORREXT_TABLE_GET,           sizeof(struct optic_tcorrext_get_in),
						        sizeof(struct optic_tcorrext_get_out),
							cal_tcorrext_table_get),
/* 16 */  TE1in  (FIO_CAL_INIT_BIAS_CURRENT_SET,        sizeof(struct optic_bias),
                                        		cal_init_bias_current_set),
/* 17 */  TE1out (FIO_CAL_INIT_BIAS_CURRENT_GET,        sizeof(struct optic_bias),
                                        		cal_init_bias_current_get),
/* 18 */  TE1in  (FIO_CAL_INIT_MOD_CURRENT_SET,         sizeof(struct optic_mod),
                                        		cal_init_mod_current_set),
/* 19 */  TE1out (FIO_CAL_INIT_MOD_CURRENT_GET,         sizeof(struct optic_mod),
                                        	        cal_init_mod_current_get),
/* 20 */  TE1out (FIO_CAL_ACT_BIAS_CURRENT_GET,         sizeof(struct optic_bias),
                                        		cal_actual_bias_current_get),
/* 21 */  TE1out (FIO_CAL_ACT_MOD_CURRENT_GET,          sizeof(struct optic_mod),
                                        	        cal_actual_mod_current_get),
/* 22 */  TE1in  (FIO_CAL_MPD_GAIN_SET,                 sizeof(struct optic_gain_set),
                                        		cal_mpd_gain_set),
/* 23 */  TE2    (FIO_CAL_MPD_GAIN_GET,                 sizeof(struct optic_gain_get_in),
						        sizeof(struct optic_gain_get_out),
                                        		cal_mpd_gain_get),
/* 24 */  TE1in  (FIO_CAL_MPD_DBG_GAIN_SET,             sizeof(struct optic_dbg_gain),
                                        		cal_mpd_dbg_gain_set),
/* 25 */  TE1out (FIO_CAL_MPD_DBG_GAIN_GET,             sizeof(struct optic_dbg_gain),
							cal_mpd_dbg_gain_get),
/* 26 */  TE1in  (FIO_CAL_MPD_CAL_CURRENT_SET,          sizeof(struct optic_cal_set),
                                        		cal_mpd_cal_current_set),
/* 27 */  TE2    (FIO_CAL_MPD_CAL_CURRENT_GET,          sizeof(struct optic_cal_get_in),
						        sizeof(struct optic_cal_get_out),
                                        		cal_mpd_cal_current_get),
/* 28 */  TE1in  (FIO_CAL_MPD_DBG_CAL_CURRENT_SET,      sizeof(struct optic_dbg_cal),
                                        		cal_mpd_dbg_cal_current_set),
/* 29 */  TE1out (FIO_CAL_MPD_DBG_CAL_CURRENT_GET,      sizeof(struct optic_dbg_cal),
							cal_mpd_dbg_cal_current_get),
/* 30 */  TE1in  (FIO_CAL_MPD_REF_CODEWORD_SET,         sizeof(struct optic_refcw_set),
                                        		cal_mpd_ref_codeword_set),
/* 31 */  TE2    (FIO_CAL_MPD_REF_CODEWORD_GET,         sizeof(struct optic_refcw_get_in),
						        sizeof(struct optic_refcw_get_out),
							cal_mpd_ref_codeword_get),
/* 32 */  TE1in  (FIO_CAL_MPD_DBG_REF_CODEWORD_SET,     sizeof(struct optic_dbg_refcw),
                                        		cal_mpd_dbg_ref_codeword_set),
/* 33 */  TE1out (FIO_CAL_MPD_DBG_REF_CODEWORD_GET,     sizeof(struct optic_dbg_refcw),
							cal_mpd_dbg_ref_codeword_get),
/* 34 */  TE1in  (FIO_CAL_MPD_OFFSET_SET,               sizeof(struct optic_tia_offset_set),
							cal_mpd_offset_set),
/* 35 */  TE2    (FIO_CAL_MPD_OFFSET_GET,               sizeof(struct optic_tia_offset_get_in),
							sizeof(struct optic_tia_offset_get_out),
							cal_mpd_offset_get),
/* 36 */  TE1in  (FIO_CAL_MPD_DBG_OFFSET_SET,           sizeof(struct optic_dbg_tia_offset),
							cal_mpd_dbg_offset_set),
/* 37 */  TE1out (FIO_CAL_MPD_DBG_OFFSET_GET,           sizeof(struct optic_dbg_tia_offset),
							cal_mpd_dbg_offset_get),
/* 38 */  TE0    (FIO_CAL_MPD_OFFSET_FIND,              cal_mpd_offset_find),
/* 39 */  TE1in  (FIO_CAL_MPD_LEVEL_SET,                sizeof(struct optic_level_set),
							cal_mpd_level_set),
/* 40 */  TE2    (FIO_CAL_MPD_LEVEL_GET,                sizeof(struct optic_level_get_in),
							sizeof(struct optic_level_get_out),
							cal_mpd_level_get),
/* 41 */  TE2    (FIO_CAL_MPD_LEVEL_FIND,               sizeof(struct optic_level_find_in),
							sizeof(struct optic_level_find_out),
							cal_mpd_level_find),
/* 42 */  TE1in  (FIO_CAL_MPD_POWERSAVE_SET,            sizeof(struct optic_powersave),
							cal_mpd_powersave_set),
/* 43 */  TE1out (FIO_CAL_MPD_POWERSAVE_GET,            sizeof(struct optic_powersave),
							cal_mpd_powersave_get),
/* 44 */  TE1in  (FIO_CAL_DCDC_APD_VOLTAGE_SET,         sizeof(struct optic_voltage),
							cal_dcdc_apd_voltage_set),
/* 45 */  TE1out (FIO_CAL_DCDC_APD_VOLTAGE_GET,         sizeof(struct optic_voltage),
							cal_dcdc_apd_voltage_get),
/* 46 */  TE1out (FIO_CAL_FUSES_GET,                    sizeof(struct optic_fusing),
							cal_fusing_get),
/* 47 */  TE2    (FIO_CAL_MEASURE_RSSI_1490_GET,        sizeof(struct optic_measure_rssi_1490_get_in),
							sizeof(struct optic_measure_rssi_1490_get_out),
							cal_measure_rssi_1490_get),
/* 48 */  TE1out (FIO_CAL_CURRENT_OFFSET_GET,           sizeof(struct optic_current_fine),
							cal_current_offset_get),
/* 49 */  TE1in  (FIO_CAL_RX_OFFSET_SET,                sizeof(struct optic_rx_offset),
							cal_rx_offset_set),
/* 50 */  TE1out (FIO_CAL_RX_OFFSET_GET,                sizeof(struct optic_rx_offset),
							cal_rx_offset_get),
/* 51 */  TE0    (FIO_CAL_RX_OFFSET_FIND,               cal_rx_offset_find),
/* 52 */  TE1in  (FIO_CAL_MPD_TRIMMING_SET,             sizeof(struct optic_mpd_trimming),
							cal_mpd_trimming_set),
/* 53 */  TE1out (FIO_CAL_MPD_TRIMMING_GET,             sizeof(struct optic_mpd_trimming),
							cal_mpd_trimming_get),
/* 54 */  TE1in  (FIO_CAL_CFRATIO_SET,                  sizeof(struct optic_cfratio_set),
							cal_cfratio_set),
/* 55 */  TE2    (FIO_CAL_CFRATIO_GET,                  sizeof(struct optic_cfratio_get_in),
							sizeof(struct optic_cfratio),
							cal_cfratio_get),
/* 56 */  TE1in  (FIO_CAL_DBG_CFRATIO_SET,              sizeof(struct optic_cfratio),
							cal_dbg_cfratio_set),
/* 57 */  TE1out (FIO_CAL_DBG_CFRATIO_GET,              sizeof(struct optic_cfratio),
							cal_dbg_cfratio_get),
/* 58 */  TE1in  (FIO_CAL_DBG_SCALEFACTOR_SET,          sizeof(struct optic_dbg_scalefactor),
							cal_dbg_scalefactor_set),
/* 59 */  TE1out (FIO_CAL_DBG_SCALEFACTOR_GET,          sizeof(struct optic_dbg_scalefactor),
							cal_dbg_scalefactor_get),
/* 60 */  TE1in  (FIO_CAL_LASER_AGE_SET,                sizeof(struct optic_timestamp),
							cal_laser_age_set),
/* 61 */  TE2    (FIO_CAL_TARGET_LEVEL_FIND,            sizeof(struct optic_target_level_find_in),
							sizeof(struct optic_level_find_out),
							cal_target_level_find),
/* 62 */  TE1in  (FIO_CAL_GAIN_CORRECTION_SET,          sizeof(struct optic_gain_correction_set),
							cal_gain_correction_set),
/* 63 */  TE2    (FIO_CAL_GAIN_CORRECTION_GET,          sizeof(struct optic_gain_correction_get_in),
							sizeof(struct optic_gain_correction_get_out),
							cal_gain_correction_get),
/* 64 */  TE1in  (FIO_CAL_DBG_GAIN_CORRECTION_SET,      sizeof(struct optic_gain_correction_dbg),
							cal_dbg_gain_correction_set),
/* 65 */  TE1out (FIO_CAL_DBG_GAIN_CORRECTION_GET,      sizeof(struct optic_gain_correction_dbg),
							cal_dbg_gain_correction_get),
/* 66 */  TE1in  (FIO_CAL_DBG_MPDXT_SET,                sizeof(struct optic_dbg_mpdxt),
							cal_dbg_mpdxt_set),
/* 67 */  TE1out (FIO_CAL_DBG_MPDXT_GET,                sizeof(struct optic_dbg_mpdxt),
							cal_dbg_mpdxt_get),


};

#endif

/*! @} */

/*! @} */
