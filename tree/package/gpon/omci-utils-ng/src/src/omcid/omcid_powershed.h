/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_POWERSHED_H
#define OMCID_POWERSHED_H
#include "omcid.h"
#include "base/base.h"

int  omcid_power_ac_off(struct omci_ctx *ctx);
int  omcid_power_ac_on(struct omci_ctx *ctx);
void omcid_powershed_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_powershed_next_deadline(void);        /* absolute ms of the next due timer, 0 = none */
void omcid_powershed_reset(void);                /* process start / tests: no timer pending */

#endif
