/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_NET_OPS_H
#define OMCID_NET_OPS_H
#include <stdint.h>

#define OMCID_NET_STR  0u     /* "name": "value"                  (netifd: BLOBMSG_TYPE_STRING) */
#define OMCID_NET_LIST 1u     /* "name": [ v[0], …, v[n-1] ]      (netifd: BLOBMSG_TYPE_ARRAY) */

enum omcid_net_key {
	OMCID_NK_DEVICE, OMCID_NK_PROTO, OMCID_NK_IPADDR, OMCID_NK_NETMASK, OMCID_NK_GATEWAY, OMCID_NK_CLIENTID,
	OMCID_NK_IP6ADDR, OMCID_NK_IP6PREFIX, OMCID_NK_IP6GW, OMCID_NK_DNS,
	OMCID_NK_N
};
struct omcid_net_keydef {
	const char *name;
	uint8_t kind;              /* OMCID_NET_STR / OMCID_NET_LIST */
	const char *protos;
};
static const struct omcid_net_keydef omcid_net_keys[OMCID_NK_N] = {
	[OMCID_NK_DEVICE]    = { "device",    OMCID_NET_STR,  "*" },
	[OMCID_NK_PROTO]     = { "proto",     OMCID_NET_STR,  "*" },
	[OMCID_NK_IPADDR]    = { "ipaddr",    OMCID_NET_LIST, "static" },
	[OMCID_NK_NETMASK]   = { "netmask",   OMCID_NET_STR,  "static" },
	[OMCID_NK_GATEWAY]   = { "gateway",   OMCID_NET_STR,  "static" },
	[OMCID_NK_CLIENTID]  = { "clientid",  OMCID_NET_STR,  "dhcp dhcpv6" },
	[OMCID_NK_IP6ADDR]   = { "ip6addr",   OMCID_NET_LIST, "static" },
	[OMCID_NK_IP6PREFIX] = { "ip6prefix", OMCID_NET_LIST, "static" },
	[OMCID_NK_IP6GW]     = { "ip6gw",     OMCID_NET_STR,  "static" },
	[OMCID_NK_DNS]       = { "dns",       OMCID_NET_LIST, "*" },
};

struct omcid_net_opt {
	uint8_t key;               /* enum omcid_net_key: its name and kind are the table's */
	uint8_t n;                 /* values used: 1 for STR, 1..2 for LIST */
	const char *v[2];
};

/* the dynamic interfaces (each riding interface `host`'s device, as host6 and mgmt do: device "@host") */
#define OMCID_NET_IPHOST   "omci_host"       /* THE IP host (ME 134, omcid_me_uni.c), IPv4 */
#define OMCID_NET_IPHOST6  "omci_host6"      /* ME 347, IPv6 */
#define OMCID_NET_DEVICE   "@host"

#endif
