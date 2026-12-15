/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd_api.h"
#include <string.h>

u64 ngd_api_seq(const char *a, u32 an, const char *b, u32 bn)
{
	u64 h = 0xcbf29ce484222325ull;                    /* FNV-1a 64 */
	for (u32 i = 0; i < an; i++) h = (h ^ (u8)a[i]) * 0x100000001b3ull;
	for (u32 i = 0; i < bn; i++) h = (h ^ (u8)b[i]) * 0x100000001b3ull;
	h = (h ^ (h >> 53)) & ((1ull << 53) - 1u);         /* 53 bits: exact in JSON and in ucode */
	return h ? h : 1u;
}

/* the four rings, in the order a tie in time is broken */
enum { R_TL = 0, R_AL, R_LK, R_OS, R_N };
static const u32 ring_cap[R_N] = { NGD_EV_TL_N, NGD_EV_AL_N, NGD_EV_LK_N, NGD_EV_OS_N };

static u32 *mark_of(struct ngd_api_ann *a, int r)
{
	return r == R_TL ? &a->tl_n : r == R_AL ? &a->al_n : r == R_LK ? &a->lk_n : &a->os_n;
}

static u32 pushed(const struct ngd_ev *m, int r)
{
	return r == R_TL ? m->tl_n : r == R_AL ? m->al_n : r == R_LK ? m->lk_n : m->os_n;
}

static u64 t_of(const struct ngd_ev *m, int r, u32 k)
{
	switch (r) {
	case R_TL: return m->tl[k % NGD_EV_TL_N].t_ms;
	case R_AL: return m->al[k % NGD_EV_AL_N].t_ms;
	case R_LK: return m->lk[k % NGD_EV_LK_N].t_ms;
	default:   return m->os[k % NGD_EV_OS_N].t_ms;
	}
}

static const char *alarm_kind(u8 k)
{
	return k == NGD_ALK_ALARM ? "alarm" : k == NGD_ALK_TX_FAULT ? "tx_fault" : "tx_disable_pin";
}

/* one entry: its event (NULL type = an entry that is not evented: a link-ring kind other than `link`) */
static const char *build(const struct ngd_ev *m, int r, u32 k, const struct ngd_ub_rb *rb)
{
	void *u = rb ? rb->u : NULL;
	switch (r) {
	case R_TL: {
		const struct ngd_ev_tl *e = &m->tl[k % NGD_EV_TL_N];
		if (!rb) return "ploam.state";
		rb->u32(u, "state", e->state);
		rb->u32(u, "prev", e->prev);
		rb->u64(u, "mono_ms", e->t_ms);
		rb->str(u, "source", e->initial ? "initial" : "event");
		return "ploam.state";
	}
	case R_AL: {
		const struct ngd_ev_al *e = &m->al[k % NGD_EV_AL_N];
		if (!rb) return "alarm";
		rb->str(u, "source", e->source == NGD_AL_ONU ? "onu" : "optic");
		rb->str(u, "kind", alarm_kind(e->kind));
		rb->u32(u, "id", e->code);
		rb->str(u, "name", ngd_alarm_name(e->source, e->kind, e->code));
		rb->boolean(u, "on", e->set != 0);
		rb->u64(u, "mono_ms", e->t_ms);
		return "alarm";
	}
	case R_LK: {
		const struct ngd_ev_lk *e = &m->lk[k % NGD_EV_LK_N];
		if (e->kind != NGD_LK_LINK) return NULL;
		if (!rb) return "link";
		/* the driver's raw values, as events.json's link[]: port, old / new link state, speed, duplex */
		rb->u32(u, "port", e->port);
		rb->u32(u, "old", e->old);
		rb->u32(u, "new", e->nw);
		rb->u32(u, "speed", e->speed);
		rb->u32(u, "duplex", e->duplex);
		rb->u64(u, "mono_ms", e->t_ms);
		return "link";
	}
	default: {
		const struct ngd_ev_os *e = &m->os[k % NGD_EV_OS_N];
		if (!rb) return "optic.state";
		rb->u32(u, "state", e->state);
		rb->str(u, "name", ngd_optic_state_name(e->state));
		rb->u64(u, "mono_ms", e->t_ms);
		return "optic.state";
	}
	}
}

static void emit(struct ngd_api_ann *a, const struct ngd_api_evsink *s, const struct ngd_ev *m, int r, u32 k, u32 inv_seq)
{
	const char *type = r < R_N ? build(m, r, k, NULL) : "inventory";
	const struct ngd_ub_rb *rb;
	if (!type) return;                                /* not an evented kind */
	rb = s->begin(s->u);
	if (!rb) return;                                  /* nobody listens (any more): nothing built, nothing counted */
	rb->u32(rb->u, "ev", ++a->ev);
	if (r < R_N) build(m, r, k, rb);
	else rb->u32(rb->u, "inv_seq", inv_seq);
	if (s->send(s->u, type) == 0) a->sent++;
	else a->undelivered++;
}

void ngd_api_announce(struct ngd_api_ann *a, const struct ngd_ev *m, u32 inv_seq, const struct ngd_api_evsink *s)
{
	bool sub = a->primed && s->subscribed(s->u);
	if (!sub) {                                       /* the first look, or nobody listens: take the marks, announce nothing */
		for (int r = 0; r < R_N; r++) *mark_of(a, r) = pushed(m, r);
		a->inv_seq = inv_seq;
		a->primed = true;
		return;
	}
	for (int r = 0; r < R_N; r++) {                   /* entries the ring overwrote before their turn: their numbers are gone */
		u32 *k = mark_of(a, r), n = pushed(m, r);
		if (n - *k > ring_cap[r]) {
			u32 gone = n - *k - ring_cap[r];
			a->lost += gone;
			a->ev += gone;
			*k = n - ring_cap[r];
		}
	}
	for (;;) {                                        /* the oldest pending entry of any ring next (a tie: the ring order) */
		int best = -1;
		u64 bt = 0;
		for (int r = 0; r < R_N; r++) {
			u32 k = *mark_of(a, r);
			if (k == pushed(m, r)) continue;
			if (best < 0 || t_of(m, r, k) < bt) {
				best = r;
				bt = t_of(m, r, k);
			}
		}
		if (best < 0) break;
		emit(a, s, m, best, (*mark_of(a, best))++, 0);
	}
	if (inv_seq != a->inv_seq) {
		a->inv_seq = inv_seq;
		emit(a, s, m, R_N, 0, inv_seq);
	}
}
