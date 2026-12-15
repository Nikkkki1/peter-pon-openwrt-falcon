/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_hook.h"

void omio_crash_init(void);

void omio_init(void)
{
	omio_crash_init();          /* the crash signals' handler (omcid_sys_crash.c) */
	omio_hook_init();
}
