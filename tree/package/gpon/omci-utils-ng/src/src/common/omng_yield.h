/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_YIELD_H
#define OMNG_YIELD_H

#include "base/base.h"

#define OMNG_YIELD_DIR     "/var/run/pon_watch.yield"
#define OMNG_YIELD_LOCK    "/var/run/pon_watch.lock"      /* pon_watch's lock file: flock'd for life, its pid inside */
#define OMNG_YIELD_MAGIC   "pon_watch-yield 1"
#define OMNG_YIELD_WAIT_MS 1000u                          /* omcid's bound: see omcid_swimage.h (the OLT's Start is waiting) */
#define OMNG_YIELD_LIVE_MS 100u                           /* the logger's liveness re-checked this often while waiting */
#define OMNG_YIELD_POLL_MS 10u                            /* the answer file looked for this often */

struct omng_yield_ans {
	u32 id;
	long asked_kb, freed_kb, avail_kb;
	u32 waited_ms;                                       /* how long the requester waited (also filled on -ETIMEDOUT / -ESRCH) */
};

/* Ask the logger under `dir` (its lock file `lock`, `proc` the /proc root — "/proc" on the unit, a fake one in tests) for `kb` kB.
 * `name` names the request files: [a-z0-9_]{1,15}. 0 = answered (*ans filled) · -ESRCH no logger runs (or it died while we
 * waited) · -ETIMEDOUT no answer within wait_ms · -EINVAL bad arguments · another -errno: the request could not be written. */
int omng_yield_ask(const char *dir, const char *lock, const char *proc, const char *name, u32 kb, u32 wait_ms,
		   struct omng_yield_ans *ans);
/* the logger's pid when one runs (the lock file's pid; /proc/<pid>/stat names pon_watch and the process is not a zombie), else 0 */
long omng_yield_logger_pid(const char *lock, const char *proc);
/* parse an answer line; 0 ok, -EINVAL otherwise (exposed for the tests) */
int omng_yield_parse_ack(const char *s, struct omng_yield_ans *ans);

#endif
