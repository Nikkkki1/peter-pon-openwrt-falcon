/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_CMDLINE_H
#define OMNG_CMDLINE_H

#include <stdbool.h>
#include <stddef.h>

bool omng_cmdline_get(const char *cmdline, const char *key, char *out, size_t cap);

#endif
