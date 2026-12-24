/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "crc32/crc32.h"

/* The tables are made at the first use, 5 KiB of memory: as constants they stood in every program, and a table of checksums does not
 * compress, so each copy took its whole size in the flash. Making one takes some ten thousand instructions, once. Two threads that
 * come first together write the same words; the flag is set behind them. */
static u32 ieee_tab[4][256], aal5_tab[256];
static bool ieee_ready, aal5_ready;

static void ieee_make(void)
{
	for (u32 i = 0; i < 256; i++) {
		u32 c = i;
		for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
		ieee_tab[0][i] = c;
	}
	for (u32 k = 1; k < 4; k++)           /* the CRC of byte i followed by k zero bytes */
		for (u32 i = 0; i < 256; i++) {
			u32 c = ieee_tab[k - 1][i];
			ieee_tab[k][i] = ieee_tab[0][c & 0xff] ^ (c >> 8);
		}
	__atomic_store_n(&ieee_ready, true, __ATOMIC_RELEASE);
}

static void aal5_make(void)
{
	for (u32 i = 0; i < 256; i++) {
		u32 c = i << 24;
		for (int k = 0; k < 8; k++) c = (c << 1) ^ (0x04C11DB7u & (0u - (c >> 31)));
		aal5_tab[i] = c;
	}
	__atomic_store_n(&aal5_ready, true, __ATOMIC_RELEASE);
}

typedef u32 __attribute__((may_alias)) crc_word;

u32 crc32_ieee(u32 crc, const void *p, size_t n)
{
	const u8 *b = p;
	if (!__atomic_load_n(&ieee_ready, __ATOMIC_ACQUIRE)) ieee_make();
	const u32 *t0 = ieee_tab[0], *t1 = ieee_tab[1], *t2 = ieee_tab[2], *t3 = ieee_tab[3];
	crc = ~crc;
	while (n && ((uintptr_t)b & 3)) { crc = t0[(crc ^ *b++) & 0xff] ^ (crc >> 8); n--; }
	for (; n >= 4; n -= 4, b += 4) {
		u32 w = *(const crc_word *)b;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
		w = __builtin_bswap32(w);
#elif !defined(__BYTE_ORDER__) || __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "crc32_ieee: unknown byte order"
#endif
		crc ^= w;
		crc = t3[crc & 0xff] ^ t2[(crc >> 8) & 0xff] ^ t1[(crc >> 16) & 0xff] ^ t0[crc >> 24];
	}
	while (n--) crc = t0[(crc ^ *b++) & 0xff] ^ (crc >> 8);
	return ~crc;
}

u32 crc32_aal5(const void *p, size_t n)
{
	const u8 *b = p;
	u32 crc = 0xffffffffu;
	if (!__atomic_load_n(&aal5_ready, __ATOMIC_ACQUIRE)) aal5_make();
	while (n--) crc = aal5_tab[((crc >> 24) ^ *b++) & 0xff] ^ (crc << 8);
	return ~crc;
}
