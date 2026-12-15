# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-stack-firmware
PKG_VERSION:=7.5.1
PKG_RELEASE:=4
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=proprietary

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

define Package/gpon-stack-firmware
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Lantiq FALC ON GPON firmware blobs (GPE/TSE)
  DEPENDS:=@TARGET_lantiq_falcon
endef

define Package/gpon-stack-firmware/description
  falcon_gpe_fw.bin + tse0..tse5.bin (mod_onu, requested under the sfu/ prefix). The GPHY firmware
  (phy11g.bin) is not shipped: no copper PHY on this stick. The SFP EEPROM engine is not a vendor
  blob: it is ours (sfp_i2c_tc.bin), built into the kernel with mod_sfp_i2c.
  The blobs are not part of this source: scripts/fetch-vendor-files.py supplies them from a copy of the module's original
  firmware.
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(PYTHON) $(TOPDIR)/scripts/fetch-vendor-files.py --check --brief --package $(PKG_NAME)
endef

define Build/Configure
endef

define Build/Compile
endef

define Package/gpon-stack-firmware/install
	$(INSTALL_DIR) $(1)/lib/firmware/sfu
	$(INSTALL_DATA) ./files/lib/firmware/sfu/falcon_gpe_fw.bin ./files/lib/firmware/sfu/tse0.bin ./files/lib/firmware/sfu/tse1.bin \
		./files/lib/firmware/sfu/tse2.bin ./files/lib/firmware/sfu/tse3.bin ./files/lib/firmware/sfu/tse4.bin \
		./files/lib/firmware/sfu/tse5.bin $(1)/lib/firmware/sfu/
endef

$(eval $(call BuildPackage,gpon-stack-firmware))
