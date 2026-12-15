# SPDX-License-Identifier: Apache-2.0

LUCI_OVERRIDE_FEED := $(TOPDIR)/feeds/luci/modules/luci-mod-status
include $(TOPDIR)/package/luci-overrides/override-version.mk

LUCI_OVERRIDE_UPSTREAM_DEPENDS := +luci-base +libiwinfo +rpcd-mod-iwinfo
ifneq ($(strip $(shell sed -n 's/^LUCI_DEPENDS:=//p' $(LUCI_OVERRIDE_FEED)/Makefile)),$(LUCI_OVERRIDE_UPSTREAM_DEPENDS))
  $(error luci-mod-status: the feed's LUCI_DEPENDS is no longer "$(LUCI_OVERRIDE_UPSTREAM_DEPENDS)" — re-read it and update this override)
endif
override LUCI_DEPENDS := +luci-base

# Defined BEFORE the feed's Makefile: BuildPackage (at the end of luci.mk) $(eval)s the prepare recipe, expanding
# Build/Prepare — and this hook in it — right then; PKG_BUILD_DIR is set by that time, as luci.mk sets it before BuildPackage.
LUCI_STATUS_RES = $(PKG_BUILD_DIR)/htdocs/luci-static/resources
define Build/Prepare/luci-mod-status
	rm -f $(LUCI_STATUS_RES)/view/status/channel_analysis.js \
		$(LUCI_STATUS_RES)/view/status/wireless.js \
		$(LUCI_STATUS_RES)/view/status/include/60_wifi.js \
		$(LUCI_STATUS_RES)/view/status/include/50_dsl.js \
		$(LUCI_STATUS_RES)/view/status/load.js \
		$(LUCI_STATUS_RES)/view/status/bandwidth.js \
		$(LUCI_STATUS_RES)/view/status/connections.js \
		$(LUCI_STATUS_RES)/svg/channel_analysis.svg \
		$(LUCI_STATUS_RES)/svg/wireless.svg \
		$(LUCI_STATUS_RES)/svg/wifirate.svg \
		$(LUCI_STATUS_RES)/svg/load.svg \
		$(LUCI_STATUS_RES)/svg/bandwidth.svg \
		$(LUCI_STATUS_RES)/svg/connections.svg
	rmdir --ignore-fail-on-non-empty $(LUCI_STATUS_RES)/svg
endef

include $(LUCI_OVERRIDE_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
