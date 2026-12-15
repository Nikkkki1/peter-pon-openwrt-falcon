/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd_mod.h"
#include "evloop/evloop.h"
#include "mono/mono.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/prctl.h>

static void *mod_thread(void *arg)
{
	struct ngd_mod *m = arg;
	char nm[16];
	strlcpy(nm, m->name, sizeof nm);
	(void)prctl(PR_SET_NAME, nm, 0, 0, 0);
	m->lt.tag = m->name;
	m->lt.to_log = m->to_log;
	slog_thread(&m->lt);
	m->rc = m->run(m->ctl[0]);
	slog_thread(NULL);                               /* its log stream ends: its last count said, its socket closed */
	u8 b = 1;
	(void)!write(m->done_fd[1], &b, 1);
	/* LAST: once `done` reads 1 the host may close done_fd (ngd_mod_release: a detached thread is never joined) */
	__atomic_store_n(&m->done, 1, __ATOMIC_RELEASE);
	return NULL;
}

void ngd_mod_process_init(void)
{
	signal(SIGPIPE, SIG_IGN);
}

static void mod_fds_close(struct ngd_mod *m)
{
	close(m->ctl[0]);
	close(m->ctl[1]);
	close(m->done_fd[0]);
	close(m->done_fd[1]);
	m->ctl[0] = m->ctl[1] = m->done_fd[0] = m->done_fd[1] = -1;
}

int ngd_mod_start(struct ngd_mod *m)
{
	sigset_t all, old;
	pthread_attr_t at;
	int r;
	if (m->started) return 0;
	if (pipe2(m->ctl, O_NONBLOCK | O_CLOEXEC)) return -errno;
	if (pipe2(m->done_fd, O_NONBLOCK | O_CLOEXEC)) {
		r = -errno;
		close(m->ctl[0]);
		close(m->ctl[1]);
		return r;
	}
	__atomic_store_n(&m->done, 0, __ATOMIC_RELEASE);
	sigfillset(&all);
	pthread_sigmask(SIG_SETMASK, &all, &old);        /* the thread starts with every signal blocked */
	pthread_attr_init(&at);
	r = -pthread_create(&m->th, &at, mod_thread, m);
	pthread_attr_destroy(&at);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	if (r) {
		mod_fds_close(m);
		return r;
	}
	m->started = true;
	if (!m->stoppable) pthread_detach(m->th);
	return 0;
}

int ngd_mod_signal(struct ngd_mod *m, int sig)
{
	u8 b = (u8)sig;
	if (!ngd_mod_running(m)) return -EPIPE;
	long w = write(m->ctl[1], &b, 1);
	if (w == 1) return 0;
	return w < 0 && errno != EAGAIN ? -errno : -EAGAIN;
}

int ngd_mod_stop(struct ngd_mod *m, u32 wait_ms)
{
	if (!m->started || !m->stoppable) return 0;
	if (ngd_mod_running(m)) (void)ngd_mod_signal(m, SIGTERM);
	u64 end = mono_ms() + wait_ms;
	while (ngd_mod_running(m)) {
		if (mono_ms() >= end) return -ETIMEDOUT;
		mono_sleep_ms(10);
	}
	pthread_join(m->th, NULL);
	m->started = false;
	mod_fds_close(m);
	return m->rc;
}

void ngd_mod_release(struct ngd_mod *m)
{
	if (!m->started || m->stoppable || ngd_mod_running(m)) return;
	m->started = false;
	mod_fds_close(m);
}
