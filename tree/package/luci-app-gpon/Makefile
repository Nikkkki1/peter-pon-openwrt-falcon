# SPDX-License-Identifier: Apache-2.0

include $(TOPDIR)/rules.mk

LUCI_TITLE:=GPON ONU configuration (Lantiq/MA5671A)
LUCI_DESCRIPTION:=ONU identity/VLAN/interoperability, optical calibration and module status pages for \
	the Lantiq GPON ONU stack, from the vendor firmware, as a JavaScript LuCI app.
LUCI_DEPENDS:=+luci-base +gpon-stack-config +rpcd-mod-ucode +ucode-mod-fs +ucode-mod-uci +ucode-mod-math +ucode-mod-ubus +ucode-mod-uloop +uclient-fetch
LUCI_PKGARCH:=all

PKG_LICENSE:=Apache-2.0
PKG_LICENSE_FILES:=LICENSE
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>


# Absolute include: this package lives in package/, not inside the luci feed, so the
# feed-relative `include ../../luci.mk` used by in-feed apps cannot work here.
include $(TOPDIR)/feeds/luci/luci.mk


# call BuildPackage - OpenWrt buildroot signature
