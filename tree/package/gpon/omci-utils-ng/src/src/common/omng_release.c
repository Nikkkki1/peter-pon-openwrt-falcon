/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_release.c — THE reader of the image's release files (omng_release.h: the syntax, strict os-release(5)). */
#include "omng_release.h"
#include "io/io.h"
#include <string.h>

/* the characters a POSIX shell word needs no quoting for (Python shlex's safe set) */
static bool word_char(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c && strchr("_@%+=:,./-", c));
}

/* one VALUE (v[0..n), the line without its newline) into out: true when well-formed and it fits */
static bool value(const char *v, size_t n, char *out, size_t cap)
{
	size_t o = 0, i;
	if (!cap) return false;
	if (n && v[0] == '\'') {
		for (i = 1; i < n && v[i] != '\''; i++) {
			if (o + 1 >= cap) return false;
			out[o++] = v[i];
		}
		if (i != n - 1) return false;             /* no closing quote, or something after it */
	} else if (n && v[0] == '"') {
		for (i = 1; i < n && v[i] != '"'; i++) {
			char c = v[i];
			if (c == '$' || c == '`') return false;
			if (c == '\\' && i + 1 < n) {
				char d = v[i + 1];
				if (d == '"' || d == '\\' || d == '$' || d == '`') {
					c = d;
					i++;
				}
			}
			if (o + 1 >= cap) return false;
			out[o++] = c;
		}
		if (i != n - 1) return false;
	} else {
		for (i = 0; i < n; i++) {
			if (!word_char(v[i])) return false;
			if (o + 1 >= cap) return false;
			out[o++] = v[i];
		}
	}
	out[o] = 0;
	return true;
}

bool omng_release_parse(const char *text, size_t len, const char *key, char *out, size_t cap)
{
	size_t kl = strlen(key), p = 0;
	bool found = false;
	if (!cap) return false;
	out[0] = 0;
	while (p < len) {
		const char *l = text + p;
		const char *nl = memchr(l, '\n', len - p);
		size_t n = nl ? (size_t)(nl - l) : len - p;
		p += n + (nl ? 1 : 0);
		if (!n || l[0] == '#') continue;
		if (n <= kl || memcmp(l, key, kl) || l[kl] != '=') continue;
		/* the requested key: the LAST assignment counts, a malformed one makes it absent */
		found = value(l + kl + 1, n - kl - 1, out, cap);
		if (!found) out[0] = 0;
	}
	return found;
}

#if defined(__mips__)
static bool key_char(char c, bool first)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || (!first && c >= '0' && c <= '9');
}

/* the file read is the programs' (lib/io is MIPS-only, as omng_unitsnap.c's system half); the parser above also builds for the
 * host tests */
bool omng_release_get(const char *path, const char *key, char *out, size_t cap)
{
	char buf[OMNG_RELEASE_MAX];
	long n;
	size_t i;
	if (!cap) return false;
	out[0] = 0;
	for (i = 0; key[i]; i++)
		if (!key_char(key[i], i == 0)) return false;
	if (!i) return false;
	n = io_read_file(path, buf, sizeof buf);
	if (n < 0) return false;
	return omng_release_parse(buf, (size_t)n, key, out, cap);
}
#endif
