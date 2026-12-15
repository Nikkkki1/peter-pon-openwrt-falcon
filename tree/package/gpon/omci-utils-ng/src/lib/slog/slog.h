/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_SLOG_H
#define LIB_SLOG_H

#include "base/base.h"
#include <syslog.h>             /* LOG_* priorities and facilities */

#define SLOG_PID 1          /* append [pid] to the tag */
#define SLOG_STDERR 2       /* also copy to fd 2 ("TAG: MSG\n") */
void slog_open(const char *tag, int flags, int facility);
void slog(int pri, const char *fmt, ...) ATTR_PRINTF(2, 3);
void vslog(int pri, const char *fmt, va_list ap);
/* logger(1)-compatible entry: `logger -t TAG -p fac.sev MSG` == slog_logger("TAG", "fac.sev", "MSG") — no [pid] (logger
 * without -i), even in a process whose slog_open asked for one. */
int slog_logger(const char *tag, const char *prio_spec, const char *msg);
int slog_parse_priority(const char *spec, int *pri);         /* "daemon.info", "user.err", "6", ... */
void slog_close(void);
void slog_set_socket(const char *path);                      /* tests only; default "/dev/log" */

/* the lines one log STREAM dropped on a full /dev/log queue and has not reported yet (slog.c); a module thread's is kept across
 * the re-use of its structure */
struct slog_lost {
	u32 n;                      /* lines dropped since the last report taken */
	u32 since, last;            /* mono_ms() (low 32 bits) of the first and the last of them */
	u32 told;                   /* mono_ms() (low 32 bits, never 0) of the last report taken; 0 = none yet */
	int pid;                    /* the process that counted them: a fork()ed child does not report its parent's */
	int busy;                   /* the pid of the process one of whose threads is sending the report; 0 = nobody */
};
struct slog_thread {
	const char *tag;
	bool to_log;
	int sock;                   /* its socket + 1; 0 = none (a zero-initialised structure holds none) */
	u32 len[2];                 /* the console's pending partial line, per stream (stdout, stderr) */
	char buf[2][1024];
	struct slog_lost lost;      /* this thread's own count of dropped lines: its own stream, its own report */
	struct slog_thread *kept_next;  /* slog.c's: the process's list of ended streams that kept a count (linked once) */
	int kept;                   /* slog.c's: on that list */
};
void slog_thread(struct slog_thread *t);
/* The CONSOLE of the calling thread: fd 1 / fd 2 as dprintf (every program, every thread without slog_thread or with
 * to_log false) — or, in a to_log module thread, its log lines as above. */
void slog_cprintf(int fd, const char *fmt, ...) ATTR_PRINTF(2, 3);
/* true in a to_log module thread: a module that prints through C stdio (ocal) sends its console through slog_vcprintf
 * there, and keeps its stdio (and its buffering) everywhere else */
bool slog_console_logs(void);
void slog_vcprintf(int fd, const char *fmt, va_list ap);
void slog_set_kmsg(const char *path);                        /* tests only; default "/dev/kmsg" (NULL = no fallback) */

#endif
