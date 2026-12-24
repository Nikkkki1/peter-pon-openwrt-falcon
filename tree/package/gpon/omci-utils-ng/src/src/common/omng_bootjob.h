/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_BOOTJOB_H
#define OMNG_BOOTJOB_H
/* The names of the boot loader variables by which a job waits for the next start: preinit carries it out before the settings are
 * mounted. Every name is in OMNG_BOOTJOBS, for `boot_readahead -j` starts omng there only when one of them is set. */
#define OMNG_BOOTJOB_LAYOUT "pp_layout"          /* a change of the flash layout: `omng flash_map preinit` (fm.h) */
#define OMNG_BOOTJOB_RESET  "pp_reset"           /* a reset to defaults: `omng unit_env reset --preinit` (ue.h) */
#define OMNG_BOOTJOBS { OMNG_BOOTJOB_LAYOUT, OMNG_BOOTJOB_RESET }
#endif
