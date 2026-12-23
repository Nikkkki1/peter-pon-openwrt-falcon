/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_hold.h"
#include "co_knobs.h"
#include "co_pure.h"
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include "../common/omng_gpio.h"
#include "../common/omng_mac_home.h"   /* THE MAC rule and its resolver */
#include "../common/omng_cmdline.h"
#include "../common/omng_paths.h"
#include "../common/gpon_keys.h"   /* gk_lct_device, the LCT device rule omcid shares */
#include "../common/omng_board.h"
#include "../common/omng_soe.h"    /* the upstream grant scheme's starting point */
#include "../common/omng_host_lane.h"   /* the owner's choice of the router's lane, and its lanes */

#define ONU_BIN OMNG_BIN_ONU
#define RX_LOS_PARAM "/sys/module/mod_optic/parameters/rx_los_host_disable"
#define LAN_WD_PARAM "/sys/module/mod_onu/parameters/lan_traffic_wd_reboot"
#define LAN_POL_PARAM "/sys/module/mod_onu/parameters/lan_exc_policer"
#define SNPC_PARAM "/sys/module/mod_onu/parameters/sn_power_cycling"
#define HOST_SHP_PARAM "/sys/module/mod_onu/parameters/host_shaper"
#define PL_SWEEP_PARAM "/sys/module/mod_onu/parameters/pon_load_sweep"
#define PL_VIEW "/proc/driver/onu/pon_load"
#define SOE_PARAM "/sys/module/mod_onu/parameters/start_offset_mode"
#define USP_PARAM "/sys/module/mod_onu/parameters/us_pause"
#define PWL_PARAM "/sys/module/mod_onu/parameters/power_level"
#define PWL_KEY "gpon.onu.power_level"

static char g_kr[GPON_CLI_BUF];
/* RECONCILE (a Save & Apply, co_knobs_apply): a knob whose target can be read — the driver's getter, the module parameter —
 * is written, and logged, only when it differs from the wanted value. Off (the boot verbs `knobs` / `pins`): every knob is
 * written and logged as the boot scripts it replaces did, the same stream at the same place. */
static bool g_reconcile;

/* the unsigned number after `key=` in a CLI reply, or false */
static bool reply_u32(const char *reply, const char *key, u32 *v)
{
	const char *p = strstr(reply, key);
	u32 x = 0, i = 0;
	if (!p) return false;
	p += strlen(key);
	for (; p[i] >= '0' && p[i] <= '9' && i < 10; i++) x = x * 10u + (u32)(p[i] - '0');
	if (!i) return false;
	*v = x;
	return true;
}

/* ------------------------------------------------------------------------------------------------- small helpers */
static void uget(const char *key, char *out, size_t cap)
{
	co_uci_get(key, out, cap);
}

/* a file's text as `$(cat F)` gives it: trailing newlines stripped; false when it cannot be read */
static bool cat_file(const char *path, char *out, size_t cap)
{
	long n = io_read_file(path, out, cap - 1);
	if (n < 0) {
		out[0] = 0;
		return false;
	}
	out[n] = 0;
	while (n > 0 && out[n - 1] == '\n') out[--n] = 0;
	return true;
}

/* `echo "$v" > F 2>/dev/null`: false when the open or the write fails (a module parameter's set callback refusing it) */
static bool echo_to(const char *path, const char *v)
{
	char line[96];
	int l = snprintf(line, sizeof line, "%s\n", v);
	if (l <= 0 || (size_t)l >= sizeof line) return false;
	int fd = open(path, O_WRONLY | O_TRUNC | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0) return false;
	bool ok = io_write_all(fd, line, (size_t)l) == l;
	close(fd);
	return ok;
}

static bool exists(const char *path)
{
	return access(path, 0) == 0;
}

/* falcon_cut_f2 over `fw_printenv NAME`: the value up to its first '=' (lib/falcon.sh's `${2#*=}` then `${2%%=*}`) */
static void env_f2(const char *name, char *out, size_t cap)
{
	if (co_env_get(name, out, cap) != 0) {
		out[0] = 0;
		return;
	}
	char *eq = strchr(out, '=');
	if (eq) *eq = 0;
}

/* onu.sh's `onu()` wrapper: the verb through FIO_ONU_CLI; a reply whose first word is not exactly "errorcode=0" is logged as
 * `logger -s -p daemon.err -t "[onu]" "onu <args> failed: <reply>"` (args joined by single spaces, as "$*" prints them) */
static bool onu_sh(const char *args)
{
	char cmd[256], shown[256];
	snprintf(cmd, sizeof cmd, "%s ", args);
	int st = co_onu_cli(cmd, g_kr, sizeof g_kr);
	char first[32];
	u32 i = 0;
	while (g_kr[i] && g_kr[i] != ' ' && i < sizeof first - 1) { first[i] = g_kr[i]; i++; }
	first[i] = 0;
	if (st < 0 || !str_eq(first, "errorcode=0")) {
		strlcpy(shown, args, sizeof shown);
		co_logt_err("[onu]", "onu %s failed: %s", shown, g_kr);
		return false;
	}
	return true;
}

/* ------------------------------------------------------------------------------------------------- sfp_pins, BY NAME */
struct pins {
	char tx[32], los[32], fault[32], moddef[32];
	bool tx_found, los_found, fault_found, moddef_found;
	const struct omng_board_row *board;
	u32 asc0_mode;                                  /* falcon_asc0_pin_mode: env asc0 read by the board's rule, 0..3 */
	bool console_on;                                /* the board's boot loader runs the serial console (omng_board.h) */
	char asc0[CO_V];                                /* env asc0 as read ("" = absent) */
};

static void restriction_list(struct pins *P, char *out, size_t cap)
{
	env_f2("asc0", P->asc0, sizeof P->asc0);
	P->asc0_mode = omng_board_asc0_mode(P->board, P->asc0);
	P->console_on = omng_board_console_on(P->board, P->asc0);
	static const char *const R[4] = { "ASC_RX ASC_TX", "ASC_RX", "ASC_TX", "" };
	strlcpy(out, R[P->asc0_mode & 3], cap);
}

static bool restricted(const char *list, const char *r)
{
	if (!r[0]) return false;
	for (const char *p = list; *p;) {
		while (*p == ' ') p++;
		const char *e = p;
		while (*e && *e != ' ') e++;
		if ((size_t)(e - p) == strlen(r) && !strncmp(p, r, (size_t)(e - p))) return true;
		p = e;
	}
	return false;
}

/* the board row's pin `name` (NULL: the row has none) */
static const struct omng_board_pin *board_pin(const struct omng_board_row *b, const char *name)
{
	for (u32 i = 0; b && i < b->npins; i++)
		if (str_eq(b->pins[i].name, name)) return &b->pins[i];
	return NULL;
}

static void read_pins(struct pins *P, const struct omng_board_row *board)
{
	char list[64], key[64], t[CO_V], name[CO_V], pin[CO_V], rs[CO_V];
	strlcpy(P->tx, "255", sizeof P->tx);           /* pin_cfg.sh start(): all pins disabled by default */
	strlcpy(P->los, "-1", sizeof P->los);
	strlcpy(P->fault, "255", sizeof P->fault);
	P->moddef[0] = 0;
	P->tx_found = P->los_found = P->fault_found = P->moddef_found = false;
	P->board = board;
	restriction_list(P, list, sizeof list);
	const struct omng_board_pin *bf = board_pin(board, "tx_fault"), *bm = board_pin(board, "mod_def");
	if (bf && !restricted(list, bf->restriction ? bf->restriction : "")) {
		strlcpy(P->fault, bf->pin, sizeof P->fault);
		P->fault_found = true;
	}
	if (bm && !restricted(list, bm->restriction ? bm->restriction : "")) {
		strlcpy(P->moddef, bm->pin, sizeof P->moddef);
		P->moddef_found = true;
	}
	for (u32 i = 0; i < 64; i++) {
		snprintf(key, sizeof key, "sfp_pins.@pin[%u]", i);
		if (co_uci_get(key, t, sizeof t) != 0) break;
		snprintf(key, sizeof key, "sfp_pins.@pin[%u].name", i);
		co_uci_get(key, name, sizeof name);
		snprintf(key, sizeof key, "sfp_pins.@pin[%u].pin", i);
		co_uci_get(key, pin, sizeof pin);
		snprintf(key, sizeof key, "sfp_pins.@pin[%u].restriction", i);
		co_uci_get(key, rs, sizeof rs);
		if (restricted(list, rs)) continue;
		if (str_eq(name, "tx_disable")) {
			strlcpy(P->tx, pin, sizeof P->tx);
			P->tx_found = true;
		} else if (str_eq(name, "los")) {
			strlcpy(P->los, pin, sizeof P->los);
			P->los_found = true;
		} else if (bf && str_eq(name, "tx_fault")) {
			strlcpy(P->fault, pin, sizeof P->fault);
			P->fault_found = true;
		} else if (bm && str_eq(name, "mod_def")) {
			strlcpy(P->moddef, pin, sizeof P->moddef);
			P->moddef_found = true;
		}
	}
	/* the board's restriction is the board's wiring (the pad IS the console's): it holds whatever an sfp_pins section says */
	if (bf && restricted(list, bf->restriction ? bf->restriction : "")) P->fault_found = false;
	if (bm && restricted(list, bm->restriction ? bm->restriction : "")) P->moddef_found = false;
	struct { char *pin; bool *found; const char *name, *none; } N[] = {       /* the four buffers are char[32] (struct pins) */
		{ P->tx, &P->tx_found, "tx_disable", "255" }, { P->los, &P->los_found, "los", "-1" },
		{ P->fault, &P->fault_found, "tx_fault", "255" }, { P->moddef, &P->moddef_found, "mod_def", "" },
	};
	for (u32 i = 0; i < ARRAY_LEN(N); i++) {
		u32 v;
		if (!*N[i].found || !co_digits(N[i].pin) || strlen(N[i].pin) > 9 || parse_u32_full(N[i].pin, 10, &v) != 0 ||
		    omng_board_has_pad(board, v))
			continue;
		if (!g_reconcile)
			co_logt("[pin_cfg]", "The %s pin GPIO %s does not exist on this module: it is not used.", N[i].name, N[i].pin);
		strlcpy(N[i].pin, N[i].none, sizeof P->tx);
		*N[i].found = false;
	}
}

/* ------------------------------------------------------------------------------------------------- GPIO 3: lan_link_mode */
static void pins_host(void)
{
	char v[CO_V], have[32];
	uget("gpon.onu.disable_rx_los_status", v, sizeof v);
	const char *want = gk_flag("gpon.onu.disable_rx_los_status", v) ? "1" : "0";
	if (!exists(RX_LOS_PARAM)) {
		co_logt("[lan_link_mode]", "%s absent: mod_optic is not loaded, or was built without the rx_los_host_disable "
			"parameter. GPIO 3 left alone.", RX_LOS_PARAM);
		return;
	}
	cat_file(RX_LOS_PARAM, have, sizeof have);
	if (str_eq(have, want)) return;
	co_logt("[lan_link_mode]", "host RX_LOS pin: %s -> %s (1 = LAN always enabled)", have, want);
	if (!echo_to(RX_LOS_PARAM, want)) {
		co_logt("[lan_link_mode]", "write to %s FAILED", RX_LOS_PARAM);
		return;
	}
	cat_file(RX_LOS_PARAM, have, sizeof have);
	if (!str_eq(have, want))
		co_logt("[lan_link_mode]", "read-back mismatch: wanted %s, %s reads %s", want, RX_LOS_PARAM, have);
}

/* ------------------------------------------------------------------------------------------------- the TX-disable pin */
static void pins_tx(const struct pins *P)
{
	char cmd[96];
	if (g_reconcile && co_digits(P->tx) && strlen(P->tx) <= 9) {
		u32 d, f, w, wf = 255;
		if (P->fault_found && co_digits(P->fault) && strlen(P->fault) <= 9 && parse_u32_full(P->fault, 10, &wf) != 0) wf = 255;
		if (co_optic_cli("optic_pin_cfg_get ", g_kr, sizeof g_kr) == 0 && reply_u32(g_kr, "tx_disable_pin=", &d) &&
		    reply_u32(g_kr, "tx_fault_pin=", &f) && parse_u32_full(P->tx, 10, &w) == 0 && d == w && f == wf)
			return;
	}
	/* a board whose row names tx_fault (the G-010S-A, Nokia's pin_cfg.sh: `optic_pin_cfg_set $tx_disable_pin
	 * $tx_fault_pin`) hands its pin; every other board the vendor's literal 255 */
	const char *fault = P->fault_found && co_digits(P->fault) && strlen(P->fault) <= 9 ? P->fault : "255";
	if (P->tx[0]) snprintf(cmd, sizeof cmd, "optic_pin_cfg_set %s %s ", P->tx, fault);
	else snprintf(cmd, sizeof cmd, "optic_pin_cfg_set %s ", fault);   /* the shell's unquoted empty $tx_disable_pin: no word */
	(void)co_optic_cli(cmd, g_kr, sizeof g_kr);
}

/* the G-010S-A's ASC0 pads (omng_board.h asc0_pin_mode; Nokia's pin_cfg.sh first line, `onu onu_asc0_pin_cfg_set
 * $((1 + asc0))`): mod_onu selects its DT pad state 1 + asc0 (1 "asc0": both pads the serial console · 2 func1 · 3 func2 ·
 * 4 func3: io32 a GPIO output low, io33 a GPIO input — falcon_huawei_ma5671a.dts). On this board io32 is the SFP's
 * module-present line and io33 its TX_DISABLE (Nokia's sfp_pins: mod_def 32 ASC_TX, tx_disable 33 ASC_RX; bin/serial "enable
 * serial and disable present pin"): with the console on (asc0 0) the router sees no module while the UART idles high, and the
 * router's TX_DISABLE reaches the console's input. Said once per boot. */
static void pins_asc0(const struct pins *P)
{
	char args[48];
	if (!P->board->asc0_pin_mode) return;
	snprintf(args, sizeof args, "onu_asc0_pin_cfg_set %u", 1u + P->asc0_mode);
	(void)onu_sh(args);
	if (P->console_on && !g_reconcile)
		co_logt("[pin_cfg]", "The serial console is on (U-Boot asc0%s%s). On this module it uses the SFP's module-present and "
			"TX_DISABLE pins (GPIO 32 and 33): the router may not see the module while it is on. Turn the TTL console off "
			"to give the pins back (a Save & Apply gives them back at once).", P->asc0[0] ? "=" : " not set", P->asc0);
}

/* forward: the sysfs helpers of the LOS half below */
static void gpio_sysfs_num(const char *pin, char *out, size_t cap);
static void gpio_set_low(const char *pin, const char *gnum);
static bool gpio_driven_low(const char *gnum, char *dir, size_t dcap, char *val, size_t vcap);

/* the module-present pin of a board whose row names mod_def (Nokia's pin_cfg.sh last line: `gpio_setup $mod_def_pin
 * low`, "module availability indication"); skipped by its restriction while the console holds the pad (asc0 0 / 2) */
static void pins_moddef(const struct pins *P)
{
	char gnum[16], dir[16], val[16];
	if (!P->moddef_found || !P->moddef[0]) return;
	if (!co_digits(P->moddef) || strlen(P->moddef) > 9) {
		co_logt("[pin_cfg]", "the sfp_pins mod_def pin is not a GPIO number (1 to 9 digits); nothing changed.");
		return;
	}
	gpio_sysfs_num(P->moddef, gnum, sizeof gnum);
	gpio_set_low(P->moddef, gnum);
	if (!gpio_driven_low(gnum, dir, sizeof dir, val, sizeof val))
		co_logt("[pin_cfg]", "module-present pin GPIO %s is not driven low (direction=%s value=%s): the router may not see "
			"the module", P->moddef, dir[0] ? dir : "-", val[0] ? val : "-");
}

/* ------------------------------------------------------------------------------------------------- GPIO 5: the LOS pin */
static bool gpio_driven_low(const char *gnum, char *dir, size_t dcap, char *val, size_t vcap)
{
	char p[64], al[8];
	dir[0] = val[0] = 0;
	if (!gnum[0]) return false;
	snprintf(p, sizeof p, "/sys/class/gpio/gpio%s/direction", gnum);
	if (!cat_file(p, dir, dcap)) return false;
	snprintf(p, sizeof p, "/sys/class/gpio/gpio%s/value", gnum);
	if (!cat_file(p, val, vcap)) return false;
	snprintf(p, sizeof p, "/sys/class/gpio/gpio%s/active_low", gnum);
	if (!cat_file(p, al, sizeof al)) al[0] = 0;     /* absent = 0 (the default; a sandbox may not model it) */
	return co_gpio_driven_low(dir, val, al);
}

static void gpio_sysfs_num(const char *pin, char *out, size_t cap)
{
	u32 v;
	long g = parse_u32_full(pin, 10, &v) ? -1 : omng_gpio_num(v);
	out[0] = 0;
	if (g >= 0)
		snprintf(out, cap, "%ld", g);
}

#ifndef CONFIG_ONU_SANDBOX
static void sysfs_echo(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	if (fd < 0) return;
	(void)io_write_all(fd, text, strlen(text));
	close(fd);
}
#endif

static void gpio_set_low(const char *pin, const char *gnum)
{
#ifdef CONFIG_ONU_SANDBOX
	char dbg[160];
	(void)gnum;
	snprintf(dbg, sizeof dbg, OMNG_BIN_GPIO_SETUP " %s low >/dev/null 2>&1", pin);
	co_dbg_exec("%s", dbg);
	const char *argv[] = { OMNG_BIN_GPIO_SETUP, pin, "low", NULL };
	co_dbg_fail(co_run(argv, 10000), "%s", dbg);
#else
	char p[64], t[24];
	(void)pin;
	if (!gnum[0]) return;
	snprintf(p, sizeof p, "/sys/class/gpio/gpio%s", gnum);
	if (access(p, F_OK) != 0) {
		snprintf(t, sizeof t, "%s\n", gnum);
		sysfs_echo("/sys/class/gpio/export", t);
	}
	snprintf(p, sizeof p, "/sys/class/gpio/gpio%s/direction", gnum);
	sysfs_echo(p, "low\n");
#endif
}

/* the log line of the LOS half: the caller's tag, or config_onu's own [config_onu] line (init / `disable`) */
#define LOSLOG(tag, ...) do { if (tag) co_logt(tag, __VA_ARGS__); else co_log(__VA_ARGS__); } while (0)

static void pins_los(const struct pins *P, const char *tag)
{
	char rx[CO_V], dbg[160], cmd[64], gnum[16];
	const char *pin = P->los;
	co_uci_get("gpon.onu.disable_rx_los_status", rx, sizeof rx);
	if (!P->los_found || !pin[0] || str_eq(pin, "-1")) return;
	if (!co_digits(pin) || strlen(pin) > 9) {
		LOSLOG(tag, "rx_los: the sfp_pins los pin is not a GPIO number (1 to 9 digits); nothing changed.");
		return;
	}
	/* get_cmd_output_int("onu onu_los_pin_cfg_get | cut -f 3 -d '='", 0): stock ran this popen directly (no
	 * debug line) and ignored the exit code */
	int st = co_onu_cli("onu_los_pin_cfg_get ", g_kr, sizeof g_kr);
	int c1 = st < 0 ? 0 : co_cut_atoi(g_kr, '=', 3);
	char dir[16], val[16];
	gpio_sysfs_num(pin, gnum, sizeof gnum);
	bool low = gpio_driven_low(gnum, dir, sizeof dir, val, sizeof val);
	bool en = gk_flag("gpon.onu.disable_rx_los_status", rx);
	if (en && (c1 != -1 || !low)) {
		LOSLOG(tag, "Disabling rx_los status ...");
		co_dbg_exec(ONU_BIN " onu_los_pin_cfg_set -1 >/dev/null 2>&1");
		co_dbg_fail(co_onu_cli("onu_los_pin_cfg_set -1 ", g_kr, sizeof g_kr) ? 1 : 0,
			    ONU_BIN " onu_los_pin_cfg_set -1 >/dev/null 2>&1");
		gpio_set_low(pin, gnum);
		if (!gpio_driven_low(gnum, dir, sizeof dir, val, sizeof val)) {
			if (gnum[0])
				LOSLOG(tag, "Disable rx_los status failed: GPIO %s (sysfs gpio%s) is not driven low (direction=%s value=%s); "
				       "disable_rx_los_status kept, retried at the next boot or Save & Apply", pin, gnum,
				       dir[0] ? dir : "-", val[0] ? val : "-");
			else
				LOSLOG(tag, "Disable rx_los status failed: no GPIO line answers to pin %s; disable_rx_los_status kept", pin);
		}
	} else if (!en && (c1 == -1 || low)) {   /* off — absent, '0' or any other text — is read as pins_host reads it */
		LOSLOG(tag, "Enabling rx_los status ...");
		snprintf(dbg, sizeof dbg, "echo %s > /sys/class/gpio/unexport 2>/dev/null", gnum[0] ? gnum : pin);
		co_dbg_exec("%s", dbg);
		int fd = gnum[0] ? open("/sys/class/gpio/unexport", O_WRONLY | O_CLOEXEC) : -1;   /* never O_CREAT */
		int wr = 1;
		if (fd >= 0) {
			char line[24];
			int l = snprintf(line, sizeof line, "%s\n", gnum);
			long w = (l > 0 && (size_t)l < sizeof line) ? io_write_all(fd, line, (size_t)l) : -EOVERFLOW;
			wr = co_unexport_done(w, l) ? 0 : 1;
			close(fd);
		}
		co_dbg_fail(wr, "%s", dbg);
		snprintf(dbg, sizeof dbg, "%s onu_los_pin_cfg_set %s >/dev/null 2>&1", ONU_BIN, pin);
		snprintf(cmd, sizeof cmd, "onu_los_pin_cfg_set %s ", pin);
		co_dbg_exec("%s", dbg);
		co_dbg_fail(co_onu_cli(cmd, g_kr, sizeof g_kr) ? 1 : 0, "%s", dbg);
		if (!co_uci_pkg_err("gpon")) {
			co_uci_delete("gpon.onu.disable_rx_los_status");
			co_uci_commit("gpon.onu");
		}
	}
	/* off with the line already following the fibre: nothing to do, and the stored option (absent, '0', any text) stays as it is */
}

void co_pins(unsigned what, const char *log_tag)
{
	struct pins P;
	if (what & (CO_PINS_TX | CO_PINS_LOS)) {
		read_pins(&P, co_board());
		if (what & CO_PINS_TX) {
			pins_asc0(&P);                      /* Nokia's pin_cfg.sh order — pads, TX pins, LOS, module-present */
			pins_tx(&P);
		}
		if (what & CO_PINS_LOS) pins_los(&P, log_tag);
		if (what & CO_PINS_TX) pins_moddef(&P);
	}
	if (what & CO_PINS_HOST) pins_host();     /* last: the replaced Save & Apply's order (co_knobs.h) */
}

#ifdef CONFIG_ONU_SANDBOX
int co_pins_verb(int argc, char **argv)
{
	unsigned what = 0;
	for (int i = 2; i < argc; i++) {
		if (str_eq(argv[i], "host")) what |= CO_PINS_HOST;
		else if (str_eq(argv[i], "tx")) what |= CO_PINS_TX;
		else if (str_eq(argv[i], "los")) what |= CO_PINS_LOS;
		else {
			dprintf(2, "config_onu pins: unknown part '%s' (host, tx, los)\n", argv[i]);
			return 2;
		}
	}
	co_pins(what ? what : CO_PINS_ALL, "[pin_cfg]");
	return 0;
}
#endif

/* ------------------------------------------------------------------------------------------------- onu.sh's three */
void co_knob_ignore_rx_loss(void)
{
	char v[CO_V];
	co_uci_get("gpon.onu.ignore_rx_loss", v, sizeof v);
	if (gk_flag("gpon.onu.ignore_rx_loss", v)) {
		if (!g_reconcile) co_log("Ignoring rx loss message ...");
		co_dbg_exec(ONU_BIN " onutms ignore_ploam_rx_loss_enable=1 > /dev/null");
		co_dbg_fail(co_onu_cli("onutms ignore_ploam_rx_loss_enable=1 ", g_kr, sizeof g_kr) ? 1 : 0,
			    ONU_BIN " onutms ignore_ploam_rx_loss_enable=1 > /dev/null");
	} else {
		if (!g_reconcile) co_log("Unignoring rx loss message ...");
		co_uci_delete("gpon.onu.ignore_rx_loss");
		co_uci_commit("gpon.onu");
		co_dbg_exec(ONU_BIN " onutms ignore_ploam_rx_loss_enable=0 > /dev/null");
		co_dbg_fail(co_onu_cli("onutms ignore_ploam_rx_loss_enable=0 ", g_kr, sizeof g_kr) ? 1 : 0,
			    ONU_BIN " onutms ignore_ploam_rx_loss_enable=0 > /dev/null");
	}
}

void co_knob_o1_watchdog(void)
{
	char opt[CO_V], cal[CO_V], why[CO_V + 64], args[48];
	int want = 0;
	uget("gpon.onu.o1_watchdog", opt, sizeof opt);
	env_f2("goi_calibrated", cal, sizeof cal);
	if (!gk_flag("gpon.onu.o1_watchdog", opt)) {
		snprintf(why, sizeof why, "gpon.onu.o1_watchdog is '%s'", opt[0] ? opt : "absent");
	} else if (str_eq(cal, "1")) {
		want = 1;
		strlcpy(why, "enabled, unit calibrated", sizeof why);
	} else {
		strlcpy(why, "enabled, but the unit is not calibrated (goi_calibrated)", sizeof why);
	}
	if (g_reconcile) {
		u32 en;                                     /* gtcwg: "errorcode=0 enable=%u" */
		if (co_onu_cli("gtc_watchdog_get ", g_kr, sizeof g_kr) == 0 && reply_u32(g_kr, "enable=", &en) &&
		    en == (u32)want)
			return;
	}
	snprintf(args, sizeof args, "gtc_watchdog_set %d", want);
	onu_sh(args);
	co_logt("[onu]", "GTC stuck-in-O1 watchdog %s: %s", want ? "ARMED" : "off", why);
}

void co_knob_lan_watchdog(void)
{
	char opt[CO_V], rb[32];
	uget("gpon.onu.lan_watchdog", opt, sizeof opt);
	const char *want = gk_flag("gpon.onu.lan_watchdog", opt) ? "1" : "0";
	if (!exists(LAN_WD_PARAM)) {
		co_logt("[onu]", "LAN traffic watchdog: %s absent (mod_onu not loaded, or a driver "
			"without this setting); left alone", LAN_WD_PARAM);
		return;
	}
	if (g_reconcile) {
		cat_file(LAN_WD_PARAM, rb, sizeof rb);
		const char *cur = str_eq(rb, "Y") || str_eq(rb, "1") ? "1" : str_eq(rb, "N") || str_eq(rb, "0") ? "0" : "?";
		if (str_eq(cur, want)) return;
	}
	(void)echo_to(LAN_WD_PARAM, want);
	cat_file(LAN_WD_PARAM, rb, sizeof rb);
	const char *have = str_eq(rb, "Y") || str_eq(rb, "1") ? "1" : str_eq(rb, "N") || str_eq(rb, "0") ? "0" : "?";
	if (!str_eq(have, want)) {
		co_logt("[onu]", "LAN traffic watchdog: wrote %s to %s but it reads '%s'", want, LAN_WD_PARAM, have);
		return;
	}
	co_logt("[onu]", "LAN traffic watchdog reboot %s: gpon.onu.lan_watchdog is '%s'",
		want[0] == '1' ? "ARMED" : "off (detections are only logged)", opt[0] ? opt : "absent");
}

void co_knob_lan_policer(void)
{
	char on[CO_V], cir[CO_V], cbs[CO_V], want[CO_V * 2 + 2], have[CO_V];
	uget("gpon.onu.lan_policer", on, sizeof on);
	uget("gpon.onu.lan_policer_cir", cir, sizeof cir);
	uget("gpon.onu.lan_policer_cbs", cbs, sizeof cbs);
	if (gk_flag("gpon.onu.lan_policer", on)) snprintf(want, sizeof want, "%s,%s", cir[0] ? cir : "8000000", cbs[0] ? cbs : "240000");
	else strlcpy(want, "off", sizeof want);
	if (!exists(LAN_POL_PARAM)) {
		co_logt("[onu]", "LAN policer: %s absent (mod_onu not loaded, or a driver without this "
			"setting); left alone", LAN_POL_PARAM);
		return;
	}
	if (g_reconcile && cat_file(LAN_POL_PARAM, have, sizeof have) && str_eq(have, want)) return;
	if (!echo_to(LAN_POL_PARAM, want)) {
		co_logt("[onu]", "LAN policer: mod_onu refused '%s' (cir 3..312500000, cbs 1..1048575; dmesg has the rest)", want);
		return;
	}
	cat_file(LAN_POL_PARAM, have, sizeof have);
	if (!str_eq(have, want)) {
		co_logt("[onu]", "LAN policer: wrote '%s' to %s but it reads '%s'", want, LAN_POL_PARAM, have);
		return;
	}
	if (str_eq(want, "off"))
		co_logt("[onu]", "LAN policer off (the path to the CPU is not policed): gpon.onu.lan_policer is '%s'",
			on[0] ? on : "absent");
	else
		co_logt("[onu]", "LAN policer on, %s: gpon.onu.lan_policer is '%s'", want, on[0] ? on : "absent");
}

static const char *param_bool(const char *rb)
{
	return str_eq(rb, "Y") || str_eq(rb, "1") ? "1" : str_eq(rb, "N") || str_eq(rb, "0") ? "0" : "?";
}

void co_knob_sn_power_cycling(void)
{
	char opt[CO_V], rb[32];
	uget("gpon.onu.sn_power_cycling", opt, sizeof opt);
	const char *want = gk_flag("gpon.onu.sn_power_cycling", opt) ? "1" : "0";
	if (!exists(SNPC_PARAM)) {
		co_logt("[onu]", "Discovery power stepping: %s absent (mod_onu not loaded, or a driver without this setting); "
			"left alone", SNPC_PARAM);
		return;
	}
	if (g_reconcile) {
		cat_file(SNPC_PARAM, rb, sizeof rb);
		if (str_eq(param_bool(rb), want)) return;
	}
	(void)echo_to(SNPC_PARAM, want);
	cat_file(SNPC_PARAM, rb, sizeof rb);
	const char *have = param_bool(rb);
	if (!str_eq(have, want)) {
		co_logt("[onu]", "Discovery power stepping: wrote %s to %s but it reads '%s'", want, SNPC_PARAM, have);
		return;
	}
	co_logt("[onu]", "Discovery power stepping %s: gpon.onu.sn_power_cycling is '%s'",
		want[0] == '1' ? "on (until the OLT assigns an ONU-ID the launch power steps full, -3 dB, -6 dB)" : "off",
		opt[0] ? opt : "absent");
}

static unsigned host_shaper_opt(const char *key, unsigned def, const char *unit)
{
	char v[CO_V], why[192];
	uget(key, v, sizeof v);
	if (!v[0]) return def;
	if (gk_check(key, v, NULL, NULL, why, sizeof why) != GK_OK) {
		co_logt("[onu]", "Host path limit: %s; %u %s is used instead", why, def, unit);
		return def;
	}
	return (unsigned)co_atoi(v);
}

void co_knob_host_shaper(void)
{
	char on[CO_V], want[48], have[48];
	unsigned kbps = 0, bytes = 0;
	uget("gpon.onu.host_shaper", on, sizeof on);
	if (gk_flag("gpon.onu.host_shaper", on)) {
		kbps = host_shaper_opt("gpon.onu.host_shaper_rate", 512u, "kbit/s");
		bytes = host_shaper_opt("gpon.onu.host_shaper_burst", 2048u, "bytes");
		snprintf(want, sizeof want, "%u,%u", kbps * 125u, bytes);
	} else {
		strlcpy(want, "off", sizeof want);
	}
	if (!exists(HOST_SHP_PARAM)) {
		co_logt("[onu]", "Host path limit: %s absent (mod_onu not loaded, or a driver without this setting); left alone",
			HOST_SHP_PARAM);
		return;
	}
	if (g_reconcile && cat_file(HOST_SHP_PARAM, have, sizeof have) && str_eq(have, want)) return;
	if (!echo_to(HOST_SHP_PARAM, want)) {
		co_logt("[onu]", "Host path limit: mod_onu refused '%s' (dmesg has the reason)", want);
		return;
	}
	cat_file(HOST_SHP_PARAM, have, sizeof have);
	if (!str_eq(have, want)) {
		co_logt("[onu]", "Host path limit: wrote '%s' to %s but it reads '%s'", want, HOST_SHP_PARAM, have);
		return;
	}
	if (str_eq(want, "off"))
		co_logt("[onu]", "Host path limit off (what the OLT sends the module's own IP host is not limited): "
			"gpon.onu.host_shaper is '%s'", on[0] ? on : "absent");
	else
		co_logt("[onu]", "Host path limit on, %u kbit/s, burst %u bytes: gpon.onu.host_shaper is '1'", kbps, bytes);
}

static bool pl_sweep_state(u32 *mode, u32 *latched)
{
	char b[2048];
	u32 ver = 0;
	return cat_file(PL_VIEW, b, sizeof b) && reply_u32(b, "pon_load_version=", &ver) && ver == 2u &&
	       reply_u32(b, "sweep_mode=", mode) && reply_u32(b, "sweep_latched=", latched);
}

void co_knob_pon_load_sweep(void)
{
	char opt[CO_V];
	u32 mode = 0, latched = 0;
	uget("gpon.onu.pon_load_sweep", opt, sizeof opt);
	const bool on = gk_flag("gpon.onu.pon_load_sweep", opt);
	const char *shown = opt[0] ? opt : "absent";
	if (!exists(PL_SWEEP_PARAM)) {
		if (on)
			co_logt("[onu]", "Whole-fibre measurement: %s absent (mod_onu not loaded, or a driver without it); left alone",
				PL_SWEEP_PARAM);
		return;
	}
	if (!pl_sweep_state(&mode, &latched)) {
		co_logt("[onu]", "Whole-fibre measurement: %s cannot be read; left alone", PL_VIEW);
		return;
	}
	if (on && latched) {
		co_logt("[onu]", "Whole-fibre measurement stays off: its safety check switched it off. To measure again, switch "
			"gpon.onu.pon_load_sweep off and on again");
		return;
	}
	if (g_reconcile && mode == (on ? 1u : 0u)) return;
	if (!echo_to(PL_SWEEP_PARAM, on ? "1" : "0")) {
		co_logt("[onu]", "Whole-fibre measurement: mod_onu refused '%s' (dmesg has the reason)", on ? "1" : "0");
		return;
	}
	if (!pl_sweep_state(&mode, &latched) || mode != (on ? 1u : 0u)) {
		co_logt("[onu]", "Whole-fibre measurement: wrote %s to %s but the driver reads sweep_mode=%u sweep_latched=%u",
			on ? "1" : "0", PL_SWEEP_PARAM, mode, latched);
		return;
	}
	co_logt("[onu]", "Whole-fibre measurement %s: gpon.onu.pon_load_sweep is '%s'", on ? "on" : "off", shown);
}

void co_knob_us_pause(void)
{
	char opt[CO_V], have[16] = "";
	uget(OMNG_HOST_US_PAUSE_KEY, opt, sizeof opt);
	const char *want = omng_us_pause_word(omng_us_pause_parse(opt));
	if (!exists(USP_PARAM))
		return;
	if (g_reconcile && cat_file(USP_PARAM, have, sizeof have) && str_eq(have, want)) return;
	if (!echo_to(USP_PARAM, want)) {
		co_logt("[onu]", "Upstream pause: mod_onu refused '%s' (dmesg has the reason)", want);
		return;
	}
	if (!cat_file(USP_PARAM, have, sizeof have) || !str_eq(have, want)) {
		co_logt("[onu]", "Upstream pause: wrote %s to %s but it reads '%s'", want, USP_PARAM, have);
		return;
	}
	co_logt("[onu]", "Upstream pause %s: gpon.onu.us_pause is '%s'", want, opt[0] ? opt : "absent");
}

#define LINE_PARAM OMNG_PON_LINE_PARAM
#define LINE_KEY "gpon.onu.line"
void co_knob_line(void)
{
	const struct gpon_key *row = gk_row(LINE_KEY);
	char opt[CO_V], want[16] = "", have[32], why[160];
	const bool held = co_line_held();               /* down whatever the settings say (co_hold.h) */
	uget(LINE_KEY, opt, sizeof opt);
	if (held) strlcpy(opt, "off", sizeof opt);
	if (opt[0] && !gk_enum_word(LINE_KEY, opt, want, sizeof want)) {
		gk_refused_words(LINE_KEY, why, sizeof why);
		co_logt("[onu]", "PON line: gpon.onu.line is refused (%s); the default is used", why);
		want[0] = 0;
	}
	if (!want[0] && (!row || !gk_def_value(row, want, sizeof want))) {
		co_logt("[onu]", "PON line: the option table has no default for gpon.onu.line; left alone");
		return;
	}
	if (!exists(LINE_PARAM)) {
		if (str_eq(want, "off"))
			co_logt("[onu]", "PON line: %s absent (a driver without this setting); the line is not taken down", LINE_PARAM);
		return;
	}
	if (g_reconcile && cat_file(LINE_PARAM, have, sizeof have) && str_eq(have, want)) return;
	if (!g_reconcile && str_eq(want, "on") && cat_file(LINE_PARAM, have, sizeof have) && str_eq(have, "on"))
		return;                                 /* the boot with the default: nothing to write, nothing to say */
	if (!echo_to(LINE_PARAM, want)) {
		co_logt_err("[onu]", "PON line: mod_onu refused '%s' (dmesg has the reason)", want);
		return;
	}
	if (!cat_file(LINE_PARAM, have, sizeof have) || !str_eq(have, want)) {
		co_logt_err("[onu]", "PON line: wrote '%s' to %s but it reads '%s'", want, LINE_PARAM, have);
		return;
	}
	if (held) {
		co_logt("[onu]", "PON line held down: %s", co_hold_get(NULL) ? "the GPON settings are not in force" :
			"the delay before registering runs");
		if (!co_line_held()) co_knob_line();    /* let go since it was asked above */
		return;
	}
	co_logt("[onu]", "PON line %s: gpon.onu.line is '%s'",
		str_eq(want, "off") ? "taken down (as if the fibre were unplugged; no service until it is on again)" : "on",
		opt[0] ? opt : "absent");
}

/* the boot step's I/O (common/omng_soe.h omng_soe_apply_start) */
static bool soe_write(void *u, const char *path, const char *v) { (void)u; return echo_to(path, v); }
static bool soe_read(void *u, const char *path, char *out, u32 cap) { (void)u; return cat_file(path, out, cap); }
static void soe_sleep(void *u, u32 ms) { (void)u; usleep(ms * 1000u); }

static void soe_start(void)
{
	char learn[CO_V], text[OMNG_SOE_REC_MAX], kline[64], kept[5] = "", why[160];
	struct omng_soe_rec rec;
	struct omng_soe_choice ch;
	static const struct omng_soe_io io = { NULL, soe_write, soe_read, soe_sleep };
	int rc;
	uget("gpon.onu.start_offset_learn", learn, sizeof learn);
	if (!cat_file(OMNG_SOE_REC_PATH, text, sizeof text) || !omng_soe_rec_parse(text, &rec))
		memset(&rec, 0, sizeof rec);
	if (cat_file(OMNG_SOE_KEPT_PATH, kline, sizeof kline))
		(void)omng_soe_kept_maker(kline, kept);
	omng_soe_choose("", gk_flag("gpon.onu.start_offset_learn", learn), &rec, kept, &ch);
	if (ch.start < 0)
		return;
	rc = omng_soe_apply_start(&io, SOE_PARAM, "/proc/driver/onu/gtc_alarm", ch.start, 3000u, why, sizeof why);
	co_logt("[onu]", "Start offset: %s — %s", ch.why, why);
	(void)rc;
}

void co_knob_start_offset(void)
{
	const struct gpon_key *row = gk_row("gpon.onu.start_offset");
	char opt[CO_V], want[16] = "", have[32], why[160];
	uget("gpon.onu.start_offset", opt, sizeof opt);
	if (opt[0] && !gk_enum_word("gpon.onu.start_offset", opt, want, sizeof want)) {
		gk_refused_words("gpon.onu.start_offset", why, sizeof why);
		co_logt("[onu]", "Start offset: gpon.onu.start_offset is refused (%s); the default is used", why);
		want[0] = 0;
	}
	if (!want[0] && (!row || !gk_def_value(row, want, sizeof want))) {
		co_logt("[onu]", "Start offset: the option table has no default for gpon.onu.start_offset; left alone");
		return;
	}
	if (!exists(SOE_PARAM)) {
		co_logt("[onu]", "Start offset: %s absent (mod_onu not loaded, or a driver without this setting); left alone",
			SOE_PARAM);
		return;
	}
	/* THE STARTING POINT, at boot only (a Save & Apply changes the mode, never re-applies a start) — the
	 * owner's setting, else the hint / the maker's default the record holds (common/omng_soe.h, the one precedence), applied
	 * before ranging through this same knob, then `auto` at once */
	if (!g_reconcile && !opt[0] && str_eq(want, "auto"))
		soe_start();
	if (g_reconcile && cat_file(SOE_PARAM, have, sizeof have) && str_eq(have, want)) return;
	if (!echo_to(SOE_PARAM, want)) {
		co_logt("[onu]", "Start offset: mod_onu refused '%s' (dmesg has the reason)", want);
		return;
	}
	cat_file(SOE_PARAM, have, sizeof have);
	if (!str_eq(have, want)) {
		co_logt("[onu]", "Start offset: wrote '%s' to %s but it reads '%s'", want, SOE_PARAM, have);
		return;
	}
	co_logt("[onu]", "Start offset %s: gpon.onu.start_offset is '%s'", want, opt[0] ? opt : "absent");
}

void co_knob_power_level(void)
{
	const struct gpon_key *row = gk_row(PWL_KEY);
	char opt[CO_V], want[16] = "", have[32], why[160];
	uget(PWL_KEY, opt, sizeof opt);
	if (opt[0] && !gk_enum_word(PWL_KEY, opt, want, sizeof want)) {
		gk_refused_words(PWL_KEY, why, sizeof why);
		co_logt("[onu]", "Transmit power level: gpon.onu.power_level is refused (%s); the default is used", why);
		want[0] = 0;
	}
	if (!want[0] && (!row || !gk_def_value(row, want, sizeof want))) {
		co_logt("[onu]", "Transmit power level: the option table has no default for gpon.onu.power_level; left alone");
		return;
	}
	if (!exists(PWL_PARAM))
		return;
	if (g_reconcile && cat_file(PWL_PARAM, have, sizeof have) && str_eq(have, want)) return;
	if (!echo_to(PWL_PARAM, want)) {
		co_logt("[onu]", "Transmit power level: mod_onu refused '%s' (dmesg has the reason)", want);
		return;
	}
	if (!cat_file(PWL_PARAM, have, sizeof have) || !str_eq(have, want)) {
		co_logt("[onu]", "Transmit power level: wrote '%s' to %s but it reads '%s'", want, PWL_PARAM, have);
		return;
	}
	co_logt("[onu]", "Transmit power level %s: gpon.onu.power_level is '%s'",
		str_eq(want, "normal") ? "normal (the OLT's power-level requests are not applied)" : "as the OLT requests",
		opt[0] ? opt : "absent");
}

/* THE LINK TO THE ROUTER: LAN port 0's lane = the lane of the owner's choice gpon.onu.host_link (src/common/omng_host_lane.h,
 * its one home). The boot's lan step programs it (boot/cb_steps.c cb_step_lan); a Save & Apply programs it again here when the
 * port holds another lane — every other field of the port's record as the driver holds it (its enable bit, the frame size omcid
 * set, the clock delays, the polarity), so only the lane changes. The driver takes the port down and brings the new lane up at
 * once (lan_port_cfg_set: the set-up of an enabled port). A port not configured yet (mode 0: before the boot's lan step) is left
 * to that step. Then the EEPROM monitor reads the choice again (`ubus call omci_ngd sfp_reload`, the reload an sfp_eeprom
 * commit runs), so the nominal bit rate the router reads follows the same choice. A change of this option is a trial of the
 * settings journal (the option table's judge `host`): if the owner does not keep it, it reverts by itself, and the revert's
 * commit runs this knob again, which programs the lane back. */
/* the value after " KEY=" in a CLI reply (a leading '-' allowed), or false */
static bool reply_s32(const char *reply, const char *key, s32 *v)
{
	char k[40];
	snprintf(k, sizeof k, " %s=", key);
	const char *p = strstr(reply, k);
	if (!p) return false;
	p += strlen(k);
	bool neg = *p == '-';
	if (neg) p++;
	u32 x = 0, i = 0;
	for (; p[i] >= '0' && p[i] <= '9' && i < 10; i++) x = x * 10u + (u32)(p[i] - '0');
	if (!i) return false;
	*v = neg ? -(s32)x : (s32)x;
	return true;
}

void co_knob_host_link(void)
{
	static const char *const F[] = { "enable", "mdio_dev_addr", "gmux_mode", "mode", "duplex_mode", "flow_control_mode",
		"speed_mode", "tx_clk_dly", "rx_clk_dly", "max_frame_size", "lpi_enable", "autoneg_mode", "invtx", "invrx" };
	enum { EN, MDIO, GMUX, MODE, DUPLEX, FLOW, SPEED, TXD, RXD, MFS, LPI, ANEG, INVTX, INVRX, NF };
	char opt[CO_V], cmd[192];
	s32 f[NF];
	uget(OMNG_HOST_LINK_KEY, opt, sizeof opt);
	int ch = omng_host_link_parse(opt);
	if (ch < 0) {
		co_logt("[lan]", "The link speed to the router is set to '%s', which is not auto, 1g or 2g5: the module uses automatic.",
			opt);
		ch = OMNG_HL_AUTO;
	}
	char usp[CO_V];
	uget(OMNG_HOST_US_PAUSE_KEY, usp, sizeof usp);
	const struct omng_host_lane *l = omng_host_lane(ch, omng_us_pause_parse(usp) != OMNG_USP_OFF);   /* its flow word: us_pause's */
	co_dbg_exec(ONU_BIN " lanpcg 0 2>/dev/null");
	int st = co_onu_cli("lanpcg 0 ", g_kr, sizeof g_kr);
	co_dbg_fail(st ? 1 : 0, ONU_BIN " lanpcg 0 2>/dev/null");
	if (st) return;                                 /* the driver did not answer (said above in debug): nothing to compare */
	bool ok = true;
	for (u32 i = 0; ok && i < NF; i++) ok = reply_s32(g_kr, F[i], &f[i]);
	if (!ok) {                                      /* a driver without the record's fields: left as it is */
		co_dbg_fail(1, ONU_BIN " lanpcg 0: no port configuration in '%s'", g_kr);
		return;
	}
	if (f[MODE] == 0) return;                       /* not configured yet: the boot's lan step programs it */
	if ((u32)f[GMUX] == l->gmux && (u32)f[MODE] == l->mode && (u32)f[DUPLEX] == l->duplex && (u32)f[FLOW] == l->flow &&
	    (u32)f[SPEED] == l->speed && (u32)f[ANEG] == l->aneg)
		return;
	snprintf(cmd, sizeof cmd, "lanpcs 0 %d %d %u %u %u %u %u %d %d %d %d %u %d %d ", (int)f[EN], (int)f[MDIO], l->gmux, l->mode,
		 l->duplex, l->flow, l->speed, (int)f[TXD], (int)f[RXD], (int)f[MFS], (int)f[LPI], l->aneg, (int)f[INVTX],
		 (int)f[INVRX]);
	co_dbg_exec(ONU_BIN " %s>/dev/null 2>&1", cmd);
	st = co_onu_cli(cmd, g_kr, sizeof g_kr);
	co_dbg_fail(st ? 1 : 0, ONU_BIN " %s>/dev/null 2>&1", cmd);
	if (st) {
		co_logt_err("[lan]", "The link to the router could not be set to %s: the driver answered %s", omng_host_link_word(ch),
			    g_kr);
		return;
	}
	co_logt("[lan]", "The link to the router is set to %s (gpon.onu.host_link is '%s'): LAN port 0 now runs gmux / mode %s, "
		"duplex / flow / speed %s, autoneg %s.", omng_host_link_word(ch), opt[0] ? opt : "absent", l->mux_words, l->mode_words,
		l->aneg_words);
	static const char *const ub[] = { CO_UBUS_BIN, "call", "omci_ngd", "sfp_reload", NULL };
	static char out[256];
	co_dbg_exec(CO_UBUS_BIN " call omci_ngd sfp_reload");
	co_dbg_fail(co_run_capture(ub, out, sizeof out, 10000), CO_UBUS_BIN " call omci_ngd sfp_reload");
}

void co_knobs_onu_boot(void)
{
	co_knob_o1_watchdog();
	co_knob_lan_watchdog();
	co_knob_lan_policer();
	co_knob_sn_power_cycling();
	co_knob_power_level();
	co_knob_host_shaper();
	co_knob_pon_load_sweep();
	co_knob_start_offset();
	co_knob_us_pause();
	co_knob_line();
}

/* ------------------------------------------------------------------------------------------------- the LCT port */
void co_knob_lct_vlan(void)
{
	char vlan[CO_V], vid[CO_V], dbg[128], cmd[64];
	co_uci_get("network.lct.vlan", vlan, sizeof vlan);
	co_uci_get("network.lct.vlan_id", vid, sizeof vid);
	int te = gk_flag("network.lct.vlan", vlan) ? 1 : 0;
	int tv = (te && vid[0]) ? co_atoi(vid) : 0;
	int ce = -1, cv = -1;
	co_dbg_exec(ONU_BIN " lanplvcg 0 2>/dev/null");
	int st = co_onu_cli("lanplvcg 0 ", g_kr, sizeof g_kr);
	co_dbg_fail(st ? 1 : 0, ONU_BIN " lanplvcg 0 2>/dev/null");
	if (st == 0) {
		const char *p = strstr(g_kr, "enable=");
		if (p) ce = co_atoi(p + 7);
		p = strstr(g_kr, "vlan=");
		if (p) cv = co_atoi(p + 5);
	}
	if (te != ce || (te && tv != cv)) {
		snprintf(dbg, sizeof dbg, "%s lanplvcs 0 %d %d >/dev/null 2>&1", ONU_BIN, te, tv);
		snprintf(cmd, sizeof cmd, "lanplvcs 0 %d %d ", te, tv);
		co_dbg_exec("%s", dbg);
		co_dbg_fail(co_onu_cli(cmd, g_kr, sizeof g_kr) ? 1 : 0, "%s", dbg);
		if (te) co_log("Setting LCT VLAN: %d.", tv);
		else co_log("Disabling LCT VLAN.");
	}
}

long co_cfg_get(void *u, const char *path, char *out, unsigned cap)
{
	(void)u;
	return co_uci_get(path, out, cap) == 0 ? (long)strlen(out) : -1;
}

void co_mac_pick(const char *iface, unsigned offset, const char *netdev, char *dev, size_t devcap, struct omng_mac_pick *r,
		 bool log_note)
{
	char eth[64], note[512];
	static char cmdline[4096];
	dev[0] = 0;
	if (netdev && *netdev)
		strlcpy(dev, netdev, devcap);
	else
		omng_mac_iface_netdev(co_cfg_get, NULL, iface, dev, devcap);
	if (!dev[0])
		strlcpy(dev, iface, devcap);                 /* no device named: the board's own name (lct0 / host) is iface's */
	if (io_read_file("/proc/cmdline", cmdline, sizeof cmdline) < 0)
		cmdline[0] = 0;
	(void)omng_cmdline_get(cmdline, "ethaddr", eth, sizeof eth);
	omng_mac_pick(co_cfg_get, NULL, iface, dev, eth, offset, r);
	if (log_note && omng_mac_pick_note(r, iface, dev, note, sizeof note))
		co_log("%s", note);
	explicit_bzero(eth, sizeof eth);
}

void co_lct_mac_pick(const char *arg, char *dev, size_t devcap, u8 mac[6], bool log_note)
{
	struct omng_mac_pick r;
	char nd[64] = "";
	if (arg && *arg)
		strlcpy(nd, arg, sizeof nd);
	else
		co_lct_device(nd, sizeof nd, false);        /* netifd's device, never one spelling of the configuration */
	co_mac_pick("lct", 2, nd[0] ? nd : "lct0", dev, devcap, &r, log_note);   /* falcon_mac_get: lct* -> 2 */
	memcpy(mac, r.mac, 6);
}

/* the six bytes of a `lanpmcg` reply: errorcode=0 pport=N mac_addr="d d d d d d" (decimal, the driver's own format) */
static bool lanpmcg_mac(const char *reply, u8 mac[6])
{
	if (!str_startswith(reply, "errorcode=0 ")) return false;
	const char *p = strstr(reply, "mac_addr=\"");
	if (!p) return false;
	p += 10;
	for (int i = 0; i < 6; i++) {
		u32 v = 0, k = 0;
		while (*p >= '0' && *p <= '9' && k < 4) { v = v * 10u + (u32)(*p++ - '0'); k++; }
		if (!k || v > 255) return false;
		mac[i] = (u8)v;
		if (i < 5 && *p++ != ' ') return false;
	}
	return *p == '"';
}

void co_lct_device(char *dev, size_t cap, bool at_boot)
{
	static char out[4096];
	char sec[32];
	dev[0] = 0;
	if (co_uci_get("network.lct", sec, sizeof sec) != 0) return;     /* no LCT interface configured: nothing to ask */
	const char *st[] = { "/bin/ubus", "-t", "5", "call", "network.interface.lct", "status", NULL };
	char nd[64] = "", cd[64] = "", ci[64] = "";
	if (!at_boot && co_run_capture(st, out, sizeof out, 10000) == 0) {
		const char *p = strstr(out, "\"device\": \"");
		if (p) {
			p += 11;
			size_t n = strcspn(p, "\"");
			if (p[n] == '"' && n > 0 && n < sizeof nd) {
				memcpy(nd, p, n);
				nd[n] = 0;
			}
		}
	}
	bool has_d = co_uci_get("network.lct.device", cd, sizeof cd) == 0, has_i = co_uci_get("network.lct.ifname", ci, sizeof ci) == 0;
	gk_lct_device(dev, cap, nd, has_d ? cd : NULL, has_i ? ci : NULL);   /* THE rule omcid's -g reads too (gpon_keys.c) */
}

bool co_lct_mac_target(struct co_lct_mac_target *t, bool at_boot)
{
	char lctname[64];
	memset(t, 0, sizeof *t);
	co_lct_device(lctname, sizeof lctname, at_boot);            /* netifd's device (see above) */
	strlcpy(t->port, str_startswith(lctname, "lct") ? lctname + 3 : lctname, sizeof t->port);
	if (!t->port[0]) {
		if (at_boot)
			co_logt_err("[onu]", "lct_mac_cfg_set: neither network.lct.device nor network.lct.ifname set - LAN_PORT "
				    "filter NOT set");     /* (lct.sh's own line: netifd named no device either) */
		return false;
	}
	if (!co_digits(t->port) || strlen(t->port) > 2) {
		if (at_boot)
			co_logt_err("[onu]", "lct_mac_cfg_set: the LCT port '%s' is not a LAN port number - LAN_PORT filter NOT set",
				    t->port);
		return false;
	}
	co_lct_mac_pick(lctname, t->dev, sizeof t->dev, t->mac, at_boot);
	omng_mac_fmt(t->mac, t->raw, false);
	return true;
}

/* the netdev's MAC: lct.sh's `[ "$(cat /sys/class/net/<dev>/address)" = "$raw" ] || ip link set dev <dev> address <raw>` */
static bool netdev_mac_set(const char *dev, const char *raw)
{
	char path[96], cur[32];
	snprintf(path, sizeof path, "/sys/class/net/%s/address", dev);
	if (cat_file(path, cur, sizeof cur) && str_eq(cur, raw)) return true;
	const char *argv[] = { "/sbin/ip", "link", "set", "dev", dev, "address", raw, NULL };
	if (co_run(argv, 10000) == 0) return true;
	co_logt_err("[onu]", "could not set the MAC address of %s", dev);
	return false;
}

bool co_lct_mac_apply(const struct co_lct_mac_target *t, bool announce)
{
	char args[160];
	u8 cur[6];
	bool ok = true;
	snprintf(args, sizeof args, "lanpmcg %s ", t->port);
	int st = co_onu_cli(args, g_kr, sizeof g_kr);
	if (!(st == 0 && lanpmcg_mac(g_kr, cur) && !memcmp(cur, t->mac, 6))) {
		snprintf(args, sizeof args, "lan_port_mac_cfg_set %s 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x 0x%02x", t->port, t->mac[0],
			 t->mac[1], t->mac[2], t->mac[3], t->mac[4], t->mac[5]);
		ok = onu_sh(args);
		if (announce) co_log("LCT MAC filter (LAN port %s) set to the LCT MAC %s.", t->port, t->raw);
	}
	return netdev_mac_set(t->dev, t->raw) && ok;
}

/* The host netdev (the PON side's IP host) gets its configured MAC before omcid starts: the driver gives a netdev none, omcid
 * reports this one to the OLT (IP host config data) and filters on it, and netifd, which sets the same one, starts after omcid.
 * Only a configured MAC, as netifd: with none configured the netdev stays as it is. */
bool co_host_mac_boot(void)
{
	struct omng_mac_pick r;
	char dev[64], raw[18];
	co_mac_pick("host", 0, NULL, dev, sizeof dev, &r, false);
	if (!omng_mac_configured(&r)) return true;
	omng_mac_fmt(r.mac, raw, false);
	return netdev_mac_set(dev, raw);
}

void co_knob_lct_mac(void)
{
	struct co_lct_mac_target t;
	if (co_lct_mac_target(&t, false)) (void)co_lct_mac_apply(&t, true);
}

/* ------------------------------------------------------------------------------------------------- the phase */
void co_knobs_apply(void)
{
	g_reconcile = true;
	co_knob_ignore_rx_loss();
	co_knobs_onu_boot();
	co_knob_host_link();
	co_pins(CO_PINS_ALL, "[pin_cfg]");
	co_knob_lct_mac();
	co_knob_lct_vlan();
}
