/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_CONFIG_H
#define OMCID_CONFIG_H

#include "base/base.h"
#include "str/str.h"
#include "sysglue/omcid_rb.h"
#include "omcid_svc.h"          /* struct omcid_intent */
#include "../common/gpon_keys.h"   /* GK_MIB_FILE_MAX (mib_uci) */
#include "omcid_profile.h"      /* struct omcid_profile, the resolved profile (R0: part of struct omcid_cfg) */
struct omcid_library;            /* omcid_library.h */

#define OMCID_CFG_MIBS        "/etc/mibs/"
#define OMCID_CFG_AUTO_PPTP   "data_1g_8q_us1280_ds512.ini"   /* omcid.sh Phase 1: the auto template, uni_type not veip */
#define OMCID_CFG_AUTO_VEIP   "data_1v_8q.ini"                /* omcid.sh Phase 1: uni_type veip */
#define OMCID_CFG_STOCK_VER   "CC4.A"                         /* omcid.sh STOCK_ONT_VER: 7b.3 runs only for another version */
#define OMCID_CFG_LOG_FILE    "/tmp/log/omcid_debug"          /* omcid.sh Phase 7: -l without omci_log_to_console */
#define OMCID_CFG_LOG_CONSOLE "/dev/console"

/* where a value came from (the status document's "source") */
enum omcid_src { OMCID_SRC_DEFAULT = 0, OMCID_SRC_AUTO, OMCID_SRC_UCI, OMCID_SRC_ARGV,
                 OMCID_SRC_PERSONA,     /* the base's (the device in force: its template, its IOP mask) */
                 OMCID_SRC_LINE };
enum { OMCID_LEARN_NONE = 0, OMCID_LEARN_IN_FORCE, OMCID_LEARN_OTHER_MODEL, OMCID_LEARN_OWNER, OMCID_LEARN_REFUSED };
const char *omcid_learn_state_name(u8 st);

#define OMCID_LOG_LEVEL_MAX     4
#define OMCID_LOG_LEVEL_DEFAULT 3
/* a level THE validator takes (a decimal number 0..OMCID_LOG_LEVEL_MAX), blanks around it ignored (omcid.sh's `echo $v`): the
 * level, else -1 */
int omcid_log_level_parse(const char *s);
const char *omcid_src_name(u8 src);

/* the command-line keys omcid_opts_parse saw (struct omcid_opts.given) */
#define OMCID_OPT_P  0x01u
#define OMCID_OPT_O  0x02u
#define OMCID_OPT_I  0x04u
#define OMCID_OPT_G  0x08u
#define OMCID_OPT_D  0x10u
#define OMCID_OPT_L  0x20u

enum { OMCID_ME6_OFF = 0, OMCID_ME6_VERSION = 1, OMCID_ME6_ALL = 2 };
void omcid_card_preset(u32 word, u8 *card);
u32 omcid_card_word(const u8 *card);
struct me_class;
struct omcid_ident;
u16 omcid_card_lay(const struct omcid_ident *id, u16 cls, const struct me_class *k, u8 *data);
enum { OMCID_ID_EEPROM = 0, OMCID_ID_CONFIG = 1, OMCID_ID_REFUSED = 2 };   /* vendor / equipment id: where they come from */
#define OMCID_UNIT_MAX 48u   /* gpon.onu.unit_cell's most items (gpon_keys.h: its row's hi) */
struct omcid_ident {
	bool on;
	u8   vendor_src, equip_src;   /* OMCID_ID_EEPROM / _CONFIG / _REFUSED (configured but not writable: the EEPROM's) */
	u8   vendor[4];               /* _CONFIG: ONU-G attr 1, ME 6 attr 5 */
	bool pad_space;               /* ident_pad in force is 'space' (R3: the owner's option, else the base's, else nul) */
	bool equip_pad;               /* ident_pad 'space' over the equipment id (wins over equip_src) */
	u8   equip[20];               /* _CONFIG or equip_pad: ONU2-G attr 1 */
	bool version_set;             /* ONU-G attr 2 */
	u8   version[14];
	int  tm;                      /* ONU-G attr 4 as presented: -1 = the template's */
	bool tm_owner;
	int  product;                 /* ONU2-G attr 3 (the vendor product code) laid by the cell loop: the cell in force,
				       * -1 = none (the MIB's own: a text's filler 0, a module template's value) */
	int  omcc;                    /* ONU2-G attr 2 as PRESENTED (the model's, else the family's): -1 = the -o version
				       * omcid runs */
	u8   card_src[6];
	u8   card_word;
	u16  card_laid;
	u8   card_val[6][20];
	bool sw_set[2];               /* ME 7 attr 1 per instance, as presented */
	u8   sw[2][14];
	u8   cred_src[2];             /* the LOID pair [0 LOID, 1 LOID password]: OMCID_CRED_* */
	char cred[2][25];             /* OMCID_CRED_CONFIG: the text the inits take in place of the env's (24 / 12 bytes) */
	u8   unit_n, unit_refused;
	struct gk_ucell unit[OMCID_UNIT_MAX];
};
enum { OMCID_CRED_ENV = 0, OMCID_CRED_CONFIG = 1, OMCID_CRED_REFUSED = 2 };   /* the LOID pair: where it comes from */
/* THE TEXT IN FORCE of a label value of a resolved configuration (which = OMCID_PL_*, omcid_persona.h) — the
 * unit's option when it is set and taken (*from OMCID_BY_UNIT), else the model's cell (_MODEL), else NULL: the module's
 * own source (_MODULE). from may be NULL */
struct omcid_cfg;
const char *omcid_cfg_label_text(const struct omcid_cfg *c, u32 which, u8 *from);
struct omcid_profile;
struct omcid_cell;
extern const u8 OMCID_PL_LEN[];
bool omcid_cfg_pad_space(const struct omcid_profile *pr);
int omcid_cfg_label_row(const char *id);
bool omcid_cfg_label_space(const struct omcid_profile *pr, u32 which);
bool omcid_cfg_label_picture(const struct omcid_profile *pr, const struct omcid_cell *x);
void omcid_cfg_label_lay(const struct omcid_profile *pr, u32 which, const u8 *b, u32 n, u8 *out);
const u8 *omcid_cfg_label_bytes(const struct omcid_profile *pr, int w, const struct omcid_cell *x, const u8 *b, u32 *n, u8 *out);
void omcid_ident_lay(const u8 *b, u32 n, u32 size, bool space, u8 *out);
struct omcid_profile;
void omcid_cfg_cell_loop(struct omcid_profile *pr, const struct omcid_cfg *c, u32 given);
/* ... and of the software version ME 7 instance img (0 | 1) presents: in each layer image 1 takes image 0's unless it has
 * its own — the owner's omcid_version2, else omcid_version; else the base's sw_version2, else sw_version. NULL = the
 * module's own (the boot loader's imageN_version), or the base's ME 7 picture (sw_images: *from _DEVICE then) */
const char *omcid_cfg_sw_text(const struct omcid_cfg *c, u32 img, u8 *from);
void omcid_ident_set(const struct omcid_ident *id);
const struct omcid_ident *omcid_ident_get(void);
bool omcid_ident_cred(const struct omcid_ident *id, const char *name, char *out, u32 cap);
bool omcid_ident_cred_read(const char *name, char *out, u32 cap);
typedef void (*omcid_ident_cred_seen_fn)(const char *name, const char *value);
void omcid_ident_cred_observe(omcid_ident_cred_seen_fn fn);

#define OMCID_XF_EDIT_MAX 96u
#define OMCID_XF_EDIT_MOVE  1u   /* an instance id moved: from -> to */
#define OMCID_XF_EDIT_VALUE 2u   /* an attribute's bytes (structure: 277/6, 329/4) */
#define OMCID_XF_EDIT_IDENT 3u
#define OMCID_XF_EDIT_ADD   4u   /* an instance the stage ADDED (ip_hosts: ME 134); `to` = its id */
#define OMCID_IP_HOSTS_MAX 10u
struct omcid_xf_edit {
	u8  kind, attr, len;
	u16 cls, from, to;          /* to = the instance after the stage (VALUE / IDENT: the instance the bytes are in) */
	u8  bytes[20];
};
struct omcid_mib_xform {
	bool active;                 /* any transform configured */
	int  slot;                   /* -1 = no slot move, else 0..255 */
	bool prx126;
	u8   ip_hosts;               /* the ME 134 instances wanted in all, 2..OMCID_IP_HOSTS_MAX; 0 = none added */
	bool ident;                  /* the identity below has something for the template */
	const struct omcid_ident *id;   /* the configuration's identity (NULL: none) — set by omcid_cfg_resolve / _copy */
	/* the log of the last load (rebuilt by every template load) */
	u32  builds;
	u32  nedit;
	bool edit_trunc;
	bool ip_hosts_no_base;       /* ip_hosts asked for, but the MIB shows the OLT no IP host of the module's: none added */
	struct omcid_xf_edit edit[OMCID_XF_EDIT_MAX];
};

/* ---------------------------------------------------------------------------- the inputs */
struct omcid_cfg_io {
	void *user;
	/* `uci -q get <path>`: >= 0 = the value's full length (a list joined by one space; >= cap: out holds it cut to cap - 1),
	 * < 0 = no such option */
	long (*uci_get)(void *user, const char *path, char *out, u32 cap);
	/* one U-Boot variable (fw_printenv <name>): 0 = a value in out, anything else = unset / unreadable */
	int  (*env_get)(void *user, const char *name, char *out, u32 cap);
	/* `[ -f path ]`: a regular file (symlinks followed) */
	bool (*is_file)(void *user, const char *path);
	/* the device netifd reports for interface lct (`ubus call network.interface.lct status`: "device"): 0 = one in out;
	 * anything else (no netifd, no such interface, no answer in time; NULL hook: the tests, mibdump) = none — Phase 4 then reads
	 * netifd's rule over the configuration (gk_lct_device) */
	int  (*lct_netifd)(void *user, char *out, u32 cap);
	/* the command line's -o as the caller's parse holds it (0 when not given; read where `given` holds
	 * OMCID_OPT_O or OMCID_OPT_P) — THE RUN where the command line names it (omcid_cfg_omcc_run) */
	u32  omcc_argv;
};

/* ---------------------------------------------------------------------------- the resolved configuration */
#define OMCID_CFG_ARGV_MAX 14
/* the text of one list of the custom profile (its `list class` / `attr` / `answer` / `policy` / `fact`: the items joined by one
 * space) — the longest valid one is 32 answers of 31 characters */
#define OMCID_CFG_ROWS_TEXT 1088u
/* the text of the custom profile's `list cell`: its most items at the longest an item may be, joined by one space
 * (gpon_keys.h: 32 x GK_PCELL_ITEM_MAX + 31) */
#define OMCID_CFG_CELL_TEXT 4096u
#define OMCID_OMCC_DEFAULT_TEXT "160"   /* -o when gpon.onu.omcc_version is absent or refused (omcid.sh's Phase 3 default) */
struct omcid_cfg {
	bool from_uci;
	/* the option words the UCI start contributes (omcid.sh's Phase 8 argv, the keys the command line did not give) */
	int  argc;
	const char *argv[OMCID_CFG_ARGV_MAX];
	char wbuf[512];
	/* the MIB template (Phase 1) */
	char tmpl[192];              /* the path omcid loads */
	u8   tmpl_src;               /* AUTO | UCI | ARGV | PERSONA (the base's: its own template, or the module's it names) */
	char mib_uci[GK_MIB_FILE_MAX + 2];   /* gpon.onu.mib_file as read ("" = unset): one byte past THE validator's longest, so a
					      * longer text reads long enough to be refused, never loaded cut */
	bool mib_bad;                /* mib_file set but no name THE validator takes: not loaded, the automatic choice (logged) */
	bool mib_gone;               /* mib_file names no file of /etc/mibs: the template chosen as if it were unset, every other
				      * setting applied (logged) — a file that exists and cannot be used is the build's to refuse */
	char uni_type[24];           /* gpon.onu.uni_type as read */
	char veip_layout[24];        /* gpon.onu.veip_layout as read */
	char pon_slot[24];           /* gpon.onu.pon_slot as read */
	bool slot_bad;               /* pon_slot set but not a number 0..255: not applied (logged) */
	bool slot_row;               /* the slot in force is the base's row's (omcid_persona_row_slot), not the
				      * owner's: the export writes his alone (omcid_profile.c) */
	char ip_hosts[24];           /* gpon.onu.ip_hosts as read */
	bool ip_hosts_bad;           /* set, not empty, and not a number 1..OMCID_IP_HOSTS_MAX: not applied (logged) */
	/* identity, as read — personal; resolved into id */
	char vendor_id[96], ont_version[96], equipment_id[96];
	struct omcid_ident id;
	struct omcid_mib_xform xf;   /* the transform stage's configuration (UCI start only) */
	/* the other keys: the effective value is struct omcid_opts' after the parse; here where it came from */
	u8   omcc_src, iop_src, lct_src, dbg_src, log_src;
	bool dbg_bad;                /* gpon.onu.omci_log_level is set but not a level 0..4 — the default is used */
	char dbg_raw[24];            /* its text as read (cut to fit), for the messages and the status */
	bool omcc_bad;               /* gpon.onu.omcc_version set but not a version omcid knows */
	char omcc_raw[72];           /* its text as read */
	char learn_v[8], learn_for[48], learn_was[8];
	u8   learn;
	char iop_word[16];           /* the -i word handed over: the mask in decimal */
	char soe_owner[16];          /* gpon.onu.start_offset as stored ("" = not set) */
	bool soe_learn;              /* ... gpon.onu.start_offset_learn's truth (gk_flag: default on) */
	char lct_dev[24];
	bool lct_dev_set;
	char olt_fw_download[24];
	char olt_fw_version[96];
	/* gpon.onu.power_saving: its text as read ("" = absent) and what runs — ps_olt true only for `olt`; absent, `never` or a
	 * text THE validator refuses (ps_bad) run never. LIVE: the daemon hands ps_olt to omcid_power_saving_set whenever this
	 * configuration comes into force */
	char ps_raw[24];
	bool ps_olt, ps_bad;
	char omcid_version[96], omcid_version2[96];
	char uvlan[64], tvlan[256], mgmt_vlan[64];
	char mc_vlan[64];            /* gpon.onu.mc_vlan, the TV's delivery (omcid_svc_intent_parse_mc) */
	struct omcid_intent intent;
	int  intent_rc;              /* omcid_svc_intent_parse's answer: < 0 = a text it refused */
	char serial_prefix[5];       /* the 4-letter vendor code of the serial in use ("" = none) — never the rest */
	/* the library the configuration was resolved with. The library a LIVE copy of the configuration
	 * holds is never freed — the daemon hands every live copy's `lib` to omcid_library_keep after each refresh (omcid_main.c
	 * lib_refresh) — so the profile's pointers stay valid in every such copy */
	const struct omcid_library *lib;
	char persona_opt[40];
	/* THE CUSTOM PROFILE gpon.onu.persona names (a section `config profile 'u_NAME'`), as
	 * read — prof_sec its name ("" = the option names none), prof_found = the section exists and is a `profile`, its `base`,
	 * its `list cell` and its five other lists (by enum omng_prow_kind: `list class`, `attr`, `answer`, `policy`, `fact` — the
	 * items joined by one space; "" = none, or no such section) */
	char prof_sec[25];
	bool prof_found;
	char prof_label[72];   /* (its `label` — persona.base.profile.label; the OLT never reads it) */
	char prof_base[40];
	char prof_cell[OMCID_CFG_CELL_TEXT];
	char prof_rows[OMNG_PROW__N][OMCID_CFG_ROWS_TEXT];
	struct omcid_profile prof;
};

/* struct omcid_cfg.mib_gone in the words the documents and a reload's answer give it */
#define OMCID_MIB_GONE_WHY "there is no file of that name in /etc/mibs: the template is chosen automatically"

/* Resolve the UCI start's configuration: c->argv[0 .. argc) are the option words for the keys NOT in `given`
 * (OMCID_OPT_* of the real command line). With OMCID_OPT_P in given nothing is read (c->from_uci = false). */
void omcid_cfg_resolve(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io);
u8 omcid_cfg_omcc_run(const struct omcid_cfg *c, const struct omcid_cfg_io *io);
/* copy a resolved configuration — argv[] points into the struct's own wbuf, so a plain struct copy would leave
 * the copy's words pointing into the source; they are rebased onto dst->wbuf */
void omcid_cfg_copy(struct omcid_cfg *dst, const struct omcid_cfg *src);
#define OMCID_CFG_FALLBACK_KEEP { "network.lct", "network.lct.device", "network.lct.ifname", "gpon.onu.omci_log_level", \
				  "gpon.onu.omci_log_to_console" }
void omcid_cfg_resolve_fallback(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io);
struct omng_draft;
int omcid_cfg_resolve_draft(struct omcid_cfg *c, u32 given, const struct omcid_cfg_io *io, const struct omng_draft *d,
			    const char *serial_prefix, char *why, u32 cap);
/* the log lines omcid.sh printed for its decisions ("[omcid] Use OMCI mib file: …", "Patching MIB …"), one per call */
typedef void (*omcid_cfg_say_fn)(void *user, const char *line);
/* the longest line omcid_cfg_log says: a device persona that cannot be used — its label and the loader's
 * reason, whole; a say function holds at least this much */
#define OMCID_CFG_TABLE_LINE "[omcid] The device persona %s cannot be used: %s. No device persona is in force"
#define OMCID_CFG_LINE_MAX (sizeof OMCID_CFG_TABLE_LINE + OMCID_LIB_LABEL_MAX + OMCID_LIB_WHY_MAX)
void omcid_cfg_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user);
/* (omcid_profile.c) one line per refused option of the owner's that has no line of its own in omcid_cfg_log, per refused item
 * of the custom profile in force and per list over its most — named by the option (an item: the list and its place) and the
 * validator's words (owner.json's), never by the text */
void omcid_profile_refusals_log(const struct omcid_cfg *c, omcid_cfg_say_fn say, void *user);

/* ---------------------------------------------------------------------------- the status document */
struct omcid_opts;
struct omcid_mibfile_res;
#define OMCID_DOC_RR_MAX 24
#define OMCID_DOC_RL_MAX 8u   /* a reload's live keys / refusals the document keeps (= the plan's: omcid_reload.h) */
struct omcid_doc_state {
	const struct mib *mib;      /* the live MIB (persona.not_delivered: the classes it holds); NULL = none */
	int  loaded;                 /* -1 not built yet, 0 the load failed, 1 loaded */
	u32  mes;                    /* MEs the template created at the last load */
	char error[160];             /* the loader's message when it failed ("" = none) */
	/* the reload interface, this process's start, its re-registrations and its last reload */
	bool ubus;                   /* the ubus object "omcid" is registered (else SIGHUP only) */
	const char *start_kind;      /* "boot" (the boot's first omcid) · "restart" · "respawn" (after a crash); NULL = "boot" */
	bool start_cycled;           /* this start switched the PON line off and on before the MIB build */
	const char *start_dg;        /* that cycle's Dying_Gasp: "off", a re-registration sends none; NULL = the line was not cycled */
	u64  start_mono_ms;
	u32  rr_count;               /* in-process re-registrations since the start */
	bool rr_active;              /* one is running now (the document is written at its begin and its end) */
	bool rr_have;                /* rr_* below hold the last one */
	u32  rr_mono_s, rr_ms;       /* its begin (CLOCK_MONOTONIC s) and its duration */
	char rr_by[40];
	u32  rr_n;
	const char *rr_reasons[OMCID_DOC_RR_MAX];   /* the keys (static strings: the plan's), none for a plain `reregister` */
	const char *rr_result, *rr_line, *rr_cred;  /* ok · partial · failed / omcid_rr_line_word / omcid_cred_word */
	const char *rr_dg;           /* its leave's Dying_Gasp: "off"; NULL = the line was not switched off */
	u32  err_line;
	bool fb_have;
	const char *fb_when;         /* "start" (the shipped defaults) · "reload" (the configuration before it) */
	const char *fb_running;      /* "defaults" · "previous" · "none" (the fallback build failed too) */
	u32  fb_mono_s;
	int  fb_rc;                  /* the failed build's code */
	u32  fb_line;                /* the template line it stopped at (0 = not a template line) */
	char fb_error[160];          /* the loader's message ("" = none) */
	char fb_template[72];        /* the failed configuration's template (basename) */
	u32  fb_omcc;                /* its -o */
	const char *log_in_use;
	bool rl_have, rl_rereg;      /* the last reload (not a plain reregister) and whether it re-registered */
	u32  rl_mono_s;
	char rl_by[40];
	u32  rl_nlive, rl_nref;
	const char *rl_live[OMCID_DOC_RL_MAX], *rl_ref_key[OMCID_DOC_RL_MAX];
	char rl_ref_why[OMCID_DOC_RL_MAX][128];       /* = omcid_rl_plan ref[].why */
};
void omcid_cfg_render(const struct omcid_rb_ops *rb, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st);
enum omcid_doc_kind { OMCID_DOC_DAEMON, OMCID_DOC_PERSONA, OMCID_DOC_OWNER, OMCID_DOC__N };
struct omcid_doc_env {
	s32 pid;
	u32 uptime_s, updated_s;
	void (*facts)(const struct omcid_rb_ops *rb, void *u);
	void *facts_u;
	/* a builder around the text's (NULL = none): the size tests' widening one — the daemon passes none */
	const struct omcid_rb_ops *(*wrap)(const struct omcid_rb_ops *in, void *u);
	void *wrap_u;
};
/* document k's members into the caller's open reply (`status`: the daemon's, then the persona's, then the owner's — the same
 * members as the three files, from the same renderers) */
void omcid_doc_members(const struct omcid_rb_ops *rb, enum omcid_doc_kind k, const struct omcid_cfg *c,
		       const struct omcid_opts *o, const struct omcid_doc_state *st, const struct omcid_doc_env *e);
/* document k whole, as its file holds it, into sb (its size = the bound: sb.overflow = it does not fit) */
void omcid_doc_render(strbuf *sb, enum omcid_doc_kind k, const struct omcid_cfg *c, const struct omcid_opts *o,
		      const struct omcid_doc_state *st, const struct omcid_doc_env *e);
struct omcid_doc_pub {
	char *buf;
	u32 buf_n;
	u32 cap[OMCID_DOC__N];                            /* [OMCID_DOC_DAEMON], [OMCID_DOC_PERSONA], [OMCID_DOC_OWNER] */
	int (*put)(void *u, const char *path, const char *text, u32 len);
	void (*over)(void *u, const char *path, u32 bound);
	void *u;
};
u32 omcid_docs_publish(const struct omcid_doc_pub *pub, const struct omcid_cfg *c, const struct omcid_opts *o,
		       const struct omcid_doc_state *st, const struct omcid_doc_env *e);

#endif
