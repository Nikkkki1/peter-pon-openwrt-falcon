/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_FWFMT_H
#define OMCID_FWFMT_H

#include "omcid_fwver.h"

#define OMCID_FWFMT_TAIL          16384u   /* the image's last bytes held (D-Link's version: 8,436 / 10,260 B from the end) */
#define OMCID_FWFMT_SHAPE_PREFIX  4u
#define OMCID_FWFMT_HWNP_ITEMS    64u      /* items looked at (the 35 HWNP measured: 2..13) */

struct omcid_fwfmt_shape {
	bool on;                       /* a shape exists and the prefix rule holds */
	u8   nsh;                      /* 1: one shape (ranges); 2: the two versions' own shapes */
	u8   nt[2];
	struct { char c; u8 lo, hi; } t[2][OMCID_FWVER_LEN];   /* c: 'A' upper, 'a' lower, 'd' digit, else the character itself */
	char v[2][OMCID_FWVER_LEN + 1];  /* the presented versions (text) */
	char pre[OMCID_FWVER_LEN + 1];
	u8   plen;
	char punct[OMCID_FWVER_LEN + 1]; /* the punctuation a run may hold */
};

struct omcid_fwfmt_scan {
	u32  size, pos;
	struct omcid_fwfmt_shape sh;
	char run[OMCID_FWVER_LEN + 1];
	u8   rlen;
	bool rover;                    /* the current run is longer than 14: no candidate */
	u8   ncand;                    /* 0, 1, 2 = several */
	char cand[OMCID_FWVER_LEN + 1], cand2[OMCID_FWVER_LEN + 1];
	u32  cand_at;                  /* the first candidate's offset */
	u8   tail[OMCID_FWFMT_TAIL];   /* image bytes [size - TAIL, size) (or [0, size)); touched only by a download */
};

/* a new download of `size` bytes; v0 / v1 = the 14-byte versions the two instances present (NUL-padded; NULL = none); shape_on =
 * the scan may run (it still needs the prefix rule) */
void omcid_fwfmt_init(struct omcid_fwfmt_scan *s, u32 size, const u8 *v0, const u8 *v1, bool shape_on);
/* the download's next n bytes, in order */
void omcid_fwfmt_feed(struct omcid_fwfmt_scan *s, const u8 *p, u32 n);
/* THE TABLE over the head bytes (hn of them) and the held tail: fills *r's format / source / version / derived / release / why when a
 * format is recognised (true = a version); false with r->format untouched when none matches */
bool omcid_fwfmt_table(const u8 *head, u32 hn, const struct omcid_fwfmt_scan *s, struct omcid_fwver *r);
/* THE SHAPE SCAN's result (closes the last run): true = one candidate, in r->version (source SHAPE); else r->why AMBIGUOUS when
 * several were seen (r untouched otherwise). `ran` = the scan was on */
bool omcid_fwfmt_shape(struct omcid_fwfmt_scan *s, struct omcid_fwver *r, bool *ran);

#endif /* OMCID_FWFMT_H */
