/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_reg_sys_eth.h"
#include "drv_onu_reg_sys_gpe.h"
#include "drv_onu_reg_sys1.h"

void sys_eth_ext_phy(bool enable, uint16_t clock)
{
	uint32_t val = clock & 0x7;

	if (enable)
		val |= SYS_ETH_EXTPHYC_CLKEN;
	sys_eth_w32(val, extphyc);
}

int sys_eth_xmii_data_rate_set(const uint8_t xmii_idx,
			       const enum lan_mode_speed speed)
{
	uint32_t set;
	uint8_t idx = xmii_idx & 0x1;

	switch (speed) {
	case LAN_MODE_SPEED_10:
		set = SYS_ETH_DRC_xMII0_DR10;
		break;
	case LAN_MODE_SPEED_100:
		set = idx ? SYS_ETH_DRC_xMII1_DR100:
				 SYS_ETH_DRC_xMII0_DR100;
		break;
	case LAN_MODE_SPEED_200:
		set = idx ? SYS_ETH_DRC_xMII1_DR200 :
				 SYS_ETH_DRC_xMII0_DR200;
		break;
	case LAN_MODE_SPEED_1000:
		set = idx ? SYS_ETH_DRC_xMII1_DR1000 :
				 SYS_ETH_DRC_xMII0_DR1000;
		break;
	default:
		return -1;
	}

	sys_eth_w32_mask(idx ? SYS_ETH_DRC_xMII1_MASK : SYS_ETH_DRC_xMII0_MASK,
			 set, drc);

	return 0;
}

int sys_eth_sgmii_data_rate_set(const enum lan_mode_speed speed)
{
	uint32_t set;

	switch (speed) {
	case LAN_MODE_SPEED_10:
		set = SYS_ETH_DRC_SGMII_DR10;
		break;
	case LAN_MODE_SPEED_100:
		set = SYS_ETH_DRC_SGMII_DR100;
		break;
	case LAN_MODE_SPEED_1000:
		set = SYS_ETH_DRC_SGMII_DR1000;
		break;
	case LAN_MODE_SPEED_2500:
		set = SYS_ETH_DRC_SGMII_DR2500;
		break;
	default:
		return -1;
	}

	sys_eth_w32_mask(SYS_ETH_DRC_SGMII_MASK, set, drc);

	return 0;
}

bool sys_eth_mdio_is_active(void)
{
	return ltq_sysctl_is_activated(SYSCTL_SYSETH, SYS_ETH_ACTS_MDIO) != 0;
}

int sys_eth_gmac_mux_set(uint8_t num, enum gmac_mux_mode mux_mode)
{
	uint32_t mask[GMAC_MAX_NUM]  = {SYS_ETH_GMUXC_GMAC0_MASK,
					SYS_ETH_GMUXC_GMAC1_MASK,
					SYS_ETH_GMUXC_GMAC2_MASK,
					SYS_ETH_GMUXC_GMAC3_MASK};
	uint8_t offset[GMAC_MAX_NUM] = {SYS_ETH_GMUXC_GMAC0_OFFSET,
					SYS_ETH_GMUXC_GMAC1_OFFSET,
					SYS_ETH_GMUXC_GMAC2_OFFSET,
					SYS_ETH_GMUXC_GMAC3_OFFSET};

	if (num >= GMAC_MAX_NUM)
		return -1;

	sys_eth_w32_mask(mask[num], mux_mode << offset[num], gmuxc);

	return 0;
}

int sys_eth_gmac_mux_get(uint8_t num, enum gmac_mux_mode *mux_mode)
{
	uint8_t offset[GMAC_MAX_NUM] = {SYS_ETH_GMUXC_GMAC0_OFFSET,
					SYS_ETH_GMUXC_GMAC1_OFFSET,
					SYS_ETH_GMUXC_GMAC2_OFFSET,
					SYS_ETH_GMUXC_GMAC3_OFFSET};

	if (num >= GMAC_MAX_NUM)
		return -1;

	*mux_mode = (enum gmac_mux_mode)((sys_eth_r32(gmuxc) >> offset[num]) &
						      SYS_ETH_GMUXC_GMAC0_MASK);

	return 0;
}

void sys_eth_gphy_reboot(uint8_t phyno)
{
	uint32_t ier, isr;

	if (phyno == 0) {
		if (is_falcon_chip_a1x()) {
			ier = EIM_EIM_IER_A1X_GPHY0_IEN_EN;
			isr = EIM_EIM_ISR_A1X_GPHY0_IRQ;
		} else {
			ier = EIM_EIM_IER_A2X_GPHY0_IEN_EN;
			isr = EIM_EIM_ISR_A2X_GPHY0_IRQ;
		}
	} else {
		if (is_falcon_chip_a1x()) {
			ier = EIM_EIM_IER_A1X_GPHY1_IEN_EN;
			isr = EIM_EIM_ISR_A1X_GPHY1_IRQ;
		} else {
			ier = EIM_EIM_IER_A2X_GPHY1_IEN_EN;
			isr = EIM_EIM_ISR_A2X_GPHY1_IRQ;
		}
	}
	sys_eth_hw_activate_or_reboot((phyno == 0) ? SYS_ETH_ACT_GPHY0 :
						     SYS_ETH_ACT_GPHY1);
	/* enable the interrupt for gphy */
	eim_w32_mask(0, ier, top_pdi.eim_ier);

	sys_eth_hw_activate_or_reboot((phyno == 0) ? SYS_ETH_ACT_GPHY0 :
						     SYS_ETH_ACT_GPHY1);

	/* wait for interrupt */
	while ((eim_r32(top_pdi.eim_isr) & isr) == 0)
	{};
	/* disable interrupt */
	eim_w32_mask(ier, 0, top_pdi.eim_ier);
	/* acknowledge interrupt */
	eim_w32_mask(isr, 0, top_pdi.eim_isr);
}

void sys_eth_gphy_boot_addr_set(uint8_t phyno, uint32_t gphy_fw_addr)
{
	if (phyno == 0)
		sbs0ctrl_w32(gphy_fw_addr & SBS0CTRL_GPHY0IMG_ADDRV_MASK,
			     gphy0img);
	else
		sbs0ctrl_w32(gphy_fw_addr & SBS0CTRL_GPHY1IMG_ADDRV_MASK,
			     gphy1img);
}

int sys_eth_gmac_data_rate_get(uint8_t num, enum lan_mode_speed *speed)
{
	uint32_t reg;
	enum lan_mode_speed speed_map[] = {
		LAN_MODE_SPEED_10,
		LAN_MODE_SPEED_100,
		LAN_MODE_SPEED_1000,
		LAN_MODE_SPEED_AUTO, /* just to indicate an unhandled value*/
		LAN_MODE_SPEED_2500,
		LAN_MODE_SPEED_200
	};

	reg  = sys_eth_r32(drs) >> ((num & 0x3)*SYS_ETH_DRS_GMAC1_OFFSET);
	reg &= SYS_ETH_DRS_GMAC0_MASK;

	*speed = speed_map[reg];

	return *speed != LAN_MODE_SPEED_AUTO ? 0 : -1;
}

void status_chipid_get(uint32_t *chipid, uint32_t *config)
{
	*chipid = status_r32(chipid);
	*config = status_r32(config);
}

void status_fuses_get(uint32_t *analog, uint32_t *fuse0)
{
	*analog = status_r32(analog);
	*fuse0 = status_r32(fuse0);
}

void sys1_clko_enable(bool enable)
{
	sys1_w32_mask(CLKOC_OEN, enable ? CLKOC_OEN : 0, clkoc);
}


#if defined(INCLUDE_DUMP)

const char *sys_eth_names[32] = {
	"GMAC0", "GMAC1", "GMAC2", "GMAC3",
	NULL, NULL, NULL, "MDIO",
	"GPHY0", "GPHY1", "SGMII", "xMII",
	NULL, NULL, NULL, NULL,
	"GPIO0", "GPIO2", NULL, NULL,
	"PAD0", "PAD2", NULL, NULL,
	"GPHY0MII2", "GPHY1MII2", NULL, NULL,
	NULL, NULL, NULL, NULL
};

const char *sys_gpe_names[32] = {
	"LAN0", "LAN1", "LAN2", "LAN3",
	"GPONI", "GPONE", "CPUI", "CPUE",
	"IQM", "DISP", "MRG", "TMU",
	"FSQM", "ARB", NULL, NULL,
	"PE0", "PE1", "PE2", "PE3",
	"PE4", "PE5", NULL, NULL,
	"COP0", "COP1", "COP2", "COP3",
	"COP4", "COP5", "COP6", "COP7"
};

void sys_dump(struct seq_file *s)
{
	static const char *space="          ";
	int i, c;

	seq_printf(s, "sys_eth\t");
	for (i=0; i<32; i++)
		if (sys_eth_names[i] != NULL)
			seq_printf(s, "%s ", sys_eth_names[i]);

	seq_printf(s, "\nacts\t ");
	for (i=0; i<32; i++)
		if (sys_eth_names[i] != NULL) {
			c = ltq_sysctl_is_activated(SYSCTL_SYSETH, 1u << i) ? 'X' : ' ';
			seq_printf(s, "%c%s", c,
				(space+(10-strlen(sys_eth_names[i]))));
		}
	seq_printf(s, "\nclks\t ");
	for (i=0; i<32; i++)
		if (sys_eth_names[i] != NULL) {
			c = ltq_sysctl_is_clocked(SYSCTL_SYSETH, 1u << i) ? 'X' : ' ';
			seq_printf(s, "%c%s", c,
				(space+(10-strlen(sys_eth_names[i]))));
		}

	if (sys_gpe_hw_is_activated(0)) {
		seq_printf(s, "\nsys_gpe\t");
		for (i=0; i<32; i++)
			if (sys_gpe_names[i] != NULL)
				seq_printf(s, "%s ", sys_gpe_names[i]);

		seq_printf(s, "\nacts\t ");
		for (i=0; i<32; i++)
			if (sys_gpe_names[i] != NULL) {
				c = ltq_sysctl_is_activated(SYSCTL_SYSGPE, 1u << i) ? 'X' : ' ';
				seq_printf(s, "%c%s", c,
					(space+(10-strlen(sys_gpe_names[i]))));
			}
		seq_printf(s, "\nclks\t ");
		for (i=0; i<32; i++)
			if (sys_gpe_names[i] != NULL) {
				c = ltq_sysctl_is_clocked(SYSCTL_SYSGPE, 1u << i) ? 'X' : ' ';
				seq_printf(s, "%c%s", c,
					(space+(10-strlen(sys_gpe_names[i]))));
			}
	}

	seq_printf(s, "\n");
}

#endif
