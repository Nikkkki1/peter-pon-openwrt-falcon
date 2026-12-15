/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef PF_H
#define PF_H

#include "base/base.h"
#include "str/str.h"
#include "json/json.h"

#define PF_LOCAL_MAX 4u                /* local profiles installed at most */
#define PF_DEVICE_MAX (448u * 1024u)
#define PF_FILE_MAX (480u * 1024u)     /* an export document, at most: PF_DEVICE_MAX + 32 KiB (the device + the rest: based_on,
                                          changes, line, verdict, the provenance texts the import leaves out; pf_doc.c asserts) */
#define PF_NAME_MAX 40u                /* x_ + 1..38 of [a-z0-9_] */
#define PF_TEXT_MAX 40u                /* the owner's operator text */

/* ------------------------------------------------------------------------------------------------------------- the scan */
#define PF_NEEDLE_MIN 6u               /* a value shorter than this is reported as not scannable, never searched */
#define PF_NEEDLE_BYTES 64u
#define PF_NEEDLE_N 128u
enum pf_vkind {
	PF_V_TEXT,                     /* the value as typed (a LOID, a LOID password, the A0h serial) */
	PF_V_SERIAL,                   /* a GPON serial: its text, its 8-hex tail and its 8 bytes */
	PF_V_SECRET,                   /* a password: hex in any notation is decoded to its bytes (env nPassword), else its text */
	PF_V_MAC,                      /* a MAC in any notation: its 6 bytes, and its EUI-64 interface id */
	PF_V_ADDR,                     /* an address, as text */
};
/* text: printable, searched as text; word: text of ordinary text's shape — letters only or digits only — searched, in a member
 * the owner does not write, as a whole token of its exact bytes (pf_scan.c "THE ORDINARY-WORD RULE") */
struct pf_needle { const char *name; u8 b[PF_NEEDLE_BYTES]; u32 n; bool text, word; };
struct pf_skip { const char *name; const char *why; };
struct pf_needles {
	struct pf_needle nd[PF_NEEDLE_N];
	u32 n;
	struct pf_skip sk[PF_NEEDLE_N];
	u32 nsk;
};
void pf_needles_init(struct pf_needles *s);
/* one value of this unit (name: plain words, e.g. "the GPON serial") -> its needles; a value too short, or one byte repeated (the
 * vendor default PLOAM password), becomes a pf_skip — said, never silently dropped. The name is kept by pointer (a literal). */
void pf_needle_add(struct pf_needles *s, const char *name, enum pf_vkind kind, const char *value);
void pf_needle_add_bytes(struct pf_needles *s, const char *name, const u8 *b, u32 n);

/* a hit: where (a document path, e.g. "model.cells.257.1.text"; a template: "device.mib_text line 23"; a document inside a
 * string: "model.mib_rows_text.texts.provisional line 4"), why (plain words naming WHAT was found, never the value) and what the
 * owner can do (plain words) */
struct pf_hit { char field[192]; const char *what, *advice; };
/* the scan of a JSON text: every key and every string value (decoded: pf_scan.c "THE VIEWS") by its path — a string that is
 * itself a JSON document walked as one —, then the raw bytes. The shapes are applied to the strings. true = clean; false =
 * *hit says where */
bool pf_scan_json(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit);
/* the scan of a text that is no JSON (a template file): its lines; field = the name shown */
bool pf_scan_text(const struct pf_needles *s, const char *field, const char *text, u32 n, struct pf_hit *hit);
/* THE ONE READING OF A FILE (export, `scan FILE` and import alike): a text that is exactly one JSON object or array by RFC 8259,
 * nested at most 32 deep (lib/json jv_strict), is scanned as a document (pf_scan_json); any other text as a text (pf_scan_text:
 * a template's views and its JSON-escape view) */
bool pf_scan_file(const struct pf_needles *s, const char *text, u32 n, struct pf_hit *hit);
/* the shape detectors alone over one string: the plain words of what it looks like, else NULL */
const char *pf_shape(const u8 *b, u32 n);

/* ------------------------------------------------------------------------------------------------------------ the writer */
bool pf_device_key_ok(const char *key, u32 n);
/* a provenance text the loader ignores (about, note, src, <field>_src): never written, at any depth */
bool pf_is_text_key(const char *key, u32 n);

struct pf_export_in {
	struct jv answer;              /* omcid's profile_export answer: {device, model, based_on, changes} */
	const char *op, *country;      /* the owner's two texts (NULL = none), already checked: pf_operator_ok / pf_country_ok */
	struct jv omcid;               /* omcid.json (n 0 = absent): the OLT's identity, the PLOAM state */
	struct jv stats;               /* omci_stats.json: the MIB uploads and resets */
	struct jv svc;                 /* service_map.json: the services and whether each reaches the router */
	u64 now_ms;                    /* CLOCK_MONOTONIC, the clock of those documents */
	const char *made_with;         /* the image's revision (NULL = unknown) */
};
/* the export document (one line of JSON) into out; 0, or -1 and why (plain words) — an answer that is not one the writer can
 * read whole is refused, never written in part */
int pf_export_write(const struct pf_export_in *in, strbuf *out, char *why, u32 cap);
bool pf_operator_ok(const char *s);    /* 1..40 bytes of letters, digits, blanks and . , - & ( ) ' / + */
bool pf_country_ok(const char *s);     /* two capital letters */

/* ------------------------------------------------------------------------------------------------------------ the import */
struct pf_imp {
	char name[PF_NAME_MAX + 1];     /* x_<slug> */
	struct jv device, model, based_on;   /* spans of the export's text (library format 4: the device's entry and its model):
					      * the plan's base is based_on's name */
	bool own_template;              /* the model carries its own template (mib_text) */
	u32 dropped_texts;              /* provenance texts left out of the installed file */
};
/* an export document -> the local profile's ONE file dev (the installed device file {"format":4,"device":{…},"model":{…}},
 * its template and rows inline as the export carried them). 0, or -1 and why */
int pf_import_read(const char *text, u32 n, struct pf_imp *imp, strbuf *dev, char *why, u32 cap);

int pf_plan(const struct pf_imp *imp, struct jv ans, strbuf *out, char *why, u32 cap);

/* a local profile's name: x_ and 1..38 of [a-z0-9_] */
bool pf_name_ok(const char *s);

#endif
