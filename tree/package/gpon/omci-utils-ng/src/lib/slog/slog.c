/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "slog/slog.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/socket.h>
#include <time.h>

static struct {
	char tag[48];
	int flags, facility, fd;
	const char *sock, *kmsg;
	struct slog_lost lost;                                  /* the process-wide stream's dropped lines (head comment) */
} L = { "rt", 0, LOG_USER, -1, "/dev/log", "/dev/kmsg", { 0 } };

static __thread struct slog_thread *T;
/* the current stream's socket, -1 = none (a module thread keeps it + 1 in `sock`, so a zero-initialised structure holds none) */
static int sock_get(void) { return T ? T->sock - 1 : L.fd; }
static void sock_set(int fd)
{
	if (T) T->sock = fd + 1;
	else L.fd = fd;
}
static const char *cur_tag(void) { return T ? T->tag : L.tag; }
static struct slog_lost *cur_lost(void) { return T ? &T->lost : &L.lost; }

void slog_set_socket(const char *path) { slog_close(); L.sock = path; }
void slog_set_kmsg(const char *path) { L.kmsg = path; }

void slog_open(const char *tag, int flags, int facility)
{
	if (tag) strlcpy(L.tag, tag, sizeof L.tag);
	L.flags = flags;
	L.facility = facility & ~7;
}

void slog_close(void)
{
	int fd = sock_get();
	if (fd >= 0) close(fd);
	sock_set(-1);
}

static int log_connect(void)
{
	if (sock_get() >= 0) return 0;
	int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (fd < 0) return -errno;
	int r = io_unix_connect(fd, L.sock);
	if (r) { close(fd); return r; }
	sock_set(fd);
	return 0;
}

static void stamp(char out[16])
{
	static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	time_t t = time(NULL);
	struct tm tm;
	if (!gmtime_r(&t, &tm)) memset(&tm, 0, sizeof tm);     /* 64-bit time_t: never fails before year 2^31 */
	snprintf(out, 16, "%.3s %2u %02u:%02u:%02u", mon + (unsigned)tm.tm_mon % 12u * 3, (unsigned)tm.tm_mday,
		    (unsigned)tm.tm_hour, (unsigned)tm.tm_min, (unsigned)tm.tm_sec);
}

#define KMSG_LINE_MAX 992      /* LOG_LINE_MAX on 3.10 (1024 - PREFIX_MAX 32); 6.12's PRINTKRB_RECORD_MAX is 1024 */

/* line = "<PRI>" (plen bytes) + 16 bytes of stamp + "TAG[PID]: MSG"; written as "<PRI>TAG[PID]: MSG". 0 = written. */
static int log_kmsg(const char *line, u32 plen, u32 len)
{
	char k[KMSG_LINE_MAX];
	u32 n = 0;
	if (!L.kmsg || len < plen + 16) return -ENOENT;
	for (u32 i = 0; i < len && n < sizeof k - 1; i++) {
		if (i >= plen && i < plen + 16) continue;
		k[n++] = line[i] == '\n' ? ' ' : line[i];
	}
	k[n++] = '\n';                                          /* the kernel drops it; a test's regular file keeps lines */
	int fd = open(L.kmsg, O_WRONLY | O_APPEND | O_NONBLOCK | O_NOCTTY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	long w = write(fd, k, n);
	int r = w < 0 ? -errno : 0;
	close(fd);
	return r;
}

/* "<PRI>Mmm dd hh:mm:ss TAG[PID]: " into sb; *plen = the length of "<PRI>" */
static void line_head(strbuf *sb, int pri, const char *ts, u32 *plen)
{
	sb_printf(sb, "<%d>", pri);
	*plen = sb->len;
	sb_printf(sb, "%s %s", ts, cur_tag());
	if (L.flags & SLOG_PID) sb_printf(sb, "[%d]", getpid());
	sb_puts(sb, ": ");
}

/* ---- dropped lines: counted per stream, said once (head comment) ---- */
#define REPORT_HOLD_MS 10000u

/* a count (or a report in flight) inherited across fork() belongs to the parent: the child starts its own */
static void lost_own(struct slog_lost *s, int pid)
{
	if (__atomic_load_n(&s->n, __ATOMIC_SEQ_CST) && __atomic_load_n(&s->pid, __ATOMIC_SEQ_CST) != pid)
		__atomic_store_n(&s->n, 0u, __ATOMIC_SEQ_CST);
	int b = __atomic_load_n(&s->busy, __ATOMIC_SEQ_CST);
	if (b && b != pid) __atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);
}

/* one line dropped on a full queue */
static void lost_count(struct slog_lost *s)
{
	int pid = getpid();
	u32 now = (u32)mono_ms();
	lost_own(s, pid);
	__atomic_store_n(&s->pid, pid, __ATOMIC_SEQ_CST);       /* before the count: a thread that sees n != 0 sees our pid */
	if (__atomic_fetch_add(&s->n, 1u, __ATOMIC_SEQ_CST) == 0) __atomic_store_n(&s->since, now, __ATOMIC_SEQ_CST);
	__atomic_store_n(&s->last, now, __ATOMIC_SEQ_CST);
}

enum { REP_SOCKET, REP_KMSG };
/* Offer the stream's report, without waiting, in front of a line (pri: the line's; the report is a warning of its facility).
 * 0: nothing to say, or the report was taken (the count is over) · 1: held (a report went out less than REPORT_HOLD_MS ago:
 * the line goes as usual) · -EAGAIN: no room (the caller drops and counts the line) · -EBUSY: another thread of the process
 * is sending it (the same) · another -errno: the socket is gone (the caller reconnects). at_exit: no hold. */
static int lost_report(struct slog_lost *s, int pri, const char *ts, int sink, bool at_exit)
{
	if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST)) return 0;
	int pid = getpid();
	lost_own(s, pid);
	if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST)) return 0;
	int idle = 0;
	if (!__atomic_compare_exchange_n(&s->busy, &idle, pid, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) return -EBUSY;
	u32 now = (u32)mono_ms(), told = __atomic_load_n(&s->told, __ATOMIC_SEQ_CST);
	int r = 1;
	if (at_exit || !told || now - told >= REPORT_HOLD_MS) {
		u32 n = __atomic_load_n(&s->n, __ATOMIC_SEQ_CST);
		u32 last = __atomic_load_n(&s->last, __ATOMIC_SEQ_CST);
		u32 span = last - __atomic_load_n(&s->since, __ATOMIC_SEQ_CST), ago = now - last;
		char line[320];
		strbuf sb;
		u32 plen;
		sb_init(&sb, line, sizeof line);
		line_head(&sb, (pri & ~7) | LOG_WARNING, ts, &plen);
		sb_printf(&sb, "%u log lines were dropped in %u.%u s, the last %u.%u s ago: the log daemon did not take them in time",
			  n, span / 1000u, span / 100u % 10u, ago / 1000u, ago / 100u % 10u);
		if (sink == REP_KMSG) {
			r = log_kmsg(line, plen, sb.len);
		} else {
			long w = send(sock_get(), line, sb.len, MSG_DONTWAIT | MSG_NOSIGNAL);
			r = w < 0 ? -errno : 0;
		}
		if (r == 0) {
			/* lines other threads dropped while it went out start the next count */
			if (__atomic_sub_fetch(&s->n, n, __ATOMIC_SEQ_CST))
				__atomic_store_n(&s->since, __atomic_load_n(&s->last, __ATOMIC_SEQ_CST), __ATOMIC_SEQ_CST);
			__atomic_store_n(&s->told, now ? now : 1u, __ATOMIC_SEQ_CST);
		}
	}
	__atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);
	return r;
}

/* the current stream's count, offered once more without the hold: its end (head comment) */
static void last_report(void)
{
	struct slog_lost *s = cur_lost();
	if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST)) return;
	char ts[16];
	stamp(ts);
	int r = log_connect() ? -ENOTCONN : lost_report(s, L.facility, ts, REP_SOCKET, true);
	if (r < 0 && r != -EAGAIN && r != -EBUSY) (void)lost_report(s, L.facility, ts, REP_KMSG, true);
}

/* The module streams that ENDED with a count their last report could not say (head comment): each structure linked once and
 * never unlinked (a structure outlives the process's exit, slog.h). Its next run says the count; at exit() the process's last
 * report takes what is still there. */
static struct slog_thread *kept;

static void keep_ended(struct slog_thread *t)
{
	if (!__atomic_load_n(&t->lost.n, __ATOMIC_SEQ_CST) || __atomic_exchange_n(&t->kept, 1, __ATOMIC_SEQ_CST)) return;
	struct slog_thread *h = __atomic_load_n(&kept, __ATOMIC_SEQ_CST);
	do t->kept_next = h;
	while (!__atomic_compare_exchange_n(&kept, &h, t, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
}

/* exit(): every count an ended stream still holds MOVES to the process's stream (taken from the structure as lost_report takes
 * a count: under its busy mark, so it is said once), with its first and last drop, so S and A stay true */
static void take_kept(void)
{
	int pid = getpid();
	struct slog_lost *d = &L.lost;
	for (struct slog_thread *t = __atomic_load_n(&kept, __ATOMIC_SEQ_CST); t; t = t->kept_next) {
		struct slog_lost *s = &t->lost;
		int idle = 0;
		lost_own(s, pid);                               /* a fork()ed child does not say its parent's */
		if (!__atomic_load_n(&s->n, __ATOMIC_SEQ_CST) ||
		    !__atomic_compare_exchange_n(&s->busy, &idle, pid, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST))
			continue;
		u32 n = __atomic_load_n(&s->n, __ATOMIC_SEQ_CST);
		u32 since = __atomic_load_n(&s->since, __ATOMIC_SEQ_CST), last = __atomic_load_n(&s->last, __ATOMIC_SEQ_CST);
		lost_own(d, pid);
		__atomic_store_n(&d->pid, pid, __ATOMIC_SEQ_CST);
		u32 had = __atomic_fetch_add(&d->n, n, __ATOMIC_SEQ_CST);
		if (!had || (s32)(since - __atomic_load_n(&d->since, __ATOMIC_SEQ_CST)) < 0) __atomic_store_n(&d->since, since, __ATOMIC_SEQ_CST);
		if (!had || (s32)(last - __atomic_load_n(&d->last, __ATOMIC_SEQ_CST)) > 0) __atomic_store_n(&d->last, last, __ATOMIC_SEQ_CST);
		__atomic_sub_fetch(&s->n, n, __ATOMIC_SEQ_CST);
		__atomic_store_n(&s->busy, 0, __ATOMIC_SEQ_CST);
	}
}

/* exit(): the process-wide stream's end */
__attribute__((destructor)) static void slog_exit_report(void)
{
	struct slog_thread *t = T;
	T = NULL;                                               /* the process's stream, whichever thread calls exit() */
	take_kept();
	last_report();
	T = t;
}

/* A module thread's stream: the one it ends (its last report, its socket closed — the stream's owner closes what it
 * opened; a count the report could not say kept), then the one it takes. A structure that still holds a socket (a thread that
 * never ended its stream) has it closed here: one structure serves one thread at a time. */
void slog_thread(struct slog_thread *t)
{
	if (T) {
		last_report();
		slog_close();
		keep_ended(T);
	}
	T = NULL;
	if (t) {
		if (t->sock > 0) close(t->sock - 1);
		t->sock = 0;
		t->len[0] = t->len[1] = 0;
		__atomic_store_n(&t->lost.told, 0u, __ATOMIC_SEQ_CST);   /* a new run, no hold; the count it kept stays for its report */
	}
	T = t;
}

void vslog(int pri, const char *fmt, va_list ap)
{
	char line[1024];
	char ts[16];
	strbuf sb;
	u32 plen;
	if (!(pri & ~7)) pri |= L.facility;
	stamp(ts);
	sb_init(&sb, line, sizeof line);
	line_head(&sb, pri, ts, &plen);
	u32 hdr = sb.len;
	/* the message: formatted into the remaining room; truncation keeps the head. A failed format (-1: EOVERFLOW, EILSEQ) is
	 * an empty message — cast to u32 it read as the whole room, unwritten stack bytes sent as the line */
	int n = vsnprintf(line + sb.len, sizeof line - sb.len, fmt, ap);
	if (n < 0) n = 0;
	u32 len = sb.len + (u32)MIN((u32)n, (u32)(sizeof line - 1 - sb.len));
	while (len > hdr && line[len - 1] == '\n') len--;
	if (len > 1023) len = 1023;
	if (L.flags & SLOG_STDERR) {
		io_write_all(2, cur_tag(), strlen(cur_tag()));
		io_write_all(2, ": ", 2);
		io_write_all(2, line + hdr, len - hdr);
		io_write_all(2, "\n", 1);
	}
	struct slog_lost *lost = cur_lost();
	for (int attempt = 0; attempt < 2; attempt++) {
		if (log_connect()) break;                        /* no /dev/log, or nobody bound to it */
		long r = lost_report(lost, pri, ts, REP_SOCKET, false);  /* the count of earlier drops goes first */
		if (r == -EAGAIN || r == -EBUSY) {
			lost_count(lost);                       /* no room for the report: none for the line either */
			return;
		}
		if (r < 0) {
			slog_close();                           /* ECONNREFUSED/ENOTCONN: logd restarted */
			continue;
		}
		r = send(sock_get(), line, len, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (r < 0) r = -errno;
		if (r >= 0) return;
		if (r == -EAGAIN) {
			lost_count(lost);                       /* logd's queue full: drop and count, never wait */
			return;
		}
		slog_close();                                   /* ECONNREFUSED/ENOTCONN: logd restarted */
	}
	/* logd unreachable: the kernel log. Not a drop — the line is taken there; an earlier count rides in front of it. */
	(void)lost_report(lost, pri, ts, REP_KMSG, false);
	(void)log_kmsg(line, plen, len);
}

void slog(int pri, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vslog(pri, fmt, ap);
	va_end(ap);
}

/* the console of a to_log module thread: complete lines out, a partial one kept (procd's instance_stdio: one log line per '\n',
 * a full buffer sent as it is) */
static void con_lines(int s, int pri)
{
	char *b = T->buf[s];
	u32 start = 0;
	for (u32 i = 0; i < T->len[s]; i++) {
		if (b[i] != '\n') continue;
		slog(pri, "%.*s", (int)(i - start), b + start);
		start = i + 1;
	}
	if (start == 0 && T->len[s] == sizeof T->buf[s]) {    /* no newline in a full buffer: send it as one line */
		slog(pri, "%.*s", (int)T->len[s], b);
		start = T->len[s];
	}
	memmove(b, b + start, T->len[s] - start);
	T->len[s] -= start;
}

void slog_vcprintf(int fd, const char *fmt, va_list ap)
{
	if (!T || !T->to_log || (fd != 1 && fd != 2)) {
		vdprintf(fd, fmt, ap);
		return;
	}
	char tmp[1024];
	int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
	if (n <= 0) return;
	u32 left = MIN((u32)n, (u32)sizeof tmp - 1), off = 0;
	int s = fd == 2;
	while (left) {
		u32 k = MIN(left, (u32)sizeof T->buf[s] - T->len[s]);
		memcpy(T->buf[s] + T->len[s], tmp + off, k);
		T->len[s] += k;
		off += k;
		left -= k;
		con_lines(s, (s ? LOG_ERR : LOG_INFO));
	}
}

bool slog_console_logs(void) { return T && T->to_log; }

void slog_cprintf(int fd, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	slog_vcprintf(fd, fmt, ap);
	va_end(ap);
}

static const struct { const char *n; int v; } facs[] = {
	{ "kern", 0 }, { "user", 1 }, { "mail", 2 }, { "daemon", 3 }, { "auth", 4 }, { "syslog", 5 }, { "lpr", 6 },
	{ "news", 7 }, { "uucp", 8 }, { "cron", 9 }, { "authpriv", 10 }, { "ftp", 11 }, { "local0", 16 },
	{ "local1", 17 }, { "local2", 18 }, { "local3", 19 }, { "local4", 20 }, { "local5", 21 }, { "local6", 22 },
	{ "local7", 23 },
};
static const struct { const char *n; int v; } sevs[] = {
	{ "emerg", 0 }, { "panic", 0 }, { "alert", 1 }, { "crit", 2 }, { "err", 3 }, { "error", 3 }, { "warning", 4 },
	{ "warn", 4 }, { "notice", 5 }, { "info", 6 }, { "debug", 7 },
};

static int lookup(const char *s, u32 n, int which)
{
	u32 cnt = which ? ARRAY_LEN(sevs) : ARRAY_LEN(facs);
	for (u32 i = 0; i < cnt; i++) {
		const char *name = which ? sevs[i].n : facs[i].n;
		if (strlen(name) == n && strncmp(name, s, n) == 0) return which ? sevs[i].v : facs[i].v;
	}
	u32 v;
	char tmp[12];
	if (n == 0 || n >= sizeof tmp) return -1;
	memcpy(tmp, s, n);
	tmp[n] = 0;
	return parse_u32_full(tmp, 10, &v) ? -1 : (int)v;
}

/* busybox logger -p: "facility.level" or "level" (facility user) or a number */
int slog_parse_priority(const char *spec, int *pri)
{
	const char *dot = strchr(spec, '.');
	int fac = 1, sev;
	if (dot) {
		fac = lookup(spec, (u32)(dot - spec), 0);
		sev = lookup(dot + 1, (u32)strlen(dot + 1), 1);
		if (fac < 0 || fac > 23 || sev < 0 || sev > 7) return -EINVAL;
		*pri = fac << 3 | sev;
		return 0;
	}
	u32 v;
	if (!parse_u32_full(spec, 10, &v)) { *pri = (int)v; return 0; }
	sev = lookup(spec, (u32)strlen(spec), 1);
	if (sev < 0 || sev > 7) return -EINVAL;
	*pri = fac << 3 | sev;
	return 0;
}

int slog_logger(const char *tag, const char *prio_spec, const char *msg)
{
	int pri = LOG_USER | LOG_NOTICE;                 /* busybox logger default */
	if (prio_spec && slog_parse_priority(prio_spec, &pri)) return -EINVAL;
	char saved[48];
	int flags = L.flags;
	const char *ttag = T ? T->tag : NULL;                  /* a module thread logs under its own tag */
	strlcpy(saved, L.tag, sizeof saved);
	if (tag) strlcpy(L.tag, tag, sizeof L.tag);
	if (T && tag) T->tag = L.tag;
	L.flags &= ~SLOG_PID;      /* logger(1) without -i: no [pid], whatever the calling process opened its log with */
	slog(pri, "%s", msg);
	L.flags = flags;
	strlcpy(L.tag, saved, sizeof L.tag);
	if (T) T->tag = ttag;
	return 0;
}
