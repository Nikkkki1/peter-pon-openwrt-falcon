#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mib_rows.py — the ONE row shape of a firmware decode's instance set: the first check of
lib_dist.py (which imports it plainly, from this directory), the shape every decode front end writes, and the shape of the
hand-written row documents. It lives beside ident_cells.py, whose coordinates it reads, and lib_dist.py, whose first check it
is: the package's build copies omci-utils-ng alone, so a model with rows compiles there too. A library with ONE command line,
its own selftest:

    mib_rows.py --selftest     the shape's own clauses (a good document holds; each old-shape token and each broken rule is
                               refused); rc 0 all hold · 1 a clause fails · 2 usage.

A decode writes TWO documents, never one mixing both:
  the ROW document  (format mib-rows-1)      {"format", "model", "oem", "image", "binary", "sha256"[, "image_sha256"], "mib": MIB}
                    MIB is exactly what a model's `mib` member holds under the ruling — a landing pastes it. It is THE shape of
                    every model's `mib` but `{"not_decoded": WORDS}` alone (lib_dist.mib_form: a model that knows nothing), a
                    TEXT alone included (one shape, on a text as on rows):
                      file          a text of persona/ (its lines), and / or
                      classes       [ROW…]; a class stated in both is refused (the landing checks `file`, this library cannot)
                                    — but a T-CONT / queue / scheduler row (ENGINE_VALUED) beside the text's own lines of its
                                    class (the rows are what the OLT is SHOWN, the text what the module RUNS)
                      not_created   [{class, when, address}]   decoded: the stock ONT makes none under this configuration, or never
                      not_decoded   [class…]
                      values_not_decoded  WORDS: the decode did not read the objects whole (what it read; what settles the
                                    rest) — then a row states exactly what its decode READ, a zero included, and an attribute
                                    it states nothing of is NOT DECODED, never zero. Only beside `classes`
                      configuration {INPUT: {"v" | "not_known", "kind", "src"}}   every input the decode names; kind ∈ KINDS
                                    (EVIDENCE: nothing on the unit reads it, no row holds a condition on an input). EXACTLY ONE of
                                    `v` (the value read) and `not_known` (WORDS, not empty: what the decode knows of an input it
                                    BOUNDS without reading it, and what settles it — the G-010G-R's EepHwFunctionMajor, known only
                                    as "not 0xa9"): the cells' own state, never words inside `v`
                      builds        [build…]  every build whose decode gives this very document
                      evidence      model | provisional        (a row's default)
                      modes         {MODE: {"not_known": WORDS[, "src"]}}   a mode of the model's own list whose MIB the decode
                                    did NOT read: what the model states naming no mode loads in it as it is, and the owner is
                                    told — compiled to `mib_not_known`
                      upload        [PLAN…]   THE UPLOAD PLAN: the OEM's MIB upload record list, per
                                    mode — only beside rows (it is compiled into the rows document). PLAN = {"records": [REC…],
                                    "src": WORDS[, "modes": [NAME…]][, "evidence": model | provisional]}: at most one plan holds
                                    in a mode (no `modes` = every mode); `evidence` defaults to mib.evidence. REC = {"class",
                                    "id", "mask": 4 lowercase hex digits} in the OEM's order, each one upload-next record, plus
                                    at most one of "upload_values": {ATTR: hex} (a cell the OEM uploads with another value
                                    than it answers to a Get — ATTR a bit of the mask) and "raw": {"bytes": hex (0-26 bytes),
                                    "sources": one letter a byte, c = a constant of the code, u = per unit, n = not held,
                                    r = recorded: the OEM ONT's own upload} (a record of a class no layout in force lays
                                    out: its bytes as stated; a `u` or `n` byte is a VALUE UNKNOWN, counted at the compile). The FACTS (a mask in the layout in force, the sizes,
                                    the instance stated, a value unknown only where no identity alone applies it) are
                                    lib_dist.py's (upload_compile)
                      src           where the document comes from
                    THE MODEL HAS ROWS (has_rows) iff it states `classes`, `not_created` or `not_decoded` — exactly the members
                    the compiled rows document carries; an empty one is refused (it states nothing). WITH rows: `configuration`,
                    `builds` and `evidence` are required. WITHOUT (a text alone): `configuration` and `builds` TOGETHER or not at
                    all — they say what the MODEL is (one build under one named configuration), not what its rows are —; and
                    `evidence` / `values_not_decoded`, which speak of rows, are refused (a text is graded by its entry). NO
                    STATEMENT NAMES A MODE STATED NOT KNOWN: a row's `modes` / `not_uploaded_in` naming a key of `mib.modes` is
                    refused (the text's `[mode …]` headers are lib_dist.py's: this library cannot read the text).
                    ROW = {"class", "ids": [n…] | "parent", "parents": [{"class"[, "except_ids"]}…], "modes", "values" {ATTR: hex},
                           "values_by_id" {ID: {ATTR: hex}}, "get_values" {ATTR: hex}, "get_values_by_id" {ID: {ATTR: hex}},
                           "get_own" [attr…], "per_unit" {ATTR: WORDS}, "not_uploaded": true | [id…], "not_uploaded_in", "evidence", "routine",
                           "address", "rule", "src"}
                    Nothing else is a member. ATTR and ID are decimal strings; a value is lowercase hex of whole bytes.
                    `get_values` / `get_values_by_id`: what the OEM ANSWERS A GET where it is not what it uploads
                    (`values` / `values_by_id`: both, the upload and the Get); an attribute stated only there is uploaded
                    as it too (one stated, the other follows). `get_own` [attr…] (ascending): a Get answers the module's
                    own value there whatever the row uploads (an OEM that uploads a stored value and answers a Get from a
                    live read — the Realtek trio's 263.1). Only on a list row of a class whose instance the MODULE
                    holds (a class decoded in its ids alone, the UNI 11 / VEIP 329, the ANI-G 263 — of a model without a text only
                    at an attribute the OLT cannot write): lib_dist.py refuses it elsewhere.
                    A ROW NAMES NO CELL COORDINATE: `values`, `values_by_id` and `per_unit`
                    hold no attribute at a coordinate of ident_cells.COORDS (256.1 / .2 / .4, 257.1 / .2 / .3, 7.I.1-6 — read
                    from that module, never a list of this one's): the cell is the one carrier. split_cells() moves such
                    members out of a row (move_cells() out of a decode's rows) as cells in ident_cells' form, for the
                    decode's EVIDENCE document (`cells`).
  the EVIDENCE document (format mib-evidence-1)  {"format", "model", …}: everything the decode carries beside the members
                    (objects, record counts, masks, the uploaded ids, call sites, the configuration's sources in full, the upload
                    walk, the pointer check, the engine-owned classes' OEM values, the words of a not-decoded class, the
                    `cells` {COORD: CELL} the decode hands in beside its rows). Free form.

The private spellings of the first form (mib-classes-1) are REFUSED by check() — each by name, so an old document fails loudly:
`"ids": "uni"` (→ "parent" of 11 / 329), `per_id` (→ values_by_id), `runtime` / `run_time` (→ per_unit), `uploaded` (→ its
complement `not_uploaded`), `requests_unknown` (not written: the class tables state it, per mode), and the evidence keys
`object`, `records`, `masks`, `sites`, `calls`, `count`, `grade`, `handler`, `call`, `words`, `not_decoded_why`.

ENGINE_OWNED (the ruling's table: T-CONT 262, priority queue 277, traffic scheduler 278, PPTP Ethernet UNI 11, VEIP 329, the
PPTP LCT UNI 83 — the module's management port, made by the module's own code beside its UNI —, the self-description
287 / 288 / 289): a row of one of these keeps the stock ONT's ids (and what it withholds of them) and carries no
`values` / `values_by_id` here — the decodes put the OEM's values of those classes in the evidence document (the loader never
makes such a row; a value in it would read as one to apply). THE ONE TABLE of them is the daemon's
(src/omcid/omcid_persona.c ENGINE_OWNED, beside the closure); this tuple is checked equal to it by the library's tests.
SHOWN_OVER_OWNED: of those, the PPTP Ethernet UNI 11 and the VEIP 329 — and the UNI-G 264 beside them,
which the module's template makes with its UNI and whose validation refuses the OEMs' config option status (0x000e beyond
the module's mask 0x7000) — a row of one may state the stock ONT's values: SHOWN values (lib_dist.py rows_compile: compiled as the
row's id_common / id_values, never on its line — the module's instance runs its own bytes; omcid_present.c lays them over the
answer at the OMCI boundary).
ENGINE_VALUED: of those, the T-CONT 262, priority queue 277 and traffic scheduler 278 — a row of one
STATES the stock ONT's values (`values` / `values_by_id`: what the OLT reads of the OEM's QoS entities — 277 attributes 6 / 7
and 278 attributes 1 / 2 say how they hang together; the queue option, sizes, weight, policy, mode), and its ids stay the
engine's index as before. Compiled into the row's lines like any list row's (lib_dist.py); the module's build skips an
engine-owned class's lines, so nothing on the unit reads the values yet.
MODULE_MADE: the classes the module's own code makes beside a parent — ME 46 beside 45
(omcid_me_bridge.c), 79 / 48 / 49 / 50 beside 47 and 303 / 304 beside 302 (omcid_me_misc.c) — src/omcid/omcid_persona.c
MODULE_MADE, checked equal the same way. Neither is ever the model's own class (no `replaces`, no class for the MIB alone): a row
of one keeps the module's class and its layout (lib_dist.template_of), and a `parent` row of a MODULE_MADE class states a value
only at an attribute the OLT cannot write (lib_dist.olt_writes: the class tables' fact, beyond this document).
HANDLED (a class the module's own code makes or drives is never given a layout by a model): every
class a handler group of the daemon registers (src/omcid/omcid_me_*.c, OMCID_GROUP: omcid_groups.c omci_me_class_find) — read
from the daemon's source by the library's tests and checked equal to this tuple. keeps(c) is THE
ONE PREDICATE "the module keeps the class" — engine-owned, module-made or a handler group's —, the compiler's reading of the
daemon's omcid_module_keeps (omcid_persona.c: keeps_driven, the build's validator omcid_library_check_tables and the loader's
known-false entry read it): such a class is never the model's own (no `replaces`, no layout for the MIB alone, no model entry
with `attrs`); its table entry is the restatement in every mode, a row's value there is laid on the module's layout.
THE INSTANCES THE MODULE'S OWN CODE NEEDS: a model
WITH ROWS gives — in every mode of its list — each instance the module's own code addresses by a constant: BY A LINE OF ITS TEXT
where it has one (the text's alone: rows can be set aside or held, a text cannot — a row giving one beside a text is refused),
else by list rows naming the id or by leaving the class to the module (the module's template); lib_dist.mandatory_missing
refuses the model by name otherwise. DERIVED FROM THE MODULE'S CODE, never G.988's list of mandatory entities (a model states
what the STOCK ONT holds:
a row set without the addressee of the MIB upload is a decode that did not read it). TWO SOURCES, ONE HOME — mandatory(), the one
function the compiler reads:
  MANDATORY        THE ENGINE'S — (class, instance, name), each with the site that dereferences it (also its comment below):
                   ONU data 2 #0 — the MIB upload, upload-next, MIB reset and get-all-alarms are addressed to it (the dispatcher's
                   build of synth_rows_cfg2), and its attribute 1 is the data sync counter (omcid_mib.c mib_data_sync_set, the
                   build's read of the template's "2 0" line); ONU-G 256 #0 — every GEM port network CTP's Create and Set is
                   answered a processing error without it, so the line gets no service (omcid_me_datapath.c
                   omcid_gemctp_validate: its traffic management option), and the module's own traffic management option reads
                   0 (omcid_api_qos.c omcid_traffic_management_opt). A lookup with a fallback is no member (ONU2-G 257 #0 in
                   omcid_api_qos.c omci_api_priority_scale_get: the GEM block length without it).
  cell_instances() THE CELLS' — the instance of every coordinate of ident_cells.CORE (CLASS.ATTRIBUTE: the class's one instance,
                   0; CLASS.INSTANCE.ATTRIBUTE: that instance), COMPUTED from that tuple and listed nowhere else: every model
                   states those cells (lib_dist._model_ok) and the cell loop presents them on that instance, so a MIB without it
                   is a model stating a cell it never presents.

MODES: check(doc, modes=[NAME…]) — the model's own mode list (its table document's `modes`) — also checks
every row's `modes` and `not_uploaded_in` and `mib.modes`' names against it (a non-empty list of its names; `not_uploaded_in`
within the row's own modes) and that, in each mode, an id is given by ONE row of the class across rows of DIFFERENT mode lists
(a class whose rows hold in several modes); modes=[] = the model HAS no modes: a row
or `mib.modes` naming one is refused. Without `modes` (None) none of the names is checked (the front ends' own call).

LIMITS: check() reads the document alone — it cannot see a `file` text's classes (so "a class in both" is the landing's check), a
table document's attribute sizes (a value's width is not checked against the class) or whether a decode's `per_unit` words are
right. It checks the shape, never the facts. The two checks that need a table document — a `model` row's uploaded attributes
under `values_not_decoded`, a row's class having a layout — are lib_dist.py's. The cell coordinates are those of the
ident_cells.py beside this file: a tree whose COORDS lacks one does not refuse it.
"""
import importlib.util
import json
import os
import re

FORMAT = 'mib-rows-1'
EVIDENCE_FORMAT = 'mib-evidence-1'
HEAD = ('format', 'model', 'oem', 'image', 'binary', 'sha256', 'image_sha256', 'mib')
MIB_MEMBERS = ('file', 'classes', 'not_created', 'not_decoded', 'values_not_decoded', 'configuration', 'builds', 'evidence',
               'modes', 'upload', 'src')
PLAN_MEMBERS = ('records', 'src', 'modes', 'evidence')
REC_MEMBERS = ('class', 'id', 'mask', 'upload_values', 'raw')
RECORD_VALUES = 26                 # the values of one baseline upload-next record (omcid.h OMCID_MIB_COPY_VALUES)
RAW_SOURCES = 'cunr'               # a raw byte's source: a constant of the code / per unit / not held / RECORDED
_MASK = re.compile(r'^[0-9a-f]{4}$')
ROWS = ('classes', 'not_created', 'not_decoded')   # what the compiled rows document carries: has_rows()
ROW_MEMBERS = ('class', 'ids', 'parents', 'modes', 'values', 'values_by_id', 'get_values', 'get_values_by_id', 'get_own', 'per_unit',
               'default_alloc_ids', 'unassigned_alloc_id', 'not_uploaded', 'not_uploaded_in', 'evidence', 'routine', 'address', 'rule', 'src')
SHOWN_OVER_OWNED = (11, 263, 264, 329)
NOT_CREATED_MEMBERS = ('class', 'when', 'address')
KINDS = ('product', 'operator', 'unit', 'assumed', 'module')
EVIDENCE = ('model', 'provisional')
ENGINE_OWNED = (11, 83, 262, 277, 278, 287, 288, 289, 329)
ENGINE_VALUED = (262, 277, 278)
MODULE_MADE = (46, 48, 49, 50, 79, 303, 304)
HANDLED = (2, 5, 6, 7, 11, 24, 45, 46, 47, 48, 49, 50, 51, 52, 53, 78, 79, 83, 84, 89, 130, 131, 133, 134, 135, 136, 137, 157,
           158, 171, 256, 257, 262, 263, 264, 266, 267, 268, 272, 273, 274, 276, 277, 278, 280, 281, 287, 288, 289, 290, 296, 298,
           301, 302, 303, 304, 305, 309, 310, 311, 312, 321, 322, 329, 334, 336, 341, 343, 347, 349, 425, 441, 65282, 65528,
           65530, 65531)


def keeps(c):
    """the module keeps class c (the docstring's HANDLED): engine-owned, module-made, or a handler group's"""
    return c in ENGINE_OWNED or c in MODULE_MADE or c in HANDLED


PLUGIN_TYPES = (22, 23, 24, 47, 48, 243, 244, 245, 246, 247, 248, 249, 32, 35, 37)
PLUGIN_ATTRS = {(5, 1): True, (5, 2): True, (6, 1): False}   # (class, attribute): 0 taken too (an empty slot)
# THE ENGINE'S, each with its site (the docstring's paragraph): ONU data — omcid_mib.c, the upload / upload-next / MIB reset /
# get-all-alarms' addressee and mib_data_sync_set; ONU-G — omcid_me_datapath.c omcid_gemctp_validate (a GEM port CTP refused
# without it), omcid_api_qos.c omcid_traffic_management_opt
MANDATORY = ((2, 0, "ONU data"), (256, 0, "ONU-G"))
OLD_TOKENS = {
    'per_id': 'values_by_id', 'runtime': 'per_unit', 'run_time': 'per_unit', 'uploaded': 'not_uploaded (its complement)',
    'object': 'the evidence document', 'records': 'the evidence document', 'masks': 'the evidence document',
    'sites': 'the evidence document', 'calls': 'the evidence document', 'count': 'the evidence document',
    'grade': 'the evidence document', 'handler': 'the evidence document', 'call': 'the evidence document',
    'words': 'the evidence document', 'not_decoded_why': 'the evidence document', 'uni_ids_under_the_model': 'ids',
    'requests_unknown': 'not written — the class tables state it',
}
_HEX = re.compile(r'^(?:[0-9a-f]{2})+$')
_IC = []


def ident_cells():
    """the ident_cells module beside this file (omci-utils-ng/src/presets/ident_cells.py), loaded once by its path"""
    if not _IC:
        p = os.path.join(os.path.dirname(os.path.realpath(__file__)), 'ident_cells.py')
        if not os.path.isfile(p):
            raise ImportError('mib_rows: no %s — the cell coordinates are read from the ident_cells.py beside this file' % p)
        spec = importlib.util.spec_from_file_location('ident_cells', p)
        m = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(m)
        _IC.append(m)
    return _IC[0]


def cell_instances():
    """THE CELLS' instances: {(class, instance): [coordinate…]} of ident_cells.CORE, in CORE's
    order — CLASS.ATTRIBUTE names the class's one instance (0), CLASS.INSTANCE.ATTRIBUTE that instance"""
    out = {}
    for k in ident_cells().CORE:
        p = [int(x) for x in k.split('.')]
        out.setdefault((p[0], p[1] if len(p) == 3 else 0), []).append(k)
    return out


def mandatory():
    """THE INSTANCES THE MODULE'S OWN CODE NEEDS — the one list lib_dist.mandatory_missing reads: [(class, instance, what, why)],
    MANDATORY's (the engine's) in its order, then each instance of cell_instances() MANDATORY does not hold (the cells')"""
    out = [(c, i, '%s instance %d (ME %d)' % (n, i, c), 'the module\'s own code addresses it by a constant (mib_rows.MANDATORY)')
           for c, i, n in MANDATORY]
    for (c, i), ks in cell_instances().items():
        if not any((c, i) == (x[0], x[1]) for x in out):
            out.append((c, i, 'instance %d of ME %d' % (i, c), 'every model states the cell%s %s there (ident_cells.CORE) and the '
                        'cell loop presents %s on that instance' % ('s' if len(ks) > 1 else '', ', '.join(ks),
                                                                    'them' if len(ks) > 1 else 'it')))
    return out


def cell_coords(c, ids, attr):
    """the cell coordinates (ident_cells.COORDS) attribute ATTR of class C names on ids IDS ([id…], or 'parent' = any id)"""
    out = []
    for k in ident_cells().COORDS:
        p = k.split('.')
        if not (isinstance(c, int) and int(p[0]) == c and p[-1] == str(attr)):
            continue
        if len(p) == 2 or ids == 'parent' or (isinstance(ids, list) and int(p[1]) in ids):
            out.append(k)
    return sorted(out)


def split_cells(r, src):
    """(a copy of row R without its members at a cell coordinate, {COORD: CELL}) — each moved attribute as a cell in
    ident_cells' form ({"text"} / {"hex"} / {"v"} from a value, {"per_unit"} from a per_unit) with `src`; ValueError when a
    value is not one ident_cells.value() takes (a STOP: never stored in another form)"""
    ic = ident_cells()
    r = json.loads(json.dumps(r))
    cells = {}

    def put(coord, cell):
        cell = dict(cell, src=src)
        try:
            ic.value(coord, cell)
        except ic.Bad as e:
            raise ValueError('class %s: %s' % (r.get('class'), e))
        if coord in cells and cells[coord] != cell:
            raise ValueError('%s: two different cells' % coord)
        cells[coord] = cell

    def of_hex(coord, h):
        kind = ic.COORDS[coord][0]
        b = bytes.fromhex(h)
        if kind in ('num', 'flag'):
            return {'v': int.from_bytes(b, 'big')}
        if kind == 'bytes':
            return {'hex': h}
        t = b.rstrip(b'\0')
        if not all(0x20 <= x <= 0x7e for x in t):
            raise ValueError('%s: %s is not text' % (coord, h))
        return {'text': t.decode('ascii')}

    ids = r.get('ids')
    for m in ('values', 'per_unit'):
        d = r.get(m)
        for a in list(d or {}):
            cs = cell_coords(r.get('class'), ids, a)
            for coord in cs:
                put(coord, {'per_unit': d[a]} if m == 'per_unit' else of_hex(coord, d[a]))
            if cs:
                del d[a]
        if m in r and not r[m]:
            del r[m]
    vb = r.get('values_by_id')
    for i in list(vb or {}):
        for a in list(vb[i]):
            cs = cell_coords(r.get('class'), [int(i)], a)
            for coord in cs:
                put(coord, of_hex(coord, vb[i][a]))
            if cs:
                del vb[i][a]
        if not vb[i]:
            del vb[i]
    if 'values_by_id' in r and not r['values_by_id']:
        del r['values_by_id']
    return r, cells


def move_cells(rows):
    """(the rows without their members at a cell coordinate, {COORD: CELL} in coordinate order) — split_cells over a decode's
    rows, each cell's `src` the row's own words (routine, address, src or rule); ValueError on a value ident_cells does not take
    or on two rows giving one coordinate two cells"""
    out, cells = [], {}
    for r in rows:
        src = '%s %s — %s' % (r.get('routine'), r.get('address'), r.get('src') or r.get('rule'))
        r2, c2 = split_cells(r, src)
        for k, v in c2.items():
            if k in cells and {a: b for a, b in cells[k].items() if a != 'src'} != {a: b for a, b in v.items() if a != 'src'}:
                raise ValueError('%s: two rows give two cells' % k)
            cells.setdefault(k, v)
        out.append(r2)
    return out, {k: cells[k] for k in sorted(cells, key=lambda k: [int(x) for x in k.split('.')])}


def _attr_map(where, m, words=False):
    out = []
    if not isinstance(m, dict) or not m:
        return ['%s: a non-empty object {ATTR: %s}' % (where, 'WORDS' if words else 'hex')]
    for k, v in m.items():
        if not (isinstance(k, str) and k.isdigit() and 1 <= int(k) <= 16 and str(int(k)) == k):
            out.append('%s: attribute %r is not a decimal 1..16' % (where, k))
        if words:
            if not (isinstance(v, str) and v.strip()):
                out.append('%s attribute %s: words, not empty' % (where, k))
        elif not (isinstance(v, str) and _HEX.match(v)):
            out.append('%s attribute %s: %r is not lowercase hex of whole bytes' % (where, k, v))
    return out


def has_rows(mib):
    """
    list (the members the compiled rows document carries; `{"not_decoded": WORDS}` is a model that knows nothing). The ONE test
    of what lib_dist.py compiles as a rows document — never a member of the decode's shape beside them"""
    return isinstance(mib, dict) and (any(k in mib for k in ROWS[:2]) or isinstance(mib.get('not_decoded'), list))


def check(doc, modes=None):
    """the ruled shape of a row document -> [problem…] (empty = it holds). Never raises on a bad document. modes: the model's
    own mode list ([] = it has none) — then the rows' and mib.modes' mode names and each mode's ids are checked too
    (check_modes)"""
    bad = [] if modes is None else check_modes(doc, modes)
    if not isinstance(doc, dict):
        return ['the document is not an object']
    for k in doc:
        if k not in HEAD:
            bad.append('top-level %r is not a member of a row document (%s)' % (k, ', '.join(HEAD)))
    if doc.get('format') != FORMAT:
        bad.append('format is %r, not %s' % (doc.get('format'), FORMAT))
    for k in ('model', 'oem', 'image'):
        if not (isinstance(doc.get(k), str) and doc[k]):
            bad.append('%s: missing' % k)
    mib = doc.get('mib')
    if not isinstance(mib, dict):
        return bad + ['mib: missing']
    for k in mib:
        if k not in MIB_MEMBERS:
            bad.append('mib.%s is not a member%s' % (k, ' (old shape: belongs in %s)' % OLD_TOKENS[k] if k in OLD_TOKENS else ''))
    if 'file' not in mib and 'classes' not in mib:
        bad.append('mib states neither file nor classes')
    if 'file' in mib and not (isinstance(mib['file'], str) and mib['file'].endswith('.ini')):
        bad.append('mib.file: a text of persona/ (NAME.ini)')
    rows = has_rows(mib)
    for k in ROWS:
        if k in mib and mib[k] == []:
            bad.append('mib.%s is empty — it states nothing: leave it out' % k)
    if rows and mib.get('evidence') not in EVIDENCE:
        bad.append('mib.evidence: one of %s' % ', '.join(EVIDENCE))
    if not rows and 'evidence' in mib:
        bad.append('mib.evidence beside no rows — it is the rows\' default word; a text is graded by its device entry')
    if not (isinstance(mib.get('src'), str) and mib['src'].strip()):
        bad.append('mib.src: missing')
    if rows or 'configuration' in mib or 'builds' in mib:
        if 'configuration' not in mib or 'builds' not in mib:
            said = [k for k in ('configuration', 'builds') if k in mib]
            bad.append('%s — the two say together what the model is (one build under one named configuration)%s' % (
                'mib.%s without mib.%s' % (said[0], 'builds' if said == ['configuration'] else 'configuration') if said else
                'mib.configuration and mib.builds missing', ', required with rows' if rows else ''))
        b = mib.get('builds')
        if 'builds' in mib and not (isinstance(b, list) and b and all(isinstance(x, str) and x for x in b)
                                    and len(set(b)) == len(b)):
            bad.append('mib.builds: a non-empty list of distinct build names')
        if 'configuration' in mib and not (isinstance(mib['configuration'], dict) and mib['configuration']):
            bad.append('mib.configuration: {INPUT: {v, kind, src}}, not empty')
    if 'values_not_decoded' in mib and not (isinstance(mib['values_not_decoded'], str) and mib['values_not_decoded'].strip()):
        bad.append('mib.values_not_decoded: words (what the decode read; what settles the rest), not empty')
    if 'values_not_decoded' in mib and not mib.get('classes'):
        bad.append('mib.values_not_decoded beside no classes — it says what the rows\' values leave unread')
    cfg = mib.get('configuration') if isinstance(mib.get('configuration'), dict) else {}
    mm = mib.get('modes') if 'modes' in mib else {}
    if 'modes' in mib and not (isinstance(mm, dict) and mm and all(isinstance(k, str) and k for k in mm)):
        bad.append('mib.modes: {MODE: {"not_known": WORDS[, "src"]}} naming at least one mode')
        mm = {}
    for name, v in mm.items():
        if not (isinstance(v, dict) and set(v) - {'src'} == {'not_known'} and isinstance(v['not_known'], str)
                and v['not_known'].strip() and isinstance(v.get('src', ''), str)):
            bad.append('mib.modes.%s: exactly {"not_known": words (what would settle it)[, "src"]}' % name)
    for name, inp in cfg.items():
        if not isinstance(inp, dict) or set(inp) not in ({'v', 'kind', 'src'}, {'not_known', 'kind', 'src'}):
            bad.append('mib.configuration.%s: exactly {v | not_known, kind, src} — one of v (the value read) and not_known '
                       '(words: what is known of it, what settles it)' % name)
            continue
        if 'not_known' in inp and not (isinstance(inp['not_known'], str) and inp['not_known'].strip()):
            bad.append('mib.configuration.%s: not_known is words (what is known of the input; what settles it), not empty' % name)
        if inp['kind'] not in KINDS:
            bad.append('mib.configuration.%s: kind %r is not one of %s' % (name, inp['kind'], ', '.join(KINDS)))
        if not (isinstance(inp['src'], str) and inp['src'].strip()):
            bad.append('mib.configuration.%s: src missing' % name)
    states = {}

    def state(c, s):
        if c in states and states[c] != s:
            bad.append('class %s is in two states (%s, %s)' % (c, states[c], s))
        states.setdefault(c, s)

    for e in mib.get('not_created', []):
        if not isinstance(e, dict) or set(e) - set(NOT_CREATED_MEMBERS) or not isinstance(e.get('class'), int) or \
                not (isinstance(e.get('when'), str) and e['when'].strip()):
            bad.append('not_created entry %r: exactly {class, when[, address]}' % (e if not isinstance(e, dict) else e.get('class'),))
            continue
        state(e['class'], 'not_created')
    nd = mib.get('not_decoded', [])
    if not (isinstance(nd, list) and all(isinstance(c, int) for c in nd)):
        bad.append('mib.not_decoded: [class…]')
        nd = []
    for c in nd:
        state(c, 'not_decoded')
    ev_of, ids_of = {}, {}
    for n, r in enumerate(mib.get('classes', [])):
        if not isinstance(r, dict):
            bad.append('row %d is not an object' % n)
            continue
        c = r.get('class')
        where = 'row %d (class %s)' % (n, c)
        for k in r:
            if k not in ROW_MEMBERS:
                bad.append('%s: %r is not a member%s' % (where, k, ' (old shape: %s)' % OLD_TOKENS[k] if k in OLD_TOKENS else ''))
        if not (isinstance(c, int) and 0 <= c <= 65535):
            bad.append('%s: class is not 0..65535' % where)
            continue
        state(c, 'rows')
        ids = r.get('ids')
        if ids == 'uni':
            bad.append('%s: "ids": "uni" is gone — "parent" with parents [{"class": 11}] / [{"class": 329}]' % where)
        elif ids == 'parent':
            ps = r.get('parents')
            if not (isinstance(ps, list) and ps):
                bad.append('%s: "parent" needs parents [{class[, except_ids]}…]' % where)
            else:
                for p in ps:
                    if not isinstance(p, dict) or set(p) - {'class', 'except_ids'} or not isinstance(p.get('class'), int):
                        bad.append('%s: a parent is exactly {class[, except_ids]}' % where)
                    elif 'except_ids' in p and not (isinstance(p['except_ids'], list) and
                                                    all(isinstance(i, int) for i in p['except_ids'])):
                        bad.append('%s: except_ids is [id…]' % where)
            for k in ('values_by_id', 'get_values', 'get_values_by_id', 'get_own'):
                if k in r:
                    bad.append('%s: %s on a "parent" row (no id is known before the parent)' % (where, k))
            if isinstance(r.get('not_uploaded'), list):
                bad.append('%s: not_uploaded on a "parent" row is true, never a list' % where)
        elif isinstance(ids, list) and ids and all(isinstance(i, int) and 0 <= i <= 65535 for i in ids):
            if len(set(ids)) != len(ids):
                bad.append('%s: ids repeat an id (a set: one object per id)' % where)
            if 'parents' in r:
                bad.append('%s: parents on a row with listed ids' % where)
            seen = ids_of.setdefault((c, tuple(r.get('modes') or ())), set())
            if seen & set(ids):
                bad.append('%s: id(s) %s given by two rows of the class' % (where, sorted(seen & set(ids))))
            seen |= set(ids)
        else:
            bad.append('%s: ids is [id…] (0..65535, not empty) or "parent"' % where)
        if 'modes' in r and not (isinstance(r['modes'], list) and r['modes'] and all(isinstance(m, str) for m in r['modes'])):
            bad.append('%s: modes is [NAME…]' % where)
        for k in ('modes', 'not_uploaded_in'):
            nk = sorted(set(m for m in r.get(k) or [] if isinstance(m, str)) & set(mm)) if isinstance(r.get(k), list) else []
            if nk:
                bad.append('%s: %s names %s, stated not known (mib.modes) — no statement names a mode the model does not '
                           'know: one that names no mode loads there' % (where, k, ', '.join(nk)))
        for vk, bk in (('values', 'values_by_id'), ('get_values', 'get_values_by_id')):
            if vk in r:
                bad += _attr_map(where + ' ' + vk, r[vk])
            if bk in r:
                v = r[bk]
                if not (isinstance(v, dict) and v):
                    bad.append('%s: %s is {ID: {ATTR: hex}}' % (where, bk))
                else:
                    for i, m in v.items():
                        if not (isinstance(i, str) and i.isdigit() and str(int(i)) == i):
                            bad.append('%s: %s id %r is not decimal' % (where, bk, i))
                        elif isinstance(ids, list) and int(i) not in ids:
                            bad.append('%s: %s names id %s, not one of the row\'s' % (where, bk, i))
                        bad += _attr_map('%s %s %s' % (where, bk, i), m)
        if 'get_own' in r:
            g = r['get_own']
            if not (isinstance(g, list) and g and all(isinstance(a, int) and not isinstance(a, bool) and 1 <= a <= 16 for a in g)
                    and g == sorted(set(g))):
                bad.append('%s: get_own is [attr…] (1-16, ascending, each once)' % where)
            elif {str(a) for a in g} & (set(r.get('get_values') or {}) |
                                        set(a for m in (r.get('get_values_by_id') or {}).values() for a in m)):
                bad.append('%s: get_own names an attribute get_values states' % where)
        if 'per_unit' in r:
            bad += _attr_map(where + ' per_unit', r['per_unit'], words=True)
            stated = set((r.get('values') or {})) | set(a for m in (r.get('values_by_id') or {}).values() for a in m) | \
                set((r.get('get_values') or {})) | set(a for m in (r.get('get_values_by_id') or {}).values() for a in m)
            if isinstance(r['per_unit'], dict) and stated & set(r['per_unit']):
                bad.append('%s: attribute(s) %s both per unit and stated' % (where, sorted(stated & set(r['per_unit']))))
        at = []
        for m in ('values', 'get_values', 'per_unit'):
            if isinstance(r.get(m), dict):
                at += [x for a in r[m] for x in cell_coords(c, ids, a)]
        for bk in ('values_by_id', 'get_values_by_id'):
            if not isinstance(r.get(bk), dict):
                continue
            at += [x for i, m in r[bk].items() if isinstance(i, str) and i.isdigit() and isinstance(m, dict)
                   for a in m for x in cell_coords(c, [int(i)], a)]
        if at:
            bad.append('%s: attribute(s) at the cell coordinate(s) %s — a row names no cell (the cell is the one carrier: the '
                       'evidence document\'s cells)' % (where, ', '.join(sorted(set(at)))))
        if c in ENGINE_OWNED and c not in ENGINE_VALUED and c not in SHOWN_OVER_OWNED and \
                any(k in r for k in ('values', 'values_by_id', 'get_values', 'get_values_by_id', 'get_own')):
            bad.append('%s: an engine-owned class carries no values (its OEM values go to the evidence document)' % where)
        if c == 262:
            a1 = [(r.get('values') or {}).get('1')] + [m.get('1') for m in (r.get('values_by_id') or {}).values()
                                                       if isinstance(m, dict)]
            for v in a1:
                if v is not None and (not isinstance(v, str) or len(v) != 4 or v.lower() in ('00ff', 'ffff')):
                    bad.append('%s: attribute 1 (the Alloc-ID) %r — a T-CONT row states it only as the OEM\'s in-use constant, '
                               '2 bytes, never unassigned (00ff / ffff): unassigned is the module\'s own T-CONT\'s value' %
                               (where, v))
        if 'default_alloc_ids' in r:
            da = r['default_alloc_ids']
            st = '1' in (r.get('values') or {})
            if c != 262 or not isinstance(da, list) or not da or not isinstance(ids, list) or \
                    not all(isinstance(i, int) and i in ids for i in da) or len(set(da)) != len(da):
                bad.append('%s: default_alloc_ids is a list of the row\'s own ids, on a T-CONT (262) row' % where)
            elif any(st or '1' in (((r.get('values_by_id') or {}).get(str(i))) or {}) for i in da):
                bad.append('%s: default_alloc_ids beside a stated attribute 1 at the same id — the default allocation\'s Alloc-ID '
                           'is the line\'s, the engine presents it; a stated one is a constant: one or the other' % where)
        if 'unassigned_alloc_id' in r:
            ua = r['unassigned_alloc_id']
            byid = r.get('values_by_id') or {}
            if c != 262 or not isinstance(ua, str) or ua.lower() not in ('00ff', 'ffff'):
                bad.append('%s: unassigned_alloc_id is "00ff" or "ffff" (the firmware\'s marker of an unassigned T-CONT), on a '
                           'T-CONT (262) row' % where)
            elif '1' in (r.get('values') or {}) or any(isinstance(m, dict) and '1' in m for m in byid.values()):
                bad.append('%s: unassigned_alloc_id beside a stated attribute 1 — a stated Alloc-ID means IN USE: one or the '
                           'other' % where)
        if 'not_uploaded' in r:
            nu = r['not_uploaded']
            if nu is True:
                pass
            elif isinstance(nu, list) and nu and isinstance(ids, list) and all(isinstance(i, int) and i in ids for i in nu):
                if len(nu) == len(ids):
                    bad.append('%s: not_uploaded lists every id — write true' % where)
            else:
                bad.append('%s: not_uploaded is true or [id…] of the row\'s ids' % where)
        if 'not_uploaded_in' in r and 'not_uploaded' not in r:
            bad.append('%s: not_uploaded_in without not_uploaded' % where)
        ev = r.get('evidence', mib.get('evidence'))
        if ev not in EVIDENCE:
            bad.append('%s: evidence %r' % (where, ev))
        if c in ev_of and ev_of[c] != ev:
            bad.append('class %s: its rows carry two evidence words (%s, %s) — every row of one class the same' % (c, ev_of[c], ev))
        ev_of.setdefault(c, ev)
        for k in ('routine', 'address', 'rule'):
            if not (isinstance(r.get(k), str) and r[k].strip()):
                bad.append('%s: %s missing' % (where, k))
    need, have, lack = {277: ('6', '7'), 278: ('1', '2')}, False, []
    for r in (mib.get('classes') if isinstance(mib.get('classes'), list) else []):
        c = r.get('class') if isinstance(r, dict) else None
        if c not in need or not isinstance(r.get('ids'), list):
            continue
        for i in r['ids']:
            st = set(r.get('values') or {}) | set(((r.get('values_by_id') or {}).get(str(i))) or {})
            have = have or any(a in st for a in need[c])
            if not all(a in st for a in need[c]):
                lack.append('%s #0x%04x' % (c, i) if isinstance(i, int) else '%s #%r' % (c, i))
    if have and lack:
        bad.append('the binding attributes (277 attributes 6 and 7, 278 attributes 1 and 2) are stated at some ids and not at %s'
                   ' — a partial statement engages no binding: state them at every id, or at none' % ', '.join(lack))
    if 'upload' in mib:
        if not rows:
            bad.append('mib.upload beside no rows — the plan is compiled into the rows document')
        bad += check_upload(mib['upload'], modes, set(mm))
    return bad


def check_upload(up, modes=None, not_known=()):
    """[problem…] of mib.upload's SHAPE (the docstring's PLAN and REC): its members, types and bounds, one plan a mode, a mask's
    lowercase hex, upload_values at bits of the mask, raw bytes and their sources. modes: the model's mode list (None: the names
    are not checked; [] = it has none); not_known: the modes mib.modes states not known (a plan naming one is refused, as a row)"""
    bad = []
    if not (isinstance(up, list) and up):
        return ['mib.upload: [PLAN…], not empty']
    held = {}
    for p, plan in enumerate(up):
        where = 'mib.upload plan %d' % p
        if not isinstance(plan, dict):
            bad.append('%s is not an object' % where)
            continue
        for k in plan:
            if k not in PLAN_MEMBERS:
                bad.append('%s: %r is not a member (%s)' % (where, k, ', '.join(PLAN_MEMBERS)))
        if not (isinstance(plan.get('src'), str) and plan['src'].strip()):
            bad.append('%s: src missing' % where)
        if 'evidence' in plan and plan['evidence'] not in EVIDENCE:
            bad.append('%s: evidence one of %s' % (where, ', '.join(EVIDENCE)))
        ms = plan.get('modes')
        if 'modes' in plan:
            if not (isinstance(ms, list) and ms and all(isinstance(m, str) and m for m in ms) and len(set(ms)) == len(ms)):
                bad.append('%s: modes is [NAME…] of distinct names' % where)
                ms = []
            elif modes is not None and set(ms) - set(modes):
                bad.append('%s: modes %s are not names of the model\'s modes %s' % (where, sorted(set(ms) - set(modes)),
                                                                                    list(modes)))
            elif set(ms) & set(not_known):
                bad.append('%s: modes names %s, stated not known (mib.modes)' % (where, ', '.join(sorted(set(ms) &
                                                                                                         set(not_known)))))
        mine = set(ms) if 'modes' in plan else {'*'}   # ('*': every mode)
        for q, theirs in held.items():
            if '*' in mine or '*' in theirs or mine & theirs:
                bad.append('%s: holds in a mode plan %d holds in — one plan a mode' % (where, q))
        held[p] = mine
        recs = plan.get('records')
        if not (isinstance(recs, list) and recs):
            bad.append('%s: records is [REC…], not empty' % where)
            continue
        for n, r in enumerate(recs):
            rw = '%s record %d' % (where, n)
            if not isinstance(r, dict):
                bad.append('%s is not an object' % rw)
                continue
            for k in r:
                if k not in REC_MEMBERS:
                    bad.append('%s: %r is not a member (%s)' % (rw, k, ', '.join(REC_MEMBERS)))
            if not all(isinstance(r.get(k), int) and not isinstance(r.get(k), bool) and 0 <= r[k] <= 65535 for k in ('class', 'id')):
                bad.append('%s: class and id are 0..65535' % rw)
            if not (isinstance(r.get('mask'), str) and _MASK.match(r['mask'])):
                bad.append('%s: mask is 4 lowercase hex digits' % rw)
                continue
            mask = int(r['mask'], 16)
            if 'upload_values' in r and 'raw' in r:
                bad.append('%s: upload_values and raw — a raw record states its bytes whole' % rw)
            if 'upload_values' in r:
                uv = r['upload_values']
                bad += _attr_map(rw + ' upload_values', uv)
                if isinstance(uv, dict):
                    off = [a for a in uv if isinstance(a, str) and a.isdigit() and 1 <= int(a) <= 16 and
                           not mask & (0x8000 >> (int(a) - 1))]
                    if off:
                        bad.append('%s: upload_values at attribute(s) %s, not in its mask' % (rw, ', '.join(sorted(off))))
            if 'raw' in r:
                rv = r['raw']
                if not (isinstance(rv, dict) and set(rv) == {'bytes', 'sources'} and isinstance(rv['bytes'], str) and
                        isinstance(rv['sources'], str)):
                    bad.append('%s: raw is exactly {"bytes": hex, "sources": one letter a byte}' % rw)
                    continue
                if rv['bytes'] and not _HEX.match(rv['bytes']):
                    bad.append('%s: raw bytes are lowercase hex of whole bytes' % rw)
                elif len(rv['bytes']) // 2 > RECORD_VALUES:
                    bad.append('%s: raw holds %d bytes — a record holds at most %d' % (rw, len(rv['bytes']) // 2, RECORD_VALUES))
                elif len(rv['sources']) != len(rv['bytes']) // 2 or set(rv['sources']) - set(RAW_SOURCES):
                    bad.append('%s: raw sources is one of %s per byte (%d bytes)' % (rw, '/'.join(RAW_SOURCES),
                                                                                    len(rv['bytes']) // 2))
    return bad


def value_unknown(rec):
    """
    byte at all though its mask names attributes (the record's bytes are not held)"""
    rv = rec.get('raw')
    if not isinstance(rv, dict):
        return False
    return bool(set(rv.get('sources') or '') - {'c', 'r'}) or (not rv.get('bytes') and rec.get('mask') != '0000')


def check_modes(doc, modes):
    """[problem…] of the mode-conditioned rows of a row document against the model's mode list: `modes` and
    `not_uploaded_in` name only those modes (not_uploaded_in within the row's own), and in each mode an id of a class is given
    by one row only, whatever the rows' mode lists; `mib.modes` names only those modes. modes=[]: the model has none — a row's
    `modes` / `not_uploaded_in` and `mib.modes` are refused"""
    bad = []
    names = list(modes)
    if not (all(isinstance(m, str) and m for m in names) and len(set(names)) == len(names)):
        return ['the model\'s mode list is not [NAME…] of distinct names']
    mib = doc.get('mib') if isinstance(doc, dict) else None
    rows = mib.get('classes', []) if isinstance(mib, dict) else []
    mm = mib.get('modes') if isinstance(mib, dict) else None
    if isinstance(mm, dict) and set(mm) - set(names):
        bad.append('mib.modes names %s, not one of the model\'s modes (%s)' % (', '.join(sorted(set(mm) - set(names))),
                                                                                ', '.join(names) or 'none'))
    if not names:
        for n, r in enumerate(rows if isinstance(rows, list) else []):
            if isinstance(r, dict) and ('modes' in r or 'not_uploaded_in' in r):
                bad.append('row %d (class %s): names modes and the model has none (no mode list of its own or of its table '
                           'document)' % (n, r.get('class')))
        return bad
    given = {}
    for n, r in enumerate(rows if isinstance(rows, list) else []):
        if not isinstance(r, dict):
            continue
        where = 'row %d (class %s)' % (n, r.get('class'))
        ms = r.get('modes', names)
        if not (isinstance(ms, list) and ms and set(ms) <= set(names) and len(set(ms)) == len(ms)):
            bad.append('%s: modes %r are not names of the model\'s modes %s' % (where, ms, names))
            continue
        if 'not_uploaded_in' in r:
            nu = r['not_uploaded_in']
            if not (isinstance(nu, list) and nu and set(nu) <= set(ms) and len(set(nu)) == len(nu)):
                bad.append('%s: not_uploaded_in %r is not a list of the row\'s own modes %s' % (where, nu, ms))
        if isinstance(r.get('ids'), list):
            for m in ms:
                for i in r['ids']:
                    k = (r.get('class'), m, i)
                    if k in given and given[k] != n:
                        bad.append('%s: id %s given by two rows of the class in mode %s' % (where, i, m))
                    given.setdefault(k, n)
    return bad


def row(c, ids, routine, address, rule, src=None, **kw):
    """a row with its members in the ruled order (kw: parents, modes, values, values_by_id, per_unit, not_uploaded,
    not_uploaded_in, evidence) — an unknown keyword is refused"""
    bad = set(kw) - set(ROW_MEMBERS)
    if bad:
        raise ValueError('not a row member: %s' % ', '.join(sorted(bad)))
    r = {'class': c, 'ids': ids}
    for k in ROW_MEMBERS[2:]:
        v = {'routine': routine, 'address': address, 'rule': rule, 'src': src}.get(k, kw.get(k))
        if v is not None and v != {} and v != []:
            r[k] = v
    return r


def not_uploaded_of(ids, uploaded):
    """the complement of an `uploaded` list: None (all uploaded), True (none) or the ids withheld"""
    nu = [i for i in ids if i not in set(uploaded)]
    if not nu:
        return None
    return True if len(nu) == len(ids) else nu


GET_MEMBERS = ('id_get_common', 'id_get_values')


def id_values_compiled(ids, common, byid, names=('id_common', 'id_values')):
    """
    is the row's values with that id's values_by_id over them; the attributes whose bytes are EQUAL AT EVERY ID are stated once,
    `id_common` {ATTR: hex}, and `id_values` {ID: {ATTR: hex}} keeps per id only the others (an id holding none of its own is
    absent; a member is absent when empty). ids: the row's, in order; common {attr: bytes}; byid {id: {attr: bytes}} -> the
    same way (id_get_common / id_get_values)"""
    imgs = [(i, {**common, **byid.get(i, {})}) for i in ids]
    same = {a: v for a, v in (imgs[0][1] if imgs else {}).items() if all(img.get(a) == v for _, img in imgs)}
    out, own = {}, {}
    if same:
        out[names[0]] = {str(a): same[a].hex() for a in sorted(same)}
    for i, img in imgs:
        d = sorted(a for a in img if a not in same)
        if d:
            own[str(i)] = {str(a): img[a].hex() for a in d}
    if own:
        out[names[1]] = own
    return out


def dumps(doc):
    """one key per line at the top and in mib, one row / entry / input / cell per line — stable, diffable"""
    def j(v):
        return json.dumps(v, ensure_ascii=False, separators=(', ', ': '))

    def block(d, ind):
        lines, keys = [], list(d)
        for k in keys:
            v, comma = d[k], (',' if k != keys[-1] else '')
            if k == 'mib' and isinstance(v, dict):
                lines.append('%s%s: {' % (ind, j(k)))
                lines += block(v, ind + '  ')
                lines.append('%s}%s' % (ind, comma))
            elif k == 'upload' and isinstance(v, list) and all(isinstance(p, dict) and isinstance(p.get('records'), list)
                                                                for p in v):
                lines.append('%s%s: [' % (ind, j(k)))
                for n, p in enumerate(v):
                    head = ', '.join('%s: %s' % (j(a), j(b)) for a, b in p.items() if a != 'records')
                    lines.append('%s  {%s%s"records": [' % (ind, head, ', ' if head else ''))
                    lines.append(',\n'.join('%s    %s' % (ind, j(r)) for r in p['records']))
                    lines.append('%s  ]}%s' % (ind, ',' if n + 1 < len(v) else ''))
                lines.append('%s]%s' % (ind, comma))
            elif isinstance(v, list) and v and isinstance(v[0], dict) or k in ('configuration', 'cells') and isinstance(v, dict) and v:
                items = list(v.items()) if isinstance(v, dict) else v
                op, cl = ('{', '}') if isinstance(v, dict) else ('[', ']')
                lines.append('%s%s: %s' % (ind, j(k), op))
                body = ['%s  %s: %s' % (ind, j(a), j(b)) for a, b in items] if isinstance(v, dict) else \
                       ['%s  %s' % (ind, j(x)) for x in items]
                lines.append(',\n'.join(body))
                lines.append('%s%s%s' % (ind, cl, comma))
            else:
                lines.append('%s%s: %s%s' % (ind, j(k), j(v), comma))
        return lines
    return '\n'.join(['{'] + block(doc, '  ') + ['}']) + '\n'


def selftest():
    """the shape's own clauses: a good document holds; each old-shape token and each broken rule is refused -> [(why, ok)]"""
    good = {'format': FORMAT, 'model': 'm', 'oem': 'o', 'image': 'b', 'mib': {
        'configuration': {'card_list': {'v': [[24, 1, 1]], 'kind': 'product', 'src': 's'}},
        'builds': ['b'], 'evidence': 'provisional', 'src': 's', 'values_not_decoded': 'the decode read only the ids',
        'classes': [row(256, [0], 'r', '0x1', 'one', values={'5': '00'}, per_unit={'3': 'the unit\'s serial'}),
                    row(262, [0x8000, 0x8001], 'r', '0x2', 'k', not_uploaded=[0x8000]),
                    row(46, 'parent', 'r', '0x3', 'beside 45', parents=[{'class': 45}]),
                    row(264, 'parent', 'r', '0x4', 'beside the UNI', parents=[{'class': 11}, {'class': 329}]),
                    row(160, [0], 'r', '0x5', 'one'),
                    row(5, [257, 270], 'r', '0x6', 'slot', values_by_id={'257': {'1': '18'}})],
        'not_created': [{'class': 53, 'when': 'w', 'address': '0x7'}], 'not_decoded': [48]}}
    out = [('a good row document holds', check(good) == [])]
    import copy as _c
    gk = _c.deepcopy(good)
    gk['mib']['configuration']['major'] = {'not_known': 'not 0xa9; the board\'s record settles it', 'kind': 'product', 'src': 's'}
    out.append(('an input stated not_known (words, no v) holds', check(gk) == []))

    def mut(why, f, needle):
        import copy
        d = copy.deepcopy(good)
        f(d)
        got = check(d)
        out.append(('refused: ' + why, any(needle in g for g in got)))

    rows = lambda d: d['mib']['classes']
    mut('"ids": "uni"', lambda d: rows(d)[3].update(ids='uni'), '"uni" is gone')
    mut('per_id', lambda d: rows(d)[5].update(per_id={'0x0101': {'1': '18'}}), "'per_id' is not a member (old shape: values_by_id")
    mut('runtime', lambda d: rows(d)[0].update(runtime={'1': 'w'}), "'runtime' is not a member (old shape: per_unit")
    mut('run_time', lambda d: rows(d)[0].update(run_time={'1': 'w'}), "'run_time' is not a member")
    mut('uploaded', lambda d: rows(d)[1].update(uploaded=[0x8001]), "'uploaded' is not a member (old shape: not_uploaded")
    for k in ('object', 'records', 'masks', 'sites', 'calls', 'count', 'grade'):
        mut(k, lambda d, k=k: rows(d)[0].update({k: 1}), "%r is not a member (old shape: the evidence document" % k)
    mut('a parent with handler / call', lambda d: rows(d)[2]['parents'][0].update(handler='h'), 'a parent is exactly')
    mut('words at mib level', lambda d: d['mib'].update(words='w'), 'mib.words is not a member')
    mut('a configuration as a word', lambda d: d['mib'].update(configuration='mosuserconfig_BR'), 'mib.configuration')
    mut('an input without its kind', lambda d: d['mib']['configuration']['card_list'].pop('kind'), 'exactly {v | not_known')
    nk = {'not_known': 'not 0xa9 (read off one stored count); the board\'s record decoded settles it', 'kind': 'product',
          'src': 's'}
    mut('an input with v AND not_known', lambda d: d['mib']['configuration'].update(major=dict(nk, v=0xa9)),
        'mib.configuration.major: exactly {v | not_known')
    mut('an input with neither v nor not_known', lambda d: d['mib']['configuration'].update(
        major={'kind': 'product', 'src': 's'}), 'mib.configuration.major: exactly {v | not_known')
    mut('an empty not_known', lambda d: d['mib']['configuration'].update(major=dict(nk, not_known=' ')),
        'mib.configuration.major: not_known is words')
    mut('a not_known that is not words', lambda d: d['mib']['configuration'].update(major=dict(nk, not_known=0)),
        'mib.configuration.major: not_known is words')
    mut('a not_known input of an unknown kind', lambda d: d['mib']['configuration'].update(major=dict(nk, kind='eeprom')),
        "kind 'eeprom'")
    mut('an unknown kind', lambda d: d['mib']['configuration']['card_list'].update(kind='firmware'), "kind 'firmware'")
    mut('an id given twice', lambda d: rows(d)[1].update(ids=[0x8000, 0x8000]), 'repeat an id')
    mut('hex ids', lambda d: rows(d)[1].update(ids=['0x8000']), 'ids is [id…]')
    mut('hex id key in values_by_id', lambda d: rows(d)[5].update(values_by_id={'0x0101': {'1': '18'}}), 'is not decimal')
    mut('a class in two states', lambda d: d['mib']['not_decoded'].append(256), 'two states')
    mut('two evidence words in one class', lambda d: rows(d).append(row(262, [0x8002], 'r', 'a', 'k', evidence='model')),
        'two evidence words')
    mut('not_uploaded_in alone', lambda d: rows(d)[0].update(not_uploaded_in=['x']), 'not_uploaded_in without')
    mut('an engine-owned row with values (the self-description 287)', lambda d: rows(d).append(row(287, [0], 'r', '0xb', 'one',
                                                                                                  values={'1': '22'})),
        'engine-owned')
    mut('an engine-owned row with Get values (the LCT 83)', lambda d: rows(d).append(row(83, [0x0501], 'r', '0xb', 'slot 5',
                                                                                         get_values={'1': '00'})),
        'engine-owned')
    mut('get_values_by_id naming an id not the row\'s', lambda d: rows(d)[5].update(get_values_by_id={'1': {'1': '18'}}),
        'not one of the row')
    import copy as _q
    qs = _q.deepcopy(good)
    rows(qs).append(row(11, [0x0101], 'r', '0xb', 'slot 1', values={'1': '22', '8': '07f0'}, get_values={'1': '2f'}))
    rows(qs).append(row(329, [0x0601], 'r', '0xb', 'veip', values_by_id={'1537': {'5': '01'}}))
    out.append(('the UNI 11 / VEIP 329 state shown values, a Get value beside the upload\'s', check(qs) == []))
    qd = _q.deepcopy(good)
    rows(qd)[1].update(values={'3': '01'})
    rows(qd).append(row(277, [0x8001, 0x0000], 'r', '0xc', 'two queues', values={'1': '00', '7': '0000'},
                        values_by_id={'32769': {'6': '80010000'}, '0': {'6': '00000000'}}))
    rows(qd).append(row(278, [0x8001], 'r', '0xd', 'one', values={'1': '8000', '2': '0000'}))
    out.append(('rows of the engine-valued classes 262 / 277 / 278 with values hold', check(qd) == []))
    qa = _q.deepcopy(qd)
    rows(qa).append(row(262, [0x8005], 'r', '0xe', 'in use', values_by_id={'32773': {'1': '0001'}}))
    out.append(('a T-CONT row stating an in-use Alloc-ID constant holds', check(qa) == []))
    qe = _q.deepcopy(qd)
    rows(qe).append(row(262, [0x8006, 0x8007], 'r', '0xf', 'default', default_alloc_ids=[0x8006]))
    out.append(('a T-CONT row naming its default allocation\'s id holds', check(qe) == []))
    qm = _q.deepcopy(qd)
    rows(qm).append(row(262, [0x8006], 'r', '0xf', 'marker', unassigned_alloc_id='ffff'))
    out.append(('a T-CONT row stating its firmware\'s unassigned marker holds', check(qm) == []))
    for bad1, how in (({'unassigned_alloc_id': '0000'}, '"00ff" or "ffff"'),
                      ({'unassigned_alloc_id': 'ffff', 'values': {'1': '0001'}}, 'one or the other')):
        qb = _q.deepcopy(qd)
        rows(qb).append(dict(row(262, [0x8006], 'r', '0xf', 'refused'), **bad1))
        out.append(('unassigned_alloc_id refused: %s' % how, any(how in x for x in check(qb))))
    for bad1, how in (({'default_alloc_ids': [0x8006], 'values_by_id': {'32774': {'1': '0001'}}}, 'one or the other'),
                      ({'default_alloc_ids': [0x9000]}, 'the row\'s own ids')):
        qb = _q.deepcopy(qd)
        rows(qb).append(dict(row(262, [0x8006], 'r', '0xf', 'refused'), **bad1))
        out.append(('default_alloc_ids %s is refused' % how, any(how in x for x in check(qb))))
    for bad1, how in (({'values': {'1': '00ff'}}, 'never unassigned'), ({'values_by_id': {'32773': {'1': 'ffff'}}}, 'never unassigned')):
        qb = _q.deepcopy(qd)
        rows(qb).append(dict(row(262, [0x8005], 'r', '0xe', 'refused'), **bad1))
        out.append(('a T-CONT row stating attribute 1 %s is refused' % sorted(bad1), any(how in x for x in check(qb))))
    qp = _q.deepcopy(qd)
    rows(qp)[-1].update(values={'1': '8000'})
    out.append(('a partial binding statement is refused, the id named',
                any('partial statement' in x and '278 #0x8001' in x for x in check(qp))))
    out.append(('ENGINE_VALUED is 262, 277, 278 — each engine-owned', ENGINE_VALUED == (262, 277, 278) and
                set(ENGINE_VALUED) <= set(ENGINE_OWNED)))
    mut('an LCT UNI row (83) with a value', lambda d: rows(d).append(row(83, [0x0501], 'r', '0xa', 'slot 5', values={'1': '00'})),
        'engine-owned')
    mut('an LCT UNI row (83) with values_by_id',
        lambda d: rows(d).append(row(83, [0x0501], 'r', '0xa', 'slot 5', values_by_id={'1281': {'1': '00'}})), 'engine-owned')
    mut('per unit and stated', lambda d: rows(d)[0]['per_unit'].update({'5': 'w'}), 'both per unit and stated')
    mut('the old format', lambda d: d.update(format='mib-classes-1'), 'format is')
    mut('values_not_decoded empty', lambda d: d['mib'].update(values_not_decoded=' '), 'mib.values_not_decoded: words')
    mut('values_not_decoded not words', lambda d: d['mib'].update(values_not_decoded=True), 'mib.values_not_decoded: words')
    mut('requests_unknown', lambda d: rows(d)[4].update(requests_unknown=True),
        "'requests_unknown' is not a member (old shape: not written — the class tables state it")
    mut('a value at a cell coordinate (256.4)', lambda d: rows(d)[0]['values'].update({'4': '02'}),
        'at the cell coordinate(s) 256.4')
    mut('per_unit at cell coordinates (7.I.1)', lambda d: rows(d).append(row(7, [0, 1], 'r', '0x9', 'two', per_unit={'1': 'w'})),
        'at the cell coordinate(s) 7.0.1, 7.1.1')
    mut('values_by_id at a cell coordinate (7.1.2)',
        lambda d: rows(d).append(row(7, [0, 1], 'r', '0x9', 'two', values_by_id={'1': {'2': '01'}})),
        'at the cell coordinate(s) 7.1.2')
    import copy
    sc = copy.deepcopy(good)
    rows(sc)[0]['values'].update({'4': '02', '2': '56312e300000'})
    rows(sc).append(row(7, [0, 1], 'r', '0x9', 'two', per_unit={'1': 'the version', '8': 'w'}))
    rows(sc)[:], cells = move_cells(rows(sc))
    out.append(('move_cells moves every cell attribute into ident_cells\' form, in coordinate order, and the rows then hold',
                check(sc) == [] and [(k, {a: b for a, b in v.items() if a != 'src'}) for k, v in cells.items()] ==
                [('7.0.1', {'per_unit': 'the version'}), ('7.1.1', {'per_unit': 'the version'}), ('256.2', {'text': 'V1.0'}),
                 ('256.4', {'v': 2})] and cells['256.4']['src'] == 'r 0x1 — one'
                and rows(sc)[0]['values'] == {'5': '00'} and rows(sc)[-1]['per_unit'] == {'8': 'w'}))
    try:
        split_cells(row(256, [0], 'r', '0x1', 'one', values={'1': '0001ff41'}), 'src')
        out.append(('split_cells refuses a value ident_cells does not take', False))
    except ValueError:
        out.append(('split_cells refuses a value ident_cells does not take', True))
    md = copy.deepcopy(good)
    rows(md).append(row(2, [0], 'r', '0x8', 'one', modes=['huawei'], not_uploaded=True, not_uploaded_in=['huawei']))
    out.append(('a mode-conditioned row holds against the model\'s modes', check(md, ['third_party', 'huawei']) == []))
    out.append(('without a mode list nothing of the modes is checked', check(md) == []))
    for why, f, needle in (
            ('a mode the model lacks', lambda d: rows(d)[-1].update(modes=['dasan']), 'are not names of the model'),
            ('not_uploaded_in outside the row\'s modes', lambda d: rows(d)[-1].update(not_uploaded_in=['third_party']),
             'not_uploaded_in'),
            ('an id given by two rows in one mode', lambda d: rows(d).append(row(2, [0], 'r', '0x9', 'one')),
             'given by two rows of the class in mode huawei')):
        d = copy.deepcopy(md)
        f(d)
        out.append(('refused with the modes: ' + why, any(needle in g for g in check(d, ['third_party', 'huawei']))))
    out += selftest_shape(good)
    out += selftest_mandatory()
    out += selftest_upload(good)
    return out


def selftest_upload(good):
    """
    rule is refused by its words; value_unknown on the three raw forms -> [(why, ok)]"""
    import copy
    out = []
    plan = {'src': 's', 'records': [
        {'class': 257, 'id': 0, 'mask': 'f800', 'upload_values': {'2': '86'}},
        {'class': 257, 'id': 0, 'mask': '0780'},
        {'class': 2, 'id': 0, 'mask': '8000'},
        {'class': 65297, 'id': 257, 'mask': 'f800', 'raw': {'bytes': '0001', 'sources': 'cn'}}]}
    d = copy.deepcopy(good)
    d['mib']['upload'] = [plan]
    out.append(('an upload plan beside rows holds', check(d) == []))
    md = copy.deepcopy(d)
    md['mib']['upload'] = [dict(plan, modes=['a']), dict(plan, modes=['b'], evidence='model')]
    out.append(('two plans of two modes hold against the model\'s modes', check(md, ['a', 'b']) == []))

    def mut(why, f, needle, modes=None, base=d):
        x = copy.deepcopy(base)
        f(x)
        out.append(('refused: ' + why, any(needle in g for g in check(x, modes))))
    up = lambda x: x['mib']['upload']
    rec = lambda x, n: up(x)[0]['records'][n]
    mut('an empty upload', lambda x: x['mib'].update(upload=[]), 'mib.upload: [PLAN…], not empty')
    mut('a plan without records', lambda x: up(x)[0].pop('records'), 'records is [REC…]')
    mut('a plan without src', lambda x: up(x)[0].pop('src'), 'src missing')
    mut('a member of no plan', lambda x: up(x)[0].update(seq=1), "'seq' is not a member")
    mut('a member of no record', lambda x: rec(x, 0).update(case='0x1'), "'case' is not a member")
    mut('an upper-case mask', lambda x: rec(x, 2).update(mask='8000'.upper().replace('8', 'F')), 'mask is 4 lowercase hex')
    mut('a 0x mask', lambda x: rec(x, 2).update(mask='0x8000'), 'mask is 4 lowercase hex')
    mut('a hex id', lambda x: rec(x, 2).update(id='0x0000'), 'class and id are 0..65535')
    mut('upload_values off the mask', lambda x: rec(x, 1).update(upload_values={'1': '00'}), 'not in its mask')
    mut('upload_values and raw', lambda x: rec(x, 3).update(upload_values={'1': '00'}), 'upload_values and raw')
    mut('raw past 26 bytes', lambda x: rec(x, 3).update(raw={'bytes': '00' * 27, 'sources': 'n' * 27}), 'at most 26')
    mut('raw sources of another length', lambda x: rec(x, 3)['raw'].update(sources='c'), 'raw sources is one of')
    mut('a raw source letter of none', lambda x: rec(x, 3)['raw'].update(sources='cx'), 'raw sources is one of')
    mut('two plans in one mode', lambda x: up(x).append(dict(plan)), 'one plan a mode')
    mut('a plan naming a mode the model lacks', lambda x: up(x)[0].update(modes=['z']), "not names of the model's modes",
        ['a', 'b'])
    mut('a plan of every mode beside one of mode a', lambda x: up(x).append(dict(plan, modes=['a'])), 'one plan a mode',
        ['a', 'b'])
    def text_only(x):
        for k in ROWS + ('evidence', 'values_not_decoded'):
            x['mib'].pop(k, None)
        x['mib']['file'] = 'm.ini'
    mut('an upload beside no rows', text_only, 'mib.upload beside no rows')
    out.append(('value_unknown: a raw record with a byte not held or per unit, or no byte under a mask; never a constant one '
                'nor a plain record', [value_unknown(r) for r in (
                    {'mask': 'f800', 'raw': {'bytes': '0001', 'sources': 'cn'}},
                    {'mask': 'f800', 'raw': {'bytes': '01', 'sources': 'u'}},
                    {'mask': 'f800', 'raw': {'bytes': '', 'sources': ''}},
                    {'mask': '0000', 'raw': {'bytes': '', 'sources': ''}},
                    {'mask': 'c000', 'raw': {'bytes': '0102', 'sources': 'cc'}},
                    {'mask': 'c000'})] == [True, True, True, False, False, False]))
    out.append(('dumps writes one record a line and reads back the same plan',
                json.loads(dumps(d)) == d and dumps(d).count('{"class": 257, "id": 0') == 2))
    return out


MANDATORY_KNOWN = [(2, 0), (256, 0), (257, 0), (7, 0), (7, 1)]


def selftest_mandatory():
    """mandatory()'s known answer, the cells' instances it computes from ident_cells.CORE, and its two MUTANTS (the engine's table
    not asked; the cells' instances not asked) — each moves the known answer -> [(why, ok)]"""
    out = []
    got = mandatory()
    ci = cell_instances()
    out.append(('mandatory: the engine\'s 2 #0 and 256 #0, then the cells\' 257 #0, 7 #0, 7 #1 (256 #0 once)',
                [(c, i) for c, i, _, _ in got] == MANDATORY_KNOWN))
    out.append(('cell_instances: CLASS.ATTRIBUTE -> instance 0, CLASS.INSTANCE.ATTRIBUTE -> that instance, every CORE coordinate',
                ci.get((257, 0)) == ['257.1', '257.2'] and ci.get((7, 1)) == ['7.1.1', '7.1.2', '7.1.3', '7.1.4'] and
                sorted(k for ks in ci.values() for k in ks) == sorted(ident_cells().CORE)))
    out.append(('mandatory: each instance says why (the engine\'s site table; the cells it presents)',
                'mib_rows.MANDATORY' in got[1][3] and '257.1, 257.2' in got[2][3]))
    src = open(os.path.realpath(__file__), encoding='utf-8').read()
    for why, needle, repl in (
            ('the engine\'s table not asked', '           for c, i, n in MANDATORY]\n', '           for c, i, n in ()]\n'),
            ('the cells\' instances not asked', '    for (c, i), ks in cell_instances().items():\n',
             '    for (c, i), ks in {}.items():\n')):
        ok = src.count(needle) == 1
        if ok:
            ns = {'__name__': 'mib_rows_mutant', '__file__': os.path.realpath(__file__)}
            exec(compile(src.replace(needle, repl), 'mib_rows_mutant', 'exec'), ns)
            ok = [(c, i) for c, i, _, _ in ns['mandatory']()] != MANDATORY_KNOWN
        out.append(('mutant \'%s\' moves mandatory()\'s known answer' % why, ok))
    return out


def selftest_shape(good):
    """
    its words, and a MUTANT of this module (the rule taken out of a copy: its wrong form then holds, or its right form is
    refused) -> [(why, ok)]"""
    import copy
    out = []
    text = {'format': FORMAT, 'model': 'm', 'oem': 'o', 'image': 'b', 'mib': {'file': 'm.ini', 'src': 's'}}
    cfg = {'board': {'v': 'b1', 'kind': 'product', 'src': 's'}}
    nk = {'b': {'not_known': 'the mode b upload, not read', 'src': 's'}}

    def doc(base, **mib):
        d = copy.deepcopy(base)
        for k, v in mib.items():
            if v is None:
                d['mib'].pop(k, None)
            else:
                d['mib'][k] = v
        return d
    nkrows = doc(good, modes=nk)
    nkrows['mib']['classes'].append(row(65400, [1], 'r', '0xa', 'mode a', modes=['a']))
    nu = copy.deepcopy(nkrows)
    nu['mib']['classes'][0].update(not_uploaded=True, not_uploaded_in=['b'])
    cases = [   # (why, the document, the model's modes or None, the refusal's words — None: it holds)
        ('a text alone', text, None, None),
        ('a text with configuration and builds', doc(text, configuration=cfg, builds=['b']), None, None),
        ('a text with configuration, builds and a mode not known', doc(text, configuration=cfg, builds=['b'], modes=nk),
         ['a', 'b'], None),
        ('rows with a mode not known (a row of the mode known)', nkrows, ['a', 'b'], None),
        ('a text with configuration alone', doc(text, configuration=cfg), None, 'mib.configuration without mib.builds'),
        ('a text with builds alone', doc(text, builds=['b']), None, 'mib.builds without mib.configuration'),
        ('rows without configuration and builds', doc(good, configuration=None, builds=None), None,
         'mib.configuration and mib.builds missing'),
        ('rows without builds', doc(good, builds=None), None, 'mib.configuration without mib.builds'),
        ('evidence on a text', doc(text, evidence='model'), None, 'mib.evidence beside no rows'),
        ('rows without evidence', doc(good, evidence=None), None, 'mib.evidence: one of'),
        ('values_not_decoded on a text', doc(text, values_not_decoded='w'), None, 'values_not_decoded beside no classes'),
        ('values_not_decoded beside not_created alone', doc(text, not_created=[{'class': 53, 'when': 'w'}],
                                                             configuration=cfg, builds=['b'], evidence='model',
                                                             values_not_decoded='w'), None,
         'values_not_decoded beside no classes'),
        ('an empty classes list', doc(text, classes=[], configuration=cfg, builds=['b'], evidence='model'), None,
         'mib.classes is empty'),
        ('an empty not_created list', doc(good, not_created=[]), None, 'mib.not_created is empty'),
        ('an empty not_decoded list', doc(good, not_decoded=[]), None, 'mib.not_decoded is empty'),
        ('a row naming a mode stated not known', doc(nkrows, modes={'a': nk['b']}), ['a', 'b'],
         'modes names a, stated not known'),
        ('a row\'s not_uploaded_in naming a mode stated not known', nu, None, 'not_uploaded_in names b, stated not known'),
        ('mib.modes naming a mode the model lacks', doc(text, modes={'c': nk['b']}), ['a', 'b'],
         'mib.modes names c, not one of the model\'s modes'),
        ('mib.modes on a model with no modes', doc(text, modes=nk), [], 'mib.modes names b, not one of'),
        ('a row naming modes on a model with none', nkrows, [], 'names modes and the model has none'),
        ('a mode stated not known without words', doc(text, modes={'b': {'not_known': ' '}}), None,
         'mib.modes.b: exactly {"not_known"'),
        ('a mode stated not known with another member', doc(text, modes={'b': dict(nk['b'], v=1)}), None,
         'mib.modes.b: exactly {"not_known"'),
    ]
    for why, d, ms, needle in cases:
        got = check(d, ms)
        ok = got == [] if needle is None else any(needle in g for g in got)
        out.append(('%s: %s' % ('holds' if needle is None else 'refused', why), ok))
    out.append(('has_rows: rows, not_created, a not_decoded list — never configuration, builds or a mode not known',
                [has_rows(x) for x in ({'file': 'f', 'configuration': cfg, 'builds': ['b'], 'modes': nk}, {'not_decoded': 'w'},
                                       {'not_decoded': [48]}, {'not_created': [{'class': 53, 'when': 'w'}]},
                                       {'classes': [{}]})] == [False, False, True, True, True]))
    # the mutants: each rule taken out of a copy of this module — its case's verdict moves
    src = open(os.path.realpath(__file__), encoding='utf-8').read()
    by = {c[0]: c for c in cases}
    for why, needle, repl, case in (
            ('the pair stated one without the other', "        if 'configuration' not in mib or 'builds' not in mib:\n",
             '        if False:\n', 'a text with configuration alone'),
            ('rows not required to state the pair', "    if rows or 'configuration' in mib or 'builds' in mib:\n",
             "    if 'configuration' in mib or 'builds' in mib:\n", 'rows without configuration and builds'),
            ('evidence taken on a text', "    if not rows and 'evidence' in mib:\n", '    if False:\n', 'evidence on a text'),
            ('evidence not required with rows', "    if rows and mib.get('evidence') not in EVIDENCE:\n", '    if False:\n',
             'rows without evidence'),
            ('values_not_decoded taken beside no classes', "    if 'values_not_decoded' in mib and not mib.get('classes'):\n",
             '    if False:\n', 'values_not_decoded on a text'),
            ('an empty list taken', "        if k in mib and mib[k] == []:\n", '        if False:\n', 'an empty not_created list'),
            ('a row naming a mode stated not known taken', '            if nk:\n', '            if False:\n',
             'a row naming a mode stated not known'),
            ('mib.modes taken over any mode', "    if isinstance(mm, dict) and set(mm) - set(names):\n", '    if False:\n',
             'mib.modes naming a mode the model lacks'),
            ('a row naming modes taken where the model has none',
             "            if isinstance(r, dict) and ('modes' in r or 'not_uploaded_in' in r):\n", '            if False:\n',
             'a row naming modes on a model with none'),
            ('a mode stated not known taken without words',
             "        if not (isinstance(v, dict) and set(v) - {'src'} == {'not_known'} and isinstance(v['not_known'], str)\n",
             '        if False and not (isinstance(v, dict)\n', 'a mode stated not known without words'),
            ('has_rows counting configuration (a text given rows)',
             "    return isinstance(mib, dict) and (any(k in mib for k in ROWS[:2]) or isinstance(mib.get('not_decoded'), list))\n",
             "    return isinstance(mib, dict) and (any(k in mib for k in ROWS[:2] + ('configuration',)) or "
             "isinstance(mib.get('not_decoded'), list))\n", 'a text with configuration and builds')):
        ok = src.count(needle) == 1
        if ok:
            ns = {'__name__': 'mib_rows_mutant', '__file__': os.path.realpath(__file__)}
            exec(compile(src.replace(needle, repl), 'mib_rows_mutant', 'exec'), ns)
            _, d, ms, want = by[case]
            got = ns['check'](d, ms)
            ok = got != [] if want is None else not any(want in g for g in got)   # (the right form refused / the wrong held)
        out.append(('mutant \'%s\' moves its case (%s)' % (why, case), ok))
    return out


if __name__ == '__main__':
    import sys
    if sys.argv[1:] == ['--selftest']:
        res = selftest()
        for why, ok in res:
            print('  %-4s %s' % ('PASS' if ok else 'FAIL', why))
        nbad = sum(1 for _, ok in res if not ok)
        print('mib_rows selftest: %s (%d cases, %d fail)' % ('PASSED' if not nbad else 'FAILED', len(res), nbad))
        sys.exit(1 if nbad else 0)
    if sys.argv[1:] in (['-h'], ['--help']):
        print(__doc__.strip())
        sys.exit(0)
    print('mib_rows: unknown arguments %s — the one command line is --selftest' % ' '.join(sys.argv[1:]), file=sys.stderr)
    sys.exit(2)
