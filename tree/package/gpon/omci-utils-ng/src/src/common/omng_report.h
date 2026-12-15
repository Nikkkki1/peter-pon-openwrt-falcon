/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_REPORT_H
#define OMNG_REPORT_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>

#define OMNG_REPORT_GUIDE "README.md"                       /* the archive's first member */
#define OMNG_REPORT_INDEX "INDEX.txt"                       /* its second: the index, with the line below */
#define OMNG_REPORT_PD_KEY "archive_personal_data="
#define OMNG_REPORT_PD_MASKED "personal data: masked (no consent)"
#define OMNG_REPORT_PD_INCLUDED "personal data: included (user consent)"
#define OMNG_REPORT_JUDGED 16384u                           /* INDEX.txt's bytes the judge reads the line in (whole lines) */

enum {
	OMNG_REP_PENDING = 0,      /* not decided yet: feed more */
	OMNG_REP_MASKED,           /* the archive says it was made without consent: the only one that may be sent or kept */
	OMNG_REP_INCLUDED,         /* it says it was made with consent */
	OMNG_REP_NO_LINE,          /* its INDEX.txt has no such line (in the span judged), or a value that is neither */
	OMNG_REP_UNREADABLE        /* not the logger's archive as above (not gzip, broken, no INDEX.txt where it belongs) */
};

/* why a report is not no-consent, in words that follow "the report " (both programs' messages) */
static inline const char *omng_rep_why(int v)
{
	return v == OMNG_REP_INCLUDED ? "includes personal data (it was made with the logger's \"Include personal data\" on)"
	     : v == OMNG_REP_NO_LINE ? "does not say it was made without personal data (no such line in its INDEX.txt)"
	     : v == OMNG_REP_MASKED ? "was made without personal data"
	     : "cannot be read as the logger's report (no readable INDEX.txt)";
}

/* INDEX.txt's text -> OMNG_REP_MASKED / INCLUDED / NO_LINE: the FIRST line starting with the key, its whole value quoted */
static inline int omng_rep_index_verdict(const char *t, size_t n)
{
	const size_t kl = sizeof OMNG_REPORT_PD_KEY - 1;
	for (size_t i = 0; i < n;) {
		const char *l = t + i, *nl = memchr(l, '\n', n - i);
		size_t ll = nl ? (size_t)(nl - l) : n - i;
		if (ll >= kl && !memcmp(l, OMNG_REPORT_PD_KEY, kl)) {
			const char *v = l + kl;
			size_t vl = ll - kl;
			if (vl < 2 || v[0] != '"' || v[vl - 1] != '"') return OMNG_REP_NO_LINE;
			if (vl - 2 == sizeof OMNG_REPORT_PD_MASKED - 1 && !memcmp(v + 1, OMNG_REPORT_PD_MASKED, vl - 2)) return OMNG_REP_MASKED;
			if (vl - 2 == sizeof OMNG_REPORT_PD_INCLUDED - 1 && !memcmp(v + 1, OMNG_REPORT_PD_INCLUDED, vl - 2))
				return OMNG_REP_INCLUDED;
			return OMNG_REP_NO_LINE;
		}
		i += ll + 1;
	}
	return OMNG_REP_NO_LINE;
}

/* the judge over the archive's compressed bytes, fed in order from its first byte, in chunks of any size */
struct omng_rep_judge {
	z_stream z;
	int zinit, verdict, in_index;
	unsigned member;                     /* tar headers read */
	unsigned char hdr[512];
	size_t hn;                           /* bytes of the header being read */
	unsigned long long skip;             /* bytes of the current member (data + padding) still to pass */
	unsigned long long isize, iseen;     /* INDEX.txt's size, its bytes read so far */
	char *index;                         /* INDEX.txt's text, NUL-terminated: its first icap - 1 bytes (the caller's buffer) */
	size_t icap, ilen;
	int itrunc;                          /* INDEX.txt was longer than the buffer (index holds its start) */
};

/* icap: at least OMNG_REPORT_JUDGED + 1 (the span judged), else every archive reads UNREADABLE */
static inline void omng_rep_judge_init(struct omng_rep_judge *j, char *index, size_t icap)
{
	memset(j, 0, sizeof *j);
	j->index = index;
	j->icap = icap;
	if (index && icap) index[0] = 0;
}

static inline int omng_rep_hdr_octal(const unsigned char *p, size_t w, unsigned long long *out)
{
	unsigned long long v = 0;
	size_t i = 0;
	while (i < w && p[i] == ' ') i++;
	size_t d = 0;
	for (; i < w && p[i] >= '0' && p[i] <= '7'; i++, d++) {
		if (v >> 60) return -1;
		v = v * 8 + (unsigned)(p[i] - '0');
	}
	for (; i < w; i++) if (p[i] != 0 && p[i] != ' ') return -1;
	if (!d) return -1;
	*out = v;
	return 0;
}

/* INDEX.txt read to its end: the verdict over its first OMNG_REPORT_JUDGED bytes (cut back to a whole line when it is longer) */
static inline void omng_rep_index_done(struct omng_rep_judge *j)
{
	size_t n = j->ilen < OMNG_REPORT_JUDGED ? j->ilen : OMNG_REPORT_JUDGED;
	if (j->isize > n) {
		while (n && j->index[n - 1] != '\n') n--;      /* a line cut by the span is not judged */
	}
	j->index[j->ilen] = 0;
	j->itrunc = j->isize > j->ilen;
	j->verdict = omng_rep_index_verdict(j->index, n);
}

/* one complete tar header: the next state, or a verdict */
static inline void omng_rep_header(struct omng_rep_judge *j)
{
	const unsigned char *h = j->hdr;
	unsigned long long sum = 0, want, size;
	int zero = 1;
	for (size_t i = 0; i < 512; i++) { if (h[i]) zero = 0; sum += (i >= 148 && i < 156) ? ' ' : h[i]; }
	if (zero || omng_rep_hdr_octal(h + 148, 8, &want) || want != sum || omng_rep_hdr_octal(h + 124, 12, &size) ||
	    (h[156] != '0' && h[156] != 0) || h[345] != 0 || memchr(h, 0, 100) == NULL) {
		j->verdict = OMNG_REP_UNREADABLE;    /* the archive's end, a broken header, not a plain file, a prefixed name */
		return;
	}
	const char *name = (const char *)h;
	j->member++;
	if (!strcmp(name, OMNG_REPORT_INDEX)) {
		j->in_index = 1;
		j->isize = size;
		if (!size) omng_rep_index_done(j);
		return;
	}
	if (j->member == 1 && !strcmp(name, OMNG_REPORT_GUIDE)) { j->skip = size + (512 - size % 512) % 512; return; }
	j->verdict = OMNG_REP_UNREADABLE;       /* INDEX.txt is the logger's first or second member, after README.md */
}

/* the archive's uncompressed bytes, in order */
static inline void omng_rep_walk(struct omng_rep_judge *j, const unsigned char *p, size_t n)
{
	while (n && j->verdict == OMNG_REP_PENDING) {
		size_t k;
		if (j->in_index) {
			unsigned long long left = j->isize - j->iseen;
			k = (unsigned long long)n < left ? n : (size_t)left;
			size_t room = j->icap - 1 - j->ilen, c = k < room ? k : room;
			memcpy(j->index + j->ilen, p, c);
			j->ilen += c;
			j->iseen += k;
			if (j->iseen == j->isize) omng_rep_index_done(j);
		} else if (j->skip) {
			k = (unsigned long long)n < j->skip ? n : (size_t)j->skip;
			j->skip -= k;
		} else {
			k = 512 - j->hn < n ? 512 - j->hn : n;
			memcpy(j->hdr + j->hn, p, k);
			j->hn += k;
			if (j->hn == 512) { j->hn = 0; omng_rep_header(j); }
		}
		p += k;
		n -= k;
	}
}

static inline void omng_rep_judge_feed(struct omng_rep_judge *j, const void *data, size_t n)
{
	if (j->verdict != OMNG_REP_PENDING || !n) return;
	if (!j->index || j->icap < OMNG_REPORT_JUDGED + 1) { j->verdict = OMNG_REP_UNREADABLE; return; }
	if (!j->zinit) {
		if (inflateInit2(&j->z, 16 + 15) != Z_OK) { j->verdict = OMNG_REP_UNREADABLE; return; }   /* gzip only */
		j->zinit = 1;
	}
	unsigned char out[4096];
	j->z.next_in = (Bytef *)(uintptr_t)data;
	j->z.avail_in = (uInt)n;
	while (j->verdict == OMNG_REP_PENDING) {
		j->z.next_out = out;
		j->z.avail_out = sizeof out;
		int rc = inflate(&j->z, Z_NO_FLUSH);
		size_t got = sizeof out - j->z.avail_out;
		if (rc != Z_OK && rc != Z_STREAM_END && !(rc == Z_BUF_ERROR && !got)) { j->verdict = OMNG_REP_UNREADABLE; break; }
		omng_rep_walk(j, out, got);
		if (rc == Z_STREAM_END) { if (j->verdict == OMNG_REP_PENDING) j->verdict = OMNG_REP_UNREADABLE; break; }
		if (!j->z.avail_in && j->z.avail_out) break;          /* this chunk done */
		if (!got && rc == Z_BUF_ERROR) break;
	}
}

/* the verdict (an archive that ended before INDEX.txt did: UNREADABLE); the judge's memory released */
static inline int omng_rep_judge_end(struct omng_rep_judge *j)
{
	if (j->zinit) inflateEnd(&j->z);
	j->zinit = 0;
	if (j->verdict == OMNG_REP_PENDING) j->verdict = OMNG_REP_UNREADABLE;
	return j->verdict;
}

#endif
