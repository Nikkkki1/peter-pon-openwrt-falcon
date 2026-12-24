/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "ag_verbs.h"
#include "io/io.h"
#include "mono/mono.h"
#include "parse/parse.h"
#include "slog/slog.h"
#include "arena/arena.h"
#include "ucf/ucf.h"
#include "../common/omng_status.h"
#include "../common/omng_unitsnap.h"
#include "../common/omng_fwzone.h"
#include "../common/gpon_keys.h"   /* gk_flag, THE flag truth rule */
#include "proc/proc.h"
#include "sha256/sha256.h"
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/timex.h>

/* ------------------------------------------------------------------------------------------------- shared helpers */
const char *ag_root(void)
{
	static const char *r;
	if (!r) {
		r = getenv("OMNG_AGENT_ROOT");
		if (!r) r = "";
	}
	return r;
}

const char *ag_p(const char *rel)
{
	static char ring[8][320];
	static u32 k;
	char *o = ring[k++ & 7u];
	snprintf(o, sizeof ring[0], "%s%s", ag_root(), rel);
	return o;
}

static char g_conf_buf[8192];
static u8 g_conf_arena[16384] __attribute__((aligned(8)));
static ucf_pkg g_conf;
static int g_conf_rc = 1;               /* 1 = not loaded yet */

static void conf_load(void)
{
	if (g_conf_rc != 1) return;
	struct arena a;
	char cd[300], sd[300];
	snprintf(cd, sizeof cd, "%s/etc/config", ag_root());
	snprintf(sd, sizeof sd, "%s/tmp/.uci", ag_root());
	struct ucf_dirs d = { cd, sd };
	arena_init(&a, g_conf_arena, sizeof g_conf_arena);
	g_conf_rc = ucf_load(&g_conf, &a, AG_CONF_PKG, &d, g_conf_buf, sizeof g_conf_buf);
}

static bool conf_get(const char *opt, char *out, u32 cap)
{
	strbuf sb;
	conf_load();
	if (g_conf_rc) return false;
	sb_init(&sb, out, cap);
	return ucf_get_joined(&g_conf, "main", opt, &sb) == 0 && sb_ok(&sb);
}

bool ag_enabled(void)
{
	char v[16];
	return gk_flag("omci_agent.main.enabled", conf_get("enabled", v, sizeof v) ? v : NULL);
}

bool ag_monitor_enabled(void)
{
	char v[16];
	return gk_flag("omci_agent.main.monitor", conf_get("monitor", v, sizeof v) ? v : NULL);
}

void ag_conf_reload(void)
{
	g_conf_rc = 1;
}

u32 ag_conf_u32(const char *opt, u32 def)
{
	char v[24];
	u32 x;
	return conf_get(opt, v, sizeof v) && parse_u32_full(v, 10, &x) == 0 ? x : def;
}

u64 ag_uptime_ms(void)
{
	char b[64];
	if (ag_root()[0] && io_read_file(ag_p("/proc/uptime"), b, sizeof b) > 0) {
		u64 s = 0, f = 0;
		u32 fd = 0;
		const char *p = b;
		while (*p >= '0' && *p <= '9') s = s * 10u + (u64)(*p++ - '0');
		if (*p == '.') for (p++; *p >= '0' && *p <= '9' && fd < 3; p++, fd++) f = f * 10u + (u64)(*p - '0');
		while (fd < 3) { f *= 10u; fd++; }
		return s * 1000u + f;
	}
	return mono_ms();
}

void ag_boot_id(char *out, u32 cap)
{
	char b[64];
	out[0] = 0;
	if (io_read_file(ag_p("/proc/sys/kernel/random/boot_id"), b, sizeof b) > 0) {
		b[strcspn(b, "\n")] = 0;
		strlcpy(out, b, cap);
	}
}

bool ag_pid_alive(s64 pid)
{
	char p[64];
	struct stat st;
	if (pid <= 0 || pid > 0x7fffffff) return false;
	snprintf(p, sizeof p, "/proc/%lld", (long long)pid);
	return stat(ag_p(p), &st) == 0;
}

s64 ag_pid_of(const char *comm)
{
	DIR *d = opendir(ag_p("/proc"));
	struct dirent *e;
	s64 found = 0;
	if (!d) return 0;
	while ((e = readdir(d)) && !found) {
		u32 pid;
		char p[64], c[32];
		if (parse_u32_full(e->d_name, 10, &pid)) continue;
		snprintf(p, sizeof p, "/proc/%u/comm", pid);
		if (io_read_file(ag_p(p), c, sizeof c) <= 0) continue;
		c[strcspn(c, "\n")] = 0;
		if (str_eq(c, comm)) found = pid;
	}
	closedir(d);
	return found;
}

void ag_beat(void)
{
	int fd = open(ag_p(AG_BEAT), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0) {
		(void)mkdir(ag_p(AG_RUN_DIR), 0755);
		fd = open(ag_p(AG_BEAT), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	}
	if (fd >= 0) close(fd);
}

long ag_env_read(char *buf, u32 cap)
{
	char bin[320];
	snprintf(bin, sizeof bin, "%s/usr/sbin/fw_printenv", ag_root());
	const char *av[2] = { bin, NULL };
	int st = 0;
	bool trunc = false;
	long n = proc_capture_ex(av, NULL, PROC_NULL, buf, cap, 15000, &st, &trunc);
	if (n < 0) return n;
	if (st != 0 || trunc) return -EIO;
	for (const char *l = buf; *l; ) {
		const char *nl = strchr(l, '\n'), *eq = strchr(l, '=');
		if (eq && eq > l && (!nl || eq < nl)) return n;
		if (!nl) break;
		l = nl + 1;
	}
	return -ENODATA;
}

/* NAME's value in an env text of ag_env_read (cut at its line end in place): NULL = absent */
char *ag_env_value(char *env, const char *name)
{
	size_t nl = strlen(name);
	for (char *l = env; *l; ) {
		char *e = strchr(l, '\n');
		if (!strncmp(l, name, nl) && l[nl] == '=') {
			if (e) *e = 0;
			return l + nl + 1;
		}
		if (!e) break;
		l = e + 1;
	}
	return NULL;
}

int ag_out(strbuf *sb)
{
	if (!sb_ok(sb)) {
		io_write_str(2, "omng agent: the answer did not fit in its buffer\n");
		return AG_REFUSED;
	}
	long w = io_write_all(1, sb->buf, sb->len);          /* (lib/io: -errno on a failure) */
	if (w != (long)sb->len) {
		dprintf(2, "omng agent: cannot write the answer: %s\n", w < 0 ? strerror((int)-w) : "short write");
		return AG_REFUSED;
	}
	return 0;
}

void ag_json_head(strbuf *sb, bool ok, const char *code)
{
	sb_printf(sb, "{\"ok\":%s,\"code\":", ok ? "true" : "false");
	omng_json_str(sb, code);
}

static s64 wall_offset_ms(void)
{
	/* ONE offset per call of the program: every wall time of a reply (its clock's, each event's) is on the same mapping */
	static s64 off;
	static bool have;
	struct timespec ts;
	if (!have) {
		if (clock_gettime(CLOCK_REALTIME, &ts)) return INT64_MIN;
		off = (s64)ts.tv_sec * 1000 + ts.tv_nsec / 1000000 - (s64)ag_uptime_ms();
		have = true;
	}
	return off;
}

bool ag_wall(u64 t_ms, char *out, u32 cap)
{
	s64 off = wall_offset_ms();
	out[0] = 0;
	if (off == INT64_MIN) return false;
	s64 w = off + (s64)t_ms;
	time_t s = (time_t)(w / 1000);
	struct tm tm;
	if (w < 0 || !gmtime_r(&s, &tm)) return false;
	snprintf(out, cap, "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min,
		 tm.tm_sec, (int)(w % 1000));
	return true;
}

void ag_put_wall(strbuf *sb, u64 t_ms)
{
	char w[40];
	sb_puts(sb, ",\"wall\":");
	if (ag_wall(t_ms, w, sizeof w)) omng_json_str(sb, w); else sb_puts(sb, "null");
}

void ag_json_clock(strbuf *sb)
{
	u64 up = ag_uptime_ms();
	struct timex tx;
	memset(&tx, 0, sizeof tx);
	int st = adjtimex(&tx);
	char tz[64] = "";
	long n = io_read_file(ag_p("/tmp/TZ"), tz, sizeof tz);
	if (n > 0) tz[strcspn(tz, "\n")] = 0; else tz[0] = 0;
	sb_printf(sb, ",\"clock\":{\"mono_ms\":%llu", (unsigned long long)up);
	ag_put_wall(sb, up);
	sb_printf(sb, ",\"synced\":%s,\"tz\":", st < 0 ? "null" : st != TIME_ERROR && !(tx.status & STA_UNSYNC) ? "true" : "false");
	if (tz[0]) omng_json_str(sb, tz); else sb_puts(sb, "null");
	sb_putc(sb, '}');
}

int ag_fail(int rc, bool json, const char *code, const char *fmt, ...)
{
	char msg[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(msg, sizeof msg, fmt, ap);
	va_end(ap);
	dprintf(2, "omng agent: %s\n", msg);
	if (json) {
		static char b[1024];
		strbuf sb;
		sb_init(&sb, b, sizeof b);
		ag_json_head(&sb, false, code);
		sb_puts(&sb, ",\"error\":");
		omng_json_str(&sb, msg);
		sb_printf(&sb, ",\"rc\":%d}\n", rc);
		(void)ag_out(&sb);
	}
	return rc;
}

static const char *const READ_CLEARS_PROC[][2] = {
	{ "gtc", "reading it clears the GTC alarm latches (its dump reads the clear-on-read registers)" },
	{ "gtc_clear", "reading it clears the GTC alarm latches" },
	{ "merge", "reading it takes entries out of the merger's receive queues" },
};
static const char *const READ_CLEARS_VERB[][2] = {
	{ "gtcag", "reading it clears the GTC alarm latches that omcid reports to the operator" },
};
static const struct { u32 lo, hi; const char *why; } READ_CLEARS_REG[] = {
	{ 0xBDC00078, 0xBDC0007C, "a clear-on-read GTC alarm latch" },
	{ 0xBDC0010C, 0xBDC00110, "a clear-on-read GTC alarm latch" },
	{ 0xBDC00110, 0xBDC00114, "a clear-on-read GTC alarm latch" },
	{ 0xBDC00068, 0xBDC0006C, "a read takes a PLOAM message out of the receive queue" },
	{ 0xBDC002F0, 0xBDC002F4, "a read advances the bandwidth-map trace" },
	{ 0xBD808820, 0xBD808824, "a read clears the line-code error counter" },
	{ 0xBD540000, 0xBD560000, "a read allocates a packet-engine segment" },
	{ 0xBD560000, 0xBD580000, "a read allocates a packet-engine segment" },
	{ 0xBD5A0000, 0xBD5C0000, "a read decrements a packet-engine counter" },
	{ 0xBD600224, 0xBD60022C, "a read takes an entry out of a receive queue" },
	{ 0xBD600324, 0xBD60032C, "a read takes an entry out of a receive queue" },
	{ 0xBD600424, 0xBD60042C, "a read takes an entry out of a receive queue" },
	{ 0xBD6006A4, 0xBD6006AC, "a read takes an entry out of a receive queue" },
	{ 0xBD6006E4, 0xBD6006EC, "a read takes an entry out of a receive queue" },
	{ 0xBD441024, 0xBD44102C, "a read takes a frame out of the CPU egress queue" },
	{ 0xBD461024, 0xBD46102C, "a read takes a frame out of the CPU ingress queue" },
	{ 0xBD461124, 0xBD46112C, "a read takes a frame out of the CPU ingress queue" },
};

bool ag_read_clears_proc(const char *name, const char **why)
{
	for (u32 i = 0; i < ARRAY_LEN(READ_CLEARS_PROC); i++)
		if (str_eq(name, READ_CLEARS_PROC[i][0])) { *why = READ_CLEARS_PROC[i][1]; return true; }
	return false;
}

bool ag_read_clears_verb(const char *verb, const char *const *args, u32 nargs, const char **why)
{
	for (u32 i = 0; i < ARRAY_LEN(READ_CLEARS_VERB); i++)
		if (str_eq(verb, READ_CLEARS_VERB[i][0])) { *why = READ_CLEARS_VERB[i][1]; return true; }
	/* a register read (onurg WIDTH ADDR [COUNT]): every address the read touches */
	if (str_eq(verb, "onurg") && nargs >= 2) {
		u32 a, cnt = 1;
		if (parse_u32_full(args[1], 0, &a)) return false;
		if (nargs >= 3 && parse_u32_full(args[2], 0, &cnt)) cnt = 1;
		if (cnt > 4096) cnt = 4096;
		for (u32 k = 0; k < cnt; k++) {
			u32 x = a + 4u * k;
			for (u32 i = 0; i < ARRAY_LEN(READ_CLEARS_REG); i++)
				if (x >= READ_CLEARS_REG[i].lo && x < READ_CLEARS_REG[i].hi) { *why = READ_CLEARS_REG[i].why; return true; }
		}
	}
	return false;
}

/* --------------------------------------------------------------------------------------------------------- the verbs */
/* VERBS (ag_verbs.h, generated): every verb, its usage words, and each C verb's options */
static void usage_text(int fd)
{
	dprintf(fd, "usage: omng agent <verb> [options]   (the agent API: every write is a trial that undoes itself)\n");
	for (u32 i = 0; i < ARRAY_LEN(VERBS); i++)
		if (!VERBS[i].sys) dprintf(fd, "  %-8s %s\n", VERBS[i].name, VERBS[i].args);
	dprintf(fd, "targets, exit codes, everything else: omng agent help (an index of topics)\n"
		    "exit: 0 done · 2 usage · 3 needs an acknowledgement · 4 busy · 5 switched off · 6 refused or failed · "
		    "7 nothing to act on\n");
}

static const struct ag_verb *verb_find(const char *name)
{
	for (u32 i = 0; i < ARRAY_LEN(VERBS); i++)
		if (str_eq(name, VERBS[i].name)) return &VERBS[i];
	return NULL;
}

static bool any_json(int argc, char **argv)
{
	for (int i = 1; i < argc; i++)
		if (str_eq(argv[i], "--json")) return true;
	return false;
}

int ag_parse(int argc, char **argv, struct ag_args *a)
{
	memset(a, 0, sizeof *a);
	a->v = verb_find(argv[0]);
	a->json = any_json(argc, argv);
	if (!a->v) return ag_fail(AG_USAGE, a->json, "usage", "unknown verb '%s'", argv[0]);
	for (int i = 1; i < argc; i++) {
		const char *w = argv[i];
		if (str_eq(w, "--json")) continue;
		if (w[0] != '-' || !w[1]) {
			if (a->npos == ARRAY_LEN(a->pos)) return ag_fail(AG_USAGE, a->json, "usage", "%s: too many arguments", a->v->name);
			a->pos[a->npos++] = w;
			continue;
		}
		u32 k;
		for (k = 0; k < a->v->nopts && !str_eq(w, a->v->opts[k].name); k++) {}
		if (k == a->v->nopts) return ag_fail(AG_USAGE, a->json, "usage", "%s: unknown option %s", a->v->name, w);
		const struct ag_opt *o = &a->v->opts[k];
		a->set[k] = true;
		if (o->kind == AGO_FLAG) continue;
		if (i + 1 >= argc) return ag_fail(AG_USAGE, a->json, "usage", "%s needs a value", w);
		const char *v = argv[++i];
		if (o->kind == AGO_U32) {
			u32 x;
			if (parse_u32_full(v, 10, &x) || x < o->lo || (o->hi && x > o->hi)) {
				if (o->hi) return ag_fail(AG_USAGE, a->json, "usage", "%s takes %u-%u, not %s", w, o->lo, o->hi, v);
				return ag_fail(AG_USAGE, a->json, "usage", "%s takes %u or more, not %s", w, o->lo, v);
			}
			a->num[k] = x;
		}
		a->val[k] = v;
	}
	return 0;
}

static int opt_index(const struct ag_args *a, const char *name)
{
	for (u32 k = 0; k < a->v->nopts; k++)
		if (str_eq(a->v->opts[k].name, name)) return (int)k;
	return -1;
}

bool ag_flag(const struct ag_args *a, const char *name)
{
	int k = opt_index(a, name);
	return k >= 0 && a->set[k];
}

u32 ag_u32(const struct ag_args *a, const char *name, u32 def)
{
	int k = opt_index(a, name);
	return k >= 0 && a->set[k] ? a->num[k] : def;
}

const char *ag_str(const struct ag_args *a, const char *name)
{
	int k = opt_index(a, name);
	return k >= 0 && a->set[k] ? a->val[k] : NULL;
}

static bool has_flag(int argc, char **argv, const char *f)
{
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--")) return false;
		if (str_eq(argv[i], f)) return true;
	}
	return false;
}

static bool http_installed(void)
{
	struct stat st;
	return stat(ag_p(AG_RPCD_PLUGIN), &st) == 0;
}

/* ------------------------------------------------------------------------------------------------------------- help */
static char g_big[96 * 1024];

struct topic { const char *name; u32 nlen; const char *start; u32 len; const char *scope; u32 slen; };

static u32 topics(const char *g, u32 n, struct topic *t, u32 cap)
{
	u32 k = 0;
	for (const char *p = g, *end = g + n; p < end;) {
		const char *nl = memchr(p, '\n', (size_t)(end - p)), *le = nl ? nl : end;
		const char *rb = p[0] == '[' ? memchr(p, ']', (size_t)(le - p)) : NULL;
		if (rb && rb > p + 1 && k < cap) {
			if (k) t[k - 1].len = (u32)(p - t[k - 1].start);
			t[k] = (struct topic){ p + 1, (u32)(rb - p - 1), p, (u32)(end - p), rb + 2 <= le ? rb + 2 : le, 0 };
			t[k].slen = (u32)(le - t[k].scope);
			k++;
		}
		p = nl ? nl + 1 : end;
	}
	return k;
}

/* a help buffer of at least want bytes (grown, never shrunk; the applet exits after one verb) — false when out of memory */
static bool help_buf(struct ag_fbuf *b, u32 want)
{
	if (b->cap >= want) return true;
	char *np = realloc(b->p, want);
	if (!np) return false;
	b->p = np;
	b->cap = want;
	return true;
}

static int cmd_help(int argc, char **argv)
{
	struct ag_args a;
	int r = ag_parse(argc, argv, &a);
	if (r) return r;
	bool json = a.json, all = ag_flag(&a, "--all");
	static struct ag_fbuf refb, txb, obb;
	long n = ag_read_grow(ag_p(AG_GUIDE), &refb);
	if (n <= 0)
		return ag_fail(AG_USAGE, json, "not-installed", "the reference %s cannot be read (%s)", AG_GUIDE,
			       n < 0 ? strerror((int)-n) : "empty");
	const char *ref = refb.p;
	static struct topic t[128];
	u32 nt = topics(ref, (u32)n, t, ARRAY_LEN(t));
	strbuf tx;
	/* the answer is the index, the whole reference or the topics asked: twice the reference holds any of them asked twice */
	if (!help_buf(&txb, 2u * (u32)n + 4096u)) return ag_fail(AG_REFUSED, json, "internal", "out of memory for the reference");
	sb_init(&tx, txb.p, txb.cap);
	if (all && a.npos) return ag_fail(AG_USAGE, json, "usage", "help takes --all or topics, not both");
	if (all) sb_putn(&tx, ref, (u32)n);
	else if (!a.npos) sb_putn(&tx, ref, nt ? (u32)(t[0].start - ref) : (u32)n);      /* the index */
	/* TOPIC[,TOPIC...], as one word or several, in the order asked */
	for (u32 w = 0; w < a.npos; w++) {
		char b[512];
		strlcpy(b, a.pos[w], sizeof b);
		for (char *save = NULL, *nm = strtok_r(b, ",", &save); nm; nm = strtok_r(NULL, ",", &save)) {
			u32 i;
			for (i = 0; i < nt && !(t[i].nlen == strlen(nm) && !memcmp(t[i].name, nm, t[i].nlen)); i++) {}
			if (i == nt) {
				static char list[4096];
				strbuf l;
				sb_init(&l, list, sizeof list);
				for (u32 j = 0; j < nt; j++)
					if (t[j].nlen < 4 || memcmp(t[j].name, "doc.", 4)) { sb_putn(&l, t[j].name, t[j].nlen); sb_putc(&l, ' '); }
				return ag_fail(AG_USAGE, json, "usage", "no topic '%s' (topics: %sdoc.NAME: omng agent help docs)", nm, list);
			}
			sb_putn(&tx, t[i].start, t[i].len);
		}
	}
	if (!sb_ok(&tx)) return ag_fail(AG_REFUSED, json, "internal", "the reference does not fit the answer buffer");
	if (!json) return ag_out(&tx);
	/* the JSON form: the text escaped — a byte that is not plain JSON becomes at most six (\u00XX; a 4-byte UTF-8 sequence's
	 * surrogate pair is 12 for 4 bytes) — plus the head */
	u32 esc = 8192u;
	for (u32 i = 0; i < tx.len; i++) {
		u8 c = (u8)tx.buf[i];
		esc += c >= 0x20 && c < 0x7f && c != '"' && c != '\\' ? 1u : 6u;
	}
	if (!help_buf(&obb, esc)) return ag_fail(AG_REFUSED, json, "internal", "out of memory for the answer");
	strbuf sb;
	sb_init(&sb, obb.p, obb.cap);
	ag_json_head(&sb, true, "help");
	sb_puts(&sb, ",\"version\":");
	omng_json_str(&sb, AG_VERSION);
	sb_printf(&sb, ",\"enabled\":%s,\"http\":%s,\"path\":", ag_enabled() ? "true" : "false", http_installed() ? "true" : "false");
	omng_json_str(&sb, AG_GUIDE);
	sb_puts(&sb, ",\"text\":");
	omng_json_strn(&sb, tx.buf, tx.len);
	sb_puts(&sb, "}\n");
	return ag_out(&sb);
}

/* ---------------------------------------------------------------------------------------------- the journal readers */
static struct ag_fbuf g_open;

static struct jv open_doc(void)
{
	return jv_file_grow(ag_p(AG_OPEN), &g_open);
}

/* attempts within the last 24 h in the assistant's ledger (fixes.uc's rule: a time after now counts too) */
static u32 attempts_24h(void)
{
	static struct ag_fbuf st;
	struct jv d = jv_file_grow(ag_p(AG_ASSIST_STATE), &st), arr, el;
	struct jit it;
	s64 now = (s64)time(NULL);
	u32 n = 0;
	if (!jv_get(d, "attempts", &arr) || !jit_start(arr, &it)) return 0;
	while (jit_next(&it, NULL, &el)) {
		s64 t = jv_get_s64(el, "time_s", -1);
		if (t < 0) continue;
		if (t > now || now - t < 86400) n++;
	}
	return n;
}

static bool timer_running(void)
{
	char b[32];
	u32 pid;
	if (io_read_file(ag_p(AG_RUN_DIR "/agent.timer.pid"), b, sizeof b) <= 0) return false;
	b[strcspn(b, "\n")] = 0;
	return parse_u32_full(b, 10, &pid) == 0 && ag_pid_alive(pid);
}

static u32 count_lines(const char *path, u32 *bytes)
{
	long n = io_read_file(ag_p(path), g_big, sizeof g_big);
	u32 k = 0;
	if (n <= 0) return 0;
	*bytes += (u32)n;
	for (long i = 0; i < n; i++) if (g_big[i] == '\n') k++;
	return k;
}

/* the open experiment's changes as agent.json shows them (agent.uc's view: a credential's value says "(hidden)", the journal holds
 * it in clear) — false when agent.json does not describe THIS open experiment (then only the journal's targets are shown) */
static struct ag_fbuf g_adoc;
static bool open_view(const char *id, struct jv *changes)
{
	struct jv d = jv_file_grow(ag_p(AG_DOC), &g_adoc);
	char did[24];
	return d.n && jv_get_str(d, "agent.open.id", did, sizeof did) && str_eq(did, id) && jv_get(d, "agent.open.changes", changes);
}

/* the open experiment, summarised (null when none); with_changes: + its changes (open_view; null when agent.json does not have
 * them) and who started it */
static void put_open_x(strbuf *sb, bool with_changes)
{
	struct jv d = open_doc(), v;
	char id[24], state[24], boot[48], cur[48];
	if (!d.n || !jv_get_str(d, "id", id, sizeof id)) { sb_puts(sb, "null"); return; }
	jv_get_str(d, "state", state, sizeof state);
	jv_get_str(d, "boot", boot, sizeof boot);
	ag_boot_id(cur, sizeof cur);
	s64 dl = jv_get_s64(d, "deadline_up_ms", -1);
	sb_puts(sb, "{\"id\":");
	omng_json_str(sb, id);
	sb_puts(sb, ",\"state\":");
	omng_json_str(sb, state);
	sb_puts(sb, ",\"revert_in_s\":");
	if (dl >= 0 && str_eq(boot, cur)) {
		s64 left = (dl - (s64)ag_uptime_ms() + 999) / 1000;
		sb_printf(sb, "%lld", (long long)(left < 0 ? 0 : left));
	} else sb_puts(sb, "null");
	char verdict[32] = "pending";
	(void)io_read_file(ag_p(AG_RUN_DIR "/agent.verdict"), verdict, sizeof verdict);
	verdict[strcspn(verdict, "\n ")] = 0;
	if (!verdict[0]) strlcpy(verdict, "pending", sizeof verdict);
	sb_puts(sb, ",\"verdict\":");
	omng_json_str(sb, verdict);
	sb_printf(sb, ",\"changes_n\":%u", jv_get(d, "changes", &v) ? jv_count(v) : 0);
	bool b = false;
	sb_printf(sb, ",\"across_reboot\":%s", jv_get(d, "across_reboot", &v) && jv_bool(v, &b) && b ? "true" : "false");
	b = false;
	sb_printf(sb, ",\"keep_if_held\":%s", jv_get(d, "keep_if_held", &v) && jv_bool(v, &b) && b ? "true" : "false");
	if (with_changes) {
		struct jv ch;
		sb_puts(sb, ",\"by\":");
		if (jv_get(d, "by", &v)) jv_put(sb, v); else sb_puts(sb, "null");
		sb_puts(sb, ",\"changes\":");
		if (open_view(id, &ch)) jv_put(sb, ch); else sb_puts(sb, "null");
	}
	sb_putc(sb, '}');
}

static void put_open(strbuf *sb)
{
	put_open_x(sb, false);
}

static u32 history_load(const char *id, const char **starts, u32 cap);

struct login_view { bool ready; u32 idle_off; s64 off_in_s; };
static void login_view(struct login_view *l, bool en)
{
	l->ready = en && ag_login_ready();
	l->idle_off = ag_conf_u32("idle_off", AG_IDLE_OFF_DEF);
	s64 dl = en && l->idle_off ? ag_idle_deadline_ms() : -1;
	u64 up = ag_uptime_ms();
	l->off_in_s = dl < 0 ? -1 : (dl > (s64)up ? (dl - (s64)up + 999) / 1000 : 0);
}

struct reach { struct omng_fw_reach live, conf; bool is_live, loaded, differs; };
static const struct reach *fw_reach(void)
{
	static struct reach R;
	char cd[300], rd[300];
	snprintf(cd, sizeof cd, "%s/etc/config", ag_root());
	snprintf(rd, sizeof rd, "%s/etc/rc.d", ag_root());
	if (omng_fw_reach_read(cd, rd, &R.conf)) return NULL;
	R.live = R.conf;
	R.is_live = ag_fw_live(&R.live, &R.loaded) == 0;
	R.differs = false;
	for (u32 i = 0; R.is_live && R.conf.fw_read && i < R.conf.n; i++)
		for (u32 k = 0; k < OMNG_FW_NPORTS; k++)
			R.differs |= R.conf.ifs[i].port[k] != R.live.ifs[i].port[k];
	return &R;
}

/* one line: where the ports are reachable from, and from which source */
static void reach_text(const struct reach *R, strbuf *sb)
{
	if (R->is_live && !R->loaded) {
		sb_puts(sb, "reachable from: every interface (no firewall is loaded: the kernel filters no input)");
		return;
	}
	omng_fw_reach_text(R->is_live ? &R->live : &R->conf, sb);
}

/* {"source","firewall","reachable_from","interfaces":[…],"configuration_differs"} — the interfaces as omng_fw_reach_json renders
 * them (ONE renderer of an interface's verdicts) */
static void reach_json(const struct reach *R, strbuf *sb)
{
	static char jb[8192], tb[512];
	strbuf j, t;
	sb_init(&j, jb, sizeof jb);
	sb_init(&t, tb, sizeof tb);
	const struct omng_fw_reach *r = R->is_live ? &R->live : &R->conf;
	omng_fw_reach_json(r, &j);
	reach_text(R, &t);
	const char *ifs = sb_ok(&j) ? strstr(sb_str(&j), ",\"interfaces\":") : NULL;
	sb_puts(sb, "{\"source\":");
	omng_json_str(sb, R->is_live ? "live" : "configuration");
	sb_puts(sb, ",\"firewall\":");
	omng_json_str(sb, R->is_live ? (R->loaded ? "on" : "not-loaded") : !r->fw_read ? "unreadable" : r->fw_enabled ? "on" : "disabled");
	sb_puts(sb, ",\"reachable_from\":");
	omng_json_str(sb, sb_str(&t));
	if (ifs) sb_putn(sb, ifs, (u32)(strlen(ifs) - 1));      /* (its interfaces, without the object's closing brace) */
	else sb_puts(sb, ",\"interfaces\":[]");
	sb_printf(sb, ",\"configuration_differs\":%s}", R->differs ? "true" : "false");
}

static int cmd_status(int argc, char **argv)
{
	struct ag_args a;
	int r = ag_parse(argc, argv, &a);
	if (r) return r;
	bool json = a.json;
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "status: unknown argument %s", a.pos[0]);
	static char ob[40 * 1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	bool en = ag_enabled();
	u32 jb = 0, jn = count_lines(AG_HISTORY, &jb) + count_lines(AG_HISTORY1, &jb);
	struct stat st;
	bool paused = stat(ag_p(AG_OPEN), &st) == 0;
	if (paused) jb += (u32)st.st_size;
	if (json) {
		ag_json_head(&sb, true, "status");
		ag_json_clock(&sb);
		sb_puts(&sb, ",\"version\":");
		omng_json_str(&sb, AG_VERSION);
		sb_printf(&sb, ",\"enabled\":%s,\"http\":%s,\"guide_path\":", en ? "true" : "false", http_installed() ? "true" : "false");
		omng_json_str(&sb, AG_GUIDE);
		struct login_view lv;
		login_view(&lv, en);
		sb_puts(&sb, ",\"login\":{\"user\":");
		omng_json_str(&sb, AG_LOGIN_USER);
		sb_printf(&sb, ",\"ready\":%s,\"idle_off_s\":%u,\"off_in_s\":", lv.ready ? "true" : "false", lv.idle_off);
		if (lv.off_in_s >= 0) sb_printf(&sb, "%lld", (long long)lv.off_in_s); else sb_puts(&sb, "null");
		sb_puts(&sb, "}");
		bool men = ag_monitor_enabled();
		sb_printf(&sb, ",\"monitor\":{\"enabled\":%s,\"user\":\"%s\",\"ready\":%s,\"object\":\"omci.monitor\"}",
			  men ? "true" : "false", AG_MON_USER, men && ag_mon_login_ready() ? "true" : "false");
		const struct reach *fr = fw_reach();
		sb_puts(&sb, ",\"reach\":");
		if (fr) reach_json(fr, &sb); else sb_puts(&sb, "null");
		sb_puts(&sb, ",\"open\":");
		put_open(&sb);
		sb_printf(&sb, ",\"timer\":\"%s\",\"attempts_24h\":%u,\"journal\":{\"bytes\":%u,\"entries\":%u},\"history\":[",
			  timer_running() ? "running" : "stopped", attempts_24h(), jb, jn);
		/* the last 10 entries: the LuCI page's list, also while the API is switched off */
		static const char *starts[1024];
		u32 k = history_load(NULL, starts, ARRAY_LEN(starts));
		for (u32 i = k > 10 ? k - 10 : 0, f = i; i < k; i++) {
			if (i > f) sb_putc(&sb, ',');
			sb_puts(&sb, starts[i]);
		}
		sb_puts(&sb, "]}\n");
		return ag_out(&sb);
	}
	static char op[2048];
	strbuf o;
	sb_init(&o, op, sizeof op);
	put_open(&o);
	sb_printf(&sb, "agent API: %s%s\n", en ? "ON" : "OFF",
		  en ? "" : " (the user switches it on: LuCI -> PON Logger, or uci set omci_agent.main.enabled=1; uci commit omci_agent)");
	sb_printf(&sb, "over HTTP: %s\n", !http_installed() ? "not installed" : en ? "yes (rpcd object omci.agent)"
		  : "off with the API (the rpcd object omci.agent is installed and answers again once the API is on)");
	if (en && http_installed()) {
		struct login_view lv;
		login_view(&lv, en);
		sb_printf(&sb, "HTTP login: %s\n", lv.ready ? "user " AG_LOGIN_USER " (its token is in the copy-paste text on the LuCI "
			  "PON Logger page; it ends when access is switched off)"
			  : "not set up (run /etc/init.d/omci_agent reload: it creates the login once access is on)");
		if (lv.idle_off) {
			sb_printf(&sb, "switches itself off after %u s without an agent call", lv.idle_off);
			if (lv.off_in_s >= 0) sb_printf(&sb, " (in %lld s)", (long long)lv.off_in_s);
			sb_putc(&sb, '\n');
		} else sb_puts(&sb, "never switches itself off (omci_agent.main.idle_off 0)\n");
	}
	{
		const struct reach *fr = fw_reach();
		sb_puts(&sb, "API ");
		if (fr) {
			reach_text(fr, &sb);
			if (!fr->is_live) sb_puts(&sb, " — from the firewall configuration: the live firewall cannot be read");
			else if (fr->differs) sb_puts(&sb, " — the firewall configuration differs: it applies at the firewall's next reload "
						      "(/etc/init.d/firewall reload)");
		} else sb_puts(&sb, "reachable from: unknown (the network configuration cannot be read)");
		sb_putc(&sb, '\n');
	}
	sb_printf(&sb, "monitoring key: %s\n", ag_monitor_enabled() ? (ag_mon_login_ready() ? "on (user " AG_MON_USER ", read only: "
		  "omci.monitor telemetry)" : "on, its login not set up (run /etc/init.d/omci_agent reload)") : "off");
	sb_printf(&sb, "open experiment: %s\n", o.buf);
	sb_printf(&sb, "revert timer: %s\n", timer_running() ? "running" : "stopped");
	sb_printf(&sb, "re-registration attempts in the last 24 h: %u (their limits and outcomes: help safety, omci_assist --json)\n",
		  attempts_24h());
	sb_printf(&sb, "history: %u entries\nreference: omng agent help\n", jn);
	return ag_out(&sb);
}

/* ---------------------------------------------------------------------------------------------------------- history */
/* the history lines, oldest first (history.1.jsonl then history.jsonl), filtered by id: the count; starts[] = NUL-terminated
 * lines of a static buffer */
static char g_hist_all[64 * 1024];
static u32 history_load(const char *id, const char **starts, u32 cap)
{
	strbuf lines;
	sb_init(&lines, g_hist_all, sizeof g_hist_all);
	long n = io_read_file(ag_p(AG_HISTORY1), g_big, sizeof g_big);
	if (n > 0) sb_putn(&lines, g_big, (u32)n);
	n = io_read_file(ag_p(AG_HISTORY), g_big, sizeof g_big);
	if (n > 0) sb_putn(&lines, g_big, (u32)n);
	u32 k = 0;
	char *all = g_hist_all;
	for (char *p = all; p < all + lines.len && k < cap;) {
		char *nl = memchr(p, '\n', (size_t)(all + lines.len - p));
		if (!nl) break;
		*nl = 0;
		struct jv d = jv_at(p, nl);
		char eid[24];
		if (d.n && (!id || (jv_get_str(d, "id", eid, sizeof eid) && str_eq(eid, id)))) starts[k++] = p;
		p = nl + 1;
	}
	return k;
}

static int cmd_history(int argc, char **argv)
{
	struct ag_args a;
	int r = ag_parse(argc, argv, &a);
	if (r) return r;
	bool json = a.json;
	u32 last = ag_u32(&a, "--last", 20);
	const char *id = ag_str(&a, "--id");
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "history: unknown argument %s", a.pos[0]);
	static const char *starts[1024];
	u32 k = history_load(id, starts, ARRAY_LEN(starts));
	u32 from = k > last ? k - last : 0;
	static char ob[64 * 1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	static struct ag_fbuf ob2;
	struct jv od = jv_file_grow(ag_p(AG_OPEN), &ob2);
	char oid[24] = "";
	bool open_shown = od.n && jv_get_str(od, "id", oid, sizeof oid) && (!id || str_eq(oid, id));
	if (json) {
		ag_json_head(&sb, true, "history");
		ag_json_clock(&sb);
		sb_puts(&sb, ",\"entries\":[");
		for (u32 i = from; i < k; i++) {
			if (i > from) sb_putc(&sb, ',');
			sb_puts(&sb, starts[i]);
		}
		sb_puts(&sb, "],\"open\":");
		if (open_shown) put_open_x(&sb, true); else sb_puts(&sb, "null");
		sb_puts(&sb, "}\n");
		return ag_out(&sb);
	}
	if (k == from && !open_shown) sb_puts(&sb, id ? "no experiment with that id is recorded\n" : "no experiments recorded yet\n");
	for (u32 i = from; i < k; i++) {
		struct jv d = jv_at(starts[i], starts[i] + strlen(starts[i]));
		char eid[24], kind[24], outc[32], by[32], byc[32], why[160], verdict[32], note[240];
		jv_get_str(d, "id", eid, sizeof eid);
		jv_get_str(d, "kind", kind, sizeof kind);
		jv_get_str(d, "outcome", outc, sizeof outc);
		if (!jv_get_str(d, "by", by, sizeof by)) by[0] = 0;
		if (!jv_get_str(d, "by_close", byc, sizeof byc)) byc[0] = 0;
		if (!jv_get_str(d, "why", why, sizeof why)) why[0] = 0;
		if (!jv_get_str(d, "verdict", verdict, sizeof verdict)) verdict[0] = 0;
		if (!jv_get_str(d, "note", note, sizeof note)) note[0] = 0;
		const char *closer = byc[0] ? byc : by;
		sb_printf(&sb, "%s %s %s%s%s%s%s", eid, kind, outc, closer[0] ? " by " : "", closer, why[0] ? ": " : "", why);
		bool started_other = byc[0] && by[0] && !str_eq(by, byc), is_exp = str_eq(kind, "experiment");
		if (started_other || (is_exp && verdict[0])) {
			sb_puts(&sb, " (");
			if (started_other) sb_printf(&sb, "started by %s", by);
			if (is_exp && verdict[0]) sb_printf(&sb, "%sverdict %s", started_other ? "; " : "", verdict);
			sb_putc(&sb, ')');
		}
		sb_putc(&sb, '\n');
		if (note[0] && !str_eq(note, why)) sb_printf(&sb, "    note: %s\n", note);
		char act[64], argvt[420];
		s64 rc = jv_get_s64(d, "rc", -1000);
		if (jv_get_str(d, "action", act, sizeof act)) sb_printf(&sb, "    action: %s (exit %lld)\n", act, (long long)rc);
		if (jv_get_str(d, "argv", argvt, sizeof argvt)) sb_printf(&sb, "    command: %s (exit %lld)\n", argvt, (long long)rc);
		struct jv ch, c;
		struct jit it;
		if (jv_get(d, "changes", &ch) && jit_start(ch, &it))
			while (jit_next(&it, NULL, &c)) {
				char t[200], f[200], to[200], door[24], co[32];
				jv_get_str(c, "target", t, sizeof t);
				if (jv_get_str(c, "kind", co, sizeof co) && str_eq(co, "door")) {
					jv_get_str(c, "door", door, sizeof door);
					sb_printf(&sb, "    one-way door: %s\n", door);
					continue;
				}
				if (!jv_get_str(c, "old", f, sizeof f)) strlcpy(f, "(absent)", sizeof f);
				if (!jv_get_str(c, "new", to, sizeof to)) strlcpy(to, "(absent)", sizeof to);
				if (!jv_get_str(c, "outcome", co, sizeof co)) co[0] = 0;
				sb_printf(&sb, "    %s: %s -> %s%s%s%s\n", t, f, to, co[0] ? "  (" : "", co, co[0] ? ")" : "");
			}
	}
	if (open_shown) {
		char state[24] = "", by[32] = "";
		jv_get_str(od, "state", state, sizeof state);
		jv_get_str(od, "by", by, sizeof by);
		static char tb[4096];
		strbuf t;
		sb_init(&t, tb, sizeof tb);
		put_open(&t);
		struct jv o = jv_at(t.buf, t.buf + t.len);
		s64 left = jv_get_s64(o, "revert_in_s", -1);
		sb_printf(&sb, "%s experiment OPEN (%s", oid, state);
		if (str_eq(state, "trial") && left >= 0) sb_printf(&sb, ": reverts by itself in %lld s unless confirmed", (long long)left);
		sb_printf(&sb, ")%s%s\n", by[0] ? " started by " : "", by);
		struct jv ch, c, jc;
		struct jit it;
		if (open_view(oid, &ch) && jit_start(ch, &it))
			while (jit_next(&it, NULL, &c)) {
				char tg[200], f[200], to[200];
				jv_get_str(c, "target", tg, sizeof tg);
				if (!jv_get_str(c, "old", f, sizeof f)) strlcpy(f, "(absent)", sizeof f);
				if (!jv_get_str(c, "new", to, sizeof to)) strlcpy(to, "(absent)", sizeof to);
				sb_printf(&sb, "    %s: %s -> %s\n", tg, f, to);
			}
		else if (jv_get(od, "changes", &jc) && jit_start(jc, &it))      /* (targets only: the journal holds values in clear) */
			while (jit_next(&it, NULL, &c)) {
				char tg[200];
				jv_get_str(c, "target", tg, sizeof tg);
				sb_printf(&sb, "    %s\n", tg);
			}
	}
	return ag_out(&sb);
}

/* ----------------------------------------------------------------------------------------------------------- report */
/* the logger packs now (SIGUSR1) and this waits for its pack_seq to move (report, issue) */
int ag_pack_now(u32 wait, bool json, bool *fresh, struct jv *out)
{
	static struct ag_fbuf pw;
	struct jv d = jv_file_grow(ag_p(AG_D_PONWATCH), &pw);
	s64 pid = jv_get_s64(d, "pid", 0), seq0 = jv_get_s64(d, "pack_seq", -1);
	*fresh = false;
	*out = d;
	if (!ag_pid_alive(pid))
		return ag_fail(AG_NOTHING, json, "logger-off", "the PON logger is not running: start it with /etc/init.d/pon_watch "
			       "start (or LuCI: PON Logger), then run this again");
	if (!ag_root()[0] && kill((pid_t)pid, SIGUSR1)) {
		int e = errno;
		return ag_fail(AG_REFUSED, json, "failed", "cannot ask the logger to pack: %s", strerror(e));
	}
	u64 t_end = mono_ms() + (u64)wait * 1000u;
	do {
		d = jv_file_grow(ag_p(AG_D_PONWATCH), &pw);
		if (jv_get_s64(d, "pack_seq", -1) != seq0 && seq0 >= 0) { *fresh = true; break; }
		if (wait) mono_sleep_ms(500);
	} while (mono_ms() < t_end);
	*out = d;
	return 0;
}

int ag_report_of(struct jv pw, char *path, u32 cap)
{
	char pk[200] = "";
	if (!pw.n || !jv_get_str(pw, "pack_file", pk, sizeof pk) || !pk[0]) strlcpy(pk, AG_REPORT, sizeof pk);
	strlcpy(path, pk, cap);
	if (!pw.n || !ag_pid_alive(jv_get_s64(pw, "pid", 0))) return AG_PD_UNKNOWN;
	s64 p = jv_get_s64(pw, "personal", -1);
	return p == 0 ? AG_PD_MASKED : p == 1 ? AG_PD_INCLUDED : AG_PD_UNKNOWN;
}

const char *ag_pd_name(int pd)
{
	return pd == AG_PD_MASKED ? "masked" : pd == AG_PD_INCLUDED ? "included" : "unknown";
}

static int cmd_report(int argc, char **argv)
{
	struct ag_args a;
	int r = ag_parse(argc, argv, &a);
	if (r) return r;
	bool json = a.json;
	u32 wait = ag_u32(&a, "--wait", 60);
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "report: unknown argument %s", a.pos[0]);
	bool fresh = false;
	struct jv d;
	r = ag_pack_now(wait, json, &fresh, &d);
	if (r) return r;
	char rp[200];
	const int pd = ag_report_of(d, rp, sizeof rp);         /* the logger's document, never the UCI option */
	struct stat st;
	if (stat(ag_p(rp), &st))
		return ag_fail(AG_REFUSED, json, "failed", "no report at %s after %u s", rp, wait);
	long age = (long)(time(NULL) - st.st_mtime);
	u32 jb = 0, entries = count_lines(AG_HISTORY, &jb) + count_lines(AG_HISTORY1, &jb);
	bool open_now = stat(ag_p(AG_OPEN), &st) == 0;
	(void)stat(ag_p(rp), &st);
	s64 pa = jv_get_s64(d, "pack_agent", -1);
	bool any = entries || open_now, inside = pa == 1;
	const char *exp = inside ? "in-report" : any ? "not-in-report" : "none-recorded";
	const bool cons = pd != AG_PD_MASKED;                 /* not known = taken as included */
	static char ob[1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	if (json) {
		ag_json_head(&sb, true, fresh ? "packed" : "stale");
		sb_puts(&sb, ",\"path\":");
		omng_json_str(&sb, rp);
		sb_printf(&sb, ",\"bytes\":%lld,\"age_s\":%ld,\"fresh\":%s,\"personal_data\":\"%s\",\"agent_entries\":%u,\"experiments\":\"%s\","
			  "\"experiments_in_report\":%s}\n", (long long)st.st_size, age < 0 ? 0 : age, fresh ? "true" : "false",
			  ag_pd_name(pd), entries, exp, inside ? "true" : "false");
	} else {
		sb_printf(&sb, "report: %s (%lld bytes, %s)\n", rp, (long long)st.st_size,
			  fresh ? "packed just now" : "the logger did not repack in time: this is the previous pack");
		sb_puts(&sb, pd == AG_PD_MASKED ? "personal data: masked (the logger records without the owner's consent)\n"
			: pd == AG_PD_INCLUDED ? "personal data: INCLUDED (the logger records with the owner's consent): share it only "
						 "privately, never in a public issue\n"
			: "personal data: not known (no running logger says how it was made): treat it as including personal data, "
			  "share it only privately\n");
		/* (old / new are personal in agent.json's schema: the logger keeps them only with the user's consent) */
		if (inside)
			sb_printf(&sb, "the experiments are in it (agent.json: all %u the module's journal holds, each change, the verdict, who "
				  "closed it%s)%s\n", entries, cons ? ", the old and new values"
				  : "; the old and new values only once the user agrees to share personal data on the PON Logger page",
				  fresh ? "" : ", as they were at that pack");
		else if (any)
			sb_printf(&sb, "the experiments are NOT in it (%s): send the output of omng agent history --json with it\n",
				  pa == 0 ? "the logger packed no agent.json; the report's INDEX.txt says why"
					  : "this logger does not pack them");
		else sb_puts(&sb, "no experiment is recorded on this module\n");
		sb_printf(&sb, "ask the user to download it (LuCI: PON Logger) and send it; over ssh from their computer: "
			  "ssh root@MODULE cat %s > pon_report.tgz\n", rp);
	}
	return ag_out(&sb);
}

/* ------------------------------------------------------------------------------------------------ the fingerprint */
static bool uid_now(char *hex, u32 cap)
{
	char t[128];
	for (u32 i = 0; i < 150; i++) {
		long n = io_read_file(ag_p(AG_UID_DOOR), t, sizeof t);
		if (n == -EBUSY) { mono_sleep_ms(20); continue; }
		if (n <= 0) return false;
		return ue_uid_parse(t, hex, cap) > 0;
	}
	return false;
}

static void hexout(strbuf *sb, const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++) sb_printf(sb, "%02x", b[i]);
}

static int journal_hex(struct jv d, const char *key, u8 *out, u32 n)
{
	char s[160];
	if (!jv_get_str(d, key, s, sizeof s)) return 0;
	u32 i = 0;
	if (strlen(s) == 2u * n)
		for (; i < n; i++) {
			int a = hex_digit((unsigned char)s[2 * i]), b = hex_digit((unsigned char)s[2 * i + 1]);
			if (a < 0 || b < 0) break;
			out[i] = (u8)(a << 4 | b);
		}
	if (i == n) return 1;
	slog(LOG_WARNING, "agent: the journal's %s is not %u hex digits, so it cannot prove the journal is this module's", key, 2u * n);
	return -1;
}

/* the calibration's salted hash: sha256(salt ‖ the env's goi_config value), as 64 hex digits into out (false: no calibration, or
 * the env cannot be read) */
static char g_envt[96 * 1024];
static bool calib_hash(const u8 salt[UE_SALT_LEN], const char *value, char out[65])
{
	struct sha256 h;
	u8 d[SHA256_LEN];
	if (!value || !value[0]) return false;
	sha256_init(&h);
	sha256_update(&h, salt, UE_SALT_LEN);
	sha256_update(&h, value, strlen(value));
	sha256_final(&h, d);
	for (u32 i = 0; i < SHA256_LEN; i++) snprintf(out + 2 * i, 3, "%02x", d[i]);
	return true;
}

/* the calibration now (read once per process: the boot step votes on every journal file with it) */
static const char *calib_now(void)
{
	static int done;
	static const char *v;
	if (!done) {
		done = 1;
		v = ag_env_read(g_envt, sizeof g_envt) < 0 ? NULL : ag_env_value(g_envt, "goi_config");
	}
	return v;
}

static int cmd_fingerprint(void)
{
	char uid[80], ch[65];
	u8 salt[UE_SALT_LEN];
	struct ue_chip c;
	static char ob[384];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	if (io_random(salt, sizeof salt)) return ag_fail(AG_REFUSED, true, "failed", "no random bytes for the salt");
	sb_puts(&sb, "{\"salt\":\"");
	hexout(&sb, salt, sizeof salt);
	sb_puts(&sb, "\",\"uid\":");
	if (uid_now(uid, sizeof uid) && ue_chip_compute(&c, uid, salt) == 0) {
		sb_putc(&sb, '"');
		hexout(&sb, c.hash, sizeof c.hash);
		sb_printf(&sb, "\",\"bits\":%u", c.bits);
	} else sb_puts(&sb, "null,\"bits\":0");
	sb_puts(&sb, ",\"calibration\":");
	if (calib_hash(salt, calib_now(), ch)) sb_printf(&sb, "\"%s\"", ch); else sb_puts(&sb, "null");
	sb_puts(&sb, "}\n");
	return ag_out(&sb);
}

/* the chip vote: 1 the stored flash-ID fingerprint is this part's · 0 another part's · -1 unknown (none stored, or no ID now) */
static int vote_chip(struct jv d)
{
	char uid[80];
	struct ue_chip c;
	memset(&c, 0, sizeof c);
	if (journal_hex(d, "unit.salt", c.salt, UE_SALT_LEN) != 1 || journal_hex(d, "unit.uid", c.hash, sizeof c.hash) != 1) return -1;
	c.known = true;
	c.bits = (u32)jv_get_s64(d, "unit.bits", 0);
	if (!uid_now(uid, sizeof uid)) return -1;
	return ue_chip_match(&c, uid);
}

/* the calibration vote: 1 the stored hash is this module's goi_config — or the value now is one the journal's own goi_config change
 * holds (old or new: an experiment that changed the calibration still names this module) · 0 another value · -1 unknown */
static int vote_calibration(struct jv d)
{
	char hash[80], now_h[65];
	u8 sb[UE_SALT_LEN];
	if (!jv_get_str(d, "unit.calibration", hash, sizeof hash) || journal_hex(d, "unit.salt", sb, UE_SALT_LEN) != 1) return -1;
	const char *now = calib_now();
	if (!calib_hash(sb, now, now_h)) return -1;
	if (str_eq(now_h, hash)) return 1;
	struct jv ch, c, v;
	struct jit it;
	if (jv_get(d, "changes", &ch) && jit_start(ch, &it))
		while (jit_next(&it, NULL, &c)) {
			char t[32];
			if (!jv_get_str(c, "target", t, sizeof t) || !str_eq(t, "env:goi_config")) continue;
			static const char *const k[2] = { "old", "new" };
			for (u32 i = 0; i < 2; i++) {
				if (!jv_get(c, k[i], &v) || !jv_is(v, '"')) continue;
				char *x = malloc(v.n + 1);
				bool same = x && jv_str(v, x, v.n + 1) && str_eq(x, now);
				free(x);
				if (same) return 1;
			}
		}
	return 0;
}

static int unit_match(struct jv d)
{
	int cal = vote_calibration(d), chip = vote_chip(d);
	if (cal == 1 || chip == 1) return 1;
	if (cal == 0 || chip == 0) return 0;
	return -1;
}

/* -------------------------------------------------------------------------------------------- the write verbs' exec */
void ag_ucode_paths(char *prog, u32 pcap, char *bin, u32 bcap)
{
	const char *lib = getenv("OMNG_AGENT_LIB");
	if (lib) snprintf(prog, pcap, "%s/agent.uc", lib);
	else strlcpy(prog, ag_p(AG_UCODE_PROG), pcap);
	const char *ub = getenv("OMNG_AGENT_UCODE");
	strlcpy(bin, ub ? ub : AG_UCODE_BIN, bcap);
}

#define AG_DOOR_WAIT_MS 25000u
static bool g_door;

bool ag_door(void)
{
	return g_door;
}

u32 ag_door_wait_ms(void)
{
	u32 x;
	const char *w = getenv("OMNG_AGENT_DOOR_MS");
	return w && parse_u32_full(w, 10, &x) == 0 && x > 0 && x < AG_DOOR_WAIT_MS ? x : AG_DOOR_WAIT_MS;
}

static int door_ucode(char **av, char **envp, bool json)
{
	/* (an unnamed file in /tmp: nothing to remove, whichever of the two ends first) */
	int fd = open(ag_p("/tmp"), O_TMPFILE | O_RDWR | O_CLOEXEC, 0600);
	if (fd < 0) {
		int e = errno;
		return ag_fail(AG_REFUSED, json, "failed", "no temporary file for the answer: %s", strerror(e));
	}
	struct proc_io io = { PROC_INHERIT, fd, PROC_INHERIT };
	struct proc_opt op = { true, NULL, 0 };
	int pid = proc_spawn((const char *const *)av, (const char *const *)envp, &io, &op);
	if (pid < 0) {
		close(fd);
		return ag_fail(AG_REFUSED, json, "failed", "cannot run %s: %s", av[0], strerror(-pid));
	}
	u32 wait_ms = ag_door_wait_ms();
	u64 end = mono_ms() + wait_ms;
	int st = 0;
	for (;;) {
		pid_t r = waitpid(pid, &st, WNOHANG);
		if (r == pid) break;
		if (r < 0 && errno != EINTR) { st = -1; break; }
		if (mono_ms() >= end) {
			close(fd);
			return ag_fail(AG_RUNNING, json, "running", "the call is still running after %u s and goes on to its end by itself: "
				       "do not repeat it — its outcome is in omng agent status (the open experiment) and omng agent history "
				       "--last 1 once it ends", wait_ms / 1000u);
		}
		mono_sleep_ms(50);
	}
	static char buf[16384];
	off_t at = 0;
	long n;
	while ((n = pread(fd, buf, sizeof buf, at)) > 0) {
		if (io_write_all(1, buf, (size_t)n) != n) break;
		at += n;
	}
	close(fd);
	if (st < 0 || !WIFEXITED(st)) return ag_fail(AG_REFUSED, json, "failed", "the write verb ended abnormally");
	return WEXITSTATUS(st);
}

static int exec_ucode(int argc, char **argv, char **envp)
{
	char prog[320], bin[320];
	ag_ucode_paths(prog, sizeof prog, bin, sizeof bin);
	struct stat st;
	bool json = has_flag(argc, argv, "--json");
	if (stat(prog, &st))
		return ag_fail(AG_REFUSED, json, "not-installed", "the write verbs are not installed (%s, package omci-utils-ng-assist)",
			       AG_UCODE_PROG);
	char **av = calloc((size_t)argc + 4, sizeof *av);
	if (!av) return ag_fail(AG_REFUSED, json, "failed", "out of memory");
	int k = 0;
	av[k++] = bin;
	av[k++] = prog;
	for (int i = 0; i < argc; i++) av[k++] = argv[i];
	av[k] = NULL;
	if (g_door) return door_ucode(av, envp, json);
	execve(bin, av, envp);
	int e = errno;
	return ag_fail(AG_REFUSED, json, "failed", "cannot run %s: %s", bin, strerror(e));
}

/* ------------------------------------------------------------------------------------------------ boot (step A) */
/* `config_onu boot early`'s step A: every journal file of ANOTHER module (a configuration archive restored from it) is moved
 * aside, never applied; an open experiment of this module is reverted (or kept for one announced reboot) by agent.uc `boot`
 * before omcid starts. Without an open experiment it only renders agent.json when there is a history (the logger's input).
 * `boot rest` (/etc/init.d/omci_agent's boot, behind the web server) is what step A leaves when no experiment was open: another
 * module's kept records and agent.json. It never looks at an open experiment: one it finds was opened since the start. Where
 * step A ran, it has nothing to do. */
static void move_foreign(const char *rel, const char *name)
{
	char to[320];
	(void)mkdir(ag_p(AG_FOREIGN_DIR), 0700);
	snprintf(to, sizeof to, "%s%s/%lld-%s", ag_root(), AG_FOREIGN_DIR, (long long)time(NULL), name);
	if (rename(ag_p(rel), to) == 0)
		slog(LOG_WARNING, "agent: %s belongs to another module (restored from its backup): moved to %s, never applied",
		     rel, AG_FOREIGN_DIR);
}

/* the boot step runs ONCE per boot: what it reverts is closed `by boot`, so a second run (by hand) must not close an
 * experiment opened since under that name. The mark is this boot's id in RAM (/var/run dies with the boot). */
static bool boot_once(void)
{
	char cur[48], was[64];
	ag_boot_id(cur, sizeof cur);
	long n = io_read_file(ag_p(AG_BOOT_DONE), was, sizeof was);
	if (n > 0) {
		was[strcspn(was, "\n")] = 0;
		if (cur[0] && str_eq(was, cur)) return false;
	}
	(void)mkdir(ag_p(AG_RUN_DIR), 0755);
	strlcat(cur, "\n", sizeof cur);
	(void)io_replace_file(ag_p(AG_BOOT_DONE), cur, strlen(cur), 0644);
	return true;
}

/* the confirmed experiments' records (revertible later) */
static void foreign_records(void)
{
	DIR *d = opendir(ag_p(AG_OLD_DIR));
	struct dirent *e;
	if (!d) return;
	slog_open("omng agent", 0, LOG_DAEMON);
	while ((e = readdir(d))) {
		char rel[300];
		static struct ag_fbuf ob;
		if (e->d_name[0] == '.' || !strstr(e->d_name, ".json")) continue;
		snprintf(rel, sizeof rel, AG_OLD_DIR "/%s", e->d_name);
		struct jv j = jv_file_grow(ag_p(rel), &ob);
		if (j.n && unit_match(j) == 0) move_foreign(rel, e->d_name);
	}
	closedir(d);
}

static int cmd_boot(int argc, char **argv, char **envp)
{
	bool rest = argc > 1 && str_eq(argv[1], "rest");
	slog_open("omng agent", 0, LOG_DAEMON);
	if (!boot_once()) {
		if (rest) return 0;
		dprintf(2, "omng agent: the boot step has run for this boot already (it runs once, before omcid starts)\n");
		return AG_NOTHING;
	}
	foreign_records();
	struct stat st;
	bool hist = stat(ag_p(AG_HISTORY), &st) == 0;
	if (rest) {
		char *av[] = { (char *)"boot", (char *)"rest", NULL };
		return hist ? exec_ucode(2, av, envp) : 0;
	}
	struct jv o = open_doc();
	if (o.n) {
		int m = unit_match(o);
		if (m != 1) {
			if (m == -1)
				slog(LOG_WARNING, "agent: neither this module's flash ID nor its calibration can be read, so the open experiment "
				     "cannot be proven ours: moved aside, not applied");
			move_foreign(AG_OPEN, "open.json");
			o.n = 0;
		}
	} else if (stat(ag_p(AG_OPEN), &st) == 0) {
		/* a journal that is not JSON (a power cut cannot make one: every write is a rename) */
		move_foreign(AG_OPEN, "open.json");
	}
	if (!o.n && !hist) return 0;
	char *av[] = { (char *)"boot", NULL };
	return exec_ucode(1, av, envp);
}

static int cmd_off(int argc, char **argv, char **envp)
{
	struct ag_args a;
	int r = ag_parse(argc, argv, &a);
	if (r) return r;
	if (a.npos) return ag_fail(AG_USAGE, a.json, "usage", "off: unknown argument %s", a.pos[0]);
	if (ag_enabled())
		return ag_fail(AG_REFUSED, a.json, "refused", "the agent API is switched on: off reverts only once the switch is off");
	struct stat st;
	if (stat(ag_p(AG_OPEN), &st)) {
		if (a.json) { static char b[64]; strbuf sb; sb_init(&sb, b, sizeof b); ag_json_head(&sb, true, "nothing-open");
			sb_puts(&sb, ",\"rc\":0}\n"); return ag_out(&sb); }
		return AG_OK;
	}
	char *av[] = { (char *)"close", (char *)"revert", (char *)"switch", (char *)"--why",
		       (char *)"the agent API was switched off", a.json ? (char *)"--json" : NULL, NULL };
	return exec_ucode(a.json ? 6 : 5, av, envp);
}

/* ------------------------------------------------------------------------------------------------------------- main */
static int argv_file(const char *path, int *argc, char ***argv)
{
	static char buf[64 * 1024];
	static char *words[256];
	long n = io_read_file(path, buf, sizeof buf);
	int k = 0;
	if (n < 0) return (int)n;
	words[k++] = (char *)"agent";
	for (long i = 0; i < n && k < (int)ARRAY_LEN(words) - 1;) {
		words[k++] = buf + i;
		while (i < n && buf[i]) i++;
		i++;
	}
	words[k] = NULL;
	*argc = k;
	*argv = words;
	return 0;
}

int main(int argc, char **argv, char **envp)
{
	if (argc >= 3 && str_eq(argv[1], "--argv-file")) {
		int r = argv_file(argv[2], &argc, &argv);
		if (r) return ag_fail(AG_USAGE, true, "usage", "cannot read the argument file: %s", strerror(-r));
		g_door = true;
	}
	if (argc < 2) {
		usage_text(2);
		io_write_str(2, "omng agent: a verb is needed\n");
		return AG_USAGE;
	}
	const char *v = argv[1];
	if (str_eq(v, "--help") || str_eq(v, "-h")) {
		usage_text(1);
		return AG_OK;
	}
	argc--;
	argv++;
	bool json = has_flag(argc, argv, "--json");
	const struct ag_verb *vb = verb_find(v);
	/* a system verb of agent.uc (`doc`, `close`) is run by the system executing agent.uc itself, never through this door: who
	 * closed an experiment comes from WHO runs the close (the timer, the switch going off, the boot), never from a word */
	if (!vb || (vb->sys && vb->ucode)) {
		usage_text(2);
		return ag_fail(AG_USAGE, json, "usage", "unknown verb '%s'", v);
	}
	if (has_flag(argc, argv, "--help") || has_flag(argc, argv, "-h")) {
		dprintf(1, "usage: omng agent %s %s\n(the reference: omng agent help verbs)\n", vb->name, vb->args);
		return AG_OK;
	}
	if (str_eq(v, "help")) return cmd_help(argc, argv);
	if (str_eq(v, "status")) return cmd_status(argc, argv);
	if (str_eq(v, "fingerprint")) return cmd_fingerprint();
	if (str_eq(v, "boot")) return cmd_boot(argc, argv, envp);
	if (str_eq(v, "timer")) return ag_timer(argc, argv);
	if (str_eq(v, "auth")) return ag_auth(argc, argv);          /* (both run while off: switching off revokes the login) */
	if (str_eq(v, "idle")) return ag_idle(argc, argv);
	if (str_eq(v, "off")) return cmd_off(argc, argv, envp);
	if (str_eq(v, "telemetry")) return ag_telemetry(argc, argv);
	if (str_eq(v, "model_report")) return ag_model_report(argc, argv);
	if (str_eq(v, "monitor_key")) return ag_monitor_key(argc, argv);
	/* switched off: refused (the system's own closes — the timer, the switch going off, the boot — are system verbs, above) */
	if (!ag_enabled())
		return ag_fail(AG_OFF, json, "off", "the agent API is switched off; ask the user to switch it on (LuCI: PON Logger, "
			       "or: uci set omci_agent.main.enabled=1; uci commit omci_agent)");
	ag_beat();
	if (str_eq(v, "state")) return ag_state(argc, argv);
	if (str_eq(v, "events")) return ag_events(argc, argv);
	if (str_eq(v, "trace")) return ag_trace(argc, argv);
	if (str_eq(v, "live")) return ag_live(argc, argv);
	if (str_eq(v, "get")) return ag_get(argc, argv);
	if (str_eq(v, "history")) return cmd_history(argc, argv);
	if (str_eq(v, "report")) return cmd_report(argc, argv);
	if (str_eq(v, "issue")) return ag_issue(argc, argv);
	if (str_eq(v, "inspect")) return ag_inspect(argc, argv);
	if (str_eq(v, "wait")) return ag_wait(argc, argv);
	/* a journal call THROUGH THE API — set here, by the door itself, never taken from the caller: agent.uc records
	 * it on the experiment (`via`), and `off` (the switch going off) reverts that experiment only. A trial the module's own
	 * programs open (the Connection assistant's identity fixes, `omng profile import`: agent.uc run directly) is theirs: the
	 * switch leaves it to its timer, as with the API on */
	if (str_eq(v, "revert"))
		foreign_records();   /* (the rest of the boot step may not have run yet: never another module's record) */
	if (setenv("OMNG_AGENT_VIA", "api", 1))
		return ag_fail(AG_REFUSED, json, "failed", "out of memory");
	return exec_ucode(argc, argv, environ);
}
