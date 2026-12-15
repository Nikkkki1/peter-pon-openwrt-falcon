/* SPDX-License-Identifier: GPL-2.0-only */
#include "ngd_drv.h"
#include "base/base.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/ioctl.h>

#ifndef NGD_SANDBOX
/* ======================================================================================== the real devices */
#define NGD_FIO_OPTIC_EVENT_FIFO MIPS_IOR(220, 0, 12)
#define NGD_FIO_OPTIC_EVENT_SET  MIPS_IOW(220, 1, 4)
#define NGD_FIO_OPTIC_EVENT_GET  MIPS_IOR(220, 2, 4)

int ngd_drv_open(int dev)
{
	int fd = open(dev == NGD_DEV_OPTIC ? GPON_OPTIC_DEV : GPON_ONU_DEV, O_RDWR | O_CLOEXEC | O_NONBLOCK);
	return fd < 0 ? -errno : fd;                     /* the caller reports the error code (dev_down) */
}

int ngd_drv_enable(int dev, int fd, u32 mask)
{
	if (dev == NGD_DEV_ONU) return gpon_onu_event_enable(fd, mask);
	u32 v = mask ? 1u : 0u;                    /* enum optic_activation: OPTIC_DISABLE 0, OPTIC_ENABLE 1 */
	struct gpon_exchange x = { 0, 4, &v };
	int r = ioctl(fd, NGD_FIO_OPTIC_EVENT_SET, &x);
	if (r < 0) r = -errno;
	return r < 0 ? r : x.error;
}

int ngd_drv_suspend(int dev, int fd)
{
	return ngd_drv_enable(dev, fd, 0);
}

int ngd_drv_mask(int dev, int fd, u32 *mask)
{
	if (dev == NGD_DEV_ONU) return gpon_onu_event_mask(fd, mask);
	u32 v = 0xffffffffu;
	struct gpon_exchange x = { -1, 4, &v };
	int r = ioctl(fd, NGD_FIO_OPTIC_EVENT_GET, &x);
	if (r < 0) return -errno;
	if (x.error != 0 || x.length != 4) return x.error ? x.error : -EPROTO;
	*mask = v;
	return 0;
}

long ngd_drv_read(int dev, int fd, u8 *buf, u32 cap, bool *overflow)
{
	*overflow = false;
	if (dev == NGD_DEV_ONU) {
		if (cap < NGD_ONU_READ_BUF) return -EINVAL;
		return gpon_onu_event_read(fd, buf, cap, overflow);
	}
	if (cap < NGD_OPTIC_READ_BUF) return -EINVAL;
	struct gpon_exchange x = { 0, cap, buf };
	int r = ioctl(fd, NGD_FIO_OPTIC_EVENT_FIFO, &x);
	if (r < 0) return -errno;
	if (x.error != 0 || x.length == 0) return 0;   /* empty: error -1, length 0 */
	if (x.length < 8u || x.length > cap) return -EPROTO;
	return (long)x.length;
}

int ngd_drv_ploam_state(int fd, u32 st[3])
{
	struct gpon_ploam_state s;
	int r = gpon_onu_ploam_state(fd, &s);
	if (r) return r;
	st[0] = s.curr_state;
	st[1] = s.previous_state;
	st[2] = s.elapsed_msec;
	return 0;
}

long ngd_drv_cli(int dev, int fd, const char *cmd, char *reply, u32 cap)
{
	return gpon_cli(fd, dev == NGD_DEV_OPTIC ? GPON_OPTIC : GPON_ONU, cmd, reply, cap);
}

int ngd_drv_open_live(int dev)
{
	return ngd_drv_open(dev);
}

int ngd_drv_typed(int fd, u32 req, void *buf, u32 len)
{
	struct gpon_exchange x = { 0, len, buf };
	int r = ioctl(fd, req, &x);
	if (r < 0) return -errno;
	return x.error ? 1 : 0;
}

void ngd_drv_close(int fd)
{
	if (fd >= 0) close(fd);
}

#else
#define SBX_SOCK_SEQPACKET 5          /* MIPS and generic Linux agree on 5 */
#define SBX_TAG(a, b, c, d) ((u32)(a) << 24 | (u32)(b) << 16 | (u32)(c) << 8 | (u32)(d))

static u8 rec[NGD_ONU_READ_BUF + 16];

int ngd_drv_open(int dev)
{
	int fd = socket(AF_UNIX, SBX_SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0) return -errno;
	int r = io_unix_connect(fd, dev == NGD_DEV_OPTIC ? "./dev/optic0" : "./dev/onu0");
	if (r) {
		close(fd);
		return r == -ECONNREFUSED ? -ENODEV : r;
	}
	return fd;
}

static int req(int fd, u32 tag, u32 arg)
{
	u8 q[8];
	long r;
	set_be32(q, tag);
	set_be32(q + 4, arg);
	r = send(fd, q, 8, 0);
	if (r < 0) r = -errno;
	return r == 8 ? 0 : r < 0 ? (int)r : -EIO;       /* the fake gone: -EPIPE */
}

/* the next RPLY record into rec (WAKEs skipped): its length, or -errno */
static long reply(int fd)
{
	u64 dl = mono_ms() + 2000u;
	for (;;) {
		long n = recv(fd, rec, sizeof rec, MSG_DONTWAIT);
		if (n < 0) n = -errno;
		if (n == -EAGAIN) {
			if (io_poll_one(fd, POLLIN, dl) <= 0) return -ETIMEDOUT;
			continue;
		}
		if (n == 0) return -EPIPE;
		if (n < 0) return n;
		if (n >= 8 && get_be32(rec) == SBX_TAG('R', 'P', 'L', 'Y')) return n;
	}
}

int ngd_drv_open_live(int dev)
{
	int fd = socket(AF_UNIX, SBX_SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (fd < 0) return -errno;
	int r = io_unix_connect(fd, dev == NGD_DEV_OPTIC ? "./dev/optic0.live" : "./dev/onu0.live");
	if (r) {
		close(fd);
		return r == -ECONNREFUSED ? -ENODEV : r;
	}
	return fd;
}

/* "IOCT" u32 req u32 len -> "RPLY" s32 rc s32 error <len bytes> */
int ngd_drv_typed(int fd, u32 req, void *buf, u32 len)
{
	u8 q[12];
	long n;
	set_be32(q, SBX_TAG('I', 'O', 'C', 'T'));
	set_be32(q + 4, req);
	set_be32(q + 8, len);
	n = send(fd, q, 12, 0);
	if (n < 0) n = -errno;
	if (n != 12) return n < 0 ? (int)n : -EIO;
	n = reply(fd);
	if (n < 0) return (int)n;
	if (n < 12) return -EPROTO;
	if ((s32)get_be32(rec + 4) < 0) return (s32)get_be32(rec + 4);
	if ((s32)get_be32(rec + 8) != 0) return 1;
	if ((u32)n - 12u < len) return -EPROTO;
	memcpy(buf, rec + 12, len);
	return 0;
}

long ngd_drv_cli(int dev, int fd, const char *cmd, char *reply_buf, u32 cap)
{
	static u8 q[512];
	u32 n = (u32)strlen(cmd);
	long r;
	if (n + 9u > sizeof q || cap < 2) return -E2BIG;
	set_be32(q, SBX_TAG('C', 'L', 'I', 'Q'));
	set_be32(q + 4, (u32)dev);
	memcpy(q + 8, cmd, n + 1u);
	r = send(fd, q, n + 9u, 0);
	if (r < 0) r = -errno;
	if (r != (long)(n + 9u)) return r < 0 ? r : -EIO;
	r = reply(fd);
	if (r < 0) return r;
	if (r < 8) return -EPROTO;
	if ((s32)get_be32(rec + 4) != 0) return -EIO;
	u32 len = (u32)r - 8u;
	if (len >= cap) len = cap - 1u;
	memcpy(reply_buf, rec + 8, len);
	reply_buf[len] = 0;
	while (len && (reply_buf[len - 1] == '\n' || reply_buf[len - 1] == '\r')) reply_buf[--len] = 0;
	return (long)len;
}

static int rpc(int fd, u32 tag, u32 arg, u32 *out, u32 nout)
{
	long n;
	int r = req(fd, tag, arg);
	if (r) return r;
	n = reply(fd);
	if (n < 0) return (int)n;
	if ((u32)n < 8u + 4u * nout) return -EPROTO;
	for (u32 i = 0; i < nout; i++) out[i] = get_be32(rec + 8 + 4 * i);
	return (int)(s32)get_be32(rec + 4);
}

int ngd_drv_enable(int dev, int fd, u32 mask)
{
	(void)dev;
	return rpc(fd, SBX_TAG('E', 'N', 'A', 'B'), mask, NULL, 0);
}

int ngd_drv_suspend(int dev, int fd)
{
	(void)dev;
	return req(fd, SBX_TAG('S', 'U', 'S', 'P'), 0);
}

int ngd_drv_mask(int dev, int fd, u32 *mask)
{
	(void)dev;
	return rpc(fd, SBX_TAG('M', 'A', 'S', 'K'), 0, mask, 1);
}

int ngd_drv_ploam_state(int fd, u32 st[3])
{
	return rpc(fd, SBX_TAG('P', 'S', 'T', 'A'), 0, st, 3);
}

long ngd_drv_read(int dev, int fd, u8 *buf, u32 cap, bool *overflow)
{
	long n;
	s32 rc, err;
	*overflow = false;
	if (cap < (dev == NGD_DEV_ONU ? NGD_ONU_READ_BUF : NGD_OPTIC_READ_BUF)) return -EINVAL;
	int r = req(fd, SBX_TAG('R', 'E', 'A', 'D'), 0);
	if (r) return r;
	n = reply(fd);
	if (n < 0) return n;
	if (n < 12) return -EPROTO;
	rc = (s32)get_be32(rec + 4);
	err = (s32)get_be32(rec + 8);
	if (rc < 0) return rc;                     /* the ioctl failed */
	if (err < 0 || n == 12) return 0;          /* the driver's "empty" answer */
	u32 len = (u32)n - 12u;
	if (len > cap) return -EPROTO;
	memcpy(buf, rec + 12, len);
	explicit_bzero(rec, (size_t)n);
	*overflow = dev == NGD_DEV_ONU && err == 1;
	return (long)len;
}

void ngd_drv_close(int fd)
{
	if (fd >= 0) close(fd);
}
#endif
