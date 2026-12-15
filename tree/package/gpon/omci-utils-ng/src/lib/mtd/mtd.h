/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_MTD_H
#define LIB_MTD_H

#include "base/base.h"
#include <stddef.h>

struct mtd_row {
	u32 idx;                 /* N of mtdN */
	u32 size, erasesize;
	s64 offset;              /* absolute flash offset: NOT in /proc/mtd — -1 here; the caller fills it from sysfs */
	char name[32];
};
/* The valid rows of `len` bytes of /proc/mtd text, in order, the first `cap` stored in r[]. Returns how many valid rows the
 * text HAS (it may exceed cap: like snprintf, a caller whose decision needs the whole table compares). */
u32 mtd_rows(const char *text, size_t len, struct mtd_row *r, u32 cap);
/* The position in r[] of the ONE row named `name`; -1 when none is, -2 when two or more are (ambiguous). */
int mtd_row_find(const struct mtd_row *r, u32 n, const char *name);
/* The name /proc/mtd gives mtd<idx>, from `len` bytes of its text: true and name filled (cap >= 32) when exactly one valid row
 * has that index (the MTD write guard's question: is THIS device "uboot_env"?). */
bool mtd_name_of(const char *text, size_t len, u32 idx, char *name, size_t cap);
/* U-Boot's dual-image naming: "linux" and exactly one of "image0" / "image1", each on ONE row -> the slot NOT named (image1
 * present: 0 booted), else -1. */
int mtd_slot_by_names(const struct mtd_row *r, u32 n);

/* The value of the LAST mtdparts= word of a command line (words end at ' ', '\t', '\n' or NUL; the kernel's own parse keeps the
 * last one too): its start, *vlen its length (0 for a bare "mtdparts="); NULL when no word starts so. */
const char *mtdparts_value(const char *cmdline, size_t len, size_t *vlen);

struct mtdparts_part {
	u64 offset;              /* absolute: the @offset given, else the end of the partition before */
	u64 size;                /* 0 for '-' (rest) */
	bool rest, ro;
	char name[32];           /* "" when the partition has no (name) */
};
/* One device's partitions from an mtdparts value ("<mtd-id>:<partdef>[,<partdef>…][;<mtd-id>:…]"), partdef
 * "<size>[@<offset>][(<name>)][ro][lk][slc]", size / offset decimal or 0x hex with an optional k/m/g, size '-' = the rest (the
 * device's LAST partition, as cmdlinepart requires). The device: the one whose id is "sflash" (the SPI flash's name on these
 * boards: our DTS's linux,mtd-name and U-Boot's), else the ONLY device. Returns the count, or -1 when the value does not parse,
 * names no such device, or has more than cap partitions. */
int mtdparts_parse(const char *val, size_t len, struct mtdparts_part *p, u32 cap);
/* The position in p[] of the ONE partition named `name`; -1 none, -2 two or more. */
int mtdparts_find(const struct mtdparts_part *p, int n, const char *name);

/* The MTD ioctl ABI on o32 (the kernel's <mtd/mtd-abi.h>, spelled out so every program — and a host build that names the
 * numbers — uses ONE copy). */
struct mtdio_info { u8 type; u8 pad[3]; u32 flags, size, erasesize, writesize, oobsize; u64 padding; };
struct mtdio_erase { u32 start, length; };
#define MTDIO_NORFLASH    3u
#define MTDIO_DATAFLASH   6u
#define MTDIO_NANDFLASH   4u
#define MTDIO_UBIVOLUME   7u
#define MTDIO_GETINFO     MIPS_IOR('M', 1, 32)
#define MTDIO_ERASE       MIPS_IOW('M', 2, 8)
#define MTDIO_LOCK        MIPS_IOW('M', 5, 8)
#define MTDIO_UNLOCK      MIPS_IOW('M', 6, 8)
#define MTDIO_ISLOCKED    MIPS_IOR('M', 23, 8)

#if defined(__mips__)
/* <root>/proc/mtd into buf (bufcap bytes), its rows into r[] (the first cap), each stored row's offset from
 * <root>/sys/class/mtd/mtd<idx>/offset (decimal, Linux mtdpart.c; -1 when unreadable). root "" on the unit, "." in a sandbox.
 * Returns the number of rows the text has (as mtd_rows), or -errno when /proc/mtd cannot be read. */
int mtd_rows_load(const char *root, struct mtd_row *r, u32 cap, char *buf, size_t bufcap);

/* Erase [start, start+len) of an MTD character device. What a LOCKED block gets is the CALLER's rule, named at each call:
 *   unlock = true  — MEMISLOCKED, MEMUNLOCK when it says locked, then MEMERASE; the span is left unlocked: unit_env, whose
 *                    erased partition (rootfs_data, the free slot, the env test's area) is written next by another program
 *                    (the overlay's JFFS2, a flash, the test);
 *   unlock = false — MEMERASE alone: flash_test, which refuses a slot any block of which is locked when it opens the device
 *                    (FT_R_LOCKED) and never unlocks.
 * (The env writer, lib/uenv, keeps its own third rule inside its write protocol: unlock, write, re-lock — it leaves the env's
 * lock state as it found it.) 0 or -errno. */
int mtd_erase(int fd, u32 start, u32 len, bool unlock);
#endif

#endif
