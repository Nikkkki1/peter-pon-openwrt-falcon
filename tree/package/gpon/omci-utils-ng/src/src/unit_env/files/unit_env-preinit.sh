# SPDX-License-Identifier: GPL-2.0-only

unit_env_reset_preinit() {
	/usr/sbin/omng unit_env reset --preinit
	return 0
}

[ "$INITRAMFS" = "1" ] || boot_hook_add preinit_main unit_env_reset_preinit
