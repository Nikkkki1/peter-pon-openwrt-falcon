/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_oltimg.c — the OLT image stream's decoder (the format: omng_oltimg.h). PURE: no I/O. */
#include "omng_oltimg.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

void omng_oltimg_dec_init(struct omng_oltimg_dec *d)
{
	memset(d, 0, sizeof *d);
}

static bool known(u8 t)
{
	return t == OMNG_OLTIMG_HELLO || t == OMNG_OLTIMG_LATE || t == OMNG_OLTIMG_START || t == OMNG_OLTIMG_DATA ||
	       t == OMNG_OLTIMG_END || t == OMNG_OLTIMG_TRUNC || t == OMNG_OLTIMG_REPORT;
}

int omng_oltimg_feed(struct omng_oltimg_dec *d, const u8 *p, u32 n, omng_oltimg_cb cb, void *user)
{
	while (n) {
		u32 k;
		int r;
		if (d->bad)
			return -1;
		if (d->hn < OMNG_OLTIMG_HDR) {               /* the header */
			d->hdr[d->hn++] = *p++;
			n--;
			if (d->hn < OMNG_OLTIMG_HDR)
				continue;
			d->type = d->hdr[0];
			d->len = (u32)d->hdr[1] << 16 | (u32)d->hdr[2] << 8 | d->hdr[3];
			d->got = 0;
			if (!known(d->type) || d->len > OMNG_OLTIMG_FRAME_MAX ||
			    (d->type != OMNG_OLTIMG_DATA && d->type != OMNG_OLTIMG_START && d->len > OMNG_OLTIMG_TEXT_MAX) ||
			    (d->type == OMNG_OLTIMG_START && d->len != 8u)) {
				d->bad = true;
				return -1;
			}
			if (d->len)
				continue;
		}
		k = d->len - d->got;
		if (k > n)
			k = n;
		if (d->type == OMNG_OLTIMG_DATA) {
			d->got += k;
			if (k && (r = cb(user, d->type, p, k, d->got < d->len)) != 0) {
				p += k, n -= k;
				if (d->got == d->len)
					d->hn = 0;
				return r;
			}
		} else {
			memcpy(d->text + d->got, p, k);
			d->got += k;
		}
		p += k;
		n -= k;
		if (d->got == d->len) {
			d->hn = 0;
			if (d->type != OMNG_OLTIMG_DATA) {
				d->text[d->len] = 0;
				if ((r = cb(user, d->type, (const u8 *)d->text, d->len, false)) != 0)
					return r;
			} else if (!d->len && (r = cb(user, d->type, p, 0, false)) != 0) {
				return r;
			}
		}
	}
	return 0;
}

bool omng_oltimg_field(const char *text, const char *key, char *out, u32 cap)
{
	u32 kl = (u32)strlen(key);
	bool to_end = !strcmp(key, "why") || !strcmp(key, "error");
	if (!cap)
		return false;
	for (const char *s = text; s && *s; ) {
		if ((s == text || s[-1] == ' ') && !strncmp(s, key, kl) && s[kl] == '=') {
			const char *v = s + kl + 1, *e = to_end ? v + strlen(v) : strchr(v, ' ');
			u32 n;
			if (!e)
				e = v + strlen(v);
			n = (u32)(e - v);
			if (n >= cap)
				n = cap - 1u;
			memcpy(out, v, n);
			out[n] = 0;
			return true;
		}
		s = strchr(s, ' ');
		if (s)
			s++;
	}
	out[0] = 0;
	return false;
}

/* ================================================================================ the follower */
static u32 crc_upd(u32 crc, const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		crc ^= (u32)p[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
	}
	return crc;
}

void omng_oltimg_follow_init(struct omng_oltimg_follow *f, bool wait, int (*out)(void *user, const u8 *p, u32 n), void *user)
{
	memset(f, 0, sizeof *f);
	omng_oltimg_dec_init(&f->dec);
	f->wait = wait;
	f->out = out;
	f->user = user;
	f->crc = 0xFFFFFFFFu;
}

static int f_cb(void *user, u8 type, const u8 *p, u32 n, bool more)
{
	struct omng_oltimg_follow *f = user;
	char v[24];
	(void)more;
	switch (type) {
	case OMNG_OLTIMG_HELLO:
		if (!f->wait && omng_oltimg_field((const char *)p, "state", v, sizeof v) && !strcmp(v, "idle"))
			return OMNG_OLTIMG_F_IDLE;
		return 0;
	case OMNG_OLTIMG_LATE:
		snprintf(f->end, sizeof f->end, "%s", (const char *)p);
		return f->wait ? 0 : OMNG_OLTIMG_F_LATE;
	case OMNG_OLTIMG_START:
		f->started = true;
		f->instance = p[0];
		f->declared = get_be32(p + 4);
		f->bytes = 0;
		f->crc = 0xFFFFFFFFu;
		return 0;
	case OMNG_OLTIMG_DATA:
		if (!f->started)
			return OMNG_OLTIMG_F_PROTOCOL;
		if (n && f->out && f->out(f->user, p, n) != 0)
			return OMNG_OLTIMG_F_OUTPUT;
		f->crc = crc_upd(f->crc, p, n);
		f->bytes += n;
		return 0;
	case OMNG_OLTIMG_END: {
		char o[24], c[12];
		snprintf(f->end, sizeof f->end, "%s", (const char *)p);
		(void)omng_oltimg_field(f->end, "outcome", o, sizeof o);
		(void)omng_oltimg_field(f->end, "crc_olt", c, sizeof c);
		if ((!strcmp(o, "stored") || !strcmp(o, "rejected")) && f->started && f->bytes == f->declared &&
		    strtoul(c, NULL, 16) == (unsigned long)(~f->crc) && strlen(c) == 8)
			return OMNG_OLTIMG_F_COMPLETE;
		return OMNG_OLTIMG_F_INCOMPLETE;
	}
	case OMNG_OLTIMG_TRUNC:
		snprintf(f->end, sizeof f->end, "%s", (const char *)p);
		return OMNG_OLTIMG_F_TRUNCATED;
	default:
		return 0;                                  /* (a report is never sent to a reader) */
	}
}

int omng_oltimg_follow_feed(struct omng_oltimg_follow *f, const u8 *p, u32 n)
{
	int r;
	if (f->verdict)
		return f->verdict;
	r = omng_oltimg_feed(&f->dec, p, n, f_cb, f);
	if (r < 0)
		r = OMNG_OLTIMG_F_PROTOCOL;
	f->verdict = r;
	return r;
}

void omng_oltimg_follow_summary(const struct omng_oltimg_follow *f, char *out, u32 cap)
{
	char o[24], c[12], v[24], how[24], fmt[32], why[200];
	(void)omng_oltimg_field(f->end, "outcome", o, sizeof o);
	(void)omng_oltimg_field(f->end, "crc_olt", c, sizeof c);
	(void)omng_oltimg_field(f->end, "version", v, sizeof v);
	(void)omng_oltimg_field(f->end, "how", how, sizeof how);
	(void)omng_oltimg_field(f->end, "format", fmt, sizeof fmt);
	switch (f->verdict) {
	case OMNG_OLTIMG_F_COMPLETE:
	case OMNG_OLTIMG_F_INCOMPLETE:
		snprintf(out, cap, "olt_image: %u of %u bytes, %s (%s), CRC %08x %s the OLT's %s, format %s, version %s (%s)", f->bytes,
			 f->declared, f->verdict == OMNG_OLTIMG_F_COMPLETE ? "complete" : "NOT the image", o, ~f->crc,
			 strtoul(c, NULL, 16) == (unsigned long)(~f->crc) && strlen(c) == 8 ? "=" : "!=", c, fmt, v, how);
		break;
	case OMNG_OLTIMG_F_TRUNCATED:
		(void)omng_oltimg_field(f->end, "why", why, sizeof why);
		{
			char *at = strstr(why, " at=");
			if (at)
				*at = 0;
		}
		snprintf(out, cap, "olt_image: %u of %u bytes, TRUNCATED: %s", f->bytes, f->declared, why);
		break;
	case OMNG_OLTIMG_F_IDLE:
		snprintf(out, cap, "olt_image: no download in progress (--wait waits for the next one)");
		break;
	case OMNG_OLTIMG_F_LATE:
		snprintf(out, cap, "olt_image: a download is already past its first byte (%s): it cannot be followed whole; --wait "
			 "waits for the next one", f->end);
		break;
	case OMNG_OLTIMG_F_OUTPUT:
		snprintf(out, cap, "olt_image: %u of %u bytes, the output could not be written", f->bytes, f->declared);
		break;
	default:
		snprintf(out, cap, "olt_image: %u of %u bytes, the stream ended without an End", f->bytes, f->declared);
		break;
	}
}
