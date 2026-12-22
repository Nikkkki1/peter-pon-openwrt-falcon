/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_board_gen.h — generated: each board's bring-up values. Do not edit. */
#ifndef OMNG_BOARD_GEN_H
#define OMNG_BOARD_GEN_H

static const struct omng_board_pin BOARD_PINS_sps[] = {
	{ NULL, NULL, NULL },
};
static const struct omng_board_goi BOARD_GOI_sps[] = {
	{ NULL, NULL, NULL },
};
static const struct omng_board_env BOARD_ENV_sps[] = {
	{ NULL, NULL },
};
static const struct omng_board_pin BOARD_PINS_tw[] = {
	{ "tx_fault", "45", NULL },
};
static const struct omng_board_goi BOARD_GOI_tw[] = {
	{ "global", "TransmitLevelCheckInterval", "1000" },
	{ "global", "RogueAlarm_Threshold_P0", "20" },
	{ "global", "RogueAlarm_Threshold_P1", "120" },
	{ "dcdc_apd", "VAPD_enable", "1" },
	{ "dcdc_apd", "VAPD_offset", "3.0" },
	{ "dcdc_apd", "VAPD_ext_inductivity", "12" },
	{ "dcdc_apd", "VAPD_ext_supply", "3.30" },
	{ "dcdc_apd", "VAPD_efficiency", "50" },
	{ "dcdc_apd", "VAPD_current_limit", "2.00" },
};
static const struct omng_board_env BOARD_ENV_tw[] = {
	{ NULL, NULL },
};
static const struct omng_board_pin BOARD_PINS_cig[] = {
	{ "tx_fault", "2", NULL },
	{ "mod_def", "32", "ASC_TX" },
};
static const struct omng_board_goi BOARD_GOI_cig[] = {
	{ "global", "Temp_IntCorr_AlarmYellow_Set", "390" },
	{ "global", "Temp_IntCorr_AlarmYellow_Clear", "370" },
	{ "global", "Temp_IntCorr_AlarmRed_Set", "420" },
	{ "global", "Temp_IntCorr_AlarmRed_Clear", "400" },
	{ "ranges", "TableTemp_ExtCorr_Min", "200" },
	{ "ranges", "TableTemp_ExtNom_Min", "177" },
	{ "ranges", "TableTemp_IntCorr_Min", "200" },
	{ "ranges", "TableTemp_IntNom_Min", "177" },
	{ "transmit_power", "P0_0", "180" },
	{ "transmit_power", "P1_0", "3820" },
	{ "measurement", "Tscal_ref", "0.550" },
	{ "measurement", "Tbosa_source", "0" },
	{ "measurement", "V0K_Tref", "1200" },
	{ "bosa", "LoopMode", "2" },
};
static const struct omng_board_env BOARD_ENV_cig[] = {
	{ "addmisc", "setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype}  vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M ${mtdparts} quiet" },
};

static const struct omng_board_row BOARDS[] = {
	{ "sps", "Source Photonics SPS-34-24T-HP-TDFO", { "2011.12-lantiq-gpon-1.2.24" }, 1, { "01e9bd915148c8f4ad80f7dffc63b5c4421e9f26da37cc123b20b87433c2e193" }, 1,
	  BOARD_PINS_sps, 0, false, "1", false, BOARD_GOI_sps, 0, true, false,
	  NULL, 0u, 0u, 0u, NULL,
	  { 0 }, 0, false, false, BOARD_ENV_sps, 0 },
	{ "tw", "T&W TW2362H-CDEL", { "2011.12-lantiq-gpon-1.2.16-svn24575", "2011.12-lantiq-gpon-1.2.16-gDCC7715" }, 2, { "7be053bff786651ca160285bd275fbb93a19a937d0137d715b2365172b37bb1e", "e7abc5af0c769c7a5f94fc54467b8c44c9a704b1b6c7390e113a5eee9cc89582", "60102688269c84da4e1a0d890f131ea533d5fb4aca0f29c6a7c26243508f556d" }, 3,
	  BOARD_PINS_tw, 1, false, "1", false, BOARD_GOI_tw, 9, true, false,
	  "SECTION_EGIS", 65536u, 8192u, 8328u, "egis",
	  { 5u, 6u }, 2, true, true, BOARD_ENV_tw, 0 },
	{ "cig", "CIG (Nokia G-010S-A)", { "2015.04-lantiq-gpon-1.3.6.1" }, 1, { "c6c461ede9f5d9f3fd8117452a0e9c97e01bb29be40a9e4a2df4e9d39216a837" }, 1,
	  BOARD_PINS_cig, 2, true, "3", true, BOARD_GOI_cig, 14, false, true,
	  NULL, 0u, 0u, 0u, NULL,
	  { 0 }, 0, false, false, BOARD_ENV_cig, 1 },
};
#define NBOARDS (sizeof BOARDS / sizeof BOARDS[0])

#endif
