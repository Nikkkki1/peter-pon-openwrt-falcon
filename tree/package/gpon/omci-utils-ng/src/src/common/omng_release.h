/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_RELEASE_H
#define OMNG_RELEASE_H

#include <stdbool.h>
#include <stddef.h>

#define OMNG_RELEASE_MAX 4096u

/* KEY's value from the release file at path into out (cap bytes, NUL-terminated). true = the key is assigned with a well-formed
 * value that fits (an empty value is true with ""); false = the file cannot be read or is larger than OMNG_RELEASE_MAX, the key is
 * not assigned, its line is malformed, or the value does not fit — out is "" then. */
bool omng_release_get(const char *path, const char *key, char *out, size_t cap);

/* the same over a text already in memory (len bytes, need not be NUL-terminated): the parser alone, for the tests */
bool omng_release_parse(const char *text, size_t len, const char *key, char *out, size_t cap);

#endif
