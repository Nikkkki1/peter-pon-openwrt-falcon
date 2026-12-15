/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_PROF_ROWS_H
#define OMNG_PROF_ROWS_H

#include <stdbool.h>
#include <stddef.h>

/* the kinds, in the order of the custom profile's options in the registry (omcid sizes its row arrays by OMNG_PROW__N) */
enum omng_prow_kind { OMNG_PROW_CLASS, OMNG_PROW_ATTR, OMNG_PROW_ANSWER, OMNG_PROW_POLICY, OMNG_PROW_SWITCH, OMNG_PROW__N };
/* a switch's layer (OMNG_PROW_SWITCH scope) and what its KIND is (pick), and a policy item's VALUE of its row's form
 * (OMNG_PROW_POLICY pick) */
enum { OMNG_PL_MODEL, OMNG_PL_FAMILY };
enum { OMNG_SW_KIND, OMNG_SW_CELL };
#define OMNG_PICK_VALUE 0xffu
enum { OMNG_PA_R, OMNG_PA_RW, OMNG_PA_ABSENT, OMNG_PA_PRESENT };
/* an answer row's action (the index in omng_prow_action_words()) */
enum { OMNG_PACT_CREATE, OMNG_PACT_DELETE, OMNG_PACT_SET, OMNG_PACT_GET, OMNG_PACT_GET_NEXT, OMNG_PACT_GET_CURRENT_DATA,
       OMNG_PACT_SET_TABLE, OMNG_PACT_TEST, OMNG_PACT__N };

struct omng_prow { unsigned char kind, on, any_inst, action, result, attr, access, word, scope, pick;
		   unsigned short cls, inst, mask; unsigned num; };
/* true = a request of this action (OMNG_PACT_*) carries an attribute mask, its content's first two bytes (G.988 A.2 / A.3: Set,
 * Get, Get next, Get current data; Set table: mask + rows) — the actions an answer row may key on a MASK */
bool omng_prow_action_masked(unsigned action);

bool omng_prow_parse(enum omng_prow_kind kind, const char *item, struct omng_prow *out, char *why, size_t cap);
/* the canonical text: parse(format(r)) == r */
void omng_prow_format(const struct omng_prow *r, char *out, size_t cap);
const char *const *omng_prow_action_words(void);   /* the eight actions an answer row may name */
/* the KINDs a switch may name, in order — the kind of every `sw` row of PROFILE_FACTS (the enum's order), then the id
 * of every PROFILE_FIELDS row with a cell coordinate; NULL past the last. Read from the tables, no list of its own */
const char *omng_prow_switch_word(unsigned i);
/* a parsed switch's KIND as text (its row's kind, or its cell row's id; "" for a row that is no switch) */
const char *omng_prow_switch_kind(const struct omng_prow *r);
const char *const *omng_prow_layer_words(void);    /* model family (OMNG_PL_*) */
/* THE number grammar of a `num:` form (gpon_keys.h gk_num: decimal digits — a leading 0 is decimal —, or 0x / 0X and hex
 * digits; no sign, no blank; at most 4294967295): true + *out (may be NULL) */
bool omng_num_parse(const char *s, unsigned *out);
/* the most items a row list holds (gpon_keys.h: class, attr, answer 32; policy, fact 16) */
#define OMNG_PROW_MAX 32u

#endif
