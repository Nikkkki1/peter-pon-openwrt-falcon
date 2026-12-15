/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_ENVGUARD_H
#define OMNG_ENVGUARD_H

#include <stdbool.h>

static const char *const OMNG_ENV_PROTECTED[] = { "nPassword", "nSerial", "goi_config", "ethaddr" };

static inline bool omng_env_name_eq(const char *a, const char *b)
{
	if (!a || !b) return false;
	while (*a && *a == *b) { a++; b++; }
	return *a == *b;
}

/* true for the four variables above (exact, case-sensitive name) */
static inline bool omng_env_protected(const char *name)
{
	for (unsigned i = 0; i < sizeof OMNG_ENV_PROTECTED / sizeof OMNG_ENV_PROTECTED[0]; i++)
		if (omng_env_name_eq(name, OMNG_ENV_PROTECTED[i])) return true;
	return false;
}

/* true when writing `value` to `name` would delete a protected variable that is present now (`present`): the refusal */
static inline bool omng_env_refuse_delete(const char *name, const char *value, bool present)
{
	return present && (!value || !value[0]) && omng_env_protected(name);
}

#define OMNG_ENV_RESET_MAY_DELETE "nPassword"
static inline bool omng_env_refuse_delete_reset(const char *name, const char *value, bool present, bool reset_armed)
{
	if (reset_armed && omng_env_name_eq(name, OMNG_ENV_RESET_MAY_DELETE)) return false;
	return omng_env_refuse_delete(name, value, present);
}

#endif
