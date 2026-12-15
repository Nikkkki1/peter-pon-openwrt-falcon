/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef QH_H
#define QH_H

#include "base/base.h"
#include "str/str.h"

#define QH_VERSION "1"
#define QH_TCONTS 32u          /* ONU_GPE_MAX_TCONT: gpe_tcont_get refuses idx >= 32 (-5) */
#define QH_GEM_IDS 4096u       /* ONU_GPE_MAX_GEM_PORT_ID: gpegpg refuses id >= 4096 */
#define QH_QUEUES 256u
#define QH_SCHEDULERS 128u     /* ONU_GPE_MAX_SCHEDULER */
#define QH_SHAPERS 256u        /* ONU_GPE_MAX_SHAPER */
#define QH_METERS 512u         /* ONU_GPE_MAX_TBM: meters are PAIRS, even indices 0..510 */
#define QH_EPORTS 72u          /* ONU_GPE_MAX_EGRESS_PORT */
#define QH_ALLOC_NONE 255u
#define QH_TBL_DS_GEM 25u
#define QH_TBL_US_GEM 33u      /* ONU_GPE_US_GEM_PORT_TABLE: 256 rows x 64 bits (row 33) */
#define QH_GPIX 256u           /* rows of both tables = GEM port indices (gpix) */
#define QH_SBINS 1024u         /* scheduler inputs: 128 schedulers x 8 */
#define QH_PATH_MAX 9u         /* a queue's scheduler path: at most 9 levels (the TMU walk's own bound, lvl < 8 + the leaf) */
#define QH_SCHED_NONE 255u     /* gpe_scheduler_get's connected_scheduler_index / port_idx for "none" */
#define QH_MAX_ERRORS 16u
#define QH_REPLY_CAP 16384u     /* = GPON_CLI_BUF (the driver helper's reply buffer; qos_hw.c asserts it) */
#ifdef NGD_SANDBOX
#define QH_US_PAUSE_VIEW "./proc/driver/onu/us_pause"
#else
#define QH_US_PAUSE_VIEW "/proc/driver/onu/us_pause"
#endif

struct qh_verb { const char *verb; const char *cls; };
extern const struct qh_verb qh_verbs[];
extern const u32 qh_verbs_n;
bool qh_verb_ok(const char *verb);
/* "<verb> <arg>" into buf: its length, or -1 = refused (a verb not in qh_verbs[], `gpetr`, or no room) */
int qh_cmd(char *buf, u32 cap, const char *verb, u32 arg);
/* "gpetr <table> <row>": its length, or -1 = refused (a table other than 25 / 33, a row >= 256, or no room) */
int qh_cmd_tr(char *buf, u32 cap, u32 table, u32 row);
/* "gpetcg 0 <queue>" (counter type 0 = an egress queue; the only form sent): its length, or -1 = refused (a queue >= 256, or no
 * room). qh_cmd refuses `gpetcg`: its first argument is fixed here */
int qh_cmd_qd(char *buf, u32 cap, u32 queue);

/* the CLI transport: one command, its reply (NUL-terminated) in reply[cap]. Returns the reply length, -EIO when the
 * driver refused the command (no reply text), or another -errno = the transport failed (the walk stops there). */
typedef long (*qh_call_fn)(void *ctx, const char *cmd, char *reply, u32 cap);

struct qh_io {
	qh_call_fn call;
	void *ctx;
	char *reply;                 /* QH_REPLY_CAP bytes: the driver helper's requirement */
	u32 cap;
	u64 (*now_ms)(void);         /* cost_ms; NULL = 0 */
	/* mod_onu's upstream pause view (QH_US_PAUSE_VIEW) into buf[cap], NUL-terminated: its length, or < 0 = none; NULL = none */
	long (*read_view)(void *ctx, char *buf, u32 cap);
	/* results of the walk */
	u32 calls;                   /* commands sent */
	bool dead;                   /* the transport failed: every later object is missing (errors says so) */
	u32 nerr;
	char err[QH_MAX_ERRORS][40];
};

struct qh_opts {
	u32 gem_id_end;              /* walk GEM port IDs 0..gem_id_end-1 (QH_GEM_IDS = all; 0 = skip the walk) */
	const u16 *gem_ids;          /* or exactly these IDs (n_gem_ids > 0) */
	u32 n_gem_ids;
	bool drops_only;             /* qos_hw --drops: only the walk that finds the queues and their direction (T-CONTs, queues,
	                                each queue's discards); the section holds `queues` reduced to {idx, dir, dropped} of the
	                                queues whose discards are not all zero (or could not be read), `drops`, calls, errors,
	                                cost_ms */
};

/* The reply's first ` <field>=` unsigned integer (decimal / 0x hex; "-" refused), at the start or after white space. */
bool qh_field(const char *reply, const char *field, u32 *v);
/* errorcode= of a reply (signed); false if absent */
bool qh_errorcode(const char *reply, s32 *v);
/* `gpetr`'s "data=" words: exactly n 8-digit hex words (then only white space), in the order PRINTED — the driver prints the row
 * REVERSED (gpe_table_raw_swap), so printed[k] = data[n-1-k]. false = anything else. */
bool qh_words(const char *reply, u32 *w, u32 n);
/* the reply's ` <field>="a b c d"`: exactly n unsigned decimal numbers between the quotes. false = anything else */
bool qh_list(const char *reply, const char *field, u32 *v, u32 n);

void qh_note(struct qh_io *io, const char *kind, const char *verb);
int qh_xchg(struct qh_io *io, const char *cmd, const char *verb);

/* the front end qos_hw and vlan_hw share (qh_main.c): the options --gem-ids / --gem-max / --help, /dev/onu0 opened in process,
 * the omci-ng/1 envelope around t->collect's section, the document on stdout. Exit: 0 printed · 2 a usage error or no ONU
 * device (the document says no_device) · 3 the document did not fit in t->out / was not written */
struct qh_tool {
	const char *name;           /* "qos_hw": the tool, the section's member and the messages' prefix */
	const char *version;        /* the envelope's version */
	const char *what;           /* the usage's second line */
	const char *empty;          /* the section when /dev/onu0 cannot be opened */
	char *out;                  /* the document buffer */
	u32 out_cap;
	void (*collect)(struct qh_io *io, strbuf *sb, const struct qh_opts *o);
	const char *empty_drops;    /* --drops' section when /dev/onu0 cannot be opened; NULL = the tool has no --drops */
};
int qh_main(const struct qh_tool *t, int argc, char **argv);

/* The walk: appends the qos_hw SECTION ({"tconts":[…],…,"drops":{…},"calls":N,"errors":[…],"cost_ms":N}) to sb. Each queue
 * carries "dir" (up = on a valid T-CONT's egress port, down = on a LAN port's — the router's on this module; null otherwise:
 * ngd_qd_dir) and "dropped" {unassigned, green, yellow, red}: its discards per colour (null when the read failed). "drops" sums
 * them per direction: {up, down} each {queues, unread, total, busiest {queue, dropped} | null} — busiest = the queue with the most
 * discards (the lowest index on a tie), null when none dropped. "us_pause" (both forms, after "drops"): mod_onu's upstream pause
 * from its view /proc/driver/onu/us_pause — {mode, in_force, why, link, partner_pause, partner_asym (the router's two
 * pause bits, null without a page), flow_mac, assert_used, release_used, used_now}, null when the view cannot be read or is not
 * version 1 (qh_us_pause); the upstream queues' discards are `drops.up`. With o->drops_only the section is the compact
 * form (qh_opts). */
/* the "us_pause" member's value from the view's text (NULL = none): the object, or null */
void qh_us_pause(strbuf *sb, const char *view);
void qh_collect(struct qh_io *io, strbuf *sb, const struct qh_opts *o);

#endif
