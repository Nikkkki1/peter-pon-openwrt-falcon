/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FM_H
#define FM_H

#include "base/base.h"
#include "str/str.h"
#include "mtd/mtd.h"
#include "omng_flash_refuse.h"
#include "omng_jffs2.h"
#include "omng_bootjob.h"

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
#define FM_MARKER             OMNG_BOOTJOB_LAYOUT                                /* the shrink's env marker */
#define FM_RESET_MARKER       OMNG_BOOTJOB_RESET                                 /* unit_env's (ue.h UE_RESET_MARKER) */
#define FM_START_MARKER       "pp_start"                                 /* the slot whose firmware is whole and whose settings are being
									  * written (start --settings today), beside its valid flag 0 */
#define FM_START_REQ          FM_WORK_DIR "/start"                       /* a restart into the other slot is under way: RAM, so that
									  * no power cut or other restart carries it out */
#define FM_START_NOTE         "/etc/flash_start.last"                    /* why the last one did not happen (in no backup) */
#define FM_SPEED_PATH         "/etc/omci-ng/flash_speed"                 /* what the last whole write of a slot took */
#define FM_TRIAL_PATH         "/etc/omci-ng/agent/open.json"             /* an open settings trial (the agent API's journal) */
#define FM_FINISH_REDO_MS     15000u               /* finish: a new settings archive must be ready this long after the restart was asked: the
						    * reset is forced 20 s after the shutdown began (omng_reboot.h) */
#define FM_FINISH_STALE_MS    60000u               /* finish: a request older than this belongs to a restart that never came */
#define FM_EOF_MAGIC          0xdeadc0deu                                /* fstools' / mtd's JFFS2 end marker */
#define FM_STASH_MAGIC        0x50504c53u                                /* "PPLS" */

/* ============================================================================================== the env layout */
enum { FM_L_UNSUPPORTED = 0, FM_L_TWO, FM_L_SINGLE };
struct fm_layout {
	u8 kind;
	u32 b;                                     /* image1's flash offset (two); FM_FLASH_SIZE (single) */
	u32 mks;                                   /* max_kernel_size (bytes) */
	u8 direct;                                 /* bootcmd starts one slot directly (omng_boot_direct): that slot + 1; 0 select_image chooses */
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
	bool env_one_left;                         /* two copies, only one good (omng_envdoc.h) */
	char env_why[160];
	struct fm_layout lay;
	s32 committed, valid[2];
	bool marker, reset_marker;                 /* pp_layout / pp_reset present */
	s32 start_marker;                          /* pp_start's slot, -1 none */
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
omng_fr fm_refusals_common(const struct fm_facts *f);         /* the rules every writing job shares */
omng_fr fm_refusals_layout(const struct fm_facts *f);         /* ... and a layout change's own: image0 running and set to start */
#define FM_RESTORE_FACTOR 2u
u32 fm_jffs2_resv_blocks(u32 blocks);
u32 fm_overlay_need(u32 alen, u32 blocks);
static inline bool fm_overlay_fits(u32 alen, u32 bytes) { return bytes / FM_BLOCK >= fm_overlay_need(alen, bytes / FM_BLOCK); }
/* copy: target = 1 - running. alen = the settings archive's length (0 = without settings; a plan, before the archive exists: 1) */
omng_fr fm_copy_decide(const struct fm_facts *f, u32 alen, s32 *target);
/* the same for a firmware of `span` bytes (whole erase blocks) from anywhere */
omng_fr fm_write_decide(const struct fm_facts *f, u32 span, u32 alen, s32 *target);
/* start: target = 1 - running, by the facts alone; what the slot holds is the program's to look at (OMNG_FR_TARGET_BAD).
 * today: the settings are written anew, so a slot whose settings a cut left unfinished (pp_start) may be started too */
omng_fr fm_start_decide(const struct fm_facts *f, bool today, s32 *target);
/* what a uImage name says: "Peter-Pon r<digits> …" -> true and the revision "r<digits>" */
bool fm_name_ours(const char *name, char *rev, u32 cap);
static inline u32 fm_blocks_up(u32 n) { return (n + FM_BLOCK - 1) & ~(FM_BLOCK - 1); }

/* what writing takes: ms per erased block, per written block (with its reading back and the final comparison), per settings archive.
 * known: 'm' measured here on this flash part · 'p' measured on another module with the same part · 0 not known */
struct fm_speed { u32 erase_ms, prog_ms, arch_ms; char known; };
void fm_speed_part(const char *part, struct fm_speed *s);
int fm_speed_parse(const char *text, const char *part, struct fm_speed *s);
/* the job's estimate in seconds: a slot of `blocks` erased, `span` blocks written, the settings archive made twice */
u32 fm_speed_s(const struct fm_speed *s, u32 blocks, u32 span, bool settings);

/* ---- an image file's end: OpenWrt's fwtool trailers. tail = the file's last n bytes (at least FM_TRAILER). Peels them from the end:
 * *body = the firmware's length without them, *crc_end = the bytes the LAST trailer's checksum covers, *crc = that checksum,
 * meta/mlen = the metadata text inside tail. 0, or -1 when there is no metadata trailer (a file cut short, or not such an image) */
#define FM_TRAILER 16u
int fm_trailers(const u8 *tail, u32 n, u32 file_len, u32 *body, u32 *crc_end, u32 *crc, const char **meta, u32 *mlen);
/* the metadata against this module: 0 fits · 1 not for this device · 2 another major settings version · 3 another minor one (without
 * the settings only) · 4 unreadable */
int fm_meta_judge(const char *meta, u32 mlen, const char *device, const char *compat);
/* max_kernel_size for a kernel of `kernel` bytes: true and the value to write (kernel + 10 %, in 64 KiB steps, in the notation
 * the env uses) when U-Boot would read less than the kernel; false when `now` covers it (it is never lowered here) */
bool fm_mks_raise(const char *now, u32 kernel, char *out, u32 cap);
/* layout: single, or two with image1 at b. *op = the operation (FM_OP_*) */
enum { FM_OP_NONE = 0, FM_OP_GROW, FM_OP_SHRINK, FM_OP_SINGLE };
static inline const char *fm_op_name(u8 o)
{
	return o == FM_OP_GROW ? "grow" : o == FM_OP_SHRINK ? "shrink" : o == FM_OP_SINGLE ? "single" : "none";
}
/* alen: the settings archive a shrink carries (fm_overlay_need; a plan, before the archive exists: 1); grow / single keep the
 * overlay in place and ignore it */
omng_fr fm_layout_decide(const struct fm_facts *f, bool single, u32 b, u32 alen, u8 *op);
/* the boundary range the fit allows (two slots): [*lo, *hi] in bytes, 0/0 when nothing fits or the span is unknown */
void fm_boundary_range(u32 span, u32 *lo, u32 *hi);

/* ============================================================================================== the JFFS2 settings image */
/* What OpenWrt's `mtd -j <file> write …` puts at the first JFFS2_EOF block of an image (package/system/mtd/src/jffs2.c
 * mtd_replace_jffs2 with target_ino 1), but for its last block: a cleanmarker, the dirent "sysupgrade.tgz" in /, its data in
 * inode nodes of at most 4096 bytes (JFFS2_COMPR_NONE), each block padded with 0xFF — big-endian as the unit writes it.
 * THE REST OF THE AREA is clean blocks (fm_clean_block), as JFFS2 leaves a block it has erased. mtd does the same
 * in a partition it has just erased; else it ends with a block that opens with 0xdeadc0de, for it does not know what the blocks
 * behind hold, and the first mount erases them all, over a second in the middle of that start. Here every one of them was erased
 * and read back blank by the job that writes this. */
struct fm_file { const u8 *data; u32 len; u32 mode, mtime, ctime, atime; };
/* the image's length in bytes (a multiple of FM_BLOCK) */
u32 fm_jffs2_len(u32 file_len);
/* the image of f into out (cap >= fm_jffs2_len); returns its length, 0 when cap is too small */
u32 fm_jffs2_build(const struct fm_file *f, u8 *out, u32 cap);
u32 fm_jffs2_crc(u32 crc, const void *p, u32 n);         /* JFFS2's crc32 (no pre/post inversion) */
/* an empty erase block of a JFFS2: its cleanmarker (FM_CLEAN_LEN bytes), then 0xFF */
#define FM_CLEAN_LEN OMNG_JFFS2_CLEAN_LEN
void fm_clean_block(u8 blk[FM_BLOCK]);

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
