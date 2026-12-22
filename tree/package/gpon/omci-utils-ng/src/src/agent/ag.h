/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef AG_H
#define AG_H

#include "base/base.h"
#include "str/str.h"
#include "json/json.h"
#include "../common/omng_paths.h"
#include "../common/omng_status.h"   /* OMNG_OMCID_DOC, OMNG_PERSONA_DOC */

#define AG_VERSION "omci-utils-ng agent 1"

enum {
	AG_OK = 0,           /* done (also unchanged, dry run) */
	AG_USAGE = 2,        /* unknown verb / option, a malformed target */
	AG_NEED_ACK = 3,     /* needs --i-understand or --accept-one-way=DOOR; nothing was written */
	AG_BUSY = 4,         /* another action holds the lock */
	AG_OFF = 5,          /* the agent API is switched off */
	AG_REFUSED = 6,      /* refused by a checker, or failed; nothing left half-done */
	AG_NOTHING = 7,      /* nothing to act on */
	AG_RUNNING = 8,      /* still running (the HTTP door only): it goes on to its end, its outcome in status / history; never repeat it */
	AG_TIMEOUT = 9       /* wait: the condition did not hold within --timeout (the reply carries the last reading) */
};

/* the files (relative to the root) */
#define AG_CONF_PKG     "omci_agent"
#define AG_DIR          "/etc/omci-ng/agent"
#define AG_OPEN         AG_DIR "/open.json"
#define AG_HISTORY      AG_DIR "/history.jsonl"
#define AG_HISTORY1     AG_DIR "/history.1.jsonl"
#define AG_OLD_DIR      AG_DIR "/old"
#define AG_FOREIGN_DIR  AG_DIR "/foreign"
#define AG_RUN_DIR      "/var/run/omci-ng"
#define AG_DOC          AG_RUN_DIR "/agent.json"
#define AG_BEAT         AG_RUN_DIR "/agent.beat"
#define AG_BOOT_DONE    AG_RUN_DIR "/agent.booted"     /* the boot step ran for this boot (its boot id) */
#define AG_SHARE        "/usr/share/omci-ng/agent"
#define AG_GUIDE        AG_SHARE "/GUIDE.md"
#define AG_UCODE_PROG   AG_SHARE "/agent.uc"
#define AG_UCODE_BIN    "/usr/bin/ucode"
#define AG_RPCD_PLUGIN  "/usr/share/rpcd/ucode/omci.agent"
#define AG_ASSIST_STATE "/etc/omci-ng/assistant.state"
#define AG_INIT         "/etc/init.d/omci_agent"
#define AG_UID_DOOR     "/sys/kernel/debug/spi-falcon/flash_health/unique_id"
#define AG_LOGGER_GUIDE "/usr/share/pon_watch/README.md"
#define AG_REPORT       OMNG_PONWATCH_PACK
#define AG_TOKEN        "/etc/omci_agent.token"
#define AG_LOGIN_SEC    "omci_agent"
#define AG_LOGIN_USER   "omci-agent"
#define AG_LOGIN_ACL    "omci-agent-token"
#define AG_UBUS         "/bin/ubus"
#define AG_MON_TOKEN    "/etc/omci_monitor.token"
#define AG_MON_SEC      "omci_monitor"
#define AG_MON_USER     "omci-monitor"
#define AG_MON_ACL      "omci-monitor-token"
/* the idle switch-off (omci_agent.main.idle_off seconds, 0 = never): its deadline on the uptime clock, ms (RAM) */
#define AG_IDLE         AG_RUN_DIR "/agent.idle"
#define AG_IDLE_OFF_DEF 86400u
#define AG_IDLE_TICK_MS 2000u

/* the documents state / events read */
#define AG_D_MONITOR    AG_RUN_DIR "/monitor.json"
#define AG_D_EVENTS     AG_RUN_DIR "/events.json"
#define AG_D_DROPS      AG_RUN_DIR "/drops.json"     /* the frozen drop records, omci_ngd */
#define AG_D_OMCID      OMNG_OMCID_DOC
#define AG_D_PERSONA    OMNG_PERSONA_DOC               /* ... and the identity in force (`persona`) */
#define AG_D_SVCMAP     AG_RUN_DIR "/service_map.json"  /* omcid's Service Map */
#define AG_D_TV         AG_RUN_DIR "/tv.json"           /* omcid's TV overview (a TV delivery trial's judge) */
#define AG_D_SFP        AG_RUN_DIR "/sfp_i2c.json"
#define AG_D_PONWATCH   OMNG_PONWATCH_DOC
#define AG_D_LIBRARY        AG_RUN_DIR "/library.json"
#define AG_LIBRARY_DOC_MAX  131072u
#define AG_OMCI_LOG     AG_RUN_DIR "/omci.log"

#define AG_JV_FILE_MAX (1024u * 1024u)
struct ag_fbuf { char *p; u32 cap; };
struct jv jv_file_grow(const char *path, struct ag_fbuf *b);
long ag_read_grow(const char *path, struct ag_fbuf *b);

/* ---- ag_fwlive.c: "reachable from" off the LIVE firewall: r = the configuration model (omng_fw_reach_read) whose
 * port verdicts and zones are replaced by the kernel ruleset's (nft -j list ruleset); 0, or -errno when the ruleset cannot be
 * read (r untouched); *loaded = an input filter exists in the kernel */
struct omng_fw_reach;
int ag_fw_live(struct omng_fw_reach *r, bool *loaded);

/* ---- agent.c: shared helpers ---- */
const char *ag_root(void);
long ag_env_read(char *buf, u32 cap);
/* NAME's value in that text (its line cut in place); NULL = absent */
char *ag_env_value(char *env, const char *name);
/* root + rel into out (a static ring of buffers: valid until 8 more calls) */
const char *ag_p(const char *rel);
bool ag_enabled(void);                           /* omci_agent.main.enabled == '1' */
bool ag_monitor_enabled(void);
u32 ag_conf_u32(const char *opt, u32 def);       /* omci_agent.main.<opt> as a number */
void ag_conf_reload(void);                       /* forget the loaded omci_agent (a long-running verb re-reads it) */
u64 ag_uptime_ms(void);                          /* the root's /proc/uptime (tests pin it) or CLOCK_MONOTONIC */
void ag_boot_id(char *out, u32 cap);             /* /proc/sys/kernel/random/boot_id, "" when unreadable */
bool ag_pid_alive(s64 pid);
s64 ag_pid_of(const char *comm);                 /* the first process whose /proc/<pid>/comm is comm, 0 = none */
void ag_beat(void);                              /* touch agent.beat (every call: the heartbeat) */
int ag_out(strbuf *sb);                          /* write sb to stdout; 0, or 3 (and says why) */
int ag_fail(int rc, bool json, const char *code, const char *fmt, ...) ATTR_PRINTF(4, 5);
void ag_json_head(strbuf *sb, bool ok, const char *code);   /* {"ok":…,"code":… (the caller closes the object) */
void ag_json_clock(strbuf *sb);
bool ag_wall(u64 t_ms, char *out, u32 cap);
void ag_put_wall(strbuf *sb, u64 t_ms);
/* the largest JSON reply the HTTP door carries (ubus's message limit is 1 MiB of blobmsg, about 1.6x the JSON of a trace): a
 * verb that pages (trace, live, events) stops below it and says more; rpcd/omci.agent refuses a larger one with code too-large */
#define AG_REPLY_MAX (384u * 1024u)
/* the read-effect list (a getter that changes state when read): true with *why for a /proc/driver/onu name or a driver verb */
bool ag_read_clears_proc(const char *name, const char **why);
bool ag_read_clears_verb(const char *verb, const char *const *args, u32 nargs, const char **why);

struct ag_verb;
struct ag_args {
	const struct ag_verb *v;
	bool json;                       /* --json anywhere in the words */
	bool set[16];                    /* per option of the verb's table, in its order */
	const char *val[16];
	u32 num[16];
	u32 npos;
	const char *pos[64];             /* the words that are no option, in order */
};
/* argv[0] = the verb: 0, or the exit code (the refusal already printed: unknown option, missing or out-of-range value) */
int ag_parse(int argc, char **argv, struct ag_args *a);
bool ag_flag(const struct ag_args *a, const char *name);
u32 ag_u32(const struct ag_args *a, const char *name, u32 def);
const char *ag_str(const struct ag_args *a, const char *name);   /* NULL = not given */

/* ---- the verbs ---- */
int ag_state(int argc, char **argv);
int ag_model_report(int argc, char **argv);
int ag_get(int argc, char **argv);
int ag_events(int argc, char **argv);
int ag_trace(int argc, char **argv);
int ag_live(int argc, char **argv);              /* ag_events.c: omci_ngd's minute history (the SLOW ring), read only */
s32 ag_rec_olt_resets(u64 from_ms, u64 to_ms, bool *complete, u64 *oldest_ms);
int ag_timer(int argc, char **argv);
int ag_auth(int argc, char **argv);              /* ag_auth.c: the HTTP login follows the switch (system) */
int ag_idle(int argc, char **argv);              /* ag_auth.c: the idle switch-off (system) */
int ag_inspect(int argc, char **argv);           /* ag_inspect.c: one read-only program of the inspect topic */
int ag_wait(int argc, char **argv);              /* ag_wait.c: until O5 / provisioned / delivered, or the timeout */
/* ag_wait.c: THE reading of the line `wait` judges and `telemetry` reports — the PLOAM state as `state` reads it, the running
 * omcid's Service Map (internet = not multicast, not a broadcast port, not on a UNI the module lacks; delivered "yes") */
#define AG_LINE_SVC_MAX 32u
struct ag_svc { char id[48], purpose[16], role[16], delivered[12]; bool internet; };
struct ag_line {
	s64 ploam;                   /* -1 unknown */
	bool omcid, map_current;
	u32 n, internet, delivered;
	struct ag_svc s[AG_LINE_SVC_MAX];
	bool cut;
};
void ag_line_read(struct ag_line *L);
void ag_line_put(strbuf *sb, const struct ag_line *L);   /* ,"line":{…} */
bool ag_door(void);                              /* agent.c: this call came through the HTTP door (--argv-file) */
u32 ag_door_wait_ms(void);                       /* agent.c: how long a call through the door may wait (25 s; OMNG_AGENT_DOOR_MS: a test's shorter wait) */
int ag_issue(int argc, char **argv);             /* ag_issue.c: a bug report / feature request drafted from the module */
/* agent.c: agent.uc and the ucode interpreter that runs it (OMNG_AGENT_LIB / OMNG_AGENT_UCODE: the tests' copies) */
void ag_ucode_paths(char *prog, u32 pcap, char *bin, u32 bcap);
bool ag_login_ready(void);                       /* the token file and rpcd's login section agree */
struct auth_res { bool on, changed, rotated; int sessions; const char *error; };
int ag_mon_sync(bool on, bool rotate, struct auth_res *r);   /* rotate: a new token (on only); 0, or AG_REFUSED with r->error */
bool ag_mon_login_ready(void);
bool ag_mon_token_read(char *tok, u32 tcap);
/* ag_state.c: the received power by the Connection assistant's rule (sfp_i2c's DDM word, else the monitor's RSSI) in mW ->
 * the source's name, NULL = no reading; ag_put_dbm writes mW as dBm, 1 decimal (null without a reading). state and telemetry */
const char *ag_rx_mw(struct jv sfp, struct jv mon, double *mw);
void ag_put_dbm(strbuf *sb, double mw, bool have);
int ag_telemetry(int argc, char **argv);         /* ag_monitor.c: the monitoring snapshot (answers while the API is off) */
int ag_monitor_key(int argc, char **argv);       /* ag_monitor.c: the monitoring key's switch (the owner's verb, never over HTTP) */
/* ag_events.c: the newest minute sample of omci_ngd's SLOW ring (telemetry): its document and the sample's index; false = none,
 * no sampler or no memory for the read (nothing printed). The document lives in the reader's memory until ag_live_release() */
bool ag_live_newest(struct jv *doc, u32 *idx, u64 *t_ms);
void ag_live_release(void);
s64 ag_idle_deadline_ms(void);                   /* the idle switch-off's moment (uptime ms), -1 = not counting */
/* agent.c, shared with ag_issue.c: ask the logger to pack now and wait up to wait_s for it. 0 (and *fresh), or the rc already
 * printed through ag_fail (logger off: AG_NOTHING, a signal refused / no report: AG_REFUSED); *pw = pon_watch.json's text */
int ag_pack_now(u32 wait_s, bool json, bool *fresh, struct jv *pw);
enum { AG_PD_MASKED, AG_PD_INCLUDED, AG_PD_UNKNOWN };
int ag_report_of(struct jv pw, char *path, u32 cap);
const char *ag_pd_name(int pd);                 /* masked | included | unknown (the JSON member personal_data) */

#endif
