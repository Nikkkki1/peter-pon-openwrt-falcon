/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_stall.h"
#include "str/str.h"
#include <string.h>

static const char *skip_sp(const char *s)
{
	while (*s == ' ' || *s == '\t') s++;
	return s;
}

/* hex digits at s (an optional 0x); *ok = at least one digit */
static unsigned long hexul(const char **ps, bool *ok)
{
	const char *s = *ps;
	unsigned long v = 0;
	*ok = false;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
	for (;; s++) {
		int d;
		if (*s >= '0' && *s <= '9') d = *s - '0';
		else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
		else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
		else break;
		v = (v << 4) | (unsigned long)d;
		*ok = true;
	}
	*ps = s;
	return v;
}

static unsigned long decul(const char **ps, bool *ok)
{
	const char *s = *ps;
	unsigned long v = 0;
	*ok = false;
	while (*s >= '0' && *s <= '9') {
		v = v * 10u + (unsigned long)(*s++ - '0');
		*ok = true;
	}
	*ps = s;
	return v;
}

bool cs_map_parse(const char *line, struct cs_map *m, bool *exec, bool *stack)
{
	bool ok;
	const char *s = line;
	memset(m, 0, sizeof *m);
	*exec = *stack = false;
	m->lo = hexul(&s, &ok);
	if (!ok || *s++ != '-') return false;
	m->hi = hexul(&s, &ok);
	if (!ok || *s++ != ' ' || m->hi <= m->lo) return false;
	if (!s[0] || !s[1] || !s[2] || !s[3] || s[4] != ' ') return false;
	/* code = executable and NOT writable: this uClibc userland runs with executable stacks, so the main stack and the
	 * threads' stacks are rwx — a word pointing there is a stack address (data), not a return address */
	*exec = s[2] == 'x' && s[1] != 'w';
	s += 5;
	m->off = hexul(&s, &ok);
	if (!ok || *s++ != ' ') return false;
	while (*s && *s != ' ') s++;                    /* dev */
	s = skip_sp(s);
	(void)decul(&s, &ok);                           /* inode */
	if (!ok) return false;
	s = skip_sp(s);
	u32 len = 0;
	while (s[len] && s[len] != '\n') len++;
	if (!len) {
		strlcpy(m->name, "[anon]", sizeof m->name);
		return true;
	}
	const char *b = s;
	for (u32 i = 0; i < len; i++)
		if (s[i] == '/') b = s + i + 1;
	u32 bl = (u32)(s + len - b);
	if (bl >= sizeof m->name) bl = sizeof m->name - 1;
	memcpy(m->name, b, bl);
	m->name[bl] = 0;
	*stack = strncmp(s, "[stack", 6) == 0;
	return true;
}

bool cs_addr(strbuf *sb, const struct cs_map *m, u32 n, unsigned long a)
{
	for (u32 i = 0; i < n; i++)
		if (a >= m[i].lo && a < m[i].hi) {
			sb_printf(sb, "%s+0x%lx", m[i].name, a - m[i].lo + m[i].off);
			return true;
		}
	return false;
}

bool cs_stat_parse(const char *line, struct cs_stat *st)
{
	const char *p = strrchr(line, ')');
	bool ok = true, k;
	memset(st, 0, sizeof *st);
	if (!p || p[1] != ' ') return false;
	p += 2;
	st->state = *p;
	if (!*p) return false;
	/* field 3 is index 0 */
	for (u32 idx = 0; idx <= 38 && *p; idx++) {
		const char *t = p;
		if (idx == 11 || idx == 12 || idx == 36 || idx == 37 || idx == 38) {
			bool neg = *t == '-';
			if (neg) t++;
			unsigned long v = decul(&t, &k);
			if (!k) ok = false;
			if (idx == 11) st->utime = v;
			else if (idx == 12) st->stime = v;
			else if (idx == 36) st->cpu = neg ? -(int)v : (int)v;
			else if (idx == 37) st->rtprio = v;
			else st->policy = v;
			if (idx == 38) return ok;
		}
		while (*p && *p != ' ') p++;
		while (*p == ' ') p++;
	}
	return false;
}

bool cs_syscall_parse(const char *line, long *nr, unsigned long *sp, unsigned long *pc)
{
	unsigned long w[9];
	u32 n = 0;
	bool ok, neg;
	const char *s = skip_sp(line);
	neg = *s == '-';
	if (neg) s++;
	unsigned long v = decul(&s, &ok);
	if (!ok) return false;
	*nr = neg ? -(long)v : (long)v;
	for (;;) {
		s = skip_sp(s);
		if (!*s || *s == '\n') break;
		if (n >= 9) return false;
		w[n++] = hexul(&s, &ok);
		if (!ok) return false;
	}
	if (!((n == 8 && !neg) || (n == 2 && neg))) return false;
	*sp = w[n - 2];
	*pc = w[n - 1];
	return true;
}

u32 cs_scan(strbuf *sb, const unsigned long *w, u32 n, const struct cs_map *m, u32 nm, u32 max, const char *indent)
{
	u32 got = 0;
	for (u32 i = 0; i < n && got < max; i++) {
		bool in = false;
		for (u32 j = 0; j < nm && !in; j++) in = w[i] >= m[j].lo && w[i] < m[j].hi;
		if (!in) continue;
		sb_puts(sb, got % 4 == 0 ? (got ? "\n" : "") : " ");
		if (got % 4 == 0) sb_puts(sb, indent);
		cs_addr(sb, m, nm, w[i]);
		got++;
	}
	if (got) sb_putc(sb, '\n');
	return got;
}
