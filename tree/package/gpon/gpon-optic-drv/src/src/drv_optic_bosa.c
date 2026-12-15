/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, BOSA Interface - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_BOSA_INTERNAL BOSA Interface - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_bosa_interface.h"
#include "drv_optic_bosa.h"

#include "drv_optic_calc.h"
#include "drv_optic_fcsi.h"
#include "drv_optic_rx.h"
#include "drv_optic_tx.h"
#include "drv_optic_dcdc_apd.h"
#include "drv_optic_mpd.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_mpd.h"
#include "drv_optic_ll_pll.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_gpio.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_dcdc_apd.h"

typedef char optic_bosa_rx_config_is_22_bytes[
	(sizeof(struct optic_bosa_rx_config) == 22) ? 1 : -1];

/**
	Set the BOSA receiver configuration
*/
enum optic_errorcode bosa_rx_cfg_set ( struct optic_device *p_dev,
                                       const struct optic_bosa_rx_config
                                       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	if (param->lol_threshold_set > 100)
		return OPTIC_STATUS_POOR;
	if (param->lol_threshold_clear > 100)
		return OPTIC_STATUS_POOR;

	bosa->dead_zone_elimination = param->dead_zone_elimination;
	bosa->threshold_lol_set     = param->lol_threshold_set;
	bosa->threshold_lol_clear   = param->lol_threshold_clear;
	bosa->los_threshold_set     = param->los_threshold_set;
	bosa->los_threshold_clear   = param->los_threshold_clear;
	bosa->rx_overload_threshold = param->rx_overload_threshold;
	bosa->power_threshold_high  = param->power_threshold_high;
	bosa->power_threshold_low   = param->power_threshold_low;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_BOSA_RX] = true;
	if (p_ctrl->state.current_state == OPTIC_STATE_INIT)
		optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return ret;
}

/**
	Read back the BOSA receiver configuration
*/
enum optic_errorcode bosa_rx_cfg_get ( struct optic_device *p_dev,
                                       struct optic_bosa_rx_config *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bosa_rx_config) );

	param->dead_zone_elimination = bosa->dead_zone_elimination;
	param->lol_threshold_set     = bosa->threshold_lol_set;
	param->lol_threshold_clear   = bosa->threshold_lol_clear;
	param->los_threshold_set     = bosa->los_threshold_set;
	param->los_threshold_clear   = bosa->los_threshold_clear;
	param->rx_overload_threshold = bosa->rx_overload_threshold;
	param->power_threshold_high  = bosa->power_threshold_high;
	param->power_threshold_low   = bosa->power_threshold_low;

	return OPTIC_STATUS_OK;
}

/**
	Set the BOSA transmitter configuration
*/
enum optic_errorcode bosa_tx_cfg_set ( struct optic_device *p_dev,
                                       const struct optic_bosa_tx_config
                                       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint8_t i;

	if ((param->intcoeff_init[OPTIC_BIAS] >=
	     p_ctrl->config.range.intcoeff_max[OPTIC_BIAS]) ||
	    (param->intcoeff_init[OPTIC_MOD] >=
	     p_ctrl->config.range.intcoeff_max[OPTIC_MOD]))
		return OPTIC_STATUS_POOR;

	optic_mpd_regulation_reset();
	p_ctrl->mod_sat_limit = 0;
	p_ctrl->loop_restart  = 1;

	bosa->loop_mode = param->loop_mode;

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		bosa->intcoeff_init[i]        = param->intcoeff_init[i];
		bosa->updatethreshold[i]      = param->updatethreshold[i];
		bosa->learnthreshold[i]       = param->learnthreshold[i];
		bosa->stablethreshold[i]      = param->stablethreshold[i];
		bosa->resetthreshold[i]       = param->resetthreshold[i];
	}
	bosa->pi_control                    = param->pi_control;

	for (i=0; i<3; i++) {
		bosa->p0[i]                 = param->p0[i];
		bosa->p1[i]                 = param->p1[i];
	}

	bosa->current_threshold_high        = param->current_threshold_high;
	bosa->current_threshold_low         = param->current_threshold_low;

	/* ready to read tables & read configs */
	p_ctrl->state.config_read[OPTIC_CONFIGTYPE_BOSA_TX] = true;
	if (p_ctrl->state.current_state == OPTIC_STATE_INIT)
		optic_state_set ( p_ctrl, OPTIC_STATE_CONFIG );

	return ret;
}

/**
	Read back the BOSA transmitter configuration
*/
enum optic_errorcode bosa_tx_cfg_get ( struct optic_device *p_dev,
                                       struct optic_bosa_tx_config
                                       *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);
	uint8_t i;

	if (param == NULL)
		return OPTIC_STATUS_ERR;

	memset ( param, 0, sizeof(struct optic_bosa_tx_config) );

	param->loop_mode = bosa->loop_mode;

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		param->intcoeff_init[i]        = bosa->intcoeff_init[i];
		param->updatethreshold[i]      = bosa->updatethreshold[i];
		param->learnthreshold[i]       = bosa->learnthreshold[i];
		param->stablethreshold[i]      = bosa->stablethreshold[i];
		param->resetthreshold[i]       = bosa->resetthreshold[i];
	}

	param->pi_control                    = bosa->pi_control;

	for (i=0; i<3; i++) {
		param->p0[i]                 = bosa->p0[i];
		param->p1[i]                 = bosa->p1[i];
	}

	param->current_threshold_high        = bosa->current_threshold_high;
	param->current_threshold_low         = bosa->current_threshold_low;

	return OPTIC_STATUS_OK;
}

/**
	Set the power level
*/
enum optic_errorcode bosa_powerlevel_set ( struct optic_device *p_dev,
                                           const struct optic_bosa_powerlevel
                                           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	p_ctrl->config.measurement.RSSI_autolevel = 0;

	return optic_bosa_powerlevel_set ( p_ctrl, param->powerlevel );
}

/**
	Read the power level
*/
enum optic_errorcode bosa_powerlevel_get ( struct optic_device *p_dev,
                                           struct optic_bosa_powerlevel
                                           *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	memset ( param, 0, sizeof(struct optic_bosa_powerlevel) );

	/* in case of automatic smooth power scaling return 
	   the true power level  */
	param->powerlevel = p_ctrl->calibrate.powerlevel;

	return OPTIC_STATUS_OK;
}

/**
	Configure the bosa loop mode
*/
enum optic_errorcode bosa_loopmode_set ( struct optic_device *p_dev,
                                         const struct optic_bosa_loopmode
                                         *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	struct optic_config_bosa *bosa = &(p_ctrl->config.bosa);

	if (bosa->loop_mode == param->loop_mode)
		return ret;

	if (param->loop_mode > OPTIC_BOSA_COMBILOOP)
		return OPTIC_STATUS_POOR;

	bosa->loop_mode = param->loop_mode;

	optic_mpd_regulation_reset();
	p_ctrl->mod_sat_limit = 0;
	p_ctrl->loop_restart = 1;

	if (p_ctrl->config.monitor.rogue_interburst ||
	    p_ctrl->config.monitor.rogue_intraburst)
		optic_ll_mpd_rogue_int_set (0, 0);

	ret = optic_mpd_loopmode ( p_ctrl );

	return ret;
}

/**
	Reads back loop mode
*/
enum optic_errorcode bosa_loopmode_get ( struct optic_device *p_dev,
					 struct optic_bosa_loopmode *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	memset ( param, 0, sizeof(struct optic_bosa_loopmode) );

	param->loop_mode = p_ctrl->config.bosa.loop_mode;

	return OPTIC_STATUS_OK;
}


/**
	Enable the BOSA laser receiver input
*/
enum optic_errorcode bosa_rx_enable ( struct optic_device *p_dev )
{
	enum optic_errorcode ret;
	(void) p_dev;

	ret = optic_ll_rx_dsm_switch(OPTIC_ENABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_rx_cdr_bpd(OPTIC_ENABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret =  optic_ll_rx_afectrl_set ( OPTIC_ENABLE, false );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}


/**
	Disable the BOSA laser receiver input
*/
enum optic_errorcode bosa_rx_disable ( struct optic_device *p_dev )
{
	enum optic_errorcode ret;
	(void) p_dev;

	/* Switching on/off of RX slice via RSTN of PLL is not allowed 
	 * Switching off RX slice is realized via
	 * switching off data path from GTC to PMA
	 * 
	 * To enable the feature:
	 * "Disable CDR if RX not there but TX eye-measurement wanted"
	 * 
	 * Disabling of bipolar phase detection must be disabled and
	 * LOAD bit in TX slice in register PI_CTRL needs to be set, 
	 * in order to keep frequency and phase constant for TX and 
	 * not having any RX CDR.
	 * (LOAD bit is always set, therefore no function call here)
	 * */
	ret = optic_ll_rx_afectrl_set ( OPTIC_DISABLE, false );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_rx_cdr_bpd(OPTIC_DISABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_ll_rx_dsm_switch(OPTIC_DISABLE);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_bosa_tx_disable ( struct optic_control *p_ctrl )
{
	(void) p_ctrl;

	return optic_ll_fcsi_predriver_switch ( OPTIC_DISABLE );
}

enum optic_errorcode optic_event_tx_disable ( struct optic_control *p_ctrl,
                                              const uint32_t pin_level )
{
	if (pin_level == 0)
		return optic_bosa_tx_enable ( p_ctrl );

	return optic_bosa_tx_disable ( p_ctrl );
}

enum optic_errorcode optic_bosa_tx_enable ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	uint32_t msg = 0;

	if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED)
		(void) optic_fifo_write ( &(p_ctrl->event_worker),
					  &(p_ctrl->fifo_worker),
					  OPTIC_FIFO_TX_FAULT,
					  (void *) &msg, sizeof(msg) );

	if (p_ctrl->tx_disable_pin != OPTIC_PIN_UNUSED) {
		if (optic_gpio_get ( p_ctrl->tx_disable_pin ) == 1)
			return OPTIC_STATUS_TX_DISABLED;
	}

	ret = optic_alarm_state_reset ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	if ((p_ctrl->config.monitor.rogue_interburst) ||
	    (p_ctrl->config.monitor.rogue_intraburst))
		(void) optic_ll_mpd_rogue_int_set (
			p_ctrl->config.monitor.rogue_interburst,
			p_ctrl->config.monitor.rogue_intraburst);

	(void) optic_ll_int_all_set ( OPTIC_ENABLE );

	return optic_ll_fcsi_predriver_switch ( OPTIC_ENABLE );
}

enum optic_errorcode bosa_tx_enable ( struct optic_device *p_dev )
{
	return optic_bosa_tx_enable ( p_dev->p_ctrl );
}

/**
	Disable the BOSA laser transmitter output
*/
enum optic_errorcode bosa_tx_disable ( struct optic_device *p_dev )
{
	(void) p_dev;

	/* GPONSW-909
	 * Switching off the TX part via PLL reset bit is not allowed!
	 * For "software rogue" feature, TX shall be switched off by simple
	 * "cutting" laser light to fiber via switching off pre driver in PMD
	 * */
	return optic_ll_fcsi_predriver_switch ( OPTIC_DISABLE);
}

/**
	Read the BOSA's receiver status
*/
enum optic_errorcode bosa_rx_status_get ( struct optic_device *p_dev,
                                          struct optic_bosa_rx_status
                                          *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	struct optic_interrupts *irq = &(p_ctrl->state.interrupts);
 	enum optic_activation mode;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
 	enum optic_errorcode ret = OPTIC_STATUS_OK;

	memset ( param, 0, sizeof(struct optic_bosa_rx_status) );

	/* read bosa rx state */
	ret = optic_ll_pll_module_get ( OPTIC_PLL_RX, &mode );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	param->rx_enable = (mode == OPTIC_ENABLE) ? true : false;

	param->meas_power_1490_rssi   = cal->meas_power_1490_rssi;
	param->meas_voltage_1490_rssi = cal->meas_voltage_1490_rssi;
	param->meas_current_1490_rssi = cal->meas_current_1490_rssi;
	param->meas_voltage_1550_rssi = cal->meas_voltage_1550_rssi;
	param->meas_voltage_1550_rf   = cal->meas_voltage_1550_rf;

	param->loss_of_signal = irq->signal_lost;
	param->loss_of_lock = irq->rx_lock_lost;
	param->power_threshold_high = irq->rx_threshold_high;
	param->power_threshold_low  = irq->rx_threshold_low;

	return ret;
}



typedef char optic770_laserref_se_follows_ith[
	((offsetof(struct optic_laserref, se) -
	  offsetof(struct optic_laserref, ith) == 2) &&
	 (sizeof(((struct optic_laserref *)0)->ith) == 2) &&
	 (sizeof(((struct optic_laserref *)0)->se) == 2)) ? 1 : -1];

void optic_bosa_ith_se_get ( struct optic_control *p_ctrl,
			     uint16_t *ith,
			     uint16_t *se )
{
	struct optic_table_temperature_corr *table = p_ctrl->table_temperature_corr;
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint16_t temp = optic_shift_temp_back ( p_ctrl->calibrate.temperature_ext );
	uint16_t index;

	if ((table == NULL) ||
	    (temp < range->tabletemp_extcorr_min) ||
	    (range->tabletemp_extcorr_max < temp)) {
		if (ith != NULL)
			*ith = 0xFFFF;
		if (se != NULL)
			*se = 0xFFFF;
		return;
	}

	index = (uint16_t) (temp - range->tabletemp_extcorr_min);

	if (ith != NULL)
		*ith = table[index].laserref.ith;
	if (se != NULL)
		*se = table[index].laserref.se;
}

/**
	Read the BOSA's transmitter status
*/
enum optic_errorcode bosa_avg_current_limit ( struct optic_control *p_ctrl )
{
	struct optic_config_range *range = &(p_ctrl->config.range);
	uint16_t bias = 0;
	uint16_t limit;

	(void) optic_mpd_bias_get ( p_ctrl, false, &bias );

	limit = (uint16_t) ((range->iavg_max - bias) * 2);
	if (bias > range->iavg_max)
		limit = 0;
	if (range->imod_max < limit)
		limit = range->imod_max;

	if (p_ctrl->mod_sat_limit == limit)
		return OPTIC_STATUS_OK;

	p_ctrl->mod_sat_limit = limit;

	OPTIC_DEBUG_MSG("mod_sat updated %d -> %d", limit, limit);

	return optic_mpd_saturation_set ( p_ctrl, range->ibias_max, limit );
}


enum optic_errorcode bosa_tx_status_get ( struct optic_device *p_dev,
                                          struct optic_bosa_tx_status
                                          *param )
{
 	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_activation predrv_mode = OPTIC_DISABLE;
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t val, ith_se;

	memset ( param, 0, sizeof(struct optic_bosa_tx_status) );


	/* read bosa predriver tx state */
	ret = optic_ll_fcsi_predriver_switch_get (&predrv_mode);

	if (predrv_mode == OPTIC_ENABLE) {
		if (ret == OPTIC_STATUS_OK)
			param->tx_enable = true;

		/* read (actual) bias current */
		ret = optic_mpd_bias_get ( p_ctrl, false, &val );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		param->bias_current = val;

		/* read (actual) modulation current */
		ret = optic_mpd_mod_get ( p_ctrl, false, &val );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		param->modulation_current = val;
	}

	optic_bosa_ith_se_get ( p_ctrl, &val, &ith_se );
	param->laser_threshold = val;
	param->slope_efficiency = ith_se;

	{
		uint32_t tx_pw_model = 0;
		(void) optic_calc_mpd_tx_power ( p_ctrl, &tx_pw_model );
		param->power = tx_pw_model;
	}

	param->power_threshold_high = p_ctrl->state.interrupts.tx_threshold_high;
	param->power_threshold_low  = p_ctrl->state.interrupts.tx_threshold_low;

	return ret;
}

/**
	Read the BOSA's alarm status
*/
enum optic_errorcode bosa_alarm_status_get ( struct optic_device *p_dev,
                                             struct optic_bosa_alarm
                                             *param )
{
  	struct optic_control *p_ctrl = p_dev->p_ctrl;

	memset ( param, 0, sizeof(struct optic_bosa_alarm) );

	param->loss_of_signal = p_ctrl->state.interrupts.signal_lost;
	param->loss_of_lock = p_ctrl->state.interrupts.rx_lock_lost;
	param->rx_overload = p_ctrl->state.interrupts.signal_overload;

	param->laser_overload = p_ctrl->state.interrupts.tx_overcurrent;
	param->bias_overload = p_ctrl->state.interrupts.tx_bias_limit;
	param->modulation_overload = p_ctrl->state.interrupts.tx_mod_limit;
	param->rogue_ont_p0 = p_ctrl->state.interrupts.tx_p0_interburst_alarm;
	param->rogue_ont_p1 = p_ctrl->state.interrupts.tx_p1_interburst_alarm;


	param->rx_threshold_high = p_ctrl->state.interrupts.rx_threshold_high;
	param->rx_threshold_low = p_ctrl->state.interrupts.rx_threshold_low;
	param->tx_threshold_high = p_ctrl->state.interrupts.tx_threshold_high;
	param->tx_threshold_low = p_ctrl->state.interrupts.tx_threshold_low;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode bosa_alarm_status_clear ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret;
	uint32_t msg = 0;

	if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED) {
		if ((p_ctrl->tx_disable_pin == OPTIC_PIN_UNUSED) ||
		    (optic_gpio_get ( p_ctrl->tx_disable_pin ) == 0))
			(void) optic_fifo_write ( &(p_ctrl->event_worker),
						  &(p_ctrl->fifo_worker),
						  OPTIC_FIFO_TX_FAULT,
						  (void *) &msg, sizeof(msg) );
	}

	ret = optic_alarm_state_reset ( p_ctrl );

	if (ret == OPTIC_STATUS_OK)
		(void) optic_ll_int_all_set ( OPTIC_ENABLE );

	return ret;
}

/**
	Read the integration coefficients
*/
enum optic_errorcode bosa_int_coeff_get ( struct optic_device *p_dev,
					  struct optic_int_coeff *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint8_t i;

	memset ( param, 0, sizeof(struct optic_int_coeff) );

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		param->intcoeff[i] = p_ctrl->calibrate.intcoeff[i];
	}

	return OPTIC_STATUS_OK;
}

/**
	Read the stable check for bias and modulation.
*/
enum optic_errorcode bosa_stable_get ( struct optic_device *p_dev,
				       struct optic_stable *param )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	uint8_t i;

	memset ( param, 0, sizeof(struct optic_stable) );

	for (i=OPTIC_BIAS; i<=OPTIC_MOD; i++) {
		param->stable[i]  = p_ctrl->calibrate.stable[i];
		param->err_cnt[i] = p_ctrl->calibrate.err_cnt[i];
	}

	return OPTIC_STATUS_OK;
}

/* ----------------------------- NON IOCTL ---------------------------------- */

/**
	The bosa_init function is used to initialize the on-chip hardware for
	the receive and transmit path of the Bidirectional Optical Subassembly
	(BOSA).

	1. configure TX FIFO
	2. init CDR (RX) <- dead_zone_elimination
	3. set LOL thresholds
	4. set LOS threshold
	5. set RX overload threshold
	6. set LSB-MSB flip for RX: data lo & hi, falling & rising edge, monitor
	7. set LSB-MSB flip for TX: data path & bias path
	8. disable receive data signals to GTC
	9. disable receive DAC offset correction
        10. configure PI Ctrl (TX)
	11. MPD Calibration: optic_ll_mpd_calibrate()
	12. Ibias/Imod init + activation dualloop

*/
enum optic_errorcode optic_bosa_init ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	uint16_t temp_index = 0;
	uint16_t temp_bringup;
	enum optic_powerlevel pl = p_ctrl->calibrate.powerlevel;
	uint16_t ibias, imod;
	uint32_t lowsat;


	optic_mpd_regulation_reset();
	p_ctrl->mod_sat_limit = 0;
	p_ctrl->loop_restart = 1;
	p_ctrl->config.debug.tia_gain_selector = 0xFF;

	temp_bringup = (uint16_t) (p_ctrl->config.temp_ref <<
				   OPTIC_FLOAT2INTSHIFT_TEMPERATURE);

	(void) optic_rangecheck_etemp_nom ( &(p_ctrl->config.range),
					    temp_bringup,
					    &temp_index );

	ret = optic_ll_pll_laser_set ( OPTIC_DISABLE );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_pll_laser_set()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_fcsi_predriver_update ( pl, &(p_ctrl->config.fcsi) );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_fcsi_predriver_set()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
		return ret;
	}

	if (p_ctrl->config.dcdc_apd.enable == 1) {
		/* init APD DCDC */
		ret = optic_ll_dcdc_apd_init ();
		if (ret != OPTIC_STATUS_OK) {
		 	OPTIC_DEBUG_ERR("%s/optic_ll_apd_init()=%d", __func__, ret);
			return OPTIC_STATUS_INIT_FAIL;
		}

		(void) optic_ll_dcdc_apd_saturation_set ( p_ctrl->config.range.sat_min );

		(void) optic_ll_dcdc_apd_voltage_set (
				p_ctrl->config.fuses.offset_dcdc_apd,
				p_ctrl->config.fuses.gain_dcdc_apd,
				p_ctrl->config.dcdc_apd.ext_att,
				p_ctrl->config.range.vapd_min );

		p_ctrl->calibrate.vapd_target = p_ctrl->config.range.vapd_min;

		p_ctrl->dcdc_apd_shadow = 1;

		ret = optic_dcdc_apd_set ( p_ctrl, OPTIC_ENABLE );
		if (ret != OPTIC_STATUS_OK) {
			return OPTIC_STATUS_INIT_FAIL;
		}
	} else {
		ret = optic_ll_dcdc_apd_exit ();
		if (ret != OPTIC_STATUS_OK) {
			return OPTIC_STATUS_INIT_FAIL;
		}

		p_ctrl->dcdc_apd_shadow = 0;

		ret = optic_dcdc_apd_set ( p_ctrl, OPTIC_DISABLE );
		if (ret != OPTIC_STATUS_OK) {
			return OPTIC_STATUS_INIT_FAIL;
		}
	}



	ret = optic_tx_init (OPTIC_BOSA, p_ctrl->config.bosa.pi_control,
				    p_ctrl->config.delay_tx_enable,
				    p_ctrl->config.bias_polarity_regular,
				    p_ctrl->config.mod_polarity_regular);
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_tx_init()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_rx_init ( OPTIC_BOSA,
				    p_ctrl->config.bosa.dead_zone_elimination,
				    p_ctrl->config.bosa.threshold_lol_clear,
				    p_ctrl->config.bosa.threshold_lol_set,
				    p_ctrl->config.rx_polarity_regular,
				    &(p_ctrl->calibrate.rx_offset) );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_rx_init()=%d", __func__,
	 			ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_mpd_init ( p_ctrl );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%d/optic_mpd_init()=%d", (int)(long)__func__, ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/* init mpd and set  dual loop / open loop */
	ret = optic_mpd_loopmode ( p_ctrl );

	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_mpd_loopmode()=%d", __func__,
				ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_ll_fcsi_init_bosa_2nd (
			p_ctrl->config.monitor.old_cal_fcsi_bfd_reg,
			p_ctrl->config.mode );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("%s/optic_ll_fcsi_init_bosa_2nd()= %d", __func__, ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_powersave_set ( p_ctrl );
	if (ret !=  OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	optic_ll_mpd_gain_tia_set (
		p_ctrl->config.monitor.tia_gain_selector[p_ctrl->calibrate.powerlevel] );

	ret = optic_mpd_ota_calibration ( p_ctrl );
	if ((ret != OPTIC_STATUS_OK) &&
	    (ret != OPTIC_STATUS_MPD_GAIN_CORR_IMPOSSIBLE) &&
	    (ret != OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND) &&
	    (ret != OPTIC_STATUS_MPD_OFFSET_NOT_FOUND)) {
		return OPTIC_STATUS_INIT_FAIL;
	} else if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_WRN("optic_mpd_ota_calibration: %d", ret);
	}

#if (OPTIC_MPD_COARSE_FINE_RATIO_CALC == ACTIVE)
	ret = optic_ll_mpd_ratio_measure ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;
#endif

	if (p_ctrl->table_temperature_corr == NULL)
		return OPTIC_STATUS_INIT_FAIL;
	if (temp_index > (uint16_t)(p_ctrl->config.range.tabletemp_extcorr_max -
	                            p_ctrl->config.range.tabletemp_extcorr_min))
		temp_index = (uint16_t)(p_ctrl->config.range.tabletemp_extcorr_max -
		                        p_ctrl->config.range.tabletemp_extcorr_min);
	ibias = p_ctrl->table_temperature_corr[temp_index].ibiasimod.ibias[pl];
	imod = p_ctrl->table_temperature_corr[temp_index].ibiasimod.imod[pl];

	if (ibias != 0) {
		ret = optic_mpd_bias_set ( p_ctrl, ibias );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("%s/optic_ll_mpd_ibias_write: %d", __func__,
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
		{
			lowsat = optic_mult_u32 ( ibias,
					p_ctrl->config.bosa.resetthreshold[OPTIC_BIAS],
					&ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			lowsat = optic_div_round_u32 ( lowsat, 100, &ret ) & 0xffff;
			if (ret != OPTIC_STATUS_OK)
				return ret;

			lowsat = optic_mult_u32 ( lowsat, 90, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			lowsat = optic_div_round_u32 ( lowsat, 100, &ret );
			if (ret != OPTIC_STATUS_OK)
				return ret;

			ret = optic_mpd_biaslowsat_set ( p_ctrl, (uint16_t) lowsat );
			if (ret != OPTIC_STATUS_OK) {
				OPTIC_DEBUG_ERR("%s/optic_ll_mpd_ibias_write: %d", __func__,
						ret);
				return OPTIC_STATUS_INIT_FAIL;
			}
		}
	}

	if (imod != 0) {
		ret = optic_mpd_mod_set ( p_ctrl, imod );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("%s/optic_mpd_imod_set: %d", __func__,
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
	}


#if (OPTIC_BOSA_IRQ == ACTIVE)
	(void) optic_ll_int_all_set ( OPTIC_ENABLE );
#else
	/* disable interrupts */
	ret = optic_ll_int_all_set ( OPTIC_DISABLE );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_bosa_init/optic_ll_int_set: %d",
				ret);
		return ret;
	}
#endif
	return ret;
}

enum optic_errorcode optic_powerlevel_set ( const uint8_t powerlevel )
{
	enum optic_powerlevel pl;
	struct optic_control *p_ctrl = &(optic_ctrl[0]);

	pl = (enum optic_powerlevel) powerlevel;

	if (p_ctrl->p_dev_head == NULL)
		return OPTIC_STATUS_ERR;

	p_ctrl->config.measurement.RSSI_autolevel = 0;

	return optic_bosa_powerlevel_set ( p_ctrl, pl );
}

enum optic_errorcode optic_powerlevel_get ( uint8_t *powerlevel )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_powerlevel pl;
	struct optic_control *p_ctrl = &(optic_ctrl[0]);

	if (powerlevel == NULL)
		return OPTIC_STATUS_INVAL;

	ret = optic_bosa_powerlevel_get ( p_ctrl, &pl );
	*powerlevel = (uint8_t) pl;



	return ret;
}

enum optic_errorcode optic_bosa_powerlevel_set ( struct optic_control *p_ctrl,
                                                 const enum optic_powerlevel
                                                 powerlevel )
{

	enum optic_errorcode ret;
	struct optic_calibrate *cal = &(p_ctrl->calibrate);
	struct optic_config_monitor *monitor = &(p_ctrl->config.monitor);

	if ((unsigned int) powerlevel >= (unsigned int) OPTIC_POWERLEVEL_MAX)
		return OPTIC_STATUS_INVAL;

	cal->powerlevel = powerlevel;

	if (p_ctrl->config.debug_mode == true) {
		ret = optic_debug_switch ( p_ctrl, 1 );
		if (ret != OPTIC_STATUS_OK)
			return ret;
	}

	if (p_ctrl->config.mode != OPTIC_BOSA)
		return OPTIC_STATUS_IGNORE;

	optic_ll_mpd_gain_tia_set ( monitor->tia_gain_selector[powerlevel] );

	if (IFXOS_MutexGet(&p_ctrl->access.dac_lock) != IFX_SUCCESS)
		return OPTIC_STATUS_WRN;

	ret = optic_mpd_tia_offset_set ( p_ctrl,
					 (enum optic_gainbank) powerlevel );

	IFXOS_MutexRelease(&p_ctrl->access.dac_lock);
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_mpd_ota_calibration ( p_ctrl );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_mpd_biasmod_update ( p_ctrl, OPTIC_BIAS );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	ret = optic_mpd_biasmod_update ( p_ctrl, OPTIC_MOD );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	optic_timer_start ( OPTIC_TIMER_ID_OTA_RECAL, 1000 );

	return ret;
}
/**
	Read the power level
*/
enum optic_errorcode optic_bosa_powerlevel_get ( struct optic_control *p_ctrl,
                                                 enum optic_powerlevel
                                                 *powerlevel )
{
	if (powerlevel != NULL)
		*powerlevel = p_ctrl->calibrate.powerlevel;

	return OPTIC_STATUS_OK;
}


/* ------------------------------------------------------------------------- */

enum optic_errorcode bosa_tx_power_get ( struct optic_device *p_dev,
					 uint32_t *power )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	*power = 0;

	return optic_calc_mpd_tx_power ( p_ctrl, power );
}

enum optic_errorcode bosa_tx_fault_pin_output ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;
	enum optic_errorcode ret = OPTIC_STATUS_OK;

	if (p_ctrl->tx_fault_pin == OPTIC_PIN_UNUSED)
		return ret;

	optic_gpio_free ( p_ctrl->tx_fault_pin );

	ret = optic_gpio_init ( p_ctrl->tx_fault_pin, 0, NULL, "tx_fault" );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	optic_gpio_set ( p_ctrl->tx_fault_pin, 0 );

	return ret;
}

enum optic_errorcode bosa_tx_fault_pin_input ( struct optic_device *p_dev )
{
	struct optic_control *p_ctrl = p_dev->p_ctrl;

	if (p_ctrl->tx_fault_pin == OPTIC_PIN_UNUSED)
		return OPTIC_STATUS_OK;

	optic_gpio_free ( p_ctrl->tx_fault_pin );
	(void) optic_gpio_set_input ( p_ctrl->tx_fault_pin, "tx_fault" );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode bosa_tx_fault_pin_free ( struct optic_device *p_dev )
{
	(void) p_dev;

	return OPTIC_STATUS_OK;
}

const struct optic_entry bosa_function_table[OPTIC_BOSA_MAX] =
{
/*  0 */  TE1in  (FIO_BOSA_RX_CFG_SET,          sizeof(struct optic_bosa_rx_config),
						bosa_rx_cfg_set),
/*  1 */  TE1out (FIO_BOSA_RX_CFG_GET,          sizeof(struct optic_bosa_rx_config),
						bosa_rx_cfg_get),
/*  2 */  TE1in  (FIO_BOSA_TX_CFG_SET,          sizeof(struct optic_bosa_tx_config),
						bosa_tx_cfg_set),
/*  3 */  TE1out (FIO_BOSA_TX_CFG_GET,          sizeof(struct optic_bosa_tx_config),
                  				bosa_tx_cfg_get),
/*  4 */  TE0    (FIO_BOSA_RX_ENABLE,           bosa_rx_enable),
/*  5 */  TE0    (FIO_BOSA_RX_DISABLE,          bosa_rx_disable),
/*  6 */  TE0    (FIO_BOSA_TX_ENABLE,           bosa_tx_enable),
/*  7 */  TE0    (FIO_BOSA_TX_DISABLE,          bosa_tx_disable),
/*  8 */  TE1in  (FIO_BOSA_POWERLEVEL_SET,      sizeof(struct optic_bosa_powerlevel),
						bosa_powerlevel_set),
/*  9 */  TE1out (FIO_BOSA_POWERLEVEL_GET,      sizeof(struct optic_bosa_powerlevel),
						bosa_powerlevel_get),
/* 10 */  TE1in  (FIO_BOSA_LOOPMODE_SET,        sizeof(struct optic_bosa_loopmode),
                                                bosa_loopmode_set),
/* 11 */  TE1out (FIO_BOSA_LOOPMODE_GET,        sizeof(struct optic_bosa_loopmode),
                                                bosa_loopmode_get),
/* 12 */  TE1out (FIO_BOSA_RX_STATUS_GET,       sizeof(struct optic_bosa_rx_status),
						bosa_rx_status_get),
/* 13 */  TE1out (FIO_BOSA_TX_STATUS_GET,       sizeof(struct optic_bosa_tx_status),
						bosa_tx_status_get),
/* 14 */  TE1out (FIO_BOSA_ALARM_STATUS_GET,    sizeof(struct optic_bosa_alarm),
						bosa_alarm_status_get),
/* 15 */  TE0    (FIO_BOSA_ALARM_STATUS_CLEAR,  bosa_alarm_status_clear),
/* 16 */  TE1out (FIO_BOSA_INT_COEFF_GET,       sizeof(struct optic_int_coeff),
						bosa_int_coeff_get),
/* 17 */  TE1out (FIO_BOSA_STABLE_GET,          sizeof(struct optic_stable),
						bosa_stable_get),
/* 18 */  TE1out (FIO_BOSA_TX_POWER_GET,        sizeof(uint32_t),
						bosa_tx_power_get),
/* 19 */  TE0    (FIO_BOSA_TX_FAULT_PIN_OUTPUT, bosa_tx_fault_pin_output),
/* 20 */  TE0    (FIO_BOSA_TX_FAULT_PIN_INPUT,  bosa_tx_fault_pin_input),
/* 21 */  TE0    (FIO_BOSA_TX_FAULT_PIN_FREE,   bosa_tx_fault_pin_free),


};

/*! @} */

/*! @} */
