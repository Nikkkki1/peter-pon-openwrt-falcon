/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_FLT_H
#define SFP_FLT_H

#include "base/base.h"
#include <stdlib.h>

static inline double sfp_strtod(const char *s, char **end)
{
	double d = strtod(s, end);
	if (d != d) {
		while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
		if (*s == '-' && !__builtin_signbit(d)) d = -d;
	}
	return d;
}

static inline u32 sfp_f2u(float x)
{
	if (x >= 0x1p32f) return 0xffffffffu;
	if (x >= 0.0f) return (u32)x;                       /* [0, 2^32): defined, truncation (-0.0 -> 0) */
	if (x != x && !__builtin_signbit(x)) return 0xffffffffu;
	return 0;                                           /* negative, -inf, a negative NaN */
}

static inline u32 sfp_d2u(double x)
{
	if (x >= 0x1p32) return 0xffffffffu;
	if (x >= 0.0) return (u32)x;
	if (x != x && !__builtin_signbit(x)) return 0xffffffffu;
	return 0;
}

static inline u16 sfp_temp_word(double d)
{
	if (d >= 0.0 || d != d) return (u16)sfp_d2u(d);
	if (d <= -32768.0) return 0x8000u;
	s32 t = (s32)d;                                           /* toward zero: defined, -32768 < d < 0 */
	if ((double)t != d) t--;                                  /* the floor */
	return (u16)t;
}


/* temperature: ((raw - 273.15) * slope + offset) * 256 in DOUBLE, slope / offset the env's floats */
static inline u16 sfp_ddm_temp(u16 raw, float slope, float offset)
{
	double d = (double)(s32)raw;                              /* __floatsidf */
	d = d - 0x1.1126666666666p+8;                             /* 273.15 (0x4071126666666666) */
	d = d * (double)slope;                                    /* __extendsfdf2, __muldf3 */
	d = d != d ? d : d + (double)offset;
	d = d * 256.0;
	return sfp_temp_word(d);                                  /* stock: __fixunsdfsi (below 0 C -> 0); ours: SFP-SIGNED-TEMP */
}
/* Vcc: raw * 2^-14 * 10000 in SINGLE */
static inline u16 sfp_ddm_vcc(u16 raw)
{
	float f = (float)(u32)raw;                                /* __floatunsisf */
	f = f * 0x1p-14f;
	f = f * 10000.0f;
	return (u16)sfp_f2u(f);
}
/* TX bias: bias * 2^-8 * 500 in SINGLE */
static inline u16 sfp_ddm_bias(u32 bias)
{
	return (u16)sfp_f2u((float)bias * 0x1p-8f * 500.0f);
}
/* TX power (when the laser runs): (bias*2^-8 + mod*2^-8*0.5 - thr*2^-8) * slope*2^-6 * 10 in SINGLE */
static inline u16 sfp_ddm_txp(u32 slope, u32 bias, u32 mod, u32 thr)
{
	float se = (float)slope * 0x1p-6f;
	float fb = (float)bias * 0x1p-8f;
	float fm = (float)mod * 0x1p-8f * 0.5f;
	float s = fb + fm;
	float t = (float)thr * 0x1p-8f;
	float u = s - t;
	float w = se * u;
	return (u16)sfp_f2u(w * 10.0f);
}
/* RX power: rssi * 2^-17 * 10000 in SINGLE (the caller maps 0 to 1) */
static inline u16 sfp_ddm_rx(u32 rssi)
{
	return (u16)sfp_f2u((float)rssi * 0x1p-17f * 10000.0f);
}

#endif
