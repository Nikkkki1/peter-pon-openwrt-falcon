/* SPDX-License-Identifier: GPL-2.0-only */
/* si_erofs.c — a read-only EROFS reader for slot_inspect: superblock + compression configs, compact and extended inodes,
 * flat (plain / tail-inline) data, compressed data (full and compact lcluster indexes, big pclusters, tail-packed inline
 * pclusters, fragments in the packed inode, partially referenced pclusters), directories, symlinks.
 * Decoders: MicroLZMA (xz-embedded) and the two uncompressed pcluster forms (shifted, interlaced); LZ4 / DEFLATE / Zstd
 * pclusters are an error code (erofs_comp_unsupported). Our image is lzma (image.mk EROFSCOMP, falcon.mk dictsize).
 * The format follows the on-disk definitions in the Linux 6.12 tree (fs/erofs/erofs_fs.h) and the mapping rules of its
 * zmap.c / data.c / decompressor.c, re-implemented here (independently written; little endian throughout). PURE. */
#include "si.h"
#include "xz.h"
#include "arena/arena.h"
#include <string.h>
#include <errno.h>

#define EROFS_MAGIC       0xE0F5E1E2u
#define EROFS_SB_OFF      1024u

#define IC_ZERO_PADDING   0x0001u
#define IC_COMPR_CFGS     0x0002u      /* == BIG_PCLUSTER */
#define IC_CHUNKED        0x0004u
#define IC_DEVICE_TABLE   0x0008u      /* == COMPR_HEAD2 */
#define IC_ZTAILPACKING   0x0010u
#define IC_FRAGMENTS      0x0020u      /* == DEDUPE */
#define IC_XATTR_PREFIXES 0x0040u
#define IC_ALL            (IC_ZERO_PADDING | IC_COMPR_CFGS | IC_CHUNKED | IC_DEVICE_TABLE | IC_ZTAILPACKING | IC_FRAGMENTS | \
                           IC_XATTR_PREFIXES)   /* 0x7F: every incompat feature this reader knows */

enum { L_FLAT_PLAIN = 0, L_COMP_FULL = 1, L_FLAT_INLINE = 2, L_COMP_COMPACT = 3, L_CHUNK = 4 };
enum { ALG_LZ4 = 0, ALG_LZMA = 1, ALG_DEFLATE = 2, ALG_ZSTD = 3, ALG_SHIFTED = 4, ALG_INTERLACED = 5 };
enum { LT_PLAIN = 0, LT_HEAD1 = 1, LT_NONHEAD = 2, LT_HEAD2 = 3 };

#define ZA_COMPACTED_2B   0x0001u      /* compact indexes; for FULL indexes the same bit means "extents" */
#define ZA_BIG_PCLUSTER_1 0x0002u
#define ZA_BIG_PCLUSTER_2 0x0004u
#define ZA_INLINE_PCLUSTER 0x0008u
#define ZA_INTERLACED     0x0010u
#define ZA_FRAGMENT       0x0020u
#define LI_PARTIAL_REF    0x8000u
#define LI_D0_CBLKCNT     0x0800u
#define PCLUSTER_MAX_DSIZE (12u << 20)

/* map flags */
#define MF_MAPPED   1u
#define MF_META     2u
#define MF_FRAGMENT 4u

struct ino {
	u64 nid, iloc, size;
	u32 isize, xsize, raw_blkaddr;
	u16 mode;
	u8 layout;
	/* compressed */
	bool zinit;
	u16 zadvise;
	u8 alg[2], lcbits;
	u16 idata_size;
	u64 fragoff;
	u64 tail_headlcn;
	bool whole_fragment;
};

struct zrec {
	u64 lcn;
	u8 type, headtype;
	u16 clusterofs;
	u16 delta[2];
	u32 pblk, cblks;
	u64 nextpackoff;
	bool partialref;
};

struct zmap {
	u64 la, llen, pa, plen;
	u32 flags;
	u8 alg;
	bool partial;
};

struct erofs {
	struct si *s;
	u64 base, bytes;
	u32 bs, meta_blkaddr, incompat;
	u8 bbits;
	u16 algs;
	u64 root_nid, packed_nid;
	u32 dict;
	struct xz_dec_microlzma *lz;
	/* one-block metadata cache x 2 */
	u8 *cbuf[2];
	u64 cblk[2];
	bool cvalid[2];
	u32 rr;
	u8 *dirblk;
	u32 depth;                  /* packed-inode recursion guard */
	struct ino packed;
	bool packed_ok;
};

static int bad(struct erofs *e, const char *code)
{
	si_error(e->s, code);
	return -EIO;
}

bool si_erofs_probe(struct si *s, u64 off)
{
	u8 m[4];
	return off + EROFS_SB_OFF + 128u <= s->io.size && si_read(s, off + EROFS_SB_OFF, m, 4) == 0 &&
	       si_le32(m) == EROFS_MAGIC;
}

/* raw bytes of the file system (relative position), inside its size */
static int fsread(struct erofs *e, u64 pos, void *buf, u32 n)
{
	if (pos > e->bytes || n > e->bytes - pos) return bad(e, "erofs_beyond_fs");
	return si_read(e->s, e->base + pos, buf, n);
}

/* n bytes at pos through the block cache (may straddle blocks) */
static int mcopy(struct erofs *e, u64 pos, void *dst, u32 n)
{
	u8 *d = dst;
	while (n) {
		u64 blk = pos >> e->bbits;
		u32 o = (u32)(pos & (e->bs - 1u)), k = MIN(n, e->bs - o);
		int c = -1;
		for (int i = 0; i < 2; i++)
			if (e->cvalid[i] && e->cblk[i] == blk) c = i;
		if (c < 0) {
			c = (int)e->rr;
			e->rr ^= 1u;
			e->cvalid[c] = false;
			if (fsread(e, blk << e->bbits, e->cbuf[c], e->bs) < 0) return -EIO;
			e->cblk[c] = blk;
			e->cvalid[c] = true;
		}
		memcpy(d, e->cbuf[c] + o, k);
		d += k;
		pos += k;
		n -= k;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ inodes */
static int iget(struct erofs *e, u64 nid, struct ino *i)
{
	memset(i, 0, sizeof *i);
	if (nid > (e->bytes >> 5)) return bad(e, "erofs_inode_bad");
	i->nid = nid;
	i->iloc = ((u64)e->meta_blkaddr << e->bbits) + (nid << 5);
	u8 b[64];
	if (mcopy(e, i->iloc, b, 32) < 0) return -EIO;
	u16 fmt = si_le16(b);
	if (fmt & ~0x000Fu) return bad(e, "erofs_inode_bad");
	i->layout = (u8)((fmt >> 1) & 7u);
	u16 icount;
	if (fmt & 1u) {                                          /* extended, 64 bytes */
		if (mcopy(e, i->iloc, b, 64) < 0) return -EIO;
		i->isize = 64;
		icount = si_le16(b + 2);
		i->mode = si_le16(b + 4);
		i->size = si_le64(b + 8);
		i->raw_blkaddr = si_le32(b + 16);
	} else {
		i->isize = 32;
		icount = si_le16(b + 2);
		i->mode = si_le16(b + 4);
		i->size = si_le32(b + 8);
		i->raw_blkaddr = si_le32(b + 16);
	}
	i->xsize = icount ? 12u + 4u * (icount - 1u) : 0u;
	if (i->layout > L_CHUNK) return bad(e, "erofs_inode_bad");
	if (i->size > ((u64)1 << 40)) return bad(e, "erofs_inode_bad");
	return 0;
}

/* ------------------------------------------------------------------------------------------------ compressed: mapping */
static u64 align8(u64 v) { return (v + 7u) & ~(u64)7u; }

static int load_full(struct erofs *e, struct ino *i, struct zrec *m, u64 lcn)
{
	u64 pos = align8(i->iloc + i->isize + i->xsize) + 8u + 8u + lcn * 8u;
	u8 d[8];
	if (mcopy(e, pos, d, 8) < 0) return -EIO;
	m->lcn = lcn;
	m->nextpackoff = pos + 8u;
	u16 adv = si_le16(d);
	m->type = (u8)(adv & 3u);
	if (m->type == LT_NONHEAD) {
		m->clusterofs = (u16)(1u << i->lcbits);
		m->delta[0] = si_le16(d + 4);
		if (m->delta[0] & LI_D0_CBLKCNT) {
			if (!(i->zadvise & (ZA_BIG_PCLUSTER_1 | ZA_BIG_PCLUSTER_2))) return bad(e, "erofs_map_bad");
			m->cblks = m->delta[0] & ~LI_D0_CBLKCNT;
			m->delta[0] = 1;
		}
		m->delta[1] = si_le16(d + 6);
	} else {
		m->partialref = (adv & LI_PARTIAL_REF) != 0;
		m->clusterofs = si_le16(d + 2);
		m->pblk = si_le32(d + 4);
	}
	return 0;
}

static u32 cbits(const u8 *in, u32 lobits, u32 pos, u8 *type)
{
	u32 v = si_le32(in + pos / 8u) >> (pos & 7u);
	*type = (u8)((v >> lobits) & 3u);
	return v & ((1u << lobits) - 1u);
}

static u16 la_distance(const u8 *in, u32 lobits, u32 encbits, u32 vcnt, int i)
{
	u32 lo = 0, d1 = 0;
	u8 t;
	do {
		lo = cbits(in, lobits, encbits * (u32)i, &t);
		if (t != LT_NONHEAD) return (u16)d1;
		++d1;
	} while ((u32)++i < vcnt);
	if (!(lo & LI_D0_CBLKCNT)) d1 += lo - 1u;
	return (u16)d1;
}

static int load_compact(struct erofs *e, struct ino *i, struct zrec *m, u64 lcn, bool lookahead)
{
	const u64 ebase = align8(i->iloc + i->isize + i->xsize) + 8u;
	const u32 lcb = i->lcbits;
	const u64 total = (i->size + e->bs - 1u) >> e->bbits;
	const bool big = (i->zadvise & ZA_BIG_PCLUSTER_1) != 0;
	if (lcn >= total || lcb > 14u) return bad(e, "erofs_map_bad");
	m->lcn = lcn;
	u32 c4 = (u32)(((32u - ebase % 32u) / 4u) & 7u);
	u64 c2 = 0;
	if ((i->zadvise & ZA_COMPACTED_2B) && c4 < total) c2 = ((total - c4) / 16u) * 16u;
	u64 pos = ebase;
	u32 ash = 2;
	if (lcn >= c4) {
		pos += (u64)c4 * 4u;
		lcn -= c4;
		if (lcn < c2) {
			ash = 1;
		} else {
			pos += c2 * 2u;
			lcn -= c2;
		}
	}
	pos += lcn << ash;
	u32 vcnt;
	if (ash == 2 && lcb <= 14u) vcnt = 2;
	else if (ash == 1 && lcb <= 12u) vcnt = 16;
	else return bad(e, "erofs_map_bad");
	const u32 pack = vcnt << ash;                           /* 8 or 32 bytes */
	u8 in[32];
	u64 pstart = pos & ~(u64)(pack - 1u);
	if (mcopy(e, pstart, in, pack) < 0) return -EIO;
	m->nextpackoff = pstart + pack;
	const u32 lobits = MAX(lcb, 12u);
	const u32 enc = (pack - 4u) * 8u / vcnt;
	int k = (int)((pos - pstart) >> ash);
	u8 t;
	u32 lo = cbits(in, lobits, enc * (u32)k, &t);
	m->type = t;
	if (t == LT_NONHEAD) {
		m->clusterofs = (u16)(1u << lcb);
		if (lookahead) m->delta[1] = la_distance(in, lobits, enc, vcnt, k);
		if (lo & LI_D0_CBLKCNT) {
			if (!big) return bad(e, "erofs_map_bad");
			m->cblks = lo & ~LI_D0_CBLKCNT;
			m->delta[0] = 1;
			return 0;
		} else if ((u32)k + 1u != vcnt) {
			m->delta[0] = (u16)lo;
			return 0;
		}
		/* the last entry of a pack keeps delta[1]; delta[0] comes from the one before */
		lo = cbits(in, lobits, enc * (u32)(k - 1), &t);
		if (t != LT_NONHEAD) lo = 0;
		else if (lo & LI_D0_CBLKCNT) lo = 1;
		m->delta[0] = (u16)(lo + 1u);
		return 0;
	}
	m->clusterofs = (u16)lo;
	m->delta[0] = 0;
	u32 nblk;
	if (!big) {
		nblk = 1;
		while (k > 0) {
			--k;
			lo = cbits(in, lobits, enc * (u32)k, &t);
			if (t == LT_NONHEAD) k -= (int)lo;
			if (k >= 0) ++nblk;
		}
	} else {
		nblk = 0;
		while (k > 0) {
			--k;
			lo = cbits(in, lobits, enc * (u32)k, &t);
			if (t == LT_NONHEAD) {
				if (lo & LI_D0_CBLKCNT) {
					--k;
					nblk += lo & ~LI_D0_CBLKCNT;
					continue;
				}
				if (lo <= 1u) return bad(e, "erofs_map_bad");
				k -= (int)lo - 2;
				continue;
			}
			++nblk;
		}
	}
	m->pblk = si_le32(in + pack - 4u) + nblk;
	return 0;
}

static int load_lcluster(struct erofs *e, struct ino *i, struct zrec *m, u64 lcn, bool lookahead)
{
	int r = i->layout == L_COMP_COMPACT ? load_compact(e, i, m, lcn, lookahead) : load_full(e, i, m, lcn);
	if (r < 0) return r;
	if (m->type != LT_NONHEAD && m->clusterofs >= (1u << i->lcbits)) return bad(e, "erofs_map_bad");
	return 0;
}

static int lookback(struct erofs *e, struct ino *i, struct zrec *m, struct zmap *map, u32 dist)
{
	u32 guard = 0;
	while (m->lcn >= dist) {
		u64 lcn = m->lcn - dist;
		int r = load_lcluster(e, i, m, lcn, false);
		if (r < 0) return r;
		if (m->type == LT_NONHEAD) {
			dist = m->delta[0];
			if (!dist || ++guard > 1u << 16) break;
			continue;
		}
		m->headtype = m->type;
		map->la = (lcn << i->lcbits) | m->clusterofs;
		return 0;
	}
	return bad(e, "erofs_map_bad");
}

static int compressedlen(struct erofs *e, struct ino *i, struct zrec *m, struct zmap *map)
{
	bool b1 = i->zadvise & ZA_BIG_PCLUSTER_1, b2 = i->zadvise & ZA_BIG_PCLUSTER_2;
	u64 lcn = m->lcn + 1u;
	if ((m->headtype == LT_HEAD1 && !b1) || ((m->headtype == LT_PLAIN || m->headtype == LT_HEAD2) && !b2) ||
	    (lcn << i->lcbits) >= i->size)
		m->cblks = 1;
	if (!m->cblks) {
		int r = load_lcluster(e, i, m, lcn, false);
		if (r < 0) return r;
		if (m->type == LT_NONHEAD && m->delta[0] != 1) return bad(e, "erofs_map_bad");
		if (m->type != LT_NONHEAD || !m->cblks) m->cblks = 1;
	}
	map->plen = (u64)m->cblks << e->bbits;
	return 0;
}

/* the whole extent's decompressed length (the kernel's FIEMAP walk): lookahead to the next HEAD lcluster */
static int decompressedlen(struct erofs *e, struct ino *i, struct zrec *m, struct zmap *map)
{
	u64 lcn = m->lcn, headlcn = map->la >> i->lcbits;
	u32 guard = 0;
	for (;;) {
		if ((lcn << i->lcbits) >= i->size) {
			map->llen = i->size - map->la;
			return 0;
		}
		int r = load_lcluster(e, i, m, lcn, true);
		if (r < 0) return r;
		if (m->type == LT_NONHEAD) {
			if (!m->delta[1]) m->delta[1] = 1;
		} else {
			if (lcn != headlcn) break;
			m->delta[1] = 1;
		}
		lcn += m->delta[1];
		if (++guard > (1u << 20)) return bad(e, "erofs_map_bad");
	}
	u64 end = (lcn << i->lcbits) + m->clusterofs;
	if (end <= map->la) return bad(e, "erofs_map_bad");
	map->llen = end - map->la;
	return 0;
}

/* map the extent containing ofs (findtail: the last one, to learn the tail's position); full: the whole extent's length */
static int do_map(struct erofs *e, struct ino *i, u64 ofs, struct zmap *map, bool findtail)
{
	struct zrec m = { 0 };
	const bool fragment = i->zadvise & ZA_FRAGMENT, ztail = i->idata_size != 0;
	const u32 lcb = i->lcbits;
	memset(map, 0, sizeof *map);
	u64 lcn0 = ofs >> lcb;
	u32 endoff = (u32)(ofs & ((1u << lcb) - 1u));
	int r = load_lcluster(e, i, &m, lcn0, false);
	if (r < 0) return r;
	if (findtail && ztail) i->fragoff = m.nextpackoff;
	map->flags = MF_MAPPED;
	u64 end = (m.lcn + 1u) << lcb;
	if (m.type != LT_NONHEAD && endoff >= m.clusterofs) {
		m.headtype = m.type;
		map->la = (m.lcn << lcb) | m.clusterofs;
		if (ztail && end > i->size) end = i->size;
	} else {
		if (m.type != LT_NONHEAD) {
			if (!m.lcn) return bad(e, "erofs_map_bad");
			end = (m.lcn << lcb) | m.clusterofs;
			m.delta[0] = 1;
		}
		r = lookback(e, i, &m, map, m.delta[0]);
		if (r < 0) return r;
	}
	map->partial = m.partialref;
	if (end <= map->la) return bad(e, "erofs_map_bad");
	map->llen = end - map->la;
	if (findtail) {
		i->tail_headlcn = m.lcn;
		if (fragment && i->layout == L_COMP_FULL) i->fragoff |= (u64)m.pblk << 32;
	}
	if (ztail && m.lcn == i->tail_headlcn) {
		map->flags |= MF_META;
		map->pa = i->fragoff;
		map->plen = i->idata_size;
		if ((map->pa & (e->bs - 1u)) + map->plen > e->bs) return bad(e, "erofs_map_bad");
	} else if (fragment && m.lcn == i->tail_headlcn) {
		map->flags = MF_FRAGMENT;
	} else {
		map->pa = (u64)m.pblk << e->bbits;
		r = compressedlen(e, i, &m, map);
		if (r < 0) return r;
	}
	if (m.headtype == LT_PLAIN) {
		map->alg = (i->zadvise & ZA_INTERLACED) ? ALG_INTERLACED : ALG_SHIFTED;
	} else {
		map->alg = m.headtype == LT_HEAD2 ? i->alg[1] : i->alg[0];
		if (!(e->algs & (1u << map->alg))) return bad(e, "erofs_map_bad");
	}
	if (!(map->flags & (MF_FRAGMENT | MF_META))) {       /* the whole extent, not just up to ofs's lcluster */
		r = decompressedlen(e, i, &m, map);
		if (r < 0) return r;
	} else {
		map->llen = i->size - map->la;
	}
	if (map->plen > (1u << 20) || map->llen > PCLUSTER_MAX_DSIZE) return bad(e, "erofs_pcluster_too_big");
	if (m.headtype == LT_PLAIN && !(map->flags & MF_FRAGMENT) && map->llen > map->plen) return bad(e, "erofs_map_bad");
	return 0;
}

static int zinit(struct erofs *e, struct ino *i)
{
	if (i->zinit) return 0;
	u8 h[8];
	if (mcopy(e, align8(i->iloc + i->isize + i->xsize), h, 8) < 0) return -EIO;
	if (h[7] & 0x80u) {                                      /* the whole file is in the packed inode */
		i->zadvise = ZA_FRAGMENT;
		i->fragoff = si_le64(h) ^ ((u64)1 << 63);
		i->tail_headlcn = 0;
		i->whole_fragment = true;
		i->lcbits = e->bbits;
		i->zinit = true;
		return 0;
	}
	i->zadvise = si_le16(h + 4);
	if (h[7] & 15u) return bad(e, "erofs_lcluster_unsupported");
	i->lcbits = e->bbits;
	i->alg[0] = h[6] & 15u;
	i->alg[1] = h[6] >> 4;
	if (i->layout == L_COMP_FULL && (i->zadvise & ZA_COMPACTED_2B)) return bad(e, "erofs_extents_unsupported");
	if (i->zadvise & ZA_FRAGMENT) i->fragoff = si_le32(h);
	else if (i->zadvise & ZA_INLINE_PCLUSTER) i->idata_size = si_le16(h + 2);
	if (i->alg[0] > ALG_ZSTD || i->alg[1] > ALG_ZSTD) return bad(e, "erofs_comp_unsupported");
	if (!(e->incompat & IC_COMPR_CFGS) && (i->zadvise & (ZA_BIG_PCLUSTER_1 | ZA_BIG_PCLUSTER_2)))
		return bad(e, "erofs_inode_bad");
	if (i->layout == L_COMP_COMPACT && !(i->zadvise & ZA_BIG_PCLUSTER_1) != !(i->zadvise & ZA_BIG_PCLUSTER_2))
		return bad(e, "erofs_inode_bad");
	if (i->idata_size || (i->zadvise & ZA_FRAGMENT)) {
		struct zmap map;
		if (!i->size) return bad(e, "erofs_inode_bad");
		int r = do_map(e, i, i->size - 1u, &map, true);
		if (r < 0) return r;
	}
	i->zinit = true;
	return 0;
}

/* ------------------------------------------------------------------------------------------------ decoding */
static int ifread(struct erofs *e, struct ino *i, u64 off, u64 len, si_sink sink, void *sctx);

/* stream extent bytes [a, b) (relative to map->la) */
/* read a LZMA pcluster into mem.in, skip its zero padding (the compressed data ENDS the pcluster: the leading zeros of its first
 * block are padding), make sure the decoder exists; the padding length into *zp. 0 or < 0 (the code recorded) */
static int lzma_load(struct erofs *e, const struct zmap *map, u32 *zp)
{
	struct si *s = e->s;
	int r = fsread(e, map->pa, s->mem.in, (u32)map->plen);
	if (r < 0) return r;
	u32 lim = (u32)MIN(map->plen, (u64)(e->bs - (map->pa & (e->bs - 1u)))), z = 0;
	while (z < lim && s->mem.in[z] == 0) z++;
	if (z == lim) return bad(e, "erofs_lzma_error");
	if (!e->lz) {
		e->lz = xz_dec_microlzma_alloc(XZ_PREALLOC, e->dict);
		if (!e->lz) return bad(e, "out_of_memory");
	}
	*zp = z;
	return 0;
}

static int lzma_whole(struct erofs *e, const struct zmap *map, u32 n)
{
	struct si *s = e->s;
	s->cache_valid = false;
	u32 z;
	int r = lzma_load(e, map, &z);
	if (r < 0) return r;
	xz_dec_microlzma_reset(e->lz, (u32)map->plen - z, n, 0);
	struct xz_buf xb = { .in = s->mem.in + z, .in_pos = 0, .in_size = (u32)map->plen - z,
			     .out = s->mem.cache, .out_pos = 0, .out_size = n };
	u32 stall = 0;
	while (xb.out_pos < n) {
		size_t in0 = xb.in_pos, out0 = xb.out_pos;
		enum xz_ret x = xz_dec_microlzma_run(e->lz, &xb);
		if (x != XZ_OK && x != XZ_STREAM_END) return bad(e, "erofs_lzma_error");
		if (x == XZ_STREAM_END) break;
		if (xb.out_pos == out0 && xb.in_pos == in0 && ++stall > 2u) return bad(e, "erofs_lzma_error");
	}
	if (xb.out_pos < n) return bad(e, "erofs_lzma_error");
	s->cache_valid = true;
	s->cache_pa = map->pa;
	s->cache_plen = map->plen;
	s->cache_len = n;
	s->cache_fills++;
	return 0;
}

static int emit_extent(struct erofs *e, struct ino *i, const struct zmap *map, u64 a, u64 b, si_sink sink, void *sctx)
{
	struct si *s = e->s;
	if (map->flags & MF_FRAGMENT) {
		if (!e->packed_ok || e->depth) return bad(e, "erofs_fragment_bad");
		e->depth++;
		int r = ifread(e, &e->packed, i->fragoff + a, b - a, sink, sctx);
		e->depth--;
		return r;
	}
	if (map->alg == ALG_SHIFTED || map->alg == ALG_INTERLACED) {
		/* uncompressed: shifted = output k is input k; interlaced = the first (bs - la%bs) output bytes come from the
		 * last input block at la%bs, the rest from the input's start */
		u32 bs = e->bs;
		u64 head = 0, head_src = 0;
		/* any block size: 6.12's z_erofs_transform_plain splits an interlaced cluster at the filesystem block
		   (`bs = rq->sb->s_blocksize`), not at PAGE_SIZE — the old 4096-only refusal predates 16 KiB blocks */
		if (map->alg == ALG_INTERLACED) {
			head = bs - (map->la & (bs - 1u));
			if (head > map->llen) head = map->llen;
			u64 inofs = map->pa & (bs - 1u);
			u64 lastpage = ((map->pa + map->plen - 1u) >> e->bbits) << e->bbits;
			head_src = lastpage + ((inofs + map->plen - (bs - (map->la & (bs - 1u)))) & (bs - 1u));
		}
		for (u64 k = a; k < b;) {
			u64 src, n;
			if (k < head) {
				src = head_src + k;
				n = MIN(head, b) - k;
			} else {
				src = map->pa + (k - head);
				n = b - k;
			}
			n = MIN(n, (u64)SI_IN_CAP);
			if (src + n > map->pa + map->plen && !(map->flags & MF_META)) return bad(e, "erofs_map_bad");
			int r = fsread(e, src, s->mem.in, (u32)n);
			if (r < 0) return r;
			r = sink(sctx, s->mem.in, (u32)n);
			if (r) return r;
			k += n;
		}
		return 0;
	}
	if (map->alg != ALG_LZMA) return bad(e, "erofs_comp_unsupported");
	if (map->plen > SI_IN_CAP) return bad(e, "erofs_pcluster_too_big");
	if (s->mem.cache && map->llen && b <= map->llen) {
		/* the whole extent, decoded once, served from the cache to every reader of the same pcluster */
		if (!(s->cache_valid && s->cache_pa == map->pa && s->cache_plen == map->plen && s->cache_len >= b)) {
			if (map->llen > s->mem.cache_cap) {
				s->cache_too_big++;
				goto stream;
			}
			int r = lzma_whole(e, map, (u32)map->llen);
			if (r) return r;
		} else {
			s->cache_hits++;
		}
		for (u64 k = a; k < b;) {
			u32 n = (u32)MIN(b - k, (u64)SI_OUT_CAP);
			int r = sink(sctx, s->mem.cache + k, n);
			if (r) return r;
			k += n;
		}
		return 0;
	}
stream:;
	u32 z;
	int r = lzma_load(e, map, &z);
	if (r < 0) return r;
	xz_dec_microlzma_reset(e->lz, (u32)map->plen - z, (u32)b, 0);
	struct xz_buf xb = { .in = s->mem.in + z, .in_pos = 0, .in_size = (u32)map->plen - z,
	                     .out = NULL, .out_pos = 0, .out_size = 0 };
	u64 done = 0;
	u32 stall = 0;
	while (done < b) {
		u32 chunk;
		if (done < a) {                                      /* skip: PREALLOC decodes into its dictionary only */
			chunk = (u32)MIN(a - done, (u64)SI_OUT_CAP);
			xb.out = NULL;
		} else {
			chunk = (u32)MIN(b - done, (u64)SI_OUT_CAP);
			xb.out = s->mem.out;
		}
		xb.out_pos = 0;
		xb.out_size = chunk;
		size_t in0 = xb.in_pos;
		enum xz_ret x = xz_dec_microlzma_run(e->lz, &xb);
		if (x != XZ_OK && x != XZ_STREAM_END) return bad(e, "erofs_lzma_error");
		if (xb.out && xb.out_pos) {
			r = sink(sctx, s->mem.out, (u32)xb.out_pos);
			if (r) return r;
		}
		done += xb.out_pos;
		if (x == XZ_STREAM_END) break;
		if (!xb.out_pos && xb.in_pos == in0) {
			if (++stall > 2u) return bad(e, "erofs_lzma_error");   /* no progress: truncated or corrupt input */
		} else {
			stall = 0;
		}
	}
	if (done < b) return bad(e, "erofs_lzma_error");
	return 0;
}

/* stream [off, off+len) of an inode's data */
static int ifread(struct erofs *e, struct ino *i, u64 off, u64 len, si_sink sink, void *sctx)
{
	if (off >= i->size) return 0;
	u64 end = MIN(i->size, off + len);
	if (i->layout == L_FLAT_PLAIN || i->layout == L_FLAT_INLINE) {
		u64 nblk = (i->size + e->bs - 1u) >> e->bbits;
		u64 last = nblk - (i->layout == L_FLAT_INLINE ? 1u : 0u);
		for (u64 k = off; k < end;) {
			u64 src, n;
			if (k < (last << e->bbits)) {
				src = ((u64)i->raw_blkaddr << e->bbits) + k;
				n = MIN(end, last << e->bbits) - k;
			} else {
				u64 base = i->iloc + i->isize + i->xsize;     /* the tail block, inline after the inode */
				if ((base & (e->bs - 1u)) + (i->size - (last << e->bbits)) > e->bs)
					return bad(e, "erofs_inline_bad");         /* it must not cross a block */
				src = base + (k & (e->bs - 1u));
				n = end - k;
			}
			n = MIN(n, (u64)SI_IN_CAP);
			int r = fsread(e, src, e->s->mem.in, (u32)n);
			if (r < 0) return r;
			r = sink(sctx, e->s->mem.in, (u32)n);
			if (r) return r;
			k += n;
		}
		return 0;
	}
	if (i->layout == L_CHUNK) return bad(e, "erofs_chunked_unsupported");
	int r = zinit(e, i);
	if (r < 0) return r;
	if (i->whole_fragment) {
		struct zmap map = { .la = 0, .llen = i->size, .flags = MF_FRAGMENT };
		return emit_extent(e, i, &map, off, end, sink, sctx);
	}
	u32 guard = 0;
	for (u64 cur = off; cur < end;) {
		struct zmap map;
		r = do_map(e, i, cur, &map, false);
		if (r < 0) return r;
		u64 xe = map.la + map.llen;
		if (map.la > cur || xe <= cur) return bad(e, "erofs_map_bad");
		u64 stop = MIN(xe, end);
		r = emit_extent(e, i, &map, cur - map.la, stop - map.la, sink, sctx);
		if (r) return r;
		cur = stop;
		if (++guard > (1u << 20)) return bad(e, "erofs_map_bad");
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ ops */
static int op_root(void *fs, u64 *ino)
{
	*ino = ((struct erofs *)fs)->root_nid;
	return 0;
}

static int op_stat(void *fs, u64 nid, u32 *mode, u64 *size)
{
	struct ino i;
	int r = iget(fs, nid, &i);
	if (r < 0) return r;
	*mode = i.mode;
	*size = i.size;
	return 0;
}

static int op_read(void *fs, u64 nid, u64 off, u64 len, si_sink sink, void *sctx)
{
	struct ino i;
	int r = iget(fs, nid, &i);
	if (r < 0) return r;
	return ifread(fs, &i, off, len, sink, sctx);
}

struct dircap {
	u8 *buf;
	u32 len, cap;
};

static int dir_sink(void *ctx, const u8 *p, u32 n)
{
	struct dircap *d = ctx;
	if (n > d->cap - d->len) return -EIO;
	memcpy(d->buf + d->len, p, n);
	d->len += n;
	return 0;
}

static int dir_walk(struct erofs *e, u64 dir, si_dirent_cb cb, void *ctx)
{
	struct ino d;
	int r = iget(e, dir, &d);
	if (r < 0) return r;
	if ((d.mode & SI_S_IFMT) != SI_S_IFDIR) return -ENOENT;
	for (u64 bo = 0; bo < d.size; bo += e->bs) {
		struct dircap c = { e->dirblk, 0, e->bs };
		r = ifread(e, &d, bo, e->bs, dir_sink, &c);
		if (r < 0) return r;
		if (r > 0) return bad(e, "erofs_dir_bad");
		u32 maxsize = c.len;
		if (maxsize < 12u) return bad(e, "erofs_dir_bad");
		u32 nameoff0 = si_le16(c.buf + 8);
		if (nameoff0 < 12u || nameoff0 >= maxsize || nameoff0 % 12u) return bad(e, "erofs_dir_bad");
		u32 nd = nameoff0 / 12u;
		for (u32 k = 0; k < nd; k++) {
			const u8 *de = c.buf + k * 12u;
			u32 no = si_le16(de + 8), nl;
			if (k + 1u < nd) {
				u32 nx = si_le16(de + 12u + 8);
				if (nx < no) return bad(e, "erofs_dir_bad");
				nl = nx - no;
			} else {
				if (no > maxsize) return bad(e, "erofs_dir_bad");
				nl = (u32)strnlen((const char *)c.buf + no, maxsize - no);
			}
			if (no < nameoff0 || no + nl > maxsize || nl > 255u) return bad(e, "erofs_dir_bad");
			r = cb(ctx, (const char *)c.buf + no, nl, si_le64(de));
			if (r) return r;
		}
	}
	return 0;
}

struct find {
	const char *name;
	u32 nlen;
	u64 ino;
};

static int find_cb(void *ctx, const char *name, u32 nlen, u64 ino)
{
	struct find *f = ctx;
	if (nlen != f->nlen || memcmp(name, f->name, nlen)) return 0;
	f->ino = ino;
	return 1;
}

static int op_lookup(void *fs, u64 dir, const char *name, u32 nlen, u64 *out)
{
	struct find f = { name, nlen, 0 };
	int r = dir_walk(fs, dir, find_cb, &f);
	if (r < 0) return r;
	if (r == 0) return -ENOENT;
	*out = f.ino;
	return 0;
}

struct dots {
	si_dirent_cb cb;
	void *ctx;
};

static int nodots_cb(void *ctx, const char *name, u32 nlen, u64 ino)
{
	struct dots *d = ctx;
	if ((nlen == 1 && name[0] == '.') || (nlen == 2 && name[0] == '.' && name[1] == '.')) return 0;
	return d->cb(d->ctx, name, nlen, ino);
}

/* the directory block is reused by every walk: the callback must copy what it keeps before it walks another directory */
static int op_readdir(void *fs, u64 dir, si_dirent_cb cb, void *ctx)
{
	struct dots d = { cb, ctx };
	return dir_walk(fs, dir, nodots_cb, &d);
}

static const struct si_fsops erofs_ops = { op_root, op_lookup, op_stat, op_read, op_readdir };

static const char *algs_name(u16 algs, bool cfgs)
{
	if (!cfgs) return "lz4";
	switch (algs) {
	case 0: return "none";
	case 1u << ALG_LZ4: return "lz4";
	case 1u << ALG_LZMA: return "lzma";
	case 1u << ALG_DEFLATE: return "deflate";
	case 1u << ALG_ZSTD: return "zstd";
	case (1u << ALG_LZ4) | (1u << ALG_LZMA): return "lz4,lzma";
	default: return "mixed";
	}
}

int si_erofs_open(struct si *s, u64 off, void **fsp, const struct si_fsops **ops)
{
	u8 sb[128];
	if (si_read(s, off + EROFS_SB_OFF, sb, 128) < 0) return -EIO;
	u8 bbits = sb[12];
	u32 incompat = si_le32(sb + 80);
	u16 algs = si_le16(sb + 84);
	bool cfgs = incompat & IC_COMPR_CFGS;
	u64 blocks = si_le32(sb + 36);
	s->rootfs_time = (u32)si_le64(sb + 24);
	s->rootfs_timed = true;
	s->rootfs_comp = algs_name(cfgs ? algs : 0, cfgs);
	_Static_assert(2u * (1u << 14) <= SI_META_CAP, "two 16 KiB EROFS metadata blocks must fit SI_META_CAP");
	if (bbits < 9 || bbits > 14 || sb[90] /* dirblkbits */) {
		si_error(s, "erofs_bad_super");
		return -EIO;
	}
	u64 bytes = blocks << bbits;
	if (!blocks || bytes > s->io.size - off) {
		si_error(s, "erofs_bad_super");
		return -EIO;
	}
	s->rootfs_sized = true;
	s->rootfs_bytes = bytes;
	s->rootfs_bs = 1u << bbits;
	if (incompat & ~IC_ALL) {
		si_error(s, "erofs_feature_unsupported");
		return -EIO;
	}
	if (si_le16(sb + 86) /* extra_devices */) {
		si_error(s, "erofs_multidevice_unsupported");
		return -EIO;
	}
	struct erofs *e = arena_zalloc(&s->arena, sizeof *e, 8);
	u8 *dirblk = arena_alloc(&s->arena, 1u << bbits, 8);
	if (!e || !dirblk) {
		si_error(s, "out_of_memory");
		return -ENOMEM;
	}
	e->s = s;
	e->base = off;
	e->bytes = bytes;
	e->bbits = bbits;
	e->bs = 1u << bbits;
	e->incompat = incompat;
	e->algs = cfgs ? algs : (u16)(1u << ALG_LZ4);
	e->meta_blkaddr = si_le32(sb + 40);
	e->root_nid = si_le16(sb + 14);
	e->packed_nid = si_le64(sb + 96);
	e->cbuf[0] = s->mem.meta;
	e->cbuf[1] = s->mem.meta + (1u << bbits);              /* two one-block caches back to back */
	e->dirblk = dirblk;
	if (cfgs) {                                             /* the configs: after the superblock, one per algorithm */
		u64 pos = EROFS_SB_OFF + 128u + (u64)sb[13] * 16u;
		for (u32 alg = 0; alg < 16; alg++) {
			if (!(algs & (1u << alg))) continue;
			pos = (pos + 3u) & ~(u64)3u;
			u8 l[2], c[16];
			if (mcopy(e, pos, l, 2) < 0) return -EIO;
			u32 len = si_le16(l) ? si_le16(l) : 65536u;
			pos += 2;
			if (alg == ALG_LZMA) {
				if (len < 14u || mcopy(e, pos, c, 14) < 0) {
					si_error(s, "erofs_bad_super");
					return -EIO;
				}
				e->dict = si_le32(c);
				if (si_le16(c + 4) || e->dict < 4096u || e->dict > (8u << 20)) {
					si_error(s, "erofs_bad_super");
					return -EIO;
				}
				if (e->dict > SI_MAX_DICT) {
					si_error(s, "erofs_dict_too_big");
					e->dict = 0;                            /* lzma extents then fail as erofs_comp_unsupported */
					e->algs &= (u16)~(1u << ALG_LZMA);
				}
			}
			pos += len;
		}
	}
	if ((incompat & IC_FRAGMENTS) && e->packed_nid) {
		if (iget(e, e->packed_nid, &e->packed) == 0) e->packed_ok = true;
	}
	*fsp = e;
	*ops = &erofs_ops;
	return 0;
}
