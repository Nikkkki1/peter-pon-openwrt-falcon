/* SPDX-License-Identifier: GPL-2.0-only */
/* co_goi.c — see co_goi.h. */
#include "co_goi.h"
#include "co_inflate.h"
#include "co_pure.h"
#include "str/str.h"
#include "arena/arena.h"
#include "ucf/ucf.h"
#include <string.h>
#include <stdio.h>

static const char *const builtin_allow[] = {
	"etc/optic/goi_table_laser_ref_base.csv", "etc/optic/goi_table_laser_ref.csv", "etc/optic/goi_table_vapd_bd.csv",
	"etc/optic/goi_age", "etc/config/goi_config",
};

u32 co_goi_allowlist(const char *text, size_t len, char *buf, size_t bufcap, const char **names, u32 max)
{
	u32 n = 0;
	if (!text) {
		for (u32 i = 0; i < ARRAY_LEN(builtin_allow) && n < max; i++) names[n++] = builtin_allow[i];
		return n;
	}
	size_t used = 0, l;
	for (const char *p = co_next_line(text, len, NULL, &l); p && n < max; p = co_next_line(text, len, p, &l)) {
		size_t a = 0;
		while (a < l && (p[a] == ' ' || p[a] == '\t')) a++;
		while (l > a && (p[l - 1] == ' ' || p[l - 1] == '\t' || p[l - 1] == '\r')) l--;
		if (a == l || p[a] == '#') continue;
		if (p[a] == '/') a++;                           /* goi_store_uboot.sh tests /$i and tars $i */
		if (used + (l - a) + 1 > bufcap) break;
		memcpy(buf + used, p + a, l - a);
		buf[used + (l - a)] = 0;
		names[n++] = buf + used;
		used += l - a + 1;
	}
	return n;
}

bool co_is_number(const char *s, size_t n)
{
	size_t i = 0;
	if (i < n && (s[i] == '+' || s[i] == '-')) i++;
	if (i + 1 < n && s[i] == '0' && (s[i + 1] | 0x20) == 'x') {
		i += 2;
		size_t d = 0;
		while (i < n && ((s[i] >= '0' && s[i] <= '9') || ((s[i] | 0x20) >= 'a' && (s[i] | 0x20) <= 'f'))) i++, d++;
		return d > 0 && i == n;
	}
	size_t d = 0;
	while (i < n && s[i] >= '0' && s[i] <= '9') i++, d++;
	if (i < n && s[i] == '.') {
		i++;
		while (i < n && s[i] >= '0' && s[i] <= '9') i++, d++;
	}
	if (!d) return false;
	if (i < n && (s[i] | 0x20) == 'e') {
		i++;
		if (i < n && (s[i] == '+' || s[i] == '-')) i++;
		size_t e = 0;
		while (i < n && s[i] >= '0' && s[i] <= '9') i++, e++;
		if (!e) return false;
	}
	return i == n;
}

static int b64v(char c)
{
	if (c >= 'A' && c <= 'Z') return c - 'A';
	if (c >= 'a' && c <= 'z') return c - 'a' + 26;
	if (c >= '0' && c <= '9') return c - '0' + 52;
	if (c == '+') return 62;
	if (c == '/') return 63;
	return -1;
}

/* the uuencode -m body: lines separated by '@', each 4..76 characters, a multiple of 4, base64 alphabet, '='
 * padding only at the end of the LAST line */
static int decode_body(struct co_goi *g, const char *b, size_t n, strbuf *why)
{
	u32 out = 0, line = 0;
	size_t i = 0;
	bool padded = false;
	while (i < n) {
		size_t j = i;
		while (j < n && b[j] != '@') j++;
		size_t ll = j - i;
		line++;
		if (padded) { sb_printf(why, "base64 line %u follows the padded last line", line); return -1; }
		if (ll == 0 || ll > 76 || ll % 4) {
			sb_printf(why, "base64 line %u has %u characters (need 4..76, a multiple of 4)", line, (u32)ll);
			return -1;
		}
		for (size_t k = i; k < j; k += 4) {
			int v[4], pad = 0;
			for (int q = 0; q < 4; q++) {
				char c = b[k + q];
				if (c == '=') {
					v[q] = 0;
					pad++;
					continue;
				}
				if (pad) { sb_printf(why, "base64 line %u: data after '='", line); return -1; }
				v[q] = b64v(c);
				if (v[q] < 0) { sb_printf(why, "base64 line %u: byte 0x%02x is not base64", line, (u8)c); return -1; }
			}
			if (pad > 2) { sb_printf(why, "base64 line %u: too much padding", line); return -1; }
			if (pad && k + 4 != j) { sb_printf(why, "base64 line %u: padding before the end", line); return -1; }
			u32 w = (u32)v[0] << 18 | (u32)v[1] << 12 | (u32)v[2] << 6 | (u32)v[3];
			u32 nb = 3 - (u32)pad;
			if (out + nb > sizeof g->gz) { sb_puts(why, "compressed data too large"); return -1; }
			for (u32 q = 0; q < nb; q++) g->gz[out++] = (u8)(w >> (16 - 8 * q));
			if (pad) padded = true;
		}
		i = j + 1;
		if (j == n) break;
	}
	g->gzlen = out;
	return 0;
}

static u32 octal(const u8 *p, u32 n, bool *ok)
{
	u32 v = 0, i = 0;
	*ok = false;
	while (i < n && p[i] == ' ') i++;
	u32 d = 0;
	for (; i < n && p[i] >= '0' && p[i] <= '7'; i++, d++) {
		if (v > 0x1fffffff) return 0;
		v = v * 8 + (p[i] - '0');
	}
	for (; i < n; i++)
		if (p[i] != ' ' && p[i] != 0) return 0;
	*ok = d > 0;
	return v;
}

static bool zero_block(const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (p[i]) return false;
	return true;
}

static bool safe_name(const char *s)
{
	if (!*s || *s == '/') return false;
	const char *c = s;
	for (;;) {
		const char *e = strchr(c, '/');
		size_t l = e ? (size_t)(e - c) : strlen(c);
		if (l == 0 || (l == 1 && c[0] == '.') || (l == 2 && c[0] == '.' && c[1] == '.')) return false;
		if (!e) return true;
		c = e + 1;
	}
}

static bool ends_with(const char *s, const char *suf)
{
	size_t a = strlen(s), b = strlen(suf);
	return a >= b && !memcmp(s + a - b, suf, b);
}

const struct co_goi_member *co_goi_find(const struct co_goi *g, const char *name)
{
	for (u32 i = 0; i < g->n; i++)
		if (str_eq(g->m[i].name, name)) return &g->m[i];
	return NULL;
}

/* the member of that name in m[0..n) (NULL: none) */
static const struct co_goi_member *find_in(const struct co_goi_member *m, u32 n, const char *name)
{
	for (u32 i = 0; i < n; i++)
		if (str_eq(m[i].name, name)) return &m[i];
	return NULL;
}

int co_tar_walk(const u8 *tar, u32 tarlen, struct co_goi_member *mm, u32 max, u32 *nout, u32 member_max, u32 flags,
		const char *const *allow, u32 nallow, strbuf *why)
{
	u32 off = 0;
	*nout = 0;
	for (;;) {
		if (off + 512 > tarlen) { sb_puts(why, "tar: no end-of-archive marker"); return -1; }
		const u8 *h = tar + off;
		if (zero_block(h, 512)) {
			if (tarlen - off < 1024 || !zero_block(h + 512, 512)) {
				sb_puts(why, "tar: incomplete end-of-archive marker");
				return -1;
			}
			if (!zero_block(h, tarlen - off)) { sb_puts(why, "tar: data after the end-of-archive marker"); return -1; }
			return 0;
		}
		bool ok;
		u32 stored = octal(h + 148, 8, &ok);
		u32 sum = 0;
		for (u32 i = 0; i < 512; i++) sum += (i >= 148 && i < 156) ? 0x20 : h[i];
		if (!ok || stored != sum) { sb_printf(why, "tar: bad header checksum at block %u", off / 512); return -1; }
		bool posix = !memcmp(h + 257, "ustar\0", 6);
		bool gnu = !memcmp(h + 257, "ustar  \0", 8);
		if (!posix && !gnu) { sb_printf(why, "tar: unknown header format at block %u", off / 512); return -1; }
		bool dir = (flags & CO_TAR_SKIP_DIRS) && h[156] == '5';      /* a directory: never counted, never taken */
		if (!dir && *nout == max) { sb_puts(why, "tar: too many members"); return -1; }
		struct co_goi_member mb, *m = &mb;                 /* the name is formed here; a taken member is copied to mm[] */
		strbuf nb;
		sb_init(&nb, m->name, sizeof m->name);
		const char *fname = (const char *)h;
		u32 flen = (u32)strnlen(fname, 100);
		u32 plen = (u32)strnlen((const char *)h + 345, 155);
		if (plen) {
			sb_putn(&nb, h + 345, plen);
			if (h[345 + plen - 1] != '/') sb_putc(&nb, '/');
			while (flen && *fname == '/') fname++, flen--;
		}
		sb_putn(&nb, fname, flen);
		const char *nm = m->name;
		while (nm[0] == '.' && nm[1] == '/') nm += 2;        /* "./etc/…" == "etc/…" */
		if (nm != m->name) memmove(m->name, nm, strlen(nm) + 1);
		if (dir) {                                     /* "egis/": a directory names itself with a trailing '/' */
			u32 l = (u32)strlen(m->name);
			while (l > 1 && m->name[l - 1] == '/') m->name[--l] = 0;
		}
		if (!sb_ok(&nb) || !safe_name(m->name)) { sb_printf(why, "tar: unsafe member name '%s'", m->name); return -1; }
		if (dir) {                                     /* no data, nothing taken, nothing created (co_goirec) */
			u32 dsz = octal(h + 124, 12, &ok);
			if (!ok || dsz) { sb_printf(why, "tar: directory '%s' has a size", m->name); return -1; }
			off += 512;
			continue;
		}
		if (h[156] != '0' && h[156] != 0) {
			sb_printf(why, "tar: member '%s' is not a regular file (type '%c')", m->name, h[156] >= 32 && h[156] < 127 ? h[156] : '?');
			return -1;
		}
		if (h[124] & 0x80) { sb_printf(why, "tar: member '%s' has a base-256 size", m->name); return -1; }
		u32 size = octal(h + 124, 12, &ok);
		if (!ok || size > member_max) { sb_printf(why, "tar: member '%s' has a bad or too large size", m->name); return -1; }
		u32 span = (size + 511) & ~511u;
		if (tarlen - off - 512 < span) { sb_printf(why, "tar: member '%s' is truncated", m->name); return -1; }
		bool allowed = !allow;                          /* NULL: any safe name (parsing the CURRENT value) */
		for (u32 i = 0; allow && i < nallow && !allowed; i++) allowed = str_eq(allow[i], m->name);
		if (!allowed) { sb_printf(why, "tar: member '%s' is not listed in /etc/goiupgrade.conf", m->name); return -1; }
		if (find_in(mm, *nout, m->name)) { sb_printf(why, "tar: member '%s' appears twice", m->name); return -1; }
		m->data = h + 512;
		m->size = size;
		mm[(*nout)++] = mb;
		off += 512 + span;
	}
}

static int parse_tar(struct co_goi *g, const char *const *allow, u32 nallow, strbuf *why)
{
	return co_tar_walk(g->tar, g->tarlen, g->m, CO_GOI_MAX_MEMBERS, &g->n, CO_GOI_MEMBER_MAX, 0, allow, nallow, why);
}

/* CSV table: '#' comments, one "Type=" line, data rows of ';'-separated numbers (empty cells allowed). */
static int check_csv(const struct co_goi_member *m, strbuf *why)
{
	const char *t = (const char *)m->data;
	size_t l;
	u32 ln = 0;
	for (const char *p = co_next_line(t, m->size, NULL, &l); p; p = co_next_line(t, m->size, p, &l)) {
		ln++;
		if (l && p[l - 1] == '\r') l--;
		if (!l || p[0] == '#' || (l >= 5 && !memcmp(p, "Type=", 5))) continue;
		u32 nums = 0;
		for (size_t i = 0; i <= l;) {
			size_t j = i;
			while (j < l && p[j] != ';') j++;
			size_t a = i, b = j;
			while (a < b && (p[a] == ' ' || p[a] == '\t')) a++;
			while (b > a && (p[b - 1] == ' ' || p[b - 1] == '\t')) b--;
			if (b > a) {
				if (!co_is_number(p + a, b - a)) {
					sb_printf(why, "table %s line %u: a cell is not a number", m->name, ln);
					return -1;
				}
				nums++;
			}
			i = j + 1;
		}
		if (!nums) { sb_printf(why, "table %s line %u: no number", m->name, ln); return -1; }
	}
	return 0;
}

static bool csv_type(const struct co_goi_member *m, const char **tp, size_t *tl)
{
	const char *t = (const char *)m->data;
	size_t l;
	for (const char *p = co_next_line(t, m->size, NULL, &l); p; p = co_next_line(t, m->size, p, &l)) {
		if (l && p[l - 1] == '\r') l--;
		if (l >= 5 && !memcmp(p, "Type=", 5)) {
			*tp = p;
			*tl = l;
			return true;
		}
	}
	return false;
}

static bool is_uci_member(const char *name) { return str_startswith(name, "etc/config/"); }

static int parse_uci(const struct co_goi_member *m, struct arena *a, ucf_pkg *p, strbuf *why)
{
	const char *base = strrchr(m->name, '/') + 1;
	char pkg[64];
	strlcpy(pkg, base, sizeof pkg);
	if (!ucf_valid_package(pkg) || ucf_init(p, a, pkg)) { sb_printf(why, "%s: bad package name", m->name); return -1; }
	for (u32 i = 0; i < m->size; i++)
		if (!m->data[i]) { sb_printf(why, "%s: NUL byte", m->name); return -1; }
	int r = ucf_parse(p, (const char *)m->data, m->size);
	if (r) {
		sb_printf(why, "%s line %d: %s", m->name, p->err_line, p->err ? p->err : "parse error");
		return -1;
	}
	return 0;
}

int co_goi_parse(struct co_goi *g, const char *value, const char *const *allow, u32 nallow, struct arena *scratch,
		 strbuf *why)
{
	size_t len = strlen(value), pl = sizeof CO_GOI_PREFIX - 1, sl = sizeof CO_GOI_SUFFIX - 1;
	g->gzlen = g->tarlen = g->n = 0;
	if (len < CO_GOI_VALUE_MIN || len > CO_GOI_VALUE_MAX) {
		sb_printf(why, "size %u outside the known range %u..%u", (u32)len, CO_GOI_VALUE_MIN, CO_GOI_VALUE_MAX);
		return -1;
	}
	if (!str_startswith(value, CO_GOI_PREFIX)) { sb_puts(why, "does not start with \"" CO_GOI_PREFIX "\""); return -1; }
	if (memcmp(value + len - sl, CO_GOI_SUFFIX, sl)) { sb_puts(why, "does not end with \"" CO_GOI_SUFFIX "\""); return -1; }
	/* body = value[pl .. len - sl): "L1@L2@…@Lk" (the suffix supplies the '@' after Lk) */
	if (decode_body(g, value + pl, len - sl - pl, why)) return -1;
	long n = co_gunzip(g->gz, g->gzlen, g->tar, sizeof g->tar);
	if (n < 0) { sb_printf(why, "gzip: %s", co_inflate_strerror(n)); return -1; }
	g->tarlen = (u32)n;
	if (parse_tar(g, allow, nallow, why)) return -1;
	if (!co_goi_find(g, CO_GOI_REQUIRED)) { sb_puts(why, "no " CO_GOI_REQUIRED " in the archive"); return -1; }
	for (u32 i = 0; i < g->n; i++) {
		const struct co_goi_member *m = &g->m[i];
		if (ends_with(m->name, ".csv")) {
			if (check_csv(m, why)) return -1;
		} else if (is_uci_member(m->name)) {
			u32 mark = arena_mark(scratch);
			ucf_pkg p;
			int r = parse_uci(m, scratch, &p, why);
			arena_rewind(scratch, mark);
			if (r) return -1;
		} else if (ends_with(m->name, "/goi_age")) {
			size_t sz = m->size;
			while (sz && (m->data[sz - 1] == '\n' || m->data[sz - 1] == '\r')) sz--;
			bool num = sz > 0;
			for (size_t k = 0; k < sz; k++) num = num && m->data[k] >= '0' && m->data[k] <= '9';
			if (!num) { sb_printf(why, "%s: not an integer", m->name); return -1; }
		}
	}
	return 0;
}

/* the archive alone — envelope, base64, gunzip, tar with safe names, the required member —
 * WITHOUT the size range and the content rules of co_goi_parse (a decoder shows what is there; `update` keeps refusing). */
int co_goi_unpack(struct co_goi *g, const char *value, strbuf *why)
{
	size_t len = strlen(value), pl = sizeof CO_GOI_PREFIX - 1, sl = sizeof CO_GOI_SUFFIX - 1;
	g->gzlen = g->tarlen = g->n = 0;
	if (len < pl + sl || len > CO_GOI_VALUE_MAX) { sb_printf(why, "size %u is not a calibration", (u32)len); return -1; }
	if (!str_startswith(value, CO_GOI_PREFIX)) { sb_puts(why, "does not start with \"" CO_GOI_PREFIX "\""); return -1; }
	if (memcmp(value + len - sl, CO_GOI_SUFFIX, sl)) { sb_puts(why, "does not end with \"" CO_GOI_SUFFIX "\""); return -1; }
	if (decode_body(g, value + pl, len - sl - pl, why)) return -1;
	long n = co_gunzip(g->gz, g->gzlen, g->tar, sizeof g->tar);
	if (n < 0) { sb_printf(why, "gzip: %s", co_inflate_strerror(n)); return -1; }
	g->tarlen = (u32)n;
	if (parse_tar(g, NULL, 0, why)) return -1;
	if (!co_goi_find(g, CO_GOI_REQUIRED)) { sb_puts(why, "no " CO_GOI_REQUIRED " in the archive"); return -1; }
	return 0;
}

/* the key of a section: its name, or @type[idx] for an anonymous one */
static void sec_key(const ucf_pkg *p, const ucf_sec *s, char *out, size_t cap)
{
	if (!s->anonymous) { strlcpy(out, s->name, cap); return; }
	u32 idx = 0;
	for (const ucf_sec *t = p->secs; t && t != s; t = t->next)
		if (str_eq(t->type, s->type)) idx++;
	snprintf(out, cap, "@%s[%u]", s->type, idx);
}

static bool opt_numeric(const ucf_opt *o)
{
	if (!o->vals) return false;
	for (const ucf_val *v = o->vals; v; v = v->next)
		if (!co_is_number(v->v, strlen(v->v))) return false;
	return true;
}

static int compare_uci(const struct co_goi_member *cm, const struct co_goi_member *nm, struct arena *a, strbuf *why)
{
	ucf_pkg cp, np;
	if (parse_uci(cm, a, &cp, why)) {
		/* the CURRENT file does not parse: it defines no keys (the caller logs that it could not be parsed) */
		sb_reset(why);
		return 0;
	}
	if (parse_uci(nm, a, &np, why)) return -1;
	for (const ucf_sec *s = cp.secs; s; s = s->next) {
		char key[96];
		sec_key(&cp, s, key, sizeof key);
		const ucf_sec *t = ucf_find_sec(&np, key);
		if (!t || !str_eq(t->type, s->type)) {
			sb_printf(why, "%s: section '%s' is missing", nm->name, key);
			return -1;
		}
		for (const ucf_opt *o = s->opts; o; o = o->next) {
			const ucf_opt *q = ucf_find_opt(t, o->name);
			if (!q) { sb_printf(why, "%s: option %s.%s is missing", nm->name, key, o->name); return -1; }
			if (opt_numeric(o) && !opt_numeric(q)) {
				sb_printf(why, "%s: option %s.%s is not a number", nm->name, key, o->name);
				return -1;
			}
		}
	}
	return 0;
}

int co_goi_compare(const struct co_goi *cur, const struct co_goi *neu, struct arena *scratch, strbuf *why)
{
	for (u32 i = 0; i < cur->n; i++) {
		const struct co_goi_member *cm = &cur->m[i];
		const struct co_goi_member *nm = co_goi_find(neu, cm->name);
		if (!nm) { sb_printf(why, "member %s is missing", cm->name); return -1; }
		if (ends_with(cm->name, ".csv")) {
			const char *ct, *nt;
			size_t cl, nl;
			if (csv_type(cm, &ct, &cl) && (!csv_type(nm, &nt, &nl) || cl != nl || memcmp(ct, nt, cl))) {
				sb_printf(why, "table %s: its Type= line differs", cm->name);
				return -1;
			}
		} else if (is_uci_member(cm->name)) {
			u32 mark = arena_mark(scratch);
			int r = compare_uci(cm, nm, scratch, why);
			arena_rewind(scratch, mark);
			if (r) return -1;
		}
	}
	return 0;
}
