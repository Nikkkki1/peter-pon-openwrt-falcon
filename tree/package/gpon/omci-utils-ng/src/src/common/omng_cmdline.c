/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_cmdline.c — the kernel command line as the vendor scripts' awk line reads it (omng_cmdline.h). */
#include "omng_cmdline.h"
#include <string.h>

bool omng_cmdline_get(const char *cmdline, const char *key, char *out, size_t cap)
{
	size_t o = 0, kl = strlen(key);
	bool found = false;
	if (!cap) return false;
	out[0] = 0;
	if (!cmdline) return false;
	for (const char *p = cmdline;;) {
		const char *sp = strchr(p, ' ');
		size_t n = sp ? (size_t)(sp - p) : strlen(p);     /* one record (RS=" "; the last one keeps its newline) */
		const char *eq = memchr(p, '=', n);
		size_t f1 = eq ? (size_t)(eq - p) : n;
		if (f1 == kl && !memcmp(p, key, kl)) {
			found = true;
			if (eq) {
				const char *b = eq + 1, *e = p + n;
				const char *eq2 = memchr(b, '=', (size_t)(e - b));
				if (eq2) e = eq2;
				for (; b < e && o + 1 < cap; b++) out[o++] = *b;
			}
			if (o + 1 < cap) out[o++] = '\n';                /* print's newline ("KEY" alone: $2 is "" — an empty line) */
		}
		if (!sp) break;
		p = sp + 1;
	}
	while (o && out[o - 1] == '\n') o--;                     /* $(…) */
	out[o] = 0;
	return found;
}
