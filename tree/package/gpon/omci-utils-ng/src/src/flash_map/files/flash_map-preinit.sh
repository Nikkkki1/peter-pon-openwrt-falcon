# SPDX-License-Identifier: GPL-2.0-only

flash_map_preinit() {
	/usr/sbin/omng flash_map preinit
	return 0
}

[ "$INITRAMFS" = "1" ] || boot_hook_add preinit_main flash_map_preinit
