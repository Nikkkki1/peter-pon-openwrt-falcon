# SPDX-License-Identifier: GPL-2.0-only

UCODE_BYTECODE_VERSION:=2
# our libucode's loader revision (bump it with a libucode patch the helper's output RELIES on; the format stays VERSION) and the
# virtual package every bytecode package depends on. libucode also provides every older revision's name it still satisfies.
UCODE_BYTECODE_LOADER:=1
UCODE_BYTECODE_GUARD:=ucode-bytecode-$(UCODE_BYTECODE_VERSION)r$(UCODE_BYTECODE_LOADER)

UCODE_BYTECODE_PACKAGES:= \
	base-files uboot-envtools netifd firewall4 \
	luci-base luci-mod-status luci-theme-bootstrap \
	luci-theme-footstrap luci-app-gpon omci-utils-ng omci-utils-ng-assist

UCODE_BYTECODE_RUN = $(PYTHON) $(SCRIPT_DIR)/ucode-bytecode.py --ucode $(STAGING_DIR_HOSTPKG)/bin/ucode \
	--expect-version $(UCODE_BYTECODE_VERSION) --native-root $(STAGING_DIR_ROOT)

define __ucode_bytecode_nl


endef

# $(1): binary package name. Called from BuildPackage right after the package's own definition is evaluated.
define UcodeBytecode/BuildPackage
ifneq ($(filter $(1),$(UCODE_BYTECODE_PACKAGES)),)
  PKG_BUILD_DEPENDS += ucode/host
  DEPENDS += +$(UCODE_BYTECODE_GUARD)
  Package/$(1)/install += $$(__ucode_bytecode_nl)	$$(UCODE_BYTECODE_RUN) --package $(1) --root $$(1)
  # a change of the rules or of the version re-packs these packages (their archives would otherwise keep the old compile)
  $(STAMP_BUILT): $(INCLUDE_DIR)/ucode-bytecode.mk $(SCRIPT_DIR)/ucode-bytecode.py
endif
endef
