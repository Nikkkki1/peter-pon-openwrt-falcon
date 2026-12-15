/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "sha256/sha256.h"
#include <string.h>

static inline u32 ror(u32 x, u32 n) { return (x >> n) | (x << (32 - n)); }

static const u32 sha_k[64] = {
	0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
	0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
	0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
	0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
	0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
	0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
	0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
	0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static void sha_block(struct sha256 *c, const u8 *p)
{
	u32 w[64];
	for (u32 i = 0; i < 16; i++)
		w[i] = (u32)p[4 * i] << 24 | (u32)p[4 * i + 1] << 16 | (u32)p[4 * i + 2] << 8 | (u32)p[4 * i + 3];
	for (u32 i = 16; i < 64; i++) {
		u32 s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
		u32 s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
		w[i] = w[i - 16] + s0 + w[i - 7] + s1;
	}
	u32 a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3], e = c->h[4], f = c->h[5], g = c->h[6], h = c->h[7];
	for (u32 i = 0; i < 64; i++) {
		u32 t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
		u32 t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & cc) ^ (b & cc));
		h = g;
		g = f;
		f = e;
		e = d + t1;
		d = cc;
		cc = b;
		b = a;
		a = t1 + t2;
	}
	c->h[0] += a;
	c->h[1] += b;
	c->h[2] += cc;
	c->h[3] += d;
	c->h[4] += e;
	c->h[5] += f;
	c->h[6] += g;
	c->h[7] += h;
	explicit_bzero(w, sizeof w);
}

void sha256_init(struct sha256 *c)
{
	static const u32 iv[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
	                           0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	memcpy(c->h, iv, sizeof iv);
	c->n = 0;
}

void sha256_update(struct sha256 *c, const void *data, size_t n)
{
	const u8 *p = data;
	u32 have = (u32)(c->n & 63);
	c->n += n;
	if (have) {
		size_t k = MIN(n, (size_t)(64 - have));
		memcpy(c->blk + have, p, k);
		p += k;
		n -= k;
		if (have + k < 64) return;
		sha_block(c, c->blk);
	}
	for (; n >= 64; p += 64, n -= 64) sha_block(c, p);
	if (n) memcpy(c->blk, p, n);
}

void sha256_final(struct sha256 *c, u8 out[SHA256_LEN])
{
	u64 bits = c->n * 8;
	static const u8 pad[64] = { 0x80 };
	u32 have = (u32)(c->n & 63);
	sha256_update(c, pad, have < 56 ? 56 - have : 120 - have);
	u8 len[8];
	for (u32 i = 0; i < 8; i++) len[i] = (u8)(bits >> (56 - 8 * i));
	sha256_update(c, len, 8);
	for (u32 i = 0; i < 32; i++) out[i] = (u8)(c->h[i / 4] >> (24 - 8 * (i % 4)));
}

void hmac_sha256_init(struct hmac_sha256 *m, const void *key, size_t klen)
{
	u8 k[64], pad[64];
	memset(k, 0, sizeof k);
	if (klen > sizeof k) {                          /* RFC 2104: a key longer than the block is hashed first */
		struct sha256 t;
		sha256_init(&t);
		sha256_update(&t, key, klen);
		sha256_final(&t, k);
		explicit_bzero(&t, sizeof t);
	} else if (klen) {
		memcpy(k, key, klen);
	}
	for (u32 i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
	sha256_init(&m->in);
	sha256_update(&m->in, pad, 64);
	for (u32 i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
	sha256_init(&m->out);
	sha256_update(&m->out, pad, 64);
	explicit_bzero(k, sizeof k);
	explicit_bzero(pad, sizeof pad);
}

void hmac_sha256_update(struct hmac_sha256 *m, const void *data, size_t n)
{
	sha256_update(&m->in, data, n);
}

void hmac_sha256_final(struct hmac_sha256 *m, u8 out[SHA256_LEN])
{
	u8 ih[SHA256_LEN];
	sha256_final(&m->in, ih);
	sha256_update(&m->out, ih, sizeof ih);
	sha256_final(&m->out, out);
	explicit_bzero(ih, sizeof ih);
	explicit_bzero(m, sizeof *m);
}
