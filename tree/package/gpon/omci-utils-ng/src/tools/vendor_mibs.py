#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""vendor_mibs.py — where this tree finds the vendor's MIB templates, and the three test templates made from them.

The MIB templates (etc/mibs/*.ini) are the vendor's files: this tree does not carry them. The OpenWrt tree's helper
scripts/fetch-vendor-files.py writes them into package/gpon/gpon-stack-config/files/etc/mibs/ from a copy of the module's
original firmware. Two readers here need them:
  · the persona library's compiler (src/presets/lib_dist.py): which classes and instances the module's own templates hold;
  · the tests: three templates under src/omcid/test/fixtures/mibs/ (made by --fixtures, not kept in git), each the supplied
    file, with the original firmware's OLT-G line (class 131 instance 0) where the image's differs.

THE DIRECTORY: $OMNG_VENDOR_MIBS when set (the package Makefile and `make VENDOR_MIBS=…` set it), else
  <the OpenWrt tree>/package/gpon/gpon-stack-config/files/etc/mibs
THE OPENWRT TREE (openwrt_dir; the Makefile reads the same places): $OMNG_OPENWRT
when set (make exports it); else the first that holds the GPON stack's package of: the place a local make fragment of this
tree names (site/*.mk: OMNG_OPENWRT_REL, relative to the directory above this tree — a checkout that keeps the OpenWrt tree
beside it) and the OpenWrt tree this tree sits in (package/gpon/omci-utils-ng/src: four levels up); else the first of them.
A template absent there stops the reader with one line naming the helper (exit 2 here).

USAGE  vendor_mibs.py --dir         print the directory
       vendor_mibs.py --openwrt     print the OpenWrt tree's directory
       vendor_mibs.py --fixtures    write the three test templates (only those whose bytes change); print their directory
       vendor_mibs.py --make-targets   the three test templates' paths (relative to omci-utils-ng) on one line: the Makefile's
                                    file targets
       vendor_mibs.py --make-sources   the supplied templates they are made from that exist, on one line: their prerequisites
                                    (an absent one is none: the recipe then stops with the helper's line)
EXIT   0 · 2 a template is not supplied · 3 usage
"""
import glob, os, re, sys

OMNG = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
REL = os.path.join("package", "gpon", "gpon-stack-config", "files", "etc", "mibs")
FIXTURE_DIR = os.path.join(OMNG, "src", "omcid", "test", "fixtures", "mibs")
# the test templates: name -> the original firmware's OLT-G attribute 4, which the image's template no longer states (the
# image's OLT-G line ends at attribute 3; the original's gave attribute 4 a text token the loader copies as bytes)
FIXTURES = {"data_1g_8q_us1280_ds512.ini": "0x0000000000000000000000000000",
            "data_1v_8q.ini": "0x0000000000000000000000000000",
            "alu_voice_4g_8q.ini": None}


class NotSupplied(Exception):
    pass


def openwrt_dir():
    """the OpenWrt tree: $OMNG_OPENWRT; else the first that holds the GPON stack's package of a local make fragment's
    OMNG_OPENWRT_REL (site/*.mk, relative to the directory above this tree) and the tree this one sits in (four levels up);
    else the first of those two"""
    d = os.environ.get("OMNG_OPENWRT")
    if d:
        return os.path.abspath(d)
    cands = []
    for f in sorted(glob.glob(os.path.join(OMNG, "site", "*.mk"))):
        with open(f, encoding="utf-8") as fh:
            m = re.search(r"^OMNG_OPENWRT_REL\s*:?=\s*(\S+)\s*$", fh.read(), re.M)
        if m:
            cands.append(os.path.abspath(os.path.join(OMNG, "..", m.group(1))))
    cands.append(os.path.abspath(os.path.join(OMNG, "..", "..", "..", "..")))
    for c in cands:   # the layout is the one whose gpon-stack-config package is there (its mibs/ may not exist yet)
        if os.path.isdir(os.path.join(c, "package", "gpon", "gpon-stack-config")):
            return c
    return cands[0]


def vendor_dir():
    d = os.environ.get("OMNG_VENDOR_MIBS")
    if d:
        return os.path.abspath(d)
    return os.path.join(openwrt_dir(), REL)


def template(name):
    """the path of the supplied template name; NotSupplied (one line) when it is absent"""
    d = vendor_dir()
    p = os.path.join(d, name)
    if not os.path.isfile(p):
        raise NotSupplied("vendor file %s not supplied (looked in %s): run the OpenWrt tree's scripts/fetch-vendor-files.py "
                          "on a copy of the module's original firmware (see its --help), or name the directory in "
                          "OMNG_VENDOR_MIBS" % (name, d))
    return p


def fixture_text(name):
    with open(template(name), encoding="utf-8", errors="surrogateescape") as f:
        t = f.read()
    tok = FIXTURES[name]
    if tok:
        t, n = re.subn(r'(?m)^(131 0 "[^"]*" "[^"]*" "[^"]*")$', r"\1 " + tok, t)
        if n != 1:
            raise NotSupplied("vendor file %s: %d OLT-G lines ending at attribute 3 (expected one)" % (name, n))
    return t


def fixtures():
    """write the three test templates where their bytes differ; their directory"""
    texts = {n: fixture_text(n) for n in FIXTURES}
    os.makedirs(FIXTURE_DIR, exist_ok=True)
    for n, t in texts.items():
        p = os.path.join(FIXTURE_DIR, n)
        b = t.encode("utf-8", "surrogateescape")
        try:
            with open(p, "rb") as f:
                if f.read() == b:
                    continue
        except OSError:
            pass
        with open(p + ".tmp", "wb") as f:
            f.write(b)
        os.replace(p + ".tmp", p)
    return FIXTURE_DIR


def main(argv):
    if argv == ["--make-targets"]:
        print(" ".join(os.path.relpath(os.path.join(FIXTURE_DIR, n), OMNG) for n in FIXTURES))
        return 0
    if argv == ["--make-sources"]:
        print(" ".join(p for p in (os.path.join(vendor_dir(), n) for n in FIXTURES) if os.path.isfile(p)))
        return 0
    if argv not in (["--dir"], ["--fixtures"], ["--openwrt"]):
        print(__doc__.strip(), file=sys.stderr)
        return 3
    try:
        print(vendor_dir() if argv == ["--dir"] else openwrt_dir() if argv == ["--openwrt"] else fixtures())
    except NotSupplied as e:
        print("vendor_mibs: %s" % e, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
