/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_keep.h — OUR omcid's KEPT logs: the first provisioning, the latest re-provisioning and the distinct
 * refused requests, kept apart from omci.log's ring for the whole boot (the rules: src/common/omci_keep.h; the files:
 * omcid_sys_keep.c). */
#ifndef OMCID_KEEP_H
#define OMCID_KEEP_H

#include "base/base.h"

/* every record omcid's log writer put into omci.log (main = its map, seq = the record's number), as it was written */
void omcid_keep_record(const void *main, u32 seq, u32 dir, u32 flags, u32 origin, u32 sec, u32 ms, const u8 *m, u32 len);

#endif
