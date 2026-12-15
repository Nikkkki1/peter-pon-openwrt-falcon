/* SPDX-License-Identifier: GPL-2.0-only */
/* mono.h — CLOCK_MONOTONIC in milliseconds / microseconds that FAILS CLOSED, a sleep that resumes after signals, a timerfd
 * armed in milliseconds (MIPS programs).
 * Why ours: musl's clock_gettime returns an error that every caller would have to check; a caller that does not reads 0 and
 * computes a deadline it never reaches (every bounded wait then waits for ever). Here a failing read
 * returns a value past any deadline computed from an earlier one (bounded waits end with their timeout error) and mono_error()
 * keeps the error. usleep/nanosleep end early on a signal; mono_sleep_ms sleeps the whole time. */
#ifndef LIB_MONO_H
#define LIB_MONO_H

#include "base/base.h"

u64 mono_ms(void);
u64 mono_us(void);
int mono_error(void);                                        /* 0, or the -errno of the last failing read (sticky) */
int mono_sleep_ms(u32 ms);                                   /* restarts after signals until elapsed */
/* arm a timerfd (musl's timerfd_create; 2.6.25+, an optional kernel option: ENOSYS is a normal answer) in milliseconds */
int mono_timerfd_arm_ms(int fd, u32 first_ms, u32 period_ms);

#endif
