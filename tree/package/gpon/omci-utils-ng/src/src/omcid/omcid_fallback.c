/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_persona.h"   /* the class entry in force (omcid_persona_layout) */
#include "omcid_equip.h"     /* omcid_omcc_version, the run in force */
#include "base/base.h"

static const struct omcid_model_class *model_first(u16 class_id)
{
	u32 lo = 0, hi = omcid_model_nclasses;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		u16 c = omcid_model_classes[mid].class_id;
		if (c == class_id)
			return &omcid_model_classes[mid];
		if (c < class_id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

/* the OMCC 0xA4 / 0xB4 table's row of class_id — the class's SECOND layout */
static const struct omcid_model_class *model_second(u16 class_id)
{
	for (u32 i = 0; i < omcid_model_a4_n; i++)
		if (omcid_model_a4[i].class_id == class_id)
			return &omcid_model_a4[i];
	return NULL;
}

u8 omcid_class_nlayouts(u16 class_id)
{
	if (model_second(class_id))
		return 2u;
	return omci_me_class_find(class_id) || model_first(class_id) ? 1u : 0u;
}

const struct omcid_model_class *omcid_model_layout(u16 class_id, u8 n)
{
	return n == 1u ? model_first(class_id) : n == 2u ? model_second(class_id) : NULL;
}

const struct me_class *omcid_class_layout(u16 class_id, u8 n)
{
	const struct me_class *c = omci_me_class_find(class_id);
	const struct omcid_model_class *mc;
	if (c)
		return omcid_class_variant_at(c, n);
	mc = omcid_model_layout(class_id, n);
	return mc ? mc->fallback : NULL;
}

u8 omcid_layout_of(u16 class_id, const struct me_class *on)
{
	u8 nl = omcid_class_nlayouts(class_id);
	for (u8 n = 1; on && n <= nl; n++) {
		const struct me_class *k = omcid_class_layout(class_id, n);
		const struct omcid_model_class *mc = omcid_model_layout(class_id, n);
		if (on == k || (mc && on == mc->fallback))
			return n;
		/* a DERIVED class (omcid_library.c one_class: the layout's class with the OEM's attributes appended) — its first
		 * attributes are a byte copy of the layout's */
		if (k && on->attrs && on->nattr > k->nattr && !memcmp(on->attrs, k->attrs, k->nattr * sizeof *k->attrs))
			return n;
	}
	return 0;
}

u8 omcid_layout_stated(u16 class_id)
{
	const struct omcid_lib_class *lc;
	u8 n;
	if (!model_second(class_id))   /* (one layout: nothing to state — the cheap test first: the validator asks it per class) */
		return 0;
	/* the class entry in force laid on one of the module's layouts (a restatement, a derived class, a modelled class's facts —
	 * never a class of its own): the layout its compiled `layout` named, kept as def_on — never the OMCC version in force (a
	 * value an owner can type): the stock ONT's table says which form its ONT has */
	lc = omcid_persona_layout(class_id);
	if (lc && (!lc->cls.attrs || lc->added) && (n = omcid_layout_of(class_id, lc->def_on)) != 0)
		return n;
	/* a model presenting ME 336 in its later layout with no class table stating it (the FGW6's text; lib_dist.py
	 * refuses the behaviour beside a table document that states the class — one carrier) */
	return omcid_layout_behaviour(class_id, omcid_persona_quirk(OMCID_PQ_DYN_PWR_LATER));
}

u8 omcid_layout_behaviour(u16 class_id, bool dyn_pwr_later)
{
	return class_id == 336 && dyn_pwr_later ? 2u : 0u;
}

u8 omcid_layout_under(u16 class_id, u8 stated, u8 omcc)
{
	if (stated)
		return stated;
	return omcid_omcc_is_a4(omcc) && model_second(class_id) ? 2u : 1u;
}

u8 omcid_layout_now(u16 class_id)
{
	return omcid_layout_under(class_id, omcid_layout_stated(class_id), omcid_omcc_version());
}

const struct omcid_model_class *omcid_model_find(u16 class_id)
{
	/* the layout registered now (omcid_layout_now: the model's statement, else the OMCC version's) */
	if (model_second(class_id) && omcid_layout_now(class_id) == 2u)
		return model_second(class_id);
	return model_first(class_id);
}

const struct omcid_model_attr *omcid_model_attr(const struct omcid_model_class *mc, u8 n)
{
	if (!mc)
		return NULL;
	for (u8 i = 0; i < mc->nattr; i++)
		if (mc->attrs[i].n == n)
			return &mc->attrs[i];
	return NULL;
}

const struct me_class *omcid_class_resolve(u16 class_id)
{
	const struct me_class *c = omci_me_class_find(class_id);
	const struct omcid_model_class *mc;
	if (c)
		return omcid_class_variant(c);
	mc = omcid_model_find(class_id);
	return mc ? mc->fallback : NULL;
}

/* Delete (action 6) for a store-only class: drop the instance, answer the result byte (dp_delete_common). */
enum omci_result omcid_fb_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx; (void)req;
	return dp_delete_common(mib, me, rsp);
}
