/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_config.h"
#include "../common/omng_draft.h"   /* the profile draft */
#include "omcid_persona.h"          /* the persona the configured identity names */
#include "omcid_library.h"          /* the persona library in force */
#include "omcid_profile.h"          /* the status document's `persona` member */
#include "omcid_equip.h"            /* THE RUN told as omcid_omcc_set tells it (omcid_omcc_version_of) */
#include "../common/omng_ident.h"
#include "../common/omng_mac.h"
#include "../common/omng_status.h"
#include "omcid_rbjson.h"            /* the two status documents' text (omcid_doc_render) */
#include "../config_onu/co_pure.h"   /* co_trim: config_onu reads the identity texts trimmed */
#include "../common/omng_loid.h"     /* the LOID pair's rule, shared with config_onu's credential check */
#include "../common/gpon_keys.h"     /* THE option validator (gk_check) and number grammar (gk_num) for -o / -i / pon_slot */
#include "str/str.h"
#include "parse/parse.h"
#include <stddef.h>
#include <string.h>
#include <stdio.h>

const char *omcid_src_name(u8 src)
{
	switch (src) {
	case OMCID_SRC_LINE: return "line";
	case OMCID_SRC_AUTO: return "auto";
	case OMCID_SRC_UCI:  return "uci";
	case OMCID_SRC_ARGV: return "argv";
	case OMCID_SRC_PERSONA: return "persona";
	default:             return "default";
	}
}

/* `config_get` / `uci -q get`: true when the option exists (out = its value, "" when empty); false + out "" otherwise */
static bool uget(const struct omcid_cfg_io *io, const char *path, char *out, u32 cap)
{
	out[0] = 0;
	if (!io || !io->uci_get)
		return false;
	if (io->uci_get(io->user, path, out, cap) < 0) {
		out[0] = 0;
		return false;
	}
	co_trim(out);   /* a blank at either end is never part of a value (omcid.sh's unquoted $v) */
	return true;
}

/* `fw_printenv NAME 2>&- | cut -f2 -d=`: the value up to a second '=' ("" = unset or empty) */
static void eget(const struct omcid_cfg_io *io, const char *name, char *out, u32 cap)
{
	char *eq;
	out[0] = 0;
	if (!io || !io->env_get || io->env_get(io->user, name, out, cap) != 0) {
		out[0] = 0;
		return;
	}
	out[cap - 1] = 0;
	eq = strchr(out, '=');
	if (eq)
		*eq = 0;
}

/* one option word into c->wbuf / c->argv */
static void word(struct omcid_cfg *c, u32 *at, const char *w)
{
	u32 n = (u32)strlen(w);
	if (c->argc >= OMCID_CFG_ARGV_MAX || *at + n + 1 > sizeof c->wbuf)
		return;   /* cannot happen: at most 11 words, the longest a 255-byte path */
	memcpy(c->wbuf + *at, w, n + 1);
	c->argv[c->argc++] = c->wbuf + *at;
	*at += n + 1;
}

static void opt(struct omcid_cfg *c, u32 *at, const char *o, const char *v)
{
	word(c, at, o);
	word(c, at, v);
}

static const struct omcid_ident *g_ident;

void omcid_ident_set(const struct omcid_ident *id) { g_ident = id && id->on ? id : NULL; }
const struct omcid_ident *omcid_ident_get(void) { return g_ident; }

/* the LOID pair from the configuration — omcid_config.h "the identity", omci_loid / omci_lpwd */
static const char *const g_cred_env[2] = { "omci_loid", "omci_lpwd" };
static omcid_ident_cred_seen_fn g_cred_seen;

bool omcid_ident_cred(const struct omcid_ident *id, const char *name, char *out, u32 cap)
{
	for (u32 i = 0; id && id->on && name && i < 2; i++)
		if (str_eq(name, g_cred_env[i])) {
			if (id->cred_src[i] != OMCID_CRED_CONFIG || !cap)
				return false;
			strlcpy(out, id->cred[i], cap);
			return true;
		}
	return false;
}

bool omcid_ident_cred_read(const char *name, char *out, u32 cap)
{
	if (!omcid_ident_cred(g_ident, name, out, cap))
		return false;
	if (g_cred_seen)
		g_cred_seen(name, out);
	return true;
}

void omcid_ident_cred_observe(omcid_ident_cred_seen_fn fn) { g_cred_seen = fn; }

_Static_assert((int)OMCID_CRED_ENV == (int)OMNG_LOID_ENV && (int)OMCID_CRED_CONFIG == (int)OMNG_LOID_CONFIG &&
	       (int)OMCID_CRED_REFUSED == (int)OMNG_LOID_REFUSED, "omcid's cred_src codes are omng_loid.h's");
_Static_assert(sizeof(((struct omcid_ident *)0)->cred[0]) == OMNG_LOID_MAX + 1, "cred[] holds omng_loid_config's text");
static u8 cred_field(char *raw, u32 len, char *out)
{
	return omng_loid_config(raw, len, out);
}

void omcid_ident_lay(const u8 *b, u32 n, u32 size, bool space, u8 *out)
{
	while (n && !b[n - 1])
		n--;
	if (n > size)
		n = size;
	memcpy(out, b, n);
	memset(out + n, space ? ' ' : 0, size - n);
}

bool omcid_cfg_pad_space(const struct omcid_profile *pr)
{
	return omcid_prof_from(pr, "ident_pad") == OMCID_BY_MODEL && pr->base && pr->base->ident_pad == 2u;
}

/* THE LAYING OF A LABEL (omcid_config.h) */
const u8 OMCID_PL_LEN[OMCID_PL__N] = { 4, 20, 14, 14, 14 };
static const char *const PL_ROW[OMCID_PL__N] = { "vendor_id", "equipment_id", "ont_version", "sw_version_0", "sw_version_1" };

int omcid_cfg_label_row(const char *id)
{
	for (u32 w = 0; id && w < OMCID_PL__N; w++)
		if (str_eq(PL_ROW[w], id))
			return (int)w;
	return -1;
}

bool omcid_cfg_label_space(const struct omcid_profile *pr, u32 which)
{
	return which != OMCID_PL_VENDOR && which < OMCID_PL__N && omcid_cfg_pad_space(pr);
}

bool omcid_cfg_label_picture(const struct omcid_profile *pr, const struct omcid_cell *x)
{
	return x && x->cls == 7 && omcid_persona_picture(pr->base);
}

void omcid_cfg_label_lay(const struct omcid_profile *pr, u32 which, const u8 *b, u32 n, u8 *out)
{
	if (which < OMCID_PL__N)
		omcid_ident_lay(b, n, OMCID_PL_LEN[which], omcid_cfg_label_space(pr, which), out);
}

/* label `which`'s TEXT t laid at its coordinate (the identity in force's texts: ident_src, ident_resolve) */
static void label_lay_text(const struct omcid_profile *pr, u32 which, const char *t, u8 *out)
{
	u8 b[256];
	u32 n = omng_ident_decode(t, b, sizeof b);
	if (n > sizeof b)
		n = sizeof b;
	omcid_cfg_label_lay(pr, which, b, n, out);
}

static u8 ident_src(const struct omcid_profile *pr, u32 which, const char *t, const char *raw, u8 *out)
{
	if (!t)
		return raw[0] ? OMCID_ID_REFUSED : OMCID_ID_EEPROM;
	label_lay_text(pr, which, t, out);
	return OMCID_ID_CONFIG;
}


/* the unit's option of an identity text, by OMCID_PL_* */
static const char *const PL_UCI[OMCID_PL__N] = { "gpon.onu.vendor_id", "gpon.onu.equipment_id", "gpon.onu.ont_version",
						 "gpon.onu.omcid_version", "gpon.onu.omcid_version2" };
/* THE UNIT LAYER: the unit's options a row of the loop reads, and where the resolve keeps each text as read */
static const struct { const char *uci; size_t off; } UNIT[] = {
	{ "gpon.onu.vendor_id", offsetof(struct omcid_cfg, vendor_id) },
	{ "gpon.onu.equipment_id", offsetof(struct omcid_cfg, equipment_id) },
	{ "gpon.onu.ont_version", offsetof(struct omcid_cfg, ont_version) },
	{ "gpon.onu.omcid_version", offsetof(struct omcid_cfg, omcid_version) },
	{ "gpon.onu.omcid_version2", offsetof(struct omcid_cfg, omcid_version2) },
	{ "gpon.onu.omcc_version", offsetof(struct omcid_cfg, omcc_raw) },
};
/* in each layer image 1 takes image 0's version unless it has its own (R3) */
static const char *const FALLBACK[][2] = { { "sw_version_1", "sw_version_0" } };

/* the unit's text of option uci as read ("" = none, or no option of the unit layer — or no configuration: omcid_profile_of) */
static const char *unit_text(const struct omcid_cfg *c, const char *uci)
{
	for (u32 i = 0; c && uci && i < ARRAY_LEN(UNIT); i++)
		if (str_eq(UNIT[i].uci, uci))
			return (const char *)c + UNIT[i].off;
	return "";
}

/* THE CUSTOM PROFILE's lists, by enum omng_prow_kind — the option of the section each is read
 * from (cfg_resolve below: gpon.<section>.<option>; the registry's TYPE row gpon.@profile.<option>) */
const char *const OMCID_PROF_LIST[OMNG_PROW__N] = { "class", "attr", "answer", "policy", "fact" };

/* the unit's text of option uci STATES its row: THE validator takes it (C2: an empty text is no value, a text that decodes to
 * zero bytes only is refused); the OMCC version also when the command line gives it (-o: omcid runs what it is told) */
static bool unit_takes(const struct omcid_cfg *c, u32 given, const char *uci)
{
	const char *t = unit_text(c, uci);
	if (!uci)
		return false;   /* (a row of the profile: no option) */
	if (str_eq(uci, "gpon.onu.omcc_version") && (given & OMCID_OPT_O))
		return true;
	return t[0] && gk_check(uci, t, NULL, NULL, NULL, 0) == GK_OK;
}

u8 omcid_cfg_omcc_run(const struct omcid_cfg *c, const struct omcid_cfg_io *io)
{
	u32 v = OMCID_OMCC_DEFAULT;
	if (c->omcc_src == OMCID_SRC_ARGV || !c->from_uci)
		v = io ? io->omcc_argv : 0u;
	else if (unit_takes(c, 0, "gpon.onu.omcc_version")) {
		if (parse_u32_full(c->omcc_raw, 10, &v) != 0)
			v = OMCID_OMCC_DEFAULT;
	} else if (c->learn == OMCID_LEARN_IN_FORCE && parse_u32_full(c->learn_v, 10, &v) != 0) {
		v = OMCID_OMCC_DEFAULT;
	}
	return omcid_omcc_version_of(v);
}

static bool setting_states(const struct omcid_profile *pr, u32 l, const struct profile_field *f)
{
	const struct omcid_persona *q = omcid_prof_layer(pr, l);
	if (!q || q->kind == OMCID_PK_FAMILY)
		return false;
	return str_eq(f->id, "ident_pad") ? q->ident_pad != 0 : str_eq(f->id, "card_identity") ? q->card_stated :
	       str_eq(f->id, "iop_mask") ? q->iop_set : false;
}

/* THE UNIT's statement of value row i (field f) into *o, when the row's option is set — taken by THE validator or refused (-o
 * on the command line: taken) —, else, for image 1, image 0's when that one is taken (R3); its bytes in the row's form */
static void unit_own(struct omcid_prof_own *o, const struct omcid_cfg *c, u32 given, const struct profile_field *f, u32 i)
{
	const struct profile_field *g = f;
	if (!f->uci || (!unit_text(c, f->uci)[0] && !unit_takes(c, given, f->uci))) {
		for (u32 k = 0; k < ARRAY_LEN(FALLBACK); k++)
			if (str_eq(f->id, FALLBACK[k][0]) && unit_takes(c, given, profile_field_find(FALLBACK[k][1])->uci))
				g = profile_field_find(FALLBACK[k][1]);
		if (g == f)
			return;
		i = (u32)omcid_prof_row(g->id);
	}
	memset(o, 0, sizeof *o);
	o->store = OMCID_BY_UNIT;
	o->src = (u8)i;
	o->taken = unit_takes(c, given, g->uci);
	if (o->taken && !omcid_prof_value(g, unit_text(c, g->uci), o->bytes, &o->len))
		o->len = 0;   /* (an -o with no text of the configuration's: the module runs it, there is nothing to compare) */
}

/* a side of THE comparison from a value's bytes b[0..n) in the row's form: a number (num / enum / omcc) by its value, an
 * identity text (ident:N) by its N bytes 0x00-padded, a hex cell (hex:N) by its bytes (val / hex: the caller's buffers) */
static void cmp_side(const char *form, const u8 *b, u32 n, char *val, size_t vcap, char *hex, struct gk_cmp_side *s)
{
	unsigned w = 0;
	u32 v = 0;
	s->value = s->hex = NULL;
	hex[0] = 0;
	if (!strncmp(form, "ident:", 6) && sscanf(form + 6, "%u", &w) == 1 && w && w <= OMCID_PROF_CELL_MAX) {
		for (u32 k = 0; k < w; k++)
			snprintf(hex + 2u * k, 3, "%02x", k < n ? b[k] : 0u);
		s->hex = hex;
		return;
	}
	if (!strncmp(form, "hex:", 4)) {
		for (u32 k = 0; k < n && k < OMCID_PROF_CELL_MAX; k++)
			snprintf(hex + 2u * k, 3, "%02x", b[k]);
		s->hex = hex;
		return;
	}
	for (u32 k = 0; k < n && k < 4u; k++)
		v = v << 8 | b[k];
	snprintf(val, vcap, "%u", (unsigned)v);
	s->value = val;
}

const u8 *omcid_cfg_label_bytes(const struct omcid_profile *pr, int w, const struct omcid_cell *x, const u8 *b, u32 *n, u8 *out)
{
	if (w < 0 || w >= (int)OMCID_PL__N || omcid_cfg_label_picture(pr, x))
		return b;
	omcid_cfg_label_lay(pr, (u32)w, b, *n, out);
	*n = OMCID_PL_LEN[w];
	return out;
}

static u8 row_same(const struct omcid_profile *pr, const struct profile_field *f, const struct omcid_prof_cell *r)
{
	char form[GK_PERSONA_LIST_MAX + 64], ov[16], uv[16], oh[2u * OMCID_PROF_CELL_MAX + 1u], uh[2u * OMCID_PROF_CELL_MAX + 1u];
	struct gk_cmp_side own, und = { NULL, NULL };
	u8 mb[OMCID_PROF_CELL_MAX], mn = 0, same, lo[OMCID_PROF_CELL_MAX], lu[OMCID_PROF_CELL_MAX];
	const int w = omcid_cfg_label_row(f->id);
	u32 on, un;
	bool omcc;
	if (!r->own.taken)
		return GK_CMP_NONE;
	if (!f->cell)
		return r->own.store != OMCID_BY_PROFILE ? GK_CMP_NONE :
		       pr->rows[OMNG_PROW_POLICY].state[r->own.src] == OMCID_CS_SAME ? GK_CMP_SAME : GK_CMP_DIFFERS;
	if (!r->own.len || !gk_cell_form(f->cell, form, sizeof form, NULL))
		return GK_CMP_NONE;
	omcc = str_eq(f->id, "omcc") && omcid_prof_value(f, OMCID_OMCC_DEFAULT_TEXT, mb, &mn);
	on = r->own.len;
	cmp_side(form, omcid_cfg_label_bytes(pr, w, NULL, r->own.bytes, &on, lo), on, ov, sizeof ov, oh, &own);
	if (r->under && r->under->state == OMCID_CELL_VALUE) {
		un = r->under->len;
		cmp_side(form, omcid_cfg_label_bytes(pr, w, r->under, r->under->bytes, &un, lu), un, uv, sizeof uv, uh, &und);
	} else if (omcc) {
		cmp_side(form, mb, mn, uv, sizeof uv, uh, &und);
	}
	same = (u8)gk_compare(form, &own, &und);
	if (same == GK_CMP_SAME && omcc) {   /* (his value equal to the layers': is it also the module's own run?) */
		cmp_side(form, mb, mn, uv, sizeof uv, uh, &und);
		same = (u8)gk_compare(form, &own, &und);
	}
	return same;
}

/* the PROFILE_POLICY row of a setting's name (-1 = none) */
static int setting_pp(const char *id)
{
	for (u32 r = 0; r < PP__N; r++)
		if (str_eq(PROFILE_POLICY[r].name, id))
			return (int)r;
	return -1;
}

static void c_learn_judge(struct omcid_cfg *c, const struct omcid_profile *pr, struct omcid_prof_cell *r, u32 i)
{
	bool sw = false;
	const char *name = pr->base && pr->base->name ? pr->base->name : "-";
	for (u32 l = 0; l < OMCID_LAYERS_MAX; l++)
		sw = sw || pr->cell_sw[l][i] != 0;
	if (r->from != OMCID_BY_MODULE || sw)
		c->learn = OMCID_LEARN_OWNER;
	else if (!str_eq(c->learn_for, name))
		c->learn = OMCID_LEARN_OTHER_MODEL;
	else {
		c->learn = OMCID_LEARN_IN_FORCE;
		r->from = OMCID_BY_LINE;
	}
}

const char *omcid_learn_state_name(u8 st)
{
	switch (st) {
	case OMCID_LEARN_IN_FORCE: return "in_force";
	case OMCID_LEARN_OTHER_MODEL: return "another_model";
	case OMCID_LEARN_OWNER: return "owner";
	case OMCID_LEARN_REFUSED: return "refused";
	default: return "none";
	}
}

/* THE LOOP (omcid_config.h): every row's halves, what is in force and `same` (struct omcid_prof_cell), and pr->text[], from the
 * unit's options (c's; none with c NULL), the custom profile's cells (judged by the resolver: the rows' `own` of store profile)
 * and its `list policy` settings, and the layers */
void omcid_cfg_cell_loop(struct omcid_profile *pr, const struct omcid_cfg *c, u32 given)
{
	memset(pr->text, 0, sizeof pr->text);
	for (u32 pass = 0; pass < 2; pass++)   /* the settings, then the cells */
		for (u32 i = 0; omcid_prof_row_field(i); i++) {
			const struct profile_field *f = omcid_prof_row_field(i), *g = f;
			struct omcid_prof_cell *r = &pr->cell[i];
			int pp = f->cell ? -1 : setting_pp(f->id);
			if ((pass == 0) != !f->cell)
				continue;
			r->from = r->under_from = OMCID_BY_MODULE;
			r->cell = r->under = NULL;
			if (!f->cell || r->own.store == OMCID_BY_UNIT)   /* (the custom profile's cells are the resolver's: prof_cells) */
				r->own = (struct omcid_prof_own){ .store = OMCID_BY_MODULE };
			/* THE UNIT — its statement kept whether or not it is in force */
			unit_own(&r->own, c, given, f, i);
			if (unit_takes(c, given, f->uci)) {
				r->from = OMCID_BY_UNIT;
			} else {
				for (u32 k = 0; k < ARRAY_LEN(FALLBACK) && r->from == OMCID_BY_MODULE; k++)
					if (str_eq(f->id, FALLBACK[k][0]) && unit_takes(c, given, profile_field_find(FALLBACK[k][1])->uci)) {
						r->from = OMCID_BY_UNIT;
						g = profile_field_find(FALLBACK[k][1]);
					}
			}
			if (r->from == OMCID_BY_MODULE && r->own.store == OMCID_BY_PROFILE && r->own.taken)
				r->from = OMCID_BY_PROFILE;
			if (r->from == OMCID_BY_MODULE && pp >= 0 && omcid_prof_policy_states(pr, f->id, NULL)) {
				r->from = OMCID_BY_PROFILE;
				r->own = (struct omcid_prof_own){ .store = OMCID_BY_PROFILE, .taken = true, .src = pr->pol_item[pp] };
			}
			if (c && str_eq(f->id, "omcc") && c->learn != OMCID_LEARN_NONE && c->learn != OMCID_LEARN_REFUSED)
				c_learn_judge((struct omcid_cfg *)c, pr, r, i);
			/* THE LAYERS UNDER THE OWNER — walked for every row, whoever gives it: the first statement in force is `under` */
			for (u32 l = 0; omcid_prof_layer(pr, l); l++) {
				const struct omcid_cell *x;
				bool fam = omcid_prof_layer(pr, l)->kind == OMCID_PK_FAMILY;
				if (!f->cell) {
					if (!setting_states(pr, l, f))
						continue;
					r->under_from = OMCID_BY_MODEL;
					break;
				}
				x = omcid_prof_cell_in(pr, l, (int)i);
				for (u32 k = 0; k < ARRAY_LEN(FALLBACK); k++)   /* (image 1 takes image 0's unless it has its own value) */
					if (str_eq(f->id, FALLBACK[k][0])) {
						const struct omcid_cell *y = omcid_prof_cell_in(pr, l, omcid_prof_row(FALLBACK[k][1]));
						if (y && (!x || (x->state != OMCID_CELL_VALUE && y->state == OMCID_CELL_VALUE)))
							x = y;
					}
				if (!x || (r->under && x->state != OMCID_CELL_VALUE))
					continue;
				r->under = x;
				r->under_from = fam ? OMCID_BY_FAMILY : OMCID_BY_MODEL;
				if (x->state == OMCID_CELL_VALUE)
					break;
			}
			/* IN FORCE where the owner gives nothing: the layers' value (a setting: the model's member), else the module's */
			if (r->from == OMCID_BY_MODULE && (!f->cell || (r->under && r->under->state == OMCID_CELL_VALUE))) {
				r->from = r->under_from;
				r->cell = f->cell ? r->under : NULL;
			}
			r->same = row_same(pr, f, r);
			/* an identity text in force, in its option's grammar: the unit's (image 1 may take image 0's), else the model's
			 * cell — its `typed` text, else its bytes rendered; a version that is an ME 7 picture's has none
			 * (omcid_me_swimage.c presents it) */
			for (u32 w = 0; w < OMCID_PL__N; w++) {
				if (!str_eq(f->uci, PL_UCI[w]))
					continue;
				if (r->from == OMCID_BY_UNIT)
					strlcpy(pr->text[w], unit_text(c, g->uci), sizeof pr->text[w]);
				else if (r->cell && !omcid_cfg_label_picture(pr, r->cell) && r->cell->typed)
					strlcpy(pr->text[w], r->cell->typed, sizeof pr->text[w]);
				else if (r->cell && !omcid_cfg_label_picture(pr, r->cell))
					(void)omng_ident_render(r->cell->bytes, r->cell->len, pr->text[w]);
			}
		}
	/* the unit's texts that were refused (named in owner.changes[]: the next layer applies) */
	for (u32 w = 0; w < OMCID_PL__N; w++)
		pr->label_bad[w] = unit_text(c, PL_UCI[w])[0] && !unit_takes(c, given, PL_UCI[w]);
}

/* THE TEXT IN FORCE of an identity text — the loop's (the owner's option, else the model's cell); NULL = the
 * module's own source (the EEPROM, the boot loader's image versions) or the model's ME 7 picture. which = OMCID_PL_* */
const char *omcid_cfg_label_text(const struct omcid_cfg *c, u32 which, u8 *from)
{
	if (from)
		*from = which < OMCID_PL__N ? omcid_prof_from(&c->prof, PL_ROW[which]) : OMCID_BY_MODULE;
	return which < OMCID_PL__N && c->prof.text[which][0] ? c->prof.text[which] : NULL;
}

const char *omcid_cfg_sw_text(const struct omcid_cfg *c, u32 img, u8 *from)
{
	return omcid_cfg_label_text(c, OMCID_PL_SW0 + (img ? 1u : 0u), from);
}

void omcid_card_preset(u32 word, u8 *card)
{
	memset(card, 0, 6);
	if (word >= OMCID_ME6_VERSION)
		card[gk_ucell_kind_of(6, 4)] = GK_CS_ONT_VERSION;
	if (word >= OMCID_ME6_ALL) {
		card[gk_ucell_kind_of(6, 5)] = GK_CS_VENDOR_ID;
		card[gk_ucell_kind_of(6, 9)] = GK_CS_EQUIPMENT_ID;
	}
}

u32 omcid_card_word(const u8 *card)
{
	if (card[gk_ucell_kind_of(6, 4)] != GK_CS_ONT_VERSION)
		return OMCID_ME6_OFF;
	return card[gk_ucell_kind_of(6, 5)] == GK_CS_VENDOR_ID && card[gk_ucell_kind_of(6, 9)] == GK_CS_EQUIPMENT_ID ? OMCID_ME6_ALL :
	       OMCID_ME6_VERSION;
}

u16 omcid_card_lay(const struct omcid_ident *id, u16 cls, const struct me_class *k, u8 *data)
{
	u16 laid = 0;
	unsigned kc, ka, kw;
	for (u32 i = 0; id && k && i < 6u && gk_ucell_kind(i, &kc, &ka, &kw); i++) {
		if (kc != cls || !(id->card_laid & (1u << i)))
			continue;
		for (u8 j = 0; j < k->nattr; j++)
			if (k->attrs[j].number == ka && k->attrs[j].size == kw && (u32)k->attrs[j].offset + kw <= OMCID_ME_DATA_MAX) {
				memcpy(data + k->attrs[j].offset, id->card_val[i], kw);
				laid |= omci_attr_bit((u8)ka);
			}
	}
	return laid;
}

static void card_resolve(struct omcid_cfg *c, const struct omcid_cfg_io *io, const u8 *map, const char *const *t)
{
	struct omcid_ident *id = &c->id;
	unsigned kc, ka, kw;
	memcpy(id->card_src, map, sizeof id->card_src);
	id->card_word = (u8)omcid_card_word(map);
	for (u32 i = 0; i < 6u && gk_ucell_kind(i, &kc, &ka, &kw); i++) {
		u8 *v = id->card_val[i];
		bool laid = true;
		memset(v, 0, sizeof id->card_val[i]);
		switch (map[i]) {
		case GK_CS_ONT_VERSION: case GK_CS_EQUIPMENT_ID: case GK_CS_VENDOR_ID: {
			/* the label's bytes AS ITS OWN COORDINATE PRESENTS THEM (THE LAYING: 256.2 / 257.1 / 256.1 in force, the model's
			 * padding), the field's first bytes — the ONT version not where its text is the stock "CC4.A" (7b.3) */
			u32 w = map[i] == GK_CS_ONT_VERSION ? OMCID_PL_VERSION : map[i] == GK_CS_EQUIPMENT_ID ? OMCID_PL_EQUIP :
				OMCID_PL_VENDOR;
			u8 b[32];
			laid = t[w] && !(w == OMCID_PL_VERSION && str_eq(t[w], OMCID_CFG_STOCK_VER));
			if (laid) {
				memset(b, 0, sizeof b);
				label_lay_text(&c->prof, w, t[w], b);
				memcpy(v, b, OMCID_PL_LEN[w] < kw ? OMCID_PL_LEN[w] : kw);
			}
			break;
		}
		case GK_CS_SERIAL_VENDOR:
			if ((laid = c->serial_prefix[0] != 0))
				memcpy(v, c->serial_prefix, 4);
			break;
		case GK_CS_MAC: {
			char ea[32];
			unsigned char m[6];
			eget(io, "ethaddr", ea, sizeof ea);
			if ((laid = omng_mac_unit(ea, 0, m)))
				memcpy(v, m, 6);
			break;
		}
		case GK_CS_EMPTY:
			break;
		default:   /* none, and serial: the module's own read */
			laid = false;
			break;
		}
		if (laid)
			id->card_laid |= (u16)(1u << i);
	}
}

static void ident_resolve(struct omcid_cfg *c, const struct omcid_cfg_io *io)
{
	struct omcid_ident *id = &c->id;
	struct omcid_profile *pr = &c->prof;
	const struct omcid_persona *d = pr->base;
	const struct omcid_cell *x;
	struct omcid_cell tmp;
	const char *t[OMCID_PL__N];
	memset(id, 0, sizeof *id);
	id->on = true;
	id->tm = -1;
	id->omcc = -1;
	id->product = -1;
	id->pad_space = omcid_cfg_pad_space(pr);
	for (u32 i = 0; i < OMCID_PL__N; i++)
		t[i] = omcid_cfg_label_text(c, i, NULL);
	id->vendor_src = ident_src(pr, OMCID_PL_VENDOR, t[OMCID_PL_VENDOR], c->vendor_id, id->vendor);
	id->equip_src = ident_src(pr, OMCID_PL_EQUIP, t[OMCID_PL_EQUIP], c->equipment_id, id->equip);
	/* (equipment-id-space: the model's padding over the text in force — laid by ident_src) */
	id->equip_pad = t[OMCID_PL_EQUIP] && omcid_cfg_label_space(pr, OMCID_PL_EQUIP);
	/* ONU-G version: 7b.1 (the text in force) and onu-g-version-image(-space) */
	if (t[OMCID_PL_VERSION]) {
		id->version_set = true;
		label_lay_text(pr, OMCID_PL_VERSION, t[OMCID_PL_VERSION], id->version);
	}
	/* the traffic management option (the loop): the custom profile's cell 256.4, else the model's (onu-g-tm-option-N) */
	if ((x = omcid_prof_cell_val(pr, omcid_prof_row("tm_option"), &tmp)))
		id->tm = (int)omcid_cell_num(x);
	id->tm_owner = id->tm >= 0 && omcid_prof_from(pr, "tm_option") != OMCID_BY_MODEL;
	{
		u32 card;
		u8 pre[6];
		const u8 *map = NULL;
		if (omcid_prof_from(pr, "card_identity") == OMCID_BY_PROFILE && omcid_prof_policy_states(pr, "card_identity", &card)) {
			omcid_card_preset(card, pre);
			map = pre;
		} else if (omcid_prof_from(pr, "card_identity") == OMCID_BY_MODEL && d) {
			map = d->card;
		}
		if (map)
			card_resolve(c, io, map, t);
	}
	{
		const char *src[2];
		for (u32 i = 0; i < 2; i++) {
			src[i] = omcid_cfg_sw_text(c, i, NULL);
			if (!src[i])
				continue;
			id->sw_set[i] = true;
			label_lay_text(pr, OMCID_PL_SW0 + i, src[i], id->sw[i]);
		}
	}
	if ((x = pr->cell[omcid_prof_row("omcc")].cell))
		id->omcc = (int)omcid_cell_num(x);
	else if (pr->cell[omcid_prof_row("omcc")].from == OMCID_BY_LINE) {
		u32 lv = 0;
		if (parse_u32_full(c->learn_v, 10, &lv) == 0)
			id->omcc = (int)omcid_omcc_version_of(lv);
	}
	if ((x = omcid_prof_cell_val(pr, omcid_prof_row("product_code"), &tmp)))
		id->product = (int)omcid_cell_num(x);
	{
		static char raw[OMCID_UNIT_MAX * (GK_PCELL_ITEM_MAX + 1u) + 1u];
		char item[GK_PCELL_ITEM_MAX + 1u], why[160];
		if (uget(io, "gpon.onu.unit_cell", raw, sizeof raw))
			for (const char *p = raw; *p;) {
				size_t l = strcspn(p, " ");
				struct gk_ucell u;
				bool ok = l && l < sizeof item && id->unit_n < OMCID_UNIT_MAX;
				if (ok) {
					memcpy(item, p, l);
					item[l] = 0;
					ok = gk_ucell_parse(item, &u, why, sizeof why);
				}
				for (u32 j = 0; ok && j < id->unit_n; j++)
					ok = !(id->unit[j].cls == u.cls && id->unit[j].inst == u.inst && id->unit[j].attr == u.attr);
				if (ok)
					id->unit[id->unit_n++] = u;
				else if (l && id->unit_refused < 255u)
					id->unit_refused++;
				p += l;
				if (*p)
					p++;
			}
		explicit_bzero(raw, sizeof raw);
		explicit_bzero(item, sizeof item);
	}
	{
		/* the A2 fields: LOID 191..214, LOID password 215..226 (sfp_img.c) — omng_loid.h's keys and lengths */
		char raw[1024];                           /* config_onu's CO_V */
		for (u32 i = 0; i < 2; i++) {
			if (uget(io, OMNG_LOID_KEY(i), raw, sizeof raw))
				id->cred_src[i] = cred_field(raw, OMNG_LOID_LEN(i), id->cred[i]);
			explicit_bzero(raw, sizeof raw);
		}
	}
}

int omcid_log_level_parse(const char *s)
{
	char t[24];
	u32 v = 0;
	if (!s)
		return -1;
	strlcpy(t, s, sizeof t);
	co_trim(t);
	_Static_assert(OMCID_LOG_LEVEL_MAX == 4, "the option's range is gpon_keys.h's (GKF_UINT 0..4)");
	if (strlen(s) >= sizeof t || !t[0] || gk_check("gpon.onu.omci_log_level", t, NULL, NULL, NULL, 0) != GK_OK ||
	    parse_u32_full(t, 10, &v) != 0)
		return -1;
	return (int)v;
}

/* a shape option's word as the shape step reads it: THE validator's (gpon_keys.c gk_enum_word — the row's own spelling, the
 * text in any case: omcid.sh lower-cased the option, VEIP reads veip) into w; NULL = it takes no word there (not the owner's
 * statement: the base's applies) */
static const char *shape_word(const char *key, const char *t, char w[16])
{
	return gk_enum_word(key, t, w, 16) ? w : NULL;
}

/* THE SHAPE STEP's row i (struct omcid_prof_shape): the owner's statement — his option as read (raw; "" = none),
 * rd the value the step reads from it (NULL = it reads none: refused) — and what the base gives under him (under, who: under_from),
 * and THE comparison of the two, made once, here: gk_compare by the option's form (gpon_keys.c), the loop's one function. The
 * template's row is shape_template's: its value is a source */
static bool ip_hosts_of(const char *t, u32 *v)
{
	return t && t[0] && gk_check("gpon.onu.ip_hosts", t, NULL, NULL, NULL, 0) == GK_OK && parse_u32_full(t, 10, v) == 0 &&
	       *v >= 1u && *v <= OMCID_IP_HOSTS_MAX;
}

/* a slot number as the shape row's `under` text: static, so a copied configuration (omcid_cfg_copy) points at it too */
static const char *slot_word(u8 s)
{
	static char w[256][4];
	if (!w[s][0])
		snprintf(w[s], sizeof w[s], "%u", (unsigned)s);
	return w[s];
}

static void shape_row(struct omcid_profile *pr, u32 i, const char *raw, const char *rd, const char *under, u8 under_from)
{
	struct omcid_prof_shape *r = &pr->shape[i];
	const struct profile_field *f = omcid_prof_shape_field(i);
	struct gk_cmp_side o = { rd, NULL }, u = { under, NULL };
	char form[GK_PERSONA_LIST_MAX + 64];
	r->under = under;
	r->under_from = under_from;
	r->own = (struct omcid_prof_own){ .store = raw[0] ? OMCID_BY_UNIT : OMCID_BY_MODULE, .taken = raw[0] && rd, .src = (u8)i };
	if (r->own.taken && strlen(rd) < sizeof r->own.bytes) {   /* (the value the step reads: its word or its number, as written) */
		r->own.len = (u8)strlen(rd);
		memcpy(r->own.bytes, rd, r->own.len);
	}
	gk_form_spec(gk_row(f->uci), form, sizeof form);
	r->same = r->own.taken ? (u8)gk_compare(form, &o, &u) : (u8)GK_CMP_NONE;
}

static void shape_template(struct omcid_profile *pr, const char *raw, bool named, const char *under, u8 under_from)
{
	struct omcid_prof_shape *r = &pr->shape[OMCID_SH_TEMPLATE];
	r->under = under;
	r->under_from = under_from;
	r->own = (struct omcid_prof_own){ .store = raw[0] ? OMCID_BY_UNIT : OMCID_BY_MODULE,
					  .taken = raw[0] && gk_check("gpon.onu.mib_file", raw, NULL, NULL, NULL, 0) == GK_OK,
					  .src = OMCID_SH_TEMPLATE };
	r->same = !r->own.taken ? (u8)GK_CMP_NONE : named ? (u8)GK_CMP_DIFFERS : (u8)GK_CMP_SAME;
}

/* the resolve; prefix = the serial's 4-letter vendor code the caller already holds — the credential reads are skipped
 * (omcid_cfg_resolve_draft: the running configuration's); NULL = read them */
static void cfg_resolve(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io, const char *prefix)
{
	u32 at = 0;
	char lvl[24], con[8], omcc[72];
	bool prx = false, vauto = false, named, keep;
	char uw[16], lw[16];   /* the port type's and the VEIP layout's word as THE validator reads it (shape_word) */
	const struct omcid_persona *d;
	struct omcid_profile *pr = &c->prof;
	memset(c, 0, sizeof *c);
	c->xf.slot = -1;
	c->tmpl_src = (given & OMCID_OPT_P) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->omcc_src = (given & OMCID_OPT_O) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->iop_src = (given & OMCID_OPT_I) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->lct_src = (given & OMCID_OPT_G) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->dbg_src = (given & OMCID_OPT_D) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->log_src = (given & OMCID_OPT_L) ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT;
	c->lib = omcid_library_current();
	if (given & OMCID_OPT_P) {
		omcid_profile_of(pr, NULL, NULL, false, NULL);
		pr->omcc_run = omcid_cfg_omcc_run(c, io);   /* (the command line's -o, else 160) */
		pr->shape[OMCID_SH_TEMPLATE].from = OMCID_BY_UNIT;   /* (-p: the command line's template) */
		omcid_profile_finish(c);
		return;
	}
	c->from_uci = true;

	/* every input omcid.sh read, in its order (but the two U-Boot variables: the head comment) */
	(void)uget(io, "gpon.onu.mib_file", c->mib_uci, sizeof c->mib_uci);
	(void)uget(io, "gpon.onu.uni_type", c->uni_type, sizeof c->uni_type);
	(void)uget(io, "gpon.onu.veip_layout", c->veip_layout, sizeof c->veip_layout);
	(void)uget(io, "gpon.onu.vendor_id", c->vendor_id, sizeof c->vendor_id);
	(void)uget(io, "gpon.onu.equipment_id", c->equipment_id, sizeof c->equipment_id);
	(void)uget(io, "gpon.onu.ont_version", c->ont_version, sizeof c->ont_version);
	(void)uget(io, "gpon.onu.omcc_version", omcc, sizeof omcc);
	if (uget(io, "gpon.onu.omcc_learned", c->learn_v, sizeof c->learn_v) && c->learn_v[0]) {
		(void)uget(io, "gpon.onu.omcc_learned_for", c->learn_for, sizeof c->learn_for);
		(void)uget(io, "gpon.onu.omcc_learned_was", c->learn_was, sizeof c->learn_was);
		c->learn = gk_check("gpon.onu.omcc_learned", c->learn_v, NULL, NULL, NULL, 0) == GK_OK ? OMCID_LEARN_IN_FORCE
			   : OMCID_LEARN_REFUSED;
	}
	{
		/* the upstream grant scheme's owner setting and learning switch — omcid shows which source chose the
		 * starting scheme (omcid_soe.c: the one precedence config_onu applied at boot, on the same inputs) */
		char l[8] = "";
		(void)uget(io, "gpon.onu.start_offset", c->soe_owner, sizeof c->soe_owner);
		(void)uget(io, "gpon.onu.start_offset_learn", l, sizeof l);
		c->soe_learn = gk_flag("gpon.onu.start_offset_learn", l);
	}
	{
		char sec[24], nd[24] = "", dv[24], ifn[64];
		bool has_d, has_i;
		if (uget(io, "network.lct", sec, sizeof sec) && io && io->lct_netifd &&
		    io->lct_netifd(io->user, nd, sizeof nd) != 0)
			nd[0] = 0;
		has_d = uget(io, "network.lct.device", dv, sizeof dv);
		has_i = uget(io, "network.lct.ifname", ifn, sizeof ifn);
		gk_lct_device(c->lct_dev, sizeof c->lct_dev, nd, has_d ? dv : NULL, has_i ? ifn : NULL);
		c->lct_dev_set = c->lct_dev[0] != 0;
	}
	(void)uget(io, "gpon.onu.omci_log_level", lvl, sizeof lvl);
	(void)uget(io, "gpon.onu.omci_log_to_console", con, sizeof con);
	(void)uget(io, "gpon.onu.pon_slot", c->pon_slot, sizeof c->pon_slot);
	(void)uget(io, "gpon.onu.omcid_version", c->omcid_version, sizeof c->omcid_version);
	(void)uget(io, "gpon.onu.omcid_version2", c->omcid_version2, sizeof c->omcid_version2);
	{
		/* ME 7's download mode (omcid_rl_swdl_mode decides it from this field, at the start and at every reload): blanks at
		 * either end dropped; a text longer than the field is no value — never read cut — so it means what any other
		 * word means (the default). One byte more than the field is read to tell the two apart */
		char raw[sizeof c->olt_fw_download + 1];
		long n = io && io->uci_get ? io->uci_get(io->user, "gpon.onu.olt_fw_download", raw, sizeof raw) : -1;
		if (n < 0 || strlen(raw) >= sizeof c->olt_fw_download)
			raw[0] = 0;
		co_trim(raw);
		strlcpy(c->olt_fw_download, raw, sizeof c->olt_fw_download);
	}
	(void)uget(io, "gpon.onu.olt_fw_version", c->olt_fw_version, sizeof c->olt_fw_version);
	/* power saving (ME 336): `olt` follows the OLT; absent, empty, `never` or anything THE validator refuses stays awake. LIVE.
	 * A text longer than the buffer is refused, never read cut (its blanks are dropped only after that test) */
	{
		long n = io && io->uci_get ? io->uci_get(io->user, "gpon.onu.power_saving", c->ps_raw, sizeof c->ps_raw) : -1;
		if (n < 0)
			c->ps_raw[0] = 0;
		co_trim(c->ps_raw);
		c->ps_bad = n >= (long)sizeof c->ps_raw ||
			    (c->ps_raw[0] && gk_check("gpon.onu.power_saving", c->ps_raw, NULL, NULL, NULL, 0) != GK_OK);
		c->ps_olt = !c->ps_bad && str_eq(c->ps_raw, "olt");
	}
	(void)uget(io, "gpon.onu.ip_hosts", c->ip_hosts, sizeof c->ip_hosts);   /* OURS, no omcid.sh phase */
	/* the local intent, parsed at every load (the start's and each reload's resolve) */
	(void)uget(io, "gpon.onu.uvlan", c->uvlan, sizeof c->uvlan);
	(void)uget(io, "gpon.onu.tvlan", c->tvlan, sizeof c->tvlan);
	(void)uget(io, "gpon.onu.mgmt_vlan", c->mgmt_vlan, sizeof c->mgmt_vlan);
	(void)uget(io, "gpon.onu.mc_vlan", c->mc_vlan, sizeof c->mc_vlan);   /* the TV's delivery */
	c->intent_rc = omcid_svc_intent_parse(c->uvlan, c->tvlan, c->mgmt_vlan, &c->intent);
	if (omcid_svc_intent_parse_mc(c->mc_vlan, &c->intent) < 0)
		c->intent_rc = -1;
	(void)uget(io, "gpon.onu.persona", c->persona_opt, sizeof c->persona_opt);
	/* THE CUSTOM PROFILE the option names — a section `config profile 'u_NAME'`: its base,
	 * its cells and its five other lists (the resolver judges them; a name no such section has is named, and the model is
	 * chosen from the identity) */
	if (gk_profile_section(c->persona_opt, strlen(c->persona_opt))) {
		char path[48], type[16];
		strlcpy(c->prof_sec, c->persona_opt, sizeof c->prof_sec);
		snprintf(path, sizeof path, "gpon.%s", c->prof_sec);
		c->prof_found = uget(io, path, type, sizeof type) && str_eq(type, "profile");
		if (c->prof_found) {
			snprintf(path, sizeof path, "gpon.%s.label", c->prof_sec);
			(void)uget(io, path, c->prof_label, sizeof c->prof_label);
			snprintf(path, sizeof path, "gpon.%s.base", c->prof_sec);
			(void)uget(io, path, c->prof_base, sizeof c->prof_base);
			snprintf(path, sizeof path, "gpon.%s.cell", c->prof_sec);
			(void)uget(io, path, c->prof_cell, sizeof c->prof_cell);
			for (u32 k = 0; k < OMNG_PROW__N; k++) {
				snprintf(path, sizeof path, "gpon.%s.%s", c->prof_sec, OMCID_PROF_LIST[k]);
				(void)uget(io, path, c->prof_rows[k], sizeof c->prof_rows[k]);
			}
		}
	}
	if (prefix) {
		memset(c->serial_prefix, 0, sizeof c->serial_prefix);
		strlcpy(c->serial_prefix, prefix, sizeof c->serial_prefix);
	} else {
		static const char *const src[] = { "gpon.onu.nSerial", "nSerial", "gSerial" };
		char raw[64], a[CO_SN_TEXT_LEN];
		memset(c->serial_prefix, 0, sizeof c->serial_prefix);
		for (u32 i = 0; i < ARRAY_LEN(src); i++) {
			if (i)
				eget(io, src[i], raw, sizeof raw);
			else
				(void)uget(io, src[i], raw, sizeof raw);
			co_trim(raw);
			if (co_sn_config(raw[0] ? raw : NULL, a) == CO_ID_SET) {
				memcpy(c->serial_prefix, a, 4);
				break;
			}
		}
		explicit_bzero(raw, sizeof raw);
		explicit_bzero(a, sizeof a);
	}
	/* R1 the base, R2 the stack, the owner's rows, R5 / R6 the facts in force — the owner's rows judged on
	 * the layouts THE RUN registers (omcid_cfg_omcc_run reads the option's text, kept first) */
	strlcpy(c->omcc_raw, omcc, sizeof c->omcc_raw);
	if (c->learn == OMCID_LEARN_IN_FORCE && unit_takes(c, given, "gpon.onu.omcc_version"))
		c->learn = OMCID_LEARN_OWNER;
	omcid_profile_resolve(c, io);
	d = pr->base;
	omcid_cfg_cell_loop(&c->prof, c, given);

	/* Phase 7: -d (first, as omcid.sh's argv) */
	if (!(given & OMCID_OPT_D)) {
		char dd[2] = { (char)('0' + OMCID_LOG_LEVEL_DEFAULT), 0 };
		int lv = omcid_log_level_parse(lvl);
		if (lv >= 0) {
			dd[0] = (char)('0' + lv);
			c->dbg_src = OMCID_SRC_UCI;
		} else if (lvl[0]) {         /* set, but not a level: the default, and said so */
			c->dbg_bad = true;
			strlcpy(c->dbg_raw, lvl, sizeof c->dbg_raw);
		}
		opt(c, &at, "-d", dd);
	}
	/* a name THE validator refuses (a path, a text past the field) is no value: named, the automatic choice */
	c->mib_bad = c->mib_uci[0] && gk_check("gpon.onu.mib_file", c->mib_uci, NULL, NULL, NULL, 0) != GK_OK;
	named = c->mib_uci[0] && !c->mib_bad && !str_eq(c->mib_uci, "auto.ini");
	/* a name with no file behind it costs the template only: what the OLT is told of the unit is not in that file. Told apart
	 * here, before the build, because the build's fallback (omcid_cfg_resolve_fallback) cannot know which setting failed it and
	 * drops them all, the identity included */
	if (named && io->is_file) {
		snprintf(c->tmpl, sizeof c->tmpl, "%s%s", OMCID_CFG_MIBS, c->mib_uci);
		c->mib_gone = !io->is_file(io->user, c->tmpl);
		named = !c->mib_gone;
	}
	/* THE SHAPE STEP KEEPS BOTH HALVES OF EVERY ROW (struct omcid_prof_shape). The port type first: `keep` — his
	 * port type is the one of the base's own shape — is that row's comparison, made once, here */
	{
		u8 mfrom;   /* (the model's port type: ONE reader, omcid_prof_model_uni — the picker's service point is the same) */
		const char *muni = omcid_prof_model_uni(d, &mfrom);
		shape_row(pr, OMCID_SH_UNI_TYPE, c->uni_type, shape_word("gpon.onu.uni_type", c->uni_type, uw),
			  mfrom == OMCID_BY_MODEL ? muni : "pptp", mfrom);
	}
	keep = pr->shape[OMCID_SH_UNI_TYPE].same != GK_CMP_DIFFERS;
	{
		/* what the base gives under the owner's template (his port type counted): its own text, the module template it names,
		 * else the module's automatic one for the port type — his word, else the base's (R3) */
		const char *ut = shape_word("gpon.onu.uni_type", c->uni_type, uw) ? uw : d && d->uni_type ? d->uni_type : "";
		bool veip = str_eq(ut, "veip");   /* (the row's own word: the loader keeps a model's so too, omcid_library.c opt_value) */
		u8 tfrom;   /* (who gives the template in force: the row shape.template's in_force.from) */
		u8 tk = d && d->mib && keep ? OMCID_SRC_PERSONA : d && d->module_mib && keep ? OMCID_SRC_UCI : OMCID_SRC_AUTO;
		const char *tu = tk == OMCID_SRC_PERSONA ? d->mib_file : tk == OMCID_SRC_UCI ? d->module_mib :
				 veip ? OMCID_CFG_AUTO_VEIP : OMCID_CFG_AUTO_PPTP;
		shape_template(pr, c->mib_uci, named, tu, tk == OMCID_SRC_AUTO ? OMCID_BY_MODULE : OMCID_BY_MODEL);
		if (named) {
			snprintf(c->tmpl, sizeof c->tmpl, "%s%s", OMCID_CFG_MIBS, c->mib_uci);
			c->tmpl_src = OMCID_SRC_UCI;
			tfrom = OMCID_BY_UNIT;
		} else if (tk == OMCID_SRC_PERSONA) {
			/* the base's own template (embedded, omcid_main.c tmpl_load): the OEM's layout — the owner's slot and IP hosts
			 * (Phase 7b) the only transforms over it */
			strlcpy(c->tmpl, omcid_persona_mib_word(d), sizeof c->tmpl);
			c->tmpl_src = OMCID_SRC_PERSONA;
			tfrom = OMCID_BY_MODEL;
			pr->shape_device = true;
		} else if (tk == OMCID_SRC_UCI) {   /* (the module template the base names) */
			snprintf(c->tmpl, sizeof c->tmpl, "%s%s", OMCID_CFG_MIBS, d->module_mib);
			c->tmpl_src = OMCID_SRC_PERSONA;
			tfrom = OMCID_BY_MODEL;
		} else {
			const char *vl = shape_word("gpon.onu.veip_layout", c->veip_layout, lw) ? lw :
					 d && d->veip_layout ? d->veip_layout : "";
			snprintf(c->tmpl, sizeof c->tmpl, "%s%s", OMCID_CFG_MIBS, veip ? OMCID_CFG_AUTO_VEIP : OMCID_CFG_AUTO_PPTP);
			c->tmpl_src = OMCID_SRC_AUTO;
			tfrom = OMCID_BY_MODULE;
			prx = veip && str_eq(vl, "prx126");
			vauto = veip;                            /* (the one template the VEIP layout shapes) */
		}
		pr->shape[OMCID_SH_TEMPLATE].from = tfrom;
	}
	opt(c, &at, "-p", c->tmpl);
	if (!(given & OMCID_OPT_O)) {
		if (omcid_prof_from(pr, "omcc") == OMCID_BY_UNIT) {
			c->omcc_src = OMCID_SRC_UCI;
			opt(c, &at, "-o", omcc);
		} else if (omcid_prof_from(pr, "omcc") == OMCID_BY_LINE) {
			c->omcc_src = OMCID_SRC_LINE;
			c->omcc_bad = omcc[0] != 0;
			opt(c, &at, "-o", c->learn_v);
		} else {
			c->omcc_bad = omcc[0] != 0;
			opt(c, &at, "-o", OMCID_OMCC_DEFAULT_TEXT);
		}
	}
	if (!(given & OMCID_OPT_I)) {
		u32 m = 0;
		if (omcid_prof_from(pr, "iop_mask") == OMCID_BY_PROFILE && omcid_prof_policy_states(pr, "iop_mask", &m)) {
			c->iop_src = OMCID_SRC_UCI;
		} else if (omcid_prof_from(pr, "iop_mask") == OMCID_BY_MODEL) {   /* the loop: the model's mask */
			m = d->iop_mask;
			c->iop_src = OMCID_SRC_PERSONA;
		}
		snprintf(c->iop_word, sizeof c->iop_word, "%u", m);
		opt(c, &at, "-i", c->iop_word);
	}
	/* Phase 4: -g */
	if (!(given & OMCID_OPT_G)) {
		static const char *const map[][2] = { { "lct0", "-g1" }, { "lct1", "-g2" }, { "lct2", "-g3" }, { "lct3", "-g4" },
						      { "lct8", "-g9" } };
		for (u32 i = 0; i < ARRAY_LEN(map); i++)
			if (c->lct_dev_set && str_eq(c->lct_dev, map[i][0])) {
				word(c, &at, map[i][1]);
				c->lct_src = OMCID_SRC_UCI;
			}
	}
	/* Phase 7: -l */
	if (!(given & OMCID_OPT_L)) {
		if (con[0] && gk_check("gpon.onu.omci_log_to_console", con, NULL, NULL, NULL, 0) == GK_OK)
			c->log_src = OMCID_SRC_UCI;
		opt(c, &at, "-l", gk_flag("gpon.onu.omci_log_to_console", con) ? OMCID_CFG_LOG_CONSOLE : OMCID_CFG_LOG_FILE);
	}

	ident_resolve(c, io);
	c->xf.prx126 = prx;
	if (c->pon_slot[0]) {
		/* that rule IS the registry's number grammar (gpon_keys.h gk_num) — one parser for the validator and
		 * this reader (GKF_NUM 0..255) */
		unsigned v = 0;
		if (gk_check("gpon.onu.pon_slot", c->pon_slot, NULL, NULL, NULL, 0) == GK_OK && gk_num(c->pon_slot, &v))
			c->xf.slot = (int)v;
		else
			c->slot_bad = true;
	}
	{
		/* the shape step's other rows (struct omcid_prof_shape): what the base gives under each of the owner's options — the
		 * base's slot and IP hosts READ WHETHER OR NOT HE SET ONE (under any text but the one he names), and in force where he
		 * set none; his VEIP layout against the base's word (the module's stock) */
		unsigned sv = 0;
		u32 hv = 0;
		const char *ms = !named && d && d->pon_slot && gk_num(d->pon_slot, &sv) ? d->pon_slot : NULL;
		const char *mh = !named && d && d->ip_hosts && ip_hosts_of(d->ip_hosts, &hv) ? d->ip_hosts : NULL;
		const char *rw = NULL;
		if (!named && !ms && d && d->inst && !pr->shape_device) {
			const char *su = omcid_prof_shape_uni(d);   /* (the module template the base names: the port type it states) */
			bool rv = c->tmpl_src == OMCID_SRC_AUTO ? vauto : su && str_eq(su, "veip");
			int rs = omcid_persona_row_slot(pr, rv ? 329u : 11u);
			rw = rs >= 0 ? slot_word((u8)rs) : NULL;
			sv = rs >= 0 ? (unsigned)rs : 0u;
		}
		c->slot_row = c->xf.slot < 0 && rw != NULL;
		if (c->xf.slot < 0 && (ms || rw))
			c->xf.slot = (int)sv;
		if (prx && c->xf.slot < 0)
			c->xf.slot = 14;
		/* the IP hosts in all (omcid_config.h "ip_hosts"); decimal 1..10, 1 = the template's one */
		if (c->ip_hosts[0]) {
			u32 v = 0;
			if (ip_hosts_of(c->ip_hosts, &v))
				c->xf.ip_hosts = v >= 2u ? (u8)v : 0u;
			else
				c->ip_hosts_bad = true;
		} else if (mh && hv >= 2u) {
			c->xf.ip_hosts = (u8)hv;
		}
		shape_row(pr, OMCID_SH_VEIP_LAYOUT, c->veip_layout, shape_word("gpon.onu.veip_layout", c->veip_layout, lw),
			  d && d->veip_layout ? d->veip_layout : "stock", d && d->veip_layout ? OMCID_BY_MODEL : OMCID_BY_MODULE);
		shape_row(pr, OMCID_SH_PON_SLOT, c->pon_slot, c->slot_bad ? NULL : c->pon_slot, ms ? ms : rw ? rw : prx ? "14" : NULL,
			  ms || rw ? OMCID_BY_MODEL : OMCID_BY_MODULE);
		shape_row(pr, OMCID_SH_IP_HOSTS, c->ip_hosts, c->ip_hosts_bad ? NULL : c->ip_hosts, mh ? mh : "1",
			  mh ? OMCID_BY_MODEL : OMCID_BY_MODULE);
		/* IN FORCE: his taken option (under the text he names, the port type and the VEIP layout are the text's: his too);
		 * the VEIP layout shapes the module's automatic VEIP template alone — under the base's template it is that
		 * template's, under the automatic PPTP one the module's (no layout applies); else who gives the under half */
		for (u32 i = 0; i < OMCID_SH__N; i++)
			if (i != OMCID_SH_TEMPLATE)
				pr->shape[i].from = pr->shape[i].own.taken ? OMCID_BY_UNIT : pr->shape[i].under_from;
		if (c->ip_hosts_bad)   /* (a refused IP hosts option sets the base's aside too, as above: the template's one) */
			pr->shape[OMCID_SH_IP_HOSTS].from = OMCID_BY_MODULE;
		if (named) {
			pr->shape[OMCID_SH_UNI_TYPE].from = OMCID_BY_UNIT;
			pr->shape[OMCID_SH_VEIP_LAYOUT].from = OMCID_BY_UNIT;
		} else if (c->tmpl_src == OMCID_SRC_PERSONA) {
			pr->shape[OMCID_SH_VEIP_LAYOUT].from = OMCID_BY_MODEL;
		} else if (!vauto) {
			pr->shape[OMCID_SH_VEIP_LAYOUT].from = OMCID_BY_MODULE;
		}
	}
	c->xf.id = &c->id;
	c->xf.ident = c->id.vendor_src == OMCID_ID_CONFIG || c->id.equip_src == OMCID_ID_CONFIG || c->id.equip_pad ||
		      c->id.version_set || c->id.card_laid;
	c->xf.active = c->xf.ident || c->xf.prx126 || c->xf.slot >= 0 || c->xf.ip_hosts;
	/* the shape-bound facts (R4) and the keys of the profile */
	omcid_profile_finish(c);
}

void omcid_cfg_resolve(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io)
{
	cfg_resolve(c, given, io, NULL);
}

void omcid_cfg_copy(struct omcid_cfg *dst, const struct omcid_cfg *src)
{
	if (dst == src)
		return;
	memcpy(dst, src, sizeof *dst);
	for (int i = 0; i < dst->argc && i < OMCID_CFG_ARGV_MAX; i++)
		dst->argv[i] = dst->wbuf + (src->argv[i] - src->wbuf);
	dst->xf.id = src->xf.id ? &dst->id : NULL;     /* the identity lives in the struct itself */
}

/* the fallback's inputs — a filter over the real io (omcid_config.h omcid_cfg_resolve_fallback) */
struct fb_io { const struct omcid_cfg_io *io; };
static long fb_uci_get(void *user, const char *path, char *out, u32 cap)
{
	static const char *const keep[] = OMCID_CFG_FALLBACK_KEEP;
	const struct fb_io *f = (const struct fb_io *)user;
	for (u32 i = 0; i < ARRAY_LEN(keep); i++)
		if (str_eq(path, keep[i]))
			return f->io && f->io->uci_get ? f->io->uci_get(f->io->user, path, out, cap) : -1;
	if (cap)
		out[0] = 0;
	return -1;
}
static int fb_env_get(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name;
	if (cap)
		out[0] = 0;
	return -1;
}
static bool fb_is_file(void *user, const char *path)
{
	const struct fb_io *f = (const struct fb_io *)user;
	return f->io && f->io->is_file && f->io->is_file(f->io->user, path);
}
static int fb_lct_netifd(void *user, char *out, u32 cap)
{
	const struct fb_io *f = (const struct fb_io *)user;
	return f->io && f->io->lct_netifd ? f->io->lct_netifd(f->io->user, out, cap) : -1;   /* the LCT device is kept */
}

void omcid_cfg_resolve_fallback(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io)
{
	struct fb_io f = { io };
	const struct omcid_cfg_io fio = { &f, fb_uci_get, fb_env_get, fb_is_file, fb_lct_netifd, io->omcc_argv };
	omcid_cfg_resolve(c, given, &fio);
}

/* the draft's inputs — the real io under the draft's options (omcid_config.h omcid_cfg_resolve_draft) */
struct dr_io { const struct omcid_cfg_io *io; const struct omng_draft *d; const char *cut; u32 cut_cap; };
static long dr_uci_get(void *user, const char *path, char *out, u32 cap)
{
	struct dr_io *f = (struct dr_io *)user;
	const struct omng_draft_kv *kv = omng_draft_find(f->d, path);
	size_t n;
	/* the custom profile section the draft's gpon.u_NAME keys set exists in the draft — laid over the saved one of
	 * that name, over nothing when none is saved. As a Save lays it — a saved section keeps its own kind (a Save sets
	 * options, never a section's kind: one of another kind is then no custom profile, as the resolver says of it saved); none
	 * saved is made a profile */
	if (!kv && f->d && f->d->section[0] && !strncmp(path, "gpon.", 5) && str_eq(path + 5, f->d->section)) {
		long r = f->io && f->io->uci_get ? f->io->uci_get(f->io->user, path, out, cap) : -1;
		if (r >= 0)
			return r;
		if (cap)
			strlcpy(out, "profile", cap);
		return (long)strlen("profile");
	}
	if (!kv)
		return f->io && f->io->uci_get ? f->io->uci_get(f->io->user, path, out, cap) : -1;
	if (cap)
		out[0] = 0;
	if (!kv->val[0])
		return -1;                       /* unset: the option is absent (UCI's delete) */
	n = strlen(kv->val);
	if (n >= cap && !f->cut) {               /* the reader's field is shorter: the text would be cut — refused, never resolved */
		f->cut = kv->key;
		f->cut_cap = cap ? cap - 1u : 0u;
	}
	if (cap)
		strlcpy(out, kv->val, cap);
	return (long)n;
}
static int dr_env_get(void *user, const char *name, char *out, u32 cap)
{
	(void)user; (void)name;
	if (cap)
		out[0] = 0;
	return -1;                               /* (the serial's maker code is the caller's: no credential is read) */
}
static bool dr_is_file(void *user, const char *path)
{
	const struct dr_io *f = (const struct dr_io *)user;
	return f->io && f->io->is_file && f->io->is_file(f->io->user, path);
}
static int dr_lct_netifd(void *user, char *out, u32 cap)
{
	(void)user;
	if (cap)
		out[0] = 0;
	return -1;                               /* the LCT port is no part of the profile: netifd is not asked */
}

int omcid_cfg_resolve_draft(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io, const struct omng_draft *d,
			    const char *serial_prefix, char *why, u32 cap)
{
	struct dr_io f = { io, d, NULL, 0 };
	const struct omcid_cfg_io dio = { &f, dr_uci_get, dr_env_get, dr_is_file, dr_lct_netifd, io->omcc_argv };
	char saved[sizeof c->persona_opt];
	/* a draft sets the custom profile its own gpon.onu.persona names, else the SAVED one's — a key of
	 * another section is refused, named (omng_draft.h omng_draft_section), before anything is resolved */
	if (d && d->section[0]) {
		bool have = uget(io, "gpon.onu.persona", saved, sizeof saved);
		if (omng_draft_section(d, have ? saved : NULL, why, cap) != 0) {
			memset(c, 0, sizeof *c);
			return -1;
		}
	}
	cfg_resolve(c, given, &dio, serial_prefix ? serial_prefix : "");
	if (f.cut) {
		snprintf(why, cap, "%s: omcid reads at most %u bytes of it", f.cut, (unsigned)f.cut_cap);
		return -1;
	}
	return 0;
}

void omcid_cfg_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user)
{
	char l[OMCID_CFG_LINE_MAX];   /* (every line below fits: the table line is the longest — a label and a reason; the others name
				       * a label, a name, the template's path of c->tmpl) */
	_Static_assert(sizeof "[omcid] Use OMCI mib file: %s" + sizeof c->tmpl <= sizeof l, "the template line, whole");
	if (!c->from_uci)
		return;
	snprintf(l, sizeof l, "[omcid] Use OMCI mib file: %s", c->tmpl);
	say(user, l);
	/* the profile in force, as plain words (a refused name first: the automatic choice below is what runs) */
	{
		const struct omcid_profile *pr = &c->prof;
		const struct omcid_persona *d = pr->base, *st = pr->family;
		if (pr->base_bad) {
			if (pr->base_why == OMCID_BB_SECTION)
				snprintf(l, sizeof l, "[omcid] gpon.onu.persona '%s': there is no custom profile of that name: the model is "
					 "chosen from the identity instead", c->persona_opt);   /* (a name the validator took: quoted) */
			else if (pr->base_why == OMCID_BB_PROFILE_BASE)
				snprintf(l, sizeof l, "[omcid] gpon.%s.base is not auto, generic or a device of the persona library: "
					 "the model is chosen from the identity instead", c->prof_sec);
			else
				snprintf(l, sizeof l, "[omcid] gpon.onu.persona is not a device of the persona library: the device is "
					 "chosen from the identity instead");
			say(user, l);
		}
		if (pr->table_dev) {
			snprintf(l, sizeof l, OMCID_CFG_TABLE_LINE, pr->table_dev, pr->table_why);   /* (table_dev: a device's label) */
			say(user, l);
		}
		if (pr->generic) {
			snprintf(l, sizeof l, "[omcid] No device persona (gpon.onu.persona generic): the OLT gets %s",
				 st ? "the answers of the stack in force" : "the default answers");
			say(user, l);
		} else if (pr->base_by == OMCID_BASE_OWNER && d) {
			snprintf(l, sizeof l, "[omcid] The device persona is %s, chosen in the settings (gpon.onu.persona %s)", d->label,
				 d->name);
			say(user, l);
		}
		if (pr->idmatch == 0) {
			snprintf(l, sizeof l, "[omcid] The vendor id and equipment id are not those of a %s: the OLT may refuse the module",
				 d->label);
			say(user, l);
		}
		if (pr->shape_device) {
			if (pr->base_by == OMCID_BASE_OWNER)
				snprintf(l, sizeof l, "[omcid] Answering the OLT as a %s does (its MIB layout)", d->label);
			else
				snprintf(l, sizeof l, "[omcid] The identity is a %s: answering the OLT as that unit does", d->label);
			say(user, l);
		} else if (d) {
			snprintf(l, sizeof l, "[omcid] The OLT gets the answers %s's firmware gives%s%s", d->label,
				 pr->unsupported == OMCID_UNSUP_REFUSE ? " (a request this module cannot carry out is refused)" : "",
				 (!d->mib && !d->module_mib) || c->tmpl_src == OMCID_SRC_PERSONA ? "" : c->tmpl_src == OMCID_SRC_UCI ?
				 "; the MIB layout is the template named in the settings, not the device's own" :
				 "; the MIB layout is the module's own for the port type set in the settings, not the device's own");
			say(user, l);
		}
		if (st && pr->family_by == OMCID_FAM_MODEL) {
			snprintf(l, sizeof l, "[omcid] The OMCI software family is %s (the device's own)", st->label ? st->label : st->name);
			say(user, l);
		}
		omcid_profile_refusals_log(c, say, user);
	}
	if (c->xf.prx126) {
		snprintf(l, sizeof l, "[omcid] Patching MIB: veip_layout=prx126 (VEIP TCP/UDP pointer 0xffff, slot %d)", c->xf.slot);
		say(user, l);
	}
	if (c->mib_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.mib_file is not the name of a file of /etc/mibs: not applied, the template is "
			 "chosen automatically");
		say(user, l);
	}
	if (c->mib_gone) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.mib_file names %s, and there is no such file in /etc/mibs: the template is chosen "
			 "automatically, every other setting is applied", c->mib_uci);
		say(user, l);
	}
	if (c->slot_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.pon_slot is not a number 0..255: not applied");
		say(user, l);
	}
	if (c->ip_hosts_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.ip_hosts is not a number 1..%u: not applied", OMCID_IP_HOSTS_MAX);
		say(user, l);
	}
	if (c->xf.ip_hosts) {
		char ids[64];
		u32 n = 0, at = 0;
		for (u32 k = 0; k < c->xf.nedit; k++)
			n += c->xf.edit[k].kind == OMCID_XF_EDIT_ADD && c->xf.edit[k].cls == 134u ? 1u : 0u;
		ids[0] = 0;
		for (u32 k = 0, i = 0; k < c->xf.nedit; k++) {
			if (c->xf.edit[k].kind != OMCID_XF_EDIT_ADD || c->xf.edit[k].cls != 134u)
				continue;
			i++;
			at += (u32)snprintf(ids + at, at < sizeof ids ? sizeof ids - at : 0, "%s%u",
					    i == 1 ? "" : i == n ? " and " : ", ", (unsigned)c->xf.edit[k].to);
			if (at >= sizeof ids)
				break;
		}
		if (c->xf.ip_hosts_no_base)
			snprintf(l, sizeof l, "[omcid] ip_hosts=%u: the MIB shows the OLT no IP host of the module, none added",
				    (unsigned)c->xf.ip_hosts);
		else if (!n)
			snprintf(l, sizeof l, "[omcid] ip_hosts=%u: no IP host config data instance added",
				 (unsigned)c->xf.ip_hosts);
		else
			snprintf(l, sizeof l, "[omcid] Patching MIB: ip_hosts=%u (IP host config data added as instance%s %s)",
				    (unsigned)c->xf.ip_hosts, n == 1 ? "" : "s", ids);
		say(user, l);
	}
	if (c->dbg_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.omci_log_level is not a level 0-%d: omcid uses level %d", OMCID_LOG_LEVEL_MAX,
			    OMCID_LOG_LEVEL_DEFAULT);
		say(user, l);
	}
	if (c->omcc_bad) {
		snprintf(l, sizeof l, "[omcid] gpon.onu.omcc_version is not an OMCC version omcid knows (128-134, 150, "
			    "160-164, 176-180): ignored, as if empty (" CO_OMCC_STOCK_ELSE ")");
		say(user, l);
	}
	if (c->xf.slot >= 0) {
		/* omcid.sh: "pon_slot=$mib_slot (0x$slot_hex)" — the option's own text (0x0e, 010 …), else the prx126 default */
		if (c->pon_slot[0] && !c->slot_bad)
			snprintf(l, sizeof l, "[omcid] Patching MIB: pon_slot=%s (0x%02x)", c->pon_slot, (unsigned)c->xf.slot);
		else
			snprintf(l, sizeof l, "[omcid] Patching MIB: pon_slot=%d (0x%02x)", c->xf.slot, (unsigned)c->xf.slot);
		say(user, l);
	}
	{
		const int k4 = gk_ucell_kind_of(6, 4), k5 = gk_ucell_kind_of(6, 5), k9 = gk_ucell_kind_of(6, 9);
		const struct omcid_ident *x = &c->id;
		bool v4 = (x->card_laid & (1u << k4)) && x->card_src[k4] == GK_CS_ONT_VERSION;
		bool all = v4 && (x->card_laid & (1u << k5)) && x->card_src[k5] == GK_CS_VENDOR_ID && (x->card_laid & (1u << k9)) &&
			   x->card_src[k9] == GK_CS_EQUIPMENT_ID;
		char w[160] = "";
		unsigned kc, ka, kw;
		if (v4) {
			const char *th = omcid_cfg_label_text(c, OMCID_PL_VERSION, NULL);
			snprintf(l, sizeof l, "[omcid] Patching MIB: syncing Circuit Pack version to ont_version=%s", th ? th : c->ont_version);
			say(user, l);
		}
		if (all) {
			snprintf(l, sizeof l, "[omcid] Patching MIB: circuit packs carry the identity (card_identity=all)");
			say(user, l);
		}
		for (u32 i = 0; i < 6u && gk_ucell_kind(i, &kc, &ka, &kw); i++)
			if ((x->card_laid & (1u << i)) && !(v4 && (int)i == k4) && !(all && ((int)i == k5 || (int)i == k9)))
				snprintf(w + strlen(w), sizeof w - strlen(w), "%s%u.%u<-%s", w[0] ? " " : "", kc, ka, gk_card_src_word(x->card_src[i]));
		if (w[0]) {
			snprintf(l, sizeof l, "[omcid] Patching MIB: the cards carry the identity (%s)", w);
			say(user, l);
		}
	}
	if (c->id.unit_n || c->id.unit_refused) {
		snprintf(l, sizeof l, "[omcid] The unit's own card values (gpon.onu.unit_cell): %u taken, %u refused", (unsigned)c->id.unit_n,
			 (unsigned)c->id.unit_refused);
		say(user, l);
	}
}

/* ------------------------------------------------------------------------------------------------ the document */
/* rendered through the reply builder (omcid_rb.h) — JSON text for the file (omcid_rbjson.c), a blob_buf for
 * the ubus `status` reply: ONE renderer; the numbers typed by value and "" as null (omcid_rb_num / omcid_rb_kstr) */
static const char *base_of(const char *p)
{
	const char *s = p ? strrchr(p, '/') : NULL;
	return s ? s + 1 : (p ? p : "");
}

static void edits(const struct omcid_rb_ops *rb, const char *name, const struct omcid_mib_xform *xf, u8 kind)
{
	rb->array_open(rb->u, name);
	for (u32 i = 0; i < xf->nedit; i++) {
		const struct omcid_xf_edit *e = &xf->edit[i];
		if (e->kind != kind)
			continue;
		rb->table_open(rb->u, NULL);
		rb->u32(rb->u, "class", e->cls);
		if (kind == OMCID_XF_EDIT_MOVE) {
			rb->u32(rb->u, "from", e->from);
			rb->u32(rb->u, "to", e->to);
		} else {
			rb->u32(rb->u, "instance", e->to);
			if (kind != OMCID_XF_EDIT_ADD) {
				rb->u32(rb->u, "attr", e->attr);
				rb->hex(rb->u, "hex", e->bytes, e->len);
			}
		}
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
}

static void hexn(const struct omcid_rb_ops *rb, const char *k, bool set, const u8 *b, u32 n)
{
	if (set)
		rb->hex(rb->u, k, b, n);
	else
		rb->null(rb->u, k);
}

/* the unit's option gpon.onu.<k> as read, when THE validator takes it; null otherwise (absent or refused) */
static void unit_kstr(const struct omcid_rb_ops *rb, const char *k, const char *t)
{
	char key[40];
	snprintf(key, sizeof key, "gpon.onu.%s", k);
	omcid_rb_kstr(rb, k, t[0] && gk_check(key, t, NULL, NULL, NULL, 0) == GK_OK ? t : NULL);
}

static void ident_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c)
{
	static const char *const me6n[] = { "off", "version", "all" };
	static const char *const vsrc[] = { "eeprom", "uci", "refused" };
	static const char *const csrc[] = { "env", "uci", "refused" };   /* OMCID_CRED_* */
	const struct omcid_ident *id = &c->id;
	/* "device" = the model's cell, where the option gives none (the identity's own words: THE CELL LOOP's from) */
	const struct omcid_profile *p = &c->prof;
	static const char *const SWR[2] = { "sw_version_0", "sw_version_1" };
	bool on = c->from_uci && id->on;
	rb->boolean(rb->u, "applied", on);
	rb->str(rb->u, "me6", on ? me6n[id->card_word % 3u] : "off");
	if (!on) {
		rb->null(rb->u, "sources");
		rb->null(rb->u, "presented");
		return;
	}
	rb->table_open(rb->u, "sources");
	rb->str(rb->u, "vendor_id", id->vendor_src == OMCID_ID_CONFIG && omcid_prof_from(p, "vendor_id") == OMCID_BY_MODEL ? "device" :
		vsrc[id->vendor_src % 3u]);
	rb->str(rb->u, "equipment_id", id->equip_pad ? (omcid_prof_from(p, "equipment_id") == OMCID_BY_MODEL ? "device_pad" : "uci_pad") :
		id->equip_src == OMCID_ID_CONFIG && omcid_prof_from(p, "equipment_id") == OMCID_BY_MODEL ? "device" : vsrc[id->equip_src % 3u]);
	rb->str(rb->u, "ont_version", !id->version_set ? "template" : omcid_prof_from(p, "ont_version") == OMCID_BY_MODEL ? "device" : "uci");
	rb->str(rb->u, "tm_option", id->tm < 0 ? "template" : omcid_prof_from(p, "tm_option") == OMCID_BY_MODEL ? "device" : "uci");
	rb->array_open(rb->u, "sw_version");
	for (u32 i = 0; i < 2; i++)
		rb->str(rb->u, NULL, !id->sw_set[i] ? "env" : omcid_prof_from(p, SWR[i]) == OMCID_BY_MODEL ? "device" : "uci");
	rb->array_close(rb->u);
	rb->array_open(rb->u, "logical");
	rb->str(rb->u, NULL, csrc[id->cred_src[0] % 3u]);
	rb->str(rb->u, NULL, csrc[id->cred_src[1] % 3u]);
	rb->array_close(rb->u);
	rb->table_close(rb->u);
	rb->table_open(rb->u, "presented");
	rb->array_open(rb->u, "logical");
	for (u32 i = 0; i < 2; i++)
		hexn(rb, NULL, id->cred_src[i] == OMCID_CRED_CONFIG, (const u8 *)id->cred[i], i ? 12u : 24u);
	rb->array_close(rb->u);
	rb->table_close(rb->u);
}

void omcid_cfg_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st)
{
	const struct omcid_mib_xform *xf = &c->xf;
	const char *path = o->mib_path ? o->mib_path : "/etc/mib.ini";
	rb->u32(rb->u, "version", 1);
	rb->str(rb->u, "config", c->from_uci ? "uci" : "argv");
	/* the MIB */
	rb->table_open(rb->u, "mib");
	omcid_rb_kstr(rb, "template", base_of(path));
	omcid_rb_kstr(rb, "path", path);
	rb->str(rb->u, "source", omcid_src_name(c->from_uci ? c->tmpl_src : (o->mib_path ? OMCID_SRC_ARGV : OMCID_SRC_DEFAULT)));
	rb->array_open(rb->u, "transforms");
	if (c->from_uci) {
		static const char *const names[] = { "identity", "veip_prx126", "pon_slot", "me6_version", "ip_hosts" };
		bool on[5] = { c->id.vendor_src == OMCID_ID_CONFIG || c->id.equip_src == OMCID_ID_CONFIG || c->id.equip_pad ||
			       c->id.version_set || c->id.card_laid, xf->prx126, xf->slot >= 0,
			       (c->id.card_laid & (1u << gk_ucell_kind_of(6, 4))) != 0,
			       xf->ip_hosts != 0 };
		for (u32 i = 0; i < 5; i++)
			if (on[i])
				rb->str(rb->u, NULL, names[i]);
	}
	rb->array_close(rb->u);
	if (st->loaded < 0)
		rb->null(rb->u, "loaded");
	else
		rb->boolean(rb->u, "loaded", st->loaded != 0);
	if (st->loaded > 0)
		rb->u32(rb->u, "mes", st->mes);
	else
		rb->null(rb->u, "mes");
	omcid_rb_kstr(rb, "error", st->error);
	rb->u32(rb->u, "builds", xf->builds);
	rb->table_open(rb->u, "edits");
	edits(rb, "moved", xf, OMCID_XF_EDIT_MOVE);
	edits(rb, "values", xf, OMCID_XF_EDIT_VALUE);
	edits(rb, "identity", xf, OMCID_XF_EDIT_IDENT);
	edits(rb, "added", xf, OMCID_XF_EDIT_ADD);
	rb->boolean(rb->u, "truncated", xf->edit_trunc);
	rb->table_close(rb->u);
	rb->table_close(rb->u);
	/* the other keys: the effective value (after the parse) + where it came from */
	rb->table_open(rb->u, "omcc_version");
	/* value / source: THE OPTION's (gpon.onu.omcc_version as parsed, and where it came from) — never what the OLT reads */
	rb->u32(rb->u, "value", o->omcc);
	rb->str(rb->u, "source", omcid_src_name(c->omcc_src));
	if (c->omcc_bad) {
		char w[200];
		gk_refused_words("gpon.onu.omcc_version", w, sizeof w);
		rb->str(rb->u, "rejected", w);
	} else {
		rb->null(rb->u, "rejected");
	}
	rb->u32(rb->u, "presented", omcid_omcc_presented_of(c->id.omcc, c->prof.omcc_run));
	rb->str(rb->u, "presented_from", omcid_prof_from_word(omcid_prof_from(&c->prof, "omcc")));
	if (c->learn != OMCID_LEARN_NONE) {
		char why[160];
		rb->table_open(rb->u, "learned");
		omcid_rb_kstr(rb, "value", c->learn_v[0] ? c->learn_v : NULL);
		omcid_rb_kstr(rb, "for", c->learn_for[0] ? c->learn_for : NULL);
		omcid_rb_kstr(rb, "was", c->learn_was[0] ? c->learn_was : NULL);
		rb->str(rb->u, "state", omcid_learn_state_name(c->learn));
		snprintf(why, sizeof why, c->learn_was[0] ? "learned on this line: the OLT kept switching the module off at version %s"
			 : "learned on this line: the OLT kept switching the module off%s", c->learn_was[0] ? c->learn_was : "");
		rb->str(rb->u, "why", why);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "learned");
	}
	rb->table_close(rb->u);
	rb->table_open(rb->u, "iop_mask");
	rb->u32(rb->u, "value", o->iop_mask);
	rb->str(rb->u, "source", omcid_src_name(c->iop_src));
	rb->table_close(rb->u);
	rb->table_open(rb->u, "lct");
	if (o->lct_port != 0xFFu)
		rb->u32(rb->u, "port", o->lct_port);
	else
		rb->null(rb->u, "port");
	omcid_rb_kstr(rb, "device", c->lct_dev_set ? c->lct_dev : "");
	rb->str(rb->u, "source", omcid_src_name(c->lct_src));
	rb->table_close(rb->u);
	rb->table_open(rb->u, "log");
	if (o->dbg_level >= 0)
		omcid_rb_num(rb, "level", o->dbg_level);
	else
		rb->null(rb->u, "level");
	rb->str(rb->u, "level_source", omcid_src_name(c->dbg_src));
	if (c->dbg_bad) {
		char w[200];
		gk_refused_words("gpon.onu.omci_log_level", w, sizeof w);
		rb->str(rb->u, "level_rejected", w);
	} else {
		rb->null(rb->u, "level_rejected");
	}
	/* the target written: the requested one, or the default the daemon fell back to (target_source "default" then) */
	omcid_rb_kstr(rb, "target", st && st->log_in_use ? st->log_in_use : o->log_path ? o->log_path : "");
	rb->str(rb->u, "target_source", omcid_src_name(st && st->log_in_use ? OMCID_SRC_DEFAULT : c->log_src));
	rb->table_close(rb->u);
	rb->table_open(rb->u, "identity");
	unit_kstr(rb, "vendor_id", c->vendor_id);
	unit_kstr(rb, "ont_version", c->ont_version);
	unit_kstr(rb, "equipment_id", c->equipment_id);
	ident_render(rb, c);
	rb->table_close(rb->u);
	/* the reload interface (config_onu and rpcd test `interface.reload` before they call it — an older omcid's
	 * document has none), this start, the re-registrations, the last reload */
	rb->table_open(rb->u, "interface");
	rb->u32(rb->u, "reload", 1);
	rb->boolean(rb->u, "ubus", st->ubus);
	rb->table_close(rb->u);
	rb->table_open(rb->u, "start");
	rb->str(rb->u, "kind", st->start_kind ? st->start_kind : "boot");
	rb->boolean(rb->u, "line_cycled", st->start_cycled);
	omcid_rb_kstr(rb, "dying_gasp_result", st->start_dg);   /* the cycle's Dying_Gasp (null: no cycle) */
	rb->u64(rb->u, "mono_ms", st->start_mono_ms);
	rb->table_close(rb->u);
	rb->table_open(rb->u, "reregistrations");
	rb->u32(rb->u, "count", st->rr_count);
	rb->boolean(rb->u, "active", st->rr_active);
	if (!st->rr_have) {
		rb->null(rb->u, "last");
	} else {
		rb->table_open(rb->u, "last");
		rb->u32(rb->u, "mono_s", st->rr_mono_s);
		omcid_rb_kstr(rb, "by", st->rr_by);
		rb->array_open(rb->u, "reasons");
		for (u32 i = 0; i < st->rr_n && i < OMCID_DOC_RR_MAX; i++)
			rb->str(rb->u, NULL, st->rr_reasons[i]);
		rb->array_close(rb->u);
		if (st->rr_active)
			rb->null(rb->u, "ms");
		else
			rb->u32(rb->u, "ms", st->rr_ms);
		omcid_rb_kstr(rb, "result", st->rr_active ? "" : st->rr_result);
		omcid_rb_kstr(rb, "line", st->rr_active ? "" : st->rr_line);
		omcid_rb_kstr(rb, "credentials", st->rr_cred);
		omcid_rb_kstr(rb, "dying_gasp_result", st->rr_active ? "" : st->rr_dg);
		rb->table_close(rb->u);
	}
	rb->table_close(rb->u);
	if (!st->rl_have) {
		rb->null(rb->u, "last_reload");
	} else {
		rb->table_open(rb->u, "last_reload");
		rb->u32(rb->u, "mono_s", st->rl_mono_s);
		omcid_rb_kstr(rb, "by", st->rl_by);
		rb->array_open(rb->u, "live");
		for (u32 i = 0; i < st->rl_nlive && i < OMCID_DOC_RL_MAX; i++)
			rb->str(rb->u, NULL, st->rl_live[i]);
		rb->array_close(rb->u);
		rb->array_open(rb->u, "refused");
		for (u32 i = 0; i < st->rl_nref && i < OMCID_DOC_RL_MAX; i++) {
			rb->table_open(rb->u, NULL);
			omcid_rb_kstr(rb, "key", st->rl_ref_key[i]);
			omcid_rb_kstr(rb, "why", st->rl_ref_why[i]);
			rb->table_close(rb->u);
		}
		rb->array_close(rb->u);
		rb->boolean(rb->u, "reregistered", st->rl_rereg);
		rb->table_close(rb->u);
	}
	/* the MIB could not be built from the configuration — what runs instead */
	if (!st->fb_have) {
		rb->null(rb->u, "mib_fallback");
	} else {
		rb->table_open(rb->u, "mib_fallback");
		rb->str(rb->u, "when", st->fb_when ? st->fb_when : "start");
		rb->str(rb->u, "running", st->fb_running ? st->fb_running : "none");
		rb->u32(rb->u, "mono_s", st->fb_mono_s);
		omcid_rb_num(rb, "rc", st->fb_rc);
		if (st->fb_line)
			rb->u32(rb->u, "line", st->fb_line);
		else
			rb->null(rb->u, "line");
		omcid_rb_kstr(rb, "error", st->fb_error);
		omcid_rb_kstr(rb, "template", st->fb_template);
		rb->u32(rb->u, "omcc", st->fb_omcc);
		rb->table_close(rb->u);
	}
}

void omcid_doc_members(const struct omcid_rb_ops *rb, enum omcid_doc_kind k, const struct omcid_cfg *c,
		       const struct omcid_opts *o, const struct omcid_doc_state *st, const struct omcid_doc_env *e)
{
	if (k == OMCID_DOC_PERSONA) {
		omcid_profile_render_ex(rb, c, o, st->mib);   /* the member `persona`: it opens and closes itself */
		return;
	}
	if (k == OMCID_DOC_OWNER) {
		omcid_profile_owner_render(rb, c, o);         /* the member `owner`: it opens and closes itself */
		return;
	}
	omcid_cfg_render(rb, c, o, st);
	if (e->facts)
		e->facts(rb, e->facts_u);
}

void omcid_doc_render(strbuf *sb, enum omcid_doc_kind k, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st, const struct omcid_doc_env *e)
{
	struct omcid_rbjson j;
	const struct omcid_rb_ops *rb;
	omng_env_open(sb, "omcid", "omci-utils-ng omcid 1", e->pid);
	rb = omcid_rbjson_init(&j, sb, true);
	if (e->wrap)
		rb = e->wrap(rb, e->wrap_u);
	if (k == OMCID_DOC_DAEMON)
		rb->table_open(rb->u, "omcid");
	omcid_doc_members(rb, k, c, o, st, e);
	if (k == OMCID_DOC_DAEMON)
		rb->table_close(rb->u);
	omng_env_close(sb, e->uptime_s, e->updated_s);
}

u32 omcid_docs_publish(const struct omcid_doc_pub *pub, const struct omcid_cfg *c, const struct omcid_opts *o,
		       const struct omcid_doc_state *st, const struct omcid_doc_env *e)
{
	static const struct { enum omcid_doc_kind k; const char *path; } D[OMCID_DOC__N] = { { OMCID_DOC_DAEMON, OMNG_OMCID_DOC },
											      { OMCID_DOC_PERSONA, OMNG_PERSONA_DOC },
											      { OMCID_DOC_OWNER, OMNG_OWNER_DOC } };
	u32 written = 0;
	strbuf sb;
	for (u32 i = 0; i < ARRAY_LEN(D); i++) {
		sb_init(&sb, pub->buf, pub->cap[i] < pub->buf_n ? pub->cap[i] : pub->buf_n);
		omcid_doc_render(&sb, D[i].k, c, o, st, e);
		if (sb.overflow)
			pub->over(pub->u, D[i].path, sb.cap - 1u);
		else
			written += pub->put(pub->u, D[i].path, pub->buf, (u32)sb.len) == 0;
	}
	return written;
}
