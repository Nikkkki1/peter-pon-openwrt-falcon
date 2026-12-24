# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=omci-utils-ng
PKG_VERSION:=1.0
PKG_RELEASE:=34
PKG_MAINTAINER:=Peter Pon <336728588+metal-stress@users.noreply.github.com>
PKG_LICENSE:=GPL-2.0-only AND MIT AND 0BSD
PKG_LICENSE_FILES:=LICENSE LICENSES/musl-COPYRIGHT LICENSES/xz-embedded-0BSD

# The source is src/ beside this Makefile, copied into the build directory as it is.
OMCI_NG_SRC:=$(CURDIR)/src
# make fragments a build tree adds of its own (site/*.mk), read when present
-include $(wildcard $(CURDIR)/site/*.mk)
PKG_FILE_DEPENDS:=$(OMCI_NG_SRC)/Makefile $(OMCI_NG_SRC)/lib $(OMCI_NG_SRC)/src
# the page files the image ships, which PETERPON_PAGES_ID identifies (below): a change to them rebuilds this package
PETERPON_PAGE_DIRS := $(TOPDIR)/package/luci-app-gpon/htdocs $(TOPDIR)/package/luci-overrides
PKG_FILE_DEPENDS += $(PETERPON_PAGE_DIRS)
PKG_BUILD_DIR:=$(BUILD_DIR)/$(PKG_NAME)
RSTRIP:=:

include $(INCLUDE_DIR)/package.mk

define Package/omci-utils-ng
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=omci-utils-ng: GPON helpers, one multi-call program /usr/sbin/omng (config_onu, monitor, omci_ngd, pipes, sfp_i2c, …) + our omcid
  DEPENDS:=@TARGET_lantiq_falcon +gpon-stack-bin +kmod-gpon-onu-drv +kmod-gpon-optic-drv \
	+libuci +libubus +libubox +ubus +libuclient +libustream-mbedtls +libmbedtls +zlib
endef

define Package/omci-utils-ng-assist
  SECTION:=net
  CATEGORY:=Network
  SUBMENU:=GPON
  TITLE:=omci-utils-ng-assist: the Connection Assistant, the MIB viewer and the agent API (ucode)
  # `omci-utils-ng` without '+': a dependency, not a select — with the DEFAULT below a select made a kconfig recursive
  # dependency ("omci-utils-ng-assist default is visible depending on PACKAGE_omci-utils-ng … selected by omci-utils-ng-assist",
  # printed at every config pass). The package still records omci-utils-ng as its runtime dependency.
  # +rpcd-mod-ucode: the agent API's HTTP door, rpcd's ucode object omci.agent
  DEPENDS:=omci-utils-ng +ucode +ucode-mod-fs +ucode-mod-uci +ucode-mod-math +ucode-mod-digest +ucode-mod-ubus +rpcd-mod-ucode
  DEFAULT:=y if PACKAGE_omci-utils-ng
endef

define Package/omci-utils-ng/description
  One static musl program, /usr/sbin/omng, whose applets replace the original firmware's GPON helpers: config_onu,
  monitor, omci_pipe (omcid's command line, through its ubus method cli), ocal_pipe, omci_simulate, sfp_i2c, omci_trace,
  omci_ngd (libubus / libubox linked in: the driver events and the live sampler, following omcid's ubus
  events; it also runs the SFP EEPROM monitor and the optical calibration server); OUR OMCI daemon omcid (musl, linking
  libuci / libubus / libubox; the OMCI trace and stats inside, and the Service Map of the services the OLT set up);
  the procd services for omci_ngd and monitor.
  Status documents: /var/run/omci-ng/*.json and their schema; the personal-data stripper the logger links is
  installed into the staging dir only (libomng_strip.a, Build/InstallDev).
endef

define Package/omci-utils-ng-assist/description
  The optional ucode half of omci-utils-ng: the Connection Assistant (omci_assist: diagnosis from omcid's Service Map,
  one-click fixes), the MIB viewer (omci_mib, `omng mib`), the provider-limit read-back (omci_qos_prov), the knowledge
  base of makers and the agent API's write verbs. Without it the ONT works; the LuCI pages that use it say it is not
  installed.
endef

define Build/Prepare
	rm -rf $(PKG_BUILD_DIR)
	mkdir -p $(PKG_BUILD_DIR)
	cd $(OMCI_NG_SRC) && tar -cf - --exclude=./build --exclude='__pycache__' . | tar -xf - -C $(PKG_BUILD_DIR)
	echo 'omci-utils-ng $(PKG_VERSION)-r$(PKG_RELEASE)' > $(PKG_BUILD_DIR)/SOURCE
endef

define Build/Configure
endef

# Every program is built with the OpenWrt musl toolchain (hosted: musl is the C library); CROSS names its tools by the
# prefix src/Makefile uses (mips-openwrt-linux-gcc is mips-openwrt-linux-musl-gcc).
OMNG_OUT:=$(PKG_BUILD_DIR)/build/mips
OMNG_SBIN_APPLETS:=config_onu omci_pipe ocal_pipe sfp_i2c omci_trace onu optic otop gtop omci_simulate gexdump ocal omci_ngd
OMNG_LIBEXEC_APPLETS:=monitor
define Build/Compile
	# the vendor files this package's build reads (scripts/vendor-files.tsv rows omci-utils-ng/…): without them the build stops
	# here with one line naming the helper
	$(PYTHON) $(TOPDIR)/scripts/fetch-vendor-files.py --check --brief --package $(PKG_NAME)
	$(MAKE) -C $(PKG_BUILD_DIR) release \
		CROSS=$(TOOLCHAIN_DIR)/bin/mips-openwrt-linux- \
		STAGING_DIR=$(STAGING_DIR) \
		TOOLCHAIN=$(TOOLCHAIN_DIR) \
		TARGET_STAGING=$(STAGING_DIR) \
		VENDOR_MIBS=$(TOPDIR)/package/gpon/gpon-stack-config/files/etc/mibs \
		VENDOR_SFP=$(CURDIR)/vendor
	# (VENDOR_MIBS: the vendor's MIB templates, where scripts/fetch-vendor-files.py writes them — the persona library's compiler
	#  reads two and the MIB texts kept as documents the module's own one; VENDOR_SFP: the vendor's default EEPROM images,
	#  from which the sfp_i2c applet's defaults header is written. Without them the build stops with one line naming the helper)
	# omcid: dynamic musl, NEEDED = libuci + libubus + libubox (+ libc.so, the loader); anything else is a packaging error
	$(TOOLCHAIN_DIR)/bin/mips-openwrt-linux-readelf -dW $(OMNG_OUT)/omcid.stripped | grep -q 'NEEDED.*libubus\.so' || { echo "omci-utils-ng: $(OMNG_OUT)/omcid.stripped does not link libubus (a stale static build?)" >&2; exit 1; }
	# omng: static — no PT_INTERP, so no NEEDED — and it carries the omci_ngd applet with libubus linked in
	! $(TOOLCHAIN_DIR)/bin/mips-openwrt-linux-readelf -lW $(OMNG_OUT)/omng | grep -q INTERP || { echo "omci-utils-ng: $(OMNG_OUT)/omng is not static" >&2; exit 1; }
	# gh_issue: dynamic, NEEDED = libuclient + libubox + libz + libmbedcrypto (the sealed block, the image's own mbedTLS —
	# +libmbedtls, which +libustream-mbedtls already pulls in) (+ libc.so); libustream-ssl is libuclient's dlopen
	$(TOOLCHAIN_DIR)/bin/mips-openwrt-linux-readelf -dW $(OMNG_OUT)/gh_issue.stripped | grep -q 'NEEDED.*libuclient\.so' || { echo "omci-utils-ng: $(OMNG_OUT)/gh_issue.stripped does not link libuclient" >&2; exit 1; }
	# boot_readahead: dynamic, NEEDED = libc.so only — preinit starts it, before anything but the root is mounted
	test "$$$$($(TOOLCHAIN_DIR)/bin/mips-openwrt-linux-readelf -dW $(OMNG_OUT)/boot_readahead.stripped | grep -o 'NEEDED.*' | tr -s ' ')" = 'NEEDED) Shared library: [libc.so]' || \
	  { echo "omci-utils-ng: $(OMNG_OUT)/boot_readahead.stripped is not a dynamic program of libc alone" >&2; exit 1; }
	# (omng is linked as ONE LTO unit, so its symbols are local — `t` — and libubus is named by ubus_handle_data,
	#  the socket reader ubus_connect_ctx installs: address-taken, it survives the link that inlines ubus_connect_ctx)
	test "$$$$($(TOOLCHAIN_DIR)/bin/mips-openwrt-linux-nm $(OMNG_OUT)/omng.full | grep -cwE '[Tt] (omng_omci_ngd_main|ubus_handle_data)')" = 2 || \
	  { echo "omci-utils-ng: $(OMNG_OUT)/omng.full lacks the omci_ngd applet or libubus (a stale build?)" >&2; exit 1; }
endef

# the release label (PETERPON_LABEL): a file of its own, committed with the source it labels
include $(CURDIR)/peterpon_release.mk
PETERPON_IOP_VERSION := Final_v2021_12_28_c2 / 2026.08.14
PETERPON_REPO_URL ?= https://github.com/metal-stress/peter-pon-openwrt-falcon
PETERPON_GH_CLIENT_ID ?= Ov23lim3zMZaPHRAA2FP
PETERPON_NAME := Peter-Pon
# the page files' identifier (src/common/pages_id.sh over PETERPON_PAGE_DIRS). LuCI's page URLs carry it beside the release
# label and the build date (the luci-base override's patch to ucode/runtime.uc): two builds whose pages
# differ never share those URLs, whatever date each was given — a build outside the release script is given none. A value
# from the environment is used as given; the second line computes it once (an exported variable is expanded for every
# command of the recipes).
PETERPON_PAGES_ID ?= $(if $(DUMP),,$(shell sh $(OMCI_NG_SRC)/src/common/pages_id.sh $(PETERPON_PAGE_DIRS)))
PETERPON_PAGES_ID := $(PETERPON_PAGES_ID)
# the About page's two counts (the drivers' deviation and fix kinds): a file of numbers, the same for every build of this tree
include $(CURDIR)/peterpon_counts.mk
PETERPON_REVISION = $(PETERPON_LABEL)
PETERPON_RELEASE_KEYS := PETERPON_NAME PETERPON_REVISION PETERPON_BUILD_DATE PETERPON_PAGES_ID PETERPON_DEVIATIONS PETERPON_FIXES PETERPON_REPO_URL \
	PETERPON_IOP_VERSION PETERPON_GH_CLIENT_ID
export $(PETERPON_RELEASE_KEYS)

define Package/omci-utils-ng/install
	# ONE program, every tool an applet: /usr/sbin/omng + a RELATIVE symlink per applet in OpenWrt's layout
	# (relative so the staging rootfs resolves them inside itself). config_onu and sfp_i2c write the U-Boot env
	# only when /proc/self/exe IS /usr/sbin/omng (src/common/omng_paths.h, the C path registry).
	$(INSTALL_DIR) $(1)/usr/sbin $(1)/usr/bin $(1)/usr/libexec/omci-ng $(1)/etc/init.d
	$(INSTALL_BIN) $(OMNG_OUT)/omng $(1)/usr/sbin/omng
	$(INSTALL_DIR) $(1)/etc
	sh $(PKG_BUILD_DIR)/src/common/release_write.sh $(1)/etc/peterpon_release $(PETERPON_RELEASE_KEYS)
	$(foreach b,$(OMNG_SBIN_APPLETS),$(LN) omng $(1)/usr/sbin/$(b);)
	$(foreach b,$(OMNG_LIBEXEC_APPLETS),$(LN) ../../sbin/omng $(1)/usr/libexec/omci-ng/$(b);)
	# our omcid: its own program, not an applet
	$(INSTALL_BIN) $(OMNG_OUT)/omcid.stripped $(1)/usr/sbin/omcid
	# the GitHub issue backend — its own DYNAMIC program
	# (HTTPS through libuclient), run by rpcd luci.gpon gh_* and `omng agent issue`; its ONLY trust anchors
	# (gh_issue_ca.pem: the roots that chain github.com / api.github.com + one documented fallback). The owner's GitHub login it
	# stores (/etc/omci_github.token, 0600) is in NO keep.d list: neither a sysupgrade nor a configuration backup carries it
	$(INSTALL_BIN) $(OMNG_OUT)/gh_issue.stripped $(1)/usr/libexec/omci-ng/gh_issue
	# the boot's read-ahead on CPU 1 — its own small DYNAMIC program, started by the falcon base-files'
	# /lib/preinit/01_boot_readahead with the list the image build writes (/usr/share/boot_readahead.list: falcon.mk's
	# Image/mkfs/erofs). The root's boot order list (target/linux/lantiq/image/erofs-boot-order.txt) names this path: renaming it
	# fails the image build until the list follows
	$(INSTALL_BIN) $(OMNG_OUT)/boot_readahead.stripped $(1)/usr/sbin/boot_readahead
	$(INSTALL_DIR) $(1)/usr/share/omci-ng
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/gh_issue/files/gh_issue_ca.pem $(1)/usr/share/omci-ng/gh_issue_ca.pem
	# the persona library our omcid reads at every configuration load (src/omcid/omcid_library.h) — the same package as
	# omcid: build/personas.json, the library's index in format 4 (one entry per device, each naming its model), compiled by
	# src/presets/lib_dist.py in `make release` (its goal `library`) from src/presets/ (engines.json, devices.d/, models/,
	# labels.json) with the provenance texts dropped; the OEM tables and the compiled rows it names are installed below. The
	# owner's changes are gpon.onu options and his custom profile (a gpon section u_NAME); an installed model is ONE document
	# /etc/omci-ng/models/x_<name>.json (`omng profile import`: its model, rows and template inline; src/omcid/omcid_library.h
	# OMCID_LIB_LOCAL_DIR), kept by sysupgrade with /etc/omci-ng/.
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/persona
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/personas.json $(1)/usr/share/omci-ng/personas.json
	# the custom-profile editor's schema (src/presets/profile_schema.py: the statements a profile document may carry,
	# generated from the compiler's and the loader's registries; luci.gpon profile_schema serves it)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/profile_schema.json $(1)/usr/share/omci-ng/profile_schema.json
	# each OEM table document is its own file, named by its OEM binary's sha256; omcid reads only the one the persona in
	# force names (missing = no model persona, said in omcid.json persona.base.table).
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/oem_tables
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/oem_tables/*.json $(1)/usr/share/omci-ng/oem_tables/
	# a model with rows has its compiled rows document mib_rows/<model id>.json, read for the persona in force alone
	# (missing = that model out of force, said in omcid.json persona.base.table). The DIRECTORY is copied whole: lib_dist.py
	# writes it always, EMPTY while no model has rows, where an install glob would fail the build.
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/mib_rows
	$(CP) $(PKG_BUILD_DIR)/build/mib_rows/. $(1)/usr/share/omci-ng/mib_rows/
	# every template, never one by name: a template the library names but the image lacks fails the WHOLE library
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/presets/persona/*.ini $(1)/usr/share/omci-ng/persona/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/omci_ngd/files/omci_ngd.init $(1)/etc/init.d/omci_ngd
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/monitor/files/monitor.init $(1)/etc/init.d/monitor
	# the LLDP / MNDP announcements' service — an instance (`/usr/sbin/omng lldp_mndp run`, no link) only while
	# gpon.onu.lldp_mndp is 1 (off by default: no process); enabled like every service here, so a Save & Apply reaches its trigger
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/lldp_mndp/files/lldp_mndp.init $(1)/etc/init.d/lldp_mndp
	# the OLT image sink's service — an instance (`/usr/sbin/omng olt_image sink`) only while gpon.onu.olt_image_sink is
	# set (empty by default: no process); its ftp:// transport is busybox ftpput (CONFIG_BUSYBOX_CONFIG_FTPPUT: +680 B xz, measured)
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/olt_image/files/olt_image_sink.init $(1)/etc/init.d/olt_image_sink
	# THE way our shell scripts log (omng_say: the kernel log before logd starts, logger after) — sourced by the
	# uci-defaults below and gpon_config_migrate
	$(INSTALL_DIR) $(1)/lib/functions
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/common/files/omng_say.sh $(1)/lib/functions/omng_say.sh
	# U-Boot reads the kernel at SCK 100 MHz, with a stock-speed retry only after a failed bootm, and its key wait is 1 s
	# where the env holds the stock 3 — both in ONE env batch by
	# `config_onu uboot_defaults`, ONCE per image (uci-defaults; a RAM boot writes nothing; an env it does not know is refused)
	$(INSTALL_DIR) $(1)/etc/uci-defaults
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/config_onu/files/95_uboot_sf_fast $(1)/etc/uci-defaults/95_uboot_sf_fast
	# /etc/config/gpon's retired gpon.ploam.nPassword (its vendor default is config_onu's constant; a
	# non-default value the boot used moves into gpon.onu.ploam_password) — THE table, run once per image by its uci-defaults stub
	# and by `omng unit_env restore` after a restore
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/config_onu/files/96_gpon_config_migrate $(1)/etc/uci-defaults/96_gpon_config_migrate
	$(INSTALL_DIR) $(1)/usr/libexec/omci-ng
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/config_onu/files/gpon_config_migrate $(1)/usr/libexec/omci-ng/gpon_config_migrate
	$(INSTALL_DIR) $(1)/usr/share/omci-ng
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/SOURCE $(1)/usr/share/omci-ng/SOURCE
	# the status schema: the rule of the logger's stripper (libomng_strip, linked into pon_watch, compiles it at start) — the
	# release build's compact copy (build/status_schema_v1.json, src/common/schema_dist.py; the same document)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/status_schema_v1.json $(1)/usr/share/omci-ng/status_schema_v1.json
	# /etc/omci-ng/ — the unit's own state (olt_type, sfp_a0_original, cred_change.state, the agent's trials, the unit_env
	# snapshot …) — is kept across sysupgrade.
	$(INSTALL_DIR) $(1)/lib/upgrade/keep.d
	echo /etc/omci-ng/ > $(1)/lib/upgrade/keep.d/omci-ng
	# the unit snapshot /etc/omci-ng/unit_env.snapshot (the copy of the U-Boot env a backup carries; the
	# env writers of omng keep it current) — refreshed at every boot (init order 98) and by sysupgrade before every backup it builds;
	# /lib/upgrade/unit_env.sh holds that sysupgrade_init_conffiles hook; the restore is platform.sh's platform_restore_backup
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/unit_env/files/unit_env.init $(1)/etc/init.d/unit_env
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/unit_env/files/unit_env-upgrade.sh $(1)/lib/upgrade/unit_env.sh
	# the reset to defaults' second half — `omng unit_env reset --preinit` after the failsafe window and
	# BEFORE 80_mount_root (lexical order of /lib/preinit): with a committed marker for this slot it writes the reset's boot
	# loader settings in one transaction, erases rootfs_data and removes the marker; without one it returns at once
	$(INSTALL_DIR) $(1)/lib/preinit
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/unit_env/files/unit_env-preinit.sh $(1)/lib/preinit/79_unit_env_reset
	# asked before both: does a job wait at all? Then omng is not started
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/boot_readahead/files/boot_jobs-preinit.sh $(1)/lib/preinit/78_boot_jobs
	# the image0 / image1 boundary's shrink, second half — `omng flash_map preinit` before 80_mount_root (and before
	# 79_unit_env_reset: "79_f" sorts first): with a pending pp_layout marker it carries the settings into the new layout's overlay;
	# without one it returns after one read of the env
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/flash_map/files/flash_map-preinit.sh $(1)/lib/preinit/79_flash_layout
	# OLT firmware guard: FIRST in omcid's PATH only (gpon-stack-config omcid.sh). With gpon.onu.olt_fw_guard not '0'
	# (default), an OLT-pushed software image is never written (mtd) nor committed (fw_setenv); src/fwguard/files/common.sh.
	$(INSTALL_DIR) $(1)/usr/libexec/omci-ng/guard
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/fwguard/files/common.sh $(1)/usr/libexec/omci-ng/guard/common.sh
	$(INSTALL_BIN) $(foreach b,mtd fw_setenv fw_printenv,$(PKG_BUILD_DIR)/src/fwguard/files/$(b)) $(1)/usr/libexec/omci-ng/guard/
	# `omng profile` (export / import / list / remove of the owner's ONT profile) is an applet of omng too: no
	# link; rpcd luci.gpon and agent.uc run /usr/sbin/omng profile
	# the agent API — `omng agent` (an applet of omng: no link), its guide (`omng agent help`, the logger's README,
	# the LuCI page), its switch /etc/config/omci_agent (OFF by default; a conffile) and the revert timer's service (a procd
	# instance only while a trial is open). The write verbs and the HTTP door are Package/omci-utils-ng-assist's (ucode).
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/agent
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/GUIDE.md $(1)/usr/share/omci-ng/agent/GUIDE.md
	$(INSTALL_DIR) $(1)/etc/config $(1)/etc/init.d
	$(INSTALL_CONF) $(PKG_BUILD_DIR)/src/agent/files/omci_agent.config $(1)/etc/config/omci_agent
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/agent/files/omci_agent.init $(1)/etc/init.d/omci_agent
	# (the Connection Assistant, the MIB viewer, qos_prov and kb: Package/omci-utils-ng-assist)
endef

define Package/omci-utils-ng/conffiles
/etc/config/omci_agent
endef

define Package/omci-utils-ng-assist/install
	$(INSTALL_DIR) $(1)/usr/bin
	# Connection Assistant: the diagnoser + fixes, ucode, run on
	# demand by LuCI (luci.gpon, which keeps them loaded) and from the shell (omci_assist); mem_admit.uc: the on-demand tools'
	# memory rule (omci_assist and omci_mib load it first)
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/assist
	$(INSTALL_DATA) $(foreach f,assist/diagnose.uc assist/fixes.uc assist/mem_admit.uc,$(PKG_BUILD_DIR)/src/$(f)) $(1)/usr/share/omci-ng/assist/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/assist/omci_assist.uc $(1)/usr/bin/omci_assist
	# the MIB viewer's producer: mib.uc (omcid's API client, reader and parser,
	# omcid's own ME table me751.json), run on demand by LuCI's MIB page (luci.gpon mib_get / mib_refresh start
	# `omci_mib --build` in the background) and from the shell (omci_mib, or `omng mib`: the applet execs it)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/mib/mib.uc $(PKG_BUILD_DIR)/src/mib/me751.json $(1)/usr/share/omci-ng/assist/
	# the ONE knowledge base of makers (vendor ids -> names, the vendor ME classes they own) and its reader, beside the
	# assistant: diagnose.uc and rpcd's luci.gpon read it
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/kb/kb.uc $(PKG_BUILD_DIR)/build/kb.json $(1)/usr/share/omci-ng/assist/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/mib/omci_mib.uc $(1)/usr/bin/omci_mib
	# which provider limit (OMCI traffic descriptor, ME 280) programmed which shaper / meter — qos_prov.uc joins
	# mib.json with `omng qos_hw` by omcid's own rule (option 2 = the GEM port's meter); rpcd luci.gpon qos_prov_get, and the shell
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/qos_prov/qos_prov.uc $(1)/usr/share/omci-ng/assist/
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/src/qos_prov/omci_qos_prov.uc $(1)/usr/bin/omci_qos_prov
	# (the provider-box identities are label devices of the ONE persona library above — the Connection page's picker
	# reads omcid's /var/run/omci-ng/library.json through rpcd luci.gpon profile_library; no second file)
	# the agent API's write verbs (agent.uc: try / confirm / revert / extend / do / run, through fixes.uc's
	# rails above) and its HTTP door: rpcd's ucode object omci.agent (every method runs `omng agent <verb> --json`) + its ACL group
	$(INSTALL_DIR) $(1)/usr/share/omci-ng/agent $(1)/usr/share/rpcd/ucode $(1)/usr/share/rpcd/acl.d
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/agent.uc $(1)/usr/share/omci-ng/agent/agent.uc
	# a bounded trial's evidence collector, loaded by agent.uc from beside it (try --bounded is refused without it)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/trial_collect.uc $(1)/usr/share/omci-ng/agent/trial_collect.uc
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/rpcd/omci.agent $(1)/usr/share/rpcd/ucode/omci.agent
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/agent/rpcd/omci-agent.json $(1)/usr/share/rpcd/acl.d/omci-agent.json
endef

define Build/InstallDev
	$(INSTALL_DIR) $(1)/usr/include $(1)/usr/lib $(1)/usr/include/omng/proc $(1)/usr/include/omng/base
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/common/omng_strip.h $(PKG_BUILD_DIR)/src/common/omng_paths.h $(1)/usr/include/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/src/common/profile_fields.h $(PKG_BUILD_DIR)/src/common/gpon_keys.h \
		$(PKG_BUILD_DIR)/src/common/omng_ident.h $(PKG_BUILD_DIR)/src/common/omng_report.h $(1)/usr/include/
	$(INSTALL_DATA) $(OMNG_OUT)/libomng_strip.a $(OMNG_OUT)/libomng_proc.a $(OMNG_OUT)/libomng_keys.a $(1)/usr/lib/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/lib/proc/proc.h $(1)/usr/include/omng/proc/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/lib/base/base.h $(1)/usr/include/omng/base/
endef

$(eval $(call BuildPackage,omci-utils-ng))
$(eval $(call BuildPackage,omci-utils-ng-assist))
