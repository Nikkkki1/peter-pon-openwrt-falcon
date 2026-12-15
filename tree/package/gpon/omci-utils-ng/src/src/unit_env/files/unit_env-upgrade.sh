# SPDX-License-Identifier: GPL-2.0-only

unit_env_backup_hook() {
	/usr/sbin/omng unit_env snapshot --quiet >/dev/null 2>&1
	return 0
}

case " $sysupgrade_init_conffiles " in
	*" unit_env_backup_hook "*) ;;
	*) sysupgrade_init_conffiles="unit_env_backup_hook $sysupgrade_init_conffiles" ;;
esac
