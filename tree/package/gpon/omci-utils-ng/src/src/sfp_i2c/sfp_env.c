/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_env.c — see sfp_env.h. SYS (MIPS). */
#include "sfp_env.h"
#include "../common/omng_env.h"
#include "uenv/uenv.h"
#include "sfp_img.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <syslog.h>
#include <sys/stat.h>

static struct omng_uenv g_x;
#define g_env (g_x.e)
static int g_state;                         /* 0 = no snapshot, 1 = snapshot valid, < 0 = unreadable (the error) */
static int g_read_err;                      /* error of the last failed open, 0 after a good one */
static bool g_err_logged;                   /* one "unreadable" line per episode (reset by a good read) */
static u32 g_lock_ms = ENV_LOCK_WAIT_CLI_MS;

#define STAT_DIR "/var/run/omci-ng"
#define STAT_FILE STAT_DIR "/sfp_i2c.env"

static u32 uenv_flags(void) { return SFP_I2C_MTD_WRITE ? UENV_ALLOW_MTD_WRITE : 0; }
void env_invalidate(void) { g_state = 0; omng_uenv_release(&g_x); }
void env_lock_wait_ms(u32 ms) { g_lock_ms = ms; }
int env_read_error(void) { return g_read_err; }

static int open_locked(void)
{
	int r = omng_uenv_open(&g_x, NULL, NULL, uenv_flags(), true, g_lock_ms, NULL);
	g_read_err = r;
	if (!r) g_err_logged = false;
	else if (!g_err_logged) {
		g_err_logged = true;
		slog(LOG_ERR, "U-Boot environment unreadable (error %d%s): nothing is read from it or written to it",
			  r, r == -ETIMEDOUT ? ": lock wait exhausted" : r == -EBADMSG ? ": no copy has a valid CRC" : "");
	}
	return r;
}
static void close_locked(void)
{
	omng_uenv_unlock(&g_x);                  /* the images stay mapped: the snapshot (until env_invalidate) */
}

static int load(void)
{
	if (g_state) return g_state > 0 ? 0 : g_state;
	int r = open_locked();
	if (r) { g_state = r; return r; }
	close_locked();                         /* snapshot taken; lock released, like fw_printenv */
	g_state = 1;
	return 0;
}

int env_get(const char *name, char *out, u32 cap)
{
	out[0] = 0;
	if (load()) return ENV_UNREADABLE;
	const char *v = uenv_getvar(&g_env, name);
	if (!v || !*v) return ENV_ABSENT;       /* missing, or empty (stock's sscanf %[^\n] fails on "") */
	u32 lim = 1023u - (u32)strlen(name); /* stock read ONE 1024-byte fread of "name=value\n" */
	u32 i = 0;
	while (v[i] && v[i] != '\n' && i < lim && i + 1 < cap) { out[i] = v[i]; i++; }
	out[i] = 0;
	return 0;
}

/* ---------------------------------------------------------------------------------------------- stats */
static void stats_parse(const char *t, struct env_stats *st)
{
	memset(st, 0, sizeof *st);
	while (*t) {
		const char *k = t, *sp = t;
		while (*sp && *sp != ' ' && *sp != '\n') sp++;
		const char *v = *sp == ' ' ? sp + 1 : sp, *e = v;
		while (*e && *e != '\n') e++;
		u32 kl = (u32)(sp - k);
		char val[40];
		u32 vl = (u32)(e - v) < sizeof val - 1 ? (u32)(e - v) : sizeof val - 1;
		memcpy(val, v, vl);
		val[vl] = 0;
		u32 n = 0;
		parse_u32_full(val, 10, &n);
		if (kl == 6 && !strncmp(k, "writes", 6)) st->writes = n;
		else if (kl == 7 && !strncmp(k, "refused", 7)) st->refused = n;
		else if (kl == 8 && !strncmp(k, "failures", 8)) st->failures = n;
		else if (kl == 7 && !strncmp(k, "last_at", 7)) st->last_at = n;
		else if (kl == 8 && !strncmp(k, "last_key", 8)) strlcpy(st->last_key, val, sizeof st->last_key);
		t = *e ? e + 1 : e;
	}
}
void env_stats_read(struct env_stats *st)
{
	char buf[512];
	long n = io_read_file(STAT_FILE, buf, sizeof buf);
	if (n < 0) buf[0] = 0;
	stats_parse(buf, st);
}
/* called with the env lock held (or for a refusal, where a lost increment is harmless) */
static void stats_bump(int what, const char *key)
{
	struct env_stats st;
	env_stats_read(&st);
	if (what == 0) st.writes++;
	else if (what == 1) st.refused++;
	else st.failures++;
	if (key) strlcpy(st.last_key, key, sizeof st.last_key);
	st.last_at = (u32)(mono_ms() / 1000);
	char buf[256];
	int n = snprintf(buf, sizeof buf, "writes %u\nrefused %u\nfailures %u\nlast_key %s\nlast_at %u\n",
			    st.writes, st.refused, st.failures, st.last_key[0] ? st.last_key : "-", st.last_at);
	mkdir("/var/run", 0755);
	mkdir(STAT_DIR, 0755);
	io_replace_file(STAT_FILE, buf, (size_t)n, 0644);
}
void env_count_refused(const char *key) { stats_bump(1, key); }

/* ------------------------------------------------------------------------------------------ the write */
/* omng_env.h's ONE write sequence: the credential guard, the simulation, the tripwire, the MTD guard (a char-device
 * env is written only by the drop-in build, SFP_I2C_MTD_WRITE=1, running as EXACTLY /usr/sbin/omng — "<path> (deleted)", the
 * running daemon after an in-place upgrade of that file, is accepted and logged once; config_onu refuses it — and only to
 * the mtdN /proc/mtd calls "uboot_env"), the env-safety verdict and the write. The texts and the counts below are this
 * program's (its tests read them). */
static struct omng_uenv_wr sfp_wr(env_same_fn same, void *ctx)
{
	struct omng_uenv_wr w = { .mtd_switch = SFP_I2C_MTD_WRITE, .accept_deleted = true, .same = same, .ctx = ctx };
	return w;
}

static void mtd_refusal(const struct omng_uenv_wr *w)
{
	switch (w->mtd_verdict) {
	case OMNG_MTD_SWITCH:
		/* constant-folded: the shipped build (switch = 1) carries no copy of this text — check-sfp_i2c asserts it */
		slog(LOG_WARNING, "U-Boot environment on %s not written: %s.", w->mtd_path,
			  SFP_I2C_MTD_WRITE ? "" : "this build has MTD writes disabled");
		break;
	case OMNG_MTD_EXE:
		slog(LOG_WARNING, "U-Boot environment on %s not written: not running as " OMNG_PROGRAM_PATH ".", w->mtd_path);
		break;
	case OMNG_MTD_NOTMTD:
		slog(LOG_WARNING, "U-Boot environment not written: %s is not an /dev/mtdN device.", w->mtd_path);
		break;
	default:
		slog(LOG_WARNING, "U-Boot environment not written: %s is not the uboot_env partition.", w->mtd_path);
		break;
	}
}

int env_update(const char *const *names0, const char *const *values0, u32 n0, const char *why, bool *written,
	       env_same_fn same, void *ctx)
{
	static bool deleted_logged;
	if (written) *written = false;
	env_invalidate();
	int r = open_locked();
	if (r) {
		slog(LOG_ERR, "U-Boot environment not written (%s): cannot read it (error %d).", why, r);
		stats_bump(1, names0[0]);                 /* nothing opened for writing: a refusal, not a failure */
		return ENV_EUNREADABLE;
	}
	struct omng_uenv_wr w = sfp_wr(same, ctx);
	r = omng_uenv_write(&g_x, names0, values0, n0, &w);
	const char *first = w.nb ? names0[w.idx[0]] : names0[0];
	if (w.exe_deleted && !deleted_logged) {
		deleted_logged = true;
		slog(LOG_NOTICE, OMNG_PROGRAM_PATH " was replaced while this process runs; env writes stay allowed.");
	}
	switch (w.step) {
	case OMNG_UENV_WR_OK:
		if (w.written) {
			char keys[160];
			strbuf sb;
			sb_init(&sb, keys, sizeof keys);
			for (u32 k = 0; k < w.nb; k++) sb_printf(&sb, "%s%s", k ? "," : "", names0[w.idx[k]]);
			slog(LOG_NOTICE, "U-Boot environment written (%s): %s", why, keys);
			stats_bump(0, names0[w.idx[w.nb - 1]]);
		}
		break;
	case OMNG_UENV_WR_GUARD:
		slog(LOG_ERR, "U-Boot environment not written (%s): it would delete %s (credential guard).", why,
			  names0[w.idx[w.at]]);
		first = names0[w.idx[w.at]];
		break;
	case OMNG_UENV_WR_FIT:
		slog(LOG_ERR, "U-Boot environment not written (%s): the new values do not fit (error %d).", why, r);
		break;
	case OMNG_UENV_WR_TRIPWIRE:
		slog(LOG_ERR, "U-Boot environment not written (%s): %s would change (tripwire).", why, w.var);
		break;
	case OMNG_UENV_WR_MTD:
		mtd_refusal(&w);
		break;
	case OMNG_UENV_WR_UNSAFE:
		slog(LOG_ERR, "U-Boot environment not written (%s): %s.", why, w.why);
		break;
	case OMNG_UENV_WR_REFUSED:
		slog(LOG_ERR, "U-Boot environment not written (%s): it cannot be written (error %d).", why, r);
		break;
	default:
		slog(LOG_ERR, "U-Boot environment write failed (%s): error %d.", why, r);
		break;
	}
	if (w.step != OMNG_UENV_WR_OK) stats_bump(omng_uenv_wr_outcome(&w) == OMNG_UENV_OUT_FAILED ? 2 : 1, first);
	close_locked();
	env_invalidate();
	if (written) *written = w.written;
	return r;
}

int env_set(const char *const *names, const char *const *values, u32 n, const char *why, bool *written)
{
	return env_update(names, values, n, why, written, 0, 0);
}
