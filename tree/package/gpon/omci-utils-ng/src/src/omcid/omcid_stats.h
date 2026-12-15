/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_STATS_H
#define OMCID_STATS_H

#include "omcid.h"
#include "base/base.h"

#define OMCID_STATS_DOC "/var/run/omci-ng/omci_stats.json"

void omcid_stats_init(void);
/* a refused answer was sent / the OLT's MIB reset arrived: the tally reads the page's error ring now */
void omcid_stats_note(void);
/* the loop's tick: the document when its content moved (rate-limited); returns the next due time (0: nothing pending) */
u64  omcid_stats_tick(u64 now);
/* omcid's orderly end: the document NOW if anything it shows moved (no rate limit) */
void omcid_stats_flush(void);

#endif
