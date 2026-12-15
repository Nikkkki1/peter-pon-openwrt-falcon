/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_selfdesc_tbl.c — generated: what the self-description entities (G.988 9.12.9 Managed entity, 9.12.10 Attribute)
 * answer about each class this daemon implements beyond its class model: the name it answers in the Managed entity's Name
 * attribute (the class's wire_name, at most 25 bytes, as the ONU this module replaces answers it), its access, support
 * and alarm list; per ENUM attribute its code points. Do not edit. */
#include "omcid_selfdesc.h"

static const u8 sd_al_5[] = { 0, 1, 2, 3, 4 };
static const u16 sd_cp_5_1[] = { 0, 22, 23, 24, 47, 48, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37 };
static const u16 sd_cp_5_2[] = { 0, 22, 23, 24, 47, 48, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37 };
static const u16 sd_cp_5_7[] = { 0, 1, 2, 3 };
static const struct omcid_sd_cp sd_cps_5[] = { { 1, 16, sd_cp_5_1 }, { 2, 16, sd_cp_5_2 }, { 7, 4, sd_cp_5_7 } };
static const u8 sd_al_6[] = { 0, 1, 2, 3, 4, 5 };
static const u16 sd_cp_6_1[] = { 22, 23, 24, 47, 48, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37 };
static const u16 sd_cp_6_8[] = { 0, 1, 2 };
static const struct omcid_sd_cp sd_cps_6[] = { { 1, 15, sd_cp_6_1 }, { 8, 3, sd_cp_6_8 } };
static const u8 sd_al_11[] = { 0 };
static const u16 sd_cp_11_1[] = { 0, 22, 23, 24, 47, 243, 244, 245, 246, 247, 248, 249 };
static const u16 sd_cp_11_2[] = { 0, 22, 23, 24, 47, 243, 244, 245, 246, 247, 248, 249 };
static const u16 sd_cp_11_3[] = { 0, 1, 2, 3, 4, 16, 17, 18, 19, 20, 32, 48 };
static const u16 sd_cp_11_4[] = { 0, 3 };
static const u16 sd_cp_11_7[] = { 0, 1, 2, 3, 17, 18, 19 };
static const u16 sd_cp_11_9[] = { 0, 1 };
static const u16 sd_cp_11_11[] = { 0, 1, 2 };
static const struct omcid_sd_cp sd_cps_11[] = { { 1, 12, sd_cp_11_1 }, { 2, 12, sd_cp_11_2 }, { 3, 12, sd_cp_11_3 }, { 4, 2, sd_cp_11_4 }, { 7, 7, sd_cp_11_7 }, { 9, 2, sd_cp_11_9 }, { 11, 3, sd_cp_11_11 } };
static const u16 sd_cp_47_3[] = { 1, 3, 4, 5, 6, 11, 255 };
static const struct omcid_sd_cp sd_cps_47[] = { { 3, 7, sd_cp_47_3 } };
static const u16 sd_cp_48_2[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static const struct omcid_sd_cp sd_cps_48[] = { { 2, 8, sd_cp_48_2 } };
static const u16 sd_cp_53_5[] = { 0, 1, 2, 3, 4, 255 };
static const struct omcid_sd_cp sd_cps_53[] = { { 5, 6, sd_cp_53_5 } };
static const u16 sd_cp_78_1[] = { 0, 1, 2 };
static const u16 sd_cp_78_3[] = { 0, 1 };
static const u16 sd_cp_78_4[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const struct omcid_sd_cp sd_cps_78[] = { { 1, 3, sd_cp_78_1 }, { 3, 2, sd_cp_78_3 }, { 4, 12, sd_cp_78_4 } };
static const u16 sd_cp_84_2[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31, 32, 33 };
static const struct omcid_sd_cp sd_cps_84[] = { { 2, 34, sd_cp_84_2 } };
static const u16 sd_cp_130_10[] = { 0, 1 };
static const u16 sd_cp_130_13[] = { 0, 1, 2, 3, 4, 5, 6 };
static const struct omcid_sd_cp sd_cps_130[] = { { 10, 2, sd_cp_130_10 }, { 13, 7, sd_cp_130_13 } };
static const u16 sd_cp_158_1[] = { 0 };
static const struct omcid_sd_cp sd_cps_158[] = { { 1, 1, sd_cp_158_1 } };
static const u8 sd_al_160[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
static const u16 sd_cp_171_1[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
static const u16 sd_cp_171_5[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
static const struct omcid_sd_cp sd_cps_171[] = { { 1, 11, sd_cp_171_1 }, { 5, 9, sd_cp_171_5 } };
static const u8 sd_al_256[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
static const u16 sd_cp_256_4[] = { 0, 1, 2 };
static const u16 sd_cp_256_12[] = { 0, 1, 2, 3, 4 };
static const struct omcid_sd_cp sd_cps_256[] = { { 4, 3, sd_cp_256_4 }, { 12, 5, sd_cp_256_12 } };
static const u16 sd_cp_257_2[] = { 128, 129, 130, 131, 132, 133, 134, 150, 160, 161, 162, 163, 164, 176, 177, 178, 179, 180 };
static const u16 sd_cp_257_4[] = { 1 };
static const u16 sd_cp_257_5[] = { 1 };
static const u16 sd_cp_257_8[] = { 1 };
static const struct omcid_sd_cp sd_cps_257[] = { { 2, 18, sd_cp_257_2 }, { 4, 1, sd_cp_257_4 }, { 5, 1, sd_cp_257_5 }, { 8, 1, sd_cp_257_8 } };
static const u16 sd_cp_262_2[] = { 1 };
static const u16 sd_cp_262_3[] = { 0, 1, 2 };
static const struct omcid_sd_cp sd_cps_262[] = { { 2, 1, sd_cp_262_2 }, { 3, 3, sd_cp_262_3 } };
static const u8 sd_al_263[] = { 1, 3, 5 };
static const u16 sd_cp_263_4[] = { 0, 1, 2, 3, 4 };
static const struct omcid_sd_cp sd_cps_263[] = { { 4, 5, sd_cp_263_4 } };
static const u8 sd_al_266[] = { 0 };
static const u16 sd_cp_266_2[] = { 1, 5, 6 };
static const u16 sd_cp_266_8[] = { 0, 1 };
static const struct omcid_sd_cp sd_cps_266[] = { { 2, 3, sd_cp_266_2 }, { 8, 2, sd_cp_266_8 } };
static const u8 sd_al_268[] = { 5 };
static const u16 sd_cp_268_3[] = { 1, 2, 3 };
static const struct omcid_sd_cp sd_cps_268[] = { { 3, 3, sd_cp_268_3 } };
static const u8 sd_al_277[] = { 0 };
static const u16 sd_cp_277_16[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static const struct omcid_sd_cp sd_cps_277[] = { { 16, 8, sd_cp_277_16 } };
static const u16 sd_cp_278_3[] = { 0, 1, 2 };
static const struct omcid_sd_cp sd_cps_278[] = { { 3, 3, sd_cp_278_3 } };
static const u16 sd_cp_280_5[] = { 0, 1 };
static const u16 sd_cp_280_6[] = { 0, 2, 3, 4, 5, 6, 7 };
static const u16 sd_cp_280_7[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static const u16 sd_cp_280_8[] = { 0, 1, 2 };
static const struct omcid_sd_cp sd_cps_280[] = { { 5, 2, sd_cp_280_5 }, { 6, 7, sd_cp_280_6 }, { 7, 8, sd_cp_280_7 }, { 8, 3, sd_cp_280_8 } };
static const u8 sd_al_281[] = { 0 };
static const u16 sd_cp_281_2[] = { 0, 1, 3, 5 };
static const struct omcid_sd_cp sd_cps_281[] = { { 2, 4, sd_cp_281_2 } };
static const u16 sd_cp_288_3[] = { 1, 2, 3 };
static const u16 sd_cp_288_8[] = { 1, 2, 3, 4 };
static const struct omcid_sd_cp sd_cps_288[] = { { 3, 3, sd_cp_288_3 }, { 8, 4, sd_cp_288_8 } };
static const u16 sd_cp_289_3[] = { 1, 2, 3, 5, 6, 7 };
static const u16 sd_cp_289_4[] = { 1, 2, 3, 4, 5, 6, 7 };
static const u16 sd_cp_289_9[] = { 1, 2, 3, 4 };
static const struct omcid_sd_cp sd_cps_289[] = { { 3, 6, sd_cp_289_3 }, { 4, 7, sd_cp_289_4 }, { 9, 4, sd_cp_289_9 } };
static const u16 sd_cp_290_2[] = { 1, 2, 3 };
static const struct omcid_sd_cp sd_cps_290[] = { { 2, 3, sd_cp_290_2 } };
static const u16 sd_cp_298_2[] = { 1, 2 };
static const struct omcid_sd_cp sd_cps_298[] = { { 2, 2, sd_cp_298_2 } };
static const u16 sd_cp_299_2[] = { 1, 2, 3, 4, 32 };
static const u16 sd_cp_299_5[] = { 1, 2, 3 };
static const u16 sd_cp_299_6[] = { 1, 2, 3, 4 };
static const struct omcid_sd_cp sd_cps_299[] = { { 2, 5, sd_cp_299_2 }, { 5, 3, sd_cp_299_5 }, { 6, 4, sd_cp_299_6 } };
static const u16 sd_cp_300_2[] = { 1, 2, 3, 4 };
static const u16 sd_cp_300_5[] = { 0, 1, 2, 3, 4, 5, 6, 7 };
static const u16 sd_cp_300_7[] = { 1, 2, 3, 4 };
static const u16 sd_cp_300_8[] = { 1, 2, 3, 4, 5 };
static const struct omcid_sd_cp sd_cps_300[] = { { 2, 4, sd_cp_300_2 }, { 5, 8, sd_cp_300_5 }, { 7, 4, sd_cp_300_7 }, { 8, 5, sd_cp_300_8 } };
static const u16 sd_cp_301_3[] = { 1, 2, 3 };
static const u16 sd_cp_301_4[] = { 1, 2, 3, 4 };
static const struct omcid_sd_cp sd_cps_301[] = { { 3, 3, sd_cp_301_3 }, { 4, 4, sd_cp_301_4 } };
static const u8 sd_al_302[] = { 0, 1, 2, 3, 4, 5, 6 };
static const u16 sd_cp_302_2[] = { 0, 1 };
static const u16 sd_cp_302_12[] = { 0, 1, 2, 3, 4, 5, 6 };
static const struct omcid_sd_cp sd_cps_302[] = { { 2, 2, sd_cp_302_2 }, { 12, 7, sd_cp_302_12 } };
static const u16 sd_cp_305_1[] = { 0, 1 };
static const struct omcid_sd_cp sd_cps_305[] = { { 1, 2, sd_cp_305_1 } };
static const u16 sd_cp_306_2[] = { 1, 2, 3, 4, 5, 6, 7 };
static const struct omcid_sd_cp sd_cps_306[] = { { 2, 7, sd_cp_306_2 } };
static const u16 sd_cp_309_1[] = { 1, 2, 3, 16, 17 };
static const u16 sd_cp_309_5[] = { 0, 1, 2, 3 };
static const struct omcid_sd_cp sd_cps_309[] = { { 1, 5, sd_cp_309_1 }, { 5, 4, sd_cp_309_5 } };
static const u16 sd_cp_310_1[] = { 0, 1 };
static const struct omcid_sd_cp sd_cps_310[] = { { 1, 2, sd_cp_310_1 } };
static const u16 sd_cp_311_1[] = { 0, 1 };
static const struct omcid_sd_cp sd_cps_311[] = { { 1, 2, sd_cp_311_1 } };
static const u8 sd_al_329[] = { 0 };
static const u16 sd_cp_336_2[] = { 0, 1, 2 };
static const struct omcid_sd_cp sd_cps_336[] = { { 2, 3, sd_cp_336_2 } };
static const u16 sd_cp_65282_1[] = { 0, 1, 2 };
static const struct omcid_sd_cp sd_cps_65282[] = { { 1, 3, sd_cp_65282_1 } };
static const u8 sd_al_65528[] = { 0, 1, 2, 3 };
static const u16 sd_cp_65528_2[] = { 2, 1 };
static const u16 sd_cp_65528_3[] = { 0, 1 };
static const struct omcid_sd_cp sd_cps_65528[] = { { 2, 2, sd_cp_65528_2 }, { 3, 2, sd_cp_65528_3 } };
static const u16 sd_cp_65530_4[] = { 0, 1, 2, 3, 4 };
static const struct omcid_sd_cp sd_cps_65530[] = { { 4, 5, sd_cp_65530_4 } };
static const u16 sd_cp_65531_1[] = { 2, 3, 16, 17 };
static const u16 sd_cp_65531_5[] = { 0, 1, 2, 3 };
static const struct omcid_sd_cp sd_cps_65531[] = { { 1, 4, sd_cp_65531_1 }, { 5, 4, sd_cp_65531_5 } };

const struct omcid_sd_class omcid_sd_classes[] = {   /* sorted by class id */
	{     2, 1, 1,  0, NULL, 0, NULL, "ONU data" },
	{     5, 1, 1,  5, sd_al_5, 3, sd_cps_5, "Cardholder" },
	{     6, 1, 1,  6, sd_al_6, 2, sd_cps_6, "Circuit pack" },
	{     7, 1, 1,  0, NULL, 0, NULL, "Software image" },
	{    11, 1, 1,  1, sd_al_11, 7, sd_cps_11, "PPTP Ethernet UNI" },
	{    24, 2, 1,  0, NULL, 0, NULL, "Ethernet PMHD" },
	{    45, 1, 1,  0, NULL, 0, NULL, "Bridge service profile" },
	{    46, 1, 1,  0, NULL, 0, NULL, "Bridge config data" },
	{    47, 1, 1,  0, NULL, 1, sd_cps_47, "Bridge port config data" },
	{    48, 1, 1,  0, NULL, 1, sd_cps_48, "Bridge port design data" },
	{    49, 1, 1,  0, NULL, 0, NULL, "Bridge port filter table" },
	{    50, 1, 1,  0, NULL, 0, NULL, "Bridge port table data" },
	{    51, 2, 1,  0, NULL, 0, NULL, "Bridge PMHD" },
	{    52, 2, 1,  0, NULL, 0, NULL, "Bridge port PMHD" },
	{    53, 1, 1,  0, NULL, 1, sd_cps_53, "PPTP POTS UNI" },
	{    78, 1, 1,  0, NULL, 3, sd_cps_78, "VLAN tagging op config" },
	{    79, 1, 1,  0, NULL, 0, NULL, "Bridge port filter pre" },
	{    83, 1, 1,  0, NULL, 0, NULL, "PPTP LCT UNI" },
	{    84, 1, 1,  0, NULL, 1, sd_cps_84, "VLAN tagging filter data" },
	{    89, 2, 1,  0, NULL, 0, NULL, "Ethernet PMHD 2" },
	{   130, 1, 1,  0, NULL, 2, sd_cps_130, "802.1p mapper service pro" },
	{   131, 1, 1,  0, NULL, 0, NULL, "OLT-G" },
	{   133, 1, 1,  0, NULL, 0, NULL, "ONU power shedding" },
	{   134, 1, 1,  0, NULL, 0, NULL, "IP host config data" },
	{   135, 2, 1,  0, NULL, 0, NULL, "IP host monitoring data" },
	{   136, 2, 1,  0, NULL, 0, NULL, "TCP/UDP config data" },
	{   137, 3, 1,  0, NULL, 0, NULL, "Network Address" },
	{   138, 1, 1,  0, NULL, 0, NULL, "VOIP config data" },
	{   148, 2, 1,  0, NULL, 0, NULL, "Authentication security" },
	{   157, 2, 1,  0, NULL, 0, NULL, "Large string" },
	{   158, 1, 1,  0, NULL, 1, sd_cps_158, "ONU remote debug" },
	{   160, 1, 1,  8, sd_al_160, 0, NULL, "Equipment extension pkg" },
	{   171, 1, 1,  0, NULL, 2, sd_cps_171, "Extended VLAN conf data" },
	{   240, 2, 1,  0, NULL, 0, NULL, "Bridge port extension" },
	{   241, 1, 1,  0, NULL, 0, NULL, "ME241_0" },
	{   242, 1, 1,  0, NULL, 0, NULL, "ME242" },
	{   243, 1, 1,  0, NULL, 0, NULL, "ME243" },
	{   244, 1, 1,  0, NULL, 0, NULL, "ME244" },
	{   245, 1, 1,  0, NULL, 0, NULL, "ME245" },
	{   246, 1, 1,  0, NULL, 0, NULL, "ME246" },
	{   247, 1, 1,  0, NULL, 0, NULL, "ME247" },
	{   248, 1, 1,  0, NULL, 0, NULL, "ME248" },
	{   249, 1, 1,  0, NULL, 0, NULL, "ME249" },
	{   250, 1, 1,  0, NULL, 0, NULL, "ME250" },
	{   251, 1, 1,  0, NULL, 0, NULL, "ME251" },
	{   252, 1, 1,  0, NULL, 0, NULL, "ME252" },
	{   253, 1, 1,  0, NULL, 0, NULL, "ME253" },
	{   254, 1, 1,  0, NULL, 0, NULL, "ME254" },
	{   255, 1, 1,  0, NULL, 0, NULL, "ME255" },
	{   256, 1, 1, 12, sd_al_256, 2, sd_cps_256, "ONU-G" },
	{   257, 1, 1,  0, NULL, 4, sd_cps_257, "ONU2-G" },
	{   262, 1, 1,  0, NULL, 2, sd_cps_262, "T-CONT" },
	{   263, 1, 1,  3, sd_al_263, 1, sd_cps_263, "ANI-G" },
	{   264, 1, 1,  0, NULL, 0, NULL, "UNI-G" },
	{   266, 2, 1,  1, sd_al_266, 2, sd_cps_266, "GEM interworking TP" },
	{   267, 2, 1,  0, NULL, 0, NULL, "GEM port PMHD" },
	{   268, 1, 1,  1, sd_al_268, 1, sd_cps_268, "GEM port network CTP" },
	{   272, 1, 1,  0, NULL, 0, NULL, "GAL Ethernet profile" },
	{   273, 2, 1,  0, NULL, 0, NULL, "Threshold data 1" },
	{   274, 2, 1,  0, NULL, 0, NULL, "Threshold data 2" },
	{   276, 2, 1,  0, NULL, 0, NULL, "GAL Ethernet PMHD" },
	{   277, 1, 1,  1, sd_al_277, 1, sd_cps_277, "Priority queue" },
	{   278, 1, 1,  0, NULL, 1, sd_cps_278, "Traffic scheduler" },
	{   280, 1, 1,  0, NULL, 4, sd_cps_280, "Traffic descriptor" },
	{   281, 2, 1,  1, sd_al_281, 1, sd_cps_281, "Multicast GEM TP" },
	{   287, 1, 1,  0, NULL, 0, NULL, "OMCI" },
	{   288, 1, 1,  0, NULL, 2, sd_cps_288, "Managed Entity" },
	{   289, 1, 1,  0, NULL, 3, sd_cps_289, "Attribute" },
	{   290, 1, 1,  0, NULL, 1, sd_cps_290, "Dot1X port ext pkg" },
	{   296, 2, 1,  0, NULL, 0, NULL, "Ethernet PMHD 3" },
	{   297, 1, 1,  0, NULL, 0, NULL, "Port mapping pkg" },
	{   298, 1, 1,  0, NULL, 1, sd_cps_298, "Dot1 rate limiter" },
	{   299, 2, 1,  0, NULL, 3, sd_cps_299, "Dot1ag maintenance domain" },
	{   300, 2, 1,  0, NULL, 4, sd_cps_300, "Dot1ag maint association" },
	{   301, 1, 1,  0, NULL, 2, sd_cps_301, "Dot1ag def MD level" },
	{   302, 2, 1,  7, sd_al_302, 2, sd_cps_302, "Dot1ag MEP" },
	{   303, 1, 1,  0, NULL, 0, NULL, "Dot1ag MEP Status" },
	{   304, 1, 1,  0, NULL, 0, NULL, "Dot1ag MEP CCM DB" },
	{   305, 1, 1,  0, NULL, 1, sd_cps_305, "Dot1ag CFM stack" },
	{   306, 1, 1,  0, NULL, 1, sd_cps_306, "Dot1ag CMI" },
	{   309, 2, 1,  0, NULL, 2, sd_cps_309, "Multicast oper profile" },
	{   310, 2, 1,  0, NULL, 1, sd_cps_310, "Multicast subscriber conf" },
	{   311, 2, 1,  0, NULL, 1, sd_cps_311, "Multicast subscriber mon" },
	{   312, 2, 1,  0, NULL, 0, NULL, "FEC PMHD" },
	{   321, 2, 1,  0, NULL, 0, NULL, "Ethernet frame PMHD DS" },
	{   322, 2, 1,  0, NULL, 0, NULL, "Ethernet frame PMHD US" },
	{   329, 1, 1,  1, sd_al_329, 0, NULL, "Virtual Eth i/f point" },
	{   334, 2, 1,  0, NULL, 0, NULL, "Ethernet Extended PMHD" },
	{   336, 1, 1,  0, NULL, 1, sd_cps_336, "ONU dyn pwr mngmt ctrl" },
	{   341, 2, 1,  0, NULL, 0, NULL, "GEM port network CTP PMHD" },
	{   343, 2, 1,  0, NULL, 0, NULL, "Energy consumption PMHD" },
	{   347, 1, 1,  0, NULL, 0, NULL, "IPv6 Host Config data" },
	{   349, 1, 1,  0, NULL, 0, NULL, "PoE Control" },
	{   425, 2, 1,  0, NULL, 0, NULL, "Ethernet Extended PMHD 64" },
	{ 65282, 2, 1,  0, NULL, 1, sd_cps_65282, "ZTE EMOP" },
	{ 65528, 1, 1,  4, sd_al_65528, 2, sd_cps_65528, "ONU Loop Detection" },
	{ 65529, 1, 1,  0, NULL, 0, NULL, "Capability" },
	{ 65530, 1, 1,  0, NULL, 1, sd_cps_65530, "LOID" },
	{ 65531, 2, 1,  0, NULL, 2, sd_cps_65531, "Ext MC Oper Profile" },
};
const u32 omcid_sd_nclasses = 99;
