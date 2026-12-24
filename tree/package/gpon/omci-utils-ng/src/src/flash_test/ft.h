/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FT_H
#define FT_H

#include "base/base.h"
#include "str/str.h"
#include "mtd/mtd.h"
#include "omng_flash_refuse.h"

#define FT_VERSION        "1"
#define FT_BLOCK          0x10000u                 /* 64 KiB: the erase block every slot block is */
#define FT_UNITS_PER_BLK  (FT_BLOCK / 16u)         /* 4096 ECC units of 16 bytes */
#define FT_ECC_MIN        0x000C0000u              /* the door's first unit (= flash_health FH_ECC_MIN) */
#define FT_MTD0_END       0x00040000u              /* U-Boot: [0, 0x40000) */
#define FT_MTD1_END       0x000C0000u              /* its environment: [0x40000, 0xC0000) */
#define FT_SLOT0_OFF      0x000C0000u
#define FT_SLOT1_OFF      0x00800000u
#define FT_FLASH_END      0x01000000u
#define FT_MAX_BLOCKS     244u                     /* (16 MiB - 0xC0000) / 64 KiB: the largest slot a moved boundary allows */
#define FT_MAX_PATTERNS   6u
#define FT_MTD_MAX        32u
#define FT_BAD_LIST_MAX   16u                      /* blocks named in flash_bad per slot; more: ",+N" */
#define FT_LIST_MAX       32u                      /* failing blocks listed in the document */
#define FT_STATUS_PATH    "/var/run/omci-ng/flash_test.json"
#define FT_LOCK_PATH      "/var/lock/omng_flash_test.lock"
#define FT_WANT_FREE      2

/* ---------------------------------------------------------------------------------------------- the facts */
struct ft_facts {
	bool mtd_read;
	u32 nm;
	struct mtd_row m[FT_MTD_MAX];      /* lib/mtd's rows (mtd_rows_load: /proc/mtd + each one's sysfs offset) */
	bool cmdline_read;
	char mtdparts[256];                /* the value of mtdparts= ("" absent) */
	bool mounts_read, root_flash;      /* /proc/mounts: the flash root (/dev/root on /rom) */
	bool env_read;                     /* the env was read (and envsafe said OK: the caller decides) */
	char env_why[160];                 /* "" or why it is not usable */
	s32 committed;                     /* the slot set to start (omng_boot_slot), -1 none */
	s32 valid[2];                      /* imageN_is_valid 0/1, -1 absent/other */
	bool flash_bad_present;
	char flash_bad[256];
};
/* f->m[] holds the first rows of a table of `total` rows (mtd_rows / mtd_rows_load; < 0 unreadable): f->nm, and f->mtd_read
 * only when the table has rows and fits whole (a decision on part of the partitions is no decision); returns f->mtd_read */
bool ft_rows_set(struct ft_facts *f, int total);
/* /proc/cmdline → f->mtdparts (the value of the LAST mtdparts=, as the kernel's parser keeps the last); false when absent */
bool ft_parse_cmdline(const char *text, struct ft_facts *f);
/* /proc/mounts → is the root the flash's read-only root (a "/dev/root /rom " line)? */
bool ft_root_is_flash(const char *mounts);
/* the slot U-Boot named "linux" in an mtdparts= value for the device "sflash" (or the only device): 0 / 1 by its offset,
 * -1 when absent or at no slot offset */
int ft_mtdparts_booted(const char *mtdparts);
u32 ft_boundary(const char *mtdparts);

/* ---------------------------------------------------------------------------------------------- the decision */
/* the refusals are the flash tools' ONE table (src/common/omng_flash_refuse.h: OMNG_FR_* bits, codes, texts, the start-setting and
 * running-valid rules) */
struct ft_target {
	s32 want;                          /* 0 / 1 / FT_WANT_FREE as asked */
	s32 slot;                          /* the slot decided, -1 none */
	s32 booted;                        /* the running slot, -1 unknown */
	s32 mtd;                           /* its mtd index, -1 none */
	u64 off, size;
	u32 blocks;
	omng_fr refuse;                    /* OMNG_FR_* */
};
/* every rule above; t->refuse == 0 means the slot may be tested */
void ft_decide(const struct ft_facts *f, s32 want, struct ft_target *t);

/* ---------------------------------------------------------------------------------------------- flash_bad */
/* "image0:3,17 image1:5" — entries separated by blanks; true when an entry for slot s exists */
bool ft_bad_names(const char *v, s32 slot);
/* v with slot s's entry replaced by "image<s>:<b0>,<b1>,…" (at most FT_BAD_LIST_MAX blocks, then ",+N"); 0, -1 when it does
 * not fit cap */
int ft_bad_compose(const char *v, s32 slot, const u32 *blocks, u32 n, char *out, u32 cap);

/* ---------------------------------------------------------------------------------------------- the patterns */
enum { FT_P_ZERO = 0, FT_P_55, FT_P_AA, FT_P_ADDR, FT_P_PRNG, FT_P_N };
const char *ft_pattern_name(u8 p);        /* "00" "55" "aa" "addr" "prng" */
/* "quick" (00) · "full" (55,aa,addr,prng) · a comma list of names; 0 / -1 */
int ft_patterns_parse(const char *s, u8 *out, u32 *n);
/* the pattern's bytes for the flash bytes [abs, abs + n) (abs multiple of 4, n multiple of 4) */
void ft_fill(u8 pattern, u32 seed, u32 abs, u8 *buf, u32 n);

/* ---------------------------------------------------------------------------------------------- the engine */
#define FT_B_ERASE_FAIL   0x0001u   /* the erase call failed (-EIO: on the S25FL128S its E_ERR latch) */
#define FT_B_BLANK_FAIL   0x0002u   /* after the erase a bit reads 0 */
#define FT_B_PROG_FAIL    0x0004u   /* the program call failed (-EIO: on the S25FL128S its P_ERR latch) */
#define FT_B_VERIFY_FAIL  0x0008u   /* read back differs from the pattern */
#define FT_B_ECC          0x0010u   /* EECCD/EECC on a unit programmed once (a cell that did not hold) */
#define FT_B_READ_FAIL    0x0020u   /* the read call failed */
#define FT_B_LATCH        0x0040u   /* the door's P_ERR/E_ERR line was set after this block's operation */
#define FT_B_FAILING      0x007fu
#define FT_B_ECCDI        0x0100u   /* informational: a unit's ECC is off although programmed once */
#define FT_B_SLOW_ERASE   0x0200u   /* informational: above the part's datasheet maximum */
#define FT_B_SLOW_PROG    0x0400u
#define FT_B_ECC_UNKNOWN  0x0800u   /* informational: the door could not read some units' ECC status */

struct ft_blk {
	u16 flags;
	u16 erase_ms, prog_ms;             /* the worst seen */
	u32 bits_stuck1, bits_stuck0;      /* expected 0 read 1 (did not program) · expected 1 read 0 (did not erase) */
	u32 ecc_units, eccdi_units;
};

struct ft_part_caps {
	bool known, ecc, latch;
	char name[32];
	u32 erase_max_ms, prog_max_ms;     /* datasheet maxima per 64 KiB block (+ the transfer), 0 = unknown */
};
/* the caps of a part by spi-nor's name (s25fl128s0/1, w25q128, gd25q64): known = its datasheet limits are here; another part keeps
 * its name and is not known */
void ft_part_caps(const char *part, bool ecc, bool latch, struct ft_part_caps *c);

enum { FT_S_IDLE = 0, FT_S_RUNNING, FT_S_DONE, FT_S_REFUSED, FT_S_INTERRUPTED, FT_S_FAILED };
const char *ft_state_name(u8 s);
enum { FT_PH_INVALIDATE = 0, FT_PH_ERASE, FT_PH_BLANK, FT_PH_PROGRAM, FT_PH_VERIFY, FT_PH_RETIRE, FT_PH_END };
const char *ft_phase_name(u8 p);

#define FT_E_ENV_INVALIDATE  0x01u  /* step 1 failed: nothing was erased */
#define FT_E_ENV_RETIRE      0x02u  /* step 4 failed: the slot is invalid, but flash_bad was not written */
#define FT_E_INTERRUPTED     0x04u
#define FT_E_DEVICE          0x08u  /* the device could not be opened / examined */
#define FT_E_OUTPUT          0x10u

struct ft_run {
	/* in */
	struct ft_target t;
	struct ft_part_caps caps;
	u8 pat[FT_MAX_PATTERNS];
	u32 npat;
	u32 seed;
	const char *flash_bad_old;         /* the env's value before the run (NULL absent) */
	/* state */
	u8 state, phase;
	u32 pass, passes;                  /* pass npat = the last erase */
	u32 block;
	/* results */
	struct ft_blk b[FT_MAX_BLOCKS];
	u32 errors;                        /* FT_E_* */
	bool invalidated, retired;
	char flash_bad_new[256];
	char env_why[160];
	u32 ops;                           /* erase + program operations issued */
	u64 t0_ms, ms;
	bool end_erased;                   /* the last erase + blank check passed for every block */
};
struct ft_ops {
	void *ctx;
	/* slot-relative byte offsets, whole blocks; 0 or -errno */
	int (*erase)(void *ctx, u32 off, u32 len);
	int (*program)(void *ctx, u32 off, const u8 *buf, u32 n);
	int (*read)(void *ctx, u32 off, u8 *buf, u32 n);
	/* ECCSR of n units starting at door unit u (byte = ECCSR[2:0], 0xFF = unreadable); 0, -EOPNOTSUPP, -errno */
	int (*eccsr)(void *ctx, u32 unit, u8 *out, u32 n);
	/* the door's latch: 0 clear, 1 set, -EOPNOTSUPP none, -errno */
	int (*latch)(void *ctx);
	/* ONE env transaction, read back: 0, or -errno with why */
	int (*env_set)(void *ctx, const char *const *names, const char *const *values, u32 n, char *why, u32 cap);
	u64 (*now_ms)(void *ctx);
	bool (*stop)(void *ctx);
	void (*progress)(void *ctx, const struct ft_run *r);   /* may be NULL */
};
/* r->t, caps, pat/npat, seed, flash_bad_old set; buf and rb are FT_BLOCK bytes each. Returns r->state. */
u8 ft_engine(struct ft_run *r, const struct ft_ops *o, u8 *buf, u8 *rb);
/* 0 every block passed · 1 a block failed (the slot is retired) · 2 an error / interrupted · 3 refused */
int ft_exit_code(const struct ft_run *r);
u32 ft_failing_blocks(const struct ft_run *r, u32 *list, u32 cap);

/* ---------------------------------------------------------------------------------------------- the document */
struct ft_doc_in {
	const struct ft_run *r;
	const struct ft_facts *f;
	bool go;                           /* a run (false: the plan only) */
	u32 est_s;                         /* the plan's estimate */
};
void ft_render(strbuf *sb, const struct ft_doc_in *d);
void ft_render_text(strbuf *sb, const struct ft_doc_in *d);
u32 ft_estimate_s(const struct ft_part_caps *c, u32 blocks, u32 npat);

#endif
