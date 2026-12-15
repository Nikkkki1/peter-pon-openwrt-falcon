/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_PROFILE_H
#define OMCID_PROFILE_H
#include "omcid.h"
#include "omcid_persona.h"
#include "omcid_library.h"         /* OMCID_LIB_WHY_MAX: table_why */
#include "sysglue/omcid_rb.h"
#include "str/str.h"
#include "../common/omng_prof_rows.h"
#include "../common/profile_fields.h"

struct omcid_cfg;
struct omcid_cfg_io;

#define OMCID_PROFILE_DOC_V  2u     /* persona.v */
#define OMCID_PROFILE_KEY_HEX 16u   /* persona.key / model_key / base.key: the first 16 hex digits of a SHA-256 */

enum { OMCID_BY_UNIT = 0, OMCID_BY_PROFILE, OMCID_BY_MODEL, OMCID_BY_FAMILY, OMCID_BY_MODULE,
       OMCID_BY_LINE };
#define OMCID_BY_OWNERS(from) ((from) <= OMCID_BY_PROFILE)   /* one of the owner's two layers */
/* who chose the base (persona.base.by) and what gives the family layer (persona.family.by: the model's own, the serial's) */
enum { OMCID_BASE_NONE = 0, OMCID_BASE_IDENTITY, OMCID_BASE_OWNER };
enum { OMCID_FAM_NONE = 0, OMCID_FAM_MODEL, OMCID_FAM_SERIAL };
enum { OMCID_BUILD_WHY_NONE = 0, OMCID_BUILD_WHY_OWNER, OMCID_BUILD_WHY_OLT, OMCID_BUILD_WHY_DEFAULT };
#define OMCID_PROF_ROWS 24u
#define OMCID_PROF_TEXT_MAX (4u * 20u + 1u)   /* an identity text in its option's grammar (omng_ident_render of 20 bytes) */
#define OMCID_PROF_CELL_MAX 25u                /* the widest cell a profile states: an image's product code, 7.I.5 */
/* the owner's statement of a row: where it is stored, whether THE validator took it, its bytes. Its TEXT stays where it is
 * stored (a configuration is copied whole, R0: no pointer into it): store unit — the gpon.onu option of row `src` (the row's
 * own; image 1 without one of its own: image 0's, R3); store profile — item `src` of the custom profile's `list cell` (a
 * setting: of its `list policy`) */
struct omcid_prof_own {
	u8   store;                        /* OMCID_BY_UNIT | OMCID_BY_PROFILE; OMCID_BY_MODULE = the owner states nothing */
	bool taken;                        /* false: refused — named (owner.changes[]), the next layer applies */
	u8   src;
	u8   len;                          /* taken: its bytes in the row's form, as a model's cell holds them (0: none — a setting,
					    * whose value is its `list policy` item's: omcid_prof_policy_states; an -o with no text) */
	u8   bytes[OMCID_PROF_CELL_MAX];
};
struct omcid_prof_cell {
	const struct omcid_cell *cell;     /* IN FORCE: the layer's VALUE cell (NULL: the owner's value, the module's own, a setting) */
	const struct omcid_cell *under;
	u8   from;                         /* IN FORCE: OMCID_BY_* */
	u8   under_from;                   /* OMCID_BY_MODEL | _FAMILY: the layer of `under` (a setting's: the model's member) | _MODULE */
	u8   same;                         /* gpon_keys.h GK_CMP_*: the owner's value (taken) against `under`'s — NONE: none taken. A
					    * setting's is its `list policy` item's, judged once by the resolver (prof_core) */
	struct omcid_prof_own own;
};
enum { OMCID_SH_TEMPLATE = 0, OMCID_SH_UNI_TYPE, OMCID_SH_VEIP_LAYOUT, OMCID_SH_PON_SLOT, OMCID_SH_IP_HOSTS, OMCID_SH__N };
struct omcid_prof_shape {
	const char *under;
	u8   from;                         /* IN FORCE: OMCID_BY_UNIT (his option, the text he names) | _MODEL | _MODULE */
	u8   under_from;                   /* OMCID_BY_MODEL | _MODULE: who gives `under` */
	u8   same;                         /* gpon_keys.h GK_CMP_*: his option as the step reads it against `under` — NONE: none
					    * taken */
	struct omcid_prof_own own;         /* store OMCID_BY_UNIT (his option is set) | _MODULE (none); src = the shape row; bytes = the
					    * value the step reads (its word — VEIP reads veip — or its number as written); the template's
					    * none (its text stays in the configuration; taken = THE validator takes it) */
};
/* a change's state (owner.changes[].state) */
enum { OMCID_CS_APPLIED = 0, OMCID_CS_SAME, OMCID_CS_REFUSED, OMCID_CS_UNUSED };
#define OMCID_LAYERS_MAX 2u
#define OMCID_SLOTS      (2u * OMCID_LAYERS_MAX)
struct omcid_layer {
	const struct omcid_persona *doc;
	bool consent;                              /* a model only a name chooses (not automatic): its provisional statements apply */
};
/* why a stated fact is not in force (persona.facts[].why: omcid_profile_why_text) — OMCID_PW_OWN_FACT: an upper layer states
 * its own; OMCID_PW_EXPORTED: an installed model's rows of an evidence class its `rows_in_force` does not name */
enum { OMCID_PW_NONE = 0, OMCID_PW_PROVISIONAL, OMCID_PW_ASIDE, OMCID_PW_SHAPE, OMCID_PW_OWN_RULE, OMCID_PW_OWN_FACT,
       OMCID_PW_NO_SET, OMCID_PW_OWNER_RULE, OMCID_PW_LEAVES, OMCID_PW_EXPORTED, OMCID_PW__N };
/* why the base choice is refused (struct omcid_profile.base_why): the option names no device of the library · no section of
 * that custom profile's name (or one that is no `profile`) · the custom profile's `base` is refused */
enum { OMCID_BB_NONE = 0, OMCID_BB_NAME, OMCID_BB_SECTION, OMCID_BB_PROFILE_BASE };
/* why a row of the owner's is not applied (struct omcid_prof_rows.why: omcid_profile_row_why) */
enum { OMCID_RW_NONE = 0, OMCID_RW_GRAMMAR, OMCID_RW_TOO_MANY, OMCID_RW_TWICE, OMCID_RW_NO_CLASS, OMCID_RW_NO_ATTR,
       OMCID_RW_ALREADY, OMCID_RW_NOT_STATED, OMCID_RW_NOT_HELD, OMCID_RW_LATER, OMCID_RW_NO_EFFECT, OMCID_RW_UNREADABLE,
       OMCID_RW_PER_OLT, OMCID_RW_MODEL_CLASS, OMCID_RW_CLASS_HIDDEN, OMCID_RW__N };

/* one row option of the owner's as judged: item i of the option's list (in its order) has state[i] (OMCID_CS_*) and why[i]
 * (OMCID_RW_*); n = the items judged (at most OMNG_PROW_MAX; more = the rest is refused together: over) */
struct omcid_prof_rows {
	u8   n;
	bool over;
	u8   state[OMNG_PROW_MAX], why[OMNG_PROW_MAX];
};

/* THE RESOLVED PROFILE (R0: inside struct omcid_cfg). Pointers go into the library the configuration was resolved with
 * (struct omcid_cfg.lib: kept alive while a live configuration holds it) */
struct omcid_profile {
	/* R1 / R2 */
	const struct omcid_persona *base;          /* the model: the device in force (NULL = none) */
	const struct omcid_persona *family;        /* the family layer (NULL = none) */
	struct omcid_layer layer[OMCID_LAYERS_MAX];
	u8   nlayer;
	const struct omcid_persona *matched;       /* the device the configured identity names (shown whoever chose) */
	const struct omcid_persona_id *matched_id; /* ... and the identity of its match list it matched */
	u8   base_by, family_by;                   /* OMCID_BASE_* / OMCID_FAM_* */
	bool generic;                              /* gpon.onu.persona is generic: no device */
	bool base_bad;                             /* the base choice is refused (named: base_why) — the automatic choice runs */
	u8   base_why;                             /* OMCID_BB_*: why */
	bool profile;                              /* a custom profile is in force (the section gpon.onu.persona names) */
	const char *table_dev;                     /* the device chosen whose OEM table did not load (its label; NULL =
						    * none): no base, said with table_why */
	char table_why[OMCID_LIB_WHY_MAX];
	s8   idmatch;                              /* the base's match list names the configured identity: 1, 0; -1 = no base, or
						    * one that names no identity */
	char build_presented[OMCID_BUILD_MAX + 1u];
	char build_shape[OMCID_BUILD_MAX + 1u];
	u8   build_why;
	bool build_held;                           /* the presented version names a build of the device (else: the default's shape) */
	/* R4 */
	bool shape_device;                         /* the base's own template is the shape: its sinks and router point apply */
	struct omcid_prof_shape shape[OMCID_SH__N];   /* the shape step's rows: both halves and `same` (struct omcid_prof_shape) */
	struct omcid_prof_cell cell[OMCID_PROF_ROWS];
	char text[OMCID_PL__N][OMCID_PROF_TEXT_MAX];
	bool label_bad[OMCID_PL__N];
	struct omcid_prof_rows cells;
	/* R5 */
	u8   unsupported, unsupported_from;        /* OMCID_UNSUP_* / OMCID_BY_* (the row `unsupported`: in_force value, from) */
	bool dying_gasp;
	u8   dying_gasp_by;                        /* OMCID_BY_* (the row `dying_gasp`: in_force from) */
	struct omcid_policy policy;                /* THE POLICY in force: the slots and behaviours, the owner's rows laid over */
	u8   policy_slot;                          /* the slot whose policy the layers give (before the owner's items), OMCID_SLOTS = none */
	u8   omcc_run;                             /* THE RUN — the OMCC version the module runs under this
						    * configuration (omcid_config.c omcid_cfg_omcc_run: Phase 3's -o from the same inputs; a
						    * profile made without a configuration, the version in force): the layout an owner's row
						    * over a class no layer states is judged and laid on (omcid_prof_attr_model); the
						    * version the daemon sets (omcid_omcc_set) and the cells view shows as `runs` */
	struct {
		struct omcid_policy policy;
		u8   unsupported, unsupported_from;
		bool dying_gasp;
		u8   dying_gasp_by;
	} under;
	u8   on[OMCID_PF__N];                      /* bit SLOT: that layer states the fact under that evidence class, in force */
	u8   why[OMCID_SLOTS][OMCID_PF__N];        /* OMCID_PW_*: a stated fact that is not in force */
	u8   cell_sw[OMCID_LAYERS_MAX][OMCID_PROF_ROWS];   /* the owner's switch naming a cell's row, per layer, as it acts: 0 none
							    * (none, or one that changes nothing), 1 +, 2 - */
	u8   fact_sw[2][OMCID_PF__N];
	/* the owner's rows in force (the parsed ones, in their order) and how each item of the custom profile's five lists was
	 * judged (by enum omng_prow_kind: its `list class`, `attr`, `answer`, `policy`, `fact`) */
	struct omng_prow answer[OMNG_PROW_MAX], attr[OMNG_PROW_MAX], cls[OMNG_PROW_MAX];
	u8   nanswer, nattr, ncls;
	struct omcid_prof_rows rows[OMNG_PROW__N];
	u32  pol_set;
	u8   pol_pick[PP__N], pol_item[PP__N];
	u32  pol_num;
	/* the keys (computed once, at the resolve). rereg_key / answer_key are the reload plan's (omcid_reload.c): the part of
	 * the profile the OLT must re-read to see that no other comparison of the plan covers (the base's own template, the
	 * answer rule, the answer facts but the fixed answers), and the fixed answers — which apply at once */
	char key[OMCID_PROFILE_KEY_HEX + 1], model_key[OMCID_PROFILE_KEY_HEX + 1], base_key[OMCID_PROFILE_KEY_HEX + 1];
	char rereg_key[OMCID_PROFILE_KEY_HEX + 1], answer_key[OMCID_PROFILE_KEY_HEX + 1];
};

/* the resolver (R1-R6): c's profile from its inputs — called by omcid_cfg_resolve in two steps, since the shape and the
 * identity (omcid_config.c) sit between them:
 *   omcid_profile_resolve   R1, R2, the owner's rows, R5, R6 (the base, the family, unsupported, the Dying Gasp rule, the facts in
 *                           force). It reads c's option texts (the resolve has read them) and c->lib
 *   omcid_profile_finish    once c's shape and identity are resolved: the shape-bound facts (R4) and the three keys */
void omcid_profile_resolve(struct omcid_cfg *c, const struct omcid_cfg_io *io);
void omcid_profile_finish(struct omcid_cfg *c);
/* R4: the port type of the base d's OWN shape — its text's service point (`router_point` 11 -> "pptp", 329 -> "veip"), the
 * `uni_type` it states beside a module template it names; NULL = d has no shape of its own, or states no port type for it */
const char *omcid_prof_shape_uni(const struct omcid_persona *d);
const char *omcid_prof_model_uni(const struct omcid_persona *d, u8 *from);
bool omcid_prof_family_kind(u8 kind);
struct omcid_prof_opts {
	const char *rows[OMNG_PROW__N];
};
/* the custom profile's option of each list, by enum omng_prow_kind (its key: gpon.<section>.<option>; the registry's TYPE row
 * gpon.@profile.<option>) */
extern const char *const OMCID_PROF_LIST[OMNG_PROW__N];
/* the custom profile states the setting `name` (a PROFILE_POLICY row's name: card_identity, iop_mask) — true + *v (may be NULL):
 * its word's index, or the value of a row with a form */
bool omcid_prof_policy_states(const struct omcid_profile *p, const char *name, u32 *v);
/* the profile a device d and a family s give (R5 / R6; the resolver's own core, and the tests'): by_name = d was chosen by
 * name (R6: its held facts apply too); own = the owner's changes over them (NULL = none); the shape is d's own when it has a
 * template. The keys are not computed (they cover the configuration's values: omcid_profile_finish) */
void omcid_profile_of(struct omcid_profile *p, const struct omcid_persona *d, const struct omcid_persona *s, bool by_name,
		      const struct omcid_prof_opts *own);
/* the running one — every omcid_persona_* accessor reads it. A copy is kept: p may go (NULL = none: the module's own
 * answers). A change of the base (by name) clears the record of what was answered without being carried out */
void omcid_profile_set(const struct omcid_profile *p);
const struct omcid_profile *omcid_profile_get(void);

/* ---- the rules over ANY profile (the accessors of omcid_persona.h read the running one through these) ---- */
/* THE CELL LOOP's rows: the index of PROFILE_FIELDS' value row `id` (-1 = none), row i's field (NULL past the last), who gives
 * row `id` in p (OMCID_BY_MODULE for a row p has not resolved) */
int omcid_prof_row(const char *id);
const struct profile_field *omcid_prof_row_field(u32 i);
u8 omcid_prof_from(const struct omcid_profile *p, const char *id);
/* the word persona.cells[] says for a layer (OMCID_BY_*): unit · profile · model · family · module · line */
const char *omcid_prof_from_word(u8 from);
/* THE SHAPE's rows: the index of PROFILE_FIELDS' shape row `id` (OMCID_SH_*; -1 = none) and row i's field (NULL past the last) */
int omcid_prof_shape_row(const char *id);
const struct profile_field *omcid_prof_shape_field(u32 i);
/* the document of layer l (NULL past the last), the slot of layer l and evidence ev, and whether a statement of evidence ev of
 * layer l is in force for kind */
static inline const struct omcid_persona *omcid_prof_layer(const struct omcid_profile *p, u32 l)
{
	return p && l < p->nlayer ? p->layer[l].doc : NULL;
}
static inline u32 omcid_prof_slot(u32 l, u8 ev) { return l * 2u + (ev == OMCID_PEV_PROVISIONAL ? 1u : 0u); }
static inline bool omcid_prof_on(const struct omcid_profile *p, u8 kind, u32 slot) { return p && (p->on[kind] >> slot & 1u); }
static inline bool omcid_prof_in(const struct omcid_profile *p, u8 kind, u32 l, u8 ev)
{
	return omcid_prof_on(p, kind, omcid_prof_slot(l, ev));
}
/* (A) for a cell: layer l's statement of value row `row` IN FORCE — its cell of the row's coordinate in any state (a value, per
 * unit, not known: the caller reads ->state) — NULL = it states none, or the owner set it aside (-LAYER.ROW), or it is held
 * (provisional, the layer an automatic model or a family, and no +LAYER.ROW). THE CELL LOOP's one test */
const struct omcid_cell *omcid_prof_cell_in(const struct omcid_profile *p, u32 l, int row);
/* THE CELL IN FORCE of value row `row`, as a layer states it: the model's or the family's cell, or the custom profile's value
 * (built in *tmp, which must outlive the use); NULL = the unit's option gives it (the identity's own readers), or the module */
const struct omcid_cell *omcid_prof_cell_val(const struct omcid_profile *p, int row, struct omcid_cell *tmp);
/* an owner's text of row f (its option's, or a `list cell` item's value) as a model's cell holds it, by the row's form (a number
 * in one byte, two past 255; an identity text / hex in its bytes): true + out / *len (at most OMCID_PROF_CELL_MAX bytes) */
bool omcid_prof_value(const struct profile_field *f, const char *text, u8 *out, u8 *len);
/* the layer whose document is a model (the base) / a family: its index, -1 = none */
int omcid_prof_role(const struct omcid_profile *p, u8 kind);
/* a plain field of the MODEL layer (its sinks, router point, ME 7 picture, test readings, ME types) is in force */
bool omcid_prof_model_on(const struct omcid_profile *p, u8 kind);
bool omcid_prof_own_rule(const struct omcid_profile *p);                               /* the resolved unsupported is refuse / success */
bool omcid_prof_known(const struct omcid_profile *p, u16 cls);
/* a class set in force names cls, explicitly (the owner's rows aside) — what states a persona capability */
bool omcid_prof_set_names(const struct omcid_profile *p, u16 cls);
/* p's model layer's rows document names class cls — a row of it, or its not_decoded list — whatever the rows'
 * state: what the run-time rule "the model in force gives the class instances" (omcid_persona.c inst_gives_class) needs first */
bool omcid_prof_rows_name(const struct omcid_profile *p, u16 cls);
const struct omcid_refusal_row *omcid_prof_refusal(const struct omcid_profile *p, u16 cls, u8 action);
bool omcid_prof_fixed(const struct omcid_profile *p, u16 cls, u8 action, u16 inst, u16 mask, u8 *result,
		      const struct omng_prow **row);
const struct omcid_lib_class *omcid_prof_lib_class(const struct omcid_profile *p, u16 cls);
const struct omcid_lib_class *omcid_prof_lib_class_now(const struct omcid_profile *p, u16 cls);
/* ... with the owner's `list attr` rows of that class laid over it: the library's own entry when no row names the class;
 * else *tmp (the caller's), filled; NULL = no fact and no row */
const struct omcid_lib_class *omcid_prof_class_fact(const struct omcid_profile *p, u16 cls, struct omcid_lib_class *tmp);
/* ONE owner's attribute row laid on a class fact lc, by the class parser's own setters
 * (omcid_library.h omcid_library_attr_*) — THE ONE WAY, the judge's (omcid_profile.c attr_row: on a copy of the layers' fact,
 * `same` iff nothing moved) and the fact's (omcid_prof_class_fact), as an entry of lc's FORM states it (lc->restated, part
 * O6h); mc = omcid's model of its layout (omcid_prof_attr_model: the layout the loader kept, else the one the module registers
 * under p's run — p->omcc_run). -> OMCID_RW_NONE, or OMCID_RW_UNREADABLE (the row cannot be laid: nothing of lc moved) */
u8 omcid_prof_attr_lay(struct omcid_lib_class *lc, const struct omcid_model_class *mc, const struct omng_prow *r);
const struct omcid_model_class *omcid_prof_attr_model(const struct omcid_profile *p, u16 cls, const struct omcid_lib_class *lc);
u8 omcid_prof_attr_layout(const struct omcid_profile *p, u16 cls, const struct omcid_lib_class *lc);   /* (its layout's number) */
const struct omcid_ext_len *omcid_prof_ext_len(const struct omcid_profile *p, u32 *n);   /* the table in force (NULL = G.988's) */
/* the next item of a list's text (its items joined by one space) into item, cut to cap; false past the last */
bool omcid_profile_item_next(const char **s, char *item, u32 cap);
const char *omcid_profile_why_text(u8 why);          /* OMCID_PW_* in the document's words (NULL = in force) */
const char *omcid_profile_row_why(u8 why);           /* OMCID_RW_* in plain words (NULL = none; _GRAMMAR: the parser's own) */
/* the OMCI action of an answer row's action index (OMNG_PACT_*) */
u8 omcid_profile_pact(u8 pact);

void omcid_profile_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o);
/* the same with the live MIB — persona.not_delivered lists the device's own classes that MIB holds an ME of or the default
 * policy stored (mib NULL: the store alone) */
void omcid_profile_render_ex(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
			     const struct mib *mib);
#define OMCID_FID_COUNT_WRITE_MS 300000u
u64 omcid_profile_fid_reads(const struct omcid_cfg *c, u32 *sum);
void omcid_profile_owner_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o);
void omcid_profile_test_all_held(bool on);
int  omcid_profile_export(const struct omcid_cfg *c, strbuf *out, char *why, size_t cap);
/* ... its four members through the reply builder, into the caller's open table (the ubus method `profile_export`) */
int  omcid_profile_export_rb(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, char *why, size_t cap);
#define OMCID_SUGGEST_MAX 32u
struct omng_draft;
void omcid_profile_draft_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *now, const struct omcid_opts *now_o,
				const struct omcid_cfg *dc, const struct omcid_opts *dc_o, const struct omng_draft *d,
				const struct mib *mib);
void omcid_profile_suggest_render(const struct omcid_rb_ops *rb, const struct omcid_profile *p);
struct omcid_library;
void omcid_profile_library_render(const struct omcid_rb_ops *rb, const struct omcid_library *lib);

#endif
