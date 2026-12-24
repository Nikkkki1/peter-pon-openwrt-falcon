/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_REBOOT_H
#define OMNG_REBOOT_H

#include "base/base.h"

#define OMNG_REBOOT_SYSRQ_AFTER_S 20u    /* step 6: before the hardware's 25-30 s, so a forced reset still reads "Software" */
#define OMNG_REBOOT_GOODBYE_S 2u         /* step 7: the driver takes a second at most; 20 + 2 stays before the hardware's 25-30 */
#define OMNG_REBOOT_UBUS_TIMEOUT_S 5u    /* step 4: `ubus -t 5`; a hung procd must not hold up the reset */
#define OMNG_REBOOT_RETRY_AFTER_S 300u   /* monitor only: the unit is still up this long after the start -> run it again */

/* Start the sequence in a detached process and return at once. 0 = started (it outlives the caller), < 0 = -errno (fork
 * failed: the caller may run omng_reboot_run itself). tick_ms = the length of one second of the sequence's OWN waits (the
 * delay, the sysrq-b grace; 1000 everywhere but the monitor's fast sandbox clock and the reboot tests); the bounds on the
 * programs it runs (ubus, reboot) are wall-clock whatever tick_ms says. who / why are copied (short texts: the tool
 * and the reason, for the log). */
int omng_reboot_start(const char *who, const char *why, u32 delay_s, u32 tick_ms);

/* The same sequence in THIS process. Returns only when every step failed to reset the unit (the caller decides what then). */
void omng_reboot_run(const char *who, const char *why, u32 delay_s, u32 tick_ms);

#endif
