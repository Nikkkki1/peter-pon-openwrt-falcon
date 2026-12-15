/* SPDX-License-Identifier: GPL-2.0-only */
/* mtd.c — see mtd.h. PURE (the /proc/mtd rows, mtdparts=, the slot names) + SYS (mtd_erase, MIPS). */
#include "mtd/mtd.h"
#include <string.h>

_Static_assert(sizeof(struct mtdio_info) == 32, "mtd_info_user is 32 bytes on o32");
_Static_assert(sizeof(struct mtdio_erase) == 8, "erase_info_user is 8 bytes");

/* ------------------------------------------------------------------------------------------------- /proc/mtd */
/* one line [p, e) -> a row; false when the line is not "mtdN: <hex> <hex> \"<printable name, < 32>\"" */
static bool row_parse(const char *p, const char *e, struct mtd_row *r)
{
	u64 v;
	if (e - p < 4 || memcmp(p, "mtd", 3)) return false;
	p += 3;
	v = 0;
	const char *d = p;
	while (p < e && *p >= '0' && *p <= '9' && v <= 0xffffffffull) v = v * 10 + (u64)(*p++ - '0');
	if (p == d || v > 0xffffffffull || p == e || *p != ':') return false;
	r->idx = (u32)v;
	p++;
	for (int f = 0; f < 2; f++) {                                       /* size, erasesize */
		if (p == e || *p != ' ') return false;
		while (p < e && *p == ' ') p++;
		v = 0;
		d = p;
		while (p < e && v <= 0xffffffffull) {
			char c = *p;
			int x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
			if (x < 0) break;
			v = v << 4 | (u64)x;
			p++;
		}
		if (p == d || v > 0xffffffffull) return false;
		if (f == 0) r->size = (u32)v;
		else r->erasesize = (u32)v;
	}
	if (p == e || *p != ' ') return false;
	while (p < e && *p == ' ') p++;
	if (p == e || *p != '"') return false;
	const char *q = ++p;
	while (p < e && *p != '"') {
		if ((unsigned char)*p < 0x20 || (unsigned char)*p > 0x7e) return false;   /* not a name a caller can ask for */
		p++;
	}
	if (p == e || (size_t)(p - q) >= sizeof r->name) return false;
	memcpy(r->name, q, (size_t)(p - q));
	r->name[p - q] = 0;
	r->offset = -1;
	return true;
}

/* the next line of [*pp, end): [*ls, *le); false at the end */
static bool next_line(const char **pp, const char *end, const char **ls, const char **le)
{
	const char *p = *pp;
	if (p >= end || !*p) return false;
	const char *e = p;
	while (e < end && *e && *e != '\n') e++;
	*ls = p;
	*le = e;
	*pp = e < end && *e == '\n' ? e + 1 : end;
	return true;
}

u32 mtd_rows(const char *text, size_t len, struct mtd_row *r, u32 cap)
{
	u32 n = 0;
	struct mtd_row x;
	const char *p = text, *end = text + len, *ls, *le;
	while (text && next_line(&p, end, &ls, &le))
		if (row_parse(ls, le, &x)) {
			if (n < cap) r[n] = x;
			n++;
		}
	return n;
}

int mtd_row_find(const struct mtd_row *r, u32 n, const char *name)
{
	int hit = -1;
	for (u32 i = 0; i < n; i++) {
		if (strcmp(r[i].name, name)) continue;
		if (hit >= 0) return -2;
		hit = (int)i;
	}
	return hit;
}

bool mtd_name_of(const char *text, size_t len, u32 idx, char *name, size_t cap)
{
	struct mtd_row x, hit;
	bool found = false;
	const char *p = text, *end = text + len, *ls, *le;
	while (text && next_line(&p, end, &ls, &le)) {
		if (!row_parse(ls, le, &x) || x.idx != idx) continue;
		if (found) return false;                                        /* two rows for one mtdN: no answer */
		hit = x;
		found = true;
	}
	size_t l = found ? strlen(hit.name) : 0;
	if (!found || l >= cap) return false;
	memcpy(name, hit.name, l + 1);
	return true;
}

int mtd_slot_by_names(const struct mtd_row *r, u32 n)
{
	int l = mtd_row_find(r, n, "linux"), i0 = mtd_row_find(r, n, "image0"), i1 = mtd_row_find(r, n, "image1");
	if (l < 0 || i0 == -2 || i1 == -2) return -1;
	if (i1 >= 0 && i0 == -1) return 0;
	if (i0 >= 0 && i1 == -1) return 1;
	return -1;
}

/* ------------------------------------------------------------------------------------------------- mtdparts= */
const char *mtdparts_value(const char *cmdline, size_t len, size_t *vlen)
{
	static const char key[] = "mtdparts=";
	const size_t kl = sizeof key - 1;
	const char *val = NULL, *p = cmdline, *end = cmdline + len;
	*vlen = 0;
	while (cmdline && p < end && *p) {
		while (p < end && (*p == ' ' || *p == '\t' || *p == '\n')) p++;
		const char *w = p;
		while (p < end && *p && *p != ' ' && *p != '\t' && *p != '\n') p++;
		if ((size_t)(p - w) >= kl && !memcmp(w, key, kl)) {
			val = w + kl;
			*vlen = (size_t)(p - val);
		}
	}
	return val;
}

/* <decimal | 0x hex>[kKmMgG] at [*pp, e) -> *out; false when no digits or the value passes 2^40 (1 TiB: no flash here) */
static bool mp_number(const char **pp, const char *e, u64 *out)
{
	const char *p = *pp, *d;
	u64 v = 0;
	if (e - p > 2 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
		p += 2;
		d = p;
		for (; p < e; p++) {
			char c = *p;
			int x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
			if (x < 0) break;
			v = v << 4 | (u64)x;
			if (v > (1ull << 40)) return false;
		}
	} else {
		d = p;
		for (; p < e && *p >= '0' && *p <= '9'; p++) {
			v = v * 10 + (u64)(*p - '0');
			if (v > (1ull << 40)) return false;
		}
	}
	if (p == d) return false;
	unsigned sh = 0;
	if (p < e && (*p == 'k' || *p == 'K')) sh = 10;
	else if (p < e && (*p == 'm' || *p == 'M')) sh = 20;
	else if (p < e && (*p == 'g' || *p == 'G')) sh = 30;
	if (sh) p++;
	if (v > (1ull << 40) >> sh) return false;
	*out = v << sh;
	*pp = p;
	return true;
}

static bool lit(const char **pp, const char *e, const char *s)
{
	size_t l = strlen(s);
	if ((size_t)(e - *pp) < l || memcmp(*pp, s, l)) return false;
	*pp += l;
	return true;
}

/* one device's partition list [p, e) -> p[]; count or -1 */
static int parts_parse(const char *p, const char *e, struct mtdparts_part *out, u32 cap)
{
	u32 n = 0;
	u64 off = 0;
	if (p == e) return -1;
	while (p < e) {
		struct mtdparts_part x;
		memset(&x, 0, sizeof x);
		if (*p == '-') { x.rest = true; p++; }
		else if (!mp_number(&p, e, &x.size)) return -1;
		if (p < e && *p == '@') {
			p++;
			if (!mp_number(&p, e, &off)) return -1;
		}
		x.offset = off;
		if (p < e && *p == '(') {
			const char *q = ++p;
			while (p < e && *p != ')') {
				if ((unsigned char)*p < 0x20 || (unsigned char)*p > 0x7e) return -1;
				p++;
			}
			if (p == e || (size_t)(p - q) >= sizeof x.name) return -1;
			memcpy(x.name, q, (size_t)(p - q));
			p++;
		}
		x.ro = lit(&p, e, "ro");
		lit(&p, e, "lk");
		lit(&p, e, "slc");
		if (n == cap) return -1;
		out[n++] = x;
		off += x.size;
		if (p == e) break;
		if (*p != ',' || x.rest) return -1;                             /* garbage, or a partition after the rest */
		p++;
		if (p == e) return -1;
	}
	return (int)n;
}

int mtdparts_parse(const char *val, size_t len, struct mtdparts_part *p, u32 cap)
{
	const char *v = val, *end = val + len, *pick = NULL, *pick_e = NULL;
	u32 ndev = 0;
	bool sflash = false;
	if (!val) return -1;
	while (v < end) {
		const char *s = v;
		while (s < end && *s != ';') s++;
		const char *c = memchr(v, ':', (size_t)(s - v));
		if (!c || c == v) return -1;                                    /* "<mtd-id>:" */
		ndev++;
		if (!sflash && c - v == 6 && !memcmp(v, "sflash", 6)) {
			pick = c + 1;
			pick_e = s;
			sflash = true;
		} else if (!sflash && ndev == 1) {
			pick = c + 1;
			pick_e = s;
		}
		v = s < end ? s + 1 : s;
	}
	if (!pick || (!sflash && ndev != 1)) return -1;
	return parts_parse(pick, pick_e, p, cap);
}

int mtdparts_find(const struct mtdparts_part *p, int n, const char *name)
{
	int hit = -1;
	for (int i = 0; i < n; i++) {
		if (strcmp(p[i].name, name)) continue;
		if (hit >= 0) return -2;
		hit = i;
	}
	return hit;
}

/* ------------------------------------------------------------------------------------------------- the erase */
#if defined(__mips__)
#include "io/io.h"
#include "parse/parse.h"
#include <errno.h>
#include <stdio.h>
#include <sys/ioctl.h>

int mtd_rows_load(const char *root, struct mtd_row *r, u32 cap, char *buf, size_t bufcap)
{
	char p[96], line[32];
	snprintf(p, sizeof p, "%s/proc/mtd", root);
	long n = io_read_file(p, buf, bufcap);
	if (n < 0) return (int)n;
	u32 total = mtd_rows(buf, (size_t)n, r, cap);
	for (u32 i = 0; i < total && i < cap; i++) {
		s64 off;
		snprintf(p, sizeof p, "%s/sys/class/mtd/mtd%u/offset", root, r[i].idx);
		if (io_read_file(p, line, sizeof line) > 0 && !parse_s64(line, NULL, 10, &off) && off >= 0) r[i].offset = off;
	}
	return (int)total;
}

int mtd_erase(int fd, u32 start, u32 len, bool unlock)
{
	struct mtdio_erase ei = { start, len };
	if (unlock) {
		int lk = ioctl(fd, MTDIO_ISLOCKED, &ei);
		if (lk > 0 && ioctl(fd, MTDIO_UNLOCK, &ei)) return -errno;
	}
	return ioctl(fd, MTDIO_ERASE, &ei) < 0 ? -errno : 0;
}
#endif
