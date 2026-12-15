#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""profile_fields_src.py — THE reader of the identity's tables' SOURCE (src/common/profile_fields.h: PROFILE_POLICY[], the policy
vocabulary — the slots, their words, the behaviours, `unsupported`'s words —, and PROFILE_FACTS[], the fact kinds; that header is
both their one home) for the host programs that need them WITHOUT a build: the library compiler (src/presets/lib_dist.py: the
vocabulary a policy speaks), the profile schema's generator and the tools that name a fact kind. None of them keeps a list of
its own.

    profile_fields_src.py [HEADER] [--json] [--selftest]     the rows (one line each: name role words|form), or JSON;
                                                              rc 0 / 2 BROKEN / 3 usage

As a library: texts(text=None) -> every text a page shows from the tables, each once; fields(text=None) -> PROFILE_FIELDS' rows
(dicts by FIELD_COLS); facts(text=None) -> PROFILE_FACTS' rows in the table's order — the kinds, index = the kind (dicts kind name
help sw; fewer than MIN_FACTS = Broken); switch_kinds(text=None) -> the KINDs a switch of the custom profile may name, in the
grammar's order (the `sw` kinds, then every PROFILE_FIELDS row with a cell: omng_prof_rows.c omng_prow_switch_word);
policy(text=None) -> [row] in the table's order (fewer than MIN_ROWS rows read, a designator that is not the row's own name, or a
role out of the table's order = Broken); vocabulary(rows=None) -> {slots: [(name, (words…))], behaviours: (names…), unsupported:
(words…)}. A policy row is a dict: name role group title (str) · words, labels (lists of str; [] for a row with a form) · form,
help (str or None) · line (the row's line in the header).
LIMITATIONS: it reads the C grammar the table uses — `[PP_NAME] = { … }` rows of string literals (adjacent ones joined) and
NULL — and raises Broken on anything else, never guesses; it reads the SOURCE: what a build compiled is the loader's (the
unit tests load the library through it)."""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
HEADER = os.path.join(HERE, "..", "src", "common", "profile_fields.h")
START = "const struct profile_policy PROFILE_POLICY[PP__N] = {"
COLS = ("name", "role", "group", "words", "form", "title", "labels", "help")
ROLES = ("slot", "rule", "behaviour", "setting")   # the table's order of roles (profile_fields.h: PP_SLOT_N, PP_BEH0)
MIN_ROWS = 10
_ROW = re.compile(r'\[(PP_[A-Z0-9_]+)\]\s*=\s*\{(.*?)\}\s*,', re.S)
_FIELD = re.compile(r'\s*(?:((?:"(?:[^"\\]|\\.)*"\s*)+)|(NULL))\s*(?:,|$)', re.S)


class Broken(Exception):
    pass


def _fields(body, line):
    out, i = [], 0
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S).strip()
    while i < len(body):
        m = _FIELD.match(body, i)
        if not m or m.end() == i:
            raise Broken("profile_fields.h:%d: a PROFILE_POLICY field that is not a string or NULL: %r" % (line, body[i:i + 40]))
        out.append(None if m.group(2) else "".join(json.loads(x) for x in re.findall(r'"(?:[^"\\]|\\.)*"', m.group(1))))
        i = m.end()
    return out


def policy(text=None):
    """the rows of PROFILE_POLICY, in the table's order (Broken: see the module's text)"""
    if text is None:
        try:
            text = open(HEADER, encoding="utf-8").read()
        except OSError as e:
            raise Broken("%s: %s" % (HEADER, e))
    if START not in text:
        raise Broken("profile_fields.h: no %r" % START)
    a = text.index(START) + len(START)
    b = text.index("\n};", a)
    rows, seen = [], 0
    for m in _ROW.finditer(text[a:b]):
        line = text[:a + m.start()].count("\n") + 1
        f = _fields(m.group(2), line)
        if len(f) != len(COLS):
            raise Broken("profile_fields.h:%d: %s has %d fields, want %d (%s)" % (line, m.group(1), len(f), len(COLS),
                                                                                 " ".join(COLS)))
        r = dict(zip(COLS, f))
        if m.group(1) != "PP_" + (r["name"] or "").upper():
            raise Broken("profile_fields.h:%d: the row %r sits at %s (the index is the name's: PP_%s)" % (
                line, r["name"], m.group(1), (r["name"] or "").upper()))
        if r["role"] not in ROLES or ROLES.index(r["role"]) < seen:
            raise Broken("profile_fields.h:%d: %s: role %r out of the table's order (%s)" % (line, r["name"], r["role"],
                                                                                            " · ".join(ROLES)))
        seen = ROLES.index(r["role"])
        if (r["words"] is None) == (r["form"] is None):
            raise Broken("profile_fields.h:%d: %s: words or a form, one of them" % (line, r["name"]))
        if (r["labels"] is None) != (r["words"] is None) or (r["words"] and len(r["labels"].split("|")) != len(r["words"].split("|"))):
            raise Broken("profile_fields.h:%d: %s: one label per word" % (line, r["name"]))
        r["words"] = r["words"].split("|") if r["words"] else []
        r["labels"] = r["labels"].split("|") if r["labels"] else []
        r["line"] = line
        rows.append(r)
    if len(rows) < MIN_ROWS:
        raise Broken("profile_fields.h: PROFILE_POLICY read as %d rows (at least %d)" % (len(rows), MIN_ROWS))
    return rows


def _table(text, start, ncols, what):
    """the `{ "…", … },` rows of the table that starts at `start` -> [[field…]] (strings joined, NULL None, true / false bools)"""
    if start not in text:
        raise Broken("profile_fields.h: no %r" % start)
    a = text.index(start) + len(start)
    body = re.sub(r"/\*.*?\*/", "", text[a:text.index("\n};", a)], flags=re.S)
    rows = []
    for m in re.finditer(r"\{((?:\s*(?:(?:\"(?:[^\"\\]|\\.)*\"\s*)+|NULL|true|false)\s*,?)+)\s*\}\s*,", body):
        f = [None if t == "NULL" else (t == "true") if t in ("true", "false") else
             "".join(json.loads(x) for x in re.findall(r'"(?:[^"\\]|\\.)*"', t))
             for t in re.findall(r'((?:"(?:[^"\\]|\\.)*"\s*)+|NULL|true|false)', m.group(1))]
        if len(f) != ncols:
            raise Broken("profile_fields.h: a %s row of %d fields, want %d: %r" % (what, len(f), ncols, m.group(0)[:80]))
        rows.append(f)
    if len(rows) < 3:
        raise Broken("profile_fields.h: %s read as %d rows" % (what, len(rows)))
    return rows


FACT_COLS = ("kind", "name", "help", "sw")    # struct profile_fact's members, in its order
MIN_FACTS = 10


def facts(text=None):
    """the rows of PROFILE_FACTS in the table's order — the row index IS the kind (omcid_persona.h OMCID_PF_*); a row that is no
    `sw` row names no text (a model's plain field: NULL name and help), a `sw` row names both"""
    if text is None:
        try:
            text = open(HEADER, encoding="utf-8").read()
        except OSError as e:
            raise Broken("%s: %s" % (HEADER, e))
    rows = [dict(zip(FACT_COLS, r)) for r in _table(text, "const struct profile_fact PROFILE_FACTS[] = {", len(FACT_COLS),
                                                      "PROFILE_FACTS")]
    if len(rows) < MIN_FACTS:
        raise Broken("profile_fields.h: PROFILE_FACTS read as %d rows (at least %d)" % (len(rows), MIN_FACTS))
    for r in rows:
        if not isinstance(r["sw"], bool) or not r["kind"] or \
                (r["sw"] and not (r["name"] and r["help"])) or (not r["sw"] and (r["name"] or r["help"])):
            raise Broken("profile_fields.h: the PROFILE_FACTS row %r: a kind, and a name and a help exactly when sw" % (r["kind"],))
    return rows


def switch_kinds(text=None):
    """the KINDs a switch (+LAYER.KIND) may name, in the grammar's order: the `sw` fact kinds, then the cell rows' ids"""
    return [r["kind"] for r in facts(text) if r["sw"]] + [f["id"] for f in fields(text) if f["cell"]]


FIELD_COLS = ("id", "pclass", "me", "uci", "lib_device", "lib_stack", "module", "kind", "exported", "report", "cell", "form", "name",
              "group", "common", "help")    # struct profile_field's members, in its order


def fields(text=None):
    """the rows of PROFILE_FIELDS in the table's order, each a dict by FIELD_COLS (a string, None for NULL, a bool)"""
    if text is None:
        try:
            text = open(HEADER, encoding="utf-8").read()
        except OSError as e:
            raise Broken("%s: %s" % (HEADER, e))
    return [dict(zip(FIELD_COLS, r)) for r in _table(text, "const struct profile_field PROFILE_FIELDS[] = {",
                                                       len(FIELD_COLS), "PROFILE_FIELDS")]


def texts(text=None):
    """every text a page shows from profile_fields.h (English, msgids) in the tables' order, each once: the groups' titles and
    leads, the cell and shape rows' names and help, the policy rows' titles, labels and help, the fact kinds' names and help"""
    if text is None:
        try:
            text = open(HEADER, encoding="utf-8").read()
        except OSError as e:
            raise Broken("%s: %s" % (HEADER, e))
    out = []
    for f in _table(text, "const struct profile_group PROFILE_GROUPS[] = {", 3, "PROFILE_GROUPS"):
        out += f[1:]
    for f in _table(text, "const struct profile_field PROFILE_FIELDS[] = {", 16, "PROFILE_FIELDS"):
        if f[10] or (f[0] or "").startswith("shape."):          # (a cell row, or a shape row: the layout's)
            out += [f[12], f[15]]
    for r in policy(text):
        out += [r["title"]] + r["labels"] + [r["help"]]
    for f in _table(text, "const struct profile_fact PROFILE_FACTS[] = {", 4, "PROFILE_FACTS"):
        out += f[1:3]                                            # (a model's plain field: no text, NULL)
    seen, res = set(), []
    for t in out:
        if t and t not in seen:
            seen.add(t)
            res.append(t)
    return res


def vocabulary(rows=None):
    """the vocabulary of a policy as the library states it: the slots and their words, the behaviours, `unsupported`'s words"""
    rows = policy() if rows is None else rows
    rule = [r for r in rows if r["role"] == "rule"]
    if len(rule) != 1:
        raise Broken("profile_fields.h: PROFILE_POLICY holds %d rows of role rule (one: unsupported)" % len(rule))
    return {"slots": [(r["name"], tuple(r["words"])) for r in rows if r["role"] == "slot"],
            "behaviours": tuple(r["name"] for r in rows if r["role"] == "behaviour"),
            "unsupported": tuple(rule[0]["words"])}


def selftest():
    good = '''const struct profile_policy PROFILE_POLICY[PP__N] = {
	[PP_A] = { "a", "slot", "answers", "default|4", NULL, "A", "Own|Four", "help" },
	[PP_B_C] = { "b_c", "slot", "answers", "stock|" "all", NULL, "B", "S|A", NULL },   /* a comment */
	[PP_U] = { "u", "rule", "answers", "default|refuse|success", NULL, "U", "D|R|S", NULL },
	[PP_X] = { "x", "behaviour", "answers", "off|on", NULL, "X", "Off|On", "h" },
	[PP_M] = { "m", "setting", "iop", NULL, "num:0:9", "M", NULL, NULL },
};
'''
    cases = [("the control", good, None),
             ("a designator that is not the name's", good.replace("[PP_B_C]", "[PP_BC]"), "sits at PP_BC"),
             ("a role out of order", good.replace('"x", "behaviour"', '"x", "slot"'), "out of the table's order"),
             ("a row with words and a form", good.replace('"off|on", NULL', '"off|on", "num:0:1"'), "one of them"),
             ("a label short of the words", good.replace('"Own|Four"', '"Own"'), "one label per word"),
             ("a field that is no string", good.replace('"answers", "default|4"', 'answers, "default|4"'), "not a string"),
             ("a row short of a column", good.replace(', "help" },', ' },'), "has 7 fields"),
             ("no table", good.replace("PROFILE_POLICY[PP__N]", "PROFILE_POLICY[]"), "no 'const struct profile_policy")]
    bad = 0
    global MIN_ROWS
    keep, MIN_ROWS = MIN_ROWS, 5
    try:
        for what, text, want in cases:
            try:
                rows = policy(text)
                got = None if [r["name"] for r in rows] == ["a", "b_c", "u", "x", "m"] and rows[1]["words"] == ["stock", "all"] \
                    and vocabulary(rows)["unsupported"] == ("default", "refuse", "success") else "the rows read wrong"
            except Broken as e:
                got = str(e)
            ok = got is None if want is None else (got is not None and want in got)
            bad += not ok
            print("%s %s%s" % ("PASS" if ok else "FAIL", what, "" if ok else " — got %r" % got))
        try:
            policy(good.replace('\t[PP_M] = { "m", "setting", "iop", NULL, "num:0:9", "M", NULL, NULL },\n', ""))
            print("FAIL too few rows read as a table")
            bad += 1
        except Broken as e:
            print("PASS too few rows read as a table" if "read as 4 rows" in str(e) else "FAIL too few rows: %s" % e)
            bad += "read as 4 rows" not in str(e)
    finally:
        MIN_ROWS = keep
    try:
        rows = policy()
        print("PASS the real table: %d rows" % len(rows))
    except Broken as e:
        print("FAIL the real table: %s" % e)
        bad += 1
    fgood = "const struct profile_fact PROFILE_FACTS[] = {\n" + "".join(
        '\t{ "k%d", %s, %s, %s },\n' % (i, '"N"' if i % 3 else "NULL", '"H"' if i % 3 else "NULL", "true" if i % 3 else "false")
        for i in range(12)) + "};\n"
    for what, text, want in (("the facts' control", fgood, None),
                             ("a sw row without its name", fgood.replace('{ "k1", "N"', '{ "k1", NULL'), "exactly when sw"),
                             ("a plain field with a help", fgood.replace('{ "k0", NULL, NULL', '{ "k0", NULL, "H"'), "exactly when sw"),
                             ("a row short of the sw column", fgood.replace('"H", true },', '"H" },', 1), "fields, want 4")):
        try:
            rows = facts(text)
            got = None if [r["kind"] for r in rows] == ["k%d" % i for i in range(12)] and [r["sw"] for r in rows][:3] == \
                [False, True, True] else "the rows read wrong"
        except Broken as e:
            got = str(e)
        ok = got is None if want is None else (got is not None and want in got)
        bad += not ok
        print("%s %s%s" % ("PASS" if ok else "FAIL", what, "" if ok else " — got %r" % got))
    try:
        fr = facts()
        ok = [r["kind"] for r in fr][:1] == ["policy"] and switch_kinds()[-1:] and "omcc" in switch_kinds()
        print("%s the real fact kinds: %d rows, %d a switch may name" % ("PASS" if ok else "FAIL", len(fr), sum(r["sw"] for r in fr)))
        bad += not ok
    except Broken as e:
        print("FAIL the real fact kinds: %s" % e)
        bad += 1
    try:
        t = texts()
        ok = len(t) >= 50 and len(t) == len(set(t))
        print("%s the real tables' texts: %d, each once" % ("PASS" if ok else "FAIL", len(t)))
        bad += not ok
    except Broken as e:
        print("FAIL the real tables' texts: %s" % e)
        bad += 1
    print("profile_fields_src selftest: %s" % ("PASSED" if not bad else "%d FAILED" % bad))
    return 1 if bad else 0


def main(argv):
    if "--help" in argv or "-h" in argv:
        print(__doc__)
        return 0
    args = [a for a in argv if not a.startswith("--")]
    flags = [a for a in argv if a.startswith("--")]
    if any(f not in ("--json", "--selftest") for f in flags) or len(args) > 1:
        print("profile_fields_src.py: usage: profile_fields_src.py [HEADER] [--json] [--selftest]", file=sys.stderr)
        return 3
    if "--selftest" in flags:
        return selftest()
    try:
        rows = policy(open(args[0], encoding="utf-8").read() if args else None)
    except (Broken, OSError) as e:
        print("profile_fields_src.py: BROKEN %s" % e, file=sys.stderr)
        return 2
    if "--json" in flags:
        print(json.dumps(rows, indent=1))
    else:
        for r in rows:
            print("%s %s %s" % (r["name"], r["role"], "|".join(r["words"]) if r["words"] else r["form"]))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
