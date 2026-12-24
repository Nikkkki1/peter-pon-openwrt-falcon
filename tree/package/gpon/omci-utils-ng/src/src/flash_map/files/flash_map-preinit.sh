# SPDX-License-Identifier: GPL-2.0-only

flash_map_preinit() {
	[ -z "$no_boot_job" ] || return 0      # 78_boot_jobs
	/usr/sbin/omng flash_map preinit
	return 0
}

[ "$INITRAMFS" = "1" ] || boot_hook_add preinit_main flash_map_preinit
