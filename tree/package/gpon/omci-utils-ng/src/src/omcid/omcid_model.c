/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_model.c — generated: the daemon's class model, every managed entity it implements and each one's attributes
 * with their wire layout (me_desc/omcid751_me.json), and the attributes of later G.988 editions (me_desc/omcid819_later.json,
 * the rows marked "later G.988"). Names are G.988's, by the documents' naming rule. Do not edit. */
#include "omcid.h"

static const struct omcid_model_attr ma_2[] = {
	{  1,   1, 4, 0x003, 0x3ff, "MIB data sync" },
};
static const struct me_attr fa_2[] = {
	{  1,   1,   0, 1, 1, "MIB data sync" },
};
static const struct me_class fb_2 = {
	.class_id = 2, .name = "ONU data", .attrs = fa_2, .nattr = 1, .data_size = 1, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_5[] = {
	{  1,   1, 6, 0x009, 0x3ff, "Actual plug-in unit type" },
	{  2,   1, 6, 0x003, 0x3ff, "Expected plug-in unit type" },
	{  3,   1, 4, 0x011, 0x3ff, "Expected port count" },
	{  4,  20, 5, 0x091, 0x3ff, "Expected equipment id" },
	{  5,  20, 5, 0x099, 0x3ff, "Actual equipment id" },
	{  6,   1, 1, 0x211, 0x3ff, "Protection profile pointer" },
	{  7,   1, 6, 0x213, 0x3ff, "Invoke protection switch" },
	{  8,   1, 4, 0x01b, 0x3ff, "ARC" },
	{  9,   1, 4, 0x013, 0x3ff, "ARC interval" },
};
static const struct me_attr fa_5[] = {
	{  1,   1,   0, 1, 0, "Actual plug-in unit type" },
	{  2,   1,   1, 1, 1, "Expected plug-in unit type" },
	{  3,   1,   2, 1, 0, "Expected port count" },
	{  4,  20,   3, 1, 0, "Expected equipment id" },
	{  5,  20,  23, 1, 0, "Actual equipment id" },
	{  6,   1,  43, 1, 0, "Protection profile pointer" },
	{  7,   1,  44, 1, 1, "Invoke protection switch" },
	{  8,   1,  45, 1, 1, "ARC" },
	{  9,   1,  46, 1, 1, "ARC interval" },
};
static const struct me_class fb_5 = {
	.class_id = 5, .name = "Cardholder", .attrs = fa_5, .nattr = 9, .data_size = 47, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_6[] = {
	{  1,   1, 6, 0x005, 0x3ff, "Type" },
	{  2,   1, 4, 0x011, 0x3ff, "Number of ports" },
	{  3,   8, 5, 0x081, 0x3ff, "Serial number" },
	{  4,  14, 5, 0x081, 0x3ff, "Version" },
	{  5,   4, 5, 0x091, 0x3ff, "Vendor id" },
	{  6,   1, 4, 0x007, 0x3ff, "Administrative state" },
	{  7,   1, 4, 0x019, 0x3ff, "Operational state" },
	{  8,   1, 6, 0x213, 0x3ff, "Bridged or IP ind" },
	{  9,  20, 5, 0x091, 0x3ff, "Equipment id" },
	{ 10,   1, 4, 0x207, 0x3ff, "Card configuration" },
	{ 11,   1, 4, 0x001, 0x3ff, "Total T-CONT buffer number" },
	{ 12,   1, 4, 0x001, 0x3ff, "Total priority queue number" },
	{ 13,   1, 4, 0x001, 0x3ff, "Total traffic scheduler number" },
	{ 14,   4, 4, 0x213, 0x3ff, "Power shed override" },
};
static const struct me_attr fa_6[] = {
	{  1,   1,   0, 1, 0, "Type" },
	{  2,   1,   1, 1, 0, "Number of ports" },
	{  3,   8,   2, 1, 0, "Serial number" },
	{  4,  14,  10, 1, 0, "Version" },
	{  5,   4,  24, 1, 0, "Vendor id" },
	{  6,   1,  28, 1, 1, "Administrative state" },
	{  7,   1,  29, 1, 0, "Operational state" },
	{  8,   1,  30, 1, 1, "Bridged or IP ind" },
	{  9,  20,  31, 1, 0, "Equipment id" },
	{ 10,   1,  51, 1, 1, "Card configuration" },
	{ 11,   1,  52, 1, 0, "Total T-CONT buffer number" },
	{ 12,   1,  53, 1, 0, "Total priority queue number" },
	{ 13,   1,  54, 1, 0, "Total traffic scheduler number" },
	{ 14,   4,  55, 1, 1, "Power shed override" },
};
static const struct me_class fb_6 = {
	.class_id = 6, .name = "Circuit pack", .attrs = fa_6, .nattr = 14, .data_size = 59, .sbc_mask = 0x8440,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_7[] = {
	{  1,  14, 5, 0x081, 0x3ff, "Version" },
	{  2,   1, 4, 0x001, 0x3ff, "Is committed" },
	{  3,   1, 4, 0x001, 0x3ff, "Is active" },
	{  4,   1, 4, 0x001, 0x3ff, "Is valid" },
};
static const struct me_attr fa_7[] = {
	{  1,  14,   0, 1, 0, "Version" },
	{  2,   1,  14, 1, 0, "Is committed" },
	{  3,   1,  15, 1, 0, "Is active" },
	{  4,   1,  16, 1, 0, "Is valid" },
};
static const struct me_class fb_7 = {
	.class_id = 7, .name = "Software image", .attrs = fa_7, .nattr = 4, .data_size = 17, .sbc_mask = 0x0000,
	.actions = { [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_11[] = {
	{  1,   1, 6, 0x203, 0x3ff, "Expected type" },
	{  2,   1, 6, 0x009, 0x3ff, "Sensed type" },
	{  3,   1, 6, 0x003, 0x3ff, "Auto detection configuration" },
	{  4,   1, 6, 0x003, 0x3ff, "Ethernet loopback configuration" },
	{  5,   1, 4, 0x003, 0x3ff, "Administrative state" },
	{  6,   1, 4, 0x219, 0x3ff, "Operational state" },
	{  7,   1, 6, 0x201, 0x3ff, "Configuration ind" },
	{  8,   2, 4, 0x003, 0x3ff, "Max frame size" },
	{  9,   1, 6, 0x203, 0x3ff, "DTE or DCE ind" },
	{ 10,   2, 4, 0x213, 0x3ff, "Pause time" },
	{ 11,   1, 6, 0x213, 0x3ff, "Bridged or IP ind" },
	{ 12,   1, 4, 0x01b, 0x3ff, "ARC" },
	{ 13,   1, 4, 0x013, 0x3ff, "ARC interval" },
	{ 14,   1, 4, 0x013, 0x3ff, "PPPoE filter" },
	{ 15,   1, 4, 0x213, 0x3ff, "Power control" },
};
static const struct me_attr fa_11[] = {
	{  1,   1,   0, 1, 1, "Expected type" },
	{  2,   1,   1, 1, 0, "Sensed type" },
	{  3,   1,   2, 1, 1, "Auto detection configuration" },
	{  4,   1,   3, 1, 1, "Ethernet loopback configuration" },
	{  5,   1,   4, 1, 1, "Administrative state" },
	{  6,   1,   5, 1, 0, "Operational state" },
	{  7,   1,   6, 1, 0, "Configuration ind" },
	{  8,   2,   7, 1, 1, "Max frame size" },
	{  9,   1,   9, 1, 1, "DTE or DCE ind" },
	{ 10,   2,  10, 1, 1, "Pause time" },
	{ 11,   1,  12, 1, 1, "Bridged or IP ind" },
	{ 12,   1,  13, 1, 1, "ARC" },
	{ 13,   1,  14, 1, 1, "ARC interval" },
	{ 14,   1,  15, 1, 1, "PPPoE filter" },
	{ 15,   1,  16, 1, 1, "Power control" },
};
static const struct me_class fb_11 = {
	.class_id = 11, .name = "Physical path termination point Ethernet UNI", .attrs = fa_11, .nattr = 15, .data_size = 17, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_24[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "FCS errors" },
	{  4,   4, 4, 0x001, 0x3ff, "Excessive collision counter" },
	{  5,   4, 4, 0x001, 0x3ff, "Late collision counter" },
	{  6,   4, 4, 0x001, 0x3ff, "Frames too long" },
	{  7,   4, 4, 0x001, 0x3ff, "Buffer overflows on receive" },
	{  8,   4, 4, 0x001, 0x3ff, "Buffer overflows on transmit" },
	{  9,   4, 4, 0x001, 0x3ff, "Single collision frame counter" },
	{ 10,   4, 4, 0x001, 0x3ff, "Multiple collisions frame counter" },
	{ 11,   4, 4, 0x001, 0x3ff, "SQE counter" },
	{ 12,   4, 4, 0x001, 0x3ff, "Deferred transmission counter" },
	{ 13,   4, 4, 0x001, 0x3ff, "Internal MAC transmit error counter" },
	{ 14,   4, 4, 0x001, 0x3ff, "Carrier sense error counter" },
	{ 15,   4, 4, 0x001, 0x3ff, "Alignment error counter" },
	{ 16,   4, 4, 0x001, 0x3ff, "Internal MAC receive error counter" },
};
static const struct me_attr fa_24[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "FCS errors" },
	{  4,   4,   7, 1, 0, "Excessive collision counter" },
	{  5,   4,  11, 1, 0, "Late collision counter" },
	{  6,   4,  15, 1, 0, "Frames too long" },
	{  7,   4,  19, 1, 0, "Buffer overflows on receive" },
	{  8,   4,  23, 1, 0, "Buffer overflows on transmit" },
	{  9,   4,  27, 1, 0, "Single collision frame counter" },
	{ 10,   4,  31, 1, 0, "Multiple collisions frame counter" },
	{ 11,   4,  35, 1, 0, "SQE counter" },
	{ 12,   4,  39, 1, 0, "Deferred transmission counter" },
	{ 13,   4,  43, 1, 0, "Internal MAC transmit error counter" },
	{ 14,   4,  47, 1, 0, "Carrier sense error counter" },
	{ 15,   4,  51, 1, 0, "Alignment error counter" },
	{ 16,   4,  55, 1, 0, "Internal MAC receive error counter" },
};
static const struct me_class fb_24 = {
	.class_id = 24, .name = "Ethernet performance monitoring history data", .attrs = fa_24, .nattr = 16, .data_size = 59, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_45[] = {
	{  1,   1, 4, 0x207, 0x3ff, "Spanning tree ind" },
	{  2,   1, 4, 0x007, 0x3ff, "Learning ind" },
	{  3,   1, 4, 0x007, 0x3ff, "Port bridging ind" },
	{  4,   2, 4, 0x007, 0x3ff, "Priority" },
	{  5,   2, 4, 0x207, 0x3ff, "Max age" },
	{  6,   2, 4, 0x207, 0x3ff, "Hello time" },
	{  7,   2, 4, 0x207, 0x3ff, "Forward delay" },
	{  8,   1, 4, 0x007, 0x3ff, "Unknown MAC address discard" },
	{  9,   1, 4, 0x017, 0x3ff, "MAC learning depth" },
	{ 10,   4, 4, 0x017, 0x3ff, "Dynamic filtering ageing time" },
};
static const struct me_attr fa_45[] = {
	{  1,   1,   0, 1, 1, "Spanning tree ind" },
	{  2,   1,   1, 1, 1, "Learning ind" },
	{  3,   1,   2, 1, 1, "Port bridging ind" },
	{  4,   2,   3, 1, 1, "Priority" },
	{  5,   2,   5, 1, 1, "Max age" },
	{  6,   2,   7, 1, 1, "Hello time" },
	{  7,   2,   9, 1, 1, "Forward delay" },
	{  8,   1,  11, 1, 1, "Unknown MAC address discard" },
	{  9,   1,  12, 1, 1, "MAC learning depth" },
	{ 10,   4,  13, 1, 1, "Dynamic filtering ageing time" },
};
static const struct me_class fb_45 = {
	.class_id = 45, .name = "MAC bridge service profile", .attrs = fa_45, .nattr = 10, .data_size = 17, .sbc_mask = 0xffc0,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_46[] = {
	{  1,   6, 5, 0x281, 0x3ff, "Bridge MAC address" },
	{  2,   2, 4, 0x001, 0x3ff, "Bridge priority" },
	{  3,   8, 5, 0x281, 0x3ff, "Designated root" },
	{  4,   4, 4, 0x201, 0x3ff, "Root path cost" },
	{  5,   1, 4, 0x001, 0x3ff, "Bridge port count" },
	{  6,   2, 4, 0x201, 0x3ff, "Root port num" },
	{  7,   2, 4, 0x211, 0x3ff, "Hello time" },
	{  8,   2, 4, 0x211, 0x3ff, "Forward delay" },
};
static const struct me_attr fa_46[] = {
	{  1,   6,   0, 1, 0, "Bridge MAC address" },
	{  2,   2,   6, 1, 0, "Bridge priority" },
	{  3,   8,   8, 1, 0, "Designated root" },
	{  4,   4,  16, 1, 0, "Root path cost" },
	{  5,   1,  20, 1, 0, "Bridge port count" },
	{  6,   2,  21, 1, 0, "Root port num" },
	{  7,   2,  23, 1, 0, "Hello time" },
	{  8,   2,  25, 1, 0, "Forward delay" },
};
static const struct me_class fb_46 = {
	.class_id = 46, .name = "MAC bridge configuration data", .attrs = fa_46, .nattr = 8, .data_size = 27, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_47[] = {
	{  1,   2, 1, 0x007, 0x3ff, "Bridge id pointer" },
	{  2,   1, 4, 0x007, 0x3ff, "Port num" },
	{  3,   1, 6, 0x407, 0x3ff, "TP type" },
	{  4,   2, 1, 0x007, 0x3ff, "TP pointer" },
	{  5,   2, 4, 0x217, 0x3ff, "Port priority" },
	{  6,   2, 4, 0x207, 0x3ff, "Port path cost" },
	{  7,   1, 4, 0x207, 0x3ff, "Port spanning tree ind" },
	{  8,   1, 4, 0x017, 0x3ff, "Deprecated 1" },
	{  9,   1, 4, 0x017, 0x3ff, "Deprecated 2" },
	{ 10,   6, 5, 0x291, 0x3ff, "Port MAC address" },
	{ 11,   2, 1, 0x213, 0x3ff, "Outbound TD pointer" },
	{ 12,   2, 1, 0x213, 0x3ff, "Inbound TD pointer" },
	{ 13,   1, 4, 0x017, 0x3ff, "MAC learning depth" },
};
static const struct me_attr fa_47[] = {
	{  1,   2,   0, 1, 1, "Bridge id pointer" },
	{  2,   1,   2, 1, 1, "Port num" },
	{  3,   1,   3, 1, 1, "TP type" },
	{  4,   2,   4, 1, 1, "TP pointer" },
	{  5,   2,   6, 1, 1, "Port priority" },
	{  6,   2,   8, 1, 1, "Port path cost" },
	{  7,   1,  10, 1, 1, "Port spanning tree ind" },
	{  8,   1,  11, 1, 1, "Deprecated 1" },
	{  9,   1,  12, 1, 1, "Deprecated 2" },
	{ 10,   6,  13, 1, 0, "Port MAC address" },
	{ 11,   2,  19, 1, 1, "Outbound TD pointer" },
	{ 12,   2,  21, 1, 1, "Inbound TD pointer" },
	{ 13,   1,  23, 1, 1, "MAC learning depth" },
};
static const struct me_class fb_47 = {
	.class_id = 47, .name = "MAC bridge port configuration data", .attrs = fa_47, .nattr = 13, .data_size = 24, .sbc_mask = 0xff88,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_48[] = {
	{  1,  24, 5, 0x281, 0x3ff, "Designated bridge root cost port" },
	{  2,   1, 6, 0x201, 0x3ff, "Port state" },
};
static const struct me_attr fa_48[] = {
	{  1,  24,   0, 1, 0, "Designated bridge root cost port" },
	{  2,   1,  24, 1, 0, "Port state" },
};
static const struct me_class fb_48 = {
	.class_id = 48, .name = "MAC bridge port designation data", .attrs = fa_48, .nattr = 2, .data_size = 25, .sbc_mask = 0x0000,
	.actions = { [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_49[] = {
	{  1,   8, 7, 0x0e3, 0x3ff, "MAC filter table" },
};
static const struct me_attr fa_49[] = {
	{  1,   8,   0, 1, 1, "MAC filter table" },
};
static const struct me_class fb_49 = {
	.class_id = 49, .name = "MAC bridge port filter table data", .attrs = fa_49, .nattr = 1, .data_size = 8, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_50[] = {
	{  1,   8, 7, 0x0e1, 0x3ff, "Bridge table" },
};
static const struct me_attr fa_50[] = {
	{  1,   8,   0, 1, 0, "Bridge table" },
};
static const struct me_class fb_50 = {
	.class_id = 50, .name = "MAC bridge port bridge table data", .attrs = fa_50, .nattr = 1, .data_size = 8, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_51[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "Bridge learning entry discard count" },
};
static const struct me_attr fa_51[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Bridge learning entry discard count" },
};
static const struct me_class fb_51 = {
	.class_id = 51, .name = "MAC bridge performance monitoring history data", .attrs = fa_51, .nattr = 3, .data_size = 7, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_52[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x201, 0x3ff, "Forwarded frame counter" },
	{  4,   4, 4, 0x201, 0x3ff, "Delay exceeded discard counter" },
	{  5,   4, 4, 0x201, 0x3ff, "MTU exceeded discard counter" },
	{  6,   4, 4, 0x201, 0x3ff, "Received frame counter" },
	{  7,   4, 4, 0x201, 0x3ff, "Received and discarded counter" },
};
static const struct me_attr fa_52[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Forwarded frame counter" },
	{  4,   4,   7, 1, 0, "Delay exceeded discard counter" },
	{  5,   4,  11, 1, 0, "MTU exceeded discard counter" },
	{  6,   4,  15, 1, 0, "Received frame counter" },
	{  7,   4,  19, 1, 0, "Received and discarded counter" },
};
static const struct me_class fb_52 = {
	.class_id = 52, .name = "MAC bridge port performance monitoring history data", .attrs = fa_52, .nattr = 7, .data_size = 23, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_53[] = {
	{  1,   1, 4, 0x00b, 0x3ff, "Administrative state" },
	{  2,   2, 1, 0x013, 0x3ff, "Deprecated" },
	{  3,   1, 4, 0x01b, 0x3ff, "ARC" },
	{  4,   1, 4, 0x013, 0x3ff, "ARC interval" },
	{  5,   1, 6, 0x213, 0x3ff, "Impedance" },
	{  6,   1, 4, 0x213, 0x3ff, "Transmission path" },
	{  7,   1, 3, 0x213, 0x3ff, "Rx gain" },
	{  8,   1, 3, 0x213, 0x3ff, "Tx gain" },
	{  9,   1, 4, 0x009, 0x3ff, "Operational state" },
	{ 10,   1, 4, 0x011, 0x3ff, "Hook state" },
	{ 11,   2, 4, 0x203, 0x3ff, "POTS holdover time" },
	{ 12,   1, 4, 0x213, 0x300, "Nominal feed voltage" },
};
static const struct me_attr fa_53[] = {
	{  1,   1,   0, 1, 1, "Administrative state" },
	{  2,   2,   1, 1, 1, "Deprecated" },
	{  3,   1,   3, 1, 1, "ARC" },
	{  4,   1,   4, 1, 1, "ARC interval" },
	{  5,   1,   5, 1, 1, "Impedance" },
	{  6,   1,   6, 1, 1, "Transmission path" },
	{  7,   1,   7, 1, 1, "Rx gain" },
	{  8,   1,   8, 1, 1, "Tx gain" },
	{  9,   1,   9, 1, 0, "Operational state" },
	{ 10,   1,  10, 1, 0, "Hook state" },
	{ 11,   2,  11, 1, 1, "POTS holdover time" },
	{ 12,   1,  13, 1, 1, "Nominal feed voltage" },
};
static const struct me_class fb_53 = {
	.class_id = 53, .name = "Physical path termination point POTS UNI", .attrs = fa_53, .nattr = 12, .data_size = 14, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_78[] = {
	{  1,   1, 6, 0x007, 0x3ff, "Upstream VLAN tagging operation mode" },
	{  2,   2, 4, 0x007, 0x3ff, "Upstream VLAN tag TCI value" },
	{  3,   1, 6, 0x007, 0x3ff, "Downstream VLAN tagging operation mode" },
	{  4,   1, 6, 0x017, 0x3ff, "Association type" },
	{  5,   2, 1, 0x017, 0x3ff, "Associated ME pointer" },
};
static const struct me_attr fa_78[] = {
	{  1,   1,   0, 1, 1, "Upstream VLAN tagging operation mode" },
	{  2,   2,   1, 1, 1, "Upstream VLAN tag TCI value" },
	{  3,   1,   3, 1, 1, "Downstream VLAN tagging operation mode" },
	{  4,   1,   4, 1, 1, "Association type" },
	{  5,   2,   5, 1, 1, "Associated ME pointer" },
};
static const struct me_class fb_78 = {
	.class_id = 78, .name = "VLAN tagging operation configuration data", .attrs = fa_78, .nattr = 5, .data_size = 7, .sbc_mask = 0xf800,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_79[] = {
	{  1,   1, 4, 0x003, 0x3ff, "IPv4 multicast filtering" },
	{  2,   1, 4, 0x003, 0x3ff, "IPv6 multicast filtering" },
	{  3,   1, 4, 0x003, 0x3ff, "IPv4 broadcast filtering" },
	{  4,   1, 4, 0x003, 0x3ff, "RARP filtering" },
	{  5,   1, 4, 0x003, 0x3ff, "IPX filtering" },
	{  6,   1, 4, 0x003, 0x3ff, "NetBEUI filtering" },
	{  7,   1, 4, 0x003, 0x3ff, "AppleTalk filtering" },
	{  8,   1, 4, 0x003, 0x3ff, "Bridge management information filtering" },
	{  9,   1, 4, 0x003, 0x3ff, "ARP filtering" },
	{ 10,   1, 4, 0x003, 0x3ff, "PPPoE broadcast filtering" },
};
static const struct me_attr fa_79[] = {
	{  1,   1,   0, 1, 1, "IPv4 multicast filtering" },
	{  2,   1,   1, 1, 1, "IPv6 multicast filtering" },
	{  3,   1,   2, 1, 1, "IPv4 broadcast filtering" },
	{  4,   1,   3, 1, 1, "RARP filtering" },
	{  5,   1,   4, 1, 1, "IPX filtering" },
	{  6,   1,   5, 1, 1, "NetBEUI filtering" },
	{  7,   1,   6, 1, 1, "AppleTalk filtering" },
	{  8,   1,   7, 1, 1, "Bridge management information filtering" },
	{  9,   1,   8, 1, 1, "ARP filtering" },
	{ 10,   1,   9, 1, 1, "PPPoE broadcast filtering" },
};
static const struct me_class fb_79 = {
	.class_id = 79, .name = "MAC bridge port filter pre-assign table", .attrs = fa_79, .nattr = 10, .data_size = 10, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_83[] = {
	{  1,   1, 4, 0x203, 0x3ff, "Administrative state" },
};
static const struct me_attr fa_83[] = {
	{  1,   1,   0, 1, 1, "Administrative state" },
};
static const struct me_class fb_83 = {
	.class_id = 83, .name = "Physical path termination point LCT UNI", .attrs = fa_83, .nattr = 1, .data_size = 1, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_84[] = {
	{  1,  24, 5, 0x087, 0x3ff, "VLAN filter list" },
	{  2,   1, 6, 0x007, 0x3ff, "Forward operation" },
	{  3,   1, 4, 0x007, 0x3ff, "Number of entries" },
};
static const struct me_attr fa_84[] = {
	{  1,  24,   0, 1, 1, "VLAN filter list" },
	{  2,   1,  24, 1, 1, "Forward operation" },
	{  3,   1,  25, 1, 1, "Number of entries" },
};
static const struct me_class fb_84 = {
	.class_id = 84, .name = "VLAN tagging filter data", .attrs = fa_84, .nattr = 3, .data_size = 26, .sbc_mask = 0xe000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_89[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "PPPoE filtered frame counter" },
};
static const struct me_attr fa_89[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "PPPoE filtered frame counter" },
};
static const struct me_class fb_89 = {
	.class_id = 89, .name = "Ethernet performance monitoring history data 2", .attrs = fa_89, .nattr = 3, .data_size = 7, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_130[] = {
	{  1,   2, 1, 0x007, 0x3ff, "TP pointer" },
	{  2,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 0" },
	{  3,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 1" },
	{  4,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 2" },
	{  5,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 3" },
	{  6,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 4" },
	{  7,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 5" },
	{  8,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 6" },
	{  9,   2, 1, 0x007, 0x3ff, "Interwork TP pointer for P-bit priority 7" },
	{ 10,   1, 6, 0x007, 0x3ff, "Unmarked frame option" },
	{ 11,  24, 5, 0x083, 0x3ff, "DSCP to P-bit mapping" },
	{ 12,   1, 4, 0x007, 0x3ff, "Default P-bit assumption" },
	{ 13,   1, 6, 0x417, 0x3ff, "TP type" },
};
static const struct me_attr fa_130[] = {
	{  1,   2,   0, 1, 1, "TP pointer" },
	{  2,   2,   2, 1, 1, "Interwork TP pointer for P-bit priority 0" },
	{  3,   2,   4, 1, 1, "Interwork TP pointer for P-bit priority 1" },
	{  4,   2,   6, 1, 1, "Interwork TP pointer for P-bit priority 2" },
	{  5,   2,   8, 1, 1, "Interwork TP pointer for P-bit priority 3" },
	{  6,   2,  10, 1, 1, "Interwork TP pointer for P-bit priority 4" },
	{  7,   2,  12, 1, 1, "Interwork TP pointer for P-bit priority 5" },
	{  8,   2,  14, 1, 1, "Interwork TP pointer for P-bit priority 6" },
	{  9,   2,  16, 1, 1, "Interwork TP pointer for P-bit priority 7" },
	{ 10,   1,  18, 1, 1, "Unmarked frame option" },
	{ 11,  24,  19, 1, 1, "DSCP to P-bit mapping" },
	{ 12,   1,  43, 1, 1, "Default P-bit assumption" },
	{ 13,   1,  44, 1, 1, "TP type" },
};
static const struct me_class fb_130 = {
	.class_id = 130, .name = "IEEE 802.1p mapper service profile", .attrs = fa_130, .nattr = 13, .data_size = 45, .sbc_mask = 0xffd8,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_131[] = {
	{  1,   4, 5, 0x083, 0x3ff, "OLT vendor id" },
	{  2,  20, 5, 0x083, 0x3ff, "Equipment id" },
	{  3,  14, 5, 0x083, 0x3ff, "Version" },
	{  4,  14, 5, 0x093, 0x3fc, "Time of day information" },
};
static const struct me_attr fa_131[] = {
	{  1,   4,   0, 1, 1, "OLT vendor id" },
	{  2,  20,   4, 1, 1, "Equipment id" },
	{  3,  14,  24, 1, 1, "Version" },
	{  4,  14,  38, 1, 1, "Time of day information" },
};
static const struct me_class fb_131 = {
	.class_id = 131, .name = "OLT-G", .attrs = fa_131, .nattr = 4, .data_size = 52, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_133[] = {
	{  1,   2, 4, 0x003, 0x3ff, "Restore power timer reset interval" },
	{  2,   2, 4, 0x003, 0x3ff, "Data class shedding interval" },
	{  3,   2, 4, 0x003, 0x3ff, "Voice class shedding interval" },
	{  4,   2, 4, 0x203, 0x3ff, "Video overlay class shedding interval" },
	{  5,   2, 4, 0x203, 0x3ff, "Video return class shedding interval" },
	{  6,   2, 4, 0x203, 0x3ff, "DSL class shedding interval" },
	{  7,   2, 4, 0x203, 0x3ff, "ATM class shedding interval" },
	{  8,   2, 4, 0x203, 0x3ff, "CES class shedding interval" },
	{  9,   2, 4, 0x203, 0x3ff, "Frame class shedding interval" },
	{ 10,   2, 4, 0x203, 0x3ff, "SDH/SONET class shedding interval" },
	{ 11,   2, 2, 0x01b, 0x3ff, "Shedding status" },
};
static const struct me_attr fa_133[] = {
	{  1,   2,   0, 1, 1, "Restore power timer reset interval" },
	{  2,   2,   2, 1, 1, "Data class shedding interval" },
	{  3,   2,   4, 1, 1, "Voice class shedding interval" },
	{  4,   2,   6, 1, 1, "Video overlay class shedding interval" },
	{  5,   2,   8, 1, 1, "Video return class shedding interval" },
	{  6,   2,  10, 1, 1, "DSL class shedding interval" },
	{  7,   2,  12, 1, 1, "ATM class shedding interval" },
	{  8,   2,  14, 1, 1, "CES class shedding interval" },
	{  9,   2,  16, 1, 1, "Frame class shedding interval" },
	{ 10,   2,  18, 1, 1, "SDH/SONET class shedding interval" },
	{ 11,   2,  20, 1, 1, "Shedding status" },
};
static const struct me_class fb_133 = {
	.class_id = 133, .name = "ONU power shedding", .attrs = fa_133, .nattr = 11, .data_size = 22, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_134[] = {
	{  1,   1, 2, 0x403, 0x3ff, "IP options" },
	{  2,   6, 5, 0x083, 0x3ff, "MAC address" },
	{  3,  25, 5, 0x083, 0x3ff, "ONU identifier" },
	{  4,   4, 5, 0x083, 0x3ff, "IP address" },
	{  5,   4, 5, 0x083, 0x3ff, "Mask" },
	{  6,   4, 5, 0x083, 0x3ff, "Gateway" },
	{  7,   4, 5, 0x283, 0x3ff, "Primary DNS" },
	{  8,   4, 5, 0x283, 0x3ff, "Secondary DNS" },
	{  9,   4, 5, 0x099, 0x3ff, "Current address" },
	{ 10,   4, 5, 0x099, 0x3ff, "Current mask" },
	{ 11,   4, 5, 0x099, 0x3ff, "Current gateway" },
	{ 12,   4, 5, 0x299, 0x3ff, "Current primary DNS" },
	{ 13,   4, 5, 0x299, 0x3ff, "Current secondary DNS" },
	{ 14,  25, 5, 0x289, 0x3ff, "Domain name" },
	{ 15,  25, 5, 0x289, 0x3ff, "Host name" },
};
static const struct me_attr fa_134[] = {
	{  1,   1,   0, 1, 1, "IP options" },
	{  2,   6,   1, 1, 1, "MAC address" },
	{  3,  25,   7, 1, 1, "ONU identifier" },
	{  4,   4,  32, 1, 1, "IP address" },
	{  5,   4,  36, 1, 1, "Mask" },
	{  6,   4,  40, 1, 1, "Gateway" },
	{  7,   4,  44, 1, 1, "Primary DNS" },
	{  8,   4,  48, 1, 1, "Secondary DNS" },
	{  9,   4,  52, 1, 0, "Current address" },
	{ 10,   4,  56, 1, 0, "Current mask" },
	{ 11,   4,  60, 1, 0, "Current gateway" },
	{ 12,   4,  64, 1, 0, "Current primary DNS" },
	{ 13,   4,  68, 1, 0, "Current secondary DNS" },
	{ 14,  25,  72, 1, 0, "Domain name" },
	{ 15,  25,  97, 1, 0, "Host name" },
};
static const struct me_class fb_134 = {
	.class_id = 134, .name = "IP host config data", .attrs = fa_134, .nattr = 15, .data_size = 122, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_135[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 4, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "ICMP errors" },
	{  4,   4, 4, 0x001, 0x3ff, "DNS errors" },
	{  5,   2, 4, 0x001, 0x3ff, "DHCP timeouts" },
	{  6,   2, 4, 0x001, 0x3ff, "IP address conflict" },
	{  7,   2, 4, 0x001, 0x3ff, "Out of memory" },
	{  8,   2, 4, 0x001, 0x3ff, "Internal error" },
};
static const struct me_attr fa_135[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "ICMP errors" },
	{  4,   4,   7, 1, 0, "DNS errors" },
	{  5,   2,  11, 1, 0, "DHCP timeouts" },
	{  6,   2,  13, 1, 0, "IP address conflict" },
	{  7,   2,  15, 1, 0, "Out of memory" },
	{  8,   2,  17, 1, 0, "Internal error" },
};
static const struct me_class fb_135 = {
	.class_id = 135, .name = "IP host performance monitoring history data", .attrs = fa_135, .nattr = 8, .data_size = 19, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_136[] = {
	{  1,   2, 4, 0x207, 0x3ff, "Port id" },
	{  2,   1, 4, 0x207, 0x3ff, "Protocol" },
	{  3,   1, 4, 0x207, 0x3ff, "TOS/diffserv field" },
	{  4,   2, 4, 0x007, 0x3ff, "IP host pointer" },
};
static const struct me_attr fa_136[] = {
	{  1,   2,   0, 1, 1, "Port id" },
	{  2,   1,   2, 1, 1, "Protocol" },
	{  3,   1,   3, 1, 1, "TOS/diffserv field" },
	{  4,   2,   4, 1, 1, "IP host pointer" },
};
static const struct me_class fb_136 = {
	.class_id = 136, .name = "TCP/UDP config data", .attrs = fa_136, .nattr = 4, .data_size = 6, .sbc_mask = 0xf000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_137[] = {
	{  1,   2, 1, 0x007, 0x3ff, "Security pointer" },
	{  2,   2, 1, 0x007, 0x3ff, "Address pointer" },
};
static const struct me_attr fa_137[] = {
	{  1,   2,   0, 1, 1, "Security pointer" },
	{  2,   2,   2, 1, 1, "Address pointer" },
};
static const struct me_class fb_137 = {
	.class_id = 137, .name = "Network address", .attrs = fa_137, .nattr = 2, .data_size = 4, .sbc_mask = 0xc000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_138[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Available signalling protocols" },
	{  2,   1, 4, 0x003, 0x3ff, "Signalling protocol used" },
	{  3,   4, 4, 0x001, 0x3ff, "Available VoIP configuration methods" },
	{  4,   1, 4, 0x003, 0x3ff, "VoIP configuration method used" },
	{  5,   2, 4, 0x003, 0x3ff, "VoIP configuration address pointer" },
	{  6,   1, 4, 0x001, 0x3ff, "VoIP configuration state" },
	{  7,   1, 4, 0x002, 0x3ff, "Retrieve profile" },
	{  8,  25, 5, 0x082, 0x3ff, "Profile version" },
};
static const struct me_attr fa_138[] = {
	{  1,   1,   0, 1, 0, "Available signalling protocols" },
	{  2,   1,   1, 1, 1, "Signalling protocol used" },
	{  3,   4,   2, 1, 0, "Available VoIP configuration methods" },
	{  4,   1,   6, 1, 1, "VoIP configuration method used" },
	{  5,   2,   7, 1, 1, "VoIP configuration address pointer" },
	{  6,   1,   9, 1, 0, "VoIP configuration state" },
	{  7,   1,  10, 0, 1, "Retrieve profile" },
	{  8,  25,  11, 0, 1, "Profile version" },
};
static const struct me_class fb_138 = {
	.class_id = 138, .name = "VoIP config data", .attrs = fa_138, .nattr = 8, .data_size = 36, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_148[] = {
	{  1,   1, 4, 0x007, 0x3ff, "Validation scheme" },
	{  2,  25, 5, 0x083, 0x3ff, "Username 1" },
	{  3,  25, 5, 0x083, 0x3ff, "Password" },
	{  4,  25, 5, 0x083, 0x3ff, "Realm" },
	{  5,  25, 5, 0x093, 0x3ff, "Username 2" },
};
static const struct me_attr fa_148[] = {
	{  1,   1,   0, 1, 1, "Validation scheme" },
	{  2,  25,   1, 1, 1, "Username 1" },
	{  3,  25,  26, 1, 1, "Password" },
	{  4,  25,  51, 1, 1, "Realm" },
	{  5,  25,  76, 1, 1, "Username 2" },
};
static const struct me_class fb_148 = {
	.class_id = 148, .name = "Authentication security method", .attrs = fa_148, .nattr = 5, .data_size = 101, .sbc_mask = 0x8000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_157[] = {
	{  1,   1, 4, 0x003, 0x3ff, "Number of parts" },
	{  2,  25, 5, 0x083, 0x3ff, "Part 1" },
	{  3,  25, 5, 0x083, 0x3ff, "Part 2" },
	{  4,  25, 5, 0x083, 0x3ff, "Part 3" },
	{  5,  25, 5, 0x083, 0x3ff, "Part 4" },
	{  6,  25, 5, 0x083, 0x3ff, "Part 5" },
	{  7,  25, 5, 0x083, 0x3ff, "Part 6" },
	{  8,  25, 5, 0x083, 0x3ff, "Part 7" },
	{  9,  25, 5, 0x083, 0x3ff, "Part 8" },
	{ 10,  25, 5, 0x083, 0x3ff, "Part 9" },
	{ 11,  25, 5, 0x083, 0x3ff, "Part 10" },
	{ 12,  25, 5, 0x083, 0x3ff, "Part 11" },
	{ 13,  25, 5, 0x083, 0x3ff, "Part 12" },
	{ 14,  25, 5, 0x083, 0x3ff, "Part 13" },
	{ 15,  25, 5, 0x083, 0x3ff, "Part 14" },
	{ 16,  25, 5, 0x083, 0x3ff, "Part 15" },
};
static const struct me_attr fa_157[] = {
	{  1,   1,   0, 1, 1, "Number of parts" },
	{  2,  25,   1, 1, 1, "Part 1" },
	{  3,  25,  26, 1, 1, "Part 2" },
	{  4,  25,  51, 1, 1, "Part 3" },
	{  5,  25,  76, 1, 1, "Part 4" },
	{  6,  25, 101, 1, 1, "Part 5" },
	{  7,  25, 126, 1, 1, "Part 6" },
	{  8,  25, 151, 1, 1, "Part 7" },
	{  9,  25, 176, 1, 1, "Part 8" },
	{ 10,  25, 201, 1, 1, "Part 9" },
	{ 11,  25, 226, 1, 1, "Part 10" },
	{ 12,  25, 251, 1, 1, "Part 11" },
	{ 13,  25, 276, 1, 1, "Part 12" },
	{ 14,  25, 301, 1, 1, "Part 13" },
	{ 15,  25, 326, 1, 1, "Part 14" },
	{ 16,  25, 351, 1, 1, "Part 15" },
};
static const struct me_class fb_157 = {
	.class_id = 157, .name = "Large string", .attrs = fa_157, .nattr = 16, .data_size = 376, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_158[] = {
	{  1,   1, 6, 0x001, 0x3ff, "Command format" },
	{  2,  25, 5, 0x082, 0x3ff, "Command" },
	{  3,   1, 7, 0x0e1, 0x3ff, "Reply table" },
};
static const struct me_attr fa_158[] = {
	{  1,   1,   0, 1, 0, "Command format" },
	{  2,  25,   1, 0, 1, "Command" },
	{  3,   1,  26, 1, 0, "Reply table" },
};
static const struct me_class fb_158 = {
	.class_id = 158, .name = "ONU remote debug", .attrs = fa_158, .nattr = 3, .data_size = 27, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_160[] = {
	{  1,   2, 2, 0x213, 0x3ff, "Environmental sense" },
	{  2,   2, 2, 0x213, 0x3ff, "Contact closure output" },
};
static const struct me_attr fa_160[] = {
	{  1,   2,   0, 1, 1, "Environmental sense" },
	{  2,   2,   2, 1, 1, "Contact closure output" },
};
static const struct me_class fb_160 = {
	.class_id = 160, .name = "Equipment extension package", .attrs = fa_160, .nattr = 2, .data_size = 4, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_171[] = {
	{  1,   1, 6, 0x007, 0x3ff, "Association type" },
	{  2,   2, 4, 0x001, 0x3ff, "Received frame VLAN tagging operation table max size" },
	{  3,   2, 4, 0x003, 0x3ff, "Input TPID" },
	{  4,   2, 4, 0x003, 0x3ff, "Output TPID" },
	{  5,   1, 6, 0x003, 0x3ff, "Downstream mode" },
	{  6,  16, 7, 0x0e3, 0x3ff, "Received frame VLAN tagging operation table" },
	{  7,   2, 1, 0x007, 0x3ff, "Associated ME pointer" },
	{  8,  24, 5, 0x093, 0x3ff, "DSCP to P-bit mapping" },
};
static const struct me_attr fa_171[] = {
	{  1,   1,   0, 1, 1, "Association type" },
	{  2,   2,   1, 1, 0, "Received frame VLAN tagging operation table max size" },
	{  3,   2,   3, 1, 1, "Input TPID" },
	{  4,   2,   5, 1, 1, "Output TPID" },
	{  5,   1,   7, 1, 1, "Downstream mode" },
	{  6,  16,   8, 1, 1, "Received frame VLAN tagging operation table" },
	{  7,   2,  24, 1, 1, "Associated ME pointer" },
	{  8,  24,  26, 1, 1, "DSCP to P-bit mapping" },
};
static const struct me_class fb_171 = {
	.class_id = 171, .name = "Extended VLAN tagging operation configuration data", .attrs = fa_171, .nattr = 8, .data_size = 50, .sbc_mask = 0x8200,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_240[] = {
	{  1,   1, 4, 0x203, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_240[] = {
	{  1,   1,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_240 = {
	.class_id = 240, .name = "Vendor-specific 240", .attrs = fa_240, .nattr = 1, .data_size = 1, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_241[] = {
	{  1,   7, 5, 0x083, 0x3ff, "Attribute 1" },
	{  2,   2, 4, 0x003, 0x3ff, "Attribute 2" },
};
static const struct me_attr fa_241[] = {
	{  1,   7,   0, 1, 1, "Attribute 1" },
	{  2,   2,   7, 1, 1, "Attribute 2" },
};
static const struct me_class fb_241 = {
	.class_id = 241, .name = "Vendor-specific 241", .attrs = fa_241, .nattr = 2, .data_size = 9, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_242[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_242[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_242 = {
	.class_id = 242, .name = "Vendor-specific 242", .attrs = fa_242, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_243[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_243[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_243 = {
	.class_id = 243, .name = "Vendor-specific 243", .attrs = fa_243, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_244[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_244[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_244 = {
	.class_id = 244, .name = "Vendor-specific 244", .attrs = fa_244, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_245[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_245[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_245 = {
	.class_id = 245, .name = "Vendor-specific 245", .attrs = fa_245, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_246[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_246[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_246 = {
	.class_id = 246, .name = "Vendor-specific 246", .attrs = fa_246, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_247[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_247[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_247 = {
	.class_id = 247, .name = "Vendor-specific 247", .attrs = fa_247, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_248[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_248[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_248 = {
	.class_id = 248, .name = "Vendor-specific 248", .attrs = fa_248, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_249[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_249[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_249 = {
	.class_id = 249, .name = "Vendor-specific 249", .attrs = fa_249, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_250[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_250[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_250 = {
	.class_id = 250, .name = "Vendor-specific 250", .attrs = fa_250, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_251[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_251[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_251 = {
	.class_id = 251, .name = "Vendor-specific 251", .attrs = fa_251, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_252[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_252[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_252 = {
	.class_id = 252, .name = "Vendor-specific 252", .attrs = fa_252, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_253[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_253[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_253 = {
	.class_id = 253, .name = "Vendor-specific 253", .attrs = fa_253, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_254[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_254[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_254 = {
	.class_id = 254, .name = "Vendor-specific 254", .attrs = fa_254, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_255[] = {
	{  1,  30, 5, 0x083, 0x3ff, "Attribute 1" },
};
static const struct me_attr fa_255[] = {
	{  1,  30,   0, 1, 1, "Attribute 1" },
};
static const struct me_class fb_255 = {
	.class_id = 255, .name = "Vendor-specific 255", .attrs = fa_255, .nattr = 1, .data_size = 30, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_256[] = {
	{  1,   4, 5, 0x089, 0x3ff, "Vendor id" },
	{  2,  14, 5, 0x089, 0x3ff, "Version" },
	{  3,   8, 5, 0x089, 0x3ff, "Serial number" },
	{  4,   1, 6, 0x001, 0x3ff, "Traffic management option" },
	{  5,   1, 4, 0x011, 0x3ff, "Deprecated" },
	{  6,   1, 4, 0x203, 0x3ff, "Battery backup" },
	{  7,   1, 4, 0x203, 0x3ff, "Administrative state" },
	{  8,   1, 4, 0x209, 0x3ff, "Operational state" },
	{  9,   1, 4, 0x201, 0x3fc, "ONU survival time" },
	{ 10,  24, 5, 0x089, 0x300, "Logical ONU ID" },
	{ 11,  12, 5, 0x089, 0x300, "Logical password" },
	{ 12,   1, 6, 0x003, 0x300, "Credentials status" },
	{ 13,   2, 4, 0x011, 0x200, "Extended TC-layer options" },
};
static const struct me_attr fa_256[] = {
	{  1,   4,   0, 1, 0, "Vendor id" },
	{  2,  14,   4, 1, 0, "Version" },
	{  3,   8,  18, 1, 0, "Serial number" },
	{  4,   1,  26, 1, 0, "Traffic management option" },
	{  5,   1,  27, 1, 0, "Deprecated" },
	{  6,   1,  28, 1, 1, "Battery backup" },
	{  7,   1,  29, 1, 1, "Administrative state" },
	{  8,   1,  30, 1, 0, "Operational state" },
	{  9,   1,  31, 1, 0, "ONU survival time" },
	{ 10,  24,  32, 1, 0, "Logical ONU ID" },
	{ 11,  12,  56, 1, 0, "Logical password" },
	{ 12,   1,  68, 1, 1, "Credentials status" },
	{ 13,   2,  69, 1, 0, "Extended TC-layer options" },
};
static const struct me_class fb_256 = {
	.class_id = 256, .name = "ONU-G", .attrs = fa_256, .nattr = 13, .data_size = 71, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_257[] = {
	{  1,  20, 5, 0x081, 0x3ff, "Equipment id" },
	{  2,   1, 6, 0x009, 0x3ff, "OMCC version" },
	{  3,   2, 4, 0x011, 0x3ff, "Vendor product code" },
	{  4,   1, 6, 0x001, 0x3ff, "Security capability" },
	{  5,   1, 6, 0x003, 0x3ff, "Security mode" },
	{  6,   2, 4, 0x001, 0x3ff, "Total priority queue number" },
	{  7,   1, 4, 0x001, 0x3ff, "Total traffic scheduler number" },
	{  8,   1, 6, 0x001, 0x3ff, "Deprecated" },
	{  9,   2, 4, 0x011, 0x3ff, "Total GEM port-ID number" },
	{ 10,   4, 4, 0x011, 0x3ff, "SysUpTime" },
	{ 11,   2, 4, 0x011, 0x3ff, "Connectivity capability" },
	{ 12,   1, 4, 0x013, 0x3ff, "Current connectivity mode" },
	{ 13,   2, 4, 0x011, 0x3ff, "QoS configuration flexibility" },
	{ 14,   2, 4, 0x013, 0x3ff, "Priority queue scale factor" },
};
static const struct me_attr fa_257[] = {
	{  1,  20,   0, 1, 0, "Equipment id" },
	{  2,   1,  20, 1, 0, "OMCC version" },
	{  3,   2,  21, 1, 0, "Vendor product code" },
	{  4,   1,  23, 1, 0, "Security capability" },
	{  5,   1,  24, 1, 1, "Security mode" },
	{  6,   2,  25, 1, 0, "Total priority queue number" },
	{  7,   1,  27, 1, 0, "Total traffic scheduler number" },
	{  8,   1,  28, 1, 0, "Deprecated" },
	{  9,   2,  29, 1, 0, "Total GEM port-ID number" },
	{ 10,   4,  31, 1, 0, "SysUpTime" },
	{ 11,   2,  35, 1, 0, "Connectivity capability" },
	{ 12,   1,  37, 1, 1, "Current connectivity mode" },
	{ 13,   2,  38, 1, 0, "QoS configuration flexibility" },
	{ 14,   2,  40, 1, 1, "Priority queue scale factor" },
};
static const struct me_class fb_257 = {
	.class_id = 257, .name = "ONU2-G", .attrs = fa_257, .nattr = 14, .data_size = 42, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_262[] = {
	{  1,   2, 4, 0x003, 0x3ff, "Alloc-ID" },
	{  2,   1, 6, 0x001, 0x3ff, "Deprecated" },
	{  3,   1, 6, 0x003, 0x3ff, "Policy" },
};
static const struct me_attr fa_262[] = {
	{  1,   2,   0, 1, 1, "Alloc-ID" },
	{  2,   1,   2, 1, 0, "Deprecated" },
	{  3,   1,   3, 1, 1, "Policy" },
};
static const struct me_class fb_262 = {
	.class_id = 262, .name = "T-CONT", .attrs = fa_262, .nattr = 3, .data_size = 4, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_263[] = {
	{  1,   1, 4, 0x001, 0x3ff, "SR indication" },
	{  2,   2, 4, 0x001, 0x3ff, "Total T-CONT number" },
	{  3,   2, 4, 0x003, 0x3ff, "GEM block length" },
	{  4,   1, 6, 0x001, 0x3ff, "Piggyback DBA reporting" },
	{  5,   1, 4, 0x001, 0x3ff, "Deprecated" },
	{  6,   1, 4, 0x003, 0x3ff, "Signal fail threshold" },
	{  7,   1, 4, 0x003, 0x3ff, "Signal degrade threshold" },
	{  8,   1, 4, 0x01b, 0x3ff, "ARC" },
	{  9,   1, 4, 0x013, 0x3ff, "ARC interval" },
	{ 10,   2, 3, 0x011, 0x3ff, "Optical signal level" },
	{ 11,   1, 4, 0x413, 0x3ff, "Lower optical threshold" },
	{ 12,   1, 4, 0x413, 0x3ff, "Upper optical threshold" },
	{ 13,   2, 4, 0x011, 0x3ff, "ONU response time" },
	{ 14,   2, 3, 0x011, 0x3ff, "Transmit optical level" },
	{ 15,   1, 3, 0x413, 0x3ff, "Lower transmit power threshold" },
	{ 16,   1, 3, 0x413, 0x3ff, "Upper transmit power threshold" },
};
static const struct me_attr fa_263[] = {
	{  1,   1,   0, 1, 0, "SR indication" },
	{  2,   2,   1, 1, 0, "Total T-CONT number" },
	{  3,   2,   3, 1, 1, "GEM block length" },
	{  4,   1,   5, 1, 0, "Piggyback DBA reporting" },
	{  5,   1,   6, 1, 0, "Deprecated" },
	{  6,   1,   7, 1, 1, "Signal fail threshold" },
	{  7,   1,   8, 1, 1, "Signal degrade threshold" },
	{  8,   1,   9, 1, 1, "ARC" },
	{  9,   1,  10, 1, 1, "ARC interval" },
	{ 10,   2,  11, 1, 0, "Optical signal level" },
	{ 11,   1,  13, 1, 1, "Lower optical threshold" },
	{ 12,   1,  14, 1, 1, "Upper optical threshold" },
	{ 13,   2,  15, 1, 0, "ONU response time" },
	{ 14,   2,  17, 1, 0, "Transmit optical level" },
	{ 15,   1,  19, 1, 1, "Lower transmit power threshold" },
	{ 16,   1,  20, 1, 1, "Upper transmit power threshold" },
};
static const struct me_class fb_263 = {
	.class_id = 263, .name = "ANI-G", .attrs = fa_263, .nattr = 16, .data_size = 21, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_264[] = {
	{  1,   2, 2, 0x203, 0x3ff, "Deprecated" },
	{  2,   1, 4, 0x003, 0x3ff, "Administrative state" },
	{  3,   1, 4, 0x011, 0x3fc, "Management capability" },
	{  4,   2, 4, 0x213, 0x3fc, "Non-OMCI management identifier" },
};
static const struct me_attr fa_264[] = {
	{  1,   2,   0, 1, 1, "Deprecated" },
	{  2,   1,   2, 1, 1, "Administrative state" },
	{  3,   1,   3, 1, 0, "Management capability" },
	{  4,   2,   4, 1, 1, "Non-OMCI management identifier" },
};
static const struct me_class fb_264 = {
	.class_id = 264, .name = "UNI-G", .attrs = fa_264, .nattr = 4, .data_size = 6, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_266[] = {
	{  1,   2, 1, 0x007, 0x3ff, "GEM port network CTP connectivity pointer" },
	{  2,   1, 6, 0x007, 0x3ff, "Interworking option" },
	{  3,   2, 1, 0x007, 0x3ff, "Service profile pointer" },
	{  4,   2, 1, 0x007, 0x3ff, "Interworking termination point pointer" },
	{  5,   1, 4, 0x211, 0x3ff, "PPTP counter" },
	{  6,   1, 4, 0x011, 0x3ff, "Operational state" },
	{  7,   2, 1, 0x207, 0x3ff, "GAL profile pointer" },
	{  8,   1, 6, 0x003, 0x3ff, "GAL loopback configuration" },
};
static const struct me_attr fa_266[] = {
	{  1,   2,   0, 1, 1, "GEM port network CTP connectivity pointer" },
	{  2,   1,   2, 1, 1, "Interworking option" },
	{  3,   2,   3, 1, 1, "Service profile pointer" },
	{  4,   2,   5, 1, 1, "Interworking termination point pointer" },
	{  5,   1,   7, 1, 0, "PPTP counter" },
	{  6,   1,   8, 1, 0, "Operational state" },
	{  7,   2,   9, 1, 1, "GAL profile pointer" },
	{  8,   1,  11, 1, 1, "GAL loopback configuration" },
};
static const struct me_class fb_266 = {
	.class_id = 266, .name = "GEM interworking termination point", .attrs = fa_266, .nattr = 8, .data_size = 12, .sbc_mask = 0xf200,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_267[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "Lost packets" },
	{  4,   4, 4, 0x201, 0x3ff, "Misinserted packets" },
	{  5,   5, 4, 0x001, 0x3ff, "Received packets" },
	{  6,   5, 4, 0x001, 0x3ff, "Received blocks" },
	{  7,   5, 4, 0x001, 0x3ff, "Transmitted blocks" },
	{  8,   4, 4, 0x201, 0x3ff, "Impaired blocks" },
};
static const struct me_attr fa_267[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Lost packets" },
	{  4,   4,   7, 1, 0, "Misinserted packets" },
	{  5,   5,  11, 1, 0, "Received packets" },
	{  6,   5,  16, 1, 0, "Received blocks" },
	{  7,   5,  21, 1, 0, "Transmitted blocks" },
	{  8,   4,  26, 1, 0, "Impaired blocks" },
};
static const struct me_class fb_267 = {
	.class_id = 267, .name = "GEM port performance monitoring history data", .attrs = fa_267, .nattr = 8, .data_size = 30, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_268[] = {
	{  1,   2, 4, 0x007, 0x3ff, "Port-ID" },
	{  2,   2, 1, 0x007, 0x3ff, "T-CONT pointer" },
	{  3,   1, 6, 0x007, 0x3ff, "Direction" },
	{  4,   2, 1, 0x007, 0x3ff, "Traffic management pointer for upstream" },
	{  5,   2, 1, 0x217, 0x3ff, "Traffic descriptor profile pointer for upstream" },
	{  6,   1, 4, 0x311, 0x3ff, "UNI counter" },
	{  7,   2, 1, 0x007, 0x3ff, "Priority queue pointer for downstream" },
	{  8,   1, 4, 0x311, 0x3ff, "Encryption state" },
	{  9,   2, 1, 0x017, 0x3ff, "Traffic descriptor profile pointer for downstream" },
	{ 10,   1, 4, 0x017, 0x3ff, "Encryption key ring" },   /* later G.988 */
};
static const struct me_attr fa_268[] = {
	{  1,   2,   0, 1, 1, "Port-ID" },
	{  2,   2,   2, 1, 1, "T-CONT pointer" },
	{  3,   1,   4, 1, 1, "Direction" },
	{  4,   2,   5, 1, 1, "Traffic management pointer for upstream" },
	{  5,   2,   7, 1, 1, "Traffic descriptor profile pointer for upstream" },
	{  6,   1,   9, 1, 0, "UNI counter" },
	{  7,   2,  10, 1, 1, "Priority queue pointer for downstream" },
	{  8,   1,  12, 1, 0, "Encryption state" },
	{  9,   2,  13, 1, 1, "Traffic descriptor profile pointer for downstream" },
	{ 10,   1,  15, 1, 1, "Encryption key ring" },
};
static const struct me_class fb_268 = {
	.class_id = 268, .name = "GEM port network CTP", .attrs = fa_268, .nattr = 10, .data_size = 16, .sbc_mask = 0xfac0,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_272[] = {
	{  1,   2, 4, 0x007, 0x3ff, "Maximum GEM payload size" },
};
static const struct me_attr fa_272[] = {
	{  1,   2,   0, 1, 1, "Maximum GEM payload size" },
};
static const struct me_class fb_272 = {
	.class_id = 272, .name = "GAL Ethernet profile", .attrs = fa_272, .nattr = 1, .data_size = 2, .sbc_mask = 0x8000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_273[] = {
	{  1,   4, 4, 0x007, 0x3ff, "Threshold value 1" },
	{  2,   4, 4, 0x007, 0x3ff, "Threshold value 2" },
	{  3,   4, 4, 0x007, 0x3ff, "Threshold value 3" },
	{  4,   4, 4, 0x007, 0x3ff, "Threshold value 4" },
	{  5,   4, 4, 0x007, 0x3ff, "Threshold value 5" },
	{  6,   4, 4, 0x007, 0x3ff, "Threshold value 6" },
	{  7,   4, 4, 0x007, 0x3ff, "Threshold value 7" },
};
static const struct me_attr fa_273[] = {
	{  1,   4,   0, 1, 1, "Threshold value 1" },
	{  2,   4,   4, 1, 1, "Threshold value 2" },
	{  3,   4,   8, 1, 1, "Threshold value 3" },
	{  4,   4,  12, 1, 1, "Threshold value 4" },
	{  5,   4,  16, 1, 1, "Threshold value 5" },
	{  6,   4,  20, 1, 1, "Threshold value 6" },
	{  7,   4,  24, 1, 1, "Threshold value 7" },
};
static const struct me_class fb_273 = {
	.class_id = 273, .name = "Threshold data 1", .attrs = fa_273, .nattr = 7, .data_size = 28, .sbc_mask = 0xfe00,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_274[] = {
	{  1,   4, 4, 0x007, 0x3ff, "Threshold value 8" },
	{  2,   4, 4, 0x007, 0x3ff, "Threshold value 9" },
	{  3,   4, 4, 0x007, 0x3ff, "Threshold value 10" },
	{  4,   4, 4, 0x007, 0x3ff, "Threshold value 11" },
	{  5,   4, 4, 0x007, 0x3ff, "Threshold value 12" },
	{  6,   4, 4, 0x007, 0x3ff, "Threshold value 13" },
	{  7,   4, 4, 0x007, 0x3ff, "Threshold value 14" },
};
static const struct me_attr fa_274[] = {
	{  1,   4,   0, 1, 1, "Threshold value 8" },
	{  2,   4,   4, 1, 1, "Threshold value 9" },
	{  3,   4,   8, 1, 1, "Threshold value 10" },
	{  4,   4,  12, 1, 1, "Threshold value 11" },
	{  5,   4,  16, 1, 1, "Threshold value 12" },
	{  6,   4,  20, 1, 1, "Threshold value 13" },
	{  7,   4,  24, 1, 1, "Threshold value 14" },
};
static const struct me_class fb_274 = {
	.class_id = 274, .name = "Threshold data 2", .attrs = fa_274, .nattr = 7, .data_size = 28, .sbc_mask = 0xfe00,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_276[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "Discarded frames" },
};
static const struct me_attr fa_276[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Discarded frames" },
};
static const struct me_class fb_276 = {
	.class_id = 276, .name = "GAL Ethernet performance monitoring history data", .attrs = fa_276, .nattr = 3, .data_size = 7, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_277[] = {
	{  1,   1, 4, 0x201, 0x3ff, "Queue configuration option" },
	{  2,   2, 4, 0x001, 0x3ff, "Maximum queue size" },
	{  3,   2, 4, 0x003, 0x3ff, "Allocated queue size" },
	{  4,   2, 4, 0x213, 0x3ff, "Discard-block counter reset interval" },
	{  5,   2, 4, 0x213, 0x3ff, "Threshold value for discarded blocks due to buffer overflow" },
	{  6,   4, 4, 0x003, 0x3ff, "Related port" },
	{  7,   2, 1, 0x003, 0x3ff, "Traffic scheduler pointer" },
	{  8,   1, 4, 0x003, 0x3ff, "Weight" },
	{  9,   2, 4, 0x203, 0x3ff, "Back pressure operation" },
	{ 10,   4, 4, 0x203, 0x3ff, "Back pressure time" },
	{ 11,   2, 4, 0x203, 0x3ff, "Back pressure occur queue threshold" },
	{ 12,   2, 4, 0x203, 0x3ff, "Back pressure clear queue threshold" },
	{ 13,   8, 5, 0x093, 0x3fc, "Packet drop queue thresholds" },
	{ 14,   2, 5, 0x093, 0x3fc, "Packet drop max_p" },
	{ 15,   1, 4, 0x013, 0x3fc, "Queue drop w_q" },
	{ 16,   1, 6, 0x013, 0x3fc, "Drop precedence colour marking" },
};
static const struct me_attr fa_277[] = {
	{  1,   1,   0, 1, 0, "Queue configuration option" },
	{  2,   2,   1, 1, 0, "Maximum queue size" },
	{  3,   2,   3, 1, 1, "Allocated queue size" },
	{  4,   2,   5, 1, 1, "Discard-block counter reset interval" },
	{  5,   2,   7, 1, 1, "Threshold value for discarded blocks due to buffer overflow" },
	{  6,   4,   9, 1, 1, "Related port" },
	{  7,   2,  13, 1, 1, "Traffic scheduler pointer" },
	{  8,   1,  15, 1, 1, "Weight" },
	{  9,   2,  16, 1, 1, "Back pressure operation" },
	{ 10,   4,  18, 1, 1, "Back pressure time" },
	{ 11,   2,  22, 1, 1, "Back pressure occur queue threshold" },
	{ 12,   2,  24, 1, 1, "Back pressure clear queue threshold" },
	{ 13,   8,  26, 1, 1, "Packet drop queue thresholds" },
	{ 14,   2,  34, 1, 1, "Packet drop max_p" },
	{ 15,   1,  36, 1, 1, "Queue drop w_q" },
	{ 16,   1,  37, 1, 1, "Drop precedence colour marking" },
};
static const struct me_class fb_277 = {
	.class_id = 277, .name = "Priority queue", .attrs = fa_277, .nattr = 16, .data_size = 38, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_278[] = {
	{  1,   2, 1, 0x001, 0x3ff, "T-CONT pointer" },
	{  2,   2, 1, 0x001, 0x3ff, "Traffic scheduler pointer" },
	{  3,   1, 6, 0x001, 0x3ff, "Policy" },
	{  4,   1, 4, 0x003, 0x3ff, "Priority/weight" },
};
static const struct me_attr fa_278[] = {
	{  1,   2,   0, 1, 0, "T-CONT pointer" },
	{  2,   2,   2, 1, 0, "Traffic scheduler pointer" },
	{  3,   1,   4, 1, 0, "Policy" },
	{  4,   1,   5, 1, 1, "Priority/weight" },
};
static const struct me_class fb_278 = {
	.class_id = 278, .name = "Traffic scheduler", .attrs = fa_278, .nattr = 4, .data_size = 6, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_280[] = {
	{  1,   4, 4, 0x217, 0x3ff, "CIR" },
	{  2,   4, 4, 0x217, 0x3ff, "PIR" },
	{  3,   4, 4, 0x007, 0x3fc, "CBS" },
	{  4,   4, 4, 0x217, 0x3fc, "PBS" },
	{  5,   1, 6, 0x217, 0x3fc, "Colour mode" },
	{  6,   1, 6, 0x217, 0x3fc, "Ingress colour marking" },
	{  7,   1, 6, 0x217, 0x3fc, "Egress colour marking" },
	{  8,   1, 6, 0x217, 0x3fc, "Meter type" },
};
static const struct me_attr fa_280[] = {
	{  1,   4,   0, 1, 1, "CIR" },
	{  2,   4,   4, 1, 1, "PIR" },
	{  3,   4,   8, 1, 1, "CBS" },
	{  4,   4,  12, 1, 1, "PBS" },
	{  5,   1,  16, 1, 1, "Colour mode" },
	{  6,   1,  17, 1, 1, "Ingress colour marking" },
	{  7,   1,  18, 1, 1, "Egress colour marking" },
	{  8,   1,  19, 1, 1, "Meter type" },
};
static const struct me_class fb_280 = {
	.class_id = 280, .name = "Traffic descriptor", .attrs = fa_280, .nattr = 8, .data_size = 20, .sbc_mask = 0xff00,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_281[] = {
	{  1,   2, 1, 0x007, 0x3ff, "GEM port network CTP connectivity pointer" },
	{  2,   1, 6, 0x007, 0x3ff, "Interworking option" },
	{  3,   2, 1, 0x207, 0x3ff, "Service profile pointer" },
	{  4,   2, 1, 0x207, 0x3ff, "Not used 1" },
	{  5,   1, 4, 0x211, 0x3ff, "PPTP counter" },
	{  6,   1, 4, 0x219, 0x3ff, "Operational state" },
	{  7,   2, 4, 0x207, 0x3ff, "GAL profile pointer" },
	{  8,   1, 4, 0x207, 0x3ff, "Not used 2" },
	{  9,  12, 7, 0x0e3, 0x3ff, "IPv4 multicast address table" },
	{ 10,  24, 7, 0x0f3, 0x300, "IPv6 multicast address table" },
};
static const struct me_attr fa_281[] = {
	{  1,   2,   0, 1, 1, "GEM port network CTP connectivity pointer" },
	{  2,   1,   2, 1, 1, "Interworking option" },
	{  3,   2,   3, 1, 1, "Service profile pointer" },
	{  4,   2,   5, 1, 1, "Not used 1" },
	{  5,   1,   7, 1, 0, "PPTP counter" },
	{  6,   1,   8, 1, 0, "Operational state" },
	{  7,   2,   9, 1, 1, "GAL profile pointer" },
	{  8,   1,  11, 1, 1, "Not used 2" },
	{  9,  12,  12, 1, 1, "IPv4 multicast address table" },
	{ 10,  24,  24, 1, 1, "IPv6 multicast address table" },
};
static const struct me_class fb_281 = {
	.class_id = 281, .name = "Multicast GEM interworking termination point", .attrs = fa_281, .nattr = 10, .data_size = 48, .sbc_mask = 0xf300,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_287[] = {
	{  1,   2, 7, 0x0e1, 0x3ff, "ME type table" },
	{  2,   1, 7, 0x0e1, 0x3ff, "Message type table" },
};
static const struct me_attr fa_287[] = {
	{  1,   2,   0, 1, 0, "ME type table" },
	{  2,   1,   2, 1, 0, "Message type table" },
};
static const struct me_class fb_287 = {
	.class_id = 287, .name = "OMCI", .attrs = fa_287, .nattr = 2, .data_size = 3, .sbc_mask = 0x0000,
	.actions = { [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_288[] = {
	{  1,  25, 5, 0x081, 0x3ff, "Name" },
	{  2,   2, 7, 0x0e1, 0x3ff, "Attributes table" },
	{  3,   1, 6, 0x001, 0x3ff, "Access" },
	{  4,   1, 7, 0x0e1, 0x3ff, "Alarms table" },
	{  5,   1, 7, 0x0e1, 0x3ff, "AVCs table" },
	{  6,   4, 2, 0x001, 0x3ff, "Actions" },
	{  7,   2, 7, 0x0e1, 0x3ff, "Instances table" },
	{  8,   1, 6, 0x001, 0x3ff, "Support" },
};
static const struct me_attr fa_288[] = {
	{  1,  25,   0, 1, 0, "Name" },
	{  2,   2,  25, 1, 0, "Attributes table" },
	{  3,   1,  27, 1, 0, "Access" },
	{  4,   1,  28, 1, 0, "Alarms table" },
	{  5,   1,  29, 1, 0, "AVCs table" },
	{  6,   4,  30, 1, 0, "Actions" },
	{  7,   2,  34, 1, 0, "Instances table" },
	{  8,   1,  36, 1, 0, "Support" },
};
static const struct me_class fb_288 = {
	.class_id = 288, .name = "Managed entity", .attrs = fa_288, .nattr = 8, .data_size = 37, .sbc_mask = 0x0000,
	.actions = { [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_289[] = {
	{  1,  25, 5, 0x081, 0x3ff, "Name" },
	{  2,   2, 4, 0x001, 0x3ff, "Size" },
	{  3,   1, 6, 0x001, 0x3ff, "Access" },
	{  4,   1, 6, 0x001, 0x3ff, "Format" },
	{  5,   4, 4, 0x001, 0x3ff, "Lower limit" },
	{  6,   4, 4, 0x001, 0x3ff, "Upper limit" },
	{  7,   4, 2, 0x001, 0x3ff, "Bit field" },
	{  8,   2, 7, 0x0e1, 0x3ff, "Code points table" },
	{  9,   1, 6, 0x001, 0x3ff, "Support" },
};
static const struct me_attr fa_289[] = {
	{  1,  25,   0, 1, 0, "Name" },
	{  2,   2,  25, 1, 0, "Size" },
	{  3,   1,  27, 1, 0, "Access" },
	{  4,   1,  28, 1, 0, "Format" },
	{  5,   4,  29, 1, 0, "Lower limit" },
	{  6,   4,  33, 1, 0, "Upper limit" },
	{  7,   4,  37, 1, 0, "Bit field" },
	{  8,   2,  41, 1, 0, "Code points table" },
	{  9,   1,  43, 1, 0, "Support" },
};
static const struct me_class fb_289 = {
	.class_id = 289, .name = "Attribute", .attrs = fa_289, .nattr = 9, .data_size = 44, .sbc_mask = 0x0000,
	.actions = { [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_290[] = {
	{  1,   1, 4, 0x003, 0x3ff, "Dot1X enable" },
	{  2,   1, 6, 0x002, 0x3ff, "Action register" },
	{  3,   1, 4, 0x311, 0x3ff, "Authenticator PAE state" },
	{  4,   1, 4, 0x311, 0x3ff, "Backend authentication state" },
	{  5,   1, 4, 0x313, 0x3ff, "Admin controlled directions" },
	{  6,   1, 4, 0x311, 0x3ff, "Operational controlled directions" },
	{  7,   1, 4, 0x011, 0x3ff, "Authenticator controlled port status" },
	{  8,   2, 4, 0x313, 0x3ff, "Quiet period" },
	{  9,   2, 4, 0x313, 0x3ff, "Server timeout period" },
	{ 10,   2, 4, 0x311, 0x3ff, "Re-authentication period" },
	{ 11,   1, 4, 0x311, 0x3ff, "Re-authentication enabled" },
	{ 12,   1, 4, 0x313, 0x3ff, "Key transmission enabled" },
};
static const struct me_attr fa_290[] = {
	{  1,   1,   0, 1, 1, "Dot1X enable" },
	{  2,   1,   1, 0, 1, "Action register" },
	{  3,   1,   2, 1, 0, "Authenticator PAE state" },
	{  4,   1,   3, 1, 0, "Backend authentication state" },
	{  5,   1,   4, 1, 1, "Admin controlled directions" },
	{  6,   1,   5, 1, 0, "Operational controlled directions" },
	{  7,   1,   6, 1, 0, "Authenticator controlled port status" },
	{  8,   2,   7, 1, 1, "Quiet period" },
	{  9,   2,   9, 1, 1, "Server timeout period" },
	{ 10,   2,  11, 1, 0, "Re-authentication period" },
	{ 11,   1,  13, 1, 0, "Re-authentication enabled" },
	{ 12,   1,  14, 1, 1, "Key transmission enabled" },
};
static const struct me_class fb_290 = {
	.class_id = 290, .name = "Dot1X port extension package", .attrs = fa_290, .nattr = 12, .data_size = 15, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_296[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x201, 0x3ff, "Drop events" },
	{  4,   4, 4, 0x001, 0x3ff, "Octets" },
	{  5,   4, 4, 0x001, 0x3ff, "Packets" },
	{  6,   4, 4, 0x001, 0x3ff, "Broadcast packets" },
	{  7,   4, 4, 0x001, 0x3ff, "Multicast packets" },
	{  8,   4, 4, 0x001, 0x3ff, "Undersize packets" },
	{  9,   4, 4, 0x001, 0x3ff, "Fragments" },
	{ 10,   4, 4, 0x001, 0x3ff, "Jabbers" },
	{ 11,   4, 4, 0x001, 0x3ff, "Packets 64 octets" },
	{ 12,   4, 4, 0x001, 0x3ff, "Packets 65 to 127 octets" },
	{ 13,   4, 4, 0x001, 0x3ff, "Packets 128 to 255 octets" },
	{ 14,   4, 4, 0x001, 0x3ff, "Packets 256 to 511 octets" },
	{ 15,   4, 4, 0x001, 0x3ff, "Packets 512 to 1023 octets" },
	{ 16,   4, 4, 0x001, 0x3ff, "Packets 1024 to 1518 octets" },
};
static const struct me_attr fa_296[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Drop events" },
	{  4,   4,   7, 1, 0, "Octets" },
	{  5,   4,  11, 1, 0, "Packets" },
	{  6,   4,  15, 1, 0, "Broadcast packets" },
	{  7,   4,  19, 1, 0, "Multicast packets" },
	{  8,   4,  23, 1, 0, "Undersize packets" },
	{  9,   4,  27, 1, 0, "Fragments" },
	{ 10,   4,  31, 1, 0, "Jabbers" },
	{ 11,   4,  35, 1, 0, "Packets 64 octets" },
	{ 12,   4,  39, 1, 0, "Packets 65 to 127 octets" },
	{ 13,   4,  43, 1, 0, "Packets 128 to 255 octets" },
	{ 14,   4,  47, 1, 0, "Packets 256 to 511 octets" },
	{ 15,   4,  51, 1, 0, "Packets 512 to 1023 octets" },
	{ 16,   4,  55, 1, 0, "Packets 1024 to 1518 octets" },
};
static const struct me_class fb_296 = {
	.class_id = 296, .name = "Ethernet performance monitoring history data 3", .attrs = fa_296, .nattr = 16, .data_size = 59, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_297[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Max ports" },
	{  2,  16, 5, 0x081, 0x3ff, "Port list 1" },
	{  3,  16, 5, 0x091, 0x3ff, "Port list 2" },
	{  4,  16, 5, 0x091, 0x3ff, "Port list 3" },
	{  5,  16, 5, 0x091, 0x3ff, "Port list 4" },
	{  6,  16, 5, 0x091, 0x3ff, "Port list 5" },
	{  7,  16, 5, 0x091, 0x3ff, "Port list 6" },
	{  8,  16, 5, 0x091, 0x3ff, "Port list 7" },
	{  9,  16, 5, 0x091, 0x3ff, "Port list 8" },
};
static const struct me_attr fa_297[] = {
	{  1,   1,   0, 1, 0, "Max ports" },
	{  2,  16,   1, 1, 0, "Port list 1" },
	{  3,  16,  17, 1, 0, "Port list 2" },
	{  4,  16,  33, 1, 0, "Port list 3" },
	{  5,  16,  49, 1, 0, "Port list 4" },
	{  6,  16,  65, 1, 0, "Port list 5" },
	{  7,  16,  81, 1, 0, "Port list 6" },
	{  8,  16,  97, 1, 0, "Port list 7" },
	{  9,  16, 113, 1, 0, "Port list 8" },
};
static const struct me_class fb_297 = {
	.class_id = 297, .name = "Port mapping package", .attrs = fa_297, .nattr = 9, .data_size = 129, .sbc_mask = 0x0000,
	.actions = { [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_298[] = {
	{  1,   2, 1, 0x007, 0x3ff, "Parent ME pointer" },
	{  2,   1, 6, 0x007, 0x3ff, "TP type" },
	{  3,   2, 1, 0x017, 0x3ff, "Upstream unicast flood rate pointer" },
	{  4,   2, 1, 0x417, 0x3ff, "Upstream broadcast rate pointer" },
	{  5,   2, 1, 0x417, 0x3ff, "Upstream multicast payload rate pointer" },
};
static const struct me_attr fa_298[] = {
	{  1,   2,   0, 1, 1, "Parent ME pointer" },
	{  2,   1,   2, 1, 1, "TP type" },
	{  3,   2,   3, 1, 1, "Upstream unicast flood rate pointer" },
	{  4,   2,   5, 1, 1, "Upstream broadcast rate pointer" },
	{  5,   2,   7, 1, 1, "Upstream multicast payload rate pointer" },
};
static const struct me_class fb_298 = {
	.class_id = 298, .name = "Dot1 rate limiter", .attrs = fa_298, .nattr = 5, .data_size = 9, .sbc_mask = 0xf800,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_299[] = {
	{  1,   1, 4, 0x207, 0x3ff, "MD level" },
	{  2,   1, 6, 0x207, 0x3ff, "MD name format" },
	{  3,  25, 5, 0x283, 0x3ff, "MD name 1" },
	{  4,  25, 5, 0x283, 0x3ff, "MD name 2" },
	{  5,   1, 6, 0x207, 0x3ff, "MHF creation" },
	{  6,   1, 6, 0x207, 0x3ff, "Sender id permission" },
};
static const struct me_attr fa_299[] = {
	{  1,   1,   0, 1, 1, "MD level" },
	{  2,   1,   1, 1, 1, "MD name format" },
	{  3,  25,   2, 1, 1, "MD name 1" },
	{  4,  25,  27, 1, 1, "MD name 2" },
	{  5,   1,  52, 1, 1, "MHF creation" },
	{  6,   1,  53, 1, 1, "Sender id permission" },
};
static const struct me_class fb_299 = {
	.class_id = 299, .name = "Dot1ag maintenance domain", .attrs = fa_299, .nattr = 6, .data_size = 54, .sbc_mask = 0xcc00,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_300[] = {
	{  1,   2, 1, 0x207, 0x3ff, "MD pointer" },
	{  2,   1, 6, 0x207, 0x3ff, "Short MA name format" },
	{  3,  25, 5, 0x283, 0x3ff, "Short MA name 1" },
	{  4,  25, 5, 0x283, 0x3ff, "Short MA name 2" },
	{  5,   1, 6, 0x207, 0x3ff, "CCM interval" },
	{  6,  24, 5, 0x283, 0x3ff, "Associated VLANs" },
	{  7,   1, 6, 0x207, 0x3ff, "MHF creation" },
	{  8,   1, 6, 0x207, 0x3ff, "Sender id permission" },
};
static const struct me_attr fa_300[] = {
	{  1,   2,   0, 1, 1, "MD pointer" },
	{  2,   1,   2, 1, 1, "Short MA name format" },
	{  3,  25,   3, 1, 1, "Short MA name 1" },
	{  4,  25,  28, 1, 1, "Short MA name 2" },
	{  5,   1,  53, 1, 1, "CCM interval" },
	{  6,  24,  54, 1, 1, "Associated VLANs" },
	{  7,   1,  78, 1, 1, "MHF creation" },
	{  8,   1,  79, 1, 1, "Sender id permission" },
};
static const struct me_class fb_300 = {
	.class_id = 300, .name = "Dot1ag maintenance association", .attrs = fa_300, .nattr = 8, .data_size = 80, .sbc_mask = 0xcb00,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_301[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Layer 2 type" },
	{  2,   1, 4, 0x203, 0x3ff, "Catchall level" },
	{  3,   1, 6, 0x203, 0x3ff, "Catchall MHF creation" },
	{  4,   1, 6, 0x203, 0x3ff, "Catchall sender id permission" },
	{  5,  29, 7, 0x2e3, 0x3ff, "Default MD level table" },
};
static const struct me_attr fa_301[] = {
	{  1,   1,   0, 1, 0, "Layer 2 type" },
	{  2,   1,   1, 1, 1, "Catchall level" },
	{  3,   1,   2, 1, 1, "Catchall MHF creation" },
	{  4,   1,   3, 1, 1, "Catchall sender id permission" },
	{  5,  29,   4, 1, 1, "Default MD level table" },
};
static const struct me_class fb_301 = {
	.class_id = 301, .name = "Dot1ag default MD level", .attrs = fa_301, .nattr = 5, .data_size = 33, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_302[] = {
	{  1,   2, 1, 0x207, 0x3ff, "Layer 2 entity pointer" },
	{  2,   1, 6, 0x207, 0x3ff, "Layer 2 type" },
	{  3,   2, 1, 0x207, 0x3ff, "MA pointer" },
	{  4,   2, 4, 0x207, 0x3ff, "MEP ID" },
	{  5,   1, 2, 0x207, 0x3ff, "MEP control" },
	{  6,   2, 4, 0x207, 0x3ff, "Primary VLAN" },
	{  7,   1, 4, 0x203, 0x3ff, "Administrative state" },
	{  8,   1, 4, 0x207, 0x3ff, "CCM and LTM priority" },
	{  9,   8, 5, 0x287, 0x3ff, "Egress identifier" },
	{ 10,  24, 5, 0x283, 0x3ff, "Peer MEP IDs" },
	{ 11,   1, 2, 0x207, 0x3ff, "ETH AIS control" },
	{ 12,   1, 6, 0x207, 0x3ff, "Fault alarm threshold" },
	{ 13,   2, 4, 0x203, 0x3ff, "Alarm declaration soak time" },
	{ 14,   2, 4, 0x203, 0x3ff, "Alarm clear soak time" },
};
static const struct me_attr fa_302[] = {
	{  1,   2,   0, 1, 1, "Layer 2 entity pointer" },
	{  2,   1,   2, 1, 1, "Layer 2 type" },
	{  3,   2,   3, 1, 1, "MA pointer" },
	{  4,   2,   5, 1, 1, "MEP ID" },
	{  5,   1,   7, 1, 1, "MEP control" },
	{  6,   2,   8, 1, 1, "Primary VLAN" },
	{  7,   1,  10, 1, 1, "Administrative state" },
	{  8,   1,  11, 1, 1, "CCM and LTM priority" },
	{  9,   8,  12, 1, 1, "Egress identifier" },
	{ 10,  24,  20, 1, 1, "Peer MEP IDs" },
	{ 11,   1,  44, 1, 1, "ETH AIS control" },
	{ 12,   1,  45, 1, 1, "Fault alarm threshold" },
	{ 13,   2,  46, 1, 1, "Alarm declaration soak time" },
	{ 14,   2,  48, 1, 1, "Alarm clear soak time" },
};
static const struct me_class fb_302 = {
	.class_id = 302, .name = "Dot1ag MEP", .attrs = fa_302, .nattr = 14, .data_size = 50, .sbc_mask = 0xfdb0,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_303[] = {
	{  1,   6, 5, 0x281, 0x3ff, "MEP MAC address" },
	{  2,   1, 4, 0x201, 0x3ff, "Fault notification generator state" },
	{  3,   1, 4, 0x201, 0x3ff, "Highest priority defect observed" },
	{  4,   1, 2, 0x201, 0x3ff, "Current defects" },
	{  5,   1, 7, 0x2e1, 0x3ff, "Last received errored CCM table" },
	{  6,   1, 7, 0x2e1, 0x3ff, "Last received xcon CCM table" },
	{  7,   4, 4, 0x201, 0x3ff, "Out of sequence CCMs count" },
	{  8,   4, 4, 0x201, 0x3ff, "CCMs transmitted count" },
	{  9,   4, 4, 0x201, 0x3ff, "Unexpected LTRs count" },
	{ 10,   4, 4, 0x201, 0x3ff, "LBRs transmitted count" },
	{ 11,   4, 4, 0x201, 0x3ff, "Next loopback transaction identifier" },
	{ 12,   4, 4, 0x201, 0x3ff, "Next link trace transaction identifier" },
};
static const struct me_attr fa_303[] = {
	{  1,   6,   0, 1, 0, "MEP MAC address" },
	{  2,   1,   6, 1, 0, "Fault notification generator state" },
	{  3,   1,   7, 1, 0, "Highest priority defect observed" },
	{  4,   1,   8, 1, 0, "Current defects" },
	{  5,   1,   9, 1, 0, "Last received errored CCM table" },
	{  6,   1,  10, 1, 0, "Last received xcon CCM table" },
	{  7,   4,  11, 1, 0, "Out of sequence CCMs count" },
	{  8,   4,  15, 1, 0, "CCMs transmitted count" },
	{  9,   4,  19, 1, 0, "Unexpected LTRs count" },
	{ 10,   4,  23, 1, 0, "LBRs transmitted count" },
	{ 11,   4,  27, 1, 0, "Next loopback transaction identifier" },
	{ 12,   4,  31, 1, 0, "Next link trace transaction identifier" },
};
static const struct me_class fb_303 = {
	.class_id = 303, .name = "Dot1ag MEP status", .attrs = fa_303, .nattr = 12, .data_size = 35, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_304[] = {
	{  1,  17, 7, 0x2e1, 0x3ff, "RMEP 1 database table" },
	{  2,  17, 7, 0x2e1, 0x3ff, "RMEP 2 database table" },
	{  3,  17, 7, 0x2e1, 0x3ff, "RMEP 3 database table" },
	{  4,  17, 7, 0x2e1, 0x3ff, "RMEP 4 database table" },
	{  5,  17, 7, 0x2e1, 0x3ff, "RMEP 5 database table" },
	{  6,  17, 7, 0x2e1, 0x3ff, "RMEP 6 database table" },
	{  7,  17, 7, 0x2e1, 0x3ff, "RMEP 7 database table" },
	{  8,  17, 7, 0x2e1, 0x3ff, "RMEP 8 database table" },
	{  9,  17, 7, 0x2e1, 0x3ff, "RMEP 9 database table" },
	{ 10,  17, 7, 0x2e1, 0x3ff, "RMEP 10 database table" },
	{ 11,  17, 7, 0x2e1, 0x3ff, "RMEP 11 database table" },
	{ 12,  17, 7, 0x2e1, 0x3ff, "RMEP 12 database table" },
};
static const struct me_attr fa_304[] = {
	{  1,  17,   0, 1, 0, "RMEP 1 database table" },
	{  2,  17,  17, 1, 0, "RMEP 2 database table" },
	{  3,  17,  34, 1, 0, "RMEP 3 database table" },
	{  4,  17,  51, 1, 0, "RMEP 4 database table" },
	{  5,  17,  68, 1, 0, "RMEP 5 database table" },
	{  6,  17,  85, 1, 0, "RMEP 6 database table" },
	{  7,  17, 102, 1, 0, "RMEP 7 database table" },
	{  8,  17, 119, 1, 0, "RMEP 8 database table" },
	{  9,  17, 136, 1, 0, "RMEP 9 database table" },
	{ 10,  17, 153, 1, 0, "RMEP 10 database table" },
	{ 11,  17, 170, 1, 0, "RMEP 11 database table" },
	{ 12,  17, 187, 1, 0, "RMEP 12 database table" },
};
static const struct me_class fb_304 = {
	.class_id = 304, .name = "Dot1ag MEP CCM database", .attrs = fa_304, .nattr = 12, .data_size = 204, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_305[] = {
	{  1,   1, 6, 0x201, 0x3ff, "Layer 2 type" },
	{  2,  18, 7, 0x2e1, 0x3ff, "MP status table" },
	{  3,   5, 7, 0x2e1, 0x3ff, "Configuration error list table" },
};
static const struct me_attr fa_305[] = {
	{  1,   1,   0, 1, 0, "Layer 2 type" },
	{  2,  18,   1, 1, 0, "MP status table" },
	{  3,   5,  19, 1, 0, "Configuration error list table" },
};
static const struct me_class fb_305 = {
	.class_id = 305, .name = "Dot1ag CFM stack", .attrs = fa_305, .nattr = 3, .data_size = 24, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_306[] = {
	{  1,   1, 4, 0x203, 0x3ff, "Chassis id length" },
	{  2,   1, 6, 0x203, 0x3ff, "Chassis id subtype" },
	{  3,  25, 5, 0x283, 0x3ff, "Chassis id part 1" },
	{  4,  25, 5, 0x283, 0x3ff, "Chassis id part 2" },
	{  5,   1, 4, 0x203, 0x3ff, "Management address domain length" },
	{  6,  25, 5, 0x283, 0x3ff, "Management address domain 1" },
	{  7,  25, 5, 0x283, 0x3ff, "Management address domain 2" },
	{  8,   1, 4, 0x203, 0x3ff, "Management address length" },
	{  9,  25, 5, 0x283, 0x3ff, "Management address 1" },
	{ 10,  25, 5, 0x283, 0x3ff, "Management address 2" },
};
static const struct me_attr fa_306[] = {
	{  1,   1,   0, 1, 1, "Chassis id length" },
	{  2,   1,   1, 1, 1, "Chassis id subtype" },
	{  3,  25,   2, 1, 1, "Chassis id part 1" },
	{  4,  25,  27, 1, 1, "Chassis id part 2" },
	{  5,   1,  52, 1, 1, "Management address domain length" },
	{  6,  25,  53, 1, 1, "Management address domain 1" },
	{  7,  25,  78, 1, 1, "Management address domain 2" },
	{  8,   1, 103, 1, 1, "Management address length" },
	{  9,  25, 104, 1, 1, "Management address 1" },
	{ 10,  25, 129, 1, 1, "Management address 2" },
};
static const struct me_class fb_306 = {
	.class_id = 306, .name = "Dot1ag chassis-management info", .attrs = fa_306, .nattr = 10, .data_size = 154, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_309[] = {
	{  1,   1, 6, 0x007, 0x3ff, "IGMP version" },
	{  2,   1, 4, 0x007, 0x3ff, "IGMP function" },
	{  3,   1, 4, 0x007, 0x3ff, "Immediate leave" },
	{  4,   2, 4, 0x017, 0x3ff, "Upstream IGMP TCI" },
	{  5,   1, 6, 0x017, 0x3ff, "Upstream IGMP tag control" },
	{  6,   4, 4, 0x017, 0x3ff, "Upstream IGMP rate" },
	{  7,  24, 7, 0x0e3, 0x3ff, "Dynamic access control list table" },
	{  8,  24, 7, 0x0e3, 0x3ff, "Static access control list table" },
	{  9,  10, 7, 0x0f1, 0x3ff, "Lost groups list table" },
	{ 10,   1, 4, 0x217, 0x3ff, "Robustness" },
	{ 11,   4, 5, 0x297, 0x3ff, "Querier IP address" },
	{ 12,   4, 4, 0x217, 0x3ff, "Query interval" },
	{ 13,   4, 4, 0x217, 0x3ff, "Query max response time" },
	{ 14,   4, 4, 0x213, 0x3ff, "Last member query interval" },
	{ 15,   1, 4, 0x213, 0x3ff, "Unauthorized join request behaviour" },
	{ 16,   3, 5, 0x097, 0x3ff, "Downstream IGMP and multicast TCI" },
};
static const struct me_attr fa_309[] = {
	{  1,   1,   0, 1, 1, "IGMP version" },
	{  2,   1,   1, 1, 1, "IGMP function" },
	{  3,   1,   2, 1, 1, "Immediate leave" },
	{  4,   2,   3, 1, 1, "Upstream IGMP TCI" },
	{  5,   1,   5, 1, 1, "Upstream IGMP tag control" },
	{  6,   4,   6, 1, 1, "Upstream IGMP rate" },
	{  7,  24,  10, 1, 1, "Dynamic access control list table" },
	{  8,  24,  34, 1, 1, "Static access control list table" },
	{  9,  10,  58, 1, 0, "Lost groups list table" },
	{ 10,   1,  68, 1, 1, "Robustness" },
	{ 11,   4,  69, 1, 1, "Querier IP address" },
	{ 12,   4,  73, 1, 1, "Query interval" },
	{ 13,   4,  77, 1, 1, "Query max response time" },
	{ 14,   4,  81, 1, 1, "Last member query interval" },
	{ 15,   1,  85, 1, 1, "Unauthorized join request behaviour" },
	{ 16,   3,  86, 1, 1, "Downstream IGMP and multicast TCI" },
};
static const struct me_class fb_309 = {
	.class_id = 309, .name = "Multicast operations profile", .attrs = fa_309, .nattr = 16, .data_size = 89, .sbc_mask = 0xfc79,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_310[] = {
	{  1,   1, 6, 0x407, 0x3ff, "ME type" },
	{  2,   2, 1, 0x007, 0x3ff, "Multicast operations profile pointer" },
	{  3,   2, 4, 0x017, 0x3ff, "Max simultaneous groups" },
	{  4,   4, 4, 0x217, 0x3ff, "Max multicast bandwidth" },
	{  5,   1, 4, 0x217, 0x3ff, "Bandwidth enforcement" },
	{  6,  20, 7, 0x2f3, 0x300, "Multicast service package table" },
	{  7,  22, 7, 0x2f3, 0x300, "Allowed preview groups table" },   /* later G.988 */
};
static const struct me_attr fa_310[] = {
	{  1,   1,   0, 1, 1, "ME type" },
	{  2,   2,   1, 1, 1, "Multicast operations profile pointer" },
	{  3,   2,   3, 1, 1, "Max simultaneous groups" },
	{  4,   4,   5, 1, 1, "Max multicast bandwidth" },
	{  5,   1,   9, 1, 1, "Bandwidth enforcement" },
	{  6,  20,  10, 1, 1, "Multicast service package table" },
	{  7,  22,  30, 1, 1, "Allowed preview groups table" },
};
static const struct me_class fb_310 = {
	.class_id = 310, .name = "Multicast subscriber config info", .attrs = fa_310, .nattr = 7, .data_size = 52, .sbc_mask = 0xf800,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_311[] = {
	{  1,   1, 6, 0x407, 0x3ff, "ME type" },
	{  2,   4, 4, 0x011, 0x3ff, "Current multicast bandwidth" },
	{  3,   4, 4, 0x011, 0x3ff, "Join messages counter" },
	{  4,   4, 4, 0x011, 0x3ff, "Bandwidth exceeded counter" },
	{  5,  24, 7, 0x0e1, 0x3ff, "IPv4 active group list table" },
	{  6,  58, 7, 0x0f1, 0x300, "IPv6 active group list table" },
};
static const struct me_attr fa_311[] = {
	{  1,   1,   0, 1, 1, "ME type" },
	{  2,   4,   1, 1, 0, "Current multicast bandwidth" },
	{  3,   4,   5, 1, 0, "Join messages counter" },
	{  4,   4,   9, 1, 0, "Bandwidth exceeded counter" },
	{  5,  24,  13, 1, 0, "IPv4 active group list table" },
	{  6,  58,  37, 1, 0, "IPv6 active group list table" },
};
static const struct me_class fb_311 = {
	.class_id = 311, .name = "Multicast subscriber monitor", .attrs = fa_311, .nattr = 6, .data_size = 95, .sbc_mask = 0x8000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_312[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "Corrected bytes" },
	{  4,   4, 4, 0x001, 0x3ff, "Corrected code words" },
	{  5,   4, 4, 0x001, 0x3ff, "Uncorrectable code words" },
	{  6,   4, 4, 0x001, 0x3ff, "Total code words" },
	{  7,   2, 4, 0x201, 0x3ff, "FEC seconds" },
};
static const struct me_attr fa_312[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Corrected bytes" },
	{  4,   4,   7, 1, 0, "Corrected code words" },
	{  5,   4,  11, 1, 0, "Uncorrectable code words" },
	{  6,   4,  15, 1, 0, "Total code words" },
	{  7,   2,  19, 1, 0, "FEC seconds" },
};
static const struct me_class fb_312 = {
	.class_id = 312, .name = "FEC performance monitoring history data", .attrs = fa_312, .nattr = 7, .data_size = 21, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_321[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "Drop events" },
	{  4,   4, 4, 0x001, 0x3ff, "Octets" },
	{  5,   4, 4, 0x001, 0x3ff, "Packets" },
	{  6,   4, 4, 0x201, 0x3ff, "Broadcast packets" },
	{  7,   4, 4, 0x201, 0x3ff, "Multicast packets" },
	{  8,   4, 4, 0x201, 0x3ff, "CRC errored packets" },
	{  9,   4, 4, 0x201, 0x3ff, "Undersize packets" },
	{ 10,   4, 4, 0x201, 0x3ff, "Oversize packets" },
	{ 11,   4, 4, 0x001, 0x3ff, "Packets 64 octets" },
	{ 12,   4, 4, 0x001, 0x3ff, "Packets 65 to 127 octets" },
	{ 13,   4, 4, 0x001, 0x3ff, "Packets 128 to 255 octets" },
	{ 14,   4, 4, 0x001, 0x3ff, "Packets 256 to 511 octets" },
	{ 15,   4, 4, 0x001, 0x3ff, "Packets 512 to 1023 octets" },
	{ 16,   4, 4, 0x001, 0x3ff, "Packets 1024 to 1518 octets" },
};
static const struct me_attr fa_321[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Drop events" },
	{  4,   4,   7, 1, 0, "Octets" },
	{  5,   4,  11, 1, 0, "Packets" },
	{  6,   4,  15, 1, 0, "Broadcast packets" },
	{  7,   4,  19, 1, 0, "Multicast packets" },
	{  8,   4,  23, 1, 0, "CRC errored packets" },
	{  9,   4,  27, 1, 0, "Undersize packets" },
	{ 10,   4,  31, 1, 0, "Oversize packets" },
	{ 11,   4,  35, 1, 0, "Packets 64 octets" },
	{ 12,   4,  39, 1, 0, "Packets 65 to 127 octets" },
	{ 13,   4,  43, 1, 0, "Packets 128 to 255 octets" },
	{ 14,   4,  47, 1, 0, "Packets 256 to 511 octets" },
	{ 15,   4,  51, 1, 0, "Packets 512 to 1023 octets" },
	{ 16,   4,  55, 1, 0, "Packets 1024 to 1518 octets" },
};
static const struct me_class fb_321 = {
	.class_id = 321, .name = "Ethernet frame performance monitoring history data downstream", .attrs = fa_321, .nattr = 16, .data_size = 59, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_322[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "Drop events" },
	{  4,   4, 4, 0x001, 0x3ff, "Octets" },
	{  5,   4, 4, 0x001, 0x3ff, "Packets" },
	{  6,   4, 4, 0x001, 0x3ff, "Broadcast packets" },
	{  7,   4, 4, 0x001, 0x3ff, "Multicast packets" },
	{  8,   4, 4, 0x001, 0x3ff, "CRC errored packets" },
	{  9,   4, 4, 0x001, 0x3ff, "Undersize packets" },
	{ 10,   4, 4, 0x001, 0x3ff, "Oversize packets" },
	{ 11,   4, 4, 0x001, 0x3ff, "Packets 64 octets" },
	{ 12,   4, 4, 0x001, 0x3ff, "Packets 65 to 127 octets" },
	{ 13,   4, 4, 0x001, 0x3ff, "Packets 128 to 255 octets" },
	{ 14,   4, 4, 0x001, 0x3ff, "Packets 256 to 511 octets" },
	{ 15,   4, 4, 0x001, 0x3ff, "Packets 512 to 1023 octets" },
	{ 16,   4, 4, 0x001, 0x3ff, "Packets 1024 to 1518 octets" },
};
static const struct me_attr fa_322[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Drop events" },
	{  4,   4,   7, 1, 0, "Octets" },
	{  5,   4,  11, 1, 0, "Packets" },
	{  6,   4,  15, 1, 0, "Broadcast packets" },
	{  7,   4,  19, 1, 0, "Multicast packets" },
	{  8,   4,  23, 1, 0, "CRC errored packets" },
	{  9,   4,  27, 1, 0, "Undersize packets" },
	{ 10,   4,  31, 1, 0, "Oversize packets" },
	{ 11,   4,  35, 1, 0, "Packets 64 octets" },
	{ 12,   4,  39, 1, 0, "Packets 65 to 127 octets" },
	{ 13,   4,  43, 1, 0, "Packets 128 to 255 octets" },
	{ 14,   4,  47, 1, 0, "Packets 256 to 511 octets" },
	{ 15,   4,  51, 1, 0, "Packets 512 to 1023 octets" },
	{ 16,   4,  55, 1, 0, "Packets 1024 to 1518 octets" },
};
static const struct me_class fb_322 = {
	.class_id = 322, .name = "Ethernet frame performance monitoring history data upstream", .attrs = fa_322, .nattr = 16, .data_size = 59, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_329[] = {
	{  1,   1, 4, 0x003, 0x3ff, "Administrative state" },
	{  2,   1, 4, 0x219, 0x3ff, "Operational state" },
	{  3,  25, 5, 0x293, 0x3ff, "Interdomain name" },
	{  4,   2, 1, 0x213, 0x3ff, "TCP/UDP pointer" },
	{  5,   2, 1, 0x201, 0x3ff, "IANA assigned port" },
};
static const struct me_attr fa_329[] = {
	{  1,   1,   0, 1, 1, "Administrative state" },
	{  2,   1,   1, 1, 0, "Operational state" },
	{  3,  25,   2, 1, 1, "Interdomain name" },
	{  4,   2,  27, 1, 1, "TCP/UDP pointer" },
	{  5,   2,  29, 1, 0, "IANA assigned port" },
};
static const struct me_class fb_329 = {
	.class_id = 329, .name = "Virtual Ethernet interface point", .attrs = fa_329, .nattr = 5, .data_size = 31, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_334[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,  16, 5, 0x087, 0x3ff, "Control block" },
	{  3,   4, 4, 0x001, 0x3ff, "Drop events" },
	{  4,   4, 4, 0x001, 0x3ff, "Octets" },
	{  5,   4, 4, 0x001, 0x3ff, "Frames" },
	{  6,   4, 4, 0x001, 0x3ff, "Broadcast frames" },
	{  7,   4, 4, 0x001, 0x3ff, "Multicast frames" },
	{  8,   4, 4, 0x001, 0x3ff, "CRC errored frames" },
	{  9,   4, 4, 0x001, 0x3ff, "Undersize frames" },
	{ 10,   4, 4, 0x001, 0x3ff, "Oversize frames" },
	{ 11,   4, 4, 0x001, 0x3ff, "Frames 64 octets" },
	{ 12,   4, 4, 0x001, 0x3ff, "Frames 65 to 127 octets" },
	{ 13,   4, 4, 0x001, 0x3ff, "Frames 128 to 255 octets" },
	{ 14,   4, 4, 0x001, 0x3ff, "Frames 256 to 511 octets" },
	{ 15,   4, 4, 0x001, 0x3ff, "Frames 512 to 1023 octets" },
	{ 16,   4, 4, 0x001, 0x3ff, "Frames 1024 to 1518 octets" },
};
static const struct me_attr fa_334[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,  16,   1, 1, 1, "Control block" },
	{  3,   4,  17, 1, 0, "Drop events" },
	{  4,   4,  21, 1, 0, "Octets" },
	{  5,   4,  25, 1, 0, "Frames" },
	{  6,   4,  29, 1, 0, "Broadcast frames" },
	{  7,   4,  33, 1, 0, "Multicast frames" },
	{  8,   4,  37, 1, 0, "CRC errored frames" },
	{  9,   4,  41, 1, 0, "Undersize frames" },
	{ 10,   4,  45, 1, 0, "Oversize frames" },
	{ 11,   4,  49, 1, 0, "Frames 64 octets" },
	{ 12,   4,  53, 1, 0, "Frames 65 to 127 octets" },
	{ 13,   4,  57, 1, 0, "Frames 128 to 255 octets" },
	{ 14,   4,  61, 1, 0, "Frames 256 to 511 octets" },
	{ 15,   4,  65, 1, 0, "Frames 512 to 1023 octets" },
	{ 16,   4,  69, 1, 0, "Frames 1024 to 1518 octets" },
};
static const struct me_class fb_334 = {
	.class_id = 334, .name = "Ethernet frame extended PM", .attrs = fa_334, .nattr = 16, .data_size = 73, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_336[] = {
	{  1,   1, 2, 0x001, 0x3ff, "Power reduction management capability" },
	{  2,   1, 6, 0x003, 0x3ff, "Power reduction management mode" },
	{  3,   2, 4, 0x001, 0x3ff, "Itransinit" },
	{  4,   2, 4, 0x001, 0x3ff, "Itxinit" },
	{  5,   4, 4, 0x003, 0x3ff, "Maximum sleep interval" },
	{  6,   4, 4, 0x003, 0x3ff, "Minimum aware interval" },
	{  7,   2, 4, 0x003, 0x3ff, "Minimum active held interval" },
	{  8,   8, 4, 0x003, 0x3ff, "Maximum sleep interval extension" },
};
static const struct me_attr fa_336[] = {
	{  1,   1,   0, 1, 0, "Power reduction management capability" },
	{  2,   1,   1, 1, 1, "Power reduction management mode" },
	{  3,   2,   2, 1, 0, "Itransinit" },
	{  4,   2,   4, 1, 0, "Itxinit" },
	{  5,   4,   6, 1, 1, "Maximum sleep interval" },
	{  6,   4,  10, 1, 1, "Minimum aware interval" },
	{  7,   2,  14, 1, 1, "Minimum active held interval" },
	{  8,   8,  16, 1, 1, "Maximum sleep interval extension" },
};
static const struct me_class fb_336 = {
	.class_id = 336, .name = "ONU dynamic power management control", .attrs = fa_336, .nattr = 8, .data_size = 24, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_341[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x001, 0x3ff, "Transmitted GEM frames" },
	{  4,   4, 4, 0x001, 0x3ff, "Received GEM frames" },
	{  5,   8, 4, 0x001, 0x3ff, "Received payload bytes" },
	{  6,   8, 4, 0x001, 0x3ff, "Transmitted payload bytes" },
	{  7,   4, 4, 0x001, 0x3ff, "Encryption key errors" },   /* later G.988 */
};
static const struct me_attr fa_341[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Transmitted GEM frames" },
	{  4,   4,   7, 1, 0, "Received GEM frames" },
	{  5,   8,  11, 1, 0, "Received payload bytes" },
	{  6,   8,  19, 1, 0, "Transmitted payload bytes" },
	{  7,   4,  27, 1, 0, "Encryption key errors" },
};
static const struct me_class fb_341 = {
	.class_id = 341, .name = "GEM port network CTP performance monitoring history data", .attrs = fa_341, .nattr = 7, .data_size = 31, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_343[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,   2, 1, 0x007, 0x3ff, "Threshold data 1/2 id" },
	{  3,   4, 4, 0x201, 0x3ff, "Doze time" },
	{  4,   4, 4, 0x201, 0x3ff, "Cyclic sleep time" },
	{  5,   4, 4, 0x201, 0x3ff, "Energy consumed" },
};
static const struct me_attr fa_343[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,   2,   1, 1, 1, "Threshold data 1/2 id" },
	{  3,   4,   3, 1, 0, "Doze time" },
	{  4,   4,   7, 1, 0, "Cyclic sleep time" },
	{  5,   4,  11, 1, 0, "Energy consumed" },
};
static const struct me_class fb_343 = {
	.class_id = 343, .name = "Energy consumption performance monitoring history data", .attrs = fa_343, .nattr = 5, .data_size = 15, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_347[] = {
	{  1,   1, 4, 0x403, 0x3ff, "IP options" },
	{  2,   6, 5, 0x081, 0x3ff, "MAC address" },
	{  3,  25, 5, 0x083, 0x3ff, "ONU identifier" },
	{  4,  16, 5, 0x081, 0x3ff, "IPv6 link local address" },
	{  5,  16, 5, 0x083, 0x3ff, "IPv6 address" },
	{  6,  16, 5, 0x083, 0x3ff, "Default router" },
	{  7,  16, 5, 0x083, 0x3ff, "Primary DNS" },
	{  8,  16, 5, 0x083, 0x3ff, "Secondary DNS" },
	{  9,  24, 7, 0x2e1, 0x3ff, "Current address table" },
	{ 10,  16, 7, 0x2e1, 0x3ff, "Current default router table" },
	{ 11,  16, 7, 0x2e1, 0x3ff, "Current DNS table" },
	{ 12,  25, 5, 0x081, 0x3ff, "DUID" },
	{ 13,  17, 5, 0x083, 0x3ff, "On-link prefix" },
	{ 14,  26, 7, 0x2e1, 0x3ff, "Current on-link prefix table" },
	{ 15,   2, 4, 0x013, 0x3ff, "Relay agent options" },   /* G.988 */
};
static const struct me_attr fa_347[] = {
	{  1,   1,   0, 1, 1, "IP options" },
	{  2,   6,   1, 1, 0, "MAC address" },
	{  3,  25,   7, 1, 1, "ONU identifier" },
	{  4,  16,  32, 1, 0, "IPv6 link local address" },
	{  5,  16,  48, 1, 1, "IPv6 address" },
	{  6,  16,  64, 1, 1, "Default router" },
	{  7,  16,  80, 1, 1, "Primary DNS" },
	{  8,  16,  96, 1, 1, "Secondary DNS" },
	{  9,  24, 112, 1, 0, "Current address table" },
	{ 10,  16, 136, 1, 0, "Current default router table" },
	{ 11,  16, 152, 1, 0, "Current DNS table" },
	{ 12,  25, 168, 1, 0, "DUID" },
	{ 13,  17, 193, 1, 1, "On-link prefix" },
	{ 14,  26, 210, 1, 0, "Current on-link prefix table" },
	{ 15,   2, 236, 1, 1, "Relay agent options" },
};
static const struct me_class fb_347 = {
	.class_id = 347, .name = "IPv6 host config data", .attrs = fa_347, .nattr = 15, .data_size = 238, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_349[] = {
	{  1,   2, 4, 0x001, 0x3ff, "PoE capabilities" },
	{  2,   1, 4, 0x003, 0x3ff, "Power pair pinout control" },
	{  3,   1, 4, 0x001, 0x3ff, "Operational state" },
	{  4,   1, 4, 0x001, 0x3ff, "Power detection status" },
	{  5,   1, 4, 0x001, 0x3ff, "Power classification status" },
	{  6,   1, 4, 0x003, 0x3ff, "Power priority" },
	{  7,   2, 4, 0x001, 0x3ff, "Invalid signature counter" },
	{  8,   2, 4, 0x001, 0x3ff, "Power denied counter" },
	{  9,   2, 4, 0x001, 0x3ff, "Overload counter" },
	{ 10,   2, 4, 0x001, 0x3ff, "Short counter" },
	{ 11,   2, 4, 0x001, 0x3ff, "MPS absent counter" },
	{ 12,   1, 4, 0x003, 0x3ff, "PSE class control" },
};
static const struct me_attr fa_349[] = {
	{  1,   2,   0, 1, 0, "PoE capabilities" },
	{  2,   1,   2, 1, 1, "Power pair pinout control" },
	{  3,   1,   3, 1, 0, "Operational state" },
	{  4,   1,   4, 1, 0, "Power detection status" },
	{  5,   1,   5, 1, 0, "Power classification status" },
	{  6,   1,   6, 1, 1, "Power priority" },
	{  7,   2,   7, 1, 0, "Invalid signature counter" },
	{  8,   2,   9, 1, 0, "Power denied counter" },
	{  9,   2,  11, 1, 0, "Overload counter" },
	{ 10,   2,  13, 1, 0, "Short counter" },
	{ 11,   2,  15, 1, 0, "MPS absent counter" },
	{ 12,   1,  17, 1, 1, "PSE class control" },
};
static const struct me_class fb_349 = {
	.class_id = 349, .name = "PoE control", .attrs = fa_349, .nattr = 12, .data_size = 18, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_425[] = {
	{  1,   1, 4, 0x001, 0x3ff, "Interval end time" },
	{  2,  16, 5, 0x087, 0x3ff, "Control block" },
	{  3,   8, 4, 0x001, 0x3ff, "Drop events" },
	{  4,   8, 4, 0x001, 0x3ff, "Octets" },
	{  5,   8, 4, 0x001, 0x3ff, "Frames" },
	{  6,   8, 4, 0x001, 0x3ff, "Broadcast frames" },
	{  7,   8, 4, 0x001, 0x3ff, "Multicast frames" },
	{  8,   8, 4, 0x001, 0x3ff, "CRC errored frames" },
	{  9,   8, 4, 0x001, 0x3ff, "Undersize frames" },
	{ 10,   8, 4, 0x001, 0x3ff, "Oversize frames" },
	{ 11,   8, 4, 0x001, 0x3ff, "Frames 64 octets" },
	{ 12,   8, 4, 0x001, 0x3ff, "Frames 65 to 127 octets" },
	{ 13,   8, 4, 0x001, 0x3ff, "Frames 128 to 255 octets" },
	{ 14,   8, 4, 0x001, 0x3ff, "Frames 256 to 511 octets" },
	{ 15,   8, 4, 0x001, 0x3ff, "Frames 512 to 1023 octets" },
	{ 16,   8, 4, 0x001, 0x3ff, "Frames 1024 to 1518 octets" },
};
static const struct me_attr fa_425[] = {
	{  1,   1,   0, 1, 0, "Interval end time" },
	{  2,  16,   1, 1, 1, "Control block" },
	{  3,   8,  17, 1, 0, "Drop events" },
	{  4,   8,  25, 1, 0, "Octets" },
	{  5,   8,  33, 1, 0, "Frames" },
	{  6,   8,  41, 1, 0, "Broadcast frames" },
	{  7,   8,  49, 1, 0, "Multicast frames" },
	{  8,   8,  57, 1, 0, "CRC errored frames" },
	{  9,   8,  65, 1, 0, "Undersize frames" },
	{ 10,   8,  73, 1, 0, "Oversize frames" },
	{ 11,   8,  81, 1, 0, "Frames 64 octets" },
	{ 12,   8,  89, 1, 0, "Frames 65 to 127 octets" },
	{ 13,   8,  97, 1, 0, "Frames 128 to 255 octets" },
	{ 14,   8, 105, 1, 0, "Frames 256 to 511 octets" },
	{ 15,   8, 113, 1, 0, "Frames 512 to 1023 octets" },
	{ 16,   8, 121, 1, 0, "Frames 1024 to 1518 octets" },
};
static const struct me_class fb_425 = {
	.class_id = 425, .name = "Ethernet frame extended PM 64-bit", .attrs = fa_425, .nattr = 16, .data_size = 129, .sbc_mask = 0x4000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_65282[] = {
	{  1,   1, 6, 0x007, 0x3ff, "Control mode" },
	{  2,   1, 4, 0x007, 0x3ff, "Number of translation entries" },
	{  3,  24, 5, 0x087, 0x3ff, "VLAN translation table" },
};
static const struct me_attr fa_65282[] = {
	{  1,   1,   0, 1, 1, "Control mode" },
	{  2,   1,   1, 1, 1, "Number of translation entries" },
	{  3,  24,   2, 1, 1, "VLAN translation table" },
};
static const struct me_class fb_65282 = {
	.class_id = 65282, .name = "ZTE extended multicast operations profile", .attrs = fa_65282, .nattr = 3, .data_size = 26, .sbc_mask = 0xe000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_65528[] = {
	{  1,   4, 5, 0x085, 0x3ff, "Operator id" },
	{  2,   2, 6, 0x007, 0x3ff, "Loop detection management" },
	{  3,   2, 6, 0x007, 0x3ff, "Loop port down" },
	{  4,   2, 4, 0x007, 0x3ff, "Loop detection message frequency" },
	{  5,   2, 4, 0x007, 0x3ff, "Loop recovery interval" },
	{  6,   7, 7, 0x0e3, 0x3ff, "Port and VLAN table" },
};
static const struct me_attr fa_65528[] = {
	{  1,   4,   0, 1, 0, "Operator id" },
	{  2,   2,   4, 1, 1, "Loop detection management" },
	{  3,   2,   6, 1, 1, "Loop port down" },
	{  4,   2,   8, 1, 1, "Loop detection message frequency" },
	{  5,   2,  10, 1, 1, "Loop recovery interval" },
	{  6,   7,  12, 1, 1, "Port and VLAN table" },
};
static const struct me_class fb_65528 = {
	.class_id = 65528, .name = "ONU loop detection", .attrs = fa_65528, .nattr = 6, .data_size = 19, .sbc_mask = 0xf800,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_65529[] = {
	{  1,   4, 5, 0x081, 0x3ff, "Attribute 1" },
	{  2,   1, 4, 0x001, 0x3ff, "Attribute 2" },
	{  3,   1, 4, 0x001, 0x3ff, "Attribute 3" },
	{  4,   1, 4, 0x001, 0x3ff, "Attribute 4" },
};
static const struct me_attr fa_65529[] = {
	{  1,   4,   0, 1, 0, "Attribute 1" },
	{  2,   1,   4, 1, 0, "Attribute 2" },
	{  3,   1,   5, 1, 0, "Attribute 3" },
	{  4,   1,   6, 1, 0, "Attribute 4" },
};
static const struct me_class fb_65529 = {
	.class_id = 65529, .name = "Vendor-specific 65529", .attrs = fa_65529, .nattr = 4, .data_size = 7, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_65530[] = {
	{  1,   4, 5, 0x083, 0x3ff, "Operator id" },
	{  2,  24, 5, 0x089, 0x3ff, "Logical ONU ID" },
	{  3,  12, 5, 0x089, 0x3ff, "Logical password" },
	{  4,   1, 6, 0x003, 0x3ff, "Credentials status" },
};
static const struct me_attr fa_65530[] = {
	{  1,   4,   0, 1, 1, "Operator id" },
	{  2,  24,   4, 1, 0, "Logical ONU ID" },
	{  3,  12,  28, 1, 0, "Logical password" },
	{  4,   1,  40, 1, 1, "Credentials status" },
};
static const struct me_class fb_65530 = {
	.class_id = 65530, .name = "LOID authentication", .attrs = fa_65530, .nattr = 4, .data_size = 41, .sbc_mask = 0x0000,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
static const struct omcid_model_attr ma_65531[] = {
	{  1,   1, 6, 0x007, 0x3ff, "IGMP version" },
	{  2,   1, 4, 0x007, 0x3ff, "IGMP function" },
	{  3,   1, 4, 0x007, 0x3ff, "Immediate leave" },
	{  4,   2, 4, 0x017, 0x3ff, "Upstream IGMP TCI" },
	{  5,   1, 6, 0x017, 0x3ff, "Upstream IGMP tag control" },
	{  6,   4, 4, 0x017, 0x3ff, "Upstream IGMP rate" },
	{  7,  30, 7, 0x0e3, 0x3ff, "Dynamic access control list table" },
	{  8,  30, 7, 0x0e3, 0x3ff, "Static access control list table" },
	{  9,  16, 7, 0x0f1, 0x3ff, "Lost groups list table" },
	{ 10,   1, 4, 0x217, 0x3ff, "Robustness" },
	{ 11,  16, 5, 0x293, 0x3ff, "Querier IP address" },
	{ 12,   4, 4, 0x217, 0x3ff, "Query interval" },
	{ 13,   4, 4, 0x217, 0x3ff, "Query max response time" },
	{ 14,   4, 4, 0x213, 0x3ff, "Last member query interval" },
	{ 15,   1, 4, 0x213, 0x3ff, "Unauthorized join request behaviour" },
	{ 16,   3, 5, 0x097, 0x3ff, "Downstream IGMP and multicast TCI" },
};
static const struct me_attr fa_65531[] = {
	{  1,   1,   0, 1, 1, "IGMP version" },
	{  2,   1,   1, 1, 1, "IGMP function" },
	{  3,   1,   2, 1, 1, "Immediate leave" },
	{  4,   2,   3, 1, 1, "Upstream IGMP TCI" },
	{  5,   1,   5, 1, 1, "Upstream IGMP tag control" },
	{  6,   4,   6, 1, 1, "Upstream IGMP rate" },
	{  7,  30,  10, 1, 1, "Dynamic access control list table" },
	{  8,  30,  40, 1, 1, "Static access control list table" },
	{  9,  16,  70, 1, 0, "Lost groups list table" },
	{ 10,   1,  86, 1, 1, "Robustness" },
	{ 11,  16,  87, 1, 1, "Querier IP address" },
	{ 12,   4, 103, 1, 1, "Query interval" },
	{ 13,   4, 107, 1, 1, "Query max response time" },
	{ 14,   4, 111, 1, 1, "Last member query interval" },
	{ 15,   1, 115, 1, 1, "Unauthorized join request behaviour" },
	{ 16,   3, 116, 1, 1, "Downstream IGMP and multicast TCI" },
};
static const struct me_class fb_65531 = {
	.class_id = 65531, .name = "Extended multicast operations profile", .attrs = fa_65531, .nattr = 16, .data_size = 119, .sbc_mask = 0xfc59,
	.actions = { [4] = dp_create, [6] = omcid_fb_delete, [8] = dp_set, [9] = omci_generic_get },
};
/* class 336 at OMCC 0xA4 / 0xB4: its later G.988 layout (returned when omci_supports(ctx, 0x800)) */
static const struct omcid_model_attr ma_336_a4[] = {
	{  1,   1, 2, 0x001, 0x3ff, "Power reduction management capability" },   /* later G.988 */
	{  2,   1, 2, 0x003, 0x3ff, "Power reduction management mode" },   /* later G.988 */
	{  3,   2, 4, 0x001, 0x3ff, "Itransinit" },   /* later G.988 */
	{  4,   2, 4, 0x001, 0x3ff, "Itxinit" },   /* later G.988 */
	{  5,   4, 4, 0x003, 0x3ff, "Maximum sleep interval" },   /* later G.988 */
	{  6,   4, 4, 0x003, 0x3ff, "Maximum receiver-off interval" },   /* later G.988 */
	{  7,   4, 4, 0x003, 0x3ff, "Minimum aware interval" },   /* later G.988 */
	{  8,   2, 4, 0x003, 0x3ff, "Minimum active held interval" },   /* later G.988 */
	{  9,   8, 4, 0x003, 0x3ff, "Maximum sleep interval extension" },   /* later G.988 */
	{ 10,   1, 2, 0x211, 0x3ff, "EPON capability extension" },   /* later G.988 */
	{ 11,   1, 2, 0x013, 0x3ff, "EPON setup extension" },   /* later G.988 */
	{ 12,   4, 4, 0x003, 0x3ff, "Missing consecutive bursts threshold" },   /* later G.988 */
};
static const struct me_attr fa_336_a4[] = {
	{  1,   1,   0, 1, 0, "Power reduction management capability" },
	{  2,   1,   1, 1, 1, "Power reduction management mode" },
	{  3,   2,   2, 1, 0, "Itransinit" },
	{  4,   2,   4, 1, 0, "Itxinit" },
	{  5,   4,   6, 1, 1, "Maximum sleep interval" },
	{  6,   4,  10, 1, 1, "Maximum receiver-off interval" },
	{  7,   4,  14, 1, 1, "Minimum aware interval" },
	{  8,   2,  18, 1, 1, "Minimum active held interval" },
	{  9,   8,  20, 1, 1, "Maximum sleep interval extension" },
	{ 10,   1,  28, 1, 0, "EPON capability extension" },
	{ 11,   1,  29, 1, 1, "EPON setup extension" },
	{ 12,   4,  30, 1, 1, "Missing consecutive bursts threshold" },
};
static const struct me_class fb_336_a4 = {
	.class_id = 336, .name = "ONU dynamic power management control", .attrs = fa_336_a4, .nattr = 12, .data_size = 34, .sbc_mask = 0x0000,
	.actions = { [8] = dp_set, [9] = omci_generic_get },
};

const struct omcid_model_class omcid_model_classes[] = {
	{     2, 0x8000,   1,  1, 0x0000fb00, ma_2, &fb_2, "ONU data", 0 },
	{     5, 0x8002,  47,  9, 0x00000300, ma_5, &fb_5, "Cardholder", 1 },
	{     6, 0x8002,  59, 14, 0x02000300, ma_6, &fb_6, "Circuit pack", 1 },
	{     7, 0x8000,  17,  4, 0x00f80200, ma_7, &fb_7, "Software image", 1 },
	{    11, 0x8006,  17, 15, 0x00000300, ma_11, &fb_11, "Physical path termination point Ethernet UNI", 1 },
	{    24, 0x800a,  59, 16, 0x10000350, ma_24, &fb_24, "Ethernet performance monitoring history data", 1 },
	{    45, 0x8000,  17, 10, 0x00000350, ma_45, &fb_45, "MAC bridge service profile", 1 },
	{    46, 0x8000,  27,  8, 0x00000300, ma_46, &fb_46, "MAC bridge configuration data", 0 },
	{    47, 0x8000,  24, 13, 0x00000350, ma_47, &fb_47, "MAC bridge port configuration data", 1 },
	{    48, 0x8000,  25,  2, 0x00000200, ma_48, &fb_48, "MAC bridge port designation data", 0 },
	{    49, 0x8000,   8,  1, 0x24000300, ma_49, &fb_49, "MAC bridge port filter table data", 1 },
	{    50, 0x8000,   8,  1, 0x04000300, ma_50, &fb_50, "MAC bridge port bridge table data", 1 },
	{    51, 0x800a,   7,  3, 0x10000350, ma_51, &fb_51, "MAC bridge performance monitoring history data", 1 },
	{    52, 0x800a,  23,  7, 0x10000350, ma_52, &fb_52, "MAC bridge port performance monitoring history data", 1 },
	{    53, 0x8004,  14, 12, 0x00040300, ma_53, &fb_53, "Physical path termination point POTS UNI", 1 },
	{    78, 0x8000,   7,  5, 0x00000350, ma_78, &fb_78, "VLAN tagging operation configuration data", 1 },
	{    79, 0x8000,  10, 10, 0x00000300, ma_79, &fb_79, "MAC bridge port filter pre-assign table", 1 },
	{    83, 0x8001,   1,  1, 0x00000300, ma_83, &fb_83, "Physical path termination point LCT UNI", 1 },
	{    84, 0x8000,  26,  3, 0x00000350, ma_84, &fb_84, "VLAN tagging filter data", 1 },
	{    89, 0x800a,   7,  3, 0x10000350, ma_89, &fb_89, "Ethernet performance monitoring history data 2", 1 },
	{   130, 0x8000,  45, 13, 0x00000350, ma_130, &fb_130, "IEEE 802.1p mapper service profile", 1 },
	{   131, 0x8000,  52,  4, 0x00000300, ma_131, &fb_131, "OLT-G", 0 },
	{   133, 0x8000,  22, 11, 0x00000300, ma_133, &fb_133, "ONU power shedding", 1 },
	{   134, 0x8000, 122, 15, 0x00040300, ma_134, &fb_134, "IP host config data", 1 },
	{   135, 0x8012,  19,  8, 0x10000350, ma_135, &fb_135, "IP host performance monitoring history data", 0 },
	{   136, 0x8000,   6,  4, 0x00000350, ma_136, &fb_136, "TCP/UDP config data", 1 },
	{   137, 0x8000,   4,  2, 0x00000350, ma_137, &fb_137, "Network address", 1 },
	{   138, 0x0000,  36,  8, 0x00000350, ma_138, &fb_138, "VoIP config data", 1 },
	{   148, 0x8000, 101,  5, 0x00000350, ma_148, &fb_148, "Authentication security method", 1 },
	{   157, 0x8000, 376, 16, 0x00000350, ma_157, &fb_157, "Large string", 1 },
	{   158, 0x8001,  27,  3, 0x04000300, ma_158, &fb_158, "ONU remote debug", 1 },
	{   160, 0x8002,   4,  2, 0x00000300, ma_160, &fb_160, "Equipment extension package", 1 },
	{   171, 0x8000,  50,  8, 0x24000350, ma_171, &fb_171, "Extended VLAN tagging operation configuration data", 1 },
	{   240, 0x8000,   1,  1, 0x00000350, ma_240, &fb_240, "Vendor-specific 240", 0 },
	{   241, 0x0000,   9,  2, 0x00000350, ma_241, &fb_241, "Vendor-specific 241", 1 },
	{   242, 0x0000,  30,  1, 0x00000350, ma_242, &fb_242, "Vendor-specific 242", 1 },
	{   243, 0x0000,  30,  1, 0x00000350, ma_243, &fb_243, "Vendor-specific 243", 1 },
	{   244, 0x0000,  30,  1, 0x00000350, ma_244, &fb_244, "Vendor-specific 244", 1 },
	{   245, 0x0000,  30,  1, 0x00000350, ma_245, &fb_245, "Vendor-specific 245", 1 },
	{   246, 0x0000,  30,  1, 0x00000350, ma_246, &fb_246, "Vendor-specific 246", 1 },
	{   247, 0x0000,  30,  1, 0x00000350, ma_247, &fb_247, "Vendor-specific 247", 1 },
	{   248, 0x0000,  30,  1, 0x00000350, ma_248, &fb_248, "Vendor-specific 248", 1 },
	{   249, 0x0000,  30,  1, 0x00000350, ma_249, &fb_249, "Vendor-specific 249", 1 },
	{   250, 0x0000,  30,  1, 0x00000350, ma_250, &fb_250, "Vendor-specific 250", 1 },
	{   251, 0x0000,  30,  1, 0x00000350, ma_251, &fb_251, "Vendor-specific 251", 1 },
	{   252, 0x0000,  30,  1, 0x00000350, ma_252, &fb_252, "Vendor-specific 252", 1 },
	{   253, 0x0000,  30,  1, 0x00000350, ma_253, &fb_253, "Vendor-specific 253", 1 },
	{   254, 0x0000,  30,  1, 0x00000350, ma_254, &fb_254, "Vendor-specific 254", 1 },
	{   255, 0x0000,  30,  1, 0x00000350, ma_255, &fb_255, "Vendor-specific 255", 1 },
	{   256, 0x8002,  71, 13, 0x03040300, ma_256, &fb_256, "ONU-G", 1 },
	{   257, 0x8000,  42, 14, 0x00000300, ma_257, &fb_257, "ONU2-G", 1 },
	{   262, 0x8000,   4,  3, 0x00000300, ma_262, &fb_262, "T-CONT", 1 },
	{   263, 0x8006,  21, 16, 0x00040300, ma_263, &fb_263, "ANI-G", 1 },
	{   264, 0x8000,   6,  4, 0x00000300, ma_264, &fb_264, "UNI-G", 1 },
	{   266, 0x8002,  12,  8, 0x00000350, ma_266, &fb_266, "GEM interworking termination point", 1 },
	{   267, 0x800a,  30,  8, 0x10000350, ma_267, &fb_267, "GEM port performance monitoring history data", 1 },
	{   268, 0x8002,  16, 10, 0x00000350, ma_268, &fb_268, "GEM port network CTP", 1 },
	{   272, 0x8000,   2,  1, 0x00000350, ma_272, &fb_272, "GAL Ethernet profile", 1 },
	{   273, 0x8001,  28,  7, 0x00000350, ma_273, &fb_273, "Threshold data 1", 0 },
	{   274, 0x8001,  28,  7, 0x00000350, ma_274, &fb_274, "Threshold data 2", 0 },
	{   276, 0x800a,   7,  3, 0x10000350, ma_276, &fb_276, "GAL Ethernet performance monitoring history data", 1 },
	{   277, 0x8002,  38, 16, 0x00000300, ma_277, &fb_277, "Priority queue", 1 },
	{   278, 0x8000,   6,  4, 0x00000300, ma_278, &fb_278, "Traffic scheduler", 1 },
	{   280, 0x8000,  20,  8, 0x00000350, ma_280, &fb_280, "Traffic descriptor", 1 },
	{   281, 0x8002,  48, 10, 0x24000350, ma_281, &fb_281, "Multicast GEM interworking termination point", 1 },
	{   287, 0x8001,   3,  2, 0x04000200, ma_287, &fb_287, "OMCI", 0 },
	{   288, 0x8001,  37,  8, 0x04000200, ma_288, &fb_288, "Managed entity", 0 },
	{   289, 0x0001,  44,  9, 0x04000200, ma_289, &fb_289, "Attribute", 0 },
	{   290, 0x8000,  15, 12, 0x00000350, ma_290, &fb_290, "Dot1X port extension package", 1 },
	{   296, 0x800a,  59, 16, 0x10000350, ma_296, &fb_296, "Ethernet performance monitoring history data 3", 1 },
	{   297, 0x8000, 129,  9, 0x00000200, ma_297, &fb_297, "Port mapping package", 0 },
	{   298, 0x8000,   9,  5, 0x00000350, ma_298, &fb_298, "Dot1 rate limiter", 1 },
	{   299, 0x8000,  54,  6, 0x00000350, ma_299, &fb_299, "Dot1ag maintenance domain", 1 },
	{   300, 0x8000,  80,  8, 0x00000350, ma_300, &fb_300, "Dot1ag maintenance association", 1 },
	{   301, 0x8000,  33,  5, 0x24000350, ma_301, &fb_301, "Dot1ag default MD level", 1 },
	{   302, 0x8002,  50, 14, 0x00000350, ma_302, &fb_302, "Dot1ag MEP", 1 },
	{   303, 0x8001,  35, 12, 0x00000350, ma_303, &fb_303, "Dot1ag MEP status", 1 },
	{   304, 0x8001, 204, 12, 0x00000350, ma_304, &fb_304, "Dot1ag MEP CCM database", 1 },
	{   305, 0x8000,  24,  3, 0x04000350, ma_305, &fb_305, "Dot1ag CFM stack", 1 },
	{   306, 0x8000, 154, 10, 0x00000350, ma_306, &fb_306, "Dot1ag chassis-management info", 1 },
	{   309, 0x8002,  89, 16, 0x24000350, ma_309, &fb_309, "Multicast operations profile", 1 },
	{   310, 0x8000,  52,  7, 0x20000350, ma_310, &fb_310, "Multicast subscriber config info", 1 },
	{   311, 0x8000,  95,  6, 0x04000350, ma_311, &fb_311, "Multicast subscriber monitor", 1 },
	{   312, 0x800a,  21,  7, 0x10000350, ma_312, &fb_312, "FEC performance monitoring history data", 1 },
	{   321, 0x800a,  59, 16, 0x10000350, ma_321, &fb_321, "Ethernet frame performance monitoring history data downstream", 1 },
	{   322, 0x800a,  59, 16, 0x10000350, ma_322, &fb_322, "Ethernet frame performance monitoring history data upstream", 1 },
	{   329, 0x8002,  31,  5, 0x00000300, ma_329, &fb_329, "Virtual Ethernet interface point", 1 },
	{   334, 0x8012,  73, 16, 0x10000350, ma_334, &fb_334, "Ethernet frame extended PM", 1 },
	{   336, 0x0000,  24,  8, 0x00000300, ma_336, &fb_336, "ONU dynamic power management control", 1 },
	{   341, 0x800a,  31,  7, 0x10000350, ma_341, &fb_341, "GEM port network CTP performance monitoring history data", 1 },
	{   343, 0x800a,  15,  5, 0x10000350, ma_343, &fb_343, "Energy consumption performance monitoring history data", 1 },
	{   347, 0x8000, 238, 15, 0x00040300, ma_347, &fb_347, "IPv6 host config data", 1 },
	{   349, 0x0000,  18, 12, 0x00000350, ma_349, &fb_349, "PoE control", 0 },
	{   425, 0x8012, 129, 16, 0x10000350, ma_425, &fb_425, "Ethernet frame extended PM 64-bit", 1 },
	{ 65282, 0x8000,  26,  3, 0x00000350, ma_65282, &fb_65282, "ZTE extended multicast operations profile", 1 },
	{ 65528, 0x8002,  19,  6, 0x00000350, ma_65528, &fb_65528, "ONU loop detection", 1 },
	{ 65529, 0x0000,   7,  4, 0x00000350, ma_65529, &fb_65529, "Vendor-specific 65529", 1 },
	{ 65530, 0x0001,  41,  4, 0x00000350, ma_65530, &fb_65530, "LOID authentication", 1 },
	{ 65531, 0x8002, 119, 16, 0x24000350, ma_65531, &fb_65531, "Extended multicast operations profile", 1 },
};
const u32 omcid_model_nclasses = 99;

/* the OMCC 0xA4 / 0xB4 layouts (omcid_model_find returns these instead when omcid_omcc_a4()), sorted by class id */
const struct omcid_model_class omcid_model_a4[] = {
	{   336, 0x0000,  34, 12, 0x00000300, ma_336_a4, &fb_336_a4, "ONU dynamic power management control", 1 },
};
const u32 omcid_model_a4_n = 1;

/* the vendor's class order: its MIB is destroyed in this order; 157 appears twice (DATA). */
const u16 omcid_vendor_class_order[] = {
	138, 263, 5, 6, 298, 160, 171, 272, 266, 268, 134, 347,
	157, 84, 78, 65531, 309, 310, 311, 46, 50, 47, 48, 79,
	49, 45, 130, 281, 131, 2, 256, 133, 240, 241, 242, 243,
	244, 245, 246, 247, 248, 249, 250, 251, 252, 253, 254, 255,
	329, 148, 157, 137, 136, 257, 297, 83, 11, 277, 7, 262,
	280, 278, 264, 53, 349, 158, 321, 24, 334, 425, 89, 296,
	322, 312, 276, 267, 343, 51, 52, 273, 274, 341, 135, 289,
	288, 287, 336, 65530, 65529, 290, 65528, 65282, 299, 300, 301, 302,
	303, 304, 305, 306,
};
const u32 omcid_vendor_class_order_n = 100;
