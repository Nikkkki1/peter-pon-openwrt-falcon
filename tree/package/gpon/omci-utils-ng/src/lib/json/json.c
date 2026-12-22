/* SPDX-License-Identifier: GPL-2.0-only */
#include "json/json.h"
#include <string.h>

static const char *ws(const char *p, const char *end)
{
	while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
	return p;
}

/* the end of the string starting at p ('"'), or NULL */
static const char *str_end(const char *p, const char *end)
{
	for (p++; p < end; p++) {
		if (*p == '\\') { p++; continue; }
		if (*p == '"') return p + 1;
	}
	return NULL;
}

/* the end of the value starting at p (no leading blank), or NULL; depth-bounded */
static const char *val_end(const char *p, const char *end, int depth)
{
	if (p >= end || depth > 64) return NULL;
	if (*p == '"') return str_end(p, end);
	if (*p == '{' || *p == '[') {
		char close = *p == '{' ? '}' : ']';
		bool obj = *p == '{';
		p = ws(p + 1, end);
		if (p < end && *p == close) return p + 1;
		for (;;) {
			if (obj) {
				if (p >= end || *p != '"') return NULL;
				p = str_end(p, end);
				if (!p) return NULL;
				p = ws(p, end);
				if (p >= end || *p != ':') return NULL;
				p = ws(p + 1, end);
			}
			p = val_end(p, end, depth + 1);
			if (!p) return NULL;
			p = ws(p, end);
			if (p >= end) return NULL;
			if (*p == close) return p + 1;
			if (*p != ',') return NULL;
			p = ws(p + 1, end);
		}
	}
	const char *s = p;
	while (p < end && (*p == '-' || *p == '+' || *p == '.' || (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') ||
			   (*p >= 'A' && *p <= 'Z')))
		p++;
	if (p == s) return NULL;
	return p;
}

struct jv jv_at(const char *p, const char *end)
{
	struct jv v = { NULL, 0 };
	p = ws(p, end);
	const char *e = val_end(p, end, 0);
	if (e) { v.p = p; v.n = (u32)(e - p); }
	return v;
}

bool jit_start(struct jv v, struct jit *it)
{
	if (!v.n || (v.p[0] != '{' && v.p[0] != '[')) return false;
	it->obj = v.p[0] == '{';
	it->p = v.p + 1;
	it->end = v.p + v.n - 1;              /* the closing bracket */
	it->first = true;
	return true;
}

bool jit_next(struct jit *it, struct jv *key, struct jv *val)
{
	const char *p = ws(it->p, it->end);
	if (p >= it->end) return false;
	if (!it->first) {
		if (*p != ',') return false;
		p = ws(p + 1, it->end);
	}
	it->first = false;
	if (it->obj) {
		if (p >= it->end || *p != '"') return false;
		const char *e = str_end(p, it->end);
		if (!e) return false;
		if (key) { key->p = p; key->n = (u32)(e - p); }
		p = ws(e, it->end);
		if (p >= it->end || *p != ':') return false;
		p = ws(p + 1, it->end);
	} else if (key) {
		key->p = NULL;
		key->n = 0;
	}
	const char *e = val_end(p, it->end, 1);
	if (!e) return false;
	if (val) { val->p = p; val->n = (u32)(e - p); }
	it->p = e;
	return true;
}

u32 jv_count(struct jv arr)
{
	struct jit it;
	u32 n = 0;
	if (!jit_start(arr, &it)) return 0;
	while (jit_next(&it, NULL, NULL)) n++;
	return n;
}

static bool key_is(struct jv k, const char *s, u32 n)
{
	/* keys with escapes are never looked up by path: compare the raw text */
	return k.n == n + 2 && !memcmp(k.p + 1, s, n);
}

bool jv_get(struct jv doc, const char *path, struct jv *out)
{
	struct jv cur = doc;
	const char *s = path;
	if (!cur.n) return false;
	while (*s) {
		const char *dot = strchr(s, '.');
		u32 n = dot ? (u32)(dot - s) : (u32)strlen(s);
		struct jit it;
		struct jv k, v;
		bool found = false;
		if (!jit_start(cur, &it)) return false;
		if (it.obj) {
			while (jit_next(&it, &k, &v))
				if (key_is(k, s, n)) { cur = v; found = true; break; }
		} else {
			u32 idx = 0, want = 0;
			for (u32 i = 0; i < n; i++) {
				if (s[i] < '0' || s[i] > '9') return false;
				want = want * 10u + (u32)(s[i] - '0');
			}
			while (jit_next(&it, NULL, &v)) {
				if (idx++ == want) { cur = v; found = true; break; }
			}
		}
		if (!found) return false;
		s += n;
		if (*s == '.') s++;
	}
	*out = cur;
	return true;
}

bool jv_is_null(struct jv v)
{
	return v.n == 4 && !memcmp(v.p, "null", 4);
}

bool jv_is(struct jv v, char c)
{
	if (!v.n) return false;
	if (c == '0') return v.p[0] == '-' || (v.p[0] >= '0' && v.p[0] <= '9');
	return v.p[0] == c;
}

static int hexv(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

u32 jv_esc_utf8(const char *p, const char *end, char b[4], u32 *used)
{
	u32 cp = 0, lo = 0;
	if (end - p < 4)
		return 0;
	for (int k = 0; k < 4; k++) {
		int h = hexv(p[k]);
		if (h < 0)
			return 0;
		cp = cp * 16u + (u32)h;
	}
	*used = 4;
	if (cp >= 0xdc00u && cp <= 0xdfffu)
		return 0;   /* a low surrogate alone */
	if (cp >= 0xd800u && cp <= 0xdbffu) {   /* a high surrogate: one character with the low one that must follow */
		if (end - p < 10 || p[4] != '\\' || p[5] != 'u')
			return 0;
		for (int k = 6; k < 10; k++) {
			int h = hexv(p[k]);
			if (h < 0)
				return 0;
			lo = lo * 16u + (u32)h;
		}
		if (lo < 0xdc00u || lo > 0xdfffu)
			return 0;
		cp = 0x10000u + ((cp - 0xd800u) << 10) + (lo - 0xdc00u);
		*used = 10;
	}
	if (cp < 0x80u) {
		b[0] = (char)cp;
		return 1;
	}
	if (cp < 0x800u) {
		b[0] = (char)(0xc0u | cp >> 6);
		b[1] = (char)(0x80u | (cp & 0x3fu));
		return 2;
	}
	if (cp < 0x10000u) {
		b[0] = (char)(0xe0u | cp >> 12);
		b[1] = (char)(0x80u | ((cp >> 6) & 0x3fu));
		b[2] = (char)(0x80u | (cp & 0x3fu));
		return 3;
	}
	b[0] = (char)(0xf0u | cp >> 18);
	b[1] = (char)(0x80u | ((cp >> 12) & 0x3fu));
	b[2] = (char)(0x80u | ((cp >> 6) & 0x3fu));
	b[3] = (char)(0x80u | (cp & 0x3fu));
	return 4;
}

bool jv_str(struct jv v, char *out, u32 cap)
{
	u32 o = 0;
	if (!cap || v.n < 2 || v.p[0] != '"') return false;
	for (u32 i = 1; i + 1 < v.n; i++) {
		char c = v.p[i];
		if (c == '\\' && i + 2 < v.n) {
			char e = v.p[++i];
			switch (e) {
			case 'n': c = '\n'; break;
			case 't': c = '\t'; break;
			case 'r': c = '\r'; break;
			case 'b': c = '\b'; break;
			case 'f': c = '\f'; break;
			case 'u': {
				char b[4];
				u32 used = 0, nb = jv_esc_utf8(v.p + i + 1, v.p + v.n - 1, b, &used);
				if (!nb || o + nb >= cap) goto cut;
				memcpy(out + o, b, nb);
				o += nb;
				i += used;
				continue;
			}
			default: c = e; break;
			}
		}
		if (o + 1 >= cap) goto cut;
		out[o++] = c;
	}
	out[o] = 0;
	return true;
cut:
	out[o] = 0;   /* what fit, terminated: a caller that ignores false never reads past the buffer */
	return false;
}

long jv_bytes(struct jv v, u8 *out, u32 cap)
{
	u32 o = 0;
	if (v.n < 2 || v.p[0] != '"') return -1;
	for (u32 i = 1; i + 1 < v.n; i++) {
		u8 c = (u8)v.p[i];
		u32 b = c;
		if (c == '\\') {
			char e;
			if (i + 2 >= v.n) return -1;
			e = v.p[++i];
			if (e == 'u') {
				b = 0;
				if (i + 5 >= v.n) return -1;
				for (int k = 1; k <= 4; k++) {
					int h = hexv(v.p[i + (u32)k]);
					if (h < 0) return -1;
					b = b * 16u + (u32)h;
				}
				i += 4;
			} else {
				b = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : (u8)e;
			}
		} else if (c >= 0x80u) {
			u8 d = i + 2 < v.n ? (u8)v.p[i + 1] : 0;
			if ((c != 0xc2u && c != 0xc3u) || (d & 0xc0u) != 0x80u) return -1;   /* a character at or above U+0100 */
			b = (u32)(c & 0x1fu) << 6 | (d & 0x3fu);
			i++;
		}
		if (b > 0xffu || o >= cap)
			return -1;
		out[o++] = (u8)b;
	}
	return (long)o;
}

bool jv_s64(struct jv v, s64 *x)
{
	u64 r = 0;
	u32 i = 0;
	bool neg = false;
	if (!v.n) return false;
	if (v.p[0] == '-') { neg = true; i = 1; }
	u64 lim = neg ? (u64)INT64_MAX + 1u : (u64)INT64_MAX;
	if (i >= v.n || v.p[i] < '0' || v.p[i] > '9') return false;
	for (; i < v.n && v.p[i] >= '0' && v.p[i] <= '9'; i++) {
		u32 d = (u32)(v.p[i] - '0');
		if (r > (lim - d) / 10u) return false;
		r = r * 10u + d;
	}
	if (i < v.n && v.p[i] == '.') {
		u32 s = ++i;
		while (i < v.n && v.p[i] >= '0' && v.p[i] <= '9') i++;
		if (i == s) return false;
	}
	if (i < v.n && (v.p[i] == 'e' || v.p[i] == 'E')) {
		i++;
		if (i < v.n && (v.p[i] == '+' || v.p[i] == '-')) i++;
		u32 s = i;
		while (i < v.n && v.p[i] >= '0' && v.p[i] <= '9') i++;
		if (i == s) return false;
	}
	if (i != v.n) return false;
	*x = neg ? (r ? -(s64)(r - 1u) - 1 : 0) : (s64)r;
	return true;
}

bool jv_bool(struct jv v, bool *b)
{
	if (v.n == 4 && !memcmp(v.p, "true", 4)) { *b = true; return true; }
	if (v.n == 5 && !memcmp(v.p, "false", 5)) { *b = false; return true; }
	return false;
}

s64 jv_get_s64(struct jv doc, const char *path, s64 def)
{
	struct jv v;
	s64 x;
	return jv_get(doc, path, &v) && jv_s64(v, &x) ? x : def;
}

bool jv_get_str(struct jv doc, const char *path, char *out, u32 cap)
{
	struct jv v;
	if (cap) out[0] = 0;
	return jv_get(doc, path, &v) && jv_str(v, out, cap);
}

void jv_put(strbuf *sb, struct jv v)
{
	if (v.n) sb_putn(sb, v.p, v.n);
	else sb_puts(sb, "null");
}

static int sx_hex4(const char *p, const char *end)
{
	if (end - p < 4) return -1;
	int v = 0;
	for (int i = 0; i < 4; i++) {
		int h = hexv(p[i]);
		if (h < 0) return -1;
		v = v << 4 | h;
	}
	return v;
}

static const char *sx_str(const char *p, const char *end)
{
	for (p++; p < end;) {
		u8 c = (u8)*p;
		if (c == '"') return p + 1;
		if (c < 0x20) return NULL;
		if (c == '\\') {
			if (++p >= end) return NULL;
			if (*p && strchr("\"\\/bfnrt", *p)) { p++; continue; }
			if (*p != 'u') return NULL;
			int u = sx_hex4(p + 1, end);
			if (u < 0) return NULL;
			p += 5;
			if (u >= 0xdc00 && u <= 0xdfff) return NULL;               /* a low surrogate alone */
			if (u >= 0xd800 && u <= 0xdbff) {                          /* a high one: its low must follow */
				if (end - p < 6 || p[0] != '\\' || p[1] != 'u') return NULL;
				int l = sx_hex4(p + 2, end);
				if (l < 0xdc00 || l > 0xdfff) return NULL;
				p += 6;
			}
			continue;
		}
		if (c < 0x80) { p++; continue; }
		u32 need, cp;
		if (c >= 0xc2 && c <= 0xdf) { need = 1; cp = c & 0x1fu; }
		else if (c >= 0xe0 && c <= 0xef) { need = 2; cp = c & 0x0fu; }
		else if (c >= 0xf0 && c <= 0xf4) { need = 3; cp = c & 0x07u; }
		else return NULL;
		if (end - p <= (long)need) return NULL;
		for (u32 k = 1; k <= need; k++) {
			u8 d = (u8)p[k];
			if ((d & 0xc0) != 0x80) return NULL;
			cp = cp << 6 | (d & 0x3fu);
		}
		if ((need == 2 && cp < 0x800) || (need == 3 && (cp < 0x10000 || cp > 0x10ffff)) || (cp >= 0xd800 && cp <= 0xdfff))
			return NULL;
		p += need + 1;
	}
	return NULL;
}

static const char *sx_num(const char *p, const char *end)
{
	if (p < end && *p == '-') p++;
	if (p >= end) return NULL;
	if (*p == '0') p++;
	else if (*p >= '1' && *p <= '9') while (p < end && *p >= '0' && *p <= '9') p++;
	else return NULL;
	if (p < end && *p == '.') {
		const char *s = ++p;
		while (p < end && *p >= '0' && *p <= '9') p++;
		if (p == s) return NULL;
	}
	if (p < end && (*p == 'e' || *p == 'E')) {
		p++;
		if (p < end && (*p == '+' || *p == '-')) p++;
		const char *s = p;
		while (p < end && *p >= '0' && *p <= '9') p++;
		if (p == s) return NULL;
	}
	return p;
}

static const char *sx_val(const char *p, const char *end, u32 depth, u32 maxdepth)
{
	if (p >= end) return NULL;
	if (*p == '"') return sx_str(p, end);
	if (*p == '{' || *p == '[') {
		if (depth + 1 > maxdepth) return NULL;
		char close = *p == '{' ? '}' : ']';
		bool obj = *p == '{';
		p = ws(p + 1, end);
		if (p < end && *p == close) return p + 1;
		for (;;) {
			if (obj) {
				if (p >= end || *p != '"' || !(p = sx_str(p, end))) return NULL;
				p = ws(p, end);
				if (p >= end || *p != ':') return NULL;
				p = ws(p + 1, end);
			}
			if (!(p = sx_val(p, end, depth + 1, maxdepth))) return NULL;
			p = ws(p, end);
			if (p >= end) return NULL;
			if (*p == close) return p + 1;
			if (*p != ',') return NULL;
			p = ws(p + 1, end);
		}
	}
	static const char *const lit[] = { "true", "false", "null" };
	for (u32 i = 0; i < 3; i++) {
		size_t l = strlen(lit[i]);
		if ((size_t)(end - p) >= l && !memcmp(p, lit[i], l)) return p + l;
	}
	return sx_num(p, end);
}

bool jv_strict(const char *p, u32 n, u32 maxdepth, bool container, struct jv *out)
{
	const char *end = p + n, *s = ws(p, end);
	if (s >= end || (container && *s != '{' && *s != '[')) return false;
	const char *e = sx_val(s, end, 0, maxdepth);
	if (!e || ws(e, end) != end) return false;
	if (out) { out->p = s; out->n = (u32)(e - s); }
	return true;
}
