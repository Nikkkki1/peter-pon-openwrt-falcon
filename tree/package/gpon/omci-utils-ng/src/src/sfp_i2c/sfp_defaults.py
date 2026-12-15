#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""sfp_defaults.py — writes sfp_defaults.h at build time: the EEPROM images the sfp_i2c applet's `-d yes` loads when the
environment holds none (A0h: 256 bytes, A2h: 384 bytes). They are the vendor's default images, which this tree does not carry:
the OpenWrt tree's scripts/fetch-vendor-files.py takes them from a copy of the module's original firmware into
package/gpon/omci-utils-ng/vendor/ (sfp_default_a0.bin, sfp_default_a2.bin).

THE CHECKSUMS: the vendor's images carry wrong SFF-8472 check codes (A0h CC_BASE at byte 63 and CC_EXT at byte 95, A2h CC_DMI at
byte 95). The header carries every other byte as the vendor's image holds it and those three corrected — cc() below, the rule
of sfp_img.c sfp_checksums: CC_BASE = the low byte of the sum of bytes 0-62, CC_EXT of bytes 64-94, CC_DMI of A2h bytes 0-94.

THE DIRECTORY: $OMNG_VENDOR_SFP when set (the package Makefile passes VENDOR_SFP), else
  <the OpenWrt tree>/package/gpon/omci-utils-ng/vendor   (the OpenWrt tree: tools/vendor_mibs.py openwrt_dir)
USAGE  sfp_defaults.py --out FILE        write the header (only when its bytes change)
       sfp_defaults.py --check FILE      rc 1 when FILE is not what the images give
       sfp_defaults.py --make-sources    the two images, where they exist (one line: the Makefile's prerequisites)
EXIT   0 · 1 --check: differs · 2 an image is not supplied (one line naming the helper) or not its size · 3 usage
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "tools"))
import vendor_mibs  # noqa: E402  (the OpenWrt tree this one sits in)

IMAGES = (("sfp_default_a0", "sfp_default_a0.bin", 256, 0), ("sfp_default_a2", "sfp_default_a2.bin", 384, 1))


class NotSupplied(Exception):
    pass


def vendor_dir():
    d = os.environ.get("OMNG_VENDOR_SFP")
    if d:
        return os.path.abspath(d)
    return os.path.join(vendor_mibs.openwrt_dir(), "package", "gpon", "omci-utils-ng", "vendor")


def cc(b, page):
    """the image with its check codes recomputed: A0h (page 0) bytes 63 and 95, A2h (page 1) byte 95"""
    b = bytearray(b)
    if page == 0:
        b[63] = sum(b[0:63]) & 0xff
        b[95] = sum(b[64:95]) & 0xff
    else:
        b[95] = sum(b[0:95]) & 0xff
    return bytes(b)


def arr(name, b):
    s = "const u8 %s[%d] = {\n" % (name, len(b))
    for i in range(0, len(b), 16):
        s += "\t" + ", ".join("0x%02x" % x for x in b[i:i + 16]) + ",\n"
    return s + "};\n"


def render(a0, a2):
    """the header the two vendor images give"""
    return ("/* sfp_defaults.h — written at build time by sfp_defaults.py from the vendor's default EEPROM images. Do not edit.\n"
            " * No licence line: the bytes are the vendor's, supplied by the builder from the module's own firmware; this file\n"
            " * is no part of the repository and none of its licences covers them.\n"
            " * The bytes `-d yes` loads when the environment holds no image, their three check codes corrected.\n"
            " * The DEFINITIONS: included by sfp_img.c only (sfp_img.h declares them; a second includer is a duplicate symbol). */\n"
            "#ifndef SFP_DEFAULTS_H\n#define SFP_DEFAULTS_H\n" + arr("sfp_default_a0", cc(a0, 0)) +
            arr("sfp_default_a2", cc(a2, 1)) + "#endif\n")


def images():
    d = vendor_dir()
    out = []
    for _name, f, size, _page in IMAGES:
        p = os.path.join(d, f)
        if not os.path.isfile(p):
            raise NotSupplied("vendor file %s not supplied (looked in %s): run the OpenWrt tree's scripts/fetch-vendor-files.py "
                              "on a copy of the module's original firmware (see its --help), or name the directory in "
                              "OMNG_VENDOR_SFP" % (f, d))
        with open(p, "rb") as fh:
            b = fh.read()
        if len(b) != size:
            raise NotSupplied("vendor file %s holds %d bytes, not %d" % (p, len(b), size))
        out.append(b)
    return out


def main(argv):
    if argv == ["--make-sources"]:
        print(" ".join(p for p in (os.path.join(vendor_dir(), f) for _n, f, _s, _p in IMAGES) if os.path.isfile(p)))
        return 0
    if len(argv) != 2 or argv[0] not in ("--out", "--check"):
        print(__doc__.strip(), file=sys.stderr)
        return 3
    try:
        text = render(*images())
    except NotSupplied as e:
        print("sfp_defaults: %s" % e, file=sys.stderr)
        return 2
    try:
        with open(argv[1], encoding="utf-8") as fh:
            same = fh.read() == text
    except OSError:
        same = False
    if argv[0] == "--check":
        if not same:
            print("sfp_defaults: %s is not what the vendor's images give" % argv[1])
        return 0 if same else 1
    if not same:
        with open(argv[1] + ".tmp", "w", encoding="utf-8") as fh:
            fh.write(text)
        os.replace(argv[1] + ".tmp", argv[1])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
