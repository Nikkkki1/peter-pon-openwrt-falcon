/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include <string.h>
#include <signal.h>
#include "top.h"
#include "otop_common.h"
#include <stdio.h>

#define FU_BUF 512u

static const struct otop_ioc FUSING_IOCS[] = {
	{ 0x4011d02eu, 287, 17 },   /* fuse register block */
};

int otop_fmt_fusing(const struct top_ctx *c, int outfd)
{
	static unsigned char b[FU_BUF];
	memset(b, 0, sizeof b);
	otop_fetch(c, b, FUSING_IOCS, sizeof FUSING_IOCS / sizeof FUSING_IOCS[0]);

	char line[256];

	snprintf(line, sizeof line, "%s ", "fusing register overview");  otop_emit(outfd, line);
	snprintf(line, sizeof line, " ");                                otop_emit(outfd, line);

	snprintf(line, sizeof line, "%-50s %d", "fusing format:", (int)b[287]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d  %d   ", "VCALMM20, VCALMM100, VCALMM400:",
		 (int)b[288], (int)b[289], (int)b[290]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "RCALMM, TEMPMM:", (int)b[291], (int)b[292]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d  %d   ", "TBGP, VBGP, IREFBGP:",
		 (int)b[293], (int)b[294], (int)b[295]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "GAINDRIVEDAC, GAINBIASDAC:", (int)b[296], (int)b[297]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "OFFSETDDRDCDC, GAINDDRDCDC:", (int)b[298], (int)b[299]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "OFFSET1V0DCDC, GAIN1V0DCDC:",
		 (int)(signed char)b[300], (int)b[301]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d  %d   ", "OFFSETAPDDCDC, GAINAPDDCDC:",
		 (int)(signed char)b[302], (int)b[303]);
	otop_emit(outfd, line);
	return 0;
}
