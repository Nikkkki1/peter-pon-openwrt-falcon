/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_overlay.h"   /* the OLT never sees the overlay */
#include "omcid_svc.h"
#include "omcid_place.h"   /* an OLT ME 171 takes back the slot a LOCAL one holds */
#include "omcid_alarm.h"   /* omcid_notify_rx */
#include "omcid_persona.h" /* the persona's answer rule */
#include "omcid_present.h"
#include "omcid_asked.h"   /* the ledger of what the OLT asked and how it was answered */
#include "omcid_alu.h"
#include "base/base.h"
#include <string.h>
#include <errno.h>

static struct { bool valid; u16 tci; u32 len; u8 rsp[OMCI_FRAME_MAX]; } retx[2];

bool omcid_retx_lookup(const u8 *req, u32 req_len, const u8 **out, u32 *out_len)
{
	u16 tci;
	u32 s;
	if (!req || req_len < 3)
		return false;
	tci = (u16)((u32)req[0] << 8 | req[1]);
	s = tci >> 15;
	if (!retx[s].valid || retx[s].tci != tci)
		return false;
	if (!omci_rsp_wants_reply(retx[s].rsp, retx[s].len))
		return false;
	*out = retx[s].rsp;
	*out_len = retx[s].len;
	return true;
}

void omcid_retx_store(const u8 *req, u32 req_len, const u8 *rsp, u32 rsp_len)
{
	u32 s;
	if (!req || req_len < 2 || !rsp || rsp_len > sizeof retx[0].rsp || !omci_rsp_wants_reply(rsp, rsp_len))
		return;
	s = req[0] >> 7;
	retx[s].tci = (u16)((u32)req[0] << 8 | req[1]);
	retx[s].len = rsp_len;
	memcpy(retx[s].rsp, rsp, rsp_len);
	retx[s].valid = true;
}

void omcid_retx_clear(void)
{
	retx[0].valid = retx[1].valid = false;
}

static bool g_failed;

bool omcid_msg_handle_failed(void) { return g_failed; }

/* the result the handler put in the answer (its first content byte), else its return */
static u8 rsp_result(const struct omci_rsp *r, enum omci_result hr)
{
	return r->clen ? r->content[0] : (u8)hr;
}

static const struct omci_msg *g_olt_msg;
static struct mib *g_olt_mib;
static const struct omci_msg *g_olt_frame;
static bool g_out;
static const struct omci_msg *g_take_msg;
static u16 g_take_cls, g_take_inst;

/* what this OLT request was and how each step answered it — filled along the paths below
 * (the result before and after the answer rule, the store), recorded by msg_handle once the answer is built. Observes only. */
static struct omcid_asked_obs g_ob;
static bool g_ob_on;

static bool g_carry0;   /* this request is carried out under the word 0 (msg_handle saves it around a nested frame) */
static bool unknown0_carries(struct mib *mib, const struct omci_msg *m)
{
	struct me *me;
	if (m->action != OMCI_ACT_SET && m->action != OMCI_ACT_SET_TABLE && m->action != OMCI_ACT_DELETE)
		return false;
	if (!omcid_module_keeps(m->class_id))
		return false;
	me = mib_me_find(mib, m->class_id, m->instance);
	return me && !omcid_overlay_is_local(m->class_id, m->instance) &&
	       !omcid_persona_companion_hidden(mib, me);
}

static int finish(struct omci_rsp *rsp, u8 *out, u32 cap, u32 *out_len)
{
	int rc;
	if (g_carry0 && g_olt_msg) {
		bool took = rsp->clen && rsp->content[0] == OMCI_MR_OK;
		g_carry0 = false;
		omci_rsp_start(rsp, g_olt_frame ? g_olt_frame : g_olt_msg);
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
		if (!took) {
			mib_data_sync_bump(g_olt_mib);   /* (the class did not count it: the OLT's MIB copy holds it all the same) */
			g_ob.fixed = true;               /* (the ledger: the stock ONT's own answer, not carried out — as_oem) */
		}
		g_failed = false;
		g_ob.result = omcid_asked_result(g_ob.action, rsp);
	}
	if (g_out && g_olt_msg)
		omcid_present_out(g_olt_mib, g_olt_msg, rsp);
	if (g_olt_msg)
		omcid_present_over_out(g_olt_mib, g_olt_msg, rsp);
	if (g_olt_msg)
		omcid_present_marker_out(g_olt_mib, g_olt_frame ? g_olt_frame : g_olt_msg, rsp);
	if (g_olt_msg)
		omcid_persona_ext_shape(g_olt_msg, rsp);
	if (g_take_msg) {
		struct omcid_present_ent *pe = omcid_present_find(g_take_cls, g_take_inst);
		if (pe && pe->kind == OMCID_PRESENT_SHOWN && rsp->clen && rsp->content[0] == OMCI_MR_OK)
			omcid_present_take(g_olt_mib, pe, g_take_msg);
		g_take_msg = NULL;
	}
	g_olt_msg = NULL;
	g_olt_frame = NULL;
	g_out = false;
	rc = omci_rsp_finalize(rsp, out, cap, out_len);
	return rc != 0 ? rc : (int)*out_len;
}

/* Build a result-only response (the error/ack case: result byte, the rest zero-padded by the codec). */
static int result_only(struct omci_rsp *rsp, u8 result, u8 *out, u32 cap, u32 *out_len)
{
	omci_rsp_put_u8(rsp, result);
	g_ob.own = omcid_asked_result(g_ob.action, rsp);
	if (g_olt_msg && !g_carry0 && omcid_persona_answer(g_olt_mib, g_olt_msg, rsp)) {   /* (M22: the word answers, nothing kept) */
		g_failed = false;
		g_ob.rewritten = true;
		g_ob.kept = omcid_accept_took();
	}
	g_ob.result = omcid_asked_result(g_ob.action, rsp);
	return finish(rsp, out, cap, out_len);
}

static bool action_absent(const struct omci_msg *m, const struct me *me, const struct me *transient, bool unheld)
{
	const struct omcid_lib_class *lc;
	bool found;
	if (m->action != OMCI_ACT_CREATE && m->action != OMCI_ACT_SET)
		return false;
	if (omcid_persona_slot(OMCID_POL_ABSENT_ACTION) != OMCID_AA_2)
		return false;
	lc = omcid_persona_class_fact(m->class_id);
	if (!lc || !lc->act_word || (lc->actions & (1u << (m->action - 1u))))
		return false;
	found = m->action == OMCI_ACT_SET && ((me && (me == transient || !omcid_overlay_is_local(m->class_id, m->instance))) ||
					      unheld);
	return m->action == OMCI_ACT_CREATE || found || omcid_accept_kind(m->class_id, m->instance, NULL) != 0;
}

static int handle(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 req_len, u8 *rsp, u32 rsp_cap)
{
	struct omci_msg m;
	struct omci_rsp r;
	struct me *me, transient;
	struct omcid_present_ent *pe;
	struct omci_msg em;
	u8 ebuf[OMCI_EXT_CONTENT_MAX];
	int pv = OMCID_PIN_PASS;
	struct omcid_present_bnd *bpe = NULL;
	u8 eres = OMCI_MR_OK;
	const struct me_class *cls;
	me_action_fn handler;
	u32 out_len = 0;
	u8 uword = 0;

	bool olt, made = false;   /* made: the dispatcher made the instance for this Create */
	bool unheld = false;      /* an instance a row in force states, the module not holding it (the model's rule) */
	g_failed = true;
	g_olt_msg = NULL;
	g_olt_frame = NULL;
	g_out = false;
	if (!mib || !req || !rsp)
		return -EINVAL;
	olt = mib->origin == OMCID_ORIGIN_OLT;

	if (omci_parse(req, req_len, &m) != 0)
		return 0;
	/* a response (AK set), a DB-set frame, or an action outside the request set -> drop with no reply */
	if (m.ak || m.db || m.action < OMCI_ACTION_MIN || m.action > OMCI_ACTION_MAX)
		return 0;
	omcid_notify_rx(&m);
	if (olt) {
		memset(&g_ob, 0, sizeof g_ob);
		g_ob.cls = m.class_id;
		g_ob.inst = m.instance;
		g_ob.tci = m.tci;
		g_ob.action = m.action;
		g_ob.content = m.content;
		g_ob.content_len = m.content_len;
		g_ob.own = g_ob.result = 0xff;   /* (no answer until one is built: an AR=0 download section stays so) */
		g_ob_on = true;
	}

	omci_rsp_start(&r, &m);
	g_olt_msg = olt ? &m : NULL;   /* the persona's answer rule: OLT frames only */
	g_olt_frame = g_olt_msg;
	omcid_resource_begin();        /* what this frame's handling could not fit (omcid_persona.h) */
	(void)omcid_persona_value_take();   /* no OEM value refusal of an earlier frame carries over */
	g_olt_mib = mib;

	if (olt) {
		u8 ar = 0;
		const struct omng_prow *row = NULL;
		/* (the content's first two bytes whatever the action: a row names a mask only for an action whose request carries
		 * one — omng_prow_action_masked, the loader's and the row grammar's rule — so a Create's never meets a mask) */
		u16 rmask = m.content_len >= 2 ? get_be16(m.content) : 0;
		if (omcid_persona_fixed(m.class_id, m.action, m.instance, rmask, &ar, &row)) {
			omci_rsp_put_u8(&r, ar);
			g_failed = ar != OMCI_MR_OK;
			if (ar == OMCI_MR_OK && (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_DELETE ||
						 m.action == OMCI_ACT_SET || m.action == OMCI_ACT_SET_TABLE))
				mib_data_sync_bump(mib);
			g_ob.fixed = true;
			g_ob.owner = row;
			g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
			return finish(&r, rsp, rsp_cap, &out_len);
		}
	}

	if (olt && omcid_persona_unknown(m.class_id, m.action, &uword)) {
		if (uword != OMCID_UC_0)
			return result_only(&r, (u8)OMCI_MR_UNKNOWN_ME, rsp, rsp_cap, &out_len);
		/* THE WORD DECIDES THE ANSWER, NEVER THE MODULE'S OWN WORK — under 0 a write to an instance the module
		 * holds of a class it keeps goes on to its class (carried out as with no model); finish() answers it the word's 0 */
		g_carry0 = unknown0_carries(mib, &m);
		if (!g_carry0) {
			omci_rsp_put_u8(&r, (u8)OMCI_MR_OK);
			g_failed = false;
			if (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_DELETE || m.action == OMCI_ACT_SET ||
			    m.action == OMCI_ACT_SET_TABLE)
				mib_data_sync_bump(mib);
			g_ob.fixed = true;
			g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
			return finish(&r, rsp, rsp_cap, &out_len);
		}
	}
	/* a class registered FOR THE MIB ALONE — a row of the model's in force names it and no table of the mode
	 * in force holds it (omcid_persona_mib_alone) — is stored and uploaded, and every OLT request naming it is answered as for a
	 * class the stock ONT does not know: omcid's answer to a class it lacks, the answer rule over it (outside the stock ONT's
	 * class set: nothing faked or stored) */
	if (olt && omcid_persona_mib_alone(m.class_id))
		return result_only(&r, (u8)OMCI_MR_UNKNOWN_ME, rsp, rsp_cap, &out_len);

	/* the class's own message-level answer, before the instance (struct me_class.front: the stock ONT's parser's checks;
	 * ME 441's are Nokia's) — the OEM's answer as it is, no answer rule over it */
	if (olt) {
		const struct me_class *fc = mib_class_lookup(mib, m.class_id);
		if (fc && fc->front && fc->front(&m, &r)) {
			g_failed = r.clen && r.content[0] != OMCI_MR_OK;
			g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
			return finish(&r, rsp, rsp_cap, &out_len);
		}
	}

	em = m;
	if (olt) {
		u8 fu = omcid_present_first_use(ctx, mib, &m);
		if (fu != OMCI_MR_OK)
			return result_only(&r, fu, rsp, rsp_cap, &out_len);
		pv = omcid_present_in_id(mib, m.class_id, m.instance, &em.instance);
	}
	me  = pv == OMCID_PIN_INTERNAL ? NULL : mib_me_find(mib, em.class_id, em.instance);
	cls = mib_class_lookup(mib, m.class_id);
	if (olt && omcid_persona_variants(m.class_id)) {
		const struct me_class *v = omcid_persona_class(m.class_id);
		if (v && v != cls && mib_class_repoint(mib, m.class_id, v))
			cls = v;
		if (me && v && me->cls != v)
			me = NULL;
	}
	if (olt && me && m.action != OMCI_ACT_CREATE && omcid_persona_companion_hidden(mib, me))
		me = NULL;
	if (!me && m.action != OMCI_ACT_CREATE && omcid_selfdesc_transient(cls, em.class_id, em.instance, &transient))
		me = &transient;

	pe = olt && !me ? omcid_present_find(m.class_id, m.instance) : NULL;
	if (pe && pe->kind == OMCID_PRESENT_SHOWN && m.action == OMCI_ACT_SET && !action_absent(&m, NULL, &transient, true)) {
		g_take_msg = &m;
		g_take_cls = m.class_id;
		g_take_inst = m.instance;
	} else if (pe && pe->kind == OMCID_PRESENT_SHOWN && m.action == OMCI_ACT_GET &&
		 !omcid_present_tbl(pe, m.content_len >= 2 ? (u16)get_be16(m.content) : 0)) {
		omcid_svc_olt_frame(m.class_id, m.action);
		omcid_present_get(ctx, mib, pe, &m, &r);
		g_failed = r.clen && r.content[0] != OMCI_MR_OK;
		g_ob.own = omcid_asked_result(m.action, &r);
		g_ob.oem_value = omcid_persona_value_take();
		if (!g_ob.oem_value && omcid_persona_answer(mib, &m, &r)) {
			g_failed = false;
			g_ob.rewritten = true;
			g_ob.kept = omcid_accept_took();
		}
		g_ob.result = omcid_asked_result(m.action, &r);
		return finish(&r, rsp, rsp_cap, &out_len);
	}
	if (olt) {
		const struct me_class *k = m.action == OMCI_ACT_CREATE ? cls : (me ? me->cls : cls);
		if (pv != OMCID_PIN_INTERNAL && omcid_present_in_content(mib, k, me, &em, m.instance, ebuf, sizeof ebuf))
			em.content = ebuf;
		g_olt_msg = &em;
		g_out = omcid_present_active();
		bpe = pv == OMCID_PIN_MAPPED ? omcid_present_bound_of(em.class_id, em.instance) : NULL;
	}
	unheld = olt && !me && cls && omcid_persona_replaces_policy() &&
		 omcid_persona_row_unheld(mib, em.class_id, em.instance);
	if (olt && action_absent(&em, me, &transient, unheld)) {
		omci_rsp_put_u8(&r, (u8)OMCI_MR_NOT_SUPPORTED);
		g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
		return finish(&r, rsp, rsp_cap, &out_len);
	}

	if (unheld) {
		u8 ua = omcid_accept_unheld_answer(cls, m.action);
		if (ua != 0xff)
			return result_only(&r, ua, rsp, rsp_cap, &out_len);
	}
	/* THE DEFAULT POLICY — a request on what the module STORED for the OLT (an entity it created and the
	 * module could not, an instance it configured that the module lacks) is answered from the store (omcid_accept.c); a probe
	 * of a configured-only one falls through to omcid's own answer. No persona selected only; OLT frames only. */
	if (olt && !me && omcid_accept_serve(ctx, mib, &em, &r)) {
		omcid_svc_olt_frame(m.class_id, m.action);   /* a write kept there is the OLT's plan too (R5 reads it) */
		g_failed = r.clen && r.content[0] != OMCI_MR_OK;
		g_ob.served = true;
		g_ob.own = g_ob.result = omcid_asked_result(m.action, &r);
		return finish(&r, rsp, rsp_cap, &out_len);
	}
	if (!cls)
		return result_only(&r, OMCI_MR_UNKNOWN_ME, rsp, rsp_cap, &out_len);
	if (olt) {
		omcid_svc_olt_frame(m.class_id, m.action);
		/* an ME 171 of the OLT's naming a LAN whose ext-VLAN slot a LOCAL one of ours holds takes it back first */
		if (m.class_id == 171 && (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_SET))
			omcid_place_olt_ev(ctx, mib, em.action, em.instance, em.content, em.content_len);
		if (m.class_id == 78 && m.action == OMCI_ACT_CREATE)
			omcid_place_olt_78(ctx, mib, em.instance, em.content, em.content_len);
		/* TV281: an ME 47 of the OLT's making a TP-6 port of an ME 281 takes it back from the LOCAL one a service profile
		 * pointer gave that TP — before its update programs the GEM port */
		if (m.class_id == 47 && (m.action == OMCI_ACT_CREATE || m.action == OMCI_ACT_SET))
			omcid_place_olt_bp(ctx, mib, em.action, em.instance, em.content, em.content_len);
		if (me != &transient && omcid_overlay_is_local(em.class_id, em.instance)) {
			if (m.action == OMCI_ACT_CREATE && cls->actions[OMCI_ACT_CREATE]) {
				omcid_overlay_yield(ctx, mib, em.class_id, em.instance);
				me = mib_me_find(mib, em.class_id, em.instance);
			} else {
				me = NULL;
			}
		}
	}
	if (me && m.action == OMCI_ACT_CREATE)
		return result_only(&r, OMCI_MR_INSTANCE_EXISTS, rsp, rsp_cap, &out_len);

	if (!me) {
		if (m.action != OMCI_ACT_CREATE)
			return result_only(&r, OMCI_MR_UNKNOWN_ME_INST, rsp, rsp_cap, &out_len);
		/* Create on a supported class: a class with no Create action answers NOT_SUPPORTED; otherwise the
		 * instance is made here (no room: PROC_ERR) and the class's Create handler runs on it below. */
		if (pv == OMCID_PIN_INTERNAL)
			return result_only(&r, OMCI_MR_INSTANCE_EXISTS, rsp, rsp_cap, &out_len);
		if (!cls->actions[OMCI_ACT_CREATE])
			return result_only(&r, OMCI_MR_NOT_SUPPORTED, rsp, rsp_cap, &out_len);
		me = mib_me_create(mib, em.class_id, em.instance, NULL);
		if (!me) {
			omcid_resource_mark(OMCID_RES_MIB);   /* no room for the ME (a resource refusal, never answered done) */
			return result_only(&r, OMCI_MR_PROC_ERR, rsp, rsp_cap, &out_len);
		}
		made = true;
	}

	handler = me->cls ? me->cls->actions[m.action] : NULL;
	if (!handler)
		return result_only(&r, OMCI_MR_NOT_SUPPORTED, rsp, rsp_cap, &out_len);

	mib_lock(mib);
	{
		/* the request's context is the one every hook reached from this handler runs under (mib_me_delete's
		 * shutdown hooks included — a MIB built ctx-less by mib_init still tears down through the driver) */
		struct omci_ctx *prev = mib->ctx;
		enum omci_result hr;
		bool view = olt && (m.action == OMCI_ACT_GET || m.action == OMCI_ACT_GET_NEXT || m.action == OMCI_ACT_GET_CURRENT);
		bool oset = olt && m.action == OMCI_ACT_SET && m.content_len >= 2 &&
			    omcid_overlay_set_begin(me, get_be16(m.content));
		/* a promiscuous persona's Get answers the supported attributes only (omcid_persona_get_mask) */
		struct omci_msg pm;
		u8 pmc[OMCI_EXT_CONTENT_MAX];
		const struct omci_msg *mp = &em;
		if (olt && m.action == OMCI_ACT_GET && em.content_len >= 2 && em.content_len <= sizeof pmc) {
			u16 mk = get_be16(em.content), keep = omcid_persona_get_mask(mib, me, mk);
			if (keep != mk) {
				pm = em;
				memcpy(pmc, em.content, em.content_len);
				set_be16(pmc, keep);
				pm.content = pmc;
				mp = &pm;
				omcid_persona_note_get(&m, mk & (u16)~keep);
			}
		}
		if (ctx)
			mib->ctx = ctx;
		if (view)
			omcid_overlay_view_begin(me);
		if (olt && made)
			(void)omcid_persona_image_lay(me->cls, em.class_id, em.instance, 0, me->data);
		hr = handler(ctx, mib, me, mp, &r);
		if (olt && m.action == OMCI_ACT_CREATE && hr == OMCI_MR_OK &&
		    mib_me_find(mib, em.class_id, em.instance)) {
			omcid_persona_companions_made(ctx, mib, em.class_id, em.instance);
			omcid_present_drop(m.class_id, m.instance);
		}
		if (view)
			omcid_overlay_view_end(me);
		if (oset)
			omcid_overlay_set_end(mib_me_find(mib, em.class_id, em.instance), hr == OMCI_MR_OK);
		/* what the default policy HELD for this ME (a value its class refused): read by an OLT Get, ended
		 * by a Set the class accepts or by its Delete */
		if (olt && me != &transient)
			g_ob.held_read = omcid_accept_after(mib, me, &em, &r);
		if (olt && me != &transient && hr == OMCI_MR_OK && m.action == OMCI_ACT_SET && em.content_len >= 2)
			omcid_alu_olt_set(ctx, mib, me, get_be16(em.content));
		mib->ctx = prev;
		g_failed = hr != OMCI_MR_OK && hr != OMCI_RESULT_NO_REPLY;
		/* a row the OLT wrote may have taken ours' place; a Delete drops the ME's entries */
		if (olt && (m.action == OMCI_ACT_SET || m.action == OMCI_ACT_SET_TABLE || m.action == OMCI_ACT_DELETE))
			omcid_overlay_olt_wrote(mib, em.class_id, em.instance, m.action,
						m.action == OMCI_ACT_SET && m.content_len >= 2 ? get_be16(m.content) : 0,
						rsp_result(&r, hr));
		if (hr == OMCI_RESULT_NO_REPLY) {   /* the handler declines a reply (ME 7, an AR=0 Download Section) */
			mib_unlock(mib);
			return 0;
		}
	}
	mib_unlock(mib);
	eres = r.clen ? r.content[0] : (u8)OMCI_MR_PROC_ERR;

	g_ob.own = omcid_asked_result(m.action, &r);
	/* the stock ONT refuses the value (omcid_set_perm: a persona `refuse` rule) — its answer stands, no answer rule
	 * rewrites it (the default policy would store a refused value and answer it done) */
	g_ob.oem_value = g_olt_msg && omcid_persona_value_take();
	if (g_olt_msg && !g_ob.oem_value && !g_carry0 && omcid_persona_answer(mib, &em, &r)) {   /* (M22: the word answers) */
		g_failed = false;
		g_ob.rewritten = true;
		g_ob.kept = omcid_accept_took();
	}
	if (g_out)
		omcid_present_set_taken(mib, bpe, &m, eres, &r);
	if (g_olt_msg)
		omcid_present_over_taken(&m, &r);
	g_ob.result = omcid_asked_result(m.action, &r);
	return finish(&r, rsp, rsp_cap, &out_len);
}

int msg_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 req_len, u8 *rsp, u32 rsp_cap)
{
	struct omcid_asked_obs prev = g_ob;   /* (a frame handled inside another's handling keeps the outer one's record) */
	bool prev_on = g_ob_on, prev_carry = g_carry0;
	const struct omci_msg *prev_take = g_take_msg;
	u16 prev_tc = g_take_cls, prev_ti = g_take_inst;
	int rc;
	g_ob_on = false;
	g_carry0 = false;
	g_take_msg = NULL;
	rc = handle(ctx, mib, req, req_len, rsp, rsp_cap);
	g_carry0 = prev_carry;
	g_take_msg = prev_take;
	g_take_cls = prev_tc;
	g_take_inst = prev_ti;
	if (g_ob_on) {
		g_ob.cause = omcid_resource_cause();
		omcid_asked_note(&g_ob);
	}
	g_ob = prev;
	g_ob_on = prev_on;
	return rc;
}
