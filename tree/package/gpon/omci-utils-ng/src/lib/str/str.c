/* SPDX-License-Identifier: GPL-2.0-only */
/* str.c — the bounded string builder (sb_*: latching, all-or-nothing appends), the no-traversal path builder and the
 * token check (PURE tier). No library has a builder that latches instead of truncating. */
#include "str/str.h"
#include <stdio.h>
#include <string.h>
#include "base/base.h"

bool str_eq(const char *a, const char *b) { return (a && b) ? strcmp(a, b) == 0 : a == b; }
bool str_startswith(const char *s, const char *p) { return strncmp(s, p, strlen(p)) == 0; }

/* ------------------------------------------------------------------------------------------ string builder */
void sb_init(strbuf *sb, char *buf, u32 cap)
{
	sb->buf = buf;
	sb->cap = cap;
	sb->len = 0;
	sb->overflow = cap == 0;
	if (cap) buf[0] = 0;
}

void sb_reset(strbuf *sb) { sb_init(sb, sb->buf, sb->cap); }

void sb_putn(strbuf *sb, const void *s, u32 n)
{
	char *d;
	const char *q = s;
	if (sb->overflow) return;
	if (n > sb->cap - 1 - sb->len) {      /* cap >= 1 here (cap == 0 latched overflow at init) */
		sb->overflow = true;
		return;                              /* all-or-nothing: never a half-appended token */
	}
	d = sb->buf + sb->len;
	switch (n) {                             /* short tokens (keys, punctuation, numbers): no memcpy call */
	case 8: d[7] = q[7]; __attribute__((fallthrough));
	case 7: d[6] = q[6]; __attribute__((fallthrough));
	case 6: d[5] = q[5]; __attribute__((fallthrough));
	case 5: d[4] = q[4]; __attribute__((fallthrough));
	case 4: d[3] = q[3]; __attribute__((fallthrough));
	case 3: d[2] = q[2]; __attribute__((fallthrough));
	case 2: d[1] = q[1]; __attribute__((fallthrough));
	case 1: d[0] = q[0]; __attribute__((fallthrough));
	case 0: break;
	default: memcpy(d, q, n); break;
	}
	sb->len += n;
	d[n] = 0;
}

void sb_putc(strbuf *sb, char c)
{
	if (sb->overflow) return;
	if (sb->len + 1u >= sb->cap) {           /* the same bound as sb_putn(sb, &c, 1) */
		sb->overflow = true;
		return;
	}
	sb->buf[sb->len++] = c;
	sb->buf[sb->len] = 0;
}
void sb_puts(strbuf *sb, const char *s) { sb_putn(sb, s, (u32)strlen(s)); }

/* musl's vsnprintf into the room left; ALL-OR-NOTHING like sb_putn: an append that does not fit latches the overflow and
 * leaves the buffer as it was, never the pieces that fitted (content the contract does not promise) */
void sb_vprintf(strbuf *sb, const char *fmt, va_list ap)
{
	if (sb->overflow) return;
	u32 room = sb->cap - sb->len;                    /* >= 1: cap == 0 latched overflow at init */
	int n = vsnprintf(sb->buf + sb->len, room, fmt, ap);
	if (n < 0 || (u32)n >= room) {
		sb->overflow = true;
		sb->buf[sb->len] = 0;
		return;
	}
	sb->len += (u32)n;
}

void sb_puthex(strbuf *sb, const void *p, u32 n)
{
	static const char hx[] = "0123456789abcdef";
	const u8 *b = p;
	for (u32 i = 0; i < n; i++) {
		sb_putc(sb, hx[b[i] >> 4]);
		sb_putc(sb, hx[b[i] & 15]);
	}
}

void sb_printf(strbuf *sb, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	sb_vprintf(sb, fmt, ap);
	va_end(ap);
}

void sb_putu(strbuf *sb, u32 v)
{
	char b[10];
	u32 i = sizeof b;
	do {
		b[--i] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v);
	sb_putn(sb, b + i, (u32)sizeof b - i);
}

void sb_putu64(strbuf *sb, u64 v)
{
	char b[20];
	u32 i = sizeof b;
	if (!(v >> 32)) {
		sb_putu(sb, (u32)v);
		return;
	}
	do {
		b[--i] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v);
	sb_putn(sb, b + i, (u32)sizeof b - i);
}

static bool name_component_ok(const char *s)
{
	if (!*s) return false;
	if (s[0] == '.' && (s[1] == 0 || (s[1] == '.' && s[2] == 0))) return false;
	for (; *s; s++)
		if (*s == '/') return false;
	return true;
}

bool sb_path_join(strbuf *sb, const char *dir, const char *name)
{
	if (!name_component_ok(name)) { sb->overflow = true; return false; }
	sb_reset(sb);
	sb_puts(sb, dir);
	if (sb->len == 0 || sb->buf[sb->len - 1] != '/') sb_putc(sb, '/');
	sb_puts(sb, name);
	return sb_ok(sb);
}


