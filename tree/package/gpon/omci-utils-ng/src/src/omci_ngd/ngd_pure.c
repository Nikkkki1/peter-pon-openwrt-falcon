/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd.h"

/* ============================================================================================ config parse */
static const char *find_bytes(const char *h, size_t hn, const char *n, size_t nn)
{
	if (nn == 0) return h;
	if (hn < nn) return NULL;
	for (size_t i = 0; i + nn <= hn; i++) {
		const char *p = memchr(h + i, n[0], hn - nn + 1 - i);
		if (!p) return NULL;
		i = (size_t)(p - h);
		if (memcmp(p, n, nn) == 0) return p;
	}
	return NULL;
}

bool ngd_uci_val(const char *content, size_t len, const char *key, u8 *out, size_t max)
{
	char pat[64];
	strbuf sb;
	const char *p, *end;
	size_t clen, vlen, i = 0, j = 0;

	if (!content || !key || !out) return false;
	clen = strnlen(content, len);                /* strstr/strchr stop at the first NUL */
	sb_init(&sb, pat, sizeof pat);
	sb_puts(&sb, "option ");
	sb_puts(&sb, key);
	sb_puts(&sb, " '");
	if (!sb_ok(&sb)) return false;
	p = find_bytes(content, clen, pat, sb.len);
	if (!p) return false;
	p += sb.len;
	end = memchr(p, '\'', clen - (size_t)(p - content));
	if (!end) return false;
	vlen = (size_t)(end - p);
	while (i < vlen && j < max) {
		if (p[i] == '\\' && i + 1 < vlen && p[i + 1] == '0') {
			out[j++] = 0;
			i += 2;
		} else {
			out[j++] = (u8)p[i++];
		}
	}
	return true;
}

#include "omng_ident.h"
#include "str/str.h"
#include "parse/parse.h"
#include "mono/mono.h"
#include <string.h>
u32 ngd_trace_enabled(const char *buf, size_t len)
{
	u8 b[NGD_LIM_FLAG];
	static const char *const off[] = { "0", "no", "off", "false", "disabled" };
	memset(b, 0, sizeof b);
	if (!ngd_uci_val(buf, len, "omci_record", b, sizeof b)) return 1u;          /* absent: record (the default) */
	for (u32 i = 0; i < ARRAY_LEN(off); i++)
		if (str_eq((const char *)b, off[i])) return 0u;
	return 1u;
}

/* ============================================================================================ OLT-G attribute text */
u32 ngd_attr_text(const u8 *b, u32 n, char *out)
{
	static const char hx[] = "0123456789abcdef";
	u32 k = 0;
	while (n && b[n - 1] == 0) n--;
	for (u32 i = 0; i < n; i++) {
		u8 c = b[i];
		if (c >= 0x20 && c < 0x7f && c != '\\') {
			out[k++] = (char)c;
		} else {
			out[k++] = '\\';
			out[k++] = 'x';
			out[k++] = hx[c >> 4];
			out[k++] = hx[c & 15];
		}
	}
	out[k] = 0;
	return k;
}

/* ============================================================================================ error ring */
u32 ngd_ring_read(const struct omio_stats *pg, struct ngd_err out[OMIO_ERR_SLOTS])
{
	u32 head = pg->err_head, got = 0;
	for (u32 k = 0; k < OMIO_ERR_SLOTS && k < head; k++) {
		u32 n = head - 1u - k, want = 2u * n + 2u, clk, me, info;
		const struct omio_err *e = &pg->err[n % OMIO_ERR_SLOTS];
		if (want == 0u) continue;                      /* record 2^31-1: its seq wrapped to "never written" */
		if (e->seq != want) continue;                  /* another lap's record, or never written */
		clk = e->clock_s;
		me = e->me;
		info = e->info;
		if ((info >> 16) > 1u || ((info >> 8) & 0xffu) > 31u || (info & 0xffu) == 0 || (info & 0xffu) > 15u) continue;
		out[got].dir = info >> 16;
		out[got].action = (info >> 8) & 0xffu;
		out[got].result = info & 0xffu;
		out[got].cls = me >> 16;
		out[got].inst = me & 0xffffu;
		out[got].clock_s = clk;
		got++;
	}
	return got;
}

void ngd_hex8(const u8 olt[4], char out[9])
{
	static const char hx[] = "0123456789abcdef";
	for (int i = 0; i < 4; i++) {
		out[2 * i] = hx[olt[i] >> 4];
		out[2 * i + 1] = hx[olt[i] & 15];
	}
	out[8] = 0;
}

u32 ngd_udec(u32 v, char out[11])
{
	char t[10];
	u32 n = 0, k = 0;
	do t[n++] = (char)('0' + v % 10u); while ((v /= 10u) != 0);
	while (n) out[k++] = t[--n];
	out[k] = 0;
	return k;
}

/* ============================================================================================ state */
/* omcid.json's text (our own renderer: no white space, the key order fixed) — the envelope's "tool":"omcid" and "pid" */
static const char *find_n(const char *h, size_t hn, const char *n)
{
	size_t nn = strlen(n);
	for (size_t i = 0; nn <= hn && i <= hn - nn; i++)
		if (h[i] == n[0] && !memcmp(h + i, n, nn)) return h + i;
	return NULL;
}

static bool dec_field(const char *p, const char *end, const char *key, u64 *out)
{
	const char *k = find_n(p, (size_t)(end - p), key), *v;
	u64 x = 0;
	u32 d = 0;
	if (!k) return false;
	for (v = k + strlen(key); v < end && *v >= '0' && *v <= '9' && d < 19u; v++, d++) x = x * 10u + (u64)(*v - '0');
	if (!d) return false;
	*out = x;
	return true;
}

bool ngd_omcid_facts_parse(const char *doc, size_t len, struct ngd_omcid_facts *f)
{
	u64 v = 0;
	memset(f, 0, sizeof *f);
	if (!doc || !find_n(doc, len, "\"tool\":\"omcid\"") || !dec_field(doc, doc + len, "\"pid\":", &v) || !v || v > 0x7fffffffu)
		return false;
	f->pid = (u32)v;
	return true;
}

u32 ngd_state_instance(struct ngd_state *s, u32 pid)
{
	if (!pid || pid == s->last_pid) return 0;
	s->instances++;
	s->last_pid = pid;
	return NGD_OBS_INSTANCE;
}

u32 ngd_state_olt(struct ngd_state *s, bool known, u32 mask, const u8 *vendor, const u8 *equip, const u8 *version)
{
	if (vendor && (known || (mask & 0x8000u))) {
		memcpy(s->olt, vendor, 4);
		s->have_olt = 1;
	}
	if (equip && (mask & 0x4000u)) {
		memcpy(s->olt_equip, equip, OMIO_OLT_EQUIP_LEN);
		s->have_equip = 1;
	}
	if (version && (mask & 0x2000u)) {
		memcpy(s->olt_version, version, OMIO_OLT_VERSION_LEN);
		s->have_version = 1;
	}
	if (!known) return 0;
	s->olts++;
	return NGD_OBS_OLT;
}

/* ============================================================================================ omcid's events (ngd.h) */
static void jkey_u(strbuf *sb, const char *k, u32 v, bool comma);
u32 ngd_omcid_event(struct ngd_state *s, const struct ngd_ub_ev *ev, u32 now_s)
{
	switch (ev->kind) {
	case NGD_UB_UP:
		return NGD_OE_UP;
	case NGD_UB_DOWN:
		return NGD_OE_DOWN;
	case NGD_UB_MIB_RESET:
		if (!str_eq(ev->word, "olt")) return 0;    /* a re-registration's, a CLI's rebuild: not the provider's cycle */
		s->resets++;
		s->last_reset_s = ev->mono_ms ? (u32)(ev->mono_ms / 1000u) : now_s;
		return NGD_OE_RESET;
	case NGD_UB_OLT:
		if (!str_eq(ev->word, "olt")) return 0;    /* an rmr / simulate replay of an OLT-G Set: not the provider's */
		ngd_state_olt(s, ev->known, ev->mask, ev->have_vendor ? ev->vendor : NULL, ev->have_equip ? ev->equip : NULL,
			      ev->have_version ? ev->version : NULL);
		return NGD_OE_STATE;
	default:
		return 0;
	}
}

static const struct { const char *k; size_t off; } state_keys[] = {
	{ "last_pid", offsetof(struct ngd_state, last_pid) },
	{ "instances", offsetof(struct ngd_state, instances) },
	{ "resets", offsetof(struct ngd_state, resets) },
	{ "olts", offsetof(struct ngd_state, olts) },
	{ "last_reset_s", offsetof(struct ngd_state, last_reset_s) },
};

static void put_hex(strbuf *sb, const char *key, const u8 *b, u32 n)
{
	sb_puts(sb, key);
	sb_puthex(sb, b, n);
	sb_putc(sb, '\n');
}

u32 ngd_state_format(const struct ngd_state *s, char *buf, u32 cap)
{
	strbuf sb;
	char d[11], h[9];
	sb_init(&sb, buf, cap);
	for (u32 i = 0; i < ARRAY_LEN(state_keys); i++) {
		u32 v;
		memcpy(&v, (const u8 *)s + state_keys[i].off, 4);
		ngd_udec(v, d);
		sb_puts(&sb, state_keys[i].k);
		sb_putc(&sb, '=');
		sb_puts(&sb, d);
		sb_putc(&sb, '\n');
	}
	if (s->have_olt) {
		ngd_hex8(s->olt, h);
		sb_puts(&sb, "olt=");
		sb_puts(&sb, h);
		sb_putc(&sb, '\n');
	}
	/* the OLT-G attributes the OLT set (not secrets): a daemon restart must not forget them — the OLT does not resend */
	if (s->have_equip) put_hex(&sb, "olt_equip=", s->olt_equip, OMIO_OLT_EQUIP_LEN);
	if (s->have_version) put_hex(&sb, "olt_version=", s->olt_version, OMIO_OLT_VERSION_LEN);
	return sb_ok(&sb) ? sb.len : 0;
}

static bool parse_dec(const char *p, const char *e, u32 *out)
{
	u64 v = 0;
	if (p == e) return false;
	for (; p < e; p++) {
		if (*p < '0' || *p > '9') return false;
		v = v * 10u + (u64)(*p - '0');
		if (v > 0xffffffffull) return false;
	}
	*out = (u32)v;
	return true;
}

/* (not lib/base's hex_digit: this reader takes LOWERCASE only — the text it reads back is our renderer's, which writes no A-F) */
static int hexval(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return -1;
}

/* exactly 2n lowercase hex digits in [p, e) -> out[0..n); false (out untouched) otherwise */
static bool ngd_parse_hex(const char *p, const char *e, u8 *out, u32 n)
{
	u8 t[OMIO_OLT_EQUIP_LEN];
	if (n > sizeof t || e - p != (long)(2u * n)) return false;
	for (u32 i = 0; i < n; i++) {
		int a = hexval(p[2 * i]), b = hexval(p[2 * i + 1]);
		if (a < 0 || b < 0) return false;
		t[i] = (u8)(a << 4 | b);
	}
	memcpy(out, t, n);
	return true;
}

u32 ngd_state_parse(struct ngd_state *s, const char *buf, size_t len)
{
	const char *p = buf, *end = buf + len;
	u32 taken = 0;
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		const char *le = nl ? nl : end;
		const char *eq = memchr(p, '=', (size_t)(le - p));
		if (eq) {
			size_t kl = (size_t)(eq - p);
			for (u32 i = 0; i < ARRAY_LEN(state_keys); i++) {
				u32 v;
				if (strlen(state_keys[i].k) == kl && memcmp(state_keys[i].k, p, kl) == 0 &&
				    parse_dec(eq + 1, le, &v)) {
					memcpy((u8 *)s + state_keys[i].off, &v, 4);
					taken++;
				}
			}
			if (kl == 3 && memcmp(p, "olt", 3) == 0 && ngd_parse_hex(eq + 1, le, s->olt, 4)) {
				s->have_olt = 1;
				taken++;
			}
			if (kl == 9 && memcmp(p, "olt_equip", 9) == 0 &&
			    ngd_parse_hex(eq + 1, le, s->olt_equip, OMIO_OLT_EQUIP_LEN)) {
				s->have_equip = 1;
				taken++;
			}
			if (kl == 11 && memcmp(p, "olt_version", 11) == 0 &&
			    ngd_parse_hex(eq + 1, le, s->olt_version, OMIO_OLT_VERSION_LEN)) {
				s->have_version = 1;
				taken++;
			}
		}
		p = nl ? nl + 1 : end;
	}
	return taken;
}

void ngd_tally_init(struct ngd_tally *t)
{
	memset(t, 0, sizeof *t);
}

static bool tally_write(u32 action)
{
	return action == OMIO_ACT_CREATE || action == OMIO_ACT_DELETE || action == OMIO_ACT_SET;
}

/* one answer counted: its entry, else a free one, else the READ entry seen longest ago (never a write of the cycle) */
static void tally_add(struct ngd_tally *t, u32 cls, u32 inst, u32 action, u32 result, u32 clk)
{
	u32 i, victim = NGD_TALLY_N;
	for (i = 0; i < t->n; i++) {
		struct ngd_tally_e *e = &t->e[i];
		if (e->cls == cls && e->inst == inst && e->action == action && e->result == result) {
			e->n++;
			e->last_s = clk;
			t->gen++;
			return;
		}
	}
	if (t->n < NGD_TALLY_N) {
		victim = t->n++;
	} else {
		for (i = 0; i < NGD_TALLY_N; i++)
			if (!tally_write(t->e[i].action) && (victim == NGD_TALLY_N || t->e[i].last_s < t->e[victim].last_s))
				victim = i;
		if (victim == NGD_TALLY_N) {
			t->dropped++;
			t->gen++;
			return;
		}
		t->dropped += t->e[victim].n;            /* the evicted entry's answers are no longer counted */
	}
	t->e[victim] = (struct ngd_tally_e){ (u16)cls, (u16)inst, (u8)action, (u8)result, 0, 1u, clk, clk };
	t->gen++;
}

static void forget_writes(struct ngd_tally *t)
{
	u32 k = 0;
	for (u32 i = 0; i < t->n; i++)
		if (!tally_write(t->e[i].action)) t->e[k++] = t->e[i];
	if (k != t->n) t->gen++;
	t->n = k;
}

static void tally_read(struct ngd_tally *t, const struct omio_stats *pg, u32 since_s)
{
	u32 head = pg->err_head, n = t->err_seen;
	if (head - n > OMIO_ERR_SLOTS) {             /* overrun: the ring overwrote records before they were read */
		t->lost += head - n - OMIO_ERR_SLOTS;
		t->gen++;
		n = head - OMIO_ERR_SLOTS;
	}
	for (; n != head; n++) {
		const struct omio_err *r = &pg->err[n % OMIO_ERR_SLOTS];
		u32 want = 2u * n + 2u, clk = r->clock_s, me = r->me, info = r->info, dir, act, res;
		if (want == 0u || r->seq != want) {
			t->lost++;                           /* overwritten by a later lap, or never written */
			t->gen++;
			continue;
		}
		dir = info >> 16;
		act = (info >> 8) & 0xffu;
		res = info & 0xffu;
		if (dir != OMIO_DIR_UP || act > 31u || res == 0u || res == 6u || res > 15u) continue;
		if (tally_write(act) && clk < since_s) continue;
		tally_add(t, me >> 16, me & 0xffffu, act, res, clk);
	}
	t->err_seen = head;
}

void ngd_tally_baseline(struct ngd_tally *t, const struct omio_stats *pg)
{
	u32 resets;
	ngd_tally_init(t);
	if (!pg) return;
	resets = pg->mib_reset;
	t->seen = true;
	t->partial = false;
	t->resets_seen = resets;
	t->cycle_s = resets ? pg->mib_reset_last_s : 0u;
	t->err_seen = pg->err_head;
	t->gen++;
}

void ngd_tally_sync(struct ngd_tally *t, const struct omio_stats *pg)
{
	u32 resets;
	if (!pg) return;
	resets = pg->mib_reset;
	if (!t->seen) {
		/* the first look: what the ring holds now. Answered before this daemon read it = partial (a restarted omci_ngd) */
		u32 head = pg->err_head;
		t->seen = true;
		t->partial = head != 0u || resets != 0u;
		t->resets_seen = resets;
		t->cycle_s = resets ? pg->mib_reset_last_s : 0u;
		t->err_seen = head > OMIO_ERR_SLOTS ? head - OMIO_ERR_SLOTS : 0u;
		tally_read(t, pg, t->cycle_s);
		t->gen++;
		return;
	}
	if (resets != t->resets_seen) {
		t->cycle_s = pg->mib_reset_last_s;
		forget_writes(t);
		tally_read(t, pg, t->cycle_s + 1u);
		t->resets_seen = resets;
		t->gen++;
	}
	tally_read(t, pg, 0u);
}

void ngd_tally_json(strbuf *sb, const struct ngd_tally *t)
{
	if (!t) {
		sb_puts(sb, "null");
		return;
	}
	sb_puts(sb, "{\"partial\":");
	omng_json_bool(sb, t->partial);
	jkey_u(sb, "lost", t->lost, true);
	jkey_u(sb, "dropped", t->dropped, true);
	jkey_u(sb, "cycle_s", t->cycle_s, true);
	sb_puts(sb, ",\"items\":[");
	for (u32 i = 0; i < t->n && i < NGD_TALLY_N; i++) {
		const struct ngd_tally_e *e = &t->e[i];
		sb_puts(sb, i ? ",{" : "{");
		jkey_u(sb, "class", e->cls, false);
		jkey_u(sb, "instance", e->inst, true);
		jkey_u(sb, "action", e->action, true);
		jkey_u(sb, "result", e->result, true);
		jkey_u(sb, "n", e->n, true);
		jkey_u(sb, "first_s", e->first_s, true);
		jkey_u(sb, "last_s", e->last_s, true);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "]}");
}

/* ============================================================================================ ngd.json */
static void jkey_u(strbuf *sb, const char *k, u32 v, bool comma)
{
	if (comma) sb_putc(sb, ',');
	omng_json_key(sb, k);
	sb_putu(sb, v);
}

static void jarr(strbuf *sb, const char *k, const u32 *v, u32 n)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	sb_putc(sb, '[');
	for (u32 i = 0; i < n; i++) sb_printf(sb, i ? ",%u" : "%u", v[i]);
	sb_putc(sb, ']');
}

static void jdir(strbuf *sb, const struct omio_dir_stats *d)
{
	u32 msgs = 0, errs = 0;
	for (u32 i = 0; i < 32; i++) msgs += d->action[i];
	for (u32 i = 1; i < 16; i++) errs += d->result[i];
	sb_putc(sb, '{');
	jkey_u(sb, "messages", msgs, false);
	jkey_u(sb, "last_s", d->last_s, true);
	jkey_u(sb, "ar", d->arak[2] + d->arak[3], true);
	jkey_u(sb, "ak", d->arak[1] + d->arak[3], true);
	jkey_u(sb, "neither", d->arak[0], true);
	jkey_u(sb, "extended", d->extended, true);
	jkey_u(sb, "errors", errs, true);
	jarr(sb, "actions", d->action, 32);
	jarr(sb, "results", d->result, 16);
	sb_putc(sb, '}');
}

/* ,"key":"<ngd_attr_text>" or ,"key":null */
static void attr(strbuf *sb, const char *k, const u8 *b, u32 n)
{
	char txt[4u * OMIO_OLT_EQUIP_LEN + 1u];
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (!b || n > OMIO_OLT_EQUIP_LEN) {
		sb_puts(sb, "null");
		return;
	}
	ngd_attr_text(b, n, txt);
	omng_json_str(sb, txt);
}

/* omci_counters.h's list (the slot order of the page) */
static const u16 me_list[OMIO_ME_NAMED] = { OMIO_ME_LIST };

void ngd_omci_json(strbuf *sb, const struct omio_stats *pg, const struct ngd_err *errs, u32 nerr, const struct ngd_tally *tally)
{
	sb_puts(sb, "{\"page\":{");
	jkey_u(sb, "created_s", pg->created_s, false);
	jkey_u(sb, "attaches", pg->attaches, true);
	sb_puts(sb, "},\"down\":");
	jdir(sb, &pg->dir[OMIO_DIR_DOWN]);
	sb_puts(sb, ",\"up\":");
	jdir(sb, &pg->dir[OMIO_DIR_UP]);
	jkey_u(sb, "short", pg->short_msg, true);
	jkey_u(sb, "other_dev", pg->other_dev, true);
	jkey_u(sb, "send_fail", pg->send_fail, true);
	sb_puts(sb, ",\"mib\":{");
	jkey_u(sb, "resets", pg->mib_reset, false);
	jkey_u(sb, "last_reset_s", pg->mib_reset_last_s, true);
	jkey_u(sb, "uploads", pg->mib_upload, true);
	jkey_u(sb, "last_upload_s", pg->mib_upload_last_s, true);
	sb_puts(sb, "},\"me\":{");
	for (u32 slot = 1; slot <= OMIO_ME_SLOTS; slot++) {
		u32 k = slot % OMIO_ME_SLOTS;                  /* the listed classes in order, then "other" (slot 0) */
		const u32 *c = pg->me[k];
		if (slot > 1) sb_putc(sb, ',');
		if (k) sb_printf(sb, "\"%u\":", (u32)me_list[k - 1]);
		else sb_puts(sb, "\"other\":");
		sb_putc(sb, '{');
		jkey_u(sb, "create", c[OMIO_ME_CREATE], false);
		jkey_u(sb, "delete", c[OMIO_ME_DELETE], true);
		jkey_u(sb, "set", c[OMIO_ME_SET], true);
		jkey_u(sb, "err", c[OMIO_ME_ERR], true);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "},\"last_errors\":[");
	for (u32 i = 0; errs && i < nerr && i < OMIO_ERR_SLOTS; i++) {
		const struct ngd_err *e = &errs[i];
		sb_puts(sb, i ? ",{\"direction\":" : "{\"direction\":");
		omng_json_str(sb, e->dir == OMIO_DIR_UP ? "up" : "down");
		jkey_u(sb, "class", e->cls, true);
		jkey_u(sb, "instance", e->inst, true);
		jkey_u(sb, "action", e->action, true);
		jkey_u(sb, "result", e->result, true);
		jkey_u(sb, "clock_s", e->clock_s, true);
		sb_putc(sb, '}');
	}
	/* the session's refusal tally */
	sb_puts(sb, "],\"refused\":");
	ngd_tally_json(sb, tally);
	sb_putc(sb, '}');
}

#define OMCI_PARSE_FIXED (2u + 2u * 55u + 3u + 4u + 4u * OMIO_ME_SLOTS)   /* 171 numbers before last_errors */
int ngd_omci_parse(const char *doc, u32 len, struct omio_stats *out, char *scratch, u32 scap)
{
	static const char key[] = "\"omci_stats\":{", stop[] = "],\"refused\":";
	u32 v[OMCI_PARSE_FIXED + 6u * OMIO_ERR_SLOTS], nv = 0, i, k, nerr;
	const char *sec, *p, *end = doc + len, *last = "";
	u32 lastn = 0;
	const char *cut;
	strbuf sb;
	if (!doc || !out || !scratch || !(sec = find_n(doc, len, key)))
		return -1;
	sec += sizeof key - 2u;                                    /* at the section's '{' */
	for (p = sec; p < end;) {
		if (*p == '"') {
			const char *vb = ++p, *q = vb;
			while (q < end && *q != '"' && *q != '\\') q++;
			if (q >= end || *q != '"') return -1;              /* the renderer writes no escape in this section */
			p = q + 1;
			if (p < end && *p == ':') {                        /* a key */
				last = vb;
				lastn = (u32)(q - vb);
				if (lastn == 7u && !memcmp(last, "refused", 7)) break;
				p++;
			} else if (lastn == 9u && !memcmp(last, "direction", 9)) {   /* a value: only the direction words count */
				if (nv >= ARRAY_LEN(v)) return -1;
				if (q - vb == 2 && !memcmp(vb, "up", 2)) v[nv++] = 1u;
				else if (q - vb == 4 && !memcmp(vb, "down", 4)) v[nv++] = 0u;
				else return -1;
			}
			continue;
		}
		if (*p >= '0' && *p <= '9') {
			u64 x = 0;
			u32 d = 0;
			while (p < end && *p >= '0' && *p <= '9') {
				x = x * 10u + (u64)(*p - '0');
				if (++d > 10u || x > 0xffffffffu) return -1;
				p++;
			}
			if (nv >= ARRAY_LEN(v)) return -1;
			v[nv++] = (u32)x;
			continue;
		}
		p++;
	}
	if (p >= end || nv < OMCI_PARSE_FIXED || (nv - OMCI_PARSE_FIXED) % 6u)
		return -1;
	nerr = (nv - OMCI_PARSE_FIXED) / 6u;
	memset(out, 0, sizeof *out);
	i = 0;
	out->created_s = v[i++];
	out->attaches = v[i++];
	for (k = 0; k < 2u; k++) {                                 /* down, then up: jdir's order */
		struct omio_dir_stats *d = &out->dir[k == 0 ? OMIO_DIR_DOWN : OMIO_DIR_UP];
		i++;                                                   /* messages: the sum of actions (checked by the re-render) */
		d->last_s = v[i++];
		d->arak[2] = v[i++];                                   /* ar = arak[2] + arak[3]: any split renders the same */
		d->arak[1] = v[i++];                                   /* ak = arak[1] + arak[3] */
		d->arak[0] = v[i++];
		d->extended = v[i++];
		i++;                                                   /* errors: the sum of results 1..15 */
		for (u32 a = 0; a < 32u; a++) d->action[a] = v[i++];
		for (u32 r = 0; r < 16u; r++) d->result[r] = v[i++];
	}
	out->short_msg = v[i++];
	out->other_dev = v[i++];
	out->send_fail = v[i++];
	out->mib_reset = v[i++];
	out->mib_reset_last_s = v[i++];
	out->mib_upload = v[i++];
	out->mib_upload_last_s = v[i++];
	for (u32 slot = 1; slot <= OMIO_ME_SLOTS; slot++)          /* the listed classes in order, then "other" */
		for (u32 c = 0; c < 4u; c++) out->me[slot % OMIO_ME_SLOTS][c] = v[i++];
	out->err_head = nerr;
	for (k = 0; k < nerr; k++, i += 6u) {                      /* newest first: record nerr-1-k */
		u32 n = nerr - 1u - k;
		struct omio_err *e = &out->err[n % OMIO_ERR_SLOTS];
		e->seq = 2u * n + 2u;
		e->info = v[i] << 16 | (v[i + 3] & 0xffu) << 8 | (v[i + 4] & 0xffu);
		e->me = v[i + 1] << 16 | (v[i + 2] & 0xffffu);
		e->clock_s = v[i + 5];
	}
	{	/* the proof: the renderer gives the section's own bytes back */
		static struct ngd_err errs[OMIO_ERR_SLOTS];
		u32 ne = ngd_ring_read(out, errs);
		sb_init(&sb, scratch, scap);
		ngd_omci_json(&sb, out, errs, ne, NULL);
		if (!sb_ok(&sb) || !(cut = find_n(sb.buf, sb.len, stop)))
			return -1;
		k = (u32)(cut - sb.buf) + (u32)(sizeof stop - 1u);
		if ((u32)(end - sec) < k || memcmp(sec, sb.buf, k))
			return -1;
	}
	return 0;
}

void ngd_json_body(strbuf *sb, const struct ngd_json_in *in)
{
	const struct ngd_state *s = in->st;
	char hex[9], asc[5];

	omng_env_open(sb, "omci_ngd", NGD_VERSION, in->pid);
	sb_puts(sb, ",\"omci_ngd\":{\"state\":{");
	jkey_u(sb, "last_pid", s->last_pid, false);
	jkey_u(sb, "instances", s->instances, true);
	jkey_u(sb, "resets", s->resets, true);
	jkey_u(sb, "olts", s->olts, true);
	jkey_u(sb, "last_reset_s", s->last_reset_s, true);
	sb_puts(sb, "},\"olt\":{\"known\":");
	omng_json_bool(sb, s->have_olt != 0);
	if (s->have_olt) {
		ngd_hex8(s->olt, hex);
		for (int i = 0; i < 4; i++) asc[i] = (s->olt[i] >= 0x20 && s->olt[i] < 0x7f) ? (char)s->olt[i] : '.';
		asc[4] = 0;
	} else {
		hex[0] = asc[0] = 0;
	}
	sb_puts(sb, ",\"hex\":");
	omng_json_str(sb, hex);
	sb_puts(sb, ",\"ascii\":");
	omng_json_str(sb, asc);
	attr(sb, "vendor_id", s->have_olt ? s->olt : NULL, OMIO_OLT_VENDOR_LEN);
	attr(sb, "equipment_id", s->have_equip ? s->olt_equip : NULL, OMIO_OLT_EQUIP_LEN);
	attr(sb, "olt_version", s->have_version ? s->olt_version : NULL, OMIO_OLT_VERSION_LEN);
	sb_puts(sb, "},\"trace\":{\"present\":");
	omng_json_bool(sb, in->trace_present != 0);
	jkey_u(sb, "records", in->trace_records, true);
	sb_puts(sb, ",\"enabled\":");
	omng_json_bool(sb, in->trace_enabled != 0);
	sb_putc(sb, '}');
	{
		static const char *const evn[NGD_UB_EVENTS] = { "mib_reset", "olt_identity" };
		static const struct ngd_ub_view none;
		const struct ngd_ub_view *u = in->ub ? in->ub : &none;
		sb_puts(sb, ",\"ubus\":{\"connected\":");
		omng_json_bool(sb, u->up);
		sb_puts(sb, ",\"subscribed\":");
		omng_json_bool(sb, u->subscribed);
		jkey_u(sb, "connects", u->connects, true);
		jkey_u(sb, "lost", u->lost, true);
		jkey_u(sb, "timeouts", u->sync_timeouts, true);
		jkey_u(sb, "objects", u->objects, true);
		jkey_u(sb, "removed", u->removed, true);
		jkey_u(sb, "bad", u->bad, true);
		sb_puts(sb, ",\"events\":{");
		for (u32 i = 0; i < NGD_UB_EVENTS; i++) jkey_u(sb, evn[i], u->events[i], i != 0);
		sb_puts(sb, "}}");
	}
	sb_puts(sb, "}");
}
