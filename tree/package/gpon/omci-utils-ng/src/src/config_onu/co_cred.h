/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_CRED_H
#define CO_CRED_H

#include "base/base.h"
#include "str/str.h"
#include "sha256/sha256.h"

#define CO_CRED_N       4
#define CO_CRED_SALT    32
#define CO_CRED_HDR     "omng-cred-change 1"
#define CO_CRED_REC_MAX 512            /* the record file: header + 5 lines of <= 80 bytes */
enum { CC_SERIAL, CC_PLOAM, CC_LOID, CC_LPWD };
extern const char *const co_cred_key[CO_CRED_N];     /* record / document keys: serial ploam logical_id logical_id_auth */
extern const char *const co_cred_name[CO_CRED_N];    /* in the log line: GPON serial, PLOAM password, LOID, LOID password */

/* the canonical form a value is digested in (part of the HMAC message, so two forms never collide) */
enum { CC_FORM_TEXT = 0, CC_FORM_WIRE = 1 };

/* the record (the state file): the salt and, per credential, whether a value was present and its digest */
struct co_cred_rec {
	u8 salt[CO_CRED_SALT];
	bool set[CO_CRED_N];
	u8 dig[CO_CRED_N][SHA256_LEN];
};

/* this boot's values, canonical: v[i]/n[i]/form[i] (n 0 = not set). Never stored, never printed. */
struct co_cred_in {
	const u8 *v[CO_CRED_N];
	u32 n[CO_CRED_N];
	u8 form[CO_CRED_N];
	s8 ploam_src;                      /* CC_SRC_*: where the PLOAM password came from */
	s8 vendor_default;                 /* 1 the decoded PLOAM password is the vendor default "0000000000", 0 not, -1 unknown */
};
enum { CC_SRC_NONE = 0, CC_SRC_ENV = 1, CC_SRC_DEFAULT = 2, CC_SRC_SETTINGS = 3 };

/* the outcome: booleans only (this struct is all that the log line and the document are rendered from) */
enum { CC_ST_COMPARED, CC_ST_NO_PREVIOUS, CC_ST_PREV_UNREADABLE, CC_ST_ENV_UNREADABLE, CC_ST_NO_SALT };
struct co_cred_cmp {
	u8 state;                          /* CC_ST_* */
	bool saved;                        /* this boot's record was written (or was already identical on flash) */
	s8 set[CO_CRED_N];                 /* 1 / 0, -1 unknown (env unreadable) */
	s8 was_set[CO_CRED_N];             /* the previous boot's; -1 no previous record */
	s8 changed[CO_CRED_N];             /* -1 unknown (no previous record, env unreadable) */
	s8 ploam_src;                      /* CC_SRC_*, -1 unknown */
	s8 vendor_default;                 /* -1 unknown */
};

void co_cred_digest(const u8 salt[CO_CRED_SALT], int which, u8 form, const u8 *v, u32 n, u8 out[SHA256_LEN]);
/* fill r->set / r->dig from in, with r->salt already set */
void co_cred_fill(struct co_cred_rec *r, const struct co_cred_in *in);
/* the record file <-> struct. parse: 0, or -1 when the text is not exactly a version-1 record (then treated as absent) */
int co_cred_parse(const char *text, size_t len, struct co_cred_rec *r);
void co_cred_render(const struct co_cred_rec *r, strbuf *sb);
/* prev NULL = no previous record (state CC_ST_NO_PREVIOUS, or the caller sets PREV_UNREADABLE after); digests compared in
 * constant time. saved is the caller's. */
void co_cred_compare(const struct co_cred_rec *prev, const struct co_cred_rec *cur, const struct co_cred_in *in,
		     struct co_cred_cmp *out);
/* the outcome when nothing could be compared (state ENV_UNREADABLE / NO_SALT): every field unknown */
void co_cred_unknown(struct co_cred_cmp *out, u8 state);
/* the ONE syslog line (no value, no digest) and the document's section object {…} */
void co_cred_line(const struct co_cred_cmp *c, strbuf *sb);
void co_cred_section(const struct co_cred_cmp *c, strbuf *sb);

/* GPON serial canonical form: "VVVVxxxxxxxx" (4 printable characters + 8 hex digits: what `sfp_i2c -g` writes and onu.sh
 * registers) or 16 hex digits (gpon.onu.nSerial's other notation) -> the 8 bytes on the wire (form WIRE, returns 8); anything
 * else is digested as its text (returns -1, the caller uses the text with form TEXT). */
int co_cred_serial_wire(const char *s, u8 out[8]);
/* the PLOAM password vendor default: the 10 DECODED bytes are ASCII "0000000000" (decode it, never a byte-is-zero
 * test: ten 0x00 bytes are NOT the default) */
bool co_cred_ploam_is_default(const u8 b[10]);

#if defined(__mips__)
/* co_cred_sys.c: the check itself, once per boot (marker /var/run/omci-ng/cred_change.boot). 0 = compared (or already this
 * boot); 1 = nothing compared (env unreadable, no salt) or this boot's record not saved. Logs one line, writes
 * /var/run/omci-ng/cred_change.json and, when it changed, /etc/omci-ng/cred_change.state (0600). */
int co_cred_boot_check(void);
#endif

#endif
