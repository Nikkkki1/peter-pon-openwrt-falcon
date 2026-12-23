/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_STATUS_H
#define OMNG_STATUS_H

#include "base/base.h"
#include "str/str.h"

#define OMNG_SCHEMA     "omci-ng/1"
#define OMNG_STATUS_DIR "/var/run/omci-ng"
/* there while the PON line is held down because the settings could not be used (config_onu/co_hold.h, its one writer) */
#define OMNG_LINE_HOLD_SETTINGS OMNG_STATUS_DIR "/line_hold.settings"
/* there while it is held down for gpon.onu.failsafe_delay: the uptime in ms at which that ends */
#define OMNG_LINE_HOLD_FAILSAFE OMNG_STATUS_DIR "/line_hold.failsafe"

#define OMNG_OMCID_DOC       OMNG_STATUS_DIR "/omcid.json"
#define OMNG_OMCID_DOC_MAX   16384u
#define OMNG_PERSONA_DOC     OMNG_STATUS_DIR "/persona.json"
#define OMNG_PERSONA_DOC_MAX 98304u
#define OMNG_OWNER_DOC       OMNG_STATUS_DIR "/owner.json"
#define OMNG_OWNER_DOC_MAX   65536u

/* A JSON string of the n bytes at s (stops early at a NUL): '"' and '\\' escaped, a well-formed UTF-8 sequence as the \u
 * escape of its code point (a surrogate pair above U+FFFF), any other byte < 0x20 or >= 0x7f as \u00XX — printable ASCII
 * only, always valid JSON. omng_json_strn_len: the bytes it writes for the same input, quotes included. */
void omng_json_strn(strbuf *sb, const char *s, u32 n);
u64 omng_json_strn_len(const char *s, u32 n);
void omng_json_str(strbuf *sb, const char *s);
void omng_json_bool(strbuf *sb, bool v);   /* true / false */
/* `"key":` */
void omng_json_key(strbuf *sb, const char *key);
/* `,"key":N` (no comma when !comma) — slot_inspect's and uboot_inspect's documents */
void omng_json_kv_u(strbuf *sb, const char *k, u64 v, bool comma);
/* `,"key":true|false`, or null when !known — flash_health's and slot_verify's documents */
void omng_json_kv_tri(strbuf *sb, const char *k, bool known, bool v);

/* The envelope head: {"schema":…,"tool":…,"version":…,"pid":N — the caller appends ,"<tool>":{…} */
void omng_env_open(strbuf *sb, const char *tool, const char *version, s32 pid);
/* The envelope tail: ,"uptime_s":N,"updated_s":N}\n */
void omng_env_close(strbuf *sb, u32 uptime_s, u32 updated_s);

#define OMNG_STATUS_MODE 0644u
#define OMNG_STATUS_MODE_SECRET 0600u

#if defined(__mips__)
/* Replace `path` with buf[0..len): write path.tmp (O_TRUNC, OMNG_STATUS_MODE — fchmod()ed, so a temp left by an older
 * writer cannot keep a wider mode), rename over path. No fsync (tmpfs; the file dies with the boot). If the directory is
 * missing it is created (mkdir -p of the path's parent) and the write retried once. Returns 0 or -errno; a failed write
 * leaves the old file and removes the temp. omng_status_write_mode: the same with the file's mode (OMNG_STATUS_MODE_SECRET). */
int omng_status_write(const char *path, const char *buf, u32 len);
int omng_status_write_mode(const char *path, const char *buf, u32 len, u32 mode);
/* this process's CPU time in ms (0 when the clock fails) and its peak resident set (VmHWM) in KiB (-1 when unreadable): a
 * one-shot reader's cost members (slot_inspect, uboot_inspect) */
u32 omng_cpu_ms(void);
s32 omng_rss_peak_kb(void);

/* One producer's published document: the bytes BEFORE the envelope tail are remembered, and omng_publish writes
 * only when they differ (or force). last must hold the largest body the producer renders. */
struct omng_pub {
	const char *path;
	u64 t0_ms;            /* producer start, mono_ms() */
	u32 uptime_div_ms;    /* uptime_s = (now - t0_ms) / this; 0 = 1000. Only monitor_sim (a fast test clock) sets it */
	char *last;
	u32 cap, len;
	bool valid;           /* last[] holds the body of the document on disk */
	u32 writes, skipped, failures;
	char tail[48];
	u32 tail_len;
	u32 mode;             /* the file's mode: 0 = OMNG_STATUS_MODE; OMNG_STATUS_MODE_SECRET for a document with a secret field */
};
/* doc holds the body (omng_env_open + sections, NO tail) and must have room for the tail (40 bytes). Returns 1
 * written, 0 identical (not written), < 0 -errno (the doc overflowed, or the write failed). On return doc holds
 * the body only again. Reads the clock only when it writes. Once the tail is closed (1, or a failed write) p->tail holds it. */
int omng_publish(struct omng_pub *p, strbuf *doc, bool force);
#endif

#endif
