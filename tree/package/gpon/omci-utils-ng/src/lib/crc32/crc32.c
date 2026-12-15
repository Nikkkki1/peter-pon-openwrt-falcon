/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "crc32/crc32.h"
#include "crc32/crc32_tab.h"

typedef u32 __attribute__((may_alias)) crc_word;

u32 crc32_ieee(u32 crc, const void *p, size_t n)
{
	const u8 *b = p;
	const u32 *t1 = crc32_ieee_slice[0], *t2 = crc32_ieee_slice[1], *t3 = crc32_ieee_slice[2];
	crc = ~crc;
	while (n && ((uintptr_t)b & 3)) { crc = crc32_ieee_tab[(crc ^ *b++) & 0xff] ^ (crc >> 8); n--; }
	for (; n >= 4; n -= 4, b += 4) {
		u32 w = *(const crc_word *)b;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
		w = __builtin_bswap32(w);
#elif !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "crc32_ieee: unknown byte order"
#endif
		crc ^= w;
		crc = t3[crc & 0xff] ^ t2[(crc >> 8) & 0xff] ^ t1[(crc >> 16) & 0xff] ^ crc32_ieee_tab[crc >> 24];
	}
	while (n--) crc = crc32_ieee_tab[(crc ^ *b++) & 0xff] ^ (crc >> 8);
	return ~crc;
}

u32 crc32_aal5(const void *p, size_t n)
{
	const u8 *b = p;
	u32 crc = 0xffffffffu;
	while (n--) crc = crc32_aal5_tab[((crc >> 24) ^ *b++) & 0xff] ^ (crc << 8);
	return ~crc;
}
