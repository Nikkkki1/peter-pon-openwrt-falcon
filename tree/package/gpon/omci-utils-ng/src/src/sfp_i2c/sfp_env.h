/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_ENV_H
#define SFP_ENV_H

#include "base/base.h"

#ifndef SFP_I2C_MTD_WRITE
#error "SFP_I2C_MTD_WRITE is the single MTD-write switch; set it (0 or 1) in src/sfp_i2c/tool.mk"
#endif

#define ENV_V 1100                  /* value buffers: the 906/909-char images + slack; stock's fread was 1024 */

#define ENV_LOCK_WAIT_CLI_MS 60000u
#define ENV_LOCK_WAIT_LOOP_MS 10000u
void env_lock_wait_ms(u32 ms);

#define ENV_ABSENT (-1)
#define ENV_UNREADABLE (-2)
/* 0 = found (value in out), ENV_ABSENT = missing or empty (stock's "not found"), ENV_UNREADABLE */
int env_get(const char *name, char *out, u32 cap);
/* the error of the last failed env read (negative errno, -ETIMEDOUT for the lock), 0 if the last read worked */
int env_read_error(void);

#define ENV_EUNREADABLE (-10000)   /* env_set/env_update: the env could not be read, nothing was written */
/* Batched fw_setenv: values[i] "" deletes. 0 = done (written or nothing to do), < 0 = refused/failed (logged),
 * ENV_EUNREADABLE when the env could not be read. *written (may be NULL) = whether the flash/file was written.
 * `why` names the caller in the log line. */
int env_set(const char *const *names, const char *const *values, u32 n, const char *why, bool *written);
typedef bool (*env_same_fn)(u32 i, const char *stored, void *ctx, const char **value);
int env_update(const char *const *names, const char *const *values, u32 n, const char *why, bool *written,
	       env_same_fn same, void *ctx);
void env_count_refused(const char *key);
/* Drop the cached snapshot (after another process may have written). */
void env_invalidate(void);

struct env_stats { u32 writes, refused, failures; char last_key[32]; u32 last_at; };
void env_stats_read(struct env_stats *st);

#endif
