/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_bootslot.h — which slot U-Boot is set to start, for every program that asks. Two forms of `bootcmd` are in the field:
 *   run flash_flash                     select_image chooses: committed_image, unless imageN_is_valid is 0
 *   run boot_image0 / run boot_image1   some Nokia modules leave the factory so: that slot starts, and neither committed_image nor
 *                                       imageN_is_valid is read
 * The Boot loader page (gpon_uboot.js bootSlot), luci.gpon `slot`, install.sh and sysupgrade's platform.sh keep the same rule. */
#ifndef OMNG_BOOTSLOT_H
#define OMNG_BOOTSLOT_H

#include "base/base.h"
#include "str/str.h"

/* the slot a bootcmd starts directly, -1 when select_image chooses */
static inline s32 omng_boot_direct(const char *bootcmd)
{
	return str_eq(bootcmd, "run boot_image0") ? 0 : str_eq(bootcmd, "run boot_image1") ? 1 : -1;
}

/* the slot the boot loader is set to start: the direct one, else committed_image's (-1 absent or another value) */
static inline s32 omng_boot_slot(const char *bootcmd, const char *committed)
{
	s32 d = omng_boot_direct(bootcmd);
	return d >= 0 ? d : str_eq(committed, "0") ? 0 : str_eq(committed, "1") ? 1 : -1;
}

#endif
