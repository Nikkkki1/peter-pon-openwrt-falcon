/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_NET_CFG_H
#define OMCID_NET_CFG_H
#include "omcid_net_ops.h"
#include "base/base.h"

/* ME 134: cid = the DHCP client identifier as netifd's hex text — 00 + up to 25 bytes, 2 characters each */
struct omcid_iph_cfg {
	char cid[2 * 26 + 1], ip[16], nm[16], gw[16];
	struct omcid_net_opt o[6];
	u32 n;
};
/* true = these options (c->o[0..n)); false = the image holds no addressing (static with no address): no interface */
bool omcid_iph_cfg_build(struct omcid_iph_cfg *c, const u8 *nd);
/* the image holds an addressing (DHCP, or static with an address): omcid_iph_cfg_build's own test — also what makes an OLT's
 * Set "the OLT addressed the IP host itself" (omcid_me_uni.c iph_update, OMCI_ME_F_OLT_ADDR) */
bool omcid_iph_addressed(const u8 *nd);

struct omcid_ip6h_cfg {
	char cid[26], a6[48], pfx[56], gw6[48], d1[48], d2[48];
	struct omcid_net_opt o[8];
	u32 n;
};
/* true = these options; false = no interface (the enable bit clear, or static with no address) */
bool omcid_ip6h_cfg_build(struct omcid_ip6h_cfg *c, const u8 *nd);
/* the image holds an addressing (the enable bit with DHCPv6, or static with an address): omcid_ip6h_cfg_build's own test — and
 * ME 347's OMCI_ME_F_OLT_ADDR terms (omcid_me_uni.c ip6h_update), as omcid_iph_addressed is ME 134's */
bool omcid_ip6h_addressed(const u8 *nd);

void omcid_v6_fmt(char *out, u32 cap, const u8 a[16]);

#endif
