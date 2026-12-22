/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef _drv_onu_ploam_pl_h
#define _drv_onu_ploam_pl_h

#define PLOAM_PL_NO_CALL	(-1)

/* Upstream_Overhead in O2. flags: the message's flags byte (byte 9); prev: the context's level before the message; moved: B51's
   sn_pl_moved (the discovery stepping chose the optic's level) */
static inline int ploam_pl_upstream_overhead(const bool keep0, const uint8_t flags, const uint8_t prev, const bool moved,
					     uint8_t *level)
{
	uint8_t pl = 0;

	switch (flags & PLOAM_POWER_LEVEL_MODE_MASK) {
	case PLOAM_POWER_LEVEL_MODE_NORMAL:
		break;
	case PLOAM_POWER_LEVEL_MODE_NORMAL_3DB:
		pl = 1;
		break;
	case PLOAM_POWER_LEVEL_MODE_NORMAL_6DB:
		pl = 2;
		break;
	case PLOAM_POWER_LEVEL_MODE_NORMAL_RES:
		break;
	}
	if (keep0)
		pl = 0;
	*level = pl;
	if (pl != 0)
		return pl;
	if (prev != 0 || moved)
		return 0;
	return PLOAM_PL_NO_CALL;
}

/* Change_Power_Level in O4 / O5. ctrl: the message's byte 2; prev: the context's level */
static inline int ploam_pl_change_power_level(const bool keep0, const uint8_t ctrl, const uint8_t prev, uint8_t *level)
{
	uint8_t pl = prev;

	if (ctrl == PLOAM_CPL_INCREASE) {
		if (pl > 0)
			pl--;		/* less attenuation */
	} else if (ctrl == PLOAM_CPL_DECREASE) {
		if (pl < 2)
			pl++;		/* more attenuation */
	} else {
		*level = prev;
		return PLOAM_PL_NO_CALL;
	}
	if (keep0) {
		*level = 0;
		return prev != 0 ? 0 : PLOAM_PL_NO_CALL;
	}
	*level = pl;
	return pl;
}

/* the switch turned on: ctx_level the context's level, in_force mod_optic's (optic_powerlevel_get; 0 when it could not be read).
   Level 0 is given once, only where a non-zero level is in force or reported */
static inline int ploam_pl_keep0_on(const uint8_t ctx_level, const uint8_t in_force, uint8_t *level)
{
	*level = 0;
	return (ctx_level != 0 || in_force != 0) ? 0 : PLOAM_PL_NO_CALL;
}

#endif
