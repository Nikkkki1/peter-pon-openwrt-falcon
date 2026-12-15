/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, PMA PLL Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_PLL_INTERNAL PLL Module - Internal
   @{
*/

#include "drv_optic_ll_pll.h"
#include "drv_optic_register.h"
#include "drv_optic_reg_pma.h"
#include "drv_optic_calc.h"		/* optic_div_round_i32 */

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_PLL == ACTIVE))
static enum optic_errorcode optic_ll_pll_dump ( void );
static enum optic_errorcode optic_ll_pll_dump_status ( void );
#endif

/**
   Calibrate PLL and wait for locking.

   \return
   - OPTIC_STATUS_PLL_LOCKED - PLL locked,
   - OPTIC_STATUS_PLL_NOTLOCKED - PLL not locked
   - OPTIC_STATUS_PLL_LOCKTIMEOUT - timeout while PLL calibration

      1. Activate the PLL
      tmp = (
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_BIAS(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_CP(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_DIV(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_DIV2(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_DIV8(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_DIV5(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_FIX_PH_CORE_F(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_FD_IN_BUFFER(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_LDO_VCO(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_LF(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_PWD_VREFS(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_REF_CLK_O_MTR_EN(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_REFCLK_O_EN(1) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_REFCLK_SEL(1) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_TEST_EXT_FD_IN_EN(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_VCO_VCTRL_WHEN_CT(0) |
         ELEM_GPON_PLL_SLICE_PDI_A_CTRL3_MMD(46));
      io_write(ADR_GPON_PLL_SLICE_PDI_A_CTRL3, tmp);

      2. Wait 5 us

      3. Release the PLL reset
      tmp = (
         ELEM_GPON_PLL_SLICE_PDI_CTRL2_CONST_SDM(0x83) |
         ELEM_GPON_PLL_SLICE_PDI_CTRL2_EN_CONST_SDM_REG(0) |
         ELEM_GPON_PLL_SLICE_PDI_CTRL2_EN_CONST_SDM(1) |
         ELEM_GPON_PLL_SLICE_PDI_CTRL2_PLL_ENSDM(1) |
         ELEM_GPON_PLL_SLICE_PDI_CTRL2_PLL_ENWAVEGEN(0) |
         ELEM_GPON_PLL_SLICE_PDI_CTRL2_PLLDIGTEST(0) |
         ELEM_GPON_PLL_SLICE_PDI_CTRL2_PLL_RESETN(1));
      io_write(ADR_GPON_PLL_SLICE_PDI_CTRL2, tmp);

      4. Wait for PLL lock, check GPON_PLL_SLICE_PDI.STATUS.LOCK 0 --> 1

*/
enum optic_errorcode optic_ll_pll_calibrate ( void )
{
	enum optic_errorcode ret;
	uint32_t reg;
	uint32_t cnt = 100;

/* try PLL start like in phyton scrip
 * is however only slightly different to "original"
 * implementation by Henrik
 * Commented because stuck on boot seen in rarely occasions
 */
#if 0
	/*write reset values to HW*/
	pma_w32 ( 0x00000AB6, gpon_pll_slice_pdi_pmd_resetcontrol );
	pma_w32 ( 0x00008e39, gpon_pll_slice_pdi_ctrl1 );
	pma_w32 ( 0x00000283, gpon_pll_slice_pdi_ctrl2 );
	pma_w32 ( 0x00000041, gpon_pll_slice_pdi_ctrl3 );
	pma_w32 ( 0x00000000, gpon_pll_slice_pdi_ctrl4 );
	pma_w32 ( 0x00000000, gpon_pll_slice_pdi_ctrl5 );
	pma_w32 ( 0x00000000, gpon_pll_slice_pdi_ctrl6 );
	pma_w32 ( 0x00000000, gpon_pll_slice_pdi_ctrl7 );
	pma_w32 ( 0x00000000, gpon_pll_slice_pdi_a_ctrl1 );
	pma_w32 ( 0x00018000, gpon_pll_slice_pdi_a_ctrl2 );
	pma_w32 ( 0x00B86001, gpon_pll_slice_pdi_a_ctrl3 );
	pma_w32 ( 0x00000000, gpon_pll_slice_pdi_status );
	pma_w32 ( 0x00000000, gpon_pll_slice_pdi_pma_top_ctrl );
	/* OPTIC_DEBUG_ERR("PLL reset"); */

	/* PD PLL*/
	reg = ((0x2E << PMA_A_CTRL3_MMD_OFFSET) & PMA_A_CTRL3_MMD_MASK) |
          ((1 << PMA_A_CTRL3_VCO_VCTRL_WHEN_CT_OFFSET) & PMA_A_CTRL3_VCO_VCTRL_WHEN_CT_MASK) |
	      PMA_A_CTRL3_REFCLK_SEL |
	      PMA_A_CTRL3_REFCLK_O_EN |
	      PMA_A_CTRL3_PWD;
	pma_w32 ( reg, gpon_pll_slice_pdi_a_ctrl3 );

	/* supply adjust */
	reg = ((0x5 << PMA_A_CTRL2_LDO_VREF_SEL_OFFSET) & PMA_A_CTRL2_LDO_VREF_SEL_MASK) |
	      ((0x3 << PMA_A_CTRL2_CURR_SEL_PI_OFFSET) & PMA_A_CTRL2_CURR_SEL_PI_MASK) |
	      ((0x3 << PMA_A_CTRL2_CURR_SEL_DIV2_OFFSET) & PMA_A_CTRL2_CURR_SEL_DIV2_MASK);
	pma_w32 ( reg, gpon_pll_slice_pdi_a_ctrl2 );

	reg = PMA_CTRL2_PLL_ENSDM |
	      PMA_CTRL2_EN_CONST_SDM_EN |
	      ((0x83 << PMA_CTRL2_CONST_SDM_OFFSET) & PMA_CTRL2_CONST_SDM_MASK);
	pma_w32 ( reg, gpon_pll_slice_pdi_ctrl2 );

	optic_udelay(100);

	/* release PLL powerdown */
	reg = ((0x2E << PMA_A_CTRL3_MMD_OFFSET) & PMA_A_CTRL3_MMD_MASK) |
          ((1 << PMA_A_CTRL3_VCO_VCTRL_WHEN_CT_OFFSET) & PMA_A_CTRL3_VCO_VCTRL_WHEN_CT_MASK) |
	      PMA_A_CTRL3_REFCLK_SEL |
	      PMA_A_CTRL3_REFCLK_O_EN;
	pma_w32 ( reg, gpon_pll_slice_pdi_a_ctrl3 );

	optic_udelay(100);

	/* release digital PLL reset */
	reg = PMA_CTRL2_PLL_RESETN |
		  PMA_CTRL2_EN_CONST_SDM_EN |
		  PMA_CTRL2_PLL_ENSDM |
	      ((0x83 << PMA_CTRL2_CONST_SDM_OFFSET) & PMA_CTRL2_CONST_SDM_MASK);
	pma_w32 ( reg, gpon_pll_slice_pdi_ctrl2 );

	reg = ((0x0D << PMA_CTRL3_EXT_SELVCO_OFFSET) &
	                PMA_CTRL3_EXT_SELVCO_MASK) |
	      ((4 << PMA_CTRL3_EXT_MMD_DIV_RATIO_OFFSET) &
	             PMA_CTRL3_EXT_MMD_DIV_RATIO_MASK) |
	      PMA_CTRL3_EN_BIN_CAL_EN;
	pma_w32 ( reg, gpon_pll_slice_pdi_ctrl3 );

	optic_udelay(100);
	/* OPTIC_DEBUG_ERR("PLL wait lock"); */
#endif
#if 1
	/* manually tune the vco */
	optic_ll_pll_vco_set ();

	/* reset to digital PLL */
	reg = PMA_CTRL2_PLL_ENSDM |
	      PMA_CTRL2_EN_CONST_SDM_EN |
	      ((0x83 << PMA_CTRL2_CONST_SDM_OFFSET) & PMA_CTRL2_CONST_SDM_MASK);
	pma_w32 ( reg, gpon_pll_slice_pdi_ctrl2 );

	/* deactivate analog power down, activate PLL */
	reg = ((46 << PMA_A_CTRL3_MMD_OFFSET) & PMA_A_CTRL3_MMD_MASK) |
              ((1 << PMA_A_CTRL3_VCO_VCTRL_WHEN_CT_OFFSET) &
                     PMA_A_CTRL3_VCO_VCTRL_WHEN_CT_MASK) |
	      PMA_A_CTRL3_REFCLK_SEL |
	      PMA_A_CTRL3_REFCLK_O_EN |
	      PMA_A_CTRL3_PWD;
	pma_w32 ( reg, gpon_pll_slice_pdi_a_ctrl3 );

	optic_udelay(100);
	ret = optic_ll_pll_start ( OPTIC_NOMODE );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_ll_pll_calibrate: %d",
				ret);
	}
	optic_udelay(100);

	pma_w32_mask ( PMA_A_CTRL3_PWD, 0, gpon_pll_slice_pdi_a_ctrl3 );

	/* release reset to digital PLL */
	reg = PMA_CTRL2_PLL_RESETN |
	      PMA_CTRL2_PLL_ENSDM |
	      PMA_CTRL2_EN_CONST_SDM_EN |
	      ((0x83 << PMA_CTRL2_CONST_SDM_OFFSET) & PMA_CTRL2_CONST_SDM_MASK);
	pma_w32 ( reg, gpon_pll_slice_pdi_ctrl2 );


	/* wait to release reset to digital PLL */
	optic_udelay(100);
#endif
	/* wait until PLL locked */
	while ((cnt) && (((pma_r32(gpon_pll_slice_pdi_status) &
	       PMA_STATUS_STARTUP_RDY_MASK) >>
	       PMA_STATUS_STARTUP_RDY_OFFSET) != 1)) {
		cnt--;
#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_PLL == ACTIVE))
		optic_ll_pll_dump_status ();
#endif
		optic_udelay(10);
	}

	optic_udelay(1000);


	/* try PLL start like in phyton scrip
	 * is however only slightly different to "original"
	 * implementation by Henrik
	 * Commented because stuck on boot seen in rarely occasions
	 */
#if 0
	/* no PD, but still reset */
	pma_w32 ( 0x0, gpon_pll_slice_pdi_pmd_resetcontrol );
#endif
	/* PLL calibration finished */
	if (cnt) {
		return optic_ll_pll_check ( );
	} else
		return OPTIC_STATUS_PLL_LOCKTIMEOUT;

}

enum optic_errorcode optic_ll_pll_vco_set ( void )
{
	uint32_t reg;

	reg = ((0x0D << PMA_CTRL3_EXT_SELVCO_OFFSET) &
	                PMA_CTRL3_EXT_SELVCO_MASK) |
	      ((4 << PMA_CTRL3_EXT_MMD_DIV_RATIO_OFFSET) &
	             PMA_CTRL3_EXT_MMD_DIV_RATIO_MASK) |
	      PMA_CTRL3_EN_BIN_CAL_EN;

	/* don't use external SEL VCO
	if (mode == OPTIC_ENABLE)
		reg |= PMA_CTRL3_EN_EXT_SELVCO_EN;
	*/

	pma_w32 ( reg, gpon_pll_slice_pdi_ctrl3 );

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_PLL == ACTIVE))
	OPTIC_DEBUG_WRN("PLL CTRL3: 0x%08X", reg);
#endif
	return OPTIC_STATUS_OK;
}



enum optic_errorcode optic_ll_pll_check ( void )
{
	if ((pma_r32(gpon_pll_slice_pdi_status) & PMA_STATUS_LOCK)
	    == PMA_STATUS_LOCK)
		return OPTIC_STATUS_PLL_LOCKED;
	else
		return OPTIC_STATUS_PLL_NOTLOCKED;
}


/**
   set omu/bosa mode, reset power down

   A) OMU:
      1. Select the OMU operation mode
      tmp = (
         ELEM_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL_EXT_LASER_EN(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL_TX_CLK_SEL(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL_RX_CLK_SEL(1) );
      io_write(ADR_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL, tmp);

      2. Disable reset for TX(omu), RX(omu), MM, DLL
         Disable power down for RXOMU, TXOMU, MM, DLL
      tmp = (
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_TX_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_TX_PD(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_TXOMU_PD(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_RX_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_RX_PD(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_RXOMU_PD(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_BFD_RSTN(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_BFD_PD(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_MM_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_MM_PD(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_DLL_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_DLL_PD(0) );
      io_write(ADR_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL, tmp);

   B) BOSA:
      1. Select the OMU operation mode
      tmp = (
         ELEM_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL_EXT_LASER_EN(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL_TX_CLK_SEL(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL_RX_CLK_SEL(0) );
      io_write(ADR_GPON_PLL_SLICE_PDI_PMA_TOP_CTRL, tmp);

      2. Disable reset for TX(omu), RX(omu), BFD, MM, DLL
         Disable power down for RX, TX, BFD, MM, DLL
      tmp = (
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_TX_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_TX_PD(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_TXOMU_PD(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_RX_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_RX_PD(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_RXOMU_PD(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_BFD_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_BFD_PD(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_MM_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_MM_PD(0) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_DLL_RSTN(1) |
         ELEM_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL_DLL_PD(0) );
      io_write(ADR_GPON_PLL_SLICE_PDI_PMD_RESETCONTROL, tmp);
*/
enum optic_errorcode optic_ll_pll_start ( const enum optic_manage_mode mode )
{
	uint32_t reg_top_ctrl = 0, reg_resetcontrol;

	/* keep voice pll as defined by voice driver if any */
	reg_resetcontrol = pma_r32 (gpon_pll_slice_pdi_pmd_resetcontrol) & 
		(PMA_PMD_RESETCONTROL_DLL_PD | PMA_PMD_RESETCONTROL_DLL_RSTN);
	switch (mode) {
	case OPTIC_NOMODE:
		/* OMU mode for TX + RX clock */
		reg_top_ctrl = (PMA_PMA_TOP_CTRL_TX_CLK_SEL |
	       			PMA_PMA_TOP_CTRL_RX_CLK_SEL);

		/* all power down + reset */
		reg_resetcontrol |= (PMA_PMD_RESETCONTROL_MM_PD |
		                    PMA_PMD_RESETCONTROL_BFD_PD |
		                    PMA_PMD_RESETCONTROL_TXOMU_PD |
		                    PMA_PMD_RESETCONTROL_TX_PD |
		                    PMA_PMD_RESETCONTROL_RXOMU_PD |
		                    PMA_PMD_RESETCONTROL_RX_PD);

		break;
	case OPTIC_OMU:
		/* OMU mode for TX + RX clock */
		reg_top_ctrl = (PMA_PMA_TOP_CTRL_TX_CLK_SEL |
	       			PMA_PMA_TOP_CTRL_RX_CLK_SEL|
	       			PMA_PMA_TOP_CTRL_EXT_LASER_EN);
		/* disable power down + no reset RX/TX OMU, DLL, MM */
		reg_resetcontrol |= (PMA_PMD_RESETCONTROL_MM_RSTN |
				    PMA_PMD_RESETCONTROL_BFD_PD |
				    PMA_PMD_RESETCONTROL_TX_PD |
				    PMA_PMD_RESETCONTROL_TX_RSTN |
				    PMA_PMD_RESETCONTROL_RX_PD |
				    PMA_PMD_RESETCONTROL_RX_RSTN);
		break;
	case OPTIC_BOSA:
		/* no OMU mode for TX + RX clock */
		reg_top_ctrl = 0;
		/* disable power down + no reset RX/TX, DLL, MM, BFD */
		reg_resetcontrol |= (PMA_PMD_RESETCONTROL_MM_RSTN |
		                    PMA_PMD_RESETCONTROL_BFD_RSTN |
		                    PMA_PMD_RESETCONTROL_TXOMU_PD |
		                    PMA_PMD_RESETCONTROL_TX_RSTN |
		                    PMA_PMD_RESETCONTROL_RXOMU_PD |
		                    PMA_PMD_RESETCONTROL_RX_RSTN);
		break;
	case OPTIC_BOSA_2:
		/* OMU mode for RX clock */
		reg_top_ctrl = (PMA_PMA_TOP_CTRL_RX_CLK_SEL|
	       			PMA_PMA_TOP_CTRL_EXT_LASER_EN);
		/* disable power down + no reset RX OMU/TX, DLL, MM, BFD */
		reg_resetcontrol |= (PMA_PMD_RESETCONTROL_MM_RSTN |
		                    PMA_PMD_RESETCONTROL_BFD_RSTN |
		                    PMA_PMD_RESETCONTROL_TXOMU_PD |
		                    PMA_PMD_RESETCONTROL_TX_RSTN |
		                    PMA_PMD_RESETCONTROL_RX_PD |
		                    PMA_PMD_RESETCONTROL_RX_RSTN);
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	pma_w32 ( reg_top_ctrl, gpon_pll_slice_pdi_pma_top_ctrl );
	pma_w32 ( reg_resetcontrol, gpon_pll_slice_pdi_pmd_resetcontrol );

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_PLL == ACTIVE))
	optic_ll_pll_dump ();
#endif

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_pll_laser_set ( const uint32_t single_ended )
{
	pma_w32_mask ( PMA_PMA_TOP_CTRL_EXT_LASER_EN, (single_ended != 0)?
		       PMA_PMA_TOP_CTRL_EXT_LASER_EN : 0,
		       gpon_pll_slice_pdi_pma_top_ctrl );

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_PLL == ACTIVE))
	OPTIC_DEBUG_WRN("PLL TOP_CTRL: 0x%08X",
			 pma_r32 ( gpon_pll_slice_pdi_pma_top_ctrl ));
#endif

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_pll_rogue (void)
{
	pma_w32_mask ( PMA_PMD_RESETCONTROL_TX_RSTN |
			PMA_PMD_RESETCONTROL_TX_PD |
			PMA_PMD_RESETCONTROL_BFD_RSTN |
			PMA_PMD_RESETCONTROL_BFD_PD,
			0,
		    gpon_pll_slice_pdi_pmd_resetcontrol );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_pll_module_set ( const enum optic_pll_module
					       module,
                                               const enum optic_activation
                                               mode )
{
	switch (module) {
	case OPTIC_PLL_TX:
		pma_w32_mask ( PMA_PMD_RESETCONTROL_TX_RSTN,
			       (mode == OPTIC_ENABLE)?
				PMA_PMD_RESETCONTROL_TX_RSTN : 0,
			       gpon_pll_slice_pdi_pmd_resetcontrol );
		break;
	case OPTIC_PLL_RX:
		pma_w32_mask ( PMA_PMD_RESETCONTROL_RX_RSTN,
			       (mode == OPTIC_ENABLE)?
				PMA_PMD_RESETCONTROL_RX_RSTN : 0,
			       gpon_pll_slice_pdi_pmd_resetcontrol );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_pll_module_get ( const enum optic_pll_module
					       module,
                                               enum optic_activation *mode )
{
	uint32_t reg = pma_r32(gpon_pll_slice_pdi_pmd_resetcontrol);

	if (mode == NULL)
		return OPTIC_STATUS_ERR;

	switch (module) {
	case OPTIC_PLL_TX:
		*mode = (reg & PMA_PMD_RESETCONTROL_TX_RSTN) ?
		        OPTIC_ENABLE : OPTIC_DISABLE;
		break;
	case OPTIC_PLL_RX:
		*mode = (reg & PMA_PMD_RESETCONTROL_RX_RSTN) ?
		        OPTIC_ENABLE : OPTIC_DISABLE;
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_PLL == ACTIVE))
static enum optic_errorcode optic_ll_pll_dump ( void )
{
	uint32_t reg;

	reg = pma_r32 ( gpon_pll_slice_pdi_pmd_resetcontrol );
	OPTIC_DEBUG_WRN("PLL RESETCONTROL: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_ctrl1 );
	OPTIC_DEBUG_WRN("PLL CTRL1: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_ctrl2 );
	OPTIC_DEBUG_WRN("PLL CTRL2: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_ctrl3 );
	OPTIC_DEBUG_WRN("PLL CTRL3: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_ctrl4 );
	OPTIC_DEBUG_WRN("PLL CTRL4: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_ctrl5 );
	OPTIC_DEBUG_WRN("PLL CTRL5: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_ctrl6 );
	OPTIC_DEBUG_WRN("PLL CTRL6: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_ctrl7 );
	OPTIC_DEBUG_WRN("PLL CTRL7: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_a_ctrl1 );
	OPTIC_DEBUG_WRN("PLL A_CTRL1: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_a_ctrl2 );
	OPTIC_DEBUG_WRN("PLL A_CTRL2: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_a_ctrl3 );
	OPTIC_DEBUG_WRN("PLL A_CTRL3: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_status );
	OPTIC_DEBUG_WRN("PLL STATUS: 0x%08X", reg);

	reg = pma_r32 ( gpon_pll_slice_pdi_pma_top_ctrl );
	OPTIC_DEBUG_WRN("PLL TOP_CTRL: 0x%08X", reg);

	return OPTIC_STATUS_OK;
}

static enum optic_errorcode optic_ll_pll_dump_status ( void )
{
	uint32_t reg;

	reg = pma_r32 ( gpon_pll_slice_pdi_status );
	OPTIC_DEBUG_WRN("PLL STATUS: 0x%08X", reg);

	return OPTIC_STATUS_OK;
}
#endif

enum optic_errorcode optic_ll_pll_dll_pd_enable ( const uint32_t enable )
{
	if ( enable )
		pma_w32_mask ( 0, PMA_PMD_RESETCONTROL_DLL_PD,
			       gpon_pll_slice_pdi_pmd_resetcontrol );
	else
		pma_w32_mask ( PMA_PMD_RESETCONTROL_DLL_PD, 0,
			       gpon_pll_slice_pdi_pmd_resetcontrol );

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_pll_dll_rstn_enable ( const uint32_t enable )
{
	if ( enable )
		pma_w32_mask ( PMA_PMD_RESETCONTROL_DLL_RSTN, 0,
			       gpon_pll_slice_pdi_pmd_resetcontrol );
	else
		pma_w32_mask ( 0, PMA_PMD_RESETCONTROL_DLL_RSTN,
			       gpon_pll_slice_pdi_pmd_resetcontrol );

	return OPTIC_STATUS_OK;
}

#define OPTIC_PLL_DSM_POINTS	2001
#define OPTIC_PLL_DSM_SAMPLES	5
#define OPTIC_PLL_DSM_KEY_MIN	(-1000662)	/* = -0xf44d6 */
#define OPTIC_PLL_DSM_KEY_SPAN	41748		/* = 0xa314 = key[2000] - key[0] + 1 */

struct optic_pll_dsm_point {
	int32_t dsm;
	int32_t word;
};

static const struct optic_pll_dsm_point optic_pll_dsm_table[OPTIC_PLL_DSM_POINTS] = {
	{ -1000662, 20971 }, { -1000642, 20950 }, { -1000621, 20929 }, { -1000600, 20908 },
	{ -1000579, 20887 }, { -1000558, 20866 }, { -1000537, 20845 }, { -1000516, 20824 },
	{ -1000495, 20803 }, { -1000475, 20783 }, { -1000454, 20762 }, { -1000433, 20740 },
	{ -1000412, 20719 }, { -1000391, 20698 }, { -1000370, 20677 }, { -1000349, 20656 },
	{ -1000328, 20635 }, { -1000308, 20615 }, { -1000287, 20594 }, { -1000266, 20573 },
	{ -1000245, 20552 }, { -1000224, 20530 }, { -1000203, 20509 }, { -1000182, 20488 },
	{ -1000161, 20467 }, { -1000141, 20447 }, { -1000120, 20426 }, { -1000099, 20405 },
	{ -1000078, 20384 }, { -1000057, 20363 }, { -1000036, 20342 }, { -1000015, 20321 },
	{ -999995, 20300 }, { -999974, 20279 }, { -999953, 20258 }, { -999932, 20237 },
	{ -999911, 20216 }, { -999890, 20195 }, { -999869, 20174 }, { -999848, 20153 },
	{ -999828, 20133 }, { -999807, 20112 }, { -999786, 20090 }, { -999765, 20069 },
	{ -999744, 20048 }, { -999723, 20027 }, { -999702, 20006 }, { -999681, 19985 },
	{ -999661, 19965 }, { -999640, 19944 }, { -999619, 19923 }, { -999598, 19902 },
	{ -999577, 19880 }, { -999556, 19859 }, { -999535, 19838 }, { -999514, 19817 },
	{ -999494, 19797 }, { -999473, 19776 }, { -999452, 19755 }, { -999431, 19734 },
	{ -999410, 19713 }, { -999389, 19692 }, { -999368, 19670 }, { -999347, 19649 },
	{ -999327, 19629 }, { -999306, 19608 }, { -999285, 19587 }, { -999264, 19566 },
	{ -999243, 19545 }, { -999222, 19524 }, { -999201, 19503 }, { -999180, 19482 },
	{ -999160, 19461 }, { -999139, 19440 }, { -999118, 19419 }, { -999097, 19398 },
	{ -999076, 19377 }, { -999055, 19356 }, { -999034, 19335 }, { -999013, 19314 },
	{ -998993, 19294 }, { -998972, 19273 }, { -998951, 19252 }, { -998930, 19230 },
	{ -998909, 19209 }, { -998888, 19188 }, { -998867, 19167 }, { -998846, 19146 },
	{ -998826, 19126 }, { -998805, 19105 }, { -998784, 19084 }, { -998763, 19063 },
	{ -998742, 19042 }, { -998721, 19020 }, { -998700, 18999 }, { -998679, 18978 },
	{ -998659, 18958 }, { -998638, 18937 }, { -998617, 18916 }, { -998596, 18895 },
	{ -998575, 18874 }, { -998554, 18853 }, { -998533, 18832 }, { -998512, 18810 },
	{ -998492, 18790 }, { -998471, 18769 }, { -998450, 18748 }, { -998429, 18727 },
	{ -998408, 18706 }, { -998387, 18685 }, { -998366, 18664 }, { -998345, 18643 },
	{ -998325, 18623 }, { -998304, 18601 }, { -998283, 18580 }, { -998262, 18559 },
	{ -998241, 18538 }, { -998220, 18517 }, { -998199, 18496 }, { -998179, 18476 },
	{ -998158, 18455 }, { -998137, 18434 }, { -998116, 18413 }, { -998095, 18391 },
	{ -998074, 18370 }, { -998053, 18349 }, { -998032, 18328 }, { -998012, 18308 },
	{ -997991, 18287 }, { -997970, 18266 }, { -997949, 18245 }, { -997928, 18224 },
	{ -997907, 18203 }, { -997886, 18182 }, { -997865, 18160 }, { -997845, 18140 },
	{ -997824, 18119 }, { -997803, 18098 }, { -997782, 18077 }, { -997761, 18056 },
	{ -997740, 18035 }, { -997719, 18014 }, { -997698, 17993 }, { -997678, 17973 },
	{ -997657, 17951 }, { -997636, 17930 }, { -997615, 17909 }, { -997594, 17888 },
	{ -997573, 17867 }, { -997552, 17846 }, { -997531, 17825 }, { -997511, 17805 },
	{ -997490, 17784 }, { -997469, 17763 }, { -997448, 17741 }, { -997427, 17720 },
	{ -997406, 17699 }, { -997385, 17678 }, { -997364, 17657 }, { -997344, 17637 },
	{ -997323, 17616 }, { -997302, 17595 }, { -997281, 17574 }, { -997260, 17553 },
	{ -997239, 17531 }, { -997218, 17510 }, { -997197, 17489 }, { -997177, 17469 },
	{ -997156, 17448 }, { -997135, 17427 }, { -997114, 17406 }, { -997093, 17385 },
	{ -997072, 17364 }, { -997051, 17343 }, { -997030, 17321 }, { -997010, 17301 },
	{ -996989, 17280 }, { -996968, 17259 }, { -996947, 17238 }, { -996926, 17217 },
	{ -996905, 17196 }, { -996884, 17175 }, { -996863, 17154 }, { -996843, 17134 },
	{ -996822, 17113 }, { -996801, 17091 }, { -996780, 17070 }, { -996759, 17049 },
	{ -996738, 17028 }, { -996717, 17007 }, { -996696, 16986 }, { -996676, 16966 },
	{ -996655, 16945 }, { -996634, 16924 }, { -996613, 16903 }, { -996592, 16881 },
	{ -996571, 16860 }, { -996550, 16839 }, { -996529, 16818 }, { -996509, 16798 },
	{ -996488, 16777 }, { -996467, 16756 }, { -996446, 16735 }, { -996425, 16714 },
	{ -996404, 16693 }, { -996383, 16671 }, { -996363, 16651 }, { -996342, 16630 },
	{ -996321, 16609 }, { -996300, 16588 }, { -996279, 16567 }, { -996258, 16546 },
	{ -996237, 16525 }, { -996216, 16504 }, { -996196, 16484 }, { -996175, 16462 },
	{ -996154, 16441 }, { -996133, 16420 }, { -996112, 16399 }, { -996091, 16378 },
	{ -996070, 16357 }, { -996049, 16336 }, { -996029, 16316 }, { -996008, 16295 },
	{ -995987, 16274 }, { -995966, 16252 }, { -995945, 16231 }, { -995924, 16210 },
	{ -995903, 16189 }, { -995882, 16168 }, { -995862, 16148 }, { -995841, 16127 },
	{ -995820, 16106 }, { -995799, 16085 }, { -995778, 16064 }, { -995757, 16043 },
	{ -995736, 16021 }, { -995715, 16000 }, { -995695, 15980 }, { -995674, 15959 },
	{ -995653, 15938 }, { -995632, 15917 }, { -995611, 15896 }, { -995590, 15875 },
	{ -995569, 15854 }, { -995548, 15833 }, { -995528, 15812 }, { -995507, 15791 },
	{ -995486, 15770 }, { -995465, 15749 }, { -995444, 15728 }, { -995423, 15707 },
	{ -995402, 15686 }, { -995381, 15665 }, { -995361, 15645 }, { -995340, 15624 },
	{ -995319, 15602 }, { -995298, 15581 }, { -995277, 15560 }, { -995256, 15539 },
	{ -995235, 15518 }, { -995214, 15497 }, { -995194, 15477 }, { -995173, 15456 },
	{ -995152, 15435 }, { -995131, 15414 }, { -995110, 15392 }, { -995089, 15371 },
	{ -995068, 15350 }, { -995047, 15329 }, { -995027, 15309 }, { -995006, 15288 },
	{ -994985, 15267 }, { -994964, 15246 }, { -994943, 15225 }, { -994922, 15204 },
	{ -994901, 15182 }, { -994880, 15161 }, { -994860, 15141 }, { -994839, 15120 },
	{ -994818, 15099 }, { -994797, 15078 }, { -994776, 15057 }, { -994755, 15036 },
	{ -994734, 15015 }, { -994713, 14994 }, { -994693, 14974 }, { -994672, 14952 },
	{ -994651, 14931 }, { -994630, 14910 }, { -994609, 14889 }, { -994588, 14868 },
	{ -994567, 14847 }, { -994547, 14827 }, { -994526, 14806 }, { -994505, 14785 },
	{ -994484, 14764 }, { -994463, 14742 }, { -994442, 14721 }, { -994421, 14700 },
	{ -994400, 14679 }, { -994380, 14659 }, { -994359, 14638 }, { -994338, 14617 },
	{ -994317, 14596 }, { -994296, 14575 }, { -994275, 14554 }, { -994254, 14532 },
	{ -994233, 14511 }, { -994213, 14491 }, { -994192, 14470 }, { -994171, 14449 },
	{ -994150, 14428 }, { -994129, 14407 }, { -994108, 14386 }, { -994087, 14365 },
	{ -994066, 14344 }, { -994046, 14323 }, { -994025, 14302 }, { -994004, 14281 },
	{ -993983, 14260 }, { -993962, 14239 }, { -993941, 14218 }, { -993920, 14197 },
	{ -993899, 14176 }, { -993879, 14156 }, { -993858, 14135 }, { -993837, 14114 },
	{ -993816, 14092 }, { -993795, 14071 }, { -993774, 14050 }, { -993753, 14029 },
	{ -993732, 14008 }, { -993712, 13988 }, { -993691, 13967 }, { -993670, 13946 },
	{ -993649, 13925 }, { -993628, 13904 }, { -993607, 13882 }, { -993586, 13861 },
	{ -993565, 13840 }, { -993545, 13820 }, { -993524, 13799 }, { -993503, 13778 },
	{ -993482, 13757 }, { -993461, 13736 }, { -993440, 13715 }, { -993419, 13694 },
	{ -993398, 13672 }, { -993378, 13652 }, { -993357, 13631 }, { -993336, 13610 },
	{ -993315, 13589 }, { -993294, 13568 }, { -993273, 13547 }, { -993252, 13526 },
	{ -993231, 13505 }, { -993211, 13485 }, { -993190, 13463 }, { -993169, 13442 },
	{ -993148, 13421 }, { -993127, 13400 }, { -993106, 13379 }, { -993085, 13358 },
	{ -993064, 13337 }, { -993044, 13317 }, { -993023, 13296 }, { -993002, 13275 },
	{ -992981, 13253 }, { -992960, 13232 }, { -992939, 13211 }, { -992918, 13190 },
	{ -992897, 13169 }, { -992877, 13149 }, { -992856, 13128 }, { -992835, 13107 },
	{ -992814, 13086 }, { -992793, 13065 }, { -992772, 13044 }, { -992751, 13022 },
	{ -992731, 13002 }, { -992710, 12981 }, { -992689, 12960 }, { -992668, 12939 },
	{ -992647, 12918 }, { -992626, 12897 }, { -992605, 12876 }, { -992584, 12855 },
	{ -992564, 12835 }, { -992543, 12813 }, { -992522, 12792 }, { -992501, 12771 },
	{ -992480, 12750 }, { -992459, 12729 }, { -992438, 12708 }, { -992417, 12687 },
	{ -992397, 12667 }, { -992376, 12646 }, { -992355, 12625 }, { -992334, 12603 },
	{ -992313, 12582 }, { -992292, 12561 }, { -992271, 12540 }, { -992250, 12519 },
	{ -992230, 12499 }, { -992209, 12478 }, { -992188, 12457 }, { -992167, 12436 },
	{ -992146, 12415 }, { -992125, 12393 }, { -992104, 12372 }, { -992083, 12351 },
	{ -992063, 12331 }, { -992042, 12310 }, { -992021, 12289 }, { -992000, 12268 },
	{ -991979, 12247 }, { -991958, 12226 }, { -991937, 12205 }, { -991916, 12183 },
	{ -991896, 12163 }, { -991875, 12142 }, { -991854, 12121 }, { -991833, 12100 },
	{ -991812, 12079 }, { -991791, 12058 }, { -991770, 12037 }, { -991749, 12016 },
	{ -991729, 11996 }, { -991708, 11975 }, { -991687, 11953 }, { -991666, 11932 },
	{ -991645, 11911 }, { -991624, 11890 }, { -991603, 11869 }, { -991582, 11848 },
	{ -991562, 11828 }, { -991541, 11807 }, { -991520, 11786 }, { -991499, 11765 },
	{ -991478, 11743 }, { -991457, 11722 }, { -991436, 11701 }, { -991415, 11680 },
	{ -991395, 11660 }, { -991374, 11639 }, { -991353, 11618 }, { -991332, 11597 },
	{ -991311, 11576 }, { -991290, 11555 }, { -991269, 11533 }, { -991248, 11512 },
	{ -991228, 11492 }, { -991207, 11471 }, { -991186, 11450 }, { -991165, 11429 },
	{ -991144, 11408 }, { -991123, 11387 }, { -991102, 11366 }, { -991082, 11346 },
	{ -991061, 11324 }, { -991040, 11303 }, { -991019, 11282 }, { -990998, 11261 },
	{ -990977, 11240 }, { -990956, 11219 }, { -990935, 11198 }, { -990915, 11178 },
	{ -990894, 11157 }, { -990873, 11136 }, { -990852, 11114 }, { -990831, 11093 },
	{ -990810, 11072 }, { -990789, 11051 }, { -990768, 11030 }, { -990748, 11010 },
	{ -990727, 10989 }, { -990706, 10968 }, { -990685, 10947 }, { -990664, 10926 },
	{ -990643, 10905 }, { -990622, 10883 }, { -990601, 10862 }, { -990581, 10842 },
	{ -990560, 10821 }, { -990539, 10800 }, { -990518, 10779 }, { -990497, 10758 },
	{ -990476, 10737 }, { -990455, 10716 }, { -990434, 10695 }, { -990414, 10674 },
	{ -990393, 10653 }, { -990372, 10632 }, { -990351, 10611 }, { -990330, 10590 },
	{ -990309, 10569 }, { -990288, 10548 }, { -990267, 10527 }, { -990247, 10507 },
	{ -990226, 10486 }, { -990205, 10464 }, { -990184, 10443 }, { -990163, 10422 },
	{ -990142, 10401 }, { -990121, 10380 }, { -990100, 10359 }, { -990080, 10339 },
	{ -990059, 10318 }, { -990038, 10297 }, { -990017, 10276 }, { -989996, 10254 },
	{ -989975, 10233 }, { -989954, 10212 }, { -989933, 10191 }, { -989913, 10171 },
	{ -989892, 10150 }, { -989871, 10129 }, { -989850, 10108 }, { -989829, 10087 },
	{ -989808, 10066 }, { -989787, 10044 }, { -989766, 10023 }, { -989746, 10003 },
	{ -989725, 9982 }, { -989704, 9961 }, { -989683, 9940 }, { -989662, 9919 },
	{ -989641, 9898 }, { -989620, 9877 }, { -989599, 9856 }, { -989579, 9836 },
	{ -989558, 9814 }, { -989537, 9793 }, { -989516, 9772 }, { -989495, 9751 },
	{ -989474, 9730 }, { -989453, 9709 }, { -989432, 9688 }, { -989412, 9668 },
	{ -989391, 9647 }, { -989370, 9626 }, { -989349, 9604 }, { -989328, 9583 },
	{ -989307, 9562 }, { -989286, 9541 }, { -989266, 9521 }, { -989245, 9500 },
	{ -989224, 9479 }, { -989203, 9458 }, { -989182, 9437 }, { -989161, 9416 },
	{ -989140, 9394 }, { -989119, 9373 }, { -989099, 9353 }, { -989078, 9332 },
	{ -989057, 9311 }, { -989036, 9290 }, { -989015, 9269 }, { -988994, 9248 },
	{ -988973, 9227 }, { -988952, 9206 }, { -988932, 9185 }, { -988911, 9164 },
	{ -988890, 9143 }, { -988869, 9122 }, { -988848, 9101 }, { -988827, 9080 },
	{ -988806, 9059 }, { -988785, 9038 }, { -988765, 9018 }, { -988744, 8997 },
	{ -988723, 8975 }, { -988702, 8954 }, { -988681, 8933 }, { -988660, 8912 },
	{ -988639, 8891 }, { -988618, 8870 }, { -988598, 8850 }, { -988577, 8829 },
	{ -988556, 8808 }, { -988535, 8787 }, { -988514, 8766 }, { -988493, 8744 },
	{ -988472, 8723 }, { -988451, 8702 }, { -988431, 8682 }, { -988410, 8661 },
	{ -988389, 8640 }, { -988368, 8619 }, { -988347, 8598 }, { -988326, 8577 },
	{ -988305, 8556 }, { -988284, 8534 }, { -988264, 8514 }, { -988243, 8493 },
	{ -988222, 8472 }, { -988201, 8451 }, { -988180, 8430 }, { -988159, 8409 },
	{ -988138, 8388 }, { -988117, 8367 }, { -988097, 8347 }, { -988076, 8325 },
	{ -988055, 8304 }, { -988034, 8283 }, { -988013, 8262 }, { -987992, 8241 },
	{ -987971, 8220 }, { -987950, 8199 }, { -987930, 8179 }, { -987909, 8158 },
	{ -987888, 8137 }, { -987867, 8115 }, { -987846, 8094 }, { -987825, 8073 },
	{ -987804, 8052 }, { -987783, 8031 }, { -987763, 8011 }, { -987742, 7990 },
	{ -987721, 7969 }, { -987700, 7948 }, { -987679, 7927 }, { -987658, 7905 },
	{ -987637, 7884 }, { -987616, 7863 }, { -987596, 7843 }, { -987575, 7822 },
	{ -987554, 7801 }, { -987533, 7780 }, { -987512, 7759 }, { -987491, 7738 },
	{ -987470, 7717 }, { -987450, 7697 }, { -987429, 7675 }, { -987408, 7654 },
	{ -987387, 7633 }, { -987366, 7612 }, { -987345, 7591 }, { -987324, 7570 },
	{ -987303, 7549 }, { -987283, 7529 }, { -987262, 7508 }, { -987241, 7487 },
	{ -987220, 7465 }, { -987199, 7444 }, { -987178, 7423 }, { -987157, 7402 },
	{ -987136, 7381 }, { -987116, 7361 }, { -987095, 7340 }, { -987074, 7319 },
	{ -987053, 7298 }, { -987032, 7277 }, { -987011, 7255 }, { -986990, 7234 },
	{ -986969, 7213 }, { -986949, 7193 }, { -986928, 7172 }, { -986907, 7151 },
	{ -986886, 7130 }, { -986865, 7109 }, { -986844, 7088 }, { -986823, 7067 },
	{ -986802, 7045 }, { -986782, 7025 }, { -986761, 7004 }, { -986740, 6983 },
	{ -986719, 6962 }, { -986698, 6941 }, { -986677, 6920 }, { -986656, 6899 },
	{ -986635, 6878 }, { -986615, 6858 }, { -986594, 6837 }, { -986573, 6815 },
	{ -986552, 6794 }, { -986531, 6773 }, { -986510, 6752 }, { -986489, 6731 },
	{ -986468, 6710 }, { -986448, 6690 }, { -986427, 6669 }, { -986406, 6648 },
	{ -986385, 6627 }, { -986364, 6605 }, { -986343, 6584 }, { -986322, 6563 },
	{ -986301, 6542 }, { -986281, 6522 }, { -986260, 6501 }, { -986239, 6480 },
	{ -986218, 6459 }, { -986197, 6438 }, { -986176, 6417 }, { -986155, 6395 },
	{ -986134, 6374 }, { -986114, 6354 }, { -986093, 6333 }, { -986072, 6312 },
	{ -986051, 6291 }, { -986030, 6270 }, { -986009, 6249 }, { -985988, 6228 },
	{ -985967, 6207 }, { -985947, 6186 }, { -985926, 6165 }, { -985905, 6144 },
	{ -985884, 6123 }, { -985863, 6102 }, { -985842, 6081 }, { -985821, 6060 },
	{ -985800, 6039 }, { -985780, 6019 }, { -985759, 5998 }, { -985738, 5976 },
	{ -985717, 5955 }, { -985696, 5934 }, { -985675, 5913 }, { -985654, 5892 },
	{ -985634, 5872 }, { -985613, 5851 }, { -985592, 5830 }, { -985571, 5809 },
	{ -985550, 5788 }, { -985529, 5767 }, { -985508, 5745 }, { -985487, 5724 },
	{ -985467, 5704 }, { -985446, 5683 }, { -985425, 5662 }, { -985404, 5641 },
	{ -985383, 5620 }, { -985362, 5599 }, { -985341, 5578 }, { -985320, 5557 },
	{ -985300, 5536 }, { -985279, 5515 }, { -985258, 5494 }, { -985237, 5473 },
	{ -985216, 5452 }, { -985195, 5431 }, { -985174, 5410 }, { -985153, 5389 },
	{ -985133, 5369 }, { -985112, 5348 }, { -985091, 5326 }, { -985070, 5305 },
	{ -985049, 5284 }, { -985028, 5263 }, { -985007, 5242 }, { -984986, 5221 },
	{ -984966, 5201 }, { -984945, 5180 }, { -984924, 5159 }, { -984903, 5138 },
	{ -984882, 5116 }, { -984861, 5095 }, { -984840, 5074 }, { -984819, 5053 },
	{ -984799, 5033 }, { -984778, 5012 }, { -984757, 4991 }, { -984736, 4970 },
	{ -984715, 4949 }, { -984694, 4928 }, { -984673, 4906 }, { -984652, 4885 },
	{ -984632, 4865 }, { -984611, 4844 }, { -984590, 4823 }, { -984569, 4802 },
	{ -984548, 4781 }, { -984527, 4760 }, { -984506, 4739 }, { -984485, 4718 },
	{ -984465, 4698 }, { -984444, 4676 }, { -984423, 4655 }, { -984402, 4634 },
	{ -984381, 4613 }, { -984360, 4592 }, { -984339, 4571 }, { -984318, 4550 },
	{ -984298, 4530 }, { -984277, 4509 }, { -984256, 4488 }, { -984235, 4466 },
	{ -984214, 4445 }, { -984193, 4424 }, { -984172, 4403 }, { -984151, 4382 },
	{ -984131, 4362 }, { -984110, 4341 }, { -984089, 4320 }, { -984068, 4299 },
	{ -984047, 4278 }, { -984026, 4256 }, { -984005, 4235 }, { -983984, 4214 },
	{ -983964, 4194 }, { -983943, 4173 }, { -983922, 4152 }, { -983901, 4131 },
	{ -983880, 4110 }, { -983859, 4089 }, { -983838, 4068 }, { -983818, 4047 },
	{ -983797, 4026 }, { -983776, 4005 }, { -983755, 3984 }, { -983734, 3963 },
	{ -983713, 3942 }, { -983692, 3921 }, { -983671, 3900 }, { -983651, 3880 },
	{ -983630, 3859 }, { -983609, 3837 }, { -983588, 3816 }, { -983567, 3795 },
	{ -983546, 3774 }, { -983525, 3753 }, { -983504, 3732 }, { -983484, 3712 },
	{ -983463, 3691 }, { -983442, 3670 }, { -983421, 3649 }, { -983400, 3628 },
	{ -983379, 3606 }, { -983358, 3585 }, { -983337, 3564 }, { -983317, 3544 },
	{ -983296, 3523 }, { -983275, 3502 }, { -983254, 3481 }, { -983233, 3460 },
	{ -983212, 3439 }, { -983191, 3418 }, { -983170, 3396 }, { -983150, 3376 },
	{ -983129, 3355 }, { -983108, 3334 }, { -983087, 3313 }, { -983066, 3292 },
	{ -983045, 3271 }, { -983024, 3250 }, { -983003, 3229 }, { -982983, 3209 },
	{ -982962, 3187 }, { -982941, 3166 }, { -982920, 3145 }, { -982899, 3124 },
	{ -982878, 3103 }, { -982857, 3082 }, { -982836, 3061 }, { -982816, 3041 },
	{ -982795, 3020 }, { -982774, 2999 }, { -982753, 2977 }, { -982732, 2956 },
	{ -982711, 2935 }, { -982690, 2914 }, { -982669, 2893 }, { -982649, 2873 },
	{ -982628, 2852 }, { -982607, 2831 }, { -982586, 2810 }, { -982565, 2789 },
	{ -982544, 2767 }, { -982523, 2746 }, { -982502, 2725 }, { -982482, 2705 },
	{ -982461, 2684 }, { -982440, 2663 }, { -982419, 2642 }, { -982398, 2621 },
	{ -982377, 2600 }, { -982356, 2579 }, { -982335, 2558 }, { -982315, 2537 },
	{ -982294, 2516 }, { -982273, 2495 }, { -982252, 2474 }, { -982231, 2453 },
	{ -982210, 2432 }, { -982189, 2411 }, { -982168, 2390 }, { -982148, 2370 },
	{ -982127, 2349 }, { -982106, 2327 }, { -982085, 2306 }, { -982064, 2285 },
	{ -982043, 2264 }, { -982022, 2243 }, { -982002, 2223 }, { -981981, 2202 },
	{ -981960, 2181 }, { -981939, 2160 }, { -981918, 2139 }, { -981897, 2117 },
	{ -981876, 2096 }, { -981855, 2075 }, { -981835, 2055 }, { -981814, 2034 },
	{ -981793, 2013 }, { -981772, 1992 }, { -981751, 1971 }, { -981730, 1950 },
	{ -981709, 1929 }, { -981688, 1907 }, { -981668, 1887 }, { -981647, 1866 },
	{ -981626, 1845 }, { -981605, 1824 }, { -981584, 1803 }, { -981563, 1782 },
	{ -981542, 1761 }, { -981521, 1740 }, { -981501, 1720 }, { -981480, 1698 },
	{ -981459, 1677 }, { -981438, 1656 }, { -981417, 1635 }, { -981396, 1614 },
	{ -981375, 1593 }, { -981354, 1572 }, { -981334, 1552 }, { -981313, 1531 },
	{ -981292, 1510 }, { -981271, 1489 }, { -981250, 1467 }, { -981229, 1446 },
	{ -981208, 1425 }, { -981187, 1404 }, { -981167, 1384 }, { -981146, 1363 },
	{ -981125, 1342 }, { -981104, 1321 }, { -981083, 1300 }, { -981062, 1279 },
	{ -981041, 1257 }, { -981020, 1236 }, { -981000, 1216 }, { -980979, 1195 },
	{ -980958, 1174 }, { -980937, 1153 }, { -980916, 1132 }, { -980895, 1111 },
	{ -980874, 1090 }, { -980853, 1069 }, { -980833, 1048 }, { -980812, 1027 },
	{ -980791, 1006 }, { -980770, 985 }, { -980749, 964 }, { -980728, 943 },
	{ -980707, 922 }, { -980686, 901 }, { -980666, 881 }, { -980645, 860 },
	{ -980624, 838 }, { -980603, 817 }, { -980582, 796 }, { -980561, 775 },
	{ -980540, 754 }, { -980519, 733 }, { -980499, 713 }, { -980478, 692 },
	{ -980457, 671 }, { -980436, 650 }, { -980415, 628 }, { -980394, 607 },
	{ -980373, 586 }, { -980353, 566 }, { -980332, 545 }, { -980311, 524 },
	{ -980290, 503 }, { -980269, 482 }, { -980248, 461 }, { -980227, 440 },
	{ -980206, 419 }, { -980186, 398 }, { -980165, 377 }, { -980144, 356 },
	{ -980123, 335 }, { -980102, 314 }, { -980081, 293 }, { -980060, 272 },
	{ -980039, 251 }, { -980019, 231 }, { -979998, 210 }, { -979977, 188 },
	{ -979956, 167 }, { -979935, 146 }, { -979914, 125 }, { -979893, 104 },
	{ -979872, 83 }, { -979852, 63 }, { -979831, 42 }, { -979810, 21 },
	{ -979789, 0 }, { -979768, -21 }, { -979747, -42 }, { -979726, -63 },
	{ -979705, -84 }, { -979685, -104 }, { -979664, -125 }, { -979643, -146 },
	{ -979622, -167 }, { -979601, -188 }, { -979580, -209 }, { -979559, -231 },
	{ -979538, -252 }, { -979518, -272 }, { -979497, -293 }, { -979476, -314 },
	{ -979455, -335 }, { -979434, -356 }, { -979413, -377 }, { -979392, -398 },
	{ -979371, -419 }, { -979351, -439 }, { -979330, -461 }, { -979309, -482 },
	{ -979288, -503 }, { -979267, -524 }, { -979246, -545 }, { -979225, -566 },
	{ -979204, -587 }, { -979184, -607 }, { -979163, -628 }, { -979142, -649 },
	{ -979121, -671 }, { -979100, -692 }, { -979079, -713 }, { -979058, -734 },
	{ -979037, -755 }, { -979017, -775 }, { -978996, -796 }, { -978975, -817 },
	{ -978954, -838 }, { -978933, -859 }, { -978912, -881 }, { -978891, -902 },
	{ -978870, -923 }, { -978850, -943 }, { -978829, -964 }, { -978808, -985 },
	{ -978787, -1006 }, { -978766, -1027 }, { -978745, -1048 }, { -978724, -1069 },
	{ -978703, -1091 }, { -978683, -1111 }, { -978662, -1132 }, { -978641, -1153 },
	{ -978620, -1174 }, { -978599, -1195 }, { -978578, -1216 }, { -978557, -1237 },
	{ -978537, -1257 }, { -978516, -1278 }, { -978495, -1300 }, { -978474, -1321 },
	{ -978453, -1342 }, { -978432, -1363 }, { -978411, -1384 }, { -978390, -1405 },
	{ -978370, -1425 }, { -978349, -1446 }, { -978328, -1467 }, { -978307, -1488 },
	{ -978286, -1509 }, { -978265, -1531 }, { -978244, -1552 }, { -978223, -1573 },
	{ -978203, -1593 }, { -978182, -1614 }, { -978161, -1635 }, { -978140, -1656 },
	{ -978119, -1677 }, { -978098, -1698 }, { -978077, -1719 }, { -978056, -1741 },
	{ -978036, -1761 }, { -978015, -1782 }, { -977994, -1803 }, { -977973, -1824 },
	{ -977952, -1845 }, { -977931, -1866 }, { -977910, -1887 }, { -977889, -1908 },
	{ -977869, -1928 }, { -977848, -1950 }, { -977827, -1971 }, { -977806, -1992 },
	{ -977785, -2013 }, { -977764, -2034 }, { -977743, -2055 }, { -977722, -2076 },
	{ -977702, -2096 }, { -977681, -2117 }, { -977660, -2138 }, { -977639, -2160 },
	{ -977618, -2181 }, { -977597, -2202 }, { -977576, -2223 }, { -977555, -2244 },
	{ -977535, -2264 }, { -977514, -2285 }, { -977493, -2306 }, { -977472, -2327 },
	{ -977451, -2348 }, { -977430, -2370 }, { -977409, -2391 }, { -977388, -2412 },
	{ -977368, -2432 }, { -977347, -2453 }, { -977326, -2474 }, { -977305, -2495 },
	{ -977284, -2516 }, { -977263, -2537 }, { -977242, -2558 }, { -977221, -2579 },
	{ -977201, -2600 }, { -977180, -2621 }, { -977159, -2642 }, { -977138, -2663 },
	{ -977117, -2684 }, { -977096, -2705 }, { -977075, -2726 }, { -977054, -2747 },
	{ -977034, -2767 }, { -977013, -2788 }, { -976992, -2810 }, { -976971, -2831 },
	{ -976950, -2852 }, { -976929, -2873 }, { -976908, -2894 }, { -976887, -2915 },
	{ -976867, -2935 }, { -976846, -2956 }, { -976825, -2977 }, { -976804, -2998 },
	{ -976783, -3020 }, { -976762, -3041 }, { -976741, -3062 }, { -976721, -3082 },
	{ -976700, -3103 }, { -976679, -3124 }, { -976658, -3145 }, { -976637, -3166 },
	{ -976616, -3187 }, { -976595, -3208 }, { -976574, -3230 }, { -976554, -3250 },
	{ -976533, -3271 }, { -976512, -3292 }, { -976491, -3313 }, { -976470, -3334 },
	{ -976449, -3355 }, { -976428, -3376 }, { -976407, -3397 }, { -976387, -3417 },
	{ -976366, -3439 }, { -976345, -3460 }, { -976324, -3481 }, { -976303, -3502 },
	{ -976282, -3523 }, { -976261, -3544 }, { -976240, -3565 }, { -976220, -3585 },
	{ -976199, -3606 }, { -976178, -3627 }, { -976157, -3648 }, { -976136, -3670 },
	{ -976115, -3691 }, { -976094, -3712 }, { -976073, -3733 }, { -976053, -3753 },
	{ -976032, -3774 }, { -976011, -3795 }, { -975990, -3816 }, { -975969, -3837 },
	{ -975948, -3858 }, { -975927, -3880 }, { -975906, -3901 }, { -975886, -3921 },
	{ -975865, -3942 }, { -975844, -3963 }, { -975823, -3984 }, { -975802, -4005 },
	{ -975781, -4026 }, { -975760, -4047 }, { -975739, -4068 }, { -975719, -4089 },
	{ -975698, -4110 }, { -975677, -4131 }, { -975656, -4152 }, { -975635, -4173 },
	{ -975614, -4194 }, { -975593, -4215 }, { -975572, -4236 }, { -975552, -4256 },
	{ -975531, -4277 }, { -975510, -4299 }, { -975489, -4320 }, { -975468, -4341 },
	{ -975447, -4362 }, { -975426, -4383 }, { -975405, -4404 }, { -975385, -4424 },
	{ -975364, -4445 }, { -975343, -4466 }, { -975322, -4487 }, { -975301, -4509 },
	{ -975280, -4530 }, { -975259, -4551 }, { -975238, -4572 }, { -975218, -4592 },
	{ -975197, -4613 }, { -975176, -4634 }, { -975155, -4655 }, { -975134, -4676 },
	{ -975113, -4697 }, { -975092, -4718 }, { -975071, -4740 }, { -975051, -4760 },
	{ -975030, -4781 }, { -975009, -4802 }, { -974988, -4823 }, { -974967, -4844 },
	{ -974946, -4865 }, { -974925, -4886 }, { -974905, -4906 }, { -974884, -4927 },
	{ -974863, -4949 }, { -974842, -4970 }, { -974821, -4991 }, { -974800, -5012 },
	{ -974779, -5033 }, { -974758, -5054 }, { -974738, -5074 }, { -974717, -5095 },
	{ -974696, -5116 }, { -974675, -5137 }, { -974654, -5159 }, { -974633, -5180 },
	{ -974612, -5201 }, { -974591, -5222 }, { -974571, -5242 }, { -974550, -5263 },
	{ -974529, -5284 }, { -974508, -5305 }, { -974487, -5326 }, { -974466, -5347 },
	{ -974445, -5369 }, { -974424, -5390 }, { -974404, -5410 }, { -974383, -5431 },
	{ -974362, -5452 }, { -974341, -5473 }, { -974320, -5494 }, { -974299, -5515 },
	{ -974278, -5536 }, { -974257, -5557 }, { -974237, -5577 }, { -974216, -5599 },
	{ -974195, -5620 }, { -974174, -5641 }, { -974153, -5662 }, { -974132, -5683 },
	{ -974111, -5704 }, { -974090, -5725 }, { -974070, -5745 }, { -974049, -5766 },
	{ -974028, -5787 }, { -974007, -5809 }, { -973986, -5830 }, { -973965, -5851 },
	{ -973944, -5872 }, { -973923, -5893 }, { -973903, -5913 }, { -973882, -5934 },
	{ -973861, -5955 }, { -973840, -5976 }, { -973819, -5997 }, { -973798, -6019 },
	{ -973777, -6040 }, { -973756, -6061 }, { -973736, -6081 }, { -973715, -6102 },
	{ -973694, -6123 }, { -973673, -6144 }, { -973652, -6165 }, { -973631, -6186 },
	{ -973610, -6207 }, { -973589, -6229 }, { -973569, -6249 }, { -973548, -6270 },
	{ -973527, -6291 }, { -973506, -6312 }, { -973485, -6333 }, { -973464, -6354 },
	{ -973443, -6375 }, { -973422, -6396 }, { -973402, -6416 }, { -973381, -6438 },
	{ -973360, -6459 }, { -973339, -6480 }, { -973318, -6501 }, { -973297, -6522 },
	{ -973276, -6543 }, { -973255, -6564 }, { -973235, -6584 }, { -973214, -6605 },
	{ -973193, -6626 }, { -973172, -6647 }, { -973151, -6669 }, { -973130, -6690 },
	{ -973109, -6711 }, { -973089, -6731 }, { -973068, -6752 }, { -973047, -6773 },
	{ -973026, -6794 }, { -973005, -6815 }, { -972984, -6836 }, { -972963, -6857 },
	{ -972942, -6879 }, { -972922, -6899 }, { -972901, -6920 }, { -972880, -6941 },
	{ -972859, -6962 }, { -972838, -6983 }, { -972817, -7004 }, { -972796, -7025 },
	{ -972775, -7046 }, { -972755, -7066 }, { -972734, -7088 }, { -972713, -7109 },
	{ -972692, -7130 }, { -972671, -7151 }, { -972650, -7172 }, { -972629, -7193 },
	{ -972608, -7214 }, { -972588, -7234 }, { -972567, -7255 }, { -972546, -7276 },
	{ -972525, -7298 }, { -972504, -7319 }, { -972483, -7340 }, { -972462, -7361 },
	{ -972441, -7382 }, { -972421, -7402 }, { -972400, -7423 }, { -972379, -7444 },
	{ -972358, -7465 }, { -972337, -7486 }, { -972316, -7508 }, { -972295, -7529 },
	{ -972274, -7550 }, { -972254, -7570 }, { -972233, -7591 }, { -972212, -7612 },
	{ -972191, -7633 }, { -972170, -7654 }, { -972149, -7675 }, { -972128, -7696 },
	{ -972107, -7717 }, { -972087, -7738 }, { -972066, -7759 }, { -972045, -7780 },
	{ -972024, -7801 }, { -972003, -7822 }, { -971982, -7843 }, { -971961, -7864 },
	{ -971940, -7885 }, { -971920, -7905 }, { -971899, -7926 }, { -971878, -7948 },
	{ -971857, -7969 }, { -971836, -7990 }, { -971815, -8011 }, { -971794, -8032 },
	{ -971773, -8053 }, { -971753, -8073 }, { -971732, -8094 }, { -971711, -8115 },
	{ -971690, -8136 }, { -971669, -8158 }, { -971648, -8179 }, { -971627, -8200 },
	{ -971606, -8221 }, { -971586, -8241 }, { -971565, -8262 }, { -971544, -8283 },
	{ -971523, -8304 }, { -971502, -8325 }, { -971481, -8346 }, { -971460, -8368 },
	{ -971439, -8389 }, { -971419, -8409 }, { -971398, -8430 }, { -971377, -8451 },
	{ -971356, -8472 }, { -971335, -8493 }, { -971314, -8514 }, { -971293, -8535 },
	{ -971273, -8555 }, { -971252, -8577 }, { -971231, -8598 }, { -971210, -8619 },
	{ -971189, -8640 }, { -971168, -8661 }, { -971147, -8682 }, { -971126, -8703 },
	{ -971106, -8723 }, { -971085, -8744 }, { -971064, -8765 }, { -971043, -8786 },
	{ -971022, -8808 }, { -971001, -8829 }, { -970980, -8850 }, { -970959, -8871 },
	{ -970939, -8891 }, { -970918, -8912 }, { -970897, -8933 }, { -970876, -8954 },
	{ -970855, -8975 }, { -970834, -8996 }, { -970813, -9018 }, { -970792, -9039 },
	{ -970772, -9059 }, { -970751, -9080 }, { -970730, -9101 }, { -970709, -9122 },
	{ -970688, -9143 }, { -970667, -9164 }, { -970646, -9185 }, { -970625, -9206 },
	{ -970605, -9227 }, { -970584, -9248 }, { -970563, -9269 }, { -970542, -9290 },
	{ -970521, -9311 }, { -970500, -9332 }, { -970479, -9353 }, { -970458, -9374 },
	{ -970438, -9394 }, { -970417, -9415 }, { -970396, -9437 }, { -970375, -9458 },
	{ -970354, -9479 }, { -970333, -9500 }, { -970312, -9521 }, { -970291, -9542 },
	{ -970271, -9562 }, { -970250, -9583 }, { -970229, -9604 }, { -970208, -9625 },
	{ -970187, -9647 }, { -970166, -9668 }, { -970145, -9689 }, { -970124, -9710 },
	{ -970104, -9730 }, { -970083, -9751 }, { -970062, -9772 }, { -970041, -9793 },
	{ -970020, -9814 }, { -969999, -9835 }, { -969978, -9856 }, { -969957, -9878 },
	{ -969937, -9898 }, { -969916, -9919 }, { -969895, -9940 }, { -969874, -9961 },
	{ -969853, -9982 }, { -969832, -10003 }, { -969811, -10024 }, { -969790, -10045 },
	{ -969770, -10065 }, { -969749, -10087 }, { -969728, -10108 }, { -969707, -10129 },
	{ -969686, -10150 }, { -969665, -10171 }, { -969644, -10192 }, { -969623, -10213 },
	{ -969603, -10233 }, { -969582, -10254 }, { -969561, -10275 }, { -969540, -10297 },
	{ -969519, -10318 }, { -969498, -10339 }, { -969477, -10360 }, { -969457, -10380 },
	{ -969436, -10401 }, { -969415, -10422 }, { -969394, -10443 }, { -969373, -10464 },
	{ -969352, -10485 }, { -969331, -10507 }, { -969310, -10528 }, { -969290, -10548 },
	{ -969269, -10569 }, { -969248, -10590 }, { -969227, -10611 }, { -969206, -10632 },
	{ -969185, -10653 }, { -969164, -10674 }, { -969143, -10695 }, { -969123, -10716 },
	{ -969102, -10737 }, { -969081, -10758 }, { -969060, -10779 }, { -969039, -10800 },
	{ -969018, -10821 }, { -968997, -10842 }, { -968976, -10863 }, { -968956, -10883 },
	{ -968935, -10904 }, { -968914, -10925 }, { -968893, -10947 }, { -968872, -10968 },
	{ -968851, -10989 }, { -968830, -11010 }, { -968809, -11031 }, { -968789, -11051 },
	{ -968768, -11072 }, { -968747, -11093 }, { -968726, -11114 }, { -968705, -11135 },
	{ -968684, -11157 }, { -968663, -11178 }, { -968642, -11199 }, { -968622, -11219 },
	{ -968601, -11240 }, { -968580, -11261 }, { -968559, -11282 }, { -968538, -11303 },
	{ -968517, -11324 }, { -968496, -11345 }, { -968475, -11367 }, { -968455, -11387 },
	{ -968434, -11408 }, { -968413, -11429 }, { -968392, -11450 }, { -968371, -11471 },
	{ -968350, -11492 }, { -968329, -11513 }, { -968308, -11534 }, { -968288, -11554 },
	{ -968267, -11576 }, { -968246, -11597 }, { -968225, -11618 }, { -968204, -11639 },
	{ -968183, -11660 }, { -968162, -11681 }, { -968141, -11702 }, { -968121, -11722 },
	{ -968100, -11743 }, { -968079, -11764 }, { -968058, -11786 }, { -968037, -11807 },
	{ -968016, -11828 }, { -967995, -11849 }, { -967974, -11870 }, { -967954, -11890 },
	{ -967933, -11911 }, { -967912, -11932 }, { -967891, -11953 }, { -967870, -11974 },
	{ -967849, -11995 }, { -967828, -12017 }, { -967808, -12037 }, { -967787, -12058 },
	{ -967766, -12079 }, { -967745, -12100 }, { -967724, -12121 }, { -967703, -12142 },
	{ -967682, -12163 }, { -967661, -12184 }, { -967641, -12204 }, { -967620, -12226 },
	{ -967599, -12247 }, { -967578, -12268 }, { -967557, -12289 }, { -967536, -12310 },
	{ -967515, -12331 }, { -967494, -12352 }, { -967474, -12372 }, { -967453, -12393 },
	{ -967432, -12414 }, { -967411, -12436 }, { -967390, -12457 }, { -967369, -12478 },
	{ -967348, -12499 }, { -967327, -12520 }, { -967307, -12540 }, { -967286, -12561 },
	{ -967265, -12582 }, { -967244, -12603 }, { -967223, -12624 }, { -967202, -12646 },
	{ -967181, -12667 }, { -967160, -12688 }, { -967140, -12708 }, { -967119, -12729 },
	{ -967098, -12750 }, { -967077, -12771 }, { -967056, -12792 }, { -967035, -12813 },
	{ -967014, -12834 }, { -966993, -12856 }, { -966973, -12876 }, { -966952, -12897 },
	{ -966931, -12918 }, { -966910, -12939 }, { -966889, -12960 }, { -966868, -12981 },
	{ -966847, -13002 }, { -966826, -13023 }, { -966806, -13043 }, { -966785, -13064 },
	{ -966764, -13086 }, { -966743, -13107 }, { -966722, -13128 }, { -966701, -13149 },
	{ -966680, -13170 }, { -966659, -13191 }, { -966639, -13211 }, { -966618, -13232 },
	{ -966597, -13253 }, { -966576, -13274 }, { -966555, -13296 }, { -966534, -13317 },
	{ -966513, -13338 }, { -966492, -13359 }, { -966472, -13379 }, { -966451, -13400 },
	{ -966430, -13421 }, { -966409, -13442 }, { -966388, -13463 }, { -966367, -13484 },
	{ -966346, -13506 }, { -966325, -13527 }, { -966305, -13547 }, { -966284, -13568 },
	{ -966263, -13589 }, { -966242, -13610 }, { -966221, -13631 }, { -966200, -13652 },
	{ -966179, -13673 }, { -966158, -13694 }, { -966138, -13715 }, { -966117, -13736 },
	{ -966096, -13757 }, { -966075, -13778 }, { -966054, -13799 }, { -966033, -13820 },
	{ -966012, -13841 }, { -965992, -13861 }, { -965971, -13882 }, { -965950, -13903 },
	{ -965929, -13924 }, { -965908, -13946 }, { -965887, -13967 }, { -965866, -13988 },
	{ -965845, -14009 }, { -965825, -14029 }, { -965804, -14050 }, { -965783, -14071 },
	{ -965762, -14092 }, { -965741, -14113 }, { -965720, -14134 }, { -965699, -14156 },
	{ -965678, -14177 }, { -965658, -14197 }, { -965637, -14218 }, { -965616, -14239 },
	{ -965595, -14260 }, { -965574, -14281 }, { -965553, -14302 }, { -965532, -14323 },
	{ -965511, -14344 }, { -965491, -14365 }, { -965470, -14386 }, { -965449, -14407 },
	{ -965428, -14428 }, { -965407, -14449 }, { -965386, -14470 }, { -965365, -14491 },
	{ -965344, -14512 }, { -965324, -14532 }, { -965303, -14553 }, { -965282, -14575 },
	{ -965261, -14596 }, { -965240, -14617 }, { -965219, -14638 }, { -965198, -14659 },
	{ -965177, -14680 }, { -965157, -14700 }, { -965136, -14721 }, { -965115, -14742 },
	{ -965094, -14763 }, { -965073, -14785 }, { -965052, -14806 }, { -965031, -14827 },
	{ -965010, -14848 }, { -964990, -14868 }, { -964969, -14889 }, { -964948, -14910 },
	{ -964927, -14931 }, { -964906, -14952 }, { -964885, -14973 }, { -964864, -14994 },
	{ -964843, -15016 }, { -964823, -15036 }, { -964802, -15057 }, { -964781, -15078 },
	{ -964760, -15099 }, { -964739, -15120 }, { -964718, -15141 }, { -964697, -15162 },
	{ -964676, -15183 }, { -964656, -15203 }, { -964635, -15225 }, { -964614, -15246 },
	{ -964593, -15267 }, { -964572, -15288 }, { -964551, -15309 }, { -964530, -15330 },
	{ -964509, -15351 }, { -964489, -15371 }, { -964468, -15392 }, { -964447, -15413 },
	{ -964426, -15435 }, { -964405, -15456 }, { -964384, -15477 }, { -964363, -15498 },
	{ -964342, -15519 }, { -964322, -15539 }, { -964301, -15560 }, { -964280, -15581 },
	{ -964259, -15602 }, { -964238, -15623 }, { -964217, -15645 }, { -964196, -15666 },
	{ -964176, -15686 }, { -964155, -15707 }, { -964134, -15728 }, { -964113, -15749 },
	{ -964092, -15770 }, { -964071, -15791 }, { -964050, -15812 }, { -964029, -15833 },
	{ -964009, -15854 }, { -963988, -15875 }, { -963967, -15896 }, { -963946, -15917 },
	{ -963925, -15938 }, { -963904, -15959 }, { -963883, -15980 }, { -963862, -16001 },
	{ -963842, -16021 }, { -963821, -16042 }, { -963800, -16063 }, { -963779, -16085 },
	{ -963758, -16106 }, { -963737, -16127 }, { -963716, -16148 }, { -963695, -16169 },
	{ -963675, -16189 }, { -963654, -16210 }, { -963633, -16231 }, { -963612, -16252 },
	{ -963591, -16273 }, { -963570, -16295 }, { -963549, -16316 }, { -963528, -16337 },
	{ -963508, -16357 }, { -963487, -16378 }, { -963466, -16399 }, { -963445, -16420 },
	{ -963424, -16441 }, { -963403, -16462 }, { -963382, -16483 }, { -963361, -16505 },
	{ -963341, -16525 }, { -963320, -16546 }, { -963299, -16567 }, { -963278, -16588 },
	{ -963257, -16609 }, { -963236, -16630 }, { -963215, -16651 }, { -963194, -16672 },
	{ -963174, -16692 }, { -963153, -16714 }, { -963132, -16735 }, { -963111, -16756 },
	{ -963090, -16777 }, { -963069, -16798 }, { -963048, -16819 }, { -963027, -16840 },
	{ -963007, -16860 }, { -962986, -16881 }, { -962965, -16902 }, { -962944, -16924 },
	{ -962923, -16945 }, { -962902, -16966 }, { -962881, -16987 }, { -962860, -17008 },
	{ -962840, -17028 }, { -962819, -17049 }, { -962798, -17070 }, { -962777, -17091 },
	{ -962756, -17112 }, { -962735, -17133 }, { -962714, -17155 }, { -962693, -17176 },
	{ -962673, -17196 }, { -962652, -17217 }, { -962631, -17238 }, { -962610, -17259 },
	{ -962589, -17280 }, { -962568, -17301 }, { -962547, -17322 }, { -962526, -17343 },
	{ -962506, -17364 }, { -962485, -17385 }, { -962464, -17406 }, { -962443, -17427 },
	{ -962422, -17448 }, { -962401, -17469 }, { -962380, -17490 }, { -962360, -17510 },
	{ -962339, -17531 }, { -962318, -17552 }, { -962297, -17574 }, { -962276, -17595 },
	{ -962255, -17616 }, { -962234, -17637 }, { -962213, -17658 }, { -962193, -17678 },
	{ -962172, -17699 }, { -962151, -17720 }, { -962130, -17741 }, { -962109, -17762 },
	{ -962088, -17784 }, { -962067, -17805 }, { -962046, -17826 }, { -962026, -17846 },
	{ -962005, -17867 }, { -961984, -17888 }, { -961963, -17909 }, { -961942, -17930 },
	{ -961921, -17951 }, { -961900, -17972 }, { -961879, -17994 }, { -961859, -18014 },
	{ -961838, -18035 }, { -961817, -18056 }, { -961796, -18077 }, { -961775, -18098 },
	{ -961754, -18119 }, { -961733, -18140 }, { -961712, -18161 }, { -961692, -18181 },
	{ -961671, -18202 }, { -961650, -18224 }, { -961629, -18245 }, { -961608, -18266 },
	{ -961587, -18287 }, { -961566, -18308 }, { -961545, -18329 }, { -961525, -18349 },
	{ -961504, -18370 }, { -961483, -18391 }, { -961462, -18412 }, { -961441, -18434 },
	{ -961420, -18455 }, { -961399, -18476 }, { -961378, -18497 }, { -961358, -18517 },
	{ -961337, -18538 }, { -961316, -18559 }, { -961295, -18580 }, { -961274, -18601 },
	{ -961253, -18622 }, { -961232, -18644 }, { -961211, -18665 }, { -961191, -18685 },
	{ -961170, -18706 }, { -961149, -18727 }, { -961128, -18748 }, { -961107, -18769 },
	{ -961086, -18790 }, { -961065, -18811 }, { -961044, -18832 }, { -961024, -18853 },
	{ -961003, -18874 }, { -960982, -18895 }, { -960961, -18916 }, { -960940, -18937 },
	{ -960919, -18958 }, { -960898, -18979 }, { -960877, -19000 }, { -960857, -19020 },
	{ -960836, -19041 }, { -960815, -19063 }, { -960794, -19084 }, { -960773, -19105 },
	{ -960752, -19126 }, { -960731, -19147 }, { -960710, -19168 }, { -960690, -19188 },
	{ -960669, -19209 }, { -960648, -19230 }, { -960627, -19251 }, { -960606, -19272 },
	{ -960585, -19294 }, { -960564, -19315 }, { -960544, -19335 }, { -960523, -19356 },
	{ -960502, -19377 }, { -960481, -19398 }, { -960460, -19419 }, { -960439, -19440 },
	{ -960418, -19461 }, { -960397, -19482 }, { -960377, -19503 }, { -960356, -19524 },
	{ -960335, -19545 }, { -960314, -19566 }, { -960293, -19587 }, { -960272, -19608 },
	{ -960251, -19629 }, { -960230, -19650 }, { -960210, -19670 }, { -960189, -19691 },
	{ -960168, -19713 }, { -960147, -19734 }, { -960126, -19755 }, { -960105, -19776 },
	{ -960084, -19797 }, { -960063, -19818 }, { -960043, -19838 }, { -960022, -19859 },
	{ -960001, -19880 }, { -959980, -19901 }, { -959959, -19923 }, { -959938, -19944 },
	{ -959917, -19965 }, { -959896, -19986 }, { -959876, -20006 }, { -959855, -20027 },
	{ -959834, -20048 }, { -959813, -20069 }, { -959792, -20090 }, { -959771, -20111 },
	{ -959750, -20133 }, { -959729, -20154 }, { -959709, -20174 }, { -959688, -20195 },
	{ -959667, -20216 }, { -959646, -20237 }, { -959625, -20258 }, { -959604, -20279 },
	{ -959583, -20300 }, { -959562, -20321 }, { -959542, -20341 }, { -959521, -20363 },
	{ -959500, -20384 }, { -959479, -20405 }, { -959458, -20426 }, { -959437, -20447 },
	{ -959416, -20468 }, { -959395, -20489 }, { -959375, -20509 }, { -959354, -20530 },
	{ -959333, -20551 }, { -959312, -20573 }, { -959291, -20594 }, { -959270, -20615 },
	{ -959249, -20636 }, { -959228, -20657 }, { -959208, -20677 }, { -959187, -20698 },
	{ -959166, -20719 }, { -959145, -20740 }, { -959124, -20761 }, { -959103, -20783 },
	{ -959082, -20804 }, { -959061, -20825 }, { -959041, -20845 }, { -959020, -20866 },
	{ -958999, -20887 }, { -958978, -20908 }, { -958957, -20929 }, { -958936, -20950 },
	{ -958915, -20971 },
};

int32_t optic_ll_pll_read_dsm ( struct optic_control *p_ctrl )
{
	static int32_t dsm_avg;
	static int32_t dsm_sample[OPTIC_PLL_DSM_SAMPLES];
	static int32_t dsm_count;
	enum optic_errorcode err;
	int32_t avg, dsm, i, c, word;

	if (dsm_count < OPTIC_PLL_DSM_SAMPLES) {
		c = dsm_count;
		dsm = (int32_t) pma_r32 ( gpon_rx_slice_pdi_cdr3dsmread );
		dsm_count = c + 1;
		dsm_sample[c] = dsm;
		if (c + 1 != OPTIC_PLL_DSM_SAMPLES)
			return 0;

		avg = dsm_avg;
		for (i = 0; i < OPTIC_PLL_DSM_SAMPLES; i++)
			avg += dsm_sample[i];
		dsm_avg = avg;
		avg = optic_div_round_i32 ( avg, OPTIC_PLL_DSM_SAMPLES, &err );
		dsm_avg = avg;
		if (err != OPTIC_STATUS_OK)
			return err;
	} else {
		avg = dsm_avg;
	}

	dsm = (int32_t) pma_r32 ( gpon_rx_slice_pdi_cdr3dsmread );
	if (dsm >= 0x800000)
		dsm = (int32_t) ((uint32_t) dsm + 0xff000000u);
	avg = ((int32_t) ((((uint32_t) avg << 2) + (uint32_t) dsm) << 1)) / 10;
	dsm_avg = avg;

	if ((uint32_t) (avg - OPTIC_PLL_DSM_KEY_MIN) >= (uint32_t) OPTIC_PLL_DSM_KEY_SPAN)
		return 1;

	for (i = OPTIC_PLL_DSM_POINTS - 2; ; ) {
		if (avg >= optic_pll_dsm_table[i].dsm) {
			if ((avg - optic_pll_dsm_table[i + 1].dsm) >=
			    (optic_pll_dsm_table[i].dsm - avg))
				i = i + 1;
			break;
		}
		if (--i == -1) {
			i = 0;
			break;
		}
	}

	word = optic_pll_dsm_table[i].word;
	if (word < 0)
		word += 0x00ffffff;
	p_ctrl->sgmii_clk_set ( &word );

	return 0;
}

/*! @} */
/*! @} */
