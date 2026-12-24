/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CB_H
#define CB_H

#include "co_sys.h"
#include "co_pure.h"
#include "cb_pure.h"
#include "proc/proc.h"           /* PROC_INHERIT / PROC_NULL for co_run_io */
#include "base/base.h"
#include "../../common/omng_paths.h"

/* config_onu.c: the verbs the boot steps run in process */
void co_report_retired(void);          /* the retired options that are set, said in the log (a detached child) */
int co_cmd_init(void);                 /* `config_onu init` (its exit code) */
void co_cmd_lct_env(void);             /* the U-Boot env's LCT address made equal to network.lct (apply_lct_net) */
int co_boot_verb(int argc, char **argv);
void cb_doc_write(void);               /* boot.json again (the hold, co_hold.h, changed after the start) */

/* ---- cb_sys.c ---- */
#define CB_SFP_I2C OMNG_BIN_SFP_I2C
#define CB_STICK_ID OMNG_BIN_STICK_ID
#define CB_T_SFP 120000                /* a sfp_i2c child: it waits up to 60 s for the env lock itself (sfp_env.h) */
#define CB_T_TOOL 120000               /* omci_assist, the calibration step's pipeline (R) */
#define CB_T_NET 60000                 /* uci, ubus (its own default time-out is 30 s), ip, ifup */

bool cb_exists(const char *p);         /* [ -e P ] */
bool cb_is_reg(const char *p);         /* [ -f P ] */
bool cb_nonempty(const char *p);       /* [ -s P ] */
bool cb_exec_ok(const char *p);        /* [ -x P ] */
/* the file's text, NUL-terminated (a NUL inside ends it, as $(cat) drops them); -1 when it cannot be read */
long cb_read(const char *path, char *buf, size_t cap);
/* `$(cat P 2>/dev/null)`: the text with trailing newlines stripped, "" when unreadable */
void cb_cat(const char *path, char *out, size_t cap);
void cb_out(const char *fmt, ...) ATTR_PRINTF(1, 2);           /* the script's echo: stdout */
/* `echo TEXT > P`: open(O_WRONLY|O_CREAT|O_TRUNC) and write TEXT + "\n"; a failure is said on stderr. 0 or -errno */
int cb_echo_to(const char *path, const char *text);
/* `fw_printenv NAME 2>&-` captured ("NAME=value", "" when absent / unreadable), then falcon_cut_f2 */
void cb_env_f2(const char *name, char *out, size_t cap);
/* `config_get v SECTION OPTION [DEFAULT]` / `uci -q get KEY`: the value without the blanks at either end (gpon_keys.h BLANKS,
 * the reader's half of the one rule — the scripts' unquoted expansion dropped them too); def NULL = no default. The PLOAM
 * password is never read through it (raw: a space is a character of it) */
void cb_cfg(const char *key, const char *def, char *out, size_t cap);
/* the words of an argv for a child: literals and the fields of an unquoted expansion */
struct cb_argv { const char *v[48]; char buf[2048]; u32 n, used; };
void cb_argv_init(struct cb_argv *a);
void cb_arg(struct cb_argv *a, const char *w);
void cb_arg_split(struct cb_argv *a, const char *v);
/* the onu wrappers: CB_ONU_LOG = onu.sh / lan.sh / lct.sh (`logger -s -p daemon.err -t "[onu]" "onu $* failed: $result"`),
 * CB_ONU_LAN = lan.sh's (the same, plus its `V=1` debug echoes), CB_ONU_ECHO = load_ocal.sh's (`echo "onu $* failed: …"`).
 * true = the verb succeeded by the wrapper's rule */
enum { CB_ONU_LOG, CB_ONU_LAN, CB_ONU_ECHO };
#define CB_ONU_SECRET 0x100
bool cb_onu(const struct cb_cmd *c, int how);
/* optic.sh / load_ocal.sh `optic()`: on failure `echo "optic $* failed: $result"` (stdout) */
bool cb_optic(const struct cb_cmd *c);
/* `onu w1 w2 …` given as ONE literal string of the script (no expansion in it) */
bool cb_onu_lit(const char *words, int how);
/* [ -e /dev/optic0 ] polled every 20 ms for at most 10 s (optic.sh spun on it without a bound) — the stage runner's
 * wait before step O (cb_main.c) */
#define CB_OPTIC_WAIT_MS 10000u
#define CB_OPTIC_STEP_MS 20u
/* the board name (lib/falcon.sh falcon_board_name), read once */
const char *cb_board(void);
void cb_fail(void);
u32 cb_failures(void);
static inline int cb_step_rc(void) { return cb_failures() ? 1 : 0; }
void cb_refused(const char *key, const char *value, const char *used, const char *why);
void cb_wipe_reply(void);

/* ---- cb_steps.c: one per replaced script; each returns its exit code (cb_step_rc) ---- */
bool cb_agent_pending(void);          /* step A has something to do: an open experiment, or a history not masked yet */
int cb_step_agent(void);
int cb_step_unaligned(void);          /* U  unaligned_action.sh (S15 -> gpon_early) */
int cb_step_eeprom_early(void);       /* E0 sfp_eeprom_early */
int cb_step_model(void);              /* M the system's model from the detection */
int cb_step_recover_goi(void);        /* R  recover_goi.sh */
int cb_step_init(void);               /* I  config_onu (start) */
int cb_step_optic(void);              /* O  optic.sh */
int cb_step_onu(void);                /* N  onu.sh */
int cb_step_tx_pins(void);            /* T  pin_cfg.sh: the TX pins, the module-present pin */
int cb_step_pins(void);               /* P  pin_cfg.sh: the LOS pin */
int cb_step_lan(void);                /* L  lan.sh */
int cb_step_lct(void);                /* C  lct.sh: the LCT port's driver settings, the host netdev's MAC */
int cb_step_lct_addr(void);           /* D  lct.sh: the LCT address, netifd */
int cb_step_host_pin(void);           /* H  lan_link_mode */
int cb_step_ocal_env(void);           /* B  load_ocal.sh service_started */

#endif
