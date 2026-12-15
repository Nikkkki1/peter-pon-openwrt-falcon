/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "io/io.h"
#include "mono/mono.h"
#include "parse/parse.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include "arena/arena.h"
#include "ucf/ucf.h"
#include "../common/omng_status.h"
#include "sha512crypt/sha512crypt.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

#define TOKEN_HEX 32u

/* one login of the HTTP door: its rpcd section, user, ACL group, token file; rw = its ACL lists go in read AND write */
struct login_def { const char *sec, *user, *acl, *token; bool rw; };
static const struct login_def L_AGENT = { AG_LOGIN_SEC, AG_LOGIN_USER, AG_LOGIN_ACL, AG_TOKEN, true };
static const struct login_def L_MON = { AG_MON_SEC, AG_MON_USER, AG_MON_ACL, AG_MON_TOKEN, false };

static bool is_token(const char *s)
{
	u32 n = 0;
	for (; s[n]; n++)
		if (!((s[n] >= '0' && s[n] <= '9') || (s[n] >= 'a' && s[n] <= 'f'))) return false;
	return n == TOKEN_HEX;
}

/* a token file: line 1 the token, line 2 its crypt hash. false when absent or not that shape */
static bool token_read_at(const char *rel, char *tok, u32 tcap, char *hash, u32 hcap)
{
	char b[512];
	tok[0] = hash[0] = 0;
	if (io_read_file(ag_p(rel), b, sizeof b) <= 0) return false;
	char *nl = strchr(b, '\n');
	if (!nl) return false;
	*nl = 0;
	char *h = nl + 1;
	h[strcspn(h, "\n")] = 0;
	if (!is_token(b) || strncmp(h, "$6$", 3) || strlen(h) < 20) return false;
	strlcpy(tok, b, tcap);
	strlcpy(hash, h, hcap);
	return true;
}

bool ag_mon_token_read(char *tok, u32 tcap)
{
	char hash[160];
	bool ok = token_read_at(AG_MON_TOKEN, tok, tcap, hash, sizeof hash);
	explicit_bzero(hash, sizeof hash);
	return ok;
}

static int token_make(const char *rel, char *tok, u32 tcap, char *hash, u32 hcap)
{
	static const char SALT[] = "./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
	u8 r[16 + 16];
	char t[TOKEN_HEX + 1], setting[24], out[SHA512CRYPT_OUT];
	int e = io_random(r, sizeof r);
	if (e) return e;
	for (u32 i = 0; i < 16; i++) snprintf(t + 2 * i, 3, "%02x", r[i]);
	memcpy(setting, "$6$", 3);
	for (u32 i = 0; i < 16; i++) setting[3 + i] = SALT[r[16 + i] & 63u];
	setting[19] = 0;
	const char *h = crypt_sha512(t, setting, out);
	explicit_bzero(r, sizeof r);
	if (!h || strncmp(h, "$6$", 3)) { explicit_bzero(t, sizeof t); explicit_bzero(out, sizeof out); return -EINVAL; }
	char file[TOKEN_HEX + 160];
	int n = snprintf(file, sizeof file, "%s\n%s\n", t, h);
	if (n <= 0 || (u32)n >= sizeof file) { explicit_bzero(t, sizeof t); explicit_bzero(out, sizeof out); return -E2BIG; }
	strlcpy(tok, t, tcap);
	strlcpy(hash, h, hcap);
	explicit_bzero(t, sizeof t);
	explicit_bzero(out, sizeof out);
	int w = io_replace_file(ag_p(rel), file, (size_t)n, 0600);
	explicit_bzero(file, sizeof file);
	return w;
}

/* ------------------------------------------------------------------------------------------- /etc/config/rpcd */
static char g_rf[64 * 1024];
static u8 g_ra[128 * 1024] __attribute__((aligned(8)));

static struct ucf_dirs rpcd_dirs(char *cd, char *sd, u32 cap)
{
	snprintf(cd, cap, "%s/etc/config", ag_root());
	snprintf(sd, cap, "%s/tmp/.uci", ag_root());
	return (struct ucf_dirs){ cd, sd };
}

static bool opt_is(const ucf_sec *s, const char *opt, const char *v)
{
	const ucf_opt *o = ucf_find_opt(s, opt);
	return o && !o->is_list && o->vals && str_eq(o->vals->v, v);
}

static bool list_is(const ucf_sec *s, const char *opt, const char *v)
{
	const ucf_opt *o = ucf_find_opt(s, opt);
	return o && o->is_list && o->vals && str_eq(o->vals->v, v) && !o->vals->next;
}

/* the state of /etc/config/rpcd for a login: *ours = its named section is a login of its user with this hash (hash NULL: any)
 * and exactly its ACL lists (a read-only login: no write option at all); *others = how many OTHER login sections name its user
 * (their @login[N] indexes in idx[]) */
static int rpcd_scan(const struct login_def *d, const char *hash, bool *ours, bool *present, u32 *idx, u32 cap, u32 *others)
{
	char cd[300], sd[300];
	struct ucf_dirs dirs = rpcd_dirs(cd, sd, sizeof cd);
	struct arena a;
	ucf_pkg p;
	*ours = *present = false;
	*others = 0;
	arena_init(&a, g_ra, sizeof g_ra);
	int r = ucf_load(&p, &a, "rpcd", &dirs, g_rf, sizeof g_rf);
	if (r) return r;
	u32 k = 0;
	for (const ucf_sec *s = p.secs; s; s = s->next) {
		if (!str_eq(s->type, "login")) continue;
		bool named = !s->anonymous && str_eq(s->name, d->sec);
		if (named) {
			*present = true;
			*ours = opt_is(s, "username", d->user) && (!hash || opt_is(s, "password", hash)) && list_is(s, "read", d->acl) &&
				(d->rw ? list_is(s, "write", d->acl) : !ucf_find_opt(s, "write"));
		} else if (opt_is(s, "username", d->user) && *others < cap) idx[(*others)++] = k;
		k++;
	}
	return 0;
}

static int rpcd_commit(const struct ucf_op *ops, u32 n, bool *changed)
{
	char cd[300], sd[300];
	struct ucf_dirs d = rpcd_dirs(cd, sd, sizeof cd);
	struct arena a;
	arena_init(&a, g_ra, sizeof g_ra);
	return ucf_commit_ops("rpcd", ops, n, &d, &a, changed);
}

/* delete the other sections naming our user (highest index first: the indexes below stay valid) */
static int rpcd_drop_others(const u32 *idx, u32 n, bool *changed)
{
	static char names[8][24];
	struct ucf_op ops[8];
	u32 k = 0;
	for (u32 i = n; i-- > 0 && k < ARRAY_LEN(ops);) {
		snprintf(names[k], sizeof names[k], "@login[%u]", idx[i]);
		ops[k] = (struct ucf_op){ UCF_DELETE, names[k], NULL, NULL };
		k++;
	}
	return k ? rpcd_commit(ops, k, changed) : 0;
}

static bool login_ready(const struct login_def *d)
{
	char tok[48], hash[160];
	bool ours, present;
	u32 idx[8], others;
	bool ok = token_read_at(d->token, tok, sizeof tok, hash, sizeof hash) &&
		  rpcd_scan(d, hash, &ours, &present, idx, ARRAY_LEN(idx), &others) == 0 && ours && !others;
	explicit_bzero(tok, sizeof tok);
	explicit_bzero(hash, sizeof hash);
	return ok;
}

bool ag_login_ready(void)
{
	return login_ready(&L_AGENT);
}

bool ag_mon_login_ready(void)
{
	return login_ready(&L_MON);
}

/* ------------------------------------------------------------------------------------------- the sessions */
/* destroy every rpcd session of a user: the count, or -1 when the session list could not be read (no ubusd: nothing is
 * logged in, or rpcd will not answer for a session either) */
static int sessions_kill(const char *who)
{
	static char out[256 * 1024];
	const char *ub = ag_p(AG_UBUS);
	const char *av[] = { ub, "-S", "call", "session", "list", NULL };
	int st = 0;
	bool trunc = false;
	long n = proc_capture_ex(av, NULL, PROC_NULL, out, sizeof out, 15000, &st, &trunc);
	if (n < 0 || !WIFEXITED(st) || WEXITSTATUS(st)) return -1;
	int killed = 0;
	const char *p = out, *end = out + n;
	/* one JSON object per reply (`-S`: one line each) */
	for (;;) {
		struct jv o = jv_at(p, end);
		if (!o.n) break;
		p = o.p + o.n;
		char sid[80], user[64];
		if (!jv_get_str(o, "ubus_rpc_session", sid, sizeof sid) || !jv_get_str(o, "data.username", user, sizeof user)) continue;
		if (!str_eq(user, who)) continue;
		bool hex = strlen(sid) == 32;
		for (u32 i = 0; hex && sid[i]; i++)
			hex = (sid[i] >= '0' && sid[i] <= '9') || (sid[i] >= 'a' && sid[i] <= 'f') || (sid[i] >= 'A' && sid[i] <= 'F');
		if (!hex) continue;
		char arg[96];
		snprintf(arg, sizeof arg, "{\"ubus_rpc_session\":\"%s\"}", sid);
		const char *dv[] = { ub, "call", "session", "destroy", arg, NULL };
		char ign[256];
		int s2 = 0;
		if (proc_capture_ex(dv, NULL, PROC_NULL, ign, sizeof ign, 15000, &s2, NULL) >= 0 && WIFEXITED(s2) && !WEXITSTATUS(s2))
			killed++;
	}
	return killed;
}

/* ------------------------------------------------------------------------------------------- auth: the sync */
/* one login made to match its switch `on`; rotate (on only) = a new token whatever the file holds */
static int login_sync(const struct login_def *d, bool on, bool rotate, struct auth_res *r)
{
	memset(r, 0, sizeof *r);
	r->on = on;
	bool ours, present, ch = false;
	u32 idx[8], others;
	if (on) {
		char tok[48], hash[160];
		if (rotate || !token_read_at(d->token, tok, sizeof tok, hash, sizeof hash)) {
			int e = token_make(d->token, tok, sizeof tok, hash, sizeof hash);
			if (e) { r->error = "the login's token could not be made"; return AG_REFUSED; }
			r->rotated = true;
		}
		explicit_bzero(tok, sizeof tok);
		if (rpcd_scan(d, hash, &ours, &present, idx, ARRAY_LEN(idx), &others)) {
			r->error = "/etc/config/rpcd cannot be read";
			return AG_REFUSED;
		}
		if (others && rpcd_drop_others(idx, others, &ch)) { r->error = "/etc/config/rpcd cannot be written"; return AG_REFUSED; }
		r->changed |= ch;
		if (!ours) {
			struct ucf_op ops[] = {
				{ UCF_DELETE, d->sec, NULL, NULL },
				{ UCF_SET, d->sec, NULL, "login" },
				{ UCF_SET, d->sec, "username", d->user },
				{ UCF_SET, d->sec, "password", hash },
				{ UCF_ADD_LIST, d->sec, "read", d->acl },
				{ UCF_ADD_LIST, d->sec, "write", d->acl },
			};
			/* (the delete first: a stale section of that name keeps no option of its own, e.g. a long `timeout`; a read-only
			 * login gets no write list) */
			u32 n = ARRAY_LEN(ops) - (d->rw ? 0u : 1u);
			if (rpcd_commit(present ? ops : ops + 1, present ? n : n - 1, &ch)) {
				r->error = "/etc/config/rpcd cannot be written";
				return AG_REFUSED;
			}
			r->changed = true;
		}
		explicit_bzero(hash, sizeof hash);
		/* a new token: whoever logged in with the old one is logged out */
		if (r->rotated) r->sessions = sessions_kill(d->user);
		return AG_OK;
	}
	if (rpcd_scan(d, NULL, &ours, &present, idx, ARRAY_LEN(idx), &others) == 0) {
		if (others && rpcd_drop_others(idx, others, &ch) == 0) r->changed |= ch;
		if (present) {
			struct ucf_op op = { UCF_DELETE, d->sec, NULL, NULL };
			if (rpcd_commit(&op, 1, &ch)) { r->error = "/etc/config/rpcd cannot be written"; return AG_REFUSED; }
			r->changed = true;
		}
	}
	struct stat st;
	if (stat(ag_p(d->token), &st) == 0) {
		(void)unlink(ag_p(d->token));
		r->changed = true;
	}
	/* the user's sessions end with its login; with nothing removed (every boot of a module whose switch is off) no ubus call is
	 * made */
	if (r->changed) r->sessions = sessions_kill(d->user);
	return AG_OK;
}

static int auth_sync(struct auth_res *r)
{
	ag_conf_reload();
	int rc = login_sync(&L_AGENT, ag_enabled(), false, r);
	if (!r->on) (void)unlink(ag_p(AG_IDLE));
	return rc;
}

int ag_mon_sync(bool on, bool rotate, struct auth_res *r)
{
	return login_sync(&L_MON, on, rotate, r);
}

int ag_auth(int argc, char **argv)
{
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	if (a.npos) return ag_fail(AG_USAGE, a.json, "usage", "auth: unknown argument %s", a.pos[0]);
	slog_open("omng agent", 0, LOG_DAEMON);
	struct auth_res r, m;
	int rc = auth_sync(&r);
	if (rc) {
		slog(LOG_ERR, "agent: the HTTP login of user %s could not be %s: %s", AG_LOGIN_USER, r.on ? "set up" : "removed", r.error);
		return ag_fail(rc, a.json, "failed", "%s", r.error);
	}
	if (r.changed || r.sessions > 0)
		slog(LOG_NOTICE, "agent: HTTP login of user %s %s%s", AG_LOGIN_USER,
		     r.on ? (r.rotated ? "set up with a new token" : "set up") : "removed",
		     r.sessions > 0 ? "; its open sessions were ended" : "");
	int mrc = ag_mon_sync(ag_monitor_enabled(), false, &m);
	if (mrc) {
		slog(LOG_ERR, "agent: the monitoring login of user %s could not be %s: %s", AG_MON_USER, m.on ? "set up" : "removed", m.error);
		return ag_fail(mrc, a.json, "failed", "the monitoring login: %s", m.error);
	}
	if (m.changed || m.sessions > 0)
		slog(LOG_NOTICE, "agent: monitoring login of user %s %s%s", AG_MON_USER,
		     m.on ? (m.rotated ? "set up with a new key" : "set up") : "removed",
		     m.sessions > 0 ? "; its open sessions were ended" : "");
	static char ob[768];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	if (a.json) {
		ag_json_head(&sb, true, r.on ? "on" : "off");
		sb_puts(&sb, ",\"user\":");
		omng_json_str(&sb, AG_LOGIN_USER);
		sb_printf(&sb, ",\"changed\":%s,\"new_token\":%s,\"sessions_ended\":", r.changed ? "true" : "false",
			  r.rotated ? "true" : "false");
		if (r.sessions >= 0) sb_printf(&sb, "%d", r.sessions); else sb_puts(&sb, "null");
		sb_printf(&sb, ",\"monitor\":{\"on\":%s,\"user\":\"%s\",\"changed\":%s,\"new_token\":%s,\"sessions_ended\":",
			  m.on ? "true" : "false", AG_MON_USER, m.changed ? "true" : "false", m.rotated ? "true" : "false");
		if (m.sessions >= 0) sb_printf(&sb, "%d", m.sessions); else sb_puts(&sb, "null");
		sb_puts(&sb, "}}\n");
	} else {
		sb_printf(&sb, "HTTP login %s: %s%s\n", AG_LOGIN_USER, r.on ? (r.rotated ? "set up, new token" : "set up") : "removed",
			  r.changed ? "" : " (nothing to change)");
		if (r.sessions > 0) sb_printf(&sb, "sessions ended: %d\n", r.sessions);
		sb_printf(&sb, "monitoring login %s: %s%s\n", AG_MON_USER, m.on ? (m.rotated ? "set up, new key" : "set up") : "removed",
			  m.changed ? "" : " (nothing to change)");
		if (m.sessions > 0) sb_printf(&sb, "monitoring sessions ended: %d\n", m.sessions);
	}
	return ag_out(&sb);
}

/* ------------------------------------------------------------------------------------------- idle: the auto-off */
/* the moment the API switches itself off, on the uptime clock (ms), as the idle instance last wrote it; -1 = not counting */
s64 ag_idle_deadline_ms(void)
{
	char b[48];
	u64 x;
	if (io_read_file(ag_p(AG_IDLE), b, sizeof b) <= 0) return -1;
	b[strcspn(b, "\n")] = 0;
	return parse_u64_full(b, 10, &x) == 0 && x < (1ull << 62) ? (s64)x : -1;
}

static void idle_write(u64 deadline)
{
	char b[32];
	int n = snprintf(b, sizeof b, "%llu\n", (unsigned long long)deadline);
	(void)io_replace_file(ag_p(AG_IDLE), b, (size_t)n, 0644);
}

static bool beat_mtime(struct timespec *t)
{
	struct stat st;
	if (stat(ag_p(AG_BEAT), &st)) return false;
	*t = st.st_mtim;
	return true;
}

static int switch_off(u32 idle_s)
{
	char cd[300], sd[300];
	snprintf(cd, sizeof cd, "%s/etc/config", ag_root());
	snprintf(sd, sizeof sd, "%s/tmp/.uci", ag_root());
	struct ucf_dirs d = { cd, sd };
	struct ucf_op op = { UCF_SET, "main", "enabled", "0" };
	struct arena a;
	bool ch = false;
	arena_init(&a, g_ra, sizeof g_ra);
	if (ucf_commit_ops(AG_CONF_PKG, &op, 1, &d, &a, &ch)) {
		slog(LOG_ERR, "agent: no agent call for %u s, but the switch could not be turned off (/etc/config/omci_agent)", idle_s);
		return -1;
	}
	slog(LOG_NOTICE, "agent: no agent call for %u s: agent access switched itself off (omci_agent.main.idle_off)", idle_s);
	struct auth_res r;
	(void)auth_sync(&r);
	/* the service's own reload: `omng agent off` reverts the API's open trial (closed by switch) and this instance is not declared again */
	struct stat st;
	if (stat(ag_p(AG_INIT), &st) == 0) {
		const char *av[] = { ag_p(AG_INIT), "reload", NULL };
		struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
		int pid = proc_spawn(av, NULL, &io, NULL);
		if (pid > 0) (void)proc_wait(pid, 120000);
	}
	return 0;
}

int ag_idle(int argc, char **argv)
{
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	if (a.npos) return ag_fail(AG_USAGE, a.json, "usage", "idle: unknown argument %s", a.pos[0]);
	slog_open("omng agent", 0, LOG_DAEMON);
	(void)mkdir(ag_p(AG_RUN_DIR), 0755);
	struct timespec seen = { 0, 0 }, t;
	bool have = beat_mtime(&seen);
	u64 last = ag_uptime_ms(), written = 0;
	for (;;) {
		ag_conf_reload();
		u32 idle_s = ag_conf_u32("idle_off", AG_IDLE_OFF_DEF);
		if (!ag_enabled() || !idle_s) {
			(void)unlink(ag_p(AG_IDLE));
			return 0;
		}
		u64 now = ag_uptime_ms();
		if (beat_mtime(&t) && (!have || t.tv_sec != seen.tv_sec || t.tv_nsec != seen.tv_nsec)) {
			seen = t;
			have = true;
			last = now;
		}
		u64 deadline = last + (u64)idle_s * 1000u;
		if (now >= deadline) {
			(void)switch_off(idle_s);
			(void)unlink(ag_p(AG_IDLE));
			return 0;
		}
		if (deadline != written) { idle_write(deadline); written = deadline; }
		mono_sleep_ms(AG_IDLE_TICK_MS);
	}
}
