/* SPDX-License-Identifier: GPL-2.0-only */
/* parse.c — strict number parsers (PURE tier): base 0/8/10/16, whole-string forms, MAC. strtoul accepts what a
 * configuration value must refuse (a leading '-' wrapped round, no digits, trailing garbage, overflow only through errno). */
#include "parse/parse.h"
#include <errno.h>
#include <string.h>
#include "base/base.h"

static int digval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'z') return c - 'a' + 10;
	if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
	return 99;
}

/* core: magnitude parse; *neg set if a '-' was seen (only when allow_neg) */
static int parse_mag(const char *s, const char **end, int base, bool allow_neg, u64 limit, u64 *out, bool *neg)
{
	const char *p = s;
	*neg = false;
	while (*p == ' ' || *p == '\t') p++;
	if (*p == '+') p++;
	else if (*p == '-' && allow_neg) { *neg = true; p++; }
	if (base == 0) {
		if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digval(p[2]) < 16) { base = 16; p += 2; }
		else if (p[0] == '0') base = 8;
		else base = 10;
	} else if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digval(p[2]) < 16) {
		p += 2;
	}
	if (base < 2 || base > 36) { if (end) *end = s; return -EINVAL; }
	const char *start = p;
	u64 v = 0;
	bool ovf = false;
	for (;; p++) {
		int d = digval(*p);
		if (d >= base) break;
		if (v > (limit - (u64)d) / (u64)base) ovf = true;
		else v = v * (u64)base + (u64)d;
	}
	if (end) *end = p == start ? s : p;
	if (p == start) return -EINVAL;
	if (ovf) return -ERANGE;
	*out = v;
	return 0;
}

int parse_u64(const char *s, const char **end, int base, u64 *out)
{
	u64 v; bool neg;
	int r = parse_mag(s, end, base, false, ~(u64)0, &v, &neg);
	if (!r) *out = v;
	return r;
}

int parse_s64(const char *s, const char **end, int base, s64 *out)
{
	u64 v; bool neg;
	/* allow |INT64_MIN| on the negative side */
	int r = parse_mag(s, end, base, true, (u64)1 << 63, &v, &neg);
	if (r) return r;
	if (!neg && v > (u64)INT64_MAX) return -ERANGE;
	*out = neg ? (s64)(0 - v) : (s64)v;
	return 0;
}

int parse_u32(const char *s, const char **end, int base, u32 *out)
{
	u64 v; bool neg;
	int r = parse_mag(s, end, base, false, 0xffffffffu, &v, &neg);
	if (!r) *out = (u32)v;
	return r;
}

int parse_s32(const char *s, const char **end, int base, s32 *out)
{
	u64 v; bool neg;
	int r = parse_mag(s, end, base, true, (u64)1 << 31, &v, &neg);
	if (r) return r;
	if (!neg && v > 0x7fffffffu) return -ERANGE;
	*out = neg ? (s32)(0 - (u32)v) : (s32)v;
	return 0;
}

static int tail_ok(const char *e)
{
	while (*e == ' ' || *e == '\t' || *e == '\n' || *e == '\r') e++;
	return *e ? -EINVAL : 0;
}

int parse_u32_full(const char *s, int base, u32 *out)
{
	const char *e; u32 v;
	int r = parse_u32(s, &e, base, &v);
	if (!r) r = tail_ok(e);
	if (!r) *out = v;
	return r;
}

int parse_s32_full(const char *s, int base, s32 *out)
{
	const char *e; s32 v;
	int r = parse_s32(s, &e, base, &v);
	if (!r) r = tail_ok(e);
	if (!r) *out = v;
	return r;
}

int parse_u64_full(const char *s, int base, u64 *out)
{
	const char *e; u64 v;
	int r = parse_u64(s, &e, base, &v);
	if (!r) r = tail_ok(e);
	if (!r) *out = v;
	return r;
}

int parse_mac(const char *s, u8 mac[6])
{
	u8 m[6];
	for (int i = 0; i < 6; i++) {
		int h = digval(s[0]);
		if (h > 15) return -EINVAL;
		int l = digval(s[1]);
		if (l > 15) return -EINVAL;
		m[i] = (u8)(h << 4 | l);
		s += 2;
		if (i < 5) {
			if (*s != ':' && *s != '-') return -EINVAL;
			s++;
		}
	}
	if (tail_ok(s)) return -EINVAL;
	memcpy(mac, m, 6);
	return 0;
}


