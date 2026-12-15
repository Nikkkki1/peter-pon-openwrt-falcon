/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_SVC_H
#define OMCID_SVC_H
#include "base/base.h"
#include "../common/omng_intent.h"

struct omci_ctx;
struct omcid_rb_ops;

/* the configuration in force names this intent: at the start and at the end of every reload; recompiles at once.
 * 0 = done; < 0 = a write of the overlay was refused (the document's conflicts say which). */
int  omcid_svc_intent_set(struct omci_ctx *ctx, const struct omcid_intent *in);
/* once, after the MIB is built and before the main loop */
void omcid_svc_init(struct omci_ctx *ctx);
void omcid_svc_line_restarted(struct omci_ctx *ctx);
/* every main-loop pass (now = mono ms, truncated: compare by unsigned difference): compiles once 1 s passes with no frame
 * from the OLT after a write to a placement class or a MIB rebuild — or 10 s with no such write, whatever it reads meanwhile */
void omcid_svc_tick(struct omci_ctx *ctx, u32 now_ms);
/* msg_handle, one call per frame of the OLT's (origin OLT): its activity times the tick; a write to a class the placement
 * reads (or a MIB reset) asks for a compile */
void omcid_svc_olt_frame(u16 cls, u8 action);
void omcid_svc_ubus(const struct omcid_rb_ops *rb);
u32  omcid_svc_doc(char *buf, u32 cap);
#define OMCID_SVC_DOC_CAP 155648u
/* the writer's pid for the document's header (the daemon, before omcid_svc_init; unset = null) */
void omcid_svc_set_pid(u32 pid);
/* where the document is written (default OMCID_SVC_DOC; NULL = not written: the unit tests) */
void omcid_svc_doc_at(const char *path);
#define OMCID_SVC_DOC "/var/run/omci-ng/service_map.json"

#endif
