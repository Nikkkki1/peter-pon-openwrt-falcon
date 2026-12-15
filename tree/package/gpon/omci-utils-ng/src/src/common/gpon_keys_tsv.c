/* SPDX-License-Identifier: GPL-2.0-only */
#include "gpon_keys.h"
#include "profile_fields.h"
#include "base/base.h"
#include "str/str.h"
#include <stdio.h>
#include <string.h>

/* one escaped text field, a tab first; false when it does not fit (a table cut short is never printed) */
static bool text(strbuf *sb, const char *t)
{
	static char tx[16384];
	if (!gk_tsv_text(t, tx, sizeof tx))
		return false;
	sb_printf(sb, "\t%s", tx);
	return true;
}

static bool profile_rows(strbuf *sb)
{
	static char sp[GK_PERSONA_LIST_MAX + 64];
	bool ok = true;
	for (size_t i = 0; i < PROFILE_GROUPS_N; i++) {
		sb_printf(sb, "group\t%s", PROFILE_GROUPS[i].id);
		ok = ok && text(sb, PROFILE_GROUPS[i].title) && text(sb, PROFILE_GROUPS[i].lead);
		sb_puts(sb, "\n");
	}
	for (u32 pass = 0; pass < 2; pass++)
		for (size_t i = 0; i < PROFILE_FIELDS_N; i++) {
			const struct profile_field *f = &PROFILE_FIELDS[i];
			bool shape = !strncmp(f->id, "shape.", 6);
			if (!profile_field_tabled(f) || (pass == 0) == shape)
				continue;
			sp[0] = 0;
			if (f->form)
				snprintf(sp, sizeof sp, "%s", f->form);
			else
				gk_form_spec(gk_row(f->uci), sp, sizeof sp);
			sb_printf(sb, "cell\t%s\t%s\t%s", f->id, shape ? "shape" : "attribute", f->cell ? f->cell : "-");
			ok = ok && text(sb, f->name);
			/* the store's home — a unit row's option, a profile row's item of the custom profile's
			 * `list cell` (cell:COORD): a profile row has no option (PROFILE_FIELDS) */
			bool unit = f->common || shape || !f->exported;   /* (a row never in a profile: this unit's value) */
			sb_printf(sb, "\t%s\t%s\t%u\t%s\t", f->group ? f->group : "-", sp[0] ? sp : "-", f->common ? 1u : 0u,
				  unit ? "unit" : "profile");
			if (f->uci)
				sb_puts(sb, f->uci);
			else
				sb_printf(sb, "cell:%s", f->cell);
			ok = ok && text(sb, f->help);
			sb_puts(sb, "\n");
		}
	/* the policy rows, each with its words */
	for (u32 i = 0; i < PP__N; i++) {
		const struct profile_policy *r = &PROFILE_POLICY[i];
		if (r->words)
			snprintf(sp, sizeof sp, "enum:%s", r->words);
		else
			snprintf(sp, sizeof sp, "%s", r->form ? r->form : "-");
		/* the row's home is its item of the custom profile's `list policy` (policy:NAME) — every row's,
		 * iop_mask's too (its bits are the bit rows keyed by its id, GK_IOP_BITS: a reader attaches them by it) */
		sb_printf(sb, "cell\t%s\tpolicy\t-", r->name);
		ok = ok && text(sb, r->title);
		sb_printf(sb, "\t%s\t%s\t0\tprofile\tpolicy:%s", r->group, sp, r->name);
		ok = ok && text(sb, r->help);
		sb_puts(sb, "\n");
	}
	for (u32 i = 0; i < PP__N; i++) {
		char w[32], l[200];
		for (u32 k = 0; profile_list_item(PROFILE_POLICY[i].words, k, w, sizeof w); k++) {
			sb_printf(sb, "word\t%s\t%s", PROFILE_POLICY[i].name, w);
			ok = ok && profile_list_item(PROFILE_POLICY[i].labels, k, l, sizeof l) && text(sb, l);
			sb_puts(sb, "\n");
		}
	}
	/* the fact kinds a switch may name (PROFILE_FACTS' `sw` rows), in the vocabulary's order — a model's plain field is no row */
	for (size_t i = 0; i < PROFILE_FACTS_N; i++) {
		if (!PROFILE_FACTS[i].sw)
			continue;
		sb_printf(sb, "fact\t%s", PROFILE_FACTS[i].kind);
		ok = ok && text(sb, PROFILE_FACTS[i].name) && text(sb, PROFILE_FACTS[i].help);
		sb_puts(sb, "\n");
	}
	return ok;
}

bool gk_keys_tsv(char *out, size_t cap, size_t *len)
{
	static char fm[2 * GK_PERSONA_LIST_MAX + 256], sp[GK_PERSONA_LIST_MAX + 64];
	strbuf sb;
	bool ok = gk_texts_compiled[0] != 0;
	if (len)
		*len = 0;
	if (cap < 2)
		return false;
	sb_init(&sb, out, (u32)cap);
	sb_puts(&sb, "omng-keys 5\n");
	for (u32 i = 0; i < GPON_KEYS_N; i++) {
		const struct gpon_key *k = &GPON_KEYS[i];
		char fl[64];
		gk_flags_text(k->flags, fl, sizeof fl);
		gk_format_text(k, fm, sizeof fm);
		gk_form_spec(k, sp, sizeof sp);
		sb_printf(&sb, "%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s", k->key, k->trigger, k->effect, k->owner, k->reader,
			  fl[0] ? fl : "-", sp[0] ? sp : "-", fm[0] ? fm : "-", k->meaning ? k->meaning : "-", gk_side_name(k->side));
		ok = ok && text(&sb, k->detail) && text(&sb, k->when) && text(&sb, k->verify) && text(&sb, k->risk);
		sb_printf(&sb, "\t%s\t%s\t%s", gk_kind_name(k->kind), k->def ? k->def : "-", gk_judge_name(k->judge));
		ok = ok && text(&sb, k->also) && text(&sb, k->label);
		sb_printf(&sb, "\t%u\t%s", k->rescue ? 1u : 0u, k->stage ? k->stage : "-");
		ok = ok && text(&sb, k->helps) && text(&sb, k->tech);
		sb_printf(&sb, "\t%u\t%s\n", k->untested ? 1u : 0u, k->suggest ? k->suggest : "-");
	}
	for (const struct gpon_key_bit *b = GK_IOP_BITS; b->bit; b++) {
		sb_printf(&sb, "bit\t%s\t0x%02x\t%s\t%u\t%s", PROFILE_POLICY[PP_IOP_MASK].name, b->bit, b->word, b->known ? 1u : 0u,
			  b->src);
		ok = ok && text(&sb, b->label) && text(&sb, b->detail) && text(&sb, b->when) && text(&sb, b->verify) &&
		     text(&sb, b->risk);
		sb_printf(&sb, "\t%s", b->stage ? b->stage : "-");
		ok = ok && text(&sb, b->helps) && text(&sb, b->tech);
		sb_printf(&sb, "\t%u\t%s\n", b->untested ? 1u : 0u, b->suggest ? b->suggest : "-");
	}
	ok = ok && profile_rows(&sb);
	if (!ok || !sb_ok(&sb)) {
		out[0] = 0;
		return false;
	}
	if (len)
		*len = sb.len;
	return true;
}
