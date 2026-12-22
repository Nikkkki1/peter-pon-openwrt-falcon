// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the .7z reader of a release (release.h) — 7-Zip's container (7zFormat.txt) read here, its streams decoded by
 * liblzma's raw decoders.
 *
 * THE CONTAINER: a 32-byte signature header (the 6-byte signature, the version, its CRC, the next header's offset, size and
 * CRC); the next header, or an encoded one (kEncodedHeader: streams info whose one block decodes to the real header). The header
 * holds the main streams info — the packed streams (their position and sizes), the blocks ("folders": coders, bind pairs, the
 * packed streams each takes, the size of each coder's output, a CRC), the substreams (how many files each block holds, their
 * sizes and CRCs) — and the files info (names in UTF-16LE, which entries have no stream). Every file with a stream takes the
 * next substream, block by block.
 * WHAT IS DECODED: a block of ONE coder (Copy, LZMA, LZMA2), or of two — a filter (BCJ x86 / ARM / ARMT / ARM64 / PPC / SPARC /
 * IA64 / RISC-V, or delta) over LZMA / LZMA2 — handed to lzma_raw_decoder as one chain. Any other block (BCJ2 with its four
 * streams, AES) is listed and marked unreadable: its members are not available, and nothing else is affected. Every CRC the
 * archive states (the start header's, the next header's, a block's, a file's) is checked.
 * A block is decoded once, whole, the first time one of its members is read (a release's block is a few MB) and kept.
 */
#include "release.h"
#include <lzma.h>
#include <zlib.h>
#include <stdlib.h>
#include <string.h>

enum {
	K_END = 0, K_HEADER = 1, K_ARCHIVE_PROPS = 2, K_ADD_STREAMS = 3, K_MAIN_STREAMS = 4, K_FILES = 5, K_PACK_INFO = 6,
	K_UNPACK_INFO = 7, K_SUBSTREAMS = 8, K_SIZE = 9, K_CRC = 10, K_FOLDER = 11, K_UNPACK_SIZE = 12, K_NUM_UNPACK = 13,
	K_EMPTY_STREAM = 14, K_EMPTY_FILE = 15, K_NAME = 17, K_ENCODED_HEADER = 23, K_DUMMY = 25,
};

#define SZ_MAX_CODERS 4
#define SZ_MAX_ITEMS  100000u
struct sz_coder {
	uint8_t id[16];
	unsigned idlen, nin, nout;
	const uint8_t *props;
	size_t nprops;
};
struct sz_folder {
	struct sz_coder c[SZ_MAX_CODERS];
	unsigned nc, nin, nout;
	unsigned bind_in[SZ_MAX_CODERS], bind_out[SZ_MAX_CODERS], nbind;
	unsigned packed[SZ_MAX_CODERS], npacked;
	unsigned first_pack;              /* its first packed stream's index */
	uint64_t usize[SZ_MAX_CODERS * 4];/* each coder's output, in coder order */
	uint64_t size;                    /* the block's final output */
	uint32_t crc;
	bool has_crc;
	unsigned nsub;                    /* files with a stream in this block */
	bool readable;
	struct buf out;                   /* the block decoded (once) */
	bool decoded;
};
struct sz_streams {
	uint64_t pack_pos;
	uint64_t *pack_size;
	unsigned npack;
	struct sz_folder *f;
	unsigned nf;
	uint64_t *sub_size;               /* every substream, block by block */
	uint32_t *sub_crc;
	bool *sub_has_crc;
	unsigned nsub;
};
struct sz {
	struct sz_streams st;             /* the main streams */
	uint8_t *hdr;                     /* a decoded header, kept while the archive is open */
};

struct rd {
	const uint8_t *p, *e;
	bool bad;
};

static uint8_t rd_byte(struct rd *r)
{
	if (r->p >= r->e) {
		r->bad = true;
		return 0;
	}
	return *r->p++;
}

/* 7z's NUMBER: the first byte's high bits say how many bytes follow (little-endian) */
static uint64_t rd_num(struct rd *r)
{
	uint8_t first = rd_byte(r), mask = 0x80;
	uint64_t v = 0;
	for (int i = 0; i < 8; i++) {
		if (!(first & mask))
			return v | ((uint64_t)(first & (mask - 1)) << (8 * i));
		v |= (uint64_t)rd_byte(r) << (8 * i);
		mask >>= 1;
	}
	return v;
}

static uint32_t rd_u32(struct rd *r)
{
	uint32_t v = 0;
	for (int i = 0; i < 4; i++)
		v |= (uint32_t)rd_byte(r) << (8 * i);
	return v;
}

static void rd_skip(struct rd *r, uint64_t n)
{
	if (n > (uint64_t)(r->e - r->p))
		r->bad = true;
	else
		r->p += n;
}

/* a bit vector of n items (most significant bit first) into v */
static void rd_bits(struct rd *r, unsigned n, bool *v)
{
	uint8_t b = 0;
	for (unsigned i = 0; i < n; i++) {
		if (!(i & 7))
			b = rd_byte(r);
		v[i] = b & (0x80 >> (i & 7));
	}
}

/* digests: all-defined, or a bit vector; then the defined ones' CRCs */
static void rd_digests(struct rd *r, unsigned n, uint32_t *crc, bool *has)
{
	if (rd_byte(r))
		for (unsigned i = 0; i < n; i++)
			has[i] = true;
	else
		rd_bits(r, n, has);
	for (unsigned i = 0; i < n; i++)
		crc[i] = has[i] ? rd_u32(r) : 0;
}

static bool coder_is(const struct sz_coder *c, const char *hex)
{
	uint8_t id[16];
	size_t n = strlen(hex) / 2;
	for (size_t i = 0; i < n; i++) {
		unsigned v;
		sscanf(hex + 2 * i, "%2x", &v);
		id[i] = (uint8_t)v;
	}
	return c->idlen == n && !memcmp(c->id, id, n);
}

/* liblzma's filter for a 7z coder, LZMA_VLI_UNKNOWN when none */
static lzma_vli coder_filter(const struct sz_coder *c)
{
	static const struct { const char *id; lzma_vli f; } T[] = {
		{ "030101", LZMA_FILTER_LZMA1 }, { "21", LZMA_FILTER_LZMA2 }, { "03030103", LZMA_FILTER_X86 },
		{ "03030205", LZMA_FILTER_POWERPC }, { "03030401", LZMA_FILTER_IA64 }, { "03030501", LZMA_FILTER_ARM },
		{ "03030701", LZMA_FILTER_ARMTHUMB }, { "03030805", LZMA_FILTER_SPARC }, { "0a", LZMA_FILTER_ARM64 },
		{ "0b", LZMA_FILTER_RISCV }, { "03", LZMA_FILTER_DELTA },
	};
	for (size_t i = 0; i < sizeof T / sizeof T[0]; i++)
		if (coder_is(c, T[i].id))
			return T[i].f;
	return LZMA_VLI_UNKNOWN;
}

static bool is_compressor(lzma_vli f)
{
	return f == LZMA_FILTER_LZMA1 || f == LZMA_FILTER_LZMA2;
}

static void folder_parse(struct rd *r, struct sz_folder *f)
{
	f->nc = (unsigned)rd_num(r);
	if (!f->nc || f->nc > SZ_MAX_CODERS) {
		r->bad = true;
		return;
	}
	for (unsigned i = 0; i < f->nc && !r->bad; i++) {
		struct sz_coder *c = &f->c[i];
		uint8_t flags = rd_byte(r);
		c->idlen = flags & 15;
		if (flags & 0x80) {                      /* alternative methods: never written by 7-Zip since 2005 */
			r->bad = true;
			return;
		}
		for (unsigned k = 0; k < c->idlen; k++)
			c->id[k] = rd_byte(r);
		c->nin = c->nout = 1;
		if (flags & 0x10) {
			c->nin = (unsigned)rd_num(r);
			c->nout = (unsigned)rd_num(r);
			if (c->nin > 4 || c->nout > 4)
				r->bad = true;
		}
		if (flags & 0x20) {
			c->nprops = (size_t)rd_num(r);
			c->props = r->p;
			rd_skip(r, c->nprops);
		}
		f->nin += c->nin;
		f->nout += c->nout;
	}
	if (r->bad || !f->nout)
		return;
	f->nbind = f->nout - 1;
	if (f->nbind > SZ_MAX_CODERS) {
		r->bad = true;
		return;
	}
	for (unsigned i = 0; i < f->nbind; i++) {
		f->bind_in[i] = (unsigned)rd_num(r);
		f->bind_out[i] = (unsigned)rd_num(r);
	}
	if (f->nin < f->nbind) {
		r->bad = true;
		return;
	}
	f->npacked = f->nin - f->nbind;
	if (f->npacked > SZ_MAX_CODERS) {
		r->bad = true;
		return;
	}
	if (f->npacked == 1) {
		for (unsigned i = 0; i < f->nin; i++) {
			bool bound = false;
			for (unsigned k = 0; k < f->nbind; k++)
				bound |= f->bind_in[k] == i;
			if (!bound) {
				f->packed[0] = i;
				break;
			}
		}
	} else
		for (unsigned i = 0; i < f->npacked; i++)
			f->packed[i] = (unsigned)rd_num(r);
	/* what this reader decodes: one compressor, or a filter whose input is a compressor's output */
	lzma_vli f0 = coder_filter(&f->c[0]);
	if (f->nc == 1)
		f->readable = f->c[0].nin == 1 && (is_compressor(f0) || coder_is(&f->c[0], "00"));
	else if (f->nc == 2) {
		lzma_vli f1 = coder_filter(&f->c[1]);
		f->readable = f0 != LZMA_VLI_UNKNOWN && !is_compressor(f0) && is_compressor(f1) && f->c[0].nin == 1 &&
			      f->c[1].nin == 1 && f->nbind == 1 && f->bind_in[0] == 0 && f->bind_out[0] == 1 && f->npacked == 1 &&
			      f->packed[0] == 1;
	}
}

static void streams_parse(struct rd *r, struct sz_streams *s)
{
	uint64_t t = rd_num(r);
	if (t == K_PACK_INFO) {
		s->pack_pos = rd_num(r);
		uint64_t np = rd_num(r);
		if (np > SZ_MAX_ITEMS) {
			r->bad = true;
			return;
		}
		s->npack = (unsigned)np;
		s->pack_size = xcalloc(s->npack ? s->npack : 1, sizeof *s->pack_size);
		while (!r->bad && (t = rd_num(r)) != K_END) {
			if (t == K_SIZE)
				for (unsigned i = 0; i < s->npack; i++)
					s->pack_size[i] = rd_num(r);
			else if (t == K_CRC) {
				uint32_t *c = xcalloc(s->npack + 1, sizeof *c);
				bool *h = xcalloc(s->npack + 1, sizeof *h);
				rd_digests(r, s->npack, c, h);
				free(c);
				free(h);
			} else
				r->bad = true;
		}
		t = rd_num(r);
	}
	if (t == K_UNPACK_INFO) {
		if (rd_num(r) != K_FOLDER) {
			r->bad = true;
			return;
		}
		uint64_t nf = rd_num(r);
		if (nf > SZ_MAX_ITEMS || rd_byte(r) != 0) {          /* an "external" folder list: never written */
			r->bad = true;
			return;
		}
		s->nf = (unsigned)nf;
		s->f = xcalloc(s->nf ? s->nf : 1, sizeof *s->f);
		unsigned pk = 0;
		for (unsigned i = 0; i < s->nf && !r->bad; i++) {
			folder_parse(r, &s->f[i]);
			s->f[i].first_pack = pk;
			pk += s->f[i].npacked;
		}
		if (r->bad || pk > s->npack || rd_num(r) != K_UNPACK_SIZE) {
			r->bad = true;
			return;
		}
		for (unsigned i = 0; i < s->nf; i++) {
			struct sz_folder *f = &s->f[i];
			if (f->nout > SZ_MAX_CODERS * 4) {
				r->bad = true;
				return;
			}
			for (unsigned k = 0; k < f->nout; k++)
				f->usize[k] = rd_num(r);
			/* the block's output: the coder output no bind pair takes */
			for (unsigned k = 0; k < f->nout; k++) {
				bool bound = false;
				for (unsigned b = 0; b < f->nbind; b++)
					bound |= f->bind_out[b] == k;
				if (!bound)
					f->size = f->usize[k];
			}
			f->nsub = 1;
		}
		while (!r->bad && (t = rd_num(r)) != K_END) {
			if (t == K_CRC) {
				uint32_t *c = xcalloc(s->nf + 1, sizeof *c);
				bool *h = xcalloc(s->nf + 1, sizeof *h);
				rd_digests(r, s->nf, c, h);
				for (unsigned i = 0; i < s->nf; i++) {
					s->f[i].crc = c[i];
					s->f[i].has_crc = h[i];
				}
				free(c);
				free(h);
			} else
				r->bad = true;
		}
		t = rd_num(r);
	}
	/* the substreams (absent: one per block, the block's size and CRC) */
	uint64_t total = s->nf;
	bool had_sub = t == K_SUBSTREAMS;
	if (had_sub) {
		t = rd_num(r);
		if (t == K_NUM_UNPACK) {
			total = 0;
			for (unsigned i = 0; i < s->nf; i++) {
				uint64_t k = rd_num(r);
				if (k > SZ_MAX_ITEMS) {
					r->bad = true;
					return;
				}
				s->f[i].nsub = (unsigned)k;
				total += k;
			}
			t = rd_num(r);
		}
	}
	if (total > SZ_MAX_ITEMS) {
		r->bad = true;
		return;
	}
	s->nsub = (unsigned)total;
	s->sub_size = xcalloc(s->nsub + 1, sizeof *s->sub_size);
	s->sub_crc = xcalloc(s->nsub + 1, sizeof *s->sub_crc);
	s->sub_has_crc = xcalloc(s->nsub + 1, sizeof *s->sub_has_crc);
	unsigned k = 0;
	bool sizes = t == K_SIZE;
	for (unsigned i = 0; i < s->nf; i++) {
		uint64_t sum = 0;
		for (unsigned j = 0; j + 1 < s->f[i].nsub; j++) {
			uint64_t z = sizes ? rd_num(r) : 0;
			s->sub_size[k++] = z;
			sum += z;
		}
		if (s->f[i].nsub) {
			if (sum > s->f[i].size)
				r->bad = true;
			s->sub_size[k++] = s->f[i].size - sum;
		}
	}
	if (sizes)
		t = rd_num(r);
	/* a block with one substream and a block CRC: that CRC is the file's */
	unsigned unknown = 0;
	k = 0;
	for (unsigned i = 0; i < s->nf; i++) {
		if (s->f[i].nsub == 1 && s->f[i].has_crc) {
			s->sub_crc[k] = s->f[i].crc;
			s->sub_has_crc[k] = true;
		} else
			unknown += s->f[i].nsub;
		k += s->f[i].nsub;
	}
	if (t == K_CRC) {
		uint32_t *c = xcalloc(unknown + 1, sizeof *c);
		bool *h = xcalloc(unknown + 1, sizeof *h);
		rd_digests(r, unknown, c, h);
		unsigned u = 0;
		k = 0;
		for (unsigned i = 0; i < s->nf; i++) {
			if (s->f[i].nsub == 1 && s->f[i].has_crc) {
				k++;
				continue;
			}
			for (unsigned j = 0; j < s->f[i].nsub; j++, k++, u++) {
				s->sub_crc[k] = c[u];
				s->sub_has_crc[k] = h[u];
			}
		}
		free(c);
		free(h);
		t = rd_num(r);
	}
	if (t != K_END)
		r->bad = true;
	if (had_sub && rd_num(r) != K_END)               /* the substreams' end, then the streams info's own */
		r->bad = true;
}

static void streams_free(struct sz_streams *s)
{
	for (unsigned i = 0; i < s->nf; i++)
		buf_free(&s->f[i].out);
	free(s->f);
	free(s->pack_size);
	free(s->sub_size);
	free(s->sub_crc);
	free(s->sub_has_crc);
	memset(s, 0, sizeof *s);
}

/* decode block i of s into its out buffer: 0, or -1 (err) */
static int folder_decode(struct release *r, struct sz_streams *s, unsigned i, char *err, size_t errlen)
{
	struct sz_folder *f = &s->f[i];
	if (f->decoded)
		return 0;
	if (!f->readable) {
		snprintf(err, errlen, "%s: block %u is packed by coders this program does not decode (BCJ2 or encryption)", r->path, i);
		return -1;
	}
	uint64_t off = 32 + s->pack_pos;
	for (unsigned k = 0; k < f->first_pack; k++)
		off += s->pack_size[k];
	uint64_t len = s->pack_size[f->first_pack];
	if (off > r->data.n || len > r->data.n - off || f->size > ((uint64_t)1 << 31)) {
		snprintf(err, errlen, "%s: block %u lies outside the archive (a cut download?)", r->path, i);
		return -1;
	}
	const uint8_t *in = r->data.p + off;
	buf_reset(&f->out);
	if (f->nc == 1 && coder_is(&f->c[0], "00")) {
		if (len != f->size) {
			snprintf(err, errlen, "%s: block %u's sizes disagree", r->path, i);
			return -1;
		}
		buf_add(&f->out, in, (size_t)len);
	} else {
		lzma_filter chain[3];
		memset(chain, 0, sizeof chain);
		unsigned n = 0;
		for (unsigned c = 0; c < f->nc; c++) {
			chain[n].id = coder_filter(&f->c[c]);
			if (lzma_properties_decode(&chain[n], NULL, f->c[c].props, f->c[c].nprops) != LZMA_OK) {
				for (unsigned k = 0; k < n; k++)
					free(chain[k].options);
				snprintf(err, errlen, "%s: block %u's coder properties are not valid", r->path, i);
				return -1;
			}
			n++;
		}
		chain[n].id = LZMA_VLI_UNKNOWN;
		lzma_stream z = LZMA_STREAM_INIT;
		lzma_ret lr = lzma_raw_decoder(&z, chain);
		for (unsigned k = 0; k < n; k++)
			free(chain[k].options);
		if (lr != LZMA_OK) {
			snprintf(err, errlen, "%s: block %u: the decoder did not start (%d)", r->path, i, (int)lr);
			return -1;
		}
		uint8_t *o = xmalloc((size_t)f->size + 1);
		z.next_in = in;
		z.avail_in = (size_t)len;
		z.next_out = o;
		z.avail_out = (size_t)f->size;
		/* LZMA1 carries no end mark here: the block's stated size ends it */
		while (z.avail_out && (lr = lzma_code(&z, LZMA_FINISH)) == LZMA_OK)
			;
		uint64_t got = z.total_out;
		lzma_end(&z);
		if (got != f->size || (lr != LZMA_OK && lr != LZMA_STREAM_END)) {
			free(o);
			snprintf(err, errlen, "%s: block %u does not decode to its size (a damaged archive)", r->path, i);
			return -1;
		}
		buf_add(&f->out, o, (size_t)got);
		free(o);
	}
	if (f->has_crc && (uint32_t)crc32(0, f->out.p, (uInt)f->out.n) != f->crc) {
		buf_free(&f->out);
		snprintf(err, errlen, "%s: block %u fails its CRC (a damaged archive)", r->path, i);
		return -1;
	}
	f->decoded = true;
	return 0;
}

/* UTF-16LE (NUL-terminated) -> UTF-8; *used = the bytes read */
static char *utf16_name(const uint8_t *p, size_t avail, size_t *used)
{
	struct buf b = { 0 };
	size_t i = 0;
	for (; i + 1 < avail; i += 2) {
		uint32_t c = (uint32_t)p[i] | (uint32_t)p[i + 1] << 8;
		if (!c) {
			i += 2;
			break;
		}
		if (c >= 0xd800 && c < 0xdc00 && i + 3 < avail) {
			uint32_t d = (uint32_t)p[i + 2] | (uint32_t)p[i + 3] << 8;
			if (d >= 0xdc00 && d < 0xe000) {
				c = 0x10000 + ((c - 0xd800) << 10) + (d - 0xdc00);
				i += 2;
			}
		}
		uint8_t u[4];
		size_t n;
		if (c < 0x80) {
			u[0] = (uint8_t)c;
			n = 1;
		} else if (c < 0x800) {
			u[0] = (uint8_t)(0xc0 | c >> 6);
			u[1] = (uint8_t)(0x80 | (c & 63));
			n = 2;
		} else if (c < 0x10000) {
			u[0] = (uint8_t)(0xe0 | c >> 12);
			u[1] = (uint8_t)(0x80 | ((c >> 6) & 63));
			u[2] = (uint8_t)(0x80 | (c & 63));
			n = 3;
		} else {
			u[0] = (uint8_t)(0xf0 | c >> 18);
			u[1] = (uint8_t)(0x80 | ((c >> 12) & 63));
			u[2] = (uint8_t)(0x80 | ((c >> 6) & 63));
			u[3] = (uint8_t)(0x80 | (c & 63));
			n = 4;
		}
		buf_add(&b, u, n);
	}
	*used = i;
	if (!b.p)
		buf_adds(&b, "");
	for (size_t k = 0; k < b.n; k++)
		if (b.p[k] == '\\')
			b.p[k] = '/';
	return (char *)b.p;
}

static int files_parse(struct release *r, struct rd *rd, struct sz_streams *s, char *err, size_t errlen)
{
	uint64_t nfiles = rd_num(rd);
	if (nfiles > SZ_MAX_ITEMS) {
		rd->bad = true;
		return RC_REFUSED;
	}
	unsigned nf = (unsigned)nfiles;
	bool *empty = xcalloc(nf + 1, sizeof *empty);
	char **names = xcalloc(nf + 1, sizeof *names);
	for (;;) {
		uint64_t t = rd_num(rd);
		if (rd->bad || t == K_END)
			break;
		uint64_t size = rd_num(rd);
		const uint8_t *start = rd->p;
		if (size > (uint64_t)(rd->e - rd->p)) {
			rd->bad = true;
			break;
		}
		struct rd sub = { rd->p, rd->p + size, false };
		if (t == K_EMPTY_STREAM)
			rd_bits(&sub, nf, empty);
		else if (t == K_NAME) {
			if (rd_byte(&sub) != 0) {                         /* external names: never written */
				rd->bad = true;
				break;
			}
			for (unsigned i = 0; i < nf; i++) {
				size_t used;
				names[i] = utf16_name(sub.p, (size_t)(sub.e - sub.p), &used);
				sub.p += used;
			}
		}
		rd->p = start + size;                                   /* every other property: skipped by its size */
		rd->bad |= sub.bad;
	}
	if (rd->bad) {
		for (unsigned i = 0; i < nf; i++)
			free(names[i]);
		free(names);
		free(empty);
		snprintf(err, errlen, "%s: its list of files is damaged", r->path);
		return RC_REFUSED;
	}
	r->m = xcalloc(nf + 1, sizeof *r->m);
	unsigned folder = 0, sub = 0, insub = 0;
	uint64_t off = 0;
	int rc = RC_OK;
	for (unsigned i = 0; i < nf; i++) {
		struct rel_member *m = &r->m[r->nm++];
		m->name = names[i] ? names[i] : xstrdup("");
		if (empty[i]) {
			m->readable = true;               /* a directory or an empty file: no bytes */
			m->method = -1;
			continue;
		}
		while (folder < s->nf && insub >= s->f[folder].nsub) {
			folder++;
			insub = 0;
			off = 0;
		}
		if (folder >= s->nf || sub >= s->nsub) {
			snprintf(err, errlen, "%s: it lists more files than its blocks hold", r->path);
			rc = RC_REFUSED;
			break;
		}
		m->method = (int)folder;
		m->off = off;
		m->size = s->sub_size[sub];
		m->crc = s->sub_crc[sub];
		m->has_crc = s->sub_has_crc[sub];
		m->readable = s->f[folder].readable;
		off += m->size;
		sub++;
		insub++;
	}
	free(names);
	free(empty);
	return rc;
}

int sz_open(struct release *r, char *err, size_t errlen)
{
	const uint8_t *a = r->data.p;
	size_t n = r->data.n;
	static const uint8_t sig[6] = { '7', 'z', 0xbc, 0xaf, 0x27, 0x1c };
	if (n < 32 || memcmp(a, sig, 6)) {
		snprintf(err, errlen, "%s is not a 7z archive", r->path);
		return RC_REFUSED;
	}
	struct rd h = { a + 12, a + 32, false };
	uint32_t scrc = (uint32_t)a[8] | (uint32_t)a[9] << 8 | (uint32_t)a[10] << 16 | (uint32_t)a[11] << 24;
	if ((uint32_t)crc32(0, a + 12, 20) != scrc) {
		snprintf(err, errlen, "%s: its start header fails its CRC (a damaged archive)", r->path);
		return RC_REFUSED;
	}
	uint64_t noff = 0, nsize = 0;
	for (int i = 0; i < 8; i++)
		noff |= (uint64_t)rd_byte(&h) << (8 * i);
	for (int i = 0; i < 8; i++)
		nsize |= (uint64_t)rd_byte(&h) << (8 * i);
	uint32_t ncrc = rd_u32(&h);
	if (noff > n || nsize > n - 32 || 32 + noff > n - nsize || !nsize) {
		snprintf(err, errlen, "%s: its header lies outside the archive (a cut download?)", r->path);
		return RC_REFUSED;
	}
	const uint8_t *hp = a + 32 + noff;
	if ((uint32_t)crc32(0, hp, (uInt)nsize) != ncrc) {
		snprintf(err, errlen, "%s: its header fails its CRC (a damaged archive)", r->path);
		return RC_REFUSED;
	}
	r->sz = xcalloc(1, sizeof *r->sz);
	struct rd rd = { hp, hp + nsize, false };
	if (hp[0] == K_ENCODED_HEADER) {
		rd.p++;
		struct sz_streams es;
		memset(&es, 0, sizeof es);
		streams_parse(&rd, &es);
		if (rd.bad || es.nf != 1 || folder_decode(r, &es, 0, err, errlen)) {
			if (rd.bad || es.nf != 1)
				snprintf(err, errlen, "%s: its encoded header is damaged", r->path);
			streams_free(&es);
			return RC_REFUSED;
		}
		r->sz->hdr = xmalloc(es.f[0].out.n + 1);
		memcpy(r->sz->hdr, es.f[0].out.p, es.f[0].out.n);
		rd.p = r->sz->hdr;
		rd.e = r->sz->hdr + es.f[0].out.n;
		streams_free(&es);
	}
	if (rd_byte(&rd) != K_HEADER) {
		snprintf(err, errlen, "%s: its header is not one this program reads", r->path);
		return RC_REFUSED;
	}
	uint64_t t = rd_num(&rd);
	if (t == K_ARCHIVE_PROPS) {
		while (!rd.bad && rd_num(&rd) != K_END)
			rd_skip(&rd, rd_num(&rd));
		t = rd_num(&rd);
	}
	if (t == K_ADD_STREAMS) {
		struct sz_streams xs;
		memset(&xs, 0, sizeof xs);
		streams_parse(&rd, &xs);
		streams_free(&xs);
		t = rd_num(&rd);
	}
	if (t == K_MAIN_STREAMS) {
		streams_parse(&rd, &r->sz->st);
		t = rd_num(&rd);
	}
	int rc = RC_OK;
	if (!rd.bad && t == K_FILES) {
		rc = files_parse(r, &rd, &r->sz->st, err, errlen);
		t = rd_num(&rd);
	}
	if (rc == RC_OK && (rd.bad || t != K_END)) {
		snprintf(err, errlen, "%s: its header is damaged", r->path);
		rc = RC_REFUSED;
	}
	return rc;
}

int sz_read(struct release *r, const struct rel_member *m, struct buf *out, char *err, size_t errlen)
{
	buf_reset(out);
	if (m->method < 0) {
		buf_adds(out, "");
		return REL_OK;
	}
	struct sz_streams *s = &r->sz->st;
	if ((unsigned)m->method >= s->nf || folder_decode(r, s, (unsigned)m->method, err, errlen))
		return REL_BROKEN;
	struct sz_folder *f = &s->f[m->method];
	if (m->off > f->out.n || m->size > f->out.n - m->off) {
		snprintf(err, errlen, "%s: %s lies outside its block", r->path, m->name);
		return REL_BROKEN;
	}
	buf_add(out, f->out.p + m->off, (size_t)m->size);
	if (m->has_crc && (uint32_t)crc32(0, out->p, (uInt)out->n) != m->crc) {
		snprintf(err, errlen, "%s: %s fails its CRC in the archive (a damaged archive)", r->path, m->name);
		return REL_BROKEN;
	}
	return REL_OK;
}

void sz_free(struct release *r)
{
	if (!r->sz)
		return;
	streams_free(&r->sz->st);
	free(r->sz->hdr);
	free(r->sz);
	r->sz = NULL;
}
