/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_chip.c — see sfp_chip.h. PURE. */
#include "sfp_chip.h"
#include "crc32/crc32.h"
#include <errno.h>
#include <string.h>

u32 sfp_chip_target(const u8 copy[256], u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 set, int br, u8 target[256])
{
	memcpy(target, copy, 256);
	u32 ch = sfp_a0v_apply(target, want, set);       /* the registry's own placement; both checksums when a byte moved */
	if (br >= 0 && br <= 255 && target[SFP_BR_OFF] != (u8)br) {
		target[SFP_BR_OFF] = (u8)br;
		u8 b[96];
		memcpy(b, target, 96);
		sfp_checksums(b, 0);                     /* both sums, the one computation every writer uses */
		target[63] = b[63];
		target[95] = b[95];
		ch |= SFP_CHIP_BR_BIT;
	}
	return ch;
}

bool sfp_chip_field_byte(u32 i)
{
	return i == 12 || (i >= 20 && i <= 35) || (i >= 37 && i <= 59) || i == 63 || (i >= 68 && i <= 91) || i == 95;
}

/* ------------------------------------------------------------------------------------ SFP-CHIP-ENV: the boot loader's copy */
static int hexv(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

int sfp_enva0_parse(const char *v1, const char *v2, u8 out[128])
{
	const char *v[2] = { v1, v2 };
	for (int k = 0; k < 2; k++) if (!v[k] || !v[k][0]) return SFP_ENVA0_ABSENT;
	for (int k = 0; k < 2; k++) {
		if (strlen(v[k]) != SFP_ENVA0_HEX) return SFP_ENVA0_SHAPE;
		for (u32 i = 0; i < 64; i++) {
			int h = hexv(v[k][2 * i]), l = hexv(v[k][2 * i + 1]);
			if (h < 0 || l < 0) return SFP_ENVA0_SHAPE;
			out[64 * k + i] = (u8)(h << 4 | l);
		}
	}
	return 0;
}

u32 sfp_enva0_edit(const char *const cur[2], const char *const orig[2], const u8 target[128], char out[2][SFP_ENVA0_HEX + 1])
{
	static const char LO[] = "0123456789abcdef", UP[] = "0123456789ABCDEF";
	u8 have[128], was[128];
	bool og = orig && sfp_enva0_parse(orig[0], orig[1], was) == 0;
	u32 n = 0;
	if (sfp_enva0_parse(cur[0], cur[1], have)) return 0;
	for (int k = 0; k < 2; k++) {
		memcpy(out[k], cur[k], SFP_ENVA0_HEX);
		out[k][SFP_ENVA0_HEX] = 0;
	}
	for (u32 i = 0; i < 128; i++) {
		if (have[i] == target[i]) continue;
		char *d = out[i / 64] + 2 * (i % 64);
		if (og && was[i] == target[i]) {
			const char *o = orig[i / 64] + 2 * (i % 64);
			d[0] = o[0];
			d[1] = o[1];
		} else {
			const char *A = (d[0] >= 'A' && d[0] <= 'F') || (d[1] >= 'A' && d[1] <= 'F') ? UP : LO;
			d[0] = A[target[i] >> 4];
			d[1] = A[target[i] & 15];
		}
		n++;
	}
	return n;
}

int sfp_enva0_differs(const u8 img[128], const u8 copy[256])
{
	for (u32 i = 0; i < 128; i++) if (img[i] != copy[i] && !sfp_chip_field_byte(i)) return (int)i;
	return -1;
}

/* ------------------------------------------------------------------------------------ the journal */
static void be32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

void sfp_chip_jrn_build(u8 out[SFP_CHIP_JRN_LEN], const u8 before[256], const u8 target[256])
{
	memcpy(out, SFP_CHIP_JRN_MAGIC, 8);
	memcpy(out + 8, before, 256);
	memcpy(out + 264, target, 256);
	be32(out + 520, crc32_ieee(0, out, 520));
}

bool sfp_chip_jrn_parse(const u8 *buf, long n, u8 before[256], u8 target[256])
{
	if (n != (long)SFP_CHIP_JRN_LEN || memcmp(buf, SFP_CHIP_JRN_MAGIC, 8)) return false;
	u32 crc = (u32)buf[520] << 24 | (u32)buf[521] << 16 | (u32)buf[522] << 8 | buf[523];
	if (crc != crc32_ieee(0, buf, 520)) return false;
	memcpy(before, buf + 8, 256);
	memcpy(target, buf + 264, 256);
	return true;
}

/* ------------------------------------------------------------------------------------ the driver's report */
/* `key:` at the start of a line, then blanks; *v = the value */
static bool line_key(const char *l, const char *key, const char **v)
{
	while (*key) if (*l++ != *key++) return false;
	if (*l++ != ':') return false;
	while (*l == ' ') l++;
	*v = l;
	return true;
}
/* one word ending in ' ', '\n' or the end; copied into w (cap) — false when it is empty or does not fit */
static bool word(const char **p, char *w, u32 cap)
{
	u32 k = 0;
	while (**p == ' ') (*p)++;
	while (**p && **p != ' ' && **p != '\n' && **p != '\r') {
		if (k + 1 >= cap) return false;
		w[k++] = *(*p)++;
	}
	w[k] = 0;
	return k > 0;
}
static bool num(const char **p, u64 *out, u64 max)
{
	char w[24];
	u64 x = 0;
	if (!word(p, w, sizeof w)) return false;
	for (const char *c = w; *c; c++) {
		if (*c < '0' || *c > '9') return false;
		x = x * 10 + (u64)(*c - '0');
		if (x > max) return false;
	}
	*out = x;
	return true;
}
static bool label(const char **p, const char *want)
{
	char w[16];
	return word(p, w, sizeof w) && !strcmp(w, want);
}

static const char *const STATE_WORD[] = { "never", "ok", "refused", "failed" };

static bool parse_write(const char *v, struct sfp_chip_stats *s)
{
	char st[16], rs[20];
	u64 n[5], at;
	static const char *const LBL[5] = { "pages", "polls", "retries", "lost", "away" };
	if (!word(&v, st, sizeof st) || !word(&v, rs, sizeof rs)) return false;
	int state = -1;
	for (int i = 0; i < 4; i++) if (!strcmp(st, STATE_WORD[i])) state = i;
	if (state < 0) return false;
	bool dash = !strcmp(rs, "-");
	if ((state == SFP_CW_NEVER || state == SFP_CW_OK) != dash) return false;   /* "-" for never / ok, a word otherwise */
	for (int i = 0; i < 5; i++) if (!label(&v, LBL[i]) || !num(&v, &n[i], 0xffffffffu)) return false;
	if (!label(&v, "at_us") || !num(&v, &at, ~(u64)0 / 10)) return false;
	while (*v == ' ' || *v == '\r') v++;
	if (*v && *v != '\n') return false;
	s->state = state;
	strlcpy(s->reason, dash ? "" : rs, sizeof s->reason);
	s->pages = (u32)n[0]; s->polls = (u32)n[1]; s->retries = (u32)n[2]; s->lost = (u32)n[3]; s->away = (u32)n[4];
	s->at_us = at;
	s->have_write = true;
	return true;
}

void sfp_chip_stats_parse(const char *txt, struct sfp_chip_stats *out)
{
	struct sfp_chip_stats s;
	memset(&s, 0, sizeof s);
	s.wp = SFP_CWP_UNKNOWN;
	for (const char *l = txt; l && *l;) {
		const char *v;
		if (line_key(l, "chip_wp", &v)) {
			char w[12];
			if (word(&v, w, sizeof w)) {
				s.have_wp = !strcmp(w, "on") || !strcmp(w, "off") || !strcmp(w, "unknown");
				s.wp = !strcmp(w, "on") ? SFP_CWP_ON : !strcmp(w, "off") ? SFP_CWP_OFF : SFP_CWP_UNKNOWN;
			}
		} else if (line_key(l, "chip_write", &v)) {
			struct sfp_chip_stats t = s;
			if (parse_write(v, &t)) s = t;
		}
		while (*l && *l != '\n') l++;
		if (*l) l++;
	}
	*out = s;
}

const char *sfp_chip_state_word(int state)
{
	return state >= 0 && state < 4 ? STATE_WORD[state] : "never";
}

void sfp_chip_stats_lines(const char *txt, char *out, u32 cap)
{
	u32 k = 0;
	if (!cap) return;
	out[0] = 0;
	for (const char *l = txt; l && *l;) {
		const char *v;
		const char *e = l;
		while (*e && *e != '\n') e++;
		if (line_key(l, "chip_wp", &v) || line_key(l, "chip_write", &v)) {
			if (k && k + 1 < cap) out[k++] = '\n';
			for (const char *c = l; c < e && *c != '\r' && k + 1 < cap; c++) out[k++] = *c;
			out[k] = 0;
		}
		l = *e ? e + 1 : e;
	}
}

/* ------------------------------------------------------------------------------------ the reason words */
/* THE ONE TABLE of what a user reads for each reason (log lines, --chip-test). Plain words: what happened, and when it matters,
 * what to do. Never a value from the chip. */
static const struct { const char *word, *say; } SAY[] = {
	{ "target",          "the module refused the new content: only the six vendor fields, the bit rate and the two checksums may change" },
	{ "no_chip",         "no EEPROM chip with valid module data was found at A0h when the module started" },
	{ "second_device",   "the module's chip also answers at the second address (A2h), so it is not written" },
	{ "engine",          "the module itself answers the router at A0h, so there is no chip to write" },
	{ "router_unlocked", "the router has unlocked the module's EEPROM with its password; it is not written while unlocked" },
	{ "in_progress",     "another write to the chip was still running" },
	{ "bus_busy",        "the router kept the I2C bus busy; the write is tried again at the module's next start" },
	{ "wp_control",      "the chip's write protection could not be switched off; nothing was written" },
	{ "not_ready",       "the chip stopped answering during the write" },
	{ "nak",             "the chip refused the write: it is protected against writing in a way the module cannot switch off" },
	{ "unchanged",       "the chip took the bytes and kept what it held: it is protected against writing in a way the module cannot switch off" },
	{ "verify",          "the chip does not hold the values that were written" },
	{ "unread",          "the chip could not be read back after the write; it is checked again when the module next starts" },
	/* this program's own */
	{ "kernel",          "this firmware cannot write the chip" },
	{ "not_armed",       "writing the chip is switched off (sfp_eeprom.default.chip_write is not 1)" },
	{ "unreadable",      "the chip's content could not be read" },
	{ "journal",         "the record kept before a write could not be saved, so nothing was written" },
	{ "pending",         "an earlier write that did not finish has to be completed first" },
	{ "env_read",        "the U-Boot environment could not be read, so nothing was written" },
	{ "env_absent",      "this board's boot loader copies the chip from the U-Boot environment at every start, and that copy (eeproma0_1, eeproma0_2) is missing, so nothing was written" },
	{ "env_shape",       "this board's boot loader copies the chip from the U-Boot environment at every start, and that copy (eeproma0_1, eeproma0_2) is not two values of 128 hex digits, so nothing was written" },
	{ "env_differs",     "the boot loader's copy of the chip in the U-Boot environment differs from the chip in a byte the module may not change, so nothing was written" },
	{ "env_write",       "the boot loader's copy of the chip in the U-Boot environment could not be written, so the chip was not written either" },
	{ "env_verify",      "the U-Boot environment did not read back as written, so the chip was not written" },
	{ "busy",            "the module was busy; try again later" },
	{ "io",              "the write failed" },
	{ "error",           "the write could not be made" },
};

const char *sfp_chip_say(const char *w)
{
	for (u32 i = 0; w && i < ARRAY_LEN(SAY); i++) if (!strcmp(SAY[i].word, w)) return SAY[i].say;
	return SAY[ARRAY_LEN(SAY) - 1].say;
}

bool sfp_chip_word_known(const char *w)
{
	for (u32 i = 0; w && i < ARRAY_LEN(SAY); i++) if (!strcmp(SAY[i].word, w)) return true;
	return false;
}

const char *sfp_chip_errno_word(int err)
{
	switch (err) {
	case EINVAL: return "target";
	case ENODEV: return "no_chip";
	case ENXIO: return "second_device";
	case EAGAIN: return "bus_busy";
	case EBUSY: return "busy";
	case EIO: return "io";
	default: return "error";
	}
}

/* ------------------------------------------------------------------------------------ the status object */
struct out { char *p; u32 cap, n; bool over; };
static void put(struct out *o, const char *s)
{
	while (*s) {
		if (o->n + 1 >= o->cap) { o->over = true; return; }
		o->p[o->n++] = *s++;
	}
	o->p[o->n] = 0;
}
static void put_u(struct out *o, u64 v)
{
	char t[24];
	int k = 0;
	do t[k++] = (char)('0' + v % 10); while ((v /= 10));
	char r[24];
	for (int i = 0; i < k; i++) r[i] = t[k - 1 - i];
	r[k] = 0;
	put(o, r);
}
static void put_str_or_null(struct out *o, const char *s)
{
	if (!s || !*s) { put(o, "null"); return; }
	put(o, "\"");
	put(o, s);                                     /* words of this program's tables only: no character needs escaping */
	put(o, "\"");
}

static bool plain_word(const char *w)
{
	for (; *w; w++) if (!((*w >= 'a' && *w <= 'z') || (*w >= '0' && *w <= '9') || *w == '_')) return false;
	return true;
}

u32 sfp_chip_fmt(char *out, u32 cap, const struct sfp_chip_view *v)
{
	struct out o = { out, cap, 0, false };
	static const char *const JW[] = { "none", "pending", "bad" };
	const struct sfp_chip_stats *s = &v->st;
	if (!cap) return 0;
	out[0] = 0;
	put(&o, "\"chip_write\": { \"supported\": ");
	put(&o, v->supported ? "true" : "false");
	put(&o, ", \"why_not\": ");
	put_str_or_null(&o, v->supported ? NULL : v->why_not);
	put(&o, ", \"armed\": ");
	put(&o, v->armed ? "true" : "false");
	put(&o, ", \"state\": ");
	if (v->stop[0]) {                          /* the userland stopped before the driver: refused, its own word */
		put(&o, "\"refused\", \"reason\": ");
		put_str_or_null(&o, plain_word(v->stop) ? v->stop : "error");
		put(&o, ", \"at\": ");
		put_u(&o, v->stop_at_s);
		put(&o, ", \"pages\": 0, \"retries\": 0, \"lost\": 0, \"away\": 0");
	} else if (!s->have_write) {
		put(&o, "null, \"reason\": null, \"at\": null, \"pages\": null, \"retries\": null, \"lost\": null, \"away\": null");
	} else {
		put_str_or_null(&o, sfp_chip_state_word(s->state));
		put(&o, ", \"reason\": ");
		/* the driver's word as it said it — a newer driver's word this program does not know too; a word that is not a plain
		 * lower-case token (nothing a driver of ours prints) reads "error", so the document never needs an escape */
		put_str_or_null(&o, !s->reason[0] ? NULL : plain_word(s->reason) ? s->reason : "error");
		put(&o, ", \"at\": ");
		if (s->state == SFP_CW_NEVER || !s->at_us) put(&o, "null");
		else put_u(&o, s->at_us / 1000000u);
		put(&o, ", \"pages\": "); put_u(&o, s->pages);
		put(&o, ", \"retries\": "); put_u(&o, s->retries);
		put(&o, ", \"lost\": "); put_u(&o, s->lost);
		put(&o, ", \"away\": "); put_u(&o, s->away);
	}
	put(&o, ", \"journal\": \"");
	put(&o, JW[v->journal >= 0 && v->journal <= 2 ? v->journal : 0]);
	put(&o, "\" }");
	return o.over ? 0 : o.n;
}
