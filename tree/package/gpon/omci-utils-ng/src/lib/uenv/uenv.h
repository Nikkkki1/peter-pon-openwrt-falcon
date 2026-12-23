/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_UENV_H
#define LIB_UENV_H

#include "base/base.h"

#define UENV_MAX_SIZE (128 * 1024)

enum uenv_scheme { UENV_FLAG_NONE, UENV_FLAG_BOOLEAN, UENV_FLAG_INCREMENTAL };
#define UENV_MTD_ABSENT 0
#define UENV_MTD_NORFLASH 3
#define UENV_MTD_NANDFLASH 4
#define UENV_MTD_DATAFLASH 6
#define UENV_MTD_UBIVOLUME 7

struct uenv_dev {
	char path[96];
	s64 offset;
	u32 envsize, erasesize, sectors;
	int mtd_type;          /* UENV_MTD_*; UENV_MTD_ABSENT for a regular file */
	bool is_chr;
	/* identity of the object check_dev examined (uenv_open): S_IFMT bits, st_dev/st_ino (file), st_rdev (device) */
	u32 id_fmt, id_dev, id_rdev;
	u64 id_ino;
};
struct uenv_cfg { struct uenv_dev dev[2]; u32 ndev; };

/* ---- codec (PURE) ---- */
/* fw_env.c get_config's grammar; -EINVAL when no line names a device or a line names an env size of 0 (difference 9) */
int uenv_parse_config(const char *text, u32 len, struct uenv_cfg *cfg);
/* data/datalen: the variable area (image + 4 or + 5). Returns the value or NULL. Iteration stops at the terminator
 * or at the first string that is not NUL-terminated within datalen (such an entry is never returned). */
const char *uenv_get(const u8 *data, u32 datalen, const char *name);
/* Iterate "name=value" entries: returns the next entry after `cur` (NULL = first), NULL at the end. */
const char *uenv_next(const u8 *data, u32 datalen, const char *cur);
/* fw_env_write semantics. *changed = whether the data area changed. -EROFS (serial#), -ENOSPC, -EINVAL,
 * -EBADMSG if the area has no double-NUL terminator strictly inside datalen ("environment not terminated"). */
int uenv_set(u8 *data, u32 datalen, const char *name, const char *value, bool *changed);
/* Selection per fw_env_open. img1 NULL = single env. Returns the current copy index (0/1) or -EBADMSG if no copy
 * has a good CRC. info (may be NULL) receives both CRC states and flags. */
/* data_differ is NOT computed by uenv_select (always false); uenv_open fills it only under UENV_SYNC_COPIES. */
struct uenv_info { bool crc_ok[2]; u8 flag[2]; bool data_differ; int current; };
int uenv_select(const u8 *img0, const u8 *img1, u32 envsize, enum uenv_scheme s, struct uenv_info *info);
/* This unit's U-Boot 2011.12 selection (redundant, 5-byte header): one good CRC -> that copy; both good -> copy 0 only
 * for flags (1,0), every other pair -> copy 1. -EBADMSG if neither is valid. */
int uenv_select_uboot(const u8 *img0, const u8 *img1, u32 envsize);
/* Stamp crc (and flag) into an image of envsize bytes. */
void uenv_seal(u8 *img, u32 envsize, bool redundant, u8 flag);
u32 uenv_crc_stored(const u8 *img);

/* ---- device layer (SYS) ---- */
#if defined(__mips__)
#define UENV_ALLOW_MTD_WRITE 0x1     /* without it a char-device env is read-only */
#define UENV_FORCE_BOOLEAN 0x2       /* treat two regular files as NOR: erase = 0xFF fill + obsolete byte (tests) */
#define UENV_SYNC_COPIES 0x4         /* fw_env's dirty rule: also write when the copies' data differ */
/* UENV_NO_LOCK — a STABLE contract, not a test hook: uenv_open does not take /var/lock/fw_printenv.lock. The
 * caller then MUST hold that lock itself — open(path, O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC, 0666) + flock(LOCK_EX), the
 * same file and lock fw_printenv/fw_setenv take — from before uenv_open until after uenv_close (every
 * read-modify-write included), with whatever wait bound it chooses (sfp_i2c's sfp_env.c does exactly this; the
 * built-in wait is a fixed 10 s). Only a scratch file no other process uses may be opened without the lock. */
#define UENV_NO_LOCK 0x8
struct uenv {
	struct uenv_cfg cfg;
	u8 *img[2];            /* caller buffers, envsize bytes each */
	u8 *work;              /* caller buffer for the image being written (envsize bytes) */
	u32 envsize;
	bool redundant;
	enum uenv_scheme scheme;
	struct uenv_info info;
	int current;
	u32 flags;
	bool overlap;          /* the two copies overlap on one object: readable, never written (difference 7) */
	/* the last uenv_setvars / uenv_setimage reached the media (the target copy's unlock / erase began). false after an error =
	 * it returned before anything on the media changed (.flags, overlapping copies, a char device without
	 * UENV_ALLOW_MTD_WRITE, a copy that cannot be opened for writing or is not the object uenv_open read, a value that does
	 * not fit): a refusal, nothing written. true after an error = a failed write (the media was touched; the return code and
	 * uenv's contract say which copy both readers use). */
	bool touched;
	bool resync;           /* the last uenv_setvars changed no value: it only made the copy not in use equal to the other again
	                        * (UENV_SYNC_COPIES). Tried once: the next start does it again */
	u32 tries;             /* how often the last write erased and wrote its copy (0: it wrote nothing) */
	u32 erase_ms;          /* its longest erase */
	int lockfd;
	const char *lockpath;
};
/* config_path NULL = /etc/fw_env.config; lockpath NULL = /var/lock/fw_printenv.lock. The three buffers must each
 * be >= the configured env size (<= UENV_MAX_SIZE). The lock is held until uenv_close. */
int uenv_open(struct uenv *e, const char *config_path, const char *lockpath, u8 *buf0, u8 *buf1,
			u8 *work, u32 bufsize, u32 flags);
const char *uenv_getvar(const struct uenv *e, const char *name);
/* Batch set (fw_setenv --script semantics: all edits applied in RAM, ONE flash write). values[i] NULL/"" deletes.
 * Returns 0 when nothing needed writing (*written false) or when the new image is committed (*written true: both
 * U-Boot and fw_env select it). Any error: *written false and both readers select the OLD copy (difference 3; the
 * one exception — the media could not be re-read — is documented there). Needs the `work` buffer (-EINVAL
 * without). -ESTALE: a copy's path no longer names the object uenv_open read (nothing written). -EINVAL
 * first of all when the two copies overlap (e->overlap, difference 7): nothing is opened for writing. */
int uenv_setvars(struct uenv *e, const char *const *names, const char *const *values, u32 n, bool *written);
/* write a WHOLE new variable area — data/dlen, the rest of the area zero-filled — through the
 * same protocol and with the same return contract as uenv_setvars (the non-current copy, CRC last, then the old copy obsoleted).
 * force = write even when the current copy already holds exactly this area (the rebuild rewrites each copy in turn, including a
 * copy it has just erased and tested); without it an unchanged area is not written (difference 1). -ENOSPC dlen too big,
 * -EBADMSG the area has no terminator (double NUL strictly inside), -ENOTSUP it has `.flags` (difference 4). */
int uenv_setimage(struct uenv *e, const u8 *data, u32 dlen, bool force, bool *written);
void uenv_close(struct uenv *e);
#endif

#endif
