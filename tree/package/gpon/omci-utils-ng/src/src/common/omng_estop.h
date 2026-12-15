/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_ESTOP_H
#define OMNG_ESTOP_H

#include "base/base.h"
#include "io/io.h"
#include <string.h>
#include <sys/stat.h>

#define OMNG_ESTOP_DIR  "/etc/omci-ng"
#define OMNG_ESTOP_PATH "/etc/omci-ng/ploam_emergency_stop_state"
#define OMNG_ESTOP_ENV  "ploam_emergency_stop_state"

/* PURE: the latch a stored text means — "1" when its first line is exactly 1 (a CR before the newline tolerated), else "0"
 * (the rule of the old env reader: "0" or "1", anything else "0"). NULL (no file) = "0". */
static inline const char *omng_estop_of(const char *t)
{
	if (!t || t[0] != '1') return "0";
	return (t[1] == 0 || t[1] == '\n' || (t[1] == '\r' && (t[2] == 0 || t[2] == '\n'))) ? "1" : "0";
}

/* Write the latch ("1\n" / "0\n"); OMNG_ESTOP_DIR made when absent. 0 or -errno (nothing replaced). */
static inline int omng_estop_store(bool on)
{
	(void)mkdir(OMNG_ESTOP_DIR, 0755);
	return io_replace_file(OMNG_ESTOP_PATH, on ? "1\n" : "0\n", 2, 0644);
}

#endif
