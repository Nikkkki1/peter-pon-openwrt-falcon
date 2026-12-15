/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef VH_H
#define VH_H

#include "base/base.h"
#include "str/str.h"
#include "qh.h"

#define VH_VERSION "1"
#define VH_GEM_IDS 4096u        /* ONU_GPE_MAX_GEM_PORT_ID */
#define VH_GPIX 256u            /* GEM port table rows */
#define VH_TBL_DS_GEM 25u       /* 0x19: 256 x 128 bit */
#define VH_TBL_US_GEM 33u       /* 0x21: 256 x 64 bit */
#define VH_TBL_EXT_VLAN 41u     /* 0x29: 128 x 64 bit */
#define VH_TBL_RULE 42u         /* 0x2a: 1024 x 64 bit */
#define VH_TBL_TREAT 43u        /* 0x2b: 1024 x 64 bit */
#define VH_TBL_BRIDGE_PORT 65u  /* 0x41: PE, 88 x 128 bit */
#define VH_TBL_LAN_PORT 67u     /* 0x43: PE, 8 x 256 bit */
#define VH_EXT_VLANS 128u
#define VH_RULE_ROWS 1024u
#define VH_MAX_VLANS 64u        /* ONU_GPE_MAX_VLANS: gpe_ext_vlan_set's `sltiu 0x41` */
#define VH_BRIDGE_PORTS 88u
#define VH_LAN_PORTS 8u
#define VH_FILTERS 128u         /* ONU_GPE_TAGGING_FILTER_TABLE_SIZE */
#define VH_MAX_TCIS 64u         /* gpe_vlan_tagging_filter_get's list bound */

struct vh_verb { const char *verb; const char *cls; };
extern const struct vh_verb vh_verbs[];
extern const u32 vh_verbs_n;
bool vh_verb_ok(const char *verb);
/* "<verb> <arg>" (gpegpg, gpevtfg): its length, or -1 = refused (not in vh_verbs[], `gpetr`, a never-list verb, no room) */
int vh_cmd(char *buf, u32 cap, const char *verb, u32 arg);
/* rows of a table vh_cmd_tr accepts (0 = not one of ours) and the words its `gpetr` reply carries */
u32 vh_table_rows(u32 table);
u32 vh_table_words(u32 table);
bool vh_table_reversed(u32 table);   /* COP tables print word-reversed (gpe_table_raw_swap), PE tables in data order */
/* "gpetr <table> <row>": its length, or -1 = refused (a table not in the list above, a row >= its size, no room) */
int vh_cmd_tr(char *buf, u32 cap, u32 table, u32 row);

/* ---- the pure decoders (also the unit tests' and the page's contract) ---- */
/* one ext VLAN rule row + its treatment row (DATA order: r[0] = the formatter's w0): the `rules[]` item appended to sb —
 * row, treatment_valid, raw ("rule w0 w1 treatment w0 w1", hex), filter, treatment, from, to, unnamed_bits. */
void vh_rule_json(strbuf *sb, u32 row, const u32 r[2], const u32 t[2]);

void vh_collect(struct qh_io *io, strbuf *sb, const struct qh_opts *o);

#endif
