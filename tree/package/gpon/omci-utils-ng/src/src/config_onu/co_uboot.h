/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_UBOOT_H
#define CO_UBOOT_H

#include "base/base.h"

#define CU_KNOWN_GOOD_LEN 301u
#define CU_VPE1_BASE 0x83F00000u          /* vpe1_load_addr=0x83f00000 (addmisc): the RAM VPE1's firmware runs in */
#define CU_MAXTOK 48
#define CU_MAXCH 20                       /* names per batch (the write allow-list has 17) */
#define CU_MAXF 64
#define CU_LINE_MAX 2048                  /* expand() output buffer */

/* an environment: name -> value (NULL = absent) */
typedef const char *(*cu_get_fn)(const void *ctx, const char *name);
struct cu_env { cu_get_fn get; const void *ctx; };
static inline const char *cu_get(const struct cu_env *e, const char *n) { return e->get(e->ctx, n); }

/* a batch: value NULL = delete */
struct cu_diff { u32 n; const char *name[CU_MAXCH]; const char *value[CU_MAXCH]; };
/* the env after a batch: base overlaid with d (d must outlive the view) */
struct cu_overlay { const struct cu_env *base; const struct cu_diff *d; };
void cu_overlay_init(struct cu_env *out, struct cu_overlay *ov, const struct cu_env *base, const struct cu_diff *d);

/* ---- templates ---- */
struct cu_tokens { u32 n; const char *t[CU_MAXTOK]; u16 len[CU_MAXTOK]; };
bool cu_token_ok(const char *t, u32 len);          /* 1+ bytes of [A-Za-z0-9_.,:=/+-] */
bool cu_parse_flashargs(const char *v, struct cu_tokens *out);   /* false: not the template (out.n = 0) */
bool cu_parse_addmisc(const char *v, struct cu_tokens *out);
int cu_parse_boot(const char *v, int slot, bool *retry);  /* -1 not the template · 0 without addip · 1 with addip;
							   * *retry (may be NULL) = the RUN_STD half is there */
bool cu_token_managed(const char *t, u32 len);

/* parse(env): the structured options */
struct cu_parsed {
	bool flash_ok, misc_ok;
	struct cu_tokens flash, misc;
	int addip[2];                              /* cu_parse_boot of boot_image0/1 */
	bool retry[2];                             /*... and whether it carries the stock-speed retry half */
};
void cu_parse(const struct cu_env *e, struct cu_parsed *p);

/* compose(env, draft): the batch that turns env into the draft — only names whose value changes; a script that is
 * custom in env is never emitted. Composed strings are written into buf. -1 when buf/diff is too small. */
struct cu_draft {
	bool has_flash, has_misc;
	struct cu_tokens flash, misc;              /* the new token lists (has_*) */
	int addip[2];                              /* -1 = unchanged, 0 / 1 */
	u32 nset; const char *set_name[CU_MAXCH], *set_value[CU_MAXCH];
	u32 ndel; const char *del[CU_MAXCH];
};
int cu_compose(const struct cu_env *e, const struct cu_draft *d, struct cu_diff *out, char *buf, u32 cap);

/* expand(env, slot): the bootargs U-Boot builds running boot_image<slot> (the subset its chain uses: `run a b c`,
 * `;`, `&&`, `setenv NAME words…`, ${var}; any other command is skipped), whitespace collapsed. The kernel's own
 * append is NOT included. Returns the length, or -1 when it does not fit cap (or the script nests > 8 deep). */
int cu_expand(const struct cu_env *e, int slot, char *out, u32 cap);

/* ---- the slot checker (luci.gpon check_image's rules, over a read callback) ---- */
struct cu_slotfact {
	bool present, ok;
	u32 size;                                  /* partition length (/proc/mtd) */
	u32 kernel;                                /* 64 + ih_size when the uImage header is valid, else 0 */
	u32 root, end;                             /* where the root file system starts and the firmware ends (0 unless ok) */
	char kind;                                 /* 'o' ours · 's' stock · 'e' empty (erased) · 'b' not bootable · 0 absent */
	char name[33];                             /* uImage ih_name */
	const char *reason;                        /* a fixed code ("" when ok): see co_uboot.c cu_slot_check */
};
typedef long (*cu_read_fn)(void *ctx, u32 off, void *buf, u32 n);   /* bytes read, < 0 error */
void cu_slot_check(cu_read_fn rd, void *ctx, u32 size, struct cu_slotfact *out);
/* /proc/mtd -> the two slots' mtd index and length ("image0" = slot 0, "image1" = slot 1, "linux" = the slot not named
 * otherwise, else by its length 0x740000 / 0x800000). idx[s] = -1 when not found. */
void cu_slots_from_proc_mtd(const char *text, u32 len, int idx[2], u32 size[2]);

/* ---- validation ---- */
enum { CU_INFO, CU_CAUTION, CU_DANGER, CU_ERROR };
struct cu_finding { u8 level; char code[24]; char arg[40]; };
struct cu_findings { u32 n; struct cu_finding f[CU_MAXF]; };
struct omng_board_row;
struct cu_facts {
	struct cu_slotfact slot[2];
	int identical;                             /* the two env copies' data: 1 same · 0 differ · -1 unknown */
	const struct omng_board_row *board;
};
void cu_validate(const struct cu_env *old, const struct cu_env *nw, const struct cu_facts *f, struct cu_findings *out);
u32 cu_errors(const struct cu_findings *fs);
int cu_uboot_hex(const char *s, u32 *v);

/* ---- the write path's rules (config_onu uboot_set / uboot_undo) ---- */
int cu_allowed(const char *name);
/* the optimistic-concurrency base: CRC-32 over "name=value\n" (absent: "name\n") of CU_BASE_NAMES, 8 hex digits */
void cu_base_hash(const struct cu_env *e, char out[9]);
/* a batch file: lines "NAME=VALUE" (set) or "NAME" (delete); blank lines and lines starting with '#' skipped. Edits text
 * in place; the diff points into it. 0, or -1 with *why set (a fixed text). NAME=<empty> is a delete. */
int cu_parse_batch(char *text, struct cu_diff *d, const char **why);

#define CU_SF_FAST_ARG 104000000u        /* `sf probe 0 104000000`: EBU 100 MHz / 1 (stock spi_setup_slave: arg >= 100000001) */
enum { CU_SF_STOCK, CU_SF_FAST, CU_SF_FAST_ONLY };
int cu_parse_sf(const char *v, int slot, u32 *arg);   /* -1 not the template · 0 the bare (stock) form · 1 with an arg (*arg) */
/* env -> the batch that gives `mode` (only names whose value changes) into out (strings in buf). -1 and *why (a fixed text)
 * when env is not one the verb may rewrite, or a buffer is too small. */
int cu_sf_compose(const struct cu_env *e, int mode, struct cu_diff *out, char *buf, u32 cap, const char **why);

#define CU_BOOTDELAY_STOCK "3"
#define CU_BOOTDELAY_OURS "1"
int cu_defaults_compose(const struct cu_env *e, int sf_mode, struct cu_diff *out, char *buf, u32 cap, const char **why);

/* ---- the verbs (co_uboot_cmd.c, SYS; MIPS only): exit codes in that file's header ---- */
int co_uboot_state(void);
int co_uboot_set(const char *file, const char *base);
int co_uboot_undo(void);
int co_uboot_check(const char *file);   /* uboot_set's rules, nothing written */
int co_uboot_sf(const char *mode);           /* config_onu uboot_sf fast|fast-only|stock */
int co_uboot_defaults(const char *sf_mode);

#endif
