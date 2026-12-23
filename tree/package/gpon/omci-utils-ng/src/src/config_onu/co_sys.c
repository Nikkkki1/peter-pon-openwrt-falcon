/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE            /* program_invocation_short_name (<errno.h>) */
#include <errno.h>
/* co_sys.c — see co_sys.h. */
#include "co_sys.h"
#include "co_pure.h"
#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include "gpon/gpon.h"
#include "ucf/ucf.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include "uenv/uenv.h"
#include "../common/omng_paths.h"
#include "../common/omng_env.h"
#include "../common/omng_estop.h"     /* the O7 latch's file */
#include "../common/omng_board.h"     /* the board fact */
#include "boot/cb_pure.h"             /* the old env reader's rule (cb_cut_f2, cb_estop: vector-tested against the script) */
extern char **environ;                 /* POSIX: the program declares it (musl: <unistd.h> only with _GNU_SOURCE) */

bool co_debug;
static const char *g_prog = "config_onu";      /* __progname in the stock debug lines */

/* =========================================================================================== logging */
void co_log_init(void)
{
	slog_open("syslog", 0, LOG_USER);
	if (program_invocation_short_name && *program_invocation_short_name)   /* musl's __progname: argv[0]'s basename */
		g_prog = program_invocation_short_name;
}

#ifdef CONFIG_ONU_VIE
static void vie_log(const char *pfx, const char *tag, const char *msg)
{
	char line[1400];
	int fd = open("/tmp/.vie_cmd", O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0) return;
	int l = snprintf(line, sizeof line, "logger%s <-t> <%s> <%s>\n", pfx, tag, msg);
	if (l > 0) io_write_all(fd, line, MIN((size_t)l, sizeof line - 1));
	close(fd);
}
#endif

static void vlog(int pri, const char *pfx, const char *fmt, va_list ap)
{
	char msg[1024];
	vsnprintf(msg, sizeof msg, fmt, ap);
	slog(pri, "%s%s", pfx, msg);
#ifdef CONFIG_ONU_VIE
	if (!strncmp(pfx, "[config_onu] ", 13)) vie_log("", "[config_onu]", msg);
#endif
}

void co_logt(const char *tag, const char *fmt, ...)
{
	char msg[1024];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	slog_logger(tag, NULL, msg);
#ifdef CONFIG_ONU_VIE
	vie_log("", tag, msg);
#endif
}

/* onu.sh / lct.sh `log()`: `logger -s -p daemon.err -t TAG MSG 2> /dev/console` — syslog at daemon.err, and the same line on
 * the console (logger -s's stderr form "TAG: MSG") */
void co_logt_err(const char *tag, const char *fmt, ...)
{
	char msg[1024], line[1100];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	slog_logger(tag, "daemon.err", msg);
	int fd = open("/dev/console", O_WRONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC, 0);
	if (fd >= 0) {
		int l = snprintf(line, sizeof line, "%s: %s\n", tag, msg);
		if (l > 0) io_write_all(fd, line, MIN((size_t)l, sizeof line - 1));
		close(fd);
	}
#ifdef CONFIG_ONU_VIE
	vie_log(" <-s> <-p> <daemon.err>", tag, msg);
#endif
}

void co_log(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vlog(LOG_USER | LOG_NOTICE, "[config_onu] ", fmt, ap);
	va_end(ap);
}

void co_dbg_exec(const char *fmt, ...)
{
	if (!co_debug) return;
	char cmd[900];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(cmd, sizeof cmd, fmt, ap);
	va_end(ap);
	slog(LOG_USER | LOG_DEBUG, "[%s cmd] executing: '%s'", g_prog, cmd);
}

void co_dbg_fail(int ret, const char *fmt, ...)
{
	if (!co_debug || ret == 0) return;
	char cmd[900];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(cmd, sizeof cmd, fmt, ap);
	va_end(ap);
	slog(LOG_USER | LOG_WARNING, "[%s fail] ret=%d cmd='%s'", g_prog, ret, cmd);
}

/* =========================================================================================== UCI */
#define QMAX 64
static struct { enum ucf_opk op; char pkg[32], sec[64], opt[64], val[CO_V]; } g_q[QMAX];
static u32 g_nq;
static char g_qbad[32];                         /* the package an op of which could not be queued ("" none, "*" unknown) */
static u32 g_qlost;                             /* how many ops could not be queued since the last commit of that package */
static u8 g_uci_arena[256 * 1024] __attribute__((aligned(8)));

/* `uci get` = load the package (file + pending delta) and print the value. ucf_get_str() does this with a fixed
 * 64 KiB scratch; a gpon file grown past that (a pasted multi-KB goivalue) would make EVERY get fail, so the load
 * uses this tool's own larger buffers (bss, touched only as far as the file needs). */
static char g_uci_file[192 * 1024];

#define UCI_FILE_MAX UCF_FILE_MAX            /* the bounds are ucf's, shared with the monitor */
#define UCI_ARENA_MAX UCF_ARENA_MAX
static void *g_uf = g_uci_file;                 /* the load's file buffer: g_uci_file, or a mapping */
static u32 g_uf_cap = sizeof g_uci_file;
static void *g_ua;                              /* the cache + commit arena: g_uci_arena, or a mapping (set below) */
static u32 g_ua_cap;

#define UC_N 4
struct uc_sig { u64 dev, ino; s64 size, mt, ct; u32 mtn, ctn; bool exists, unknown; };
static struct uc_ent { bool on; char pkg[32]; ucf_pkg p; struct uc_sig conf, delta; } g_uc[UC_N];
static struct arena g_uc_arena;
#ifdef CONFIG_ONU_SANDBOX
static const struct ucf_dirs *g_uc_dirs;     /* test builds only: the test's config / save dirs */
void co_uci_dirs_set(const struct ucf_dirs *d) { g_uc_dirs = d; }
static u32 g_uc_loads, g_uc_hits;            /* test builds only: packages parsed / gets answered from a kept one (uci_cache_co) */
#define UC_COUNT(n) ((n)++)
#else
#define g_uc_dirs ((const struct ucf_dirs *)NULL)
#define UC_COUNT(n) ((void)0)
#endif

static void uc_drop(void)
{
	if (!g_ua) { g_ua = g_uci_arena; g_ua_cap = sizeof g_uci_arena; }
	for (u32 i = 0; i < UC_N; i++) g_uc[i].on = false;
	arena_init(&g_uc_arena, g_ua, g_ua_cap);
}

#define uc_grow ucf_grow

static void uc_sig_of(const char *dir, const char *pkg, struct uc_sig *g)
{
	char path[160];
	struct stat st;
	memset(g, 0, sizeof *g);
	/* a path that does not fit cannot be stat'ed, so its file's identity is UNKNOWN — never equal to anything (the package is
	 * reloaded at every get). It read as "absent" before: the cache then kept a package another writer had changed (the test's
	 * scratch dir is longer in a git worktree, which is how this showed). /etc/config and /tmp/.uci on the unit are far shorter. */
	if (snprintf(path, sizeof path, "%s/%s", dir, pkg) >= (int)sizeof path) { g->unknown = true; return; }
	if (stat(path, &st) == 0) {
		g->exists = true; g->dev = st.st_dev; g->ino = st.st_ino; g->size = st.st_size;
		g->mt = st.st_mtim.tv_sec; g->mtn = st.st_mtim.tv_nsec; g->ct = st.st_ctim.tv_sec; g->ctn = st.st_ctim.tv_nsec;
	}
}

static bool uc_sig_eq(const struct uc_sig *a, const struct uc_sig *b)
{
	return !a->unknown && !b->unknown && a->exists == b->exists && a->dev == b->dev && a->ino == b->ino && a->size == b->size && a->mt == b->mt &&
	       a->mtn == b->mtn && a->ct == b->ct && a->ctn == b->ctn;
}

/* the last load that failed to PARSE: the package, its 1-based line and ucf's reason (a static string) */
static struct { char pkg[32]; int line; const char *why; } g_uc_bad;

/* the parsed package `pk`, loaded if it is not kept or its files changed; NULL + *err on a load failure */
static const ucf_pkg *uc_get(const char *pk, int *err)
{
	struct uc_sig c, d;
	const char *cdir = g_uc_dirs && g_uc_dirs->confdir ? g_uc_dirs->confdir : "/etc/config";
	const char *sdir = g_uc_dirs && g_uc_dirs->savedir ? g_uc_dirs->savedir : "/tmp/.uci";
	if (!g_uc_arena.base) uc_drop();
	uc_sig_of(cdir, pk, &c);
	uc_sig_of(sdir, pk, &d);
	struct uc_ent *e = NULL;
	for (u32 i = 0; i < UC_N; i++)
		if (g_uc[i].on && str_eq(g_uc[i].pkg, pk)) { e = &g_uc[i]; break; }
	if (e && uc_sig_eq(&e->conf, &c) && uc_sig_eq(&e->delta, &d)) { UC_COUNT(g_uc_hits); return &e->p; }
	/* (re)load: kept packages live in one bump arena, so a changed or new package that does not fit drops them all;
	 * a package that does not fit even alone grows the arena, and one larger than the file buffer grows that */
	for (int pass = 0; pass < 32; pass++) {
		struct uc_ent *slot = NULL;
		for (u32 i = 0; i < UC_N && !slot; i++) if (!g_uc[i].on) slot = &g_uc[i];
		if (!slot) { uc_drop(); slot = &g_uc[0]; }
		u32 mark = arena_mark(&g_uc_arena);
		UC_COUNT(g_uc_loads);
		int r = ucf_load(&slot->p, &g_uc_arena, pk, g_uc_dirs, g_uf, g_uf_cap);
		/* an arena exhausted inside the parse comes back as -EBADMSG ("out of memory"): the latch tells them apart */
		bool oom = g_uc_arena.failed || r == -ENOMEM;
		if (r == 0 && !oom) {
			for (u32 i = 0; i < UC_N; i++)              /* an older model of the same package is superseded */
				if (g_uc[i].on && &g_uc[i] != slot && str_eq(g_uc[i].pkg, pk)) g_uc[i].on = false;
			strlcpy(slot->pkg, pk, sizeof slot->pkg);
			slot->conf = c;
			slot->delta = d;
			slot->on = strlen(pk) < sizeof slot->pkg;
			return &slot->p;
		}
		arena_rewind(&g_uc_arena, mark);
		g_uc_arena.failed = false;
		if (r == -EFBIG) {                           /* the file buffer: the file's size (+ room to prove EOF) */
			u32 want = c.size >= 0 && c.size < (s64)UCI_FILE_MAX ? (u32)c.size + 4096u : UCI_FILE_MAX;
			if (!uc_grow(&g_uf, &g_uf_cap, g_uci_file, want, UCI_FILE_MAX)) { *err = r; return NULL; }
			continue;
		}
		if (!oom) {
			strlcpy(g_uc_bad.pkg, pk, sizeof g_uc_bad.pkg);
			g_uc_bad.line = r == -EBADMSG ? slot->p.err_line : 0;
			g_uc_bad.why = r == -EBADMSG ? slot->p.err : NULL;
			*err = r;
			return NULL;
		}
		bool others = false;
		for (u32 i = 0; i < UC_N; i++) others |= g_uc[i].on;
		if (!others && !uc_grow(&g_ua, &g_ua_cap, g_uci_arena, 0, UCI_ARENA_MAX)) { *err = -ENOMEM; return NULL; }
		uc_drop();                                      /* first the other packages go; then the arena grows */
	}
	*err = -ENOMEM;
	return NULL;
}

static int uci_get_raw(const char *path, char *out, u32 cap)
{
	char pb[160];
	char *pk, *se, *op, *va;
	strbuf o;
	int err = 0;
	if (strlcpy(pb, path, sizeof pb) >= sizeof pb) return -ENAMETOOLONG;
	if (ucf_split_ptr(pb, &pk, &se, &op, &va) || va || !se) return -EINVAL;
	const ucf_pkg *p = uc_get(pk, &err);
	if (!p) return err;
	sb_init(&o, out, cap);
	return ucf_get_joined(p, se, op, &o);
}

static int uci_get_v(const char *key, char *out, size_t cap, bool trim)
{
	static char big[16384];
	co_dbg_exec("/sbin/uci -q get %s 2>/dev/null", key);
	int r = uci_get_raw(key, big, sizeof big);
	if (r == -ENOBUFS) {
		out[0] = 0;
		return 2;                                      /* longer than any value this tool accepts */
	}
	if (r < 0) {
		out[0] = 0;
		/* an option that is not set is a normal answer (every Save & Apply asks for network.lct.vlan_id, which is
		 * usually absent): only a read that FAILED is a debug "fail" line — it read as an error in the System Log */
		if (r != -ENOENT) co_dbg_fail(1, "/sbin/uci -q get %s 2>/dev/null", key);
		return 1;
	}
	if (trim) co_trim(big);
	if (strlcpy(out, big, cap) >= cap)          /* never SILENTLY (every caller's cap is 1 KiB or more) */
		co_log("uci %s is longer than %u bytes; only the first %u are used.", key, (u32)cap - 1, (u32)cap - 1);
	return 0;
}

int co_uci_get(const char *key, char *out, size_t cap) { return uci_get_v(key, out, cap, true); }
int co_uci_get_raw(const char *key, char *out, size_t cap) { return uci_get_v(key, out, cap, false); }

static bool uci_exists(const char *path)
{
	static char tmp[16384];
	int r = uci_get_raw(path, tmp, sizeof tmp);
	return r >= 0 || r == -ENOBUFS;
}

/* an op that cannot be queued: its package latched (see QMAX) */
static void queue_lost(const char *pk)
{
	if (!pk || !*pk || strlen(pk) >= sizeof g_qbad || (g_qbad[0] && !str_eq(g_qbad, pk)))
		strlcpy(g_qbad, "*", sizeof g_qbad);
	else
		strlcpy(g_qbad, pk, sizeof g_qbad);
	g_qlost++;
}

static void queue(enum ucf_opk op, const char *key, const char *val)
{
	char k[160];
	char *pk = NULL, *se, *opn, *va;
	if (strlcpy(k, key, sizeof k) >= sizeof k) { queue_lost(NULL); return; }
	if (ucf_split_ptr(k, &pk, &se, &opn, &va) || !pk || !se) { queue_lost(pk); return; }
	if (g_nq == QMAX || strlen(pk) >= sizeof g_q[0].pkg || strlen(se) >= sizeof g_q[0].sec ||
	    (opn && strlen(opn) >= sizeof g_q[0].opt) || strlen(val ? val : "") >= sizeof g_q[0].val) {
		queue_lost(pk);
		return;
	}
	g_q[g_nq].op = op;
	strlcpy(g_q[g_nq].pkg, pk, sizeof g_q[0].pkg);
	strlcpy(g_q[g_nq].sec, se, sizeof g_q[0].sec);
	strlcpy(g_q[g_nq].opt, opn ? opn : "", sizeof g_q[0].opt);
	strlcpy(g_q[g_nq].val, val ? val : "", sizeof g_q[0].val);
	g_nq++;
}

/* drop the queued ops of pkg, keeping the others in order */
static void queue_drop(const char *pkg)
{
	u32 w = 0;
	for (u32 k = 0; k < g_nq; k++)
		if (!str_eq(g_q[k].pkg, pkg)) {
			if (w != k) g_q[w] = g_q[k];
			w++;
		}
	g_nq = w;
}

void co_uci_set(const char *key, const char *val)
{
	co_dbg_exec("/sbin/uci -q set %s=%s", key, val);
	if (co_debug) {                               /* stock `uci set` fails (rc 1) when the section is missing */
		char sec[160];
		strlcpy(sec, key, sizeof sec);
		char *d = strrchr(sec, '.');
		if (d) *d = 0;
		if (!uci_exists(sec)) co_dbg_fail(1, "/sbin/uci -q set %s=%s", key, val);
	}
	queue(UCF_SET, key, val);
}

void co_uci_delete(const char *key)
{
	co_dbg_exec("/sbin/uci -q delete %s", key);
	/* deleting an option that is not there is "nothing to do", not a failure (stock's `uci delete` rc 1 was logged) */
	queue(UCF_DELETE, key, NULL);
}

/* list edits, queued like set/delete (co_fw_zones: a firewall zone's network list) */
void co_uci_add_list(const char *key, const char *val)
{
	co_dbg_exec("/sbin/uci -q add_list %s=%s", key, val);
	queue(UCF_ADD_LIST, key, val);
}

void co_uci_del_list(const char *key, const char *val)
{
	co_dbg_exec("/sbin/uci -q del_list %s=%s", key, val);
	queue(UCF_DEL_LIST, key, val);
}

int co_uci_load_own(const char *pkg, ucf_pkg *p, struct arena *a, struct ucf_big *b)
{
	return ucf_load_grow(p, a, pkg, g_uc_dirs, b);
}

/* a gpon package without the section 'onu', which holds the module's identity, is no configuration: an empty file, the zeros a write
 * leaves that a full flash or a power cut ended (both parsers stop at a zero byte), or one of these that got another section since.
 * Every image ships the section; an original firmware's file, which has none, gets it from gpon_config_migrate before the first start. */
static int pkg_usable(const char *pkg, const ucf_pkg *p)
{
	return str_eq(pkg, "gpon") && !ucf_find_sec(p, "onu") ? -ENODATA : 0;
}

int co_uci_pkg_err(const char *pkg)
{
	int err = 0;
	const ucf_pkg *p = uc_get(pkg, &err);
	return p ? pkg_usable(pkg, p) : (err ? err : -EIO);
}

int co_uci_pkg_err_at(const char *pkg, int *line, const char **why)
{
	int err = 0;
	*line = 0;
	*why = NULL;
	g_uc_bad.pkg[0] = 0;
	const ucf_pkg *p = uc_get(pkg, &err);
	if (p) {
		err = pkg_usable(pkg, p);
		if (err && p->secs) *why = "it has no section 'onu'";
		return err;
	}
	if (str_eq(g_uc_bad.pkg, pkg)) {
		*line = g_uc_bad.line;
		*why = g_uc_bad.why;
	}
	return err ? err : -EIO;
}

static bool g_gpon_unread_said;
void co_uci_unread_said(void) { g_gpon_unread_said = true; }
bool co_uci_unread_quiet(const char *pkg)
{
	return g_gpon_unread_said && pkg && str_eq(pkg, "gpon") && co_uci_pkg_err("gpon") != 0;
}

struct ops_job { const struct ucf_op *ops; u32 n; };

static int commit_edit_once(const char *pkg, ucf_edit_fn edit, void *ctx, const struct ops_job *ops, bool *changed)
{
	for (;;) {
		struct arena a;
		uc_drop();
		arena_init(&a, g_ua, g_ua_cap);
		int r = ops ? ucf_commit_ops(pkg, ops->ops, ops->n, g_uc_dirs, &a, changed)
			    : ucf_commit_edit(pkg, edit, ctx, g_uc_dirs, &a, changed);
		if (r >= 0 || !(a.failed || r == -ENOMEM || r == -ENOBUFS)) return r;
		if (!uc_grow(&g_ua, &g_ua_cap, g_uci_arena, 0, UCI_ARENA_MAX)) return r;
	}
}

static int commit_once(const char *pkg, const struct ucf_op *ops, u32 n, bool *changed)
{
	const struct ops_job j = { ops, n };
	return commit_edit_once(pkg, NULL, NULL, &j, changed);
}

/* a change decided on the package as read UNDER the commit's lock (ucf_commit_edit), all or nothing — never through the op
 * queue (its own ops of pkg stay queued). Logged when it fails (nothing written then). */
int co_uci_commit_edit(const char *pkg, ucf_edit_fn edit, void *ctx, bool *changed)
{
	bool ch = false;
	co_dbg_exec("/sbin/uci -q commit %s (one decided change)", pkg);
	int r = commit_edit_once(pkg, edit, ctx, NULL, &ch);
	uc_drop();                                     /* the commit re-used the arena, and may have changed the package */
	if (changed) *changed = r >= 0 && ch;
	if (r < 0) {
		co_dbg_fail(1, "/sbin/uci -q commit %s", pkg);
		if (!co_uci_unread_quiet(pkg))   /* the bring-up said the file cannot be read (its one line) */
			co_log("uci commit %s failed (error %d): the change was not saved.", pkg, -r);
	}
	return r;
}

int co_uci_commit(const char *arg)
{
	char pkg[32];
	struct ucf_op ops[QMAX];
	u32 n = 0;
	bool changed;
	co_dbg_exec("/sbin/uci -q commit %s", arg);
	u32 i = 0;
	while (arg[i] && arg[i] != '.' && i + 1 < sizeof pkg) pkg[i] = arg[i], i++;
	pkg[i] = 0;
	if (g_qbad[0] && (str_eq(g_qbad, "*") || str_eq(g_qbad, pkg))) {
		/* a part of this change could not be queued — none of it is written */
		co_log("uci commit %s refused: %u change%s could not be queued; nothing was saved.", pkg, g_qlost,
		       g_qlost == 1 ? "" : "s");
		queue_drop(pkg);
		if (str_eq(g_qbad, "*")) g_nq = 0;
		g_qbad[0] = 0;
		g_qlost = 0;
		co_dbg_fail(1, "/sbin/uci -q commit %s", arg);
		return -ENOSPC;
	}
	for (u32 k = 0; k < g_nq; k++) {
		if (!str_eq(g_q[k].pkg, pkg)) continue;     /* another package's ops wait for its own commit */
		ops[n].op = g_q[k].op;
		ops[n].sec = g_q[k].sec;
		ops[n].opt = g_q[k].opt[0] ? g_q[k].opt : NULL;
		ops[n].val = g_q[k].val;
		n++;
	}
	int r = commit_once(pkg, ops, n, &changed);
	if (r < 0 && n > 1) {
		/* one op cannot apply (e.g. a missing section): stock ran each `uci set` separately, so do the same.
		 * the op that failed is reported (rc) — a caller acting on the queued values checks it */
		int bad = 0;
		for (u32 k = 0; k < n; k++) {
			int rk = commit_once(pkg, &ops[k], 1, &changed);
			if (rk < 0 && !bad) bad = rk;
		}
		r = commit_once(pkg, NULL, 0, &changed);
		if (r >= 0 && bad != -ENOENT) r = bad;   /* a missing section stays stock's silent skip */
	}
	queue_drop(pkg);
	uc_drop();                                     /* the commit re-used the arena, and changed the package */
	if (r < 0) {
		co_dbg_fail(1, "/sbin/uci -q commit %s", arg);
		/* never silent — a caller that goes on from here must not act on what it queued */
		if (!co_uci_unread_quiet(pkg))   /* the bring-up said the file cannot be read (its one line) */
			co_log("uci commit %s failed (error %d): the change was not saved.", pkg, -r);
	}
	return r;
}

/* =========================================================================================== U-Boot env */
static struct omng_uenv g_cx;
#define g_env (g_cx.e)
static int g_env_state;                        /* 0 = not loaded, 1 = snapshot valid, < 0 = unreadable (-errno) */

static u32 uenv_flags(void) { return CONFIG_ONU_MTD_WRITE ? UENV_ALLOW_MTD_WRITE : 0; }
static void env_invalidate(void) { g_env_state = 0; }

static int env_open_locked_f(u32 extra)
{
	/* /var/lock (fw_env_main.c's lock dir; /var -> /tmp on OpenWrt) is created by omng_uenv_open; uenv's own lock */
	return omng_uenv_open(&g_cx, NULL, NULL, uenv_flags() | extra, true, OMNG_UENV_RT_LOCK, NULL);
}

static int env_open_locked(void)
{
	return env_open_locked_f(0);
}

static int env_load(void)
{
	if (g_env_state) return g_env_state > 0 ? 0 : g_env_state;
	int r = env_open_locked();
	if (r) { g_env_state = r; return r; }
	omng_uenv_unlock(&g_cx);                       /* snapshot taken; the lock is released like fw_printenv's */
	g_env_state = 1;
	return 0;
}

const char *co_env_peek(const char *name)
{
	if (env_load()) return NULL;
	return uenv_getvar(&g_env, name);
}

/* config_onu.c id_stored — may the stored A2 image be read from the env at all */
bool co_env_readable(void)
{
	return env_load() == 0;
}

static char g_board_ver[256];
static bool board_ver(const char *name, char *out, size_t cap)
{
	(void)name;
	return strlcpy(out, g_board_ver, cap) < cap && out[0];
}

const struct omng_board_row *co_board(void)
{
	bool have = co_env_get("ver", g_board_ver, sizeof g_board_ver) == 0;
	return omng_board_get(have ? board_ver : NULL, NULL);
}

int co_env_get(const char *name, char *out, size_t cap)
{
	co_dbg_exec("/usr/sbin/fw_printenv %s 2>/dev/null", name);
	const char *v = co_env_peek(name);
	if (!v) {
		out[0] = 0;
		/* an unset variable is a normal answer; only an environment that could not be READ is a debug "fail" */
		if (!co_env_readable()) co_dbg_fail(1, "/usr/sbin/fw_printenv %s 2>/dev/null", name);
		return -1;
	}
	if (strlcpy(out, v, cap) >= cap)            /* never SILENTLY; `update` reads goi_config RAW (peek) */
		co_log("U-Boot variable %s is longer than %u bytes; only the first %u are used.", name, (u32)cap - 1,
		       (u32)cap - 1);
	co_trim(out);
	return 0;
}

enum { G_OK = OMNG_MTD_OK, G_SWITCH = OMNG_MTD_SWITCH, G_EXE = OMNG_MTD_EXE, G_NOTMTD = OMNG_MTD_NOTMTD, G_NAME = OMNG_MTD_NAME };

static const char *guard_text(int g)
{
	switch (g) {
	/* constant-folded: the shipped build (switch = 1) carries no copy of this text — check-config_onu asserts it */
	case G_SWITCH: return CONFIG_ONU_MTD_WRITE ? "" : "this build has MTD writes disabled";
	case G_EXE: return "not running as " OMNG_PROGRAM_PATH;
	case G_NOTMTD: return "it is not an /dev/mtdN device";
	default: return "it is not the uboot_env partition";
	}
}

static int child_env_guard(const char *what)
{
	char dev[sizeof ((struct uenv_dev *)0)->path];
	int g = omng_env_child_guard(CONFIG_ONU_MTD_WRITE, false, dev, sizeof dev);
	if (g == G_OK) return 0;
	if (!dev[0])
		co_log("%s not run: it writes the U-Boot environment, and /etc/fw_env.config cannot be read to prove "
		       "that is not an MTD (%s).", what, guard_text(g));
	else
		co_log("%s not run: it writes the U-Boot environment on %s, which this copy may not (%s).", what, dev,
		       guard_text(g));
	return -EPERM;
}

static int env_set(const char *const *names, const char *const *values, u32 n, bool sync, bool pw_clear, u32 keep_mac,
		   u32 *kept)
{
	if (kept) *kept = 0;
	for (u32 i = 0; i < n; i++) co_dbg_exec("/usr/sbin/fw_setenv %s '%s'", names[i], values[i]);
	env_invalidate();
	int r = env_open_locked_f(sync ? UENV_SYNC_COPIES : 0);
	if (r) {
		co_log("U-Boot environment not written: cannot read it (error %d).", r);
		return r;
	}
	struct omng_uenv_wr w = { .mtd_switch = CONFIG_ONU_MTD_WRITE, .accept_deleted = false, .pw_clear = pw_clear,
				  .keep_mac = keep_mac };
	r = omng_uenv_write(&g_cx, names, values, n, &w);
	if (kept) *kept = w.kept;
	switch (w.step) {
	case OMNG_UENV_WR_OK: break;
	case OMNG_UENV_WR_GUARD:
		co_log("U-Boot environment not written: it would delete %s (credential guard).", names[w.idx[w.at]]);
		break;
	case OMNG_UENV_WR_FIT: co_log("U-Boot environment not written: the new values do not fit (error %d).", r); break;
	case OMNG_UENV_WR_TRIPWIRE: co_log("U-Boot environment not written: variable %s would change (tripwire).", w.var); break;
	case OMNG_UENV_WR_MTD:
		co_log("U-Boot environment on %s not written: %s.", w.mtd_path, guard_text(w.mtd_verdict));
		break;
	case OMNG_UENV_WR_UNSAFE: co_log("U-Boot environment not written: %s.", w.why); break;
	case OMNG_UENV_WR_REFUSED: co_log("U-Boot environment not written: it cannot be written (error %d).", r); break;
	default: co_log("U-Boot environment write failed (error %d).", r); break;
	}
	omng_uenv_unlock(&g_cx);
	env_invalidate();
	if (r) {
		for (u32 i = 0; i < n; i++) co_dbg_fail(1, "/usr/sbin/fw_setenv %s '%s'", names[i], values[i]);
		return r;
	}
	/* read back through a fresh open + copy selection, exactly as the next reader will */
	for (u32 i = 0; i < n; i++) {
		if ((w.kept >> i) & 1u) continue;           /* the stored MAC kept: not the value asked for, by design */
		const char *v = co_env_peek(names[i]);
		bool ok = values[i][0] ? (v && str_eq(v, values[i])) : !v;
		if (!ok) {
			co_log("U-Boot environment read-back mismatch for %s.", names[i]);
			return -EIO;
		}
	}
	return 0;
}

int co_env_set(const char *const *names, const char *const *values, u32 n)
{
	return env_set(names, values, n, false, false, 0, NULL);
}

int co_env_set_sync(const char *const *names, const char *const *values, u32 n)
{
	return env_set(names, values, n, true, false, 0, NULL);
}

int co_env_set_pw_clear(const char *const *names, const char *const *values, u32 n, u32 keep_mac, u32 *kept)
{
	return env_set(names, values, n, false, true, keep_mac, kept);
}

const char *co_estop_boot(void)
{
	char t[16], line[CO_V + 64], w[CO_V];
	long n = io_read_file(OMNG_ESTOP_PATH, t, sizeof t);
	const char *v = co_env_peek(OMNG_ESTOP_ENV), *r;
	if (n >= 0 || n == -EFBIG) {
		r = omng_estop_of(n >= 0 ? t : NULL);             /* too long for "1\n": not the latch */
	} else if (!v) {
		return "0";                                       /* the steady state: no file, no variable, nothing written */
	} else {
		snprintf(line, sizeof line, "%s=%s", OMNG_ESTOP_ENV, v);   /* the old reader, as the boot's cb_env_f2 ran it */
		cb_strip_nl(line);
		cb_cut_f2(line, w, sizeof w);
		r = cb_estop(w);
		int e = omng_estop_store(r[0] == '1');
		if (e) {
			co_log("The OLT's emergency stop (%s) stays in the U-Boot environment: %s could not be written (%d).",
			       r[0] == '1' ? "on" : "off", OMNG_ESTOP_PATH, e);
			return r;
		}
		co_log("The OLT's emergency stop (%s) moved from the U-Boot environment to %s.", r[0] == '1' ? "on" : "off",
		       OMNG_ESTOP_PATH);
	}
	if (v) {                                                  /* the file holds the latch: the variable goes */
		static const char *const nm[1] = { OMNG_ESTOP_ENV }, *const val[1] = { "" };
		(void)co_env_set(nm, val, 1);                     /* a refusal is logged there; the next boot tries again */
	}
	return r;
}

int co_env_health(struct co_env_health *h)
{
	memset(h, 0, sizeof *h);
	env_invalidate();
	int r = env_open_locked();
	if (r) return r;
	u32 hdr = g_env.redundant ? 5 : 4;
	h->redundant = g_env.redundant;
	h->total = g_env.envsize - hdr;
	h->fw_env_copy = g_env.current;
	for (int i = 0; i < (g_env.redundant ? 2 : 1); i++) {
		h->crc_ok[i] = g_env.info.crc_ok[i];
		h->flag[i] = g_env.redundant ? g_env.img[i][4] : 0;
	}
	h->active = g_env.redundant ? uenv_select_uboot(g_env.img[0], g_env.img[1], g_env.envsize) : 0;
	if (h->active < 0) h->active = g_env.current;
	h->identical = g_env.redundant && h->crc_ok[0] && h->crc_ok[1] &&
		       !memcmp(g_env.img[0] + hdr, g_env.img[1] + hdr, h->total);
	const u8 *d = g_env.img[h->active] + hdr;
	u32 u = 0;
	while (u + 1 < h->total && !(d[u] == 0 && d[u + 1] == 0)) u++;
	h->used = u + 2 <= h->total ? u + 2 : h->total;
	omng_uenv_unlock(&g_cx);
	env_invalidate();
	return 0;
}

/* =========================================================================================== driver CLI */
#ifndef CONFIG_ONU_SANDBOX
static int onu_fd(void)
{
	static int fd = -1;
	if (fd < 0) fd = gpon_open(GPON_ONU);
	return fd;
}

int co_onu_cli(const char *cmd, char *reply, u32 cap)
{
	int fd = onu_fd();
	reply[0] = 0;
	if (fd < 0) return -1;
	long n = gpon_cli(fd, GPON_ONU, cmd, reply, cap);
	if (n < 0) return -1;
	return (str_startswith(reply, "errorcode=") && co_atoi(reply + 10) == 0) ? 0 : 1;
}

int co_optic_fd(void)
{
	static int fd = -1;
	if (fd < 0) fd = gpon_open(GPON_OPTIC);
	return fd;
}

int co_optic_cli(const char *cmd, char *reply, u32 cap)
{
	int fd = co_optic_fd();
	reply[0] = 0;
	if (fd < 0) return -1;
	long n = gpon_cli(fd, GPON_OPTIC, cmd, reply, cap);
	if (n < 0) return -1;
	return (str_startswith(reply, "errorcode=") && co_atoi(reply + 10) == 0) ? 0 : 1;
}

int co_onu_typed(u32 req, void *data, u32 len)
{
	int fd = onu_fd();
	if (fd < 0) return -1;
	struct gpon_exchange x = { -1, len, data };
	if (ioctl(fd, req, &x) < 0) return -1;
	return x.error == 0 ? 0 : 1;
}
#else
static void sbx_append(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	if (fd < 0) return;
	io_write_all(fd, s, strlen(s));
	close(fd);
}

#ifndef CONFIG_ONU_VIE
static void unescape_b(char *s)                  /* printf %b: \n \r \t \\ */
{
	char *w = s;
	for (char *r = s; *r; r++) {
		if (*r == '\\' && r[1]) {
			r++;
			*w++ = *r == 'n' ? '\n' : *r == 'r' ? '\r' : *r == 't' ? '\t' : *r;
		} else {
			*w++ = *r;
		}
	}
	*w = 0;
}

#endif

#ifdef CONFIG_ONU_VIE
static int run_capture(const char *const argv[], char *out, size_t cap, int timeout_ms);
static int vie_cli(const char *prog, const char *cmd, char *reply, u32 cap)
{
	char buf[512];
	const char *argv[34];
	u32 n = 0;
	if (cap < GPON_CLI_BUF) {
		if (cap) reply[0] = 0;
		return -1;
	}
	argv[n++] = prog;
	strlcpy(buf, cmd, sizeof buf);
	for (char *p = buf; *p && n < 33;) {
		while (*p == ' ') *p++ = 0;
		if (!*p) break;
		argv[n++] = p;
		while (*p && *p != ' ') p++;
	}
	argv[n] = NULL;
	int r = run_capture(argv, reply, cap, 30000);
	u32 l = (u32)strlen(reply);
	while (l && (reply[l - 1] == '\n' || reply[l - 1] == '\r')) reply[--l] = 0;
	if (r < 0) return -1;
	return (str_startswith(reply, "errorcode=") && co_atoi(reply + 10) == 0) ? 0 : 1;
}

int co_onu_cli(const char *cmd, char *reply, u32 cap) { return vie_cli(OMNG_BIN_ONU, cmd, reply, cap); }
int co_optic_cli(const char *cmd, char *reply, u32 cap) { return vie_cli(OMNG_BIN_OPTIC, cmd, reply, cap); }
#else
/* the sandbox's `optic`: recorded as "<time> optic [verb] [arg]…", answered from /cfg/optic.<verb>.out (default "errorcode=0") */
int co_optic_cli(const char *cmd, char *reply, u32 cap)
{
	char line[512], arg1[64] = "", path[160];
	strbuf sb;
	if (cap < GPON_CLI_BUF) {
		if (cap) reply[0] = 0;
		return -1;
	}
	sb_init(&sb, line, sizeof line);
	sb_printf(&sb, "%lld optic", (long long)(s64)time(NULL));
	for (const char *p = cmd; *p;) {
		while (*p == ' ') p++;
		if (!*p) break;
		const char *e = p;
		while (*e && *e != ' ') e++;
		sb_puts(&sb, " [");
		sb_putn(&sb, p, (u32)(e - p));
		sb_puts(&sb, "]");
		if (!arg1[0]) strlcpy(arg1, p, MIN(sizeof arg1, (size_t)(e - p + 1)));
		p = e;
	}
	sb_putc(&sb, '\n');
	sbx_append("/cfg/stub.log", line);
	snprintf(path, sizeof path, "/cfg/optic.%s.out", arg1);
	if (io_read_file(path, reply, cap) < 0) strlcpy(reply, "errorcode=0", cap);
	return (str_startswith(reply, "errorcode=") && co_atoi(reply + 10) == 0) ? 0 : 1;
}

int co_onu_cli(const char *cmd, char *reply, u32 cap)
{
	char line[512], arg1[64] = "", path[160];
	strbuf sb;
	if (cap < GPON_CLI_BUF) {
		if (cap) reply[0] = 0;
		return -1;
	}
	sb_init(&sb, line, sizeof line);
	sb_printf(&sb, "%lld onu", (long long)(s64)time(NULL));
	for (const char *p = cmd; *p;) {
		while (*p == ' ') p++;
		if (!*p) break;
		const char *e = p;
		while (*e && *e != ' ') e++;
		sb_puts(&sb, " [");
		sb_putn(&sb, p, (u32)(e - p));
		sb_puts(&sb, "]");
		if (!arg1[0]) strlcpy(arg1, p, MIN(sizeof arg1, (size_t)(e - p + 1)));
		p = e;
	}
	sb_putc(&sb, '\n');
	sbx_append("/cfg/stub.log", line);
	reply[0] = 0;
	snprintf(path, sizeof path, "/cfg/onu.%s.seq", arg1);
	long n = io_read_file(path, reply, cap);
	if (n >= 0) {
		char *nl = strchr(reply, '\n');
		const char *rest = nl ? nl + 1 : "";
		if (*rest) io_replace_file(path, rest, strlen(rest), -1);
		else unlink(path);
		if (nl) *nl = 0;
		unescape_b(reply);
	} else {
		snprintf(path, sizeof path, "/cfg/onu.%s.out", arg1);
		if (io_read_file(path, reply, cap) < 0 && io_read_file("/cfg/onu.out", reply, cap) < 0) reply[0] = 0;
	}
	char rc[16];
	snprintf(path, sizeof path, "/cfg/onu.%s.rc", arg1);
	int code = io_read_file(path, rc, sizeof rc) > 0 ? co_atoi(rc) : 0;
	if (str_startswith(reply, "errorcode=") && co_atoi(reply + 10) != 0) code = 1;
	return code ? 1 : 0;
}
#endif /* CONFIG_ONU_VIE */

int co_onu_typed(u32 req, void *data, u32 len)
{
	char path[96], line[96];
	snprintf(line, sizeof line, "%lld onu [ioctl] [0x%08x] [%u]\n", (long long)(s64)time(NULL), req, len);
	sbx_append("/cfg/stub.log", line);
	if (req & 0x40000000u) {                       /* _IOC_READ (MIPS: dir bits 31-29, READ = 2) */
		char b[64];
		snprintf(path, sizeof path, "/cfg/onu.ioctl.%08x", req);
		if (len >= sizeof b || io_read_file(path, b, sizeof b) != (long)len) return -1;
		memcpy(data, b, len);
		explicit_bzero(b, sizeof b);
		return 0;
	}
	u32 rd = req == 0x80080313u ? 0x40080314u : req == 0x800a0315u ? 0x400a0316u : 0;
	char rc[16];
	snprintf(path, sizeof path, "/cfg/onu.ioctl.%08x.rc", req);
	if (io_read_file(path, rc, sizeof rc) > 0 && co_atoi(rc) != 0) return 1;
	snprintf(path, sizeof path, "/cfg/onu.ioctl.%08x.ignore", req);
	struct stat st;
	if (rd && stat(path, &st) != 0) {
		snprintf(path, sizeof path, "/cfg/onu.ioctl.%08x", rd);
		if (io_replace_file(path, data, len, 0644) != 0) return -1;
	}
	return 0;
}
#endif

/* =========================================================================================== processes */
/* the shell's $? of a child that ran (st: its wait status, < 0 when the wait failed) or did not (spawn: proc_spawn's -errno) */
static int sh_code(int spawn, int st)
{
	if (spawn < 0) return spawn == -ENOENT ? 127 : spawn == -EACCES ? 126 : -1;
	if (st < 0) return -1;
	return (st & 0x7f) == 0 ? (st >> 8) & 0xff : -1;
}

static int run_io(const char *const argv[], int timeout_ms, const struct proc_io *io)
{
	int pid = proc_spawn(argv, (const char *const *)environ, io, NULL);
	env_invalidate();
	if (pid < 0) return sh_code(pid, 0);
	int st = proc_wait(pid, timeout_ms);
	env_invalidate();
	uc_drop();
	return sh_code(0, st);
}

int co_run(const char *const argv[], int timeout_ms)
{
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	return run_io(argv, timeout_ms, &io);
}

/* co_run with the child's stdout captured into out (cap >= 2; NUL-terminated, "" on any capture failure, cut at cap-1 with the
 * rest drained): lib/proc's proc_capture_ex with this process's environment (co_run's children get it too). Same exit codes as
 * co_run; *wst (may be NULL) = the wait status, 1 << 30 when the child never ran. */
static int run_capture_err(const char *const argv[], char *out, size_t cap, int timeout_ms, int err, int *wst)
{
	int st = 1 << 30;                               /* "never waited for" */
	long r = proc_capture_ex(argv, (const char *const *)environ, err == CO_ERR_MERGE ? PROC_STDOUT : err, out, cap, timeout_ms,
				 &st, NULL);
	env_invalidate();                              /* a child may write the env (sfp_i2c does) */
	if (wst) *wst = st;
	if (st == 1 << 30) {                            /* nothing ran: the pipe or the spawn */
		out[0] = 0;
		return r == -ENOENT || r == -EACCES ? sh_code((int)r, 0) : -1;
	}
	uc_drop();
	if (r < 0) out[0] = 0;
	return sh_code(0, st);
}

static int run_capture(const char *const argv[], char *out, size_t cap, int timeout_ms)
{
	return run_capture_err(argv, out, cap, timeout_ms, PROC_INHERIT, NULL);
}

int co_run_capture_err(const char *const argv[], char *out, size_t cap, int timeout_ms, int err)
{
	co_dbg_exec("%s %s", argv[0], argv[1] ? argv[1] : "");
	int ws;
	int r = run_capture_err(argv, out, cap, timeout_ms, err, &ws);
	if (ws != 1 << 30)
		r = ws < 0 ? 128 + 9 : (ws & 0x7f) ? 128 + (ws & 0x7f) : (ws >> 8) & 0xff;
	co_dbg_fail(r, "%s", argv[0]);
	return r;
}

/* co_run with the child's stdout / stderr chosen (PROC_INHERIT, PROC_NULL) and stdin inherited — a boot script's child */
int co_run_io(const char *const argv[], int timeout_ms, int out, int err)
{
	struct proc_io io = { PROC_INHERIT, out, err };
	co_dbg_exec("%s %s", argv[0], argv[1] ? argv[1] : "");
	return run_io(argv, timeout_ms, &io);
}

static int sfp_set(int idx, const char *how, const char *val)
{
	char opt[16];
	snprintf(opt, sizeof opt, "-i%d", idx);     /* idx is 6..11: always fits */
	co_dbg_exec(OMNG_BIN_SFP_I2C " -i%d %s \"%s\"", idx, how, val);
	int r;
	char what[48];
	snprintf(what, sizeof what, "sfp_i2c %s %s", opt, how);
	if (child_env_guard(what)) {
		r = -1;
		co_dbg_fail(r, OMNG_BIN_SFP_I2C " -i%d %s \"%s\"", idx, how, val);
		return r;
	}
	const char *argv[] = { OMNG_BIN_SFP_I2C, opt, how, val, NULL };
	r = co_run(argv, 30000);
	co_dbg_fail(r, OMNG_BIN_SFP_I2C " -i%d %s \"%s\"", idx, how, val);
	return r;
}

int co_sfp_i2c_set(int idx, const char *val) { return sfp_set(idx, "-s", val); }
int co_sfp_i2c_set_hex(int idx, const char *hex) { return sfp_set(idx, "-X", hex); }

int co_sfp_i2c_get(char *out, size_t cap)
{
	out[0] = 0;
	co_dbg_exec(OMNG_BIN_SFP_I2C " -g");
	const char *argv[] = { OMNG_BIN_SFP_I2C, "-g", NULL };
	int r = run_capture(argv, out, cap, 30000);
	co_dbg_fail(r, OMNG_BIN_SFP_I2C " -g");
	return r;
}

int co_run_capture(const char *const argv[], char *out, size_t cap, int timeout_ms)
{
	co_dbg_exec("%s %s", argv[0], argv[1] ? argv[1] : "");
	int r = run_capture(argv, out, cap, timeout_ms);
	co_dbg_fail(r, "%s", argv[0]);
	return r;
}

/* SIGHUP to omcid. The kernel's own name for the pid is checked first (/proc/<pid>/comm = "omcid"): the pid
 * came from a /proc scan moments earlier and may have been reused since — and in a test chroot, whose /proc is a directory
 * of fakes with no comm file, a real kill would reach whatever HOST process owns that number. -1 = not sent. */
int co_omcid_hup(int pid)
{
#ifdef CONFIG_ONU_SANDBOX
	char line[64];
	snprintf(line, sizeof line, "kill [-HUP] [%d]\n", pid);
	sbx_append("/cfg/stub.log", line);
	return 0;
#else
	char path[32], comm[24];
	long n;
	snprintf(path, sizeof path, "/proc/%d/comm", pid);
	n = io_read_file(path, comm, sizeof comm - 1);
	if (n <= 0)
		return -1;
	comm[n] = 0;
	if (!str_eq(comm, "omcid\n") && !str_eq(comm, "omcid"))
		return -1;
	return kill(pid, SIGHUP) ? -errno : 0;
#endif
}

/* =========================================================================================== files */
int co_write_file(const char *path, const char *text)
{
	return io_replace_file(path, text, strlen(text), -1);
}
