#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""lib_dist.py — THE PERSONA LIBRARY compiled from its SOURCE: the files people and tools edit — each stock ONT described
WHOLE, once — turned into what the unit reads (library format 4: one index, and the table and row files it names), without the provenance nothing on the unit reads (as
src/kb/kb_dist.py does for kb.json).

THE SOURCE (src/presets/; any object may carry the texts `about`, `note`, `src` and `<field>_src` — read by people, never by
omcid; the loader's own rule, omcid_library.c is_text_key):
  models/ID.json       ONE OEM MODEL DOCUMENT per OEM firmware (or recording): what that stock ONT IS. {"format":
                       "oem-model-1", "id": ID (the file's name), then its SECTIONS —
                         engine         {"family": an engine of engines.json, "takes": [the family facts this model's OWN
                                        evidence confirms: a policy slot the family states (unknown_class, absent_instance,
                                        get_undefined, table_with_others), behaviours, known_classes, answers], src} — a family
                                        fact is held ONCE, in the engine, and a model names it instead of copying it (a taken
                                        slot joins the model's own `policy`; `answers` is its `unsupported`: strict -> refuse,
                                        promiscuous -> success). A fact it takes is the MODEL's statement, at the model's
                                        evidence; one it does not take is no part of the model (on
                                        the unit the family is a layer of its own). A take K needs the model's `<K>_src`: ITS
                                        evidence that the family's fact holds for it — the compiled fact carries that text and no
                                        other. A fact is held ONCE: a slot, the behaviours, the answers or the
                                        class set equal to the family's are taken, never restated; a model that does not take
                                        the behaviours may list a PROPER part of them; "leaves": [KIND…] with
                                        "leaves_src" — the facts of its family the model's own
                                        evidence shows do NOT hold for it: each a fact kind (LEAVES_KINDS) its family states
                                        and the model does not take; compiled to the model's `leaves`, the unit sets the
                                        family's statement of each aside (facts[].why `the model leaves it`)
                         identity       the CELLS, by the coordinate the OLT reads (ident_cells.py: 256.1 vendor id, 256.2
                                        version, 256.4 TM option, 257.1 equipment id, 257.2 OMCC, 257.3 vendor product code,
                                        7.I.1-6 the software images — 7.I.5 / 7.I.6 the product code and image hash a
                                        derived ME 7 presents), each a value, PER UNIT or NOT KNOWN; every coordinate of
                                        ident_cells.CORE is stated; the section's own `src`
                         service_point  THE UNI the OLT provisions services on: {"class": 11 | 329, src} or {"not_known":
                                        what would settle it} — ONE fact for every model (it compiles to `router_point` for
                                        a model with its own MIB text, to `uni_type` for one on the module's)
                         mib            {"not_decoded": WORDS, src} ALONE: the module presents its own; or ONE SHAPE,
                                        mib_rows.py's beside this file (its check() the ONE checker,
                                        mib_form()): "file" (a MIB text of persona/, the template loader's line syntax; its
                                        `[common]` / `[mode A B]` sections name the model's modes) and / or ROWS (`classes`
                                        [ROW…], not_created, not_decoded [class…], values_not_decoded) — the instances the OEM
                                        creates —, configuration + builds (what the model IS: together, required with rows),
                                        evidence (with rows only), "modes": {mode: {"not_known": what would settle it}} (a mode
                                        whose MIB the decode did not read: what names no mode loads in it as it is — compiled
                                        to the device's `mib_not_known`, with a text or rows alone), src. A model HAS ROWS
                                        (has_rows: classes, not_created or a not_decoded list) and only then are they compiled:
                                        rows_compile()'s joins (THE COMPILED ROWS, below); a text alone compiles as a text,
                                        whatever else it states
                         modes          [{name, when, src}, ..., {name, src}] — what the stock ONT does
                                        per OLT maker: the first whose `when` holds on the OLT the module KEPT, the last
                                        unconditional (gen_oem_classes.check_modes); a model whose table document states two
                                        or more takes those (one carrier: never both)
                         identify       [{on: {set: CLASS} | {create: CLASS}, while: "unidentified",
                                        as: {vendor: 4 characters | ""}, src}, …] — the requests beside OLT-G that identify the
                                        OLT as the stock ONT does (1-8 rules, each request once; OLT-G's own Set, every model's
                                        rule at any time, as {on: {set: 131}, while: "unidentified"} alone), BESIDE the modes
                                        of the document that states them: a model's own beside its own `modes`, a table
                                        document's beside its (identify_ok); an engine states its own
                         tables         {"document": a table document of oem_tables/ (format oem-tables-1: the OUTPUT of the
                                        firmware's front end, checked by that tool), src}: its class set and class layouts
                                        (gen_oem_classes.py)
                       and the model facts not yet a section, under their library names: unsupported (refuse | success |
                       default), dying_gasp, policy (the model's OWN slots and behaviours: the vocabulary of common/profile_fields.h PROFILE_POLICY), ident_pad, cp_hw_ver_sync, iop_mask, sink_classes, me_types, test_readings, classes,
                       known_classes, success_classes, absent_classes, refusals, fixed_answers, ext_lengths, module_mib,
                       veip_layout, pon_slot, ip_hosts
  devices.d/NAME.json  one DEVICE ENTRY each: who the model is to the owner and the OLT — name (the file's), label, oem,
                       evidence, evidence_from, match, model (a document of models/), lines, operators, router_advice, and
                       builds: its firmware builds, each variant a device of its own whose model is a DELTA DOCUMENT of
                       this one's (THE BUILDS OF ONE DEVICE, above source()). Nothing the OLT reads is stated here
  engines.json         {"about", "engines": [ENGINE…]} — the OMCI software FAMILIES, in the order the library lists them: name,
                       maker, software, maker_codes (the 4-letter serial maker codes that name the family where the model
                       names none), its identity cells (257.2: the OMCC version the maker's ONTs present) and its facts {v,
                       evidence, src}: answers (SHOWN: what the OEM's dispatcher does with what the OEM ONT lacks — never a
                       rule; a model takes it as its `unsupported`), policy, known_classes, success_classes, absent_classes,
                       refusals, fixed_answers, classes, ext_lengths. What only a model states (MODEL_ONLY: unsupported, a
                       service point, a MIB, …) is refused by name
  labels.json          {"about", "devices": [LABEL DEVICE…]} — the identity texts of the operators' boxes (evidence
                       provisional, no match, chosen only by name): name, label, evidence, engine, identity (cells: the values
                       its public source gives), service_point, operators — written only by its generator
  oem_tables/*.json    the table documents the models name (written by the per-OEM front ends); every document named, by the
                       models of ONE build (a table document is one per build — two models of it state a shared mib.builds)
  persona/*.ini        the MIB texts the models name; every file named by one model, every name a file

THE OUTPUT (library format 4, omcid_library.h): the INDEX {"format": 4, "devices": [ENTRIES: devices.d by file name,
then labels.json's — each names its "model"], "models": [each device's MODEL: its id, its `family` (absent: it names none —
on the unit the serial's maker code then decides) and ITS OWN statements, at its entry's evidence], "families": [the engines:
their own statements, each at its stated evidence], "oem_tables": [{id, sha256, label} of each table document the models
name]} + ONE DOCUMENT PER OEM TABLE, oem_tables/<sha256>.json beside it (omcid reads only the table of the persona in
force) — merge() is the host tools' form (provenance kept under the library's own `<field>_src` names, a taken slot's text
inside its `policy`), views() its one-dict-per-device view, installed() / installed_files() the unit's.
THE COMPILED ROWS (the form's ONE description, member by member, is the head of src/omcid/omcid_library.h — the
loader's contract): a model with rows gets `"mib_rows": true` in the index and ONE document mib_rows/<model id>.json beside
it — {"format": "model-instances-1", "id", "texts": {EVIDENCE: TEXT} (the rows that hold from the start as template lines in the
loader's own grammar: [common] / [mode …] sections from `modes`, `?` from not_uploaded / not_uploaded_in, a line's image the
row's values and the cells' FILLER at every coordinate — ident_cells.cell_field —, never the class's defaults: those are the
class's initial image, laid on the unit at the attributes a row does not name; one text per evidence word, model / provisional,
each only when it holds a line), "instances": {"rows": [{class, evidence, ids | parents, modes, on a parent row values, WHAT THE
ROW NAMES — named [attr…] (its values and per_unit), unit [attr…] (its per_unit alone: the row states
no value there, so a row's instance takes the class's default at them; a companion the module's own code makes keeps them) and on
a list row named_by_id {ID: [attr…]} (that id's values_by_id): a stated zero and an attribute it does not name are one token in a
line —, on a parent row not_uploaded / not_uploaded_in, and on a list row of a class in its ids alone not_uploaded (true) /
not_uploaded_in (its instances have no line to carry a `?`) and id_common {ATTR: hex} + id_values {ID:
{ATTR: hex}} (the row's values at an id — its `values` under that id's values_by_id —: what a SHOWN-ONLY instance at
an id the module does not hold presents, omcid_present.c; the values equal at every id of the row once in id_common,
id_values per id only the others, mib_rows.id_values_compiled)}],
"not_created": [class…], "not_decoded": [class…], "ids_alone": [class…], "value_unknown": N (the bytes of its shown
instances no row value or class default gives — the zeros the daemon counts, shown_value_unknown; absent = none),
"values_not_decoded": WORDS, "beside_text": true}[,
"upload": [{"modes": [name…], "evidence", "unknown": N, "records": HEX}…]]} — `upload` only where the model states mib.upload
(upload_compile: THE UPLOAD PLAN, its records packed 8 bytes + body each, as hex).
WHETHER THE ROWS ARE THE MODEL'S WHOLE STATEMENT: "beside_text": true where the model's `mib` states a `file` beside
its rows — they are then NOT its whole statement of instances (its text states the rest where it is the shape in force, the
template in force where it is not: a copy without the text says so too); absent = the rows are the whole statement. Beside a
text a class is stated by ONE of the two — but a T-CONT / queue / scheduler row (ENGINE_VALUED) or a UNI / VEIP
row (SHOWN_OVER_OWNED, compiled with no line there): it stands beside the text's own lines of its class, the text
what the module RUNS, the row what the OLT is SHOWN (omcid_present.c THE BINDING RULE, THE SHOWN VALUES); an upload plan's record
may then name an instance of the text. A class DECODED IN
ITS IDS ALONE (ids_alone(): under values_not_decoded, a class one of whose rows leaves at one of its ids an
attribute the class tables upload neither stated, defaulted nor per unit — values_left(), the one predicate; what the class
IN FORCE uploads; under a table document whose lists are not whole, a not-read attribute omcid's class uploads too) is
listed in `ids_alone`, ascending, and compiles no line and nothing its rows name: its rows keep their ids (a parent row its parents) as an
engine-owned class's do, and a list row its values per id (id_values) for the shown-only instance at an id the module
does not hold. Neither is in the index: both are read for the persona in force alone. THE JOINS rows_compile() refuses beside mib_rows.check: a class or parent class with no layout
(omcid's own — read from src/omcid/me_desc, the daemon's generator inputs —, a record in the model's class tables, or, where
those hold none, the model's own class entry with its attributes: the layout the loader registers); an
attribute a row names (values, values_by_id, per_unit) that its class does not PRESENT under the model — defined in a record of
the class in its table document, omcid's own where the tables hold none — one its table document did not read (its lists
not whole: the compiled entry's not_read) said so; a value at a table attribute; a value that is
not the attribute's bytes, or an attribute the class lacks; a line the loader cannot hold (a table attribute, or a number of a
size it cannot store, at or before the last attribute written; a layout differing by mode or release; a token over 254 bytes;
a line over 1022); under values_not_decoded a `model` row leaving an attribute the class tables upload unsaid; WITHOUT it a row
leaving a not-read attribute the class uploads (the model says its decode read the whole object, beside a list that is
not whole); a class stated by
the text and by a row; a row's instance of a cardholder (5.1, 5.2) or circuit pack (6.1) whose plug-in
type — its value, else a default its class's table states — is outside the module's ONE list (mib_rows.PLUGIN_TYPES, equal to
omcid_me_equip.c's) while the model's policy lacks cp_type_any, naming the word (plugin_type_ok; a class in its ids alone lays no
image and is not checked); a `parent` row of a class the module's own code makes (mib_rows.MODULE_MADE) with a
value at an attribute the OLT can WRITE — its record in the table document says `write`, omcid's class where it has none
(olt_writes; omcid_model, the one reader of the module's classes): the model's byte would reach the class's update at the OLT's
next Set; and (mandatory_missing) beside a MIB text an instance the module's own code needs given by a row
instead of a line of the text — rows can be set aside or held, a text cannot; and beside a MIB text a
class decoded in its ids alone — under its own text the module's template is not loaded, so nothing would give its bytes;
a row's value at another width than the module's class of a class THE MODULE KEEPS
(mib_rows.keeps: its row is laid on the module's layout); a model without a text whose own class entry states `attrs` of a kept
class; a model's own entry with `attrs` beside a record of its class in its table document (the record states the class); a
confirmed row of a class whose only layout is a provisional entry of the model's own (rows_above_entry: the entry held, the row
in force); a MIB text's cardholder / circuit pack line of a plug-in type outside the module's list without cp_type_any
(text_plugin_ok) — and, in gen_oem_classes, an empty attribute list on a kept class and a PM class against the loader's rule.

THE ID GRAMMAR: a model's id, the model a device names and a table document's id are 1-40 of A-Z a-z
0-9 _ (ID_RE, id_ok) — the loader's, which refuses the WHOLE library otherwise; the library's tests prove the two equal at the boundary
through the host loader. THE LOADER'S BOUNDS the compiler checks too, each READ from the loader (never typed here): every text of the index, of a table
document or of a rows document that the loader copies into a FIXED buffer (LOADER_TEXTS: device label / oem / equipment id
prefix / a line's operator and image / operators / an advice's text, a model's MIB file name and modes not known, a class's and
an attribute's name, a family's label / maker / software, a table's label; a rows document's texts and words) at most
loader_text_max() bytes — the call's maxlen under vstr()'s buffer, a fixed buffer's size minus 1, or omcid_library.h's define
(a label, a name, a model's `mib`: the bounds the loader's reasons are sized from) —, each document and each MIB text within
its read buffer (LOADER_DOCS), and a cell's words at most cell_words_max() bytes. A longer text fails the WHOLE library on the
unit (loader_texts_check, run by every merge()). THE TEXT RULE beside each of those bounds: every such text — and a match's vendor
id, a line's OLT vendor, a family's maker codes, a cell's words — is TEXT: well-formed UTF-8 with no control character (text_offence;
the loader's own test, omcid_library.c text_rule), so the status documents spend at most three bytes a byte on it. A rows
document's MIB texts (lines of the template grammar, never shown) are outside it.

THE JOINS the compiler checks (Refused, rc 1): one name per entry across devices, label devices and engines, none starting x_
(the owner's local profiles' prefix); a device names a model document, every model is named by a device, a model's
id is its file's name; one device names a model (its statements take that entry's evidence); a model's and a label device's
engine is an engine; a fact a model `takes` is one its engine holds and the model does not state itself; a policy speaks the
vocabulary; one row key, one evidence per layer; every CORE cell of a model is stated; a model's MIB text holds the FILLER in the
identity's fields of its 256 / 257 lines (ident_cells.check_filler: the cells are the one carrier, the cell loop lays them over
the MIB) and has a line of its service point's class; a label device is never the box a device already is (vendor
id + equipment id); every MIB text and table document named is a file and every file is named; a key outside an entry's own
list (nothing the OLT reads in a device entry: one home per fact); a family lists a serial maker code only while every device
whose `match` names that vendor id is a model of that family (maker_codes_ok: a maker code names one family — a
model naming none takes the serial's on the unit).

    lib_dist.py --out FILE                 write the library, provenance dropped, compact (`make library` -> build/personas.json
                                           + build/oem_tables/<sha256>.json + build/mib_rows/<model id>.json; a stale document
                                           there is removed; BOTH directories always written, empty when nothing is in one —
                                           the package copies each whole)
    lib_dist.py --check FILE               FILE and its oem_tables/ and mib_rows/ == what the source gives, byte for byte, no
                                           other document, neither directory missing
    lib_dist.py --view NAME                one device as the library holds it (the compiled entry, provenance kept), JSON
    lib_dist.py --source DIR …             --out / --check / --view on another source tree
lift(entry, model, why, mib_text=TEXT) is importable too: one device in library form (a contributor's exported profile) as a device
entry + a model document of the source + its MIB text with the FILLER in the identity's fields — lower_device's inverse, a
family's facts lifted as takes, the facts it leaves as its `leaves`; a model with rows refused.
rc 0 ok · 1 a check found a difference / a refusal · 2 usage or unreadable input
merge() is importable: a host tool that reads the provenance calls it instead of reading one file.

LIMITS. The compiler checks what joins the source; every field's type and bound is the loader's (src/omcid/omcid_library.c,
which refuses the whole library on a fault). labels.json's own checks (shape, OMCI widths, no serial /
MAC / key shape, name stability) are the library's tests'. A table document is its front end's output: the model names it and its
other sections are transcriptions with their `src` — one document per firmware once the front ends write the sections they
decode. The family facts a model does not take stay the engine's alone: they reach a unit as the FAMILY layer's
own (omcid_profile.h (A)-(C): held while provisional, in force under the model's statements where the model states none).
THE ROWS: omcid's loader reads them for the persona in force alone and builds the MIB from the rows in force (the
companions a `parent` row makes beside each parent, and the row's bytes laid on the module's own class — omcid_persona.c; the
class's initial image); no shipped model has rows. WHAT A MODEL GIVES
(template_of, table_templates): its text's every class, or its rows' and not_created classes but those THE MODULE
KEEPS (mib_rows.keeps — engine-owned, module-made, a handler group's: never given a layout by a model) and those
decoded in their ids alone (the module gives their bytes, so no entry of theirs is compiled); a table
document carries, for the classes the models naming it give, the OEM's class of another layout (`replaces`) and, for the
classes their rows give, the record on a known-false entry — its own layout (the MIB alone), or a kept class's restatement of
the module's class (its defaults for the row's instance in a mode whose tables lack the class) — one document
per build, so its entries are what every model naming it gives, together. The joins read the layouts the loader gives
(omcid's generator inputs and the model's table document through gen_oem_classes: a class of its own, `replaces` or the MIB
alone, stores each attribute by its size, as the loader does); an attribute omcid's
class leaves out at the OMCC version in force stops a line there, as in any text, and the compile cannot see the version. A
row's `values` are the row's alone, in a line and in a parent row: the class's defaults are laid at run time (THE
BINDING) at the attributes a row does not name (`named`, `named_by_id`) and, on a row's instance, at its per-unit ones
(`unit`). A model with rows
is not lifted (lift() refuses it by name: its source is its decode's documents, never an
export; the library's tests assert the refusal for every rows device, shipped and synthetic). mib_rows.py, the one checker
of the shape, is beside this file: the package's own build, which copies omci-utils-ng alone, compiles a
row model as this tree does.
"""
import copy
import json
import os
import re
import sys
import threading
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import ident_cells  # noqa: E402
import json_source  # noqa: E402  (a source file as JSON: the keys ending in @, maintainers' notes, left out as it is read)
import profile_fields_src  # noqa: E402  (THE reader of the policy vocabulary's one home, common/profile_fields.h)
import vendor_mibs  # noqa: E402  (where the vendor's MIB templates are: the OpenWrt tree's helper supplies them)

FORMAT = 4
MODEL_FORMAT = "oem-model-1"

# an entry's own keys (a `<key>_src` / src / note / about text beside any of them)
DEVICE_KEYS = ("name", "label", "oem", "evidence", "evidence_from", "match", "model", "lines", "operators", "router_advice",
               "provisional_in_force", "builds")
PIF_KEYS = ("by", "date", "src")
PIF_DATE = re.compile(r"\d{4}-\d{2}-\d{2}\Z")


def automatic(d):
    """THE one reading of "the device is automatic" here (omcid_persona.c omcid_persona_automatic): a match list, evidence not
    provisional"""
    return bool(d.get("match")) and d.get("evidence") != "provisional"


def provisional_in_force_ok(d):
    """the member's form, refused on a device that is not automatic -> its value or None"""
    v = d.get("provisional_in_force")
    if v is None:
        return None
    where = "device %s: provisional_in_force" % d.get("name")
    if not isinstance(v, dict) or sorted(v) != sorted(PIF_KEYS) or v.get("by") != "owner" or \
            not isinstance(v.get("date"), str) or not PIF_DATE.match(v["date"]) or not isinstance(v.get("src"), str) or \
            not v["src"].strip():
        raise Refused("%s is {\"by\": \"owner\", \"date\": \"YYYY-MM-DD\", \"src\": his words}" % where)
    if not automatic(d):
        raise Refused("%s on a device that is not automatic (no match list, or its evidence provisional): only a name chooses "
                      "it, and a model only a name chooses has its provisional statements in force already" % where)
    return v


def provisional_held(d):
    """THE compiler's reading of omcid_persona_consents' complement: a provisional statement of the device's model is HELD — the
    device is automatic and its entry states no provisional_in_force"""
    return automatic(d) and not d.get("provisional_in_force")


MODEL_SECTIONS = ("engine", "identity", "service_point", "mib", "tables", "modes", "identify")
MODEL_FACTS = ("unsupported", "dying_gasp", "policy", "ident_pad", "cp_hw_ver_sync", "iop_mask", "sink_classes", "me_types",
               "test_readings", "classes", "known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers",
               "ext_lengths", "module_mib", "veip_layout", "pon_slot", "ip_hosts")
MODEL_KEYS = ("format", "id", "label") + MODEL_SECTIONS + MODEL_FACTS
LABEL_KEYS = ("name", "label", "evidence", "engine", "identity", "service_point", "operators")
ENGINE_KEYS = ("name", "label", "maker", "software", "maker_codes", "modes", "identify", "evidence", "identity", "answers", "start_offset", "policy",
               "known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers", "classes", "ext_lengths")
MODEL_ONLY = tuple(k for k in MODEL_KEYS if k not in ENGINE_KEYS)
VOCAB = profile_fields_src.vocabulary()
SLOTS = tuple(VOCAB["slots"])   # [(slot, (words…))]
ANSWERS_AS = {"strict": "refuse", "promiscuous": "success"}   # a family's shown `answers` as the model's `unsupported` it takes
TAKES = tuple(s for s, _ in SLOTS) + ("behaviours", "known_classes", "answers")
LEAVES_KINDS = tuple(r["kind"] for r in profile_fields_src.facts() if r["sw"] and r["kind"] in ENGINE_KEYS)
TAKE_KIND = dict({s: "policy" for s, _ in SLOTS}, behaviours="policy", known_classes="known_classes")
ROW_KEYS = {"refusals": lambda r: (r.get("class"), tuple(sorted(r.get("actions") or []))),
            "fixed_answers": lambda r: (r.get("class"), r.get("action"), r.get("instance"), r.get("mask")),
            "classes": lambda r: (r.get("class"),)}
# the order a compiled entry / model / family lists its members in (the loader's ENTRY_KEYS / MODEL_KEYS / FAM_KEYS; the texts
# follow their member)
ENTRY_ORDER = ("name", "label", "oem", "evidence", "evidence_from", "match", "model", "builds", "build_of", "build", "lines",
               "operators", "router_advice", "provisional_in_force", "fidelity")
MODEL_ORDER = ("id", "family", "leaves", "cells", "modes", "identify", "mib", "mib_values", "mib_not_known", "mib_rows", "module_mib",
               "uni_type",
               "veip_layout", "pon_slot", "ip_hosts", "ident_pad", "cp_hw_ver_sync", "iop_mask",
               "router_point", "unsupported", "dying_gasp", "sink_classes", "me_types", "test_readings", "policy", "oem_tables",
               "classes", "known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers", "ext_lengths")
UNI_OF_CLASS = {11: "pptp", 329: "veip"}
ROWS_DIR = "mib_rows"                 # the compiled rows of a model: <library dir>/mib_rows/<model id>.json
ROWS_FORMAT = "model-instances-1"
LINE_MAX = 1022                       # the template loader reads 1023 bytes a line (fgets 1024: the line and its newline)
TOKEN_MAX = 254                       # a decoded token reaching 255 bytes fails the load (common/omng_mibtok.h omng_mibtok_decode)
NUM_SIZES = (1, 2, 4, 8)              # a number attribute the loader can store (any other size fails the load)
ID_RE = re.compile(r"[A-Za-z0-9_]{1,40}\Z")
ID_WORDS = "1-40 of A-Z, a-z, 0-9, _"


def id_ok(where, what, s):
    """s is an id the loader takes (ID_RE) — Refused otherwise, naming it"""
    if not isinstance(s, str) or not ID_RE.match(s):
        raise Refused("%s: %s %r is not %s — the module's loader refuses it, and with it the WHOLE library" % (
            where, what, s, ID_WORDS))


class Refused(Exception):
    pass


def is_text(k):
    """a provenance text: the loader's own rule (omcid_library.c is_text_key)"""
    return k in ("about", "note", "src") or (len(k) > 4 and k.endswith("_src"))


def _load(path, pr):
    try:
        with open(path, encoding="utf-8") as f:
            return json_source.drop(json.load(f))                # (a note is no part of the source's statements)
    except (OSError, ValueError) as e:
        raise Refused("%s: %s" % (os.path.relpath(path, pr), e))


def _keys_ok(what, obj, keys):
    extra = sorted(k for k in obj if k not in keys and not is_text(k))
    if extra:
        raise Refused("%s: %s — not a member of it (one home per fact: %s)" % (what, ", ".join(extra), ", ".join(keys)))


def _dir_json(pr, sub, what):
    out = []
    dd = os.path.join(pr, sub)
    for fn in sorted(os.listdir(dd)) if os.path.isdir(dd) else []:
        if not fn.endswith(".json"):
            raise Refused("%s/%s: not a .json file" % (sub, fn))
        d = _load(os.path.join(dd, fn), pr)
        if not isinstance(d, dict):
            raise Refused("%s/%s: one %s object" % (sub, fn, what))
        out.append((fn[:-5], d))
    return out


BUILDS_KEYS = ("default", "variants")
VARIANT_KEYS = ("build", "name", "label", "oem", "evidence", "evidence_from", "model", "lines")
DELTA_DOC_KEYS = ("format", "id", "label", "base", "delta")
DELTA_KEYS = ("tables", "identity", "builds", "evidence", "rows", "text_values")
VERSION_CELLS = ("7.0.1", "7.1.1")
BUILD_MAX = 14                        # an ME 7 version: 14 bytes (omcid_library.c, a build's text)
_TLS = threading.local()              # (the host tools compile in threads: each thread its own registry, never a shared one)


def _deltas():
    """THIS THREAD's registry of the last source(): a flattened model's id -> {"base", "values": [compiled text values]} — read by
    the joins and lower_model in the same thread"""
    if not hasattr(_TLS, "d"):
        _TLS.d = {}
    return _TLS.d


def _text_tokens(line):
    """the template loader's TOKENS of one text line (common/omng_mibtok.h: blank-separated, a token opening with ' or " runs to
    the same quote, '#' ends the line) -> [token…] without the quotes"""
    out, k, s = [], 0, line.split("#", 1)[0].rstrip("\r\n")
    while k < len(s):
        if s[k] == " ":
            k += 1
            continue
        if s[k] in "'\"":
            e = s.find(s[k], k + 1)
            e = len(s) if e < 0 else e
            out.append(s[k + 1:e])
            k = e + 1
        else:
            e = s.find(" ", k)
            e = len(s) if e < 0 else e
            out.append(s[k:e])
            k = e
    return out


def _text_line_tokens(text, cls, inst):
    """the attribute tokens [token for attribute 1…] of the line (cls, inst) of a MIB text, or None (no such line; '?' / '*' a
    flag token of its own, as the loader consumes it)"""
    for ln in text.splitlines():
        if ln.lstrip().startswith(("[", "#")):
            continue
        t = _text_tokens(ln)
        if t and t[0][:1] in ("?", "*"):
            t = t[1:]
        try:
            if len(t) >= 2 and int(t[0], 0) == cls and int(t[1], 0) == inst:
                return t[2:]
        except ValueError:
            continue
    return None


def lay_values(text, values):
    """THE LOADER'S LAYING of a build variant's compiled `mib_values` over its base's text, in Python (omcid_library.c
    mib_value_lay: the token of attribute `attr` of the line class / id replaced by `written`, every other byte kept) — the host
    """
    lines = text.split("\n")
    for v in values or []:
        for k, ln in enumerate(lines):
            body, spans, i = ln.split("#", 1)[0], [], 0
            while i < len(body):
                if body[i] == " ":
                    i += 1
                    continue
                if body[i] in "'\"":
                    e = body.find(body[i], i + 1)
                    j = len(body) if e < 0 else e + 1
                else:
                    e = body.find(" ", i)
                    j = len(body) if e < 0 else e
                spans.append((i, j))
                i = j
            if spans and body[spans[0][0]] in "?*":
                spans = spans[1:]
            toks = [body[x:y] for x, y in spans]
            try:
                hit = len(toks) > 1 + v["attr"] and int(toks[0], 0) == v["class"] and int(toks[1], 0) == v["id"]
            except ValueError:
                hit = False
            if hit:
                x, y = spans[1 + v["attr"]]
                lines[k] = ln[:x] + v["written"] + ln[y:]
                break
    return "\n".join(lines)


def _expand_builds(devs, models):
    """the source's devices with every build variant expanded into a device of its own (its `build_of`, `build`) and the base
    given its `builds` [(build, name)…] — refusals (iv) and (v)"""
    out = []
    for d in devs:
        b = d.get("builds")
        if b is None:
            out.append(d)
            continue
        where = "device %s: builds" % d["name"]
        if not isinstance(b, dict) or not isinstance(b.get("variants"), list) or not b["variants"]:
            raise Refused("%s is {\"default\": BUILD, \"variants\": [VARIANT…]}" % where)
        _keys_ok(where, b, BUILDS_KEYS)
        base_m = models.get(d.get("model")) or {}
        seen = [b.get("default")]
        if not isinstance(b.get("default"), str) or b["default"] not in ((base_m.get("mib") or {}).get("builds") or []):
            raise Refused("%s: default %r is not a build its model %s states (mib.builds) — (v)" % (
                where, b.get("default"), d.get("model")))
        base = dict(d)
        base["builds"] = [(b["default"], d["name"])]
        variants = []
        for v in b["variants"]:
            if not isinstance(v, dict):
                raise Refused("%s: a variant is an object" % where)
            _keys_ok("%s: variant %s" % (where, v.get("name")), v, VARIANT_KEYS)
            bv = v.get("build")
            if not isinstance(bv, str) or not 0 < len(bv) <= BUILD_MAX:
                raise Refused("%s: a variant's build is an ME 7 version of 1-%d characters (got %r)" % (where, BUILD_MAX, bv))
            if bv in seen:
                raise Refused("%s: build %s twice — one variant per build, the default included (v)" % (where, bv))
            seen.append(bv)
            vm = models.get(v.get("model")) or {}
            if vm.get("base") != d.get("model"):
                raise Refused("%s: variant %s names model %r, which is no delta of the device's model %s (iv)" % (
                    where, v.get("name"), v.get("model"), d.get("model")))
            if bv not in ((vm.get("delta") or {}).get("builds") or []):
                raise Refused("%s: variant %s is build %s, which its model %s does not state (delta.builds)" % (
                    where, v.get("name"), bv, v.get("model")))
            e = {k: v[k] for k in v if k != "build"}
            e["build_of"], e["build"] = d["name"], bv
            variants.append(e)
            base["builds"].append((bv, v.get("name")))
        out.append(base)
        out.extend(variants)
    for d in out:
        if "build_of" not in d and "base" in (models.get(d.get("model")) or {}):
            raise Refused("device %s names the delta model %s: a delta is a build variant of its base's device, listed in "
                          "that device's builds (iv)" % (d["name"], d["model"]))
    return out


def _tables_core(doc):
    """a table document's members an OLT reads (its tables, defined options, modes) — the header's image / sha256 / addresses
    are the build's, not a difference of shape"""
    return {k: doc.get(k) for k in ("tables", "defined_options", "modes", "attrs_whole", "classes_whole", "std_types")}


def _flatten(models, pr):
    """the source's models with every DELTA DOCUMENT flattened into a whole model (its base's statements, the delta laid over) —
    refusals (i), (ii), (iv); _deltas() records each one's base and compiled text values"""
    import gen_oem_classes
    _deltas().clear()
    out = dict(models)
    for mid, m in sorted(models.items()):
        if "base" not in m and "delta" not in m:
            continue
        where = "model %s" % mid
        _keys_ok(where, m, DELTA_DOC_KEYS)
        bid, d = m.get("base"), m.get("delta")
        if bid not in models:
            raise Refused("%s: base %r is not a document of models/" % (where, bid))
        if "base" in models[bid] or "delta" in models[bid]:
            raise Refused("%s: its base %s is itself a delta — one level: a build is a delta of the device's model (iv)" % (
                where, bid))
        if not isinstance(d, dict) or not d:
            raise Refused("%s: delta is an object of %s" % (where, ", ".join(DELTA_KEYS)))
        _keys_ok(where + ": delta", d, DELTA_KEYS)
        if not isinstance(m.get("label"), str) or not m["label"]:
            raise Refused("%s: a delta document states its label" % where)
        base = models[bid]
        f = copy.deepcopy(base)
        f["id"], f["label"] = mid, m["label"]
        for k in m:
            if is_text(k):
                f[k] = m[k]
        changed = set()
        mib = f.setdefault("mib", {})
        if "builds" in d:
            bl = d["builds"]
            if not isinstance(bl, list) or not bl or set(bl) & set(mib.get("builds") or []):
                raise Refused("%s: delta.builds is a non-empty list of builds the base does not state" % where)
            mib["builds"] = list(bl)
        else:
            raise Refused("%s: delta.builds names the build(s) the delta is" % where)
        if "tables" in d:
            t = d["tables"]
            if not isinstance(t, dict) or not t.get("document"):
                raise Refused("%s: delta.tables is {document, src}" % where)
            try:
                a = gen_oem_classes.load_tables((base.get("tables") or {}).get("document"), pr) if base.get("tables") else {}
                b = gen_oem_classes.load_tables(t["document"], pr)
            except gen_oem_classes.Bad as e:
                raise Refused("%s: %s" % (where, e))
            if base.get("tables", {}).get("document") == t["document"]:
                raise Refused("%s: delta.tables names the base's own table document (i)" % where)
            if _tables_core(a) != _tables_core(b):
                changed.add("tables")
            f["tables"] = dict(t)
        for c, cell in sorted((d.get("identity") or {}).items()):
            old = (base.get("identity") or {}).get(c)
            strip = lambda x: {k: v for k, v in (x or {}).items() if not is_text(k)}   # noqa: E731
            if old is not None and strip(old) == strip(cell):
                raise Refused("%s: delta.identity %s states the base's own value — the build does not differ there (i)" % (
                    where, c))
            f.setdefault("identity", {})[c] = cell
            changed.add("cell " + c)
        if "evidence" in d:
            ev = d["evidence"]
            if ev not in ("model", "provisional") or ev == mib.get("evidence"):
                raise Refused("%s: delta.evidence %r — model or provisional, other than the base's (i)" % (where, ev))
            mib["evidence"] = ev
            for r in mib.get("classes") or []:
                if r.get("evidence") and r["evidence"] != ev:
                    r["evidence"] = ev
            for u in mib.get("upload") or []:
                if u.get("evidence") and u["evidence"] != ev:
                    u["evidence"] = ev
        text = None
        if mib.get("file"):
            try:
                text = open(os.path.join(pr, "persona", mib["file"]), encoding="utf-8").read()
            except OSError as e:
                raise Refused("%s: its base's text %s: %s" % (where, mib["file"], e))
        if d.get("rows"):
            if not isinstance(d["rows"], list):
                raise Refused("%s: delta.rows is a list of rows" % where)
            stated = {r.get("class") for r in mib.get("classes") or []} | (_text_classes(text) if text else set())
            for r in d["rows"]:
                if not isinstance(r, dict) or r.get("class") in stated:
                    raise Refused("%s: delta.rows: class %r is stated by the base (its text or its rows) — a value of it is a "
                                  "text value, a row of a class the base states none of (i)" % (
                                      where, (r or {}).get("class") if isinstance(r, dict) else r))
                mib.setdefault("classes", []).append(copy.deepcopy(r))
                changed.add("row %s" % r["class"])
        values = []
        if d.get("text_values"):
            if not text:
                raise Refused("%s: delta.text_values over a base without a MIB text" % where)
            ctx = _rows_ctx(f, pr)
            seen = set()
            for tv in d["text_values"]:
                w = "%s: delta.text_values %s.%s@%s" % (where, (tv or {}).get("class"), (tv or {}).get("attr"),
                                                        (tv or {}).get("id"))
                if not isinstance(tv, dict) or not all(isinstance(tv.get(k), int) for k in ("class", "id", "attr")) or \
                        ("hex" in tv) == ("per_unit" in tv) or not 1 <= tv["attr"] <= 16:
                    raise Refused("%s: {class, id, attr 1-16, hex | per_unit, src}" % w)
                key = (tv["class"], tv["id"], tv["attr"])
                if key in seen:
                    raise Refused("%s: stated twice" % w)
                seen.add(key)
                toks = _text_line_tokens(text, tv["class"], tv["id"])
                if toks is None:
                    raise Refused("%s: the base's text has no line of that instance" % w)
                size, kind = _attr_of(_class_info(tv["class"], ctx, w), tv["attr"], w)
                if "per_unit" in tv:
                    if not isinstance(tv["per_unit"], str) or not tv["per_unit"].strip():
                        raise Refused("%s: per_unit is words" % w)
                    if len(toks) >= tv["attr"]:
                        raise Refused("%s: per_unit where the base's line states a value — the unit's own replaces no value "
                                      "of the text (i)" % w)
                    changed.add("per_unit %s.%s" % (tv["class"], tv["attr"]))
                    continue
                try:
                    b = bytes.fromhex(tv["hex"])
                except (TypeError, ValueError):
                    raise Refused("%s: hex is the attribute's bytes as hex" % w)
                if len(b) != size or kind not in ("num", "str"):
                    raise Refused("%s: the attribute holds %d bytes (%s), the value %d" % (w, size, kind, len(b)))
                if len(toks) >= tv["attr"]:
                    old = toks[tv["attr"] - 1]
                    try:
                        ob = int(old, 0).to_bytes(size, "big") if kind == "num" else \
                            _token_bytes(old)[:size].ljust(size, b"\0")
                    except (ValueError, OverflowError):
                        ob = None
                    if ob == b:
                        raise Refused("%s: the base's text states this very value — the build does not differ there (i)" % w)
                tok = "0x" + b.hex() if kind == "num" else _str_token(b)[0]
                values.append({"class": tv["class"], "id": tv["id"], "attr": tv["attr"], "written": tok})
                changed.add("value %s.%s" % (tv["class"], tv["attr"]))
        if not changed - {"cell " + c for c in VERSION_CELLS}:
            raise Refused("%s: the delta changes nothing but the version cells (%s) — a version-only build is listed in its base "
                          "%s's mib.builds, never a model of its own (ii)" % (where, ", ".join(VERSION_CELLS), bid))
        _deltas()[mid] = {"base": bid, "values": values}
        out[mid] = f
    return out


def source_device(name, pr=HERE):
    """
    reading: never devices.d/<name>.json, which a variant has none of) -> (entry, its model, flattened)"""
    devs, models, _l, _e = source(pr, labels=False)
    for d in devs:
        if d.get("name") == name:
            return d, models[d["model"]]
    raise Refused("no device %s in the source" % name)


def source(pr=HERE, labels=True):
    """(device entries, {id: model}, label devices, engines) as the source holds them — Refused on a part that does not join.
    """
    eg = _load(os.path.join(pr, "engines.json"), pr)
    if not isinstance(eg, dict) or set(eg) - {"about", "engines"} or not isinstance(eg.get("engines"), list):
        raise Refused("engines.json: expected {\"about\", \"engines\": [...]}")
    lb = _load(os.path.join(pr, "labels.json"), pr) if labels else {"devices": []}
    if not isinstance(lb, dict) or set(lb) - {"about", "devices"} or not isinstance(lb.get("devices"), list):
        raise Refused("labels.json: expected {\"about\", \"devices\": [...]} (its generator writes it)")
    devs, models = [], {}
    for name, d in _dir_json(pr, "devices.d", "device"):
        if d.get("name") != name:
            raise Refused("devices.d/%s.json: one device object whose name is the file's (%s)" % (name, name))
        _keys_ok("device %s" % name, d, DEVICE_KEYS)
        provisional_in_force_ok(d)
        devs.append(d)
    for mid, m in _dir_json(pr, "models", "model"):
        if m.get("format") != MODEL_FORMAT or m.get("id") != mid:
            raise Refused("models/%s.json: an %s document whose id is the file's name" % (mid, MODEL_FORMAT))
        id_ok("models/%s.json" % mid, "the model's id", mid)
        if "base" not in m and "delta" not in m:
            _keys_ok("model %s" % mid, m, MODEL_KEYS)
        models[mid] = m
    devs = _expand_builds(devs, models)
    models = _flatten(models, pr)
    names = {}
    for kind, lst in (("device", devs), ("label device", lb["devices"]), ("engine", eg["engines"])):
        for e in lst:
            n = e.get("name") if isinstance(e, dict) else None
            if not isinstance(n, str) or not n:
                raise Refused("a %s without a name" % kind)
            if n.startswith("x_"):
                raise Refused("%s %s: the prefix x_ is the owner's local profiles'" % (kind, n))
            if n in names:
                raise Refused("%s %s: the name is also a %s's" % (kind, n, names[n]))
            names[n] = kind
    for e in eg["engines"]:
        for k in MODEL_ONLY:
            if k in e:
                raise Refused("engine %s: %s — only a model states it (a family never does)" % (e["name"], k))
        _keys_ok("engine %s" % e["name"], e, ENGINE_KEYS)
        if "policy" in e:
            if not isinstance(e["policy"], dict) or "v" not in e["policy"]:
                raise Refused("engine %s: policy is a fact {v: {slot: word, behaviours}, evidence, src}" % e["name"])
            policy_ok("engine %s" % e["name"], e["policy"]["v"])
        rows_one_ev("engine %s" % e["name"], e, e.get("evidence", "provisional"))
    for d in lb["devices"]:
        _keys_ok("label device %s" % d["name"], d, LABEL_KEYS)
    engines = {e["name"]: e for e in eg["engines"]}
    used = {}
    for d in devs:
        mid = d.get("model")
        id_ok("device %s" % d["name"], "the model it names", mid)
        if mid not in models:
            raise Refused("device %s: model %r is not a document of models/" % (d["name"], mid))
        used.setdefault(mid, []).append(d["name"])
        if len(used[mid]) > 1:
            raise Refused("model %s is named by devices %s: a model's statements take its ONE entry's evidence" % (
                mid, " and ".join(used[mid])))
        rows_one_ev("model %s" % mid, models[mid], d.get("evidence", "model"))
        rows_above_entry("model %s" % mid, models[mid], d.get("evidence", "model"))
    idle = sorted(set(models) - set(used))
    if idle:
        raise Refused("models/%s.json is named by no device" % idle[0])
    for mid, m in sorted(models.items()):
        _model_ok(mid, m, engines, pr)
    for d in lb["devices"]:
        if "engine" in d and d["engine"] not in engines:
            raise Refused("label device %s: engine %r is not an engine of engines.json" % (d["name"], d["engine"]))
    maker_codes_ok(devs, models, eg["engines"])
    boxes = {}
    for d in devs:
        k = _box(models[d["model"]].get("identity"))
        if k:
            boxes[k] = d["name"]
    for d in lb["devices"]:
        k = _box(d.get("identity"))
        if k in boxes:
            raise Refused("label device %s is the box device %s already is (%s / %s): one entry per box" % (
                d["name"], boxes[k], k[0], k[1]))
    for sub, ext, member, key in (("persona", ".ini", "mib", "file"), ("oem_tables", ".json", "tables", "document")):
        ddir = os.path.join(pr, sub)
        have = sorted(f for f in os.listdir(ddir) if f.endswith(ext)) if os.path.isdir(ddir) else []
        named = {}
        for mid, m in sorted(models.items()):
            f = (m.get(member) or {}).get(key)
            if f is None:
                continue
            f = f if ext == ".ini" else f + ext
            variant_text = ext == ".ini" and f in named and (_deltas().get(mid) or {}).get("base") == named[f]
            if f in named and ext == ".ini" and not variant_text:
                raise Refused("%s/%s is named by two models (%s, %s): one text per model" % (sub, f, named[f], mid))
            if f in named and not variant_text and not same_build(models[named[f]], m):
                raise Refused("%s/%s is named by a model of another build (%s, %s): one table document per build — a model "
                              "of the same build states it in mib.builds" % (sub, f, named[f], mid))
            named.setdefault(f, mid)
        bad = ["model %s: %s/%s is not a file" % (named[f], sub, f) for f in sorted(named) if f not in have]
        bad += ["%s/%s is named by no model" % (sub, f) for f in have if f not in named]
        if bad:
            raise Refused("; ".join(bad))
    return devs, models, lb["devices"], eg["engines"]


def _box(identity):
    """(vendor id, equipment id) when both cells are text values, else None"""
    identity = identity or {}
    v = [(identity.get(c) or {}).get("text") for c in ("256.1", "257.1")]
    return tuple(v) if all(v) else None


def fam_policy(fam):
    """a family's policy statement {slot: word, behaviours: [...]} ({} = none)"""
    return (fam.get("policy") or {}).get("v") or {}


def taken(fam, k):
    """the value of family fact k a model takes (a slot's word, the behaviours, the class set, the answers), None = not held"""
    if k in dict(SLOTS) or k == "behaviours":
        v = fam_policy(fam).get(k)
        return v if v else None
    return (fam.get(k) or {}).get("v") if k in fam else None


def policy_ok(what, pol):
    """a `policy` holds the slots by their words and the behaviours (none twice) — Refused otherwise"""
    if not isinstance(pol, dict):
        raise Refused("%s: policy is an object {slot: word, behaviours: [...]}" % what)
    words = dict(SLOTS)
    for k, v in pol.items():
        if is_text(k):
            continue
        if k == "behaviours":
            if not isinstance(v, list) or any(b not in VOCAB["behaviours"] for b in v) or len(set(v)) != len(v):
                raise Refused("%s: policy.behaviours is a list of the behaviours (%s), each once" % (what, ", ".join(VOCAB["behaviours"])))
        elif k not in words:
            raise Refused("%s: policy.%s is not a slot (%s, behaviours)" % (what, k, ", ".join(words)))
        elif v not in words[k]:
            raise Refused("%s: policy.%s %r is not one of its words (%s)" % (what, k, v, " | ".join(words[k])))


def rows_one_ev(what, obj, default_ev):
    """
    provisional evidence (its rows are then read in one pass, in the document's order)"""
    for kind, key in ROW_KEYS.items():
        seen = {}
        for r in obj.get(kind) or []:
            if not isinstance(r, dict):
                continue
            ev = r.get("evidence", default_ev)
            conf = ev != "provisional"
            k = key(r)
            if k in seen and seen[k] != conf:
                raise Refused("%s: %s %s stated under a confirmed and a provisional evidence (one key, one evidence)" % (
                    what, kind, "/".join(str(x) for x in k if x is not None)))
            seen[k] = conf


def rows_above_entry(what, m, default_ev):
    """
    (`classes` with `attrs`) that are every one PROVISIONAL is Refused: on a model the identity chose, the provisional entry is
    held while the row is in force (omcid_profile.h R6), so the class has no registration and the row's creation fails the
    whole MIB. default_ev: the evidence of the model's one device (an entry's own, else it)"""
    mib = m.get("mib") if isinstance(m.get("mib"), dict) else {}
    hands = {}
    for e in m.get("classes") or []:
        if isinstance(e, dict) and isinstance(e.get("class"), int) and isinstance(e.get("attrs"), list):
            hands.setdefault(e["class"], []).append(e.get("evidence", default_ev))
    for k, r in enumerate(mib.get("classes") or []):
        c = r.get("class") if isinstance(r, dict) else None
        ev = r.get("evidence", mib.get("evidence")) if isinstance(r, dict) else None
        if c in hands and ev != "provisional" and all(x == "provisional" for x in hands[c]):
            raise Refused("%s row %d (class %d): stated as %s, while the model's own class entry that lays the class out is "
                          "provisional — on a model the identity chose the entry is held and the row is not, so the row would "
                          "have no class to be made in and the whole MIB would fail: state the entry under the row's evidence, "
                          "or the row as provisional" % (what, k, c, ev))


def _held_once(what, m, eng, fam):
    """
    fact the family holds (a policy slot it states, its behaviours, its class set, its answers), never also stated by the
    model, carrying the model's own `<take>_src`; a slot or a class set equal to the family's, or every family behaviour,
    taken, never restated. _model_ok's rule; lift()'s output is held to it (by the library's tests)"""
    own = m.get("policy") or {}
    for k in eng.get("takes", []):
        if k not in TAKES:
            raise Refused("%s: engine.takes %r — a model takes %s" % (what, k, " | ".join(TAKES)))
        if taken(fam, k) is None:
            raise Refused("%s: engine.takes %s, which engine %s does not hold" % (what, k, eng.get("family")))
        if (k == "answers" and "unsupported" in m) or (k == "known_classes" and k in m) or (k in dict(SLOTS) and k in own):
            raise Refused("%s: %s is taken from engine %s AND stated by the model (one way)" % (what, k, eng.get("family")))
        if not (isinstance(m.get(k + "_src"), str) and m[k + "_src"].strip()):
            raise Refused("%s: engine.takes %s, and no %s_src says why that fact of engine %s holds for this model" % (
                what, k, k, eng.get("family")))
    takes = eng.get("takes", [])
    fp = fam_policy(fam)
    for s, _ in SLOTS:
        if s in own and s in fp and own[s] == fp[s]:
            raise Refused("%s: policy.%s %s is engine %s's — take %s" % (what, s, own[s], eng.get("family"), s))
    fb, ob = set(fp.get("behaviours") or []), set(own.get("behaviours") or [])
    if "behaviours" in takes and ob & fb:
        raise Refused("%s: takes the behaviours of engine %s and lists %s of them again (one way)" % (
            what, eng.get("family"), ", ".join(sorted(ob & fb))))
    if "behaviours" not in takes and fb and fb <= ob:
        raise Refused("%s: lists every behaviour engine %s holds — take behaviours and state only the model's own" % (
            what, eng.get("family")))
    if "answers" not in takes and "answers" in fam and "unsupported" in m and \
            m["unsupported"] == ANSWERS_AS.get(fam["answers"].get("v")):
        raise Refused("%s: unsupported %r is engine %s's answers — take answers" % (what, m["unsupported"], eng.get("family")))
    if "known_classes" not in takes and "known_classes" in fam and "known_classes" in m:
        kv = m["known_classes"].get("v") if isinstance(m["known_classes"], dict) else m["known_classes"]
        if isinstance(kv, list) and sorted(kv) == sorted(fam["known_classes"].get("v") or []):
            raise Refused("%s: known_classes is engine %s's class set — take known_classes" % (what, eng.get("family")))


def has_rows(mib):
    """
    document (`mib_rows` in the index, mib_rows/<id>.json, template_of's rows, rows_compile): `classes`, `not_created` or
    `not_decoded` as a class list. `configuration`, `builds` and `mib.modes` never make one"""
    return mib_rows().has_rows(mib)


def words_form(mib):
    """
    own, every class open)"""
    return isinstance(mib, dict) and "not_decoded" in mib and not isinstance(mib["not_decoded"], list)


def mib_form(what, m, names=None):
    """
    is known, "src"}` ALONE (the firmware creates its instances in code nobody decoded: the module presents its own, every
    class open), or THE SHAPE mib_rows.check holds — a text alone included: `file` and / or rows, with configuration +
    builds, evidence, values_not_decoded and `modes` (a mode whose MIB the decode did not read) by its rules. names: the model's
    modes (_model_modes; [] = none) — None: their names are not checked. Refused on the first rule broken. -> the section"""
    mib = m.get("mib")
    if not isinstance(mib, dict):
        raise Refused("%s: mib is {\"not_decoded\": what is known of the firmware's instances} or the shape of its instances "
                      "(a text and / or rows: mib_rows.py)" % what)
    if not (isinstance(mib.get("src"), str) and mib["src"].strip()):
        raise Refused("%s: mib names no source (src)" % what)
    if words_form(mib):
        _keys_ok("%s mib" % what, mib, ("not_decoded",))   # (a model that knows nothing states nothing beside it)
        if not (isinstance(mib["not_decoded"], str) and mib["not_decoded"].strip()):
            raise Refused("%s: mib.not_decoded is the words of what is known (a text, not empty)" % what)
        return mib
    mr, mid = mib_rows(), m.get("id") or what
    probs = mr.check({"format": mr.FORMAT, "model": mid, "oem": mid, "image": mid, "mib": mib}, modes=names)
    if probs:
        raise Refused("%s: mib — %s%s" % (what, "; ".join(probs[:4]), " (and %d more)" % (len(probs) - 4) if len(probs) > 4
                                          else ""))
    return mib


def fam_states(fam, k):
    """the family (an engine) states fact kind k"""
    return bool(fam_policy(fam)) if k == "policy" else k in fam


def _leaves_ok(what, eng, fam):
    """
    model also takes (a slot or the behaviours are a part of `policy`, a class set of `known_classes`: TAKE_KIND), with the
    model's own evidence `engine.leaves_src`"""
    lv = eng.get("leaves")
    if lv is None:
        return
    if not isinstance(lv, list) or not lv or any(not isinstance(k, str) for k in lv) or len(set(lv)) != len(lv):
        raise Refused("%s: engine.leaves is a list of fact kinds, each once" % what)
    for k in lv:
        if k not in LEAVES_KINDS:
            raise Refused("%s: engine.leaves %r — a model leaves a fact a family states (%s)" % (what, k, " | ".join(LEAVES_KINDS)))
        if not fam_states(fam, k):
            raise Refused("%s: engine.leaves %s, which engine %s does not state" % (what, k, eng.get("family")))
        both = [t for t in eng.get("takes", []) if TAKE_KIND.get(t) == k]
        if both:
            raise Refused("%s: engine.leaves %s and takes %s of it — a model leaves a fact of its family or takes it, never both"
                          % (what, k, ", ".join(both)))
    if not (isinstance(eng.get("leaves_src"), str) and eng["leaves_src"].strip()):
        raise Refused("%s: engine.leaves, and no engine.leaves_src says why those facts of engine %s do not hold for this model"
                      % (what, eng.get("family")))


def _model_ok(mid, m, engines, pr):
    """one model document's own joins"""
    what = "model %s" % mid
    eng = m.get("engine", {})                   # (none: the family is the serial's maker code's — omcid_profile.h R2)
    if not isinstance(eng, dict) or ("engine" in m and eng.get("family") not in engines):
        raise Refused("%s: engine.family %r is not an engine of engines.json" % (what, (eng or {}).get("family")))
    _keys_ok("%s engine" % what, eng, ("family", "takes", "leaves"))
    fam = engines.get(eng.get("family"), {})
    if "policy" in m:
        policy_ok(what, m["policy"])
    if "unsupported" in m and m["unsupported"] not in VOCAB["unsupported"]:
        raise Refused("%s: unsupported %r is not one of its words (%s)" % (what, m["unsupported"], " | ".join(VOCAB["unsupported"])))
    _held_once(what, m, eng, fam)
    _leaves_ok(what, eng, fam)
    ident = m.get("identity")
    if not isinstance(ident, dict):
        raise Refused("%s: no identity section (the cells, ident_cells.py)" % what)
    for c in ident_cells.CORE:
        if c not in ident:
            raise Refused("%s: no cell %s (%s) — state it: a value, per unit, or not known" % (
                what, c, ident_cells.COORDS[c][2]))
    try:
        ident_cells.compile_cells({k: v for k, v in ident.items() if not is_text(k)}, what)
    except ident_cells.Bad as e:
        raise Refused(str(e))
    sp = m.get("service_point")
    if not isinstance(sp, dict) or ("class" in sp) == ("not_known" in sp):
        raise Refused("%s: service_point is {\"class\": 11 | 329} or {\"not_known\": what would settle it}" % what)
    _keys_ok("%s service_point" % what, sp, ("class", "not_known"))
    if "class" in sp and sp["class"] not in UNI_OF_CLASS:
        raise Refused("%s: service_point.class is 11 (the PPTP Ethernet UNI) or 329 (the VEIP)" % what)
    names = _model_modes(mid, m, pr)
    pm = ((m.get("identity") or {}).get("256.4") or {}).get("modes")
    if isinstance(pm, dict) and set(pm) - set(names or ()):
        raise Refused("%s: identity 256.4 modes names %s — not a mode of the model (%s)" % (
            what, ", ".join(sorted(set(pm) - set(names or ()))), ", ".join(names or ()) or "none"))
    mib = mib_form(what, m, names)   # (the shape, mib.modes over the model's modes included: mib_rows.check)
    shape_opts_ok(what, m)
    if "file" in mib:
        path = os.path.join(pr, "persona", str(mib.get("file")))
        try:
            text = open(path, encoding="utf-8").read()
        except OSError:
            raise Refused("%s: persona/%s is not a file" % (what, mib.get("file")))
        bad = _sections_bad(text, names, mib.get("modes"))
        if bad:
            raise Refused("%s: persona/%s: %s" % (what, mib.get("file"), bad))
        bad = ident_cells.check_filler(text, what)
        if bad:
            raise Refused("; ".join(bad))
        text_plugin_ok("%s: persona/%s" % (what, mib.get("file")), text, m)
        if "class" not in sp:
            raise Refused("%s: a model with its own MIB text states its service point's class" % what)
        if not any(ln.split()[:1] == [str(sp["class"])] for ln in text.splitlines()):
            raise Refused("%s: its MIB text has no line of its service point's class %d" % (what, sp["class"]))
        for k in ("module_mib", "veip_layout", "pon_slot", "ip_hosts"):
            if k in m:
                raise Refused("%s: %s beside its own MIB text (the module template's options)" % (what, k))
    else:
        for e in m.get("classes") or []:
            if isinstance(e, dict) and isinstance(e.get("attrs"), list) and mib_rows().keeps(e.get("class")):
                raise Refused("%s: its own class entry of class %d states attributes, and the module keeps that class (its own "
                              "code makes or drives it): the module's layout stands and what it shows the OLT is the class "
                              "tables' — take the attributes out of the entry" % (what, e["class"]))
    if "pon_slot" in m and "class" in sp and any(r.get("class") == sp["class"] for r in mib.get("classes") or []):
        raise Refused("%s: pon_slot beside a row of its service point's class %d — the row gives the slot (the slot of its id "
                      "whose port is 01): state no pon_slot" % (what, sp["class"]))
    tab = m.get("tables")
    if tab is not None:
        _keys_ok("%s tables" % what, tab, ("document",))
        id_ok("%s tables" % what, "the table document's id", tab.get("document"))
        if "known_classes" in m or "known_classes" in eng.get("takes", []):
            raise Refused("%s: known_classes beside tables (the tables give the class set)" % what)
        _layout_carrier_ok(what, m, eng, fam, tab, pr)
    if has_rows(mib):
        rows_compile(mid, m, names, pr)


LAYOUT_BEHAVIOURS = {"dyn_pwr_later": 336}


def _layout_carrier_ok(what, m, eng, fam, tab, pr):
    """a model whose table document states a class (any record of it) does not also list — or take from its family — the
    behaviour that states that class's layout (LAYOUT_BEHAVIOURS): the table's entry is the one carrier. Refused otherwise"""
    import gen_oem_classes
    beh = set((m.get("policy") or {}).get("behaviours") or [])
    if "behaviours" in eng.get("takes", []):
        beh |= set(fam_policy(fam).get("behaviours") or [])
    want = {b: c for b, c in LAYOUT_BEHAVIOURS.items() if b in beh}
    if not want:
        return
    try:
        stated = {t.get("class") for t in gen_oem_classes.load_tables(tab.get("document"), pr)["tables"]}
    except gen_oem_classes.Bad as e:
        raise Refused("%s: %s" % (what, e))
    for b, c in sorted(want.items()):
        if c in stated:
            raise Refused("%s: lists the behaviour %s, and its table document %s states ME %d — the table's entry names that "
                          "class's layout (one carrier): leave the behaviour out" % (what, b, tab.get("document"), c))


def _model_modes(mid, m, pr):
    """the names of a model's modes — its own `modes`, or its table document's (two or more); never both (one carrier)"""
    import gen_oem_classes
    tab = None
    if "tables" in m:
        try:
            tab = gen_oem_classes.compiled_modes(m["tables"].get("document"), pr)
        except gen_oem_classes.Bad as e:
            raise Refused("model %s: %s" % (mid, e))
    if "modes" in m:
        if tab:
            raise Refused("model %s: modes beside its table document's (%s): one carrier — the OEM's own rule is the table "
                          "document's" % (mid, ", ".join(x["name"] for x in tab)))
        try:
            gen_oem_classes.check_modes(m["modes"], "model %s" % mid, std=False, least=2)
        except gen_oem_classes.Bad as e:
            raise Refused(str(e))
        names = [x["name"] for x in m["modes"]]
    else:
        names = [x["name"] for x in tab] if tab else []
    if "identify" in m:
        identify_ok("model %s" % mid, m["identify"], "modes" in m)
    return names


IDENT_MAX = 8   # the loader's OMCID_IDENT_MAX (omcid_persona.h)


def identify_ok(what, rules, has_modes):
    """
    "unidentified" (optional), as: {vendor: 4 characters | "" (an OLT that names none)}, src}, BESIDE the document's own modes,
    each request once (a second rule on it would never fire); OLT-G's Set is {on: {set: 131}, while: "unidentified"} with no `as`
    (the Set names the vendor; a list without it reads OLT-G at any time) — the loader's rule
    (omcid_library.c identify_of). Refused otherwise"""
    if not has_modes:
        raise Refused("%s: identify beside no modes of its own (the document that states the modes states its rules)" % what)
    if not isinstance(rules, list) or not 1 <= len(rules) <= IDENT_MAX:
        raise Refused("%s: identify is a list of 1-%d rules" % (what, IDENT_MAX))
    seen = set()
    for r in rules:
        on, as_ = (r.get("on"), r.get("as")) if isinstance(r, dict) else (None, None)
        if on == {"set": 131}:
            if {k for k in r if not is_text(k)} != {"on", "while"} or r["while"] != "unidentified":
                raise Refused("%s: identify: a Set of OLT-G is {on: {set: 131}, while: \"unidentified\"}, no as (the Set names "
                              "the vendor)" % what)
            as_ = {"vendor": ""}
        if not isinstance(r, dict) or {k for k in r if not is_text(k)} - {"on", "while", "as"} or \
                not isinstance(on, dict) or len(on) != 1 or set(on) - {"set", "create"} or \
                not isinstance(as_, dict) or set(as_) != {"vendor"} or not isinstance(as_["vendor"], str) or \
                len(as_["vendor"]) not in (0, 4) or r.get("while", "unidentified") != "unidentified":
            raise Refused("%s: identify: each rule {on: {set: CLASS} | {create: CLASS}, while: \"unidentified\", as: {vendor: "
                          "4 characters or \"\"}}" % what)
        (act, cls), = on.items()
        if not isinstance(cls, int) or isinstance(cls, bool) or not 1 <= cls <= 65535:
            raise Refused("%s: identify: on's class is 1-65535" % what)
        if (act, cls) in seen:
            raise Refused("%s: identify: two rules on %s %d (the second never fires)" % (what, act, cls))
        seen.add((act, cls))
    return rules


def maker_codes_ok(devs, models, engines):
    """
    maker code only while every ONT of that maker a line can present — a device entry whose `match` names that vendor id — is a
    model of THAT family: on the unit a model naming none takes the family of the serial's code (omcid_profile.h R2), so a device
    of another stack, or of none, under a listed code would run on a family that is not its own. Refused otherwise, the family,
    the code, the device and its model's family named: the day a second stack is decoded under a code, the code leaves every
    family in the commit that lands the device. A device only a name chooses (no `match`: ma5671a_own, the label devices) is no
    such device. engines: the engines.json list"""
    for e in engines:
        codes = e.get("maker_codes")
        for code in codes if isinstance(codes, list) else []:
            for d in devs:
                if not any(isinstance(m, dict) and m.get("vendor_id") == code for m in d.get("match") or []):
                    continue
                fam = ((models.get(d.get("model")) or {}).get("engine") or {}).get("family")
                if fam != e["name"]:
                    raise Refused("engine %s lists the maker code %s, and device %s (its match names that vendor id) is a "
                                  "model of %s: a maker code names a family only where every device under it is of that "
                                  "family — take the code out of the family's maker_codes" % (
                                      e["name"], code, d["name"], "the family %s" % fam if fam else "no family"))


def _sections_bad(text, names, unknown=None):
    """
    loader's rule, omcid_mibfile.c omcid_mibfile_section), and none naming a mode stated not known (`unknown`: the
    model's mib.modes — a statement cannot hold in a mode the model does not know) — the first that is not one, else None"""
    for ln in text.splitlines():
        if not ln.startswith("["):
            continue
        body = ln.rstrip()
        w = body[1:-1].split() if body.endswith("]") else None
        if not w or not (w == ["common"] or (w[0] == "mode" and 2 <= len(w) <= 9 and all(x in names for x in w[1:]))):
            return "the section %r is not [common] or [mode <its modes>] (modes: %s)" % (ln[:40], ", ".join(names) or "none")
        nk = sorted(set(w[1:]) & set(unknown or ())) if w[0] == "mode" else []
        if nk:
            return ("the section %r names %s, stated not known (mib.modes) — no statement names a mode the model does not "
                    "know: the lines outside a section load there" % (ln[:40], ", ".join(nk)))
    return None


_MR = []
_OMCID = {}
_OMCID_NAMES = {}


def mib_rows():
    """mib_rows.py — THE one checker of the row shape, imported plainly from this directory"""
    if not _MR:
        import mib_rows as mod  # noqa: E402 — HERE is on sys.path (the module's head)
        _MR.append(mod)
    return _MR[0]


def same_build(a, b):
    """two model documents of ONE build: their mib.builds — wherever stated, on a text as on rows — share a build"""
    def builds(x):
        mib = x.get("mib")
        bl = mib.get("builds") if isinstance(mib, dict) else None
        return {s for s in bl if isinstance(s, str)} if isinstance(bl, list) else set()
    return bool(builds(a) & builds(b))


def template_of(m, pr):
    """
    model document — what gen_oem_classes.expand() takes. template: the classes whose instances the model GIVES — True for a
    model with a MIB text (a text gives every class of its MIB: a template device, as built), a row model's rows' and
    not_created classes, none for any other model: such a class's OEM record of another layout replaces omcid's class — never a
    handler group's —: it stays the module's whatever a row says, its entry the restatement). alone: the classes its ROWS give
    instances of — each carried where no table of a mode holds it: for the MIB alone (its record's layout), or, a class the
    module keeps, as the restatement of the module's class (gen_oem_classes.restated: the table's defaults for the row's
    values_left — read on the model's own class tables (pr: the source tree, REQUIRED — a default would read another tree's
    tables for a planted copy): the model gives its ids, the module its bytes, so
    no `replaces` and no MIB-alone entry is compiled for it and the compiled table says what the unit does; a model with a text
    beside such a class is refused at the compile, rows_compile)"""
    mib = m.get("mib") or {}
    if not has_rows(mib):
        return (True if isinstance(mib, dict) and "file" in mib else set()), set()
    mr = mib_rows()
    rows = {r.get("class") for r in mib.get("classes") or [] if isinstance(r, dict)}
    rows = {c for c in rows if isinstance(c, int)}
    got = rows | {x.get("class") for x in mib.get("not_created") or [] if isinstance(x, dict) and isinstance(x.get("class"), int)}
    got = {c for c in got if not mr.keeps(c)}
    rows -= set(mr.ENGINE_OWNED)
    if "file" in mib:
        return True, rows
    # (the predicate reads what the class tables UPLOAD and DEFAULT — their records, never the entries this template chooses: so
    # the context it is read on may be built from the template before the subtraction)
    alone = ids_alone(mib, _rows_ctx(m, pr, (got, rows)), "model %s" % m.get("id"))
    return got - (alone & module_template_classes()), rows - alone


_MT_CLASSES = []


def module_template_classes():
    """the classes a line of either module template (MODULE_TEMPLATES, the files the daemon's Phase 1 loads) gives an instance of"""
    if not _MT_CLASSES:
        out = set()
        for name in sorted(set(MODULE_TEMPLATES.values())):
            with open(vendor_mibs.template(name), encoding="utf-8") as f:
                for ln in f:
                    t = ln.split("#", 1)[0].split()
                    if not t or t[0].startswith("["):
                        continue
                    if t[0] in ("?", "*"):
                        t = t[1:]
                    elif t[0][:1] in ("?", "*"):
                        t = [t[0][1:]] + t[1:]
                    try:
                        out.add(int(t[0], 0))
                    except (ValueError, IndexError):
                        continue
        _MT_CLASSES.append(frozenset(out))
    return _MT_CLASSES[0]


def table_templates(models, pr):
    """{table document: template} — what the models naming one table document give, TOGETHER (True when one has a text, else the
    union of their sets): a table document is one per build (same_build), so its entries are the same whoever names it, and a
    class entry one model gives and another does not is registered only where THAT model's statement of the class is in force
    (on the unit: omcid_persona.c omcid_persona_class)"""
    out = {}
    for m in models:
        name = (m.get("tables") or {}).get("document")
        if not isinstance(name, str):
            continue
        (t, a), (ht, ha) = template_of(m, pr), out.get(name, (set(), set()))
        out[name] = (True if t is True or ht is True else ht | t, ha | a)
    return out


def stated_omcc(m):
    """
    ({"v": N}), else None (not known, per unit, or not stated: a family's version is not the model's statement). The one reader
    of the version a table document's OMCC masks are evaluated at (gen_oem_classes.version_at)"""
    c = (m.get("identity") or {}).get("257.2")
    v = c.get("v") if isinstance(c, dict) else None
    return v if isinstance(v, int) and not isinstance(v, bool) else None


def table_versions_ok(models, pr):
    """
    the models naming one such document at two versions are refused, naming them (its entries are one block on the unit)"""
    import gen_oem_classes
    by = {}
    for m in models:
        name = (m.get("tables") or {}).get("document")
        if isinstance(name, str):
            by.setdefault(name, {}).setdefault(stated_omcc(m), []).append(m.get("id"))
    for name in sorted(by):
        if len(by[name]) < 2:
            continue
        try:
            if not gen_oem_classes.masked(gen_oem_classes.load_tables(name, pr)):
                continue
        except gen_oem_classes.Bad as e:
            raise Refused(str(e))
        raise Refused("oem table %s states its attributes by OMCC version, and its models state different versions (%s): one "
                      "table document compiles at one version — the models of one build present one" % (name, "; ".join(
                          "%s: %s" % (", ".join(sorted(ids)), "none" if v is None else v)
                          for v, ids in sorted(by[name].items(), key=lambda x: (x[0] is None, x[0] or 0)))))


def _kind(fmt, size):
    """how the template loader stores an attribute: num (big-endian, sizes 1 / 2 / 4 / 8), str (the bytes, zero-filled), tbl
    (no line can hold it: the load fails), bad (a number of another size: the load fails) — omcid_mibfile.c line_image"""
    if fmt == "TBL":
        return "tbl"
    if fmt == "STR":
        return "str"
    if fmt is None:
        return "num" if size in NUM_SIZES else "str"   # (no format of omcid's: the loader decides by the size)
    return "num" if size in NUM_SIZES else "bad"


def omcid_model():
    """THE ONE READER of the module's own classes: {class: [layout, …]}, layout {n: (size, format, (read, write,
    attributes omcid819_later.json `append`s; ME 336's OMCC 0xA4 / 0xB4 layout, its `a4`, a second one): the source the daemon's
    classes are generated from (omcid_model.c, every handler group's class), never a table of this module's. The FIRST layout is
    the one the MIB registers at the module's default OMCC version (omcid_class_resolve's class); a second is a variant by OMCC
    version. Every question "what does the module's class look like" reads it here — the generator's restatement rules and
    defaults (gen_oem_classes.load_model), the template lines and the rows' joins (omcid_layouts)"""
    if not _OMCID:
        md = os.path.join(HERE, "..", "omcid", "me_desc")
        with open(os.path.join(md, "omcid751_me.json"), encoding="utf-8") as f:
            base = json.load(f)["classes"]
        with open(os.path.join(md, "omcid819_later.json"), encoding="utf-8") as f:
            later = json.load(f)

        def lay(rows):   # (the model's `prop` holds R / W / S at its first three characters)
            return {a["n"]: (a["size"], a["fmt"], (a["prop"][0] == "R", a["prop"][1] == "W", a["prop"][2] == "S")) for a in rows}
        for k, v in base.items():
            rows = list(v["attrs"]) + list(later.get("append", {}).get(k, []))
            _OMCID[int(k)] = [lay(rows)]
            _OMCID_NAMES[(int(k), 1)] = {a["n"]: a.get("name") or "" for a in rows}
        for k, v in later.get("a4", {}).items():
            _OMCID.setdefault(int(k), []).append(lay(v["attrs"]))
            _OMCID_NAMES[(int(k), len(_OMCID[int(k)]))] = {a["n"]: a.get("name") or "" for a in v["attrs"]}
    return _OMCID


def omcid_layouts(c):
    """omcid's own layouts of class c — [{n: (size, format)}]: omcid_model()'s (the one reader); [] = omcid does not model c"""
    return [{n: (s, f) for n, (s, f, _) in lay.items()} for lay in omcid_model().get(c, [])]


def _entry_layouts(e, c):
    """the layouts [{n: (size, kind)}] the loader gives class c under a class entry e of the model's tables (gen_oem_classes'
    output): omcid's class — the layout the entry NAMES (`layout`, absent = the first; the loader lays it there and the
    module registers it while the entry is in force) — with the OEM's attributes it lacks appended (a derived class) — or,
    `replaces` / a class omcid lacks, the entry's own attributes; an attribute number omcid's class has keeps omcid's format
    (omcid_model_attr), any other is stored by its size"""
    om = omcid_layouts(c)
    attrs = e.get("attrs") or []
    if om and not e.get("replaces"):
        out = []
        for lay in om[e.get("layout", 1) - 1:e.get("layout", 1)]:
            got = {n: (s, _kind(f, s)) for n, (s, f) in lay.items()}
            for a in attrs:
                if a["n"] not in got:
                    got[a["n"]] = (a["size"], "tbl" if a.get("table") else _kind(None, a["size"]))
            out.append(got)
        return out
    return [_own_layout(attrs)]


def _own_layout(attrs):
    """a class of its own's layout {n: (size, kind)} — the loader's: a table attribute, else stored by its size"""
    return {a["n"]: (a["size"], "tbl" if a.get("table") else _kind(None, a["size"])) for a in attrs}


def _uploads(lay):
    """the attributes a layout {n: (size, kind)} uploads, as the compile reads the module's upload rule: no table, 1-16"""
    return {n for n, (_, k) in lay.items() if k != "tbl" and n <= 16}


def _rows_ctx(m, pr, tpl=None):
    """what the joins read of a model's class tables: its table document's generated entries and raw tables per class, its
    modes and defined options (none: omcid's own classes alone). tpl: the table document's template (table_templates: what
    every model naming it gives) — None: this model's own (template_of)"""
    import gen_oem_classes
    tpl = template_of(m, pr) if tpl is None else tpl
    ctx = {"entries": {}, "raw": {}, "modes": [], "defined": set(), "template": tpl[0], "alone": tpl[1],
           "model": gen_oem_classes.load_model(), "info": {}, "own": {}}
    omcc = stated_omcc(m)
    for e in m.get("classes") or []:
        if isinstance(e, dict) and isinstance(e.get("class"), int) and isinstance(e.get("attrs"), list):
            ctx["own"].setdefault(e["class"], []).append(e)
    tab = m.get("tables")
    if tab:
        name = tab.get("document")
        try:
            doc = gen_oem_classes.load_tables(name, pr)
            _, gen, _ = gen_oem_classes.expand({"file": name}, pr, template=ctx["template"], alone=ctx["alone"], omcc=omcc)
            ctx["modes"] = gen_oem_classes.modes_of(doc, name)
            at = gen_oem_classes.version_at(doc, name, omcc)
        except gen_oem_classes.Bad as e:
            raise Refused("model %s: %s" % (m.get("id"), e))
        for e in gen:
            ctx["entries"].setdefault(e["class"], []).append(e)
        for t in sorted(doc["tables"], key=lambda t: (t["index"], t["class"])):
            ctx["raw"].setdefault(t["class"], []).append(gen_oem_classes.at_version(t, at)[0])
        ctx["defined"] = set(doc["defined_options"])
    return ctx


def _class_info(c, ctx, where):
    """{layouts, uploaded, defaulted, not_read_by} of class c under the model — Refused when the class has no layout (omcid does not model
    it, the model's class tables hold no record of it and the model states no class entry of it with attributes). layouts:
    every layout the class may take under the model (each entry of its tables — per mode / release —, the class's record where
    a mode does not know it, else omcid's own); uploaded: the attributes the class's tables in force in some mode (else every
    the layout the entry fits: what the class IN FORCE uploads; defaulted: the attributes one of those tables states a default
    of; not_read_by: per compiled entry (its mode, every attribute its `not_read` names — tables included —, of them the ones
    omcid's class uploads): its table document's lists are not whole, the COMPILED entry's fact (gen_oem_classes.entry), never the
    raw list and the document's word read a second time; a row reads it for its modes (not_read_in).
    where the table document holds NO RECORD of the class (no entry, no table), the model's
    OWN class entries with `attrs` (_rows_ctx, ctx["own"]) are its layout — each as the loader lays an entry (_entry_layouts: a
    restatement on omcid's class, a class of its own or `replaces` by its attributes; a `known` false one its record's) —, its
    uploaded), its defaulted set their `defaults` and
    `zero_defaults`: one layout source for a line of the class, whoever wrote the line. Where both state the class the model's
    entry is refused at the compile (oem_expand: a hand entry beside its OEM's tables carries only the overlay keys)"""
    if c in ctx["info"]:
        return ctx["info"][c]
    hand = [] if ctx["entries"].get(c) or ctx["raw"].get(c) else ctx["own"].get(c, [])
    if hand:
        lays, uploaded, defaulted = [], set(), set()
        for e in hand:
            for lay in ([_own_layout(e["attrs"])] if e.get("known") is False else _entry_layouts(e, c)):
                if lay not in lays:
                    lays.append(lay)
            nu = set(e.get("not_uploaded") or []) | set(e.get("unsupported") or [])   # (held, never uploaded)
            uploaded |= {a["n"] for a in e["attrs"] if not a.get("table") and a["n"] <= 16 and a["n"] not in nu}
            defaulted |= {d["n"] for d in e.get("defaults") or []}
            defaulted |= {n for n in range(1, 17) if (e.get("zero_defaults") or 0) & (0x8000 >> (n - 1))}
        ctx["info"][c] = info = {"layouts": lays, "uploaded": uploaded, "defaulted": defaulted, "not_read_by": []}
        return info
    import gen_oem_classes
    ents = ctx["entries"].get(c, [])
    kept = mib_rows().keeps(c)
    known = [e for e in ents if e.get("known") is not False or (kept and "attrs" in e)]
    alone = [e for e in ents if e.get("known") is False and "attrs" in e and not kept]
    raw = ctx["raw"].get(c, [])
    lays = []
    for e in known:
        lays += _entry_layouts(e, c)
    for e in alone:
        lays.append(_own_layout(e["attrs"]))
    if raw:
        try:
            vs = gen_oem_classes.variants(raw, ctx["modes"])
        except gen_oem_classes.Bad as e:
            raise Refused("%s: %s" % (where, e))
        cand = [t for t, _, _ in vs if t is not None]
        if not cand or any(t is None for t, _, _ in vs):
            cand = raw                       # (a mode the class tables do not know the class in: its record)
    else:
        cand = []
    if (not known and not alone) or any(e.get("known") is False and "attrs" not in e for e in ents):
        tpl = ctx["template"] is True or c in ctx["template"]
        rec = [gen_oem_classes.entry(t, None, None, ctx["model"], tpl, [], ctx["defined"]) for t in raw]
        rec = [r for r in rec if r]
        for r in rec:
            lays += _entry_layouts(r, c)
        if not rec:
            lays += [{n: (s, _kind(f, s)) for n, (s, f) in lay.items()} for lay in omcid_layouts(c)]
    uniq = []
    for lay in lays:
        if lay not in uniq:
            uniq.append(lay)
    if not uniq:
        raise Refused("%s: class %d has no layout — omcid does not model it and the model's class tables hold no record of "
                      "it" % (where, c))
    uploaded, defaulted = set(), set()
    cand = [t for t in cand if t["attrs"] is not None]
    for t in cand:
        defaulted |= {int(k) for k in (t.get("defaults") or {})}
        uploaded |= {a["n"] for a in t["attrs"] if a["option"] in ctx["defined"] and a["n"] <= 16 and a["type"] != "table"
                     and a.get("upload") is not False}
    if not cand:
        uploaded = _uploads(uniq[0])
    by = []
    for e in ents:
        nr, up = set(), set()
        if any(e is k for k in known):
            nr = set(e.get("not_read") or [])
            for lay in _entry_layouts(e, c):
                up |= nr & _uploads(lay)
        by.append((e.get("mode"), bool(e.get("when")), nr, up))
        uploaded |= up
    ctx["info"][c] = info = {"layouts": uniq, "uploaded": uploaded, "defaulted": defaulted, "not_read_by": by}
    return info


def not_read_in(info, modes):
    """
    row's modes; None: a model with no modes) -> [(not_read, of them the uploaded), …] one per entry in force. In force in mode m,
    as the loader takes it (registered_layout, lm_layout): the FIRST entry in the document's order whose mode is absent or m — and,
    before it, every release variant (`when`) of m, any of which a session's OLT may pick. ONE reading for the row's two refusals:
    presented (a row names n: refused as not read only where NO entry it is in force under read n) and the whole-object claim (a
    row leaves n: refused where SOME entry it is in force under did not read n and the class uploads it there)"""
    out = []
    for m in modes or [None]:
        for em, when, nr, up in info["not_read_by"]:
            if em is not None and em != m:
                continue
            out.append((nr, up))
            if not when:
                break
    return out


def plugin_type_ok(where, c, ids, common, byid, ctx, m):
    """
    1) whose plug-in unit type is outside the module's list (mib_rows.PLUGIN_TYPES; a cardholder's 0 too) — the row's value
    (values_by_id, else values), else, at an attribute the row states no value at (one it does not name, or a per-unit one:
    image the loader lays, omcid_persona.c omcid_persona_row_image) — is REFUSED
    unless the model's policy states cp_type_any: the module's class refuses that type at the build (omcid_me_equip.c, the
    validator's enumeration; omcid_validate.c lifts it under the word), and a model is never half built. A zero no statement
    ALONE (ids_alone) is not checked at all: no line and no image of it is laid — the module's own instance gives the
    bytes, its type the module's (the caller skips it)"""
    mr = mib_rows()
    if "cp_type_any" in ((m.get("policy") or {}).get("behaviours") or []):
        return
    for (pc, a), empty in sorted(mr.PLUGIN_ATTRS.items()):
        if pc != c:
            continue
        ok = set(mr.PLUGIN_TYPES) | ({0} if empty else set())
        defaults = sorted({bytes.fromhex(t["defaults"][str(a)]) for t in ctx["raw"].get(c, [])
                           if str(a) in (t.get("defaults") or {})})
        for i in (ids if isinstance(ids, list) else [None]):
            v = (byid.get(i) or {}).get(a, common.get(a))
            said = [("its value", v)] if v is not None else [("its class's default", d) for d in defaults]
            for how, b in said:
                t = int.from_bytes(b, "big")
                if t not in ok:
                    raise Refused("%s%s: attribute %d — %s — is the plug-in unit type %d, outside the module's list (%s): the "
                                  "module's class refuses it at the build; where the OEM's own instances hold that type the "
                                  "model's policy states cp_type_any" % (
                                      where, "" if i is None else " instance %d" % i, a, how, t,
                                      ", ".join(map(str, sorted(ok)))))


def text_plugin_ok(where, text, m):
    """
    (5: attributes 1, 2) or a circuit pack (6: attribute 1), in any section, whose plug-in unit type (the line's value token in
    the template loader's order: the third, the fourth) is outside the module's list (mib_rows.PLUGIN_TYPES; a cardholder's 0
    too) is REFUSED unless the model's policy states cp_type_any: the module's class refuses that type at the build"""
    mr = mib_rows()
    if "cp_type_any" in ((m.get("policy") or {}).get("behaviours") or []):
        return
    for no, ln in enumerate(text.splitlines(), 1):
        ln = ln.split("#", 1)[0].strip()
        if not ln or ln.startswith("["):
            continue
        t = ln.split()
        if t[0][:1] in ("?", "*"):
            t = t[1:] if t[0] in ("?", "*") else [t[0][1:]] + t[1:]
        try:
            c, i = int(t[0], 0), int(t[1], 0)
        except (ValueError, IndexError):
            continue
        for (pc, a), empty in sorted(mr.PLUGIN_ATTRS.items()):
            if pc != c or len(t) <= 1 + a:
                continue
            try:
                v = int(t[1 + a], 0)
            except ValueError:
                continue
            ok = set(mr.PLUGIN_TYPES) | ({0} if empty else set())
            if v not in ok:
                raise Refused("%s line %d (class %d instance 0x%04x): attribute %d is the plug-in unit type %d, outside the "
                              "module's list (%s): the module's class refuses it at the build; where the OEM's own instances "
                              "hold that type the model's policy states cp_type_any" % (
                                  where, no, c, i, a, v, ", ".join(map(str, sorted(ok)))))


def _attr_of(info, n, where):
    """(size, kind) of attribute n — the same in every layout the class may take, else Refused (a generated line holds ONE
    image)"""
    got = {lay.get(n) for lay in info["layouts"]}
    if None in got:
        raise Refused("%s: the class has no attribute %d%s" % (where, n, "" if got == {None} else " in every layout it takes"))
    if len(got) != 1:
        raise Refused("%s: attribute %d differs by mode or release (%s) — a generated line holds one image" % (
            where, n, ", ".join("%d bytes %s" % x for x in sorted(got))))
    return got.pop()


def olt_writes(c, n, ctx):
    """
    "" when it cannot. The model's class record(s) in its table document (any record defining n: `write`), else omcid's own class
    (omcid_model(), THE ONE READER of the module's classes the generator reads too: its access word's W)"""
    recs = [a for t in ctx["raw"].get(c, []) for a in t["attrs"] or [] if a["n"] == n]   # (null: not read)
    if recs:
        return "the class's record in its table document says write" if any(a.get("write") for a in recs) else ""
    lays = omcid_model().get(c) or []
    return "omcid's class has it writable" if lays and n in lays[0] and lays[0][n][2][1] else ""


def _str_token(b):
    """a text attribute's bytes as ONE token of the template loader (its trailing zeros dropped: the loader zero-fills; \\0 a
    NUL, \\s a blank, \\xHH any byte that is not a plain printable — never a quote, a backslash or a '#')"""
    b = b.rstrip(b"\0") or b"\0"
    out = []
    for x in b:
        if x == 0:
            out.append("\\0")
        elif x == 0x20:
            out.append("\\s")
        elif 0x21 <= x <= 0x7e and chr(x) not in "#\\\"'":
            out.append(chr(x))
        else:
            out.append("\\x%02x" % x)
    return "".join(out), len(b)


def image(c, i, info, vals):
    """(the image {n: bytes}, its last attribute that is not zero) of instance i of class c: the row's values, and at every cell
    coordinate the FILLER (ident_cells.cell_field: TM_RUN in ONU-G's 4th field). The class's DEFAULTS are not in it: they are
    the class's initial image, laid on the unit by that one mechanism at the attributes a row does not name (THE
    BINDING) — never compiled into a line"""
    img = dict(vals)
    for n in sorted({k for lay in info["layouts"] for k in lay}):
        size = info["layouts"][0].get(n, (None,))[0]
        cf = ident_cells.cell_field(c, i, n, size) if size else None
        if cf is not None:
            img[n] = cf
    return img, max([n for n, b in img.items() if any(b)] or [0])


def _line(c, i, info, vals, hidden, where):
    """ONE generated line of instance i of class c — its image (image()) written up to its last attribute that is not zero, in
    the template loader's own form. Refused where the loader's grammar cannot hold it (a table attribute or a number of another
    size at or before the last, an attribute the class lacks, the class's layout differing by mode or release there, a token or
    a line longer than the loader reads)"""
    img, last = image(c, i, info, vals)
    toks = []
    for n in range(1, last + 1):
        size, kind = _attr_of(info, n, "%s instance %d" % (where, i))
        b = img.get(n, b"\0" * size)
        if kind in ("tbl", "bad"):
            raise Refused("%s instance %d: attribute %d is %s — a template line cannot hold it, nor any attribute after it (a "
                          "value or default at %d)" % (where, i, n, "a table attribute" if kind == "tbl" else
                                                       "a number of %d bytes" % size, last))
        if kind == "num":
            toks.append("0x" + b.hex())
        else:
            t, dl = _str_token(b)
            if dl > TOKEN_MAX:
                raise Refused("%s instance %d: attribute %d holds %d bytes — the template loader's token holds %d" % (
                    where, i, n, dl, TOKEN_MAX))
            toks.append(t)
    line = " ".join((["?"] if hidden else []) + [str(c), str(i)] + toks)
    if len(line) > LINE_MAX:
        raise Refused("%s instance %d: the line is %d bytes — the template loader reads %d" % (where, i, len(line), LINE_MAX))
    return line


def _text_classes(text):
    """the classes a MIB text's lines create (the template loader's first token; '?' / '*' its own token)"""
    out = set()
    for ln in text.splitlines():
        ln = ln.split("#", 1)[0].strip()
        if not ln or ln.startswith("["):
            continue
        t = ln.split()
        if t[0][:1] in ("?", "*"):
            t = t[1:] if t[0] in ("?", "*") else [t[0][1:]] + t[1:]
        try:
            out.add(int(t[0], 0))
        except (ValueError, IndexError):
            pass
    return out


def _text_insts(text):
    """the (class, instance) pairs a MIB text's lines create, in any section (the template loader's first two tokens)"""
    out = set()
    for ln in text.splitlines():
        ln = ln.split("#", 1)[0].strip()
        if not ln or ln.startswith("["):
            continue
        t = ln.split()
        if t[0][:1] in ("?", "*"):
            t = t[1:] if t[0] in ("?", "*") else [t[0][1:]] + t[1:]
        try:
            out.add((int(t[0], 0), int(t[1], 0)))
        except (ValueError, IndexError):
            pass
    return out


def mandatory_missing(mib, names, text_insts=None):
    """the instances of mib_rows.mandatory() — the engine's (MANDATORY) and the cells' (computed from ident_cells.CORE) — that the
    MIB built from a model with rows would lack, every row in force -> [(class, instance, what, why, [mode…] or None = every mode)]. One is GIVEN by a
    line of the model's own text (text_insts: the text is the shape — no module template beside it, any section), by list rows of
    the class naming the id in every mode of `names`, or — a model with no text — by the module's template where the model leaves
    the class open (no row or not_created of it, and the class not_decoded or some class not_decoded beside it: omcid_persona.c
    inst_decodes). A class DECODED IN ITS IDS ALONE (ids_alone) is read as given like any other: its list rows name
    the id, and the module's template of the shape gives that instance with its bytes (every shipped module template the
    configuration chooses holds the five)."""
    mr = mib_rows()
    rows = mib.get("classes", [])
    nd = mib.get("not_decoded") or []
    stated = {r["class"] for r in rows} | {e["class"] for e in mib.get("not_created", [])}
    out = []
    for c, i, what, why in mr.mandatory():
        if text_insts is not None:
            if (c, i) in text_insts:
                continue
            if any(r["class"] == c and (r.get("ids") == "parent" or i in (r.get("ids") or [])) for r in rows):
                out.append((c, i, what, "a row of the model gives it beside its MIB text — the instances the module's own "
                            "code needs are the text's, since rows can be set aside or held and a text cannot (%s)" % why, None))
            else:
                out.append((c, i, what, why, None))
            continue
        if c not in stated and nd:
            continue
        every, modes = False, set()
        for r in rows:
            if r["class"] == c and isinstance(r.get("ids"), list) and i in r["ids"]:
                if r.get("modes"):
                    modes |= set(r["modes"])
                else:
                    every = True
        if every or (modes and set(names) <= modes):
            continue
        out.append((c, i, what, why, sorted(set(names) - modes) if modes else None))
    return out


def values_left(c, i, r, info):
    """
    what the class IN FORCE uploads: under a document whose lists are not whole, a not-read attribute omcid's class uploads too,
    per unit; a cell coordinate out (the cell is the one carrier). Under values_not_decoded a `model` row with one is refused (a
    confirmed row is confirmed in its bytes) and a class with one is DECODED IN ITS IDS ALONE (ids_alone)"""
    said = ({int(a) for a in r.get("values") or {}} | {int(a) for a in ((r.get("values_by_id") or {}).get(str(i)) or {})} |
            {int(a) for a in r.get("per_unit") or {}} | info["defaulted"])
    return sorted(n for n in info["uploaded"] - said if not ident_cells.coord_of(c, -1 if i is None else i, n))


def ids_alone(mib, ctx, what):
    """
    IDS ALONE — an engine-owned class never (it is the engine's already) —: one of whose rows leaves, for one of its ids, an
    attribute values_left() names. The word is the SET's, as `evidence` is: one such id puts the class to the module. Such a
    AN INSTANCE AT EVERY STATED ID — at an id the module does NOT hold the instance is SHOWN-ONLY (omcid_present.c: never an engine
    MIB instance, nothing driven), its bytes the row's values (compiled as the row's id_values), else the class entry's defaults,
    at the compile (shown_value_unknown: the compiled `value_unknown`) and per instance where it is built (the daemon). A row
    the class tables cannot lay out is left to its own refusal, said in its turn (rows_compile). A model without the word has none
    (its decode read the whole object)"""
    if "values_not_decoded" not in mib:
        return set()
    eo, out = set(mib_rows().ENGINE_OWNED), set()
    for k, r in enumerate(mib.get("classes", [])):
        c = r["class"]
        if c in eo or c in out:
            continue
        try:
            info = _class_info(c, ctx, "%s row %d (class %d)" % (what, k, c))
        except Refused:
            continue
        bare = {k2: v2 for k2, v2 in r.items() if k2 not in ("values", "values_by_id", "get_values", "get_values_by_id")}
        if any(values_left(c, i, bare, info) for i in (r["ids"] if isinstance(r["ids"], list) else [None])):
            out.add(c)
    return out


MODULE_TEMPLATES = {11: "data_1g_8q_us1280_ds512.ini", 329: "data_1v_8q.ini"}
SLOT_PORT_CLASSES = (11, 264, 329, 65297, 65301, 65305, 65306)
PON_TYPES = range(243, 250)   # G.988 Table 9.1.5-1: the G-PON plug-in types (omcid_present.c omcid_present_pon_type)


def _module_held(rows, sp, ids_alone_cls):
    """the (class, id) the module's template of port type sp lays under the model's rows: its lines, the UNI's card pair and the
    slot-1 ports moved to the slot of the row of sp whose id's port is 01 (omcid_persona.c omcid_persona_row_slot), the ANI-side
    pair of a PON type moved to the id a row of a class in its ids alone states for a PON type (omcid_present_ani_id)"""
    path = vendor_mibs.template(MODULE_TEMPLATES[sp])
    slot = next((i >> 8 for r in rows if r["class"] == sp and isinstance(r.get("ids"), list) for i in r["ids"]
                 if i & 0xff == 1), None)
    ani = None
    for r in rows:
        if r["class"] in (5, 6) and r["class"] in ids_alone_cls and isinstance(r.get("ids"), list) and ani is None:
            for i in r["ids"]:
                v = dict(r.get("values") or {})
                v.update((r.get("values_by_id") or {}).get(str(i)) or {})
                if v.get("1") and int(v["1"], 16) in PON_TYPES:
                    ani = i
                    break
    out = set()
    with open(path, encoding="utf-8") as f:
        for ln in f:
            t = ln.split("#", 1)[0].split()
            if not t or t[0].startswith("["):
                continue
            if t[0] in ("?", "*"):
                t = t[1:]
            elif t[0][:1] in ("?", "*"):
                t = [t[0][1:]] + t[1:]
            try:
                c, i = int(t[0], 0), int(t[1], 0)
            except (ValueError, IndexError):
                continue
            if slot is not None and c in (5, 6) and i & 0xff == 1:
                i = 0x100 | slot
            elif slot is not None and c in SLOT_PORT_CLASSES and i >> 8 == 1:
                i = slot << 8 | (i & 0xff)
            if ani is not None and c in (5, 6) and len(t) > 2 and int(t[2], 0) in PON_TYPES:
                i = ani
            out.add((c, i))
    return out


def shown_value_unknown(m, rows, alone, names, ctx, what, text_insts=None):
    """
    stated ids, of a class in its ids alone or of the UNI 11 / VEIP 329 / LCT 83, that the module's template of the model's own
    port type does not hold (_module_held) — each the bytes of the attributes the class uploads under the model that its row
    neither states (values, that id's values_by_id) nor defaults: the zeros the daemon lays and counts (omcid_present.c
    image_build; persona.json presented[].value_unknown). The most of any mode (a row holding in a mode counts in it); beside the
    model's own MIB text (text_insts) the held instances are the text's. 0 = none"""
    sp = ((m.get("service_point") or {}).get("class")) or 11
    held = text_insts if text_insts is not None else _module_held(rows, sp, alone)
    mr = mib_rows()
    best = 0
    for mode in (names or [None]):
        n = 0
        for k, r in enumerate(rows):
            c = r["class"]
            if not isinstance(r.get("ids"), list) or (mode and r.get("modes") and mode not in r["modes"]):
                continue
            if not ((c in alone and c not in mr.MODULE_MADE) or c in (11, 83, 329)):
                continue
            try:   # (the layout the daemon lays the image on: the class registered under the model — omcid's for a class
                   # in its ids alone, never the decode's: omcid_present.c layout_of)
                info = _class_info(c, ctx, "%s row %d (class %d)" % (what, k, c))
            except Refused:
                continue
            lay = info["layouts"][0]
            for i in r["ids"]:
                if (c, i) in held:
                    continue
                vals = dict(r.get("values") or {})
                vals.update((r.get("values_by_id") or {}).get(str(i)) or {})
                # (a value is laid only at its attribute's width in that layout — the decode's width may differ)
                said = {int(a) for a, h in vals.items() if int(a) in lay and len(h) // 2 == lay[int(a)][0]} | info["defaulted"]
                n += sum(lay[a][0] for a in info["uploaded"] - said if a in lay)
        best = max(best, n)
    return best


def rows_compile(mid, m, names, pr=HERE, tpl=None):
    """a model WITH ROWS (has_rows) — its shape held (mib_form: mib_rows.check, run by _model_ok) — joined and compiled -> its
    document (THE COMPILED ROWS, this module's docstring). names: the model's modes (_model_modes); tpl: its table document's
    template (table_templates; None: the model's own). Refused on the first rule it breaks"""
    what = "model %s" % mid
    mr = mib_rows()
    mib = m["mib"]
    rows = mib.get("classes", [])
    ti = None
    if "file" in mib:
        with open(os.path.join(pr, "persona", mib["file"]), encoding="utf-8") as f:
            txt = f.read()
            tc, ti = _text_classes(txt), _text_insts(txt)
        both = sorted(tc & ({r["class"] for r in rows if r["class"] not in mr.ENGINE_VALUED + mr.SHOWN_OVER_OWNED} |
                            {e["class"] for e in mib.get("not_created", [])} | set(mib.get("not_decoded", []))))
        if both:
            raise Refused("%s: class(es) %s stated by its MIB text AND by its rows — the set is their union, one statement a "
                          "class" % (what, ", ".join(str(c) for c in both)))
    ctx = _rows_ctx(m, pr, tpl)
    allm, eo, vnd = list(names), set(mr.ENGINE_OWNED), "values_not_decoded" in mib
    alone = ids_alone(mib, ctx, what)
    if alone and ti is not None:
        raise Refused("%s: class(es) %s decoded in their ids alone beside its MIB text — under its own text the module's template "
                      "is not loaded, so nothing would give their bytes: state them whole, or leave the text" % (
                          what, ", ".join(str(c) for c in sorted(alone))))
    actx = ctx
    if alone:
        given = alone - set(mr.MODULE_MADE)
        actx = _rows_ctx(m, pr, (True if ctx["template"] is True else ctx["template"] | given, ctx["alone"] | given))
    lines, out_rows = [], []
    for k, r in enumerate(rows):
        c = r["class"]
        where = "%s row %d (class %d)" % (what, k, c)
        info = _class_info(c, actx if c in alone else ctx, where)
        for p in r.get("parents") or []:
            _class_info(p["class"], actx if p["class"] in alone else ctx, "%s: its parent class %d" % (where, p["class"]))
        ev = r.get("evidence", mib["evidence"])
        nrs = not_read_in(info, (r.get("modes") or allm) or None)   # (the entries in force in the row's modes: V1)

        def presented(n, label):
            if nrs and all(n in nr for nr, _ in nrs):
                raise Refused("%s %s: attribute %d is one the class's table document did not read (its attribute lists are not "
                              "whole) — the module's own attribute stands there and the OLT reads the module's bytes, so a row "
                              "states no value of it" % (where, label, n))
            raw = [t for t in ctx["raw"].get(c, []) if t["attrs"] is not None]   # (null: not read — no statement)
            if raw and not any(a["n"] == n and a["option"] in ctx["defined"] for t in raw for a in t["attrs"]):
                raise Refused("%s %s: attribute %d is one no record of the class in its table document defines — the class "
                              "does not present it, so no OLT reads it (the decode's evidence, never a row's)" % (where, label, n))

        def vals(d, label):
            out = {}
            for a, h in (d or {}).items():
                presented(int(a), label)
                size, kind = _attr_of(info, int(a), "%s %s" % (where, label))
                if kind == "tbl":
                    raise Refused("%s %s: attribute %s is a table attribute — no upload, stored instance or line holds a "
                                  "table's rows as bytes (the decode's evidence)" % (where, label, a))
                if len(h) // 2 != size:
                    raise Refused("%s %s: attribute %s holds %d bytes and the class's attribute is %d — a value is the "
                                  "attribute's bytes%s" % (where, label, a, len(h) // 2, size, (
                                      "; the module keeps this class (its own code makes or drives it), so the row is laid on "
                                      "the module's layout: state the value at the module's width, or leave it unsaid")
                                      if mr.keeps(c) and c not in alone else ""))
                out[int(a)] = bytes.fromhex(h)
            return out
        common = vals(r.get("values"), "values")
        if r["ids"] == "parent" and c in mr.MODULE_MADE:
            for a in sorted(common):
                said = olt_writes(c, a, ctx)
                if said:
                    raise Refused("%s values: attribute %d is one the OLT can write (%s) — the module makes this companion, so "
                                  "the model's byte would reach the class's update at the OLT's next Set; a row states a value "
                                  "of the module's companion only where the OLT cannot write" % (where, a, said))
        for a in r.get("per_unit") or {}:   # (words: no bytes are written — the class presents it in some layout)
            presented(int(a), "per_unit")
            if not any(int(a) in lay for lay in info["layouts"]):
                raise Refused("%s per_unit: the class has no attribute %s" % (where, a))
        byid = {int(i): vals(v, "values_by_id %s" % i) for i, v in (r.get("values_by_id") or {}).items()}
        over = c in mr.SHOWN_OVER_OWNED and (c != 263 or ti is not None)
        gcommon = vals(r.get("get_values"), "get_values")
        gbyid = {int(i): vals(v, "get_values_by_id %s" % i) for i, v in (r.get("get_values_by_id") or {}).items()}
        gown = list(r.get("get_own") or [])
        for a in gown:
            presented(a, "get_own")
        # the ANI-G of a model without a text: its line is the module's own, but an attribute the module reads live (the received
        # level, the response time) and the stock ONT answers from its stored row is a shown value over it — of the attributes the
        # OLT cannot write alone, so that the line stays the one statement of the others
        line_get = c == 263 and not over and isinstance(r["ids"], list)
        if line_get:
            for a in sorted({a for v in [gcommon] + list(gbyid.values()) for a in v}):
                said = olt_writes(c, a, ctx)
                if said:
                    raise Refused("%s get_values: attribute %d is one the OLT can write (%s) — the ANI-G's line states it" % (
                        where, a, said))
        if (gcommon or gbyid or gown) and not (over or line_get or (c in alone and isinstance(r["ids"], list))):
            raise Refused("%s: get_values on a row of a class whose instance the module does not hold — a Get value is a shown "
                          "value over the module's own instance (a class decoded in its ids alone, the UNI 11, the VEIP 329)" %
                          where)
        # a class in its ids alone lays no image (the module's own bytes): its type is not checked
        if c not in alone:
            plugin_type_ok(where, c, r["ids"], common, byid, ctx, m)
        named = sorted({int(a) for a in r.get("values") or {}} | {int(a) for a in r.get("per_unit") or {}})
        unit = sorted(int(a) for a in r.get("per_unit") or {})
        named_by_id = {str(i): sorted(v) for i, v in sorted(byid.items()) if v}
        ids = r["ids"]
        if vnd and ev == "model" and c not in eo:
            for i in (ids if isinstance(ids, list) else [None]):
                left = values_left(c, i, r, info)
                if left:
                    raise Refused("%s%s: evidence model under values_not_decoded, and attribute(s) %s the class tables upload "
                                  "are neither stated, defaulted nor per unit — a confirmed row is confirmed in its bytes" % (
                                      where, "" if i is None else " instance %d" % i, ", ".join(map(str, left))))
        if not vnd and c not in eo:
            for i in (ids if isinstance(ids, list) else [None]):
                left = [n for n in values_left(c, i, r, info) if any(n in up for _, up in nrs)]
                if left:
                    raise Refused("%s%s: attribute(s) %s were not read by the class's table document (its attribute lists are "
                                  "not whole) and the module's class uploads them, but the model does not state "
                                  "values_not_decoded, so it says its decode read the whole object — state values_not_decoded: "
                                  "the class is then given by its ids alone, with the module's bytes" % (
                                      where, "" if i is None else " instance %d" % i, ", ".join(map(str, left))))
        e = {"class": c, "evidence": ev}
        mine = r.get("modes") or allm
        if c in alone:
            if ids == "parent":
                e["parents"] = [{k2: p[k2] for k2 in ("class", "except_ids") if k2 in p} for p in r["parents"]]
                e.update({k2: r[k2] for k2 in ("modes", "not_uploaded", "not_uploaded_in") if k2 in r})
            else:
                e["ids"] = list(ids)
                if isinstance(r.get("not_uploaded"), list):
                    raise Refused("%s: not_uploaded names ids on a row of a class decoded in its ids alone — the compiled form "
                                  "carries `true` (every id of the row) alone: split the row by its upload" % where)
                e.update({k2: r[k2] for k2 in ("modes", "not_uploaded", "not_uploaded_in") if k2 in r})
                e.update(mr.id_values_compiled(ids, common, byid))
                e.update(mr.id_values_compiled(ids, gcommon, gbyid, mr.GET_MEMBERS))
                if gown:
                    e["get_own"] = gown
            out_rows.append(e)
            continue
        if c in mr.ENGINE_VALUED and ids != "parent":
            nu = r.get("not_uploaded")
            hid = list(ids) if nu is True else [i for i in ids if isinstance(nu, list) and i in nu]
            for part in ([i for i in ids if i not in hid], hid):
                if not part:
                    continue
                e2 = dict(e, ids=part)
                if "modes" in r:
                    e2["modes"] = r["modes"]
                if part is hid:
                    e2["not_uploaded"] = True
                    if "not_uploaded_in" in r:
                        e2["not_uploaded_in"] = r["not_uploaded_in"]
                e2.update(mr.id_values_compiled(part, common, byid))
                da = [i for i in (r.get("default_alloc_ids") or []) if i in part]
                if da:
                    e2["default_alloc_ids"] = da
                if "unassigned_alloc_id" in r:
                    e2["unassigned_alloc_id"] = r["unassigned_alloc_id"]
                out_rows.append(e2)
            continue
        if ids == "parent":
            e["parents"] = [{k2: p[k2] for k2 in ("class", "except_ids") if k2 in p} for p in r["parents"]]
            for k2 in ("modes", "values"):
                if k2 in r:
                    e[k2] = r[k2]
            if named:
                e["named"] = named
            if unit:
                e["unit"] = unit
            for k2 in ("not_uploaded", "not_uploaded_in"):
                if k2 in r:
                    e[k2] = r[k2]
        else:
            e["ids"] = list(ids)
            if "modes" in r:
                e["modes"] = r["modes"]
            if named:
                e["named"] = named
            if unit:
                e["unit"] = unit
            if named_by_id:
                e["named_by_id"] = named_by_id
            nu = r.get("not_uploaded")
            if over:
                pu = sorted(int(a) for a in r.get("per_unit") or {})
                if pu:
                    e["named"] = pu
                else:
                    e.pop("named", None)
                e.update(mr.id_values_compiled(ids, common, byid))
                e.update(mr.id_values_compiled(ids, gcommon, gbyid, mr.GET_MEMBERS))
                if gown:
                    e["get_own"] = gown
            elif line_get:
                e.update(mr.id_values_compiled(ids, gcommon, gbyid, mr.GET_MEMBERS))
                if gown:
                    e["get_own"] = gown
            for i in ids:
                if over and ti is not None:
                    continue
                img = dict(common)
                img.update(byid.get(i, {}))
                if over:
                    img = {}
                hide = nu is True or (isinstance(nu, list) and i in nu)
                hmodes = (r.get("not_uploaded_in") or mine) if hide else []
                shown = [x for x in mine if x not in hmodes]
                if not allm:
                    lines.append((ev, None, _line(c, i, info, img, hide, where)))
                    continue
                if shown:
                    lines.append((ev, tuple(shown), _line(c, i, info, img, False, where)))
                if hmodes:
                    lines.append((ev, tuple(x for x in allm if x in hmodes), _line(c, i, info, img, True, where)))
        out_rows.append(e)
    texts = {}
    for ev in mr.EVIDENCE:
        mine = [(ms, ln) for e2, ms, ln in lines if e2 == ev]
        if not mine:
            continue
        groups = {}
        for ms, ln in mine:
            key = None if ms is None or list(ms) == allm else ms
            groups.setdefault(key, []).append(ln)
        out = []
        for key in sorted(groups, key=lambda x: (x is not None, [allm.index(n) for n in x or ()])):
            if allm:
                out.append("[common]" if key is None else "[mode %s]" % " ".join(key))
            out += groups[key]
        texts[ev] = "\n".join(out) + "\n"
    for _c, _i, inst, why, ms in mandatory_missing(mib, names, ti):
        raise Refused("%s: its MIB would hold no %s%s — %s: %s" % (
            what, inst, " in mode %s" % ", ".join(ms) if ms else "", why,
            "state it by a line of the MIB text" if ti is not None else
            "state it in a row (in every mode), or leave the class to the module (not_decoded)"))
    inst = {"rows": out_rows}
    if mib.get("not_created"):
        inst["not_created"] = [x["class"] for x in mib["not_created"]]
    if mib.get("not_decoded"):
        inst["not_decoded"] = list(mib["not_decoded"])
    if alone:
        inst["ids_alone"] = sorted(alone)
    vu = shown_value_unknown(m, rows, alone, allm, ctx, what, ti)
    if vu:
        inst["value_unknown"] = vu
    if vnd:
        inst["values_not_decoded"] = mib["values_not_decoded"]
    if ti is not None:
        inst["beside_text"] = True
    doc = {"format": ROWS_FORMAT, "id": mid, "texts": texts, "instances": inst}
    if "upload" in mib:
        beh = set((m.get("policy") or {}).get("behaviours") or [])
        doc["upload"] = upload_compile(what, mib, allm, ctx, ti, {c for b, c in LAYOUT_BEHAVIOURS.items() if b in beh})
    return doc


UPLOAD_PLAIN, UPLOAD_VALUES, UPLOAD_RAW = 0, 1, 2   # a compiled record's kind (omcid_persona.h OMCID_UPR_*)
UPLOAD_RECS_MAX = 1024                               # the loader's OMCID_UPLOAD_RECS_MAX (records of one plan)


def upload_record(c, i, mask, kind, body):
    """ONE compiled upload record (THE COMPILED ROWS `upload`): class, id, mask (2 bytes each, big-endian), kind, the body's
    length, the body -> bytes"""
    return bytes([c >> 8, c & 255, i >> 8, i & 255, mask >> 8, mask & 255, kind, len(body)]) + body


def upload_layouts(c, mask, ctx, stated_lay, rw):
    """the layouts a PLAIN plan record of class c under `mask` is laid out on (upload_compile's FACTS: every layout the class may
    take — of a class in stated_lay the one the model's behaviour states, where it is one of them), every bit of the mask an
    attribute of each, never a table, at most 26 bytes in each -> those layouts; Refused (rw names the record) otherwise. Also
    """
    mr = mib_rows()
    try:
        info = _class_info(c, ctx, rw)
    except Refused:
        raise Refused("%s: its class has no layout under the model, so the module cannot lay the record out — state "
                      "it raw (its bytes, each with its source)" % rw)
    bits = [a for a in range(1, 17) if mask & (0x8000 >> (a - 1))]
    lays = info["layouts"]
    om = omcid_layouts(c) if c in stated_lay else []
    if len(om) > 1 and {n: (s, _kind(f, s)) for n, (s, f) in om[1].items()} in lays:
        lays = [{n: (s, _kind(f, s)) for n, (s, f) in om[1].items()}]
    for lay in lays:
        off = [a for a in bits if a not in lay or lay[a][1] == "tbl"]
        if off:
            raise Refused("%s: mask %04x names attribute(s) %s that the class's layout lacks or holds as a table — a "
                          "record names only attributes the module can lay out" % (rw, mask, ", ".join(map(str, off))))
        size = sum(lay[a][0] for a in bits)
        if size > mr.RECORD_VALUES:
            raise Refused("%s: its attributes hold %d bytes — one upload-next record holds at most %d" % (
                rw, size, mr.RECORD_VALUES))
    return lays


def upload_compile(what, mib, allm, ctx, text_insts=None, stated_lay=()):
    """
    unknown?, records: HEX}], one per plan; text_insts: the (class, instance) pairs of the model's own MIB text the rows stand
    own policy behaviour states (LAYOUT_BEHAVIOURS: dyn_pwr_later, ME 336's second — omcid_fallback.c omcid_layout_stated), read
    in that layout alone where it is one the class may take. THE FACTS, refused by name:
      a plain record (no raw)  its class has a layout under the model (_class_info: the one the loader registers); every bit of
                               its mask an attribute of EVERY layout the class may take, never a table; its attributes' sizes at
                               most 26 bytes in each; an upload-only value exactly its attribute's size
      a raw record             its bytes at most 26 (the shape's); the class's layout is not consulted (an undecoded class)
      the instance             a list row's id holding in a mode of the plan, a class a parent row states, an engine-owned class
                               (the module gives it), a class the model leaves to the module (not_decoded), a line of the
                               model's own MIB text (text_insts, any section) — or a raw record
      a VALUE UNKNOWN          a raw record with a byte per unit or not held, or none under a mask (mib_rows.value_unknown):
                               COUNTED (`unknown`); where an identity alone could apply the plan — evidence `model` on an
                               automatic device — the device is refused (lower_device: upload_d7_ok)
    The records in the plan's order, each upload_record() — kind 0 plain, 1 with upload-only values (body: attribute, length,
    bytes, per value, ascending), 2 raw (body: the bytes)."""
    mr = mib_rows()
    eo = set(mr.ENGINE_OWNED)
    rows = mib.get("classes", [])
    nd = set(mib.get("not_decoded") or [])
    out = []
    for p, plan in enumerate(mib["upload"]):
        where = "%s upload plan %d" % (what, p)
        pm = plan.get("modes") or allm
        recs = plan["records"]
        if len(recs) > UPLOAD_RECS_MAX:
            raise Refused("%s: %d records — the loader reads at most %d a plan" % (where, len(recs), UPLOAD_RECS_MAX))
        blob, unknown = b"", 0
        for n, r in enumerate(recs):
            rw = "%s record %d (class %d id %d)" % (where, n, r["class"], r["id"])
            c, i, mask = r["class"], r["id"], int(r["mask"], 16)
            if "raw" in r:
                unknown += mr.value_unknown(r)
                blob += upload_record(c, i, mask, UPLOAD_RAW, bytes.fromhex(r["raw"]["bytes"]))
                continue

            def holds(row):
                return not row.get("modes") or not pm or set(row["modes"]) & set(pm)
            stated = any(row["class"] == c and holds(row) and (row["ids"] == "parent" or i in row["ids"]) for row in rows)
            stated = stated or (text_insts is not None and (c, i) in text_insts)
            if not (stated or c in eo or c in nd):
                raise Refused("%s: the model states no such instance (no row in the plan's modes gives it, the class is not "
                              "engine-owned nor left to the module) — state it, or the record raw" % rw)
            lays = upload_layouts(c, mask, ctx, stated_lay, rw)
            body = b""
            for a in sorted(int(x) for x in r.get("upload_values") or {}):
                v = bytes.fromhex(r["upload_values"][str(a)])
                for lay in lays:
                    if len(v) != lay[a][0]:
                        raise Refused("%s: upload_values attribute %d holds %d bytes and the attribute is %d" % (
                            rw, a, len(v), lay[a][0]))
                body += bytes([a, len(v)]) + v
            blob += upload_record(c, i, mask, UPLOAD_VALUES if body else UPLOAD_PLAIN, body)
        e = {}
        if plan.get("modes"):
            e["modes"] = list(plan["modes"])
        e["evidence"] = plan.get("evidence", mib["evidence"])
        if unknown:
            e["unknown"] = unknown
        e["records"] = blob.hex()
        out.append(e)
    return out


def upload_d7_ok(d, m, rows_doc):
    """
    when the device is automatic (its match list, its evidence not provisional: omcid_persona.c omcid_persona_automatic) and the
    plan's evidence is `model` (a provisional statement is held without the owner's consent: omcid_profile.c, the consent rule)"""
    auto = provisional_held(d)
    for p, e in enumerate((rows_doc or {}).get("upload") or []):
        if e.get("unknown") and auto and e["evidence"] == "model":
            raise Refused("device %s: model %s's upload plan %d holds %d record(s) whose value is unknown, and an identity alone "
                          "applies it (an automatic device, the plan's evidence model) — a value not held is shown only where "
                          "the owner chose the model: grade the plan provisional, or the device by name only" % (
                              d["name"], m["id"], p, e["unknown"]))


def _token_bytes(t):
    """a token as the template loader decodes it (common/omng_mibtok.h omng_mibtok_decode: \\0, \\s, \\xHH, any other byte itself)"""
    out, k = bytearray(), 0
    while k < len(t):
        if t[k] == "\\":
            esc = t[k + 1:k + 2]
            if esc == "0":
                out.append(0)
                k += 2
            elif esc == "s":
                out.append(0x20)
                k += 2
            elif esc == "x":
                out.append(int(t[k + 2:k + 4], 16))
                k += 4
            else:
                raise ValueError("a token the loader refuses: %r" % t)
        else:
            out.append(ord(t[k]))
            k += 1
    return bytes(out)


def read_line(line, layout):
    """THE TEMPLATE LOADER'S READING of one generated line (omcid_mibfile.c line_image: '?' its own token, then the class, the
    instance and one token per attribute from 1; a number big-endian over its size, a text its bytes zero-filled) against a
    layout {n: (size, kind)} -> (hidden, class, instance, {n: bytes}) — a test's proof that a line loads its image"""
    toks = line.split(" ")
    hidden = toks[0] == "?"
    toks = toks[1:] if hidden else toks
    img = {}
    for n, t in enumerate(toks[2:], 1):
        size, kind = layout[n]
        b = _token_bytes(t)
        img[n] = int(b.decode("ascii"), 0).to_bytes(size, "big") if kind == "num" else b[:size].ljust(size, b"\0")
    return hidden, int(toks[0], 0), int(toks[1], 0), img


def _put(out, key, val, src=None):
    out[key] = val
    if src:
        out[key + "_src"] = src


def _texts(out, obj, keys):
    """obj's members `keys` with their `<key>_src` texts into out"""
    for k in keys:
        if k in obj:
            _put(out, k, obj[k], obj.get(k + "_src"))


def _cells(out, ident, what):
    """the identity cells as the model's `cells` (format 4: ident_cells.compile_cells — the cells ARE the carrier), the
    section's own `src` as cells_src"""
    try:
        out["cells"] = ident_cells.compile_cells({k: v for k, v in ident.items() if not is_text(k)}, what)
    except ident_cells.Bad as e:
        raise Refused(str(e))
    top = cell_words_max()
    for c, cell in out["cells"].items():
        for k in CELL_WORDS:
            w = cell.get(k) if isinstance(cell, dict) else None
            if isinstance(w, str) and len(w.encode("utf-8")) > top:
                raise Refused("%s: cell %s: its %s words are %d bytes — the loader takes at most %d, and a longer text loses "
                              "the WHOLE library on the unit (omcid_library.c)" % (what, c, k, len(w.encode("utf-8")), top))
    if ident.get("src"):
        out["cells_src"] = ident["src"]


CELL_WORDS = ("per_unit", "not_known", "inferred")   # a cell's words, as the loader reads them (omcid_library.c, the cells)
_WORDS_MAX = []


def cell_words_max():
    """the LOADER's bound on a cell's words (CELL_WORDS), READ from src/omcid/omcid_library.c — never a number of this file:
    the cells' two calls of vstr() (their maxlen) under vstr()'s own buffer (`char t[N]`: at most N - 1 characters, whatever a
    call asks). A longer text fails the loader's parse of the library, and with it every persona on the unit"""
    if not _WORDS_MAX:
        with open(os.path.join(HERE, "..", "omcid", "omcid_library.c"), encoding="utf-8") as f:
            src = f.read()
        buf = re.search(r"static bool vstr\([^)]*\)\s*\{\s*char t\[(\d+)\];", src)
        calls = [int(x) for x in re.findall(r'vstr\(c, y, (\d+), "cells: (?:per_unit / not_known|inferred)"', src)]
        if not buf or len(calls) != 2:
            raise RuntimeError("lib_dist: the loader's bound on a cell's words is not readable in src/omcid/omcid_library.c "
                               "(vstr's buffer, the cells' two calls of it) — the check cannot run")
        _WORDS_MAX.append(min([int(buf.group(1)) - 1] + calls))
    return _WORDS_MAX[0]


LOADER_TEXTS = {
    "index": (
        ("devices[].label", "device_of", "=OMCID_LIB_LABEL_MAX"),
        ("devices[].oem", "device_of", r'fstr\(c, e, "oem", (\d+),'),
        ("devices[].match[].equipment_id_prefix", "device_of", r'vstr\(c, y, (\d+), "equipment_id_prefix"'),
        ("devices[].match[].vendor_id", "device_of", r'vstr\(c, y, (\d+), "vendor_id"'),
        ("devices[].lines[].olt_vendor", "lines_of", r'vstr\(c, y, (\d+), "lines: olt_vendor"'),
        ("devices[].lines[].operator", "lines_of", r'vstr\(c, y, (\d+), "lines: operator"'),
        ("devices[].lines[].image", "lines_of", r'vstr\(c, y, (\d+), "lines: image"'),
        ("devices[].operators[]", "lines_of", r'vstr\(c, x, (\d+), "operators: a name"'),
        ("devices[].router_advice[].text", "advice_of", r'vstr\(c, y, (\d+), "text"'),
        ("models[].mib", "device_of", "=OMCID_LIB_MIB_FILE_MAX"),
        ("models[].mib_not_known[]", "mib_unknown_of", "=OMCID_LIB_MODE_WORD_MAX"),
        ("models[].classes[].name", "one_class", r'vstr\(c, v, (\d+), what, &lc->cls\.name\)'),
        ("models[].classes[].attrs[].name", "one_class", r'vstr\(c, y, (\d+), "attribute name"'),
        ("families[].label", "family_of", "=OMCID_LIB_LABEL_MAX"),
        ("families[].maker", "family_of", r'fstr\(c, o, "maker", (\d+),'),
        ("families[].software", "family_of", r'fstr\(c, o, "software", (\d+),'),
        ("families[].maker_codes[]", "family_of", r'vstr\(c, x, (\d+), "maker code"'),
        ("families[].classes[].name", "one_class", r'vstr\(c, v, (\d+), what, &lc->cls\.name\)'),
        ("families[].classes[].attrs[].name", "one_class", r'vstr\(c, y, (\d+), "attribute name"'),
        ("oem_tables[].label", "tabs_of", "=OMCID_LIB_LABEL_MAX"),
    ),
    "table": (
        ("classes[].name", "one_class", r'vstr\(c, v, (\d+), what, &lc->cls\.name\)'),
        ("classes[].attrs[].name", "one_class", r'vstr\(c, y, (\d+), "attribute name"'),
    ),
    "rows": (
        ("texts.*", "inst_text", "#OMCID_LIB_TMPL_MAX"),
        ("instances.values_not_decoded", "rows_body", "=OMCID_INST_WORDS_MAX"),
    ),
}
TEXT_RULE_OUT = ("texts.*",)
TEXT_RULE_CELLS = tuple("%s[].cells.*.%s" % (o, w) for o in ("models", "families") for w in CELL_WORDS)


def text_offence(s):
    """THE TEXT RULE: a text a person reads is well-formed UTF-8 with no control character
    (U+0000-U+001F, U+007F-U+009F — unicodedata's Cc, the loader's text_rule). None when s holds to it, else what breaks it, in
    plain words (a refusal names it). A str from JSON can hold a lone surrogate (\\ud800 escaped): no UTF-8 encodes it"""
    for i, ch in enumerate(s):
        o = ord(ch)
        if 0xd800 <= o <= 0xdfff:
            return "a lone surrogate U+%04X at character %d, which is not UTF-8" % (o, i + 1)
        if unicodedata.category(ch) == "Cc":
            return "the control character U+%04X at character %d" % (o, i + 1)
    return None


def text_rule_members(kind, d):
    """[(where, text)] of every text of one installed document (kind: index / table / rows) the text rule covers"""
    paths = [p for p, _, _ in LOADER_TEXTS[kind] if p not in TEXT_RULE_OUT] + (list(TEXT_RULE_CELLS) if kind == "index" else [])
    return [(w, v) for p in paths for w, v in _members(d, p) if isinstance(v, str)]


# the documents themselves, each read whole into a buffer of the define's bytes (at most that minus 1: the reader's NUL)
LOADER_DOCS = {"index": "OMCID_LIB_TEXT_MAX", "table": "OMCID_LIB_TABLE_TEXT_MAX", "rows": "OMCID_LIB_ROWS_TEXT_MAX",
               "template": "OMCID_LIB_TMPL_MAX"}
_LOADER = {}


def _loader_src():
    """(omcid_library.c, omcid_library.h) — the loader's source, read once"""
    if not _LOADER:
        d = os.path.join(HERE, "..", "omcid")
        for k in ("c", "h"):
            with open(os.path.join(d, "omcid_library." + k), encoding="utf-8") as f:
                _LOADER[k] = f.read()
    return _LOADER["c"], _LOADER["h"]


def _loader_define(name):
    """the value of omcid_library.h's #define NAME — a number, or a product of numbers (`(192u * 1024u)`)"""
    m = re.search(r"#define %s\s+\(?([0-9u \*]+)\)?" % re.escape(name), _loader_src()[1])
    if not m:
        raise RuntimeError("lib_dist: #define %s is not readable in src/omcid/omcid_library.h — the check cannot run" % name)
    v = 1
    for x in m.group(1).split("*"):
        v *= int(x.strip().rstrip("u"))
    return v


def _loader_fn(name):
    """the body of omcid_library.c's function NAME (its definition to its closing brace at the start of a line)"""
    src = _loader_src()[0]
    m = re.search(r"\n(?:static )?[a-z][\w ]*\*?\b%s\([^;{]*\)\s*\{" % re.escape(name), src)
    if not m:
        raise RuntimeError("lib_dist: the loader's %s() is not in src/omcid/omcid_library.c — the check cannot run" % name)
    return src[m.end():src.index("\n}\n", m.end())]


def loader_text_max(fn, needle):
    """THE LOADER'S BOUND on one text (bytes): omcid_library.h's define — `#NAME` a buffer's size (minus 1), `=NAME` a
    smallest group 1 of needle in fn's body — a vstr() / fstr() maxlen under vstr's own buffer (`char t[N]`: at most N - 1
    whatever a call asks), or a fixed buffer's size minus 1 (jv_str: the text and its NUL). RuntimeError when the loader no
    longer reads it so (the check cannot run: never a silent pass)"""
    key = (fn, needle)
    if key not in _LOADER:
        if needle.startswith("=") and not re.search(r"\b%s\b" % re.escape(needle[1:]), _loader_fn(fn)):
            raise RuntimeError("lib_dist: the loader's %s() does not take its text by %s — the check cannot run" % (fn, needle[1:]))
        if needle.startswith(("#", "=")):
            n = _loader_define(needle[1:])
            _LOADER[key] = n if needle.startswith("=") else n - 1
        else:
            got = [int(x) for x in re.findall(needle, _loader_fn(fn))]
            if not got:
                raise RuntimeError("lib_dist: the loader's %s() reads no text by %r — the check cannot run" % (fn, needle))
            top = min(got)
            if "vstr" in needle or "fstr" in needle:
                buf = re.search(r"char t\[(\d+)\];", _loader_fn("vstr"))
                if not buf:
                    raise RuntimeError("lib_dist: vstr()'s buffer is not readable in src/omcid/omcid_library.c")
                top = min(top, int(buf.group(1)) - 1)
            else:
                top -= 1
            _LOADER[key] = top
    return _LOADER[key]


_SHAPE = {}


def loader_shape_opts():
    """{"calls": [(member, option, number)] — the loader's opt_value() calls in device_of(), "max": opt_value()'s text bound
    (`char t[N]`: N - 1), "forms": {option: its row of the option table}}. RuntimeError when the loader no longer reads them so
    (the check cannot run: never a silent pass)"""
    if not _SHAPE:
        calls = re.findall(r'opt_value\(c, o, "(\w+)", "([\w.]+)", (true|false),', _loader_fn("device_of"))
        buf = re.search(r"char t\[(\d+)\]", _loader_fn("opt_value"))
        if not calls or not buf:
            raise RuntimeError("lib_dist: the loader's device_of() reads no option through opt_value(), or opt_value()'s "
                               "buffer is not readable (src/omcid/omcid_library.c) — the shape options cannot be checked")
        import gpon_keys_src
        try:
            rows = {r["key"]: r for r in gpon_keys_src.read()}
        except gpon_keys_src.Broken as e:
            raise RuntimeError("lib_dist: the option table cannot be read: %s" % e)
        miss = sorted(o for _, o, _ in calls if o not in rows)
        if miss:
            raise RuntimeError("lib_dist: the loader reads option(s) %s the option table lacks (common/gpon_keys.h)" % miss)
        _SHAPE.update(calls=[(k, o, n == "true") for k, o, n in calls], max=int(buf.group(1)) - 1,
                      forms={o: rows[o] for _, o, _ in calls})
    return _SHAPE


def option_takes(row, text):
    """THE validator's verdict (gpon_keys.c check_row) on a NON-EMPTY text of the option whose table row is `row` — for the
    kinds the loader's shape options use (num, uint, enum, file); RuntimeError for another kind (the check cannot judge it)"""
    k = row["kind"]
    if k in ("num", "uint"):
        m = re.fullmatch(r"0[xX]([0-9a-fA-F]+)", text) if k == "num" else None   # (gk_num: decimal, or hex after 0x)
        if m is None and not re.fullmatch(r"[0-9]+", text):
            return False
        x = int(m.group(1), 16) if m else int(text)
        return x <= 0xffffffff and row["lo"] <= x <= row["hi"]
    if k == "enum":
        words = (row.get("arg") or "").split("|")
        return text in words or (row["lo"] == 1 and text.isascii() and text.lower() in words)
    if k == "file":
        return (all(0x20 <= ord(ch) <= 0x7e for ch in text) and "/" not in text and text[:1] != " " and text[-1:] != " " and
                text not in (".", "..") and len(text) <= row["hi"])
    raise RuntimeError("lib_dist: option %s is of kind %s, which the compiler's shape check does not judge" % (row["key"], k))


def shape_opts_ok(what, m):
    """a model's shape options in the loader's form (above) — Refused, naming the member and its option's form, otherwise"""
    sh = loader_shape_opts()
    for key, opt, number in sh["calls"]:
        if key not in m:
            continue
        v = m[key]
        if number:
            ok = isinstance(v, int) and not isinstance(v, bool) and 0 <= v <= 0xffffffff   # (vint: a JSON whole number)
            text = str(v) if ok else None
        else:
            ok = isinstance(v, str) and 0 < len(v) <= sh["max"]
            text = v if ok else None
        if not (ok and option_takes(sh["forms"][opt], text)):
            raise Refused("%s: %s %s is not in the loader's form — %s of the option %s (%s); the loader would refuse the whole "
                          "library" % (what, key, json.dumps(v), "a whole number" if number else "a text", opt[len("gpon.onu."):],
                                       _form_words(sh["forms"][opt])))


def _form_words(row):
    """an option's form in words (gpon_keys.c gk_format_text's, for the kinds option_takes judges)"""
    k = row["kind"]
    return {"uint": "a number from %d to %d" % (row["lo"], row["hi"]),
            "num": "a number from %d to %d (decimal, or hex after 0x)" % (row["lo"], row["hi"]),
            "enum": "one of: %s%s" % (", ".join((row.get("arg") or "").split("|")), " (in any case)" if row["lo"] == 1 else ""),
            "file": "a file name of up to %d characters, without /" % row["hi"]}.get(k, k)


def _members(x, path, at=""):
    """[(where, value)] of every value at path (members split by '.', '[]' a list's items, '*' every member of an object)"""
    if not path:
        return [(at, x)]
    head, _, rest = path.partition(".")
    out = []
    name, lists = head.rstrip("[]"), head.count("[]")
    if name == "*":
        items = [("%s.%s" % (at, k) if at else k, v) for k, v in x.items()] if isinstance(x, dict) else []
    else:
        items = [("%s.%s" % (at, name) if at else name, x.get(name))] if isinstance(x, dict) and name in x else []
    for _ in range(lists):
        items = [("%s[%d]" % (w, i), v) for w, l in items if isinstance(l, list) for i, v in enumerate(l)]
    for w, v in items:
        out += _members(v, rest, w)
    return out


def _named(doc, where):
    """a member's place, named by its object's own name: `devices[3].label` -> `device synth_rows: label`"""
    m = re.match(r"(devices|models|families|oem_tables|classes)\[(\d+)\](?:\.(.*))?$", where)
    if not m:
        return where
    obj = doc[m.group(1)][int(m.group(2))]
    name = obj.get("class") if m.group(1) == "classes" else obj.get("name", obj.get("id"))
    kind = {"devices": "device", "models": "model", "families": "family", "oem_tables": "oem table", "classes": "class"}
    return "%s %s: %s" % (kind[m.group(1)], name, m.group(3) or "")


def loader_texts_check(doc, pr=HERE):
    """THE LOADER'S TEXT BOUNDS (LOADER_TEXTS, LOADER_DOCS) over what this compiler writes for doc (installed(): the index,
    each table document, each rows document) and the MIB texts the models name (persona/) — Refused on the first text over
    its loader's number, naming the member and the cost"""
    index, tabs, rows = installed(doc)
    cost = {"index": "loses the WHOLE library on the unit", "table": "loses that table document, and every device naming it "
            "its persona", "rows": "loses that model's rows, and its device its persona"}
    for kind, docs in (("index", [index]), ("table", tabs), ("rows", rows)):
        for d in docs:
            what = {"index": "the library's index", "table": "oem table %s" % d.get("id"),
                    "rows": "model %s (its compiled rows)" % d.get("id")}[kind]
            for path, fn, needle in LOADER_TEXTS[kind]:
                top = loader_text_max(fn, needle)
                for where, v in _members(d, path):
                    n = len(v.encode("utf-8")) if isinstance(v, str) else 0
                    if n > top:
                        raise Refused("%s: %s is %d bytes — the loader (src/omcid/omcid_library.c %s) takes at most %d, and a "
                                      "longer text %s" % (what, _named(d, where), n, fn, top, cost[kind]))
            for where, v in text_rule_members(kind, d):
                bad = text_offence(v)
                if bad:
                    raise Refused("%s: %s holds %s — a text a person reads is plain UTF-8 text with no control character "
                                  "(the loader refuses it), and such a text %s" % (what, _named(d, where), bad, cost[kind]))
            n, top = len(text(d).encode("utf-8")), _loader_define(LOADER_DOCS[kind]) - 1
            if n > top:
                raise Refused("%s is %d bytes — the loader reads at most %d (omcid_library.h %s), and a longer document %s" % (
                    what, n, top, LOADER_DOCS[kind], cost[kind]))
    top = _loader_define(LOADER_DOCS["template"]) - 1
    for m in index.get("models", []):
        if isinstance(m.get("mib"), str):
            try:
                n = os.path.getsize(os.path.join(pr, "persona", m["mib"]))
            except OSError:
                continue   # (a file the joins name is theirs to refuse)
            if n > top:
                raise Refused("model %s: its MIB text %s is %d bytes — the loader reads at most %d (omcid_library.h %s), and a "
                              "longer text loses that model's persona" % (m.get("id"), m["mib"], n, top, LOADER_DOCS["template"]))


def _ordered(d, order):
    """d's members in the library's order, each text after its member"""
    out = {}
    for k in ("name", "id", "label", "oem", "src", "note"):
        if k in d:
            out[k] = d[k]
    for k in order:
        for kk in (k, k + "_src"):
            if kk in d:
                out[kk] = d[kk]
    for k in d:
        if k not in out:
            out[k] = d[k]
    return out


def _policy_ordered(pol):
    """a policy's slots in the vocabulary's order, the behaviours last, each text after its item"""
    out = {}
    for k in [s for s, _ in SLOTS] + ["behaviours"]:
        for kk in (k, k + "_src"):
            if kk in pol:
                out[kk] = pol[kk]
    for k in pol:
        if k not in out:
            out[k] = pol[k]
    return out


def lower_entry(d, mid):
    """a device entry of devices.d as an ENTRY of library format 4 (it names its model), provenance kept"""
    out = {}
    for k in ("name", "label", "oem", "src", "note"):
        if k in d:
            out[k] = d[k]
    _texts(out, d, ("evidence", "evidence_from", "match"))
    out["model"] = mid
    if d.get("builds"):
        out["builds"] = [{"build": b, "name": n} for b, n in d["builds"]]
    if d.get("build_of"):
        out["build_of"], out["build"] = d["build_of"], d["build"]
    _texts(out, d, ("lines", "operators", "router_advice"))
    if d.get("provisional_in_force"):
        out["provisional_in_force"] = {"by": d["provisional_in_force"]["by"], "date": d["provisional_in_force"]["date"]}
    for k in d:
        if is_text(k) and k not in out:
            out[k] = d[k]
    return _ordered(out, ENTRY_ORDER)


def lower_model(m, engines, what, pr=HERE, tpls=None):
    """a model document as a MODEL of library format 4: ITS OWN statements — what it states, and what it `takes` laid in at
    the model's evidence with the model's `<take>_src` (nothing of the family is copied in)"""
    out = {"id": m["id"]}
    eng = m.get("engine", {})
    fam = engines.get(eng.get("family"), {})
    if fam:
        _put(out, "family", fam["name"], eng.get("src"))
    if eng.get("leaves"):
        _put(out, "leaves", list(eng["leaves"]), eng.get("leaves_src"))
    _cells(out, m["identity"], what)
    sp = m["service_point"]
    if "modes" in m:
        _put(out, "modes", m["modes"], m.get("modes_src"))
    if "identify" in m:
        _put(out, "identify", m["identify"], m.get("identify_src"))
    if "file" in (m.get("mib") or {}):
        _put(out, "mib", m["mib"]["file"], m["mib"].get("src"))
        if (_deltas().get(m["id"]) or {}).get("values"):
            out["mib_values"] = [dict(v) for v in _deltas()[m["id"]]["values"]]
        _put(out, "router_point", sp["class"], sp.get("src"))
    elif "class" in sp:
        _put(out, "uni_type", UNI_OF_CLASS[sp["class"]], sp.get("src"))
    nk = sorted((m.get("mib") or {}).get("modes", {}))
    if nk:
        _put(out, "mib_not_known", nk, "; ".join("%s: %s" % (k, m["mib"]["modes"][k]["not_known"]) for k in nk))
    if has_rows(m.get("mib")):
        out["mib_rows"] = True
        out["_rows_doc"] = rows_compile(m["id"], m, _model_modes(m["id"], m, pr), pr,
                                        (tpls or {}).get((m.get("tables") or {}).get("document")))
    if "tables" in m:
        t = {"file": m["tables"]["document"]}
        if m["tables"].get("src"):
            t["src"] = m["tables"]["src"]
        out["oem_tables"] = t
    _texts(out, m, MODEL_FACTS)
    takes = eng.get("takes", [])
    pol = dict(m.get("policy") or {})
    for s, _ in SLOTS:
        if s in takes:
            pol[s] = fam_policy(fam)[s]
            pol[s + "_src"] = m[s + "_src"]
    if "behaviours" in takes:
        words = set(pol.get("behaviours") or []) | set(fam_policy(fam)["behaviours"])
        pol["behaviours"] = [b for b in VOCAB["behaviours"] if b in words]
        pol["behaviours_src"] = m["behaviours_src"]
    if "policy" in m or any(k in takes for k in [s for s, _ in SLOTS] + ["behaviours"]):
        out["policy"] = _policy_ordered(pol)
    if "known_classes" in takes:
        out["known_classes"] = {"v": list(fam["known_classes"]["v"]), "src": m["known_classes_src"]}
    if "answers" in takes:
        _put(out, "unsupported", ANSWERS_AS[fam["answers"]["v"]], m["answers_src"])
    skip = {k + "_src" for k in TAKES}
    for k in m:
        if is_text(k) and k not in out and k not in skip:
            out[k] = m[k]
    return _ordered(out, MODEL_ORDER)


def lower_device(d, m, engines, what, pr=HERE, tpls=None):
    """a device entry with its model document -> (ENTRY, MODEL) of library format 4, provenance kept (tpls: table_templates)"""
    out = lower_model(m, engines, what, pr, tpls)
    upload_d7_ok(d, m, out.get("_rows_doc"))
    return lower_entry(d, m["id"]), out


def lower_label(d, engines, what):
    """a label device (labels.json) -> (ENTRY, MODEL) of library format 4: a model of its own cells with the family its entry
    """
    e = {k: d[k] for k in ("name", "label", "evidence") if k in d}
    e["model"] = d["name"]
    if "operators" in d:
        e["operators"] = d["operators"]
    for k in ("src", "note"):
        if k in d:
            e[k] = d[k]
    m = {"id": d["name"]}
    if "engine" in d:
        m["family"] = d["engine"]
    _cells(m, d.get("identity") or {}, what)
    sp = d.get("service_point")
    if sp is not None:
        if not isinstance(sp, dict) or sp.get("class") not in UNI_OF_CLASS:
            raise Refused("%s: service_point.class is 11 or 329" % what)
        m["uni_type"] = UNI_OF_CLASS[sp["class"]]
    return _ordered(e, ENTRY_ORDER), _ordered(m, MODEL_ORDER)


def lower_engine(e):
    """an engine as a FAMILY of library format 4 — a layer of its own (the model's family, else the one the serial's maker code
    names): ITS OWN statements at the family's evidence"""
    out = {}
    for k, v in e.items():
        if k == "modes":
            import gen_oem_classes
            try:
                gen_oem_classes.check_modes(v, "engine %s" % e["name"], std=False, least=2)
            except gen_oem_classes.Bad as ex:
                raise Refused(str(ex))
            out[k] = v
        elif k == "identify":
            out[k] = identify_ok("engine %s" % e["name"], v, "modes" in e)
        elif k == "identity":
            for c, cell in v.items():
                if c != "257.2":
                    raise Refused("engine %s: identity cell %s — a family states its OMCC version (257.2) alone" % (e["name"], c))
                try:
                    if ident_cells.value(c, {kk: vv for kk, vv in cell.items() if kk != "evidence"}) is None:
                        raise Refused("engine %s: cell 257.2 is a value or is left out" % e["name"])
                except ident_cells.Bad as ex:
                    raise Refused("engine %s: %s" % (e["name"], ex))
                out["cells"] = {c: {kk: vv for kk, vv in cell.items() if kk != "note"}}
        elif k == "policy":
            out[k] = dict(v, v=_policy_ordered(v["v"]))
        else:
            out[k] = v
    return out


def lift(entry, model, why, engines=None, pr=HERE, mib_text=None):
    """the inverse of lower_device for ONE device in library form (format 4: an ENTRY and its MODEL — an intake: a
    source, the model named after the device; mib_text (the export's own template) comes back with the FILLER in the identity's
    KNOWN with `why` (the words: where the entry comes from, so what would settle the cell); its router point / UNI type the service point; `oem_tables` {id} the table document of that
    all listed, `unsupported` = the family's `answers`, `known_classes` = the family's set: each lifted as a take, its
    `<take>_src` = why (that IS the model's evidence: a profile that ran with the fact, at the entry's own grade). The facts
    of its family the model LEAVES (`leaves`, lower_model's member) come back as `engine.leaves` with their own text, else
    why. A model with rows (`mib_rows`) is REFUSED, by name: its source is its decode's documents, never an export.
    engines: {name: engine} (default: pr's engines.json)"""
    if engines is None:
        engines = {e["name"]: e for e in _load(os.path.join(pr, "engines.json"), pr)["engines"]}
    d = model
    name = entry["name"]
    if d.get("mib_rows") or "_rows_doc" in d:
        raise Refused("device %s: its model has MIB rows — a model with rows is not lifted: its source is the documents its "
                      "firmware decode wrote (rows, tables, evidence), not an exported profile" % name)
    dev = {k: entry[k] for k in ("name", "label", "oem", "src", "note") if k in entry}
    _texts(dev, entry, ("evidence", "evidence_from", "match"))
    dev["model"] = name
    _texts(dev, entry, ("lines", "operators", "router_advice"))
    left = sorted(k for k in entry if k not in dev and not is_text(k) and k != "model")
    if left:
        raise Refused("device %s: %s — no place in the source for it" % (name, ", ".join(left)))
    m = {"format": MODEL_FORMAT, "id": name, "label": entry.get("label", name)}
    if "family" in d:
        m["engine"] = {"family": d["family"]}
        if d.get("leaves"):   # (lower_model's `leaves`: the facts of its family the model's own evidence sets aside)
            m["engine"]["leaves"] = list(d["leaves"])
            m["engine"]["leaves_src"] = d.get("leaves_src") or why
    ident = {"src": d.get("cells_src") or why}
    ident.update({c: dict(cell) for c, cell in (d.get("cells") or {}).items()})
    for c in ident_cells.CORE:
        ident.setdefault(c, {"not_known": why})
    m["identity"] = ident
    if "router_point" in d or "uni_type" in d:
        m["service_point"] = {"class": d["router_point"] if "router_point" in d else
                              {v: k for k, v in UNI_OF_CLASS.items()}[d["uni_type"]], "src": why}
    else:
        m["service_point"] = {"not_known": why}
    if "modes" in d:
        m["modes"] = d["modes"]
    if "identify" in d:
        m["identify"] = d["identify"]
    m["mib"] = {"file": d["mib"], "src": why} if "mib" in d else \
        {"not_decoded": "the exported profile names no MIB text of its own", "src": why}
    if "mib" in d and d.get("mib_not_known"):
        m["mib"]["modes"] = {k: {"not_known": why} for k in d["mib_not_known"]}
    if "oem_tables" in d:
        m["tables"] = {"document": d["oem_tables"].get("id") or d["oem_tables"].get("file"), "src": why}
    _texts(m, d, MODEL_FACTS)
    fam = engines.get(d.get("family"), {}) if "family" in d else {}
    fp = fam_policy(fam)
    takes = []
    if isinstance(m.get("policy"), dict):
        own = {k: v for k, v in m["policy"].items() if not is_text(k)}
        for s, _ in SLOTS:
            if s in fp and own.get(s) == fp[s]:
                own.pop(s)
                takes.append(s)
        fb = list(fp.get("behaviours") or [])
        if fb and set(fb) <= set(own.get("behaviours") or []):
            rest = [b for b in own["behaviours"] if b not in fb]
            own.pop("behaviours")
            if rest:
                own["behaviours"] = rest
            takes.append("behaviours")
        if takes and not own:
            m.pop("policy")
            m.pop("policy_src", None)
        else:
            m["policy"] = own
        for k in takes:
            m[k + "_src"] = why
    kc = m.get("known_classes")
    if "known_classes" in fam and kc is not None and \
            sorted(kc.get("v") if isinstance(kc, dict) else kc) == sorted(fam["known_classes"].get("v") or []):
        m.pop("known_classes")
        m["known_classes_src"] = why
        takes.append("known_classes")
    if "answers" in fam and "unsupported" in m and m["unsupported"] == ANSWERS_AS.get(fam["answers"].get("v")):
        m.pop("unsupported")
        m.pop("unsupported_src", None)            # (the text of a stated rule; a take's is answers_src)
        m["answers_src"] = why
        takes.append("answers")
    if takes:
        m["engine"]["takes"] = [k for k in TAKES if k in takes]
    left = sorted(k for k in d if k not in m and not is_text(k) and k not in (
        "id", "family", "cells", "router_point", "uni_type", "mib", "oem_tables",
        "modes", "identify", "mib_not_known") and k not in takes and not (k == "unsupported" and "answers" in takes) and
        not (k == "policy" and takes) and not (k == "leaves" and "leaves" in m.get("engine", {})))
    if left:
        raise Refused("device %s: %s — no place in the source for it" % (name, ", ".join(left)))
    return dev, m, (ident_cells.fill(mib_text) if mib_text is not None else None)


OVERLAY_KEYS = {"class", "name", "src", "note", "about", "evidence", "sources", "refuse", "get_values", "service"}


def oem_expand(d, label=None, pr=HERE, tpl=None, omcc=None):
    """
    (gen_oem_classes.expand); a hand `classes` entry of such a class may carry only what the tables cannot (OVERLAY_KEYS:
    `sources` [{n, source}] laid onto the attributes, `refuse`, `get_values`, `service` onto every variant) — Refused
    otherwise. omcc: the masks are evaluated at it)"""
    import gen_oem_classes
    ref = d.get("oem_tables")
    if ref is None:
        return d
    name = d.get("id")
    if "known_classes" in d:
        raise Refused("model %s: known_classes beside oem_tables (the tables give the class set)" % name)
    try:
        tpl = ((True if d.get("mib") else set()), set()) if tpl is None else tpl
        known, gen, _ = gen_oem_classes.expand(ref, pr, template=tpl[0], alone=tpl[1], omcc=omcc)
    except gen_oem_classes.Bad as e:
        raise Refused("model %s: %s" % (name, e))
    by = {}
    for e in gen:
        by.setdefault(e["class"], []).append(e)
    rest = []
    recs = {t["class"] for t in gen_oem_classes.load_tables(ref["file"], pr)["tables"]}
    for h in d.get("classes", []):
        c = h.get("class")
        if c not in by:
            if "attrs" in h and c in recs:
                raise Refused("model %s class %s: a class entry with attributes beside its OEM's table record of the class (which "
                              "compiles no entry of it — gen_oem_classes --report says why): the record states the class, one "
                              "statement a class — correct the table document, or take the attributes out" % (name, c))
            rest.append(h)
            continue
        extra = sorted(set(h) - OVERLAY_KEYS)
        if extra:
            raise Refused("model %s class %s: %s restate what its OEM's tables give (one way: only %s beside them)" % (
                name, c, ", ".join(extra), ", ".join(sorted(OVERLAY_KEYS - {"class", "name"}))))
        for e in by[c]:
            if e.get("known") is False:
                continue
            for k in ("refuse", "get_values", "service", "evidence"):
                if k in h:
                    e[k] = h[k]
            for s in h.get("sources", []):
                at = next((a for a in e["attrs"] if a["n"] == s.get("n")), None)
                if at is None:
                    raise Refused("model %s class %s: sources names attribute %s, which its OEM's layout lacks" % (
                        name, c, s.get("n")))
                at["source"] = s.get("source")
            for k in ("src", "note"):
                if k in h:
                    e[k] = h[k]
    out = {k: v for k, v in d.items() if k not in ("oem_tables", "oem_tables_src", "classes")}
    out["known_classes"] = {"v": known, "src": "generated from oem_tables %s (gen_oem_classes.py)" % ref["file"]}
    out["classes"] = sorted(rest + gen, key=lambda e: e["class"])
    sha = gen_oem_classes.load_tables(ref["file"], pr).get("sha256", "")
    if not (isinstance(sha, str) and len(sha) == 64 and all(ch in "0123456789abcdef" for ch in sha)):
        raise Refused("model %s: oem_tables/%s.json names no OEM binary sha256 (its `sha256` member)" % (name, ref["file"]))
    out["_oem_block"] = {"id": ref["file"], "sha256": sha, "label": label or ref["file"],
                         "known_classes": {"v": known}, "classes": sorted(gen, key=lambda e: e["class"])}
    modes = gen_oem_classes.compiled_modes(ref["file"], pr)
    if modes:
        out["_oem_block"]["modes"] = modes
    rules = gen_oem_classes.load_tables(ref["file"], pr).get("identify")
    if rules is not None:
        out["_oem_block"]["identify"] = identify_ok("oem_tables/%s.json" % ref["file"], rules, bool(modes))
    return out


def unread_names(e):
    """
    `known`, no `creatable` / `pm`, a class omcid models at the entry's `layout`) and an attribute omcid's class has at that
    layout, which the model names. That arm stores a `name` only for an attribute it APPENDS (omcid's class lacks it); every
    other attribute keeps omcid's own descriptor, so each reader of a name — omcid_cli.c attr_info (the CLI dump, the ubus
    mib.dump behind the LuCI MIB viewer, the logger's mib.log and `omng mib`) and the profile export (added attributes, classes
    of their own) — shows the model's text, never the table's. Every other entry — a class of its own, `replaces`, `known`
    false (a kept class's restatement included: left whole), a class omcid lacks — keeps every name. set() = none"""
    if not isinstance(e.get("attrs"), list) or e.get("replaces") or any(k in e for k in ("known", "creatable", "pm")):
        return set()
    omcid_model()
    names = _OMCID_NAMES.get((e.get("class"), e.get("layout", 1))) or {}
    return {a["n"] for a in e["attrs"] if isinstance(a, dict) and "name" in a and names.get(a.get("n"))}


def installed_table(t):
    """a table document as the unit gets it: t with every attribute name unread_names() gives left out — the
    same document for the daemon, ~180 KB less on the image"""
    out = []
    for e in t.get("classes", []):
        drop = unread_names(e)
        if drop:
            e = dict(e, attrs=[{k: v for k, v in a.items() if k != "name"} if isinstance(a, dict) and a.get("n") in drop else a
                               for a in e["attrs"]])
        out.append(e)
    return dict(t, classes=out) if "classes" in t else t


def installed(doc):
    """the library as the unit reads it: (the index, [table documents], [compiled rows]). A model built on an OEM's tables
    names the table {id, sha256} and keeps only its own entries; the index lists each table once {id, sha256, label} (two
    models naming one must agree on it), each table its own document {id, sha256, known_classes, classes}; a model
    """
    blocks, mods, rows = {}, [], []
    for d in doc["models"]:
        if "_rows_doc" in d:
            rows.append(d["_rows_doc"])
            d = {k: v for k, v in d.items() if k != "_rows_doc"}
        b = d.get("_oem_block")
        if not b:
            mods.append(d)
            continue
        if b["id"] in blocks and dict(blocks[b["id"]], label=None) != dict(b, label=None):
            raise Refused("oem table %s: two models generate it differently (overlays)" % b["id"])
        if b["id"] in blocks:
            b = blocks[b["id"]]
        if any(o["sha256"] == b["sha256"] and o["id"] != b["id"] for o in blocks.values()):
            raise Refused("oem table %s: another table document names the same OEM binary" % b["id"])
        blocks[b["id"]] = b
        own = [c for c in d["classes"] if c not in b["classes"]]
        e = {k: v for k, v in d.items() if k not in ("_oem_block", "known_classes", "classes")}
        e["oem_tables"] = {"id": b["id"], "sha256": b["sha256"]}
        if own:
            e["classes"] = own
        mods.append(_ordered(e, MODEL_ORDER))
    out = {"format": doc["format"], "devices": doc["devices"], "models": mods, "families": doc["families"]}
    if "fidelity_asks" in doc:
        out["fidelity_asks"] = doc["fidelity_asks"]
    if blocks:
        out["oem_tables"] = [{k: blocks[i][k] for k in ("id", "sha256", "label")} for i in sorted(blocks)]
    return out, [installed_table({k: blocks[i][k] for k in ("id", "sha256", "modes", "identify", "known_classes", "classes")
                                  if k in blocks[i]}) for i in sorted(blocks)], rows


TABLE_DIR = "oem_tables"
DOC_DIRS = (TABLE_DIR, ROWS_DIR)   # the documents beside the index, each directory written whole by --out


def installed_files(doc):
    """
    mib_rows/<model id>.json"""
    index, tabs, rows = installed(doc)
    out = {"personas.json": text(index)}
    for t in tabs:
        out["%s/%s.json" % (TABLE_DIR, t["sha256"])] = text(t)
    for r in rows:
        out["%s/%s.json" % (ROWS_DIR, r["id"])] = text(r)
    return out


def views(doc):
    """the HOST TOOLS' view of a format-4 library (merge()'s, installed()'s or a unit's): one dict per device — its entry's
    members and its model's (the model's `id` and the entry's `model` dropped), the model's family by name. A view, never
    written: the unit reads the entry and the model apart"""
    mods = {m.get("id"): m for m in doc.get("models", [])}
    out = []
    for e in doc.get("devices", []):
        v = {k: x for k, x in e.items() if k != "model"}
        v.update({k: x for k, x in (mods.get(e.get("model")) or {}).items() if k != "id"})
        out.append(v)
    return out


def split_view(v):
    """views()'s inverse for ONE device dict: (its entry, its model) — the entry its own keys (DEVICE_KEYS) naming the model,
    the model every other member under the device's name as its id"""
    e = {k: x for k, x in v.items() if k in DEVICE_KEYS + ("fidelity",)}
    m = {k: x for k, x in v.items() if k not in DEVICE_KEYS + ("fidelity",) and k != "id"}
    e["model"] = v["name"]
    return e, dict({"id": v["name"]}, **m)


def device_views(pr=HERE):
    """the devices of devices.d as the library holds them (each with its model laid in; no table expanded) — the label devices'
    writer's view of the boxes a device already is"""
    devs, models, _, eg = source(pr, labels=False)
    engines = {e["name"]: e for e in eg}
    out = []
    for d in devs:
        e, m = lower_device(d, models[d["model"]], engines, "model %s" % d["model"], pr)
        out += views({"devices": [e], "models": [m]})
    return out


def _shape_of(mod, pr):
    """a compiled model's statements an OLT can tell apart: everything but its id, its provenance texts, the version cells and
    the table document's file (its members instead: _tables_core)"""
    import gen_oem_classes

    def strip(x):
        if isinstance(x, dict):
            return {k: strip(v) for k, v in x.items() if not is_text(k)}
        if isinstance(x, list):
            return [strip(v) for v in x]
        return x
    s = strip({k: v for k, v in mod.items() if k not in ("id", "oem_tables", "_rows_doc")})
    if isinstance(s.get("cells"), dict):
        s["cells"] = {k: v for k, v in s["cells"].items() if k not in VERSION_CELLS}
    elif isinstance(s.get("cells"), list):
        s["cells"] = [c for c in s["cells"] if not (isinstance(c, dict) and c.get("id") in VERSION_CELLS)]
    t = (mod.get("oem_tables") or {}).get("file")
    try:
        s["_tables"] = _tables_core(gen_oem_classes.load_tables(t, pr)) if t else None
    except gen_oem_classes.Bad:
        s["_tables"] = t
    rd = mod.get("_rows_doc")
    s["_rows"] = strip({k: v for k, v in rd.items() if k not in ("id",)}) if isinstance(rd, dict) else None
    return json.dumps(s, sort_keys=True, ensure_ascii=False)


def builds_dup_ok(entries, mods, pr=HERE):
    """
    in the version cells — a version-only build is listed in the base's mib.builds"""
    by = {m["id"]: m for m in mods}
    dev = {d["name"]: d for d in entries}
    for e in entries:
        seen = {}
        for x in e.get("builds") or []:
            mid = (dev.get(x["name"]) or {}).get("model")
            if mid not in by:
                continue
            k = _shape_of(by[mid], pr)
            if k in seen:
                raise Refused("device %s: builds %s and %s compile to the same statements but for the version cells — a "
                              "version-only build is listed in the base's mib.builds, never a model of its own (iii)" % (
                                  e["name"], seen[k], x["build"]))
            seen[k] = x["build"]


def merge(pr=HERE):
    """the library with its provenance: {"format": 4, "devices": [entries], "models", "families"} — every model ITS OWN
    """
    devs, models, labels, eg = source(pr)
    engines = {e["name"]: e for e in eg}
    table_versions_ok(models.values(), pr)
    tpls = table_templates(models.values(), pr)
    entries, mods = [], []
    for d in devs:
        src = models[d["model"]]
        e, m = lower_device(d, src, engines, "model %s" % d["model"], pr, tpls)
        entries.append(e)
        mods.append(oem_expand(m, d.get("label"), pr, tpls.get((src.get("tables") or {}).get("document")), stated_omcc(src)))
    for d in labels:
        e, m = lower_label(d, engines, "label device %s" % d["name"])
        entries.append(e)
        mods.append(m)
    ids = [m["id"] for m in mods]
    if len(set(ids)) != len(ids):
        raise Refused("two models with the id %s" % next(i for i in ids if ids.count(i) > 1))
    out = {"format": FORMAT, "devices": entries, "models": mods, "families": [lower_engine(e) for e in eg]}
    builds_dup_ok(entries, mods, pr)
    fid = fidelity_of(pr)
    if fid is not None:
        names = {e["name"] for e in entries}
        stale = sorted(set(fid["devices"]) - names)
        if stale:
            raise Refused("fidelity.json names device(s) the library does not hold: %s" % ", ".join(stale))
        for e in entries:
            if e["name"] in fid["devices"]:
                e["fidelity"] = fid["devices"][e["name"]]
        out["fidelity_asks"] = fid["asks"]
    loader_texts_check(out, pr)
    return out


# THE FIDELITY RECORD of a source tree is its fidelity.json, beside the tree's other sources. EVERY source tree states it: the
# record, or {"format": 1, "none": "<why>"} for a tree that carries no grades (the synthetic test trees, a scratch tree of one
# model). A tree holding neither is REFUSED, naming the file: a library compiled without its grades never passes for the shipped
# one. The record's members the compiler leaves out (FID_DEV_LEFT / FID_ASK_LEFT) are maintainer's notes in it (members whose key ends in @), so the
# published record is the one the compiler reads, notes removed
FIDELITY = "fidelity.json"
FID_LINES = ("none", "runs", "matched")
FID_SOURCES = ("recording", "firmware", "display", "text", "identity")
FID_WHERE = ("original", "module")
FID_UA_MAX, FID_ASKS_MAX, FID_CMDS_MAX = 40, 3, 8   # (omcid_persona.h OMCID_FID_UA_MAX / _ASKS_MAX / _CMDS_MAX)
FID_FAMILY_MAX, FID_TABLE_MAX = 48, 64   # (omcid_library.c fid_asks_of: an ask's family text, the asks a library holds)
# the member of the FOURTH count that is "the unit's own or live" (its record names it) -> the compact key `p`. None = the file
# states none yet: the entry carries no `p` and the documents show null
FID_P_MEMBER = "unit_own"
FID_DEV_COMPILED = ("grade", "line", "source", "known", "inferred", "unknown", "zero_bytes", "unknown_attrs", "asks")
FID_DEV_LEFT = ("fixed_bytes", "fixed_equal", "fixed_differs", "fixed_differs_attrs", "line_sessions", "line_why")
FID_ASK_COMPILED = ("where", "family", "cmds", "doc", "private")
FID_ASK_LEFT = ("settles",)
_FID_ATTR = re.compile(r"^[1-9][0-9]{0,4}\.([1-9][0-9]?|[a-z][a-z_]{0,10})$")


def _fid_attr_ok(x):
    """
    CLASS.ATTR (a class 1-65535, an attribute 1-16), or CLASS.WORD for a value that is no one attribute (`262.in_use`: which
    T-CONTs the upload shows in use)"""
    if not isinstance(x, str) or not _FID_ATTR.match(x):
        return False
    c, a = x.split(".")
    return int(c) <= 65535 and (not a.isdigit() or int(a) <= 16)
_FID_ID = re.compile(r"^[a-z0-9][a-z0-9_.-]{0,31}$")


def fidelity_path(pr=HERE):
    return os.path.join(pr, FIDELITY)


def _fid_members(w, o, compiled, left):
    """the public members of record object o (w names it), its maintainer's notes accounted: a note of a member FID_*_LEFT names, never
    such a member written public; any other member refused by name"""
    pub = {k for k in o if not k.endswith("@")}
    notes = {k[:-1] for k in o if k.endswith("@")}
    leak = sorted(pub & set(left))
    if leak:
        raise Refused("%s: member(s) %s are left out of the library and private: written as notes (%s)" % (
            w, ", ".join(leak), ", ".join(k + "@" for k in leak)))
    extra = sorted((pub - set(compiled)) | {k + "@" for k in notes - set(left)})
    if extra:
        raise Refused("%s: member(s) %s neither compiled nor knowingly left (lib_dist.py FID_* / FID_P_MEMBER)" % (
            w, ", ".join(extra)))
    return {k: o[k] for k in o if k in pub}


def fidelity_of(pr=HERE):
    """the fidelity record of source tree pr, checked and compacted -> {"devices": {name: entry}, "asks": {id: ask}}, or None (the
    tree states it carries none). Refused on the first rule it breaks, and when the tree holds no record"""
    path = fidelity_path(pr)
    if not os.path.isfile(path):
        raise Refused("%s: no fidelity record — a source tree states its models' evidence grades there, or that it carries none "
                      "({\"format\": 1, \"none\": \"why\"})" % path)
    try:
        doc = json.load(open(path, encoding="utf-8"))
    except ValueError as e:
        raise Refused("fidelity.json: not JSON (%s)" % e)
    if isinstance(doc, dict) and set(doc) == {"format", "none"} and doc["format"] == 1 and isinstance(doc["none"], str) and \
            doc["none"].strip():
        return None
    if not isinstance(doc, dict) or doc.get("format") != 1 or not isinstance(doc.get("devices"), dict) or \
            not isinstance(doc.get("asks"), dict):
        raise Refused("fidelity.json: {format: 1, devices: {...}, asks: {...}}, or {format: 1, none: WHY}")
    asks = {}
    for aid, a in sorted(doc["asks"].items()):
        w = "fidelity.json ask %s" % aid
        if not _FID_ID.match(aid) or not isinstance(a, dict):
            raise Refused("%s: an ask id is [a-z0-9_.-], 1-32 characters, its entry an object" % w)
        a = _fid_members(w, a, FID_ASK_COMPILED, FID_ASK_LEFT)
        cmds = a.get("cmds")
        if a.get("where") not in FID_WHERE or not isinstance(a.get("family"), str) or not a["family"] or \
                len(a["family"].encode("utf-8")) > FID_FAMILY_MAX or \
                not isinstance(cmds, list) or not 1 <= len(cmds) <= FID_CMDS_MAX or \
                not all(isinstance(c, str) and c and len(c) <= 200 for c in cmds) or \
                not isinstance(a.get("doc"), str) or not _FID_ID.match(a["doc"]):
            raise Refused("%s: where original|module, family (1-%d bytes), cmds [1-%d texts of at most 200], doc a slug" % (
                w, FID_FAMILY_MAX, FID_CMDS_MAX))
        if not isinstance(a.get("private", False), bool):
            raise Refused("%s: private is true | false" % w)
        # (private: the ask's output carries the unit's serial or a credential — handed over as a FILE, never pasted: the pages)
        asks[aid] = {"where": a["where"], "family": a["family"], "cmds": list(cmds), "doc": a["doc"],
                     "private": a.get("private", False)}
    devs = {}
    for name, d in sorted(doc["devices"].items()):
        w = "fidelity.json device %s" % name
        if not isinstance(d, dict):
            raise Refused("%s: an object" % w)
        d = _fid_members(w, d, FID_DEV_COMPILED + ((FID_P_MEMBER,) if FID_P_MEMBER else ()), FID_DEV_LEFT)
        nums = [d.get(k) for k in ("known", "inferred", "unknown", "zero_bytes")]
        pv = d.get(FID_P_MEMBER) if FID_P_MEMBER else None
        if pv is not None and (not isinstance(pv, int) or isinstance(pv, bool) or not 0 <= pv <= 65535):
            raise Refused("%s: %s (the unit's own or live count) is 0-65535" % (w, FID_P_MEMBER))
        if d.get("grade") not in (1, 2, 3) or d.get("line") not in FID_LINES or d.get("source") not in FID_SOURCES or \
                not all(isinstance(n, int) and not isinstance(n, bool) and 0 <= n <= 65535 for n in nums):
            raise Refused("%s: grade 1-3, line %s, source %s, known / inferred / unknown / zero_bytes 0-65535" % (
                w, "|".join(FID_LINES), "|".join(FID_SOURCES)))
        ua, ak = d.get("unknown_attrs", []), d.get("asks", [])
        if not isinstance(ua, list) or len(ua) > FID_UA_MAX or not all(_fid_attr_ok(x) for x in ua) or \
                len(set(ua)) != len(ua):
            raise Refused("%s: unknown_attrs is at most %d distinct CLASS.ATTR or CLASS.WORD (a class 1-65535, an attribute "
                          "1-16, a word of a-z and _ up to 11)" % (w, FID_UA_MAX))
        if not isinstance(ak, list) or len(ak) > FID_ASKS_MAX or len(set(ak)) != len(ak) or not all(x in asks for x in ak):
            raise Refused("%s: asks is at most %d distinct ids of the asks table" % (w, FID_ASKS_MAX))
        devs[name] = {"g": d["grade"], "l": d["line"], "s": d["source"], "k": nums[0], "i": nums[1], "u": nums[2]}
        if pv is not None:
            devs[name]["p"] = pv
        devs[name].update({"z": nums[3], "ua": list(ua), "asks": list(ak)})
    used = {x for v in devs.values() for x in v["asks"]}
    if len(used) > FID_TABLE_MAX:
        raise Refused("fidelity.json: the devices name %d asks; a library holds at most %d" % (len(used), FID_TABLE_MAX))
    return {"devices": devs, "asks": {k: v for k, v in asks.items() if k in used}}


def fidelity_missing(doc):
    """the device names of a merged library that carry no fidelity entry (where the library holds a fidelity table)"""
    return sorted(e["name"] for e in doc.get("devices", []) if "fidelity" not in e)


def dist(x):
    """x without a provenance text at any depth"""
    if isinstance(x, dict):
        return {k: dist(v) for k, v in x.items() if not is_text(k)}
    if isinstance(x, list):
        return [dist(v) for v in x]
    return x


def text(doc):
    return json.dumps(dist(doc), ensure_ascii=False, separators=(",", ":")) + "\n"


def main(argv):
    if argv[:1] in (["-h"], ["--help"]):
        print(__doc__.strip())
        return 0
    pr = HERE
    if argv[:1] == ["--source"] and len(argv) >= 2:   # another source tree (the synthetic library of test/)
        pr, argv = os.path.abspath(argv[1]), argv[2:]
        if not os.path.isfile(os.path.join(pr, "engines.json")):
            print("lib_dist: --source %s holds no engines.json (not a library source)" % pr, file=sys.stderr)
            return 2
    try:
        if argv[:1] == ["--view"] and len(argv) == 2:
            for d in views(merge(pr)):
                if d.get("name") == argv[1]:
                    print(json.dumps({k: v for k, v in d.items() if k not in ("_oem_block", "_rows_doc")}, indent=1,
                                     ensure_ascii=False))
                    return 0
            print("lib_dist: no device named %s" % argv[1], file=sys.stderr)
            return 1
        if argv[:1] in (["--out"], ["--check"]) and len(argv) == 2:
            md = merge(pr)
            if argv[0] == "--out":
                miss = fidelity_missing(md)
                print("lib_dist: fidelity: %s" % (
                    "the source states it carries none (%s): no device carries an entry" % os.path.relpath(fidelity_path(pr))
                    if "fidelity_asks" not in md else
                    "every device carries an entry" if not miss else
                    "%d device(s) without an entry: %s" % (len(miss), ", ".join(miss))), file=sys.stderr)
            files = installed_files(md)
            want = {os.path.join(os.path.dirname(argv[1]), k) if k != "personas.json" else argv[1]: v for k, v in files.items()}
            have = set()
            for sub in DOC_DIRS:
                tdir = os.path.join(os.path.dirname(argv[1]), sub)
                have |= {os.path.join(tdir, f) for f in (os.listdir(tdir) if os.path.isdir(tdir) else []) if f.endswith(".json")}
            if argv[0] == "--out":
                for sub in DOC_DIRS:
                    os.makedirs(os.path.join(os.path.dirname(argv[1]), sub), exist_ok=True)
                for f in have - set(want):
                    os.unlink(f)   # (a document no device names any more: the package installs each directory whole)
                for f, t in want.items():
                    try:
                        if open(f, encoding="utf-8").read() == t:
                            continue
                    except OSError:
                        pass
                    os.makedirs(os.path.dirname(f) or ".", exist_ok=True)
                    tmp = f + ".tmp"
                    with open(tmp, "w", encoding="utf-8") as fh:
                        fh.write(t)
                    os.replace(tmp, f)   # a reader sees the old document or the new one, never half of one
                return 0
            for f in sorted(have - set(want)):
                print("lib_dist --check: FAIL %s is a document no device names (stale: make library)" % f)
                return 1
            for sub in DOC_DIRS:
                if not os.path.isdir(os.path.join(os.path.dirname(argv[1]), sub)):
                    print("lib_dist --check: FAIL no %s/ beside %s — the package copies every document directory whole, an "
                          "empty one included (stale: make library)" % (sub, argv[1]))
                    return 1
            for f, t in want.items():
                try:
                    got = open(f, encoding="utf-8").read()
                except OSError as e:
                    print("lib_dist --check: FAIL %s: %s (make library)" % (f, e))
                    return 1
                if got != t:
                    print("lib_dist --check: FAIL %s is not what the source gives (stale: make library)" % f)
                    return 1
            nrows = sum(1 for k in files if k.startswith(ROWS_DIR + "/"))
            print("lib_dist --check: %s and %d table document(s)%s = the source" % (
                argv[1], len(want) - 1 - nrows, " and %d compiled rows document(s)" % nrows if nrows else ""))
            return 0
    except Refused as e:
        print("lib_dist: REFUSED — %s" % e)
        return 1
    except vendor_mibs.NotSupplied as e:
        print("lib_dist: %s" % e, file=sys.stderr)
        return 2
    print("lib_dist: usage error (see --help)", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
