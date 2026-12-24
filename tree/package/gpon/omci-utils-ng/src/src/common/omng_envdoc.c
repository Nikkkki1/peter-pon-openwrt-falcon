/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_envdoc.c — see omng_envdoc.h. SYS (MIPS). */
#define _GNU_SOURCE            /* program_invocation_short_name (<errno.h>) */
#include "omng_envdoc.h"
#include "omng_status.h"
#include "json/json.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include <errno.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

#if defined(__mips__)
#define DOC_CAP 1024u

static void put_bool(strbuf *sb, const char *key, bool v) { sb_printf(sb, "\"%s\":%s", key, v ? "true" : "false"); }

/* the newest write, and its log line */
static void last_put(strbuf *sb, const struct uenv *e, int r, bool written, u32 now)
{
	int copy = !e->redundant ? 0 : written ? e->current : !e->current;
	if (written)
		slog(LOG_INFO, "U-Boot environment: copy %d %s, erase %u ms, tries %u", copy,
		     e->resync ? "made equal to the other" : "written", e->erase_ms, e->tries);
	else
		slog(LOG_WARNING, "U-Boot environment: copy %d not %s (error %d), erase %u ms, tries %u", copy,
		     e->resync ? "made equal to the other" : "written", r, e->erase_ms, e->tries);
	sb_puts(sb, "{");
	put_bool(sb, "written", written);
	sb_puts(sb, ",");
	put_bool(sb, "resync", e->resync);
	sb_printf(sb, ",\"error\":%d,\"copy\":%d,\"tries\":%u,\"erase_ms\":%u,\"at_s\":%u,\"by\":", written ? 0 : r, copy, e->tries,
		  e->erase_ms, now);
	omng_json_str(sb, program_invocation_short_name);
	sb_puts(sb, "}");
}

/* the state's one judgement: the copies, and how this start's newest write ended (last_ok / last_resync) */
static const char *state_of(const struct uenv *e, bool last_ok, bool last_resync)
{
	bool red = e && e->redundant, none = !e || (!e->info.crc_ok[0] && !(red && e->info.crc_ok[1]));
	bool bad = red && !(e->info.crc_ok[0] && e->info.crc_ok[1]);
	return none ? "unreadable" : !last_ok && !last_resync ? "write_failed" : bad || !last_ok ? "copy_bad" : "ok";
}

/* `last` of the document d, when it has one: how that write ended */
static bool last_of(struct jv d, struct jv *last, bool *ok, bool *resync)
{
	struct jv b;
	if (!d.n || !jv_get(d, "uboot_env.last", last)) return false;
	if (jv_get(*last, "written", &b)) (void)jv_bool(b, ok);
	if (jv_get(*last, "resync", &b)) (void)jv_bool(b, resync);
	return true;
}

const char *omng_envdoc_state(const struct omng_uenv *x, const char *path)
{
	char t[DOC_CAP];
	bool ok = true, resync = false;
	struct jv last;
	long n = io_read_file(path, t, sizeof t);
	if (n > 0) (void)last_of(jv_at(t, t + n), &last, &ok, &resync);
	return state_of(&x->e, ok, resync);
}

bool omng_envdoc_one_left(const struct omng_uenv *x, const char *path)
{
	const char *s = omng_envdoc_state(x, path);
	return x->e.redundant && (!strcmp(s, "copy_bad") || !strcmp(s, "write_failed"));
}

void omng_envdoc_note(const struct omng_uenv *x, int r, bool written)
{
	static char buf[DOC_CAP], old[DOC_CAP];
	const struct uenv *e = x ? &x->e : NULL;
	bool wrote = e && e->touched, red = e && e->redundant, last_ok = true, last_resync = false;
	u32 now = (u32)(mono_ms() / 1000), hdr = red ? 5 : 4;
	strbuf sb;
	/* what an earlier program of this start left (tmpfs: this start's alone) */
	long n = io_read_file(OMNG_ENVDOC_PATH, old, sizeof old);
	struct jv d = n > 0 ? jv_at(old, old + n) : (struct jv){ NULL, 0 }, last = { NULL, 0 };
	u32 writes = d.n ? (u32)jv_get_s64(d, "uboot_env.writes", 0) : 0, failed = d.n ? (u32)jv_get_s64(d, "uboot_env.failed", 0) : 0;
	if (wrote) {
		last_ok = written;
		last_resync = e->resync;
		if (written) writes++;
		else failed++;
	} else (void)last_of(d, &last, &last_ok, &last_resync);
	bool bad = red && !(e->info.crc_ok[0] && e->info.crc_ok[1]);
	const char *state = state_of(e, last_ok, last_resync);
	sb_init(&sb, buf, sizeof buf);
	omng_env_open(&sb, "uboot_env", "omci-utils-ng uboot_env 1", (s32)getpid());
	sb_printf(&sb, ",\"uboot_env\":{\"state\":\"%s\",\"copies\":[", state);
	for (int i = 0; e && i < (red ? 2 : 1); i++) {
		sb_puts(&sb, i ? ",{" : "{");
		put_bool(&sb, "crc_ok", e->info.crc_ok[i]);
		sb_puts(&sb, ",");
		put_bool(&sb, "active", i == e->current);
		sb_puts(&sb, "}");
	}
	sb_puts(&sb, "],");
	put_bool(&sb, "identical", red && !bad && !memcmp(e->img[0] + hdr, e->img[1] + hdr, e->envsize - hdr));
	sb_puts(&sb, ",");
	put_bool(&sb, "held", access(OMNG_ENV_FAILED_PATH, F_OK) == 0);
	sb_printf(&sb, ",\"writes\":%u,\"failed\":%u,\"last\":", writes, failed);
	if (wrote) last_put(&sb, e, r, written, now);
	else if (last.n) jv_put(&sb, last);
	else sb_puts(&sb, "null");
	sb_puts(&sb, "}");
	omng_env_close(&sb, 0, now);
	if (sb_ok(&sb)) (void)omng_status_write(OMNG_ENVDOC_PATH, buf, sb.len);
}

void omng_envdoc_install_hook(void) { omng_env_doc_hook = omng_envdoc_note; }
#endif
