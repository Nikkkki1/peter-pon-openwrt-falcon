/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_IDENT_H
#define OMNG_IDENT_H

#include "base/base.h"

#define OMNG_ID_VENDOR_LEN 4u    /* ONU-G attribute 1, EEPROM A2[532..535] (sfp_i2c -i7) */
#define OMNG_ID_EQUIP_LEN 20u    /* ONU2-G attribute 1, EEPROM A2[512..531] (sfp_i2c -i6) */

/* one decoded byte from *s (which must not be at its NUL); advances *s past it */
static inline u8 omng_ident_next(const char **sp)
{
	const char *s = *sp;
	u8 b;
	if (s[0] == '\\' && s[1] == '0') {
		b = 0;
		s += 2;
	} else if (s[0] == '\\' && s[1] == 'x' && hex_digit(s[2]) >= 0 && hex_digit(s[3]) >= 0) {
		b = (u8)(hex_digit(s[2]) << 4 | hex_digit(s[3]));
		s += 4;
	} else {
		b = (u8)*s++;
	}
	*sp = s;
	return b;
}

/* Decode the text s (NUL-terminated) into out[0..cap), zero-filling the rest of out. Returns the number of bytes the
 * WHOLE text decodes to (may be larger than cap: the caller sees a value that does not fit). */
static inline u32 omng_ident_decode(const char *s, u8 *out, u32 cap)
{
	u32 n = 0, i;
	for (i = 0; i < cap; i++) out[i] = 0;
	while (*s) {
		u8 b = omng_ident_next(&s);
		if (n < cap) out[n] = b;
		n++;
	}
	return n;
}

/* true when the text fits a field of len bytes: every byte it decodes to at index >= len is 0x00 (trailing padding
 * beyond the field is harmless — the stock default `MA5671A-G1` + eleven "\0" decodes to 21 bytes for a 20-byte
 * field — but a character that would not reach the wire is refused) */
static inline bool omng_ident_fits(const char *s, u32 len)
{
	u32 n = 0;
	while (*s) {
		u8 b = omng_ident_next(&s);
		if (n >= len && b) return false;
		n++;
	}
	return true;
}

/* true when every byte after the first 0x00 in b[0..n) is 0x00 too: the value can be passed as a C string (an argv
 * element, which is how config_onu hands it to sfp_i2c -s) and comes back byte for byte after the field's 0x00 padding */
static inline bool omng_ident_tail_zero(const u8 *b, u32 n)
{
	u32 i = 0;
	while (i < n && b[i]) i++;
	for (; i < n; i++)
		if (b[i]) return false;
	return true;
}

/* b[0..n) as text in the grammar above: trailing 0x00 dropped, every byte outside 0x20..0x7e and the backslash as
 * "\xNN" (lowercase). out needs 4 * n + 1 bytes. Returns the length. */
static inline u32 omng_ident_render(const u8 *b, u32 n, char *out)
{
	static const char hx[] = "0123456789abcdef";
	u32 end = n, i, o = 0;
	while (end && b[end - 1] == 0) end--;
	for (i = 0; i < end; i++) {
		u8 c = b[i];
		if (c < 0x20 || c > 0x7e || c == '\\') {
			out[o++] = '\\';
			out[o++] = 'x';
			out[o++] = hx[c >> 4];
			out[o++] = hx[c & 15];
		} else {
			out[o++] = (char)c;
		}
	}
	out[o] = 0;
	return o;
}

#endif
