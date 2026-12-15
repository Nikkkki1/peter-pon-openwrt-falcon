/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "gh_issue.h"
#include "io/io.h"
#include "mono/mono.h"
#include "../common/omng_paths.h"
#include <libubox/uloop.h>
#include <libubox/ustream-ssl.h>
#include <libubox/uclient.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>

const char *gh_root(void)
{
	const char *r = getenv("OMNG_GH_ROOT");
	return r ? r : "";
}

const char *gh_p(const char *rel)
{
	static char ring[8][512];
	static u32 k;
	char *o = ring[k++ & 7u];
	snprintf(o, sizeof ring[0], "%s%s", gh_root(), rel);
	return o;
}

const char *gh_stage_name(int st)
{
	static const char *const n[] = { "none", "route", "dns", "connect", "tls", "cert", "clock", "http", "timeout" };
	return st >= 0 && st < (int)ARRAY_LEN(n) ? n[st] : "unknown";
}

static void fail(struct gh_resp *r, int stage, const char *fmt, ...) ATTR_PRINTF(3, 4);
static void fail(struct gh_resp *r, int stage, const char *fmt, ...)
{
	if (r->stage != GH_ST_NONE) return;                 /* the first cause wins */
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(r->why, sizeof r->why, fmt, ap);
	va_end(ap);
	r->stage = stage;
}

/* ------------------------------------------------------------------------------------------- the TLS context */
static const struct ustream_ssl_ops *g_ops;
static struct ustream_ssl_ctx *g_ctx;

static bool ctx_ready(struct gh_resp *r)
{
	if (g_ctx) return true;
	g_ctx = uclient_new_ssl_context(&g_ops);
	if (!g_ctx) { fail(r, GH_ST_TLS, "the TLS library (libustream-ssl) could not start"); return false; }
	if (g_ops->context_add_ca_crt_file(g_ctx, gh_p(OMNG_GH_CA))) {
		g_ops->context_free(g_ctx);
		g_ctx = NULL;
		fail(r, GH_ST_TLS, "the pinned certificate file %s cannot be read", OMNG_GH_CA);
		return false;
	}
	g_ops->context_set_require_validation(g_ctx, true);
	return true;
}

/* ------------------------------------------------------------------------------------------- one request */
struct req {
	struct uclient *cl;
	struct uloop_timeout deadline;
	struct gh_resp *r;
	const char *host;
	const struct gh_body *b;
	u32 piece;                  /* the next piece to write */
	u32 poff;                   /* within it: bytes (buffer) or raw bytes (file) already written */
	bool sent_all, done;
	char ssl_msg[160];          /* libuclient's TLS / verify message (log_msg), for the stage's text */
	bool ssl_error;
};

static void finish(struct req *q)
{
	if (q->done) return;
	q->done = true;
	uloop_end();
}

static void deadline_cb(struct uloop_timeout *t)
{
	struct req *q = container_of(t, struct req, deadline);
	fail(q->r, GH_ST_TIMEOUT, "%s did not answer in time", q->host);
	finish(q);
}

static void keep(struct gh_resp *r, const char *p, u32 n)
{
	if (!n) return;
	if (r->len + n + 1 > r->cap) {
		u32 room = r->cap > r->len + 1 ? r->cap - r->len - 1 : 0;
		if (room) memcpy(r->body + r->len, p, room);
		r->len += room;
		r->trunc = true;
	} else {
		memcpy(r->body + r->len, p, n);
		r->len += n;
	}
	r->body[r->len] = 0;
}

/* THE CONNECTION'S VERDICT -> the stage: ONE mapping for both ways a failed connection reaches us — libuclient's
 * error callback, and a request that cannot be queued because the connection has failed already. libuclient stores the code in
 * the public struct uclient's error_code at once (uclient.c uclient_backend_set_error) and only DEFERS the callback by a uloop
 * timeout. When the TLS verdict lands inside uclient_connect (libustream-ssl takes the first handshake steps there: with the
 * peer's certificate already in, it is verified before uclient_connect returns), uclient_request fails before any loop pass and
 * the callback never runs. So the code is read from the connection itself, never waited for. The verify text (on_log, called
 * before the error is set) names an expired certificate. */
static void conn_fail(struct req *q, int code)
{
	const char *m = q->ssl_msg[0] ? q->ssl_msg : NULL;
	switch (code) {
	case UCLIENT_ERROR_SSL_CN_MISMATCH:
		fail(q->r, GH_ST_CERT, "%s's certificate is not for %s: the connection was refused before anything was sent", q->host, q->host);
		break;
	case UCLIENT_ERROR_SSL_INVALID_CERT:
		/* libustream-ssl names the verify result: an expired certificate, or "unknown error" for one not valid YET (mbedtls's
		 * FUTURE flag) — both a question of the module's clock first (no NTP after a boot: OpenWrt starts from the newest file
		 * time in /etc, months behind a certificate issued since) */
		if (m && (strstr(m, "expired") || !strcmp(m, "unknown error"))) {
			time_t now = time(NULL);
			struct tm tm;
			char d[32] = "?";
			if (gmtime_r(&now, &tm)) strftime(d, sizeof d, "%Y-%m-%d %H:%M UTC", &tm);
			fail(q->r, GH_ST_CLOCK, "the module's clock (%s) is outside the certificate's validity: set the clock, then try again", d);
		} else
			fail(q->r, GH_ST_CERT, "%s's certificate was refused (%s)", q->host, m ? m : "not verified");
		break;
	case UCLIENT_ERROR_TIMEDOUT:
		fail(q->r, GH_ST_TIMEOUT, "%s did not answer in time", q->host);
		break;
	case UCLIENT_ERROR_CONNECT:
		if (q->ssl_error) fail(q->r, GH_ST_TLS, "the secure connection to %s failed (%s)", q->host, m ? m : "TLS error");
		else fail(q->r, GH_ST_CONNECT, "the connection to %s broke off", q->host);
		break;
	default:
		fail(q->r, GH_ST_HTTP, "%s answered something that is not HTTP", q->host);
		break;
	}
}

/* the body, paced: never more than ~32 KiB queued (data_sent brings the next slice); the end of the body ends the request */
#define PACE_QUEUED (32 * 1024)
static void pump(struct req *q)
{
	static u8 raw[24 * 1024];
	static char enc[32 * 1024 + 8];
	while (!q->sent_all && !q->done && uclient_pending_bytes(q->cl, true) < PACE_QUEUED) {
		if (!q->b || q->piece >= q->b->n) {
			q->sent_all = true;
			if (uclient_request(q->cl)) {
				/* the connection may have failed already: its verdict is in error_code (conn_fail's note) */
				if (q->cl->error_code) conn_fail(q, q->cl->error_code);
				else fail(q->r, GH_ST_HTTP, "the request to %s could not be finished", q->host);
				finish(q);
			}
			break;
		}
		const struct gh_piece *pc = &q->b->pc[q->piece];
		if (pc->p) {
			u32 take = MIN(pc->n - q->poff, 16u * 1024u);
			if (take) uclient_write(q->cl, pc->p + q->poff, (int)take);
			q->poff += take;
			if (q->poff >= pc->n) { q->piece++; q->poff = 0; }
		} else {
			u32 left = pc->len - q->poff;
			u32 take = MIN(left, (u32)sizeof raw);
			if (take % 3u && take < left) take -= take % 3u;     /* base64 in 3-byte groups but the last */
			long got = take ? io_pread_full(pc->fd, raw, take, pc->off + q->poff) : 0;
			if (got != (long)take) {
				fail(q->r, GH_ST_HTTP, "the report file could not be read while sending it");
				finish(q);
				return;
			}
			strbuf eb;
			sb_init(&eb, enc, sizeof enc);
			gh_b64(&eb, raw, take);
			if (eb.len) uclient_write(q->cl, eb.buf, (int)eb.len);
			q->poff += take;
			if (q->poff >= pc->len) { q->piece++; q->poff = 0; }
		}
	}
}

static void on_sent(struct uclient *cl)
{
	pump(cl->priv);
}

static void on_header(struct uclient *cl)
{
	struct req *q = cl->priv;
	q->r->status = cl->status_code;
}

static void on_read(struct uclient *cl)
{
	struct req *q = cl->priv;
	static char buf[8192];
	int n;
	while (!q->done && (n = uclient_read(cl, buf, sizeof buf)) > 0) keep(q->r, buf, (u32)n);
}

static void on_eof(struct uclient *cl)
{
	struct req *q = cl->priv;
	on_read(cl);
	if (!q->r->status) fail(q->r, GH_ST_HTTP, "%s closed the connection without an answer", q->host);
	finish(q);
}

static void on_log(struct uclient *cl, enum uclient_log_type type, const char *msg)
{
	struct req *q = cl->priv;
	snprintf(q->ssl_msg, sizeof q->ssl_msg, "%s", msg ? msg : "");
	if (type == UCLIENT_LOG_SSL_ERROR) q->ssl_error = true;
}

static void on_error(struct uclient *cl, int code)
{
	struct req *q = cl->priv;
	conn_fail(q, code);
	finish(q);
}

static const struct uclient_cb g_cb = {
	.data_read = on_read,
	.data_sent = on_sent,
	.data_eof = on_eof,
	.header_done = on_header,
	.error = on_error,
	.log_msg = on_log,
};

/* the name, resolved here first: libuclient reports a resolve failure and a refused connection as one code */
static bool name_ok(const char *host, struct gh_resp *r)
{
	struct addrinfo hints, *ai = NULL;
	memset(&hints, 0, sizeof hints);
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_family = AF_UNSPEC;
	int e = getaddrinfo(host, "443", &hints, &ai);
	if (ai) freeaddrinfo(ai);
	if (e || !ai) {
		fail(r, GH_ST_DNS, "%s cannot be resolved (%s): the module has no working DNS server", host, gai_strerror(e));
		return false;
	}
	return true;
}

int gh_https(const char *method, const char *host, const char *path, const char *token, bool form, const struct gh_body *b,
	     struct gh_resp *r, u32 timeout_ms)
{
	static struct req q;
	r->status = 0;
	r->len = 0;
	r->trunc = false;
	r->stage = GH_ST_NONE;
	r->why[0] = 0;
	if (r->cap) r->body[0] = 0;
	/* ⛔ the token only to the API host */
	if (token && strcmp(host, GH_API)) { fail(r, GH_ST_HTTP, "refused: the login is sent only to %s", GH_API); return -1; }
	if (!ctx_ready(r)) return -1;
	u64 t0 = mono_ms(), t_end = t0 + timeout_ms;
	if (!name_ok(host, r)) return -1;

	memset(&q, 0, sizeof q);
	q.r = r;
	q.host = host;
	q.b = b;
	char url[300];
	snprintf(url, sizeof url, "https://%s%s", host, path);
	uloop_init();
	q.cl = uclient_new(url, NULL, &g_cb);
	if (!q.cl) { uloop_done(); fail(r, GH_ST_HTTP, "the request to %s could not be made", host); return -1; }
	q.cl->priv = &q;
	u64 now = mono_ms();
	int left = now < t_end ? (int)(t_end - now) : 1;
	uclient_set_timeout(q.cl, left);
	uclient_http_set_ssl_ctx(q.cl, g_ops, g_ctx, true);
	uclient_http_set_request_type(q.cl, method);
	uclient_http_reset_headers(q.cl);
	uclient_http_set_header(q.cl, "User-Agent", "peter-pon-gh_issue/1");
	if (form) uclient_http_set_header(q.cl, "Accept", "application/json");
	else {
		uclient_http_set_header(q.cl, "Accept", "application/vnd.github+json");
		uclient_http_set_header(q.cl, "X-GitHub-Api-Version", "2022-11-28");
	}
	char auth[300] = "";
	if (token) {
		snprintf(auth, sizeof auth, "Bearer %s", token);
		uclient_http_set_header(q.cl, "Authorization", auth);
	}
	bool body_method = b || !strcmp(method, "POST") || !strcmp(method, "PUT") || !strcmp(method, "DELETE");
	if (body_method) {
		u64 total = 0;
		for (u32 i = 0; b && i < b->n; i++) total += b->pc[i].p ? b->pc[i].n : gh_b64_len(b->pc[i].len);
		char cl[24];
		snprintf(cl, sizeof cl, "%llu", (unsigned long long)total);
		if (b) uclient_http_set_header(q.cl, "Content-Type", form ? "application/x-www-form-urlencoded" : "application/json; charset=utf-8");
		uclient_http_set_header(q.cl, "Content-Length", cl);
	}
	uclient_http_set_header(q.cl, "Connection", "close");

	q.deadline.cb = deadline_cb;
	uloop_timeout_set(&q.deadline, left);
	if (uclient_connect(q.cl)) {
		/* libuclient's connect is the resolve + TCP connect, bounded by its timeout */
		if (mono_ms() + 200 >= t_end) fail(r, GH_ST_TIMEOUT, "%s did not accept a connection in time", host);
		else fail(r, GH_ST_CONNECT, "%s refused the connection or cannot be reached", host);
	} else {
		pump(&q);                           /* the head and the first slice of the body: queued until the handshake is done */
		if (!q.done) uloop_run();
	}
	uloop_timeout_cancel(&q.deadline);
	uclient_free(q.cl);
	q.cl = NULL;
	uloop_done();
	explicit_bzero(auth, sizeof auth);
	if (r->stage == GH_ST_NONE && !r->status) fail(r, GH_ST_HTTP, "%s gave no answer", host);
	return r->stage == GH_ST_NONE ? 0 : -1;
}

/* a default route in /proc/net/route (IPv4) or /proc/net/ipv6_route (::/0) */
static bool default_route(void)
{
	static char b[16 * 1024];
	if (io_read_file("/proc/net/route", b, sizeof b) > 0)
		for (char *l = strchr(b, '\n'); l && l[1]; l = strchr(l + 1, '\n')) {
			char ifn[32];
			unsigned dst = 1, flags = 0;
			if (sscanf(l + 1, "%31s %x %*x %x", ifn, &dst, &flags) == 3 && dst == 0 && (flags & 1u)) return true;
		}
	if (io_read_file("/proc/net/ipv6_route", b, sizeof b) > 0)
		for (char *l = b; *l;) {
			char dst[40], plen[4], ifn[32];
			if (sscanf(l, "%39s %3s %*s %*s %*s %*s %*s %*s %*s %31s", dst, plen, ifn) == 3 && !strcmp(plen, "00") &&
			    !strcmp(dst, "00000000000000000000000000000000") && strcmp(ifn, "lo"))
				return true;
			char *nl = strchr(l, '\n');
			if (!nl) break;
			l = nl + 1;
		}
	return false;
}

/* the module's own way talks to TWO hosts — the sign-in to GH_WEB (its pages carry a header line of more than 4 KiB, which a
 * client that cannot read one stalls on), the post to GH_API — so both are asked, each over its own TLS connection: GH_WEB
 * HEAD / (any answer below 500), GH_API GET / (200) */
int gh_reachable(struct gh_resp *r, u32 timeout_ms)
{
	r->stage = GH_ST_NONE;
	r->why[0] = 0;
	r->status = 0;
	if (!default_route()) {
		fail(r, GH_ST_ROUTE, "the module has no default route (no gateway), so it reaches only its own network");
		return -1;
	}
	if (gh_https("HEAD", GH_WEB, "/", NULL, false, NULL, r, timeout_ms)) return -1;
	if (r->status >= 500) {
		fail(r, GH_ST_HTTP, "%s answered HTTP %d", GH_WEB, r->status);
		return -1;
	}
	if (gh_https("GET", GH_API, "/", NULL, false, NULL, r, timeout_ms)) return -1;
	if (r->status != 200) {
		fail(r, GH_ST_HTTP, "%s answered HTTP %d where it answers 200", GH_API, r->status);
		return -1;
	}
	return 0;
}
