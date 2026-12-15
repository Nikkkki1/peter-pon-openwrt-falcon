/* SPDX-License-Identifier: GPL-2.0-only */
/* otop_common.c — shared helpers for the formatted otop groups. See otop_common.h. These are
 * the byte-exact helpers established by otop_status.c; this is their single external definition for the other groups. */
#include "base/base.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <sys/ioctl.h>
#include "top.h"
#include "otop_common.h"
#include <string.h>

void otop_fetch(const struct top_ctx *c, unsigned char *b, const struct otop_ioc *d, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		struct gpon_exchange x = { 0, d[i].size, (char *)(b + d[i].off) };
		ioctl(c->fd, d[i].req, &x);
		/* the buffer at [off .. off+size) now holds the reply (sim/driver wrote it) */
	}
}

int otop_s16v(const unsigned char *b, u32 o) { u32 v = get_be16(b + o); return (v & 0x8000) ? (int)(v - 0x10000) : (int)v; }

void otop_fxp(int v, int shift, int scale, int *ip, int *fp, int *sp)
{
	unsigned mag = (v < 0) ? (unsigned)(-v) : (unsigned)v;
	int ipart = (int)(mag >> shift);
	if (sp)
		*sp = (v < 0) ? 1 : 0;
	unsigned fracbits = (mag & (((unsigned)1 << shift) - 1)) & 0xffffu;
	unsigned round = (unsigned)1 << (shift - 1);
	int fpart = (int)(((fracbits * (unsigned)scale) + round) >> shift);
	if (!((unsigned)fpart < (unsigned)scale)) {   /* carry */
		ipart++;
		fpart -= scale;
	}
	*ip = ipart;
	*fp = fpart;
}

void otop_emit(int outfd, const char *s)
{
	char nl = '\n';
	io_write_all(outfd, s, strlen(s));
	io_write_all(outfd, &nl, 1);
}
