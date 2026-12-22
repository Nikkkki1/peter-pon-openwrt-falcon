/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SV_H
#define SV_H

#include "base/base.h"
#include "str/str.h"
#include "si.h"

#define SV_VERSION        "1"
#define SV_MAX_DIRS       8192u
#define SV_MAX_ENTRIES    4096u                   /* entries of ONE directory */
#define SV_DIRPATH_POOL   (256u << 10)
#define SV_NAME_POOL      (256u << 10)
#define SV_FAIL_LIST      8u
#define SV_CACHE_CAP      (4u << 20)              /* one LZMA extent decoded whole (si.h si_mem.cache) */

/* ---- the walk ---- */
struct sv_walk {
	u32 dirs, files, links, others;
	u64 bytes;                         /* file bytes produced by the decoders */
	u32 failed;                        /* files / directories / links that could not be read whole */
	char fail_path[SV_FAIL_LIST][96];
	u32 nfail;
	bool truncated;                    /* a directory had more than SV_MAX_ENTRIES entries or the tree more than SV_MAX_DIRS
					      directories: not every file was read */
	bool done;                         /* the whole tree was walked (no timeout, nothing truncated) */
};
/* read every file of the root file system; never fails (errors are counted, codes recorded in s) */
void sv_walk_tree(struct si *s, const struct si_fsops *ops, void *fs, struct sv_walk *w);

/* ---- the EROFS superblock checksum ---- */
u32 sv_crc32c(u32 crc, const u8 *p, u32 n);   /* the raw CRC32C (no final xor), as the kernel's crc32c(~0, …) */
/* blk: the rootfs' first block (>= 1024 + 128 bytes; blksz bytes); -1 no checksum feature, 0 bad, 1 good */
int sv_erofs_sb_crc(const u8 *blk, u32 blksz);

/* ---- the ECC status of the slot, by region ---- */
enum { SV_R_KERNEL = 0, SV_R_ROOTFS, SV_R_REST, SV_R_N };
struct sv_ecc {
	bool supported, scanned, done;
	bool requested;                    /* the run asked for the scan (no --no-ecc) and the part has ECC: only then can the
	                                    * verdict wait for it */
	u64 slot_off, slot_size;
	u64 r_end[SV_R_N];                 /* absolute end of each region (kernel, rootfs, the rest of the slot) */
	u32 units[SV_R_N], eccdi[SV_R_N], eeccd[SV_R_N], eecc[SV_R_N], unreadable[SV_R_N];
	u32 first_event;                   /* the first EECCD/EECC unit's address, 0 none */
};
const char *sv_region_name(u32 r);
/* n status bytes (ECCSR[2:0], 0xFF = unreadable) of the units starting at absolute address abs */
void sv_ecc_feed(struct sv_ecc *e, u64 abs, const u8 *st, u32 n);

/* ---- the run, the verdict, the document ---- */
struct sv_run {
	s32 slot;                          /* 0 / 1, -1 unknown */
	s32 mtd;
	char dev[32];
	bool booted, committed_known, committed, valid_known, valid, retired;
	u64 slot_off, slot_size;
	struct si *s;                      /* slot_inspect's result (uImage, rootfs) */
	int sb_crc;                        /* -1 n/a, 0 bad, 1 good */
	struct sv_walk w;
	bool walked;
	struct sv_ecc ecc;
	char part[32];
	bool part_ecc;
	/* --compare */
	const char *cmp_file;
	bool cmp_done, cmp_equal, cmp_file_bad;
	u64 cmp_bytes, cmp_first_diff;     /* the first differing offset (cmp_equal false) */
	u64 overlay_off;                   /* the first byte after the root file system, 64 KiB aligned (0 unknown) */
	const char *overlay_kind;          /* "jffs2" "erased" "other" NULL */
	u32 cost_ms;
};
const char *sv_verdict(const struct sv_run *r);   /* intact | intact_corrected | damaged | empty | unknown | incomplete */
int sv_exit_code(const struct sv_run *r);         /* 0 intact (or corrected) · 1 damaged / empty / unknown · 2 incomplete */
void sv_render(strbuf *sb, const struct sv_run *r);
void sv_render_text(strbuf *sb, const struct sv_run *r);

#endif
