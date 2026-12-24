/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the language of the module's pages. The firmware's web pages are in English; a release carries each other
 * language as one package (images/lang/luci-i18n-peterpon-CODE.apk), which goes in by the module's own package manager, as
 * System > Software > Upload Package does it: package-manager-call install FILE (`apk add FILE`, its signature checked by the
 * module). A firmware upgrade drops it, so an install puts back the language the module's settings name.
 * THE RULES: the package is proven by the release's own images/lang/SHA256SUMS; the release is the one that runs (the
 * catalogues belong to its pages); the settings partition must have room for it before anything is sent; the outcome is read
 * back. English adds nothing and removes nothing.
 */
#ifndef PONF_LANG_H
#define PONF_LANG_H

#include "engine.h"
#include "release.h"
#include "tr.h"

#define PAGES_ENGLISH "en"
/* a language's own name for its code (ru, zh-cn, …), "English" for PAGES_ENGLISH; NULL: not one of ours */
const char *lang_name(const char *code);
/* the module's setting (luci.main.lang, zh_cn) as a code of ours, "" when it is none of them */
void lang_of_setting(const char *setting, size_t n, char *code, size_t cap);
/* does the release carry it (its checksum list names the package) */
bool lang_offered(struct release *r, const char *code);
/* [{"code","name"},…]: the languages the release carries */
void lang_list_json(struct release *r, struct buf *out);
/* add the language to the pages of the module that runs the release r; set: also make it their language (PAGES_ENGLISH: that
 * alone). 0 done, -1 not; text: what was done, or why not and how to do it by hand */
int lang_add(struct transport *t, struct release *r, const char *code, bool set, char *text, size_t cap);

/* the console's verb, on a module that runs the release already: everything before its confirmation, then the rest */
struct lang_verb {
	struct transport t;
	bool open;
	struct release rel;
	char code[12];
};
int lang_verb_open(struct lang_verb *v, const char *address, const char *login, const char *password, const char *release,
		   const char *code, char *err, size_t errlen);
void lang_verb_close(struct lang_verb *v);

#endif
