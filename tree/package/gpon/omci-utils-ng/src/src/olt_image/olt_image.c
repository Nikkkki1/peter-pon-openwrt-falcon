/* SPDX-License-Identifier: GPL-2.0-only */
#include "omng_oltimg.h"
#include "ucf/ucf.h"
#include "proc/proc.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
#include <fcntl.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>

#define SINK_KEY "gpon.onu.olt_image_sink"

static const char *sock_path(void)
{
	const char *e = getenv("OMNG_OLTIMG_SOCK");   /* (the tests' socket) */
	return e && *e ? e : OMNG_OLTIMG_SOCK;
}

static int sock_open(bool wait)
{
	for (;;) {
		struct sockaddr_un a;
		int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
		if (fd < 0)
			return -errno;
		memset(&a, 0, sizeof a);
		a.sun_family = AF_UNIX;
		snprintf(a.sun_path, sizeof a.sun_path, "%s", sock_path());
		if (connect(fd, (const struct sockaddr *)&a, sizeof a) == 0)
			return fd;
		const int e = errno;   /* connect's: close() below may set its own */
		close(fd);
		if (!wait)
			return -e;
		sleep(1);
	}
}

static int write_all(int fd, const u8 *p, u32 n)
{
	while (n) {
		ssize_t k = write(fd, p, n);
		if (k < 0) {
			const int e = errno;
			if (e == EINTR)
				continue;
			return -e;
		}
		if (k == 0)
			return -EIO;
		p += k;
		n -= (u32)k;
	}
	return 0;
}

static int out_fd(void *user, const u8 *p, u32 n)
{
	return write_all(*(int *)user, p, n);
}

/* one download (or the end of the wait): the verdict */
static int follow_one(int s, struct omng_oltimg_follow *f)
{
	static u8 b[65536];
	for (;;) {
		ssize_t k = read(s, b, sizeof b);
		int v;
		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			return f->verdict ? f->verdict : OMNG_OLTIMG_F_PROTOCOL;
		v = omng_oltimg_follow_feed(f, b, (u32)k);
		if (v != OMNG_OLTIMG_F_RUN)
			return v;
	}
}

static int rc_of(int v)
{
	return v == OMNG_OLTIMG_F_COMPLETE ? 0 : v == OMNG_OLTIMG_F_IDLE || v == OMNG_OLTIMG_F_LATE ? 3 : v == OMNG_OLTIMG_F_OUTPUT ? 4 : 1;
}

static int cmd_follow(bool wait)
{
	struct omng_oltimg_follow f;
	char line[700];
	int o = STDOUT_FILENO, s = sock_open(wait), v;
	if (s < 0) {
		fprintf(stderr, "olt_image: %s: %s (is omcid running?)\n", sock_path(), strerror(-s));
		return 2;
	}
	omng_oltimg_follow_init(&f, wait, out_fd, &o);
	v = follow_one(s, &f);
	close(s);
	omng_oltimg_follow_summary(&f, line, sizeof line);
	fprintf(stderr, "%s\n", line);
	return rc_of(v);
}

/* ================================================================================ the sink */
struct target {
	char scheme[8], host[128], port[8], path[160], shown[200], user[64], pass[64];
};

/* scheme://[USER:PASS@]HOST[:PORT][/PATH]: false = not one we serve. `shown` never carries the credentials */
static bool target_parse(const char *url, struct target *t, char *err, u32 ecap)
{
	const char *p = strstr(url, "://"), *h, *e;
	memset(t, 0, sizeof *t);
	if (!p || (u32)(p - url) >= sizeof t->scheme) {
		snprintf(err, ecap, "not a URL");
		return false;
	}
	memcpy(t->scheme, url, (size_t)(p - url));
	h = p + 3;
	if ((e = strchr(h, '@')) && (!strchr(h, '/') || e < strchr(h, '/'))) {
		const char *c = memchr(h, ':', (size_t)(e - h));
		if (strcmp(t->scheme, "ftp")) {
			snprintf(err, ecap, "a %s target takes no credentials", t->scheme);
			return false;
		}
		if (!c || c == h || (u32)(c - h) >= sizeof t->user || (u32)(e - c - 1) >= sizeof t->pass) {
			snprintf(err, ecap, "ftp credentials are USER:PASS@");
			return false;
		}
		memcpy(t->user, h, (size_t)(c - h));
		memcpy(t->pass, c + 1, (size_t)(e - c - 1));
		h = e + 1;
	}
	e = h + strcspn(h, ":/");
	if (e == h || (u32)(e - h) >= sizeof t->host) {
		snprintf(err, ecap, "no host");
		return false;
	}
	memcpy(t->host, h, (size_t)(e - h));
	if (*e == ':') {
		const char *q = e + 1, *r = q + strspn(q, "0123456789");
		if (r == q || (u32)(r - q) >= sizeof t->port || atoi(q) < 1 || atoi(q) > 65535) {
			snprintf(err, ecap, "a bad port");
			return false;
		}
		memcpy(t->port, q, (size_t)(r - q));
		e = r;
	}
	if (*e == '/')
		snprintf(t->path, sizeof t->path, "%s", e + 1);
	else if (*e) {
		snprintf(err, ecap, "a bad target");
		return false;
	}
	if (strcmp(t->scheme, "tcp") && strcmp(t->scheme, "tftp") && strcmp(t->scheme, "ftp")) {
		snprintf(err, ecap, "%s:// is not served (tcp, tftp, ftp)", t->scheme);
		return false;
	}
	if (!strcmp(t->scheme, "tcp") && !t->port[0]) {
		snprintf(err, ecap, "tcp:// needs a port");
		return false;
	}
	for (const char *c = t->host; *c; c++)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-')) {
			snprintf(err, ecap, "a bad host");
			return false;
		}
	for (const char *c = t->path; *c; c++)
		if (*c <= 0x20 || *c >= 0x7f) {
			snprintf(err, ecap, "a bad name");
			return false;
		}
	snprintf(t->shown, sizeof t->shown, "%s://%s%s%s%s%s", t->scheme, t->host, t->port[0] ? ":" : "", t->port,
		 t->path[0] ? "/" : "", t->path);
	return true;
}

static void report(int s, const struct target *t, const char *state, u32 bytes, const char *error)
{
	u8 f[OMNG_OLTIMG_HDR + OMNG_OLTIMG_TEXT_MAX];
	int n = snprintf((char *)f + OMNG_OLTIMG_HDR, OMNG_OLTIMG_TEXT_MAX, "target=%s state=%s bytes=%u error=%s",
			 t ? t->shown : "-", state, bytes, error && *error ? error : "-");
	if (n < 0)
		return;
	if (n >= (int)OMNG_OLTIMG_TEXT_MAX)
		n = (int)OMNG_OLTIMG_TEXT_MAX - 1;
	omng_oltimg_hdr(f, OMNG_OLTIMG_REPORT, (u32)n);
	(void)send(s, f, OMNG_OLTIMG_HDR + (u32)n, MSG_NOSIGNAL);
}

struct xport {
	pid_t pid;
	int   in;                     /* the transport's stdin */
	u32   bytes, next_report;
	int   sock;
	const struct target *t;
	char  err[96];
};

static bool xport_start(struct xport *x, const struct target *t, u32 declared)
{
	char blk[12], name[160];
	const char *argv[16];
	int k = 0, pfd[2];
	if (pipe2(pfd, O_CLOEXEC) != 0) {
		snprintf(x->err, sizeof x->err, "pipe: %s", strerror(errno));
		return false;
	}
	argv[k++] = "busybox";
	if (!strcmp(t->scheme, "tcp")) {
		argv[k++] = "nc";
		argv[k++] = t->host;
		argv[k++] = t->port;
	} else if (!strcmp(t->scheme, "ftp")) {
		u32 n = (u32)strlen(t->path);
		snprintf(name, sizeof name, "%s%s", t->path, !n || t->path[n - 1] == '/' ? "olt_image.bin" : "");
		argv[k++] = "ftpput";
		if (t->user[0]) {
			argv[k++] = "-u";
			argv[k++] = t->user;
			argv[k++] = "-p";
			argv[k++] = t->pass;
		}
		if (t->port[0]) {
			argv[k++] = "-P";
			argv[k++] = t->port;
		}
		argv[k++] = t->host;
		argv[k++] = name;
		argv[k++] = "-";
	} else {
		u32 b = declared / 65535u + 1u;        /* busybox tftp: 16-bit block numbers; 512..1468 (one Ethernet frame) */
		if (b < 512u)
			b = 512u;
		if (b > 1468u)
			b = 1468u;
		snprintf(blk, sizeof blk, "%u", b);
		snprintf(name, sizeof name, "%s", t->path[0] ? t->path : "olt_image.bin");
		argv[k++] = "tftp";
		argv[k++] = "-p";
		argv[k++] = "-l";
		argv[k++] = "-";
		argv[k++] = "-r";
		argv[k++] = name;
		argv[k++] = "-b";
		argv[k++] = blk;
		argv[k++] = t->host;
		if (t->port[0])
			argv[k++] = t->port;
	}
	argv[k] = NULL;
	/* lib/proc, never fork() (the image's rule: no_fork_check): musl's posix_spawn, the pipe's read end as the transport's stdin,
	 * its stdout and stderr to /dev/null, the minimal environment; an exec failure comes back as -errno, not as an exit 127 */
	{
		const struct proc_io io = { .in = pfd[0], .out = PROC_NULL, .err = PROC_NULL };
		const int pid = proc_spawn(argv, NULL, &io, NULL);
		if (pid < 0) {
			snprintf(x->err, sizeof x->err, "the transport could not be run (%s)", strerror(-pid));
			close(pfd[0]);
			close(pfd[1]);
			x->pid = 0;
			return false;
		}
		x->pid = pid;
	}
	close(pfd[0]);
	x->in = pfd[1];
	return true;
}

static int xport_out(void *user, const u8 *p, u32 n)
{
	struct xport *x = user;
	if (x->in < 0)
		return -1;
	const int w = write_all(x->in, p, n);   /* 0 or -errno */
	if (w != 0) {
		snprintf(x->err, sizeof x->err, "the transport stopped taking bytes (%s)", strerror(-w));
		return -1;
	}
	x->bytes += n;
	if (x->bytes >= x->next_report) {
		report(x->sock, x->t, "sending", x->bytes, NULL);
		x->next_report = x->bytes + 1024u * 1024u;
	}
	return 0;
}

/* the transport's end: its exit status in words ("" = 0); killed after 30 s when it does not finish by itself */
static void xport_end(struct xport *x, bool kill_it, char *why, u32 cap)
{
	int st = 0;
	why[0] = 0;
	if (x->in >= 0)
		close(x->in);
	x->in = -1;
	if (x->pid <= 0)
		return;
	if (kill_it)
		kill(x->pid, SIGTERM);
	for (int i = 0; i < 300; i++) {
		pid_t r = waitpid(x->pid, &st, WNOHANG);
		if (r == x->pid)
			break;
		if (i == 299) {
			kill(x->pid, SIGKILL);
			(void)waitpid(x->pid, &st, 0);
			snprintf(why, cap, "the transport did not finish in 30 s");
			x->pid = 0;
			return;
		}
		struct timespec ts = { 0, 100 * 1000 * 1000 };
		nanosleep(&ts, NULL);
	}
	x->pid = 0;
	if (!kill_it && WIFEXITED(st) && WEXITSTATUS(st) == 127)
		snprintf(why, cap, "the transport could not be run");
	else if (!kill_it && (!WIFEXITED(st) || WEXITSTATUS(st) != 0))
		snprintf(why, cap, "the transport failed (%s %d)", WIFEXITED(st) ? "exit" : "signal",
			 WIFEXITED(st) ? WEXITSTATUS(st) : WTERMSIG(st));
}

/* the follower's frames, the transport started at the Start */
struct sinkrun {
	struct omng_oltimg_follow f;
	struct xport x;
	bool started;
};

static int cmd_sink(const char *url)
{
	char val[300], err[96];
	struct target t;
	signal(SIGPIPE, SIG_IGN);
	if (!url) {
		int r = ucf_get_str(SINK_KEY, val, sizeof val);
		if (r != 0 || !val[0]) {
			fprintf(stderr, "olt_image sink: %s is not set\n", SINK_KEY);
			return 2;
		}
		url = val;
	}
	if (!target_parse(url, &t, err, sizeof err)) {
		int s = sock_open(false);
		fprintf(stderr, "olt_image sink: %s: %s\n", SINK_KEY, err);
		if (s >= 0) {                                /* say why in the document, then stay quiet (procd would respawn a loop) */
			report(s, NULL, "failed", 0, err);
			close(s);
		}
		pause();
		return 2;
	}
	for (;;) {
		static u8 b[65536];
		static struct sinkrun r;
		int s = sock_open(true), v = OMNG_OLTIMG_F_RUN;
		char why[96];
		memset(&r, 0, sizeof r);
		r.x.in = -1;
		r.x.sock = s;
		r.x.t = &t;
		r.x.next_report = 1024u * 1024u;
		omng_oltimg_follow_init(&r.f, true, xport_out, &r.x);
		report(s, &t, "waiting", 0, NULL);
		while (v == OMNG_OLTIMG_F_RUN) {
			ssize_t k = read(s, b, sizeof b);
			if (k < 0 && errno == EINTR)
				continue;
			if (k <= 0) {
				v = OMNG_OLTIMG_F_PROTOCOL;
				break;
			}
			/* feed frame by frame up to the Start, so the transport runs before the first data byte */
			for (ssize_t i = 0; i < k && v == OMNG_OLTIMG_F_RUN; ) {
				ssize_t step = r.started ? k - i : 1;
				v = omng_oltimg_follow_feed(&r.f, b + i, (u32)step);
				i += step;
				if (!r.started && r.f.started) {
					r.started = true;
					if (!xport_start(&r.x, &t, r.f.declared)) {
						report(s, &t, "failed", 0, r.x.err);
						v = OMNG_OLTIMG_F_OUTPUT;
					} else {
						report(s, &t, "sending", 0, NULL);
					}
				}
			}
		}
		xport_end(&r.x, v != OMNG_OLTIMG_F_COMPLETE, why, sizeof why);
		if (r.started) {
			char line[700];
			omng_oltimg_follow_summary(&r.f, line, sizeof line);
			{   /* the report's error is a diagnostic text: never the image's format-and-version tail (the version is personal) */
				char *tail = strstr(line, ", format ");
				if (tail)
					*tail = 0;
			}
			if (v == OMNG_OLTIMG_F_COMPLETE && !why[0])
				report(s, &t, "done", r.x.bytes, NULL);
			else
				report(s, &t, "failed", r.x.bytes, why[0] ? why : r.x.err[0] ? r.x.err : line + strlen("olt_image: "));
		}
		close(s);
		if (!r.started)
			sleep(1);                                /* omcid went away: wait for it */
	}
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc >= 2 && !strcmp(argv[1], "follow")) {
		if (argc == 2)
			return cmd_follow(false);
		if (argc == 3 && !strcmp(argv[2], "--wait"))
			return cmd_follow(true);
	} else if (argc >= 2 && !strcmp(argv[1], "sink")) {
		if (argc == 2)
			return cmd_sink(NULL);
		if (argc == 4 && !strcmp(argv[2], "--target"))
			return cmd_sink(argv[3]);
	} else if (argc == 2 && (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h"))) {
		printf("usage: omng olt_image follow [--wait]       the image the OLT is pushing, to stdout, as it arrives\n"
		       "       omng olt_image sink [--target URL]   each push to " SINK_KEY " (tcp://HOST:PORT, tftp://HOST[/NAME],\n"
		       "                                            ftp://[USER:PASS@]HOST[/PATH])\n");
		return 0;
	}
	if (argc >= 2) {   /* name the argument that is not understood (the applets' convention) */
		const bool fo = !strcmp(argv[1], "follow"), si = !strcmp(argv[1], "sink");
		const char *bad = (!fo && !si) ? ((!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) ? argv[2] : argv[1])
			: fo ? ((argc >= 3 && strcmp(argv[2], "--wait")) ? argv[2] : argc >= 4 ? argv[3] : NULL)
			: ((argc >= 3 && strcmp(argv[2], "--target")) ? argv[2] : argc >= 5 ? argv[4] : NULL);
		if (bad)
			fprintf(stderr, "olt_image: %s '%s'\n", bad[0] == '-' ? "unknown option" : "unexpected argument", bad);
		else if (si && argc == 3)
			fprintf(stderr, "olt_image: --target needs a URL\n");
	}
	fprintf(stderr, "usage: omng olt_image follow [--wait] | omng olt_image sink [--target URL]\n");
	return 2;
}
