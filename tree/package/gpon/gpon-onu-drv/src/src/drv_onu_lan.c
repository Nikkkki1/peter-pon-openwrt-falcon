/******************************************************************************

                              Copyright (c) 2011
                           Lantiq Deutschland GmbH

For licensing information, see the file 'LICENSE' in the root folder of
this software module.

******************************************************************************/
/**
   \file drv_onu_lan.c
   This is the GPON Ethernet interface module program file, used for Lantiq's
   FALCON GPON Modem driver.
*/

#include "ifxos_time.h"

#include "drv_onu_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_us_pause.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_tmu.h"
#include "drv_onu_ll_gpearb.h"
#include "drv_onu_register.h"
#include "drv_onu_timer.h"
#include <linux/jiffies.h>

/** If defined the standard PHY loop is used, otherwise a Lantiq special GPHY 
 loop is used. */
#define STD_PHY_NE_LOOP

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_LAN_INTERNAL
   @{
*/

typedef enum onu_errorcode (*lan_mode_set_t) (	struct onu_control *const ctrl,
						const struct lan_port_cfg *in);

extern onu_lock_t gpe_cfg_lock;

STATIC int8_t lan_xmii_idx[ONU_GPE_MAX_ETH_UNI];

STATIC enum onu_errorcode lan_loop_ctrl(struct onu_control *ctrl,
					const bool restart_aneg,
					const struct lan_loop_cfg *param);
STATIC enum onu_errorcode lan_port_loops_clear(struct onu_control *ctrl,
					       const uint8_t idx);
STATIC enum onu_errorcode lan_port_worker_tail(struct onu_control *ctrl, const uint8_t port, const bool enable);

static enum onu_errorcode (*lan_pwr_down_fct[ONU_GPE_MAX_ETH_UNI])(struct onu_control *ctrl, const int8_t phy_addr,
								   const bool enable);
static int (*lan_hw_enable_fct[ONU_GPE_MAX_ETH_UNI])(struct onu_control *ctrl, const uint8_t port, const bool enable);
static enum onu_errorcode (*lan_link_change_fct[ONU_GPE_MAX_ETH_UNI])(struct onu_control *ctrl, const uint8_t port,
								      const struct lan_link_status *st);
STATIC int lan_port_en(struct onu_control *ctrl, const uint8_t port_num, const bool enable);
STATIC enum onu_errorcode lan_phy_poll(struct onu_control *ctrl, const uint8_t port);
STATIC enum onu_errorcode phy_is_lantiq(struct onu_control *ctrl, const int8_t phy_addr);

STATIC enum onu_errorcode lan_phy_loop_enable_set(struct onu_control *ctrl,
		const int8_t phy_addr, const bool fe, const bool ne);
STATIC enum onu_errorcode lan_phy_mode_control_set(struct onu_control *ctrl,
						   const int8_t phy_addr,
						   const enum lan_mode_speed
						   speed,
						   const enum lan_mode_duplex
						   duplex);
STATIC enum onu_errorcode lan_phy_fw_ver_get(struct onu_control *ctrl,
					     const int8_t phy_addr,
					     struct gphy_fw_version *fw_ver);
STATIC enum onu_errorcode lan_phy_wol_cfg_apply(struct onu_control *ctrl,
						const uint8_t port_num);
STATIC enum onu_errorcode lan_phy_init(struct onu_control *ctrl, const uint8_t port, const int8_t mdio);

STATIC enum onu_errorcode lan_phy_capability_cfg_apply(struct onu_control *ctrl,
						       int8_t phy_addr,
						       const struct
						       lan_port_capability_cfg
						       *param)
{
	enum onu_errorcode ret;
	uint32_t an_adv = 0;
	uint32_t gctrl = 0;
	uint32_t eee_set = 0;
	uint32_t eee_clear = 0;

	/* advertise pause */
	if (param->asym_pause)
		an_adv |= MDIO_PHY_AN_ADV_PS_ASYM;
	if (param->sym_pause)
		an_adv |= MDIO_PHY_AN_ADV_PS_SYM;

	/* advertise mode */
	if (param->mbit_10) {
		if (param->half_duplex)
			an_adv |= MDIO_PHY_AN_ADV_XBT_HDX;
		if (param->full_duplex)
			an_adv |= MDIO_PHY_AN_ADV_XBT_FDX;
	}

	if (param->mbit_100) {
		if (param->half_duplex)
			an_adv |= MDIO_PHY_AN_ADV_DBT_HDX;
		if (param->full_duplex)
			an_adv |= MDIO_PHY_AN_ADV_DBT_FDX;
	}

	ret = lan_mdio_access(ctrl,
			      phy_addr,
			      MDIO_PHY_AN_ADV,
			      MDIO_PHY_AN_ADV_TAF_MASK,
			      an_adv,
			      NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) AN_ADV set failed, %d!",
			      phy_addr, ret);
		return ret;
	}

	if (param->mbit_1000) {
		if (param->half_duplex)
			gctrl |= MDIO_PHY_MODE_GCTRL_MBTHD;
		if (param->full_duplex)
			gctrl |= MDIO_PHY_MODE_GCTRL_MBTFD;
	}

	ret = lan_mdio_access(ctrl,
			      phy_addr,
			      MDIO_PHY_MODE_GCTRL,
			      MDIO_PHY_MODE_GCTRL_MBTHD |
			      MDIO_PHY_MODE_GCTRL_MBTFD,
			      gctrl,
			      NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) GCTRL set failed, %d!",
			      phy_addr, ret);
		return ret;
	}

	if (phy_is_lantiq(ctrl, phy_addr) != ONU_STATUS_OK) {
		ONU_DEBUG_WRN("EEE function is not implemented for non-Lantiq PHYs");
		return ONU_STATUS_OK;
	}

	/* advertise eee - not implemented, see GPONSW-768 */
	if (param->eee)
		eee_set = MMD_EEE_AN_ADV_EEE_100BTX |
			MMD_EEE_AN_ADV_EEE_1000BT;
	else
		eee_clear = MMD_EEE_AN_ADV_MASK;

	ret = lan_mmd_access(ctrl,
		   phy_addr,
		   MMD_ANEG_SEL,
		   MMD_EEE_AN_ADV,
		   eee_clear,
		   eee_set,
		   NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) AN_ADV set failed, %d!",
			      phy_addr, ret);
		return ret;
	}

	return ONU_STATUS_OK;
}

int32_t lan_wire751_mdio_get(const uint8_t port);

static int8_t phy_addr_get(struct onu_control *ctrl, const uint8_t uni_port_id)
{
	(void)ctrl;
	return (int8_t)lan_wire751_mdio_get(uni_port_id & 0x3);
}

enum onu_errorcode lan_gphy_firmware_download(struct onu_device *p_dev,
					      const struct lan_gphy_fw *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/* deactivate all GPHYs for FW download modules*/
	sys_eth_hw_deactivate(SYS_ETH_DEACT_GPHY1 |
			      SYS_ETH_DEACT_GPHY0);

	/* deactivate all GPHYs for FW download modules*/
	sys_eth_hw_deactivate(SYS_ETH_DEACT_GPHY1 |
			      SYS_ETH_DEACT_GPHY0);

	if (onu_gphy_firmware_download(ctrl, param->fw_name) != 0)
		return LAN_STATUS_ERR;

	return ONU_STATUS_OK;
}

/** The lan_init function is called upon GPON startup to provide initial
    settings for the Ethernet interface hardware module. All interfaces are
    deactivated.
*/

/** Hardware Programming Details
   Disable all clocks:
   - SYS_ETH.CLKLR.GPHY0MII2
   - SYS_ETH.CLKLR.GPHY1MII2
   - SYS_ETH.CLKLR.xMII
   - SYS_ETH.CLKLR.SGMII
   - SYS_ETH.CLKLR.GPHY0
   - SYS_ETH.CLKLR.GPHY1
   - SYS_ETH.CLKLR.MDIO
   - SYS_ETH.CLKLR.GMAC0
   - SYS_ETH.CLKLR.GMAC1
   - SYS_ETH.CLKLR.GMAC2
   - SYS_ETH.CLKLR.GMAC3
   Deactivate all modules:
   - SYS_ETH.DEACT.xMII
   - SYS_ETH.DEACT.SGMII
   - SYS_ETH.DEACT.GPHY0
   - SYS_ETH.DEACT.GPHY1
   - SYS_ETH.DEACT.MDIO
   - SYS_ETH.DEACT.GMAC0
   - SYS_ETH.DEACT.GMAC1
   - SYS_ETH.DEACT.GMAC2
   - SYS_ETH.DEACT.GMAC3
   Deactivate the multiplexer:
   - SYS_ETH.GMUXC.GMAC0
   - SYS_ETH.GMUXC.GMAC1
   - SYS_ETH.GMUXC.GMAC2
   - SYS_ETH.GMUXC.GMAC3

*/
enum onu_errorcode lan_init(struct onu_device *p_dev)
{
	struct onu_control *ctrl = p_dev->ctrl;

	/* disable clocks*/
	sys_eth_hw_clk_disable(SYS_ETH_CLKCLR_GPHY1MII2 |
			       SYS_ETH_CLKCLR_GPHY0MII2);

	/* deactivate all modules*/
	sys_eth_hw_deactivate(SYS_ETH_DEACT_xMII |
			      SYS_ETH_DEACT_SGMII |
			      SYS_ETH_DEACT_GPHY1 |
			      SYS_ETH_DEACT_GPHY0 |
			      SYS_ETH_DEACT_MDIO |
			      SYS_ETH_DEACT_GMAC3 |
			      SYS_ETH_DEACT_GMAC2 |
			      SYS_ETH_DEACT_GMAC1 |
			      SYS_ETH_DEACT_GMAC0);

	/* correct PLL setting for gphy */
	eim_w32(0x27, top_pdi.gphy_cfg_pll);
	if (is_falcon_chip_a2x()) {
		/* enable 25MHz strobe for internal timeouts */
		eim_w32_mask(0, EIM_EIM_STRB_GEN1_CTL_EN,
			top_pdi.eim_strb_gen1_ctl);
	}

	(void)eim_phy_autopoll_enable_set(3, false);
	(void)eim_phy_autopoll_enable_set(2, false);
	(void)eim_phy_autopoll_enable_set(1, false);
	(void)eim_phy_autopoll_enable_set(0, false);

	ctrl->lan_mux_mode = LAN_MUX_UNDEFINED;
	lan_cfg_configured_clear();

	return ONU_STATUS_OK;
}

/** The lan_cfg_set function is used to provide basic configurations of the
   Ethernet interface hardware module.
*/

/** Hardware Programming Details
   General procedure:
   1. enable clock(s)
   2. configure mode(s)
   3. activate

   eLAN_interfaceMuxMode defines the selected interface mode. Depending on this,
   the configuration is done.

   \remark For FPGA, only single GMII mode is available
	   (eLAN_interfaceMuxMode = LAN_MUX_GMII).

   Check configuration values
   (option bUNI_PortEnable0..3, option nUNI_PortMode0..3)
   - SYS_ETH.CLKEN.GMAC[n] = SET if bGMAC_Enable == true
   - SYS_ETH.CLKEN.MDIO    = SET if mdio_en == true
   - SYS_ETH.CLKEN.xMII    = SET if bMII_Enable == true
   - SYS_ETH.DRC.MDC       = check bMDIO_DataRateFast
   - SYS_ETH.DRC.xMII0

   - LAN_TOP_PDI.GPHY_CFG_ADDR_0 = set MDIO address for GPHY 0 or EPHY 0/1
   - LAN_TOP_PDI.GPHY_CFG_ADDR_1 = set MDIO address for GPHY 1 or EPHY 2/3

   - SYS_ETH.GMUXC.GMAC0..3 = depending on interface multiplex mode

   - LAN.MAC_CTRL_0.GMII   = depending on interface multiplex mode
   - LAN.MAC_CTRL_0.FDUP   = EN (AUTO is not supported by HW)
   - LAN.MAC_CTRL_0.FCS    = EN

   - LAN.LAN_MII_PDI_[n].MII_CFG = depending on interface multiplex mode
   - LAN.LAN_MII_PDI_[n].MII_CFG = depending on interface multiplex mode
   - LAN.LAN_MII_PDI_[n].BUFF.TXB_EN = 1
   - LAN.LAN_MII_PDI_[n].BUFF.RXB_EN = 1

   - SYS_ETH.ACT.GMAC[n]   = SET if bGMAC_Enable == true
   - SYS_ETH.ACT.MDIO      = SSET if mdio_en == true
   - SYS_ETH.ACT.xMII      = SET if bMII_Enable == true
   - SYS_ETH.ACT.xMII      = SET if one of the xMII ports is used,
			     else SYS_ETH.DEACT.xMII = CLR
   - SYS_ETH.ACT.SGMII     = SET if one of the SGMII ports is used,
			     else SYS_ETH.DEACT.SGMII = CLR
   - SYS_ETH.ACT.GPHY0     = SET if GPHY 0 is used,
			     else SYS_ETH.DEACT.GPHY0 = CLR
   - SYS_ETH.ACT.GPHY1     = SET if GPHY 1 is used,
			     else SYS_ETH.DEACT.GPHY1 = CLR
   - SYS_ETH.ACT.MDIO      = SET
   - SYS_ETH.ACT.GMAC0     = SET if LAN port 0 is used,
			     else SYS_ETH.DEACT.GMAC0 = CLR
   - SYS_ETH.ACT.GMAC1     = SET if LAN port 1 is used,
			     else SYS_ETH.DEACT.GMAC1 = CLR
   - SYS_ETH.ACT.GMAC2     = SET if LAN port 2 is used,
			     else SYS_ETH.DEACT.GMAC2 = CLR
   - SYS_ETH.ACT.GMAC3     = SET if LAN port 3 is used,
			     else SYS_ETH.DEACT.GMAC3 = CLR

   In case of RGMII mode:
   - LAN.LAN_MII_PDI_0.PCDU.TXDLY = config parameter from flash
   - LAN.LAN_MII_PDI_0.PCDU.RXDLY = config parameter from flash
   - Poll until LAN.LAN_MII_PDI_0.PCDU.TXLOCK == LOCKED
   - Poll until LAN.LAN_MII_PDI_0.PCDU.RXLOCK == LOCKED
*/
static uint32_t lan_wire751_fw_mode;

enum onu_errorcode lan_cfg_set(struct onu_device *p_dev,
			       const struct lan_cfg_751 *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	const bool fw_22f = (param->fw_mode == 1);
	uint32_t gphy_fw_addr = ctrl->lan_gphy_fw_ram_addr;
	uint8_t i;

	if (param->mdio_data_rate >= 6) {
		ONU_DEBUG_ASSERT751("lan_cfg_set", 224, "param->mdio_data_rate < MDIO_MODE_SPEED_DEFAULT || param->mdio_data_rate > MDIO_MODE_SPEED_20M");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (memcmp(ctrl->lan_gphy_fw_version + 8, fw_22f ? "22F" : "11G", 3) != 0 ||
	    gphy_fw_addr == 0) {
		gphy_fw_addr = fw_22f ? GPHY_22F_FIRMWARE_A12_ROM_ADDR
				      : GPHY_11G_FIRMWARE_A12_ROM_ADDR;
		ONU_DEBUG_ERR_INFO("GPHY Firmware loaded from ROM (%X)", gphy_fw_addr);
	}

	sys_eth_gphy_boot_addr_set(0, gphy_fw_addr);
	sys_eth_gphy_boot_addr_set(1, gphy_fw_addr);

	lan_wire751_fw_mode = param->fw_mode;
	sys_eth_hw_clk_disable(SYS_ETH_CLKCLR_MDIO_CLR);
	sys_eth_hw_activate(SYS_ETH_ACT_MDIO);
	/* ...sleep a little bit, otherwise 1st MDIO access fails */
	IFXOS_MSecSleep(10);

	if (eim_mdio_clock_rate_set((enum mdio_mode_speed)param->mdio_data_rate) != 0) {
		ONU_DEBUG_ERR("MDIO speed set failed, ret=%d", -1);
		return ONU_STATUS_ERR;
	}

	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		lan_xmii_idx[i] = -1;
		eim_short_preamble_enable_set((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - i),
					      param->mdio_short_preamble_en != 0);
	}

	lan_led_cfg_defaults_apply();

	return ONU_STATUS_OK;
}

/** Hardware programming details: See lan_cfg_set.
*/
enum onu_errorcode lan_cfg_get(struct onu_device *p_dev, struct lan_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint8_t i;
	bool short_preamble_en;

	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	param->mdio_short_preamble_en = false;

	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		param->mdio_dev_addr[i] = ONU_LAN_MDIO_ADDR_NULL;
		/* get short preamble setting*/
		eim_short_preamble_enable_get(i, &short_preamble_en);
		/* check if at least one port has an enabled short preamble*/
		if (short_preamble_en)
			param->mdio_short_preamble_en = true;
	}

	/* get MDIO data rate*/
	param->mdio_data_rate = eim_mdio_clock_rate_get();
	/* check if MDIO is active*/
	param->mdio_en = sys_eth_mdio_is_active();

	/* get mux_mode from the internal ONU context*/
	param->mux_mode = ctrl->lan_mux_mode;

	return ONU_STATUS_OK;
}

STATIC void lan_egress_port_enable(struct onu_control *ctrl, const uint32_t uni_port_id, bool ena)
{
	uint32_t epn;

	if (octrll_port_get(ONU_GPE_MAX_ETH_UNI - 1 - uni_port_id, &epn) != 0)
		return;

	if(ena) {
		if (tmu_egress_port_enable(epn, ena) != 0)
			return;
		gpe_enqueue_enable(ctrl, epn, ena);
	} else {
		gpe_enqueue_enable(ctrl, epn, ena);
		if (tmu_egress_port_enable(epn, ena) != 0)
			return;
	}
}

STATIC enum onu_errorcode phy_pwr_down_set(struct onu_control *ctrl,
					   const int8_t phy_addr,
					   const bool enable)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	/* read-modify-write*/
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
				MDIO_PHY_MODE_CONTROL_PWR_DOWN,
				enable ? MDIO_PHY_MODE_CONTROL_PWR_DOWN : 0,
				NULL);
	if (ret != 0) {
		ONU_DEBUG_ERR("MDIO(%d) mode control register modify failed!",
			      phy_addr);
		return ret;
	}

	return ret;
}

/** Returns Organizationally Unique Identifier (OUI) assigned to to the PHY */
STATIC enum onu_errorcode phy_oui_get(struct onu_control *ctrl,
				      const int8_t phy_addr,
				      uint32_t *oui)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t reg_phyid[2];
	uint32_t local_oui;
	uint16_t i;

	if (!oui || !ctrl)
		return ONU_STATUS_ERR;

	/* Get PHYID1, PHYID2 register*/
	for (i = 0; i < 2; i++) {
		ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_PHYID1 + i, 0, 0,
				      &reg_phyid[i]);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("MDIO(%d) PHYID%u register read failed!",
				      phy_addr, i);
			return ret;
		}
	}

	reg_phyid[1] &= MDIO_PHY_PHYID2_OUI;
	local_oui = onu_bit_rev((reg_phyid[0] << 16) | reg_phyid[1]);
	*oui = local_oui << 2;

	return ret;
}

STATIC enum onu_errorcode phy_is_lantiq(struct onu_control *ctrl,
					const int8_t phy_addr)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t oui = 0;

	ret = phy_oui_get(ctrl, phy_addr, &oui);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) PHY OUI get failed!", phy_addr);
		return ret;
	}

	/* non-Lantiq PHY */
	if (oui != MDIO_PHY_LTQ_OUI)
		ret = ONU_STATUS_ERR;

	return ret;
}

STATIC enum onu_errorcode phy_lpi_rxckst_enable(struct onu_control *ctrl,
						const int8_t phy_addr,
						const bool enable)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	if (phy_is_lantiq(ctrl, phy_addr) != ONU_STATUS_OK)
		/* skip non-Lantiq PHYs*/
		return ret;

	ret = lan_mmd_access(ctrl, phy_addr,
			     MMD_EEE_SEL, MMD_EEE_CTRL1,
			     MMD_EEE_CTRL1_RXCKST_EN,
			     enable ? MMD_EEE_CTRL1_RXCKST_EN : 0,
			     NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_CTRL1 set failed!", phy_addr);
		return ret;
	}

	return ret;
}

STATIC enum onu_errorcode lan_port_lpi_enable(struct onu_control *ctrl,
					      const uint8_t port_num,
					      const bool enable)
{
	struct tmu_low_pwr_idle_params lpi;
	uint8_t lane;

	if (port_num >= ONU_GPE_MAX_ETH_UNI)
		return ONU_STATUS_ERR;

	lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - port_num);

	eim_mac_lpi_enable(lane, enable);

	tmu_low_power_idle_cfg_get(lane, &lpi);
	lpi.thx = enable ? ONU_TMU_LPI_THX : 0;
	tmu_low_power_idle_cfg_set(lane, &lpi);

	return ONU_STATUS_OK;
}

STATIC int fephy_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	static const uint32_t act_x[4] = { 0x100, 0x200, 0x100, 0x200 };
	static const uint32_t clk_x[4] = { 0x100, 0x100, 0x1000000, 0x2000000 };
	int8_t x;

	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("fephy_hw_enable", 587, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	x = lan_xmii_idx[port];
	if (x == -1)
		return LAN_STATUS_NOT_INITIALIZED;
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) fephy_hw_%s", port, "enable");
		sys_eth_hw_clk_enable(clk_x[x] | (1u << (3 - port)));
		sys_eth_hw_activate(act_x[x] | (1u << (3 - port)));
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) fephy_hw_%s", port, "disable");
	sys_eth_hw_clk_disable(1u << (3 - port));
	return 0;
}

static uint32_t lan_wire751_fw_mode;

STATIC enum onu_errorcode fephy_config_set(struct onu_control *const ctrl,
					   const struct lan_port_cfg *in)
{
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("fephy_config_set", 616, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (lan_wire751_fw_mode != 1)
		return LAN_STATUS_NO_SUPPORT;

	if (in->mode != LAN_MODE_EPHY || in->speed_mode > LAN_MODE_SPEED_100)
		return LAN_STATUS_NO_SUPPORT;

	lan_xmii_idx[in->index] = (in->gmux_mode > 3) ? 3 : (int8_t)in->gmux_mode;
	lan_hw_enable_fct[in->index] = fephy_hw_enable;
	lan_pwr_down_fct[in->index] = phy_pwr_down_set;

	/* set duplex mode*/
	eim_duplex_mode_set(lane, in->duplex_mode);
	/* set flow control*/
	eim_flow_ctrl_set(lane, in->flow_control_mode);
	/* set speed mode*/
	eim_speed_mode_set(lane, in->speed_mode);
	/* set fcs*/
	eim_fcs_enable(lane, true);

	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = NULL;

	if (lan_port_lpi_enable(ctrl, in->index,
				in->lpi_enable) != ONU_STATUS_OK)
		return LAN_STATUS_ERR;

	return ONU_STATUS_OK;
}

STATIC int gphy_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	int8_t x;

	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("gphy_hw_enable", 671, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	x = lan_xmii_idx[port];
	if (x == -1)
		return LAN_STATUS_NOT_INITIALIZED;
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) gphy_hw_%s", port, "enable");
		sys_eth_gphy_reboot((uint8_t)x);
		sys_eth_hw_activate(1u << (3 - port));
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) gphy_hw_%s", port, "disable");
	sys_eth_hw_deactivate(SYS_ETH_ACT_GPHY0 << x);
	sys_eth_hw_deactivate(1u << (3 - port));
	return 0;
}

STATIC enum onu_errorcode gphy_config_set(struct onu_control *const ctrl,
					  const struct lan_port_cfg *in)
{
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("gphy_config_set", 698, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->mode != LAN_MODE_GPHY || in->speed_mode == LAN_MODE_SPEED_200
				      || in->speed_mode == LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;

	lan_xmii_idx[in->index] = (in->gmux_mode != 0);
	lan_hw_enable_fct[in->index] = gphy_hw_enable;

	/* set duplex mode*/
	eim_duplex_mode_set(lane, in->duplex_mode);
	/* set flow control*/
	eim_flow_ctrl_set(lane, in->flow_control_mode);
	/* set speed mode*/
	eim_speed_mode_set(lane, in->speed_mode);
	/* set fcs*/
	eim_fcs_enable(lane, true);

	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = NULL;

	if (lan_port_lpi_enable(ctrl, in->index,
				in->lpi_enable) != ONU_STATUS_OK)
		return LAN_STATUS_ERR;

	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode xmii_link_change(struct onu_control *ctrl, const uint8_t port,
					   const struct lan_link_status *st)
{
	if (ctrl->lan_port_cfg[port].speed_mode != LAN_MODE_SPEED_AUTO)
		return ONU_STATUS_OK;
	(void)sys_eth_xmii_data_rate_set((uint8_t)(lan_xmii_idx[port] & 0x1), st->speed);
	return ONU_STATUS_OK;
}

STATIC int rxmii_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	int8_t x;

	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("rxmii_hw_enable", 746, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	x = lan_xmii_idx[port];
	if (x == -1)
		return LAN_STATUS_NOT_INITIALIZED;
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) rxmii_hw_%s", port, "enable");
		sys_eth_hw_activate(SYS_ETH_ACT_xMII);
		sys_eth_hw_activate(1u << (3 - port));
		eim_xmii_reset((uint8_t)x, false);
		eim_xmii_enable((uint8_t)x, true);
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) rxmii_hw_%s", port, "disable");
	sys_eth_hw_activate(SYS_ETH_ACT_xMII);
	eim_xmii_enable((uint8_t)x, false);
	sys_eth_hw_clk_disable(1u << (3 - port));
	return 0;
}

STATIC enum onu_errorcode rxmii_config_set(struct onu_control *const ctrl,
					   const struct lan_port_cfg *in)
{
	uint8_t xmii_idx;
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);
	bool phy_mode = false;
	enum eim_gmii_mode gmii_mode = EIM_GMII_MODE_GMII;
	enum eim_xmii_mode xmii_mode;
	enum eim_xmii_clk_rate xmii_clk_rate = EIM_XMII_CLK_RATE_125MHZ;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("rxmii_config_set", 795, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->speed_mode == LAN_MODE_SPEED_200 ||
	    in->speed_mode == LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;

	switch (in->mode) {
	case LAN_MODE_RMII_PHY:
		if (in->speed_mode == LAN_MODE_SPEED_AUTO ||
		    in->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO)
			return LAN_STATUS_NO_SUPPORT;
		phy_mode = true;
		fallthrough;
	case LAN_MODE_RMII_MAC:
		gmii_mode = EIM_GMII_MODE_MII;
		xmii_mode = in->mode == LAN_MODE_RMII_MAC ?
				      EIM_XMII_MODE_RMIIM : EIM_XMII_MODE_RMIIP;
		xmii_clk_rate = EIM_XMII_CLK_RATE_50MHZ;
		break;
	case LAN_MODE_RGMII_MAC:
		if (in->tx_clk_dly > EIM_RGMII_CLK_DELAY_MAX  ||
		    in->rx_clk_dly > EIM_RGMII_CLK_DELAY_MAX)
			return LAN_STATUS_NO_SUPPORT;

		xmii_mode = EIM_XMII_MODE_RGMII;
		gmii_mode = EIM_GMII_MODE_AUTO;

		xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_10   ?
				EIM_XMII_CLK_RATE_2P5MHZ : xmii_clk_rate;
		xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_100  ?
				EIM_XMII_CLK_RATE_25MHZ  : xmii_clk_rate;
		xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_AUTO ?
				EIM_XMII_CLK_RATE_AUTO   : xmii_clk_rate;
		break;
	default:
		return LAN_STATUS_NO_SUPPORT;
	}

	lan_xmii_idx[in->index] = (in->gmux_mode != 5);
	lan_hw_enable_fct[in->index] = rxmii_hw_enable;
	lan_pwr_down_fct[in->index] = phy_pwr_down_set;
	xmii_idx = (uint8_t)lan_xmii_idx[in->index];

	(void)lan_port_en(ctrl, in->index, false);

	eim_gmii_mode_set(lane, gmii_mode);
	eim_xmii_mode_set(xmii_idx, xmii_mode);

	if (!phy_mode) {
		eim_flow_ctrl_set(lane, in->flow_control_mode);
		eim_fcs_enable(lane, true);
		eim_duplex_mode_set(lane, in->duplex_mode);
		eim_speed_mode_set(lane, in->speed_mode);

		if (lan_port_lpi_enable(ctrl, in->index,
					in->lpi_enable) != ONU_STATUS_OK)
			return LAN_STATUS_ERR;
	}

	eim_xmii_jitter_buf_enable(xmii_idx, true, true);

	if (in->mode == LAN_MODE_RGMII_MAC)
		eim_xmii_clk_dly_set(xmii_idx, in->tx_clk_dly, in->rx_clk_dly);

	if (in->speed_mode != LAN_MODE_SPEED_AUTO)
		sys_eth_xmii_data_rate_set(xmii_idx, in->speed_mode);

	eim_xmii_clk_rate_set(xmii_idx, xmii_clk_rate);

	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = xmii_link_change;

	return ONU_STATUS_OK;
}

#if ONU_GPE_MAX_ETH_UNI >= 3
STATIC int xmii_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	(void)ctrl;
	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("xmii_hw_enable", 889, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) xmii_hw_%s", port, "enable");
		sys_eth_hw_activate(SYS_ETH_ACT_xMII);
		sys_eth_hw_activate(1u << (3 - port));
		eim_xmii_reset(EIM_GMII_XMII_IDX, false);
		eim_xmii_enable(EIM_GMII_XMII_IDX, true);
		return 0;
	}
	ONU_DEBUG_WRN("phyLAN(%u) xmii_hw_%s", port, "disable");
	sys_eth_hw_activate(SYS_ETH_ACT_xMII);
	eim_xmii_enable(EIM_GMII_XMII_IDX, false);
	return 0;
}

STATIC enum onu_errorcode xmii_config_set(struct onu_control *const ctrl,
					  const struct lan_port_cfg *in)
{
	bool phy_mode = false, turbo = false;
	enum eim_gmii_mode gmii_mode = EIM_GMII_MODE_MII;
	enum eim_xmii_clk_rate xmii_clk_rate = EIM_XMII_CLK_RATE_125MHZ;
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("xmii_config_set", 917, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->speed_mode == LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;
	if (in->gmux_mode == GMAC_xMII1)
		return LAN_STATUS_NO_SUPPORT;
	if ((in->mode == LAN_MODE_GMII_PHY || in->mode == LAN_MODE_MII_PHY ||
	     in->mode == LAN_MODE_TMII_PHY) &&
	    (in->speed_mode == LAN_MODE_SPEED_AUTO ||
	     in->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO))
		return LAN_STATUS_NO_SUPPORT;

	switch (in->mode) {
	case LAN_MODE_GMII_PHY:
		phy_mode = true;
		if (in->speed_mode == LAN_MODE_SPEED_200)
			return LAN_STATUS_NO_SUPPORT;
		fallthrough;
	case LAN_MODE_GMII_MAC:
		gmii_mode = EIM_GMII_MODE_GMII;
		break;
	case LAN_MODE_MII_PHY:
		phy_mode = true;
		fallthrough;
	case LAN_MODE_MII_MAC:
		if (in->speed_mode == LAN_MODE_SPEED_200 ||
		    in->speed_mode == LAN_MODE_SPEED_1000)
			return LAN_STATUS_NO_SUPPORT;
		break;

	case LAN_MODE_TMII_PHY:
		phy_mode = true;
		fallthrough;
	case LAN_MODE_TMII_MAC:
		if (in->speed_mode != LAN_MODE_SPEED_200)
			return LAN_STATUS_NO_SUPPORT;
		xmii_clk_rate = EIM_XMII_CLK_RATE_50MHZ;
		turbo = true;
		break;
	case LAN_MODE_TBI_MAC:
	case LAN_MODE_TBI_PHY:
		/**
		\todo clarify how to handle these modes*/
	default:
		return LAN_STATUS_NO_SUPPORT;
	}

	xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_10   ?
				EIM_XMII_CLK_RATE_2P5MHZ : xmii_clk_rate;
	xmii_clk_rate = in->speed_mode == LAN_MODE_SPEED_100  ?
				EIM_XMII_CLK_RATE_25MHZ  : xmii_clk_rate;

	lan_xmii_idx[in->index] = 0;

	lan_hw_enable_fct[in->index] = xmii_hw_enable;
	(void)lan_port_en(ctrl, in->index, true);

	eim_gmii_mode_set(lane, gmii_mode);
	eim_xmii_mode_set(EIM_GMII_XMII_IDX, phy_mode ?  EIM_XMII_MODE_MIIP :
							 EIM_XMII_MODE_MIIM);

	(void)lan_port_en(ctrl, in->index, false);
	if (gmii_mode == EIM_GMII_MODE_GMII)
		sys1_clko_enable(true);

	if (!phy_mode) {
		eim_flow_ctrl_set(lane, in->flow_control_mode);
		eim_fcs_enable(lane, true);
		eim_duplex_mode_set(lane, in->duplex_mode);
		eim_speed_mode_set(lane, in->speed_mode);

		if (lan_port_lpi_enable(ctrl, in->index,
					in->lpi_enable) != ONU_STATUS_OK)
			return LAN_STATUS_ERR;
	}

	eim_xmii_jitter_buf_enable(EIM_GMII_XMII_IDX, true, true);
	if (in->speed_mode != LAN_MODE_SPEED_AUTO)
		sys_eth_xmii_data_rate_set(EIM_GMII_XMII_IDX, in->speed_mode);
	eim_xmii_clk_rate_set(EIM_GMII_XMII_IDX, xmii_clk_rate);

	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	lan_link_change_fct[in->index] = xmii_link_change;

	return ONU_STATUS_OK;
}
#endif

#if ONU_GPE_MAX_ETH_UNI >= 4
#define ONU_GLP_SERDES ((unsigned long)sgmii)
#define ONU_TBI_PCS    ((unsigned long)sxgmii)
#define glp_w32(v, o) reg_w32((v), (unsigned long *)(ONU_GLP_SERDES + (o)))
#define glp_r32(o)    reg_r32((unsigned long *)(ONU_GLP_SERDES + (o)))
#define tbi_w32(v, o) reg_w32((v), (unsigned long *)(ONU_TBI_PCS + (o)))
#define tbi_r32(o)    reg_r32((unsigned long *)(ONU_TBI_PCS + (o)))


#define SGMII_TX_AMPL_REG	0x74
#define SGMII_TX_AMPL_MASK	0x00007FF0UL
#define SGMII_TX_AMPL_ON	0x00000700UL
#define SGMII_TX_AMPL_CLR	0xFFFF800FUL

uint32_t eim_sgmii_tx_amplitude_get(void)
{
	return ((glp_r32(SGMII_TX_AMPL_REG) & SGMII_TX_AMPL_MASK) == SGMII_TX_AMPL_ON) ? 1 : 0;
}

void eim_sgmii_tx_amplitude_set(const uint8_t enable)
{
	uint32_t reg = glp_r32(SGMII_TX_AMPL_REG) & SGMII_TX_AMPL_CLR;

	if (enable)
		reg |= SGMII_TX_AMPL_ON;

	glp_w32(reg, SGMII_TX_AMPL_REG);
}

void lan_sgmii_intf_squelch_force(const uint8_t squelch)
{
	uint32_t cur = eim_sgmii_tx_amplitude_get();

	if (cur != (uint32_t)(squelch & 0xff))
		return;

	eim_sgmii_tx_amplitude_set(cur ? 0 : 1);
}

static enum lan_mode_speed sgmii_rate_sel = LAN_MODE_SPEED_AUTO;	/* G+0x32c */
static uint8_t sgmii_sync_miss;						/* G+0x330 */
static uint8_t sgmii_aneg_try;						/* G+0x331 */
static uint32_t sgmii_autoneg_cache;					/* G+0x334 */
#define SGMII_LOOK_CONFIRM_N	5
static const uint8_t sgmii_look_confirm_ms[SGMII_LOOK_CONFIRM_N] = { 4, 8, 16, 32, 64 };	/* looks at +4, 12, 28, 60, 124 ms */
#define SGMII_LOOK_DOWN_MS	20	/* the look's step while the link is down after a confirmed loss ... */
#define SGMII_LOOK_DOWN_N	500	/* ... for at most 10 s; then the regular poll alone */
enum { SGMII_LOOK_NONE, SGMII_LOOK_CONFIRM, SGMII_LOOK_DOWN };
static struct {
	unsigned long since;	/* jiffies of the reading that began the loss */
	unsigned long grid_due;	/* jiffies the next regular poll is due (set when a regular poll re-arms) */
	uint16_t step;		/* looks done in this phase */
	uint8_t phase;		/* SGMII_LOOK_* */
	uint8_t port;		/* the lane the phase belongs to */
	bool open;		/* a confirmed loss whose sync has not come back yet */
	bool next;		/* the timer's next firing is a look */
	bool regular;		/* the running firing is the regular poll */
	bool tick;		/* the running poll call is a look (set by the timer with the port's lock held) */
} sgmii_look;
static struct {
	uint32_t polls;		/* SERDES + SGMII poll runs (past the port check), looks not included */
	uint32_t looks;		/* the timer's reads between polls */
	uint32_t sync_losses;	/* a reading (poll or look) out of sync right after one in sync */
	uint32_t loss_gone[SGMII_LOOK_CONFIRM_N + 1];	/* losses of an UP lane over by the immediate second read [0], by look k [k] */
	uint32_t loss_down[3];	/* losses confirmed (the link taken down), by how long sync stayed away: <= 1 s, <= 10 s, longer */
	uint32_t rx_code_errors;	/* RXERR summed by the regular polls: 8b/10b decoder errors (clears on read, saturates at 255) */
	uint32_t rx_code_errors_full;	/* regular polls whose RXERR read 255: the sum is then a lower bound */
	uint32_t rekicks;	/* the 9-miss re-bring-up (sgmii_bringup, not fresh) */
	uint32_t rate_switches;	/* of those, the ones that switched the rate 1000 <-> 2500 */
	uint32_t bringups;	/* fresh bring-ups: a port (re)configuration */
	uint32_t an_pages;	/* a partner's AN page read (rxaneg rc 0) by a poll */
	uint32_t an_fallbacks;	/* the 5-poll no-page fallback: AN off, a forced full-duplex link */
	uint32_t fallback_resumes;	/* links given back at once on the session's fallback after a loss */
	uint32_t sgmii_swaps;	/* swaps between the SERDES and the SGMII poll (sgmii_mode_swap) */
	int8_t an;		/* ANEGCTL bit 2 as this driver last wrote it: -1 never since load, 0 off, 1 on */
	int8_t in_sync;		/* the last poll's TBISTAT sync bit: -1 no poll yet, 0 out of sync, 1 in sync */
	uint8_t by_fallback;	/* the SERDES poll's last decision: 0 a page, 1 the fallback */
} sgmii_lane = { .an = -1, .in_sync = -1 };
_Static_assert(LAN_HOST_LANE_GONE_N == SGMII_LOOK_CONFIRM_N + 1, "the view's loss classes are the second read + each confirm look");

static struct {
	bool paged;	/* a partner's AN page was read in this link session */
	bool fallback;	/* the SERDES poll took the try-5 fallback in this link session */
	uint8_t first_try;
	bool first_look;
} sgmii_session;

static void sgmii_session_start(void)
{
	sgmii_session.paged = false;
	sgmii_session.fallback = false;
	sgmii_session.first_try = 0;
	sgmii_session.first_look = false;
}

static bool sgmii_fallback_resume(const struct onu_control *ctrl, const uint8_t port)
{
	return sgmii_session.fallback && !sgmii_session.paged && ctrl->lan_link_status[port].up != 1;
}

static void sgmii_loss_close(void)
{
	const unsigned int ms = jiffies_to_msecs(jiffies - sgmii_look.since);

	sgmii_lane.loss_down[ms <= 1000 ? 0 : ms <= 10000 ? 1 : 2]++;
	sgmii_look.open = false;
}

static bool sgmii_lane_sync(struct onu_control *ctrl, const uint8_t port, int *sync)
{
	const bool look = sgmii_look.tick;
	const int s = eim_sgmii_tbisync_get();

	if (look) {
		sgmii_lane.looks++;
	} else {
		const uint32_t e = eim_sgmii_rxerr_get();	/* its one reader */

		sgmii_lane.polls++;
		sgmii_lane.rx_code_errors += e;
		if (e >= RXERR_RXERRC_MASK)
			sgmii_lane.rx_code_errors_full++;
	}
	if (s != 0 && sgmii_lane.in_sync == 1)
		sgmii_lane.sync_losses++;
	sgmii_lane.in_sync = s == 0;
	if (s == 0 && sgmii_look.open)
		sgmii_loss_close();
	*sync = s;
	if (sgmii_look.phase == SGMII_LOOK_DOWN && ctrl->lan_link_status[port].up == 1)
		sgmii_look.phase = SGMII_LOOK_NONE;		/* the link is back: the looks end */

	switch (sgmii_look.phase) {
	case SGMII_LOOK_CONFIRM:				/* a loss of an up lane, not committed: any reading confirms */
		if (s == 0) {
			sgmii_lane.loss_gone[sgmii_look.step + 1]++;
			sgmii_look.phase = SGMII_LOOK_NONE;
			return false;				/* back: the in-sync step (nothing new on an up lane) */
		}
		if (++sgmii_look.step < SGMII_LOOK_CONFIRM_N)
			return true;
		sgmii_look.phase = SGMII_LOOK_DOWN;		/* confirmed: 7.5.1's out-of-sync step runs now */
		sgmii_look.step = 0;
		sgmii_look.open = true;
		return false;
	case SGMII_LOOK_DOWN:
		if (!look)
			return false;				/* a regular poll: 7.5.1's step, misses and tries counted */
		sgmii_look.step++;
		return s != 0;					/* dark: nothing; back: the in-sync step (a page if there) */
	default:
		if (look)
			return true;				/* a look left over from a phase that ended: nothing */
		if (s == 0 || ctrl->lan_link_status[port].up != 1)
			return false;				/* in sync, or nothing up to hold: 7.5.1's step */
		if (eim_sgmii_tbisync_get() == 0) {		/* gone by an immediate second read */
			sgmii_lane.loss_gone[0]++;
			sgmii_lane.in_sync = 1;
			*sync = 0;
			return false;
		}
		sgmii_look.phase = SGMII_LOOK_CONFIRM;
		sgmii_look.port = port;
		sgmii_look.step = 0;
		sgmii_look.since = jiffies;
		return true;
	}
}
int32_t lan_wire751_mdio_get(const uint8_t port);

static uint8_t sgmii_invtx[ONU_GPE_MAX_ETH_UNI];
static uint8_t sgmii_invrx[ONU_GPE_MAX_ETH_UNI];
static void sgmii_polarity_set(const uint8_t port, const uint8_t invtx, const uint8_t invrx)
{
	if (port < ONU_GPE_MAX_ETH_UNI) {
		sgmii_invtx[port] = invtx ? 1 : 0;
		sgmii_invrx[port] = invrx ? 1 : 0;
	}
}

STATIC void sgmii_serdes_init(struct onu_control *ctrl, const uint8_t port_num)
{
	const int a0    = (sgmii_rate_sel == LAN_MODE_SPEED_2500) ? 2 : 1;
	const int invtx = sgmii_invtx[port_num];
	const int invrx = sgmii_invrx[port_num];
	const uint32_t v34 = (a0 == 2) ? 0xffff : 0x0;
	const uint32_t v38 = (a0 == 2) ? 0xdf   : 0x0;
	const uint32_t v3c = (a0 == 2) ? 0x32   : 0x42;
	const uint32_t v58 = (a0 == 2) ? 0x200  : 0x2200;
	const uint32_t v5c = (a0 == 2) ? 0x17b  : 0x2e;
	const uint32_t vac = (a0 == 2) ? 0x204  : 0x104;
	const uint32_t v50 = (a0 == 2) ? 0x800  : 0x0;
	const uint32_t va4 = (a0 == 2) ? 0xf02  : 0x8f02;
	const uint32_t v64 = (a0 == 2) ? 0x0    : 0x40;

	glp_w32((glp_r32(0x34) & 0xffff0000) | v34, 0x34);
	glp_w32((glp_r32(0x38) & 0xffffff00) | v38, 0x38);	/* first */
	glp_w32((glp_r32(0x38) & 0xfffffcff) | 0x100, 0x38);	/* second */
	glp_w32((glp_r32(0x3c) & 0xffffff8d) | v3c, 0x3c);
	glp_w32((glp_r32(0x50) & 0xffffc7ff) | v50, 0x50);
	glp_w32( glp_r32(0x54) | 0x4000, 0x54);
	glp_w32((glp_r32(0x58) & 0xffffddff) | v58, 0x58);
	glp_w32(v5c, 0x5c);
	glp_w32(0x425, 0x2c); glp_w32(0x421, 0x2c); glp_w32(0x423, 0x2c); glp_w32(0x403, 0x2c);
	glp_w32(0x443, 0x2c); glp_w32(0x453, 0x2c); glp_w32(0x45b, 0x2c); glp_w32(0x65b, 0x2c);
	/* RX-lane 0xa4 pulse: (rd&0xffff00fd)|0xf02 -> udelay -> clear bit1 [-> +bit2 if invrx] */
	glp_w32((glp_r32(0xa4) & 0xffff00fd) | va4, 0xa4);
	onu_udelay(1);
	glp_w32(glp_r32(0xa4) & ~0x2, 0xa4);
	if (invrx)
		glp_w32(glp_r32(0xa4) | 0x4, 0xa4);
	glp_w32((glp_r32(0xac) & 0xfffffc88) | vac, 0xac);
	glp_w32((glp_r32(0xb0) & 0xffff0000) | 0x4, 0xb0);
	glp_w32((glp_r32(0x64) & 0xffffff95) | v64, 0x64);
	if (invtx)
		glp_w32(glp_r32(0x64) | 0x2, 0x64);
	glp_w32( glp_r32(0x84) & ~0x1, 0x84);
	glp_w32((glp_r32(0x6c) & 0xffff0000) | 0x1fff, 0x6c);
	glp_w32((glp_r32(0x70) & 0xffff00ff) | 0x800, 0x70);
	glp_w32((glp_r32(0x74) & 0xffff800f) | 0x700, 0x74);
	tbi_w32((tbi_r32(0x3c) & 0xfffffff8) | 0x2, 0x3c);	/* rx elastic buffer */
	tbi_w32((tbi_r32(0x48) & 0xfffffff8) | 0x2, 0x48);	/* tx elastic buffer */
	tbi_w32((tbi_r32(0x14) & 0xfffffffc) | 0x2, 0x14);	/* ENTBI */
}

enum onu_errorcode lan_phy_led_c_set(struct onu_control *ctrl,
				    const int8_t phy_addr,
				    const uint32_t scan,
				    const uint32_t nacs,
				    const uint32_t complex_blink,
				    const uint32_t slow_blink_freq,
				    const uint32_t fast_blink_freq)
{
	enum onu_errorcode ret;
	struct gphy_fw_version fw_ver;
	uint16_t val;

	memset(&fw_ver, 0, sizeof(fw_ver));

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return ONU_STATUS_OK;

	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw_ver);
	if (ret != ONU_STATUS_OK)
		return ret;

	if (fw_ver.major < 3)
		return ONU_STATUS_OK;

	val = (uint16_t)((nacs & 7)
			 | ((slow_blink_freq & 3) << 4)
			 | ((fast_blink_freq & 3) << 6));
	ret = lan_mmd_access(ctrl, phy_addr, 0x1f, 0x01e0, 0xffff, val, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	val = (uint16_t)((complex_blink & 7) | ((scan & 7) << 4));
	return lan_mmd_access(ctrl, phy_addr, 0x1f, 0x01e1, 0xffff, val, NULL);
}

enum onu_errorcode lan_phy_led_i_set(struct onu_control *ctrl,
				     const int8_t phy_addr,
				     const uint32_t lan_led_index,
				     const uint32_t on,
				     const uint32_t slow_blink,
				     const uint32_t fast_blink,
				     const uint32_t pulse)
{
	enum onu_errorcode ret;
	struct gphy_fw_version fw_ver;
	uint16_t val;

	memset(&fw_ver, 0, sizeof(fw_ver));

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)		/* G1 — NOT 0, unlike the c-variant */
		return (enum onu_errorcode)LAN_STATUS_NO_SUPPORT;

	if (lan_led_index >= 3)				/* G2 */
		return ONU751_VALUE_RANGE_ERR;

	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw_ver);
	if (ret != ONU_STATUS_OK)			/* G3 — pass the rc through */
		return ret;

	if (fw_ver.major < 3)				/* G4 — silent capability gate */
		return ONU_STATUS_OK;

	val = (uint16_t)(((on & 0xf) << 4) | (fast_blink & 0xf));
	ret = lan_mmd_access(ctrl, phy_addr, 0x1f,
			     (uint16_t)(0x01e2 + 2 * lan_led_index), 0xffff, val, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	val = (uint16_t)(((slow_blink & 0xf) << 4) | (pulse & 0xf));
	return lan_mmd_access(ctrl, phy_addr, 0x1f,
			      (uint16_t)(0x01e3 + 2 * lan_led_index), 0xffff, val, NULL);
}

enum onu_errorcode lan_phy_eee_status_get(struct onu_control *ctrl,
					  const int8_t phy_addr,
					  struct lan_eee_status *out)
{
	enum onu_errorcode ret;
	uint16_t v = 0;

	ret = lan_mmd_access(ctrl, phy_addr, 3, 0x0001, 0, 0, &v);	/* EEE_STAT1 */
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_STAT1 get failed, %d!", phy_addr, ret);
		return ret;
	}
	out->phy_txclk   = (uint8_t)((v >> 6)  & 1);
	out->phy_rx_ind  = (uint8_t)((v >> 8)  & 1);
	out->phy_tx_ind  = (uint8_t)((v >> 9)  & 1);
	out->phy_rx_rcvd = (uint8_t)((v >> 10) & 1);
	out->phy_tx_rcvd = (uint8_t)((v >> 11) & 1);

	v = 0;
	ret = lan_mmd_access(ctrl, phy_addr, 3, 0x0014, 0, 0, &v);	/* EEE_CAP */
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_CAP get failed, %d!", phy_addr, ret);
		return ret;
	}
	out->eee_capability = v;			/* RAW 16 bits, no mask, no shift */

	v = 0;
	ret = lan_mmd_access(ctrl, phy_addr, 3, 0x0016, 0, 0, &v);	/* EEE_WAKERR */
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MMD(%d) EEE_WAKERR get failed, %d!", phy_addr, ret);
		return ret;
	}
	out->wake_err_cnt = v;				/* RAW 16 bits */
	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode eim_sgmii_rxaneg_get(uint16_t *out)
{
	uint32_t tbistat, istat, h, l;

	tbistat = tbi_r32(0x24);		/* [1] unconditional; used ONLY by the print */
	istat   = tbi_r32(0x2c);		/* [2] unconditional */
	tbi_w32(istat, 0x2c);			/* [3] W1C ack */

	if (istat == 0)
		return ONU_STATUS_ERR;

	ONU_DEBUG_WRN("tbi_pdi_istat %2X tbistat %02X", istat, tbistat);

	h = tbi_r32(0x08);			/* [4] rxanegh, only when istat != 0 */
	l = tbi_r32(0x0c);			/* [5] rxanegl */
	if (out)
		*out = (uint16_t)(((h & 0xFF) << 8) | (l & 0xFF));
	return ONU_STATUS_OK;
}


STATIC enum onu_errorcode sgmii_sgmii_poll(struct onu_control *ctrl, const uint8_t port);
STATIC enum onu_errorcode sgmii_serdes_poll(struct onu_control *ctrl, const uint8_t port);
STATIC enum onu_errorcode lan_phy_poll(struct onu_control *ctrl, const uint8_t port);

STATIC enum onu_errorcode sgmii_link_change(struct onu_control *ctrl, const uint8_t port,
					    const struct lan_link_status *st)
{
	uint32_t s;

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_port_update", 1023, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	ONU_DEBUG_WRN("sgmii_port_update link_status=%d phy_duplex=%d", (int)st->speed, (int)st->duplex);
	s = (uint32_t)ctrl->lan_port_cfg[port].speed_mode;
	if (s >= 6 || !((1u << s) & 0x31))
		return ONU_STATUS_OK;
	(void)sys_eth_sgmii_data_rate_set(st->speed);
	if ((int8_t)lan_wire751_mdio_get(port) != -1)
		return ONU_STATUS_OK;
	eim_duplex_mode_set((uint8_t)(3 - port), st->duplex);
	eim_speed_mode_set((uint8_t)(3 - port), st->speed);
	return ONU_STATUS_OK;
}

STATIC void sgmii_status_commit(struct onu_control *ctrl, const uint8_t port, const struct lan_link_status *st)
{
	if (memcmp(&ctrl->lan_link_status[port], st, sizeof(*st)) == 0)
		return;
	memcpy(&ctrl->lan_link_status[port], st, sizeof(*st));
	lan_egress_port_enable(ctrl, port, false);
	if (st->up != 1)
		return;
	(void)sgmii_link_change(ctrl, port, st);
	sys_eth_hw_activate(1u << (3 - port));
	lan_egress_port_enable(ctrl, port, true);
}

STATIC void sgmii_poll_install(struct onu_control *ctrl, const uint8_t port, const uint32_t m)
{
	if (m == SGMII_NO_ANEG)
		ctrl->lan_port_sts_fct[port] = lan_phy_poll;
	else if (m < SGMII_SERDES_ANEG)
		ctrl->lan_port_sts_fct[port] = sgmii_sgmii_poll;
	else if (m == SGMII_SERDES_ANEG)
		ctrl->lan_port_sts_fct[port] = sgmii_serdes_poll;
	else
		ctrl->lan_port_sts_fct[port] = lan_phy_poll;
}

STATIC int sgmii_bringup(struct onu_control *ctrl, const uint8_t port, const bool fresh)
{
	const struct lan_port_cfg *cfg = &ctrl->lan_port_cfg[port];
	const uint8_t eidx = (uint8_t)(3 - port);

	sgmii_session_start();
	if (fresh) {
		sgmii_rate_sel = cfg->speed_mode ? cfg->speed_mode : LAN_MODE_SPEED_1000;
		sgmii_sync_miss = 0;
		sgmii_lane.bringups++;
		sgmii_look.phase = SGMII_LOOK_NONE;
		sgmii_look.open = false;					/* a port (re)configuration starts over */
		sgmii_autoneg_cache = (uint32_t)cfg->autoneg_mode;
		if (lan_wire751_mdio_get(port) == ONU_LAN_MDIO_ADDR_NULL)
			sgmii_poll_install(ctrl, port, sgmii_autoneg_cache);
	} else {
		if (cfg->speed_mode != LAN_MODE_SPEED_2500)
			return 0;
		if (cfg->mode != LAN_MODE_TBI_PHY)
			return 0;
		if (sgmii_autoneg_cache != SGMII_SERDES_ANEG)
			return 0;
		if (sgmii_rate_sel == LAN_MODE_SPEED_1000) {
			sgmii_rate_sel = LAN_MODE_SPEED_2500;
			ONU_DEBUG_WRN("SERDES: switch speed to 2500");
		} else if (sgmii_rate_sel == LAN_MODE_SPEED_2500) {
			sgmii_rate_sel = LAN_MODE_SPEED_1000;
			ONU_DEBUG_WRN("SERDES: switch speed to 1000");
		} else {
			return 0;
		}
		sgmii_lane.rate_switches++;
		sys_eth_hw_deactivate(SYS_ETH_DEACT_SGMII);
		sys_eth_hw_activate(SYS_ETH_ACT_SGMII);
	}
	(void)sys_eth_sgmii_data_rate_set(sgmii_rate_sel);
	onu_us_pause_lane_speed(sgmii_rate_sel == LAN_MODE_SPEED_2500);
	sgmii_aneg_try = 0;
	sgmii_serdes_init(ctrl, port);
	eim_sgmii_rxerr_count_enable();

	switch (sgmii_autoneg_cache) {
	case SGMII_MAC_ANEG:
	case SGMII_PHY_ANEG:
		eim_sgmii_autonegotiation_setup(sgmii_autoneg_cache);
		sgmii_lane.an = 1;
		eim_flow_ctrl_set(eidx, cfg->flow_control_mode ? cfg->flow_control_mode
							       : LAN_FLOW_CONTROL_MODE_NONE);
		break;
	case SGMII_SERDES_ANEG:
		eim_flow_ctrl_set(eidx, cfg->flow_control_mode);
		eim_serdes_autonegotiation_setup((uint32_t)cfg->duplex_mode,
						 onu_us_pause_page_flow((uint32_t)cfg->flow_control_mode));
		sgmii_lane.an = 1;
		break;
	default:
		if (cfg->mode == LAN_MODE_SGMII_SLOW || cfg->mode == LAN_MODE_SGMII_FAST)
			eim_sgmii_carrier_ext_set(0);
		else if (cfg->mode == LAN_MODE_TBI_MAC)
			eim_sgmii_carrier_ext_set(1);
		break;
	}
	return 0;
}

STATIC void sgmii_mode_swap(struct onu_control *ctrl, const uint8_t port, const uint32_t mode)
{
	const struct lan_port_cfg *cfg = &ctrl->lan_port_cfg[port];

	if (cfg->mode != LAN_MODE_TBI_PHY)
		return;
	eim_flow_ctrl_set((uint8_t)(3 - cfg->index), cfg->flow_control_mode ? cfg->flow_control_mode
									   : LAN_FLOW_CONTROL_MODE_NONE);
	sgmii_aneg_try = 0;
	if (mode == SGMII_MAC_ANEG) {
		ctrl->lan_port_sts_fct[port] = sgmii_sgmii_poll;
		eim_sgmii_autonegotiation_setup(SGMII_MAC_ANEG);
		sgmii_lane.an = 1;
		sgmii_lane.sgmii_swaps++;
		sgmii_autoneg_cache = SGMII_MAC_ANEG;
	} else if (mode == SGMII_SERDES_ANEG) {
		ctrl->lan_port_sts_fct[port] = sgmii_serdes_poll;
		eim_serdes_autonegotiation_setup((uint32_t)cfg->duplex_mode,
						 onu_us_pause_page_flow((uint32_t)cfg->flow_control_mode));
		sgmii_lane.an = 1;
		sgmii_lane.sgmii_swaps++;
		sgmii_autoneg_cache = SGMII_SERDES_ANEG;
	} else {
		return;								/* no restart */
	}
	eim_sgmii_autoneg_restart();
}

STATIC enum onu_errorcode sgmii_sgmii_poll(struct onu_control *ctrl, const uint8_t port)
{
	struct lan_link_status st = { 0, (enum lan_mode_duplex)3, (enum lan_mode_speed)6 };
	uint16_t page = 0;
	int sync;

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_status_update_with_aneg", 1091, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (sgmii_lane_sync(ctrl, port, &sync))
		return ONU_STATUS_OK;						/* nothing committed */
	if (sync == 0) {
		if (eim_sgmii_rxaneg_get(&page) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;
		sgmii_lane.an_pages++;
		if (!sgmii_session.paged)
			sgmii_session.first_try = 1;				/* the SGMII poll: no tries */
		sgmii_session.paged = true;
		ONU_DEBUG_WRN("SGMII: rxaneg %04X", page);
		if (page == 0x4001 || !(page & 1)) {
			sgmii_mode_swap(ctrl, port, SGMII_SERDES_ANEG);
		} else {
			st.up = 1;
			switch ((page >> 10) & 3) {
			case 0: st.speed = LAN_MODE_SPEED_10; break;
			case 1: st.speed = LAN_MODE_SPEED_100; break;
			case 2: st.speed = LAN_MODE_SPEED_1000; break;
			default: st.up = 0; st.speed = (enum lan_mode_speed)6; goto commit;
			}
			st.duplex = (page & 0x1000) ? LAN_PHY_MODE_DUPLEX_FULL : LAN_PHY_MODE_DUPLEX_HALF;
		}
	}
commit:
	sgmii_status_commit(ctrl, port, &st);
	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode sgmii_serdes_poll(struct onu_control *ctrl, const uint8_t port)
{
	struct lan_link_status st = { 0, (enum lan_mode_duplex)0, LAN_MODE_SPEED_1000 };
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t cfg_flow, cfg_duplex, fl, ps1, ps2;
	uint16_t page = 0;
	uint8_t t;
	int sync;
	bool resume = false;
	bool no_page = false;

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_status_update_serdes_aneg", 1182, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	cfg_flow = (uint32_t)ctrl->lan_port_cfg[port].flow_control_mode;
	cfg_duplex = (uint32_t)ctrl->lan_port_cfg[port].duplex_mode;

	if (sgmii_lane_sync(ctrl, port, &sync))
		return ONU_STATUS_OK;						/* nothing committed */
	if (sync != 0) {							/* NOT synced */
		uint8_t n;

		ONU_DEBUG_WRN("SERDES: sync timeout %d", sgmii_sync_miss);	/* the value BEFORE the increment */
		n = (uint8_t)(sgmii_sync_miss + 1);
		sgmii_sync_miss = n;
		if (sgmii_aneg_try != 0) {
			sgmii_aneg_try = 0;
			if (n == 0) {						/* unreachable on this code — kept */
				eim_sgmii_autoneg_enable(1);
				sgmii_lane.an = 1;
				n = sgmii_sync_miss;
			}
		}
		if (n >= 9) {
			sgmii_lane.rekicks++;
			(void)sgmii_bringup(ctrl, port, false);
			sgmii_sync_miss = 0;
		}
		goto commit;							/* st = {0,0,4} */
	}

	t = sgmii_aneg_try;
	if (sgmii_look.tick && (t >= 5 || eim_sgmii_rxaneg_get(&page) != ONU_STATUS_OK)) {
		if (!sgmii_fallback_resume(ctrl, port))
			return ONU_STATUS_ERR;					/* NO commit, as 7.5.1's -1 paths */
		resume = true;
	}
	sgmii_sync_miss = 0;
	if (resume) {
		/* B65, a look: the session's decision, below (a look counts no try) */
	} else if (sgmii_look.tick) {
		sgmii_lane.an_pages++;
		if (!sgmii_session.paged) {
			sgmii_session.first_try = (uint8_t)(t + 1);		/* the try this look pre-empted */
			sgmii_session.first_look = true;
		}
		sgmii_session.paged = true;
		sgmii_lane.by_fallback = 0;
		ONU_DEBUG_WRN("SERDES: rxaneg %04X", page);
	} else if (t < 5) {
		sgmii_aneg_try = (uint8_t)(t + 1);
		ONU_DEBUG_WRN("SERDES: \taneg timeout %d", t + 1);
		if (eim_sgmii_rxaneg_get(&page) != ONU_STATUS_OK) {
			if (!sgmii_fallback_resume(ctrl, port))
				return ONU_STATUS_ERR;
			resume = true;						/* the try is counted all the same */
		} else {
			sgmii_lane.an_pages++;
			if (!sgmii_session.paged)
				sgmii_session.first_try = (uint8_t)(t + 1);	/* the try that read it, 1..5 */
			sgmii_session.paged = true;
			sgmii_lane.by_fallback = 0;
			ONU_DEBUG_WRN("SERDES: rxaneg %04X", page);
		}
	} else if (t == 5) {
		eim_sgmii_autoneg_enable(0);
		sgmii_lane.an = 0;
		sgmii_lane.an_fallbacks++;
		sgmii_lane.by_fallback = 1;
		sgmii_session.fallback = true;
		page = 0x4020;
		no_page = true;
		ONU_DEBUG_WRN("SERDES: fallback rxaneg %04X", page);
	} else {
		return ONU_STATUS_ERR;
	}

	if (resume) {
		sgmii_lane.fallback_resumes++;
		page = 0x4020;
		no_page = true;
	} else {
		sgmii_aneg_try = 6;
	}
	if (page & 1) {
		sgmii_mode_swap(ctrl, port, SGMII_MAC_ANEG);
		goto commit;							/* st = {0,0,4}, ret 0 */
	}
	st.speed = sgmii_rate_sel;
	st.up = 1;
	ps1 = (page >> 7) & 1;
	ps2 = (page >> 8) & 1;
	fl = cfg_flow;
	if (cfg_flow == 2)
		fl = (ps1 && ps2) ? 2 : 4;
	else if (cfg_flow < 2)
		fl = ps1 ? 3 : (ps2 ? 1 : 4);
	else if (cfg_flow == 3)
		fl = ps1 ? 3 : 4;
	if (!(page & 0x60)) {
		ret = ONU_STATUS_ERR;
		goto commit;
	}
	st.duplex = (page & 0x20) ? LAN_PHY_MODE_DUPLEX_FULL : LAN_PHY_MODE_DUPLEX_HALF;
	if (cfg_duplex != 0 && (uint32_t)st.duplex != cfg_duplex) {
		ret = ONU_STATUS_ERR;
		goto commit;
	}
	if (no_page)
		fl = onu_us_pause_unasked_flow(fl);
	else
		fl = onu_us_pause_resolve(cfg_flow, ps1, fl);
	onu_us_pause_link(no_page, page, fl);
	eim_flow_ctrl_set((uint8_t)(3 - port), fl);
	ret = ONU_STATUS_OK;
commit:
	sgmii_status_commit(ctrl, port, &st);
	return ret;
}

void lan_host_lane_get(const struct onu_control *ctrl, struct lan_host_lane *out)
{
	uint8_t p;

	memset(out, 0, sizeof(*out));
	out->port = -1;
	for (p = 0; p < ONU_GPE_MAX_ETH_UNI && out->port < 0; p++) {
		if (ctrl->lan_port_sts_fct[p] == sgmii_serdes_poll)
			out->poll = LAN_HOST_LANE_SERDES;
		else if (ctrl->lan_port_sts_fct[p] == sgmii_sgmii_poll)
			out->poll = LAN_HOST_LANE_SGMII;
		else
			continue;
		out->port = (int8_t)p;
	}
	for (p = 0; p < ONU_GPE_MAX_ETH_UNI && out->port < 0; p++)
		if (ctrl->lan_port_sts_fct[p] == lan_phy_poll && lan_wire751_mdio_get(p) == ONU_LAN_MDIO_ADDR_NULL) {
			out->poll = LAN_HOST_LANE_FIXED;
			out->port = (int8_t)p;
		}
	out->speed = (uint8_t)sgmii_rate_sel;
	out->an = sgmii_lane.an;
	out->in_sync = sgmii_lane.in_sync;
	out->decision = out->poll != LAN_HOST_LANE_SERDES ? LAN_HOST_LANE_DEC_NONE
		      : sgmii_aneg_try < 6 ? LAN_HOST_LANE_DEC_PENDING
		      : sgmii_lane.by_fallback ? LAN_HOST_LANE_DEC_FALLBACK : LAN_HOST_LANE_DEC_PAGE;
	out->polls = sgmii_lane.polls;
	out->sync_losses = sgmii_lane.sync_losses;
	out->rekicks = sgmii_lane.rekicks;
	out->rate_switches = sgmii_lane.rate_switches;
	out->bringups = sgmii_lane.bringups;
	out->an_pages = sgmii_lane.an_pages;
	out->an_fallbacks = sgmii_lane.an_fallbacks;
	out->sgmii_swaps = sgmii_lane.sgmii_swaps;
	out->fallback_resumes = sgmii_lane.fallback_resumes;
	out->an_first_try = sgmii_session.first_try;
	out->an_first_look = sgmii_session.first_look;
	out->link = out->port < 0 ? -1 : ctrl->lan_link_status[out->port].up == 1;
	out->look = sgmii_look.phase;
	out->looks = sgmii_lane.looks;
	for (p = 0; p < LAN_HOST_LANE_GONE_N; p++) {
		out->loss_gone[p] = sgmii_lane.loss_gone[p];
		out->loss_gone_ms[p] = p ? (uint16_t)(out->loss_gone_ms[p - 1] + sgmii_look_confirm_ms[p - 1]) : 0;
	}
	for (p = 0; p < 3; p++)
		out->loss_down[p] = sgmii_lane.loss_down[p];
	out->loss_down_open = sgmii_look.open;
	out->rx_code_errors = sgmii_lane.rx_code_errors;
	out->rx_code_errors_full = sgmii_lane.rx_code_errors_full;
}

int lan_poll_look_port(struct onu_control *ctrl)
{
	const uint8_t p = sgmii_look.port;

	sgmii_look.regular = !sgmii_look.next;
	if (sgmii_look.regular)
		return LAN_POLL_REGULAR;
	sgmii_look.next = false;
	if (sgmii_look.phase == SGMII_LOOK_NONE || p >= ONU_GPE_MAX_ETH_UNI || !ctrl->lan_port_en_status[p] ||
	    (ctrl->lan_port_sts_fct[p] != sgmii_serdes_poll && ctrl->lan_port_sts_fct[p] != sgmii_sgmii_poll)) {
		sgmii_look.phase = SGMII_LOOK_NONE;
		return LAN_POLL_NONE;
	}
	return p;
}

/* ... the look's own call is marked while the timer holds the port's lock (a port ioctl's poll, under the same lock,
   is never taken for a look) ... */
void lan_poll_look_mark(const bool on)
{
	sgmii_look.tick = on;
}

uint32_t lan_poll_next_ms(void)
{
	const unsigned long now = jiffies;
	uint32_t d = 0;

	if (sgmii_look.regular)
		sgmii_look.grid_due = now + msecs_to_jiffies(ONU_TIMER_LAN_PORT_POLL_VALUE);
	if (sgmii_look.phase == SGMII_LOOK_CONFIRM)
		d = sgmii_look_confirm_ms[sgmii_look.step];
	else if (sgmii_look.phase == SGMII_LOOK_DOWN && sgmii_look.step < SGMII_LOOK_DOWN_N)
		d = SGMII_LOOK_DOWN_MS;
	else if (sgmii_look.phase == SGMII_LOOK_DOWN)
		sgmii_look.phase = SGMII_LOOK_NONE;		/* 10 s of looks: the regular poll alone from here */
	sgmii_look.next = d && time_before(now + msecs_to_jiffies(d), sgmii_look.grid_due);
	if (sgmii_look.next)
		return d;
	if (sgmii_look.regular)
		return ONU_TIMER_LAN_PORT_POLL_VALUE;
	return time_before(now, sgmii_look.grid_due) ? jiffies_to_msecs(sgmii_look.grid_due - now) : 0;
}

STATIC enum onu_errorcode lan_phy_poll(struct onu_control *ctrl, const uint8_t port)
{
	static const uint32_t clk_tab[4] = { 1, 2, 4, 8 };
	struct lan_link_status st = { 0, (enum lan_mode_duplex)3, (enum lan_mode_speed)6 };
	const uint8_t eidx = (uint8_t)(3 - port);
	int err = 0;
	int8_t mdio;
	uint8_t en;

	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_link_status_update", 377, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (lan_xmii_idx[port] == -1)
		return LAN_STATUS_NOT_INITIALIZED;
	mdio = (int8_t)lan_wire751_mdio_get(port);
	en = ctrl->lan_port_en_status[port] ? 1 : 0;

	if (mdio == -1) {
		st.up = en;
		st.duplex = ctrl->lan_port_cfg[port].duplex_mode;
		st.speed = ctrl->lan_port_cfg[port].speed_mode;
	} else if (en) {
		bool ape = false;
		uint32_t s = 0;

		_onu_lock_get(&ctrl->mdio_lock, "&ctrl->mdio_lock");
		if (eim_phy_autopoll_enable_get(eidx, &ape) != 0 || !ape ||
		    eim_phy_autopoll_status_get(eidx, &s) != 0) {
			onu_lock_release(&ctrl->mdio_lock);
			err = -1;
		} else {
			if ((s & 0x60) == 0x60) {
				static const enum lan_mode_speed sp[4] = {
					LAN_MODE_SPEED_10, LAN_MODE_SPEED_100,
					LAN_MODE_SPEED_1000, LAN_MODE_SPEED_AUTO };

				st.up = 1;
				st.speed = sp[(s >> 3) & 3];
				st.duplex = (s & 4) ? LAN_PHY_MODE_DUPLEX_FULL : LAN_PHY_MODE_DUPLEX_HALF;
			}
			onu_lock_release(&ctrl->mdio_lock);
		}
	}
	if (st.up == 0 && ctrl->lan_force_link[port]) {
		st.up = 1;
		st.duplex = (enum lan_mode_duplex)3;
		st.speed = (enum lan_mode_speed)6;
	} else if (err) {
		return ONU_STATUS_ERR;
	}
	if (memcmp(&ctrl->lan_link_status[port], &st, sizeof(st)) == 0)
		return ONU_STATUS_OK;
	if (ctrl->lan_link_status[port].up != st.up && lan_link_change_fct[port]) {
		const uint32_t m = clk_tab[3 - port];

		sys_eth_hw_clk_disable(m);
		(void)lan_link_change_fct[port](ctrl, port, &st);
		sys_eth_hw_clk_enable(m);
	}
	lan_egress_port_enable(ctrl, port, st.up != 0);
	ctrl->lan_link_status[port] = st;
	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode lan_port_worker_tail(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	ctrl->lan_port_en_status[port] = enable;
	ctrl->lan_port_cfg[port].uni_port_en = enable;
	if (enable)
		lan_loop_det_latch_clear(port);
	if (ctrl->ploam_fsm_enable)
		return onu_lan_status_update(ctrl, port);
	return ONU_STATUS_OK;
}

STATIC int sgmii_hw_enable(struct onu_control *ctrl, const uint8_t port, const bool enable)
{
	if (port >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_hw_enable", 1449, "pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (enable) {
		ONU_DEBUG_WRN("phyLAN(%u) sgmii_hw_%s", port, "enable");
		sys_eth_hw_activate(SYS_ETH_ACT_SGMII);
		if (ctrl->lan_port_en_status[port])
			return 0;
		return sgmii_bringup(ctrl, port, true);
	}
	ONU_DEBUG_WRN("phyLAN(%u) sgmii_hw_%s", port, "disable");
	sys_eth_hw_deactivate(1u << (3 - port));
	sys_eth_hw_deactivate(SYS_ETH_DEACT_SGMII);
	return 0;
}

STATIC int lan_port_en(struct onu_control *ctrl, const uint8_t port_num, const bool enable)
{
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - port_num);
	const char *what = enable ? "enable" : "disable";
	int8_t mdio;
	int ret;

	if (port_num >= ONU_GPE_MAX_ETH_UNI)
		return -1;
	ONU_DEBUG_WRN("LAN(%u) port_%s", port_num, what);
	_onu_lock_get(&ctrl->lan_lock[port_num], "&lan_port->lock");

	if (!enable && ctrl->lan_port_cfg[port_num].mode != LAN_MODE_OFF) {
		ret = lan_port_loops_clear(ctrl, port_num);
		if (ret != ONU_STATUS_OK)
			goto release;
	}

	if (lan_pwr_down_fct[port_num]) {
		mdio = (int8_t)lan_wire751_mdio_get(port_num);
		ONU_DEBUG_WRN("LAN(%u) port_phy_%s", port_num, what);
		ret = lan_pwr_down_fct[port_num](ctrl, mdio, !enable);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("LAN(%u) phy %s failed", port_num, what);
			goto release;
		}
	}

	iqm_iqueue_enable_set(lane, enable);

	if (enable) {
		ret = lan_hw_enable_fct[port_num] ?
			lan_hw_enable_fct[port_num](ctrl, port_num, true) : 0;
		mdio = (int8_t)lan_wire751_mdio_get(port_num);
		if (mdio != -1 && lan_phy_init(ctrl, port_num, mdio) != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("LAN(%u) updating phy settings failed", port_num);
			ret = -1;
			goto release;
		}
		eim_phy_autopoll_enable_set(lane, true);
	} else {
		eim_phy_autopoll_enable_set(lane, false);
		lan_egress_port_enable(ctrl, port_num, false);
		onu_udelay(3300);
		ret = lan_hw_enable_fct[port_num] ?
			lan_hw_enable_fct[port_num](ctrl, port_num, false) : 0;
	}
	if (ret == 0)
		ret = lan_port_worker_tail(ctrl, port_num, enable);

release:
	onu_lock_release(&ctrl->lan_lock[port_num]);
	return ret;
}

STATIC enum onu_errorcode sgmii_config_set(struct onu_control *const ctrl,
					   const struct lan_port_cfg *in)
{
	enum gpe_arb_mode arb_mode;
	const uint8_t lane = (uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index);

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("sgmii_config_set", 1478, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* MA5671A -6006 fix: accept 7.5.1 TBI modes (14/15) as well as the
	   4.5.0 SGMII_SLOW/FAST (3/4). Clause-37 SERDES autoneg is now ENABLED
	   (tbi[0x10]=0x37 + RANEG restart in sgmii_serdes_init, advertising 0x1E0)
	   — required for lct0 packet RX; forced-off 0x33 caused SSDERR. */
	if (in->mode != LAN_MODE_SGMII_SLOW && in->mode != LAN_MODE_SGMII_FAST &&
	    in->mode != LAN_MODE_TBI_MAC && in->mode != LAN_MODE_TBI_PHY)
		return LAN_STATUS_NO_SUPPORT;

	if (in->mode == LAN_MODE_SGMII_FAST && in->speed_mode != LAN_MODE_SPEED_2500)
		return LAN_STATUS_NO_SUPPORT;
	if (in->speed_mode == LAN_MODE_SPEED_2500 && lane != 3)
		return LAN_STATUS_NO_SUPPORT;
	if (in->mode == LAN_MODE_TBI_PHY && (uint32_t)in->autoneg_mode == SGMII_NO_ANEG)
		return LAN_STATUS_NO_SUPPORT;

	lan_xmii_idx[in->index] = 0;

	lan_hw_enable_fct[in->index] = sgmii_hw_enable;
	lan_pwr_down_fct[in->index] = phy_pwr_down_set;
	lan_port_en(ctrl, in->index, false);

	arb_mode = gpearb_mode_get();
	if (in->speed_mode == LAN_MODE_SPEED_2500) {
		if (arb_mode != ARB_MODE_GIG2_5)
			gpearb_mode_set(ARB_MODE_GIG2_5);
	} else if (arb_mode != ARB_MODE_DEFAULT) {
		gpearb_mode_set(ARB_MODE_DEFAULT);
	}

	eim_duplex_mode_set(lane, in->duplex_mode);
	eim_flow_ctrl_set(lane, in->flow_control_mode);
	eim_speed_mode_set(lane, in->speed_mode);
	eim_fcs_enable(lane, true);

	sys_eth_sgmii_data_rate_set(in->speed_mode == LAN_MODE_SPEED_AUTO ?
							LAN_MODE_SPEED_1000 :
							in->speed_mode);

	eim_gmii_mode_set(lane, in->speed_mode == LAN_MODE_SPEED_2500 ?
					EIM_GMII_MODE_GMII_2500 :
					EIM_GMII_MODE_AUTO);

	ctrl->lan_port_en_fct[in->index] = lan_port_en;
	lan_link_change_fct[in->index] = sgmii_link_change;
	if (lan_wire751_mdio_get(in->index) != ONU_LAN_MDIO_ADDR_NULL)
		ctrl->lan_port_sts_fct[in->index] = lan_phy_poll;
	else
		sgmii_poll_install(ctrl, in->index, (uint32_t)in->autoneg_mode);


	return ONU_STATUS_OK;
}
#endif

STATIC lan_mode_set_t lan_port_config_set_select(const uint32_t gmux_mode,
						  const enum lan_mode_interface mode)
{
	switch (gmux_mode) {
	case GMAC_GPHY0_GMII:
	case GMAC_GPHY1_GMII:
		if (mode == LAN_MODE_GPHY)
			return gphy_config_set;
		return (mode == LAN_MODE_EPHY) ? fephy_config_set : NULL;
	case GMAC_GPHY0_MII2:
	case GMAC_GPHY1_MII2:
		return (mode == LAN_MODE_EPHY) ? fephy_config_set : NULL;
#if ONU_GPE_MAX_ETH_UNI >= 4
	case GMAC_SGMII:
		if (mode == LAN_MODE_SGMII_SLOW || mode == LAN_MODE_SGMII_FAST ||
		    mode == LAN_MODE_TBI_MAC || mode == LAN_MODE_TBI_PHY)
			return sgmii_config_set;
		return NULL;
#endif
	case GMAC_xMII0:
	case GMAC_xMII1:
		if (mode >= LAN_MODE_RGMII_MAC && mode <= LAN_MODE_RMII_PHY)
			return rxmii_config_set;
#if ONU_GPE_MAX_ETH_UNI >= 3
		if (mode >= LAN_MODE_GMII_MAC && mode <= LAN_MODE_TMII_PHY)
			return xmii_config_set;
#endif
		return NULL;
	default:
		return NULL;
	}
}

static int32_t lan_wire751_mdio_shadow[ONU_GPE_MAX_ETH_UNI];
static uint32_t lan_wire751_inv_shadow[ONU_GPE_MAX_ETH_UNI][2];

STATIC void lan_port_cfg_store(struct onu_control *ctrl, const struct lan_port_cfg *param,
			       const int32_t mdio_dev_addr, const uint32_t invtx,
			       const uint32_t invrx)
{
	memcpy(&ctrl->lan_port_cfg[param->index], param, sizeof(struct lan_port_cfg));
	lan_wire751_mdio_shadow[param->index] = mdio_dev_addr;
	lan_wire751_inv_shadow[param->index][0] = invtx;
	lan_wire751_inv_shadow[param->index][1] = invrx;
#if ONU_GPE_MAX_ETH_UNI >= 4
	sgmii_polarity_set((uint8_t)param->index, (uint8_t)invtx, (uint8_t)invrx);
#endif
}

/** The lan_port_cfg_set function is used to provide basic configurations of
   per-port functionality of the Ethernet interface hardware module.
*/

enum onu_errorcode lan_port_cfg_set(struct onu_device *p_dev,
				    const struct lan_port_cfg *param,
				    const int32_t mdio_dev_addr,
				    const uint32_t invtx, const uint32_t invrx)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	lan_mode_set_t config_set;
	struct lan_port_cfg port_cfg_curr;

	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1653, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (mdio_dev_addr > 31) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1654, "in->mdio_dev_addr > 31");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->gmux_mode >= 7) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1655, "in->gmux_mode > LAN_MODE_GMUX_XMII1");
		return ONU751_VALUE_RANGE_ERR;
	}
	if ((uint32_t)param->mode > LAN_MODE_TBI_PHY) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1656, "in->mode > LAN_MODE_TBI_AUTODETECT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->speed_mode > LAN_MODE_SPEED_2500) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1657, "in->speed_mode > LAN_MODE_SPEED_2500");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->duplex_mode > LAN_PHY_MODE_DUPLEX_HALF) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1658, "in->duplex_mode > LAN_PHY_MODE_DUPLEX_HALF");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->flow_control_mode > LAN_FLOW_CONTROL_MODE_NONE) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1659, "in->flow_control_mode > LAN_FLOW_CONTROL_MODE_NONE");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->speed_mode == LAN_MODE_SPEED_AUTO &&
	    param->duplex_mode != LAN_PHY_MODE_DUPLEX_AUTO) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1661, "in->speed_mode == LAN_MODE_SPEED_AUTO && in->duplex_mode != LAN_PHY_MODE_DUPLEX_AUTO");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO &&
	    param->speed_mode != LAN_MODE_SPEED_AUTO) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1663, "in->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO && in->speed_mode != LAN_MODE_SPEED_AUTO");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->max_frame_size > ONU_GPE_MAX_ETHERNET_FRAME_LENGTH) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_set", 1673, "hw_max_frame_size > ONU_GPE_MAX_ETHERNET_FRAME_LENGTH");
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(&port_cfg_curr, &ctrl->lan_port_cfg[param->index],
		sizeof(struct lan_port_cfg));

	if (param->mode == LAN_MODE_OFF) {
		if (ctrl->lan_port_en_fct[param->index] == NULL)
			return LAN_STATUS_NOT_INITIALIZED;
		ret = ctrl->lan_port_en_fct[param->index](ctrl, param->index, false);
		if ((int32_t)ret < 0)
			return ret;
		if (port_cfg_curr.mode != LAN_MODE_OFF) {
			uint32_t ev[2];

			ev[0] = param->index;
			ev[1] = 0u;
			if (event_add(ctrl, ONU_EVENT_LAN_PORT_INIT, &ev[0], sizeof(ev)) != 0)
				ONU_DEBUG_ERR("LAN(%d) port init event add failed!", param->index);
		}
		lan_port_cfg_store(ctrl, param, mdio_dev_addr, invtx, invrx);
		return ret;
	}

	{
		enum gmac_mux_mode cur_mux, other_mux;
		uint8_t i2;

		sys_eth_gmac_mux_get((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 -
					       param->index), &cur_mux);
		for (i2 = 0; i2 < ONU_GPE_MAX_ETH_UNI; i2++) {
			if (i2 == param->index)
				continue;
			sys_eth_gmac_mux_get((uint8_t)(ONU_GPE_MAX_ETH_UNI -
						       1 - i2), &other_mux);
			if (other_mux != (enum gmac_mux_mode)param->gmux_mode)
				continue;
			if (ctrl->lan_port_cfg[i2].mode != LAN_MODE_OFF)
				return LAN_STATUS_CONFIG_CONFLICT;
			sys_eth_gmac_mux_set((uint8_t)(ONU_GPE_MAX_ETH_UNI -
						       1 - i2), cur_mux);
			break;
		}
	}

	port_cfg_curr.max_frame_size = param->max_frame_size;
	config_set = lan_port_config_set_select(param->gmux_mode, param->mode);
	if (config_set == NULL)
		return LAN_STATUS_NO_SUPPORT;
	if (memcmp(&port_cfg_curr, param, sizeof(struct lan_port_cfg)) != 0 ||
	    lan_wire751_mdio_shadow[param->index] != mdio_dev_addr ||
	    lan_wire751_inv_shadow[param->index][0] != invtx ||
	    lan_wire751_inv_shadow[param->index][1] != invrx) {
		lan_port_cfg_store(ctrl, param, mdio_dev_addr, invtx, invrx);
		sys_eth_gmac_mux_set((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
				     (enum gmac_mux_mode)param->gmux_mode);
		if (mdio_dev_addr != ONU_LAN_MDIO_ADDR_NULL) {
			eim_gphy_cfg_addr_set((uint8_t)param->gmux_mode, (uint8_t)mdio_dev_addr);
			eim_phy_addr_set((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
					 (uint8_t)mdio_dev_addr);
		}

		ret = config_set(ctrl, param);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("LAN(%u) config set failed", param->index);
			return ret;
		}

		if (param->uni_port_en) {
			uint32_t ovfl;
			if (is_falcon_chip_a1x())
				ovfl = EIM_EIM_IER_A1X_LAN_IG_OVFL_0_EN
					<< (ONU_GPE_MAX_ETH_UNI - 1 - param->index);
			else
				ovfl = EIM_EIM_IER_A2X_LAN_IG_OVFL_0_EN
					<< (ONU_GPE_MAX_ETH_UNI - 1 - param->index);
			eim_central_interrupt_enable_set (0x0, ovfl);
		}
		if (ctrl->lan_port_en_fct[param->index] != NULL)
			ret = ctrl->lan_port_en_fct[param->index](ctrl,
				param->index, param->uni_port_en);
	}

	if (eim_mac_frame_length_get() < param->max_frame_size)
		eim_mac_frame_length_set(param->max_frame_size);

	eim_mac_jumbo_enable((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
			     true);

	ictrll_max_size_pdu_type0_set(
		(uint16_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
		param->max_frame_size);
	ctrl->lan_port_cfg[param->index].max_frame_size =
						param->max_frame_size;

	if (port_cfg_curr.mode == LAN_MODE_OFF) {
		uint32_t ev[2];

		ev[0] = param->index;
		ev[1] = 1u;
		if (event_add(ctrl, ONU_EVENT_LAN_PORT_INIT, &ev[0], sizeof(ev)) != 0)
			ONU_DEBUG_ERR("LAN(%d) port init event add failed!", param->index);
	}

	return ret;
}

/** Hardware programming details: See lan_port_cfg_set.
*/
enum onu_errorcode lan_port_cfg_get(struct onu_device *p_dev,
				    const struct lan_port_index *in,
				    struct lan_port_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_cfg_get", 1804, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(	out, &ctrl->lan_port_cfg[in->index],
		sizeof(struct lan_port_cfg));

	return ONU_STATUS_OK;
}

static int32_t lan_wire751_mdio_shadow[ONU_GPE_MAX_ETH_UNI];
static uint32_t lan_wire751_inv_shadow[ONU_GPE_MAX_ETH_UNI][2];

int32_t lan_wire751_mdio_get(const uint8_t port)
{
	if (port >= ONU_GPE_MAX_ETH_UNI)
		return ONU_LAN_MDIO_ADDR_NULL;
	return lan_wire751_mdio_shadow[port];
}

enum onu_errorcode lan_port_cfg_set_751(struct onu_device *p_dev,
					const struct lan_port_cfg_751 *param)
{
	struct lan_port_cfg cfg;
	enum onu_errorcode ret;

	memset(&cfg, 0, sizeof(cfg));
	cfg.index = param->index;
	cfg.uni_port_en = param->uni_port_en;
	cfg.mode = (enum lan_mode_interface)param->mode;
	cfg.duplex_mode = (enum lan_mode_duplex)param->duplex_mode;
	cfg.flow_control_mode =
		(enum lan_mode_flow_control)param->flow_control_mode;
	cfg.speed_mode = (enum lan_mode_speed)param->speed_mode;
	cfg.tx_clk_dly = param->tx_clk_dly;
	cfg.rx_clk_dly = param->rx_clk_dly;
	cfg.max_frame_size = param->max_frame_size;
	cfg.lpi_enable = param->lpi_enable;
	cfg.autoneg_mode = (enum sgmii_autoneg_mode)param->autoneg_mode;
	cfg.gmux_mode = param->gmux_mode;

	ret = lan_port_cfg_set(p_dev, &cfg, param->mdio_dev_addr,
			       param->invtx, param->invrx);
	return ret;
}

enum onu_errorcode lan_port_cfg_get_751(struct onu_device *p_dev,
					const struct lan_port_index *in,
					struct lan_port_cfg_751 *out)
{
	struct lan_port_cfg cfg;
	enum onu_errorcode ret;

	memset(&cfg, 0, sizeof(cfg));
	ret = lan_port_cfg_get(p_dev, in, &cfg);
	if (ret != (enum onu_errorcode)ONU_STATUS_OK)
		return ret;

	memset(out, 0, sizeof(*out));
	out->index = cfg.index;
	out->uni_port_en = cfg.uni_port_en;
	out->mdio_dev_addr = lan_wire751_mdio_shadow[in->index];
	out->gmux_mode = cfg.gmux_mode;
	out->mode = (uint32_t)cfg.mode;
	out->duplex_mode = (uint32_t)cfg.duplex_mode;
	out->flow_control_mode = (uint32_t)cfg.flow_control_mode;
	out->speed_mode = (uint32_t)cfg.speed_mode;
	out->tx_clk_dly = cfg.tx_clk_dly;
	out->rx_clk_dly = cfg.rx_clk_dly;
	out->max_frame_size = cfg.max_frame_size;
	out->lpi_enable = cfg.lpi_enable;
	out->autoneg_mode = (uint32_t)cfg.autoneg_mode;
	out->invtx = lan_wire751_inv_shadow[in->index][0];
	out->invrx = lan_wire751_inv_shadow[in->index][1];

	return ONU_STATUS_OK;
}

enum onu_errorcode lan_cfg_set_751(struct onu_device *p_dev,
				   const struct lan_cfg_751 *in)
{
	return lan_cfg_set(p_dev, in);
}

enum onu_errorcode lan_cfg_get_751(struct onu_device *p_dev, struct lan_cfg_751 *out)
{
	struct lan_cfg cfg;
	enum onu_errorcode ret;

	memset(&cfg, 0, sizeof(cfg));
	ret = lan_cfg_get(p_dev, &cfg);				/* keeps the -6012 not-initialised gate */
	if (ret != ONU_STATUS_OK)
		return ret;

	out->fw_mode = lan_wire751_fw_mode;
	out->mdio_data_rate = (uint32_t)cfg.mdio_data_rate;
	out->mdio_short_preamble_en = cfg.mdio_short_preamble_en;
	out->mdio_en = cfg.mdio_en;
	return ONU_STATUS_OK;
}

/** The lan_port_enable function is used to enable a single UNI port.
*/

/** Hardware Programming Details
   - index: select one of the UNI ports (0 to 3)
*/
enum onu_errorcode lan_port_enable(struct onu_device *p_dev,
				   const struct lan_port_index *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t ovfl;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_enable", 1821, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get() ||
	    ctrl->lan_port_en_fct[param->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;
	if (is_falcon_chip_a1x())
		ovfl = EIM_EIM_IER_A1X_LAN_IG_OVFL_0_EN << (ONU_GPE_MAX_ETH_UNI - 1 - param->index);
	else
		ovfl = EIM_EIM_IER_A2X_LAN_IG_OVFL_0_EN << (ONU_GPE_MAX_ETH_UNI - 1 - param->index);
	eim_central_interrupt_enable_set (0x0, ovfl);

	if (ctrl->lan_port_en_fct[param->index](ctrl, param->index,
						true) != 0)
		return LAN_STATUS_ERR;
	return ONU_STATUS_OK;
}

/** The lan_port_disable function is used to disable a single UNI port.
*/

/** Hardware Programming Details
   - index: select one of the UNI ports (0 to 3)
*/
enum onu_errorcode lan_port_disable(struct onu_device *p_dev,
				    const struct lan_port_index *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_disable", 1844, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get() ||
	    ctrl->lan_port_en_fct[param->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_en_fct[param->index](ctrl, param->index,
						false) != 0)
		return LAN_STATUS_ERR;
	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode lan_loop_support_get(	enum lan_mode_interface mode,
						bool *phy, bool *mac, bool *mii,
						bool *sgmii)
{
	*phy   = true;
	*mac   = true;
	*mii   = false;
	*sgmii = false;

	switch (mode) {
	case LAN_MODE_GPHY:
	case LAN_MODE_EPHY:
		break;
	case LAN_MODE_RMII_PHY:
	case LAN_MODE_GMII_PHY:
	case LAN_MODE_MII_PHY:
	case LAN_MODE_TMII_PHY:
		*mii = true;
		break;
	case LAN_MODE_SGMII_SLOW:
	case LAN_MODE_SGMII_FAST:
	case LAN_MODE_TBI_MAC:
	case LAN_MODE_TBI_PHY:
		*sgmii = true;
		*phy   = false;
		break;
	case LAN_MODE_RGMII_MAC:
	case LAN_MODE_RMII_MAC:
	case LAN_MODE_GMII_MAC:
	case LAN_MODE_MII_MAC:
	case LAN_MODE_TMII_MAC:
		*phy = false;
		break;
	case LAN_MODE_OFF:
	default:
		return LAN_STATUS_NOT_INITIALIZED;
	}

	return ONU_STATUS_OK;
}

struct onu_portmap { uint8_t cnt_lport; uint8_t map[11]; };
extern struct onu_portmap onu_lport2pport;

STATIC enum onu_errorcode lan_port_ingress_loop_enable(struct onu_control *ctrl,
						       const uint32_t index,
						       const uint32_t en)
{
	struct gpe_table_entry lpe;
	enum onu_errorcode lret;
	unsigned long flags = 0;

	memset(&lpe, 0, sizeof(lpe));
	lpe.id       = ONU_GPE_LAN_PORT_TABLE_ID;
	lpe.instance = ONU_GPE_ALL_PE_MASK;
	lpe.index    = index;

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);

	lret = gpe_table_entry_intresp(ctrl, &lpe, ONU_GPE_COP_GET);
	if (lret != ONU_STATUS_OK) {
		onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
		ONU_DEBUG_ERR("LAN(%d) port ingress loop set failed!", index);
		return lret;
	}

	lpe.data.message.data[3] &= ~(1u << 29);
	if (en)
		lpe.data.message.data[3] |= (1u << 29);

	lret = gpe_table_entry_intcmd(ctrl, &lpe, ONU_GPE_COP_SET);

	onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
	if (lret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("LAN(%d) port ingress loop set failed!", index);
		return lret;
	}

	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode lan_port_mac_swap_enable(struct onu_control *ctrl,
						   const uint32_t index,
						   const uint32_t en)
{
	struct gpe_table_entry lpe;
	enum onu_errorcode lret;
	unsigned long flags = 0;

	memset(&lpe, 0, sizeof(lpe));
	lpe.id       = ONU_GPE_LAN_PORT_TABLE_ID;
	lpe.instance = ONU_GPE_ALL_PE_MASK;
	lpe.index    = index;

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);

	lret = gpe_table_entry_intresp(ctrl, &lpe, ONU_GPE_COP_GET);
	if (lret != ONU_STATUS_OK) {
		onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
		ONU_DEBUG_ERR("LAN(%d) port MAC swapping set failed!", index);
		return lret;
	}

	lpe.data.message.data[3] &= ~(1u << 30);
	if (en)
		lpe.data.message.data[3] |= (1u << 30);

	lret = gpe_table_entry_intcmd(ctrl, &lpe, ONU_GPE_COP_SET);

	onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);
	if (lret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("LAN(%d) port MAC swapping set failed!", index);
		return lret;
	}

	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode lan_port_loops_clear(struct onu_control *ctrl,
					       const uint8_t idx)
{
	struct lan_loop_cfg clr;

	if (ctrl->lan_port_cfg[idx].mode == LAN_MODE_OFF)
		return ONU_STATUS_OK;

	ctrl->lan_force_link[idx] = false;

	memset(&clr, 0, sizeof(clr));
	clr.index = idx;

	return lan_loop_ctrl(ctrl, false, &clr);
}

/** The LAN_LooptCfgSet function is used to enable a diagnostic loop.
*/

/** Hardware Programming Details
	- mux_mode
	- mode
	- index
	- mac_egress_loop_en
	- mii_ingress_loop_en
	- sgmii_ingress_loop_en
	- phy_ingress_loop_en
	- phy_egress_loop_en
*/
enum onu_errorcode lan_loop_cfg_set(struct onu_device *p_dev,
				    const struct lan_loop_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_loop_cfg_set", 2068, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get() ||
	    ctrl->lan_port_en_fct[param->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	return lan_loop_ctrl(ctrl, true, param);
}

STATIC enum onu_errorcode lan_loop_ctrl(struct onu_control *ctrl,
					const bool restart_aneg,
					const struct lan_loop_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	bool phy = false, mii = false, sgmii = false, mac = false;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_loop_ctrl", 1964, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (memcmp(&ctrl->lan_loop_cfg[param->index], param,
		   sizeof(struct lan_loop_cfg)) == 0)
		return ONU_STATUS_OK;

	ret = lan_loop_support_get(ctrl->lan_port_cfg[param->index].mode,
				   &phy, &mac, &mii, &sgmii);
	if (ret != ONU_STATUS_OK)
		return ret;

	if (!param->mac_egress_loop_en && !param->mii_ingress_loop_en &&
	    !param->sgmii_ingress_loop_en && !param->phy_ingress_loop_en &&
	    !param->phy_egress_loop_en && !param->lan_port_ingress_loop_en &&
	    param->mac_swap_en)
		return LAN_STATUS_CONFIG_CONFLICT;

	eim_mac_loop_enable((uint8_t)(ONU_GPE_MAX_ETH_UNI - 1 - param->index),
			    param->mac_egress_loop_en);
	if (param->phy_egress_loop_en || param->mac_egress_loop_en) {
		ctrl->lan_force_link[param->index] = true;
		if (ctrl->lan_link_status[param->index].up == false)
			ctrl->lan_port_sts_fct[param->index] (ctrl, param->index);
	}
	else
		ctrl->lan_force_link[param->index] = false;
	if (mii) {
		const int8_t xmii = lan_xmii_idx[param->index];

		if (xmii == -1)
			return LAN_STATUS_NOT_INITIALIZED;

		eim_mii_loop_enable((uint8_t)(xmii & 0x1),
				    param->mii_ingress_loop_en);
	}

	if (phy) {
		if (lan_phy_loop_enable_set(ctrl,
				phy_addr_get(ctrl, param->index),
				param->phy_ingress_loop_en, 
				param->phy_egress_loop_en) != 0) {
			ONU_DEBUG_ERR("LAN(%d) port PHY loop set failed!",
				      param->index);
			return LAN_STATUS_ERR;
		}
		if (restart_aneg)
			ret = lan_mdio_access(ctrl,
				phy_addr_get(ctrl, param->index),
				MDIO_PHY_MODE_CTRL,0,
				MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART, NULL);
	}

	if (sgmii)
		eim_sgmii_loop_enable(!!param->sgmii_ingress_loop_en);

	{
		enum onu_errorcode lret;
		uint8_t loop_lport;

		for (loop_lport = 0;
		     loop_lport < onu_lport2pport.cnt_lport;
		     loop_lport++) {
			if (onu_lport2pport.map[loop_lport] != param->index)
				continue;

			lret = lan_port_ingress_loop_enable(ctrl, loop_lport,
						param->lan_port_ingress_loop_en);
			if (lret != ONU_STATUS_OK)
				return lret;

			lret = lan_port_mac_swap_enable(ctrl, loop_lport,
						param->mac_swap_en);
			if (lret != ONU_STATUS_OK)
				return lret;
			ret = lret;	/* $fp = the last intcmd's rc (473 loop ctrl rc) */
		}
	}

	memcpy(	&ctrl->lan_loop_cfg[param->index], param,
		sizeof(struct lan_loop_cfg));

	return ret;
}

/** Hardware programming details: See lan_loop_cfg_set.
*/
enum onu_errorcode lan_loop_cfg_get(struct onu_device *p_dev,
				    const struct lan_port_index *in,
				    struct lan_loop_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_loop_cfg_get", 2088, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get() ||
	    ctrl->lan_port_en_fct[in->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	memcpy(	out, &ctrl->lan_loop_cfg[in->index],
		sizeof(struct lan_loop_cfg));

	return ONU_STATUS_OK;
}

/** The lan_port_status_get function provides a summary of status information
   that is available per port for the GPON Ethernet interface hardware module.
*/
/** Hardware Programming Details
	- index: select one of the UNI ports (0 to 3)
	- link_status: If a PHY is active on the selected port, the link status
		       is reported. If no PHY is active on the port, the status
		       is set to LAN_PHY_STATUS_NONE. Any change of the PHY
		       status is indicated by an interrupt. The interrupt
		       service routine checks the PHY status via MDIO access
		       and updates the status information.
		       If external PHYs are connected, on or more external
		       interrupt lines must be provided through GPIO pins.
		       The interrupt service routine is application dependent.
	- bPortEnabled: indicates if the port is active
*/
enum onu_errorcode lan_port_status_get(struct onu_device *p_dev,
				       const struct lan_port_index *in,
				       struct lan_port_status *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct lan_port_cfg lan_port_cfg;
	uint32_t act;

	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_status_get", 2159, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (ctrl->lan_port_en_fct[in->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	memcpy(	&lan_port_cfg, &ctrl->lan_port_cfg[in->index],
		sizeof(struct lan_port_cfg));

	out->index = in->index;
	out->mode = lan_port_cfg.mode;
	out->uni_port_en = lan_port_cfg.uni_port_en;
	out->phy_duplex = LAN_PHY_MODE_DUPLEX_AUTO;
	if (lan_port_cfg.mode == LAN_MODE_OFF) {
		out->link_status = LAN_PHY_STATUS_OFF;
		return ONU_STATUS_OK;
	}

	act = ctrl->lan_link_status[in->index].up;

	if (act) {
		enum lan_mode_speed speed;

		if (sys_eth_gmac_data_rate_get(ONU_GPE_MAX_ETH_UNI - 1 - in->index, &speed) !=0 ) {
			/*
			ONU_DEBUG_ERR("GMAC(%d) data rate status get failed!",
					in->index);
			return LAN_STATUS_ERR;
			*/
			out->link_status = LAN_PHY_STATUS_UNKNOWN;
			return ONU_STATUS_OK;
		}

		switch (speed) {
		case LAN_MODE_SPEED_10:
			out->link_status = LAN_PHY_STATUS_10_UP;
			break;
		case LAN_MODE_SPEED_100:
			out->link_status = LAN_PHY_STATUS_100_UP;
			break;
		case LAN_MODE_SPEED_1000:
			out->link_status = LAN_PHY_STATUS_1000_UP;
			break;
		case LAN_MODE_SPEED_2500:
			out->link_status = LAN_PHY_STATUS_2500_UP;	/* wire value 5 */
			break;
		default:
			out->link_status = LAN_PHY_STATUS_UNKNOWN;
			break;
		}
		out->phy_duplex = ctrl->lan_link_status[in->index].duplex;
	} else {
		out->link_status = LAN_PHY_STATUS_DOWN;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode lan_counter_get(struct onu_device *p_dev,
				   const struct lan_cnt_interval *in,
				   struct lan_counters *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_counter_get", 2260, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_interval_counter_update(ctrl, (uint16_t)in->index,
				    LAN_COUNTER, in->reset_mask, in->curr,
				    false,
				    &out->val);

	memcpy(&out->interval, in, sizeof(struct lan_cnt_interval));

	return ONU_STATUS_OK;
}

/** The lan_counter_reset function is used to reset the OCTRLL-based
    counters.
*/
enum onu_errorcode lan_counter_reset(struct onu_device *p_dev,
				     const struct lan_cnt_interval *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_counter_reset", 2279, "param->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_interval_counter_update(ctrl, (uint16_t)param->index,
				    LAN_COUNTER, param->reset_mask,
				    (param->curr != 0),
				    false,
				    NULL);

	return ONU_STATUS_OK;
}

enum onu_errorcode lan_counter_threshold_get(struct onu_device *p_dev,
					     const struct lan_port_index *in,
					     struct lan_cnt_threshold *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_counter_threshold_get", 2297, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(	&out->threshold,
		&ctrl->lan_cnt[0][ONU_COUNTER_THRESHOLD][in->index],
		sizeof(struct lan_cnt_val));

	out->index = in->index;

	return ONU_STATUS_OK;
}

/** The lan_counter_threshold_set function is used to write the LAN-based
    counter thresholds.
*/
enum onu_errorcode lan_counter_threshold_set(struct onu_device *p_dev,
					     const struct lan_cnt_threshold *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_counter_threshold_set", 2316, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &ctrl->lan_cnt[0][ONU_COUNTER_THRESHOLD][in->index],
	     &in->threshold,
	     sizeof(struct lan_cnt_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode lan_tca_get(	struct onu_device *p_dev,
				const struct uni_port_id *in,
				struct lan_tca *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->uni_port_id >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_tca_get", 2337, "in->pport >= ONU_LAN_MAX");
		/* clear the WHOLE 372-byte payload, echo included — the old
		   sizeof(struct lan_cnt_val) left the pport slot as stale io_buf */
		memset(out, 0x00, sizeof(struct lan_tca));
		return ONU751_VALUE_RANGE_ERR;
	}

	/* echo the requested port at out+0, then the counter block at out+4 */
	out->pport = in->uni_port_id;

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &out->tca,
	     &ctrl->lan_cnt[1][ONU_COUNTER_THRESHOLD][in->uni_port_id],
	     sizeof(struct lan_cnt_val));

	return ONU_STATUS_OK;
}

extern enum onu_errorcode lan_egress_discard_total(struct onu_control *ctrl, uint8_t uni,
						   void *out8);

enum onu_errorcode lan_cnt_update(struct onu_control *ctrl,
				  const uint8_t index,
				  const uint64_t reset_mask,
				  const bool curr,
				  void *p_data)
{
	struct octrll_counter octrll_cnt;
	struct ictrll_counter ictrll_cnt;
	struct mac_counter mac_cnt;
	struct sce_lan_counter sce_cnt;
	struct lan_cnt_val *lan_data = (struct lan_cnt_val *)p_data;
	uint64_t *dest, *threshold, *shadow, *tca;
	uint64_t *src;
	uint64_t egr_disc = 0;
	uint8_t i, k, ret = 0;
	uint8_t lport, phys;

	if (index >= ONU_GPE_MAX_ETH_UNI)
		return ONU751_VALUE_RANGE_ERR;

	lport = onu_lport2pport.map[index];
	phys  = (uint8_t)(3u - lport);

	if (curr)
		k = ctrl->current_counter ? 1 : 0;
	else
		k = ctrl->current_counter ? 0 : 1;

	if (curr) {
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].tx;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].tx;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].tx;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].tx;
		src = octrll_counter_get(phys, &octrll_cnt) != 0 ?
				shadow : (uint64_t *) &octrll_cnt;
		for (i = 0; i < sizeof(octrll_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].rx;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].rx;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].rx;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].rx;
		ictrll_counter_get(phys, &ictrll_cnt);
		ictrll_cnt.buffer_overflow =
			(uint64_t)iqm_iqueue_discard_counter_get((uint32_t)lport);
		src = (uint64_t *) &ictrll_cnt;
		for (i = 0; i < sizeof(ictrll_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].sce;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].sce;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].sce;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].sce;
		src = sce_lan_cnt_get(ctrl, index, &sce_cnt) != 0 ?
				shadow : (uint64_t *) &sce_cnt;
		for (i = 0; i < sizeof(sce_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].mac;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].mac;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].mac;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].mac;
		eim_mac_cnt_get(phys, &mac_cnt);
		src = (uint64_t *) &mac_cnt;
		for (i = 0; i < sizeof(mac_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		dest = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_ACC][index].tx_drop_events;
		threshold = (uint64_t *) &ctrl->
				lan_cnt[0][ONU_COUNTER_THRESHOLD][index].tx_drop_events;
		tca = (uint64_t *) &ctrl->
				lan_cnt[1][ONU_COUNTER_THRESHOLD][index].tx_drop_events;
		shadow = (uint64_t *) &ctrl->
				lan_cnt[k][ONU_COUNTER_SHADOW][index].tx_drop_events;
		src = lan_egress_discard_total(ctrl, lport, &egr_disc) != ONU_STATUS_OK ?
				shadow : &egr_disc;
		ret |= onu_counter_value_update(&dest[0], threshold[0], &tca[0],
						&shadow[0], src[0]);

		if (ret)
			event_add(ctrl, ONU_EVENT_LAN_TCA,
				  &lport, sizeof(lport));
	}
	if (p_data) {
		memcpy(lan_data, &ctrl->lan_cnt[k][ONU_COUNTER_ACC][index],
		       sizeof(struct lan_cnt_val));
	}
	dest = (uint64_t *) &ctrl->lan_cnt[k][ONU_COUNTER_ACC][index];
	tca = (uint64_t *) &ctrl->lan_cnt[1][ONU_COUNTER_THRESHOLD][index];
	for (i = 0; i < sizeof(struct lan_cnt_val) / sizeof(uint64_t); i++) {
		if (reset_mask & (1ULL << i)) {
			dest[i] = 0;
			tca[i] = 0;
		}
	}

	return ret ? ONU_STATUS_TCA : ONU_STATUS_OK;
}

/** The wol_cfg_set function is used to provide basic configurations of
   per-port WoL functionality of the Ethernet interface hardware module.
*/

/** Hardware Programming Details
   This function is available only for ports that use the on-chip GPHY.
   - index: Selects the port to be configured; the selected UNI port
		     must be configured as a GPHY or EPHY port.
		     The index defines the MDIO address that is used
		     to configure the WoL function.
   - MAC address: A MAC address must always be configured if the WoL function
                  shall be used.
      - WOLAD10.AD0 = wol_addr(0)
      - WOLAD10.AD1 = wol_addr(1)
      - WOLAD32.AD2 = wol_addr(2)
      - WOLAD32.AD3 = wol_addr(3)
      - WOLAD54.AD4 = wol_addr(4)
      - WOLAD54.AD5 = wol_addr(5)
   - Password: The password is optional. If no password shall be used, an
               all-zero password shall be programmed.
      - WOLPW10.PW0 = wol_password(0)
      - WOLPW10.PW1 = wol_password(1)
      - WOLPW32.PW2 = wol_password(2)
      - WOLPW32.PW3 = wol_password(3)
      - WOLPW54.PW4 = wol_password(4)
      - WOLPW54.PW5 = wol_password(5)
   - Password enable: If (wol_password_en == If false), set WOLPWnn to
                     all-zero and ignore the values given by wol_password.
   - wol_interrupt_en: t.b.d.
*/
enum onu_errorcode wol_cfg_set(struct onu_device *p_dev,
			       const struct wol_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	struct gphy_fw_version fw_ver;
	int8_t phy_addr;
	uint32_t mask;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("wol_cfg_set", 2491, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_en_fct[param->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_cfg[param->index].mode != LAN_MODE_GPHY &&
	    ctrl->lan_port_cfg[param->index].mode != LAN_MODE_EPHY)
		return LAN_STATUS_NO_SUPPORT;

	phy_addr = phy_addr_get(ctrl, param->index);

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return LAN_STATUS_NO_SUPPORT;

	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw_ver);
	if (ret != ONU_STATUS_OK)
		return ret;

	if (fw_ver.major < GPHY_FW_MAJOR_NUM_WOL_SUPPORT)
		return LAN_STATUS_NO_SUPPORT;

	/* configure WOL interrupt*/
	if (is_falcon_chip_a1x()) {
		mask = param->index & 0x2 ? EIM_EIM_IER_A1X_GPHY1_IEN_EN :
					    EIM_EIM_IER_A1X_GPHY0_IEN_EN;
	} else {
		mask = param->index & 0x2 ? EIM_EIM_IER_A2X_GPHY1_IEN_EN :
					    EIM_EIM_IER_A2X_GPHY0_IEN_EN;
	}

	eim_central_interrupt_enable_set(
			param->wol_interrupt_en ? 0x0  : mask,
			param->wol_interrupt_en ? mask : 0x0);

	memcpy(&ctrl->lan_wol_cfg[param->index], param, sizeof(struct wol_cfg));

	ret = lan_phy_wol_cfg_apply(ctrl, param->index);

	return ret;
}

/** Hardware programming details: See wol_cfg_set.
*/
enum onu_errorcode wol_cfg_get(struct onu_device *p_dev,
			       const struct lan_port_index *in,
			       struct wol_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("wol_cfg_get", 2538, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_en_fct[in->index] == NULL)
		return LAN_STATUS_NOT_INITIALIZED;

	if (ctrl->lan_port_cfg[in->index].mode != LAN_MODE_GPHY &&
	    ctrl->lan_port_cfg[in->index].mode != LAN_MODE_EPHY &&
	    ctrl->lan_port_cfg[in->index].mode != LAN_MODE_RGMII_MAC)
		return LAN_STATUS_NO_SUPPORT;

	memcpy(out, &ctrl->lan_wol_cfg[in->index], sizeof(struct wol_cfg));

	return ONU_STATUS_OK;
}

/** The wol_status_get function provides a summary of status information
   that is available per port for the Wol function.
*/
/** Hardware Programming Details
   This function is available only for ports that use the on-chip GPHY.
   The per-port status information is read from the following hardware
   registers:
   - index: Selects the UNI port to be configured; the selected UNI
		     port must be configured as a GPHY or EPHY port.
		     The index defines the MDIO address that is used
		     to configure the WoL function.
   - wol_sts: Read the PHY's interrupt status register (t.b.d.).
*/
enum onu_errorcode wol_status_get(struct onu_device *p_dev,
				  const struct lan_port_index *in,
				  struct wol_status *out)
{
	(void)p_dev;
	(void)in;

	memset(out, 0x00, sizeof(*out));

	return ONU_STATUS_NOT_IMPLEMENTED;
}

/** The mdio_data_read function provides read access to an external or
   internal Ethernet PHY.
*/
/** Hardware Programming Details
   The information is read from the following hardware registers:
   - addr_dev: selected device address
   - addr_reg: selected register address
   - data: read data
*/
enum onu_errorcode mdio_data_read(struct onu_device *p_dev,
				  const struct mdio *in,
				  struct mdio_read *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mdio_access(ctrl, in->addr_dev, in->addr_reg,
				0, 0, &out->data);
}

/** The mdio_data_write function provides write access to an external or
   internal Ethernet PHY.
*/

/** Hardware Programming Details
   - addr_dev: selected device address
   - addr_reg: selected register address
   - data: data to be written
*/
enum onu_errorcode mdio_data_write(struct onu_device *p_dev,
				   const struct mdio_write *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mdio_access(ctrl, param->addr_dev, param->addr_reg,
				0xFFFF, param->data, NULL);
}

/** The mdio_enable function is used to enable the
	internal and/or external MDIO bus interface.
*/

/** Hardware Programming Details
   - mode == MDIO_INTERNAL: enable only the internal MDIO bus,
				  do not touch the MDIO pin configuration
   - mode == MDIO_EXTERNAL: enable the internal MDIO bus and enable
				  the MDIO pins (MDIO, MDC)
*/
enum onu_errorcode mdio_enable(struct onu_device *p_dev,
			       const struct mdio_en *param)
{
	(void)p_dev;

	switch (param->mode) {
	case MDIO_EXTERNAL:
		sys_eth_ext_phy(true, SYS_ETH_EXTPHYC_CLKSEL_F25);
		fallthrough;
	case MDIO_INTERNAL:
		sys_eth_hw_activate(SYS_ETH_ACT_MDIO);
		break;
	default:
		return ONU751_VALUE_RANGE_ERR;
	}

	return ONU_STATUS_OK;
}

/** The mdio_disable function is used to disable the
	internal and/or external MDIO bus interface.
*/

enum onu_errorcode mdio_disable(struct onu_device *p_dev,
				const struct mdio_dis *param)
{
	(void)p_dev;

	switch (param->mode) {
	case MDIO_EXTERNAL:
		sys_eth_ext_phy(false, SYS_ETH_EXTPHYC_CLKSEL_F25);
		fallthrough;
	case MDIO_INTERNAL:
		sys_eth_hw_clk_disable(SYS_ETH_CLKCLR_MDIO_CLR);
		break;
	default:
		return ONU751_VALUE_RANGE_ERR;
	}

	return ONU_STATUS_OK;
}



/** The mdio_data_read function provides read access to an external or
   internal Ethernet PHY.
*/
enum onu_errorcode mmd_data_read(struct onu_device *p_dev,
				  const struct mmd *in,
				  struct mmd_read *out)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mmd_access(ctrl, in->addr_dev, in->mmd_sel,
		in->mmd_addr, 0, 0, &out->data);
}

/** The mdio_data_write function provides write access to an external or
   internal Ethernet PHY.
*/

/** Hardware Programming Details
   - addr_dev: selected device address
   - addr_reg: selected register address
   - data: data to be written
*/
enum onu_errorcode mmd_data_write(struct onu_device *p_dev,
				   const struct mmd_write *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	return lan_mmd_access(ctrl, param->addr_dev, param->mmd_sel,
		param->mmd_addr, 0xFFFF, param->data, NULL);
}


enum onu_errorcode lan_mdio_access(struct onu_control *ctrl,
				   const int8_t a_dev,
				   const uint8_t a_reg,
				   uint16_t mask_clear,
				   uint16_t mask_set,
				   uint16_t *data)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t reg_data = 0;

	if (a_dev == ONU_LAN_MDIO_ADDR_NULL) {
		if (data)
			*data = 0xFFFF;
		return ONU_STATUS_OK;
	}

	/* lock mdio access */
	_onu_lock_get(&ctrl->mdio_lock, "&ctrl->mdio_lock");
	while (1) {
		if (mask_clear || mask_set) {
			if (eim_mdio_data_read(a_dev, a_reg, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}

			reg_data = (reg_data & ~mask_clear) | mask_set;

			if (eim_mdio_data_write(a_dev, a_reg, reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
		} else if (data) {
			if (eim_mdio_data_read(a_dev, a_reg, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
		} else {
			ret = ONU_STATUS_ERR;
			break;
		}

		if (data)
			*data = reg_data;

		break;
	}
	/* unlock mdio access */
	onu_lock_release(&ctrl->mdio_lock);

	return ret;
}


enum onu_errorcode lan_mmd_access(struct onu_control *ctrl,
				   const int8_t a_dev,
				   const uint8_t mmd_sel,
				   const uint16_t mmd_addr,
				   uint16_t mask_clear,
				   uint16_t mask_set,
				   uint16_t *data)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t reg_data = 0;
	uint16_t mmd_ctrl;
	/* autopoll disabling */
	bool do_restore = false;
#ifdef CONFIG_WITH_FALCON_A2X
	uint8_t port_id;
	uint32_t restore_val;
#endif

	if (a_dev == ONU_LAN_MDIO_ADDR_NULL) {
		if (data)
			*data = 0xFFFF;
		return ONU_STATUS_OK;
	}

	/* lock mdio access */
	_onu_lock_get(&ctrl->mdio_lock, "&ctrl->mdio_lock");
#ifdef CONFIG_WITH_FALCON_A2X
	if (is_falcon_chip_a2x()) {
		if (!eim_phy_autopoll_force_current(a_dev,
				&port_id, &restore_val))
			do_restore = true;
	}
#endif
	while (1) {
		mmd_ctrl = mmd_sel | (0<<14); /* function "address" = 00b */
		if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_CTRL, mmd_ctrl) != 0) {
			ret = ONU_STATUS_ERR;
			break;
		}
		if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_DATA, mmd_addr) != 0) {
			ret = ONU_STATUS_ERR;
			break;
		}
		mmd_ctrl = mmd_sel | (1<<14); /* function "data" = 01b */
		if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_CTRL, mmd_ctrl) != 0) {
			ret = ONU_STATUS_ERR;
			break;
		}
		if (mask_clear || mask_set) {
			if (eim_mdio_data_read(a_dev, MDIO_PHY_MMD_DATA, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
			reg_data = (reg_data & ~mask_clear) | mask_set;
			if (eim_mdio_data_write(a_dev, MDIO_PHY_MMD_DATA, reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
		} else if (data) {
			if (eim_mdio_data_read(a_dev, MDIO_PHY_MMD_DATA, &reg_data) != 0) {
				ret = ONU_STATUS_ERR;
				break;
			}
			*data = reg_data;
		} else {
			ret = ONU_STATUS_ERR;
			break;
		}
		break;
	}

#ifdef CONFIG_WITH_FALCON_A2X
	if (is_falcon_chip_a2x() && do_restore) {
		eim_phy_autopoll_restore_settings(port_id, restore_val);
	}
#endif
	/* unlock mdio access */
	onu_lock_release(&ctrl->mdio_lock);

	return ret;
}

enum onu_errorcode lan_port_capability_cfg_set(struct onu_device *p_dev,
					       const struct
					       lan_port_capability_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	int8_t phy_addr;

	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;

	if (param->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_set", 2678, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->full_duplex == false && param->half_duplex == false) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_set", 2679, "!param->full_duplex && !param->half_duplex");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->mbit_10 == false &&
	    param->mbit_100 == false &&
	    param->mbit_1000 == false) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_set", 2681, "!param->mbit_10 && !param->mbit_100 && !param->mbit_1000");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (ctrl->lan_port_cfg[param->index].mode == LAN_MODE_OFF)
		return LAN_STATUS_NOT_INITIALIZED;
	{
		const struct lan_port_cfg *pcfg =
			&ctrl->lan_port_cfg[param->index];
		bool ok = true;

		switch (pcfg->speed_mode) {
		case LAN_MODE_SPEED_10:
			ok = (param->mbit_10 != 0);
			break;
		case LAN_MODE_SPEED_100:
			ok = (param->mbit_100 != 0);
			break;
		case LAN_MODE_SPEED_1000:
			ok = (param->mbit_1000 != 0);
			break;
		default:
			break;		/* AUTO/200/2500: no capability bit, no check */
		}
		if (!ok) {
			ONU_DEBUG_ERR("Speed Mode mismatch against config");
			return LAN_STATUS_CONFIG_CONFLICT;
		}

		switch (pcfg->duplex_mode) {
		case LAN_PHY_MODE_DUPLEX_FULL:
			ok = (param->full_duplex != 0);
			break;
		case LAN_PHY_MODE_DUPLEX_HALF:
			ok = (param->half_duplex != 0);
			break;
		default:
			break;		/* AUTO: no check */
		}
		if (!ok) {
			ONU_DEBUG_ERR("Duplex Mode mismatch against config");
			return LAN_STATUS_CONFIG_CONFLICT;
		}
	}

	phy_addr = phy_addr_get(ctrl, param->index);
	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return LAN_STATUS_NO_SUPPORT;

	if (param->eee && eim_mdio_clock_rate_get() != MDIO_MODE_SPEED_M976) {
		ONU_DEBUG_ERR("can't enable EEE, wrong MDIO data rate");
		return LAN_STATUS_NO_SUPPORT;
	}

	if (memcmp(&ctrl->lan_port_capability_cfg[param->index],
		   param, sizeof(*param)) == 0)
		return ONU_STATUS_OK;

	if (ctrl->lan_port_en_status[param->index]) {
		ret = lan_phy_capability_cfg_apply(ctrl, phy_addr, param);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	memcpy(&ctrl->lan_port_capability_cfg[param->index],
	       param, sizeof(struct lan_port_capability_cfg));

	/* restart auto-negotiation */
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
			      0, MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART, NULL);

	return ret;
}

enum onu_errorcode lan_port_capability_cfg_get(struct onu_device *p_dev,
					       const struct lan_port_index *in,
					       struct
					       lan_port_capability_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t index;

	if (in->index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("lan_port_capability_cfg_get", 2742, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	index = in->index;

	memcpy(out, &ctrl->lan_port_capability_cfg[in->index],
	       sizeof(struct lan_port_capability_cfg));

	out->index = index;

	return ONU_STATUS_OK;
}



enum onu_errorcode lan_phy_interrupt_enable_set(struct onu_control *ctrl,
						const uint8_t port_num,
						const uint16_t clear,
						const uint16_t set)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	int8_t phy_addr = phy_addr_get(ctrl, port_num & 0x3);

	/* read IMASK register*/
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_IMASK, clear, set, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	return ret;
}

STATIC enum onu_errorcode lan_phy_loop_enable_set(struct onu_control *ctrl,
		const int8_t phy_addr, const bool fe, const bool ne)
{
	enum onu_errorcode ret;

	uint16_t set = 0;
	
	if (ne == true && fe == true)
		return LAN_STATUS_NO_SUPPORT;
	if (fe == true)
		set = MDIO_PHY_CTL1_TLOOP_FETL;
	if (ne == true)
#ifdef STD_PHY_NE_LOOP
		return lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
					MDIO_PHY_MODE_CTRL_LOOPBACK,
					MDIO_PHY_MODE_CTRL_LOOPBACK,
					NULL);
	else
		return  lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
					MDIO_PHY_MODE_CTRL_LOOPBACK, 0, NULL);
#else
		set = MDIO_PHY_CTL1_TLOOP_NETL;
#endif
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_CTL1,
		MDIO_PHY_CTL1_TLOOP_MASK, set, NULL);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) PHYCTL1 register modify failed!",
				phy_addr);
	}

	return ret;
}

STATIC enum onu_errorcode lan_phy_mode_control_set(struct onu_control *ctrl,
						   const int8_t phy_addr,
						   const enum lan_mode_speed
						   speed,
						   const enum lan_mode_duplex
						   duplex)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint16_t clear = 0, set = 0;

	if (speed == LAN_MODE_SPEED_AUTO && duplex == LAN_PHY_MODE_DUPLEX_AUTO) {
		/* enable auto-negotiation */
		set |= MDIO_PHY_MODE_CONTROL_AUTONEG_ENABLE;
	} else {
		/* disable auto-negotiation */
		clear |= MDIO_PHY_MODE_CONTROL_AUTONEG_ENABLE;
		/* clear speed settings */
		clear |= MDIO_PHY_MODE_CONTROL_SPEED;
		switch (speed) {
		case LAN_MODE_SPEED_10:
			/* |= 0x0*/
			break;
		case LAN_MODE_SPEED_100:
			set |= MDIO_PHY_MODE_CONTROL_SPEED_100MBPS;
			break;
		case LAN_MODE_SPEED_1000:
			set |= MDIO_PHY_MODE_CONTROL_SPEED_1000MBPS;
			break;
		default:
			return ONU_STATUS_ERR;
		}
		/* clear duplex mode settings */
		clear |= MDIO_PHY_MODE_CONTROL_DUPLEX;
		switch (duplex) {
		case LAN_PHY_MODE_DUPLEX_FULL:
			set |= MDIO_PHY_MODE_CONTROL_DUPLEX_FULL;
			break;
		case LAN_PHY_MODE_DUPLEX_HALF:
			/* |= 0x0*/
			break;
		default:
			return ONU_STATUS_ERR;
		}
	}
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_CTRL,
				clear, set, NULL);
	if (ret != 0) {
		ONU_DEBUG_ERR("MDIO(%d) mode control register modify failed!",
			      phy_addr);
		return ret;
	}

	return ret;
}

STATIC enum onu_errorcode phy_lantiq_cfg_set(struct onu_control *ctrl, const int8_t phy_addr, const bool mbit_1000)
{
	struct gphy_fw_version fw;
	enum onu_errorcode ret;

	memset(&fw, 0, sizeof(fw));
	ret = lan_mdio_access(ctrl, phy_addr, MDIO_PHY_MODE_GCTRL, 0, mbit_1000 ? 0x400 : 0, NULL);
	if (ret != ONU_STATUS_OK)
		return ret;
	ret = lan_phy_fw_ver_get(ctrl, phy_addr, &fw);
	if (fw.major < 4 || (fw.major == 4 && fw.minor < 0x35))
		return lan_mdio_access(ctrl, phy_addr, MDIO_PHY_CTL2, 0x04, 0x0, NULL);
	return ret;
}

STATIC enum onu_errorcode lan_phy_fw_ver_get(struct onu_control *ctrl,
					     const int8_t phy_addr,
					     struct gphy_fw_version *fw_ver)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	ret = lan_mdio_access(ctrl, phy_addr, MDIO_FWV, 0, 0,
			      (uint16_t *)fw_ver);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("MDIO(%d) FW version register get failed!",
			      phy_addr);
		return ret;
	}

	return ret;
}

STATIC enum onu_errorcode lan_phy_wol_cfg_apply(struct onu_control *ctrl,
						const uint8_t port_num)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	int8_t phy_addr = phy_addr_get(ctrl, port_num & 0x3);
	uint8_t i, check;
	struct wol_cfg *wol_cfg;
	uint16_t wol_ctrl;

	if((port_num & 0x3) >= ONU_GPE_MAX_ETH_UNI)
		return ONU_STATUS_ERR;

	wol_cfg = &ctrl->lan_wol_cfg[port_num & 0x3];

	check = 0;
	for (i = 0; i < ARRAY_SIZE(wol_cfg->wol_addr); i++) {
		check |= wol_cfg->wol_addr[i];
	}
	/* if not configured, exit! */
	if (check == 0)
		return ret;

	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return ret;

	/* configure MAC address*/
	for (i = 0; i < ARRAY_SIZE(wol_cfg->wol_addr); i++ ) {
		ret = lan_mmd_access(ctrl, phy_addr,
				     MMD_WOL_SEL, MMD_ADDR_WOLAD0 + i,
				     0xFFFF, (uint16_t)wol_cfg->wol_addr[i],
				     NULL);
		if (ret != ONU_STATUS_OK)
			return ret;
	}
	/* configure WOL password*/
	for (i = 0; i < ARRAY_SIZE(wol_cfg->wol_password); i++ ) {
		ret = lan_mmd_access(ctrl, phy_addr,
				     MMD_WOL_SEL, MMD_WOLPW0 + i,
				     0xFFFF,
				     wol_cfg->wol_password_en ?
					(uint16_t)wol_cfg->wol_password[i] : 0,
				     NULL);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	/* configure WOL interrupt*/
	ret = lan_phy_interrupt_enable_set(
			ctrl, port_num,
			wol_cfg->wol_interrupt_en ? 0x0 : MDIO_IMASK_WOL,
			wol_cfg->wol_interrupt_en ? MDIO_IMASK_WOL : 0x0);
	if (ret != ONU_STATUS_OK)
		return ret;

	/* set WOL control register*/
	wol_ctrl  = MMD_WOLCTRL_EN;
	wol_ctrl |= wol_cfg->wol_password_en ? MMD_WOLCTRL_SPWD_EN : 0;

	ret = lan_mmd_access(ctrl, phy_addr,
			     MMD_WOL_SEL, MMD_ADDR_WOLCTRL,
			     0xFFFF, wol_ctrl,
			     NULL);
	if (ret != ONU_STATUS_OK)
		return ret;

	return ret;
}

extern uint32_t lan_common_led_cfg[4][6];
extern uint32_t lan_individual_led_cfg[4][3][6];

STATIC enum onu_errorcode lan_phy_init(struct onu_control *ctrl, const uint8_t port, const int8_t mdio)
{
	const struct lan_port_cfg *cfg = &ctrl->lan_port_cfg[port];
	const struct lan_port_capability_cfg *cap = &ctrl->lan_port_capability_cfg[port];
	const uint32_t *led_c = lan_common_led_cfg[port];
	uint16_t data, cnt = 300;
	uint32_t i;

	/* let the PHY boot up */
	onu_udelay(1500);
	do {
		lan_mdio_access(ctrl, mdio, MDIO_PHY_MODE_CTRL, 0, 0, &data);
		if (cnt-- == 0) {
			ONU_DEBUG_ERR("PHY not ready");
			break;
		}
		onu_udelay(20);
	} while (data == 0xffff);

	if (lan_phy_mode_control_set(ctrl, mdio, cfg->speed_mode, cfg->duplex_mode) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	if (phy_is_lantiq(ctrl, mdio) == ONU_STATUS_OK)
		(void)phy_lantiq_cfg_set(ctrl, mdio, cap->mbit_1000 != 0);
	if (phy_lpi_rxckst_enable(ctrl, mdio, cfg->lpi_enable != 0) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	if (lan_phy_wol_cfg_apply(ctrl, port) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	if (lan_phy_led_c_set(ctrl, mdio, led_c[1], led_c[2], led_c[3], led_c[4], led_c[5]) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	for (i = 0; i < 3; i++) {
		const uint32_t *led_i = lan_individual_led_cfg[port][i];

		if (lan_phy_led_i_set(ctrl, mdio, i, led_i[2], led_i[3], led_i[4], led_i[5]) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;
	}
	if (cfg->speed_mode == LAN_MODE_SPEED_AUTO && cfg->duplex_mode == LAN_PHY_MODE_DUPLEX_AUTO) {
		if (lan_phy_capability_cfg_apply(ctrl, mdio, cap) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;
		/* restart auto-negotiation */
		if (lan_mdio_access(ctrl, mdio, MDIO_PHY_MODE_CTRL, 0, MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART,
				    NULL) != ONU_STATUS_OK)
			return ONU_STATUS_ERR;
	}
	return ONU_STATUS_OK;
}

#include <linux/moduleparam.h>
#include <linux/reboot.h>	/* orderly_reboot() */
#include <linux/jiffies.h>	/* the OFF-mode report interval */
static bool lan_traffic_wd_reboot;
module_param(lan_traffic_wd_reboot, bool, 0644);
MODULE_PARM_DESC(lan_traffic_wd_reboot,
	"LAN upstream traffic stuck: 1 = reboot cleanly (once), 0 = log only, at most once a minute (default)");
static bool lan_traffic_wd_fired;
static bool lan_traffic_wd_reported;		/* OURS: OFF-mode report rate limit */
static unsigned long lan_traffic_wd_report_at;	/* OURS: jiffies of the last OFF-mode report */

/** Watchdog polls the PHYs and OCTRLLs in the background in order to detect a
    downstream stuck. Upon expiry, the watchdog must produce a printout and 
    then reboot the chip.

    \remarks
	The following conditions persist for more than 1s:

    - The PHY link is up AND
    - The OCTRLL indicates "SyncFifo full" (OCTRLLx.STATE.TXFIFOFULL=1) AND
    - the OCTRLL indicates that there are packets to send (OCTRLLx.STATE.EPFILLED=1)AND
    - The OCTRLL Tx Packet counter does not increase (OCTRLLx.TXPCNT).
*/
enum onu_errorcode lan_traffic_watchdog (struct onu_control *ctrl)
{
	int i;
	uint32_t val;
	uint16_t gphy_err;
#if 0	
	static uint32_t last_tx_pcnt[ONU_GPE_MAX_ETH_UNI] = { 0 };
	static uint32_t err_cnt[ONU_GPE_MAX_ETH_UNI] = { 0 };
	uint32_t txpcnt;
#endif	
	static uint32_t last_rx_pcnt[ONU_GPE_MAX_ETH_UNI] = { 0 };
	static uint32_t last_mac_err[ONU_GPE_MAX_ETH_UNI] = { 0 };
	static uint32_t gphy_err_cnt [ONU_GPE_MAX_ETH_UNI] = { 0 };

	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		const uint8_t plane = (uint8_t)(3 - i);

		if (!ctrl->lan_port_sts_fct[i])
			continue;
		if (ctrl->lan_link_status[i].up == false) {
			continue;
		}
		if (ctrl->lan_port_capability_cfg[i].eee)
			continue;
		if (is_falcon_chip_a2x()) {
			bool toolong, ig_ovfl;

			/* check for upstream stuck, if counter is not 0 and
			   the same from before */
			if (last_rx_pcnt[i] != 0 &&
				last_rx_pcnt[i] == ictrll_pcnt_get (plane)) {
				bool report = false, reboot = false;

				if (READ_ONCE(lan_traffic_wd_reboot)) {
					if (!lan_traffic_wd_fired) {
						lan_traffic_wd_fired = true;
						report = reboot = true;
					}
				} else if (!lan_traffic_wd_reported ||
					   time_after_eq(jiffies, lan_traffic_wd_report_at + 60 * HZ)) {
					lan_traffic_wd_reported = true;
					lan_traffic_wd_report_at = jiffies;
					report = true;
				}
				if (report)
					ONU_DEBUG_ERR ("LAN upstream traffic stuck!");
				if (reboot)
					orderly_reboot();
			}
			eim_mac_err_status_get (plane, &toolong, &ig_ovfl);
			/* if both set, remember counter and fire next time
			   when counters haven't changed */
			if (toolong && ig_ovfl && last_rx_pcnt[i] == 0) {
				last_rx_pcnt[i] = ictrll_pcnt_get (plane);
				/* clear bits is done in status call */
			}
			else
				/* do not check for the counter */
				last_rx_pcnt[i] = 0;
		}
#if 0
		/* monitoring for downstream stuck disabled */
		octrll_state_get (i, &val, &txpcnt);
		if ((val & OCTRLL_STATE_TXFIFOFULL) == 0 || 
			(val & OCTRLL_STATE_EPFILLED) == 0) {
			err_cnt[i] = 0;
		} else {
			/* check for first update or equal to last value */
			if (last_tx_pcnt [i] != 0 && last_tx_pcnt [i] == txpcnt) {
				err_cnt [i] ++;
				if (err_cnt[i] >= 2)
					/* we are polling every 1000 ms, 
					so traffic stucked for 2 seconds */
					ONU_DEBUG_ERR ("LAN downstream traffic stuck!");
					return LAN_STATUS_TRAFFIC_STUCK;
			}
			else
				err_cnt[i] = 0;
		}
		last_tx_pcnt[i] = txpcnt;
#endif		
		/* check for GPHY stuck.
		   upon 5 consecutive readouts, we need to see consistently at least 
		   one additional Macerror or at least more than 127 SSD errors each time.
		   Only in this case we restart the link */
		if (i < 2 && phy_addr_get(ctrl, i) != -1 &&
			ctrl->lan_port_cfg[i].speed_mode ==
			LAN_MODE_SPEED_AUTO &&
			ctrl->lan_port_cfg[i].duplex_mode ==
			LAN_PHY_MODE_DUPLEX_AUTO) {
			lan_mdio_access(ctrl, phy_addr_get(ctrl, i), MDIO_PHY_ERRCNT,
				0, 0x300, &gphy_err);
			ictrll_macerr_get (plane, &val);
			if ((last_mac_err[i] != val) || 
				((gphy_err & 0xff) > 127)) {
				gphy_err_cnt[i]++;
				if (gphy_err_cnt[i] > 2) {
					ONU_DEBUG_ERR ("GPHY#%d MAC errors (SSDERR=%d)!", i, gphy_err & 0xff);
						lan_mdio_access(ctrl,
							phy_addr_get(ctrl, i), 
							MDIO_PHY_MODE_CTRL, 0, 
							MDIO_PHY_MODE_CONTROL_AUTONEG_RESTART,
							NULL);
					gphy_err_cnt[i] = 0;
				}
			}
			else {
				gphy_err_cnt[i] = 0;
			}
			last_mac_err[i] = val;
		}
	}
	
	return ONU_STATUS_OK;
}

int net_pdu_info_get(const uint8_t cpu_egress_port, struct onu_pdu_info *info)
{
	uint8_t vuni_epn[ONU_GPE_MAX_VUNI] = {	ONU_GPE_EPN_VUNI0,
						ONU_GPE_EPN_VUNI1,
						ONU_GPE_EPN_VUNI2,
						ONU_GPE_EPN_VUNI3};
	if (cpu_egress_port >= ONU_GPE_MAX_EGRESS_CPU_PORT)
		return -1;

	if (!onu_is_initialized())
		return -1;

	return ssb_egress_info_read(vuni_epn[cpu_egress_port], info);
}

#define PSM_EVENT_EGRESS_TRAFFIC            0x1

struct net_port_desc {
	uint32_t cpu_egress_idx;	/* +0x00 */
	uint32_t type;			/* +0x04: 2 = ANI, 1 = UNI, 0 = internal */
	int32_t  uni;			/* +0x08, read as (int8_t) at +0x0b */
	uint32_t kind;			/* +0x0c: 1 = direct, 2 = LCT, 3 = exc header */
	uint32_t qid;			/* +0x10, low 16 bits = a0 */
	uint8_t  pix_byte;		/* +0x14 */
	uint8_t  pix_nibble;		/* +0x15, low 4 bits */
	uint8_t  pad16, pad17;		/* +0x16/+0x17, zero in all 8 rows, no reader */
	uint32_t flags;			/* +0x18 */
	uint32_t tag;			/* +0x1c */
};

static const struct net_port_desc net_port_desc_tbl[8] = {
	/*                    f00 f04 f08 f0c    f10   b14   b15  pad     f18         f1c */
	/* 0 host */	{ 0,  2,  0,  1, 0x0004, 0x00, 0x04, 0, 0, 0x00000000U, 0x00000000U },
	/* 1 lct0 */	{ 2,  1,  0,  2, 0x0080, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 2 lct1 */	{ 2,  1,  1,  2, 0x0088, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 3 lct2 */	{ 2,  1,  2,  2, 0x0090, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 4 lct3 */	{ 2,  1,  3,  2, 0x0098, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 5 exc  */	{ 2,  0,  0,  3, 0x0000, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 6 dbg  */	{ 2,  0,  0,  3, 0x0000, 0x00, 0x00, 0, 0, 0x00000000U, 0x00000000U },
	/* 7 dbc  */	{ 2,  2,  0,  1, 0x00fa, 0xfe, 0x00, 0, 0, 0x00000001U, 0x81000000U },
};

int net_is_port_up(const int netdev_port)
{
	if (netdev_port < 5) {
		if (netdev_port > 0) {
			const struct net_port_desc *d = &net_port_desc_tbl[netdev_port];

			if (d->type != 1)
				return 0;
			if ((int8_t)d->uni == -1)
				return 0;
			return onu_mac_link_status_get((uint8_t)d->uni) != 0;
		}
		if (netdev_port == 0)
			return onu_gpon_link_status_get() != 0;
		return 1;
	}
	if (netdev_port == ONU_NET_NETDEV_FE_PORT)
		return onu_gpon_link_status_get() != 0;
	return 1;
}

int net_pdu_write(const uint8_t netdev_port, const uint32_t plen,
		  const uint8_t *data)
{
	int ret = 0;
	ssb_write_t ssb_write;
	uint8_t qid, pix = 0xFF;
	union u_onu_exception_pkt_hdr *hdr;
	union u_onu_exception_pkt_hdr hdr_aligned;
	const uint8_t *pkt = data;
	uint32_t len = plen, hdr_len;
	uint32_t ssb_hdr = 0;
	uint32_t tag = 0;

	if(data == NULL || plen == 0)
		return -1;

	if (!onu_is_initialized())
		return -1;

	if (netdev_port < ARRAY_SIZE(net_port_desc_tbl) &&
	    (net_port_desc_tbl[netdev_port].flags & 1))
		tag = net_port_desc_tbl[netdev_port].tag;

	switch (netdev_port) {
	case ONU_NET_NETDEV_WAN_PORT:
		/* assuming that the IP Host was connected by pseudo LAN 4*/
		pix = 4;
		qid = ONU_GPE_INGRESS_QUEUE_CPU_US;
		ssb_write = ssb_iqueue_write;
		break;

	case ONU_NET_NETDEV_LAN0_PORT:
	case ONU_NET_NETDEV_LAN1_PORT:
	case ONU_NET_NETDEV_LAN2_PORT:
	case ONU_NET_NETDEV_LAN3_PORT:
		qid = net_uni_get(netdev_port) * 8 + 0x80;
		pix = net_port_desc_tbl[netdev_port].pix_nibble & 0x0F;
		ssb_write = ssb_equeue_write;
		{
			const uint8_t uni = (uint8_t)net_uni_get(netdev_port);

			if (uni < ARRAY_SIZE(lan_lct_vlan_cfg) &&
			    lan_lct_vlan_cfg[uni].enable)
				tag = 0x81000000U | lan_lct_vlan_cfg[uni].vlan;
			else if (uni < ARRAY_SIZE(gpe_vinax_tag_shadow) &&
				 gpe_vinax_tag_shadow[uni])
				tag = gpe_vinax_tag_word;
		}
		break;

	case ONU_NET_NETDEV_TAP_PORT:
	case ONU_NET_NETDEV_EXC_PORT:
		if (plen <= sizeof(union u_onu_exception_pkt_hdr)) {
			ret = -1;
			break;
		}

		memcpy(&hdr_aligned, pkt, sizeof(hdr_aligned));
		hdr = &hdr_aligned;

		hdr_len = hdr->ext.ext_bytes ?
				sizeof(*hdr) :
				sizeof(*hdr) - sizeof(hdr->raw.e);

		pkt += hdr_len;
		len -= hdr_len;

		if (hdr->ext.ex_dir == 0) {
			pix = hdr->byte.gpix;
			qid  = hdr->byte.egress_qid;
			ssb_write = ssb_equeue_write;
		} else {
			if (hdr->ext.ex_side == 1) {
				/* LAN side*/
				pix = hdr->ext.lan_port_idx;
				qid  = ONU_GPE_INGRESS_QUEUE_CPU_US;
			} else {
				/* WAN side*/
				pix = hdr->byte.gpix;
				qid  = ONU_GPE_INGRESS_QUEUE_CPU_DS;
			}

			ssb_write = ssb_iqueue_write;
		}
		break;

	case ONU_NET_NETDEV_FE_PORT:
		qid = (uint8_t)(net_port_desc_tbl[netdev_port].qid & 0xFFFFU);
		pix = net_port_desc_tbl[netdev_port].pix_byte;
		ssb_write = ssb_equeue_write;
		break;

	default:
		ret = -1;
		break;
	}

	if (ret == 0 && net_is_port_up(netdev_port)) {
		ret = ssb_write(qid, pix, GPE_PDU_TYPE_ETH, len, pkt,
				&ssb_hdr, tag);

		if (ret == 0 && ssb_write == ssb_equeue_write)
			(void)psm_event_set(PSM_EVENT_EGRESS_TRAFFIC);
	}

	return ret;
}

int net_pdu_read(const struct onu_pdu_info *info, uint8_t *data)
{
	return ssb_egress_data_read(info, data);
}

static int net_egress_cpu_port_get(const uint8_t netdev_port)
{
	if (netdev_port >= ARRAY_SIZE(net_port_desc_tbl))
		return -1;

	return (int)net_port_desc_tbl[netdev_port].cpu_egress_idx;
}

int net_port_get(const uint8_t uni)
{
	int port = 0;

	if (uni >= ONU_GPE_MAX_ETH_UNI)
		return -1;

	switch (uni) {
	case 0:
		port = ONU_NET_NETDEV_LAN0_PORT;
		break;
	case 1:
		port = ONU_NET_NETDEV_LAN1_PORT;
		break;
	case 2:
		port = ONU_NET_NETDEV_LAN2_PORT;
		break;
	case 3:
		port = ONU_NET_NETDEV_LAN3_PORT;
		break;
	}

	return port;
}

int net_uni_get(const uint8_t netdev_port)
{
	if (netdev_port >= ARRAY_SIZE(net_port_desc_tbl))
		return -1;

	if (net_port_desc_tbl[netdev_port].type != 1)
		return -1;

	return (int)net_port_desc_tbl[netdev_port].uni;
}

_Static_assert(ARRAY_SIZE(net_port_desc_tbl) == ONU_NET_MAX_CB_SLOT,
	       "the descriptor table and net_cb_list[] must have the same row count");
int onu_net_status_ani(const uint8_t status)
{
	struct onu_control *ctrl = &onu_control[0];
	uint8_t i;

	for (i = 0; i < ARRAY_SIZE(net_port_desc_tbl); i++) {
		const struct net_cb_ops *ops;

		if (net_port_desc_tbl[i].type != 2)
			continue;
		ops = ctrl->net_cb_list[i].ops;
		if (ops != NULL && ops->status != NULL)
			ops->status(ctrl->net_cb_list[i].net_dev, status);
	}
	return 0;
}

int onu_net_status_uni(const uint8_t port, const uint8_t status)
{
	struct onu_control *ctrl = &onu_control[0];
	uint8_t i;

	for (i = 0; i < ARRAY_SIZE(net_port_desc_tbl); i++) {
		const struct net_cb_ops *ops;

		if (net_port_desc_tbl[i].type != 1 || net_port_desc_tbl[i].uni != (int32_t)port)
			continue;
		ops = ctrl->net_cb_list[i].ops;
		if (ops != NULL && ops->status != NULL)
			ops->status(ctrl->net_cb_list[i].net_dev, status);
	}
	return 0;
}

static uint32_t net_rx_enable_mask[3];

int net_rx_enable(const uint8_t netdev_port, const bool enable)
{
	int idx;

	idx = net_egress_cpu_port_get(netdev_port);
	if (idx < 0)
		return -1;

	/* update the aggregate mask FIRST/unconditionally (bit = 1<<netdev_port) */
	if (enable)
		net_rx_enable_mask[idx] |= (1u << netdev_port);
	else
		net_rx_enable_mask[idx] &= ~(1u << netdev_port);


	if (!onu_is_initialized())
		return -1;

	if (!sys_gpe_hw_is_activated(SYS_GPE_ACT_TMU_SET))
		return -1;

	/* arm if any port on this idx still enabled, else disarm. bit = EPFC0<<idx */
	if (net_rx_enable_mask[idx])
		tmu_interrupt_enable_set(0, TMU_IRNEN_EPFC0 << idx);
	else
		tmu_interrupt_enable_set(TMU_IRNEN_EPFC0 << idx, 0);

	return 0;
}

int net_cb_list_register(const uint8_t netdev_port, struct net_cb *list)
{
	if (netdev_port >= ONU_NET_MAX_CB_SLOT)
		return -1;
	memcpy(	&(onu_control[0].net_cb_list[netdev_port]),
		list, sizeof(struct net_cb));
	return 0;
}

int net_buf_ops_register(struct net_dev *dev)
{
	if (dev == NULL) {
		memset(&(onu_control[0].net_dev), 0x00, sizeof(struct net_dev));
		return 0;
	}

	memcpy(	&(onu_control[0].net_dev), dev, sizeof(struct net_dev));
	return 0;
}

uint8_t net_lan_max_port_get(void)
{
	struct gpe_capability cap;

	if (gpe_device_capability_get(&cap) != ONU_STATUS_OK)
		return 0;
	else
		return cap.max_eth_uni;
}

/*! @} */

/*! @} */
