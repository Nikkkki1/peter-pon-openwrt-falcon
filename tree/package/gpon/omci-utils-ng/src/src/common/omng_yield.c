/* SPDX-License-Identifier: GPL-2.0-only */
#include "omng_yield.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* CLOCK_MONOTONIC in ms; a failing clock returns UINT64_MAX — past every deadline, so a wait ends with its timeout (never
 * waits for ever: the reason lib/mono exists) */
static u64 now_ms(void)
{
	struct timespec t;
	if (clock_gettime(CLOCK_MONOTONIC, &t))
		return UINT64_MAX;
	return (u64)t.tv_sec * 1000u + (u64)t.tv_nsec / 1000000u;
}

static void sleep_ms(u32 ms)
{
	struct timespec t = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };
	(void)nanosleep(&t, NULL);                               /* a signal ends it early: the caller's loop re-checks */
}

/* a small file into buf (NUL-terminated): its length, or < 0 */
static long read_small(const char *path, char *buf, size_t cap)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	long n;
	if (fd < 0)
		return -errno;
	n = (long)read(fd, buf, cap - 1);
	if (n < 0)
		n = -errno;
	(void)close(fd);
	buf[n > 0 ? n : 0] = 0;
	return n;
}

static long write_small(int fd, const char *s, size_t n)
{
	size_t done = 0;
	while (done < n) {
		ssize_t w = write(fd, s + done, n - done);
		if (w < 0) {
			if (errno == EINTR)
				continue;
			return -errno;
		}
		done += (size_t)w;
	}
	return (long)done;
}

static bool name_ok(const char *n)
{
	size_t l = n ? strlen(n) : 0;
	if (l < 1 || l > 15)
		return false;
	for (size_t i = 0; i < l; i++)
		if (!((n[i] >= 'a' && n[i] <= 'z') || (n[i] >= '0' && n[i] <= '9') || n[i] == '_'))
			return false;
	return true;
}

/* a decimal of at most 10 digits (u64: a 32-bit long cannot hold 10), then a space or the end */
static const char *num(const char *p, u64 *v)
{
	u64 x = 0;
	int n = 0;
	while (*p >= '0' && *p <= '9' && n < 10)
		x = x * 10u + (u64)(*p++ - '0'), n++;
	if (!n || (*p && *p != ' ' && *p != '\n'))
		return NULL;
	*v = x;
	return *p == ' ' ? p + 1 : p;
}

int omng_yield_parse_ack(const char *s, struct omng_yield_ans *ans)
{
	size_t ml = strlen(OMNG_YIELD_MAGIC);
	u64 id, a, f, av;
	const char *p;
	if (!s || strncmp(s, OMNG_YIELD_MAGIC, ml) || s[ml] != ' ')
		return -EINVAL;
	p = s + ml + 1;
	if (!(p = num(p, &id)) || !(p = num(p, &a)) || !(p = num(p, &f)) || !(p = num(p, &av)))
		return -EINVAL;
	if (*p && *p != '\n')
		return -EINVAL;
	if (id > 0xffffffffu || a > 0x7fffffffu || f > 0x7fffffffu || av > 0x7fffffffu)
		return -EINVAL;
	ans->id = (u32)id;
	ans->asked_kb = (long)a;
	ans->freed_kb = (long)f;
	ans->avail_kb = (long)av;
	return 0;
}

long omng_yield_logger_pid(const char *lock, const char *proc)
{
	char b[64], p[96];
	long n = read_small(lock, b, sizeof b), pid = 0;
	if (n <= 0)
		return 0;
	for (long i = 0; i < n && b[i] >= '0' && b[i] <= '9' && pid < 100000000L; i++)
		pid = pid * 10 + (b[i] - '0');
	if (pid <= 1)
		return 0;
	/* /proc/<pid>/stat: "<pid> (<comm>) <state> …" — the name AND the state: a logger killed but not yet reaped by procd is a
	   zombie (Z) whose comm still reads pon_watch, and it will never answer */
	char st[160];
	snprintf(p, sizeof p, "%s/%ld/stat", proc, pid);
	n = read_small(p, st, sizeof st);
	if (n <= 0)
		return 0;
	const char *o = strchr(st, '('), *c = strrchr(st, ')');
	if (!o || !c || c < o || (size_t)(c - o - 1) != strlen("pon_watch") || strncmp(o + 1, "pon_watch", (size_t)(c - o - 1)))
		return 0;
	if (c[1] != ' ' || c[2] == 'Z' || c[2] == 'X' || c[2] == 'x' || !c[2])
		return 0;
	return pid;
}

int omng_yield_ask(const char *dir, const char *lock, const char *proc, const char *name, u32 kb, u32 wait_ms,
		   struct omng_yield_ans *ans)
{
	char req[256], tmp[256], ack[256], line[96], got[128];
	static u32 seq;
	u64 t0 = now_ms(), live_at, now;
	u32 id;
	int fd, r, n;
	long w;
	memset(ans, 0, sizeof *ans);
	if (!dir || !lock || !proc || !name_ok(name) || !kb || kb > 0x7fffffffu)
		return -EINVAL;
	if (snprintf(req, sizeof req, "%s/%s.req", dir, name) >= (int)sizeof req ||
	    snprintf(tmp, sizeof tmp, "%s/.%s.req.tmp", dir, name) >= (int)sizeof tmp ||
	    snprintf(ack, sizeof ack, "%s/%s.ack", dir, name) >= (int)sizeof ack)
		return -EINVAL;
	if (!omng_yield_logger_pid(lock, proc))
		return -ESRCH;                                  /* no logger: nothing to ask, no wait */
	id = ((u32)getpid() << 16) ^ (u32)(t0 & 0xffffu) ^ (++seq << 8);
	if (!id)
		id = 1;
	(void)unlink(ack);                                      /* an earlier request's answer: never read as this one's */
	n = snprintf(line, sizeof line, OMNG_YIELD_MAGIC " %u %u\n", id, kb);
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0) {
		r = -errno;
		return r == -ENOENT ? -ESRCH : r;                 /* no directory: no logger ever made it */
	}
	w = write_small(fd, line, (size_t)n);
	r = close(fd);
	if (w != n || r) {
		(void)unlink(tmp);
		return w < 0 ? (int)w : -EIO;
	}
	if (rename(tmp, req)) {
		r = -errno;
		(void)unlink(tmp);
		return r;
	}
	ans->id = id;
	ans->asked_kb = kb;
	live_at = t0 + OMNG_YIELD_LIVE_MS;
	for (;;) {
		long g = read_small(ack, got, sizeof got);
		struct omng_yield_ans a;
		now = now_ms();
		if (g > 0 && !omng_yield_parse_ack(got, &a) && a.id == id) {
			(void)unlink(ack);
			*ans = a;
			ans->waited_ms = (u32)(now - t0);
			return 0;
		}
		if (now - t0 >= wait_ms) {
			r = -ETIMEDOUT;
			break;
		}
		if (now >= live_at) {                           /* a logger killed while we wait: end the wait now */
			live_at = now + OMNG_YIELD_LIVE_MS;
			if (!omng_yield_logger_pid(lock, proc)) {
				r = -ESRCH;
				break;
			}
		}
		sleep_ms(OMNG_YIELD_POLL_MS);
	}
	(void)unlink(req);                                      /* nobody served it: a later logger must not free for nobody */
	ans->waited_ms = (u32)(now_ms() - t0);
	return r;
}
