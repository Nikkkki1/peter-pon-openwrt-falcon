/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include <sys/ioctl.h>
#include "top.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

/* each: request id, destination offset, size. _IOWR ids (dir bit) also write input bytes (packed below). */
#define ST_BUF 1024u

struct iocdesc { u32 req; u32 off; u32 size; };
static const struct iocdesc STATUS_IOCS[] = {
	{ 0x40a0c804u, 552, 160 },  /* 0  version block                               */
	{ 0x405cc90fu, 712,  92 },  /* 1  ext-status block (chip/state/PLL/signal/...) */
	{ 0x4004cb0au, 804,   4 },  /* 2  DDMI voltage raw                             */
	{ 0x4004d004u, 808,   4 },  /* 3  manual-mode flag                             */
	{ 0x400ccd05u, 812,  12 },  /* 4  BERT block                                   */
	{ 0x4004cd07u, 824,   4 },  /* 5  BERT status                                  */
	{ 0x4004cf09u, 344,   4 },  /* 6  OMU manage mode                              */
	{ 0x4004cf0bu, 828,   4 },  /* 7  BOSA loop mode                               */
	{ 0x4002cb03u, 832,   2 },  /* 8  laser (die ext) temperature                  */
	{ 0x4002cb02u, 834,   2 },  /* 9  die (int) temperature                        */
	{ 0x4004d005u, 836,   4 },  /* 10 laser age                                    */
	{ 0xc008d009u, 897,   8 },  /* 11 _IOWR precalc bias/mod (packed input)        */
	{ 0x4010cf11u, 855,  16 },  /* 12 bias/mod change block                        */
	{ 0x4002cf10u, 871,   2 },  /* 13 integration coefficient                      */
	{ 0xc00cd028u, 873,  12 },  /* 14 _IOWR gain/MPD index 0                       */
	{ 0xc00cd028u, 885,  12 },  /* 15 _IOWR gain/MPD index 1                       */
	{ 0x4002d030u, 905,   2 },  /* 16                                              */
	{ 0xc007d00bu, 907,   7 },  /* 17 _IOWR precalc dcdc apd (packed input)        */
	{ 0x400bd104u, 840,  11 },  /* 18 dcdc apd cfg                                 */
	{ 0x4004d202u, 851,   4 },  /* 19 ldo status                                   */
	{ 0x4018cf0du, 914,  24 },  /* 20 tx power block                               */
};

/* a signed 16-bit big-endian field of the result buffer (lib/base's get_be16 / get_be32 read the unsigned ones) */
static int s16v(const unsigned char *b, u32 o) { u32 v = get_be16(b + o); return (v & 0x8000) ? (int)(v - 0x10000) : (int)v; }

static void fxp(int v, int shift, int scale, int *ip, int *fp, int *sp)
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

/* write one body line (no trailing '\n' — appended by the caller), built with musl snprintf. */
static void emit(int outfd, const char *s)
{
	char nl = '\n';
	io_write_all(outfd, s, strlen(s));
	io_write_all(outfd, &nl, 1);
}

static const char *MANAGE[4] = { " --- ", "OMU", "BOSA", "BOSA2" };
static const char *LOOPMODE[4] = { "no-loop       ", "open-loop     ", "dual-loop     ", "P1 single-loop" };
static const char *PWRLEVEL[3] = { "normal", "low", "very low" };

int otop_fmt_status(const struct top_ctx *c, int outfd)
{
	static unsigned char b[ST_BUF];
	memset(b, 0, sizeof b);

	/* ---- fetch: issue the 21 ioctls in stream order, with the two _IOWR input packings (DATA) ---- */
	for (unsigned i = 0; i < sizeof STATUS_IOCS / sizeof STATUS_IOCS[0]; i++) {
		const struct iocdesc *d = &STATUS_IOCS[i];
		u32 off = d->off;
		if (d->req == 0xc008d009u) {
			u32 v = (get_be32(b + 896) & 0xff0000ffu) | (get_be16(b + 832) << 8);
			set_be32(b + 896, v);
			b[899] = b[344];
			set_be32(b + 900, ((get_be32(b + 344) & 0x00ffffffu) << 8) | b[903]);
		} else if (d->req == 0xc007d00bu) {
			b[907] = b[832];
			b[908] = b[833];
		} else if (d->req == 0xc00cd028u) {        /* #14/#15 gain/MPD: a leading index byte */
			b[off] = (off == 885) ? 1 : 0;
		}
		struct gpon_exchange x = { 0, d->size, (char *)(b + off) };
		ioctl(c->fd, d->req, &x);
		/* the buffer at [off .. off+size) now holds the reply (sim/driver wrote it) */
	}

	char line[256];

	/* header (index -1) and the blank line (index 0) */
	snprintf(line, sizeof line, "%s ", "status overview");  emit(outfd, line);
	snprintf(line, sizeof line, " ");                        emit(outfd, line);

	/* chip version (fuse format): %X u16@712, (%d) u8@714 */
	snprintf(line, sizeof line, "%-50s %X  (%d)", "chip version (fuse format)",
		 (unsigned)get_be16(b + 712), (int)b[714]);
	emit(outfd, line);

	/* driver version (otop version): %s = struct+0 (a NUL-terminated string; "" when
	 * no fetch ioctl writes offset 0), (%s)="7.5.1.0". Bounded copy to match the vendor's char* read safely. */
	{
		char drv[80];
		size_t k = 0;
		while (k < sizeof drv - 1 && b[k])
			drv[k] = (char)b[k], k++;
		drv[k] = 0;
		snprintf(line, sizeof line, "%-50s %s  (%s)", "driver version (otop version)", drv, "7.5.1.0");
		emit(outfd, line);
	}

	/* state history: label then 10 x "%d " (bytes @715..724) */
	{
		int n = snprintf(line, sizeof line, "%-50s ", "state history");
		for (int i = 0; i < 10; i++)
			n += snprintf(line + n, sizeof line - n, "%d ", (int)b[715 + i]);
		emit(outfd, line);
	}
	/* config reads: label then 8 x "%c " ('+' if byte@730+i else '-') */
	{
		int n = snprintf(line, sizeof line, "%-50s ", "config reads");
		for (int i = 0; i < 8; i++)
			n += snprintf(line + n, sizeof line - n, "%c ", b[730 + i] ? '+' : '-');
		emit(outfd, line);
	}
	/* table reads: label then 5 x "%c " (byte@725+i) */
	{
		int n = snprintf(line, sizeof line, "%-50s ", "table reads");
		for (int i = 0; i < 5; i++)
			n += snprintf(line + n, sizeof line - n, "%c ", b[725 + i] ? '+' : '-');
		emit(outfd, line);
	}
	/* PLL lock status: u32@784 -> "locked    " / "not locked" */
	snprintf(line, sizeof line, "%-50s %s", "PLL lock status",
		 get_be32(b + 784) ? "locked    " : "not locked");
	emit(outfd, line);

	/* Signal detect: u32@788==0 -> "true", !=0 -> "false " (DATA, the vendor's inverted sense) */
	snprintf(line, sizeof line, "%-50s %s", "Signal detect", get_be32(b + 788) ? "false " : "true");
	emit(outfd, line);

	/* manage mode: MANAGE[byte@738], PWRLEVEL[u32@344], (%d)=u32@344 */
	{
		u32 pl = get_be32(b + 344);
		snprintf(line, sizeof line, "%-50s %s, %s (%d)", "manage mode (OMU/BOSA/BOSA2), powerlevel",
			 MANAGE[b[738] & 3], PWRLEVEL[pl < 3 ? pl : 0], (int)pl);
		emit(outfd, line);
	}
	{
		u32 bert = get_be32(b + 824);
		char nn[3]; nn[0] = (char)('0' + (bert / 10) % 10); nn[1] = (char)('0' + bert % 10); nn[2] = 0;
		const char *s1 = get_be32(b + 808) ? "on" : "off";
		const char *s2 = get_be32(b + 812) ? nn : "off";
		snprintf(line, sizeof line, "%-50s %s, %s, %s ", "manual mode, BERT mode, BOSA loop mode",
			 s1, s2, LOOPMODE[get_be32(b + 828) & 3]);
		emit(outfd, line);
	}
	/* laser age (active time): u32@836 seconds -> h:mm:ss */
	{
		u32 t = get_be32(b + 836);
		snprintf(line, sizeof line, "%-50s %d:%02d:%02d", "laser age (active time)",
			 (int)(t / 3600), (int)((t / 60) % 60), (int)(t % 60));
		emit(outfd, line);
	}
	/* laser temperature (ext corr): u16@832 -> "not valid" if 0 else "%dK     " */
	{
		u32 tv = get_be16(b + 832);
		if (tv)
			snprintf(line, sizeof line, "%-50s %dK     ", "laser temperature (ext corr):", (int)tv);
		else
			snprintf(line, sizeof line, "%-50s not valid", "laser temperature (ext corr):");
		emit(outfd, line);
	}
	/* die temperature (int corr): u16@834 */
	{
		u32 tv = get_be16(b + 834);
		if (tv)
			snprintf(line, sizeof line, "%-50s %dK     ", "die temperature (int corr)", (int)tv);
		else
			snprintf(line, sizeof line, "%-50s not valid", "die temperature (int corr)");
		emit(outfd, line);
	}
	/* rx offset correction: s16@740 */
	snprintf(line, sizeof line, "%-50s %d", "rx offset correction", s16v(b, 740));
	emit(outfd, line);

	/* maximum bias / modulation current (chip): fxp(u16@744,8,100) / fxp(u16@742,8,100) mA */
	{
		int i1, f1, i2, f2;
		fxp((int)get_be16(b + 744), 8, 100, &i1, &f1, 0);
		fxp((int)get_be16(b + 742), 8, 100, &i2, &f2, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dmA / %d.%02dmA   ",
			 "maximum bias / modulation current (chip)", i1, f1, i2, f2);
		emit(outfd, line);
	}
	/* precalc. bias / modulation current: (u32@896>>8)&0xffff, (b[899]<<8|b[900]); (%d)=(be32@900<<8|b[904]) */
	{
		int i1, f1, i2, f2;
		fxp((int)((get_be32(b + 896) >> 8) & 0xffff), 8, 100, &i1, &f1, 0);
		fxp((int)(((u32)b[899] << 8) | b[900]), 8, 100, &i2, &f2, 0);
		int d3 = (int)((get_be32(b + 900) << 8) | b[904]);
		snprintf(line, sizeof line, "%-50s %d.%02dmA / %d.%02dmA (%d)   ",
			 "precalc. bias / modulation current", i1, f1, i2, f2, d3);
		emit(outfd, line);
	}
	/* actual bias / modulation current: u16@756 / u16@758 (0 -> 0) */
	{
		int i1 = 0, f1 = 0, i2 = 0, f2 = 0;
		u32 v1 = get_be16(b + 756), v2 = get_be16(b + 758);
		if (v1) fxp((int)v1, 8, 100, &i1, &f1, 0);
		if (v2) fxp((int)v2, 8, 100, &i2, &f2, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dmA / %d.%02dmA   ",
			 "actual bias / modulation current", i1, f1, i2, f2);
		emit(outfd, line);
	}
	/* bias / modulation change: u32@828 < 2 -> "n/a"; else "%s / %s (%d / %d)" stable/unstable + error counts */
	{
		if (get_be32(b + 828) < 2) {
			snprintf(line, sizeof line, "%-50s %s     ", "bias / modulation change", "n/a");
		} else {
			u32 c0 = ((u32)b[855] << 24) | (get_be32(b + 856) >> 8);
			u32 c1 = ((u32)b[859] << 24) | (get_be32(b + 860) >> 8);
			u32 e0 = ((u32)b[863] << 24) | (get_be32(b + 864) >> 8);
			u32 e1 = ((u32)b[867] << 24) | (get_be32(b + 868) >> 8);
			snprintf(line, sizeof line, "%-50s %s / %s (%d / %d) ",
				 "bias / modulation change (errors)", c0 ? "stable" : "unstable",
				 c1 ? "stable" : "unstable", (int)e0, (int)e1);
		}
		emit(outfd, line);
	}
	/* integration coefficient bias / modulation: u32@828 switch 0/1->"- / -", 2->"- / %d", 3->"%d / %d" */
	{
		u32 m = get_be32(b + 828);
		if (m <= 1)
			snprintf(line, sizeof line, "%-50s - / -   ", "integration coefficient bias / modulation");
		else if (m == 2)
			snprintf(line, sizeof line, "%-50s - / %d   ", "integration coefficient bias / modulation",
				 (int)b[872]);
		else
			snprintf(line, sizeof line, "%-50s %d / %d   ", "integration coefficient bias / modulation",
				 (int)b[871], (int)b[872]);
		emit(outfd, line);
	}
	/* gain correction factor P0 / P1: fxp((u32@872>>8),11,100) / fxp((u32@884>>8),11,100) */
	{
		int i1, f1, i2, f2;
		fxp((int)((get_be32(b + 872) >> 8) & 0xffff), 11, 100, &i1, &f1, 0);
		fxp((int)((get_be32(b + 884) >> 8) & 0xffff), 11, 100, &i2, &f2, 0);
		snprintf(line, sizeof line, "%-50s %d.%02d / %d.%02d   ",
			 "gain correction factor P0 / P1", i1, f1, i2, f2);
		emit(outfd, line);
	}
	/* MPD target P0 / P1: %+4d = b[875] ... %+5d = (b[887]<<24|be32@888>>8), as the vendor's CLI prints them */
	{
		int p0 = (int)(((u32)b[875] << 24) | (get_be32(b + 876) >> 8));
		int p1 = (int)(((u32)b[887] << 24) | (get_be32(b + 888) >> 8));
		snprintf(line, sizeof line, "%-50s %+4d / %+5d   ", "MPD target P0 / P1", p0, p1);
		emit(outfd, line);
	}
	/* MPD actual P0 / P1 (variation to target): both actuals 0 -> "n/a"; else "%+4d / %+5d (%d%%/%d%%)" */
	{
		int a0 = (int)(((u32)b[879] << 24) | (get_be32(b + 880) >> 8));
		int a1 = (int)(((u32)b[891] << 24) | (get_be32(b + 892) >> 8));
		if (a0 == 0 && a1 == 0) {
			snprintf(line, sizeof line, "%-50s n/a       ", "MPD actual P0 / P1 (variation to target)");
		} else {
			int v0 = (int)(short)(((u32)b[883] << 8) | b[884]);
			int v1 = (int)(short)(((u32)b[895] << 8) | b[896]);
			snprintf(line, sizeof line, "%-50s %+4d / %+5d (%d%%/%d%%)   ",
				 "MPD actual P0 / P1 (variation to target)", a0, a1, v0, v1);
		}
		emit(outfd, line);
	}
	/* current offset: fxp((u32@904>>8)*1000,14,100) uA */
	{
		int i1, f1;
		fxp((int)(((get_be32(b + 904) >> 8) & 0xffff) * 1000u), 14, 100, &i1, &f1, 0);
		snprintf(line, sizeof line, "%-50s %d.%02duA     ", "current offset", i1, f1);
		emit(outfd, line);
	}
	/* RSSI 1490 voltage, current: fxp(u16@760*1000,14,100) mV, fxp(u16@762*1000,14,100) uA */
	{
		int i1, f1, i2, f2;
		fxp((int)(get_be16(b + 760) * 1000u), 14, 100, &i1, &f1, 0);
		fxp((int)(get_be16(b + 762) * 1000u), 14, 100, &i2, &f2, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dmV   %d.%02duA   ",
			 "RSSI 1490 voltage, current", i1, f1, i2, f2);
		emit(outfd, line);
	}
	/* RSSI 1550 voltage: fxp(u16@766*1000,14,100) mV */
	{
		int i1, f1;
		fxp((int)(get_be16(b + 766) * 1000u), 14, 100, &i1, &f1, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dmV   ", "RSSI 1550 voltage", i1, f1);
		emit(outfd, line);
	}
	/* RF 1550 voltage: fxp(u16@764*1000,14,100) mV */
	{
		int i1, f1;
		fxp((int)(get_be16(b + 764) * 1000u), 14, 100, &i1, &f1, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dmV   ", "RF 1550 voltage", i1, f1);
		emit(outfd, line);
	}
	/* DDMI voltage: fxp(u32@804*1000,14,100) mV */
	{
		int i1, f1;
		fxp((int)(get_be32(b + 804) * 1000u), 14, 100, &i1, &f1, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dmV   ", "DDMI voltage", i1, f1);
		emit(outfd, line);
	}
	{
		int i1, f1;
		fxp((int)(get_be32(b + 772) * 1000u), 17, 100, &i1, &f1, 0);
		float pf = (float)get_be32(b + 772) * 0x1p-17f;          /* 0x37000000 */
		double dbm = 10.0 * log10((double)pf);
		snprintf(line, sizeof line, "%-50s %d.%02duW %4.2fdBm ", "RSSI 1490 power", i1, f1, dbm);
		emit(outfd, line);
	}
	{
		u32 vbias = get_be16(b + 918), vse = get_be16(b + 920);
		if (vbias == 0 && vse == 0) {
			snprintf(line, sizeof line, "%-50s %2smW %2sdBm  ", "tx power (se*(bias+mod/2-ith))", "--", "--");
		} else {
			float se = (float)get_be16(b + 928) * 0.015625f;     /* 0x3c800000 = 2^-6 */
			float bias = (float)get_be16(b + 918) * 0x1p-8f;     /* 0x3b800000 = 2^-8 */
			float mod2 = (float)get_be16(b + 920) * 0x1p-8f * 0.5f;
			float ith = (float)get_be16(b + 926) * 0x1p-8f;
			float pwr = se * (bias + mod2 - ith);
			float mwf = (float)((double)pwr * 0.001);
			double dmw = (double)mwf;
			double dbm = (mwf != 0.0f) ? 10.0 * log10(dmw) : 0.0;
			snprintf(line, sizeof line, "%-50s %2.2fmW %4.2fdBm  ", "tx power (se*(bias+mod/2-ith))", dmw, dbm);
		}
		emit(outfd, line);
	}
	/* precalc. dcdc apd voltage, saturation: (b[910]<<16|b[912]<<16)... +1==0 -> "not available";
	 * else "%d.%02dV %d (%d)" : fxp((b[907]<<8|b[908]),9,100) V, b[909], packed */
	{
		u32 sat = ((u32)get_be16(b + 910) << 16) | ((u32)get_be16(b + 912) << 16);
		if (sat + 1 == 0) {
			snprintf(line, sizeof line, "%-50s not available   ", "precalc. dcdc apd voltage, saturation");
		} else {
			int i1, f1;
			fxp((int)(((u32)b[907] << 8) | b[908]), 9, 100, &i1, &f1, 0);
			snprintf(line, sizeof line, "%-50s %d.%02dV %d (%d)   ",
				 "precalc. dcdc apd voltage, saturation", i1, f1, (int)b[909], (int)sat);
		}
		emit(outfd, line);
	}
	/* DCDC APD target voltage (active/inactive): fxp(u16@844,9,100) V, (u32@840 -> active/inactive) */
	{
		int i1, f1;
		fxp((int)get_be16(b + 844), 9, 100, &i1, &f1, 0);
		snprintf(line, sizeof line, "%-50s %d.%02dV (%s)   ", "DCDC APD target voltage (active/inactive)",
			 i1, f1, get_be32(b + 840) ? "active" : "inactive");
		emit(outfd, line);
	}
	/* DCDC APD voltage (regulation error), saturation: fxp(s16@846,9,100) V (%c%d.%02dV err) + u8@850 */
	{
		int i1, f1, i2, f2, sg;
		fxp(s16v(b, 846), 9, 100, &i1, &f1, 0);
		fxp(s16v(b, 848), 9, 100, &i2, &f2, &sg);
		snprintf(line, sizeof line, "%-50s %d.%02dV (%c%d.%02dV) %d   ",
			 "DCDC APD voltage (regulation error), saturation", i1, f1, sg ? '-' : '+', i2, f2, (int)b[850]);
		emit(outfd, line);
	}
	/* linear LDO converter (active/inactive): (b[851]<<24|be32@852>>8) -> active/inactive */
	{
		u32 v = ((u32)b[851] << 24) | (get_be32(b + 852) >> 8);
		snprintf(line, sizeof line, "%-50s (%s)   ", "linear LDO converter (active/inactive)",
			 v ? "active" : "inactive");
		emit(outfd, line);
	}
	return 0;
}
