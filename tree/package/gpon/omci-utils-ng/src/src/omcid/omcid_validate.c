/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_validate.h"
#include "omcid_qos.h"   /* omcid_omcc_mask */
#include "omcid_persona.h"   /* a persona's circuit-pack types */
#include "base/base.h"

const struct omcid_vd_class *omcid_vd_class(u16 class_id)
{
	u32 lo = 0, hi = omcid_vd_nclasses;
	if (omcid_layout_now(class_id) == 2u)
		for (u32 i = 0; i < omcid_vd_a4_n; i++)
			if (omcid_vd_a4[i].class_id == class_id)
				return &omcid_vd_a4[i];
	while (lo < hi) {
		u32 mid = (lo + hi) / 2;
		if (omcid_vd_classes[mid].class_id == class_id)
			return &omcid_vd_classes[mid];
		if (omcid_vd_classes[mid].class_id < class_id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

static u64 be_val(const u8 *p, u8 size)
{
	u64 v = 0;
	for (u8 i = 0; i < size; i++)
		v = (v << 8) | p[i];
	return v;
}

static bool vd_fails(const struct omcid_vd_attr *a, const u8 *p)
{
	u64 v;
	switch (a->fmt) {
	case 3: case 4:                               /* SINT, UINT */
		if (a->size == 1 || a->size == 2 || a->size == 4) {
			u32 x = (u32)be_val(p, a->size);
			if ((u32)(a->min >> 32) != 0 || x < (u32)a->min)
				return true;
			return (u32)(a->max >> 32) == 0 && x > (u32)a->max;
		}
		if (a->size == 8) {
			v = be_val(p, 8);
			return v < a->min || v > a->max;
		}
		return false;
	case 2:                                       /* BF */
		if (a->size == 1 || a->size == 2 || a->size == 4)
			return ((u32)be_val(p, a->size) & ~a->bfmask) != 0;
		return false;
	case 6:                                       /* ENUM */
		if (a->size != 1 && a->size != 2)
			return false;
		if (!a->cp)
			return true;
		v = be_val(p, a->size);
		for (u8 i = 0; i < a->ncp; i++)
			if (a->cp[i] == (u16)v)
				return false;
		return true;
	default:
		return false;
	}
}

enum omci_result omcid_default_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	const struct omcid_vd_class *vc = omcid_vd_class(me->class_id);
	u32 omcc = omcid_omcc_mask(mib ? mib->ctx : NULL);
	u16 exec = 0;
	if (!vc || !data)
		return OMCI_MR_OK;
	for (u8 i = 0; i < vc->nattr; i++) {
		const struct omcid_vd_attr *a = &vc->attrs[i];
		u32 off = a->offset;
		if ((a->prop & 0x100u) || !(a->omcc & omcc))
			continue;                         /* not valid at this OMCC version / not supported */
		if (a->getter && !(a->prop & 2u))
			continue;                         /* a read-only attribute with a get handler */
		if (me->cls) {
			const struct me_attr *ma = NULL;
			for (u8 j = 0; j < me->cls->nattr; j++)
				if (me->cls->attrs[j].number == a->n)
					ma = &me->cls->attrs[j];
			if (!ma || ma->size != a->size)
				continue;
			off = ma->offset;
		}
		if (off + a->size > OMCID_ME_DATA_MAX)
			continue;
		if (vd_fails(a, data + off))
			exec |= (u16)(0x8000u >> (a->n - 1));
	}
	if ((me->class_id == 5 || me->class_id == 6) && omcid_persona_quirk(OMCID_PQ_CP_TYPE_ANY))
		exec &= (u16)~(me->class_id == 5 ? 0xC000u : 0x8000u);
	if (exec_mask)
		*exec_mask |= exec;
	return OMCI_MR_OK;
}

static bool own_skips_default(u16 class_id)
{
	return class_id == 45 || class_id == 47 || class_id == 329;
}

static enum omci_result vd_default_then_own(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	(void)omcid_default_validate(mib, me, data, exec_mask);
	return me->cls && me->cls->validate ? me->cls->validate(mib, me, data, exec_mask) : OMCI_MR_OK;
}

me_validate_fn omcid_class_validate(const struct me_class *cls)
{
	const struct omcid_vd_class *vc;
	if (!cls)
		return NULL;
	vc = omcid_vd_class(cls->class_id);
	if (!vc)
		return cls->validate;
	if (vc->kind == 1)
		return omcid_default_validate;
	if (vc->kind == 2)
		return own_skips_default(cls->class_id) ? cls->validate : vd_default_then_own;
	return cls->validate;
}
