# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-stack-config
PKG_VERSION:=7.5.1
PKG_RELEASE:=12
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0-only
PKG_LICENSE_FILES:=LICENSE

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
# the list the pages offer of the MIB templates is made here, by the page backend's own code (mib_templates.uc)
MIB_LIST_SRC:=$(TOPDIR)/package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon
PKG_FILE_DEPENDS:=$(MIB_LIST_SRC)
PKG_BUILD_DEPENDS:=ucode/host

include $(INCLUDE_DIR)/package.mk

define Package/gpon-stack-config
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Lantiq GPON init scripts, OMCI MIB tables and UCI defaults
  # +omci-utils-ng: every init script here runs its programs (config_onu, sfp_i2c, omcid, …) by absolute path. No
  # +gpon-stack-bin (none of these files names one of its scripts; omci-utils-ng, their consumer, depends on it) and no
  # +gpon-stack-firmware (the driver that loads it, kmod-gpon-onu-drv, depends on it).
  DEPENDS:=@TARGET_lantiq_falcon \
	+kmod-gpon-onu-drv +kmod-gpon-optic-drv +kmod-gpon-sfp-i2c-drv +omci-utils-ng
  # (no DEFAULT: luci-app-gpon, its consumer, selects it)
endef

define Package/gpon-stack-config/description
  The module's boot-time configuration: the GPON bring-up service /etc/init.d/gpon (S13; its early half gpon_early, S00, ends with the laser's set-up —
  the code is omci-utils-ng's `config_onu boot`), omcid.sh (14), config_onu's procd service
  (S21 / K15: one transaction per Save & Apply on a /etc/config/gpon, network or sfp_pins change), the LCT address gpon_lct (21) and
  load_ocal.sh (37), the OMCI MIB tables omcid selects between, the gpon optic hotplug handler, the GPON uci-defaults, and
  the GPON UCI files. gpon's instance `eeprom` is the EEPROM monitor (reloaded on an /etc/config/sfp_eeprom change);
  gpon_early makes the emulated EEPROM readable right after the driver loads. The UCI files are conffiles, so a
  provisioned identity or a recovered goi_config survives sysupgrade.
  The vendor's files it installs (the OMCI MIB templates, the optic defaults and tables and goiupgrade.conf) are not part
  of this package's source or licence: scripts/fetch-vendor-files.py supplies them from a copy
  of the module's original firmware.
endef

define Package/gpon-stack-config/conffiles
/etc/config/gpon
/etc/config/goi_config
/etc/config/goi_defaults
/etc/config/nmea
/etc/config/sfp_eeprom
/etc/config/sfp_pins
/etc/config/synce
/etc/config/synce_pins
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(PYTHON) $(TOPDIR)/scripts/fetch-vendor-files.py --check --brief --package $(PKG_NAME)
endef

define Build/Configure
endef

define Build/Compile
	$(STAGING_DIR_HOSTPKG)/bin/ucode ./mib_templates.uc $(MIB_LIST_SRC) ./files/etc/mibs > $(PKG_BUILD_DIR)/mib_templates.json
endef

define Package/gpon-stack-config/install
	$(INSTALL_DIR) $(1)/etc
	$(CP) ./files/etc/init.d $(1)/etc/
	$(CP) ./files/etc/mibs $(1)/etc/
	$(INSTALL_DIR) $(1)/usr/share/omci-ng
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/mib_templates.json $(1)/usr/share/omci-ng/
	$(CP) ./files/etc/config $(1)/etc/
	$(CP) ./files/etc/optic $(1)/etc/
	# /etc/goiupgrade.conf (the vendor's bytes): the list goi_store_uboot.sh packs into U-Boot's goi_config. Without it the
	# script would pack an empty archive and still write it, and LuCI's "Store calibration" would report success with
	# nothing stored.
	$(CP) ./files/etc/goiupgrade.conf $(1)/etc/
	# The gpon hotplug handler (optic goi_age). The configuration
	# migrations are rows of omci-utils-ng's migration table (/usr/libexec/omci-ng/gpon_config_migrate), run once per image
	# by its uci-defaults 96_gpon_config_migrate and after every `omng unit_env restore`. No ucitrack entry: config_onu and
	# /etc/init.d/gpon register their own service_triggers (gpon, network, sfp_pins; sfp_eeprom).
	$(INSTALL_DIR) $(1)/etc/hotplug.d
	$(CP) ./files/etc/hotplug.d/gpon $(1)/etc/hotplug.d/
endef

$(eval $(call BuildPackage,gpon-stack-config))
