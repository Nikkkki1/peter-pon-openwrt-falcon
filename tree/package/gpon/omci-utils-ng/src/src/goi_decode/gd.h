/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GD_H
#define GD_H

#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "co_goi.h"

enum gd_conv {
	GD_C_TEXT,      /* no number (CalibrationTimestamp) */
	GD_C_U,         /* __fixunsdfsi(v): trunc, negative -> 0, >= 2^32 -> 0xffffffff */
	GD_C_S,         /* __fixdfsi(v): trunc toward 0, clamped to s32 */
	GD_C_M,         /* __fixunsdfsi(v * num / den) */
	GD_C_R,         /* __fixunsdfsi(round(v * num)) */
	GD_C_RS,        /* __fixdfsi(round(v * num)) */
	GD_C_F,         /* a float the CLI hands to its own table / saturation code: no direct wire */
};
enum gd_wtype { GD_W_NONE, GD_W_U8, GD_W_U16, GD_W_I16, GD_W_U32, GD_W_I32, GD_W_ENUM };

struct gd_field {
	const char *id;         /* "section.key" exactly as the CLI looks it up; "LaserAge" = the goi_age file */
	const char *unit;       /* the unit of the UCI value (vendor comment, checked against the conversion + consumer) */
	u8 conv, wtype;
	u32 num, den;           /* GD_C_M / GD_C_R / GD_C_RS scale */
	u32 mask;               /* the wire bits the CLI actually sends */
	u16 rid;                /* the read step that feeds the wire: its gd_seq[].rid (0 = none) */
	u16 woff;               /* wire offset in the struct */
	const char *wstruct, *wfield;
	const char *note;
};
extern const struct gd_field gd_fields[];
extern const u32 gd_nfields;

/* the CLI's read order (main phase, loops expanded): 'R' read, 'C' bosa.LosThreshold (only when LosThreshold_set and
 * _clear both convert to 0), 'B' temperature_tables.VAPD_scal_ref (only when the read just before found nothing), 'X' a
 * struct store that overwrites the slot (a later missing key then has no defined value). rid identifies the CLI's read
 * step (an 'X' carries the rid of the read it follows); a gd_fields[] row names the step that feeds it by the same rid. */
struct gd_read { char kind; u16 rid; const char *key; u16 slot; };
extern const struct gd_read gd_seq[];
extern const u32 gd_nseq;

enum { GD_R_NOTRUN, GD_R_KV, GD_R_PREV, GD_R_UNDEF };
#define GD_NRES 256u
struct gd_res { u8 from; const struct gd_kv *kv; s16 prev; };

/* the keys whose presence in goi_config (ALONE) means "calibrated" to the vendor's CLI */
extern const char *const gd_cal_markers[];
extern const u32 gd_ncal_markers;

/* ---- the key table (the CLI's) ---- */
#define GD_MAX_KEYS 256
#define GD_KEYLEN 128          /* "%s.%s" of two %63 fields */
#define GD_VALLEN 64
enum gd_src { GD_SRC_NONE, GD_SRC_DEFAULT, GD_SRC_CAL, GD_SRC_BUILTIN };
struct gd_kv { char key[GD_KEYLEN]; char val[GD_VALLEN]; u8 src; bool used; };
struct gd_tab { struct gd_kv kv[GD_MAX_KEYS]; u32 n; u32 ignored_lines; };
/* parse one file with the CLI's line rules into t (a key already in t gets the later file's value) */
void gd_load(struct gd_tab *t, const char *text, u32 len, u8 src);
typedef void (*gd_ignored_fn)(void *ctx, u32 n, const char *line);
void gd_load_ex(struct gd_tab *t, const char *text, u32 len, u8 src, gd_ignored_fn ign, void *ctx);
struct gd_kv *gd_find(struct gd_tab *t, const char *key);
/* the read sequence (struct gd_res above) */
void gd_run_seq(struct gd_tab *t, struct gd_res *res);           /* res: GD_NRES entries */
const char *gd_eff_text(const struct gd_res *res, u32 i);
s32 gd_seq_index(const struct gd_field *f);

/* ---- inputs ---- */
struct gd_in {
	const char *source;            /* "env" | "file" | "rootfs" | "record" */
	const char *value;             /* the env value (NULL: no calibration in the env / not used) */
	const struct co_goi *archive;
	const char *record_why;        /* source "record", archive NULL: why the record yields nothing (plain words) */
	bool value_present;
	const char *cfg_text; u32 cfg_len;          /* goi_config when not from the value (rootfs source) */
	const char *def_text; u32 def_len; const char *def_path;     /* goi_defaults (NULL = absent) */
	const char *age_text; u32 age_len;          /* goi_age when not from the value */
	const char *tab_text[5]; u32 tab_len[5];    /* CSV tables not in the value: laser_ref, laser_ref_base, vapd_bd,
	                                               rssi1490_corr, text_corr (NULL = absent) */
	const char *proc_text; u32 proc_len;        /* /proc/driver/optic/temptable (NULL = not readable) */
	bool rx_valid; u8 rx[22];                   /* FIO_BOSA_RX_CFG_GET 0x4016cf01 answer */
	s32 rx_err;
	bool normaliser;                            /* this rootfs's bring-up (gpon / an older optic.sh) runs `omng goi_normalise --bind` before
	                                               config_apply: the document models its copy */
	bool no_legacy_tref;                        /* the board's optic CLI has no legacy V0K_Tref 1255 + Tscal_ref rewrite (the
	                                               G-010S-A, src/common/omng_board.h goi_legacy_tref false): a calibration
	                                               without measurement.V0K_Tref keeps goi_defaults' value and its own Tscal_ref */
	void (*field_extra)(strbuf *sb, const struct gd_field *f);  /* NULL in the programs; else called once per field, after
	                                               its "wire" member, to append members (each written as ',"key":value') */
	bool dcdc_old_place;
};

#define GD_NORM_MAX 6
enum gd_norm_verdict { GD_NORM_NOTHING, GD_NORM_ADD, GD_NORM_REFUSED };
struct gd_norm {
	u8 verdict;
	const char *why;               /* refusal: a stable code, never prose */
	char why_key[GD_KEYLEN];       /* the key it concerns ("" = none) — never a value */
	u32 n;
	char key[GD_NORM_MAX][32];     /* "transmit_power.P0_0" */
	char val[GD_NORM_MAX][GD_VALLEN];
};
/* cfg/def: the two files (def NULL = absent: a refusal). out (cap >= def_len + 1024) receives the overlay when the verdict
 * is GD_NORM_ADD (*out_len its length; out NULL = plan only, the overlay is still built and re-read in an internal 64 KiB
 * buffer). Not reentrant (static key tables). */
void gd_norm(const char *cfg, u32 cfg_len, const char *def, u32 def_len, struct gd_norm *p, char *out, u32 cap,
             u32 *out_len);

/* Render the whole document into out. Returns 0 (a document — it may carry errors), < 0 when out overflowed. `a` is
 * scratch for the archive parse (>= 64 KiB). */
int gd_render(const struct gd_in *in, struct arena *a, struct co_goi *g, struct gd_tab *t, strbuf *out);

/* ---- the legacy APD breakdown-table rebuild ----
 * An old calibration's temperature_tables.Tref + VAPD_bd_ref make the vendor CLI rewrite goi_table_vapd_bd.csv (its head +
 * one row) and copy VAPD_scal_ref into VAPD_scal_ref_low/_high. gd_render models it in memory — no file is written — and
 * reports it under calibration.stock_rewrites + tables.vapd_bd.rebuilt. gd_vapd_rebuilt() = the CSV text config_apply must
 * read instead of the file, valid until the next gd_render; NULL when the step did not fire (read the file as it is). */
#define GD_VAPD_TEXT_MAX (16 * 1024 + 64)
const char *gd_vapd_rebuilt(u32 *len);
bool gd_phase1_rewrites(void);

/* ---- the number parser and the CLI's conversion (exposed for the tests) ---- */
/* special: strtod's "inf" / "infinity" / "nan" (any case, after the sign) — GD_INF / GD_NAN, ok stays false (the JSON
 * "value" and the table cells treat it as "no number"); gd_convert gives it the soft-fp result */
enum { GD_FINITE = 0, GD_INF = 1, GD_NAN = 2 };
struct gd_dec { bool ok, neg, hex, trailing; u8 special; u64 mant; s32 exp; };
void gd_parse_num(const char *s, struct gd_dec *d);          /* strtod's accepted prefix (decimal, 0x integer, inf, nan) */
/* the double strtod gives the CLI for d (its 18 significant digits; ±inf / ±NaN for a special) */
double gd_value(const struct gd_dec *d);
/* the CLI's conversion of d to the 32-bit value before the wire mask; *sat = clamped by __fixuns/__fixdfsi */
bool gd_convert(const struct gd_dec *d, u8 conv, u32 num, u32 den, u32 *out, bool *sat);

#endif
