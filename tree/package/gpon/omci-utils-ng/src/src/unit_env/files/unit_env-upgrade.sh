# SPDX-License-Identifier: GPL-2.0-only

unit_env_backup_hook() {
	/usr/sbin/omng unit_env snapshot --quiet >/dev/null 2>&1
	return 0
}

case " $sysupgrade_init_conffiles " in
	*" unit_env_backup_hook "*) ;;
	*) sysupgrade_init_conffiles="unit_env_backup_hook $sysupgrade_init_conffiles" ;;
esac

# An owner's own MIB templates (gpon.onu.mib_file names a file of /etc/mibs) go into the archive too: every file there that the
# image did not ship. A shipped one that was edited does not: the next release's is newer, and would be hidden by it. This hook
# goes LAST: sysupgrade's own writes the list anew.
own_mibs_backup_hook() {
	local f
	[ -d /rom/etc/mibs ] || return 0
	for f in /etc/mibs/*; do
		[ -f "$f" ] && [ ! -e "/rom$f" ] || continue
		grep -qxF "$f" "$1" || echo "$f" >> "$1"
	done
	return 0
}

case " $sysupgrade_init_conffiles " in
	*" own_mibs_backup_hook "*) ;;
	*) sysupgrade_init_conffiles="$sysupgrade_init_conffiles own_mibs_backup_hook" ;;
esac
