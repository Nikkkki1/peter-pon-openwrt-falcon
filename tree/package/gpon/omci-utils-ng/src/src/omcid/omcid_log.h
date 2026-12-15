/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_LOG_H
#define OMCID_LOG_H

#include "base/base.h"

/* origin = omcid's MIB origin of the moment (struct mib .origin, OMCID_ORIGIN_*): an upstream record's "who made it" */
void omcid_log_origin_ref(const u8 *origin);
/* gpon.onu.omci_record: false = nothing is recorded from now on (the header's `enabled`) */
void omcid_log_enable(bool on);

#endif
