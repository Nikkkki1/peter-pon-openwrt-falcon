/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_FLASHBAD_H
#define OMNG_FLASHBAD_H

#include <stdbool.h>

#define OMNG_FLASH_BAD_VAR "flash_bad"

/* the entry [p, e) names slot s: "image<s>" alone or followed by ':' */
static inline bool omng_flash_bad_entry(const char *p, const char *e, int s)
{
	return e - p >= 6 && p[0] == 'i' && p[1] == 'm' && p[2] == 'a' && p[3] == 'g' && p[4] == 'e' && p[5] == (char)('0' + s) &&
	       (e - p == 6 || p[6] == ':');
}

/* does the value v retire slot s (0 / 1)? NULL / "" = no */
static inline bool omng_flash_bad_names(const char *v, int s)
{
	if (!v || (s != 0 && s != 1)) return false;
	for (const char *p = v; *p;) {
		while (*p == ' ' || *p == '\t') p++;
		const char *e = p;
		while (*e && *e != ' ' && *e != '\t') e++;
		if (e > p && omng_flash_bad_entry(p, e, s)) return true;
		p = e;
	}
	return false;
}

#endif
