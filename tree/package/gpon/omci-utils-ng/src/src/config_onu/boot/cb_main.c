/* SPDX-License-Identifier: GPL-2.0-only */
#include "cb.h"
#include "co_hold.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "../../common/omng_status.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <sys/resource.h>
#include <sys/stat.h>

#define CB_INCOMPLETE OMNG_STATUS_DIR "/boot_incomplete"
#define CB_DOC        OMNG_STATUS_DIR "/boot.json"
#define CB_STEPS      OMNG_STATUS_DIR "/boot.steps"      /* internal: one line per step of this boot, the document's source */
#define CB_REFUSED    OMNG_STATUS_DIR "/boot.refused"    /* internal: one line per refused option, the `refused` source */
#define CB_LATER      OMNG_STATUS_DIR "/boot.later"      /* internal: the early and optic stages wait for the chain (later_wanted) */
#define CB_ONCE_DIR   "/etc/uci-defaults"               /* the one-time scripts; empty once they ran */
#define CB_ONCE_LATER "/lib/functions/boot_once.later"  /* the ones /etc/init.d/boot leaves to a later service, one name per line */
#define CB_VERSION    "omci-utils-ng config_onu boot 1"

static const struct { const char *id; int (*fn)(void); } STEP_FN[] = {
	{ "A", cb_step_agent }, { "U", cb_step_unaligned }, { "E0", cb_step_eeprom_early }, { "M", cb_step_model }, { "R", cb_step_recover_goi },
	{ "O", cb_step_optic }, { "T", cb_step_tx_pins }, { "I", cb_step_init }, { "N", cb_step_onu },
	{ "P", cb_step_pins }, { "L", cb_step_lan }, { "C", cb_step_lct }, { "H", cb_step_host_pin },
	{ "D", cb_step_lct_addr },
	{ "B", cb_step_ocal_env },
};

static const struct cb_step *volatile g_cur;     /* the step running now (the backstop names it) */
static volatile pid_t g_child;                    /* its forked child, 0 = none */
static unsigned g_bound;
static enum cb_stage g_stage;
static u32 g_wait_ms = CB_OPTIC_WAIT_MS;

#ifdef CONFIG_ONU_SANDBOX
static bool test_selected(const struct cb_step *s)
{
	const char *o = getenv("CB_TEST_ONLY");
	if (!o || !*o) return true;
	size_t n = strlen(s->id);
	for (const char *p = o;;) {
		const char *e = strchr(p, ',');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (l == n && !strncmp(p, s->id, n)) return true;
		if (!e) return false;
		p = e + 1;
	}
}

static void test_hooks(const struct cb_step *s)
{
	const char *c = getenv("CB_TEST_CRASH"), *h = getenv("CB_TEST_HANG");
	if (c && str_eq(c, s->id)) raise(SIGSEGV);
	if (h && str_eq(h, s->id))
		for (;;) pause();
}
#endif

static u32 step_bound_ms(const struct cb_step *s)
{
#ifdef CONFIG_ONU_SANDBOX
	const char *b = getenv("CB_TEST_BOUND");
	if (b && co_digits(b)) return (u32)co_atoi(b) * 1000u;
#endif
	return s->bound_s * 1000u;
}

static void put(const char *s)
{
	(void)!write(2, s, strlen(s));
}

/* async-signal-safe: the marker's text, written once (O_EXCL: the first reason stays) */
static void mark_raw(const char *a, const char *b, const char *c)
{
	(void)mkdir(OMNG_STATUS_DIR, 0755);
	int fd = open(CB_INCOMPLETE, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (fd < 0) return;
	(void)!write(fd, a, strlen(a));
	(void)!write(fd, b, strlen(b));
	(void)!write(fd, c, strlen(c));
	(void)!write(fd, "\n", 1);
	close(fd);
}

static void backstop(int sig)
{
	(void)sig;
	const struct cb_step *s = g_cur;
	char n[12];
	int i = (int)sizeof n - 1;
	unsigned v = g_bound;
	n[i] = 0;
	do { n[--i] = (char)('0' + v % 10); v /= 10; } while (v && i > 0);
	if (g_child > 0) kill(g_child, SIGKILL);
	if (g_stage == CB_CHAIN || g_stage == CB_OPTIC)  /* the PON set-up is what omcid needs complete */
		mark_raw(s ? s->replaces : "the start-up", ": did not end within the stage's ", "bound");
	put("config_onu boot: step ");
	put(s ? s->id : "-");
	put(" (");
	put(s ? s->replaces : "-");
	put(") still running after ");
	put(n + i);
	put(" s; this stage stops here so the boot goes on\n");
	_exit(1);
}

/* ---------------------------------------------------------------------------------------------- boot.json */
/* the lines of one stage dropped from an internal record (a re-run of a stage replaces that stage's lines) */
static void drop_stage_lines(const char *path, enum cb_stage st)
{
	static char text[8192], keep[8192];
	size_t k = 0;
	long n = io_read_file(path, text, sizeof text - 1);
	if (n <= 0) return;
	text[n] = 0;
	const char *sn = cb_stage_name(st);
	size_t sl = strlen(sn);
	for (char *l = text; *l;) {
		char *nl = strchr(l, '\n');
		size_t len = nl ? (size_t)(nl - l) + 1 : strlen(l);
		if (!(strncmp(l, sn, sl) == 0 && l[sl] == ' ') && k + len < sizeof keep) {
			memcpy(keep + k, l, len);
			k += len;
		}
		l += len;
	}
	(void)io_replace_file(path, keep, k, 0644);
}

static void steps_drop_stage(enum cb_stage st)
{
	drop_stage_lines(CB_STEPS, st);
	drop_stage_lines(CB_REFUSED, st);
}

/* "<stage>\t<key>\t<value>\t<used>\t<why>\n" (a tab or newline inside a field becomes a space) */
void cb_refused(const char *key, const char *value, const char *used, const char *why)
{
	char line[640];
	const char *f[4] = { key, value, used, why };
	strbuf sb;
	sb_init(&sb, line, sizeof line);
	sb_puts(&sb, cb_stage_name(g_stage));
	for (u32 i = 0; i < 4; i++) {
		sb_putc(&sb, '\t');
		for (const char *p = f[i] ? f[i] : ""; *p; p++)
			sb_putc(&sb, (*p == '\t' || *p == '\n') ? ' ' : *p);
	}
	sb_putc(&sb, '\n');
	if (!sb_ok(&sb)) return;
	(void)mkdir(OMNG_STATUS_DIR, 0755);
	int fd = open(CB_REFUSED, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd < 0) return;
	(void)io_write_all(fd, line, sb.len);
	close(fd);
}

static void refused_json(strbuf *sb)
{
	static char text[4096];
	long n = io_read_file(CB_REFUSED, text, sizeof text - 1);
	bool first = true;
	text[n > 0 ? n : 0] = 0;
	sb_puts(sb, ",\"refused\":[");
	for (char *l = text; *l;) {
		char *nl = strchr(l, '\n'), *f[5];
		u32 k = 0;
		if (nl) *nl = 0;
		for (char *p = l; k < 5; k++) {
			f[k] = p;
			char *tab = strchr(p, '\t');
			if (!tab) { k++; break; }
			*tab = 0;
			p = tab + 1;
		}
		if (k == 5) {
			static const char *const name[5] = { "stage", "key", "value", "used", "why" };
			if (!first) sb_putc(sb, ',');
			first = false;
			for (u32 i = 0; i < 5; i++) {
				sb_puts(sb, i ? ",\"" : "{\"");
				sb_puts(sb, name[i]);
				sb_puts(sb, "\":");
				omng_json_str(sb, f[i]);
			}
			sb_putc(sb, '}');
		}
		if (!nl) break;
		l = nl + 1;
	}
	sb_putc(sb, ']');
}

void cb_doc_write(void)
{
	static char text[8192], doc[16384], reason[256];
	strbuf sb;
	long n = io_read_file(CB_STEPS, text, sizeof text - 1);
	text[n > 0 ? n : 0] = 0;
	long r = io_read_file(CB_INCOMPLETE, reason, sizeof reason - 1);
	reason[r > 0 ? r : 0] = 0;
	cb_strip_nl(reason);
	sb_init(&sb, doc, sizeof doc);
	omng_env_open(&sb, "boot", CB_VERSION, getpid());
	sb_puts(&sb, ",\"boot\":{\"complete\":");
	omng_json_bool(&sb, r < 0);
	sb_puts(&sb, ",\"incomplete\":");
	if (r < 0) sb_puts(&sb, "null");
	else omng_json_str(&sb, reason);
	sb_puts(&sb, ",\"steps\":[");
	bool first = true;
	for (char *l = text; *l;) {
		char *nl = strchr(l, '\n');
		if (nl) *nl = 0;
		char stage[16], id[8], res[16];
		unsigned long long t0, ms;
		int rc;
		if (sscanf(l, "%15s %7s %15s %llu %llu %d", stage, id, res, &t0, &ms, &rc) == 6) {
			const struct cb_step *s = NULL;
			for (u32 i = 0; i < CB_NPLAN; i++)
				if (str_eq(CB_PLAN[i].id, id)) s = &CB_PLAN[i];
			if (s) {
				if (!first) sb_putc(&sb, ',');
				first = false;
				sb_puts(&sb, "{\"stage\":");
				omng_json_str(&sb, stage);
				sb_puts(&sb, ",\"id\":");
				omng_json_str(&sb, id);
				sb_puts(&sb, ",\"name\":");
				omng_json_str(&sb, s->name);
				sb_puts(&sb, ",\"replaces\":");
				omng_json_str(&sb, s->replaces);
				sb_printf(&sb, ",\"start_ms\":%llu,\"ms\":%llu,\"result\":", t0, ms);
				omng_json_str(&sb, res);
				sb_printf(&sb, ",\"rc\":%d}", rc);
			}
		}
		if (!nl) break;
		l = nl + 1;
	}
	sb_putc(&sb, ']');
	refused_json(&sb);
	struct co_hold h;
	sb_puts(&sb, ",\"settings_held\":");
	if (co_hold_get(&h)) {
		sb_puts(&sb, "{\"state\":");
		omng_json_str(&sb, h.state);
		sb_puts(&sb, ",\"line\":");
		if (h.line > 0) sb_printf(&sb, "%d", h.line);
		else sb_puts(&sb, "null");
		sb_puts(&sb, ",\"why\":");
		omng_json_str(&sb, h.why);
		sb_putc(&sb, '}');
	} else sb_puts(&sb, "null");
	u64 until = co_failsafe_until();
	if (until) sb_printf(&sb, ",\"failsafe_held\":{\"until_ms\":%llu}", (unsigned long long)until);
	else sb_puts(&sb, ",\"failsafe_held\":null");
	sb_putc(&sb, '}');
	u32 now = (u32)(mono_ms() / 1000u);
	omng_env_close(&sb, 0, now);
	if (sb_ok(&sb)) (void)omng_status_write(CB_DOC, doc, sb.len);
}

static void record(const struct cb_step *s, int res, u64 t0, u64 t1, int rc)
{
	char line[128];
	int l = snprintf(line, sizeof line, "%s %s %s %llu %llu %d\n", cb_stage_name(s->stage), s->id, cb_res_name(res),
			 (unsigned long long)t0, (unsigned long long)(t1 - t0), rc);
	(void)mkdir(OMNG_STATUS_DIR, 0755);
	int fd = open(CB_STEPS, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) {
		if (l > 0) io_write_all(fd, line, (size_t)MIN((size_t)l, sizeof line - 1));
		close(fd);
	}
	cb_doc_write();
}

static void mark(const struct cb_step *s, const char *why)
{
	char t[256];
	snprintf(t, sizeof t, "%s: %s", s->replaces, why);
	mark_raw(t, "", "");
}

/* ---------------------------------------------------------------------------------------------- the runner's callbacks */
static bool node(void *arg)
{
	return cb_exists((const char *)arg);
}

static u64 now_ms(void)
{
	return mono_ms();
}

static void nap(u32 ms)
{
	(void)mono_sleep_ms(ms);
}

static bool ready(unsigned need, void *ctx)
{
	(void)ctx;
	const char *dev = need == CB_NEED_OPTIC ? "/dev/optic0" : need == CB_NEED_ONU ? "/dev/onu0" : NULL;
	if (!dev || cb_wait(node, (void *)dev, g_wait_ms, CB_OPTIC_STEP_MS, now_ms, nap)) return true;
	if (need == CB_NEED_OPTIC)
		co_logt_err("[config_onu]", "/dev/optic0 did not appear within %u s (is mod_optic loaded?); the optic mode and the "
			    "laser calibration are not applied this boot", g_wait_ms / 1000u);
	else
		co_logt_err("[config_onu]", "/dev/onu0 did not appear within %u s (is mod_onu loaded?); the start-up goes on and its "
			    "ONU driver settings will fail", g_wait_ms / 1000u);
	return false;
}

static int run(const struct cb_step *s, void *ctx)
{
	(void)ctx;
	int (*fn)(void) = NULL;
	for (u32 i = 0; i < sizeof STEP_FN / sizeof STEP_FN[0]; i++)
		if (str_eq(STEP_FN[i].id, s->id)) fn = STEP_FN[i].fn;
	if (!fn) return CB_R_SKIPPED;
#ifdef CONFIG_ONU_SANDBOX
	if (!test_selected(s)) return CB_R_OK;
#endif
	u64 t0 = mono_ms();
	g_cur = s;
	pid_t p = fork();
	if (p == 0) {                                   /* the step's child: the old script's process boundary */
		struct sigaction sa;
		memset(&sa, 0, sizeof sa);
		sa.sa_handler = SIG_DFL;
		sigaction(SIGALRM, &sa, NULL);
#ifdef CONFIG_ONU_SANDBOX
		test_hooks(s);
#endif
		_exit(fn() & 0xff);
	}
	int res, rc;
	if (p < 0) {
		rc = fn();
		res = rc ? CB_R_FAILED : CB_R_OK;
	} else {
		g_child = p;
		int st = proc_wait(p, (int)step_bound_ms(s));
		g_child = 0;
		rc = cb_shell_rc(st);
		res = st < 0 ? CB_R_TIMEOUT : (st & 0x7f) ? CB_R_CRASHED : rc ? CB_R_FAILED : CB_R_OK;
		if (res == CB_R_CRASHED)
			co_logt_err("[config_onu]", "boot step %s (%s) ended on signal %d; the next steps run", s->id, s->replaces,
				    st & 0x7f);
		else if (res == CB_R_TIMEOUT)
			co_logt_err("[config_onu]", "boot step %s (%s) did not end within %u s and was stopped", s->id, s->replaces,
				    step_bound_ms(s) / 1000u);
	}
	if (str_eq(s->id, "O") && res == CB_R_TIMEOUT)
		mark(s, "the laser calibration did not end in time");
	g_cur = NULL;
	record(s, res, t0, mono_ms(), rc);
	return res;
}

static void skipped(const struct cb_step *s, unsigned need, const char *dep, void *ctx)
{
	(void)ctx;
	u64 t = mono_ms();
	if (dep) {
		co_logt_err("[config_onu]", "boot step %s (%s) skipped: step %s did not complete, so the PON line is not set up this "
			    "boot", s->id, s->replaces, dep);
		mark(s, "not run: the optic set-up did not complete");
	} else {
		co_logt_err("[config_onu]", "boot step %s (%s) skipped: its device is missing", s->id, s->replaces);
		if (need & CB_NEED_OPTIC) mark(s, "skipped: /dev/optic0 did not appear");
	}
	record(s, CB_R_SKIPPED, t, t, 0);
}

/* the last result recorded for step `id` this boot (CB_STEPS), -1 = none: another process ran its stage */
static int earlier(const char *id, void *ctx)
{
	static char text[8192];
	int r = -1;
	(void)ctx;
	long n = io_read_file(CB_STEPS, text, sizeof text - 1);
	text[n > 0 ? n : 0] = 0;
	for (char *l = text; l && *l; l = strchr(l, '\n'), l = l ? l + 1 : NULL) {
		char is[8], res[16];
		if (sscanf(l, "%*15s %7s %15s", is, res) != 2 || !str_eq(is, id)) continue;
		for (int i = 0; i < CB_R_N; i++)
			if (str_eq(res, cb_res_name(i))) r = i;
	}
	return r;
}

/* /etc/config/gpon that cannot be used (co_hold.h) read as every option absent, without a word: the module would have registered with
 * the shipped defaults' identity. The start says it ONCE — the reason and the line, never the line's text — and records it; the
 * steps then run on the defaults, step N holds the PON line down (co_knob_line), and omcid starts for the LAN port's sake. */
static void settings_check(void)
{
	struct co_hold h;
	char at[256];
	if (!co_hold_settings_bad(&h)) {
		co_hold_clear();
		return;
	}
	co_hold_set(h.state, h.line, h.why);
	co_hold_text(&h, at, sizeof at);
	/* nothing of a missing or empty file can be corrected. After the shipped one a start stores the serial number back into it from the
	 * boot settings (id_anchor) and uses the PLOAM password and the LOID pair of the boot settings, which it keeps while the file names
	 * none (cb_steps.c gtc_config, omng_loid.h) */
	const bool gone = h.line == 0 && (str_eq(h.why, CO_HOLD_MISSING) || str_eq(h.why, CO_HOLD_EMPTY));
	co_logt_err("[config_onu]", "/etc/config/gpon cannot be read: %s. The module starts on default settings with the PON line held "
		    "down: nothing goes out to the operator. %s", at, !gone ?
		    "Correct the file and save it; its settings then apply." :
		    "To start again from the shipped file: cp /rom/etc/config/gpon /etc/config/gpon, then restart the module. It then takes "
		    "the serial number, the PLOAM password and the LOID from the boot settings where they are stored there; every other "
		    "GPON setting has to be made again.");
	co_uci_unread_said();                           /* its consequences stay quiet in the steps */
}

/* one stage, in this process: its number of steps that did not end ok */
static u32 stage_run(enum cb_stage st)
{
	static const struct cb_ops ops = { ready, run, skipped, earlier };
	g_stage = st;
	if (st == CB_OPTIC) {                            /* the first of the two that decide it */
		unlink(CB_INCOMPLETE);
		settings_check();
	}
	if (st != CB_OPTIC && co_hold_get(NULL)) co_uci_unread_said();     /* the optic stage said it */
	steps_drop_stage(st);
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = backstop;
	sigaction(SIGALRM, &sa, NULL);
	g_bound = cb_stage_bound(st);
	alarm(g_bound);
	/* The laser's calibration starts in the driver with the last of step O's tables, at nice -20 and on the CPU where this program
	 * has to run: at nice 0 step T would wait for the end of its first part (0.6 s), and the start's next script with it */
	const int was = getpriority(PRIO_PROCESS, 0);
	if (st == CB_OPTIC) (void)setpriority(PRIO_PROCESS, 0, -20);
	u32 bad = cb_stage_run(st, &ops, NULL, NULL);
	if (st == CB_OPTIC) (void)setpriority(PRIO_PROCESS, 0, was);
	alarm(0);
	return bad;
}

/* a one-time script the bring-up does not wait for: `name` is a line of `list` */
static bool once_later(const char *list, const char *name)
{
	size_t n = strlen(name);
	for (const char *p = list; *p;) {
		size_t l = strcspn(p, "\n");
		if (l == n && !memcmp(p, name, n)) return true;
		p += l + (p[l] == '\n');
	}
	return false;
}

/* does this start keep the older order (the head comment)? Asked by the early stage, the first thing a start runs */
static bool later_wanted(void)
{
	/* (one of the later scripts left behind, by a power cut or its own error, keeps nothing waiting. No list: every script counts) */
	bool once = false;
	char list[2048];
	if (io_read_file(CB_ONCE_LATER, list, sizeof list) <= 0) list[0] = 0;
	DIR *d = opendir(CB_ONCE_DIR);
	for (struct dirent *e; d && !once && (e = readdir(d));)
		once = e->d_name[0] != '.' && !once_later(list, e->d_name);
	if (d) closedir(d);
	return once || cb_agent_pending();
}

/* the RAM directories /etc/init.d/boot makes, which has not run yet: the records of this start, the boot loader settings' lock */
static void ram_dirs(void)
{
	(void)mkdir("/var/run", 0755);
	(void)mkdir(OMNG_STATUS_DIR, 0755);
	if (mkdir("/var/lock", 01777) == 0) (void)chmod("/var/lock", 01777);
}

static const char cb_usage[] =
	"usage: config_onu boot early|optic|chain|lan|lct|ocal --at-boot|--force\n"
	"       config_onu boot --plan\n"
	"Runs one stage of the module's start-up; the init scripts gpon_early, gpon and gpon_lct call it with --at-boot.\n"
	"The stages initialise the ONU and optic drivers, the EEPROM, the LAN port and its address: run by hand on a\n"
	"working module they restart that initialisation under the running line and can drop the connection, so they\n"
	"refuse without --force.\n"
	"  --plan   the steps of every stage, in order\n";

static int usage(void)
{
	dprintf(2, "%s", cb_usage);
	return 2;
}

int co_boot_verb(int argc, char **argv)
{
	static char plan[2048];
	bool at_boot = false, force = false;
	if (argc == 3 && (str_eq(argv[2], "--help") || str_eq(argv[2], "-h"))) {
		dprintf(1, "%s", cb_usage);
		return 0;
	}
	if (argc == 3 && str_eq(argv[2], "--plan")) {
		cb_plan_text(plan, sizeof plan);
		dprintf(1, "%s", plan);
		return 0;
	}
	if (argc < 3 || argc > 4) return usage();
	if (argc == 4) {
		if (str_eq(argv[3], "--at-boot")) at_boot = true;
		else if (str_eq(argv[3], "--force")) force = true;
		else {
			dprintf(2, "config_onu boot: unknown option '%s'\n", argv[3]);
			return usage();
		}
	}
	int st = cb_stage_parse(argv[2]);
	if (st < 0) {
		dprintf(2, "config_onu boot: unknown stage '%s'\n", argv[2]);
		return usage();
	}
	if (cb_boot_allowed((enum cb_stage)st, at_boot, force)) {
		dprintf(2, "config_onu boot %s: not run — it restarts the module's start-up on a running line; the init scripts pass "
			   "--at-boot, by hand add --force\n", argv[2]);
		return 2;
	}
#ifdef CONFIG_ONU_SANDBOX
	const char *w = getenv("CB_TEST_WAIT_MS");
	if (w && co_digits(w)) g_wait_ms = (u32)co_atoi(w);
#endif
	u32 bad = 0;
	if (at_boot && st == CB_EARLY) {
		ram_dirs();
		if (later_wanted()) {
			int fd = open(CB_LATER, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
			if (fd >= 0) {
				close(fd);
				return 0;
			}
		}
	}
	if (at_boot && st == CB_OPTIC && cb_exists(CB_LATER)) return 0;
	if (at_boot && st == CB_CHAIN && unlink(CB_LATER) == 0) bad = stage_run(CB_EARLY);
	/* the chain needs the optic stage: gpon_early ran it before; left for later, switched off, or by hand (--force), it runs here */
	bool both = st == CB_CHAIN && (force || earlier("O", NULL) < 0);
	if (both) bad += stage_run(CB_OPTIC);
	bad += stage_run((enum cb_stage)st);
	return bad ? 1 : 0;
}
