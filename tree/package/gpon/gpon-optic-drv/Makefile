# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=gpon_optic_drv
# PKG_VERSION: the vendor's driver source this package started from (4.5.0); it also names the build directory.
PKG_VERSION:=4.5.0
PKG_RELEASE:=9
PP_DRIVER_REV:=r708

PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0-only OR BSD-2-Clause
PKG_LICENSE_FILES:=LICENSE

PKG_FIXUP:=autoreconf
PKG_EXTMOD_SUBDIRS:=src
PKG_CHECK_FORMAT_SECURITY:=0

include $(INCLUDE_DIR)/package.mk
# development fragments beside these packages, read where the tree has them (one may name a kernel tree with module support
# to build the .ko files against: GPON_KO_TREE)
-include $(wildcard $(TOPDIR)/package/gpon/*.mk)
# Built into the kernel, not installed: the falcon kernel has no loadable-module support, so nothing is compiled here unless a
# kernel tree to build modules against is named (GPON_KO_TREE)
ifeq ($(CONFIG_TARGET_lantiq_falcon)$(GPON_KO_TREE),y)
  Build/Configure:=
  Build/Compile:=
endif

define Build/Prepare
	$(call Build/Prepare/Default)
	printf '#define PP_DRIVER_REV "%s"\n' '$(PP_DRIVER_REV)' > $(PKG_BUILD_DIR)/src/include/pp_driver_rev.h
endef

define KernelPackage/gpon-optic-drv
  SUBMENU:=Network Devices
  TITLE:=Lantiq FALC ON GPON optic (laser) driver
  DEPENDS:=@TARGET_lantiq_falcon +kmod-ltq-ifxos
  # Built into the kernel, not installed: mod_optic is linked into the kernel from this package's src/ (after the SFP EEPROM
  # driver, before the ONU driver). Where GPON_KO_TREE names a kernel tree with module support, the package also builds
  # mod_optic.ko, for checks against the original driver; it installs nothing: no FILES, no AUTOLOAD.
endef

define KernelPackage/gpon-optic-drv/description
  FALC ON GPON optical interface (laser/optics) driver for the Lantiq Falcon
  (PEB/PEF 98035) SFP ONT: the public 4.5.0 source, ported to the behaviour of
  the vendor's 7.5.1 driver and to kernel 6.18.
endef

MAKE_FLAGS += \
	$(KERNEL_MAKE_FLAGS)

# No -Wno-error and no warning suppressed: CONFIG_KERNEL_WERROR=y makes every warning an error, and mod_optic compiles
# without one. If a warning appears, fix its cause.

# The GPON drivers' flags: -O2 although the kernel is built -Os (kbuild appends CFLAGS_MODULE after the kernel's own -O
# level), no DSP ASE instructions, and gpon_gpio.h (patches-6.18/916) in front of every object: the falcon GPIO banks register
# at dynamic bases, and it translates each SoC pin number the driver passes to a legacy GPIO call into the gpiolib number.
MAKE_FLAGS += CFLAGS_MODULE="-O2 -mno-dsp -include gpon_gpio.h"

CONFIGURE_ARGS += \
	ARCH=$(LINUX_KARCH) \
	--enable-linux-26 \
	--enable-kernelbuild="$(LINUX_DIR)" \
	--enable-kernelincl="$(LINUX_DIR)/include" \
	--enable-ifxos-include="-I$(STAGING_DIR)/usr/include/ifxos" \
	--enable-ifxos-library="$(STAGING_DIR)/usr/lib" \
	--enable-procfs

$(eval $(call KernelPackage,gpon-optic-drv))
