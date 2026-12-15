/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LM_H
#define LM_H

#include "base/base.h"

#define LM_INTERVAL_S   30u              /* the announcement period (802.1AB msgTxInterval's default) */
#define LM_TTL_S        120u             /* LLDP TTL = msgTxHold (4) x msgTxInterval */
#define LM_MNDP_PORT    5678u
#define LM_FRAME_MAX    1514u
#define LM_TEXT_MAX     128u             /* one announced text (hostname, model, version), bytes */
#define LM_IFNAME_MAX   16u              /* IFNAMSIZ */

/* what one round announces (lldp_mndp.c reads it from the system before each round) */
struct lm_info {
	u8 mac[6];                     /* the LCT device's MAC */
	bool has_ip;                   /* the LCT device has an IPv4 address */
	u8 ip[4];                      /* it, network order */
	u32 ifindex;                   /* the device's ifIndex (LLDP Management Address' interface number) */
	u32 uptime_s;                  /* the module's uptime (MNDP Uptime) */
	char ifname[LM_IFNAME_MAX];    /* the device: lct0..lct3 */
	char hostname[LM_TEXT_MAX];    /* the system's hostname (LLDP System Name, MNDP Identity) */
	char model[LM_TEXT_MAX];       /* /tmp/sysinfo/model ("" = absent) */
	char platform[LM_TEXT_MAX];    /* /usr/lib/os-release NAME ("" = absent) */
	char version[LM_TEXT_MAX];     /* /usr/lib/os-release PRETTY_NAME, the firmware and its revision ("" = absent) */
};

/* THE GUARD: is name an LCT device (exactly lct0, lct1, lct2 or lct3)? Every other name — host, host6, mgmt, br-*, eth*, … — is
 * refused: only the LCT rows of the driver's netdev table transmit on a LAN port's egress queue (the header above). */
bool lm_dev_ok(const char *name);

/* a text as it is announced: printable ASCII kept, every other byte '?', at most LM_TEXT_MAX - 1 bytes */
void lm_text_clean(char *dst, const char *src, u32 cap);

/* the LLDPDU frame (Ethernet header included, padded to 60 bytes) into buf; ttl_s 0 = the shutdown LLDPDU (mandatory TLVs only).
 * Returns its length, 0 when cap is too small. */
u32 lm_lldp_frame(const struct lm_info *in, u32 ttl_s, u8 *buf, u32 cap);

/* the MNDP payload (UDP data) into buf; returns its length, 0 when cap is too small */
u32 lm_mndp_payload(const struct lm_info *in, u16 seq, u8 *buf, u32 cap);

/* the whole MNDP frame: Ethernet broadcast, IPv4 (source = the LCT's address or 0.0.0.0, destination 255.255.255.255, TTL 64,
 * header checksum), UDP 5678 -> 5678 with its checksum, the payload above. Returns its length, 0 when cap is too small. */
u32 lm_mndp_frame(const struct lm_info *in, u16 seq, u8 *buf, u32 cap);

/* the one's-complement sum of RFC 1071 over len bytes, continuing from sum (fold and invert with lm_csum_fold) */
u32 lm_csum_add(u32 sum, const u8 *p, u32 len);
u16 lm_csum_fold(u32 sum);

#endif
