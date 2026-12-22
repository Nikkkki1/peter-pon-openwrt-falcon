# add-languages

Builds chosen language packages of the web interface into a copy of ONE firmware file, on a Linux or Windows computer. The
module then starts in that language, and an upgrade with the resulting file keeps it. How to use it is in
`doc/ADD-LANGUAGES.txt`.

It writes nothing it has not proven: before it adds anything it rebuilds the release's own file system and compares it with the
release byte for byte.

## Build

The programs are C, built for both systems with one pinned Zig toolchain. `SOURCES.txt` lists the three third-party archives with
their addresses and sha256; the Makefile checks them again.

```sh
# in a clone of the repository; the archives in lang_repack/dl/
python3 lang_repack/tools/fetch_toolchain.py
make -C lang_repack
```

`build/out/lang_repack` and `build/out/lang_repack.exe` carry no language yet. To attach the languages of a firmware you built
(`openwrt/` is the folder `setup.sh` made):

```sh
mkdir -p langs && cp openwrt/bin/packages/mips_34kc_16k/base/luci-i18n-peterpon-*.apk langs/
OPENWRT_DIR=openwrt python3 lang_repack/tools/mkpayload.py --label mine --out payload.bin \
    --image openwrt/bin/targets/lantiq/falcon/openwrt-lantiq-falcon-huawei_ma5671a-erofs-sysupgrade.bin --lang-dir langs \
    --attach lang_repack/build/out/lang_repack add-languages
```

## Licence

GPL-2.0-only. The libraries it links keep their own licences: `make -C lang_repack licences` collects them.
