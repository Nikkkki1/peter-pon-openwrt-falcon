/* SPDX-License-Identifier: GPL-2.0-only */
#include "pf.h"
#include "omng_prof_rows.h"
#include "profile_fields.h"
#include "omng_status.h"
#include "omng_ident.h"
#include "gpon_keys.h"
#include <stdio.h>
#include <string.h>

/* ------------------------------------------------------------------------------------------------------------ keys */
bool pf_is_text_key(const char *k, u32 n)
{
	return (n == 5 && !memcmp(k, "about", 5)) || (n == 4 && !memcmp(k, "note", 4)) || (n == 3 && !memcmp(k, "src", 3)) ||
	       (n > 4 && !memcmp(k + n - 4, "_src", 4));
}

static const char *const STRUCT_KEYS[] = { "name", "label", "evidence", "mib_text", "mib_rows_text", "rows_in_force", "model", "id",
					   NULL };
_Static_assert(PF_FILE_MAX == PF_DEVICE_MAX + 32u * 1024u, "an export holds its device and the rest (pf.h)");

bool pf_device_key_ok(const char *key, u32 n)
{
	for (u32 i = 0; STRUCT_KEYS[i]; i++)
		if (strlen(STRUCT_KEYS[i]) == n && !memcmp(STRUCT_KEYS[i], key, n)) return true;
	if (n == 3 && !memcmp(key, "mib", 3)) return false;           /* the template is carried as mib_text, never by its name */
	for (size_t r = 0; r < PROFILE_FIELDS_N; r++) {
		const struct profile_field *f = &PROFILE_FIELDS[r];
		if (!f->exported || !f->lib_device) continue;
		/* each blank-separated path; its first component ends at '.' or '[' */
		for (const char *p = f->lib_device; *p; ) {
			while (*p == ' ') p++;
			const char *e = p;
			while (*e && *e != ' ' && *e != '.' && *e != '[') e++;
			if ((u32)(e - p) == n && !memcmp(p, key, n)) return true;
			while (*e && *e != ' ') e++;
			p = e;
		}
	}
	return false;
}

bool pf_name_ok(const char *s)
{
	size_t n = strlen(s);
	if (n < 3 || n > PF_NAME_MAX || s[0] != 'x' || s[1] != '_') return false;
	for (size_t i = 2; i < n; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_')) return false;
	return true;
}

bool pf_operator_ok(const char *s)
{
	size_t n = strlen(s);
	if (!n || n > PF_TEXT_MAX || s[0] == ' ' || s[n - 1] == ' ') return false;
	for (size_t i = 0; i < n; i++) {
		char c = s[i];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr(" .,-&()'/+", c)))
			return false;
	}
	return true;
}

bool pf_country_ok(const char *s)
{
	return strlen(s) == 2 && s[0] >= 'A' && s[0] <= 'Z' && s[1] >= 'A' && s[1] <= 'Z';
}

/* ------------------------------------------------------------------------------------------------------------ helpers */
static bool fail(char *why, u32 cap, const char *text)
{
	snprintf(why, cap, "%s", text);
	return false;
}

static bool key_eq(struct jv k, const char *s)
{
	char b[64];
	return jv_str(k, b, sizeof b) && str_eq(b, s);
}

/* a JSON value's text as a plain string (a string unescaped, a number / literal as written); false for null, an object or an
 * array, or when it does not fit */
static bool val_text(struct jv v, char *out, u32 cap)
{
	if (!v.n || jv_is_null(v) || jv_is(v, '{') || jv_is(v, '[')) return false;
	if (jv_is(v, '"')) return jv_str(v, out, cap);
	if (v.n >= cap) return false;
	memcpy(out, v.p, v.n);
	out[v.n] = 0;
	return true;
}

static bool get_text(struct jv doc, const char *path, char *out, u32 cap)
{
	struct jv v;
	return jv_get(doc, path, &v) && val_text(v, out, cap);
}

static void put_str_or_null(strbuf *sb, const char *s)
{
	if (s) omng_json_str(sb, s);
	else sb_puts(sb, "null");
}

/* a value copied with every provenance text left out, at every depth (*dropped counts them) */
static void copy_value(strbuf *sb, struct jv v, u32 depth, u32 *dropped)
{
	struct jit it;
	struct jv k, x;
	if (depth > 32 || !(jv_is(v, '{') || jv_is(v, '['))) {
		jv_put(sb, v);
		return;
	}
	bool obj = jv_is(v, '{'), first = true;
	sb_putc(sb, obj ? '{' : '[');
	if (jit_start(v, &it))
		while (jit_next(&it, obj ? &k : NULL, &x)) {
			if (obj) {
				char key[96];
				if (jv_str(k, key, sizeof key) && pf_is_text_key(key, (u32)strlen(key))) {
					if (dropped) (*dropped)++;
					continue;
				}
			}
			if (!first) sb_putc(sb, ',');
			first = false;
			if (obj) {
				jv_put(sb, k);
				sb_putc(sb, ':');
			}
			copy_value(sb, x, depth + 1, dropped);
		}
	sb_putc(sb, obj ? '}' : ']');
}

/* ------------------------------------------------------------------------------------------------------------ the writer */
/* the profile's name from omcid's answer (forced into the x_ space; the base's name, else x_profile) into name. 0, or -1 */
static int x_name(char *name, u32 cap, struct jv dev, struct jv based_on, char *why, u32 wcap)
{
	char bname[PF_NAME_MAX] = "";
	struct jv v;
	if (jv_get(dev, "name", &v) && jv_str(v, name + 2, cap - 2) && name[2]) {
		if (name[2] == 'x' && name[3] == '_') memmove(name, name + 2, strlen(name + 2) + 1);
		else memcpy(name, "x_", 2);
	} else if (get_text(based_on, "name", bname, sizeof bname) && bname[0]) {
		snprintf(name, cap, "x_%s", bname);
	} else {
		snprintf(name, cap, "x_profile");
	}
	if (!pf_name_ok(name)) {
		snprintf(why, wcap, "omcid's answer names the profile \"%s\", which is not a local profile's name (x_ and up to 38 of a-z, "
			 "0-9 and _)", name);
		return -1;
	}
	return 0;
}

/* omcid's answer's ENTRY and MODEL through the allow-list (library format 4): the entry its name (forced x_…) and label first,
 * the exported fields in the answer's order, its model (the same name), its evidence last (forced provisional); the model its id
 * (the same name), then its exported fields in the answer's order. 0, or -1 */
static int write_device(strbuf *sb, struct jv dev, struct jv mod, struct jv based_on, char *why, u32 cap)
{
	char name[PF_NAME_MAX + 8] = "";
	struct jit it;
	struct jv k, x, v;
	bool has_text = false, has_mib = false;
	if (!jv_is(dev, '{') || !jv_is(mod, '{')) return fail(why, cap, "omcid's answer holds no device and model") ? 0 : -1;
	if (x_name(name, sizeof name, dev, based_on, why, cap)) return -1;
	has_text = jv_get(mod, "mib_text", &v) && jv_is(v, '"');
	has_mib = jv_get(mod, "mib", &v) && !jv_is_null(v);
	if (has_mib && !has_text) {
		snprintf(why, cap, "omcid's answer names the template the profile runs on but does not carry its text");
		return -1;
	}
	sb_puts(sb, "{\"name\":");
	omng_json_str(sb, name);
	if (jv_get(dev, "label", &v) && jv_is(v, '"')) {
		sb_puts(sb, ",\"label\":");
		jv_put(sb, v);
	}
	jit_start(dev, &it);
	while (jit_next(&it, &k, &x)) {
		char key[64];
		if (!jv_str(k, key, sizeof key)) continue;
		u32 kn = (u32)strlen(key);
		if (str_eq(key, "name") || str_eq(key, "label") || str_eq(key, "evidence") || str_eq(key, "model") ||
		    !pf_device_key_ok(key, kn)) continue;
		sb_putc(sb, ',');
		omng_json_key(sb, key);
		copy_value(sb, x, 0, NULL);
	}
	sb_puts(sb, ",\"model\":");
	omng_json_str(sb, name);
	sb_puts(sb, ",\"evidence\":\"provisional\"},\"model\":{\"id\":");
	omng_json_str(sb, name);
	jit_start(mod, &it);
	while (jit_next(&it, &k, &x)) {
		char key[64];
		if (!jv_str(k, key, sizeof key)) continue;
		u32 kn = (u32)strlen(key);
		if (str_eq(key, "id") || !pf_device_key_ok(key, kn)) continue;
		sb_putc(sb, ',');
		omng_json_key(sb, key);
		copy_value(sb, x, 0, NULL);
	}
	sb_putc(sb, '}');
	return 0;
}

/* the OLT's identity from omcid.json `omcid.olt` (vendor_id: 4 bytes as hex, version: 14): {vendor, version} | null */
static void olt_hex_text(const char *hex, char *out, u32 cap)
{
	u8 b[32];
	u32 n = 0;
	size_t l = strlen(hex);
	for (size_t i = 0; i + 1 < l && n < sizeof b; i += 2) {
		unsigned x;
		if (sscanf(hex + i, "%2x", &x) != 1) break;
		b[n++] = (u8)x;
	}
	while (n && (b[n - 1] == 0 || b[n - 1] == ' ')) n--;
	bool pr = n > 0;
	for (u32 i = 0; i < n; i++)
		if (b[i] < 0x20 || b[i] > 0x7e) pr = false;
	if (pr) {
		snprintf(out, cap, "%.*s", (int)n, (const char *)b);
	} else {
		snprintf(out, cap, "%s", hex);
	}
}

static void write_line(strbuf *sb, const struct pf_export_in *in)
{
	char vend[64] = "", ver[64] = "", hx[80];
	bool known = false;
	struct jv v;
	sb_puts(sb, "{\"operator\":");
	put_str_or_null(sb, in->op);
	sb_puts(sb, ",\"country\":");
	put_str_or_null(sb, in->country);
	if (jv_get(in->omcid, "omcid.olt.known", &v) && jv_bool(v, &known) && known) {
		if (get_text(in->omcid, "omcid.olt.vendor_id", hx, sizeof hx)) olt_hex_text(hx, vend, sizeof vend);
		if (get_text(in->omcid, "omcid.olt.version", hx, sizeof hx)) olt_hex_text(hx, ver, sizeof ver);
	}
	sb_puts(sb, ",\"olt\":");
	if (vend[0] || ver[0]) {
		sb_puts(sb, "{\"vendor\":");
		put_str_or_null(sb, vend[0] ? vend : NULL);
		sb_puts(sb, ",\"version\":");
		put_str_or_null(sb, ver[0] ? ver : NULL);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	sb_putc(sb, '}');
}

static void put_s64_or_null(strbuf *sb, bool have, s64 x)
{
	if (have) sb_printf(sb, "%lld", (long long)x);
	else sb_puts(sb, "null");
}

/* the verdict: is the line up and since when, how often the OLT started over, which services reach the router */
static void write_verdict(strbuf *sb, const struct pf_export_in *in)
{
	struct jv v, svcs, x;
	s64 st = -1, since = -1, up = -1, resets = -1, last = -1, created = -1;
	bool o5_known = false, o5 = false;
	if (jv_get(in->omcid, "omcid.session.ploam_state", &v) && jv_s64(v, &st)) {
		o5_known = true;
		o5 = st == 5;
	}
	if (jv_get(in->omcid, "omcid.session.since_mono_ms", &v)) (void)jv_s64(v, &since);
	if (jv_get(in->stats, "omci_stats.mib.uploads", &v)) (void)jv_s64(v, &up);
	if (jv_get(in->stats, "omci_stats.mib.resets", &v)) (void)jv_s64(v, &resets);
	if (jv_get(in->stats, "omci_stats.mib.last_reset_s", &v)) (void)jv_s64(v, &last);
	if (jv_get(in->stats, "omci_stats.page.created_s", &v)) (void)jv_s64(v, &created);
	sb_puts(sb, "{\"o5\":");
	sb_puts(sb, !o5_known ? "null" : o5 ? "true" : "false");
	sb_puts(sb, ",\"held_s\":");
	put_s64_or_null(sb, o5_known && (!o5 || (since >= 0 && in->now_ms >= (u64)since)),
			o5 ? (s64)((in->now_ms - (u64)since) / 1000u) : 0);
	sb_puts(sb, ",\"mib_uploads\":");
	put_s64_or_null(sb, up >= 0, up);
	/* the MIB resets of the last 24 h: the count is since the first omcid of this boot (the stats page's created_s); exact when
	 * that is within 24 h, 0 when the newest reset is older, else unknown (null) — never a guess */
	s64 now_s = (s64)(in->now_ms / 1000u), r24 = -1;
	if (resets == 0) r24 = 0;
	else if (resets > 0 && created >= 0 && now_s - created <= 86400) r24 = resets;
	else if (resets > 0 && (last == 0 || (last > 0 && now_s - last > 86400))) r24 = 0;
	sb_puts(sb, ",\"mib_resets_24h\":");
	put_s64_or_null(sb, r24 >= 0, r24);
	sb_puts(sb, ",\"services\":[");
	struct jit it;
	bool first = true;
	if (jv_get(in->svc, "services", &svcs) && jit_start(svcs, &it))
		while (jit_next(&it, NULL, &x)) {
			char kind[24] = "unknown", del[16] = "";
			(void)get_text(x, "purpose", kind, sizeof kind);
			(void)get_text(x, "delivered", del, sizeof del);
			sb_puts(sb, first ? "{\"kind\":" : ",{\"kind\":");
			first = false;
			omng_json_str(sb, kind);
			sb_puts(sb, ",\"delivered\":");
			sb_puts(sb, str_eq(del, "yes") ? "true" : str_eq(del, "no") ? "false" : "null");
			sb_putc(sb, '}');
		}
	sb_puts(sb, "]}");
}

int pf_export_write(const struct pf_export_in *in, strbuf *out, char *why, u32 cap)
{
	struct jv dev, mod, bo, ch, x, k, v;
	struct jit it;
	if (!jv_is(in->answer, '{') || !jv_get(in->answer, "device", &dev) || !jv_get(in->answer, "model", &mod))
		return fail(why, cap, "omcid's answer holds no profile") ? 0 : -1;
	if (!jv_get(in->answer, "based_on", &bo)) bo.n = 0;
	sb_puts(out, "{\"format\":4,\"kind\":\"export\",\"made_with\":");
	put_str_or_null(out, in->made_with);
	sb_puts(out, ",\"device\":");
	if (write_device(out, dev, mod, bo, why, cap)) return -1;
	/* based_on: the base's name, key and label */
	sb_puts(out, ",\"based_on\":{");
	static const char *const BO[] = { "name", "key", "label" };
	for (u32 i = 0; i < 3; i++) {
		char t[96];
		if (i) sb_putc(out, ',');
		omng_json_key(out, BO[i]);
		put_str_or_null(out, bo.n && get_text(bo, BO[i], t, sizeof t) ? t : NULL);
	}
	sb_puts(out, "},\"changes\":[");
	bool first = true;
	if (jv_get(in->answer, "changes", &ch) && jit_start(ch, &it))
		while (jit_next(&it, NULL, &x)) {
			struct jit i2;
			bool f2 = true;
			if (!jv_is(x, '{')) continue;
			sb_puts(out, first ? "{" : ",{");
			first = false;
			jit_start(x, &i2);
			while (jit_next(&i2, &k, &v)) {
				if (!(key_eq(k, "field") || key_eq(k, "from") || key_eq(k, "to") || key_eq(k, "row"))) continue;
				if (!(jv_is(v, '"') || jv_is_null(v) || jv_is(v, '0'))) continue;
				if (!f2) sb_putc(out, ',');
				f2 = false;
				jv_put(out, k);
				sb_putc(out, ':');
				jv_put(out, v);
			}
			sb_putc(out, '}');
		}
	sb_puts(out, "],\"line\":");
	write_line(out, in);
	sb_puts(out, ",\"verdict\":");
	write_verdict(out, in);
	sb_puts(out, "}\n");
	if (!sb_ok(out)) return fail(why, cap, "the export does not fit the largest file a profile may be") ? 0 : -1;
	return 0;
}

/* ------------------------------------------------------------------------------------------------------------ the import */
static const char *const TOP_KEYS[] = { "format", "kind", "made_with", "device", "model", "based_on", "changes", "line", "verdict",
					NULL };

int pf_import_read(const char *text, u32 n, struct pf_imp *imp, strbuf *dev, char *why, u32 cap)
{
	struct jv doc, v, k, x;
	struct jit it;
	s64 fmt = 0;
	char kind[16] = "";
	memset(imp, 0, sizeof *imp);
	if (n > PF_FILE_MAX) {
		snprintf(why, cap, "the file is larger than a profile may be (%u KiB)", PF_FILE_MAX / 1024u);
		return -1;
	}
	if (!jv_strict(text, n, 32, true, &doc) || !jv_is(doc, '{'))
		return fail(why, cap, "the file is not a profile export (it is not one JSON object)") ? 0 : -1;
	if (jv_get(doc, "format", &v) && jv_s64(v, &fmt) && fmt >= 1 && fmt < PROFILE_FORMAT)
		return fail(why, cap, "the export was " PROFILE_FORMAT_EARLIER) ? 0 : -1;
	jit_start(doc, &it);
	while (jit_next(&it, &k, &x)) {
		bool known = false;
		for (u32 i = 0; TOP_KEYS[i] && !known; i++) known = key_eq(k, TOP_KEYS[i]);
		if (!known) {
			char key[64] = "?";
			(void)jv_str(k, key, sizeof key);
			snprintf(why, cap, "the export has a member this firmware does not know: %s", key);
			return -1;
		}
	}
	if (!jv_get(doc, "format", &v) || !jv_s64(v, &fmt) || fmt != PROFILE_FORMAT || !get_text(doc, "kind", kind, sizeof kind) ||
	    !str_eq(kind, "export"))
		return fail(why, cap, "the file is not a profile export of this format (format 4, kind export)") ? 0 : -1;
	if (!jv_get(doc, "device", &imp->device) || !jv_is(imp->device, '{') || !jv_get(doc, "model", &imp->model) ||
	    !jv_is(imp->model, '{'))
		return fail(why, cap, "the export holds no device and model") ? 0 : -1;
	(void)jv_get(doc, "based_on", &imp->based_on);
	char name[PF_NAME_MAX + 8] = "";
	if (!get_text(imp->device, "name", name + 2, sizeof name - 2) || !name[2])
		return fail(why, cap, "the export's device has no name") ? 0 : -1;
	if (name[2] == 'x' && name[3] == '_') memmove(name, name + 2, strlen(name + 2) + 1);
	else memcpy(name, "x_", 2);
	if (!pf_name_ok(name)) {
		snprintf(why, cap, "the profile's name \"%s\" is not one a local profile may have (x_ and up to 38 of a-z, 0-9 and _)", name);
		return -1;
	}
	snprintf(imp->name, sizeof imp->name, "%s", name);
	for (u32 part = 0; part < 2u; part++) {
		jit_start(part ? imp->model : imp->device, &it);
		while (jit_next(&it, &k, &x)) {
			char key[64] = "?";
			(void)jv_str(k, key, sizeof key);
			u32 kn = (u32)strlen(key);
			if (pf_is_text_key(key, kn)) {
				imp->dropped_texts++;
				continue;
			}
			if (str_eq(key, "mib")) {
				snprintf(why, cap, "the profile names a template by its file name: an export carries the template itself "
					 "(mib_text)");
				return -1;
			}
			if (!pf_device_key_ok(key, kn)) {
				snprintf(why, cap, "the profile has a field this firmware does not know: %s", key);
				return -1;
			}
		}
	}
	imp->own_template = jv_get(imp->model, "mib_text", &v) && !jv_is_null(v);
	/* library format 4: the entry (its model named by the profile's name) and the model (its id that name) */
	sb_puts(dev, "{\"format\":4,\"device\":{\"name\":");
	omng_json_str(dev, imp->name);
	jit_start(imp->device, &it);
	while (jit_next(&it, &k, &x)) {
		char key[64] = "";
		(void)jv_str(k, key, sizeof key);
		if (pf_is_text_key(key, (u32)strlen(key)) || str_eq(key, "name") || str_eq(key, "evidence") || str_eq(key, "model"))
			continue;
		sb_putc(dev, ',');
		omng_json_key(dev, key);
		copy_value(dev, x, 0, &imp->dropped_texts);
	}
	sb_puts(dev, ",\"model\":");
	omng_json_str(dev, imp->name);
	sb_puts(dev, ",\"evidence\":\"provisional\"},\"model\":{\"id\":");
	omng_json_str(dev, imp->name);
	jit_start(imp->model, &it);
	while (jit_next(&it, &k, &x)) {
		char key[64] = "";
		(void)jv_str(k, key, sizeof key);
		if (pf_is_text_key(key, (u32)strlen(key)) || str_eq(key, "id"))
			continue;
		sb_putc(dev, ',');
		omng_json_key(dev, key);
		copy_value(dev, x, 0, &imp->dropped_texts);
	}
	sb_putc(dev, '}');
	{
		char bname[PF_NAME_MAX] = "";
		if (imp->based_on.n && get_text(imp->based_on, "name", bname, sizeof bname) && bname[0]) {
			sb_puts(dev, ",\"based_on\":{\"name\":");
			omng_json_str(dev, bname);
			sb_putc(dev, '}');
		}
	}
	sb_puts(dev, "}\n");
	if (!sb_ok(dev) || dev->len > PF_DEVICE_MAX) {
		snprintf(why, cap, "the profile's device is larger than a local profile may be (%u KiB)", PF_DEVICE_MAX / 1024u);
		return -1;
	}
	return 0;
}

/* ------------------------------------------------------------------------------------------------------------ the plan */
/* a member's text of a JSON object x into out ("" = absent or no text) */
static void member_text(struct jv x, const char *key, char *out, u32 cap)
{
	if (!get_text(x, key, out, cap))
		out[0] = 0;
}

int pf_plan(const struct pf_imp *imp, struct jv ans, strbuf *out, char *why, u32 cap)
{
	struct jv cells, chs, x, v;
	struct jit it;
	bool first = true, b;
	char label[160] = "", base[96] = "";
	if (!jv_get(ans, "persona.cells", &cells) || !jv_is(cells, '[') || !jv_get(ans, "owner.changes", &chs) || !jv_is(chs, '['))
		return fail(why, cap, "omcid's loader gave no answer for this module under the model (persona, owner)") ? 0 : -1;
	(void)get_text(imp->device, "label", label, sizeof label);
	if (imp->based_on.n && jv_is(imp->based_on, '{'))
		(void)get_text(imp->based_on, "name", base, sizeof base);
	sb_puts(out, "{\"ok\":true,\"name\":");
	omng_json_str(out, imp->name);
	sb_puts(out, ",\"label\":");
	put_str_or_null(out, label[0] ? label : NULL);
	sb_puts(out, ",\"base\":");
	put_str_or_null(out, base[0] ? base : NULL);
	sb_puts(out, ",\"grade\":\"provisional\",\"checks\":[");
	/* checks[]: THE validator's verdict on each owner's setting the resolve read (owner.json's rows) */
	if (jit_start(chs, &it))
		while (jit_next(&it, NULL, &x)) {
			char uci[96], state[16], wy[400], val[300];
			struct jv n;
			member_text(x, "uci", uci, sizeof uci);
			member_text(x, "state", state, sizeof state);
			member_text(x, "why", wy, sizeof wy);
			member_text(x, "value", val, sizeof val);
			sb_puts(out, first ? "{\"uci\":" : ",{\"uci\":");
			first = false;
			omng_json_str(out, uci);
			sb_puts(out, ",\"item\":");
			/* (a list's item: its text where THE validator took it; an option's row is no item) */
			put_str_or_null(out, jv_get(x, "n", &n) && !jv_is_null(n) && val[0] ? val : NULL);
			sb_printf(out, ",\"ok\":%s,\"why\":", str_eq(state, "refused") ? "false" : "true");
			put_str_or_null(out, wy[0] ? wy : NULL);
			sb_putc(out, '}');
		}
	sb_puts(out, "],\"overrides\":[");
	/* overrides[]: the rows whose owner's value replaces what the layers under him give — THE loop's `same`, false */
	first = true;
	if (jit_start(cells, &it))
		while (jit_next(&it, NULL, &x)) {
			struct jv id, ow, md;
			if (!jv_get(x, "same", &v) || !jv_bool(v, &b) || b)
				continue;
			if (!jv_get(x, "id", &id) || !jv_get(x, "owner", &ow) || !jv_get(x, "model", &md))
				continue;
			sb_puts(out, first ? "{\"id\":" : ",{\"id\":");
			first = false;
			jv_put(out, id);
			sb_puts(out, ",\"owner\":");
			jv_put(out, ow);
			sb_puts(out, ",\"model\":");
			jv_put(out, md);
			sb_putc(out, '}');
		}
	sb_puts(out, "]}\n");
	if (!sb_ok(out))
		return fail(why, cap, "the plan does not fit") ? 0 : -1;
	return 0;
}
