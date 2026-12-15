#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mib_text.py — the MIB texts of persona/ that the library keeps as DOCUMENTS (persona/<name>.json), written at build time
into the template loader's line syntax (persona/<name>.ini, which the build installs and the daemon loads).

A DOCUMENT (format mib-text-1) states the managed-entity instances a model's ONT presents and the values it gives them:
  {"format": "mib-text-1", "about": WORDS, ["head": [LINE…],] ["module_template": NAME,] ["sections": [SECTION…],]
   "instances": [ENTRY…]}
  about            what the instances are, and their evidence grade
  head             further lines of explanation, written as comments at the top of the text
  module_template  the module's own MIB template (one of the vendor templates the build is given: etc/mibs/NAME) — needed
                   when an entry is a module run
  sections         the text's sections in their order (`common`, or `mode A B …` naming the model's modes): the loader reads a
                   section's lines only in the modes it names (src/omcid/omcid_mibfile.c omcid_mibfile_section)
  ENTRY            an instance {"class", "id", "at", "attrs": [VALUE…][, "in": SECTION][, "upload": false][, "active": false]
                   [, "note": WORDS][, "comment": [LINE…]]} or a module run {"class", "module_run": K, "at"[, "in"][, "comment"]}
    class, id      the instance (numbers)
    at             its place in the order the daemon creates the instances (an instance's creation can depend on those made
                   before it — a queue's on its scheduler and T-CONT), unique in the document; the upload order is not this
                   (the daemon walks its MIB by class and instance)
    attrs          attribute 1, 2, … as the loader stores them: a number (stored big-endian in the attribute's size) or a
                   string (an octet string: each character one byte, U+0000-U+00FF; zero-filled to the attribute's size)
    upload false   created but never in the MIB upload ('?' on the line); active false: created inactive ('*')
    note           a comment written after the line; comment: comment lines written above it
    module_run K   the K-th run of this class's lines in the module's own template, taken from it as it is: the classes the
                   module's engine runs keep the module's own instances and values (mib_rows.ENGINE_OWNED)
  Entries are listed in canonical order — class, then instance (a module run before the class's instances), then section —
  never in a firmware's line order: `at` alone orders the text.

USAGE  mib_text.py [--dir DIR] --write        write DIR/<name>.ini for every DIR/<name>.json (only a text whose bytes change)
       mib_text.py [--dir DIR] --check        rc 1 when a text is missing or differs from what its document gives
       mib_text.py [--dir DIR] --make-targets  the texts' paths, one line (the Makefile's targets)
       mib_text.py [--dir DIR] --make-sources  the documents and the module templates they read that exist, one line
       mib_text.py --selftest
  --dir   the persona directory (default: persona/ beside this file)
The module's templates come from tools/vendor_mibs.py (the directory scripts/fetch-vendor-files.py fills, or $OMNG_VENDOR_MIBS).
EXIT   0 · 1 --check: a text differs; --selftest: a case failed · 2 a document is malformed, or a template it reads is not
       supplied (one line naming the helper) · 3 usage
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import vendor_mibs  # noqa: E402  (where the module's MIB templates are)
sys.path.insert(0, HERE)
import ident_cells  # noqa: E402  (the identity filler's spelling)

FORMAT = "mib-text-1"
PERSONA = os.path.join(HERE, "persona")
OMNG = os.path.abspath(os.path.join(HERE, "..", ".."))
DOC_KEYS = ("format", "about", "head", "module_template", "sections", "instances")
INST_KEYS = ("class", "id", "at", "attrs", "in", "upload", "active", "note", "comment")
RUN_KEYS = ("class", "module_run", "at", "in", "comment")
LINE_MAX = 1023        # the loader reads a line of at most 1023 bytes
TOKEN_MAX = 254        # a decoded token of 255 bytes or more is refused by the loader


class Bad(Exception):
    pass


def drop_notes(o):
    """a parsed document without its maintainer's notes (keys ending in @)"""
    if isinstance(o, dict):
        return {k: drop_notes(v) for k, v in o.items() if not k.endswith("@")}
    return [drop_notes(v) for v in o] if isinstance(o, list) else o


def load(path):
    with open(path, encoding="utf-8") as f:
        return drop_notes(json.load(f))


# ---- the loader's line syntax ------------------------------------------------------------------------------------------------

def line_class(line):
    """the class a data line creates (the loader's first token, after a '?' / '*' token), or None for a blank, comment or
    section line"""
    s = line.split("#", 1)[0].strip(" \r\n")
    if len(s) < 2 or s.startswith("["):
        return None
    t = s.split(" ")
    t = [x for x in t if x]
    if t and t[0] in ("?", "*"):
        t = t[1:]
    try:
        return int(t[0], 0)
    except (ValueError, IndexError):
        return None


def module_runs(text):
    """{class: [[line…] …]}: each class's runs in a template — a run is a class's consecutive data lines, a blank or comment
    line between two of them inside it — each as its lines from its first data line to its last, as the template holds them"""
    runs, cur, cls, pend = {}, None, None, []
    for ln in text.split("\n"):
        c = line_class(ln)
        if c is None:
            if cur is not None:
                pend.append(ln)
            continue
        if c == cls and cur is not None:
            cur += pend + [ln]
        else:
            cur = [ln]
            runs.setdefault(c, []).append(cur)
            cls = c
        pend = []
    return runs


def num_token(v):
    return str(v)


def str_token(s):
    """an octet string as ONE token the loader decodes to the same bytes (trailing NULs left out: the loader zero-fills): \\0 a
    NUL, \\xHH a byte that is not a plain printable character, '#', a quote or a backslash; quoted when it holds a blank"""
    b = s.encode("latin-1").rstrip(b"\0") or b"\0"
    out = []
    for x in b:
        if x == 0:
            out.append("\\0")
        elif 0x20 <= x <= 0x7e and chr(x) not in "#\\\"'":
            out.append(chr(x))
        else:
            out.append("\\x%02x" % x)
    t = "".join(out)
    if len(b) > TOKEN_MAX:
        raise Bad("an octet string of %d bytes: the loader's token holds %d" % (len(b), TOKEN_MAX))
    return '"%s"' % t if " " in t else t


def id_token(i):
    return "0x%04x" % i if i >= 0x100 else str(i)


def inst_line(e):
    toks = (["?"] if e.get("upload") is False else ["*"] if e.get("active") is False else []) + [str(e["class"]), id_token(e["id"])]
    for n, v in enumerate(e["attrs"], 1):
        fill = ident_cells.FILLER_TEXT.get((str(e["class"]), n + 1)) if e["id"] == 0 else None
        if fill is not None and not (v if isinstance(v, int) else v.strip("\0")):
            toks.append(fill)   # (an identity field holding the filler: written as the library spells the filler)
        else:
            toks.append(num_token(v) if isinstance(v, int) else str_token(v))
    line = " ".join(toks)
    if len(line) > LINE_MAX:
        raise Bad("class %d instance %d: a line of %d bytes (the loader reads %d)" % (e["class"], e["id"], len(line), LINE_MAX))
    if e.get("note"):
        line += " # " + e["note"]
    return line


# ---- the document ------------------------------------------------------------------------------------------------------------

def _key(e, sections):
    return (e["class"], -1 if "module_run" in e else e["id"], e.get("module_run", 0),
            sections.index(e["in"]) + 1 if "in" in e else 0)


def check(doc, name):
    """the document's shape — Bad on the first rule it breaks"""
    if not isinstance(doc, dict) or doc.get("format") != FORMAT:
        raise Bad("%s: not a %s document" % (name, FORMAT))
    extra = sorted(set(doc) - set(DOC_KEYS))
    if extra:
        raise Bad("%s: member %s is not one of %s" % (name, extra[0], ", ".join(DOC_KEYS)))
    if not isinstance(doc.get("about"), str) or not doc["about"].strip():
        raise Bad("%s: `about` says what the instances are" % name)
    if not _lines_ok(doc.get("head", [])):
        raise Bad("%s: `head` is a list of one-line texts" % name)
    secs = doc.get("sections", [])
    if not isinstance(secs, list) or len(set(secs)) != len(secs) or not all(
            isinstance(s, str) and (s == "common" or (s.split()[:1] == ["mode"] and len(s.split()) >= 2)) for s in secs):
        raise Bad("%s: `sections` lists distinct sections, each `common` or `mode A …`" % name)
    ents = doc.get("instances")
    if not isinstance(ents, list) or not ents:
        raise Bad("%s: `instances` lists the instances" % name)
    ats, seen = set(), set()
    for k, e in enumerate(ents):
        where = "%s entry %d" % (name, k)
        if not isinstance(e, dict) or not isinstance(e.get("class"), int) or not isinstance(e.get("at"), int):
            raise Bad("%s: an entry states its class and its place (`at`)" % where)
        run = "module_run" in e
        extra = sorted(set(e) - set(RUN_KEYS if run else INST_KEYS))
        if extra:
            raise Bad("%s: member %s is not one of %s" % (where, extra[0], ", ".join(RUN_KEYS if run else INST_KEYS)))
        if "in" in e and e["in"] not in secs:
            raise Bad("%s: section %r is not one of `sections`" % (where, e["in"]))
        if secs and "in" not in e:
            raise Bad("%s: a document with sections names each entry's section" % where)
        if not _lines_ok(e.get("comment", [])) or e.get("comment") == []:
            raise Bad("%s: `comment` is a list of one-line texts" % where)
        if e["at"] in ats:
            raise Bad("%s: place %d is another entry's" % (where, e["at"]))
        ats.add(e["at"])
        if run:
            if not isinstance(e["module_run"], int) or e["module_run"] < 1 or not doc.get("module_template"):
                raise Bad("%s: a module run is a run number (1 …) of the document's module_template" % where)
            continue
        if not isinstance(e.get("id"), int) or not 0 <= e["id"] <= 0xffff or not 1 <= e["class"] <= 0xffff:
            raise Bad("%s: class 1-65535, id 0-65535" % where)
        if (e["class"], e["id"], e.get("in")) in seen:
            raise Bad("%s: class %d instance %d stated twice in one section" % (where, e["class"], e["id"]))
        seen.add((e["class"], e["id"], e.get("in")))
        a = e.get("attrs")
        if not isinstance(a, list) or len(a) > 16 or not all(
                (isinstance(v, int) and not isinstance(v, bool) and 0 <= v < 1 << 64) or
                (isinstance(v, str) and all(ord(ch) < 0x100 for ch in v)) for v in a):
            raise Bad("%s: attrs lists at most 16 values, each a number or an octet string" % where)
        if e.get("upload") not in (None, False) or e.get("active") not in (None, False) or ("upload" in e and "active" in e):
            raise Bad("%s: `upload` / `active` are false when stated, never both" % where)
        if "note" in e and (not isinstance(e["note"], str) or "\n" in e["note"]):
            raise Bad("%s: a note is one line" % where)
    keys = [_key(e, secs) for e in ents]
    if keys != sorted(keys):
        k = next(i for i in range(1, len(keys)) if keys[i] < keys[i - 1])
        raise Bad("%s entry %d: entries are in canonical order (class, instance, section) — not a firmware's line order" % (
            name, k))


def _lines_ok(v):
    return isinstance(v, list) and all(isinstance(x, str) and "\n" not in x for x in v)


def render(doc, name, template_text=None):
    """the text the document gives"""
    check(doc, name)
    runs = module_runs(template_text) if template_text is not None else {}
    secs = doc.get("sections", [])
    head = ["# %s — written at build time from %s.json by mib_text.py: edit the document, not this file." % (
        name, os.path.splitext(name)[0])]
    head += ["# " + ln for ln in _wrap(doc["about"], 118)]
    head += [("# " + ln) if ln else "#" for ln in doc.get("head", [])]
    out = head
    for sec in ([None] if not secs else secs):
        ents = sorted((e for e in doc["instances"] if e.get("in") == sec), key=lambda e: e["at"])
        if sec is not None:
            out += ["", "[%s]" % sec]
        prev = None
        for e in ents:
            if prev is None or e["class"] != prev or "module_run" in e:
                out.append("")
            out += [("# " + ln) if ln else "#" for ln in e.get("comment", [])]
            if "module_run" in e:
                got = runs.get(e["class"], [])
                if template_text is None or e["module_run"] > len(got):
                    raise Bad("%s: the module template %s has no run %d of class %d" % (
                        name, doc["module_template"], e["module_run"], e["class"]))
                out += got[e["module_run"] - 1]
                prev = None
            else:
                out.append(inst_line(e))
                prev = e["class"]
    return "\n".join(out) + "\n"


def _wrap(text, width):
    out, cur = [], ""
    for w in text.split():
        if cur and len(cur) + 1 + len(w) > width:
            out.append(cur)
            cur = w
        else:
            cur = (cur + " " + w) if cur else w
    return out + ([cur] if cur else [])


def docs(d):
    return sorted(f for f in os.listdir(d) if f.endswith(".json")) if os.path.isdir(d) else []


def text_of(d, f):
    doc = load(os.path.join(d, f))
    name = f[:-5] + ".ini"
    tpl = None
    if doc.get("module_template"):
        with open(vendor_mibs.template(doc["module_template"]), encoding="utf-8", errors="surrogateescape") as fh:
            tpl = fh.read()
    return name, render(doc, name, tpl)


def write(d, check_only=False):
    differ = 0
    for f in docs(d):
        name, t = text_of(d, f)
        p = os.path.join(d, name)
        b = t.encode("utf-8", "surrogateescape")
        try:
            with open(p, "rb") as fh:
                if fh.read() == b:
                    continue
        except OSError:
            pass
        if check_only:
            print("mib_text: %s differs from what %s gives" % (name, f))
            differ += 1
            continue
        with open(p + ".tmp", "wb") as fh:
            fh.write(b)
        os.replace(p + ".tmp", p)
    return differ


def selftest():
    bad = 0

    def case(what, fn, want):
        nonlocal bad
        try:
            got = fn()
        except Bad as e:
            got = "Bad"
            if want != "Bad":
                print("FAIL %s: %s" % (what, e))
        ok = got == want
        bad += not ok
        print("%s %s" % ("PASS" if ok else "FAIL", what) + ("" if ok else ": got %r, want %r" % (got, want)))

    tpl = "# t\n262 0x8000 0x00ff 1 2\n262 0x8001 0x00ff 1 2\n\n277 0x0080 1 0\n#x\n277 0x0081 1 0\n278 0xff00 0x8000\n"
    good = {"format": FORMAT, "about": "a test.", "module_template": "t.ini", "instances": [
        {"class": 2, "id": 0, "at": 1, "attrs": [0]},
        {"class": 6, "id": 0x180, "at": 2, "attrs": [248, "        ", "HW#\"", "\0\0", ""], "note": "n"},
        {"class": 160, "id": 0, "at": 4, "attrs": [], "upload": False},
        {"class": 277, "module_run": 1, "at": 3}]}
    want = ("\n2 0 0\n\n6 0x0180 248 \"        \" HW\\x23\\x22 \\0 \\0 # n\n\n277 0x0080 1 0\n#x\n277 0x0081 1 0\n\n? 160 0\n")
    case("a document renders: numbers, a quoted blank string, escapes, NULs left out, a module run verbatim, '?'",
         lambda: render(good, "t.ini", tpl).split("\n", 2)[2], want)
    case("module_runs: a comment line inside a run stays in it", lambda: module_runs(tpl)[277][0][1], "#x")
    case("a firmware line order is refused", lambda: render(dict(good, instances=good["instances"][::-1]), "t.ini", tpl), "Bad")
    case("a place stated twice is refused", lambda: render(dict(good, instances=[dict(e, at=1) for e in good["instances"]]),
                                                           "t.ini", tpl), "Bad")
    case("a run the template lacks is refused",
         lambda: render(dict(good, instances=good["instances"][:3] + [{"class": 277, "module_run": 2, "at": 3}]), "t.ini", tpl),
         "Bad")
    case("an unknown member is refused",
         lambda: render(dict(good, instances=[dict(good["instances"][0], x=1)] + good["instances"][1:]), "t.ini", tpl), "Bad")
    secs = {"format": FORMAT, "about": "s.", "sections": ["mode a", "mode b"], "instances": [
        {"class": 2, "id": 0, "at": 2, "attrs": [1], "in": "mode a"}, {"class": 2, "id": 0, "at": 1, "attrs": [2], "in": "mode b"}]}
    case("sections in their order, an instance stated in each", lambda: render(secs, "s.ini").split("\n", 2)[2],
         "\n[mode a]\n\n2 0 1\n\n[mode b]\n\n2 0 2\n")
    case("an entry without its section in a document with sections is refused",
         lambda: render(dict(secs, instances=[{"class": 2, "id": 0, "at": 1, "attrs": []}]), "s.ini"), "Bad")
    cm = dict(secs, head=["h1", ""], instances=[dict(secs["instances"][0], comment=["c1"]), secs["instances"][1]])
    case("head lines and an entry's comment lines", lambda: render(cm, "s.ini").split("\n", 2)[2],
         "# h1\n#\n\n[mode a]\n\n# c1\n2 0 1\n\n[mode b]\n\n2 0 2\n")
    print("mib_text selftest: %s" % ("OK" if not bad else "%d FAILED" % bad))
    return 1 if bad else 0


def main(argv):
    d = PERSONA
    if argv[:1] == ["--dir"] and len(argv) >= 2:
        d, argv = argv[1], argv[2:]
    if argv == ["--selftest"]:
        return selftest()
    rel = os.path.relpath(d, OMNG) if os.path.abspath(d).startswith(OMNG + os.sep) else d   # (as the Makefile names files)
    if argv == ["--make-targets"]:
        print(" ".join(os.path.join(rel, f[:-5] + ".ini") for f in docs(d)))
        return 0
    if argv == ["--make-sources"]:
        src = [os.path.join(rel, f) for f in docs(d)]
        for f in docs(d):
            t = load(os.path.join(d, f)).get("module_template")
            p = os.path.join(vendor_mibs.vendor_dir(), t) if t else None
            if p and os.path.isfile(p) and p not in src:
                src.append(p)
        print(" ".join(src))
        return 0
    if argv not in (["--write"], ["--check"]):
        print(__doc__.strip(), file=sys.stderr)
        return 3
    try:
        n = write(d, check_only=argv == ["--check"])
    except (Bad, vendor_mibs.NotSupplied, ValueError, OSError) as e:
        print("mib_text: %s" % e, file=sys.stderr)
        return 2
    return 1 if n else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
