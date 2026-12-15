/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include "omng_board.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include "gd.h"
#include "optic_cal.h"
#include <math.h>      /* exp, log, sqrt, round — the vendor's table math */
#include <stdlib.h>    /* strtod / strtof */

enum { S_GOI, S_RANGE, S_FCSI, S_MM, S_MPD, S_OMU, S_RXCFG, S_TXCFG, S_DCDC, N_SET };
struct setdesc { const char *wstruct; u32 req; u16 size; };
static const struct setdesc SETS[N_SET] = {
	[S_GOI]   = { "goi_cfg",       0x8032c901u, 50  },
	[S_RANGE] = { "goi_range_cfg", 0x8028c903u, 40  },
	[S_FCSI]  = { "fcsi_cfg",      0x8004ca00u, 4   },
	[S_MM]    = { "mm_cfg",        0x8036cb00u, 54  },
	[S_MPD]   = { "mpd_cfg",       0x8064cc00u, 100 },
	[S_OMU]   = { "omu_cfg",       0x800bce00u, 11  },
	[S_RXCFG] = { "bosa_rx_cfg",   0x8016cf00u, 22  },
	[S_TXCFG] = { "bosa_tx_cfg",   0x8022cf02u, 34  },
	[S_DCDC]  = { "dcdc_apd_cfg",  0x8010d100u, 16  },
};
/* the send order: the vendor's (its SET payloads, in order). */
static const u8 SEND_ORDER[N_SET] = { S_GOI, S_RANGE, S_FCSI, S_MM, S_MPD, S_OMU, S_RXCFG, S_TXCFG, S_DCDC };

#define FIO_GOI_TABLE_SET 0x800ac905u   /* 10-B OOB {u32 type; u16 count; u32 ptr} */
#define FIO_GOI_TABLE_GET 0xc00bc906u   /* 11-B OOB {u32 type; u8 flag; u16 count; u32 ptr} */

/* the merged-table + document scratch gd_render needs (static: never on the stack). */
static char g_def[32 * 1024], g_cfg[16 * 1024], g_age[64], g_tab[5][16 * 1024];
static char g_def_board[32 * 1024 + 2048];    /* goi_defaults + the board's values (omng_board_goi_text) */
static char g_scratch_out[8 * 1024];
static u8 g_arena_mem[96 * 1024];
static const char *g_tab_text[5];   /* the five CSVs as read (NULL = no file) — the table loaders' input */
static u32 g_tab_len[5];
static struct co_goi g_goi;
static struct gd_tab g_merged;

/* the read sequence's outcome over g_merged: gd_core.c's gd_run_seq (goi_decode's own report runs the same copy) */
static struct gd_res g_res[GD_NRES];

static u8 g_wire[N_SET][128];   /* the nine struct buffers (max size 100) */

/* the four per-Kelvin table buffers (OOB pointers handed to the driver). count <= 1001 rows. */
#define CAL_MAXT 1024
static u8 g_laser_rows[CAL_MAXT * 16];
static u8 g_vapd_rows[CAL_MAXT * 6];
static u8 g_rssi_rows[CAL_MAXT * 6];
static u8 g_tcorr_rows[CAL_MAXT * 6];

void optic_cal_fmt_milli3(char *out, u32 cap, s32 raw, u32 divisor)
{
	bool neg = raw < 0;
	u32 a = neg ? (u32)(-(s64)raw) : (u32)raw;
	u64 scaled = (u64)a * 1000u;
	u64 q = scaled / divisor;
	u64 r = scaled % divisor;
	if (2 * r >= divisor) q++;                       /* round half up, as uClibc's %.3f rounds a tie */
	snprintf(out, cap, "%s%llu.%03llu", neg && (q != 0) ? "-" : "", (unsigned long long)(q / 1000),
	            (unsigned long long)(q % 1000));
}

/* write `q` (already masked) at `woff` in buffer `b`, width by wtype, BIG-ENDIAN (the structs reach the kernel in
 * native MIPS big-endian order). */
static void cal_put(u8 *b, u16 woff, u8 wtype, u32 q)
{
	switch (wtype) {
	case GD_W_U8:
		b[woff] = (u8)q;
		break;
	case GD_W_U16:
	case GD_W_I16:
		b[woff] = (u8)(q >> 8);
		b[woff + 1] = (u8)q;
		break;
	case GD_W_U32:
	case GD_W_I32:
	case GD_W_ENUM:
		b[woff] = (u8)(q >> 24);
		b[woff + 1] = (u8)(q >> 16);
		b[woff + 2] = (u8)(q >> 8);
		b[woff + 3] = (u8)q;
		break;
	default:
		break;
	}
}

static int wstruct_index(const char *ws)
{
	for (int k = 0; k < N_SET; k++)
		if (str_eq(ws, SETS[k].wstruct)) return k;
	return -1;
}

/* a 12-byte exchange SET (the vendor optic_iocmd shape). Returns x.error. */
static int cal_set(int fd, u32 req, void *buf, u32 size)
{
	struct gpon_exchange x = { 0, size, buf };
	int r = ioctl(fd, req, &x);
	if (r < 0) r = -errno;
	if (r != 0) {
		dprintf(2, "ERROR: ioctl.err = %i, ex.error = %i\n", r, x.error);
		return x.error;
	}
	if (x.error != 0)
		dprintf(2, "ERROR: ex.error = %i\n", x.error);
	return x.error;
}

/* ================================================================ the CLI's float arithmetic (double + libm) ==== */

/* a merged-table key as text, or NULL */
static const char *cal_key(const char *id)
{
	struct gd_kv *kv = gd_find(&g_merged, id);
	return kv ? kv->val : NULL;
}
static bool cal_neg_text(const char *s)
{
	while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
	return *s == '-';
}
static double cal_strtod(const char *s, char **end)
{
	double v = strtod(s, end);
	return v != v ? copysign(v, cal_neg_text(s) ? -1.0 : 1.0) : v;
}
static float cal_strtof(const char *s, char **end)
{
	float v = strtof(s, end);
	return v != v ? copysignf(v, cal_neg_text(s) ? -1.0f : 1.0f) : v;
}
/* vendor reads: strtod -> double; Tci via __fixdfsi (trunc toward 0); Tcd via __fixunsdfsi (neg -> 0); slopes/DC-DC as
 * single floats handed to the table code. gd_render already merged defaults+config, so the merged value is correct. */
static float  cal_keyf(const char *id, float def)  { const char *v = cal_key(id); return v ? (float)cal_strtod(v, NULL) : def; }
static int cal_fixd(double x)
{
	if (x != x) return signbit(x) ? (int)0x80000000u : 0x7fffffff;
	if (x >= 2147483648.0) return 0x7fffffff;
	if (x <= -2147483649.0) return (int)0x80000000u;
	return (int)x;
}
static int    cal_keytc(const char *id, int def)    { const char *v = cal_key(id); return v ? cal_fixd(cal_strtod(v, NULL)) : def; }
/* calc_sat = the vendor CLI's DC/DC saturation. Its single / double precision steps follow the vendor's __mulsf3 / __muldf3 /
 * __divsf3 / __divdf3 exactly. Returns 0..255; 255 (with the vendor's "cut to 255" warning) when round(x) > 254. */
static u32 calc_sat(float A, float B, float supply, float eff, float ind)
{
	float Adiv = A / 304.0f;
	float t1 = B + Adiv;                        /* __addsf3 (single) */
	double E = (double)t1;                      /* __extendsfdf2 */
	double F = E + 0.15;                        /* __adddf3 */
	double G = F * 20.0;                        /* __muldf3 */
	double H = G * (double)A;                   /* __muldf3 (A extended) */
	float p = eff * ind;                        /* __mulsf3 */
	float q = p * 976563.0f;                    /* __mulsf3 */
	double r = H / (double)q;                   /* __divdf3 */
	double s = sqrt(r);
	double T = s * (double)ind;                 /* __muldf3 */
	double U = T * 976563.0;                     /* __muldf3 */
	double V = U * 255.0;                        /* __muldf3 */
	float w = supply * 10000.0f;                /* __mulsf3 */
	double x = V / (double)w;                    /* __divdf3 */
	double y = round(x);
	if (y > 254.0) {
		dprintf(2, "calc_sat: saturation %f is cut to 255\n", x);
		return 255;
	}
	return (u32)(unsigned int)y & 0xffu;        /* __fixunsdfsi, then zeb */
}

static u32 cal_fixunsd(double x);
static u32 cal_enc(float val, float scale) { return cal_fixunsd(round((double)((float)(val * scale)))); }

/* the laser Ith wire scale */
#define CAL_ITH_SCALE 256.0f

enum { CT_VAPD = 1, CT_LASER = 3, CT_RSSI = 5, CT_TCORR = 6 };

static const struct optic_cal_lines *g_l;
static const char *cal_tfile(int type)
{
	return type == CT_VAPD ? "goi_table_vapd_bd.csv" : type == CT_LASER ? "goi_table_laser_ref.csv" :
	       type == CT_RSSI ? "goi_table_rssi1490_corr.csv" : "goi_table_text_corr.csv";
}

/* one table, dense by T - tmin: a/b = the values (laser Ith/SE, VAPD Vbr, RSSI factor), u = laser age / text_corr corrected
 * T, q = quality, valid = the vendor's valid byte (0 = unset, 1 = set, 2 = set to a value other than 1 — the laser default) */
struct cal_dense { float a[CAL_MAXT], b[CAL_MAXT]; u32 u[CAL_MAXT]; u8 q[CAL_MAXT], valid[CAL_MAXT]; };
static struct cal_dense g_dl, g_dv, g_dr, g_dt;

static u32 cal_fixunsd(double x)
{
	if (x != x) return 0xffffffffu;
	if (x < 1.0) return 0;
	if (x >= 4294967296.0) return 0xffffffffu;
	return (u32)x;
}
static u32 cal_fixuns(float f) { return cal_fixunsd((double)f); }

static int cal_sscanf(const char *s, int nf, float *f)
{
	int c = 0;
	for (;;) {
		while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\v' || *s == '\f') s++;
		char *e = NULL;
		float v = cal_strtof(s, &e);
		if (!e || e == s || *e == 'e' || *e == 'E') return c;
		f[c++] = v;
		s = e;
		if (c == nf || *s != ';') return c;
		s++;
	}
}

/* the CSV reader: read `text` (len bytes; NULL = no file) as the vendor does; per kept row call `put` (NULL = count only).
 * Returns the row count and the smallest / largest T. */
typedef void (*cal_put_fn)(struct cal_dense *d, int type, int k, const float *f);
static int cal_read_rows(int type, const char *text, u32 len, struct cal_dense *d, int tmin, cal_put_fn put,
                         u32 *lo, u32 *hi)
{
	const char *name = type == CT_VAPD ? "VAPD_BD" : type == CT_LASER ? "LASER_REF" :
	                   type == CT_RSSI ? "RSSI_1490_CORR" : "TEMP_EXT_CORR";
	int nf = type == CT_LASER ? 4 : 2, n = 0;
	bool typed = false;
	const struct optic_cal_lines *l = put ? NULL : g_l;   /* the lines once: the counting pass */
	*lo = 65535;
	*hi = 0;
	if (!text && l) l->err("config table %s not found, using defaults\n", cal_tfile(type));
	for (u32 p = 0; text && p < len;) {
		char buf[128], line[128];
		u32 m = 0;
		while (p < len && m < 127) {                       /* fgets(buf, 128, fp) */
			buf[m++] = text[p++];
			if (buf[m - 1] == '\n') break;
		}
		buf[m] = 0;
		u32 pos = 0;
		while (pos < m && buf[pos] != '#' && buf[pos] != 0) pos++;   /* strcspn(buf, "#") */
		if (pos < 2) continue;
		if (pos >= 127) {
			if (l) l->err("read line too long\n");
			break;
		}
		memcpy(line, buf, pos);
		line[pos] = 0;
		if (!typed && strstr(line, "Type=")) {
			if (!strstr(line, name)) {
				if (l) l->err("table type: %s expect: %s\n", line, name);
				break;
			}
			typed = true;
			continue;
		}
		float f[4];
		int got = cal_sscanf(line, nf, f);
		if (got != nf) {
			if (l) l->err("read problem in: %s (%d)\n", line, got);
			continue;
		}
		u32 t = cal_fixuns(f[0]) & 0xffffu;
		if (put) put(d, type, (int)t - tmin, f);
		if (t < *lo) *lo = t;
		if (t > *hi) *hi = t;
		n++;
	}
	return n;
}

static void cal_put_row(struct cal_dense *d, int type, int k, const float *f)
{
	d->valid[k] = 1;
	d->q[k] = 7;
	if (type == CT_LASER) {
		d->a[k] = f[1];
		d->b[k] = f[2];
		d->u[k] = cal_fixuns(f[3]);
	} else if (type == CT_RSSI) {
		d->a[k] = ((double)f[1] <= 0.1 || f[1] >= 10.0f) ? 1.0f : f[1];      /* __ledf2(ext(f), 0.1) / __gesf2(f, 10) */
	} else if (type == CT_TCORR) {
		d->u[k] = cal_fixuns(f[1]) & 0xffffu;
	} else {
		d->a[k] = f[1];
	}
}

/* the table load: fill `d` for [tmin, tmin + count). Returns 0, or -3 (a row out of range, or no usable span: nothing
 * loaded). *tlow / *thigh = the smallest / largest T; *nfile = the rows read from the file (0 → the default row). */
static int cal_load_table(int type, const char *text, u32 len, struct cal_dense *d, int tmin, int count,
                          int *tlow, int *thigh, int *nfile)
{
	int tmax = tmin + count - 1;
	u32 lo, hi;
	*nfile = 0;
	if (count < 0) {
		if (g_l) g_l->err("table allocation error\n");
		return -3;
	}
	if (count > CAL_MAXT) {
		if (g_l) g_l->err("table read error %d\n", -3);
		return -3;
	}
	memset(d->valid, 0, sizeof d->valid);
	int n = cal_read_rows(type, text, len, d, tmin, NULL, &lo, &hi);
	*nfile = n;
	if (n == 0) lo = hi = (u32)((tmin + tmax) >> 1);       /* the default row's T */
	/* a row outside [tmin, tmax] — always so for Max = Min - 1 (count 0: malloc(0) succeeds, the load goes on) */
	if (count == 0 || (int)lo < tmin || (int)hi > tmax) {
		if (g_l) {
			g_l->err("Table type %d is defined out of configured temperature range (%dK - %dK)\n", type, tmin, tmax);
			g_l->err("table read error %d\n", -3);
		}
		return -3;
	}
	if (n == 0) {
		int t = (tmin + tmax) >> 1, k = t - tmin;
		d->q[k] = 2;
		d->u[k] = 0;
		if (type == CT_VAPD)       { d->a[k] = 45.07f; d->valid[k] = 1; }            /* 0x423447ae */
		else if (type == CT_LASER) { d->a[k] = 4.78f; d->b[k] = 152.0f; d->valid[k] = 2; }
		else if (type == CT_RSSI)  { d->a[k] = 1.0f; d->valid[k] = 1; }
		/* CT_TCORR: valid stays 0 — identity everywhere */
	} else {
		cal_read_rows(type, text, len, d, tmin, cal_put_row, &lo, &hi);
	}
	*tlow = (int)lo;
	*thigh = (int)hi;
	return 0;
}

/* linear interp (single precision): lo + (hi-lo)/(thi-tlo)*(t-tlo) */
static float cal_interp(float vlo, float vhi, int tlo, int thi, int t)
{
	float slope = (float)(vhi - vlo) / (float)(thi - tlo);
	return (float)(slope * (float)(t - tlo)) + vlo;
}

static void cal_interp_dense(struct cal_dense *d, bool laser, int tmin, int tmax, int tlow, int thigh)
{
	int last = tlow;
	for (int t = tlow; t <= thigh; t++) {
		if (d->valid[t - tmin]) { last = t; continue; }
		int v = t;
		do { if (++v > tmax) return; } while (!d->valid[v - tmin]);
		if (!(v < tmax)) return;
		int k = t - tmin, kl = last - tmin, kh = v - tmin;
		d->a[k] = cal_interp(d->a[kl], d->a[kh], last, v, t);
		if (laser) { d->b[k] = cal_interp(d->b[kl], d->b[kh], last, v, t); d->u[k] = 0; }
		d->q[k] = 5;
		d->valid[k] = 1;
	}
}

/* the OOB goi_table_set: 10-B {u32 type; u16 count; u32 ptr} (ptr big-endian, UNALIGNED at +6). */
static int cal_send_table(int fd, u32 type, u16 count, const void *rows)
{
	u8 payload[10];
	set_be32(payload + 0, type);
	set_be16(payload + 4, count);
	set_be32(payload + 6, (u32)(uintptr_t)rows);
	return cal_set(fd, FIO_GOI_TABLE_SET, payload, 10);
}

#define CAL_CORR "ranges.TableTemp_ExtCorr_Min", "ranges.TableTemp_ExtCorr_Max", 223.0, 423.0
#define CAL_NOM  "ranges.TableTemp_ExtNom_Min", "ranges.TableTemp_ExtNom_Max", 200.0, 450.0
static double cal_keyd(const char *id, double def) { const char *v = cal_key(id); return v ? cal_strtod(v, NULL) : def; }
static bool cal_step_span(const char *kmin, const char *kmax, double dmin, double dmax, bool rnd, int *tmin, int *tmax)
{
	double lo = cal_keyd(kmin, dmin);
	if (lo < 0.0 || lo > 1000.0) return false;
	double hi = cal_keyd(kmax, dmax);
	if (hi < 0.0 || hi > 1000.0) return false;
	if (rnd) { lo = round(lo); hi = round(hi); }
	*tmin = (int)(cal_fixunsd(lo) & 0xffffu);
	*tmax = (int)(cal_fixunsd(hi) & 0xffffu);
	return true;
}

/* Tc re-derivation: when the row at T1 = T0 + dir*Tcd lies in [tmin, tmax] and is SET (measured or
 * interpolated), Tc = (s16)round(clamp((double)Tcd / log((float)(val[T1]/val[T0])), +-1000)) — low edge ratio
 * val[Tlow+Tcd]/val[Tlow], high edge val[Thigh]/val[Thigh-Tcd]; else Tci. */
static int cal_tc(const float *val, const u8 *valid, int tmin, int tmax, int T0, int Tcd, int dir, int tci)
{
	int T1 = T0 + dir * Tcd;
	if (T1 < tmin || T1 > tmax || !valid[T1 - tmin]) return tci;
	float v0 = val[T0 - tmin], v1 = val[T1 - tmin];
	float ratio = (dir > 0) ? (v1 / v0) : (v0 / v1);  /* __divsf3 (single) */
	double lg = log((double)ratio);                   /* extendsfdf2 + log */
	double tc_d = (double)Tcd / lg;                   /* floatsidf(Tcd) / log, __divdf3 */
	float tc_s = (float)tc_d;                         /* truncdfsf2 */
	if (tc_s > 1000.0f) tc_s = 1000.0f;
	else if (tc_s < -1000.0f) tc_s = -1000.0f;
	/* round + __fixdfsi + seh. A NaN ratio (two zero rows, a negative one) passes both clamps: cal_fixd gives the vendor's
	 * soft-float answer for it, where C's (long) of a NaN is undefined */
	return (int)(short)cal_fixd(round((double)tc_s));
}

static int cal_keytci(const char *id) { return (int)(short)cal_keytc(id, 0); }
static int cal_keytcd8(const char *id)
{
	const char *v = cal_key(id);
	return v ? (int)(cal_fixunsd(cal_strtod(v, NULL)) & 0xffu) : 0;
}

/* one laser wire row (16 B) from the dense table */
static void laser_row_bytes(const struct cal_dense *d, int tmin, int k, u8 *r)
{
	set_be16(r + 0, (u16)(tmin + k));
	set_be16(r + 2, (u16)cal_enc(d->a[k], CAL_ITH_SCALE));
	set_be16(r + 4, (u16)cal_enc(d->b[k], 64.0f));
	set_be16(r + 6, 0);
	set_be32(r + 8, d->u[k]);
	r[12] = d->q[k]; r[13] = 0; r[14] = 0; r[15] = 0;
}

/* ---- type 3: laser reference table. Returns the wire row count; 0 = no table (a failed load or a failed
 * inter/extrapolation: config_apply goes on). g_laser_nfile (rows read from the file) is kept for config_save. ---- */
static int g_laser_nfile;
static int build_laser(int tmin, int tmax, u8 *rows, int *count_out)
{
	int count = tmax - tmin + 1, tlow, thigh;
	*count_out = 0;
	g_laser_nfile = 0;
	struct cal_dense *d = &g_dl;
	if (cal_load_table(CT_LASER, g_tab_text[0], g_tab_len[0], d, tmin, count, &tlow, &thigh, &g_laser_nfile) < 0)
		return 0;
	if (tlow == 0 || thigh == 0) {
		if (g_l) g_l->err("interpolation params not defined\n");
		return 0;
	}
	cal_interp_dense(d, true, tmin, tmax, tlow, thigh);
	int tci_ith_lo = cal_keytci("temperature_tables.Tci_Ith_low");
	int tci_ith_hi = cal_keytci("temperature_tables.Tci_Ith_high");
	int tci_se_lo  = cal_keytci("temperature_tables.Tci_SE_low");
	int tci_se_hi  = cal_keytci("temperature_tables.Tci_SE_high");
	int tcd_ith_lo = cal_keytcd8("temperature_tables.Tcd_Ith_low");
	int tcd_ith_hi = cal_keytcd8("temperature_tables.Tcd_Ith_high");
	int tcd_se_lo  = cal_keytcd8("temperature_tables.Tcd_SE_low");
	int tcd_se_hi  = cal_keytcd8("temperature_tables.Tcd_SE_high");
	if (!tci_ith_lo || !tci_ith_hi || !tcd_ith_lo || !tcd_ith_hi) {
		if (g_l) g_l->err("extrapolation params for Ith not defined\n");
		return 0;
	}
	if (!tci_se_lo || !tci_se_hi || !tcd_se_lo || !tcd_se_hi) {
		if (g_l) g_l->err("extrapolation params for SE not defined\n");
		return 0;
	}
	int Tc_ith_lo = cal_tc(d->a, d->valid, tmin, tmax, tlow, tcd_ith_lo, +1, tci_ith_lo);
	int Tc_ith_hi = cal_tc(d->a, d->valid, tmin, tmax, thigh, tcd_ith_hi, -1, tci_ith_hi);
	int Tc_se_lo  = cal_tc(d->b, d->valid, tmin, tmax, tlow, tcd_se_lo, +1, tci_se_lo);
	int Tc_se_hi  = cal_tc(d->b, d->valid, tmin, tmax, thigh, tcd_se_hi, -1, tci_se_hi);
	if (!Tc_ith_lo || !Tc_ith_hi || !Tc_se_lo || !Tc_se_hi) {
		if (g_l) g_l->err("extrapolation params not defined\n");
		return 0;
	}
	/* extrapolation: below Tlow when the Tlow row's valid byte is exactly 1, above Thigh likewise; Ith/SE * exp((T-Tx)/Tc), q4 */
	if (d->valid[tlow - tmin] == 1) {
		for (int t = tmin; t < tlow; t++) {
			int k = t - tmin;
			float rI = (float)(t - tlow) / (float)Tc_ith_lo;
			float rS = (float)(t - tlow) / (float)Tc_se_lo;
			d->a[k] = (float)(exp((double)rI) * (double)d->a[tlow - tmin]);
			d->b[k] = (float)(exp((double)rS) * (double)d->b[tlow - tmin]);
			d->u[k] = 0; d->q[k] = 4; d->valid[k] = 1;
		}
	}
	if (d->valid[thigh - tmin] == 1) {
		for (int t = tmax; t > thigh; t--) {
			int k = t - tmin;
			float rI = (float)(t - thigh) / (float)Tc_ith_hi;
			float rS = (float)(t - thigh) / (float)Tc_se_hi;
			d->a[k] = (float)(exp((double)rI) * (double)d->a[thigh - tmin]);
			d->b[k] = (float)(exp((double)rS) * (double)d->b[thigh - tmin]);
			d->u[k] = 0; d->q[k] = 4; d->valid[k] = 1;
		}
	}
	int n = 0;
	for (int k = 0; k < count; k++)
		if (d->valid[k]) laser_row_bytes(d, tmin, k, rows + 16 * n++);
	*count_out = n;
	return n;
}

static const char *g_vapd_txt;
static u32 g_vapd_len;
static int build_vapd(int tmin, int tmax, u8 *rows, int *count_out)
{
	int count = tmax - tmin + 1, tlow = 0, thigh = 0, nfile, rc;
	struct cal_dense *d = &g_dv;
	*count_out = 0;
	bool loaded = cal_load_table(CT_VAPD, g_vapd_txt, g_vapd_len, d, tmin, count, &tlow, &thigh, &nfile) == 0;
	if (!loaded) {
		rc = -1;                                                  /* the load failed: no table */
	} else if (tlow == 0 || thigh == 0 || !d->valid[tlow - tmin] || !d->valid[thigh - tmin]) {
		rc = -1;
		if (g_l) g_l->err("no vapd values for inter/extrapolation defined\n");
	} else {
		cal_interp_dense(d, false, tmin, tmax, tlow, thigh);
		float scal_lo = cal_keyf("temperature_tables.VAPD_scal_ref_low",
		                         cal_keyf("temperature_tables.VAPD_scal_ref", 0.0f));
		float scal_hi = cal_keyf("temperature_tables.VAPD_scal_ref_high",
		                         cal_keyf("temperature_tables.VAPD_scal_ref", 0.0f));
		rc = -1;
		if (scal_lo == 0.0f || scal_hi == 0.0f) {
			if (g_l) g_l->err("extrapolation params for VAPD not defined\n");
		} else {
			rc = 0;
			if (d->valid[tlow - tmin] == 1)
				for (int t = tmin; t < tlow; t++) {
					int k = t - tmin;
					d->a[k] = d->a[tlow - tmin] + scal_lo * (float)(t - tlow);
					d->q[k] = 4; d->valid[k] = 1;
				}
			if (d->valid[thigh - tmin] == 1)
				for (int t = tmax; t > thigh; t--) {
					int k = t - tmin;
					d->a[k] = d->a[thigh - tmin] + scal_hi * (float)(t - thigh);
					d->q[k] = 4; d->valid[k] = 1;
				}
		}
	}
	if (!loaded || tmin == 0 || tmax == 0 || tmin >= tmax)
		return rc;
	float offset = cal_keyf("dcdc_apd.VAPD_offset", 0.0f);
	float vmin = cal_keyf("ranges.VAPD_Min", 0.0f), vmax = cal_keyf("ranges.VAPD_Max", 0.0f);
	float cl = cal_keyf("dcdc_apd.VAPD_current_limit", 0.0f);
	float sup = cal_keyf("dcdc_apd.VAPD_ext_supply", 0.0f);
	float eff = cal_keyf("dcdc_apd.VAPD_efficiency", 0.0f);
	float ind = cal_keyf("dcdc_apd.VAPD_ext_inductivity", 0.0f);
	int n = 0;
	for (int k = 0; k < count; k++) {
		if (!d->valid[k]) continue;
		float v = d->a[k] - offset;                    /* single clamp */
		if (v < vmin) v = vmin;
		if (v > vmax) v = vmax;
		u32 sat = calc_sat(v, cl, sup, eff, ind);
		u8 *r = rows + n++ * 6;
		set_be16(r + 0, (u16)(tmin + k));
		set_be16(r + 2, (u16)cal_enc(v, 512.0f));
		r[4] = (u8)sat;
		r[5] = d->q[k];
	}
	*count_out = n;
	return 1;
}

/* ---- type 5: RSSI1490 correction table. Every T: a set row keeps its factor + quality unless (double)f
 * <= 0.1 or f >= 10 (then 1.0 / q2), an unset row is 1.0 / q2 — no interpolation. -1 = the load failed (a row out of the
 * span, Min > Max: -17). ---- */
static int build_rssi(int tmin, int tmax, u8 *rows, int *count_out)
{
	int count = tmax - tmin + 1, tlow, thigh, nfile;
	*count_out = count;
	struct cal_dense *d = &g_dr;
	if (cal_load_table(CT_RSSI, g_tab_text[3], g_tab_len[3], d, tmin, count, &tlow, &thigh, &nfile) < 0) return -1;
	for (int k = 0; k < count; k++) {
		float f = 1.0f; u8 q = 2;                      /* default: 1.0, quality 2 */
		if (d->valid[k] && !((double)d->a[k] <= 0.1 || d->a[k] >= 10.0f)) { f = d->a[k]; q = d->q[k]; }
		u8 *r = rows + k * 6;
		set_be16(r + 0, (u16)(tmin + k));
		set_be16(r + 2, (u16)cal_enc(f, 2048.0f));
		r[4] = q; r[5] = 0;
	}
	return count;
}

/* ---- type 6: external-temperature correction table. A set row sends its (u16-truncated) corrected T, an
 * unset row the nominal T (identity), q2 — no interpolation. -1 = the load failed (a row out of the span, Min > Max:
 * -18). ---- */
static int build_tcorr(int tmin, int tmax, u8 *rows, int *count_out)
{
	int count = tmax - tmin + 1, tlow, thigh, nfile;
	*count_out = count;
	struct cal_dense *d = &g_dt;
	if (cal_load_table(CT_TCORR, g_tab_text[4], g_tab_len[4], d, tmin, count, &tlow, &thigh, &nfile) < 0) return -1;
	for (int k = 0; k < count; k++) {
		u8 *r = rows + k * 6;
		set_be16(r + 0, (u16)(tmin + k));
		set_be16(r + 2, d->valid[k] ? (u16)d->u[k] : (u16)(tmin + k));
		r[4] = d->valid[k] ? d->q[k] : 2; r[5] = 0;
	}
	return count;
}

/* ====================================================================================== config_apply / config_save */
static int cal_load_inputs(struct gd_in *in, const char *def_text, u32 def_len, const struct omng_board_row *board)
{
	memset(in, 0, sizeof *in);
	in->source = "rootfs";
	if (!board) board = omng_board_get(NULL, NULL);
	in->no_legacy_tref = !board->goi_legacy_tref;   /* the G-010S-A's optic CLI has no legacy V0K_Tref rewrite */
	in->dcdc_old_place = board->goi_dcdc_old_place;
	if (def_text) {                                 /* the boot's normalised copy (optic_cal_lines.def_text) */
		in->def_text = def_text;
		in->def_len = def_len;
		in->def_path = "/etc/config/goi_defaults";
	} else {
		long n0 = io_read_file("/etc/config/goi_defaults", g_def, sizeof g_def);
		if (n0 >= 0) { in->def_text = g_def; in->def_len = (u32)n0; in->def_path = "/etc/config/goi_defaults"; }
		/* the board's own goi_defaults values after the file's (later wins); goi_config still over both */
		u32 bl = n0 >= 0 ? omng_board_goi_text(board, g_def, (u32)n0, g_def_board, sizeof g_def_board) : 0;
		if (bl) { in->def_text = g_def_board; in->def_len = bl; }
	}
	long n;
	n = io_read_file("/etc/config/goi_config", g_cfg, sizeof g_cfg);
	if (n >= 0) { in->cfg_text = g_cfg; in->cfg_len = (u32)n; }
	n = io_read_file("/etc/optic/goi_age", g_age, sizeof g_age);
	if (n >= 0) { in->age_text = g_age; in->age_len = (u32)n; }
	static const char *const tabf[5] = {
		"/etc/optic/goi_table_laser_ref.csv", "/etc/optic/goi_table_laser_ref_base.csv",
		"/etc/optic/goi_table_vapd_bd.csv", "/etc/optic/goi_table_rssi1490_corr.csv",
		"/etc/optic/goi_table_text_corr.csv",
	};
	for (u32 i = 0; i < 5; i++) {
		n = io_read_file(tabf[i], g_tab[i], sizeof g_tab[i]);
		if (n >= 0) { in->tab_text[i] = g_tab[i]; in->tab_len[i] = (u32)n; }
		g_tab_text[i] = in->tab_text[i];
		g_tab_len[i] = in->tab_len[i];
	}
	struct arena a;
	arena_init(&a, g_arena_mem, sizeof g_arena_mem);
	strbuf out;
	sb_init(&out, g_scratch_out, sizeof g_scratch_out);
	(void)gd_render(in, &a, &g_goi, &g_merged, &out);   /* overflow of the scratch JSON is irrelevant: we want `t` */
	/* the legacy Tref + VAPD_bd_ref rebuild: the vendor rewrites the CSV before it reads it; we read its text from memory
	 * (gd_core vapd_legacy) and never write /etc/optic */
	u32 rl;
	const char *rb = gd_vapd_rebuilt(&rl);
	g_vapd_txt = rb ? rb : in->tab_text[2];
	g_vapd_len = rb ? rl : in->tab_len[2];
	return 0;
}

#define CAL_CFG "/etc/config/goi_config"
#define CAL_DEF "/etc/config/goi_defaults"
static struct gd_tab g_p1;                   /* goi_config alone: phase 1's load */
static void cal_ignored(void *ctx, u32 n, const char *line)
{
	g_l->err("%s: ignoring line %d '%s'\n", (const char *)ctx, (int)n, line);
}
static int cal_loader_lines(const struct gd_in *in, struct optic_cal_lines *lc)
{
	memset(&g_p1, 0, sizeof g_p1);
	lc->calibrated = false;
	if (!in->cfg_text) {
		lc->err("Can't read GOI config from '%s'\n", CAL_CFG);
	} else {
		gd_load_ex(&g_p1, in->cfg_text, in->cfg_len, GD_SRC_CAL, cal_ignored, (void *)CAL_CFG);
		for (u32 i = 0; i < gd_ncal_markers && !lc->calibrated; i++)
			lc->calibrated = gd_find(&g_p1, gd_cal_markers[i]) != NULL;
	}
	if (!in->def_text) {
		lc->err("Can't read default GOI config from '%s'\n", CAL_DEF);
		lc->err("goi_config_load error %d\n", -1);
		return -2;
	}
	memset(&g_p1, 0, sizeof g_p1);
	gd_load_ex(&g_p1, in->def_text, in->def_len, GD_SRC_DEFAULT, cal_ignored, (void *)CAL_DEF);
	if (!in->cfg_text)
		lc->err("Can't read GOI config from '%s'\n", CAL_CFG);
	else if (!gd_phase1_rewrites())
		gd_load_ex(&g_p1, in->cfg_text, in->cfg_len, GD_SRC_CAL, cal_ignored, (void *)CAL_CFG);
	if (!in->age_text || in->age_len == 0 || in->age_text[0] == '\n')    /* fscanf "%[^\n]": an empty first line fails */
		lc->err("Can't read laser age, assuming 0\n");
	lc->ver[0] = lc->ver[1] = lc->ver[2] = 0;
	const char *ts = cal_key("global.CalibrationTimestamp");
	const char *p = ts && *ts ? strstr(ts, "; OCAL V") : NULL;
	if (p)
		(void)sscanf(p, "; OCAL V%u.%u.%u", &lc->ver[0], &lc->ver[1], &lc->ver[2]);
	else if (ts && *ts && (p = strstr(ts, "OCAL")) != NULL)
		(void)sscanf(p, "OCAL%u.%u.%u", &lc->ver[0], &lc->ver[1], &lc->ver[2]);
	return 0;
}

static const struct { const char *name, *stage; s8 code; } SET_STAGE[N_SET] = {
	[S_GOI]   = { "goi_cfg_set",       "config_goi",      3 },
	[S_RANGE] = { "goi_range_def_set", "config_ranges",   4 },
	[S_FCSI]  = { "fcsi_cfg_set",      "config_fcsi",     5 },
	[S_MM]    = { "mm_cfg_set",        "config_measure",  6 },
	[S_MPD]   = { "config_mpd",        "config_mpd",      7 },
	[S_OMU]   = { "omu_cfg_set",       "config_omu",      8 },
	[S_RXCFG] = { "bosa_rx_cfg_set",   0,                 0 },
	[S_TXCFG] = { "bosa_tx_cfg_set",   "config_bosa",     9 },
	[S_DCDC]  = { "dcdc_apd_cfg_set",  "config_dcdc_apd", 10 },
};

int optic_cal_apply_ex(int fd, const struct optic_cal_lines *l)
{
	struct optic_cal_lines lc;
	g_l = l;
	struct gd_in in;
	cal_load_inputs(&in, l ? l->def_text : NULL, l ? l->def_len : 0, l ? l->board : NULL);
	if (l && l->files) {
		lc = *l;
		g_l = l = &lc;
		int e = cal_loader_lines(&in, &lc);
		if (e) return e;
	} else if (l) {
		/* ocal's engine has ALREADY rewritten goi_table_vapd_bd.csv on disk in its first phase (ocal_goi.c og_sanitize,
		 * as the vendor does) — the file is read as it is, not the in-memory rebuild optic's config_apply uses */
		g_vapd_txt = g_tab_text[2];
		g_vapd_len = g_tab_len[2];
	}
	gd_run_seq(&g_merged, g_res);

	/* lay each gd_fields[] value into its struct by wstruct/woff/wtype/mask. */
	memset(g_wire, 0, sizeof g_wire);
	for (u32 fi = 0; fi < gd_nfields; fi++) {
		const struct gd_field *f = &gd_fields[fi];
		if (!f->wstruct) continue;
		if (f->conv == GD_C_TEXT || f->conv == GD_C_F || f->wtype == GD_W_NONE) continue;  /* no direct wire */
		int si = wstruct_index(f->wstruct);
		if (si < 0) continue;
		s32 i = gd_seq_index(f);
		if (i < 0) continue;
		const char *txt = gd_eff_text(g_res, (u32)i);
		if (!txt) continue;
		struct gd_dec d;
		gd_parse_num(txt, &d);
		u32 q;
		bool sat;
		if (!gd_convert(&d, f->conv, f->num, f->den, &q, &sat)) continue;
		q &= f->mask;
		if (str_eq(f->id, "measurement.V0K_Tref") && (q - 1u) >= 3300u) q = 1200;
		cal_put(g_wire[si], f->woff, f->wtype, q);
		if (str_eq(f->id, "bosa.LosThreshold"))
			cal_put(g_wire[si], 0x8, GD_W_U16, q);
	}

	{
		float vmin = cal_keyf("ranges.VAPD_Min", 0.0f), vmax = cal_keyf("ranges.VAPD_Max", 0.0f);
		float cl = cal_keyf("dcdc_apd.VAPD_current_limit", 0.0f);
		float sup = cal_keyf("dcdc_apd.VAPD_ext_supply", 0.0f);
		float eff = cal_keyf("dcdc_apd.VAPD_efficiency", 0.0f);
		float ind = cal_keyf("dcdc_apd.VAPD_ext_inductivity", 0.0f);
		g_wire[S_RANGE][0x1e] = (u8)calc_sat(vmin, cl, sup, eff, ind);
		g_wire[S_RANGE][0x1f] = (u8)calc_sat(vmax, cl, sup, eff, ind);
	}

	int rc = 0;
	for (u32 k = 0; k < N_SET; k++) {
		u8 s = SEND_ORDER[k];
		if (l && s == S_MPD) {
			if (!l->calibrated) l->out("no backwards compatibility mode used\n");
			else l->out("calibration was done with OCAL V %d.%d.%d\n", (int)l->ver[0], (int)l->ver[1], (int)l->ver[2]);
		}
		int r = cal_set(fd, SETS[s].req, g_wire[s], SETS[s].size);
		if (r != 0 && l) {
			l->err("ERROR: %s ioctl access\n", SET_STAGE[s].name);
			if (!SET_STAGE[s].stage) continue;
			l->err("%s error %d\n", SET_STAGE[s].stage, r);
			return -SET_STAGE[s].code;
		}
		if (r != 0 && rc == 0) rc = r;
	}

	int tmin, tmax, c = 0;
	if (cal_step_span(CAL_CORR, true, &tmin, &tmax) && build_laser(tmin, tmax, g_laser_rows, &c) > 0) {
		int r = cal_send_table(fd, 3, (u16)c, g_laser_rows);
		if (r != 0) {
			if (l) { l->err("ERROR: goi_table_set access %d\n", r); l->err("read_table_laserref error %d\n", r); }
			return -14;
		}
	}
	if (cal_keyd("dcdc_apd.VAPD_enable", 1.0) != 0.0 && cal_step_span(CAL_CORR, true, &tmin, &tmax)) {
		int r = build_vapd(tmin, tmax, g_vapd_rows, &c);
		if (r == 1) {
			r = cal_send_table(fd, 4, (u16)c, g_vapd_rows);
			if (r != 0 && l) l->err("ERROR: goi_table_set ioctl access %d\n", r);
		}
		if (r != 0) {
			if (l) l->err("read_table_vapd error %d\n", r);      /* the step's result: the send's, or -1 from a failed load */
			return -15;
		}
	}
	if (cal_step_span(CAL_CORR, false, &tmin, &tmax)) {
		if (build_rssi(tmin, tmax, g_rssi_rows, &c) < 0) {
			if (l) l->err("read_table_factor OPTIC_TABLETYPE_RSSI1490 error %d\n", -1);
			return -17;
		}
		int r = cal_send_table(fd, 5, (u16)c, g_rssi_rows);
		if (r != 0) {
			if (l) {
				l->err("ERROR: goi_table_set ioctl access %d\n", r);
				l->err("read_table_factor OPTIC_TABLETYPE_RSSI1490 error %d\n", r);
			}
			return -17;
		}
	}
	if (cal_step_span(CAL_NOM, false, &tmin, &tmax)) {
		if (build_tcorr(tmin, tmax, g_tcorr_rows, &c) < 0) {
			if (l) l->err("read_table_temptrans error %d\n", -1);
			return -18;
		}
		int r = cal_send_table(fd, 6, (u16)c, g_tcorr_rows);
		if (r != 0) {
			if (l) { l->err("ERROR: goi_table_set ioctl access %d\n", r); l->err("read_table_temptrans error %d\n", r); }
			return -18;
		}
	}
	return rc;
}

static u8 g_save_get[CAL_MAXT * 16];   /* the discarded TABLE_GET scratch */

/* config_save's goi_table_laser_ref.csv text: the input file's non-data lines (comments, the Type= line) ECHOED
 * verbatim, each DATA line rewritten from the built measured row at its temperature as "%d;%.3f;%.3f;%u"
 * (optic_cal_fmt_milli3). Rendered twice — once to measure (o->buf NULL), once into a buffer of that size — so the text is
 * the vendor's byte for byte at any length, and goes to the file in ONE atomic replace (optic_cal_save). */
struct csv_out { char *buf; u32 cap, len; };
static void csv_put(struct csv_out *o, const char *s, u32 n)
{
	if (o->buf && o->len + n <= o->cap) memcpy(o->buf + o->len, s, n);
	o->len += n;
}
static void save_csv_render(struct csv_out *o, int tmin, int count)
{
	const char *p = g_tab[0];
	while (p && *p) {
		const char *bol = p;
		while (*p && *p != '\n') p++;
		u32 len = (u32)(p - bol);
		bool has_nl = (*p == '\n');
		if (has_nl) p++;
		const char *q = bol;
		while (q < bol + len && (*q == ' ' || *q == '\t')) q++;
		bool data = (q < bol + len) && *q != '#' && *q != '\r' &&
		            !((u32)(bol + len - q) >= 5 && strncmp(q, "Type=", 5) == 0) &&
		            ((*q >= '0' && *q <= '9') || *q == '-' || *q == '+' || *q == '.');
		int k = -1;
		u8 r[16];
		if (data) {
			int T = (int)strtod(q, NULL);
			k = T - tmin;
			if (k < 0 || k >= count || !g_dl.valid[k] || g_dl.q[k] != 7) data = false;  /* not a built measured row */
			else laser_row_bytes(&g_dl, tmin, k, r);
		}
		if (data) {
			u32 rage = ((u32)r[8] << 24) | ((u32)r[9] << 16) | ((u32)r[10] << 8) | r[11];
			char ia[24], sa[24], line[80];
			optic_cal_fmt_milli3(ia, sizeof ia, (r[2] << 8) | r[3], 256);
			optic_cal_fmt_milli3(sa, sizeof sa, (r[4] << 8) | r[5], 64);
			int n = snprintf(line, sizeof line, "%d;%s;%s;%u", tmin + k, ia, sa, rage);
			csv_put(o, line, (u32)n);
		} else {
			csv_put(o, bol, len);                      /* echo the comment / Type= line verbatim */
		}
		if (has_nl) csv_put(o, "\n", 1);
	}
}

int optic_cal_save(int fd)
{
	g_l = NULL;
	struct gd_in in;
	cal_load_inputs(&in, NULL, 0, NULL);          /* this unit's board, as config_apply */
	int tmin, tmax;
	if (!cal_step_span(CAL_CORR, true, &tmin, &tmax)) return 0;
	int count = tmax - tmin + 1;
	if (count <= 0) return -1;
	if (count > CAL_MAXT) return -1;

	/* 1. the bulk FIO_GOI_TABLE_GET (type 3, flag 8, `count` 16-B rows) — issued for parity; the result is discarded. */
	u8 getp[11];
	set_be32(getp + 0, 3);
	getp[4] = 8;
	set_be16(getp + 5, (u16)count);
	set_be32(getp + 7, (u32)(uintptr_t)g_save_get);
	struct gpon_exchange x = { 0, 11, getp };
	(void)ioctl(fd, FIO_GOI_TABLE_GET, &x);

	/* 2. build the laser table from goi_table_laser_ref.csv + config (identical to config_apply's type 3). */
	int c3 = 0;
	if (build_laser(tmin, tmax, g_laser_rows, &c3) == 0 || g_laser_nfile == 0) {
		dprintf(2, "ERROR: optic config_save: no measured laser rows (goi_table_laser_ref.csv)\n");
		return -1;
	}

	/* 3. write the completed table back (goi_table_set type 3). */
	{ int r = cal_send_table(fd, 3, (u16)c3, g_laser_rows); if (r) return r; }

	struct csv_out o = { NULL, 0, 0 };
	save_csv_render(&o, tmin, count);
	o.buf = malloc(o.len ? o.len : 1);
	if (!o.buf) { dprintf(2, "ERROR: optic config_save: can't write laser_ref.csv\n"); return -1; }
	o.cap = o.len;
	o.len = 0;
	save_csv_render(&o, tmin, count);
	int w = io_replace_file("/etc/optic/goi_table_laser_ref.csv", o.buf, o.len, -1);   /* -1: the file's own mode */
	free(o.buf);
	if (w) { dprintf(2, "ERROR: optic config_save: can't write laser_ref.csv\n"); return -1; }
	return 0;
}
