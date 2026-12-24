/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_envdoc.h — /var/run/omci-ng/uboot_env.json (tool "uboot_env"): what this start did to the U-Boot
 * environment, and the state of its copies. One document for every program that writes it (config_onu, the EEPROM monitor, the
 * monitor, ocal, unit_env, flash_map: all applets of omng), renewed under the environment's lock at each start's check and after
 * each write that reached the flash, and one log line beside a write. The erase time is measured at every write because it is the one sign of a block's age these parts give: a new 64 KiB
 * block takes 0.1-0.3 s, and the makers allow longer ones after 50,000 erases. */
#ifndef OMNG_ENVDOC_H
#define OMNG_ENVDOC_H

#include "omng_env.h"

/* `state`, the one word a page or the assistant goes by, the first that applies:
 *   unreadable    no copy is valid, or the environment cannot be read
 *   write_failed  the newest write of this start failed: the setting it should have stored is not stored
 *   copy_bad      one of the two copies is not valid, or could not be made equal to the other at this start (no setting is lost by
 *                 that); the module runs on the other
 *   ok */
#define OMNG_ENVDOC_PATH "/var/run/omci-ng/uboot_env.json"

#if defined(__mips__)
/* omng_env.c's omng_env_doc_hook (omng_env.h 9.) */
void omng_envdoc_note(const struct omng_uenv *x, int r, bool written);
void omng_envdoc_install_hook(void);
/* `state` as it is NOW: the copies as x (open) read them, and this start's newest write from the document at `path` */
const char *omng_envdoc_state(const struct omng_uenv *x, const char *path);
/* that state on a board that keeps two copies says only one is good, or that this start's newest write failed: a job that writes
 * them several times is refused then. False on a one-copy board: it has no copy to lose */
bool omng_envdoc_one_left(const struct omng_uenv *x, const char *path);
#endif

#endif
