/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, DCDC CORE Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_STATUS_DCDC_CORE_INTERNAL DC/DC CORE Converter Module - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_calc.h"
#include "drv_optic_ll_dcdc_core.h"

#if defined(LINUX) && defined(__KERNEL__)
#include <falcon/sys1_reg.h>
#include <falcon/sysctrl.h>
#endif
#include "drv_optic_reg_dcdc.h"


static noinline void wait_and_print_dcdc_err(uint32_t m_sec, const char *txt)
{
	OPTIC_DEBUG_MSG("%s: error_read %d",
			txt,
			(int8_t)dcdc_core_r8(pdi_error_read));
	if (m_sec) {
		/* wait X ms for stabilisation */
		optic_udelay(m_sec*1000);
		OPTIC_DEBUG_MSG("after %d ms: error_read %d",
				m_sec,
				(int8_t)dcdc_core_r8(pdi_error_read));
	}
}

enum optic_errorcode optic_ll_dcdc_core_restore_hw_values (void)
{
	uint32_t duty_cycle_av, i;
	uint8_t  duty_cycle_curr, duty_cycle_min, duty_cycle_max;
	const uint32_t DUTY_CYCLE_TIMES = 500;
	int8_t error_read;

	/* set voltage to HW reset value */
	dcdc_core_w8(DCDC_DIG_REF_V_NOMINAL, pdi_dig_ref);
	wait_and_print_dcdc_err(1, "switch voltage");
	dcdc_core_w8(0xFF, pdi_pwm0);
	wait_and_print_dcdc_err(1, "switch freq");

	duty_cycle_av = 0;
	duty_cycle_min = 0xFF;
	duty_cycle_max = 0;
	for (i=0; i<DUTY_CYCLE_TIMES; i++) {
		duty_cycle_curr = dcdc_core_r8(pdi_duty_cycle);
		duty_cycle_av += duty_cycle_curr;
		if (duty_cycle_curr < duty_cycle_min)
			duty_cycle_min = duty_cycle_curr;
		if (duty_cycle_curr > duty_cycle_max)
			duty_cycle_max = duty_cycle_curr;
		optic_udelay(10);
	}
	duty_cycle_av = duty_cycle_av / DUTY_CYCLE_TIMES;
	OPTIC_DEBUG_MSG("duty_cycle: average = %d, min = %d, max = %d", 
		duty_cycle_av, duty_cycle_min, duty_cycle_max);

	/* restrict duty cycle range around average */
	dcdc_core_w8(duty_cycle_av+10, pdi_duty_cycle_max_sat);
	dcdc_core_w8(duty_cycle_av-10, pdi_duty_cycle_min_sat);

	/* force static duty cycle value during coefficient programming */
	dcdc_core_w8(duty_cycle_av, pdi_pwm1);
	dcdc_core_w8_mask(0, DCDC_CONF_TEST_DIG_SOFT_PRESET_PID |
			     DCDC_CONF_TEST_DIG_FREEZE_PID, 
			     pdi_conf_test_dig);

	/* write HW default coefficients */
	dcdc_core_w8(DCDC_PID_HI_B0_B_KP_3, pdi_pid_hi_b0);
	dcdc_core_w8(DCDC_PID_LO_B0_B_KP_3, pdi_pid_lo_b0);
	dcdc_core_w8(DCDC_PID_HI_B1_B_KP_3, pdi_pid_hi_b1);
	dcdc_core_w8(DCDC_PID_LO_B1_B_KP_3, pdi_pid_lo_b1);
	dcdc_core_w8(DCDC_PID_HI_B2_B_KP_3, pdi_pid_hi_b2);
	dcdc_core_w8(DCDC_PID_LO_B2_B_KP_3, pdi_pid_lo_b2);

	error_read = (int8_t)dcdc_core_r8(pdi_error_read);
	/* unfreeze PID */
	dcdc_core_w8_mask(DCDC_CONF_TEST_DIG_SOFT_PRESET_PID |
			  DCDC_CONF_TEST_DIG_FREEZE_PID,
			  0, pdi_conf_test_dig);

	OPTIC_DEBUG_MSG("before unfreeze: error_read %d", error_read);
	wait_and_print_dcdc_err(1, "unfreeze");

	return OPTIC_STATUS_OK;
}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_DCDC == ACTIVE))
enum optic_errorcode optic_ll_dcdc_core_dump ( void )
{
	OPTIC_DEBUG_WRN("DCDC CORE #0: 0x%02X",
			dcdc_core_r8(pdi_pid_hi_b0));
	OPTIC_DEBUG_WRN("DCDC CORE #1: 0x%02X",
			dcdc_core_r8(pdi_pid_lo_b0));
	OPTIC_DEBUG_WRN("DCDC CORE #2: 0x%02X",
			dcdc_core_r8(pdi_pid_hi_b1));
	OPTIC_DEBUG_WRN("DCDC CORE #3: 0x%02X",
			dcdc_core_r8(pdi_pid_lo_b1));
	OPTIC_DEBUG_WRN("DCDC CORE #4: 0x%02X",
			dcdc_core_r8(pdi_pid_hi_b2));
	OPTIC_DEBUG_WRN("DCDC CORE #5: 0x%02X",
			dcdc_core_r8(pdi_pid_lo_b2));

	OPTIC_DEBUG_WRN("DCDC CORE #6: 0x%02X",
			dcdc_core_r8(pdi_clk_set0));
	OPTIC_DEBUG_WRN("DCDC CORE #7: 0x%02X",
			dcdc_core_r8(pdi_clk_set1));

	OPTIC_DEBUG_WRN("DCDC CORE #8: 0x%02X",
			dcdc_core_r8(pdi_pwm0));
	OPTIC_DEBUG_WRN("DCDC CORE #9: 0x%02X",
			dcdc_core_r8(pdi_pwm1));
	OPTIC_DEBUG_WRN("DCDC CORE #10: 0x%02X",
			dcdc_core_r8(pdi_bias_vreg));
	OPTIC_DEBUG_WRN("DCDC CORE #11: 0x%02X",
			dcdc_core_r8(pdi_dig_ref));
	OPTIC_DEBUG_WRN("DCDC CORE #12: 0x%02X",
			dcdc_core_r8(pdi_general));


	OPTIC_DEBUG_WRN("DCDC CORE #13: 0x%02X",
			dcdc_core_r8(pdi_adc0));
	OPTIC_DEBUG_WRN("DCDC CORE #14: 0x%02X",
			dcdc_core_r8(pdi_adc1));
	OPTIC_DEBUG_WRN("DCDC CORE #15: 0x%02X",
			dcdc_core_r8(pdi_adc2));

	OPTIC_DEBUG_WRN("DCDC CORE #16: 0x%02X",
			dcdc_core_r8(pdi_conf_test_ana));
	OPTIC_DEBUG_WRN("DCDC CORE #17: 0x%02X",
			dcdc_core_r8(pdi_conf_test_dig));
	OPTIC_DEBUG_WRN("DCDC CORE #18: 0x%02X",
			dcdc_core_r8(pdi_conf_test_ana_noauto));
	OPTIC_DEBUG_WRN("DCDC CORE #19: 0x%02X",
			dcdc_core_r8(pdi_conf_test_dig_noauto));

	OPTIC_DEBUG_WRN("DCDC CORE #20: 0x%02X",
			dcdc_core_r8(pdi_dcdc_status));
	OPTIC_DEBUG_WRN("DCDC CORE #21: 0x%02X",
			dcdc_core_r8(pdi_pid_status));
	OPTIC_DEBUG_WRN("DCDC CORE #22: 0x%02X",
			dcdc_core_r8(pdi_duty_cycle));
	OPTIC_DEBUG_WRN("DCDC CORE #23: 0x%02X",
			dcdc_core_r8(pdi_non_ov_delay));
	OPTIC_DEBUG_WRN("DCDC CORE #24: 0x%02X",
			dcdc_core_r8(pdi_analog_gain));

	OPTIC_DEBUG_WRN("DCDC CORE #25: 0x%02X",
			dcdc_core_r8(pdi_duty_cycle_max_sat));
	OPTIC_DEBUG_WRN("DCDC CORE #26: 0x%02X",
			dcdc_core_r8(pdi_duty_cycle_min_sat));
	OPTIC_DEBUG_WRN("DCDC CORE #27: 0x%02X",
			dcdc_core_r8(pdi_duty_cycle_max));
	OPTIC_DEBUG_WRN("DCDC CORE #28: 0x%02X",
			dcdc_core_r8(pdi_duty_cycle_min));

	OPTIC_DEBUG_WRN("DCDC CORE #29: 0x%02X",
			dcdc_core_r8(pdi_error_max));
	OPTIC_DEBUG_WRN("DCDC CORE #30: 0x%02X",
			dcdc_core_r8(pdi_error_read));
	OPTIC_DEBUG_WRN("DCDC CORE #31: 0x%02X",
			dcdc_core_r8(pdi_delay_deglitch));
	OPTIC_DEBUG_WRN("DCDC CORE #32: 0x%02X",
			dcdc_core_r8(pdi_latch_control));
	OPTIC_DEBUG_WRN("DCDC CORE #33: 0x%02X",
			dcdc_core_r8(pdi_latch_control_noauto));
	OPTIC_DEBUG_WRN("DCDC CORE #34: 0x%02X",
			dcdc_core_r8(pdi_cap_clk_cnt));
	OPTIC_DEBUG_WRN("DCDC CORE #35: 0x%02X",
			dcdc_core_r8(pdi_mdll_divider));

	return OPTIC_STATUS_OK;
}
#endif

/*! @} */
/*! @} */
