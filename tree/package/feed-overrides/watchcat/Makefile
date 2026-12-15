# SPDX-License-Identifier: GPL-2.0-only

WATCHCAT_FEED := $(TOPDIR)/feeds/packages/utils/watchcat

override define Package/watchcat/install
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/watchcat.init $(1)/etc/init.d/watchcat
	$(INSTALL_DIR) $(1)/usr/bin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/watchcat.sh $(1)/usr/bin/watchcat.sh
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/watchcat.config $(1)/etc/config/watchcat
	$(INSTALL_DIR) $(1)/etc/uci-defaults
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/migrate-watchcat $(1)/etc/uci-defaults/migrate-watchcat
	$(INSTALL_DIR) $(1)/lib/functions
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/watchcat.sh.functions $(1)/lib/functions/watchcat.sh
endef

include $(WATCHCAT_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
