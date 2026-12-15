/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_LOID_H
#define OMNG_LOID_H

enum { OMNG_LOID_ENV = 0, OMNG_LOID_CONFIG = 1, OMNG_LOID_REFUSED = 2 };   /* where credential i comes from */
#define OMNG_LOID_MAX 24                                                     /* the longer field: out holds MAX + 1 */
#define OMNG_LOID_LEN(i) ((i) ? 12u : 24u)
#define OMNG_LOID_KEY(i) ((i) ? "gpon.onu.omci_lpwd" : "gpon.onu.omci_loid")
#define OMNG_LOID_ENVNAME(i) ((i) ? "omci_lpwd" : "omci_loid")

/* raw = the TRIMMED text; out (>= OMNG_LOID_MAX + 1 bytes) is written only for OMNG_LOID_CONFIG */
static inline unsigned char omng_loid_config(const char *raw, unsigned len, char *out)
{
	unsigned n = 0, i;
	if (!raw[0])
		return OMNG_LOID_ENV;
	while (n < len && raw[n]) {
		if ((unsigned char)raw[n] & 0x80u)
			return OMNG_LOID_REFUSED;
		n++;
	}
	for (i = 0; i < n && raw[i] != '\n'; i++)
		out[i] = raw[i];
	out[i] = 0;
	return OMNG_LOID_CONFIG;
}

#endif
