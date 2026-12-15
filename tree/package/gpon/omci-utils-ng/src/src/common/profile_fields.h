/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef PROFILE_FIELDS_H
#define PROFILE_FIELDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#ifdef PROFILE_FIELDS_DEF
#define PROFILE_TABLE(type, name, n) _Static_assert(sizeof name / sizeof name[0] == (n), #n ": the rows of " #name)
#else
#define PROFILE_TABLE(type, name, n) extern const type name[n]
#endif

struct profile_field {
	const char *id, *pclass, *me, *uci, *lib_device, *lib_stack, *module, *kind;
	bool exported;
	const char *report;
	const char *cell, *form;
	const char *name, *group;
	bool common;
	const char *help;
};

#ifdef PROFILE_FIELDS_DEF
const struct profile_field PROFILE_FIELDS[] = {
	/* ==== label: the identity texts the OLT reads; the base gives a sample used while the option is empty ==== */
	{ "vendor_id", "label", "256.1, 6.5", "gpon.onu.vendor_id", "cells.256.1", NULL, "the EEPROM's, else SPGA", "value", true, "diagnostic", "256.1", NULL, "Vendor ID", "values", true, NULL },
	{ "equipment_id", "label", "257.1", "gpon.onu.equipment_id", "cells.257.1", NULL, "the EEPROM's, else SPGMAC", "value", true, "personal", "257.1", NULL, "Equipment ID", "values", true, NULL },
	{ "ont_version", "label", "256.2", "gpon.onu.ont_version", "cells.256.2", NULL, "the EEPROM's", "value", true, "personal", "256.2", NULL, "ONT version", "values", true, NULL },
	{ "sw_version_0", "label", "7.0.1", "gpon.onu.omcid_version", "cells.7.0.1", NULL, "the boot loader's image0_version", "value", true, "personal", "7.0.1", NULL, "Software version", "values", true, NULL },
	{ "sw_version_1", "label", "7.1.1", "gpon.onu.omcid_version2", "cells.7.1.1", NULL, "the boot loader's image1_version", "value", true, "personal", "7.1.1", NULL, "Software version (image 1)", "values", true, NULL },
	/* ==== model: what the stock ONT model is — scalars the OLT reads ==== */
	{ "omcc", "model", "257.2", "gpon.onu.omcc_version", "cells.257.2", "cells.257.2", "160", "value", true, "diagnostic", "257.2", NULL, "OMCC version", "values", true, NULL },
	{ "tm_option", "model", "256.4", NULL, "cells.256.4", NULL, "the template's", "value", true, "diagnostic", "256.4", "enum:0|1|2", "Traffic management option", "values", false, "The OLT uses this number to configure upload queues. With 0, queues run in priority order. With 1, each gets a fixed share of the upload speed. With 2 (default), both apply. A wrong value can slow or stop uploads. Change it only if a set-up guide for this line specifies a value or uploads fail while everything else works. T&W firmware reports 2 to Huawei OLTs and 0 to others. Vivo and Movistar lines use 1." },
	{ "ident_pad", "model", "the padding of the label values", NULL, "ident_pad", NULL, "nul", "value", true, "diagnostic", NULL, "enum:nul|space", "Padding of the identity texts", "values", false, NULL },
	{ "card_identity", "model", "6.4, 6.5, 6.9", NULL, "cp_hw_ver_sync", NULL, "0", "value", true, "diagnostic", NULL, NULL, "Card identity", "values", false, NULL },
	{ "iop_mask", "model", NULL, NULL, "iop_mask", NULL, "0", "value", true, "diagnostic", NULL, NULL, "Compatibility switches", "iop", false, NULL },
	/* the cells no option sets (until step 6's custom profile: home cell:COORD) */
	{ "product_code", "model", "257.3", NULL, "cells.257.3", NULL, "the template's", "value", true, "diagnostic", "257.3", "num:0:65535", "Vendor product code", "values", false, "The product code the OLT reads in ONU2-G. Where the model states none, the MIB's own value is sent." },
	{ "sw_committed_0", "model", "7.0.2", NULL, "cells.7.0.2", NULL, "the unit's", "value", true, "diagnostic", "7.0.2", "enum:0|1", "Image 0 committed", "values", false, "Whether software image 0 is the committed one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_active_0", "model", "7.0.3", NULL, "cells.7.0.3", NULL, "the unit's", "value", true, "diagnostic", "7.0.3", "enum:0|1", "Image 0 active", "values", false, "Whether software image 0 is the running one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_valid_0", "model", "7.0.4", NULL, "cells.7.0.4", NULL, "the unit's", "value", true, "diagnostic", "7.0.4", "enum:0|1", "Image 0 valid", "values", false, "Whether software image 0 is valid, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_product_0", "model", "7.0.5", NULL, "cells.7.0.5", NULL, "none", "value", true, "diagnostic", "7.0.5", "ident:25", "Image 0 product code", "values", false, "The product code of software image 0 the OLT reads. None unless the model states it." },
	{ "sw_hash_0", "model", "7.0.6", NULL, "cells.7.0.6", NULL, "none", "value", true, "diagnostic", "7.0.6", "hex:16", "Image 0 hash", "values", false, "The 16-byte hash of software image 0 the OLT reads. None unless the model states it." },
	{ "sw_committed_1", "model", "7.1.2", NULL, "cells.7.1.2", NULL, "the unit's", "value", true, "diagnostic", "7.1.2", "enum:0|1", "Image 1 committed", "values", false, "Whether software image 1 is the committed one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_active_1", "model", "7.1.3", NULL, "cells.7.1.3", NULL, "the unit's", "value", true, "diagnostic", "7.1.3", "enum:0|1", "Image 1 active", "values", false, "Whether software image 1 is the running one, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_valid_1", "model", "7.1.4", NULL, "cells.7.1.4", NULL, "the unit's", "value", true, "diagnostic", "7.1.4", "enum:0|1", "Image 1 valid", "values", false, "Whether software image 1 is valid, as the OLT reads it. The unit's own state is sent unless the model states both images." },
	{ "sw_product_1", "model", "7.1.5", NULL, "cells.7.1.5", NULL, "none", "value", true, "diagnostic", "7.1.5", "ident:25", "Image 1 product code", "values", false, "The product code of software image 1 the OLT reads. None unless the model states it." },
	{ "sw_hash_1", "model", "7.1.6", NULL, "cells.7.1.6", NULL, "none", "value", true, "diagnostic", "7.1.6", "hex:16", "Image 1 hash", "values", false, "The 16-byte hash of software image 1 the OLT reads. None unless the model states it." },
	{ "sw_image_state", "model", "7.2-7.4", NULL, "cells", NULL, "the unit's", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* ==== model: the shape (the MIB the OLT uploads) — ONE group with one source ==== */
	{ "shape.template", "model", "the MIB upload", "gpon.onu.mib_file", "mib module_mib", NULL, "automatic", "shape", true, "diagnostic", NULL, NULL, "MIB template", "ports", false, NULL },
	{ "shape.uni_type", "model", "the MIB upload", "gpon.onu.uni_type", "uni_type", NULL, "pptp", "shape", true, "diagnostic", NULL, NULL, "UNI type", "ports", false, NULL },
	{ "shape.veip_layout", "model", "the MIB upload", "gpon.onu.veip_layout", "veip_layout", NULL, "stock", "shape", true, "diagnostic", NULL, NULL, "VEIP layout", "ports", false, NULL },
	{ "shape.pon_slot", "model", "the MIB upload", "gpon.onu.pon_slot", "pon_slot", NULL, "the template's", "shape", true, "diagnostic", NULL, NULL, "PON slot", "ports", false, NULL },
	{ "shape.ip_hosts", "model", "the MIB upload", "gpon.onu.ip_hosts", "ip_hosts", NULL, "1", "shape", true, "diagnostic", NULL, NULL, "IP hosts", "ports", false, NULL },
	/* ==== model: the answer facts ==== */
	{ "sink_classes", "model", "the answers", NULL, "sink_classes", NULL, "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "router_point", "model", "the answers", NULL, "router_point", NULL, "the placement's own rule", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "me_types", "model", "287.1", NULL, "me_types", NULL, "omcid's own list", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "test_readings", "model", "the ANI-G test result", NULL, "test_readings", NULL, "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "ext_lengths", "model", "the answers", NULL, "ext_lengths", "ext_lengths", "G.988's lengths", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "refusals", "model", "the answers", NULL, "refusals", "refusals", "the default policy", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "accept", "model", "the answers", NULL, "unsupported", NULL, "default", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "policy", "model", "the answers", NULL, "policy", "policy", "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "class_set", "model", "the answers", NULL, "known_classes success_classes absent_classes", "known_classes success_classes absent_classes", "every class assumed present", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "class_facts", "model", "the answers, the MIB upload", NULL, "classes", "classes", "omcid's model", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* the OEM table a base is built on — named (id + content sha256), resolved from the module's library on import */
	{ "oem_tables", "model", "the answers, the MIB upload", NULL, "oem_tables", NULL, "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "fixed_answers", "model", "the answers", NULL, "fixed_answers", "fixed_answers", "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "dying_gasp", "model", "PLOAM", NULL, "dying_gasp", NULL, "true", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "modes", "model", "the answers, the MIB upload", NULL, "modes identify mib_not_known", "modes identify", "none", "fact", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "leaves", "model", NULL, NULL, "leaves", NULL, "none", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* ==== family · change · router-advice ==== */
	{ "family", "family", NULL, NULL, "family", NULL, "by the serial's maker code", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "base", "change", NULL, "gpon.onu.persona", NULL, NULL, "automatic", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "fact_switches", "change", NULL, NULL, NULL, NULL, "by each fact's evidence", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	{ "router_advice", "router-advice", NULL, NULL, "router_advice", NULL, "none", "meta", true, "diagnostic", NULL, NULL, NULL, NULL, false, NULL },
	/* ==== NEVER in a profile: delivery (the Connection lanes write it) ==== */
	{ "delivery.uvlan", "delivery", NULL, "gpon.onu.uvlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "delivery.tvlan", "delivery", NULL, "gpon.onu.tvlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "delivery.mc_vlan", "delivery", NULL, "gpon.onu.mc_vlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "delivery.mgmt_vlan", "delivery", NULL, "gpon.onu.mgmt_vlan", NULL, NULL, "as the OLT set it", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	/* ==== NEVER in a profile: the credentials ==== */
	{ "credential.serial", "credential", "PLOAM", "gpon.onu.nSerial", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.ploam_password", "credential", "PLOAM", "gpon.onu.ploam_password", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.ploam_password_fmt", "credential", "PLOAM", "gpon.onu.ploam_password_fmt", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.loid", "credential", "256.10", "gpon.onu.omci_loid", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "credential.loid_password", "credential", "256.11", "gpon.onu.omci_lpwd", NULL, NULL, "the boot loader's", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	/* ==== NEVER in a profile: the hardware (not changeable; a template keeps the module's rows) ==== */
	{ "hardware.mib_data", "hardware", "2", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.tconts", "hardware", "262", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.queues", "hardware", "277", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.schedulers", "hardware", "278", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.firmware_slots", "hardware", "7 (the real slots)", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.measurements", "hardware", "the measured values", NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
	{ "hardware.iphost_mac", "hardware", "134.2 (the IP host), 347.2", "network.host_dev.macaddr", NULL, NULL, "the host interface's own", "meta", false, "personal", NULL, NULL, "IP host MAC address", NULL, false, NULL },
	{ "hardware.eeprom_a0", "hardware", NULL, NULL, NULL, NULL, "the module", "meta", false, NULL, NULL, NULL, NULL, NULL, false, NULL },
};
#endif
#define PROFILE_FIELDS_N 63u
PROFILE_TABLE(struct profile_field, PROFILE_FIELDS, PROFILE_FIELDS_N);

#define PROFILE_FORMAT 4
#define PROFILE_FORMAT_EARLIER "made by an earlier firmware: make it again on this one"

struct profile_group { const char *id, *title, *lead; };
#ifdef PROFILE_FIELDS_DEF
const struct profile_group PROFILE_GROUPS[] = {
	{ "profiles", "Custom profiles", "A custom profile changes values of a model without changing the model. The profile in use is "
	  "the one the module answers with." },
	{ "values", "Presented values", "Values the OLT reads besides the label values. Each one here replaces the model's." },
	{ "ports", "Ports and cards", "How the MIB the OLT uploads is laid out." },
	{ "answers", "Answers", "How the module answers what the OLT requests." },
	{ "iop", "Compatibility switches", "Workarounds for particular OLTs, each off unless the chosen model sets it. Switch one on only "
	  "for the symptom it names under \"What each switch does\", or when a set-up guide for this line names it." },
	{ "leave", "Leaving the line", "What the module tells the OLT before it goes off the line." },
};
#endif
#define PROFILE_GROUPS_N 6u
PROFILE_TABLE(struct profile_group, PROFILE_GROUPS, PROFILE_GROUPS_N);

struct profile_fact { const char *kind, *name, *help; bool sw; };
#ifdef PROFILE_FIELDS_DEF
const struct profile_fact PROFILE_FACTS[] = {
	{ "policy", "Answer policy", "How the stock ONT answers what it does not have or cannot do, and its own behaviours.", true },
	{ "known_classes", "Known classes", "The classes the stock ONT has.", true },
	{ "absent_classes", "Absent classes", "Classes the stock ONT does not have.", true },
	{ "success_classes", "Success classes", "Classes the stock ONT answers with success although it does not have them.", true },
	{ "refusals", "Refusals", "Requests the stock ONT refuses, each with the result it gives.", true },
	{ "fixed_answers", "Fixed answers", "Requests the stock ONT always answers with one result.", true },
	{ "classes", "Class facts", "How the stock ONT lays out a class's attributes and which of them it lets the OLT read or set.", true },
	{ "ext_lengths", "Extended lengths", "The lengths of the stock ONT's extended answers.", true },
	{ "sink_classes", NULL, NULL, false },
	{ "router_point", NULL, NULL, false },
	{ "sw_images", NULL, NULL, false },
	{ "test_readings", NULL, NULL, false },
	{ "me_types", NULL, NULL, false },
	{ "instances", "Instances", "The instances the stock ONT makes by itself, and their values.", true },
};
#endif
#define PROFILE_FACTS_N 14u
PROFILE_TABLE(struct profile_fact, PROFILE_FACTS, PROFILE_FACTS_N);

enum profile_policy_row {
	PP_UNKNOWN_CLASS = 0, PP_CREATE_UNKNOWN_CLASS, PP_ABSENT_INSTANCE, PP_ABSENT_ACTION, PP_GET_UNDEFINED,   /* the slots */
	PP_TABLE_WITH_OTHERS,                     /* (omcid_persona.h OMCID_POL_*) */
	PP_UNSUPPORTED,
	PP_EXT_VLAN_TPID_8100, PP_CP_VENDOR_FROM_MIB, PP_CP_TYPE_ANY, PP_DYN_PWR_LATER, PP_ANI_G_TEST_ANY_SELECT,   /* behaviours */
	PP_ACTIVATE_KEEPS_COMMIT,
	PP_CARD_IDENTITY, PP_IOP_MASK, PP_DYING_GASP,
	PP__N
};
#define PP_SLOT_N PP_UNSUPPORTED                          /* the slots are the first rows */
#define PP_BEH0   PP_EXT_VLAN_TPID_8100                   /* the behaviours: bit (1 << (row - PP_BEH0)), omcid_persona.h OMCID_PQ_* */
#define PP_BEH_N  (PP_CARD_IDENTITY - PP_EXT_VLAN_TPID_8100)

struct profile_policy { const char *name, *role, *group, *words, *form, *title, *labels, *help; };

#ifdef PROFILE_FIELDS_DEF
const struct profile_policy PROFILE_POLICY[PP__N] = {
	[PP_UNKNOWN_CLASS] = { "unknown_class", "slot", "answers", "default|4|0", NULL, "Unknown class", "The module's own answer|Unknown entity (result 4)|Done, with nothing (result 0)", "What the module answers when the OLT addresses a class the stock ONT does not have. Done, with nothing: the module reports success, stores nothing, applies nothing and returns no values." },
	[PP_CREATE_UNKNOWN_CLASS] = { "create_unknown_class", "slot", "answers", "unknown_class|default|4|0", NULL, "Create of an unknown class", "As for an unknown class|The module's own answer|Unknown entity (result 4)|Done, with nothing (result 0)", "What the module answers when the OLT creates an entity of a class the stock ONT does not have. As for an unknown class: the same answer as for any other request about that class." },
	[PP_ABSENT_INSTANCE] = { "absent_instance", "slot", "answers", "default|5", NULL, "Absent instance", "The module's own answer|Unknown instance (result 5)", "What the module answers when the OLT addresses an instance the stock ONT does not have." },
	[PP_ABSENT_ACTION] = { "absent_action", "slot", "answers", "default|2", NULL, "Request unsupported by the class", "The module's own answer|Command not supported (result 2)", "What the module answers when the OLT creates or sets an entity whose class, in the stock ONT, does not take that request." },
	[PP_GET_UNDEFINED] = { "get_undefined", "slot", "answers", "default|1|3|9_bare|9_masks", NULL, "Undefined attribute", "The module's own answer|Processing error (result 1)|Parameter error (result 3)|Attribute failed (result 9) without masks|Attribute failed (result 9) with masks", "What the module answers when the OLT reads a value the entity does not have." },
	[PP_TABLE_WITH_OTHERS] = { "table_with_others", "slot", "answers", "stock|all", NULL, "Table with other values", "As the stock ONT|All of them", "A read of a table together with other values answers all of them at once." },
	[PP_UNSUPPORTED] = { "unsupported", "rule", "answers", "default|refuse|success", NULL, "What the module cannot carry out", "Accept and store|Refuse|Accept without storing", "For OLT requests the module cannot fulfil, \"Accept and store\" reports success and keeps the request. The Connection page lists it. \"Refuse\" reports that the module cannot fulfil the request. \"Accept without storing\" reports success and stores nothing. When this is not set, the module follows the rule of the operator's ONT model above." },
	[PP_EXT_VLAN_TPID_8100] = { "ext_vlan_tpid_8100", "behaviour", "answers", "off|on", NULL, "VLAN rule tag type read as 0x8100", "Off|On", "The OLT reads the tag type 0x8100 in a new VLAN rule table, as this model reports it. Traffic uses 0x8100 either way until the OLT sets one." },
	[PP_CP_VENDOR_FROM_MIB] = { "cp_vendor_from_mib", "behaviour", "answers", "off|on", NULL, "Card vendor code from the MIB", "Off|On", "The cards report the vendor code of the MIB template, not the module's." },
	[PP_CP_TYPE_ANY] = { "cp_type_any", "behaviour", "answers", "off|on", NULL, "Card of any type", "Off|On", "A cardholder or circuit pack of any plug-in type is accepted." },
	[PP_DYN_PWR_LATER] = { "dyn_pwr_later", "behaviour", "answers", "off|on", NULL, "Power saving, newer layout", "Off|On", "Power saving is reported in the newer layout; the module itself never sleeps." },
	[PP_ANI_G_TEST_ANY_SELECT] = { "ani_g_test_any_select", "behaviour", "answers", "off|on", NULL, "Optical test of any kind", "Off|On", "Any optical test the OLT requests runs the self test." },
	[PP_ACTIVATE_KEEPS_COMMIT] = { "activate_keeps_commit", "behaviour", "answers", "off|on", NULL, "Activation keeps the commit", "Off|On", "When the OLT activates the other software image, the module reports it running and keeps the committed one, as this model does. Until the OLT commits it, a restart of the module comes back on the committed image." },
	[PP_CARD_IDENTITY] = { "card_identity", "setting", "values", "0|1|all", NULL, "Card identity", "Off|The ONT version on every card|The ONT version, vendor ID and equipment ID on every card", "Use this only if the OLT rejects the module after you copy the identity from the operator's ONT. The OLT reads hardware versions for the module and each card. Some OLTs reject mismatches. The second choice copies the ONT Version to every card. The third choice also copies the vendor and equipment ID when all three are set. If ONT Version is empty, this setting has no effect." },
	[PP_IOP_MASK] = { "iop_mask", "setting", "iop", NULL, "num:0:4294967295", "Compatibility switches", NULL, "One switch per bit of the compatibility mask the GPON service starts with; each switch shows its bit value." },
	[PP_DYING_GASP] = { "dying_gasp", "setting", "leave", "on|off", NULL, "Dying Gasp", "Announce it|Do not announce it", "A Dying Gasp tells the OLT that the module is about to go off the line, so the OLT does not report a fault." },
};
#endif
PROFILE_TABLE(struct profile_policy, PROFILE_POLICY, PP__N);

/* the index of word w among row r's words, -1 = not one of them */
static inline int profile_policy_word(const struct profile_policy *r, const char *w)
{
	size_t n = w ? strlen(w) : 0;
	const char *p = r ? r->words : NULL;
	for (int i = 0; p && w; i++) {
		size_t k = strcspn(p, "|");
		if (k == n && !strncmp(p, w, n))
			return i;
		p = p[k] ? p + k + 1 : NULL;
	}
	return -1;
}

/* field i (0-based) of a '|'-separated list into out (cap bytes, cut to fit); false = no such field */
static inline bool profile_list_item(const char *list, unsigned i, char *out, size_t cap)
{
	const char *p = list;
	if (!list || !cap)
		return false;
	for (; i && p; i--) {
		p = strchr(p, '|');
		p = p ? p + 1 : NULL;
	}
	if (!p)
		return false;
	size_t n = strcspn(p, "|");
	if (n >= cap)
		n = cap - 1;
	memcpy(out, p, n);
	out[n] = 0;
	return true;
}

/* the PROFILE_FIELDS row whose cell is CLASS / INSTANCE / ATTR, else NULL (an ME's one instance is instance 0) */
static inline const struct profile_field *profile_field_cell(unsigned cls, unsigned inst, unsigned attr)
{
	char want[24];
	if (cls == 7)
		snprintf(want, sizeof want, "%u.%u.%u", cls, inst, attr);
	else if (!inst)
		snprintf(want, sizeof want, "%u.%u", cls, attr);
	else
		return NULL;
	for (size_t i = 0; i < PROFILE_FIELDS_N; i++)
		if (PROFILE_FIELDS[i].cell && !strcmp(PROFILE_FIELDS[i].cell, want))
			return &PROFILE_FIELDS[i];
	return NULL;
}

/* a cell's coordinate text -> CLASS / INSTANCE / ATTR (true = one of the table's cells) */
static inline bool profile_cell_parse(const char *coord, unsigned *cls, unsigned *inst, unsigned *attr)
{
	for (size_t i = 0; coord && i < PROFILE_FIELDS_N; i++) {
		unsigned a = 0, b = 0, c = 0;
		int n;
		if (!PROFILE_FIELDS[i].cell || strcmp(PROFILE_FIELDS[i].cell, coord))
			continue;
		n = sscanf(coord, "%u.%u.%u", &a, &b, &c);
		*cls = a;
		*inst = n == 3 ? b : 0u;
		*attr = n == 3 ? c : b;
		return true;
	}
	return false;
}

/* the row of that id, else NULL */
static inline const struct profile_field *profile_field_find(const char *id)
{
	for (size_t i = 0; id && i < PROFILE_FIELDS_N; i++)
		if (!strcmp(PROFILE_FIELDS[i].id, id))
			return &PROFILE_FIELDS[i];
	return NULL;
}

static inline bool profile_field_tabled(const struct profile_field *f)
{
	return f->cell || !strncmp(f->id, "shape.", 6) || (f->name && !f->exported && f->uci);
}

#endif
