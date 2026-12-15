/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_ALARM_H
#define OMCID_ALARM_H

#include "omcid.h"
#include "base/base.h"

/* ============================================================================ constants (DATA unless marked) */
#define OMCID_ALARMS_NUM          224u
#define OMCID_ALARM_BITMAP_SIZE    28u
#define OMCID_MT_ALARM             16u
#define OMCID_MT_AVC               17u
#define OMCID_ALARM_COPY_TIMEOUT_MS 60000u
#define OMCID_ALARM_NEXT_PER_EXT   61u
#define OMCID_ALARM_REC_SIZE       32u
#define OMCID_ALARM_MSG_EXT_LEN    29u
#define OMCID_AVC_BASELINE_VALUES  30u
#define OMCID_ANIG_INSTANCE    0x8001u
#define OMCID_ONUG_INSTANCE        0u

#define OMCID_ME_PROP_NO_UPLOAD   0x0001u
#define OMCID_ME_PROP_HAS_ALARMS  0x0002u
#define OMCID_ME_PROP_HAS_ARC     0x0004u
#define OMCID_ME_PROP_PM          0x0018u

#define OMCID_ARC_DISABLED 0u
#define OMCID_ARC_ENABLED  1u

#define OMCID_GAA_MODE_ALL     0u
#define OMCID_GAA_MODE_NO_ARC  1u

#define OMCID_ONU_EV_PLOAM_STATE        3u
#define OMCID_ONU_EV_LINK_STATE_CHANGE 13u  /* payload {port, old, new, speed, duplex} 5 x u32 */
#define OMCID_ONU_EV_ALARM             18u  /* payload {kind 0=SD/1=SF, active} 2 x u32 */
#define OMCID_ONU_EV_LAN_PORT_INIT     20u  /* payload {port, flag} 2 x u32 */
#define OMCID_ONU_EV_LAN_LOOP_DETECT   21u
#define OMCID_OPTIC_EV_ALARM            4u  /* OUR optic driver OPTIC_FIFO_ALARM; payload {code, val} 2 x u32 */
#define OMCID_IOC_LAN_PORT_CFG_GET 0xc0340704u
#define OMCID_LAN_PORT_CFG_SIZE    52u

/* ===================================================================== the outbound-notification seam
 * ONE entry for every autonomous ONU->OLT frame (Alarm, AVC, TCA — and the PM agent's TCAs if it wants it): a complete
 * wire frame (header + content + trailer/length + MIC). The hook returns 0 or -errno; no hook = dropped (returns 0).
 * The daemon sets it to its omci_tx wrapper; the unit test sets a capture. */
typedef int (*omcid_notify_fn)(struct omci_ctx *ctx, const u8 *frame, u32 len);
void omcid_notify_hook_set(omcid_notify_fn fn);
int  omcid_notify_issue(struct omci_ctx *ctx, const u8 *frame, u32 len);
void omcid_notify_rx(const struct omci_msg *m);
bool omcid_notify_extended(void);
void omcid_notify_format_reset(void);
void omcid_notify_enable(bool on);
bool omcid_notify_enabled(void);

int  omcid_alarm_set(struct omci_ctx *ctx, struct me *me, u8 alarm, bool active);
int  omcid_alarm_set_by_id(struct omci_ctx *ctx, u16 class_id, u16 instance, u8 alarm, bool active);
int  omcid_alarm_get(struct omci_ctx *ctx, const struct me *me, u8 alarm, bool *active);
int  omcid_alarm_bitmap_get(struct omci_ctx *ctx, const struct me *me, u8 out[OMCID_ALARM_BITMAP_SIZE]);
int  omcid_alarm_send(struct omci_ctx *ctx, const struct me *me, const u8 bitmap[OMCID_ALARM_BITMAP_SIZE], u8 seq);
u8   omcid_alarm_seq_get(void);
void omcid_alarm_seq_reset(void);
bool omcid_alarm_me_suppressed(const struct me *me);
/* class properties for a class id (0 = not an alarm/AVC/ARC class here); the AVC attribute mask */
u16  omcid_class_prop(u16 class_id);
u16  omcid_class_avc_mask(u16 class_id);

/* ===================================================================== AVC + the internal attribute write */
int omcid_avc_send(struct omci_ctx *ctx, const struct me *me, u8 attr);
/* an AVC naming NO attribute (mask 0, the content zero) — Nokia's omciMgr sends one for ME 441 after a reset action
 * (an AVC built from an empty attribute struct: the mask serialised from it is 0). Gated as omcid_avc_send (a hidden ME,
 * processing disabled) */
int omcid_avc_send_empty(struct omci_ctx *ctx, const struct me *me);
int omcid_attr_write(struct omci_ctx *ctx, struct me *me, u8 attr, const void *buf, u32 size, u16 suppress_avc);

/* ===================================================================== ARC */
int omcid_arc_interval_set(struct omci_ctx *ctx, struct me *me, u8 interval);

/* ===================================================================== Get all alarms (ONU-Data actions 11/12) */
/* latch the snapshot (returns the ME count); resets the alarm sequence number to 0; arms the 60-s cleanup */
u16 omcid_alarm_snapshot(struct omci_ctx *ctx, struct mib *mib, u8 mode);
u32 omcid_alarm_snapshot_read(struct omci_ctx *ctx, u16 seq, u32 per, u8 *out, u32 cap);
u32 omcid_alarm_snapshot_count(void);   /* 0 = no snapshot */
/* the two ONU-Data action handlers — wire them as me_onu_data.actions[11] / [12] */
enum omci_result omcid_alarm_action_get_all_alarms(struct omci_ctx *ctx, struct mib *mib, struct me *me,
						   const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omcid_alarm_action_get_all_alarms_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
							const struct omci_msg *req, struct omci_rsp *rsp);

/* ===================================================================== driver events + timers */
/* An ONU event-FIFO element other than OMCI (id 4): `data` = the payload after the 8-byte {id, len} header (big-endian
 * words, as the driver wrote them). Returns 1 if the id is one this module acts on (even when the event changed
 * nothing), 0 if it is not this module's, <0 on an error. Ids handled: 13, 18, 20. */
int omcid_alarm_onu_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len);
/* An optic event-FIFO element (FIO_OPTIC_EVENT_FIFO): only id 4 (alarm {code, val}) is acted on. Same returns. */
int omcid_alarm_optic_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len);
/* The observer of the ANI-G "low received optical power" alarm (263 / 0x8001, alarm 0): called after an optic event changed that
 * bit, outside the MIB lock, with the bit's new state (the daemon logs the 1490 nm reading there; NULL = none) */
typedef void (*omcid_rxlow_fn)(struct omci_ctx *ctx, bool active);
void omcid_rxlow_hook_set(omcid_rxlow_fn fn);
/* Advance the module clock and fire every due timer (ARC expiry, snapshot cleanup). Call at the top of every loop
 * iteration with a monotonic ms clock (mono_ms); the timers a handler arms are relative to the last tick. */
void omcid_alarm_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_alarm_next_deadline(void);   /* absolute ms of the next due timer, 0 = none */

#endif /* OMCID_ALARM_H */
