/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd_shaper.h"
#include "omng_status.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

static const struct { const char *verb; u32 bound; } sh_verbs[] = {
	{ "gpe_tcont_get", NGD_SH_TCONTS },   /* NONE */
	{ "gpetbscg", NGD_SH_SHAPERS },       /* IND: gpe_token_bucket_shaper_cfg_get, TBST 0x550 */
	{ "gpetbsg", NGD_SH_SHAPERS },        /* IND: gpe_token_bucket_shaper_get, TBST 0x550 */
	{ "gpeeqcg", NGD_SH_QUEUES },         /* IND: gpe_egress_queue_cfg_get, QMTC 0x270 / SBIT 0x410 */
	{ "gpeeqg", NGD_SH_QUEUES },          /* IND: gpe_egress_queue_get, QMTC 0x270 */
	{ "gpetbssg", NGD_SH_SHAPERS },
};

_Static_assert(NGD_SH_QUEUES == NGD_QD_QUEUES, "the scan's directions are the queue discard rows' list");

const char *const ngd_sh_words[NGD_SH_NW] = { "pass0", "pass1", "src0", "src1", "tbc0", "tbc1", "col", "qosl", "ts_tacc" };

int ngd_sh_cmd(char *buf, u32 cap, const char *verb, u32 arg)
{
	strbuf sb;
	u32 i;
	if (!verb) return -1;
	for (i = 0; i < ARRAY_LEN(sh_verbs); i++)
		if (str_eq(verb, sh_verbs[i].verb)) break;
	if (i == ARRAY_LEN(sh_verbs)) return -1;        /* ⛔ the table above, and nothing else */
	if (ngd_live_verb_forbidden(verb)) return -1;       /* ⛔ and never a verb of the live sampler's never-list */
	if (arg >= sh_verbs[i].bound) return -1;             /* ⛔ gpetbssg: >= 256 would reach bit 16 of TBSTC */
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "%s %u", verb, arg);
	return sb_ok(&sb) ? (int)sb.len : -1;
}

int ngd_sh_throttling(const u32 w[NGD_SH_NW])
{
	u32 any = 0;
	for (u32 k = 0; k < NGD_SH_NW; k++) any |= w[k];
	if (!any) return -1;                                 /* 7.5.1's reply: index + nine zero words — nothing measured */
	return w[NGD_SH_QOSL] > 0 && (w[NGD_SH_PASS0] == 0 || w[NGD_SH_PASS1] == 0);
}

void ngd_sh_init(struct ngd_sh *S, ngd_sh_call_fn call, void *ctx, char *reply, u32 cap)
{
	memset(S, 0, sizeof *S);
	S->call = call;
	S->ctx = ctx;
	S->reply = reply;
	S->cap = cap;
	S->measurable = -1;
}

void ngd_sh_rescan(struct ngd_sh *S, u32 ticks)
{
	if (ticks > S->rescan_owed) S->rescan_owed = ticks;
}

/* ============================================================================================ one exchange */
static void note(struct ngd_sh *S, const char *kind, const char *verb)
{
	char e[32];
	snprintf(e, sizeof e, "%s:%s", kind, verb);
	for (u32 i = 0; i < S->nerr; i++)
		if (str_eq(S->err[i], e)) return;
	if (S->nerr < NGD_SH_MAX_ERRORS) strlcpy(S->err[S->nerr++], e, sizeof S->err[0]);
}

static bool num(const char *reply, const char *field, u32 *v)
{
	s64 x;
	if (!ngd_live_cli_field(reply, field, &x) || x < 0 || x > 0xffffffffll) return false;
	*v = (u32)x;
	return true;
}

/* 1 = answered errorcode 0 (S->reply holds it), 0 = another code / refused by the driver, -1 = not asked or no errorcode */
static int get(struct ngd_sh *S, const char *verb, u32 arg)
{
	char cmd[48];
	long r;
	s64 code;
	if (S->dead) return -1;
	if (ngd_sh_cmd(cmd, sizeof cmd, verb, arg) < 0) {
		note(S, "refused", verb);
		return -1;
	}
	S->calls++;
	S->reply[0] = 0;
	r = S->call(S->ctx, cmd, S->reply, S->cap);
	if (r == -EIO) return 0;
	if (r < 0) {
		S->dead = true;                                  /* the handle is gone: nothing more this tick */
		note(S, "transport", verb);
		return -1;
	}
	S->reply[S->cap - 1] = 0;
	if (!ngd_live_cli_field(S->reply, "errorcode", &code)) {
		note(S, "parse", verb);
		return -1;
	}
	return code == 0 ? 1 : 0;
}

/* the reply's fields, all or nothing */
static bool fields(struct ngd_sh *S, const char *verb, const char *const *names, u32 *v, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (!num(S->reply, names[i], &v[i])) {
			note(S, "parse", verb);
			return false;
		}
	return true;
}

/* ============================================================================================ the scan */
static void scan_shapers(struct ngd_sh *S)
{
	static const char *const cf[] = { "index", "enable", "mode", "cir", "pir", "cbs", "pbs" };
	static const char *const ln[] = { "index", "tbs_scheduler_block_input" };
	S->ncand = 0;
	for (u32 i = 0; i < NGD_SH_SHAPERS && !S->dead; i++) {
		u32 v[7], l[2];
		struct ngd_sh_cand *c;
		if (get(S, "gpetbscg", i) != 1 || !fields(S, "gpetbscg", cf, v, 7) || v[0] != i || v[1] != 1) continue;
		if (get(S, "gpetbsg", i) != 1 || !fields(S, "gpetbsg", ln, l, 2) || l[0] != i) continue;
		c = &S->cand[S->ncand++];
		c->idx = (u16)i;
		c->sbin = (u16)(l[1] < 0xffffu ? l[1] : 0xffffu);
		c->mode = v[2];
		c->cir = v[3];
		c->pir = v[4];
		c->cbs = v[5];
		c->pbs = v[6];
	}
}

static void scan_tconts(struct ngd_sh *S)
{
	static const char *const nm[] = { "tcont_idx", "alloc_id", "reg_egress_port", "pre_egress_port" };
	for (u32 i = 0; i < NGD_SH_TCONTS && !S->dead; i++) {
		u32 v[4];
		if (get(S, "gpe_tcont_get", i) != 1 || !fields(S, "gpe_tcont_get", nm, v, 4) || v[0] != i) continue;
		if (v[1] == NGD_SH_ALLOC_NONE) continue;
		S->tc_valid[i] = true;
		S->tc_reg[i] = v[2];
		S->tc_pre[i] = v[3];
	}
}

static void scan_queues(struct ngd_sh *S)
{
	static const char *const cf[] = { "index", "enable" };
	static const char *const tp[] = { "index", "egress_port_number", "scheduler_input" };
	for (u32 q = 0; q < NGD_SH_QUEUES && !S->dead; q++) {
		u32 v[2], t[3];
		s32 tc = -1;
		if (get(S, "gpeeqcg", q) != 1 || !fields(S, "gpeeqcg", cf, v, 2) || v[0] != q || v[1] != 1) continue;
		if (get(S, "gpeeqg", q) != 1 || !fields(S, "gpeeqg", tp, t, 3) || t[0] != q) continue;
		for (u32 i = 0; i < NGD_SH_TCONTS && tc < 0; i++)   /* qos_hw's rule: the T-CONT whose reg or preempt port is the queue's */
			if (S->tc_valid[i] && t[1] < NGD_SH_EPORTS && (S->tc_reg[i] == t[1] || S->tc_pre[i] == t[1])) tc = (s32)i;
		S->q_tcont[q] = (s16)tc;
		S->q_dir[q] = ngd_qd_dir(tc >= 0, t[1]);
		if (t[2] < NGD_SH_SBINS && S->q_at[t[2]] < 0) S->q_at[t[2]] = (s16)q;   /* the first queue on that input */
	}
}

/* the new list from the candidates; an index listed before keeps its reply, counters and window */
static void select_list(struct ngd_sh *S)
{
	static struct ngd_sh_ent ne[NGD_SH_MAX];
	u32 n = 0, skipped = 0;
	for (u32 k = 0; k < S->ncand; k++) {
		const struct ngd_sh_cand *c = &S->cand[k];
		s16 q = c->sbin < NGD_SH_SBINS ? S->q_at[c->sbin] : -1;
		s16 tc = q >= 0 ? S->q_tcont[q] : -1;
		bool capped = c->cir < NGD_SH_RATE_MAX || c->pir < NGD_SH_RATE_MAX;
		struct ngd_sh_ent *e;
		if (!capped && tc < 0) continue;                 /* the driver's maximum on a queue of no T-CONT: not a cap */
		if (n == NGD_SH_MAX) {
			skipped++;
			continue;
		}
		e = &ne[n++];
		memset(e, 0, sizeof *e);
		e->thr = -1;
		for (u32 j = 0; j < S->n; j++)
			if (S->e[j].idx == c->idx) {
				*e = S->e[j];
				break;
			}
		e->idx = c->idx;
		e->sbin = c->sbin;
		e->queue = q;
		e->tcont = tc;
		e->mode = c->mode;
		e->cir = c->cir;
		e->pir = c->pir;
		e->cbs = c->cbs;
		e->pbs = c->pbs;
	}
	memcpy(S->e, ne, n * sizeof ne[0]);
	S->n = n;
	S->enabled = S->ncand;
	S->skipped = skipped;
}

/* true = a complete scan (the list replaced); false = the transport failed (the old list kept, the scan owed) */
static bool scan(struct ngd_sh *S)
{
	for (u32 i = 0; i < NGD_SH_SBINS; i++) S->q_at[i] = -1;
	for (u32 q = 0; q < NGD_SH_QUEUES; q++) S->q_tcont[q] = -1;
	memset(S->q_dir, NGD_QD_NONE, sizeof S->q_dir);
	memset(S->tc_valid, 0, sizeof S->tc_valid);
	scan_shapers(S);
	scan_tconts(S);                                      /* always: the queue discard rows need each queue's direction */
	scan_queues(S);
	if (S->dead) return false;
	select_list(S);
	memcpy(S->qdir, S->q_dir, sizeof S->qdir);           /* a complete scan only: a failed one keeps the last directions */
	S->qmap = true;
	return true;
}

/* ============================================================================================ the tick */
static void read_one(struct ngd_sh *S, struct ngd_sh_ent *e)
{
	u32 v[NGD_SH_NW], idx;
	int g;
	e->have = false;
	e->thr = -1;
	g = get(S, "gpetbssg", e->idx);
	if (g == 0) note(S, "code", "gpetbssg");
	if (g != 1) return;
	if (!num(S->reply, "index", &idx) || idx != e->idx) {   /* another shaper's answer is not this one's */
		note(S, "parse", "gpetbssg");
		return;
	}
	if (!fields(S, "gpetbssg", ngd_sh_words, v, NGD_SH_NW)) return;
	memcpy(e->w, v, sizeof v);
	e->have = true;
	e->thr = (s8)ngd_sh_throttling(v);
}

void ngd_sh_tick(struct ngd_sh *S, u64 now_ms)
{
	const u64 mask = (1ull << NGD_SH_WINDOW) - 1u;
	bool any = false, meas = false;
	S->dead = false;
	S->calls = S->nerr = 0;
	S->scanned_now = false;
	if (!S->scanned || S->rescan_owed || S->since_scan >= NGD_SH_RESCAN_TICKS) {
		if (scan(S)) {
			S->scanned = S->scanned_now = true;
			S->scans++;
			S->scan_t_ms = now_ms;
			S->since_scan = 0;
			if (S->rescan_owed) S->rescan_owed--;
		}
	}
	S->since_scan++;
	for (u32 k = 0; k < S->n; k++) {
		struct ngd_sh_ent *e = &S->e[k];
		if (S->dead) {
			e->have = false;
			e->thr = -1;
		} else {
			read_one(S, e);
		}
		any |= e->have;
		meas |= e->thr >= 0;
		e->hs = ((e->hs << 1) | (e->thr >= 0)) & mask;
		e->ht = ((e->ht << 1) | (e->thr == 1)) & mask;
		e->samples += e->thr >= 0;
		e->throttled += e->thr == 1;
	}
	S->measurable = meas ? 1 : any ? 0 : -1;
	S->ticks++;
	S->t_ms = now_ms;
}

/* ============================================================================================ JSON */
static void opt_s(strbuf *sb, const char *key, s32 v)
{
	if (v < 0) sb_printf(sb, ",\"%s\":null", key);
	else sb_printf(sb, ",\"%s\":%d", key, (int)v);
}

/* a bucket counter (TBC) as a fill level: the counter is 25 bits while a bucket size (MBS) is 24 (the TMU register header:
 * TBSTR TBC 0x01FFFFFF, MBS 0x00FFFFFF), so bit 24 set is no fill above the size but a NEGATIVE one — the bucket in debt,
 * two's complement over 25 bits (NGD-04 of an outside review; INFERENCE from the widths, display only) */
static s32 tbc_fill(u32 v)
{
	return (s32)((v & 0x01ffffffu) << 7) >> 7;
}

static void fill_pm(strbuf *sb, const char *key, const struct ngd_sh_ent *e, u32 tbc, u32 size)
{
	if (!e->have || e->thr < 0 || !size) sb_printf(sb, ",\"%s\":null", key);
	else sb_printf(sb, ",\"%s\":%lld", key, (long long)((s64)tbc_fill(tbc) * 1000 / (s64)size));
}

static u32 pop(u64 v)
{
	u32 n = 0;
	for (; v; v &= v - 1u) n++;
	return n;
}

void ngd_sh_body(struct ngd_live_out *o, const struct ngd_sh *S)
{
	strbuf *sb = &o->sb;
	ngd_live_room(o, 400);
	sb_puts(sb, "{\"t_ms\":");
	if (S->ticks) sb_printf(sb, "%llu", (unsigned long long)S->t_ms);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"scan_t_ms\":");
	if (S->scans) sb_printf(sb, "%llu", (unsigned long long)S->scan_t_ms);
	else sb_puts(sb, "null");
	sb_printf(sb, ",\"ticks\":%u,\"scans\":%u,\"window\":%u,\"measurable\":%s,\"enabled\":%u,\"skipped\":%u,\"calls\":%u,"
		     "\"cost_us\":%u,\"errors\":[", S->ticks, S->scans, NGD_SH_WINDOW,
		     S->measurable < 0 ? "null" : S->measurable ? "true" : "false", S->enabled, S->skipped, S->calls, S->cost_us);
	for (u32 i = 0; i < S->nerr; i++) {
		ngd_live_room(o, 48);
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, S->err[i]);
	}
	sb_puts(sb, "],\"shapers\":[");
	for (u32 k = 0; k < S->n; k++) {
		const struct ngd_sh_ent *e = &S->e[k];
		ngd_live_room(o, 640);
		if (k) sb_putc(sb, ',');
		sb_printf(sb, "{\"idx\":%u", e->idx);
		opt_s(sb, "queue", e->queue);
		opt_s(sb, "tcont", e->tcont);
		sb_printf(sb, ",\"sbin\":%u,\"mode\":%u,\"cir\":%u,\"pir\":%u,\"cbs\":%u,\"pbs\":%u,\"capped\":%s", e->sbin, e->mode,
			     e->cir, e->pir, e->cbs, e->pbs, e->cir < NGD_SH_RATE_MAX || e->pir < NGD_SH_RATE_MAX ? "true" : "false");
		for (u32 w = 0; w < NGD_SH_NW; w++) {
			if (e->have && (w == NGD_SH_TBC0 || w == NGD_SH_TBC1))
				sb_printf(sb, ",\"%s\":%d", ngd_sh_words[w], (int)tbc_fill(e->w[w]));   /* a bucket in debt reads negative */
			else if (e->have) sb_printf(sb, ",\"%s\":%u", ngd_sh_words[w], e->w[w]);
			else sb_printf(sb, ",\"%s\":null", ngd_sh_words[w]);
		}
		fill_pm(sb, "fill0_pm", e, e->w[NGD_SH_TBC0], e->cbs);
		fill_pm(sb, "fill1_pm", e, e->w[NGD_SH_TBC1], e->pbs);
		sb_printf(sb, ",\"throttling\":%s,\"samples\":%u,\"throttled\":%u,\"samples_1h\":%u,\"throttled_1h\":%u}",
			     e->thr < 0 ? "null" : e->thr ? "true" : "false", e->samples, e->throttled, pop(e->hs), pop(e->ht));
	}
	ngd_live_room(o, 4);
	sb_puts(sb, "]}");
}

void ngd_sh_body_hook(struct ngd_live_out *o, const void *arg)
{
	ngd_sh_body(o, arg);
}
