/* SPDX-License-Identifier: GPL-2.0-only */
/* co_hold.c — see co_hold.h. */
#include "co_hold.h"
#include "co_sys.h"
#include "co_pure.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "../common/omng_status.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

bool co_hold_get(struct co_hold *h)
{
	char t[256];
	long n = io_read_file(OMNG_LINE_HOLD_SETTINGS, t, sizeof t);
	if (n < 0) return n != -ENOENT;             /* there and not readable: still held */
	if (!h) return true;
	memset(h, 0, sizeof *h);
	char *a = strchr(t, '\t'), *b = a ? strchr(a + 1, '\t') : NULL, *nl = strchr(t, '\n');
	if (nl) *nl = 0;
	if (!b) return true;
	*a = *b = 0;
	strlcpy(h->state, t, sizeof h->state);
	h->line = co_atoi(a + 1);
	strlcpy(h->why, b + 1, sizeof h->why);
	return true;
}

void co_hold_set(const char *state, int line, const char *why)
{
	char t[256];
	int n = snprintf(t, sizeof t, "%s\t%d\t%s\n", state, line, why);
	(void)mkdir(OMNG_STATUS_DIR, 0755);
	(void)io_replace_file(OMNG_LINE_HOLD_SETTINGS, t, (size_t)MIN(n, (int)sizeof t - 1), 0644);
}

void co_hold_clear(void) { (void)unlink(OMNG_LINE_HOLD_SETTINGS); }

bool co_hold_settings_bad(struct co_hold *h)
{
	int line = 0;
	const char *why = NULL;
	int e = co_uci_pkg_err_at("gpon", &line, &why);
	if (!e) return false;
	if (!h) return true;
	memset(h, 0, sizeof *h);
	strlcpy(h->state, "unread", sizeof h->state);
	h->line = line;
	if (line > 0) strlcpy(h->why, why ? why : "parse error", sizeof h->why);
	else if (e == -ENOENT) strlcpy(h->why, CO_HOLD_MISSING, sizeof h->why);
	else if (e == -ENODATA) strlcpy(h->why, why ? why : CO_HOLD_EMPTY, sizeof h->why);
	else snprintf(h->why, sizeof h->why, "error %d", -e);
	return true;
}

void co_hold_text(const struct co_hold *h, char *out, size_t cap)
{
	if (h->line > 0) snprintf(out, cap, "line %d is not valid (%s)", h->line, h->why);
	else strlcpy(out, h->why, cap);
}

u64 co_failsafe_until(void)
{
	char t[32];
	u64 v = 0;
	if (io_read_file(OMNG_LINE_HOLD_FAILSAFE, t, sizeof t) <= 0) return 0;
	for (const char *p = t; *p >= '0' && *p <= '9'; p++) v = v * 10u + (u64)(*p - '0');
	return v > mono_ms() ? v : 0;
}

bool co_failsafe_set(u64 until_ms)
{
	char t[32];
	int n = snprintf(t, sizeof t, "%llu\n", (unsigned long long)until_ms);
	(void)mkdir(OMNG_STATUS_DIR, 0755);
	return io_replace_file(OMNG_LINE_HOLD_FAILSAFE, t, (size_t)n, 0644) >= 0;
}

void co_failsafe_clear(void) { (void)unlink(OMNG_LINE_HOLD_FAILSAFE); }

bool co_line_held(void) { return co_hold_get(NULL) || co_failsafe_until() != 0; }
