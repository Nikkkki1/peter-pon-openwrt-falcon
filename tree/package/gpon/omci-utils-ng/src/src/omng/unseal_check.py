#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""unseal_check.py — before omng's release link: no global an applet defines may be defined anywhere else.

    unseal_check.py --nm <cross gcc-nm> --applet 'NAME=obj …' … --other 'obj-or-archive …'

The plain build seals each applet (ld -r, then every global but omng_<applet>_main made LOCAL), so two applets, or an applet and
lib/ or the C library, may use one global name. omng's release link reads the applets' LTO objects UNSEALED (one optimisation
unit), and there such a name either fails the link (two definitions in objects: loud) or is rebound SILENTLY (an archive member
nobody else pulls in loses its definition to the applet's, and every other caller gets the applet's function). This refuses
both before the link: every global an applet's objects DEFINE (its own main excepted) must be defined nowhere else — in no other
applet and in none of --other (main.o, the shared modules, libng.a, libubus / libubox, libc.a, libgcc.a: every object and every
archive member, pulled in or not). gcc-nm reads an LTO object's symbols from its GIMPLE (plain nm sees only __gnu_lto_slim).
Exit 0 none · 1 a name defined twice (each printed with both places) · 2 BROKEN PROBE (no applet global or no other global read:
an nm that printed nothing is not a pass).
"""
import argparse, subprocess, sys

LTO_MARKERS = ("__gnu_lto_slim", "__gnu_lto_v1")   # (an LTO object's own markers, in every one of them)


def defined(nm, paths):
    """{name: [where…]} of every global DEFINED in paths (objects or archives; `where` = file or archive[member])"""
    out = {}
    r = subprocess.run([nm, "--defined-only", "--extern-only", "--portability"] + paths, capture_output=True, text=True)
    if r.returncode != 0:
        sys.exit("unseal_check: BROKEN PROBE: %s failed (rc %d): %s" % (nm, r.returncode, r.stderr.strip()[:400]))
    where = paths[0] if len(paths) == 1 else None
    for line in r.stdout.splitlines():
        if line.endswith(":") and " " not in line.strip():
            where = line[:-1]
            continue
        w = line.split()
        if len(w) >= 2 and len(w[1]) == 1 and w[0] not in LTO_MARKERS:
            out.setdefault(w[0], []).append(where or "?")
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--nm", required=True)
    ap.add_argument("--applet", action="append", default=[])
    ap.add_argument("--other", required=True)
    a = ap.parse_args()
    seen, bad, napp = {}, [], 0
    for spec in a.applet:
        name, _, objs = spec.partition("=")
        objs = objs.split()
        if not name or not objs:
            print("unseal_check: BROKEN PROBE: applet spec %r" % spec); return 2
        for sym, where in defined(a.nm, objs).items():
            if sym == "omng_%s_main" % name:
                continue
            napp += 1
            if sym in seen or len(where) > 1:
                bad.append("%s: defined by applet %s (%s)%s" % (sym, name, ", ".join(where),
                           " and by applet %s (%s)" % seen[sym] if sym in seen else ""))
            seen[sym] = (name, ", ".join(where))
    other = defined(a.nm, a.other.split())
    if not napp or not other:
        print("unseal_check: BROKEN PROBE: %d applet global(s), %d other global(s) read" % (napp, len(other))); return 2
    for sym, (name, where) in sorted(seen.items()):
        if sym in other:
            bad.append("%s: defined by applet %s (%s) and by %s" % (sym, name, where, ", ".join(other[sym][:3])))
    for b in bad:
        print("unseal_check: FAIL " + b)
    print("unseal_check: %s — %d applet global(s) against each other and %d global(s) of the rest of the link"
          % ("FAIL" if bad else "PASS", napp, len(other)))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
