/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_EVLOOP_H
#define LIB_EVLOOP_H

#include "base/base.h"
#include <poll.h>
#include <signal.h>

/* The self-pipe: selfpipe_install() makes each listed signal write its number (one byte) to a nonblocking pipe whose read end
 * selfpipe_fd() returns — poll it (evloop_on_signal does), selfpipe_next() drains one. The handler is async-signal-safe (one
 * write, errno kept) and installed with musl's sigaction (posix_spawn resets it in a child), SA_RESTART. */
int selfpipe_install(const int *sigs, u32 n);
int selfpipe_fd(void);
int selfpipe_next(void);                                     /* signal number, 0 if none pending */

#define EVLOOP_MAX_FDS 16
#define EVLOOP_MAX_TIMERS 16
typedef void (*evloop_fd_cb)(void *ctx, int fd, short revents);
typedef void (*evloop_timer_cb)(void *ctx, int timer_id);
typedef void (*evloop_sig_cb)(void *ctx, int sig);
struct evloop {
	struct pollfd pfd[EVLOOP_MAX_FDS];
	evloop_fd_cb fcb[EVLOOP_MAX_FDS];
	void *fctx[EVLOOP_MAX_FDS];
	u32 nfd;
	struct { u64 due; u32 period; evloop_timer_cb cb; void *ctx; bool on; } t[EVLOOP_MAX_TIMERS];
	evloop_sig_cb scb;
	void *sctx;
	bool stop;
};
void evloop_init(struct evloop *l);
int evloop_add_fd(struct evloop *l, int fd, short events, evloop_fd_cb cb, void *ctx);
int evloop_del_fd(struct evloop *l, int fd);
/* Returns a timer id (>= 0). period_ms 0 = one-shot. Periodic timers do not drift (due += period) and never fire in bursts
 * after a stall (they skip to the next future slot). */
int evloop_timer(struct evloop *l, u32 first_ms, u32 period_ms, evloop_timer_cb cb, void *ctx);
void evloop_timer_cancel(struct evloop *l, int id);
void evloop_on_signal(struct evloop *l, evloop_sig_cb cb, void *ctx);   /* requires selfpipe_install */
int evloop_run(struct evloop *l);   /* until evloop_stop; 0 or -errno (incl. mono_error(): no timers without a clock) */
static inline void evloop_stop(struct evloop *l) { l->stop = true; }

#endif
