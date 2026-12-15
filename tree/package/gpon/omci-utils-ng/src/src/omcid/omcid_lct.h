/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_LCT_H
#define OMCID_LCT_H
#include "omcid.h"
#include "base/base.h"

#define OMCID_IOC_GPE_LAN_EXC_CFG_SET 0x80100547u
#define OMCID_IOC_GPE_LAN_EXC_CFG_GET 0xc0100548u
struct gpe_lan_exception_cfg_751 {   /* 16 B (7.5.1) */
	u32 lan_port_index;
	u32 exception_profile;
	u32 uni_except_meter_id;
	u32 uni_except_meter_enable;
};

/* the LCT port's constants (DATA) */
#define OMCID_LCT_EXC_PROFILE   1u
#define OMCID_LCT_EXC_MASK      0x10488000u  /* the ingress exception bits set while unlocked */
#define OMCID_LCT_METER_RATE    0x007a1200u  /* cir = pir (8,000,000 bytes/s) */
#define OMCID_LCT_METER_BURST   0x0003a980u  /* cbs = pbs (240,000 bytes) */
#define OMCID_LCT_METER_MODE    2u
#define OMCID_LAN_EXC_NO_PORT   0xffu

int omci_api_lan_exception_setup(struct omci_ctx *ctx, u8 lport, u8 profile, u32 ing_set, u32 ing_clr, u32 eg_set,
				 u32 eg_clr);
int omci_api_lan_exception_meter_setup(struct omci_ctx *ctx, u8 lport, u32 meter, u32 enable);
int omci_api_pptp_lct_uni_create(struct omci_ctx *ctx, u16 me_id);
int omci_api_pptp_lct_uni_update(struct omci_ctx *ctx, u16 me_id, u8 admin_state);
int omci_api_pptp_lct_uni_destroy(struct omci_ctx *ctx, u16 me_id);

#endif
