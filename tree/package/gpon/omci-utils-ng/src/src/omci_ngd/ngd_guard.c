/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd.h"
#include "ngd_drv.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>

static struct ngd_guard *guard;
static int dev_fd[2] = { -1, -1 };

static const char usage_text[] =
	"usage: ngd_guard --parent PID --page FD [--onu FD] [--optic FD]\n"
	"  omci_ngd's stall guardian. omci_ngd starts it itself, handing over its event handles; it is not run by hand.\n"
	"  It watches omci_ngd's heartbeat and, when omci_ngd stops reading its driver events (stopped, blocked or stuck), stops\n"
	"  the drivers queueing events for it, so its event queue never overflows.\n"
	"  --parent PID   omci_ngd's process id: the guardian ends when that process ends\n"
	"  --page FD      the descriptor of the shared page that carries omci_ngd's heartbeat\n"
	"  --onu FD       the descriptor of omci_ngd's /dev/onu0 event handle\n"
	"  --optic FD     the descriptor of omci_ngd's /dev/optic0 event handle (at least one of the two)\n";

static int usage_error(const char *what, const char *arg)
{
	dprintf(2, "ngd_guard: %s%s%s\n", what, arg ? ": " : "", arg ? arg : "");
	dprintf(2, "usage: ngd_guard --parent PID --page FD [--onu FD] [--optic FD]   (ngd_guard --help: what it is)\n");
	return 2;
}

static void guard_suspend(u32 now)
{
	for (int d = 0; d < 2; d++)
		if (dev_fd[d] >= 0) ngd_drv_suspend(d, dev_fd[d]);
	__atomic_store_n(&guard->suspended_at, now, __ATOMIC_RELAXED);
	__atomic_store_n(&guard->suspended, 1u, __ATOMIC_RELEASE);
}

#ifdef NGD_SANDBOX
static u32 sbx_guard_delay;

static u32 sbx_guard_delay_ms(void)
{
	char b[16];
	long n = io_read_file("./guard.delay", b, sizeof b - 1);
	u32 v = 0;
	if (n <= 0) return 0;
	b[n] = 0;
	while (n > 0 && (b[n - 1] == '\n' || b[n - 1] == ' ')) b[--n] = 0;
	return parse_u32_full(b, 10, &v) == 0 && v <= 10000u ? v : 0;
}
#endif

static _Noreturn void guard_loop(int parent)
{
	for (;;) {
		u32 beat = __atomic_load_n(&guard->beat_ms, __ATOMIC_RELAXED), now = (u32)mono_ms(), age = ngd_guard_age(now, beat);
		if (getppid() != parent) _exit(0);
		if (__atomic_load_n(&guard->suspended, __ATOMIC_ACQUIRE)) {   /* wait for the daemon to re-enable */
			mono_sleep_ms(NGD_EV_GUARD_MS);
			continue;
		}
		if (age >= NGD_EV_STALL_MS) {                   /* no heartbeat for 3.5 s: suspend before any burst */
			guard_suspend(now);
			continue;
		}
		if (dev_fd[NGD_DEV_ONU] < 0) {
			mono_sleep_ms(NGD_EV_STALL_MS - age + 10u);
			continue;
		}
		u32 d0 = __atomic_load_n(&guard->drained, __ATOMIC_ACQUIRE);
		/* wait for ONU data, at most until the daemon could first be declared stalled */
		struct pollfd p = { dev_fd[NGD_DEV_ONU], POLLIN, 0 };
		int r = poll(&p, 1, (int)(NGD_EV_STALL_MS - age) + 10);
		if (r <= 0 || !(p.revents & POLLIN)) continue;
#ifdef NGD_SANDBOX
		if (sbx_guard_delay) mono_sleep_ms(sbx_guard_delay);
#endif
		/* data is pending. A live daemon wakes on the same clone and drains it within milliseconds: if after
		 * NGD_EV_GRACE_MS there is still data and the daemon has finished no ONU drain since before the poll, it is not
		 * reading -> suspend. */
		mono_sleep_ms(NGD_EV_GRACE_MS);
		p.revents = 0;
		r = poll(&p, 1, 0);
		if (r > 0 && (p.revents & POLLIN) && __atomic_load_n(&guard->drained, __ATOMIC_ACQUIRE) == d0)
			guard_suspend((u32)mono_ms());
	}
}

/* a descriptor number: 0 .. NGD_GUARD_FD_MAX */
static bool fd_arg(const char *s, int *out)
{
	u32 v;
	if (parse_u32_full(s, 10, &v) || v > NGD_GUARD_FD_MAX) return false;
	*out = (int)v;
	return true;
}

int main(int argc, char **argv, char **envp)
{
	static const int sigs[] = { SIGTERM, SIGINT, SIGHUP, SIGCHLD, SIGUSR1, SIGUSR2 };
	int parent = -1, page = -1;
	sigset_t none;
	void *p;
	(void)envp;
#ifdef NGD_SANDBOX
	if (argc > 1 && str_eq(argv[1], "ngd_guard")) {   /* TEST BUILD: exec'd as <tree>/usr/sbin/omng ngd_guard … */
		argc--;
		argv++;
	}
#endif
	if (argc == 2 && (str_eq(argv[1], "--help") || str_eq(argv[1], "-h"))) {
		io_write_str(1, usage_text);
		return 0;
	}
	if (argc < 2) return usage_error("no arguments (omci_ngd starts the guardian itself)", NULL);
	for (int i = 1; i < argc; i++) {
		const char *o = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
		int *dst = str_eq(o, "--page") ? &page : str_eq(o, "--onu") ? &dev_fd[NGD_DEV_ONU] :
			   str_eq(o, "--optic") ? &dev_fd[NGD_DEV_OPTIC] : NULL;
		if (str_eq(o, "--parent")) {
			u32 pv;
			if (!v) return usage_error("--parent needs a process id", NULL);
			if (parse_u32_full(v, 10, &pv) || pv < 2u || pv > 0x3fffffffu)
				return usage_error("--parent is not a process id", v);
			parent = (int)pv;
		} else if (dst) {
			if (!v) return usage_error("this option needs a descriptor number", o);
			if (!fd_arg(v, dst)) return usage_error("not a descriptor number", v);
		} else {
			return usage_error("unknown argument", o);
		}
		i++;
	}
	if (parent < 0) return usage_error("--parent is missing", NULL);
	if (page < 0) return usage_error("--page is missing", NULL);
	if (dev_fd[0] < 0 && dev_fd[1] < 0) return usage_error("--onu or --optic is missing", NULL);
	if (page == dev_fd[0] || page == dev_fd[1] || dev_fd[0] == dev_fd[1])
		return usage_error("the descriptors must differ", NULL);
	prctl(1 /* PR_SET_PDEATHSIG */, SIGKILL, 0, 0, 0);
	if (getppid() != parent) return 0;                    /* the daemon is already gone (or this is not its child) */
	for (u32 i = 0; i < ARRAY_LEN(sigs); i++) signal(sigs[i], SIG_DFL);
	memset(&none, 0, sizeof none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	p = mmap(NULL, NGD_GUARD_PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, page, 0);
	if (p == MAP_FAILED) {
		dprintf(2, "ngd_guard: cannot map the heartbeat page: %s\n", strerror(errno));
		return 1;
	}
	guard = p;
	if (__atomic_load_n(&guard->magic, __ATOMIC_ACQUIRE) != NGD_GUARD_MAGIC) {
		io_write_str(2, "ngd_guard: the heartbeat page is not one this guardian knows (omci_ngd and omng from different builds?)\n");
		return 3;
	}
	/* nothing but the two handles stays open (the mapping keeps the page) */
#ifdef NGD_SANDBOX
	sbx_guard_delay = sbx_guard_delay_ms();
#endif
	for (int fd = 0; fd < 1024; fd++)
		if (fd != dev_fd[0] && fd != dev_fd[1]) close(fd);
	__atomic_store_n(&guard->ready, 1u, __ATOMIC_RELEASE);
	guard_loop(parent);
}
