# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=gpon-pon-watch
PKG_VERSION:=2.0
PKG_RELEASE:=80
PKG_FILE_DEPENDS:=$(STAGING_DIR)/usr/include/gpon_keys.h $(STAGING_DIR)/usr/include/omng_ident.h \
	$(STAGING_DIR)/usr/include/profile_fields.h $(STAGING_DIR)/usr/include/omng_strip.h $(STAGING_DIR)/usr/include/omng_paths.h \
	$(STAGING_DIR)/usr/include/omng_report.h \
	$(STAGING_DIR)/usr/include/omng/proc/proc.h $(STAGING_DIR)/usr/include/omng/base/base.h \
	$(STAGING_DIR)/usr/lib/libomng_keys.a $(STAGING_DIR)/usr/lib/libomng_strip.a $(STAGING_DIR)/usr/lib/libomng_proc.a
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0-only
PKG_LICENSE_FILES:=LICENSE

PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)

include $(INCLUDE_DIR)/package.mk

define Package/gpon-pon-watch
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=Fibre-day PON diagnostics logger (pon_watch)
  DEPENDS:=@TARGET_lantiq_falcon +kmod-gpon-onu-drv +zlib +omci-utils-ng +libubus +libubox +libblobmsg-json +libjson-c
endef

define Package/gpon-pon-watch/description
  A procd-started logger that writes a timestamped snapshot of the PON-side state to
  /tmp/pon_watch/<boot-tag>/ every N seconds: the state worth watching on a fibre line
  (PLOAM/GTC/ranging, optic FSM and DDMI, LOS/LOL alarms, ToD, SyncE, PSM, dying-gasp
  config, GEM/T-CONT/LAN counters, queue and PE status), the /proc/driver/{onu,optic}
  dumps, /proc/interrupts, interface counters, a process table, and the kernel-log and
  syslog DELTAS since the previous snapshot, plus BUILD.txt (uname, module md5s, /proc/mtd,
  slot variables) once per boot. Read-only on the unit, and the rules that keep it so are
  enforced on any verb plan it is given (`pon_watch --help`, `--plan`, `--plan-dump`).
  Output is bounded and rotated because /tmp is RAM, and the whole tree is re-packed into
  /tmp/pon_report.tgz at each LuCI download, on SIGUSR1 and at a stop (and every 5 minutes
  while the slow tier is on) — the only thing anyone has to do is
  copy that file out (or download it from the LuCI page GPON -> PON Logger, which also says
  when the capture is ready). The archive starts with README.md, a reader's guide meant for
  a person or an AI assistant (/usr/share/pon_watch/README.md), and INDEX.txt (runs, ticks,
  files, the fibre timeline). BUILD.txt and the first pack come a minute after start, so the
  boot is not slowed. It never collects passwords or keys: the PLOAM password and
  the AES dekeys are refused in every verb plan, and kernel-log and syslog lines are redacted.
  Personal data (GPON serial, MAC and IP addresses, host names, LOID) is masked before it is
  written unless the user consents (pon_watch.main.collect_personal=1, or the LuCI checkbox).
  Every slow tick it also collects the omci-utils-ng status documents (/var/run/omci-ng/*.json):
  raw with consent, otherwise only their diagnostic fields, as the schema-driven stripper prints
  them — omci-utils-ng's omng_strip, linked in (the schema compiled once per start); if the
  stripper refuses a document, a one-line note is stored instead, never the raw file. The
  system log is read from logd directly (no logread process). When the provider's set-up has settled it also reads the static configuration
  (the change tier, kept in the run's change.log) and collects omcid's MIB (mib.json) into the run's mib.log (without consent
  the service structure kept, identity and addresses masked). Each pack also carries the identity the
  module shows the OLT as its export (profile.json: whole with consent, otherwise only what it is based
  on and the changes that hold no label value) and the identity library (library.json). Credentials are
  blanked by the logger itself in every mode.
endef

define Package/gpon-pon-watch/conffiles
/etc/config/pon_watch
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) ./src/* $(PKG_BUILD_DIR)/
endef

define Build/Configure
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CPPFLAGS) -I$(STAGING_DIR)/usr/include/omng $(TARGET_CFLAGS) -Wall -Wextra $(TARGET_LDFLAGS) \
		-DPW_VERSION='"$(PKG_VERSION)-$(PKG_RELEASE)"' \
		-o $(PKG_BUILD_DIR)/pon_watch $(PKG_BUILD_DIR)/pon_watch.c -lomng_strip -lomng_proc -lomng_keys -lubus -lblobmsg_json -ljson-c -lubox -lz
endef

define Package/gpon-pon-watch/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/pon_watch $(1)/usr/sbin/pon_watch
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/pon_watch.init $(1)/etc/init.d/pon_watch
	$(INSTALL_DIR) $(1)/etc/config
	$(INSTALL_CONF) ./files/pon_watch.config $(1)/etc/config/pon_watch
	$(INSTALL_DIR) $(1)/usr/share/pon_watch
	$(INSTALL_DATA) ./files/usr/share/pon_watch/README.md $(1)/usr/share/pon_watch/
endef

$(eval $(call BuildPackage,gpon-pon-watch))
