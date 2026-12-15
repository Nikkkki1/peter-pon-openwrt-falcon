/* SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <libubox/blobmsg.h>
#include <libubox/uloop.h>
#include <libubus.h>
#include "ngd_ubus.h"
#include "mono/mono.h"
#include <fcntl.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <linux/sockios.h>

static struct ubus_context g_ctx;
static bool g_up;
static const char *g_sock;
static ngd_ub_fn g_fn;
static ngd_ub_log_fn g_log;
static struct ubus_subscriber g_sub;
static struct ngd_ub_counts C;
static volatile sig_atomic_t g_alarm;
static bool g_pend_up;
static void obj_add(void);
static void obj_down(void);

static void say(int prio, const char *msg)
{
	if (g_log)
		g_log(prio, msg);
}

static void drain_pending(void)
{
	if (!list_empty(&g_ctx.pending) && g_ctx.pending_timer.cb && !g_ctx.stack_depth)
		g_ctx.pending_timer.cb(&g_ctx.pending_timer);
}

/* ------------------------------------------------------------------------------------- the bound of the synchronous steps */
static void on_alarm(int sig)
{
	(void)sig;
	g_alarm = 1;
	g_ctx.sock.eof = true;               /* libubus's request loop ends on it (ubus_complete_request: CONNECTION_FAILED) */
}

static struct sigaction g_old;

static void sync_begin(void)
{
	struct sigaction sa;
	struct itimerval t;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_alarm;            /* no SA_RESTART: a blocking read returns EINTR */
	sigemptyset(&sa.sa_mask);
	sigaction(SIGALRM, &sa, &g_old);
	g_alarm = 0;
	memset(&t, 0, sizeof t);
	t.it_value.tv_sec = NGD_UB_SYNC_MS / 1000u;
	t.it_value.tv_usec = (NGD_UB_SYNC_MS % 1000u) * 1000u;
	setitimer(ITIMER_REAL, &t, NULL);
}

static bool sync_end(void)
{
	struct itimerval t;
	memset(&t, 0, sizeof t);
	setitimer(ITIMER_REAL, &t, NULL);
	sigaction(SIGALRM, &g_old, NULL);
	if (g_alarm)
		C.sync_timeouts++;
	return !g_alarm;
}

/* ----------------------------------------------------------------------------------------------- the notifications */
static uint64_t num(struct blob_attr *a)
{
	if (!a)
		return 0;
	switch (blobmsg_type(a)) {
	case BLOBMSG_TYPE_INT64: return blobmsg_get_u64(a);
	case BLOBMSG_TYPE_INT32: return blobmsg_get_u32(a);
	case BLOBMSG_TYPE_INT16: return blobmsg_get_u16(a);
	case BLOBMSG_TYPE_INT8:  return blobmsg_get_u8(a);
	default: return 0;
	}
}

static bool flag(struct blob_attr *a)
{
	return a && (blobmsg_type(a) == BLOBMSG_TYPE_INT8 || blobmsg_type(a) == BLOBMSG_TYPE_BOOL) ? blobmsg_get_bool(a) : num(a) != 0;
}

static void word(struct blob_attr *a, char *out, size_t cap)
{
	out[0] = 0;
	if (a && blobmsg_type(a) == BLOBMSG_TYPE_STRING)
		snprintf(out, cap, "%s", blobmsg_get_string(a));
}

/* a hex string of exactly n bytes */
static bool hexbytes(struct blob_attr *a, uint8_t *out, size_t n)
{
	const char *s;
	if (!a || blobmsg_type(a) != BLOBMSG_TYPE_STRING)
		return false;
	s = blobmsg_get_string(a);
	if (strlen(s) != 2 * n)
		return false;
	for (size_t i = 0; i < n; i++) {
		int h = hex_digit(s[2 * i]), l = hex_digit(s[2 * i + 1]);
		if (h < 0 || l < 0)
			return false;
		out[i] = (uint8_t)(h << 4 | l);
	}
	return true;
}

#define PU(n) { .name = n, .type = BLOBMSG_TYPE_UNSPEC }
#define PS(n) { .name = n, .type = BLOBMSG_TYPE_STRING }
enum { F1, F2, F3, F4, F5, F6, F7, F8, F_N };
static const struct blobmsg_policy P_reset[F_N] = { PU("gen"), PS("by"), PU("mono_ms") };
static const struct blobmsg_policy P_olt[F_N] = { PS("vendor_id"), PS("equipment_id"), PS("version"), PU("inst"), PU("mask"),
						  PU("mono_ms"), PS("origin"), PU("known") };
static const struct {
	const char *type;
	int kind;
	const struct blobmsg_policy *pol;
	unsigned n;
} T[] = {
	{ "mib.reset", NGD_UB_MIB_RESET, P_reset, 3 },
	{ "olt.identity", NGD_UB_OLT, P_olt, 8 },
};

static int notify_cb(struct ubus_context *ctx, struct ubus_object *obj, struct ubus_request_data *req, const char *method,
		     struct blob_attr *msg)
{
	struct blob_attr *tb[F_N];
	struct ngd_ub_ev e;
	unsigned i;
	(void)ctx; (void)obj; (void)req;
	for (i = 0; i < sizeof T / sizeof T[0] && strcmp(T[i].type, method ? method : ""); i++) {}
	if (i == sizeof T / sizeof T[0])
		return 0;                        /* another of omcid's events (mib.change, session.state, …): not this daemon's */
	memset(tb, 0, sizeof tb);
	if (!msg || blobmsg_parse(T[i].pol, T[i].n, tb, blob_data(msg), blob_len(msg)) != 0) {
		C.bad++;
		return 0;
	}
	memset(&e, 0, sizeof e);
	e.kind = T[i].kind;
	switch (e.kind) {
	case NGD_UB_MIB_RESET:
		e.gen = (uint32_t)num(tb[F1]);
		word(tb[F2], e.word, sizeof e.word);
		e.mono_ms = num(tb[F3]);
		break;
	case NGD_UB_OLT:
		e.have_vendor = hexbytes(tb[F1], e.vendor, sizeof e.vendor);
		e.have_equip = hexbytes(tb[F2], e.equip, sizeof e.equip);
		e.have_version = hexbytes(tb[F3], e.version, sizeof e.version);
		e.inst = (uint32_t)num(tb[F4]);
		e.mask = (uint32_t)num(tb[F5]);
		e.mono_ms = num(tb[F6]);
		word(tb[F7], e.word, sizeof e.word);
		e.known = flag(tb[F8]);
		if (!tb[F7] || !tb[F8]) {        /* an omcid without origin / known: the Set's vendor id stands for both */
			snprintf(e.word, sizeof e.word, "olt");
			e.known = e.have_vendor && (e.mask & 0x8000u);
		}
		break;
	}
	C.events[e.kind]++;
	if (g_fn)
		g_fn(&e);
	return 0;
}

static bool new_obj_cb(struct ubus_context *ctx, struct ubus_subscriber *sub, const char *path)
{
	(void)ctx; (void)sub;
	if (!path || strcmp(path, "omcid") != 0)
		return false;
	C.objects++;
	C.subscribed = true;
	g_pend_up = true;                    /* handed over once the call that found it returns (never from inside libubus) */
	return true;
}

static void remove_cb(struct ubus_context *ctx, struct ubus_subscriber *sub, uint32_t id)
{
	struct ngd_ub_ev e;
	(void)ctx; (void)sub;
	C.removed++;
	C.subscribed = false;
	memset(&e, 0, sizeof e);
	e.kind = NGD_UB_DOWN;
	e.id = id;
	if (g_fn)
		g_fn(&e);
}

static void flush_up(void)
{
	struct ngd_ub_ev e;
	if (!g_pend_up)
		return;
	g_pend_up = false;
	memset(&e, 0, sizeof e);
	e.kind = NGD_UB_UP;
	if (g_fn)
		g_fn(&e);
}

/* ------------------------------------------------------------------------------------------------- the connection */
static void lost(struct ubus_context *ctx)
{
	(void)ctx;
	g_up = false;
}

static void down(void)
{
	ubus_shutdown(&g_ctx);
	g_up = false;
	C.up = false;
	C.subscribed = false;
	g_pend_up = false;
	obj_down();
}

void ngd_ub_setup(const char *sock, ngd_ub_fn fn, ngd_ub_log_fn log)
{
	g_sock = sock;
	g_fn = fn;
	g_log = log;
	g_ctx.sock.fd = -1;
}

int ngd_ub_connect(void)
{
	int r;
	bool ok;
	if (g_up)
		return 0;
	uloop_handle_sigchld = false;        /* omci_ngd reaps its own children (selfpipe's SIGCHLD) */
	sync_begin();
	r = ubus_connect_ctx(&g_ctx, g_sock);
	if (r != 0) {
		ok = sync_end();
		return ok ? -1 : -3;             /* (ubus_connect_ctx closed what it opened); -3: its HELLO never came */
	}
	g_ctx.connection_lost = lost;
	memset(&g_sub, 0, sizeof g_sub);
	g_sub.cb = notify_cb;
	g_sub.remove_cb = remove_cb;
	g_sub.new_obj_cb = new_obj_cb;
	r = ubus_register_subscriber(&g_ctx, &g_sub);
	drain_pending();
	ok = sync_end();
	if (r != 0 || !ok || g_ctx.sock.eof) {
		say(4, ok ? "ubus: the subscriber could not be registered; retrying" :
			    "ubus: ubusd did not answer within 2 s; retrying");
		down();
		return ok ? -2 : -3;
	}
	g_up = true;
	C.up = true;
	C.connects++;
	flush_up();
	obj_add();                           /* the object omci_ngd, once the daemon serves it (ngd_ub_serve) */
	return 0;
}

int ngd_ub_fd(void)
{
	return g_up ? g_ctx.sock.fd : -1;
}

int ngd_ub_service(int readable)
{
	if (!g_up)
		return -1;
	if (readable) {
		ubus_handle_event(&g_ctx);
		drain_pending();
	}
	if (!g_up || g_ctx.sock.eof) {
		C.lost++;
		down();
		return -1;
	}
	flush_up();
	return 0;
}

void ngd_ub_counts(struct ngd_ub_counts *out)
{
	*out = C;
}

struct bb {
	struct blob_buf b;
	void *ck[8];
	int depth;
	char *txt;                           /* the open string's data (moves with every realloc) */
	uint32_t tlen, tcap, docs;           /* its length, its capacity; the document bytes already committed in this reply */
	bool topen;
};
static struct bb g_rb, g_eb;
static uint32_t g_docs_max = NGD_UB_DOCS_MAX;

#ifdef NGD_SANDBOX
void ngd_ub_sbx_docs_max(uint32_t v)
{
	g_docs_max = v ? v : NGD_UB_DOCS_MAX;
}
#endif

static void bb_array_open(void *u, const char *n)
{
	struct bb *x = u;
	if (x->depth < 8)
		x->ck[x->depth] = blobmsg_open_array(&x->b, n);
	x->depth++;
}
static void bb_array_close(void *u)
{
	struct bb *x = u;
	if (--x->depth < 8)
		blobmsg_close_array(&x->b, x->ck[x->depth]);
}
static void bb_u32(void *u, const char *n, uint32_t v)
{
	struct bb *x = u;
	if (v > 0x7fffffffu)
		blobmsg_add_u64(&x->b, n, v);         /* blobmsg's INT32 is signed in JSON and in ucode */
	else
		blobmsg_add_u32(&x->b, n, v);
}
static void bb_u64(void *u, const char *n, uint64_t v) { blobmsg_add_u64(&((struct bb *)u)->b, n, v); }
static void bb_bool(void *u, const char *n, bool v) { blobmsg_add_u8(&((struct bb *)u)->b, n, v ? 1 : 0); }
static void bb_str(void *u, const char *n, const char *s) { blobmsg_add_string(&((struct bb *)u)->b, n, s ? s : ""); }

static uint32_t bb_text_room(void *u)
{
	struct bb *x = u;
	uint32_t used = x->docs + (x->topen ? x->tlen : 0u);
	return used >= g_docs_max ? 0u : g_docs_max - used;
}
static void bb_text_abort(void *u)
{
	struct bb *x = u;
	x->topen = false;                    /* the string buffer is not counted in the blob until it is added: nothing stays */
	x->txt = NULL;
	x->tlen = x->tcap = 0;
}
static int bb_text_open(void *u, const char *n)
{
	struct bb *x = u;
	if (x->topen)
		bb_text_abort(u);
	x->txt = blobmsg_alloc_string_buffer(&x->b, n, 4095);
	if (!x->txt)
		return -1;
	x->topen = true;
	x->tlen = 0;
	x->tcap = 4095;
	return 0;
}
static int bb_text_put(void *u, const char *p, uint32_t n)
{
	struct bb *x = u;
	if (!x->topen)
		return -1;
	if (n > bb_text_room(u) || blob_raw_len(x->b.head) + x->tlen + n + 256u > NGD_UB_REPLY_MAX)
		return -1;                       /* past the budget: the caller aborts (or cuts its window) */
	if (x->tlen + n > x->tcap) {
		uint32_t c = x->tcap * 2u;
		char *t;
		if (c < x->tlen + n)
			c = x->tlen + n;
		if (c > g_docs_max)
			c = g_docs_max;
		t = blobmsg_realloc_string_buffer(&x->b, c);
		if (!t)
			return -1;
		x->txt = t;
		x->tcap = c;
	}
	memcpy(x->txt + x->tlen, p, n);
	x->tlen += n;
	return 0;
}
static void bb_text_close(void *u)
{
	struct bb *x = u;
	if (!x->topen)
		return;
	x->txt[x->tlen] = 0;                 /* (a document holds no NUL byte: omng_json_str escapes every byte < 0x20) */
	blobmsg_add_string_buffer(&x->b);
	x->docs += x->tlen;
	bb_text_abort(u);
}
static const struct ngd_ub_rb g_rb_ops = {
	&g_rb, bb_u32, bb_u64, bb_bool, bb_str, bb_array_open, bb_array_close, bb_text_open, bb_text_put, bb_text_close,
	bb_text_abort, bb_text_room,
};
static const struct ngd_ub_rb g_eb_ops = {
	&g_eb, bb_u32, bb_u64, bb_bool, bb_str, bb_array_open, bb_array_close, bb_text_open, bb_text_put, bb_text_close,
	bb_text_abort, bb_text_room,
};

static void bb_init(struct bb *x)
{
	blob_buf_init(&x->b, 0);
	x->depth = 0;
	x->docs = 0;
	bb_text_abort(x);
}

/* after a send: a buffer that grew past 16 KiB is given back (a `live` page or events.json; ngd.json-sized replies keep it) */
static void bb_done(struct bb *x)
{
	if (x->b.buflen > 16384)
		blob_buf_free(&x->b);
}

static bool headroom_ok(uint32_t need)
{
	int outq = 0, sndbuf = 0;
	socklen_t l = sizeof sndbuf;
	int fd = g_ctx.sock.fd;
	if (ioctl(fd, SIOCOUTQ, &outq) != 0 || getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, &l) != 0) {
		C.outq_unknown++;
		return true;
	}
	return (int64_t)sndbuf - (int64_t)outq >= (int64_t)need * 2 + 4096;
}

/* ---- the arguments (a wrong SHAPE is UBUS_STATUS_INVALID_ARGUMENT; omcid's num_of rules) ---- */
static bool num64_of(struct blob_attr *a, int64_t *out)
{
	switch (blobmsg_type(a)) {
	case BLOBMSG_TYPE_INT8:  *out = blobmsg_get_u8(a); return true;
	case BLOBMSG_TYPE_INT16: *out = (int16_t)blobmsg_get_u16(a); return true;
	case BLOBMSG_TYPE_INT32: *out = (int32_t)blobmsg_get_u32(a); return true;
	case BLOBMSG_TYPE_INT64: *out = (int64_t)blobmsg_get_u64(a); return true;
	default: return false;
	}
}

/* a version (seq, inv_seq): an integer >= 0 */
static bool ver_of(struct blob_attr *a, uint64_t max, uint64_t *out)
{
	int64_t v;
	if (!num64_of(a, &v) || v < 0 || (uint64_t)v > max)
		return false;
	*out = (uint64_t)v;
	return true;
}

/* a sample number (since, slow_since): any integer; negative = 0 (pp_live's -1 "from scratch", rpcd's live_seqarg), above
 * 2^32 - 1 = 2^32 - 1 (newer than any sample: the newest only) */
static bool since_of(struct blob_attr *a, uint32_t *out)
{
	int64_t v;
	if (!num64_of(a, &v))
		return false;
	*out = v < 0 ? 0u : v > 0xffffffffll ? 0xffffffffu : (uint32_t)v;
	return true;
}

/* a flag (slow, watch): a boolean, or a number (0 = false) */
static bool bool_of(struct blob_attr *a, bool *out)
{
	int64_t b;
	if (blobmsg_type(a) == BLOBMSG_TYPE_BOOL || blobmsg_type(a) == BLOBMSG_TYPE_INT8)
		*out = blobmsg_get_bool(a);
	else if (num64_of(a, &b))
		*out = b != 0;
	else
		return false;
	return true;
}

enum { A1, A2, A3, A4, A__N };
static const struct blobmsg_policy P_live[] = {
	{ .name = "since", .type = BLOBMSG_TYPE_UNSPEC }, { .name = "slow", .type = BLOBMSG_TYPE_UNSPEC },
	{ .name = "slow_since", .type = BLOBMSG_TYPE_UNSPEC }, { .name = "watch", .type = BLOBMSG_TYPE_UNSPEC },
};
static const struct blobmsg_policy P_inv[] = { { .name = "inv_seq", .type = BLOBMSG_TYPE_UNSPEC } };
static const struct blobmsg_policy P_seq[] = { { .name = "seq", .type = BLOBMSG_TYPE_UNSPEC } };

static int method_of(const char *m)
{
	static const char *const N[NGD_UB_M__N] = { "", "live", "inventory", "status", "events", "publish", "sfp_reload",
						    "sfp_debug", "sfp_peek" };
	for (int i = 1; m && i < NGD_UB_M__N; i++)
		if (!strcmp(m, N[i]))
			return i;
	return 0;
}

static int parse_call(int k, struct blob_attr *msg, struct ngd_ub_call *c)
{
	struct blob_attr *tb[A__N];
	const struct blobmsg_policy *pol = k == NGD_UB_M_LIVE ? P_live : k == NGD_UB_M_INVENTORY ? P_inv : P_seq;
	unsigned n = k == NGD_UB_M_LIVE ? 4u : (k == NGD_UB_M_STATUS || k == NGD_UB_M_EVENTS || k == NGD_UB_M_INVENTORY) ? 1u : 0u;
	uint64_t v;
	memset(c, 0, sizeof *c);
	c->method = k;
	c->watch = true;                                  /* live: a call is the heartbeat unless it says watch: false */
	memset(tb, 0, sizeof tb);
	if (n && msg && blob_len(msg) && blobmsg_parse(pol, n, tb, blob_data(msg), blob_len(msg)) != 0)   /* ({} = no argument) */
		return UBUS_STATUS_INVALID_ARGUMENT;
	switch (k) {
	case NGD_UB_M_LIVE:
		if (tb[A1] && !(c->have_since = since_of(tb[A1], &c->since)))
			return UBUS_STATUS_INVALID_ARGUMENT;
		if (tb[A2] && !bool_of(tb[A2], &c->slow))
			return UBUS_STATUS_INVALID_ARGUMENT;
		if (tb[A3] && !(c->have_slow_since = since_of(tb[A3], &c->slow_since)))
			return UBUS_STATUS_INVALID_ARGUMENT;
		if (tb[A4] && !bool_of(tb[A4], &c->watch))
			return UBUS_STATUS_INVALID_ARGUMENT;
		break;
	case NGD_UB_M_INVENTORY:
		if (tb[A1]) {
			if (!ver_of(tb[A1], 0xffffffffu, &v))
				return UBUS_STATUS_INVALID_ARGUMENT;
			c->have_inv_seq = true;
			c->inv_seq = (uint32_t)v;
		}
		break;
	case NGD_UB_M_STATUS:
	case NGD_UB_M_EVENTS:
		if (tb[A1]) {
			if (!ver_of(tb[A1], (1ull << 53) - 1u, &v))
				return UBUS_STATUS_INVALID_ARGUMENT;
			c->have_seq = true;
			c->seq = v;
		}
		break;
	default:
		break;
	}
	return 0;
}

static ngd_ub_call_fn g_call;
static bool g_serve, g_obj_added, g_obj_logged;

static int m_call(struct ubus_context *ctx, struct ubus_object *obj, struct ubus_request_data *req, const char *method,
		  struct blob_attr *msg)
{
	static struct ngd_ub_call c;
	int k = method_of(method), rc;
	(void)obj;
	if (!k || !g_call)
		return UBUS_STATUS_METHOD_NOT_FOUND;
	rc = parse_call(k, msg, &c);
	if (rc) {
		C.bad_args++;
		return rc;
	}
	bb_init(&g_rb);
	rc = g_call(&c, &g_rb_ops);
	bb_text_abort(&g_rb);                /* a document the rt side left open is not part of the reply */
	if (!rc) {
		if (!headroom_ok(blob_raw_len(g_rb.b.head) + 64u)) {
			C.reply_dropped++;
			rc = UBUS_STATUS_UNKNOWN_ERROR;
		} else if (ubus_send_reply(ctx, req, g_rb.b.head)) {
			C.reply_fail++;
		} else {
			C.calls[k]++;
		}
	}
	bb_done(&g_rb);
	return rc;
}

static const struct ubus_method g_methods[] = {
	UBUS_METHOD("live", m_call, P_live),
	UBUS_METHOD("inventory", m_call, P_inv),
	UBUS_METHOD("status", m_call, P_seq),
	UBUS_METHOD("events", m_call, P_seq),
	UBUS_METHOD_NOARG("publish", m_call),
	UBUS_METHOD_NOARG("sfp_reload", m_call),
	UBUS_METHOD_NOARG("sfp_debug", m_call),
	UBUS_METHOD_NOARG("sfp_peek", m_call),
};
static struct ubus_object_type g_type = UBUS_OBJECT_TYPE("omci_ngd", g_methods);
static struct ubus_object g_obj = {
	.name = "omci_ngd", .type = &g_type, .methods = g_methods, .n_methods = ARRAY_SIZE(g_methods),
};

/* the connection went: the object with it (a new ubusd knows neither its id nor its type's) */
static void obj_down(void)
{
	g_obj_added = false;
	C.obj_up = false;
	g_obj.id = 0;
	g_type.id = 0;
	g_obj.has_subscribers = false;
}

/* add the object on this connection (bounded as the subscriber's registration; a timeout marks the connection ended, which
 * the next ngd_ub_service shuts down and the caller retries) */
static void obj_add(void)
{
	int r;
	bool ok;
	if (!g_serve || !g_up || g_obj_added)
		return;
	obj_down();
	sync_begin();
	r = ubus_add_object(&g_ctx, &g_obj);
	drain_pending();
	ok = sync_end();
	if (r == 0 && ok && !g_ctx.sock.eof) {
		g_obj_added = true;
		C.obj_up = true;
		C.obj_adds++;
		if (g_obj_logged)
			say(6, "ubus: the object omci_ngd is served again");
		g_obj_logged = false;
		return;
	}
	C.obj_fail++;
	if (!g_obj_logged)
		say(4, ok ? "ubus: ubusd refused the object omci_ngd; retrying" : "ubus: ubusd did not add the object omci_ngd within 2 s");
	g_obj_logged = true;
}

void ngd_ub_serve(ngd_ub_call_fn fn)
{
	g_call = fn;
	g_serve = fn != NULL;
	obj_add();
}

void ngd_ub_retry_obj(void)
{
	obj_add();
}

bool ngd_ub_ev_subscribed(void)
{
	return g_up && g_obj_added && g_obj.has_subscribers;
}

const struct ngd_ub_rb *ngd_ub_ev_begin(void)
{
	if (!ngd_ub_ev_subscribed())
		return NULL;
	bb_init(&g_eb);
	return &g_eb_ops;
}

int ngd_ub_ev_send(const char *type)
{
	int r;
	if (!ngd_ub_ev_subscribed())
		return -2;
	bb_text_abort(&g_eb);
	if (!headroom_ok(blob_raw_len(g_eb.b.head))) {
		C.ev_dropped++;
		bb_done(&g_eb);
		return -1;
	}
	r = ubus_notify(&g_ctx, &g_obj, type, g_eb.b.head, -1);
	if (r == 0)
		C.ev_sent++;
	else
		C.ev_fail++;
	bb_done(&g_eb);
	drain_pending();
	return r == 0 ? 0 : -2;
}
