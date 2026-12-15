/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_OTOP_COMMON_H
#define OMNG_OTOP_COMMON_H

#include "base/base.h"
#include "top.h"

/* one fetch ioctl: request id, destination offset in the result buffer, size (bytes). All the formatted groups ported
 * so far issue only _IOR reads (no _IOWR input packing); status (1) handles its two _IOWR packings inline instead. */
struct otop_ioc { u32 req; u32 off; u32 size; };

/* issue the group's fetch ioctls in stream order into b[] (each `size` bytes at `off`). Caller zeroes b[] first. */
void otop_fetch(const struct top_ctx *c, unsigned char *b, const struct otop_ioc *d, unsigned n);

int otop_s16v(const unsigned char *b, u32 o);

void otop_fxp(int v, int shift, int scale, int *ip, int *fp, int *sp);

/* write one body line (text + a trailing '\n'), built with musl snprintf by the caller */
void otop_emit(int outfd, const char *s);

#endif
