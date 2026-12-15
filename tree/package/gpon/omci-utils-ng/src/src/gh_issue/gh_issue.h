/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GH_ISSUE_H
#define GH_ISSUE_H

#include "base/base.h"
#include "str/str.h"
#include "json/json.h"

/* the two hosts — fixed: the token goes ONLY to GH_API over https (never github.com, never a redirect target) */
#define GH_WEB "github.com"
#define GH_API "api.github.com"
#define GH_VERIFY_PREFIX "https://github.com/"
#define GH_SCOPES "public_repo gist"
#define GH_CONSENT_TEXT "this posts a public issue on the project's GitHub page under the owner's GitHub login, with a secret gist " \
	"that anyone with its link can read (the module's report without personal data and the details sent with it): it cannot " \
	"be taken back from the module, only deleted on GitHub"

#define GH_CONSENT_TEXT_WORKS "this posts ONE public issue on the project's GitHub page under the owner's GitHub login, and nothing " \
	"else: its text is the module's model report shown before sending (the model and its build, the OLT's maker as the module " \
	"reads it, the services delivered, the hours in service, the OLT's request counts) — no gist, no file, no " \
	"serial number, password or address; it cannot be taken back from the module, only deleted on GitHub"
#define GH_CONSENT_TEXT_DATA "this posts a public issue on the project's GitHub page under the owner's GitHub login, with a secret " \
	"gist that anyone with its link can read: the original ONT's session as the module exported it without personal data " \
	"(serial numbers, passwords and addresses blanked) and / or a sealed block, which anyone with the link can download but " \
	"only the project can open; it cannot be taken back from the module, only deleted on GitHub"
/* the sentence for a kind (bug / suggestion / feature: GH_CONSENT_TEXT), NULL for an unknown one */
const char *gh_consent_text(const char *kind);

/* exit codes (cli_convention: a non-zero code says why on stderr; the JSON on stdout says it too) */
enum {
	GH_OK = 0,
	GH_USAGE = 2,
	GH_CONSENT = 3,      /* submit without the owner's consent (consent:true) */
	GH_NO_LOGIN = 4,     /* no token, or GitHub no longer accepts it (forgotten) */
	GH_UNREACHABLE = 5,  /* the module cannot reach GitHub (route, DNS, TCP, TLS, certificate, clock, timeout) */
	GH_FAILED = 6        /* GitHub refused, an answer that is not GitHub's, or a local failure */
};

/* ---- gh_pure.c ---- */
void gh_b64(strbuf *sb, const u8 *p, u32 n);            /* standard base64 with padding */
u32 gh_b64_len(u32 n);
void gh_urlenc(strbuf *sb, const char *s, u32 n);       /* application/x-www-form-urlencoded / query value (RFC 3986 unreserved kept) */
/* one line of plain text: control bytes become spaces; past max bytes cut on a UTF-8 boundary, with "..." */
void gh_line(strbuf *sb, const char *s, u32 max);
/* a paragraph: CR / CR LF become LF, other control bytes (but TAB) are dropped; past max bytes cut on a UTF-8 boundary */
void gh_text(strbuf *sb, const char *s, u32 max);
bool gh_token_ok(const char *t);                        /* the shape of an OAuth token: 20-255 of [A-Za-z0-9_] */
bool gh_user_code_ok(const char *c);                    /* 4-16 of [A-Z0-9-] */
bool gh_verify_uri_ok(const char *u);                   /* https://github.com/<path of [A-Za-z0-9/_.-]> */
bool gh_repo_ok(const char *r);                         /* OWNER/REPO of [A-Za-z0-9_.-] */
bool gh_repo_from_url(const char *url, char *out, u32 cap);   /* https://github.com/OWNER/REPO[/] -> OWNER/REPO */
bool gh_scopes_ok(const char *granted);                 /* "gist,public_repo" (any order, comma or space separated) holds both */

/* what the owner sends: the input document (rpcd / agent) */
#define GH_MODEL_REPORT_MAX (48u * 1024u)   /* the model_works document (it is the issue's body: GitHub takes 65,536 characters) */
struct gh_input {
	char kind[16];
	char comment[8192];
	char country[64], isp[96], ont[96], olt_maker[64];
	bool consent, report, report_set, no_pack;
	char extra_name[64];
	char extra[48 * 1024];
	/* the model reports */
	char device[64];                /* the model's device name (the label model:<device>) */
	char original[12];              /* model_works: the owner's answer original_is_model — yes | no | unknown ("": not given) */
	char model_report[GH_MODEL_REPORT_MAX];   /* model_works: `omng agent model_report --json`'s document, as JSON text */
	u32 model_report_n;             /* 0 = not in the input (gh_issue asks omng for it) */
	char session[256];              /* model_data: the foreign session the unit scrubbed (`gh_issue foreign done`) */
	char sealed[256];               /* model_data: a sealed block (`gh_issue seal`) */
};
/* the input document {kind, comment, details{country,isp,ont,olt_maker}, consent, report, no_pack, extra{name,text}} — and
 * for the model reports {kind:"model_works", model_report:{…}, device?, original_is_model?} / {kind:"model_data", device,
 * session?:PATH, sealed?:PATH} (at least one of the two): NULL, or what is wrong with it (a sentence) */
const char *gh_input_parse(const char *doc, u32 n, struct gh_input *in);
bool gh_model_kind(const struct gh_input *in);                  /* model_works or model_data */
bool gh_device_ok(const char *d);                              /* a device name: 1-48 of [A-Za-z0-9_.-], not starting with '.' */
/* the issue's labels as JSON array members (no brackets): bug / enhancement; model-works / model-data and model:<device> */
void gh_labels(strbuf *sb, const struct gh_input *in);
/* model_works' first sentence, composed from the document (the issue body leads with it; the dry run shows the same): "<model
 * label> works on this line: N services delivered, H hours in service. The operator's own ONT is this model: yes / no / unknown."
 * N = the `services` members whose delivered is "yes", H = line.hours_o5 (0 when absent) — the report form's summary line */
void gh_works_sentence(strbuf *sb, const struct gh_input *in);

/* the module as the issue names it */
struct gh_module { char rev[64], built[64], board[96], repo[128]; };

/* the issue's title and body (markdown) as the module posts them; the browser way's body is gh_fallback_url's */
void gh_issue_title(strbuf *sb, const struct gh_input *in, const struct gh_module *m);
void gh_issue_body(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const char *gist_url);
/* the gist's README.md and details.json (the line details, the report's size / digest, the parts) */
/* says: the archive's own archive_personal_data value (omng_report.h; have = it said "masked") */
struct gh_report { bool have, fresh; long bytes; char sha256[65]; u32 parts; long index_bytes; char says[48]; char note[240]; };
void gh_gist_readme(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_report *r);
void gh_gist_details(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_report *r);
void gh_details_text(strbuf *sb, const struct gh_input *in);   /* the line details as plain lines ("" when none given) */
bool gh_details_any(const struct gh_input *in);

#define GH_F_README  "README.md"
#define GH_F_DETAILS "details.json"
#define GH_F_INDEX   "INDEX.txt"
#define GH_F_REPORT  "pon_report.tgz.b64"           /* one part; more parts: pon_report.tgz.b64.000, .001, ... */
#define GH_PART_RAW  (675u * 1000u)                  /* raw bytes per part: 900,000 base64 characters (< GitHub's 1 MB per file) */
#define GH_REPORT_MAX (4u * 1024u * 1024u)           /* the largest report put into a gist */

/* the model_data gist's files and their bound (a gist file the API returns whole: GH_PART_RAW's rule) */
#define GH_F_SESSION "foreign_session.txt"          /* the original ONT's session as the logger exported it without personal data */
#define GH_F_SEALED  "sealed.txt"                   /* a sealed block (only the project can open it) */
#define GH_FILE_TEXT_MAX (900u * 1000u)              /* the largest text file put into a gist (characters) */
/* the gist of a model_data report: README.md and details.json; s / x = the session's and the sealed block's size and digest
 * (bytes < 0: not sent) */
struct gh_part { long bytes; char sha256[65]; };
void gh_md_readme(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_part *s, const struct gh_part *x);
void gh_md_details(strbuf *sb, const struct gh_input *in, const struct gh_module *m, const struct gh_part *s, const struct gh_part *x);

#define GH_SEAL_MAGIC   "MA5671A-SEALED-1"
#define GH_SEAL_INFO    "MA5671A-SEALED-1 AES-256-GCM key"
#define GH_SEAL_VERSION 1u
#define GH_SEAL_POINT   65u                          /* an uncompressed P-256 point */
#define GH_SEAL_NONCE   12u
#define GH_SEAL_TAG     16u
#define GH_SEAL_TEXT_MAX GH_FILE_TEXT_MAX            /* the sealed text: one gist file */
#define GH_SEAL_IN_MAX  (2u * 1024u * 1024u)         /* the input read into RAM (64 MB unit; the output bound decides the rest) */
/* seal in[0..n) to key_pem (NULL = the project's key): 0 and *text (malloc()ed) / *tlen, or -errno and why */
int gh_seal(const u8 *in, u32 n, const char *key_pem, char **text, u32 *tlen, char *why, u32 cap);
u64 gh_seal_text_len(u32 blob);                      /* the text's length for a BLOB of that many bytes */
bool gh_sealed_ok(const char *t, u32 n);             /* the text of a sealed block: the first line, then base64 lines only */

/* THE FOREIGN SESSION's frames — one OMCI baseline message of 44-48 bytes as hex (88-96 hex digits, either
 * case): its bytes in m (48), its length in *len; false = not such a message (a device id other than 0x0A, an odd or a wrong
 * count, a non-hex character) */
#define GH_FOREIGN_FRAMES_MAX 4096u                  /* frames one session holds (gh_issue.c FOREIGN BOUNDS) */
#define GH_FOREIGN_CHUNK_MAX  256u                   /* frames one foreign_put carries */
/* the exported session's text, at most: the own-values search's bound (src/profile/pf.h PF_FILE_MAX: the scan reads no more — a
 * longer text could not be searched whole, so it never leaves); ~1,900 messages of omci_trace's text */
#define GH_SESSION_TEXT_MAX   (480u * 1024u)
bool gh_frame_parse(const char *hex, u8 m[48], u32 *len);
/* its direction when the extractor could not tell: 0 OLT -> ONU (a request: AR without AK), 1 ONU -> OLT (an answer: AK; an
 * autonomous message: neither) */
u32 gh_frame_dir(const u8 *m);

/* THE BROWSER WAY: https://github.com/<repo>/issues/new?title=..&body=.. no longer than GH_URL_MAX, everything filled in. A body
 * that does not fit goes with its big part (the comment, model_works' document) replaced by a line saying "paste it here", and that
 * part in *paste (the page copies it as the owner opens the address); paste->len unchanged = it all fits. false = no address fits.
 * hand: a gist the module posted already (the body links it), or the file the owner attaches (the body names it) */
#define GH_URL_MAX 6000u
struct gh_hand {
	const char *gist_url;           /* a secret gist the module posted for these words (its link), or NULL */
	const char *file;               /* the file the owner drags into the issue (its name), or NULL */
	bool details;                   /* that file holds the line details */
};
bool gh_fallback_url(strbuf *sb, strbuf *paste, const struct gh_input *in, const struct gh_module *m, const struct gh_hand *h);

/* ---- gh_net.c ---- */
struct gh_resp {
	int status;                      /* the HTTP status; 0 = no answer */
	char *body;                      /* the answer, NUL-terminated (the caller's buffer) */
	u32 cap, len;
	bool trunc;
	int stage;                       /* GH_ST_* where it failed (GH_ST_NONE when an answer came) */
	char why[240];                   /* the failure in plain words */
};
enum { GH_ST_NONE, GH_ST_ROUTE, GH_ST_DNS, GH_ST_CONNECT, GH_ST_TLS, GH_ST_CERT, GH_ST_CLOCK, GH_ST_HTTP, GH_ST_TIMEOUT };
const char *gh_stage_name(int st);
/* a request body: NULL = none; else pieces written in order (each piece: a buffer, or base64 of a file's [off, off+len)) */
struct gh_piece { const char *p; u32 n; int fd; s64 off; u32 len; };
struct gh_body { struct gh_piece *pc; u32 n; };
/* method + https://host path; token NULL = no Authorization (only GH_API ever gets one); form = the body is a URL-encoded form
 * (else JSON); 0 = an HTTP answer arrived (any status), -1 = none (r->stage / r->why say why) */
int gh_https(const char *method, const char *host, const char *path, const char *token, bool form, const struct gh_body *b,
	     struct gh_resp *r, u32 timeout_ms);
/* the reachability check of the hosts the module's own way uses: a default route, then github.com (the sign-in: HEAD /) and
 * api.github.com (the post: GET /), each resolved, TCP + TLS with the pinned roots, answered */
int gh_reachable(struct gh_resp *r, u32 timeout_ms);
const char *gh_root(void);                               /* $OMNG_GH_ROOT (the tests' sandbox) or "" */
const char *gh_p(const char *rel);                       /* root + rel (a ring of 8) */

#endif
