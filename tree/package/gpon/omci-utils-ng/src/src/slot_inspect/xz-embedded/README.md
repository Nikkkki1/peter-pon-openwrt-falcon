# xz-embedded (vendored) — the XZ / MicroLZMA decoder of `omng slot_inspect`

Origin: Lasse Collin's **xz-embedded**, as carried in Linux **6.12.94** `lib/xz/` + `include/linux/xz.h` (byte-identical to
that release's files; every file is `SPDX-License-Identifier: 0BSD`). Licence text:
`LICENSES/xz-embedded-0BSD`. Used only by `src/slot_inspect/`: squashfs-xz blocks (`xz_dec_*`) and
EROFS lzma pclusters (`xz_dec_microlzma_*`).

| file | from | changed? |
|---|---|---|
| `xz.h` | `include/linux/xz.h` | no |
| `xz_private.h`, `xz_stream.h`, `xz_lzma2.h` | `lib/xz/` | no |
| `xz_dec_lzma2.c`, `xz_dec_stream.c` | `lib/xz/` | no |
| `xz_config.h` | ours (upstream's `userspace/xz_config.h` is the model) | — heap-free allocator, MicroLZMA on, BCJ off, the CRC32 lib/crc32's (`XZ_INTERNAL_CRC32 0`: upstream `lib/xz/xz_crc32.c` is not carried) |

sha256 of the unchanged files (re-vendor = copy them again and update this table):

```
e42bedbe78c0bb639506945838127e3b9c85933f658297f4c5732d8c596936dc  xz_dec_lzma2.c
d8bae2e220a180f740669be6d0889cea09ced08cd88ff1179edd2446fc783f4f  xz_dec_stream.c
f17a04b94fcd995111efcbb51b1e1530c882b0e84d9b524d5e674576104cf939  xz.h
5681cf01bdcfab8907c02194eeaf9d4415166b3b5d48b50a34df809276f63aa1  xz_lzma2.h
418ffc071af4fa78b6048eb5be4a980ea32b4f23df594dd07b3bfc087ac8d52a  xz_private.h
89e80af27003ad39f3122ad447861ec574fa235a0c6339c26bb48a53c3d9e12b  xz_stream.h
```

The vendored `.c` files are compiled only through `src/slot_inspect/si_xz.c` (which `#include`s them with the tree's strict
warnings relaxed for that one translation unit), so the files stay byte-identical to upstream. To check them against the
sha256 table above, in this directory: `grep -E '^[0-9a-f]{64}  ' README.md | sha256sum -c`.
