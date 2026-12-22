#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""gen_oem_classes.py — a stock ONT's MANAGED-ENTITY LAYOUTS from its OEM's own tables: every class the OEM's stack has,
each attribute it defines (wire size, OLT access, set-by-create, table), the attributes it lacks, its defaults, whether it is a
PM history class, and the variants its stack switches by the OLT's release — turned into persona data (library format 4
`classes` entries + `known_classes`). lib_dist.py calls expand() for a device whose model names a table document; nobody
hand-writes a layout the tables give (one way).

THE INPUT is OEM-NEUTRAL, one document per firmware build (format oem-tables-1, src/presets/oem_tables/<image>.json):
{"tables": [{index, class, name, std, created_by: onu | olt, actions (bit a-1 = OMCI action a), attrs: [{n, name, type, size,
read, write, sbc, option, avc, omcc_mask?}], defaults: {n: hex of the wire size}, on_when: [[atom…]…]}]}, written by a per-OEM
front end from the firmware image. The document states its stack's option rule (`defined_options`), PM rule (per table `pm`)
and, where its front end decoded the upload, `upload` per attribute. A model names it in its `tables` member; its `modes`
([{"name", "when": {OLT atoms}, "std_types": […]}, …, {"name", "std_types": […]}]) are the table std types the stack answers per
OLT kept — the first `when` that holds, the last mode unconditional. Two or more modes are the device's `modes` in the library
(compiled_modes; lib_dist.py writes them into the table's block); one is no choice of the OLT's and is not written. Beside the
generated entries, a hand `classes` entry of such a class may carry ONLY what the tables cannot: `sources` ([{n, source}]: the
module counter a PM attribute counts — evidence from the OEM's own code), `refuse`, `get_values` (with its `src`), `service`
(which attributes of an instance give a service's GEM interworking TP, VLAN and priority: what the class means, which no layout
states). Anything else for a generated class is refused: the tables are the layout.

THE RULES:
  the class set  the classes the stock ONT's dispatcher routes up to its not-supported rule. One row per class: its table, a class
                 the dispatcher routes beside the tables included (a row whose `actions` and `attrs` are null: its front end did
                 not read them; its class joins the set and, where the module models it, its entry holds no attribute and no
                 word — the module's own class stands). A class answers iff one of its tables has a std type of the mode ->
                 known_classes = the classes of ANY mode. The document always states `classes_whole` (absent or not a boolean:
                 refused by name, as `attrs_whole` — a forgotten member cannot be told from one not read): true = its front end
                 read the dispatcher whole and every class it routes is a row; false = the rows are the tables it read, and a
                 class outside them is not stated lacking. The compile is the same under either; a model whose own word reads
                 the set (unknown_class, create_unknown_class) over a document stating false is refused at the input.
  a variant      per MODE (the document's modes, each named, decided on the OLT the module kept) x per RELEASE (the version
                 ranges the tables' on_when cut): the FIRST table of the class, in index order, of the mode's std types and on at
                 the release, or none (a table with a list `std` is in each of those modes). One entry per (mode, release) whose
                 winner is not its mode's commonest, with `mode` and `when` (olt_version / olt_version_at ONLY: a vendor atom is
                 a mode's), then per mode its commonest with `mode` alone where it is not the default, then the default last
                 with neither; a mode with no table gives {"class", "known": false, "mode"} (the class is not the stack's
                 there). A release variant that depends on the OLT's vendor within a mode is refused: no class entry names a
                 vendor.
  an attribute   A CLASS'S RECORD IS ITS LAYOUT; ITS SUPPORT IS A SECOND STATEMENT. The record states, per attribute, its
                 LAYOUT (its size; `sbc`: a Create's content carries it) and its SUPPORT (its option type against the
                 document's `defined_options`). A defined one is listed. An INTEGER outside the defined ones is read: the stock
                 ONT holds the attribute and answers no Get or Set of it — where its `sbc` is true and the OLT creates the class
                 it is listed too, its size, access word and default as any listed one's, and named in the entry's
                 `unsupported` [n…] (for the OLT absent — a Get answers the stack's undefined-attribute rule, a Set 9, never
                 uploaded —, for the module HELD: its storage, its default, its place in a Create's content); any other is not
                 listed (the class lacks it). An option NOT READ (null) is no negative: a restatement names the attribute
                 `not_read`. `upload` false -> `not_uploaded` (never on an unsupported one: it is not uploaded at all).
  omcid's class  a class the module registers (load_model: one view of the module's own class descriptions and every layout of
                 a class it registers in more than one, ME 336's OMCC 0xA4 / 0xB4 one its second): the OEM's entry RESTATES it —
                 the attributes it shares with the OEM's set, each the size omcid's class gives it and the OEM's ACCESS word —,
                 JUDGED against each layout in order and NAMING the one it fits (`layout` n; absent = the first); the loader
                 lays the entry on it and the module registers it while the entry is in force, whatever OMCC version an owner
                 types; one that fits several restates the first, reported. Where it fits none (a common attribute of another
                 size in every layout) the OEM's class is another class and `replaces` omcid's — only where the model GIVES the
                 class's instances (a template device's every class, a row model's stated classes); any other is left out,
                 reported. An attribute omcid's class lacks is written with its own size and access: the loader appends it (a
                 DERIVED class: omcid's class + the OEM's attributes, stored and presented, never driven) — except one with no
                 wire size read or a table attribute (no row store to append it to): left out, reported.
  the access     a word per attribute from the OEM's read / write / set-by-create (R RW RWS RS W -, and WS, which the
                 decoded documents hold); any other combination (S alone) has no word and is refused. Each property is true /
                 false as its front end read it, or null = not read: a null one of a RESTATED attribute takes omcid's own
                 property, as a null size takes omcid's size; an attribute omcid's class lacks with a null one is left out (no
                 property of omcid's to take), and a class of its own with one is left out whole — each reported.
  the actions    the table's own word (bit a-1 = OMCI action a) on EVERY entry, a restatement's too: which requests the stock
                 ONT's class takes (the policy slot absent_action answers 2 to a Create / Set it lacks). A table ALWAYS states
                 it: an integer as read, or null = its front end did not read it — compiled null, the class KEPT (never read as
                 0, which would refuse every Create and Set). A table without the member, or with anything else, is refused.
  the list       a table's `attrs` as read: a list — EMPTY = the class shows the OLT no attribute —, or null = its front end did
                 not read them; absent is refused. null restates nothing of the attribute set: the module's own class stands
                 (an entry without attrs, its table's `actions` word kept); a class the module lacks has no layout to take — not
                 compiled, said. An EMPTY list on a class THE MODULE KEEPS (mib_rows.keeps: engine-owned, module-made, a handler
                 group's) is refused by name: the module is provisioned through the class.
  whole lists    "the class lacks attribute n" is a statement only a WHOLE list makes. The document states, always,
                 `attrs_whole` (absent or not a boolean: refused by name): true = every list is the firmware's class record, an
                 attribute it lacks is one the stock class LACKS (a restatement leaves it out: the loader's `absent`); false = a
                 list holds what the front end saw the firmware act on, an attribute it lacks was NOT READ. Under false a
                 RESTATEMENT states none of omcid's attributes absent: it carries `not_read` [n…] — the attributes of the layout
                 it fits that the table's list does not name — and the loader leaves them out of `absent`: the module's own
                 attribute stands, shown and driven as under no model. A class of its own under false is laid out from what was
                 read, as under true (store-only: the module does not drive it) — said in the report.
  a kept class   never given a layout by a model: no `replaces` (lib_dist.template_of leaves it out of `template`), and where a
                 model's rows state it and a mode's tables lack it, the known-false entry carries the RESTATEMENT (restated:
                 the module's sizes and access, the table's defaults at the module's widths — the loader lays them on the
                 module's class), never its record's own layout.
  a PM class     the document's per-table `pm`; a PM class of its own carries the loader's rule (omcid_library.c one_class):
                 attribute 1 of 1 byte, attribute 2 of 2 bytes, created by the OLT — another table is refused, naming the class.
  the defaults   every entry's — a class of its own, a restatement, a MIB-alone record —
                 carries the document's default of each attribute it LISTS, a zero one included, each exactly the entry's size
                 (another width, a table attribute or no hex refuses the document: a broken document); a default at an
                 attribute the entry does not list is never compiled. A RESTATEMENT's default is compiled only where
                 the module's class (load_model) holds the attribute as the same kind and width in the layout the module
                 registers while the entry is in force — the one it names (a common attribute's width is that
                 layout's by the restatement rule) — one at an attribute the OEM's class appends, one the module holds as a
                 table is never compiled, said in the report (the document is not refused); the
                 compiled entry states the all-zero ones as ONE attribute mask, `zero_defaults`, and `defaults` the rest. They
                 are the class's initial image: nothing here lays them.
  the version  a document whose attributes carry the record's OMCC mask (`omcc_mask`: a Lantiq daemon's class
                 records — that daemon answers an attribute whose mask excludes the bit of the version it runs as absent) states
                 what its ONT shows AT A VERSION: every attribute is evaluated at the version the model states its ONT presents
                 (its cell 257.2: lib_dist.stated_omcc) by the module's own mapping (src/config_onu/co_pure.c's OMCC table, read
                 by omcc_rows — never a copy), and one its mask excludes is not compiled: absent, as the stock ONT answers it (a
                 list that is not whole states it absent too, never not read), its default not compiled, the entry's
                 `omcc_src` naming each with its mask and the version. The mask itself is never compiled. A masked document
                 and no version, or a version the module does not present, is refused by name; one document compiles at one
                 version (lib_dist.table_versions_ok refuses its models at two). An owner who types another version on his
                 unit still gets the attribute set of the model's own version (NOT BUILT: no data asks for it)

    gen_oem_classes.py --device NAME [--report]       the device's generated classes (JSON) / what was decided (text: the
                                                      report, every empty attribute list, every known-false entry carrying
                                                      attributes — for the MIB alone, or a kept class's restatement)
rc 0 · 1 a device or table that does not expand · 2 usage / unreadable input

LIMITS. The MIB template is ONE mode's (the G-010G-R's: the ALU-mode upload; its model states the cig mode's MIB not known):
on another maker's OLT the class set and the answers follow the mode the module re-registers into, the upload does not. The blank
OLT-G row is checked at all zero and all spaces (the template lines and the init the shipped models have); another template's
bytes there are not. "omcid's class" is the module's own class description (src/omcid/me_desc, read through
lib_dist.omcid_model); a class a handler group registers that the description lacks is not known here — the LOADER
(omcid_library.c, which compares with the registered class) refuses such an entry if it conflicts, never a silent replacement —
except a persona capability (a class the module has only as a class a persona states): its OEM layout comes out as a class of
its own and the loader takes it as the capability's restatement when the layouts agree. An OLT atom is a vendor id (equal / not equal, one value; several makers across one class's
rules) and a version range on the version's bytes from olt_version_at (one offset per class's rules); anything else the front end
must not emit.
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import json_source  # noqa: E402  (a table document as JSON, its keys ending in @ left out)


ME_DATA_MAX = 400     # src/omcid/omcid.h OMCID_ME_DATA_MAX: the bytes of attributes one ME holds (the loader's bound)


class Bad(Exception):
    pass



def _nm(t):
    """a table row's name for a report line: ours, else "unnamed" (a class the names table does not name)"""
    return t.get("name") or "unnamed"

def load_tables(name, pr=HERE):
    path = os.path.join(pr, "oem_tables", name + ".json")
    try:
        d = json_source.load(path)                            # (its keys ending in @, maintainers' notes, are no part of it)
    except (OSError, ValueError) as e:
        raise Bad("oem_tables/%s.json: %s" % (name, e))
    if d.get("format") != "oem-tables-1" or not isinstance(d.get("tables"), list):
        raise Bad("oem_tables/%s.json: not an oem-tables-1 document" % name)
    if not isinstance(d.get("defined_options"), list) or not d["defined_options"]:
        raise Bad("oem_tables/%s.json: no defined_options (the option types its stack treats as a defined attribute)" % name)
    if not isinstance(d.get("attrs_whole"), bool):
        raise Bad("oem_tables/%s.json: attrs_whole %s — the document states whether its attribute lists are whole: true (each "
                  "list is the firmware's class record) or false (what its front end saw the firmware act on)" % (
                      name, "absent" if "attrs_whole" not in d else "is %r, not true or false" % (d["attrs_whole"],)))
    if not isinstance(d.get("classes_whole"), bool):
        raise Bad("oem_tables/%s.json: classes_whole %s — the document states whether its rows are the stock ONT's whole "
                  "dispatch: true (its front end read the dispatcher from its entry to its not-supported rule) or false (the "
                  "rows are the class table it read)" % (
                      name, "absent" if "classes_whole" not in d else "is %r, not true or false" % (d["classes_whole"],)))
    return d


def load_model():
    """
    restatement rules' while the defaults read the appended one, so ME 310 attribute 7, a table the module registers, was left
    out of every restatement): {class: [layout, …]}, layout {n: (size, table, (read, write, set-by-create))}, through the one
    0xB4 layout a second one). entry() judges a restatement against EACH layout and names the one it fits (`layout`,
    absent = the first — what the loader compares it with, omcid_library.c one_class, and what the module registers while the
    entry is in force, omcid_layout_now), its defaults on that layout (_not_held: ruling 1)"""
    import lib_dist   # (beside this file; it imports this module only inside its functions)
    mdl = lib_dist.omcid_model()
    return {c: [{n: (s, f == "TBL", p) for n, (s, f, p) in lay.items()} for lay in lays] for c, lays in mdl.items()}


OMCC_TABLE = os.path.join(HERE, "..", "config_onu", "co_pure.c")
_OMCC = {}


def omcc_rows():
    """{version: bit} — the module's OMCC table read from its one home (co_pure.c, the rows between `omcc-rows-begin` and
    `omcc-rows-end`: what omcid runs at each version it presents, omcid_omcc_version_set). Bad when it cannot be read whole"""
    if not _OMCC:
        import re
        try:
            with open(OMCC_TABLE, encoding="utf-8") as f:
                src = f.read()
        except OSError as e:
            raise Bad("the module's OMCC table (src/config_onu/co_pure.c): %s" % e)
        m = re.search(r"/\* omcc-rows-begin \*/(.*?)/\* omcc-rows-end \*/", src, re.S)
        row = r"\{\s*0x([0-9A-Fa-f]{2})u\s*,\s*0x([0-9A-Fa-f]{1,4})u\s*\}"
        rows = re.findall(row, m.group(1)) if m else []
        if not rows or re.sub(r"[\s,]", "", re.sub(row, "", m.group(1))):
            raise Bad("the module's OMCC table (src/config_onu/co_pure.c, between omcc-rows-begin and omcc-rows-end) is not "
                      "readable as rows { 0xVVu, 0xBBBu }")
        vs = [(int(v, 16), int(b, 16)) for v, b in rows]
        for i, (v, _) in enumerate(vs):
            _OMCC[v] = vs[i][1]
    return _OMCC


def omcc_bit(v):
    """the attribute-mask bit the module runs at OMCC version v (omcc_rows); 0 = not a version it presents"""
    return omcc_rows().get(v, 0) if isinstance(v, int) and not isinstance(v, bool) else 0


def _omcc_mask(t, a):
    """attribute a's OMCC mask (`omcc_mask`: hex text as the Lantiq front end writes it, or a number) — Bad otherwise"""
    m = a["omcc_mask"]
    try:
        v = int(m, 16) if isinstance(m, str) else m
    except ValueError:
        v = None
    if not isinstance(v, int) or isinstance(v, bool) or not 0 < v <= 0xffff:
        raise Bad("class %d (%s) attribute %s: omcc_mask %r is no mask (hex text or a number 1-0xffff)" % (
            t["class"], t.get("name"), a.get("n"), m))
    return v


def masked(doc):
    """the document states attributes by OMCC version: one of its attributes carries `omcc_mask`"""
    return any("omcc_mask" in a for t in doc["tables"] for a in (t.get("attrs") or []))


def version_at(doc, name, omcc):
    """the version a document's masks are evaluated at, (version, bit) — None where the document carries no mask (the version
    decides nothing). omcc = the version the model states (its cell 257.2), None = it states none. Bad: a masked document and
    no version, or a version the module does not present"""
    if not masked(doc):
        return None
    if omcc is None:
        raise Bad("oem_tables/%s.json states its attributes by OMCC version (omcc_mask: what its ONT shows at a version), and the "
                  "model states no version its ONT presents (cell 257.2) — the masks cannot be evaluated: state the cell" % name)
    b = omcc_bit(omcc)
    if not b:
        raise Bad("oem_tables/%s.json states its attributes by OMCC version, and the model's cell 257.2 is %r — not a version the "
                  "module presents (128-134, 150, 160-164, 176-180): the masks cannot be evaluated at it" % (name, omcc))
    return (omcc, b)


def at_version(t, at):
    """(table t AS ITS ONT SHOWS IT at the version `at` = (version, bit) — its list without an attribute whose OMCC mask excludes
    the bit —, [(n, mask)] of those taken out); t itself and [] where at is None or the list was not read"""
    if at is None or not isinstance(t.get("attrs"), list):
        return t, []
    gone = [(a["n"], _omcc_mask(t, a)) for a in t["attrs"] if "omcc_mask" in a]
    gone = [(n, m) for n, m in gone if not m & at[1]]
    if not gone:
        return t, []
    out = {n for n, _ in gone}
    return dict(t, attrs=[a for a in t["attrs"] if a["n"] not in out]), gone


NONE, OTHER = None, "\x01other"
VERSION_BYTES = 14   # OLT-G attribute 3 (G.988 9.12.2): the version the atoms test bytes of
BLANKS = (b"\0" * VERSION_BYTES, b" " * VERSION_BYTES)


def _vb(h, n):
    return bytes.fromhex(h).ljust(n, b"\0")


def _at(atom):
    """the byte offset an olt_version atom tests at (into the OLT version's bytes): `olt_version_at`, default 0"""
    return int(atom.get("olt_version_at", 0))


def _atom_ok(atom, vendor, version):
    """vendor: NONE (not identified), OTHER (identified, none of the named ones) or the 4 characters"""
    if "olt_identified" in atom and (vendor is not NONE) != atom["olt_identified"]:
        return False
    if "olt_vendor" in atom and vendor != atom["olt_vendor"]:
        return False
    if "olt_vendor_not" in atom and vendor == atom["olt_vendor_not"]:
        return False
    if "olt_version" in atom:
        lo, hi = atom["olt_version"]
        n, off = len(bytes.fromhex(lo)), _at(atom)
        if not (bytes.fromhex(lo) <= version[off:off + n] <= bytes.fromhex(hi)):
            return False
    return True


def holds(conj, vendor, version):
    return all(_atom_ok(a, vendor, version) for a in (conj if isinstance(conj, list) else [conj]))


def table_on(t, vendor, version):
    ow = t.get("on_when")
    return ow is None or any(holds(conj, vendor, version) for conj in ow)


def _atoms(tl, modes):
    """every atom of the class's tables' rules and of the device's modes (a mode's `when` is one conjunction: one atom may carry
    a vendor and a version test together)"""
    for t in tl:
        for conj in t.get("on_when") or []:
            for a in conj:
                yield a
    for m in modes:
        if m.get("when"):
            yield m["when"]


def points(tl, modes):
    """([(vendor kind, lo, hi)], n, off): every vendor kind (not identified · each vendor an atom names · any other) x every
    version range the atoms distinguish (n bytes at offset off; n 0 = no version atom: one range); one byte offset for every
    version test of one class's rules"""
    vendors, cuts, n, offs = set(), set(), 0, set()
    for a in _atoms(tl, modes):
        for k in ("olt_vendor", "olt_vendor_not"):
            if k in a:
                vendors.add(a[k])
        if "olt_version" in a:
            n = max(n, len(bytes.fromhex(a["olt_version"][0])))
            offs.add(_at(a))
    if len(offs) > 1:
        raise Bad("version tests at more than one byte offset in one class's rules (%s)" % sorted(offs))
    off = offs.pop() if offs else 0
    if off + n > VERSION_BYTES:
        raise Bad("a version test past the OLT version's %d bytes (offset %d, %d bytes)" % (VERSION_BYTES, off, n))
    for a in _atoms(tl, modes):
        if "olt_version" in a:
            lo, hi = (int.from_bytes(_vb(x, n), "big") for x in a["olt_version"])
            cuts.add(lo)
            cuts.add(hi + 1)
    top = 1 << (8 * n) if n else 1
    pts = sorted({0, top} | {c for c in cuts if 0 < c < top})
    return [(v, lo, hi - 1) for v in [NONE] + sorted(vendors) + [OTHER] for lo, hi in zip(pts, pts[1:])], n, off


def _ver(v, n, off, fill=b"\0"):
    """an OLT version whose tested bytes hold v (the rest `fill`)"""
    b = bytearray(fill * VERSION_BYTES)
    if n:
        b[off:off + n] = v.to_bytes(n, "big")
    return bytes(b)


def mode_at(modes, vendor, version):
    """the index of the mode an OLT identity (the KEPT record) gives: the first whose `when` holds, else the last"""
    for i, m in enumerate(modes):
        if "when" not in m or holds(m["when"], vendor, version):
            return i
    raise Bad("modes: no unconditional last mode")


def _stds(t):
    """
    parser's tables of several OLT makers point to)"""
    return set(t["std"]) if isinstance(t["std"], list) else {t["std"]}


def _winner(tl, mode, vendor, version):
    """the class's table in force: the first, in index order, of the mode's std types and on at the row's release"""
    std = set(mode["std_types"])
    return next((t for t in tl if _stds(t) & std and table_on(t, vendor, version)), None)


def variants(tl, modes):
    """[(table | None = the class is not the stack's there, mode name | None, version condition | None)] in evaluation order:
    per mode, the release variants that are not the mode's commonest table, then the mode's commonest when it is not the
    default; last the default (the commonest table of every mode) with neither; [] = the class is in no mode"""
    pts, n, off = points(tl, modes)
    ranges = sorted({(lo, hi) for _, lo, hi in pts})
    cell = {}

    def put(mi, r, w, why):
        if (mi, r) in cell and cell[(mi, r)] is not w:
            raise Bad("class %d: in mode %s the OLT-G row's %s gives another table than the mode's OLTs (a release variant "
                      "of a mode reads the version alone)" % (tl[0]["class"], modes[mi]["name"], why))
        cell[(mi, r)] = w

    for v, lo, hi in pts:
        if v is NONE:
            continue   # (not identified: the row is blank, below)
        mi = mode_at(modes, v, _ver(lo, n, off))
        w = _winner(tl, modes[mi], v, _ver(lo, n, off))
        if mode_at(modes, v, _ver(hi, n, off)) != mi or _winner(tl, modes[mi], v, _ver(hi, n, off)) is not w:
            raise Bad("class %d: a region's ends disagree (the rules cut inside it)" % tl[0]["class"])
        put(mi, (lo, hi), w, "maker")
    for mi in range(len(modes)):
        for blank in BLANKS:
            bv = int.from_bytes(blank[off:off + n], "big") if n else 0
            r = next(x for x in ranges if x[0] <= bv <= x[1])
            put(mi, r, _winner(tl, modes[mi], NONE, blank), "blank release")
    if all(w is None for w in cell.values()):
        return []

    def key(w):
        return None if w is None else w["index"]

    def commonest(ws):
        counts = {}
        for w in ws:
            counts[key(w)] = counts.get(key(w), 0) + 1
        k = max(counts, key=lambda k: (counts[k], k is not None, -(k or 0)))
        return next(w for w in ws if key(w) == k)

    dflt = commonest([cell[c] for c in sorted(cell, key=lambda c: (c[0], c[1]))])
    out = []
    for mi, m in enumerate(modes):
        mine = [(r, cell[(mi, r)]) for r in ranges if (mi, r) in cell]
        if all(w is dflt for _, w in mine):
            continue
        md = commonest([w for _, w in mine])
        cur = None
        for (lo, hi), w in mine:
            if w is md:
                cur = None
                continue
            if cur and cur[0] is w:
                cur[2] = hi   # (an adjacent range of the same table, or one only a gap no OLT of the mode reaches between)
                continue
            cur = [w, lo, hi]
            out.append((m["name"], cur))
        if md is not dflt:
            out.append((m["name"], [md, None, None]))
    res = []
    for name, (w, lo, hi) in out:
        c = None
        if lo is not None and n and not (lo == 0 and hi == (1 << (8 * n)) - 1):
            c = {"olt_version": ["%0*x" % (2 * n, lo), "%0*x" % (2 * n, hi)]}
            if off:
                c["olt_version_at"] = off
        res.append((w, name, c))
    return res + [(dflt, None, None)]


# ------------------------------------------------------------------------------------------------------------- one entry
ACCESS_WORDS = {(True, False, False): "R", (True, True, False): "RW", (True, True, True): "RWS", (True, False, True): "RS",
                (False, True, False): "W", (False, False, False): "-", (False, True, True): "WS"}


PROPS = ("read", "write", "sbc")


def _unread(a):
    """the properties of attribute a its front end did not read: null (true / false are what it read)"""
    return [k for k in PROPS if k in a and a[k] is None]


def _held(a, t, defined_opts):
    """
    define (read, not null), a Create's content carries it (sbc true) and the OLT creates the class: the compile keeps it in the
    entry and names it `unsupported`. Any other attribute outside the defined options is left out (no content carries it)"""
    o = a.get("option")
    return isinstance(o, int) and not isinstance(o, bool) and o not in defined_opts and a.get("sbc") is True and \
        t.get("created_by") == "olt"


def _access(a):
    """
    a combination with no word is refused, and so is a property not read (entry() settles a null one first)"""
    if _unread(a):
        raise Bad("attribute %s (%s): %s not read — no access word is made of what was not read" % (
            a.get("n"), a.get("name"), " / ".join(_unread(a))))
    k = (bool(a.get("read", True)), bool(a["write"]), bool(a["sbc"]))
    if k not in ACCESS_WORDS:
        raise Bad("attribute %s (%s): read %s / write %s / set-by-create %s — no access word for that combination" % (
            a.get("n"), a.get("name"), k[0], k[1], k[2]))
    return ACCESS_WORDS[k]


def entry(t, mode, when, model, template, rep, defined_opts, whole=True, at=None):
    """the classes entry of table t in mode `mode` (None: every mode) and release `when` (None: every release; None returned: left
    out — rep says why); defined_opts = the document's `defined_options`; model = the module's classes in load_model()'s form
    (a planted one in a test): the restatement rules read the class's first layout, its defaults every layout; whole = the
    document's `attrs_whole` (expand() passes it; a direct caller reading a class record — a test's planted tables, the
    Lantiq front end's own check — leaves it true); at = the version the document's OMCC masks are evaluated at (version_at;
    None: none evaluated — a document without masks, or a caller laying out a record as written)"""
    cls = t["class"]
    if "attrs" not in t:
        raise Bad("class %d (%s): no `attrs` member in its table (a list as read — empty: the class has none —, or null: not "
                  "read)" % (cls, t.get("name")))
    set_read = t["attrs"] is not None
    if not set_read:
        if not model.get(cls):
            rep.append("class %d (%s): not compiled: its attributes were not read (omcid does not model the class, so no "
                       "layout stands for it)" % (cls, _nm(t)))
            return None
        rep.append("class %d (%s): its attributes were not read — the module's own attribute set stands" % (cls, _nm(t)))
        t = dict(t, attrs=[], defaults={})
    elif not isinstance(t["attrs"], list):
        raise Bad("class %d (%s): `attrs` %r is no list (a list as read, or null: not read)" % (cls, _nm(t), t["attrs"]))
    elif not t["attrs"] and _keeps(cls):
        raise Bad("class %d (%s): its table lists NO attribute, and the module keeps this class (its own code makes or drives "
                  "it: the line is provisioned through it) — under this table the OLT would be shown none of its attributes "
                  "and every service through it would be lost. Write the attributes the firmware's table holds, or null where "
                  "the front end did not read them" % (cls, _nm(t)))
    named = {a["n"] for a in t["attrs"]}
    t, gone = at_version(t, at)
    held = {a["n"] for a in t["attrs"] if _held(a, t, defined_opts)}
    unread_opt = sorted(a["n"] for a in t["attrs"] if a["option"] is None and a["n"] <= 16)
    defined = [a for a in t["attrs"] if a["option"] in defined_opts or a["n"] in held]
    gone_opt = [a for a in t["attrs"] if a["n"] <= 16 and a["n"] not in held and a["option"] is not None and
                a["option"] not in defined_opts]
    if gone_opt:
        rep.append("class %d (%s): attribute(s) %s left out — support word(s) %s outside the stack's defined options, and no "
                   "Create's content carries %s (%s): the stock ONT answers no Get or Set of %s" % (
                       cls, _nm(t), [a["n"] for a in gone_opt], sorted({a["option"] for a in gone_opt}),
                       "it" if len(gone_opt) == 1 else "them",
                       "a class the ONU makes" if t.get("created_by") != "olt" else "not set by create",
                       "it" if len(gone_opt) == 1 else "them"))
    if gone:
        why = "attribute(s) %s absent at OMCC version %d (bit %#x): their OMCC masks %s exclude it — the stock ONT answers " \
              "them as absent" % (", ".join(str(n) for n, _ in gone), at[0], at[1], ", ".join("%#x" % m for _, m in gone))
        rep.append("class %d (%s): %s" % (cls, _nm(t), why))
    if any(a["n"] > 16 for a in defined):
        # an attribute mask has 16 bits: past them no OMCI message reaches one (libmib's own internal tables carry more)
        rep.append("class %d (%s): attributes %s past 16 — no OMCI mask reaches them, left out" % (
            cls, _nm(t), [a["n"] for a in defined if a["n"] > 16]))
        defined = [a for a in defined if a["n"] <= 16]
    if any(a["size"] is not None and a["size"] < 1 for a in defined):
        rep.append("class %d (%s): attribute(s) %s of size 0 (no row size) — left out" % (
            cls, _nm(t), [a["n"] for a in defined if a["size"] is not None and a["size"] < 1]))
        defined = [a for a in defined if a["size"] is None or a["size"] >= 1]
    pm = bool(t.get("pm"))
    e = {"class": cls}
    if "name" in t:   # (a row of a class the names table does not name has none: the reader shows its number)
        e["name"] = _nm(t)
    if mode:
        e["mode"] = mode
    if when:
        e["when"] = when
    if "actions" not in t:
        raise Bad("class %d (%s): no `actions` member in its table (an integer as read, or null: not read)" % (cls, _nm(t)))
    w = t["actions"]
    if w is not None and (not isinstance(w, int) or isinstance(w, bool) or not 0 <= w < 1 << 31):
        raise Bad("class %d (%s): `actions` %r is no word (an integer 0-0x7fffffff as read, or null: not read)" % (
            cls, _nm(t), w))
    e["actions"] = w
    lays = model.get(cls) or []
    clashes = [_clash(defined, lay) for lay in lays]
    fits = [i for i, c in enumerate(clashes) if not c]
    fit = fits[0] if fits else None
    mod = lays[fit] if fit is not None else (lays[0] if lays else None)
    unsized = [a["n"] for a in defined if a["size"] is None]
    if unsized and mod is None:
        rep.append("class %d (%s): no wire size read for attribute(s) %s — a class of its own needs every size: left out" % (
            cls, _nm(t), unsized))
        return None
    if unsized:
        known = [n for n in unsized if n in mod]
        if known:
            rep.append("class %d (%s): no wire size read for attribute(s) %s — omcid's sizes" % (cls, _nm(t), known))
        defined = [dict(a, size=mod[a["n"]][0]) if a["size"] is None and a["n"] in mod else a for a in defined]
    replaces = False
    if mod is not None:
        if fit is None:
            if len(lays) > 1:
                why = "it fits none of omcid's %d layouts — attributes of another size: %s" % (len(lays), "; ".join(
                    "layout %d %s" % (i + 1, c) for i, c in enumerate(clashes)))
            else:
                why = "attribute %s differ in size" % clashes[0]
            if not template:
                rep.append("class %d (%s): another class than omcid's (%s) — left out: only a model that gives the class's "
                           "instances replaces omcid's" % (cls, _nm(t), why))
                return None
            replaces = True
            e["replaces"] = True
        else:
            if len(fits) > 1:
                rep.append("class %d (%s): fits omcid's layouts %s — restates the first of them" % (
                    cls, _nm(t), [i + 1 for i in fits]))
            if fit:
                e["layout"] = fit + 1
            nosize = [a["n"] for a in defined if a["n"] not in mod and a["size"] is None]
            tables = [a["n"] for a in defined if a["n"] not in mod and a["size"] is not None and a["type"] == "table"]
            if nosize:
                rep.append("class %d (%s): no wire size read for attribute(s) %s omcid's class lacks — left out (nothing "
                           "to append)" % (cls, _nm(t), nosize))
            if tables:
                rep.append("class %d (%s): table attribute(s) %s omcid's class lacks — left out (no row store to append "
                           "them to)" % (cls, _nm(t), tables))
            defined = [a for a in defined if a["n"] not in nosize and a["n"] not in tables]
            noprop = [a["n"] for a in defined if a["n"] not in mod and _unread(a)]
            if noprop:
                rep.append("class %d (%s): read / write / set-by-create not read for attribute(s) %s omcid's class lacks — "
                           "left out (no property of omcid's to take)" % (cls, _nm(t), noprop))
            defined = [a for a in defined if a["n"] not in noprop]
    own = mod is None or replaces
    if own and any(a["size"] is None for a in defined):
        rep.append("class %d (%s): replaces omcid's class, but no wire size was read for attribute(s) %s — left out" % (
            cls, _nm(t), [a["n"] for a in defined if a["size"] is None]))
        return None
    unread = [a["n"] for a in defined if _unread(a)]
    if own and unread:
        rep.append("class %d (%s): %s — but read / write / set-by-create not read for attribute(s) %s: left out" % (
            cls, _nm(t), "another class than omcid's" if replaces else "a class of its own", unread))
        return None
    if own and t.get("created_by") == "olt":
        sbc_unread = [a["n"] for a in t["attrs"] if a["option"] is None and a.get("sbc") is True and a["n"] <= 16]
        if sbc_unread:
            one = len(sbc_unread) == 1
            raise Bad("class %d (%s): %s the OLT creates, and the support word (option) of attribute(s) %s, set by create, was "
                      "not read — its Create's content carries %s, so no layout without %s can lay it. Read the option (an "
                      "integer as the firmware's record holds it)" % (
                          cls, _nm(t), "another class than omcid's" if replaces else "a class of its own", sbc_unread,
                          "it" if one else "them", "it" if one else "them"))
    if own and unread_opt:
        rep.append("class %d (%s): %s — the support word (option) of attribute(s) %s was not read: not laid out" % (
            cls, _nm(t), "another class than omcid's" if replaces else "a class of its own", unread_opt))
    if unread:
        rep.append("class %d (%s): read / write / set-by-create not read for attribute(s) %s — omcid's" % (
            cls, _nm(t), unread))
        defined = [dict(a, **{k: mod[a["n"]][2][PROPS.index(k)] for k in _unread(a)}) for a in defined]
    attrs = []
    for a in defined:
        x = {"n": a["n"], "name": a["name"], "size": a["size"]} if "name" in a else {"n": a["n"], "size": a["size"]}
        x["access"] = _access(a)
        if a["type"] == "table":
            x["table"] = True
        attrs.append(x)
    uns = [a["n"] for a in defined if a["n"] in held]
    if own and sum(a["size"] for a in defined) > ME_DATA_MAX:
        rep.append("class %d (%s): %d bytes of attributes, omcid's ME holds %d — left out" % (
            cls, _nm(t), sum(a["size"] for a in defined), ME_DATA_MAX))
        return None
    if not set_read:
        return e   # (no attrs: the module's attribute set, access and defaults stand — the loader's entry of a modelled class)
    e["attrs"] = attrs
    if uns:
        e["unsupported"] = uns
        rep.append("class %d (%s): attribute(s) %s held unsupported (set by create, outside the stack's defined options) — a "
                   "Create's content carries them, no Get, Set or upload reaches them" % (cls, _nm(t), uns))
    if gone:
        e["omcc_src"] = why
    if not whole and own:
        rep.append("class %d (%s): a class of its own laid out from what its front end saw the firmware act on (the "
                   "document's lists are not whole) — stored, not driven by the module" % (cls, _nm(t)))
    elif not own:
        nr = sorted({n for n in mod if n not in named and not whole} |   # (one its mask takes out was read: stated absent)
                    {n for n in unread_opt if n in mod})
        if [n for n in unread_opt if n not in mod]:
            rep.append("class %d (%s): the support word (option) of attribute(s) %s omcid's class lacks was not read — left "
                       "out" % (cls, _nm(t), [n for n in unread_opt if n not in mod]))
        if nr:
            e["not_read"] = nr
            rep.append("class %d (%s): attribute(s) %s not read (%s) — omcid's own stand, none stated absent" % (
                cls, _nm(t), nr, "the document's lists are not whole" if not whole else "their support word"))
    nu = [a["n"] for a in defined if a.get("upload") is False and a["type"] != "table" and a["n"] not in held]
    if nu:
        e["not_uploaded"] = nu
    if own:
        if t["created_by"] == "olt":
            e["creatable"] = True
        xpm = {a["n"]: a["size"] for a in defined if a["n"] in (1, 2)} == {1: 1, 2: 16}
        if pm and any(a["type"] == "table" for a in defined):
            rep.append("class %d (%s): a PM class with a table attribute — kept as a stored class (the PM group carries no "
                       "table)" % (cls, _nm(t)))
        elif pm and xpm:
            rep.append("class %d (%s): a PM class of the extended layout (attribute 2 a 16-byte control block) — kept as a "
                       "stored class (the PM group counts a 2-byte threshold data id)" % (cls, _nm(t)))
        elif pm:
            sz = {a["n"]: a["size"] for a in defined}
            if sz.get(1) != 1 or sz.get(2) != 2 or not e.get("creatable"):
                raise Bad("class %d (%s): a PM class needs attribute 1 of 1 byte (the interval end time), attribute 2 of 2 bytes "
                          "(the threshold data id) and to be created by the OLT — its table has %s and is %s. The module's "
                          "loader refuses such a class with every model of the library: correct the table (null where its "
                          "attributes were not read)" % (
                              cls, _nm(t), ", ".join("attribute %d of %s byte(s)" % (n, sz[n]) for n in sorted(sz)[:3])
                              or "no attribute", "created by the OLT" if e.get("creatable") else "created by the ONU"))
            e["pm"] = True
    e.update(entry_defaults(t, defined, rep, None if own else mod))
    return e


def _clash(defined, lay):
    """
    layout `lay` ({n: (size, table, props)}): a common attribute of another wire size — a table on either side and a size not
    read compare nothing"""
    return [a["n"] for a in defined if a["n"] in lay and not lay[a["n"]][1] and a["type"] != "table" and
            a["size"] is not None and lay[a["n"]][0] != a["size"]]


def _not_held(a, lay):
    """
    RULING 1): the module's class has it, as the same kind (never a table where the OEM states a value) and the same width, in
    the layout it registers while the entry is in force — the one the restatement NAMES (`lay`). The width needs no
    test of its own here: a restatement's common attribute IS of its layout's width (another size is a clash: entry() makes
    the entry another class, or names another layout)"""
    m = lay.get(a["n"])
    if m is None:
        return "the module's class does not have (an attribute the OEM's class appends)"
    if m[1]:
        return "the module's class holds as a table"
    return None


def entry_defaults(t, listed, rep, module=None):
    """
    the document's default of EVERY attribute the entry LISTS (`listed`: its attrs, each at the entry's size), a class omcid
    models included (a restatement) and a zero one included: the image the entry's instances start from. A DEFAULT'S WIDTH IS
    ITS ENTRY'S: one of another number of bytes than the entry's attribute, one at a table attribute (a row store holds no single
    value) or one that is not hex refuses the document (Bad: a broken document). A default at an attribute the entry does not
    list (not defined under the document's options, past 16, of no size, left out) is not the class's image: never compiled, said
    in rep.
    RULING 1: WHAT THE MODULE'S CLASS CANNOT HOLD IS LEFT OUT AND REPORTED — `module` = the module's layout a
    RESTATEMENT is laid on ({n: (size, table, …)}: the one the entry names, which the module registers while the entry
    is in force; None = a class of its own or one that replaces omcid's: its own layout governs):
    a default is compiled only where that layout holds the attribute, as the same kind and width; any other (an attribute the
    OEM's class appends; one the module holds as a table; another width) is never compiled, said in rep — the document is not
    refused (the OEM's table is what it is; the module's layout differs).
    RULING 2: ALL-ZERO DEFAULTS ARE ONE MASK — -> {"defaults": [{n, hex}] of the defaults with a non-zero byte,
    "zero_defaults": the attribute mask (OMCI numbering: attribute n = 0x8000 >> (n - 1)) of those whose bytes are all zero},
    each member only where it has one. The source document states every default explicitly (its evidence); this is the form
    lib_dist.py compiles for the unit, the loader expands the mask into the same image (omcid_library.c one_class)"""
    dl, zero, have, by = [], 0, t.get("defaults") or {}, {a["n"]: a for a in listed}
    for k in sorted(have, key=lambda k: int(k) if str(k).isdigit() else -1):
        h = have[k]
        a = by.get(int(k)) if str(k).isdigit() else None
        if a is None:
            rep.append("class %d (%s): a default at attribute %s, which the class entry does not list — not compiled" % (
                t["class"], _nm(t), k))
            continue
        if a["type"] == "table":
            raise Bad("class %d (%s) attribute %s: a default at a table attribute (no single value to lay)" % (
                t["class"], _nm(t), k))
        if not isinstance(h, str) or len(h) != 2 * a["size"] or any(c not in "0123456789abcdefABCDEF" for c in h):
            raise Bad("class %d (%s) attribute %s: default %r is not %d byte(s) of hex (the entry's size)" % (
                t["class"], _nm(t), k, h, a["size"]))
        why = _not_held(a, module) if module is not None else None
        if why:
            rep.append("class %d (%s): a default at attribute %s, which %s — not compiled" % (t["class"], _nm(t), k, why))
            continue
        if h.strip("0"):
            dl.append({"n": a["n"], "hex": h})
        else:
            zero |= 0x8000 >> (a["n"] - 1)
    out = {}
    if dl:
        out["defaults"] = dl
    if zero:
        out["zero_defaults"] = zero
    return out


MODE_ATOMS = ("olt_identified", "olt_vendor", "olt_vendor_not", "olt_version", "olt_version_at")
NAME_CHARS = "abcdefghijklmnopqrstuvwxyz0123456789_"


def check_modes(modes, what, std=True, least=1):
    """
    `when` of the mode atoms (MODE_ATOMS), the last unconditional; std = each states its `std_types` (a table document's: the
    OEM's OLT-to-table rule) — a model's or an engine's state the name and the condition alone. Bad otherwise"""
    keys = {"name", "when", "std_types", "src"} if std else {"name", "when", "src"}
    ok = isinstance(modes, list) and least <= len(modes) <= 8 and all(
        isinstance(m, dict) and not set(m) - keys and (not std or isinstance(m.get("std_types"), list)) and
        isinstance(m.get("name"), str) and 0 < len(m["name"]) <= 16 and all(c in NAME_CHARS for c in m["name"]) and
        ("when" not in m or (isinstance(m["when"], dict) and m["when"] and not set(m["when"]) - set(MODE_ATOMS)))
        for m in modes)
    if not ok or any("when" not in m for m in modes[:-1]) or "when" in modes[-1] or len({m["name"] for m in modes}) != len(modes):
        raise Bad("%s: modes [{\"name\", \"when\": {%s}%s}, ..., {\"name\"%s}] expected: %d-8 modes, each named (a-z, 0-9, _; at "
                  "most 16, distinct), the last unconditional" % (what, " / ".join(MODE_ATOMS), ", \"std_types\"" if std else "",
                                                                     ", \"std_types\"" if std else "", least))
    return modes


def modes_of(doc, name):
    """the document's `modes` — which table std types its stack answers for which OLT (the OEM firmware's own rule, written by
    its front end), each NAMED (a class entry, a MIB text section and the status name it), the first `when` that holds on the kept OLT, the last unconditional"""
    return check_modes(doc.get("modes"), "oem_tables/%s.json" % name)


def compiled_modes(name, pr=HERE):
    """
    = one mode (the OLT does not choose: nothing depends on it)"""
    modes = modes_of(load_tables(name, pr), name)
    if len(modes) < 2:
        return None
    return [{k: m[k] for k in ("name", "when") if k in m} for m in modes]


def record_layout(tl, defined_opts, whole=True, at=None):
    """
    (every attribute it defines, its own size and access; omcid's class not consulted): what a class a row states carries in a
    mode no table of which holds it (the class registered FOR THE MIB ALONE) — with that record's defaults, the
    image its instances start from, by entry_defaults' rule. -> {attrs, defaults / zero_defaults where it has them}. Bad where
    the record cannot be laid out"""
    rep = []
    e = entry(tl[0], None, None, {}, True, rep, defined_opts, whole, at)
    if e is None:
        raise Bad("class %d (%s): a row states it and its record cannot be laid out for the MIB alone — %s" % (
            tl[0]["class"], _nm(tl[0]), "; ".join(rep) or "no attributes"))
    return {k: e[k] for k in ("attrs", "unsupported", "defaults", "zero_defaults") if k in e}


def _keeps(c):
    """the module keeps class c — THE ONE PREDICATE, mib_rows.keeps: engine-owned, module-made, a handler
    group's"""
    import mib_rows   # (this directory: the module's own, as lib_dist reads it)
    return mib_rows.keeps(c)


def restated(tl, model, defined_opts, rep, whole=True, at=None):
    """
    the class — the RESTATEMENT of its first record (entry(), as in a mode whose table holds it: the OEM's attribute set and
    access words at the module's sizes, its defaults at the module's widths; never a layout of its own), so a row's instance in
    a mode whose tables lack the class starts from the table's defaults as in every other mode. A record that does not restate
    the module's class (another layout) carries nothing: the known-false entry stays bare, said. Under a document whose lists
    they are}"""
    r = entry(tl[0], None, None, model, False, rep, defined_opts, whole, at)
    if r is None:
        rep.append("class %d (%s): the module keeps it, and its record does not restate the module's class — the entry where no "
                   "table of a mode holds it carries no attribute" % (tl[0]["class"], _nm(tl[0])))
        return {}
    left = sorted(set(r) - {"class", "name", "actions", "attrs", "not_read", "unsupported", "defaults", "zero_defaults",
                            "layout"})
    if left:
        rep.append("class %d (%s): %s of its record not carried where no table of a mode holds it (the class is not the "
                   "stack's there)" % (tl[0]["class"], _nm(tl[0]), ", ".join(left)))
    return {k: r[k] for k in ("attrs", "not_read", "unsupported", "defaults", "zero_defaults", "layout") if k in r}


def expand(ref, pr=HERE, model=None, template=True, alone=frozenset(), omcc=None):
    """(known_classes, [classes entries], report lines) of a device's `oem_tables` reference {file}: the table document, its
    True = every class (a model with a MIB text: a template device, as built), else a set of class ids (the classes a row model
    states; empty: none). The OEM's class of another layout than omcid's REPLACES omcid's (`replaces`) only for such a class.
    alone: the classes the model's ROWS give instances of — in each `known` false entry (a mode no table of which holds it) and,
    where no mode's table holds it at all, in one `known` false entry of every mode, each carries its record: as the class's
    own layout (record_layout) — the class registered there FOR THE MIB ALONE —, or, a class THE MODULE KEEPS (mib_rows.keeps),
    as the restatement of the module's class (restated: never a layout of its own). Any other `known` false entry
    stays bare (a text model's entries do not move). omcc: the OMCC version the model states its ONT presents (its cell 257.2;
    """
    if not isinstance(ref, dict) or set(ref) - {"file", "src"} or not isinstance(ref.get("file"), str):
        raise Bad("oem_tables: {\"file\": \"<image>\"} expected (the OLT-to-table modes are the table document's)")
    doc = load_tables(ref["file"], pr)
    model = load_model() if model is None else model   # (a planted one: a test)
    modes = modes_of(doc, ref["file"])
    by = {}
    for t in sorted(doc["tables"], key=lambda t: (t["index"], t["class"])):
        by.setdefault(t["class"], []).append(t)
    rep, out, known = [], [], []
    defined = set(doc["defined_options"])
    whole = doc["attrs_whole"]
    at = version_at(doc, ref["file"], omcc)
    for cls in sorted(by):
        vs = variants(by[cls], modes)
        if vs:
            known.append(cls)
        tpl = template is True or cls in template
        alone_c = cls in alone
        if not vs and alone_c:
            vs = [(None, None, None)]   # (a class a row states that no mode's table holds: the MIB alone in every mode)
        for t, mode, when in vs:
            if t is None:
                # the class is not the stack's in this mode / release (its mode has no table of it): an unknown class there
                e = {"class": cls, "known": False}
                if mode:
                    e["mode"] = mode
                if when:
                    e["when"] = when
                if alone_c and _keeps(cls):
                    e.update(restated(by[cls], model, defined, rep, whole, at))
                elif alone_c:
                    e.update(record_layout(by[cls], defined, whole, at))
            else:
                e = entry(t, mode, when, model, tpl, rep, defined, whole, at)
            if e is not None:
                out.append(e)
    return known, out, rep


def main(argv):
    if len(argv) not in (3, 4) or argv[1] != "--device" or (len(argv) == 4 and argv[3] != "--report"):
        print(__doc__.split("\n\n")[3] if len(__doc__.split("\n\n")) > 3 else "usage", file=sys.stderr)
        return 2
    try:
        import lib_dist
        dev, mod = lib_dist.source_device(argv[2], HERE)
        ref = {"file": mod["tables"]["document"]} if "tables" in mod else None
        import lib_dist   # (the classes the model gives: its text's every class, its rows' — lib_dist.template_of)
        tpl, alone = lib_dist.template_of(mod, HERE)
        known, cl, rep = expand(ref, template=tpl, alone=alone, omcc=lib_dist.stated_omcc(mod))
    except (OSError, ValueError) as e:
        print("gen_oem_classes: %s" % e, file=sys.stderr)
        return 2
    except Bad as e:
        print("gen_oem_classes: %s" % e, file=sys.stderr)
        return 1
    if len(argv) == 4:
        mdl = load_model()
        print("%s: %d classes in its mode, %d entries (%d variants), %d PM classes, %d restating omcid's, %d replacing" % (
            argv[2], len(known), len(cl), sum(1 for e in cl if "when" in e or "mode" in e), sum(1 for e in cl if e.get("pm")),
            sum(1 for e in cl if not e.get("replaces") and e["class"] in mdl),
            sum(1 for e in cl if e.get("replaces"))))
        if ref:
            print("  attribute lists: %s" % ("whole — an attribute a list lacks is one the stock class lacks" if
                                             load_tables(ref["file"])["attrs_whole"] else
                                             "NOT whole — an attribute a list lacks was not read; %d restated entr%s carry "
                                             "not_read" % (sum(1 for e in cl if "not_read" in e),
                                                           "y" if sum(1 for e in cl if "not_read" in e) == 1 else "ies")))
        for r in rep:
            print("  " + r)
        doc = load_tables(ref["file"]) if ref else {"tables": []}
        for t in sorted(doc["tables"], key=lambda t: (t["class"], t["index"])):
            if t.get("attrs") == []:
                print("  empty attribute list: class %d (%s), table %s%s" % (t["class"], _nm(t), t["index"],
                                                                           " — the module keeps it" if _keeps(t["class"]) else ""))
        for e in cl:
            if e.get("known") is False and "attrs" in e:
                print("  %s: class %d%s, attributes %s" % (
                    "restated where its tables lack it (the module keeps it)" if _keeps(e["class"]) else "for the MIB alone",
                    e["class"], " mode %s" % e["mode"] if "mode" in e else "", [a["n"] for a in e["attrs"]]))
        return 0
    json.dump({"known_classes": known, "classes": cl}, sys.stdout, indent=1)
    print()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
