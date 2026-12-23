/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CB_PURE_H
#define CB_PURE_H

#include "base/base.h"
#include "gpon/gpon.h"

/* ---- the CLI text: what `onu <words>` / `optic <words>` send ----
 * The two CLI front ends' own join, lib/gpon/cli_join.c (gpon.h "the CLI text": each word + ONE space, the running-total
 * bound — GPON_ONU_CLI_DROP 10599 / GPON_OPTIC_CLI_DROP 5119). The words are the shell's: a literal of the script (cb_word)
 * or the FIELDS of an unquoted expansion (cb_split: IFS " \t\n", an empty value = no word). */
#define CB_CMD_CAP GPON_ONU_IO_BUF_SIZE
struct cb_cmd {
	char s[CB_CMD_CAP];
	struct gpon_join j;     /* over s: j.len, j.words (given, kept or not) */
};
void cb_cmd_init(struct cb_cmd *c, u32 bound);
void cb_word(struct cb_cmd *c, const char *w);
void cb_split(struct cb_cmd *c, const char *v);
/* the wrapper's "$*" (its log text): the kept words joined by one space, no trailing space */
void cb_cmd_shown(const struct cb_cmd *c, char *out, size_t cap);
bool cb_is_ifs(char ch);

/* ---- the wrappers' failure rules (the script's own `result=\`…\`; status=${result%% *}` then …) ----
 * onu (onu.sh / lan.sh / lct.sh / load_ocal.sh `onu()`): failed unless the first space-delimited word is exactly "errorcode=0".
 * optic (optic.sh / load_ocal.sh `optic()`): key/val = fields 1 and 2 of that word split on '=' (cut's rule: a word with no '='
 * gives itself for both); failed only when key is "errorcode" and val is not "0". A word holding a tab, newline, glob character
 * or backslash, or starting with '-', took the script's `echo $status | cut`: here its fields joined by one space. */
bool cb_onu_failed(const char *reply);
bool cb_optic_failed(const char *reply);

/* ---- small shell rules ---- */
/* `echo $v` (unquoted): the fields of v joined by one space */
void cb_echo(const char *v, char *out, size_t cap);
/* lib/falcon.sh falcon_cut_f2 over TEXT (what `fw_printenv NAME 2>&-` printed, trailing newlines stripped): a text holding a
 * newline = `printf '%s\n' TEXT | cut -f2 -d=` (per line, a line without '=' whole, trailing newlines stripped); else the part
 * after the first '=' up to the next '='; a text without '=' whole */
void cb_cut_f2(const char *text, char *out, size_t cap);
/* `read -r v < FILE` of TEXT (the file's content): its first line, leading and trailing blanks / tabs removed */
void cb_read_line(const char *text, char *out, size_t cap);
/* `$(echo "$out" | tail -n 1)`: the last line of TEXT (trailing newlines already stripped by the caller's capture) */
void cb_last_line(const char *text, char *out, size_t cap);
/* $(…)'s rule: trailing newlines removed, in place */
void cb_strip_nl(char *s);
/* `grep -qw WORD` over TEXT: WORD present with no word character ([A-Za-z0-9_]) on either side */
bool cb_grep_w(const char *text, const char *word);
/* config_get with a default (lib/functions.sh: `${CONFIG_…:-default}`): an absent or empty value gives the default */
const char *cb_or_default(const char *v, const char *def);

/* ---- lib/falcon.sh ---- */
/* falcon_board_name: /proc/cmdline's boardname (awk RS=" " FS="=" /boardname/ {print $2}), else the first word, lower case, of
 * /proc/cpuinfo's machine line (FS "[ \t]+:[ \t]", field 2), else of the device-tree model; "mdu" -> "MDU", "sfp" -> "SFP".
 * cmdline / cpuinfo / dtmodel may be NULL (unreadable). */
void cb_board_name(const char *cmdline, const char *cpuinfo, const char *dtmodel, char *out, size_t cap);
/* the board classes the two scripts branch on: lan.sh `SFP|easy98035*)` (easy98035synce1588 has its own arm before it), optic.sh
 * `easy98000)` (the OMU probe) */
bool cb_board_is_sfp(const char *name);
/* falcon_ploam_emergency_stop_state_get over the cut_f2'd env value: "0" or "1", anything else "0" */
const char *cb_estop(const char *v);
/* falcon_olt_type_get: the first line of /etc/omci-ng/olt_type (`read -r`; NULL = unreadable) when it is 0, 1 or 2; else the
 * cut_f2'd env olt_type when not empty (taken as it is); else gpon.default.olt_type (config_get default 0). The caller splits
 * the result (the script's `$(falcon_olt_type_get)`). */
void cb_olt_type(const char *file, const char *env_v, const char *uci_v, char *out, size_t cap);
const char *cb_password_pick(const char *env_v, const char *uci_v);
/* onu.sh ploam_config's last resort: "SPTC" + octets 3-6 of `echo $ethaddr` split on ':' (awk FS=":") */
void cb_serial_from_ethaddr(const char *ethaddr, char *out, size_t cap);

/* ---- the argument lists (every word as the script writes it) ---- */
/* onu.sh: `onu gtccs 3600000 5 9 10 <rogue id us> <rogue rep us> <rogue id dev> <rogue rep dev> <rogue en> <T01> <T02>
 * <estop> $nPassword` — opt[7] in that order, each split */
void cb_gtccs(struct cb_cmd *c, const char *const opt[7], const char *estop, const char *password);
void cb_gtci(struct cb_cmd *c, const char *const v[8]);
void cb_psmcs(struct cb_cmd *c, const char *psm_mode);
void cb_gpei(struct cb_cmd *c, const char *fw, const char *const uni[4], const char *pe, const char *olt);
/* lan.sh gpon_lan_port_set: `onu lanpcs $pport $lanpe $phy_addr $port_mux $port_mode $clk_delay $max_frame_size 1
 * $autoneg_mode $invtx $invrx` (max frame 1518, invtx / invrx 0 on every arm this image has) */
void cb_lanpcs(struct cb_cmd *c, const char *port, const char *lanpe, const char *phy, const char *mux, const char *mode,
	       const char *clk, const char *aneg);
/* the lan step's `lanpcs` for LAN port 0 (the router's lane), port disabled (`lanpe 0` follows), no PHY (-1): the lane of the
 * owner's choice gpon.onu.host_link (an enum omng_host_link; src/common/omng_host_lane.h, its one home), its flow word that of
 * gpon.onu.us_pause (on: the page asks the router to accept PAUSE frames) — the lane omcid keeps on that port, so its port
 * configuration at its start finds the record equal and the driver skips it */
void cb_lanpcs_host(struct cb_cmd *c, int host_link, bool us_pause, const char *clk);

/* ---- lct.sh's `ip=` ----
 * fields 1, 3 and 4 of `echo $ip` split on ':' (lct_ip_fields / the vendor's `echo $ip | awk FS=":"`) */
void cb_ip_fields(const char *ip, char *a, char *gw, char *nm, size_t cap);
/* lct_ip4 / the vendor's `echo $v | grep -o -E "^[0-9]{1,3}(\.[0-9]{1,3}){3}$" | awk -F. '$1<L&&$2<L&&$3<L&&$4<L'`: `echo $v`
 * when it is four dot-separated 1-3 digit fields each < lim, else "" — the text itself, not a canonical form */
void cb_ip4(const char *v, u32 lim, char *out, size_t cap);

enum cb_stage { CB_EARLY = 0, CB_OPTIC, CB_CHAIN, CB_LAN, CB_LCT, CB_OCAL, CB_NSTAGE };
#define CB_NEED_OPTIC 1u               /* /dev/optic0 (waited for with a deadline; missing = the step is skipped) */
#define CB_NEED_ONU 2u
enum cb_res { CB_R_OK = 0, CB_R_FAILED, CB_R_CRASHED, CB_R_TIMEOUT, CB_R_SKIPPED, CB_R_N };
const char *cb_res_name(int r);        /* "ok" "failed" "crashed" "timeout" "skipped" */
struct cb_step {
	const char *id;                 /* "U", "E0", "R", … */
	enum cb_stage stage;
	const char *name;
	const char *replaces;           /* the init script (or its part) the step replaces */
	unsigned needs;                 /* devices that must exist, else the step is skipped */
	unsigned waits;                 /* devices waited for (the same bound), the step runs either way */
	const char *after;
	u32 bound_s;                    /* the step's own bound (its forked child is stopped after it) */
};
extern const struct cb_step CB_PLAN[];
extern const u32 CB_NPLAN;
#define CB_NPLAN_MAX 32
const char *cb_stage_name(enum cb_stage s);
int cb_stage_parse(const char *s);     /* "early" … "ocal" -> enum, -1 otherwise */
/* the stage's backstop: its steps' bounds + 60 s (each step has its own; this one catches the stage process itself) */
u32 cb_stage_bound(enum cb_stage s);
/* one line per step, in order: "<stage> <id> <name> <replaces>\n" (`config_onu boot --plan`) */
void cb_plan_text(char *out, size_t cap);

/* the stage runner: every step of `st` in plan order. A device a step needs is asked once per run (ops->ready); missing, the
 * step is reported to ops->skipped and not run; a device it only waits for is asked once too, and the step runs whatever the
 * answer. A step whose `after` step was skipped or timed out is skipped (ops->skipped, need 0, dep = that id). Every other
 * step runs (ops->run returns its cb_res), whatever an earlier one returned — the scripts never stopped on a failed verb, nor
 * on a crash of another script. res (may be NULL; CB_NPLAN entries, by plan index) receives each result. Returns the number
 * of steps of the stage whose result is not CB_R_OK. */
struct cb_ops {
	bool (*ready)(unsigned need, void *ctx);
	int (*run)(const struct cb_step *s, void *ctx);
	void (*skipped)(const struct cb_step *s, unsigned need, const char *dep, void *ctx);
	int (*earlier)(const char *id, void *ctx);   /* the cb_res an earlier stage of this boot had for step `id`; -1 = it did not run */
};
u32 cb_stage_run(enum cb_stage st, const struct cb_ops *ops, void *ctx, int *res);

/* poll ready(arg) every step_ms until it is true or bound_ms have passed on now(); nap(ms) sleeps. true = ready. */
bool cb_wait(bool (*ready)(void *arg), void *arg, u32 bound_ms, u32 step_ms, u64 (*now)(void), void (*nap)(u32 ms));

int cb_shell_rc(int wait_status);
int cb_boot_allowed(enum cb_stage s, bool at_boot, bool force);

#endif
