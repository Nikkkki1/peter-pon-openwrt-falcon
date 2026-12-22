/* SPDX-License-Identifier: GPL-2.0-only */
#include "omng_ubus.h"
#include "proc/proc.h"
#include "json/json.h"
#include <string.h>
#include <stdio.h>
#include <sys/wait.h>
extern char **environ;                 /* POSIX: the program declares it (musl: <unistd.h> only with _GNU_SOURCE) */

int omng_ubus_call_ex(const char *obj, const char *method, const char *json, u32 secs, char *out, u32 cap, bool quiet, u32 *len,
		      bool *truncated, int *spawn_err)
{
	char s[12];
	const char *argv[] = { OMNG_UBUS_BIN, "-t", s, "call", obj, method, json, NULL };
	int st = 1 << 30;
	bool cut = false;
	long r;
	snprintf(s, sizeof s, "%u", secs);
	/* lib/proc's capture with this process's environment; the wait is ubus's own -t, then 15 s more */
	r = proc_capture_ex(argv, (const char *const *)environ, quiet ? PROC_NULL : PROC_INHERIT, out, cap,
			    (int)(secs * 1000u + 15000u), &st, &cut);
	if (len) *len = r > 0 ? (u32)r : 0u;
	if (truncated) *truncated = cut;
	if (spawn_err) *spawn_err = st == 1 << 30 && r < 0 ? (int)-r : 0;   /* nothing ran: why */
	if (st == 1 << 30) return -1;
	if (r < 0) return (int)r;
	return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

int omng_ubus_call(const char *obj, const char *method, const char *json, u32 secs, char *out, u32 cap, bool quiet)
{
	return omng_ubus_call_ex(obj, method, json, secs, out, cap, quiet, NULL, NULL, NULL);
}

/* the value after `"key"`, `:` and blanks: a pointer to its first byte, or NULL. A key inside a string value cannot match:
 * there every quote is escaped, so `"key"` is never followed by `:` there (a `\"key\":` reads as `"key\"`). */
static const char *member_at(const char *doc, const char *key)
{
	u32 kl = (u32)strlen(key);
	const char *p = doc;
	while ((p = strchr(p, '"'))) {
		const char *q = p + 1;
		if (!strncmp(q, key, kl) && q[kl] == '"') {
			q += kl + 1;
			while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
			if (*q == ':') {
				q++;
				while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') q++;
				return q;
			}
		}
		p++;
	}
	return NULL;
}

long omng_json_member_str(const char *doc, const char *key, char *out, u32 cap)
{
	const char *p = member_at(doc, key);
	u32 n = 0;
	if (!p || *p != '"' || !cap) return -1;
	p++;
	while (*p && *p != '"') {
		u32 c = (u8)*p++;
		if (c == '\\') {
			char e = *p++;
			if (!e) break;
			c = e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : (u8)e;
			if (e == 'u') {
				char b[4];
				u32 used = 0, nb = jv_esc_utf8(p, p + strnlen(p, 10), b, &used);
				if (!nb) {   /* a bad escape: what was copied stays a string (as lib/json jv_str) */
					out[n] = 0;
					return -1;
				}
				if (n + nb < cap) {
					memcpy(out + n, b, nb);
					n += nb;
				}
				p += used;
				continue;
			}
		}
		if (n + 1 < cap) out[n++] = (char)c;
	}
	out[n] = 0;
	return (long)n;
}

bool omng_json_member_u32(const char *doc, const char *key, u32 *v)
{
	const char *p = member_at(doc, key);
	u32 x = 0;
	if (!p || *p < '0' || *p > '9') return false;
	while (*p >= '0' && *p <= '9') x = x * 10u + (u32)(*p++ - '0');
	*v = x;
	return true;
}

void omng_json_raw(strbuf *sb, const char *s, u32 n)
{
	static const char hex[] = "0123456789abcdef";
	u32 i;
	sb_putc(sb, '"');
	for (i = 0; i < n; i++) {
		u8 c = (u8)s[i];
		if (c == '"' || c == '\\') {
			sb_putc(sb, '\\');
			sb_putc(sb, (char)c);
		} else if (c == '\n') {
			sb_puts(sb, "\\n");
		} else if (c == '\t') {
			sb_puts(sb, "\\t");
		} else if (c == '\r') {
			sb_puts(sb, "\\r");
		} else if (c < 0x20) {
			sb_puts(sb, "\\u00");
			sb_putc(sb, hex[c >> 4]);
			sb_putc(sb, hex[c & 15u]);
		} else {
			sb_putc(sb, (char)c);
		}
	}
	sb_putc(sb, '"');
}
