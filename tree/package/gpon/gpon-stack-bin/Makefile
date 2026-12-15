# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-stack-bin
PKG_VERSION:=7.5.1
PKG_RELEASE:=10
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0-only
PKG_LICENSE_FILES:=LICENSE

# Files-only package: no PKG_SOURCE, so the default Build/Prepare (which unpacks a tarball) must be
# replaced or the build dies at the unpack step.  Same shape as gpon-pon-watch.
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/gpon-stack-bin
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=GPON helper scripts
  DEPENDS:=@TARGET_lantiq_falcon \
	+kmod-gpon-onu-drv +kmod-gpon-optic-drv +kmod-gpon-sfp-i2c-drv
  # (no DEFAULT: omci-utils-ng, its consumer, selects it)
endef

define Package/gpon-stack-bin/description
  /usr/libexec/omci-ng/debug (the state collection the monitor runs before a reboot) and goi_store_uboot.sh (stores the
  optic calibration in the boot loader's environment).
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
endef

define Build/Configure
endef

define Build/Compile
endef

define Package/gpon-stack-bin/install
	$(INSTALL_DIR) $(1)/usr/libexec/omci-ng
	$(INSTALL_BIN) ./files/usr/libexec/omci-ng/debug $(1)/usr/libexec/omci-ng/
	$(INSTALL_BIN) ./files/usr/libexec/omci-ng/goi_store_uboot.sh $(1)/usr/libexec/omci-ng/
endef

$(eval $(call BuildPackage,gpon-stack-bin))
