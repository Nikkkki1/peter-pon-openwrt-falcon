#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""tested_gen.py TESTED_H README [--check] — the README's "Tested" section, generated from src/tested.h (the one home of what
has been run on a real board and a real computer): the text between the README's two markers is replaced by it (--check:
compared only, exit 1 when it differs). Exit 0 done or the same · 1 differs (--check) or a file could not be read · 2 usage."""
import re
import sys

BEGIN = "<!-- tested: generated from src/tested.h by tools/tested_gen.py; edit that file, not this section -->"
END = "<!-- /tested -->"


def lists(h):
    """tested.h -> (boards [(id, name)], hosts [(id, system, computer)], tested boards {id}, tested hosts {id})"""
    def define(name):
        m = re.search(r"^#define " + name + r"\b(.*?)(?<!\\)$", h, re.M | re.S)
        if not m:
            sys.exit("tested_gen: %s not found" % name)
        return m.group(1).replace("\\\n", " ")
    boards = re.findall(r'\{ "([^"]+)", "([^"]+)" \}', define("PONF_BOARD_NAMES"))
    hosts = re.findall(r'\{ "([^"]+)", "([^"]+)", "([^"]+)" \}', define("PONF_HOST_NAMES"))
    tb = set(re.findall(r'"([^"]+)"', define("PONF_TESTED_BOARDS")))
    th = set(re.findall(r'"([^"]+)"', define("PONF_TESTED_HOSTS")))
    # the notes: { "id", "words" "more words" } — the words may be C string pieces on several lines
    notes = {i: "".join(re.findall(r'"((?:[^"\\]|\\.)*)"', t)) for i, t in
             re.findall(r'\{ "([^"]+)",((?:\s*"(?:[^"\\]|\\.)*")+)\s*\}', define("PONF_TESTED_NOTES"))}
    if not boards or not hosts or not tb <= {b[0] for b in boards} or not th <= {x[0] for x in hosts}:
        sys.exit("tested_gen: tested.h's lists name an id its tables do not have")
    if not (tb | th) <= set(notes):
        sys.exit("tested_gen: PONF_TESTED_NOTES has no note for %s" % ", ".join(sorted((tb | th) - set(notes))))
    return boards, hosts, tb, th, notes


def section(h):
    boards, hosts, tb, th, notes = lists(h)
    cpu = {"x86_64": "x86-64", "arm64": "Apple silicon"}
    out = [BEGIN, "", "What this program has been run on so far. It supports every board and computer below; where it has not",
           "been run on the real thing, it says so where it matters.", "", "| board | run on |", "|---|---|"]
    out += ["| %s | %s |" % (n, notes[i] if i in tb else "not yet") for i, n in boards]
    out += ["", "| program for | run on |", "|---|---|"]
    out += ["| %s (%s) | %s |" % (s, cpu.get(i.split("-", 1)[1], i.split("-", 1)[1]), notes[i] if i in th else "not yet")
            for i, s, _c in hosts]
    out += ["", END]
    return "\n".join(out)


def main():
    a = [x for x in sys.argv[1:] if x != "--check"]
    if len(a) != 2:
        print(__doc__, file=sys.stderr)
        sys.exit(2)
    try:
        h = open(a[0], encoding="utf-8").read()
        r = open(a[1], encoding="utf-8").read()
    except OSError as e:
        sys.exit("tested_gen: %s" % e)
    if r.count(BEGIN) != 1 or r.count(END) != 1:
        sys.exit("tested_gen: %s has not exactly one pair of the section's markers" % a[1])
    new = r[:r.index(BEGIN)] + section(h) + r[r.index(END) + len(END):]
    if "--check" in sys.argv:
        sys.exit(0 if new == r else 1)
    if new != r:
        open(a[1], "w", encoding="utf-8").write(new)


if __name__ == "__main__":
    main()
