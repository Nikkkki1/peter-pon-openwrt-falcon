# SPDX-License-Identifier: GPL-2.0-only
#
# lang_repack — builds the firmware language repacker for x86_64 Linux (static, musl) and x86_64 Windows (mingw-w64, no
# DLL beside it) from source, with ONE pinned Zig toolchain (tools/fetch_toolchain.py). The third-party sources are the
# tarballs OpenWrt's own build verified and keeps in its dl/ directory, checked again here by sha256:
#   erofs-utils 1.9.4 (liberofs + mkfs.erofs's main, the very source of the build's host mkfs.erofs) · xz 5.8.4 (liblzma,
#   the build's host xz) · zlib 1.3.2 (deflate for lib/apk/db/scripts.tar.gz).
#
#   make                 both programs: build/out/lang_repack (Linux) and build/out/lang_repack.exe (Windows)
#   make linux | windows one of them
#   make clean           remove build/obj and build/out (keeps the unpacked sources)
#
# Variables: ZIG=<zig> (default: toolchain/ here, where tools/fetch_toolchain.py puts the pinned one) · DL=<a directory holding
# the three tarballs> (default: dl/ here; OpenWrt's own dl/ after a firmware build has them) · EROFS_BUILD_PATCHES=<dir> (default:
# ../tree/tools/erofs-utils/patches: the patches the build's host mkfs.erofs is built with) · JOBS are make's -j.
# The programs carry no language payload: tools/mkpayload.py appends one, made from a firmware image and its language packages.

ZIG_VERSION := 0.17.1
# where the project's own checkout keeps these (not published; without the file the defaults below hold)
-include $(wildcard repo_*.mk)
TOOLCHAINS ?= $(CURDIR)/toolchain
ZIG ?= $(TOOLCHAINS)/zig-x86_64-linux-$(ZIG_VERSION)/zig
DL ?= $(CURDIR)/dl
# The build's own erofs-utils patches, applied from where the build keeps them (ONE copy of each). Today that is
# one, order-hints: the image build packs the root in the boot's order (`mkfs.erofs --order-hints`)
# and the program packs with the same order (main.c), so without the patch it cannot rebuild the release's root.
EROFS_BUILD_PATCHES ?= ../tree/tools/erofs-utils/patches
EROFS_BUILD_PATCH_FILES := $(sort $(wildcard $(EROFS_BUILD_PATCHES)/*.patch))

B := build
SRC := $(B)/src
EROFS_V := erofs-utils-1.9.4
XZ_V := xz-5.8.4
ZLIB_V := zlib-1.3.2
EROFS_TB := $(EROFS_V).tar.zst
XZ_TB := $(XZ_V).tar.bz2
ZLIB_TB := $(ZLIB_V).tar.xz
# OpenWrt's pins: tools/erofs-utils PKG_MIRROR_HASH, tools/xz PKG_HASH, tools/zlib PKG_HASH
EROFS_SHA := 322cc1862aed67a511519c5c82140b44b2f67de74e5e0ff5204312ec54e858b4
XZ_SHA := 3340ae48f88665abc78d71dc43446fb3f7e70b48fd59844ac0e14958cef6e00b
ZLIB_SHA := d7a0654783a4da529d1bb793b7ad9c3318020af77667bcae35f95d0e42a792f3

E := $(SRC)/$(EROFS_V)
X := $(SRC)/$(XZ_V)/src
ZL := $(SRC)/$(ZLIB_V)

EROFS_LIB := config io cache super inode xattr exclude namei data compress compressor zmap decompress compress_hints \
	hashmap sha256 blobchunk dir fragments dedupe uuid_unparse uuid tar block_list rebuild diskbuf bitops dedupe_ext \
	vmdk metabox global importer base64 compressor_liblzma kite_deflate compressor_deflate xxhash gzran
EROFS_SRCS := $(addprefix $(E)/lib/,$(addsuffix .c,$(EROFS_LIB))) $(E)/mkfs/main.c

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

ZLIB_SRCS := $(addprefix $(ZL)/,adler32.c crc32.c deflate.c inflate.c inftrees.c inffast.c trees.c zutil.c)

OUR_SRCS := $(wildcard src/*.c)
OUR_HDRS := $(wildcard src/*.h) port/config.h port/xz_config.h

# Determinism: no __DATE__/__TIME__ use in any source, paths mapped away, the same compiler and flags for both targets.
# For size (the release file has a 10 MiB limit where it is published), and without unwind tables: plain C, nothing unwinds.
CFLAGS_COMMON := -Os -fno-unwind-tables -fno-asynchronous-unwind-tables -std=gnu11 -D_GNU_SOURCE -fno-ident -ffile-prefix-map=$(CURDIR)/= -D_FILE_OFFSET_BITS=64 -DNDEBUG
EROFS_CFLAGS := -w -Iport -DHAVE_CONFIG_H -I$(E)/include -I$(E)/lib -I$(X)/liblzma/api -Dmain=erofs_mkfs_main \
	-DLZMA_API_STATIC
XZ_CFLAGS := -w -include port/xz_config.h -DTUKLIB_SYMBOL_PREFIX=lzma_ -DLZMA_API_STATIC \
	$(addprefix -I$(X)/liblzma/,api common check lz rangecoder lzma delta simple) -I$(X)/common
ZLIB_CFLAGS := -w
OUR_CFLAGS := -Wall -Wextra -Werror -Wno-gcc-install-dir-libstdcxx -Wno-unused-parameter -Wno-sign-compare -isystem $(X)/liblzma/api -isystem $(ZL) \
	-isystem $(E)/include -isystem $(E)/lib -Iport -include port/config.h -DLZMA_API_STATIC

T_linux := x86_64-linux-musl
T_windows := x86_64-windows-gnu
PORT_linux :=
PORT_windows := -include port/win/compat.h -Iport/win
LDFLAGS_linux := -static -s
LDFLAGS_windows := -s port/win/lang_repack.rc
EXE_linux := lang_repack
EXE_windows := lang_repack.exe

.PHONY: all linux windows clean sources licences
all: linux windows licences
sources: $(SRC)/.ok-$(EROFS_V) $(SRC)/.ok-$(XZ_V) $(SRC)/.ok-$(ZLIB_V)

# $(5) = the build's own patches (erofs-utils: $(EROFS_BUILD_PATCH_FILES)) apply first, in name order, as tools/erofs-utils
# applies them; then patches/<source>-*.patch on top, in name order (erofs-utils-1.9.4-llp64: liberofs keeps tagged and error
# pointers in `unsigned long`, 32 bits on 64-bit Windows — the parent pointer lost its upper half and mkfs crashed, 0xC0000005;
# its lib/inode.c hunk is made against the order-hints patch). Every patch applies with no fuzz. $(6) = a file the build's
# patches must include (a missing one stops here: the program would otherwise refuse to work, rc 6, on every computer).
define unpack
$(SRC)/.ok-$(1): $(DL)/$(2) $(wildcard patches/$(1)-*.patch) $(5)
	@mkdir -p $(SRC)
	@echo "$(3)  $(DL)/$(2)" | sha256sum -c --quiet - || { echo "$(2) does not match its pinned sha256" >&2; exit 1; }
	@$(if $(6),$(if $(filter %/$(6),$(5)),true,{ echo "the build's patch $(6) is not in EROFS_BUILD_PATCHES=$(EROFS_BUILD_PATCHES)" >&2; exit 1; }),true)
	rm -rf $(SRC)/$(1)
	tar -C $(SRC) $(4) -xf $(DL)/$(2)
	@for p in $(5) $(sort $(wildcard patches/$(1)-*.patch)); do echo "patch $$$$p"; patch -s -F0 -d $(SRC)/$(1) -p1 < $$$$p || exit 1; done
	@touch $$@
endef
$(eval $(call unpack,$(EROFS_V),$(EROFS_TB),$(EROFS_SHA),-I zstd,$(EROFS_BUILD_PATCH_FILES),001-mkfs-add-order-hints.patch))
$(eval $(call unpack,$(XZ_V),$(XZ_TB),$(XZ_SHA),-j,,))
$(eval $(call unpack,$(ZLIB_V),$(ZLIB_TB),$(ZLIB_SHA),-J,,))

# the unpacked sources exist once their stamp does (a fresh checkout has neither)
$(EROFS_SRCS) $(E)/LICENSES/GPL-2.0: $(SRC)/.ok-$(EROFS_V) ;
$(XZ_SRCS): $(SRC)/.ok-$(XZ_V) ;
$(ZLIB_SRCS): $(SRC)/.ok-$(ZLIB_V) ;

$(ZIG):
	LANG_REPACK_TOOLCHAINS=$(TOOLCHAINS) python3 tools/fetch_toolchain.py

# $(1) = linux|windows
define target
O_$(1) := $(B)/obj/$(1)
EROFS_OBJS_$(1) := $$(patsubst $(SRC)/%.c,$$(O_$(1))/%.o,$(EROFS_SRCS))
XZ_OBJS_$(1) := $$(patsubst $(SRC)/%.c,$$(O_$(1))/%.o,$(XZ_SRCS))
ZLIB_OBJS_$(1) := $$(patsubst $(SRC)/%.c,$$(O_$(1))/%.o,$(ZLIB_SRCS))
OUR_OBJS_$(1) := $$(patsubst src/%.c,$$(O_$(1))/ours/%.o,$(OUR_SRCS)) $$(if $$(filter windows,$(1)),$$(O_$(1))/ours/win.o)
ALL_OBJS_$(1) := $$(OUR_OBJS_$(1)) $$(EROFS_OBJS_$(1)) $$(XZ_OBJS_$(1)) $$(ZLIB_OBJS_$(1))

$$(EROFS_OBJS_$(1)): $$(O_$(1))/%.o: $(SRC)/%.c port/config.h $$(wildcard port/win/*.h) | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(PORT_$(1)) $(EROFS_CFLAGS) -c $$< -o $$@
$$(XZ_OBJS_$(1)): $$(O_$(1))/%.o: $(SRC)/%.c port/xz_config.h | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(XZ_CFLAGS) -c $$< -o $$@
$$(ZLIB_OBJS_$(1)): $$(O_$(1))/%.o: $(SRC)/%.c | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(ZLIB_CFLAGS) -c $$< -o $$@
$$(O_$(1))/ours/win.o: port/win/win.c port/win/compat.h | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) -Wall -Werror -Wno-gcc-install-dir-libstdcxx -Iport/win -c $$< -o $$@
$$(filter-out %/win.o,$$(OUR_OBJS_$(1))): $$(O_$(1))/ours/%.o: src/%.c $(OUR_HDRS) $$(wildcard port/win/*.h) | sources $(ZIG)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $(CFLAGS_COMMON) $(PORT_$(1)) $(OUR_CFLAGS) -c $$< -o $$@
# the flags are in this file: a change to it rebuilds every object, never a mix of two builds
$$(ALL_OBJS_$(1)): Makefile

$(B)/out/$(EXE_$(1)): $$(ALL_OBJS_$(1)) $$(if $$(filter windows,$(1)),port/win/lang_repack.rc port/win/lang_repack.manifest)
	@mkdir -p $$(@D)
	$(ZIG) cc -target $(T_$(1)) $$(ALL_OBJS_$(1)) $(LDFLAGS_$(1)) -o $$@
	@rm -f $(B)/out/$(basename $(EXE_$(1))).pdb
	$$(if $$(filter windows,$(1)),python3 tools/pe_no_timestamp.py $$@)
$(1): $(B)/out/$(EXE_$(1))
endef
$(eval $(call target,linux))
$(eval $(call target,windows))

# what the two programs are made of, for the zip (images/lang/licences/): our code GPL-2.0-only; erofs-utils (liberofs
# GPL-2.0+ OR MIT, mkfs/main.c MIT, a few files GPL-2.0 / BSD-2-Clause OR GPL-2.0 / Unlicense — its LICENSES/), xz's liblzma
# (0BSD), zlib (Zlib), musl (MIT, the Linux program), mingw-w64's runtime (the Windows program, its COPYING), Zig's
# compiler runtime (MIT)
licences: sources $(ZIG)
	rm -rf $(B)/out/licences && mkdir -p $(B)/out/licences
	cp $(E)/LICENSES/GPL-2.0 $(B)/out/licences/GPL-2.0.txt
	cp $(E)/COPYING $(B)/out/licences/erofs-utils-COPYING.txt
	cp $(E)/LICENSES/MIT $(B)/out/licences/erofs-utils-MIT.txt
	cp $(SRC)/$(XZ_V)/COPYING $(B)/out/licences/xz-COPYING.txt
	cp $(SRC)/$(XZ_V)/COPYING.0BSD $(B)/out/licences/xz-COPYING.0BSD.txt
	cp $(ZL)/LICENSE $(B)/out/licences/zlib-LICENSE.txt
	cp $(dir $(ZIG))lib/libc/musl/COPYRIGHT $(B)/out/licences/musl-COPYRIGHT.txt
	cp $(dir $(ZIG))lib/libc/mingw/COPYING $(B)/out/licences/mingw-w64-COPYING.txt
	cp $(dir $(ZIG))LICENSE $(B)/out/licences/zig-LICENSE.txt
	cp SOURCES.txt $(B)/out/licences/SOURCES.txt

clean:
	rm -rf $(B)/obj $(B)/out
