/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GPON_KEYS_FACTS_H
#define GPON_KEYS_FACTS_H
#include "gpon_keys.h"
#include "str/str.h"

/* an option without a row of the option table: the registry's own answer. gk_registry_covers: the packages whose every reader
 * the registry lists (gpon, sfp_eeprom's section default) — there an option without a row is read by nothing (GK_NOTE_NONE);
 * elsewhere what it does is not known here (GK_NOTE_UNKNOWN) */
extern const char GK_NOTE_NONE[];
extern const char GK_NOTE_UNKNOWN[];
bool gk_registry_covers(const char *key);
/* the facts of key (k = its row, gk_row(key); NULL = none) as one JSON object into sb */
void gk_key_facts_json(strbuf *sb, const struct gpon_key *k, const char *key);
#endif
