/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include <string.h>
#include "top.h"
#include "otop_common.h"
#include <stdio.h>

#define CF_BUF 512u

static const struct otop_ioc CONFIG_IOCS[] = {
	{ 0x4032c902u,   0, 50 },   /* temp monitor / thresholds / alarms / polarity / FIFO / rogue */
	{ 0x4036cb01u,  50, 54 },   /* MM calibration block */
	{ 0x4064cc01u, 104, 100 },  /* MPD power-save block */
	{ 0x400bce01u, 204, 11 },   /* OMU block */
	{ 0x4016cf01u, 215, 22 },   /* BOSA threshold block */
	{ 0x4022cf03u, 237, 34 },   /* BOSA integ/levels block */
	{ 0x4010d101u, 271, 16 },   /* DCDC APD block */
};

static const char *REG_INV(u32 v)  { return v ? "regular" : "inverse"; }
static const char *SE_DIFF(u32 v)  { return v ? "single-ended" : "differential"; }
static const char *YES_NO(u32 v)   { return v ? "yes" : "no"; }
static const char *ACT_INACT(u32 v){ return v ? "active  " : "inactive"; }

static const char *IREF_UA(u32 v)  { return v == 0 ? "20uA" : v == 1 ? "100uA" : v == 2 ? "400uA" : ""; }
static const char *VREF_V(u32 v)   { return v == 1 ? "0.5V" : v == 2 ? "1.0V" : v == 3 ? "1.5V" : "n/a"; }

int otop_fmt_config(const struct top_ctx *c, int outfd)
{
	static unsigned char b[CF_BUF];
	memset(b, 0, sizeof b);
	otop_fetch(c, b, CONFIG_IOCS, sizeof CONFIG_IOCS / sizeof CONFIG_IOCS[0]);

	char line[256];
	int i1, f1, i2, f2, i3, f3;

	snprintf(line, sizeof line, "%-50s %s", "OPTION", "VALUE");  otop_emit(outfd, line);

	snprintf(line, sizeof line, "%-50s %dms", "temperature monitor interval", (int)get_be32(b + 0));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dK", "temperature threshold for MPD (re)correction", (int)get_be32(b + 4));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %ds", "update cycle of laser age", (int)get_be32(b + 8));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dK  %dK", "yellow temperature alarm (set/clear)",
		 (int)get_be16(b + 30), (int)get_be16(b + 32));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dK  %dK", "red temperature alarm (set/clear)",
		 (int)get_be16(b + 34), (int)get_be16(b + 36));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dms", "transmit level check interval", (int)get_be32(b + 38));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %2d%% / %2d%%", "Rogue ONU alarm threshold P0 / P1",
		 (int)get_be32(b + 42), (int)get_be32(b + 46));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s  %s  %s", "polarity [rx, bias, modulation]",
		 REG_INV(get_be32(b + 18)), REG_INV(get_be32(b + 22)), REG_INV(get_be32(b + 26)));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %dbit  ", "FIFO: enable delay", (int)get_be16(b + 16));
	otop_emit(outfd, line);

	/* MM: tscal_ref, pn_r, pn_iref — two fxp (shift 11 scale 100) + an iref enum */
	otop_fxp((int)get_be16(b + 50), 11, 100, &i1, &f1, 0);
	otop_fxp((int)get_be16(b + 52), 11, 100, &i2, &f2, 0);
	snprintf(line, sizeof line, "%-50s %d.%02dK/mV  %d.%02dV/A  %s", "MM: tscal_ref, pn_r, pn_iref",
		 i1, f1, i2, f2, IREF_UA(get_be32(b + 58)));
	otop_emit(outfd, line);

	otop_fxp((int)get_be16(b + 100), 11, 100, &i1, &f1, 0);
	snprintf(line, sizeof line, "%-50s %d.%02d", "MM: vdd_scal", i1, f1);
	otop_emit(outfd, line);

	/* MM: RSSI 1490 mode, shunt resistor, dark corr */
	otop_fxp((int)get_be16(b + 62), 11, 100, &i1, &f1, 0);
	snprintf(line, sizeof line, "%-50s %s  %dV/A  %d.%02d", "MM: RSSI 1490 mode, shunt resistor, dark corr",
		 SE_DIFF(get_be32(b + 54)), (int)get_be16(b + 64), i1, f1);
	otop_emit(outfd, line);

	/* MM: RSSI 1490 dark ref (fxp be16@82*1000, shift 14), parabolic ref (fxp signed be16@80, shift 11) */
	otop_fxp((int)(get_be16(b + 82) * 1000u), 14, 100, &i1, &f1, 0);
	otop_fxp(otop_s16v(b, 80), 11, 100, &i2, &f2, 0);
	snprintf(line, sizeof line, "%-50s %d.%02duA  %d.%02d", "MM: RSSI 1490 dark ref, parabolic ref",
		 i1, f1, i2, f2);
	otop_emit(outfd, line);

	snprintf(line, sizeof line, "%-50s %s  %s", "MM: vref [RSSI 1550, RF 1550]",
		 VREF_V(get_be32(b + 66)), VREF_V(get_be32(b + 70)));
	otop_emit(outfd, line);

	/* MM: scal_ref [RSSI 1490, RSSI 1550, RF 1550] — three fxp (shift 11 scale 1000, %03d) */
	otop_fxp((int)get_be16(b + 74), 11, 1000, &i1, &f1, 0);
	otop_fxp((int)get_be16(b + 76), 11, 1000, &i2, &f2, 0);
	otop_fxp((int)get_be16(b + 78), 11, 1000, &i3, &f3, 0);
	snprintf(line, sizeof line, "%-50s %d.%03dV  %d.%03dmA  %d.%03dmA ", "MM: scal_ref [RSSI 1490, RSSI 1550, RF 1550]",
		 i1, f1, i2, f2, i3, f3);
	otop_emit(outfd, line);

	snprintf(line, sizeof line, "%-50s %s", "MPD: power save mode", ACT_INACT(get_be32(b + 164) == 1 ? 1 : 0));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s  %d", "OMU: signal detect available, ~ port",
		 YES_NO(get_be32(b + 204)), (int)b[208]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d%%  %d%%", "OMU: threshold LOL set, clear", (int)b[209], (int)b[210]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %s", "OMU: laser enable signal", SE_DIFF(get_be32(b + 211)));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d%%  %d%%", "BOSA: threshold LOL set, ~clear", (int)b[219], (int)b[220]);
	otop_emit(outfd, line);

	/* BOSA: threshold LOS set, ~clear — two fxp (shift 17 scale 10000, %04d) */
	otop_fxp((int)((get_be32(b + 220) >> 8) & 0xffffu), 17, 10000, &i1, &f1, 0);
	otop_fxp((int)(((u32)b[223] << 8) | b[224]), 17, 10000, &i2, &f2, 0);
	snprintf(line, sizeof line, "%-50s %d.%04dmW  %d.%04dmW", "BOSA: threshold LOS set, ~clear", i1, f1, i2, f2);
	otop_emit(outfd, line);

	/* BOSA: threshold overload — fxp((be32@224<<8)|b[228] = be32@225, shift 17 scale 10000) */
	otop_fxp((int)((get_be32(b + 224) << 8) | b[228]), 17, 10000, &i1, &f1, 0);
	snprintf(line, sizeof line, "%-50s %d.%04dmW", "BOSA: threshold overload", i1, f1);
	otop_emit(outfd, line);

	/* BOSA: dead zone elimination, pi control — %s + 0x%08X (be32@249) */
	snprintf(line, sizeof line, "%-50s %s  0x%08X", "BOSA: dead zone elimination, pi control",
		 YES_NO(get_be32(b + 215)), (unsigned)((get_be32(b + 248) << 8) | b[252]));
	otop_emit(outfd, line);

	snprintf(line, sizeof line, "%-50s %1d  %1d", "BOSA: init integr.coeff. bias, modulation", (int)b[241], (int)b[242]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d%%  %d%%", "BOSA: update threshold bias, modulation", (int)b[243], (int)b[244]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d%%  %d%%", "BOSA: learn threshold bias, modulation", (int)b[245], (int)b[246]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d%%  %d%%", "BOSA: stable threshold (vs. average) bias, mod", (int)b[247], (int)b[248]);
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %d%%  %d%%", "BOSA: reset threshold (vs. init) bias, mod", (int)b[253], (int)b[254]);
	otop_emit(outfd, line);

	/* BOSA: P0 / P1 [normal, low, very low] — three SIGNED be16 each (uW) */
	snprintf(line, sizeof line, "%-50s %4duW  %4duW  %4duW", "BOSA: P0 [normal, low, very low]",
		 otop_s16v(b, 255), otop_s16v(b, 257), otop_s16v(b, 259));
	otop_emit(outfd, line);
	snprintf(line, sizeof line, "%-50s %4duW  %4duW  %4duW", "BOSA: P1 [normal, low, very low]",
		 otop_s16v(b, 261), otop_s16v(b, 263), otop_s16v(b, 265));
	otop_emit(outfd, line);

	/* DCDC APD: r_diff low, high — be32@275, be32@279 */
	snprintf(line, sizeof line, "%-50s %dV/A  %dV/A", "DCDC APD: r_diff low, high",
		 (int)((get_be32(b + 276) >> 8) | ((u32)b[275] << 24)), (int)((get_be32(b + 280) >> 8) | ((u32)b[279] << 24)));
	otop_emit(outfd, line);
	return 0;
}
