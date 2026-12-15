/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, DCDC DDR Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_STATUS_DCDC_DDR_INTERNAL DC/DC DDR Converter Module - Internal
   @{
*/

#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_calc.h"
#include "drv_optic_ll_dcdc_ddr.h"

#if defined(LINUX) && defined(__KERNEL__)
#include <falcon/sys1_reg.h>
#include <falcon/sysctrl.h>
#endif
#include "drv_optic_reg_dcdc.h"


#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_DCDC == ACTIVE))
enum optic_errorcode optic_ll_dcdc_ddr_dump ( void )
{
	OPTIC_DEBUG_WRN("DCDC DDR #0: 0x%02X",
			dcdc_ddr_r8(pdi_pid_hi_b0));
	OPTIC_DEBUG_WRN("DCDC DDR #1: 0x%02X",
			dcdc_ddr_r8(pdi_pid_lo_b0));
	OPTIC_DEBUG_WRN("DCDC DDR #2: 0x%02X",
			dcdc_ddr_r8(pdi_pid_hi_b1));
	OPTIC_DEBUG_WRN("DCDC DDR #3: 0x%02X",
			dcdc_ddr_r8(pdi_pid_lo_b1));
	OPTIC_DEBUG_WRN("DCDC DDR #4: 0x%02X",
			dcdc_ddr_r8(pdi_pid_hi_b2));
	OPTIC_DEBUG_WRN("DCDC DDR #5: 0x%02X",
			dcdc_ddr_r8(pdi_pid_lo_b2));

	OPTIC_DEBUG_WRN("DCDC DDR #6: 0x%02X",
			dcdc_ddr_r8(pdi_clk_set0));
	OPTIC_DEBUG_WRN("DCDC DDR #7: 0x%02X",
			dcdc_ddr_r8(pdi_clk_set1));

	OPTIC_DEBUG_WRN("DCDC DDR #8: 0x%02X",
			dcdc_ddr_r8(pdi_pwm0));
	OPTIC_DEBUG_WRN("DCDC DDR #9: 0x%02X",
			dcdc_ddr_r8(pdi_pwm1));
	OPTIC_DEBUG_WRN("DCDC DDR #10: 0x%02X",
			dcdc_ddr_r8(pdi_bias_vreg));
	OPTIC_DEBUG_WRN("DCDC DDR #11: 0x%02X",
			dcdc_ddr_r8(pdi_dig_ref));
	OPTIC_DEBUG_WRN("DCDC DDR #12: 0x%02X",
			dcdc_ddr_r8(pdi_general));


	OPTIC_DEBUG_WRN("DCDC DDR #13: 0x%02X",
			dcdc_ddr_r8(pdi_adc0));
	OPTIC_DEBUG_WRN("DCDC DDR #14: 0x%02X",
			dcdc_ddr_r8(pdi_adc1));
	OPTIC_DEBUG_WRN("DCDC DDR #15: 0x%02X",
			dcdc_ddr_r8(pdi_adc2));

	OPTIC_DEBUG_WRN("DCDC DDR #16: 0x%02X",
			dcdc_ddr_r8(pdi_conf_test_ana));
	OPTIC_DEBUG_WRN("DCDC DDR #17: 0x%02X",
			dcdc_ddr_r8(pdi_conf_test_dig));
	OPTIC_DEBUG_WRN("DCDC DDR #18: 0x%02X",
			dcdc_ddr_r8(pdi_conf_test_ana_noauto));
	OPTIC_DEBUG_WRN("DCDC DDR #19: 0x%02X",
			dcdc_ddr_r8(pdi_conf_test_dig_noauto));

	OPTIC_DEBUG_WRN("DCDC DDR #20: 0x%02X",
			dcdc_ddr_r8(pdi_dcdc_status));
	OPTIC_DEBUG_WRN("DCDC DDR #21: 0x%02X",
			dcdc_ddr_r8(pdi_pid_status));
	OPTIC_DEBUG_WRN("DCDC DDR #22: 0x%02X",
			dcdc_ddr_r8(pdi_duty_cycle));
	OPTIC_DEBUG_WRN("DCDC DDR #23: 0x%02X",
			dcdc_ddr_r8(pdi_non_ov_delay));
	OPTIC_DEBUG_WRN("DCDC DDR #24: 0x%02X",
			dcdc_ddr_r8(pdi_analog_gain));

	OPTIC_DEBUG_WRN("DCDC DDR #25: 0x%02X",
			dcdc_ddr_r8(pdi_duty_cycle_max_sat));
	OPTIC_DEBUG_WRN("DCDC DDR #26: 0x%02X",
			dcdc_ddr_r8(pdi_duty_cycle_min_sat));
	OPTIC_DEBUG_WRN("DCDC DDR #27: 0x%02X",
			dcdc_ddr_r8(pdi_duty_cycle_max));
	OPTIC_DEBUG_WRN("DCDC DDR #28: 0x%02X",
			dcdc_ddr_r8(pdi_duty_cycle_min));

	OPTIC_DEBUG_WRN("DCDC DDR #29: 0x%02X",
			dcdc_ddr_r8(pdi_error_max));
	OPTIC_DEBUG_WRN("DCDC DDR #30: 0x%02X",
			dcdc_ddr_r8(pdi_error_read));
	OPTIC_DEBUG_WRN("DCDC DDR #31: 0x%02X",
			dcdc_ddr_r8(pdi_delay_deglitch));
	OPTIC_DEBUG_WRN("DCDC DDR #32: 0x%02X",
			dcdc_ddr_r8(pdi_latch_control));
	OPTIC_DEBUG_WRN("DCDC DDR #33: 0x%02X",
			dcdc_ddr_r8(pdi_latch_control_noauto));
	OPTIC_DEBUG_WRN("DCDC DDR #34: 0x%02X",
			dcdc_ddr_r8(pdi_cap_clk_cnt));
	OPTIC_DEBUG_WRN("DCDC DDR #35: 0x%02X",
			dcdc_ddr_r8(pdi_mdll_divider));

	return OPTIC_STATUS_OK;
}
#endif

/*! @} */
/*! @} */
