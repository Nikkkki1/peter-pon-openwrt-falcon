#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# goi_store_uboot.sh — store this module's optic calibration in the boot loader's environment (the variable goi_config),
# the copy the bring-up restores it from. LuCI's "Store calibration" runs it.
# The value is a tar.gz of the files /etc/goiupgrade.conf lists that exist, uuencoded as base64, each newline written as '@'.
# It refuses — exit 1, the reason in syslog and, last, on standard error (LuCI shows that line) — to store anything that may
# not be this module's own calibration: no goi_config at all, the firmware's default goi_config, or (on a root without /rom)
# one never restored from this module's environment. An empty or malformed value never reaches fw_setenv: a variable set to
# nothing is deleted, and with it the module's only stored calibration.

list=/etc/goiupgrade.conf
var=goi_config

refuse() {
	logger -t "[goi_store_uboot]" "$1"
	echo "$1" >&2
	exit 1
}

files=
if [ -f "$list" ]; then
	for f in $(cat "$list"); do
		[ -f "/$f" ] && files="$files $f"
	done
fi

case " $files " in
	*" etc/config/goi_config "*) ;;
	*) refuse "Not stored: there is no /etc/config/goi_config to store." ;;
esac
if [ -f /rom/etc/config/goi_config ]; then
	if cmp -s /rom/etc/config/goi_config /etc/config/goi_config; then
		refuse "Not stored: /etc/config/goi_config is the firmware's default, not this module's calibration."
	fi
elif [ ! -e /etc/optic/.goi_recovered ]; then
	refuse "Not stored: /etc/config/goi_config was never recovered from this module's U-Boot environment, so it may be the firmware's default."
fi

[ -f /etc/fw_env.config ] || refuse "Not stored: there is no /etc/fw_env.config, so the U-Boot environment cannot be written."
value=$(set -o pipefail; tar cz -C / $files | uuencode -m $var | tr '\n' '@') ||
	refuse "Not stored: packing the calibration failed; the U-Boot environment was not changed."
case "$value" in
	"begin-base64 "[0-7][0-7][0-7]" $var@"?*"@====@") ;;
	*) refuse "Not stored: packing the calibration gave no usable archive; the U-Boot environment was not changed." ;;
esac
fw_setenv $var $value || refuse "Not stored: writing the U-Boot environment failed."

logger -t "[goi_store_uboot]" "Calibration stored in the U-Boot environment ($var):$files"
