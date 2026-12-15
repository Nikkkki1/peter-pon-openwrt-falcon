/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_fwfmt.c — an OLT-pushed image's version from its container, and the shape scan (interface, the table and the measurement
 * it rests on: omcid_fwfmt.h). Everything here only READS the bytes it is handed. */
#include "omcid_fwfmt.h"
#include <string.h>
#include <stddef.h>

/* ⛔ No write, exec or ioctl primitive below this line */
#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat write pwrite fwrite unlink rename truncate ftruncate ioctl
#pragma GCC poison mkdir rmdir

static bool prn(u8 c) { return c >= 0x21u && c <= 0x7eu; }
static bool alnum(u8 c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static char cls(u8 c) { return c >= 'A' && c <= 'Z' ? 'A' : c >= 'a' && c <= 'z' ? 'a' : c >= '0' && c <= '9' ? 'd' : (char)c; }

static void put_ver(struct omcid_fwver *r, const u8 *v, u32 n, u8 fmt, u8 src)
{
	memset(r->version, 0, sizeof r->version);
	memcpy(r->version, v, n > OMCID_FWVER_LEN ? OMCID_FWVER_LEN : n);
	r->format = fmt;
	r->source = src;
	r->why = OMCID_FWVER_WHY_NONE;
}

/* ================================================================================ the table */
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static bool dig(const char *p, u32 n) { for (u32 i = 0; i < n; i++) if (p[i] < '0' || p[i] > '9') return false; return true; }

/* HWNP: header 36 B (items u32 LE at 20, product list u16 LE at 26, item size u32 LE at 28) + the product list + the items */
static bool hwnp(const u8 *h, u32 hn, struct omcid_fwver *r)
{
	u32 n, pl, isz;
	if (hn < 36u || memcmp(h, "HWNP", 4))
		return false;
	n = le32(h + 20);
	pl = (u32)h[26] | (u32)h[27] << 8;
	isz = le32(h + 28);
	if (!n || n > OMCID_FWFMT_HWNP_ITEMS || pl > 4096u || isz != 360u)
		return false;
	r->format = OMCID_FWVER_FMT_HWNP;
	r->why = OMCID_FWVER_WHY_NO_FIELD;
	for (u32 i = 0; i < n; i++) {
		u32 o = 36u + pl + i * 360u + 288u, k = 0;
		const char *v = (const char *)h + o;
		if (o + 64u > hn)
			return false;
		while (k < 63u && h[o + k])
			k++;
		if (!k)
			continue;
		for (u32 j = 0; j < k && j < sizeof r->release - 1u; j++)
			r->release[j] = prn(h[o + j]) || h[o + j] == ' ' ? (char)h[o + j] : '?';
		/* V<d>00R<ddd>C<dd>SPC<ddd> (17 characters) -> V<d>R<ddd>C<dd>S<ddd> (13) */
		if (k >= 17u && v[0] == 'V' && v[1] >= '1' && v[1] <= '9' && v[2] == '0' && v[3] == '0' && v[4] == 'R' && dig(v + 5, 3) &&
		    v[8] == 'C' && dig(v + 9, 2) && v[11] == 'S' && v[12] == 'P' && v[13] == 'C' && dig(v + 14, 3)) {
			u8 d[13] = { 'V', (u8)v[1], 'R', (u8)v[5], (u8)v[6], (u8)v[7], 'C', (u8)v[9], (u8)v[10], 'S', (u8)v[14], (u8)v[15],
				     (u8)v[16] };
			put_ver(r, d, sizeof d, OMCID_FWVER_FMT_HWNP, OMCID_FWVER_SRC_HWNP_DERIVED);
			r->derived = true;
			return true;
		}
		r->why = OMCID_FWVER_WHY_NOT_DERIVED;
		return false;
	}
	return false;
}

struct hdrfmt {
	u8 fmt;
	u8 mlen;
	u8 magic[9];
	u16 off[3];
	const char *term;   /* the field's terminators besides NUL */
	bool after_us;      /* the version is the part after the field's last '_' */
};
static const struct hdrfmt g_hdr[] = {
	{ OMCID_FWVER_FMT_ZTE,       8, { 0x99, 0x99, 0x99, 0x99, 0x44, 0x44, 0x44, 0x44 }, { 36, 76, 292 }, "", false },
	{ OMCID_FWVER_FMT_COPYRIGHT, 9, { 'C', 'o', 'p', 'y', 'r', 'i', 'g', 'h', 't' },    { 124, 160, 0 }, "", false },
	{ OMCID_FWVER_FMT_HDR2,      4, { 'H', 'D', 'R', '2' },                             { 48, 0, 0 },    "\n", false },
	{ OMCID_FWVER_FMT_G7220,     8, { 0x01, 0x00, 0x64, 0xaa, 0x78, 0x56, 0x34, 0x12 }, { 8208, 0, 0 },  "\n", false },
	{ OMCID_FWVER_FMT_VSOL,      8, { 0xa0, 0x00, 0x00, 0x03, 0x80, 0x00, 0x00, 0x00 }, { 68, 0, 0 },    "", false },
	{ OMCID_FWVER_FMT_MSTC,      8, { '6', 0, 0, 0, 'M', 'S', 'T', 'C' },               { 174, 0, 0 },   "", true },
};

/* a NUL- (or term-) ended text field of at most 14 bytes at o; MitraStar's: up to 40 bytes, the part after the last '_' */
static bool hdr_field(const u8 *h, u32 hn, const struct hdrfmt *f, u32 o, struct omcid_fwver *r)
{
	u32 e = o, lim = f->after_us ? 40u : OMCID_FWVER_LEN, us = 0;
	if (!o || o >= hn)
		return false;
	while (e < hn && e - o <= lim && h[e] && !strchr(f->term, (char)h[e]))
		e++;
	if (e >= hn || e - o == 0 || e - o > lim)
		return false;
	for (u32 i = o; i < e; i++) {
		if (!prn(h[i]))
			return false;
		if (h[i] == '_')
			us = i + 1u;
	}
	if (f->after_us) {
		if (!us || e - us == 0 || e - us > OMCID_FWVER_LEN)
			return false;
		o = us;
	}
	put_ver(r, h + o, e - o, f->fmt, OMCID_FWVER_SRC_HEADER_FIELD);
	return true;
}

/* the held tail: image bytes [t0, pos) with t0 = size - TAIL (or 0) */
static const u8 *tail_of(const struct omcid_fwfmt_scan *s, u32 *n)
{
	u32 t0 = s->size > OMCID_FWFMT_TAIL ? s->size - OMCID_FWFMT_TAIL : 0u;
	*n = s->pos > t0 ? s->pos - t0 : 0u;
	return s->tail;
}

/* Sercomm: the printable run (4..14) that ends the image, after a non-printable byte */
static bool sercomm(const struct omcid_fwfmt_scan *s, struct omcid_fwver *r)
{
	u32 n, i;
	const u8 *t = tail_of(s, &n);
	if (s->pos < s->size || n < 15u)
		return false;
	i = n;
	while (i > 0 && prn(t[i - 1]) && n - i <= OMCID_FWVER_LEN)
		i--;
	if (!i || n - i < 4u || n - i > OMCID_FWVER_LEN || prn(t[i - 1]))
		return false;
	put_ver(r, t + i, n - i, OMCID_FWVER_FMT_SERCOMM, OMCID_FWVER_SRC_TAIL);
	return true;
}

/* D-Link: the last " -- " of the tail; the token before it, back to a non-printable byte; the part after its last '_' */
static bool dlink(const struct omcid_fwfmt_scan *s, struct omcid_fwver *r)
{
	u32 n, k, j, us = 0;
	const u8 *t = tail_of(s, &n);
	if (s->pos < s->size || n < 8u)
		return false;
	for (k = n - 4u; k > 0; k--)
		if (!memcmp(t + k, " -- ", 4))
			break;
	if (!k)
		return false;
	for (j = k; j > 0 && prn(t[j - 1]); j--)
		;
	for (u32 i = j; i < k; i++)
		if (t[i] == '_')
			us = i + 1u;
	if (!us || k - us == 0 || k - us > OMCID_FWVER_LEN)
		return false;
	put_ver(r, t + us, k - us, OMCID_FWVER_FMT_DLINK, OMCID_FWVER_SRC_TAIL);
	return true;
}

bool omcid_fwfmt_table(const u8 *head, u32 hn, const struct omcid_fwfmt_scan *s, struct omcid_fwver *r)
{
	if (hwnp(head, hn, r))
		return true;
	if (r->format == OMCID_FWVER_FMT_HWNP)
		return false;
	for (u32 i = 0; i < ARRAY_LEN(g_hdr); i++) {
		const struct hdrfmt *f = &g_hdr[i];
		if (hn < f->mlen || memcmp(head, f->magic, f->mlen))
			continue;
		for (u32 k = 0; k < ARRAY_LEN(f->off); k++)
			if (hdr_field(head, hn, f, f->off[k], r))
				return true;
		r->format = f->fmt;
		r->source = OMCID_FWVER_SRC_NONE;
		r->why = OMCID_FWVER_WHY_NO_FIELD;
		return false;
	}
	if (hn >= 4u && head[0] == 0x21 && head[1] == 0x00 && head[2] == 0xff && head[3] == 0x03) {
		if (sercomm(s, r))
			return true;
		r->format = OMCID_FWVER_FMT_SERCOMM;
		r->why = OMCID_FWVER_WHY_NO_FIELD;
		return false;
	}
	if (hn >= 8u && !memcmp(head, "fwu.sh\0\0", 8)) {
		if (dlink(s, r))
			return true;
		r->format = OMCID_FWVER_FMT_DLINK;
		r->why = OMCID_FWVER_WHY_NO_FIELD;
		return false;
	}
	return false;
}

/* ================================================================================ the shape scan */
static u8 tokens(const char *v, char *c, u8 *len)
{
	u8 n = 0;
	for (u32 i = 0; v[i]; i++) {
		char k = cls((u8)v[i]);
		if (n && c[n - 1] == k && (k == 'A' || k == 'a' || k == 'd'))
			len[n - 1]++;
		else {
			c[n] = k;
			len[n] = 1;
			n++;
		}
	}
	return n;
}

/* a presented version as text: 1..14 printable bytes, then only NULs */
static bool ver_text(const u8 *v, char *out)
{
	u32 n = 0;
	memset(out, 0, OMCID_FWVER_LEN + 1u);
	if (!v)
		return false;
	while (n < OMCID_FWVER_LEN && v[n])
		n++;
	for (u32 i = n; i < OMCID_FWVER_LEN; i++)
		if (v[i])
			return false;
	for (u32 i = 0; i < n; i++)
		if (!prn(v[i]))
			return false;
	memcpy(out, v, n);
	return n > 0;
}

static void shape_make(struct omcid_fwfmt_shape *sh, const u8 *v0, const u8 *v1)
{
	char c[2][OMCID_FWVER_LEN];
	u8 l[2][OMCID_FWVER_LEN], np = 0;
	memset(sh, 0, sizeof *sh);
	if (!ver_text(v0, sh->v[0]) || !ver_text(v1, sh->v[1]) || !strcmp(sh->v[0], sh->v[1]))
		return;
	while (sh->v[0][sh->plen] && sh->v[0][sh->plen] == sh->v[1][sh->plen])
		sh->plen++;
	memcpy(sh->pre, sh->v[0], sh->plen);
	if (sh->plen < OMCID_FWFMT_SHAPE_PREFIX)
		return;
	for (u32 k = 0; k < 2; k++) {
		sh->nt[k] = tokens(sh->v[k], c[k], l[k]);
		for (u32 i = 0; sh->v[k][i]; i++)
			if (!alnum((u8)sh->v[k][i]) && !strchr(sh->punct, sh->v[k][i]) && np < OMCID_FWVER_LEN)
				sh->punct[np++] = sh->v[k][i];
	}
	if (sh->nt[0] == sh->nt[1] && !memcmp(c[0], c[1], sh->nt[0])) {
		sh->nsh = 1;
		for (u32 i = 0; i < sh->nt[0]; i++) {
			sh->t[0][i].c = c[0][i];
			sh->t[0][i].lo = l[0][i] < l[1][i] ? l[0][i] : l[1][i];
			sh->t[0][i].hi = l[0][i] > l[1][i] ? l[0][i] : l[1][i];
		}
	} else {
		sh->nsh = 2;
		for (u32 k = 0; k < 2; k++)
			for (u32 i = 0; i < sh->nt[k]; i++) {
				sh->t[k][i].c = c[k][i];
				sh->t[k][i].lo = sh->t[k][i].hi = l[k][i];
			}
	}
	sh->on = true;
}

static bool shape_match(const struct omcid_fwfmt_shape *sh, const char *run)
{
	char c[OMCID_FWVER_LEN];
	u8 l[OMCID_FWVER_LEN], n = tokens(run, c, l);
	for (u32 k = 0; k < sh->nsh; k++) {
		bool ok = n == sh->nt[k];
		for (u32 i = 0; ok && i < n; i++)
			ok = c[i] == sh->t[k][i].c && l[i] >= sh->t[k][i].lo && l[i] <= sh->t[k][i].hi;
		if (ok)
			return true;
	}
	return false;
}

static void run_end(struct omcid_fwfmt_scan *s)
{
	if (s->rlen && !s->rover) {
		s->run[s->rlen] = 0;
		if (s->rlen >= s->sh.plen && !memcmp(s->run, s->sh.pre, s->sh.plen) && strcmp(s->run, s->sh.v[0]) &&
		    strcmp(s->run, s->sh.v[1]) && shape_match(&s->sh, s->run)) {
			if (!s->ncand) {
				memcpy(s->cand, s->run, sizeof s->cand);
				s->cand_at = s->pos - s->rlen;
				s->ncand = 1;
			} else if (s->ncand == 1 && strcmp(s->cand, s->run)) {
				memcpy(s->cand2, s->run, sizeof s->cand2);
				s->ncand = 2;
			}
		}
	}
	s->rlen = 0;
	s->rover = false;
}

void omcid_fwfmt_init(struct omcid_fwfmt_scan *s, u32 size, const u8 *v0, const u8 *v1, bool shape_on)
{
	memset(s, 0, offsetof(struct omcid_fwfmt_scan, tail));   /* the tail's pages: written before they are read */
	s->size = size;
	if (shape_on)
		shape_make(&s->sh, v0, v1);
}

void omcid_fwfmt_feed(struct omcid_fwfmt_scan *s, const u8 *p, u32 n)
{
	u32 t0 = s->size > OMCID_FWFMT_TAIL ? s->size - OMCID_FWFMT_TAIL : 0u;
	for (u32 i = 0; i < n && s->pos < s->size; i++, s->pos++) {
		u8 b = p[i];
		if (s->pos >= t0)
			s->tail[s->pos - t0] = b;
		if (!s->sh.on || s->ncand > 1)
			continue;
		if (alnum(b) || (b && strchr(s->sh.punct, (char)b))) {
			if (s->rlen < OMCID_FWVER_LEN)
				s->run[s->rlen++] = (char)b;
			else
				s->rover = true;
		} else if (s->rlen || s->rover) {
			run_end(s);
		}
	}
}

bool omcid_fwfmt_shape(struct omcid_fwfmt_scan *s, struct omcid_fwver *r, bool *ran)
{
	*ran = s->sh.on;
	if (!s->sh.on)
		return false;
	if (s->ncand < 2)
		run_end(s);
	if (s->ncand == 1) {
		put_ver(r, (const u8 *)s->cand, (u32)strlen(s->cand), r->format, OMCID_FWVER_SRC_SHAPE);
		return true;
	}
	if (s->ncand > 1)
		r->why = OMCID_FWVER_WHY_AMBIGUOUS;
	return false;
}
