/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_HOOK_H
#define OMCID_HOOK_H

#include "base/base.h"
#include "omci_wire.h"

/* the two OMCI ids (= omci_wire.h OMIO_IOC_SEND / OMIO_IOC_EVENT, asserted in omcid_hook.c; = omcid.h OMCID_IOC_OMCI_SEND /
 * OMCID_IOC_EVENT_FIFO, asserted in omcid_api.c) */
#define OMIO_HOOK_SEND  0x87c00424u   /* FIO_GPE_OMCI_SEND: the upstream message, before the driver */
#define OMIO_HOOK_EVENT 0x400802c8u   /* FIO_ONU_EVENT_FIFO: the downstream element, after the driver */

/* THE routing rule. OMIO_HOOK_BYPASS(req): the request goes straight to the driver; omio_hook_id(req): it goes through the
 * hook. */
#define OMIO_HOOK_BYPASS(req) ((req) != OMIO_HOOK_SEND && (req) != OMIO_HOOK_EVENT)
static inline __attribute__((always_inline)) bool omio_hook_id(u32 req)
{
	return !OMIO_HOOK_BYPASS(req);
}

/* the driver behind the hook: the kernel's ioctl with the caller's return convention (omcid: 0 / -errno). The hook only ever
 * tests the sign of what it returns, and returns it unchanged. */
typedef int (*omio_next_fn)(int fd, unsigned long request, void *arg);

void omio_init(void);
/* the pure half's start (omcid_hook.c): the OMCI counters count this process (attaches 1) */
void omio_hook_init(void);
int omio_hook(int fd, u32 req, void *arg, omio_next_fn next);
/* the start-time PON-line cycle of OUR omcid (omcid_sys_crash.c omio_start_cycle): called by omcid's main after its
 * options, before it opens a device. *crashed = a crash marker was consumed. The result: */
enum { OMIO_START_FIRST = 0,         /* the boot's first omcid (no status document, no crash): nothing done */
       OMIO_START_CYCLED = 1,        /* the line was enabled: switched off, 200 ms, on — the ONU re-registers */
       OMIO_START_NOT_ENABLED,       /* left alone (omci_api_start enables it) */
       OMIO_START_UNREADABLE,        /* its state cannot be read: left alone */
       OMIO_START_NOT_OFF,           /* it could not be switched off: no re-registration */
       OMIO_START_NOT_ON,            /* switching it back on FAILED: the ONU is off the PON */
       OMIO_START_NO_DEV,            /* /dev/onu0 cannot be opened */
       OMIO_START_NO_MEM,
       OMIO_START_MARKER_STUCK };    /* a crash marker that cannot be consumed: the line left alone (logged) */
int omio_start_cycle(bool *crashed);
u8 omio_start_dg(void);

bool omio_inproc_tap_on(void);
void omio_inproc_tap(u32 dir, const u8 *m, u32 len, u32 flags, s32 n);
void omio_inproc_record_held(const u8 *msg, u32 len);
struct omio_stats;
const struct omio_stats *omio_counters(void);
void omio_counters_clock(u64 now_ms);
void omio_counters_restore(const struct omio_stats *prev);
/* the rule omio_counters_restore applies, on any two structs (hook_test pins it): *c += *p as described above */
void omio_counters_add(struct omio_stats *c, const struct omio_stats *p);

u32 omio_record(u32 dir, u32 flags, const u8 *m, u32 len);
void omcid_api_omci_count(u32 dir, const u8 *m, u32 len);
void omcid_api_omci_send_failed(void);


#endif
