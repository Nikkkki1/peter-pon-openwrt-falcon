/* SPDX-License-Identifier: GPL-2.0-only */
/* proc.c — process start, bounded wait and stdout capture (proc.h), over musl.
 *
 * proc_spawn is musl's posix_spawn (CLONE_VM|CLONE_VFORK on its own stack, every signal blocked around
 * it, the handlers sigaction installed reset in the child, an exec failure REPORTED as the error, the child reaped). What
 * posix_spawn cannot express stays here: a bare name is searched in PROC_PATH — a FIXED list, never the caller's PATH (musl's
 * posix_spawnp reads the caller's PATH) — before the call, with execvp's rule (EACCES remembered, ENOENT/ENOTDIR skipped);
 * and the bounded wait with TERM / grace / KILL / reap. */
#define _GNU_SOURCE            /* posix_spawn_file_actions_* are POSIX; pidfd via syscall() */
#include "base/base.h"
#include "proc/proc.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <spawn.h>
#include <sys/syscall.h>

/* ================================================================================== spawn */
static const char *const default_envp[] = { "PATH=" PROC_PATH, NULL };

/* a bare name -> its path in PROC_PATH: the first regular file with execute permission; 0, or -errno as execvp would
 * report it (EACCES if a candidate was found but not executable, else ENOENT, or the first other error) */
static int spawn_search(const char *prog, char *path, size_t cap)
{
	const char *dirs = PROC_PATH;
	int r = -ENOENT;
	while (*dirs) {
		const char *colon = strchr(dirs, ':');
		u32 dl = colon ? (u32)(colon - dirs) : (u32)strlen(dirs);
		strbuf sb;
		sb_init(&sb, path, (u32)cap);
		sb_putn(&sb, dirs, dl);
		sb_putc(&sb, '/');
		sb_puts(&sb, prog);
		if (sb_ok(&sb)) {
			struct stat st;
			if (stat(path, &st) == 0) {
				if (S_ISREG(st.st_mode) && access(path, X_OK) == 0) return 0;
				r = -EACCES;                              /* found but not executable (execvp rule) */
			} else if (errno == EACCES) {
				r = -EACCES;
			} else if (errno != ENOENT && errno != ENOTDIR) {
				return -errno;
			}
		}
		dirs += dl;
		if (*dirs == ':') dirs++;
	}
	return r;
}

static int add_redirect(posix_spawn_file_actions_t *fa, int want, int target)
{
	if (want == PROC_INHERIT) return 0;
	if (want == PROC_NULL)
		return posix_spawn_file_actions_addopen(fa, target, "/dev/null", target == 0 ? O_RDONLY : O_WRONLY, 0);
	return posix_spawn_file_actions_adddup2(fa, want, target);   /* want == target: kept across exec (CLOEXEC cleared) */
}

/* the child's start (proc.h): an empty signal mask, every signal at its default, and the session when asked */
static int spawn_attr(posix_spawnattr_t *at, bool setsid)
{
	sigset_t none, all;
	int r;
	if ((r = posix_spawnattr_init(at))) return r;
	sigemptyset(&none);
	sigfillset(&all);                                         /* SIGKILL / SIGSTOP in it: the kernel ignores them */
	if ((r = posix_spawnattr_setsigmask(at, &none)) || (r = posix_spawnattr_setsigdefault(at, &all)) ||
	    (r = posix_spawnattr_setflags(at, (short)(POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF |
						  (setsid ? POSIX_SPAWN_SETSID : 0))))) {
		posix_spawnattr_destroy(at);
		return r;
	}
	return 0;
}

int proc_spawn(const char *const argv[], const char *const envp[], const struct proc_io *io, const struct proc_opt *opt)
{
	char path[256];
	const char *prog;
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t at;
	pid_t pid;
	int r;
	if (!argv || !argv[0] || !*argv[0]) return -EINVAL;
	u32 nkeep = opt ? opt->nkeep : 0;
	if (nkeep && !opt->keep) return -EINVAL;
	prog = argv[0];
	if (!strchr(prog, '/')) {
		r = spawn_search(prog, path, sizeof path);
		if (r) return r;
		prog = path;
	}
	bool fas = io || nkeep;
	if (fas) {
		if ((r = posix_spawn_file_actions_init(&fa))) return -r;
		if (io && !(r = add_redirect(&fa, io->in, 0)) && !(r = add_redirect(&fa, io->out, 1)))
			r = add_redirect(&fa, io->err, 2);
		for (u32 i = 0; !r && i < nkeep; i++)
			r = opt->keep[i] < 0 ? EBADF : posix_spawn_file_actions_adddup2(&fa, opt->keep[i], opt->keep[i]);
		if (r) {
			posix_spawn_file_actions_destroy(&fa);
			return -r;
		}
	}
	if ((r = spawn_attr(&at, opt && opt->setsid))) {
		if (fas) posix_spawn_file_actions_destroy(&fa);
		return -r;
	}
	r = posix_spawn(&pid, prog, fas ? &fa : NULL, &at, (char *const *)argv, (char *const *)(envp ? envp : default_envp));
	posix_spawnattr_destroy(&at);
	if (fas) posix_spawn_file_actions_destroy(&fa);
	return r ? -r : (int)pid;
}

#ifdef PROC_TEST_HOOKS
static int wait_pidfd_off;     /* proc_wait_pidfd_set(false): the fallback is forced */
static u32 wait_sleeps;        /* back-off sleeps taken by proc_wait (0 while the child runs when the pidfd path ran) */
static u32 wait_sleeps_exited;

void proc_wait_pidfd_set(bool on) { wait_pidfd_off = !on; }
u32 proc_wait_backoff_sleeps(void) { return wait_sleeps; }
u32 proc_wait_backoff_sleeps_exited(void) { return wait_sleeps_exited; }
#define PROC_TEST(...) __VA_ARGS__
#else
#define PROC_TEST(...)
#endif

static long wait4_nohang(int pid, int *st) { long w = waitpid(pid, st, WNOHANG); return w < 0 ? -errno : w; }
static long wait4_block(int pid, int *st) { long w = waitpid(pid, st, 0); return w < 0 ? -errno : w; }

static int pidfd_open_(int pid)
{
#ifdef SYS_pidfd_open
	PROC_TEST(if (wait_pidfd_off) return -ENOSYS;)
	long r = syscall(SYS_pidfd_open, pid, 0);
	return r < 0 ? -errno : (int)r;
#else
	(void)pid;
	return -ENOSYS;
#endif
}

/* poll the pidfd until the child has exited or the deadline: 1 = exited (not yet reaped), 0 = deadline, < 0 = error */
static int pidfd_wait(int pfd, u64 deadline)
{
	int r = io_poll_one(pfd, POLLIN, deadline);
	if (r > 0) return 1;
	return r;
}

/* one non-blocking reap: pid = reaped (*st), 0 = still running, < 0 = error (not EINTR) */
static long reap_nohang(int pid, int *st)
{
	long w;
	do w = wait4_nohang(pid, st); while (w == -EINTR);
	return w;
}

int proc_wait(int pid, int timeout_ms)
{
	int st = 0;
	long w;
	if (timeout_ms < 0) {
		do w = wait4_block(pid, &st); while (w == -EINTR);
		return w < 0 ? (int)w : st;
	}
	u64 deadline = mono_ms() + (u32)timeout_ms;
	int pfd = pidfd_open_(pid);
	PROC_TEST(bool exited = false;)   /* the pidfd said the child has exited: a back-off below only waits for the reap */
	if (pfd >= 0) {
		for (int ready = 0;;) {
			w = reap_nohang(pid, &st);
			if (w == pid) { close(pfd); return st; }
			if (w < 0) { close(pfd); return (int)w; }
			if (ready > 2) { close(pfd); pfd = -1; break; }
			int p = pidfd_wait(pfd, deadline);
			if (p == 0) break;                       /* deadline */
			if (p < 0) { close(pfd); pfd = -1; break; }   /* poll failed: the back-off loop finishes the wait */
			ready++;
			PROC_TEST(exited = true;)                /* the KERNEL said so (not this loop's choice to fall back) */
		}
	}
	if (pfd < 0) {
		u32 backoff = 1;
		for (;;) {
			w = wait4_nohang(pid, &st);
			if (w == pid) return st;
			if (w < 0 && w != -EINTR) return (int)w;
			u64 now = mono_ms();
			if (now >= deadline) break;
			PROC_TEST(wait_sleeps++; wait_sleeps_exited += exited;)
			mono_sleep_ms(MIN(backoff, (u32)(deadline - now)));
			if (backoff < 20) backoff *= 2;
		}
	}
	/* timeout: TERM, grace (500 ms), KILL, and ALWAYS reap */
	kill(pid, SIGTERM);
	if (pfd >= 0) {
		struct pollfd pp = { pfd, POLLIN, 0 };     /* a RELATIVE 500 ms: the grace holds with a failing clock too */
		int p;
		do p = poll(&pp, 1, 500); while (p < 0 && errno == EINTR);
		close(pfd);
		if (p != 0 && reap_nohang(pid, &st) == pid) return -ETIMEDOUT;
	} else {
		for (int i = 0; i < 50; i++) {
			w = wait4_nohang(pid, &st);
			if (w == pid) return -ETIMEDOUT;
			PROC_TEST(wait_sleeps++;)
			mono_sleep_ms(10);
		}
	}
	kill(pid, SIGKILL);
	do w = wait4_block(pid, &st); while (w == -EINTR);
	return -ETIMEDOUT;
}

long proc_capture_ex(const char *const argv[], const char *const envp[], int err, char *buf, size_t cap, int timeout_ms,
		     int *status, bool *truncated)
{
	int p[2];
	if (truncated) *truncated = false;
	if (cap == 0) return -EINVAL;
	buf[0] = 0;
	if (pipe2(p, O_CLOEXEC)) return -errno;
	struct proc_io io = { PROC_NULL, p[1], err == PROC_STDOUT ? p[1] : err };
	int pid = proc_spawn(argv, envp, &io, NULL);
	close(p[1]);
	if (pid < 0) { close(p[0]); return pid; }
	u64 start = mono_ms();
	u64 deadline = timeout_ms < 0 ? ~(u64)0 : start + (u32)timeout_ms;
	size_t got = 0;
	bool overflow = false, timed_out = false;
	for (;;) {
		int ev = io_poll_one(p[0], POLLIN, deadline);
		if (ev == 0) { timed_out = true; break; }
		if (ev < 0) break;
		char tmp[256];
		char *dst = got < cap - 1 ? buf + got : tmp;
		size_t room = got < cap - 1 ? cap - 1 - got : sizeof tmp;
		ssize_t n = read(p[0], dst, room);
		if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
		if (n <= 0) break;
		if (dst == tmp) overflow = true;                    /* drain so the child never blocks on a full pipe */
		else got += (size_t)n;
	}
	close(p[0]);
	buf[got] = 0;
	int left = -1;
	if (timeout_ms >= 0) {
		u64 now = mono_ms();
		left = timed_out ? 0 : (int)(deadline > now ? deadline - now : 0);
	}
	int st = proc_wait(pid, left);
	if (status) *status = st;
	if (truncated) *truncated = overflow;
	return st < 0 ? st : (long)got;
}

long proc_capture(const char *const argv[], char *buf, size_t cap, int timeout_ms, int *status)
{
	bool tr;
	int st;
	long r = proc_capture_ex(argv, NULL, PROC_INHERIT, buf, cap, timeout_ms, &st, &tr);
	if (r < 0) return r;
	if (status) *status = st;
	return tr ? -ENOBUFS : r;
}

