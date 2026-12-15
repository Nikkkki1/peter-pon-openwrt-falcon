/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_DETECT_H
#define OMCID_DETECT_H

#include "omcid.h"
#include "str/str.h"
#include "sysglue/omcid_rb.h"

void omcid_det_init(void);
/* one downstream OMCI frame (msg = the frame, len its length) taken at now (the drain's time) */
void omcid_det_rx(const u8 *msg, u32 len, u64 now);
/* one upstream message as sent (the driver accepted it) */
void omcid_det_tx(const u8 *msg, u32 len);
/* the driver's PLOAM state event (env.session) */
void omcid_det_session(u32 cur, u32 prev);
/* the loop's tick: the detections that are due published; returns the next due time (0: nothing pending) */
u64  omcid_det_tick(u64 now);
/* omcid.json / status's `detect` members (env.facts_detect; omcid_facts.c renders them) */
void omcid_det_facts(const struct omcid_rb_ops *rb);

#endif
