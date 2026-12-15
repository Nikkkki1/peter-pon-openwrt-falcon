/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_DRAFT_H
#define OMNG_DRAFT_H

#include "base/base.h"
#include "str/str.h"

#define OMNG_DRAFT_KEYS  32u
#define OMNG_DRAFT_VALUE 1088u        /* omcid_config.h OMCID_CFG_ROWS_TEXT */
#define OMNG_DRAFT_TEXT_MAX 16384u    /* the whole draft as JSON text (the ubus glue refuses a longer one) */
#define OMNG_DRAFT_KEY_MAX 48u        /* the longest key: gpon.u_ + 22 + . + an option of a profile section */

struct omng_draft_kv {
	char key[OMNG_DRAFT_KEY_MAX];  /* the option's full path as given (gpon.onu.OPTION, gpon.u_NAME.OPTION) */
	bool list;                    /* a list option (its items in val, separated by one blank) */
	char val[OMNG_DRAFT_VALUE + 1];   /* "" = unset */
};
struct omng_draft {
	u32 n;
	char section[25];             /* the custom profile section the draft's gpon.u_NAME keys name ("" = none) */
	struct omng_draft_kv kv[OMNG_DRAFT_KEYS];
};

/* text[0..n) -> *d. 0, or -1 and why (plain words, naming the option and the bound; nothing is kept in *d then) */
int omng_draft_parse(const char *text, u32 n, struct omng_draft *d, char *why, u32 cap);
/* the draft's entry for KEY (a full UCI path), NULL = the draft does not set it */
const struct omng_draft_kv *omng_draft_find(const struct omng_draft *d, const char *key);
/* the journal's change words for d (src/agent/agent.uc's syntax, which composes the changes of one option into one): a scalar
 * "uci:KEY=VALUE", an unset option "uci:KEY=", a list "uci:KEY=" then "uci:KEY+=ITEM" per item. The words are written into buf
 * (NUL-separated) and pointed to from words[]; returns how many, or -1 when buf or max is too small */
int  omng_draft_words(const struct omng_draft *d, char *buf, u32 cap, const char **words, u32 max);
/* the GK_OLT options of the registry: their count (the tests: OMNG_DRAFT_KEYS holds them) */
u32  omng_draft_olt_keys(void);
/* the options a custom profile section has (gpon.@profile.* rows: OMNG_DRAFT_KEYS holds them beside the GK_OLT ones) */
u32  omng_draft_profile_keys(void);
/* may the draft set the section its gpon.u_NAME keys name? It may set the section gpon.onu.persona names — the
 * draft's own value when it sets one, else saved_persona (what the consumer read of the saved configuration; NULL = none).
 * 0 (no section key, or the right one), or -1 and why (plain words, naming the key and both sections) */
int  omng_draft_section(const struct omng_draft *d, const char *saved_persona, char *why, u32 cap);

#endif
