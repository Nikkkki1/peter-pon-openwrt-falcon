/* SPDX-License-Identifier: GPL-2.0-only */
/* cli_join.c — the vendor CLIs' argument join and the driver status text's PLOAM state (PURE: host and MIPS). The join's rule
 * and its bounds: gpon.h "the CLI text". */
#include "base/base.h"
#include "gpon/gpon.h"
#include "parse/parse.h"
#include <string.h>

void gpon_join_init(struct gpon_join *j, char *buf, u32 cap, u32 bound)
{
	j->buf = buf;
	j->cap = cap;
	j->bound = bound < cap ? bound : cap - 1u;
	j->len = j->total = j->words = 0;
	buf[0] = 0;
}

void gpon_join_word(struct gpon_join *j, const char *w, u32 n)
{
	j->words++;
	j->total += n + 1u;                     /* the +1 is the trailing space, counted for a dropped word too */
	if (j->total >= j->bound || j->len + n + 2u > j->cap)
		return;                         /* past the bound: this word and (the total only grows) every later one */
	memcpy(j->buf + j->len, w, n);
	j->len += n;
	j->buf[j->len++] = ' ';
	j->buf[j->len] = 0;
}

u32 gpon_cli_args(char *buf, u32 cap, u32 bound, int n, char *const *words)
{
	if (n <= 0) {
		memcpy(buf, "help", 5);         /* vendor: strcat(buf, "help"), no trailing space */
		return 4;
	}
	struct gpon_join j;
	gpon_join_init(&j, buf, cap, bound);
	for (int i = 0; i < n; i++)
		gpon_join_word(&j, words[i], (u32)strlen(words[i]));
	return j.len;
}

int gpon_onu_status_state(const char *text)
{
	const char *p = strstr(text, "current state = "), *e;
	u32 v;
	if (!p) return -1;
	p += 16;
	if (parse_u32(p, &e, 10, &v) || e == p || v > 255) return -1;
	return (int)v;
}
