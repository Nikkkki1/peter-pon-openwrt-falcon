/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include <string.h>
#include "top.h"
#include "otop_common.h"
#include <stdio.h>

#define AL_BUF 1024u

static const struct otop_ioc ALARM_IOCS[] = {
	{ 0x405cc90fu, 712, 92 },   /* ext-status block (PLL/LOS/LOL/temperature alarms) */
	{ 0x4038cf0eu, 938, 56 },   /* TX/RX alarm block (overload, rogue) */
};

/* one alarm flag line: "%-50s %c " with 'X' if v != 0 else '-' (the vendor's ascii 88 / 45) */
static void alarm_flag(int outfd, const char *label, u32 v)
{
	char line[256];
	snprintf(line, sizeof line, "%-50s %c ", label, v ? 'X' : '-');
	otop_emit(outfd, line);
}

int otop_fmt_alarms(const struct top_ctx *c, int outfd)
{
	static unsigned char b[AL_BUF];
	memset(b, 0, sizeof b);
	otop_fetch(c, b, ALARM_IOCS, sizeof ALARM_IOCS / sizeof ALARM_IOCS[0]);

	char line[256];
	snprintf(line, sizeof line, "%s ", "alarm overview");  otop_emit(outfd, line);
	snprintf(line, sizeof line, " ");                      otop_emit(outfd, line);

	alarm_flag(outfd, "PLL lock:", get_be32(b + 784));
	alarm_flag(outfd, "loss of signal:", get_be32(b + 788));
	alarm_flag(outfd, "loss of lock:", get_be32(b + 792));

	snprintf(line, sizeof line, " ");  otop_emit(outfd, line);
	alarm_flag(outfd, "temperature yellow alarm:", get_be32(b + 796));
	alarm_flag(outfd, "temperature red alarm:", get_be32(b + 800));

	snprintf(line, sizeof line, " ");  otop_emit(outfd, line);
	alarm_flag(outfd, "signal overload (RX):", get_be32(b + 946));
	alarm_flag(outfd, "Overcurrent, Bias+Modulation (TX):", get_be32(b + 958));
	alarm_flag(outfd, "Bias overload (TX):", get_be32(b + 950));
	alarm_flag(outfd, "Modulation overload (TX):", get_be32(b + 954));
	alarm_flag(outfd, "Rogue ONT P0 alarm (TX):", get_be32(b + 962));
	alarm_flag(outfd, "Rogue ONT P1 alarm (TX):", get_be32(b + 966));
	alarm_flag(outfd, "Rogue ONU P0 alarm (TX):", get_be32(b + 970));
	alarm_flag(outfd, "Rogue ONU P1 alarm (TX):", get_be32(b + 974));
	return 0;
}
