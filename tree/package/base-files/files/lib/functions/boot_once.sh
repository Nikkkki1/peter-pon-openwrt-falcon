# SPDX-License-Identifier: GPL-2.0-only
# The one-time scripts of /etc/uci-defaults, which run at the first start of an image, in two parts: what the PON line needs runs in
# /etc/init.d/boot (10), before the hardware is set up; the ones boot_once.later names run in /etc/init.d/system (14), right after omcid
# is started and before the log, the firewall, the network and every service that reads what they write. A script the list does not
# name is not known here and runs in the first part. One that has run is removed; one that ended with an error, or that a power cut
# stopped, is still there at the next start and runs again in its own part.

boot_once() { # early|later
	local part="$1" file name later=" " ran="" applied=""

	. /lib/functions/system.sh
	cd /etc/uci-defaults || return 0
	while read -r name; do
		later="$later$name "
	done < /lib/functions/boot_once.later
	for file in *; do
		[ -e "$file" ] || continue
		case "$later" in
		*" $file "*) [ "$part" = later ] || continue;;
		*) [ "$part" = later ] && continue;;
		esac
		ran=1
		( . "./$file" ) && applied="$applied $file"
	done
	if [ -n "$ran" ]; then
		uci commit
		sync
		rm -f $applied
	fi
	return 0
}
