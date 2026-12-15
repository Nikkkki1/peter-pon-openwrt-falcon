/* SPDX-License-Identifier: GPL-2.0-only */
#include "ug.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>

static u64 div_round(u64 a, u64 b)
{
	return b ? (a + b / 2) / b : 0;
}

u64 ug_kbps(u64 bytes, u64 dt_us)
{
	return div_round(bytes * 8000u, dt_us);       /* bytes * 8 bit / (dt_us / 1e6 s) / 1000 */
}

/* the value of "name<spaces>=<spaces>0x…" on a line of its own; 0 found */
static int field_hex(const char *text, const char *name, u32 *out)
{
	size_t n = strlen(name);
	const char *p = text;
	while (p && *p) {
		if (!strncmp(p, name, n) && (p[n] == ' ' || p[n] == '=')) {
			const char *q = p + n, *e;
			while (*q == ' ') q++;
			if (*q == '=') {
				q++;
				while (*q == ' ') q++;
				if (!parse_u32(q, &e, 16, out) && e != q && (*e == '\n' || *e == 0 || *e == ' ')) return 0;
			}
			return -1;
		}
		p = strchr(p, '\n');
		if (p) p++;
	}
	return -1;
}

int ug_parse_octrlg(const char *text, struct ug_ctr *c)
{
	memset(c, 0, sizeof *c);
	if (strstr(text, "octrlg not activated")) return UG_PARSE_INACTIVE;
	if (field_hex(text, "ctrl", &c->ctrl) || field_hex(text, "txtpcnt", &c->txtpcnt) ||
	    field_hex(text, "txttcnt", &c->txttcnt) || field_hex(text, "txticnt", &c->txticnt) ||
	    field_hex(text, "txtcnt", &c->txtcnt) || field_hex(text, "txtbcntl", &c->txtbcntl))
		return UG_PARSE_MISSING;
	return UG_PARSE_OK;
}

void ug_acc_init(struct ug_acc *a)
{
	memset(a, 0, sizeof *a);
}

/* a dropped interval: the bucket being filled is discarded and no plateau may span the gap */
static void drop(struct ug_acc *a)
{
	memset(&a->open, 0, sizeof a->open);
	a->gap = true;
}

int ug_acc_add(struct ug_acc *a, const struct ug_ctr *prev, const struct ug_ctr *cur, u64 dt_us)
{
	u64 grant, payload, idle, allocs, limit, kbps, start;
	if (!dt_us) return UG_IV_EMPTY;
	start = a->seen_us;
	a->seen_us += dt_us;
	if (!(prev->ctrl & 1u) || !(cur->ctrl & 1u)) {
		a->octrlg_off++;
		drop(a);
		return UG_IV_OFF;
	}
	if (dt_us > UG_STALL_US) {                      /* txtcnt may have wrapped more than once: the delta is ambiguous */
		a->stalled++;
		drop(a);
		return UG_IV_STALLED;
	}
	grant = (u32)(cur->txtcnt - prev->txtcnt);      /* modulo 2^32: one wrap inside an interval is exact */
	payload = (u32)(cur->txtbcntl - prev->txtbcntl);
	idle = (u64)(u32)(cur->txticnt - prev->txticnt) * UG_IDLE_FRAME_BYTES;
	allocs = (u32)(cur->txttcnt - prev->txttcnt);
	limit = (u64)UG_LINE_BYTES_PS * dt_us / 1000000u;
	limit += limit / 50u + 1024u;                   /* 2 % for the two clocks + one read's skew */
	if (grant > limit || idle > grant + 1024u || payload > grant + 1024u) {
		a->implausible++;                       /* a counter reset (gtctcr, octrlg_init) or a torn read */
		drop(a);
		return UG_IV_IMPLAUSIBLE;
	}
	a->valid++;
	a->grant += grant;
	a->payload += payload;
	a->idle += idle;
	a->allocs += allocs;
	a->dt_us += dt_us;
	kbps = ug_kbps(grant, dt_us);
	if (kbps > 0xffffffffu) kbps = 0xffffffffu;
	if (a->valid == 1 || kbps < a->min_kbps) a->min_kbps = (u32)kbps;
	if (a->valid == 1 || kbps > a->max_kbps) a->max_kbps = (u32)kbps;
	if (grant && idle * 1000u <= (u64)UG_FULL_IDLE_PM * grant) a->full++;   /* the strict tier, reported only */
	if (!a->open.dt_us) {
		a->open.start_us = start;
		a->open.gap_before = a->gap;
	}
	a->open.grant += grant;
	a->open.data += payload;
	a->open.idle += idle;
	a->open.dt_us += dt_us;
	if (a->open.dt_us >= UG_BUCKET_US) {
		if (a->n_buckets < UG_MAX_BUCKETS) a->b[a->n_buckets++] = a->open;
		memset(&a->open, 0, sizeof a->open);
		a->gap = false;
	}
	return UG_IV_VALID;
}

bool ug_bucket_loaded(const struct ug_bucket *b)
{
	return b->grant && b->data * 1000u >= (u64)UG_LOADED_DATA_PM * b->grant;
}

bool ug_plateau_find(const struct ug_acc *a, struct ug_plateau *p)
{
	struct ug_plateau best;
	memset(&best, 0, sizeof best);
	for (u32 i = 0; i < a->n_buckets; i++) {
		struct ug_plateau run;
		if (!ug_bucket_loaded(&a->b[i])) continue;
		memset(&run, 0, sizeof run);
		run.first = i;
		for (u32 j = i; j < a->n_buckets; j++) {
			const struct ug_bucket *b = &a->b[j];
			u64 k = ug_kbps(b->grant, b->dt_us);
			u32 mn = run.count ? run.min_kbps : (u32)k, mx = run.count ? run.max_kbps : (u32)k;
			if (!ug_bucket_loaded(b) || (j > i && b->gap_before)) break;
			if (k < mn) mn = (u32)k;
			if (k > mx) mx = (u32)k;
			if ((u64)(mx - mn) * 1000u > (u64)UG_PLATEAU_SPREAD_PM * mx) break;   /* the grant moved: not a cap */
			run.count++;
			run.min_kbps = mn;
			run.max_kbps = mx;
			run.grant += b->grant;
			run.data += b->data;
			run.idle += b->idle;
			run.dt_us += b->dt_us;
		}
		if (run.count > best.count || (run.count == best.count && run.count && run.grant * best.dt_us > best.grant * run.dt_us))
			best = run;
	}
	if (best.count < UG_PLATEAU_MIN_BUCKETS) return false;
	*p = best;
	return true;
}

/* one "key=value" token's value in a line (decimal); 0 found */
static int tok_u64(const char *line, const char *end, const char *key, u64 *out)
{
	size_t n = strlen(key);
	for (const char *p = line; p + n < end; p++) {
		if ((p == line || p[-1] == ' ') && !strncmp(p, key, n) && p[n] == '=') {
			const char *e;
			return parse_u64(p + n + 1, &e, 10, out) || e == p + n + 1 ? -1 : 0;
		}
	}
	return -1;
}

int ug_parse_tcont_grant(const char *text, struct ug_id *ids, u32 cap, u32 *n)
{
	const char *p = text;
	*n = 0;
	if (strncmp(text, "samples=", 8)) return -1;
	while (p && *p) {
		const char *e = strchr(p, '\n');
		if (!e) e = p + strlen(p);
		if (!strncmp(p, "alloc=", 6)) {
			u64 al, sl, om, hi, by;
			if (tok_u64(p, e, "alloc", &al) || tok_u64(p, e, "slot", &sl) || tok_u64(p, e, "omcc", &om) ||
			    tok_u64(p, e, "hits", &hi) || tok_u64(p, e, "bytes", &by) || al > 0xfff || sl > UG_NO_SLOT || om > 1 ||
			    hi > 0xffffffffu)
				return -1;
			if (*n < cap) {
				ids[*n].alloc = (u32)al;
				ids[*n].slot = (u32)sl;
				ids[*n].omcc = (u32)om;
				ids[*n].hits = (u32)hi;
				ids[*n].bytes = by;
				(*n)++;
			}
		}
		p = *e ? e + 1 : NULL;
	}
	return 0;
}

int ug_parse_lost(const char *text, u64 *v)
{
	const char *p = text, *e;
	while (p && *p) {
		if (!strncmp(p, "allocations_lost=", 17))
			return parse_u64(p + 17, &e, 10, v) || e == p + 17 || (*e != '\n' && *e != 0) ? -1 : 0;
		p = strchr(p, '\n');
		if (p) p++;
	}
	return -1;
}

static bool in_o5(const struct ug_run *r)
{
	return r->state0 == 5 && r->state1 == 5;
}

const char *ug_load(const struct ug_acc *a, const struct ug_run *r)
{
	const char *v;
	if (!in_o5(r) || !a->valid || a->octrlg_off || (r->errors & UG_E_OCTRLG_OFF)) return NULL;
	if (!a->grant) return "none";
	{
		struct ug_plateau p;
		v = ug_plateau_find(a, &p) ? "capped" : NULL;
	}
	for (u32 i = 0; !v && i < a->n_buckets; i++)
		if (ug_bucket_loaded(&a->b[i])) v = "loaded";
	if (!v) return "idle";
	return r->lost_have && r->lost_allocs ? "refused" : v;
}

static void key_u64(strbuf *sb, const char *k, u64 v)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	sb_putu64(sb, v);
}

static void key_opt(strbuf *sb, const char *k, bool have, u64 v)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (have) sb_putu64(sb, v);
	else sb_puts(sb, "null");
}

static void state_val(strbuf *sb, int s)
{
	if (s < 0) sb_puts(sb, "null");
	else sb_putu(sb, (u32)s);
}

static const struct { u32 bit; const char *name; } ERRS[] = {
	{ UG_E_NO_OCTRLG, "no_octrlg" }, { UG_E_INACTIVE, "octrlg_inactive" }, { UG_E_PARSE, "parse" },
	{ UG_E_OCTRLG_OFF, "octrlg_off" }, { UG_E_NO_STATUS, "no_status" }, { UG_E_NOT_O5, "not_o5" },
	{ UG_E_STALLED, "stalled" }, { UG_E_IMPLAUSIBLE, "implausible" }, { UG_E_INTERRUPTED, "interrupted" },
	{ UG_E_NO_SPLIT, "no_split" }, { UG_E_SPLIT_PARSE, "split_parse" }, { UG_E_LOST, "octrlg_lost" },
	{ UG_E_TOO_SHORT, "too_short" }, { UG_E_NO_LOST, "no_lost" },
};

void ug_render(strbuf *sb, const struct ug_acc *a, const struct ug_run *r)
{
	bool have = a->valid > 0 && a->dt_us > 0;
	bool o5 = in_o5(r);
	const char *load = ug_load(a, r);
	u64 grant_kbps = have ? ug_kbps(a->grant, a->dt_us) : 0, tot = 0;
	u32 errors = r->errors, first = 1, loaded = 0;
	struct ug_plateau pl;
	bool plateau = ug_plateau_find(a, &pl);

	sb_puts(sb, "{\"version\":" UG_VERSION);
	key_u64(sb, "window_ms", r->window_ms);
	key_u64(sb, "elapsed_ms", div_round(r->elapsed_us, 1000u));
	key_u64(sb, "measured_ms", div_round(a->dt_us, 1000u));
	sb_puts(sb, ",\"intervals\":{\"valid\":");
	sb_putu(sb, a->valid);
	key_u64(sb, "full", a->full);
	key_u64(sb, "stalled", a->stalled);
	key_u64(sb, "implausible", a->implausible);
	for (u32 i = 0; i < a->n_buckets; i++) loaded += ug_bucket_loaded(&a->b[i]);
	sb_puts(sb, "},\"buckets\":{\"count\":");
	sb_putu(sb, a->n_buckets);
	key_u64(sb, "loaded", loaded);
	sb_puts(sb, "},\"ploam_state\":{\"start\":");
	state_val(sb, r->state0);
	sb_puts(sb, ",\"end\":");
	state_val(sb, r->state1);
	sb_puts(sb, "},\"o5\":");
	omng_json_bool(sb, o5);
	sb_puts(sb, ",\"load\":");
	if (load) omng_json_str(sb, load);
	else sb_puts(sb, "null");
	key_opt(sb, "grant_kbps", have, grant_kbps);
	key_opt(sb, "cap_kbps", o5 && load && plateau && !str_eq(load, "refused"), plateau ? ug_kbps(pl.grant, pl.dt_us) : 0);
	key_opt(sb, "lost_allocs", r->lost_have, r->lost_allocs);
	sb_puts(sb, ",\"plateau\":");
	if (plateau) {                                  /* reported even outside O5 (diagnostic); cap_kbps is not */
		sb_puts(sb, "{\"kbps\":");
		sb_putu64(sb, ug_kbps(pl.grant, pl.dt_us));
		key_u64(sb, "min_kbps", pl.min_kbps);
		key_u64(sb, "max_kbps", pl.max_kbps);
		key_u64(sb, "spread_pm", div_round((u64)(pl.max_kbps - pl.min_kbps) * 1000u, pl.max_kbps));
		key_u64(sb, "buckets", pl.count);
		key_u64(sb, "ms", div_round(pl.dt_us, 1000u));
		key_u64(sb, "start_ms", div_round(a->b[pl.first].start_us, 1000u));
		key_u64(sb, "data_kbps", ug_kbps(pl.data, pl.dt_us));
		key_u64(sb, "data_pm", div_round(pl.data * 1000u, pl.grant));
		key_u64(sb, "idle_pm", div_round(pl.idle * 1000u, pl.grant));
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	key_opt(sb, "data_kbps", have, have ? ug_kbps(a->payload, a->dt_us) : 0);
	key_opt(sb, "idle_kbps", have, have ? ug_kbps(a->idle, a->dt_us) : 0);
	key_opt(sb, "idle_pm", have && a->grant, div_round(a->idle * 1000u, a->grant));
	key_opt(sb, "data_pm", have && a->grant, div_round(a->payload * 1000u, a->grant));
	key_opt(sb, "line_pm", have, div_round(grant_kbps * 1000u, UG_LINE_KBPS));
	key_opt(sb, "bytes_per_125us", have, div_round(a->grant * 1000000u, a->dt_us * UG_FRAMES_PS));
	key_opt(sb, "allocs_per_s", have, div_round(a->allocs * 1000000u, a->dt_us));
	key_opt(sb, "allocs_per_125us_pm", have, div_round(a->allocs * 1000000000u, a->dt_us * UG_FRAMES_PS));
	key_opt(sb, "bytes_per_alloc", have && a->allocs, div_round(a->grant, a->allocs));
	sb_puts(sb, ",\"spread_kbps\":");
	if (have) {
		sb_puts(sb, "{\"min\":");
		sb_putu(sb, a->min_kbps);
		key_u64(sb, "max", a->max_kbps);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	sb_puts(sb, ",\"split\":");
	if (r->split_read) omng_json_str(sb, "tcont_grant");
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"alloc_ids\":[");
	for (u32 i = 0; i < r->n_ids; i++) tot += r->ids[i].bytes;
	for (u32 i = 0; i < r->n_ids; i++) {
		const struct ug_id *d = &r->ids[i];
		u64 share = div_round(d->bytes * 1000u, tot);
		if (i) sb_putc(sb, ',');
		sb_puts(sb, "{\"alloc\":");
		sb_putu(sb, d->alloc);
		sb_puts(sb, ",\"slot\":");
		if (d->slot < UG_NO_SLOT) sb_putu(sb, d->slot);
		else sb_puts(sb, "null");
		sb_puts(sb, ",\"omcc\":");
		omng_json_bool(sb, d->omcc != 0);
		key_u64(sb, "hits", d->hits);
		key_u64(sb, "bytes_per_hit", div_round(d->bytes, d->hits));
		key_opt(sb, "share_pm", tot > 0, share);
		key_opt(sb, "est_kbps", tot > 0 && have && o5, div_round(grant_kbps * share, 1000u));
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"errors\":[");
	if (a->stalled) errors |= UG_E_STALLED;
	if (a->implausible) errors |= UG_E_IMPLAUSIBLE;
	if (a->octrlg_off) errors |= UG_E_OCTRLG_OFF;
	if (!a->valid && !(errors & (UG_E_NO_OCTRLG | UG_E_INACTIVE | UG_E_PARSE))) errors |= UG_E_TOO_SHORT;
	if ((r->state0 >= 0 || r->state1 >= 0) && !o5 && !(errors & (UG_E_NO_OCTRLG | UG_E_INACTIVE | UG_E_PARSE)))
		errors |= UG_E_NOT_O5;       /* (no window ran: the state at its end was never read) */
	for (u32 i = 0; i < ARRAY_LEN(ERRS); i++) {
		if (!(errors & ERRS[i].bit)) continue;
		if (!first) sb_putc(sb, ',');
		omng_json_str(sb, ERRS[i].name);
		first = 0;
	}
	sb_puts(sb, "]");
	key_u64(sb, "cost_ms", r->cost_ms);
	sb_putc(sb, '}');
}
