/* SPDX-License-Identifier: GPL-2.0-only */
#include "gpon_keys_facts.h"
#include "omng_status.h"
#include "base/base.h"
#include "str/str.h"
#include <string.h>

const char GK_NOTE_NONE[]    = "no program reads this option (it is not in the module's option registry): changing it changes nothing";
const char GK_NOTE_UNKNOWN[] = "not in the module's option registry: what a change of it does is not known here";
bool gk_registry_covers(const char *key)
{
	return str_startswith(key, "gpon.") || str_startswith(key, "sfp_eeprom.default.");
}

/* a text of the option table (gpon_keys.h: an option's or a bit's) as JSON (null when none): its parts (GK_PART) one per line, as
 * LuCI shows it */
static void put_guide_text(strbuf *sb, const char *t)
{
	static char b[16384];
	if (!t) {
		sb_puts(sb, "null");
		return;
	}
	strlcpy(b, t, sizeof b);
	for (char *c = b; *c; c++)
		if (*c == '\f') *c = '\n';
	omng_json_str(sb, b);
}

void gk_key_facts_json(strbuf *sb, const struct gpon_key *k, const char *key)
{
	(void)gk_texts_compiled;                 /* (the link guard: this answer prints the table's texts — gpon_keys.h) */
	sb_puts(sb, "{\"effect\":");
	if (k) omng_json_str(sb, k->effect); else omng_json_str(sb, gk_registry_covers(key) ? "none" : "unknown");
	sb_puts(sb, ",\"owner\":");
	if (k) omng_json_str(sb, k->owner); else sb_puts(sb, "null");
	sb_puts(sb, ",\"trigger\":");
	if (k) omng_json_str(sb, k->trigger); else sb_puts(sb, "null");
	sb_printf(sb, ",\"secret\":%s,\"owner_only\":%s,\"judge\":", k && (k->flags & GK_SECRET) ? "true" : "false",
		  k && (k->flags & GK_OWNER) ? "true" : "false");
	if (k) omng_json_str(sb, gk_judge_name(k->judge)); else sb_puts(sb, "null");
	sb_puts(sb, ",\"note\":");
	if (k) sb_puts(sb, "null"); else omng_json_str(sb, gk_registry_covers(key) ? GK_NOTE_NONE : GK_NOTE_UNKNOWN);
	/* what the option means and which values it takes — the row's form and its ONE formatter,
	 * gk_format_text; the validator that refuses a value is the same row (try's dry run asks it) */
	char fmt[256], dv[64];
	sb_puts(sb, ",\"format\":");
	if (k) { gk_format_text(k, fmt, sizeof fmt); omng_json_str(sb, fmt); } else sb_puts(sb, "null");
	sb_puts(sb, ",\"meaning\":");
	if (k && k->meaning) omng_json_str(sb, k->meaning); else sb_puts(sb, "null");
	sb_puts(sb, ",\"default\":");
	if (gk_def_value(k, dv, sizeof dv)) omng_json_str(sb, dv); else sb_puts(sb, "null");
	sb_puts(sb, ",\"unchanged\":");
	if (k && k->def) {
		sb_putc(sb, '[');
		for (const char *p = k->def;;) {
			size_t n = strcspn(p, "|");
			char it[64];
			if (p != k->def) sb_putc(sb, ',');
			if (!n) sb_puts(sb, "null");
			else { snprintf(it, sizeof it, "%.*s", (int)n, p); omng_json_str(sb, it); }
			if (!p[n]) break;
			p += n + 1;
		}
		sb_putc(sb, ']');
	} else if (k)
		sb_puts(sb, "[null]");
	else
		sb_puts(sb, "null");
	sb_puts(sb, ",\"also\":[");
	if (k && k->also) omng_json_str(sb, k->also);
	sb_puts(sb, "],\"side\":");
	if (k) omng_json_str(sb, gk_side_name(k->side)); else sb_puts(sb, "null");
	sb_puts(sb, ",\"detail\":");
	put_guide_text(sb, k ? k->detail : NULL);
	sb_puts(sb, ",\"when\":");
	put_guide_text(sb, k ? k->when : NULL);
	sb_puts(sb, ",\"verify\":");
	put_guide_text(sb, k ? k->verify : NULL);
	sb_puts(sb, ",\"risk\":");
	put_guide_text(sb, k ? k->risk : NULL);
	const struct gpon_key_bit *b0 = k && !strcmp(k->key, "gpon.@profile.policy") ? GK_IOP_BITS : NULL;
	sb_puts(sb, ",\"bits\":[");
	for (const struct gpon_key_bit *b = b0; b && b->bit; b++) {
		if (b != b0) sb_putc(sb, ',');
		sb_printf(sb, "{\"bit\":%u,\"word\":", b->bit);
		omng_json_str(sb, b->word);
		sb_printf(sb, ",\"known\":%s,\"label\":", b->known ? "true" : "false");
		put_guide_text(sb, b->label);
		sb_puts(sb, ",\"does\":");
		put_guide_text(sb, b->detail);
		sb_puts(sb, ",\"when\":");
		put_guide_text(sb, b->when);
		sb_puts(sb, ",\"verify\":");
		put_guide_text(sb, b->verify);
		sb_puts(sb, ",\"risk\":");
		put_guide_text(sb, b->risk);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "]}");
}
