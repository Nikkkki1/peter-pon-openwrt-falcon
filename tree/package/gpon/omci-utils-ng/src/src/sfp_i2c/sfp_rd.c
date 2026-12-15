/* SPDX-License-Identifier: GPL-2.0-only */
#include "sfp_rd.h"
#include "base/base.h"
#include <string.h>

const struct sfp_rd_bucket sfp_rd_buckets[2][SFP_RD_NB_MAX] = {
	{ { "identity", 0, 128 }, { "vendor", 128, 256 }, { 0, 0, 0 } },
	{ { "thresholds", 0, 96 }, { "ddm_status", 96, 128 }, { "upper", 128, 256 } },
};
const u8 sfp_rd_nb[2] = { 2, 3 };

void sfp_rd_account(struct sfp_rd_minor *m, int minor, int rc, const u8 flags[256], u32 now_s)
{
	if (minor < 0 || minor > 1) return;
	if (rc != 0) { m->valid = false; return; }
	m->valid = true;
	m->drains++;
	for (u32 k = 0; k < sfp_rd_nb[minor]; k++) {
		const struct sfp_rd_bucket *b = &sfp_rd_buckets[minor][k];
		u32 n = 0;
		for (u32 i = b->lo; i < b->hi; i++) if (flags[i]) n++;
		m->b[k].present = n;
		if (n) { m->b[k].drains_seen++; m->b[k].last_seen_s = now_s; }
	}
}

/* ---- a bounded appender (no printf: the daemon's head is built without it) ---- */
struct rd_out { char *o; u32 cap, n; bool ovf; };
static void put(struct rd_out *w, const char *s)
{
	while (*s) {
		if (w->n + 1 >= w->cap) { w->ovf = true; return; }
		w->o[w->n++] = *s++;
	}
}
static void put_u64(struct rd_out *w, u64 v)
{
	char t[24], r[24];
	int n = 0;
	do t[n++] = (char)('0' + (int)(v % 10)); while ((v /= 10));
	for (int i = 0; i < n; i++) r[i] = t[n - 1 - i];
	r[n] = 0;
	put(w, r);
}
static void put_u(struct rd_out *w, u32 v) { put_u64(w, v); }
static u32 done(struct rd_out *w)
{
	if (w->ovf || w->n >= w->cap) return 0;
	w->o[w->n] = 0;
	return w->n;
}

u32 sfp_rd_fmt(char *out, u32 cap, const struct sfp_rd_minor m[2])
{
	struct rd_out w = { out, cap, 0, false };
	put(&w, "\"host_reads\": { ");
	for (int minor = 0; minor < 2; minor++) {
		put(&w, minor ? ", \"a2\": " : "\"a0\": ");
		if (!m[minor].valid) { put(&w, "null"); continue; }
		put(&w, "{ \"drains\": "); put_u(&w, m[minor].drains);
		for (u32 k = 0; k < sfp_rd_nb[minor]; k++) {
			const struct sfp_rd_bstate *s = &m[minor].b[k];
			put(&w, ", \""); put(&w, sfp_rd_buckets[minor][k].name);
			put(&w, "\": { \"present\": "); put_u(&w, s->present);
			put(&w, ", \"drains_seen\": "); put_u(&w, s->drains_seen);
			put(&w, ", \"last_seen_s\": ");
			if (s->drains_seen) put_u(&w, s->last_seen_s); else put(&w, "null");
			put(&w, " }");
		}
		put(&w, " }");
	}
	put(&w, " }");
	return done(&w);
}

/* ---- /proc/driver/sfp_i2c/stats ---- */
static bool key_is(const char *line, const char *key, const char **val)
{
	while (*key) if (*line++ != *key++) return false;
	if (*line++ != ':') return false;
	while (*line == ' ' || *line == '\t') line++;
	*val = line;
	return true;
}
static bool word_is(const char *v, const char *w)
{
	while (*w) if (*v++ != *w++) return false;
	return *v == '\n' || *v == 0 || *v == '\r' || *v == ' ';
}
/* decimal u32, then end of line */
static bool dec_u32(const char *v, u32 *out)
{
	u64 x = 0;
	int n = 0;
	while (*v >= '0' && *v <= '9') { x = x * 10 + (u64)(*v - '0'); if (x > 0xffffffffull) return false; v++; n++; }
	if (!n || !(*v == '\n' || *v == 0 || *v == '\r')) return false;
	*out = (u32)x;
	return true;
}

static int census_word(const char *v)
{
	return word_is(v, "free") ? SFP_CENSUS_FREE : word_is(v, "occupied") ? SFP_CENSUS_OCCUPIED : SFP_CENSUS_UNKNOWN;
}

int sfp_census_parse(const char *txt, struct sfp_census *out)
{
	struct sfp_census r;
	bool any = false;
	memset(&r, 0, sizeof r);
	for (const char *l = txt; l && *l;) {
		const char *v;
		if (key_is(l, "host_census", &v)) {
			r.ran = word_is(v, "ran");
			r.nodrive = word_is(v, "not") && word_is(v + 4, "measured");
			any = true;
		}
		else if (key_is(l, "host_a0", &v)) { r.v[0] = census_word(v); any = true; }
		else if (key_is(l, "host_a2", &v)) { r.v[1] = census_word(v); any = true; }
		else if (key_is(l, "host_a0_read", &v)) r.a0_read = word_is(v, "yes");
		else if (key_is(l, "contention", &v) || key_is(l, "foreign_ack", &v)) {
			u32 x[2] = { 0, 0 };
			bool c = l[0] == 'c';
			for (int k = 0; k < 2; k++) {
				while (*v == ' ') v++;
				while (*v >= '0' && *v <= '9') x[k] = x[k] * 10 + (u32)(*v++ - '0');
			}
			u32 *dst = c ? r.contention : r.foreign_ack;
			dst[0] = x[0];
			dst[1] = x[1];
		} else if (key_is(l, "bank", &v)) {
			u32 x[2] = { 0, 0 };
			int ok = 0;
			for (int k = 0; k < 2; k++) {
				int nd = 0;
				while (*v == ' ') v++;
				for (;; v++, nd++) {
					char ch = *v;
					int dg = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : -1;
					if (dg < 0) break;
					x[k] = x[k] * 16 + (u32)dg;
				}
				ok += nd >= 1 && nd <= 2;
			}
			if (ok == 2) {
				r.bank[0] = (u8)x[0];
				r.bank[1] = (u8)x[1];
				r.have_bank = true;
			}
		} else if (key_is(l, "loaded", &v)) {
			if ((v[0] == '0' || v[0] == '1') && v[1] == ' ' && (v[2] == '0' || v[2] == '1')) {
				r.loaded[0] = v[0] == '1';
				r.loaded[1] = v[2] == '1';
				r.have_loaded = true;
			}
		}
		while (*l && *l != '\n') l++;
		if (*l) l++;
	}
	if (!r.ran) r.v[0] = r.v[1] = SFP_CENSUS_UNKNOWN;
	*out = r;
	return any ? 0 : -1;
}

int sfp_vpe1_parse(const char *txt, struct sfp_vpe1 *out)
{
	struct sfp_vpe1 r = { false, false, 0, 0, 0, 0, false, 0, false, 0, 0, -1 };
	int state = -1, away_got = 0;
	u32 got = 0;                    /* bits: busy, txn, seq, consistent, count_hz */
	for (const char *l = txt; l && *l;) {
		const char *v;
		if (key_is(l, "state", &v)) {
			if (word_is(v, "present")) state = 1;
			else if (word_is(v, "not")) state = 0;               /* "not present" */
			else return -1;
		} else if (key_is(l, "busy_ticks", &v)) { if (!dec_u32(v, &r.busy_ticks)) return -1; got |= 1; }
		else if (key_is(l, "txn", &v)) { if (!dec_u32(v, &r.txn)) return -1; got |= 2; }
		else if (key_is(l, "seq", &v)) { if (!dec_u32(v, &r.seq)) return -1; got |= 4; }
		else if (key_is(l, "consistent", &v)) {
			if (word_is(v, "yes")) r.consistent = true;
			else if (!word_is(v, "no")) return -1;
			got |= 8;
		} else if (key_is(l, "count_hz", &v)) { if (!dec_u32(v, &r.count_hz)) return -1; got |= 16; }
		else if (key_is(l, "wp_refused", &v)) { if (!dec_u32(v, &r.wp_refused)) return -1; r.have_wp = true; }
		else if (key_is(l, "aways", &v)) { if (!dec_u32(v, &r.aways)) return -1; away_got |= 1; }
		else if (key_is(l, "away_peak", &v)) { if (!dec_u32(v, &r.away_peak)) return -1; away_got |= 2; }
		else if (key_is(l, "margin_min", &v)) {
			u32 m;
			if (v[0] == '-' && v[1] == '1' && (v[2] == '\n' || !v[2])) r.margin_min = -1;
			else if (dec_u32(v, &m) && m <= 0x7fffffffu) r.margin_min = (int)m;
			else return -1;
			away_got |= 4;
		}
		while (*l && *l != '\n') l++;
		if (*l) l++;
	}
	if (state < 0 || (state == 1 && got != 31)) return -1;
	r.have_away = away_got == 7;
	if (state == 0) r = (struct sfp_vpe1){ false, false, 0, 0, 0, 0, false, 0, false, 0, 0, -1 };
	r.present = state == 1;
	*out = r;
	return 0;
}

void sfp_vpe1_update(struct sfp_vpe1_track *t, long rd, const char *txt, u64 now_ms)
{
	struct sfp_vpe1 v;
	if (rd < 0 || sfp_vpe1_parse(txt, &v)) {
		t->state = -1;
		t->have_prev = t->have_delta = false;
		return;
	}
	t->cur = v;
	t->state = v.present ? 1 : 0;
	if (!v.present) { t->have_prev = t->have_delta = false; return; }
	if (!v.consistent) { t->have_delta = false; return; }          /* the baseline stays the last consistent sample */
	if (t->have_prev && v.txn >= t->prev_txn && now_ms > t->prev_ms) {
		t->d_ms = (u32)(now_ms - t->prev_ms);
		t->d_busy = v.busy_ticks - t->prev_busy;                     /* modulo 2^32 */
		t->d_txn = v.txn - t->prev_txn;
		t->have_delta = true;
	} else t->have_delta = false;                                    /* first sample, a reload, or a clock that stood */
	t->have_prev = true;
	t->prev_busy = v.busy_ticks;
	t->prev_txn = v.txn;
	t->prev_ms = now_ms;
}

u32 sfp_vpe1_fmt(char *out, u32 cap, const struct sfp_vpe1_track *t)
{
	struct rd_out w = { out, cap, 0, false };
	put(&w, "\"vpe1\": ");
	if (t->state < 0) { put(&w, "null"); return done(&w); }
	if (t->state == 0) {
		put(&w, "{ \"present\": false, \"busy_ticks\": null, \"txn\": null, \"consistent\": null, \"count_hz\": null, "
		       "\"aways\": null, \"away_peak\": null, \"margin_min\": null, \"delta\": null }");
		return done(&w);
	}
	put(&w, "{ \"present\": true, \"busy_ticks\": "); put_u(&w, t->cur.busy_ticks);
	put(&w, ", \"txn\": "); put_u(&w, t->cur.txn);
	put(&w, ", \"consistent\": "); put(&w, t->cur.consistent ? "true" : "false");
	put(&w, ", \"count_hz\": "); put_u(&w, t->cur.count_hz);
	put(&w, ", \"aways\": "); if (t->cur.have_away) put_u(&w, t->cur.aways); else put(&w, "null");
	put(&w, ", \"away_peak\": "); if (t->cur.have_away) put_u(&w, t->cur.away_peak); else put(&w, "null");
	put(&w, ", \"margin_min\": ");
	if (t->cur.have_away && t->cur.margin_min >= 0) put_u(&w, (u32)t->cur.margin_min); else put(&w, "null");
	put(&w, ", \"delta\": ");
	if (!t->have_delta) put(&w, "null");
	else {
		put(&w, "{ \"ms\": "); put_u(&w, t->d_ms);
		put(&w, ", \"busy_ticks\": "); put_u(&w, t->d_busy);
		put(&w, ", \"txn\": "); put_u(&w, t->d_txn);
		put(&w, ", \"busy_permille\": ");
		/* busy share of the interval = d_busy / (count_hz * d_ms / 1000), in 1/1000 */
		u64 den = (u64)t->cur.count_hz * t->d_ms;
		if (!den) put(&w, "null");
		else put_u64(&w, ((u64)t->d_busy * 1000000ull) / den);
		put(&w, " }");
	}
	put(&w, " }");
	return done(&w);
}

/* ---- the engine's location: `engine: <kind> (TC<n> on VPE<m>[, shared with Linux CPU])` ---- */
static bool dec_int(const char **p, int *out)
{
	int x = 0, n = 0;
	while (**p >= '0' && **p <= '9' && n < 4) { x = x * 10 + (**p - '0'); (*p)++; n++; }
	if (!n || (**p >= '0' && **p <= '9')) return false;
	*out = x;
	return true;
}
static bool lit(const char **p, const char *w)
{
	const char *q = *p;
	while (*w) if (*q++ != *w++) return false;
	*p = q;
	return true;
}
int sfp_engine_parse(const char *txt, struct sfp_engine *out)
{
	for (const char *l = txt; l && *l;) {
		const char *v;
		if (key_is(l, "engine", &v)) {
			struct sfp_engine e = { "", -1, -1, false };
			int k = 0;
			while (*v >= 'a' && *v <= 'z' && k < 3) e.kind[k++] = *v++;
			e.kind[k] = 0;
			if (!k || !lit(&v, " (TC") || !dec_int(&v, &e.tc) || !lit(&v, " on VPE") || !dec_int(&v, &e.vpe)) return -1;
			if (lit(&v, ", shared with Linux CPU")) e.shared = true;
			if (*v != ')') return -1;
			*out = e;
			return 0;
		}
		while (*l && *l != '\n') l++;
		if (*l) l++;
	}
	return -1;
}
u32 sfp_engine_fmt(char *out, u32 cap, const struct sfp_engine *e, bool have)
{
	struct rd_out w = { out, cap, 0, false };
	put(&w, "\"engine\": ");
	if (!have) { put(&w, "null"); return done(&w); }
	put(&w, "{ \"kind\": \""); put(&w, e->kind);
	put(&w, "\", \"tc\": "); put_u(&w, (u32)e->tc);
	put(&w, ", \"vpe\": "); put_u(&w, (u32)e->vpe);
	put(&w, ", \"shared\": "); put(&w, e->shared ? "true" : "false");
	put(&w, " }");
	return done(&w);
}
