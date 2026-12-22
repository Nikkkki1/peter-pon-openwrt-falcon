# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=gpon_onu_drv
# PKG_VERSION: the vendor's driver source this package started from (4.5.0); it also names the build directory.
PKG_VERSION:=4.5.0
PKG_RELEASE:=108
PP_DRIVER_REV:=r705

PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
# Two licences in one package: mod_onu is GPL-2.0-only OR BSD-2-Clause (the vendor's dual licence, src/LICENSE);
# mod_onu_netdev and mod_onu_led_trigger are GPL-2.0-only (their files' licence headers). Listed the way OpenWrt lists a package
# of several licences (package/libs/elfutils: GPL-2.0-or-later LGPL-3.0-or-later; package/kernel/lantiq/ltq-ifxos).
PKG_LICENSE:=GPL-2.0-only BSD-2-Clause
PKG_LICENSE_FILES:=LICENSE

PKG_FIXUP:=autoreconf
PKG_EXTMOD_SUBDIRS:=src netdev led-trigger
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

define KernelPackage/gpon-onu-drv
  SUBMENU:=Network Devices
  TITLE:=Lantiq FALC ON GPON ONU (MAC/GTC/GPE) driver
  # +gpon-stack-firmware: the driver loads lib/firmware/sfu/*.bin (the GPE and TSE images), so the driver names it
  DEPENDS:=@TARGET_lantiq_falcon +kmod-ltq-ifxos +kmod-gpon-optic-drv +gpon-stack-firmware
  # Built into the kernel, not installed: mod_onu, mod_onu_led_trigger and mod_onu_netdev are linked into the kernel from this
  # package's src/ (in that order). Where GPON_KO_TREE names a kernel tree with module support, the package also builds the
  # three .ko files, for checks against the original driver; it installs none: no FILES, no AUTOLOAD. The empty package
  # keeps the dependencies (the GPE firmware above, which mod_onu loads at run time).
endef

define KernelPackage/gpon-onu-drv/description
  FALC ON GPON ONU core driver (GTC/GPE/PLOAM datapath + UNI netdevs) for the
  Lantiq Falcon (PEB/PEF 98035) SFP ONT: the public 4.5.0 source, ported to the
  behaviour of the vendor's 7.5.1 driver and to kernel 6.18.
endef

MAKE_FLAGS += \
	$(KERNEL_MAKE_FLAGS)

# No KCFLAGS of our own and no warning suppressed: CONFIG_KERNEL_WERROR=y makes every warning in this package an error, and
# the package builds without one. If a warning appears, fix its cause. A KCFLAGS threshold would not even work: KCFLAGS lands
# before the kernel's own -Werror and -Wframe-larger-than=$(CONFIG_FRAME_WARN); EXTRA_CFLAGS in src/Makefile.am, appended
# after KBUILD_CFLAGS, is the per-package lever that does.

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
	--with-procfs

$(eval $(call KernelPackage,gpon-onu-drv))
