/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_H
#define NGD_H

#include "omci_wire.h"
#include "omci_counters.h" /* struct omio_stats: omcid's counters, rendered by ngd_omci_json */
#include "omng_status.h"

#define NGD_VERSION "omci-utils-ng omci_ngd 1.3"

/* ---- paths (absolute in the drop-in build; the sandbox build prefixes "." after chdir to its root) ---- */
#define NGD_GPON_PATH  "/etc/config/gpon"
#define NGD_DIR        "/var/run/omci-ng"
#define NGD_STATE_PATH NGD_DIR "/state"
#define NGD_LOCK_PATH  NGD_DIR "/omci_ngd.lock"
#define NGD_JSON_PATH  NGD_DIR "/ngd.json"       /* the status document */
#define NGD_EVENTS_PATH NGD_DIR "/events.json"
#define NGD_NB_PATH    NGD_DIR "/.neighbours"    /* the neighbours' pseudonym table of this boot (ngd_ev.h struct
                                                 * ngd_nb; 0600 — its key never leaves the unit, and no tool reads it) */

/* ---- limits ---- */
#define NGD_CHECK_MS   2000u
#define NGD_GPON_MAX   (128u * 1024u)
#define NGD_PUB_MIN_MS 5000u        /* ngd.json: at most one write per 5 s, and only when its content changed */
/* driver events (step 2d, ngd_ev.h / ngd_drv.h) */
#define NGD_EV_DRAIN_MAX 64u        /* FIFO elements handled per device per wake-up */
#define NGD_EV_OPTIC_MIN_MS 500u    /* the optic handle is polled at most this often: its FIFO (512 B) holds ~32 servo
                                     * ticks = ~1.7 s at the measured ~18 ticks/s, so 0.5 s leaves 1.2 s of margin */
#define NGD_EV_GRACE_MS 200u
#define NGD_EV_STALL_MS 3500u
#define NGD_EV_GUARD_MS 500u        /* the guardian's re-check while the handles are suspended */
#define NGD_EV_OVF_MAX 2u
#define NGD_OVF_PATH NGD_DIR "/ev_overflow"
#ifdef NGD_SANDBOX
#define NGD_EV_OVF_COOLDOWN_MS 3000u
#define NGD_EV_RETRY_MS 3000u       /* tests: the retry path must be reachable in seconds */
#else
#define NGD_EV_OVF_COOLDOWN_MS 60000u
#define NGD_EV_RETRY_MS 30000u      /* a device not there (or refusing) is retried this often, silently */
#endif
#define NGD_JSON_CAP   12288u

#define NGD_LIM_FLAG   16u


/* Find the FIRST "option KEY '" in content[0..len) (content ends at the first NUL, as strstr did), take the bytes
 * up to the next '\'', decode the two-byte escape "\0" into a NUL, and store at most `max` bytes into out.
 * Returns true if the key and a closing quote were found (out written), false otherwise (out untouched). */
bool ngd_uci_val(const char *content, size_t len, const char *key, u8 *out, size_t max);

u32 ngd_trace_enabled(const char *buf, size_t len);

/* ---- helpers ---- */
void ngd_hex8(const u8 olt[4], char out[9]);

u32 ngd_udec(u32 v, char out[11]);

struct ngd_state {
	u32 last_pid;       /* omcid's pid (its omcid.json envelope, read once per new omcid object), 0 = never known */
	u32 instances;      /* omcid processes seen (a new envelope pid) */
	u32 resets;         /* MIB resets the OLT sent that omcid ran (mib.reset events by "olt") */
	u32 olts;           /* the OLT named itself (olt.identity from the OLT once its vendor id is known) */
	u32 last_reset_s;   /* CLOCK_MONOTONIC s of the newest one (the event's mono_ms) */
	u8 olt[4];          /* the OLT's vendor id */
	u32 have_olt;
	u8 olt_equip[OMIO_OLT_EQUIP_LEN];     /* its OLT-G equipment id (raw bytes) */
	u8 olt_version[OMIO_OLT_VERSION_LEN]; /* its OLT-G OLT version */
	u8 pad_[2];                           /* explicit: the struct is compared with memcmp */
	u32 have_equip, have_version;
};

struct ngd_omcid_facts {
	u32 pid;            /* 0: none */
};
/* Parse what this daemon needs out of omcid.json's text. false = not omcid's document (no "tool":"omcid" envelope, no pid) */
bool ngd_omcid_facts_parse(const char *doc, size_t len, struct ngd_omcid_facts *f);
/* A new omcid object's pid: NGD_OBS_INSTANCE when it is another process than the one the state names (instances counted) */
#define NGD_OBS_INSTANCE 0x01u
#define NGD_OBS_OLT      0x02u
u32 ngd_state_instance(struct ngd_state *s, u32 pid);
/* An olt.identity event from the OLT (origin olt): its stored attributes (have_* = the bytes were in the event), the Set's mask
 * (bits 15 / 14 / 13 = attributes 1 / 2 / 3 Set now) and known (the OLT named its vendor since omcid started). Each attribute the
 * mask names replaces the stored one, the vendor id also whenever known; NGD_OBS_OLT (olts counted) when known: every OLT-G Set
 * of the OLT once it has named itself */
u32 ngd_state_olt(struct ngd_state *s, bool known, u32 mask, const u8 *vendor, const u8 *equip, const u8 *version);


/* An OLT-G string attribute as printable ASCII: trailing NUL bytes dropped (padding); every byte outside 0x20..0x7e and
 * the backslash itself become "\xNN" (lowercase hex), so the text holds no control character and decodes unambiguously.
 * out needs 4 * n + 1 bytes. Returns the length. */
u32 ngd_attr_text(const u8 *b, u32 n, char *out);

/* ---- the error ring of OUR omcid's OMCI counters (omci_counters.h struct omio_err) ---- */
struct ngd_err {
	u32 dir, cls, inst, action, result, clock_s;
};
u32 ngd_ring_read(const struct omio_stats *live, struct ngd_err out[OMIO_ERR_SLOTS]);

#define NGD_TALLY_N 32u
struct ngd_tally_e {
	u16 cls, inst;
	u8 action, result;
	u16 pad;
	u32 n;                         /* answers counted */
	u32 first_s, last_s;           /* the page clock (clock_s) of the first and the newest */
};
struct ngd_tally {
	bool seen;                     /* the ring has been looked at once (the first look decides `partial`) */
	bool partial;
	u32 err_seen;                  /* the ring's records read so far (err_head) */
	u32 resets_seen;               /* the page's mib_reset counter at the start of the current cycle */
	u32 cycle_s;                   /* the page clock of the current cycle's MIB reset (0 = none seen) */
	u32 lost, dropped;
	u32 gen;                       /* moves at every change (the publisher's "nothing changed" key) */
	u32 n;
	struct ngd_tally_e e[NGD_TALLY_N];
};
void ngd_tally_init(struct ngd_tally *t);
void ngd_tally_baseline(struct ngd_tally *t, const struct omio_stats *pg);
/* read the ring up to now: a MIB reset since the last look ends the cycle first (see above). page = the LIVE page */
void ngd_tally_sync(struct ngd_tally *t, const struct omio_stats *page);
/* omci_stats.json refused: the object, or null for t NULL */
void ngd_tally_json(strbuf *sb, const struct ngd_tally *t);
void ngd_omci_json(strbuf *sb, const struct omio_stats *pg, const struct ngd_err *errs, u32 nerr, const struct ngd_tally *tally);
int ngd_omci_parse(const char *doc, u32 len, struct omio_stats *out, char *scratch, u32 scap);


static inline u32 ngd_guard_age(u32 now, u32 beat)
{
	u32 age = now - beat;
	return (s32)age < 0 ? 0u : age;              /* ahead of the clock: written just now */
}

#define NGD_GUARD_PROG  "/usr/sbin/omng"
#define NGD_GUARD_MAGIC 0x4e47e002u
#define NGD_GUARD_PAGE  4096u                /* bytes mapped (the kernel rounds up to its page) */
#define NGD_GUARD_FD_MAX 1023u               /* the highest descriptor number ngd_guard accepts (and its close loop's end) */
struct ngd_guard { u32 magic, beat_ms, suspended, suspended_at, ready, drained, pad_[2]; };

/* Text form of the state ("key=value\n" lines) — the daemon's status file and its restart memory. */
u32 ngd_state_format(const struct ngd_state *s, char *buf, u32 cap);
/* Parse the text form back. Unknown keys and malformed lines are ignored; returns the number of keys taken. */
u32 ngd_state_parse(struct ngd_state *s, const char *buf, size_t len);

#include "ngd_ubus.h"
#include "str/str.h"
#define NGD_OE_UP    0x01u
#define NGD_OE_DOWN  0x02u
#define NGD_OE_RESET 0x04u
#define NGD_OE_STATE 0x08u
u32 ngd_omcid_event(struct ngd_state *s, const struct ngd_ub_ev *ev, u32 now_s);

/* ---- ngd.json ---- */
#define NGD_UB_EVENTS 2u
struct ngd_ub_view {
	bool up, subscribed;
	u32 connects, lost, sync_timeouts, objects, removed, bad;
	u32 events[NGD_UB_EVENTS];
};

struct ngd_json_in {
	const struct ngd_state *st;
	s32 pid;
	u32 trace_present, trace_records, trace_enabled;
	const struct ngd_ub_view *ub;
};
void ngd_json_body(strbuf *sb, const struct ngd_json_in *in);

#endif
