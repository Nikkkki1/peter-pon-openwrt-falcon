/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SID_H
#define SID_H

#include "base/base.h"
#include "str/str.h"
#include "mtd/mtd.h"

#define SID_TOOL    "stick_id"
#define SID_VERSION "omci-utils-ng stick_id 1.1"

#define SID_MAX_MODELS 4
#define SID_MAX_SHA    4
#define SID_MAX_MAPS   4
#define SID_MAX_PARTS  16
#define SID_MAX_KEYS   4
#define SID_MAX_ENV    512u            /* env entries looked at (a U-Boot env holds ~90) */
#define SID_MAX_ERRS   12u
#define SID_JSON_CAP   (16u << 10)

/* ---- the reference rows (sticks_gen.h fills them) ---- */
struct sid_board_row {
	const char *id, *name, *release;
	const char *models[SID_MAX_MODELS];
	const char *model_eeprom[SID_MAX_MODELS];   /* chip | emulated | unknown (consistent with either) */
	const char *model_vendor[SID_MAX_MODELS];   /* the maker's vendor id (kb.json), NULL = none known */
	const char *model_oui[SID_MAX_MODELS];      /* the model's factory MAC prefix "XX:XX:XX" (its maker's registry prefix), NULL none */
	u32 nmodels;
	/* the board's factory record (NULL = none): the partition's NAME, its size and where its MAC lies. The record holds a
	 * big-endian CRC-32 (zlib's) of bytes 4..size-1 at +0; only a record whose CRC holds is read, and only its MAC's prefix */
	const char *frec_part;
	u32 frec_size, frec_mac;
	const char *sha[SID_MAX_SHA];
	u32 nsha;
	u16 maps[SID_MAX_MAPS][SID_MAX_PARTS];   /* partition sizes in KiB, U-Boot's mtdparts order */
	u8 nparts[SID_MAX_MAPS];
	u32 nmaps;
	u16 conv_map[SID_MAX_PARTS];
	u8 nconv_parts;
	const char *conv_key[SID_MAX_KEYS], *conv_val[SID_MAX_KEYS];
	u32 nconv_env;
	const char *conv_text;
};
enum { SID_MK_KEY_VENDOR, SID_MK_KEY_PREFIX_VERSION, SID_MK_ANY_KEY, SID_MK_KEY_VALUE_PREFIX };
struct sid_mark_row {
	const char *id, *vendor;
	int kind;
	const char *key;                       /* KEY_VENDOR: the key · KEY_PREFIX_VERSION: the key prefix (+ digits) */
	const char *marker;                    /* KEY_PREFIX_VERSION: the text before V<digits>R<digits> in the value ·
						* KEY_VALUE_PREFIX: what the key's value starts with */
	const char *keys[SID_MAX_KEYS];        /* ANY_KEY */
	u32 nkeys;
	const char *without;                   /* the mark counts only when this key is ABSENT (NULL = no condition) */
	const char *text;
};
struct sid_preboot_row { const char *id, *value; };
struct sid_oui_row { const char *oui, *vendor, *name; };
struct sid_vendor_row { const char *id, *name, *aka; };

/* ---- inputs ---- */
struct sid_kv {                        /* one env entry: name and value, NOT NUL-terminated (lengths) */
	const char *k, *v;
	u32 kl, vl;
};
struct sid_in {
	/* S1: the U-Boot partition, already reduced by the caller (uboot_inspect's core): sha256 of the whole partition */
	bool uboot_read;
	u8 uboot_sha256[32];
	u32 uboot_bytes;
	const char *uboot_release;         /* "2011.12-lantiq-gpon-1.2.24" (NUL-terminated) or NULL */
	const char *uboot_dev;             /* the device read (NUL-terminated) or NULL */
	/* S2 */
	const char *cmdline;               /* /proc/cmdline text (may be NULL) */
	u32 cmdline_len;
	/* S4: the env */
	bool env_readable;
	const struct sid_kv *env;
	u32 nenv;
	bool env_cut;                      /* more than SID_MAX_ENV entries */
	/* mod_sfp_i2c's view */
	const char *sfp_stats;             /* /proc/driver/sfp_i2c/stats (may be NULL) */
	u32 sfp_stats_len;
	const u8 *chip_a0;                 /* /proc/driver/sfp_i2c/chip_a0: the A0h bytes the census read at 0x50 (may be NULL) */
	u32 chip_a0_len;
	/* S5: a board's factory record, the whole partition (sid_frec_parts names the ones to look for); NULL = not read */
	const char *frec_part;             /* the partition's name it was read from (NUL-terminated) */
	const u8 *frec;
	u32 frec_len;
	const char *errs[SID_MAX_ERRS];    /* the caller's error codes (static strings) */
	u32 nerrs;
};

/* ---- the verdicts ---- */
struct sid_mtdpart { u32 size_k; bool rest; };
struct sid_out {
	/* board */
	const char *board_verdict;         /* certain | converted_layout | likely | unknown | conflicting */
	int board_row;                     /* the row the verdict names, -1 none */
	int uboot_row, map_row;            /* the row S1 / S2 matched, -1 none */
	bool converted;                    /* S1's row, with the flash map and the env values of that row's conversion
					    * (map_row is then S1's row: the map is its converted layout, never another board's) */
	bool conv_map;                     /* S2's map is exactly S1's row's converted map (env values or not) */
	bool uboot_known;                  /* S1 measured (the partition was read) */
	const char *map_source;            /* "uboot" (mtdparts= on the cmdline) | "none" */
	struct sid_mtdpart parts[SID_MAX_PARTS];
	u32 nparts;
	const char *mtdparts;              /* the mtdparts= value (points into cmdline) */
	u32 mtdparts_len;
	const char *model;                 /* the model to call this unit by (a row's models[] entry), NULL none */
	const char *model_basis;           /* maker (it fits, and its vendor is the maker's) | factory_oui (it fits, and its factory MAC
	                                    * prefix is the one in the board's factory record) | eeprom (the only fit) | NULL */
	const char *frec_state;            /* the board's factory record: read (its CRC holds) | crc_bad | wrong_size | not_read;
	                                    * NULL = the board names none */
	char factory_oui[9];               /* that record's MAC prefix "XX:XX:XX" ("" = none): a registry prefix, never the unit's part */
	/* eeprom */
	const char *eeprom_verdict;        /* chip | emulated | undecided | not_measured */
	const char *eeprom_basis;          /* census | none */
	const char *census[2];             /* free | occupied | unknown, NULL = no census (0x50, 0x51) */
	s32 chip_valid;                    /* the census's A0h bytes: 1 = module data (the SFF-8472 identifier 03h 04h), 0 = not, -1 none read */
	s32 chip_cc_ok;                    /* the same bytes: 1 = both checksums right (CC_BASE, CC_EXT), 0 = not, -1 none read — its own fact:
	                                    * a chip with module data and a wrong checksum (a write cut short) is still the chip */
	s32 chip_br, chip_diag, chip_compl;
	u32 contention[2];                 /* the engine's collision guard (A0h, A2h) */
	/* safety */
	const char *safety;                /* collision | ok | unknown */
	/* maker */
	const char *maker_verdict;         /* factory | probably | conflicting | unknown */
	const char *maker_vendor;          /* the vendor id of the verdict (factory/probably), else NULL */
	u32 mark_hit[8];                   /* SID_MARKS index -> 1 when it matched */
	const char *gserial_code;          /* the gSerial vendor code when readable (4 printable alnum), points into a static */
	char gserial_code_buf[5];
	bool gserial_odd;                  /* gSerial present with a readable code that is not the mark's vendor */
	/* user_set (shown, never deciding) */
	char nserial_code[5];              /* "" = absent / unreadable */
	char oui[9];                       /* "XX:XX:XX" or "" */
	const char *preboot_class;
	int nswlog;                        /* swlog_N keys seen */
	char swlog_version[24];            /* the first matching swlog's source version (V…R…C…S…), "" none */
	/* the EEPROM text from the env's stored A0h image (sfp_a0_low_128; NULL = absent / undecodable) */
	char eeprom_vendor[17], eeprom_pn[17];
	bool eeprom_text;
	/* the six vendor fields the chip presents to the router (A0h of the census's read at 0x50:
	 * vendor 20-35, OUI 37-39, part number 40-55, revision 56-59, serial 68-83, date code 84-91), on a chip board only (eeprom
	 * verdict chip); USER-class like the env's text: shown, never weighed. The serial is personal like the emulated one
	 * (sfp_i2c identity.vendor_sn): the schema classes it so, and the stripper drops it from every report made without consent */
	char chip_vendor[17], chip_pn[17], chip_oui[17], chip_rev[17], chip_sn[17], chip_date[17];
	bool chip_text;
	const char *errs[SID_MAX_ERRS];
	u32 nerrs;
};

/* record an error code once (static string) */
void sid_error(struct sid_out *o, const char *code);
/* the value of key k (NULL when absent); *vl its length */
const char *sid_env_get(const struct sid_in *in, const char *k, u32 *vl);
/* mtdparts=<id>:<part>,<part>… from a /proc/cmdline text: the partition sizes (KiB; '-' = the rest). Returns the number
 * of partitions (0 = no mtdparts= or unparsable), *val / *vlen the value after "mtdparts=". */
u32 sid_mtdparts(const char *cmdline, u32 len, struct sid_mtdpart *parts, u32 cap, const char **val, u32 *vlen);
/* the factory-record partition names the board table holds (at most cap, no repeats); the reader reads the first that
 * /proc/mtd lists */
u32 sid_frec_parts(const char **names, u32 cap);
/* run the three verdicts and the safety line */
void sid_eval(const struct sid_in *in, struct sid_out *o);

struct sid_cost { u32 cost_ms; s32 pid; u32 uptime_s, updated_s; };
/* the omci-ng/1 document (tool stick_id) */
void sid_render_json(const struct sid_in *in, const struct sid_out *o, const struct sid_cost *c, strbuf *sb);
/* the human summary: DIAGNOSTIC values only (no EEPROM text, no nSerial vendor, no image names) — pon_watch's BUILD section
 * stores it as printed */
void sid_render_text(const struct sid_in *in, const struct sid_out *o, strbuf *sb);

#endif
