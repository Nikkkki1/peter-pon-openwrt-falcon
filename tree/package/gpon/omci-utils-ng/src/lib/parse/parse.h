/* SPDX-License-Identifier: GPL-2.0-only */
/* parse.h — strict integer parsers (PURE: host tests too).
 * Why ours: strtoul/strtol accept what a configuration value must refuse — a leading '-' on an unsigned (wrapped round), no
 * digits at all (0), trailing garbage (only visible through endptr), overflow only through errno — and give no whole-string
 * form; these return the verdict. */
#ifndef LIB_PARSE_H
#define LIB_PARSE_H

#include "base/base.h"

/* Parse an integer at s. base 0 = C rules (0x.. hex, 0.. octal, else decimal); 10/16/8 explicit (a "0x" prefix is accepted
 * for base 16). Leading spaces/tabs and one sign ('+' always, '-' only for the signed forms) are accepted. *end (may be NULL)
 * receives the first unparsed byte. Returns 0, -EINVAL (no digits) or -ERANGE (overflow; *out untouched). The _full variants
 * also require the WHOLE string to be consumed (trailing '\n' / spaces tolerated) — use them for configuration values. */
int parse_u64(const char *s, const char **end, int base, u64 *out);
int parse_s64(const char *s, const char **end, int base, s64 *out);
int parse_u32(const char *s, const char **end, int base, u32 *out);
int parse_s32(const char *s, const char **end, int base, s32 *out);
int parse_u32_full(const char *s, int base, u32 *out);
int parse_s32_full(const char *s, int base, s32 *out);
int parse_u64_full(const char *s, int base, u64 *out);
/* "aa:bb:cc:dd:ee:ff" (also '-' separated) -> 6 bytes. */
int parse_mac(const char *s, u8 mac[6]);

#endif
