# Licences in omci-utils-ng

| what | licence | where it is stated |
|---|---|---|
| everything in this tree not listed below | GPL-2.0-only | `../LICENSE` (the GNU GPL version 2 text); every source file's first line (the second after a shebang): `SPDX-License-Identifier: GPL-2.0-only` |
| `src/slot_inspect/xz-embedded/` (the XZ decompressor from Linux `lib/xz/`, linked into `omng` for `slot_inspect`) | 0BSD | `xz-embedded-0BSD`; each file's own SPDX line |
| `lib/sha512crypt/crypt_sha512.c` (musl 1.2.6's SHA-512 crypt, imported: `lib/sha512crypt/README.md` names the two lines changed) | MIT (its own header: public domain) | `musl-COPYRIGHT`; the file's own SPDX line |
| musl (the C library, linked statically into `omng`, dynamically into `omcid`, `gh_issue` and `boot_readahead`) | MIT | `musl-COPYRIGHT` — musl is not in this tree (but for the imported file above); its notice is here because `omng` carries musl code |

`lib/gpon/gpon.h` re-expresses constants and structure layouts of the GPON drivers' ioctl ABI (Lantiq/Intel headers under BSD/GPL dual licence) as plain constants; no code is copied.

Usage texts. `gtop`, `otop`, `onu`, `optic` and `gexdump` stand for the command-line tools published with the GPON driver packages
(gpon_onu_drv / gpon_optic_drv 4.5.0, BSD-2-Clause OR GPL-2.0): where a line of their `-h` output follows the published tool's,
the file's header says so. The built-in commands `help`, `what` and `quit` of `omcid`'s and `ocal`'s command lines answer as the
Lantiq CLI library does (lib_cli, BSD-2-Clause OR GPL-2.0-only). Every other usage text is written for this tree.

Data files (JSON — the model library and the MIB documents of `src/presets/persona/` among them —, UCI configs, documentation)
carry no per-file line; `../LICENSE` covers them. The vendor's MIB templates and default EEPROM images that the build reads are
not in this tree: the OpenWrt tree's `scripts/fetch-vendor-files.py` takes them from the user's own copy of the module's
firmware. The files the build writes (`src/sfp_i2c/sfp_defaults.h` from those images, the MIB texts of `src/presets/persona/`
from their documents) are not kept here either.

A new source file starts with its licence line; a third-party file keeps its own identifier and gets its row above.
