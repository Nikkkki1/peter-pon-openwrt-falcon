/* SPDX-License-Identifier: GPL-2.0-only */
/* reboot_unit.c — the applet `omng reboot_unit`: reboot the unit the one way every omci-utils-ng program
 * does (src/common/omng_reboot.h: sync, stop procd's watchdog feeding, clean `reboot`, sysrq-b 20 s later), for callers that
 * are not C — luci.gpon's `reboot` method, and a person at the shell.
 *
 * omng reboot_unit --why TEXT [--delay SECONDS] [--who NAME]
 *
 * The reset runs in a detached process; this command returns at once: rc 0 = started, 1 = could not start it (fork), 2 = usage.
 * --why is MANDATORY (it is the logged reason, and it keeps a bare `omng reboot_unit` from rebooting anything). It does not
 * write the U-Boot env `rebootcause`: a caller with a vendor cause code (the monitor's 1/2/4) writes it first.
 * TEST BUILD (-DOMNG_REBOOT_TEST_HOOKS, build/mips/reboot_unit_test, never shipped): also --tick-ms N (the length of a second)
 * and $OMNG_REBOOT_LOG (the syslog socket); the programs and the trigger come from $OMNG_REBOOT_BIN / $OMNG_REBOOT_SYSRQ. */
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "slog/slog.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>
#include "omng_reboot.h"

static void usage_fd(int fd)
{
	dprintf(fd, "usage: omng reboot_unit --why TEXT [--delay SECONDS] [--who NAME]\n"
		      "  reboots the unit: sync, procd's watchdog feeding stopped, clean `reboot`, sysrq-b after %u s\n",
		   OMNG_REBOOT_SYSRQ_AFTER_S);
}

static int usage(void)
{
	usage_fd(2);
	return 2;
}

static int bad(const char *what, const char *arg)
{
	dprintf(2, "reboot_unit: %s '%s'\n", what, arg);
	return usage();
}

int main(int argc, char **argv, char **envp)
{
	const char *why = NULL, *who = "reboot_unit";
	u32 delay = 0, tick = 1000;
	(void)envp;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
		if (str_eq(a, "--why") && v && *v) why = v;
		else if (str_eq(a, "--who") && v && *v) who = v;
		else if (str_eq(a, "--delay") && v && parse_u32_full(v, 10, &delay) == 0) {}
#ifdef OMNG_REBOOT_TEST_HOOKS
		else if (str_eq(a, "--tick-ms") && v && parse_u32_full(v, 10, &tick) == 0 && tick >= 1 && tick <= 1000) {}
#endif
		else if (str_eq(a, "--help") || str_eq(a, "-h")) { usage_fd(1); return 0; }   /* never a reboot */
		else if (str_eq(a, "--delay") && v) return bad("--delay takes seconds, not", v);
		else if (v && (str_eq(a, "--why") || str_eq(a, "--who"))) return bad("this option needs a text:", a);
		else return bad(a[0] == '-' ? (v ? "unknown option" : "unknown option (or it needs a value)") : "unexpected argument",
				a);
		i++;
	}
	if (!why) {
		dprintf(2, "reboot_unit: --why TEXT is required (it goes to the log and the reboot cause)\n");
		return usage();
	}
#ifdef OMNG_REBOOT_TEST_HOOKS
	const char *ls = getenv("OMNG_REBOOT_LOG");
	if (ls && *ls) slog_set_socket(ls);
#endif
	slog_open("omng", SLOG_PID, LOG_DAEMON);
	int r = omng_reboot_start(who, why, delay, tick);
	if (r < 0) {
		dprintf(2, "omng reboot_unit: could not start the reboot: %s\n", strerror(-r));
		return 1;
	}
	return 0;
}
