/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_RELOAD_H
#define OMCID_RELOAD_H

#include "omcid.h"
#include "omcid_config.h"
#include "base/base.h"

#define OMCID_REREG_GAP_MS 200u     /* config_onu's: the OLT misses the ONU's bursts (LOSi takes < 1 ms) */
#define OMCID_RL_MAX       24u
#define OMCID_RL_LIVE_MAX  OMCID_DOC_RL_MAX   /* (the status document keeps as many: omcid_config.h) */
#define OMCID_RL_REF_MAX   OMCID_DOC_RL_MAX

/* ---------------------------------------------------------------------------------------------------- the plan */
struct omcid_rl_plan {
	u32 n;                                 /* REREGISTER reasons (key names, deduplicated, in table order) */
	const char *rereg[OMCID_RL_MAX];
	u32 nlive;                             /* LIVE keys that changed (applied by the daemon) */
	const char *live[OMCID_RL_LIVE_MAX];
	u32 nref;                              /* refused: the key and why (the running value kept) */
	struct { const char *key; char why[128]; } ref[OMCID_RL_REF_MAX];
	int  dbg_level;                        /* -1 = unchanged, else the level to apply (0..4) */
	bool log_reopen;                       /* the log target changed: reopen it */
	bool swdl;                             /* b's olt_fw_download mode is not the mode in force (applied inside the re-registration) */
	u32  swdl_mode;                        /* OMCID_SWDL_* of the new configuration */
};
/* a = what omcid applied (cfg + the parsed options), b = the fresh resolve; ME 7's download mode is compared with the mode in
 * force (omcid_swimage_mode), not with a's */
void omcid_rl_plan(struct omcid_rl_plan *p, const struct omcid_cfg *a, const struct omcid_opts *ao,
		   const struct omcid_cfg *b, const struct omcid_opts *bo);
void omcid_rl_add(struct omcid_rl_plan *p, const char *key);          /* one more REREGISTER reason (deduplicated) */
void omcid_rl_refuse(struct omcid_rl_plan *p, const char *key, const char *why);
/* the reasons as "a, b, c" (or "-" when none) */
void omcid_rl_reasons(const struct omcid_rl_plan *p, char *out, u32 cap);
/* ME 7's download mode (OMCID_SWDL_*) a resolved configuration states: REFUSE for olt_fw_download "refuse", else PRETEND.
 * The one rule: the start's mode (configured from UCI) and the plan's comparison both come from it */
u32 omcid_rl_swdl_mode(const struct omcid_cfg *c);

enum { OMCID_CRED_NONE = 0, OMCID_CRED_SAME, OMCID_CRED_SET, OMCID_CRED_SET_LINE_OFF, OMCID_CRED_NOT_OFF,
       OMCID_CRED_FAILED, OMCID_CRED_O7, OMCID_CRED_NO_STATE, OMCID_CRED_NO_LINE, OMCID_CRED_NO_DRIVER };
struct omcid_cred {
	bool asked;                  /* the caller asked (ubus reload {"credentials": true}) */
	bool sn, pw;                 /* differs from the driver: to be set */
	bool sn_form, pw_form;       /* the next boot's value has a certain driver form (else left to the boot) */
	u8   snb[8], pwb[10];
	u8   outcome;                /* OMCID_CRED_* */
};
#define OMCID_IOC_GTC_SN_SET   0x80080313u   /* gtc_func_tbl nr 19 gtc_serial_number_set, 8 B in (7.5.1 abi; config_onu.c) */
#define OMCID_IOC_GTC_SN_GET   0x40080314u   /* nr 20 gtc_serial_number_get, 8 B out */
#define OMCID_IOC_GTC_PW_SET   0x800a0315u   /* nr 21 gtc_password_set, 10 B in */
#define OMCID_IOC_GTC_PW_GET   0x400a0316u   /* nr 22 gtc_password_get, 10 B out */
#define OMCID_IOC_PLOAM_STATE_GET 0x400c0604u   /* {curr, previous, elapsed_ms}, 12 B (gpon/gpon.h GPON_FIO_PLOAM_STATE_GET) */
void omcid_cred_plan(struct omci_ctx *ctx, const struct omcid_cfg_io *io, struct omcid_cred *c);
/* set the differing ones and read them back; c->outcome = how (OMCID_CRED_SET / _SET_LINE_OFF) or OMCID_CRED_FAILED */
void omcid_cred_set(struct omci_ctx *ctx, struct omcid_cred *c, u8 how);
void omcid_cred_wipe(struct omcid_cred *c);
const char *omcid_cred_word(const struct omcid_cred *c);   /* the reply's "credentials": same | set | not_live:<why> | … */
/* the one log line (no value; "" when there is nothing to say) */
void omcid_cred_line(const struct omcid_cred *c, char *out, u32 cap);

/* ------------------------------------------------------------------------------------------- the re-registration */
struct omcid_rr_ops {
	void *user;
	void (*sleep_ms)(void *user, u32 ms);
	u64  (*now_ms)(void *user);
	void (*drain)(void *user);              /* drop the OMCI frames queued in the ONU FIFO (may be NULL) */
	void (*teardown)(void *user);           /* step 2: the old MIB's destroys (the line still on) */
	int  (*build)(void *user);              /* step 7: 0 = the MIB is built (the line on again) */
};
struct omcid_rr_res {
	s8   line;                              /* the line before: 1 enabled, 0 not enabled, -1 unknown */
	bool down;                              /* switched off (and read back off) */
	bool up;                                /* on again (read back), or never switched off */
	bool retried;                           /* the switch-on needed its retry */
	u8   dg;                                /* step 3's Dying_Gasp: enum omng_line_dg — OFF (a re-registration sends none) */
	int  build_rc;                          /* ops->build's */
	int  start_rc;                          /* omci_api_start's */
	u32  dropped;                           /* step 4: frames the core queue still held (`pe 0`) dropped */
	u32  took_ms;
};
void omcid_rereg_run(struct omci_ctx *ctx, struct omcid_cred *cred, const struct omcid_rr_ops *ops, struct omcid_rr_res *r);
/* "cycled" | "not_enabled" | "unknown" | "not_off" | "failed" (the reply's / document's "line") */
const char *omcid_rr_line_word(const struct omcid_rr_res *r);

void omcid_rereg_teardown(struct omci_ctx *ctx, struct mib *m);
/* step 7 as a new process's start did it, in its order: the omci_api state zeroed (omci_ctx_open's memset), apply(user)
 * (the new configuration into ctx: -o / -i / -g, the template, ME 7's mode and boot snapshot), omci_api_init_seq
 * (capability, port map, GTC configuration, the event start, the mapper reset), mib_init_ex (the classes,
 * mib_reset(force): the template through the transform stage, the LCT ME, the snapshot). Returns the first failure (an
 * init_seq failure: the MIB is still built — the old process's state is gone either way). */
int omcid_rereg_build(struct omci_ctx *ctx, struct mib *m, void (*apply)(struct omci_ctx *ctx, void *user), void *user);

#endif
