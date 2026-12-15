/* SPDX-License-Identifier: GPL-2.0-only */
/* gh_pure.c — the GitHub issue backend's PURE half: the texts the module posts and the checks of what
 * GitHub answers. No syscalls: host-testable. gh_issue.h says what each function does. */
#include "gh_issue.h"
#include "../common/omng_status.h"
#include <string.h>

/* ------------------------------------------------------------------------------------------- encoders */
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

u32 gh_b64_len(u32 n)
{
	return (n + 2u) / 3u * 4u;
}

void gh_b64(strbuf *sb, const u8 *p, u32 n)
{
	char q[4];
	u32 i = 0;
	for (; i + 3u <= n; i += 3) {
		u32 v = ((u32)p[i] << 16) | ((u32)p[i + 1] << 8) | p[i + 2];
		q[0] = B64[v >> 18]; q[1] = B64[(v >> 12) & 63u]; q[2] = B64[(v >> 6) & 63u]; q[3] = B64[v & 63u];
		sb_putn(sb, q, 4);
	}
	if (i < n) {
		u32 v = (u32)p[i] << 16;
		if (i + 1 < n) v |= (u32)p[i + 1] << 8;
		q[0] = B64[v >> 18]; q[1] = B64[(v >> 12) & 63u];
		q[2] = (i + 1 < n) ? B64[(v >> 6) & 63u] : '=';
		q[3] = '=';
		sb_putn(sb, q, 4);
	}
}

void gh_urlenc(strbuf *sb, const char *s, u32 n)
{
	for (u32 i = 0; i < n && s[i]; i++) {
		u8 c = (u8)s[i];
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
			sb_putc(sb, (char)c);
		else sb_printf(sb, "%%%02X", c);
	}
}

static u32 utf8_cut(const char *s, u32 n, u32 max)
{
	if (n <= max) return n;
	u32 cut = max;
	while (cut > 0 && ((u8)s[cut] & 0xC0u) == 0x80u) cut--;
	return cut;
}

void gh_line(strbuf *sb, const char *s, u32 max)
{
	u32 n = (u32)strlen(s), cut = utf8_cut(s, n, max);
	for (u32 i = 0; i < cut; i++) sb_putc(sb, ((u8)s[i] < 0x20 || (u8)s[i] == 0x7f) ? ' ' : s[i]);
	if (cut < n) sb_puts(sb, "...");
}

void gh_text(strbuf *sb, const char *s, u32 max)
{
	u32 n = (u32)strlen(s), cut = utf8_cut(s, n, max);
	for (u32 i = 0; i < cut; i++) {
		u8 c = (u8)s[i];
		if (c == '\r') { sb_putc(sb, '\n'); if (i + 1 < cut && s[i + 1] == '\n') i++; continue; }
		if (c == '\n' || c == '\t' || (c >= 0x20 && c != 0x7f)) sb_putc(sb, (char)c);
	}
	if (cut < n) sb_puts(sb, "...");
}

/* ------------------------------------------------------------------------------------------- validators */
static bool all_in(const char *s, const char *extra, u32 lo, u32 hi)
{
	u32 n = 0;
	for (; s[n]; n++) {
		char c = s[n];
		if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (extra && strchr(extra, c))))
			return false;
	}
	return n >= lo && n <= hi;
}

bool gh_token_ok(const char *t)
{
	return all_in(t, "_", 20, 255);
}

bool gh_user_code_ok(const char *c)
{
	for (const char *p = c; *p; p++)
		if (!((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-')) return false;
	size_t n = strlen(c);
	return n >= 4 && n <= 16;
}

bool gh_verify_uri_ok(const char *u)
{
	size_t l = strlen(GH_VERIFY_PREFIX);
	if (strncmp(u, GH_VERIFY_PREFIX, l) || strlen(u) > 120) return false;
	return u[l] && all_in(u + l, "/_.-", 1, 100) && !strstr(u + l, "..");
}

bool gh_repo_ok(const char *r)
{
	const char *sl = strchr(r, '/');
	if (!sl || sl == r || !sl[1] || strchr(sl + 1, '/') || strlen(r) > 120) return false;
	for (const char *p = r; *p; p++)
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("_.-/", *p)))
			return false;
	return strcmp(sl + 1, ".") && strcmp(sl + 1, "..") && sl[-1] != '.';
}

bool gh_repo_from_url(const char *url, char *out, u32 cap)
{
	const char *pre = "https://github.com/";
	size_t l = strlen(pre);
	if (strncmp(url, pre, l)) return false;
	char r[128];
	strlcpy(r, url + l, sizeof r);
	size_t n = strlen(r);
	while (n && r[n - 1] == '/') r[--n] = 0;
	if (n > 4 && !strcmp(r + n - 4, ".git")) r[n -= 4] = 0;
	if (!gh_repo_ok(r) || n + 1 > cap) return false;
	strlcpy(out, r, cap);
	return true;
}

static bool scope_has(const char *g, const char *want)
{
	size_t w = strlen(want);
	for (const char *p = g; *p;) {
		while (*p == ',' || *p == ' ') p++;
		const char *e = p;
		while (*e && *e != ',' && *e != ' ') e++;
		if ((size_t)(e - p) == w && !strncmp(p, want, w)) return true;
		p = e;
	}
	return false;
}

bool gh_scopes_ok(const char *granted)
{
	return scope_has(granted, "gist") && scope_has(granted, "public_repo");
}

/* ------------------------------------------------------------------------------------------- the input */
static bool get_text(struct jv d, const char *path, char *out, u32 cap, const char **bad, const char *why)
{
	struct jv v;
	out[0] = 0;
	if (!jv_get(d, path, &v) || jv_is_null(v)) return true;
	if (!jv_str(v, out, cap)) { *bad = why; return false; }
	return true;
}

static bool get_flag(struct jv d, const char *path, bool *out, bool *set)
{
	struct jv v;
	if (set) *set = false;
	if (!jv_get(d, path, &v) || jv_is_null(v)) return true;
	if (!jv_bool(v, out)) return false;
	if (set) *set = true;
	return true;
}

static bool blank(const char *s)
{
	for (; *s; s++) if (*s != ' ' && *s != '\t' && *s != '\n' && *s != '\r') return false;
	return true;
}

bool gh_model_kind(const struct gh_input *in)
{
	return !strcmp(in->kind, "model_works") || !strcmp(in->kind, "model_data");
}

bool gh_device_ok(const char *d)
{
	return d[0] && d[0] != '.' && all_in(d, "_.-", 1, 48);
}

/* the model reports' own members */
static const char *model_parse(struct jv d, struct gh_input *in)
{
	const char *bad = NULL;
	struct jv v;
	if (!get_text(d, "device", in->device, sizeof in->device, &bad, "device is too long")) return bad;
	if (!get_text(d, "original_is_model", in->original, sizeof in->original, &bad, "original_is_model is too long")) return bad;
	if (!strcmp(in->kind, "model_works")) {
		if (jv_get(d, "model_report", &v) && !jv_is_null(v)) {
			if (!jv_is(v, '{')) return "model_report must be the model report's JSON object";
			if (v.n >= sizeof in->model_report) return "model_report is longer than 48 KiB";
			memcpy(in->model_report, v.p, v.n);
			in->model_report[v.n] = 0;
			in->model_report_n = v.n;
			struct jv r = { in->model_report, v.n };
			/* the document names its model and holds the owner's answer: the input's own members win */
			if (!in->device[0] && !jv_get_str(r, "model.device", in->device, sizeof in->device) &&
			    !jv_get_str(r, "model.name", in->device, sizeof in->device) && !jv_get_str(r, "model", in->device, sizeof in->device))
				jv_get_str(r, "device", in->device, sizeof in->device);
			if (!in->original[0]) jv_get_str(r, "original_is_model", in->original, sizeof in->original);
		}
		if (in->original[0] && strcmp(in->original, "yes") && strcmp(in->original, "no") && strcmp(in->original, "unknown"))
			return "original_is_model must be yes, no or unknown";
	} else {
		if (!get_text(d, "session", in->session, sizeof in->session, &bad, "session is not a short path") ||
		    !get_text(d, "sealed", in->sealed, sizeof in->sealed, &bad, "sealed is not a short path"))
			return bad;
		if (!in->session[0] && !in->sealed[0]) return "model_data needs session (a foreign session the module scrubbed), sealed (a "
						     "sealed block), or both";
		if (!in->device[0]) return "model_data needs device (the model the data is for)";
	}
	if (in->device[0] && !gh_device_ok(in->device)) return "device is not a device name";
	return NULL;
}

const char *gh_input_parse(const char *doc, u32 n, struct gh_input *in)
{
	struct jv d;
	const char *bad = NULL;
	memset(in, 0, sizeof *in);
	if (!jv_strict(doc, n, 16, true, &d) || !jv_is(d, '{')) return "the input is not one JSON object";
	if (!get_text(d, "kind", in->kind, sizeof in->kind, &bad, "kind is not a short text")) return bad;
	if (!strcmp(in->kind, "feature")) strlcpy(in->kind, "suggestion", sizeof in->kind);
	if (strcmp(in->kind, "bug") && strcmp(in->kind, "suggestion") && !gh_model_kind(in))
		return "kind must be bug, suggestion, model_works or model_data";
	if (!get_text(d, "comment", in->comment, sizeof in->comment, &bad, "the comment is longer than 8000 bytes")) return bad;
	if (gh_model_kind(in)) {
		/* a model report: the comment is optional, the report is not the logger's (no archive) */
		if ((bad = model_parse(d, in))) return bad;
		if (!get_flag(d, "consent", &in->consent, NULL)) return "consent must be true or false";
		return NULL;
	}
	if (blank(in->comment)) return "the comment is empty: say what goes wrong, or what you would like";
	if (!get_text(d, "details.country", in->country, sizeof in->country, &bad, "details.country is too long") ||
	    !get_text(d, "details.isp", in->isp, sizeof in->isp, &bad, "details.isp is too long") ||
	    !get_text(d, "details.ont", in->ont, sizeof in->ont, &bad, "details.ont is too long") ||
	    !get_text(d, "details.olt_maker", in->olt_maker, sizeof in->olt_maker, &bad, "details.olt_maker is too long"))
		return bad;
	if (!get_flag(d, "consent", &in->consent, NULL)) return "consent must be true or false";
	if (!get_flag(d, "report", &in->report, &in->report_set)) return "report must be true or false";
	if (!get_flag(d, "no_pack", &in->no_pack, NULL)) return "no_pack must be true or false";
	if (!in->report_set) in->report = !strcmp(in->kind, "bug");
	if (!get_text(d, "extra.name", in->extra_name, sizeof in->extra_name, &bad, "extra.name is too long") ||
	    !get_text(d, "extra.text", in->extra, sizeof in->extra, &bad, "extra.text is longer than 48 KiB"))
		return bad;
	if (in->extra_name[0]) {
		static const char *const reserved[] = { GH_F_README, GH_F_DETAILS, GH_F_INDEX };
		if (!all_in(in->extra_name, "_.-", 1, 60) || in->extra_name[0] == '.' || !strncmp(in->extra_name, GH_F_REPORT, strlen(GH_F_REPORT)))
			return "extra.name must be a plain file name";
		for (u32 i = 0; i < ARRAY_LEN(reserved); i++)
			if (!strcmp(in->extra_name, reserved[i])) return "extra.name is one of the gist's own files";
		if (blank(in->extra)) in->extra_name[0] = 0;
	}
	return NULL;
}

/* ------------------------------------------------------------------------------------------- the texts */
static bool bug(const struct gh_input *in) { return !strcmp(in->kind, "bug"); }
static bool works(const struct gh_input *in) { return !strcmp(in->kind, "model_works"); }

void gh_labels(strbuf *sb, const struct gh_input *in)
{
	if (!gh_model_kind(in)) { sb_puts(sb, bug(in) ? "\"bug\"" : "\"enhancement\""); return; }
	sb_puts(sb, works(in) ? "\"model-works\"" : "\"model-data\"");
	if (in->device[0]) {
		char l[80];
		snprintf(l, sizeof l, "model:%s", in->device);
		sb_putc(sb, ',');
		omng_json_str(sb, l);
	}
}

static void firmware(strbuf *sb, const struct gh_module *m)
{
	sb_puts(sb, "Peter-Pon ");
	gh_line(sb, m->rev[0] ? m->rev : "(revision unknown)", 60);
	if (m->built[0]) { sb_puts(sb, " (built "); gh_line(sb, m->built, 40); sb_putc(sb, ')'); }
}

void gh_issue_title(strbuf *sb, const struct gh_input *in, const struct gh_module *m)
{
	char first[160];
	u32 n = 0;
	const char *p = in->comment;
	while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
	for (; *p && *p != '\n' && *p != '\r' && n + 1 < sizeof first; p++) first[n++] = *p;
	first[n] = 0;
	if (gh_model_kind(in)) {
		sb_puts(sb, works(in) ? "[Model works] " : "[Model data] ");
		gh_line(sb, in->device[0] ? in->device : "(model unknown)", 60);
	} else {
		sb_puts(sb, bug(in) ? "[Bug] " : "[Suggestion] ");
		gh_line(sb, first, 80);
	}
	if (m->rev[0]) { sb_puts(sb, " ("); gh_line(sb, m->rev, 40); sb_putc(sb, ')'); }
}

/* a model report's issue. model_works: the module's report IS the body (no archive, no gist) — doc NULL =
 * the by-hand form (the owner pastes the document the page shows); model_data: the gist holding the data, or (gist_url NULL) the
 * files to attach by hand */
/* the closing line of every issue the module writes (the line details are NEVER in a public issue: they go to the gist) */
static void footer(strbuf *sb, const struct gh_input *in)
{
	(void)in;
	sb_puts(sb, "\n---\nSent from the module's own report form.\n");
}

const char *gh_consent_text(const char *kind)
{
	if (!kind || !kind[0] || !strcmp(kind, "bug") || !strcmp(kind, "suggestion") || !strcmp(kind, "feature")) return GH_CONSENT_TEXT;
	if (!strcmp(kind, "model_works")) return GH_CONSENT_TEXT_WORKS;
	if (!strcmp(kind, "model_data")) return GH_CONSENT_TEXT_DATA;
	return NULL;
}

/* a number of the document as it is written (digits, one '.', at most 12 characters), else false */
static bool doc_number(struct jv r, const char *path, char *out, u32 cap)
{
	struct jv v;
	out[0] = 0;
	if (!jv_get(r, path, &v) || !v.n || v.n >= cap || v.n > 12) return false;
	u32 dots = 0;
	for (u32 i = 0; i < v.n; i++) {
		char c = v.p[i];
		if (c == '.') dots++;
		else if (c < '0' || c > '9') return false;
	}
	if (dots > 1 || v.p[0] == '.' || v.p[v.n - 1] == '.') return false;
	memcpy(out, v.p, v.n);
	out[v.n] = 0;
	return true;
}

/* the services the document lists as delivered (`services`: [{delivered:"yes"|…}, …]; 0 when it lists none) */
static u32 delivered_count(struct jv r)
{
	struct jv v, e;
	struct jit it;
	u32 n = 0;
	if (!r.n || !jv_get(r, "services", &v) || !jv_is(v, '[') || !jit_start(v, &it)) return 0;
	while (jit_next(&it, NULL, &e)) {
		char d[16];
		if (jv_is(e, '{') && jv_get_str(e, "delivered", d, sizeof d) && !strcmp(d, "yes")) n++;
	}
	return n;
}

/* the same numbers as the report form's summary line: the services delivered and line.hours_o5 (0 when the document has none) */
void gh_works_sentence(strbuf *sb, const struct gh_input *in)
{
	struct jv r = { in->model_report, in->model_report_n };
	char label[96] = "", h[16];
	if (r.n && !jv_get_str(r, "model.label", label, sizeof label)) jv_get_str(r, "model.name", label, sizeof label);
	gh_line(sb, label[0] ? label : in->device[0] ? in->device : "This model", 80);
	sb_puts(sb, " works on this line: ");
	u32 n = delivered_count(r);
	sb_printf(sb, "%u service%s delivered, ", n, n == 1 ? "" : "s");
	if (!r.n || !doc_number(r, "line.hours_o5", h, sizeof h)) strcpy(h, "0");
	sb_printf(sb, "%s hour%s in service", h, strcmp(h, "1") ? "s" : "");
	sb_puts(sb, ". The operator's own ONT is this model: ");
	sb_puts(sb, !strcmp(in->original, "yes") ? "yes" : !strcmp(in->original, "no") ? "no" : "unknown");
	sb_puts(sb, ".");
}

/* the line a by-hand issue carries where a part did not fit the new-issue address (the page copies that part on the click) */
#define PASTE_MARK "(The module's page copied this part to the clipboard: paste it here, replacing this line.)"

/* doc: model_works' document in the body; mark: the document is pasted by hand (PASTE_MARK in its place); hand: the by-hand
 * route (NULL: the module posts it) */
static void model_body(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const char *gist_url, const char *doc,
		       u32 docn, u32 cmax, const struct gh_hand *hand, bool mark)
{
	if (works(in)) {                                     /* the reader's first line: one plain sentence from the document */
		gh_works_sentence(sb, in);
		sb_puts(sb, "\n\n");
	}
	sb_printf(sb, "**Kind:** %s  \n**Model:** ", works(in) ? "this model works on my line" : "data from my original ONT");
	gh_line(sb, in->device[0] ? in->device : "unknown", 60);
	sb_puts(sb, "  \n**Firmware:** ");
	firmware(sb, m);
	sb_puts(sb, "  \n**Board:** ");
	gh_line(sb, m->board[0] ? m->board : "unknown", 80);
	sb_puts(sb, "\n");
	if (!blank(in->comment)) {
		sb_puts(sb, "\n### Comment\n");
		gh_text(sb, in->comment, cmax);
		sb_puts(sb, "\n");
	}
	if (works(in)) {
		sb_puts(sb, "\n### The module's report\n");
		if (mark) sb_puts(sb, PASTE_MARK "\n");
		else if (doc) { sb_puts(sb, "```json\n"); sb_putn(sb, doc, docn); sb_puts(sb, "\n```\n"); }
		else sb_puts(sb, "(the report the module's page shows: paste it here)\n");
	} else {
		sb_puts(sb, "\n### Data from the original ONT\n");
		if (gist_url) {
			sb_puts(sb, "In a secret gist; anyone with the link can read it: ");
			sb_puts(sb, gist_url);
			sb_puts(sb, "\n");
		} else if (hand && hand->file) {
			sb_puts(sb, "Attached below: `");
			gh_line(sb, hand->file, 60);
			sb_puts(sb, "`.\n");
		} else sb_puts(sb, "(the files the module's page offers: attach them here)\n");
		if (in->session[0])
			sb_puts(sb, "- " GH_F_SESSION ": the original ONT's OMCI session, exported by the module's logger without personal data "
				"(serial numbers, passwords and addresses blanked)\n");
		if (in->sealed[0])
			sb_puts(sb, "- " GH_F_SEALED ": a sealed block — encrypted on the module to the project's key; only the project can "
				"open it\n");
	}
	footer(sb, in);
}

/* a bug / suggestion: gist_url = the gist the module posted (its link); hand = the by-hand route (the file the owner attaches);
 * mark = the comment is pasted by hand (PASTE_MARK in its place) */
static void body_text(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const char *gist_url, u32 cmax,
		      const struct gh_hand *hand, bool mark)
{
	sb_printf(sb, "**Kind:** %s  \n**Firmware:** ", bug(in) ? "bug report" : "suggestion");
	firmware(sb, m);
	sb_puts(sb, "  \n**Board:** ");
	gh_line(sb, m->board[0] ? m->board : "unknown", 80);
	sb_puts(sb, bug(in) ? "\n\n### What goes wrong\n" : "\n\n### What is wanted\n");
	if (mark) sb_puts(sb, PASTE_MARK);
	else gh_text(sb, in->comment, cmax);
	sb_puts(sb, "\n");
	if (gist_url) {
		sb_puts(sb, "\n### Details\nThe module's report (no personal data) and the line details are in a secret gist; anyone with the "
			"link can read it: ");
		sb_puts(sb, gist_url);
		sb_puts(sb, "\n");
	} else if (hand && hand->file) {
		sb_printf(sb, "\n### Details\nThe module's report (no personal data)%s: `", hand->details ? " with the line details" : "");
		gh_line(sb, hand->file, 60);
		sb_puts(sb, "`, attached below.\n");
	}
	footer(sb, in);
}

void gh_issue_body(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const char *gist_url)
{
	if (gh_model_kind(in)) model_body(sb, in, m, gist_url, in->model_report_n ? in->model_report : NULL, in->model_report_n, 8000, NULL, false);
	else body_text(sb, in, m, gist_url, 8000, NULL, false);
}

bool gh_details_any(const struct gh_input *in)
{
	return in->country[0] || in->isp[0] || in->ont[0] || in->olt_maker[0];
}

void gh_details_text(strbuf *sb, const struct gh_input *in)
{
	static const char *const lab[] = { "Country", "ISP", "Operator's ONT", "OLT maker" };
	const char *v[] = { in->country, in->isp, in->ont, in->olt_maker };
	for (u32 i = 0; i < ARRAY_LEN(lab); i++)
		if (v[i][0]) { sb_printf(sb, "%s: ", lab[i]); gh_line(sb, v[i], 96); sb_putc(sb, '\n'); }
}

void gh_gist_readme(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_report *r)
{
	sb_printf(sb, "# Peter-Pon %s\n\n- firmware: ", bug(in) ? "bug report" : "suggestion");
	firmware(sb, m);
	sb_puts(sb, "\n- board: ");
	gh_line(sb, m->board[0] ? m->board : "unknown", 80);
	sb_puts(sb, "\n\n## Line details (given by the owner; \"I don't know\" when left empty)\n");
	if (gh_details_any(in)) gh_details_text(sb, in);
	else sb_puts(sb, "none given\n");
	sb_puts(sb, "\n## The module's report\n");
	if (r->have) {
		sb_printf(sb, "The logger's report WITHOUT personal data (serials, passwords, addresses and the OLT's identity are "
			  "stripped): %ld bytes, SHA-256 %s, %s.\n", r->bytes, r->sha256, r->fresh ? "packed just before posting" :
			  "the logger's latest pack");
		if (r->parts == 1) sb_puts(sb, "Restore it: `base64 -d " GH_F_REPORT " > pon_report.tgz`\n");
		else sb_printf(sb, "In %u parts; restore it: `cat " GH_F_REPORT ".* | base64 -d > pon_report.tgz`\n", r->parts);
		if (r->index_bytes > 0) sb_puts(sb, GH_F_INDEX " is the report's own index (what each file of it holds).\n");
	} else {
		sb_puts(sb, "Not included");
		if (r->note[0]) { sb_puts(sb, ": "); gh_line(sb, r->note, 230); }
		sb_puts(sb, ".\n");
	}
}

static void jstr_or_null(strbuf *sb, const char *s)
{
	if (s && s[0]) omng_json_str(sb, s);
	else sb_puts(sb, "null");
}

void gh_gist_details(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_report *r)
{
	sb_puts(sb, "{\"schema\":\"peterpon-issue/1\",\"kind\":");
	omng_json_str(sb, in->kind);
	sb_puts(sb, ",\"firmware\":{\"revision\":");
	jstr_or_null(sb, m->rev);
	sb_puts(sb, ",\"built\":");
	jstr_or_null(sb, m->built);
	sb_puts(sb, "},\"board\":");
	jstr_or_null(sb, m->board);
	sb_puts(sb, ",\"details\":{\"country\":");
	jstr_or_null(sb, in->country);
	sb_puts(sb, ",\"isp\":");
	jstr_or_null(sb, in->isp);
	sb_puts(sb, ",\"ont\":");
	jstr_or_null(sb, in->ont);
	sb_puts(sb, ",\"olt_maker\":");
	jstr_or_null(sb, in->olt_maker);
	sb_puts(sb, "},\"report\":");
	if (r->have) {
		sb_printf(sb, "{\"bytes\":%ld,\"sha256\":\"%s\",\"fresh\":%s,\"parts\":%u,\"files\":[", r->bytes, r->sha256,
			  r->fresh ? "true" : "false", r->parts);
		for (u32 i = 0; i < r->parts; i++) {
			if (r->parts == 1) sb_puts(sb, "\"" GH_F_REPORT "\"");
			else sb_printf(sb, "%s\"" GH_F_REPORT ".%03u\"", i ? "," : "", i);
		}
		sb_printf(sb, "],\"index\":%s}", r->index_bytes > 0 ? "true" : "false");
	} else {
		sb_puts(sb, "{\"bytes\":null,\"note\":");
		jstr_or_null(sb, r->note);
		sb_putc(sb, '}');
	}
	sb_puts(sb, ",\"extra\":");
	jstr_or_null(sb, in->extra_name);
	sb_puts(sb, "}\n");
}

/* the whole body in the address when it fits; else the big part (the comment, model_works' document) replaced by PASTE_MARK and
 * written to paste, which the page copies to the clipboard as the owner opens the address */
bool gh_fallback_url(strbuf *sb, strbuf *paste, const struct gh_input *in, const struct gh_module *m, const struct gh_hand *h)
{
	static char title[256], body[64 * 1024];
	strbuf tb, bb;
	u32 at = sb->len, pat = paste->len;
	bool works_doc = works(in) && in->model_report_n;
	sb_init(&tb, title, sizeof title);
	gh_issue_title(&tb, in, m);
	for (int round = 0; round < 2; round++) {
		bool mark = round == 1;
		if (mark && gh_model_kind(in) && !works_doc) break;           /* nothing to move out: it does not fit at all */
		sb_init(&bb, body, sizeof body);
		if (gh_model_kind(in)) model_body(&bb, in, m, h->gist_url, works_doc ? in->model_report : NULL, in->model_report_n, 8000, h, mark);
		else body_text(&bb, in, m, h->gist_url, 8000, h, mark);
		sb->len = at;
		sb->overflow = false;
		if (sb->cap > at) sb->buf[at] = 0;
		sb_printf(sb, "https://github.com/%s/issues/new?title=", m->repo);
		gh_urlenc(sb, title, tb.len);
		sb_puts(sb, "&body=");
		gh_urlenc(sb, body, bb.len);
		if (sb->overflow || bb.overflow || sb->len - at > GH_URL_MAX) continue;
		if (mark) {
			paste->len = pat;
			if (works_doc) { sb_puts(paste, "```json\n"); sb_putn(paste, in->model_report, in->model_report_n); sb_puts(paste, "\n```\n"); }
			else gh_text(paste, in->comment, 8000);
			if (paste->overflow) return false;
		}
		return true;
	}
	return false;
}

static void part_line(strbuf *sb, const char *name, const struct gh_part *p)
{
	if (p->bytes < 0) return;
	sb_printf(sb, "- `%s`: %ld bytes, SHA-256 %s\n", name, p->bytes, p->sha256);
}

void gh_md_readme(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_part *s, const struct gh_part *x)
{
	sb_puts(sb, "# Peter-Pon model data: ");
	gh_line(sb, in->device[0] ? in->device : "unknown", 60);
	sb_puts(sb, "\n\n- firmware: ");
	firmware(sb, m);
	sb_puts(sb, "\n- board: ");
	gh_line(sb, m->board[0] ? m->board : "unknown", 80);
	sb_puts(sb, "\n\n## Files\n");
	part_line(sb, GH_F_SESSION, s);
	if (s->bytes >= 0)
		sb_puts(sb, "  The original ONT's OMCI session, read by the module and exported by its logger WITHOUT personal data (the "
			"same export as a PON Logger report made without it): serial numbers, passwords, LOIDs and addresses are "
			"blanked; its first lines say so.\n");
	part_line(sb, GH_F_SEALED, x);
	if (x->bytes >= 0)
		sb_puts(sb, "  A sealed block: a file the module could not read, encrypted on the module to the project's public key "
			"(" GH_SEAL_MAGIC "). Only the project can open it, with its private key.\n");
}

void gh_md_details(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_part *s, const struct gh_part *x)
{
	sb_puts(sb, "{\"schema\":\"peterpon-model-data/1\",\"kind\":\"model_data\",\"device\":");
	jstr_or_null(sb, in->device);
	sb_puts(sb, ",\"firmware\":{\"revision\":");
	jstr_or_null(sb, m->rev);
	sb_puts(sb, ",\"built\":");
	jstr_or_null(sb, m->built);
	sb_puts(sb, "},\"board\":");
	jstr_or_null(sb, m->board);
	const struct gh_part *pp[2] = { s, x };
	const char *nm[2] = { "session", "sealed" }, *fn[2] = { GH_F_SESSION, GH_F_SEALED };
	for (u32 i = 0; i < 2; i++) {
		sb_printf(sb, ",\"%s\":", nm[i]);
		if (pp[i]->bytes < 0) sb_puts(sb, "null");
		else sb_printf(sb, "{\"file\":\"%s\",\"bytes\":%ld,\"sha256\":\"%s\"}", fn[i], pp[i]->bytes, pp[i]->sha256);
	}
	sb_puts(sb, "}\n");
}

u64 gh_seal_text_len(u32 blob)
{
	u64 chars = (u64)(blob + 2u) / 3u * 4u;
	return sizeof GH_SEAL_MAGIC + chars + (blob + 56u) / 57u;     /* the first line + its LF, the base64, one LF per line */
}

bool gh_sealed_ok(const char *t, u32 n)
{
	u32 ml = (u32)sizeof GH_SEAL_MAGIC - 1u;
	if (n < ml + 2u || n > GH_SEAL_TEXT_MAX || memcmp(t, GH_SEAL_MAGIC, ml) || t[ml] != '\n') return false;
	for (u32 i = ml + 1u; i < n; i++) {
		char c = t[i];
		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/' || c == '=' ||
		      c == '\n'))
			return false;
	}
	return true;
}

static int hexv(char c)
{
	return (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
}

bool gh_frame_parse(const char *hex, u8 m[48], u32 *len)
{
	u32 n = (u32)strlen(hex);
	if (n % 2u || n < 88u || n > 96u) return false;
	for (u32 i = 0; i < n; i += 2) {
		int a = hexv(hex[i]), b = hexv(hex[i + 1]);
		if (a < 0 || b < 0) return false;
		m[i / 2] = (u8)(a << 4 | b);
	}
	if (m[3] != 0x0a) return false;                       /* a baseline OMCI message (G.988 11.2: device identifier 0x0A) */
	*len = n / 2u;
	return true;
}

u32 gh_frame_dir(const u8 *m)
{
	u8 mt = m[2];
	return (mt & 0x40u) && !(mt & 0x20u) ? 0u : 1u;          /* AR without AK: the OLT's request */
}
