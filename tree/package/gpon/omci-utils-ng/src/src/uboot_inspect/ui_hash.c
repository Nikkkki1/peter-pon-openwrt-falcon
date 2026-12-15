/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui.h"
#include "sha256/sha256.h"
#include <string.h>

static inline u32 rol(u32 x, u32 n) { return (x << n) | (x >> (32 - n)); }

/* ------------------------------------------------------------------------------------------------ MD5 */
static const u32 md5_k[64] = {
	0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
	0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
	0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
	0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
	0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
	0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
	0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
	0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391,
};
static const u8 md5_r[64] = {
	7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
	5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
	4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
	6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
};

static void md5_block(struct ui_md5 *c, const u8 *p)
{
	u32 w[16];
	for (u32 i = 0; i < 16; i++)
		w[i] = (u32)p[4 * i] | (u32)p[4 * i + 1] << 8 | (u32)p[4 * i + 2] << 16 | (u32)p[4 * i + 3] << 24;
	u32 a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3];
	for (u32 i = 0; i < 64; i++) {
		u32 f, g;
		if (i < 16) {
			f = (b & cc) | (~b & d);
			g = i;
		} else if (i < 32) {
			f = (d & b) | (~d & cc);
			g = (5 * i + 1) & 15;
		} else if (i < 48) {
			f = b ^ cc ^ d;
			g = (3 * i + 5) & 15;
		} else {
			f = cc ^ (b | ~d);
			g = (7 * i) & 15;
		}
		u32 t = d;
		d = cc;
		cc = b;
		b = b + rol(a + f + md5_k[i] + w[g], md5_r[i]);
		a = t;
	}
	c->h[0] += a;
	c->h[1] += b;
	c->h[2] += cc;
	c->h[3] += d;
}

void ui_md5_init(struct ui_md5 *c)
{
	c->h[0] = 0x67452301;
	c->h[1] = 0xefcdab89;
	c->h[2] = 0x98badcfe;
	c->h[3] = 0x10325476;
	c->n = 0;
}

void ui_md5_update(struct ui_md5 *c, const u8 *p, u32 n)
{
	u32 have = (u32)(c->n & 63);
	c->n += n;
	if (have) {
		u32 k = MIN(n, 64 - have);
		memcpy(c->blk + have, p, k);
		p += k;
		n -= k;
		if (have + k < 64) return;
		md5_block(c, c->blk);
	}
	for (; n >= 64; p += 64, n -= 64) md5_block(c, p);
	if (n) memcpy(c->blk, p, n);
}

void ui_md5_final(struct ui_md5 *c, u8 out[16])
{
	u64 bits = c->n * 8;
	static const u8 pad[64] = { 0x80 };
	u32 have = (u32)(c->n & 63);
	ui_md5_update(c, pad, have < 56 ? 56 - have : 120 - have);
	u8 len[8];
	for (u32 i = 0; i < 8; i++) len[i] = (u8)(bits >> (8 * i));
	ui_md5_update(c, len, 8);
	for (u32 i = 0; i < 16; i++) out[i] = (u8)(c->h[i / 4] >> (8 * (i % 4)));
}

/* ------------------------------------------------------------------------------------------------ SHA-256 */
void ui_sha256_init(struct ui_sha256 *c) { sha256_init(&c->s); }
void ui_sha256_update(struct ui_sha256 *c, const u8 *p, u32 n) { sha256_update(&c->s, p, n); }
void ui_sha256_final(struct ui_sha256 *c, u8 out[32]) { sha256_final(&c->s, out); }
