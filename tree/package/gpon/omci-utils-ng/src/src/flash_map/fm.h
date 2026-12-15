/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FM_H
#define FM_H

#include "base/base.h"
#include "str/str.h"
#include "mtd/mtd.h"
#include "omng_flash_refuse.h"

#define FM_VERSION            "1"
#define FM_FLASH_SIZE         0x01000000u
#define FM_BLOCK              0x00010000u          /* the erase block */
#define FM_UBOOT_SIZE         0x00040000u          /* mtd "uboot" [0, 0x40000) */
#define FM_ENV_OFF            0x00040000u          /* mtd "uboot_env" [0x40000, 0xC0000) */
#define FM_ENV_SIZE           0x00080000u
#define FM_SLOT0_OFF          0x000C0000u
#define FM_FACTORY_B          0x00800000u          /* image1 at 8 MiB: 7424k + 8192k */
#define FM_SINGLE_KIB         15616u               /* 16384 - 256 - 512 */
#define FM_ADDR_BASE          0xB0000000u          /* imageN_addr = the flash's KSEG1 window + offset (DATA: image0_addr 0xB00C0000) */
#define FM_OVERLAY_MIN_BLOCKS 5u
#define FM_STASH_BLOCKS       4u                   /* the shrink's settings stash: at most 4 erase blocks */
#define FM_STASH_HDR          32u                  /* each stash block's own header */
#define FM_STASH_CHUNK        (FM_BLOCK - FM_STASH_HDR)
#define FM_ARCHIVE_MAX        (FM_STASH_BLOCKS * FM_STASH_CHUNK)   /* the settings archive's largest size (262016 bytes) */
#define FM_MTD_MAX            32u
#define FM_STATUS_PATH        "/var/run/omci-ng/flash_map.json"
#define FM_LOCK_PATH          "/var/lock/omng_flash_map.lock"
#define FM_FT_LOCK_PATH       "/var/lock/omng_flash_test.lock"           /* flash_test's (ft.h FT_LOCK_PATH) */
#define FM_WORK_DIR           "/tmp/omci-ng/flash_map"                   /* the settings archive while a job runs */
#define FM_LAYOUT_FILE        "/.pp_layout/settings.tgz"                 /* the shrink's archive in the overlay (until preinit) */
#define FM_MARKER             "pp_layout"                                /* the shrink's env marker */
#define FM_RESET_MARKER       "pp_reset"                                 /* unit_env's (ue.h UE_RESET_MARKER) */
#define FM_EOF_MAGIC          0xdeadc0deu                                /* fstools' / mtd's JFFS2 end marker */
#define FM_STASH_MAGIC        0x50504c53u                                /* "PPLS" */

/* ============================================================================================== the env layout */
enum { FM_L_UNSUPPORTED = 0, FM_L_TWO, FM_L_SINGLE };
struct fm_layout {
	u8 kind;
	u32 b;                                     /* image1's flash offset (two); FM_FLASH_SIZE (single) */
	u32 mks;                                   /* max_kernel_size (bytes) */
	const char *why;                           /* FM_L_UNSUPPORTED: the first variable not in the known form (a fixed code) */
};
typedef const char *(*fm_get_fn)(const void *ctx, const char *name);
/* env -> the layout; kind FM_L_UNSUPPORTED with why = "<variable>" naming the first one not in its form */
void fm_layout_parse(fm_get_fn get, const void *ctx, struct fm_layout *l);
static inline u32 fm_slot_off(const struct fm_layout *l, int s) { return s ? l->b : FM_SLOT0_OFF; }
static inline u32 fm_slot_size(const struct fm_layout *l, int s) { return s ? FM_FLASH_SIZE - l->b : l->b - FM_SLOT0_OFF; }
static inline const char *fm_kind_name(u8 k) { return k == FM_L_TWO ? "two" : k == FM_L_SINGLE ? "single" : "unsupported"; }

/* the variables a target layout needs: the names whose value changes from `cur` (get/ctx), into names/values (cap >= 8;
 * strings in buf). single = the single-slot layout; else image1 at b. Returns the count, -1 when buf is too small. The
 * single conversion also writes image1_is_valid = image0's value and committed_image = 0 (the caller adds them: they are
 * slot state, not layout). */
#define FM_LAYOUT_VARS 4                          /* addmtdparts0, addmtdparts1, kernel1_offs, image1_addr */
int fm_layout_compose(fm_get_fn get, const void *ctx, bool single, u32 b, const char **names, const char **values, char *buf,
		      u32 cap);
/* the addmtdpartsN text of a layout into out */
int fm_mtdparts_text(bool single, u32 b, int slot, char *out, u32 cap);

/* ============================================================================================== the facts */
struct fm_facts {
	bool mtd_read;
	u32 nm;
	struct mtd_row m[FM_MTD_MAX];
	bool cmdline_read;
	char mtdparts[256];                        /* the command line's mtdparts= value ("" absent) */
	bool root_flash;                           /* /proc/mounts: /dev/root on /rom */
	bool env_read;
	char env_why[160];
	struct fm_layout lay;
	s32 committed, valid[2];
	bool marker, reset_marker;                 /* pp_layout / pp_reset present */
	char marker_v[96];
	bool flash_bad[2];                         /* flash_bad names the slot (retired) */
	/* from the program */
	bool ft_busy, job_busy;                    /* flash_test / another job holds its lock */
	s32 running;                               /* the slot running (-1 unknown / RAM) */
	s64 rootfs_data_off;                       /* absolute offset of rootfs_data (-1 none) */
	u32 span;                                  /* L: rootfs_data_off - the running slot's offset (0 unknown) */
};
bool fm_rows_set(struct fm_facts *f, int total);
/* ONE FIRMWARE SLOT (omng_flash_refuse.h omng_fr_one_slot, from the kernel's table): a module whose flash has one "linux" and no
 * image0 / image1, other than this tool's single-slot layout — e.g. a Zyxel PMG3000-D20B (8 MiB). Nothing of the env layout above
 * applies: every job refuses OMNG_FR_ONE_SLOT alone, the map and the backup are the kernel's own partitions (fm_top_rows). */
bool fm_one_slot(const struct fm_facts *f);
/* the kernel's top-level partitions (none inside a larger one: mtdsplit's kernel / rootfs / rootfs_data are not), by offset:
 * their positions in f->m into idx (cap of them); returns the count */
u32 fm_top_rows(const struct fm_facts *f, u32 *idx, u32 cap);
/* the end of the flash as the kernel's table has it (the last partition's end); 0 when no offset is known */
u32 fm_flash_end(const struct fm_facts *f);
/* the running slot from three sources (the command line's linux offset, the linux partition's sysfs offset and size, the names /
 * the single layout) checked against the env layout: 0 / 1, or -1 when they disagree or one is missing. The single layout runs 0. */
s32 fm_running(const struct fm_facts *f);

/* ============================================================================================== the decisions */
/* the refusals are the flash tools' ONE table (src/common/omng_flash_refuse.h: OMNG_FR_* bits, codes, texts, the start-setting and
 * running-valid rules) */
u32 fm_refusals_common(const struct fm_facts *f);         /* the rules every writing job shares */
u32 fm_refusals_layout(const struct fm_facts *f);         /* ... and a layout change's own: image0 running and set to start */
#define FM_RESTORE_FACTOR 2u
u32 fm_jffs2_resv_blocks(u32 blocks);
u32 fm_overlay_need(u32 alen, u32 blocks);
static inline bool fm_overlay_fits(u32 alen, u32 bytes) { return bytes / FM_BLOCK >= fm_overlay_need(alen, bytes / FM_BLOCK); }
/* copy: target = 1 - running. alen = the settings archive's length (0 = without settings; a plan, before the archive exists: 1) */
u32 fm_copy_decide(const struct fm_facts *f, u32 alen, s32 *target);
/* layout: single, or two with image1 at b. *op = the operation (FM_OP_*) */
enum { FM_OP_NONE = 0, FM_OP_GROW, FM_OP_SHRINK, FM_OP_SINGLE };
static inline const char *fm_op_name(u8 o)
{
	return o == FM_OP_GROW ? "grow" : o == FM_OP_SHRINK ? "shrink" : o == FM_OP_SINGLE ? "single" : "none";
}
/* alen: the settings archive a shrink carries (fm_overlay_need; a plan, before the archive exists: 1); grow / single keep the
 * overlay in place and ignore it */
u32 fm_layout_decide(const struct fm_facts *f, bool single, u32 b, u32 alen, u8 *op);
/* the boundary range the fit allows (two slots): [*lo, *hi] in bytes, 0/0 when nothing fits or the span is unknown */
void fm_boundary_range(u32 span, u32 *lo, u32 *hi);

/* ============================================================================================== the JFFS2 settings image */
/* What OpenWrt's `mtd -j <file> write …` puts at the first JFFS2_EOF block of an image (package/system/mtd/src/jffs2.c
 * mtd_replace_jffs2 with target_ino 1): a cleanmarker, the dirent "sysupgrade.tgz" in /, its data in inode nodes of at most
 * 4096 bytes (JFFS2_COMPR_NONE), each block padded with 0xFF, then ONE block opening with the 0xdeadc0de end marker — big-endian
 * as the unit writes it. Byte for byte mtd's output. */
struct fm_file { const u8 *data; u32 len; u32 mode, mtime, ctime, atime; };
/* the image's length in bytes (a multiple of FM_BLOCK, the EOF block included) */
u32 fm_jffs2_len(u32 file_len);
/* the image of f into out (cap >= fm_jffs2_len); returns its length, 0 when cap is too small */
u32 fm_jffs2_build(const struct fm_file *f, u8 *out, u32 cap);
u32 fm_jffs2_crc(u32 crc, const void *p, u32 n);         /* JFFS2's crc32 (no pre/post inversion) */

/* ============================================================================================== the settings stash (a shrink) */
/* The archive is cut into FM_STASH_CHUNK pieces, ONE per erase block, each block self-describing so the blocks may lie anywhere
 * in [b, end of flash) — the region the new image0 never covers: FM_STASH_HDR bytes "PPLS" · version 2 · this block's index ·
 * the block count · the archive length · its CRC-32 (zlib) · the boundary · the header's CRC-32; then the piece. preinit puts them
 * in blocks that cost the old layout nothing (fm_block_clean in the old overlay, or the old image1, which is not bootable). */
struct fm_stash_hdr { u32 idx, count, len, crc, b; };
static inline u32 fm_stash_count(u32 len) { return (len + FM_STASH_CHUNK - 1) / FM_STASH_CHUNK; }
void fm_stash_header(u8 hdr[FM_STASH_HDR], const struct fm_stash_hdr *h);
/* a header -> 0 and *h, or -1 (not a stash block: magic, version, CRC, length, count, index, boundary) */
int fm_stash_parse(const u8 *hdr, struct fm_stash_hdr *h);
/* is this erase block clean for a stash in a JFFS2 area: all 0xFF, or only a JFFS2 cleanmarker followed by 0xFF */
bool fm_block_clean(const u8 *blk, u32 n);

/* the marker: "shrink:<b hex>:<phase>:<len>:<crc hex>" */
int fm_marker_compose(u32 b, u32 phase, u32 len, u32 crc, char *out, u32 cap);
int fm_marker_parse(const char *v, u32 *b, u32 *phase, u32 *len, u32 *crc);

/* ============================================================================================== the backup archive */
/* one ustar header for a regular file `name` of `size` bytes (mode 0644, uid/gid 0, mtime) */
void fm_tar_header(u8 out[512], const char *name, u64 size, u32 mtime);

#endif
