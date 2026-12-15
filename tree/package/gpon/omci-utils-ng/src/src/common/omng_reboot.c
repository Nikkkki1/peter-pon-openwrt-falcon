/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <syslog.h>
#include <sys/wait.h>
#include "omng_reboot.h"
#include "omng_line.h"
#include "omng_status.h"   /* OMNG_PERSONA_DOC */

#define SYSRQ_TRIGGER "/proc/sysrq-trigger"
#define KMSG "/dev/kmsg"

static void say(int sev, const char *who, const char *fmt, ...) ATTR_PRINTF(3, 4);
static void say(int sev, const char *who, const char *fmt, ...)
{
	char m[256];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(m, sizeof m, fmt, ap);
	va_end(ap);
	slog(LOG_DAEMON | sev, "%s: %s", who, m);
}

#ifdef OMNG_REBOOT_TEST_HOOKS
static bool prog(const char *name, char *out, u32 cap)
{
	const char *d = getenv("OMNG_REBOOT_BIN");
	if (!d || d[0] != '/') return false;
	return snprintf(out, cap, "%s/%s", d, name) < (int)cap;   /* a cut path is refused, never run */
}
static const char *trigger(void) { return getenv("OMNG_REBOOT_SYSRQ"); }
static const char *kmsg(void) { return getenv("OMNG_REBOOT_KMSG"); }
static const char *persona_doc(void) { return getenv("OMNG_REBOOT_PERSONA_DOC"); }   /* unset: step 2c skipped (logged) */
#else
static bool prog(const char *name, char *out, u32 cap) { strlcpy(out, name, cap); return true; }
static const char *trigger(void) { return SYSRQ_TRIGGER; }
static const char *kmsg(void) { return KMSG; }
static const char *persona_doc(void) { return OMNG_PERSONA_DOC; }
#endif

static int child_ms(u32 s) { return (int)(s * 1000u); }

/* step 4: 1 = procd answered "stopped", 0 = it answered something else (offline: no watchdog open), -1 = no answer */
static int watchdog_stop(const char *who)
{
	char p[160], out[512];
	if (!prog("ubus", p, sizeof p)) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_BIN (or its path does not fit)"); return -1; }
	char t[8];
	snprintf(t, sizeof t, "%u", OMNG_REBOOT_UBUS_TIMEOUT_S);
	const char *argv[] = { p, "-t", t, "call", "system", "watchdog", "{\"stop\":true}", NULL };
	int st = 0;
	long n = proc_capture(argv, out, sizeof out, child_ms(OMNG_REBOOT_UBUS_TIMEOUT_S + 5), &st);
	if (n < 0 && n != -ENOBUFS) {
		say(LOG_ERR, who, "reboot: could not stop procd's watchdog feeding (ubus: %d); relying on reboot and sysrq-b", (int)n);
		return -1;
	}
	if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
		say(LOG_ERR, who, "reboot: could not stop procd's watchdog feeding (ubus exit %d); relying on reboot and sysrq-b",
		    WIFEXITED(st) ? WEXITSTATUS(st) : -1);
		return -1;
	}
	if (strstr(out, "\"stopped\"")) {
		say(LOG_NOTICE, who, "reboot: watchdog feeding stopped; the hardware resets the board within its timeout");
		return 1;
	}
	say(LOG_ERR, who, "reboot: procd's watchdog is not running (%s); relying on reboot and sysrq-b",
	    strstr(out, "\"offline\"") ? "offline" : "no status");
	return 0;
}

static void clean_reboot(const char *who)
{
	char p[160];
	if (!prog("reboot", p, sizeof p)) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_BIN (or its path does not fit)"); return; }
	const char *argv[] = { p, NULL };                    /* busybox: sync + kill(1, SIGTERM) -> procd's orderly shutdown */
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int pid = proc_spawn(argv, NULL, &io, NULL);
	int r = pid < 0 ? pid : proc_wait(pid, child_ms(30));
	if (r < 0 || !WIFEXITED(r) || WEXITSTATUS(r) != 0)
		say(LOG_ERR, who, "reboot: `reboot` failed (%d)", r < 0 ? r : WIFEXITED(r) ? WEXITSTATUS(r) : -1);
}

static int sysrq_b(const char *who)
{
	const char *t = trigger();
	if (!t || !*t) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_SYSRQ"); return -ENOENT; }
	int fd = open(t, O_WRONLY | O_CLOEXEC, 0);  /* never O_CREAT: a missing trigger is an error, not a file */
	if (fd < 0) return -errno;
	long w = write(fd, "b", 1);
	if (w < 0) w = -errno;
	close(fd);
	return w == 1 ? 0 : w < 0 ? (int)w : -EIO;
}

static void kmsg_put(const char *who, char *m, int n, const char *what)
{
	const char *k = kmsg();
	if (!k || !*k) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_KMSG"); return; }
	if (n < 0) return;
	if (n >= 256) n = 255;                              /* a cut reason still ends its record (below) */
	for (int i = 3; i < n - 1; i++)                     /* one record: a control character in who / why is a space */
		if ((unsigned char)m[i] < 0x20 || m[i] == 0x7f) m[i] = ' ';
	m[n - 1] = '\n';
	int fd = open(k, O_WRONLY | O_APPEND | O_CLOEXEC, 0);  /* never O_CREAT: a missing /dev/kmsg is an error, not a file */
	long w = fd < 0 ? -errno : write(fd, m, (size_t)n);
	if (w < 0 && fd >= 0) w = -errno;
	if (fd >= 0) close(fd);
	if (w != n) say(LOG_ERR, who, "reboot: the %s could not be written to the kernel log (%ld)", what, w);
}

static void kmsg_note(const char *who, const char *why)
{
	char m[256];
	int n = snprintf(m, sizeof m, "<5>omci-ng: reboot requested by %s: %s\n", who, why && *why ? why : "no reason given");
	kmsg_put(who, m, n, "requester");
}

#if defined(__mips__)
static void line_leave(const char *who)
{
	const char *doc = persona_doc();
	if (!doc || !*doc) { say(LOG_ERR, who, "reboot: test build without OMNG_REBOOT_PERSONA_DOC: no line leave"); return; }
	struct omng_line_res r;
	const char *why = NULL;
	bool dg = omng_line_dying_gasp_wanted(doc, &why);
	if (why) say(LOG_NOTICE, who, "reboot: %s, so the Dying Gasp is %s", why, dg ? "announced" : "not announced");
	omng_line_leave_dev(who, OMNG_LINE_REBOOT, dg, &r);
	if (r.dg == OMNG_LINE_DG_OFF) return;               /* the persona's OEM announces nothing: 7.5.1's reset, nothing to say */
	char m[256];
	int n = snprintf(m, sizeof m, "<5>omci-ng: before the reboot: %s, the PON line %s\n", omng_line_dg_text(r.dg),
			 r.line_off ? "off" : r.line_asked ? "still on (switching it off failed)" : "left on");
	kmsg_put(who, m, n, "line leave");
}
#endif

void omng_reboot_run(const char *who, const char *why, u32 delay_s, u32 tick_ms)
{
	if (!tick_ms) tick_ms = 1000;
	for (u32 i = 0; i < delay_s; i++) mono_sleep_ms(tick_ms);   /* per second: delay_s * tick_ms would overflow a u32 */
	say(LOG_NOTICE, who, "rebooting (%s)", why);
	kmsg_note(who, why);                                  /* step 2b */
#if defined(__mips__)
	line_leave(who);
#endif
	sync();
	watchdog_stop(who);                                   /* step 4 */
	clean_reboot(who);                                    /* step 5 */
	mono_sleep_ms(OMNG_REBOOT_SYSRQ_AFTER_S * tick_ms);
	say(LOG_ERR, who, "reboot: the clean reboot did not complete within %u s: sysrq-b", OMNG_REBOOT_SYSRQ_AFTER_S);
	sync();
	int r = -ENOENT;
	r = sysrq_b(who);                                     /* step 7 */
	if (r) say(LOG_ERR, who, "reboot: sysrq-b failed (%d); only the hardware watchdog is left", r);
	mono_sleep_ms(5 * tick_ms);                            /* sysrq-b does not return on the unit */
	say(LOG_ERR, who, "reboot: the unit is still up after sysrq-b");
}

/* the detached process: own session, no inherited fd (the caller's pipes, locks, sockets), stdio on /dev/null, every
 * signal at its default except SIGHUP (ignored) and nothing blocked */
static void detach(void)
{
	slog_close();
	for (int fd = 0; fd < 1024; fd++) close(fd);
	int n = open("/dev/null", O_RDWR, 0);
	if (n == 0) { dup2(0, 1); dup2(0, 2); }
	setsid();
	for (int s = 1; s < 32; s++)                          /* SIGKILL / SIGSTOP (MIPS 9 / 23) refuse it: harmless */
		signal(s, s == SIGHUP ? SIG_IGN : SIG_DFL);
	sigset_t none;
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
}

int omng_reboot_start(const char *who, const char *why, u32 delay_s, u32 tick_ms)
{
	char w[48], y[160];                                   /* copies: the child must not depend on the caller's memory */
	strlcpy(w, who ? who : "omng", sizeof w);
	strlcpy(y, why ? why : "", sizeof y);
	int pid = fork();
	if (pid < 0) return -errno;
	if (pid == 0) {                                       /* intermediate: exits at once, so the reset process is init's */
		int gc = fork();
		if (gc == 0) {
			detach();
			omng_reboot_run(w, y, delay_s, tick_ms);
			_exit(1);
		}
		_exit(gc < 0 ? 1 : 0);
	}
	int st = proc_wait(pid, 10000);
	if (st < 0) return st;
	return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -EAGAIN;
}
