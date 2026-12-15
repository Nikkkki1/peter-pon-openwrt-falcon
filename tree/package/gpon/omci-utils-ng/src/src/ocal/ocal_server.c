/* SPDX-License-Identifier: GPL-2.0-only */
#include "ocal.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <pthread.h>

#define OC_PIPE_DIR "/tmp/pipe"
#define OC_REQ_MAX 64000u          /* lib_cli's memset(buf,0,64000) request buffer */
#define OC_QUIT_WAIT_MS 10000u     /* how long a pipe loop that ended goes on waking the others (pipes_wake) */

struct oc_pipe { int fd; int num; const char *name; };

static void mkfifos(const char *name, int num)
{
	char path[128];
	static const char *const sfx[] = { "cmd", "ack", "event", "dump" };
	for (int i = 0; i < 4; i++) {
		snprintf(path, sizeof path, OC_PIPE_DIR "/%s_%d_%s", name, num, sfx[i]);
		int r = mkfifo(path, 0777);
		if (r < 0) r = -errno;
		(void)r;                   /* EEXIST and every other error are accepted silently, as IFXOS_PipeCreate */
	}
}

/* one tPipe_N loop. No heap (the tools' no-heap convention): each pipe owns its 64 KiB request + 16 KiB reply buffer in .bss. */
static char g_req[3][OC_REQ_MAX];
static char g_reply[3][GPON_CLI_BUF];

static struct slog_thread pipe_log[3];

/* `quit` sets g_quit once; each pipe loop sees it at its top and returns, its g_ended[i] then set */
static int g_quit;                 /* __atomic */
static int g_ended[3];             /* __atomic: pipe i's loop returned (or its thread never started) */
static int g_npipes;
static const char *g_name;

void oc_server_quit(void) { __atomic_store_n(&g_quit, 1, __ATOMIC_SEQ_CST); }

/* A pipe loop waits in open(cmd) for a writer or in open(ack) for a reader: opening the other end without blocking and closing
 * it at once lets that open return — the loop goes round (an empty request; a reply nobody reads: EPIPE, SIGPIPE is ignored)
 * and sees the quit. Nothing is read, so a client reading its reply from the same FIFO loses none of it. Every 50 ms (a loop
 * poked before it reached open() blocks in it afterwards), until every loop returned or OC_QUIT_WAIT_MS passed (a client that
 * holds its cmd end open keeps that loop in read(); oc_server_run's join then waits for it). */
static void pipes_wake(void)
{
	u64 end = mono_ms() + OC_QUIT_WAIT_MS;
	for (;;) {
		bool all = true;
		for (int i = 0; i < g_npipes; i++) {
			if (__atomic_load_n(&g_ended[i], __ATOMIC_ACQUIRE)) continue;
			all = false;
			for (int k = 0; k < 2; k++) {
				char path[128];
				snprintf(path, sizeof path, OC_PIPE_DIR "/%s_%d_%s", g_name, i, k ? "ack" : "cmd");
				int f = open(path, (k ? O_RDONLY : O_WRONLY) | O_NONBLOCK | O_CLOEXEC);
				if (f >= 0) close(f);
			}
		}
		if (all || mono_ms() >= end) return;
		mono_sleep_ms(50);
	}
}

static void *pipe_thread(void *arg)
{
	struct oc_pipe *pp = arg;
	bool own_log = pp->num > 0 && pipe_log[pp->num].tag;
	if (own_log) slog_thread(&pipe_log[pp->num]);
	char cmdpath[128], ackpath[128];
	snprintf(cmdpath, sizeof cmdpath, OC_PIPE_DIR "/%s_%d_cmd", pp->name, pp->num);
	snprintf(ackpath, sizeof ackpath, OC_PIPE_DIR "/%s_%d_ack", pp->name, pp->num);

	char *buf = g_req[pp->num];
	char *reply = g_reply[pp->num];

	while (!__atomic_load_n(&g_quit, __ATOMIC_SEQ_CST)) {
		int c = open(cmdpath, O_RDONLY | O_CLOEXEC);          /* blocking: waits for a writer */
		if (c < 0) { mono_sleep_ms(50); continue; }
		memset(buf, 0, OC_REQ_MAX);
		u32 off = 0;
		for (;;) {
			long n = read(c, buf + off, OC_REQ_MAX - 1 - off);
			if (n < 0) n = -errno;
			if (n <= 0) break;                          /* EOF (all writers closed) or error */
			off += (u32)n;
			if (off >= OC_REQ_MAX - 1) break;
		}
		close(c);
		if (off == 0) { mono_sleep_ms(50); continue; }        /* no data: reopen (matches n<1 -> sleep 50) */

		strbuf out;
		sb_init(&out, reply, GPON_CLI_BUF);
		oc_dispatch(pp->fd, buf, &out);

		int a = open(ackpath, O_WRONLY | O_CLOEXEC);          /* blocking: waits for a reader */
		if (a < 0) continue;
		io_write_all(a, out.buf, out.len);
		close(a);
	}
	__atomic_store_n(&g_ended[pp->num], 1, __ATOMIC_RELEASE);
	pipes_wake();
	if (own_log) slog_thread(NULL);                       /* its log stream ends with it (pipe 0's is the module's) */
	return 0;
}

int oc_server_run(int optic_fd, const char *name, int npipes)
{
	mkdir(OC_PIPE_DIR, 0777);                             /* IFXOS_PipeCreate: mkdir 040777, EEXIST ok */
	if (npipes < 1) npipes = 1;
	if (npipes > 3) npipes = 3;
	static struct oc_pipe pipes[3];
	g_name = name;
	g_npipes = npipes;
	__atomic_store_n(&g_quit, 0, __ATOMIC_SEQ_CST);
	for (int i = 0; i < npipes; i++) {
		mkfifos(name, i);
		pipes[i].fd = optic_fd;
		pipes[i].num = i;
		pipes[i].name = name;
		__atomic_store_n(&g_ended[i], 0, __ATOMIC_RELEASE);
	}
	/* pipe 0 runs on THIS thread (so the process has a running thread even if pthread_create were to fail);
	 * pipes 1..n-1 each get their own thread. */
	pthread_t th[3];
	bool started[3] = { false };
	bool logs = slog_console_logs();                       /* this (pipe 0's) thread: the module's, inside the supervisor */
	for (int i = 1; i < npipes; i++) {
		if (logs) {
			pipe_log[i].tag = name;                     /* "ocal": the server's name is the module's (omci_ngd.c mods[]) */
			pipe_log[i].to_log = true;
		}
		started[i] = pthread_create(&th[i], 0, pipe_thread, &pipes[i]) == 0;
		if (!started[i]) __atomic_store_n(&g_ended[i], 1, __ATOMIC_RELEASE);   /* nothing to wake or to join */
	}
	pipe_thread(&pipes[0]);                                  /* returns after `quit`, the other loops ending (pipes_wake) */
	for (int i = 1; i < npipes; i++)
		if (started[i]) pthread_join(th[i], NULL);
	return 0;
}
