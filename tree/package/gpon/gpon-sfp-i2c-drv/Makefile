# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=gpon_sfp_i2c_drv
PKG_VERSION:=2.2.1
PKG_RELEASE:=7
PP_DRIVER_REV:=r704

PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
# Two licences in one package: mod_sfp_i2c is GPL-2.0-only OR BSD-2-Clause (the original module's "Dual BSD/GPL",
# src/LICENSE); the EEPROM engine sfp_i2c_tc.bin is GPL-2.0-only (its sources' SPDX lines). Listed the way OpenWrt lists a
# package of several licences (package/libs/elfutils: GPL-2.0-or-later LGPL-3.0-or-later; package/kernel/lantiq/ltq-ifxos).
PKG_LICENSE:=GPL-2.0-only BSD-2-Clause
PKG_LICENSE_FILES:=LICENSE

PKG_CHECK_FORMAT_SECURITY:=0

include $(INCLUDE_DIR)/package.mk
# development fragments beside these packages, read where the tree has them (one may name a kernel tree with module support
# to build the .ko files against: GPON_KO_TREE)
-include $(wildcard $(TOPDIR)/package/gpon/*.mk)

define KernelPackage/gpon-sfp-i2c-drv
  SUBMENU:=Network Devices
  TITLE:=Lantiq FALC ON SFP EEPROM emulation (I2C slave)
  DEPENDS:=@TARGET_lantiq_falcon
  # Built into the kernel, not installed: mod_sfp_i2c is linked into the kernel from this package's src/, and its engine
  # sfp_i2c_tc.bin is built into the kernel too (CONFIG_EXTRA_FIRMWARE: the driver requests it before the root is mounted).
  # The package builds sfp_i2c_tc.bin, and mod_sfp_i2c.ko only where GPON_KO_TREE names a kernel tree with module support,
  # for checks; it installs neither: no FILES, no AUTOLOAD, no /lib/firmware file.
  # The EEPROM engine is ours, built from src/engine/ and run on thread context 2 — the module's only engine: if it cannot
  # start, the EEPROM is not emulated and the module says so (KERN_ERR); there is no second engine to fall back to.
  # No parameter at load: the debug level is 4 (the original driver's default) and the module never reads sfp_i2c_debug.
  # A built-in driver is never unloaded or reloaded.
  # ORDER: mod_sfp_i2c initialises first of the GPON drivers after ifxos, then optic, then onu (with its netdev and LED
  # trigger), the order the vendor's firmware loads them in. It is not link-critical: mod_sfp_i2c imports no optic_* /
  # onu_* symbol and mod_onu no vpe1_* one.
endef

define KernelPackage/gpon-sfp-i2c-drv/description
  Emulates the SFF-8472 A0/A2 EEPROM pages that the host router reads over I2C to identify the
  module. The SoC answers for the EEPROM; on a board that also has an EEPROM chip on those lines,
  the driver finds it at start-up and can leave an address to it. The byte-level I2C state machine
  is our engine sfp_i2c_tc.bin on thread context 2; this driver owns the shared-memory region, the
  character devices (sfp_eeprom0/1) and the 14-verb ioctl surface that userland uses to program the pages.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
	printf '#define PP_DRIVER_REV "%s"\n' '$(PP_DRIVER_REV)' > $(PKG_BUILD_DIR)/pp_driver_rev.h
endef

# the module only where a kernel tree with module support is named (GPON_KO_TREE): the falcon kernel itself has none
define Build/Compile
	$(if $(GPON_KO_TREE),+$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)" CFLAGS_MODULE="-O2 -mno-dsp -include gpon_gpio.h" modules)
	# the engine: freestanding, linked at vpe1_load_addr (src/engine/build_engine.sh, src/engine/engine.ld)
	$(PKG_BUILD_DIR)/engine/build_engine.sh "$(TARGET_CC_NOCACHE)" "$(TARGET_CROSS)objcopy" $(PKG_BUILD_DIR)
endef

MAKE_FLAGS += \
	$(KERNEL_MAKE_FLAGS)

# No warning is suppressed: CONFIG_KERNEL_WERROR=y makes every warning an error, and this source compiles without one. A
# kernel update that brings a new warning fails this build on purpose: fix its cause rather than add -Wno-error.

$(eval $(call KernelPackage,gpon-sfp-i2c-drv))
