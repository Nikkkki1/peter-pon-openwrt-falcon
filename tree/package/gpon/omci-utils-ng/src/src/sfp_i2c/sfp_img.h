/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_IMG_H
#define SFP_IMG_H

#include "base/base.h"

#define SFP_IMG 640                 /* data[] per instance: 0..255 page 0, 256..639 the extra pages */
#define SFP_ENC_MAX 1024            /* an encoded 640-B image is 906..909 chars; room for any name */

extern const u8 sfp_default_a0[256];
extern const u8 sfp_default_a2[384];

/* uClibc strtoul/strtol (C semantics: whitespace, sign, base 0/16 prefixes, overflow -> ULONG_MAX/LONG_MIN/MAX,
 * a leading '-' negates modulo 2^32). *end (may be NULL) = bytes consumed (0 when no digits). */
u32 sfp_strtoul(const char *s, int *end, int base);
s32 sfp_strtol(const char *s, int *end, int base);

/* "begin-base64 644 <name> " + per 45-byte chunk "@" + base64 + "@====@". Returns the length, 0 if it
 * does not fit (stock returns NULL -> "Base64 encoding error"). */
u32 sfp_encode(char *out, u32 cap, const char *name, const u8 *data, u32 len);
/* the lenient decoder. Starts after the first '@', skips one '@' before any character, '=' counts as 0
 * (and as padding at positions 3/4), and copies MIN(decoded - padding, 640) bytes to out (the caller pre-fills out
 * exactly like stock does). Returns 0 or -1 (no '@', a byte outside the alphabet, a leftover); *decoded (may be
 * NULL) receives the byte count before the 640 cap (for the S16 "truncated image" log). */
int sfp_decode(const char *str, u8 *out, u32 *decoded);

struct sfp_field { u8 minor; u16 off; u8 len; s8 pad; };
extern const struct sfp_field sfp_fields[12];
/* the A2 image's IDENTITY bytes — fields 6 equipment id, 7 vendor id, 8 GPON serial, 9 LOID, 10 LOID password (11, the
 * PLOAM password, lies inside 9) and the auth-mode byte A2[232] — copied from src into dst (both whole 640-byte A2 images);
 * true when a byte changed. ONE definition for omng unit_env's restore (ue_a2_identity_from: the stored image's fields:= the
 * backup's) and `sfp_i2c -R ident` (the LIVE EEPROM's fields:= the stored image's). */
bool sfp_a2_identity_copy(u8 *dst, const u8 *src);
/* str padded with `pad` (or truncated) to len bytes */
void sfp_field_fill(u8 *buf, const struct sfp_field *f, const char *str);
int sfp_hex_bytes(const char *hex, u8 *out, u32 max);
bool sfp_loid_has_value(const u8 *p, u32 len);   /* what stock's -g mirrored: first byte not 0x00, every byte before the NUL < 0x80 */
bool sfp_pw_has_value(const u8 *pw);
u8 sfp_pw_write_mode(const u8 *pw, u8 prev, bool *write);
u8 sfp_loid_write_mode(u32 idx, const u8 *a2, u8 prev, const u8 *pw_before, bool env_known, const u8 *env_pw,
		       const u8 **pw);
/* env nPassword in EXACTLY the anchor's form ("0x%02x" x 10, lower case, single spaces: what config_onu's anchors_persist
 * writes, and stock's -g did) -> its 10 bytes. Any other form is refused (false): it is not one the anchor's writer made. */
bool sfp_npw_canon(const char *s, u8 out[10]);
/* the GPON serial the STORED images hold — `sfp_i2c -g`'s rule (stock's), ONE copy: -g prints it
 * (sfp_i2c.c get_gpon_sn, its stderr / syslog lines around these calls), config_onu's credential-change check reads it in process
 * (the boot registers it for a blank configuration with no env anchor).
 * sfp_a2_serial(a2 = the decoded A2 image): 1 = out holds A2[233..240] as "%c%c%c%c%02X%02X%02X%02X" (not the default image's
 * 0xff x 8, the first four bytes characters); 0 = the A0 fallback applies (the default serial, or a control byte among the
 * four: *ctrl set); -1 = a byte >= 0x80 among the four (*bad = its index): -g prints nothing at all.
 * sfp_a0_serial(a0 = the decoded A0 image, a0orig = the original A0 bytes the record keeps (NULL: no record), a0v_set = sfp_eeprom's
 * a0_vendor_sn is configured): out = the A0 vendor serial A0[68..83] up to its first space — the record's when there is one,
 * none ("") when the option is set without a record (a host-facing serial never moves the GPON serial). Returns false only
 * for that last case. out >= 24 bytes. */
int sfp_a2_serial(const u8 *a2, char *out, int *bad, bool *ctrl);
bool sfp_a0_serial(const u8 *a0, const u8 *a0orig, bool a0v_set, char *out);
#define SFP_ID_SERIAL 1u           /* gpon.onu.nSerial          A2[233..240] */
#define SFP_ID_PLOAM 2u            /* gpon.onu.ploam_password   A2[191..200], mode 2 */
#define SFP_ID_LOID 4u             /* gpon.onu.omci_loid        A2[191..214], mode 1 */
#define SFP_ID_LPWD 8u             /* gpon.onu.omci_lpwd        A2[215..226], mode 1 */
#define SFP_ID_EQUIP 16u           /* gpon.onu.equipment_id     A2[512..531] */
#define SFP_ID_VENDOR 32u          /* gpon.onu.vendor_id        A2[532..535] */
#define SFP_ID_ALL 63u
u32 sfp_ident_changed(const u8 *stored, const u8 *now);
/* the mask as `config_onu host_identity` takes it: the option names joined by ',' ("nSerial,ploam_password"); "" for 0 */
void sfp_ident_names(u32 mask, char *out, u32 cap);
/* its inverse: a comma list of those names -> the mask; -1 when a name is not one of them (or the list is empty) */
int sfp_ident_parse(const char *list, u32 *mask);
/* idx 8: the 8 SN bytes for A2[233..240]. Ours copies MIN(strlen, 4) raw bytes (stock memcpy'd 4 and
 * read past a shorter string's NUL); everything else — hex pairs, the odd-length "X0" nibble, the 12-char cut — is
 * stock's. */
void sfp_sn_bytes(u8 out[8], const char *str);
/* the checksums over a 96-byte buffer: minor 0 -> [63] = sum(0..62), [95] = sum(64..94); minor 1 -> [95] = sum(0..94) */
void sfp_checksums(u8 *buf96, int minor);
#define SFP_CC_BASE 1u
#define SFP_CC_EXT 2u
#define SFP_CC_DMI 4u
u32 sfp_cc_fix(u8 *buf96, int minor, u8 old[2]);

bool sfp_thresholds_zero(const u8 *a2);       /* A2[0..39] all zero (published as thresholds_zero) */
u16 sfp_ddm_flags(const u16 thr[4][5], int warn, const u16 v[5]);

/* a unit whose STORED A2 thresholds are all zero (an S2 victim) gets the MA5671A factory table
 * back, once, at the boot load (`-d yes`, sfp_i2c.c thr_restore). The table and the identity it is restricted to: */
extern const u8 sfp_ma5671a_thresholds[40];  /* A2[0..39], SFF-8472 order (sfp_img.c: provenance, decoded values) */
/* A0 vendor name (A0[20..35]) is "HUAWEI" and part number (A0[40..55]) "MA5671A", each followed only by padding
 * (' ', NUL, 0xFF — the bytes the status file's identity strings trim). Another model, or an A0 renamed by the user,
 * is not an MA5671A for this purpose: its thresholds are never replaced. */
bool sfp_a0_is_ma5671a(const u8 *a0);

bool sfp_a2_volatile(u32 idx);
bool sfp_img_unchanged(int minor, const u8 *live, const u8 *stored);
bool sfp_img_keep_stored_volatile(int minor, u8 *img, const u8 *stored);

int sfp_fmt_temp(char *out, u32 cap, u16 raw);
int sfp_fmt_1e4(char *out, u32 cap, u32 v);
int sfp_fmt_tval(char *out, u32 cap, int q, u16 raw);

/* sfp_thr.c, NOT sfp_img.c (its dBm is float — log10 + "%.2f", sfp_flt.h — which
 * sfp_img.c's other users do not need).
 * sfp_fmt_thresholds: A2[0..39] (SFF-8472 order: temperature, Vcc, TX bias, TX power, RX power, each {high alarm, low alarm,
 * high warning, low warning}, big-endian u16) as the members of the status `thresholds` object, without the braces:
 * "temperature": { "unit": "C", "high_alarm": { "raw": R, "value": V }, "low_alarm": …, "high_warning": …, "low_warning": … },
 * "vcc" (V), "tx_bias" (mA), then "tx_power" / "rx_power" (uW) whose levels also carry "dbm" (null when raw is 0).
 * raw = the u16 word (temperature too: its value is the SIGNED reading); value = sfp_fmt_temp (2 decimals) / sfp_fmt_1e4
 * (V; mA = raw x 20 / 10000) / raw / 10 (µW, 1 decimal) — exact except temperature; dbm = sfp_fmt_dbm. Returns the length,
 * or 0 (and out = "") when it does not fit in cap. */
u32 sfp_fmt_thresholds(char *out, u32 cap, const u8 *a2);
void sfp_fmt_dbm(char *out, u32 cap, u16 raw);


enum { SFP_A0V_NAME, SFP_A0V_OUI, SFP_A0V_PN, SFP_A0V_REV, SFP_A0V_SN, SFP_A0V_DATE, SFP_A0V_N };
#define SFP_A0V_MAXLEN 16
struct sfp_a0v_field {
	const char *opt;       /* the uci option in sfp_eeprom.default */
	const char *status;    /* the key the status document (sfp_i2c.json identity) shows it under */
	u8 off, len;           /* A0h byte offset and width */
};
extern const struct sfp_a0v_field sfp_a0v_fields[SFP_A0V_N];
/* sfp_a0v_parse results: */
#define SFP_A0V_SET 0           /* out[0..len) = the bytes to write */
#define SFP_A0V_EMPTY 1         /* leave the field alone */
#define SFP_A0V_E_CHAR (-1)     /* a byte outside printable ASCII 0x20..0x7e */
#define SFP_A0V_E_LONG (-2)     /* longer than the field (trailing spaces are padding and not counted) */
#define SFP_A0V_E_SPACE (-3)    /* starts with a space (SFF-8472: left-aligned) */
#define SFP_A0V_E_OUI (-4)      /* not three hex pairs "xx:xx:xx" */
#define SFP_A0V_E_DATE (-5)     /* not YYMMDD (+ at most a 2-character lot code) */
#define SFP_A0V_E_DATE_RANGE (-6)  /* month not 01..12 or day not 01..31 */
int sfp_a0v_parse(u32 f, const char *text, u8 *out);
const char *sfp_a0v_error(int code);   /* the reason of a refusal, in English (logs) */
/* field f of an A0 image as the status shows it (NUL-terminated, cap >= 17): the ASCII fields up to their trailing padding
 * (' ', NUL, 0xFF — the daemon's json_str rule), the OUI as "XX:XX:XX". Characters outside printable ASCII are kept as
 * they are: the caller escapes. Returns the length. */
u32 sfp_a0v_render(u32 f, const u8 *a0, char *out, u32 cap);
/* Put want[f] into a0 (>= 96 bytes) for every field f in `mask` (bit f); when any byte changed, recompute CC_BASE (A0[63])
 * and CC_EXT (A0[95]). Returns the mask of fields whose bytes changed (0 = a0 untouched, checksums included). */
u32 sfp_a0v_apply(u8 *a0, u8 want[SFP_A0V_N][SFP_A0V_MAXLEN], u32 mask);
/* The original-values record (/etc/omci-ng/sfp_a0_original): "sfp_a0_original 1\n" + A0[0..95] as 192 lower-case hex
 * digits + "\n". Format writes it (out >= SFP_A0V_REC_LEN + 1 bytes, NUL-terminated), parse reads it back (true = valid). */
#define SFP_A0V_REC_LEN (18 + 192 + 1)
#define SFP_A0V_RECORD "/etc/omci-ng/sfp_a0_original"     /* the record's path (sfp_i2c.c writes it; -g's rule reads it) */
u32 sfp_a0v_rec_format(char *out, const u8 *a0_96);
bool sfp_a0v_rec_parse(const char *text, u32 n, u8 *a0_96);

#define SFP_BR_OFF 12
#define SFP_BR_25G 25                 /* 2500 MBd: a 2.5G-capable lane */
enum { SFP_BR_SRC_LANE, SFP_BR_SRC_FACTORY, SFP_BR_SRC_OVERRIDE, SFP_BR_SRC_INVALID };
/* the option's text: NULL / "" -> LANE; "factory" -> FACTORY (byte 12 never touched); 1-3 decimal digits whose value is
 * 1..255 -> OVERRIDE with *value; anything else -> INVALID (the caller logs it and follows the lane) */
#define SFP_BR_MIN 1u
#define SFP_BR_MAX 255u
int sfp_br_parse(const char *text, u8 *value);
/* the byte the router lane of a gpon.onu.host_link choice (an enum omng_host_link, src/common/omng_host_lane.h) advertises:
 * auto (the lane that hunts between 2.5G and 1G, starting at 2.5G) and 2g5 -> 25; 1g -> `factory` (the stored byte: the module's
 * own 1G value, 12 on both MA5671A units) */
u8 sfp_br_lane_value(int host_link, u8 factory);
/* the byte for (src, ovr, lane) over the stored base A0[0..63]: OVERRIDE -> ovr; FACTORY -> base[12]; LANE (and INVALID,
 * which the caller logs) -> sfp_br_lane_value(lane, base[12]) */
u8 sfp_br_want(int src, u8 ovr, int lane, const u8 *base);
const char *sfp_br_why(int src, int host_link); /* log text: "for the 2.5G host lane" / "back to the factory value" / … */
const char *sfp_br_src_text(int src);          /* "lane" / "factory" / "override" — the status `source` */
/* Put value into a0[12] (a0 >= 64 bytes). Nothing when a0[12] already holds it. Otherwise a0[12] = value and CC_BASE: base[63] when a0[0..62] now equal base[0..62]
 * (back to the stored bytes exactly), else sum(a0[0..62]). base = A0[0..63] as stored. Returns whether a0 changed. */
bool sfp_br_put(u8 *a0, u8 value, const u8 *base);
/* The A0 image a SAVE stores, from the live one (img >= 64 bytes): when img[12] differs from the stored base[12], byte 12
 * goes back to base[12] and CC_BASE to base[63] if img[0..62] then equal base[0..62], else to img[63] adjusted by the
 * byte-12 difference (a checksum valid over the live bytes stays valid over the stored ones). Returns whether img changed. */
bool sfp_br_store_view(u8 *img, const u8 *base);
/* The per-boot run record (/var/run/omci-ng/sfp_i2c.br, tmpfs), written by `-d yes` and by the daemon on SIGHUP:
 * "sfp_i2c_br 1 <boot_id> <applied 0|1> <src> <value> <host_link 0..2|-1> <base: A0[0..63] as 128 hex digits>\n" (host_link -1: not
 * the source — an override or `factory`).
 * applied = the live byte 12 differs from the stored one because of this rule (the saves then use sfp_br_store_view). */
struct sfp_br { bool applied; int src; u8 value; int lane; u8 base[64]; };
#define SFP_BR_REC_MAX 256
u32 sfp_br_rec_format(char *out, u32 cap, const char *boot_id, const struct sfp_br *b);
bool sfp_br_rec_parse(const char *text, u32 n, const char *boot_id, struct sfp_br *b);

#define SFP_EO_OFF 93
#define SFP_EO_EXT 64                  /* the CC_EXT span A0[64..95] the run record keeps */
enum { SFP_EO_SRC_FACTORY, SFP_EO_SRC_OVERRIDE, SFP_EO_SRC_INVALID };
/* the option's text: NULL / "" / "factory" -> FACTORY; 1-3 decimal digits 0..255, or "0x" and 1-2 hex digits -> OVERRIDE with
 * *value; anything else -> INVALID (the caller logs it and serves the stored byte) */
int sfp_eo_parse(const char *text, u8 *value);
/* Put value into a0[93] (a0 >= 96 bytes). Nothing when a0[93] already holds it. Otherwise a0[93] = value and CC_EXT: ext[31] when
 * a0[64..94] now equal ext[0..30] (back to the stored bytes exactly), else sum(a0[64..94]). ext = A0[64..95] as stored. Returns
 * whether a0 changed. */
bool sfp_eo_put(u8 *a0, u8 value, const u8 *ext);
/* The A0 image a SAVE stores, from the live one (img >= 96 bytes): byte 93 back to ext[29], CC_EXT to ext[31] when img[64..94] then
 * equal ext[0..30], else img[95] adjusted by the byte-93 difference. Returns whether img changed. */
bool sfp_eo_store_view(u8 *img, const u8 *ext);
const char *sfp_eo_src_text(int src);           /* "factory" / "override" — the status `source` */
/* The per-boot run record (/var/run/omci-ng/sfp_i2c.eo, tmpfs), written by `-d yes` and by the daemon on SIGHUP:
 * "sfp_i2c_eo 1 <boot_id> <applied 0|1> <src> <value> <ext: A0[64..95] as 64 hex digits>\n" (sfp_br's record, for byte 93) */
struct sfp_eo { bool applied; int src; u8 value; u8 ext[32]; };
u32 sfp_eo_rec_format(char *out, u32 cap, const char *boot_id, const struct sfp_eo *e);
bool sfp_eo_rec_parse(const char *text, u32 n, const char *boot_id, struct sfp_eo *e);

#define SFP_WP_SDK_END 128u                     /* the SDK set covers 0..127 of both minors */
#define SFP_WP_SDK_110_MASK 0x87u               /* A2h 110: TX_DISABLE state, TX_FAULT state, RX_LOS state, Data_Ready_Bar */
void sfp_wp_sdk(int minor, u8 wp[256]);         /* the SDK set of minor 0 (A0h) / 1 (A2h); 128..255 = 0 */
bool sfp_wp_has_sdk(int minor, const u8 *wp);   /* wp[0..127] == the SDK set's (128..255 not looked at) */
bool sfp_wp_index(u32 index, int *minor, u32 *start);
/* wp[] as a JSON array of runs of equal non-zero bytes: [{ "from": a, "to": b, "mask": m }, ...] — at most SFP_WP_RUNS_MAX runs,
 * *more = true when runs were left out. Returns the length (no NUL counted), 0 if it did not fit. */
#define SFP_WP_RUNS_MAX 16u
u32 sfp_wp_runs_fmt(char *out, u32 cap, const u8 wp[256], bool *more);

#define SFP_SNAP_VAR "sfp_snapshot"
#define SFP_SNAP_BIN 396u
#define SFP_SNAP_CRC_OFF 392u
#define SFP_SNAP_B64 528u
u8 sfp_snap_bin(u8 banks, const u8 *a0, const u8 *a2, u8 *bin);
void sfp_snap_seal(u8 *bin, u32 crc);
void sfp_snap_b64(const u8 *bin, char *out);

#endif
