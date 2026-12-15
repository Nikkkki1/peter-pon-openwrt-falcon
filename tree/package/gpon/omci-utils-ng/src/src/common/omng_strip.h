/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_STRIP_H
#define OMNG_STRIP_H

#include <stddef.h>
#include <sys/stat.h>

struct omng_strip_schema;

/* Read the schema file at path (the rule the program reads it by: a regular file of at most 1 MiB) and compile it for one
   mode (keep_personal: the program's --keep-personal). NULL with *err (a static text) when the program would refuse every
   document for this schema. *st (when st is not NULL): the file's identity as read — a caller recompiles when it changes. */
struct omng_strip_schema *omng_strip_schema_load(const char *path, int keep_personal, struct stat *st, const char **err);
void omng_strip_schema_free(struct omng_strip_schema *s);
/* the bytes the compiled schema keeps mapped */
size_t omng_strip_schema_bytes(const struct omng_strip_schema *s);

/* Strip the document at path (read as the program reads it) for tool: 0 and *out = the stripped document, one line of JSON +
   "\n" (*out_len bytes, NUL-terminated, malloc()ed) — byte for byte the program's stdout; or -1 with *err (a static text that
   never quotes the document) where the program exits 2. */
int omng_strip_path(const struct omng_strip_schema *s, const char *tool, const char *path, char **out, size_t *out_len,
                    const char **err);
/* the same for a document already in memory (dlen bytes) */
int omng_strip_doc(const struct omng_strip_schema *s, const char *tool, const char *doc, size_t dlen, char **out, size_t *out_len,
                   const char **err);

#endif
