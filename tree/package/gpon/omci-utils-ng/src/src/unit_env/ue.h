/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UE_H
#define UE_H

#include "omng_bootjob.h"
#include "base/base.h"
#include "str/str.h"
#include "omng_unitsnap.h"
#include "omng_lct.h"
#include "co_uboot.h"

#define UE_LCT_DEFAULT_ADDR OMNG_LCT_DEFAULT_ADDR      /* src/common/omng_lct.h: the one copy */
#define UE_LCT_DEFAULT_MASK OMNG_LCT_DEFAULT_MASK
/* Q1 — the reset's scope: EVERYTHING — the settings (the overlay erased), the GPON identity (serial:= the
 * factory serial, the credentials and the EEPROM's identity fields removed) and the LCT address; there is no
 * "settings only" verb here (OpenWrt's own `firstboot` is that). */
/* Q3 — "also erase the other slot" is an OPTION (`reset --other-slot`), OFF unless asked: it is the fallback firmware a buyer
 *   may want. 1 = on by default. */
#define UE_RESET_OTHER_SLOT_DEFAULT 0
#define UE_RESET_A2_AUTH_MODE 0
/* the reset's env marker (class runtime, never in a snapshot): "<slot>" = a reset of that slot is committed (phase A);
 * "<slot>:2" = its env half is done, the overlay erase is next (phase B). Deleted when the reset is complete. */
#define UE_RESET_MARKER OMNG_BOOTJOB_RESET
#define UE_RESET_REPORT "/var/run/omci-ng/unit_env_reset.json"
#define UE_RESET_BOOT_IP "/var/run/omci-ng/unit_env_reset.ip"

#define UE_REPORT_PATH "/etc/omci-ng/restore_report.json"

/* ============================================================================================== files */
/* THIS unit's own files: never taken from an archive, on the same unit or another (the target keeps its copy, or none). */
static const char *const UE_KEEP_OWN[] = {
	"/etc/config/goi_config",              /* the calibration as the boot's calibration step extracted it from the env */
	"/etc/optic",                          /* the calibration's tables, goi_age and the .goi_recovered stamp (a -o archive) */
	"/etc/omci-ng/cred_change.state",      /* the salted credential record (a restored one reports a false change) */
	"/etc/omci-ng/sfp_a0_original",        /* this unit's original A0 vendor fields */
	"/etc/omci-ng/uboot_undo",             /* the U-Boot page's undo generation: OLD env values of the archive's unit */
	"/etc/omci-ng/unit_env.snapshot",      /* the archive's is read, never installed: the file describes THIS unit */
	"/etc/omci-ng/restore_report.json",
	"/etc/omci-ng/ploam_emergency_stop_state",   /* the O7 latch THIS module's OLT set (omng_estop.h) — a
	                                              * restore neither brings another module's stop nor lifts this one's */
	"/etc/fw_env.config",                  /* where this unit's env lies (uboot-envtools) */
	"/etc/config/ubootenv",
};

/* ============================================================================================== the unit */
enum { UE_V_UNKNOWN = -1, UE_V_DIFFER = 0, UE_V_MATCH = 1 };
struct ue_unit {
	int calibration, chip, factory_serial;     /* the three votes (UE_V_*) */
	bool same;                                 /* the decision */
	const char *basis;                         /* "calibration" | "chip" | "factory_serial" | "none" */
	bool conflict;                             /* two votes disagree */
};
/* same = the calibration matches, or the chip hash matches; the factory serial (gSerial) decides only when both are
 * unknown. Unknown everywhere = ANOTHER module (per-unit data then never moves). */
void ue_unit_decide(struct ue_unit *u, int calibration, int chip, int factory_serial);
const char *ue_vote_name(int v);               /* "match" "differ" "unknown" */

/* The calibration vote. Each side is normalised to the `uci export` form of the etc/config/goi_config member: the TARGET from
 * its env value (else its extracted file), the SOURCE from the archive's snapshot value (else the archive's extracted file).
 * Any side NULL / unparsable -> UE_V_UNKNOWN. */
int ue_calib_vote(const char *env_goi, const char *target_file, u32 target_len, const char *snap_goi, const char *arch_file,
		  u32 arch_len);
/* gSerial: both present -> equal ignoring case (MATCH / DIFFER); else UNKNOWN */
int ue_gserial_vote(const char *env_gserial, const char *snap_gserial);

/* ============================================================================================== the env rows */
enum ue_act { UE_A_KEEP = 0, UE_A_SET, UE_A_DELETE, UE_A_SKIP };
const char *ue_act_name(u8 a);                 /* "keep" "set" "delete" "skip" */
#define UE_ROWS_MAX 600u
struct ue_row {
	const char *name;
	u8 cls, act;
	const char *value;                         /* SET only (points into the snapshot, the env or the plan's buffer) */
	const char *reason;
};
/* "pkg.sec.opt" -> the joined value the restore LEAVES (NULL = absent) */
typedef const char *(*ue_get_fn)(const void *ctx, const char *key);
struct ue_in {
	const u8 *env;                             /* the env's data area as it is now (after the 5-byte header) */
	u32 envlen;
	const struct ue_snap *snap;                /* NULL: the archive has none (written without one) or it was refused */
	ue_get_fn uci;
	const void *uci_ctx;
	struct ue_unit unit;
	bool addip;                                /* THIS boot took its LCT address from the env (`ip=` on the kernel command line:
						    * the booting slot's boot_imageN runs addip, and the boot's lct step copies it into network.lct) */
	const struct cu_facts *facts;              /* the slots for the U-Boot validator (absent slots: no slot rules) */
};
struct ue_plan {
	u32 n;
	struct ue_row r[UE_ROWS_MAX];
	u32 nb;                                    /* the ONE env transaction: names/values ("" = delete) */
	const char *bn[UE_ROWS_MAX], *bv[UE_ROWS_MAX];
	char lct[3][16];                           /* the LCT values composed here (rows point at them) */
	char eth[18];
	char uboot_buf[2048];                      /* flashargs / addmisc composed by co_uboot.c */
	struct cu_diff uboot_diff;
	u32 conflicts;                             /* a snapshot value and the restored configuration disagreed */
	const char *conflict_names[8];
	char uboot_refused[64];                    /* "" or the first NEW validation error of the U-Boot rows ("code[:arg]") */
	/* the reset's composed values (rows point at them) */
	char rs_serial[16], rs_marker[8], rs_a2[1024];
	char rs_pool[4096];                        /* the names of the env's own variables the reset decides (copied) */
	u32 rs_pool_n;
	const char *id_refused;
};
int ue_plan_restore(const struct ue_in *in, struct ue_plan *p);
bool ue_write_ok(const struct ue_row *r, const struct ue_unit *u, const struct ue_snap *snap, bool present_now);
/* the row of name (NULL when absent) */
const struct ue_row *ue_plan_find(const struct ue_plan *p, const char *name);

struct ue_reset_in {
	const u8 *env;
	u32 envlen;
	const char *marker_want;                   /* the marker the batch leaves (phase B: "<slot>:2"); NULL = no marker row */
};
struct ue_reset_out {
	const char *serial;                        /* "factory" (set from gSerial) · "kept" (gSerial unusable) · "none" (neither) */
	const char *a2;                            /* "reset" · "unchanged" (already reset) · "absent" · "invalid" */
	const char *refused;                       /* NULL, or a fixed code: calibration_missing · calibration_invalid · a2_invalid */
};
/* 0, or -1 when the plan overflowed. A refusal is o->refused (the rows are still filled, for the plan's display). */
int ue_plan_reset(const struct ue_reset_in *in, struct ue_plan *p, struct ue_reset_out *o);
/* gSerial -> the GPON serial (12 characters, upper case) when it is 4 printable characters + 8 hex digits; false otherwise */
bool ue_factory_serial(const char *gserial, char out[13]);
/* The stored A2 image (sfp_a2_info's text) with the identity fields reset: serial NULL = A2[233..240] kept. 0 with out filled;
 * -1 (*why a fixed code) when the text is not one sfp_i2c's codec reproduces exactly (decode -> encode must give the same text
 * back), or out is too small. */
int ue_a2_reset(const char *cur, const char *serial, u8 auth_mode, char *out, u32 cap, const char **why);
/* the stored A2 image `cur` with ITS identity fields (equipment id, vendor id, serial, LOID, LOID password / PLOAM password
 * — sfp_img.c fields 6-11 — and the auth-mode byte A2[232]) taken from `from` (this module's own image as its backup holds it);
 * every other byte stays cur's. 0 with out filled (*changed false: out = cur, the fields are already the backup's); -1 (*why a
 * fixed code) when `from` does not decode (a2_backup_not_decodable) or an edit is needed and cur is not one sfp_i2c's codec
 * reproduces exactly (ue_a2_reset's codes), or out is too small. */
int ue_a2_identity_from(const char *cur, const char *from, char *out, u32 cap, bool *changed, const char **why);
/* the marker's value -> *slot (0/1) and *stage (1 = committed, 2 = the env half done); false when it is not one */
bool ue_marker_parse(const char *v, int *slot, int *stage);
/* `ip` = this start's kernel command line ip= value (the kernel's field order client-ip:server-ip:gw-ip:netmask:…, split on
 * '':' as the lct step splits it); was[] / now[] = the env's ipaddr, gatewayip, netmask before / after the reset (NULL = absent = an
 * empty field, as U-Boot's ${name} expands it). Each of the three fields that is PRESENT in ip and equals its `was` value — U-Boot
 * built it from that variable — becomes its `now` value; every other field stays as it is. 1 = out holds the result and it differs
 * from ip; 0 = nothing differs (out = ""); -1 = more than 16 fields, or out too small (out = ""). */
enum { UE_BIP_ADDR = 0, UE_BIP_GW, UE_BIP_MASK, UE_BIP_N };
int ue_reset_boot_ip(const char *ip, const char *const was[UE_BIP_N], const char *const now[UE_BIP_N], char *out, u32 cap);

enum { UE_RW_MARK = 1, UE_RW_SLOT, UE_RW_RUN, UE_RW_CANCEL };
struct ue_rw {
	u8 mode;
	int running;                               /* the booting slot, 0 / 1 */
	bool marker_committed;                     /* RUN: the env the transaction starts from holds a marker naming `running` */
	const char *flash_bad;                     /* the env's `flash_bad` the transaction starts from (NULL = none) */
};
bool ue_reset_write_ok(const struct ue_row *r, const struct ue_rw *w, bool present_now);

#define UE_ET_BLOCKS_MAX 16u
enum { UE_ET_UNUSED = 0, UE_ET_COPY0, UE_ET_COPY1 };
struct ue_et_geo {
	u32 devsize, es, nblocks, envsize;
	u64 off[2];                                /* each copy's offset in the device */
	u8 role[UE_ET_BLOCKS_MAX];
	const char *refused;                       /* NULL, or geometry_device · geometry_copies · geometry_overlap */
};
/* the partition's blocks by role (both copies on one device of devsize bytes, erase size es). 0, or -1 with g->refused. */
int ue_et_geometry(struct ue_et_geo *g, u32 devsize, u32 es, u32 envsize, u64 off0, u64 off1);
const char *ue_et_role_name(u8 r);             /* "unused" "copy0" "copy1" */
/* THE BLOCK RULE (MUTATION-TESTED): may block b be erased / programmed now? An unused block: yes. The block of copy t: only
 * while sel — the copy BOTH readers (U-Boot 2011.12's rule and fw_env's) boot now, -1 when none / they disagree — is the other. */
bool ue_et_block_ok(const struct ue_et_geo *g, u32 b, int sel);

struct ue_rebuild {
	u32 vars, used, residue;                   /* variables, bytes through the terminator, non-zero bytes behind it in the source */
	const char *refused;                       /* NULL, or empty · entry_without_name · duplicate · not_terminated · too_big */
	char dup[64];                              /* duplicate: the name */
};
/* out[0..slen) = src's entries through the terminator, then zeros. 0, or -1 with rb->refused. */
int ue_rebuild_area(const u8 *src, u32 slen, u8 *out, u32 cap, struct ue_rebuild *rb);
/* THE REBUILD'S PROPERTY (MUTATION-TESTED): out holds src's bytes through its terminator and nothing but zeros behind it */
bool ue_rebuild_check(const u8 *src, u32 slen, const u8 *out, u32 olen);

enum { UE_PAT_00 = 0, UE_PAT_55, UE_PAT_AA, UE_PAT_ADDR, UE_PAT_PRNG, UE_PAT_N };
const char *ue_pat_name(u8 p);                 /* "zeros" "0x55" "0xaa" "address" "random" */
/* pattern `kind` for len bytes at device offset dev_off; env_sized != 0: never a CRC-valid env image of that size */
void ue_pattern(u8 *buf, u32 len, u8 kind, u32 dev_off, u32 seed, u32 env_sized);

#define UE_GATE_PATH "/var/run/omci-ng/unit_env.calgate"
#define UE_GATE_MAGIC "omng unit_env calgate 1"
#define UE_UPLOAD_MAX (64u * 1024)
enum { UE_GATE_NONE = 0, UE_GATE_DOWNLOADED, UE_GATE_VERIFIED };
struct ue_gate {
	u8 state;
	char boot[40];                             /* /proc/sys/kernel/random/boot_id of the boot that made it */
	u8 salt[UE_SALT_LEN];
	u8 hash[32];                               /* sha256(salt ‖ the calibration value) — never the value itself */
	u32 time;
};
const char *ue_gate_state_name(u8 s);          /* "none" "downloaded" "verified" */
void ue_gate_hash(const u8 salt[UE_SALT_LEN], const char *value, u32 len, u8 out[32]);
int ue_gate_parse(struct ue_gate *g, const char *text, u32 len);            /* 0, or -1 (g = none) */
int ue_gate_format(const struct ue_gate *g, char *out, u32 cap);            /* the length, or -1 */
/* THE GATE (MUTATION-TESTED): NULL = envtest / rebuild may write; else calibration_missing · calibration_not_verified ·
 * calibration_changed */
const char *ue_gate_check(const struct ue_gate *g, const char *boot, const char *env_goi);
/* an upload: NULL = verified; else calibration_missing · not_downloaded · calibration_changed · upload_empty · upload_mismatch ·
 * calibration_invalid (g updated as ue_envtest.c says) */
const char *ue_gate_verify(struct ue_gate *g, const char *boot, const char *env_goi, const char *up, u32 ulen);
void ue_gate_trim(const char *in, u32 len, u32 *start, u32 *tlen);

#endif
