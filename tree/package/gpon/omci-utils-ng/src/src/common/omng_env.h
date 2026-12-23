/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_ENV_H
#define OMNG_ENV_H

#include "base/base.h"
#include "omng_paths.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include "omng_paths.h"
#include "omng_envsafe.h"
#include "mtd/mtd.h"
#include "parse/parse.h"

/* exe == want exactly; with accept_deleted also "want (deleted)" (*deleted then true). PURE. */
static inline bool omng_exe_is(const char *exe, const char *want, bool accept_deleted, bool *deleted)
{
	static const char del[] = " (deleted)";
	u32 i = 0;
	*deleted = false;
	while (want[i] && exe[i] == want[i]) i++;
	if (want[i]) return false;
	if (!exe[i]) return true;
	if (!accept_deleted) return false;
	for (u32 k = 0; del[k]; k++) if (exe[i + k] != del[k]) return false;
	if (exe[i + sizeof del - 1]) return false;
	*deleted = true;
	return true;
}

#if defined(__mips__)
#include "uenv/uenv.h"

/* the guard's verdict for ONE env device (the caller words the refusal) */
enum omng_mtd_verdict { OMNG_MTD_OK, OMNG_MTD_SWITCH, OMNG_MTD_EXE, OMNG_MTD_NOTMTD, OMNG_MTD_NAME };
/* path / is_chr: the device as uenv examined it (or as a child's open would see it); write_switch: the program's
 * compile-time MTD switch; accept_deleted: see (b); *deleted (may be NULL): the exe matched as "(deleted)". */
int omng_mtd_guard_dev(const char *path, bool is_chr, bool write_switch, bool accept_deleted, bool *deleted);
int omng_mtd_guard_named(const char *path, bool is_chr, bool write_switch, bool accept_deleted, bool *deleted, const char *want);

struct omng_uenv {
	struct uenv e;     /* the env, valid after a successful omng_uenv_open until omng_uenv_release */
	u8 *mem;              /* the mapped images: copy 0, copy 1 [, the work image of a writer] */
	u32 len;
	int lockfd;           /* the lock taken HERE (lock_ms != OMNG_UENV_RT_LOCK) while own_lock */
	bool own_lock;
	bool locked;          /* opened and not yet unlocked (the lock is held) */
};
#define OMNG_UENV_RT_LOCK 0xffffffffu   /* lock_ms: uenv takes the lock itself (its fixed 10-s bound) */
#define OMNG_UENV_LOCK_NOTICE_MS 1000u
/* Open the env: cfg / lock NULL = /etc/fw_env.config, /var/lock/fw_printenv.lock; uenv_flags = UENV_*; writer = also
 * map the work image (uenv_setvars needs it). A mapping x already holds is reused (same address); otherwise one is
 * made. Returns 0 (the lock is held) or -errno with nothing locked (the mapping is kept until omng_uenv_release).
 * `tag` (may be NULL) names the program in the "waiting for the lock" notice of a lock taken here (OMNG_UENV_LOCK_NOTICE_MS). */
int omng_uenv_open(struct omng_uenv *x, const char *cfg, const char *lock, u32 uenv_flags, bool writer, u32 lock_ms,
		  const char *tag);
/* uenv_close + the lock released; the images stay readable (a snapshot) until omng_uenv_release */
void omng_uenv_unlock(struct omng_uenv *x);
/* unlock if needed, unmap; x is then closed (omng_uenv_open may reuse it). Safe on a closed or zeroed x. */
void omng_uenv_release(struct omng_uenv *x);
static inline bool omng_uenv_mapped(const struct omng_uenv *x) { return x->mem != NULL; }

int omng_uenv_safety(const struct omng_uenv *x, char *why, u32 cap);
/* uenv_setvars behind the verdict: a batch that changes nothing returns 0 unwritten as before (no refusal, no log, so an
 *    every-boot no-op stays silent); one that would write is refused with -EPROTO, nothing written, why filled, when the
 *    verdict is not OK. Every omci-utils-ng writer calls this instead of uenv_setvars — config_onu, sfp_i2c, the monitor and
 *    ocal through omng_uenv_write below; unit_env, flash_map and flash_test directly. */
int omng_uenv_setvars(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n, bool *written,
		      char *why, u32 cap);
int omng_uenv_setimage(struct omng_uenv *x, const u8 *data, u32 dlen, bool force, bool *written, char *why, u32 cap);
/* 4. AFTER A WRITE: when omng_uenv_setvars has written a new image (*written true), it calls this hook with x
 * still open and locked and x->e's current copy = the image just written. NULL (the default) = nothing. /usr/sbin/omng
 * installs omng_unitsnap_after_write (src/common/omng_unitsnap.h: the unit snapshot's write-through) for every applet, so
 * every env writer of the program keeps /etc/omci-ng/unit_env.snapshot current; a standalone test build has no hook unless
 * it installs one. The hook must not reopen the env (the lock is held) and cannot fail the write. */
extern void (*omng_env_written_hook)(struct omng_uenv *x);
/* 5. PREINIT: the env config to open before the overlay holds /etc/fw_env.config — NULL (it exists) or tmpcfg, written
 * on the mtd /proc/mtd names "uboot_env" with the copies its SIZE holds (omng_envsafe_copies: the pair, or one copy), or
 * removed when there is none (omng_env.c; unit_env's reset and flash_map's preinit). */
const char *omng_uenv_preinit_cfg(const char *tmpcfg);
#define OMNG_ENV_UNSAFE_FLAG "/var/run/omci-ng/uboot_env_unsafe"
/* 8. A WRITE THAT FAILED IS REMEMBERED UNTIL THE NEXT START. lib/uenv has then erased and written the copy three times; every later
 *    writer of the same start would do the same to the same block (the copy in use never changes when a write fails), one after
 *    the other. So omng_uenv_setvars and omng_uenv_setimage note a failure in OMNG_ENV_FAILED_PATH (tmpfs) — one line "error
 *    <code> copy <0|1> uptime_s <n>" — and a write that succeeds removes it; while it is there omng_uenv_write refuses
 *    (UNSAFE, -EIO, why) before anything is erased. A resync that failed (uenv.h `resync`: one try, no value changed) is not
 *    noted: a writer with something to store still has its three tries. The owner's own action has the flash tried again: config_onu's verbs that
 *    carry one out (and its calibration import) and the EEPROM page's reload call omng_env_failed_forget first, and the programs whose whole purpose is such a
 *    write (unit_env, flash_map) do not go through omng_uenv_write. */
#define OMNG_ENV_FAILED_PATH "/var/run/omci-ng/uboot_env_failed"
void omng_env_failed_forget(void);
/* 9. AFTER EVERY WRITE THAT REACHED THE FLASH, failed or not: this hook, x still open and locked (x->e's resync / tries / erase_ms
 *    are that write's); and once at each start from the boot-time check (4.), which only read: x->e.touched false, or x NULL when
 *    the environment cannot be read (r = why). NULL (the default) = nothing; /usr/sbin/omng installs omng_envdoc_note (omng_envdoc.h: the status document
 *    and the log line). It must not reopen the env. */
extern void (*omng_env_doc_hook)(const struct omng_uenv *x, int r, bool written);
int omng_env_boot_check(const char *flag, const char *tag);

#define OMNG_UENV_WR_MAX 32u               /* config_onu's largest batch is the U-Boot page's (CU_MAXCH 20) */
enum omng_uenv_wr_step { OMNG_UENV_WR_OK, OMNG_UENV_WR_GUARD, OMNG_UENV_WR_FIT, OMNG_UENV_WR_TRIPWIRE, OMNG_UENV_WR_MTD,
			 OMNG_UENV_WR_UNSAFE, OMNG_UENV_WR_WRITE, OMNG_UENV_WR_REFUSED };
/* THE classification of a write's result — every caller counts from it: OK = written, or nothing to write; REFUSED =
 * nothing was written and the media was not touched (every step but WRITE); FAILED = the media may have been touched (WRITE:
 * an erase may have happened — the one kind a "write failures" counter counts) */
enum omng_uenv_wr_outcome { OMNG_UENV_OUT_OK, OMNG_UENV_OUT_REFUSED, OMNG_UENV_OUT_FAILED };
static inline int omng_uenv_wr_outcome_of(int step)
{
	return step == OMNG_UENV_WR_OK ? OMNG_UENV_OUT_OK : step == OMNG_UENV_WR_WRITE ? OMNG_UENV_OUT_FAILED
	       : OMNG_UENV_OUT_REFUSED;
}
static inline bool omng_env_is_mac(const char *v)
{
	u8 m[6];
	return v && parse_mac(v, m) == 0;
}
typedef bool (*omng_uenv_same_fn)(u32 i, const char *stored, void *ctx, const char **value);
struct omng_uenv_wr {
	/* in */
	bool mtd_switch;                    /* the program's compile-time MTD switch (1. (a)) */
	bool accept_deleted;                /* 1. (b): a long-running daemon (sfp_i2c, the monitor, ocal) accepts "(deleted)" */
	bool pw_clear;                      /* the guard's one exception armed (config_onu's PLOAM password clear only) */
	u32 keep_mac;                       /* bit i: names[i] only where its stored value is not a MAC (above) */
	omng_uenv_same_fn same;             /* NULL = every key is in the batch */
	void *ctx;
	/* out */
	int step;                           /* enum omng_uenv_wr_step */
	bool written;
	u32 kept;                           /* the keep_mac bits whose stored MAC was kept (out of the batch) */
	u32 nb, at;                         /* the batch's size; GUARD: the refused key's place in it */
	u32 idx[OMNG_UENV_WR_MAX];          /* the batch: indices into the caller's names[] */
	const char *val[OMNG_UENV_WR_MAX];  /* the value written for each */
	bool chg[OMNG_UENV_WR_MAX];         /* it differs from the stored value (filled up to GUARD's refusal) */
	char var[128];                      /* TRIPWIRE: the variable that would change */
	int mtd_verdict;                    /* MTD: enum omng_mtd_verdict */
	const char *mtd_path;               /* MTD: the copy refused (x's config) */
	bool exe_deleted;
	char why[160];                      /* UNSAFE */
};
int omng_uenv_write(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n, struct omng_uenv_wr *w);
static inline int omng_uenv_wr_outcome(const struct omng_uenv_wr *w) { return omng_uenv_wr_outcome_of(w->step); }

int omng_env_child_guard(bool write_switch, bool accept_deleted, char *path, u32 cap);
#endif

#endif
