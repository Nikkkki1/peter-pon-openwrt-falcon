/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd_drop.h"
#include "ngd_live.h"
#include "ngd.h"
#include "omci_log.h"
#include "omng_status.h"
#include "omng_mem.h"                 /* the floor: publication waits under it */
#include "trace_dec.h"               /* trc_type_name / trc_result_name: the recording's own names (one table) */
#include "str/str.h"
#include <string.h>
#include <stdio.h>

/* the 5-s and minute columns: light, PON state, the GTC error counters and the upstream grant, the host link (UNI: its state,
 * its rate and its traffic both ways), the CPU and memory (a logger fork or a burst shows there). Every id is a row of
 * ngd_live_rows kept in the SLOW ring (ngd_drop_test checks both). */
const char *const ngd_drop_cols[NGD_DROP_COLS] = {
	"pon.state", "pon.los", "optic.rx_nw", "optic.tx_nw", "optic.bias_ua", "gtc.bip_ps", "gtc.hec_uncorr_ps",
	"gtc.fec_uncorr_ps", "gtc.drop_ps", "pon.us_grant_kbps", "uni.link", "uni.speed_mbps", "uni.rx_kbps", "uni.tx_kbps",
	"cpu.util_pm", "mem.avail_kb",
};

struct ngd_drop_rec *ngd_drop_open_rec(struct ngd_drop *d)
{
	return d->s && d->s->open && d->s->open <= NGD_DROP_N ? &d->s->rec[d->s->open - 1u] : NULL;
}

void ngd_drop_format(struct ngd_drop_store *s, u64 now_ms)
{
	memset(s, 0, sizeof *s);
	s->magic = NGD_DROP_MAGIC;
	s->version = NGD_DROP_VERSION;
	s->size = (u32)sizeof *s;
	s->ncols = NGD_DROP_COLS;
	s->made_ms = now_ms;
}

static void cursors(struct ngd_drop *d, const struct ngd_ev *m)
{
	d->tl_seen = m->tl_n;
	d->pl_seen = m->pl_n;
	d->al_seen = m->al_n;
	d->lk_seen = m->lk_n;
	d->os_seen = m->os_n;
}

static bool rec_valid(const struct ngd_drop_rec *r, u64 now_ms)
{
	if (r->state == NGD_DROP_EMPTY) return r->id == 0;
	if (r->state != NGD_DROP_OPEN && r->state != NGD_DROP_CLOSED) return false;
	if (!r->id || r->n_tl > NGD_DROP_TL_N || r->n_pl > NGD_DROP_PL_N || r->n_al > NGD_DROP_AL_N || r->n_lk > NGD_DROP_LK_N ||
	    r->n_os > NGD_DROP_OS_N || r->n_om > NGD_DROP_OM_N || r->n_s5 > NGD_DROP_S5_N || r->n_sm > NGD_DROP_SM_N)
		return false;
	if (r->t_ms > now_ms || r->last_trigger_ms > now_ms || r->closed_ms > now_ms || r->start_ms > r->t_ms) return false;
	return true;
}

bool ngd_drop_attach(struct ngd_drop *d, struct ngd_drop_store *s, const struct ngd_ev *m, u64 now_ms)
{
	if (s->magic != NGD_DROP_MAGIC || s->version != NGD_DROP_VERSION || s->size != (u32)sizeof *s ||
	    s->ncols != NGD_DROP_COLS || s->open > NGD_DROP_N || s->made_ms > now_ms)
		return false;
	for (u32 i = 0; i < NGD_DROP_N; i++)
		if (!rec_valid(&s->rec[i], now_ms)) return false;
	if (s->open && s->rec[s->open - 1u].state != NGD_DROP_OPEN) return false;
	for (u32 i = 0; i < NGD_DROP_N; i++)        /* exactly the one `open` names is open */
		if (s->rec[i].state == NGD_DROP_OPEN && s->open != i + 1u) return false;
	memset(d, 0, sizeof *d);
	d->s = s;
	s->attached++;
	if (s->open) s->rec[s->open - 1u].restarted = 1;
	cursors(d, m);
	d->changed = true;
	return true;
}

/* ------------------------------------------------------------------------------------------------ copies into a record */
static void put_tl(struct ngd_drop_rec *r, const struct ngd_ev_tl *e)
{
	if (r->n_tl >= NGD_DROP_TL_N) { r->lost_tl++; return; }
	struct ngd_drop_tl *o = &r->tl[r->n_tl++];
	o->t_ms = e->t_ms;
	o->state = e->state;
	o->prev = e->prev;
}

/* a PLOAM entry WITHOUT its serial, ident or credential: the decode, the counts and the maker code */
static void pl_copy(struct ngd_drop_pl *o, const struct ngd_ev_pl *e, u32 seq)
{
	memset(o, 0, sizeof *o);
	o->t_ms = e->t_ms;
	o->last_ms = e->last_ms;
	o->count = e->count;
	o->seq = seq;
	o->dir = e->dir;
	o->id = e->id;
	o->onu_id = e->onu_id;
	o->has_onu = e->has_onu;
	o->secret = e->secret;
	o->has_maker = e->has_maker;
	if (e->has_maker) memcpy(o->maker, e->maker, 4);
	memcpy(o->info, e->info, NGD_EV_INFO);
	o->info[NGD_EV_INFO - 1u] = 0;
}

static void put_pl(struct ngd_drop_rec *r, const struct ngd_ev_pl *e, u32 seq)
{
	if (r->n_pl >= NGD_DROP_PL_N) { r->lost_pl++; return; }
	pl_copy(&r->pl[r->n_pl++], e, seq);
}

static void put_al(struct ngd_drop_rec *r, const struct ngd_ev_al *e)
{
	if (r->n_al >= NGD_DROP_AL_N) { r->lost_al++; return; }
	struct ngd_drop_al *o = &r->al[r->n_al++];
	memset(o, 0, sizeof *o);
	o->t_ms = e->t_ms;
	o->code = e->code;
	o->source = e->source;
	o->kind = e->kind;
	o->set = e->set;
}

static void put_lk(struct ngd_drop_rec *r, const struct ngd_ev_lk *e)
{
	if (r->n_lk >= NGD_DROP_LK_N) { r->lost_lk++; return; }
	struct ngd_drop_lk *o = &r->lk[r->n_lk++];
	memset(o, 0, sizeof *o);
	o->t_ms = e->t_ms;
	o->port = e->port;
	o->index = e->index;
	o->old = e->old;
	o->nw = e->nw;
	o->speed = e->speed;
	o->duplex = e->duplex;
	o->kind = e->kind;
	o->has = e->has;
}

static void put_os(struct ngd_drop_rec *r, const struct ngd_ev_os *e)
{
	if (r->n_os >= NGD_DROP_OS_N) { r->lost_os++; return; }
	r->os[r->n_os].t_ms = e->t_ms;
	r->os[r->n_os++].state = e->state;
}

static void put_smp(struct ngd_drop_smp *a, u32 *n, u32 cap, u32 *lost, const struct ngd_drop_smp *s)
{
	if (*n >= cap) { (*lost)++; return; }
	a[(*n)++] = *s;
}

/* the oldest push index a ring of N entries still holds */
static u32 first_held(u32 n, u32 N) { return n > N ? n - N : 0u; }

/* ------------------------------------------------------------------------------------------------ triggers */
static bool tl_trigger(const struct ngd_ev_tl *e) { return !e->initial && e->prev == 5u && e->state != 5u; }
static bool lk_trigger(const struct ngd_ev_lk *e)
{
	return e->kind == NGD_LK_LINK && (e->has & NGD_LK_HAS_OLDNEW) && e->old != 0u && e->nw == 0u;
}

/* a new record at trigger time t: the slot (an empty one, else the oldest closed one), then everything the rings and the
 * pre-trigger samples hold from t - BEFORE on. The scan cursors move to the rings' counts: what was copied here is not
 * appended again. */
static struct ngd_drop_rec *rec_open(struct ngd_drop *d, const struct ngd_ev *m, u64 t, u8 trig, u32 from, u32 to, u32 port,
				     s64 wall_off)
{
	struct ngd_drop_store *s = d->s;
	u32 slot = NGD_DROP_N, oldest = 0;
	for (u32 i = 0; i < NGD_DROP_N && slot == NGD_DROP_N; i++)
		if (s->rec[i].state == NGD_DROP_EMPTY) slot = i;
	if (slot == NGD_DROP_N)
		for (u32 i = 0; i < NGD_DROP_N; i++)
			if (s->rec[i].state == NGD_DROP_CLOSED && (!oldest || s->rec[i].id < oldest)) {
				oldest = s->rec[i].id;
				slot = i;
			}
	if (slot == NGD_DROP_N) return NULL;           /* (never: at most one record is open) */
	struct ngd_drop_rec *r = &s->rec[slot];
	memset(r, 0, sizeof *r);
	r->id = ++s->recorded;
	r->state = NGD_DROP_OPEN;
	r->trigger = trig;
	r->from = from;
	r->to = to;
	r->port = port;
	r->t_ms = r->last_trigger_ms = t;
	r->start_ms = t > NGD_DROP_BEFORE_MS ? t - NGD_DROP_BEFORE_MS : 0u;
	r->end_ms = t + NGD_DROP_AFTER_MS;
	r->wall_off_ms = wall_off;
	s->open = slot + 1u;
	/* the rings, oldest first */
	for (u32 i = first_held(m->tl_n, NGD_EV_TL_N); i < m->tl_n; i++)
		if (m->tl[i % NGD_EV_TL_N].t_ms >= r->start_ms) put_tl(r, &m->tl[i % NGD_EV_TL_N]);
	/* PLOAM: the kept entries (all older than the ring's: an entry moves there when the ring overwrites it), then the ring;
	 * a run counts when it was still going at the window's start */
	for (u32 i = first_held(m->plk_n, NGD_EV_PLK_N); i < m->plk_n; i++)
		if (m->plk[i % NGD_EV_PLK_N].last_ms >= r->start_ms) put_pl(r, &m->plk[i % NGD_EV_PLK_N], 0u);
	for (u32 i = first_held(m->pl_n, NGD_EV_PL_N); i < m->pl_n; i++)
		if (m->pl[i % NGD_EV_PL_N].last_ms >= r->start_ms) put_pl(r, &m->pl[i % NGD_EV_PL_N], i + 1u);
	for (u32 i = first_held(m->al_n, NGD_EV_AL_N); i < m->al_n; i++)
		if (m->al[i % NGD_EV_AL_N].t_ms >= r->start_ms) put_al(r, &m->al[i % NGD_EV_AL_N]);
	for (u32 i = first_held(m->lk_n, NGD_EV_LK_N); i < m->lk_n; i++)
		if (m->lk[i % NGD_EV_LK_N].t_ms >= r->start_ms) put_lk(r, &m->lk[i % NGD_EV_LK_N]);
	for (u32 i = first_held(m->os_n, NGD_EV_OS_N); i < m->os_n; i++)
		if (m->os[i % NGD_EV_OS_N].t_ms >= r->start_ms) put_os(r, &m->os[i % NGD_EV_OS_N]);
	/* the samples taken before the trigger (a minute sample covers the minute before its time: the one that overlaps the
	 * window's start counts) */
	for (u32 i = first_held(d->pre5_n, NGD_DROP_PRE_N); i < d->pre5_n; i++)
		if (d->pre5[i % NGD_DROP_PRE_N].t_ms >= r->start_ms)
			put_smp(r->s5, &r->n_s5, NGD_DROP_S5_N, &r->lost_s5, &d->pre5[i % NGD_DROP_PRE_N]);
	for (u32 i = first_held(d->prem_n, NGD_DROP_PRE_M); i < d->prem_n; i++)
		if (d->prem[i % NGD_DROP_PRE_M].t_ms + NGD_LIVE_SLOW_MS > r->start_ms)
			put_smp(r->sm, &r->n_sm, NGD_DROP_SM_N, &r->lost_sm, &d->prem[i % NGD_DROP_PRE_M]);
	cursors(d, m);
	d->omci_next_ms = 0;                           /* pull the window's OMCI at once */
	d->changed = true;
	return r;
}

static void rec_extend(struct ngd_drop_rec *r, u64 t, u8 trig)
{
	u64 e = t + NGD_DROP_AFTER_MS, cap = r->t_ms + NGD_DROP_MAX_MS;
	if (trig == NGD_DROP_T_O5) r->exits++;
	else r->link_drops++;
	if (t > r->last_trigger_ms) r->last_trigger_ms = t;
	if (e > cap) e = cap;
	if (e > r->end_ms) r->end_ms = e;
}

static void rec_close(struct ngd_drop *d, struct ngd_drop_rec *r, u64 now_ms, s64 wall_off)
{
	r->state = NGD_DROP_CLOSED;
	r->closed_ms = now_ms;
	r->wall_off_ms = wall_off;
	d->s->open = 0;
	d->changed = true;
}

bool ngd_drop_close_due(const struct ngd_drop *d, u64 now_ms)
{
	const struct ngd_drop_rec *r = d->s && d->s->open && d->s->open <= NGD_DROP_N ? &d->s->rec[d->s->open - 1u] : NULL;
	return r && now_ms >= r->end_ms;
}

void ngd_drop_close(struct ngd_drop *d, u64 now_ms, s64 wall_off)
{
	struct ngd_drop_rec *r = ngd_drop_open_rec(d);
	if (r) rec_close(d, r, now_ms, wall_off);
}

u64 ngd_drop_next(const struct ngd_drop *d)
{
	if (!d->s || !d->s->open || d->s->open > NGD_DROP_N) return ~0ull;
	return d->s->rec[d->s->open - 1u].end_ms;
}

/* one trigger at time t (from a timeline or link entry): extend the open record, or open one */
static struct ngd_drop_rec *trigger(struct ngd_drop *d, const struct ngd_ev *m, u64 t, u8 trig, u32 from, u32 to, u32 port,
				    s64 wall_off, bool *opened)
{
	struct ngd_drop_rec *r = ngd_drop_open_rec(d);
	if (r && t <= r->end_ms) {
		rec_extend(r, t, trig);
		d->changed = true;
		return r;
	}
	if (r) rec_close(d, r, r->end_ms, wall_off);   /* (the caller closes a due record before the scan: not reached) */
	r = rec_open(d, m, t, trig, from, to, port, wall_off);
	if (r) {
		if (trig == NGD_DROP_T_O5) r->exits = 1;
		else r->link_drops = 1;
		*opened = true;
	}
	return r;
}

bool ngd_drop_scan(struct ngd_drop *d, const struct ngd_ev *m, u64 now_ms, s64 wall_off)
{
	bool opened = false;
	struct ngd_drop_rec *r;
	u32 ti, li, tcut, lcut;
	(void)now_ms;
	if (!d->s) return false;
	r = ngd_drop_open_rec(d);
	/* the triggers, in time order across the timeline and the link ring. An entry the rings no longer hold (more pushes
	 * between two scans than a ring keeps: a drain is bounded, NGD_EV_DRAIN_MAX) cannot be looked at: counted as lost in the
	 * open record */
	ti = d->tl_seen < first_held(m->tl_n, NGD_EV_TL_N) ? first_held(m->tl_n, NGD_EV_TL_N) : d->tl_seen;
	li = d->lk_seen < first_held(m->lk_n, NGD_EV_LK_N) ? first_held(m->lk_n, NGD_EV_LK_N) : d->lk_seen;
	if (r) {
		r->lost_tl += ti - d->tl_seen;
		r->lost_lk += li - d->lk_seen;
	}
	tcut = ti;                                         /* entries below the cut are in the record already (or before it) */
	lcut = li;
	while (ti < m->tl_n || li < m->lk_n) {
		const struct ngd_ev_tl *te = ti < m->tl_n ? &m->tl[ti % NGD_EV_TL_N] : NULL;
		const struct ngd_ev_lk *le = li < m->lk_n ? &m->lk[li % NGD_EV_LK_N] : NULL;
		bool take_tl = te && (!le || te->t_ms <= le->t_ms);
		if (take_tl) {
			if (tl_trigger(te)) {
				r = trigger(d, m, te->t_ms, NGD_DROP_T_O5, te->prev, te->state, 0u, wall_off, &opened);
				if (opened) { tcut = m->tl_n; lcut = m->lk_n; }   /* rec_open copied the rest of both rings */
			}
			if (r && ti >= tcut) { put_tl(r, te); d->changed = true; }
			ti++;
		} else {
			if (lk_trigger(le)) {
				r = trigger(d, m, le->t_ms, NGD_DROP_T_LINK, le->old, le->nw, le->port, wall_off, &opened);
				if (opened) { tcut = m->tl_n; lcut = m->lk_n; }
			}
			if (r && li >= lcut) { put_lk(r, le); d->changed = true; }
			li++;
		}
	}
	/* (rec_open moved every cursor to the rings' counts: the loop above only counted triggers after it) */
	d->tl_seen = m->tl_n;
	d->lk_seen = m->lk_n;
	r = ngd_drop_open_rec(d);
	if (r) {
		u32 pi = d->pl_seen < first_held(m->pl_n, NGD_EV_PL_N) ? first_held(m->pl_n, NGD_EV_PL_N) : d->pl_seen;
		u32 ai = d->al_seen < first_held(m->al_n, NGD_EV_AL_N) ? first_held(m->al_n, NGD_EV_AL_N) : d->al_seen;
		u32 oi = d->os_seen < first_held(m->os_n, NGD_EV_OS_N) ? first_held(m->os_n, NGD_EV_OS_N) : d->os_seen;
		/* the copies the ring still holds take its newest count / last time / decode (a run or a chatter entry grows in
		 * place); a copy is refreshed only while its push index is held */
		for (u32 k = 0; k < r->n_pl; k++) {
			struct ngd_drop_pl *o = &r->pl[k];
			if (!o->seq || o->seq - 1u < first_held(m->pl_n, NGD_EV_PL_N) || o->seq > m->pl_n) continue;
			const struct ngd_ev_pl *e = &m->pl[(o->seq - 1u) % NGD_EV_PL_N];
			if (e->count != o->count || e->last_ms != o->last_ms || memcmp(e->info, o->info, NGD_EV_INFO)) {
				pl_copy(o, e, o->seq);
				d->changed = true;
			}
		}
		r->lost_pl += pi - d->pl_seen;
		r->lost_al += ai - d->al_seen;
		r->lost_os += oi - d->os_seen;
		for (; pi < m->pl_n; pi++) { put_pl(r, &m->pl[pi % NGD_EV_PL_N], pi + 1u); d->changed = true; }
		for (; ai < m->al_n; ai++) { put_al(r, &m->al[ai % NGD_EV_AL_N]); d->changed = true; }
		for (; oi < m->os_n; oi++) { put_os(r, &m->os[oi % NGD_EV_OS_N]); d->changed = true; }
		r->wall_off_ms = wall_off;
	}
	d->pl_seen = m->pl_n;
	d->al_seen = m->al_n;
	d->os_seen = m->os_n;
	return opened;
}

/* ------------------------------------------------------------------------------------------------ samples */
void ngd_drop_sample(struct ngd_drop *d, u32 kind, u64 t_ms, const s32 v[NGD_DROP_COLS])
{
	struct ngd_drop_smp s;
	struct ngd_drop_rec *r;
	s.t_ms = t_ms;
	memcpy(s.v, v, sizeof s.v);
	if (kind == 5u) {
		d->pre5[d->pre5_n++ % NGD_DROP_PRE_N] = s;
		d->s5_reads++;
		d->mem_low = v[NGD_DROP_COL_MEM] != NGD_LIVE_NULL && v[NGD_DROP_COL_MEM] >= 0 &&
			     (u32)v[NGD_DROP_COL_MEM] < OMNG_MEM_FLOOR_KB;
	} else {
		d->prem[d->prem_n++ % NGD_DROP_PRE_M] = s;
	}
	r = ngd_drop_open_rec(d);
	if (!r || t_ms + (kind == 5u ? 0u : NGD_LIVE_SLOW_MS) <= r->start_ms || t_ms > r->end_ms) return;
	if (kind == 5u) put_smp(r->s5, &r->n_s5, NGD_DROP_S5_N, &r->lost_s5, &s);
	else put_smp(r->sm, &r->n_sm, NGD_DROP_SM_N, &r->lost_sm, &s);
	d->changed = true;
}

/* ------------------------------------------------------------------------------------------------ OMCI */
/* a stream of "next" messages is one entry: Get all alarms next (12), MIB upload next (14), Download section (20), Get next (26) */
static bool om_stream(u32 action) { return action == 12u || action == 14u || action == 20u || action == 26u; }

void ngd_drop_omci_msg(struct ngd_drop *d, u32 seq, u64 t_ms, u32 dir, u32 flags, u32 origin, const u8 *msg, u32 len)
{
	struct ngd_drop_rec *r = ngd_drop_open_rec(d);
	struct ngd_drop_om n;
	u32 action, co;
	if (!r) return;
	if (!msg || len < 8u) {                         /* not an OMCI header: nothing to say about it */
		r->omci_skipped++;
		return;
	}
	memset(&n, 0, sizeof n);
	n.t_ms = n.last_ms = t_ms;
	n.seq = seq;
	n.count = 1;
	n.dir = (u8)(dir & 1u);
	n.flags = (u8)flags;
	n.origin = (u8)(origin < OLOG_O_N ? origin : 0u);
	n.tid = (u16)get_be16(msg);
	n.mt = msg[2];
	n.cls = (u16)get_be16(msg + 4);
	n.inst = (u16)get_be16(msg + 6);
	n.len = (u16)(len > 0xffffu ? 0xffffu : len);
	action = n.mt & 0x1fu;
	co = msg[3] == 0x0bu ? 10u : 8u;               /* extended (device id 0x0B): a 2-byte length before the contents */
	if ((n.mt & 0x20u) && ((OMIO_RESULT_ACTIONS >> action) & 1u) && len > co) {   /* omci_wire.h: an AK of these carries a result */
		n.has_result = 1;
		n.result = msg[co];
		if ((action == 9u || action == 28u) && len >= co + 3u) {   /* Get / Get current data answer: result, mask */
			n.has_mask = 1;
			n.mask = (u16)get_be16(msg + co + 1u);
		}
	} else if ((n.mt & 0x40u) && (action == 8u || action == 9u || action == 28u) && len >= co + 2u) {
		n.has_mask = 1;                            /* a Set / Get / Get current data request: its attribute mask */
		n.mask = (u16)get_be16(msg + co);
	}
	if (om_stream(action))
		for (u32 k = 0; k < 2u && k < r->n_om; k++) {
			struct ngd_drop_om *o = &r->om[r->n_om - 1u - k];
			if (o->dir == n.dir && o->mt == n.mt && o->cls == n.cls && o->inst == n.inst && o->has_result == n.has_result &&
			    o->result == n.result && o->count < 0xffffffffu) {
				o->count++;
				o->last_ms = t_ms;
				d->changed = true;
				return;
			}
		}
	if (r->n_om >= NGD_DROP_OM_N) { r->lost_om++; return; }
	r->om[r->n_om++] = n;
	d->changed = true;
}

int ngd_drop_omci(struct ngd_drop *d, const void *map, u64 size)
{
	struct ngd_drop_rec *r = ngd_drop_open_rec(d);
	const struct olog_hdr *h = (const struct olog_hdr *)map;
	const u8 *data;
	u32 D, t1, w, pos, head;
	int taken = 0;
	if (olog_check(map, size)) return -1;
	if (!r) return 0;
	data = (const u8 *)map + OLOG_HDR_BYTES;
	D = h->data_size;
	head = __atomic_load_n(&h->head, __ATOMIC_ACQUIRE);
	if (head < r->omci_seq) r->omci_seq = 0;       /* a new log (omcid made it again): its seqs start at 1 */
	t1 = __atomic_load_n(&h->tpos, __ATOMIC_ACQUIRE);
	w = __atomic_load_n(&h->wpos, __ATOMIC_ACQUIRE);
	if ((u32)(w - t1) > D) return -1;
	pos = t1;
	while (pos != w) {
		u32 o = pos % D, t2, sz;
		struct olog_rec rh;
		u8 mb[16];
		u32 nb;
		if ((u32)(w - pos) > D) break;
		if (D - o < OLOG_REC_HDR) { pos += D - o; continue; }   /* the implicit skip at the end of the ring */
		memcpy(&rh, data + o, sizeof rh);
		nb = rh.len < sizeof mb ? rh.len : (u32)sizeof mb;
		if (rh.size >= OLOG_REC_HDR + nb && rh.size <= D - o) memcpy(mb, data + o + OLOG_REC_HDR, nb);
		else nb = 0;
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		t2 = __atomic_load_n(&h->tpos, __ATOMIC_ACQUIRE);
		if ((u32)(t2 - t1) > (u32)(pos - t1)) {    /* the writer released this record while it was copied: go on from t2 */
			r->omci_skipped++;
			t1 = pos = t2;
			continue;
		}
		sz = rh.size;
		if (sz < OLOG_REC_HDR || (sz & 3u) || sz > D - o || sz > (u32)(w - pos)) break;   /* a header that does not hold */
		if (!rh.seq) { pos += sz; continue; }      /* a pad */
		if (olog_align4(OLOG_REC_HDR + (u32)rh.len + rh.blen) != sz || rh.len > OLOG_MSG_MAX) break;
		if (rh.seq > r->omci_seq) {
			u64 t = (u64)rh.sec * 1000u + (rh.ms < 1000u ? rh.ms : 999u);
			r->omci_seq = rh.seq;
			if (t >= r->start_ms && t <= r->end_ms) {
				ngd_drop_omci_msg(d, rh.seq, t, rh.dir, rh.flags, rh.origin, nb ? mb : NULL, nb < rh.len ? rh.len : nb);
				taken++;
			}
		}
		pos += sz;
	}
	return taken;
}

/* ------------------------------------------------------------------------------------------------ the document */
/* days since 1970-01-01 -> y, m, d (Howard Hinnant's civil_from_days) */
static void civil(s64 z, s64 *y, u32 *m, u32 *dd)
{
	z += 719468;
	s64 era = (z >= 0 ? z : z - 146096) / 146097;
	u32 doe = (u32)(z - era * 146097);
	u32 yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
	s64 yy = (s64)yoe + era * 400;
	u32 doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
	u32 mp = (5u * doy + 2u) / 153u;
	*dd = doy - (153u * mp + 2u) / 5u + 1u;
	*m = mp < 10u ? mp + 3u : mp - 9u;
	*y = yy + (*m <= 2u);
}

void ngd_drop_iso(s64 wall_ms, char out[32])
{
	s64 y, sec, days;
	u32 mo, dd, ms, sod;
	out[0] = 0;
	if (wall_ms < 0 || wall_ms > 253402300799999ll) return;   /* (after 9999-12-31: not a clock) */
	ms = (u32)(wall_ms % 1000);
	sec = wall_ms / 1000;
	days = sec / 86400;
	sod = (u32)(sec % 86400);
	civil(days, &y, &mo, &dd);
	snprintf(out, 32, "%04lld-%02u-%02uT%02u:%02u:%02u.%03uZ", (long long)y, mo, dd, sod / 3600u, sod / 60u % 60u, sod % 60u, ms);
}

static void key(strbuf *sb, const char *k, bool comma)
{
	if (comma) sb_putc(sb, ',');
	omng_json_key(sb, k);
}
static void ku(strbuf *sb, const char *k, u32 v) { key(sb, k, true); sb_putu(sb, v); }
static void ku64(strbuf *sb, const char *k, u64 v, bool comma) { key(sb, k, comma); sb_putu64(sb, v); }
static void kb(strbuf *sb, const char *k, bool v) { key(sb, k, true); omng_json_bool(sb, v); }
static void ks(strbuf *sb, const char *k, const char *v) { key(sb, k, true); omng_json_str(sb, v); }
static void kun(strbuf *sb, const char *k, bool has, u32 v)
{
	key(sb, k, true);
	if (has) sb_putu(sb, v);
	else sb_puts(sb, "null");
}
/* ,"wall":"<ISO>" of a mono time (null when the clock gives no date) */
static void kwall(strbuf *sb, u64 mono, s64 off)
{
	char iso[32];
	ngd_drop_iso((s64)mono + off, iso);
	key(sb, "wall", true);
	if (iso[0]) omng_json_str(sb, iso);
	else sb_puts(sb, "null");
}
/* "mono_ms":t,"wall":… — the opening pair of every entry */
static void stamp(strbuf *sb, u64 t, s64 off)
{
	ku64(sb, "mono_ms", t, false);
	kwall(sb, t, off);
}

static const char *trig_name(u32 t) { return t == NGD_DROP_T_O5 ? "o5_exit" : t == NGD_DROP_T_LINK ? "host_link_down" : "unknown"; }

static void samples(strbuf *sb, const char *name, u32 period, const struct ngd_drop_smp *a, u32 n, s64 off)
{
	char iso[32];
	key(sb, name, true);
	sb_puts(sb, "{\"period_ms\":");
	sb_putu(sb, period);
	key(sb, "mono_ms", true);
	sb_putc(sb, '[');
	for (u32 i = 0; i < n; i++) {
		if (i) sb_putc(sb, ',');
		sb_putu64(sb, a[i].t_ms);
	}
	sb_putc(sb, ']');
	key(sb, "wall_first", true);                    /* the first sample's wall time (the others: + their mono distance) */
	if (n && (ngd_drop_iso((s64)a[0].t_ms + off, iso), iso[0])) omng_json_str(sb, iso);
	else sb_puts(sb, "null");
	key(sb, "m", true);
	sb_putc(sb, '{');
	for (u32 c = 0; c < NGD_DROP_COLS; c++) {
		key(sb, ngd_drop_cols[c], c != 0);
		sb_putc(sb, '[');
		for (u32 i = 0; i < n; i++) {
			if (i) sb_putc(sb, ',');
			if (a[i].v[c] == NGD_LIVE_NULL) sb_puts(sb, "null");
			else sb_printf(sb, "%d", (int)a[i].v[c]);
		}
		sb_putc(sb, ']');
	}
	sb_puts(sb, "}}");
}

static void rec_json(strbuf *sb, const struct ngd_drop_rec *r, s64 off, s64 off_now)
{
	char mk[24];
	sb_putc(sb, '{');
	key(sb, "id", false);
	sb_putu(sb, r->id);
	ks(sb, "state", r->state == NGD_DROP_OPEN ? "open" : "closed");
	ks(sb, "trigger", trig_name(r->trigger));
	ku64(sb, "mono_ms", r->t_ms, true);
	kwall(sb, r->t_ms, off);
	ku(sb, "from", r->from);
	ku(sb, "to", r->to);
	kun(sb, "port", r->trigger == NGD_DROP_T_LINK, r->port);
	ku(sb, "exits", r->exits);
	ku(sb, "link_drops", r->link_drops);
	ku64(sb, "last_trigger_ms", r->last_trigger_ms, true);
	ku64(sb, "start_ms", r->start_ms, true);
	ku64(sb, "end_ms", r->end_ms, true);
	key(sb, "closed_ms", true);
	if (r->state == NGD_DROP_CLOSED) sb_putu64(sb, r->closed_ms); else sb_puts(sb, "null");
	kb(sb, "restarted", r->restarted != 0);
	key(sb, "wall_off_ms", true);
	sb_printf(sb, "%lld", (long long)r->wall_off_ms);
	key(sb, "clock_moved_ms", true);                /* the clock's offset now minus the one this record last saw */
	sb_printf(sb, "%lld", (long long)(off_now - r->wall_off_ms));
	sb_puts(sb, ",\"timeline\":[");
	for (u32 i = 0; i < r->n_tl; i++) {
		if (i) sb_putc(sb, ',');
		sb_putc(sb, '{');
		stamp(sb, r->tl[i].t_ms, off);
		ku(sb, "state", r->tl[i].state);
		ku(sb, "previous", r->tl[i].prev);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"ploam\":[");
	for (u32 i = 0; i < r->n_pl; i++) {
		const struct ngd_drop_pl *e = &r->pl[i];
		if (i) sb_putc(sb, ',');
		sb_putc(sb, '{');
		stamp(sb, e->t_ms, off);
		ku64(sb, "last_ms", e->last_ms, true);
		ku(sb, "count", e->count);
		ks(sb, "dir", e->dir == NGD_DIR_DS ? "ds" : "us");
		ku(sb, "id", e->id);
		ks(sb, "name", ngd_ploam_name(e->dir, e->id));
		kun(sb, "onu_id", e->has_onu, e->onu_id);
		kb(sb, "secret", e->secret != 0);
		ks(sb, "info", e->info);
		key(sb, "maker", true);
		if (e->has_maker) {
			mk[ngd_attr_text(e->maker, 4, mk)] = 0;
			omng_json_str(sb, mk);
		} else {
			sb_puts(sb, "null");
		}
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"alarms\":[");
	for (u32 i = 0; i < r->n_al; i++) {
		const struct ngd_drop_al *e = &r->al[i];
		if (i) sb_putc(sb, ',');
		sb_putc(sb, '{');
		stamp(sb, e->t_ms, off);
		ks(sb, "source", e->source == NGD_AL_ONU ? "onu" : "optic");
		ks(sb, "kind", e->kind == NGD_ALK_ALARM ? "alarm" : e->kind == NGD_ALK_TX_FAULT ? "tx_fault" : "tx_disable_pin");
		ku(sb, "code", e->code);
		ks(sb, "name", ngd_alarm_name(e->source, e->kind, e->code));
		kb(sb, "set", e->set != 0);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"link\":[");
	for (u32 i = 0; i < r->n_lk; i++) {
		const struct ngd_drop_lk *e = &r->lk[i];
		if (i) sb_putc(sb, ',');
		sb_putc(sb, '{');
		stamp(sb, e->t_ms, off);
		ks(sb, "kind", ngd_link_kind_name(e->kind));
		kun(sb, "port", e->has & NGD_LK_HAS_PORT, e->port);
		kun(sb, "index", e->has & NGD_LK_HAS_INDEX, e->index);
		kun(sb, "old", e->has & NGD_LK_HAS_OLDNEW, e->old);
		kun(sb, "new", e->has & (NGD_LK_HAS_OLDNEW | NGD_LK_HAS_NEW), e->nw);
		kun(sb, "speed", e->has & NGD_LK_HAS_SPEED, e->speed);
		kun(sb, "duplex", e->has & NGD_LK_HAS_SPEED, e->duplex);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"optic_states\":[");
	for (u32 i = 0; i < r->n_os; i++) {
		if (i) sb_putc(sb, ',');
		sb_putc(sb, '{');
		stamp(sb, r->os[i].t_ms, off);
		ku(sb, "state", r->os[i].state);
		ks(sb, "name", ngd_optic_state_name(r->os[i].state));
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"omci\":[");
	for (u32 i = 0; i < r->n_om; i++) {
		const struct ngd_drop_om *e = &r->om[i];
		const char *an = trc_type_name(e->mt & 0x1fu), *rn = e->has_result ? trc_result_name(e->result) : NULL;
		if (i) sb_putc(sb, ',');
		sb_putc(sb, '{');
		stamp(sb, e->t_ms, off);
		ku64(sb, "last_ms", e->last_ms, true);
		ku(sb, "count", e->count);
		ku(sb, "seq", e->seq);
		ks(sb, "dir", e->dir ? "us" : "ds");
		ku(sb, "tid", e->tid);
		ku(sb, "action", e->mt & 0x1fu);
		key(sb, "action_name", true);
		if (an) omng_json_str(sb, an); else sb_puts(sb, "null");
		kb(sb, "ar", (e->mt & 0x40u) != 0);
		kb(sb, "ak", (e->mt & 0x20u) != 0);
		ku(sb, "cls", e->cls);
		ku(sb, "inst", e->inst);
		kun(sb, "result", e->has_result, e->result);
		key(sb, "result_name", true);
		if (rn) omng_json_str(sb, rn); else sb_puts(sb, "null");
		kun(sb, "mask", e->has_mask, e->mask);
		key(sb, "origin", true);
		if (olog_origin_name(e->origin)) omng_json_str(sb, olog_origin_name(e->origin)); else sb_puts(sb, "null");
		ku(sb, "flags", e->flags);
		ku(sb, "len", e->len);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	samples(sb, "samples_5s", NGD_DROP_S5_MS, r->s5, r->n_s5, off);
	samples(sb, "samples_min", NGD_LIVE_SLOW_MS, r->sm, r->n_sm, off);
	sb_puts(sb, ",\"lost\":{");
	key(sb, "timeline", false);
	sb_putu(sb, r->lost_tl);
	ku(sb, "ploam", r->lost_pl);
	ku(sb, "alarms", r->lost_al);
	ku(sb, "link", r->lost_lk);
	ku(sb, "optic_states", r->lost_os);
	ku(sb, "omci", r->lost_om);
	ku(sb, "omci_unreadable", r->omci_skipped);
	ku(sb, "samples_5s", r->lost_s5);
	ku(sb, "samples_min", r->lost_sm);
	sb_puts(sb, "}}");
}

void ngd_drop_json_body(strbuf *sb, const struct ngd_drop *d, const char *version, s32 pid, u64 now_ms, s64 wall_off)
{
	const struct ngd_drop_store *s = d->s;
	u32 order[NGD_DROP_N], n = 0;
	char iso[32];
	omng_env_open(sb, NGD_DROP_TOOL, version, pid);
	sb_puts(sb, ",\"" NGD_DROP_TOOL "\":{\"kept\":");
	sb_putu(sb, NGD_DROP_N);
	ku(sb, "recorded", s ? s->recorded : 0u);
	ku(sb, "replaced", s && s->recorded > NGD_DROP_N ? s->recorded - NGD_DROP_N : 0u);
	ku(sb, "before_ms", NGD_DROP_BEFORE_MS);
	ku(sb, "after_ms", NGD_DROP_AFTER_MS);
	ku(sb, "max_ms", NGD_DROP_MAX_MS);
	ku64(sb, "now_ms", now_ms, true);
	key(sb, "wall_now", true);
	ngd_drop_iso((s64)now_ms + wall_off, iso);
	if (iso[0]) omng_json_str(sb, iso); else sb_puts(sb, "null");
	key(sb, "wall_off_ms", true);
	sb_printf(sb, "%lld", (long long)wall_off);
	ku(sb, "restarts", s && s->attached ? s->attached - 1u : 0u);
	ku(sb, "samples_5s_taken", d->s5_reads);
	kb(sb, "memory_low", d->mem_low);
	/* the records, oldest first */
	for (u32 i = 0; s && i < NGD_DROP_N; i++)
		if (s->rec[i].state != NGD_DROP_EMPTY) order[n++] = i;
	for (u32 i = 1; i < n; i++)
		for (u32 j = i; j > 0 && s->rec[order[j - 1]].id > s->rec[order[j]].id; j--) {
			u32 t = order[j];
			order[j] = order[j - 1];
			order[j - 1] = t;
		}
	sb_puts(sb, ",\"records\":[");
	for (u32 i = 0; i < n; i++) {
		if (i) sb_putc(sb, ',');
		rec_json(sb, &s->rec[order[i]], wall_off, wall_off);
	}
	sb_puts(sb, "]}");
}
