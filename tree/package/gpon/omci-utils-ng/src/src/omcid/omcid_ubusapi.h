/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_UBUSAPI_H
#define OMCID_UBUSAPI_H
#include "omcid.h"
#include "sysglue/omcid_rb.h"
#include "str/str.h"
#include <sys/socket.h>

/* ---------------------------------------------------------------------------------------------- the generation pair */
enum { OMCID_CHG_NONE = 0, OMCID_CHG_CREATE, OMCID_CHG_DELETE, OMCID_CHG_SET, OMCID_CHG_TABLE, OMCID_CHG_OTHER };
void omcid_mib_touch(struct mib *m, int op, u16 cls, u16 inst, u16 mask);   /* seq + 1; op != NONE: mib.change */
void omcid_mib_event(struct mib *m, int op, u16 cls, u16 inst, u16 mask);   /* mib.change only (seq already moved) */
void omcid_mib_built(struct mib *m);                                         /* gen + 1, seq 0, mib.reset */
void omcid_mib_reset_kept(struct mib *m);   /* mib.reset {rebuilt: false} — a reset ran, the MIB kept (gen unchanged) */
void omcid_mib_reset_noted(struct mib *m, u64 now_ms);                       /* every MIB reset, rebuilt or not */
u8   omcid_mib_origin(struct mib *m, u8 origin);                             /* set; returns the previous */
const char *omcid_origin_name(u8 origin);
const char *omcid_reset_by_name(u8 by);
/* after msg_handle answered one frame (omcid_core.c): B1 and the frame's events (mib.change of an OLT write, mib.upload,
 * olt.identity). rsp / rlen: the answer it built (rlen <= 0: none) */
void omcid_api_frame_done(struct omci_ctx *ctx, struct mib *mib, const u8 *req, u32 len, const u8 *rsp, int rlen);

void omcid_api_facts_render(const struct omcid_rb_ops *rb, const struct mib *mib);
/* the same members as JSON text (no braces): the daemon's "did the facts change since the file was written" test */
void omcid_api_facts_text(strbuf *sb, const struct mib *mib);
void omcid_api_omci_count(u32 dir, const u8 *m, u32 len);
void omcid_api_omci_send_failed(void);

/* ------------------------------------------------------------------------------------ what the daemon wires in */
struct omcid_api_env {
	/* the omcid section of omcid.json, its members (omcid_cfg_render + omcid_api_facts_render): `status` renders them into its
	 * reply with the renderer that writes the file */
	void (*status)(const struct omcid_rb_ops *rb);
	/* `profile_export` — the applied configuration's profile as an export, its members into rb; false = it cannot
	 * be exported, why says so (nothing was written into rb) */
	bool (*profile_export)(const struct omcid_rb_ops *rb, char *why, u32 cap);
	/* `profile_resolve` — the draft (JSON text, n bytes) resolved over the saved configuration, its answer's members into
	 * rb (omcid_profile.h omcid_profile_draft_render); false = refused, why says so (nothing was written into rb) */
	bool (*profile_resolve)(const struct omcid_rb_ops *rb, const char *draft, u32 n, char *why, u32 cap);
	void (*ev_counts)(struct omcid_ev_counts out[OMCID_EV_OBJ_N]);   /* the glue's per-object notify counters */
	u64  (*now_ms)(void);
	omcid_core_log_fn log;
	void (*session)(u32 cur, u32 prev);
	void (*facts_detect)(const struct omcid_rb_ops *rb);
};
void omcid_api_set_env(const struct omcid_api_env *env);
void omcid_api_ev_provisioned(u32 cycle, u32 quiet_ms, u64 reset_ms);
void omcid_api_ev_refused(u16 cls, u16 inst, u8 action, u8 result, bool fresh);
void omcid_api_ev_stall(const char *kind, bool routine, u32 silent_ms);
/* the event sink (the glue): has_subs = somebody subscribed to the object; begin = a fresh event builder for it (false:
 * nothing to build); send = R1's headroom check, then ubus_notify (the counters are the glue's) */
struct omcid_ev_sink {
	bool (*has_subs)(int obj);
	const struct omcid_rb_ops *(*begin)(int obj);
	void (*send)(int obj, const char *type);
};
void omcid_api_set_sink(const struct omcid_ev_sink *sink);

/* ------------------------------------------------------------------------------------------------- the methods */
/* one request: the reply into rb (its root table) */
void omcid_api_run(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_req *r, const struct omcid_rb_ops *rb);
/* the queue was full: {"ok": false, "error": "busy"} */
void omcid_api_busy(const struct omcid_rb_ops *rb);
/* `cli` keeps the rest of ONE long reply (src/common/omci_cli.h); the loop frees it when its time is up: due = that
 * absolute ms (0 = nothing kept), tick = free it when now is past it */
u64  omcid_api_cli_due(void);
void omcid_api_cli_tick(u64 now);
/* status's "api" block: what the loop spent on API requests */
void omcid_api_served(int kind, u32 ms);

/* --------------------------------------------------------------------------------------------------- the events */
void omcid_api_ev_session(u32 cur, u32 prev);                 /* the driver's PLOAM state event (omcid_alarm.c) */
void omcid_api_ev_notify(const u8 *frame, u32 len);           /* an alarm / AVC the ONU sends (the daemon's notify TX) */
/* a reload / re-registration answered (omcid_main.c): config.applied {keys, reregistered}; session.reregister */
void omcid_api_ev_applied(const char *const *keys, u32 nkeys, bool reregistered, const char *by, const char *result);
void omcid_api_ev_rereg(const char *phase, const char *by, const char *result);   /* result NULL: not in the event */
/* omcid.omci: one message of the OMCI recording's record points (omcid_hook.h omio_inproc_tap, called by
 * omcid_sys_log.c omio_record); m = the message as it was, credentials included */
bool omcid_api_omci_wanted(void);
void omcid_api_omci_event(u32 dir, const u8 *m, u32 len, u32 flags, s32 ring_n);


/* ------------------------------------------------------------------------------------------- test seams (host) */
const char *omcid_api_errname(int code);
void omcid_api_reset_state(void);                             /* the module's counters back to zero (tests) */

#endif
