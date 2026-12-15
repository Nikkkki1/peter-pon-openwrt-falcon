/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "base/base.h"
#include "gpon/gpon.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "omcid_hook.h"
#include "omcid_detect.h"

#if defined(__mips__)

#define OMCID_RX_XLEN 1992u
#define OMCID_RX_BUF  2048u          /* the driver copies the whole element regardless of length (gpon/gpon.h) */


_Static_assert(OMCID_IOC_OMCI_SEND == OMIO_HOOK_SEND && OMCID_IOC_EVENT_FIFO == OMIO_HOOK_EVENT,
		 "the hook's two ids are omcid's RX and TX ids");

static int dev_next(int fd, unsigned long request, void *arg)
{
	int r = ioctl(fd, (int)request, arg);
	return r < 0 ? -errno : r;
}

/* (d): THE routing — the two OMCI ids through the hook, everything else straight to the driver */
static int dev_ioctl(int fd, u32 cmd, struct gpon_exchange *x)
{
	if (omio_hook_id(cmd))
		return omio_hook(fd, cmd, x, dev_next);
	return dev_next(fd, cmd, x);
}

int dev_ctl(u8 remote, int fd, u32 cmd, void *p_data, u32 data_sz)
{
	struct gpon_exchange x;
	int rc;
	(void)remote;   /* the 4.5.0 remote-proxy path: not used */
	if (fd < 0)
		return -EBADF;
	if ((cmd >> 29) == 2u && p_data && data_sz)
		memset(p_data, 0, data_sz);
	x.error = 0;
	x.length = data_sz;
	x.p_data = p_data;
	rc = dev_ioctl(fd, cmd, &x);
	return x.error < rc ? x.error : rc;
}

/* the seams the PURE omci_api_* layer routes through */
static int dev_issue_onu(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	return dev_ctl(0, ctx->onu_fd, cmd, data, size);
}

static int dev_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	return dev_ctl(0, ctx->optic_fd, cmd, data, size);
}

static int dev_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	int f = fd == OMCID_FD_ONU ? ctx->onu_fd : fd == OMCID_FD_OPTIC ? ctx->optic_fd :
		fd == OMCID_FD_ONU_EV ? ctx->onu_fd_nfc : ctx->optic_fd_nfc;
	return dev_ctl(0, f, cmd, data, size);
}

int omci_ctx_open(struct omci_ctx *ctx, struct mib *mib)
{
	int fd;
	memset(ctx, 0, sizeof *ctx);
	ctx->onu_fd = ctx->onu_fd_nfc = ctx->optic_fd = ctx->optic_fd_nfc = -1;
	ctx->mib = mib;
	ctx->dev_issue = dev_issue_onu;
	ctx->dev_issue_optic = dev_issue_optic;
	ctx->dev_issue_fd = dev_issue_fd;
	omcid_run_defaults(ctx);

	fd = open(OMCID_DEV_ONU, O_RDWR | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->onu_fd = fd;
	fd = open(OMCID_DEV_OPTIC, O_RDWR | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->optic_fd = fd;
	fd = open(OMCID_DEV_ONU, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->onu_fd_nfc = fd;
	fd = open(OMCID_DEV_OPTIC, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) fd = -errno;
	if (fd >= 0) ctx->optic_fd_nfc = fd;
	if (ctx->onu_fd < 0 || ctx->onu_fd_nfc < 0 || ctx->optic_fd < 0 || ctx->optic_fd_nfc < 0) {
		omci_ctx_close(ctx);
		return -ENODEV;   /* "Can't open %s %d %d" */
	}
	return 0;
}

void omci_ctx_close(struct omci_ctx *ctx)
{
	if (ctx->onu_fd >= 0)       close(ctx->onu_fd);
	if (ctx->onu_fd_nfc >= 0)   close(ctx->onu_fd_nfc);
	if (ctx->optic_fd >= 0)     close(ctx->optic_fd);
	if (ctx->optic_fd_nfc >= 0) close(ctx->optic_fd_nfc);
	ctx->onu_fd = ctx->onu_fd_nfc = ctx->optic_fd = ctx->optic_fd_nfc = -1;
}

int omci_rx_event(struct omci_ctx *ctx, u32 *id, u8 *out, u32 cap, u32 *out_len)
{
	static u8 elem[OMCID_RX_BUF];
	struct gpon_exchange x;
	u32 len;
	int rc;
	memset(elem, 0, OMCID_RX_XLEN);          /* a pure-READ request: dev_ctl's memset */
	x.error = 0;
	x.length = OMCID_RX_XLEN;
	x.p_data = elem;
	rc = dev_ioctl(ctx->onu_fd_nfc, OMCID_IOC_EVENT_FIFO, &x);
	if (rc < 0)
		return rc;
	if (x.error < 0 || x.length == 0)
		return 0;                           /* (b): the empty FIFO */
	*id = get_be32(elem);
	if (*id != OMCID_EV_OMCI) {
		len = get_be32(elem + 4);
		if (len > cap || 8u + len > OMCID_RX_BUF)
			return -ENOBUFS;
		memcpy(out, elem + 8, len);
		*out_len = len;
		return 1;
	}
	len = get_be32(elem + 8);
	if (len >= 1977u || len < 4u)
		return 0;   /* >= 1981 "Wrong OMCI message length"; 1977..1980 omci_msg_recv's bounds error — both dropped */
	if (len - 4u > cap || 12u + len - 4u > OMCID_RX_BUF)
		return -ENOBUFS;
	memcpy(out, elem + 12, len - 4u);
	*out_len = len - 4u;
	return 1;
}

int omci_rx_optic_event(struct omci_ctx *ctx, u32 *id, u8 out[8], u32 *out_len)
{
	u8 el[16];
	int rc;
	memset(el, 0, sizeof el);
	rc = dev_ctl(0, ctx->optic_fd_nfc, OMCID_IOC_OPTIC_EVENT_FIFO, el, sizeof el);
	if (rc < 0)
		return rc;
	*id = get_be32(el);
	*out_len = get_be32(el + 4) < 8u ? get_be32(el + 4) : 8u;
	memcpy(out, el + 8, 8);
	return *id ? 1 : 0;
}

int omci_tx(struct omci_ctx *ctx, const u8 *msg, u32 len)
{
	static u8 ex[4 + OMCI_FRAME_MAX];
	u32 n = omci_tx_wire_len(msg, len);
	if (!n)
		return -EINVAL;
	int rc;
	set_be32(ex, n);
	memcpy(ex + 4, msg, n);
	rc = dev_ctl(0, ctx->onu_fd, OMCID_IOC_OMCI_SEND, ex, 4 + n);
	if (rc >= 0)
		omcid_det_tx(ex + 4, n);
	return rc;
}

#endif /* __mips__ */
