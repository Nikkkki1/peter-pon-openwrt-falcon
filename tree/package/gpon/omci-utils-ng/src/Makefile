# SPDX-License-Identifier: GPL-2.0-only
TOP        := $(abspath $(dir $(lastword $(MAKEFILE_LIST)))/..)
OMNG_MK_DIR := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
# THE OPENWRT TREE (its toolchain and staging directory): OMNG_OPENWRT. A local make fragment in site/ names it in a checkout
# that keeps the OpenWrt tree elsewhere; by default it is the OpenWrt tree this one sits in (package/gpon/omci-utils-ng/src:
# four levels up). The package build passes its own TOOLCHAIN, CROSS, STAGING_DIR and VENDOR_MIBS. tools/vendor_mibs.py
# (openwrt_dir) reads the same variable from the environment, then the same fragments, then the same default.
-include $(wildcard $(OMNG_MK_DIR)/site/*.mk)
OMNG_OPENWRT ?= $(abspath $(OMNG_MK_DIR)/../../../..)
export OMNG_OPENWRT
TOOLCHAIN  ?= $(OMNG_OPENWRT)/staging_dir/toolchain-mips_24kc_gcc-15.3.0_musl
CROSS      ?= $(TOOLCHAIN)/bin/mips-openwrt-linux-
CC         := $(CROSS)gcc
READELF    := $(CROSS)readelf
OBJDUMP    ?= llvm-objdump-18
SIZE       := $(CROSS)size
STRIP      := $(CROSS)strip
export STAGING_DIR := $(OMNG_OPENWRT)/staging_dir
QEMU       ?= qemu-mips-static
HOSTCC     ?= gcc
# the vendor's MIB templates, as the OpenWrt tree's scripts/fetch-vendor-files.py supplies them (this tree carries none):
# tools/vendor_mibs.py finds them beside this tree; VENDOR_MIBS=DIR names them (the package build passes its own). The persona
# library's compiler reads two, and src/presets/mib_text.py the module's own template
VENDOR_MIBS ?=
export OMNG_VENDOR_MIBS := $(VENDOR_MIBS)
# the vendor's default EEPROM images (sfp_default_a0.bin, sfp_default_a2.bin), supplied the same way into the OpenWrt tree's
# package/gpon/omci-utils-ng/vendor/: src/sfp_i2c/sfp_defaults.py writes sfp_defaults.h from them; VENDOR_SFP=DIR names them
VENDOR_SFP ?=
export OMNG_VENDOR_SFP := $(VENDOR_SFP)

B          := build
BM         := $(B)/mips
BH         := $(B)/host
SCRATCH    := $(B)/scratch

GCCINC     := $(shell $(CC) -print-file-name=include)

ARCHFLAGS  := -mips32r2 -mtune=34kc -mno-branch-likely -mno-mips16 -msoft-float -mdsp -EB -mabi=32
# qemu-mips 8.x's default CPU traps on DSP instructions (lwx) — musl itself is -mdsp: every qemu run needs a 34K model
export QEMU_CPU ?= 34Kf
WARN       := -Wall -Wextra -Wshadow -Wstrict-prototypes -Wmissing-prototypes -Wno-unused-parameter -Wno-format-truncation -Werror
STATICFL   := -std=gnu11 -Os -fno-caller-saves -fno-plt -fno-common -fvisibility=hidden -fno-asynchronous-unwind-tables \
              -fno-unwind-tables -ffunction-sections -fdata-sections $(ARCHFLAGS) $(WARN) -Ilib
LDSTATIC   := -static -static-libgcc -Wl,--gc-sections -Wl,-z,noexecstack -Wl,--build-id=none
LTO_FL     := -flto=auto -flto-partition=one
BL         := $(BM)/lto
LTO        ?= $(if $(findstring /build/scratch/,$(abspath $(BM))/),0,1)
LTO_ON      = $(filter 1,$(LTO))
REL         = $(if $(LTO_ON),$(BL),$(BM))
LTO_LD      = $(if $(LTO_ON),$(LTO_FL))
# The signature also names the shared libraries of the target staging directory that omcid links (libubox, libubus, libuci by
# their file names, which carry the ABI date): objects compiled against one set of their headers must not be linked with another.
FLAGSIG    := $(shell { printf '%s\n' '$(STATICFL)' '$(LDSTATIC)' '$(LTO_FL)'; ls $(STAGING_DIR)/lib/libub*.so.* $(STAGING_DIR)/usr/lib/libuci.so* $(STAGING_DIR)/target-*/lib/libub*.so.* $(STAGING_DIR)/target-*/usr/lib/libuci.so* 2>/dev/null | sed 's#.*/##' | sort; } | md5sum | cut -c1-16)
$(shell if [ "$$(cat $(BM)/.flagsig 2>/dev/null)" != "$(FLAGSIG)" ] || [ ! -f $(BM)/.deps_by_compiler ]; then \
          rm -rf $(BM) && mkdir -p $(BM) && : > $(BM)/.deps_by_compiler && echo $(FLAGSIG) > $(BM)/.flagsig; fi)
DEPCC      := $(abspath tools/depcc.sh)
MIPSCC     := $(CC)
$(BH)/%: override HOSTCC := $(DEPCC) $(HOSTCC)
$(BM)/%: override CC = $(DEPCC) --flat $(BM) --target $@ $(MIPSCC)
$(shell [ -f $(BH)/.deps_by_compiler ] || { rm -rf $(BH) && mkdir -p $(BH) && : > $(BH)/.deps_by_compiler; })
# ($(BM)'s marker: the flag signature's line above)
-include $(wildcard $(BH)/*.d $(BM)/*.d)
# As .flagsig for LTO: $(BM)/.lto holds the mode the release programs in $(BM) were linked in; another mode removes them (the
# links only: each object set is the same in either mode). LTO_PROGS: what a release link writes, the program and its strip.
LTO_PROGS  := $(BM)/omng.full $(BM)/omng $(BM)/omcid $(BM)/omcid.stripped $(BM)/gh_issue $(BM)/gh_issue.stripped
$(shell if [ "$$(cat $(BM)/.lto 2>/dev/null)" != "$(LTO)" ]; then rm -f $(LTO_PROGS); echo '$(LTO)' > $(BM)/.lto; fi)
# BM_DEPFILE(OUT): the dependency file of an output below $(BM) (depcc.sh --flat); BM_DEPS_READ(OUTS,SOURCES): the files those
# compiles read that are not SOURCES and lie in the tree (their headers, a #included .c), each as a tree path (src/x/../y.h is
# src/y.h) — a build plan's H record (src/omng/tool.mk). NO_DEPCC(CMD): a compile command without the writer — a build plan's
# step (a build of one changed copy writes no .d)
COMMA      := ,
BM_DEPFILE  = $(BM)/$(subst /,$(COMMA),$(patsubst $(BM)/%,%,$(1))).d
BM_DEPS_READ = $(sort $(filter-out $(2),$(patsubst $(CURDIR)/%,%,$(filter $(CURDIR)/%,$(abspath $(filter-out %: \,$(shell cat \
               $(foreach o,$(1),$(call BM_DEPFILE,$(o))))))))))
NO_DEPCC    = $(subst $(DEPCC) --flat $(BM) --target $@ ,,$(1))

PURE_SRC   := lib/str/str.c lib/parse/parse.c lib/arena/arena.c lib/crc32/crc32.c lib/sha256/sha256.c lib/sha512crypt/sha512crypt.c lib/ucf/ucf.c \
              lib/uenv/uenv.c lib/mtd/mtd.c lib/gpon/cli_join.c lib/json/json.c
SYS_SRC    := lib/io/io.c lib/mono/mono.c lib/proc/proc.c lib/evloop/evloop.c lib/slog/slog.c lib/gpon/gpon.c
LIB_OBJS   := $(patsubst lib/%.c,$(BM)/obj/lib/%.o,$(PURE_SRC) $(SYS_SRC))
LIB_LTO_OBJS := $(patsubst $(BM)/%,$(BL)/%,$(LIB_OBJS))

.PHONY: all release clean
.DEFAULT_GOAL := all
-include $(filter-out src/omng/tool.mk,$(sort $(wildcard src/*/tool.mk))) src/omng/tool.mk
# Further fragments (tests, development goals), read where this tree has them.
-include $(wildcard tests/*.mk)

RELEASE_BINS := $(BM)/omng $(BM)/omcid.stripped $(BM)/gh_issue.stripped $(BM)/boot_readahead.stripped
.PHONY: release
release: $(RELEASE_BINS)

all: $(BM)/libng.a

$(BM)/obj:
	mkdir -p $@

LIB_CC   = $(CC) $(STATICFL) $(3) -c $(1) -o $(2)
LIBNG_AR = rm -f $(1).tmp.$$$$ && $(CROSS)gcc-ar rcs $(1).tmp.$$$$ $(2) && mv -f $(1).tmp.$$$$ $(1)
$(BM)/obj/lib/%.o: lib/%.c | $(BM)/obj
	@mkdir -p $(dir $@)
	$(call LIB_CC,$<,$@)
$(BL)/obj/lib/%.o: lib/%.c
	@mkdir -p $(dir $@)
	$(call LIB_CC,$<,$@,$(LTO_FL))

# built under a temporary name and renamed: a concurrent make in the same tree never links a half-written archive
$(BM)/libng.a: $(LIB_OBJS)
	$(call LIBNG_AR,$@,$^)
$(BL)/libng.a: $(LIB_LTO_OBJS)
	$(call LIBNG_AR,$@,$^)

.PHONY: print-vars
print-vars:
	@$(foreach v,$(VARS),printf '%s=%s\n' '$(v)' '$(strip $($(v)))';)

clean:
	rm -rf $(B)
