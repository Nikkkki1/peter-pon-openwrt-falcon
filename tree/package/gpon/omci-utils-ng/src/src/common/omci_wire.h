/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCI_WIRE_H
#define OMCI_WIRE_H

#include "base/base.h"

#define OMIO_IOC_SEND  0x87c00424u
#define OMIO_IOC_EVENT 0x400802c8u
#define OMIO_EV_RX     4u

/* OLT-G attributes in mask order: bit 15 vendor id (4 B), bit 14 equipment id (20 B), bit 13 OLT version (14 B) */
#define OMIO_OLT_MASK_VENDOR  0x8000u
#define OMIO_OLT_MASK_EQUIP   0x4000u
#define OMIO_OLT_MASK_VERSION 0x2000u
#define OMIO_OLT_VENDOR_LEN   4u
#define OMIO_OLT_EQUIP_LEN    20u
#define OMIO_OLT_VERSION_LEN  14u

#define OMIO_DEV_BASE  0x0Au
#define OMIO_DEV_EXT   0x0Bu
#define OMIO_MT_AR     0x40u
#define OMIO_MT_AK     0x20u
#define OMIO_MT_ACTION 0x1Fu
#define OMIO_ACT_CREATE 4u
#define OMIO_ACT_DELETE 6u
#define OMIO_ACT_SET   8u
#define OMIO_ACT_GET   9u
#define OMIO_ACT_MIB_UPLOAD 13u
#define OMIO_ACT_MIB_UPLOAD_NEXT 14u
#define OMIO_ACT_RESET 15u
#define OMIO_ACT_SYNC_TIME 24u       /* Synchronize time (ME 256): the start of the PM intervals */
#define OMIO_ACT_GET_CURRENT 28u     /* Get current data: a PM history data ME's current interval */
#define OMIO_CLASS_DATA 2u
#define OMIO_CLASS_SW   7u
#define OMIO_CLASS_OLT  131u
#define OMIO_CLASS_ONU  256u
#define OMIO_CLASS_ONU2 257u

#define OMIO_DIR_DOWN 0u
#define OMIO_DIR_UP   1u

/* Actions whose response carries a result/reason byte first (baseline content[0] = message byte 8; extended
 * message byte 10): create 4, delete 6, set 8, get 9, MIB reset 15, test 18, start/download/end software download
 * 19-21, activate 22, commit 23, synchronize time 24, reboot 25, get next 26, get current data 28, set table 29.
 * NOT: get all alarms 11/12, MIB upload 13/14 (a count or data), notifications 16/17/27. */
#define OMIO_RESULT_ACTIONS ((1u << 4) | (1u << 6) | (1u << 8) | (1u << 9) | (1u << 15) | (1u << 18) | (1u << 19) | \
			     (1u << 20) | (1u << 21) | (1u << 22) | (1u << 23) | (1u << 24) | (1u << 25) | (1u << 26) | \
			     (1u << 28) | (1u << 29))

#define OMIO_TRACE_MSG     48u
#define OMIO_TRF_TRUNC     0x01u   /* len > what the record keeps (omcid's log: OLOG_MSG_MAX bytes) */
#define OMIO_TRF_SECRET    0x02u
#define OMIO_TRF_EXT       0x04u   /* device id 0x0B (extended message) */
#define OMIO_TRF_DROPPED   0x10u   /* upstream, always with INTERNAL: not sent — omcid was told it was sent, nothing reached
                                    * the driver (a notification rule's drop, DROPPED alone, went with the rules engine) */
#define OMIO_TRF_INTERNAL  0x20u

static inline bool omio_injection_tci(u16 tci)
{
	return (tci >= 0xB3DDu && tci <= 0xB3DFu) || (tci >> 8) == 0xFEu;
}

#endif
