// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the language of the module's pages (lang.h).
 */
#include "lang.h"
#include "probe.h"
#include "json/json.h"
#include <zlib.h>
#include <stdlib.h>
#include <string.h>

#define T_LANG 60000u
#define T_LANG_ADD 300000u          /* the package manager: it writes a few hundred KB to the flash */
#define FLASH_PAGE 16384u           /* the settings partition packs a file in pieces of this size */
#define DB_KB 64u                   /* the package manager's own records, written anew: 45 KB packed */
#define MARGIN_KB 128u              /* left free: two of the flash's blocks */

static const struct { const char *code, *name; } LANGS[] = {
	{ "ar", "العربية" }, { "it", "Italiano" }, { "ms", "Bahasa Melayu" }, { "pt", "Português" }, { "ru", "Русский" },
	{ "tr", "Türkçe" }, { "zh-cn", "简体中文" },
};
#define NLANGS (sizeof LANGS / sizeof LANGS[0])

const char *lang_name(const char *code)
{
	if (!strcmp(code, PAGES_ENGLISH))
		return "English";
	for (size_t i = 0; i < NLANGS; i++)
		if (!strcmp(code, LANGS[i].code))
			return LANGS[i].name;
	return NULL;
}

void lang_of_setting(const char *s, size_t n, char *code, size_t cap)
{
	snprintf(code, cap, "%.*s", (int)n, s);
	for (char *c = code; *c; c++)
		if (*c == '_')
			*c = '-';
	if (n >= cap || !strcmp(code, PAGES_ENGLISH) || !lang_name(code))
		code[0] = 0;
}

static void member(const char *code, char *out, size_t cap)
{
	snprintf(out, cap, "lang/luci-i18n-peterpon-%s.apk", code);
}

bool lang_offered(struct release *r, const char *code)
{
	char m[64];
	member(code, m, sizeof m);
	return strcmp(code, PAGES_ENGLISH) && lang_name(code) && release_lists(r, m);
}

void lang_list_json(struct release *r, struct buf *out)
{
	bool any = false;
	buf_adds(out, "[");
	for (size_t i = 0; i < NLANGS; i++)
		if (lang_offered(r, LANGS[i].code)) {
			buf_printf(out, "%s{\"code\":\"%s\",\"name\":\"%s\"}", any ? "," : "", LANGS[i].code, LANGS[i].name);
			any = true;
		}
	buf_adds(out, "]");
}

/* what the package takes in the settings partition, in KB. Its files are stored in it as they are, and the partition packs each
 * piece better than this does (measured: 198 to 271 KB, 214 to 292 by this) */
static unsigned flash_kb(const struct buf *apk)
{
	static unsigned char z[FLASH_PAGE + 1024];
	size_t sum = 0;
	for (size_t off = 0; off < apk->n; off += FLASH_PAGE) {
		uLong n = (uLong)(apk->n - off < FLASH_PAGE ? apk->n - off : FLASH_PAGE);
		uLongf zn = sizeof z;
		sum += (compress2(z, &zn, apk->p + off, n, 9) == Z_OK && zn < n ? zn : n) + 72;
	}
	return (unsigned)((sum + 1023) / 1024);
}

struct lang_state {
	char now[12];                       /* the pages' language as the settings name it, "" none of ours */
	long free_kb;                       /* in the settings partition, -1 not read */
	bool there;                         /* the package is installed and its catalogues are in place */
};

static int state_read(struct transport *t, const char *code, struct lang_state *s)
{
	char cmd[600];
	struct tr_res r;
	memset(s, 0, sizeof *s);
	s->free_kb = -1;
	snprintf(cmd, sizeof cmd, TR_PATH_SET "echo \"L $(uci -q get luci.main.lang)\"; df -k /overlay | awk 'END { print \"F \" $(NF - 2) }'; "
		 "apk info -e luci-i18n-peterpon-%s >/dev/null 2>&1 && ls /usr/lib/lua/luci/i18n/*.%s.lmo >/dev/null 2>&1 && echo P; true",
		 code, code);
	int k = tr_run(t, cmd, NULL, 0, T_LANG, &r);
	bool ok = !k && !r.timed_out && r.rc == 0;
	for (const char *l = buf_str(&r.out); ok && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : "") {
		char *e;
		if (!strncmp(l, "L ", 2))
			lang_of_setting(l + 2, strcspn(l + 2, "\n"), s->now, sizeof s->now);
		else if (!strncmp(l, "F ", 2)) {
			s->free_kb = strtol(l + 2, &e, 10);
			if (e == l + 2)
				s->free_kb = -1;
		} else if (!strncmp(l, "P\n", 2))
			s->there = true;
	}
	tr_res_free(&r);
	return ok ? 0 : -1;
}

/* the package onto the module and into its pages: 0, or the reason in why and -1, -2 for want of room (nothing was sent) */
static int package_add(struct transport *t, const struct buf *apk, const char *code, long free_kb, char *why, size_t cap)
{
	unsigned need = flash_kb(apk) + DB_KB + MARGIN_KB;
	if (free_kb < (long)need) {
		if (free_kb < 0)
			snprintf(why, cap, "the module did not say how much room its settings partition has");
		else
			snprintf(why, cap, "the module's settings partition has %ld KB free, and this needs %u KB", free_kb, need);
		return -2;
	}
	char path[64], cmd[300];
	snprintf(path, sizeof path, "/tmp/luci-i18n-peterpon-%s.apk", code);
	int rc = -1;
	if (tr_send(t, apk->p, apk->n, path))
		snprintf(why, cap, "the package could not be sent: %s", t->err);
	else {
		struct tr_res r;
		snprintf(cmd, sizeof cmd, TR_PATH_SET "/usr/libexec/package-manager-call install %s", path);
		int k = tr_run(t, cmd, NULL, 0, T_LANG_ADD, &r);
		struct jv d = jv_at(buf_str(&r.out), buf_str(&r.out) + r.out.n);
		char said[200] = "";
		if (!k && !r.timed_out && jv_get_s64(d, "code", -1) == 0)
			rc = 0;
		else {
			jv_get_str(d, "stderr", said, sizeof said);
			said[strcspn(said, "\r\n")] = 0;
			snprintf(why, cap, "the module's package manager did not install it%s%s", said[0] ? ": " : "",
				 k ? t->err : said);
		}
		tr_res_free(&r);
	}
	snprintf(cmd, sizeof cmd, TR_PATH_SET "rm -f %s", path);
	tr_clean(t, cmd);
	return rc;
}

static int setting_write(struct transport *t, const char *code)
{
	char in[80];
	struct tr_res r;
	int n = snprintf(in, sizeof in, "set luci.main.lang='%s'\ncommit luci\n", code);
	for (char *c = in; *c; c++)
		if (*c == '-')
			*c = '_';
	int k = tr_run(t, TR_PATH_SET "uci batch", in, (size_t)n, T_LANG, &r);
	bool ok = !k && !r.timed_out && r.rc == 0;
	tr_res_free(&r);
	return ok ? 0 : -1;
}

int lang_add(struct transport *t, struct release *r, const char *code, bool set, char *text, size_t cap)
{
	const char *name = lang_name(code);
	bool english = !strcmp(code, PAGES_ENGLISH);
	struct lang_state s;
	char why[700] = "", m[64];
	struct buf apk = { 0 };
	bool proven = true, room = true;
	member(code, m, sizeof m);
	if (state_read(t, code, &s))
		snprintf(why, sizeof why, "the module did not answer: %s", t->err);
	else if (!english && !s.there) {
		proven = release_get(r, m, &apk, why, sizeof why) == REL_OK;
		if (proven)
			room = package_add(t, &apk, code, s.free_kb, why, sizeof why) != -2;
		buf_free(&apk);
	}
	/* (English: a setting that names none of ours shows English already) */
	bool write = set && strcmp(s.now, english ? "" : code);
	if (!why[0] && write && setting_write(t, code))
		snprintf(why, sizeof why, "the module did not store the setting");
	/* read back */
	if (!why[0] && (state_read(t, code, &s) || (!english && !s.there) || (write && strcmp(s.now, english ? "" : code))))
		snprintf(why, sizeof why, "it does not read back on the module");
	if (!why[0]) {
		snprintf(text, cap, english ? "The module's pages are in %s" : "The module's pages have %s now", name);
		return 0;
	}
	if (english)
		snprintf(text, cap, "The language of the module's pages was not changed: %s. By hand: System > System > Language and Style on "
			 "the module's pages.", why);
	else if (!proven)
		snprintf(text, cap, "%s was not added to the module's pages: %s. Download the release again.", name, why);
	else
		snprintf(text, cap, "%s was not added to the module's pages: %s. By hand%s: System > Software > Upload Package on the module's "
			 "pages, with images/%s from the release.", name, why, room ? "" : ", once there is room", m);
	return -1;
}

int lang_verb_open(struct lang_verb *v, const char *address, const char *login, const char *password, const char *release,
		   const char *code, char *err, size_t errlen)
{
	memset(v, 0, sizeof *v);
	snprintf(v->code, sizeof v->code, "%s", !strcmp(code, "none") ? PAGES_ENGLISH : code);
	int rc = release_open(release, &v->rel, err, errlen);
	if (rc)
		return rc;
	if (strcmp(v->code, PAGES_ENGLISH) && !lang_offered(&v->rel, v->code)) {
		snprintf(err, errlen, "Peter-Pon %s has no language '%s'. Nothing was written", v->rel.label, code);
		return RC_REFUSED;
	}
	static struct facts f;
	struct buf json = { 0 }, words = { 0 };
	struct probe_view pv;
	rc = engine_open(&v->t, &f, address, login, password, &json, &words, &pv, err, errlen);
	buf_free(&json);
	buf_free(&words);
	facts_free(&f);
	if (rc)
		return rc;
	v->open = true;
	if (strcmp(pv.verdict, "peterpon"))
		snprintf(err, errlen, "this module does not run Peter-Pon: a language is added to Peter-Pon's pages. Nothing was written");
	else if (strcmp(pv.revision, v->rel.label))
		snprintf(err, errlen, "the module runs Peter-Pon %s and this release is %s: a language belongs to the pages of its own release. "
			 "Nothing was written", pv.revision, v->rel.label);
	else
		return RC_OK;
	return RC_REFUSED;
}

void lang_verb_close(struct lang_verb *v)
{
	if (v->open)
		tr_close(&v->t);
	release_close(&v->rel);
	memset(v, 0, sizeof *v);
}
