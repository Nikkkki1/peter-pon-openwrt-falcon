/* SPDX-License-Identifier: GPL-2.0-only */
/* sticks_gen.h — generated: the board, mark, pre-boot and OUI tables of stick identification, with the maker names
 * of src/kb/kb.json. Do not edit. */
#ifndef STICKS_GEN_H
#define STICKS_GEN_H

static const struct sid_board_row SID_BOARDS[] = {
	{ "sps", "Source Photonics SPS-34-24T-HP-TDFO", "2011.12-lantiq-gpon-1.2.24",
	  { "Huawei MA5671A", "Nokia G-010S-P", "FS GPON-ONU-34-20BI" }, { "emulated", "chip", "emulated" }, { "HWTC", "ALCL", NULL }, { NULL, NULL, NULL }, 3, NULL, 0u, 0u,
	  { "01e9bd915148c8f4ad80f7dffc63b5c4421e9f26da37cc123b20b87433c2e193" }, 1,
	  { { 256, 512, 7424, 8192 } }, { 4 }, 1, { 0 }, 0, { NULL }, { NULL }, 0, NULL },
	{ "tw", "T&W TW2362H-CDEL", "2011.12-lantiq-gpon-1.2.16-svn24575",
	  { "Zyxel PMG3000-D20B", "Eltex NTU-SFP-100" }, { "chip", "chip" }, { NULL, "ELTX" }, { "98:0D:67", "A8:F9:4B" }, 2, "SECTION_EGIS", 65536u, 12u,
	  { "7be053bff786651ca160285bd275fbb93a19a937d0137d715b2365172b37bb1e", "e7abc5af0c769c7a5f94fc54467b8c44c9a704b1b6c7390e113a5eee9cc89582", "60102688269c84da4e1a0d890f131ea533d5fb4aca0f29c6a7c26243508f556d" }, 3,
	  { { 384, 64, 3648, 3648, 384, 64, 2368 }, { 384, 64, 3648, 3648, 384, 64, 2624 }, { 384, 64, 7296, 384, 64 }, { 384, 64, 7680, 64 } }, { 7, 7, 5, 4 }, 4, { 0 }, 0, { NULL }, { NULL }, 0, NULL },
	{ "cig", "CIG (Nokia G-010S-A)", "2015.04-lantiq-gpon-1.3.6.1",
	  { "Nokia G-010S-A" }, { "chip" }, { "ALCL" }, { NULL }, 1, NULL, 0u, 0u,
	  { "c6c461ede9f5d9f3fd8117452a0e9c97e01bb29be40a9e4a2df4e9d39216a837" }, 1,
	  { { 256, 512, 6144, 6144, 1024, 2112, 64, 64, 64 } }, { 9 }, 1,
	  { 256, 512, 7424, 8192 }, 4, { "select_image", "addmtdparts1", "kernel1_offs" }, { "setenv activate_image -1;if itest *${magic_addr} == ${magic_val} ; then if itest *${act_img_addr} == 0 ; then setenv activate_image 0;fi;if itest *${act_img_addr} == 1 ; then setenv activate_image 1;fi;mw ${magic_addr} 0x0;mw ${act_img_addr} 0x0;fi;if test $activate_image = -1 ; then setenv c_img $committed_image;else setenv c_img $activate_image;setenv activate_image -1;fi;if test $c_img = 0 && test $image0_is_valid = 0 ; then setenv c_img 1;fi;if test $c_img = 1 && test $image1_is_valid = 0 ; then setenv c_img 0;fi;if test $image0_is_valid = 0 && test $image1_is_valid = 0 ; then setenv c_img _err;fi;setenv boot_fail 0;exit 0", "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)", "0x800000" }, 3, "the G-010S-A layout conversion (g010sa.sh)" },
};
#define SID_NBOARDS (sizeof SID_BOARDS / sizeof SID_BOARDS[0])

static const struct sid_mark_row SID_MARKS[] = {
	{ "gserial", "HWTC", SID_MK_KEY_VENDOR, "gSerial", NULL, { NULL }, 0, NULL, "the factory serial key gSerial" },
	{ "swlog", "HWTC", SID_MK_KEY_PREFIX_VERSION, "swlog_", "Source version: ", { NULL }, 0, NULL, "the factory firmware's upgrade log swlog" },
	{ "omci_loid", "ALCL", SID_MK_ANY_KEY, NULL, NULL, { "omci_loid", "omci_lpwd" }, 2, "sfp_a0_low_128", "the LOID keys omci_loid / omci_lpwd in an environment with no stored A0h image" },
	{ "omci_version_g010sp", "ALCL", SID_MK_KEY_VALUE_PREFIX, "omci_version", "3FE56853", { NULL }, 0, "sfp_a0_low_128", "Nokia's G-010S-P firmware version 3FE56853... in omci_version, in an environment with no stored A0h image" },
};
#define SID_NMARKS (sizeof SID_MARKS / sizeof SID_MARKS[0])

static const struct sid_preboot_row SID_PREBOOT[] = {
	{ "sps_a", "gpio input 105;gpio input 106;gpio input 107;gpio input 108;gpio set 3;gpio set 109;gpio set 110;gpio clear 423;gpio clear 422;gpio clear 325;gpio clear 402;gpio clear 424" },
	{ "sps_b", "gpio set 3;gpio input 2;gpio input 105;gpio input 106;gpio input 107;gpio input 108" },
	{ "sps_c", "gpio set 3; gpio clear 103; gpio clear 105; gpio input 106; gpio input 107; gpio input 108;" },
	{ "g010sp", "gpio intput 100;gpio input 105;gpio input 106;gpio input 107;gpio input 108;gpio set 3" },
};
#define SID_NPREBOOT (sizeof SID_PREBOOT / sizeof SID_PREBOOT[0])

static const struct sid_oui_row SID_OUIS[] = {
	{ "E8:68:19", "HWTC", NULL },
	{ "F8:98:EF", "HWTC", NULL },
	{ "00:06:B5", NULL, "Source Photonics" },
	{ "AC:9A:96", NULL, "Lantiq (U-Boot's default MAC)" },
	{ "A8:F9:4B", "ELTX", NULL },
	{ "C4:12:F5", "DLNK", NULL },
	{ "98:0D:67", "ZYWN", NULL },
	{ "90:0A:1A", NULL, "T&W (Taicang T&W Electronics, the ODM)" },
};
#define SID_NOUIS (sizeof SID_OUIS / sizeof SID_OUIS[0])

/* kb.json `vendors`: the maker names of every vendor id (a mark, an OUI row, a serial's vendor code) */
static const struct sid_vendor_row SID_VENDORS[] = {
	{ "ADTN", "Adtran", NULL },
	{ "ALCL", "Nokia", "Alcatel-Lucent" },
	{ "AVMG", "AVM", NULL },
	{ "BDCM", "BDCOM", NULL },
	{ "CALX", "Calix", NULL },
	{ "CDKT", "C-Data", NULL },
	{ "CIGG", "CIG", NULL },
	{ "CIOT", "CIG", NULL },
	{ "CXNK", "Calix", NULL },
	{ "DAHU", "Dahua", NULL },
	{ "DLNK", "D-Link", NULL },
	{ "DSNW", "DASAN", NULL },
	{ "DZSI", "DZS", NULL },
	{ "ECIT", "ECI Telecom", NULL },
	{ "ELTR", "Electra", NULL },
	{ "ELTX", "Eltex", NULL },
	{ "ENTR", "Ericsson", NULL },
	{ "FHTT", "FiberHome", NULL },
	{ "GPON", "generic", NULL },
	{ "HALN", "Halny", NULL },
	{ "HWTC", "Huawei", NULL },
	{ "ISKT", "Iskratel", NULL },
	{ "JUNO", "Junuo", NULL },
	{ "LEOX", "Leox", NULL },
	{ "MSTC", "MitraStar", NULL },
	{ "NOKA", "Nokia", NULL },
	{ "NOKW", "Nokia", NULL },
	{ "PTIN", "Altice Labs (PT Inovacao)", NULL },
	{ "RTKG", "Realtek", NULL },
	{ "SCOM", "Sercomm", NULL },
	{ "SMBS", "Sercomm", NULL },
	{ "TMBB", "Tibit", NULL },
	{ "TPLG", "TP-Link", NULL },
	{ "UBNT", "Ubiquiti", NULL },
	{ "UTST", "UTStarcom", NULL },
	{ "VSOL", "V-SOL", NULL },
	{ "ZNTS", "Zhone", NULL },
	{ "ZTEG", "ZTE", NULL },
	{ "ZYWN", "Zyxel", NULL },
};
#define SID_NVENDORS (sizeof SID_VENDORS / sizeof SID_VENDORS[0])

#endif
