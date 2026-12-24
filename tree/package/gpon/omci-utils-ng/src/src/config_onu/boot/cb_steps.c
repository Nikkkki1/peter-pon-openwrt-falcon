/* SPDX-License-Identifier: GPL-2.0-only */
#include "cb.h"
#include "co_knobs.h"
#include "co_pure.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "../../common/omng_gpio.h"
#include "../../common/omng_board.h"
#include "co_goirec.h"
#include "../../common/omng_mac.h"
#include "../../common/omng_host_lane.h"   /* the owner's choice of the router's lane (gpon.onu.host_link) */
#include "../../common/omng_cmdline.h"
#include "../../common/gpon_keys.h"   /* THE validator (gk_check) and the bring-up's defaults */
#ifndef CONFIG_ONU_SANDBOX
#include "../../optic/optic_cal.h"
#include "../../goi_decode/gd.h"
#include "slog/slog.h"
#endif
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mount.h>

#define V_CAP 1024
static struct cb_cmd g_c;

static int spawn(struct cb_argv *a, int timeout_ms, int out, int err)
{
	return co_run_io(a->v, timeout_ms, out, err);
}

/* Only that is needed before the set-up, so without an open experiment no program is started: the rest of the step (the agent's
 * document, another module's kept records) is /etc/init.d/omci_agent's, behind the web server (`omng agent boot rest`). One
 * exception, once: a history an older firmware wrote is masked here, before anything can read it (its marker: agent.uc
 * history_clean_once) */
#define CB_AGENT_DIR "/etc/omci-ng/agent"
bool cb_agent_pending(void)
{
	return cb_exists(CB_AGENT_DIR "/open.json") ||
	       (cb_exists(CB_AGENT_DIR "/history.jsonl") && !cb_exists(CB_AGENT_DIR "/history.masked"));
}

int cb_step_agent(void)
{
	struct cb_argv a;
	if (!cb_agent_pending()) return 0;
	cb_argv_init(&a);
	cb_arg(&a, OMNG_PROGRAM_PATH);
	cb_arg(&a, "agent");
	cb_arg(&a, "boot");
	return spawn(&a, CB_T_TOOL, PROC_INHERIT, PROC_INHERIT) == 0 ? 0 : 1;
}

/* ================================================================================================= U  unaligned_action.sh */
int cb_step_unaligned(void)
{
	/* gpon_early runs before /etc/init.d/boot, which mounts this (and leaves it alone when it is mounted) */
	if (!cb_exists("/sys/kernel/debug/mips"))
		(void)mount("debugfs", "/sys/kernel/debug", "debugfs", MS_NOSUID | MS_NODEV | MS_NOEXEC | MS_NOATIME, NULL);
	(void)cb_echo_to("/dev/console", "MIPS: set unaligned_action to 'SHOW'");
	if (cb_echo_to("/sys/kernel/debug/mips/unaligned_action", "2") != 0) cb_fail();
	return cb_step_rc();
}

/* ================================================================================================= E0 sfp_eeprom_early */
/* [ -x sfp_i2c ] || return 0
 * config_load sfp_eeprom; config_get eeprom default eeprom 1
 * out=$(sfp_i2c -d yes -e $eeprom -P enable 2>&1); rc=$?
 * lvl=5; [ $rc -eq 0 ] || lvl=3
 * echo "<$lvl>sfp_eeprom_early: rc=$rc $(echo "$out" | tail -n 1)" > /dev/kmsg */
int cb_step_eeprom_early(void)
{
	static char out[16384], last[1024], line[1200];
	char ee[V_CAP];
	struct cb_argv a;
	if (!cb_exec_ok(CB_SFP_I2C)) return 0;
	cb_cfg("sfp_eeprom.default.eeprom", "1", ee, sizeof ee);
	cb_argv_init(&a);
	cb_arg(&a, CB_SFP_I2C);
	cb_arg(&a, "-d");
	cb_arg(&a, "yes");
	cb_arg(&a, "-e");
	cb_arg_split(&a, ee);
	cb_arg(&a, "-P");
	cb_arg(&a, "enable");
	int rc = co_run_capture_err(a.v, out, sizeof out, CB_T_SFP, CO_ERR_MERGE);   /* the shell's $? (128 + a signal) */
	cb_strip_nl(out);
	cb_last_line(out, last, sizeof last);
	snprintf(line, sizeof line, "<%d>sfp_eeprom_early: rc=%d %s", rc == 0 ? 5 : 3, rc, last);
	(void)cb_echo_to("/dev/kmsg", line);
	if (rc != 0) cb_fail();
	return cb_step_rc();
}

/* ================================================================================================= M  the system's model */
/* `stick_id --write-model` — the detected model (board × the EEPROM driver's census × the maker's marks) into
 * /tmp/sysinfo/model, OpenWrt's own place (`ubus call system board`, LuCI's Status, the login banner, the issue drafts). After E0,
 * whose census it reads; the device tree's model is the image's family name and stays there when nothing is detected. A failure
 * is logged by the child and costs nothing else. */
int cb_step_model(void)
{
	struct cb_argv a;
	if (!cb_exec_ok(CB_STICK_ID)) return 0;
	cb_argv_init(&a);
	cb_arg(&a, CB_STICK_ID);
	cb_arg(&a, "--write-model");
	(void)spawn(&a, 60000, PROC_INHERIT, PROC_INHERIT);
	return 0;
}

/* ================================================================================================= R  recover_goi.sh */
#define GOI_STAMP_PATH "/etc/optic/.goi_recovered"

static int touch_stamp(void)
{
	int fd = open(GOI_STAMP_PATH, O_WRONLY | O_CREAT | O_CLOEXEC, 0666);     /* touch */
	if (fd < 0) {
		dprintf(2, "touch: %s: %s\n", GOI_STAMP_PATH, strerror(errno));
		return 1;
	}
	close(fd);
	return 0;
}

static u8 g_rec[CO_GOIREC_REC_MAX];
static struct co_goirec g_gr;
static int recover_record(const struct omng_board_row *b)
{
	char dev[32], wb[256];
	strbuf why;
	sb_init(&why, wb, sizeof wb);
	co_logt("[recover_goi]", "Recovering goi_config from %s.", b->cal_part);
	long n = omng_board_cal_read(b, g_rec, sizeof g_rec, dev, sizeof dev);
	int r = CO_GOIREC_E_SIZE;
	if (n == -ENOENT) sb_puts(&why, "is not on this flash (no partition of that name)");
	else if (n == -EMSGSIZE) sb_printf(&why, "(%s) is not %u bytes", dev, b->cal_size);
	else if (n < 0) sb_printf(&why, "(%s) cannot be read: %s", dev, strerror((int)-n));
	else {
		struct co_goirec_fmt f = { b->cal_size, b->cal_store, b->cal_file, b->cal_dir };
		r = co_goirec_extract(&g_gr, g_rec, (u32)n, &f, &why);
	}
	if (r != CO_GOIREC_OK) {
		co_logt_err("[recover_goi]", "No laser calibration read: the calibration record %s %s. Nothing was written.",
			    b->cal_part, sb_str(&why));
		return 1;
	}
	for (u32 i = 0; i < CO_GOIREC_NFILES; i++) {
		char path[96];
		snprintf(path, sizeof path, "/%s", g_gr.f[i].path);
		int w = io_replace_file(path, g_gr.f[i].data, g_gr.f[i].size, (int)g_gr.f[i].mode);
		if (w) {
			co_logt_err("[recover_goi]", "The laser calibration from %s could not be written to %s: %s.", b->cal_part, path,
				    strerror(-w));
			return 1;
		}
	}
	if (touch_stamp()) return 1;
	co_logt("[recover_goi]", "Laser calibration read from %s%s.", b->cal_part,
		g_gr.vapd_built ? " (its APD table built from Tref and VAPD_bd_ref)" : "");
	return 0;
}

int cb_step_recover_goi(void)
{
	if (cb_exists(GOI_STAMP_PATH)) return 0;        /* both paths: extracted once (the env path's test, below, kept as it was) */
	const struct omng_board_row *b = co_board();
	if (b->cal_part) return recover_record(b);
	static const char pipeline[] =
		"goi_config=`fw_printenv goi_config 2>&-` || exit 1\n"
		"echo ${goi_config} | sed \"s/^goi_config=//\" | tr '@' '\\n' 2>/dev/null | uudecode -o /tmp/goi.tar.gz && "
		"tar zxf /tmp/goi.tar.gz -C / && rm -f /tmp/goi.tar.gz\n";
	struct cb_argv a;
	if (!cb_exists("/etc/fw_env.config") || cb_exists(GOI_STAMP_PATH)) return 0;
	co_logt("[recover_goi]", "Recovering goi_config from U-Boot.");
	cb_argv_init(&a);
	cb_arg(&a, "/bin/sh");
	cb_arg(&a, "-c");
	cb_arg(&a, pipeline);
	if (spawn(&a, CB_T_TOOL, PROC_INHERIT, PROC_INHERIT) != 0) return 1;
	return touch_stamp();
}


/* ================================================================================================= I  config_onu (start) */
/* start_service() { config_onu init } */
int cb_step_init(void)
{
	return co_cmd_init() ? 1 : 0;                   /* `config_onu init`'s exit code: 1 = the identity was refused */
}

/* ================================================================================================= O  optic.sh */
#ifndef CONFIG_ONU_SANDBOX
/* `optic config_apply`'s two streams (the optic applet's cal_err / cal_out): stderr goes where the script's went (procd); stdout
 * is the script's $result — kept, and echoed only by optic()'s failure rule */
static char g_cal[16384];
static size_t g_cal_n;
static void cal_err(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vdprintf(2, fmt, ap);
	va_end(ap);
}
static void cal_out(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	if (g_cal_n + 1 < sizeof g_cal) {
		int n = vsnprintf(g_cal + g_cal_n, sizeof g_cal - g_cal_n, fmt, ap);
		if (n > 0) g_cal_n = MIN(g_cal_n + (size_t)n, sizeof g_cal - 1);
	}
	va_end(ap);
}
#endif

#ifndef CONFIG_ONU_SANDBOX
static char g_norm_cfg[32 * 1024], g_norm_def[32 * 1024], g_norm_ovl[32 * 1024 + 4096], g_norm_brd[32 * 1024 + 2048];
static struct gd_norm g_norm;

static void norm_log(const char *prio, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void norm_log(const char *prio, const char *fmt, ...)
{
	char b[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	(void)slog_logger("goi_normalise", prio, b);
}

/* *def / *dlen = the goi_defaults text config_apply reads when nothing is added — the file plus the board's own values
 * (omng_board_goi_text: the G-010S-A's; none on every other board, *def NULL = read the file), and the normaliser's plan runs
 * on THAT text, so its transmit_power block lands after the board's and a calibration's own power targets still win */
static u32 goi_norm(const struct omng_board_row *board, const char **def, u32 *dlen)
{
	char kb[256];
	strbuf ks;
	u32 olen = 0;
	*def = NULL;
	*dlen = 0;
	long nc = io_read_file("/etc/config/goi_config", g_norm_cfg, sizeof g_norm_cfg);
	long nd = io_read_file("/etc/config/goi_defaults", g_norm_def, sizeof g_norm_def);
	u32 bl = nd >= 0 ? omng_board_goi_text(board, g_norm_def, (u32)nd, g_norm_brd, sizeof g_norm_brd) : 0;
	if (bl) { *def = g_norm_brd; *dlen = bl; }
	if (nc == -ENOENT) return 0;                    /* nothing to add: no calibration file */
	if (nc < 0 || nd < 0) {
		norm_log("daemon.err", "refused: cannot read %s: %s", nc < 0 ? "/etc/config/goi_config" : "/etc/config/goi_defaults",
			 strerror((int)-(nc < 0 ? nc : nd)));
		return 0;
	}
	gd_norm(g_norm_cfg, (u32)nc, bl ? g_norm_brd : g_norm_def, bl ? bl : (u32)nd, &g_norm, g_norm_ovl, sizeof g_norm_ovl, &olen);
	if (g_norm.verdict == GD_NORM_REFUSED) {
		norm_log("daemon.warning", "refused: %s%s%s; nothing changed, config_apply reads the files as they are", g_norm.why,
			 g_norm.why_key[0] ? " " : "", g_norm.why_key);
		return 0;
	}
	if (g_norm.verdict != GD_NORM_ADD) return 0;
	sb_init(&ks, kb, sizeof kb);
	for (u32 i = 0; i < g_norm.n; i++) {
		sb_putc(&ks, i ? ',' : ' ');
		sb_puts(&ks, g_norm.key[i]);
	}
	norm_log("daemon.notice", "added%s for config_apply (goi_config unchanged)", kb);
	return olen;
}
#endif

static void config_apply(void)
{
#ifdef CONFIG_ONU_SANDBOX
	cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);
	cb_word(&g_c, "config_apply");
	(void)cb_optic(&g_c);
#else
	int fd = co_optic_fd();
	if (fd < 0) {                                   /* what the optic program says, and $result stays "" */
		dprintf(2, "optic: cannot open /dev/optic0: %s (is the GPON driver loaded?)\n", strerror(-fd));
		cb_fail();
		return;
	}
	struct optic_cal_lines l = { cal_err, cal_out, false, { 0, 0, 0 }, true, NULL, 0, co_board() };
	const char *bdef;
	u32 blen;
	u32 olen = goi_norm(l.board, &bdef, &blen);
	if (olen) {
		l.def_text = g_norm_ovl;
		l.def_len = olen;
	} else if (bdef) {                              /* the board's values, nothing normalised */
		l.def_text = bdef;
		l.def_len = blen;
	}
	g_cal_n = 0;
	g_cal[0] = 0;
	if (optic_cal_apply_ex(fd, &l) != 0) cb_fail();  /* optic's exit code (the script ignored it; the step reports it) */
	cb_strip_nl(g_cal);
	if (cb_optic_failed(g_cal)) cb_out("optic config_apply failed: %s\n", g_cal);
#endif
}

int cb_step_optic(void)
{
	const char *b = cb_board();
	if (str_eq(b, "easy98000"))
		co_logt_err("[config_onu]", "board %s: the OMU module probe is not part of this image; BOSA mode is set as on "
			    "the SFP module", b);
	cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);
	cb_word(&g_c, "optic_mode_set");
	cb_word(&g_c, "2");
	(void)cb_optic(&g_c);
	config_apply();
	return cb_step_rc();
}

/* ================================================================================================= N  onu.sh */
static void ploam_config(void)
{
	static char raw[1024], sn[512], cfg[CO_V], cmdline[4096], eth[512];
	char want[CO_SN_TEXT_LEN];
	u8 w[8];
	struct cb_argv a;
	sn[0] = 0;
	if (co_uci_get("gpon.onu.nSerial", cfg, sizeof cfg) != 0) cfg[0] = 0;
	if (co_sn_config(cfg, want) == CO_ID_SET) strlcpy(sn, want, sizeof sn);   /* the configuration */
	explicit_bzero(cfg, sizeof cfg);
	if (!sn[0]) {
		cb_env_f2("nSerial", sn, sizeof sn);
		if (co_sn_boot_wire(sn, w)) sn[0] = 0;
	}
	for (int i = 0; i < 5 && !sn[0]; i++) {
		cb_argv_init(&a);
		cb_arg(&a, CB_SFP_I2C);
		cb_arg(&a, "-g");
		(void)co_run_capture_err(a.v, raw, sizeof raw, CB_T_SFP, PROC_NULL);     /* "" when it printed nothing / failed */
		cb_strip_nl(raw);
		cb_cut_f2(raw, sn, sizeof sn);
	}
	if (!sn[0]) cb_env_f2("nSerial", sn, sizeof sn);   /* onu.sh's fallback: the env's value, whatever it is */
	if (!sn[0]) {
		if (cb_read("/proc/cmdline", cmdline, sizeof cmdline) < 0) cmdline[0] = 0;
		(void)omng_cmdline_get(cmdline, "ethaddr", eth, sizeof eth);
		cb_serial_from_ethaddr(eth, sn, sizeof sn);
	}
	(void)cb_onu_lit("ploam_init", CB_ONU_LOG);
	co_logt("[onu]", "Using ploam serial number: %s", sn);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "gtcsns");
	cb_split(&g_c, sn);
	(void)cb_onu(&g_c, CB_ONU_LOG);
}

static void cb_opt(const char *key, char *out, size_t cap)
{
	char why[256];
	char dv[64];
	const char *def = gk_def_value(gk_row(key), dv, sizeof dv) ? dv : NULL;
	cb_cfg(key, NULL, out, cap);
	if (!out[0]) {
		if (def) strlcpy(out, def, cap);
		return;
	}
	if (gk_check(key, out, NULL, NULL, why, sizeof why) != GK_REFUSED || !def)
		return;
	co_logt_err("[config_onu]", "%s; this start-up uses %s instead, so the driver still gets every other value. Correct or "
		    "remove the option.", why, def);
	cb_refused(key, out, def, why);
	strlcpy(out, def, cap);
}

static void gtc_config(void)
{
	static const char *const GTC[8] = { "gpon.gtc.dlos_enable", "gpon.gtc.dlos_inversion", "gpon.gtc.dlos_window_size",
		"gpon.gtc.dlos_trigger_threshold", "gpon.gtc.laser_gap", "gpon.gtc.laser_offset", "gpon.gtc.laser_en_end_ext",
		"gpon.gtc.laser_en_start_ext" };
	static const char *const PLOAM[7] = { "gpon.ploam.rogue_msg_id_upstream_reset", "gpon.ploam.rogue_msg_repeat_upstream_reset",
		"gpon.ploam.rogue_msg_id_device_reset", "gpon.ploam.rogue_msg_repeat_device_reset", "gpon.ploam.rogue_msg_enable",
		"gpon.ploam.ploam_timeout_1", "gpon.ploam.ploam_timeout_2" };
	static char gv[8][V_CAP], pv[7][V_CAP], psm_mode[V_CAP], pw_env[V_CAP], pw_uci[V_CAP], pw_raw[V_CAP], pw_fmt[64];
	static char pw_cfg[CO_PW_WORDS_LEN];
	u8 pwb[CO_PLOAM_LEN];
	const char *g[8], *p[7];
	for (int i = 0; i < 8; i++) {
		cb_opt(GTC[i], gv[i], sizeof gv[i]);
		g[i] = gv[i];
	}
	cb_opt("gpon.gtc.psm_mode", psm_mode, sizeof psm_mode);
	/* the configured password first (raw: a space at either end is a character of it) */
	if (co_uci_get_raw("gpon.onu.ploam_password", pw_raw, sizeof pw_raw) != 0) pw_raw[0] = 0;
	if (co_uci_get("gpon.onu.ploam_password_fmt", pw_fmt, sizeof pw_fmt) != 0) pw_fmt[0] = 0;
	bool cfg_set = co_pw_config(pw_fmt, pw_raw, pw_cfg, sizeof pw_cfg, pwb) == CO_ID_SET;
	explicit_bzero(pw_raw, sizeof pw_raw);
	explicit_bzero(pwb, sizeof pwb);
	pw_env[0] = pw_uci[0] = 0;
	if (!cfg_set) cb_env_f2("nPassword", pw_env, sizeof pw_env);
	if (!cfg_set && !pw_env[0]) strlcpy(pw_uci, CO_PW_VENDOR_DEFAULT_WORDS, sizeof pw_uci);
	for (int i = 0; i < 7; i++) {
		cb_opt(PLOAM[i], pv[i], sizeof pv[i]);   /* one bad value never costs the password or the others */
		p[i] = pv[i];
	}
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_gtccs(&g_c, p, co_estop_boot(), cfg_set ? pw_cfg : cb_password_pick(pw_env, pw_uci));
	(void)cb_onu(&g_c, CB_ONU_LOG | CB_ONU_SECRET);
	explicit_bzero(&g_c, sizeof g_c);
	cb_wipe_reply();
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_gtci(&g_c, g);
	(void)cb_onu(&g_c, CB_ONU_LOG);
	static const char *const n[1] = { "nDyingGaspEnable" }, *const v[1] = { "0" };
	(void)co_env_set_sync(n, v, 1);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_psmcs(&g_c, psm_mode);
	(void)cb_onu(&g_c, CB_ONU_LOG);
	explicit_bzero(pw_env, sizeof pw_env);
	explicit_bzero(pw_uci, sizeof pw_uci);
	explicit_bzero(pw_cfg, sizeof pw_cfg);
}

static void nmea_config(void)
{
	char f[V_CAP], o[V_CAP];
	cb_opt("nmea.message.format", f, sizeof f);
	cb_opt("nmea.message.time_offset", o, sizeof o);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "gpe_tod_nmea_cfg_set");
	cb_split(&g_c, f);
	cb_split(&g_c, o);
	(void)cb_onu(&g_c, CB_ONU_LOG);
}

int cb_step_onu(void)
{
	static const char *const UNI[4] = { "gpon.ethernet.uni_port_enable0", "gpon.ethernet.uni_port_enable1",
		"gpon.ethernet.uni_port_enable2", "gpon.ethernet.uni_port_enable3" };
	static char uv[4][V_CAP], pe[V_CAP], sys[16384], cmdline[4096], olt_file[64], olt_env[V_CAP], olt_uci[V_CAP], olt[V_CAP];
	const char *u[4];
	for (int i = 0; i < 4; i++) {
		cb_opt(UNI[i], uv[i], sizeof uv[i]);
		u[i] = uv[i];
	}
	cb_opt("gpon.gpe.num_pe", pe, sizeof pe);
	ploam_config();
	gtc_config();
	if (cb_is_reg("/lib/firmware/phy11g.bin") || cb_is_reg("/lib/firmware/a1x/phy11g.bin") ||
	    cb_is_reg("/lib/firmware/a2x/phy11g.bin"))
		(void)cb_onu_lit("langfd phy11g.bin", CB_ONU_LOG);
	long n = io_read_file("/proc/driver/onu/sys", sys, sizeof sys);
	if (n < 0) dprintf(2, "cat: can't open '/proc/driver/onu/sys': %s\n", strerror((int)-n));
	else if (n > 0) io_write_all(1, sys, (size_t)n);
	if (cb_read("/proc/cmdline", cmdline, sizeof cmdline) < 0) cmdline[0] = 0;
	if (cb_grep_w(cmdline, "no_gpei")) {
		cb_out("[onu.sh] no_gpei bootarg set: SKIPPING gpei/onules (survivable SGMII diagnostic)\n");
		nmea_config();
		return cb_step_rc();
	}
	const char *fw = cb_is_reg("/lib/firmware/hgu/falcon_gpe_fw1.bin") ? "falcon_gpe_fw1.bin" : "falcon_gpe_fw.bin";
	bool f = cb_read("/etc/omci-ng/olt_type", olt_file, sizeof olt_file) >= 0;
	cb_env_f2("olt_type", olt_env, sizeof olt_env);
	olt_uci[0] = 0;
	if (!olt_env[0]) cb_cfg("gpon.default.olt_type", NULL, olt_uci, sizeof olt_uci);
	cb_olt_type(f ? olt_file : NULL, olt_env, olt_uci, olt, sizeof olt);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_gpei(&g_c, fw, u, pe, olt);
	(void)cb_onu(&g_c, CB_ONU_LOG);
	nmea_config();
	if (cb_is_reg("/etc/config/.fttdp")) (void)cb_onu_lit("gpe_shared_buffer_cfg_set 1024 8800 8800 8800 8800", CB_ONU_LOG);
	else (void)cb_onu_lit("gpe_shared_buffer_cfg_set 1024 12288 12288 12288 12288", CB_ONU_LOG);
	co_knobs_onu_boot();                            /* `config_onu knobs` */
	co_knob_ignore_rx_loss();                       /* `config_onu ignore` */
	return cb_step_rc();
}


/* ================================================================================================= T, P  pin_cfg.sh */
/* start() { config_onu pins tx los }, in two halves: the TX pins (with the pads and the module-present pin) right behind the
 * optic step, mod_optic's; the LOS pin after the onu step, mod_onu's */
int cb_step_tx_pins(void)
{
	co_pins(CO_PINS_TX, "[pin_cfg]");
	return 0;
}

int cb_step_pins(void)
{
	co_pins(CO_PINS_LOS, "[pin_cfg]");
	return 0;
}

/* ================================================================================================= L  lan.sh */
/* lan_export_mdio_pins: . gpio_setup.sh; gpio_num 7 && echo $gpio_n > /sys/class/gpio/export; (8 the same) */
static void export_mdio_pin(u32 pin)
{
	char t[16];
	long g = omng_gpio_num(pin);
	if (g < 0) return;                              /* no bank holds it: gpio_num returns 1, nothing written */
	snprintf(t, sizeof t, "%ld", g);
	(void)cb_echo_to("/sys/class/gpio/export", t);
}

/* synce_config: nGPIO_ExtPLL_LD=-1 nGPIO_ExtPLL_CF=-1; [ -f /etc/config/synce ] &&
 *   config_load synce_pins; config_foreach load_synce_pins pin   (per `pin` section: eval "${name}=$pin"; the restriction
 *                                                                 list is never set in lan.sh, so no section is skipped)
 *   onu lan_synce_pin_cfg_set $nGPIO_ExtPLL_LD $nGPIO_ExtPLL_CF
 *   config_load synce; config_get nSyncE_Mode ethernet nSyncE_Mode 255; config_get bSyncE_SGMII_Squelch ethernet …
 *   onu lan_synce_cfg_set $nSyncE_Mode $bSyncE_SGMII_Squelch
 * the eval of a section's name is not run — only the two names the next line reads take the section's pin */
static void synce_config(void)
{
	static char ld[V_CAP], cf[V_CAP], t[64], name[V_CAP], pin[V_CAP], mode[V_CAP], sq[V_CAP];
	char key[64];
	if (!cb_is_reg("/etc/config/synce")) return;
	strlcpy(ld, "-1", sizeof ld);
	strlcpy(cf, "-1", sizeof cf);
	for (u32 i = 0; i < 64; i++) {
		snprintf(key, sizeof key, "synce_pins.@pin[%u]", i);
		if (co_uci_get(key, t, sizeof t) != 0) break;
		snprintf(key, sizeof key, "synce_pins.@pin[%u].name", i);
		cb_cfg(key, NULL, name, sizeof name);
		snprintf(key, sizeof key, "synce_pins.@pin[%u].pin", i);
		cb_cfg(key, NULL, pin, sizeof pin);
		if (str_eq(name, "nGPIO_ExtPLL_LD")) strlcpy(ld, pin, sizeof ld);
		else if (str_eq(name, "nGPIO_ExtPLL_CF")) strlcpy(cf, pin, sizeof cf);
	}
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "lan_synce_pin_cfg_set");
	cb_split(&g_c, ld);
	cb_split(&g_c, cf);
	(void)cb_onu(&g_c, CB_ONU_LAN);
	cb_cfg("synce.ethernet.synce_mode", "255", mode, sizeof mode);
	cb_cfg("synce.ethernet.sgmii_squelch_enable", NULL, sq, sizeof sq);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "lan_synce_cfg_set");
	cb_split(&g_c, mode);
	cb_split(&g_c, sq);
	(void)cb_onu(&g_c, CB_ONU_LAN);
}

int cb_step_lan(void)
{
	static char hl[V_CAP];
	const char *b = cb_board();
	if (!cb_board_is_sfp(b))
		co_logt_err("[config_onu]", "board %s: not the SFP module this image is built for; the SFP module's LAN set-up "
			    "runs", b[0] ? b : "(none)");
	cb_cfg(OMNG_HOST_LINK_KEY, NULL, hl, sizeof hl);
	int host_link = omng_host_link_parse(hl);
	if (host_link < 0) {
		co_logt_err("[lan]", "The link speed to the router is set to '%s', which is not auto, 1g or 2g5: the module uses "
			    "automatic.", hl);
		host_link = OMNG_HL_AUTO;
	}
	char usp[16];
	cb_cfg(OMNG_HOST_US_PAUSE_KEY, NULL, usp, sizeof usp);
	const bool us_pause = omng_us_pause_parse(usp) != OMNG_USP_OFF;   /* the page asks for PAUSE (omng_host_lane.h) */
	static const char hgu_aneg[] = "3";             /* lan.sh's auto row: the .hgu ports' autoneg word */
	export_mdio_pin(7);
	export_mdio_pin(8);
	bool hgu = cb_is_reg("/etc/config/.hgu");
	const char *clk = hgu ? "1 1" : "0 0";          /* gpon_lan_fixed_rgmii sets clk_delay="1 1" for every port */
	(void)cb_onu_lit("lani", CB_ONU_LAN);
	synce_config();
	(void)cb_onu_lit("lancs 2 2 0 1", CB_ONU_LAN);
	(void)cb_onu_lit("lannoi", CB_ONU_LAN);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_lanpcs_host(&g_c, host_link, us_pause, clk);
	(void)cb_onu(&g_c, CB_ONU_LAN);
	if (hgu) {
		cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
		cb_lanpcs(&g_c, "2", "0", "-1", "5 5", "1 3 4", clk, hgu_aneg);   /* MUX_RGMII0, Full Duplex, Flow Control RXTX, 1G */
		(void)cb_onu(&g_c, CB_ONU_LAN);
		cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
		cb_lanpcs(&g_c, "3", "0", "-1", "6 5", "1 3 4", clk, hgu_aneg);   /* MUX_RGMII1 */
		(void)cb_onu(&g_c, CB_ONU_LAN);
		(void)cb_onu_lit("lanlcs 2 1 0 0 0 0 0 0", CB_ONU_LAN);
		(void)cb_onu_lit("lanlcs 3 1 0 0 0 0 0 0", CB_ONU_LAN);
	}
	(void)cb_onu_lit("lan_pause_mac_cfg_set 0 0xAC 0x9A 0x96 0x00 0x01 0x00", CB_ONU_LAN);
	(void)cb_onu_lit("lanpe 0", CB_ONU_LAN);
	if (hgu) {
		(void)cb_onu_lit("lanpe 0", CB_ONU_LAN);
		(void)cb_onu_lit("lanpe 1", CB_ONU_LAN);
	}
	return cb_step_rc();
}

/* ================================================================================================= C, D  lct.sh */
/* lct.sh in two halves, so that omcid starts as soon as the hardware is set up: step C, in the lan stage, is what reaches a
 * driver or what omcid reads from the kernel (the LCT port's MAC filter, the two netdevs' MACs, the LCT VLAN); step D, the lct
 * stage, runs after omcid's start and after netifd's (network.lct from `ip=`, netifd told, the env made equal to network.lct). */
static int uci_child(const char *a1, const char *a2, const char *a3)
{
	struct cb_argv a;
	cb_argv_init(&a);
	cb_arg(&a, "/sbin/uci");
	cb_arg(&a, a1);
	if (a2) cb_arg(&a, a2);
	if (a3) cb_arg(&a, a3);
	return spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
}

/* `uci -q get KEY` captured: "" when absent */
static void uget(const char *key, char *out, size_t cap)
{
	cb_cfg(key, NULL, out, cap);
}

static void lct_mac_cfg_set(void)
{
	struct co_lct_mac_target t;
	if (!co_lct_mac_target(&t, true)) return;
	if (!co_lct_mac_apply(&t, false)) cb_fail();
}


/* a board whose LCT is a dm9000 on the external bus: its interface is taken up as configured and nothing here is set */
static bool lct_dm9000(void)
{
	static char ebu[256];
	if (!cb_exists("/proc/cpld/ebu")) return false;
	cb_cat("/proc/cpld/ebu", ebu, sizeof ebu);
	return str_startswith(ebu, "Ethernet Controller module");
}

static void gpon_lct_setup(void)
{
	static char cmdline[4096], ip[512], ae[512], ge[512], ne[512], ipaddr[128], gateway[128], netmask[128];
	static char proto[V_CAP], cur[V_CAP], gw_want[V_CAP], gw_mask[V_CAP], gw_ok[32], set[V_CAP + 48];
	struct cb_argv a;
	if (lct_dm9000()) {
		cb_argv_init(&a);
		cb_arg(&a, "/sbin/ifup");
		cb_arg(&a, "lct");
		(void)spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
		return;
	}
	if (cb_read("/proc/cmdline", cmdline, sizeof cmdline) < 0) cmdline[0] = 0;
	(void)omng_cmdline_get(cmdline, "ip", ip, sizeof ip);
	bool from_reset = false;
	if (cb_nonempty("/var/run/omci-ng/unit_env_reset.ip")) {       /* [ -s … ] && read -r ip < … */
		static char t[1024];
		from_reset = true;
		if (cb_read("/var/run/omci-ng/unit_env_reset.ip", t, sizeof t) >= 0) cb_read_line(t, ip, sizeof ip);
	}
	cb_ip_fields(ip, ae, ge, ne, sizeof ae);
	cb_ip4(ae, 255, ipaddr, sizeof ipaddr);
	cb_ip4(ge, 255, gateway, sizeof gateway);
	cb_ip4(ne, 256, netmask, sizeof netmask);
	uget("network.lct.proto", proto, sizeof proto);
	bool keep = false, wrote = false;     /* wrote: this step set or deleted a network.lct value */
	if (ipaddr[0]) {
		uget("network.lct.ipaddr", cur, sizeof cur);
		size_t l = strlen(ipaddr);
		keep = !strncmp(cur, ipaddr, l) && cur[l] == '/';
	}
	if (ipaddr[0] && !keep && !str_eq(cur, ipaddr)) {    /* (cur: the address read just above) */
		snprintf(set, sizeof set, "network.lct.ipaddr=%s", ipaddr);
		(void)uci_child("set", set, NULL);
		wrote = true;
	}
	if (!ipaddr[0]) {
		const char *where = from_reset ? "the pending LCT address reset" : "the kernel command line";
		uget("network.lct.ipaddr", cur, sizeof cur);
		if (!ae[0])
			co_log("No LCT address on %s: %s %s", where, cur[0] ? "keeping" : "using", cur[0] ? cur : "192.168.1.10");
		else
			co_log("The LCT address on %s (%s) is not valid: %s %s", where, ae, cur[0] ? "keeping" : "using",
			       cur[0] ? cur : "192.168.1.10");
		if (!cur[0]) {
			(void)uci_child("set", "network.lct.ipaddr=192.168.1.10", NULL);
			wrote = true;
		}
	}
	bool gw_del = false;
	if (gateway[0]) strlcpy(gw_want, gateway, sizeof gw_want);
	else uget("network.lct.gateway", gw_want, sizeof gw_want);
	strlcpy(gw_mask, netmask, sizeof gw_mask);
	if (gw_want[0]) {
		if (!(gw_mask[0] && !keep)) uget("network.lct.netmask", gw_mask, sizeof gw_mask);
		uget("network.lct.ipaddr", cur, sizeof cur);
		int why = co_lct_gw(cur, gw_mask, gw_want, gw_ok, sizeof gw_ok);     /* `config_onu lct_gw …` */
		if (why == CO_GW_OK && gw_ok[0]) {
			uget("network.lct.gateway", cur, sizeof cur);
			if (!str_eq(cur, gw_ok)) {
				snprintf(set, sizeof set, "network.lct.gateway=%s", gw_ok);
				(void)uci_child("set", set, NULL);
				wrote = true;
			}
		} else {
			if (why != CO_GW_ABSENT) co_log("LCT gateway %s not used: %s.", gw_want, co_lct_gw_why(why));
			uget("network.lct.gateway", cur, sizeof cur);
			if (cur[0]) {
				(void)uci_child("-q", "delete", "network.lct.gateway");
				gw_del = wrote = true;
			}
		}
	}
	if (netmask[0] && !keep) {
		uget("network.lct.netmask", cur, sizeof cur);
		if (!str_eq(cur, netmask)) {
			snprintf(set, sizeof set, "network.lct.netmask=%s", netmask);
			(void)uci_child("set", set, NULL);
			wrote = true;
		}
	}
	/* committed when `ip=` (or the reset file) gave a value or a gateway went, and this step wrote something: `uci commit` rewrites
	   /etc/config/network even with nothing to commit */
	bool committed = false;     /* network was just committed, and nothing is staged after it */
	if (wrote && (ipaddr[0] || gateway[0] || netmask[0] || gw_del)) committed = uci_child("commit", "network", NULL) == 0;
	if (!str_eq(proto, "static")) {
		if (proto[0]) co_log("The LCT interface's protocol is %s, not static: left as configured.", proto);
		else co_log("The LCT interface has no protocol set (not static): left as configured.");
		/* what this step left uncommitted; after the commit above succeeded nothing is, and another commit would only rewrite
		 * /etc/config/network */
		if (!committed) (void)uci_child("commit", "network", NULL);
	}
	uget("network.lct", cur, sizeof cur);
	if (cur[0]) {                                   /* netifd was started just before: it may not be on the bus yet */
		cb_argv_init(&a);
		cb_arg(&a, "/bin/ubus");
		cb_arg(&a, "-t");
		cb_arg(&a, "10");
		cb_arg(&a, "wait_for");
		cb_arg(&a, "network.interface.lct");
		(void)spawn(&a, CB_T_NET, PROC_NULL, PROC_INHERIT);
	}
	cb_argv_init(&a);
	cb_arg(&a, "/bin/ubus");
	cb_arg(&a, "call");
	cb_arg(&a, "network");
	cb_arg(&a, "reload");
	(void)spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
	cb_argv_init(&a);
	cb_arg(&a, "/bin/ubus");
	cb_arg(&a, "-S");
	cb_arg(&a, "list");
	cb_arg(&a, "network.interface.lct");
	if (spawn(&a, CB_T_NET, PROC_NULL, PROC_INHERIT) == 0) {
		cb_argv_init(&a);
		cb_arg(&a, "/bin/ubus");
		cb_arg(&a, "call");
		cb_arg(&a, "network.interface");
		cb_arg(&a, "up");
		cb_arg(&a, "{ \"interface\" : \"lct\" }");
		(void)spawn(&a, CB_T_NET, PROC_INHERIT, PROC_INHERIT);
	} else {
		cb_out("Interface lct not found\n");
	}
	co_cmd_lct_env();
}

/* start(): gpon_lct_setup's driver half; [ -f /etc/config/.fttdp ] && the loop-detect MAC on LAN port 0 — lct0's MAC (co_lct_mac_pick; its
 * "unresolved" branch could not happen: the resolution always ends on a usable MAC) with lct.sh's verb */
int cb_step_lct(void)
{
	char dev[64], w[8];
	u8 mac[6];
	if (lct_dm9000()) {
		cb_out("Found dm9000, don't change config of lct\n");
	} else {
		if (cb_exists("/proc/cpld/ebu")) cb_out("No dm9000\n");
		cb_out("Setup lct\n");
		lct_mac_cfg_set();
		co_knob_lct_vlan();                     /* `config_onu lct_vlan` */
	}
	if (!co_host_mac_boot()) cb_fail();
	if (!cb_is_reg("/etc/config/.fttdp")) return cb_step_rc();
	co_lct_mac_pick("lct0", dev, sizeof dev, mac, true);
	cb_cmd_init(&g_c, GPON_ONU_CLI_DROP);
	cb_word(&g_c, "lan_port_mac_cfg_set");
	cb_word(&g_c, "0");
	for (int i = 0; i < 6; i++) {
		snprintf(w, sizeof w, "0x%02x", mac[i]);
		cb_word(&g_c, w);
	}
	(void)cb_onu(&g_c, CB_ONU_LOG);
	return cb_step_rc();
}

int cb_step_lct_addr(void)
{
	gpon_lct_setup();
	return cb_step_rc();
}

/* ================================================================================================= H  lan_link_mode */
int cb_step_host_pin(void)
{
	co_pins(CO_PINS_HOST, "[pin_cfg]");
	return 0;
}

/* ================================================================================================= B  load_ocal.sh */
/* service_started(): bertEnable=1 -> sleep 10; optic bertms 23; optic berte
 *   is1PPS_mode=true -> onu gpetpcs 2 0 0 0 0
 *   isTod_init=true -> onu gpetpcs 2 3 0 0 0 (is1PPS_mode=true) | onu gpetpcs 0 3 0 0 0; sleep 2; onu gpeti 4095 100 1
 *   (load_ocal.sh's wrappers echo a failure on stdout; stock's stty and asc0 arms stay omitted: its BENCH_DEVIATION) */
int cb_step_ocal_env(void)
{
	char bert[V_CAP], pps[V_CAP], tod[V_CAP];
	co_report_retired();
	cb_env_f2("bertEnable", bert, sizeof bert);
	if (str_eq(bert, "1")) {
		(void)mono_sleep_ms(10000);
		cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);
		cb_split(&g_c, "bertms 23");
		(void)cb_optic(&g_c);
		cb_cmd_init(&g_c, GPON_OPTIC_CLI_DROP);
		cb_word(&g_c, "berte");
		(void)cb_optic(&g_c);
	}
	cb_env_f2("is1PPS_mode", pps, sizeof pps);
	if (str_eq(pps, "true")) (void)cb_onu_lit("gpetpcs 2 0 0 0 0", CB_ONU_ECHO);
	cb_env_f2("isTod_init", tod, sizeof tod);
	if (str_eq(tod, "true")) {
		(void)cb_onu_lit(str_eq(pps, "true") ? "gpetpcs 2 3 0 0 0" : "gpetpcs 0 3 0 0 0", CB_ONU_ECHO);
		(void)mono_sleep_ms(2000);
		(void)cb_onu_lit("gpeti 4095 100 1", CB_ONU_ECHO);
	}
	return cb_step_rc();
}

