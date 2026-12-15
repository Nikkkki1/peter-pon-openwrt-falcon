/* SPDX-License-Identifier: GPL-2.0-only */
/* gpon.c — /dev/onu0 and /dev/optic0 helpers (SYS). ABI and dispatch facts: gpon.h. */
#include "base/base.h"
#include "gpon/gpon.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>

int gpon_open(enum gpon_dev d)
{
	int fd = open(d == GPON_OPTIC ? GPON_OPTIC_DEV : GPON_ONU_DEV, O_RDWR | O_CLOEXEC);
	return fd < 0 ? -errno : fd;
}

long gpon_cli(int fd, enum gpon_dev d, const char *cmd, char *reply, u32 cap)
{
	u32 drvbuf = d == GPON_OPTIC ? GPON_OPTIC_IO_BUF_SIZE : GPON_ONU_IO_BUF_SIZE;
	if (cap < GPON_CLI_BUF) return -EINVAL;
	u32 n = (u32)strlen(cmd);
	if (n == 0) return -EINVAL;
	if (n >= drvbuf - 1) return -E2BIG;                /* the driver would ignore it silently */
	memcpy(reply, cmd, n + 1);                          /* the driver copies length + 1 bytes: NUL included */
	struct gpon_exchange x = { -1, n, reply };           /* error pre-set: an untouched exchange reads as failure */
	int r = ioctl(fd, d == GPON_OPTIC ? GPON_FIO_OPTIC_CLI : GPON_FIO_ONU_CLI, &x);
	if (r < 0) r = -errno;
	if (r < 0) { reply[0] = 0; return r; }
	if (x.error != 0 || x.length == 0 || x.length > cap) { reply[0] = 0; return -EIO; }
	reply[x.length - 1] = 0;                               /* length = size + 1 (the NUL) */
	u32 l = x.length - 1;
	reply[cap - 1] = 0;
	while (l && (reply[l - 1] == '\n' || reply[l - 1] == '\r')) reply[--l] = 0;
	return (long)l;
}

static int typed(int fd, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	int r = ioctl(fd, req, &x);
	if (r < 0) return -errno;
	return x.error;
}

int gpon_onu_ploam_state(int fd, struct gpon_ploam_state *st)
{
	memset(st, 0, sizeof *st);
	return typed(fd, GPON_FIO_PLOAM_STATE_GET, st, sizeof *st);
}

int gpon_onu_event_enable(int fd, u32 mask)
{
	u32 m = mask;
	return typed(fd, GPON_FIO_ONU_EVENT_ENABLE_SET, &m, 4);
}

int gpon_onu_event_mask(int fd, u32 *mask)
{
	return typed(fd, GPON_FIO_ONU_EVENT_ENABLE_GET, mask, 4);
}

long gpon_onu_event_read(int fd, void *buf, u32 cap, bool *overflow)
{
	if (cap < GPON_ONU_EVENT_BUF) return -EINVAL;
	struct gpon_exchange x = { 0, cap, buf };
	int r = ioctl(fd, GPON_FIO_ONU_EVENT_FIFO, &x);
	if (r < 0) r = -errno;
	if (overflow) *overflow = false;
	if (r < 0) return r;
	if (x.error < 0 || x.length == 0) return 0;            /* empty */
	if (overflow) *overflow = x.error == 1;
	if (x.length < sizeof(struct gpon_onu_fifo_header) || x.length > cap) return -EPROTO;
	return (long)x.length;
}
