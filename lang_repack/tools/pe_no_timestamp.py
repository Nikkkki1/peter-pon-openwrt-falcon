#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""pe_no_timestamp.py FILE.exe — zero the COFF header's TimeDateStamp of a PE file in place, so the same source builds the same
.exe (Zig's lld-link writes the link time there and takes no option against it). The field is informational: Windows does not
read it to load the program. Exit 0 done · 1 not a PE file · 2 usage."""
import struct, sys

if len(sys.argv) != 2 or sys.argv[1] in ("-h", "--help"):
    print(__doc__)
    sys.exit(0 if len(sys.argv) == 2 else 2)
with open(sys.argv[1], "r+b") as f:
    d = f.read(4096)
    pe = struct.unpack_from("<I", d, 0x3c)[0] if d[:2] == b"MZ" else None
    if pe is None or d[pe:pe + 4] != b"PE\0\0":
        print(f"pe_no_timestamp: {sys.argv[1]} is not a PE file", file=sys.stderr)
        sys.exit(1)
    f.seek(pe + 8)
    f.write(b"\0\0\0\0")
