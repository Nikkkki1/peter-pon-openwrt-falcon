#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_schema.py — THE SCHEMA of the PROFILE DOCUMENT the custom-profile editor edits (GPON › ONT
Profile), GENERATED from the ONE place that defines its members for the unit: THE LOADER'S OWN PARSE TABLES — every member list
src/omcid/omcid_library.c hands its key check (`keys_ok(…, LIST, "what", EXTRA)`: the library, a profile document and an export,
the entry, the model, a class entry and its attributes, a cell, a refusal, a fixed answer, the compiled rows document and its
rows …) and the export document's top (src/profile/pf_doc.c TOP_KEYS). Never a second hand-kept list: a list is READ from the
loader's source; this file adds only each member's value form in human terms (FORMS: a number / text / hex of N bytes / a class
/ an instance id / an attribute of a class / a list / a per-mode map, its bounds, what it excludes) and the same form for a PAGE
(MACHINE, each member's "t": the custom-profile editor renders a member from it, never from its name).

THE SELFTEST, in both directions:
  · a member the LOADER parses that FORMS has no form for — fails;
  · a FORMS entry no loader table holds — fails (a form for nothing);
  · a member the COMPILER emits (every key of the compiled library: build/personas.json, build/mib_rows/*.json, and the synthetic
    library that holds every member of the row form) that no loader table parses — fails;
  · and each with its negative control (a member planted into a parsed table, a form for nothing, a key planted into a compiled
    document).

    profile_schema.py --out FILE     the schema, compact JSON (format profile-schema-2)
    profile_schema.py --check FILE   FILE == what this tree generates (rc 1 differs)
    profile_schema.py --selftest     the three directions above (rc 0 | 1)

The document also carries what the editor needs beside the members: the identity cells (ident_cells.COORDS: kind, width, range,
per mode), the answer policy (PROFILE_POLICY) and the fact kinds (PROFILE_FACTS), the bounds, the class sets, and where the unit
holds the CLASS LAYOUTS (`layouts`: the model in force's OEM table document and the module's me751.json — luci.gpon profile_schema
reads them for the model in force; they are not copied here).
LIMITS: a member is matched by its NAME (one form a name, FORM_OF for a name whose meaning differs by table); the compiler
direction checks names, not the table a name appears in; a key of a data map (MAPS: coordinates, ids, attributes, slots, modes)
is not a member; the policy object is read as PROFILE_POLICY's slots (OPAQUE), not walked.
rc 0 · 1 a check fails · 2 broken (a source unreadable) · 3 usage."""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import ident_cells  # noqa: E402
import mib_rows  # noqa: E402
import lib_dist  # noqa: E402
import profile_fields_src  # noqa: E402  (lib_dist put tools/ on the path)

FORMAT = "profile-schema-2"
LOADER = os.path.join(HERE, "..", "omcid", "omcid_library.c")
PF_DOC = os.path.join(HERE, "..", "profile", "pf_doc.c")
BUILD = os.path.join(HERE, "..", "..", "build")
SYNTH = os.path.join(HERE, "test", "compiled")

# ---- FORMS: a member's value form in human terms, by its name; FORM_OF overrides a name in one table (by its `what`)
CLS = "a class (a number 0..65535)"
FORMS = {
    # the documents' tops
    "format": "a number: the document's format (the library 4, an export 4, a rows document its own)",
    "kind": "text: export (an export document) — or, in a router-advice row, the advice's kind",
    "made_with": "text: the image that made the export", "based_on": "an object: the profile the export was made on",
    "changes": "a list: the owner's changes over that profile", "line": "an object: the line the export ran on",
    "verdict": "an object: how the line went", "device": "an object: the entry", "devices": "a list of entries",
    "model": "an object: the model — in an entry, the model's id (text)", "models": "a list of models",
    "families": "a list of families", "texts": "an object {model, provisional}: the rows' template texts by evidence",
    "instances": "an object: the rows (rows, not_created, not_decoded, ids_alone, values_not_decoded, beside_text, value_unknown)",
    "upload": "a list of upload plans (one a mode): {modes, evidence, unknown, records}",
    "provisional": "text: the rows' template of provisional evidence", "mib_rows_text": "text: the compiled rows document, inline",
    "mib_text": "text: the template, inline (lines of at most 1022 bytes)",
    "rows_in_force": "a list of the evidence words whose rows were in force at the export",
    # an entry
    "name": "text: a name (an entry: x_… for an installed profile; a class or an attribute: its name)",
    "label": "text: what the pages show (printable)", "oem": "text: the stock ONT, plain words",
    "evidence": "a word: model | maker | provisional (a row, a plan, a cell: model | provisional)",
    "evidence_from": "a word: firmware | recording", "match": "a list of {vendor_id, equipment_id_prefix} — never in a profile",
    "vendor_id": "text of 4 characters (a maker code)", "equipment_id_prefix": "text: the start of an equipment id",
    "lines": "a list of the lines that ran it — never in a profile", "operators": "a list — never in a profile",
    "operator": "text: an operator", "country": "text: two capital letters", "image": "text: an image name",
    "olt_vendor": "text of 4 characters: an OLT's maker code", "router_advice": "a list of advice rows {kind, required, …}",
    "provisional_in_force": "an object {by: owner, date, src} — never in a profile", "by": "a word: owner",
    "builds": "a list of {build, name}: the device's firmware builds, the default first — never in a profile",
    "build_of": "text: the device a build variant is a build of — never in a profile",
    "build": "text: a build, the ME 7 version it presents (at most 14 characters)",
    "mib_values": "a list of {class, id, attr, written}: a build's values laid over its base's template — never in a profile",
    "written": "text: a value as the template writes it, one token (no blank, quote or '#')",
    "attr": "a number 1..16: an attribute of the line",
    "date": "text YYYY-MM-DD",
    # a model
    "id": "text: the model's id (1..40 of A-Z a-z 0-9 _) — a table, an OEM table document's id",
    "family": "text: the software family it runs under", "leaves": "a list of the family's fact kinds the model leaves",
    "cells": "a map {COORD: cell} — the identity cells (`cells` below: coordinates, kinds, widths, ranges)",
    "modes": "the modes: a list of {name, when} (a model) · a list of mode names (a row, a plan) · a map {MODE: {v}} (cell 256.4)",
    "identify": "a list of rules {on, while, as} that pick a mode (a Set of OLT-G, 131: no `as`)",
    "mib": "text: a template file's name (a shipped model)",
    "mib_not_known": "a list of mode names whose MIB the model does not know", "mib_rows": "text: the compiled rows document's name",
    "module_mib": "text: a module template's name", "uni_type": "a word: pptp | veip", "veip_layout": "a word: prx126",
    "pon_slot": "a number: the PON slot", "ip_hosts": "a number: the IP hosts", "ident_pad": "a word: space | nul",
    "fidelity": "an object {g, l, s, k, i, u, p, z, ua, asks}: a shipped model's fidelity (never in a profile document)",
    "g": "a number 1..3: the evidence grade", "l": "a word: the line it ran on (none | runs | matched)",
    "s": "a word: the strongest source (recording | firmware | display | text | identity)",
    "k": "a number: decision values known", "i": "a number: decision values inferred", "u": "a number: decision values not known",
    "p": "a number: decision values that are the unit's own or live", "z": "a number: upload bytes that go out as zero",
    "ua": "a list of up to 40 decision values not known or inferred (CLASS.ATTR or CLASS.WORD)",
    "asks": "a list of up to 3 ask ids (the library's fidelity_asks)",
    "fidelity_asks": "a map {ID: ask} of up to 64 asks: what to run on the original ONT to settle a value",
    "where": "a word: where an ask runs", "cmds": "a list of 1..8 commands",
    "doc": "text: the id of the document an ask's output is", "private": "true | false: an ask's output carries a credential",
    "cp_hw_ver_sync": "the card identity's derivation: a map {KIND: SOURCE} (card_identity below), or a preset word 0 | 1 | all", "iop_mask": "a number 0..4294967295",
    "router_point": CLS + ": the service point (11 | 329)",
    "unsupported": "a word of the answer rule (default | refuse | success) — in a class entry, a list of the attributes it holds "
                   "and does not answer",
    "dying_gasp": "a word: on | off", "sink_classes": "a list of classes", "me_types": "a list of classes",
    "test_readings": "a list of {type 1..255, hex}", "type": "a number 1..255: a test reading's type", "policy": "a map {slot: word, behaviours: [word…]} (PROFILE_POLICY)",
    "oem_tables": "an object {id, sha256, label}: the OEM table document — NAMED, never carried",
    "classes": "a list of class entries {class, name, attrs, access, …}", "known_classes": "a list of classes",
    "success_classes": "a list of classes", "absent_classes": "a list of classes",
    "refusals": "a list of {class, actions, result, evidence}", "fixed_answers": "a list of {class, action, instance, mask, result}",
    "ext_lengths": "a list of {actions, result, len}", "sha256": "hex of 32 bytes (an OEM table document's content)",
    # a family
    "maker": "text: the maker", "software": "text: the software", "maker_codes": "a list of 4-character maker codes",
    "answers": "a word: strict | promiscuous",
    "start_offset": "a list of {olt, scheme}: the upstream timing the OLTs of a maker start with",
    "olt": "text of 4 characters: an OLT maker code (the OLT-G vendor id)", "scheme": "a word: header | zero",
    # a class entry / its attributes
    "class": CLS, "creatable": "true | false", "attrs": "a list of attributes {n, name, size, access, table, source}",
    "n": "an attribute of the class (a number 1..16)", "size": "a number: the attribute's bytes",
    "access": "a word: R | RW | RWS | RS | W | - | WS (an attribute) — a list of {n, access} (a class entry)",
    "table": "true | false: a table attribute", "source": "a word: where the attribute comes from",
    "get_values": "a list of {n, hex}: what a Get answers where it differs from the upload",
    "defaults": "a list of {n, hex}: the attribute's default bytes", "zero_defaults": "true | false: every default is zero",
    "hex": "hex of the attribute's bytes (a value: its exact width)", "absent": "a list of attributes the class does not have",
    "present": "a list of attributes it has", "refuse": "a list of {n, min, max, result, mode}: a Set it refuses",
    "min": "a number: the lowest value taken", "max": "a number: the highest value taken",
    "result": "a number 0..255: an OMCI result", "mode": "text: a mode name", "pm": "true | false: a PM class",
    "replaces": CLS + ": the module's class it replaces", "when": "text: when (plain words, or a mode's condition)",
    "known": "true | false", "actions": "a list of action names (create, set, get, …)",
    "service": "an object {tp_attr, vid_attr, pcp_attr}: the attributes of an instance that give a service",
    "tp_attr": "an attribute: the one that points at the service's GEM interworking TP",
    "vid_attr": "an attribute: the one that holds the service's VLAN", "pcp_attr": "an attribute: the one that holds its priority",
    "layout": "a number: the layout of the class", "not_read": "a list of attributes the decode did not read",
    "not_uploaded": "true, or a list of instance ids: not uploaded", "action": "a word: the OMCI action (create, set, get, …)",
    "instance": "an instance id (a number 0..65535)", "mask": "a number: an attribute mask (16 bits)",
    "len": "a number: an extended answer's length",
    # a cell
    "text": "text: printable, no blank at either end, at most the attribute's width (router advice: its text)",
    "v": "a number in the coordinate's range", "per_unit": "text: the unit's own value, where to read it — nothing presented",
    "not_known": "text: what would settle it — nothing presented", "inferred": "text: what the value is inferred from",
    "typed": "text: the value as its option holds it (\\0 a zero byte, \\xHH any byte), decoding to the value's bytes — the "
             "text every rule reads in place of the bytes' own",
    # modes / identify
    "olt_identified": "true | false", "olt_vendor_not": "a list of maker codes", "olt_version": "text: an OLT version",
    "olt_version_at": "a number: where it is read", "on": "an object {set, create}: the requests a rule reads",
    "set": "a list of classes", "create": "a list of classes", "while": "text: the condition", "as": "an object {vendor}",
    "vendor": "text of 4 characters",
    # the compiled rows
    "rows": "a list of rows (list rows or parent rows)", "not_created": "a list of classes the stock ONT does not make",
    "not_decoded": "a list of classes not decoded", "ids_alone": "a list of classes the rows give by their ids alone",
    "values_not_decoded": "text: what the decode did not read", "beside_text": "true: the rows stand beside a template text",
    "value_unknown": "a number: bytes no row fixes", "ids": "a list of instance ids", "named": "a list of the attributes a row names",
    "unit": "a list of the attributes the stock ONT holds per unit (the unit's own card identity is laid there)",
    "named_by_id": "a map {ID: [attr…]}", "not_uploaded_in": "a list of mode names",
    "id_common": "a map {ATTR: hex}: the values equal at every id (shown)", "id_values": "a map {ID: {ATTR: hex}}",
    "id_get_common": "a map {ATTR: hex}: Get values at every id", "id_get_values": "a map {ID: {ATTR: hex}}",
    "get_own": "a list of attributes a Get answers from the module's own", "parents": "a list of {class, except_ids}",
    "except_ids": "a list of parent ids", "values": "a map {ATTR: hex} (a parent row)",
    "default_alloc_ids": "a list of T-CONT ids: the default allocation's Alloc-ID (in use)",
    "unassigned_alloc_id": "hex of 2 bytes 00ff | ffff: the firmware's unassigned marker",
    "records": "a list of upload records [class, id, mask, kind, body]", "unknown": "a number: value-unknown bytes of the plan",
    # router advice
    "required": "true | false", "vid": "a number 0..4095",
    "service": "an object {tp_attr, vid_attr, pcp_attr}: the attributes of the class that give a service's GEM interworking TP, its VLAN and its priority",
    "tp_attr": "an attribute (a number 1..16): the one of 2 bytes holding a GEM interworking TP id",
    "vid_attr": "an attribute (a number 1..16): the one of 2 bytes holding a VLAN id (its low 12 bits)",
    "pcp_attr": "an attribute (a number 1..16): the one of 1 or 2 bytes holding a priority 0..7", "tagged": "true | false", "proto": "a word: dhcp | pppoe | static",
    "form": "a word: mac | text", "bytes": "hex",
}
FORM_OF = {}   # (what, name) -> form: none needed yet (a name's form above holds in every table that parses it)

# ---- NOT A PROFILE'S: loader tables of LIBRARY data about a model — its fidelity (how well the module knows the original ONT: part
# FL) and the table of asks — which no profile states and nobody edits: by table id, with the reason, and the member of the library
# that holds each. No form is asked of their members; the selftest proves instead that a profile's export never writes the
# holding member (the export writer's source: omcid_profile.c omcid_profile_export_rb's body and pf_doc.c), so they never travel
# in a shared profile.
NOT_PROFILE = {
    "fid_of.ok": ("a model's fidelity: the library's statement about the model, read from the compiled corpus, not the owner's", "fidelity"),
    "fid_asks_of.ok": ("the asks of the library: what would settle a model's unknown values, the library's own table", "fidelity_asks"),
}

# ---- MACHINE: the same member's form for a PAGE (the editor renders a member from it, never from its
# name): "t" = num {min, max} · bool · word {words} · text {len | max} · hex {bytes: N | "attr"} · class · instance · attr ·
# mode · action · coord · list {of: form} · objs {of: [table ids]} · obj {of: [table ids]} · map {key: form, val: form} ·
# doc {of: [table ids]} (a TEXT holding a document of those tables) · records {fields, body} (the packed hex of an upload plan) ·
# bigtext (a multi-line text) · json (any JSON the loader alone judges). "never": a member a profile never carries; "declares":
# "mode" — the member's values are the modes a `mode` form names. By name, as
# FORMS; MACHINE_IN overrides a name in one table (by its id) where it means another thing there.
def _n(lo=None, hi=None):
    f = {"t": "num"}
    if lo is not None:
        f["min"] = lo
    if hi is not None:
        f["max"] = hi
    return f


def _w(*words):
    return {"t": "word", "words": list(words)}


_TXT, _CLS, _INST, _ATTR, _MODE, _BOOL = {"t": "text"}, {"t": "class"}, {"t": "instance"}, {"t": "attr"}, {"t": "mode"}, {"t": "bool"}
def _action_words():
    m = re.search(r'static const char \*const ACTION_WORDS\[\]\s*=\s*\{(.*?)\};', open(os.path.join(HERE, "..", "common", "omng_prof_rows.c"), encoding="utf-8").read(), re.S)
    if not m:
        raise SystemExit("profile_schema: omng_prof_rows.c: no ACTION_WORDS")
    return re.findall(r'"([^"]+)"', m.group(1))


_ACT = {"t": "word", "words": _action_words()}
_EV = _w("model", "maker", "provisional")
_HEXA = {"t": "hex", "bytes": "attr"}
_ATTRMAP = {"t": "map", "key": _ATTR, "val": _HEXA}
MACHINE = {
    "format": _n(1, 255), "kind": _TXT, "made_with": _TXT, "based_on": {"t": "json"}, "changes": {"t": "json"},
    "line": {"t": "json"}, "verdict": {"t": "json"}, "device": {"t": "obj", "of": ["lib.ENTRY_KEYS"]},
    "devices": {"t": "json", "never": True}, "model": {"t": "obj", "of": ["lib.MODEL_KEYS", "lib.MODEL_INLINE_KEYS"]},
    "models": {"t": "json", "never": True}, "families": {"t": "json", "never": True},
    "texts": {"t": "obj", "of": ["rows_body.TEXTS"]}, "instances": {"t": "obj", "of": ["rows_body.INST"]},
    "upload": {"t": "objs", "of": ["upload_plans.PLAN"]}, "provisional": {"t": "bigtext"},
    "mib_rows_text": {"t": "doc", "of": ["rows_frame.TOP"]}, "mib_text": {"t": "bigtext"},
    "rows_in_force": {"t": "list", "of": _EV},
    "name": _TXT, "label": _TXT, "oem": _TXT, "evidence": _EV, "evidence_from": _w("firmware", "recording"),
    "match": {"t": "objs", "of": ["device_of.ok"], "never": True}, "vendor_id": {"t": "text", "len": 4},
    "equipment_id_prefix": _TXT, "lines": {"t": "json", "never": True}, "operators": {"t": "json", "never": True},
    "operator": _TXT, "country": {"t": "text", "len": 2}, "image": _TXT, "olt_vendor": {"t": "text", "len": 4},
    "router_advice": {"t": "objs", "of": ["advice_of.KEYS[0]", "advice_of.KEYS[1]", "advice_of.KEYS[2]", "advice_of.KEYS[3]",
                                          "advice_of.KEYS[4]", "advice_of.KEYS[5]", "advice_of.KEYS[6]"]},
    "provisional_in_force": {"t": "obj", "of": ["device_of.ok#2"], "never": True}, "by": _w("owner"), "date": _TXT,
    "builds": {"t": "objs", "of": ["builds_of.ok"], "never": True}, "build_of": {"t": "text", "never": True},
    "build": {"t": "text", "max": 14}, "mib_values": {"t": "objs", "of": ["mib_values_of.ok"], "never": True},
    "written": {"t": "text", "max": 254}, "attr": _ATTR,
    "id": {"t": "text", "max": 40}, "family": _TXT, "leaves": {"t": "list", "of": _TXT},
    "cells": {"t": "map", "key": {"t": "coord"}, "val": {"t": "obj", "of": ["cells_of.ok"]}},
    "modes": {"t": "objs", "of": ["modes_of.mok"]}, "identify": {"t": "objs", "of": ["identify_of.rok"]}, "mib": _TXT,
    "mib_not_known": {"t": "list", "of": _MODE}, "mib_rows": _TXT, "module_mib": _TXT, "uni_type": _w("pptp", "veip"),
    "veip_layout": _w("prx126"), "pon_slot": _n(0, 255), "ip_hosts": _n(0, 255), "ident_pad": _w("space", "nul"),
    "cp_hw_ver_sync": _w("0", "1", "all"), "iop_mask": _n(0, 4294967295), "router_point": _CLS,
    "unsupported": _w("default", "refuse", "success"), "dying_gasp": {"t": "json"},
    "sink_classes": {"t": "list", "of": _CLS}, "me_types": {"t": "list", "of": _CLS},
    "test_readings": {"t": "objs", "of": ["shape_of.ok"]}, "type": _n(1, 255), "policy": {"t": "json"},
    "oem_tables": {"t": "obj", "of": ["oem_link.ok"]},
    "classes": {"t": "objs", "of": ["one_class.ok"]}, "known_classes": {"t": "list", "of": _CLS},
    "success_classes": {"t": "list", "of": _CLS}, "absent_classes": {"t": "list", "of": _CLS},
    "refusals": {"t": "objs", "of": ["refusals_of.ok"]}, "fixed_answers": {"t": "objs", "of": ["fixed_of.ok"]},
    "ext_lengths": {"t": "objs", "of": ["ext_lengths_of.ok"]}, "sha256": {"t": "hex", "bytes": 32},
    "maker": _TXT, "software": _TXT, "maker_codes": {"t": "list", "of": {"t": "text", "len": 4}},
    "answers": _w("strict", "promiscuous"), "start_offset": {"t": "objs", "of": ["facts_of.sok"]},
    "olt": {"t": "text", "len": 4}, "scheme": _w("header", "zero"),
    "class": _CLS, "creatable": _BOOL, "attrs": {"t": "objs", "of": ["one_class.aok"]}, "n": _ATTR, "size": _n(1, 65535),
    "access": _w("R", "RW", "RWS", "RS", "W", "-", "WS"), "table": _BOOL, "source": _TXT,
    "get_values": {"t": "objs", "of": ["one_class.gok"]}, "defaults": {"t": "objs", "of": ["one_class.gok"]},
    "zero_defaults": _BOOL, "hex": _HEXA, "absent": {"t": "list", "of": _ATTR}, "present": {"t": "list", "of": _ATTR},
    "refuse": {"t": "objs", "of": ["one_class.rok"]}, "min": _n(0), "max": _n(0), "result": _n(0, 255), "mode": _MODE,
    "pm": _BOOL, "replaces": _CLS, "when": _TXT, "known": _BOOL, "actions": {"t": "list", "of": _ACT}, "layout": _n(0),
    "not_read": {"t": "list", "of": _ATTR}, "not_uploaded": {"t": "json"}, "action": _ACT, "instance": _INST,
    "service": {"t": "obj", "of": ["one_class.sok"]}, "tp_attr": _ATTR, "vid_attr": _ATTR, "pcp_attr": _ATTR,
    "mask": _n(0, 65535), "len": _n(0, 65535),
    "text": _TXT, "v": _n(0), "per_unit": _TXT, "not_known": _TXT, "inferred": _TXT, "typed": _TXT,
    "olt_identified": _BOOL, "olt_vendor_not": {"t": "list", "of": {"t": "text", "len": 4}}, "olt_version": _TXT,
    "olt_version_at": _n(0), "on": {"t": "obj", "of": ["identify_of.ook"]}, "set": {"t": "list", "of": _CLS},
    "create": {"t": "list", "of": _CLS}, "while": _TXT, "as": {"t": "obj", "of": ["identify_of.aok"]},
    "vendor": {"t": "text", "len": 4},
    "rows": {"t": "objs", "of": ["inst_row.LIST", "inst_row.PARENT"]}, "not_created": {"t": "json"},
    "not_decoded": {"t": "list", "of": _CLS}, "ids_alone": {"t": "list", "of": _CLS}, "values_not_decoded": _TXT,
    "beside_text": _BOOL, "value_unknown": _n(0), "ids": {"t": "list", "of": _INST}, "named": {"t": "list", "of": _ATTR},
    "unit": {"t": "list", "of": _ATTR}, "named_by_id": {"t": "map", "key": _INST, "val": {"t": "list", "of": _ATTR}},
    "not_uploaded_in": {"t": "list", "of": _MODE}, "id_common": _ATTRMAP,
    "id_values": {"t": "map", "key": _INST, "val": _ATTRMAP}, "id_get_common": _ATTRMAP,
    "id_get_values": {"t": "map", "key": _INST, "val": _ATTRMAP},
    "get_own": {"t": "list", "of": _ATTR}, "parents": {"t": "objs", "of": ["inst_parents.ok"]},
    "except_ids": {"t": "list", "of": _INST}, "values": _ATTRMAP, "default_alloc_ids": {"t": "list", "of": _INST},
    "unassigned_alloc_id": {"t": "hex", "bytes": 2},
    "records": {"t": "records", "fields": [["class", 2], ["instance", 2], ["mask", 2], ["kind", 1], ["len", 1]], "body": "len"},
    "unknown": _n(0), "required": _BOOL, "vid": _n(0, 4095), "tagged": _BOOL, "proto": _w("dhcp", "pppoe", "static"),
    "form": _w("mac", "text"), "bytes": {"t": "hex"},
}
MACHINE_IN = {
    # a class entry's `access` is the list of its attributes' access; its `unsupported` the attributes it does not answer
    ("one_class.ok", "access"): {"t": "objs", "of": ["one_class.xok"]},
    ("one_class.ok", "unsupported"): {"t": "list", "of": _ATTR},
    ("one_class.kok", "unsupported"): {"t": "list", "of": _ATTR},
    # a mode's `when` is an object of the conditions; a row's / a plan's `modes` a list of mode names; a cell's a map {MODE: {v}}
    ("modes_of.mok", "when"): {"t": "obj", "of": ["modes_of.wok"]},
    # a mode's `name` DECLARES a mode (the page offers the declared names where a member's form is `mode`)
    ("modes_of.mok", "name"): {"t": "text", "declares": "mode"},
    ("inst_row.LIST", "modes"): {"t": "list", "of": _MODE}, ("inst_row.PARENT", "modes"): {"t": "list", "of": _MODE},
    ("upload_plans.PLAN", "modes"): {"t": "list", "of": _MODE}, ("cells_of.ok", "modes"): {"t": "json"},
    # an entry's `model` is the model's id; the rows' texts' `model` the template text of model evidence
    ("lib.ENTRY_KEYS", "model"): _TXT, ("rows_body.TEXTS", "model"): {"t": "bigtext"},
}


def machine(tid, name):
    if name in {v[1] for v in NOT_PROFILE.values()}:
        return {"t": "json", "never": True}      # (library data: NOT_PROFILE)
    return MACHINE_IN.get((tid, name)) or MACHINE.get(name)




# ---- PRESENT: how the custom-profile editor SHOWS a member: its label (plain words, never a member name),
# its help (ONE plain sentence: what stating it makes the OLT see or the module do), its section and its level — basic (listed),
# advanced (behind "more" in a form), fixed (identifiers, fingerprints, formats, bookkeeping: never a group, one collapsed line).
# Optional: `state` (an identity value's state: "value" — the value itself — or "note" — nothing presented, `short` its words, the
# value a note), `says` (how a statement reads in the list: {v} = the value in words), `tag` (a word the statement's line ends with:
# upload | read), `section_by` (a statement of this member goes to another section when its object's member holds a value of a
# schema class set: the plan's rows). By name; PRESENT_IN overrides a name in one table. The selftest requires the four for every
# member a profile can carry under the model, and holds every help to plain words.
SECTIONS = [
    {"id": "identity", "title": "Identity the OLT reads"},
    {"id": "entities", "title": "Entities and their values"},
    {"id": "plan", "title": "T-CONTs, queues and schedulers"},
    {"id": "upload", "title": "Upload order"},
    {"id": "answers", "title": "Answers"},
    {"id": "switches", "title": "Switches"},
    {"id": "more", "title": "More statements"},
    {"id": "fixed", "title": "Fixed parts of the model"},
]


def _p(label, help_, section, level, **kw):
    d = {"label": label, "help": help_, "section": section, "level": level}
    d.update(kw)
    return d


PRESENT = {
    # the model
    "id": _p("Model identifier", "The name the module knows this model by; the OLT never sees it.", "fixed", "fixed"),
    "family": _p("Software family", "The family of ONT software this model belongs to, which supplies its default answers.", "fixed", "fixed"),
    "leaves": _p("Family behaviours left out", "Behaviours of the software family that this model does not have.", "switches", "advanced"),
    "cells": _p("Identity values", "The values the OLT reads to identify the ONT: its vendor, versions, equipment ID and software images.",
                "identity", "basic"),
    "modes": _p("OLT types", "The kinds of OLT the model behaves differently under, each recognised by what the OLT reveals about itself.",
                "switches", "advanced"),
    "identify": _p("How the OLT type is recognised", "Rules that pick the OLT type from the requests the OLT sends.", "switches", "advanced"),
    "mib": _p("Template name", "The name of the shipped template the model's entities come from.", "fixed", "fixed"),
    "mib_not_known": _p("OLT types without a known template",
                        "Under these OLT types the module builds the entities itself, because the model's own are not known.",
                        "switches", "advanced"),
    "mib_rows": _p("Entity list name", "The name of the shipped list of the model's entities.", "fixed", "fixed"),
    "module_mib": _p("Module template name", "The name of the module's own template used in place of the model's.", "fixed", "fixed"),
    "uni_type": _p("The original ONT is", "Whether the original ONT was a fibre box with a router beside it, or a router with the fibre box "
                   "built in.", "entities", "basic",
                   choices={"pptp": "a fibre box with a separate router", "veip": "a router with the fibre box built in"}),
    "veip_layout": _p("Home-gateway port layout", "Which layout of the home-gateway port the OLT is shown.", "entities", "advanced"),
    "pon_slot": _p("PON slot number", "The slot number the OLT reads for the card that holds the fibre port.", "entities", "advanced"),
    "ip_hosts": _p("Number of IP hosts", "How many IP host entities the OLT is shown.", "entities", "advanced"),
    "ident_pad": _p("Identity padding", "Whether short identity texts are padded with spaces or with zero bytes.", "identity", "advanced"),
    "cp_hw_ver_sync": _p("Card versions follow the ONT", "Whether the cards report the same hardware version as the ONT itself.",
                         "identity", "advanced"),
    "iop_mask": _p("Interoperability switches", "Compatibility switches of the module's OMCI handling, written as one number.",
                   "switches", "advanced"),
    "router_point": _p("Service point", "The entity the OLT connects the services to: the Ethernet port (11) or the home-gateway port (329).",
                       "entities", "basic"),
    "unsupported": _p("Answer to an unsupported request", "How the module answers a request for something the model does not support.",
                      "answers", "advanced"),
    "dying_gasp": _p("Power-loss alarm", "Whether the ONT tells the OLT that it is losing power.", "switches", "basic"),
    "sink_classes": _p("Entity classes accepted and ignored", "Entity classes whose requests the module accepts without acting on them.",
                       "answers", "advanced"),
    "me_types": _p("Entity classes announced", "The entity classes the ONT tells the OLT it supports.", "answers", "advanced"),
    "test_readings": _p("Test results", "The results the ONT returns when the OLT runs a test.", "answers", "advanced"),
    "policy": _p("Answer rules", "How the module answers requests the model does not describe, such as an unknown entity or instance.",
                 "answers", "advanced"),
    "oem_tables": _p("Original firmware's entity table", "The table of entity layouts taken from the original ONT's firmware.",
                     "fixed", "fixed"),
    "classes": _p("Entity descriptions", "How each entity class is laid out and which of its attributes the OLT may read or write.",
                  "entities", "advanced"),
    "known_classes": _p("Entity classes the model has", "Entity classes the model answers for, even where the module has none of its own.",
                        "entities", "basic"),
    "success_classes": _p("Entity classes always accepted", "Entity classes whose every request is answered as done.", "answers", "advanced"),
    "absent_classes": _p("Entity classes the model does not have", "Entity classes the OLT is told do not exist.", "entities", "basic"),
    "refusals": _p("Refused requests", "Requests the model refuses, with the result the OLT receives.", "answers", "basic"),
    "fixed_answers": _p("Fixed answers", "Requests answered with a fixed result, whatever the module would otherwise do.", "answers", "basic",
                        role="answer"),
    "ext_lengths": _p("Extended answer lengths", "The length of an answer in the extended message format, for given requests.",
                      "answers", "advanced"),
    "mib_text": _p("Template text", "The model's template, as text.", "fixed", "fixed", role="lines"),
    "mib_rows_text": _p("Entity list", "The model's entities, their values and its upload, as one document.", "entities", "basic"),
    "rows_in_force": _p("Evidence in force", "Which kinds of evidence were in force when the profile was made.", "fixed", "fixed",
                        role="in_force"),
    # the entity list document
    "format": _p("Format", "The format number of the document.", "fixed", "fixed"),
    "texts": _p("Entity templates", "The template text the entities stand beside.", "fixed", "fixed"),
    "instances": _p("Entities", "The entities the OLT is shown.", "entities", "basic"),
    "upload": _p("Upload order", "The records the OLT receives when it uploads the ONT's entities, in their order.", "upload", "basic"),
    "provisional": _p("Template text (unconfirmed)", "The template text of the unconfirmed entities.", "fixed", "fixed", role="lines"),
    "rows": _p("Entities", "The entities the OLT is shown, with their instances and values.", "entities", "basic",
               section_by={"member": "class", "set": "engine_valued", "section": "plan"}),
    "not_created": _p("Entities the original ONT does not make", "Entity classes the OLT has to create, because the original ONT does not.",
                      "entities", "advanced"),
    "not_decoded": _p("Entity classes not read from the firmware", "Entity classes whose layout could not be read from the firmware.",
                      "fixed", "fixed"),
    "ids_alone": _p("Entity classes shown by their instances", "Entity classes whose listed instances the OLT is shown even where "
                    "the module has none of its own, read and set with nothing behind them.", "fixed", "fixed", role="shows"),
    "values_not_decoded": _p("Values not read from the firmware", "What the firmware's values did not reveal.", "fixed", "fixed"),
    "beside_text": _p("The list stands beside the template", "Whether the entities are added to the template text.", "fixed", "fixed"),
    "value_unknown": _p("Bytes no statement fixes", "How many bytes of the entities no statement gives.", "fixed", "fixed"),
    # an entity statement
    "class": _p("Entity class", "The kind of entity, by its number.", "entities", "basic", says="{v}"),
    "evidence": _p("Evidence", "How the statement is known: measured on the original ONT, from the maker, or unconfirmed.", "more", "advanced"),
    "ids": _p("Instances", "Which instances of the entity the statement covers.", "entities", "basic", says="{v}"),
    "named": _p("Attributes it gives", "The attributes whose values the statement gives.", "entities", "advanced"),
    "unit": _p("Attributes each unit holds", "Attributes whose values are each unit's own, such as a card's serial number.", "entities", "advanced"),
    "named_by_id": _p("Attributes it gives, per instance", "The attributes whose values the statement gives, for each instance.",
                      "entities", "advanced"),
    "not_uploaded": _p("Left out of the upload", "The entity, or the instances listed, is not part of the upload the OLT receives.",
                       "entities", "basic", says="not in the upload", role="hide"),
    "not_uploaded_in": _p("Left out of the upload under", "The OLT types under which the entity is not uploaded.", "entities", "advanced"),
    "id_common": _p("Value in the upload", "The value every instance shows in the upload.", "entities", "basic", says="{v}", tag="upload",
                    role="values"),
    "id_values": _p("Value in the upload, per instance", "The value each instance shows in the upload.", "entities", "advanced",
                    says="{v}", tag="upload"),
    "id_get_common": _p("Value to a read", "The value every instance answers when the OLT reads it.", "entities", "basic", says="{v}",
                        tag="read"),
    "id_get_values": _p("Value to a read, per instance", "The value each instance answers when the OLT reads it.", "entities", "advanced",
                        says="{v}", tag="read"),
    "get_own": _p("Attributes read live", "Attributes whose reads the module answers with its own live value.", "entities", "advanced",
                  role="live"),
    "default_alloc_ids": _p("T-CONTs shown in use", "The T-CONTs the OLT sees as already in use.", "plan", "advanced"),
    "unassigned_alloc_id": _p("An unassigned T-CONT reads", "The value an unused T-CONT shows the OLT.", "plan", "advanced"),
    "parents": _p("Under these parent entities", "The entity is shown under each instance of these parents.", "entities", "advanced"),
    "values": _p("Values", "The values the entity shows.", "entities", "basic", says="{v}"),
    "except_ids": _p("Except these parent instances", "The parent instances the entity is not shown under.", "entities", "advanced"),
    # an upload plan
    "unknown": _p("Bytes not known", "How many bytes of the upload are sent as zero because they are not known.", "upload", "advanced"),
    "records": _p("Records", "The upload's records, in the order the OLT receives them.", "upload", "basic"),
    # an identity value
    "text": _p("Text", "The value, as text.", "identity", "basic", says="= {v}", state="value"),
    "hex": _p("Bytes", "The value, as bytes.", "identity", "basic", says="= {v}", state="value"),
    "v": _p("Number", "The value, as a number.", "identity", "basic", says="= {v}", state="value"),
    "per_unit": _p("Each unit's own", "Nothing is presented from the model: each unit gives its own value.", "identity", "basic",
                   says="each unit's own — {v}", state="note", short="each unit's own"),
    "not_known": _p("Not known", "Nothing is presented, because the value is not known.", "identity", "basic", says="not known — {v}",
                    state="note", short="not known"),
    "inferred": _p("Inferred from", "Why the value is believed right without having been measured.", "identity", "advanced",
                   says="inferred: {v}"),
    "typed": _p("Text as typed", "The value as it was typed, a zero byte written as \\0.", "identity", "advanced",
                state="value"),
    # an OLT type and its recognition
    "name": _p("Name", "The name it is known by.", "switches", "basic"),
    "when": _p("When", "The condition under which it holds.", "switches", "basic"),
    "olt_identified": _p("The OLT identified itself", "Whether the OLT has said which maker and version it is.", "switches", "advanced"),
    "olt_vendor": _p("OLT maker code", "The OLT's four-letter maker code.", "switches", "basic"),
    "olt_vendor_not": _p("Not these OLT makers", "OLT maker codes this does not hold for.", "switches", "advanced"),
    "olt_version": _p("OLT version", "The OLT's version.", "switches", "advanced"),
    "olt_version_at": _p("Where the OLT version is read", "The position of the version in what the OLT sends.", "switches", "advanced"),
    "on": _p("Requests it reads", "The requests of the OLT the rule looks at.", "switches", "advanced"),
    "while": _p("While", "The condition under which the rule applies.", "switches", "advanced"),
    "as": _p("Treated as", "What the OLT is taken to be when the rule applies.", "switches", "advanced"),
    "set": _p("Set requests of", "The entity classes whose Set requests the rule looks at.", "switches", "advanced"),
    "create": _p("Create requests of", "The entity classes whose Create requests the rule looks at.", "switches", "advanced"),
    "vendor": _p("OLT maker code", "The OLT's four-letter maker code.", "switches", "basic"),
    # a test result
    "type": _p("Test", "The kind of test, by its number.", "answers", "basic"),
    # an entity description
    "creatable": _p("The OLT may create it", "Whether the OLT may create instances of this entity.", "entities", "advanced"),
    "attrs": _p("Attributes", "The entity's attributes with their sizes and access.", "entities", "advanced"),
    "get_values": _p("Values to a read", "What a read answers where it differs from the upload.", "entities", "advanced"),
    "defaults": _p("Default values", "The values the attributes start with.", "entities", "advanced", role="defaults"),
    "zero_defaults": _p("Every default is zero", "Whether every attribute starts at zero.", "entities", "advanced"),
    "access": _p("Access", "Whether the OLT may read the attribute, write it, or both.", "entities", "basic"),
    "absent": _p("Attributes it lacks", "Attributes the entity does not have.", "entities", "advanced"),
    "present": _p("Attributes it has", "Attributes the entity has.", "entities", "advanced"),
    "refuse": _p("Refused settings", "Values the entity refuses when the OLT sets them.", "entities", "advanced"),
    "pm": _p("Performance counters", "Whether the entity holds performance counters.", "entities", "advanced"),
    "replaces": _p("Replaces the module's class", "The module's own entity class this one stands in for.", "entities", "advanced"),
    "service": _p("A service it describes", "An entity of this class describes a service of the line, which the module then delivers to the router.", "entities", "advanced"),
    "tp_attr": _p("Attribute with the connection", "The attribute that points at the service's connection to the fibre.", "entities", "advanced"),
    "vid_attr": _p("Attribute with the VLAN", "The attribute that holds the VLAN the service uses.", "entities", "advanced"),
    "pcp_attr": _p("Attribute with the priority", "The attribute that holds the priority the service uses.", "entities", "advanced"),
    "mode": _p("Under OLT type", "The OLT type it holds under.", "entities", "advanced"),
    "known": _p("Known", "Whether the entity is known to the model.", "entities", "advanced"),
    "actions": _p("Requests", "The requests it concerns.", "answers", "basic"),
    "layout": _p("Layout", "Which layout of the entity is meant.", "entities", "advanced"),
    "not_read": _p("Attributes not read from the firmware", "Attributes whose values the firmware did not reveal.", "entities", "advanced"),
    "n": _p("Attribute", "The attribute, by its number.", "entities", "basic"),
    "size": _p("Size", "The attribute's size in bytes.", "entities", "advanced"),
    "table": _p("Table attribute", "Whether the attribute is a table.", "entities", "advanced"),
    "source": _p("Source", "Where the attribute's value comes from.", "entities", "advanced"),
    "min": _p("Lowest value", "The lowest value taken.", "entities", "basic"),
    "max": _p("Highest value", "The highest value taken.", "entities", "basic"),
    "result": _p("Result", "The result the OLT receives.", "answers", "basic"),
    # a fixed answer, an extended length
    "action": _p("Request", "The request it answers.", "answers", "basic"),
    "instance": _p("Instance", "The instance it concerns; none means every instance.", "answers", "basic"),
    "mask": _p("Attribute mask", "The attributes it concerns, as the mask the OLT sends.", "answers", "advanced"),
    "len": _p("Answer length", "The length of the answer in bytes.", "answers", "basic"),
    # an OEM table's link
    "sha256": _p("Table fingerprint", "The fingerprint of the original firmware's entity table.", "fixed", "fixed"),
    "label": _p("Name shown", "The name the pages show.", "fixed", "fixed"),
}
PRESENT_IN = {
    ("one_class.ok", "unsupported"): _p("Attributes held but not answered", "Attributes the entity holds but does not answer for.",
                                         "entities", "advanced"),
    ("one_class.ok", "name"): _p("Entity name", "The entity's name.", "entities", "advanced"),
    ("one_class.aok", "name"): _p("Attribute name", "The attribute's name.", "entities", "advanced"),
    ("one_class.ok", "not_uploaded"): _p("Left out of the upload", "The entity, or the instances listed, is not uploaded.", "entities", "advanced"),
    ("cells_of.ok", "modes"): _p("Per OLT type", "A different value under each OLT type.", "identity", "advanced"),
    ("cells_of.ok", "evidence"): _p("Evidence", "How the value is known: measured on the original ONT, or unconfirmed.", "identity", "advanced"),
    ("inst_row.LIST", "modes"): _p("Under OLT types", "The OLT types it holds under; none means every OLT.", "entities", "basic", says="{v}"),
    ("inst_row.PARENT", "modes"): _p("Under OLT types", "The OLT types it holds under; none means every OLT.", "entities", "basic", says="{v}"),
    ("upload_plans.PLAN", "modes"): _p("Under OLT types", "The OLT types this upload holds under; none means every OLT.", "upload", "basic",
                                        says="{v}"),
    ("upload_plans.PLAN", "evidence"): _p("Evidence", "How the upload is known: measured on the original ONT, or unconfirmed.", "upload",
                                           "advanced"),
    ("modes_of.mok", "name"): _p("Name of the OLT type", "The name the statements use for this OLT type.", "switches", "basic"),
    ("modes_of.mok", "when"): _p("Recognised by", "What the OLT reveals that marks it as this type.", "switches", "basic"),
    ("rows_frame.TOP", "id"): _p("List identifier", "The name of the entity list.", "fixed", "fixed"),
    ("oem_link.ok", "id"): _p("Table identifier", "The name of the original firmware's entity table.", "fixed", "fixed"),
    ("rows_body.TEXTS", "model"): _p("Template text", "The template text the entities stand beside.", "fixed", "fixed", role="lines"),
    ("shape_of.ok", "hex"): _p("Result bytes", "The bytes the test returns.", "answers", "basic"),
    ("one_class.gok", "hex"): _p("Bytes", "The attribute's bytes.", "entities", "basic"),
    ("inst_parents.ok", "class"): _p("Parent entity class", "The kind of parent entity, by its number.", "entities", "basic"),
    ("one_class.ok", "class"): _p("Entity class", "The kind of entity, by its number.", "entities", "basic", says="{v}"),
    ("one_class.xok", "access"): _p("Access", "Whether the OLT may read the attribute, write it, or both.", "entities", "basic"),
    ("refusals_of.ok", "evidence"): _p("Evidence", "How the refusal is known: measured on the original ONT, from the maker, or unconfirmed.",
                                        "answers", "advanced"),
    ("fixed_of.ok", "evidence"): _p("Evidence", "How the answer is known: measured on the original ONT, from the maker, or unconfirmed.",
                                     "answers", "advanced"),
    ("refusals_of.ok", "class"): _p("Entity class", "The kind of entity, by its number.", "answers", "basic", says="{v}"),
    ("fixed_of.ok", "class"): _p("Entity class", "The kind of entity, by its number.", "answers", "basic", says="{v}"),
    ("fixed_of.ok", "result"): _p("Result", "The result the OLT receives.", "answers", "basic", says="→ {v}"),
}


# ---- WORDS the page reads values by: an OLT type's plain name, an OMCI result's, a request's; and how a statement of a
# table reads as a sentence ({member} = the member's value in words: an entity "Name (number)", a place "#number", a result “word”)
MODE_LABELS = {
    "alu": "Nokia (ALU)", "nokia_type1": "Nokia type 1", "nokia_type2": "Nokia type 2", "huawei": "Huawei", "dasan": "Dasan",
    "calix": "Calix", "tibit": "Tibit", "cig": "non-Nokia", "third_party": "non-Huawei", "other": "other makers'",
}
RESULT_WORDS = {"0": "done", "1": "failed", "2": "not supported", "3": "wrong value", "4": "unknown entity", "5": "not there",
                "6": "busy", "7": "already there", "9": "some values failed"}
ACTION_WORDS = {"create": "a Create", "delete": "a Delete", "set": "a Set", "get": "a read", "get_next": "a read of a table",
                "get_current_data": "a read of counters", "set_table": "a Set of a table", "test": "a test"}
SENTENCES = {
    "fixed_of.ok": "Answers {result} to {action} of {class} {instance}",
    "refusals_of.ok": "Refuses {actions} of {class} with {result}",
    "ext_lengths_of.ok": "Answers {actions} at {len} bytes with {result}",
}


def mode_names(paths=None):
    """every OLT type name the compiled library uses (its models', families' and table documents' modes, and the rows' and plans'
    mode lists)"""
    if paths is None:
        paths = [os.path.join(BUILD, "personas.json")]
        for sub in ("oem_tables", "mib_rows"):
            dd = os.path.join(BUILD, sub)
            paths += [os.path.join(dd, f) for f in sorted(os.listdir(dd))] if os.path.isdir(dd) else []
    out = set()

    def walk(x):
        if isinstance(x, dict):
            for k, v in x.items():
                if k in ("modes", "mib_not_known", "not_uploaded_in"):
                    for m in (v if isinstance(v, list) else list(v) if isinstance(v, dict) else []):
                        n = m.get("name") if isinstance(m, dict) else m
                        if isinstance(n, str):
                            out.add(n)
                walk(v)
        elif isinstance(x, list):
            for v in x:
                walk(v)
    for p in paths:
        try:
            walk(json.load(open(p, encoding="utf-8")))
        except (OSError, ValueError) as e:
            raise SystemExit("profile_schema: %s: %s (make library first)" % (p, e))
    return out


def words_problems(tables, modes=None):
    """every OLT type the library uses has a plain name; every sentence names members of its table; the words stay plain"""
    bad = ["the library uses the OLT type %r and MODE_LABELS has no plain name for it" % m
           for m in sorted(modes if modes is not None else mode_names()) if m not in MODE_LABELS]
    ids = {t["id"]: set(t["members"]) for t in tables}
    for tid, tpl in SENTENCES.items():
        for k in re.findall(r"\{([a-z_]+)\}", tpl):
            if k not in ids.get(tid, ()):
                bad.append("SENTENCES %s names {%s}, which that table does not parse" % (tid, k))
    for k in [w for d in (MODE_LABELS, RESULT_WORDS, ACTION_WORDS, SENTENCES) for w in d.values()]:
        if _INTERNAL.search(re.sub(r"\{[a-z_]+\}", "", k)):
            bad.append("the word %r names something internal" % k)
    return bad


def present(tid, name):
    return PRESENT_IN.get((tid, name)) or PRESENT.get(name)


ROOT_TABLES = ("lib.MODEL_KEYS", "lib.MODEL_INLINE_KEYS")
_INTERNAL = re.compile(r"\bW\d{3,}|§|\.(c|h|py|uc|json|js)\b|\b[a-z]+_[a-z0-9_]+\b|\bTASKS\b|#\d")


def reachable(tables):
    """the tables a profile's model reaches (its members' forms `of`), the root first"""
    ids = {t["id"]: t for t in tables}
    out, seen = [], set()

    def forms(f):
        if not isinstance(f, dict):
            return
        for tid in f.get("of") if isinstance(f.get("of"), list) else []:
            yield tid
        for k in ("of", "key", "val"):
            if isinstance(f.get(k), dict):
                yield from forms(f[k])

    def walk(tid):
        if tid in seen or tid not in ids:
            return
        seen.add(tid)
        out.append(ids[tid])
        for k in ids[tid]["members"]:
            f = machine(tid, k) or {}
            if not f.get("never"):
                for x in forms(f):
                    walk(x)
    for r in ROOT_TABLES:
        walk(r)
    return out


def present_problems(tables):
    """every member a profile's model can carry has a label, a help, a section and a level, in plain words; every PRESENT name is
    reachable; each section is one of SECTIONS"""
    bad, names, secs = [], set(), {s["id"] for s in SECTIONS}
    for t in reachable(tables):
        for k in t["members"]:
            if (machine(t["id"], k) or {}).get("never"):
                continue
            names.add(k)
            p = present(t["id"], k)
            if not p:
                bad.append("the profile can carry %r (%s) and PRESENT has no label / help / section / level for it" % (k, t["id"]))
                continue
            for need in ("label", "help", "section", "level"):
                if not p.get(need):
                    bad.append("PRESENT %r (%s) has no %s" % (k, t["id"], need))
            if p.get("section") not in secs:
                bad.append("PRESENT %r: section %r is not one of %s" % (k, p.get("section"), sorted(secs)))
            if p.get("level") not in ("basic", "advanced", "fixed"):
                bad.append("PRESENT %r: level %r" % (k, p.get("level")))
            for w in ("label", "help", "says"):
                if p.get(w) and _INTERNAL.search(p[w]):
                    bad.append("PRESENT %r: its %s %r names something internal (a W-number, a §, a file, a member name)" % (k, w, p[w]))
            if p.get("help") and (p["help"].count(". ") or not p["help"].endswith(".")):
                bad.append("PRESENT %r: its help is not ONE sentence: %r" % (k, p["help"]))
    bad += ["PRESENT names %r, which no member under the model is" % k for k in PRESENT if k not in names]
    return bad


def machine_problems(tables):
    """the page's forms: every loader member has one, every MACHINE name is a member, every override and every `of` names a
    table that exists (and an override a member of that table)"""
    ids = {t["id"]: set(t["members"]) for t in tables}
    names = {k for t in tables for k in t["members"]}
    bad = ["the loader parses %r (%s) and MACHINE has no page form for it" % (k, t["id"]) for t in tables if t["id"] not in NOT_PROFILE
           for k in t["members"] if not machine(t["id"], k)]
    bad += ["MACHINE names %r, which no loader table parses" % k for k in MACHINE if k not in names]
    bad += ["MACHINE_IN names %r in %s, which that table does not parse" % (k, tid) for (tid, k) in MACHINE_IN
            if k not in ids.get(tid, ())]

    def walk(f, where):
        if not isinstance(f, dict):
            return
        for tid in f.get("of") if isinstance(f.get("of"), list) else []:
            if tid not in ids:
                bad.append("%s: its form names the table %r, which does not exist" % (where, tid))
        for k in ("of", "key", "val"):
            if isinstance(f.get(k), dict):
                walk(f[k], where)
    for (tid, k), f in MACHINE_IN.items():
        walk(f, "%s %s" % (tid, k))
    for k, f in MACHINE.items():
        walk(f, k)
    return bad

_ARR = re.compile(r'static const char \*const ([A-Za-z_0-9]+)((?:\[[^\]]*\])+)\s*=\s*\{(.*?)\};', re.S)
_KEYS = re.compile(r'keys_ok\(&?c,\s*[^,]+,\s*(.+?),\s*("[^"]*"|[a-z_]+),\s*([^)]*)\)')
_FUNC = re.compile(r'^(?:static\s+)?[a-z_][\w \*]*?\b([a-z_][a-z_0-9]*)\s*\([^;\n]*$', re.M)


def _read(p):
    try:
        return open(p, encoding="utf-8").read()
    except OSError as e:
        raise SystemExit("profile_schema: %s: %s" % (p, e))


def _bodies(src):
    """[(start, end, name)] — each function's body (its outermost braces), comments and strings skipped: a list belongs to the
    function whose body holds it"""
    out, i, n = [], 0, len(src)
    for m in _FUNC.finditer(src):
        j = src.find("{", m.end() - 1)
        semi = src.find(";", m.end() - 1)
        if j < 0 or (0 <= semi < j):
            continue
        depth, k = 0, j
        while k < n:
            ch = src[k]
            if src.startswith("/*", k):
                k = src.find("*/", k + 2) + 2
                continue
            if src.startswith("//", k):
                k = src.find("\n", k)
                continue
            if ch in "\"'":
                q, k = ch, k + 1
                while k < n and src[k] != q:
                    k += 2 if src[k] == "\\" else 1
            elif ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
                if not depth:
                    break
            k += 1
        out.append((j, k, m.group(1)))
    return out


def loader_tables(text=None):
    """[{id, what, members}] — every member list the loader's key check takes (the arrays named in `keys_ok`'s list and extra
    arguments, the nearest declaration above the call), each row of a 2-D list its own table; plus pf_doc.c's TOP_KEYS"""
    src = text if text is not None else _read(LOADER)
    arrs = []
    for m in _ARR.finditer(src):
        body = m.group(3)
        rows = re.findall(r'\{([^{}]*)\}', body) if m.group(2).count('[') > 1 else [body]
        arrs.append((m.start(), m.group(1), [re.findall(r'"([^"]+)"', r) for r in rows]))
    bodies = _bodies(src)
    out, seen, ids = [], set(), {}
    for m in _KEYS.finditer(src):
        what = m.group(2).strip('"')
        for nm in re.findall(r'\b[A-Za-z_][A-Za-z_0-9]*\b', m.group(1) + " " + m.group(3)):
            cand = [a for a in arrs if a[1] == nm and a[0] < m.start()]
            if not cand:
                continue
            pos, arr, rows = cand[-1]
            if pos in seen:
                continue
            seen.add(pos)
            fn = [f for a, b, f in bodies if a < pos < b]
            base = "%s.%s" % (fn[-1] if fn else "lib", arr)
            ids[base] = ids.get(base, 0) + 1
            base += "" if ids[base] == 1 else "#%d" % ids[base]   # (a second list of that name in the function)
            for k, row in enumerate(rows):
                out.append({"id": base + ("[%d]" % k if len(rows) > 1 else ""), "what": what, "members": row})
    top = re.search(r'static const char \*const TOP_KEYS\[\]\s*=\s*\{(.*?)\};', _read(PF_DOC), re.S)
    if not top:
        raise SystemExit("profile_schema: pf_doc.c: no TOP_KEYS")
    out.append({"id": "pf_doc.TOP_KEYS", "what": "the export document", "members": re.findall(r'"([^"]+)"', top.group(1))})
    if len(out) < 30:
        raise SystemExit("profile_schema: the loader read as %d tables (at least 30)" % len(out))
    return out


def form(what, name):
    if name in {v[1] for v in NOT_PROFILE.values()}:
        return "library data, never in a profile: " + next(v[0] for v in NOT_PROFILE.values() if v[1] == name)
    return FORM_OF.get((what, name)) or FORMS.get(name)


EXPORT_SRC = (os.path.join(HERE, "..", "omcid", "omcid_profile.c"), "omcid_profile_export_rb")


def not_profile_problems(tables, export_text=None):
    """every NOT_PROFILE table is a loader table; the member holding it is parsed; the export writer never emits that member"""
    ids = {t["id"]: t for t in tables}
    holders = {k for t in tables for k in t["members"]}
    bad = ["NOT_PROFILE names %r, which is no loader table" % tid for tid in NOT_PROFILE if tid not in ids]
    bad += ["NOT_PROFILE's holding member %r is parsed by no loader table" % h for _r, h in NOT_PROFILE.values() if h not in holders]
    if export_text is None:
        src = _read(EXPORT_SRC[0])
        b = [x for x in _bodies(src) if x[2] == EXPORT_SRC[1]]
        if not b:
            return bad + ["the export writer %s was not found in %s" % (EXPORT_SRC[1], EXPORT_SRC[0])]
        export_text = src[b[0][0]:b[0][1]] + _read(PF_DOC)
    for tid, (why, h) in NOT_PROFILE.items():
        if re.search(r'"\\?"?%s\\?"?"' % re.escape(h), export_text) or re.search(r'"%s"' % re.escape(h), export_text):
            bad.append("the profile export writes %r (%s): library data would travel in a shared profile" % (h, tid))
    return bad


MAPS = ("cells", "id_values", "id_get_values", "named_by_id", "modes", "id_common", "id_get_common", "values",
        "cp_hw_ver_sync", "fidelity_asks")   # (the asks' ids: the keys of the library's table of asks — data, as a coordinate or an id)
OPAQUE = ("policy",)   # (a model's / family's policy: {slot: word} or {v: …, evidence}: the slots are PROFILE_POLICY's — `policy`
                       #  below — not members of the loader's key lists; not walked)


def compiled_keys(paths=None):
    """{key: where} — every member name the compiler emits in the compiled library and the synthetic one (a key of a map whose
    keys are data — a coordinate, an id, an attribute, a slot, a mode — left out: MAPS, and every key of digits)"""
    if paths is None:
        paths = []
        for d in (BUILD, SYNTH):
            if d == SYNTH and not os.path.isfile(os.path.join(d, "personas.json")):
                continue                     # (the synthetic library is a development fixture: read where the tree has it)
            paths.append(os.path.join(d, "personas.json"))
            rd = os.path.join(d, "mib_rows")
            paths += [os.path.join(rd, f) for f in sorted(os.listdir(rd))] if os.path.isdir(rd) else []
    out = {}

    def walk(x, parent, where):
        if isinstance(x, dict):
            if parent in OPAQUE:
                return
            for k, v in x.items():
                if parent in MAPS or re.match(r"^[0-9.x]+$", k):
                    walk(v, None, where)
                    continue
                out.setdefault(k, where)
                walk(v, k, where)
        elif isinstance(x, list):
            for v in x:
                walk(v, parent, where)
    for p in paths:
        try:
            walk(json.load(open(p, encoding="utf-8")), None, os.path.relpath(p, os.path.join(HERE, "..", "..")))
        except (OSError, ValueError) as e:
            raise SystemExit("profile_schema: %s: %s (make library first)" % (p, e))
    return out


def problems(tables=None, emitted=None):
    """[problem…] in the three directions"""
    tables = tables if tables is not None else loader_tables()
    names = {k for t in tables for k in t["members"]}
    bad = ["the loader parses %r (%s, %s) and FORMS has no form for it" % (k, t["id"], t["what"]) for t in tables
           if t["id"] not in NOT_PROFILE for k in t["members"] if not form(t["what"], k)]
    bad += ["FORMS names %r, which no loader table parses" % k for k in FORMS if k not in names]
    emitted = emitted if emitted is not None else compiled_keys()
    bad += ["the compiler emits %r (%s) and no loader table parses it" % (k, w) for k, w in sorted(emitted.items())
            if k not in names]
    return bad + machine_problems(tables) + present_problems(tables) + words_problems(tables) + not_profile_problems(tables)


def schema():
    tables = loader_tables()
    bad = problems(tables)
    if bad:
        raise SystemExit("profile_schema: " + "; ".join(bad[:8]))
    cells = []
    for c, (kind, width, name) in ident_cells.COORDS.items():
        e = {"coord": c, "kind": kind, "name": name}
        if width:
            e["width"] = width
        if c in ident_cells.NUM:
            e["range"] = list(ident_cells.NUM[c][1:])
        if kind == "flag":
            e["range"] = [0, 1]
        if c == "256.4":
            e["per_mode"] = 1
        cells.append(e)
    pol = [{"name": r["name"], "role": r["role"], "words": r["words"], "form": r["form"]} if r["form"] else
           {"name": r["name"], "role": r["role"], "words": r["words"]} for r in profile_fields_src.policy()]
    facts = [{"kind": r["kind"], "sw": 1} if r["sw"] else {"kind": r["kind"]} for r in profile_fields_src.facts()]
    return {
        "format": FORMAT,
        "doc": [{"id": t["id"], "what": t["what"],
                 "members": [dict({"k": k, "f": form(t["what"], k), "t": machine(t["id"], k)},
                                  **({"p": present(t["id"], k)} if present(t["id"], k) else {})) for k in t["members"]]}
                for t in tables],
        "sections": SECTIONS,   # (each member's presentation in its own "p": xz keeps the repeats cheaper than a shared map)
        "not_profile": {tid: why for tid, (why, _h) in NOT_PROFILE.items()},
        "words": {"modes": MODE_LABELS, "results": RESULT_WORDS, "actions": ACTION_WORDS},
        "sentences": SENTENCES,
        "cells": cells,
        "cell_states": list(ident_cells.STATES) + ["inferred", "typed", "modes"],
        "policy": pol,
        "facts": facts,
        "bounds": {"upload_records": lib_dist.UPLOAD_RECS_MAX, "record_values": mib_rows.RECORD_VALUES,
                   "raw_sources": mib_rows.RAW_SOURCES, "line": lib_dist.LINE_MAX, "token": lib_dist.TOKEN_MAX,
                   "local_profiles": 4},
        "classes": {"engine_owned": list(mib_rows.ENGINE_OWNED), "engine_valued": list(mib_rows.ENGINE_VALUED),
                    "shown_over_owned": list(mib_rows.SHOWN_OVER_OWNED), "module_made": list(mib_rows.MODULE_MADE)},
        "card_identity": card_identity(),
        "layouts": {"table": "/usr/share/omci-ng/oem_tables/<sha256>.json",
                    "module": "/usr/share/omci-ng/assist/me751.json",
                    "module_attrs": "classes.<class>.attrs: [name, size, props, format, OMCC mask] per attribute, attribute n at "
                                    "index n-1 (props: R readable, W writable, S set by create, T a table); `a4` the class's layout "
                                    "at OMCC 0xA4 / 0xB4",
                    "defaults": "an attribute's default is the model's class entry's (`classes[].defaults`), else zero bytes"},
    }


# THE CARD-IDENTITY DERIVATION — the kinds (gpon_keys.c UCELL_KIND) and the sources (gpon_keys.c CARD_SRC) a model's
# cp_hw_ver_sync names, READ from the C (never a second list), each with the label / help the pages show: one plain sentence, no
# internal reference (the selftest checks both, both ways)
GPON_KEYS_C = os.path.join(HERE, "..", "common", "gpon_keys.c")
CARD_KIND_TEXT = {
    "5.4": ("Card slot: expected equipment ID", "The equipment ID the operator's ONT reports as expected in a card slot."),
    "5.5": ("Card slot: actual equipment ID", "The equipment ID the operator's ONT reports for the card in a slot."),
    "6.3": ("Card serial number", "The serial number the operator's ONT reports for each of its cards."),
    "6.4": ("Card version", "The hardware version the operator's ONT reports for each of its cards."),
    "6.5": ("Card vendor ID", "The vendor ID the operator's ONT reports for each of its cards."),
    "6.9": ("Card equipment ID", "The equipment ID the operator's ONT reports for each of its cards."),
}
CARD_SRC_TEXT = {
    "serial": ("The GPON serial", "The module's own GPON serial number, as the OLT reads it."),
    "serial_vendor": ("The serial's vendor code", "The first four letters of the module's GPON serial number."),
    "ont_version": ("The ONT version", "The ONT version the module presents to the OLT."),
    "equipment_id": ("The equipment ID", "The equipment ID the module presents to the OLT."),
    "vendor_id": ("The vendor ID", "The vendor ID the module presents to the OLT."),
    "mac": ("The MAC address", "The module's own MAC address."),
    "empty": ("Empty", "Zero bytes, as the operator's ONT leaves the field empty."),
}
INTERNAL_REF = re.compile(r"\b(W\d{3,}|TASKS|DEVIATIONS|#\d+|ED\d|IDR)\b")


def card_vocab(text=None):
    """(kinds [(coord, width)], sources [word]) as gpon_keys.c states them"""
    t = text if text is not None else _read(GPON_KEYS_C)
    m = re.search(r"UCELL_KIND\[GK_UCELL_KINDS\] = \{(.*?)\};", t, re.S)
    kinds = [("%s.%s" % (a, b), int(w)) for a, b, w in re.findall(r"\{\s*(\d+),\s*(\d+),\s*(\d+)\s*\}", m.group(1))] if m else []
    m = re.search(r"CARD_SRC\[GK_CS__N\] = \{(.*?)\};", t, re.S)
    srcs = re.findall(r'"([a-z_]+)"', m.group(1)) if m else []
    return kinds, srcs


def card_problems(kinds=None, srcs=None):
    if kinds is None:
        kinds, srcs = card_vocab()
    bad = []
    if not kinds or not srcs:
        bad.append("gpon_keys.c: the card kinds or sources cannot be read")
    for name, have, table in (("kind", [k for k, _ in kinds], CARD_KIND_TEXT), ("source", srcs, CARD_SRC_TEXT)):
        for k in have:
            if k not in table:
                bad.append("card identity: the %s %s has no label / help" % (name, k))
        for k in table:
            if k not in have:
                bad.append("card identity: a label for the %s %s, which gpon_keys.c does not have" % (name, k))
        for k, (lab, hlp) in table.items():
            for what, x in (("label", lab), ("help", hlp)):
                if not x or INTERNAL_REF.search(x) or x.count(". ") or (what == "help" and not x.endswith(".")):
                    bad.append("card identity: the %s %s's %s is not one plain sentence without an internal reference" % (name, k, what))
    return bad


def card_identity():
    kinds, srcs = card_vocab()
    return {"member": "cp_hw_ver_sync",
            "kinds": [{"coord": k, "width": w, "label": CARD_KIND_TEXT[k][0], "help": CARD_KIND_TEXT[k][1]} for k, w in kinds],
            "sources": [{"word": s, "label": CARD_SRC_TEXT[s][0], "help": CARD_SRC_TEXT[s][1],
                         "widths": "8" if s == "serial" else "4+" if s == "serial_vendor" else "6+" if s == "mac" else "any"}
                        for s in srcs],
            "presets": {"0": {}, "1": {"6.4": "ont_version"},
                        "all": {"6.4": "ont_version", "6.5": "vendor_id", "6.9": "equipment_id"}}}


def dumps(doc):
    return json.dumps(doc, separators=(",", ":"), ensure_ascii=False) + "\n"


def selftest():
    tables = loader_tables()
    emitted = compiled_keys()
    bad = problems(tables, emitted) + card_problems()
    kinds, srcs = card_vocab()
    if not any("planted" in x for x in card_problems(kinds, srcs + ["planted"])):
        bad.append("NEGATIVE CONTROL: a card source without a label was not refused")
    CARD_SRC_TEXT["serial"], keep = ("The GPON serial", "See W1446 for it."), CARD_SRC_TEXT["serial"]
    try:
        if not any("serial's help" in x for x in card_problems(kinds, srcs)):
            bad.append("NEGATIVE CONTROL: a help with an internal reference was not refused")
    finally:
        CARD_SRC_TEXT["serial"] = keep
    # the negative controls, one per direction
    planted = [dict(t, members=t["members"] + (["planted_member"] if t["what"] == "the model" else [])) for t in tables]
    if not any("planted_member" in x and "no form" in x for x in problems(planted, emitted)):
        bad.append("NEGATIVE CONTROL: a member planted into the loader's model table was not refused")
    FORMS["planted_form"] = "x"
    try:
        if not any("planted_form" in x for x in problems(tables, emitted)):
            bad.append("NEGATIVE CONTROL: a form for nothing was not refused")
    finally:
        del FORMS["planted_form"]
    if not any("planted_key" in x for x in problems(tables, dict(emitted, planted_key="x"))):
        bad.append("NEGATIVE CONTROL: a key planted into a compiled document was not refused")
    # the presentation: a member without its label / help / section / level, and a help naming something
    # internal — and an INVENTED member with all four renders (passes), without them fails
    held = PRESENT.pop("fixed_answers")
    try:
        if not any("fixed_answers" in x and "no label" in x for x in problems(tables, emitted)):
            bad.append("NEGATIVE CONTROL: a member without its presentation was not refused")
    finally:
        PRESENT["fixed_answers"] = held
    PRESENT["refusals"] = dict(PRESENT["refusals"], help="See W1446 for the refusals.")
    try:
        if not any("names something internal" in x for x in problems(tables, emitted)):
            bad.append("NEGATIVE CONTROL: a help naming a W-number was not refused")
    finally:
        PRESENT["refusals"] = dict(PRESENT["refusals"], help="Requests the model refuses, with the result the OLT receives.")
    inv = [dict(t, members=t["members"] + (["invented_member"] if t["id"] == "fixed_of.ok" else [])) for t in tables]
    FORMS["invented_member"], MACHINE["invented_member"] = "a number: an invented member", {"t": "num", "min": 0, "max": 9}
    try:
        if not any("invented_member" in x and "no label" in x for x in problems(inv, emitted)):
            bad.append("NEGATIVE CONTROL: an invented member without its presentation was not refused")
        PRESENT["invented_member"] = _p("Invented", "A member invented to prove the page renders what the schema gains.", "answers", "basic")
        if any("invented_member" in x for x in problems(inv, emitted)):
            bad.append("an invented member WITH its presentation was refused: %s" % [x for x in problems(inv, emitted) if "invented" in x])
    finally:
        for d in (FORMS, MACHINE, PRESENT):
            d.pop("invented_member", None)
    if NOT_PROFILE and not any("travel in a shared profile" in x for x in not_profile_problems(tables, '"%s"' % next(iter(NOT_PROFILE.values()))[1])):
        bad.append("NEGATIVE CONTROL: an export that writes library data was not refused")
    if not any("planted_mode" in x for x in words_problems(tables, {"planted_mode"})):
        bad.append("NEGATIVE CONTROL: an OLT type without a plain name was not refused")
    # the page forms: a member without one, and a form naming a table that does not exist
    held = MACHINE.pop("refusals")
    try:
        if not any("refusals" in x and "no page form" in x for x in problems(tables, emitted)):
            bad.append("NEGATIVE CONTROL: a loader member without a page form was not refused")
    finally:
        MACHINE["refusals"] = held
    MACHINE_IN[("modes_of.mok", "when")] = {"t": "obj", "of": ["planted.table"]}
    try:
        if not any("planted.table" in x for x in problems(tables, emitted)):
            bad.append("NEGATIVE CONTROL: a page form naming a table that does not exist was not refused")
    finally:
        MACHINE_IN[("modes_of.mok", "when")] = {"t": "obj", "of": ["modes_of.wok"]}
    doc = schema() if not bad else None
    if doc and json.loads(dumps(doc)) != doc:
        bad.append("the schema does not survive its own JSON")
    for b in bad:
        print("  FAIL %s" % b)
    print("profile_schema selftest: %s (%d loader tables, %d members, %d compiled keys)" % (
        "FAIL" if bad else "OK", len(tables), sum(len(t["members"]) for t in tables), len(emitted)))
    return 1 if bad else 0


def main(argv):
    if argv == ["--selftest"]:
        return selftest()
    if len(argv) == 2 and argv[0] in ("--out", "--check"):
        text = dumps(schema())
        if argv[0] == "--out":
            open(argv[1], "w", encoding="utf-8").write(text)
            return 0
        try:
            have = open(argv[1], encoding="utf-8").read()
        except OSError as e:
            print("profile_schema: %s" % e, file=sys.stderr)
            return 2
        if have != text:
            print("profile_schema: %s differs from what this tree generates" % argv[1])
            return 1
        print("profile_schema: %s matches" % argv[1])
        return 0
    print(__doc__.split("\n\n")[1], file=sys.stderr)
    return 3


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
