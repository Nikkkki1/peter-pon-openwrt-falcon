/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "ag_verbs.h"
#include "io/io.h"
#include "mono/mono.h"
#include "parse/parse.h"
#include "proc/proc.h"
#include "../common/omng_status.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/wait.h>

#define AG_RD_OUT_MAX   (192u * 1024u)
#define AG_RD_ERR_TAIL  2048u
#define AG_RD_JSON_DEPTH 24u

/* the escaped length of n bytes as omng_json_strn writes them, bounded above (a byte at most 6: \u00XX) */
static u32 esc_bound(const char *s, u32 n)
{
	u32 b = n + 2;
	for (u32 i = 0; i < n; i++) {
		u8 c = (u8)s[i];
		if (c == '"' || c == '\\') b += 1;
		else if (c < 0x20 || c >= 0x7f) b += 5;
	}
	return b;
}

static bool word_ok(const char *w)
{
	u32 n = 0;
	for (const char *c = w; *c; c++, n++)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("_.,:@+-", *c)))
			return false;
	return n >= 1 && n <= 64;
}

/* w is one of "a|b|c" */
static bool one_of(const char *w, const char *set)
{
	size_t n = strlen(w);
	for (const char *p = set; *p;) {
		const char *e = strchr(p, '|');
		size_t k = e ? (size_t)(e - p) : strlen(p);
		if (k == n && !memcmp(p, w, n)) return true;
		if (!e) break;
		p = e + 1;
	}
	return false;
}

static bool mtd_ok(const char *w)
{
	u32 x;
	return !strncmp(w, "/dev/mtd", 8) && w[8] && parse_u32_full(w + 8, 10, &x) == 0 && x < 64;
}

/* an absolute path of plain characters, no ".." component, at most 255 bytes (a file the read only reads) */
static bool path_ok(const char *w)
{
	size_t n = strlen(w);
	if (w[0] != '/' || n > 255) return false;
	for (const char *c = w; *c; c++)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || strchr("_.,:@+/-", *c)))
			return false;
	return !strstr(w, "/../") && !(n >= 3 && !strcmp(w + n - 3, "/.."));
}

/* the k-th positional spec of a record's list ("e:copy e:plan", "mtd", "path"): copied into out, false past the last */
static bool pos_spec(const char *list, u32 k, char *out, size_t cap)
{
	const char *p = list;
	for (u32 i = 0; p && *p; i++) {
		const char *e = strchr(p, ' ');
		size_t n = e ? (size_t)(e - p) : strlen(p);
		if (i == k) {
			if (n >= cap) return false;
			memcpy(out, p, n);
			out[n] = '\0';
			return true;
		}
		p = e ? e + 1 : NULL;
	}
	return false;
}

/* the program's words against ONE record: NULL, or why the word is refused (*bad = the word) */
static const char *words_ok(const struct ag_read *r, int n, char **w, const char **bad)
{
	u32 npos = 0, seen = 0;
	char spec[160];
	for (int i = 0; i < n; i++) {
		*bad = w[i];
		u32 k;
		for (k = 0; k < r->nopts && !str_eq(w[i], r->opts[k].name); k++) {}
		if (k < r->nopts) {
			const struct ag_rd_opt *o = &r->opts[k];
			seen |= 1u << (k & 31u);
			if (o->kind == AGR_FLAG) continue;
			if (i + 1 >= n) return "needs a value";
			const char *v = w[++i];
			u32 x;
			*bad = v;
			if (o->kind == AGR_U32 && parse_u32_full(v, 10, &x)) return "is not a number";
			if (o->kind == AGR_WORD && !word_ok(v)) return "is not a plain word (letters, digits, _.,:@+- ; at most 64)";
			if (o->kind == AGR_ENUM && !one_of(v, o->vals)) return "is not one of the accepted values";
			if (o->kind == AGR_PATH && !path_ok(v)) return "is not an absolute path of plain characters";
			continue;
		}
		if (w[i][0] != '-' && r->pos && pos_spec(r->pos, npos, spec, sizeof spec)) {
			bool ok = str_eq(spec, "mtd") ? mtd_ok(w[i]) : str_eq(spec, "path") ? path_ok(w[i]) : one_of(w[i], spec + 2);
			if (!ok) return str_eq(spec, "mtd") ? "is not a /dev/mtdN device" : str_eq(spec, "path") ?
				"is not an absolute path of plain characters" : "is not one of the accepted words";
			npos++;
			continue;
		}
		return "is not an argument this read accepts (a write form goes through omng agent run)";
	}
	if (r->pos && pos_spec(r->pos, npos, spec, sizeof spec)) { *bad = r->name; return "needs its required argument"; }
	for (u32 k = 0; k < r->nopts; k++)
		if (r->opts[k].req && !(seen & (1u << (k & 31u)))) { *bad = r->opts[k].name; return "is required for this read"; }
	return NULL;
}

int ag_inspect(int argc, char **argv)
{
	int dd = -1;
	for (int i = 1; i < argc; i++)
		if (str_eq(argv[i], "--")) { dd = i; break; }
	struct ag_args a;
	int r = ag_parse(dd < 0 ? argc : dd, argv, &a);
	if (r) return r;
	bool json = a.json;
	if (a.npos || dd < 0 || dd + 1 >= argc)
		return ag_fail(AG_USAGE, json, "usage", "inspect takes the program after --: omng agent inspect -- PROGRAM ARGS "
			       "(the programs: omng agent help inspect)");
	const char *prog = argv[dd + 1];
	const struct ag_read *rd = NULL;
	for (u32 i = 0; i < ARRAY_LEN(AG_READS) && !rd; i++)
		if (str_eq(prog, AG_READS[i].name)) rd = &AG_READS[i];
	if (!rd) {
		static char list[1024];
		strbuf l;
		sb_init(&l, list, sizeof list);
		for (u32 i = 0; i < ARRAY_LEN(AG_READS); i++) { sb_puts(&l, i ? " " : ""); sb_puts(&l, AG_READS[i].name); }
		return ag_fail(AG_USAGE, json, "usage", "%s is not a read-only program of this API (inspect runs: %s; anything else: "
			       "omng agent run)", prog, l.buf);
	}
	const char *bad = NULL;
	int pn = argc - dd - 2;
	const char *why = NULL;
	if (!(pn == 1 && str_eq(argv[dd + 2], "--help"))) {
		/* the first record of this program that accepts every word; the refusal is the first record's */
		const char *bad1 = NULL, *why1 = NULL;
		bool ok = false;
		for (u32 i = 0; i < ARRAY_LEN(AG_READS) && !ok; i++) {
			if (!str_eq(prog, AG_READS[i].name)) continue;
			why = words_ok(&AG_READS[i], pn, argv + dd + 2, &bad);
			if (!why) { rd = &AG_READS[i]; ok = true; }
			else if (!why1) { why1 = why; bad1 = bad; }
		}
		if (!ok) return ag_fail(AG_USAGE, json, "usage", "inspect %s: '%s' %s (help inspect)", prog, bad1, why1);
	}
	/* argv: an applet of omng, or the program itself */
	const char *av[72];
	int k = 0;
	if (str_eq(rd->run, "omng")) { av[k++] = OMNG_PROGRAM_PATH; av[k++] = rd->name; }
	else av[k++] = rd->run;
	for (int i = 0; i < pn && k < (int)ARRAY_LEN(av) - 1; i++) av[k++] = argv[dd + 2 + i];
	av[k] = NULL;
	char *out = malloc(AG_RD_OUT_MAX + 1), *err = malloc(AG_RD_ERR_TAIL + 1);
	if (!out || !err) { free(out); free(err); return ag_fail(AG_REFUSED, json, "internal", "out of memory"); }
	u32 tmo = ag_u32(&a, "--timeout", 20);
	int st = 1 << 30;
	bool trunc = false;
	u64 t0 = mono_ms();
	/* stderr into a file in RAM (lib/proc's capture pipe is stdout's), its tail read back */
	char ep[320];
	snprintf(ep, sizeof ep, "%s/tmp/agent_inspect.%d.err", ag_root(), (int)getpid());
	int efd = open(ep, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	long n = proc_capture_ex(av, NULL, efd >= 0 ? efd : PROC_NULL, out, AG_RD_OUT_MAX + 1, (int)(tmo * 1000u), &st, &trunc);
	u64 dt = mono_ms() - t0;
	long en = 0;
	if (efd >= 0) {
		off_t sz = lseek(efd, 0, SEEK_END);
		off_t from = sz > (off_t)AG_RD_ERR_TAIL ? sz - (off_t)AG_RD_ERR_TAIL : 0;
		en = pread(efd, err, AG_RD_ERR_TAIL, from);
		close(efd);
		(void)unlink(ep);
	}
	bool timed_out = n == -ETIMEDOUT;
	if (n < 0 && !timed_out) {
		free(out); free(err);
		return ag_fail(AG_REFUSED, json, "failed", "%s could not be started (%s)", av[0], strerror((int)-n));
	}
	if (timed_out) n = (long)strlen(out);
	int ex = timed_out ? -1 : WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? 128 + WTERMSIG(st) : -1;
	if (!json) {
		(void)io_write_all(1, out, n > 0 ? (u32)n : 0u);
		if (en > 0) (void)io_write_all(2, err, (u32)en);
		if (trunc) io_write_str(2, "omng agent: the output was cut at 192 KiB\n");
		if (timed_out) dprintf(2, "omng agent: %s was stopped after %u s\n", rd->name, tmo);
		free(out); free(err);
		return AG_OK;
	}
	strbuf sb;
	u32 on = n > 0 ? (u32)n : 0u, eln = en > 0 ? (u32)en : 0u;
	struct jv sj = { NULL, 0 };
	bool parsed = !trunc && !timed_out && jv_strict(out, on, AG_RD_JSON_DEPTH, true, &sj);
	u32 cap = esc_bound(out, on) + esc_bound(err, eln) + (parsed ? sj.n : 0u) + 4096u;
	char *ob = malloc(cap);
	if (!ob) { free(out); free(err); return ag_fail(AG_REFUSED, json, "internal", "out of memory"); }
	sb_init(&sb, ob, cap);
	ag_json_head(&sb, true, "inspect");
	sb_puts(&sb, ",\"program\":");
	omng_json_str(&sb, rd->name);
	sb_puts(&sb, ",\"argv\":[");
	for (int i = 0; i < k; i++) { if (i) sb_putc(&sb, ','); omng_json_str(&sb, av[i]); }
	sb_printf(&sb, "],\"exit\":%d,\"timed_out\":%s,\"duration_ms\":%llu,\"truncated\":%s,\"stdout\":", ex,
		  timed_out ? "true" : "false", (unsigned long long)dt, trunc ? "true" : "false");
	omng_json_strn(&sb, out, on);
	sb_puts(&sb, ",\"stdout_json\":");
	if (parsed) jv_put(&sb, sj); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"stderr_tail\":");
	omng_json_strn(&sb, err, eln);
	sb_puts(&sb, ",\"rc\":0}\n");
	int rc = ag_out(&sb);
	free(ob); free(out); free(err);
	return rc;
}
