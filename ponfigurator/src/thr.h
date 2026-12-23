/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the one lock and the one way to start a thread, on every system this program is built for (util.c).
 */
#ifndef PONF_THR_H
#define PONF_THR_H

#include <stdbool.h>
#ifdef _WIN32
#include <windows.h>
typedef CRITICAL_SECTION mutex_t;
#define mutex_init(m) InitializeCriticalSection(m)
#define mutex_lock(m) EnterCriticalSection(m)
#define mutex_unlock(m) LeaveCriticalSection(m)
#else
#include <pthread.h>
typedef pthread_mutex_t mutex_t;
#define mutex_init(m) pthread_mutex_init(m, NULL)
#define mutex_lock(m) pthread_mutex_lock(m)
#define mutex_unlock(m) pthread_mutex_unlock(m)
#endif
/* fn(arg) in a thread of its own, which nobody waits for: false when none could be started */
bool thread_start(void (*fn)(void *arg), void *arg);

#endif
