/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "io/io.h"
#include "proc/proc.h"
#include "mono/mono.h"
#include "../common/omng_status.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

/* ------------------------------------------------------------------------------------------- small helpers */
static void md_text(strbuf *sb, const char *s, u32 max)
{
	/* one line of plain text: control bytes become spaces; past max bytes cut on a UTF-8 boundary, with "..." */
	size_t n = strlen(s), cut = n;
	if (n > max) {
		cut = max;
		while (cut > 0 && ((u8)s[cut] & 0xC0u) == 0x80u) cut--;
	}
	for (size_t i = 0; i < cut; i++) sb_putc(sb, (u8)s[i] < 0x20 ? ' ' : s[i]);
	if (cut < n) sb_puts(sb, "...");
}

static bool doc_writer_alive(struct jv d)
{
	return d.n && ag_pid_alive(jv_get_s64(d, "pid", 0));
}

static const char *ostate(s64 s)
{
	static const char *const n[] = { "O0", "O1", "O2", "O3", "O4", "O5", "O6", "O7" };
	return s >= 0 && s <= 7 ? n[s] : "unknown";
}

/* an option whose old / new value may be shown: not a credential, not an identity, not an address (fail closed) */
static bool name_ok(const char *target)
{
	if (strncmp(target, "service:", 8) == 0) return true;
	if (strncmp(target, "uci:", 4)) return false;                      /* env: values are never shown */
	static const char *const pkg_deny[] = { "uci:rpcd.", "uci:dropbear.", "uci:system.", "uci:uhttpd.", "uci:sfp_eeprom.",
						"uci:wireless.", "uci:luci." };
	for (u32 i = 0; i < ARRAY_LEN(pkg_deny); i++)
		if (!strncmp(target, pkg_deny[i], strlen(pkg_deny[i]))) return false;
	const char *opt = strrchr(target, '.');
	if (!opt) return false;
	opt++;
	char lo[64];
	u32 i = 0;
	for (; opt[i] && i + 1 < sizeof lo; i++) lo[i] = (char)((opt[i] >= 'A' && opt[i] <= 'Z') ? opt[i] + 32 : opt[i]);
	lo[i] = 0;
	static const char *const deny[] = { "serial", "passw", "pwd", "loid", "key", "mac", "addr", "ip", "gateway", "dns", "host",
					    "vendor", "equip", "ont_version", "omcid_version", "sw_ver", "hw_ver", "image", "ident",
					    "goi", "user", "name", "model", "uid", "eui", "secret", "token", "ssid" };
	for (u32 k = 0; k < ARRAY_LEN(deny); k++)
		if (strstr(lo, deny[k])) return false;
	size_t l = strlen(lo);
	if (l >= 2 && !strcmp(lo + l - 2, "sn")) return false;
	return true;
}

static bool value_ok(const char *v)
{
	u32 n = 0, hexrun = 0, dots = 0, colons = 0;
	bool digits_dots = true;
	for (const char *p = v; *p; p++, n++) {
		char c = *p;
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr(" _.:,@/+-", c);
		if (!ok || n >= 64) return false;
		bool hx = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
		hexrun = hx ? hexrun + 1 : 0;
		if (hexrun >= 8) return false;
		if (c == '.') dots++;
		if (c == ':') colons++;
		if (!(c == '.' || (c >= '0' && c <= '9'))) digits_dots = false;
	}
	if (digits_dots && dots == 3) return false;                        /* an IPv4 address */
	if (colons >= 2) return false;                                      /* a MAC or an IPv6 address */
	return true;
}

/* ------------------------------------------------------------------------------------------- the parts */
static char g_asst[256 * 1024];
static char g_hist[64 * 1024];
static char g_big2[64 * 1024];

struct wrong { char line[160]; };
static struct wrong g_wrong[24];
static u32 g_nwrong;
static void wrong(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void wrong(const char *fmt, ...)
{
	if (g_nwrong >= ARRAY_LEN(g_wrong)) return;
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(g_wrong[g_nwrong++].line, sizeof g_wrong[0].line, fmt, ap);
	va_end(ap);
}

static char g_sid[16 * 1024];
static void part_module(strbuf *sb, const char *model, const char *board)
{
	const char *av[] = { ag_p(OMNG_PROGRAM_PATH), "stick_id", "--json", NULL };
	int st = 0;
	bool trunc = false;
	struct stat fs;
	long n = stat(av[0], &fs) ? -1 : proc_capture_ex(av, NULL, PROC_NULL, g_sid, sizeof g_sid, 15000, &st, &trunc);
	struct jv d = n > 0 && !trunc && st == 0 ? jv_at(g_sid, g_sid + n) : (struct jv){ NULL, 0 }, arr, el;
	struct jit it;
	char name[96] = "", verdict[24] = "", eeprom[24] = "", mv[24] = "", mname[64] = "", m[64];
	sb_puts(sb, "- module: ");
	if (!d.n || !jv_get_str(d, "stick_id.board.verdict", verdict, sizeof verdict)) {
		sb_puts(sb, "not identified (omng stick_id gave no answer)\n");
	} else {
		jv_get_str(d, "stick_id.board.name", name, sizeof name);
		char smodel[64] = "", basis[16] = "";
		jv_get_str(d, "stick_id.board.model", smodel, sizeof smodel);
		jv_get_str(d, "stick_id.board.model_basis", basis, sizeof basis);
		if (name[0] && smodel[0]) {
			/* the ONE model stick_id names — the fit whose maker the factory marks name, or the only
			 * fit — leads the line; the board and how sure stay beside it */
			md_text(sb, smodel, 60);
			sb_printf(sb, " (%s; board ", !strcmp(basis, "maker") ? "the maker's marks" : "the only model its EEPROM fits");
			md_text(sb, name, 80);
			sb_printf(sb, ", %s)", verdict);
		} else if (name[0]) {
			/* the models the board's EEPROM verdict fits, else every model of the board */
			bool any = false;
			for (int pass = 0; pass < 2 && !any; pass++)
				if (jv_get(d, pass ? "stick_id.board.models" : "stick_id.board.fits", &arr) && jit_start(arr, &it))
					while (jit_next(&it, NULL, &el))
						if (jv_str(el, m, sizeof m) && m[0]) {
							sb_puts(sb, any ? " / " : "");
							md_text(sb, m, 60);
							any = true;
						}
			sb_puts(sb, any ? " (board " : "(board ");
			md_text(sb, name, 80);
			sb_printf(sb, ", %s)", verdict);
		} else
			sb_printf(sb, "an unknown FALC ON stick (board %s)", verdict);
		if (jv_get_str(d, "stick_id.eeprom.verdict", eeprom, sizeof eeprom) && eeprom[0])
			sb_printf(sb, "; EEPROM %s", eeprom);
		jv_get_str(d, "stick_id.maker.verdict", mv, sizeof mv);
		jv_get_str(d, "stick_id.maker.name", mname, sizeof mname);
		if (mname[0] && (!strcmp(mv, "factory") || !strcmp(mv, "probably"))) {
			sb_printf(sb, "; maker %s ", mv);
			md_text(sb, mname, 60);
		} else if (mv[0])
			sb_printf(sb, "; maker %s", mv);
		sb_putc(sb, '\n');
	}
	sb_puts(sb, "- firmware built for: ");
	md_text(sb, model[0] ? model : "(model unknown)", 80);
	if (board[0]) {
		sb_puts(sb, " (board ");
		md_text(sb, board, 60);
		sb_putc(sb, ')');
	}
	sb_putc(sb, '\n');
}

/* the Connection assistant's verdict: stages + findings codes (never a text: those may quote an identity) */
static void part_assistant(strbuf *sb)
{
	const char *av[] = { ag_p("/usr/bin/omci_assist"), "--json", NULL };
	int st = 0;
	bool trunc = false;
	struct stat s;
	sb_puts(sb, "\n### Connection assistant\n");
	if (stat(av[0], &s)) { sb_puts(sb, "- not installed on this module\n"); return; }
	long n = proc_capture_ex(av, NULL, PROC_NULL, g_asst, sizeof g_asst, 15000, &st, &trunc);
	struct jv d = n > 0 && !trunc ? jv_at(g_asst, g_asst + n) : (struct jv){ NULL, 0 }, arr, el;
	struct jit it;
	char a[64], b[64], c[64];
	if (!d.n || !jv_get(d, "stages", &arr)) {
		char err[160] = "";
		if (d.n) jv_get_str(d, "error", err, sizeof err);
		sb_printf(sb, "- no answer (%s)\n", err[0] ? "it reported an error" : n < 0 ? "it did not finish in 15 s" : "unreadable");
		return;
	}
	sb_puts(sb, "- stages:");
	bool first = true;
	if (jit_start(arr, &it))
		while (jit_next(&it, NULL, &el)) {
			a[0] = b[0] = c[0] = 0;
			jv_get_str(el, "id", a, sizeof a);
			jv_get_str(el, "state", b, sizeof b);
			jv_get_str(el, "code", c, sizeof c);
			sb_printf(sb, "%s %s %s%s%s%s", first ? "" : " ·", a, b, c[0] ? " (" : "", c, c[0] ? ")" : "");
			first = false;
			if (b[0] && strcmp(b, "ok") && strcmp(b, "pass") && strcmp(b, "skip") && strcmp(b, "n/a"))
				wrong("stage %s: %s%s%s%s", a, b, c[0] ? " (" : "", c, c[0] ? ")" : "");
		}
	sb_puts(sb, first ? " none\n" : "\n");
	sb_puts(sb, "- findings:");
	first = true;
	if (jv_get(d, "findings", &arr) && jit_start(arr, &it))
		while (jit_next(&it, NULL, &el)) {
			a[0] = b[0] = c[0] = 0;
			jv_get_str(el, "code", a, sizeof a);
			jv_get_str(el, "severity", b, sizeof b);
			jv_get_str(el, "stage", c, sizeof c);
			bool applied = false;
			struct jv v;
			if (jv_get(el, "applied", &v)) jv_bool(v, &applied);
			sb_printf(sb, "%s %s (%s, %s%s)", first ? "" : " ·", a, b, c, applied ? ", fix applied" : "");
			first = false;
			if (!strcasecmp(b, "error") || !strcasecmp(b, "warn") || !strcasecmp(b, "warning") || !strcasecmp(b, "critical"))
				wrong("finding %s (%s, stage %s)", a, b, c);
		}
	sb_puts(sb, first ? " none\n" : "\n");
}

/* omcid's Service Map: counts, the services not delivered and why, the local settings it could not place */
static void part_services(strbuf *sb)
{
	static struct ag_fbuf sm;
	struct jv d = jv_file_grow(ag_p(AG_D_SVCMAP), &sm), arr, el, v;
	struct jit it;
	sb_puts(sb, "\n### Services (omcid's Service Map)\n");
	if (!d.n || !jv_get(d, "services", &arr)) { sb_puts(sb, "- no Service Map (omcid has not compiled one this boot)\n"); return; }
	u32 yes = 0, no = 0, unk = 0, absent = 0, listed = 0;
	char id[48], role[24], del[16], why[400];
	if (jit_start(arr, &it))
		while (jit_next(&it, NULL, &el)) {
			bool ab = false;
			if (jv_get(el, "absent_uni", &v)) jv_bool(v, &ab);
			if (ab) { absent++; continue; }
			del[0] = 0;
			jv_get_str(el, "delivered", del, sizeof del);
			if (!strcmp(del, "yes")) {
				char ts[16] = "";
				yes++;
				/* "delivered" is the set-up's; a TV service whose frames were not seen reaching the router says so */
				if (jv_get_str(el, "traffic.state", ts, sizeof ts) && !strcmp(ts, "not_seen") && listed++ < 12) {
					id[0] = 0;
					jv_get_str(el, "id", id, sizeof id);
					sb_printf(sb, "- %s multicast: set up, no TV traffic seen reaching the router (%lld passed, %lld arrived)\n", id,
						  (long long)jv_get_s64(el, "traffic.forwarded", 0), (long long)jv_get_s64(el, "traffic.arrived", 0));
				}
				continue;
			}
			if (!strcmp(del, "no")) no++; else unk++;
			if (listed++ >= 12) continue;
			id[0] = role[0] = why[0] = 0;
			jv_get_str(el, "id", id, sizeof id);
			jv_get_str(el, "role", role, sizeof role);
			jv_get_str(el, "why", why, sizeof why);
			sb_printf(sb, "- %s %s: delivered %s", id, role, del[0] ? del : "unknown");
			if (why[0]) { sb_puts(sb, " — "); md_text(sb, why, 240); }
			sb_putc(sb, '\n');
			if (!strcmp(del, "no")) wrong("service %s (%s) is not delivered", id, role);
		}
	sb_printf(sb, "- %u service(s): %u delivered, %u not delivered, %u unknown", yes + no + unk, yes, no, unk);
	if (absent) sb_printf(sb, " (+%u for a UNI this module lacks, not counted)", absent);
	sb_putc(sb, '\n');
	if (jv_get(d, "conflicts", &arr) && jit_start(arr, &it)) {
		char text[300];
		while (jit_next(&it, NULL, &el)) {
			text[0] = 0;
			jv_get_str(el, "text", text, sizeof text);
			sb_puts(sb, "- a local setting not placed: ");
			md_text(sb, text, 240);
			sb_putc(sb, '\n');
			wrong("a local VLAN setting could not be placed");
		}
	}
}

static char g_ids[1024][24];
static bool hist_has(u32 n, const char *id)
{
	for (u32 i = 0; i < n; i++) if (!strcmp(g_ids[i], id)) return true;
	return false;
}

/* one history entry: id, kind, outcome, who closed it, verdict, why; each change's target and (when allowed) old -> new */
static void entry_line(strbuf *sb, struct jv d)
{
	char id[24] = "", kind[24] = "", outc[32] = "", by[32] = "", byc[32] = "", verdict[32] = "", why[200] = "", act[64] = "";
	jv_get_str(d, "id", id, sizeof id);
	jv_get_str(d, "kind", kind, sizeof kind);
	jv_get_str(d, "outcome", outc, sizeof outc);
	jv_get_str(d, "by", by, sizeof by);
	jv_get_str(d, "by_close", byc, sizeof byc);
	jv_get_str(d, "verdict", verdict, sizeof verdict);
	jv_get_str(d, "why", why, sizeof why);
	s64 rc = jv_get_s64(d, "rc", -1000);
	sb_printf(sb, "- %s %s %s", id, kind, outc[0] ? outc : "open");
	if (byc[0] || by[0]) sb_printf(sb, " by %s", byc[0] ? byc : by);
	if (!strcmp(kind, "experiment") && verdict[0]) sb_printf(sb, " (verdict %s)", verdict);
	if (jv_get_str(d, "action", act, sizeof act)) sb_printf(sb, ": %s, exit %lld", act, (long long)rc);
	else if (!strcmp(kind, "run")) sb_printf(sb, ": a command (its words are left out), exit %lld", (long long)rc);
	if (why[0] && strcmp(kind, "run") && !jv_get_str(d, "action", act, sizeof act)) { sb_puts(sb, " — "); md_text(sb, why, 160); }
	sb_putc(sb, '\n');
	struct jv ch, c;
	struct jit it;
	if (jv_get(d, "changes", &ch) && jit_start(ch, &it))
		while (jit_next(&it, NULL, &c)) {
			char t[200] = "", o[200], n[200], co[32] = "", door[24] = "";
			jv_get_str(c, "target", t, sizeof t);
			jv_get_str(c, "outcome", co, sizeof co);
			if (jv_get_str(c, "kind", door, sizeof door) && !strcmp(door, "door")) {
				jv_get_str(c, "door", door, sizeof door);
				sb_printf(sb, "  - one-way door: %s\n", door);
				continue;
			}
			bool cred = false;
			struct jv v;
			if (jv_get(c, "credential", &v)) jv_bool(v, &cred);
			bool ho = jv_get_str(c, "old", o, sizeof o), hn = jv_get_str(c, "new", n, sizeof n);
			sb_puts(sb, "  - ");
			md_text(sb, t, 120);
			if (!cred && name_ok(t) && (!ho || value_ok(o)) && (!hn || value_ok(n)))
				sb_printf(sb, ": %s -> %s", ho ? o : "(absent)", hn ? n : "(absent)");
			else sb_puts(sb, ": (values left out)");
			if (co[0]) sb_printf(sb, " (%s)", co);
			sb_putc(sb, '\n');
		}
}

static void part_experiments(strbuf *sb, u32 last)
{
	char boot[48];
	ag_boot_id(boot, sizeof boot);
	boot[8] = 0;
	strbuf lines;
	sb_init(&lines, g_hist, sizeof g_hist);
	long n = io_read_file(ag_p(AG_HISTORY1), g_big2, sizeof g_big2);
	if (n > 0) sb_putn(&lines, g_big2, (u32)n);
	n = io_read_file(ag_p(AG_HISTORY), g_big2, sizeof g_big2);
	if (n > 0) sb_putn(&lines, g_big2, (u32)n);
	static char *starts[1024];
	u32 k = 0;
	for (char *p = g_hist; p < g_hist + lines.len && k < ARRAY_LEN(starts);) {
		char *nl = memchr(p, '\n', (size_t)(g_hist + lines.len - p));
		if (!nl) break;
		*nl = 0;
		starts[k++] = p;
		p = nl + 1;
	}
	/* this boot's entries (all), then up to `last` earlier ones — oldest first, each once */
	u32 nid = 0, shown = 0, earlier = 0;
	static bool pick[1024];
	memset(pick, 0, sizeof pick);
	for (u32 i = k; i-- > 0;) {
		struct jv d = jv_at(starts[i], starts[i] + strlen(starts[i]));
		char b[24] = "", id[24] = "";
		if (!d.n) continue;
		jv_get_str(d, "boot", b, sizeof b);
		jv_get_str(d, "id", id, sizeof id);
		bool this_boot = boot[0] && !strcmp(b, boot);
		if (!this_boot && earlier >= last) continue;
		if (id[0] && hist_has(nid, id)) continue;
		if (!this_boot) earlier++;
		if (id[0] && nid < ARRAY_LEN(g_ids)) strlcpy(g_ids[nid++], id, sizeof g_ids[0]);
		pick[i] = true;
	}
	sb_printf(sb, "\n### Agent experiments (this boot, and the last %u before it)\n", last);
	for (u32 i = 0; i < k; i++) {
		if (!pick[i]) continue;
		entry_line(sb, jv_at(starts[i], starts[i] + strlen(starts[i])));
		shown++;
	}
	static struct ag_fbuf ob;
	struct jv o = jv_file_grow(ag_p(AG_OPEN), &ob);
	char oid[24] = "", state[24] = "";
	if (o.n && jv_get_str(o, "id", oid, sizeof oid)) {
		jv_get_str(o, "state", state, sizeof state);
		sb_printf(sb, "- %s experiment OPEN (%s)\n", oid, state);
		struct jv ch, c;
		struct jit it;
		if (jv_get(o, "changes", &ch) && jit_start(ch, &it))
			while (jit_next(&it, NULL, &c)) {
				char t[200] = "";
				jv_get_str(c, "target", t, sizeof t);
				sb_puts(sb, "  - ");
				md_text(sb, t, 120);
				sb_putc(sb, '\n');
			}
		wrong("experiment %s is still open (%s)", oid, state);
		shown++;
	}
	if (!shown) sb_puts(sb, "- none recorded\n");
}

static char g_ghout[96 * 1024];

/* gh_issue VERB [--dry-run | --detach] [--input FILE]: its one JSON answer in *d, its exit status in *st; false = no answer (*why says so) */
static bool gh_call(const char *verb, const char *flag, const char *input, u32 n, int timeout_ms, struct jv *d, int *st, const char **why)
{
	char tmpl[300] = "";
	if (input) {
		snprintf(tmpl, sizeof tmpl, "%s/tmp/omng_issue.XXXXXX", ag_root());
		int fd = mkostemp(tmpl, O_CLOEXEC);
		if (fd < 0) { *why = "cannot write the input"; return false; }
		long w = io_write_all(fd, input, n);
		close(fd);
		if (w != (long)n) { unlink(tmpl); *why = "cannot write the input"; return false; }
	}
	char env_root[400];
	snprintf(env_root, sizeof env_root, "OMNG_GH_ROOT=%s", ag_root());
	const char *envp[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", env_root, NULL };
	const char *av[6];
	u32 k = 0;
	av[k++] = ag_p(OMNG_BIN_GH_ISSUE);
	av[k++] = verb;
	if (flag) av[k++] = flag;                          /* --dry-run (the draft) or --detach (a post through the HTTP door) */
	if (input) { av[k++] = "--input"; av[k++] = tmpl; }
	av[k] = NULL;
	bool trunc = false;
	*st = 0;
	long got = proc_capture_ex(av, ag_root()[0] ? envp : NULL, PROC_NULL, g_ghout, sizeof g_ghout, timeout_ms, st, &trunc);
	if (input) unlink(tmpl);
	*d = got > 0 && !trunc ? jv_at(g_ghout, g_ghout + got) : (struct jv){ NULL, 0 };
	if (!d->n) { *why = got < 0 ? "gh_issue gave no answer (not installed, or stopped)" : "gh_issue gave no answer"; return false; }
	return true;
}

/* gh_issue's refusal passed on: its code and words; its usage rc stays a usage rc */
static int gh_refused(struct jv d, int st, bool json)
{
	char code[32] = "", err[400] = "";
	jv_get_str(d, "code", code, sizeof code);
	jv_get_str(d, "error", err, sizeof err);
	int rc = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
	return ag_fail(rc == 2 ? AG_USAGE : AG_REFUSED, json, code[0] ? code : "failed", "%s", err[0] ? err : "gh_issue failed");
}

static void put_member(strbuf *o, struct jv d, const char *key)
{
	struct jv v;
	sb_printf(o, ",\"%s\":", key);
	if (jv_get(d, key, &v)) jv_put(o, v); else sb_puts(o, "null");
}

static u64 g_issue_t0;
static const char JOB_HOW[] = "omng agent get file:" OMNG_GH_JOB " (its result member: the issue's address once it is posted)";

static int door_submit(const char *in, u32 n, bool json, struct jv *d, int *st)
{
	const char *why = NULL;
	if (!gh_call("submit", "--detach", in, n, 30000, d, st, &why)) return ag_fail(AG_REFUSED, json, "failed", "%s", why);
	if (!(WIFEXITED(*st) && WEXITSTATUS(*st) == 0)) return gh_refused(*d, *st, json);   /* checked before it starts: nothing sent */
	u64 budget = ag_door_wait_ms(), spent = mono_ms() - g_issue_t0;
	u64 end = mono_ms() + (spent + 1000u < budget ? budget - spent : 1000u);
	for (;;) {
		struct jv sd, v, res;
		int sst = 0;
		bool running = true;
		mono_sleep_ms(250);
		if (gh_call("status", NULL, NULL, 0, 5000, &sd, &sst, &why) && jv_get(sd, "job.running", &v) && jv_bool(v, &running) &&
		    !running && jv_get(sd, "job.result", &res) && jv_is(res, '{')) {
			bool ok = false;
			*d = res;
			*st = jv_get(res, "ok", &v) && jv_bool(v, &ok) && ok ? 0 : 6 << 8;   /* gh_issue's exit 6: refused / failed */
			return -1;
		}
		if (mono_ms() >= end)
			return ag_fail(AG_RUNNING, json, "running", "the post is still being sent and goes on to its end by itself: do not "
				       "repeat it. Its result: %s", JOB_HOW);
	}
}

/* ------------------------------------------------------------------------------------------- the verb */
int ag_issue(int argc, char **argv)
{
	g_issue_t0 = mono_ms();
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	bool json = a.json;
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "issue: unknown argument %s", a.pos[0]);
	const char *sym = ag_str(&a, "--symptom"), *kind = ag_str(&a, "--kind");
	if (!kind) kind = "bug";
	if (strcmp(kind, "bug") && strcmp(kind, "feature"))
		return ag_fail(AG_USAGE, json, "usage", "issue: --kind takes bug or feature, not %s", kind);
	bool bug = !strcmp(kind, "bug"), submit = ag_flag(&a, "--submit");
	if (!sym || !sym[0])
		return ag_fail(AG_USAGE, json, "usage", "issue: --symptom TEXT is needed (the owner's own words: what goes wrong, or the "
			       "feature wanted)");
	u32 last = ag_u32(&a, "--last", 10), wait = ag_u32(&a, "--wait", 12);
	struct jv d;
	int st = 0;
	const char *why = NULL;

	/* the one-way door first: nothing is composed or started without the owner's go */
	if (submit && !ag_flag(&a, "--accept-one-way=github")) {
		char text[600] = "";
		if (!gh_call("consent", NULL, NULL, 0, 15000, &d, &st, &why) || !jv_get_str(d, "text", text, sizeof text) || !text[0])
			return ag_fail(AG_REFUSED, json, "failed", "the owner's sentence could not be read: %s", why ? why : "no text");
		return ag_fail(AG_NEED_ACK, json, "needs-ack", "Ask the owner first. Tell them: %s. Only if they agree, pass "
			       "--accept-one-way=github.", text);
	}
	g_nwrong = 0;

	static char sec[48 * 1024];
	strbuf sb;
	sb_init(&sb, sec, sizeof sec);
	char model[96] = "", board[96] = "";
	if (io_read_file(ag_p("/tmp/sysinfo/model"), model, sizeof model) > 0) model[strcspn(model, "\n")] = 0;
	if (io_read_file(ag_p("/tmp/sysinfo/board_name"), board, sizeof board) > 0) board[strcspn(board, "\n")] = 0;
	sb_puts(&sb, "### Module\n");
	part_module(&sb, model, board);

	static struct ag_fbuf mb, ob2;
	struct jv mon = jv_file_grow(ag_p(AG_D_MONITOR), &mb);
	s64 ploam = doc_writer_alive(mon) ? jv_get_s64(mon, "monitor.ploam.state", -1) : -1;
	struct jv om = jv_file_grow(ag_p(AG_D_OMCID), &ob2);
	s64 opid = ag_pid_of("omcid");
	bool om_cur = om.n && opid > 0 && jv_get_s64(om, "pid", 0) == opid;
	sb_printf(&sb, "- line: PLOAM state %s", ostate(ploam));
	if (om_cur) {
		s64 rs = jv_get_s64(om, "omcid.mib_state.resets.olt", -1), rr = jv_get_s64(om, "omcid.reregistrations.count", -1);
		if (rs >= 0) sb_printf(&sb, "; OLT MIB resets since omcid started: %lld", (long long)rs);
		if (rr >= 0) sb_printf(&sb, "; re-registrations: %lld", (long long)rr);
	} else sb_puts(&sb, opid > 0 ? "; omcid runs (no current document)" : "; omcid is NOT running");
	sb_putc(&sb, '\n');
	if (ploam >= 0 && ploam != 5) wrong("the line is in %s, not O5 (registered)", ostate(ploam));
	if (opid <= 0) wrong("omcid is not running");
	if (bug && om_cur && jv_get_s64(om, "omcid.mib_state.resets.olt", 0) >= 3)
		wrong("the OLT reset the MIB %lld times since omcid started", (long long)jv_get_s64(om, "omcid.mib_state.resets.olt", 0));
	/* the OLT as omcid read it (personal in the documents' classes; named by the user's decision for an issue) */
	char ov[64] = "", oe[96] = "", over[96] = "";
	if (om.n) {
		jv_get_str(om, "omcid.olt.vendor_id", ov, sizeof ov);
		jv_get_str(om, "omcid.olt.equipment_id", oe, sizeof oe);
		jv_get_str(om, "omcid.olt.version", over, sizeof over);
	}
	sb_puts(&sb, "- OLT: ");
	if (ov[0] || oe[0] || over[0]) {
		sb_puts(&sb, "vendor ");
		md_text(&sb, ov[0] ? ov : "?", 40);
		sb_puts(&sb, ", equipment ");
		md_text(&sb, oe[0] ? oe : "?", 60);
		sb_puts(&sb, ", version ");
		md_text(&sb, over[0] ? over : "?", 60);
		sb_putc(&sb, '\n');
	} else sb_puts(&sb, "not read yet (omcid learns it from the OLT)\n");

	if (bug) {
		part_assistant(&sb);
		part_services(&sb);
	}
	part_experiments(&sb, last);
	if (bug) {
		sb_puts(&sb, "\n### Still wrong (as the module sees it)\n");
		if (!g_nwrong) sb_puts(&sb, "- nothing the module can see: the problem is in the owner's words\n");
		for (u32 i = 0; i < g_nwrong; i++) sb_printf(&sb, "- %s\n", g_wrong[i].line);
	}
	if (sb.overflow) return ag_fail(AG_REFUSED, json, "internal", "the agent's section did not fit in its buffer");

	static char in[128 * 1024];
	strbuf ib;
	sb_init(&ib, in, sizeof in);
	sb_puts(&ib, "{\"kind\":");
	omng_json_str(&ib, bug ? "bug" : "suggestion");
	sb_puts(&ib, ",\"comment\":");
	omng_json_str(&ib, sym);
	sb_puts(&ib, ",\"details\":{");
	static const char *const key[] = { "country", "isp", "ont", "olt_maker" };
	const char *val[] = { ag_str(&a, "--country"), ag_str(&a, "--isp"), ag_str(&a, "--ont"), ag_str(&a, "--olt-maker") };
	for (u32 i = 0; i < ARRAY_LEN(key); i++) {
		sb_printf(&ib, "%s\"%s\":", i ? "," : "", key[i]);
		if (val[i] && val[i][0]) omng_json_str(&ib, val[i]); else sb_puts(&ib, "null");
	}
	sb_printf(&ib, "},\"consent\":%s,\"report\":%s,\"wait_s\":%u,\"extra\":{\"name\":\"agent_draft.md\",\"text\":",
		  submit ? "true" : "false", bug ? "true" : "false", wait);
	omng_json_strn(&ib, sb.buf, sb.len);
	sb_puts(&ib, "}}\n");
	if (ib.overflow) return ag_fail(AG_REFUSED, json, "internal", "the submission did not fit in its buffer");

	if (submit && ag_door()) {
		int dr = door_submit(ib.buf, ib.len, json, &d, &st);
		if (dr >= 0) return dr;                        /* refused, or still running: answered */
	} else if (!gh_call("submit", submit ? NULL : "--dry-run", ib.buf, ib.len, submit ? 450000 : 130000, &d, &st, &why)) {
		return ag_fail(AG_REFUSED, json, "failed", "%s", why);
	}
	if (!(WIFEXITED(st) && WEXITSTATUS(st) == 0)) return gh_refused(d, st, json);

	static char ob[160 * 1024];
	strbuf o;
	sb_init(&o, ob, sizeof ob);
	char code[32] = "";
	jv_get_str(d, "code", code, sizeof code);
	if (submit) {
		char url[200] = "", gist[200] = "";
		jv_get_str(d, "issue.url", url, sizeof url);
		jv_get_str(d, "gist.url", gist, sizeof gist);
		if (json) {
			ag_json_head(&o, true, code[0] ? code : "posted");
			put_member(&o, d, "issue");
			put_member(&o, d, "gist");
			put_member(&o, d, "report");
			sb_puts(&o, "}\n");
		} else {
			sb_printf(&o, "%s: %s\n", !strcmp(code, "already-posted") ? "Already posted" : "Posted", url[0] ? url : "(no address)");
			if (gist[0]) sb_printf(&o, "Gist (secret, readable by anyone with its link): %s\n", gist);
		}
		return ag_out(&o);
	}
	/* the draft: gh_issue's dry run (what a post sends + the by-hand route) and the section */
	if (json) {
		ag_json_head(&o, true, "issue");
		sb_puts(&o, ",\"kind\":");
		omng_json_str(&o, kind);
		put_member(&o, d, "repo");
		put_member(&o, d, "title");
		put_member(&o, d, "labels");
		put_member(&o, d, "body");
		put_member(&o, d, "gist");
		put_member(&o, d, "report");
		put_member(&o, d, "report_note");
		put_member(&o, d, "fallback");
		sb_puts(&o, ",\"section\":");
		omng_json_strn(&o, sb.buf, sb.len);
		sb_puts(&o, "}\n");
	} else {
		char title[256] = "", lab[32] = "", body[16 * 1024] = "", rpath[200] = "", sha[80] = "", note[300] = "", url[7000] = "";
		jv_get_str(d, "title", title, sizeof title);
		jv_get_str(d, "labels.0", lab, sizeof lab);
		jv_get_str(d, "body", body, sizeof body);
		jv_get_str(d, "report.path", rpath, sizeof rpath);
		jv_get_str(d, "report.sha256", sha, sizeof sha);
		jv_get_str(d, "report_note", note, sizeof note);
		jv_get_str(d, "fallback.new_issue_url", url, sizeof url);
		sb_printf(&o, "Title: %s\nLabels: %s\n\n%s\n---\nThe gist's agent_draft.md (secret, readable by anyone with its link):\n\n",
			  title, lab, body);
		sb_putn(&o, sb.buf, sb.len);
		sb_puts(&o, "\n---\n");
		if (rpath[0]) sb_printf(&o, "Report: %s (no personal data; SHA-256 %s)\n", rpath, sha);
		else sb_printf(&o, "Report: none (%s)\n", note[0] ? note : "left out");
		sb_puts(&o, "Post it: the same command with --submit --accept-one-way=github, after the owner agrees.\n");
		/* "attach the report" only when gh_issue kept one (judged by its bytes): never an invitation to attach a left-out one */
		if (url[0]) sb_printf(&o, "By hand (no internet): open %s%s.\n", url, rpath[0] ? " and attach the report" : "");
		/* the part the address could not hold: pasted where the issue says */
		static char paste[8400];
		if (url[0] && jv_get_str(d, "fallback.paste", paste, sizeof paste) && paste[0])
			sb_printf(&o, "Paste this where the issue says:\n%s\n", paste);
	}
	return ag_out(&o);
}
