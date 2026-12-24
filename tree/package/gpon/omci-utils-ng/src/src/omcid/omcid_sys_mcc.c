/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_mcc.h"
#include "omcid_untag.h"   /* the router's DHCP / PPPoE discovery frames (observed, sent on unchanged) */
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <sys/ioctl.h>

#if defined(__mips__)

#include <net/if.h>
#include <netpacket/packet.h>     /* struct sockaddr_ll */

#define MCC_ETH_P_ALL   0x0003          /* htons(ETH_P_ALL) on the big-endian target */

static int mcc_fd = -1;

static int mcc_send(void *user, const u8 *frame, u32 len)
{
	long n;
	(void)user;
	n = send(mcc_fd, frame, len, 0);
	if (n < 0) n = -errno;
	return n < 0 ? (int)n : 0;
}

static u64 mcc_now(void *user)
{
	(void)user;
	return mono_ms();
}

/* open the exception socket and start the MCC; returns the fd to poll (POLLIN -> omci_mcc_sys_rx) or < 0 */
int omci_mcc_sys_open(struct omci_ctx *ctx)
{
	struct ifreq ifr;
	struct sockaddr_ll sll;
	struct omci_mcc_io io = { NULL, mcc_send, mcc_now };
	int fd, rc, ifindex;
	fd = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, MCC_ETH_P_ALL);
	if (fd < 0)
		return -errno;
	memset(&ifr, 0, sizeof ifr);
	memcpy(ifr.ifr_name, "exc", 4);
	rc = ioctl(fd, SIOCGIFINDEX, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	ifindex = ifr.ifr_ifindex;
	rc = ioctl(fd, SIOCGIFFLAGS, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	ifr.ifr_flags = (short)(ifr.ifr_flags | IFF_UP);
	rc = ioctl(fd, SIOCSIFFLAGS, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	for (int i = 0;; i++) {
		/* The link is up as soon as the interface is, but the kernel's link worker reports a first link (IFF_RUNNING) at most once
		 * a second for all interfaces together, so it could take that long to show here. Reading `carrier` makes the
		 * kernel do that worker's step for this interface at once. */
		char v[8];
		(void)io_read_file("/sys/class/net/exc/carrier", v, sizeof v);
		rc = ioctl(fd, SIOCGIFFLAGS, &ifr);
		if (rc < 0) rc = -errno;
		if (rc < 0)
			goto fail;
		if ((ifr.ifr_flags & (IFF_UP | IFF_RUNNING)) == (IFF_UP | IFF_RUNNING))
			break;
		if (i >= 50) {
			rc = -ETIMEDOUT;
			goto fail;
		}
		(void)mono_sleep_ms(100);
	}
	ifr.ifr_flags = (short)(ifr.ifr_flags | IFF_PROMISC);
	rc = ioctl(fd, SIOCSIFFLAGS, &ifr);
	if (rc < 0) rc = -errno;
	if (rc < 0)
		goto fail;
	memset(&sll, 0xff, sizeof sll);
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = MCC_ETH_P_ALL;
	sll.sll_ifindex = ifindex;
	sll.sll_hatype = 1;
	sll.sll_halen = 6;
	rc = bind(fd, (const struct sockaddr *)&sll, sizeof sll);   /* musl's bind (a raw o32 syscall until then) */
	if (rc < 0) {
		rc = -errno;
		goto fail;
	}
	mcc_fd = fd;
	rc = omci_mcc_init(ctx, &io);
	if (rc < 0)
		goto fail;
	return fd;
fail:
	(void)close(fd);
	mcc_fd = -1;
	return rc < 0 ? rc : -EIO;
}

/* one frame from the socket into the MCC (call on POLLIN); 1 sent back, 0 dropped / nothing, < 0 an error */
int omci_mcc_sys_rx(struct omci_ctx *ctx)
{
	static u8 buf[OMCID_MCC_PKT_MAX];
	struct sockaddr_ll from;
	socklen_t fl = sizeof from;
	long n;
	memset(&from, 0, sizeof from);
	n = recvfrom(mcc_fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
	if (n < 0) n = -errno;
	if (n <= 0)
		return n < 0 ? (int)n : 0;
	if (from.sll_pkttype == PACKET_OUTGOING) {   /* (zeroed above: an address the kernel did not fill reads PACKET_HOST) */
		omci_mcc_own_frame();
		return 0;
	}
	if (omcid_ut_index(buf, (u32)n)) {
		struct omcid_ut_frame f;
		if (omcid_ut_parse(buf, (u32)n, &f) == 0)
			omcid_ut_observe(&f, (u32)mono_ms());
		return 0;
	}
	return omci_mcc_rx(ctx, buf, (u32)n);
}
#endif
