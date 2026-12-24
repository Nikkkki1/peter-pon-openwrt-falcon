/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_equip.h"
#include "omcid_table.h"
#include "omcid_rows.h"        /* the growable tables' MemAvailable reader */
#include "omcid_alarm.h"
#include "omcid_pm.h"
#include "omcid_swimage.h"
#include "omcid_swstream.h"
#include "omcid_oltreq.h"      /* the OLT-requests record (ME 158 commands, ME 7 downloads) */
#include "omng_ident.h"
#include "sysglue/omcid_glue.h" /* the UCI batch; gpon.onu.olt_fw_download at a -p start */
#include "omcid_misc.h"
#include "omcid_uni.h"
#include "omcid_laser.h"       /* the line waits for the laser's calibration */
#include "omcid_mcc.h"         /* the multicast control core: its "exc" socket, rx, timers */
#include "omcid_cli.h"         /* the command line (the ubus `cli` method's core) + the ubus interface listener */
#include "../common/omng_estop.h"     /* the O7 latch is our file */
#include "../common/omng_env.h"
#include "../common/omng_status.h"   /* /var/run/omci-ng/omcid.json */
#include "../common/omng_paths.h"
#include "../common/omng_build.h"    /* -v: which build of omci-utils-ng this is */
#include "omcid_config.h"
#include "omcid_reload.h"            /* the in-process reload and re-registration */
#include "sysglue/omcid_glue.h"      /* omcid_glue_uci_get (libuci) */
#include "omcid_hook.h"
#include "omcid_log.h"
#include "omcid_ubusapi.h"
#include "omcid_rbjson.h"            /* omcid.json's text from the builder `status` uses */
#include "omcid_detect.h"
#include "omcid_stats.h"
#include "omcid_svc.h"               /* the Service Map, the local intent */
#include "omcid_tv.h"                /* the TV / multicast overview (tv.json, ubus `tv`) */
#include "omcid_asked.h"             /* what the OLT asked and how it was answered (olt_asked.json, ubus `olt_asked`) */
#include "omcid_onu3g.h"             /* ME 441's restart reason reads the last reset (omcid_sys_boot.c) */
#include "omcid_untag.h"             /* the router-frame observer's exception bits, cleared at the exit */
#include "omcid_persona.h"           /* the persona the configured identity names */
#include "omcid_library.h"           /* the persona library, read at every configuration load */
#include "omcid_profile.h"           /* the profile in force (omcid_profile_set), its export, the library document */
#include "omcid_olt.h"               /* the kept OLT, its modes, the change of OLT */
#include "omcid_soe.h"
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "evloop/evloop.h"
#include "slog/slog.h"
#include "gpon/gpon.h"
#include "json/json.h"                /* --check-profile: the template a profile document names */
#include "../common/omng_draft.h"      /* profile_resolve's draft */
#include <string.h>
#include <time.h>   /* the record's wall clock */
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>                   /* the two transient buffers of the library document and the export (freed at once) */
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <dirent.h>
#include "omcid_logcap.h"   /* the -l file's size bound */
#include "../common/omng_line.h"   /* the leaves' Dying_Gasp words */

#if defined(__mips__)

static struct mib g_mib;          /* the live MIB (static: the daemon has no heap — the tools' convention) */
static struct omci_ctx g_ctx;
static struct omcid_opts g_opts;
static int log_open_trunc(void *u, const char *path)
{
	int fd;
	(void)u;
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);   /* CLOEXEC (it leaked into children) */
	return fd < 0 ? -errno : fd;   /* the error, for the line that names it (log_target_open) */
}
static long log_write(void *u, int fd, const void *p, u32 n) { (void)u; return write(fd, p, n); }       /* the ops test the sign only */
static int log_rename(void *u, const char *from, const char *to) { (void)u; return rename(from, to); }
static int log_truncate(void *u, int fd) { (void)u; return ftruncate(fd, 0); }
static void log_close(void *u, int fd) { (void)u; close(fd); }
static const struct omcid_logcap_ops g_log_ops = { log_open_trunc, log_write, log_rename, log_truncate, log_close, NULL };
static struct omcid_logcap g_log = { .fd = -1 };
static char g_tmpl[65536];        /* the largest shipped template is 18.6 KB (alu_voice_4g_8q.ini) */
static struct omcid_cfg g_cfg;    /* the configuration as resolved (UCI start) or as given (-p: the argv start) */
static struct omcid_doc_state g_doc = { .loaded = -1, .mib = &g_mib };
static u64 g_t0_ms;
/* the REAL command line (a reload resolves the keys it does not give, exactly as the start did) */
static int g_argc;
static char **g_argv;
static u32 g_given_argv;            /* OMCID_OPT_* the real command line gave */
static struct omcid_cfg g_ncfg;     /* a reload's fresh resolve, adopted by the re-registration (or at once) */
static struct omcid_opts g_nopts;
static bool g_have_new;             /* g_ncfg / g_nopts hold a resolve to adopt */
static u32 g_new_swdl = OMCID_SWDL_PRETEND;
static bool g_new_swdl_set;
static const char *const g_envrec_name[2] = { "omci_loid", "omci_lpwd" };
static struct { bool seen; int rc; char v[66]; } g_envrec[2];
static bool g_envrec_on;            /* set while a template load (and its ME inits) runs */

static void say(const char *fmt, ...) ATTR_PRINTF(1, 2);
#define SAY_MAX (OMCID_CFG_LINE_MAX > 512u ? OMCID_CFG_LINE_MAX : 512u)
static void say(const char *fmt, ...)
{
	char buf[SAY_MAX];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	slog(LOG_INFO, "%s", buf);
	omcid_logcap_line(&g_log, buf);
}

static u64 now_ms(void) { return mono_ms(); }

/* the line waits for the end of the laser's start-up calibration (omcid_laser.h) */
static u64 g_laser_from, g_laser_to;   /* the wait, for the start's one line about it */
static void laser_first(struct omci_ctx *ctx)
{
	g_laser_from = mono_ms();
	if (omcid_sys_laser_wait(ctx) == OMCID_LASER_LATE)
		say("[omcid] the laser's start-up calibration did not end within %u s: the PON line is enabled without it",
		    OMCID_LASER_BOUND_MS / 1000u);
	g_laser_to = mono_ms();
	(void)omci_api_ani_g_tx_limits_tick(ctx, g_laser_to);   /* the laser's slope may be known by now; else the loop asks again */
}

/* the basename of the template omcid builds its MIB from (omcid.json mib.template, the fallback record's `template`) */
static const char *mib_base(void)
{
	const char *p = g_opts.mib_path ? g_opts.mib_path : "/etc/mib.ini", *b = p;
	for (; *p; p++)
		if (*p == '/')
			b = p + 1;
	return b;
}

/* ======================================================================= the status document */
static char g_facts_doc[3072];       /* the facts the document on disk holds (what doc_tick compares with) */
static u64 g_doc_ms;                 /* when it was written, or last found unchanged (doc_tick) */
/* a file a write left behind (no space, …) is written again by doc_tick, once a second until it succeeds; the failure is logged
 * once: g_doc_due = one of the configuration documents (doc_write), g_lib_due = the library's (lib_doc_write) */
static bool g_doc_due, g_doc_said, g_lib_due;
static void lib_doc_write(const struct omcid_library *lib);

static void facts_text(char *buf, u32 cap)
{
	strbuf sb;
	sb_init(&sb, buf, cap);
	omcid_api_facts_text(&sb, &g_mib);
}

/* the low-change facts the omcid section ends with (omcid_api_facts_render: session, mib_state, olt) */
static void facts_render(const struct omcid_rb_ops *rb, void *u)
{
	omcid_api_facts_render(rb, u);
}

/* the envelope of a document written now (omng_status.h): this process, its uptime, the monotonic clock */
static struct omcid_doc_env doc_env(u64 now)
{
	return (struct omcid_doc_env){ .pid = (s32)getpid(), .uptime_s = (u32)((now - g_t0_ms) / 1000u), .updated_s = (u32)(now / 1000u),
				       .facts = facts_render, .facts_u = &g_mib };
}

static int doc_put(void *u, const char *path, const char *text, u32 len)
{
	(void)u;
	if (omng_status_write(path, text, len) == 0)
		return 0;
	g_doc_due = true;
	if (!g_doc_said)
		say("[omcid] cannot write %s", path);
	return -1;
}

static void doc_over(void *u, const char *path, u32 bound)
{
	(void)u;
	(void)unlink(path);
	say("[omcid] the status document %s is larger than its %u bytes: not written (the old one removed)", path, bound);
}

/* omcid.json (the daemon), persona.json (the identity) and owner.json (the owner's settings as read), written in turn through
 * the status files' one array (omcid_rbjson.h), each into its own bound, the largest of the three being DOC_BUF_MAX */
#define DOC_BUF_MAX (OMNG_PERSONA_DOC_MAX > OMNG_OWNER_DOC_MAX ? OMNG_PERSONA_DOC_MAX : OMNG_OWNER_DOC_MAX)
_Static_assert(DOC_BUF_MAX <= OMCID_DOC_SCRATCH_MAX, "the configuration documents' bound fits the documents' array");
static u64 g_fid_set, g_doc_wrote_ms;
static u32 g_fid_sum;
static void doc_write(void)
{
	static const struct omcid_doc_pub pub = { omcid_doc_scratch, DOC_BUF_MAX,
						  { OMNG_OMCID_DOC_MAX, OMNG_PERSONA_DOC_MAX, OMNG_OWNER_DOC_MAX },
						  doc_put, doc_over, NULL };
	u64 now = mono_ms();
	struct omcid_doc_env e = doc_env(now);
	g_fid_set = omcid_profile_fid_reads(&g_cfg, &g_fid_sum);
	g_doc_due = false;
	(void)omcid_docs_publish(&pub, &g_cfg, &g_opts, &g_doc, &e);
	omng_line_goodbye(omcid_profile_get()->dying_gasp);        /* the driver says it before a restart */
	g_doc_said = g_doc_due;
	g_doc_ms = g_doc_wrote_ms = now;
	facts_text(g_facts_doc, sizeof g_facts_doc);
}

/* A document whose last write failed is written again here, the library's and olt_requests.json (which no change of theirs would
 * bring back) among them */
static u64 doc_tick(u64 now)
{
	static char cur[sizeof g_facts_doc];
	u32 sum;
	u64 set;
	if (now - g_doc_ms < 1000u)
		return g_doc_ms + 1000u;
	if (g_lib_due)
		lib_doc_write(omcid_library_current());
	if (omcid_sys_oltreq_due())
		omcid_oltreq_publish();
	facts_text(cur, sizeof cur);
	set = omcid_profile_fid_reads(&g_cfg, &sum);
	if (g_doc_due || strcmp(cur, g_facts_doc) || set != g_fid_set ||
	    (sum != g_fid_sum && now - g_doc_wrote_ms >= OMCID_FID_COUNT_WRITE_MS))
		doc_write();
	else
		g_doc_ms = now;
	return 0;
}

static void cfg_say(void *user, const char *line)
{
	(void)user;
	say("%s", line);
}

static void env_phase_begin(void);   /* one env open per phase (hook_env_get_raw below) */
static void env_phase_end(void);
static void hook_rest(void);           /* the lines of the template's inactive entities summed up (hook below) */

static int tmpl_load(struct omci_ctx *ctx, struct mib *mib)
{
	const char *path = g_opts.mib_path ? g_opts.mib_path : "/etc/mib.ini";
	struct omcid_mibfile_res res;
	struct omcid_mib_xform *xf = g_cfg.from_uci ? &g_cfg.xf : NULL;
	bool first = g_doc.loaded < 0;
	const char *ptext;
	u32 plen;
	long n;
	int rc;
	say("[omcid] Reading MIB configuration from '%s'...", path);
	/* "persona:<name>" = the running persona's own template, embedded (omcid_persona.h) — no file */
	if ((ptext = omcid_persona_template(path, &plen)) != NULL && plen < sizeof g_tmpl) {
		n = (long)plen;
		memcpy(g_tmpl, ptext, (size_t)n);
		g_tmpl[n] = 0;
	} else
	n = io_read_file(path, g_tmpl, sizeof g_tmpl);
	if (n == -EFBIG) {
		/* (3.4x the largest shipped template, 18.6 KB) */
		say("[omcid] MIB configuration '%s' is larger than %u bytes", path, (unsigned)sizeof g_tmpl - 1u);
		snprintf(g_doc.error, sizeof g_doc.error, "larger than %u bytes", (unsigned)sizeof g_tmpl - 1u);
		g_doc.loaded = 0;
		doc_write();
		return -1;
	}
	if (n < 0) {
		say("[omcid] Can't open config file");
		strlcpy(g_doc.error, "Can't open config file", sizeof g_doc.error);
		g_doc.loaded = 0;
		doc_write();
		return -1;
	}
	memset(g_envrec, 0, sizeof g_envrec);   /* what THIS build reads */
	g_envrec_on = true;
	env_phase_begin();                      /* the build's env reads from one open */
	rc = omcid_mibfile_load_x(ctx, mib, g_tmpl, (u32)n, &res, xf);
	env_phase_end();
	g_envrec_on = false;
	hook_rest();
	if (rc || res.msg[0])
		say("%s (load rc %d at line %u; %u MEs, %u skipped)", res.msg, rc, res.err_line, res.created,
		    res.unsupported);
	if (res.sections) {   /* the base's text holds a section per mode (the OEM's templates) */
		const struct omcid_persona *b = omcid_persona_get();
		int k = omcid_mode_of(b);
		say("[omcid] MIB template: the sections of mode %s, %u line(s) of other modes left out", k >= 0 ? b->modes[k].name :
		    "none", res.mode_skipped);
	}
	g_doc.loaded = rc == 0;
	g_doc.mes = res.created;
	g_doc.err_line = rc ? res.err_line : 0;   /* the line a fallback names */
	if (rc)
		strlcpy(g_doc.error, res.msg[0] ? res.msg : "load failed", sizeof g_doc.error);
	else
		g_doc.error[0] = 0;
	if (first)
		omcid_cfg_log(&g_cfg, cfg_say, NULL);   /* omcid.sh's decision lines, once (the identity one reads the log) */
	doc_write();
	return rc;
}

/* ======================================================================= the equipment group's daemon hooks */
static int g_sfp_fd[2] = { -1, -1 };
static int hook_sfp_ioctl(void *user, u32 dev, u32 cmd, void *payload, u32 size)
{
	struct gpon_exchange x;
	char path[24];
	(void)user;
	if (dev >= 2u)
		return -1;
	if (g_sfp_fd[dev] < 0) {
		snprintf(path, sizeof path, "/dev/sfp_eeprom%u", dev);
		g_sfp_fd[dev] = open(path, O_RDWR | O_CLOEXEC);   /* CLOEXEC (a daemon's device fd leaked into its children) */
		if (g_sfp_fd[dev] < 0)
			return -1;
	}
	x.error = 0;
	x.length = size;
	x.p_data = payload;
	if (ioctl(g_sfp_fd[dev], cmd, &x) != 0)
		return -1;
	return x.error;
}


static void envrec_note(const char *name, int r, const char *buf, u32 cap)
{
	for (u32 i = 0; g_envrec_on && i < 2; i++)
		if (str_eq(name, g_envrec_name[i])) {
			g_envrec[i].seen = true;
			g_envrec[i].rc = r;
			memset(g_envrec[i].v, 0, sizeof g_envrec[i].v);
			if (r == 0)
				for (u32 k = 0; k < cap && k < sizeof g_envrec[i].v - 1 && buf[k]; k++)
					g_envrec[i].v[k] = buf[k];
		}
}

static int hook_env_get_raw(void *user, const char *name, char *buf, u32 cap);
static int hook_env_get(void *user, const char *name, char *buf, u32 cap)
{
	int r = hook_env_get_raw(user, name, buf, cap);
	envrec_note(name, r, buf, cap);
	return r;
}

/* a configured LOID / LOID password the inits read instead of the env — recorded exactly as an env read, so the
 * reload's plan (plan_loid) compares what the build PRESENTED, whichever source it came from */
static void cred_seen(const char *name, const char *value)
{
	envrec_note(name, 0, value, (u32)strlen(value) + 1u);
}

static struct omng_uenv g_envsnap;
static u32 g_envsnap_depth;
static bool g_envsnap_open;

static void env_phase_begin(void)
{
	g_envsnap_depth++;
}

static void env_phase_end(void)
{
	if (!g_envsnap_depth || --g_envsnap_depth)
		return;
	omng_uenv_release(&g_envsnap);
	g_envsnap_open = false;
}

static int hook_env_get_raw(void *user, const char *name, char *buf, u32 cap)
{
	struct omng_uenv x;
	const char *val = NULL;
	char out[66], *eq, *v;
	(void)user;
	memset(&x, 0, sizeof x);
	out[0] = 0;
	/* fw_printenv's output: "name=value\n" when the env holds the name, nothing otherwise (no env, no such name) */
	if (g_envsnap_depth) {
		if (!g_envsnap_open && omng_uenv_open(&g_envsnap, NULL, NULL, 0, false, 5000, "omcid") == 0) {
			omng_uenv_unlock(&g_envsnap);   /* the copies stay mapped and readable (omng_env.h) */
			g_envsnap_open = true;
		}
		if (g_envsnap_open)
			val = uenv_getvar(&g_envsnap.e, name);
	} else if (omng_uenv_open(&x, NULL, NULL, 0, false, 5000, "omcid") == 0) {
		val = uenv_getvar(&x.e, name);
	}
	if (val)
		(void)snprintf(out, sizeof out, "%s=%s\n", name, val);   /* fread(buf, 1, 65, f): the first 65 bytes */
	omng_uenv_release(&x);
	if (!out[0])
		return OMCID_ENV_ABSENT;
	eq = strchr(out, '=');
	if (!eq || eq == out || eq[1] == 0 || eq[1] == '\n')
		return OMCID_ENV_ABSENT;          /* %*[^=] needs one char, %64[^\n] needs one */
	v = eq + 1;
	{
		u32 k = 0;
		while (v[k] && v[k] != '\n' && k < 64u)
			k++;
		v[k] = 0;
	}
	for (u32 i = 0; i < cap; i++) {           /* strncpy(dst, value, n) */
		buf[i] = *v ? *v++ : 0;
	}
	return 0;
}

static int hook_estop_set(void *user, u8 state)
{
	int r;
	(void)user;
	r = omng_estop_store(state != 0);
	if (r)
		say("[omcid] the OLT's emergency stop (%s) could not be saved in %s (%d)", state ? "on" : "off", OMNG_ESTOP_PATH, r);
	else if (state)
		say("[omcid] the OLT switched the module off (emergency stop): it stays off the PON after a restart until the OLT "
		    "ends the stop");
	else
		say("[omcid] the OLT ended its emergency stop");
	return r;
}

static int hook_olt_type_get(void *user, char *buf, u32 cap)
{
	char t[16];
	long n;
	u32 k = 0;
	(void)user;
	n = io_read_file(OMCID_OLT_TYPE_PATH, t, sizeof t);
	if (n <= 0)
		return OMCID_ENV_ABSENT;
	while (t[k] && t[k] != '\n' && t[k] != '\r')
		k++;
	t[k] = 0;
	if (!k)
		return OMCID_ENV_ABSENT;
	if (cap)
		strlcpy(buf, t, cap);
	return 0;
}

static int hook_olt_type_set(void *user, const char *value)
{
	char line[16];
	int n, r;
	(void)user;
	n = snprintf(line, sizeof line, "%s\n", value);
	if (n <= 0 || (u32)n >= sizeof line)
		return -EINVAL;
	(void)mkdir("/etc/omci-ng", 0755);
	r = io_replace_file(OMCID_OLT_TYPE_PATH, line, (size_t)n, 0644);
	if (r)
		say("[omcid] olt_type %s: %s not written (%d)", value, OMCID_OLT_TYPE_PATH, r);
	else
		say("[omcid] olt_type %s stored in %s (read by onu.sh at the next boot)", value, OMCID_OLT_TYPE_PATH);
	return r;
}

static long hook_olt_load(void *user, char *buf, u32 cap)
{
	(void)user;
	return io_read_file(OMCID_OLT_KEPT_PATH, buf, cap);
}

static int hook_olt_store(void *user, const char *line, u32 len)
{
	int r;
	(void)user;
	(void)mkdir("/etc/omci-ng", 0755);
	r = io_replace_file(OMCID_OLT_KEPT_PATH, line, len, 0644);
	if (r)
		say("[omcid] the OLT the module serves: %s not written (%d)", OMCID_OLT_KEPT_PATH, r);
	return r;
}

static bool g_olt_rereg;
static void hook_olt_reregister(void *user, const char *line)
{
	(void)user;
	g_olt_rereg = true;
	say("[omcid] %s", line);
}

static u64 hook_olt_now(void *user) { (void)user; return mono_ms(); }

static const struct omcid_olt_hooks g_olt_hooks = {
	.load = hook_olt_load,
	.store = hook_olt_store,
	.reregister = hook_olt_reregister,
	.now_ms = hook_olt_now,
};

/* the upstream grant scheme's record (written whole: temp + fsync + rename), gtc_alarm, the clock */
static bool hook_soe_read(void *user, const char *path, char *out, u32 cap)
{
	long n;
	(void)user;
	n = cap ? io_read_file(path, out, cap - 1u) : -1;
	if (n < 0)
		return false;
	out[n] = 0;
	return true;
}

static bool hook_soe_write(void *user, const char *path, const char *text)
{
	int r;
	(void)user;
	(void)mkdir("/etc/omci-ng", 0755);
	r = io_replace_file(path, text, (u32)strlen(text), 0644);
	if (r)
		say("[omcid] the upstream timing record: %s not written (%d)", path, r);
	return r == 0;
}

static u32 hook_soe_wall(void *user) { (void)user; return (u32)time(NULL); }

static const struct omcid_soe_hooks g_soe_hooks = { NULL, hook_soe_read, hook_soe_write, hook_soe_wall };

/* the 1490 nm reading at each change of the ANI-G low-Rx alarm — read through the optic driver's CLI on omcid's
 * own optic handle, with the three gets that only copy driver state (mm_1490_optical_power_get, mm_1490_optical_voltage_get,
 * bosa_rx_cfg_get). The CLI, not the typed ioctls: the typed voltage get hands userland 2 of its 4 bytes (stock's table,
 * kept), the CLI prints the whole value. Diagnostic values only. */
static char g_rxlow_reply[GPON_CLI_BUF];

/* one CLI command into g_rxlow_reply ("" when it failed) */
static void rxlow_cli(const char *cmd)
{
	if (gpon_cli(g_ctx.optic_fd, GPON_OPTIC, cmd, g_rxlow_reply, sizeof g_rxlow_reply) <= 0)
		g_rxlow_reply[0] = 0;
}

/* the decimal after " key=" in g_rxlow_reply, "?" when absent */
static void rxlow_pick(const char *key, char out[12])
{
	const char *p = strstr(g_rxlow_reply, key);
	u32 i = 0;
	if (p)
		for (p += strlen(key); i < 11u && *p >= '0' && *p <= '9'; p++)
			out[i++] = *p;
	if (i == 0)
		out[i++] = '?';
	out[i] = 0;
}

static void rxlow_say(const char *what)
{
	char pw[12], v[12], lo[12], hi[12];
	u64 t = mono_ms();
	rxlow_cli("mm1490opg");
	rxlow_pick(" power_val=", pw);
	rxlow_cli("mm1490ovg");
	rxlow_pick(" voltage_fine_val=", v);
	rxlow_cli("bosarcg");
	rxlow_pick(" power_threshold_low=", lo);
	rxlow_pick(" power_threshold_high=", hi);
	say("[omcid] Low received optical power alarm %s at uptime %llu.%03llu s: power_val=%s voltage_fine_val=%s "
	    "power_threshold_low=%s power_threshold_high=%s", what, (unsigned long long)(t / 1000u),
	    (unsigned long long)(t % 1000u), pw, v, lo, hi);
}

static void hook_rxlow(struct omci_ctx *ctx, bool active)
{
	(void)ctx;
	rxlow_say(active ? "raised" : "cleared");
}

static u64 hook_clock_us(void *user) { (void)user; return mono_us(); }

static struct { bool used; u64 due; u16 cls, inst, tci; u8 dev; } g_tests[8];
static int hook_test_defer(void *user, u32 delay_ms, u16 class_id, u16 instance, u16 tci, u8 dev_id)
{
	(void)user;
	for (u32 i = 0; i < ARRAY_LEN(g_tests); i++)
		if (!g_tests[i].used) {
			g_tests[i].used = true;
			g_tests[i].due = mono_ms() + delay_ms;
			g_tests[i].cls = class_id;
			g_tests[i].inst = instance;
			g_tests[i].tci = tci;
			g_tests[i].dev = dev_id;
			return 0;
		}
	return -1;
}

static u64 tests_next_due(void)
{
	u64 d = 0;
	for (u32 i = 0; i < ARRAY_LEN(g_tests); i++)
		if (g_tests[i].used && (!d || g_tests[i].due < d))
			d = g_tests[i].due;
	return d;
}

static void tests_run(u64 now)
{
	static u8 frame[OMCI_FRAME_MAX];
	for (u32 i = 0; i < ARRAY_LEN(g_tests); i++) {
		int n;
		if (!g_tests[i].used || g_tests[i].due > now)
			continue;
		g_tests[i].used = false;
		n = omcid_equip_test_result(&g_ctx, g_tests[i].cls, g_tests[i].inst, g_tests[i].tci, g_tests[i].dev, frame,
					    sizeof frame);
		if (n > 0 && omci_tx(&g_ctx, frame, (u32)n) != 0)
			say("[omcid] Test result send failed");
	}
}

/* reboot mechanism of omci-utils-ng
 * (src/common/omng_reboot.h: clean reboot, watchdog stop, sysrq-b) through its applet, which detaches and returns */
static int hook_reboot(void *user, u32 delay_ms)
{
	char d[12];
	/* --why: the reason in syslog and in the kernel-log line that survives the reboot */
	const char *argv[] = { "omng", "reboot_unit", "--who", "omcid", "--why", "the OLT sent an OMCI reboot command", "--delay", d,
			       NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int pid, st;
	(void)user;
	snprintf(d, sizeof d, "%u", (delay_ms + 999u) / 1000u);
	pid = proc_spawn(argv, NULL, &io, NULL);
	if (pid < 0)
		return -1;
	st = proc_wait(pid, 10000);
	return st == 0 ? 0 : -1;
}

static const struct omcid_equip_hooks g_equip_hooks = {
	.user = NULL,
	.sfp_ioctl = hook_sfp_ioctl,
	.env_get = hook_env_get,
	.estop_set = hook_estop_set,
	.olt_type_get = hook_olt_type_get,
	.olt_type_set = hook_olt_type_set,
	.clock_us = hook_clock_us,
	.test_defer = hook_test_defer,
	.reboot = hook_reboot,
	.uni_lock = omci_api_pptp_ethernet_uni_disabled,
};

static int misc_env_get(const char *name, char *out, u32 len)
{
	return hook_env_get(NULL, name, out, len);
}

/* ======================================================================= the other groups' daemon hooks */
static int notify_tx(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	int t = omci_tx(ctx, frame, len);
	if (t)
		say("[omcid] notification send failed: %d", t);
	else
		omcid_api_ev_notify(frame, len);
	return t;
}

static int pm_notify_tx(struct omci_ctx *ctx, const u8 *frame, u32 len, void *user)
{
	(void)user;
	return notify_tx(ctx, frame, len);
}

static long pm_iphost_read(const char *path, char *buf, u32 cap, void *user)
{
	(void)user;
	return io_read_file(path, buf, cap);
}
static struct omcid_pm_iphost_files pm_iphost_files = { pm_iphost_read, NULL };

static long swimage_proc_mtd(void *user, char *buf, u32 cap)
{
	(void)user;
	return io_read_file("/proc/mtd", buf, cap);
}

static int swimage_test_mode(void *user, bool on)
{
	char tm[32];
	(void)user;
	memset(tm, 0, sizeof tm);
	strlcpy(tm, on ? "omci_download_enable=1" : "omci_download_enable=0", sizeof tm);
	return omci_api_issue_fd(&g_ctx, OMCID_FD_ONU_EV, OMCID_IOC_ONU_TEST_MODE_SET, tm, sizeof tm);
}

static u64 g_rereg_due;
static char g_rereg_why[65];
static int swimage_reregister(void *user, u32 delay_ms, const char *why)
{
	(void)user;
	g_rereg_due = mono_ms() + delay_ms;
	if (!g_rereg_due)
		g_rereg_due = 1;
	strlcpy(g_rereg_why, why ? why : "", sizeof g_rereg_why);
	return 0;
}

/* gpon.onu.olt_fw_download's mode at the start: the configuration's, as the start's resolve read it — the value every reload
 * compares (omcid_rl_swdl_mode). A -p start resolves no option: it reads this one alone, `refuse` exactly = REFUSE, anything
 * else (absent: the default) = PRETEND */
static u32 swimage_mode_at_start(void)
{
	char v[32];
	if (g_cfg.from_uci)
		return omcid_rl_swdl_mode(&g_cfg);
	if (omcid_glue_uci_get("gpon.onu.olt_fw_download", v, sizeof v) >= 0 && str_eq(v, "refuse"))
		return OMCID_SWDL_REFUSE;
	return OMCID_SWDL_PRETEND;
}

/* what is done to an entity the MIB template marks inactive ('*'): omcid drives nothing for it and says so, a line each for the
 * first few and one line for the rest at the end of the MIB build (hook_rest) — a template may hold thousands */
#define HOOK_SAID 4u
static u32 g_hooked;                /* since the last MIB build ended */
static void hook(struct omci_ctx *ctx, const char *what, u16 class_id, u16 instance)
{
	(void)ctx;
	if (g_hooked++ < HOOK_SAID)
		say("[omcid-hook] cmd %s class %u instance %u", what, class_id, instance);
}

static void hook_rest(void)
{
	if (g_hooked > HOOK_SAID)
		say("[omcid-hook] and %u more for the template's inactive managed entities", (unsigned)(g_hooked - HOOK_SAID));
	g_hooked = 0;
}

static void owner_fw_version(void)
{
	u8 b[96];
	u32 n = omng_ident_decode(g_cfg.olt_fw_version, b, sizeof b);
	omcid_swimage_owner_version(&g_mib, b, n > sizeof b ? (u32)sizeof b : n);
}

static void record_apply(void)
{
	static const char *const off[] = { "0", "no", "off", "false", "disabled" };
	char t[16];
	bool on = true;
	if (omcid_glue_uci_get("gpon.onu.omci_record", t, sizeof t) >= 0)
		for (u32 i = 0; i < ARRAY_LEN(off); i++)
			if (str_eq(t, off[i]))
				on = false;
	omcid_log_enable(on);
}

static void core_log(const char *fmt, int v) { say(fmt, v); }
static int core_tx(struct omci_ctx *ctx, const u8 *frame, u32 len) { return omci_tx(ctx, frame, len); }

static int frame_in(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len)
{
	return omcid_core_rx(ctx, mib, frame, len, core_tx, core_log);
}

static void api_status(const struct omcid_rb_ops *rb)
{
	struct omcid_doc_env e = doc_env(mono_ms());
	omcid_doc_members(rb, OMCID_DOC_DAEMON, &g_cfg, &g_opts, &g_doc, &e);
	omcid_doc_members(rb, OMCID_DOC_PERSONA, &g_cfg, &g_opts, &g_doc, &e);
	omcid_doc_members(rb, OMCID_DOC_OWNER, &g_cfg, &g_opts, &g_doc, &e);
}

/* `profile_export` — the export of the APPLIED configuration's profile (what the OLT saw): its four members
 * (device, model, based_on, changes), or {ok false, error, detail} when it cannot be exported */
static bool api_profile_export(const struct omcid_rb_ops *rb, char *why, u32 cap)
{
	return omcid_profile_export_rb(rb, &g_cfg, why, cap) == 0;
}

static void cli_stdout(const char *text, u32 len) { (void)io_write_all(1, text, len); }

static long swiu_size(const char *path)
{
	struct stat st;
	if (stat(path, &st) != 0)
		return -1;
	return (long)st.st_size;
}

static long swiu_read(const char *path, u32 off, u8 *buf, u32 n)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	long r = 0;
	if (fd < 0)
		return -1;
	if (n && (r = pread(fd, buf, n, off)) < 0)
		r = -errno;
	close(fd);
	return r;
}
static const struct omcid_cli_file_ops swiu_files = { swiu_size, swiu_read };

/* ======================================================================= the UCI start's inputs */
static long cfg_uci_get(void *user, const char *path, char *out, u32 cap)
{
	(void)user;
	return omcid_glue_uci_get(path, out, cap);
}

/* `fw_printenv NAME` — the equipment group's env read (by bare name: omcid's PATH, the firmware guard's dir first) */
static int cfg_env_get(void *user, const char *name, char *out, u32 cap)
{
	return hook_env_get(user, name, out, cap);
}

static bool cfg_is_file(void *user, const char *path)
{
	struct stat st;
	(void)user;
	return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

/* netifd's device of lct for Phase 4's -g (THE LCT device rule, gpon_keys.c gk_lct_device) — at most 2 s */
static int cfg_lct_netifd(void *user, char *out, u32 cap)
{
	(void)user;
	return omcid_glue_net_device("lct", out, cap, 2000);
}

static struct omcid_cfg_io g_cfg_io = { NULL, cfg_uci_get, cfg_env_get, cfg_is_file, cfg_lct_netifd, 0 };

/* ONE resolve = one batch of UCI reads — each package loaded once,
 * the values of one moment of the files */
static void cfg_resolve_batch(struct omcid_cfg *c, u32 given, bool fallback)
{
	omcid_glue_uci_batch_begin();
	if (fallback)
		omcid_cfg_resolve_fallback(c, given, &g_cfg_io);
	else
		omcid_cfg_resolve(c, given, &g_cfg_io);
	omcid_glue_uci_batch_end();
}


/* the option words of a resolve, in front of the REAL command line's, through the one parser (as the start does) */
static int opts_from(const struct omcid_cfg *c, struct omcid_opts *o, strbuf *out)
{
	static char *cargv[OMCID_CFG_ARGV_MAX + 64];
	int n = 0;
	cargv[n++] = g_argv[0];
	for (int i = 0; i < c->argc; i++)
		cargv[n++] = (char *)c->argv[i];
	for (int i = 1; i < g_argc && n < (int)ARRAY_LEN(cargv); i++)
		cargv[n++] = g_argv[i];
	return omcid_opts_parse(o, n, cargv, out);
}

#define RQ_MAX 6u
enum { RQ_RELOAD = 1, RQ_REREG = 2 };
static struct rq {
	int  kind;
	char by[40];
	char reason[65];
	bool dry, cred;
	bool ubus;                    /* answer slot `slot` */
	u32  slot;
} g_rq[RQ_MAX];
static u32 g_nrq;

static void rq_push(int kind, const char *by, const char *reason, bool dry, bool cred, bool ubus, u32 slot)
{
	struct rq *r;
	if (g_nrq >= RQ_MAX) {
		say("[omcid] a %s request (by %s) was dropped: %u requests are already waiting", kind == RQ_RELOAD ? "reload" :
		    "re-registration", by, (unsigned)RQ_MAX);
		if (ubus) {
			struct omcid_glue_reply rp;
			memset(&rp, 0, sizeof rp);
			rp.result = "failed";
			omcid_glue_ubus_reply(slot, &rp);
		}
		return;
	}
	r = &g_rq[g_nrq++];
	memset(r, 0, sizeof *r);
	r->kind = kind;
	strlcpy(r->by, by, sizeof r->by);
	strlcpy(r->reason, reason ? reason : "", sizeof r->reason);
	r->dry = dry;
	r->cred = cred;
	r->ubus = ubus;
	r->slot = slot;
}

static bool rq_pop(struct rq *out)
{
	if (!g_nrq)
		return false;
	*out = g_rq[0];
	memmove(&g_rq[0], &g_rq[1], (g_nrq - 1u) * sizeof g_rq[0]);
	g_nrq--;
	return true;
}

/* the deferred Test results belong to the MEs a rebuild drops (a new process starts with none) */
static void tests_drop(void)
{
	memset(g_tests, 0, sizeof g_tests);
}

/* the ONU FIFO's OMCI frames of the session being ended are dropped (step 4); the other events go where the loop sends them */
static void rr_drain(void *user)
{
	static u8 frame[OMCI_FRAME_MAX];
	u32 dropped = 0;
	(void)user;
	for (u32 guard = 0; guard < 512u; guard++) {
		u32 rlen = 0, id = 0;
		int got = omci_rx_event(&g_ctx, &id, frame, sizeof frame, &rlen);
		if (got <= 0)
			break;
		if (id == OMCID_EV_INTERVAL_END)
			omcid_pm_interval_end_event(&g_ctx, &g_mib);
		else if (id != OMCID_EV_OMCI)
			(void)omcid_alarm_onu_event(&g_ctx, id, frame, rlen);
		else
			dropped++;
	}
	if (dropped)
		say("[omcid] re-registration: %u OMCI message(s) of the ended session dropped", dropped);
}

static void rr_sleep(void *user, u32 ms) { (void)user; mono_sleep_ms(ms); }
static u64 rr_now(void *user) { (void)user; return mono_ms(); }

static u8 iop_by_of(const struct omcid_cfg *c)
{
	return (c->iop_src == OMCID_SRC_UCI || c->iop_src == OMCID_SRC_ARGV) ? OMCID_IOP_BY_OWNER
	     : (c->iop_src == OMCID_SRC_PERSONA) ? OMCID_IOP_BY_MODEL : OMCID_IOP_BY_NONE;
}

/* step 7's "the new configuration into ctx" (before the start-up's driver steps and the MIB create) */
static void rr_apply(struct omci_ctx *ctx, void *user)
{
	(void)user;
	if (g_have_new) {
		omcid_cfg_copy(&g_cfg, &g_ncfg);
		(void)opts_from(&g_cfg, &g_opts, NULL);
		g_have_new = false;
	}
	omcid_profile_set(&g_cfg.prof);   /* the new configuration's profile, before the MIB build */
	omcid_omcc_set(ctx, g_cfg.prof.omcc_run);
	ctx->iop_mask = g_opts.iop_mask;
	ctx->iop_by = iop_by_of(&g_cfg);
	ctx->run.lct_port = g_opts.lct_port;
	ctx->run.tmpl_path = g_opts.mib_path;
	if (g_new_swdl_set) {
		omcid_swimage_mode_set(g_new_swdl);
		g_new_swdl_set = false;
	}
	if (omcid_swimage_reboot_read() < 0)
		say("[omcid] re-registration: the software image state is unreadable (ME 7 reports image 0 active)");
	omcid_oltreq_publish();
}

static struct omcid_cfg g_pcfg;     /* a reload's previous configuration (what its failed build falls back to) */
static u32  g_pswdl;                /* ... and ME 7's download mode then */
static bool g_pdefaults;            /* ... and whether that one was itself the defaults fallback */
static bool g_rr_adopt;             /* the running re-registration adopts a new configuration (g_pcfg holds the old) */
static bool g_rr_fell_back;         /* its build fell back */
static bool g_on_defaults;          /* the MIB in force was built from the shipped defaults (a fallback) */
static struct omcid_cfg g_refcfg;   /* the configuration the MIB could not be built from (the last fallback's) ... */
static struct omcid_opts g_refopts; /* ... its parsed options (pointing into g_refcfg) */
static bool g_have_ref;             /* g_refcfg holds one: a reload that resolves to it again is not built again */

/* the configuration in g_cfg could not be built: kept as the refused one (a reload of the same settings is not retried) */
static void fb_keep_refused(void)
{
	omcid_cfg_copy(&g_refcfg, &g_cfg);
	(void)opts_from(&g_refcfg, &g_refopts, NULL);
	g_have_ref = true;
}

static void fb_record(const char *when, int rc)
{
	const char *t = mib_base();
	g_doc.fb_have = true;
	g_doc.fb_when = when;
	g_doc.fb_running = "none";
	g_doc.fb_mono_s = (u32)(mono_ms() / 1000u);
	g_doc.fb_rc = rc;
	g_doc.fb_line = g_doc.loaded == 0 ? g_doc.err_line : 0;
	{
		const char *e = g_doc.loaded == 0 ? g_doc.error : "";
		if (!strncmp(e, "[omcid] ", 8))
			e += 8;   /* the loader's message carries the log prefix */
		strlcpy(g_doc.fb_error, e, sizeof g_doc.fb_error);
	}
	strlcpy(g_doc.fb_template, t, sizeof g_doc.fb_template);
	g_doc.fb_omcc = g_opts.omcc;
}

/* what the failed build was, in plain words: "OMCC version 128, MIB file data_1v_8q.ini, line 15: Managed Entity …" */
static void fb_what(char *out, u32 cap)
{
	strbuf sb;
	sb_init(&sb, out, cap);
	sb_printf(&sb, "OMCC version %u, MIB file %s", (unsigned)g_doc.fb_omcc, g_doc.fb_template);
	if (g_doc.fb_line)
		sb_printf(&sb, ", line %u", (unsigned)g_doc.fb_line);
	sb_printf(&sb, ": %s", g_doc.fb_error[0] ? g_doc.fb_error : "error");
	if (!strstr(g_doc.fb_error, "error "))
		sb_printf(&sb, " (error %d)", g_doc.fb_rc);
}

/* the failed build torn down, the shipped defaults resolved into g_cfg / g_opts, the MIB rebuilt (apply puts g_opts into ctx) */
static int fb_defaults(void (*apply)(struct omci_ctx *ctx, void *user))
{
	int rc;
	omcid_rereg_teardown(&g_ctx, &g_mib);
	cfg_resolve_batch(&g_cfg, g_given_argv, true);
	(void)opts_from(&g_cfg, &g_opts, NULL);
	rc = omcid_rereg_build(&g_ctx, &g_mib, apply, NULL);
	g_on_defaults = true;
	g_doc.fb_running = rc == 0 ? "defaults" : "none";
	return rc;
}

/* the start's apply (omcid_rereg_build's): the defaults' -o / -i / -g / template into ctx, as main did for the configuration */
static void fb_start_apply(struct omci_ctx *ctx, void *user)
{
	(void)user;
	omcid_profile_set(&g_cfg.prof);
	omcid_omcc_set(ctx, g_cfg.prof.omcc_run);
	ctx->iop_mask = g_opts.iop_mask;
	ctx->iop_by = iop_by_of(&g_cfg);
	ctx->run.lct_port = g_opts.lct_port;
	ctx->run.tmpl_path = g_opts.mib_path;
}

/* the start: rc = the configuration's failed build; returns the fallback's */
static int start_fallback(int rc)
{
	char what[320];
	fb_record("start", rc);
	fb_what(what, sizeof what);
	say("[omcid] The MIB cannot be built from the settings (%s). omcid starts with the default settings instead, so the "
	    "module stays reachable; correct the setting and apply it again.", what);
	fb_keep_refused();
	rc = fb_defaults(fb_start_apply);
	if (rc)
		say("[omcid] The MIB cannot be built from the default settings either (error %d).", rc);
	doc_write();
	return rc;
}

/* step 2 (the line still on): the old MIB's destroys, and the deferred Test results of the MEs they drop */
static void rr_teardown(void *user)
{
	(void)user;
	tests_drop();
	g_rereg_due = 0;   /* a pending ME 7 re-registration (the Activate's "reboot") is this one: not a second */
	g_olt_rereg = false;   /* and so is a pending change of mode's (its build takes the kept OLT) */
	omcid_rereg_teardown(&g_ctx, &g_mib);
}

static int rr_build_env(void *user);
static int rr_build(void *user)
{
	int rc;
	env_phase_begin();
	rc = rr_build_env(user);
	env_phase_end();
	return rc;
}

static int rr_build_env(void *user)
{
	int rc;
	(void)user;
	rc = omcid_rereg_build(&g_ctx, &g_mib, rr_apply, NULL);
	if (rc == 0) {
		if (g_rr_adopt || !g_on_defaults)
			g_doc.fb_have = false;
		if (g_rr_adopt) {
			g_on_defaults = false;
			g_have_ref = false;
		}
		return 0;
	}
	if (!g_cfg.from_uci && !g_rr_adopt)
		return rc;               /* the argv start: no configuration to fall back from */
	g_rr_fell_back = true;
	fb_record("reload", rc);
	fb_keep_refused();
	if (g_rr_adopt) {
		omcid_rereg_teardown(&g_ctx, &g_mib);
		omcid_cfg_copy(&g_cfg, &g_pcfg);
		(void)opts_from(&g_cfg, &g_opts, NULL);
		omcid_swimage_mode_set(g_pswdl);
		rc = omcid_rereg_build(&g_ctx, &g_mib, rr_apply, NULL);
		g_on_defaults = g_pdefaults;
		g_doc.fb_running = rc != 0 ? "none" : g_pdefaults ? "defaults" : "previous";
	}
	if (rc != 0 && g_cfg.from_uci)
		rc = fb_defaults(rr_apply);
	return rc;
}

static void log_target_open(const char *want)
{
	int rc, rd = 0;
	if (!want)
		return;
	/* the one already written (a reload back onto the target a fallback chose): kept, not emptied by a re-open */
	rc = g_log.fd >= 0 && str_eq(g_log.path, want) ? 0 : omcid_logcap_open(&g_log, &g_log_ops, want, OMCID_LOG_CAP);
	if (rc >= 0) {
		g_doc.log_in_use = NULL;
		return;
	}
	/* the default target, unless it is the one that failed or the one already written (re-opening it would empty it) */
	if (!str_eq(want, OMCID_CFG_LOG_FILE) && !(g_log.fd >= 0 && str_eq(g_log.path, OMCID_CFG_LOG_FILE)))
		rd = omcid_logcap_open(&g_log, &g_log_ops, OMCID_CFG_LOG_FILE, OMCID_LOG_CAP);
	g_doc.log_in_use = g_log.fd >= 0 ? g_log.path : "";
	if (g_log.fd >= 0)
		say("[omcid] The log cannot be written to %s (%s): it goes to %s instead.", want, strerror(-rc), g_log.path);
	else if (rd < 0)
		say("[omcid] The log cannot be written to %s (%s) nor to %s (%s): it goes to the system log only.", want,
		    strerror(-rc), OMCID_CFG_LOG_FILE, strerror(-rd));
	else
		say("[omcid] The log cannot be written to %s (%s): it goes to the system log only.", want, strerror(-rc));
}

/* a resolved configuration's option words parsed into o (opts_from); 0, or -1 with the parser's refusal in why — the last line it
 * printed ("[omcid] Invalid value for argument '-o'") */
static int opts_of(const struct omcid_cfg *c, struct omcid_opts *o, char *why, u32 cap)
{
	char msg[512];
	strbuf sb;
	char *l = msg, *nl;
	sb_init(&sb, msg, sizeof msg);
	if (opts_from(c, o, &sb) == 0)
		return 0;
	msg[sizeof msg - 1] = 0;
	while ((nl = strchr(l, '\n')) && nl[1])
		l = nl + 1;
	if ((nl = strchr(l, '\n')))
		*nl = 0;
	strlcpy(why, l, cap);
	return -1;
}

/* a fresh resolve into g_ncfg / g_nopts; 0, or -1 with the parser's message in why (a value the start would have refused) */
static void lib_refresh(bool start);
static void lib_keep(void);      /* the cache sweep */
static int resolve_new(char *why, u32 cap)
{
	if (omcid_glue_uci_pkg_ok("gpon") != 0) {
		strlcpy(why, "/etc/config/gpon cannot be read: the running configuration is kept", cap);
		return -1;
	}
	lib_refresh(false);   /* the library (and the local profiles) as the files hold it now */
	cfg_resolve_batch(&g_ncfg, g_given_argv, false);
	return opts_of(&g_ncfg, &g_nopts, why, cap);
}

static struct omcid_cfg g_dcfg;
static struct omcid_opts g_dopts;
static struct omng_draft g_draft;
static bool api_profile_resolve(const struct omcid_rb_ops *rb, const char *text, u32 n, char *why, u32 cap)
{
	bool ok = false;
	int rc;
	if (!g_cfg.from_uci) {
		strlcpy(why, "omcid was started with -p (the vendor's start-up arguments): it reads no configuration a draft could change", cap);
		return false;
	}
	if (omng_draft_parse(text, n, &g_draft, why, cap) != 0)
		return false;
	if (omcid_glue_uci_pkg_ok("gpon") != 0) {
		strlcpy(why, "/etc/config/gpon cannot be read", cap);
		return false;
	}
	omcid_glue_uci_batch_begin();
	rc = omcid_cfg_resolve_draft(&g_dcfg, g_given_argv, &g_cfg_io, &g_draft, g_cfg.serial_prefix, why, cap);
	omcid_glue_uci_batch_end();
	if (rc == 0 && opts_of(&g_dcfg, &g_dopts, why, cap) == 0) {
		omcid_profile_draft_render(rb, &g_cfg, &g_opts, &g_dcfg, &g_dopts, &g_draft, &g_mib);
		ok = true;
	}
	explicit_bzero(&g_dcfg, sizeof g_dcfg);
	lib_keep();   /* an OEM table the draft's base merged goes now (memory = the persona in force's) */
	return ok;
}

static void plan_loid(struct omcid_rl_plan *p)
{
	const struct omcid_ident *id = g_have_new ? &g_ncfg.id : omcid_ident_get();
	for (u32 i = 0; i < 2; i++) {
		char v[66];
		int r;
		if (!g_envrec[i].seen)
			continue;
		memset(v, 0, sizeof v);
		if (omcid_ident_cred(id, g_envrec_name[i], v, sizeof v - 1))
			r = 0;
		else
			r = hook_env_get_raw(NULL, g_envrec_name[i], v, sizeof v - 1);
		if (r != g_envrec[i].rc || (r == 0 && memcmp(v, g_envrec[i].v, sizeof v)))
			omcid_rl_add(p, g_envrec_name[i]);
		explicit_bzero(v, sizeof v);
	}
}

/* the EEPROM identity drift: what an ONU-G / ONU2-G init would present now vs what the MIB holds */
static void plan_eeprom_id(struct omcid_rl_plan *p)
{
	static const struct { u16 cls; u32 which, len; const char *key; } F[2] = {
		{ 256, 0, 4, "vendor_id" }, { 257, 1, 20, "equipment_id" } };
	for (u32 i = 0; i < 2; i++) {
		u8 now[20];
		struct me *me = mib_me_find(&g_mib, F[i].cls, 0);
		if (me && omcid_equip_id_now(F[i].which, now) && memcmp(now, me->data, F[i].len))
			omcid_rl_add(p, F[i].key);
	}
}

static void doc_reasons(const struct omcid_rl_plan *p, const struct omcid_cred *cred)
{
	g_doc.rr_n = 0;
	for (u32 i = 0; i < p->n && g_doc.rr_n < OMCID_DOC_RR_MAX; i++)
		g_doc.rr_reasons[g_doc.rr_n++] = p->rereg[i];
	if (cred->asked && cred->sn && g_doc.rr_n < OMCID_DOC_RR_MAX)
		g_doc.rr_reasons[g_doc.rr_n++] = "nSerial";
	if (cred->asked && cred->pw && g_doc.rr_n < OMCID_DOC_RR_MAX)
		g_doc.rr_reasons[g_doc.rr_n++] = "ploam_password";
}

static void rq_run(const struct rq *r)
{
	static struct omcid_rl_plan p;
	struct omcid_cred cred;
	struct omcid_rr_res rr;
	struct omcid_glue_reply rp;
	const char *keys[OMCID_DOC_RR_MAX], *ref_key[OMCID_RL_REF_MAX], *ref_why[OMCID_RL_REF_MAX];
	char why[160], reasons[256], line[512];
	bool rereg, built = true, refused_again = false;
	u32 fb_ref = 0;
	const char *result = "ok";
	u64 t0 = mono_ms();

	memset(&p, 0, sizeof p);
	p.dbg_level = -1;
	memset(&cred, 0, sizeof cred);
	memset(&rr, 0, sizeof rr);
	memset(&rp, 0, sizeof rp);
	g_have_new = false;
	g_new_swdl_set = false;
	env_phase_begin();
	if (g_cfg.from_uci) {
		if (resolve_new(why, sizeof why) == 0) {
			g_have_new = true;
			omcid_rl_plan(&p, &g_cfg, &g_opts, &g_ncfg, &g_nopts);
		} else {
			omcid_rl_refuse(&p, "configuration", why);
		}
	} else if (r->kind == RQ_RELOAD) {
		omcid_rl_refuse(&p, "configuration", "omcid was started with -p (the vendor's start-up arguments): it reads no configuration");
	}
	if (g_have_new && g_have_ref && r->kind == RQ_RELOAD && p.n) {
		static struct omcid_rl_plan q;
		memset(&q, 0, sizeof q);
		q.dbg_level = -1;
		omcid_rl_plan(&q, &g_refcfg, &g_refopts, &g_ncfg, &g_nopts);
		if (q.n == 0) {
			char rwhy[96];
			snprintf(rwhy, sizeof rwhy, "unchanged since the MIB could not be built from it (OMCC version %u, line %u)",
				 (unsigned)g_doc.fb_omcc, (unsigned)g_doc.fb_line);
			p.n = 0;
			g_have_new = false;      /* not adopted: the running configuration stays the one the MIB was built from */
			refused_again = true;
			omcid_rl_refuse(&p, "configuration", rwhy);
		}
	}
	plan_loid(&p);
	plan_eeprom_id(&p);
	cred.asked = r->cred;
	omcid_cred_plan(&g_ctx, &g_cfg_io, &cred);
	env_phase_end();
	rereg = r->kind == RQ_REREG || p.n || cred.sn || cred.pw;

	if (r->dry) {
		result = p.nref ? "partial" : "ok";
	} else {
		/* LIVE first (nothing the OLT sees) */
		if (p.dbg_level >= 0)
			(void)omcid_dbg_level_set((u32)p.dbg_level);
		if (p.swdl) {
			g_new_swdl = p.swdl_mode;
			g_new_swdl_set = true;
		}
		if (rereg) {
			struct omcid_rr_ops ops = { NULL, rr_sleep, rr_now, rr_drain, rr_teardown, rr_build };
			g_rr_adopt = g_have_new;
			g_rr_fell_back = false;
			if (g_have_new) {
				omcid_cfg_copy(&g_pcfg, &g_cfg);
				g_pswdl = omcid_swimage_mode();
				g_pdefaults = g_on_defaults;
			}
			g_doc.rr_active = true;
			g_doc.rr_have = true;
			g_doc.rr_mono_s = (u32)(t0 / 1000u);
			strlcpy(g_doc.rr_by, r->by, sizeof g_doc.rr_by);
			doc_reasons(&p, &cred);
			g_doc.rr_cred = NULL;
			doc_write();                     /* the begin: omcid.json shows the re-registration running */
			omcid_api_ev_rereg("begin", r->by, NULL);
			omcid_rereg_run(&g_ctx, &cred, &ops, &rr);
			built = rr.build_rc == 0;
			result = !built || (rr.line == 1 && !rr.up) || cred.outcome == OMCID_CRED_FAILED ? "failed"
				 : (rr.line != 1 || !rr.down || p.nref || (cred.asked && cred.outcome != OMCID_CRED_SET &&
									  cred.outcome != OMCID_CRED_SAME)) ? "partial" : "ok";
			if (g_rr_fell_back && built) {
				/* the MIB runs on the previous (or the default) settings: the new ones are refused, with the reason */
				char what[320], fbwhy[96];
				fb_what(what, sizeof what);
				snprintf(fbwhy, sizeof fbwhy, "the MIB cannot be built from it (OMCC version %u, line %u, error %d)",
					 (unsigned)g_doc.fb_omcc, (unsigned)g_doc.fb_line, g_doc.fb_rc);
				fb_ref = p.nref;
				omcid_rl_refuse(&p, "configuration", fbwhy);
				result = "refused";
				say("[omcid] The new settings were not applied (by %s): the MIB cannot be built from them (%s). The %s "
				    "settings were rebuilt instead, so the module stays reachable (pid %d).", r->by, what,
				    str_eq(g_doc.fb_running, "previous") ? "previous" : "default", (int)getpid());
			}
			g_doc.rr_active = false;
			g_doc.rr_count++;
			g_doc.rr_ms = rr.took_ms;
			g_doc.rr_result = result;
			g_doc.rr_line = omcid_rr_line_word(&rr);
			g_doc.rr_cred = cred.asked ? omcid_cred_word(&cred) : NULL;
			g_doc.rr_dg = rr.line == 1 ? "off" : NULL;   /* step 3 ran only on an enabled line */
		} else if (g_have_new) {
			omcid_cfg_copy(&g_cfg, &g_ncfg);
			(void)opts_from(&g_cfg, &g_opts, NULL);
			g_have_new = false;
			if (p.n == 0 && g_on_defaults) {
				g_on_defaults = false;
				g_have_ref = false;
				g_doc.fb_have = false;
			}
			if (p.nref)
				result = "partial";
		} else if (p.nref) {
			result = r->kind == RQ_RELOAD && !g_cfg.from_uci ? "refused" : "partial";
		}
		if (refused_again && !rereg)
			result = "refused";
		if (p.log_reopen)
			log_target_open(g_opts.log_path);
		record_apply();
		if (rereg)
			omcid_svc_line_restarted(&g_ctx);
		/* the local intent of the configuration in force now (adopted at once, by the
		 * re-registration, or kept — a fallback's or a refused reload's), recompiled at once */
		(void)omcid_svc_intent_set(&g_ctx, &g_cfg.intent);
		owner_fw_version();
		omcid_power_saving_apply(&g_ctx, &g_mib, g_cfg.ps_olt);   /* gpon.onu.power_saving, LIVE: a switch tells the driver now */
		omcid_soe_owner(g_cfg.soe_owner);         /* gpon.onu.start_offset, LIVE: the driver has it from config_onu, the keeper here */
		/* the profile of the configuration in force now — what a reload changes LIVE (the owner's answer rows, the
		 * Dying Gasp rule) answers the next OLT request; a change of anything else re-registered above (the plan), and the
		 * record is kept while the base is the same one */
		omcid_profile_set(&g_cfg.prof);
		if (r->kind == RQ_RELOAD) {
			g_doc.rl_have = true;
			g_doc.rl_rereg = rereg;
			g_doc.rl_mono_s = (u32)(t0 / 1000u);
			strlcpy(g_doc.rl_by, r->by, sizeof g_doc.rl_by);
			g_doc.rl_nlive = p.nlive;
			for (u32 i = 0; i < p.nlive && i < OMCID_DOC_RL_MAX; i++)
				g_doc.rl_live[i] = p.live[i];
			g_doc.rl_nref = p.nref;
			for (u32 i = 0; i < p.nref && i < OMCID_DOC_RL_MAX; i++) {
				g_doc.rl_ref_key[i] = p.ref[i].key;
				strlcpy(g_doc.rl_ref_why[i], p.ref[i].why, sizeof g_doc.rl_ref_why[i]);
			}
		}
		if (rereg || r->kind == RQ_RELOAD)
			doc_write();
		/* the log: ONE line per outcome that did something (a reload that changed nothing says nothing) */
		omcid_rl_reasons(&p, reasons, sizeof reasons);
		if (rereg) {
			const char *lw = omcid_rr_line_word(&rr);
			if (!built)
				say("[omcid] Re-registration (by %s: %s) FAILED: the MIB rebuild returned %d; omcid kept running (pid %d).",
				    r->by, reasons, rr.build_rc, (int)getpid());
			else if (str_eq(lw, "cycled"))
				say("[omcid] The ONU re-registered with the OLT in-process (by %s: %s): the PON line was switched off and on%s "
				    "and the MIB rebuilt in %u ms; omcid kept running (pid %d).", r->by, reasons,
				    rr.retried ? " (on at the second attempt)" : "", rr.took_ms, (int)getpid());
			else if (str_eq(lw, "failed"))
				say("[omcid] Re-registration (by %s: %s): switching the PON line back on FAILED: the ONU is off the PON; the "
				    "MIB was rebuilt; omcid kept running (pid %d).", r->by, reasons, (int)getpid());
			else
				say("[omcid] MIB rebuilt in-process (by %s: %s) in %u ms, but the ONU does not re-register: %s; omcid kept "
				    "running (pid %d).", r->by, reasons, rr.took_ms, str_eq(lw, "not_enabled") ?
				    "the PON line is not enabled" : str_eq(lw, "not_off") ? "the PON line could not be switched off" :
				    "the PON line's state cannot be read", (int)getpid());
			if (r->reason[0])
				say("[omcid] re-registration reason given by %s: %s", r->by, r->reason);
			/* the start-up's last steps (omci_api_start: with the line up the ANI exception meter's record and the
			 * SCE IP pair; the multicast core's re-init) and the `pe 0` frames of the ended session */
			if (built && rr.start_rc != 0)
				say("[omcid] re-registration: the start-up's last step failed (%d): ME 309 / 65531 Creates may answer 1 and "
				    "the multicast core was not re-initialised until omcid restarts.", rr.start_rc);
			if (rr.dropped)
				say("[omcid] re-registration: %u OMCI message(s) held by `pe 0` dropped (they belonged to the ended "
				    "session).", rr.dropped);
		}
		if (p.nlive) {
			char lv[200];
			strbuf lb;
			sb_init(&lb, lv, sizeof lv);
			for (u32 i = 0; i < p.nlive; i++)
				sb_printf(&lb, i ? ", %s" : "%s", p.live[i]);
			say("[omcid] Applied at once (by %s): %s.", r->by, lv);
		}
		for (u32 i = 0; i < p.nref; i++)
			if (!g_rr_fell_back || i != fb_ref)   /* the fallback's refusal has its own line above */
				say("[omcid] Not applied (by %s): %s — %s", r->by, p.ref[i].key, p.ref[i].why);
		omcid_cred_line(&cred, line, sizeof line);
		if (line[0])
			say("%s", line);
		{
			const char *ak[8];
			u32 na = 0;
			for (u32 i = 0; i < p.nlive && na < 8u; i++)
				ak[na++] = p.live[i];
			for (u32 i = 0; i < p.n && na < 8u; i++)
				ak[na++] = p.rereg[i];
			omcid_api_ev_applied(ak, na, rereg, r->by, result);
		}
	}
	if (r->ubus) {
		for (u32 i = 0; i < p.n && i < OMCID_DOC_RR_MAX; i++)
			keys[i] = p.rereg[i];
		for (u32 i = 0; i < p.nref; i++) {
			ref_key[i] = p.ref[i].key;
			ref_why[i] = p.ref[i].why;
		}
		rp.result = result;
		rp.dry_run = r->dry;
		rp.reregistered = rereg;
		rp.line = r->dry || !rereg ? NULL : omcid_rr_line_word(&rr);
		rp.mib = r->dry ? NULL : rereg ? (built ? "rebuilt" : "failed") : "kept";
		rp.credentials = cred.asked ? omcid_cred_word(&cred) : NULL;
		rp.took_ms = (u32)(mono_ms() - t0);
		rp.nreasons = MIN(p.n, (u32)OMCID_DOC_RR_MAX);
		rp.reasons = keys;
		rp.nlive = p.nlive;
		rp.live = p.live;
		rp.nref = p.nref;
		rp.ref_key = ref_key;
		rp.ref_why = ref_why;
		omcid_glue_ubus_reply(r->slot, &rp);
	}
	if (r->dry)
		g_have_new = false;
	omcid_cred_wipe(&cred);
}

static void shutdown_daemon(void)
{
	/* an upgrade over the running version stops the services next, or this is a restart: the MIB stays as it is in the driver, and the
	 * traffic runs until the reset at the end (omng_line.h) */
	char note[16];
	long n = io_read_file(OMNG_UPGRADE_NOTE, note, sizeof note);
	bool upgrade = n > 0 && omng_line_upgrade_near(note, n, (u32)(mono_ms() / 1000u));
	(void)unlink(OMNG_UPGRADE_NOTE);

	omcid_notify_enable(false);
	if (upgrade)
		goto close;
	mib_lock(&g_mib);
	(void)mib_destroy_ex(&g_ctx, &g_mib);
	mib_unlock(&g_mib);
	if (omci_api_uni_host_link_keep(&g_ctx) != 0)
		say("[omcid] exit: switching the host link's LAN port back on FAILED");
close:
	/* the router's DHCP / PPPoE discovery frames stop going to omcid's socket (no one would hand them on) */
	if (omcid_ut_stop(&g_ctx) != 0)
		say("[omcid] exit: clearing the DHCP / PPPoE watch on the packet engine FAILED");
	omcid_ubus_sys_flush(1000u);
	omci_ctx_close(&g_ctx);
	for (u32 i = 0; i < ARRAY_LEN(g_sfp_fd); i++)
		if (g_sfp_fd[i] >= 0) {
			(void)close(g_sfp_fd[i]);
			g_sfp_fd[i] = -1;
		}
	omcid_stats_flush();
	omcid_asked_flush();       /* the ledger's last state (olt_asked.json) */
	say(upgrade ? "[omcid] finished for an upgrade or a restart: the PON line and its services stay as they are until the module restarts" :
	    "[omcid] finished");
}

static long lib_read(void *user, const char *path, char *buf, u32 cap)
{
	(void)user;
	return io_read_file(path, buf, cap);
}

/* the names of a directory's entries, each NUL-terminated (omcid_lib_list_fn) */
static long lib_list(void *user, const char *dir, char *names, u32 cap)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	u32 o = 0;
	(void)user;
	if (!d)
		return errno == ENOENT ? -ENOENT : -EIO;
	while ((e = readdir(d)) != NULL) {
		size_t l = strlen(e->d_name) + 1u;
		if (e->d_name[0] == '.')
			continue;
		if (o + l > cap) {
			(void)closedir(d);
			return -EFBIG;
		}
		memcpy(names + o, e->d_name, l);
		o += (u32)l;
	}
	(void)closedir(d);
	return (long)o;
}

/* /var/run/omci-ng/library.json — the library as the picker reads it (every device and family, the row
 * grammar's words), a BARE document (no envelope), written at each library load: kept out of omcid.json, which is written
 * and collected often. A library that did not load writes its empty lists. Its buffer is the HEAP's, for the length of one
 * write (no other document renders into one of this size: doc_write's is the largest status document's, static) */
static void lib_doc_write(const struct omcid_library *lib)
{
	enum { CAP = OMCID_LIB_DOC_MAX };   /* the shipped library exact + the installed documents at the loader's caps */
	char *buf = malloc(CAP);
	struct omcid_rbjson j;
	strbuf sb;
	bool said = g_lib_due;
	g_lib_due = !buf;
	if (!buf) {
		if (!said)
			say("[omcid] cannot write %s (no memory)", OMCID_LIB_DOC);
		return;
	}
	sb_init(&sb, buf, CAP);
	sb_putc(&sb, '{');
	omcid_profile_library_render(omcid_rbjson_init(&j, &sb, false), lib);
	sb_puts(&sb, "}\n");
	if (sb.overflow)
		say("[omcid] library document overflow (not written)");
	else if (omng_status_write(OMCID_LIB_DOC, buf, (u32)sb.len) < 0) {
		g_lib_due = true;
		if (!said)
			say("[omcid] cannot write %s", OMCID_LIB_DOC);
	}
	free(buf);
}

static void lib_keep(void)
{
	const struct omcid_library *const live[] = { g_cfg.lib, g_ncfg.lib, g_refcfg.lib };
	const struct omcid_persona *const bases[] = { g_cfg.prof.base, g_ncfg.prof.base, g_refcfg.prof.base };
	omcid_library_keep(live, ARRAY_LEN(live), bases, ARRAY_LEN(bases));
}

#define LIB_UNREAD "[omcid] The device profiles cannot be read (%s): every OLT request is answered by the default rules."
#define LIB_LOCAL  "[omcid] The local profile %s%s is not used (%s): the other device profiles are."
/* THE START READS THE DEVICE IN FORCE, THE LOOP THE OTHERS. Reading every device of the library and writing the picker's list cost
 * most of a start, before the PON line could be enabled, and nothing the OLT sees needs them. So a start whose library is the
 * one the image was built with (its build checked that every device loads) reads the library's index and the device the settings
 * choose (omcid_library_start); the loop reads the others, one step a pass, from LIB_REST_MS after the start on: past the start of
 * the network and before a page can ask for the list. A reload in between reads them first. A library changed on the unit
 * is read whole at once, as a reload reads it: it may not load, and then no device of it may be in force */
#define LIB_REST_MS 5000u
static bool g_lib_rest;          /* devices of the library are unread, and library.json unwritten */
static u64 g_lib_rest_ms;        /* ... and the loop reads them from this time on */
static const struct omcid_library *lib_open(void)
{
	return access(OMCID_LIB_REPLACED, F_OK) == 0 ?
	       omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR, lib_read, lib_list, NULL) :
	       omcid_library_start(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR, lib_read, lib_list, NULL);
}

/* one step of the rest; returns when the next is due (0 = nothing is left) */
static u64 lib_rest_tick(u64 now)
{
	const struct omcid_library *lib;
	if (!g_lib_rest)
		return 0;
	if (now < g_lib_rest_ms || omcid_library_step())
		return g_lib_rest_ms;
	g_lib_rest = false;
	lib = omcid_library_current();
	if (!lib->loaded)
		say(LIB_UNREAD, lib->error[0] ? lib->error : "no library");
	lib_doc_write(lib);
	return 0;
}

static void lib_refresh(bool start)
{
	const struct omcid_library *lib = start ? lib_open() : omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES,
							       OMCID_LIB_LOCAL_DIR, lib_read, lib_list, NULL);
	static const struct omcid_library *said;
	bool rest = g_lib_rest;
	lib_keep();
	g_lib_rest = start && omcid_library_unread();
	if (lib == said && !rest)
		return;
	if (!g_lib_rest)
		lib_doc_write(lib);   /* the picker's list, at each library load */
	if (lib == said)
		return;
	said = lib;
	_Static_assert(sizeof LIB_UNREAD + sizeof lib->error <= SAY_MAX && sizeof LIB_LOCAL + sizeof OMCID_LIB_LOCAL_DIR +
		       sizeof lib->local[0].file + sizeof lib->local[0].error <= SAY_MAX, "the library's lines, whole");
	if (!lib->loaded)
		say(LIB_UNREAD, lib->error[0] ? lib->error : "no library");
	for (u32 i = 0; i < lib->nlocal; i++)
		if (!lib->local[i].loaded)
			say(LIB_LOCAL, OMCID_LIB_LOCAL_DIR, lib->local[i].file, lib->local[i].error);
	if (lib->local_more)
		say("[omcid] %u more file(s) of %s are not read (past the four it reads, or not named x_<name>.json).",
		    (unsigned)lib->local_more, OMCID_LIB_LOCAL_DIR);
}

/* THE CANDIDATE AS THE INSTALLED DOCUMENT OF ITS NAME — the loader's own local pass reads the
 * local directory through its caller's lister and reader alone (omcid_library.c locals_load; the attach re-reads a document's
 * rows through the same reader), so a lister that adds the candidate's file name and a reader that stands in for that one path
 * make the library view of the files as they are PLUS the candidate: every rule of an installed document applies, as at a
 * start. The candidate is the applet's staged file, in RAM (/tmp): nothing is written under /etc */
struct cand { char file[OMCID_LIB_NAME_MAX + sizeof ".json"]; const char *text; u32 len; };
static long cand_list(void *user, const char *dir, char *names, u32 cap)
{
	const struct cand *c = user;
	long n = lib_list(NULL, dir, names, cap);
	size_t l = strlen(c->file) + 1u;
	if (strcmp(dir, OMCID_LIB_LOCAL_DIR))
		return n;
	if (n == -ENOENT)
		n = 0;
	if (n < 0)
		return n;
	for (const char *s = names; s < names + n; s += strlen(s) + 1u)
		if (!strcmp(s, c->file))
			return n;   /* (an installed file of the same name: the reader stands in for it) */
	if ((u64)n + l > cap)
		return -EFBIG;
	memcpy(names + n, c->file, l);
	return n + (long)l;
}
static long cand_read(void *user, const char *path, char *buf, u32 cap)
{
	const struct cand *c = user;
	char at[OMCID_LIB_PATH_MAX + sizeof c->file];
	snprintf(at, sizeof at, "%s%s", OMCID_LIB_LOCAL_DIR, c->file);
	if (strcmp(path, at))
		return lib_read(NULL, path, buf, cap);
	if (c->len + 1u > cap)
		return -EFBIG;
	memcpy(buf, c->text, c->len);
	buf[c->len] = 0;
	return (long)c->len;
}

/* the installed model documents of the local directory other than file (x_<name>.json, the applet's and the loader's rule) */
static u32 cand_others(const char *file)
{
	static char names[4096];
	long n = lib_list(NULL, OMCID_LIB_LOCAL_DIR, names, sizeof names);
	u32 k = 0;
	for (const char *s = names; n > 0 && s < names + n; s += strlen(s) + 1u) {
		size_t l = strlen(s);
		if (l > 7u && !strncmp(s, "x_", 2) && !strcmp(s + l - 5, ".json") && strcmp(s, file))
			k++;
	}
	return k;
}

static int cand_resolve(const char *name, strbuf *sb, char *why, u32 cap)
{
	struct cr_scratch {
		struct omcid_cfg saved, dc;
		struct omcid_opts o;
		struct omng_draft d;
		char *av[OMCID_CFG_ARGV_MAX + 1];
	} *sc = calloc(1, sizeof *sc);
	struct omcid_rbjson j;
	const struct omcid_rb_ops *rb;
	char dt[96];
	int rc;
	if (!sc) {
		strlcpy(why, "no memory to check the import", cap);
		return 2;
	}
	if (omcid_glue_uci_pkg_ok("gpon") != 0) {
		free(sc);
		strlcpy(why, "the module's settings (/etc/config/gpon) cannot be read: the import could not be checked", cap);
		return 2;
	}
	snprintf(dt, sizeof dt, "{\"gpon.onu.persona\":\"%s\"}", name);
	if (omng_draft_parse(dt, (u32)strlen(dt), &sc->d, why, cap) != 0) {
		free(sc);
		return 1;
	}
	cfg_resolve_batch(&sc->saved, 0, false);   /* (the serial's maker code, as the daemon's running configuration holds it) */
	omcid_glue_uci_batch_begin();
	rc = omcid_cfg_resolve_draft(&sc->dc, 0, &g_cfg_io, &sc->d, sc->saved.serial_prefix, why, cap);
	omcid_glue_uci_batch_end();
	explicit_bzero(&sc->saved, sizeof sc->saved);
	if (rc != 0) {
		explicit_bzero(&sc->dc, sizeof sc->dc);
		free(sc);
		return 1;
	}
	if (!sc->dc.prof.base || strcmp(sc->dc.prof.base->name, name)) {
		/* (the ATTACH refused the document — its table or rows do not load — or the base is another: never a partial answer) */
		if (sc->dc.prof.table_dev)
			snprintf(why, cap, "the model document does not load as the model in force: %s", sc->dc.prof.table_why);
		else
			snprintf(why, cap, "the model document is not the model in force under this module's settings");
		explicit_bzero(&sc->dc, sizeof sc->dc);
		free(sc);
		return 1;
	}
	sc->av[0] = (char *)"omcid";
	for (int i = 0; i < sc->dc.argc && i < OMCID_CFG_ARGV_MAX; i++)
		sc->av[i + 1] = (char *)sc->dc.argv[i];
	if (omcid_opts_parse(&sc->o, sc->dc.argc + 1, sc->av, NULL) != 0) {
		strlcpy(why, "the module's settings under this model are refused by omcid's option parser", cap);
		explicit_bzero(&sc->dc, sizeof sc->dc);
		free(sc);
		return 1;
	}
	rb = omcid_rbjson_init(&j, sb, true);
	omcid_profile_render_ex(rb, &sc->dc, &sc->o, NULL);
	omcid_profile_owner_render(rb, &sc->dc, &sc->o);
	explicit_bzero(&sc->dc, sizeof sc->dc);   /* (it holds the LOID pair the resolve reads) */
	free(sc);
	if (!sb_ok(sb)) {
		strlcpy(why, "the answer does not fit", cap);
		return 2;
	}
	return 0;
}

static int check_profile(int argc, char **argv)
{
	const u32 buf_cap = OMCID_LIB_LOCAL_TEXT_MAX + 1u;
	struct cand cd = {0};
	char tabwhy[OMCID_LIB_CHECK_WHY_MAX], rwhy[OMCID_LIB_WHY_MAX + 128];
	strbuf sb, tail;
	const struct omcid_library *lib;
	struct omcid_lib_local res;
	const char *err;
	char *out, *tbuf, *buf = NULL;
	bool ok, resolve = argc == 4 && !strcmp(argv[3], "--resolve");
	int rc = -1;
	u32 cap, tcap;
	if (argc > 4 || (argc == 4 && !resolve)) {
		dprintf(2, "usage: omcid --check-profile [FILE [--resolve]]\n");
		return 2;
	}
	tcap = resolve ? OMNG_PERSONA_DOC_MAX + OMNG_OWNER_DOC_MAX : 1u;
	cap = tcap + 8192u;
	out = malloc(cap);
	tbuf = malloc(tcap);
	if (argc >= 3) buf = malloc(buf_cap);
	if (!out || !tbuf || (argc >= 3 && !buf)) {
		free(buf);
		free(out);
		free(tbuf);
		dprintf(2, "omcid: no memory for the answer\n");
		return 2;
	}
	lib = omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR, lib_read, lib_list, NULL);
	memset(&res, 0, sizeof res);
	ok = lib->loaded;
	err = lib->error[0] ? lib->error : NULL;
	if (argc >= 3) {
		long n = io_read_file(argv[2], buf, buf_cap);
		if (n <= 0) {
			ok = false;
			err = n == -EFBIG ? "the file is larger than a profile document may be" : n == 0 ? "the file is empty" : "the file cannot be read";
			rc = 2;
		} else {
			ok = omcid_library_check_profile(lib, NULL, buf, (u32)n, &res) && ok;
			if (!err && res.error[0])
				err = res.error;
			cd.text = buf;
			cd.len = (u32)n;
		}
	}
	for (u32 i = 0; argc == 2 && i < lib->nlocal; i++)
		if (!lib->local[i].loaded) {
			ok = false;
			if (!err)
				err = lib->local[i].error;
		}
	/* every OEM table the library's devices name loads (the daemon reads one only for the persona in force) */
	if (argc == 2 && lib->loaded && !omcid_library_check_tables(lib, tabwhy, sizeof tabwhy)) {
		ok = false;
		if (!err)
			err = tabwhy;
	}
	/* a fifth document is refused by name — the loader reads the first four by name, so a candidate past them would
	 * be read in place of another (or not at all) */
	if (resolve && ok && rc < 0) {
		u32 others;
		snprintf(cd.file, sizeof cd.file, "%s.json", res.name);
		others = cand_others(cd.file);
		if (others >= OMCID_LIB_LOCAL_MAX) {
			snprintf(rwhy, sizeof rwhy, "%u model documents are installed already, the most there may be: the import would be "
				 "refused", (unsigned)others);
			ok = false;
			err = rwhy;
		}
	}
	if (resolve && ok && rc < 0) {
		const struct omcid_library *view = omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR,
									 cand_read, cand_list, &cd);
		for (u32 i = 0; i < view->nlocal; i++)
			if (!strcmp(view->local[i].file, cd.file) && !view->local[i].loaded) {
				snprintf(rwhy, sizeof rwhy, "%s", view->local[i].error);
				ok = false;
				err = rwhy;
			}
		if (ok && !view->loaded) {
			ok = false;
			err = view->error;
		}
	}
	/* the resolve first, into the answer's tail: a refusal there is the line's own (ok false, its reason, never a partial
	 * answer — no persona) */
	sb_init(&tail, tbuf, tcap);
	if (resolve && ok && rc < 0) {
		int r = cand_resolve(res.name, &tail, rwhy, sizeof rwhy);
		if (r != 0) {
			ok = false;
			err = rwhy;
			rc = r == 2 ? 2 : -1;
			sb_init(&tail, tbuf, tcap);
		}
	}
	sb_init(&sb, out, cap);
	sb_printf(&sb, "{\"ok\":%s,\"error\":", ok ? "true" : "false");
	if (err) omng_json_str(&sb, err); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"name\":");
	if (res.name[0]) omng_json_str(&sb, res.name); else sb_puts(&sb, "null");
	sb_printf(&sb, ",\"devices\":%u,\"stacks\":%u,\"local\":[", (unsigned)lib->ndev, (unsigned)(lib->n - lib->ndev));
	for (u32 i = 0; i < lib->nlocal; i++) {
		const struct omcid_lib_local *l = &lib->local[i];
		sb_puts(&sb, i ? ",{\"file\":" : "{\"file\":");
		omng_json_str(&sb, l->file);
		sb_puts(&sb, ",\"name\":");
		if (l->name[0]) omng_json_str(&sb, l->name); else sb_puts(&sb, "null");
		sb_printf(&sb, ",\"loaded\":%s,\"error\":", l->loaded ? "true" : "false");
		if (l->error[0]) omng_json_str(&sb, l->error); else sb_puts(&sb, "null");
		sb_puts(&sb, "}");
	}
	sb_puts(&sb, "]");
	sb_putn(&sb, tbuf, (u32)tail.len);
	sb_puts(&sb, "}\n");
	io_write_all(1, sb_str(&sb), sb.len);
	free(buf);
	free(out);
	free(tbuf);
	return rc >= 0 ? rc : ok ? 0 : 1;
}

static int profile_export(int argc, char **argv)
{
	enum { CAP = OMCID_LIB_EXPORT_MAX };
	static struct omcid_cfg cfg;
	static struct omng_draft dr;
	char why[200], *buf, dtext[96];
	strbuf sb;
	int rc;
	if (argc != 2 && !(argc == 4 && !strcmp(argv[2], "--persona"))) {
		dprintf(2, "usage: omcid --profile-export [--persona NAME]\n");
		return 2;
	}
	(void)omcid_library_refresh(OMCID_LIB_SHIPPED, OMCID_LIB_TEMPLATES, OMCID_LIB_LOCAL_DIR, lib_read, lib_list, NULL);
	if (argc == 4) {
		/* (a name of the persona grammar alone: the draft's own reader judges the rest — omng_draft_parse) */
		for (const char *q = argv[3]; *q; q++)
			if (!((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '_' || *q == '-')) {
				dprintf(2, "omcid: --persona: a name of letters, digits, _ and -\n");
				return 2;
			}
		if ((size_t)snprintf(dtext, sizeof dtext, "{\"gpon.onu.persona\":\"%s\"}", argv[3]) >= sizeof dtext ||
		    omng_draft_parse(dtext, (u32)strlen(dtext), &dr, why, sizeof why) != 0) {
			dprintf(2, "omcid: --persona %s: %s\n", argv[3], why);
			return 2;
		}
		omcid_glue_uci_batch_begin();
		rc = omcid_cfg_resolve_draft(&cfg, 0, &g_cfg_io, &dr, NULL, why, sizeof why);
		omcid_glue_uci_batch_end();
		if (rc != 0) {
			dprintf(2, "omcid: the profile cannot be resolved: %s\n", why);
			return 1;
		}
	} else
		cfg_resolve_batch(&cfg, 0, false);
	if (!(buf = malloc(CAP))) {
		dprintf(2, "omcid: no memory for the export\n");
		return 1;
	}
	sb_init(&sb, buf, CAP);
	rc = omcid_profile_export(&cfg, &sb, why, sizeof why);
	if (rc == 0)
		(void)io_write_all(1, sb.buf, sb.len);
	else
		dprintf(2, "omcid: the profile cannot be exported: %s\n", why);
	free(buf);
	return rc == 0 ? 0 : 1;
}

static int library_names(int argc)
{
	const struct omcid_library *lib;
	if (argc != 2) {
		dprintf(2, "usage: omcid --library-names\n");
		return 2;
	}
	lib = lib_open();
	if (!lib || !lib->loaded)
		return 1;
	for (u32 i = 0; i < lib->ndev; i++) {
		io_write_str(1, "d ");
		io_write_str(1, lib->p[i].name);
		io_write_str(1, "\n");
	}
	return 0;
}

/* Settings that cannot be used — /etc/config/gpon does not load (a mistake in a hand edit), is missing or has no section 'onu' — read as every
 * option absent, and a start would present the shipped defaults' identity where the owner configured another.
 *   the driver holds the PON line down (the bring-up saw the file first: config_onu/co_hold.h)  -> omcid starts on the shipped defaults:
 *     the LAN port works only with omcid (omci_api_start), and nothing goes out. A reload with the corrected file applies it;
 *   the line is not held: the file went bad under a running module and omcid was started again. The LAN port works, and the line is
 *     the owner's -> it says so once and waits, looking every 5 s, before anything opens: no device, no line, no status document;
 *   a missing or empty file without a driver that can hold the line (a test's box): an ordinary start, every option absent. */
enum settings { SETTINGS_OK, SETTINGS_DEFAULTS, SETTINGS_QUIT };
static enum settings settings_wait(void)
{
	char why[160];
	bool said = false;
	for (;;) {
		int bad = omcid_glue_uci_pkg_err("gpon", why, sizeof why);
		if (bad == 0)
			break;
		int off = omcid_sys_line_off();
		if (off == 1) {
			slog(LOG_WARNING, "[omcid] /etc/config/gpon cannot be read (%s): omcid starts on default settings, and the PON line "
			     "stays down", why);
			return SETTINGS_DEFAULTS;
		}
		if (bad > 0 && off < 0)
			break;
		if (!said) {
			slog(LOG_ERR, "[omcid] /etc/config/gpon cannot be read (%s): the GPON settings were not read, so omcid does not "
			     "register; it starts once the file is corrected", why);
			said = true;
		}
		struct pollfd pf = { selfpipe_fd(), POLLIN, 0 };
		if (poll(&pf, 1, 5000) > 0 && (pf.revents & POLLIN)) {
			int sig;
			while ((sig = selfpipe_next()) != 0)
				if (sig == SIGINT || sig == SIGTERM)
					return SETTINGS_QUIT;
		}
	}
	if (said)
		say("[omcid] /etc/config/gpon reads again: omcid starts");
	return SETTINGS_OK;
}

int main(int argc, char **argv)
{
	static u8 req[OMCI_FRAME_MAX];
	char msg[2048];
	strbuf sb;
	int rc, mcc_fd = -1;
	enum settings st = SETTINGS_OK;

	if (argc >= 2 && !strcmp(argv[1], "--check-profile"))
		return check_profile(argc, argv);   /* THE loader as a validator, nothing started */
	if (argc >= 2 && !strcmp(argv[1], "--library-names"))
		return library_names(argc);         /* the names gpon.onu.persona may name */
	if (argc >= 2 && !strcmp(argv[1], "--profile-export"))
		return profile_export(argc, argv);        /* the profile the unit's files resolve to, as an export document */
	omio_init();
	slog_open("omcid", SLOG_PID, LOG_DAEMON);
	omio_counters_clock(mono_ms());
	omcid_log_origin_ref(&g_mib.origin);
	{
		/* SIGHUP = reload (no reply; procd's `reload` of the init script, a tinkerer, a unit without ubusd) */
		static const int quit_sigs[] = { SIGINT, SIGTERM, SIGHUP };
		(void)signal(SIGPIPE, SIG_IGN);
		(void)selfpipe_install(quit_sigs, ARRAY_LEN(quit_sigs));
	}
	g_t0_ms = mono_ms();
	sb_init(&sb, msg, sizeof msg);
	g_argc = argc;
	g_argv = argv;
	omcid_opts_build_record(omng_build_record());   /* -v's line (src/common/omng_build.h) */
	rc = omcid_opts_parse(&g_opts, argc, argv, NULL);
	g_given_argv = g_opts.given;
	g_cfg_io.omcc_argv = g_opts.omcc;
	if (rc == 0 && !(g_opts.given & OMCID_OPT_P))
		st = settings_wait();
	if (st == SETTINGS_QUIT)
		return 0;   /* SIGTERM / SIGINT while waiting: nothing opened, nothing written */
	env_phase_begin();   /* the start's env reads (configuration, software images, the first MIB) from one open */
	if (rc == 0)
		lib_refresh(true), cfg_resolve_batch(&g_cfg, g_opts.given, st == SETTINGS_DEFAULTS);   /* the library first */
	g_on_defaults = st == SETTINGS_DEFAULTS;
	/* the identity omcid sets (the UCI start; every later configuration is copied into g_cfg itself) */
	omcid_ident_set(rc == 0 && g_cfg.from_uci ? &g_cfg.id : NULL);
	omcid_profile_set(rc == 0 ? &g_cfg.prof : NULL);   /* the profile in force, before the first MIB build */
	if (rc == 0 && g_cfg.from_uci)
		rc = opts_from(&g_cfg, &g_opts, &sb);
	else
		rc = omcid_opts_parse(&g_opts, argc, argv, &sb);
	if (sb.len)
		io_write_str(1, msg);
	if (rc)
		return 0;
	{
		bool crashed = false;
		int sc = omio_start_cycle(&crashed);
		g_doc.start_kind = crashed ? "respawn" : sc == OMIO_START_FIRST ? "boot" : "restart";
		g_doc.start_cycled = sc == OMIO_START_CYCLED;
		g_doc.start_mono_ms = g_t0_ms;
		g_doc.start_dg = sc == OMIO_START_CYCLED || sc == OMIO_START_NOT_OFF || sc == OMIO_START_NOT_ON ?
				 "off" : NULL;
		if (!crashed && sc != OMIO_START_FIRST)
			say("[omcid] Started again in this boot (not its first omcid): %s", sc == OMIO_START_CYCLED ?
			    "the PON line was switched off and on before the MIB build, so the ONU re-registers with the OLT, which sets "
			    "it up again" : sc == OMIO_START_NOT_ENABLED ? "the PON line is not enabled: left alone" :
			    sc == OMIO_START_NOT_OFF ? "the PON line could not be switched off: the ONU does not re-register" :
			    sc == OMIO_START_NOT_ON ? "switching the PON line back on FAILED: the ONU is off the PON" :
			    "the PON line's state cannot be read: left alone");
	}
	(void)unlink(OMNG_UPGRADE_NOTE);      /* an omcid that starts: whatever upgrade it was about did not come */
	doc_write();   /* the configuration, before anything opens: its readers want the template name with the pid */
	omcid_det_init();
	record_apply();                       /* gpon.onu.omci_record: the OMCI log from the first message */
	omcid_stats_init();
	if (g_opts.dbg_level >= 0)
		(void)omcid_dbg_level_set((u32)g_opts.dbg_level);
	log_target_open(g_opts.log_path);

	rc = omci_ctx_open(&g_ctx, &g_mib);
	if (rc < 0) {
		say("[omcid] ERROR(%d) OMCI daemon initialize failed", rc);
		return 1;
	}
	omcid_omcc_set(&g_ctx, g_cfg.prof.omcc_run);
	g_ctx.iop_mask = g_opts.iop_mask;         /* ctx->iop_mask (QoS's omcid_iop_isset; VLAN reads it there too) */
	g_ctx.iop_by = iop_by_of(&g_cfg);
	g_ctx.run.lct_port = g_opts.lct_port;
	g_ctx.run.tmpl_load = tmpl_load;
	g_ctx.run.tmpl_path = g_opts.mib_path;
	g_ctx.run.hook = hook;
	g_ctx.run.now_ms = now_ms;
	g_ctx.run.before_line = laser_first;
	omcid_equip_hooks_set(&g_equip_hooks);   /* before the MIB: the ONU-G / ONU2-G inits read the EEPROM / env */
	omcid_olt_hooks_set(&g_olt_hooks);       /* the kept OLT (read at the first build of a persona stating modes) */
	omcid_soe_hooks_set(&g_soe_hooks);       /* the upstream timing record and the driver's view */
	omcid_rxlow_hook_set(hook_rxlow);        /* the 1490 nm reading at each low-Rx alarm change */
	omcid_soe_start(g_cfg.soe_owner, g_cfg.soe_learn);   /* ... the source that chose this boot's start (config_onu's rule) */
	omcid_misc_set_uboot_get(misc_env_get);   /* ME 65530's init reads omci_loid / omci_lpwd */
	omcid_ident_cred_observe(cred_seen);      /* a configured LOID pair is recorded as the env read it replaces */
	omci_tbl_clock_set(now_ms);
	omcid_persona_clock_set(now_ms);          /* the default policy's record stamps each request (persona last_s) */
	omcid_onu3g_boot_source(omcid_sys_boot_facts);   /* ME 441's latest restart reason (a persona capability) */
               /* the table copies' 60-s timeout */
	omcid_notify_hook_set(notify_tx);         /* alarms / AVCs / TCAs */
	omcid_pm_set_notify(pm_notify_tx, NULL, false);
	omcid_pm_set_iphost_source(omcid_pm_iphost_proc, &pm_iphost_files);   /* ME 135 (/proc/net/snmp, /proc/net/netstat) */
	{
		/* the mode first (the startup's test-mode row and the boot snapshot's pretence read it), then the
		 * seams: the daemon's own (proc_mtd, test_mode, reregister) and omcid_sys_swdl.c's file seams + the record's hooks */
		static struct omcid_swimage_hooks swh;
		swh.proc_mtd = swimage_proc_mtd;
		swh.test_mode = swimage_test_mode;
		swh.reregister = swimage_reregister;
		omcid_sys_swdl_hooks(&swh, (s32)getpid());
		/* the growable tables (the 309 / 65531 ACLs, big table copies) read MemAvailable through the
		 * same reader as the capture's memory rule (omcid_rows.h: a growth admitted above OMNG_MEM_FLOOR_KB + its size) */
		omcid_rows_mem_set(swh.mem_kb, swh.user);
		omcid_swimage_mode_set(swimage_mode_at_start());
		say("[omcid] OLT software downloads: %s (gpon.onu.olt_fw_download)", omcid_swimage_mode() == OMCID_SWDL_REFUSE ?
		    "refused, as the vendor's omcid on this kernel" : "downloaded and kept in RAM, never installed; an Activate is pretended");
		omcid_swimage_hooks_set(&swh);
		(void)omcid_sys_swstream_open();
		if (omcid_swimage_boot_read() < 0) {
			say("[omcid] ERROR software image state unreadable — OMCI daemon initialize failed");
			(void)omci_api_uni_host_link_keep(&g_ctx);
			omci_ctx_close(&g_ctx);
			return 1;
		}
	}

	omcid_notify_enable(false);
	rc = omci_api_init_seq(&g_ctx);
	if (rc == 0) {
		rc = mib_init_ex(&g_ctx, &g_mib);
		if (rc && g_cfg.from_uci)
			rc = start_fallback(rc);
		if (rc)
			say("[omcid] ERROR(%d) OMCI MIB create failed", rc);
	}
	if (rc == 0)
		rc = omci_api_start(&g_ctx);
	if (rc == 0) {
		mcc_fd = omci_mcc_sys_open(&g_ctx);
		if (mcc_fd < 0) {
			rc = mcc_fd;
			say("[omcid] ERROR(%d) OMCI MCC init failed", rc);
		} else if (g_ctx.run.line_ms) {
			say("[omcid] waited %u ms for the laser's start-up calibration, enabled the PON line %u ms later, was ready after another %u ms",
			    (u32)(g_laser_to - g_laser_from), (u32)(g_ctx.run.line_ms - g_laser_to), (u32)(mono_ms() - g_ctx.run.line_ms));
		}
	}
	if (rc) {
		say("[omcid] ERROR(%d) OMCI daemon initialize failed", rc);
		if (omci_api_uni_host_link_keep(&g_ctx) != 0)
			say("[omcid] exit: switching the host link's LAN port back on FAILED");
		omci_ctx_close(&g_ctx);
		return 1;
	}
	omcid_ubus_sys_start(mono_ms());
	{
		static const struct omcid_api_env env = {
			.status = api_status, .profile_export = api_profile_export, .profile_resolve = api_profile_resolve,
			.now_ms = now_ms, .log = core_log,
			.session = omcid_det_session, .facts_detect = omcid_det_facts,
		};   /* (ev_counts: the glue's, omcid_sys_ubus.c) */
		omcid_ubus_api_setup(&g_ctx, &g_mib, &env);
	}
	omcid_core_set_held(omio_inproc_record_held);
	say("[omcid] OMCI daemon initialized (v7.5.1)");
	omcid_oltreq_publish();               /* /var/run/omci-ng/olt_requests.json exists from here on */
	omcid_asked_init((s32)getpid(), OMCID_ASKED_DOC);   /* the ledger starts; its file at the loop's tick */
	omcid_cli_set_rx(frame_in);
	omcid_cli_set_stdout(cli_stdout);
	omcid_cli_set_file_ops(&swiu_files);
	/* the Service Map, once the MIB is built, then the start's local intent (the configuration in
	 * force: the resolved one, the fallback's, or the argv start's empty one) */
	omcid_svc_set_pid((u32)getpid());           /* the document's header (pid + updated_s) */
	omcid_svc_init(&g_ctx);
	(void)omcid_svc_intent_set(&g_ctx, &g_cfg.intent);
	owner_fw_version();
	omcid_power_saving_apply(&g_ctx, &g_mib, g_cfg.ps_olt);   /* gpon.onu.power_saving: what a Set of ME 336 hands the driver */
	omcid_tv_set_pid((u32)getpid());            /* the TV document (tv.json), over the Service Map just made */
	omcid_tv_init(&g_ctx);
	env_phase_end();   /* the start's phase: a later read opens the env again (a MIB build: its own phase) */
	g_lib_rest_ms = mono_ms() + LIB_REST_MS;

	{
		u64 pm_last = mono_ms();
		struct pollfd pf[5 + 1 + OMCID_SWSTREAM_READERS];
		u32 npf = 5;
		bool quit = false, api_more = false;
		u64 lib_due = 0;                     /* the library's unread devices */
		u64 lim_due;                         /* the transmit current's alarm limits wait for the laser's slope */
		u64 doc_due = 0;                     /* the facts changed and the document is due again at this time */
		u64 det_due = 0, stats_due = 0;
		u64 drain_ms = 0;                    /* the time of the frames this iteration drains (P0's and the detectors') */
		omcid_notify_enable(true);
		while (!quit) {
			u64 now = mono_ms(), deadline = pm_last + 1000u, d;
			int ev;
			omcid_alarm_tick(&g_ctx, now);
			lim_due = omci_api_ani_g_tx_limits_tick(&g_ctx, now);
			if (lim_due && lim_due < deadline)
				deadline = lim_due;
			(void)omcid_core_drain(&g_ctx, &g_mib, core_tx, core_log);   /* frames queued while `pe 0` held them */
			if (now - pm_last >= 1000u) {
				omcid_pm_tick(&g_ctx, &g_mib, (u32)(now - pm_last));
				pm_last = now;
				deadline = pm_last + 1000u;
			}
			tests_run(now);
			omcid_swimage_tick(now);   /* the download timer, and the capture's memory-pressure release (OMCID_SWDL_MEM_POLL_MS) */
			if (mib_copy_expire(&g_mib, now))
				say("Timeout - Clear MIB copy");
			d = omcid_alarm_next_deadline();
			if (d && d < deadline)
				deadline = d;
			d = tests_next_due();
			if (d && d < deadline)
				deadline = d;
			if (g_mib.copy_expire_ms && g_mib.copy_expire_ms < deadline)
				deadline = g_mib.copy_expire_ms;
			{
				s64 md = omci_mcc_next_due_ms();
				if (md >= 0 && (u64)md < deadline)
					deadline = (u64)md;
			}
			d = omcid_api_cli_due();                     /* the kept rest of a long `cli` reply expires */
			if (d && d < deadline)
				deadline = d;
			d = omcid_ubus_sys_next_due();
			if (d && d < deadline)
				deadline = d;
			if (g_rereg_due && g_rereg_due < deadline)
				deadline = g_rereg_due;
			if (g_nrq)
				deadline = now;                             /* a queued reload / re-registration: at once */
			if (omcid_core_queued() && omcid_notify_enabled())
				deadline = now;                             /* `pe 1`: drain at once */
			if (api_more)
				deadline = now;
			if (lib_due && lib_due < deadline)
				deadline = lib_due;
			if (doc_due && doc_due < deadline)
				deadline = doc_due;                         /* the facts' coalesced rewrite */
			if (det_due && det_due < deadline)
				deadline = det_due;
			if (stats_due && stats_due < deadline)
				deadline = stats_due;                       /* omci_stats.json's rate-limited rewrite */
			pf[0].fd = g_ctx.onu_fd_nfc;  pf[0].events = POLLIN; pf[0].revents = 0;
			pf[1].fd = g_ctx.optic_fd_nfc; pf[1].events = POLLIN; pf[1].revents = 0;
			pf[2].fd = mcc_fd;             pf[2].events = POLLIN; pf[2].revents = 0;
			omcid_ubus_sys_pollfd(&pf[3]);               /* ubusd */
			pf[4].fd = selfpipe_fd();    pf[4].events = POLLIN; pf[4].revents = 0;
			npf = 5u + omcid_sys_swstream_pollfds(&pf[5], ARRAY_LEN(pf) - 5u);
			now = mono_ms();
			ev = poll(pf, npf, deadline > now ? (int)MIN(deadline - now, 0x7fffffffu) : 0);
			if (ev < 0) ev = -errno;
			if (ev < 0 && ev != -EINTR) {
				say("poll failed: %d", ev);
				break;
			}
			if (ev > 0 && (pf[4].revents & POLLIN)) {
				int sig;
				while ((sig = selfpipe_next()) != 0)
					if (sig == SIGINT || sig == SIGTERM)
						quit = true;
					else if (sig == SIGHUP)
						rq_push(RQ_RELOAD, "SIGHUP", NULL, false, false, false, 0);
				if (quit)
					break;
			}
			now = mono_ms();
			omio_counters_clock(now);
			omcid_api_cli_tick(now);                     /* free the kept rest of a long `cli` reply once due */
			omcid_ubus_sys_service(&g_ctx, &g_mib, ev > 0 ? pf[3].revents : 0, now);
			if (npf > 5u)
				omcid_sys_swstream_service(&pf[5], npf - 5u);
			api_more = omcid_ubus_api_step(&g_ctx, &g_mib);
			if (omcid_cli_quit_requested())
				break;
			/* the reload / reregister requests (ubus, SIGHUP, ME 7's delayed re-registration), one after the other,
			 * outside libubus's dispatch */
			{
				struct omcid_glue_req gr;
				struct rq r;
				while (omcid_glue_ubus_take(&gr) == 1)
					rq_push(gr.kind == OMCID_GLUE_REQ_RELOAD ? RQ_RELOAD : RQ_REREG, gr.by, gr.reason, gr.dry_run != 0,
						gr.credentials != 0, true, gr.slot);
				if (g_rereg_due && mono_ms() >= g_rereg_due) {
					g_rereg_due = 0;
					rq_push(RQ_REREG, "olt-fw-activate", g_rereg_why, false, false, false, 0);
				}
				if (g_olt_rereg) {   /* the base's mode changed with the OLT (omcid_olt.h) */
					g_olt_rereg = false;
					rq_push(RQ_REREG, "olt-change", NULL, false, false, false, 0);
				}
				while (rq_pop(&r))
					rq_run(&r);
				if ((omcid_glue_ubus_object() != 0) != g_doc.ubus) {
					g_doc.ubus = omcid_glue_ubus_object() != 0;
					doc_write();
				}
			}
			doc_due = doc_tick(mono_ms());             /* omcid.json's facts (session, mib_state, olt) */
			omci_mcc_tick(&g_ctx);                       /* the MCC's due timers (aging, 1-s refresh) */
			if (ev > 0 && (pf[2].revents & POLLIN))
				(void)omci_mcc_sys_rx(&g_ctx);           /* one exception frame (IGMP / MLD) */
			if (ev > 0 && (pf[0].revents & POLLIN)) {
				drain_ms = mono_ms();
				for (;;) {
					u32 rlen = 0, id = 0;
					int got = omci_rx_event(&g_ctx, &id, req, sizeof req, &rlen);
					if (got <= 0) {
						if (got < 0 && got != -EAGAIN)
							say("onu fifo event get failed: %d", got);
						break;
					}
					if (id == OMCID_EV_INTERVAL_END) {
						omcid_pm_interval_end_event(&g_ctx, &g_mib);
						continue;
					}
					if (id != OMCID_EV_OMCI) {                  /* link / SD-SF / LAN-port events (alarm group) */
						(void)omcid_alarm_onu_event(&g_ctx, id, req, rlen);
						continue;
					}
					omcid_det_rx(req, rlen, drain_ms);
					{
						u8 org = omcid_mib_origin(&g_mib, OMCID_ORIGIN_OLT);
						(void)frame_in(&g_ctx, &g_mib, req, rlen);
						(void)omcid_mib_origin(&g_mib, org);
					}
				}
			}
			if (ev > 0 && (pf[1].revents & POLLIN)) {
				u32 id = 0, olen = 0;
				u8 od[8];
				if (omci_rx_optic_event(&g_ctx, &id, od, &olen) < 0)
					say("optic fifo event get failed");
				else if (id)
					(void)omcid_alarm_optic_event(&g_ctx, id, od, olen);
			}
			lib_due = lib_rest_tick(mono_ms());
			det_due = omcid_det_tick(mono_ms());
			stats_due = omcid_stats_tick(mono_ms());  /* omci_stats.json when what it shows moved */
			/* every pass, after this iteration's OLT frames; Part 1 debounces (1 s with
			 * no OMCI — the loop wakes at least once a second for the PM tick) */
			omcid_svc_tick(&g_ctx, (u32)mono_ms());
			omcid_soe_tick((u32)mono_ms());           /* the upstream timing keeper (each second) */
			omcid_tv_tick(&g_ctx, (u32)mono_ms());    /* tv.json (after the map this pass compiled) */
			omcid_asked_tick(mono_ms());              /* olt_asked.json when the ledger moved (at most every 5 s) */
		}
	}

	shutdown_daemon();
	return 255;
}

#else
int main(void) { return 0; }   /* the daemon is MIPS-only; a host build of this TU is a no-op (never linked in tests) */
#endif
