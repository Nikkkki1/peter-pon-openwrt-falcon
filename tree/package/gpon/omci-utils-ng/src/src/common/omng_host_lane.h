/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_host_lane.h — the host lane: the LAN-port configuration of the port that carries the module's link to the router (the
 * physical port of logical LAN 0). One home for the owner's choice of it and for the six values of each choice.
 * THE CHOICE: gpon.onu.host_link — auto (absent, empty or `auto`, the default) · 1g · 2g5; with gpon.onu.us_pause, the flow word
 * (below). Its readers, each through omng_host_link_parse below:
 *   config_onu  the boot's lan step programs the choice's lane on LAN port 0 (cb_pure.c cb_lanpcs_host), and every Save & Apply
 *               programs it again when the port holds another one (co_knobs.c co_knob_host_link): the one programmer of
 *               this lane;
 *   sfp_i2c     the emulated EEPROM's nominal bit rate (A0h byte 12) follows it while sfp_eeprom.default.a0_br_nominal is empty
 *               (sfp_img.c sfp_br_lane_value: 1g = the stored byte, the others 2.5G).
 * omcid does not read it: on this port its PPTP set-up keeps the six values it reads back from the driver (omcid_api_uni.c
 * pptp_config), so its port configuration equals the stored record outside max_frame_size and the driver skips the set-up: no
 * disable / re-enable of the router's lane at omcid's start or at a MIB build.
 * The U-Boot variable sgmii_mode is not read at run time (the settings migration, gpon_config_migrate row 11, carries what a
 * unit that set it showed its router, once). */
/* THE LANES (the driver's enums, drv_onu_types.h): gmux 4 = the SGMII macro; mode 15 = TBI_PHY (TBI auto-detect), 14 = TBI_MAC
 * (TBI SerDes); duplex 1 = full; flow 2 = TX, 4 = none (below); speed 5 = 2500, 4 = 1000; autoneg 3 = SERDES_ANEG (1000BASE-X
 * clause 37, the SerDes poll and its fallback to no autonegotiation after 5 tries). The driver's 2.5G <-> 1G rate hunt after 9
 * sync misses runs only at speed 2500, mode 15 and autoneg 3 (sgmii_bringup), so:
 *   auto  4 15 1 2 5 3   the hunt between 2.5G and 1G (the original firmware's lane, but for the flow word)
 *   1g    4 15 1 2 4 3   the same lane at 1000: no hunt; mode 15 keeps the swap to SGMII for a router sending SGMII pages
 *   2g5   4 14 1 2 5 3   TBI SerDes at 2500: no hunt (mode 14); the rate, presets, poll and fallback of auto at 2.5G
 * THE FLOW WORD follows gpon.onu.us_pause, the upstream pause (auto, the default, and on: 2; off: 4 = the original firmware's).
 * With 2 (and mod_onu's us_pause not off) the clause-37 page the module sends offers both pause bits, so a router that offers to
 * receive PAUSE — symmetric pause alone included — switches its own flow control on by itself; with 4 the page offers no pause.
 * The driver resolves the stored 2 against the router's page: the router's PAUSE bit -> the MAC's transmit flow control, else
 * none (the MAC never obeys a PAUSE from the router, as the original firmware never did); the MAC then sends PAUSE while the
 * packet memory's pause_1 signal is asserted (mod_onu us_pause: the thresholds). omcid keeps what it finds on this port.
 * The values are plain integer literals (no suffix): the words below are the same tokens turned into `onu lanpcs` text, so a
 * number and its word cannot disagree. */
#ifndef OMNG_HOST_LANE_H
#define OMNG_HOST_LANE_H

#include <string.h>

/* auto */
#define OMNG_HOST_LANE_GMUX   4
#define OMNG_HOST_LANE_MODE   15
#define OMNG_HOST_LANE_DUPLEX 1
#define OMNG_HOST_LANE_FLOW   2
#define OMNG_HOST_LANE_SPEED  5
#define OMNG_HOST_LANE_ANEG   3
/* 1g */
#define OMNG_HOST_LANE_1G_GMUX   4
#define OMNG_HOST_LANE_1G_MODE   15
#define OMNG_HOST_LANE_1G_DUPLEX 1
#define OMNG_HOST_LANE_1G_FLOW   2
#define OMNG_HOST_LANE_1G_SPEED  4
#define OMNG_HOST_LANE_1G_ANEG   3
/* 2g5 */
#define OMNG_HOST_LANE_2G5_GMUX   4
#define OMNG_HOST_LANE_2G5_MODE   14
#define OMNG_HOST_LANE_2G5_DUPLEX 1
#define OMNG_HOST_LANE_2G5_FLOW   2
#define OMNG_HOST_LANE_2G5_SPEED  5
#define OMNG_HOST_LANE_2G5_ANEG   3

/* the flow word with gpon.onu.us_pause off — no flow control, the original firmware's (and omcid's 0x00 lane on another port) */
#define OMNG_HOST_LANE_FLOW_NONE 4
#define OMNG_HOST_US_PAUSE_KEY "gpon.onu.us_pause"
/* the upstream pause's three values (the option's and mod_onu's parameter us_pause's words): auto (absent, empty or a word it is
 * not — the default) · on · off */
enum omng_us_pause { OMNG_USP_AUTO = 0, OMNG_USP_ON, OMNG_USP_OFF };
static inline int omng_us_pause_parse(const char *v)
{
	if (v && !strcmp(v, "on")) return OMNG_USP_ON;
	if (v && !strcmp(v, "off")) return OMNG_USP_OFF;
	return OMNG_USP_AUTO;
}
static inline const char *omng_us_pause_word(int m)
{
	return m == OMNG_USP_ON ? "on" : m == OMNG_USP_OFF ? "off" : "auto";
}

#define OMNG_HOST_LINK_KEY "gpon.onu.host_link"
enum omng_host_link { OMNG_HL_AUTO = 0, OMNG_HL_1G, OMNG_HL_2G5, OMNG_HL_N };

/* one lane: the six values, and the same values as `onu lanpcs` words (the lanpcs groups: "gmux mode", "duplex flow speed",
 * "autoneg") */
struct omng_host_lane {
	unsigned gmux, mode, duplex, flow, speed, aneg;
	const char *mux_words, *mode_words, *aneg_words;
};
#define OMNG_HOST_LANE_STR_(x) #x
#define OMNG_HOST_LANE_STR(x)  OMNG_HOST_LANE_STR_(x)
#define OMNG_HOST_LANE_ROW_F(P, F) { P##GMUX, P##MODE, P##DUPLEX, F, P##SPEED, P##ANEG, \
	OMNG_HOST_LANE_STR(P##GMUX) " " OMNG_HOST_LANE_STR(P##MODE), \
	OMNG_HOST_LANE_STR(P##DUPLEX) " " OMNG_HOST_LANE_STR(F) " " OMNG_HOST_LANE_STR(P##SPEED), \
	OMNG_HOST_LANE_STR(P##ANEG) }
#define OMNG_HOST_LANE_ROW(P) OMNG_HOST_LANE_ROW_F(P, P##FLOW)

/* the lane of a choice (an out-of-range choice: auto's); us_pause: the page asks for PAUSE (gpon.onu.us_pause not off) — the flow
 * word above */
static inline const struct omng_host_lane *omng_host_lane(int choice, int us_pause)
{
	static const struct omng_host_lane L[2][OMNG_HL_N] = {
		{
			[OMNG_HL_AUTO] = OMNG_HOST_LANE_ROW_F(OMNG_HOST_LANE_, OMNG_HOST_LANE_FLOW_NONE),
			[OMNG_HL_1G] = OMNG_HOST_LANE_ROW_F(OMNG_HOST_LANE_1G_, OMNG_HOST_LANE_FLOW_NONE),
			[OMNG_HL_2G5] = OMNG_HOST_LANE_ROW_F(OMNG_HOST_LANE_2G5_, OMNG_HOST_LANE_FLOW_NONE),
		}, {
			[OMNG_HL_AUTO] = OMNG_HOST_LANE_ROW(OMNG_HOST_LANE_),
			[OMNG_HL_1G] = OMNG_HOST_LANE_ROW(OMNG_HOST_LANE_1G_),
			[OMNG_HL_2G5] = OMNG_HOST_LANE_ROW(OMNG_HOST_LANE_2G5_),
		},
	};
	return &L[us_pause ? 1 : 0][(unsigned)choice < OMNG_HL_N ? (unsigned)choice : (unsigned)OMNG_HL_AUTO];
}

/* the option's stored word of a choice */
static inline const char *omng_host_link_word(int choice)
{
	return choice == OMNG_HL_1G ? "1g" : choice == OMNG_HL_2G5 ? "2g5" : "auto";
}

/* the option's text (its blanks already dropped by the reader) -> the choice: NULL or "" (the option absent: the default) and
 * "auto" -> OMNG_HL_AUTO, "1g", "2g5"; anything else -> -1 (the option validator refuses it; the reader logs it and takes auto).
 * The words are the option table's (gpon_keys.h: exact, lower case) */
static inline int omng_host_link_parse(const char *v)
{
	if (!v || !v[0] || !strcmp(v, "auto")) return OMNG_HL_AUTO;
	if (!strcmp(v, "1g")) return OMNG_HL_1G;
	if (!strcmp(v, "2g5")) return OMNG_HL_2G5;
	return -1;
}

#endif
