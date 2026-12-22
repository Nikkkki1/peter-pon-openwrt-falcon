#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""about_gen.py — the About page's facts, gathered at build time from the files that own them, as a C string on stdout
(`static const char ponf_about[]`, a JSON object). Nothing in it is typed here:

  --about-js FILE      the firmware's own About page (luci-app-gpon view/gpon/about.js): its DISCORD address, the Discord
                       entry's words in its LINKS, CREDITS() and THANKS() — the people, names, handles and words as that page
                       has them, in its order
  --repo-make FILE     omci-utils-ng's package Makefile: PETERPON_REPO_URL, the public repository
  --sources FILE       SOURCES.txt: each library the programs are built from, its version, licence and role
  --readme FILE        README.md: its opening sentence (what the program does)
  --spdx FILE          a source file of the program: its SPDX licence identifier
  --licence NAME=FILE  (repeated) a licence text that travels with the programs, under the name its copy in licences/ has

An entry it cannot read whole — an unknown name, a call, a shape the page does not use — stops the build (exit 1, saying
where): a partial list is never shipped. Exit 0 done · 1 a file could not be read as expected · 2 usage."""
import argparse
import json
import re
import sys


def fail(msg):
    print("about_gen: " + msg, file=sys.stderr)
    sys.exit(1)


# ---------------------------------------------------------------------------------------------------- about.js
STR = r"'((?:[^'\\\n]|\\.)*)'"


def unescape(s, where):
    out, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\":
            if i + 1 >= len(s) or s[i + 1] not in "'\\\"":
                fail("%s: an escape this reader does not take: %r" % (where, s[i:i + 2]))
            out.append(s[i + 1])
            i += 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def consts(js):
    """the file's top-level `const A = '…'[, B = '…'];` lines -> {name: value}"""
    out = {}
    for line in js.splitlines():
        if not line.startswith("const ") or "=" not in line or "[" in line or "{" in line:
            continue
        body = line[len("const "):].rstrip()
        if not body.endswith(";"):
            continue
        parts = re.findall(r"(\w+) = " + STR + r"(, |;$)", body)
        if "".join("%s = '%s'%s" % p for p in parts) != body:
            continue                                  # not a plain string constant (null, a call…): not used here
        for name, val, _sep in parts:
            out[name] = unescape(val, "const " + name)
    return out


def function_array(js, name):
    """the array `function NAME() { return [ … ]; }` returns, as text"""
    m = re.search(r"^function " + name + r"\(\) \{\n\treturn (\[.*?\]);\n\}$", js, re.M | re.S)
    if not m:
        fail("about.js: function %s() returning one array was not found" % name)
    return m.group(1)


def tokens(text, where):
    toks, i = [], 0
    spec = re.compile(r"\s+|//[^\n]*|/\*.*?\*/|" + STR + r"|_\(|\w+|[\[\],()]", re.S)
    while i < len(text):
        m = spec.match(text, i)
        if not m:
            fail("%s: cannot read %r" % (where, text[i:i + 40]))
        t = m.group(0)
        i = m.end()
        if t.isspace() or t.startswith("//") or t.startswith("/*"):
            continue
        toks.append(("str", unescape(m.group(1), where)) if m.group(1) is not None else ("sym", t))
    return toks


def parse_array(text, where, known):
    """a JS array of strings, _('strings'), known constants and arrays -> nested lists of str"""
    toks = tokens(text, where)
    pos = [0]

    def peek():
        return toks[pos[0]] if pos[0] < len(toks) else ("end", "")

    def take(kind, val=None):
        t = peek()
        if t[0] != kind or (val is not None and t[1] != val):
            fail("%s: expected %s, found %r" % (where, val or kind, t[1] or "the end"))
        pos[0] += 1
        return t[1]

    def value():
        k, v = peek()
        if k == "str":
            pos[0] += 1
            return v
        if (k, v) == ("sym", "_("):
            pos[0] += 1
            s = take("str")
            take("sym", ")")
            return s
        if (k, v) == ("sym", "["):
            pos[0] += 1
            out = []
            while peek() != ("sym", "]"):
                out.append(value())
                if peek() == ("sym", ","):
                    pos[0] += 1
                elif peek() != ("sym", "]"):
                    fail("%s: expected , or ] after an element, found %r" % (where, peek()[1]))
            pos[0] += 1
            return out
        if k == "sym" and re.fullmatch(r"[A-Za-z_]\w*", v):
            if v not in known:
                fail("%s: %s is not a string constant of the file" % (where, v))
            pos[0] += 1
            return known[v]
        fail("%s: cannot read %r here" % (where, v or "the end"))

    out = value()
    if peek()[0] != "end":
        fail("%s: text after the array: %r" % (where, peek()[1]))
    return out


def url(v, where):
    if not isinstance(v, str) or not re.fullmatch(r"https://[^\s\"'<>]+", v):
        fail("%s: %r is not an https address" % (where, v))
    return v


def text(v, where):
    if not isinstance(v, str) or not v.strip():
        fail("%s: %r is not a text" % (where, v))
    return v


def credits_of(js, known):
    out = []
    for i, e in enumerate(parse_array(function_array(js, "CREDITS"), "about.js CREDITS()", known)):
        w = "about.js CREDITS() entry %d" % (i + 1)
        if not isinstance(e, list) or len(e) not in (2, 3):
            fail("%s: [name, words] or [name, words, address] expected" % w)
        out.append({"name": text(e[0], w), "text": text(e[1], w), "url": url(e[2], w) if len(e) == 3 else None})
    return out


def thanks_of(js, known, vias):
    out = []
    for i, g in enumerate(parse_array(function_array(js, "THANKS"), "about.js THANKS()", known)):
        w = "about.js THANKS() group %d" % (i + 1)
        if not isinstance(g, list) or len(g) != 3 or not isinstance(g[2], list):
            fail("%s: [title, words, [people]] expected" % w)
        people = []
        for j, p in enumerate(g[2]):
            pw = "%s person %d" % (w, j + 1)
            if not isinstance(p, list) or not 1 <= len(p) <= 4 or not all(isinstance(x, str) for x in p):
                fail("%s: [name] · [handle, via] · [name, via, handle] · [name, via, handle, page] expected" % pw)
            if len(p) > 1 and p[1] not in vias:
                fail("%s: %r is not one of the page's services (%s)" % (pw, p[1], ", ".join(sorted(vias))))
            if len(p) == 1:
                people.append({"name": text(p[0], pw), "via": None, "handle": None, "page": None})
            elif len(p) == 2:
                people.append({"name": None, "via": p[1], "handle": text(p[0], pw), "page": None})
            else:
                people.append({"name": text(p[0], pw), "via": p[1], "handle": text(p[2], pw),
                               "page": url(p[3], pw) if len(p) == 4 else None})
        out.append({"title": text(g[0], w), "lead": text(g[1], w), "people": people})
    return out


def about_js(path):
    try:
        js = open(path, encoding="utf-8").read()
    except OSError as e:
        fail("%s: %s" % (path, e))
    known = consts(js)
    disc = known.get("DISCORD")
    if not disc:
        fail("about.js: no DISCORD address")
    url(disc, "about.js DISCORD")
    # the page's services: its VIA table, the names its GH / TG / DC constants stand for
    m = re.search(r"^const VIA = \{ (.*) \};$", js, re.M)
    if not m:
        fail("about.js: the VIA table was not found")
    vias = {}
    for part in m.group(1).split(", "):
        mm = re.fullmatch(r"(\w+): " + STR, part)
        if not mm:
            fail("about.js VIA: cannot read %r" % part)
        vias[mm.group(1)] = unescape(mm.group(2), "VIA")
    links = parse_array(re.search(r"^const LINKS = (\[.*?\]);$", js, re.M | re.S).group(1), "about.js LINKS", known) \
        if re.search(r"^const LINKS = ", js, re.M) else fail("about.js: LINKS was not found")
    dwords = [l[2] for l in links if isinstance(l, list) and len(l) == 3 and l[0] == disc]
    if len(dwords) != 1:
        fail("about.js LINKS: the Discord entry (its address, its name, its words) was not found once")
    return {"discord": disc, "discord_words": text(dwords[0], "about.js LINKS Discord"), "vias": vias,
            "credits": credits_of(js, known), "thanks": thanks_of(js, known, vias)}


# ---------------------------------------------------------------------------------------------------- the others
SPDX_EXPR = r"[A-Za-z0-9.+-]+(?: (?:OR|AND|WITH) [A-Za-z0-9.+-]+)*"


def sources(path):
    """SOURCES.txt's library lines: `  NAME VERSION (LICENCE; ROLE)` -> [{name, version, licence, role}]"""
    out = []
    for line in open(path, encoding="utf-8"):
        line = line.rstrip("\n")
        if not re.match(r"  [A-Za-z][\w ]*? \d[\w.]* \(", line):
            continue
        m = re.fullmatch(r"  ([A-Za-z][\w ]*?) (\d[\w.]*) \((" + SPDX_EXPR + r")(?:; (.*))?\)", line)
        if not m:
            fail("SOURCES.txt: a library line this reader cannot take (name version (licence; role)): %r" % line.strip())
        out.append({"name": m.group(1), "version": m.group(2), "licence": m.group(3), "role": m.group(4)})
    if not out:
        fail("SOURCES.txt: no library line")
    return out


def repo_url(path):
    m = re.search(r"^PETERPON_REPO_URL \?= (\S+)$", open(path, encoding="utf-8").read(), re.M)
    if not m:
        fail("%s: PETERPON_REPO_URL was not found" % path)
    return url(m.group(1), "PETERPON_REPO_URL")


def readme_sentence(path):
    paras = open(path, encoding="utf-8").read().split("\n\n")
    first = next((p for p in paras if p.strip() and not p.startswith("#")), "")
    m = re.match(r"(.+?\.)(\s|$)", " ".join(first.split()))
    if not m:
        fail("%s: no opening sentence" % path)
    return m.group(1)


def spdx(path):
    m = re.search(r"SPDX-License-Identifier: (" + SPDX_EXPR + r")", open(path, encoding="utf-8").read())
    if not m:
        fail("%s: no SPDX licence identifier" % path)
    return m.group(1)


def main():
    ap = argparse.ArgumentParser(add_help=False)
    for a in ("--about-js", "--repo-make", "--sources", "--readme", "--spdx"):
        ap.add_argument(a, required=True)
    ap.add_argument("--licence", action="append", default=[])
    try:
        a = ap.parse_args()
    except SystemExit:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    page = about_js(a.about_js)
    repo = repo_url(a.repo_make)
    lic = []
    for spec in a.licence:
        name, sep, path = spec.partition("=")
        if not sep or not name or not path:
            print(__doc__, file=sys.stderr)
            sys.exit(2)
        try:
            lic.append({"name": name, "text": open(path, encoding="utf-8", errors="replace").read()})
        except OSError as e:
            fail("%s: %s" % (path, e))
    # the README's opening sentence, its subject "It" when it opens with the program's name (the About lead names it above)
    what = readme_sentence(a.readme)
    if what.startswith("ponfigurator "):
        what = "It " + what[len("ponfigurator "):]
    doc = {"what": what, "licence": spdx(a.spdx), "parts": sources(a.sources),
           "links": {"repo": repo, "issues": repo.rstrip("/") + "/issues", "discord": page["discord"],
                     "discord_words": page["discord_words"]},
           "vias": page["vias"], "credits": page["credits"], "thanks": page["thanks"], "licences": lic}
    data = json.dumps(doc, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    out = ["/* generated by tools/about_gen.py: do not edit */", "static const char ponf_about[] ="]
    for i in range(0, len(data), 96):
        chunk = data[i:i + 96]
        out.append('\t"' + "".join(chr(b) if 32 <= b < 127 and b not in (34, 92, 63) else "\\%03o" % b for b in chunk) + '"')
    out[-1] += ";"
    print("\n".join(out))


if __name__ == "__main__":
    main()
