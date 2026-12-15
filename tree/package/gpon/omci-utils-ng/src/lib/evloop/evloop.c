/* SPDX-License-Identifier: GPL-2.0-only */
/* evloop.c — the poll() event loop (fds, drift-free timers, signals through the self-pipe) and the signal self-pipe. */
#include "evloop/evloop.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <unistd.h>
#include "mono/mono.h"
#include <poll.h>

/* ================================================================================== the signal self-pipe */
static int sigpipe_fds[2] = { -1, -1 };

static void sigpipe_handler(int sig)
{
	int e = errno;                 /* a handler must not change the interrupted code's errno */
	u8 b = (u8)sig;
	(void)!write(sigpipe_fds[1], &b, 1);                 /* async-signal-safe: one syscall, no state */
	errno = e;
}

int selfpipe_install(const int *sigs, u32 n)
{
	if (sigpipe_fds[0] < 0 && pipe2(sigpipe_fds, O_NONBLOCK | O_CLOEXEC)) return -errno;
	for (u32 i = 0; i < n; i++)
		if (sigaction(sigs[i], &(struct sigaction){ .sa_handler = sigpipe_handler, .sa_flags = SA_RESTART }, NULL))
			return -errno;
	return 0;
}

int selfpipe_fd(void) { return sigpipe_fds[0]; }

int selfpipe_next(void)
{
	u8 b;
	if (sigpipe_fds[0] < 0) return 0;
	return read(sigpipe_fds[0], &b, 1) == 1 ? b : 0;
}

/* ================================================================================== event loop */
void evloop_init(struct evloop *l) { memset(l, 0, sizeof *l); }

int evloop_add_fd(struct evloop *l, int fd, short events, evloop_fd_cb cb, void *ctx)
{
	for (u32 i = 0; i < l->nfd; i++)
		if (l->pfd[i].fd == fd) { l->pfd[i].events = events; l->fcb[i] = cb; l->fctx[i] = ctx; return 0; }
	if (l->nfd == EVLOOP_MAX_FDS) return -ENOSPC;
	l->pfd[l->nfd].fd = fd;
	l->pfd[l->nfd].events = events;
	l->pfd[l->nfd].revents = 0;
	l->fcb[l->nfd] = cb;
	l->fctx[l->nfd] = ctx;
	l->nfd++;
	return 0;
}

int evloop_del_fd(struct evloop *l, int fd)
{
	for (u32 i = 0; i < l->nfd; i++)
		if (l->pfd[i].fd == fd) {
			l->nfd--;
			l->pfd[i] = l->pfd[l->nfd];
			l->fcb[i] = l->fcb[l->nfd];
			l->fctx[i] = l->fctx[l->nfd];
			return 0;
		}
	return -ENOENT;
}

int evloop_timer(struct evloop *l, u32 first_ms, u32 period_ms, evloop_timer_cb cb, void *ctx)
{
	for (int i = 0; i < EVLOOP_MAX_TIMERS; i++)
		if (!l->t[i].on) {
			l->t[i].due = mono_ms() + first_ms;
			l->t[i].period = period_ms;
			l->t[i].cb = cb;
			l->t[i].ctx = ctx;
			l->t[i].on = true;
			return i;
		}
	return -ENOSPC;
}

void evloop_timer_cancel(struct evloop *l, int id)
{
	if (id >= 0 && id < EVLOOP_MAX_TIMERS) l->t[id].on = false;
}

static void loop_sig_cb(void *ctx, int fd, short rev)
{
	struct evloop *l = ctx;
	(void)fd; (void)rev;
	for (int s; (s = selfpipe_next()) != 0;)
		if (l->scb) l->scb(l->sctx, s);
}

void evloop_on_signal(struct evloop *l, evloop_sig_cb cb, void *ctx)
{
	l->scb = cb;
	l->sctx = ctx;
	if (selfpipe_fd() >= 0) evloop_add_fd(l, selfpipe_fd(), POLLIN, loop_sig_cb, l);
}

int evloop_run(struct evloop *l)
{
	while (!l->stop) {
		u64 now = mono_ms(), next = ~(u64)0;
		if (mono_error()) return mono_error();   /* without a clock every timer is due at every turn */
		for (int i = 0; i < EVLOOP_MAX_TIMERS; i++)
			if (l->t[i].on && l->t[i].due < next) next = l->t[i].due;
		int to = next == ~(u64)0 ? -1 : next <= now ? 0 : (int)MIN(next - now, 0x7fffffffu);
		int n = poll(l->pfd, l->nfd, to);
		if (n < 0 && errno != EINTR) return -errno;
		if (n > 0) {
			/* callbacks may add/remove fds: re-find each by fd, never trust an index across a callback */
			struct pollfd snap[EVLOOP_MAX_FDS];
			u32 ns = l->nfd;
			memcpy(snap, l->pfd, sizeof(snap[0]) * ns);
			for (u32 i = 0; i < ns && !l->stop; i++) {
				if (!snap[i].revents) continue;
				for (u32 j = 0; j < l->nfd; j++)
					if (l->pfd[j].fd == snap[i].fd) { l->fcb[j](l->fctx[j], snap[i].fd, snap[i].revents); break; }
			}
		}
		now = mono_ms();
		for (int i = 0; i < EVLOOP_MAX_TIMERS && !l->stop; i++) {
			if (!l->t[i].on || l->t[i].due > now) continue;
			if (l->t[i].period) {
				l->t[i].due += l->t[i].period;
				if (l->t[i].due <= now) l->t[i].due = now + l->t[i].period;   /* stalled: skip, no burst */
			} else {
				l->t[i].on = false;
			}
			l->t[i].cb(l->t[i].ctx, i);
		}
	}
	return 0;
}
