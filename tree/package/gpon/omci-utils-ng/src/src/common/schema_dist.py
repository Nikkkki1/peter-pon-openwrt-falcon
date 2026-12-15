#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""schema_dist.py — the status schema AS THE UNIT GETS IT: src/common/status_schema_v1.json written
compact — the same document, no whitespace between its tokens (28 KB less on the image; the repository keeps the readable one).
Its one reader on the unit, the logger's personal-data stripper, reads it as JSON. A member named twice in one object is refused:
JSON keeps only one of the two, so the second is a mistake in the source.

    schema_dist.py SRC OUT    write OUT (`make release` -> build/status_schema_v1.json, which the package installs)
rc 0 written · 2 usage / unreadable input / a member named twice
"""
import json, sys



def unique(pairs):
    """json's object hook: the object's members, refusing a name given twice"""
    seen = set()
    for k, _v in pairs:
        if k in seen:
            raise ValueError("member %r named twice in one object" % k)
        seen.add(k)
    return dict(pairs)


def main(argv):
    if len(argv) != 2:
        print('usage: schema_dist.py SRC OUT', file=sys.stderr)
        return 2
    try:
        with open(argv[0], encoding='utf-8') as f:
            src = json.load(f, object_pairs_hook=unique)
    except (OSError, ValueError) as e:
        print('schema_dist: %s: %s' % (argv[0], e), file=sys.stderr)
        return 2
    with open(argv[1] + '.tmp', 'w', encoding='utf-8') as f:
        f.write(json.dumps(src, ensure_ascii=False, separators=(',', ':')) + '\n')
    import os
    os.replace(argv[1] + '.tmp', argv[1])
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
