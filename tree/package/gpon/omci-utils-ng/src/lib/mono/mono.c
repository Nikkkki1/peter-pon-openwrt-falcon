/* SPDX-License-Identifier: GPL-2.0-only */
/* mono.c — the monotonic clock that FAILS CLOSED, sleeps that resume after a signal, a timerfd armed in milliseconds. */
#include "mono/mono.h"
#include <errno.h>
#include <time.h>
#include <sys/timerfd.h>
#include "base/base.h"

#ifdef MONO_TEST_NO_CLOCK
#define clock_gettime(c, t) (errno = ENOSYS, -1)
#endif

/* A FAILING MONOTONIC CLOCK FAILS CLOSED. Ignoring the error left every reading at 0, so a deadline
 * (reading + timeout) was never reached and every "bounded" wait — the env and uci locks, FIFO opens, child waits —
 * waited forever. Now each failing read returns a value 2^32 (> any u32 timeout) past the previous failing one, starting at
 * 2^62 (above any real reading): a deadline computed from ANY earlier reading has passed at the next one, so a bounded wait
 * ends at its next check with its timeout error. The error is latched for mono_error(); evloop_run returns it (its
 * timers would otherwise all be due at every turn). The failure is STICKY: after one failing read the clock is not consulted
 * again, so a deadline computed from a failed reading can never meet a smaller real reading later (which would wait ~2^62
 * ms). The counter saturates after 2^30 failing reads (then readings stop advancing). */
static int g_clock_err;
static u32 g_clock_fail_n;
static u64 clock_failed(int r)
{
	g_clock_err = r;
	if (g_clock_fail_n < 0x3fffffffu) g_clock_fail_n++;
	return ((u64)1 << 62) + ((u64)g_clock_fail_n << 32);
}
static int mono(struct timespec *t)
{
	if (g_clock_err) return g_clock_err;
	return clock_gettime(CLOCK_MONOTONIC, t) ? -errno : 0;
}
int mono_error(void) { return g_clock_err; }
u64 mono_us(void)
{
	struct timespec t = { 0, 0 };
	int r = mono(&t);
	if (r < 0) return clock_failed(r);
	return (u64)t.tv_sec * 1000000u + (u32)t.tv_nsec / 1000u;
}
u64 mono_ms(void)
{
	struct timespec t = { 0, 0 };
	int r = mono(&t);
	if (r < 0) return clock_failed(r);
	return (u64)t.tv_sec * 1000u + (u32)t.tv_nsec / 1000000u;
}
int mono_sleep_ms(u32 ms)
{
	struct timespec req = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000 }, rem;
	for (;;) {
		if (nanosleep(&req, &rem) == 0) return 0;
		if (errno != EINTR) return -errno;
		req = rem;
	}
}
int mono_timerfd_arm_ms(int fd, u32 first_ms, u32 period_ms)
{
	struct itimerspec it;
	it.it_value.tv_sec = (time_t)(first_ms / 1000);
	it.it_value.tv_nsec = (long)(first_ms % 1000) * 1000000;
	it.it_interval.tv_sec = (time_t)(period_ms / 1000);
	it.it_interval.tv_nsec = (long)(period_ms % 1000) * 1000000;
	return timerfd_settime(fd, 0, &it, NULL) ? -errno : 0;
}

