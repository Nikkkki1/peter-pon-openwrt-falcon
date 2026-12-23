/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_SYS_H
#define CO_SYS_H

#include "base/base.h"
#include "ucf/ucf.h"
#include "ucf/ucf.h"

#ifndef CONFIG_ONU_MTD_WRITE
#error "CONFIG_ONU_MTD_WRITE is the single MTD-write switch; set it (0 or 1) in src/config_onu/tool.mk"
#endif

#define CO_V 1024                        /* ordinary value buffers (stock used 16..128 bytes and truncated) */

extern bool co_debug;                    /* gpon.onu.vlandebug == "1" (stock: the [config_onu cmd] syslogs) */

void co_log_init(void);
void co_log(const char *fmt, ...) ATTR_PRINTF(1, 2);          /* LOG_NOTICE "[config_onu] <msg>", ident "syslog" */
void co_dbg_exec(const char *fmt, ...) ATTR_PRINTF(1, 2);     /* LOG_DEBUG "[config_onu cmd] executing: '<cmd>'" */
void co_dbg_fail(int ret, const char *fmt, ...) ATTR_PRINTF(2, 3);   /* LOG_WARNING "[config_onu fail] ret=…" */
void co_logt(const char *tag, const char *fmt, ...) ATTR_PRINTF(2, 3);
/* `logger -s -p daemon.err -t TAG MSG 2> /dev/console` (the boot steps' log(), as onu.sh / lct.sh had it) */
void co_logt_err(const char *tag, const char *fmt, ...) ATTR_PRINTF(2, 3);

/* ---- UCI ---- */
/* `uci -q get K`, shell_trim()'d. Returns 0 if found, 1 if not (out = ""), 2 if the value is longer than 16383
 * bytes (out = ""). A value longer than cap-1 is cut, and the cut is logged (never silent). */
int co_uci_get(const char *key, char *out, size_t cap);
/* the same, NOT trimmed: the value byte for byte (the PLOAM password's text notation may start or end with a space) */
int co_uci_get_raw(const char *key, char *out, size_t cap);
/* Queue a set/delete (values stored byte-exact — no shell); the queue is applied by the next co_uci_commit of the op's package.
 * N3: an op that cannot be queued (the queue full, a key or value that does not fit, a key naming no section) is never
 * dropped silently: that package's next co_uci_commit writes nothing and returns -ENOSPC (co_sys.c QMAX). */
void co_uci_set(const char *key, const char *val);
void co_uci_delete(const char *key);
/* `uci add_list` / `uci del_list` K=V, queued the same way (a del_list of an absent value is nothing to do) */
void co_uci_add_list(const char *key, const char *val);
void co_uci_del_list(const char *key, const char *val);
/* package `pkg` as `uci` reads it (file + pending delta) into the caller's own buffers (ucf_load_grow; free with
 * ucf_big_free) — NOT the get cache, whose next load may drop a model a caller still holds. 0 or -errno. */
int co_uci_load_own(const char *pkg, ucf_pkg *p, struct arena *a, struct ucf_big *b);
/* `uci -q commit ARG` (ARG = package, section or option path; libuci commits the whole package): ONE atomic
 * transaction = pending /tmp/.uci delta + the queued ops. An op that cannot apply (missing section) is skipped,
 * as the stock `uci set` would fail on its own, without losing the others. */
int co_uci_commit(const char *arg);   /* < 0 = NOT saved (logged; -ENOSPC: an op of it could not be queued, nothing written);
					 * callers that act on the queued values check it */
/* ONE change of package `pkg` decided by `edit` on the package as read UNDER the commit's lock (lib/ucf ucf_commit_edit: the
 * pending delta applied first), written atomically or not at all; the op queue is not involved. < 0 = NOT saved (logged);
 * *changed (may be NULL) = the file was rewritten. `edit` may run more than once (a retry with a larger arena). */
int co_uci_commit_edit(const char *pkg, ucf_edit_fn edit, void *ctx, bool *changed);
/* 0 when package `pkg` (file + delta) can be read, else the -errno (absent, unparsable, past UCI_FILE_MAX;
 * gpon alone: -ENODATA for a file without the section 'onu') */
int co_uci_pkg_err(const char *pkg);
/* the same, and where an unparsable file stops: *line its 1-based line (0 = not a parse error), *why the parser's reason, or
 * what a file that loads lacks (a static string, NULL = none) — never the line's text */
int co_uci_pkg_err_at(const char *pkg, int *line, const char **why);
/* the bring-up said in its one line that gpon cannot be read; _quiet: true while that holds for `pkg` (a line that would only
 * repeat the cause is not written) */
void co_uci_unread_said(void);
bool co_uci_unread_quiet(const char *pkg);
#ifdef CONFIG_ONU_SANDBOX
void co_uci_dirs_set(const struct ucf_dirs *d);   /* test builds: read and commit under these dirs */
#endif

/* ---- U-Boot environment ---- */
/* fw_printenv K: 0 found (value shell_trim()'d into out), -1 missing/unreadable (out = ""). A value longer than
 * cap-1 is cut, and the cut is logged; a caller that needs the whole value uses co_env_peek. */
int co_env_get(const char *name, char *out, size_t cap);
/* true when the env could be read (a variable that co_env_peek reports missing is then really absent) */
bool co_env_readable(void);
/* The raw value in the cached snapshot (valid until the next write or spawn), NULL if missing. */
const char *co_env_peek(const char *name);
struct omng_board_row;
const struct omng_board_row *co_board(void);
/* fw_setenv for n variables in ONE locked read-modify-write; "" deletes. Writes only if a value really changes;
 * verifies every other variable is untouched before writing and re-reads the env afterwards. 0, or < 0 (logged). */
int co_env_set(const char *const *names, const char *const *values, u32 n);
int co_env_set_sync(const char *const *names, const char *const *values, u32 n);
int co_env_set_pw_clear(const char *const *names, const char *const *values, u32 n, u32 keep_mac, u32 *kept);
/* the state of the env copies, read under the fw_printenv lock, nothing
 * written. 0, or < 0 (-errno: unreadable, e.g. both CRCs bad). active = the copy U-Boot 2011.12 boots with
 * (uenv_select_uboot); fw_env_copy = the one fw_printenv reads (they agree under uenv's write protocol). */
struct co_env_health {
	bool redundant, crc_ok[2], identical;      /* identical: both CRCs good and the two data areas equal */
	u8 flag[2];
	int active, fw_env_copy;
	u32 used, total;                           /* bytes of the active copy's data area in use (incl. the final NUL) / size */
};
int co_env_health(struct co_env_health *h);
const char *co_estop_boot(void);

/* ---- driver CLI ---- */
/* `onu <cmd>`: cmd is exactly the string the onu tool sends ("lanplvcg 0 "). Returns -1 (device/ioctl failure),
 * 0 (reply starts "errorcode=0"), 1 (any other reply). reply (>= GPON_CLI_BUF) receives the text. */
int co_onu_cli(const char *cmd, char *reply, u32 cap);
int co_optic_cli(const char *cmd, char *reply, u32 cap);
#ifndef CONFIG_ONU_SANDBOX
/* /dev/optic0 opened once (O_RDWR|O_CLOEXEC) for co_optic_cli and `config_onu boot`'s config_apply (optic_cal_apply_ex);
 * < 0 when it cannot be opened */
int co_optic_fd(void);
#endif

/* ---- processes (never a shell) ---- */
int co_run(const char *const argv[], int timeout_ms);       /* exit code 0..255, -1 on signal/timeout/exec error */
/* sfp_i2c -i<idx> -s <val>; not spawned (-1, logged) when the env it writes is an MTD this copy
 * may not write (the MTD rule above) */
int co_sfp_i2c_set(int idx, const char *val);
/* sfp_i2c -i<idx> -X <hex>: the field's bytes as hex digits — the byte-safe form (an argv string ends at
 * its first 0x00; the PLOAM password may hold one). Same gate, codes and debug line as co_sfp_i2c_set. */
int co_sfp_i2c_set_hex(int idx, const char *hex);

/* sfp_i2c -g: the GPON serial the stored EEPROM image holds (the A2 serial, else the A0 vendor serial) — its
 * stdout, the "nSerial=<serial>" line, captured into out (cap >= 2; "" when it printed nothing or could not be captured).
 * -g writes nothing (the env anchors are config_onu's: anchors_persist), so no MTD gate. Returns
 * the exit code, -1 not run / killed. */
int co_sfp_i2c_get(char *out, size_t cap);
/* a command's stdout captured (stdin /dev/null, stderr inherited, this tool's environment): its exit code, -1 on
 * a signal / time-out / exec error — `ubus call omcid …` (CO_UBUS_BIN) */
#define CO_UBUS_BIN "/bin/ubus"
int co_run_capture(const char *const argv[], char *out, size_t cap, int timeout_ms);
#define CO_ERR_MERGE PROC_STDOUT
int co_run_capture_err(const char *const argv[], char *out, size_t cap, int timeout_ms, int err);
/* config_onu boot: a boot script's child — stdin inherited, stdout / stderr PROC_INHERIT or PROC_NULL; co_run's codes */
int co_run_io(const char *const argv[], int timeout_ms, int out, int err);
/* SIGHUP to omcid `pid` (its reload without a reply; the sandbox build records "kill [-HUP] [<pid>]" in /cfg/stub.log and
 * signals nothing — the test's /proc is a plain directory, its pids are not real): 0 sent, < 0 not */
int co_omcid_hup(int pid);

/* ONE typed ioctl on /dev/onu0: the 12-byte exchange of gpon/gpon.h with the 7.5.1 id, data = the payload (len bytes in for a
 * setter, out for a getter). For the calls the text CLI cannot make byte-exact: FIO_GTC_SERIAL_NUMBER_SET/GET,
 * FIO_GTC_PASSWORD_SET/GET, FIO_PLOAM_STATE_GET. 0 = the driver answered errorcode 0; 1 = another errorcode; -1 = no driver
 * (no /dev/onu0) or the ioctl failed. Never logs the payload. Sandbox build: a file model of those shadows (co_sys.c). */
int co_onu_typed(u32 req, void *data, u32 len);

/* ---- files ---- */
int co_write_file(const char *path, const char *text);      /* atomic replace, like fopen("w")+fputs for readers */

#endif
