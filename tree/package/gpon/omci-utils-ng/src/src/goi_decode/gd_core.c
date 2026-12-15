/* SPDX-License-Identifier: GPL-2.0-only */
/* gd_core.c — see gd.h. PURE: no system call. The CLI's numbers are C doubles, as in the vendor CLI (strtod + soft-float). */
#include "gd.h"
#include "omng_status.h"
#include "str/str.h"
#include "arena/arena.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <errno.h>

/* ============================================================================ the CLI's line parser */
/* A sscanf subset with glibc/uClibc semantics for exactly the directives the CLI's ten patterns use: a blank skips any
 * whitespace (also none), a literal must match, %Ns skips whitespace then takes up to N non-blanks, %N[^c] takes 1..N
 * bytes that are not c (no whitespace skip). Returns the number of conversions made. */
static bool is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f'; }

static int mini_scan(const char *s, const char *f, char *o1, char *o2, u32 cap)
{
	char *outs[2] = { o1, o2 };
	int n = 0;
	while (*f) {
		if (is_ws(*f)) {
			while (is_ws(*f)) f++;
			while (is_ws(*s)) s++;
			continue;
		}
		if (*f != '%') {
			if (*s != *f) return n;
			s++, f++;
			continue;
		}
		f++;
		u32 w = 0;
		while (*f >= '0' && *f <= '9') w = w * 10 + (u32)(*f++ - '0');
		if (!w || w >= cap) w = cap - 1;
		char *o = n < 2 ? outs[n] : NULL;
		u32 k = 0;
		if (*f == 's') {
			f++;
			while (is_ws(*s)) s++;
			while (*s && !is_ws(*s) && k < w) { if (o) o[k] = *s; k++, s++; }
		} else if (*f == '[' && f[1] == '^' && f[2] && f[3] == ']') {
			char stop = f[2];
			f += 4;
			while (*s && *s != stop && k < w) { if (o) o[k] = *s; k++, s++; }
		} else {
			return n;                                  /* not a directive the patterns use */
		}
		if (!k) return n;
		if (o) o[k] = 0;
		n++;
	}
	return n;
}

static const char *const cfg_pats[] = {        /* the vendor CLI's, tried in this order */
	"config \"goi\" \"%63[^\"]", "config 'goi' '%63[^']", "config goi \"%63[^\"]", "config goi '%63[^']", "config goi %63s",
};
static const char *const opt_pats[] = {
	" option \"%63[^\"]\" \"%63[^\"]", " option %63s \"%63[^\"]", " option '%63[^']' '%63[^']", " option %63s '%63[^']",
	" option %63s %63s",
};

struct gd_kv *gd_find(struct gd_tab *t, const char *key)
{
	for (u32 i = 0; i < t->n; i++)
		if (str_eq(t->kv[i].key, key)) return &t->kv[i];
	return NULL;
}

static void tab_set(struct gd_tab *t, const char *key, const char *val, u8 src)
{
	struct gd_kv *kv = gd_find(t, key);              /* an existing key gets the new value */
	if (!kv) {
		if (t->n == GD_MAX_KEYS) return;
		kv = &t->kv[t->n++];
		strlcpy(kv->key, key, sizeof kv->key);
		kv->used = false;
	}
	strlcpy(kv->val, val, sizeof kv->val);
	kv->src = src;
}

static void tab_del(struct gd_tab *t, const char *key)
{
	struct gd_kv *kv = gd_find(t, key);
	if (!kv) return;
	u32 i = (u32)(kv - t->kv);
	memmove(&t->kv[i], &t->kv[i + 1], (t->n - i - 1) * sizeof t->kv[0]);
	t->n--;
}

void gd_load(struct gd_tab *t, const char *text, u32 len, u8 src) { gd_load_ex(t, text, len, src, NULL, NULL); }

void gd_load_ex(struct gd_tab *t, const char *text, u32 len, u8 src, gd_ignored_fn ign, void *ctx)
{
	char sect[64] = "";                               /* the CLI starts every file with no section */
	u32 p = 0, nline = 0;
	while (p < len) {
		char line[512];                               /* fgets(buf, 512): a longer line arrives in pieces */
		u32 k = 0;
		while (p < len && k < sizeof line - 1) {
			char c = text[p++];
			line[k++] = c ? c : ' ';
			if (c == '\n') break;
		}
		line[k] = 0;
		nline++;                                      /* the reader's counter: one per fgets, skipped lines included */
		char a[64], b[64];
		if (mini_scan(line, " # %1s", a, NULL, sizeof a) == 1) continue;
		if (k == 1 && line[0] == '\n') continue;
		bool done = false;
		for (u32 i = 0; i < ARRAY_LEN(cfg_pats) && !done; i++)
			if (mini_scan(line, cfg_pats[i], sect, NULL, sizeof sect) == 1) done = true;
		for (u32 i = 0; i < ARRAY_LEN(opt_pats) && !done; i++) {
			if (mini_scan(line, opt_pats[i], a, b, sizeof a) == 2) {
				char key[GD_KEYLEN];
				snprintf(key, sizeof key, "%s.%s", sect, a);
				tab_set(t, key, b, src);
				done = true;
			}
		}
		if (!done) {
			/* "%s: ignoring line %d '%s'" — blank lines with spaces land here too, like on stock (printed by `ign`; the
			 * document's count leaves them out) */
			bool blank = true;
			for (u32 i = 0; i < k; i++) blank = blank && is_ws(line[i]);
			if (!blank) t->ignored_lines++;
			if (ign) ign(ctx, nline, line);
		}
	}
}

/* ============================================================== the number parser (strtod's accepted prefix) */
void gd_parse_num(const char *s, struct gd_dec *d)
{
	memset(d, 0, sizeof *d);
	if (!s) return;
	while (is_ws(*s)) s++;
	if (*s == '+' || *s == '-') d->neg = *s++ == '-';
	if ((s[0] | 0x20) == 'i' && (s[1] | 0x20) == 'n' && (s[2] | 0x20) == 'f') {
		static const char inity[] = "inity";
		u32 k = 0;
		while (k < 5 && (s[3 + k] | 0x20) == inity[k]) k++;
		s += k == 5 ? 8 : 3;
		d->special = GD_INF;
		d->trailing = *s && !is_ws(*s);
		return;
	}
	if ((s[0] | 0x20) == 'n' && (s[1] | 0x20) == 'a' && (s[2] | 0x20) == 'n') {
		s += 3;
		d->special = GD_NAN;
		d->trailing = *s && !is_ws(*s);
		return;
	}
	if (s[0] == '0' && (s[1] | 0x20) == 'x') {
		const char *q = s + 2;
		u32 nd = 0;
		for (;; q++) {
			u32 v;
			if (*q >= '0' && *q <= '9') v = (u32)(*q - '0');
			else if ((*q | 0x20) >= 'a' && (*q | 0x20) <= 'f') v = (u32)((*q | 0x20) - 'a' + 10);
			else break;
			if (d->mant >> 60) { d->trailing = true; return; }   /* > 2^64: not a calibration value */
			d->mant = d->mant * 16 + v;
			nd++;
		}
		if (nd) {
			d->ok = d->hex = true;
			d->trailing = *q && !is_ws(*q);              /* a hex float (".", "p") is not modelled: flagged */
			return;
		}
		d->mant = 0;                                      /* "0x" alone: strtod reads the "0" */
		d->ok = true;
		d->trailing = true;
		return;
	}
	u32 sig = 0, nd = 0;
	bool point = false;
	for (;; s++) {
		if (*s == '.' && !point) { point = true; continue; }
		if (*s < '0' || *s > '9') break;
		nd++;
		if (d->mant == 0 && *s == '0') { if (point) d->exp--; continue; }
		if (sig < 18) {
			d->mant = d->mant * 10 + (u64)(*s - '0');
			sig++;
			if (point) d->exp--;
		} else if (!point) {
			d->exp++;                                     /* digits beyond 18 are dropped (truncation) */
		}
	}
	if (!nd) { d->mant = 0; d->exp = 0; d->neg = false; return; }   /* strtod: no number -> 0.0, d->ok false */
	d->ok = true;
	if ((*s | 0x20) == 'e') {
		const char *q = s + 1;
		bool en = false;
		if (*q == '+' || *q == '-') en = *q++ == '-';
		if (*q >= '0' && *q <= '9') {
			s32 e = 0;
			while (*q >= '0' && *q <= '9') { if (e < 100000) e = e * 10 + (*q - '0'); q++; }
			d->exp += en ? -e : e;
			s = q;
		}
	}
	d->trailing = *s && !is_ws(*s);
	if (!d->mant) d->exp = 0;
}

double gd_value(const struct gd_dec *d)
{
	if (d->special) {
		double v = d->special == GD_INF ? (double)INFINITY : (double)NAN;
		return d->neg ? -v : v;
	}
	char b[40];
	if (d->hex) snprintf(b, sizeof b, "%llu", (unsigned long long)d->mant);
	else snprintf(b, sizeof b, "%llue%d", (unsigned long long)d->mant, (int)d->exp);
	double v = strtod(b, NULL);
	return d->neg ? -v : v;
}

/* the CLI's arithmetic: GD_C_M (v * num) / den, GD_C_R / GD_C_RS round(v * num), then __fixunsdfsi (trunc,
 * negative -> 0, >= 2^32 -> 0xffffffff) or __fixdfsi (trunc toward 0, clamped to s32). C's conversion of an out-of-range
 * double is undefined, so the clamps are written out; a NaN keeps soft-fp's sign rule below. */
bool gd_convert(const struct gd_dec *d, u8 conv, u32 num, u32 den, u32 *out, bool *sat)
{
	*sat = false;
	if (conv == GD_C_U || conv == GD_C_S) num = den = 1;
	if (!num || !den) return false;
	bool sgn = conv == GD_C_S || conv == GD_C_RS;
	if (d->special) {                                      /* ±inf / ±NaN: scaling and round() keep it; soft-fp's */
		*out = sgn ? (d->neg ? 0x80000000u : 0x7fffffffu) : (d->neg ? 0u : 0xffffffffu);   /* overflow arm takes */
		*sat = true;                                                                       /* the SIGN (NaN too) */
		return true;
	}
	double v = gd_value(d);
	if (conv == GD_C_M) v = v * num / den;
	else if (conv == GD_C_R || conv == GD_C_RS) v = round(v * num);
	if (!sgn) {
		if (v < 0) { *out = 0; *sat = v <= -1.0; return true; }      /* __fixunsdfsi of a negative */
		if (v >= 4294967296.0) { *out = 0xffffffffu; *sat = true; return true; }
		*out = (u32)v;
		return true;
	}
	if (v >= 2147483648.0) { *out = 0x7fffffffu; *sat = true; return true; }
	if (v <= -2147483649.0) { *out = 0x80000000u; *sat = true; return true; }
	*out = (u32)(s32)v;
	return true;
}

/* the decimal as a JSON number (exact digits; a hex value as its integer) */
static void put_dec(strbuf *sb, const struct gd_dec *d)
{
	char dig[24];
	u32 n = 0;
	u64 m = d->mant;
	do { dig[n++] = (char)('0' + m % 10); m /= 10; } while (m);
	if (d->neg && d->mant) sb_putc(sb, '-');
	s32 e = d->hex ? 0 : d->exp;
	if (e >= 0) {
		for (u32 i = n; i > 0; i--) sb_putc(sb, dig[i - 1]);
		if (e > 24) { sb_printf(sb, "e%d", e); return; }
		for (s32 i = 0; i < e; i++) sb_putc(sb, '0');
		return;
	}
	u32 fr = (u32)-e;
	if (fr > 40) {                                         /* tiny: mantissa digits + an exponent */
		sb_putc(sb, dig[n - 1]);
		if (n > 1) { sb_putc(sb, '.'); for (u32 i = n - 1; i > 0; i--) sb_putc(sb, dig[i - 1]); }
		sb_printf(sb, "e-%u", fr - (n - 1));
		return;
	}
	if (n > fr) {
		for (u32 i = n; i > fr; i--) sb_putc(sb, dig[i - 1]);
	} else {
		sb_putc(sb, '0');
	}
	sb_putc(sb, '.');
	for (u32 i = fr; i > n; i--) sb_putc(sb, '0');
	for (u32 i = (n < fr ? n : fr); i > 0; i--) sb_putc(sb, dig[i - 1]);
}

/* nW from a mW x 2^17 word, rounded */
static u64 q17_nw(u32 q) { return ((u64)q * 1000000u + 65536u) / 131072u; }

/* ============================================================================================ JSON helpers */
static void jk(strbuf *sb, bool *first, const char *k)
{
	if (!*first) sb_putc(sb, ',');
	*first = false;
	omng_json_key(sb, k);
}
static void jstr(strbuf *sb, bool *first, const char *k, const char *v)
{
	jk(sb, first, k);
	if (v) omng_json_str(sb, v); else sb_puts(sb, "null");
}
static void jnum(strbuf *sb, bool *first, const char *k, s64 v)
{
	jk(sb, first, k);
	sb_printf(sb, "%lld", (long long)v);
}
static void jbool(strbuf *sb, bool *first, const char *k, bool v) { jk(sb, first, k); omng_json_bool(sb, v); }

/* a list of coded events: {code, key?, value?, detail?} — codes are stable identifiers, never prose */
#define GD_MAX_MSG 48
struct msgs { struct { const char *code; char key[GD_KEYLEN]; char value[GD_VALLEN]; char detail[160]; } m[GD_MAX_MSG]; u32 n; };
static void msg(struct msgs *ms, const char *code, const char *key, const char *value, const char *detail)
{
	if (ms->n == GD_MAX_MSG) return;
	ms->m[ms->n].code = code;
	strlcpy(ms->m[ms->n].key, key ? key : "", GD_KEYLEN);
	strlcpy(ms->m[ms->n].value, value ? value : "", GD_VALLEN);
	strlcpy(ms->m[ms->n].detail, detail ? detail : "", sizeof ms->m[0].detail);
	ms->n++;
}
static void put_msgs(strbuf *sb, bool *first, const char *k, const struct msgs *ms)
{
	jk(sb, first, k);
	sb_putc(sb, '[');
	for (u32 i = 0; i < ms->n; i++) {
		if (i) sb_putc(sb, ',');
		bool f = true;
		sb_putc(sb, '{');
		jstr(sb, &f, "code", ms->m[i].code);
		if (ms->m[i].key[0]) jstr(sb, &f, "key", ms->m[i].key);
		if (ms->m[i].value[0]) jstr(sb, &f, "value", ms->m[i].value);
		if (ms->m[i].detail[0]) jstr(sb, &f, "detail", ms->m[i].detail);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

/* ======================================================================== the sanitizer (config_apply phase 1) */
struct ver { int n; u32 v[3]; };
static void parse_ocal(const char *ts, struct ver *vr)
{
	vr->n = -1;
	if (!ts || !*ts) return;
	const char *p = strstr(ts, "; OCAL V");
	u32 skip = 8;
	if (!p) { p = strstr(ts, "OCAL"); skip = 4; }
	if (!p) return;
	p += skip;
	vr->n = 0;
	for (u32 i = 0; i < 3; i++) {                     /* sscanf "%u.%u.%u" */
		while (is_ws(*p)) p++;
		if (*p == '+') p++;
		if (*p < '0' || *p > '9') return;
		u32 v = 0;
		while (*p >= '0' && *p <= '9') v = v * 10 + (u32)(*p++ - '0');
		vr->v[vr->n++] = v;
		if (i < 2) { if (*p != '.') return; p++; }
	}
}



static const struct { u16 maj, min, pat; const char *key, *val; } verdef[] = {
	{ 7, 0, 5, "monitor.TiaGain_PL0", "0" }, { 7, 0, 5, "monitor.TiaGain_PL1", "1" }, { 7, 0, 5, "monitor.TiaGain_PL2", "2" },
	{ 7, 0, 5, "bosa.LoopMode", "1" }, { 7, 0, 5, "fcsi.GVS", "0xFEA5" },
};
static const char *const nonzero[] = {
	"measurement.Tscal_ref", "monitor.Dcalref0_PL0", "monitor.Dcalref1_PL0", "monitor.Dcalref0_PL1", "monitor.Dcalref1_PL1",
	"monitor.Dcalref0_PL2", "monitor.Dcalref1_PL2", "ranges.Overcurrent_Ibias_Thr", "ranges.Overcurrent_Imod_Thr",
	"ranges.Overcurrent_IbiasImod_Thr",
};
static const char *const int16keys[] = {                                             /* scale 1 */
	"monitor.Dcalref0_PL0", "monitor.Dcalref1_PL0", "monitor.Dcalref0_PL1", "monitor.Dcalref1_PL1", "monitor.Dcalref0_PL2",
	"monitor.Dcalref1_PL2", "monitor.Dref0_PL0", "monitor.Dref1_PL0", "monitor.Dref0_PL1", "monitor.Dref1_PL1",
	"monitor.Dref0_PL2", "monitor.Dref1_PL2",
};
static const struct { const char *key; u16 max; } ocmax[] = {
	{ "ranges.Overcurrent_Ibias_Thr", 78 }, { "ranges.Overcurrent_Imod_Thr", 95 }, { "ranges.Overcurrent_IbiasImod_Thr", 173 },
};
static const char *const migrate[][2] = {
	{ "dcdc_apd.VAPD_offset", "temperature_tables.VAPD_offset" },
	{ "dcdc_apd.VAPD_ext_inductivity", "temperature_tables.VAPD_ext_inductivity" },
	{ "dcdc_apd.VAPD_ext_supply", "temperature_tables.VAPD_ext_supply" },
	{ "dcdc_apd.VAPD_efficiency", "temperature_tables.VAPD_efficiency" },
	{ "dcdc_apd.VAPD_current_limit", "temperature_tables.VAPD_current_limit" },
};

struct ctx {
	const struct gd_in *in;
	struct gd_tab *t;                  /* the merged table (defaults + sanitized goi_config) */
	struct gd_tab cfg;                 /* goi_config alone, after the sanitizer */
	struct gd_tab def;                 /* goi_defaults alone (to list what it defines but the CLI never reads) */
	bool calibrated;
	struct ver ver;
	struct msgs warn, err, sanit;
	char applied[8][GD_KEYLEN];
	u32 napplied;
	/* the read sequence's outcome */
	struct gd_res res[GD_NRES];
	const char *members_src;          /* "env" | "rootfs" */
	const struct co_goi *g;
};

static bool legacy_tscal(const struct gd_dec *d, char *out, u32 cap)
{
	double r = 321.0 / (321.0 / gd_value(d) + 55.0);
	if (r != r) { snprintf(out, cap, "nan"); return true; }
	if (!(fabs(r) < 1e5)) return false;
	snprintf(out, cap, "%.12f", r);
	return true;
}


/* the CLI's table writer for type 1 with the one row: emulates fgets(256) / strcspn("#") / strstr over the old file.
 * Returns 0 (written) or -1 (the vendor's failure: "config table … not found" leaves an EMPTY file; "table type: … expect"
 * and "read line too long" still write the head read so far + the row). *why = the failure (NULL on success). */
static int vapd_rewrite(const char *old, u32 len, bool exists, const char *row, strbuf *out, const char **why)
{
	*why = NULL;
	if (!exists) { *why = "table_missing"; return -1; }
	int rc = 0;
	bool typed = false;
	for (u32 p = 0; p < len;) {
		u32 n = 0;                                             /* fgets: up to 255 bytes, through a '\n' */
		while (p + n < len && n < 255) { if (old[p + n++] == '\n') break; }
		const char *line = old + p;
		p += n;
		u32 sl = 0;                                            /* the C string the str* functions see */
		while (sl < n && line[sl]) sl++;
		u32 pos = 0;
		while (pos < sl && line[pos] != '#') pos++;            /* strcspn(line, "#") */
		if (pos == 0) { sb_putn(out, line, sl); continue; }  /* a comment: fputs */
		if (pos >= 127) { *why = "line_too_long"; rc = -1; break; }
		if (typed) break;                                      /* the first data line ends the head */
		char pre[128];
		memcpy(pre, line, pos);
		pre[pos] = 0;
		if (!strstr(pre, "Type=")) break;
		if (!strstr(pre, "VAPD_BD")) { *why = "type_mismatch"; rc = -1; break; }
		sb_putn(out, line, sl);
		typed = true;
	}
	sb_puts(out, row);
	return rc;
}

/* the result of the last gd_render's rebuild (gd_vapd_rebuilt) */
static struct { bool fired; int rc; const char *why; char row[48]; char text[GD_VAPD_TEXT_MAX]; u32 len; bool fits; } g_vapd;

const char *gd_vapd_rebuilt(u32 *len)
{
	if (!g_vapd.fired || !g_vapd.fits) return NULL;
	*len = g_vapd.len;
	return g_vapd.text;
}

static void vapd_legacy(struct ctx *c)
{
	struct gd_tab *t = &c->cfg;
	struct gd_kv *tr = gd_find(t, "temperature_tables.Tref");
	struct gd_kv *bd = gd_find(t, "temperature_tables.VAPD_bd_ref");
	if (!tr || !bd) return;                                     /* a key without a value: the step is skipped */
	struct gd_dec dt, db;
	gd_parse_num(tr->val, &dt);
	gd_parse_num(bd->val, &db);
	if (dt.hex && dt.trailing) {
		msg(&c->sanit, "legacy_vapd_bd_unmodelled", "temperature_tables.Tref", tr->val, NULL);
		return;
	}
	double T = gd_value(&dt);
	if (!(T >= 0.0 && T <= 1000.0)) return;                    /* __gedf2(Tref, 0.0) / __ledf2(Tref, 1000.0): NaN fails */
	u32 ip = (u32)T;                                            /* __fixunsdfsi */
	char v[32];
	if (db.special) {                                           /* uClibc %.3f: "inf" / "-inf"; a NaN prints "nan", unsigned */
		strlcpy(v, db.special == GD_NAN ? "nan" : db.neg ? "-inf" : "inf", sizeof v);
	} else {
		double b = gd_value(&db);
		if ((db.hex && db.trailing) || !(fabs(b) < 1e9)) {
			msg(&c->sanit, "legacy_vapd_bd_unmodelled", "temperature_tables.VAPD_bd_ref", bd->val, NULL);
			return;
		}
		float f = (float)b;                                         /* __truncdfsf2 */
		double q = round(fabs((double)f) * 1000.0);                /* exact: a tie goes away from zero, as uClibc's */
		u32 whole = (u32)(q / 1000.0);                               /* < 1e9; q < 1e12 is an exact integer */
		snprintf(v, sizeof v, "%s%u.%03u", signbit(f) ? "-" : "", whole, (u32)(q - (double)whole * 1000.0));
	}
	g_vapd.fired = true;
	snprintf(g_vapd.row, sizeof g_vapd.row, "%u;%s\n", (unsigned)(ip & 0xffff), v);
	/* the file the CLI rewrites: what the boot's calibration step unpacked (the env archive's member) or the rootfs copy */
	const char *old = NULL;
	u32 olen = 0;
	const struct co_goi_member *m = c->g ? co_goi_find(c->g, "etc/optic/goi_table_vapd_bd.csv") : NULL;
	if (m) { old = (const char *)m->data; olen = m->size; }
	else if (c->in->tab_text[2]) { old = c->in->tab_text[2]; olen = c->in->tab_len[2]; }
	strbuf sb;
	sb_init(&sb, g_vapd.text, sizeof g_vapd.text);
	g_vapd.rc = vapd_rewrite(old, olen, old != NULL, g_vapd.row, &sb, &g_vapd.why);
	g_vapd.fits = sb_ok(&sb);
	g_vapd.len = (u32)sb.len;
	char rowv[48];
	strlcpy(rowv, g_vapd.row, sizeof rowv);
	rowv[strlen(rowv) - 1] = 0;                             /* the row without its newline, for the message */
	if (!g_vapd.fits) {                                       /* a head beyond GD_VAPD_TEXT_MAX: not modelled */
		g_vapd.fired = false;
		msg(&c->sanit, "legacy_vapd_bd_unmodelled", "temperature_tables.VAPD_bd_ref", bd->val, "table_too_long");
		return;
	}
	if (g_vapd.rc) {
		msg(&c->sanit, "legacy_vapd_bd_not_written", "temperature_tables.VAPD_bd_ref", rowv, g_vapd.why);
		return;
	}
	msg(&c->sanit, "legacy_vapd_bd_rebuilt", "temperature_tables.VAPD_bd_ref", rowv, NULL);
	struct gd_kv *sr = gd_find(t, "temperature_tables.VAPD_scal_ref");
	if (!sr) return;
	char sv[GD_VALLEN];
	strlcpy(sv, sr->val, sizeof sv);
	tab_set(t, "temperature_tables.VAPD_scal_ref_low", sv, GD_SRC_CAL);
	tab_set(t, "temperature_tables.VAPD_scal_ref_high", sv, GD_SRC_CAL);
	msg(&c->sanit, "legacy_vapd_scal_copied", "temperature_tables.VAPD_scal_ref_low", sv, "temperature_tables.VAPD_scal_ref");
	msg(&c->sanit, "legacy_vapd_scal_copied", "temperature_tables.VAPD_scal_ref_high", sv, "temperature_tables.VAPD_scal_ref");
}

/* how many changes the vendor's phase 1 counts (its `n`): > 0 = it rewrites goi_config and its phase-2 reload reads the
 * rewritten file. Set by sanitize(); gd_phase1_rewrites() is the last gd_render's. */
static u32 g_p1_changes;
bool gd_phase1_rewrites(void) { return g_p1_changes != 0; }

static void sanitize(struct ctx *c)
{
	struct gd_tab *t = &c->cfg;
	u32 n0 = c->sanit.n;
	const struct gd_kv *ts = gd_find(t, "global.CalibrationTimestamp");
	parse_ocal(ts ? ts->val : NULL, &c->ver);
	c->calibrated = false;
	for (u32 i = 0; i < gd_ncal_markers; i++) c->calibrated |= gd_find(t, gd_cal_markers[i]) != NULL;
	if (!c->calibrated) {
		msg(&c->sanit, "not_calibrated", NULL, NULL, NULL);
	} else {
		for (u32 i = 0; i < ARRAY_LEN(verdef); i++) {
			if (gd_find(t, verdef[i].key)) continue;
			bool apply = c->ver.n < 3 || !(verdef[i].maj < c->ver.v[0] || verdef[i].min < c->ver.v[1] ||
			                               verdef[i].pat < c->ver.v[2]);
			if (!apply) continue;
			tab_set(t, verdef[i].key, verdef[i].val, GD_SRC_BUILTIN);
			if (c->napplied < ARRAY_LEN(c->applied)) strlcpy(c->applied[c->napplied++], verdef[i].key, GD_KEYLEN);
			msg(&c->sanit, "version_default", verdef[i].key, verdef[i].val, NULL);
		}
	}
	vapd_legacy(c);
	for (u32 i = 0; i < ARRAY_LEN(nonzero); i++) {
		const struct gd_kv *kv = gd_find(t, nonzero[i]);
		if (!kv) continue;
		struct gd_dec d;
		gd_parse_num(kv->val, &d);
		if (gd_value(&d) != 0.0) continue;                 /* __eqdf2(v, 0.0) != 0: a NaN stays */
		msg(&c->sanit, "removed_zero", nonzero[i], "0", NULL);
		tab_del(t, nonzero[i]);
	}
	if (!c->in->no_legacy_tref && !gd_find(t, "measurement.V0K_Tref")) {    /* not on a board without it */
		tab_set(t, "measurement.V0K_Tref", "1255", GD_SRC_BUILTIN);
		msg(&c->sanit, "builtin_value", "measurement.V0K_Tref", "1255", NULL);
		struct gd_kv *kv = gd_find(t, "measurement.Tscal_ref");
		struct gd_dec d;
		gd_parse_num(kv ? kv->val : NULL, &d);
		if (kv && gd_value(&d) != 0.0) {                     /* __nedf2(Tscal_ref, 0.0) */
			char nv[GD_VALLEN];
			if (legacy_tscal(&d, nv, sizeof nv)) {
				msg(&c->sanit, "legacy_tscal_rewrite", "measurement.Tscal_ref", nv, kv->val);   /* value = new, detail = old */
				strlcpy(kv->val, nv, sizeof kv->val);
			} else {
				msg(&c->sanit, "legacy_tscal_unmodelled", "measurement.Tscal_ref", kv->val, NULL);
			}
		}
	}
	for (u32 i = 0; i < ARRAY_LEN(int16keys); i++) {
		const struct gd_kv *kv = gd_find(t, int16keys[i]);
		if (!kv) continue;
		struct gd_dec d;
		gd_parse_num(kv->val, &d);
		u32 q;
		bool sat;
		gd_convert(&d, GD_C_S, 1, 1, &q, &sat);
		if ((double)(s16)(u16)q == gd_value(&d)) continue;         /* an exact int16 (a NaN never is) */
		msg(&c->sanit, "removed_not_int16", int16keys[i], kv->val, NULL);
		tab_del(t, int16keys[i]);
	}
	for (u32 i = 0; i < ARRAY_LEN(ocmax); i++) {
		const struct gd_kv *kv = gd_find(t, ocmax[i].key);
		if (!kv) continue;
		struct gd_dec d;
		gd_parse_num(kv->val, &d);
		if (!(gd_value(&d) > (double)ocmax[i].max)) continue;  /* __gtdf2(v, max) > 0: a NaN stays */
		msg(&c->sanit, "removed_over_max", ocmax[i].key, kv->val, NULL);
		tab_del(t, ocmax[i].key);
	}
	static const char *const counted[] = { "version_default", "legacy_vapd_bd_rebuilt", "legacy_vapd_bd_unmodelled",
	                                       "removed_zero", "builtin_value", "removed_not_int16", "removed_over_max" };
	g_p1_changes = 0;
	for (u32 k = n0; k < c->sanit.n; k++)
		for (u32 j = 0; j < ARRAY_LEN(counted); j++)
			if (str_eq(c->sanit.m[k].code, counted[j])) g_p1_changes++;
}

/* =========================================================================== the read sequence (phase 2) */
const char *gd_eff_text(const struct gd_res *res, u32 i)
{
	for (u32 guard = 0; guard < 256; guard++) {
		const struct gd_res *r = &res[i];
		if (r->from == GD_R_KV) return r->kv->val;
		if (r->from != GD_R_PREV || r->prev < 0) return NULL;
		i = (u32)r->prev;
	}
	return NULL;
}

static u32 wire_of(const char *txt, u8 conv, u32 num, u32 den, u32 mask)
{
	struct gd_dec d;
	gd_parse_num(txt, &d);
	u32 q;
	bool sat;
	if (!gd_convert(&d, conv, num, den, &q, &sat)) return 0;
	return q & mask;
}

void gd_run_seq(struct gd_tab *t, struct gd_res *res)
{
	struct { u16 slot; bool valid; s16 src; } slots[8];
	u32 ns = 0;
	s32 los_set = -1, los_clear = -1;
	for (u32 i = 0; i < gd_nseq && i < GD_NRES; i++) {
		const struct gd_read *r = &gd_seq[i];
		u32 s;
		for (s = 0; s < ns && slots[s].slot != r->slot; s++) {}
		if (s == ns && ns < ARRAY_LEN(slots)) { slots[ns].slot = r->slot; slots[ns].valid = false; slots[ns].src = -1; ns++; }
		res[i].from = GD_R_NOTRUN;
		res[i].prev = -1;
		if (r->kind == 'X') { slots[s].valid = false; continue; }
		if (r->kind == 'C' && !(los_set == 0 && los_clear == 0)) continue;
		if (r->kind == 'B' && (i == 0 || res[i - 1].from == GD_R_KV)) continue;
		struct gd_kv *kv = gd_find(t, r->key);
		if (kv) {
			kv->used = true;
			res[i].from = GD_R_KV;
			res[i].kv = kv;
			slots[s].valid = true;
			slots[s].src = (s16)i;
		} else {
			res[i].from = slots[s].valid ? GD_R_PREV : GD_R_UNDEF;
			res[i].prev = slots[s].valid ? slots[s].src : -1;
		}
		if (str_eq(r->key, "bosa.LosThreshold_set") || str_eq(r->key, "bosa.LosThreshold_clear")) {
			const char *tx = gd_eff_text(res, i);
			s32 w = tx ? (s32)wire_of(tx, GD_C_M, 131072, 1, 0xffff) : -1;
			if (str_eq(r->key, "bosa.LosThreshold_set")) los_set = w; else los_clear = w;
		}
	}
}

s32 gd_seq_index(const struct gd_field *f)
{
	for (u32 i = 0; i < gd_nseq; i++)
		if (gd_seq[i].rid == f->rid && gd_seq[i].kind != 'X' && str_eq(gd_seq[i].key, f->id)) return (s32)i;
	return -1;
}

/* ================================================================================================= output */
static const char *wtype_name(u8 w)
{
	static const char *const n[] = { NULL, "u8", "u16", "i16", "u32", "i32", "enum" };
	return w < ARRAY_LEN(n) ? n[w] : NULL;
}

static const char *conv_name(const struct gd_field *f, char *buf, u32 cap)
{
	switch (f->conv) {
	case GD_C_TEXT: return "text";
	case GD_C_U: return "trunc";
	case GD_C_S: return "trunc_signed";
	case GD_C_F: return "float_to_table_code";
	case GD_C_M: snprintf(buf, cap, f->den == 1 ? "x%u trunc" : "x%u/%u trunc", f->num, f->den); return buf;
	case GD_C_R: snprintf(buf, cap, "x%u round", f->num); return buf;
	case GD_C_RS: snprintf(buf, cap, "x%u round_signed", f->num); return buf;
	}
	return "?";
}

static const char *src_name(u8 s)
{
	return s == GD_SRC_CAL ? "calibration" : s == GD_SRC_DEFAULT ? "default" : s == GD_SRC_BUILTIN ? "builtin" : "missing";
}

static void put_field(strbuf *sb, struct ctx *c, const struct gd_field *f)
{
	bool fi = true;
	sb_putc(sb, '{');
	jstr(sb, &fi, "id", f->id);
	const char *dot = strchr(f->id, '.');
	char sec[32];
	if (dot) { strlcpy(sec, f->id, (u32)(dot - f->id) + 1 < sizeof sec ? (u32)(dot - f->id) + 1 : sizeof sec); }
	else strlcpy(sec, "goi_age", sizeof sec);
	jstr(sb, &fi, "section", sec);
	jstr(sb, &fi, "key", dot ? dot + 1 : f->id);
	jstr(sb, &fi, "unit", f->unit);
	const char *txt = NULL;
	const char *from = "missing";
	const char *prev_key = NULL;
	if (f->conv == GD_C_TEXT) {
		const struct gd_kv *kv = gd_find(c->t, f->id);
		if (kv) { txt = kv->val; from = src_name(kv->src); }
	} else {
		s32 i = gd_seq_index(f);
		if (i >= 0) {
			const struct gd_res *r = &c->res[i];
			if (r->from == GD_R_KV) { txt = r->kv->val; from = src_name(r->kv->src); }
			else if (r->from == GD_R_PREV) {
				txt = gd_eff_text(c->res, (u32)i);
				from = "previous";
				for (s32 j = r->prev; j >= 0;) {                  /* the read that actually produced the value */
					if (c->res[j].from == GD_R_KV) { prev_key = gd_seq[j].key; break; }
					j = c->res[j].prev;
				}
			} else if (r->from == GD_R_UNDEF) from = "undefined";
			else from = "not_read";
		}
	}
	jstr(sb, &fi, "from", from);
	if (prev_key) jstr(sb, &fi, "previous_of", prev_key);
	jstr(sb, &fi, "raw", txt);
	struct gd_dec d;
	gd_parse_num(txt, &d);
	jk(sb, &fi, "value");
	if (!txt) sb_puts(sb, "null");
	else if (f->conv == GD_C_TEXT) omng_json_str(sb, txt);
	else if (d.ok) put_dec(sb, &d);
	else sb_puts(sb, "null");
	if (txt && f->conv != GD_C_TEXT && (!d.ok || d.trailing)) {
		jstr(sb, &fi, "parse", d.special == GD_INF ? "infinity" : d.special == GD_NAN ? "nan" :
		                       d.ok ? "strtod_prefix" : "not_a_number");
	}
	char cb[40];
	jstr(sb, &fi, "conversion", conv_name(f, cb, sizeof cb));
	jk(sb, &fi, "wire");
	if (f->conv == GD_C_TEXT || f->conv == GD_C_F || !f->wstruct) {
		sb_puts(sb, "null");
	} else {
		bool fw = true;
		sb_putc(sb, '{');
		jstr(sb, &fw, "struct", f->wstruct);
		jstr(sb, &fw, "field", f->wfield);
		jnum(sb, &fw, "offset", f->woff);
		jstr(sb, &fw, "type", wtype_name(f->wtype));
		jk(sb, &fw, "value");
		u32 q = 0;
		bool sat = false, okc = false;
		if (txt) okc = gd_convert(&d, f->conv, f->num, f->den, &q, &sat);
		if (txt && okc) {
			q &= f->mask;
			if (str_eq(f->id, "measurement.V0K_Tref") && (q - 1u) >= 3300u) q = 1200;
			if (f->wtype == GD_W_I16) sb_printf(sb, "%d", (int)(s16)(u16)q);
			else if (f->wtype == GD_W_I32 && f->mask == 0xffffffffu) sb_printf(sb, "%d", (int)(s32)q);
			else sb_printf(sb, "%u", q);
			if (sat) jbool(sb, &fw, "saturated", true);
		} else {
			sb_puts(sb, "null");
		}
		sb_putc(sb, '}');
	}
	if (c->in->field_extra) c->in->field_extra(sb, f);
	if (f->note) jstr(sb, &fi, "note", f->note);
	sb_putc(sb, '}');
}

/* --------------------------------------------------------------------------------------------- the tables */
static const struct {
	const char *name, *member, *type;
	u32 cols;
	const char *col[4], *unit[4];
} tabs[5] = {
	{ "laser_ref", "etc/optic/goi_table_laser_ref.csv", "LASER_REF", 4, { "temp", "ith", "se", "age" }, { "K", "mA", "uW/mA", "s" } },
	{ "laser_ref_base", "etc/optic/goi_table_laser_ref_base.csv", "LASER_REF", 4, { "temp", "ith", "se", "age" }, { "K", "mA", "uW/mA", "s" } },
	{ "vapd_bd", "etc/optic/goi_table_vapd_bd.csv", "VAPD_BD", 2, { "temp", "vbr" }, { "K", "V" } },
	{ "rssi1490_corr", "etc/optic/goi_table_rssi1490_corr.csv", "RSSI_1490_CORR", 2, { "temp", "factor" }, { "K", "-" } },
	{ "text_corr", "etc/optic/goi_table_text_corr.csv", "TEMP_EXT_CORR", 2, { "nominal", "corrected" }, { "K", "K" } },
};

static void put_table(strbuf *sb, struct ctx *c, u32 ti)
{
	const char *text = NULL;
	u32 len = 0;
	const char *from = "missing";
	const struct co_goi_member *m = c->g ? co_goi_find(c->g, tabs[ti].member) : NULL;
	if (m) { text = (const char *)m->data; len = m->size; from = c->members_src; }
	else if (c->in->tab_text[ti]) { text = c->in->tab_text[ti]; len = c->in->tab_len[ti]; from = "rootfs"; }
	/* the legacy Tref + VAPD_bd_ref rebuild (vapd_legacy): config_apply reads the REBUILT file, so do the rows here */
	bool rebuilt = ti == 2 && g_vapd.fired;
	if (rebuilt) { text = g_vapd.text; len = g_vapd.len; }
	bool fi = true;
	sb_putc(sb, '{');
	jstr(sb, &fi, "file", tabs[ti].member);
	jstr(sb, &fi, "from", from);
	if (rebuilt) {
		bool fr = true;
		jk(sb, &fi, "rebuilt");
		sb_putc(sb, '{');
		jstr(sb, &fr, "by", "temperature_tables.Tref+VAPD_bd_ref");
		jbool(sb, &fr, "written", g_vapd.rc == 0);
		jstr(sb, &fr, "why", g_vapd.why);
		jk(sb, &fr, "text");
		omng_json_strn(sb, g_vapd.text, g_vapd.len);
		sb_putc(sb, '}');
	}
	jstr(sb, &fi, "expect_type", tabs[ti].type);
	jk(sb, &fi, "columns");
	sb_putc(sb, '[');
	for (u32 k = 0; k < tabs[ti].cols; k++) {
		if (k) sb_putc(sb, ',');
		bool fc = true;
		sb_putc(sb, '{');
		jstr(sb, &fc, "name", tabs[ti].col[k]);
		jstr(sb, &fc, "unit", tabs[ti].unit[k]);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	char type[48] = "";
	u32 rows = 0, bad = 0;
	jk(sb, &fi, "rows");
	sb_putc(sb, '[');
	for (u32 p = 0; text && p < len;) {
		u32 a = p;
		while (p < len && text[p] != '\n') p++;
		u32 b = p;
		if (p < len) p++;
		while (b > a && (text[b - 1] == '\r' || is_ws(text[b - 1]))) b--;
		while (a < b && is_ws(text[a])) a++;
		if (a == b || text[a] == '#') continue;
		if (b - a >= 5 && !memcmp(text + a, "Type=", 5)) {
			u32 e = a + 5;
			while (e < b && text[e] != ';') e++;
			u32 n = e - a - 5 < sizeof type - 1 ? e - a - 5 : sizeof type - 1;
			memcpy(type, text + a + 5, n);
			type[n] = 0;
			continue;
		}
		char cell[64];
		struct gd_dec v[4];
		u32 nv = 0;
		for (u32 q = a; q <= b && nv < 4;) {
			u32 e = q;
			while (e < b && text[e] != ';') e++;
			u32 n = e - q < sizeof cell - 1 ? e - q : sizeof cell - 1;
			memcpy(cell, text + q, n);
			cell[n] = 0;
			gd_parse_num(cell, &v[nv]);
			if (!v[nv].ok) break;                       /* sscanf "%f;…" stops at the first non-number */
			nv++;
			q = e + 1;
		}
		if (nv < tabs[ti].cols) { bad++; continue; }   /* "read problem in: %s (%d)" */
		if (rows++) sb_putc(sb, ',');
		sb_putc(sb, '[');
		for (u32 k = 0; k < tabs[ti].cols; k++) {
			if (k) sb_putc(sb, ',');
			put_dec(sb, &v[k]);
		}
		sb_putc(sb, ']');
	}
	sb_putc(sb, ']');
	jstr(sb, &fi, "type", text ? type : NULL);
	jbool(sb, &fi, "type_ok", text && str_eq(type, tabs[ti].type));
	jnum(sb, &fi, "bad_rows", bad);
	sb_putc(sb, '}');
}

/* ------------------------------------------------------------------------------ /proc/driver/optic/temptable */
/* a "%2d.%02d"-style token at *pp as a JSON number; returns false (and emits null) when there is none */
static bool tok_num(strbuf *sb, const char **pp, const char *end)
{
	const char *p = *pp;
	while (p < end && *p == ' ') p++;
	const char *a = p;
	if (p < end && *p == '-') p++;
	while (p < end && ((*p >= '0' && *p <= '9') || *p == '.')) p++;
	*pp = p;
	char t[32];
	u32 n = (u32)(p - a) < sizeof t - 1 ? (u32)(p - a) : sizeof t - 1;
	memcpy(t, a, n);
	t[n] = 0;
	struct gd_dec d;
	gd_parse_num(t, &d);
	if (!n || !d.ok || d.trailing) { sb_puts(sb, "null"); return false; }
	put_dec(sb, &d);
	return true;
}
static void skip_to(const char **pp, const char *end, char ch)
{
	const char *p = *pp;
	while (p < end && *p != ch) p++;
	*pp = p < end ? p + 1 : end;
}
static const char *find_in(const char *a, const char *end, const char *needle)
{
	u32 n = (u32)strlen(needle);
	for (const char *p = a; p + n <= end; p++)
		if (!memcmp(p, needle, n)) return p;
	return NULL;
}

static void put_temptable(strbuf *sb, const char *text, u32 len)
{
	sb_putc(sb, '[');
	u32 rows = 0;
	const char *end = text + len;
	for (const char *p = text; p < end;) {
		const char *l1 = p;
		while (p < end && *p != '\n') p++;
		const char *e1 = p;
		if (p < end) p++;
		u32 t = 0, nd = 0;
		const char *q = l1;
		while (q < e1 && *q >= '0' && *q <= '9') t = t * 10 + (u32)(*q++ - '0'), nd++;
		if (!nd || q + 1 >= e1 || q[0] != 'K' || q[1] != ':') continue;
		const char *l2 = p;
		while (p < end && *p != '\n') p++;
		const char *e2 = p;
		if (p < end) p++;
		const char *l3 = p;
		while (p < end && *p != '\n') p++;
		const char *e3 = p;
		if (p < end) p++;
		if (rows++) sb_putc(sb, ',');
		bool fi = true;
		sb_putc(sb, '{');
		jnum(sb, &fi, "t", t);
		const char *x = find_in(l1, e1, "]:");
		x = x ? x + 2 : e1;
		/* three "bias/mod" pairs: "%2d.%02d/%2d.%02d" each */
		strbuf ib, im;
		char ibb[160], imb[160];
		sb_init(&ib, ibb, sizeof ibb);
		sb_init(&im, imb, sizeof imb);
		const char *y = x;
		for (u32 k = 0; k < 3; k++) {
			if (k) { sb_putc(&ib, ','); sb_putc(&im, ','); }
			tok_num(&ib, &y, e1);
			while (y < e1 && *y == ' ') y++;
			if (y < e1 && *y == '/') y++;
			tok_num(&im, &y, e1);
		}
		jk(sb, &fi, "ibias");
		sb_putc(sb, '[');
		sb_puts(sb, sb_str(&ib));
		sb_putc(sb, ']');
		jk(sb, &fi, "imod");
		sb_putc(sb, '[');
		sb_puts(sb, sb_str(&im));
		sb_putc(sb, ']');
		const char *qq = find_in(l1, e1, "(");
		jk(sb, &fi, "q_ibiasimod");
		if (qq) { qq++; tok_num(sb, &qq, e1); } else sb_puts(sb, "null");
		/* line 2 */
		const char *z = find_in(l2, e2, "age:");
		z = z ? z + 4 : e2;
		bool na = find_in(z, e2, "not available") != NULL;
		if (na) {
			jk(sb, &fi, "vapd"); sb_puts(sb, "null");
			jk(sb, &fi, "sat"); sb_puts(sb, "null");
			jk(sb, &fi, "q_vapd"); sb_puts(sb, "null");
			z = find_in(z, e2, "available") + 9;
		} else {
			jk(sb, &fi, "vapd"); tok_num(sb, &z, e2);
			skip_to(&z, e2, '/');
			jk(sb, &fi, "sat"); tok_num(sb, &z, e2);
			skip_to(&z, e2, '(');
			jk(sb, &fi, "q_vapd"); tok_num(sb, &z, e2);
			skip_to(&z, e2, ')');
		}
		jk(sb, &fi, "ith"); tok_num(sb, &z, e2);
		skip_to(&z, e2, '/');
		jk(sb, &fi, "se"); tok_num(sb, &z, e2);
		skip_to(&z, e2, '(');
		jk(sb, &fi, "q_laserref"); tok_num(sb, &z, e2);
		skip_to(&z, e2, ')');
		u32 hms[3] = { 0, 0, 0 }, nh = 0;
		for (; nh < 3; nh++) {
			while (z < e2 && (*z == ' ' || *z == ':')) z++;
			if (z >= e2 || *z < '0' || *z > '9') break;
			while (z < e2 && *z >= '0' && *z <= '9') hms[nh] = hms[nh] * 10 + (u32)(*z++ - '0');
		}
		jk(sb, &fi, "age_s");
		if (nh == 3) sb_printf(sb, "%u", hms[0] * 3600 + hms[1] * 60 + hms[2]); else sb_puts(sb, "null");
		/* line 3 */
		const char *w = find_in(l3, e3, "factor:");
		w = w ? w + 7 : e3;
		jk(sb, &fi, "rx1490_factor"); tok_num(sb, &w, e3);
		skip_to(&w, e3, '(');
		jk(sb, &fi, "q_rx1490"); tok_num(sb, &w, e3);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

static struct gd_tab n_cfg, n_def, n_ovl;          /* goi_config alone, goi_defaults alone, the overlay alone */

static void norm_refuse(struct gd_norm *p, const char *why, const char *key)
{
	p->verdict = GD_NORM_REFUSED;
	p->why = why;
	strlcpy(p->why_key, key ? key : "", sizeof p->why_key);
	p->n = 0;
}

/* a file the CLI's own reader sees exactly as gd_load models it: no NUL (fgets/sscanf stop there), no line fgets(512)
 * would split (511 bytes before the newline), every line a comment, blank, section or option */
static const char *text_doubt(const char *t, u32 len, const struct gd_tab *tab)
{
	u32 col = 0;
	for (u32 i = 0; i < len; i++) {
		if (!t[i]) return "nul_byte";
		if (t[i] == '\n') { col = 0; continue; }
		if (++col >= 511) return "long_line";
	}
	if (tab->ignored_lines) return "unparsed_line";
	if (tab->n >= GD_MAX_KEYS) return "too_many_keys";
	return NULL;
}

/* the int16 the CLI sends for a power target (GD_C_S, mask 0xffff, seh) — plausible only as 1..32767 from a plain
 * positive decimal: anything else could reach the driver as 0 / negative / wrapped, which calc_ibiasimod refuses */
static bool p_wire(const char *txt, s32 *w)
{
	struct gd_dec d;
	gd_parse_num(txt, &d);
	if (!d.ok || d.trailing || d.hex || d.neg) return false;
	u32 q;
	bool sat;
	if (!gd_convert(&d, GD_C_S, 1, 1, &q, &sat) || sat || q < 1 || q > 32767) return false;
	*w = (s32)q;
	return true;
}

void gd_norm(const char *cfg, u32 cfg_len, const char *def, u32 def_len, struct gd_norm *p, char *out, u32 cap,
             u32 *out_len)
{
	memset(p, 0, sizeof *p);
	p->verdict = GD_NORM_NOTHING;
	if (out_len) *out_len = 0;
	memset(&n_cfg, 0, sizeof n_cfg);
	memset(&n_def, 0, sizeof n_def);
	if (!cfg) { norm_refuse(p, "no_goi_config", NULL); return; }
	if (!def) { norm_refuse(p, "no_goi_defaults", NULL); return; }
	gd_load(&n_cfg, cfg, cfg_len, GD_SRC_CAL);
	gd_load(&n_def, def, def_len, GD_SRC_DEFAULT);
	const char *w = text_doubt(cfg, cfg_len, &n_cfg);
	if (w) { norm_refuse(p, w, "goi_config"); return; }
	w = text_doubt(def, def_len, &n_def);
	if (w) { norm_refuse(p, w, "goi_defaults"); return; }

	bool touched[3] = { false, false, false };
	for (u32 pl = 0; pl < 3; pl++) {
		for (u32 k = 0; k < 2; k++) {
			char tp[32], tr[32];
			snprintf(tp, sizeof tp, "transmit_power.P%u_%u", k, pl);
			snprintf(tr, sizeof tr, "transmitter.P%u_%u", k, pl);
			if (gd_find(&n_cfg, tp)) continue;                  /* the calibration already says it where the CLI looks */
			const struct gd_kv *src = gd_find(&n_cfg, tr);
			if (!src) continue;
			s32 wv;
			if (!p_wire(src->val, &wv)) { norm_refuse(p, "value_not_plausible", tr); return; }
			strlcpy(p->key[p->n], tp, sizeof p->key[0]);
			strlcpy(p->val[p->n], src->val, sizeof p->val[0]);
			p->n++;
			touched[pl] = true;
		}
	}
	if (!p->n) return;
	for (u32 pl = 0; pl < 3; pl++) {
		if (!touched[pl]) continue;
		s32 v[2];
		for (u32 k = 0; k < 2; k++) {
			char tp[32];
			snprintf(tp, sizeof tp, "transmit_power.P%u_%u", k, pl);
			const char *txt = NULL;
			for (u32 i = 0; i < p->n && !txt; i++) if (str_eq(p->key[i], tp)) txt = p->val[i];
			if (!txt) { const struct gd_kv *kv = gd_find(&n_cfg, tp); if (kv) txt = kv->val; }
			if (!txt) { const struct gd_kv *kv = gd_find(&n_def, tp); if (kv) txt = kv->val; }
			if (!txt) { norm_refuse(p, "pair_incomplete", tp); return; }
			if (!p_wire(txt, &v[k])) { norm_refuse(p, "value_not_plausible", tp); return; }
		}
		if (v[0] >= v[1]) {
			char tp[32];
			snprintf(tp, sizeof tp, "transmit_power.P0_%u", pl);
			norm_refuse(p, "p0_not_below_p1", tp);
			return;
		}
	}
	static char scratch[64 * 1024];                /* plan-only callers (goi_decode's model) still get the re-read check */
	if (!out) { out = scratch; cap = sizeof scratch; }
	strbuf sb;
	sb_init(&sb, out, cap);
	sb_putn(&sb, def, def_len);
	if (def_len && def[def_len - 1] != '\n') sb_putc(&sb, '\n');
	sb_puts(&sb, "\n# omng goi_normalise: this unit's calibration stores these power targets under\n"
	                "# 'transmitter', where optic config_apply never looks. A copy of goi_defaults for one config_apply run;\n"
	                "# goi_config and the U-Boot environment are unchanged.\n"
	                "config goi 'transmit_power'\n");
	for (u32 i = 0; i < p->n; i++)
		sb_printf(&sb, "\toption %s '%s'\n", p->key[i] + sizeof "transmit_power." - 1, p->val[i]);
	if (!sb_ok(&sb)) { norm_refuse(p, "overlay_too_big", NULL); return; }
	/* re-read the overlay with the CLI's parser: every goi_defaults key keeps its value, the planned keys hold the
	 * calibration's text, nothing else appears, and the merged view (overlay, then goi_config) reads them */
	memset(&n_ovl, 0, sizeof n_ovl);
	gd_load(&n_ovl, sb.buf, sb.len, GD_SRC_DEFAULT);
	if (text_doubt(sb.buf, sb.len, &n_ovl)) { norm_refuse(p, "overlay_check", NULL); return; }
	u32 extra = 0;
	for (u32 i = 0; i < n_ovl.n; i++) {
		const struct gd_kv *o = &n_ovl.kv[i];
		const char *planned = NULL;
		for (u32 j = 0; j < p->n && !planned; j++) if (str_eq(p->key[j], o->key)) planned = p->val[j];
		if (planned) {
			if (!str_eq(o->val, planned)) { norm_refuse(p, "overlay_check", o->key); return; }
			if (!gd_find(&n_def, o->key)) extra++;
			continue;
		}
		const struct gd_kv *d = gd_find(&n_def, o->key);
		if (!d || !str_eq(d->val, o->val)) { norm_refuse(p, "overlay_check", o->key); return; }
	}
	if (n_ovl.n != n_def.n + extra) { norm_refuse(p, "overlay_check", NULL); return; }
	for (u32 j = 0; j < p->n; j++)
		if (gd_find(&n_cfg, p->key[j]) || !gd_find(&n_ovl, p->key[j])) { norm_refuse(p, "overlay_check", p->key[j]); return; }
	p->verdict = GD_NORM_ADD;
	if (out_len) *out_len = sb.len;
}

/* ================================================================================================ render */
int gd_render(const struct gd_in *in, struct arena *a, struct co_goi *g, struct gd_tab *t, strbuf *out)
{
	static struct ctx C;                       /* ~70 KiB: static, not on the stack */
	struct ctx *c = &C;
	memset(c, 0, sizeof *c);
	memset(&g_vapd, 0, sizeof g_vapd);
	c->in = in;
	c->t = t;
	memset(t, 0, sizeof *t);
	c->g = NULL;
	c->members_src = str_eq(in->source, "rootfs") ? "rootfs" : !in->value && in->archive ? in->source : "env";

	/* 1. the calibration archive */
	char why_b[256];
	strbuf why;
	sb_init(&why, why_b, sizeof why_b);
	bool have_cfg = false;
	const char *cfg_text = NULL;
	u32 cfg_len = 0;
	if (in->value) {
		if (co_goi_unpack(g, in->value, &why) == 0) {
			c->g = g;
			const struct co_goi_member *m = co_goi_find(g, CO_GOI_REQUIRED);
			gd_load(&c->cfg, (const char *)m->data, m->size, GD_SRC_CAL);
			cfg_text = (const char *)m->data;
			cfg_len = m->size;
			have_cfg = true;
			/* config_onu's import rules: a value they refuse can still be decoded, but say so */
			static struct co_goi strict;
			char wb[256];
			strbuf w;
			sb_init(&w, wb, sizeof wb);
			if (co_goi_parse(&strict, in->value, NULL, 0, a, &w))
				msg(&c->warn, "import_refused_by_config_onu", NULL, NULL, sb_str(&w));
		} else {
			msg(&c->err, "value_undecodable", NULL, NULL, sb_str(&why));
		}
	} else if (in->archive && co_goi_find(in->archive, CO_GOI_REQUIRED)) {
		c->g = in->archive;
		const struct co_goi_member *m = co_goi_find(c->g, CO_GOI_REQUIRED);
		gd_load(&c->cfg, (const char *)m->data, m->size, GD_SRC_CAL);
		cfg_text = (const char *)m->data;
		cfg_len = m->size;
		have_cfg = true;
	} else if (str_eq(in->source, "record")) {
		msg(&c->err, "no_record_calibration", NULL, NULL, in->record_why);
	} else if (in->cfg_text) {
		gd_load(&c->cfg, in->cfg_text, in->cfg_len, GD_SRC_CAL);
		cfg_text = in->cfg_text;
		cfg_len = in->cfg_len;
		have_cfg = true;
	} else {
		msg(&c->err, str_eq(in->source, "rootfs") ? "no_rootfs_goi_config" : "no_env_goi_config", NULL, NULL, NULL);
	}
	if (c->cfg.ignored_lines) {
		char n[12];
		snprintf(n, sizeof n, "%u", c->cfg.ignored_lines);
		msg(&c->warn, "ignored_lines", NULL, n, NULL);
	}

	/* 2. phase 1: the sanitizer on goi_config alone */
	sanitize(c);

	/* 3. phase 2: goi_defaults, then the sanitized goi_config over it */
	if (in->def_text) {
		gd_load(&c->def, in->def_text, in->def_len, GD_SRC_DEFAULT);
		gd_load(t, in->def_text, in->def_len, GD_SRC_DEFAULT);
	} else {
		msg(&c->warn, "no_defaults", NULL, NULL, NULL);
	}
	static struct gd_norm norm;
	memset(&norm, 0, sizeof norm);
	if (in->normaliser && have_cfg) {
		gd_norm(cfg_text, cfg_len, in->def_text, in->def_len, &norm, NULL, 0, NULL);
		for (u32 i = 0; norm.verdict == GD_NORM_ADD && i < norm.n; i++) tab_set(t, norm.key[i], norm.val[i], GD_SRC_CAL);
	}
	for (u32 i = 0; i < c->cfg.n; i++) tab_set(t, c->cfg.kv[i].key, c->cfg.kv[i].val, c->cfg.kv[i].src);
	{
		const char *at = NULL;
		u32 al = 0;
		const struct co_goi_member *m = c->g ? co_goi_find(c->g, "etc/optic/goi_age") : NULL;
		if (m) { at = (const char *)m->data; al = m->size; } else if (in->age_text) { at = in->age_text; al = in->age_len; }
		char v[32];
		u32 n = 0;
		while (at && n < al && n < 31 && at[n] != '\n') { v[n] = at[n]; n++; }
		v[n] = 0;
		if (!n) msg(&c->warn, "no_laser_age", "LaserAge", "0", NULL);
		tab_set(t, "LaserAge", n ? v : "0", n ? GD_SRC_CAL : GD_SRC_BUILTIN);
	}
	for (u32 i = 0; i < ARRAY_LEN(migrate); i++) {
		struct gd_kv *nk = gd_find(t, migrate[i][0]), *o = gd_find(t, migrate[i][1]);
		if (nk && !(in->dcdc_old_place && nk->src == GD_SRC_DEFAULT && o && o->src == GD_SRC_CAL)) continue;
		if (!o) continue;
		char v[GD_VALLEN];
		u8 src = o->src;
		strlcpy(v, o->val, sizeof v);
		tab_del(t, migrate[i][1]);
		tab_set(t, migrate[i][0], v, src);
		msg(&c->sanit, "migrated", migrate[i][0], v, migrate[i][1]);
	}
	if (!gd_find(t, "dcdc_apd.VAPD_enable")) {
		tab_set(t, "dcdc_apd.VAPD_enable", "1", GD_SRC_BUILTIN);
		msg(&c->sanit, "builtin_value", "dcdc_apd.VAPD_enable", "1", NULL);
	}
	gd_run_seq(c->t, c->res);
	/* a transmitter.* value the copy hands to the CLI is no longer "stored but never read" */
	for (u32 i = 0; norm.verdict == GD_NORM_ADD && i < norm.n; i++) {
		char tr[40];
		snprintf(tr, sizeof tr, "transmitter.%s", norm.key[i] + sizeof "transmit_power." - 1);
		struct gd_kv *kv = gd_find(t, tr);
		if (kv) kv->used = true;
	}

	/* ---- the document ---- */
	bool f0 = true;
	sb_putc(out, '{');
	jstr(out, &f0, "schema", "goi_decode/1");
	jstr(out, &f0, "tool", "goi_decode");
	jk(out, &f0, "source");
	{
		bool fs = true;
		sb_putc(out, '{');
		jstr(out, &fs, "kind", in->source);
		jbool(out, &fs, "value_present", in->value_present);
		if (in->value) jnum(out, &fs, "length", (s64)strlen(in->value));
		jk(out, &fs, "members");
		sb_putc(out, '[');
		for (u32 i = 0; c->g && i < c->g->n; i++) {
			if (i) sb_putc(out, ',');
			bool fm = true;
			sb_putc(out, '{');
			jstr(out, &fm, "name", c->g->m[i].name);
			jnum(out, &fm, "size", c->g->m[i].size);
			sb_putc(out, '}');
		}
		sb_putc(out, ']');
		jbool(out, &fs, "goi_config", have_cfg);
		jstr(out, &fs, "defaults", in->def_text ? in->def_path : NULL);
		sb_putc(out, '}');
	}
	jk(out, &f0, "calibration");
	{
		bool fc = true;
		sb_putc(out, '{');
		const struct gd_kv *ts = gd_find(&c->cfg, "global.CalibrationTimestamp");
		jstr(out, &fc, "timestamp", ts ? ts->val : NULL);
		jk(out, &fc, "ocal_version");
		if (c->ver.n == 3) sb_printf(out, "[%u,%u,%u]", c->ver.v[0], c->ver.v[1], c->ver.v[2]); else sb_puts(out, "null");
		jbool(out, &fc, "calibrated", c->calibrated);
		u32 nk = 0;
		for (u32 i = 0; i < c->cfg.n; i++) nk += c->cfg.kv[i].src == GD_SRC_CAL;
		jnum(out, &fc, "keys", nk);                               /* options of goi_config itself */
		const struct gd_kv *age = gd_find(t, "LaserAge");
		struct gd_dec d;
		gd_parse_num(age ? age->val : NULL, &d);
		jk(out, &fc, "laser_age_s");
		if (d.ok) put_dec(out, &d); else sb_puts(out, "null");
		jk(out, &fc, "version_defaults");
		sb_putc(out, '[');
		for (u32 i = 0; i < c->napplied; i++) { if (i) sb_putc(out, ','); omng_json_str(out, c->applied[i]); }
		sb_putc(out, ']');
		put_msgs(out, &fc, "stock_rewrites", &c->sanit);
		sb_putc(out, '}');
	}
	/* the normaliser's plan: installed = this rootfs's bring-up calls it (goi_decode.c: /etc/init.d/gpon, or an older optic.sh); verdict nothing | added | refused */
	jk(out, &f0, "normaliser");
	{
		bool fn = true;
		sb_putc(out, '{');
		jbool(out, &fn, "installed", in->normaliser);
		jstr(out, &fn, "verdict", !in->normaliser || !have_cfg ? NULL : norm.verdict == GD_NORM_ADD ? "added" :
		     norm.verdict == GD_NORM_REFUSED ? "refused" : "nothing");
		jk(out, &fn, "added");
		sb_putc(out, '[');
		for (u32 i = 0; norm.verdict == GD_NORM_ADD && i < norm.n; i++) { if (i) sb_putc(out, ','); omng_json_str(out, norm.key[i]); }
		sb_putc(out, ']');
		if (norm.verdict == GD_NORM_REFUSED) {
			jstr(out, &fn, "refused", norm.why);
			if (norm.why_key[0]) jstr(out, &fn, "refused_key", norm.why_key);
		}
		sb_putc(out, '}');
	}
	jk(out, &f0, "fields");
	sb_putc(out, '[');
	for (u32 i = 0; i < gd_nfields; i++) {
		if (i) sb_putc(out, ',');
		put_field(out, c, &gd_fields[i]);
	}
	sb_putc(out, ']');
	/* keys of the calibration the CLI never reads (exact section.key) */
	jk(out, &f0, "ignored");
	sb_putc(out, '[');
	{
		u32 n = 0;
		for (u32 i = 0; i < t->n; i++) {
			const struct gd_kv *kv = &t->kv[i];
			if (kv->used || kv->src != GD_SRC_CAL || str_eq(kv->key, "global.CalibrationTimestamp") ||
			    str_eq(kv->key, "temperature_tables.Tref") || str_eq(kv->key, "temperature_tables.VAPD_bd_ref"))
				continue;
			if (n++) sb_putc(out, ',');
			bool fg = true;
			sb_putc(out, '{');
			jstr(out, &fg, "key", kv->key);
			jstr(out, &fg, "raw", kv->val);
			const char *dot = strchr(kv->key, '.');
			const char *dym = NULL;
			for (u32 j = 0; dot && j < gd_nfields && !dym; j++) {
				const char *fd = strchr(gd_fields[j].id, '.');
				if (fd && str_eq(fd, dot)) dym = gd_fields[j].id;
			}
			jstr(out, &fg, "read_as", dym);
			jstr(out, &fg, "reason", dym ? "other_section" : "never_read");
			sb_putc(out, '}');
		}
	}
	sb_putc(out, ']');
	/* keys goi_defaults defines that the CLI never reads */
	jk(out, &f0, "defaults_unread");
	sb_putc(out, '[');
	{
		u32 n = 0;
		for (u32 i = 0; i < c->def.n; i++) {
			const struct gd_kv *kv = gd_find(t, c->def.kv[i].key);
			if (kv && kv->used) continue;
			if (n++) sb_putc(out, ',');
			omng_json_str(out, c->def.kv[i].key);
		}
	}
	sb_putc(out, ']');
	jk(out, &f0, "tables");
	sb_putc(out, '{');
	for (u32 i = 0; i < ARRAY_LEN(tabs); i++) {
		if (i) sb_putc(out, ',');
		omng_json_key(out, tabs[i].name);
		put_table(out, c, i);
	}
	sb_putc(out, '}');
	/* the receiver thresholds the driver uses: the goi part (LOS set/clear, overload, report floor) */
	jk(out, &f0, "rx");
	{
		static const struct { const char *name, *id; u32 num, den, mask; } rx[] = {
			{ "los_set", "bosa.LosThreshold_set", 131072, 1, 0xffff },
			{ "los_clear", "bosa.LosThreshold_clear", 131072, 1, 0xffff },
			{ "overload", "bosa.RxOverloadThreshold", 131072, 1, 0xffffffffu },
			{ "report_min", "ranges.Power_Measure_Min", 131072, 1000, 0xffff },
		};
		u32 q[4];
		bool have[4];
		for (u32 k = 0; k < 4; k++) {
			const struct gd_field *f = NULL;
			for (u32 j = 0; j < gd_nfields && !f; j++) if (str_eq(gd_fields[j].id, rx[k].id)) f = &gd_fields[j];
			s32 si = f ? gd_seq_index(f) : -1;
			const char *tx = si >= 0 ? gd_eff_text(c->res, (u32)si) : NULL;
			have[k] = tx != NULL;
			q[k] = tx ? wire_of(tx, GD_C_M, rx[k].num, rx[k].den, rx[k].mask) : 0;
		}
		for (u32 i = 0; i < gd_nseq; i++) {
			if (gd_seq[i].kind != 'C' || c->res[i].from == GD_R_NOTRUN) continue;
			const char *tx = gd_eff_text(c->res, i);
			q[0] = q[1] = tx ? wire_of(tx, GD_C_M, 131072, 1, 0xffff) : 0;
		}
		bool fr = true;
		sb_putc(out, '{');
		for (u32 k = 0; k < 4; k++) {
			jk(out, &fr, rx[k].name);
			if (!have[k]) { sb_puts(out, "null"); continue; }
			sb_printf(out, "{\"q17\":%u,\"nw\":%llu}", q[k], (unsigned long long)q17_nw(q[k]));
		}
		sb_putc(out, '}');
	}
	/* the driver's own view: its per-Kelvin table and its receiver configuration */
	jk(out, &f0, "live");
	{
		bool fl = true;
		sb_putc(out, '{');
		jk(out, &fl, "temptable");
		if (in->proc_text) {
			bool ft = true;
			sb_putc(out, '{');
			jstr(out, &ft, "file", "/proc/driver/optic/temptable");
			jk(out, &ft, "rows");
			put_temptable(out, in->proc_text, in->proc_len);
			sb_putc(out, '}');
		} else {
			sb_puts(out, "null");
		}
		jk(out, &fl, "rx_cfg");
		if (in->rx_valid) {
			const u8 *b = in->rx;
			u32 dz = (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
			u32 ls = (u32)b[6] << 8 | b[7], lc = (u32)b[8] << 8 | b[9];
			u32 ov = (u32)b[10] << 24 | (u32)b[11] << 16 | (u32)b[12] << 8 | b[13];
			u32 ph = (u32)b[14] << 24 | (u32)b[15] << 16 | (u32)b[16] << 8 | b[17];
			u32 pw = (u32)b[18] << 24 | (u32)b[19] << 16 | (u32)b[20] << 8 | b[21];
			bool fx = true;
			sb_putc(out, '{');
			jstr(out, &fx, "from", "0x4016cf01");
			jnum(out, &fx, "dead_zone_elimination", dz);
			jnum(out, &fx, "lol_threshold_set", b[4]);
			jnum(out, &fx, "lol_threshold_clear", b[5]);
			sb_printf(out, ",\"los_set\":{\"q17\":%u,\"nw\":%llu}", ls, (unsigned long long)q17_nw(ls));
			sb_printf(out, ",\"los_clear\":{\"q17\":%u,\"nw\":%llu}", lc, (unsigned long long)q17_nw(lc));
			sb_printf(out, ",\"overload\":{\"q17\":%u,\"nw\":%llu}", ov, (unsigned long long)q17_nw(ov));
			sb_printf(out, ",\"power_high\":{\"q17\":%u,\"nw\":%llu}", ph, (unsigned long long)q17_nw(ph));
			sb_printf(out, ",\"power_low\":{\"q17\":%u,\"nw\":%llu}", pw, (unsigned long long)q17_nw(pw));
			sb_putc(out, '}');
		} else if (in->rx_err) {
			sb_printf(out, "{\"error\":%d}", (int)in->rx_err);
		} else {
			sb_puts(out, "null");
		}
		sb_putc(out, '}');
	}
	put_msgs(out, &f0, "warnings", &c->warn);
	put_msgs(out, &f0, "errors", &c->err);
	sb_puts(out, "}\n");
	return sb_ok(out) ? 0 : -ENOBUFS;
}
