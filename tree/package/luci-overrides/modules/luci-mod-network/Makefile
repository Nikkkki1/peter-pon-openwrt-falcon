# SPDX-License-Identifier: Apache-2.0

LUCI_OVERRIDE_FEED := $(TOPDIR)/feeds/luci/modules/luci-mod-network
include $(TOPDIR)/package/luci-overrides/override-version.mk

LUCI_OVERRIDE_UPSTREAM_DEPENDS := +luci-base +rpcd-mod-iwinfo +luci-lib-uqr
ifneq ($(strip $(shell sed -n 's/^LUCI_DEPENDS:=//p' $(LUCI_OVERRIDE_FEED)/Makefile)),$(LUCI_OVERRIDE_UPSTREAM_DEPENDS))
  $(error luci-mod-network: the feed's LUCI_DEPENDS is no longer "$(LUCI_OVERRIDE_UPSTREAM_DEPENDS)" — re-read it and update this override)
endif
override LUCI_DEPENDS := +luci-base

# Defined BEFORE the feed's Makefile: BuildPackage (at the end of luci.mk) $(eval)s the prepare recipe, expanding
# Build/Prepare — and this hook in it — right then; PKG_BUILD_DIR is set by that time, as luci.mk sets it before BuildPackage.
define Build/Prepare/luci-mod-network
	rm -f $(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/wireless.js \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/switch.js \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/switch-vlan.js \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/view/network/switch-vlan.css \
		$(PKG_BUILD_DIR)/htdocs/luci-static/resources/tools/bridgevlan.js \
		$(PKG_BUILD_DIR)/root/usr/share/ucitrack/luci-mod-network-wireless.json
endef

include $(LUCI_OVERRIDE_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
