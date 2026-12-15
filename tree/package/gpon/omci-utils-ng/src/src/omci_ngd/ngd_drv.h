/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_DRV_H
#define NGD_DRV_H

#include "base/base.h"

enum { NGD_DEV_ONU = 0, NGD_DEV_OPTIC = 1 };

#define NGD_ONU_READ_BUF   8192u
#define NGD_OPTIC_READ_BUF 1024u

/* fd, or -errno (a missing device is -ENOENT). */
int ngd_drv_open(int dev);
/* ONU: FIO_ONU_EVENT_ENABLE_SET(mask); optic: FIO_OPTIC_EVENT_SET(mask ? OPTIC_ENABLE : OPTIC_DISABLE).
 * 0, the driver's error code, or -errno. */
int ngd_drv_enable(int dev, int fd, u32 mask);
/* Read back what the driver holds for THIS handle (ONU mask / optic 0|1). 0 or an error. */
int ngd_drv_mask(int dev, int fd, u32 *mask);
/* One element into buf (cap >= NGD_*_READ_BUF): its length (>= 8), 0 = FIFO empty, < 0 = -errno.
 * *overflow = the ONU driver's per-handle overflow flag (exchange error == 1); the optic driver has none (false). */
long ngd_drv_read(int dev, int fd, u8 *buf, u32 cap, bool *overflow);
/* The stall guardian's call (omci_ngd.c): stop the driver cloning events into this handle — ONU mask 0 (the driver
 * deletes the handle's FIFO: onu_event_enable_set, mask 0 = teardown only), optic OPTIC_DISABLE. Waits for no reply
 * in the sandbox build (two processes share the handle there). 0 or an error. */
int ngd_drv_suspend(int dev, int fd);
/* FIO_PLOAM_STATE_GET on the ONU handle: {curr_state, previous_state, elapsed_msec}. 0 or an error. */
int ngd_drv_ploam_state(int fd, u32 st[3]);
long ngd_drv_cli(int dev, int fd, const char *cmd, char *reply, u32 cap);
int ngd_drv_open_live(int dev);
/* A typed getter (the 7.5.1 ioctl id, its out size): 0 = answered, 1 = the driver returned an error code, < 0 = -errno of
 * the transport (the caller reopens the handle). Sandbox: an "IOCT" record answered by the fake. */
int ngd_drv_typed(int fd, u32 req, void *buf, u32 len);
void ngd_drv_close(int fd);

#endif
