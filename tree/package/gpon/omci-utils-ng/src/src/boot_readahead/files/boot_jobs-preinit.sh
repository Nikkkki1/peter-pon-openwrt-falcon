# SPDX-License-Identifier: GPL-2.0-only

boot_jobs_ask() {
	/usr/sbin/boot_readahead -j </dev/null >/dev/null 2>&1 && no_boot_job=1
	return 0
}

[ "$INITRAMFS" = "1" ] || boot_hook_add preinit_main boot_jobs_ask
