/* SPDX-License-Identifier: GPL-2.0-only */
/* uenv.c — U-Boot environment codec (PURE) + device layer (SYS). Model of record and the deliberate
 * differences: uenv.h. Every behaviour below cites the fw_env.c function it mirrors. */
#include "uenv/uenv.h"
#include "str/str.h"
#include "parse/parse.h"
#include "crc32/crc32.h"
#include "io/io.h"
#include "mono/mono.h"
#include "mtd/mtd.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/file.h>

/* ================================================================================== config (get_config) */
static const char *skip_blank(const char *s, const char *e) { while (s < e && (*s == ' ' || *s == '\t')) s++; return s; }

static int field(const char **p, const char *e, char *out, u32 cap)
{
	const char *s = skip_blank(*p, e);
	const char *t = s;
	while (t < e && *t != ' ' && *t != '\t' && *t != '\n' && *t != '\r') t++;
	if (t == s) return 0;
	u32 n = (u32)(t - s);
	if (n >= cap) return -1;
	memcpy(out, s, n);
	out[n] = 0;
	*p = t;
	return 1;
}

int uenv_parse_config(const char *text, u32 len, struct uenv_cfg *cfg)
{
	const char *p = text, *end = text + len;
	memset(cfg, 0, sizeof *cfg);
	while (p < end && cfg->ndev < 2) {
		const char *eol = p;
		while (eol < end && *eol != '\n') eol++;
		const char *q = p;
		p = eol < end ? eol + 1 : eol;
		if (q < eol && *q == '#') continue;                  /* column-0 '#' only, as get_config */
		struct uenv_dev *d = &cfg->dev[cfg->ndev];
		char f[5][96];
		int nf = 0;
		for (; nf < 5; nf++) {
			int r = field(&q, eol, f[nf], sizeof f[nf]);
			if (r < 0) return -ENAMETOOLONG;
			if (r == 0) break;
		}
		if (nf < 3) continue;                                /* sscanf rc < 3: skipped */
		s64 off;
		u32 v[3] = { 0, 0, 0 };
		/* %lli: C-style base; %lx: hex. sscanf stops at the first bad char; a malformed number ends the scan. */
		const char *e2;
		if (parse_s64(f[1], &e2, 0, &off)) continue;
		int got = 2;
		for (int i = 0; i < 3 && 2 + i < nf; i++) {
			if (parse_u32(f[2 + i], &e2, 16, &v[i])) break;
			got++;
			if (*e2) break;
		}
		if (got < 3) continue;
		if (v[0] == 0) return -EINVAL;
		if (strlcpy(d->path, f[0], sizeof d->path) >= sizeof d->path) return -ENAMETOOLONG;
		d->offset = off;
		d->envsize = v[0];
		d->erasesize = got > 3 ? v[1] : 0;
		d->sectors = got > 4 ? v[2] : 0;
		cfg->ndev++;
	}
	return cfg->ndev ? 0 : -EINVAL;
}

/* ================================================================================== codec */
u32 uenv_crc_stored(const u8 *img)
{
	return (u32)img[0] << 24 | (u32)img[1] << 16 | (u32)img[2] << 8 | img[3];
}

void uenv_seal(u8 *img, u32 envsize, bool redundant, u8 flag)
{
	u32 hdr = redundant ? 5 : 4;
	if (redundant) img[4] = flag;
	u32 c = crc32_ieee(0, img + hdr, envsize - hdr);
	img[0] = (u8)(c >> 24);
	img[1] = (u8)(c >> 16);
	img[2] = (u8)(c >> 8);
	img[3] = (u8)c;
}

/* end of the string starting at s within [data, data+len); NULL if unterminated */
static const char *str_end(const u8 *data, u32 len, const char *s)
{
	const char *lim = (const char *)data + len;
	while (s < lim && *s) s++;
	return s < lim ? s : NULL;
}

const char *uenv_next(const u8 *data, u32 len, const char *cur)
{
	const char *s;
	if (!cur) s = (const char *)data;
	else {
		const char *e = str_end(data, len, cur);
		if (!e) return NULL;
		s = e + 1;
	}
	if (s >= (const char *)data + len || !*s) return NULL;
	return str_end(data, len, s) ? s : NULL;
}

/* envmatch(): name has no '=' here */
static const char *match(const char *name, const char *entry)
{
	while (*name && *name == *entry) { name++; entry++; }
	return (!*name && *entry == '=') ? entry + 1 : NULL;
}

const char *uenv_get(const u8 *data, u32 len, const char *name)
{
	for (const char *e = uenv_next(data, len, NULL); e; e = uenv_next(data, len, e)) {
		const char *v = match(name, e);
		if (v) return v;
	}
	return NULL;
}

static long used_len(const u8 *data, u32 len)
{
	const char *e = NULL, *last = NULL;
	if (len == 0) return -1;
	for (e = uenv_next(data, len, NULL); e; e = uenv_next(data, len, e)) last = e;
	if (!last) return data[0] == 0 ? 0 : -1;          /* empty env, or an unterminated first string */
	const char *z = str_end(data, len, last);
	if (!z) return -1;
	u32 pos = (u32)(z - (const char *)data) + 1;      /* the byte after the last entry's NUL */
	/* uenv_next stopped either on a NUL here (the terminator) or because the next string is unterminated */
	if (pos >= len || data[pos] != 0) return -1;
	return (long)pos;
}

int uenv_set(u8 *data, u32 len, const char *name, const char *value, bool *changed)
{
	*changed = false;
	if (!name || !*name || strchr(name, '=')) return -EINVAL;
	if (used_len(data, len) < 0) return -EBADMSG;          /* "environment not terminated" */
	const char *entry = NULL, *old = NULL;
	for (const char *e = uenv_next(data, len, NULL); e; e = uenv_next(data, len, e)) {
		old = match(name, e);
		if (old) { entry = e; break; }
	}
	bool has_val = value && *value;
	bool deleting = old && !has_val;
	bool creating = !old && has_val;
	bool overwriting = old && has_val && !str_eq(old, value);
	if (!deleting && !creating && !overwriting) return 0;      /* "Nothing to do" */
	if ((deleting || overwriting) && str_eq(name, "serial#")) return -EROFS;   /* "serial#:so" */

	u32 nl = (u32)strlen(name), vl = has_val ? (u32)strlen(value) : 0;
	long used = used_len(data, len);
	u32 elen = entry ? (u32)(str_end(data, len, entry) - entry) + 1 : 0;
	if (has_val) {
		/* append position after deletion: fw_env writes at the second NUL of the terminator, or at 0 if empty */
		long after = used - (long)elen;
		long pos = after > 0 ? after : 0;
		if ((long)(nl + vl + 3) > (long)len - pos) return -ENOSPC;
	}
	if (entry) {
		/* delete: shift the tail (through the terminating double NUL) down over the entry, like fw_env_write */
		u8 *dst = (u8 *)entry;
		const u8 *src = (const u8 *)entry + elen;
		long tail = (const u8 *)data + used + 1 - src;      /* bytes through the second NUL */
		if (tail <= 1) { dst[0] = 0; if (dst + 1 < data + len) dst[1] = 0; }
		else { memmove(dst, src, (size_t)tail); }
	}
	if (has_val) {
		long u = used_len(data, len);
		u8 *w = data + (u > 0 ? u : 0);
		memcpy(w, name, nl);
		w[nl] = '=';
		memcpy(w + nl + 1, value, vl);
		w[nl + 1 + vl] = 0;
		w[nl + 2 + vl] = 0;
	}
	*changed = true;
	return 0;
}

int uenv_select(const u8 *img0, const u8 *img1, u32 envsize, enum uenv_scheme s, struct uenv_info *info)
{
	struct uenv_info x = { { false, false }, { 0, 0 }, false, -1 };
	u32 hdr = img1 ? 5 : 4;
	x.crc_ok[0] = crc32_ieee(0, img0 + hdr, envsize - hdr) == uenv_crc_stored(img0);
	if (!img1) {
		x.current = x.crc_ok[0] ? 0 : -EBADMSG;
	} else {
		x.crc_ok[1] = crc32_ieee(0, img1 + hdr, envsize - hdr) == uenv_crc_stored(img1);
		x.flag[0] = img0[4];
		x.flag[1] = img1[4];
		u8 f0 = x.flag[0], f1 = x.flag[1];
		if (x.crc_ok[0] && !x.crc_ok[1]) x.current = 0;
		else if (!x.crc_ok[0] && x.crc_ok[1]) x.current = 1;
		else if (!x.crc_ok[0] && !x.crc_ok[1]) x.current = -EBADMSG;
		else if (s == UENV_FLAG_BOOLEAN) {
			if (f0 == 1 && f1 == 0) x.current = 0;
			else if (f0 == 0 && f1 == 1) x.current = 1;
			else if (f0 == f1) x.current = 0;
			else if (f0 == 0xff) x.current = 0;
			else if (f1 == 0xff) x.current = 1;
			else x.current = 0;
		} else {                                  /* INCREMENTAL */
			if (f0 == 255 && f1 == 0) x.current = 1;
			else if ((f1 == 255 && f0 == 0) || f0 >= f1) x.current = 0;
			else x.current = 1;
		}
	}
	if (info) *info = x;
	return x.current;
}

/* The module's U-Boot 2011.12 env_relocate_spec (= uboot_falcon env_sf.c:200-225):
 * one good CRC -> that copy; both good -> copy 0 ONLY for flags (1,0), EVERY other pair -> copy 1. */
int uenv_select_uboot(const u8 *img0, const u8 *img1, u32 envsize)
{
	bool ok0 = crc32_ieee(0, img0 + 5, envsize - 5) == uenv_crc_stored(img0);
	bool ok1 = crc32_ieee(0, img1 + 5, envsize - 5) == uenv_crc_stored(img1);
	if (!ok0 && !ok1) return -EBADMSG;
	if (ok0 != ok1) return ok0 ? 0 : 1;
	return (img0[4] == 1 && img1[4] == 0) ? 0 : 1;
}



/* ================================================================================== device layer */
#if defined(__mips__)

#define UENV_CONFIG "/etc/fw_env.config"
#define UENV_LOCK "/var/lock/fw_printenv.lock"
#define UENV_LOCK_MS 10000

static void record_identity(struct uenv_dev *d, const struct stat *st)
{
	d->id_fmt = st->st_mode & S_IFMT;
	d->id_dev = st->st_dev;
	d->id_ino = st->st_ino;
	d->id_rdev = st->st_rdev;
}

/* the same object check_dev examined: a device by its number, a file by (st_dev, st_ino) */
static bool same_identity(const struct uenv_dev *d, const struct stat *st)
{
	if ((st->st_mode & S_IFMT) != d->id_fmt) return false;
	if (S_ISCHR(st->st_mode)) return st->st_rdev == d->id_rdev;
	return st->st_dev == d->id_dev && st->st_ino == d->id_ino;
}

static int check_dev(struct uenv_dev *d)
{
	int fd = open(d->path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	struct stat st;
	int r = fstat(fd, &st) ? -errno : 0;
	if (!r) record_identity(d, &st);
	if (!r && S_ISCHR(st.st_mode)) {
		struct mtdio_info mi;
		r = ioctl(fd, MTDIO_GETINFO, &mi) < 0 ? -errno : 0;
		if (!r) {
			if (mi.type == UENV_MTD_NANDFLASH || mi.type == UENV_MTD_UBIVOLUME) r = -ENOTSUP;   /* difference 6 */
			else if (mi.type != UENV_MTD_NORFLASH && mi.type != UENV_MTD_DATAFLASH) r = -EINVAL;
		}
		if (!r) {
			d->is_chr = true;
			d->mtd_type = mi.type;
			if (d->erasesize == 0 && d->sectors == 0 && mi.erasesize > 0 && mi.type == UENV_MTD_NORFLASH)
				d->erasesize = mi.erasesize;
			if (d->erasesize == 0) d->erasesize = d->envsize;
		}
	} else if (!r && S_ISREG(st.st_mode)) {
		d->mtd_type = UENV_MTD_ABSENT;
		if (d->erasesize == 0) d->erasesize = 0x200;
		if (d->offset < 0) r = -ENOTSUP;               /* negative offsets need BLKGETSIZE64 */
	} else if (!r) {
		r = -ENOTSUP;                                    /* block devices / UBI: not on this SoC */
	}
	close(fd);
	if (r) return r;
	if (d->sectors == 0) d->sectors = (d->envsize + d->erasesize - 1) / d->erasesize;
	if (d->offset % d->erasesize) return -EINVAL;      /* "does not start on (erase) block boundary" */
	if ((u64)d->envsize > (u64)d->sectors * d->erasesize) return -EINVAL;
	return 0;
}

/* bytes a write to this copy may touch: the erase span (>= envsize, check_dev) */
static u64 dev_span(const struct uenv_dev *d) { return (u64)d->sectors * d->erasesize; }

static bool copies_overlap(const struct uenv_dev *a, const struct uenv_dev *b)
{
	if (a->id_fmt != b->id_fmt) return false;
	if (a->id_fmt == S_IFCHR ? a->id_rdev != b->id_rdev : (a->id_dev != b->id_dev || a->id_ino != b->id_ino))
		return false;
	s64 a0 = a->offset, b0 = b->offset;
	return a0 < b0 + (s64)dev_span(b) && b0 < a0 + (s64)dev_span(a);
}

int uenv_open(struct uenv *e, const char *config_path, const char *lockpath, u8 *buf0, u8 *buf1,
			u8 *work, u32 bufsize, u32 flags)
{
	char text[1024];
	memset(e, 0, sizeof *e);
	e->lockfd = -1;
	e->flags = flags;
	e->lockpath = lockpath ? lockpath : UENV_LOCK;
	e->img[0] = buf0;
	e->img[1] = buf1;
	e->work = work;
	long n = io_read_file(config_path ? config_path : UENV_CONFIG, text, sizeof text);
	if (n < 0) return (int)n;
	int r = uenv_parse_config(text, (u32)n, &e->cfg);
	if (r) return r;
	if (!(flags & UENV_NO_LOCK)) {
		e->lockfd = open(e->lockpath, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
		if (e->lockfd < 0) return -errno;
		r = io_flock_timeout(e->lockfd, LOCK_EX, UENV_LOCK_MS);
		if (r) goto fail;
	}
	for (u32 i = 0; i < e->cfg.ndev; i++) {
		r = check_dev(&e->cfg.dev[i]);
		if (r) goto fail;
	}
	e->redundant = e->cfg.ndev == 2;
	e->envsize = e->cfg.dev[0].envsize;
	if (e->redundant && e->cfg.dev[1].envsize != e->envsize) { r = -EINVAL; goto fail; }
	e->overlap = e->redundant && copies_overlap(&e->cfg.dev[0], &e->cfg.dev[1]);
	if (e->envsize < 8 || e->envsize > bufsize || e->envsize > UENV_MAX_SIZE) { r = -EFBIG; goto fail; }
	if (e->redundant) {
		int t0 = e->cfg.dev[0].mtd_type, t1 = e->cfg.dev[1].mtd_type;
		if (t0 == UENV_MTD_NORFLASH && t1 == UENV_MTD_NORFLASH) e->scheme = UENV_FLAG_BOOLEAN;
		else if (t0 == UENV_MTD_DATAFLASH && t1 == UENV_MTD_DATAFLASH) e->scheme = UENV_FLAG_BOOLEAN;
		else if (t0 == UENV_MTD_ABSENT && t1 == UENV_MTD_ABSENT)
			e->scheme = (flags & UENV_FORCE_BOOLEAN) ? UENV_FLAG_BOOLEAN : UENV_FLAG_INCREMENTAL;
		else { r = -EINVAL; goto fail; }               /* "Incompatible flash types!" */
	}
	for (u32 i = 0; i < e->cfg.ndev; i++) {
		int fd = open(e->cfg.dev[i].path, O_RDONLY | O_CLOEXEC, 0);
		if (fd < 0) fd = -errno;
		if (fd < 0) { r = fd; goto fail; }
		long got = io_pread_full(fd, e->img[i], e->envsize, e->cfg.dev[i].offset);
		close(fd);
		if (got < 0) { r = (int)got; goto fail; }
		if ((u32)got != e->envsize) { r = -EIO; goto fail; }
	}
	r = uenv_select(e->img[0], e->redundant ? e->img[1] : NULL, e->envsize, e->scheme, &e->info);
	if (r < 0) goto fail;                                   /* difference 2: never a default env */
	e->current = r;
	if ((flags & UENV_SYNC_COPIES) && e->redundant)
		e->info.data_differ = memcmp(e->img[0] + 5, e->img[1] + 5, e->envsize - 5) != 0;
	return 0;
fail:
	uenv_close(e);
	return r;
}

const char *uenv_getvar(const struct uenv *e, const char *name)
{
	u32 hdr = e->redundant ? 5 : 4;
	return uenv_get(e->img[e->current] + hdr, e->envsize - hdr, name);
}

static int open_for_write(const struct uenv *e, int idx)
{
	const struct uenv_dev *d = &e->cfg.dev[idx];
	int fd = open(d->path, O_RDWR | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	struct stat st;
	int r = fstat(fd, &st) ? -errno : 0;
	if (!r && S_ISCHR(st.st_mode) && !(e->flags & UENV_ALLOW_MTD_WRITE)) r = -EPERM;   /* difference 5 */
	else if (!r && (!same_identity(d, &st) || S_ISCHR(st.st_mode) != d->is_chr)) r = -ESTALE;
	if (r) {
		close(fd);
		return r;
	}
	return fd;
}

static int sync_fd(int fd)
{
	int s = fsync(fd);
	if (s < 0) s = -errno;
	return (s && s != -EINVAL && s != -EROFS) ? s : 0;     /* mtdchar and some files cannot fsync */
}

/* program n bytes at copy offset `at` (NOR: bits can only be cleared, so this is valid over erased or matching bits) */
static int program(int fd, const struct uenv_dev *d, u32 at, const u8 *buf, u32 n)
{
	if (lseek(fd, (off_t)(d->offset + at), SEEK_SET) < 0) return -errno;   /* fw_env: lseek + write */
	long w;
	if (n == 1) {
		ssize_t k = write(fd, buf, 1);
		w = k < 0 ? -errno : (long)k;
	} else {
		w = io_write_all(fd, buf, n);
	}
	if (w < 0) return (int)w;
	if (w != (long)n) return -EIO;
	return sync_fd(fd);
}

static int mtd_unlock(int fd, const struct uenv_dev *d, struct mtdio_erase *ei)
{
	ei->start = (u32)d->offset;
	ei->length = d->sectors * d->erasesize;
	if (!d->is_chr) return 0;
	int locked = ioctl(fd, MTDIO_ISLOCKED, ei);
	if (locked > 0) ioctl(fd, MTDIO_UNLOCK, ei);
	return locked > 0;
}

static void mtd_relock(int fd, int was_locked, struct mtdio_erase *ei)
{
	if (was_locked > 0) ioctl(fd, MTDIO_LOCK, ei);
}

/* erase the copy's whole span; a regular file under UENV_FORCE_BOOLEAN gets 0xFF (NOR emulation, tests).
 * `scratch` (envsize bytes) is clobbered. */
static int erase_copy(struct uenv *e, int fd, int idx, u8 *scratch)
{
	const struct uenv_dev *d = &e->cfg.dev[idx];
	if (d->is_chr) {
		if (e->envsize % d->erasesize) return -ENOTSUP;           /* no read-modify-write buffer */
		struct mtdio_erase ei = { (u32)d->offset, d->sectors * d->erasesize };
		u64 t0 = mono_ms();
		int r = ioctl(fd, MTDIO_ERASE, &ei);
		if (r < 0) r = -errno;
		u32 ms = (u32)(mono_ms() - t0);
		if (ms > e->erase_ms) e->erase_ms = ms;
		return r;
	}
	bool nor = e->redundant ? e->scheme == UENV_FLAG_BOOLEAN : (e->flags & UENV_FORCE_BOOLEAN) != 0;
	if (!nor) return 0;                                           /* INCREMENTAL files: plain overwrite */
	memset(scratch, 0xff, e->envsize);
	u64 span = dev_span(d);
	for (u64 o = 0; o < span; o += e->envsize) {
		long w = io_pwrite_all(fd, scratch, (size_t)MIN((u64)e->envsize, span - o), d->offset + (s64)o);
		if (w < 0) return (int)w;
	}
	return 0;
}

/* Which copy do the readers select NOW? Re-reads both copies from the write fds into e->img[] and applies fw_env's
 * rule (what uenv/fw_printenv read) and, for the BOOLEAN scheme, this unit's U-Boot 2011.12 rule. Returns the
 * copy index both select, -1 if they disagree, or -errno if a copy cannot be read / neither is valid. */
static int readers_select(struct uenv *e, const int fds[2])
{
	for (u32 i = 0; i < e->cfg.ndev; i++) {
		long got = io_pread_full(fds[i], e->img[i], e->envsize, e->cfg.dev[i].offset);
		if (got < 0) return (int)got;
		if ((u32)got != e->envsize) return -EIO;
	}
	int a = uenv_select(e->img[0], e->redundant ? e->img[1] : NULL, e->envsize, e->scheme, &e->info);
	if (a < 0 || !e->redundant || e->scheme != UENV_FLAG_BOOLEAN) return a;
	int b = uenv_select_uboot(e->img[0], e->img[1], e->envsize);
	return a == b ? a : -1;
}

/* A write step failed (err) after the target copy may have been touched. The protocol keeps both readers agreeing
 * at every step, so find out WHICH copy they select and report the truth: the target holding exactly the new image
 * (e->work) -> committed after all (0, *written); the old copy -> err. If neither can be established, invalidate the
 * target (clear its CRC to 0: a NOR bit-clear, no erase) so both readers fall back to the old copy, and look once
 * more. e->img[] and e->info then hold what is on the media; e->current what the readers select. */
static int settle(struct uenv *e, const int fds[2], int target, int err, bool *written)
{
	int prev = e->current;
	for (int attempt = 0; attempt < 2; attempt++) {
		int sel = readers_select(e, fds);
		if (sel == target && !memcmp(e->img[target], e->work, e->envsize)) {
			e->current = target;
			*written = true;
			return 0;
		}
		if (sel == prev) return err;
		if (attempt || !e->redundant) break;
		static const u8 zero[4] = { 0, 0, 0, 0 };
		struct mtdio_erase ei;
		int lk = mtd_unlock(fds[target], &e->cfg.dev[target], &ei);
		program(fds[target], &e->cfg.dev[target], 0, zero, 4);
		mtd_relock(fds[target], lk, &ei);
	}
	return err;                              /* could not establish which copy is selected: the caller must reopen */
}

/* the checks every write starts with (differences 7 and 5) */
static int write_allowed(const struct uenv *e)
{
	if (!e->work) return -EINVAL;
	if (e->overlap) return -EINVAL;                    /* difference 7: the write would erase the only copy */
	for (u32 i = 0; i < e->cfg.ndev; i++)
		if (e->cfg.dev[i].is_chr && !(e->flags & UENV_ALLOW_MTD_WRITE)) return -EPERM;   /* difference 5 */
	return 0;
}

static int commit_work(struct uenv *e, bool *written);

int uenv_setvars(struct uenv *e, const char *const *names, const char *const *values, u32 n, bool *written)
{
	*written = false;
	e->touched = e->resync = false;
	e->tries = e->erase_ms = 0;
	int a = write_allowed(e);
	if (a) return a;
	u32 hdr = e->redundant ? 5 : 4;
	memcpy(e->work, e->img[e->current], e->envsize);
	u8 *data = e->work + hdr;
	u32 dlen = e->envsize - hdr;
	if (uenv_get(data, dlen, ".flags")) return -ENOTSUP;           /* difference 4 */
	bool any = false;
	for (u32 i = 0; i < n; i++) {
		bool ch;
		int r = uenv_set(data, dlen, names[i], values ? values[i] : NULL, &ch);
		if (r) return r;
		any |= ch;
	}
	bool sync = (e->flags & UENV_SYNC_COPIES) && e->redundant &&
		    (e->info.data_differ || !e->info.crc_ok[0] || !e->info.crc_ok[1]);
	if (!any && !sync) return 0;                                           /* difference 1 */
	e->resync = !any;
	return commit_work(e, written);
}

int uenv_setimage(struct uenv *e, const u8 *data, u32 dlen, bool force, bool *written)
{
	*written = false;
	e->touched = e->resync = false;
	e->tries = e->erase_ms = 0;
	int a = write_allowed(e);
	if (a) return a;
	u32 hdr = e->redundant ? 5 : 4;
	if (dlen > e->envsize - hdr) return -ENOSPC;
	memset(e->work, 0, e->envsize);
	memcpy(e->work + hdr, data, dlen);
	u8 *area = e->work + hdr;
	u32 alen = e->envsize - hdr;
	if (used_len(area, alen) < 0) return -EBADMSG;                 /* "environment not terminated" */
	if (uenv_get(area, alen, ".flags")) return -ENOTSUP;           /* difference 4 */
	bool same = !memcmp(area, e->img[e->current] + hdr, alen);
	if (same && !force) return 0;                                       /* difference 1 */
	return commit_work(e, written);
}

static int commit_single(struct uenv *e, bool *written);
/* A COPY THAT DOES NOT TAKE THE IMAGE — its erase or its program fails, or it reads back wrong — is erased and written again,
 * three times in all, a pause between them: a block that fails one erase may take the next. Only steps 1-3 are repeated:
 * until step 4 the old copy is untouched and both readers use it, and from there on nothing is done twice. No further try starts
 * once TRY_BUDGET_MS have passed: every other user of the environment waits 10 s for the lock, and one try on the slowest parts
 * (a 64 KiB erase up to 2 s, 256 pages) is under 3 s. A resync has one try: it stores nothing new, it is in the way of the start
 * it runs in, and the next start does it again. */
#define WRITE_TRIES 3
#define TRY_PAUSE_MS 300
#define TRY_BUDGET_MS 4000
static int commit_work(struct uenv *e, bool *written)
{
	if (!e->redundant) return commit_single(e, written);
	int cur = e->current, target = e->redundant ? !cur : cur;
	bool boolean = e->redundant && e->scheme == UENV_FLAG_BOOLEAN;
	u8 flag = 0;
	if (e->redundant) flag = boolean ? 1 : (u8)(e->img[cur][4] + 1);
	uenv_seal(e->work, e->envsize, e->redundant, flag);
	u8 crc[4];
	memcpy(crc, e->work, 4);
	bool crc_last = uenv_crc_stored(crc) != 0xffffffffu;

	int fds[2] = { -1, -1 };
	int r = 0;
	for (u32 i = 0; i < e->cfg.ndev && !r; i++) {
		fds[i] = open_for_write(e, (int)i);
		if (fds[i] < 0) r = fds[i];
	}
	if (r) goto out;                                      /* nothing written */
	const struct uenv_dev *dt = &e->cfg.dev[target], *dc = &e->cfg.dev[cur];
	struct mtdio_erase eit, eic;
	e->touched = true;            /* from here (the unlock included) a failure is a failed write, not a refusal */
	int lt = mtd_unlock(fds[target], dt, &eit);

	u64 t0 = mono_ms();
	for (;;) {
		e->tries++;
		r = erase_copy(e, fds[target], target, e->img[target]);                              /* 1 */
		if (!r && boolean && !crc_last) {     /* CRC collision: obsolete BEFORE the image can be valid */
			int lc = mtd_unlock(fds[cur], dc, &eic);
			r = program(fds[cur], dc, 4, (const u8 *)"\0", 1);
			mtd_relock(fds[cur], lc, &eic);
		}
		if (!r) {                                                                              /* 2 */
			if (crc_last) memset(e->work, 0xff, 4);
			r = program(fds[target], dt, 0, e->work, e->envsize);
		}
		if (!r) {                                                                              /* 3 */
			long got = io_pread_full(fds[target], e->img[target], e->envsize, dt->offset);
			if (got != (long)e->envsize || memcmp(e->img[target], e->work, e->envsize)) r = -EIO;
		}
		if (!r || e->tries == (e->resync ? 1 : WRITE_TRIES) || !boolean || !crc_last || mono_ms() - t0 > TRY_BUDGET_MS) break;
		(void)mono_sleep_ms(TRY_PAUSE_MS);
	}
	if (!r && boolean && crc_last) {                                                               /* 4 */
		int lc = mtd_unlock(fds[cur], dc, &eic);
		r = program(fds[cur], dc, 4, (const u8 *)"\0", 1);
		mtd_relock(fds[cur], lc, &eic);
	}
	if (!r && crc_last) {                                                                          /* 5 */
		r = program(fds[target], dt, 0, crc, 4);
		u8 back[4];
		if (!r && (io_pread_full(fds[target], back, 4, dt->offset) != 4 || memcmp(back, crc, 4))) r = -EIO;
	}
	if (r) {
		memcpy(e->work, crc, 4);                   /* e->work = the complete new image again */
		r = settle(e, fds, target, r, written);
	} else {
		memcpy(e->work, crc, 4);
		memcpy(e->img[target], e->work, e->envsize);
		if (boolean) e->img[cur][4] = 0;
		e->current = target;
		*written = true;
		uenv_select(e->img[0], e->redundant ? e->img[1] : NULL, e->envsize, e->scheme, &e->info);
		if ((e->flags & UENV_SYNC_COPIES) && e->redundant)
			e->info.data_differ = memcmp(e->img[0] + 5, e->img[1] + 5, e->envsize - 5) != 0;
	}
	mtd_relock(fds[target], lt, &eit);
out:
	for (int i = 0; i < 2; i++)
		if (fds[i] >= 0) close(fds[i]);
	return r;
}

/* ONE COPY (a board whose boot loader keeps one): the write erases the only environment there is, so a failed step has no
 * other copy to fall back to, and a module left so stops at its boot loader's prompt at the next start. While the power is on the
 * image is still in memory: the whole write is done again. (A power cut inside it stays this board's limit.) */

/* image (complete, its CRC sealed) over the copy: erase, everything but the CRC, read back, the CRC, read back. The CRC goes on
 * even when the read-back failed: a wrong image stays invalid under it, and one that is right and only could not be read counts */
static int put_single(struct uenv *e, int fd, u8 *image)
{
	const struct uenv_dev *d = &e->cfg.dev[0];
	u8 crc[4], back[4];
	int r = erase_copy(e, fd, 0, e->img[0]), v = 0;
	if (r) return r;
	memcpy(crc, image, 4);
	memset(image, 0xff, 4);
	r = program(fd, d, 0, image, e->envsize);
	if (!r) {
		long got = io_pread_full(fd, e->img[0], e->envsize, d->offset);
		if (got != (long)e->envsize || memcmp(e->img[0], image, e->envsize)) v = -EIO;
	}
	memcpy(image, crc, 4);
	if (r) return r;
	r = program(fd, d, 0, crc, 4);
	if (!r && (io_pread_full(fd, back, 4, d->offset) != 4 || memcmp(back, crc, 4))) r = -EIO;
	return r ? r : v;
}

static int commit_single(struct uenv *e, bool *written)
{
	const int fds[2] = { open_for_write(e, 0), -1 };
	if (fds[0] < 0) return fds[0];                        /* nothing written */
	u8 *old = malloc(e->envsize);
	int r = old ? -EIO : -ENOMEM;
	if (!old) goto out;                                   /* nothing written */
	memcpy(old, e->img[0], e->envsize);
	uenv_seal(e->work, e->envsize, false, 0);
	struct mtdio_erase ei;
	e->touched = true;
	int lk = mtd_unlock(fds[0], &e->cfg.dev[0], &ei);
	while (e->tries < WRITE_TRIES && r) {
		e->tries++;
		r = put_single(e, fds[0], e->work);
		if (r) r = settle(e, fds, 0, r, written);     /* (0: the media holds the new image after all) */
	}
	if (!r) {
		memcpy(e->img[0], e->work, e->envsize);
		*written = true;
	}
	/* the new image does not go on: the old one back, unless it is still there */
	int back = r && readers_select(e, fds) < 0 ? -EIO : 0;
	for (int t = 0; t < WRITE_TRIES && back; t++)
		if (!(back = put_single(e, fds[0], old))) memcpy(e->img[0], old, e->envsize);
	mtd_relock(fds[0], lk, &ei);
out:
	if (old) explicit_bzero(old, e->envsize);             /* it held credentials */
	free(old);
	close(fds[0]);
	return r;
}

void uenv_close(struct uenv *e)
{
	if (e->lockfd >= 0) {
		flock(e->lockfd, LOCK_UN);
		close(e->lockfd);
		e->lockfd = -1;
	}
}
#endif
