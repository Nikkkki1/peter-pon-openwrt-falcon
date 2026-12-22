# SPDX-License-Identifier: GPL-2.0-only
#
# ponfigurator — the PC tool that identifies a FALC ON GPON module over SSH, installs Peter-Pon on it through the release's
# own installer scripts and sets it up. ONE self-contained program per OS, built from source with ONE pinned Zig toolchain
# (Zig 0.17.1: SOURCES.txt names its address and sha256):
#
#   make linux           build/out/ponfigurator                 x86_64 Linux, static (musl)
#   make windows         build/out/ponfigurator.exe             x86_64 Windows (mingw-w64), no DLL beside it
#   make macos-x86_64    build/out/ponfigurator-macos-x86_64    Intel macOS
#   make macos-arm64     build/out/ponfigurator-macos-arm64     Apple silicon macOS
#   make all             the four, and build/out/licences/ (what each program is made of: LICENCE_FILES, the list the
#                        About page carries too)
#   make test            the tests, where they are present: every flow on simulated modules, the
#                        transport's primitives, the pages' renderers; runs the Linux program
#   make dist            build/dist/ponfigurator/: the four programs, README.md, SOURCES.txt, licences/ and SHA256SUMS, the
#                        folder a release carries (deterministic)
#   make clean           remove build/obj and build/out (keeps the unpacked sources)
#
# The third-party sources are pinned tarballs, checked here by sha256 (never copied into this tree):
#   libssh2 1.11.1 (the SSH client; BSD-3-Clause) — fetched once from libssh2.org into LIBSSH2_DL; its sha256 is the one the
#     OpenWrt packages feed pins (feeds/packages/libs/libssh2 PKG_HASH)
#   mbedTLS 3.6.8 (libssh2's crypto; Apache-2.0 OR GPL-2.0-or-later) and zlib 1.3.2 (libssh2's compression, the release
#     archive's deflate; Zlib) — the tarballs OpenWrt's own build verified and keeps in its dl/ directory
# The identification core is omci-utils-ng's own source (OMNG: the SAME files the module's omng is built from).
#
# Variables: ZIG=<zig> (default: toolchain/zig-x86_64-linux-0.17.1/zig here) · DL=<a directory with the tarballs> (default: dl/
# here) · LIBSSH2_DL=<dir> (default: DL) · OMNG=<omci-utils-ng's source> and OWRT_PKG=<the OpenWrt packages> (defaults: the
# published tree's ../tree/package/…) · JOBS are make's -j.

ZIG_VERSION := 0.17.1
# this repository's own paths, where present (tests/*_paths.mk); else the defaults below
-include $(wildcard tests/*_paths.mk)
ZIG ?= $(CURDIR)/toolchain/zig-x86_64-linux-$(ZIG_VERSION)/zig
DL ?= $(CURDIR)/dl
LIBSSH2_DL ?= $(DL)
OMNG ?= ../tree/package/gpon/omci-utils-ng/src
OWRT_PKG ?= ../tree/package

B := build
SRC := $(B)/src
LIBSSH2_V := libssh2-1.11.1
MBEDTLS_V := mbedtls-3.6.8
ZLIB_V := zlib-1.3.2
XZ_V := xz-5.8.4
LIBSSH2_TB := $(LIBSSH2_V).tar.gz
MBEDTLS_TB := $(MBEDTLS_V).tar.bz2
ZLIB_TB := $(ZLIB_V).tar.xz
XZ_TB := $(XZ_V).tar.bz2
LIBSSH2_URL := https://libssh2.org/download/$(LIBSSH2_TB)
# libssh2: the OpenWrt packages feed's PKG_HASH for this release (feeds/packages/libs/libssh2/Makefile) · mbedTLS:
# package/libs/mbedtls PKG_HASH · zlib: tools/zlib PKG_HASH
LIBSSH2_SHA := d9ec76cbe34db98eec3539fe2c899d26b0c837cb3eb466a56b0f109cabf658f7
MBEDTLS_SHA := bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b
ZLIB_SHA := d7a0654783a4da529d1bb793b7ad9c3318020af77667bcae35f95d0e42a792f3
# xz: tools/xz PKG_HASH
XZ_SHA := 3340ae48f88665abc78d71dc43446fb3f7e70b48fd59844ac0e14958cef6e00b
# dropbear: package/network/services/dropbear PKG_HASH — only its curve25519.c (TweetNaCl as dropbear keeps it: Ed25519 and X25519
# for libssh2's mbedTLS backend, port/libssh2_ed25519.c), its header and LICENSE are taken from it
DROPBEAR_V := dropbear-2026.95
DROPBEAR_TB := $(DROPBEAR_V).tar.bz2
DROPBEAR_SHA := 931b8ed5e8f5493951af656bf0e52164e7cc49a073f8942fabb580472680ad36
DB := $(SRC)/$(DROPBEAR_V)

L := $(SRC)/$(LIBSSH2_V)
MB := $(SRC)/$(MBEDTLS_V)
ZL := $(SRC)/$(ZLIB_V)

LIBSSH2_SRCS := $(addprefix $(L)/src/,agent.c bcrypt_pbkdf.c channel.c comp.c chacha.c cipher-chachapoly.c crypt.c crypto.c \
	global.c hostkey.c keepalive.c kex.c knownhost.c mac.c misc.c packet.c pem.c poly1305.c publickey.c scp.c session.c \
	sftp.c transport.c userauth.c userauth_kbd_packet.c version.c)
# mbedTLS's crypto library (its library/Makefile OBJS_CRYPTO); X.509 and TLS are not used
MBEDTLS_CRYPTO := aes aesni aesce aria asn1parse asn1write base64 bignum bignum_core bignum_mod bignum_mod_raw block_cipher \
	camellia ccm chacha20 chachapoly cipher cipher_wrap cmac constant_time ctr_drbg des dhm ecdh ecdsa ecjpake ecp ecp_curves \
	entropy entropy_poll error gcm hkdf hmac_drbg lmots lms md md5 memory_buffer_alloc nist_kw oid padlock pem pk pk_ecc \
	pk_wrap pkcs12 pkcs5 pkparse pkwrite platform platform_util poly1305 psa_crypto psa_crypto_aead psa_crypto_cipher \
	psa_crypto_client psa_crypto_driver_wrappers_no_static psa_crypto_ecp psa_crypto_ffdh psa_crypto_hash psa_crypto_mac \
	psa_crypto_pake psa_crypto_random psa_crypto_rsa psa_crypto_se psa_crypto_slot_management psa_crypto_storage \
	psa_its_file psa_util ripemd160 rsa rsa_alt_helpers sha1 sha256 sha512 sha3 threading timing version version_features
MBEDTLS_SRCS := $(addprefix $(MB)/library/,$(addsuffix .c,$(MBEDTLS_CRYPTO)))
ZLIB_SRCS := $(addprefix $(ZL)/,adler32.c compress.c crc32.c deflate.c inflate.c inftrees.c inffast.c trees.c uncompr.c zutil.c)
# liblzma: the release's .7z holds LZMA / LZMA2 streams (and x86 BCJ); its raw decoder reads them. The file list and the
# configuration is port/xz_config.h; the linker drops the encoders
X := $(SRC)/$(XZ_V)/src
XZ_COMMON := alone_decoder alone_encoder auto_decoder block_buffer_decoder block_buffer_encoder block_decoder \
	block_encoder block_header_decoder block_header_encoder block_util common easy_buffer_encoder easy_decoder_memusage \
	easy_encoder easy_encoder_memusage easy_preset file_info filter_buffer_decoder filter_buffer_encoder filter_common \
	filter_decoder filter_encoder filter_flags_decoder filter_flags_encoder hardware_physmem index index_decoder \
	index_encoder index_hash lzip_decoder microlzma_decoder microlzma_encoder stream_buffer_decoder \
	stream_buffer_encoder stream_decoder stream_encoder stream_flags_common stream_flags_decoder stream_flags_encoder \
	string_conversion vli_decoder vli_encoder vli_size
XZ_SRCS := $(addprefix $(X)/liblzma/common/,$(addsuffix .c,$(XZ_COMMON))) \
	$(addprefix $(X)/liblzma/check/,check.c crc32_fast.c crc64_fast.c sha256.c) \
	$(addprefix $(X)/liblzma/lz/,lz_decoder.c lz_encoder.c lz_encoder_mf.c) \
	$(addprefix $(X)/liblzma/lzma/,fastpos_table.c lzma2_decoder.c lzma2_encoder.c lzma_decoder.c lzma_encoder.c \
		lzma_encoder_optimum_fast.c lzma_encoder_optimum_normal.c lzma_encoder_presets.c) \
	$(X)/liblzma/rangecoder/price_table.c \
	$(addprefix $(X)/liblzma/delta/,delta_common.c delta_decoder.c delta_encoder.c) \
	$(addprefix $(X)/liblzma/simple/,arm64.c arm.c armthumb.c ia64.c powerpc.c riscv.c simple_coder.c \
		simple_decoder.c simple_encoder.c sparc.c x86.c) \
	$(X)/common/tuklib_physmem.c
XZ_CFLAGS := -w -include port/xz_config.h -DTUKLIB_SYMBOL_PREFIX=lzma_ -DLZMA_API_STATIC \
	$(addprefix -I$(X)/liblzma/,api common check lz rangecoder lzma delta simple) -I$(X)/common

# omci-utils-ng's identification core: stick_id's board / maker verdicts (sid_core.c, its tables sticks_gen.h), the U-Boot
# partition's reader (uboot_inspect), the EEPROM record decoders it calls (sfp_i2c: built without the vendor's default images,
# SFP_IMG_NO_DEFAULTS), the Flash page's reading of the env layout (flash_map's fm_core.c with the U-Boot templates it parses,
# config_onu's co_uboot.c, and the board table common/omng_board.c), the JSON writer (common/omng_status.c) and lib/'s PURE
# pieces they use
OMNG_SRCS := $(OMNG)/src/stick_id/sid_core.c $(OMNG)/src/uboot_inspect/ui_core.c $(OMNG)/src/uboot_inspect/ui_hash.c \
	$(OMNG)/src/sfp_i2c/sfp_img.c $(OMNG)/src/sfp_i2c/sfp_rd.c $(OMNG)/src/common/omng_status.c \
	$(OMNG)/src/flash_map/fm_core.c $(OMNG)/src/config_onu/co_uboot.c $(OMNG)/src/common/omng_board.c \
	$(addprefix $(OMNG)/src/slot_inspect/,si_core.c si_erofs.c si_sqfs.c si_pkg.c si_xz.c) \
	$(addprefix $(OMNG)/lib/,str/str.c parse/parse.c crc32/crc32.c sha256/sha256.c mtd/mtd.c json/json.c arena/arena.c)
OMNG_INC := -I$(OMNG)/lib -I$(OMNG)/src/stick_id -I$(OMNG)/src/uboot_inspect -I$(OMNG)/src/sfp_i2c -I$(OMNG)/src/common \
	-I$(OMNG)/src/flash_map -I$(OMNG)/src/config_onu -I$(OMNG)/src/slot_inspect -I$(OMNG)/src/slot_inspect/xz-embedded

OUR_SRCS := $(wildcard src/*.c)
OUR_HDRS := $(wildcard src/*.h) $(B)/gen/page.h $(B)/gen/about_data.h

# Determinism: no __DATE__/__TIME__, paths mapped away, the same compiler and flags for every target.
# For size (the release file has a 10 MiB limit where it is published), and without unwind tables: plain C, nothing unwinds.
CFLAGS_COMMON := -Os -fno-unwind-tables -fno-asynchronous-unwind-tables -std=gnu11 -fno-ident -ffile-prefix-map=$(CURDIR)/= -ffile-prefix-map=$(abspath $(OMNG))/=omci-utils-ng/ \
	-D_FILE_OFFSET_BITS=64 -DNDEBUG -ffunction-sections -fdata-sections
LIBSSH2_CFLAGS := -w -DHAVE_CONFIG_H -DLIBSSH2_MBEDTLS -DLIBSSH2_HAVE_ZLIB -Iport -I$(L)/include -I$(L)/src -I$(MB)/include \
	-I$(ZL)
MBEDTLS_CFLAGS := -w -I$(MB)/include -I$(MB)/library
ZLIB_CFLAGS := -w -DHAVE_UNISTD_H
# our code and omci-utils-ng's: omci-utils-ng's warning set, warnings are errors
WARN := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wno-unused-parameter -Wno-format-truncation -Werror
OMNG_CFLAGS := $(WARN) -DSFP_IMG_NO_DEFAULTS $(OMNG_INC)
OUR_CFLAGS := $(WARN) -D_GNU_SOURCE -Isrc -I$(B)/gen $(OMNG_INC) -isystem $(L)/include -isystem $(MB)/include -isystem $(ZL) \
	-isystem $(X)/liblzma/api -DLZMA_API_STATIC

T_linux := x86_64-linux-musl
T_windows := x86_64-windows-gnu
T_macos-x86_64 := x86_64-macos
T_macos-arm64 := aarch64-macos
LDFLAGS_linux := -static -s -Wl,--gc-sections
LDFLAGS_windows := -s -Wl,--gc-sections port/win/ponfigurator.rc -lws2_32 -lbcrypt -lshell32
LDFLAGS_macos-x86_64 := -s -Wl,-dead_strip
LDFLAGS_macos-arm64 := -s -Wl,-dead_strip
EXE_linux := ponfigurator
EXE_windows := ponfigurator.exe
EXE_macos-x86_64 := ponfigurator-macos-x86_64
EXE_macos-arm64 := ponfigurator-macos-arm64
TARGETS := linux windows macos-x86_64 macos-arm64

.PHONY: all $(TARGETS) clean sources licences test readme dist
all: $(TARGETS) licences readme
# the README's "Tested" section, from src/tested.h (the one home of what has been run on a real board and a real computer)
readme:
	python3 tools/tested_gen.py src/tested.h README.md
# the folder a release carries: build/dist/ponfigurator/ — the four programs (mode 755), README.md, SOURCES.txt, licences/,
# and SHA256SUMS over every other file of the folder (sorted, relative paths). The same tree gives the same bytes: the
# programs are linked without a timestamp, the rest are copies.
DIST := $(B)/dist/ponfigurator
dist: all
	rm -rf $(B)/dist && mkdir -p $(DIST)/licences
	install -m 755 $(addprefix $(B)/out/,$(foreach t,$(TARGETS),$(EXE_$(t)))) $(DIST)/
	install -m 644 README.md SOURCES.txt $(DIST)/
	install -m 644 $(B)/out/licences/* $(DIST)/licences/
	cd $(DIST) && find . -type f ! -name SHA256SUMS | sed 's|^\./||' | LC_ALL=C sort | xargs sha256sum > SHA256SUMS
sources: $(SRC)/.ok-$(LIBSSH2_V) $(SRC)/.ok-$(MBEDTLS_V) $(SRC)/.ok-$(ZLIB_V) $(SRC)/.ok-$(XZ_V) $(SRC)/.ok-$(DROPBEAR_V)

# libssh2's tarball is fetched once into LIBSSH2_DL (the only download of the build); the sha256 below decides
$(LIBSSH2_DL)/$(LIBSSH2_TB):
	@mkdir -p $(LIBSSH2_DL)
	curl -fL --max-time 300 -o $@.part $(LIBSSH2_URL)
	mv $@.part $@

# patches/<source>-*.patch apply on top, in name order, with no fuzz (each one says why at its top)
define unpack
$(SRC)/.ok-$(1): $(2)/$(3) $(wildcard patches/$(1)-*.patch)
	@mkdir -p $(SRC)
	@echo "$(4)  $(2)/$(3)" | sha256sum -c --quiet - || { echo "$(3) does not match its pinned sha256" >&2; exit 1; }
	rm -rf $(SRC)/$(1)
	tar -C $(SRC) $(5) -xf $(2)/$(3)
	@for p in $(sort $(wildcard patches/$(1)-*.patch)); do echo "patch $$$$p"; patch -s -F0 -d $(SRC)/$(1) -p1 < $$$$p || exit 1; done
	@touch $$@
endef
$(eval $(call unpack,$(LIBSSH2_V),$(LIBSSH2_DL),$(LIBSSH2_TB),$(LIBSSH2_SHA),-z))
$(eval $(call unpack,$(MBEDTLS_V),$(DL),$(MBEDTLS_TB),$(MBEDTLS_SHA),-j))
$(eval $(call unpack,$(ZLIB_V),$(DL),$(ZLIB_TB),$(ZLIB_SHA),-J))
$(eval $(call unpack,$(XZ_V),$(DL),$(XZ_TB),$(XZ_SHA),-j))

$(LIBSSH2_SRCS): $(SRC)/.ok-$(LIBSSH2_V) ;
$(MBEDTLS_SRCS): $(SRC)/.ok-$(MBEDTLS_V) ;
$(ZLIB_SRCS): $(SRC)/.ok-$(ZLIB_V) ;
$(XZ_SRCS): $(SRC)/.ok-$(XZ_V) ;
# dropbear: the three files only (its other headers would shadow port/dropbear/'s for curve25519.c), checked like the others
$(SRC)/.ok-$(DROPBEAR_V): $(DL)/$(DROPBEAR_TB)
	@mkdir -p $(SRC)
	@echo "$(DROPBEAR_SHA)  $(DL)/$(DROPBEAR_TB)" | sha256sum -c --quiet - || { echo "$(DROPBEAR_TB) does not match its pinned sha256" >&2; exit 1; }
	rm -rf $(DB)
	tar -C $(SRC) -xjf $(DL)/$(DROPBEAR_TB) $(DROPBEAR_V)/src/curve25519.c $(DROPBEAR_V)/src/curve25519.h $(DROPBEAR_V)/LICENSE
	@touch $@
$(DB)/src/curve25519.c $(DB)/src/curve25519.h $(DB)/LICENSE: $(SRC)/.ok-$(DROPBEAR_V) ;

# the toolchain: fetched by FETCH_ZIG where this repository has one, else named by ZIG= (SOURCES.txt: its address and sha256)
$(ZIG):
	$(if $(FETCH_ZIG),$(FETCH_ZIG),@echo "no Zig $(ZIG_VERSION) at $(ZIG): get it (SOURCES.txt names its address and sha256) and give ZIG=<its zig>" >&2; exit 1)

# the page the program serves — its HTML, its style sheet and its script — embedded as C strings (tools/embed.py)
$(B)/gen/page.h: src/page.html src/app.css src/app.js tools/embed.py
	@mkdir -p $(@D)
	{ python3 tools/embed.py src/page.html ponf_page && python3 tools/embed.py src/app.css ponf_css && \
	  python3 tools/embed.py src/app.js ponf_js; } > $@.tmp && mv $@.tmp $@

# the About page's facts (tools/about_gen.py), each from the file that owns it: the firmware's own About page (the people the
# project credits and thanks, the Discord address), omci-utils-ng's package Makefile (the repository), SOURCES.txt (the
# libraries), README.md (what the program does), and the licence texts that travel with the programs (LICENCE_FILES, the same
# list `make licences` copies). An entry the generator cannot read whole stops the build.
ABOUT_JS := $(OWRT_PKG)/luci-app-gpon/htdocs/luci-static/resources/view/gpon/about.js
REPO_MK := $(OWRT_PKG)/gpon/omci-utils-ng/Makefile
ZIGDIR = $(dir $(ZIG))
LICENCE_FILES = GPL-2.0.txt=$(OMNG)/LICENSE libssh2-COPYING.txt=$(L)/COPYING mbedtls-LICENSE.txt=$(MB)/LICENSE \
	zlib-LICENSE.txt=$(ZL)/LICENSE xz-COPYING.txt=$(SRC)/$(XZ_V)/COPYING xz-COPYING.0BSD.txt=$(SRC)/$(XZ_V)/COPYING.0BSD dropbear-LICENSE.txt=$(DB)/LICENSE \
	xz-embedded-README.md=$(OMNG)/src/slot_inspect/xz-embedded/README.md musl-COPYRIGHT.txt=$(ZIGDIR)lib/libc/musl/COPYRIGHT \
	mingw-w64-COPYING.txt=$(ZIGDIR)lib/libc/mingw/COPYING zig-LICENSE.txt=$(ZIGDIR)LICENSE
$(B)/gen/about_data.h: tools/about_gen.py $(ABOUT_JS) $(REPO_MK) SOURCES.txt README.md src/main.c $(OMNG)/LICENSE \
		$(SRC)/.ok-$(LIBSSH2_V) $(SRC)/.ok-$(MBEDTLS_V) $(SRC)/.ok-$(ZLIB_V) $(SRC)/.ok-$(XZ_V) $(SRC)/.ok-$(DROPBEAR_V) | $(ZIG)
	@mkdir -p $(@D)
	python3 tools/about_gen.py --about-js $(ABOUT_JS) --repo-make $(REPO_MK) --sources SOURCES.txt --readme README.md \
		--spdx src/main.c $(addprefix --licence ,$(LICENCE_FILES)) > $@.tmp && mv $@.tmp $@

# $(1) = linux | windows | macos-x86_64 | macos-arm64
define target
O_$(1) := $(B)/obj/$(1)
LIBSSH2_OBJS_$(1) := $$(patsubst $(SRC)/%.c,$$(O_$(1))/%.o,$(LIBSSH2_SRCS))
MBEDTLS_OBJS_$(1) := $$(patsubst $(SRC)/%.c,$$(O_$(1))/%.o,$(MBEDTLS_SRCS))
ZLIB_OBJS_$(1) := $$(patsubst $(SRC)/%.c,$$(O_$(1))/%.o,$(ZLIB_SRCS))
XZ_OBJS_$(1) := $$(patsubst $(SRC)/%.c,$$(O_$(1))/%.o,$(XZ_SRCS))
ED_OBJS_$(1) := $$(O_$(1))/ed25519/curve25519.o $$(O_$(1))/ed25519/libssh2_ed25519.o
OMNG_OBJS_$(1) := $$(patsubst $(OMNG)/%.c,$$(O_$(1))/omng/%.o,$(OMNG_SRCS))
OUR_OBJS_$(1) := $$(patsubst src/%.c,$$(O_$(1))/ours/%.o,$(OUR_SRCS))
ALL_OBJS_$(1) := $$(OUR_OBJS_$(1)) $$(OMNG_OBJS_$(1)) $$(LIBSSH2_OBJS_$(1)) $$(MBEDTLS_OBJS_$(1)) $$(ZLIB_OBJS_$(1)) $$(XZ_OBJS_$(1)) \
	$$(ED_OBJS_$(1))

# (every libssh2 object depends on its stamp: crypto.c #includes the backend mbedtls.c, which a patch changes)
$$(LIBSSH2_OBJS_$(1)): $$(O_$(1))/%.o: $(SRC)/%.c port/libssh2_config.h $(SRC)/.ok-$(LIBSSH2_V) | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(LIBSSH2_CFLAGS) -c $$< -o $$@
$$(MBEDTLS_OBJS_$(1)): $$(O_$(1))/%.o: $(SRC)/%.c | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(MBEDTLS_CFLAGS) -c $$< -o $$@
$$(O_$(1))/ed25519/curve25519.o: $(DB)/src/curve25519.c port/dropbear/includes.h port/dropbear/dbrandom.h | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) -w -Iport/dropbear -I$(MB)/include -c $$< -o $$@
$$(O_$(1))/ed25519/libssh2_ed25519.o: port/libssh2_ed25519.c port/libssh2_config.h $(SRC)/.ok-$(LIBSSH2_V) | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(LIBSSH2_CFLAGS) -I$(DB)/src -c $$< -o $$@
$$(XZ_OBJS_$(1)): $$(O_$(1))/%.o: $(SRC)/%.c port/xz_config.h | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(XZ_CFLAGS) -c $$< -o $$@
$$(ZLIB_OBJS_$(1)): $$(O_$(1))/%.o: $(SRC)/%.c | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(ZLIB_CFLAGS) -c $$< -o $$@
$$(OMNG_OBJS_$(1)): $$(O_$(1))/omng/%.o: $(OMNG)/%.c | $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(OMNG_CFLAGS) -MMD -MP -c $$< -o $$@
$$(OUR_OBJS_$(1)): $$(O_$(1))/ours/%.o: src/%.c $(OUR_HDRS) | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(OUR_CFLAGS) -c $$< -o $$@
-include $$(OMNG_OBJS_$(1):.o=.d)
# the flags are in this file: a change to it rebuilds every object, never a mix of two builds
$$(ALL_OBJS_$(1)): Makefile

$(B)/out/$(EXE_$(1)): $$(ALL_OBJS_$(1)) $$(if $$(filter windows,$(1)),port/win/ponfigurator.rc port/win/ponfigurator.manifest)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $$(ALL_OBJS_$(1)) $(LDFLAGS_$(1)) -o $$@
	@rm -f $(B)/out/$(basename $(EXE_$(1))).pdb
	$$(if $$(filter windows,$(1)),python3 tools/pe_no_timestamp.py $$@)
$(1): $(B)/out/$(EXE_$(1))
endef
$(foreach t,$(TARGETS),$(eval $(call target,$(t))))

# what the programs are made of: our code and omci-utils-ng's GPL-2.0-only; libssh2 (BSD-3-Clause, its COPYING), mbedTLS
# (Apache-2.0 OR GPL-2.0-or-later: used under GPL-2.0-or-later, its LICENSE), zlib (Zlib), xz's liblzma (0BSD), xz-embedded
# (0BSD, slot_inspect's decoder: its README), musl (MIT: the Linux program),
# mingw-w64's runtime (the Windows program, its COPYING), Zig's compiler runtime (MIT)
licences: sources $(ZIG)
	rm -rf $(B)/out/licences && mkdir -p $(B)/out/licences
	@for f in $(LICENCE_FILES); do echo "cp $${f#*=} $(B)/out/licences/$${f%%=*}"; cp "$${f#*=}" "$(B)/out/licences/$${f%%=*}" || exit 1; done
	cp SOURCES.txt $(B)/out/licences/SOURCES.txt

# the tests' rules, where the tests are present (tests/*_rules.mk: they drive this repository's simulators of the modules)
-include $(wildcard tests/*_rules.mk)

clean:
	rm -rf $(B)/obj $(B)/out $(B)/gen
