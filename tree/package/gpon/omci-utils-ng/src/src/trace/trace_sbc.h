/* SPDX-License-Identifier: GPL-2.0-only */
/* trace_sbc.h — generated: do not edit. The set-by-create attributes of every class our omcid lets the OLT create, in
 * attribute order (G.988 A.2.4 / A.3.4: a Create request's content has no mask). Index = attribute - 1; an attribute that
 * is not set-by-create has size 0. */
#ifndef TRACE_SBC_H
#define TRACE_SBC_H

static const struct trc_attr sbc_6[] = {
	{ 1, TRC_U, "Type" },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 1, TRC_U, "Administrative state" },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 1, TRC_U, "Card configuration" },
};
static const struct trc_attr sbc_24[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_45[] = {
	{ 1, TRC_U, "Spanning tree ind" },
	{ 1, TRC_U, "Learning ind" },
	{ 1, TRC_U, "Port bridging ind" },
	{ 2, TRC_U, "Priority" },
	{ 2, TRC_U, "Max age" },
	{ 2, TRC_U, "Hello time" },
	{ 2, TRC_U, "Forward delay" },
	{ 1, TRC_U, "Unknown MAC address discard" },
	{ 1, TRC_U, "MAC learning depth" },
	{ 4, TRC_U, "Dynamic filtering ageing time" },
};
static const struct trc_attr sbc_47[] = {
	{ 2, TRC_P, "Bridge id pointer" },   /* trace_dec.c */
	{ 1, TRC_U, "Port num" },   /* trace_dec.c */
	{ 1, TRC_U, "TP type" },   /* trace_dec.c */
	{ 2, TRC_P, "TP pointer" },   /* trace_dec.c */
	{ 2, TRC_U, "Port priority" },   /* trace_dec.c */
	{ 2, TRC_U, "Port path cost" },   /* trace_dec.c */
	{ 1, TRC_U, "Port spanning tree ind" },   /* trace_dec.c */
	{ 1, TRC_U, "Deprecated 1" },   /* trace_dec.c */
	{ 1, TRC_U, "Deprecated 2" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 1, TRC_U, "MAC learning depth" },   /* trace_dec.c */
};
static const struct trc_attr sbc_51[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_52[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_78[] = {
	{ 1, TRC_U, "Upstream VLAN tagging operation mode" },
	{ 2, TRC_U, "Upstream VLAN tag TCI value" },
	{ 1, TRC_U, "Downstream VLAN tagging operation mode" },
	{ 1, TRC_U, "Association type" },
	{ 2, TRC_P, "Associated ME pointer" },
};
static const struct trc_attr sbc_84[] = {
	{ 24, TRC_VF, "VLAN filter list" },   /* trace_dec.c */
	{ 1, TRC_U, "Forward operation" },   /* trace_dec.c */
	{ 1, TRC_U, "Number of entries" },   /* trace_dec.c */
};
static const struct trc_attr sbc_89[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_130[] = {
	{ 2, TRC_P, "TP pointer" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 0" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 1" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 2" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 3" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 4" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 5" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 6" },   /* trace_dec.c */
	{ 2, TRC_P, "Interwork TP pointer for P-bit priority 7" },   /* trace_dec.c */
	{ 1, TRC_U, "Unmarked frame option" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 1, TRC_U, "Default P-bit assumption" },   /* trace_dec.c */
	{ 1, TRC_U, "TP type" },   /* trace_dec.c */
};
static const struct trc_attr sbc_135[] = {
	{ 0, 0, NULL },
	{ 2, TRC_U, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_136[] = {
	{ 2, TRC_U, "Port id" },
	{ 1, TRC_U, "Protocol" },
	{ 1, TRC_U, "TOS/diffserv field" },
	{ 2, TRC_U, "IP host pointer" },
};
static const struct trc_attr sbc_137[] = {
	{ 2, TRC_P, "Security pointer" },
	{ 2, TRC_P, "Address pointer" },
};
static const struct trc_attr sbc_148[] = {
	{ 1, TRC_U, "Validation scheme" },
};
static const struct trc_attr sbc_171[] = {
	{ 1, TRC_U, "Association type" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 2, TRC_P, "Associated ME pointer" },   /* trace_dec.c */
};
static const struct trc_attr sbc_266[] = {
	{ 2, TRC_P, "GEM port network CTP connectivity pointer" },
	{ 1, TRC_U, "Interworking option" },
	{ 2, TRC_P, "Service profile pointer" },
	{ 2, TRC_P, "Interworking termination point pointer" },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 2, TRC_P, "GAL profile pointer" },
};
static const struct trc_attr sbc_267[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_268[] = {
	{ 2, TRC_U, "Port-ID" },   /* trace_dec.c */
	{ 2, TRC_P, "T-CONT pointer" },   /* trace_dec.c */
	{ 1, TRC_U, "Direction" },   /* trace_dec.c */
	{ 2, TRC_P, "Traffic management pointer for upstream" },   /* trace_dec.c */
	{ 2, TRC_P, "Traffic descriptor profile pointer for upstream" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 2, TRC_P, "Priority queue pointer for downstream" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 2, TRC_P, "Traffic descriptor profile pointer for downstream" },   /* trace_dec.c */
	{ 1, TRC_U, "Encryption key ring" },   /* trace_dec.c */
};
static const struct trc_attr sbc_272[] = {
	{ 2, TRC_U, "Maximum GEM payload size" },
};
static const struct trc_attr sbc_273[] = {
	{ 4, TRC_U, "Threshold value 1" },
	{ 4, TRC_U, "Threshold value 2" },
	{ 4, TRC_U, "Threshold value 3" },
	{ 4, TRC_U, "Threshold value 4" },
	{ 4, TRC_U, "Threshold value 5" },
	{ 4, TRC_U, "Threshold value 6" },
	{ 4, TRC_U, "Threshold value 7" },
};
static const struct trc_attr sbc_274[] = {
	{ 4, TRC_U, "Threshold value 8" },
	{ 4, TRC_U, "Threshold value 9" },
	{ 4, TRC_U, "Threshold value 10" },
	{ 4, TRC_U, "Threshold value 11" },
	{ 4, TRC_U, "Threshold value 12" },
	{ 4, TRC_U, "Threshold value 13" },
	{ 4, TRC_U, "Threshold value 14" },
};
static const struct trc_attr sbc_276[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_280[] = {
	{ 4, TRC_U, "CIR" },
	{ 4, TRC_U, "PIR" },
	{ 4, TRC_U, "CBS" },
	{ 4, TRC_U, "PBS" },
	{ 1, TRC_U, "Colour mode" },
	{ 1, TRC_U, "Ingress colour marking" },
	{ 1, TRC_U, "Egress colour marking" },
	{ 1, TRC_U, "Meter type" },
};
static const struct trc_attr sbc_281[] = {
	{ 2, TRC_P, "GEM port network CTP connectivity pointer" },   /* trace_dec.c */
	{ 1, TRC_U, "Interworking option" },   /* trace_dec.c */
	{ 2, TRC_P, "Service profile pointer" },   /* trace_dec.c */
	{ 2, TRC_P, "Not used 1" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 2, TRC_U, "GAL profile pointer" },   /* trace_dec.c */
	{ 1, TRC_U, "Not used 2" },   /* trace_dec.c */
};
static const struct trc_attr sbc_296[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_298[] = {
	{ 2, TRC_P, "Parent ME pointer" },
	{ 1, TRC_U, "TP type" },
	{ 2, TRC_P, "Upstream unicast flood rate pointer" },
	{ 2, TRC_P, "Upstream broadcast rate pointer" },
	{ 2, TRC_P, "Upstream multicast payload rate pointer" },
};
static const struct trc_attr sbc_299[] = {
	{ 1, TRC_U, "MD level" },
	{ 1, TRC_U, "MD name format" },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 1, TRC_U, "MHF creation" },
	{ 1, TRC_U, "Sender id permission" },
};
static const struct trc_attr sbc_300[] = {
	{ 2, TRC_P, "MD pointer" },
	{ 1, TRC_U, "Short MA name format" },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 1, TRC_U, "CCM interval" },
	{ 0, 0, NULL },
	{ 1, TRC_U, "MHF creation" },
	{ 1, TRC_U, "Sender id permission" },
};
static const struct trc_attr sbc_302[] = {
	{ 2, TRC_P, "Layer 2 entity pointer" },
	{ 1, TRC_U, "Layer 2 type" },
	{ 2, TRC_P, "MA pointer" },
	{ 2, TRC_U, "MEP ID" },
	{ 1, TRC_U, "MEP control" },
	{ 2, TRC_U, "Primary VLAN" },
	{ 0, 0, NULL },
	{ 1, TRC_U, "CCM and LTM priority" },
	{ 8, TRC_H, "Egress identifier" },
	{ 0, 0, NULL },
	{ 1, TRC_U, "ETH AIS control" },
	{ 1, TRC_U, "Fault alarm threshold" },
};
static const struct trc_attr sbc_309[] = {
	{ 1, TRC_U, "IGMP version" },   /* trace_dec.c */
	{ 1, TRC_U, "IGMP function" },   /* trace_dec.c */
	{ 1, TRC_U, "Immediate leave" },   /* trace_dec.c */
	{ 2, TRC_H, "Upstream IGMP TCI" },   /* trace_dec.c */
	{ 1, TRC_U, "Upstream IGMP tag control" },   /* trace_dec.c */
	{ 4, TRC_U, "Upstream IGMP rate" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 1, TRC_U, "Robustness" },   /* trace_dec.c */
	{ 4, TRC_H, "Querier IP address" },   /* trace_dec.c */
	{ 4, TRC_U, "Query interval" },   /* trace_dec.c */
	{ 4, TRC_U, "Query max response time" },   /* trace_dec.c */
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 3, TRC_H, "Downstream IGMP and multicast TCI" },   /* trace_dec.c */
};
static const struct trc_attr sbc_310[] = {
	{ 1, TRC_U, "ME type" },   /* trace_dec.c */
	{ 2, TRC_P, "Multicast operations profile pointer" },   /* trace_dec.c */
	{ 2, TRC_U, "Max simultaneous groups" },   /* trace_dec.c */
	{ 4, TRC_U, "Max multicast bandwidth" },   /* trace_dec.c */
	{ 1, TRC_U, "Bandwidth enforcement" },   /* trace_dec.c */
};
static const struct trc_attr sbc_311[] = {
	{ 1, TRC_U, "ME type" },
};
static const struct trc_attr sbc_312[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_321[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_322[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_334[] = {
	{ 0, 0, NULL },
	{ 16, TRC_H, "Control block" },
};
static const struct trc_attr sbc_341[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_343[] = {
	{ 0, 0, NULL },
	{ 2, TRC_P, "Threshold data 1/2 id" },
};
static const struct trc_attr sbc_425[] = {
	{ 0, 0, NULL },
	{ 16, TRC_H, "Control block" },
};
static const struct trc_attr sbc_65282[] = {
	{ 1, TRC_U, "Control mode" },
	{ 1, TRC_U, "Number of translation entries" },
	{ 24, TRC_H, "VLAN translation table" },
};
static const struct trc_attr sbc_65528[] = {
	{ 4, TRC_H, "Operator id" },
	{ 2, TRC_U, "Loop detection management" },
	{ 2, TRC_U, "Loop port down" },
	{ 2, TRC_U, "Loop detection message frequency" },
	{ 2, TRC_U, "Loop recovery interval" },
};
static const struct trc_attr sbc_65531[] = {
	{ 1, TRC_U, "IGMP version" },
	{ 1, TRC_U, "IGMP function" },
	{ 1, TRC_U, "Immediate leave" },
	{ 2, TRC_U, "Upstream IGMP TCI" },
	{ 1, TRC_U, "Upstream IGMP tag control" },
	{ 4, TRC_U, "Upstream IGMP rate" },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 1, TRC_U, "Robustness" },
	{ 0, 0, NULL },
	{ 4, TRC_U, "Query interval" },
	{ 4, TRC_U, "Query max response time" },
	{ 0, 0, NULL },
	{ 0, 0, NULL },
	{ 3, TRC_H, "Downstream IGMP and multicast TCI" },
};

/* class, set-by-create mask (bit 15 = attribute 1), attributes in the table, the table — sorted by class */
static const struct trc_sbc { u16 cls, mask; u8 n; const struct trc_attr *a; } trc_sbc_tab[] = {
	{ 6, 0x8440, 10, sbc_6 },
	{ 24, 0x4000, 2, sbc_24 },
	{ 45, 0xffc0, 10, sbc_45 },
	{ 47, 0xff88, 13, sbc_47 },
	{ 51, 0x4000, 2, sbc_51 },
	{ 52, 0x4000, 2, sbc_52 },
	{ 78, 0xf800, 5, sbc_78 },
	{ 84, 0xe000, 3, sbc_84 },
	{ 89, 0x4000, 2, sbc_89 },
	{ 130, 0xffd8, 13, sbc_130 },
	{ 135, 0x4000, 2, sbc_135 },
	{ 136, 0xf000, 4, sbc_136 },
	{ 137, 0xc000, 2, sbc_137 },
	{ 148, 0x8000, 1, sbc_148 },
	{ 171, 0x8200, 7, sbc_171 },
	{ 266, 0xf200, 7, sbc_266 },
	{ 267, 0x4000, 2, sbc_267 },
	{ 268, 0xfac0, 10, sbc_268 },
	{ 272, 0x8000, 1, sbc_272 },
	{ 273, 0xfe00, 7, sbc_273 },
	{ 274, 0xfe00, 7, sbc_274 },
	{ 276, 0x4000, 2, sbc_276 },
	{ 280, 0xff00, 8, sbc_280 },
	{ 281, 0xf300, 8, sbc_281 },
	{ 296, 0x4000, 2, sbc_296 },
	{ 298, 0xf800, 5, sbc_298 },
	{ 299, 0xcc00, 6, sbc_299 },
	{ 300, 0xcb00, 8, sbc_300 },
	{ 302, 0xfdb0, 12, sbc_302 },
	{ 309, 0xfc79, 16, sbc_309 },
	{ 310, 0xf800, 5, sbc_310 },
	{ 311, 0x8000, 1, sbc_311 },
	{ 312, 0x4000, 2, sbc_312 },
	{ 321, 0x4000, 2, sbc_321 },
	{ 322, 0x4000, 2, sbc_322 },
	{ 334, 0x4000, 2, sbc_334 },
	{ 341, 0x4000, 2, sbc_341 },
	{ 343, 0x4000, 2, sbc_343 },
	{ 425, 0x4000, 2, sbc_425 },
	{ 65282, 0xe000, 3, sbc_65282 },
	{ 65528, 0xf800, 5, sbc_65528 },
	{ 65531, 0xfc59, 16, sbc_65531 },
};

#endif
