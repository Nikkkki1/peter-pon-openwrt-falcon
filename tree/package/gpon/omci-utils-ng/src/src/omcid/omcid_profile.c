/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_profile.h"
#include "omcid_config.h"
#include "omcid_persona.h"
#include "omcid_present.h"
#include "omcid_library.h"
#include "omcid_asked.h"            /* omcid_asked_action_name: the ONE action vocabulary */
#include "omcid_reload.h"           /* the draft's plan is the reload's own (omcid_rl_plan) */
#include "../common/omng_draft.h"   /* the profile draft */
#include "omcid_equip.h"            /* OMCID_OMCC_DEFAULT */
#include "omcid_rbjson.h"           /* the export as JSON text */
#include "omcid_pm.h"               /* a PM class's source words (the export) */
#include "omcid_olt.h"              /* persona.mode */
#include "../common/profile_fields.h"
#include "../common/omng_ident.h"
#include "../common/omng_line.h"    /* OMNG_LINE_DYING_GASP_NO_PERSONA */
#include "../common/gpon_keys.h"
#include "sha256/sha256.h"
#include "str/str.h"
#include "parse/parse.h"
#include <stdlib.h>   /* malloc: the rows text an export carries */
#include <stddef.h>
#include <string.h>
#include <stdio.h>

/* THE CELL LOOP's rows: PROFILE_FIELDS' value rows, in its order (omcid_profile.h) */
int omcid_prof_row(const char *id)
{
	u32 n = 0;
	for (u32 i = 0; id && i < PROFILE_FIELDS_N; i++)
		if (str_eq(PROFILE_FIELDS[i].kind, "value")) {
			if (str_eq(PROFILE_FIELDS[i].id, id))
				return n < OMCID_PROF_ROWS ? (int)n : -1;
			n++;
		}
	return -1;
}

const struct profile_field *omcid_prof_row_field(u32 i)
{
	u32 n = 0;
	for (u32 k = 0; i < OMCID_PROF_ROWS && k < PROFILE_FIELDS_N; k++)
		if (str_eq(PROFILE_FIELDS[k].kind, "value") && n++ == i)
			return &PROFILE_FIELDS[k];
	return NULL;
}

u8 omcid_prof_from(const struct omcid_profile *p, const char *id)
{
	int r = omcid_prof_row(id);
	return p && r >= 0 ? p->cell[r].from : (u8)OMCID_BY_MODULE;
}

/* THE SHAPE's rows: PROFILE_FIELDS' shape rows, in its order (omcid_profile.h OMCID_SH_*) */
int omcid_prof_shape_row(const char *id)
{
	u32 n = 0;
	for (u32 i = 0; id && i < PROFILE_FIELDS_N; i++)
		if (str_eq(PROFILE_FIELDS[i].kind, "shape")) {
			if (str_eq(PROFILE_FIELDS[i].id, id))
				return n < OMCID_SH__N ? (int)n : -1;
			n++;
		}
	return -1;
}

const struct profile_field *omcid_prof_shape_field(u32 i)
{
	u32 n = 0;
	for (u32 k = 0; i < OMCID_SH__N && k < PROFILE_FIELDS_N; k++)
		if (str_eq(PROFILE_FIELDS[k].kind, "shape") && n++ == i)
			return &PROFILE_FIELDS[k];
	return NULL;
}

/* every row of the loop and of the shape: the module's, nobody's statement (reset wherever a profile is made) */
static void rows_module(struct omcid_profile *p)
{
	for (u32 i = 0; i < OMCID_PROF_ROWS; i++) {
		p->cell[i].from = p->cell[i].under_from = OMCID_BY_MODULE;
		p->cell[i].cell = p->cell[i].under = NULL;
		p->cell[i].same = GK_CMP_NONE;
		p->cell[i].own = (struct omcid_prof_own){ .store = OMCID_BY_MODULE };
	}
	for (u32 i = 0; i < OMCID_SH__N; i++)
		p->shape[i] = (struct omcid_prof_shape){ .from = OMCID_BY_MODULE, .under_from = OMCID_BY_MODULE, .same = GK_CMP_NONE,
							 .own = { .store = OMCID_BY_MODULE } };
}

static const char *const ST_W[] = { "applied", "same", "refused", "unused" };
static const char *ev_word(u8 e) { return e == OMCID_PEV_MODEL ? "model" : e == OMCID_PEV_MAKER ? "maker" : "provisional"; }

/* what a device's evidence was confirmed from — [firmware, recording] in that order, the words it states; null for no
 * device, a local profile (made on this module) or an entry that states none */
static void evfrom_render(const struct omcid_rb_ops *rb, const char *key, const struct omcid_persona *d)
{
	const char *w;
	u32 bit;
	if (!d || d->local || !d->evidence_from) {
		rb->null(rb->u, key);
		return;
	}
	rb->array_open(rb->u, key);
	for (u32 i = 0; (w = omcid_library_evfrom_word(i, &bit)) != NULL; i++)
		if (d->evidence_from & bit)
			rb->str(rb->u, NULL, w);
	rb->array_close(rb->u);
}

/* THE CUSTOM PROFILE's lists, by enum omng_prow_kind — the field (PROFILE_FIELDS' id) an item of
 * each changes (the lists' options: OMCID_PROF_LIST, omcid_config.c — their reader); a `list policy` item's field is its row's
 * (policy_field) */
static const char *const LIST_FIELD[OMNG_PROW__N] = { "class_set", "class_facts", "fixed_answers", "policy", "fact_switches" };

/* the field an item of `list policy` of PROFILE_POLICY row r changes: a setting its own row (card_identity, iop_mask,
 * dying_gasp), `unsupported` the answer rule's (accept), a slot or a behaviour the policy's */
static const char *policy_field(u32 r)
{
	return r == PP_UNSUPPORTED ? "accept" : r == PP_CARD_IDENTITY || r == PP_IOP_MASK || r == PP_DYING_GASP ?
	       PROFILE_POLICY[r].name : "policy";
}

/* layer document q's cell of value row `row`, when it is a VALUE (NULL: none, or a row with no coordinate) */
static const struct omcid_cell *row_cell(const struct omcid_persona *q, int row)
{
	const struct profile_field *f = row >= 0 ? omcid_prof_row_field((u32)row) : NULL;
	unsigned cls = 0, inst = 0, attr = 0;
	const struct omcid_cell *x;
	if (!q || !f || !f->cell || !profile_cell_parse(f->cell, &cls, &inst, &attr))
		return NULL;
	x = omcid_persona_cell(q, (u16)cls, (u16)inst, (u8)attr);
	return x && x->state == OMCID_CELL_VALUE ? x : NULL;
}

const struct omcid_cell *omcid_prof_cell_in(const struct omcid_profile *p, u32 l, int row)
{
	const struct profile_field *f = row >= 0 ? omcid_prof_row_field((u32)row) : NULL;
	const struct omcid_persona *q = omcid_prof_layer(p, l);
	unsigned cls = 0, inst = 0, attr = 0;
	const struct omcid_cell *x;
	u8 sw;
	if (!q || !f || !f->cell || !profile_cell_parse(f->cell, &cls, &inst, &attr) ||
	    !(x = omcid_persona_cell(q, (u16)cls, (u16)inst, (u8)attr)))
		return NULL;
	sw = p->cell_sw[l][row];
	if (sw == 2)
		return NULL;
	if (x->ev == OMCID_PEV_PROVISIONAL && !p->layer[l].consent && sw != 1)
		return NULL;
	return x;
}

/* THE CELL IN FORCE of a row (omcid_profile.h): a layer's cell, or the custom profile's value as a model's cell would hold it */
const struct omcid_cell *omcid_prof_cell_val(const struct omcid_profile *p, int row, struct omcid_cell *tmp)
{
	const struct profile_field *f = row >= 0 ? omcid_prof_row_field((u32)row) : NULL;
	unsigned cls = 0, inst = 0, attr = 0;
	if (!p || !f)
		return NULL;
	if (p->cell[row].from != OMCID_BY_PROFILE)
		return p->cell[row].cell;
	if (!tmp || !p->cell[row].own.len || !f->cell || !profile_cell_parse(f->cell, &cls, &inst, &attr))
		return NULL;
	memset(tmp, 0, sizeof *tmp);
	tmp->cls = (u16)cls;
	tmp->inst = (u16)inst;
	tmp->attr = (u8)attr;
	tmp->state = OMCID_CELL_VALUE;
	tmp->len = p->cell[row].own.len;
	tmp->bytes = p->cell[row].own.bytes;
	return tmp;
}

static const char *base_of(const char *p)
{
	const char *s = p ? strrchr(p, '/') : NULL;
	return s ? s + 1 : (p ? p : "");
}

/* the `classes` fact is a set of CLASSES. A class may hold several entries (one per mode or
 * release the OEM's table differs in — how the generator splits them is the library's representation, not a fact of the ONT),
 * so the fact counts and lists a class ONCE: entry i of q (of evidence ev; ev < 0 = any) is the class's FIRST of that evidence */
static bool class_first(const struct omcid_persona *q, u32 i, int ev)
{
	if (ev >= 0 && q->classes[i].evidence != ev)
		return false;
	for (u32 j = 0; j < i; j++)
		if (q->classes[j].cls.class_id == q->classes[i].cls.class_id && (ev < 0 || q->classes[j].evidence == ev))
			return false;
	return true;
}

/* how many items the fact `kind` of q holds; ev >= 0 = only the rows of that evidence (a refusal row, a fixed answer and a
 * class carry their own) — `classes`: the distinct classes (class_first) */
static u32 fact_n(const struct omcid_persona *q, u8 kind, int ev)
{
	u32 n = 0;
	switch (kind) {
	case OMCID_PF_POLICY: {   /* (as many items as it holds: a slot off the module's own answer, a behaviour on) */
		char it[48];
		for (u32 i = 0; omcid_library_policy_item(&q->policy, i, it, sizeof it); i++)
			n += it[0] != 0;
		return n;
	}
	case OMCID_PF_KNOWN:    return q->nknown;
	case OMCID_PF_ABSENT:   return q->nabsent;
	case OMCID_PF_SUCCESS:  return q->nsuccess;
	case OMCID_PF_REFUSALS:
		for (u32 i = 0; i < q->nrefusals; i++)
			n += ev < 0 || q->refusals[i].evidence == ev;
		return n;
	case OMCID_PF_FIXED:
		for (u32 i = 0; i < q->nfixed; i++)
			n += ev < 0 || q->fixed[i].evidence == ev;
		return n;
	case OMCID_PF_CLASSES:
		for (u32 i = 0; i < q->nclasses; i++)
			n += class_first(q, i, ev);
		return n;
	case OMCID_PF_EXT_LEN:  return q->next_len;
	case OMCID_PF_SINK:     return q->nsink;
	case OMCID_PF_ROUTER:   return q->router_cls ? 1u : 0u;
	case OMCID_PF_SWIMG:    return omcid_persona_picture(q) ? 2u : 0u;
	case OMCID_PF_READINGS: return q->nreadings;
	case OMCID_PF_ME_TYPES: return q->nme_types;
	case OMCID_PF_INSTANCES:
		for (u32 i = 0; q->inst && i < q->inst->nrows; i++)
			n += ev < 0 || q->inst->rows[i].evidence == ev;
		return n;
	default:                return 0;
	}
}

enum { U_WHOLE, U_SET, U_ROW, U_PLAIN };
enum { C_NONE, C_FAMILY, C_ALL, C_UNLESS_READ };
#define NO_BESIDE 0xffu
static const struct { u8 unit, own, beside, fam; } UNIT[OMCID_PF__N] = {
	[OMCID_PF_POLICY]   = { U_WHOLE, C_FAMILY, NO_BESIDE, 1 },
	[OMCID_PF_KNOWN]    = { U_SET, C_UNLESS_READ, NO_BESIDE, 1 },
	[OMCID_PF_ABSENT]   = { U_SET, C_UNLESS_READ, NO_BESIDE, 1 },
	[OMCID_PF_SUCCESS]  = { U_SET, C_UNLESS_READ, OMCID_PF_KNOWN, 1 },
	[OMCID_PF_REFUSALS] = { U_ROW, C_ALL, NO_BESIDE, 1 },        /* (the default policy's exceptions) */
	[OMCID_PF_FIXED]    = { U_ROW, C_FAMILY, NO_BESIDE, 1 },
	[OMCID_PF_CLASSES]  = { U_ROW, C_FAMILY, NO_BESIDE, 1 },
	[OMCID_PF_EXT_LEN]  = { U_WHOLE, C_FAMILY, NO_BESIDE, 1 },
	[OMCID_PF_SINK]     = { U_PLAIN, C_NONE, NO_BESIDE, 0 },
	[OMCID_PF_ROUTER]   = { U_PLAIN, C_NONE, NO_BESIDE, 0 },
	[OMCID_PF_SWIMG]    = { U_PLAIN, C_NONE, NO_BESIDE, 0 },
	[OMCID_PF_READINGS] = { U_PLAIN, C_NONE, NO_BESIDE, 0 },
	[OMCID_PF_ME_TYPES] = { U_PLAIN, C_NONE, NO_BESIDE, 0 },
	[OMCID_PF_INSTANCES] = { U_ROW, C_NONE, NO_BESIDE, 0 },
};

bool omcid_prof_family_kind(u8 kind)
{
	return kind < OMCID_PF__N && UNIT[kind].fam;
}

/* the model in force LEAVES its own family's fact `kind` (its `leaves`) — the family it names, the one
 * its evidence speaks of — so that family's statement of it is set aside ((A); facts[].why `the model leaves it`) */
static bool prof_leaves(const struct omcid_profile *p, u32 kind)
{
	return p->base && p->family_by == OMCID_FAM_MODEL && kind < OMCID_PF__N &&
	       (p->base->leaves >> kind & 1u);
}

/* =================================================================================================== THE RESOLVER */
/* q states the fact `kind` (a fact it does not state is neither in force nor listed) */
static bool stated(const struct omcid_persona *q, u8 kind)
{
	switch (kind) {
	case OMCID_PF_POLICY:   return q->policy_set;
	case OMCID_PF_KNOWN:    return q->nknown != 0;
	case OMCID_PF_ABSENT:   return q->nabsent != 0;
	case OMCID_PF_SUCCESS:  return q->nsuccess != 0;
	case OMCID_PF_REFUSALS: return q->nrefusals != 0;
	case OMCID_PF_FIXED:    return q->nfixed != 0;
	case OMCID_PF_CLASSES:  return q->nclasses != 0;
	case OMCID_PF_EXT_LEN:  return q->next_len != 0;
	case OMCID_PF_SINK:     return q->nsink != 0;
	case OMCID_PF_ROUTER:   return q->router_cls != 0;
	case OMCID_PF_SWIMG:    return omcid_persona_picture(q);
	case OMCID_PF_READINGS: return q->nreadings != 0;
	case OMCID_PF_ME_TYPES: return q->nme_types != 0;
	case OMCID_PF_INSTANCES: return q->inst && q->inst->nrows != 0;
	default:                return false;
	}
}

/* q states the fact `kind` under an evidence of class cls (0 confirmed: model | maker; 1 provisional) — a whole fact under its
 * own evidence, a ROW kind where one row of that class exists */
static bool stated_ev(const struct omcid_persona *q, u8 kind, u32 cls)
{
	if (!q || !stated(q, kind))
		return false;
	if (UNIT[kind].unit == U_ROW)
		return cls ? fact_n(q, kind, OMCID_PEV_PROVISIONAL) != 0 :
			     fact_n(q, kind, OMCID_PEV_MODEL) + fact_n(q, kind, OMCID_PEV_MAKER) != 0;
	return (omcid_persona_fact_ev(q, kind) == OMCID_PEV_PROVISIONAL) == (cls == 1u);
}

static void fact_off(struct omcid_profile *p, u32 slot, u8 kind, u8 why)
{
	if (p->on[kind] >> slot & 1u) {
		p->on[kind] &= (u8)~(1u << slot);
		p->why[slot][kind] = why;
	}
}

/* both slots of layer l */
static void layer_off(struct omcid_profile *p, u32 l, u8 kind, u8 why)
{
	fact_off(p, omcid_prof_slot(l, OMCID_PEV_MODEL), kind, why);
	fact_off(p, omcid_prof_slot(l, OMCID_PEV_PROVISIONAL), kind, why);
}

static bool layer_on(const struct omcid_profile *p, u32 l, u8 kind)
{
	return omcid_prof_on(p, kind, omcid_prof_slot(l, OMCID_PEV_MODEL)) ||
	       omcid_prof_on(p, kind, omcid_prof_slot(l, OMCID_PEV_PROVISIONAL));
}

/* the whole fact `kind` of layer l is in force (under its own evidence) */
static bool w_on(const struct omcid_profile *p, u8 kind, u32 l)
{
	const struct omcid_persona *q = omcid_prof_layer(p, l);
	return q && omcid_prof_in(p, kind, l, omcid_persona_fact_ev(q, kind));
}

/* a provisional statement of layer l could be HELD — the layer can be in force without the owner's pick of it: a family, or a
 * model the identity chooses (an automatic one). A model chosen only by name is always the owner's pick (R6 (A)) */
static bool holdable(const struct omcid_profile *p, u32 l)
{
	const struct omcid_persona *q = omcid_prof_layer(p, l);
	return q && (q->kind == OMCID_PK_FAMILY || !omcid_persona_consents(q));
}


/* the next item of a list's text (blank-separated) into item, cut to cap; false past the last (omcid_profile.h) */
bool omcid_profile_item_next(const char **s, char *item, u32 cap)
{
	const char *q = *s, *e;
	while (*q == ' ')
		q++;
	if (!*q)
		return false;
	e = q;
	while (*e && *e != ' ')
		e++;
	if ((u32)(e - q) >= cap) {
		memcpy(item, q, cap - 1u);
		item[cap - 1u] = 0;
	} else {
		memcpy(item, q, (size_t)(e - q));
		item[e - q] = 0;
	}
	*s = e;
	return true;
}

static void row_set(struct omcid_prof_rows *l, u32 i, u8 state, u8 why)
{
	l->state[i] = state;
	l->why[i] = why;
}

/* the parsed rows of ONE list of the custom profile: fn judges each row the grammar takes (the item's index, the row) — at most
 * the list's most items (its registry row, gpon.@profile.<list>) */
typedef void (*row_fn)(struct omcid_profile *p, void *u, u32 i, const struct omng_prow *r);
static void rows_walk(struct omcid_profile *p, const char *text, enum omng_prow_kind kind, row_fn fn, void *u)
{
	struct omcid_prof_rows *l = &p->rows[kind];
	char key[32];
	const struct gpon_key *f = (snprintf(key, sizeof key, "gpon.@profile.%s", OMCID_PROF_LIST[kind]), gk_row(key));
	u32 max = f ? gk_list_max(f) : OMNG_PROW_MAX;
	char item[48];
	if (!max || max > OMNG_PROW_MAX)
		max = OMNG_PROW_MAX;
	memset(l, 0, sizeof *l);
	while (omcid_profile_item_next(&text, item, sizeof item)) {
		struct omng_prow r;
		if (l->n >= max) {
			l->over = true;   /* (the rest is refused together: named once) */
			break;
		}
		if (!omng_prow_parse(kind, item, &r, NULL, 0))
			row_set(l, l->n, OMCID_CS_REFUSED, OMCID_RW_GRAMMAR);
		else
			fn(p, u, l->n, &r);
		l->n++;
	}
}

bool omcid_prof_value(const struct profile_field *f, const char *value, u8 *out, u8 *len)
{
	char form[GK_PERSONA_LIST_MAX + 64];
	unsigned w = 0, lo = 0, hi = 255, v = 0;
	if (f->form)
		strlcpy(form, f->form, sizeof form);
	else
		gk_form_spec(gk_row(f->uci), form, sizeof form);
	if (!strncmp(form, "num:", 4) || !strncmp(form, "enum:", 5) || !strncmp(form, "omcc:", 5)) {
		if (!strncmp(form, "num:", 4) && sscanf(form + 4, "%u:%u", &lo, &hi) != 2)
			return false;
		if (!gk_num(value, &v) || v < lo || v > hi)
			return false;
		*len = hi > 255u ? 2u : 1u;
		if (*len == 2u)
			*out++ = (u8)(v >> 8);
		*out = (u8)v;
		return true;
	}
	if (!strncmp(form, "ident:", 6) && sscanf(form + 6, "%u", &w) == 1 && w && w <= OMCID_PROF_CELL_MAX) {
		memset(out, 0, w);
		(void)omng_ident_decode(value, out, w);
		*len = (u8)w;
		return true;
	}
	if (!strncmp(form, "hex:", 4) && sscanf(form + 4, "%u", &w) == 1 && w && w <= OMCID_PROF_CELL_MAX && strlen(value) == 2u * w) {
		for (u32 i = 0; i < w; i++) {
			unsigned b;
			if (sscanf(value + 2u * i, "%2x", &b) != 1)
				return false;
			out[i] = (u8)b;
		}
		*len = (u8)w;
		return true;
	}
	return false;
}

/* the custom profile `sec`'s cells (text: its `list cell` as read), item by item into p->cells and THE PROFILE LAYER — each
 * row's `own` of store profile (the cell loop keeps it: omcid_config.c): each coordinate at most once (a later item refused), at
 * most the list's most (the rest refused together); an item judged by THE validator (gk_check of gpon.u_NAME.cell: a cell of the
 * identity that is not common — C1 —, its value in the cell's form). A refused item is named, and the next layer gives its row */
static void prof_cells(struct omcid_profile *p, const char *sec, const char *text)
{
	struct omcid_prof_rows *l = &p->cells;
	char item[GK_PCELL_ITEM_MAX + 2], key[48];
	bool seen[OMCID_PROF_ROWS];
	const struct gpon_key *g;
	u32 max;
	memset(l, 0, sizeof *l);
	for (u32 i = 0; i < OMCID_PROF_ROWS; i++)
		p->cell[i].own = (struct omcid_prof_own){ .store = OMCID_BY_MODULE };
	memset(seen, 0, sizeof seen);
	if (!sec || !sec[0] || !text)
		return;
	snprintf(key, sizeof key, "gpon.%s.cell", sec);
	g = gk_row(key);
	max = g ? gk_list_max(g) : 0u;
	if (!max || max > OMNG_PROW_MAX)
		max = OMNG_PROW_MAX;
	while (omcid_profile_item_next(&text, item, sizeof item)) {
		const char *eq = strchr(item, '=');
		const struct profile_field *f = NULL;
		unsigned cls = 0, inst = 0, attr = 0;
		char coord[24];
		int row = -1;
		if (l->n >= max) {
			l->over = true;   /* (the rest is refused together: named once) */
			break;
		}
		if (eq && (size_t)(eq - item) < sizeof coord) {
			memcpy(coord, item, (size_t)(eq - item));
			coord[eq - item] = 0;
			if (profile_cell_parse(coord, &cls, &inst, &attr) && (f = profile_field_cell(cls, inst, attr)))
				row = omcid_prof_row(f->id);
		}
		if (row >= 0 && seen[row]) {
			row_set(l, l->n++, OMCID_CS_REFUSED, OMCID_RW_TWICE);
			continue;
		}
		if (row >= 0) {
			seen[row] = true;
			p->cell[row].own = (struct omcid_prof_own){ .store = OMCID_BY_PROFILE, .src = (u8)l->n };
		}
		if (row < 0 || gk_check(key, item, NULL, NULL, NULL, 0) != GK_OK ||
		    !omcid_prof_value(f, eq + 1, p->cell[row].own.bytes, &p->cell[row].own.len)) {
			if (row >= 0)
				p->cell[row].own.len = 0;
			row_set(l, l->n++, OMCID_CS_REFUSED, OMCID_RW_GRAMMAR);
			continue;
		}
		p->cell[row].own.taken = true;
		row_set(l, l->n++, OMCID_CS_APPLIED, OMCID_RW_NONE);
	}
}

struct fsw {
	u8   sw[2][OMCID_PF__N], csw[2][OMCID_PROF_ROWS];     /* 0 none, 1 '+' (apply), 2 '-' (set aside) — kinds, cells' rows */
	bool seen[2][OMCID_PF__N], cseen[2][OMCID_PROF_ROWS];
};

/* the loop's row a switch of a cell's row names (-1 = a kind, or no row of the loop) */
static int sw_cell_row(const struct omng_prow *r)
{
	return r->pick == OMNG_SW_CELL ? omcid_prof_row(omng_prow_switch_kind(r)) : -1;
}

/* layer q states what switch r names, under an evidence of class cls */
static bool fact_states(const struct omcid_persona *q, const struct omng_prow *r, u32 cls)
{
	if (!q)
		return false;
	if (r->pick == OMNG_SW_CELL) {
		const struct omcid_cell *x = row_cell(q, sw_cell_row(r));
		return x && (x->ev == OMCID_PEV_PROVISIONAL) == (cls == 1u);
	}
	return r->word < OMCID_PF__N && stated_ev(q, r->word, cls);
}

static bool rows_prov(const struct omcid_persona *d)
{
	for (u32 i = 0; d && d->inst && i < d->inst->nrows; i++)
		if (d->inst->rows[i].evidence == OMCID_PEV_PROVISIONAL)
			return true;
	return false;
}

/* R6 (A)'s third reason (omcid_profile.h): the rows of evidence class cls an installed model's rows_in_force leaves out are NOT
 * IN THE PROFILE — no switch applies them or sets them aside */
static bool not_in_profile(const struct omcid_persona *q, const struct omng_prow *r, u32 cls)
{
	return q && r->pick != OMNG_SW_CELL && r->word == OMCID_PF_INSTANCES && q->rows_on_stated &&
	       !(q->rows_on >> cls & 1u);
}

static void fact_row(struct omcid_profile *p, void *u, u32 i, const struct omng_prow *r)
{
	struct fsw *f = u;
	struct omcid_prof_rows *l = &p->rows[OMNG_PROW_SWITCH];
	int li = omcid_prof_role(p, r->scope == OMNG_PL_MODEL ? OMCID_PK_MODEL : OMCID_PK_FAMILY), row = sw_cell_row(r);
	const struct omcid_persona *q = li < 0 ? NULL : omcid_prof_layer(p, (u32)li);
	u8 *sw = r->pick == OMNG_SW_CELL ? (row >= 0 ? &f->csw[r->scope][row] : NULL) :
		 r->word < OMCID_PF__N ? &f->sw[r->scope][r->word] : NULL;
	bool *seen = r->pick == OMNG_SW_CELL ? (row >= 0 ? &f->cseen[r->scope][row] : NULL) :
		     r->word < OMCID_PF__N ? &f->seen[r->scope][r->word] : NULL;
	bool st0 = fact_states(q, r, 0u), st1 = fact_states(q, r, 1u);
	bool out0 = st0 && not_in_profile(q, r, 0u), out1 = st1 && not_in_profile(q, r, 1u);
	bool hold = li >= 0 && holdable(p, (u32)li), prov = st1 && !out1;
	bool m = (st0 && !out0) || (prov && !hold), h = prov && hold;
	bool held_applies = li >= 0 && p->layer[li].consent;   /* R6 (A): a model only a name chooses */
	if (!sw || *seen) {
		row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_TWICE);
		return;
	}
	*seen = true;
	if (r->pick != OMNG_SW_CELL)
		p->fact_sw[r->scope][r->word] = r->on ? 1u : 2u;
	if (r->scope == OMNG_PL_FAMILY && r->pick != OMNG_SW_CELL && prof_leaves(p, r->word)) {
		/* the model in force leaves that fact of its family — not in force whatever the switch (A) */
		row_set(l, i, OMCID_CS_SAME, OMCID_RW_NO_EFFECT);
		return;
	}
	if (!m && !h && (out0 || out1)) {
		/* stated only by rows the profile leaves out (R6 (A)'s third reason): the switch changes nothing */
		row_set(l, i, OMCID_CS_SAME, OMCID_RW_NO_EFFECT);
	} else if (!m && !h) {
		row_set(l, i, OMCID_CS_UNUSED, OMCID_RW_NOT_STATED);
	} else if (r->on) {
		if (!h)   /* (over rows the profile leaves out too: the + brings none of them in) */
			row_set(l, i, OMCID_CS_SAME, out0 || out1 ? OMCID_RW_NO_EFFECT : OMCID_RW_NOT_HELD);
		else if (held_applies)
			row_set(l, i, OMCID_CS_SAME, OMCID_RW_ALREADY);
		else
			*sw = 1;
	} else {
		if (!m && !held_applies)
			row_set(l, i, OMCID_CS_SAME, OMCID_RW_ALREADY);   /* held back already: nothing to set aside */
		else
			*sw = 2;
	}
}

struct psw { u32 set; u8 pick[PP__N], item[PP__N]; u32 num; };
static void policy_row(struct omcid_profile *p, void *u, u32 i, const struct omng_prow *r)
{
	struct psw *s = u;
	if (r->word >= PP__N || (s->set >> r->word & 1u)) {
		row_set(&p->rows[OMNG_PROW_POLICY], i, OMCID_CS_REFUSED, OMCID_RW_TWICE);
		return;
	}
	s->set |= 1u << r->word;
	s->pick[r->word] = r->pick;
	s->item[r->word] = (u8)i;
	if (r->pick == OMNG_PICK_VALUE)
		s->num = r->num;
}

/* the item of row r is the value the layers give already: judged `same` (it stays in force) */
static void item_same(struct omcid_profile *p, const struct psw *s, u32 r, bool same)
{
	if (same)
		row_set(&p->rows[OMNG_PROW_POLICY], s->item[r], OMCID_CS_SAME, OMCID_RW_ALREADY);
}

/* the items of the slots and the behaviours over the policy in force: each replaces ONE, the layer's policy gives the rest */
static void policy_lay(struct omcid_profile *p, const struct psw *s)
{
	for (u32 r = 0; r < PP_SLOT_N; r++)
		if (s->set >> r & 1u) {
			item_same(p, s, r, p->policy.slot[r] == s->pick[r]);
			p->policy.slot[r] = s->pick[r];   /* (a slot's value is its word's index: omcid_persona.h OMCID_POL_*) */
		}
	for (u32 b = 0; b < PP_BEH_N; b++)
		if (s->set >> (PP_BEH0 + b) & 1u) {
			bool on = s->pick[PP_BEH0 + b] == 1u;   /* (a behaviour's words: off | on) */
			item_same(p, s, PP_BEH0 + b, ((p->policy.behaviours >> b) & 1u) == (on ? 1u : 0u));
			p->policy.behaviours = on ? p->policy.behaviours | 1u << b : p->policy.behaviours & ~(1u << b);
		}
}

bool omcid_prof_policy_states(const struct omcid_profile *p, const char *name, u32 *v)
{
	for (u32 r = 0; p && name && r < PP__N; r++)
		if ((p->pol_set >> r & 1u) && str_eq(PROFILE_POLICY[r].name, name)) {
			if (v)
				*v = PROFILE_POLICY[r].words ? p->pol_pick[r] : p->pol_num;
			return true;
		}
	return false;
}

/* ---- the custom profile's `list answer` (R5): a fixed answer, before every other path ---- */
static void answer_row(struct omcid_profile *p, void *u, u32 i, const struct omng_prow *r)
{
	(void)u;
	for (u32 k = 0; k < p->nanswer; k++)
		if (p->answer[k].cls == r->cls && p->answer[k].action == r->action && p->answer[k].any_inst == r->any_inst &&
		    p->answer[k].inst == r->inst && p->answer[k].mask == r->mask) {
			row_set(&p->rows[OMNG_PROW_ANSWER], i, OMCID_CS_REFUSED, OMCID_RW_TWICE);
			return;
		}
	p->answer[p->nanswer++] = *r;
}

/* ---- the custom profile's `list attr` (R5): one attribute of a class omcid models, stated WHOLE ---- */
static bool variant_class(const struct omcid_persona *p, u16 cls);
static const struct omcid_persona *class_owner(const struct omcid_profile *p, u16 cls, u32 *layer);
/* what an attribute row can move of a class fact: n's bit of each member the class parser's setters write */
static bool attr_moved(const struct omcid_lib_class *a, const struct omcid_lib_class *b, u16 bit)
{
	return ((a->present ^ b->present) | (a->absent ^ b->absent) | (a->not_uploaded ^ b->not_uploaded) | (a->wr_on ^ b->wr_on) |
		(a->wr_off ^ b->wr_off) | (a->rd_on ^ b->rd_on) | (a->rd_off ^ b->rd_off) | (a->sbc_on ^ b->sbc_on) |
		(a->sbc_off ^ b->sbc_off) | (a->unsupported ^ b->unsupported)) & bit;
}
struct class_named {
	bool read;
	u32 n;
	struct { u16 cls; bool absent; } r[OMNG_PROW_MAX];
};
static void class_name(struct class_named *s, const struct omng_prow *r)
{
	if (s->n < ARRAY_LEN(s->r)) {
		s->r[s->n].cls = r->cls;
		s->r[s->n].absent = r->access != OMNG_PA_PRESENT;
		s->n++;
	}
}
/* THE PROFILE'S OWN CLASS ROW HIDES THE CLASS from the OLT — its row (applied or `same`) states it absent, the
 * policy in force answers the OLT's Get and Set of such a class 4 and carries nothing out (omcid_dispatch.c, the word 4: under
 * the word 0 a write to a class the module keeps is carried out by the attribute's access, and with no word the instances answer
 * as the module's; a Create answered by a word of its own stores a layout no attribute row moves), and the model's rows do not name
 * it (a class they give is uploaded whatever the set: omcid_persona_class_denied). An attribute row over it changes nothing the
 * OLT sees */
static bool class_hides(const struct omcid_profile *p, const struct class_named *c, u16 cls)
{
	for (u32 k = 0; c && k < c->n; k++)
		if (c->r[k].cls == cls)
			return c->r[k].absent && omcid_policy_unknown_word(&p->policy, OMCI_ACT_SET) == OMCID_UC_4 &&
			       !omcid_prof_rows_name(p, cls);
	return false;
}
struct attr_named {
	const struct class_named *classes;
	u32 n;
	struct { u16 cls; u8 attr; } r[OMNG_PROW_MAX];
};
static void attr_name(struct attr_named *s, const struct omng_prow *r)
{
	if (s->n < ARRAY_LEN(s->r)) {
		s->r[s->n].cls = r->cls;
		s->r[s->n].attr = r->attr;
		s->n++;
	}
}
/* THE JUDGE: the row laid — omcid_prof_attr_lay, the one way — on a COPY of the fact the layers give (the zero fact
 * of a class none states): `same` ("it is so already") iff nothing of the attribute moved, applied iff something did; what only
 * omcid can judge is refused by name and costs no other row; a row over an attribute an earlier row named (applied or `same`)
 * is refused */
static void attr_row(struct omcid_profile *p, void *u, u32 i, const struct omng_prow *r)
{
	struct omcid_prof_rows *l = &p->rows[OMNG_PROW_ATTR];
	const struct omcid_lib_class *lc = omcid_prof_lib_class(p, r->cls);
	const struct omcid_model_class *mc = omcid_prof_attr_model(p, r->cls, lc);
	struct attr_named *named = u;
	struct omcid_lib_class was, now;
	u8 why;
	if (!mc || !mc->fallback) {
		row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_NO_CLASS);
		return;
	}
	if (lc && variant_class(class_owner(p, r->cls, NULL), r->cls)) {
		row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_PER_OLT);
		return;
	}
	if (lc && (lc->cls.attrs || lc->unknown)) {
		row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_MODEL_CLASS);
		return;
	}
	if (!omcid_model_attr(mc, r->attr)) {
		row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_NO_ATTR);
		return;
	}
	for (u32 k = 0; k < named->n; k++)
		if (named->r[k].cls == r->cls && named->r[k].attr == r->attr) {   /* (a row states its attribute whole: one a row) */
			row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_TWICE);
			return;
		}
	if (lc) {
		was = *lc;
	} else {
		memset(&was, 0, sizeof was);
		was.cls.class_id = r->cls;
	}
	now = was;
	if ((why = omcid_prof_attr_lay(&now, mc, r)) != OMCID_RW_NONE) {
		row_set(l, i, OMCID_CS_REFUSED, why);
		return;
	}
	if (class_hides(p, named->classes, r->cls)) {
		row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_CLASS_HIDDEN);
		return;
	}
	if (!attr_moved(&was, &now, omci_attr_bit(r->attr))) {
		attr_name(named, r);
		row_set(l, i, OMCID_CS_SAME, OMCID_RW_ALREADY);
		return;
	}
	attr_name(named, r);
	p->attr[p->nattr++] = *r;
}

/* ---- the custom profile's `list class` (R5): a class the stock ONT lacks / has, whatever the class sets say ---- */
static void class_row(struct omcid_profile *p, void *u, u32 i, const struct omng_prow *r)
{
	struct omcid_prof_rows *l = &p->rows[OMNG_PROW_CLASS];
	struct class_named *named = u;
	bool known, cap;
	for (u32 k = 0; k < named->n; k++)
		if (named->r[k].cls == r->cls) {
			row_set(l, i, OMCID_CS_REFUSED, OMCID_RW_TWICE);
			return;
		}
	/* a persona capability (ME 441) registers only while a class set or this row STATES it — "present" always has an
	 * effect on it, whatever the rule reads (omcid_persona_states) */
	cap = r->access == OMNG_PA_PRESENT && omcid_class_is_capability(r->cls) && !omcid_prof_set_names(p, r->cls);
	if (!named->read && !cap) {
		row_set(l, i, OMCID_CS_UNUSED, OMCID_RW_NO_EFFECT);   /* an own rule whose policy has no word of its own reads no class set */
		return;
	}
	known = omcid_prof_known(p, r->cls);
	if (!cap && known == (r->access == OMNG_PA_PRESENT)) {
		class_name(named, r);
		row_set(l, i, OMCID_CS_SAME, OMCID_RW_ALREADY);
		return;
	}
	class_name(named, r);
	p->cls[p->ncls++] = *r;
}

/* (B) and (C) of ONE fact kind over the layers, by THE UNITS (the table above): first (C) — under an own rule (own: in force
 * for this kind) what the kind's `own` shuts out —, then (B): below the layer that gives the unit, a layer states its own in vain
 * (a SET kind: the giver is the first layer with a known or an absent set in force), then a kind `beside` another: off where
 * its layer's other is not in force. The reasons in the document's order: own rule, own fact, no set (fact_off keeps the first) */
static void unit_resolve(struct omcid_profile *p, u8 kind, bool own, u8 rule_why)
{
	bool above = false;
	for (u32 l = 0; own && l < p->nlayer; l++)
		if (UNIT[kind].own == C_ALL || UNIT[kind].own == C_UNLESS_READ ||
		    (UNIT[kind].own == C_FAMILY && p->layer[l].doc->kind == OMCID_PK_FAMILY))
			layer_off(p, l, kind, rule_why);
	if (UNIT[kind].unit != U_WHOLE && UNIT[kind].unit != U_SET)
		return;
	for (u32 l = 0; l < p->nlayer; l++) {
		if (above)
			layer_off(p, l, kind, OMCID_PW_OWN_FACT);
		if (UNIT[kind].unit == U_WHOLE)
			above = above || layer_on(p, l, kind);
		else
			for (u8 k = 0; k < OMCID_PF__N; k++)
				above = above || (UNIT[k].unit == U_SET && UNIT[k].beside == NO_BESIDE && layer_on(p, l, k));
	}
	for (u32 l = 0; UNIT[kind].beside != NO_BESIDE && l < p->nlayer; l++)
		if (!layer_on(p, l, UNIT[kind].beside))
			layer_off(p, l, kind, OMCID_PW_NO_SET);
}

static void prof_core(struct omcid_profile *p, const struct omcid_prof_opts *c)
{
	const struct omcid_persona *d = p->base;
	struct fsw fs;
	struct psw ps;
	bool own, read_set;
	u8 rule_why;
	memset(&fs, 0, sizeof fs);
	memset(&ps, 0, sizeof ps);
	memset(p->on, 0, sizeof p->on);
	memset(p->why, 0, sizeof p->why);
	memset(p->rows, 0, sizeof p->rows);
	memset(p->cell_sw, 0, sizeof p->cell_sw);
	memset(p->fact_sw, 0, sizeof p->fact_sw);
	p->nanswer = p->nattr = p->ncls = 0;
	p->unsupported = OMCID_UNSUP_DEFAULT;
	p->unsupported_from = OMCID_BY_MODULE;
	p->dying_gasp = OMNG_LINE_DYING_GASP_NO_PERSONA;
	p->dying_gasp_by = OMCID_BY_MODULE;
	if (d && d->unsupported_set) {
		p->unsupported = d->unsupported;
		p->unsupported_from = OMCID_BY_MODEL;
	}
	if (d && d->dying_gasp_set) {
		p->dying_gasp = d->dying_gasp;
		p->dying_gasp_by = OMCID_BY_MODEL;
	}
	p->under.unsupported = p->unsupported;
	p->under.unsupported_from = p->unsupported_from;
	p->under.dying_gasp = p->dying_gasp;
	p->under.dying_gasp_by = p->dying_gasp_by;
	if (c && c->rows[OMNG_PROW_POLICY])
		rows_walk(p, c->rows[OMNG_PROW_POLICY], OMNG_PROW_POLICY, policy_row, &ps);
	if (ps.set >> PP_UNSUPPORTED & 1u) {
		u8 v = omcid_library_unsup_of(ps.pick[PP_UNSUPPORTED]);
		item_same(p, &ps, PP_UNSUPPORTED, v == p->unsupported);
		p->unsupported = v;
		p->unsupported_from = OMCID_BY_PROFILE;
	}
	if (ps.set >> PP_DYING_GASP & 1u) {
		bool v = ps.pick[PP_DYING_GASP] == 0u;   /* (its words: on | off) */
		item_same(p, &ps, PP_DYING_GASP, v == p->dying_gasp);
		p->dying_gasp = v;
		p->dying_gasp_by = OMCID_BY_PROFILE;
	}
	/* the settings of the cell loop (omcid_config.c): the profile's item over the model's member — `same` where they agree */
	{
		u8 pre[6], none[6] = { 0 };
		omcid_card_preset(ps.pick[PP_CARD_IDENTITY], pre);
		item_same(p, &ps, PP_CARD_IDENTITY, (ps.set >> PP_CARD_IDENTITY & 1u) &&
			  !memcmp(pre, d && d->card_stated ? d->card : none, sizeof pre));
	}
	item_same(p, &ps, PP_IOP_MASK, (ps.set >> PP_IOP_MASK & 1u) && ps.num == (d && d->iop_set ? d->iop_mask : 0u));
	p->pol_set = ps.set;   /* (every row an item states: its effect is laid below — a setting's by the cell loop) */
	memcpy(p->pol_pick, ps.pick, sizeof p->pol_pick);
	memcpy(p->pol_item, ps.item, sizeof p->pol_item);
	p->pol_num = ps.num;
	own = omcid_prof_own_rule(p);
	rule_why = p->unsupported_from == OMCID_BY_PROFILE ? OMCID_PW_OWNER_RULE : OMCID_PW_OWN_RULE;
	/* (A) the custom profile's switches, then which statement of which layer is in force: set aside (-), an installed model's
	 * rows of a class its rows_in_force does not name, held (provisional, the layer an automatic model or a
	 * family, no +), else in force */
	if (c && c->rows[OMNG_PROW_SWITCH])
		rows_walk(p, c->rows[OMNG_PROW_SWITCH], OMNG_PROW_SWITCH, fact_row, &fs);
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = p->layer[l].doc;
		u32 scope = q->kind == OMCID_PK_MODEL ? OMNG_PL_MODEL : OMNG_PL_FAMILY;
		/* the switches that name a cell's row: the cell loop judges that row's statement by them (omcid_prof_cell_in) */
		memcpy(p->cell_sw[l], fs.csw[scope], sizeof p->cell_sw[l]);
		for (u32 cls = 0; cls < 2u; cls++) {
			u32 slot = l * 2u + cls;
			for (u8 kind = 0; kind < OMCID_PF__N; kind++) {
				u8 sw = fs.sw[scope][kind];
				if (!stated_ev(q, kind, cls))
					continue;
				if (sw == 2)
					p->why[slot][kind] = OMCID_PW_ASIDE;
				else if (kind == OMCID_PF_INSTANCES && q->rows_on_stated && !(q->rows_on >> cls & 1u))
					p->why[slot][kind] = OMCID_PW_EXPORTED;
				else if (cls && !p->layer[l].consent && sw != 1)
					p->why[slot][kind] = OMCID_PW_PROVISIONAL;
				else if (scope == OMNG_PL_FAMILY && prof_leaves(p, kind))
					p->why[slot][kind] = OMCID_PW_LEAVES;
				else
					p->on[kind] |= (u8)(1u << slot);
			}
		}
	}
	/* (B) and (C), kind by kind by THE UNITS — the policy first: the class set's (C) reads the policy in force, which is the
	 * first layer's in force with the custom profile's items laid over it */
	unit_resolve(p, OMCID_PF_POLICY, own, rule_why);
	memset(&p->policy, 0, sizeof p->policy);
	p->policy_slot = OMCID_SLOTS;
	for (u32 slot = 0; slot < 2u * p->nlayer && p->policy_slot == OMCID_SLOTS; slot++)
		if (omcid_prof_on(p, OMCID_PF_POLICY, slot)) {
			p->policy = p->layer[slot / 2u].doc->policy;
			p->policy_slot = (u8)slot;
		}
	p->under.policy = p->policy;
	policy_lay(p, &ps);
	read_set = !own || omcid_policy_reads_set(&p->policy);
	for (u8 kind = 0; kind < OMCID_PF__N; kind++)
		if (kind != OMCID_PF_POLICY)
			unit_resolve(p, kind, own && !(UNIT[kind].own == C_UNLESS_READ && read_set), rule_why);
	/* the custom profile's answer, class and attribute rows, judged against the facts in force — the class rows first: an
	 * attribute row over a class the profile's own class row hides is judged by them (class_hides) */
	if (c && c->rows[OMNG_PROW_ANSWER])
		rows_walk(p, c->rows[OMNG_PROW_ANSWER], OMNG_PROW_ANSWER, answer_row, NULL);
	{
		struct class_named cn = { .read = read_set };
		struct attr_named an = { .classes = &cn };
		if (c && c->rows[OMNG_PROW_CLASS])
			rows_walk(p, c->rows[OMNG_PROW_CLASS], OMNG_PROW_CLASS, class_row, &cn);
		if (c && c->rows[OMNG_PROW_ATTR])
			rows_walk(p, c->rows[OMNG_PROW_ATTR], OMNG_PROW_ATTR, attr_row, &an);
	}
}

const char *omcid_prof_shape_uni(const struct omcid_persona *d)
{
	if (d && d->mib)
		return d->router_cls == 11u ? "pptp" : d->router_cls == 329u ? "veip" : NULL;
	return d && d->module_mib ? d->uni_type : NULL;
}

const char *omcid_prof_model_uni(const struct omcid_persona *d, u8 *from)
{
	*from = d && (d->mib || d->module_mib || d->uni_type) ? (u8)OMCID_BY_MODEL : (u8)OMCID_BY_MODULE;
	return !d ? NULL : d->mib || d->module_mib ? omcid_prof_shape_uni(d) : d->uni_type;
}

static void prof_shape(struct omcid_profile *p)
{
	int l = omcid_prof_role(p, OMCID_PK_MODEL);
	if (p->shape_device || l < 0)
		return;
	layer_off(p, (u32)l, OMCID_PF_SINK, OMCID_PW_SHAPE);
	layer_off(p, (u32)l, OMCID_PF_ROUTER, OMCID_PW_SHAPE);
}

static void layers_set(struct omcid_profile *p)
{
	p->nlayer = 0;
	if (p->base)
		p->layer[p->nlayer++] = (struct omcid_layer){ p->base, omcid_persona_consents(p->base) };
	if (p->family)
		p->layer[p->nlayer++] = (struct omcid_layer){ p->family, false };
}

static void keys_build(struct omcid_profile *p, const struct omcid_cfg *c);

void omcid_profile_of(struct omcid_profile *p, const struct omcid_persona *d, const struct omcid_persona *s, bool named,
		      const struct omcid_prof_opts *own)
{
	memset(p, 0, sizeof *p);
	p->omcc_run = omcid_omcc_version();   /* (no configuration — the version in force; the -p start's: omcid_config.c) */
	d = omcid_library_attach(d, p->table_why, sizeof p->table_why);
	p->base = d;
	p->family = s;
	p->base_by = !d ? OMCID_BASE_NONE : named ? OMCID_BASE_OWNER : OMCID_BASE_IDENTITY;
	p->family_by = !s ? OMCID_FAM_NONE : d && d->family_name && str_eq(d->family_name, s->name) ? OMCID_FAM_MODEL : OMCID_FAM_SERIAL;
	layers_set(p);
	p->idmatch = -1;
	rows_module(p);
	p->shape_device = d && d->mib;
	prof_core(p, own);
	omcid_cfg_cell_loop(p, NULL, 0);
	prof_shape(p);
}

/* the validator's list: this library's own device names (gpon_keys.c gk_check takes no other) */
static void names_set(const struct omcid_library *lib)
{
	static char dn[GK_PERSONA_LIST_MAX];
	strbuf db;
	sb_init(&db, dn, sizeof dn);
	for (u32 i = 0; lib && i < lib->ndev; i++)
		sb_printf(&db, i ? "|%s" : "%s", lib->p[i].name);
	(void)gk_persona_devices_set(sb_ok(&db) && db.len ? dn : NULL);
}

static void build_text(char out[OMCID_BUILD_MAX + 1u], const u8 *v, u32 n)
{
	u32 k = 0;
	for (; k < n && k < OMCID_BUILD_MAX && v[k]; k++)
		out[k] = (char)v[k];
	while (k && out[k - 1] == ' ')
		k--;
	out[k] = 0;
}

static const struct omcid_persona *build_pick(struct omcid_profile *p, const struct omcid_cfg *c, const struct omcid_persona *d)
{
	const struct omcid_persona *v = d;
	p->build_held = false;
	p->build_presented[0] = 0;
	if (c->omcid_version[0]) {
		build_text(p->build_presented, (const u8 *)c->omcid_version, (u32)strlen(c->omcid_version));
		p->build_why = OMCID_BUILD_WHY_OWNER;
	}
	if (!p->build_presented[0] && omcid_library_planned()[0]) {
		snprintf(p->build_presented, sizeof p->build_presented, "%s", omcid_library_planned());
		p->build_why = OMCID_BUILD_WHY_OLT;
	}
	if (!p->build_presented[0]) {
		snprintf(p->build_presented, sizeof p->build_presented, "%s", d->builds[0].build);
		p->build_why = OMCID_BUILD_WHY_DEFAULT;
	}
	snprintf(p->build_shape, sizeof p->build_shape, "%s", d->builds[0].build);
	for (u32 k = 0; k < d->nbuilds; k++)
		if (str_eq(d->builds[k].build, p->build_presented)) {
			const struct omcid_persona *x = k ? omcid_persona_device(d->builds[k].name) : d;
			p->build_held = true;
			if (x) {
				v = x;
				snprintf(p->build_shape, sizeof p->build_shape, "%s", d->builds[k].build);
			}
			break;
		}
	return v;
}

void omcid_profile_resolve(struct omcid_cfg *c, const struct omcid_cfg_io *io)
{
	struct omcid_profile *p = &c->prof;
	const struct omcid_persona *d, *s = NULL;
	const char *choice = c->persona_opt;
	char ckey[48] = "gpon.onu.persona";
	memset(p, 0, sizeof *p);   /* (every option was read by omcid_cfg_resolve: the profile reads none itself) */
	p->omcc_run = omcid_cfg_omcc_run(c, io);   /* (the run its owner's rows are judged under) */
	rows_module(p);
	names_set(c->lib);
	/* R1: the base. Empty / auto = the device the configured identity names (an AUTOMATIC one: omcid_persona_match_id);
	 * generic = none; a device's name = that device, whatever the identity says. THE validator decides (gpon_keys.c gk_check
	 * over this library's names): a name it refuses is NAMED (base_bad: a log line, omcid.json persona.base.option.rejected,
	 * the reload's refusal) and the automatic choice runs — it never costs another value */
	p->matched = omcid_persona_match_id(c->vendor_id, c->equipment_id, &p->matched_id);
	d = p->matched;
	p->base_by = d ? OMCID_BASE_IDENTITY : OMCID_BASE_NONE;
	/* THE CUSTOM PROFILE the option names — its section's `base` is the choice, judged by the
	 * section's own validator (auto, generic, a device: never another profile), and its cells are the PROFILE layer; a name no
	 * section has is refused and named, and the model is chosen from the identity */
	if (c->prof_sec[0] && !c->prof_found) {
		p->base_bad = true;
		p->base_why = OMCID_BB_SECTION;
		choice = "";
	} else if (c->prof_sec[0]) {
		p->profile = true;
		snprintf(ckey, sizeof ckey, "gpon.%s.base", c->prof_sec);
		choice = c->prof_base;
	}
	if (choice[0] && !str_eq(choice, "auto")) {
		if (gk_check(ckey, choice, NULL, NULL, NULL, 0) != GK_OK) {
			p->base_bad = true;
			p->base_why = p->profile ? OMCID_BB_PROFILE_BASE : OMCID_BB_NAME;
		} else if (str_eq(choice, "generic")) {
			d = NULL;
			p->generic = true;
			p->base_by = OMCID_BASE_OWNER;
		} else {
			d = omcid_persona_device(choice);   /* (the validator took only this library's names) */
			p->base_by = d ? OMCID_BASE_OWNER : OMCID_BASE_NONE;
		}
	}
	if (d && p->base_by == OMCID_BASE_IDENTITY && d->nbuilds)
		d = build_pick(p, c, d);
	/* the base with its OEM table merged — the table document is read for the persona in force alone; one that does
	 * not load leaves no device (said: omcid_cfg_log), never a device without its layouts */
	if (d && !(p->base = omcid_library_attach(d, p->table_why, sizeof p->table_why))) {
		p->table_dev = d->label;
		p->base_by = OMCID_BASE_NONE;
	}
	d = p->base;
	p->idmatch = (s8)omcid_persona_ids_match(d, c->vendor_id, c->equipment_id);
	/* THE PROFILE LAYER: the custom profile's cells, judged once the base is known */
	prof_cells(p, p->profile ? c->prof_sec : NULL, c->prof_cell);
	if (d && d->family_name && (s = omcid_persona_family_named(d->family_name)) != NULL)
		p->family_by = OMCID_FAM_MODEL;
	if (!s && (s = omcid_persona_family_of(c->serial_prefix)) != NULL)
		p->family_by = OMCID_FAM_SERIAL;
	p->family = s;
	layers_set(p);
	{
		/* the custom profile's lists (read only for a section that exists: omcid_config.c) */
		const struct omcid_prof_opts own = { { c->prof_rows[0], c->prof_rows[1], c->prof_rows[2], c->prof_rows[3],
						       c->prof_rows[4] } };
		prof_core(p, &own);
	}
}

void omcid_profile_finish(struct omcid_cfg *c)
{
	prof_shape(&c->prof);
	keys_build(&c->prof, c);
}

/* =================================================================================================== THE VALUES */
#define PV_TEXT 104u       /* a value as text: 25 bytes rendered \xHH (100) + NUL; an option's text is at most 95 */
#define PV_CHANGES 24u

struct pval {
	bool known;
	u8   nbytes;             /* the bytes the OLT reads (0 = the value is no wire attribute) */
	u8   bytes[25];          /* (the widest cell: an image's product code) */
	char text[PV_TEXT];
};
struct pv_row {
	const struct profile_field *f;
	u8   from;               /* OMCID_BY_* */
	struct pval val, base;
	const char *runs;        /* what the module itself runs where that differs (NULL = what it presents) */
	char runs_buf[12];
};
struct pv_change {
	const struct profile_field *f;   /* the row the change names (NULL: an item that names none, the row past a list's most) */
	const char *uci, *value; /* the option, and its text as stored (a row option: one item; NULL: the row past a list's most) */
	int  n;                  /* the item's place in its list, from 0 (-1: a scalar option) */
	bool taken;              /* THE validator (gk_check of value under uci) takes the text: only then is it shown */
	bool over;               /* the row that names the items past the list's most */
	char item[48];
	u8   state;              /* OMCID_CS_* */
	const char *why;
	char why_buf[176];
	const struct pval *from_v, *to_v;   /* a scalar's: the base's value and the value in force (the export's from / to) */
};
struct pview {
	const struct omcid_cfg *c;
	const struct omcid_opts *o;          /* NULL = the resolve (the keys): what a command line gives is not known */
	const struct omcid_profile *p;
	const struct omcid_persona *d;       /* the model in force */
	bool uci;                            /* the UCI start (a start from the command line reads no option) */
	struct pv_row row[OMCID_PROF_ROWS];   /* THE CELL LOOP's rows, as presented */
	u32  nrow;
	bool prx126;
	const char *tmpl, *uni_type, *veip_layout;
	int  slot, ip_hosts;                 /* -1 = the template's own (no transform of its kind runs) */
};

static void val_bytes(struct pval *p, const u8 *b, u32 n)
{
	p->known = true;
	p->nbytes = (u8)n;
	memcpy(p->bytes, b, n);
	(void)omng_ident_render(b, n, p->text);
}

/* a number: its decimal text, and `wire` big-endian bytes where the OLT reads it */
static void val_num(struct pval *p, u32 v, u8 wire)
{
	p->known = true;
	p->nbytes = wire;
	for (u8 i = 0; i < wire; i++)
		p->bytes[i] = (u8)(v >> (8u * (wire - 1u - i)));
	snprintf(p->text, sizeof p->text, "%u", (unsigned)v);
}

static void val_word(struct pval *p, const char *w, int wire)
{
	p->known = true;
	p->nbytes = wire >= 0 ? 1 : 0;
	p->bytes[0] = wire >= 0 ? (u8)wire : 0;
	strlcpy(p->text, w, sizeof p->text);
}

/* the model's own value of an identity text into b (len bytes, 0x00-padded): its cell (256.1, 257.1, 256.2, 7.0.1, 7.1.1 —
 * image 1 takes image 0's unless it has its own, R3); false = the model states none */
static const u16 PL_CELL[OMCID_PL__N][3] = { { 256, 0, 1 }, { 257, 0, 1 }, { 256, 0, 2 }, { 7, 0, 1 }, { 7, 1, 1 } };
static bool dev_sample(const struct omcid_persona *d, u32 which, u8 *b, u32 len)
{
	const struct omcid_cell *x;
	memset(b, 0, len);
	if (!d || which >= OMCID_PL__N)
		return false;
	x = omcid_persona_cell(d, PL_CELL[which][0], PL_CELL[which][1], (u8)PL_CELL[which][2]);
	if ((!x || x->state != OMCID_CELL_VALUE) && which == OMCID_PL_SW1)
		x = omcid_persona_cell(d, 7, 0, 1);
	if (!x || x->state != OMCID_CELL_VALUE)
		return false;
	memcpy(b, x->bytes, x->len < len ? x->len : len);
	return true;
}

/* a cell's value as a presented value: a number (its wire bytes), else its bytes */
static void val_cell(struct pval *p, const struct omcid_cell *x)
{
	if (!x || x->state != OMCID_CELL_VALUE)
		return;
	if (x->cls == 7 && x->attr >= 5)
		val_bytes(p, x->bytes, x->len);
	else if (x->len <= 2u && !(x->cls == 7 && x->attr == 1))
		val_num(p, omcid_cell_num(x), x->len);
	else
		val_bytes(p, x->bytes, x->len);
}

static bool opt_valid(const char *key, const char *text)
{
	return text[0] && gk_check(key, text, NULL, NULL, NULL, 0) == GK_OK;
}

/* THE CELL LOOP's rows, presented: the value in force, who gives it (the loop's `from`), the model's own value, what the module
 * runs. The identity rows' values are what the identity presents (omcid_config.c ident_resolve); a row no layer gives that
 * only the running module knows (the EEPROM's, the boot loader's, the template's, the unit's images) is null */
#define RIX(id) (&v->row[omcid_prof_row(id)])
static void rows_fill(struct pview *v)
{
	static const u8 LEN[OMCID_PL__N] = { 4, 20, 14, 14, 14 };
	static const char *const LROW[OMCID_PL__N] = { "vendor_id", "equipment_id", "ont_version", "sw_version_0", "sw_version_1" };
	static const char *const CARD[] = { "0", "1", "all" };
	const struct omcid_cfg *c = v->c;
	const struct omcid_ident *id = &c->id;
	const struct omcid_persona *d = v->d;
	const struct profile_field *f;
	bool on = v->uci && id->on;
	u8 b[20];
	for (v->nrow = 0; (f = omcid_prof_row_field(v->nrow)); v->nrow++) {
		struct pv_row *r = &v->row[v->nrow];
		unsigned cls = 0, inst = 0, attr = 0;
		struct omcid_cell tmp;
		r->f = f;
		r->from = v->p->cell[v->nrow].from;
		/* a cell of its own (the identity texts and the OMCC version have theirs below — a unit's option): the model's cell as
		 * its base, the cell in force — a layer's, or the custom profile's value — as its value */
		if (!f->cell || f->uci || !profile_cell_parse(f->cell, &cls, &inst, &attr))
			continue;
		if (on)
			val_cell(&r->val, omcid_prof_cell_val(v->p, (int)v->nrow, &tmp));
		if (d)
			val_cell(&r->base, omcid_persona_cell(d, (u16)cls, (u16)inst, (u8)attr));
	}
	/* the identity texts */
	if (on && id->vendor_src == OMCID_ID_CONFIG)
		val_bytes(&RIX("vendor_id")->val, id->vendor, 4);
	if (on && (id->equip_src == OMCID_ID_CONFIG || id->equip_pad))
		val_bytes(&RIX("equipment_id")->val, id->equip, 20);
	if (on && id->version_set)
		val_bytes(&RIX("ont_version")->val, id->version, 14);
	for (u32 i = 0; i < 2; i++) {
		struct pv_row *r = RIX(LROW[OMCID_PL_SW0 + i]);
		if (on && id->sw_set[i])
			val_bytes(&r->val, id->sw[i], 14);
		else if (d && omcid_prof_model_on(v->p, OMCID_PF_SWIMG) && omcid_persona_picture(d))
			val_bytes(&r->val, omcid_persona_cell(d, 7, (u16)i, 1)->bytes, 14);   /* its ME 7 picture (omcid_me_swimage.c) */
	}
	for (u32 i = 0; i < OMCID_PL__N; i++)
		if (dev_sample(d, i, b, LEN[i]))
			val_bytes(&RIX(LROW[i])->base, b, LEN[i]);
	{
		struct pv_row *r = RIX("omcc");
		bool by = on && id->omcc >= 0, have = v->o || c->omcc_src != OMCID_SRC_ARGV;
		u32 run = v->p->omcc_run;
		if (by || have) {
			u32 shown = by ? (u32)id->omcc : run;
			val_num(&r->val, shown, 1);
			if (have && run != shown) {
				snprintf(r->runs_buf, sizeof r->runs_buf, "%u", (unsigned)run);
				r->runs = r->runs_buf;
			}
		}
		/* (the document's base: what the layers under the owner give — THE CELL LOOP's `under`, else the module's 160) */
		const struct omcid_cell *bx = v->p->cell[omcid_prof_row("omcc")].under;
		val_num(&r->base, !v->uci ? 0x82u : bx && bx->state == OMCID_CELL_VALUE ? omcid_cell_num(bx) : OMCID_OMCC_DEFAULT, 1);
	}
	if (on && id->tm >= 0)
		RIX("tm_option")->runs = "template";   /* the module runs the template's option whatever attribute 4 presents */
	val_word(&RIX("ident_pad")->val, on && id->pad_space ? "space" : "nul", on && id->pad_space ? ' ' : 0);
	val_word(&RIX("ident_pad")->base, d && d->ident_pad == 2u ? "space" : "nul", d && d->ident_pad == 2u ? ' ' : 0);
	val_word(&RIX("card_identity")->val, CARD[on ? id->card_word % 3u : 0u], -1);
	val_word(&RIX("card_identity")->base, CARD[d && d->card_stated ? omcid_card_word(d->card) % 3u : 0u], -1);
	if (v->o)
		val_num(&RIX("iop_mask")->val, v->o->iop_mask, 0);
	else if (c->iop_src != OMCID_SRC_ARGV) {
		u32 m = 0;
		(void)parse_u32_full(c->iop_word, 10, &m);
		val_num(&RIX("iop_mask")->val, m, 0);
	}
	val_num(&RIX("iop_mask")->base, d && d->iop_set ? d->iop_mask : 0u, 0);
}
#undef RIX

static void shape_build(struct pview *v)
{
	const struct omcid_cfg *c = v->c;
	v->slot = v->ip_hosts = -1;
	if (!v->uci) {
		v->tmpl = v->o ? base_of(v->o->mib_path ? v->o->mib_path : "/etc/mib.ini") : NULL;   /* -p: loaded as it is */
		return;
	}
	v->slot = c->xf.slot;
	v->prx126 = c->xf.prx126;
	if (v->p->shape_device && v->d) {
		v->tmpl = v->d->mib_file;
		v->uni_type = omcid_prof_shape_uni(v->d);
		v->ip_hosts = c->xf.ip_hosts ? c->xf.ip_hosts : -1;   /* (none added: the text's own) */
		return;
	}
	v->tmpl = base_of(c->tmpl);
	v->ip_hosts = c->xf.ip_hosts ? c->xf.ip_hosts : 1;
	if (c->tmpl_src == OMCID_SRC_AUTO) {
		bool veip = str_eq(v->tmpl, OMCID_CFG_AUTO_VEIP);
		v->uni_type = veip ? "veip" : "pptp";
		v->veip_layout = !veip ? NULL : c->xf.prx126 ? "prx126" : "stock";
	} else if (c->tmpl_src == OMCID_SRC_PERSONA) {
		v->uni_type = omcid_prof_shape_uni(v->d);   /* (the module template the base names: the port type it states) */
	}
}

static const char *shape_unread(const struct pview *v, const struct profile_field *f)
{
	const struct omcid_cfg *c = v->c;
	bool ut = str_eq(f->id, "shape.uni_type");
	if (!v->uci || (!ut && !str_eq(f->id, "shape.veip_layout")))
		return NULL;
	if (c->tmpl_src == OMCID_SRC_UCI)
		return "a MIB template is named: this is the template's";
	if (ut)
		return NULL;
	if (v->p->shape_device)
		return "the template in force is the device's own";
	if (c->tmpl_src == OMCID_SRC_PERSONA)
		return "the device names the module's template";
	return v->veip_layout ? NULL : "it applies to the veip port type only";
}

static void view_build(struct pview *v, const struct omcid_cfg *c, const struct omcid_opts *o)
{
	memset(v, 0, sizeof *v);
	v->c = c;
	v->o = o;
	v->p = &c->prof;
	v->uci = c->from_uci;
	v->d = c->prof.base;
	shape_build(v);
	rows_fill(v);
}

/* gpon.onu.<option> of a SCALAR field as the resolve read it; NULL = not a scalar option of the profile */
static const char *opt_text(const struct pview *v, const struct profile_field *f)
{
	static const struct { const char *uci; size_t off; } MAP[] = {
		{ "gpon.onu.vendor_id", offsetof(struct omcid_cfg, vendor_id) },
		{ "gpon.onu.equipment_id", offsetof(struct omcid_cfg, equipment_id) },
		{ "gpon.onu.ont_version", offsetof(struct omcid_cfg, ont_version) },
		{ "gpon.onu.omcid_version", offsetof(struct omcid_cfg, omcid_version) },
		{ "gpon.onu.omcid_version2", offsetof(struct omcid_cfg, omcid_version2) },
		{ "gpon.onu.mib_file", offsetof(struct omcid_cfg, mib_uci) },
		{ "gpon.onu.uni_type", offsetof(struct omcid_cfg, uni_type) },
		{ "gpon.onu.veip_layout", offsetof(struct omcid_cfg, veip_layout) },
		{ "gpon.onu.pon_slot", offsetof(struct omcid_cfg, pon_slot) },
		{ "gpon.onu.ip_hosts", offsetof(struct omcid_cfg, ip_hosts) },
	};
	const struct omcid_cfg *c = v->c;
	if (str_eq(f->uci, "gpon.onu.omcc_version")) {
		if (c->omcc_bad)
			return c->omcc_raw;
		for (int i = 0; c->omcc_src == OMCID_SRC_UCI && i + 1 < c->argc; i++)
			if (str_eq(c->argv[i], "-o"))
				return c->argv[i + 1];
		return NULL;
	}
	for (u32 i = 0; i < ARRAY_LEN(MAP); i++)
		if (str_eq(MAP[i].uci, f->uci))
			return (const char *)c + MAP[i].off;
	return NULL;
}

static const struct pv_row *row_of(const struct pview *v, const struct profile_field *f)
{
	for (u32 i = 0; i < v->nrow; i++)
		if (v->row[i].f == f)
			return &v->row[i];
	return NULL;
}

/* C3: the owner's value of the loop's row `ri` EQUALS what the layers under him give in force — THE CELL LOOP's
 * `same` (omcid_config.c: THE comparison, made there once); an equal value is kept in force and its change is `same` */
static bool row_same(const struct omcid_profile *p, int ri)
{
	return ri >= 0 && p->cell[ri].same == GK_CMP_SAME;
}

static void cell_why(const struct profile_field *f, const char *item, char *out, u32 cap)
{
	static char form[GK_PERSONA_LIST_MAX + 64];
	const char *eq = strchr(item, '=');
	char words[200];
	if (f->common) {
		snprintf(out, cap, "%s is set on the unit itself (What the OLT sees), not in a profile", f->cell);
		return;
	}
	if (!eq || !eq[1]) {
		snprintf(out, cap, "its value is missing");
		return;
	}
	if (strlen(item) > GK_PCELL_ITEM_MAX) {
		snprintf(out, cap, "it is longer than an item holds (%u bytes)", GK_PCELL_ITEM_MAX);
		return;
	}
	if (f->form)
		strlcpy(form, f->form, sizeof form);
	else
		gk_form_spec(gk_row(f->uci), form, sizeof form);
	gk_form_text(form, words, sizeof words);
	snprintf(out, cap, "its value is not %s", words[0] ? words : form);
}

/* what a SET scalar option of the owner's does to the profile in force (the header's "a change's state"); buf = room for a why
 * in the validator's own words (never the value) */
static u8 chg_judge(const struct pview *v, const struct profile_field *f, const char *t, const char **why, char *buf, u32 cap)
{
	const struct omcid_cfg *c = v->c;
	const struct omcid_profile *p = v->p;
	const char *n = f->id, *un = shape_unread(v, f);
	u8 kept = row_same(p, omcid_prof_row(f->id)) ? OMCID_CS_SAME : OMCID_CS_APPLIED;
	*why = NULL;
	if (un) {
		*why = un;
		return OMCID_CS_UNUSED;
	}
	/* the unit's identity texts: THE validator took the text, or refused it (named in its own words; the next layer applies) */
	if (str_eq(n, "vendor_id") || str_eq(n, "equipment_id") || str_eq(n, "ont_version") || str_eq(n, "sw_version_0") ||
	    str_eq(n, "sw_version_1")) {
		static const char *const ROW[OMCID_PL__N] = { "vendor_id", "equipment_id", "ont_version", "sw_version_0", "sw_version_1" };
		u32 w = 0;
		while (w < OMCID_PL__N && !str_eq(ROW[w], n))
			w++;
		if (!p->label_bad[w % OMCID_PL__N])
			return kept;
		gk_refused_words(f->uci, buf, cap);   /* (the validator's words for the form, never the value) */
		*why = buf;
		return OMCID_CS_REFUSED;
	}
	if (str_eq(n, "omcc") && c->omcc_bad) {
		gk_refused_words(f->uci, buf, cap);
		*why = buf;
		return OMCID_CS_REFUSED;
	}
	if (omcid_prof_shape_row(n) >= 0 && !opt_valid(f->uci, t)) {
		gk_refused_words(f->uci, buf, cap);
		*why = buf;
		return OMCID_CS_REFUSED;
	}
	if (c->mib_gone && omcid_prof_shape_row(n) == OMCID_SH_TEMPLATE) {
		*why = OMCID_MIB_GONE_WHY;
		return OMCID_CS_REFUSED;
	}
	if (omcid_prof_shape_row(n) >= 0)
		return p->shape[omcid_prof_shape_row(n)].same == GK_CMP_SAME ? OMCID_CS_SAME : OMCID_CS_APPLIED;
	return kept;
}

typedef void (*chg_fn)(void *u, const struct pv_change *x);
static void changes_walk(const struct pview *v, chg_fn fn, void *u)
{
	for (u32 i = 0; v->uci && i < PROFILE_FIELDS_N; i++) {
		const struct profile_field *f = &PROFILE_FIELDS[i];
		const struct pv_row *r = row_of(v, f);
		struct pv_change x;
		const char *t;
		if (!f->uci || !f->exported || str_eq(f->id, "base"))
			continue;
		memset(&x, 0, sizeof x);
		x.f = f;
		x.uci = f->uci;
		x.n = -1;
		if (!(t = opt_text(v, f)) || !t[0])
			continue;
		x.value = t;
		x.taken = gk_check(f->uci, t, NULL, NULL, NULL, 0) == GK_OK;
		x.state = chg_judge(v, f, t, &x.why, x.why_buf, sizeof x.why_buf);
		if (r) {
			x.from_v = &r->base;
			x.to_v = &r->val;
		}
		fn(u, &x);
	}
	/* the custom profile's cells — one change per item of its `list cell`, in the list's order, each with
	 * the row of its coordinate (none: an item that names no cell of the identity): refused (the validator's words), else the
	 * value in force, `same` where it equals what the layers under the owner give (C3, THE CELL LOOP's `same`: kept all the
	 * same); then the items past the list's most, named once */
	if (v->uci && v->p->profile) {
		const struct omcid_prof_rows *l = &v->p->cells;
		const char *s = v->c->prof_cell;
		static char key[48], item[GK_PCELL_ITEM_MAX + 2];
		struct pv_change x;
		snprintf(key, sizeof key, "gpon.%s.cell", v->c->prof_sec);
		for (u32 k = 0; k < l->n && omcid_profile_item_next(&s, item, sizeof item); k++) {
			const char *eq = strchr(item, '=');
			unsigned cls = 0, inst = 0, attr = 0;
			char coord[24];
			const struct pv_row *r = NULL;
			int ri = -1;
			memset(&x, 0, sizeof x);
			x.uci = key;
			x.n = (int)k;
			x.value = item;
			x.taken = gk_check(key, item, NULL, NULL, NULL, 0) == GK_OK;
			if (eq && (size_t)(eq - item) < sizeof coord) {
				memcpy(coord, item, (size_t)(eq - item));
				coord[eq - item] = 0;
				if (profile_cell_parse(coord, &cls, &inst, &attr))
					x.f = profile_field_cell(cls, inst, attr);
			}
			if (x.f) {
				r = row_of(v, x.f);
				ri = omcid_prof_row(x.f->id);
			}
			x.state = l->state[k];
			if (x.state == OMCID_CS_REFUSED) {
				x.why = omcid_profile_row_why(l->why[k]);
				if (l->why[k] == OMCID_RW_GRAMMAR) {
					if (x.f)
						cell_why(x.f, item, x.why_buf, sizeof x.why_buf);
					else
						snprintf(x.why_buf, sizeof x.why_buf, "it names no cell of the identity (a cell is written "
							 "COORD=VALUE: 257.3, 7.0.5)");
					x.why = x.why_buf;
				}
			} else if (ri >= 0 && v->p->cell[ri].own.store == OMCID_BY_PROFILE && v->p->cell[ri].own.src == k &&
				   row_same(v->p, ri)) {
				x.state = OMCID_CS_SAME;
			}
			if (r) {
				x.from_v = &r->base;
				x.to_v = &r->val;
			}
			fn(u, &x);
		}
		if (l->over) {
			memset(&x, 0, sizeof x);
			x.uci = key;
			x.n = (int)l->n;   /* (the first item past the list's most) */
			x.over = true;
			x.state = OMCID_CS_REFUSED;
			x.why = omcid_profile_row_why(OMCID_RW_TOO_MANY);
			fn(u, &x);
		}
	}
	/* the custom profile's other lists — `list class`, `attr`, `answer`, `policy`, `fact`, in the
	 * registry's order — one change per item, as the resolver judged it: its field the row it changes (a policy item's: its
	 * row's, policy_field), its uci the list's key; then the items past the list's most, named once */
	for (u32 kind = 0; v->uci && v->p->profile && kind < OMNG_PROW__N; kind++) {
		const struct omcid_prof_rows *l = &v->p->rows[kind];
		const char *s = v->c->prof_rows[kind];
		static char key[48];
		struct pv_change x;
		snprintf(key, sizeof key, "gpon.%s.%s", v->c->prof_sec, OMCID_PROF_LIST[kind]);
		memset(&x, 0, sizeof x);
		x.uci = key;
		x.f = profile_field_find(LIST_FIELD[kind]);
		for (u32 k = 0; k < l->n && omcid_profile_item_next(&s, x.item, sizeof x.item); k++) {
			struct omng_prow pr;
			x.f = profile_field_find(LIST_FIELD[kind]);
			if (kind == OMNG_PROW_POLICY && omng_prow_parse(OMNG_PROW_POLICY, x.item, &pr, NULL, 0))
				x.f = profile_field_find(policy_field(pr.word));
			x.n = (int)k;
			x.value = x.item;
			x.taken = gk_check(key, x.item, NULL, NULL, NULL, 0) == GK_OK;
			x.state = l->state[k];
			x.why = omcid_profile_row_why(l->why[k]);
			if (l->why[k] == OMCID_RW_GRAMMAR) {
				(void)omng_prow_parse((enum omng_prow_kind)kind, x.item, NULL, x.why_buf, sizeof x.why_buf);
				x.why = x.why_buf;
			}
			fn(u, &x);
		}
		if (l->over) {
			x.f = profile_field_find(LIST_FIELD[kind]);
			x.n = (int)l->n;   /* (the first item past the list's most) */
			x.value = NULL;
			x.item[0] = 0;
			x.taken = false;
			x.over = true;
			x.state = OMCID_CS_REFUSED;
			x.why = omcid_profile_row_why(OMCID_RW_TOO_MANY);
			fn(u, &x);
		}
	}
}

/* =================================================================================================== THE KEYS */
/* the canonical stream: an item = a tag byte, a 32-bit big-endian length, its bytes */
static void k_item(struct sha256 *h, char tag, const void *p, u32 n)
{
	const u8 hd[5] = { (u8)tag, (u8)(n >> 24), (u8)(n >> 16), (u8)(n >> 8), (u8)n };
	sha256_update(h, hd, sizeof hd);
	if (n)
		sha256_update(h, p, n);
}

static void k_str(struct sha256 *h, char tag, const char *s)
{
	k_item(h, tag, s ? s : "", s ? (u32)strlen(s) : 0u);
}

static void k_u32(struct sha256 *h, char tag, u32 v)
{
	const u8 b[4] = { (u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v };
	k_item(h, tag, b, sizeof b);
}

static void k_ids(struct sha256 *h, char tag, const u16 *a, u32 n)
{
	k_u32(h, tag, n);
	for (u32 i = 0; i < n; i++) {
		const u8 b[2] = { (u8)(a[i] >> 8), (u8)a[i] };
		sha256_update(h, b, sizeof b);
	}
}

/* p states class cls in entries per mode / OLT release (`mode`, `when`) */
static bool variant_class(const struct omcid_persona *p, u16 cls)
{
	for (u32 k = 0; p && k < p->nclasses; k++)
		if (p->classes[k].cls.class_id == cls && (p->classes[k].when || p->classes[k].mode))
			return true;
	return false;
}

/* the name of mode m (1 + its index) of q, "" = none */
static const char *mode_name(const struct omcid_persona *q, u8 m)
{
	return q && m && m <= q->nmodes ? q->modes[m - 1u].name : "";
}

/* q's `identify` rules — stated beside its modes, they make the record the modes are decided on, so
 * they travel with the modes: each rule's request (class, action), its `while` and the vendor it names */
static void k_ident(struct sha256 *h, const struct omcid_persona *q)
{
	for (u8 i = 0; q && i < q->nidentify; i++) {
		const struct omcid_ident_rule *r = &q->identify[i];
		const u8 b[8] = { (u8)(r->cls >> 8), (u8)r->cls, r->action, r->open_only, r->vendor[0], r->vendor[1], r->vendor[2],
				  r->vendor[3] };
		k_item(h, 'D', b, sizeof b);
	}
}

/* mode k (1 + its index) of q — its name and the OLTs that give it (the first mode whose condition holds: every
 * earlier mode's condition too, and the rules that identify the OLT) — into a key under tag */
static void k_mode(struct sha256 *h, char tag, const struct omcid_persona *q, u8 k)
{
	k_str(h, tag, mode_name(q, k));
	for (u8 i = 0; q && i < k && i < q->nmodes; i++) {
		const struct omcid_mode *m = &q->modes[i];
		const u8 b[7] = { m->ident, m->vendor_op, m->vendor[0], m->vendor[1], m->vendor[2], m->vendor[3], 0 };
		k_item(h, 'q', b, sizeof b);
		k_item(h, 'W', (const u8 *)&m->ver, sizeof m->ver);
	}
	k_ident(h, q);
}

/* q's modes (each, as k_mode) into a key */
static void k_modes(struct sha256 *h, const struct omcid_persona *q)
{
	for (u8 i = 0; q && i < q->nmodes; i++)
		k_mode(h, 'Q', q, (u8)(i + 1u));
}

/* a base's ME 7 cells (7.I.5 / 7.I.6), each image's that it states */
/* a model's number cell (an ME's one instance) as its value, else dflt */
static u32 cell_num_or(const struct omcid_persona *d, u16 cls, u8 attr, u32 dflt)
{
	const struct omcid_cell *x = omcid_persona_cell(d, cls, 0, attr);
	return x && x->state == OMCID_CELL_VALUE ? omcid_cell_num(x) : dflt;
}

static void k_swcell(struct sha256 *h, const struct omcid_persona *d)
{
	for (u32 i = 0; d && i < 2u; i++)
		for (u8 a = 5; a <= 6; a++) {
			const struct omcid_cell *x = omcid_persona_cell(d, 7, (u16)i, a);
			if (x && x->state == OMCID_CELL_VALUE)
				k_item(h, (char)((a == 5 ? 'c' : 'x') + i), x->bytes, x->len);
		}
}

static void k_class(struct sha256 *h, const struct omcid_persona *owner, const struct omcid_lib_class *lc)
{
	const struct me_class *c = &lc->cls;
	k_u32(h, 'c', c->class_id);
	k_u32(h, 'n', c->attrs ? c->nattr : 0u);
	for (u8 i = 0; c->attrs && i < c->nattr; i++) {
		const u8 a[4] = { c->attrs[i].number, c->attrs[i].size, c->attrs[i].readable, c->attrs[i].writable };
		k_item(h, 'a', a, sizeof a);
	}
	k_u32(h, 's', c->sbc_mask);
	k_u32(h, 'C', c->actions[OMCI_ACT_CREATE] != NULL);
	k_u32(h, 't', c->tbl ? c->tbl->tbl_mask : 0u);
	k_u32(h, 'm', lc->def_mask);
	if (lc->def)
		k_item(h, 'd', lc->def, OMCID_ME_DATA_MAX);
	k_u32(h, 'w', (u32)lc->wr_on << 16 | lc->wr_off);
	/* the rest of what the OLT is shown of each attribute, and a derived class's appended attributes */
	k_u32(h, 'b', (u32)lc->sbc_on << 16 | lc->sbc_off);
	k_u32(h, 'o', (u32)lc->rd_off << 16 | lc->added);
	k_u32(h, 'r', lc->rd_on);
	k_u32(h, 'p', (u32)lc->absent << 16 | lc->present);
	/* of absent, the attributes the record HOLDS unsupported (their Create place and default stand) — only where
	 * the fact has one, so a fact without them keeps its key */
	if (lc->unsupported)
		k_u32(h, 'H', lc->unsupported);
	/* the attributes only left out of the upload, a PM class and its sources, the OLT release it applies to */
	k_u32(h, 'u', lc->not_uploaded);
	if (lc->svc_tp)   /* the service the class names (only where stated: an entry without one keeps its key) */
		k_u32(h, 'V', (u32)lc->svc_tp << 16 | (u32)lc->svc_vid << 8 | lc->svc_pcp);
	k_u32(h, 'K', lc->unknown);
	k_u32(h, 'P', lc->pm);
	k_item(h, 'S', lc->src, sizeof lc->src);
	if (lc->when)
		k_item(h, 'W', (const u8 *)lc->when, sizeof *lc->when);
	if (lc->mode)   /* the mode it applies in (its owner's: the name and the OLTs that give it) */
		k_mode(h, 'Y', owner, lc->mode);
	for (u8 i = 0; i < lc->nrefuse; i++) {
		const struct omcid_val_refusal *x = &lc->refuse[i];
		k_u32(h, 'R', (u32)x->n << 16 | (u32)x->result << 8);
		if (x->mode)
			k_mode(h, 'z', owner, x->mode);
		k_u32(h, 'l', x->min);
		k_u32(h, 'h', x->max);
	}
	for (u32 i = 0; owner && i < owner->ngets; i++)   /* the values its Get presents in place of the stored bytes */
		if (owner->gets[i].cls == c->class_id) {
			k_u32(h, 'g', (u32)owner->gets[i].attr << 8 | owner->gets[i].len);
			k_item(h, 'G', owner->gets[i].v, sizeof owner->gets[i].v);
		}
}

/* ---- the EFFECTIVE facts of a profile: what the answer rules read, whoever states it (the keys' and the export's view) ---- */
#define EFF_IDS 2048u
static void ids_sort(u16 *a, u32 n)
{
	for (u32 gap = n / 2u; gap; gap /= 2u)
		for (u32 i = gap; i < n; i++) {
			u16 t = a[i];
			u32 j = i;
			for (; j >= gap && a[j - gap] > t; j -= gap)
				a[j] = a[j - gap];
			a[j] = t;
		}
}

static u32 ids_uniq(u16 *a, u32 n)
{
	u32 o = 0;
	ids_sort(a, n);
	for (u32 i = 0; i < n; i++)
		if (!o || a[o - 1] != a[i])
			a[o++] = a[i];
	return o;
}

static u32 ids_add(u16 *a, u32 n, const u16 *more, u32 m)
{
	for (u32 i = 0; i < m && n < EFF_IDS; i++)
		a[n++] = more[i];
	return n;
}

/* the class set in force as omcid_prof_known answers it: *set true = a set is stated — out = the classes the stock ONT HAS;
 * *set false = none — out = the classes it LACKS. Returns the count (ascending) */
static u32 eff_class_set(const struct omcid_profile *p, u16 *out, bool *set)
{
	u32 n = 0, k = 0;
	*set = false;
	for (u32 l = 0; l < p->nlayer; l++)
		*set = *set || w_on(p, OMCID_PF_KNOWN, l);
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		if (*set && w_on(p, OMCID_PF_KNOWN, l))
			n = ids_add(out, n, q->known, q->nknown);
		if (*set && w_on(p, OMCID_PF_SUCCESS, l))
			n = ids_add(out, n, q->success, q->nsuccess);
		if (!*set && w_on(p, OMCID_PF_ABSENT, l))
			n = ids_add(out, n, q->absent, q->nabsent);
	}
	for (u32 i = 0; i < p->ncls && n < EFF_IDS; i++)
		out[n++] = p->cls[i].cls;
	n = ids_uniq(out, n);
	for (u32 i = 0; i < n; i++)
		if (omcid_prof_known(p, out[i]) == *set)
			out[k++] = out[i];
	return k;
}

/* the classes a fact in force or an owner's row names (ascending) */
static u32 eff_class_ids(const struct omcid_profile *p, u16 *out)
{
	u32 n = 0;
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u32 i = 0; i < q->nclasses && n < EFF_IDS; i++)
			if (omcid_prof_in(p, OMCID_PF_CLASSES, l, q->classes[i].evidence))
				out[n++] = q->classes[i].cls.class_id;
	}
	for (u32 i = 0; i < p->nattr && n < EFF_IDS; i++)
		out[n++] = p->attr[i].cls;
	return ids_uniq(out, n);
}

/* the layer document whose entry omcid_prof_lib_class gives for cls (its get_values go with the class), and its layer */
static const struct omcid_persona *class_owner(const struct omcid_profile *p, u16 cls, u32 *layer)
{
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u32 i = 0; i < q->nclasses; i++)
			if (q->classes[i].cls.class_id == cls && omcid_prof_in(p, OMCID_PF_CLASSES, l, q->classes[i].evidence)) {
				if (layer)
					*layer = l;
				return q;
			}
	}
	return NULL;
}

/* the layer document q is the family */
static bool is_family(const struct omcid_persona *q) { return q && q->kind == OMCID_PK_FAMILY; }

/* one fixed answer of the effective list */
struct eff_fixed { u16 cls, inst, mask ; u8 action /* OMCI_ACT_* */, result; bool any_inst,
		   fam_held /* a family's provisional row, in force by the owner's +family.fixed_answers alone */,
		   owner /* the owner's answer row */; };
/* the fixed answers in the order they answer — the owner's rows, then each layer's in force, top down — a row an earlier one
 * shadows (the same class, action, instance and mask) left out. from_stack (may be NULL): the index of the family's first
 * row — every row's count where the profile has no family layer (it read 0 there, and the export of a
 * model naming no family wrote none of the owner's answer rows nor the model's own fixed answers) */
static u32 eff_fixed(const struct omcid_profile *p, struct eff_fixed *out, u32 cap, u32 *from_stack)
{
	u32 n = 0;
	if (from_stack)
		*from_stack = 0xffffffffu;   /* (no family layer yet: capped to n below) */
	for (u32 pass = 0; pass <= p->nlayer; pass++) {
		const struct omcid_persona *q = pass ? omcid_prof_layer(p, pass - 1u) : NULL;
		u32 m = !pass ? p->nanswer : q->nfixed;
		if (pass && is_family(q) && from_stack)
			*from_stack = n;
		for (u32 i = 0; i < m && n < cap; i++) {
			struct eff_fixed f;
			bool dup = false;
			if (pass && !omcid_prof_in(p, OMCID_PF_FIXED, pass - 1u, q->fixed[i].evidence))
				continue;
			if (!pass) {
				f = (struct eff_fixed){ p->answer[i].cls, p->answer[i].inst, p->answer[i].mask,
							omcid_profile_pact(p->answer[i].action), p->answer[i].result,
							p->answer[i].any_inst != 0, false, true };
			} else {
				f = (struct eff_fixed){ q->fixed[i].cls, q->fixed[i].inst, q->fixed[i].mask, q->fixed[i].action,
							q->fixed[i].result, q->fixed[i].any_inst,
							is_family(q) && q->fixed[i].evidence == OMCID_PEV_PROVISIONAL, false };
			}
			for (u32 k = 0; k < n; k++)
				dup = dup || (out[k].cls == f.cls && out[k].action == f.action && out[k].any_inst == f.any_inst &&
					      (f.any_inst || out[k].inst == f.inst) && out[k].mask == f.mask);
			if (!dup)
				out[n++] = f;
		}
	}
	if (from_stack && *from_stack > n)
		*from_stack = n;
	return n;
}

static void k_hex(struct sha256 *h, char out[OMCID_PROFILE_KEY_HEX + 1])
{
	static const char hx[] = "0123456789abcdef";
	u8 d[SHA256_LEN];
	sha256_final(h, d);
	for (u32 i = 0; i < OMCID_PROFILE_KEY_HEX / 2u; i++) {
		out[2 * i] = hx[d[i] >> 4];
		out[2 * i + 1] = hx[d[i] & 15u];
	}
	out[OMCID_PROFILE_KEY_HEX] = 0;
}

/* the digest of ONE fact of a persona's own entry (base.key: every row the library loaded for it) */
static void fact_digest(const struct omcid_persona *p, u8 kind, struct sha256 *h)
{
	switch (kind) {
	case OMCID_PF_POLICY: {
		char it[48];
		for (u32 i = 0; omcid_library_policy_item(&p->policy, i, it, sizeof it); i++)
			if (it[0])
				k_str(h, 'q', it);
		break;
	}
	case OMCID_PF_KNOWN:    k_ids(h, 'k', p->known, p->nknown); break;
	case OMCID_PF_ABSENT:   k_ids(h, 'k', p->absent, p->nabsent); break;
	case OMCID_PF_SUCCESS:  k_ids(h, 'k', p->success, p->nsuccess); break;
	case OMCID_PF_SINK:     k_ids(h, 'k', p->sink, p->nsink); break;
	case OMCID_PF_ME_TYPES: k_ids(h, 'k', p->me_types, p->nme_types); break;
	case OMCID_PF_ROUTER:   k_u32(h, 'r', p->router_cls); break;
	case OMCID_PF_REFUSALS:
		for (u32 i = 0; i < p->nrefusals; i++) {
			k_u32(h, 'c', p->refusals[i].cls);
			k_u32(h, 'a', p->refusals[i].actions);
			k_u32(h, 'r', (u32)(s32)p->refusals[i].result);
		}
		break;
	case OMCID_PF_FIXED:
		for (u32 i = 0; i < p->nfixed; i++) {
			k_u32(h, 'c', (u32)p->fixed[i].cls << 16 | p->fixed[i].inst);
			k_u32(h, 'a', (u32)p->fixed[i].action << 16 | (u32)p->fixed[i].any_inst << 8 | p->fixed[i].result);
			if (p->fixed[i].mask)
				k_u32(h, 'm', p->fixed[i].mask);
		}
		break;
	case OMCID_PF_CLASSES:
		for (u32 i = 0; i < p->nclasses; i++)
			k_class(h, p, &p->classes[i]);
		break;
	case OMCID_PF_EXT_LEN:
		for (u32 i = 0; i < p->next_len; i++) {
			k_u32(h, 'a', p->ext_len[i].actions);
			k_u32(h, 'r', (u32)p->ext_len[i].results << 8 | p->ext_len[i].len);
		}
		break;
	case OMCID_PF_SWIMG:
		for (u32 i = 0; omcid_persona_picture(p) && i < 2u; i++) {
			const u8 f[3] = { omcid_persona_cell(p, 7, (u16)i, 2)->bytes[0], omcid_persona_cell(p, 7, (u16)i, 3)->bytes[0],
					  omcid_persona_cell(p, 7, (u16)i, 4)->bytes[0] };
			k_item(h, 'v', omcid_persona_cell(p, 7, (u16)i, 1)->bytes, 14);
			k_item(h, 'f', f, sizeof f);
		}
		break;
	case OMCID_PF_READINGS:
		for (u32 i = 0; i < p->nreadings; i++)
			k_u32(h, 'r', (u32)p->readings[i].type << 16 | p->readings[i].value);
		break;
	case OMCID_PF_INSTANCES:   /* (the rows document it loaded, by its digest) */
		if (p->inst)
			k_item(h, 'i', p->inst->sha, sizeof p->inst->sha);
		break;
	default:
		break;
	}
}

/* key and model_key are one stream: a label row's items go to key alone */
struct k2 { struct sha256 full, model; };
static void k2_item(struct k2 *k, bool label, char tag, const void *p, u32 n)
{
	k_item(&k->full, tag, p, n);
	if (!label)
		k_item(&k->model, tag, p, n);
}
static void k2_u32(struct k2 *k, char tag, u32 v)
{
	k_u32(&k->full, tag, v);
	k_u32(&k->model, tag, v);
}

/* the fixed answers in the order they answer (their own digest: a change of them is live, omcid_reload.c) */
static void k_fixed(struct sha256 *h, const struct omcid_profile *p)
{
	struct eff_fixed fx[3u * OMNG_PROW_MAX];
	u32 n = eff_fixed(p, fx, (u32)ARRAY_LEN(fx), NULL);
	for (u32 i = 0; i < n; i++) {
		k_u32(h, 'f', (u32)fx[i].cls << 16 | fx[i].inst);
		k_u32(h, 'F', (u32)fx[i].action << 16 | (u32)fx[i].any_inst << 8 | fx[i].result);
		if (fx[i].mask)
			k_u32(h, 'M', fx[i].mask);
	}
}

/* the refusal rows in force in the order they answer — layer by layer, top down, each layer's in its document's order
 * (omcid_prof_refusal's walk; the key hashes them in it) — at most cap. Their number */
#define REF_SEQ_MAX (OMCID_LAYERS_MAX * 256u)   /* (a document's refusals: at most 256, omcid_library.c refusals_of) */
static u32 ref_seq(const struct omcid_profile *p, const struct omcid_refusal_row **out, u32 cap)
{
	u32 n = 0;
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u32 i = 0; i < q->nrefusals && n < cap; i++)
			if (omcid_prof_in(p, OMCID_PF_REFUSALS, l, q->refusals[i].evidence))
				out[n++] = &q->refusals[i];
	}
	return n;
}

/* the other effective answer facts into h */
static void k_facts(struct sha256 *h, const struct omcid_profile *p)
{
	const struct omcid_refusal_row *rs[REF_SEQ_MAX];
	u16 ids[EFF_IDS];
	struct omcid_lib_class tmp;
	const struct omcid_ext_len *xl;
	const struct omcid_persona *d = p->base;
	char it[48];
	u32 n, nx = 0;
	bool set;
	for (u32 i = 0; omcid_library_policy_item(&p->policy, i, it, sizeof it); i++)   /* the policy in force, by its items */
		if (it[0])
			k_str(h, 'q', it);
	n = eff_class_set(p, ids, &set);
	if (set || n)
		k_ids(h, set ? 'K' : 'L', ids, n);
	n = ref_seq(p, rs, REF_SEQ_MAX);
	for (u32 i = 0; i < n; i++) {
		k_u32(h, 'r', rs[i]->cls);
		k_u32(h, 'a', rs[i]->actions);
		k_u32(h, 'R', (u32)(s32)rs[i]->result);
	}
	n = eff_class_ids(p, ids);
	for (u32 i = 0; i < n; i++) {
		const struct omcid_lib_class *lc = omcid_prof_class_fact(p, ids[i], &tmp);
		const struct omcid_persona *owner = class_owner(p, ids[i], NULL);
		if (!lc)
			continue;
		if (lc != &tmp && owner && variant_class(owner, ids[i])) {
			for (u32 k = 0; k < owner->nclasses; k++)
				if (owner->classes[k].cls.class_id == ids[i])
					k_class(h, owner, &owner->classes[k]);
			continue;
		}
		k_class(h, owner, lc);
	}
	xl = omcid_prof_ext_len(p, &nx);
	for (u32 i = 0; xl && i < nx; i++) {
		k_u32(h, 'x', xl[i].actions);
		k_u32(h, 'X', (u32)xl[i].results << 8 | xl[i].len);
	}
	/* the base's shape facts in force */
	if (omcid_prof_model_on(p, OMCID_PF_SINK))
		k_ids(h, 's', d->sink, d->nsink);
	if (omcid_prof_model_on(p, OMCID_PF_ROUTER))
		k_u32(h, 'P', d->router_cls);
	/* (the ME 7 picture's VERSIONS are the two software version rows — the owner's typed version over them is a value, and an
	 * export folds it into the picture: only the picture's state flags are a fact of their own) */
	if (omcid_prof_model_on(p, OMCID_PF_SWIMG))
		for (u32 i = 0; omcid_persona_picture(d) && i < 2u; i++)
			k_u32(h, 'v', (u32)omcid_persona_cell(d, 7, (u16)i, 2)->bytes[0] << 16 |
				      (u32)omcid_persona_cell(d, 7, (u16)i, 3)->bytes[0] << 8 | omcid_persona_cell(d, 7, (u16)i, 4)->bytes[0]);
	k_swcell(h, d);   /* ME 7's cells 7.I.5 / 7.I.6 (what a derived ME 7 presents) */
	for (u8 kind = OMCID_PF_READINGS; kind <= OMCID_PF_ME_TYPES; kind++)
		if (omcid_prof_model_on(p, kind)) {
			k_str(h, 'T', omcid_persona_fact_name(kind));
			fact_digest(d, kind, h);
		}
}

static void keys_build(struct omcid_profile *p, const struct omcid_cfg *c)
{
	static const u8 LEN[OMCID_PL__N] = { 4, 20, 14, 14, 14 };
	const struct omcid_persona *d = p->base;
	u8 tmpl[SHA256_LEN], facts[SHA256_LEN], fixed[SHA256_LEN];
	struct sha256 fh, rr;
	struct pview v;
	struct k2 k;
	view_build(&v, c, NULL);
	if (d && d->mib) {
		struct sha256 h;
		sha256_init(&h);
		sha256_update(&h, d->mib, d->mib_len);
		sha256_final(&h, tmpl);
	}
	sha256_init(&k.full);
	sha256_init(&k.model);
	for (u32 i = 0; i < v.nrow; i++) {
		const struct pv_row *r = &v.row[i];
		bool label = str_eq(r->f->pclass, "label");
		k2_item(&k, label, 'i', r->f->id, (u32)strlen(r->f->id));
		if (!r->val.known)
			k2_item(&k, label, 'M', NULL, 0);   /* the module's own, which the configuration does not hold */
		else if (r->val.nbytes)
			k2_item(&k, label, 'B', r->val.bytes, r->val.nbytes);
		else
			k2_item(&k, label, 'V', r->val.text, (u32)strlen(r->val.text));
	}
	/* the shape: the device's own template by the digest of its text, a template of /etc/mibs by its name; the transforms */
	if (p->shape_device && d && d->mib)
		k2_item(&k, false, 'T', tmpl, sizeof tmpl);
	else
		k2_item(&k, false, 'N', v.tmpl ? v.tmpl : "", v.tmpl ? (u32)strlen(v.tmpl) : 0u);
	k2_u32(&k, 'x', v.prx126);
	k2_u32(&k, 'o', (u32)v.slot);
	k2_u32(&k, 'h', (u32)v.ip_hosts);
	k2_u32(&k, 'A', p->unsupported);
	/* the effective answer facts, hashed once: the fixed answers apart */
	sha256_init(&fh);
	k_facts(&fh, p);
	sha256_final(&fh, facts);
	k2_item(&k, false, 'E', facts, sizeof facts);
	/* the reload plan's key (omcid_reload.c): what of the profile the OLT must re-read to see and no other part of the plan
	 * compares — the base's own template (its text), the answer rule, the answer facts but the fixed answers. (The presented
	 * values, the template's name and the transforms are the plan's own comparisons; the Dying Gasp rule and the fixed
	 * answers apply at once) */
	sha256_init(&rr);
	if (p->shape_device && d && d->mib)
		k_item(&rr, 'T', tmpl, sizeof tmpl);
	k_u32(&rr, 'A', p->unsupported);
	k_item(&rr, 'E', facts, sizeof facts);
	if (d && d->inst) {
		/* the MIB is built from the model's rows IN FORCE — the document and which of its evidence classes
		 * are in force (a switch, an upgrade that holds or applies them) re-register; a model without rows keeps its keys */
		int l = omcid_prof_role(p, OMCID_PK_MODEL);
		u8 on[2] = { (u8)(l >= 0 && omcid_prof_in(p, OMCID_PF_INSTANCES, (u32)l, OMCID_PEV_MODEL)),
			     (u8)(l >= 0 && omcid_prof_in(p, OMCID_PF_INSTANCES, (u32)l, OMCID_PEV_PROVISIONAL)) };
		k_item(&rr, 'i', d->inst->sha, sizeof d->inst->sha);
		k_item(&rr, 'j', on, sizeof on);
		k2_item(&k, false, 'i', d->inst->sha, sizeof d->inst->sha);
		k2_item(&k, false, 'j', on, sizeof on);
	}
	k_hex(&rr, p->rereg_key);
	sha256_init(&fh);
	k_fixed(&fh, p);
	sha256_final(&fh, fixed);
	fh = (struct sha256){ 0 };
	sha256_init(&fh);
	k_item(&fh, 'e', fixed, sizeof fixed);
	k_hex(&fh, p->answer_key);
	k2_u32(&k, 'G', p->dying_gasp);
	k2_item(&k, false, 'e', fixed, sizeof fixed);
	k_hex(&k.full, p->key);
	k_hex(&k.model, p->model_key);
	p->base_key[0] = 0;
	if (d) {
		/* the device entry's own content, whatever is in force (its provisional statements too) */
		struct sha256 h;
		u8 b[20];
		sha256_init(&h);
		for (u32 i = 0; i < OMCID_PL__N; i++)
			if (dev_sample(d, i, b, LEN[i]))
				k_item(&h, (char)('0' + i), b, LEN[i]);
		if (d->mib)
			k_item(&h, 'T', tmpl, sizeof tmpl);
		k_str(&h, 'N', d->module_mib);
		k_str(&h, 'u', d->uni_type);
		k_str(&h, 'y', d->veip_layout);
		k_str(&h, 'o', d->pon_slot);
		k_str(&h, 'h', d->ip_hosts);
		k_str(&h, 'K', d->family_name);
		if (d->leaves)
			k_u32(&h, 'L', d->leaves);
		k_u32(&h, 'O', cell_num_or(d, 257, 2, ~0u));
		k_u32(&h, 'M', cell_num_or(d, 256, 4, ~0u));
		{
			u8 pre[6];
			u32 w = omcid_card_word(d->card);
			omcid_card_preset(w, pre);
			k_u32(&h, 'P', (u32)d->ident_pad << 8 | (d->card_stated ? 1u + w : 0u));
			for (u32 i = 0; d->card_stated && memcmp(pre, d->card, sizeof pre) && i < sizeof d->card; i++)
				k_u32(&h, 'C', d->card[i]);
		}
		k_u32(&h, 'I', d->iop_set ? d->iop_mask : 0u);
		k_u32(&h, 'J', d->iop_set);
		k_u32(&h, 'A', d->unsupported);
		k_u32(&h, 'G', d->dying_gasp);
		k_modes(&h, d);   /* its modes and the modes whose MIB it does not know */
		for (u8 i = 0; i < d->nmib_unknown; i++)
			k_str(&h, 'U', d->mib_unknown[i]);
		k_swcell(&h, d);
		for (u8 kind = 0; kind < OMCID_PF__N; kind++) {
			if (kind == OMCID_PF_INSTANCES && !d->inst)
				continue;
			k_str(&h, 'F', omcid_persona_fact_name(kind));
			fact_digest(d, kind, &h);
		}
		for (u32 i = 0; i < d->nadvice; i++) {
			k_u32(&h, 'a', (u32)d->advice[i].kind << 24 | (u32)d->advice[i].required << 17 | (u32)d->advice[i].tagged << 16 |
			      d->advice[i].num);
			k_str(&h, 't', d->advice[i].text);
		}
		k_hex(&h, p->base_key);
	}
}

/* =================================================================================================== THE DOCUMENT */
/* a presented value's bytes as `hex` (unknown or none: null) */
static void val_hex(const struct omcid_rb_ops *rb, const struct pval *p)
{
	if (p->known && p->nbytes)
		rb->hex(rb->u, "hex", p->bytes, p->nbytes);
	else
		rb->null(rb->u, "hex");
}

static void actions_render(const struct omcid_rb_ops *rb, u32 actions)
{
	rb->array_open(rb->u, "actions");
	for (u32 a = 0; a < 32u; a++)
		if (actions & (1u << a))
			rb->str(rb->u, NULL, omcid_asked_action_name((u8)a));
	rb->array_close(rb->u);
}

#define FACT_ROWS_LISTED 16u   /* the rows of a row table a facts[] entry lists (the document's size) */

/* one entry of persona.facts[]: the fact `kind` of layer l (the rows of evidence ev where it is a row table) */
static void fact_render(const struct omcid_rb_ops *rb, const struct omcid_profile *p, u32 l, u8 kind, u8 ev, u32 n)
{
	const struct omcid_persona *q = omcid_prof_layer(p, l);
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "scope", is_family(q) ? "family" : "model");   /* THE LAYER WORDS */
	rb->str(rb->u, "kind", omcid_persona_fact_name(kind));
	rb->u32(rb->u, "n", n);
	/* `items` where the fact is words or a short list of classes; `rows` where it is a row table (a refusal table, the fixed
	 * answers: at most FACT_ROWS_LISTED of them — n is the count); the full class tables say how many */
	switch (kind) {
	case OMCID_PF_POLICY: {   /* a slot's item "SLOT=WORD", a behaviour its name — in the vocabulary's order */
		char it[48];
		rb->array_open(rb->u, "items");
		for (u32 i = 0; omcid_library_policy_item(&q->policy, i, it, sizeof it); i++)
			if (it[0])
				rb->str(rb->u, NULL, it);
		rb->array_close(rb->u);
		break;
	}
	case OMCID_PF_SUCCESS:
	case OMCID_PF_ABSENT:
	case OMCID_PF_SINK:
	case OMCID_PF_ROUTER:
	case OMCID_PF_CLASSES: {
		const u16 *a = kind == OMCID_PF_SUCCESS ? q->success : kind == OMCID_PF_SINK ? q->sink :
			       kind == OMCID_PF_ABSENT ? q->absent : NULL;
		rb->array_open(rb->u, "items");
		for (u32 i = 0; a && i < n; i++)
			rb->u32(rb->u, NULL, a[i]);
		if (kind == OMCID_PF_ROUTER)
			rb->u32(rb->u, NULL, q->router_cls);
		for (u32 i = 0; kind == OMCID_PF_CLASSES && i < q->nclasses; i++)
			if (class_first(q, i, ev))   /* each class once, at its first entry */
				rb->u32(rb->u, NULL, q->classes[i].cls.class_id);
		rb->array_close(rb->u);
		break;
	}
	default:
		rb->null(rb->u, "items");
		break;
	}
	if (kind == OMCID_PF_REFUSALS) {
		u32 shown = 0;
		rb->array_open(rb->u, "rows");
		for (u32 i = 0; i < q->nrefusals && shown < FACT_ROWS_LISTED; i++) {
			if (q->refusals[i].evidence != ev)
				continue;
			shown++;
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "class", q->refusals[i].cls);
			actions_render(rb, q->refusals[i].actions);
			if (q->refusals[i].result >= 0)
				rb->u32(rb->u, "result", (u32)q->refusals[i].result);
			else
				rb->null(rb->u, "result");
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	} else if (kind == OMCID_PF_FIXED) {
		u32 shown = 0;
		rb->array_open(rb->u, "rows");
		for (u32 i = 0; i < q->nfixed && shown < FACT_ROWS_LISTED; i++) {
			if (q->fixed[i].evidence != ev)
				continue;
			shown++;
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "class", q->fixed[i].cls);
			rb->str(rb->u, "action", omcid_asked_action_name(q->fixed[i].action));
			if (q->fixed[i].any_inst)
				rb->null(rb->u, "instance");
			else
				rb->u32(rb->u, "instance", q->fixed[i].inst);
			if (q->fixed[i].mask)
				rb->u32(rb->u, "mask", q->fixed[i].mask);
			else
				rb->null(rb->u, "mask");
			rb->u32(rb->u, "result", q->fixed[i].result);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	} else {
		rb->null(rb->u, "rows");
	}
	rb->str(rb->u, "evidence", ev_word(ev));
	rb->boolean(rb->u, "applied", omcid_prof_in(p, kind, l, ev));
	omcid_rb_kstr(rb, "why", omcid_profile_why_text(p->why[omcid_prof_slot(l, ev)][kind]));
	/* the owner's `list fact` switch of this layer and kind AS HE WROTE IT (the resolver's fact_sw):
	 * + | - | null */
	{
		u8 sw = p->fact_sw[is_family(q) ? OMNG_PL_FAMILY : OMNG_PL_MODEL][kind];
		omcid_rb_kstr(rb, "switch", sw == 1u ? "+" : sw == 2u ? "-" : NULL);
	}
	rb->table_close(rb->u);
}

/* every statement of every layer, top down (the model's first): one pass a layer, in the kinds' order — a row kind once per
 * evidence grade */
static void facts_render(const struct omcid_rb_ops *rb, const struct omcid_profile *p)
{
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u8 kind = 0; kind < OMCID_PF__N; kind++) {
			if (!stated(q, kind))
				continue;
			if (UNIT[kind].unit != U_ROW) {
				fact_render(rb, p, l, kind, omcid_persona_fact_ev(q, kind), fact_n(q, kind, -1));
				continue;
			}
			for (u8 ev = OMCID_PEV_MODEL; ev <= OMCID_PEV_PROVISIONAL; ev++)
				if (fact_n(q, kind, ev))
					fact_render(rb, p, l, kind, ev, fact_n(q, kind, ev));
		}
	}
}

struct chg_doc { const struct omcid_rb_ops *rb; u32 applied; };
static void chg_render(void *u, const struct pv_change *x)
{
	struct chg_doc *cd = u;
	const struct omcid_rb_ops *rb = cd->rb;
	cd->applied += x->state == OMCID_CS_APPLIED;
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "uci", x->uci);
	if (x->n >= 0)
		rb->u32(rb->u, "n", (u32)x->n);
	else
		rb->null(rb->u, "n");
	rb->str(rb->u, "class", x->f && x->f->report ? x->f->report : "personal");
	omcid_rb_kstr(rb, "value", x->taken ? x->value : NULL);
	omcid_rb_kstr(rb, "field", x->f ? x->f->id : NULL);
	rb->str(rb->u, "state", ST_W[x->state]);
	omcid_rb_kstr(rb, "why", x->why);
	rb->table_close(rb->u);
}

void omcid_profile_owner_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o)
{
	struct pview v;
	struct chg_doc cd = { rb, 0 };
	view_build(&v, c, o);
	rb->table_open(rb->u, "owner");
	rb->array_open(rb->u, "changes");
	changes_walk(&v, chg_render, &cd);
	rb->array_close(rb->u);
	rb->u32(rb->u, "changes_n", cd.applied);
	rb->table_close(rb->u);
}

/* the log's line per refused option of the owner's and per refused item of the custom profile (omcid_config.c omcid_cfg_log):
 * an option named by itself, an item by its list and its place, each with the validator's words — the same words
 * owner.changes[] gives, never the text (a text the validator did not take is printed nowhere). A refused option omcid_cfg_log
 * already names on a line of its own, with what runs instead (the template, the PON slot, the IP hosts, the OMCC version: its
 * flag of the resolve), is not said a second time */
struct chg_say { const struct omcid_cfg *c; omcid_cfg_say_fn say; void *user; };
static bool own_line(const struct omcid_cfg *c, const char *uci)
{
	return ((c->mib_bad || c->mib_gone) && str_eq(uci, "gpon.onu.mib_file")) || (c->slot_bad && str_eq(uci, "gpon.onu.pon_slot")) ||
	       (c->ip_hosts_bad && str_eq(uci, "gpon.onu.ip_hosts")) || (c->omcc_bad && str_eq(uci, "gpon.onu.omcc_version"));
}

static void chg_log(void *u, const struct pv_change *x)
{
	const struct chg_say *cs = u;
	char l[256];
	if (x->state != OMCID_CS_REFUSED)
		return;
	if (x->n < 0) {
		if (own_line(cs->c, x->uci))
			return;
		snprintf(l, sizeof l, "[omcid] %s is refused: %s", x->uci, x->why ? x->why : "");
	} else if (x->over)
		snprintf(l, sizeof l, "[omcid] %s: there are more items than the list holds: item %d and those after it are not used",
			 x->uci, x->n);
	else
		snprintf(l, sizeof l, "[omcid] %s: item %d is refused: %s", x->uci, x->n, x->why ? x->why : "");
	cs->say(cs->user, l);
}

void omcid_profile_refusals_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user)
{
	struct pview v;
	struct chg_say cs = { c, say, user };
	view_build(&v, c, NULL);
	changes_walk(&v, chg_log, &cs);
}

static void advice_render(const struct omcid_rb_ops *rb, const struct omcid_router_advice *a, bool grade)
{
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "kind", omcid_persona_advice_name(a->kind));
	switch (a->kind) {
	case OMCID_RA_WAN_VLAN:
		rb->u32(rb->u, "vid", a->num);
		rb->boolean(rb->u, "tagged", a->tagged);
		break;
	case OMCID_RA_WAN_PROTO:
		rb->str(rb->u, "proto", a->text);
		break;
	case OMCID_RA_DHCP_VENDOR_CLASS:
		rb->str(rb->u, "text", a->text);
		break;
	case OMCID_RA_DHCP_CLIENT_ID:
		rb->str(rb->u, "form", a->text);
		break;
	case OMCID_RA_IGMP_VERSION:
		rb->u32(rb->u, "v", a->num);
		break;
	case OMCID_RA_MTU:
		rb->u32(rb->u, "bytes", a->num);
		break;
	default:
		break;
	}
	rb->boolean(rb->u, "required", a->required);
	if (grade) {
		rb->str(rb->u, "evidence", ev_word(a->evidence));
		rb->u32(rb->u, "lines", a->lines);
	}
	rb->table_close(rb->u);
}

/* what a model document holds of the stock ONT's own instances — rows, a text, or nothing known (the
 * picker's and the status's one word) */
static const char *inst_known(const struct omcid_persona *d)
{
	return d->rows_named ? "rows" : d->mib ? "text" : "no";
}

static void instances_render(const struct omcid_rb_ops *rb, const struct omcid_profile *p)
{
	const struct omcid_persona *d = p->base;
	int l = omcid_prof_role(p, OMCID_PK_MODEL);
	bool on = false, held = false;
	if (!d || l < 0) {
		rb->null(rb->u, "instances");
		return;
	}
	for (u32 cls = 0; cls < 2u; cls++) {
		u32 slot = (u32)l * 2u + cls;
		if (!stated_ev(d, OMCID_PF_INSTANCES, cls))
			continue;
		on = on || omcid_prof_on(p, OMCID_PF_INSTANCES, slot);
		held = held || p->why[slot][OMCID_PF_INSTANCES] == OMCID_PW_PROVISIONAL;
	}
	rb->table_open(rb->u, "instances");
	rb->str(rb->u, "source", on || p->shape_device ? "oem" : "module");
	rb->str(rb->u, "known", inst_known(d));
	rb->boolean(rb->u, "held", held);
	omcid_rb_kstr(rb, "words", d->inst ? d->inst->words : NULL);
	rb->u32(rb->u, "value_unknown", d->inst ? d->inst->value_unknown : 0);
	rb->table_close(rb->u);
}

/* =================================================================================================== persona.cells[] */
static const char *const CELL_FROM[] = { "unit", "profile", "model", "family", "module", "line" };
#define CELL_FROM_W(b) CELL_FROM[(u32)(b) % ARRAY_LEN(CELL_FROM)]
const char *omcid_prof_from_word(u8 from) { return CELL_FROM_W(from); }
static const char *const CELL_STATE[] = { "value", "per unit", "not known" };              /* OMCID_CELL_* */
/* a cell row's form (gk_cell_form) — ONE buffer for the two renderers that read it, persona.cells[] and library.json's cells[]
 * (each fills it and reads it before it returns; neither calls the other) */
static char g_cell_form[GK_PERSONA_LIST_MAX + 64];
/* (the port type where the base's own MIB text states none: what the model says of the row) */
#define CELL_UNI_NOT_KNOWN "The model's own MIB layout states no port type: the layout itself decides."

/* a value of an attribute row in the row's form, from its bytes: an identity text in its grammar (omng_ident_render), a hex
 * cell as its digits, a number in decimal (big-endian) */
static void cv_text(const char *form, const u8 *b, u32 n, char *out, u32 cap)
{
	u32 v = 0;
	out[0] = 0;
	if (n > OMCID_PROF_CELL_MAX)
		n = OMCID_PROF_CELL_MAX;
	if (!strncmp(form, "ident:", 6)) {
		char t[4u * OMCID_PROF_CELL_MAX + 1u];
		(void)omng_ident_render(b, n, t);
		strlcpy(out, t, cap);
		return;
	}
	if (!strncmp(form, "hex:", 4)) {
		for (u32 k = 0; k < n && 2u * k + 2u < cap; k++)
			snprintf(out + 2u * k, 3, "%02x", b[k]);
		return;
	}
	for (u32 k = 0; k < n && k < 4u; k++)
		v = v << 8 | b[k];
	snprintf(out, cap, "%u", (unsigned)v);
}

static void cv_hex(const struct omcid_rb_ops *rb, const struct pview *v, int w, const struct omcid_cell *x, const char *form,
		   const u8 *b, u32 n)
{
	u8 pad[OMCID_PROF_CELL_MAX];
	unsigned fw = 0;
	if (!b || !n) {
		rb->null(rb->u, "hex");
		return;
	}
	if (n > OMCID_PROF_CELL_MAX)
		n = OMCID_PROF_CELL_MAX;
	if (w >= 0) {
		b = omcid_cfg_label_bytes(v->p, w, x, b, &n, pad);
		rb->hex(rb->u, "hex", b, n);
	} else if (!strncmp(form, "ident:", 6) && sscanf(form + 6, "%u", &fw) == 1 && fw && fw <= OMCID_PROF_CELL_MAX && n <= fw) {
		memset(pad, 0, sizeof pad);
		memcpy(pad, b, n);
		rb->hex(rb->u, "hex", pad, fw);
	} else {
		rb->hex(rb->u, "hex", b, n);
	}
}

/* an attribute row's `value` from its bytes (none: null) */
static void cv_text_of(const struct omcid_rb_ops *rb, const char *form, const u8 *b, u32 n)
{
	char t[4u * OMCID_PROF_CELL_MAX + 1u];
	if (!b || !n) {
		rb->null(rb->u, "value");
		return;
	}
	cv_text(form, b, n, t, sizeof t);
	rb->str(rb->u, "value", t);
}

/* an attribute row's `value` and `hex` from its bytes (none: both null); w, x: cv_hex's */
static void cv_value(const struct omcid_rb_ops *rb, const struct pview *v, int w, const struct omcid_cell *x, const char *form,
		     const u8 *b, u32 n)
{
	cv_text_of(rb, form, b, n);
	cv_hex(rb, v, w, x, form, b, n);
}

/* a row that is no attribute (a shape or a policy row): `value` its text (NULL: null), `hex` null */
static void cv_word(const struct omcid_rb_ops *rb, const char *t)
{
	omcid_rb_kstr(rb, "value", t);
	rb->null(rb->u, "hex");
}

/* the owner's text of a value row's statement, TAKEN (store unit: the option of row own.src — image 1 may hold image 0's, R3;
 * store profile: the VALUE of item own.src of the custom profile's `list cell`) into out; false = none */
static bool cell_own_text(const struct pview *v, const struct omcid_prof_own *o, char *out, u32 cap)
{
	out[0] = 0;
	if (!v->uci || !o->taken)
		return false;
	if (o->store == OMCID_BY_UNIT) {
		const struct profile_field *g = omcid_prof_row_field(o->src);
		const char *t = g ? opt_text(v, g) : NULL;
		if (t)
			strlcpy(out, t, cap);
	} else if (o->store == OMCID_BY_PROFILE) {
		const char *s = v->c->prof_cell;
		char item[GK_PCELL_ITEM_MAX + 2];
		for (u32 n = 0; omcid_profile_item_next(&s, item, sizeof item); n++)
			if (n == o->src) {
				const char *eq = strchr(item, '=');
				if (eq)
					strlcpy(out, eq + 1, cap);
				break;
			}
	}
	return out[0] != 0;
}

static void cell_same(const struct omcid_rb_ops *rb, u8 same)
{
	if (same == GK_CMP_NONE)
		rb->null(rb->u, "same");
	else
		rb->boolean(rb->u, "same", same == GK_CMP_SAME);
}

/* the `model` half's head and tail: its class, then (after value / hex) state, source, words, inferred */
static void model_open(const struct omcid_rb_ops *rb, const char *cls)
{
	rb->table_open(rb->u, "model");
	rb->str(rb->u, "class", cls);
}
static void model_close(const struct omcid_rb_ops *rb, u8 state, u8 source, const char *words, const char *inferred)
{
	rb->str(rb->u, "state", CELL_STATE[state % 3u]);
	rb->str(rb->u, "source", CELL_FROM_W(source));
	omcid_rb_kstr(rb, "words", words);
	omcid_rb_kstr(rb, "inferred", inferred);
	rb->table_close(rb->u);
}

/* an ATTRIBUTE row: THE CELL LOOP's row i (its halves, `same`, what is in force) and what the module runs (rows_fill's `runs`) */
static void cell_attr(const struct omcid_rb_ops *rb, const struct pview *v, u32 i)
{
	char *const form = g_cell_form;
	const u32 fcap = (u32)sizeof g_cell_form;
	const struct profile_field *f = omcid_prof_row_field(i);
	const struct omcid_prof_cell *r = &v->p->cell[i];
	const struct omcid_cell *u = r->under;
	bool uv = u && u->state == OMCID_CELL_VALUE;
	char ot[GK_PCELL_ITEM_MAX + 2];
	u8 mb[OMCID_PROF_CELL_MAX], mn = 0;
	const u8 *ib;
	u32 in;
	bool own = cell_own_text(v, &r->own, ot, sizeof ot);
	/* the module's own value, where the configuration knows it — the OMCC version's 160 (the loop compares with it too) */
	bool mod = !uv && str_eq(f->id, "omcc") && omcid_prof_value(f, OMCID_OMCC_DEFAULT_TEXT, mb, &mn);
	/* a LABEL row: every hex its bytes as laid for the OLT — the model's and the owner's laid by the engine's one
	 * rule (cv_hex), what is in force the identity in force itself */
	const int w = omcid_cfg_label_row(f->id);
	if (!gk_cell_form(f->cell, form, fcap, NULL))
		form[0] = 0;
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "id", f->id);
	model_open(rb, f->report);
	if (uv)
		cv_value(rb, v, w, u, form, u->bytes, u->len);
	else
		cv_value(rb, v, -1, NULL, form, mod ? mb : NULL, mod ? mn : 0u);
	model_close(rb, u ? u->state : (u8)OMCID_CELL_VALUE, u ? r->under_from : (u8)OMCID_BY_MODULE,
		    u ? (uv ? NULL : u->words) : f->module, uv ? u->words : NULL);
	if (own) {
		rb->table_open(rb->u, "owner");
		rb->str(rb->u, "class", f->report);
		rb->str(rb->u, "value", ot);
		cv_hex(rb, v, w, NULL, form, r->own.bytes, r->own.len);
		rb->str(rb->u, "store", CELL_FROM_W(r->own.store));
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "owner");
	}
	rb->table_open(rb->u, "in_force");
	rb->str(rb->u, "class", f->report);
	if (str_eq(f->id, "omcc")) {
		omcid_rb_kstr(rb, "value", v->row[i].val.known && v->row[i].val.text[0] ? v->row[i].val.text : NULL);
		ib = NULL, in = 0;
	} else if (OMCID_BY_OWNERS(r->from) && own) {
		rb->str(rb->u, "value", ot);
		ib = r->own.bytes, in = r->own.len;
	} else if (r->cell && r->cell->state == OMCID_CELL_VALUE) {
		ib = r->cell->bytes, in = r->cell->len;
		cv_text_of(rb, form, ib, in);
	} else {
		ib = r->from == OMCID_BY_MODULE && mod ? mb : NULL, in = r->from == OMCID_BY_MODULE && mod ? mn : 0u;
		cv_text_of(rb, form, ib, in);
	}
	if (w >= 0 || str_eq(f->id, "omcc"))   /* (a label or the OMCC version in force: the bytes the identity in force presents —
						 * rows_fill's, ident_resolve laid them; null where only the running module knows them) */
		val_hex(rb, &v->row[i].val);
	else
		cv_hex(rb, v, -1, NULL, form, ib, in);
	rb->str(rb->u, "from", CELL_FROM_W(r->from));
	rb->table_close(rb->u);
	cell_same(rb, r->same);
	omcid_rb_kstr(rb, "runs", v->row[i].runs);
	rb->table_close(rb->u);
}

/* a SHAPE row: THE SHAPE STEP's row i (omcid_config.c: its halves and `same`), in force the shape the step decided (shape_build's
 * view — the owner's value where his statement is the one read: his text as he wrote it) */
static void cell_shape(const struct omcid_rb_ops *rb, const struct pview *v, u32 i)
{
	const struct profile_field *f = omcid_prof_shape_field(i);
	const struct omcid_prof_shape *s = &v->p->shape[i];
	char ot[sizeof v->c->mib_uci], num[12];
	const char *in = NULL;
	bool own = v->uci && s->own.taken;
	ot[0] = 0;
	if (own && i == OMCID_SH_TEMPLATE)
		strlcpy(ot, v->c->mib_uci, sizeof ot);
	else if (own) {
		memcpy(ot, s->own.bytes, s->own.len);
		ot[s->own.len] = 0;
	}
	own = own && ot[0];
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "id", f->id);
	model_open(rb, f->report);
	cv_word(rb, s->under);
	/* (no value under him: the template's own value — the module's, in the table's words — or a base whose own text states no
	 * port type) */
	model_close(rb, s->under || s->under_from == OMCID_BY_MODULE ? (u8)OMCID_CELL_VALUE : (u8)OMCID_CELL_NOT_KNOWN, s->under_from,
		    s->under_from == OMCID_BY_MODULE ? f->module : s->under ? NULL : CELL_UNI_NOT_KNOWN, NULL);
	if (own) {
		rb->table_open(rb->u, "owner");
		rb->str(rb->u, "class", f->report);
		cv_word(rb, ot);
		rb->str(rb->u, "store", CELL_FROM_W(s->own.store));
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "owner");
	}
	if (own && s->from == OMCID_BY_UNIT && !shape_unread(v, f)) {
		in = ot;
	} else {
		switch (i) {
		case OMCID_SH_TEMPLATE:   /* (a name THE validator refuses is in force, never quoted) */
			in = s->from == OMCID_BY_UNIT && v->uci && !s->own.taken ? NULL : v->tmpl;
			break;
		case OMCID_SH_UNI_TYPE:
			in = v->uni_type;
			break;
		case OMCID_SH_VEIP_LAYOUT:
			in = v->veip_layout;
			break;
		default: {
			int n = i == OMCID_SH_PON_SLOT ? v->slot : v->ip_hosts;
			snprintf(num, sizeof num, "%d", n);
			in = n >= 0 ? num : NULL;
			break;
		}
		}
	}
	rb->table_open(rb->u, "in_force");
	rb->str(rb->u, "class", f->report);
	cv_word(rb, in);
	rb->str(rb->u, "from", CELL_FROM_W(s->from));
	rb->table_close(rb->u);
	cell_same(rb, own ? s->same : (u8)GK_CMP_NONE);
	rb->null(rb->u, "runs");
	rb->table_close(rb->u);
}

/* the word of PROFILE_POLICY row r for value index w (a row with a form: the number w) into out */
static const char *pol_text(u32 r, u32 w, char *out, u32 cap)
{
	if (!PROFILE_POLICY[r].words)
		snprintf(out, cap, "%u", (unsigned)w);
	else if (!profile_list_item(PROFILE_POLICY[r].words, w, out, cap))
		out[0] = 0;
	return out;
}

/* the layer word of the layer policy_slot names (the layers' policy before the owner's items), else the module's */
static u8 pol_layer(const struct omcid_profile *p)
{
	return p->policy_slot >= OMCID_SLOTS ? (u8)OMCID_BY_MODULE :
	       is_family(omcid_prof_layer(p, p->policy_slot / 2u)) ? (u8)OMCID_BY_FAMILY : (u8)OMCID_BY_MODEL;
}

/* a POLICY row: PROFILE_POLICY row r — what the layers give, kept before the owner's items (under: the slots and behaviours of
 * the layer policy_slot names, `unsupported` and the Dying Gasp rule with who states each; the two settings: their loop rows),
 * his item (pol_set) and its judgment (rows[OMNG_PROW_POLICY]: `same` = judged the same), what is in force */
static void cell_policy(const struct omcid_rb_ops *rb, const struct pview *v, u32 r)
{
	const struct omcid_profile *p = v->p;
	const struct omcid_persona *d = p->base;
	const struct profile_policy *pp = &PROFILE_POLICY[r];
	char uw[24], ow[24], iw[24], ml[200];
	u32 um = 0, im = 0;
	u8 ufrom = OMCID_BY_MODULE, ifrom;
	bool own = v->uci && (p->pol_set >> r & 1u);
	if (r < PP_SLOT_N) {
		um = p->under.policy.slot[r];
		ufrom = um ? pol_layer(p) : (u8)OMCID_BY_MODULE;
		im = p->policy.slot[r];
	} else if (r == PP_UNSUPPORTED) {
		/* (its words' order: default | refuse | success — omcid_library_unsup_of) */
		for (um = 0; um < 3u && omcid_library_unsup_of(um) != p->under.unsupported; um++)
			;
		for (im = 0; im < 3u && omcid_library_unsup_of(im) != p->unsupported; im++)
			;
		ufrom = p->under.unsupported_from;
	} else if (r >= PP_BEH0 && r < PP_BEH0 + PP_BEH_N) {
		um = p->under.policy.behaviours >> (r - PP_BEH0) & 1u;
		ufrom = um ? pol_layer(p) : (u8)OMCID_BY_MODULE;
		im = p->policy.behaviours >> (r - PP_BEH0) & 1u;
	} else if (r == PP_DYING_GASP) {
		um = p->under.dying_gasp ? 0u : 1u;   /* (its words: on | off) */
		im = p->dying_gasp ? 0u : 1u;
		ufrom = p->under.dying_gasp_by;
	} else {   /* the two settings: THE CELL LOOP's rows (their model member, the layer under_from names) */
		const struct omcid_prof_cell *c = &p->cell[omcid_prof_row(pp->name)];
		ufrom = c->under_from;
		um = ufrom != OMCID_BY_MODEL || !d ? 0u : r == PP_CARD_IDENTITY ? (d->card_stated ? omcid_card_word(d->card) : 0u) : d->iop_mask;
		im = own ? (pp->words ? p->pol_pick[r] : p->pol_num) : um;
	}
	ifrom = own ? (u8)OMCID_BY_PROFILE : ufrom;
	if (r == PP_UNSUPPORTED)
		ifrom = p->unsupported_from;
	else if (r == PP_DYING_GASP)
		ifrom = p->dying_gasp_by;
	(void)pol_text(r, um, uw, sizeof uw);
	(void)pol_text(r, im, iw, sizeof iw);
	if (own)
		(void)pol_text(r, pp->words ? p->pol_pick[r] : p->pol_num, ow, sizeof ow);
	/* the module's own value in words: its word's label (a row with a form: none) */
	if (!pp->labels || !profile_list_item(pp->labels, um, ml, sizeof ml))
		ml[0] = 0;
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "id", pp->name);
	model_open(rb, "diagnostic");
	cv_word(rb, uw);
	model_close(rb, OMCID_CELL_VALUE, ufrom, ufrom == OMCID_BY_MODULE && ml[0] ? ml : NULL, NULL);
	if (own) {
		rb->table_open(rb->u, "owner");
		rb->str(rb->u, "class", "diagnostic");
		cv_word(rb, ow);
		rb->str(rb->u, "store", CELL_FROM_W(OMCID_BY_PROFILE));
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "owner");
	}
	rb->table_open(rb->u, "in_force");
	rb->str(rb->u, "class", "diagnostic");
	cv_word(rb, own && OMCID_BY_OWNERS(ifrom) ? ow : iw);
	rb->str(rb->u, "from", CELL_FROM_W(ifrom));
	rb->table_close(rb->u);
	cell_same(rb, !own ? (u8)GK_CMP_NONE : p->rows[OMNG_PROW_POLICY].state[p->pol_item[r]] == OMCID_CS_SAME ?
		  (u8)GK_CMP_SAME : (u8)GK_CMP_DIFFERS);
	rb->null(rb->u, "runs");
	rb->table_close(rb->u);
}

/* persona.cells[]: the attribute rows (THE CELL LOOP's rows with a coordinate), the shape rows, the policy rows */
static void cells_render(const struct omcid_rb_ops *rb, const struct pview *v)
{
	const struct profile_field *f;
	rb->array_open(rb->u, "cells");
	for (u32 i = 0; (f = omcid_prof_row_field(i)); i++)
		if (f->cell)
			cell_attr(rb, v, i);
	for (u32 i = 0; i < OMCID_SH__N; i++)
		cell_shape(rb, v, i);
	for (u32 r = 0; r < PP__N; r++)
		cell_policy(rb, v, r);
	rb->array_close(rb->u);
}

void omcid_profile_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o)
{
	omcid_profile_render_ex(rb, c, o, NULL);
}

static bool g_all_held;
void omcid_profile_test_all_held(bool on)
{
	g_all_held = on;
}

/* the OLT has set up (or reads back) an ME of class cls: the live MIB holds one, or the default policy stored one */
static bool class_held(const struct mib *mib, u16 cls)
{
	return g_all_held || (mib && mib_me_next((struct mib *)mib, cls, NULL)) || omcid_accept_class_held(cls);
}

static const struct omcid_persona *fid_device(const struct omcid_persona *d, const struct omcid_library *lib);
static void fid_render(const struct omcid_rb_ops *rb, const struct omcid_persona *fd);
void omcid_profile_render_ex(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
			     const struct mib *mib)
{
	static const char *const BASE_BY[] = { "none", "identity", "owner" };
	static const char *const FAM_BY[] = { "model", "serial" };   /* OMCID_FAM_MODEL / _SERIAL (no family: null) */
	const struct omcid_profile *p = &c->prof;
	const struct omcid_persona *d = p->base, *s = p->family;
	const struct omcid_library *lib = c->from_uci ? c->lib : omcid_library_current();
	struct pview v;
	view_build(&v, c, o);
	rb->table_open(rb->u, "persona");
	rb->u32(rb->u, "v", OMCID_PROFILE_DOC_V);
	rb->str(rb->u, "key", p->key);               /* (personal: it covers the label values) */
	rb->str(rb->u, "model_key", p->model_key);
	omcid_rb_kstr(rb, "name", d ? d->name : NULL);
	omcid_rb_kstr(rb, "label", d ? d->label : NULL);
	omcid_rb_kstr(rb, "oem", d ? d->oem : NULL);
	rb->table_open(rb->u, "base");
	rb->str(rb->u, "by", BASE_BY[p->base_by % 3u]);
	rb->boolean(rb->u, "local", d && d->local);
	omcid_rb_kstr(rb, "key", p->base_key);
	if (p->build_why) {
		static const char *const WHY[] = { "none", "owner", "olt", "default" };
		rb->table_open(rb->u, "build");
		rb->str(rb->u, "presented", p->build_presented);   /* (personal: an image version, as sw_version) */
		rb->str(rb->u, "shape_of", p->build_shape);
		rb->str(rb->u, "why", WHY[p->build_why % 4u]);
		rb->boolean(rb->u, "held", p->build_held);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "build");
	}
	/* THE PADDING the label texts are laid with — a model member (how its label texts are laid, neither a value the
	 * OLT reads nor a policy word), so here beside the model's own: the one predicate THE LAYING reads (omcid_config.c
	 * omcid_cfg_pad_space: the model's ident_pad in force; nul with no model or none stated); always rendered, diagnostic */
	rb->str(rb->u, "ident_pad", omcid_cfg_pad_space(p) ? "space" : "nul");
	rb->table_open(rb->u, "option");
	omcid_rb_kstr(rb, "value", v.uci && !(p->base_bad && p->base_why == OMCID_BB_NAME) ? c->persona_opt : NULL);
	rb->boolean(rb->u, "rejected", v.uci && p->base_bad);
	rb->table_close(rb->u);
	/* the device chosen whose OEM table document did not load — no device is in force, and why */
	if (p->table_dev) {
		rb->table_open(rb->u, "table");
		rb->str(rb->u, "device", p->table_dev);
		rb->str(rb->u, "error", p->table_why);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "table");
	}
	if (v.uci && p->matched) {
		rb->table_open(rb->u, "matched");   /* (personal: the configured identity's vendor id and equipment id prefix) */
		rb->str(rb->u, "device", p->matched->name);
		omcid_rb_kstr(rb, "label", p->matched->label);
		omcid_rb_kstr(rb, "vendor_id", p->matched_id ? p->matched_id->vendor : NULL);
		omcid_rb_kstr(rb, "equipment_id_prefix", p->matched_id ? p->matched_id->equip : NULL);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "matched");
	}
	if (v.uci && p->idmatch >= 0)
		rb->boolean(rb->u, "identity_match", p->idmatch == 1);
	else
		rb->null(rb->u, "identity_match");
	instances_render(rb, p);
	if (v.uci && p->profile) {
		char key[48];
		rb->table_open(rb->u, "profile");
		rb->str(rb->u, "name", c->prof_sec);
		snprintf(key, sizeof key, "gpon.%s.label", c->prof_sec);
		omcid_rb_kstr(rb, "label", c->prof_label[0] && gk_check(key, c->prof_label, NULL, NULL, NULL, 0) == GK_OK ?
			      c->prof_label : NULL);
		snprintf(key, sizeof key, "gpon.%s.base", c->prof_sec);
		omcid_rb_kstr(rb, "base", c->prof_base[0] && gk_check(key, c->prof_base, NULL, NULL, NULL, 0) == GK_OK ?
			      c->prof_base : NULL);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "profile");
	}
	rb->table_close(rb->u);
	/* the maker code of the serial in use — R2's INPUT, the unit's: shown whether or not a family names
	 * it (null = no serial read), as base.matched shows R1's */
	omcid_rb_kstr(rb, "serial_maker_code", v.uci ? c->serial_prefix : NULL);
	/* THE FAMILY LAYER — the model's own, else the one the unit's serial names (by); null = no family layer. Its `answers` is the
	 * family's described character, shown, never a rule — in its own words */
	if (s) {
		rb->table_open(rb->u, "family");
		omcid_rb_kstr(rb, "name", s->name);
		omcid_rb_kstr(rb, "label", s->label);
		omcid_rb_kstr(rb, "maker", s->maker);
		omcid_rb_kstr(rb, "software", s->software);
		rb->str(rb->u, "by", FAM_BY[p->family_by == OMCID_FAM_MODEL ? 0 : 1]);
		omcid_rb_kstr(rb, "answers", s->answers_ev >= 0 ? omcid_library_answers_word(s->answers) : NULL);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "family");
	}
	rb->table_open(rb->u, "evidence");
	omcid_rb_kstr(rb, "match", d ? ev_word(d->evidence) : NULL);
	rb->u32(rb->u, "lines", d ? d->nlines : 0u);
	evfrom_render(rb, "from", d);
	if (d && d->pif) {
		rb->table_open(rb->u, "provisional_in_force");
		rb->str(rb->u, "by", "owner");
		omcid_rb_kstr(rb, "date", d->pif_date);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "provisional_in_force");
	}
	rb->table_close(rb->u);
	fid_render(rb, fid_device(d, lib));
	cells_render(rb, &v);
	/* the mode in force of the base (else of the stack) and the OLT the module keeps; null = no persona
	 * in force states modes (omcid_olt.h) */
	omcid_olt_mode_render(rb, "mode", p);
	rb->array_open(rb->u, "facts");
	facts_render(rb, p);
	rb->array_close(rb->u);
	/* what the router must do outside OMCI: the base's advice, shown — the module applies none of it */
	rb->array_open(rb->u, "router_advice");
	for (u32 i = 0; d && i < d->nadvice; i++)
		advice_render(rb, &d->advice[i], true);
	rb->array_close(rb->u);
	/* the library this configuration was resolved with, and every file of the owner's local profiles it read
	 * or refused (omcid_library.h). The devices and stacks themselves are the library document's (library.json) */
	rb->table_open(rb->u, "library");
	rb->str(rb->u, "file", OMCID_LIB_SHIPPED);
	rb->boolean(rb->u, "loaded", lib && lib->loaded);
	omcid_rb_kstr(rb, "error", lib ? lib->error : NULL);
	rb->u32(rb->u, "devices", lib ? lib->ndev : 0u);
	rb->u32(rb->u, "stacks", lib ? lib->n - lib->ndev : 0u);
	rb->array_open(rb->u, "local");
	for (u32 i = 0; lib && i < lib->nlocal; i++) {
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "file", lib->local[i].file);
		omcid_rb_kstr(rb, "name", lib->local[i].name);
		rb->boolean(rb->u, "loaded", lib->local[i].loaded);
		omcid_rb_kstr(rb, "error", lib->local[i].error);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->table_close(rb->u);
	/* what the OLT HAS set up (an ME the live MIB holds, or a request the default policy stored) and the module never
	 * delivers (stored only): a template device's sinks (while its template is the shape) and its own classes */
	rb->array_open(rb->u, "not_delivered");
	for (u32 i = 0; d && d->mib && omcid_prof_model_on(p, OMCID_PF_SINK) && i < d->nsink; i++) {
		const struct omcid_model_class *mc = omcid_model_find(d->sink[i]);
		if (!class_held(mib, d->sink[i]))
			continue;   /* what the OLT has set up, as for its own classes below */
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", d->sink[i]);
		omcid_rb_kstr(rb, "name", mc ? mc->name : NULL);
		rb->table_close(rb->u);
	}
	for (int l = omcid_prof_role(p, OMCID_PK_MODEL); l >= 0 && d && d->mib; l = -1) {
		const struct omcid_persona *q = omcid_prof_layer(p, (u32)l);
		for (u32 i = 0; i < q->nclasses; i++) {
			const struct me_class *k = &q->classes[i].cls;
			bool seen = false;
			if (!k->attrs || !omcid_prof_in(p, OMCID_PF_CLASSES, (u32)l, q->classes[i].evidence))
				continue;   /* a fact about a modelled class (its access / absent attributes): delivered as omcid's own */
			/* what the OLT HAS set up or reads back — a class of its own the MIB holds an ME of, or the OLT stored —
			 * once per class (since the OEM's tables give every class the stock ONT has, the list of what it COULD hold
			 * is its whole inventory: ~100 classes for the G-010G-R) */
			for (u32 j = 0; j < i; j++)
				seen = seen || q->classes[j].cls.class_id == k->class_id;
			if (seen || !class_held(mib, k->class_id))
				continue;
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "class", k->class_id);
			omcid_rb_kstr(rb, "name", k->name);
			rb->table_close(rb->u);
		}
	}
	rb->array_close(rb->u);
	omcid_persona_record_render(rb);
	omcid_present_render(rb);
	omcid_present_not_run_render(rb);
	rb->table_close(rb->u);
}

/* =================================================================================================== THE SUGGESTED ANSWERS */
/* one request of the ledger and the answer row offered for it */
struct sug {
	const struct omcid_asked_row *r;
	struct omng_prow row;
	char text[32];
	s8  src;                                 /* the layer whose statement gives the result, -1 = none: no evidence */
	u8  ev;                                  /* that fact's evidence (OMCID_PEV_*) */
	u8  why_not;                             /* why that fact is not in force (OMCID_PW_*) */
};

/* the OMNG_PACT_* of an OMCI action, -1 = an action an answer row cannot name */
static int pact_of(u8 action)
{
	for (u8 a = 0; a < OMNG_PACT__N; a++)
		if (omcid_profile_pact(a) == action)
			return a;
	return -1;
}

/* the evidence the profile's sources give for (cls, action, inst), in force or not: a fixed answer (the most specific of the
 * first source that has one), else a refusal row with a result of its own. true + *x filled; *on = that fact is in force */
static bool sug_evidence(const struct omcid_profile *p, u16 cls, u8 action, u16 inst, struct sug *x, bool *on)
{
	for (u32 s = 0; s < p->nlayer; s++) {
		const struct omcid_persona *q = omcid_prof_layer(p, s);
		const struct omcid_fixed_answer *fa = NULL;
		int best = -1;
		for (u32 i = 0; q && i < q->nfixed; i++) {
			const struct omcid_fixed_answer *f = &q->fixed[i];
			int k;
			if (f->cls != cls || f->action != action || (!f->any_inst && f->inst != inst))
				continue;
			k = (f->any_inst ? 0 : 2) + (f->mask ? 1 : 0);
			if (k > best) {
				best = k;
				fa = f;
			}
		}
		if (fa) {
			x->row.any_inst = fa->any_inst;
			x->row.inst = fa->any_inst ? 0 : fa->inst;
			x->row.mask = fa->mask;
			x->row.result = fa->result;
			x->src = (s8)s;
			x->ev = fa->evidence;
			x->why_not = p->why[omcid_prof_slot(s, fa->evidence)][OMCID_PF_FIXED];
			*on = omcid_prof_in(p, OMCID_PF_FIXED, s, fa->evidence);
			return true;
		}
	}
	for (u32 s = 0; s < p->nlayer; s++) {
		const struct omcid_persona *q = omcid_prof_layer(p, s);
		for (u32 i = 0; q && action < 32u && i < q->nrefusals; i++) {
			const struct omcid_refusal_row *f = &q->refusals[i];
			if (f->cls != cls || !(f->actions & (1u << action)) || f->result < 0)
				continue;   /* (result -1 = omcid's own answer: no result of the OEM's to offer) */
			x->row.result = (u8)f->result;
			x->src = (s8)s;
			x->ev = f->evidence;
			x->why_not = p->why[omcid_prof_slot(s, f->evidence)][OMCID_PF_REFUSALS];
			*on = omcid_prof_in(p, OMCID_PF_REFUSALS, s, f->evidence);
			return true;
		}
	}
	return false;
}

/* the OLT reacted most to: a MIB reset after it, then a repeat, then how often it asked; then the class */
static bool sug_before(const struct sug *a, const struct sug *b)
{
	if (a->r->reset != b->r->reset)
		return a->r->reset > b->r->reset;
	if (a->r->retried != b->r->retried)
		return a->r->retried > b->r->retried;
	if (a->r->n != b->r->n)
		return a->r->n > b->r->n;
	return a->r->cls < b->r->cls;
}

void omcid_profile_suggest_render(const struct omcid_rb_ops *rb, const struct omcid_profile *p)
{
	static struct sug c[OMCID_ASKED_ROWS];
	const struct omcid_asked_row *r;
	u32 n = 0, out = 0;
	for (u32 i = 0; (r = omcid_asked_row_at(i)) != NULL && n < ARRAY_LEN(c); i++) {
		struct sug x;
		struct omng_prow back;
		u16 probe = r->ninst ? r->inst[0] : 0;
		int pact = pact_of(r->action);
		bool on = false, dup = false;
		u8 res;
		if ((r->kind != OMCID_ASK_REFUSED && r->kind != OMCID_ASK_KEPT) || pact < 0)
			continue;
		/* the profile answers it already: an owner's row, or a fixed answer of the stock ONT in force */
		if (omcid_prof_fixed(p, r->cls, r->action, probe, 0, &res, NULL))
			continue;
		memset(&x, 0, sizeof x);
		x.r = r;
		x.row.kind = OMNG_PROW_ANSWER;
		x.row.cls = r->cls;
		x.row.action = (u8)pact;
		x.row.any_inst = !(r->ninst == 1 && !r->inst_more);
		x.row.inst = x.row.any_inst ? 0 : r->inst[0];
		x.src = -1;
		if (sug_evidence(p, r->cls, r->action, probe, &x, &on)) {
			if (on)
				continue;   /* the stock ONT's own answer is in force (a refusal it documents: it refuses too) */
		} else if (r->kind == OMCID_ASK_REFUSED) {
			x.row.result = OMCI_MR_OK;   /* no evidence: done, instead of the refusal */
		} else if (r->own != 0xffu && r->own != OMCI_MR_OK) {
			x.row.result = r->own;      /* no evidence: what the module's own path answered before the default policy kept it */
		} else {
			continue;
		}
		if (x.row.mask && !omng_prow_action_masked(x.row.action))
			x.row.mask = 0;
		/* THE row grammar both ways: a row it would not take back is not offered */
		omng_prow_format(&x.row, x.text, sizeof x.text);
		if (!omng_prow_parse(OMNG_PROW_ANSWER, x.text, &back, NULL, 0) || back.cls != x.row.cls || back.action != x.row.action ||
		    back.any_inst != x.row.any_inst || back.inst != x.row.inst || back.mask != x.row.mask || back.result != x.row.result)
			continue;
		for (u32 k = 0; k < n && !dup; k++)
			dup = str_eq(c[k].text, x.text);
		if (dup)
			continue;
		c[n++] = x;
	}
	/* insertion sort: n is at most the ledger's rows */
	for (u32 i = 1; i < n; i++) {
		struct sug t = c[i];
		u32 k = i;
		for (; k > 0 && sug_before(&t, &c[k - 1]); k--)
			c[k] = c[k - 1];
		c[k] = t;
	}
	rb->array_open(rb->u, "suggest");
	for (u32 i = 0; i < n && out < OMCID_SUGGEST_MAX; i++, out++) {
		const struct sug *x = &c[i];
		const struct omcid_model_class *mc = omcid_model_find(x->r->cls);
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "row", x->text);
		rb->u32(rb->u, "class", x->r->cls);
		omcid_rb_kstr(rb, "name", mc && mc->name ? mc->name : NULL);
		rb->str(rb->u, "action", omcid_asked_action_name(x->r->action));
		if (x->row.any_inst)
			rb->null(rb->u, "inst");
		else
			rb->u32(rb->u, "inst", x->row.inst);
		rb->u32(rb->u, "result", x->row.result);
		rb->str(rb->u, "answer", omcid_asked_kind_name(x->r->kind));
		omcid_rb_kstr(rb, "why", omcid_asked_why_name(x->r->why));
		rb->u32(rb->u, "n", x->r->n);
		rb->u32(rb->u, "retried", x->r->retried);
		rb->u32(rb->u, "reset", x->r->reset);
		if (x->src >= 0) {
			rb->str(rb->u, "evidence", ev_word(x->ev));
			rb->str(rb->u, "source", is_family(omcid_prof_layer(p, (u32)x->src)) ? "family" : "model");
			omcid_rb_kstr(rb, "not_in_force", omcid_profile_why_text(x->why_not));
		} else {
			rb->null(rb->u, "evidence");
			rb->null(rb->u, "source");
			rb->null(rb->u, "not_in_force");
		}
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->u32(rb->u, "suggest_more", n > out ? n - out : 0u);
}

/* =================================================================================================== THE DRAFT'S ANSWER */
/* one row of checks[]: {uci, item (the list item judged; null for a scalar or a fault of the list as a whole), ok, why} */
struct chk_row { const struct omcid_rb_ops *rb; const char *uci; };
static void chk_put(const struct chk_row *x, const char *item, size_t len, bool ok, const char *why)
{
	static char it[OMNG_DRAFT_VALUE + 1];
	const struct omcid_rb_ops *rb = x->rb;
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "uci", x->uci);
	if (item) {
		snprintf(it, sizeof it, "%.*s", (int)len, item);   /* (a draft value: at most OMNG_DRAFT_VALUE) */
		rb->str(rb->u, "item", it);
	} else {
		rb->null(rb->u, "item");
	}
	rb->boolean(rb->u, "ok", ok);
	omcid_rb_kstr(rb, "why", ok ? NULL : why);
	rb->table_close(rb->u);
}
static void chk_item(void *u, const char *item, size_t len, int verdict, const char *why)
{
	chk_put(u, item, len, verdict == GK_OK, why);
}

void omcid_profile_draft_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *now, const struct omcid_opts *now_o,
				const struct omcid_cfg *dc, const struct omcid_opts *dc_o, const struct omng_draft *d,
				const struct mib *mib)
{
	static struct omcid_rl_plan pl;
	rb->boolean(rb->u, "ok", true);
	rb->boolean(rb->u, "same", now->from_uci && str_eq(now->prof.key, dc->prof.key));
	/* THE validator's verdict per option of the draft — and of a list, per item (gk_check_items, the walk gk_check
	 * makes): what Save & Apply (config_onu's key check) and the journal would refuse. An option the draft unsets: one row, taken */
	rb->array_open(rb->u, "checks");
	for (u32 i = 0; d && i < d->n; i++) {
		const struct chk_row x = { rb, d->kv[i].key };
		char why[200] = "";
		int r;
		if (d->kv[i].list && d->kv[i].val[0] &&
		    gk_check_items(d->kv[i].key, d->kv[i].val, chk_item, (void *)&x) != GK_UNKNOWN)
			continue;
		r = d->kv[i].val[0] ? gk_check(d->kv[i].key, d->kv[i].val, NULL, NULL, why, sizeof why) : GK_OK;
		/* a custom profile's name the validator takes, whose section neither the draft nor the saved
		 * configuration has — the resolver's to say (the model is then chosen from the identity) */
		if (r == GK_OK && str_eq(d->kv[i].key, "gpon.onu.persona") && dc->prof.base_why == OMCID_BB_SECTION) {
			r = GK_REFUSED;
			snprintf(why, sizeof why, "there is no custom profile %s: the model is chosen from the identity", d->kv[i].val);
		}
		chk_put(&x, NULL, 0, r == GK_OK, why);
	}
	rb->array_close(rb->u);
	/* what a Save & Apply of the draft would do, by effect: the reload's own plan against the configuration in force */
	omcid_rl_plan(&pl, now, now_o, dc, dc_o);
	rb->table_open(rb->u, "plan");
	rb->array_open(rb->u, "reregister");
	for (u32 i = 0; i < pl.n; i++)
		rb->str(rb->u, NULL, pl.rereg[i]);
	rb->array_close(rb->u);
	rb->array_open(rb->u, "live");
	for (u32 i = 0; i < pl.nlive; i++)
		rb->str(rb->u, NULL, pl.live[i]);
	rb->array_close(rb->u);
	rb->array_open(rb->u, "refused");
	for (u32 i = 0; i < pl.nref; i++) {
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "key", pl.ref[i].key);
		rb->str(rb->u, "why", pl.ref[i].why);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->table_close(rb->u);
	omcid_profile_render_ex(rb, dc, dc_o, mib);
	omcid_profile_owner_render(rb, dc, dc_o);
	omcid_profile_suggest_render(rb, &dc->prof);
}

/* =================================================================================================== THE LIBRARY DOCUMENT */
static void lib_service_point(const struct omcid_rb_ops *rb, const struct omcid_persona *d)
{
	u8 from;
	const char *u = omcid_prof_model_uni(d, &from);
	u32 cls = u && str_eq(u, "pptp") ? 11u : u && str_eq(u, "veip") ? 329u : 0u;   /* (THE validator's words) */
	if (from != OMCID_BY_MODEL) {
		rb->null(rb->u, "service_point");
		return;
	}
	rb->table_open(rb->u, "service_point");
	if (cls) {
		rb->u32(rb->u, "class", cls);
		rb->null(rb->u, "words");
	} else {
		rb->null(rb->u, "class");
		rb->str(rb->u, "words", CELL_UNI_NOT_KNOWN);
	}
	rb->table_close(rb->u);
}

static void lib_cells(const struct omcid_rb_ops *rb, const struct omcid_persona *d)
{
	char *const form = g_cell_form;
	const struct profile_field *f;
	rb->array_open(rb->u, "cells");
	for (u32 i = 0; (f = omcid_prof_row_field(i)) != NULL; i++) {
		unsigned cls = 0, inst = 0, attr = 0;
		const struct omcid_cell *x;
		char t[4u * OMCID_PROF_CELL_MAX + 1u];
		if (!f->cell || !profile_cell_parse(f->cell, &cls, &inst, &attr) ||
		    !(x = omcid_persona_cell(d, (u16)cls, (u16)inst, (u8)attr)))
			continue;
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "id", f->id);
		if (x->state == OMCID_CELL_VALUE) {
			if (!gk_cell_form(f->cell, form, (u32)sizeof g_cell_form, NULL))
				form[0] = 0;
			cv_text(form, x->bytes, x->len, t, sizeof t);
			rb->str(rb->u, "value", t);
		} else {
			rb->null(rb->u, "value");
		}
		rb->str(rb->u, "state", CELL_STATE[x->state % 3u]);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
}

static const struct omcid_persona *fid_device(const struct omcid_persona *d, const struct omcid_library *lib)
{
	if (!d)
		return NULL;
	if (!d->local)
		return d->fid ? d : NULL;
	for (u32 i = 0; d->based_on && lib && i < lib->ndev; i++)
		if (!lib->p[i].local && str_eq(lib->p[i].name, d->based_on)) {
			const struct omcid_persona *b = omcid_library_entry(&lib->p[i]);
			return b && b->fid ? b : NULL;
		}
	return NULL;
}

/* THE STATEMENT's small members, one writer for both documents: g (the grade), l (the line), s (the source), k / i / u / p (the
 * decision values known, inferred, unknown, the unit's own or live — p null until fidelity.json states it), z (the zero
 * bytes); f NULL = each null (library.json: a device with no entry) */
static void fid_statement(const struct omcid_rb_ops *rb, const struct omcid_fid *f)
{
	static const char *const NUM[] = { "k", "i", "u" };
	if (f) {
		rb->u32(rb->u, "g", f->g);
		rb->str(rb->u, "l", omcid_fid_word(0, f->l));
		rb->str(rb->u, "s", omcid_fid_word(1, f->s));
		rb->u32(rb->u, "k", f->k);
		rb->u32(rb->u, "i", f->i);
		rb->u32(rb->u, "u", f->u);
		if (f->has_p)
			rb->u32(rb->u, "p", f->p);
		else
			rb->null(rb->u, "p");
		rb->u32(rb->u, "z", f->z);
		return;
	}
	rb->null(rb->u, "g");
	rb->null(rb->u, "l");
	rb->null(rb->u, "s");
	for (u32 i = 0; i < ARRAY_LEN(NUM); i++)
		rb->null(rb->u, NUM[i]);
	rb->null(rb->u, "p");
	rb->null(rb->u, "z");
}

static void fid_render(const struct omcid_rb_ops *rb, const struct omcid_persona *fd)
{
	const struct omcid_fid *f = fd ? fd->fid : NULL;
	if (!f) {
		rb->null(rb->u, "fidelity");
		return;
	}
	rb->table_open(rb->u, "fidelity");
	fid_statement(rb, f);
	rb->array_open(rb->u, "ua");
	for (u32 i = 0; i < f->nua; i++)
		rb->str(rb->u, NULL, f->ua[i]);
	rb->array_close(rb->u);
	rb->array_open(rb->u, "asks");
	for (u32 i = 0; i < f->nasks; i++)
		rb->str(rb->u, NULL, f->asks[i]);
	rb->array_close(rb->u);
	omcid_asked_unknown_render(rb, f->ua, f->nua);
	rb->table_close(rb->u);
}

u64 omcid_profile_fid_reads(const struct omcid_cfg *c, u32 *sum)
{
	const struct omcid_library *lib = c && c->from_uci ? c->lib : omcid_library_current();
	const struct omcid_persona *fd = c ? fid_device(c->prof.base, lib) : NULL;
	u64 set = 0;
	*sum = 0;
	for (u32 i = 0; fd && i < fd->fid->nua; i++) {
		unsigned cl = 0, at = 0;
		char tail;
		u32 r = sscanf(fd->fid->ua[i], "%u.%u%c", &cl, &at, &tail) == 2 ? omcid_asked_reads((u16)cl, (u8)at) : 0u;
		if (r)
			set |= 1ull << i;
		*sum = *sum + r < *sum ? 0xffffffffu : *sum + r;
	}
	return set;
}

void omcid_profile_library_render(const struct omcid_rb_ops *rb, const struct omcid_library *lib)
{
	const char *const *w;
	rb->u32(rb->u, "v", 1);
	rb->array_open(rb->u, "devices");
	for (u32 i = 0; lib && i < lib->ndev; i++) {
		const struct omcid_persona *d = &lib->p[i];
		bool own = d->local;
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "name", d->name);
		omcid_rb_kstr(rb, "label", d->label);   /* (personal: an installed model's is the owner's own text) */
		omcid_rb_kstr(rb, "oem", own ? NULL : d->oem);
		omcid_rb_kstr(rb, "family", d->family_name);
		rb->str(rb->u, "grade", ev_word(d->evidence));
		evfrom_render(rb, "evidence_from", d);
		rb->u32(rb->u, "lines", own ? 0u : d->nlines);
		rb->array_open(rb->u, "operators");
		for (u32 k = 0; !own && k < d->noperators; k++)
			rb->str(rb->u, NULL, d->operators[k]);
		rb->array_close(rb->u);
		rb->boolean(rb->u, "auto", omcid_persona_automatic(d));
		rb->boolean(rb->u, "installed", own);
		lib_service_point(rb, d);
		if (own) {
			rb->array_open(rb->u, "cells");
			rb->array_close(rb->u);
		} else {
			lib_cells(rb, d);
		}
		rb->boolean(rb->u, "router_advice", !own && d->nadvice != 0);
		/* what the model document holds of the stock ONT's own instances — the model's own words are in
		 * its rows document, read for the persona in force alone (persona.base.instances.words): the index carries none */
		rb->table_open(rb->u, "instances");
		rb->str(rb->u, "known", inst_known(d));
		rb->table_close(rb->u);
		{
			const struct omcid_persona *fd = fid_device(d, lib);
			fid_statement(rb, fd ? fd->fid : NULL);
		}
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->array_open(rb->u, "families");
	for (u32 i = lib ? lib->ndev : 0; lib && i < lib->n; i++) {
		const struct omcid_persona *s = &lib->p[i];
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "name", s->name);
		omcid_rb_kstr(rb, "label", s->label);
		omcid_rb_kstr(rb, "maker", s->maker);
		omcid_rb_kstr(rb, "software", s->software);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	rb->array_open(rb->u, "actions");
	for (w = omng_prow_action_words(); *w; w++)
		rb->str(rb->u, NULL, *w);
	rb->array_close(rb->u);
	rb->table_open(rb->u, "fidelity_asks");
	for (u32 i = 0; lib && i < lib->nfasks; i++) {
		const struct omcid_fid_ask *a = &lib->fasks[i];
		rb->table_open(rb->u, a->id);
		rb->str(rb->u, "where", a->where);
		rb->str(rb->u, "family", a->family);
		rb->array_open(rb->u, "cmds");
		for (u32 k = 0; k < a->ncmds; k++)
			rb->str(rb->u, NULL, a->cmds[k]);
		rb->array_close(rb->u);
		rb->str(rb->u, "doc", a->doc);
		rb->boolean(rb->u, "private", a->priv);
		rb->table_close(rb->u);
	}
	rb->table_close(rb->u);
}

/* =================================================================================================== THE EXPORT */
static void x_ids(const struct omcid_rb_ops *rb, const char *key, const u16 *a, u32 n)
{
	rb->array_open(rb->u, key);
	for (u32 i = 0; i < n; i++)
		rb->u32(rb->u, NULL, a[i]);
	rb->array_close(rb->u);
}

/* a fact object {"v": [ids]} */
static void x_ids_fact(const struct omcid_rb_ops *rb, const char *key, const u16 *a, u32 n)
{
	rb->table_open(rb->u, key);
	x_ids(rb, "v", a, n);
	rb->table_close(rb->u);
}

static void x_attr_list(const struct omcid_rb_ops *rb, const char *key, u16 mask)
{
	if (!mask)
		return;
	rb->array_open(rb->u, key);
	for (u32 n = 1; n <= 16; n++)
		if (mask & (0x8000u >> (n - 1u)))
			rb->u32(rb->u, NULL, n);
	rb->array_close(rb->u);
}

struct xcells {
	const struct omcid_rb_ops *rb;
	const struct omcid_profile *p;
	const struct omcid_persona *tm_modes;
	char done[OMCID_PROF_ROWS][12];
	u32 n;
};
static void x_done(struct xcells *xc, const char *coord)
{
	if (xc->n < OMCID_PROF_ROWS)
		strlcpy(xc->done[xc->n++], coord, sizeof xc->done[0]);
}
static bool x_is_done(const struct xcells *xc, const char *coord)
{
	for (u32 i = 0; i < xc->n; i++)
		if (str_eq(xc->done[i], coord))
			return true;
	return false;
}
/* the words of the value IN FORCE at coord when a layer gives it (the model's, or a family's): its cell's `inferred`; NULL for
 * an owner's value, the module's, or a value stated without words */
static const char *x_words(const struct xcells *xc, const char *coord)
{
	const struct profile_field *f;
	for (u32 i = 0; (f = omcid_prof_row_field(i)) != NULL; i++) {
		const struct omcid_prof_cell *r = &xc->p->cell[i];
		if (!f->cell || !str_eq(f->cell, coord))
			continue;
		return (r->from == OMCID_BY_MODEL || r->from == OMCID_BY_FAMILY) && r->under &&
		       r->under->state == OMCID_CELL_VALUE ? r->under->words : NULL;
	}
	return NULL;
}
/* a value's cell; `typed` (NULL = none): the text in force where it is not the render of the bytes (x_typed) */
static void x_cell_val(struct xcells *xc, const char *coord, const u8 *b, u32 width, const char *inferred, const char *typed)
{
	const struct omcid_rb_ops *rb = xc->rb;
	char t[32];
	u32 n = width;
	bool text = width < sizeof t;
	while (n && !b[n - 1])
		n--;
	if (!n || b[0] == ' ' || b[n - 1] == ' ')
		text = false;
	for (u32 i = 0; i < n; i++)
		if (b[i] < 0x20u || b[i] > 0x7eu)
			text = false;
	rb->table_open(rb->u, coord);
	if (text) {
		memcpy(t, b, n);
		t[n] = 0;
		rb->str(rb->u, "text", t);
	} else {
		rb->hex(rb->u, "hex", b, width);
	}
	if (typed)
		rb->str(rb->u, "typed", typed);
	if (inferred && inferred[0])   /* (absent, never null: the loader takes a text or nothing) */
		rb->str(rb->u, "inferred", inferred);
	rb->table_close(rb->u);
	x_done(xc, coord);
}
static void x_cell_bytes(struct xcells *xc, const char *coord, const u8 *b, u32 width, const char *inferred)
{
	x_cell_val(xc, coord, b, width, inferred, NULL);
}
/* an identity text t, decoded to b[0..width): t itself where it is not the render of those bytes (its zero padding written
 * out, a byte as \xHH where it needs none): the rules that read the text (ident_resolve's card version) read it so on the
 * importing module too; NULL where the render is the text */
static const char *x_typed(const char *t, const u8 *b, u32 width)
{
	char r[4u * 20u + 1u];
	if (!t || width > 20u)
		return NULL;
	(void)omng_ident_render(b, width, r);
	return str_eq(r, t) ? NULL : t;
}

static void x_tm_modes(struct xcells *xc, const char *coord)
{
	const struct omcid_persona *d = xc->tm_modes;
	if (!d || !d->ntm_mode || !str_eq(coord, "256.4"))
		return;
	xc->rb->table_open(xc->rb->u, "modes");
	for (u8 i = 0; i < d->ntm_mode; i++) {
		xc->rb->table_open(xc->rb->u, d->tm_mode[i]);
		xc->rb->u32(xc->rb->u, "v", d->tm_mode_v[i]);
		xc->rb->table_close(xc->rb->u);
	}
	xc->rb->table_close(xc->rb->u);
}

static void x_cell_num(struct xcells *xc, const char *coord, u32 v, const char *inferred)
{
	const struct omcid_rb_ops *rb = xc->rb;
	rb->table_open(rb->u, coord);
	rb->u32(rb->u, "v", v);
	if (inferred && inferred[0])   /* (absent, never null: the loader takes a text or nothing) */
		rb->str(rb->u, "inferred", inferred);
	x_tm_modes(xc, coord);
	rb->table_close(rb->u);
	x_done(xc, coord);
}

/* a model's VALUE cell of an image's ME 7 attribute a, as it is (its own words with it) */
static void x_cell_model(struct xcells *xc, const struct omcid_persona *d, u32 img, u8 a)
{
	const struct omcid_cell *x = d ? omcid_persona_cell(d, 7, (u16)img, a) : NULL;
	char coord[12];
	if (!x || x->state != OMCID_CELL_VALUE)
		return;
	snprintf(coord, sizeof coord, "7.%u.%u", (unsigned)img, (unsigned)a);
	if (a >= 2 && a <= 4)
		x_cell_num(xc, coord, omcid_cell_num(x), x->words);
	else
		x_cell_bytes(xc, coord, x->bytes, x->len, x->words);
}

/* every cell row no value was written for, whose statement under the owner is THE MODEL's: a per_unit / not_known with its
 * words, or the model's value in force with its `inferred` (a family's statement stays the family's: the importing unit
 * resolves the same family) */
static void x_cells_rest(struct xcells *xc)
{
	static char form[GK_PERSONA_LIST_MAX + 64];
	const struct profile_field *f;
	for (u32 i = 0; (f = omcid_prof_row_field(i)) != NULL; i++) {
		const struct omcid_prof_cell *r = &xc->p->cell[i];
		const struct omcid_cell *u = r->under;
		unsigned k[3] = { 0, 0, 0 };
		int nk = f->cell ? sscanf(f->cell, "%u.%u.%u", &k[0], &k[1], &k[2]) : 0;
		if (!f->cell || x_is_done(xc, f->cell) || !u || r->under_from != OMCID_BY_MODEL)
			continue;
		/* (the model's statement AT THIS coordinate only: image 1's row under image 0's cell — R3 — is an inheritance, never a
		 * cell of its own) */
		if (u->cls != k[0] || u->inst != (nk == 3 ? k[1] : 0u) || u->attr != (nk == 3 ? k[2] : k[1]))
			continue;
		if (u->state != OMCID_CELL_VALUE) {
			xc->rb->table_open(xc->rb->u, f->cell);
			xc->rb->str(xc->rb->u, u->state == OMCID_CELL_PER_UNIT ? "per_unit" : "not_known", u->words);
			x_tm_modes(xc, f->cell);
			xc->rb->table_close(xc->rb->u);
			x_done(xc, f->cell);
		} else if (r->from == OMCID_BY_MODEL) {
			if (!gk_cell_form(f->cell, form, sizeof form, NULL))
				form[0] = 0;
			if (!strncmp(form, "num:", 4) || !strncmp(form, "enum:", 5) || !strncmp(form, "omcc:", 5))
				x_cell_num(xc, f->cell, omcid_cell_num(u), u->words);
			else
				x_cell_val(xc, f->cell, u->bytes, u->len, u->words, u->typed);
		}
	}
}

#define X_NO_WORD (-2)
static int x_restated_index(const struct omcid_lib_class *lc, u16 bit)
{
	if (!((lc->sbc_on | lc->sbc_off) & bit))
		return X_NO_WORD;
	return omcid_library_access_index(!(lc->rd_off & bit), (lc->wr_on & bit) != 0, (lc->sbc_on & bit) != 0);
}
static const char *x_restated_word(const struct omcid_lib_class *lc, u16 bit)
{
	int w = x_restated_index(lc, bit);
	return w == X_NO_WORD ? NULL : omcid_library_access_word(w);
}
static u8 x_unworded(const struct omcid_lib_class *lc)
{
	const struct me_class *k = &lc->cls;
	for (u8 n = 1; lc->restated && n <= 16u; n++)
		if (((lc->present | lc->unsupported) & omci_attr_bit(n)) && x_restated_index(lc, omci_attr_bit(n)) == -1)
			return n;
	for (u8 i = 0; k->attrs && !lc->added && i < k->nattr; i++)
		if (omcid_library_access_index(k->attrs[i].readable != 0, k->attrs[i].writable != 0,
					       (k->sbc_mask & omci_attr_bit(k->attrs[i].number)) != 0) < 0)
			return k->attrs[i].number;
	return 0;
}

/* one class fact as a `classes` entry (omcid_library.c one_class is its reader); owner = the persona whose get_values go
 * with it */
/* an OLT version range's members (olt_version [min, max], olt_version_at) into the open table */
static void x_version(const struct omcid_rb_ops *rb, const struct omcid_olt_cond *w)
{
	if (!w->vlen)
		return;
	rb->array_open(rb->u, "olt_version");
	rb->hex(rb->u, NULL, w->vmin, w->vlen);
	rb->hex(rb->u, NULL, w->vmax, w->vlen);
	rb->array_close(rb->u);
	if (w->voff)
		rb->u32(rb->u, "olt_version_at", w->voff);
}

/* a device's own `identify` rules, as the loader reads them (beside its own modes) */
static void x_ident(const struct omcid_rb_ops *rb, const struct omcid_persona *d)
{
	rb->array_open(rb->u, "identify");
	for (u8 i = 0; i < d->nidentify; i++) {
		const struct omcid_ident_rule *r = &d->identify[i];
		char v[5] = "";
		rb->table_open(rb->u, NULL);
		rb->table_open(rb->u, "on");
		rb->u32(rb->u, r->action == OMCI_ACT_CREATE ? "create" : "set", r->cls);
		rb->table_close(rb->u);
		if (r->open_only)
			rb->str(rb->u, "while", "unidentified");
		if (r->action == OMCI_ACT_SET && r->cls == 131) {   /* (OLT-G's own rule: the Set names the vendor) */
			rb->table_close(rb->u);
			continue;
		}
		rb->table_open(rb->u, "as");
		if (memcmp(r->vendor, "\0\0\0\0", 4)) {
			memcpy(v, r->vendor, 4);
			v[4] = 0;
		}
		rb->str(rb->u, "vendor", v);
		rb->table_close(rb->u);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
}

static void x_modes(const struct omcid_rb_ops *rb, const struct omcid_persona *d)
{
	rb->array_open(rb->u, "modes");
	for (u8 i = 0; i < d->nmodes; i++) {
		const struct omcid_mode *m = &d->modes[i];
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "name", m->name);
		if (i + 1u < d->nmodes) {
			rb->table_open(rb->u, "when");
			if (m->ident)
				rb->boolean(rb->u, "olt_identified", m->ident == 1);
			if (m->vendor_op) {
				char v[5];
				memcpy(v, m->vendor, 4);
				v[4] = 0;
				rb->str(rb->u, m->vendor_op == 1 ? "olt_vendor" : "olt_vendor_not", v);
			}
			x_version(rb, &m->ver);
			rb->table_close(rb->u);
		}
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	if (d->nidentify)
		x_ident(rb, d);
	if (d->nmib_unknown) {
		rb->array_open(rb->u, "mib_not_known");
		for (u8 i = 0; i < d->nmib_unknown; i++)
			rb->str(rb->u, NULL, d->mib_unknown[i]);
		rb->array_close(rb->u);
	}
}

static void x_class(const struct omcid_rb_ops *rb, const struct omcid_persona *owner, const struct omcid_lib_class *lc)
{
	const struct me_class *k = &lc->cls;
	/* the defaults are written from where the loader laid them, never from a layout
	 * chosen again here */
	const struct me_class *layout = lc->def_on;
	bool any = false, own = k->attrs && !lc->added;
	bool restate = lc->restated;
	/* an entry laid on omcid's layout of the class is written on THAT layout — the one the loader
	 * kept (def_on), never the one registered now — and names it past the first (the loader's `layout`; a derived class's def_on
	 * is its own class, its first attributes the layout's) */
	u8 nl = !own && layout ? omcid_layout_of(k->class_id, layout) : 0;
	const struct me_class *rl = lc->added ? k : omcid_class_layout(k->class_id, nl ? nl : 1u);
	rb->table_open(rb->u, NULL);
	rb->u32(rb->u, "class", k->class_id);
	if (k->name && own)
		rb->str(rb->u, "name", k->name);
	if (nl > 1u)
		rb->u32(rb->u, "layout", nl);
	if (lc->mode)     /* the mode it applies in */
		rb->str(rb->u, "mode", mode_name(owner, lc->mode));
	if (lc->when) {   /* the OLT release the entry applies to */
		rb->table_open(rb->u, "when");
		x_version(rb, lc->when);
		rb->table_close(rb->u);
	}
	if (lc->unknown)
		rb->boolean(rb->u, "known", false);
	if (restate && rl) {
		u16 unread = 0;
		rb->array_open(rb->u, "attrs");
		for (u8 i = 0; i < rl->nattr; i++) {
			const struct me_attr *a = &rl->attrs[i];
			u16 bit = (u16)(0x8000u >> (a->number - 1u));
			const char *w = x_restated_word(lc, bit);
			if (!((lc->present | lc->absent) & bit))
				unread |= bit;
			if (!((lc->present | lc->unsupported) & bit))   /* (an item it holds unsupported is in its attrs) */
				continue;
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "n", a->number);
			if (a->name && (lc->added & bit))
				rb->str(rb->u, "name", a->name);
			rb->u32(rb->u, "size", a->size);
			if (w)
				rb->str(rb->u, "access", w);
			if (rl->tbl && (rl->tbl->tbl_mask & bit))
				rb->boolean(rb->u, "table", true);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		x_attr_list(rb, "not_read", unread);
	}
	if (own) {
		if (k->actions[OMCI_ACT_CREATE])
			rb->boolean(rb->u, "creatable", true);
		if (lc->pm)
			rb->boolean(rb->u, "pm", true);
		if (omcid_class_layout(k->class_id, 1u))   /* a class of its own under a number omcid has */
			rb->boolean(rb->u, "replaces", true);
		rb->array_open(rb->u, "attrs");
		for (u8 i = 0; i < k->nattr; i++) {
			const struct me_attr *a = &k->attrs[i];
			u16 bit = (u16)(0x8000u >> (a->number - 1u));
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "n", a->number);
			if (a->name)
				rb->str(rb->u, "name", a->name);
			rb->u32(rb->u, "size", a->size);
			rb->str(rb->u, "access", omcid_library_access_word(omcid_library_access_index(a->readable != 0, a->writable != 0,
												 (k->sbc_mask & bit) != 0)));
			if (k->tbl && (k->tbl->tbl_mask & bit))
				rb->boolean(rb->u, "table", true);
			if (lc->src[a->number - 1u])
				rb->str(rb->u, "source", omcid_pm_source_word(lc->src[a->number - 1u]));
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	}
	for (u32 i = 0; owner && i < owner->ngets; i++)
		any = any || owner->gets[i].cls == k->class_id;
	if (any) {
		rb->array_open(rb->u, "get_values");
		for (u32 i = 0; i < owner->ngets; i++)
			if (owner->gets[i].cls == k->class_id) {
				rb->table_open(rb->u, NULL);
				rb->u32(rb->u, "n", owner->gets[i].attr);
				rb->hex(rb->u, "hex", owner->gets[i].v, owner->gets[i].len);
				rb->table_close(rb->u);
			}
		rb->array_close(rb->u);
	}
	if (lc->def && lc->def_mask && layout) {
		rb->array_open(rb->u, "defaults");
		for (u8 i = 0; i < layout->nattr; i++) {
			const struct me_attr *a = &layout->attrs[i];
			if (!(lc->def_mask & (0x8000u >> (a->number - 1u))))
				continue;
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "n", a->number);
			rb->hex(rb->u, "hex", lc->def + a->offset, a->size);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	}
	if (!k->attrs && !restate && (lc->wr_on | lc->wr_off)) {
		rb->array_open(rb->u, "access");
		for (u32 n = 1; n <= 16; n++) {
			u16 bit = (u16)(0x8000u >> (n - 1u));
			if (!((lc->wr_on | lc->wr_off) & bit))
				continue;
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "n", n);
			rb->str(rb->u, "access", omcid_library_access_word(omcid_library_access_index(true, (lc->wr_on & bit) != 0, false)));
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	}
	if (!k->attrs && !restate) {
		x_attr_list(rb, "absent", lc->absent & ~lc->unsupported);
		x_attr_list(rb, "present", lc->present);
	}
	/* the attributes the record HOLDS unsupported — in every form (a restatement's and a class of its own's
	 * items above, a bare entry's of omcid's class): the loader reads the list back after the set it names them in */
	x_attr_list(rb, "unsupported", lc->unsupported);
	x_attr_list(rb, "not_uploaded", lc->not_uploaded);
	if (lc->svc_tp) {   /* the service the class names, as the loader reads it */
		rb->table_open(rb->u, "service");
		rb->u32(rb->u, "tp_attr", lc->svc_tp);
		rb->u32(rb->u, "vid_attr", lc->svc_vid);
		if (lc->svc_pcp)
			rb->u32(rb->u, "pcp_attr", lc->svc_pcp);
		rb->table_close(rb->u);
	}
	if (lc->nrefuse) {
		rb->array_open(rb->u, "refuse");
		for (u8 i = 0; i < lc->nrefuse; i++) {
			const struct omcid_val_refusal *r = &lc->refuse[i];
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "n", r->n);
			rb->u32(rb->u, "min", r->min);
			rb->u32(rb->u, "max", r->max);
			rb->u32(rb->u, "result", r->result);
			if (r->mode)
				rb->str(rb->u, "mode", mode_name(owner, r->mode));
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	}
	rb->table_close(rb->u);
}

/* an identity text in force as its cell: the text in force when the option takes it (its decoded bytes, and the text itself as
 * `typed` where it is not their render), else the presented
 * bytes without the padding (a value only its padding rule presents: the import adds the padding again) */
static void x_label(struct xcells *xc, const char *coord, const struct omcid_cfg *c, u32 which, const struct pval *val)
{
	static const char *const OPT[] = { "gpon.onu.vendor_id", "gpon.onu.equipment_id", "gpon.onu.ont_version" };
	static const u8 W[] = { 4, 20, 14 };
	const char *t = omcid_cfg_label_text(c, which, NULL);
	u8 b[20];
	u32 n;
	memset(b, 0, sizeof b);
	if (t && gk_check(OPT[which], t, NULL, NULL, NULL, 0) == GK_OK) {
		(void)omng_ident_decode(t, b, W[which]);
		x_cell_val(xc, coord, b, W[which], x_words(xc, coord), x_typed(t, b, W[which]));
		return;
	}
	if (!val->known || !val->nbytes)
		return;
	n = val->nbytes < W[which] ? val->nbytes : W[which];
	memcpy(b, val->bytes, n);
	while (n && b[n - 1] == ' ')
		b[--n] = 0;
	if (n)
		x_cell_bytes(xc, coord, b, W[which], x_words(xc, coord));
}

struct chg_x { const struct omcid_rb_ops *rb; };
static void chg_export(void *u, const struct pv_change *c)
{
	const struct omcid_rb_ops *rb = ((struct chg_x *)u)->rb;
	bool row;
	if (c->state != OMCID_CS_APPLIED || !c->f)
		return;
	row = c->item[0] != 0;
	rb->table_open(rb->u, NULL);
	rb->str(rb->u, "field", c->f->id);
	if (row) {
		rb->str(rb->u, "row", c->item);
	} else {
		omcid_rb_kstr(rb, "from", c->from_v && c->from_v->known ? c->from_v->text : NULL);
		rb->str(rb->u, "to", c->to_v && c->to_v->known && c->to_v->text[0] ? c->to_v->text : c->value);
	}
	rb->table_close(rb->u);
}

static int x_refuse(char *why, size_t cap, const char *text)
{
	if (why && cap)
		snprintf(why, cap, "%s", text);
	return -1;
}

static bool x_fam_held_on(const struct omcid_profile *p, int fl, u8 kind)
{
	return fl >= 0 && omcid_prof_in(p, kind, (u32)fl, OMCID_PEV_PROVISIONAL);
}
static bool x_fam_aside(const struct omcid_profile *p, int fl, u8 kind)
{
	return fl >= 0 && (p->why[omcid_prof_slot((u32)fl, OMCID_PEV_MODEL)][kind] == OMCID_PW_ASIDE ||
			   p->why[omcid_prof_slot((u32)fl, OMCID_PEV_PROVISIONAL)][kind] == OMCID_PW_ASIDE);
}
/* a family's class entry lc (in force) moves into the exported model: an owner's row over it (tmp), or its held statement in
 * force by the owner's +family.classes */
static bool x_fam_entry_moves(const struct omcid_lib_class *lc, const struct omcid_lib_class *tmp)
{
	return lc == tmp || lc->evidence == OMCID_PEV_PROVISIONAL;
}

/* a STACK's class entry the export moves into the exported device names a mode of the stack's (its own or a value
 * refusal's): the device holds no such mode, so the export cannot carry it */
static bool x_stack_mode_moved(const struct omcid_profile *p)
{
	u16 ids[EFF_IDS];
	struct omcid_lib_class tmp;
	u32 n = eff_class_ids(p, ids);
	for (u32 i = 0; i < n; i++) {
		const struct omcid_lib_class *lc;
		if (!is_family(class_owner(p, ids[i], NULL)) || !(lc = omcid_prof_class_fact(p, ids[i], &tmp)) ||
		    !x_fam_entry_moves(lc, &tmp))
			continue;
		if (lc->mode)
			return true;
		for (u8 r = 0; r < lc->nrefuse; r++)
			if (lc->refuse[r].mode)
				return true;
	}
	return false;
}

/* THE FOLD OF THE ORDERED ROWS: the exported model carries in ONE layer — its own, above the
 * family's — the owner's answer rows, the model's rows in force and the family's held rows the owner switched on (the fold); the
 * importing unit has no owner's rows and keeps the family's other rows in the family's layer. A fixed answer answers from the
 * first layer holding a match, the most specific row there (omcid_prof_fixed); a refusal is the first row in force, layer by
 * layer (omcid_prof_refusal); the key hashes both in that order (k_fixed, k_facts' ref_seq). THE CONDITION, the narrowest that
 * keeps the copy this profile: the importing unit's layers, laid out from what the export writes, answer some request with
 * another fixed answer, or hold the fixed answers or the refusals in another order (another key) — then the export refuses by
 * name. A request is (class, action, instance, mask); a row matches every instance it does not name and every mask where it
 * names none, so the instances and masks the rows name, one instance none names and the mask 0 are every distinct answer.
 * The model of the importing unit is THE resolver over two synthetic layers; the round trip measures the real copy */
struct x_imp {
	struct omcid_profile p;
	struct omcid_persona m, f;
	struct omcid_fixed_answer mfx[3u * OMNG_PROW_MAX], ffx[OMNG_PROW_MAX];
	struct omcid_refusal_row mrf[REF_SEQ_MAX], frf[256];
	struct eff_fixed a[3u * OMNG_PROW_MAX], b[3u * OMNG_PROW_MAX];
	const struct omcid_refusal_row *ra[REF_SEQ_MAX], *rb[REF_SEQ_MAX];
};
static bool x_fx_same(const struct eff_fixed *x, const struct eff_fixed *y)
{
	return x->cls == y->cls && x->inst == y->inst && x->mask == y->mask && x->action == y->action && x->result == y->result &&
	       x->any_inst == y->any_inst;
}
/* the fixed answer of class / action / instance / mask on p and on the importing unit differ: true + *own (A answers by an
 * owner's row) */
static bool x_fx_answer_moves(const struct x_imp *x, const struct omcid_profile *p, u16 cls, u8 act, u16 inst, u16 mask,
			      bool *own)
{
	const struct omng_prow *orow;
	u8 ra = 0, rb = 0;
	bool fa = omcid_prof_fixed(p, cls, act, inst, mask, &ra, &orow), fb = omcid_prof_fixed(&x->p, cls, act, inst, mask, &rb, NULL);
	*own = orow != NULL;
	return fa != fb || (fa && ra != rb);
}
#define X_ROW(i) ((i) < na ? &x.a[(i)] : &x.b[(i) - na])   /* (the two lists as one: A's rows, then the copy's) */
static bool x_rows_move(const struct omcid_profile *p, const struct eff_fixed *fx, u32 nfx, u32 from_stack, int ml, int fl,
			char *why, size_t cap)
{
	static struct x_imp x;
	const struct omcid_persona *mq = ml >= 0 ? omcid_prof_layer(p, (u32)ml) : NULL, *fq = fl >= 0 ? omcid_prof_layer(p, (u32)fl) : NULL;
	u32 na, nb, nm = 0, nf = 0;
	memset(&x, 0, sizeof x);
	x.m.kind = OMCID_PK_MODEL;
	x.f.kind = OMCID_PK_FAMILY;
	x.p.layer[0].doc = &x.m;
	x.p.layer[1].doc = &x.f;
	x.p.nlayer = fq ? 2u : 1u;
	x.p.on[OMCID_PF_FIXED] = x.p.on[OMCID_PF_REFUSALS] =
		(u8)(1u << omcid_prof_slot(0, OMCID_PEV_MODEL) | 1u << omcid_prof_slot(1, OMCID_PEV_MODEL));
	for (u32 i = 0; i < nfx; i++)
		if (i < from_stack || fx[i].fam_held)
			x.mfx[nm++] = (struct omcid_fixed_answer){ fx[i].cls, fx[i].inst, fx[i].mask, fx[i].action, fx[i].result,
								   fx[i].any_inst, OMCID_PEV_MODEL };
	for (u32 i = 0; fq && i < fq->nfixed; i++)
		if (fq->fixed[i].evidence != OMCID_PEV_PROVISIONAL && omcid_prof_in(p, OMCID_PF_FIXED, (u32)fl, fq->fixed[i].evidence))
			x.ffx[nf++] = fq->fixed[i];
	x.m.fixed = x.mfx;
	x.m.nfixed = nm;
	x.f.fixed = x.ffx;
	x.f.nfixed = nf;
	/* the refusals: the model's in force, the family's held ones in force (the export's two passes), then its confirmed ones */
	nm = nf = 0;
	for (u32 i = 0; mq && i < mq->nrefusals; i++)
		if (omcid_prof_in(p, OMCID_PF_REFUSALS, (u32)ml, mq->refusals[i].evidence))
			x.mrf[nm++] = mq->refusals[i];
	for (u32 i = 0; fq && i < fq->nrefusals; i++) {
		const struct omcid_refusal_row *r = &fq->refusals[i];
		if (!omcid_prof_in(p, OMCID_PF_REFUSALS, (u32)fl, r->evidence))
			continue;
		if (r->evidence == OMCID_PEV_PROVISIONAL)
			x.mrf[nm++] = *r;
		else
			x.frf[nf++] = *r;
	}
	for (u32 i = 0; i < nm; i++)
		x.mrf[i].evidence = OMCID_PEV_MODEL;
	x.m.refusals = x.mrf;
	x.m.nrefusals = nm;
	x.f.refusals = x.frf;
	x.f.nrefusals = nf;
	/* (1) every distinct request the rows name: the same answer — per class and action (its first row), each instance a row
	 * names and one none names, each mask a row names and none */
	na = eff_fixed(p, x.a, (u32)ARRAY_LEN(x.a), NULL);
	nb = eff_fixed(&x.p, x.b, (u32)ARRAY_LEN(x.b), NULL);
	for (u32 i = 0; i < na + nb; i++) {
		const struct eff_fixed *r = X_ROW(i);
		u16 free_inst = 0;
		bool named = true, seen = false;
		for (u32 k = 0; k < i && !seen; k++)
			seen = X_ROW(k)->cls == r->cls && X_ROW(k)->action == r->action;
		if (seen)
			continue;
		while (named) {
			named = false;
			for (u32 k = 0; k < na + nb && !named; k++)
				named = X_ROW(k)->cls == r->cls && X_ROW(k)->action == r->action && !X_ROW(k)->any_inst &&
					X_ROW(k)->inst == free_inst;
			free_inst = (u16)(free_inst + named);
		}
		for (u32 k = 0; k <= na + nb; k++) {   /* (k == na + nb: the instance no row names) */
			const struct eff_fixed *o = k < na + nb ? X_ROW(k) : NULL;
			if (o && (o->cls != r->cls || o->action != r->action || o->any_inst))
				continue;
			for (u32 j = 0; j <= na + nb; j++) {   /* (j == na + nb: no mask) */
				const struct eff_fixed *q = j < na + nb ? X_ROW(j) : NULL;
				bool own;
				if (q && (q->cls != r->cls || q->action != r->action || !q->mask))
					continue;
				if (!x_fx_answer_moves(&x, p, r->cls, r->action, o ? o->inst : free_inst, q ? q->mask : 0u, &own))
					continue;
				if (why && cap)
					snprintf(why, cap, own ? "the profile's answer rows would lose their place in the copy: a class %u %s "
						 "request would be answered by the device's own row for its instance or mask. Add an answer row "
						 "for it too" :
						 "the family's held fixed answers switched on would rank otherwise in the copy: a class %u %s "
						 "request would get another answer. State them as answer rows of the profile instead",
						 (unsigned)r->cls, omcid_asked_action_name(r->action));
				return true;
			}
		}
	}
	/* (2) the fixed answers in the order the key hashes them */
	for (u32 i = 0; i < (na > nb ? na : nb); i++)
		if (i >= na || i >= nb || !x_fx_same(&x.a[i], &x.b[i])) {
			if (why && cap)
				snprintf(why, cap, "the family's held fixed answers switched on would come before its confirmed ones in the "
					 "copy (class %u), so it would be another profile. State them as answer rows of the profile instead",
					 (unsigned)(i < na ? x.a[i].cls : x.b[i].cls));
			return true;
		}
	/* (3) the refusals in the order they answer (and the key hashes them) */
	na = ref_seq(p, x.ra, REF_SEQ_MAX);
	nb = ref_seq(&x.p, x.rb, REF_SEQ_MAX);
	for (u32 i = 0; i < (na > nb ? na : nb); i++)
		if (i >= na || i >= nb || x.ra[i]->cls != x.rb[i]->cls || x.ra[i]->actions != x.rb[i]->actions ||
		    x.ra[i]->result != x.rb[i]->result) {
			if (why && cap)
				snprintf(why, cap, "the family's held refusals switched on would come before its confirmed refusal of class "
					 "%u in the copy, so it would be another profile. Switch them off to export",
					 (unsigned)(i < na ? x.ra[i]->cls : x.rb[i]->cls));
			return true;
		}
	return false;
}
#undef X_ROW

static u32 x_classes(const struct omcid_rb_ops *rb, const struct omcid_profile *p, u32 *bad)
{
	u16 ids[EFF_IDS];
	struct omcid_lib_class tmp;
	u32 n = eff_class_ids(p, ids), ne = 0;
	for (u32 i = 0; i < n; i++) {
		const struct omcid_persona *owner = class_owner(p, ids[i], NULL);
		const struct omcid_lib_class *lc = omcid_prof_class_fact(p, ids[i], &tmp);
		bool each;
		if (!lc || (is_family(owner) && !x_fam_entry_moves(lc, &tmp)))
			continue;
		if (lc != &tmp && lc->lib)
			continue;   /* the OEM table's entry: the import resolves it (an owner's row over it travels inline) */
		each = lc != &tmp && owner && variant_class(owner, ids[i]);
		for (u32 k = 0; k < (each ? owner->nclasses : 1u); k++) {
			const struct omcid_lib_class *e = each ? &owner->classes[k] : lc;
			if (each && e->cls.class_id != ids[i])
				continue;
			if (rb && !ne)
				rb->array_open(rb->u, "classes");
			ne++;
			if (bad && !*bad && x_unworded(e))
				*bad = (u32)e->cls.class_id << 8 | x_unworded(e);
			if (rb)
				x_class(rb, owner, e);
		}
	}
	if (rb && ne)
		rb->array_close(rb->u);
	return ne;
}
static void card_put(const struct omcid_rb_ops *rb, const u8 *card)
{
	static const char *const W[] = { "0", "1", "all" };
	u8 pre[6];
	u32 w = omcid_card_word(card);
	unsigned kc, ka, kw;
	char k[16];
	omcid_card_preset(w, pre);
	if (!memcmp(pre, card, sizeof pre)) {
		rb->str(rb->u, "cp_hw_ver_sync", W[w % 3u]);
		return;
	}
	rb->table_open(rb->u, "cp_hw_ver_sync");
	for (u32 i = 0; i < 6u && gk_ucell_kind(i, &kc, &ka, &kw); i++)
		if (card[i]) {
			snprintf(k, sizeof k, "%u.%u", kc, ka);
			rb->str(rb->u, k, gk_card_src_word(card[i]));
		}
	rb->table_close(rb->u);
}


int omcid_profile_export_rb(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, char *why, size_t cap)
{
	u16 ids[EFF_IDS];
	const struct omcid_profile *p = &c->prof;
	const struct omcid_persona *d = p->base, *s = p->family;
	int ml = omcid_prof_role(p, OMCID_PK_MODEL), fl = omcid_prof_role(p, OMCID_PK_FAMILY);
	const struct omcid_persona *mq = ml < 0 ? NULL : omcid_prof_layer(p, (u32)ml);
	struct eff_fixed fx[3u * OMNG_PROW_MAX];
	struct chg_x cx = { rb };
	struct xcells xc = { .rb = rb, .p = p, .tm_modes = c->id.tm_owner ? NULL : p->base };
	struct pview v;
	char name[28], *rows_txt = NULL;
	const char *w;
	u32 n, nf, ne, nfx, nx, from_stack = 0, bit, leaves, bad;
	struct omcid_policy mstack;
	bool set, dev_set = false, shape_own;
	if (why && cap)
		why[0] = 0;
	memset(&mstack, 0, sizeof mstack);
	if (!c->from_uci)
		return x_refuse(why, cap, "omcid was started with a MIB file on its command line: it reads no configuration to export");
	view_build(&v, c, NULL);
	shape_own = p->shape_device && d && d->mib;
	nfx = eff_fixed(p, fx, (u32)ARRAY_LEN(fx), &from_stack);
	nx = from_stack;   /* (the owner's rows and the model's, then the family's held rows in force: the fold) */
	for (u32 i = from_stack; i < nfx; i++)
		nx += fx[i].fam_held;
	if (nx > OMNG_PROW_MAX)
		return x_refuse(why, cap, "the answer rows and the device's fixed answers are more than an export holds (32)");
	if (x_stack_mode_moved(p))
		return x_refuse(why, cap, "an attribute row changes a class whose stack rule depends on the OLT's maker: that rule "
				"cannot travel in the profile");
	if (x_rows_move(p, fx, nfx, from_stack, ml, fl, why, cap))
		return -1;
	/* the class entries a model document may hold (the loader's OMCID_LIB_CLASSES_MAX) — an export over them
	 * would not import; refused here, by name */
	bad = 0;
	if ((ne = x_classes(NULL, p, &bad)) > OMCID_LIB_CLASSES_MAX) {
		if (why && cap)
			snprintf(why, cap, "the profile states %u class entries, more than a model document holds (%u): it cannot be "
				 "exported", (unsigned)ne, (unsigned)OMCID_LIB_CLASSES_MAX);
		return -1;
	}
	if (bad) {   /* (an access no word of a class entry says — refused, never written without its word) */
		if (why && cap)
			snprintf(why, cap, "class %u attribute %u has an access no class entry can state: the profile cannot be exported",
				 (unsigned)(bad >> 8), (unsigned)(bad & 0xffu));
		return -1;
	}
	if (d && d->rows_named && d->inst) {
		char rw[OMCID_LIB_WHY_MAX];
		if (!(rows_txt = malloc(OMCID_LIB_ROWS_TEXT_MAX + 1u)))
			return x_refuse(why, cap, "out of memory");
		if (omcid_library_rows_text(d, rows_txt, OMCID_LIB_ROWS_TEXT_MAX + 1u, rw, sizeof rw) < 0) {
			free(rows_txt);
			if (why && cap)
				snprintf(why, cap, "the model's rows cannot be read again: %s", rw);
			return -1;
		}
	}
	/* the model's own `leaves` — read under the family the model names alone (prof_leaves),
	 * the family the export names: the importing unit sets the same statements of it aside — and every fact of the family the
	 * owner set aside (-family.K: the fold) */
	leaves = d && p->family_by == OMCID_FAM_MODEL ? d->leaves : 0u;
	for (u8 k = 0; s && k < OMCID_PF__N; k++)
		if (omcid_prof_family_kind(k) && x_fam_aside(p, fl, k))
			leaves |= 1u << k;
	if (d && d->local)
		strlcpy(name, d->name, sizeof name);
	else
		snprintf(name, sizeof name, "x_%.22s", d ? d->name : "profile");
	/* ---- library format 4: the device's ENTRY, then its MODEL — every model field resolved and folded ---- */
	rb->table_open(rb->u, "device");
	rb->str(rb->u, "name", name);
	rb->str(rb->u, "label", d ? d->label : "This module's own profile");
	if (d && d->oem)
		rb->str(rb->u, "oem", d->oem);
	rb->str(rb->u, "evidence", "provisional");
	rb->str(rb->u, "model", name);
	if (d && d->nadvice) {
		rb->array_open(rb->u, "router_advice");
		for (u32 i = 0; i < d->nadvice; i++)
			advice_render(rb, &d->advice[i], true);
		rb->array_close(rb->u);
	}
	rb->table_close(rb->u);
	rb->table_open(rb->u, "model");
	rb->str(rb->u, "id", name);
	/* (the family IN FORCE, whoever chose it — the model's or the serial's: the importing unit resolves the same family by
	 * the model, whatever its own serial) */
	if (s)
		rb->str(rb->u, "family", s->name);
	if (leaves) {
		rb->array_open(rb->u, "leaves");
		for (u8 k = 0; k < OMCID_PF__N; k++)
			if (leaves >> k & 1u)
				rb->str(rb->u, NULL, omcid_persona_fact_name(k));
		rb->array_close(rb->u);
	}
	/* the device's own modes (an OEM table's travel with the table: the import reads them from it) */
	if (d && d->nmodes && !d->modes_tab)
		x_modes(rb, d);
	else if (d && d->nmib_unknown) {
		rb->array_open(rb->u, "mib_not_known");
		for (u8 i = 0; i < d->nmib_unknown; i++)
			rb->str(rb->u, NULL, d->mib_unknown[i]);
		rb->array_close(rb->u);
	}
	/* the OEM table the base is built on — NAMED (id + the content hash), never carried: library data the firmware
	 * ships, which an owner's copy keeps receiving fixes of; the import resolves it from that module's library or refuses */
	if (d && d->oem_id) {
		rb->table_open(rb->u, "oem_tables");
		rb->str(rb->u, "id", d->oem_id);
		rb->hex(rb->u, "sha256", d->oem_sha, sizeof d->oem_sha);
		if (d->oem_label)
			rb->str(rb->u, "label", d->oem_label);
		rb->table_close(rb->u);
	}
	/* THE CELLS in force (format 4: the model's identity), every owner's value folded in */
	rb->table_open(rb->u, "cells");
	x_label(&xc, "256.1", c, OMCID_PL_VENDOR, &v.row[omcid_prof_row("vendor_id")].val);
	x_label(&xc, "257.1", c, OMCID_PL_EQUIP, &v.row[omcid_prof_row("equipment_id")].val);
	x_label(&xc, "256.2", c, OMCID_PL_VERSION, &v.row[omcid_prof_row("ont_version")].val);
	if (omcid_prof_model_on(p, OMCID_PF_SWIMG) && omcid_persona_picture(d)) {
		/* an ME 7 picture in force: both images, their flags and cells (the owner's typed version, what the OLT reads, folded
		 * into the picture) */
		for (u32 i = 0; i < 2u; i++) {
			char coord[12];
			snprintf(coord, sizeof coord, "7.%u.1", (unsigned)i);
			if (c->id.sw_set[i])
				x_cell_bytes(&xc, coord, c->id.sw[i], 14, NULL);
			else
				x_cell_bytes(&xc, coord, omcid_persona_cell(d, 7, (u16)i, 1)->bytes, 14,
					     omcid_persona_cell(d, 7, (u16)i, 1)->words);
			for (u8 a = 2; a <= 6; a++)
				x_cell_model(&xc, d, i, a);
		}
	} else {
		const char *sv[2] = { omcid_cfg_sw_text(c, 0, NULL), omcid_cfg_sw_text(c, 1, NULL) };
		const struct omcid_cell *r1 = d ? omcid_persona_cell(d, 7, 1, 5) : NULL, *h1 = d ? omcid_persona_cell(d, 7, 1, 6) : NULL;
		if (sv[1] && sv[0] && str_eq(sv[0], sv[1]) && !((r1 && r1->state == OMCID_CELL_VALUE) ||
								(h1 && h1->state == OMCID_CELL_VALUE)))
			sv[1] = NULL;
		for (u32 i = 0; i < 2u; i++) {
			char coord[12];
			u8 b[14];
			if (!sv[i])
				continue;
			(void)omng_ident_decode(sv[i], b, sizeof b);
			snprintf(coord, sizeof coord, "7.%u.1", (unsigned)i);
			x_cell_val(&xc, coord, b, sizeof b, x_words(&xc, coord), x_typed(sv[i], b, sizeof b));
			x_cell_model(&xc, d, i, 5);
			x_cell_model(&xc, d, i, 6);
		}
	}
	/* the numbers, resolved (the OMCC version even when the family gives it) */
	{
		const struct pv_row *r = &v.row[omcid_prof_row("omcc")];
		const struct omcid_cell *pc = d ? omcid_persona_cell(d, 257, 0, 3) : NULL;
		/* (the owner's -family.omcc folds as the model's own cell with the value in force — a model's cell is above its
		 * family's: the family states this cell alone, omcid_library.c cells_of) */
		if (r->val.known && r->from != OMCID_BY_LINE && (r->from != OMCID_BY_MODULE ||
				     (fl >= 0 && p->cell_sw[fl][omcid_prof_row("omcc")] == 2)))
			x_cell_num(&xc, "257.2", r->val.bytes[0], x_words(&xc, "257.2"));
		if (c->id.tm >= 0)
			x_cell_num(&xc, "256.4", (u32)c->id.tm, x_words(&xc, "256.4"));
		if (omcid_prof_from(p, "product_code") == OMCID_BY_PROFILE)
			x_cell_num(&xc, "257.3", (u32)c->id.product, NULL);
		else if (pc && pc->state == OMCID_CELL_VALUE)
			x_cell_num(&xc, "257.3", omcid_cell_num(pc), pc->words);
	}
	x_cells_rest(&xc);
	rb->table_close(rb->u);
	if (omcid_prof_from(p, "ident_pad") != OMCID_BY_MODULE)
		rb->str(rb->u, "ident_pad", c->id.pad_space ? "space" : "nul");
	if (omcid_prof_from(p, "card_identity") != OMCID_BY_MODULE)
		card_put(rb, c->id.card_src);
	if (omcid_prof_from(p, "iop_mask") != OMCID_BY_MODULE && v.row[omcid_prof_row("iop_mask")].val.known) {
		u32 m = 0;
		(void)parse_u32_full(v.row[omcid_prof_row("iop_mask")].val.text, 10, &m);
		rb->u32(rb->u, "iop_mask", m);
	}
	if (p->unsupported_from != OMCID_BY_MODULE)
		rb->str(rb->u, "unsupported", omcid_library_unsup_word(p->unsupported));
	if (p->dying_gasp_by != OMCID_BY_MODULE)
		rb->boolean(rb->u, "dying_gasp", p->dying_gasp);
	if (shape_own) {
		rb->str(rb->u, "mib_text", d->mib);
		if (c->xf.slot >= 0)
			rb->u32(rb->u, "pon_slot", (u32)c->xf.slot);
		if (c->xf.ip_hosts)
			rb->u32(rb->u, "ip_hosts", c->xf.ip_hosts);
	} else {
		if (c->tmpl_src != OMCID_SRC_AUTO)
			rb->str(rb->u, "module_mib", v.tmpl);
		else if (v.uni_type && (str_eq(v.uni_type, "veip") || c->uni_type[0] || (d && d->uni_type)))
			rb->str(rb->u, "uni_type", v.uni_type);
		if (c->tmpl_src == OMCID_SRC_AUTO && v.prx126)
			rb->str(rb->u, "veip_layout", "prx126");
		if (c->xf.slot >= 0 && !c->slot_row &&
		    !(v.prx126 && c->xf.slot == 14 && (!c->pon_slot[0] || c->slot_bad) && !(d && d->pon_slot)))
			rb->u32(rb->u, "pon_slot", (u32)c->xf.slot);
		if (c->xf.ip_hosts)
			rb->u32(rb->u, "ip_hosts", c->xf.ip_hosts);
	}
	if (rows_txt) {
		rb->str(rb->u, "mib_rows_text", rows_txt);
		rb->array_open(rb->u, "rows_in_force");
		for (u8 e = 0; e < 2u; e++)   /* (the rows' two evidence classes, in the key's order) */
			if (ml >= 0 && (omcid_prof_in(p, OMCID_PF_INSTANCES, (u32)ml, e ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL) ||
					(e && !rows_prov(d) && omcid_persona_consent_of(d))))
				rb->str(rb->u, NULL, e ? "provisional" : "model");
		rb->array_close(rb->u);
	}
	if (omcid_prof_model_on(p, OMCID_PF_ROUTER))
		rb->u32(rb->u, "router_point", d->router_cls);
	if (omcid_prof_model_on(p, OMCID_PF_SINK))
		x_ids(rb, "sink_classes", d->sink, d->nsink);
	if (omcid_prof_model_on(p, OMCID_PF_ME_TYPES))
		x_ids(rb, "me_types", d->me_types, d->nme_types);
	if (omcid_prof_model_on(p, OMCID_PF_READINGS)) {
		rb->array_open(rb->u, "test_readings");
		for (u32 i = 0; i < d->nreadings; i++) {
			const u8 b[2] = { (u8)(d->readings[i].value >> 8), (u8)d->readings[i].value };
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "type", d->readings[i].type);
			rb->hex(rb->u, "hex", b, 2);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	}
	if (fl >= 0 && !omcid_prof_own_rule(p)) {
		const struct omcid_persona *q = omcid_prof_layer(p, (u32)fl);
		if (stated_ev(q, OMCID_PF_POLICY, 0u) && !(leaves >> OMCID_PF_POLICY & 1u))
			mstack = q->policy;
	}
	if (memcmp(&p->policy, &mstack, sizeof mstack) ||
	    (p->policy_slot < OMCID_SLOTS && !is_family(p->layer[p->policy_slot / 2u].doc))) {
		rb->table_open(rb->u, "policy");
		for (u32 k = 0; k < OMCID_POL__N; k++)
			if (p->policy.slot[k])
				rb->str(rb->u, omcid_library_pol_name(k), omcid_library_pol_word(k, p->policy.slot[k]));
		if (p->policy.behaviours) {
			rb->array_open(rb->u, "behaviours");
			for (u32 i = 0; (w = omcid_library_behaviour_word(i, &bit)) != NULL; i++)
				if (p->policy.behaviours & bit)
					rb->str(rb->u, NULL, w);
			rb->array_close(rb->u);
		}
		rb->table_close(rb->u);
	}
	/* the class set: the device's own, the owner's persona_class rows folded in (a stated set as known_classes, else the
	 * classes it lacks as absent_classes) */
	dev_set = (ml >= 0 && (w_on(p, OMCID_PF_KNOWN, (u32)ml) || w_on(p, OMCID_PF_ABSENT, (u32)ml))) ||
		  x_fam_held_on(p, fl, OMCID_PF_KNOWN) || x_fam_held_on(p, fl, OMCID_PF_ABSENT);   /* (the fold) */
	if ((dev_set || p->ncls) && !(d && d->oem_known && !p->ncls)) {
		n = eff_class_set(p, ids, &set);
		if (set)
			x_ids_fact(rb, "known_classes", ids, n);
		else if (n)
			x_ids_fact(rb, "absent_classes", ids, n);
	}
	/* the refusal rows, the fixed answers (the owner's persona_answer rows first), the class facts (the owner's persona_attr
	 * rows laid over), the extended lengths — the device's own, with its held ones that are in force */
	/* (the model's rows in force, then the family's held rows in force by +family.refusals: the fold) */
	nf = 0;
	for (u32 pass = 0; pass < 2u; pass++) {
		const struct omcid_persona *q = pass ? (fl >= 0 ? omcid_prof_layer(p, (u32)fl) : NULL) : mq;
		int lq = pass ? fl : ml;
		for (u32 i = 0; q && i < q->nrefusals; i++) {
			if (!omcid_prof_in(p, OMCID_PF_REFUSALS, (u32)lq, q->refusals[i].evidence) ||
			    (pass && q->refusals[i].evidence != OMCID_PEV_PROVISIONAL))
				continue;
			if (!nf++)
				rb->array_open(rb->u, "refusals");
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "class", q->refusals[i].cls);
			actions_render(rb, q->refusals[i].actions);
			if (q->refusals[i].result >= 0)
				rb->u32(rb->u, "result", (u32)q->refusals[i].result);
			rb->table_close(rb->u);
		}
	}
	if (nf)
		rb->array_close(rb->u);
	if (nx) {
		rb->array_open(rb->u, "fixed_answers");
		for (u32 i = 0; i < nfx; i++) {
			if (i >= from_stack && !fx[i].fam_held)
				continue;
			rb->table_open(rb->u, NULL);
			rb->u32(rb->u, "class", fx[i].cls);
			rb->str(rb->u, "action", omcid_asked_action_name(fx[i].action));
			if (!fx[i].any_inst)
				rb->u32(rb->u, "instance", fx[i].inst);
			if (fx[i].mask)
				rb->u32(rb->u, "mask", fx[i].mask);
			rb->u32(rb->u, "result", fx[i].result);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
	}
	(void)x_classes(rb, p, NULL);
	for (u32 once = 0; once < 1u; once++) {
		/* (the model's in force, else the family's held one in force by +family.ext_lengths: the fold) */
		const struct omcid_persona *q = ml >= 0 && w_on(p, OMCID_PF_EXT_LEN, (u32)ml) ? mq :
						x_fam_held_on(p, fl, OMCID_PF_EXT_LEN) ? omcid_prof_layer(p, (u32)fl) : NULL;
		if (!q)
			continue;
		rb->table_open(rb->u, "ext_lengths");
		rb->array_open(rb->u, "v");
		for (u32 i = 0; i < q->next_len; i++) {
			rb->table_open(rb->u, NULL);
			actions_render(rb, q->ext_len[i].actions);
			if (q->ext_len[i].results) {
				rb->array_open(rb->u, "result");
				for (u32 r = 0; r <= 9; r++)
					if (q->ext_len[i].results & (1u << r))
						rb->u32(rb->u, NULL, r);
				rb->array_close(rb->u);
			}
			rb->u32(rb->u, "len", q->ext_len[i].len);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->table_close(rb->u);
		break;
	}
	rb->table_close(rb->u);
	/* ---- what it was made from, and the owner's changes over it ---- */
	rb->table_open(rb->u, "based_on");
	omcid_rb_kstr(rb, "name", d ? d->name : NULL);
	omcid_rb_kstr(rb, "key", d ? p->base_key : NULL);
	omcid_rb_kstr(rb, "label", d ? d->label : NULL);
	rb->table_close(rb->u);
	rb->array_open(rb->u, "changes");
	changes_walk(&v, chg_export, &cx);
	rb->array_close(rb->u);
	free(rows_txt);
	return 0;
}

int omcid_profile_export(const struct omcid_cfg *c, strbuf *out, char *why, size_t cap)
{
	struct omcid_rbjson j;
	const struct omcid_rb_ops *rb;
	int rc;
	sb_putc(out, '{');
	rb = omcid_rbjson_init(&j, out, false);
	rc = omcid_profile_export_rb(rb, c, why, cap);
	sb_puts(out, "}\n");
	if (rc == 0 && !sb_ok(out))
		rc = x_refuse(why, cap, "the export does not fit its buffer");
	return rc;
}
