// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the simulator transport (tr.h) — the same primitives against a simulated module: a local directory tree that a
 * helper program drives (the tests' module simulator; the environment variable PONF_SIM_ENV names it). The helper is started once
 * per connection as `<helper> <tree> <login> <password>` (it checks them, as sshd does) and spoken to through a pair of pipes, one request at a time:
 *
 *   request    "RUN <command bytes> <stdin bytes> <limit ms>\n" <command> <stdin> (limit 0: none)
 *   answer     as the command runs, any number of "O <bytes>\n" <stdout> and "E <bytes>\n" <stderr>, then
 *              "END <exit code> <timed out 0|1>\n", or "DROP\n": the session ended in the middle (what arrived before it was
 *              handed over, then the connection is lost, as an SSH session that drops delivers what it got)
 *
 * The helper runs the command as the module would (a shell, the tree in place of / for the paths a module has) and enforces the
 * limit itself; this side waits the limit plus a margin and, past it, ends the helper (the connection is then lost, as an SSH
 * connection that stops answering is). The stillness limit is this side's, as over SSH. Linux and macOS only: the tests run there.
 */
#include "tr.h"
#include "bar.h"
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#ifndef _WIN32
#include <unistd.h>
#include <spawn.h>
#include <poll.h>
#include <fcntl.h>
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
	char *dir, *login, *password;               /* what it was started with */
};

#define SIM_MARGIN_MS 10000u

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
	free(s->dir);
	free(s->login);
	free(s->password);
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

/* the whole frames at the start of in handed over: 0 more to come, 1 the command ended (r, or *drop), -1 not an answer */
static int frames(struct buf *in, tr_sink sink, void *sctx, struct tr_res *r, bool *drop)
{
	size_t at = 0;
	int ret = 0;
	while (!ret && at < in->n) {
		const char *l = (const char *)in->p + at, *e = memchr(l, '\n', in->n - at);
		size_t n, head;
		char kind;
		int to;
		if (!e)
			break;
		head = (size_t)(e - l) + 1;
		if (!strncmp(l, "DROP\n", 5)) {
			*drop = true;
			ret = 1;
		} else if (sscanf(l, "END %d %d", &r->rc, &to) == 2) {
			r->timed_out = to != 0;
			ret = 1;
		} else if (sscanf(l, "%c %zu", &kind, &n) == 2 && (kind == 'O' || kind == 'E')) {
			if (in->n - at - head < n)
				break;
			bar_bytes(kind == 'O' ? BAR_GOT : BAR_NONE, n);
			if (kind == 'E')
				buf_add(&r->err, l + head, n);
			else if (!sink)
				buf_add(&r->out, l + head, n);
			else if (n)
				sink(sctx, l + head, n);      /* a sink that stops changes nothing here */
			head += n;
		} else
			ret = -1;
		at += head;
	}
	memmove(in->p, in->p + at, in->n - at);
	in->n -= at;
	return ret;
}

/* a command ended before its time: over SSH its channel is closed and the next one opens on the same connection; here the helper
 * is one command's, so it is ended (the command sees the end of its input) and started again on the same module */
static int sim_end_command(struct transport *t)
{
	struct sim *s = t->impl;
	char *dir = xstrdup(s->dir), *login = xstrdup(s->login), *password = xstrdup(s->password);
	sim_close(t);
	if (tr_sim_open(t, dir, login, password, 15000))
		t->lost = true;
	free(dir);
	free(login);
	free(password);
	tr_stopped(t);                                  /* (says so in t->err) */
	return -1;
}

static int sim_run(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, unsigned still_ms,
		   tr_sink sink, void *sctx, struct tr_res *r)
{
	struct sim *s = t->impl;
	struct buf req = { 0 }, got = { 0 };
	static char b[65536];
	buf_printf(&req, "RUN %zu %zu %u\n%s", strlen(cmd), inlen, timeout_ms, cmd);
	size_t head = req.n, sent = 0;
	uint64_t moved = now_ms(), dl = timeout_ms ? moved + timeout_ms + SIM_MARGIN_MS : UINT64_MAX;
	const char *lost = NULL;
	bool drop = false;
	int end = 0;
	while (!end && !lost) {
		bool more = sent < head + inlen;
		struct pollfd pf[2] = { { s->from, POLLIN, 0 }, { s->to, POLLOUT, 0 } };
		int k = poll(pf, more ? 2 : 1, 200);
		bool progress = false;
		if (k > 0 && more && pf[1].revents) {
			bool h = sent < head;
			ssize_t w = h ? write(s->to, req.p + sent, head - sent)
				      : write(s->to, (const char *)in + (sent - head), inlen - (sent - head) < 16384 ? inlen - (sent - head) : 16384);
			if (w > 0) {
				sent += (size_t)w;
				progress = true;
				if (!h)
					bar_bytes(BAR_SENT, (size_t)w);
			} else if (w < 0 && errno != EAGAIN && errno != EINTR)
				lost = "stopped taking requests";
		}
		if (k > 0 && pf[0].revents) {
			ssize_t n = read(s->from, b, sizeof b);
			if (n > 0) {
				progress = true;
				buf_add(&got, b, (size_t)n);
				end = frames(&got, sink, sctx, r, &drop);
			} else if (n == 0 || (errno != EAGAIN && errno != EINTR))
				lost = "ended";
		}
		if (progress)
			moved = now_ms();
		else if (still_ms && now_ms() - moved >= still_ms) {
			buf_free(&req);
			buf_free(&got);
			tr_still(t, still_ms);
			return -1;
		} else if (now_ms() > dl)
			lost = "did not answer in time";
		if (!end && !lost && tr_stopped(t)) {
			buf_free(&req);
			buf_free(&got);
			return sim_end_command(t);
		}
	}
	buf_free(&req);
	buf_free(&got);
	if (end < 0)
		lost = "answered something that is not an answer";
	if (drop)
		lost = "dropped the connection";
	if (lost) {
		sim_lost(t, lost);
		return -1;
	}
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
	s->dir = xstrdup(dir);
	s->login = xstrdup(login ? login : "root");
	s->password = xstrdup(password ? password : "");
	s->to = a[1];
	s->from = b[0];
	fcntl(s->to, F_SETFL, O_NONBLOCK);              /* (what the helper has not taken yet is seen, not waited for) */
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
