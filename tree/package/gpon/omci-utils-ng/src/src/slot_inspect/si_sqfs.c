/* SPDX-License-Identifier: GPL-2.0-only */
/* si_sqfs.c — a read-only squashfs 4.0 reader for slot_inspect: superblock, metadata blocks (8 KiB, xz or stored),
 * directories (plain and extended), regular files (plain and extended, block lists, fragments, sparse blocks), symlinks.
 * Compression: xz only (squashfs-tools' xz: one .xz stream per block, CRC32 check; no BCJ filter); a block or metadata
 * block another compressor made is the error sqfs_comp_unsupported when it is needed (stored blocks of any image read).
 * Anything else is an error code, never a guess. Format: squashfs-tools squashfs_fs.h / the kernel's Documentation/filesystems/squashfs.rst
 * (little endian throughout). PURE. */
#include "si.h"
#include "xz.h"
#include "arena/arena.h"
#include <string.h>
#include <errno.h>

#define SQ_MAGIC        0x73717368u   /* "hsqs" */
#define SQ_META_MAX     8192u
#define SQ_NOFRAG       0xFFFFFFFFu
#define SQ_UNCOMP_BLOCK (1u << 24)
#define SQ_COMP_OPTS    0x0400u

enum { SQ_DIR = 1, SQ_REG = 2, SQ_SYMLINK = 3, SQ_LDIR = 8, SQ_LREG = 9, SQ_LSYMLINK = 10 };

struct mcache {
	u64 pos;        /* position of the block's 2-byte header, relative to the fs start */
	u64 next;       /* position of the next block's header */
	u32 len;
	bool valid;
	u8 *buf;
};

struct sqfs {
	struct si *s;
	u64 base, bytes;
	u32 bs, frag_count, inodes;
	u16 flags, comp;
	u64 root, inode_table, dir_table, frag_table;
	struct xz_dec *xz;
	struct mcache mc[2];
	u32 rr;
};

/* a position in a metadata stream */
struct mcur {
	u64 blk;
	u32 off;
};

bool si_sqfs_probe(struct si *s, u64 off)
{
	u8 m[4];
	return off + 96u <= s->io.size && si_read(s, off, m, 4) == 0 && si_le32(m) == SQ_MAGIC;
}

static const char *comp_name(u16 c)
{
	static const char *const n[] = { NULL, "gzip", "lzma", "lzo", "xz", "lz4", "zstd" };
	return c < ARRAY_LEN(n) ? n[c] : NULL;
}

static int bad(struct sqfs *q, const char *code)
{
	si_error(q->s, code);
	return -EIO;
}

/* read [pos, pos+n) of the file system (relative), inside bytes_used */
static int fsread(struct sqfs *q, u64 pos, void *buf, u32 n)
{
	if (pos > q->bytes || n > q->bytes - pos) return bad(q, "sqfs_beyond_fs");
	return si_read(q->s, q->base + pos, buf, n);
}

/* decompress one xz block of `clen` bytes at pos into dst (cap bytes); returns the length or < 0 */
static long unxz(struct sqfs *q, u64 pos, u32 clen, u8 *dst, u32 cap)
{
	if (q->comp != 4) return bad(q, "sqfs_comp_unsupported");   /* only xz is decoded; stored blocks read anyway */
	if (clen > SI_IN_CAP) return bad(q, "sqfs_block_too_big");
	int r = fsread(q, pos, q->s->mem.in, clen);
	if (r < 0) return r;
	if (!q->xz) {
		q->xz = xz_dec_init(XZ_SINGLE, 0);
		if (!q->xz) return bad(q, "out_of_memory");
	}
	struct xz_buf b = { .in = q->s->mem.in, .in_pos = 0, .in_size = clen, .out = dst, .out_pos = 0, .out_size = cap };
	enum xz_ret x = xz_dec_run(q->xz, &b);
	if (x == XZ_OPTIONS_ERROR) return bad(q, "sqfs_xz_options_unsupported");
	if (x != XZ_STREAM_END) return bad(q, "sqfs_xz_error");
	return (long)b.out_pos;
}

static long block_read(struct sqfs *q, u64 pos, u32 word, u8 *dst, u32 cap)
{
	u32 len = word & ~SQ_UNCOMP_BLOCK;
	if (len > cap && (word & SQ_UNCOMP_BLOCK)) return bad(q, "sqfs_block_too_big");
	if (word & SQ_UNCOMP_BLOCK) {
		int r = fsread(q, pos, dst, len);
		return r < 0 ? r : (long)len;
	}
	return unxz(q, pos, len, dst, cap);
}

/* the metadata block whose header is at pos (cached) */
static struct mcache *meta(struct sqfs *q, u64 pos)
{
	for (u32 i = 0; i < 2; i++)
		if (q->mc[i].valid && q->mc[i].pos == pos) return &q->mc[i];
	struct mcache *c = &q->mc[q->rr];
	q->rr ^= 1u;
	c->valid = false;
	u8 h[2];
	if (fsread(q, pos, h, 2) < 0) return NULL;
	u16 hw = si_le16(h);
	u32 len = hw & 0x7FFFu;
	if (len == 0 || len > SQ_META_MAX) {
		bad(q, "sqfs_meta_bad");
		return NULL;
	}
	long n;
	if (hw & 0x8000u) {
		n = fsread(q, pos + 2u, c->buf, len) < 0 ? -1 : (long)len;
	} else {
		n = unxz(q, pos + 2u, len, c->buf, SQ_META_MAX);
	}
	if (n <= 0) {
		if (n == 0) bad(q, "sqfs_meta_bad");
		return NULL;
	}
	c->pos = pos;
	c->next = pos + 2u + len;
	c->len = (u32)n;
	c->valid = true;
	return c;
}

/* copy n bytes from the metadata stream at cur (advancing it) */
static int mread(struct sqfs *q, struct mcur *cur, void *dst, u32 n)
{
	u8 *d = dst;
	u32 guard = 0;
	while (n) {
		struct mcache *c = meta(q, cur->blk);
		if (!c) return -EIO;
		if (cur->off >= c->len) {
			if (cur->off > c->len && cur->off - c->len >= SQ_META_MAX) return bad(q, "sqfs_meta_bad");
			cur->off -= c->len;
			cur->blk = c->next;
			if (++guard > 64u) return bad(q, "sqfs_meta_bad");
			continue;
		}
		u32 k = MIN(n, c->len - cur->off);
		memcpy(d, c->buf + cur->off, k);
		d += k;
		n -= k;
		cur->off += k;
		guard = 0;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ inodes */
struct sqino {
	u16 type, mode;
	u64 size;
	/* dir */
	u32 dstart, doff;
	/* file */
	u64 start;
	u32 frag, fragoff;
	struct mcur blist;      /* the block list follows the inode */
	/* symlink */
	struct mcur target;
};

static int inode(struct sqfs *q, u64 ref, struct sqino *i)
{
	struct mcur cur = { q->inode_table + (ref >> 16), (u32)(ref & 0xFFFFu) };
	u8 b[40];
	if ((ref >> 16) >= q->bytes || cur.off >= SQ_META_MAX) return bad(q, "sqfs_inode_bad");
	if (mread(q, &cur, b, 16) < 0) return -EIO;
	memset(i, 0, sizeof *i);
	i->type = si_le16(b);
	i->mode = si_le16(b + 2);
	switch (i->type) {
	case SQ_DIR:
		if (mread(q, &cur, b, 16) < 0) return -EIO;
		i->dstart = si_le32(b);
		i->size = si_le16(b + 8);
		i->doff = si_le16(b + 10);
		i->mode = (u16)((i->mode & 07777u) | SI_S_IFDIR);
		break;
	case SQ_LDIR:
		if (mread(q, &cur, b, 24) < 0) return -EIO;
		i->size = si_le32(b + 4);
		i->dstart = si_le32(b + 8);
		i->doff = si_le16(b + 18);
		i->mode = (u16)((i->mode & 07777u) | SI_S_IFDIR);
		break;
	case SQ_REG:
		if (mread(q, &cur, b, 16) < 0) return -EIO;
		i->start = si_le32(b);
		i->frag = si_le32(b + 4);
		i->fragoff = si_le32(b + 8);
		i->size = si_le32(b + 12);
		i->blist = cur;
		i->mode = (u16)((i->mode & 07777u) | SI_S_IFREG);
		break;
	case SQ_LREG:
		if (mread(q, &cur, b, 40) < 0) return -EIO;
		i->start = si_le64(b);
		i->size = si_le64(b + 8);
		i->frag = si_le32(b + 28);
		i->fragoff = si_le32(b + 32);
		i->blist = cur;
		i->mode = (u16)((i->mode & 07777u) | SI_S_IFREG);
		break;
	case SQ_SYMLINK:
	case SQ_LSYMLINK:
		if (mread(q, &cur, b, 8) < 0) return -EIO;
		i->size = si_le32(b + 4);
		i->target = cur;
		i->mode = (u16)((i->mode & 07777u) | SI_S_IFLNK);
		break;
	default:                                  /* devices, fifos, sockets: nothing slot_inspect reads */
		i->mode = 0;
		break;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ ops */
static int op_root(void *fs, u64 *ino)
{
	*ino = ((struct sqfs *)fs)->root;
	return 0;
}

static int op_stat(void *fs, u64 ino, u32 *mode, u64 *size)
{
	struct sqino i;
	int r = inode(fs, ino, &i);
	if (r < 0) return r;
	*mode = i.mode;
	*size = i.size;
	return 0;
}

static int dir_walk(struct sqfs *q, u64 dir, si_dirent_cb cb, void *ctx)
{
	struct sqino d;
	int r = inode(q, dir, &d);
	if (r < 0) return r;
	if ((d.mode & SI_S_IFMT) != SI_S_IFDIR) return -ENOENT;
	if (d.size <= 3) return 0;                         /* file_size counts 3 bytes for "." and ".." */
	u64 left = d.size - 3u;
	if ((u64)d.dstart >= q->bytes) return bad(q, "sqfs_dir_bad");
	struct mcur cur = { q->dir_table + d.dstart, d.doff };
	while (left >= 12u) {
		u8 h[12];
		if (mread(q, &cur, h, 12) < 0) return -EIO;
		left -= 12u;
		u32 count = si_le32(h) + 1u, start = si_le32(h + 4);
		if (count > 256u) return bad(q, "sqfs_dir_bad");
		for (u32 k = 0; k < count; k++) {
			u8 e[8];
			char nm[257];
			if (left < 8u) return bad(q, "sqfs_dir_bad");
			if (mread(q, &cur, e, 8) < 0) return -EIO;
			u32 nl = si_le16(e + 6) + 1u;
			/* a name is at most 256 bytes (SQUASHFS_NAME_LEN); a longer size field is a bad image */
			if (nl > 256u || left - 8u < nl) return bad(q, "sqfs_dir_bad");
			if (mread(q, &cur, nm, nl) < 0) return -EIO;
			left -= 8u + nl;
			u64 ino = ((u64)start << 16) | si_le16(e);
			r = cb(ctx, nm, nl, ino);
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

static int op_lookup(void *fs, u64 dir, const char *name, u32 nlen, u64 *ino)
{
	struct find f = { name, nlen, 0 };
	int r = dir_walk(fs, dir, find_cb, &f);
	if (r < 0) return r;
	if (r == 0) return -ENOENT;
	*ino = f.ino;
	return 0;
}

static int op_readdir(void *fs, u64 dir, si_dirent_cb cb, void *ctx)
{
	return dir_walk(fs, dir, cb, ctx);
}

/* one fragment's block: its position and size word (fragment table: u64 index-block pointers -> 16-byte entries) */
static int frag_entry(struct sqfs *q, u32 f, u64 *pos, u32 *word)
{
	if (f >= q->frag_count) return bad(q, "sqfs_frag_bad");
	u8 p[8], e[16];
	if (fsread(q, q->frag_table + (u64)(f / 512u) * 8u, p, 8) < 0) return -EIO;
	struct mcur cur = { si_le64(p), (f % 512u) * 16u };
	if (cur.blk >= q->bytes) return bad(q, "sqfs_frag_bad");
	if (mread(q, &cur, e, 16) < 0) return -EIO;
	*pos = si_le64(e);
	*word = si_le32(e + 8);
	return 0;
}

static int emit(si_sink sink, void *sctx, const u8 *p, u64 blk_off, u32 blen, u64 off, u64 end)
{
	/* the part of [blk_off, blk_off+blen) inside [off, end) */
	u64 a = MAX(blk_off, off), b = MIN(blk_off + blen, end);
	if (a >= b) return 0;
	return sink(sctx, p + (a - blk_off), (u32)(b - a));
}

static int op_read(void *fs, u64 ino, u64 off, u64 len, si_sink sink, void *sctx)
{
	struct sqfs *q = fs;
	struct sqino i;
	int r = inode(q, ino, &i);
	if (r < 0) return r;
	if (off > i.size) return 0;
	u64 end = MIN(i.size, off + len);
	if ((i.mode & SI_S_IFMT) == SI_S_IFLNK) {
		u8 t[256];
		struct mcur c = i.target;
		for (u64 done = 0; done < end;) {
			u32 k = (u32)MIN((u64)sizeof t, end - done);
			if (mread(q, &c, t, k) < 0) return -EIO;
			r = emit(sink, sctx, t, done, k, off, end);
			if (r) return r;
			done += k;
		}
		return 0;
	}
	if ((i.mode & SI_S_IFMT) != SI_S_IFREG) return -EISDIR;
	u64 nblocks = i.frag == SQ_NOFRAG ? (i.size + q->bs - 1u) / q->bs : i.size / q->bs;
	u64 pos = i.start, lo = 0;
	struct mcur bl = i.blist;
	for (u64 k = 0; k < nblocks && lo < end; k++) {
		u8 w[4];
		if (mread(q, &bl, w, 4) < 0) return -EIO;
		u32 word = si_le32(w), clen = word & ~SQ_UNCOMP_BLOCK;
		u32 want = (u32)MIN((u64)q->bs, i.size - lo);
		if (lo + want > off) {
			if (clen == 0) {                                  /* a sparse block: zeros */
				memset(q->s->mem.out, 0, want);
			} else {
				long n = block_read(q, pos, word, q->s->mem.out, q->bs);
				if (n < 0) return (int)n;
				if ((u32)n != want) return bad(q, "sqfs_block_bad");
			}
			r = emit(sink, sctx, q->s->mem.out, lo, want, off, end);
			if (r) return r;
		}
		pos += clen;
		lo += want;
	}
	if (lo < end && i.frag != SQ_NOFRAG) {
		u64 fpos;
		u32 fword;
		if (frag_entry(q, i.frag, &fpos, &fword) < 0) return -EIO;
		long n = block_read(q, fpos, fword, q->s->mem.out, q->bs);
		if (n < 0) return (int)n;
		u64 tail = i.size - lo;
		if ((u64)i.fragoff + tail > (u64)n) return bad(q, "sqfs_frag_bad");
		r = emit(sink, sctx, q->s->mem.out + i.fragoff, lo, (u32)tail, off, end);
		if (r) return r;
		lo += tail;
	}
	if (lo < end) return bad(q, "sqfs_file_bad");
	return 0;
}

static const struct si_fsops sqfs_ops = { op_root, op_lookup, op_stat, op_read, op_readdir };

int si_sqfs_open(struct si *s, u64 off, void **fsp, const struct si_fsops **ops)
{
	u8 sb[96];
	if (si_read(s, off, sb, 96) < 0) return -EIO;
	u16 comp = si_le16(sb + 20), blog = si_le16(sb + 22);
	s->rootfs_comp = comp_name(comp);
	if (!s->rootfs_comp) s->rootfs_comp = "unknown";
	u32 bs = si_le32(sb + 12);
	u64 bytes = si_le64(sb + 40);
	s->rootfs_time = si_le32(sb + 8);
	s->rootfs_timed = true;
	if (si_le16(sb + 28) != 4 || si_le16(sb + 30) != 0) {
		si_error(s, "sqfs_version_unsupported");
		return -EIO;
	}
	if (blog < 12 || blog > 20 || bs != (1u << blog) || bytes < 96u || bytes > s->io.size - off) {
		si_error(s, "sqfs_bad_super");
		return -EIO;
	}
	s->rootfs_sized = true;
	s->rootfs_bytes = bytes;
	s->rootfs_bs = bs;
	if (bs > SI_OUT_CAP) {
		si_error(s, "sqfs_block_too_big");
		return -EIO;
	}
	struct sqfs *q = arena_zalloc(&s->arena, sizeof *q, 8);
	if (!q) {
		si_error(s, "out_of_memory");
		return -ENOMEM;
	}
	q->s = s;
	q->base = off;
	q->bytes = bytes;
	q->bs = bs;
	q->inodes = si_le32(sb + 4);
	q->frag_count = si_le32(sb + 16);
	q->flags = si_le16(sb + 24);
	q->comp = comp;
	q->root = si_le64(sb + 32);
	q->inode_table = si_le64(sb + 64);
	q->dir_table = si_le64(sb + 72);
	q->frag_table = si_le64(sb + 80);
	q->mc[0].buf = s->mem.meta;
	q->mc[1].buf = s->mem.meta + SQ_META_MAX;
	if (q->inode_table >= bytes || q->dir_table >= bytes || q->inode_table > q->dir_table ||
	    (q->frag_count && q->frag_table >= bytes)) {
		si_error(s, "sqfs_bad_super");
		return -EIO;
	}
	if (q->flags & SQ_COMP_OPTS) {                    /* xz options: {dictionary_size, filters}; a BCJ filter is not decoded */
		struct mcur c = { 96, 0 };
		u8 o[8];
		if (mread(q, &c, o, 8) == 0 && si_le32(o + 4) != 0) si_error(s, "sqfs_xz_bcj_unsupported");
	}
	*fsp = q;
	*ops = &sqfs_ops;
	return 0;
}
