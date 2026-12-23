/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_GLUE_H
#define OMCID_GLUE_H
#include <stdint.h>
#include "../omcid_net_ops.h"

/* ------------------------------------------------------------------------------------------------------- libuci */
/* `uci -q get <path>` in-process: the value (a list: its items joined by one space, the CLI's output), a section's type
 * for "pkg.section"; >= 0 = the value's full length (out holds it NUL-terminated, cut to cap - 1: a return >= cap means out
 * holds a cut value), < 0 = no such option / section. */
long omcid_glue_uci_get(const char *path, char *out, uint32_t cap);
/* a BATCH of reads (one configuration resolve): between begin and end every omcid_glue_uci_get shares one context —
 * each package loaded once, the values of one moment of its file; nested calls count, the outermost end frees it */
void omcid_glue_uci_batch_begin(void);
void omcid_glue_uci_batch_end(void);
/* /etc/config/<pkg> loads (0) or not (-1) — a reload refuses an unreadable gpon file */
int  omcid_glue_uci_pkg_ok(const char *pkg);
/* the same for a START: 0 loads, 1 the file is absent, 2 gpon alone: it has no section 'onu' (or is empty, zeros), -1 it exists and does not
 * load — why = libuci's reason with the line and byte ("Parse error (too many arguments) at line 44, byte 37"), never the
 * line's text */
int  omcid_glue_uci_pkg_err(const char *pkg, char *why, uint32_t cap);

/* ------------------------------------------------------------------------------------------------------ libubus */
typedef void (*omcid_glue_event_fn)(void *user, const char *type, const char *iface, const char *action);
typedef void (*omcid_glue_log_fn)(int prio, const char *msg);      /* prio: syslog's (4 warning, 5 notice, 6 info) */

void     omcid_glue_ubus_setup(omcid_glue_event_fn ev, void *user, omcid_glue_log_fn log);
int      omcid_glue_ubus_connect(void);           /* 0 = connected + the event handler registered; < 0 = not (retry) */
int      omcid_glue_ubus_fd(void);                /* the ubusd socket, or -1 while down */
int      omcid_glue_ubus_service(uint64_t now_ms, int readable);
uint64_t omcid_glue_ubus_next_due(void);          /* absolute ms of the netifd request's next timer, 0 = none */
int      omcid_glue_net_set(const char *name, const struct omcid_net_opt *o, uint32_t n);
int      omcid_glue_net_remove(const char *name);
/* the device netifd reports for interface `iface` (`network.interface.<iface> status` "device"), synchronous within
 * timeout_ms — on the loop's connection, or one of its own before the loop connects: 0 = in out, -1 = none */
int      omcid_glue_net_device(const char *iface, char *out, uint32_t cap, int timeout_ms);

/* ------------------------------------------------------------------------------------- the ubus object "omcid"
 * `ubus call omcid reload {"by"?, "dry_run"?, "credentials"?}` and
 * `ubus call omcid reregister {"by"?, "reason"?}`. A call is DEFERRED (ubus_defer_request): the handler only checks and queues
 * it; omcid's loop takes it (omcid_glue_ubus_take), does the work outside libubus's dispatch and answers it
 * (omcid_glue_ubus_reply). The object is added at the first connection (libubus re-adds it on a reconnect); calls still
 * queued when the connection goes are dropped. */
enum { OMCID_GLUE_REQ_RELOAD = 1, OMCID_GLUE_REQ_REREGISTER = 2 };
struct omcid_glue_req {
	int      kind;            /* OMCID_GLUE_REQ_* */
	char     by[33];          /* the caller's label ([A-Za-z0-9._-], at most 32; "ubus" when absent or not that) */
	char     reason[65];      /* reregister's free text (printable ASCII, cut at 64), "" when none */
	int      dry_run;         /* reload: the plan only */
	int      credentials;     /* reload: apply a changed GPON serial / PLOAM password inside the re-registration */
	uint32_t slot;            /* the handle omcid_glue_ubus_reply answers */
};
struct omcid_glue_reply {
	const char *result;                        /* ok · partial · refused · failed */
	int dry_run, reregistered;
	const char *line, *mib, *credentials;      /* NULL = not in the reply */
	uint32_t took_ms;
	uint32_t nreasons, nlive, nref;
	const char *const *reasons, *const *live, *const *ref_key, *const *ref_why;
};
int  omcid_glue_ubus_take(struct omcid_glue_req *out);                    /* 1 = one taken (oldest first), 0 = none */
void omcid_glue_ubus_reply(uint32_t slot, const struct omcid_glue_reply *r);
int  omcid_glue_ubus_object(void);                                        /* 1 = "omcid" is registered with ubusd */

#include "omcid_rb.h"
typedef void (*omcid_glue_api_inline_fn)(const struct omcid_api_req *r, const struct omcid_rb_ops *rb);
void omcid_glue_api_setup(omcid_glue_api_inline_fn fn);
int  omcid_glue_api_take(struct omcid_api_req *out);                      /* 1 = one taken (oldest first), 0 = none */
int  omcid_glue_api_pending(void);                                        /* 1 = a deferred API request waits */
const struct omcid_rb_ops *omcid_glue_api_reply_begin(void);
void omcid_glue_api_send(uint32_t slot);
int  omcid_glue_ev_subscribed(int obj);
const struct omcid_rb_ops *omcid_glue_ev_begin(int obj);
void omcid_glue_ev_send(int obj, const char *type);
void omcid_glue_ev_counts(struct omcid_ev_counts out[OMCID_EV_OBJ_N]);

#endif
