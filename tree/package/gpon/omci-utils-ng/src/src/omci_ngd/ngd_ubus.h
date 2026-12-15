/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_UBUS_H
#define NGD_UBUS_H
#include <stdbool.h>
#include <stdint.h>
#include "mono/mono.h"

#define NGD_UB_SYNC_MS 2000u   /* the bound of a (re)connection's synchronous steps (< the stall guardian's 3.5 s) */

enum {
	NGD_UB_UP = 1,          /* an omcid object appeared and is being subscribed to (a new omcid process, or the first look) */
	NGD_UB_DOWN,            /* the subscribed object went away (omcid ended) */
	NGD_UB_MIB_RESET,       /* mib.reset {gen, by, data_sync, mono_ms} */
	NGD_UB_OLT,             /* olt.identity {vendor_id, equipment_id, version, inst, mask, mono_ms, origin, known} */
	/* omci.provisioned / omci.refused / omci.stall / recipe.run / policy.loaded fed the compatibility engine
	 * only — the engine, the recipe executor and the policy stage are deleted, and this daemon no longer subscribes to them */
	NGD_UB__N
};

struct ngd_ub_ev {
	int kind;
	uint32_t id;                         /* UP / DOWN: the object id (UP: 0 — the subscription follows) */
	char word[24];                       /* MIB_RESET by · OLT origin */
	uint64_t mono_ms;                    /* the event's own mono_ms (0 when it has none) */
	/* OLT: the stored attributes (hex in the event; bytes here), the Set's mask, the OLT's vendor known since omcid started */
	bool known, have_vendor, have_equip, have_version;
	uint32_t mask, inst;
	uint8_t vendor[4], equip[20], version[14];
	/* MIB_RESET */
	uint32_t gen;
};

typedef void (*ngd_ub_fn)(const struct ngd_ub_ev *ev);
typedef void (*ngd_ub_log_fn)(int prio, const char *msg);   /* prio: syslog's (3 err, 4 warning, 5 notice, 6 info) */

/* sock: the ubusd socket (NULL: libubus's default, /var/run/ubus/ubus.sock); fn: every parsed event; log: the lines */
void ngd_ub_setup(const char *sock, ngd_ub_fn fn, ngd_ub_log_fn log);
/* connect + the subscriber: 0 connected (omcid subscribed to when there), < 0 not (the caller retries later): -1 no ubusd, -2 it
 * refused a step, -3 it did not answer within NGD_UB_SYNC_MS (a wedged ubusd: the caller waits longer before the next try) */
int  ngd_ub_connect(void);
int  ngd_ub_fd(void);                 /* the socket while connected, else -1 */
/* read what ubusd sent (readable != 0) and deliver it: 0 still connected, -1 the connection is gone (shut down here) */
int  ngd_ub_service(int readable);
enum { NGD_UB_M_LIVE = 1, NGD_UB_M_INVENTORY, NGD_UB_M_STATUS, NGD_UB_M_EVENTS, NGD_UB_M_PUBLISH, NGD_UB_M_SFP_RELOAD,
       NGD_UB_M_SFP_DEBUG, NGD_UB_M_SFP_PEEK, NGD_UB_M__N };
#define NGD_UB_REPLY_MAX 81920u        /* a reply's blob at most (the documents: NGD_UB_DOCS_MAX + the small members): far under
                                          ubus's 1 MiB message (ubusd disconnects a client that sends more). ⚠ libubus keeps its
                                          own send buffer at the largest message ever sent (libubus.c `b`, never shrunk) */
#define NGD_UB_DOCS_MAX 65536u         /* the document text of one reply at most: a `live` page is cut to fit */
struct ngd_ub_call {
	int method;                          /* NGD_UB_M_* */
	bool have_seq, have_inv_seq, have_since, have_slow_since, slow;
	bool watch;
	uint64_t seq;                        /* status / events: the version the caller holds (opaque, < 2^53) */
	uint32_t inv_seq;                    /* inventory: the inv_seq the caller holds */
	uint32_t since, slow_since;          /* live: the newest FAST / SLOW sample the caller holds (a negative one = 0) */
};
/* a reply / event builder (the blob_buf here; JSON text in the host test) */
struct ngd_ub_rb {
	void *u;
	void (*u32)(void *u, const char *name, uint32_t v);
	void (*u64)(void *u, const char *name, uint64_t v);
	void (*boolean)(void *u, const char *name, bool v);
	void (*str)(void *u, const char *name, const char *s);
	void (*array_open)(void *u, const char *name);
	void (*array_close)(void *u);
	/* one string built in pieces (a document): open, put…, close — or abort (nothing of it stays). put < 0: the string or
	 * the reply would pass its budget (NGD_UB_DOCS_MAX / NGD_UB_REPLY_MAX); name NULL inside an array */
	int  (*text_open)(void *u, const char *name);
	int  (*text_put)(void *u, const char *p, uint32_t n);
	void (*text_close)(void *u);
	void (*text_abort)(void *u);
	uint32_t (*text_room)(void *u);      /* document bytes this reply may still take */
};
#define NGD_UB_ERR 9u                  /* UBUS_STATUS_UNKNOWN_ERROR (libubus.h, not seen by the rt side): no reply body */
/* the rt side's answer to one call: a ubus status (0 = the reply built through rb is sent) */
typedef int (*ngd_ub_call_fn)(const struct ngd_ub_call *c, const struct ngd_ub_rb *rb);
void ngd_ub_serve(ngd_ub_call_fn fn);          /* enable the object: added now when connected, else at the next connect */
void ngd_ub_retry_obj(void);                   /* the object not added on this connection: try again (bounded) */
#ifdef NGD_SANDBOX
void ngd_ub_sbx_docs_max(uint32_t v);          /* TEST BUILD ONLY: the documents' budget of the next replies (0 = NGD_UB_DOCS_MAX) */
#endif
/* events: true while the object has a subscriber; begin = a fresh builder (NULL without a subscriber: nothing is built);
 * send: 0 sent, -1 dropped (no send headroom), -2 libubus refused it */
bool ngd_ub_ev_subscribed(void);
const struct ngd_ub_rb *ngd_ub_ev_begin(void);
int  ngd_ub_ev_send(const char *type);

struct ngd_ub_counts {
	uint32_t connects, lost, sync_timeouts, objects, removed;
	uint32_t events[NGD_UB__N];         /* parsed notifications per kind (index = NGD_UB_*) */
	uint32_t bad;                       /* a notification of a known type that did not parse */
	bool up, subscribed;
	/* the object omci_ngd */
	bool obj_up;                         /* added on this connection */
	uint32_t obj_adds, obj_fail;         /* additions done / refused or unanswered */
	uint32_t calls[NGD_UB_M__N];         /* calls answered per method (index = NGD_UB_M_*) */
	uint32_t bad_args, reply_dropped, reply_fail;
	uint32_t ev_sent, ev_dropped, ev_fail, outq_unknown;
};
void ngd_ub_counts(struct ngd_ub_counts *out);

#endif
