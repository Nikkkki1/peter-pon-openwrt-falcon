/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SI_H
#define SI_H

#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>

#define SI_TOOL    "slot_inspect"
#define SI_VERSION "omci-utils-ng slot_inspect 1.0"

/* memory (the caller's, e.g. one anonymous mapping; untouched pages cost nothing) */
#define SI_IN_CAP    (1u << 20)
#define SI_OUT_CAP   (256u << 10)                  /* one decompressed squashfs block (block_size <= this) */
#define SI_XZ_CAP    ((1u << 20) + (96u << 10))    /* the decoders' state + the MicroLZMA dictionary (<= 1 MiB) */
#define SI_META_CAP  (4u * 8192u)                  /* metadata caches (squashfs: 2 x 8 KiB; EROFS: 2 x one block) */
#define SI_ARENA_CAP (128u << 10)                  /* file texts, package strings, the EROFS directory block */
#define SI_JSON_CAP  (192u << 10)                  /* the rendered document */
#define SI_MEM_TOTAL (SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP + SI_ARENA_CAP + SI_JSON_CAP)

#define SI_MAX_DICT   (1u << 20)                   /* EROFS lzma dictionary refused above this (erofs_dict_too_big) */
#define SI_FILE_CAP   4096u                        /* one identity file (longer: cut, file_truncated) */
#define SI_MAX_PKGS   1024u                        /* package list (longer: cut, packages_truncated) */
#define SI_MAX_ERRS   16u
#define SI_NFILES     4u

/* the four identity files, in document order */
extern const char *const si_file_paths[SI_NFILES];
/* the package databases, tried in this order (apk: our image; opkg: older OpenWrt) */
#define SI_APK_DB  "/lib/apk/db/installed"
#define SI_OPKG_DB "/usr/lib/opkg/status"

struct si_io {
	/* read n bytes at off: returns the count (short only at the end of the device) or -errno */
	long (*pread)(void *ctx, void *buf, u32 n, u64 off);
	void *ctx;
	u64 size;                   /* device bytes */
	u64 (*now_ms)(void);        /* monotonic ms; NULL = no deadline */
	u64 deadline_ms;            /* 0 = none */
};
/* the device reader slot_inspect and slot_verify hand si_io (ctx = a struct si_dev): one pread, retried on EINTR */
struct si_dev { int fd; };
long si_dev_pread(void *ctx, void *buf, u32 n, u64 off);

struct si_mem {
	u8 *in, *out, *xz, *meta, *arena;
	char *json;
	u8 *cache;
	u32 cache_cap;
};

struct si_pkg {
	const char *name, *version;
};

/* a stream consumer: 0 = continue, 1 = enough (stop, not an error), < 0 = error */
typedef int (*si_sink)(void *ctx, const u8 *p, u32 n);

struct si {
	struct si_io io;
	struct si_mem mem;
	u32 xz_used;
	struct arena arena;
	u64 read_bytes;
	bool cache_valid;                   /* mem.cache holds [0, cache_len) of the pcluster at cache_pa (cache_plen bytes) */
	u64 cache_pa, cache_plen;
	u32 cache_len;
	u32 cache_fills, cache_hits, cache_too_big;
	bool timed_out;
	bool cat_found;             /* si_fs_cat: the last path resolved to a regular file (a later error is a READ error) */
	const char *err[SI_MAX_ERRS];
	u32 nerr;

	/* results */
	bool have_uimage;
	struct {
		char name[33];
		u32 hcrc, time, size, load, ep, dcrc;
		u8 os, arch, type, comp;
		bool dcrc_ok, dcrc_done;
		bool fits;              /* header + data inside the slot: only then is a rootfs looked for after it */
	} uimg;
	const char *rootfs_type;    /* "squashfs" | "erofs" | NULL */
	const char *rootfs_comp;    /* e.g. "xz", "lzma", "none"; NULL when unknown */
	bool rootfs_sized;
	u64 rootfs_off, rootfs_bytes;
	u32 rootfs_bs;
	u32 rootfs_time;
	bool rootfs_timed;
	const char *file_text[SI_NFILES];
	const char *pkg_db;
	struct si_pkg *pkgs;
	u32 npkgs;
	bool pkgs_valid;
};

void si_init(struct si *s, const struct si_io *io, const struct si_mem *mem);
/* record an error code once (codes are static strings; beyond SI_MAX_ERRS the last slot reads "errors_truncated") */
void si_error(struct si *s, const char *code);
/* read [off, off+n) of the DEVICE, whole or error: 0, -EIO (short/failed: read_failed), -ETIMEDOUT (timeout) */
int si_read(struct si *s, u64 off, void *buf, u32 n);
/* the xz decoders' allocator (xz_config.h kmalloc/vmalloc) works on the si this points to */
void si_xz_bind(struct si *s);

/* the whole inspection; never fails — every problem is an error code in s */
void si_inspect(struct si *s);
/* its two first steps, for the tests: the uImage (+ data CRC), then find and open the rootfs after it (0, or < 0 with
 * the codes recorded) */
void si_uimage(struct si *s);
/* the same in two halves (slot_verify: the root file system is found and compared before the kernel's data is read): the
 * header alone (have_uimage, uimg, uimg.fits: what si_rootfs needs), then the data CRC (nothing when no header fits the slot,
 * or when it ran already) */
void si_uimage_header(struct si *s);
void si_uimage_crc(struct si *s);
struct si_fsops;
int si_rootfs(struct si *s, void **fs, const struct si_fsops **ops);
/* the omci-ng/1 document (envelope + section) into sb; the numbers the caller measured are passed in */
struct si_cost {
	s32 slot;                   /* -1 = not given */
	const char *dev;
	u32 cost_ms, cpu_ms;
	s32 rss_peak_kb;            /* -1 = unknown */
	s32 pid;
	u32 uptime_s, updated_s;
};
void si_render(const struct si *s, const struct si_cost *c, strbuf *sb);

/* ---- file systems: a small read-only VFS over one image (si_core.c resolves paths and symlinks) ---- */
#define SI_S_IFMT  0170000u
#define SI_S_IFDIR 0040000u
#define SI_S_IFREG 0100000u
#define SI_S_IFLNK 0120000u
typedef int (*si_dirent_cb)(void *ctx, const char *name, u32 nlen, u64 ino);
struct si_fsops {
	int (*root)(void *fs, u64 *ino);
	/* 0 found (*ino), -ENOENT absent, other < 0 = the image could not be read (an error code is recorded) */
	int (*lookup)(void *fs, u64 dir, const char *name, u32 nlen, u64 *ino);
	int (*stat)(void *fs, u64 ino, u32 *mode, u64 *size);
	/* stream the content (a symlink's target for a symlink) of [off, off+len) to sink; 0, 1 (sink stopped) or < 0 */
	int (*read)(void *fs, u64 ino, u64 off, u64 len, si_sink sink, void *sctx);
	int (*readdir)(void *fs, u64 dir, si_dirent_cb cb, void *ctx);
};
/* resolve an absolute path (symlinks followed, at most 8) and stream the file to sink: 0 / 1 as read, -ENOENT
 * absent (or not a regular file: -EISDIR), other < 0 = error */
int si_fs_cat(struct si *s, const struct si_fsops *ops, void *fs, const char *path, si_sink sink, void *sctx);
/* the same for [off, off+len) of the file (the tests read files in parts: every reader's skip path) */
int si_fs_cat_range(struct si *s, const struct si_fsops *ops, void *fs, const char *path, u64 off, u64 len, si_sink sink,
                    void *sctx);

/* squashfs 4.0 (si_sqfs.c) and EROFS (si_erofs.c): probe = magic at off; open = parse the superblock, fill
 * rootfs_* and return 0 (or < 0, codes recorded); the fs object lives in s->arena */
bool si_sqfs_probe(struct si *s, u64 off);
int si_sqfs_open(struct si *s, u64 off, void **fs, const struct si_fsops **ops);
bool si_erofs_probe(struct si *s, u64 off);
int si_erofs_open(struct si *s, u64 off, void **fs, const struct si_fsops **ops);

/* the package database parser (si_pkg.c): a sink; `opkg` selects the opkg status grammar, else apk's */
struct si_pkgparse {
	struct si *s;
	bool opkg;
	char line[256];
	u32 len;
	bool overlong;
	const char *name, *version;
	bool installed, has_status;
	bool full;
};
void si_pkg_begin(struct si_pkgparse *p, struct si *s, bool opkg);
int si_pkg_sink(void *ctx, const u8 *b, u32 n);
void si_pkg_end(struct si_pkgparse *p);

/* little-endian / big-endian loads */
static inline u16 si_le16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static inline u32 si_le32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static inline u64 si_le64(const u8 *p) { return (u64)si_le32(p) | ((u64)si_le32(p + 4) << 32); }

#endif
