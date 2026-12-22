/* SPDX-License-Identifier: GPL-2.0-only */
/* si_core.c — slot_inspect's driver: the uImage, the rootfs probe, the files, the package list, the document.
 * See si.h. PURE (host-testable). */
#include "si.h"
#include "omng_status.h"
#include "../common/omng_paths.h"
#include "xz.h"
#include "str/str.h"
#include "arena/arena.h"
#include "crc32/crc32.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>

const char *const si_file_paths[SI_NFILES] = {
	"/etc/openwrt_release", "/etc/openwrt_version", OMNG_VENDOR_IMAGE_VERSION, "/etc/peterpon_release",
};

/* the device reader (a file descriptor): the module's programs; a Windows build of the decoders (the PC tool, which hands them
 * an image file's bytes through its own reader) has no pread */
#ifndef _WIN32
long si_dev_pread(void *ctx, void *buf, u32 n, u64 off)
{
	struct si_dev *d = ctx;
	for (;;) {
		long r = pread(d->fd, buf, n, (s64)off);
		if (r < 0) r = -errno;
		if (r == -EINTR) continue;
		return r;
	}
}
#endif

void si_init(struct si *s, const struct si_io *io, const struct si_mem *mem)
{
	memset(s, 0, sizeof *s);
	s->io = *io;
	s->mem = *mem;
	arena_init(&s->arena, mem->arena, SI_ARENA_CAP);
	si_xz_bind(s);
}

void si_error(struct si *s, const char *code)
{
	for (u32 i = 0; i < s->nerr; i++)
		if (str_eq(s->err[i], code)) return;
	if (s->nerr < SI_MAX_ERRS - 1u) s->err[s->nerr++] = code;
	else if (s->nerr == SI_MAX_ERRS - 1u) s->err[s->nerr++] = "errors_truncated";
}

int si_read(struct si *s, u64 off, void *buf, u32 n)
{
	if (s->timed_out) return -ETIMEDOUT;
	if (s->io.now_ms && s->io.deadline_ms && s->io.now_ms() >= s->io.deadline_ms) {
		s->timed_out = true;
		si_error(s, "timeout");
		return -ETIMEDOUT;
	}
	if (off > s->io.size || n > s->io.size - off) {
		si_error(s, "read_beyond_device");
		return -EIO;
	}
	u8 *p = buf;
	u32 got = 0;
	while (got < n) {
		long r = s->io.pread(s->io.ctx, p + got, n - got, off + got);
		if (r <= 0) {
			si_error(s, "read_failed");
			return -EIO;
		}
		got += (u32)r;
		s->read_bytes += (u64)r;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------ uImage */
static const char *uimg_comp(u8 c)
{
	static const char *const n[] = { "none", "gzip", "bzip2", "lzma", "lzo", "lz4", "zstd" };
	return c < ARRAY_LEN(n) ? n[c] : "unknown";
}

static bool all_ff(const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (p[i] != 0xFF) return false;
	return true;
}

static void do_uimage(struct si *s)
{
	u8 h[64];
	if (s->io.size < 64 || si_read(s, 0, h, 64) < 0) {
		if (s->io.size < 64) si_error(s, "device_too_small");
		return;
	}
	if (get_be32(h) != 0x27051956u) {
		si_error(s, all_ff(h, 64) ? "slot_erased" : "uimage_none");
		return;
	}
	u32 hcrc = get_be32(h + 4);
	u8 z[64];
	memcpy(z, h, 64);
	memset(z + 4, 0, 4);
	if (crc32_ieee(0, z, 64) != hcrc) {
		si_error(s, "uimage_bad_hcrc");
		return;
	}
	s->have_uimage = true;
	s->uimg.hcrc = hcrc;
	s->uimg.time = get_be32(h + 8);
	s->uimg.size = get_be32(h + 12);
	s->uimg.load = get_be32(h + 16);
	s->uimg.ep = get_be32(h + 20);
	s->uimg.dcrc = get_be32(h + 24);
	s->uimg.os = h[28];
	s->uimg.arch = h[29];
	s->uimg.type = h[30];
	s->uimg.comp = h[31];
	u32 nl = 0;
	while (nl < 32 && h[32 + nl]) nl++;
	memcpy(s->uimg.name, h + 32, nl);
	s->uimg.name[nl] = 0;
	if ((u64)s->uimg.size > s->io.size - 64) {
		si_error(s, "uimage_beyond_slot");
		return;
	}
	s->uimg.fits = true;
}

/* the full data CRC, streamed through the input buffer (after do_uimage found a header whose data fits the slot) */
static void do_uimage_crc(struct si *s)
{
	if (!s->have_uimage || !s->uimg.fits || s->uimg.dcrc_done) return;
	u32 crc = 0;
	for (u32 done = 0; done < s->uimg.size;) {
		u32 n = MIN(SI_IN_CAP, s->uimg.size - done);
		if (si_read(s, 64u + done, s->mem.in, n) < 0) return;
		crc = crc32_ieee(crc, s->mem.in, n);
		done += n;
	}
	s->uimg.dcrc_done = true;
	s->uimg.dcrc_ok = crc == s->uimg.dcrc;
	if (!s->uimg.dcrc_ok) si_error(s, "uimage_bad_dcrc");
}

/* ------------------------------------------------------------------------------------------------ files */
struct textcap {
	char *buf;
	u32 len;
	bool cut;
};

static int text_sink(void *ctx, const u8 *p, u32 n)
{
	struct textcap *t = ctx;
	u32 room = SI_FILE_CAP - t->len;
	if (n > room) {
		memcpy(t->buf + t->len, p, room);
		t->len += room;
		t->cut = true;
		return 1;
	}
	memcpy(t->buf + t->len, p, n);
	t->len += n;
	return 0;
}

static void do_files(struct si *s, const struct si_fsops *ops, void *fs)
{
	for (u32 i = 0; i < SI_NFILES && !s->timed_out; i++) {
		u32 mark = arena_mark(&s->arena);
		struct textcap t = { arena_alloc(&s->arena, SI_FILE_CAP + 1u, 1), 0, false };
		if (!t.buf) {
			si_error(s, "out_of_memory");
			return;
		}
		int r = si_fs_cat(s, ops, fs, si_file_paths[i], text_sink, &t);
		if (r < 0) {                                     /* absent: null; an error was recorded by the reader */
			arena_rewind(&s->arena, mark);
			continue;
		}
		if (t.cut) si_error(s, "file_truncated");
		t.buf[t.len] = 0;
		s->file_text[i] = t.buf;
		arena_rewind(&s->arena, mark + t.len + 1u);  /* keep only the text itself */
	}
}

static void do_packages(struct si *s, const struct si_fsops *ops, void *fs)
{
	static const char *const db[2] = { SI_APK_DB, SI_OPKG_DB };
	for (u32 i = 0; i < 2 && !s->timed_out; i++) {
		struct si_pkgparse p;
		u32 mark = arena_mark(&s->arena);
		si_pkg_begin(&p, s, i == 1);
		int r = si_fs_cat(s, ops, fs, db[i], si_pkg_sink, &p);
		if (r == -ENOENT || r == -EISDIR) {
			arena_rewind(&s->arena, mark);
			continue;
		}
		if (r < 0 && !s->cat_found) return;              /* the image could not be walked (the code is recorded) */
		s->pkg_db = db[i];
		if (r < 0) {                                     /* the database exists but could not be read whole */
			s->npkgs = 0;
			si_error(s, "packages_unreadable");
			return;
		}
		si_pkg_end(&p);
		s->pkgs_valid = true;
		return;
	}
}

/* ------------------------------------------------------------------------------------------------ the inspection */
void si_uimage(struct si *s)
{
	do_uimage(s);
	do_uimage_crc(s);
}

void si_uimage_header(struct si *s)
{
	do_uimage(s);
}

void si_uimage_crc(struct si *s)
{
	do_uimage_crc(s);
}

int si_rootfs(struct si *s, void **fs, const struct si_fsops **ops)
{
	*fs = NULL;
	*ops = NULL;
	if (!s->have_uimage || !s->uimg.fits) return -ENOENT;
	/* the rootfs: right after the kernel, or at the next 64 KiB boundary (luci.gpon check_image, mtdsplit's rule) */
	u64 k_end = 64u + (u64)s->uimg.size;
	u64 cand[2] = { k_end, (k_end + 0xFFFFu) & ~(u64)0xFFFFu };
	for (u32 i = 0; i < 2 && !s->timed_out; i++) {
		if (i == 1 && cand[1] == cand[0]) break;
		if (si_sqfs_probe(s, cand[i])) {
			s->rootfs_type = "squashfs";
			s->rootfs_off = cand[i];
			return si_sqfs_open(s, cand[i], fs, ops);
		}
		if (si_erofs_probe(s, cand[i])) {
			s->rootfs_type = "erofs";
			s->rootfs_off = cand[i];
			return si_erofs_open(s, cand[i], fs, ops);
		}
	}
	if (!s->timed_out) si_error(s, "rootfs_none");
	return -ENOENT;
}

void si_inspect(struct si *s)
{
	void *fs;
	const struct si_fsops *ops;
	si_uimage(s);
	if (si_rootfs(s, &fs, &ops) < 0) return;
	do_files(s, ops, fs);
	do_packages(s, ops, fs);
}

/* ------------------------------------------------------------------------------------------------ path walk */
#define SI_MAX_DEPTH 32u
#define SI_MAX_LINKS 8u
#define SI_PATH_CAP  512u

struct linkcap {
	char *buf;
	u32 len, cap;
};

static int link_sink(void *ctx, const u8 *p, u32 n)
{
	struct linkcap *l = ctx;
	if (n > l->cap - l->len) return -ENAMETOOLONG;
	memcpy(l->buf + l->len, p, n);
	l->len += n;
	return 0;
}

int si_fs_cat(struct si *s, const struct si_fsops *ops, void *fs, const char *path, si_sink sink, void *sctx)
{
	return si_fs_cat_range(s, ops, fs, path, 0, ~(u64)0, sink, sctx);
}

int si_fs_cat_range(struct si *s, const struct si_fsops *ops, void *fs, const char *path, u64 off, u64 len, si_sink sink,
                    void *sctx)
{
	char work[SI_PATH_CAP], tgt[SI_PATH_CAP];
	u64 stack[SI_MAX_DEPTH];
	u32 depth = 0, links = 0;
	u64 root;
	int r = ops->root(fs, &root);
	if (r < 0) return r;
	u32 wl = (u32)strlcpy(work, path, sizeof work);
	if (wl >= sizeof work) return -ENAMETOOLONG;
	stack[depth++] = root;
	s->cat_found = false;
	u32 pos = 0;
	for (;;) {
		while (pos < wl && work[pos] == '/') pos++;
		if (pos >= wl) break;                                /* the path names a directory */
		u32 st = pos;
		while (pos < wl && work[pos] != '/') pos++;
		const char *name = work + st;
		u32 nl = pos - st;
		if (nl == 1 && name[0] == '.') continue;
		if (nl == 2 && name[0] == '.' && name[1] == '.') {
			if (depth > 1) depth--;
			continue;
		}
		u64 ino;
		r = ops->lookup(fs, stack[depth - 1], name, nl, &ino);
		if (r < 0) return r;
		u32 mode;
		u64 size;
		r = ops->stat(fs, ino, &mode, &size);
		if (r < 0) return r;
		if ((mode & SI_S_IFMT) == SI_S_IFLNK) {
			if (++links > SI_MAX_LINKS) {
				si_error(s, "symlink_loop");
				return -ELOOP;
			}
			if (size == 0 || size >= SI_PATH_CAP) {
				si_error(s, "symlink_bad");
				return -ENAMETOOLONG;
			}
			struct linkcap l = { tgt, 0, SI_PATH_CAP - 1u };
			r = ops->read(fs, ino, 0, size, link_sink, &l);
			if (r < 0) return r;
			/* new path = target + the rest of the old one */
			u32 rest = wl - pos;
			if (l.len + rest >= SI_PATH_CAP) {
				si_error(s, "symlink_bad");
				return -ENAMETOOLONG;
			}
			memmove(tgt + l.len, work + pos, rest);
			wl = l.len + rest;
			memcpy(work, tgt, wl);
			work[wl] = 0;
			pos = 0;
			if (work[0] == '/') depth = 1;                   /* absolute: from the root again */
			continue;
		}
		if (pos >= wl) {                                     /* the last component */
			if ((mode & SI_S_IFMT) != SI_S_IFREG) return -EISDIR;
			s->cat_found = true;
			if (off >= size) return 0;
			return ops->read(fs, ino, off, MIN(len, size - off), sink, sctx);
		}
		if ((mode & SI_S_IFMT) != SI_S_IFDIR) return -ENOENT;
		if (depth >= SI_MAX_DEPTH) {
			si_error(s, "path_too_deep");
			return -ELOOP;
		}
		stack[depth++] = ino;
	}
	return -EISDIR;
}

/* ------------------------------------------------------------------------------------------------ the document */
static void kv_s(strbuf *sb, const char *k, const char *v, bool comma)
{
	if (comma) sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (v) omng_json_str(sb, v);
	else sb_puts(sb, "null");
}

void si_render(const struct si *s, const struct si_cost *c, strbuf *sb)
{
	omng_env_open(sb, SI_TOOL, SI_VERSION, c->pid);
	sb_putc(sb, ',');
	omng_json_key(sb, SI_TOOL);
	sb_putc(sb, '{');
	omng_json_key(sb, "slot");
	if (c->slot >= 0) sb_printf(sb, "%d", (int)c->slot);
	else sb_puts(sb, "null");
	kv_s(sb, "dev", c->dev, true);
	omng_json_kv_u(sb, "dev_bytes", s->io.size, true);

	sb_puts(sb, ",\"uimage\":");
	if (s->have_uimage) {
		sb_putc(sb, '{');
		kv_s(sb, "name", s->uimg.name, false);
		omng_json_kv_u(sb, "created_s", s->uimg.time, true);
		omng_json_kv_u(sb, "size", s->uimg.size, true);
		omng_json_kv_u(sb, "load", s->uimg.load, true);
		omng_json_kv_u(sb, "entry", s->uimg.ep, true);
		omng_json_kv_u(sb, "header_crc", s->uimg.hcrc, true);
		omng_json_kv_u(sb, "data_crc", s->uimg.dcrc, true);
		sb_puts(sb, ",\"data_crc_ok\":");
		if (s->uimg.dcrc_done) omng_json_bool(sb, s->uimg.dcrc_ok);
		else sb_puts(sb, "null");
		kv_s(sb, "comp", uimg_comp(s->uimg.comp), true);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}

	sb_puts(sb, ",\"rootfs\":{");
	kv_s(sb, "type", s->rootfs_type, false);
	kv_s(sb, "compression", s->rootfs_comp, true);
	sb_puts(sb, ",\"offset\":");
	if (s->rootfs_type) sb_printf(sb, "%llu", (unsigned long long)s->rootfs_off);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"bytes\":");
	if (s->rootfs_sized) sb_printf(sb, "%llu", (unsigned long long)s->rootfs_bytes);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"block_size\":");
	if (s->rootfs_sized) sb_printf(sb, "%u", s->rootfs_bs);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"created_s\":");
	if (s->rootfs_timed) sb_printf(sb, "%u", s->rootfs_time);
	else sb_puts(sb, "null");
	sb_putc(sb, '}');

	sb_puts(sb, ",\"files\":{");
	for (u32 i = 0; i < SI_NFILES; i++) kv_s(sb, si_file_paths[i], s->file_text[i], i > 0);
	sb_putc(sb, '}');

	kv_s(sb, "package_db", s->pkg_db, true);
	sb_puts(sb, ",\"packages\":");
	if (s->pkgs_valid) {
		sb_putc(sb, '[');
		for (u32 i = 0; i < s->npkgs; i++) {
			if (i) sb_putc(sb, ',');
			sb_putc(sb, '{');
			kv_s(sb, "name", s->pkgs[i].name, false);
			kv_s(sb, "version", s->pkgs[i].version, true);
			sb_putc(sb, '}');
		}
		sb_putc(sb, ']');
	} else {
		sb_puts(sb, "null");
	}
	omng_json_kv_u(sb, "cost_ms", c->cost_ms, true);
	omng_json_kv_u(sb, "cpu_ms", c->cpu_ms, true);
	omng_json_kv_u(sb, "read_bytes", s->read_bytes, true);
	sb_puts(sb, ",\"rss_peak_kb\":");
	if (c->rss_peak_kb >= 0) sb_printf(sb, "%d", (int)c->rss_peak_kb);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"errors\":[");
	for (u32 i = 0; i < s->nerr; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, s->err[i]);
	}
	sb_puts(sb, "]}");
	omng_env_close(sb, c->uptime_s, c->updated_s);
}
