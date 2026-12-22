// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the simulator transport (tr.h) — the same primitives against a simulated module: a local directory tree that a
 * helper program drives (the tests' module simulator; the environment variable PONF_SIM_ENV names it). The helper is started once
 * per connection as `<helper> <tree> <login> <password>` (it checks them, as sshd does) and spoken to through a pair of pipes, one request at a time:
 *
 *   request    "RUN <command bytes> <stdin bytes> <limit ms>\n" <command> <stdin>
 *   answer     "OUT <exit code> <stdout bytes> <stderr bytes> <timed out 0|1>\n" <stdout> <stderr>, or
 *              "DROP <stdout bytes> <stderr bytes>\n" <stdout> <stderr>: the session ended in the middle (what arrived is handed
 *              over, then the connection is lost, as an SSH session that drops delivers what it got)
 *
 * The helper runs the command as the module would (a shell, the tree in place of / for the paths a module has) and enforces the
 * limit itself; this side waits the limit plus a margin and, past it, ends the helper (the connection is then lost, as an SSH
 * connection that stops answering is). Linux and macOS only: the tests run there.
 */
#include "tr.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifndef _WIN32
#include <unistd.h>
#include <spawn.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
extern char **environ;
#endif

#ifdef _WIN32
int tr_sim_open(struct transport *t, const char *dir, const char *login, const char *password, unsigned timeout_ms)
{
	t->kind = "sim";
	snprintf(t->err, sizeof t->err, "the simulated module runs on Linux and macOS only");
	return -1;
}
#else

struct sim {
	pid_t pid;
	int to, from;           /* our ends: the helper's stdin, its stdout */
};

#define SIM_MARGIN_MS 10000u

static int write_all(int fd, const void *p, size_t n)
{
	const uint8_t *b = p;
	while (n) {
		ssize_t w = write(fd, b, n);
		if (w < 0 && errno == EINTR)
			continue;
		if (w <= 0)
			return -1;
		b += w;
		n -= (size_t)w;
	}
	return 0;
}

/* n bytes from fd before the deadline: 0, -1 error / end of file, -2 deadline */
static int read_all(int fd, void *p, size_t n, uint64_t deadline)
{
	uint8_t *b = p;
	while (n) {
		uint64_t now = now_ms();
		if (now >= deadline)
			return -2;
		struct pollfd pf = { fd, POLLIN, 0 };
		int k = poll(&pf, 1, (int)(deadline - now));
		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			return k == 0 ? -2 : -1;
		ssize_t r = read(fd, b, n);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			return -1;
		b += r;
		n -= (size_t)r;
	}
	return 0;
}

static void sim_close(struct transport *t)
{
	struct sim *s = t->impl;
	if (!s)
		return;
	if (s->to >= 0)
		close(s->to);
	if (s->from >= 0)
		close(s->from);
	if (s->pid > 0) {
		int st;
		uint64_t dl = now_ms() + 3000;
		while (waitpid(s->pid, &st, WNOHANG) == 0) {
			if (now_ms() > dl) {
				kill(s->pid, SIGKILL);
				waitpid(s->pid, &st, 0);
				break;
			}
			sleep_ms(20);
		}
	}
	free(s);
	t->impl = NULL;
}

static void sim_lost(struct transport *t, const char *why)
{
	struct sim *s = t->impl;
	snprintf(t->err, sizeof t->err, "the simulated module %s", why);
	t->lost = true;
	if (s->pid > 0)
		kill(s->pid, SIGKILL);
}

static int sim_run(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, tr_sink sink,
		   void *sctx, struct tr_res *r)
{
	struct sim *s = t->impl;
	char hdr[128];
	int hl = snprintf(hdr, sizeof hdr, "RUN %zu %zu %u\n", strlen(cmd), inlen, timeout_ms);
	if (write_all(s->to, hdr, (size_t)hl) || write_all(s->to, cmd, strlen(cmd)) || (inlen && write_all(s->to, in, inlen))) {
		sim_lost(t, "stopped taking requests");
		return -1;
	}
	uint64_t dl = now_ms() + timeout_ms + SIM_MARGIN_MS;
	char line[128];
	size_t ln = 0;
	for (;;) {
		int k = read_all(s->from, line + ln, 1, dl);
		if (k) {
			sim_lost(t, k == -2 ? "did not answer in time" : "ended");
			return -1;
		}
		if (line[ln] == '\n' || ln + 2 >= sizeof line)
			break;
		ln++;
	}
	line[ln] = 0;
	int rc = -1, to = 0;
	size_t on, en;
	/* DROP: the simulated module's session ended in the middle of the command — what it had sent, then nothing */
	bool drop = sscanf(line, "DROP %zu %zu", &on, &en) == 2;
	if (!drop && sscanf(line, "OUT %d %zu %zu %d", &rc, &on, &en, &to) != 4) {
		sim_lost(t, "answered something that is not an answer");
		return -1;
	}
	uint8_t *ob = xmalloc(on + 1), *eb = xmalloc(en + 1);
	if ((on && read_all(s->from, ob, on, dl)) || (en && read_all(s->from, eb, en, dl))) {
		free(ob);
		free(eb);
		sim_lost(t, "stopped in the middle of an answer");
		return -1;
	}
	if (sink) {
		if (on)
			sink(sctx, ob, on);           /* the whole answer is already here: a sink that stops changes nothing */
	} else
		buf_add(&r->out, ob, on);
	buf_add(&r->err, eb, en);
	free(ob);
	free(eb);
	if (drop) {
		sim_lost(t, "dropped the connection");
		return -1;
	}
	r->rc = rc;
	r->timed_out = to != 0;
	return 0;
}

static const struct tr_ops sim_ops = { sim_run, sim_close };

int tr_sim_open(struct transport *t, const char *dir, const char *login, const char *password, unsigned timeout_ms)
{
	t->kind = "sim";
	const char *helper = getenv(PONF_SIM_ENV);
	if (!helper || !*helper) {
		snprintf(t->err, sizeof t->err, "a simulated module needs its helper program named in %s", PONF_SIM_ENV);
		return -1;
	}
	int a[2], b[2];
	if (pipe(a))
		goto fail;
	if (pipe(b)) {
		close(a[0]);
		close(a[1]);
		goto fail;
	}
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_adddup2(&fa, a[0], 0);
	posix_spawn_file_actions_adddup2(&fa, b[1], 1);
	posix_spawn_file_actions_addclose(&fa, a[1]);
	posix_spawn_file_actions_addclose(&fa, b[0]);
	char *argv[] = { (char *)helper, (char *)dir, (char *)(login ? login : "root"), (char *)(password ? password : ""), NULL };
	pid_t pid;
	int e = posix_spawnp(&pid, helper, &fa, NULL, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	close(a[0]);
	close(b[1]);
	if (e) {
		close(a[1]);
		close(b[0]);
		snprintf(t->err, sizeof t->err, "the simulator %s could not be started (%s)", helper, strerror(e));
		return -1;
	}
	struct sim *s = xcalloc(1, sizeof *s);
	s->pid = pid;
	s->to = a[1];
	s->from = b[0];
	t->impl = s;
	t->ops = &sim_ops;
	/* the helper says it has the tree before anything is asked */
	char line[64];
	size_t ln = 0;
	uint64_t dl = now_ms() + timeout_ms + SIM_MARGIN_MS;
	while (ln + 1 < sizeof line) {
		if (read_all(s->from, line + ln, 1, dl)) {
			snprintf(t->err, sizeof t->err, "the simulator did not start on %s", dir);
			tr_close(t);
			return -1;
		}
		if (line[ln] == '\n')
			break;
		ln++;
	}
	line[ln] = 0;
	if (strcmp(line, "READY")) {
		snprintf(t->err, sizeof t->err, "the simulator refused %s: %s", dir, line);
		tr_close(t);
		return -1;
	}
	return 0;
fail:
	snprintf(t->err, sizeof t->err, "no pipe for the simulator");
	return -1;
}
#endif
