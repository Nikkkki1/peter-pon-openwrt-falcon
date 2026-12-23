/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_overlay.h"
#include "omcid.h"
#include "omcid_cli.h"
#include "omcid_ubusapi.h"   /* omcid_mib_origin */
#include <string.h>

struct ov_in {
	struct omcid_ov w;
	u8   shadow[OMCID_OV_VAL];   /* ATTR on an OLT ME: the OLT's value */
	bool has_shadow;
	bool applied;                /* false: the OLT wrote over it after it was applied */
	bool going;                  /* this apply undoes it (the compile no longer names it) */
	bool redo;                   /* write it again if it is still wanted: a refused Set of the OLT's may have driven part of its own */
};

static struct ov_in g_in[OMCID_OV_MAX];
static u32 g_n;
static const struct mib *g_mib;   /* the MIB the entries belong to, at generation g_gen: a rebuilt MIB voids them */
static u32 g_gen;
static u8  g_rows_mode;
static bool g_view;
static u8  g_view_save[OMCID_ME_DATA_MAX];
static u8  g_set_save[OMCID_ME_DATA_MAX], g_set_image[OMCID_ME_DATA_MAX];   /* the ME of an OLT Set: as it was, as the Set began */

/* the entries are void once their MIB was rebuilt (every LOCAL instance, every overridden ME went with it) */
static void ov_sync(void)
{
	if (g_mib && g_mib->gen != g_gen) {
		g_n = 0;
		g_mib = NULL;
	}
}

void omcid_overlay_clear(void)
{
	g_n = 0;
	g_mib = NULL;
	g_rows_mode = OMCID_OV_ROWS_OLT;
	g_view = false;
}

u32 omcid_overlay_count(void)
{
	ov_sync();
	return g_n;
}

const struct omcid_ov *omcid_overlay_at(u32 i)
{
	ov_sync();
	return i < g_n ? &g_in[i].w : NULL;
}

static bool same_key(const struct omcid_ov *a, const struct omcid_ov *b)
{
	if (a->op != b->op || a->cls != b->cls || a->inst != b->inst)
		return false;
	if (a->op == OMCID_OV_ATTR)
		return a->attr == b->attr;
	if (a->op == OMCID_OV_ROW)
		return memcmp(a->val, b->val, 8) == 0;   /* a row is named by its filter (the 8 filter bytes) */
	return true;
}

static struct ov_in *in_find(const struct omcid_ov *w)
{
	for (u32 i = 0; i < g_n; i++)
		if (same_key(&g_in[i].w, w))
			return &g_in[i];
	return NULL;
}

static void in_drop(u32 i)
{
	for (u32 k = i; k + 1u < g_n; k++)
		g_in[k] = g_in[k + 1u];
	g_n--;
}

/* the class whose instance an id names: a bridge port's id names its ME 84 (G.988 9.3.11: implicitly linked by the ME id)
 * and the children its create makes (omcid_misc_bp_children_create: 48 / 49 / 50 / 79) */
static u16 ov_family(u16 cls)
{
	return cls == 48 || cls == 49 || cls == 50 || cls == 79 || cls == 84 ? 47 : cls;
}

bool omcid_overlay_is_local(u16 cls, u16 inst)
{
	ov_sync();
	cls = ov_family(cls);
	for (u32 i = 0; i < g_n; i++)
		if (g_in[i].w.op == OMCID_OV_LOCAL && ov_family(g_in[i].w.cls) == cls && g_in[i].w.inst == inst)
			return true;
	return false;
}

/* the attribute's place in an ME's image */
static const struct me_attr *attr_of(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; cls && i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

bool omcid_overlay_olt_value(u16 cls, u16 inst, u8 attr, u8 *out, u32 size)
{
	ov_sync();
	for (u32 i = 0; i < g_n; i++) {
		const struct ov_in *e = &g_in[i];
		if (e->w.op == OMCID_OV_ATTR && e->w.cls == cls && e->w.inst == inst && e->w.attr == attr && e->has_shadow &&
		    e->applied) {
			memcpy(out, e->shadow, size < e->w.len ? size : e->w.len);
			return true;
		}
	}
	return false;
}

void omcid_overlay_olt_image(const struct me *me, u8 *data)
{
	ov_sync();
	for (u32 i = 0; i < g_n; i++) {
		const struct ov_in *e = &g_in[i];
		const struct me_attr *at;
		if (e->w.op != OMCID_OV_ATTR || e->w.cls != me->class_id || e->w.inst != me->instance || !e->has_shadow ||
		    !e->applied)
			continue;
		at = attr_of(me->cls, e->w.attr);
		if (at && at->size == e->w.len && at->offset + at->size <= OMCID_ME_DATA_MAX)
			memcpy(data + at->offset, e->shadow, at->size);
	}
}

void omcid_overlay_view_begin(struct me *me)
{
	bool any = false;
	ov_sync();
	if (g_view || !me)
		return;
	for (u32 i = 0; i < g_n && !any; i++)
		any = g_in[i].w.op != OMCID_OV_LOCAL && g_in[i].w.cls == me->class_id && g_in[i].w.inst == me->instance;
	if (!any)
		return;   /* nothing of ours on this ME: the handler reads it as it is */
	memcpy(g_view_save, me->data, OMCID_ME_DATA_MAX);
	omcid_overlay_olt_image(me, me->data);
	g_view = true;
}

void omcid_overlay_view_end(struct me *me)
{
	if (!g_view)
		return;
	if (me)
		memcpy(me->data, g_view_save, OMCID_ME_DATA_MAX);
	g_view = false;
}

bool omcid_overlay_view_on(void) { return g_view; }

u8 omcid_overlay_rows_mode(void) { return g_rows_mode; }

bool omcid_overlay_set_begin(struct me *me, u16 mask)
{
	bool named = false, held = false;
	ov_sync();
	if (g_view || !me)
		return false;
	for (u32 i = 0; i < g_n; i++) {
		const struct ov_in *e = &g_in[i];
		if (e->w.op != OMCID_OV_ATTR || e->w.cls != me->class_id || e->w.inst != me->instance || !e->has_shadow)
			continue;
		named = named || (mask & (u16)(0x8000u >> (e->w.attr - 1u)));
		held = held || e->applied;   /* me->data differs from the OLT's image somewhere */
	}
	if (!named || !held)
		return false;
	memcpy(g_set_save, me->data, sizeof g_set_save);
	omcid_overlay_olt_image(me, me->data);
	memcpy(g_set_image, me->data, sizeof g_set_image);
	return true;
}

void omcid_overlay_set_end(struct me *me, bool ok)
{
	/* the Set moved nothing — refused, or the values the OLT had set already (its handler then drives nothing): the overrides are
	 * still what the driver holds. Left as the OLT's image, the next compile took the overrides for gone and never undid them */
	if (me && !memcmp(me->data, g_set_image, sizeof g_set_image)) {
		memcpy(me->data, g_set_save, sizeof g_set_save);
		for (u32 i = 0; i < g_n && !ok; i++)
			g_in[i].redo |= g_in[i].w.op == OMCID_OV_ATTR && g_in[i].w.cls == me->class_id && g_in[i].w.inst == me->instance;
		return;
	}
	for (u32 i = 0; me && i < g_n; i++) {
		struct ov_in *e = &g_in[i];
		const struct me_attr *at;
		if (e->w.op != OMCID_OV_ATTR || e->w.cls != me->class_id || e->w.inst != me->instance || !e->has_shadow)
			continue;
		at = attr_of(me->cls, e->w.attr);
		if (at && at->size == e->w.len)
			memcpy(e->shadow, me->data + at->offset, at->size);   /* what the OLT reads back */
		e->applied = false;
	}
}

void omcid_overlay_olt_wrote(struct mib *mib, u16 cls, u16 inst, u8 action, u16 mask, u8 result)
{
	(void)mib;
	ov_sync();
	if (!g_n || result != OMCI_MR_OK)
		return;
	if (action == OMCI_ACT_DELETE) {
		for (u32 i = g_n; i-- > 0;)
			if (g_in[i].w.cls == cls && g_in[i].w.inst == inst && g_in[i].w.op != OMCID_OV_LOCAL)
				in_drop(i);
		return;
	}
	if (action != OMCI_ACT_SET && action != OMCI_ACT_SET_TABLE)
		return;
	for (u32 i = 0; i < g_n; i++) {
		struct ov_in *e = &g_in[i];
		if (e->w.op == OMCID_OV_ROW && e->w.cls == cls && e->w.inst == inst &&
		    (action == OMCI_ACT_SET_TABLE || (mask & 0x0400u)))
			e->applied = false;   /* a row of the OLT's may have taken ours' place (same filter): the VLAN group says */
	}
}

void omcid_overlay_yield(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst)
{
	u16 fam = ov_family(cls);
	u8 prev;
	ov_sync();
	if (!omcid_overlay_is_local(cls, inst))
		return;
	prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
	for (u32 i = g_n; i-- > 0;)
		if (g_in[i].w.op == OMCID_OV_LOCAL && g_in[i].w.inst == inst && ov_family(g_in[i].w.cls) == fam &&
		    mib_me_find(mib, g_in[i].w.cls, inst))
			(void)omcid_core_delete(ctx, mib, g_in[i].w.cls, inst);
	omcid_mib_origin(mib, prev);
	for (u32 i = g_n; i-- > 0;)
		if (g_in[i].w.inst == inst && ov_family(g_in[i].w.cls) == fam)
			in_drop(i);
}

/* ---- the realisation ---- */
/* an entry in force that a compile names again: as this compile describes it (its rule and note may be another's now) */
static void in_said(struct ov_in *m, const struct omcid_ov *w)
{
	m->w.rule = w->rule;
	memcpy(m->w.note, w->note, sizeof m->w.note);
}

static int write_attrs(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, const struct omcid_ov *const *e, u32 n,
		       const u8 *const *vals)
{
	struct omcid_attr_val av[16];
	for (u32 k = 0; k < n && k < 16u; k++) {
		av[k].attr = e[k]->attr;
		av[k].val = vals[k];
		av[k].nval = e[k]->len;
	}
	return omcid_core_attrs_set(ctx, mib, cls, inst, av, n < 16u ? n : 16u, false, NULL, NULL);
}

static int write_row(struct omci_ctx *ctx, struct mib *mib, u16 inst, const u8 *row, u8 mode)
{
	int rc;
	g_rows_mode = mode;
	rc = omcid_core_attr_set(ctx, mib, 171, inst, 6, row, 16, false, NULL, NULL);
	g_rows_mode = OMCID_OV_ROWS_OLT;
	return rc;
}

/* the delete row for a filter (G.988 9.3.13: treatment "remove 3" with every treatment field at its maximum; the VLAN
 * group's ev_is_delete) */
static void delete_row(const u8 *key, u8 *row)
{
	static const u8 del[8] = { 0xc0, 0x0f, 0xff, 0xff, 0x00, 0x0f, 0xff, 0xff };
	memcpy(row, key, 8);
	memcpy(row + 8, del, 8);
}

/* the attributes of e's ME that go in this apply, back in ONE write, as they came: an association's type and pointer mean
 * something together only — put back one by one, the type of one and the pointer of the other could name no ME, the write was
 * refused and the entry stayed in force until the next compile. Refused as a whole: false (undo then tries e alone) */
static bool undo_together(struct omci_ctx *ctx, struct mib *mib, const struct ov_in *e)
{
	const struct omcid_ov *w[16];
	const u8 *v[16];
	struct ov_in *in[16];
	u32 n = 0;
	for (u32 i = 0; i < g_n && n < 16u; i++)
		if (g_in[i].w.op == OMCID_OV_ATTR && g_in[i].w.cls == e->w.cls && g_in[i].w.inst == e->w.inst && g_in[i].going &&
		    g_in[i].has_shadow && g_in[i].applied) {
			in[n] = &g_in[i];
			w[n] = &g_in[i].w;
			v[n++] = g_in[i].shadow;
		}
	if (n < 2 || write_attrs(ctx, mib, e->w.cls, e->w.inst, w, n, v) != 0)
		return false;
	for (u32 i = 0; i < n; i++)
		in[i]->applied = false;   /* the OLT's value is back: nothing left to undo when its turn comes */
	return true;
}

/* undo one entry in force (it is dropped by the caller): the OLT's value / row back; a LOCAL deleted */
static int undo(struct omci_ctx *ctx, struct mib *mib, const struct ov_in *e)
{
	struct omcid_ev_rowinfo ri;
	u8 row[16];
	if (e->w.op == OMCID_OV_LOCAL)
		return mib_me_find(mib, e->w.cls, e->w.inst) ? omcid_core_delete(ctx, mib, e->w.cls, e->w.inst) : 0;
	if (omcid_overlay_is_local(e->w.cls, e->w.inst) || !mib_me_find(mib, e->w.cls, e->w.inst))
		return 0;   /* goes with its LOCAL instance, or the OLT deleted the ME */
	if (e->w.op == OMCID_OV_ATTR) {
		const struct omcid_ov *one = &e->w;
		const u8 *v = e->shadow;
		if (undo_together(ctx, mib, e))
			return 0;
		return e->has_shadow && e->applied ? write_attrs(ctx, mib, e->w.cls, e->w.inst, &one, 1, &v) : 0;
	}
	if (!omcid_ev_row_find(e->w.inst, e->w.val, &ri) || !ri.ours)
		return 0;   /* the OLT's row is in that place now: nothing of ours to take back */
	if (ri.has_olt)
		return write_row(ctx, mib, e->w.inst, ri.olt, OMCID_OV_ROWS_RESTORE);
	delete_row(e->w.val, row);
	return write_row(ctx, mib, e->w.inst, row, OMCID_OV_ROWS_OLT);
}

static bool in_settle(struct mib *mib, struct ov_in *e, bool was)
{
	struct omcid_ev_rowinfo ri;
	const struct me_attr *at;
	struct me *me;
	if (e->w.op == OMCID_OV_LOCAL)
		return mib_me_find(mib, e->w.cls, e->w.inst) != NULL;
	if (e->w.op == OMCID_OV_ROW) {
		if (!omcid_ev_row_find(e->w.inst, e->w.val, &ri) || !ri.ours)
			return false;
		memcpy(e->w.val, ri.data, 16);
		e->applied = true;
		return true;
	}
	me = mib_me_find(mib, e->w.cls, e->w.inst);
	at = me ? attr_of(me->cls, e->w.attr) : NULL;
	if (!at || at->size != e->w.len || at->offset + at->size > OMCID_ME_DATA_MAX)
		return false;
	if (e->has_shadow ? !memcmp(me->data + at->offset, e->shadow, at->size) : !was)
		return false;
	memcpy(e->w.val, me->data + at->offset, at->size);
	e->applied = true;
	return true;
}

void omcid_overlay_give_back(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst)
{
	u8 prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
	ov_sync();
	for (u32 i = 0; i < g_n; i++)
		g_in[i].going = g_in[i].w.op == OMCID_OV_ATTR && g_in[i].w.cls == cls && g_in[i].w.inst == inst;
	for (u32 i = g_n; i-- > 0;)
		if (g_in[i].going && (undo(ctx, mib, &g_in[i]) == 0 || !in_settle(mib, &g_in[i], g_in[i].applied)))
			in_drop(i);
	omcid_mib_origin(mib, prev);
}

/* the first write the last apply could not make (the Service Map's conflicts name it) */
static struct omcid_ov_refusal g_ref;
static int refuse(const struct omcid_ov *w, int rc)
{
	if (!g_ref.any) {
		g_ref.any = true;
		g_ref.op = w->op;
		g_ref.cls = w->cls;
		g_ref.inst = w->inst;
		g_ref.attr = w->attr;
		g_ref.rule = w->rule;
		g_ref.rc = rc;
	}
	return -1;
}

bool omcid_overlay_refusal(struct omcid_ov_refusal *r)
{
	if (r)
		*r = g_ref;
	return g_ref.any;
}

int omcid_overlay_apply(struct omci_ctx *ctx, struct mib *mib, const struct omcid_ov_set *want)
{
	static const struct omcid_ov *grp[16];
	static const u8 *gval[16];
	static bool gwas[16];
	static u8 img[OMCID_ME_DATA_MAX];
	u32 writes = 0;
	int bad = 0, rc;
	u8 prev;
	ov_sync();
	if (g_mib && g_mib != mib)
		g_n = 0;
	g_mib = mib;
	g_gen = mib->gen;
	prev = omcid_mib_origin(mib, OMCID_ORIGIN_POLICY);
	memset(&g_ref, 0, sizeof g_ref);
	/* 1. what the compile no longer names: rows, then attributes, then the LOCAL instances (newest first) */
	for (u32 i = 0; i < g_n; i++) {
		g_in[i].going = true;
		for (u32 k = 0; k < want->n && g_in[i].going; k++)
			g_in[i].going = !same_key(&g_in[i].w, &want->e[k]);
	}
	for (u8 op = OMCID_OV_ROW; ; op = op == OMCID_OV_ROW ? OMCID_OV_ATTR : OMCID_OV_LOCAL) {
		for (u32 i = g_n; i-- > 0;) {
			if (g_in[i].w.op != op || !g_in[i].going)
				continue;
			rc = undo(ctx, mib, &g_in[i]);
			writes++;
			if (rc != 0) {
				bad = refuse(&g_in[i].w, rc);
				if (in_settle(mib, &g_in[i], g_in[i].applied))
					continue;   /* still ours: in force until a later undo is not refused */
			}
			in_drop(i);
		}
		if (op == OMCID_OV_LOCAL)
			break;
	}
	/* 2. what it names, in its order (consecutive attributes of one ME are ONE write) */
	for (u32 k = 0; k < want->n; k++) {
		const struct omcid_ov *w = &want->e[k];
		struct ov_in *m = in_find(w);
		if (w->op == OMCID_OV_LOCAL) {
			if (m && mib_me_find(mib, w->cls, w->inst)) {
				in_said(m, w);
				continue;
			}
			if (mib_me_find(mib, w->cls, w->inst)) {
				bad = refuse(w, 1);   /* the id is the OLT's now: not ours to take (the next compile picks another) */
				continue;
			}
			if (!m && g_n >= OMCID_OV_MAX) {
				bad = refuse(w, -14);   /* made untracked, it would be the OLT's to read */
				continue;
			}
			writes++;
			memset(img, 0, sizeof img);
			memcpy(img, w->img, sizeof w->img);
			rc = omcid_core_create(ctx, mib, w->cls, w->inst, OMCID_MECREATE_ACTIVE | OMCID_MECREATE_HIDDEN, img);
			if (rc != 0 || !mib_me_find(mib, w->cls, w->inst)) {
				bad = refuse(w, rc ? rc : -11);
				if (m && !in_settle(mib, m, true))
					in_drop((u32)(m - g_in));
				continue;
			}
			if (!m) {   /* in force at once: its attributes and children see it local */
				memset(&g_in[g_n], 0, sizeof g_in[g_n]);
				g_in[g_n].w = *w;
				g_in[g_n].applied = true;
				g_n++;
			}
			continue;
		}
		if (w->op == OMCID_OV_ATTR) {
			struct me *me = mib_me_find(mib, w->cls, w->inst);
			u32 n = 0;
			u32 j = k;
			if (!me) {
				bad = refuse(w, -11);
				continue;
			}
			/* the run of attributes of this ME, each needing a write */
			for (; j < want->n && want->e[j].op == OMCID_OV_ATTR && want->e[j].cls == w->cls &&
			     want->e[j].inst == w->inst && n < 16u; j++) {
				struct ov_in *mm = in_find(&want->e[j]);
				if (mm && mm->applied && !mm->redo && mm->w.len == want->e[j].len &&
				    !memcmp(mm->w.val, want->e[j].val, want->e[j].len)) {
					in_said(mm, &want->e[j]);
					continue;
				}
				grp[n] = &want->e[j];
				gval[n] = want->e[j].val;
				n++;
			}
			k = j - 1u;
			if (!n)
				continue;
			/* the shadows first: the OLT's values, as me->data holds them before this write. An attribute the store
			 * cannot hold (full, or not the class's) leaves the write: written untracked, the OLT would read it */
			{
				u32 kept = 0;
				for (u32 g = 0; g < n; g++) {
					struct ov_in *mm = in_find(grp[g]);
					const struct me_attr *at = attr_of(me->cls, grp[g]->attr);
					bool was = mm && mm->applied;
					if (mm) {
						if (!mm->applied && mm->has_shadow && at)   /* the OLT wrote here since: that is its value now */
							memcpy(mm->shadow, me->data + at->offset, at->size);
						mm->w = *grp[g];
					} else if (g_n >= OMCID_OV_MAX || !at || at->size != grp[g]->len) {
						bad = refuse(grp[g], -14);
						continue;
					} else {
						memset(&g_in[g_n], 0, sizeof g_in[g_n]);
						g_in[g_n].w = *grp[g];
						if (!omcid_overlay_is_local(w->cls, w->inst)) {
							memcpy(g_in[g_n].shadow, me->data + at->offset, at->size);
							g_in[g_n].has_shadow = true;
						}
						g_n++;
					}
					grp[kept] = grp[g];
					gval[kept] = gval[g];
					gwas[kept] = was;
					kept++;
				}
				n = kept;
			}
			if (!n)
				continue;
			writes++;
			rc = write_attrs(ctx, mib, w->cls, w->inst, grp, n, gval);
			if (rc != 0) {
				bad = refuse(grp[0], rc);
				for (u32 g = 0; g < n; g++) {   /* refused: in force as the MIB still holds it, or gone */
					struct ov_in *mm = in_find(grp[g]);
					if (mm && !in_settle(mib, mm, gwas[g]))
						in_drop((u32)(mm - g_in));
				}
				continue;
			}
			for (u32 g = 0; g < n; g++) {
				struct ov_in *mm = in_find(grp[g]);
				if (mm) {
					mm->applied = true;
					mm->redo = false;
				}
			}
			continue;
		}
		/* a row */
		if (m && m->applied && !memcmp(m->w.val, w->val, 16)) {
			in_said(m, w);
			continue;
		}
		if (!mib_me_find(mib, 171, w->inst)) {
			bad = refuse(w, -11);
			continue;
		}
		if (!m && g_n >= OMCID_OV_MAX) {
			bad = refuse(w, -14);   /* written untracked, it would never be undone */
			continue;
		}
		writes++;
		if ((rc = write_row(ctx, mib, w->inst, w->val, OMCID_OV_ROWS_OURS)) != 0) {
			bad = refuse(w, rc);
			if (!m) {   /* the VLAN group may keep the row it could not program: read it back */
				memset(&g_in[g_n], 0, sizeof g_in[g_n]);
				g_in[g_n].w = *w;
				m = &g_in[g_n++];
			}
			if (m && !in_settle(mib, m, m->applied))
				in_drop((u32)(m - g_in));
			continue;
		}
		if (m) {
			m->w = *w;
			m->applied = true;
		} else {
			memset(&g_in[g_n], 0, sizeof g_in[g_n]);
			g_in[g_n].w = *w;
			g_in[g_n].applied = true;
			g_n++;
		}
	}
	omcid_mib_origin(mib, prev);
	return bad ? bad : (int)writes;
}
