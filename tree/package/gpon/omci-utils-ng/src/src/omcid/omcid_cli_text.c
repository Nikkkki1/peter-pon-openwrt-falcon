/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_cli_text.c - the texts of omcid's command line, kept in one place: each command's usage (printed for a help token
 * -h, --help, /h or -?, and when its arguments do not parse), the key printed after meg's attribute dump, the rules of the
 * md / meg / almd tables and the names almd prints for the daemon's ME-to-driver bindings. Every usage line names the
 * arguments as the command's handler in omcid_cli.c reads them; numbers are taken in C notation (decimal, 0x hex, 0 octal).
 *
 * The command line keeps the protocol of the Lantiq CLI library (lib_cli): its built-in commands help, what and quit
 * answer as that library does, so their usage texts and the `what` reply below are the library's own, used under its
 * licence (BSD-2-Clause OR GPL-2.0-only, Copyright Lantiq / Intel / MaxLinear). */
#include "omcid_cli.h"

/* ============================================================================ the MIB and its managed entities */
const char omcid_cli_usage_md[] =
	"Usage: md|mib_dump\n"
	"  Lists every managed entity in the MIB: class id, instance id (decimal and hex) and class name.\n"
	"  An entity the OLT is not shown is marked (hidden).\n";
const char omcid_cli_usage_mda[] =
	"Usage: mda|mib_dump_all\n"
	"  Prints every managed entity of the MIB in full, in meg's layout, without the property key.\n";
const char omcid_cli_usage_mdx[] =
	"Usage: mdx|mib_dump_xml\n"
	"  The managed entities of mda as XML: one <me> element per entity inside <mib>.\n";
const char omcid_cli_usage_mecg[] =
	"Usage: mecg|managed_entity_count_get\n"
	"  Reply: errorcode=0 count=<how many managed entities the MIB holds>\n";
const char omcid_cli_usage_meg[] =
	"Usage: meg|managed_entity_get <class> <instance> [<interval>]\n"
	"  Prints one managed entity (header, alarm bitmap, then per attribute: number, name, size, type, property\n"
	"  letters and value) and the key to the letters. <interval> 0-2 shows the current values; 3 or more is -14.\n";
const char omcid_cli_usage_meadg[] =
	"Usage: meadg|managed_entity_attr_data_get <class> <instance> <attr>\n"
	"  Reads attribute <attr> (1-16) of one managed entity.\n"
	"  Reply: errorcode=0 attr_data=<the value, one hex byte per byte>\n";
const char omcid_cli_usage_meads[] =
	"Usage: meads|managed_entity_attr_data_set <class> <instance> <attr> <hex byte> ...\n"
	"  Writes a writable attribute: exactly as many space-separated hex bytes as it is wide (else -14). The\n"
	"  entity's update runs as for an OLT Set, and an AVC goes to the OLT when the class sends one for it.\n";
const char omcid_cli_usage_mec[] =
	"Usage: mec|managed_entity_create [*|?] <class> <instance> [<value of attribute 1> ...]\n"
	"  Creates one managed entity from a line written as in a MIB template file: '*' creates it inactive, '?'\n"
	"  active but never uploaded; strings in quotes, with \\0, \\s and \\xHH escapes.\n";
const char omcid_cli_usage_med[] =
	"Usage: med|managed_entity_delete <class> <instance>\n"
	"  Deletes one managed entity. Reply: errorcode=0, or -11 when there is no such entity.\n";
const char omcid_cli_usage_meis[] =
	"Usage: meis|managed_entity_is_supported <class>\n"
	"  Reply: errorcode=0 when the MIB knows the class, -8 when it does not.\n";
const char omcid_cli_usage_mr[] =
	"Usage: mr|mib_reset\n"
	"  Resets the MIB the way an OLT's MIB Reset does.\n";

/* ======================================================================= the classes and their attribute records */
const char omcid_cli_usage_cg[] =
	"Usage: cg|class_get <class>\n"
	"  Prints the attribute records of one class: number, name, size, type and property letters.\n"
	"  Without a class number the reply is errorcode=-1.\n";
const char omcid_cli_usage_cda[] =
	"Usage: cda|class_dump_all\n"
	"  Prints the records of every class, as cg does for one, stopping at the first class that fails.\n";
const char omcid_cli_usage_cdx[] =
	"Usage: cdx|class_dump_xml\n"
	"  The records of cda as XML: one <class> element per class inside <classes>.\n";
const char omcid_cli_usage_cpg[] =
	"Usage: cpg|class_prop_get <class>\n"
	"  Reply: errorcode=0 me_prop=<the class's flags: 0x1 not uploaded, 0x2 has alarms, 0x4 has ARC,\n"
	"  0x8 performance monitoring, 0x10 kept by the module>; -8 for a class the MIB does not know.\n";
const char omcid_cli_usage_meaog[] =
	"Usage: meaog|managed_entity_attr_offset_get <class> <attr>\n"
	"  Reply: errorcode=0 attr_offset=<where the attribute's bytes start in the entity's data>\n";
const char omcid_cli_usage_measg[] =
	"Usage: measg|managed_entity_attr_size_get <class> <attr>\n"
	"  Reply: errorcode=0 attr_size=<the attribute's width in bytes (a table: one row)>\n";
const char omcid_cli_usage_meatg[] =
	"Usage: meatg|managed_entity_attr_type_get <class> <attr>\n"
	"  Reply: errorcode=0 attr_type=<1 PTR, 2 BF, 3 SINT, 4 UINT, 5 STR, 6 ENUM, 7 TBL, as meg names them>\n";
const char omcid_cli_usage_meapg[] =
	"Usage: meapg|managed_entity_attr_prop_get <class> <attr>\n"
	"  Reply: errorcode=0 attr_prop=<bit mask; bit n set = the n-th of meg's letters RWSAOUTPNEY, from bit 0>\n";
const char omcid_cli_usage_meavg[] =
	"Usage: meavg|managed_entity_attr_version_get <class> <attr>\n"
	"  Reply: errorcode=0 mask=<bit mask of the OMCC versions in which the attribute exists>\n";

/* ======================================================================================= alarms and AVCs */
const char omcid_cli_usage_meag[] =
	"Usage: meag|managed_entity_alarm_get <class> <instance> <alarm>\n"
	"  Reply: errorcode=0 active=<1 while alarm number <alarm> of the entity is raised, else 0>\n";
const char omcid_cli_usage_meas[] =
	"Usage: meas|managed_entity_alarm_set <class> <instance> <alarm> <0|1>\n"
	"  Raises (1) or clears (0) alarm number <alarm> (0-223) of one managed entity.\n";
const char omcid_cli_usage_asnr[] =
	"Usage: asnr|alarm_seq_num_reset\n"
	"  Starts the alarm sequence number again from 0.\n";
const char omcid_cli_usage_aas[] =
	"Usage: aas|attr_avc_send <class> <instance> <attr>\n"
	"  Sends the OLT an attribute value change notification for one attribute now.\n";
const char omcid_cli_usage_ac[] =
	"Usage: ac|attr_change <class> <instance> <attr>\n"
	"  Announces a changed attribute to the OLT as an AVC. Only AVC attributes whose value is read live are\n"
	"  accepted; any other answers errorcode=-1 with a line on the daemon's log.\n";

/* =================================================================================== the OMCI message path */
const char omcid_cli_usage_rmr[] =
	"Usage: rmr|raw_message_recv <hex byte> ...\n"
	"  Hands the daemon one OMCI message (at most 1976 space-separated hex bytes) as if the OLT had sent it;\n"
	"  its response goes upstream. Reply: errorcode=<the result of taking the message>\n";
const char omcid_cli_usage_rms[] =
	"Usage: rms|raw_message_send <hex byte> ...\n"
	"  Sends one OMCI message upstream as it is: a baseline message of exactly 40 bytes or an extended one\n"
	"  shorter than 1980 bytes; anything else answers errorcode=-1.\n";
const char omcid_cli_usage_mng[] =
	"Usage: mng|msg_num_get\n"
	"  Reply: errorcode=0 num=<OMCI messages waiting to be handled>\n";
const char omcid_cli_usage_mps[] =
	"Usage: mps|msg_pool_size\n"
	"  Reply: errorcode=0 size=<messages held: the waiting ones plus the kept responses for retransmission>\n";
const char omcid_cli_usage_pe[] =
	"Usage: pe|processing_enable <0|1>\n"
	"  0 keeps messages from the OLT waiting in the queue (256 at most), 1 handles them again.\n";
const char omcid_cli_usage_fe[] =
	"Usage: fe|failsafe_enable <0|1>\n"
	"  1 answers a message whose handling failed with success instead of its error; 0 turns that off.\n";
const char omcid_cli_usage_atg[] =
	"Usage: atg|action_timeout_get\n"
	"  Reply: errorcode=0 action_timeout=<the value ats keeps; 900 when the daemon starts>\n";
const char omcid_cli_usage_ats[] =
	"Usage: ats|action_timeout_set <value>\n"
	"  Stores the action timeout that atg reports.\n";
const char omcid_cli_usage_img[] =
	"Usage: img|iop_mask_get\n"
	"  Reply: errorcode=0 iop_mask=<the interoperability option bits in force>\n";
const char omcid_cli_usage_ims[] =
	"Usage: ims|iop_mask_set <bits to set> <bits to clear>\n"
	"  Changes the interoperability option bits: the first number's bits are set, then the second's cleared.\n";

/* ======================================================================================== the other commands */
const char omcid_cli_usage_ie[] =
	"Usage: ie|interval_end <time>\n"
	"  Ends the current 15-minute performance-monitoring interval now; <time> (0-255) is its end time.\n";
const char omcid_cli_usage_acoff[] =
	"Usage: acoff|ac_power_off\n"
	"  Tells the daemon that mains power is lost: ME 133's power shedding starts.\n";
const char omcid_cli_usage_acon[] =
	"Usage: acon|ac_power_on\n"
	"  Tells the daemon that mains power is back: what power shedding turned off is restored.\n";
const char omcid_cli_usage_swiu[] =
	"Usage: swiu|sw_image_upgrade <image> <commit> <activate> <file>\n"
	"  Loads <file> into software image <image> (ME 7) the way an OLT download does, then commits it when\n"
	"  <commit> is 1 and activates it when <activate> is 1. It writes no flash.\n";
const char omcid_cli_usage_almd[] =
	"Usage: almd|al_mapper_dump\n"
	"  Writes the daemon's bindings of managed entities to driver indexes to its own output (the log).\n";
const char omcid_cli_usage_vig[] =
	"Usage: vig|version_information_get\n"
	"  Reply: errorcode=0 omci_version=\"..\" ifxos_version=\"..\" onu_version=\"<the GPON driver's version>\"\n"
	"  firmware_version=\"..\" omci_api_version=\"..\"\n";
const char omcid_cli_usage_omcivg[] =
	"Usage: omcivg|omci_current_version_get\n"
	"  Shows the software and internal version strings the daemon reports.\n";

/* ======================================================================================= the debug levels */
const char omcid_cli_usage_dlg[] =
	"Usage: dlg|dbg_level_get\n"
	"  Prints a table of the debug modules 1-10 with the level each one logs at.\n";
const char omcid_cli_usage_dls[] =
	"Usage: dls|dbg_level_set <level>\n"
	"  Gives every debug module one level: 0 MSG, 1 PRN, 2 WRN, 3 ERR, 4 OFF (the columns of dlg).\n";
const char omcid_cli_usage_dmlg[] =
	"Usage: dmlg|dbg_module_level_get <module>\n"
	"  Reply: errorcode=0 level=<the level of debug module <module>>; <module> is 0-10 (dlg names 1-10).\n";
const char omcid_cli_usage_dmls[] =
	"Usage: dmls|dbg_module_level_set <module> <level>\n"
	"  Gives one debug module (0-10) a level (0-4); a number out of range answers errorcode=-2.\n";

/* ==================================================================== the CLI library's built-ins (its texts) */
const char omcid_cli_usage_help[] =
	"Long Form: Help\n"
	"Short Form: help\n"
	"\n"
	"Input Parameter\n"
	"\n"
	"Output Parameter\n"
	"- int errorcode\n"
	"\n";
const char omcid_cli_usage_what[] =
	"Long Form: what_string\n"
	"Short Form: what\n"
	"\n"
	"Input Parameter\n"
	"\n"
	"Output Parameter\n"
	"- int errorcode\n"
	"\n";
const char omcid_cli_usage_quit[] =
	"Long Form: Quit\n"
	"Short Form: quit\n"
	"\n"
	"Input Parameter\n"
	"\n"
	"Output Parameter\n"
	"- int errorcode\n"
	"\n";
/* the library's what-string ("CLI Library, Version " and its version), at the version this command line answers as */
const char omcid_cli_what[] =
	"CLI Library, Version 2.7.2.\n";

/* ============================================================================== the dumps' fixed lines */
/* meg: the key to the property letters of every attribute line (omcid_cli.c prop_string: letter n = bit n) */
const char omcid_cli_legend[] =
	"Property letters: R readable, W writable, S set by create, A sends AVC, O optional, U not uploaded,\n"
	"  T table, P raw bytes (also shown as text), N not supported, E template value, Y partly supported\n";
/* md's table rule, and the 79-dash line between meg's attribute blocks */
const char omcid_cli_md_rule[] =
	"+----------+----------------+--------------------------------------------------\n";
const char omcid_cli_dash[] =
	"-------------------------------------------------------------------------------\n";
/* almd's table (on the daemon's output): rule and heading over rows "| 0x<type> <name> | 0x<id> | 0x<index>" */
const char omcid_cli_almd_rule[] =
	"+----------------------------------------------------+------------+------------";
const char omcid_cli_almd_head[] =
	"| Binding (type, managed entity -> driver resource)  | ME id      | Index";

/* almd: the name of each binding type the daemon keeps (type, how many consecutive types share the name, name). The
 * type numbers are the ones omci_api_maps_visit and its siblings report. */
const struct omcid_cli_map_name omcid_cli_map_names[] = {
	{ 0, 1, "T-CONT (ME 262): T-CONT index" },
	{ 15, 1, "Traffic scheduler (ME 278): index" },
	{ 16, 1, "802.1p mapper (ME 130): mapper index" },
	{ 17, 1, "802.1p mapper (ME 130): DSCP map index" },
	{ 18, 1, "GEM port CTP (ME 268): GEM port id" },
	{ 19, 1, "GEM port CTP (ME 268): port id and index" },
	{ 20, 1, "GEM port CTP (ME 268): downstream meter" },
	{ 21, 1, "GEM port CTP (ME 268): upstream meter" },
	{ 22, 1, "Multicast GEM IWTP (ME 281): GEM port CTP" },
	{ 23, 1, "Priority queue (ME 277): queue index" },
	{ 1, 8, "Bridge port (ME 47): bridge port index" },
	{ 11, 1, "Bridge port (ME 47): ingress implicit meter" },
	{ 12, 1, "Bridge port (ME 47): egress implicit meter" },
	{ 13, 1, "Bridge port (ME 47): ingress meter" },
	{ 14, 1, "Bridge port (ME 47): egress meter" },
	{ 10, 1, "MAC bridge (ME 45): bridge index" },
	{ 27, 1, "Ethernet UNI (ME 11): LAN port index" },
	{ 28, 1, "LCT UNI (ME 83): LAN port index" },
	{ 29, 1, "LCT UNI (ME 83): meter index" },
	{ 30, 1, "VEIP (ME 329): index" },
	{ 31, 1, "xDSL UNI (ME 98): index" },
	{ 32, 1, "VLAN tagging filter (ME 84): filter" },
	{ 33, 1, "Filter preassign (ME 79): upstream rule" },
	{ 34, 1, "Filter preassign (ME 79): downstream rule" },
	{ 36, 1, "T-CONT (ME 262): egress port number" },
	{ 24, 1, "Traffic descriptor (ME 280): meter index" },
	{ 25, 1, "Traffic descriptor (ME 280): policer index" },
	{ 39, 1, "Extended VLAN (ME 171): upstream table" },
	{ 40, 1, "Extended VLAN (ME 171): downstream table" },
	{ 41, 1, "Extended VLAN (ME 171): LAN port index" },
	{ 42, 1, "GEM IWTP (ME 266): GEM port index" },
	{ 44, 1, "Multicast operations profile (ME 309)" },
	{ 45, 1, "Multicast subscriber config (ME 310)" },
	{ 46, 1, "Multicast subscriber config (ME 310): LAN" },
	{ 47, 1, "Multicast subscriber monitor (ME 311)" },
	{ 48, 1, "Upstream priority queue (ME 277): shaper" },
};
const u32 omcid_cli_map_names_n = 36;

/* ac (attr_change): per class, the attributes `ac` announces (mask bit 0x8000 = attribute 1 ... 0x0001 = attribute 16) -
 * those the vendor's OMCI daemon reads through a get handler of the class. An AVC attribute not listed answers -1, as
 * there: this table is the behaviour of `ac`, not text. */
const struct omcid_cli_get_mask omcid_cli_get_masks[] = {
	{ 6, 0x2000 },
	{ 11, 0x4400 },
	{ 24, 0x8000 },
	{ 46, 0x4800 },
	{ 48, 0x4000 },
	{ 51, 0x8000 },
	{ 52, 0x8000 },
	{ 53, 0x0040 },
	{ 89, 0x8000 },
	{ 134, 0x40fe },
	{ 135, 0x8000 },
	{ 256, 0x2008 },
	{ 257, 0x4040 },
	{ 263, 0x804c },
	{ 266, 0x0400 },
	{ 267, 0x8000 },
	{ 276, 0x8000 },
	{ 277, 0x6000 },
	{ 281, 0x0400 },
	{ 288, 0xa500 },
	{ 289, 0xfe80 },
	{ 290, 0x0200 },
	{ 296, 0x8000 },
	{ 303, 0xf3f0 },
	{ 311, 0x7000 },
	{ 312, 0x8000 },
	{ 321, 0x8000 },
	{ 322, 0x8000 },
	{ 334, 0xc000 },
	{ 341, 0x8000 },
	{ 343, 0x8000 },
	{ 347, 0x5010 },
	{ 349, 0x2000 },
	{ 425, 0xc000 },
};
const u32 omcid_cli_get_masks_n = 34;
