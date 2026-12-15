#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""gpon_keys_src.py — the reader of the option table's SOURCE (src/common/gpon_keys.h GPON_KEYS[], one row per option in
designated initialisers, and GK_IOP_BITS[], the bits of the policy row iop_mask) for a host program that needs the table WITHOUT
a build: the library compiler reads the policy vocabulary through profile_fields_src.py and the option table through this one. A
program that needs the table as the module prints it runs `config_onu keys` instead.

    gpon_keys_src.py [HEADER] [--json] [--selftest]     the rows (one line each: key kind flags), or JSON; rc 0 / 2 BROKEN / 3 usage

As a library: rows(text, min_rows=50) -> [row] (fewer rows read = Broken); read(path=None) -> [row]; iop_bits(text) -> the IOP mask's
bit rows (an item of the custom profile's `list policy`; no option carries bits), each {key: "iop_mask", bit word known src label
detail when verify risk}; report_findings(rows) -> the `report` column's rule (every gpon.@profile.* row classed, no other row).
A row is a dict: key trigger effect owner reader (macros resolved) ·
flags (a set of GK_ names) · judge ("line" when omitted, else credential router tv reboot) · kind (uint num enum flag … : the GKF_
name in lower case) · lo hi (int, 0 when omitted) · arg def (str or None) · side (olt router module) · meaning detail when verify
risk also (str or None; GK_PART = "\\f"; GK_T() transparent) · bits ([] or [{bit word known src label detail when verify risk}]) ·
report (str or None: a custom profile's option's class in a report) · line (the row's line in the header) · rescue untested (bool,
the last-resort list) · stage helps tech suggest (str or None); a bit row carries them too (rescue True: every bit is one).
LIMITATIONS: it reads the C grammar the table uses — string literals, GK_T(), GK_PART, NULL, numbers, true / false, identifiers
joined by |, a cast before a brace list — and raises Broken on anything else, never guesses; it reads the SOURCE, so what a build
with -DGK_NO_TEXTS holds (texts NULL) is not what it returns."""
import codecs, json, os, re, sys

HERE = os.path.dirname(os.path.abspath(__file__))
HEADER = os.path.join(HERE, "..", "src", "common", "gpon_keys.h")
START = "const struct gpon_key GPON_KEYS[] = {"
TOKEN = re.compile(r'\s+|/\*.*?\*/|//[^\n]*|"(?:[^"\\]|\\.)*"|[A-Za-z_][A-Za-z0-9_]*|0x[0-9a-fA-F]+u?|\d+u?|[{}()\[\],=.|]', re.S)
TEXT_FIELDS = ("meaning", "detail", "when", "verify", "risk", "also", "label", "src", "word", "key", "trigger", "effect",
               "owner", "reader", "arg", "def", "stage", "helps", "tech", "suggest")


class Broken(Exception):
    pass


def c_lit(body):
    """a C string literal's body decoded as C does: the escapes give BYTES, the bytes are UTF-8"""
    return codecs.escape_decode(body.encode("utf-8"))[0].decode("utf-8")


def tokens(text, base_line):
    out, i, line = [], 0, base_line
    while i < len(text):
        m = TOKEN.match(text, i)
        if not m:
            raise Broken("gpon_keys.h line %d: a character the table reader does not know: %r" % (line, text[i:i + 40]))
        t = m.group(0)
        if not (t.isspace() or t.startswith("/*") or t.startswith("//")):
            out.append((t, line))
        line += t.count("\n")
        i = m.end()
    return out


class P:
    def __init__(self, toks, macros):
        self.t, self.i, self.macros = toks, 0, macros

    def peek(self):
        if self.i >= len(self.t):
            raise Broken("gpon_keys.h: the table ends inside a row")
        return self.t[self.i][0]

    def take(self, want=None):
        t, line = self.t[self.i]
        if want is not None and t != want:
            raise Broken("gpon_keys.h line %d: %r where %r belongs" % (line, t, want))
        self.i += 1
        return t

    def line(self):
        return self.t[self.i][1]

    def brace_list(self):
        """'{' (designated members -> dict | elements -> list) '}'"""
        self.take("{")
        if self.peek() == ".":
            d = {}
            while self.peek() != "}":
                self.take(".")
                name = self.take()
                self.take("=")
                d[name] = self.value()
                if self.peek() == ",":
                    self.take(",")
            self.take("}")
            return d
        items = []
        while self.peek() != "}":
            items.append(self.value())
            if self.peek() == ",":
                self.take(",")
        self.take("}")
        return items

    def value(self):
        if self.peek() == "(" and self.t[self.i + 1][0] == "const":
            while self.take() != ")":       # a cast: (const struct gpon_key_bit[])
                pass
        if self.peek() == "{":
            return self.brace_list()
        toks, depth = [], 0
        while True:
            t = self.peek()
            if depth == 0 and t in (",", "}"):
                break
            depth += (t == "(") - (t == ")")
            toks.append((self.take(), self.t[self.i - 1][1]))
        return self.expr(toks)

    def expr(self, toks):
        words = [t for t, _ in toks]
        line = toks[0][1] if toks else -1
        if words == ["NULL"]:
            return None
        if words in (["true"], ["false"]):
            return words[0] == "true"
        if len(words) == 1 and re.fullmatch(r"0x[0-9a-fA-F]+u?|\d+u?", words[0]):
            return int(words[0].rstrip("u"), 0)
        if len(words) == 1 and words[0] in self.macros:
            return self.macros[words[0]]
        if words and all(w.startswith('"') or w in ("GK_T", "GK_PART", "(", ")") for w in words):
            if words.count("GK_T") > 1 or ("GK_T" in words and (words[0] != "GK_T" or words[1] != "(" or words[-1] != ")")):
                raise Broken("gpon_keys.h line %d: a text that is not one GK_T(...): %r" % (line, " ".join(words)[:80]))
            return "".join("\f" if w == "GK_PART" else c_lit(w[1:-1]) for w in words if w.startswith('"') or w == "GK_PART")
        if words and all(re.fullmatch(r"[A-Z_][A-Z0-9_]*", w) for w in words[::2]) and all(w == "|" for w in words[1::2]):
            return set(words[::2]) if len(words) > 1 or words[0].startswith("GK_") else words[0]
        raise Broken("gpon_keys.h line %d: a value the table reader does not know: %r" % (line, " ".join(words)[:80]))


def macros_of(text):
    m = {k: "".join(c_lit(x) for x in re.findall(r'"((?:[^"\\]|\\.)*)"', v))
         for k, v in re.findall(r'^#define (GK_\w+)\s+((?:"(?:[^"\\]|\\.)*"\s*)+)$', text, re.M)}
    m.pop("GK_PART", None)
    return m


def rows(text, min_rows=50):
    if START not in text:
        raise Broken("gpon_keys.h has no `%s`" % START)
    i = text.index(START) + len(START) - 1
    j = text.index("\n};", i)
    base = text.count("\n", 0, i) + 1
    p = P(tokens(text[i:j + 2], base), macros_of(text))
    out = []
    p.take("{")
    while p.peek() != "}":
        line = p.line()
        r = p.brace_list()
        if not isinstance(r, dict):
            raise Broken("gpon_keys.h line %d: a row that is not designated members" % line)
        if p.peek() == ",":
            p.take(",")
        out.append(norm(r, line))
    if len(out) < min_rows:
        raise Broken("gpon_keys.h: only %d rows read" % len(out))
    return out


BITS_START = "const struct gpon_key_bit GK_IOP_BITS[] = {"


def iop_bits(text, min_rows=3):
    """the IOP mask's bit rows (GK_IOP_BITS[]), the end row left out; fewer than min_rows = Broken"""
    if BITS_START not in text:
        raise Broken("gpon_keys.h has no `%s`" % BITS_START)
    i = text.index(BITS_START) + len(BITS_START) - 1
    j = text.index("};", i)
    base = text.count("\n", 0, i) + 1
    p = P(tokens(text[i:j + 1], base), macros_of(text))
    r = norm({"key": "iop_mask", "bits": p.brace_list()}, base)
    if len(r["bits"]) < min_rows:
        raise Broken("gpon_keys.h: GK_IOP_BITS read as %d bit rows" % len(r["bits"]))
    return r["bits"]


def norm(r, line):
    unknown = set(r) - {"key", "trigger", "effect", "owner", "reader", "flags", "judge", "kind", "lo", "hi", "arg", "def", "side",
                        "meaning", "detail", "when", "verify", "risk", "also", "label", "bits", "report",
                        "rescue", "stage", "helps", "tech", "untested", "suggest"}
    if unknown or "key" not in r:
        raise Broken("gpon_keys.h line %d: a row with member(s) %s, or without a key" % (line, sorted(unknown)))
    fl = r.get("flags", set())
    fl = {fl} if isinstance(fl, str) else (set() if fl == 0 else fl)
    bits = []
    for b in r.get("bits") or []:
        if not isinstance(b, dict):
            raise Broken("gpon_keys.h line %d: a bit row that is not designated members" % line)
        if b.get("bit", 0) == 0:
            continue                         # the end row
        bits.append({"key": r["key"], "bit": b["bit"], "word": b.get("word"), "known": bool(b.get("known")), "src": b.get("src"),
                     "label": b.get("label"), "detail": b.get("detail"), "when": b.get("when"), "verify": b.get("verify"),
                     "risk": b.get("risk"), "rescue": bool(b.get("known")), "stage": b.get("stage"), "helps": b.get("helps"),
                     "tech": b.get("tech"), "untested": bool(b.get("untested")), "suggest": b.get("suggest")})
    lower = lambda v, pre, d: d if v is None else (v[len(pre):].lower() if isinstance(v, str) and v.startswith(pre) else  # noqa: E731
                                                     (_ for _ in ()).throw(Broken("gpon_keys.h line %d: %r is no %s*" % (line, v, pre))))
    return {"key": r["key"], "trigger": r.get("trigger"), "effect": r.get("effect"), "owner": r.get("owner"),
            "reader": r.get("reader"), "flags": fl, "judge": lower(r.get("judge"), "GKJ_", "line"),
            "kind": lower(r.get("kind"), "GKF_", None), "lo": r.get("lo", 0), "hi": r.get("hi", 0), "arg": r.get("arg"),
            "def": r.get("def"), "side": lower(r.get("side"), "GKS_", None), "meaning": r.get("meaning"),
            "detail": r.get("detail"), "when": r.get("when"), "verify": r.get("verify"), "risk": r.get("risk"),
            "also": r.get("also"), "label": r.get("label"), "bits": bits, "report": r.get("report"), "line": line,
            "rescue": bool(r.get("rescue")), "stage": r.get("stage"), "helps": r.get("helps"), "tech": r.get("tech"),
            "untested": bool(r.get("untested")), "suggest": r.get("suggest")}


PROFILE_PREFIX = "gpon.@profile."
REPORT_CLASSES = ("cell", "diagnostic", "personal")


def report_findings(rs):
    """the `report` column's rule over the rows -> [finding]: a profile row without a known class, a class on another row"""
    out = []
    for r in rs:
        prof = r["key"].startswith(PROFILE_PREFIX)
        if prof and r.get("report") not in REPORT_CLASSES:
            out.append("%s (line %d): a custom profile's option with report %r — one of %s" % (
                r["key"], r["line"], r.get("report"), ", ".join(sorted(REPORT_CLASSES))))
        elif not prof and r.get("report") is not None:
            out.append("%s (line %d): report %r on a row that is no custom profile's option (its class is given elsewhere)" % (
                r["key"], r["line"], r["report"]))
    return out


def read(path=None):
    p = path or HEADER
    if not os.path.isfile(p):
        raise Broken("missing %s" % p)
    with open(p, encoding="utf-8") as f:
        return rows(f.read())


SELFTEST = r'''
#define GK_X "omci-utils-ng/" "x.c"
#define GK_PART "\f"
const struct gpon_key GPON_KEYS[] = {
%s
};
'''


def selftest():
    one = ('\t{ .key = "a.b.c%d", .trigger = "change", .effect = "live", .owner = "o", .reader = GK_X, .flags = GK_DECL | GK_LUCI,\n'
           '\t  .judge = GKJ_ROUTER, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT, /* a comment */\n'
           '\t  .meaning = GK_T("one \\xe2\\x80\\x94 two"), .detail = GK_T("p1" GK_PART "p2"),\n'
           '\t  .bits = (const struct gpon_key_bit[]) { { .bit = 0x01u, .word = "w", .known = true, .src = "s.c",\n'
           '\t\t.label = GK_T("lab") }, { .bit = 0 } } },')
    rs = rows(SELFTEST % "\n".join(one % i for i in range(50)))
    r = rs[0]
    ok = (len(rs) == 50 and r["reader"] == "omci-utils-ng/x.c" and r["flags"] == {"GK_DECL", "GK_LUCI"} and r["judge"] == "router"
          and r["kind"] == "flag" and r["def"] == "|0" and r["side"] == "olt" and r["meaning"] == "one — two" and
          r["detail"] == "p1\fp2" and r["bits"][0]["bit"] == 1 and r["bits"][0]["known"] is True and len(r["bits"]) == 1 and
          r["when"] is None and r["lo"] == 0)
    bad = 0
    for mutant in ('.meaning = "x" "y" GK_T("z")', '.flags = GK_DECL + GK_LUCI', '.nope = 1'):
        try:
            rows(SELFTEST % "\n".join((one % i).replace('.meaning = GK_T("one \\xe2\\x80\\x94 two")', mutant) for i in range(50)))
        except Broken:
            continue
        bad += 1
    two = ('\t{ .key = "gpon.@profile.label", .owner = "o", .report = "personal" },\n'
           '\t{ .key = "gpon.@profile.cell", .owner = "o", .report = "cell" },')
    rr = rows(SELFTEST % ("\n".join(one % i for i in range(50)) + "\n" + two))
    ok = ok and rr[50]["report"] == "personal" and rr[0]["report"] is None and not report_findings(rr)
    for mutant in (two.replace('"personal"', '"secret"'), two.replace(', .report = "cell"', ''),
                   two + '\n\t{ .key = "gpon.onu.x", .owner = "o", .report = "diagnostic" },'):
        if not report_findings(rows(SELFTEST % ("\n".join(one % i for i in range(50)) + "\n" + mutant))):
            bad += 1
    try:
        real = read()
        if report_findings(real):
            raise Broken("the real header's report column: %s" % report_findings(real))
    except Broken as e:
        print("selftest: the real header: %s" % e)
        return 1
    if not ok or bad or not real:
        print("selftest: FAIL (parse %s, mutants read %d)" % (ok, bad))
        return 1
    print("selftest: PASS (%d rows of the real header)" % len(real))
    return 0


def main(argv):
    if "--help" in argv or "-h" in argv:
        print(__doc__)
        return 0
    if "--selftest" in argv:
        return selftest()
    args = [a for a in argv if a != "--json"]
    if len(args) > 1 or any(a.startswith("-") for a in args):
        print("gpon_keys_src.py: usage: gpon_keys_src.py [HEADER] [--json] [--selftest]", file=sys.stderr)
        return 3
    try:
        rs = read(args[0] if args else None)
    except Broken as e:
        print("gpon_keys_src.py: BROKEN %s" % e, file=sys.stderr)
        return 2
    if "--json" in argv:
        print(json.dumps([dict(r, flags=sorted(r["flags"])) for r in rs], indent=1))
    else:
        for r in rs:
            print("%s %s %s" % (r["key"], r["kind"], ",".join(sorted(r["flags"])) or "-"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
