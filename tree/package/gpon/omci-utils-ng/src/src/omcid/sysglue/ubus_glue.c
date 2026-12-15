/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <linux/sockios.h>
#include <libubox/blobmsg.h>
#include <libubox/uloop.h>
#include <libubus.h>
#include "omcid_glue.h"
#include "../../common/omci_cli.h"   /* the `cli` method's contract (OMCI_CLI_LINE_MAX) */

#define STEP_MS   30000u          /* the `ubus` CLI's default -t 30 per call (ubus cli.c) */
#define IFQ_MAX   4u

static const char *const g_paths[] = { "/var/run/ubus/ubus.sock", "/var/run/ubus.sock" };

static struct ubus_context g_ctx;
static bool g_inited, g_up;
static const char *g_path;
static struct ubus_event_handler g_ev;
static omcid_glue_event_fn g_fn;
static void *g_user;
static omcid_glue_log_fn g_log;

static void say(int prio, const char *fmt, const char *a, const char *b)
{
	char m[160];
	if (!g_log)
		return;
	snprintf(m, sizeof m, fmt, a ? a : "", b ? b : "");
	g_log(prio, m);
}

static void drain_pending(void)
{
	if (g_inited && !list_empty(&g_ctx.pending) && g_ctx.pending_timer.cb && !g_ctx.stack_depth)
		g_ctx.pending_timer.cb(&g_ctx.pending_timer);
}

/* ---------------------------------------------------------------------------------------------- the listener */
enum { EV_IFACE, EV_ACTION, __EV_MAX };
static const struct blobmsg_policy g_ev_policy[__EV_MAX] = {
	[EV_IFACE] = { .name = "interface", .type = BLOBMSG_TYPE_STRING },
	[EV_ACTION] = { .name = "action", .type = BLOBMSG_TYPE_STRING },
};

static void ev_cb(struct ubus_context *ctx, struct ubus_event_handler *ev, const char *type, struct blob_attr *msg)
{
	struct blob_attr *tb[__EV_MAX];
	(void)ctx; (void)ev;
	if (!msg || blobmsg_parse(g_ev_policy, __EV_MAX, tb, blob_data(msg), blob_len(msg)) != 0)
		return;
	if (!tb[EV_IFACE] || !tb[EV_ACTION])
		return;
	if (g_fn)
		g_fn(g_user, type, blobmsg_get_string(tb[EV_IFACE]), blobmsg_get_string(tb[EV_ACTION]));
}

/* ------------------------------------------------------------------------------- the dynamic-interface requests */
struct net_if {               /* per interface name: what this process last asked netifd for */
	char name[24];
	bool removing;             /* our remove sent, the object not yet gone */
	void *last;                /* the add_dynamic message last sent and accepted (NULL: none) */
	size_t len;
};
static struct {
	struct {
		char name[24];
		bool remove;
		struct blob_buf b;     /* add_dynamic's message, built when queued (the caller's strings are its stack) */
	} q[IFQ_MAX];
	unsigned n;
	enum { NP_IDLE, NP_CALL, NP_GONE } phase;   /* a call in flight / waiting for the object to leave ubusd */
	bool done, gone, cur_remove, add_after;
	bool wait_netifd;          /* the head is an add and netifd has no "network" object: wait for it, at most until netifd_due */
	int status;
	char cur[24];
	struct blob_buf curb;      /* the request being carried out (its add_dynamic message) */
	uint64_t deadline, netifd_due;
	struct ubus_request req;
	struct net_if ifs[IFQ_MAX];
} F;
static struct ubus_event_handler g_rmev, g_addev;

static void step_done(struct ubus_request *req, int ret)
{
	(void)req;
	F.done = true;
	F.status = ret;
}

/* a newer request for the current interface is queued: the current one's add is not sent (the newer one decides) */
static bool superseded(void)
{
	for (unsigned i = 0; i < F.n; i++)
		if (!strcmp(F.q[i].name, F.cur))
			return true;
	return false;
}

/* the current request (F.cur, its message F.curb) back at the HEAD of the queue — remove: it was a remove, else an add — unless
 * a newer request for its interface is queued (that one decides). The message buffer moves to the queue slot, a free slot's
 * buffer to the current one */
static void requeue(bool remove)
{
	if (superseded())
		return;
	if (F.n >= IFQ_MAX) {                                 /* (never: two names, one entry each) */
		say(4, "[omcid] netifd %s: queue full, not sent%s", F.cur, "");
		return;
	}
	struct blob_buf spare = F.q[IFQ_MAX - 1u].b;          /* slot n.. is free (n < IFQ_MAX) */
	memmove(&F.q[1], &F.q[0], sizeof F.q[0] * (IFQ_MAX - 1u));
	F.q[0].b = F.curb;
	F.curb = spare;
	snprintf(F.q[0].name, sizeof F.q[0].name, "%s", F.cur);
	F.q[0].remove = remove;
	F.n++;
}

/* the connection to ubusd is lost (or made again): a request in flight or waited for is unfinished — its answer, or netifd's
 * removal event, is gone with the connection — so it goes back to the queue (requeue) and starts again after the reconnect */
static void abort_inflight(void)
{
	const bool held = F.phase != NP_IDLE;
	if (F.phase == NP_CALL)
		ubus_abort_request(&g_ctx, &F.req);
	F.phase = NP_IDLE;
	F.done = F.gone = false;
	for (unsigned i = 0; i < IFQ_MAX; i++)
		F.ifs[i].removing = false;
	if (held)
		requeue(F.cur_remove && !F.add_after);
}

static void pop(void)
{
	struct blob_buf keep = F.q[0].b;                      /* the buffer moves to the free tail slot */
	memmove(&F.q[0], &F.q[1], sizeof F.q[0] * (IFQ_MAX - 1u));
	F.q[IFQ_MAX - 1u].b = keep;
	F.n--;
}

/* the name's record (made on first use; NULL only when every slot is another name's — IFQ_MAX names, two are used) */
static struct net_if *ifrec(const char *name)
{
	unsigned i, freei = IFQ_MAX;
	for (i = 0; i < IFQ_MAX; i++) {
		if (!strcmp(F.ifs[i].name, name))
			return &F.ifs[i];
		if (!F.ifs[i].name[0] && freei == IFQ_MAX)
			freei = i;
	}
	if (freei == IFQ_MAX)
		return NULL;
	snprintf(F.ifs[freei].name, sizeof F.ifs[freei].name, "%s", name);
	return &F.ifs[freei];
}

static void forget_last(struct net_if *r)
{
	if (!r)
		return;
	free(r->last);
	r->last = NULL;
	r->len = 0;
}

/* does ubusd hold the object? answered by ubusd, never by netifd: 1 yes · 0 no (NOT_FOUND) · -1 not known (the connection to
 * ubusd failed: the caller keeps its request, requeue) */
static int obj_lookup(const char *obj, uint32_t *id)
{
	uint32_t tmp;
	int rc = ubus_lookup_id(&g_ctx, obj, id ? id : &tmp);
	drain_pending();
	return rc == 0 ? 1 : rc == UBUS_STATUS_NOT_FOUND ? 0 : -1;
}

/* does netifd have the interface (its ubus object)? as obj_lookup */
static int iface_present(const char *name, uint32_t *id)
{
	char obj[48];
	snprintf(obj, sizeof obj, "network.interface.%s", name);
	return obj_lookup(obj, id);
}

/* ubusd's object-removal event: the object of the interface being dropped has left */
static void rm_cb(struct ubus_context *ctx, struct ubus_event_handler *ev, const char *type, struct blob_attr *msg)
{
	static const struct blobmsg_policy pol[1] = { { .name = "path", .type = BLOBMSG_TYPE_STRING } };
	struct blob_attr *tb[1];
	const char *pfx = "network.interface.";
	(void)ctx; (void)ev; (void)type;
	if (F.phase == NP_IDLE || !msg || blobmsg_parse(pol, 1, tb, blob_data(msg), blob_len(msg)) != 0 || !tb[0])
		return;
	const char *p = blobmsg_get_string(tb[0]);
	if (!strncmp(p, pfx, strlen(pfx)) && !strcmp(p + strlen(pfx), F.cur))
		F.gone = true;
}

/* ubusd's object-addition event: netifd's "network" object is back (a netifd start, or its reconnect to a restarted ubusd) —
 * an add waiting for it goes */
static void add_cb(struct ubus_context *ctx, struct ubus_event_handler *ev, const char *type, struct blob_attr *msg)
{
	static const struct blobmsg_policy pol[1] = { { .name = "path", .type = BLOBMSG_TYPE_STRING } };
	struct blob_attr *tb[1];
	(void)ctx; (void)ev; (void)type;
	if (F.wait_netifd && msg && blobmsg_parse(pol, 1, tb, blob_data(msg), blob_len(msg)) == 0 && tb[0] &&
	    !strcmp(blobmsg_get_string(tb[0]), "network"))
		F.wait_netifd = false;
}

/* send one call for the current request: remove (of the interface's object) or add_dynamic; false = not sent — the request
 * kept (requeue) when ubusd could not be reached, or, for an add, netifd has no "network" object yet (wait_netifd) */
static bool send_call(uint64_t now, bool rm, uint32_t id)
{
	static struct blob_buf empty;
	if (!rm) {
		int up = obj_lookup("network", &id);
		if (up <= 0) {
			requeue(false);
			if (up == 0) {
				F.wait_netifd = true;
				F.netifd_due = now + STEP_MS;
				say(5, "[omcid] netifd is not running: interface %s%s is set up when it starts", F.cur, "");
			}
			return false;
		}
	}
	blob_buf_init(&empty, 0);
	if (ubus_invoke_async(&g_ctx, id, rm ? "remove" : "add_dynamic", rm ? empty.head : F.curb.head, &F.req) != 0) {
		if (g_ctx.sock.eof)
			requeue(rm && !F.add_after);                  /* the connection went: sent again after the reconnect */
		else
			say(4, "[omcid] netifd: the request for interface %s%s could not be sent", F.cur, "");
		return false;
	}
	F.req.complete_cb = step_done;
	ubus_complete_request_async(&g_ctx, &F.req);
	F.cur_remove = rm;
	F.phase = NP_CALL;
	F.done = false;
	F.deadline = now + STEP_MS;
	return true;
}

/* take the queue's head as the current request and start it; false = finished at once (nothing to send) */
static bool start_head(uint64_t now)
{
	struct blob_buf t = F.curb;
	F.curb = F.q[0].b;                                    /* the message moves to the current slot, the old buffer to the queue */
	F.q[0].b = t;
	const bool rm = F.q[0].remove;
	snprintf(F.cur, sizeof F.cur, "%s", F.q[0].name);
	pop();
	struct net_if *r = ifrec(F.cur);
	uint32_t id = 0;
	int present = iface_present(F.cur, &id);
	F.gone = false;
	F.add_after = false;
	if (present < 0) {
		requeue(rm);                                      /* ubusd not reached: after the reconnect */
		return false;
	}
	if (!present) {
		if (r)
			r->removing = false;
		forget_last(r);
		if (rm)
			return false;                                 /* nothing to remove */
		return send_call(now, false, 0);
	}
	if (rm) {
		forget_last(r);
		if (r && r->removing)
			return false;                                 /* our remove is already dropping it */
		return send_call(now, true, id);
	}
	size_t len = blob_raw_len(F.curb.head);
	if (r && !r->removing && r->last && r->len == len && !memcmp(r->last, F.curb.head, len))
		return false;                                     /* what netifd runs already: nothing to change */
	forget_last(r);
	F.add_after = true;
	if (r && r->removing) {                               /* our remove is on its way: wait for it */
		F.phase = NP_GONE;
		F.deadline = now + STEP_MS;
		return true;
	}
	return send_call(now, true, id);
}

/* advance as far as possible without waiting: a finished (or timed-out) step lets the next one go; stops at a connection that
 * failed (the request kept for the reconnect) */
static void advance(uint64_t now)
{
	for (int guard = 0; guard < 16 && g_up && !g_ctx.sock.eof; guard++) {
		if (F.phase == NP_CALL) {
			if (!F.done && now < F.deadline)
				return;
			struct net_if *r = ifrec(F.cur);
			if (!F.done) {
				ubus_abort_request(&g_ctx, &F.req);
				say(4, "[omcid] netifd did not answer within 30 s for interface %s%s", F.cur, "");
			} else if (F.status != 0 && !(F.cur_remove && (F.status == UBUS_STATUS_INVALID_ARGUMENT ||
								    F.status == UBUS_STATUS_NOT_FOUND))) {
				say(4, "[omcid] netifd refused the request for interface %s: %s", F.cur, ubus_strerror(F.status));
			}
			F.phase = NP_IDLE;
			if (!F.cur_remove) {
				if (r && F.done && F.status == 0 && (r->last = malloc(blob_raw_len(F.curb.head))) != NULL) {
					r->len = blob_raw_len(F.curb.head);
					memcpy(r->last, F.curb.head, r->len);
				}
			} else if (r) {
				/* answered (INVALID_ARGUMENT: netifd is already removing it; NOT_FOUND: already gone) — the object leaves
				 * ubusd when the teardown has finished */
				r->removing = F.status != UBUS_STATUS_NOT_FOUND;
			}
			if (F.cur_remove && F.add_after && !superseded()) {
				F.phase = NP_GONE;
				F.deadline = now + STEP_MS;
			}
			continue;
		}
		if (F.phase == NP_GONE) {
			struct net_if *r = ifrec(F.cur);
			bool late = now >= F.deadline;
			if (superseded()) {
				F.phase = NP_IDLE;                        /* the newer request waits for the removal itself */
				continue;
			}
			if (!F.gone && !late)
				return;
			int present = iface_present(F.cur, NULL);
			if (present < 0) {
				F.phase = NP_IDLE;
				requeue(false);                           /* ubusd not reached: the add after the reconnect */
				return;
			}
			if (present) {
				if (!late) {
					F.gone = false;                       /* another interface's object, or not yet: keep waiting */
					return;
				}
				say(4, "[omcid] netifd still had interface %s 30 s after it was asked to remove it%s; the new settings "
				    "are sent anyway", F.cur, "");
			}
			if (r)
				r->removing = false;
			F.phase = NP_IDLE;
			(void)send_call(now, false, 0);
			continue;
		}
		if (!F.n)
			return;
		if (F.wait_netifd) {
			if (now < F.netifd_due)
				return;                                   /* netifd's "network" not back yet (add_cb wakes it) */
			F.wait_netifd = false;                        /* the bound: ask again */
		}
		(void)start_head(now);
	}
}

static void put_opt(struct blob_buf *b, const struct omcid_net_opt *o)
{
	if (o->key >= OMCID_NK_N)
		return;
	const struct omcid_net_keydef *d = &omcid_net_keys[o->key];
	if (d->kind == OMCID_NET_LIST) {
		void *a = blobmsg_open_array(b, d->name);
		for (unsigned k = 0; k < o->n && k < 2u; k++)
			blobmsg_add_string(b, NULL, o->v[k] ? o->v[k] : "");
		blobmsg_close_array(b, a);
	} else {
		blobmsg_add_string(b, d->name, o->v[0] ? o->v[0] : "");
	}
}

/* queue one request: a waiting one for the same interface is replaced in place; 0 queued, -1 the queue is full */
static int net_queue(const char *name, bool remove, const struct omcid_net_opt *o, uint32_t n)
{
	unsigned i;
	if (strlen(name) >= sizeof F.q[0].name)
		return -1;
	F.wait_netifd = false;                                /* a new request asks netifd again (a remove needs none) */
	for (i = 0; i < F.n && strcmp(F.q[i].name, name); i++) {}
	if (i == F.n) {
		if (F.n >= IFQ_MAX) {
			say(4, "[omcid] netifd %s: queue full, not sent%s", name, "");
			return -1;
		}
		F.n++;
	}
	snprintf(F.q[i].name, sizeof F.q[i].name, "%s", name);
	F.q[i].remove = remove;
	blob_buf_init(&F.q[i].b, 0);
	if (!remove) {
		blobmsg_add_string(&F.q[i].b, "name", name);
		for (uint32_t k = 0; k < n; k++)
			put_opt(&F.q[i].b, &o[k]);
	}
	return 0;
}

/* the device netifd reports for one interface (`ubus call network.interface.<iface> status`: "device") — synchronous,
 * bounded by timeout_ms, on the loop's connection when it is up (a reload) or on one of its own (the start reads its
 * configuration before the loop connects). The lookup is ubusd's own answer (no such object -> at once); only a netifd that
 * has the object and is slow costs the bound. 0 = the device in out; -1 = none (no ubusd, no netifd, no such interface, no
 * "device", no answer in time) */
static void dev_cb(struct ubus_request *req, int type, struct blob_attr *msg)
{
	static const struct blobmsg_policy pol[1] = { { .name = "device", .type = BLOBMSG_TYPE_STRING } };
	struct blob_attr *tb[1];
	char *out = req->priv;
	(void)type;
	if (msg && blobmsg_parse(pol, 1, tb, blob_data(msg), blob_len(msg)) == 0 && tb[0])
		snprintf(out, 64, "%s", blobmsg_get_string(tb[0]));
}

int omcid_glue_net_device(const char *iface, char *out, uint32_t cap, int timeout_ms)
{
	static struct blob_buf empty;
	struct ubus_context *c = g_up ? &g_ctx : NULL;
	char obj[48], dev[64] = "";
	uint32_t id = 0;
	int rc = -1;
	if (cap)
		out[0] = 0;
	if (snprintf(obj, sizeof obj, "network.interface.%s", iface) >= (int)sizeof obj)
		return -1;
	if (!c) {
		uloop_handle_sigchld = false;                     /* omcid_glue.h: no SIGCHLD handler from uloop_init */
		for (unsigned i = 0; i < sizeof g_paths / sizeof g_paths[0] && !c; i++)
			c = ubus_connect(g_paths[i]);
		if (!c)
			return -1;
	}
	blob_buf_init(&empty, 0);
	if (ubus_lookup_id(c, obj, &id) == 0 &&
	    ubus_invoke(c, id, "status", empty.head, dev_cb, dev, timeout_ms) == 0 && dev[0] && strlen(dev) < cap) {
		memcpy(out, dev, strlen(dev) + 1u);
		rc = 0;
	}
	if (c == &g_ctx)
		drain_pending();
	else
		ubus_free(c);
	return rc;
}

int omcid_glue_net_set(const char *name, const struct omcid_net_opt *o, uint32_t n)
{
	return net_queue(name, false, o, n);
}

int omcid_glue_net_remove(const char *name)
{
	return net_queue(name, true, NULL, 0);
}

uint64_t omcid_glue_ubus_next_due(void)
{
	if (!g_up || (!F.n && F.phase == NP_IDLE))
		return 0;
	if (F.phase != NP_IDLE)
		return F.deadline;
	return F.wait_netifd ? F.netifd_due : 1;              /* 1 = now: a queued request waits for its send */
}

#define REQ_MAX 8u
static struct {
	bool used, taken, api;
	uint32_t seq;
	struct ubus_request_data req;
	struct omcid_glue_req r;
	struct omcid_api_req a;   /* api: the parsed API request (sysglue/omcid_rb.h) */
	char *text;               /* a deferred cli's line (a.ptext), freed with the slot */
} g_q[REQ_MAX];
static uint32_t g_qseq;
static bool g_obj_added;

enum { RL_BY, RL_DRY, RL_CRED, __RL_MAX };
static const struct blobmsg_policy g_rl_policy[__RL_MAX] = {
	[RL_BY] = { .name = "by", .type = BLOBMSG_TYPE_STRING },
	[RL_DRY] = { .name = "dry_run", .type = BLOBMSG_TYPE_BOOL },
	[RL_CRED] = { .name = "credentials", .type = BLOBMSG_TYPE_BOOL },
};
enum { RR_BY, RR_REASON, __RR_MAX };
static const struct blobmsg_policy g_rr_policy[__RR_MAX] = {
	[RR_BY] = { .name = "by", .type = BLOBMSG_TYPE_STRING },
	[RR_REASON] = { .name = "reason", .type = BLOBMSG_TYPE_STRING },
};

static void label(char *dst, size_t cap, struct blob_attr *a)
{
	const char *s = a ? blobmsg_get_string(a) : NULL;
	size_t n = s ? strlen(s) : 0;
	bool ok = n > 0 && n < cap;
	for (size_t i = 0; ok && i < n; i++)
		ok = (s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '.' ||
		     s[i] == '_' || s[i] == '-';
	snprintf(dst, cap, "%s", ok ? s : "ubus");
}

static int queue(struct ubus_context *ctx, struct ubus_request_data *req, const struct omcid_glue_req *r)
{
	for (uint32_t i = 0; i < REQ_MAX; i++)
		if (!g_q[i].used) {
			g_q[i].used = true;
			g_q[i].taken = false;
			g_q[i].api = false;
			g_q[i].seq = ++g_qseq;
			g_q[i].r = *r;
			g_q[i].r.slot = i;
			ubus_defer_request(ctx, req, &g_q[i].req);
			return UBUS_STATUS_OK;
		}
	say(4, "[omcid] ubus: a %s request refused: %s requests are already waiting", r->kind == OMCID_GLUE_REQ_RELOAD ?
	    "reload" : "reregister", "8");
	return UBUS_STATUS_UNKNOWN_ERROR;
}
struct bb {
	struct blob_buf b;
	void *ck[32];
	int depth;
};
static struct bb g_rb, g_eb;

static void bb_table_open(void *u, const char *n)
{
	struct bb *x = u;
	if (x->depth < 32)
		x->ck[x->depth] = blobmsg_open_table(&x->b, n);
	x->depth++;
}
static void bb_table_close(void *u)
{
	struct bb *x = u;
	if (x->depth > 0 && --x->depth < 32)
		blobmsg_close_table(&x->b, x->ck[x->depth]);
}
static void bb_array_open(void *u, const char *n)
{
	struct bb *x = u;
	if (x->depth < 32)
		x->ck[x->depth] = blobmsg_open_array(&x->b, n);
	x->depth++;
}
static void bb_array_close(void *u)
{
	struct bb *x = u;
	if (x->depth > 0 && --x->depth < 32)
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
static void bb_s32(void *u, const char *n, int32_t v) { blobmsg_add_u32(&((struct bb *)u)->b, n, (uint32_t)v); }
static void bb_u64(void *u, const char *n, uint64_t v) { blobmsg_add_u64(&((struct bb *)u)->b, n, v); }
static void bb_bool(void *u, const char *n, bool v) { blobmsg_add_u8(&((struct bb *)u)->b, n, v ? 1 : 0); }
static void bb_str(void *u, const char *n, const char *s) { blobmsg_add_string(&((struct bb *)u)->b, n, s ? s : ""); }
static void bb_hex(void *u, const char *n, const uint8_t *p, uint32_t len)
{
	static const char d[] = "0123456789abcdef";
	char *s = blobmsg_alloc_string_buffer(&((struct bb *)u)->b, n, 2u * len + 1u);
	if (!s)
		return;
	for (uint32_t i = 0; i < len; i++) {
		s[2 * i] = d[p[i] >> 4];
		s[2 * i + 1] = d[p[i] & 15];
	}
	s[2 * len] = 0;
	blobmsg_add_string_buffer(&((struct bb *)u)->b);
}
static void bb_null(void *u, const char *n) { blobmsg_add_field(&((struct bb *)u)->b, BLOBMSG_TYPE_UNSPEC, n, NULL, 0); }
static uint32_t bb_size(void *u) { return blob_raw_len(((struct bb *)u)->b.head); }
static void bb_mark(void *u, struct omcid_rb_mark *m)
{
	struct bb *x = u;
	m->len = blob_raw_len(x->b.head);
	m->depth = (uint32_t)x->depth;
	m->first = 0;
}
static void bb_rewind(void *u, const struct omcid_rb_mark *m)
{
	struct bb *x = u;
	/* every attribute after the mark lives past head's end at the mark (blob_add appends at blob_next(head)): cutting the
	 * head's length back drops them; the nests open at the mark keep their offsets (closed later from the new end) */
	blob_set_raw_len(x->b.head, m->len);
	x->depth = (int)m->depth;
}
static const struct omcid_rb_ops g_rb_ops = {
	&g_rb, bb_table_open, bb_table_close, bb_array_open, bb_array_close, bb_u32, bb_s32, bb_u64, bb_bool, bb_str, bb_hex,
	bb_null, bb_size, bb_mark, bb_rewind,
};
static const struct omcid_rb_ops g_eb_ops = {
	&g_eb, bb_table_open, bb_table_close, bb_array_open, bb_array_close, bb_u32, bb_s32, bb_u64, bb_bool, bb_str, bb_hex,
	bb_null, bb_size, bb_mark, bb_rewind,
};

static void bb_init(struct bb *x)
{
	blob_buf_init(&x->b, 0);
	x->depth = 0;
}

static void bb_done(struct bb *x)
{
	if (x->b.buflen > 65536)
		blob_buf_free(&x->b);
}

static omcid_glue_api_inline_fn g_inline;

static bool num_of(struct blob_attr *a, uint32_t *out)
{
	int64_t v;
	if (!a)
		return false;
	switch (blobmsg_type(a)) {
	case BLOBMSG_TYPE_INT8:  v = blobmsg_get_u8(a); break;
	case BLOBMSG_TYPE_INT16: v = (int16_t)blobmsg_get_u16(a); break;
	case BLOBMSG_TYPE_INT32: v = (int32_t)blobmsg_get_u32(a); break;
	case BLOBMSG_TYPE_INT64: v = (int64_t)blobmsg_get_u64(a); break;
	default: return false;
	}
	if (v < 0 || v > 0xffffffffll)
		return false;
	*out = (uint32_t)v;
	return true;
}

static bool bool_of(struct blob_attr *a, bool dflt, bool *ok)
{
	uint32_t v;
	if (!a)
		return dflt;
	if (blobmsg_type(a) == BLOBMSG_TYPE_BOOL)
		return blobmsg_get_bool(a);
	if (num_of(a, &v))
		return v != 0;
	*ok = false;
	return dflt;
}



enum { A_CLASS, A_INST, A_ATTRS, A_INTERVAL, A_CURSOR, A_MAXB, A_CLASSES, A_VALUES, A_META, A_SHOWN, A_LINE, A_MORE, A_SET, __A_MAX };
static const struct blobmsg_policy g_api_policy[__A_MAX] = {
	[A_CLASS] = { .name = "class", .type = BLOBMSG_TYPE_UNSPEC },
	[A_INST] = { .name = "inst", .type = BLOBMSG_TYPE_UNSPEC },
	[A_ATTRS] = { .name = "attrs", .type = BLOBMSG_TYPE_UNSPEC },
	[A_INTERVAL] = { .name = "interval", .type = BLOBMSG_TYPE_UNSPEC },
	[A_CURSOR] = { .name = "cursor", .type = BLOBMSG_TYPE_STRING },
	[A_MAXB] = { .name = "max_bytes", .type = BLOBMSG_TYPE_UNSPEC },
	[A_CLASSES] = { .name = "classes", .type = BLOBMSG_TYPE_ARRAY },
	[A_VALUES] = { .name = "values", .type = BLOBMSG_TYPE_UNSPEC },
	[A_META] = { .name = "meta", .type = BLOBMSG_TYPE_UNSPEC },
	[A_SHOWN] = { .name = "shown", .type = BLOBMSG_TYPE_UNSPEC },     /* mib.dump / me.get: the shown entities too */
	[A_LINE] = { .name = "line", .type = BLOBMSG_TYPE_STRING },      /* cli, the command line */
	[A_MORE] = { .name = "more", .type = BLOBMSG_TYPE_UNSPEC },      /* cli, the next page of a long reply */
	[A_SET] = { .name = "set", .type = BLOBMSG_TYPE_UNSPEC },        /* profile_resolve, the draft (a table) */
};
/* the policies `ubus -v list omcid` shows per method (the same parser reads every one) */
static const struct blobmsg_policy p_dump[] = {
	{ .name = "cursor", .type = BLOBMSG_TYPE_STRING }, { .name = "max_bytes", .type = BLOBMSG_TYPE_INT32 },
	{ .name = "classes", .type = BLOBMSG_TYPE_ARRAY }, { .name = "values", .type = BLOBMSG_TYPE_BOOL },
	{ .name = "meta", .type = BLOBMSG_TYPE_BOOL }, { .name = "shown", .type = BLOBMSG_TYPE_BOOL },
};
static const struct blobmsg_policy p_get[] = {
	{ .name = "class", .type = BLOBMSG_TYPE_INT32 }, { .name = "inst", .type = BLOBMSG_TYPE_INT32 },
	{ .name = "attrs", .type = BLOBMSG_TYPE_ARRAY }, { .name = "interval", .type = BLOBMSG_TYPE_INT32 },
	{ .name = "shown", .type = BLOBMSG_TYPE_BOOL },
};
static const struct blobmsg_policy p_cli[] = {
	{ .name = "line", .type = BLOBMSG_TYPE_STRING }, { .name = "more", .type = BLOBMSG_TYPE_INT32 },
};
static const struct blobmsg_policy p_resolve[] = {
	{ .name = "set", .type = BLOBMSG_TYPE_TABLE },
};

static const struct { const char *name; int kind; } g_api_names[] = {
	{ "status", OMCID_API_STATUS }, { "mib.state", OMCID_API_MIB_STATE }, { "mib.dump", OMCID_API_MIB_DUMP },
	{ "me.get", OMCID_API_ME_GET }, { "cli", OMCID_API_CLI }, { "services", OMCID_API_SERVICES },
	{ "tv", OMCID_API_TV }, { "olt_asked", OMCID_API_OLT_ASKED }, { "profile_export", OMCID_API_PROFILE_EXPORT },
	{ "profile_resolve", OMCID_API_PROFILE_RESOLVE }, { "unit_cells", OMCID_API_UNIT_CELLS },
};

static int api_kind(const char *method)
{
	for (unsigned i = 0; i < ARRAY_SIZE(g_api_names); i++)
		if (!strcmp(g_api_names[i].name, method))
			return g_api_names[i].kind;
	return 0;
}

static bool api_inline(int kind)
{
	return kind == OMCID_API_STATUS || kind == OMCID_API_MIB_STATE ||
	       kind == OMCID_API_SERVICES ||  /* the Service Map is in memory — read, never computed, by the call */
	       kind == OMCID_API_TV ||        /* the TV document is rendered from memory (no driver call) */
	       kind == OMCID_API_OLT_ASKED || /* the ledger is omcid's memory (no driver call) */
	       kind == OMCID_API_PROFILE_EXPORT;   /* the applied profile is omcid's memory (no driver call) */
}

/* profile_resolve's draft table as JSON text — strings and arrays of strings as they are, any other value as null (the
 * rt side's reader then names it: src/common/omng_draft.h). NULL = longer than OMCID_API_SET_MAX bytes, or no memory. (The
 * glue's own writer: omcid links no libblobmsg_json) */
struct jsb { char *p; size_t n; bool over; };
static void jsb_put(struct jsb *b, const char *s, size_t l)
{
	if (b->over || b->n + l > OMCID_API_SET_MAX) {
		b->over = true;
		return;
	}
	memcpy(b->p + b->n, s, l);
	b->n += l;
}
static void jsb_str(struct jsb *b, const char *s)
{
	jsb_put(b, "\"", 1);
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		char e[8];
		if (c == '"' || c == '\\') {
			e[0] = '\\';
			e[1] = (char)c;
			jsb_put(b, e, 2);
		} else if (c < 0x20u) {
			snprintf(e, sizeof e, "\\u%04x", c);
			jsb_put(b, e, 6);
		} else {
			jsb_put(b, s, 1);
		}
	}
	jsb_put(b, "\"", 1);
}
static char *set_json(struct blob_attr *t)
{
	struct jsb b = { malloc(OMCID_API_SET_MAX + 1u), 0, false };
	struct blob_attr *c, *x;
	size_t rem, rem2;
	bool first = true;
	if (!b.p)
		return NULL;
	jsb_put(&b, "{", 1);
	blobmsg_for_each_attr(c, t, rem) {
		if (!first)
			jsb_put(&b, ",", 1);
		first = false;
		jsb_str(&b, blobmsg_name(c));
		jsb_put(&b, ":", 1);
		if (blobmsg_type(c) == BLOBMSG_TYPE_STRING) {
			jsb_str(&b, blobmsg_get_string(c));
		} else if (blobmsg_type(c) == BLOBMSG_TYPE_ARRAY) {
			bool f2 = true;
			jsb_put(&b, "[", 1);
			blobmsg_for_each_attr(x, c, rem2) {
				if (!f2)
					jsb_put(&b, ",", 1);
				f2 = false;
				if (blobmsg_type(x) == BLOBMSG_TYPE_STRING)
					jsb_str(&b, blobmsg_get_string(x));
				else
					jsb_put(&b, "null", 4);
			}
			jsb_put(&b, "]", 1);
		} else {
			jsb_put(&b, "null", 4);
		}
	}
	jsb_put(&b, "}", 1);
	if (b.over) {
		free(b.p);
		return NULL;
	}
	b.p[b.n] = 0;
	return b.p;
}

/* 0 = parsed (r->bad may name a value the rt side answers {"ok": false} for); UBUS_STATUS_INVALID_ARGUMENT = a shape the
 * method cannot take (a missing required argument, a wrong type) */
static int api_parse(int kind, struct blob_attr *msg, struct omcid_api_req *r)
{
	struct blob_attr *tb[__A_MAX], *c;
	bool ok = true;
	size_t rem;
	memset(tb, 0, sizeof tb);
	if (msg)
		blobmsg_parse(g_api_policy, __A_MAX, tb, blob_data(msg), blob_len(msg));
	r->kind = kind;
	r->values = r->meta = true;
	if (tb[A_CLASS]) {
		if (!num_of(tb[A_CLASS], &r->cls) || r->cls > 0xffffu)
			return UBUS_STATUS_INVALID_ARGUMENT;
		r->have |= OMCID_AH_CLS;
	}
	if (tb[A_INST]) {
		if (!num_of(tb[A_INST], &r->inst) || r->inst > 0xffffu)
			return UBUS_STATUS_INVALID_ARGUMENT;
		r->have |= OMCID_AH_INST;
	}
	if (tb[A_INTERVAL]) {
		if (!num_of(tb[A_INTERVAL], &r->interval))
			return UBUS_STATUS_INVALID_ARGUMENT;
		r->have |= OMCID_AH_INTERVAL;
	}
	if (tb[A_ATTRS] && kind == OMCID_API_ME_GET) {
		if (blobmsg_type(tb[A_ATTRS]) != BLOBMSG_TYPE_ARRAY)
			return UBUS_STATUS_INVALID_ARGUMENT;
		blobmsg_for_each_attr(c, tb[A_ATTRS], rem) {
			uint32_t v;
			if (!num_of(c, &v) || r->nattrs >= OMCID_API_ATTRS_MAX)
				return UBUS_STATUS_INVALID_ARGUMENT;
			r->attrs[r->nattrs++] = v;
		}
		r->have |= OMCID_AH_ATTRS;
	}
	if (tb[A_CURSOR]) {
		const char *s = blobmsg_get_string(tb[A_CURSOR]);
		if (strlen(s) > OMCID_API_CURSOR_MAX) {
			r->bad = 1;
			snprintf(r->why, sizeof r->why, "cursor: too long");
		}
		snprintf(r->cursor, sizeof r->cursor, "%s", s);
		r->have |= OMCID_AH_CURSOR;
	}
	if (tb[A_MAXB] && !num_of(tb[A_MAXB], &r->max_bytes))
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (tb[A_CLASSES]) {
		blobmsg_for_each_attr(c, tb[A_CLASSES], rem) {
			uint32_t v;
			if (!num_of(c, &v) || v > 0xffffu)
				return UBUS_STATUS_INVALID_ARGUMENT;
			if (r->nclasses >= OMCID_API_CLASSES_MAX) {
				r->bad = 1;
				snprintf(r->why, sizeof r->why, "classes: at most %u", OMCID_API_CLASSES_MAX);
				break;
			}
			r->classes[r->nclasses++] = v;
		}
		r->have |= OMCID_AH_CLASSES;
	}
	r->values = bool_of(tb[A_VALUES], true, &ok);
	r->meta = bool_of(tb[A_META], true, &ok);
	r->shown = bool_of(tb[A_SHOWN], false, &ok);
	/* cli {line} | cli {more} — exactly one of the two; the line deferred with the request (queue_api copies ptext) */
	if (kind == OMCID_API_CLI) {
		if (!tb[A_LINE] == !tb[A_MORE])
			return UBUS_STATUS_INVALID_ARGUMENT;
		if (tb[A_LINE]) {
			r->ptext = blobmsg_get_string(tb[A_LINE]);
			r->ptext_len = (uint32_t)strlen(r->ptext);
			r->have |= OMCID_AH_LINE;
			if (r->ptext_len > OMCI_CLI_LINE_MAX) {
				r->bad = 1;
				snprintf(r->why, sizeof r->why, "line: at most %u bytes", OMCI_CLI_LINE_MAX);
				r->ptext = NULL;              /* nothing to copy into the queue: the answer is the refusal */
				r->ptext_len = 0;
			}
		} else {
			if (!num_of(tb[A_MORE], &r->more))
				return UBUS_STATUS_INVALID_ARGUMENT;
			r->have |= OMCID_AH_MORE;
		}
	}
	/* profile_resolve {set} — the draft table as JSON text for the rt side's ONE reader (src/common/omng_draft.h);
	 * ptext is set_json's buffer (freed by m_api once the queue holds its own copy) */
	if (kind == OMCID_API_PROFILE_RESOLVE) {
		char *j;
		if (!tb[A_SET] || blobmsg_type(tb[A_SET]) != BLOBMSG_TYPE_TABLE)
			return UBUS_STATUS_INVALID_ARGUMENT;
		j = set_json(tb[A_SET]);
		if (!j) {
			r->bad = 1;
			snprintf(r->why, sizeof r->why, "set: at most %u bytes as JSON", (unsigned)OMCID_API_SET_MAX);
		} else {
			r->ptext = j;
			r->ptext_len = (uint32_t)strlen(j);
			r->have |= OMCID_AH_SET;
		}
	}
	if (!ok) {
		if (kind == OMCID_API_PROFILE_RESOLVE && r->ptext) {
			free((char *)r->ptext);
			r->ptext = NULL;
		}
		return UBUS_STATUS_INVALID_ARGUMENT;
	}
	/* the required arguments, per method */
	switch (kind) {
	case OMCID_API_ME_GET:
		if ((r->have & (OMCID_AH_CLS | OMCID_AH_INST)) != (OMCID_AH_CLS | OMCID_AH_INST))
			return UBUS_STATUS_INVALID_ARGUMENT;
		break;
	default:
		break;
	}
	return 0;
}

static int queue_api(struct ubus_context *ctx, struct ubus_request_data *req, const struct omcid_api_req *a);

static int m_api(struct ubus_context *ctx, struct ubus_object *obj, struct ubus_request_data *req, const char *method,
		 struct blob_attr *msg)
{
	static struct omcid_api_req r;
	int kind = api_kind(method), rc;
	(void)obj;
	if (!kind)
		return UBUS_STATUS_METHOD_NOT_FOUND;
	memset(&r, 0, sizeof r);
	rc = api_parse(kind, msg, &r);
	if (rc)
		return rc;
	if (api_inline(kind)) {
		bb_init(&g_rb);
		if (g_inline)
			g_inline(&r, &g_rb_ops);
		ubus_send_reply(ctx, req, g_rb.b.head);
		bb_done(&g_rb);
		return UBUS_STATUS_OK;
	}
	rc = queue_api(ctx, req, &r);
	if (kind == OMCID_API_PROFILE_RESOLVE && r.ptext)
		free((char *)r.ptext);
	return rc;
}

static int queue_api(struct ubus_context *ctx, struct ubus_request_data *req, const struct omcid_api_req *a)
{
	for (uint32_t i = 0; i < REQ_MAX; i++)
		if (!g_q[i].used) {
			g_q[i].used = true;
			g_q[i].taken = false;
			g_q[i].api = true;
			g_q[i].seq = ++g_qseq;
			g_q[i].a = *a;
			g_q[i].a.slot = i;
			g_q[i].a.seq = g_q[i].seq;
			g_q[i].text = NULL;
			if (a->ptext) {               /* cli's line: the blob goes with this handler; the slot keeps a copy */
				g_q[i].text = malloc(a->ptext_len + 1u);
				if (!g_q[i].text) {
					memset(&g_q[i], 0, sizeof g_q[i]);
					break;
				}
				memcpy(g_q[i].text, a->ptext, a->ptext_len);
				g_q[i].text[a->ptext_len] = 0;
				g_q[i].a.ptext = g_q[i].text;
			}
			ubus_defer_request(ctx, req, &g_q[i].req);
			return UBUS_STATUS_OK;
		}
	bb_init(&g_rb);
	omcid_api_busy(&g_rb_ops);
	ubus_send_reply(ctx, req, g_rb.b.head);
	return UBUS_STATUS_OK;
}

static int m_reload(struct ubus_context *ctx, struct ubus_object *obj, struct ubus_request_data *req, const char *method,
		    struct blob_attr *msg)
{
	struct blob_attr *tb[__RL_MAX];
	struct omcid_glue_req r;
	(void)obj; (void)method;
	memset(&r, 0, sizeof r);
	memset(tb, 0, sizeof tb);
	if (msg)
		blobmsg_parse(g_rl_policy, __RL_MAX, tb, blob_data(msg), blob_len(msg));
	r.kind = OMCID_GLUE_REQ_RELOAD;
	label(r.by, sizeof r.by, tb[RL_BY]);
	r.dry_run = tb[RL_DRY] ? blobmsg_get_bool(tb[RL_DRY]) : 0;
	r.credentials = tb[RL_CRED] ? blobmsg_get_bool(tb[RL_CRED]) : 0;
	return queue(ctx, req, &r);
}

static int m_reregister(struct ubus_context *ctx, struct ubus_object *obj, struct ubus_request_data *req, const char *method,
			struct blob_attr *msg)
{
	struct blob_attr *tb[__RR_MAX];
	struct omcid_glue_req r;
	(void)obj; (void)method;
	memset(&r, 0, sizeof r);
	memset(tb, 0, sizeof tb);
	if (msg)
		blobmsg_parse(g_rr_policy, __RR_MAX, tb, blob_data(msg), blob_len(msg));
	r.kind = OMCID_GLUE_REQ_REREGISTER;
	label(r.by, sizeof r.by, tb[RR_BY]);
	if (tb[RR_REASON]) {
		const char *s = blobmsg_get_string(tb[RR_REASON]);
		size_t k = 0;
		for (; s && *s && k < sizeof r.reason - 1; s++)
			r.reason[k++] = (*s >= 0x20 && *s < 0x7f) ? *s : '?';
		r.reason[k] = 0;
	}
	return queue(ctx, req, &r);
}

static const struct ubus_method g_methods[] = {
	UBUS_METHOD("reload", m_reload, g_rl_policy),
	UBUS_METHOD("reregister", m_reregister, g_rr_policy),
	UBUS_METHOD_NOARG("status", m_api),
	UBUS_METHOD_NOARG("mib.state", m_api),
	UBUS_METHOD("mib.dump", m_api, p_dump),
	UBUS_METHOD("me.get", m_api, p_get),
	UBUS_METHOD("cli", m_api, p_cli),
	/* the Service Map document — what OMCID_SVC_DOC holds (omcid_svc.h) */
	UBUS_METHOD_NOARG("services", m_api),
	/* the TV / multicast overview — what OMCID_TV_DOC holds (omcid_tv.h); a call marks a reader (counters every 10 s) */
	UBUS_METHOD_NOARG("tv", m_api),
	/* what the OLT asked and how the module answered — the section of OMCID_ASKED_DOC (omcid_asked.h) */
	UBUS_METHOD_NOARG("olt_asked", m_api),
	/* the profile of the APPLIED configuration as an export — device, model, based_on, changes
	 * (omcid_profile.h); the unit's exporter (`omng profile export`) reads it here */
	UBUS_METHOD_NOARG("profile_export", m_api),
	/* what the OLT would see with a DRAFT of the owner's identity options laid over the saved configuration — omcid's own
	 * resolver, nothing written (omcid_profile.h omcid_profile_draft_render); deferred: it reads /etc/config/gpon */
	UBUS_METHOD("profile_resolve", m_api, p_resolve),
	UBUS_METHOD_NOARG("unit_cells", m_api),
};
static struct ubus_object_type g_obj_type = UBUS_OBJECT_TYPE("omcid", g_methods);
static struct ubus_object g_obj = {
	.name = "omcid",
	.type = &g_obj_type,
	.methods = g_methods,
	.n_methods = ARRAY_SIZE(g_methods),
};
static struct ubus_object_type g_omci_type = { .name = "omcid.omci", .id = 0, .methods = NULL, .n_methods = 0 };
static struct ubus_object g_omci = { .name = "omcid.omci", .type = &g_omci_type, .methods = NULL, .n_methods = 0 };
static bool g_omci_added;

static void drop_queue(void)
{
	for (uint32_t i = 0; i < REQ_MAX; i++)
		free(g_q[i].text);
	memset(g_q, 0, sizeof g_q);   /* the connection is gone: libubus forgot the requests with it */
}

int omcid_glue_ubus_take(struct omcid_glue_req *out)
{
	int best = -1;
	if (!g_up)
		return 0;
	for (uint32_t i = 0; i < REQ_MAX; i++)
		if (g_q[i].used && !g_q[i].taken && !g_q[i].api && (best < 0 || g_q[i].seq < g_q[best].seq))
			best = (int)i;
	if (best < 0)
		return 0;
	g_q[best].taken = true;
	*out = g_q[best].r;
	return 1;
}

static void add_list(struct blob_buf *b, const char *name, const char *const *v, uint32_t n)
{
	void *c = blobmsg_open_array(b, name);
	for (uint32_t i = 0; i < n; i++)
		blobmsg_add_string(b, NULL, v[i] ? v[i] : "");
	blobmsg_close_array(b, c);
}

void omcid_glue_ubus_reply(uint32_t slot, const struct omcid_glue_reply *r)
{
	static struct blob_buf b;
	if (slot >= REQ_MAX || !g_q[slot].used)
		return;
	if (g_up) {
		blob_buf_init(&b, 0);
		blobmsg_add_string(&b, "result", r->result ? r->result : "failed");
		if (r->dry_run)
			blobmsg_add_u8(&b, "dry_run", 1);
		blobmsg_add_u8(&b, "reregistered", r->reregistered ? 1 : 0);
		if (r->line)
			blobmsg_add_string(&b, "line", r->line);
		if (r->mib)
			blobmsg_add_string(&b, "mib", r->mib);
		if (r->credentials)
			blobmsg_add_string(&b, "credentials", r->credentials);
		add_list(&b, "reasons", r->reasons, r->nreasons);
		add_list(&b, "live", r->live, r->nlive);
		{
			void *c = blobmsg_open_array(&b, "refused");
			for (uint32_t i = 0; i < r->nref; i++) {
				void *o = blobmsg_open_table(&b, NULL);
				blobmsg_add_string(&b, "key", r->ref_key[i] ? r->ref_key[i] : "");
				blobmsg_add_string(&b, "why", r->ref_why[i] ? r->ref_why[i] : "");
				blobmsg_close_table(&b, o);
			}
			blobmsg_close_array(&b, c);
		}
		blobmsg_add_u32(&b, "took_ms", r->took_ms);
		ubus_send_reply(&g_ctx, &g_q[slot].req, b.head);
		ubus_complete_deferred_request(&g_ctx, &g_q[slot].req, UBUS_STATUS_OK);
		drain_pending();
	}
	memset(&g_q[slot], 0, sizeof g_q[slot]);
}

int omcid_glue_ubus_object(void)
{
	return g_up && g_obj_added && g_obj.id != 0;
}

void omcid_glue_api_setup(omcid_glue_api_inline_fn fn)
{
	g_inline = fn;
}

int omcid_glue_api_take(struct omcid_api_req *out)
{
	int best = -1;
	if (!g_up)
		return 0;
	for (uint32_t i = 0; i < REQ_MAX; i++)
		if (g_q[i].used && !g_q[i].taken && g_q[i].api && (best < 0 || g_q[i].seq < g_q[best].seq))
			best = (int)i;
	if (best < 0)
		return 0;
	g_q[best].taken = true;
	*out = g_q[best].a;
	return 1;
}

int omcid_glue_api_pending(void)
{
	for (uint32_t i = 0; i < REQ_MAX; i++)
		if (g_q[i].used && !g_q[i].taken && g_q[i].api)
			return 1;
	return 0;
}

const struct omcid_rb_ops *omcid_glue_api_reply_begin(void)
{
	bb_init(&g_rb);
	return &g_rb_ops;
}

void omcid_glue_api_send(uint32_t slot)
{
	if (slot >= REQ_MAX || !g_q[slot].used || !g_q[slot].api)
		return;
	if (g_up) {
		ubus_send_reply(&g_ctx, &g_q[slot].req, g_rb.b.head);
		ubus_complete_deferred_request(&g_ctx, &g_q[slot].req, UBUS_STATUS_OK);
		drain_pending();
	}
	bb_done(&g_rb);
	free(g_q[slot].text);
	memset(&g_q[slot], 0, sizeof g_q[slot]);
}

/* ---- the events (R1) ---- */
static struct omcid_ev_counts g_evc[OMCID_EV_OBJ_N];

static struct ubus_object *ev_obj(int obj)
{
	return obj == OMCID_EV_OBJ_OMCI ? (g_omci_added ? &g_omci : NULL) : (g_obj_added ? &g_obj : NULL);
}

int omcid_glue_ev_subscribed(int obj)
{
	struct ubus_object *o = obj >= 0 && obj < OMCID_EV_OBJ_N ? ev_obj(obj) : NULL;
	if (!g_up || !o || !o->has_subscribers) {
		if (obj >= 0 && obj < OMCID_EV_OBJ_N && g_up && o)
			g_evc[obj].no_subscriber++;
		return 0;
	}
	return 1;
}

const struct omcid_rb_ops *omcid_glue_ev_begin(int obj)
{
	(void)obj;
	bb_init(&g_eb);
	return &g_eb_ops;
}

static int headroom_ok(int obj, uint32_t need)
{
	int outq = 0, sndbuf = 0;
	socklen_t l = sizeof sndbuf;
	int fd = g_ctx.sock.fd;
	if (ioctl(fd, SIOCOUTQ, &outq) != 0 || getsockopt(fd, SOL_SOCKET, SO_SNDBUF, &sndbuf, &l) != 0) {
		g_evc[obj].outq_unknown++;
		return 1;
	}
	return (int64_t)sndbuf - (int64_t)outq >= (int64_t)need * 2 + 4096;
}

void omcid_glue_ev_send(int obj, const char *type)
{
	struct ubus_object *o;
	if (obj < 0 || obj >= OMCID_EV_OBJ_N)
		return;
	o = ev_obj(obj);
	if (!g_up || !o)
		return;
	if (!headroom_ok(obj, blob_raw_len(g_eb.b.head))) {
		g_evc[obj].dropped++;
		return;
	}
	if (ubus_notify(&g_ctx, o, type, g_eb.b.head, -1) == 0)
		g_evc[obj].sent++;
	else
		g_evc[obj].failed++;
	bb_done(&g_eb);
	drain_pending();
}

void omcid_glue_ev_counts(struct omcid_ev_counts out[OMCID_EV_OBJ_N])
{
	memcpy(out, g_evc, sizeof g_evc);
}

/* ------------------------------------------------------------------------------------------- the connection */
static void lost(struct ubus_context *ctx)
{
	(void)ctx;
	g_up = false;
	drop_queue();
}

void omcid_glue_ubus_setup(omcid_glue_event_fn ev, void *user, omcid_glue_log_fn log)
{
	g_fn = ev;
	g_user = user;
	g_log = log;
}

int omcid_glue_ubus_connect(void)
{
	if (g_up)
		return 0;
	uloop_handle_sigchld = false;                         /* omcid_glue.h: no SIGCHLD handler from uloop_init */
	if (!g_inited) {
		for (unsigned i = 0; i < sizeof g_paths / sizeof g_paths[0] && !g_inited; i++)
			if (ubus_connect_ctx(&g_ctx, g_paths[i]) == 0) {
				g_inited = true;
				g_path = g_paths[i];
			}
		if (!g_inited)
			return -1;
	} else if (ubus_reconnect(&g_ctx, g_path) != 0) {
		const char *other = g_path == g_paths[0] ? g_paths[1] : g_paths[0];
		if (ubus_reconnect(&g_ctx, other) != 0)
			return -1;
		g_path = other;
	}
	g_ctx.connection_lost = lost;
	g_up = true;
	/* ubus_reconnect re-added the handler's object (ubus_refresh_state): obj.id != 0 -> only the "register" call */
	if (ubus_register_event_handler(&g_ctx, &g_ev, "network.interface") != 0) {
		drain_pending();
		g_up = false;
		return -2;
	}
	drain_pending();
	if (ubus_register_event_handler(&g_ctx, &g_rmev, "ubus.object.remove") != 0)
		say(4, "[omcid] ubus: no object-removal events%s%s; a changed IP host setting may take 30 s to apply", "", "");
	drain_pending();
	if (ubus_register_event_handler(&g_ctx, &g_addev, "ubus.object.add") != 0)
		say(4, "[omcid] ubus: no object-addition events%s%s; an IP host setting made while netifd is not running may take "
		    "30 s to apply once it runs", "", "");
	drain_pending();
	abort_inflight();                                     /* a request in flight or waited for: back in the queue (requeue) */
	F.wait_netifd = false;                                /* the new connection asks netifd again */
	/* the object, once (ubus_reconnect's ubus_refresh_state re-adds an object it already knows) */
	if (!g_obj_added) {
		if (ubus_add_object(&g_ctx, &g_obj) == 0)
			g_obj_added = true;
		else
			say(4, "[omcid] ubus: the object omcid could not be added%s%s: reload by SIGHUP only", "", "");
		drain_pending();
	}
	if (!g_omci_added) {
		if (ubus_add_object(&g_ctx, &g_omci) == 0)
			g_omci_added = true;
		else
			say(4, "[omcid] ubus: the object omcid.omci could not be added%s%s", "", "");
		drain_pending();
	}
	return 0;
}

int omcid_glue_ubus_fd(void)
{
	return g_up ? g_ctx.sock.fd : -1;
}

int omcid_glue_ubus_service(uint64_t now_ms, int readable)
{
	if (!g_up)
		return -1;
	if (readable) {
		ubus_handle_event(&g_ctx);
		drain_pending();
	}
	if (!g_up || g_ctx.sock.eof) {
		g_up = false;
		abort_inflight();
		drop_queue();
		return -1;
	}
	advance(now_ms);
	return g_up ? 0 : -1;
}

/* the registration object: an event handler (libubus fills methods / n_methods on the first register) */
__attribute__((constructor)) static void glue_init(void)
{
	memset(&g_ev, 0, sizeof g_ev);
	g_ev.cb = ev_cb;
	memset(&g_rmev, 0, sizeof g_rmev);
	g_rmev.cb = rm_cb;
	memset(&g_addev, 0, sizeof g_addev);
	g_addev.cb = add_cb;
}
