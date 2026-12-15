/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_MOD_H
#define NGD_MOD_H

#include "base/base.h"
#include "slog/slog.h"
#include <pthread.h>

struct ngd_mod {
	const char *name;              /* the thread's name and the module's log tag ("sfp_i2c", "ocal") */
	int (*run)(int ctl_fd);        /* the module's loop: returns its exit code (a stoppable one after SIGTERM / EOF on ctl) */
	bool to_log;                   /* the module's console goes to the log (the supervisor) or to fd 1 / 2 (a sandbox) */
	bool stoppable;                /* run() returns on SIGTERM: joined at the stop */
	void (*reap)(void);            /* NULL, or: collect the module's own DETACHED children that exited (its loop does it while it
	                                * runs) — the host calls it through ngd_mod_reap_idle while the loop is NOT running */
	/* the host's, zero-initialised */
	int ctl[2];
	int done_fd[2];                /* one byte when run() returned: its read end is pollable (ngd_mod_done_fd) */
	pthread_t th;
	bool started;
	int done;                      /* __atomic: run() returned */
	int rc;
	struct slog_thread lt;
};

/* Start the module's thread (every signal blocked in it). 0, or -errno (logged by the caller). */
int ngd_mod_start(struct ngd_mod *m);
/* Hand the module one of its signals: 0, -EPIPE when it is not running, -EAGAIN when its control pipe is full. */
int ngd_mod_signal(struct ngd_mod *m, int sig);
/* Stop a stoppable module: SIGTERM, then wait up to wait_ms for its loop to return. Its exit code, or -ETIMEDOUT (the thread
 * is left; the process is about to end). A module that is not stoppable, or not running: 0 at once. */
int ngd_mod_stop(struct ngd_mod *m, u32 wait_ms);
/* A module that is not stoppable and whose loop returned: its (detached) thread is past its last use of m, so its four
 * descriptors are closed and it is no longer started (nothing left to poll or read). Anything else: nothing. */
void ngd_mod_release(struct ngd_mod *m);
/* a module's detached children (the EEPROM monitor's hand-over, its reboot) are reaped by the module's own loop
 * (kids[], sfp_io_rt.c) — so one still running when the loop ENDED (a crash, the stop, a module given up for the boot) stayed a
 * zombie until the process exited. The host calls this at each of its wake-ups (a child's SIGCHLD is one): while the loop is not
 * running, m->reap collects them (nothing else touches the module's kids[] then); while it runs, it does nothing.
 * (ngd_mod_reap_idle, below ngd_mod_running.) */
/* readable once the module's loop returned (or ended: a module that failed to start) — a host polls it instead of waking up
 * to look; -1 when not started */
static inline int ngd_mod_done_fd(const struct ngd_mod *m) { return m->started ? m->done_fd[0] : -1; }
static inline bool ngd_mod_running(const struct ngd_mod *m)
{
	return m->started && !__atomic_load_n(&m->done, __ATOMIC_ACQUIRE);
}
static inline void ngd_mod_reap_idle(struct ngd_mod *m)
{
	if (m->reap && !ngd_mod_running(m)) m->reap();
}
/* The process-wide dispositions every host sets once, before starting a module: SIGPIPE ignored (a module writing to a FIFO
 * whose reader left — ocal's ack — gets EPIPE instead of ending the whole process). */
void ngd_mod_process_init(void);

int ngd_mod_host_main(struct ngd_mod *m);

#endif
