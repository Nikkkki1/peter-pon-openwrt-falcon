/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_stats.h"
#include "omng_status.h"
#include "ngd.h"
#include "omcid_hook.h"
#include "omci_counters.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <syslog.h>

#if defined(__mips__)

static char g_doc[NGD_JSON_CAP + 64], g_last[NGD_JSON_CAP];
static struct omng_pub g_pub = { .path = OMCID_STATS_DOC, .last = g_last, .cap = sizeof g_last };
static struct ngd_tally g_tally;
static struct omio_stats g_snap, g_key;    /* the snapshot rendered / the inputs of the document on disk */
static bool g_have_key, g_maybe;           /* g_maybe: written or tried lately — look again when the rate limit ends */
static u32 g_key_gen;
static u64 g_next_ok;
static bool g_init;

static void restore_previous(void)
{
	static struct omio_stats prev;
	long n = io_read_file(OMCID_STATS_DOC, g_doc, sizeof g_doc);
	if (n == -ENOENT)
		return;
	if (n < 0 || ngd_omci_parse(g_doc, (u32)n, &prev, g_last, sizeof g_last) != 0) {
		slog(LOG_DAEMON | LOG_NOTICE, "[omcid] The OMCI counters of the previous omcid in this boot (%s) could not "
			  "be read back (%ld); this omcid counts from zero", OMCID_STATS_DOC, n);
		return;
	}
	omio_counters_restore(&prev);
	slog(LOG_DAEMON | LOG_INFO, "[omcid] The OMCI counters continue from the previous omcid in this boot "
		  "(omcid %u of this boot; %u MIB resets by the OLT so far)", omio_counters()->attaches, omio_counters()->mib_reset);
}

void omcid_stats_init(void)
{
	restore_previous();
	g_last[0] = 0;
	ngd_tally_baseline(&g_tally, omio_counters());   /* the ring's records so far are an earlier omcid's */
	g_pub.t0_ms = mono_ms();
	g_init = true;
	(void)omcid_stats_tick(mono_ms());     /* the document exists from omcid's start */
}

void omcid_stats_note(void)
{
	if (g_init)
		ngd_tally_sync(&g_tally, omio_counters());
}

/* the document rendered and written: < 0 = it was not (the file holds an older state) */
static int render(const struct omio_stats *live)
{
	static struct ngd_err errs[OMIO_ERR_SLOTS];
	strbuf sb;
	u32 nerr;
	int r;
	nerr = ngd_ring_read(live, errs);
	sb_init(&sb, g_doc, sizeof g_doc);
	omng_env_open(&sb, "omci_stats", "omci-utils-ng omcid 1", (s32)getpid());
	sb_puts(&sb, ",\"omci_stats\":");
	ngd_omci_json(&sb, &g_snap, errs, nerr, &g_tally);
	r = omng_publish(&g_pub, &sb, false);
	if (r < 0 && g_pub.failures == 1)
		slog(LOG_DAEMON | LOG_ERR, "[omcid] cannot write %s (%d)", OMCID_STATS_DOC, r);
	return r;
}

/* the document when what it shows moved; force = now, whatever the rate limit (the flush at omcid's end) */
static u64 stats_write(u64 now, bool force)
{
	const struct omio_stats *live;
	if (!g_init)
		return 0;
	if (!force && now < g_next_ok)
		return g_maybe ? g_next_ok : 0;  /* rate-limited: a write was made or tried lately */
	live = omio_counters();
	ngd_tally_sync(&g_tally, live);          /* the ring up to now */
	memcpy(&g_snap, live, sizeof g_snap);    /* one thread: the hook counts between the loop's passes, never during this */
	g_snap.clock_s = 0;                         /* not published; it moves every pass */
	if (g_have_key && !memcmp(&g_key, &g_snap, sizeof g_snap) && g_key_gen == g_tally.gen) {
		g_maybe = false;                 /* nothing the document shows moved since it was written */
		return 0;
	}
	g_maybe = true;
	g_next_ok = now + NGD_PUB_MIN_MS;
	if (render(live) < 0)
		return g_next_ok;                /* the key stays what the file holds: tried again then */
	g_key = g_snap;
	g_key_gen = g_tally.gen;
	g_have_key = true;
	return g_next_ok;
}

u64 omcid_stats_tick(u64 now)
{
	return stats_write(now, false);
}

void omcid_stats_flush(void)
{
	(void)stats_write(mono_ms(), true);
}

#endif
