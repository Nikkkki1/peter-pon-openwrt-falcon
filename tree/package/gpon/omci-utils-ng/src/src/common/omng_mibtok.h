/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_MIBTOK_H
#define OMNG_MIBTOK_H

#include "base/base.h"
#include <string.h>

#define OMNG_MIBTOK_MAX 255u   /* the vendor decoder's tmp[255]: a decoded length reaching 255 is an error */
#define OMNG_MIBTOK_LINE_CAP 1024u

struct omng_mibtok_state {
	char *end;        /* the end of the last token */
	char *real_end;   /* the last character of the line */
};

/* ONE LINE of text[0..len) from pos (a u32 lvalue, advanced) into buf (OMNG_MIBTOK_LINE_CAP bytes): up to and with its '\n', at most
 * OMNG_MIBTOK_LINE_CAP - 1 bytes, NUL-terminated; n (a u32 lvalue) = the bytes read (omcid_mibfile.c load_text's loop). A statement
 * macro, not a function: omcid's loop compiles to the bytes it compiled to before this home (an inline function's pointer to pos
 * reorders one instruction) */
#define OMNG_MIBTOK_GETLINE(text, len, pos, buf, n)                                  \
	do {                                                                         \
		(n) = 0;                                                             \
		while ((pos) < (len) && (n) < OMNG_MIBTOK_LINE_CAP - 1) {            \
			char c_ = (text)[(pos)++];                                   \
			(buf)[(n)++] = c_;                                           \
			if (c_ == '\n')                                              \
				break;                                               \
		}                                                                    \
		(buf)[(n)] = 0;                                                      \
	} while (0)

#define OMNG_MIBTOK_CUT(buf, len)                                                    \
	do {                                                                         \
		for (char *p_ = (buf); *p_; p_++)                                    \
			if (*p_ == '#') {                                            \
				*p_ = 0;                                             \
				break;                                               \
			}                                                            \
		(len) = (u32)strlen(buf);                                            \
		if ((len) >= 2) {                                                    \
			if ((buf)[(len) - 1] == '\n')                                \
				(buf)[(len) - 1] = 0;                                \
			if ((buf)[(len) - 2] == '\r')                                \
				(buf)[(len) - 2] = 0;                                \
		}                                                                    \
	} while (0)

__attribute__((unused)) static char *omng_mibtok_next(struct omng_mibtok_state *st, char *s)
{
	char *begin, *p;
	char closing = ' ';
	if (s) {
		begin = s;
		st->real_end = s + strlen(s) - 1;
	} else {
		begin = st->end + 1;
	}
	if (begin > st->real_end)
		return NULL;
	while (*begin == ' ')
		begin++;
	if (*begin == '\'' || *begin == '"') {
		closing = *begin;
		begin++;
	}
	for (p = begin; *p; p++) {
		if (*p == closing || p[1] == 0) {
			if (*p == closing)
				*p = 0;
			if (p[1] == 0) {
				p++;
				*p = 0;
			}
			st->end = p;
			break;
		}
	}
	return begin;
}

/* Writes the decoded bytes back over tok (+ NUL); *out_len = decoded length. Returns 0, or -1 = "Can't parse token".
 * \xHH: strtoul("0xHH", 0, 16) — a non-hex digit stops the conversion. */
static inline int omng_mibtok_decode(char *tok, u32 *out_len)
{
	char tmp[OMNG_MIBTOK_MAX];
	u32 pos = 0;
	char *p = tok;
	while (*p) {
		if (pos == OMNG_MIBTOK_MAX)
			return -1;
		if (*p == '\\') {
			if (!p[1])
				break;
			if (p[1] == '0') {
				tmp[pos] = 0;
				p += 2;
			} else if (p[1] == 's') {
				tmp[pos] = ' ';
				p += 2;
			} else if (p[1] == 'x') {
				int h, l;
				if (!p[2] || !p[3])
					break;
				h = hex_digit(p[2]);
				l = hex_digit(p[3]);
				tmp[pos] = (char)(h < 0 ? 0 : l < 0 ? h : h * 16 + l);
				p += 4;
			} else {
				return -1;
			}
		} else {
			tmp[pos] = *p;
			p++;
		}
		pos++;
	}
	if (pos == OMNG_MIBTOK_MAX)
		return -1;
	memcpy(tok, tmp, pos);
	tok[pos] = 0;
	*out_len = pos;
	return 0;
}

#endif
