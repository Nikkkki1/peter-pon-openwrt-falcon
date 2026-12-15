#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""kb_dist.py — the knowledge base as the unit gets it: src/kb/kb.json without the provenance texts nothing on the unit reads,
written as compact JSON. The repository's kb.json says where each row comes from; the unit's copy keeps what its one reader,
kb.uc, reads (the vendors' name and aka; the owners' from, to, vendor and owner; vendor_specific; olt_keyed_from; the
olt_keyed_classes' from and to; g988_names; kb), never a `src` or a *_src text.

    kb_dist.py SRC OUT            write OUT (the release build: `make release` -> build/kb.json, installed by the package)
    kb_dist.py --check SRC OUT    OUT == what SRC gives, byte for byte, AND OUT == SRC minus the stripped keys, as data
rc 0 ok · 1 --check found a difference · 2 usage / unreadable input

STRIPPED: every key ending in @ (a maintainer's note, at any depth), the top-level keys in TOP_DROP, and `src` in every entry of
vendors, owners and olt_keyed_classes. A key the unit reads is never listed here.
"""
import json, sys

TOP_DROP = ('about', 'olt_keyed_src', 'olt_keyed_classes_src', 'vendor_specific_src', 'g988_names_src')
ENTRY_DROP = 'src'
TABLES = ('vendors', 'owners', 'olt_keyed_classes')


def notes_dropped(o):
    """the document without its keys ending in @, at any depth (the source's one rule for a maintainer's note)"""
    if isinstance(o, dict):
        return {k: notes_dropped(v) for k, v in o.items() if not k.endswith("@")}
    return [notes_dropped(v) for v in o] if isinstance(o, list) else o


def dist(d):
    d = notes_dropped(d)
    out = {}
    for k, v in d.items():
        if k in TOP_DROP:
            continue
        if k in TABLES and isinstance(v, dict):
            v = {n: {a: b for a, b in e.items() if a != ENTRY_DROP} if isinstance(e, dict) else e for n, e in v.items()}
        elif k in TABLES and isinstance(v, list):
            v = [{a: b for a, b in e.items() if a != ENTRY_DROP} if isinstance(e, dict) else e for e in v]
        out[k] = v
    return out


def text(d):
    return json.dumps(dist(d), ensure_ascii=False, separators=(',', ':')) + '\n'


def main(argv):
    check = argv[:1] == ['--check']
    args = argv[1:] if check else argv
    if len(args) != 2:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    try:
        src = json.load(open(args[0], encoding='utf-8'))
    except (OSError, ValueError) as e:
        print('kb_dist: cannot read %s: %s' % (args[0], e), file=sys.stderr)
        return 2
    want = text(src)
    if not check:
        with open(args[1], 'w', encoding='utf-8') as f:
            f.write(want)
        return 0
    try:
        got = open(args[1], encoding='utf-8').read()
    except OSError as e:
        print('kb_dist: FAIL %s: %s (run `make release`, or `python3 src/kb/kb_dist.py %s %s`)' % (args[1], e, args[0], args[1]))
        return 1
    bad = []
    if got != want:
        bad.append('%s is not what %s gives (stale: regenerate it)' % (args[1], args[0]))
    # independent of dist(): every key the generated file holds is the source's value, and every source key it lacks is listed
    g = json.loads(got)

    def notes_left(o, at):
        """the maintainer's notes (keys ending in @) the generated file still holds, by path — its own walk, not dist()'s"""
        if isinstance(o, dict):
            return [x for k, v in o.items() for x in ([at + k] if k.endswith('@') else notes_left(v, at + k + '.'))]
        return [x for i, v in enumerate(o) for x in notes_left(v, at + '%d.' % i)] if isinstance(o, list) else []
    for n in notes_left(g, ''):
        bad.append('the maintainer\'s note %s should be stripped' % n)
    for k, v in src.items():
        if k in TOP_DROP or k.endswith('@'):
            if k in g:
                bad.append('top-level %s should be stripped' % k)
            continue
        if k not in g:
            bad.append('top-level %s is missing' % k)
            continue
        if k in TABLES:
            ents = v.items() if isinstance(v, dict) else enumerate(v)
            for n, e in ents:
                ge = g[k][n]
                for a, b in e.items():
                    if a == ENTRY_DROP or a.endswith('@'):
                        if a in ge:
                            bad.append('%s[%s].%s should be stripped' % (k, n, a))
                    elif ge.get(a) != notes_dropped(b):
                        bad.append('%s[%s].%s differs' % (k, n, a))
                if set(ge) - set(e):
                    bad.append('%s[%s] has keys the source lacks' % (k, n))
            if len(g[k]) != len(v):
                bad.append('%s: %d entries, the source %d' % (k, len(g[k]), len(v)))
        elif g[k] != notes_dropped(v):
            bad.append('top-level %s differs' % k)
    if set(g) - set(src):
        bad.append('keys the source lacks: %s' % sorted(set(g) - set(src)))
    for b in bad[:20]:
        print('kb_dist: FAIL ' + b)
    if not bad:
        print('kb_dist: %s = %s minus the provenance (%d -> %d bytes)' % (args[1], args[0], len(open(args[0], 'rb').read()),
                                                                        len(got.encode('utf-8'))))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
