/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_MAC_H
#define OMNG_MAC_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

enum omng_mac_rc {
	OMNG_MAC_OK = 0,
	OMNG_MAC_EMPTY = 1,           /* no value (not set, or "") — not an error by itself */
	OMNG_MAC_MALFORMED = -1,
	OMNG_MAC_ZERO = -2,
	OMNG_MAC_BROADCAST = -3,
	OMNG_MAC_MULTICAST = -4,
};

/* six octets -> OK / ZERO / BROADCAST / MULTICAST */
static inline int omng_mac_bytes_rc(const unsigned char m[6])
{
	unsigned orv = 0, andv = 0xff;
	for (int i = 0; i < 6; i++) {
		orv |= m[i];
		andv &= m[i];
	}
	if (!orv) return OMNG_MAC_ZERO;
	if (andv == 0xff) return OMNG_MAC_BROADCAST;
	if (m[0] & 1u) return OMNG_MAC_MULTICAST;
	return OMNG_MAC_OK;
}

/* s -> mac (mac written only when the form is right, even for ZERO / BROADCAST / MULTICAST). NULL or "" = EMPTY. */
static inline int omng_mac_check(const char *s, unsigned char mac[6])
{
	unsigned char m[6];
	if (!s || !*s)
		return OMNG_MAC_EMPTY;
	for (int i = 0; i < 6; i++) {
		int h = hex_digit(s[0]), l;
		if (h < 0) return OMNG_MAC_MALFORMED;
		l = hex_digit(s[1]);
		if (l < 0) return OMNG_MAC_MALFORMED;
		m[i] = (unsigned char)(h << 4 | l);
		s += 2;
		if (i < 5) {
			if (*s != ':') return OMNG_MAC_MALFORMED;
			s++;
		}
	}
	if (*s)
		return OMNG_MAC_MALFORMED;
	for (int i = 0; i < 6; i++)
		mac[i] = m[i];
	return omng_mac_bytes_rc(m);
}

static inline bool omng_mac_usable(const char *s)
{
	unsigned char m[6];
	return omng_mac_check(s, m) == OMNG_MAC_OK;
}

static inline const char *omng_mac_why(int rc)
{
	switch (rc) {
	case OMNG_MAC_OK: return "usable";
	case OMNG_MAC_EMPTY: return "not set";
	case OMNG_MAC_ZERO: return "all zeros";
	case OMNG_MAC_BROADCAST: return "the broadcast address";
	case OMNG_MAC_MULTICAST: return "a multicast address";
	default: return "not of the form hh:hh:hh:hh:hh:hh";
	}
}

/* "hh:hh:hh:hh:hh:hh", lower case (upper = true: upper case, the form config_onu writes into ethaddr, as stock did) */
static inline void omng_mac_fmt(const unsigned char mac[6], char out[18], bool upper)
{
	const char *d = upper ? "0123456789ABCDEF" : "0123456789abcdef";
	for (int i = 0; i < 6; i++) {
		out[3 * i] = d[mac[i] >> 4];
		out[3 * i + 1] = d[mac[i] & 15];
		out[3 * i + 2] = i < 5 ? ':' : 0;
	}
}

/* /lib/falcon.sh falcon_mac_get: the base MAC with octet 5 (index 4) + offset — host 0, lan1 1, lct* / lan / lan0 2, wan 3 —
 * or MINUS the offset when that octet is fe or ff (the vendor's guard, its changelog 2022.07.12). Its awk prints the octet
 * with %02x, so for offset 3 on fd it would print "100" (a malformed MAC); here every result that leaves 0..ff is taken
 * with the minus instead. The other five octets are copied. */
static inline void omng_mac_derive(const unsigned char base[6], unsigned offset, unsigned char out[6])
{
	unsigned o5 = base[4];
	for (int i = 0; i < 6; i++)
		out[i] = base[i];
	if (o5 == 0xfeu || o5 == 0xffu || o5 + offset > 0xffu)
		out[4] = (unsigned char)(o5 - offset);
	else
		out[4] = (unsigned char)(o5 + offset);
}

/* falcon_base_mac_get's fallback for an absent or malformed ethaddr (stock's U-Boot default) */
static const unsigned char OMNG_MAC_VENDOR_BASE[6] = { 0xac, 0x9a, 0x96, 0x00, 0x00, 0x00 };

/* /lib/falcon.sh falcon_mac_get's port names -> the offset on octet 5: host 0, lan1 1, lct* / lan / lan0 2, wan 3; -1 for any
 * other name (falcon_mac_get printed nothing for one) */
static inline int omng_mac_port_offset(const char *name)
{
	if (!name) return -1;
	if (!strcmp(name, "host")) return 0;
	if (!strcmp(name, "lan1")) return 1;
	if (!strncmp(name, "lct", 3) || !strcmp(name, "lan") || !strcmp(name, "lan0")) return 2;
	if (!strcmp(name, "wan")) return 3;
	return -1;
}

static inline bool omng_mac_unit(const char *ethaddr, unsigned offset, unsigned char out[6])
{
	unsigned char base[6];
	bool own = omng_mac_check(ethaddr, base) == OMNG_MAC_OK;
	omng_mac_derive(own ? base : OMNG_MAC_VENDOR_BASE, offset, out);
	return own;
}

#endif
