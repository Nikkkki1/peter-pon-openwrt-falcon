/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OPTIC_CAL_H
#define OPTIC_CAL_H
#include "base/base.h"

struct optic_cal_lines {
	void (*err)(const char *fmt, ...);
	void (*out)(const char *fmt, ...);
	bool calibrated;
	u32 ver[3];
	bool files;
	const char *def_text;
	u32 def_len;
	/* the board whose goi_defaults values and legacy-rewrite switch apply (src/common/omng_board.h); NULL = this
	 * unit's (omng_board_get). With def_text NULL the file is read and the board's values appended (omng_board_goi_text);
	 * a caller handing def_text hands it with them already (config_onu's step O: before the P0/P1 normaliser, so the
	 * calibration's own power targets still win). */
	const struct omng_board_row *board;
};
int optic_cal_apply_ex(int fd, const struct optic_cal_lines *l);

/* `optic config_save`: a discarded bulk FIO_GOI_TABLE_GET, then the laser table rebuilt from goi_table_laser_ref.csv is
 * written back (goi_table_set type 3) and the CSV's measured rows rewritten; goi_age is not touched. An ExtCorr
 * span outside 0..1000 does nothing and returns 0; Min > Max returns -1 before any ioctl. The exit code. */
int optic_cal_save(int fd);

void optic_cal_fmt_milli3(char *out, u32 cap, s32 raw, u32 divisor);

#endif
