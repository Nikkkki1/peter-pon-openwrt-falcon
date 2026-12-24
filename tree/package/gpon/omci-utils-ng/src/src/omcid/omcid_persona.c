/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_persona.h"
#include "omcid_profile.h"
#include "omcid_library.h"
#include "omcid_equip.h"    /* omcid_omcc_version: the version in force (a profile resolved without a run) */
#include "omcid_table.h"
#include "omcid_asked.h"    /* omcid_asked_action_name: the ONE action vocabulary */
#include "omcid_oltreq.h"   /* the resource refusal's syslog line */
#include "omcid_olt.h"      /* the mode in force, the OLT-G row */
#include "../common/omng_ident.h"
#include "../common/omng_line.h"   /* OMNG_LINE_DYING_GASP_NO_PERSONA */
#include "../config_onu/co_pure.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>

/* the RUNNING profile (omcid_profile_set keeps a copy) and what is derived from it once: the class facts a persona_attr row
 * of the owner's changes (one per class named), at stable addresses for the callers of omcid_persona_class_fact */
static struct omcid_profile g_run;
static bool g_have;
static struct omcid_lib_class g_merged[OMNG_PROW_MAX];
static u32 g_nmerged;
static char g_base_name[28];
#define RUN (g_have ? (const struct omcid_profile *)&g_run : NULL)
static struct omcid_persona_note g_note[OMCID_PERSONA_NOTES];
static u32 g_nnote, g_total;
static struct omcid_persona_refusal g_ref[OMCID_PERSONA_REFUSALS];
static u32 g_nref, g_rtotal;
static u64 (*g_now)(void);

void omcid_persona_clock_set(u64 (*now_ms)(void)) { g_now = now_ms; }

/* ------------------------------------------------------------------------------------------------------ selection */
/* an option text as config_onu reads it (trimmed, \xHH decoded: omng_ident.h) into n bytes, NUL-terminated */
static void ident_text(const char *raw, char *out, u32 n)
{
	char t[96];
	u8 b[24];
	u32 k;
	strlcpy(t, raw ? raw : "", sizeof t);
	co_trim(t);
	k = omng_ident_decode(t, b, n - 1u < sizeof b ? n - 1u : (u32)sizeof b);
	if (k > n - 1u)
		k = n - 1u;
	memcpy(out, b, k);
	out[k] = 0;
	explicit_bzero(t, sizeof t);
}

/* the identity of p's match list the decoded texts name, else NULL */
static const struct omcid_persona_id *ids_hit(const struct omcid_persona *p, const char *v, const char *e)
{
	for (u32 k = 0; p && k < p->nids; k++) {
		const struct omcid_persona_id *id = &p->ids[k];
		if (str_eq(v, id->vendor) && !strncmp(e, id->equip, strlen(id->equip)))
			return id;
	}
	return NULL;
}

/* the two option texts decoded as config_onu reads them; false = either absent or empty */
static bool ident_pair(const char *vendor, const char *equip, char v[5], char e[21])
{
	if (!vendor || !equip)
		return false;
	ident_text(vendor, v, 5);
	ident_text(equip, e, 21);
	return v[0] && e[0];
}

bool omcid_persona_automatic(const struct omcid_persona *p)
{
	return p && p->kind == OMCID_PK_MODEL && p->nids && p->evidence != OMCID_PEV_PROVISIONAL;
}

bool omcid_persona_consents(const struct omcid_persona *p)
{
	return p && (!omcid_persona_automatic(p) || p->pif);
}

bool omcid_persona_consent_of(const struct omcid_persona *d)
{
	if (d && d->rows_on_stated)
		return (d->rows_on & 2u) != 0;   /* (a profile document: the consent where it was exported) */
	return omcid_persona_consents(d);
}

const struct omcid_persona *omcid_persona_match_id(const char *vendor, const char *equip, const struct omcid_persona_id **id)
{
	char v[5], e[21];
	const struct omcid_library *lib = omcid_library_current();
	if (id)
		*id = NULL;
	if (!ident_pair(vendor, equip, v, e))
		return NULL;
	for (u32 i = 0; i < lib->ndev; i++) {
		/* only an AUTOMATIC device is the identity's (a provisional one is offered by name, never chosen) */
		const struct omcid_persona_id *hit = omcid_persona_automatic(&lib->p[i]) ? ids_hit(&lib->p[i], v, e) : NULL;
		if (hit) {
			const struct omcid_persona *d = omcid_library_entry(&lib->p[i]);   /* (read whole now) */
			if (id)
				*id = d ? ids_hit(d, v, e) : NULL;
			return d;
		}
	}
	return NULL;
}

const struct omcid_persona *omcid_persona_match(const char *vendor, const char *equip)
{
	return omcid_persona_match_id(vendor, equip, NULL);
}

int omcid_persona_ids_match(const struct omcid_persona *p, const char *vendor, const char *equip)
{
	char v[5], e[21];
	if (!p || p->kind != OMCID_PK_MODEL || !p->nids)
		return -1;
	return ident_pair(vendor, equip, v, e) && ids_hit(p, v, e) ? 1 : 0;
}

const struct omcid_persona *omcid_persona_device(const char *name)
{
	const struct omcid_library *lib = omcid_library_current();
	for (u32 i = 0; name && i < lib->ndev; i++)
		if (str_eq(lib->p[i].name, name))
			return omcid_library_entry(&lib->p[i]);
	return NULL;
}

const struct omcid_persona *omcid_persona_family_of(const char *prefix)
{
	const struct omcid_library *lib = omcid_library_current();
	if (!prefix || strlen(prefix) != 4)
		return NULL;
	for (u32 i = lib->ndev; i < lib->n; i++)
		for (u32 k = 0; k < lib->p[i].nmaker_codes; k++)
			if (str_eq(prefix, lib->p[i].maker_codes[k]))
				return &lib->p[i];
	return NULL;
}

bool omcid_persona_shape(const struct omcid_persona *p) { return p && p->mib; }

const struct omcid_persona *omcid_persona_find(const char *name) { return omcid_library_find(name); }

/* a FAMILY of the current library by name (a model's `family`), else NULL */
const struct omcid_persona *omcid_persona_family_named(const char *name)
{
	const struct omcid_library *lib = omcid_library_current();
	for (u32 i = lib->ndev; name && name[0] && i < lib->n; i++)
		if (str_eq(lib->p[i].name, name))
			return &lib->p[i];
	return NULL;
}

#define WORD_PREFIX "persona:"
const char *omcid_persona_mib_word(const struct omcid_persona *p)
{
	static char w[40];
	if (!p)
		return NULL;
	snprintf(w, sizeof w, WORD_PREFIX "%s", p->name);
	return w;
}

const char *omcid_persona_template(const char *word, u32 *len)
{
	const struct omcid_persona *run = omcid_persona_get();
	*len = 0;
	if (!word || strncmp(word, WORD_PREFIX, sizeof WORD_PREFIX - 1) || !run || !run->mib)
		return NULL;
	if (!str_eq(word + sizeof WORD_PREFIX - 1, run->name))
		return NULL;
	*len = run->mib_len;
	return run->mib;
}

static bool in_sorted(const u16 *a, u32 n, u16 v)
{
	u32 lo = 0, hi = n;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2u;
		if (a[mid] == v)
			return true;
		if (a[mid] < v)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return false;
}

int omcid_prof_role(const struct omcid_profile *p, u8 kind)
{
	for (u32 l = 0; p && l < p->nlayer; l++)
		if (p->layer[l].doc && p->layer[l].doc->kind == kind)
			return (int)l;
	return -1;
}

/* the evidence of a statement that is ONE object of a layer document (a whole fact); a row's is its own. A model's plain
 * fields (its sinks, router point, ME 7 picture, readings, ME types) have its entry's */
u8 omcid_persona_fact_ev(const struct omcid_persona *q, u8 kind)
{
	return kind == OMCID_PF_POLICY || kind == OMCID_PF_KNOWN || kind == OMCID_PF_SUCCESS || kind == OMCID_PF_ABSENT ||
	       kind == OMCID_PF_EXT_LEN ? q->fact_ev[kind] : q->evidence;
}

/* a whole fact `kind` of layer l is in force */
static bool whole_on(const struct omcid_profile *p, u8 kind, u32 l)
{
	const struct omcid_persona *q = omcid_prof_layer(p, l);
	return q && omcid_prof_in(p, kind, l, omcid_persona_fact_ev(q, kind));
}

/* a plain field of the MODEL layer (its sinks, router point, ME 7 picture, readings, ME types) is in force */
bool omcid_prof_model_on(const struct omcid_profile *p, u8 kind)
{
	int l = omcid_prof_role(p, OMCID_PK_MODEL);
	return l >= 0 && whole_on(p, kind, (u32)l);
}

bool omcid_prof_own_rule(const struct omcid_profile *p) { return p && p->unsupported != OMCID_UNSUP_DEFAULT; }

/* false = the stock ONT lacks the class: an owner's persona_class row says so; else a class set in force is stated and the
 * class is outside it (and not one of its success classes), or an absent_classes list in force names it */
bool omcid_prof_known(const struct omcid_profile *p, u16 cls)
{
	bool set = false, in = false;
	if (!p)
		return true;
	for (u32 i = 0; i < p->ncls; i++)
		if (p->cls[i].cls == cls)
			return p->cls[i].access == OMNG_PA_PRESENT;
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		if (whole_on(p, OMCID_PF_ABSENT, l) && in_sorted(q->absent, q->nabsent, cls))
			return false;
		if (whole_on(p, OMCID_PF_KNOWN, l)) {
			set = true;
			in = in || in_sorted(q->known, q->nknown, cls);
		}
		if (whole_on(p, OMCID_PF_SUCCESS, l))
			in = in || in_sorted(q->success, q->nsuccess, cls);
	}
	return !set || in;   /* no class set stated: assume the stock ONT has it (the user's rule) */
}

const struct omcid_refusal_row *omcid_prof_refusal(const struct omcid_profile *p, u16 cls, u8 action)
{
	if (!p || action >= 32)
		return NULL;
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		for (u32 i = 0; i < q->nrefusals; i++) {
			const struct omcid_refusal_row *r = &q->refusals[i];
			if (r->cls == cls && (r->actions & (1u << action)) && omcid_prof_in(p, OMCID_PF_REFUSALS, l, r->evidence))
				return r;
		}
	}
	return NULL;
}

u8 omcid_profile_pact(u8 pact)
{
	static const u8 A[OMNG_PACT__N] = { OMCI_ACT_CREATE, OMCI_ACT_DELETE, OMCI_ACT_SET, OMCI_ACT_GET, OMCI_ACT_GET_NEXT,
					    OMCI_ACT_GET_CURRENT, OMCI_ACT_SET_TABLE, OMCI_ACT_TEST };
	return pact < OMNG_PACT__N ? A[pact] : 0xffu;
}

/* how specifically a fixed answer names a request: -1 = it does not match; else the instance's own row before the class-wide
 * one, and at each a row naming the request's attribute mask before one naming none */
static int fixed_rank(bool any_inst, u16 rinst, u16 rmask, u16 inst, u16 mask)
{
	if ((!any_inst && rinst != inst) || (rmask && rmask != mask))
		return -1;
	return (any_inst ? 0 : 2) + (rmask ? 1 : 0);
}

bool omcid_prof_fixed(const struct omcid_profile *p, u16 cls, u8 action, u16 inst, u16 mask, u8 *result,
		      const struct omng_prow **row)
{
	const struct omng_prow *any = NULL;
	int best = -1;
	if (row)
		*row = NULL;
	if (!p)
		return false;
	/* the owner's rows first (R5), the most specific that matches */
	for (u32 i = 0; i < p->nanswer; i++) {
		const struct omng_prow *r = &p->answer[i];
		int k;
		if (r->cls != cls || omcid_profile_pact(r->action) != action)
			continue;
		k = fixed_rank(r->any_inst != 0, r->inst, r->mask, inst, mask);
		if (k > best) {
			best = k;
			any = r;
		}
	}
	if (any) {
		*result = any->result;
		if (row)
			*row = any;
		return true;
	}
	/* then each layer's fixed answers, top down (the model's, then the family's) */
	for (u32 l = 0; l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		const struct omcid_fixed_answer *fa = NULL;
		best = -1;
		for (u32 i = 0; i < q->nfixed; i++) {
			const struct omcid_fixed_answer *f = &q->fixed[i];
			int k;
			if (f->cls != cls || f->action != action || !omcid_prof_in(p, OMCID_PF_FIXED, l, f->evidence))
				continue;
			k = fixed_rank(f->any_inst, f->inst, f->mask, inst, mask);
			if (k > best) {
				best = k;
				fa = f;
			}
		}
		if (fa) {
			*result = fa->result;
			return true;
		}
	}
	return false;
}

bool omcid_persona_when(const struct omcid_persona *q, const struct omcid_lib_class *lc)
{
	struct omcid_olt_id row;
	if (lc->mode && (int)lc->mode - 1 != omcid_mode_of(q))
		return false;
	if (!lc->when)
		return true;
	omcid_olt_row(NULL, &row);
	return omcid_olt_cond_holds(lc->when, &row);
}

static const struct omcid_lib_class *lib_class_in(const struct omcid_profile *p, u32 l, u16 cls, bool now, bool *stated)
{
	const struct omcid_persona *q = omcid_prof_layer(p, l);
	*stated = false;
	for (u32 i = 0; q && i < q->nclasses; i++)
		if (q->classes[i].cls.class_id == cls && omcid_prof_in(p, OMCID_PF_CLASSES, l, q->classes[i].evidence)) {
			*stated = true;
			if (!now || omcid_persona_when(q, &q->classes[i]))
				return &q->classes[i];
		}
	return NULL;
}

const struct omcid_lib_class *omcid_prof_lib_class(const struct omcid_profile *p, u16 cls)
{
	for (u32 l = 0; p && l < p->nlayer; l++) {
		bool stated;
		const struct omcid_lib_class *lc = lib_class_in(p, l, cls, false, &stated);
		if (lc)
			return lc;
	}
	return NULL;
}

/* the RUN-TIME view (the answer rules): the entry in force (its mode, the release); a source stating the class for other modes / releases only
 * speaks for it (no fact: no later source answers) */
const struct omcid_lib_class *omcid_prof_lib_class_now(const struct omcid_profile *p, u16 cls)
{
	for (u32 l = 0; p && l < p->nlayer; l++) {
		bool stated;
		const struct omcid_lib_class *lc = lib_class_in(p, l, cls, true, &stated);
		if (stated)
			return lc;
	}
	return NULL;
}

/* omcid's model of the layout a class fact is laid on — the one the loader kept (def_on), else, for
 * a class no layer lays on one of omcid's layouts, THE ONE THE MODULE REGISTERS UNDER p's RUN (the layout seam:
 * omcid_layout_now's rule — the model's behaviour, else the OMCC version p runs, p->omcc_run: never the version in force when
 * the configuration is resolved, which the daemon sets after the resolve) */
u8 omcid_prof_attr_layout(const struct omcid_profile *p, u16 cls, const struct omcid_lib_class *lc)
{
	u8 n = lc && lc->def_on ? omcid_layout_of(cls, lc->def_on) : 0;
	if (!n)
		n = omcid_layout_under(cls, omcid_layout_behaviour(cls, p && (p->policy.behaviours & OMCID_PQ_DYN_PWR_LATER)),
				       p ? p->omcc_run : omcid_omcc_version());
	return n;
}
const struct omcid_model_class *omcid_prof_attr_model(const struct omcid_profile *p, u16 cls, const struct omcid_lib_class *lc)
{
	return omcid_model_layout(cls, omcid_prof_attr_layout(p, cls, lc));
}

/* THE OWNER'S ATTRIBUTE ROW LAID, by the class parser's own setters (omcid_library.h) — as an
 * entry of the class's own form (lc->restated: the member) states the attribute; mc = omcid's model of its layout
 * (omcid_prof_attr_model). `absent` HIDES, IT NEVER UNMAKES — the attribute is laid HELD (the class
 * parser's `unsupported`: absent for the OLT's Get, Set and upload; its access masks, its default and its place in a Create's
 * content kept), so the row cannot change what the module programs; over an attribute already absent (held, or one the record
 * lacks) it lays nothing (`same`). `r` / `rw` state the attribute WHOLE on every form: the OLT reads it, so it is
 * PRESENT (in the set, out of absent and of held), and its access */
u8 omcid_prof_attr_lay(struct omcid_lib_class *lc, const struct omcid_model_class *mc, const struct omng_prow *r)
{
	const struct omcid_model_attr *ma = omcid_model_attr(mc, r->attr);
	u16 bit = omci_attr_bit(r->attr), prop = ma ? ma->prop : 0u;
	bool rw = r->access == OMNG_PA_RW;
	switch (r->access) {
	case OMNG_PA_ABSENT:
		if (!(lc->absent & bit))
			omcid_library_attr_unsupported(lc, r->attr);
		return OMCID_RW_NONE;
	case OMNG_PA_PRESENT:
		omcid_library_attr_present(lc, r->attr);
		return OMCID_RW_NONE;
	default:
		break;
	}
	if (lc->restated) {
		/* the restatement item's word: R / RW, set by create as the word the entry states has it, else as omcid's class has it */
		bool sbc = ((lc->sbc_on | lc->sbc_off) & bit) ? (lc->sbc_on & bit) != 0 : (prop & OMCID_AP_SBC) != 0;
		omcid_library_attr_word(lc, r->attr, (u32)omcid_library_access_index(true, rw, sbc), (prop & OMCID_AP_RD) != 0);
		return OMCID_RW_NONE;
	}
	/* a bare entry or none: `present` (the OLT reads it) and the `access` item — the writability; neither says an attribute
	 * readable that omcid's class keeps from the OLT */
	if (!(prop & OMCID_AP_RD))
		return OMCID_RW_UNREADABLE;
	omcid_library_attr_present(lc, r->attr);
	omcid_library_attr_writable(lc, r->attr, rw);
	return OMCID_RW_NONE;
}

const struct omcid_lib_class *omcid_prof_class_fact(const struct omcid_profile *p, u16 cls, struct omcid_lib_class *tmp)
{
	const struct omcid_lib_class *lc = omcid_prof_lib_class(p, cls);
	const struct omcid_model_class *mc = NULL;
	bool any = false;
	for (u32 i = 0; p && tmp && i < p->nattr; i++) {
		const struct omng_prow *r = &p->attr[i];
		if (r->cls != cls)
			continue;
		if (!any) {
			if (lc) {
				*tmp = *lc;
			} else {
				memset(tmp, 0, sizeof *tmp);
				tmp->cls.class_id = cls;   /* (cls.attrs NULL: a class omcid models — the resolver takes no other) */
				tmp->evidence = OMCID_PEV_PROVISIONAL;
			}
			mc = omcid_prof_attr_model(p, cls, lc);
			if (!lc)   /* (laid on the layout the module registers under p's run: its export names it) */
				tmp->def_on = mc ? mc->fallback : NULL;
			any = true;
		}
		(void)omcid_prof_attr_lay(tmp, mc, r);   /* (p->attr holds the rows attr_row judged applied: each lays) */
	}
	return any ? tmp : lc;
}

const struct omcid_ext_len *omcid_prof_ext_len(const struct omcid_profile *p, u32 *n)
{
	for (u32 l = 0; p && l < p->nlayer; l++)
		if (whole_on(p, OMCID_PF_EXT_LEN, l)) {
			const struct omcid_persona *q = omcid_prof_layer(p, l);
			*n = q->next_len;
			return q->ext_len;
		}
	*n = 0;
	return NULL;
}

const char *omcid_profile_why_text(u8 why)
{
	static const char *const W[OMCID_PW__N] = {
		NULL, "provisional", "set aside", "shape not in force", "the profile answers by its own rule",
		"the model states its own", "no class set is stated with it", "the answer rule is the owner's choice",
		"the model leaves it", "not in force where the profile was exported",
	};
	return why < OMCID_PW__N ? W[why] : NULL;
}

const char *omcid_profile_row_why(u8 why)
{
	static const char *const W[OMCID_RW__N] = {
		NULL, NULL, "there are more rows than the option holds", "an earlier row already names it",
		"the module does not model that class", "that class has no such attribute", "it is so already",
		"neither the model nor the family states that fact", "that fact is not held back: it applies already",
		"a later row changes the same fact", "it changes nothing",
		"the module's class does not let the OLT read that attribute", "the model states that class per OLT",
		"the model states that class itself", "the profile's own class row hides that class",
	};
	return why < OMCID_RW__N ? W[why] : NULL;
}

/* ============================================================================================ the running profile */
/* TWO ROLES, TWO POINTERS. The MIB build (omcid_persona_mib_bind,
 * from mib_register_classes) registers the running base's classes and HOLDS that base until the next build. Until then
 * CLASS IDENTITY — the class entries the MIB points into: the entry a class is re-pointed to per OLT (omcid_persona_class,
 * omcid_persona_class_build, omcid_persona_variants) and the entry whose per-class facts a registered class reads
 * (omcid_persona_lib_of) — is the MIB's base (cls_src), whatever the configuration adopted since names;
 * LIVE FACTS — everything else of the base (its fixed answers, quirks, refusals, class facts, label values: what a reload the
 * plan applies at once changes) — are the running profile's base, the configuration's newest.
 * A re-registration unbinds first (omcid_persona_mib_unbind, omcid_rereg_teardown) and the new base's classes are registered at
 * its build. An unchanged base is never held again */
static const struct omcid_persona *g_mib_base;
static bool g_mib_live;

void omcid_profile_set(const struct omcid_profile *p)
{
	const char *name = p && p->base ? p->base->name : "";
	/* the same base (by name: a reloaded library holds it at another address) keeps its record */
	bool same = str_eq(name, g_base_name);
	const struct omcid_persona *nb = p ? p->base : NULL;
	/* the running profile HOLDS what it points into (omcid_library.h): the new first, then the old let go — and an
	 * unchanged one neither held nor let go again (a reload that changes nothing touches no count) */
	if (nb != (g_have ? g_run.base : NULL)) {
		omcid_library_hold(nb);
		if (g_have)
			omcid_library_release(g_run.base);
	}
	if (p) {
		omcid_library_hold(p->family);
		omcid_library_hold(p->matched);
	}
	if (g_have) {
		omcid_library_release(g_run.family);
		omcid_library_release(g_run.matched);
	}
	g_have = p != NULL;
	if (p)
		g_run = *p;   /* (its base: the LIVE facts; the class identity stays the MIB's, cls_src) */
	else
		memset(&g_run, 0, sizeof g_run);
	strlcpy(g_base_name, name, sizeof g_base_name);
	/* the class facts the owner's persona_attr rows change, once (one entry per class a row names) */
	g_nmerged = 0;
	for (u32 i = 0; g_have && i < g_run.nattr; i++) {
		u16 cls = g_run.attr[i].cls;
		bool seen = false;
		for (u32 k = 0; k < g_nmerged; k++)
			seen = seen || g_merged[k].cls.class_id == cls;
		if (!seen && g_nmerged < ARRAY_LEN(g_merged) && omcid_prof_class_fact(&g_run, cls, &g_merged[g_nmerged]))
			g_nmerged++;
	}
	if (!same)
		omcid_persona_record_reset();
}

const struct omcid_profile *omcid_profile_get(void) { return RUN; }

void omcid_persona_record_reset(void)
{
	g_nnote = g_total = 0;
	memset(g_note, 0, sizeof g_note);
	g_nref = g_rtotal = 0;
	memset(g_ref, 0, sizeof g_ref);
}

const struct omcid_persona *omcid_persona_get(void) { return g_have ? g_run.base : NULL; }

bool omcid_persona_shape_in_force(void) { return g_have && g_run.shape_device; }

static const u16 ENGINE_OWNED[] = { 11, 83, 262, 277, 278, 287, 288, 289, 329 };
static const u16 MODULE_MADE[] = { 46, 48, 49, 50, 79, 303, 304 };

bool omcid_engine_owned(u16 cls) { return in_sorted(ENGINE_OWNED, (u32)ARRAY_LEN(ENGINE_OWNED), cls); }
bool omcid_module_made(u16 cls) { return in_sorted(MODULE_MADE, (u32)ARRAY_LEN(MODULE_MADE), cls); }

bool omcid_module_keeps(u16 cls)
{
	return omcid_engine_owned(cls) || omcid_module_made(cls) || omci_me_class_find(cls) != NULL;
}

/* the base's compiled rows (its attached copy's, omcid_library_attach) and the model layer's index; NULL = none */
static const struct omcid_inst *run_inst(int *layer)
{
	const struct omcid_persona *d = omcid_persona_get();
	int l = omcid_prof_role(RUN, OMCID_PK_MODEL);
	*layer = l;
	return d && l >= 0 ? d->inst : NULL;
}

bool omcid_persona_module_gives(u16 cls)
{
	int l;
	const struct omcid_inst *in;
	if (omcid_engine_owned(cls))
		return true;
	in = run_inst(&l);
	return in && in_sorted(in->ids_alone, in->nids_alone, cls);
}

/* a row is IN FORCE: its evidence's slot of the model layer is on for the instances kind (omcid_profile.h R6 (A): held while
 * provisional on an automatic model, set aside by the owner's -device.instances) */
static bool row_on(const struct omcid_inst_row *r, int l)
{
	return omcid_prof_in(RUN, OMCID_PF_INSTANCES, (u32)l, r->evidence);
}

/* the row holds in mode k of its model (bit k = its mode k; 0 = every mode) — the ONE test, for the build (below) and for the
 * shape step's slot (omcid_persona_row_slot) */
static bool row_holds(const struct omcid_inst_row *r, int k)
{
	return !r->modes || (k >= 0 && k < 8 && (r->modes >> k & 1u));
}

/* the row holds in the base's mode in force */
static bool row_in_mode(const struct omcid_inst_row *r)
{
	return row_holds(r, omcid_mode_of(omcid_persona_get()));
}

int omcid_persona_row_slot(const struct omcid_profile *p, u16 cls)
{
	const struct omcid_persona *d = p ? p->base : NULL;
	int l = omcid_prof_role(p, OMCID_PK_MODEL), k = -1;
	bool k_read = false;
	if (!d || !d->inst || d->inst->beside_text || l < 0)
		return -1;
	for (u32 i = 0; i < d->inst->nrows; i++) {
		const struct omcid_inst_row *r = &d->inst->rows[i];
		if (r->cls != cls || r->parent || !omcid_prof_in(p, OMCID_PF_INSTANCES, (u32)l, r->evidence))
			continue;
		if (r->modes && !k_read) {   /* (the kept record is read only for a row that names modes) */
			k = omcid_mode_for(d, omcid_olt_kept());
			k_read = true;
		}
		if (!row_holds(r, k))
			continue;
		for (u32 j = 0; j < r->nids; j++)
			if ((r->ids[j] & 0xffu) == 0x01u)
				return (int)(r->ids[j] >> 8);
	}
	return -1;
}

bool omcid_persona_rows_whole(const struct omcid_persona *d) { return d && d->inst && !d->inst->beside_text; }

static bool inst_whole(const struct omcid_inst *in, int l)
{
	for (u32 i = 0; i < in->nrows; i++)
		if (!row_on(&in->rows[i], l))
			return false;
	return omcid_persona_rows_whole(omcid_persona_get()) || omcid_persona_shape_in_force();
}

static bool in_list(const u16 *a, u32 n, u16 v)
{
	for (u32 i = 0; i < n; i++)
		if (a[i] == v)
			return true;
	return false;
}

/* THE MODEL STATES class cls IN FORCE (it gives the class): a row of the class in force — in any mode: a class with a row in
 * any mode is stated in every mode, empty where none of its rows holds — or its not_created, while the statement is whole (the
 * compiled form keeps no evidence of its own for it) */
bool omcid_persona_inst_states(u16 cls)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	if (!in)
		return false;
	for (u32 i = 0; i < in->nrows; i++)
		if (in->rows[i].cls == cls)
			return row_on(&in->rows[i], l);   /* (one evidence a class: every row of it the same) */
	return in_list(in->not_created, in->nnot_created, cls) && inst_whole(in, l);
}

static bool inst_decodes(const struct omcid_inst *in, int l, u16 cls)
{
	for (u32 i = 0; i < in->nrows; i++)
		if (in->rows[i].cls == cls)
			return row_on(&in->rows[i], l);
	if (in_list(in->not_created, in->nnot_created, cls))
		return inst_whole(in, l);
	if (in_list(in->not_decoded, in->nnot_decoded, cls))
		return false;
	if (!omcid_persona_rows_whole(omcid_persona_get()))
		return omcid_persona_shape_in_force();
	return !in->nnot_decoded && inst_whole(in, l);
}

static bool parent_takes(const struct omcid_inst_row *r, u16 k, u16 inst)
{
	return !in_list(r->parents[k].except, r->parents[k].nexcept, inst);
}

/* the `parent` row r gives instance inst of its class in mib: an EXISTING parent of the id (a ME of one of its parent classes in
 * the MIB) that except_ids does not name — the closure's and the companions' one rule */
static bool parent_gives(const struct omcid_inst_row *r, struct mib *mib, u16 inst)
{
	for (u16 k = 0; mib && k < r->nparents; k++)
		if (mib_me_find(mib, r->parents[k].cls, inst) && parent_takes(r, k, inst))
			return true;
	return false;
}

/* a row in force, holding in the mode in force, GIVES instance inst of class cls: a listed id, or under `parent` the id of an
 * existing parent (a ME of a parent class of the row in the MIB) that except_ids does not name */
static bool inst_gives(const struct omcid_inst *in, int l, struct mib *mib, u16 cls, u16 inst)
{
	for (u32 i = 0; i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		if (r->cls != cls || !row_on(r, l) || !row_in_mode(r))
			continue;
		if (!r->parent) {
			if (in_list(r->ids, r->nids, inst))
				return true;
			continue;
		}
		if (parent_gives(r, mib, inst))
			return true;
	}
	return false;
}

bool omcid_persona_instances_closed(struct mib *mib, u16 cls, u16 inst)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	if (!in)
		return omcid_persona_shape_in_force();
	return inst_decodes(in, l, cls) && !inst_gives(in, l, mib, cls, inst);
}

bool omcid_persona_row_unheld(struct mib *mib, u16 cls, u16 inst)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	return in && mib && !mib_me_find(mib, cls, inst) &&
	       inst_gives(in, l, mib, cls, inst);
}

bool omcid_persona_inst_line(u16 cls, bool model_text)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	if (!in)
		return true;
	if (model_text)
		return !omcid_persona_module_gives(cls);
	if (omcid_shown_over_owned(cls) && !omcid_persona_rows_whole(omcid_persona_get()))
		return true;
	return omcid_persona_module_gives(cls) || !inst_decodes(in, l, cls);
}

bool omcid_persona_inst_line_at(struct mib *mib, u16 cls, u16 inst)
{
	if (omcid_engine_owned(cls) || !omcid_persona_module_gives(cls))
		return true;
	return !omcid_persona_instances_closed(mib, cls, inst);
}

bool omcid_persona_row_hides(u16 cls, u16 inst)
{
	int l, k = omcid_mode_of(omcid_persona_get());
	const struct omcid_inst *in = run_inst(&l);
	if (!in || omcid_engine_owned(cls) || !omcid_persona_module_gives(cls))
		return false;
	for (u32 i = 0; i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		if (r->cls != cls || r->parent || !row_on(r, l) || !row_in_mode(r) || !in_list(r->ids, r->nids, inst) || !r->not_uploaded)
			continue;
		if (!r->nu_modes || (k >= 0 && k < 8 && (r->nu_modes >> k & 1u)))
			return true;
	}
	return false;
}

u32 omcid_persona_inst_nrows(void)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	return in ? in->nrows : 0;
}

int omcid_persona_tm_presented(void)
{
	const struct omcid_persona *b = omcid_persona_get();
	int k = b ? omcid_mode_of(b) : -1;
	if (!b || !b->ntm_mode || k < 0 || k >= (int)b->nmodes || !b->modes[k].name)
		return -1;
	for (u8 i = 0; i < b->ntm_mode; i++)
		if (str_eq(b->tm_mode[i], b->modes[k].name))
			return b->tm_mode_v[i];
	return -1;
}

const struct omcid_inst_row *omcid_persona_shown_row(u32 i, bool *hidden)
{
	int l, k = omcid_mode_of(omcid_persona_get());
	const struct omcid_inst *in = run_inst(&l);
	const struct omcid_inst_row *r;
	if (!in || i >= in->nrows)
		return NULL;
	r = &in->rows[i];
	if (r->parent || !row_on(r, l) || !row_in_mode(r))
		return NULL;
	if (hidden)
		*hidden = r->not_uploaded && (!r->nu_modes || (k >= 0 && k < 8 && (r->nu_modes >> k & 1u)));
	return r;
}

/* the model's generated text of evidence ev (OMCID_PEV_MODEL / _PROVISIONAL) while its rows of that evidence are in force (a
 * held or set-aside text loads nothing), else NULL */
const char *omcid_persona_inst_text(u8 ev, u32 *len)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	u32 k = ev == OMCID_PEV_PROVISIONAL ? 1u : 0u;
	if (!in || !in->text[k] || !omcid_prof_in(RUN, OMCID_PF_INSTANCES, (u32)l, ev))
		return NULL;
	*len = in->text_len[k];
	return in->text[k];
}


static const struct me_attr *attr_numbered(const struct me_class *k, u8 n)
{
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			return &k->attrs[i];
	return NULL;
}

u16 omcid_persona_image_lay(const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img)
{
	const struct omcid_lib_class *lc;
	if (!k || !img || omcid_persona_module_gives(cls))
		return 0;
	lc = omcid_persona_lib_of(k);   /* the instance's class is the model's own: its entry */
	if (!lc)
		lc = omcid_persona_class_fact(cls);
	return omcid_persona_image_of(lc, k, cls, inst, keep, img);
}

u16 omcid_persona_image_of(const struct omcid_lib_class *lc, const struct me_class *k, u16 cls, u16 inst, u16 keep, u8 *img)
{
	const struct me_class *from;
	u16 laid = 0;
	if (!lc || !lc->def || !k || !img || !(from = lc->def_on))
		return 0;
	for (u8 i = 0; i < k->nattr; i++) {
		const struct me_attr *at = &k->attrs[i], *src;
		u16 bit = omci_attr_bit(at->number);
		if (!(lc->def_mask & bit) || (keep & bit))
			continue;
		if (profile_field_cell(cls, inst, at->number))
			continue;
		/* (a table attribute; below, an attribute of another width — a default is never read into another attribute's bytes.
		 * The loader refuses a default at a table attribute (omcid_library.c def_attr_at) and lays a restatement's at omcid's
		 * own widths (one_class refuses another size; gen_oem_classes leaves out what a registered layout holds at another
		 * width), and a class of the model's own registered for it is laid into itself. The width test decides where
		 * the instance's class is omcid's while the entry in force lays its class out itself (`replaces`, a MIB-alone record):
		 * the default policy's instance (omcid_accept.c acc_image: omcid's stand-in), an OLT's Create under a model whose
		 * statement of the class is not in force (rows held or not decoded — no shipped table has such an entry with a
		 * non-zero default: CIG's three are under its text, all zero), or a reload that changed the model before the MIB was
		 * rebuilt) */
		if (k->tbl && (k->tbl->tbl_mask & bit))
			continue;
		src = attr_numbered(from, at->number);
		if (!src || src->size != at->size || (u32)at->offset + at->size > OMCID_ME_DATA_MAX ||
		    (u32)src->offset + src->size > OMCID_ME_DATA_MAX)
			continue;
		memcpy(img + at->offset, lc->def + src->offset, at->size);
		laid |= bit;
	}
	return laid;
}

/* what a row STATES A VALUE at, the mask moment (b) keeps: what it names but its per-unit attributes */
static u16 row_states(const struct omcid_inst_row *r)
{
	return (u16)(r->named & ~r->unit);
}

/* (b) on a line of the model's generated text: the row in force, holding in the mode in force, whose ids hold inst — what it
 * STATES A VALUE at (row_states, and that id's `named_by_id` beside it) kept, the class's defaults at every other attribute of
 * img. No such row: nothing laid (the compile writes a line for every id of a row in force: none is guessed) */
void omcid_persona_row_image(const struct me_class *k, u16 cls, u16 inst, u8 *img)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	for (u32 i = 0; in && i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		u16 named;
		if (r->cls != cls || r->parent || !row_on(r, l) || !row_in_mode(r) || !in_list(r->ids, r->nids, inst))
			continue;
		named = row_states(r);
		for (u16 b = 0; b < r->nbyid; b++)
			if (r->byid[b].id == inst)
				named |= r->byid[b].named;
		(void)omcid_persona_image_lay(k, cls, inst, named, img);
		return;
	}
}

#define COMPANION_DEPTH 8u   /* a companion beside a companion: the deepest chain made (no committed decode has one — no parent
                                class of theirs is a companion's class) */

/* the row's class is one the mechanism makes */
static bool row_makes(const struct omcid_inst_row *r, int l)
{
	return r->parent && row_on(r, l) && row_in_mode(r) && !omcid_persona_module_gives(r->cls) &&
	       !omcid_module_made(r->cls);
}

/* the row makes a companion beside parent (pcls, pinst): one of its parent classes, the id not among that parent's except_ids */
static bool row_beside(const struct omcid_inst_row *r, int l, u16 pcls, u16 pinst)
{
	if (!row_makes(r, l))
		return false;
	for (u16 k = 0; k < r->nparents; k++)
		if (r->parents[k].cls == pcls && parent_takes(r, k, pinst))
			return true;
	return false;
}

/* the attribute of class k that holds row value v (its number, its exact width); NULL = none: nothing is guessed */
static const struct me_attr *value_attr(const struct me_class *k, const struct omcid_inst_val *v)
{
	const struct me_attr *at = NULL;
	for (u8 i = 0; i < k->nattr; i++)
		if (k->attrs[i].number == v->attr)
			at = &k->attrs[i];
	return at && at->size == v->len && at->offset + at->size <= OMCID_ME_DATA_MAX ? at : NULL;
}

static bool lay_values(const struct me_class *k, const struct omcid_inst_row *r, u16 inst, u16 keep, u16 skip, u8 *img)
{
	for (u16 v = 0; v < r->nvals; v++)
		if (!value_attr(k, &r->vals[v]))
			return false;
	(void)omcid_persona_image_lay(k, r->cls, inst, (u16)(keep | skip), img);
	for (u16 v = 0; v < r->nvals; v++) {
		const struct me_attr *at = value_attr(k, &r->vals[v]);
		if (skip & omci_attr_bit(at->number))
			continue;
		memcpy(img + at->offset, r->vals[v].bytes, at->size);
	}
	return true;
}

/* the companion's image: the class's defaults and the row's values over zeros (moment (b): before the instance is made from it) */
static bool companion_image(const struct me_class *k, const struct omcid_inst_row *r, u16 inst, u8 *img)
{
	memset(img, 0, OMCID_ME_DATA_MAX);
	return lay_values(k, r, inst, row_states(r), 0, img);
}

static void companions_of(struct omci_ctx *ctx, struct mib *mib, u16 pcls, u16 pinst, u32 depth);

/* a parent of the `parent` row r at id inst is SHOWN: an instance of one of its parent classes in mib, the id not among that
 * parent's except_ids, whose OWN hidden bit is clear (OMCI_ME_F_NO_UPLOAD: a template's hidden line, a class init that hides its
 * instance, a hidden row or companion) — the instance's bit, never its class's upload property nor the answer word's denial */
static bool parent_shown(const struct omcid_inst_row *r, struct mib *mib, u16 inst)
{
	for (u16 k = 0; k < r->nparents; k++) {
		const struct me *p = mib_me_find(mib, r->parents[k].cls, inst);
		if (p && parent_takes(r, k, inst) && !(p->flags & OMCI_ME_F_NO_UPLOAD))
			return true;
	}
	return false;
}

/* the companion of row r beside the parent of id inst (pcls: its class, for the log), made as a line is; then its own */
static void companion_make(struct omci_ctx *ctx, struct mib *mib, const struct omcid_inst_row *r, u16 pcls, u16 inst,
			   u32 depth)
{
	u8 img[OMCID_ME_DATA_MAX];
	const struct me_class *k;
	int k_mode = omcid_mode_of(omcid_persona_get()), err = 0;
	bool hide = r->not_uploaded &&
		    (!r->nu_modes || (k_mode >= 0 && k_mode < 8 && (r->nu_modes >> k_mode & 1u)));
	if (mib_me_find(mib, r->cls, inst))
		return;   /* there already: beside another parent of the row, or the OLT created it */
	hide = hide || !parent_shown(r, mib, inst);
	k = mib_class_lookup(mib, r->cls);
	if (!k || !companion_image(k, r, inst, img)) {
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] ME %u (instance 0x%04x), which the model's device makes beside ME %u, "
				 "was not made: its class has no attribute for one of the model's values", (unsigned)r->cls,
				 (unsigned)inst, (unsigned)pcls);
		return;
	}
	if (!mib_me_create_ex(ctx, mib, r->cls, inst, OMCID_MECREATE_ACTIVE | (hide ? OMCID_MECREATE_HIDDEN : 0u), img, &err)) {
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] ME %u (instance 0x%04x), which the model's device makes beside ME %u, "
				 "was not made (error %d)", (unsigned)r->cls, (unsigned)inst, (unsigned)pcls, err);
		return;
	}
	companions_of(ctx, mib, r->cls, inst, depth + 1u);
}

/* every companion beside the parent (pcls, pinst) the MIB now holds */
static void companions_of(struct omci_ctx *ctx, struct mib *mib, u16 pcls, u16 pinst, u32 depth)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	if (!in || depth >= COMPANION_DEPTH)
		return;
	for (u32 i = 0; i < in->nrows; i++)
		if (row_beside(&in->rows[i], l, pcls, pinst))
			companion_make(ctx, mib, &in->rows[i], pcls, pinst, depth);
}

void omcid_persona_companions_made(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst)
{
	companions_of(ctx, mib, cls, inst, 0);
}

void omcid_persona_companions_build(struct omci_ctx *ctx, struct mib *mib)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	for (u32 i = 0; in && i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		if (!row_makes(r, l))
			continue;
		for (u16 k = 0; k < r->nparents; k++)
			for (struct me *p = mib_me_next(mib, r->parents[k].cls, NULL); p; p = mib_me_next(mib, p->class_id, p))
				if (parent_takes(r, k, p->instance))
					companion_make(ctx, mib, r, p->class_id, p->instance, 0);
	}
}

void omcid_persona_companions_gone(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	for (u32 i = 0; in && i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		if (row_beside(r, l, cls, inst) && mib_me_find(mib, r->cls, inst) &&
		    !parent_gives(r, mib, inst))
			(void)mib_me_delete_ex(ctx, mib, r->cls, inst);
	}
}

static const struct omcid_inst_row *companion_row(struct mib *mib, const struct me *me, u32 *from)
{
	int l;
	const struct omcid_inst *in;
	if (!me || !me->cls || !omcid_module_made(me->class_id) || !(in = run_inst(&l)) ||
	    omcid_persona_module_gives(me->class_id))
		return NULL;
	for (u32 i = *from; i < in->nrows; i++) {
		const struct omcid_inst_row *r = &in->rows[i];
		if (r->cls != me->class_id || !r->parent || !row_on(r, l) ||
		    !row_in_mode(r) || !parent_gives(r, mib, me->instance))
			continue;
		*from = i + 1u;
		return r;
	}
	return NULL;
}

void omcid_persona_companion_lay(struct mib *mib, const struct me *me, u8 *img)
{
	const struct omcid_inst_row *r;
	u32 from = 0;
	while ((r = companion_row(mib, me, &from)) != NULL)
		/* moment (c): the class entry's defaults under the row's values, the same image at the same moments (lay_values) */
		if (!lay_values(me->cls, r, me->instance, r->named, 0, img))
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] ME %u (instance 0x%04x), which the module makes, holds none of the "
					 "model's values: its class has no attribute for one of them", (unsigned)me->class_id,
					 (unsigned)me->instance);
}

void omcid_persona_companion_present(struct mib *mib, const struct me *me, u8 *img)
{
	const struct omcid_inst_row *r;
	u32 from = 0;
	u16 wr = 0;
	bool first = true;
	while ((r = companion_row(mib, me, &from)) != NULL) {
		if (first) {
			for (u8 i = 0; i < me->cls->nattr; i++) {
				struct omcid_attr_shown sh;
				omcid_attr_shown(mib, me->cls, me->cls->attrs[i].number, &sh);
				if (sh.writable)
					wr |= omci_attr_bit(me->cls->attrs[i].number);
			}
			first = false;
		}
		(void)lay_values(me->cls, r, me->instance, r->named, wr, img);   /* (all or none; the making said it once) */
	}
}

bool omcid_persona_companion_hidden(struct mib *mib, const struct me *me)
{
	int l;
	return me && omcid_module_made(me->class_id) && run_inst(&l) &&
	       omcid_persona_instances_closed(mib, me->class_id, me->instance);
}

static bool model_gives(const struct omcid_persona *d, u16 cls)
{
	if (!omcid_persona_rows_whole(d))
		return true;
	if (!omcid_class_nlayouts(cls))
		return true;
	return omcid_persona_inst_states(cls) && !omcid_persona_module_gives(cls) &&
	       !omcid_module_made(cls);
}

static bool keeps_driven(const struct omcid_persona *d, const struct omcid_lib_class *lc)
{
	return omcid_persona_rows_whole(d) && lc->cls.attrs && !lc->added &&
	       omcid_module_keeps(lc->cls.class_id);
}

/* an entry of the running model's class tables REGISTERS as its own class: it has a layout, it is not one keeps_driven keeps, and
 * a known-false entry's layout — the class for the MIB alone — only where the model's ROWS state the class in force. (A table
 * document is one per build and carries what every model naming it gives together — lib_dist.table_templates —, so a text model
 * sharing it with a row model reads the union's MIB-alone layouts too: it registers none of them) */
static bool entry_own(const struct omcid_persona *d, const struct omcid_lib_class *lc)
{
	return lc->cls.attrs && !keeps_driven(d, lc) &&
	       (!lc->unknown || (d->inst && omcid_persona_inst_states(lc->cls.class_id)));
}

/* the class registered for class_id is the model's FOR THE MIB ALONE (the record's layout of a known-false entry in force): its
 * instances stored and uploaded, every OLT request naming it answered as for a class the stock ONT does not know */
bool omcid_persona_mib_alone(u16 class_id)
{
	const struct me_class *k = omcid_persona_class(class_id);
	const struct omcid_lib_class *lc = k ? omcid_persona_lib_of(k) : NULL;
	return lc && lc->unknown;
}

u8 omcid_persona_unsupported(void) { return g_have ? g_run.unsupported : (u8)OMCID_UNSUP_DEFAULT; }

bool omcid_persona_replaces_policy(void) { return omcid_prof_own_rule(RUN); }

static const struct omcid_policy g_no_policy;   /* no persona: every slot the module's own, no behaviour */

const struct omcid_policy *omcid_persona_policy(void) { return g_have ? &g_run.policy : &g_no_policy; }

u8 omcid_persona_slot(u32 slot) { return slot < OMCID_POL__N ? omcid_persona_policy()->slot[slot] : 0u; }

bool omcid_persona_quirk(u32 q) { return g_have && (g_run.policy.behaviours & q) == q; }

#define A_(x) (1u << OMCI_ACT_##x)
static const struct omcid_ext_len g988_len[] = {
	{ A_(CREATE), 0, 3 },
	{ A_(SET), 0, 5 },
	{ A_(GET) | A_(GET_CURRENT), 0, 7 },
	{ A_(GET_NEXT), 0, 3 },
	{ A_(GET_ALL_ALARMS) | A_(MIB_UPLOAD) | A_(SW_DL_SECTION) | A_(SW_DL_END), 0, 2 },
	{ A_(SW_DL_START), 0, 3 },
	{ A_(DELETE) | A_(MIB_RESET) | A_(TEST) | A_(SW_ACTIVATE) | A_(SW_COMMIT) | A_(SYNC_TIME) | A_(REBOOT) | A_(SET_TABLE), 0, 1 },
};
#undef A_

/* an EXTENDED answer's content length as the stock ONT's stack builds it — the table in force
 * (omcid_prof_ext_len: the base's rows when it states them, else the stack's unless the profile answers by its own rule),
 * else G.988's. The values an answer carries (Get, Get current data, Get next) follow the header the row sizes; any other
 * answer is exactly the row's length; an answer no row of the table in force names keeps its length */
void omcid_persona_ext_shape(const struct omci_msg *m, struct omci_rsp *r)
{
	const struct omcid_ext_len *t;
	u32 n = 0;
	if (!m || !r || !m->extended || r->overflow)
		return;
	t = omcid_prof_ext_len(RUN, &n);
	if (!t || !n) {
		t = g988_len;
		n = (u32)ARRAY_LEN(g988_len);
	}
	for (u32 i = 0; i < n; i++) {
		const struct omcid_ext_len *x = &t[i];
		bool values = m->action == OMCI_ACT_GET || m->action == OMCI_ACT_GET_CURRENT || m->action == OMCI_ACT_GET_NEXT;
		if (!(x->actions & (1u << m->action)) ||
		    (x->results && (!r->clen || r->content[0] > 9u || !(x->results & (1u << r->content[0])))))
			continue;
		if (r->clen < x->len) {
			memset(r->content + r->clen, 0, x->len - r->clen);
			r->clen = x->len;
		} else if (!values) {
			r->clen = x->len;
		}
		return;
	}
}

/* the stock ONT's own facts about class cls: the library's entry in force (the base's first, then the stack's), with the
 * owner's persona_attr rows of that class laid over it (R5) */
const struct omcid_lib_class *omcid_persona_class_fact(u16 cls)
{
	for (u32 k = 0; k < g_nmerged; k++)
		if (g_merged[k].cls.class_id == cls)
			return &g_merged[k];
	return omcid_prof_lib_class_now(RUN, cls);
}

/* the class entries IN FORCE that state a service (`service`: omcid_persona.h svc_tp) — each class once,
 * its entry the fact in force (omcid_persona_class_fact: the owner's merged entry first, then the first layer stating it in force)
 * -> how many into out (at most max) */
u32 omcid_persona_service_classes(const struct omcid_lib_class **out, u32 max)
{
	u32 n = 0;
	for (u32 l = 0; g_have && l < RUN->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(RUN, l);
		for (u32 i = 0; q && i < q->nclasses && n < max; i++) {
			const struct omcid_lib_class *f = omcid_persona_class_fact(q->classes[i].cls.class_id);
			bool seen = false;
			for (u32 k = 0; k < n; k++)
				seen = seen || out[k] == f;
			if (f && f->svc_tp && !seen)
				out[n++] = f;
		}
	}
	return n;
}

s8 omcid_persona_soe_default(const char *olt)
{
	for (u32 l = 0; g_have && olt && l < RUN->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(RUN, l);
		for (u32 i = 0; q && i < q->nsoe; i++)
			if (!strncmp(q->soe[i].olt, olt, 4))
				return (s8)q->soe[i].flag;
	}
	return -1;
}

bool omcid_persona_service_class(u16 cls)
{
	const struct omcid_lib_class *f = g_have ? omcid_persona_class_fact(cls) : NULL;
	return f && f->svc_tp;
}

/* the layer document whose class entry of cls is the fact in force (omcid_persona_class_fact's: the first layer of the
 * running profile stating the class in force) — the document a refusal row's mode is judged against */
static const struct omcid_persona *fact_owner(u16 cls)
{
	for (u32 l = 0; g_have && l < RUN->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(RUN, l);
		for (u32 i = 0; q && i < q->nclasses; i++)
			if (q->classes[i].cls.class_id == cls && omcid_prof_in(RUN, OMCID_PF_CLASSES, l, q->classes[i].evidence))
				return q;
	}
	return NULL;
}

static bool g_vref;   /* the frame being answered met an OEM value rule (the dispatcher takes it) */
bool omcid_persona_value_take(void)
{
	bool v = g_vref;
	g_vref = false;
	return v;
}

s16 omcid_persona_value_refusal(const struct me *me, const struct omci_msg *m)
{
	const struct omcid_lib_class *lc = me && me->cls ? omcid_persona_class_fact(me->class_id) : NULL;
	int mode;
	u32 cur = 2;
	u16 mask;
	if (!lc || !lc->nrefuse || !m || m->content_len < 2)
		return -1;
	mask = get_be16(m->content);
	mode = omcid_mode_of(fact_owner(me->class_id));   /* a rule naming a mode holds in that mode of its persona */
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at = NULL;
		u32 v = 0;
		if (!(mask & (0x8000u >> (n - 1))))
			continue;
		for (u8 i = 0; i < me->cls->nattr; i++)
			if (me->cls->attrs[i].number == n)
				at = &me->cls->attrs[i];
		if (!at || cur + at->size > m->content_len)
			return -1;   /* the class's own answer (a short content, an attribute it lacks) */
		for (u8 i = 0; at->size <= 4u && i < at->size; i++)
			v = v << 8 | m->content[cur + i];
		for (u8 k = 0; at->size <= 4u && k < lc->nrefuse; k++) {
			const struct omcid_val_refusal *x = &lc->refuse[k];
			if (x->n == n && v >= x->min && v <= x->max && (!x->mode || (int)x->mode - 1 == mode)) {
				g_vref = true;
				return x->result;
			}
		}
		cur += at->size;
	}
	return -1;
}

/* p's cell of a coordinate (its cells are in PROFILE_FIELDS' order, at most a score) */
const struct omcid_cell *omcid_persona_cell(const struct omcid_persona *p, u16 cls, u16 inst, u8 attr)
{
	for (u32 i = 0; p && i < p->ncells; i++)
		if (p->cells[i].cls == cls && p->cells[i].inst == inst && p->cells[i].attr == attr)
			return &p->cells[i];
	return NULL;
}

u32 omcid_cell_num(const struct omcid_cell *c)
{
	u32 v = 0;
	for (u32 i = 0; c && c->bytes && i < c->len && i < 4u; i++)
		v = v << 8 | c->bytes[i];
	return v;
}

bool omcid_persona_picture(const struct omcid_persona *p)
{
	for (u16 i = 0; i < 2u; i++)
		for (u8 a = 2; a <= 4; a++) {
			const struct omcid_cell *x = omcid_persona_cell(p, 7, i, a);
			if (!x || x->state != OMCID_CELL_VALUE)
				return false;
		}
	return p != NULL;
}

bool omcid_persona_swimage(u32 img, struct omcid_persona_swimg *out)
{
	static const char *const ROW[2][3] = { { "sw_committed_0", "sw_active_0", "sw_valid_0" },
					       { "sw_committed_1", "sw_active_1", "sw_valid_1" } };
	const struct omcid_persona *d = omcid_persona_get();
	u8 *flag[3];
	bool any = false;
	if (img > 1u || !g_have)
		return false;
	flag[0] = &out->committed;
	flag[1] = &out->active;
	flag[2] = &out->valid;
	if (d && omcid_prof_model_on(RUN, OMCID_PF_SWIMG) && omcid_persona_picture(d)) {
		memcpy(out->version, omcid_persona_cell(d, 7, (u16)img, 1)->bytes, sizeof out->version);
		any = true;
	}
	for (u32 a = 0; a < 3u; a++) {
		struct omcid_cell tmp;
		const struct omcid_cell *x = omcid_prof_cell_val(RUN, omcid_prof_row(ROW[img][a]), &tmp);
		if (x && x->state == OMCID_CELL_VALUE && x->len) {
			*flag[a] = x->bytes[0];
			any = true;
		}
	}
	return any;
}

bool omcid_persona_swcells(u32 img, struct omcid_persona_swcell *out)
{
	static const char *const ROW[2][2] = { { "sw_product_0", "sw_hash_0" }, { "sw_product_1", "sw_hash_1" } };
	struct omcid_cell t5, t6;
	const struct omcid_cell *pc = img < 2u ? omcid_prof_cell_val(RUN, omcid_prof_row(ROW[img][0]), &t5) : NULL;
	const struct omcid_cell *hs = img < 2u ? omcid_prof_cell_val(RUN, omcid_prof_row(ROW[img][1]), &t6) : NULL;
	memset(out, 0, sizeof *out);
	if (pc && pc->state == OMCID_CELL_VALUE && pc->len == sizeof out->product_code) {
		memcpy(out->product_code, pc->bytes, sizeof out->product_code);
		out->has_pc = true;
	}
	if (hs && hs->state == OMCID_CELL_VALUE && hs->len == sizeof out->image_hash) {
		memcpy(out->image_hash, hs->bytes, sizeof out->image_hash);
		out->has_hash = true;
	}
	return out->has_pc || out->has_hash;
}

u32 omcid_persona_readings(const struct omcid_persona_reading **out)
{
	const struct omcid_persona *d = omcid_prof_model_on(RUN, OMCID_PF_READINGS) ? omcid_persona_get() : NULL;
	if (out)
		*out = d ? d->readings : NULL;
	return d ? d->nreadings : 0;
}

bool omcid_persona_known(u16 cls)
{
	const struct omcid_lib_class *lc;
	if (!omcid_prof_known(RUN, cls))
		return false;
	for (u32 i = 0; g_have && i < g_run.ncls; i++)
		if (g_run.cls[i].cls == cls)
			return true;   /* the owner's row decided it (omcid_prof_known read it): no library entry overrides */
	lc = omcid_prof_lib_class_now(RUN, cls);
	return !(lc && lc->unknown);
}
/* a class set in force names cls (the owner's rows aside) */
bool omcid_prof_set_names(const struct omcid_profile *p, u16 cls)
{
	for (u32 l = 0; p && l < p->nlayer; l++) {
		const struct omcid_persona *q = omcid_prof_layer(p, l);
		if (whole_on(p, OMCID_PF_KNOWN, l) && in_sorted(q->known, q->nknown, cls))
			return true;
	}
	return false;
}

bool omcid_persona_states(u16 cls)
{
	if (!g_have)
		return false;
	for (u32 i = 0; i < g_run.ncls; i++)
		if (g_run.cls[i].cls == cls)
			return g_run.cls[i].access == OMNG_PA_PRESENT;   /* the owner's row decides */
	return omcid_prof_set_names(RUN, cls);
}
static bool inst_gives_class(u16 cls)
{
	int l;
	const struct omcid_inst *in = run_inst(&l);
	if (!in)
		return false;
	for (u32 i = 0; i < in->nrows; i++)
		if (in->rows[i].cls == cls)
			return row_on(&in->rows[i], l);
	return in_list(in->not_decoded, in->nnot_decoded, cls) && inst_whole(in, l);
}

/* the rows document of p's model layer names cls — inst_gives_class above gives a class only
 * through a row of it or its not_decoded list, so a class this reads false of is never given, whatever the rows' state or the
 * shape (the resolver reads it before the shape is decided) */
bool omcid_prof_rows_name(const struct omcid_profile *p, u16 cls)
{
	const struct omcid_inst *in = p && p->base && omcid_prof_role(p, OMCID_PK_MODEL) >= 0 ? p->base->inst : NULL;
	for (u32 i = 0; in && i < in->nrows; i++)
		if (in->rows[i].cls == cls)
			return true;
	return in && in_list(in->not_decoded, in->nnot_decoded, cls);
}

bool omcid_persona_class_denied(u16 cls)
{
	return omcid_persona_slot(OMCID_POL_UNKNOWN_CLASS) != OMCID_UC_DEFAULT && !omcid_persona_known(cls) &&
	       !inst_gives_class(cls);
}

u8 omcid_policy_unknown_word(const struct omcid_policy *pol, u8 action)
{
	u8 c = pol ? pol->slot[OMCID_POL_CREATE_UNKNOWN_CLASS] : 0u;
	if (action == OMCI_ACT_CREATE && c != OMCID_CU_AS_UNKNOWN)
		return (u8)(c - 1u);   /* (create_unknown_class's words after its first are unknown_class's, in order: CU_x = UC_x + 1) */
	return pol ? pol->slot[OMCID_POL_UNKNOWN_CLASS] : 0u;
}

bool omcid_policy_reads_set(const struct omcid_policy *pol)
{
	return pol->slot[OMCID_POL_UNKNOWN_CLASS] != OMCID_UC_DEFAULT ||
	       omcid_policy_unknown_word(pol, OMCI_ACT_CREATE) != OMCID_UC_DEFAULT;
}

bool omcid_persona_unknown(u16 cls, u8 action, u8 *word)
{
	u8 w = omcid_policy_unknown_word(omcid_persona_policy(), action);
	if (w == OMCID_UC_DEFAULT || omcid_persona_known(cls))
		return false;
	*word = w;
	return true;
}

const struct omcid_refusal_row *omcid_persona_refusal(u16 cls, u8 action) { return omcid_prof_refusal(RUN, cls, action); }

const struct omcid_lib_class *omcid_persona_layout(u16 cls) { return omcid_prof_lib_class_now(RUN, cls); }

bool omcid_persona_fixed(u16 cls, u8 action, u16 inst, u16 mask, u8 *result, const struct omng_prow **row)
{
	return omcid_prof_fixed(RUN, cls, action, inst, mask, result, row);
}

/* a TEMPLATE device's classes (R4): its own (never omcid's model classes) register whenever the device is in force; its
 * sinks — the model classes its template stores without driving — only while its template is the shape */
static const struct omcid_persona *cls_src(u8 kind);

const struct me_class *omcid_persona_class(u16 class_id)
{
	const struct omcid_persona *d = omcid_persona_get();
	if (!d || !model_gives(d, class_id))
		return NULL;   /* a TEMPLATE device's classes; a row model's classes omcid lacks, and those its rows state in force */
	for (u32 i = 0; omcid_prof_model_on(RUN, OMCID_PF_SINK) && i < d->nsink; i++)
		if (d->sink[i] == class_id) {
			const struct omcid_model_class *mc = omcid_model_find(class_id);
			return mc ? mc->fallback : NULL;
		}
	{
		int l = omcid_prof_role(RUN, OMCID_PK_MODEL);
		const struct omcid_persona *q = cls_src(OMCID_PK_MODEL);   /* (class identity: the MIB's entries) */
		for (u32 i = 0; q && l >= 0 && i < q->nclasses; i++)
			if (q->classes[i].cls.class_id == class_id && omcid_prof_in(RUN, OMCID_PF_CLASSES, (u32)l, q->classes[i].evidence) &&
			    omcid_persona_when(q, &q->classes[i])) {
				if (entry_own(d, &q->classes[i]))
					return &q->classes[i].cls;
				break;
			}
	}
	return NULL;
}

static bool reg_pick(const struct omcid_persona *d, const struct omcid_persona *q, u32 k)
{
	const struct omcid_lib_class *lc = &q->classes[k];
	const struct omcid_lib_class *onu = NULL, *now = NULL;
	u16 id = lc->cls.class_id;
	bool decided = false;
	if (!lc->when && !lc->mode && (!k || q->classes[k - 1].cls.class_id != id) &&
	    (k + 1 >= q->nclasses || q->classes[k + 1].cls.class_id != id))
		return true;
	for (u32 i = 0; i < q->nclasses; i++) {
		const struct omcid_lib_class *o = &q->classes[i];
		if (o->cls.class_id != lc->cls.class_id)
			continue;
		if (!decided && omcid_persona_when(q, o)) {   /* the first entry in force (a `known` false one: none) */
			decided = true;
			now = o->cls.attrs && (!o->unknown || entry_own(d, o)) ? o : NULL;   /* (a MIB-alone layout: the rows' alone) */
		}
		if (o->cls.attrs && !onu && !o->unknown && !o->cls.actions[OMCI_ACT_CREATE])
			onu = o;
	}
	/* where the entry in force is the class FOR THE MIB ALONE (its record's layout, every request answered 4 before
	 * any re-pointing: omcid_dispatch.c), it is the one registered — its instances are stored and uploaded in that layout; in a
	 * mode whose table holds the class, the rule above (the review's two-record case, 65405: mode a its first record, mode b
	 * mode b's) */
	if (now && now->unknown)
		return lc == now;
	return lc == (onu ? onu : now);
}

const struct me_class *omcid_persona_class_at(u32 i)
{
	const struct omcid_persona *d = omcid_persona_get();
	if (!d)
		return NULL;
	if (omcid_prof_model_on(RUN, OMCID_PF_SINK)) {
		if (i < d->nsink)
			return omcid_persona_class(d->sink[i]);
		i -= d->nsink;
	}
	/* the classes of its own (an entry about a modelled class - its access / absent attributes - registers nothing) */
	{
		int l = omcid_prof_role(RUN, OMCID_PK_MODEL);
		const struct omcid_persona *q = omcid_prof_layer(RUN, l < 0 ? 0u : (u32)l);
		for (u32 k = 0; q && l >= 0 && k < q->nclasses; k++)
			if (omcid_prof_in(RUN, OMCID_PF_CLASSES, (u32)l, q->classes[k].evidence) &&
			    model_gives(d, q->classes[k].cls.class_id) && entry_own(d, &q->classes[k]) && reg_pick(d, q, k) && i-- == 0)
				return &q->classes[k].cls;
	}
	return NULL;
}

const struct me_class *omcid_persona_class_build(u16 class_id)
{
	const struct omcid_persona *d = omcid_persona_get();
	if (!d || !model_gives(d, class_id) || !omcid_persona_variants(class_id))
		return NULL;
	{
		int l = omcid_prof_role(RUN, OMCID_PK_MODEL);
		const struct omcid_persona *q = cls_src(OMCID_PK_MODEL);
		for (u32 k = 0; q && l >= 0 && k < q->nclasses; k++)
			if (q->classes[k].cls.class_id == class_id && entry_own(d, &q->classes[k]) &&
			    omcid_prof_in(RUN, OMCID_PF_CLASSES, (u32)l, q->classes[k].evidence) && reg_pick(d, q, k))
				return &q->classes[k].cls;
	}
	return NULL;
}

void omcid_persona_mib_bind(void)
{
	const struct omcid_persona *b = g_have ? g_run.base : NULL;
	if (b != g_mib_base) {
		omcid_library_hold(b);
		omcid_library_release(g_mib_base);
		g_mib_base = b;
	}
	g_mib_live = true;
}

void omcid_persona_mib_unbind(void)
{
	g_mib_live = false;   /* (the hold stays until the next build: the torn-down MIB is never read again) */
}

/* CLASS IDENTITY's document of the layer of kind `kind` (the model / the family): the MIB's base for the model while a MIB built
 * on one is live, else the running profile's (the rule above) */
static const struct omcid_persona *cls_src(u8 kind)
{
	const struct omcid_persona *b = g_mib_live && g_mib_base ? g_mib_base : NULL;
	int l;
	if (kind == OMCID_PK_MODEL && b)
		return b;
	l = omcid_prof_role(RUN, kind);
	return l < 0 ? NULL : omcid_prof_layer(RUN, (u32)l);
}

/* the entry whose `cls` member cls IS, found from its offset in the layer's classes[]: an address inside the array that is not
 * exactly some entry's `cls` is no entry, and neither is one outside it (below the array the unsigned offset exceeds the
 * array) — the answer a walk comparing &classes[k].cls == cls gives, without the walk */
const struct omcid_lib_class *omcid_persona_lib_of(const struct me_class *cls)
{
	for (u8 kind = OMCID_PK_MODEL; cls && g_have && kind <= OMCID_PK_FAMILY; kind++) {
		const struct omcid_persona *q = cls_src(kind);   /* (class identity: the MIB's entries) */
		uintptr_t off;
		if (!q || !q->classes)
			continue;
		off = (uintptr_t)cls - (uintptr_t)q->classes;
		if (off % sizeof *q->classes == offsetof(struct omcid_lib_class, cls) && off / sizeof *q->classes < q->nclasses)
			return &q->classes[off / sizeof *q->classes];
	}
	return NULL;
}

bool omcid_persona_variants(u16 class_id)
{
	const struct omcid_persona *d = omcid_persona_get();
	if (!d || !model_gives(d, class_id))
		return false;
	{
		int l = omcid_prof_role(RUN, OMCID_PK_MODEL);
		const struct omcid_persona *q = cls_src(OMCID_PK_MODEL);
		for (u32 k = 0; q && l >= 0 && k < q->nclasses; k++)
			if (q->classes[k].cls.class_id == class_id && (q->classes[k].when || q->classes[k].mode) &&
			    omcid_prof_in(RUN, OMCID_PF_CLASSES, (u32)l, q->classes[k].evidence))
				return true;
	}
	return false;
}

/* THE STORE-ONLY RULE: the class registered in force for class_id is one the module does NOT drive — a
 * template's declared sink (its stand-in) or a class of its own (`replaces`, the MIB alone, a class omcid lacks). A DERIVED
 * class (`added`: omcid's class, its handlers, with the OEM's extra attributes appended — only those stored, never driven) is
 * omcid's class: the module drives it, so an ME associated with it is driven as under no model — the OLT's, and the module's
 * own (the management port's ext-VLAN on the IP host, omcid_place.c place_mgmt). A model's entry says what the OLT is SHOWN of
 * the class; it never takes the class's driving away */
bool omcid_persona_sink(u16 class_id)
{
	const struct me_class *k = omcid_persona_class(class_id);
	const struct omcid_lib_class *lc = k ? omcid_persona_lib_of(k) : NULL;
	return k && !(lc && lc->added);
}

u16 omcid_persona_router(void)
{
	return omcid_prof_model_on(RUN, OMCID_PF_ROUTER) ? g_run.base->router_cls : 0;
}

u32 omcid_persona_me_types(u8 *buf, u32 cap)
{
	const struct omcid_persona *d = omcid_prof_model_on(RUN, OMCID_PF_ME_TYPES) ? omcid_persona_get() : NULL;
	u32 n = 0;
	if (!d || !d->nme_types)
		return 0;
	for (u32 i = 0; i < d->nme_types && n + 2 <= cap; i++, n += 2)
		set_be16(buf + n, d->me_types[i]);
	return n;
}

/* ------------------------------------------------------------------------------------------------ the names */
const char *omcid_persona_advice_name(u8 kind)
{
	static const char *const n[OMCID_RA__N] = { "wan_vlan", "wan_proto", "dhcp_vendor_class", "dhcp_client_id",
						    "wan_mac_gateway", "igmp_version", "mtu" };
	return kind < OMCID_RA__N ? n[kind] : "";
}

const char *omcid_persona_fact_name(u8 kind)
{
	return kind < OMCID_PF__N ? PROFILE_FACTS[kind].kind : "other";   /* (the row index IS the kind: profile_fields.h) */
}

/* -------------------------------------------------------------------------------------------- the accept rule */
static void note(const struct omci_msg *m, u8 result)
{
	const u32 now = g_now ? (u32)(g_now() / 1000u) : 0u;
	struct omcid_persona_note *n;
	g_total++;
	for (u32 i = 0; i < g_nnote; i++)
		if (g_note[i].cls == m->class_id && g_note[i].inst == m->instance && g_note[i].action == m->action) {
			g_note[i].result = result;
			g_note[i].count++;
			g_note[i].last_s = now;
			return;
		}
	if (g_nnote < OMCID_PERSONA_NOTES)
		n = &g_note[g_nnote++];
	else {
		/* full — the entry whose newest request is the oldest gives way (the first of equals) */
		n = &g_note[0];
		for (u32 i = 1; i < g_nnote; i++)
			if (g_note[i].last_s < n->last_s)
				n = &g_note[i];
	}
	n->cls = m->class_id;
	n->inst = m->instance;
	n->action = m->action;
	n->result = result;
	n->count = 1;
	n->last_s = now;
}

void omcid_persona_note(const struct omci_msg *m, u8 result)
{
	if (m)
		note(m, result);
}

/* ------------------------------------------------------------------------------------- THE RESOURCE REFUSAL */
static const char *act_word(u8 a)
{
	switch (a) {
	case OMCI_ACT_CREATE: return "creation";
	case OMCI_ACT_DELETE: return "removal";
	case OMCI_ACT_SET_TABLE: return "table change";
	default: return "change";
	}
}

static const char *cause_text(u8 c)
{
	switch (c) {
	case OMCID_RES_DRIVER: return "the hardware refused it (a table may be full)";
	case OMCID_RES_MEMORY: return "the module is short of memory";
	case OMCID_RES_MIB:    return "the module has no room for another item";
	default:               return "it could not be carried out";
	}
}

static const char *cause_name(u8 c)
{
	switch (c) {
	case OMCID_RES_DRIVER: return "driver";
	case OMCID_RES_MEMORY: return "memory";
	case OMCID_RES_MIB:    return "mib_full";
	default:               return "other";
	}
}

static const char *class_name(u16 cls)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	return mc && mc->name ? mc->name : NULL;
}

static void refusal(const struct omci_msg *m, u8 result, u8 cause)
{
	const u32 now = g_now ? (u32)(g_now() / 1000u) : 0u;
	struct omcid_persona_refusal *n;
	const char *nm;
	g_rtotal++;
	for (u32 i = 0; i < g_nref; i++)
		if (g_ref[i].cls == m->class_id && g_ref[i].inst == m->instance && g_ref[i].action == m->action) {
			g_ref[i].result = result;
			g_ref[i].cause = cause;
			g_ref[i].count++;
			g_ref[i].last_s = now;
			return;
		}
	if (g_nref < OMCID_PERSONA_REFUSALS)
		n = &g_ref[g_nref++];
	else {
		n = &g_ref[0];   /* full: the entry whose newest refusal is the oldest gives way (the first of equals) */
		for (u32 i = 1; i < g_nref; i++)
			if (g_ref[i].last_s < n->last_s)
				n = &g_ref[i];
	}
	n->cls = m->class_id;
	n->inst = m->instance;
	n->action = m->action;
	n->result = result;
	n->cause = cause;
	n->count = 1;
	n->last_s = now;
	/* one line per entry: the item the OLT's service needs and the module does not deliver */
	nm = class_name(m->class_id);
	if (nm)
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] The OLT's %s of %s (ME %u, instance 0x%04x) failed: %s. The service "
				 "that needs it is not delivered.", act_word(m->action), nm, m->class_id, m->instance, cause_text(cause));
	else
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] The OLT's %s of ME %u (instance 0x%04x) failed: %s. The service that "
				 "needs it is not delivered.", act_word(m->action), m->class_id, m->instance, cause_text(cause));
}

u32 omcid_persona_refusals(const struct omcid_persona_refusal **out, u32 *total)
{
	if (out)
		*out = g_ref;
	if (total)
		*total = g_rtotal;
	return g_nref;
}

bool omcid_persona_answer(struct mib *mib, const struct omci_msg *m, struct omci_rsp *r)
{
	u8 result, cause;
	bool own, done = false;
	if (!m || !r || !r->clen)
		return false;
	/* a write the module drives and could not fit — the owner's record in every mode; the class's own answer
	 * stands under a strict rule and under the default policy (only a promiscuous one answers 0, below) */
	cause = omcid_resource_cause();
	if (cause && r->content[0] != OMCI_MR_OK && r->content[0] != OMCI_MR_DEVICE_BUSY &&
	    r->content[0] != OMCI_MR_INSTANCE_EXISTS &&
	    (m->action == OMCI_ACT_CREATE || m->action == OMCI_ACT_DELETE || m->action == OMCI_ACT_SET ||
	     m->action == OMCI_ACT_SET_TABLE)) {
		refusal(m, r->content[0], cause);
		if (omcid_persona_unsupported() != OMCID_UNSUP_SUCCESS)
			return false;
	}
	/* A MODEL'S ANSWER RULE NEVER REFUSES AN INSTANCE ITS OWN ROWS STATE — an id a row in force gives
	 * that the module does not hold is the default policy's under the model's own rule too (omcid_persona_row_unheld) */
	own = omcid_persona_replaces_policy();
	if (!own || omcid_persona_row_unheld(mib, m->class_id, m->instance)) {
		done = omcid_accept_answer(mib, m, r);   /* the default policy (omcid_accept.c) */
		/* the store itself could not grow (the memory floor) — a resource refusal like any other */
		if (!done && !cause && (cause = omcid_resource_cause()) != OMCID_RES_NONE)
			refusal(m, r->content[0], cause);
		/* ... and under the model's own rule the instance so answered is one the stock ONT holds: what it then refuses (the
		 * class's own answer to it — an attribute it lacks, a value it refuses) is the model's rule's, as for an instance the
		 * module holds */
		if (!own || (r->clen && r->content[0] == OMCI_MR_OK))
			return done;
	}
	if (omcid_persona_unsupported() != OMCID_UNSUP_SUCCESS)
		return done;
	if (m->action != OMCI_ACT_CREATE && m->action != OMCI_ACT_DELETE && m->action != OMCI_ACT_SET &&
	    m->action != OMCI_ACT_GET && m->action != OMCI_ACT_SET_TABLE)
		return done;
	result = r->content[0];
	if (result == OMCI_MR_OK)
		return done;
	memset(r->content, 0, r->clen);
	r->clen = 1;
	if (mib && m->action != OMCI_ACT_GET)
		mib_data_sync_bump(mib);
	note(m, result);
	/* the ANSWER above is the rule's; what the OLT configured on what the module lacks is the ENGINE's
	 * RECORD under it as under the default policy (omcid_accept.c omcid_accept_record: record only — it answers nothing). An id a
	 * row in force states is the default policy's store's (above) */
	if (own && !omcid_persona_row_unheld(mib, m->class_id, m->instance))
		omcid_accept_record(mib, m, result);
	return true;
}

void omcid_persona_note_get(const struct omci_msg *m, u16 dropped)
{
	if (g_have && m && dropped)
		note(m, OMCI_MR_ATTR_FAILED);   /* the attributes omcid's own answer would have failed (9 or 1) */
}

u16 omcid_persona_get_mask(const struct mib *mib, const struct me *me, u16 mask)
{
	u16 keep = 0, valid;
	if (omcid_persona_unsupported() != OMCID_UNSUP_SUCCESS || !me || !me->cls)
		return mask;
	valid = omcid_me_valid_mask(mib, me->cls);
	for (u8 i = 0; i < me->cls->nattr; i++) {
		u16 bit = (u16)(0x8000u >> (me->cls->attrs[i].number - 1));
		struct omcid_attr_shown sh;   /* what the OLT is shown */
		omcid_attr_shown(mib, me->cls, me->cls->attrs[i].number, &sh);
		if (sh.readable && (valid & bit) && sh.defined)
			keep |= bit;
	}
	return mask & keep;
}

u32 omcid_persona_notes(const struct omcid_persona_note **out, u32 *total)
{
	if (out)
		*out = g_note;
	if (total)
		*total = g_total;
	return g_nnote;
}

/* ------------------------------------------------------------------------------------------ the persona classes */
/* A TABLE ATTRIBUTE OF A CLASS OF THE MODEL'S OWN KEEPS THE OLT'S ROWS — in the default policy's store, in its
 * discipline (omcid_accept.c: arrival order, an identical row once, the entry's bound; no row key — no class entry states one): an
 * instance the module holds (an OLT-created one: the rows its Sets wrote, omcid_persona_tbl_update) and one a row in force states
 * that the module does not hold (the store's entry of it) alike, read back by Get / Get next. */
enum omci_result omcid_persona_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
					u32 *size);
enum omci_result omcid_persona_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
					u32 *size)
{
	return omcid_accept_tbl_copy(ctx, mib, me, attr, buf, cap, size);
}

enum omci_result omcid_persona_cls_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				       struct omci_rsp *rsp);
enum omci_result omcid_persona_cls_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				       struct omci_rsp *rsp)
{
	enum omci_result r = omci_tbl_set(ctx, mib, me, req, rsp);
	u16 mask = req->content_len >= 2 ? get_be16(req->content) : 0;
	if (r != OMCI_MR_OK || !me->cls->tbl)
		return r;
	for (u8 i = 0; i < me->cls->nattr; i++) {
		const struct me_attr *at = &me->cls->attrs[i];
		if ((mask & me->cls->tbl->tbl_mask & omci_attr_bit(at->number)) &&
		    omcid_accept_rows_put(me->class_id, me->instance, at->number, me->data + at->offset, at->size) != 0) {
			memset(rsp->content, 0, rsp->clen);
			rsp->clen = 0;
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, mask);
			return OMCI_MR_PARAM_ERR;
		}
	}
	return r;
}

enum omci_result omcid_persona_cls_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				       struct omci_rsp *rsp)
{
	struct me tmp = *me;
	int l = omcid_prof_role(RUN, OMCID_PK_MODEL);
	const struct omcid_persona *q = l < 0 ? NULL : omcid_prof_layer(RUN, (u32)l);
	bool on = false;
	/* the values its Get presents go with the class: its entry in force in the model layer */
	for (u32 i = 0; q && i < q->nclasses; i++)
		on = on || (q->classes[i].cls.class_id == me->class_id &&
			    omcid_prof_in(RUN, OMCID_PF_CLASSES, (u32)l, q->classes[i].evidence));
	{
		for (u32 i = 0; on && i < q->ngets; i++) {
			const struct omcid_persona_get *g = &q->gets[i];
			if (g->cls != me->class_id)
				continue;
			for (u8 k = 0; k < me->cls->nattr; k++)
				if (me->cls->attrs[k].number == g->attr && me->cls->attrs[k].size == g->len)
					memcpy(tmp.data + me->cls->attrs[k].offset, g->v, g->len);
		}
	}
	return me->cls->tbl ? omci_tbl_get(ctx, mib, &tmp, req, rsp) : omci_generic_get(ctx, mib, &tmp, req, rsp);
}

/* --------------------------------------------------------------------------------------------- the owner's view */
/* the record's members of the status document's `persona` (omcid_profile.c renders the rest): every request omcid answered
 * success without doing it (the promiscuous rule, or the default policy's) and every write the module drives and could not
 * fit. The action words are the ledger's (omcid_asked_action_name: ONE vocabulary, ../common/omng_prof_rows.h) */
void omcid_persona_record_render(const struct omcid_rb_ops *rb)
{
	rb->u32(rb->u, "accepted_unapplied", g_total);
	rb->array_open(rb->u, "accepted");
	for (u32 i = 0; i < g_nnote; i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", g_note[i].cls);
		rb->u32(rb->u, "instance", g_note[i].inst);
		rb->str(rb->u, "action", omcid_asked_action_name(g_note[i].action));
		rb->u32(rb->u, "result", g_note[i].result);
		rb->u32(rb->u, "count", g_note[i].count);
		rb->u32(rb->u, "last_s", g_note[i].last_s);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
	/* every write the module drives and could not fit, in every mode (the item is not delivered) */
	rb->u32(rb->u, "refused_total", g_rtotal);
	rb->array_open(rb->u, "refused");
	for (u32 i = 0; i < g_nref; i++) {
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", g_ref[i].cls);
		omcid_rb_kstr(rb, "name", class_name(g_ref[i].cls));
		rb->u32(rb->u, "instance", g_ref[i].inst);
		rb->str(rb->u, "action", omcid_asked_action_name(g_ref[i].action));
		rb->u32(rb->u, "result", g_ref[i].result);
		rb->str(rb->u, "cause", cause_name(g_ref[i].cause));
		rb->u32(rb->u, "count", g_ref[i].count);
		rb->u32(rb->u, "last_s", g_ref[i].last_s);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
}
