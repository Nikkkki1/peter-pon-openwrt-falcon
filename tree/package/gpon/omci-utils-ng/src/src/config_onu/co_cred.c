/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_cred.h"
#include "str/str.h"
#include "sha256/sha256.h"
#include <string.h>

const char *const co_cred_key[CO_CRED_N] = { "serial", "ploam", "logical_id", "logical_id_auth" };
const char *const co_cred_name[CO_CRED_N] = { "GPON serial", "PLOAM password", "LOID", "LOID password" };

void co_cred_digest(const u8 salt[CO_CRED_SALT], int which, u8 form, const u8 *v, u32 n, u8 out[SHA256_LEN])
{
	struct hmac_sha256 m;
	static const char hdr[] = CO_CRED_HDR;
	const char *k = co_cred_key[which];
	u8 sep = 0, f = (u8)('0' + form);
	hmac_sha256_init(&m, salt, CO_CRED_SALT);
	hmac_sha256_update(&m, hdr, sizeof hdr);             /* the header with its NUL: a domain separator */
	hmac_sha256_update(&m, k, strlen(k));
	hmac_sha256_update(&m, &sep, 1);
	hmac_sha256_update(&m, &f, 1);
	hmac_sha256_update(&m, &sep, 1);
	hmac_sha256_update(&m, v, n);
	hmac_sha256_final(&m, out);                          /* wipes m */
}

void co_cred_fill(struct co_cred_rec *r, const struct co_cred_in *in)
{
	for (int i = 0; i < CO_CRED_N; i++) {
		r->set[i] = in->n[i] > 0;
		if (r->set[i]) co_cred_digest(r->salt, i, in->form[i], in->v[i], in->n[i], r->dig[i]);
		else memset(r->dig[i], 0, sizeof r->dig[i]);
	}
}

/* "<hex x 2n>\n" at *p (exactly 2n lower-case hex digits) -> out; advances *p past the newline */
static int take_hex(const char **p, const char *end, u8 *out, u32 n)
{
	const char *s = *p;
	if ((size_t)(end - s) < 2 * n + 1) return -1;
	for (u32 i = 0; i < n; i++) {
		int a = hex_digit(s[2 * i]), b = hex_digit(s[2 * i + 1]);
		if (a < 0 || b < 0 || (s[2 * i] >= 'A' && s[2 * i] <= 'F') || (s[2 * i + 1] >= 'A' && s[2 * i + 1] <= 'F'))
			return -1;
		out[i] = (u8)(a << 4 | b);
	}
	if (s[2 * n] != '\n') return -1;
	*p = s + 2 * n + 1;
	return 0;
}

static int take_word(const char **p, const char *end, const char *w)
{
	size_t n = strlen(w);
	if ((size_t)(end - *p) < n + 1 || memcmp(*p, w, n) || (*p)[n] != ' ') return -1;
	*p += n + 1;
	return 0;
}

int co_cred_parse(const char *text, size_t len, struct co_cred_rec *r)
{
	const char *p = text, *end = text + len;
	memset(r, 0, sizeof *r);
	size_t hl = sizeof CO_CRED_HDR - 1;
	if (len < hl + 1 || memcmp(p, CO_CRED_HDR, hl) || p[hl] != '\n') return -1;
	p += hl + 1;
	if (take_word(&p, end, "salt") || take_hex(&p, end, r->salt, CO_CRED_SALT)) goto bad;
	for (int i = 0; i < CO_CRED_N; i++) {
		if (take_word(&p, end, co_cred_key[i])) goto bad;
		if (p + 2 <= end && p[0] == '-' && p[1] == '\n') {
			r->set[i] = false;
			p += 2;
		} else if (take_hex(&p, end, r->dig[i], SHA256_LEN)) {
			goto bad;
		} else {
			r->set[i] = true;
		}
	}
	if (p != end) goto bad;
	return 0;
bad:
	explicit_bzero(r, sizeof *r);
	return -1;
}

void co_cred_render(const struct co_cred_rec *r, strbuf *sb)
{
	sb_puts(sb, CO_CRED_HDR "\nsalt ");
	sb_puthex(sb, r->salt, CO_CRED_SALT);
	sb_putc(sb, '\n');
	for (int i = 0; i < CO_CRED_N; i++) {
		sb_puts(sb, co_cred_key[i]);
		sb_putc(sb, ' ');
		if (r->set[i]) sb_puthex(sb, r->dig[i], SHA256_LEN);
		else sb_putc(sb, '-');
		sb_putc(sb, '\n');
	}
}

/* a digest comparison that does not branch on where the bytes first differ */
static bool same_digest(const u8 *a, const u8 *b)
{
	volatile u8 d = 0;
	for (u32 i = 0; i < SHA256_LEN; i++) d |= (u8)(a[i] ^ b[i]);
	return d == 0;
}

void co_cred_compare(const struct co_cred_rec *prev, const struct co_cred_rec *cur, const struct co_cred_in *in,
		     struct co_cred_cmp *out)
{
	memset(out, 0, sizeof *out);
	out->state = prev ? CC_ST_COMPARED : CC_ST_NO_PREVIOUS;
	out->ploam_src = in->ploam_src;
	out->vendor_default = in->vendor_default;
	for (int i = 0; i < CO_CRED_N; i++) {
		out->set[i] = cur->set[i];
		if (!prev) {
			out->was_set[i] = -1;
			out->changed[i] = -1;
			continue;
		}
		out->was_set[i] = prev->set[i];
		if (prev->set[i] != cur->set[i]) out->changed[i] = 1;
		else if (!cur->set[i]) out->changed[i] = 0;
		else out->changed[i] = !same_digest(prev->dig[i], cur->dig[i]);
	}
}

void co_cred_unknown(struct co_cred_cmp *out, u8 state)
{
	memset(out, 0, sizeof *out);
	out->state = state;
	out->ploam_src = -1;
	out->vendor_default = -1;
	for (int i = 0; i < CO_CRED_N; i++) out->set[i] = out->was_set[i] = out->changed[i] = -1;
}

static const char *item_words(const struct co_cred_cmp *c, int i)
{
	if (c->set[i] < 0) return "unknown";
	if (c->changed[i] < 0) return c->set[i] ? "set" : "not set";
	if (!c->changed[i]) return c->set[i] ? "unchanged" : "not set";
	if (c->set[i] && !c->was_set[i]) return "changed (newly set)";
	if (!c->set[i] && c->was_set[i]) return "changed (no longer set)";
	return "changed";
}

void co_cred_line(const struct co_cred_cmp *c, strbuf *sb)
{
	switch (c->state) {
	case CC_ST_ENV_UNREADABLE:
		sb_puts(sb, "Credentials not compared with the previous boot: the U-Boot environment cannot be read; "
			   "the previous record is kept.");
		return;
	case CC_ST_NO_SALT:
		sb_puts(sb, "Credentials not compared with the previous boot: no random salt could be made for the first "
			   "record (getrandom failed); nothing was recorded.");
		return;
	case CC_ST_COMPARED:
		sb_puts(sb, "Credentials since the previous boot: ");
		break;
	case CC_ST_PREV_UNREADABLE:
		sb_puts(sb, "Credentials: the previous boot's record could not be read, so nothing is compared (a new "
			   "record is started): ");
		break;
	default:
		sb_puts(sb, "Credentials: no record of a previous boot (the first boot, a factory reset, or an upgrade "
			   "without kept settings), so nothing is compared: ");
		break;
	}
	for (int i = 0; i < CO_CRED_N; i++) {
		sb_printf(sb, "%s%s %s", i ? "; " : "", co_cred_name[i], item_words(c, i));
		if (i == CC_PLOAM && c->set[i] > 0 && c->ploam_src == CC_SRC_DEFAULT)
			sb_puts(sb, " (the vendor default: neither the settings nor the U-Boot environment hold one)");
	}
	sb_printf(sb, "; PLOAM password is the vendor default: %s.",
		     c->set[CC_PLOAM] == 0 ? "no (none set)" : c->vendor_default > 0 ? "YES" : c->vendor_default == 0 ? "no"
		     : "unknown (not in a known form)");
	if (c->state == CC_ST_NO_PREVIOUS || c->state == CC_ST_PREV_UNREADABLE)
		sb_puts(sb, " Changes are reported from the next boot on.");
	if (!c->saved) sb_puts(sb, " This boot's record could not be saved: the next boot compares with an older one.");
}

static void jbool(strbuf *sb, s8 v) { sb_puts(sb, v < 0 ? "null" : v ? "true" : "false"); }

void co_cred_section(const struct co_cred_cmp *c, strbuf *sb)
{
	static const char *const ST[] = { "compared", "no_previous", "previous_unreadable", "env_unreadable", "no_salt" };
	static const char *const SRC[] = { "none", "env", "default", "settings" };
	sb_printf(sb, "{\"state\":\"%s\",\"saved\":%s", ST[c->state < 5 ? c->state : 0], c->saved ? "true" : "false");
	for (int i = 0; i < CO_CRED_N; i++) {
		sb_printf(sb, ",\"%s\":{\"set\":", co_cred_key[i]);
		jbool(sb, c->set[i]);
		sb_puts(sb, ",\"was_set\":");
		jbool(sb, c->was_set[i]);
		sb_puts(sb, ",\"changed\":");
		jbool(sb, c->changed[i]);
		if (i == CC_PLOAM) {
			sb_puts(sb, ",\"source\":");
			if (c->ploam_src < 0 || c->ploam_src > 3) sb_puts(sb, "null");
			else sb_printf(sb, "\"%s\"", SRC[c->ploam_src]);
			sb_puts(sb, ",\"vendor_default\":");
			jbool(sb, c->set[CC_PLOAM] == 0 ? 0 : c->vendor_default);
		}
		sb_putc(sb, '}');
	}
	sb_putc(sb, '}');
}

int co_cred_serial_wire(const char *s, u8 out[8])
{
	size_t n = strlen(s);
	if (n == 12) {
		for (int i = 0; i < 4; i++)
			if ((u8)s[i] < 0x21 || (u8)s[i] > 0x7e) return -1;
		for (int i = 0; i < 4; i++) {
			int a = hex_digit(s[4 + 2 * i]), b = hex_digit(s[5 + 2 * i]);
			if (a < 0 || b < 0) return -1;
			out[4 + i] = (u8)(a << 4 | b);
		}
		memcpy(out, s, 4);
		return 8;
	}
	if (n == 16) {
		for (int i = 0; i < 8; i++) {
			int a = hex_digit(s[2 * i]), b = hex_digit(s[2 * i + 1]);
			if (a < 0 || b < 0) return -1;
			out[i] = (u8)(a << 4 | b);
		}
		return 8;
	}
	return -1;
}

bool co_cred_ploam_is_default(const u8 b[10])
{
	for (int i = 0; i < 10; i++)
		if (b[i] != '0') return false;
	return true;
}
