/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_img.c — see sfp_img.h. PURE. */
#include "sfp_img.h"
/* SFP_IMG_NO_DEFAULTS: a host program that links these decoders without the vendor's default EEPROM images (ponfigurator, the PC
 * tool: no vendor data in its executable) leaves them out, and with them the one function that compares with them */
#ifndef SFP_IMG_NO_DEFAULTS
#include "sfp_defaults.h"
#endif
#include "base/base.h"
#include "../common/omng_host_lane.h"   /* the host-link choices */
#include <stdio.h>
#include <string.h>

static bool isspace_c(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static int dval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'z') return c - 'a' + 10;
	if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
	return 99;
}

/* one core for strtoul/strtol: returns the magnitude (saturated), *neg, *ovf, *consumed */
static u32 parse_ul(const char *s, int base, bool *neg, bool *ovf, int *consumed)
{
	const char *p = s;
	*neg = false; *ovf = false;
	while (isspace_c(*p)) p++;
	if (*p == '-') { *neg = true; p++; } else if (*p == '+') p++;
	if ((base == 0 || base == 16) && p[0] == '0' && (p[1] | 0x20) == 'x' && dval(p[2]) < 16) {
		p += 2; base = 16;
	} else if (base == 0) base = p[0] == '0' ? 8 : 10;
	const char *d0 = p;
	u32 v = 0;
	for (; dval(*p) < base; p++) {
		u32 d = (u32)dval(*p);
		if (v > (0xffffffffu - d) / (u32)base) *ovf = true;
		else v = v * (u32)base + d;
	}
	if (p == d0) {
		/* no digits: nothing consumed ("0x" with no hex digit consumed only the "0", handled above by not
		 * taking the prefix, so p == d0 means really nothing) */
		*consumed = 0; *neg = false;
		return 0;
	}
	*consumed = (int)(p - s);
	return v;
}
u32 sfp_strtoul(const char *s, int *end, int base)
{
	bool neg, ovf; int c;
	u32 v = parse_ul(s, base, &neg, &ovf, &c);
	if (end) *end = c;
	if (ovf) return 0xffffffffu;
	return neg ? 0u - v : v;
}
s32 sfp_strtol(const char *s, int *end, int base)
{
	bool neg, ovf; int c;
	u32 v = parse_ul(s, base, &neg, &ovf, &c);
	if (end) *end = c;
	if (neg) return (ovf || v > 0x80000000u) ? (s32)0x80000000 : (s32)(0u - v);
	return (ovf || v > 0x7fffffffu) ? 0x7fffffff : (s32)v;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

u32 sfp_encode(char *out, u32 cap, const char *name, const u8 *data, u32 len)
{
	static const char hdr[] = "begin-base64 644 ";
	u32 n = 0, nl = 0;
	while (name[nl]) nl++;
	u32 need = 17 + nl + 1 + (len + 44) / 45 + (len + 2) / 3 * 4 + 6 + 1;
	if (need > cap) return 0;
	for (u32 i = 0; i < 17; i++) out[n++] = hdr[i];
	for (u32 i = 0; i < nl; i++) out[n++] = name[i];
	out[n++] = ' ';
	for (u32 i = 0; i < len; i += 3) {
		if (i % 45 == 0) out[n++] = '@';
		u32 b0 = data[i];
		bool h1 = i + 1 < len, h2 = i + 2 < len;
		u32 b1 = h1 ? data[i + 1] : 0, b2 = h2 ? data[i + 2] : 0;
		out[n++] = B64[b0 >> 2];
		out[n++] = B64[((b0 & 3) << 4) | (b1 >> 4)];
		out[n++] = h1 ? B64[((b1 & 15) << 2) | (b2 >> 6)] : '=';
		out[n++] = h2 ? B64[b2 & 63] : '=';
	}
	for (const char *t = "@====@"; *t; t++) out[n++] = *t;
	out[n] = 0;
	return n;
}

static int b64val(char c)
{
	if (!c) return -1;                               /* memchr(table, c, 64) never finds NUL */
	for (int i = 0; i < 64; i++) if (B64[i] == c) return i;
	return -1;
}

int sfp_decode(const char *str, u8 *out, u32 *decoded)
{
	static u8 tmp[4096];
	const char *s1 = str, *end;
	while (*s1 && *s1 != '@') s1++;
	if (!*s1) return -1;
	s1++;
	end = s1;
	while (*end) end++;
	u32 n = (u32)(end - s1);
	u32 w = 0;
	s32 pad = 0;
#define NEXTCH(c) do { if (s1 >= end) return -1; c = *s1; \
		if (c == '@') { if (s1 + 1 > end) return -1; c = s1[1]; s1 += 2; n--; } else s1 += 1; } while (0)
	while (n >= 4) {
		char c; int v; s8 a, b, cc; s32 a0;
		if (w + 3 > sizeof tmp) return -1;
		NEXTCH(c);
		if (c == '=') v = 0; else if ((v = b64val(c)) < 0) return -1;
		a = (s8)(v << 2);
		NEXTCH(c);
		if (c == '=') v = 0; else if ((v = b64val(c)) < 0) return -1;
		tmp[w] = (u8)((v >> 4) | a);
		b = (s8)(v << 4);
		NEXTCH(c);
		if (c == '=') { a0 = pad + 1; v = 0; } else { if ((v = b64val(c)) < 0) return -1; a0 = 0; }
		tmp[w + 1] = (u8)((v >> 2) | b);
		cc = (s8)(v << 6);
		NEXTCH(c);
		if (c == '=') { a0 = a0 + 1; v = 0; pad = a0; } else { if ((v = b64val(c)) < 0) return -1; pad = 0; }
		tmp[w + 2] = (u8)(v | cc);
		w += 3;
		n -= 4;
	}
#undef NEXTCH
	if (n != 0 && s1 < end && *s1 == '@') n--;
	if (n != 0) return -1;
	s32 len = (s32)w - pad;
	if (decoded) *decoded = len > 0 ? (u32)len : 0;
	if (len < 1) return -1;
	if (len > SFP_IMG) len = SFP_IMG;
	for (s32 i = 0; i < len; i++) out[i] = tmp[i];
	return 0;
}

const struct sfp_field sfp_fields[12] = {
	{ 0, 20, 16, ' ' }, { 0, 40, 16, ' ' }, { 0, 56, 4, ' ' }, { 0, 68, 16, ' ' }, { 0, 84, 8, ' ' },
	{ 0, 96, 32, ' ' }, { 1, 512, 20, 0 }, { 1, 532, 4, 0 }, { 1, 233, 8, 0 }, { 1, 191, 24, 0 },
	{ 1, 215, 12, 0 }, { 1, 191, 10, 0 },
};

bool sfp_a2_identity_copy(u8 *dst, const u8 *src)
{
	bool changed = dst[232] != src[232];
	for (u32 k = 6; k <= 10; k++) {
		const struct sfp_field *f = &sfp_fields[k];
		for (u32 i = f->off; i < (u32)f->off + f->len; i++) {
			changed |= dst[i] != src[i];
			dst[i] = src[i];
		}
	}
	dst[232] = src[232];
	return changed;
}

void sfp_field_fill(u8 *buf, const struct sfp_field *f, const char *str)
{
	u32 n = 0;
	while (str[n]) n++;
	for (u32 i = 0; i < f->len; i++) buf[i] = i < n ? (u8)str[i] : (u8)f->pad;
}

bool sfp_loid_has_value(const u8 *p, u32 len)
{
	if (!len || !p[0]) return false;
	for (u32 i = 0; i < len && p[i]; i++)
		if (p[i] & 0x80) return false;
	return true;
}

bool sfp_pw_has_value(const u8 *pw)
{
	bool zero = true, ff = true;
	for (u32 i = 0; i < 10; i++) {
		zero = zero && pw[i] == 0;
		ff = ff && pw[i] == 0xff;
	}
	return !zero && !ff;
}

u8 sfp_pw_write_mode(const u8 *pw, u8 prev, bool *write)
{
	*write = true;
	if (sfp_pw_has_value(pw)) return 2;
	if (prev == 1) {
		*write = false;                                 /* LOID mode: nothing of a password to clear, the LOID stays */
		return 1;
	}
	return prev == 2 ? 0 : prev;                            /* a cleared password: the factory mode */
}

u8 sfp_loid_write_mode(u32 idx, const u8 *a2, u8 prev, const u8 *pw_before, bool env_known, const u8 *env_pw,
		       const u8 **pw)
{
	*pw = 0;
	const struct sfp_field *f = &sfp_fields[idx == 10 ? 10 : 9], *o = &sfp_fields[idx == 10 ? 9 : 10];
	if (sfp_loid_has_value(a2 + f->off, f->len)) return 1;
	if (prev == 2) {                                        /* 2 only while a password is there (sfp_pw_write_mode) */
		if (idx == 9) *pw = pw_before;
		return sfp_pw_has_value(idx == 9 ? pw_before : a2 + 191) ? 2 : 0;
	}
	if (prev != 1) return prev;
	if (sfp_loid_has_value(a2 + o->off, o->len)) return 1;
	if (!env_known) return 1;
	if (env_pw && !sfp_pw_has_value(env_pw)) env_pw = 0;   /* ten 0x00 in the env is no password to put back */
	if (env_pw) { *pw = env_pw; return 2; }
	return 0;
}

bool sfp_npw_canon(const char *s, u8 out[10])
{
	static const char hx[] = "0123456789abcdef";
	for (u32 i = 0; i < 10; i++) {
		const char *t = s + i * 5;
		if (t[0] != '0' || t[1] != 'x') return false;
		int a = dval(t[2]);
		if (a > 15 || hx[a] != t[2]) return false;                  /* lower-case hex only; never past the NUL */
		int b = dval(t[3]);
		if (b > 15 || hx[b] != t[3]) return false;
		if (t[4] != (i == 9 ? 0 : ' ')) return false;
		out[i] = (u8)(a * 16 + b);
	}
	return true;
}

int sfp_hex_bytes(const char *hex, u8 *out, u32 max)
{
	u32 n = 0;
	if (!hex) return -1;
	while (hex[0]) {
		int a = dval(hex[0]), b = hex[1] ? dval(hex[1]) : -1;
		if (a < 0 || a > 15 || b < 0 || b > 15 || n == max) return -1;
		out[n++] = (u8)(a * 16 + b);
		hex += 2;
	}
	return n ? (int)n : -1;
}

#ifndef SFP_IMG_NO_DEFAULTS
int sfp_a2_serial(const u8 *a2, char *out, int *bad, bool *ctrl)
{
	out[0] = 0;
	*bad = -1;
	*ctrl = false;
	if (!memcmp(a2 + 233, sfp_default_a2 + 233, 8)) return 0;
	for (int i = 0; i < 4; i++) {
		u8 c = a2[233 + i];
		if (c & 0x80) { *bad = i; return -1; }
		if (c < 0x20 || c == 0x7f) *ctrl = true;          /* "\0SHL" & co are not a serial number */
	}
	if (*ctrl) return 0;
	snprintf(out, 24, "%c%c%c%c%02X%02X%02X%02X", a2[233], a2[234], a2[235], a2[236], a2[237], a2[238], a2[239], a2[240]);
	return 1;
}
#endif

bool sfp_a0_serial(const u8 *a0, const u8 *a0orig, bool a0v_set, char *out)
{
	const u8 *vsn = a0orig ? a0orig + 68 : a0v_set ? NULL : a0 + 68;
	int i = 0;
	for (; vsn && i < 16 && vsn[i] != ' '; i++) out[i] = (char)vsn[i];
	out[i] = 0;
	return vsn != NULL;
}

static const char *const IDENT_NAME[6] = { "nSerial", "ploam_password", "omci_loid", "omci_lpwd", "equipment_id", "vendor_id" };

u32 sfp_ident_changed(const u8 *stored, const u8 *now)
{
	u32 m = 0;
	bool mode = stored[232] != now[232];
	if (memcmp(stored + 233, now + 233, 8)) m |= SFP_ID_SERIAL;
	if (now[232] == 2 && (mode || memcmp(stored + 191, now + 191, 10))) m |= SFP_ID_PLOAM;
	if (now[232] == 1 && (mode || memcmp(stored + 191, now + 191, 24))) m |= SFP_ID_LOID;
	if (now[232] == 1 && (mode || memcmp(stored + 215, now + 215, 12))) m |= SFP_ID_LPWD;
	if (memcmp(stored + 512, now + 512, 20)) m |= SFP_ID_EQUIP;
	if (memcmp(stored + 532, now + 532, 4)) m |= SFP_ID_VENDOR;
	return m;
}

void sfp_ident_names(u32 mask, char *out, u32 cap)
{
	u32 n = 0;
	if (cap) out[0] = 0;
	for (u32 i = 0; i < 6; i++) {
		if (!(mask >> i & 1)) continue;
		int k = snprintf(out + n, cap > n ? cap - n : 0, "%s%s", n ? "," : "", IDENT_NAME[i]);
		if (k < 0 || n + (u32)k >= cap) return;
		n += (u32)k;
	}
}

int sfp_ident_parse(const char *list, u32 *mask)
{
	*mask = 0;
	if (!list || !*list) return -1;
	for (const char *p = list; *p;) {
		const char *e = p;
		while (*e && *e != ',') e++;
		u32 i = 0;
		for (; i < 6; i++)
			if ((size_t)(e - p) == strlen(IDENT_NAME[i]) && !memcmp(p, IDENT_NAME[i], (size_t)(e - p))) break;
		if (i == 6) return -1;
		*mask |= 1u << i;
		p = *e ? e + 1 : e;
	}
	return 0;
}

void sfp_sn_bytes(u8 out[8], const char *str)
{
	char tmp[3] = { 0, 0, 0 };
	int n = 0;
	while (str[n]) n++;
	for (int i = 0; i < 8; i++) out[i] = 0;
	for (int i = 0; i < 4 && i < n; i++) out[i] = (u8)str[i];          /* never past the NUL */
	if (n >= 13) n = 12;
	int pairs = (n - 4) / 2;                                               /* C truncation, may be negative */
	for (int i = 0; i < pairs; i++) {
		const char *p = str + 4 + 2 * i;                               /* strncpy(tmp, p, 2) */
		tmp[0] = p[0]; tmp[1] = p[0] ? p[1] : 0;
		out[4 + i] = (u8)sfp_strtoul(tmp, 0, 16);
	}
	int idx = pairs < 0 ? 0 : pairs;
	if (n & 1) {
		tmp[0] = str[n - 1];                                           /* strncpy(tmp, str+n-1, 1) */
		tmp[1] = '0';
		out[4 + idx] = (u8)sfp_strtoul(tmp, 0, 16);
	}
}

void sfp_checksums(u8 *b, int minor)
{
	u8 sum = 0;
	for (int i = 0; i < 96; i++) {
		if ((minor == 0 && i == 63) || i == 95) { b[i] = sum; sum = 0; }
		else sum = (u8)(sum + b[i]);
	}
}

u32 sfp_cc_fix(u8 *b, int minor, u8 old[2])
{
	u8 t[96];
	memcpy(t, b, sizeof t);
	sfp_checksums(t, minor);
	if (old) { old[0] = b[63]; old[1] = b[95]; }
	u32 bad = 0;
	if (minor == 0 && t[63] != b[63]) { b[63] = t[63]; bad |= SFP_CC_BASE; }
	if (t[95] != b[95]) { b[95] = t[95]; bad |= minor == 0 ? SFP_CC_EXT : SFP_CC_DMI; }
	return bad;
}

static bool all_zero(const u8 *p, u32 n) { for (u32 i = 0; i < n; i++) if (p[i]) return false; return true; }
bool sfp_thresholds_zero(const u8 *a2) { return all_zero(a2, 40); }

/* `judged` bit pair q = quantity q has a non-zero threshold; its flags are stock's */
static u16 judged_mask(const u16 thr[4][5])
{
	u16 m = 0;
	for (int q = 0; q < 5; q++)
		if (thr[0][q] || thr[1][q] || thr[2][q] || thr[3][q]) m |= (u16)(0xC000u >> (2 * q));
	return m;
}

u16 sfp_ddm_flags(const u16 thr[4][5], int warn, const u16 v[5])
{
	const u16 *hi = thr[warn ? 2 : 0], *lo = thr[warn ? 3 : 1];
	u16 f = 0;
	if ((s16)hi[0] < (s16)v[0]) f |= 0x8000;
	if ((s16)v[0] < (s16)lo[0]) f |= 0x4000;
	if (hi[1] < v[1]) f |= 0x2000;
	if (v[1] < lo[1]) f |= 0x1000;
	if (hi[2] < v[2]) f |= 0x800;
	if (v[2] < lo[2]) f |= 0x400;
	if (hi[3] < v[3]) f |= 0x200;
	if (v[3] < lo[3]) f |= 0x100;
	if (hi[4] < v[4]) f |= 0x80;
	if (v[4] < lo[4]) f |= 0x40;
	return f & judged_mask(thr);
}

const u8 sfp_ma5671a_thresholds[40] = {
	0x5f, 0x00, 0xce, 0x00, 0x5a, 0x00, 0xd3, 0x00,          /* temperature */
	0x8c, 0xa0, 0x75, 0x30, 0x88, 0xb8, 0x79, 0x18,          /* Vcc */
	0xaf, 0xc8, 0x00, 0x00, 0x88, 0xb8, 0x00, 0x00,          /* TX bias */
	0x9b, 0x82, 0x22, 0xd0, 0x7b, 0x86, 0x2b, 0xd4,          /* TX power */
	0x09, 0xcf, 0x00, 0x0d, 0x07, 0xcb, 0x00, 0x10,          /* RX power */
};
static bool field_is(const u8 *p, u32 n, const char *want)
{
	u32 i = 0;
	for (; want[i]; i++) if (i >= n || p[i] != (u8)want[i]) return false;
	for (; i < n; i++) if (p[i] != ' ' && p[i] != 0 && p[i] != 0xff) return false;
	return true;
}
bool sfp_a0_is_ma5671a(const u8 *a0) { return field_is(a0 + 20, 16, "HUAWEI") && field_is(a0 + 40, 16, "MA5671A"); }
bool sfp_a2_volatile(u32 i)
{
	return (i >= 96 && i <= 105) || (i >= 110 && i <= 113) || i == 116 || i == 117 || i == 126 || i == 127;
}
bool sfp_img_unchanged(int minor, const u8 *live, const u8 *stored)
{
	for (u32 i = 0; i < SFP_IMG; i++)
		if (live[i] != stored[i] && !(minor == 1 && sfp_a2_volatile(i))) return false;
	return true;
}
bool sfp_img_keep_stored_volatile(int minor, u8 *img, const u8 *stored)
{
	bool ch = false;
	if (minor != 1) return false;
	for (u32 i = 0; i < SFP_IMG; i++)
		if (sfp_a2_volatile(i) && img[i] != stored[i]) { img[i] = stored[i]; ch = true; }
	return ch;
}

int sfp_fmt_temp(char *out, u32 cap, u16 raw)
{
	s32 r = (s16)raw;
	u32 m = (u32)(r < 0 ? -r : r) * 100u, q = m / 256u;
	if ((m % 256u) * 2u >= 256u) q++;                      /* a tie goes up on the magnitude, as uClibc's %.2f */
	return snprintf(out, cap, "%s%u.%02u", r < 0 ? "-" : "", q / 100u, q % 100u);
}
int sfp_fmt_1e4(char *out, u32 cap, u32 v)
{
	return snprintf(out, cap, "%u.%04u", v / 10000u, v % 10000u);
}
int sfp_fmt_tval(char *out, u32 cap, int q, u16 raw)
{
	char b[24];
	b[0] = ' ';
	if (q == 0) sfp_fmt_temp(b + 1, sizeof b - 1, raw);
	else sfp_fmt_1e4(b + 1, sizeof b - 1, q == 2 ? (u32)raw * 20u : raw);
	const char *s = b[1] == '-' ? b + 1 : b;              /* the ' ' flag: a space only before a non-negative value */
	int k = 0;
	while (s[k]) k++;
	for (int i = 0; i <= k && (u32)i < cap; i++) out[i] = s[i];
	if (cap) out[cap - 1 < (u32)k ? cap - 1 : (u32)k] = 0;
	return k;
}

/* ----------------------------------------------------------------------- the A0h vendor fields a user may set */
const struct sfp_a0v_field sfp_a0v_fields[SFP_A0V_N] = {
	{ "a0_vendor_name", "vendor", 20, 16 },
	{ "a0_vendor_oui", "vendor_oui", 37, 3 },
	{ "a0_vendor_pn", "part_number", 40, 16 },
	{ "a0_vendor_rev", "revision", 56, 4 },
	{ "a0_vendor_sn", "vendor_sn", 68, 16 },
	{ "a0_date_code", "date_code", 84, 8 },
};

static bool printable(char c) { return (u8)c >= 0x20 && (u8)c <= 0x7e; }

int sfp_a0v_parse(u32 f, const char *text, u8 *out)
{
	if (f >= SFP_A0V_N || !text) return SFP_A0V_EMPTY;
	const struct sfp_a0v_field *d = &sfp_a0v_fields[f];
	u32 n = 0;
	while (text[n]) n++;
	for (u32 i = 0; i < n; i++) if (!printable(text[i])) return SFP_A0V_E_CHAR;
	while (n && text[n - 1] == ' ') n--;                       /* trailing spaces = the padding */
	if (!n) return text[0] ? SFP_A0V_E_SPACE : SFP_A0V_EMPTY;  /* "   " is not "leave it alone": refused */
	if (text[0] == ' ') return SFP_A0V_E_SPACE;
	if (f == SFP_A0V_OUI) {
		if (n != 8 || text[2] != ':' || text[5] != ':') return SFP_A0V_E_OUI;
		for (u32 k = 0; k < 3; k++) {
			int h = hex_digit(text[3 * k]), l = hex_digit(text[3 * k + 1]);
			if (h < 0 || l < 0) return SFP_A0V_E_OUI;
			out[k] = (u8)(h << 4 | l);
		}
		return SFP_A0V_SET;
	}
	if (n > d->len) return SFP_A0V_E_LONG;
	if (f == SFP_A0V_DATE) {
		if (n < 6) return SFP_A0V_E_DATE;
		for (u32 i = 0; i < 6; i++) if (text[i] < '0' || text[i] > '9') return SFP_A0V_E_DATE;
		int mm = (text[2] - '0') * 10 + (text[3] - '0'), dd = (text[4] - '0') * 10 + (text[5] - '0');
		if (mm < 1 || mm > 12 || dd < 1 || dd > 31) return SFP_A0V_E_DATE_RANGE;
	}
	for (u32 i = 0; i < d->len; i++) out[i] = i < n ? (u8)text[i] : (u8)' ';
	return SFP_A0V_SET;
}

const char *sfp_a0v_error(int code)
{
	switch (code) {
	case SFP_A0V_E_CHAR: return "only printable ASCII characters (space to ~) are allowed";
	case SFP_A0V_E_LONG: return "longer than the field";
	case SFP_A0V_E_SPACE: return "starts with a space (the field is left-aligned)";
	case SFP_A0V_E_OUI: return "not three hex pairs separated by colons (xx:xx:xx)";
	case SFP_A0V_E_DATE: return "not a date YYMMDD with an optional 1-2 character lot code";
	case SFP_A0V_E_DATE_RANGE: return "the month is not 01-12 or the day is not 01-31";
	default: return "invalid";
	}
}

u32 sfp_a0v_render(u32 f, const u8 *a0, char *out, u32 cap)
{
	static const char H[] = "0123456789ABCDEF";
	u32 k = 0;
	if (!cap) return 0;
	if (f >= SFP_A0V_N) { out[0] = 0; return 0; }
	const struct sfp_a0v_field *d = &sfp_a0v_fields[f];
	const u8 *p = a0 + d->off;
	if (f == SFP_A0V_OUI) {
		for (u32 i = 0; i < 3 && k + 3 < cap; i++) {
			if (i) out[k++] = ':';
			out[k++] = H[p[i] >> 4];
			out[k++] = H[p[i] & 15];
		}
		out[k] = 0;
		return k;
	}
	u32 end = d->len;
	while (end && (p[end - 1] == ' ' || p[end - 1] == 0 || p[end - 1] == 0xff)) end--;
	for (u32 i = 0; i < end && k + 1 < cap; i++) out[k++] = (char)p[i];
	out[k] = 0;
	return k;
}

u32 sfp_a0v_apply(u8 *a0, u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 mask)
{
	u32 changed = 0;
	for (u32 f = 0; f < SFP_A0V_N; f++) {
		if (!(mask >> f & 1)) continue;
		const struct sfp_a0v_field *d = &sfp_a0v_fields[f];
		for (u32 i = 0; i < d->len; i++)
			if (a0[d->off + i] != want[f][i]) { a0[d->off + i] = want[f][i]; changed |= 1u << f; }
	}
	if (changed) sfp_checksums(a0, 0);
	return changed;
}

#define A0V_REC_HDR "sfp_a0_original 1\n"
u32 sfp_a0v_rec_format(char *out, const u8 *a0)
{
	static const char H[] = "0123456789abcdef";
	u32 k = 0;
	for (const char *h = A0V_REC_HDR; *h; h++) out[k++] = *h;
	for (u32 i = 0; i < 96; i++) { out[k++] = H[a0[i] >> 4]; out[k++] = H[a0[i] & 15]; }
	out[k++] = '\n';
	out[k] = 0;
	return k;
}
bool sfp_a0v_rec_parse(const char *t, u32 n, u8 *a0)
{
	u32 hl = sizeof A0V_REC_HDR - 1;
	if (n < hl + 192) return false;
	for (u32 i = 0; i < hl; i++) if (t[i] != A0V_REC_HDR[i]) return false;
	for (u32 i = 0; i < 96; i++) {
		int h = hex_digit(t[hl + 2 * i]), l = hex_digit(t[hl + 2 * i + 1]);
		if (h < 0 || l < 0) return false;
		a0[i] = (u8)(h << 4 | l);
	}
	return n == hl + 192 || (t[hl + 192] == '\n' && n == hl + 193);
}

/* ------------------------------------------------------------------------------------ SFP-BR-LANE */
static bool str_is(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

int sfp_br_parse(const char *t, u8 *value)
{
	if (!t || !*t) return SFP_BR_SRC_LANE;
	if (str_is(t, "factory")) return SFP_BR_SRC_FACTORY;
	u32 v = 0, n = 0;
	for (; t[n]; n++) {
		if (t[n] < '0' || t[n] > '9' || n >= 3) return SFP_BR_SRC_INVALID;
		v = v * 10 + (u32)(t[n] - '0');
	}
	if (v < SFP_BR_MIN || v > SFP_BR_MAX) return SFP_BR_SRC_INVALID;
	*value = (u8)v;
	return SFP_BR_SRC_OVERRIDE;
}

u8 sfp_br_lane_value(int host_link, u8 factory)
{
	return host_link == OMNG_HL_1G ? factory : SFP_BR_25G;
}

u8 sfp_br_want(int src, u8 ovr, int lane, const u8 *base)
{
	return src == SFP_BR_SRC_OVERRIDE ? ovr : src == SFP_BR_SRC_FACTORY ? base[SFP_BR_OFF]
	       : sfp_br_lane_value(lane, base[SFP_BR_OFF]);
}

/* why the byte changed, for the syslog line: the lane of 1g is 1G, auto's and 2g5's 2.5G */
const char *sfp_br_why(int src, int host_link)
{
	if (src == SFP_BR_SRC_FACTORY) return "back to the factory value";
	if (src == SFP_BR_SRC_OVERRIDE) return "as set in sfp_eeprom a0_br_nominal";
	return host_link == OMNG_HL_1G ? "for the 1G host lane" : "for the 2.5G host lane";
}

const char *sfp_br_src_text(int src)
{
	return src == SFP_BR_SRC_FACTORY ? "factory" : src == SFP_BR_SRC_OVERRIDE ? "override" : "lane";
}

/* CC_BASE over a0[0..62] — sfp_checksums' sum (the one computation), on a copy: callers hold only A0[0..63] */
static u8 sum63(const u8 *a) { u8 t[96]; memset(t, 0, sizeof t); memcpy(t, a, 63); sfp_checksums(t, 0); return t[63]; }
static bool same63(const u8 *a, const u8 *b) { for (int i = 0; i < 63; i++) if (a[i] != b[i]) return false; return true; }

bool sfp_br_put(u8 *a0, u8 value, const u8 *base)
{
	if (a0[SFP_BR_OFF] == value) return false;
	a0[SFP_BR_OFF] = value;
	a0[63] = same63(a0, base) ? base[63] : sum63(a0);
	return true;
}

bool sfp_br_store_view(u8 *img, const u8 *base)
{
	u8 live = img[SFP_BR_OFF];
	if (live == base[SFP_BR_OFF]) return false;
	img[SFP_BR_OFF] = base[SFP_BR_OFF];
	img[63] = same63(img, base) ? base[63] : (u8)(img[63] + base[SFP_BR_OFF] - live);
	return true;
}

#define BR_REC_HDR "sfp_i2c_br 1 "
static u32 put_s(char *o, u32 k, u32 cap, const char *s) { while (*s && k + 1 < cap) o[k++] = *s++; return k; }
static u32 put_u(char *o, u32 k, u32 cap, u32 v)
{
	char t[11];
	int n = 0;
	do t[n++] = (char)('0' + v % 10); while ((v /= 10));
	while (n && k + 1 < cap) o[k++] = t[--n];
	return k;
}
u32 sfp_br_rec_format(char *out, u32 cap, const char *boot_id, const struct sfp_br *b)
{
	static const char H[] = "0123456789abcdef";
	u32 k = put_s(out, 0, cap, BR_REC_HDR);
	k = put_s(out, k, cap, boot_id);
	k = put_s(out, k, cap, b->applied ? " 1 " : " 0 ");
	k = put_u(out, k, cap, (u32)b->src);
	k = put_s(out, k, cap, " ");
	k = put_u(out, k, cap, b->value);
	k = put_s(out, k, cap, " ");
	k = b->lane < 0 ? put_s(out, k, cap, "-1") : put_u(out, k, cap, (u32)b->lane);
	k = put_s(out, k, cap, " ");
	for (u32 i = 0; i < 64 && k + 3 < cap; i++) { out[k++] = H[b->base[i] >> 4]; out[k++] = H[b->base[i] & 15]; }
	if (k + 1 < cap) out[k++] = '\n';
	out[k] = 0;
	return k;
}

/* one field of t[*i..n), ended by ' ' or '\n' (consumed) */
static bool rec_field(const char *t, u32 n, u32 *i, const char **f, u32 *fl)
{
	*f = t + *i;
	u32 s = *i;
	while (*i < n && t[*i] != ' ' && t[*i] != '\n') (*i)++;
	*fl = *i - s;
	if (*i < n) (*i)++;
	return *fl > 0;
}
static bool rec_u32(const char *f, u32 fl, u32 max, u32 *v)
{
	*v = 0;
	if (!fl || fl > 3) return false;
	for (u32 i = 0; i < fl; i++) { if (f[i] < '0' || f[i] > '9') return false; *v = *v * 10 + (u32)(f[i] - '0'); }
	return *v <= max;
}
bool sfp_br_rec_parse(const char *t, u32 n, const char *boot_id, struct sfp_br *b)
{
	u32 hl = sizeof BR_REC_HDR - 1, i = hl, fl, v, bl = 0;
	const char *f;
	if (n < hl) return false;
	for (u32 k = 0; k < hl; k++) if (t[k] != BR_REC_HDR[k]) return false;
	if (!rec_field(t, n, &i, &f, &fl)) return false;                       /* boot id: another boot's record is stale */
	while (boot_id[bl]) bl++;
	if (fl != bl) return false;
	for (u32 k = 0; k < fl; k++) if (f[k] != boot_id[k]) return false;
	if (!rec_field(t, n, &i, &f, &fl) || !rec_u32(f, fl, 1, &v)) return false;
	b->applied = v == 1;
	if (!rec_field(t, n, &i, &f, &fl) || !rec_u32(f, fl, SFP_BR_SRC_OVERRIDE, &v)) return false;
	b->src = (int)v;
	if (!rec_field(t, n, &i, &f, &fl) || !rec_u32(f, fl, 255, &v)) return false;
	b->value = (u8)v;
	if (!rec_field(t, n, &i, &f, &fl)) return false;
	if (fl == 2 && f[0] == '-' && f[1] == '1') b->lane = -1;
	else if (rec_u32(f, fl, OMNG_HL_N - 1, &v)) b->lane = (int)v;
	else return false;
	if (!rec_field(t, n, &i, &f, &fl) || fl != 128) return false;
	for (u32 k = 0; k < 64; k++) {
		int h = hex_digit(f[2 * k]), l = hex_digit(f[2 * k + 1]);
		if (h < 0 || l < 0) return false;
		b->base[k] = (u8)(h << 4 | l);
	}
	return i == n && t[n - 1] == '\n';
}

/* ------------------------------------------------------------------------------------ SFP-EO (A0h byte 93) */
int sfp_eo_parse(const char *t, u8 *value)
{
	if (!t || !*t || str_is(t, "factory")) return SFP_EO_SRC_FACTORY;
	u32 v = 0, n = 0;
	if (t[0] == '0' && t[1] == 'x') {
		for (t += 2; t[n]; n++) {
			int h = hex_digit(t[n]);
			if (h < 0 || n >= 2) return SFP_EO_SRC_INVALID;
			v = v * 16 + (u32)h;
		}
		if (!n) return SFP_EO_SRC_INVALID;
	} else {
		for (; t[n]; n++) {
			if (t[n] < '0' || t[n] > '9' || n >= 3) return SFP_EO_SRC_INVALID;
			v = v * 10 + (u32)(t[n] - '0');
		}
		if (v > 255) return SFP_EO_SRC_INVALID;
	}
	*value = (u8)v;
	return SFP_EO_SRC_OVERRIDE;
}

/* CC_EXT over a0[64..94] — sfp_checksums' sum, on a copy */
static u8 sum95(const u8 *a) { u8 t[96]; memset(t, 0, sizeof t); memcpy(t + 64, a + 64, 31); sfp_checksums(t, 0); return t[95]; }
static bool same_ext(const u8 *a, const u8 *ext) { for (int i = 0; i < 31; i++) if (a[64 + i] != ext[i]) return false; return true; }

bool sfp_eo_put(u8 *a0, u8 value, const u8 *ext)
{
	if (a0[SFP_EO_OFF] == value) return false;
	a0[SFP_EO_OFF] = value;
	a0[95] = same_ext(a0, ext) ? ext[31] : sum95(a0);
	return true;
}

bool sfp_eo_store_view(u8 *img, const u8 *ext)
{
	u8 live = img[SFP_EO_OFF], st = ext[SFP_EO_OFF - SFP_EO_EXT];
	if (live == st) return false;
	img[SFP_EO_OFF] = st;
	img[95] = same_ext(img, ext) ? ext[31] : (u8)(img[95] + st - live);
	return true;
}

const char *sfp_eo_src_text(int src) { return src == SFP_EO_SRC_OVERRIDE ? "override" : "factory"; }

#define EO_REC_HDR "sfp_i2c_eo 1 "
u32 sfp_eo_rec_format(char *out, u32 cap, const char *boot_id, const struct sfp_eo *e)
{
	static const char H[] = "0123456789abcdef";
	u32 k = put_s(out, 0, cap, EO_REC_HDR);
	k = put_s(out, k, cap, boot_id);
	k = put_s(out, k, cap, e->applied ? " 1 " : " 0 ");
	k = put_u(out, k, cap, (u32)e->src);
	k = put_s(out, k, cap, " ");
	k = put_u(out, k, cap, e->value);
	k = put_s(out, k, cap, " ");
	for (u32 i = 0; i < 32 && k + 3 < cap; i++) { out[k++] = H[e->ext[i] >> 4]; out[k++] = H[e->ext[i] & 15]; }
	if (k + 1 < cap) out[k++] = '\n';
	out[k] = 0;
	return k;
}

bool sfp_eo_rec_parse(const char *t, u32 n, const char *boot_id, struct sfp_eo *e)
{
	u32 hl = sizeof EO_REC_HDR - 1, i = hl, fl, v, bl = 0;
	const char *f;
	if (n < hl) return false;
	for (u32 k = 0; k < hl; k++) if (t[k] != EO_REC_HDR[k]) return false;
	if (!rec_field(t, n, &i, &f, &fl)) return false;                       /* boot id: another boot's record is stale */
	while (boot_id[bl]) bl++;
	if (fl != bl) return false;
	for (u32 k = 0; k < fl; k++) if (f[k] != boot_id[k]) return false;
	if (!rec_field(t, n, &i, &f, &fl) || !rec_u32(f, fl, 1, &v)) return false;
	e->applied = v == 1;
	if (!rec_field(t, n, &i, &f, &fl) || !rec_u32(f, fl, SFP_EO_SRC_OVERRIDE, &v)) return false;
	e->src = (int)v;
	if (!rec_field(t, n, &i, &f, &fl) || !rec_u32(f, fl, 255, &v)) return false;
	e->value = (u8)v;
	if (!rec_field(t, n, &i, &f, &fl) || fl != 64) return false;
	for (u32 k = 0; k < 32; k++) {
		int h = hex_digit(f[2 * k]), l = hex_digit(f[2 * k + 1]);
		if (h < 0 || l < 0) return false;
		e->ext[k] = (u8)(h << 4 | l);
	}
	return i == n && t[n - 1] == '\n';
}

void sfp_wp_sdk(int minor, u8 wp[256])
{
	for (u32 i = 0; i < 256; i++) wp[i] = i < SFP_WP_SDK_END ? 0xFF : 0;
	if (minor == 1) wp[110] = SFP_WP_SDK_110_MASK;
}

bool sfp_wp_has_sdk(int minor, const u8 *wp)
{
	u8 want[256];
	sfp_wp_sdk(minor, want);
	for (u32 i = 0; i < SFP_WP_SDK_END; i++) if (wp[i] != want[i]) return false;
	return true;
}

bool sfp_wp_index(u32 index, int *minor, u32 *start)
{
	if (index >> 8 > 1) return false;
	*minor = (int)(index >> 8);
	*start = index & 0xFF;
	return true;
}

/* the bounded appender of sfp_wp_runs_fmt (PURE: no formatter call, so the host unit test links no lib/ archive) */
struct wp_out { char *p; u32 cap, n; bool over; };
static void wp_puts(struct wp_out *w, const char *t)
{
	for (; *t; t++) {
		if (w->n + 1 >= w->cap) { w->over = true; return; }
		w->p[w->n++] = *t;
	}
	w->p[w->n] = 0;
}
static void wp_putu(struct wp_out *w, u32 v)
{
	char t[11];
	int k = 10;
	t[k] = 0;
	do t[--k] = (char)('0' + v % 10); while ((v /= 10));
	wp_puts(w, t + k);
}

u32 sfp_wp_runs_fmt(char *out, u32 cap, const u8 wp[256], bool *more)
{
	struct wp_out w = { out, cap, 0, false };
	u32 runs = 0;
	*more = false;
	if (!cap) return 0;
	out[0] = 0;
	wp_puts(&w, "[");
	for (u32 i = 0; i < 256;) {
		if (!wp[i]) { i++; continue; }
		u32 j = i;
		while (j + 1 < 256 && wp[j + 1] == wp[i]) j++;
		if (runs == SFP_WP_RUNS_MAX) { *more = true; break; }
		wp_puts(&w, runs ? ", { \"from\": " : "{ \"from\": ");
		wp_putu(&w, i);
		wp_puts(&w, ", \"to\": ");
		wp_putu(&w, j);
		wp_puts(&w, ", \"mask\": ");
		wp_putu(&w, wp[i]);
		wp_puts(&w, " }");
		runs++;
		i = j + 1;
	}
	wp_puts(&w, "]");
	return w.over ? 0 : w.n;
}

/* env sfp_snapshot (sfp_img.h; the driver's sfp_early.h is the format of record) */
u8 sfp_snap_bin(u8 banks, const u8 *a0, const u8 *a2, u8 *bin)
{
	banks &= 3;
	memset(bin, 0, SFP_SNAP_BIN);
	bin[0] = 'S'; bin[1] = 'F'; bin[2] = 'P'; bin[3] = 'S';
	bin[4] = 1;
	bin[5] = banks;
	bin[6] = 384 >> 8;
	bin[7] = 384 & 0xFF;
	if (banks & 1) memcpy(bin + 8, a0, 256);
	if (banks & 2) {
		memcpy(bin + 264, a2, 96);      /* A2h 0..95 as served */
		bin[264 + 110] = 0x01;          /* 96..127: the live values not ready (A2h 110 bit 0), every flag clear */
	}
	return banks;
}

void sfp_snap_seal(u8 *bin, u32 crc)
{
	bin[SFP_SNAP_CRC_OFF] = (u8)(crc >> 24);
	bin[SFP_SNAP_CRC_OFF + 1] = (u8)(crc >> 16);
	bin[SFP_SNAP_CRC_OFF + 2] = (u8)(crc >> 8);
	bin[SFP_SNAP_CRC_OFF + 3] = (u8)crc;
}

void sfp_snap_b64(const u8 *bin, char *out)
{
	u32 o = 0;
	for (u32 i = 0; i < SFP_SNAP_BIN; i += 3) {     /* 396 = 132 x 3: no padding */
		u32 w = (u32)bin[i] << 16 | (u32)bin[i + 1] << 8 | bin[i + 2];
		out[o++] = B64[w >> 18];
		out[o++] = B64[w >> 12 & 63];
		out[o++] = B64[w >> 6 & 63];
		out[o++] = B64[w & 63];
	}
	out[o] = 0;
}
