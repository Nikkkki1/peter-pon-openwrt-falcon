/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_OLTREQ_H
#define OMCID_OLTREQ_H

#include "omcid.h"
#include "omcid_fwver.h"
#include "str/str.h"

#define OMCID_OLTREQ_RING  16u          /* the newest requests kept (the document's `recent`) */
#define OMCID_OLTREQ_TEXT  112u         /* one entry's text: 25 command bytes escaped as \xHH need 100 + NUL */
#define OMCID_OLTREQ_DOC   13312u
#define OMCID_RC_N         8u           /* the remote-control writes kept: (class, instance, action) triples (ngd.h NGD_RC_N) */
#define OMCID_OLTREQ_PATH  "/var/run/omci-ng/olt_requests.json"
#define OMCID_OLTREQ_TOOL  "olt_requests"
/* syslog severities (the values of <syslog.h> LOG_*, which the PURE tier does not include); the daemon adds the facility */
#define OMCID_LOG_ERR     3
#define OMCID_LOG_WARNING 4
#define OMCID_LOG_NOTICE  5
#define OMCID_LOG_INFO    6

/* request kinds */
#define OMCID_OLTREQ_RDEBUG 1u          /* ME 158: a Set of the command format / command */
#define OMCID_OLTREQ_SWDL   2u          /* ME 7: a software-download step (start, end, activate, commit, timeout, abort) */

/* ================================================================================ the daemon's hooks */
struct omcid_oltreq_hooks {
	void *user;
	void (*log)(void *user, int prio, const char *line);       /* one syslog line (prio: OMCID_LOG_*) */
	void (*publish)(void *user, const char *doc, u32 len);     /* the whole document, `\n`-terminated */
	bool (*wall_s)(void *user, u64 *s);                        /* the wall clock (s since 1970); false: not set yet */
	bool (*mono_s)(void *user, u64 *s);                        /* CLOCK_MONOTONIC seconds (/proc/uptime's clock: every
	                                                              `up_s` / `*_up_s` and the envelope's updated_s) */
	s32  pid;                                                  /* the envelope's pid */
};
void omcid_oltreq_hooks_set(const struct omcid_oltreq_hooks *h);   /* copied; NULL clears */

/* ================================================================================ the software download, as recorded
 * Filled by the swimage group at every step (omcid_oltreq_swdl()); the document's `sw_download` object. Every byte count
 * and offset came from the OLT and is bounded where it is used (omcid_me_swimage.c). */
#define OMCID_SWDL_SRC_NONE    0u
#define OMCID_SWDL_SRC_DRIVER  1u        /* the driver's download test mode: AR=0 sections kept by mod_onu, read at AR=1 */
#define OMCID_SWDL_SRC_MESSAGE 2u        /* every section's bytes from the OMCI message itself */
/* the outcome of the newest download */
#define OMCID_SWDL_OUT_NONE      0u      /* none yet / still running */
#define OMCID_SWDL_OUT_OK        1u      /* CRC and size right: the image is stored (ME 7 valid) */
#define OMCID_SWDL_OUT_CRC       2u      /* End: the CRC differs */
#define OMCID_SWDL_OUT_SIZE      3u      /* End: the size differs from the Start's */
#define OMCID_SWDL_OUT_TIMEOUT   4u      /* 15 minutes without an End */
#define OMCID_SWDL_OUT_ABORTED   5u      /* a new Start, or a MIB reset, ended it */
#define OMCID_SWDL_OUT_REJECTED  6u
#define OMCID_SWDL_OUT_REFUSED   7u
/* the RAM capture of the newest download (the memory rule: omcid_swimage.h) */
#define OMCID_SWDL_CAP_NONE      0u      /* none asked (no download, REFUSE) */
#define OMCID_SWDL_CAP_WRITING   1u      /* admitted, being written (OMCID_SWDL_CAPTURE_PART) */
#define OMCID_SWDL_CAP_KEPT      2u      /* complete in RAM (OMCID_SWDL_CAPTURE_FILE) */
#define OMCID_SWDL_CAP_NOT_KEPT  3u      /* never admitted, or stopped (capture_reason) */
#define OMCID_SWDL_CAP_DROPPED   4u      /* deleted under memory pressure */
#define OMCID_SWDL_CAP_REMOVED   5u      /* the complete file was already gone when omcid went to drop it (removed by hand) */
#define OMCID_SWDL_WHY_NONE       0u
#define OMCID_SWDL_WHY_ADMISSION  1u     /* "memory_admission": MemAvailable < declared size + the reserve (omng_mem.h) at the Start */
#define OMCID_SWDL_WHY_PRESSURE   2u     /* "memory_pressure": MemAvailable < the floor (omng_mem.h) while the file existed */
#define OMCID_SWDL_WHY_MEM_UNKNOWN 3u    /* "memory_unknown": MemAvailable unreadable at the Start */
#define OMCID_SWDL_WHY_ERROR      4u     /* "capture_error": the file could not be created / written / closed, or no capture */
#define OMCID_SWDL_WHY_ENDED      5u     /* "download_ended": a timeout, a MIB reset, a new Start, a CRC / size mismatch */
#define OMCID_SWDL_WHY_EMPTY      6u     /* "empty_image": the Start declared 0 bytes */
struct omcid_swdl_status {
	u32  gen;                 /* +1 at every accepted Start (the record counts each download's outcome once) */
	bool any;                 /* a Start was ever accepted since omcid started */
	u8   state;
	u8   instance;            /* the ME 7 instance (0 / 1) */
	u8   window;              /* the window the Start echoed */
	u8   source;              /* OMCID_SWDL_SRC_* */
	u8   outcome;             /* OMCID_SWDL_OUT_* */
	bool extended;            /* the Start was an extended (0x0B) frame */
	u32  declared;            /* the image size the Start announced */
	u32  received;            /* the bytes taken so far (never past declared) */
	u32  windows, bad_windows;/* AR=1 sections handled; of those, the windows refused (empty / inconsistent: answered 1) */
	bool crc_known;
	u32  crc_olt, crc_ours;   /* End's CRC and ours (the I.363.5 value, ~running) */
	bool kept;                /* the bytes are in the RAM capture file */
	char not_kept[64];        /* why not, in words ("" while kept) */
	char path[64];            /* the capture file ("" when none) */
	u8   capture;             /* OMCID_SWDL_CAP_* */
	u8   capture_reason;      /* OMCID_SWDL_WHY_* (not kept / dropped) */
	s32  capture_mem_kb;      /* the MemAvailable reading (kB) that decided the admission or the drop; -1 none */
	bool have_sha;
	u8   sha256[32];          /* of the received bytes (computed whether kept or not) */
	bool have_hdr;
	u8   hdr[64];             /* the first 64 bytes: a uImage header (magic 0x27051956 at 0, arch at 29) */
	bool have_tail;
	u8   tail24[24];          /* the 24 bytes at size - 166 */
	/* the End's reading of the image (omcid_fwver.h): the format recognised, where the version came from (or why none) */
	struct omcid_fwver fw;
	bool have_version;
	u8   version[14];
	u32  t_start, t_end;      /* CLOCK_MONOTONIC seconds (omcid_oltreq_mono) of the Start / of the outcome (0: none) */
	u64  w_start, w_end;      /* the wall clock (0: not set) */
};
void omcid_oltreq_swdl(const struct omcid_swdl_status *st);

#define OMCID_SWDL_PRETEND_VERSION 1u
struct omcid_swdl_pretend {
	bool valid;               /* a pretence is in force */
	u8   active;              /* the slot ME 7 reports running (0 / 1) */
	u8   committed;           /* the slot ME 7 reports committed (0 / 1) */
	u8   over;                /* bit i: instance i reports an OLT-pushed image (version below, valid 1); 0 = the OLT activated a
	                             real slot (no image of its own): only the slots move, each instance keeps its version */
	u8   ver[2][14];          /* the OLT's version per overridden instance */
	u8   sha256[2][32];       /* the pushed image's digest per overridden instance (information) */
	u32  size[2];
	u64  since_wall_s;        /* when the OLT activated (0: the clock was not set) */
	bool boot_set;            /* `active` differs from `committed`: the activation holds while the kernel's boot id is `boot` */
	u8   boot[16];            /* /proc/sys/kernel/random/boot_id of the boot the activation was made in (its 32 hex digits) */
	/* the picture presented without a pretence when it was made (see above) */
	u8   basis_active, basis_committed, basis_valid[2];
	u8   basis_ver[2][14];
	/* the image the OLT activated although no version could be read from it: its digest, kept over restarts, so that the same
	 * file sent again is not stored a second time (omcid_me_swimage.c end_pretend_ok) */
	bool unread_set;
	u8   unread[32];
};
/* the state file's text: `omci-ng olt_fw.state 1` then one `key=value` per line (hex for bytes) */
void omcid_swdl_pretend_render(const struct omcid_swdl_pretend *p, strbuf *sb);
/* parse it: 0 = a valid record in *p, < 0 = not one (missing header, a bad line, a value out of range) — *p zeroed */
int  omcid_swdl_pretend_parse(const char *text, u32 len, struct omcid_swdl_pretend *p);
/* the document's `pretend` object reads this (the swimage group sets it at boot, Activate, Commit, forget) */
void omcid_oltreq_pretend(const struct omcid_swdl_pretend *p);

/* ================================================================================ recording a request */
/* one ME 158 Set the OLT made (the values AFTER the Set: fmt = attribute 1, cmd = attribute 2's 25 bytes); mask = the
 * Set's attribute mask; result = what omcid answered. One syslog line + one ring entry + the document. */
void omcid_oltreq_rdebug(u16 instance, u16 mask, u8 fmt, const u8 cmd[25], u8 result);
/* one software-download step (what: "start", "end", "activate", "commit", "timeout", "aborted", "rejected"…): a ring entry
 * with a short note, the syslog line `line` (already worded by the caller; NULL = none) at prio, and the document */
void omcid_oltreq_swdl_step(u8 action, u16 instance, const char *what, u8 result, int prio, const char *line);
bool omcid_oltreq_rc(u16 cls, u16 inst, u8 action, const u8 *olt);
void omcid_oltreq_loid(u8 status);
/* the plain-words meaning of a status value ("an unknown value" outside 0-4) */
const char *omcid_oltreq_loid_meaning(u8 status);
bool omcid_oltreq_rc_class(u32 cls);
/* the wall clock through the hook (s since 1970), 0 when it is not set */
u64  omcid_oltreq_wall(void);
u32  omcid_oltreq_mono(void);   /* CLOCK_MONOTONIC seconds through the mono_s hook (no hook: omcid's own uptime) */
/* a syslog line (and nothing else); printf-style */
void omcid_oltreq_log(int prio, const char *fmt, ...) ATTR_PRINTF(2, 3);
/* re-render and publish the document (the daemon calls it once at start: an empty document exists from then on) */
void omcid_oltreq_publish(void);

/* ================================================================================ helpers (exported for the tests) */
/* n bytes as printable text for a log line and the document: trailing 0x00 trimmed, 0x20-0x7e kept but '\\' (-> "\\\\"),
 * every other byte as \xHH; cut (never mid-escape) to fit cap - 1; returns the length written */
u32  omcid_oltreq_escape(const u8 *p, u32 n, char *out, u32 cap);
bool omcid_swdl_path_ok(const char *path);
#define OMCID_SWDL_CAPTURE_DIR  "/tmp/olt_fw"                    /* tmpfs: RAM, dies with the boot (never flash) */
#define OMCID_SWDL_CAPTURE_PART "/tmp/olt_fw/olt_image.part"     /* while it downloads */
#define OMCID_SWDL_CAPTURE_FILE "/tmp/olt_fw/olt_image.bin"      /* the kept image: what LuCI downloads */
#define OMCID_SWDL_STATE_PATH   "/etc/omci-ng/olt_fw.state"      /* the pretence (flash; written only at Activate / Commit) */
/* omcid's memory request to the logger before a capture (omng_yield.h: OMNG_YIELD_DIR "/omcid.req", written
 * through its temporary; the answer is read and removed) — RAM files in the logger's door, nothing else there */
#define OMCID_YIELD_REQ  "/var/run/pon_watch.yield/omcid.req"
#define OMCID_YIELD_TMP  "/var/run/pon_watch.yield/.omcid.req.tmp"
#define OMCID_YIELD_ACK  "/var/run/pon_watch.yield/omcid.ack"

/* the record, for the tests and the command pipe: counts and the ring (newest last); NULL members are skipped */
struct omcid_oltreq_ent {
	u32  seq;
	u32  up_s;
	u64  wall_s;              /* 0: not set */
	u8   kind;                /* OMCID_OLTREQ_RDEBUG / _SWDL */
	u8   action;              /* the OMCI action */
	u16  cls, inst;
	u8   result;
	u8   fmt;                 /* RDEBUG: the command format (0xff: the Set did not carry it) */
	u16  mask;                /* RDEBUG: the Set's attribute mask */
	char what[16];
	char text[OMCID_OLTREQ_TEXT];
};
struct omcid_oltreq_counts {
	u32 rdebug_sets, rdebug_commands;   /* ME 158 Sets; of those, Sets that carried a command (attribute 2) */
	u32 sw_starts, sw_ends, sw_activates, sw_commits, sw_kept, sw_failed;
	u32 seq;                            /* requests recorded (ring entries ever made) */
};
void omcid_oltreq_counts(struct omcid_oltreq_counts *c);
const struct omcid_oltreq_ent *omcid_oltreq_recent(u32 i);   /* i = 0 the newest; NULL past the end */
void omcid_oltreq_render(strbuf *sb, u32 up_s, u32 mono_s);   /* up_s: omcid's uptime (the envelope's uptime_s);
                                                               mono_s: CLOCK_MONOTONIC seconds (its updated_s) */
/* tests: forget everything (counts, ring, download, pretence, hooks) */
void omcid_oltreq_reset(void);

#endif /* OMCID_OLTREQ_H */
