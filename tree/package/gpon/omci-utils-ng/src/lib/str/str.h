/* SPDX-License-Identifier: GPL-2.0-only */
/* str.h — NULL-safe string equality, the bounded string builder and its path/token checks (PURE: host tests too).
 * Why ours: no C library has a builder that LATCHES on overflow (every later append a no-op, the buffer always terminated, one
 * check at the end) instead of truncating silently, nor a path join that refuses a traversal component. The memory and string
 * functions themselves are musl's (<string.h>), the formatter too (sb_printf appends through vsnprintf). */
#ifndef LIB_STR_H
#define LIB_STR_H

#include "base/base.h"
#include <string.h>

bool str_eq(const char *a, const char *b);   /* NULL-safe strcmp == 0: two NULLs are equal, NULL and a string are not */
bool str_startswith(const char *s, const char *p);   /* s begins with p */

/* strbuf: a bounded string builder over caller storage. Once an append does not fit, `overflow` latches and every later
 * append is a no-op; the buffer always stays NUL-terminated. Check sb_ok() ONCE at the end. */
typedef struct {
	char *buf;
	u32 cap, len;
	bool overflow;
} strbuf;
void sb_init(strbuf *sb, char *buf, u32 cap);
void sb_reset(strbuf *sb);
void sb_putc(strbuf *sb, char c);
void sb_puts(strbuf *sb, const char *s);
void sb_putn(strbuf *sb, const void *s, u32 n);
void sb_putu(strbuf *sb, u32 v);                  /* = sb_printf(sb, "%u", v), without the formatter */
void sb_putu64(strbuf *sb, u64 v);                /* = sb_printf(sb, "%llu", v) */
void sb_puthex(strbuf *sb, const void *p, u32 n);  /* n bytes as 2n lower-case hex digits, one sb_putc each */
void sb_printf(strbuf *sb, const char *fmt, ...) ATTR_PRINTF(2, 3);
void sb_vprintf(strbuf *sb, const char *fmt, va_list ap);   /* all-or-nothing, like sb_putn */
static inline bool sb_ok(const strbuf *sb) { return !sb->overflow; }
static inline const char *sb_str(const strbuf *sb) { return sb->buf; }
/* Path builder: joins `dir` and `name` with exactly one '/'. REFUSES (overflow latched, returns false) a name that is
 * empty, contains '/' or is "." / "..", or makes the path exceed the buffer. Use it for every path assembled from data
 * (a UCI value, a pipe number): it is the no-traversal guarantee. */
bool sb_path_join(strbuf *sb, const char *dir, const char *name);

#endif
