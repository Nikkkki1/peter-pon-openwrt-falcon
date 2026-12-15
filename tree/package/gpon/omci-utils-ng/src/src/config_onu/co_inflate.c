/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_inflate.h"
#include "crc32/crc32.h"
#include <string.h>

#define MAXBITS 15
#define MAXLCODES 286
#define MAXDCODES 30
#define MAXCODES (MAXLCODES + MAXDCODES)
#define FIXLCODES 288

struct st {
	const u8 *in;
	u32 inlen, incnt;
	u32 bitbuf, bitcnt;
	u8 *out;
	u32 outcap, outcnt;
	int err;
};

struct huff {
	s16 count[MAXBITS + 1];
	s16 symbol[FIXLCODES];
};

static u32 bits(struct st *s, u32 need)
{
	u32 val = s->bitbuf;
	while (s->bitcnt < need) {
		if (s->incnt == s->inlen) {
			if (!s->err) s->err = CO_INF_EINPUT;
			return 0;
		}
		val |= (u32)s->in[s->incnt++] << s->bitcnt;
		s->bitcnt += 8;
	}
	s->bitbuf = need < 32 ? val >> need : 0;
	s->bitcnt -= need;
	return need < 32 ? val & ((1u << need) - 1) : val;
}

static int stored(struct st *s)
{
	s->bitbuf = 0;                                /* discard the rest of the current byte */
	s->bitcnt = 0;
	if (s->inlen - s->incnt < 4) return CO_INF_EINPUT;
	u32 len = (u32)s->in[s->incnt] | (u32)s->in[s->incnt + 1] << 8;
	u32 nlen = (u32)s->in[s->incnt + 2] | (u32)s->in[s->incnt + 3] << 8;
	s->incnt += 4;
	if (len != (~nlen & 0xffff)) return CO_INF_ESTORED;
	if (s->inlen - s->incnt < len) return CO_INF_EINPUT;
	if (s->outcap - s->outcnt < len) return CO_INF_EOUTPUT;
	memcpy(s->out + s->outcnt, s->in + s->incnt, len);
	s->outcnt += len;
	s->incnt += len;
	return 0;
}

/* Build the canonical decoding tables from code lengths. Returns 0 for a complete code, > 0 for an incomplete
 * one (the number of unused codes), < 0 for an over-subscribed one. */
static int construct(struct huff *h, const s16 *length, u32 n)
{
	s16 offs[MAXBITS + 1];
	for (u32 len = 0; len <= MAXBITS; len++) h->count[len] = 0;
	for (u32 sym = 0; sym < n; sym++) h->count[length[sym]]++;
	if ((u32)h->count[0] == n) return 0;          /* no codes: complete, decode() will fail on use */
	int left = 1;
	for (u32 len = 1; len <= MAXBITS; len++) {
		left <<= 1;
		left -= h->count[len];
		if (left < 0) return left;
	}
	offs[1] = 0;
	for (u32 len = 1; len < MAXBITS; len++) offs[len + 1] = (s16)(offs[len] + h->count[len]);
	for (u32 sym = 0; sym < n; sym++)
		if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (s16)sym;
	return left;
}

static int decode(struct st *s, const struct huff *h)
{
	int code = 0, first = 0, index = 0;
	for (u32 len = 1; len <= MAXBITS; len++) {
		code |= (int)bits(s, 1);
		if (s->err) return s->err;
		int count = h->count[len];
		if (code - count < first) return h->symbol[index + (code - first)];
		index += count;
		first += count;
		first <<= 1;
		code <<= 1;
	}
	return CO_INF_ECODE;                           /* ran out of codes */
}

static const u16 lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99,
			       115, 131, 163, 195, 227, 258 };
static const u8 lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025,
			       1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const u8 dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12,
			     13, 13 };

static int codes(struct st *s, const struct huff *lencode, const struct huff *distcode)
{
	for (;;) {
		int symbol = decode(s, lencode);
		if (symbol < 0) return symbol;
		if (symbol < 256) {
			if (s->outcnt == s->outcap) return CO_INF_EOUTPUT;
			s->out[s->outcnt++] = (u8)symbol;
		} else if (symbol == 256) {
			return 0;
		} else {
			symbol -= 257;
			if (symbol >= 29) return CO_INF_ECODE;
			u32 len = lbase[symbol] + bits(s, lext[symbol]);
			int ds = decode(s, distcode);
			if (ds < 0) return ds;
			if (ds >= 30) return CO_INF_ECODE;
			u32 dist = dbase[ds] + bits(s, dext[ds]);
			if (s->err) return s->err;
			if (dist > s->outcnt) return CO_INF_EDIST;
			if (s->outcap - s->outcnt < len) return CO_INF_EOUTPUT;
			for (u32 i = 0; i < len; i++, s->outcnt++) s->out[s->outcnt] = s->out[s->outcnt - dist];
		}
	}
}

static int fixed(struct st *s)
{
	struct huff lencode, distcode;
	s16 lengths[FIXLCODES];
	u32 sym = 0;
	for (; sym < 144; sym++) lengths[sym] = 8;
	for (; sym < 256; sym++) lengths[sym] = 9;
	for (; sym < 280; sym++) lengths[sym] = 7;
	for (; sym < FIXLCODES; sym++) lengths[sym] = 8;
	construct(&lencode, lengths, FIXLCODES);
	for (sym = 0; sym < MAXDCODES; sym++) lengths[sym] = 5;
	construct(&distcode, lengths, MAXDCODES);
	return codes(s, &lencode, &distcode);
}

static int dynamic(struct st *s)
{
	static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
	s16 lengths[MAXCODES];
	struct huff lencode, distcode;
	u32 nlen = bits(s, 5) + 257;
	u32 ndist = bits(s, 5) + 1;
	u32 ncode = bits(s, 4) + 4;
	if (s->err) return s->err;
	if (nlen > MAXLCODES || ndist > MAXDCODES) return CO_INF_ECODE;
	u32 index;
	for (index = 0; index < ncode; index++) lengths[order[index]] = (s16)bits(s, 3);
	for (; index < 19; index++) lengths[order[index]] = 0;
	if (s->err) return s->err;
	if (construct(&lencode, lengths, 19) != 0) return CO_INF_ECODE;   /* require a complete code set here */
	index = 0;
	while (index < nlen + ndist) {
		int symbol = decode(s, &lencode);
		if (symbol < 0) return symbol;
		if (symbol < 16) {
			lengths[index++] = (s16)symbol;
		} else {
			s16 len = 0;
			u32 rep;
			if (symbol == 16) {
				if (index == 0) return CO_INF_ECODE;          /* repeat with no previous length */
				len = lengths[index - 1];
				rep = 3 + bits(s, 2);
			} else if (symbol == 17) {
				rep = 3 + bits(s, 3);
			} else {
				rep = 11 + bits(s, 7);
			}
			if (s->err) return s->err;
			if (index + rep > nlen + ndist) return CO_INF_ECODE;
			while (rep--) lengths[index++] = len;
		}
	}
	if (lengths[256] == 0) return CO_INF_ECODE;                      /* no end-of-block code */
	int err = construct(&lencode, lengths, nlen);
	if (err && (err < 0 || nlen != (u32)(lencode.count[0] + lencode.count[1]))) return CO_INF_ECODE;
	err = construct(&distcode, lengths + nlen, ndist);
	if (err && (err < 0 || ndist != (u32)(distcode.count[0] + distcode.count[1]))) return CO_INF_ECODE;
	return codes(s, &lencode, &distcode);
}

long co_inflate(const u8 *in, u32 inlen, u32 *consumed, u8 *out, u32 outcap)
{
	struct st s = { in, inlen, 0, 0, 0, out, outcap, 0, 0 };
	int last, err = 0;
	do {
		last = (int)bits(&s, 1);
		u32 type = bits(&s, 2);
		if (s.err) return s.err;
		if (type == 0) err = stored(&s);
		else if (type == 1) err = fixed(&s);
		else if (type == 2) err = dynamic(&s);
		else err = CO_INF_EBLOCK;
		if (!err && s.err) err = s.err;
	} while (!err && !last);
	if (err) return err;
	if (consumed) *consumed = s.incnt;             /* unused bits of the last byte are padding */
	return (long)s.outcnt;
}

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

long co_gunzip(const u8 *in, u32 inlen, u8 *out, u32 outcap)
{
	if (inlen < 18) return CO_INF_EGZHDR;
	if (in[0] != 0x1f || in[1] != 0x8b || in[2] != 8 || (in[3] & 0xe0)) return CO_INF_EGZHDR;
	u8 flg = in[3];
	u32 p = 10;
	if (flg & 4) {                                  /* FEXTRA */
		if (inlen - p < 2) return CO_INF_EGZHDR;
		u32 xlen = (u32)in[p] | (u32)in[p + 1] << 8;
		p += 2;
		if (inlen - p < xlen) return CO_INF_EGZHDR;
		p += xlen;
	}
	for (int f = 8; f <= 16; f <<= 1) {             /* FNAME, FCOMMENT: NUL-terminated */
		if (!(flg & f)) continue;
		while (p < inlen && in[p]) p++;
		if (p == inlen) return CO_INF_EGZHDR;
		p++;
	}
	if (flg & 2) {                                  /* FHCRC: low 16 bits of the CRC32 of the header */
		if (inlen - p < 2) return CO_INF_EGZHDR;
		u32 hc = (u32)in[p] | (u32)in[p + 1] << 8;
		if ((crc32_ieee(0, in, p) & 0xffff) != hc) return CO_INF_EGZCRC;
		p += 2;
	}
	if (inlen - p < 8) return CO_INF_EGZHDR;
	u32 used = 0;
	long n = co_inflate(in + p, inlen - p - 8, &used, out, outcap);
	if (n < 0) return n;
	p += used;
	if (inlen - p < 8) return CO_INF_EINPUT;
	if (le32(in + p) != crc32_ieee(0, out, (size_t)n) || le32(in + p + 4) != (u32)n) return CO_INF_EGZCRC;
	if (p + 8 != inlen) return CO_INF_ETRAIL;
	return n;
}

const char *co_inflate_strerror(long code)
{
	switch (code) {
	case CO_INF_EINPUT: return "truncated compressed data";
	case CO_INF_EOUTPUT: return "decompressed data too large";
	case CO_INF_EBLOCK: return "invalid deflate block type";
	case CO_INF_ESTORED: return "invalid stored block";
	case CO_INF_ECODE: return "invalid deflate code";
	case CO_INF_EDIST: return "invalid deflate distance";
	case CO_INF_EGZHDR: return "not a gzip stream";
	case CO_INF_EGZCRC: return "gzip checksum mismatch";
	case CO_INF_ETRAIL: return "data after the gzip stream";
	default: return "inflate error";
	}
}
