/* SPDX-License-Identifier: GPL-2.0-only */
#include "pf.h"
#include "omng_ident.h"
#include "omng_mibtok.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ------------------------------------------------------------------------------------------------------------ helpers */
static bool is_alpha(u8 c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static bool is_digit(u8 c) { return c >= '0' && c <= '9'; }
static bool is_alnum(u8 c) { return is_alpha(c) || is_digit(c); }
static bool is_hex(u8 c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static u8 lower(u8 c) { return (c >= 'A' && c <= 'Z') ? (u8)(c + 32) : c; }
static u32 hexval(u8 c) { return is_digit(c) ? (u32)(c - '0') : (u32)(lower(c) - 'a' + 10); }
static bool is_b64(u8 c) { return is_alnum(c) || c == '+' || c == '/'; }

/* the needle's searchable forms, kept beside the needles (pf_needles_init clears them) */
#define PF_HEX_MAX (2u * PF_NEEDLE_BYTES + 1u)
#define PF_B64_MAX ((PF_NEEDLE_BYTES * 4u) / 3u + 4u)
struct forms { char hex[PF_HEX_MAX]; char b64[3][PF_B64_MAX]; u8 u8[2u * PF_NEEDLE_BYTES]; u32 u8n; };
static struct forms g_forms[PF_NEEDLE_N];

/* case-insensitive (fold) or exact search of needle k[0..kn) in h[0..hn) -> the offset, or -1 */
static long find(const u8 *h, u32 hn, const u8 *k, u32 kn, bool fold)
{
	if (!kn || kn > hn) return -1;
	for (u32 i = 0; i + kn <= hn; i++) {
		u32 j = 0;
		if (fold) {
			while (j < kn && lower(h[i + j]) == lower(k[j])) j++;
		} else {
			while (j < kn && h[i + j] == k[j]) j++;
		}
		if (j == kn) return (long)i;
	}
	return -1;
}

/* the squeezed copy of h (the hex search's haystack: the search folds the case) into out (cap >= hn) -> its length; out NULL:
 * the offset in h of the squeezed copy's byte number want (a hit's place: squeezed again up to it, no map kept) */
static u32 squeeze(const u8 *h, u32 hn, u8 *out, u32 want)
{
	u32 o = 0;
	for (u32 i = 0; i < hn; i++) {
		u8 c = h[i];
		if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ':' || c == '-' || c == '.') continue;
		if ((c == '0' || c == '\\') && i + 1 < hn && lower(h[i + 1]) == 'x' && i + 2 < hn && is_hex(h[i + 2])) {
			i++;
			continue;
		}
		if (!out && o == want) return i;
		if (out) out[o] = c;
		o++;
	}
	return out ? o : hn;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/* the base64 characters of b[0..n) placed after k bytes of a group: only those whose six bits all come from b */
static void b64_core(const u8 *b, u32 n, u32 k, char *out, u32 cap)
{
	u32 o = 0, lo = 8u * k, hi = 8u * (k + n);
	for (u32 c = 0; 6u * c + 6u <= hi && o + 1 < cap; c++) {
		u32 s = 6u * c;
		if (s < lo) continue;
		u32 v = 0;
		for (u32 bit = s; bit < s + 6u; bit++) {
			u32 byte = bit / 8u - k, sh = 7u - bit % 8u;
			v = (v << 1) | ((b[byte] >> sh) & 1u);
		}
		out[o++] = B64[v];
	}
	out[o] = 0;
}

static bool printable(const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (b[i] < 0x20 || b[i] > 0x7e) return false;
	return n > 0;
}

static bool one_byte(const u8 *b, u32 n)
{
	for (u32 i = 1; i < n; i++)
		if (b[i] != b[0]) return false;
	return true;
}

/* ------------------------------------------------------------------------------------------------------------ needles */
void pf_needles_init(struct pf_needles *s)
{
	memset(s, 0, sizeof *s);
	memset(g_forms, 0, sizeof g_forms);
}

static void skip(struct pf_needles *s, const char *name, const char *why)
{
	for (u32 i = 0; i < s->nsk; i++)
		if (s->sk[i].name == name && s->sk[i].why == why) return;
	if (s->nsk < PF_NEEDLE_N) {
		s->sk[s->nsk].name = name;
		s->sk[s->nsk++].why = why;
	}
}

/* one needle of bytes b[0..n) (a short or repeated value is a skip) */
static void add(struct pf_needles *s, const char *name, const u8 *b, u32 n)
{
	if (n < PF_NEEDLE_MIN) {
		skip(s, name, "shorter than 6 characters: too short to search for");
		return;
	}
	if (one_byte(b, n)) {
		skip(s, name, "one character repeated (the vendor default): nothing secret to search for");
		return;
	}
	if (n > PF_NEEDLE_BYTES) n = PF_NEEDLE_BYTES;
	for (u32 i = 0; i < s->n; i++)
		if (s->nd[i].n == n && !memcmp(s->nd[i].b, b, n)) return;
	if (s->n == PF_NEEDLE_N) {
		skip(s, name, "too many values to search for");
		return;
	}
	struct pf_needle *d = &s->nd[s->n];
	struct forms *f = &g_forms[s->n];
	s->n++;
	d->name = name;
	memcpy(d->b, b, n);
	d->n = n;
	d->text = printable(b, n);
	bool al = true, dg = true;
	for (u32 i = 0; i < n; i++) {
		if (!is_alpha(b[i])) al = false;
		if (!is_digit(b[i])) dg = false;
	}
	d->word = al || dg;                                   /* THE ORDINARY-WORD RULE's shape */
	static const char hx[] = "0123456789abcdef";
	for (u32 i = 0; i < n; i++) {
		f->hex[2 * i] = hx[b[i] >> 4];
		f->hex[2 * i + 1] = hx[b[i] & 15];
	}
	f->hex[2 * n] = 0;
	for (u32 k = 0; k < 3; k++)
		b64_core(b, n, k, f->b64[k], sizeof f->b64[k]);
	/* a needle holding a byte 0x80-0xff: also its bytes as the characters U+0080-U+00FF in UTF-8 (a byte field carried as
	 * characters, read as text: the view a string holding a character at or above U+0100 too leaves — jv_bytes reads none) */
	bool wide = false;
	for (u32 i = 0; i < n; i++) wide |= b[i] >= 0x80u;
	for (u32 i = 0; wide && i < n; i++) {
		if (b[i] < 0x80u) {
			f->u8[f->u8n++] = b[i];
		} else {
			f->u8[f->u8n++] = (u8)(0xc0u | b[i] >> 6);
			f->u8[f->u8n++] = (u8)(0x80u | (b[i] & 0x3fu));
		}
	}
}

/* hex groups (an optional 0x, two digits, separated by blanks ':' '-') -> bytes; 0 when the text is no such notation */
static u32 hex_groups(const char *v, u8 *out, u32 cap)
{
	u32 nb = 0;
	const char *p = v;
	while (*p) {
		while (*p == ' ' || *p == ':' || *p == '-') p++;
		if (!*p) break;
		if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
		if (!is_hex((u8)p[0]) || !is_hex((u8)p[1]) || nb == cap) return 0;
		out[nb++] = (u8)(hexval((u8)p[0]) << 4 | hexval((u8)p[1]));
		p += 2;
	}
	return nb;
}

/* a value as typed: blanks and quotes around it left out */
static u32 trimmed(const char *v, char *out, u32 cap)
{
	while (*v == ' ' || *v == '\'' || *v == '"' || *v == '\t') v++;
	u32 n = (u32)strnlen(v, cap - 1);
	memcpy(out, v, n);
	while (n && (out[n - 1] == ' ' || out[n - 1] == '\'' || out[n - 1] == '"' || out[n - 1] == '\n' || out[n - 1] == '\r' ||
		     out[n - 1] == '\t'))
		n--;
	out[n] = 0;
	return n;
}

void pf_needle_add(struct pf_needles *s, const char *name, enum pf_vkind kind, const char *value)
{
	char v[2 * PF_NEEDLE_BYTES + 1];
	u8 b[PF_NEEDLE_BYTES];
	if (!value) return;
	u32 n = trimmed(value, v, sizeof v);
	if (!n) return;
	switch (kind) {
	case PF_V_SERIAL: {
		/* 16 hex digits = the vendor code as hex + the 8 digits; else 4 letters + 8 hex digits; else a text */
		char t[13];
		bool ok = false;
		if (n == 16 && hex_groups(v, b, 8) == 8 && is_alpha(b[0]) && is_alpha(b[1]) && is_alpha(b[2]) && is_alpha(b[3])) {
			memcpy(t, b, 4);
			memcpy(t + 4, v + 8, 8);
			ok = true;
		} else if (n == 12) {
			memcpy(t, v, 12);
			ok = true;
		}
		t[12] = 0;
		for (u32 i = 0; ok && i < 12; i++)
			if (i < 4 ? !is_alpha((u8)t[i]) : !is_hex((u8)t[i])) ok = false;
		if (!ok) {
			add(s, name, (const u8 *)v, n);
			return;
		}
		add(s, name, (const u8 *)t, 12);                      /* the text */
		add(s, name, (const u8 *)t + 4, 8);                   /* its 8-hex tail */
		memcpy(b, t, 4);                                      /* its 8 bytes on the wire */
		for (u32 i = 0; i < 4; i++)
			b[4 + i] = (u8)(hexval((u8)t[4 + 2 * i]) << 4 | hexval((u8)t[5 + 2 * i]));
		add(s, name, b, 8);
		return;
	}
	case PF_V_SECRET: {
		u32 nb = hex_groups(v, b, sizeof b);
		if (nb >= 2 && one_byte(b, nb)) {
			skip(s, name, "one character repeated (the vendor default): nothing secret to search for");
			return;
		}
		/* the text as typed, always (a text password of hex digits — "1234567890" — is text, not five bytes) */
		add(s, name, (const u8 *)v, n);
		if (nb < 2) return;
		/* and what a hex notation decodes to, when it is long enough to search for */
		u32 m = nb;
		while (m && !b[m - 1]) m--;                           /* a short password is stored padded with 0x00 */
		if (m >= PF_NEEDLE_MIN) add(s, name, b, m);           /* its bytes: as text when printable, as hex, as base64 */
		if (m < nb && nb >= PF_NEEDLE_MIN) add(s, name, b, nb);
		return;
	}
	case PF_V_MAC: {
		u8 m[6];
		u32 k = 0;
		for (const char *p = v; *p && k <= 12; p++) {
			if (*p == ':' || *p == '-' || *p == '.' || *p == ' ') continue;
			if (!is_hex((u8)*p)) return;
			if (k < 12) {
				if (k % 2 == 0) m[k / 2] = (u8)(hexval((u8)*p) << 4);
				else m[k / 2] |= (u8)hexval((u8)*p);
			}
			k++;
		}
		if (k != 12 || one_byte(m, 6)) return;                /* not a MAC, or 00:00… / ff:ff… (no unit's) */
		add(s, name, m, 6);
		u8 e[8] = { (u8)(m[0] ^ 2u), m[1], m[2], 0xff, 0xfe, m[3], m[4], m[5] };   /* its EUI-64 interface id */
		add(s, name, e, 8);
		/* and that id as an IPv6 address writes it when a group loses leading zeros (fe80::ff:fe01:203 for 02:00:00:01:02:03,
		 * the "::" taking a zero first group): the squeezed hex view no longer holds the 16 digits, so its last three groups
		 * as text (never compressed: each holds ff or fe), any case */
		if (e[0] < 0x10u || e[2] < 0x10u || e[6] < 0x10u) {
			char t[24];
			int tn = snprintf(t, sizeof t, "%x:%x:%x", (u32)e[2] << 8 | e[3], (u32)e[4] << 8 | e[5], (u32)e[6] << 8 | e[7]);
			add(s, name, (const u8 *)t, (u32)tn);
		}
		return;
	}
	case PF_V_ADDR:
	case PF_V_TEXT:
	default:
		add(s, name, (const u8 *)v, n);
		return;
	}
}

void pf_needle_add_bytes(struct pf_needles *s, const char *name, const u8 *b, u32 n)
{
	while (n && !b[n - 1])
		n--;
	if (n)
		add(s, name, b, n);
}

/* ------------------------------------------------------------------------------------------------------------ shapes */
static bool bounded(const u8 *b, u32 n, u32 i, u32 len)
{
	return (i == 0 || !is_alnum(b[i - 1])) && (i + len == n || !is_alnum(b[i + len]));
}

static bool serial_at(const u8 *b, u32 n, u32 i)
{
	if (i + 12 <= n && bounded(b, n, i, 12)) {
		u32 k = 0;
		while (k < 4 && is_alpha(b[i + k])) k++;
		while (k >= 4 && k < 12 && is_hex(b[i + k])) k++;
		if (k == 12) return true;
	}
	if (i + 16 <= n && bounded(b, n, i, 16)) {
		u32 k = 0;
		while (k < 16 && is_hex(b[i + k])) k++;
		if (k == 16) {
			for (u32 j = 0; j < 4; j++) {
				u8 c = (u8)(hexval(b[i + 2 * j]) << 4 | hexval(b[i + 2 * j + 1]));
				if (!is_alpha(c)) return false;
			}
			return true;
		}
	}
	return false;
}

/* a unit's MAC is a unicast one: the first octet's low bit clear (a multicast group address — 01:00:5e:… in a template's
 * multicast rows, or a Nokia part number such as 3FE49165BDAA, whose first octet 0x3f is odd — is no unit's) */
static bool unicast(const u8 *b, u32 i)
{
	return !(hexval(b[i + 1]) & 1u);
}

static bool mac_at(const u8 *b, u32 n, u32 i)
{
	if (!is_hex(b[i]) || i + 1 >= n || !is_hex(b[i + 1]) || !unicast(b, i)) return false;
	/* aa:bb:cc:dd:ee:ff · aa-bb-… (one separator), not part of a longer run of groups */
	if (i + 17 <= n && (b[i + 2] == ':' || b[i + 2] == '-')) {
		u8 sep = b[i + 2];
		bool ok = (i == 0 || (!is_alnum(b[i - 1]) && b[i - 1] != sep)) && (i + 17 == n || (!is_alnum(b[i + 17]) && b[i + 17] != sep));
		for (u32 g = 0; ok && g < 6; g++) {
			if (!is_hex(b[i + 3 * g]) || !is_hex(b[i + 3 * g + 1])) ok = false;
			if (g < 5 && b[i + 3 * g + 2] != sep) ok = false;
		}
		if (ok) return true;
	}
	/* aabb.ccdd.eeff */
	if (i + 14 <= n && b[i + 4] == '.' && b[i + 9] == '.' && (i == 0 || (!is_alnum(b[i - 1]) && b[i - 1] != '.')) &&
	    (i + 14 == n || (!is_alnum(b[i + 14]) && b[i + 14] != '.'))) {
		bool ok = true;
		for (u32 k = 0; k < 14; k++)
			if (k != 4 && k != 9 && !is_hex(b[i + k])) ok = false;
		if (ok) return true;
	}
	/* 12 hex digits holding a letter and a digit, not one character repeated */
	if (i + 12 <= n && bounded(b, n, i, 12)) {
		bool letter = false, digit = false, ok = true;
		for (u32 k = 0; k < 12; k++) {
			if (!is_hex(b[i + k])) ok = false;
			else if (is_digit(b[i + k])) digit = true;
			else letter = true;
		}
		if (ok && letter && digit && !one_byte(b + i, 12)) return true;
	}
	return false;
}

/* the run of the base64 alphabet starting at i (maximal: i is its start), with its '=' padding: encoded data when it is 24+
 * characters holding an upper-case letter, a lower-case one and a digit — and something only data has: a '+' or '/' inside, the
 * padding, 3 digits or more, or 40 characters. A CamelCase name (the G-010G-R's ME names: ALUDot3ahEFMOamLclCfgDat), a path in
 * lower case and a hex number (0x…) are no data. Measured on random bytes: 16 bytes and more are caught 88-100 %; the
 * base64 of 16 characters of text 85 % */
static u32 b64_run(const u8 *b, u32 n, u32 i, bool *hit)
{
	u32 j = i, nd = 0, pad = 0;
	bool up = false, lo = false, sym = false, hexnum = n > i + 2 && b[i] == '0' && lower(b[i + 1]) == 'x';
	while (j < n && is_b64(b[j])) {
		u8 c = b[j];
		if (c >= 'A' && c <= 'Z') up = true;
		else if (c >= 'a' && c <= 'z') lo = true;
		else if (is_digit(c)) nd++;
		else if (j > i) sym = true;
		if (j > i + 1 && !is_hex(c)) hexnum = false;
		j++;
	}
	while (j + pad < n && pad < 2 && b[j + pad] == '=') pad++;
	u32 len = j - i;
	*hit = len + pad >= 24u && up && lo && nd && !hexnum && (sym || pad || nd >= 3u || len >= 40u);
	return j;
}

const char *pf_shape(const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		if (is_alnum(b[i]) && (i == 0 || !is_alnum(b[i - 1]))) {
			if (serial_at(b, n, i)) return "what looks like a GPON serial number (4 letters and 8 hex digits)";
		}
		if ((i == 0 || !is_alnum(b[i - 1])) && mac_at(b, n, i))
			return "what looks like a MAC address";
		if (is_b64(b[i]) && (i == 0 || !is_b64(b[i - 1]))) {
			bool hit;
			u32 j = b64_run(b, n, i, &hit);
			if (hit) return "a long run of encoded data (base64)";
			(void)j;
		}
	}
	return NULL;
}

/* ------------------------------------------------------------------------------------------------------------ the scan */
static u8 *g_sq;

/* a word needle's exact bytes k[0..kn) in h[0..hn) as a whole token (no letter, digit or '_' beside it) -> the offset, or -1 */
static long find_token(const u8 *h, u32 hn, const u8 *k, u32 kn)
{
	if (!kn || kn > hn) return -1;
	for (u32 i = 0; i + kn <= hn; i++)
		if (!memcmp(h + i, k, kn) && (i == 0 || !(is_alnum(h[i - 1]) || h[i - 1] == '_')) &&
		    (i + kn == hn || !(is_alnum(h[i + kn]) || h[i + kn] == '_')))
			return (long)i;
	return -1;
}

enum home { H_MODEL, H_OWNER, H_KEY };

/* the needles over one haystack h[0..n): the first hit's needle and offset in h, else NULL */
static const struct pf_needle *needles_in(const struct pf_needles *s, const u8 *h, u32 n, enum home home, u32 *at)
{
	u32 sn = n <= PF_FILE_MAX ? squeeze(h, n, g_sq, 0) : 0;
	for (u32 i = 0; i < s->n; i++) {
		const struct pf_needle *d = &s->nd[i];
		const struct forms *f = &g_forms[i];
		long o;
		if (d->text && (o = d->word && home == H_MODEL ? find_token(h, n, d->b, d->n) : find(h, n, d->b, d->n, true)) >= 0)
			goto hit;
		if (!d->text && (o = find(h, n, d->b, d->n, false)) >= 0) goto hit;   /* bytes no text holds: as they are */
		if (f->u8n && (o = find(h, n, f->u8, f->u8n, false)) >= 0) goto hit;
		if ((o = find(g_sq, sn, (const u8 *)f->hex, (u32)strlen(f->hex), true)) >= 0) {
			o = (long)squeeze(h, n, NULL, (u32)o);
			goto hit;
		}
		for (u32 k = 0; k < 3; k++)
			if (strlen(f->b64[k]) >= PF_NEEDLE_MIN && (o = find(h, n, (const u8 *)f->b64[k], (u32)strlen(f->b64[k]), false)) >= 0)
				goto hit;
		continue;
hit:
		*at = (u32)o;
		return d;
	}
	return NULL;
}

/* where offset at falls, as " line N" when the haystack has several lines */
static void line_of(char *field, u32 cap, const u8 *h, u32 n, u32 at)
{
	u32 line = 1;
	bool multi = false;
	for (u32 i = 0; i < n; i++)
		if (h[i] == '\n') {
			multi = true;
			if (i < at) line++;
		}
	if (multi) {
		u32 l = (u32)strlen(field);
		snprintf(field + l, cap - l, " line %u", line);
	}
}

/* a member only the owner writes (THE ORDINARY-WORD RULE): a change's `to` and `row` (pf_doc.c writes omcid's owner.changes[]),
 * the profile's label, the owner's operator text. Every other text may be a model's own words */
static bool owner_home(const char *path)
{
	if (!strncmp(path, "changes[", 8)) {
		const char *p = path + 8;
		while (is_digit((u8)*p)) p++;
		return str_eq(p, "].to") || str_eq(p, "].row");
	}
	return str_eq(path, "device.label") || str_eq(path, "line.operator");
}

static const char ADV_CHANGE[] = "change that value and try again";
static const char ADV_WORD[] =
	"change that value and try again; if you did not type that text, it is the model's own word, equal to that value, and "
	"this profile cannot be exported while the value is set";

/* WHY a text cannot be read whole (each refuses: fail closed) */
static const char U_TEXT[] = "a text that cannot be read whole";
static const char U_TOKEN[] =
	"a text that cannot be read whole: a template value with an escape the template loader does not know, or of 255 "
	"characters or more";
static const char U_DEEP[] = "a text that cannot be read whole: it is nested more than 32 levels deep";
static const char U_ESC[] = "a text that cannot be read whole: its escapes are escaped again more than 32 times";

static char g_what[160];
static u8 g_dec[256];
/* the template view and the identity view of a text (one at a time), and the scratch of the JSON-escape view's reader */
#define PF_V_CAP (PF_FILE_MAX + 2u)
static u8 *g_v;

/* the needles over one view (a decoded text), named by path: false = *hit says where */
static bool view_needles(const struct pf_needles *s, const char *path, const u8 *b, u32 n, enum home home, struct pf_hit *hit)
{
	u32 at = 0;
	const struct pf_needle *d = needles_in(s, b, n, home, &at);
	if (!d) return true;
	snprintf(hit->field, sizeof hit->field, "%s", path);
	line_of(hit->field, sizeof hit->field, b, n, at);
	snprintf(g_what, sizeof g_what, "this unit's own value: %s", d->name);
	hit->what = g_what;
	hit->advice = d->word && home != H_OWNER ? ADV_WORD : ADV_CHANGE;
	return false;
}

static bool unreadable(struct pf_hit *hit, const char *path, const char *why)
{
	snprintf(hit->field, sizeof hit->field, "%s", path[0] ? path : "the file");
	hit->what = why;
	hit->advice = ADV_CHANGE;
	return false;
}

/* a member whose text is a MIB template's (THE TEMPLATE GRAMMAR: omng_mibtok.h): the model's mib_text and a rows document's texts
 * — omcid's template loader is handed those two alone (omcid_mibfile.c load_text: the shape's text, omcid_persona_inst_text's),
 * beside the command pipe's `mec` line, which no export carries */
static bool tmpl_home(const char *path)
{
	const char *d = strrchr(path, '.');
	return str_eq(d ? d + 1 : path, "mib_text") || strstr(path, "mib_rows_text.texts.") != NULL;
}

static char g_line[OMNG_MIBTOK_LINE_CAP];

/* THE TEMPLATE VIEW of b[0..n) into out (n bytes at most) -> false when the loader could not read it: b read EXACTLY as omcid's
 * loader reads a template (omng_mibtok.h: its lines, its '#' cut, its tokenizer — a quoted token ends at its quote —, its
 * decoder), every token of every line decoded and laid out with one blank between tokens and the line ends kept (a hit names its
 * line; a line of more than 1023 bytes is read as several lines, as the loader reads it); a section header ('[' first) as it is
 * written (the loader reads no token of it). A token the decoder refuses (an escape it does not know, a value of 255 bytes or
 * more) is no view at all: false — the loader refuses that text too. Every token is decoded, the class, the instance and the
 * tokens past the 16th attribute too (the loader decodes the attributes alone): a superset of what it loads. What a comment
 * holds (after '#') is in no token: the other views read it as text */
static bool tmpl_view(const u8 *b, u32 n, u8 *out, u32 *outn)
{
	struct omng_mibtok_state st = { g_line, g_line };
	u32 pos = 0, o = 0;
	while (pos < n) {
		u32 k;
		OMNG_MIBTOK_GETLINE((const char *)b, n, pos, g_line, k);
		bool nl = k && g_line[k - 1] == '\n';
		if (g_line[0] == '[') {
			u32 l = (u32)strlen(g_line);   /* (a NUL ends what the loader reads of a line) */
			l -= l && g_line[l - 1] == '\n';
			memcpy(out + o, g_line, l);
			o += l;
		} else {
			u32 cl;
			OMNG_MIBTOK_CUT(g_line, cl);
			char *tok = cl >= 2 ? omng_mibtok_next(&st, g_line) : NULL;
			bool first = true;
			while (tok) {
				u32 dl = 0;
				char *e0 = st.end;
				if (omng_mibtok_decode(tok, &dl)) return false;
				if (!first) out[o++] = ' ';
				memcpy(out + o, tok, dl);
				o += dl;
				first = false;
				tok = omng_mibtok_next(&st, NULL);
				if (tok && !*tok && st.end == e0) break;   /* an empty token that does not move: no token follows it */
			}
		}
		if (nl) out[o++] = '\n';
	}
	*outn = o;
	return true;
}

/* THE JSON-ESCAPE VIEW of b[0..n) into out (out may be b: the view is made in place) -> false when it cannot be made: lib/json's
 * own escape reader (jv_str) over the text as if it were one JSON string's characters — \" \\ \/ \n \t \r \b \f \uXXXX (a
 * surrogate pair one character), any other \c the character c. An escape that reads as no character (\u without four hex digits,
 * a lone surrogate) is kept as it is written, and the text on both sides of it read; a \u0000, a backslash before a NUL and a NUL
 * byte are the byte 0 (jv_str's text would end at it). The reader is handed each run between those places, quoted, in g_v.
 * Every escape read makes the view SHORTER than the text (2 to 12 characters give 1 to 4 bytes) and nothing else changes a byte:
 * the view equals the text exactly when its length does. In place: what is written never passes what is still to be read */
static bool esc_view(const u8 *b, u32 n, u8 *out, u32 *outn)
{
	u32 o = 0, s = 0, i = 0;
	for (;;) {
		u32 cut = i, skip = 0;
		bool nul = false, keep = false;
		if (i < n) {
			if (!b[i]) {
				skip = 1;
				nul = true;
			} else if (b[i] != '\\' || i + 1 >= n) {
				i++;
				continue;
			} else if (!b[i + 1]) {
				skip = 2;
				nul = true;
			} else if (b[i + 1] != 'u') {
				i += 2;
				continue;
			} else {
				char cb[4];
				u32 used = 0, nb = jv_esc_utf8((const char *)b + i + 2, (const char *)b + n, cb, &used);
				if (nb && (nb > 1 || cb[0])) {
					i += 2 + used;
					continue;
				}
				if (nb) {
					skip = 2 + used;
					nul = true;
				} else {
					skip = 2;
					keep = true;
				}
			}
		}
		if (cut > s) {
			g_v[0] = '"';
			memcpy(g_v + 1, b + s, cut - s);
			g_v[cut - s + 1] = '"';
			struct jv v = { (const char *)g_v, cut - s + 2 };
			if (!jv_str(v, (char *)out + o, PF_FILE_MAX + 2u - o)) return false;
			o += (u32)strlen((const char *)out + o);
		}
		if (i >= n) break;
		if (keep) {   /* ("\\u" as written: written, not copied — the reader's NUL may already lie on b[cut]) */
			out[o++] = '\\';
			out[o++] = 'u';
		}
		if (nul) out[o++] = 0;
		i = cut + skip;
		s = i;
	}
	*outn = o;
	return true;
}

/* one view (b[0..n), followed by a NUL: the identity decoder reads up to three bytes past a backslash; NUL bytes inside are read
 * on to n), its identity-grammar view (omng_ident_next) and its template view (tmpl: a template's text; one the loader cannot
 * read sets *bad — refused once every other view has been searched, so a value a view shows is named as that value) */
static bool views1(const struct pf_needles *s, const char *path, const u8 *b, u32 n, enum home home, bool tmpl, bool *bad,
		   struct pf_hit *hit)
{
	u32 k = 0;
	if (!view_needles(s, path, b, n, home, hit)) return false;
	if (memchr(b, '\\', n)) {
		const char *p = (const char *)b, *end = (const char *)b + n;
		while (p < end && k < PF_V_CAP - 1u) g_v[k++] = omng_ident_next(&p);
		g_v[k] = 0;
		if (!view_needles(s, path, g_v, k, home, hit)) return false;
	}
	if (!tmpl) return true;
	if (!tmpl_view(b, n, g_v, &k)) {
		*bad = true;
		return true;
	}
	g_v[k] = 0;
	return view_needles(s, path, g_v, k, home, hit);
}

#define PF_ESC_ROUNDS 32u
static u8 *g_esc;

/* a text's views (views1), and — esc: a text not walked as a JSON document — the same views of its JSON-ESCAPE VIEW (esc_view, in
 * g_esc: the first from b, each next in place), again over that view until it no longer changes (a document inside a document's
 * string is escaped twice); a text whose view still changes after PF_ESC_ROUNDS refuses */
static bool views(const struct pf_needles *s, const char *path, const u8 *b, u32 n, enum home home, bool tmpl, bool esc,
		  struct pf_hit *hit)
{
	bool bad = false;
	if (!views1(s, path, b, n, home, tmpl, &bad, hit)) return false;
	const u8 *cur = b;
	u32 cn = n;
	for (u32 r = 0; esc && memchr(cur, '\\', cn); r++) {
		u8 *nx = g_esc;
		u32 k = 0;
		if (r == PF_ESC_ROUNDS) return unreadable(hit, path, U_ESC);
		if (!esc_view(cur, cn, nx, &k)) return unreadable(hit, path, U_TEXT);
		if (k == cn) break;   /* (unchanged: esc_view) */
		nx[k] = 0;
		if (!views1(s, path, nx, k, home, tmpl, &bad, hit)) return false;
		cur = nx;
		cn = k;
	}
	return bad ? unreadable(hit, path, U_TOKEN) : true;
}

/* one string (its path in path), as it reads (NUL-terminated after b[n]): its views (tmpl: a template's text; esc: not walked as
 * a document), then the shapes */
static bool scan_string(const struct pf_needles *s, const char *path, const u8 *b, u32 n, bool shapes, enum home home, bool tmpl,
			bool esc, struct pf_hit *hit)
{
	if (!views(s, path, b, n, home, tmpl, esc, hit)) return false;
	if (shapes && n >= 16 && n % 2 == 0 && n <= sizeof g_dec * 2) {
		/* a byte field written as hex (a software version, a reading): what its bytes say */
		u32 k = 0;
		while (k < n && is_hex(b[k])) k++;
		if (k == n) {
			for (u32 i = 0; i < n / 2; i++)
				g_dec[i] = (u8)(hexval(b[2 * i]) << 4 | hexval(b[2 * i + 1]));
			const char *w = pf_shape(g_dec, n / 2);
			if (w) {
				snprintf(hit->field, sizeof hit->field, "%s", path);
				hit->what = w;
				hit->advice = ADV_CHANGE;
				return false;
			}
		}
	}
	if (shapes) {
		/* the shape and its line: each line on its own (a template's lines are separate values) */
		u32 start = 0;
		for (u32 i = 0; i <= n; i++) {
			if (i < n && b[i] != '\n') continue;
			const char *w = pf_shape(b + start, i - start);
			if (w) {
				snprintf(hit->field, sizeof hit->field, "%s", path);
				line_of(hit->field, sizeof hit->field, b, n, start);
				hit->what = w;
				hit->advice = ADV_CHANGE;
				return false;
			}
			start = i + 1;
		}
	}
	return true;
}

#define PF_STR_CAP (PF_FILE_MAX + 1u)
static u8 *g_str, *g_byt;
static bool walk(const struct pf_needles *s, struct jv v, char *path, u32 plen, u32 cap, u32 depth, struct pf_hit *hit);

static bool scan_jstr(const struct pf_needles *s, struct jv v, char *path, u32 cap, u32 depth, bool shapes, enum home home,
		      struct pf_hit *hit)
{
	const char *at = path[0] ? path : "the file";
	if (!jv_str(v, (char *)g_str, PF_STR_CAP)) return unreadable(hit, path, U_TEXT);
	u32 n = (u32)strlen((const char *)g_str);
	long k = jv_bytes(v, g_byt, PF_STR_CAP - 1u);
	if (k < 0 && find((const u8 *)v.p, v.n, (const u8 *)"\\u0000", 6, true) >= 0)
		return unreadable(hit, path, U_TEXT);   /* a NUL beside a character above U+00FF: jv_str's text ends at it */
	bool tmpl = tmpl_home(path);
	/* a document inside the string (mib_rows_text): walked by its own paths, from a copy (the walk reuses the buffers) */
	u32 i = 0;
	while (i < n && (g_str[i] == ' ' || g_str[i] == '\n' || g_str[i] == '\t' || g_str[i] == '\r')) i++;
	struct jv inner;
	bool doc = i < n && (g_str[i] == '{' || g_str[i] == '[') && jv_strict((const char *)g_str, n, 32, true, &inner);
	if (!scan_string(s, at, g_str, n, shapes, home, tmpl, !doc, hit)) return false;
	if (k >= 0 && ((u32)k != n || memcmp(g_byt, g_str, n))) {
		g_byt[k] = 0;
		if (!scan_string(s, at, g_byt, (u32)k, shapes, home, tmpl, !doc, hit)) return false;
	}
	if (doc) {
		char *t = malloc(n + 1u);
		if (!t) return unreadable(hit, path, U_TEXT);
		memcpy(t, g_str, n + 1u);
		inner = jv_at(t, t + n);
		u32 pl = (u32)strlen(path);
		bool ok = walk(s, inner, path, pl, cap, depth + 1, hit);
		path[pl] = 0;
		free(t);
		if (!ok) return false;
	}
	return true;
}

/* every key and string value under v, by path. A KEY is named by its parent's path ("the name of a member in model.cells"), never
 * by its text: a hit in a name says where the name is, and a name is scanned before anything under it is named by it */
static bool walk(const struct pf_needles *s, struct jv v, char *path, u32 plen, u32 cap, u32 depth, struct pf_hit *hit)
{
	if (depth > 32) return unreadable(hit, path, U_DEEP);
	if (jv_is(v, '"')) {
		/* (based_on.key is the 16-hex digest omcid writes: searched for this unit's values, never for a shape — a digest's
		 *  first eight digits read as four letters about once in 600 keys) */
		return scan_jstr(s, v, path, cap, depth, !str_eq(path, "based_on.key"), owner_home(path) ? H_OWNER : H_MODEL, hit);
	}
	if (!jv_is(v, '{') && !jv_is(v, '[')) {
		/* a number or a literal: its text */
		return scan_string(s, plen ? path : "the file", (const u8 *)v.p, v.n, false, H_MODEL, false, false, hit);
	}
	struct jit it;
	struct jv k, x;
	u32 idx = 0;
	bool obj = jv_is(v, '{');
	if (!jit_start(v, &it)) return true;
	while (jit_next(&it, obj ? &k : NULL, &x)) {
		u32 l = plen;
		if (obj) {
			char kp[192], key[96];
			snprintf(kp, sizeof kp, "the name of a member in %s", l ? path : "the file");
			if (!scan_jstr(s, k, kp, sizeof kp, depth, false, H_KEY, hit)) return false;
			if (!jv_str(k, key, sizeof key)) snprintf(key, sizeof key, "?");
			snprintf(path + l, cap - l, "%s%s", l ? "." : "", key);
		} else {
			snprintf(path + l, cap - l, "[%u]", idx);
		}
		idx++;
		if (!walk(s, x, path, (u32)strlen(path), cap, depth + 1, hit)) return false;
		path[plen] = 0;
	}
	return true;
}

static const char U_MEM[] = "a text this unit had no memory to scan";
static const char ADV_RETRY[] = "try again";

static bool no_memory(struct pf_hit *hit, const char *path)
{
	unreadable(hit, path, U_MEM);
	hit->advice = ADV_RETRY;
	return false;
}

static bool pf_bufs_alloc(void)
{
	u8 *blk = malloc(PF_FILE_MAX + 2u * PF_V_CAP + 2u * PF_STR_CAP);
	if (!blk) return false;
	g_sq = blk;
	g_v = g_sq + PF_FILE_MAX;
	g_esc = g_v + PF_V_CAP;
	g_str = g_esc + PF_V_CAP;
	g_byt = g_str + PF_STR_CAP;
	return true;
}

static void pf_bufs_free(void)
{
	free(g_sq);
	g_sq = g_v = g_esc = g_str = g_byt = NULL;
}

bool pf_scan_json(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit)
{
	char path[192] = "";
	struct jv doc = jv_at(text, text + n);
	memset(hit, 0, sizeof *hit);
	if (!pf_bufs_alloc()) return no_memory(hit, "");
	if (doc.n && !walk(s, doc, path, 0, sizeof path, 0, hit)) { pf_bufs_free(); return false; }
	/* the raw bytes: a value no string holds whole (a number, an escape the walk did not decode) */
	u32 at;
	const struct pf_needle *d = needles_in(s, (const u8 *)text, n, H_MODEL, &at);
	pf_bufs_free();
	if (d) {
		snprintf(hit->field, sizeof hit->field, "the file");
		snprintf(g_what, sizeof g_what, "this unit's own value: %s", d->name);
		hit->what = g_what;
		hit->advice = d->word ? ADV_WORD : ADV_CHANGE;
		return false;
	}
	return true;
}

bool pf_scan_text(const struct pf_needles *s, const char *field, const char *text, u32 n, struct pf_hit *hit)
{
	memset(hit, 0, sizeof *hit);
	if (!pf_bufs_alloc()) return no_memory(hit, field);
	/* (a file that is no JSON document: a template — and its JSON-escape view, rule (i)) */
	bool ok = scan_string(s, field, (const u8 *)text, n, true, H_MODEL, true, true, hit);
	pf_bufs_free();
	return ok;
}

bool pf_scan_file(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit)
{
	struct jv d;
	if (jv_strict(text, n, 32, true, &d)) return pf_scan_json(s, text, n, hit);
	return pf_scan_text(s, "the file", text, n, hit);
}
