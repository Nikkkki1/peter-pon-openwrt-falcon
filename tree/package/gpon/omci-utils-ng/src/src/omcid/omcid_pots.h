/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_POTS_H
#define OMCID_POTS_H
#include "omcid.h"
#include "base/base.h"

#define OMCID_POTS_CLASS 53u

void omcid_pots_tick(struct omci_ctx *ctx, u64 now_ms);
u64  omcid_pots_next_deadline(void);   /* 1 (= at once) while a shutdown is pending, else 0 */

#endif
