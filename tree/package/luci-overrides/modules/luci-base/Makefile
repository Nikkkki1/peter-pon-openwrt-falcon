# SPDX-License-Identifier: Apache-2.0

LUCI_BASE_FEED := $(TOPDIR)/feeds/luci/modules/luci-base
HOST_PATCH_DIR := $(CURDIR)/host-patches-none

LUCI_OVERRIDE_FEED := $(LUCI_BASE_FEED)
include $(TOPDIR)/package/luci-overrides/override-version.mk

include $(LUCI_BASE_FEED)/Makefile

# call BuildPackage - OpenWrt buildroot signature
