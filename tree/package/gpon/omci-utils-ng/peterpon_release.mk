# SPDX-License-Identifier: GPL-2.0-only
# This source release's label, read by four packages of the tree: omci-utils-ng writes it into /etc/peterpon_release as
# PETERPON_REVISION (the web interface's About page, the problem report and the installers read it there); base-files puts it
# into the release description (/etc/openwrt_release, /usr/lib/os-release); target/linux/lantiq/image/falcon.mk into the uImage
# name U-Boot prints; luci-i18n-peterpon makes the language packages' version of it. A label set in the environment or on
# make's command line is used instead, by all four alike.
ifeq ($(strip $(if $(filter environment%,$(origin PETERPON_LABEL)),$(PETERPON_LABEL))),)
PETERPON_LABEL := r704
endif
