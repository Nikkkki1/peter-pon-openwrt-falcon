/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_BOARD_H
#define OMNG_BOARD_H

#include "base/base.h"

struct omng_board_pin { const char *name, *pin, *restriction; };       /* an sfp_pins section the board adds */
struct omng_board_goi { const char *section, *key, *value; };          /* a goi_defaults value of the board */
struct omng_board_env { const char *name, *value; };                   /* a boot loader setting the board itself ships */
struct omng_board_row {
	const char *id, *name;
	const char *release[2];
	u32 nrelease;
	const char *sha[4];
	u32 nsha;
	const struct omng_board_pin *pins;   /* the sfp_pins names this board has beyond tx_disable / los (an sfp_pins section of
					      * the same name wins) */
	u32 npins;
	bool asc0_pin_mode;                  /* the bring-up selects mod_onu's ASC0 pad state onu_asc0_pin_cfg_set 1 + asc0 */
	const char *asc0_off;                /* the env asc0 value that turns the console off ("1"; "3" on the G-010S-A) */
	bool asc0_bit0;                      /* this board's U-Boot reads asc0 as a number: the console is on while bit 0 is clear
					      * (omng_board_console_on) */
	const struct omng_board_goi *goi;    /* goi_defaults values of the board: a key goi_config holds still wins */
	u32 ngoi;
	bool goi_legacy_tref;                /* the calibration loader's legacy V0K_Tref 1255 + Tscal_ref rewrite runs */
	bool env_next_active;
	const char *cal_part;
	u32 cal_size, cal_store, cal_file;
	const char *cal_dir;
	u16 no_pads[8];
	u32 nno_pads;
	bool goi_dcdc_old_place;
	bool env_a0;
	const struct omng_board_env *stock_env;
	u32 nstock_env;
};

/* the row of the boards the image treats as before (pins from sfp_pins alone, asc0_off "1", no goi values, the rewrite on) */
const struct omng_board_row *omng_board_default(void);
/* a row by id (NULL: none) */
const struct omng_board_row *omng_board_by_id(const char *id);

/* PURE: the board from its evidence. sha: the partition's sha256 (NULL = not read) · part/plen: its bytes (NULL = not read)
 * · ver: the env's `ver` (NULL = absent; read only when part is NULL). Returns the row, or NULL when nothing matches;
 * *basis (may be NULL) = "uboot_sha256" | "uboot_release" | "env_ver" | "none". */
const struct omng_board_row *omng_board_match(const u8 *sha, const u8 *part, u32 plen, const char *ver, const char **basis);

/* SYSTEM: this unit's row — the default row when nothing matches (never NULL). env_ver: the caller's env reader for `ver`
 * (NULL = none; called only when the U-Boot partition is unreadable). *basis as above. */
typedef bool (*omng_board_env_fn)(const char *name, char *out, size_t cap);
const struct omng_board_row *omng_board_get(omng_board_env_fn env_ver, const char **basis);

int omng_board_console(const struct omng_board_row *b, const char *v);
bool omng_board_console_on(const struct omng_board_row *b, const char *v);
u32 omng_board_asc0_mode(const struct omng_board_row *b, const char *v);

bool omng_board_stock_env(const struct omng_board_row *b, const char *name, const char *v);

/* PURE: the goi_defaults text a calibration reader uses on board b — def byte for byte, then (when b has goi values) ONE
 * appended block per section holding the board's values: the vendor loader reads goi_defaults' "section.key" with the later
 * line winning (gd.h gd_load), and goi_config after it, so a key the unit's calibration holds still wins. out (cap >= len +
 * 2048) receives it; returns its length, 0 when b adds nothing (read def as it is) or it does not fit. */
u32 omng_board_goi_text(const struct omng_board_row *b, const char *def, u32 len, char *out, u32 cap);

bool omng_board_has_pad(const struct omng_board_row *b, u32 pin);

long omng_board_cal_read(const struct omng_board_row *b, u8 *buf, u32 cap, char *dev, size_t devcap);

#endif
