/* SPDX-License-Identifier: GPL-2.0-only */
#include "pol_det.h"
#include "str/str.h"
#include "io/io.h"
#include "proc/proc.h"
#include <string.h>

#pragma GCC poison open write io_write_all io_replace_file unlink rename proc_spawn ioctl kill

void pol_det_init(struct pol_det *d)
{
	memset(d, 0, sizeof *d);
}

/* omci_wire.h OMIO_RESULT_ACTIONS: the actions whose answer starts with a result byte (omio_count counts its result) */
static bool result_action(u32 act)
{
	return act < 32u && ((OMIO_RESULT_ACTIONS >> act) & 1u) != 0u;
}

u32 pol_det_rx(struct pol_det *d, const u8 *m, u32 len, u64 now)
{
	u32 mt, act, cls, r = 0;
	/* omio_count's own early returns: a message too short or of another device id is not counted (and moves no clock) */
	if (!m || len < 8u || (m[3] != OMIO_DEV_BASE && m[3] != OMIO_DEV_EXT))
		return 0;
	mt = m[2];
	act = mt & OMIO_MT_ACTION;
	cls = get_be16(m + 4);
	/* the silence: every counted downstream message (ngd_eng_page: dir[DOWN].last_s moved) */
	d->down_ms = now;
	d->down_seen = true;
	d->stall_fired = false;
	d->o5_armed = false;
	/* the counts (fb_act's actions, any message type; the MIB upload REQUESTS of ME 2; downstream upload next) */
	if (act == OMIO_ACT_CREATE || act == OMIO_ACT_DELETE || act == OMIO_ACT_SET || act == 29u ||
	    act == OMIO_ACT_MIB_UPLOAD || act == OMIO_ACT_MIB_UPLOAD_NEXT || act == OMIO_ACT_RESET)
		d->cnt.act++;
	if (act == OMIO_ACT_MIB_UPLOAD_NEXT)
		d->cnt.next++;
	if ((mt & OMIO_MT_AR) && cls == OMIO_CLASS_DATA && act == OMIO_ACT_MIB_UPLOAD)
		d->cnt.up++;
	/* eng_marks / eng_nothing_made's counts */
	if (act == OMIO_ACT_CREATE) {
		d->creates++;
		if ((mt & OMIO_MT_AR) && (cls == 268u || cls == 47u || cls == 266u))
			d->svc++;
	}
	if (act == OMIO_ACT_MIB_UPLOAD || act == OMIO_ACT_MIB_UPLOAD_NEXT || act == OMIO_ACT_RESET) {
		d->marks++;                              /* a MIB upload (next) or reset: the set-up window starts again */
		d->cr_base = d->creates;
	}
	if ((mt & OMIO_MT_AR) && cls == OMIO_CLASS_DATA && act == OMIO_ACT_RESET) {
		/* the OLT's MIB reset: a new cycle (ngd_eng_reset + ngd_fb_arm on the counts that include the reset itself) */
		d->cycles++;
		d->reset_ms = now;
		ngd_fb_arm_c(&d->prov, &d->cnt, now);
		d->prov_fired = false;
		d->nsig = 0;                             /* every refusal is news again */
		r |= POL_DET_RESET;
	}
	/* the tracker follows the counts at the message's own time (the quiet time runs from the last provisioning message) */
	if (d->prov.armed && !d->prov_fired)
		(void)ngd_fb_quiet_c(&d->prov, &d->cnt, now, 0xffffffffu);
	return r;
}

bool pol_det_tx(struct pol_det *d, const u8 *m, u32 len, struct pol_det_refusal *r)
{
	u32 mt, act, rpos, res, sg, k;
	if (!m || len < 8u || (m[3] != OMIO_DEV_BASE && m[3] != OMIO_DEV_EXT))
		return false;
	mt = m[2];
	act = mt & OMIO_MT_ACTION;
	if (!(mt & OMIO_MT_AK) || (mt & OMIO_MT_AR) || !result_action(act))
		return false;                            /* a response with a result (omio_count's arm) */
	rpos = m[3] == OMIO_DEV_EXT ? 10u : 8u;
	if (len <= rpos)
		return false;
	res = m[rpos] & 15u;
	if (res == 0u || res == 6u)
		return false;                            /* success, busy: no refusal (eng_refused) */
	r->cls = get_be16(m + 4);
	r->inst = get_be16(m + 6);
	r->action = (u8)act;
	r->result = (u8)res;
	sg = (u32)r->cls << 16 | act << 8 | res;
	for (k = 0; k < d->nsig && d->sig[k] != sg; k++) {}
	if (d->nsig >= POL_DET_SIG_N)
		r->fresh = true;                         /* the set is full: cannot tell (eng_new_refusals) */
	else if (k < d->nsig)
		r->fresh = false;                        /* seen in this cycle */
	else {
		r->fresh = true;
		d->sig[d->nsig++] = sg;
	}
	d->n_refused++;
	if (r->fresh)
		d->n_fresh++;
	return true;
}

void pol_det_seed(struct pol_det *d, bool down_before, u32 svc_before, u64 now)
{
	if (down_before && !d->down_seen) {
		d->down_seen = true;                     /* the provider talked to the stick before this omcid started */
		d->down_ms = now;                        /* its silence counts from now (omci_ngd's first look: down_moved_ms) */
		d->stall_fired = false;
	}
	if (svc_before > d->svc)
		d->svc = svc_before;                     /* the page's count holds this omcid's too: the larger, never the sum */
}

void pol_det_ploam(struct pol_det *d, u32 cur, u32 prev, u64 now)
{
	if (cur == 5u && prev != 5u) {               /* O5 entered: the provider must talk within POL_DET_STALL_MS */
		d->o5_armed = true;
		d->o5_ms = now;
	} else if (cur != 5u) {
		d->o5_armed = false;                     /* O5 left (or never reached): the check ends */
	}
}

u32 pol_det_tick(struct pol_det *d, u64 now, u32 quiet_ms, bool *routine)
{
	u32 bits = 0;
	*routine = false;
	if (d->down_seen && !d->stall_fired && now - d->down_ms >= POL_DET_STALL_MS) {
		d->stall_fired = true;
		/* eng_nothing_made, negated: a Create since the last mark and a GEM / bridge port Create at all */
		*routine = d->creates != d->cr_base && d->svc != 0u;
		d->n_stall++;
		if (*routine)
			d->n_routine++;
		bits |= POL_DET_STALL;
	}
	if (d->o5_armed && now - d->o5_ms >= POL_DET_STALL_MS) {
		d->o5_armed = false;
		d->n_o5++;
		bits |= POL_DET_STALL_O5;
	}
	if (d->prov.armed && !d->prov_fired && ngd_fb_quiet_c(&d->prov, &d->cnt, now, quiet_ms)) {
		d->prov_fired = true;
		d->n_provisioned++;
		bits |= POL_DET_PROVISIONED;
	}
	return bits;
}

u64 pol_det_next(const struct pol_det *d, u32 quiet_ms)
{
	u64 t = 0;
	if (d->down_seen && !d->stall_fired)
		t = d->down_ms + POL_DET_STALL_MS;
	if (d->o5_armed && (!t || d->o5_ms + POL_DET_STALL_MS < t))
		t = d->o5_ms + POL_DET_STALL_MS;
	if (d->prov.armed && !d->prov_fired && d->prov.upload && (!t || d->prov.since_ms + quiet_ms < t))
		t = d->prov.since_ms + quiet_ms;
	return t;
}

/* ============================================================================ the provisioning tracker (pol_det.h) */
void ngd_fb_arm_c(struct ngd_fb *f, const struct ngd_prov *c, u64 now_ms)
{
	memset(f, 0, sizeof *f);
	f->armed = true;
	f->up0 = c->up;
	f->next0 = c->next;
	f->act = c->act;
	f->since_ms = now_ms;
}

bool ngd_fb_quiet_c(struct ngd_fb *f, const struct ngd_prov *c, u64 now_ms, u32 quiet_ms)
{
	if (!f->armed || !c) return false;
	/* the upload request itself, or its "next" requests (a reset seen after the upload request was already counted still
	 * sees the next ones move) */
	if (!f->upload && (c->up != f->up0 || c->next != f->next0))
		f->upload = true;
	if (c->act != f->act) {
		f->act = c->act;
		f->since_ms = now_ms;
	}
	return f->upload && now_ms - f->since_ms >= quiet_ms;
}
