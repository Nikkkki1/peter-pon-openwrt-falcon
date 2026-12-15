/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_ASKED_H
#define OMCID_ASKED_H
#include "omcid.h"
#include "str/str.h"

struct omcid_rb_ops;
struct omng_prow;

#define OMCID_ASKED_ROWS     192u
#define OMCID_ASKED_CLASSES  96u
#define OMCID_ASKED_INST     4u          /* instances kept per row (`instances_more` past them) */
#define OMCID_ASKED_TESTSEL  4u          /* distinct test-select bytes kept per class */
#define OMCID_ASKED_WRITE_MS 5000u
#define OMCID_ASKED_DOC      "/var/run/omci-ng/olt_asked.json"
#define OMCID_ASKED_TOOL     "olt_asked"
#define OMCID_ASKED_DOC_CAP  131072u

/* the answer kinds (the document's `answer`) */
enum { OMCID_ASK_CARRIED_OUT = 0, OMCID_ASK_KEPT, OMCID_ASK_AS_OEM, OMCID_ASK_REFUSED, OMCID_ASK_OWNER, OMCID_ASK__N };
/* the reasons of a refusal (the document's `why`; NONE = not refused) */
enum {
	OMCID_WHY_NONE = 0, OMCID_WHY_PROCESSING, OMCID_WHY_NOT_SUPPORTED, OMCID_WHY_PARAMETER, OMCID_WHY_UNKNOWN_CLASS,
	OMCID_WHY_UNKNOWN_INSTANCE, OMCID_WHY_BUSY, OMCID_WHY_EXISTS, OMCID_WHY_ATTRIBUTE, OMCID_WHY_OTHER,
	OMCID_WHY_DRIVER, OMCID_WHY_MEMORY, OMCID_WHY_MIB_FULL, OMCID_WHY_OEM_REFUSES, OMCID_WHY_OWN_ENTITY,
	OMCID_WHY_OEM_LACKS_CLASS, OMCID_WHY__N
};
const char *omcid_asked_kind_name(u8 kind);
const char *omcid_asked_why_name(u8 why);       /* NULL for OMCID_WHY_NONE */
const char *omcid_asked_action_name(u8 action); /* "create", "set", "test", ... ; "action_<n>" never: unknown = "other" */

/* what the dispatcher saw of ONE OLT request (omcid_dispatch.c msg_handle) */
struct omcid_asked_obs {
	u16 cls, inst, tci;
	u8  action;
	const u8 *content;            /* the request's content (masks, the test select) — read during the call only */
	u32 content_len;
	u8  own;                      /* the result omcid's own path answered BEFORE the answer rule (0xff: none) */
	u8  result;                   /* the result the OLT got (0xff: no answer — an AR=0 download section) */
	bool served;                  /* answered from the default policy's store (omcid_accept_serve) */
	bool held_read;               /* the answer carries a value the default policy HELD (omcid_accept_after) */
	bool rewritten;               /* the answer rule rewrote the answer (omcid_persona_answer returned true) */
	bool kept;
	bool oem_value;               /* the stock ONT's Set refuses the value (a persona `refuse` rule): oem_refuses */
	u8  cause;                    /* the resource refusal's cause (omcid_resource_cause; OMCID_RES_NONE = none) */
	bool fixed;
	const struct omng_prow *owner;   /* ... the owner's gpon.onu.persona_answer row that did; NULL = the stock ONT's own
					  * (a fixed_answers row of the library), or no fixed answer */
};
/* the result an answer gives the OLT: its first content byte, 0 for an answer that carries no result byte (G.988 A.2: MIB
 * upload / upload next, Get all alarms / alarms next — a count or an ME's data), OMCI_MR_OK for an empty one */
u8   omcid_asked_result(u8 action, const struct omci_rsp *r);
/* the answer and the reason of a request (exported: the tests) */
u8   omcid_asked_classify(const struct omcid_asked_obs *o, u8 *why);
/* record one OLT request (classify + the ledger + the expectations + the pending `after` of the previous refusal) */
void omcid_asked_note(const struct omcid_asked_obs *o);
/* an OLT retransmission (the same TCI again, answered from the cache, omcid_core.c): counted, and the pending refusal's
 * `after.retried` when it is that request's TCI */
void omcid_asked_retx(u16 tci);

/* the daemon: the start (the record empties; pid = the envelope's; path NULL = no file — the unit tests), the loop's tick (the
 * file when the record moved, at most every OMCID_ASKED_WRITE_MS; now = mono ms), the orderly end (the file now if it moved) */
void omcid_asked_init(s32 pid, const char *path);
void omcid_asked_tick(u64 now_ms);
void omcid_asked_flush(void);
/* the ubus method `olt_asked`: the section's members into the caller's open table */
void omcid_asked_ubus(const struct omcid_rb_ops *rb);
/* the whole document (envelope included) into buf: its length, 0 = it did not fit */
u32  omcid_asked_doc(char *buf, u32 cap, u32 uptime_s, u32 mono_s);

/* the tests: the record's size in bytes, its counts, one row / class by index (NULL past the end) */
u32  omcid_asked_bytes(void);
struct omcid_asked_row {
	u16 cls;
	u8  action, kind, result, why;   /* result 0xff = no answer */
	u8  own;                         /* the result omcid's own path gave BEFORE the answer rule, at the row's first request
					  * (obs.own; 0xff = none) — for a `kept` row the refusal the default policy turned into done (the
					  * profile builder's suggestion, omcid_profile.h omcid_profile_suggest_render); not in the document */
	u8  ninst;
	bool inst_more;
	u16 inst[OMCID_ASKED_INST];
	u32 n, first_s, last_s;
	u32 retried, moved_on, reset;    /* refused rows: what the OLT's NEXT request was */
	u32 last_before_reset;           /* refused rows: the newest refusal before an OLT MIB reset */
	u32 touch;                       /* the record's request number when it was last seen (the eviction's order) */
	char row[32];                    /* answer owner: the gpon.onu.persona_answer row that answered (its text); "" otherwise */
};
struct omcid_asked_cls {
	u16 cls;
	u8  ntest;
	u8  test_sel[OMCID_ASKED_TESTSEL];
	bool test_more;
	u32 read[16], written[16];       /* per attribute number 1..16 */
	u32 creates, deletes, tests;
	u32 first_s, last_s;
	u32 touch;
};
struct omcid_asked_counts {
	u32 requests, retransmitted, mib_resets, last_reset_s;
	u32 rows_dropped, rows_evicted, classes_dropped;
	u32 by_kind[OMCID_ASK__N];
};
void omcid_asked_counts(struct omcid_asked_counts *c);
const struct omcid_asked_row *omcid_asked_row_at(u32 i);
const struct omcid_asked_cls *omcid_asked_cls_at(u32 i);
void omcid_asked_reset(void);
u32  omcid_asked_reads(u16 cls, u8 attr);
void omcid_asked_unknown_render(const struct omcid_rb_ops *rb, const char *const *attrs, u32 n);

/* omcid_accept.c's exception list (the module's own entities, the default policy keeps omcid's answer for them): ONE list, read
 * here for the `own_entity` reason */
bool omcid_accept_excepted(u16 cls);

#endif
