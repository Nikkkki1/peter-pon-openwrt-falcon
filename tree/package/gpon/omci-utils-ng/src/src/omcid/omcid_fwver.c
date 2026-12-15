/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_fwver.h"
#include "../config_onu/co_inflate.h"
#include "io/io.h"
#include "proc/proc.h"
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

/* ⛔ No write, exec or ioctl primitive below this line: the only input is the read callback */
#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat write pwrite fwrite unlink rename truncate ftruncate ioctl
#pragma GCC poison io_write_all io_write_str io_pwrite_all io_replace_file
#pragma GCC poison mkdir rmdir proc_spawn

#define CRAMFS_MAGIC     0x28cd3d45u
#define CRAMFS_SB_LEN    76u
#define CRAMFS_ROOT_AT   64u
#define CRAMFS_PAD       512u
#define CRAMFS_FL_FSID2  0x001u
#define CRAMFS_FL_OK     0x7ffu      /* every flag up to SHIFTED_ROOT_OFFSET; 0x800 and above refused */
#define S_IFMT_          0xf000u
#define S_IFDIR_         0x4000u
#define S_IFREG_         0x8000u

struct rdr {
	omcid_fwver_read_fn rd;
	void *user;
	u32  size;          /* the image's bytes */
	u32  base;          /* the filesystem's start in the image */
	u32  fs_size;       /* the superblock's size (offsets past it are malformed) */
	bool big;
	u32  fetched;       /* bytes asked of the callback (OMCID_FWVER_READ_MAX) */
	u8   why;           /* the first failure */
	u32  woff, wlen;    /* the cache: image bytes [woff, woff + wlen) in g_win */
	/* ON THE STREAM (omcid_fwver_stream_*): every read asks for exactly its bytes (no 4 KiB read-ahead: a byte the reader
	 * never needs is never waited for or held), and `want` is told, ahead of the reads, the byte range a directory or
	 * sys.cfg's compressed blocks occupy — so the stream holds a range as it passes instead of one read at a time */
	bool exact;
	void (*want)(void *user, u32 off, u32 n);
};

static u8 g_win[OMCID_FWVER_BLOCK];
static u8 g_comp[OMCID_FWVER_COMP_MAX];
static u8 g_out[OMCID_FWVER_BLOCK];

static u8 fail(struct rdr *r, u8 why)
{
	if (!r->why)
		r->why = why;
	return r->why;
}

static u32 get32(bool big, const u8 *p)
{
	return big ? (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]
		   : (u32)p[3] << 24 | (u32)p[2] << 16 | (u32)p[1] << 8 | p[0];
}

/* n bytes straight from the callback (bounded by the image and the fetch budget); 0 or a why */
static u8 fetch(struct rdr *r, u32 off, u8 *buf, u32 n)
{
	long got;
	if ((u64)off + n > r->size)
		return fail(r, OMCID_FWVER_WHY_TRUNCATED);
	if ((u64)r->fetched + n > OMCID_FWVER_READ_MAX)
		return fail(r, OMCID_FWVER_WHY_LIMIT);
	r->fetched += n;
	got = r->rd(r->user, off, buf, n);
	if (got < 0 || (u32)got != n)
		return fail(r, OMCID_FWVER_WHY_READ_ERROR);
	return 0;
}

/* n <= 4 KiB image bytes at off, through the cache; 0 or a why */
static u8 img_read(struct rdr *r, u32 off, u8 *buf, u32 n)
{
	u32 want;
	u8 w;
	if (n > sizeof g_win)
		return fail(r, OMCID_FWVER_WHY_LIMIT);
	if ((u64)off + n > r->size)
		return fail(r, OMCID_FWVER_WHY_TRUNCATED);
	if (r->exact)
		return fetch(r, off, buf, n);
	if (!(r->wlen && off >= r->woff && (u64)off + n <= (u64)r->woff + r->wlen)) {
		want = r->size - off < sizeof g_win ? r->size - off : (u32)sizeof g_win;
		r->wlen = 0;
		w = fetch(r, off, g_win, want);
		if (w)
			return w;
		r->woff = off;
		r->wlen = want;
	}
	memcpy(buf, g_win + (off - r->woff), n);
	return 0;
}

/* n filesystem bytes at fs offset off: past the superblock's size = malformed, past the image = truncated */
static u8 fs_check(struct rdr *r, u32 off, u32 n)
{
	if ((u64)off + n > r->fs_size)
		return fail(r, OMCID_FWVER_WHY_CRAMFS_BAD);
	if ((u64)r->base + off + n > r->size)
		return fail(r, OMCID_FWVER_WHY_TRUNCATED);
	return 0;
}

static u8 fs_read(struct rdr *r, u32 off, u8 *buf, u32 n)
{
	u8 w = fs_check(r, off, n);
	return w ? w : img_read(r, r->base + off, buf, n);
}

/* the stream's hint: fs bytes [off, off + n) will be read (advisory: never a failure; bounded by the filesystem and the image) */
static void hint(struct rdr *r, u32 off, u32 n)
{
	if (r->want && n && (u64)off + n <= r->fs_size && (u64)r->base + off + n <= r->size)
		r->want(r->user, r->base + off, n);
}

struct ino { u32 mode, size, nlen, off; };

static void ino_parse(bool big, const u8 *b, struct ino *i)
{
	u32 w1 = get32(big, b), w2 = get32(big, b + 4), w3 = get32(big, b + 8);
	if (big) {
		i->mode = w1 >> 16;
		i->size = w2 >> 8;
		i->nlen = (w3 >> 26) * 4u;
		i->off = (w3 & 0x03ffffffu) << 2;
	} else {
		i->mode = w1 & 0xffffu;
		i->size = w2 & 0x00ffffffu;
		i->nlen = (w3 & 0x3fu) * 4u;
		i->off = (w3 >> 6) << 2;
	}
}

/* the entry `name` of directory d: 1 found (*out), 0 absent, -1 an error (r->why) */
static int dir_find(struct rdr *r, const struct ino *d, const char *name, struct ino *out)
{
	u32 tl = (u32)strlen(name), pos = d->off, end, k;
	u8 raw[12], nm[16];
	if ((d->mode & S_IFMT_) != S_IFDIR_)
		return 0;
	if ((u64)d->off + d->size > r->fs_size) {
		fail(r, OMCID_FWVER_WHY_CRAMFS_BAD);
		return -1;
	}
	end = d->off + d->size;
	hint(r, d->off, d->size);
	for (k = 0; pos < end; k++) {
		struct ino c;
		u32 m;
		if (k >= OMCID_FWVER_DIR_MAX) {
			fail(r, OMCID_FWVER_WHY_LIMIT);
			return -1;
		}
		if (end - pos < 12u) {
			fail(r, OMCID_FWVER_WHY_CRAMFS_BAD);
			return -1;
		}
		if (fs_read(r, pos, raw, 12))
			return -1;
		ino_parse(r->big, raw, &c);
		pos += 12u;
		if (!c.nlen || c.nlen > end - pos) {
			fail(r, OMCID_FWVER_WHY_CRAMFS_BAD);
			return -1;
		}
		if (c.nlen >= tl) {
			m = c.nlen < tl + 1u ? c.nlen : tl + 1u;     /* the name, and the byte after it when there is one */
			if (fs_read(r, pos, nm, m))
				return -1;
			if (memcmp(nm, name, tl) == 0 && (m == tl || nm[tl] == 0)) {
				*out = c;
				return 1;
			}
		}
		pos += c.nlen;
	}
	return 0;
}

/* ================================================================================ the SWVER= line, streamed */
struct scan {
	char b[80];
	u32 n;
	bool over;
	u8 res;                           /* 0 undecided, 1 found, 2 too long */
	u8 ver[OMCID_FWVER_LEN];
};

static bool vchar(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '.' || c == '_' || c == '-';
}

/* one line: `[ws]SWVER[ws]=[ws]["]value["][ws|#…]`, value [0-9A-Za-z._-]+ (the extractor's character set); a commented
 * line (`#SWVER=`) is not one; the FIRST such line decides */
static void line_end(struct scan *s)
{
	const char *b = s->b;
	u32 n = s->n, i = 0, v, vl;
	s->n = 0;
	if (s->over && n > sizeof s->b)
		n = sizeof s->b;
	while (i < n && (b[i] == ' ' || b[i] == '\t'))
		i++;
	if (n - i < 6u || memcmp(b + i, "SWVER", 5) != 0) {
		s->over = false;
		return;
	}
	i += 5;
	while (i < n && (b[i] == ' ' || b[i] == '\t'))
		i++;
	if (i >= n || b[i] != '=') {
		s->over = false;
		return;
	}
	i++;
	while (i < n && (b[i] == ' ' || b[i] == '\t'))
		i++;
	if (i < n && b[i] == '"')
		i++;
	v = i;
	while (i < n && vchar(b[i]))
		i++;
	vl = i - v;
	if (i < n && !(b[i] == ' ' || b[i] == '\t' || b[i] == '\r' || b[i] == '"' || b[i] == '#' || b[i] == 0)) {
		s->over = false;                   /* a value with a stray character: not a version line */
		return;
	}
	if (vl && (vl > OMCID_FWVER_LEN || (s->over && i == n)))
		s->res = 2;
	else if (vl) {
		memset(s->ver, 0, sizeof s->ver);
		memcpy(s->ver, b + v, vl);
		s->res = 1;
	}
	s->over = false;
}

static void scan_feed(struct scan *s, const u8 *p, u32 n)
{
	for (u32 i = 0; i < n && !s->res; i++) {
		if (p[i] == '\n') {
			line_end(s);
			continue;
		}
		if (s->n < sizeof s->b)
			s->b[s->n++] = (char)p[i];
		else
			s->over = true;
	}
}

static u32 adler32(const u8 *p, u32 n)
{
	u32 a = 1, b = 0;
	while (n) {
		u32 k = n < 3800u ? n : 3800u;
		n -= k;
		while (k--) {
			a += *p++;
			b += a;
		}
		a %= 65521u;
		b %= 65521u;
	}
	return b << 16 | a;
}

/* one cramfs block: a zlib stream (RFC 1950: CM 8, window <= 32 KiB, no preset dictionary, the header check, the Adler-32
 * after the deflate data) inflated into out (at most cap); the length, or < 0 */
static long zlib_block(const u8 *in, u32 n, u8 *out, u32 cap)
{
	u32 used = 0;
	long got;
	if (n < 2u + 1u + 4u || (in[0] & 0x0fu) != 8u || (in[0] >> 4) > 7u || (in[1] & 0x20u) ||
	    ((u32)in[0] << 8 | in[1]) % 31u)
		return -1;
	got = co_inflate(in + 2, n - 2u, &used, out, cap);
	if (got < 0 || used > n - 2u - 4u)
		return -1;
	if (get32(true, in + 2 + used) != adler32(out, (u32)got))
		return -1;
	return got;
}

/* the regular file f (/etc/sys.cfg): inflate it block by block into the line scanner */
static void cfg_scan(struct rdr *r, const struct ino *f, struct omcid_fwver *res)
{
	struct scan s;
	u8 tab[4 * (OMCID_FWVER_CFG_MAX / OMCID_FWVER_BLOCK)];
	u32 nb, start, done = 0;
	if ((f->mode & S_IFMT_) != S_IFREG_) {
		fail(r, OMCID_FWVER_WHY_NO_SYSCFG);
		return;
	}
	if (!f->size) {
		fail(r, OMCID_FWVER_WHY_NO_SWVER);
		return;
	}
	if (f->size > OMCID_FWVER_CFG_MAX) {
		fail(r, OMCID_FWVER_WHY_SYSCFG_BAD);
		return;
	}
	nb = (f->size + OMCID_FWVER_BLOCK - 1u) / OMCID_FWVER_BLOCK;
	hint(r, f->off, nb * 4u);
	if (fs_read(r, f->off, tab, nb * 4u))
		return;
	start = f->off + nb * 4u;                       /* no overflow: fs_read bounded off + nb * 4 by fs_size */
	{
		/* the blocks lie back to back from `start` to the last pointer: one range, when the pointers say so */
		u32 last = get32(r->big, tab + 4u * (nb - 1u));
		if (last > start && last - start <= nb * OMCID_FWVER_COMP_MAX)
			hint(r, start, last - start);
	}
	memset(&s, 0, sizeof s);
	for (u32 i = 0; i < nb && !s.res; i++) {
		u32 end = get32(r->big, tab + 4u * i), len, want;
		want = f->size - done < OMCID_FWVER_BLOCK ? f->size - done : OMCID_FWVER_BLOCK;
		if (end < start || end - start > OMCID_FWVER_COMP_MAX) {
			fail(r, OMCID_FWVER_WHY_CRAMFS_BAD);
			return;
		}
		len = end - start;
		if (!len) {
			memset(g_out, 0, want);                  /* a hole (mkcramfs CRAMFS_FLAG_HOLES): zeros */
		} else {
			long got;
			if (fs_check(r, start, len) || fetch(r, r->base + start, g_comp, len))
				return;
			got = zlib_block(g_comp, len, g_out, sizeof g_out);
			if (got != (long)want) {
				fail(r, OMCID_FWVER_WHY_SYSCFG_BAD);
				return;
			}
		}
		scan_feed(&s, g_out, want);
		done += want;
		start = end;
	}
	if (!s.res && s.n)
		line_end(&s);                               /* the last line has no newline */
	if (s.res == 1) {
		memcpy(res->version, s.ver, sizeof res->version);
		res->source = OMCID_FWVER_SRC_CRAMFS_SYSCFG;
	} else {
		fail(r, s.res == 2 ? OMCID_FWVER_WHY_SWVER_LONG : OMCID_FWVER_WHY_NO_SWVER);
	}
}

static bool cramfs_read(omcid_fwver_read_fn rd, void (*want)(void *, u32, u32), void *user, u32 size, bool exact,
			struct omcid_fwver *res)
{
	struct rdr r;
	struct ino root, etc, cfg;
	u8 m[4], sb[CRAMFS_SB_LEN];
	u32 o, n0, flags;
	bool found = false;
	int f;
	memset(res, 0, sizeof *res);
	res->format = OMCID_FWVER_FMT_UNKNOWN;
	if (!rd) {
		res->why = OMCID_FWVER_WHY_NOT_KEPT;
		return false;
	}
	memset(&r, 0, sizeof r);
	r.rd = rd;
	r.user = user;
	r.size = size;
	r.exact = exact;
	r.want = want;
	n0 = size < OMCID_FWVER_SCAN ? size : OMCID_FWVER_SCAN;
	for (o = 0; o + 4u <= n0 && !found; o += 4u) {
		if (img_read(&r, o, m, 4))
			break;
		if (get32(true, m) == CRAMFS_MAGIC)
			r.big = true;
		else if (get32(false, m) == CRAMFS_MAGIC)
			r.big = false;
		else
			continue;
		/* a stray magic is not a cramfs: the signature must follow */
		if ((u64)o + CRAMFS_SB_LEN > size)
			continue;
		if (img_read(&r, o, sb, CRAMFS_SB_LEN))
			break;
		if (memcmp(sb + 16, "Compressed ROMFS", 16) == 0)
			found = true;
	}
	if (!found) {
		res->why = r.why == OMCID_FWVER_WHY_READ_ERROR || r.why == OMCID_FWVER_WHY_LIMIT ? r.why : OMCID_FWVER_WHY_NO_FORMAT;
		return false;
	}
	o -= 4u;                                        /* the loop stepped past the hit */
	res->format = OMCID_FWVER_FMT_CRAMFS;
	res->cramfs = true;
	res->big_endian = r.big;
	res->offset = o;
	flags = get32(r.big, sb + 8);
	res->fs_size = r.fs_size = get32(r.big, sb + 4);
	res->files = (flags & CRAMFS_FL_FSID2) ? get32(r.big, sb + 44) : 0u;
	ino_parse(r.big, sb + CRAMFS_ROOT_AT, &root);
	r.base = (root.off == CRAMFS_PAD + CRAMFS_SB_LEN && o >= CRAMFS_PAD) ? o - CRAMFS_PAD : o;
	if ((flags & ~CRAMFS_FL_OK) || r.fs_size < CRAMFS_SB_LEN || (root.mode & S_IFMT_) != S_IFDIR_) {
		res->why = OMCID_FWVER_WHY_CRAMFS_BAD;
		return false;
	}
	f = dir_find(&r, &root, "etc", &etc);
	if (f > 0)
		f = dir_find(&r, &etc, "sys.cfg", &cfg);
	if (f > 0)
		cfg_scan(&r, &cfg, res);
	else if (f == 0)
		fail(&r, OMCID_FWVER_WHY_NO_SYSCFG);
	if (res->source == OMCID_FWVER_SRC_CRAMFS_SYSCFG)
		return true;
	res->why = r.why ? r.why : OMCID_FWVER_WHY_NO_SWVER;
	return false;
}

bool omcid_fwver_cramfs(omcid_fwver_read_fn rd, void *user, u32 size, struct omcid_fwver *res)
{
	return cramfs_read(rd, NULL, user, size, false, res);
}

/* ================================================================================ reader 2 ON THE STREAM
 * The same reader (cramfs_read, exact reads), run over what the stream holds: the image's first OMCID_FWVER_HEAD bytes, and the
 * byte ranges the reader asked for, each held from the moment it asks (its bytes already fed copied from what is held). A run
 * that needs bytes not yet fed stops (the read answers "not yet": the parse fails with read_error, which the stream does not
 * believe) and the stream runs it again once they are fed — the feed is cut at that byte, so a range the reader asks for next
 * starts at or after it, never in bytes already gone. Every run starts from the superblock: it re-reads only held bytes. */
static bool st_known(const struct omcid_fwver_stream *s, u32 off, u32 n, u8 *dst)
{
	while (n) {
		u32 k, lim;
		if (off >= s->pos)
			return false;
		lim = s->pos - off;
		if (off < OMCID_FWVER_HEAD) {
			k = OMCID_FWVER_HEAD - off;
			if (k > lim)
				k = lim;
			if (k > n)
				k = n;
			if (dst)
				memcpy(dst, s->head + off, k);
		} else {
			u32 i;
			for (i = 0; i < s->nr; i++)
				if (off >= s->r[i].off && off - s->r[i].off < s->r[i].len)
					break;
			if (i == s->nr)
				return false;
			k = s->r[i].len - (off - s->r[i].off);
			if (k > lim)
				k = lim;
			if (k > n)
				k = n;
			if (dst)
				memcpy(dst, s->arena + s->r[i].at + (off - s->r[i].off), k);
		}
		off += k;
		n -= k;
		if (dst)
			dst += k;
	}
	return true;
}

/* hold [off, off + n) from now on: 0 (held, or the head will hold it), -1 when it cannot be — no room (limit) or bytes already
 * fed that nothing holds (passed); `must` = a read needs it (the failure is the reader's), else a hint (silently skipped) */
static int st_hold(struct omcid_fwver_stream *s, u32 off, u32 n, bool must)
{
	u32 fed;
	if ((u64)off + n <= OMCID_FWVER_HEAD)
		return 0;
	for (u32 i = 0; i < s->nr; i++)
		if (off >= s->r[i].off && (u64)off + n <= (u64)s->r[i].off + s->r[i].len)
			return 0;
	if (s->nr >= OMCID_FWVER_RANGES || n > OMCID_FWVER_ARENA - s->used) {
		if (must)
			s->limit = true;
		return -1;
	}
	fed = s->pos > off ? (s->pos - off < n ? s->pos - off : n) : 0u;
	if (fed && !st_known(s, off, fed, s->arena + s->used)) {
		if (must)
			s->passed = true;
		return -1;
	}
	s->r[s->nr].off = off;
	s->r[s->nr].len = n;
	s->r[s->nr].at = s->used;
	s->nr++;
	s->used += n;
	return 0;
}

static long st_rd(void *user, u32 off, u8 *buf, u32 n)
{
	struct omcid_fwver_stream *s = user;
	if (st_known(s, off, n, buf))
		return (long)n;
	if ((u64)off + n <= s->pos) {                    /* every byte fed, not every byte held: gone */
		s->passed = true;
		return -1;
	}
	if (st_hold(s, off, n, true) != 0)
		return -1;
	s->pending = true;
	if (off + n > s->need)
		s->need = off + n;
	return -1;
}

static void st_want(void *user, u32 off, u32 n)
{
	(void)st_hold(user, off, n, false);
}

static void st_run(struct omcid_fwver_stream *s)
{
	struct omcid_fwver r;
	bool ok;
	s->pending = false;
	s->need = 0;
	s->runs++;
	ok = cramfs_read(st_rd, st_want, s, s->size, true, &r);
	s->res = r;
	if (ok) {
		s->done = OMCID_FWVER_STREAM_READ;
		return;
	}
	if (s->passed || s->limit) {
		s->res.why = s->passed ? OMCID_FWVER_WHY_PASSED : OMCID_FWVER_WHY_LIMIT;
		s->done = OMCID_FWVER_STREAM_FAILED;
		return;
	}
	if (s->pending) {
		s->run_at = s->need;                          /* > pos: st_rd asked only for bytes not yet fed */
		return;
	}
	s->done = OMCID_FWVER_STREAM_FAILED;
}

void omcid_fwver_stream_init(struct omcid_fwver_stream *s, u32 size)
{
	/* the header only: head[] and arena[] are written before they are read (st_known reads fed bytes only), so a unit that
	 * never sees a download never touches their pages */
	memset(s, 0, offsetof(struct omcid_fwver_stream, head));
	s->size = size;
	s->run_at = size < OMCID_FWVER_HEAD ? size : OMCID_FWVER_HEAD;
	s->res.format = OMCID_FWVER_FMT_UNKNOWN;
	s->res.why = OMCID_FWVER_WHY_NO_FORMAT;
	if (!size)
		s->done = OMCID_FWVER_STREAM_FAILED;
}

void omcid_fwver_stream_feed(struct omcid_fwver_stream *s, const u8 *p, u32 n)
{
	while (n && !s->done && s->pos < s->size) {
		u32 k = s->size - s->pos < n ? s->size - s->pos : n;
		if (s->run_at > s->pos && s->run_at - s->pos < k)
			k = s->run_at - s->pos;                   /* cut at the byte the next run waits for */
		if (s->pos < OMCID_FWVER_HEAD)
			memcpy(s->head + s->pos, p, OMCID_FWVER_HEAD - s->pos < k ? OMCID_FWVER_HEAD - s->pos : k);
		for (u32 i = 0; i < s->nr; i++) {
			u32 a = s->r[i].off > s->pos ? s->r[i].off : s->pos;
			u64 e = (u64)s->r[i].off + s->r[i].len < (u64)s->pos + k ? (u64)s->r[i].off + s->r[i].len : (u64)s->pos + k;
			if ((u64)a < e)
				memcpy(s->arena + s->r[i].at + (a - s->r[i].off), p + (a - s->pos), (u32)(e - a));
		}
		s->pos += k;
		p += k;
		n -= k;
		if (s->pos >= s->run_at)
			st_run(s);
	}
}

bool omcid_fwver_stream_result(struct omcid_fwver_stream *s, struct omcid_fwver *r)
{
	if (!s->done) {
		/* the image's bytes ended before the reader had what it asked for (fewer bytes fed than declared) */
		s->res.why = s->res.format == OMCID_FWVER_FMT_CRAMFS ? OMCID_FWVER_WHY_TRUNCATED : OMCID_FWVER_WHY_NO_FORMAT;
		s->done = OMCID_FWVER_STREAM_FAILED;
	}
	*r = s->res;
	return s->done == OMCID_FWVER_STREAM_READ;
}

const u8 *omcid_fwver_stream_head(const struct omcid_fwver_stream *s, u32 *n)
{
	*n = s->pos < OMCID_FWVER_HEAD ? s->pos : OMCID_FWVER_HEAD;
	return s->head;
}

/* ================================================================================ words */
const char *omcid_fwver_format_name(u8 f)
{
	static const char *const n[] = { NULL, "uimage", "cramfs", "unknown", "hwnp", "zte_header", "copyright_header",
					 "skyworth_hdr2", "skyworth_g7220", "vsol_header", "mitrastar_header", "sercomm_tail",
					 "dlink_tar" };
	return f < ARRAY_LEN(n) ? n[f] : NULL;
}

const char *omcid_fwver_source_name(u8 s)
{
	static const char *const n[] = { NULL, "uimage_trailer", "cramfs_sys_cfg", "hwnp_derived", "header_field", "tail", "shape",
					 "owner" };
	return s < ARRAY_LEN(n) ? n[s] : NULL;
}

const char *omcid_fwver_why_name(u8 w)
{
	static const char *const n[] = { NULL, "not_kept", "no_known_format", "cramfs_malformed", "truncated", "no_sys_cfg",
					 "sys_cfg_unreadable", "no_swver", "swver_too_long", "read_error", "limit", "stream_passed",
					 "no_field", "release_not_derived", "shape_ambiguous", "too_short" };
	return w < ARRAY_LEN(n) ? n[w] : NULL;
}

const char *omcid_fwver_why_text(u8 w)
{
	static const char *const n[] = { "", "the bytes were neither read as they arrived nor kept in RAM",
					 "neither a MIPS uImage nor a cramfs", "a malformed cramfs",
					 "a cramfs cut short (the image ends before the filesystem does)",
					 "a cramfs without /etc/sys.cfg", "a cramfs whose /etc/sys.cfg does not inflate",
					 "a cramfs whose /etc/sys.cfg has no SWVER= line",
					 "a cramfs whose SWVER is longer than ME 7's 14 bytes", "the kept copy could not be read",
					 "a cramfs past the reader's bounds",
					 "a cramfs whose /etc/sys.cfg had already gone by when the reader learned where it was",
					 "a known container whose version field holds no text",
					 "an HWNP release string not of the shape V<d>00R<ddd>C<dd>SPC<ddd>",
					 "several different strings of the presented versions' shape",
					 "too short to be a firmware image" };
	return w < ARRAY_LEN(n) ? n[w] : "";
}
