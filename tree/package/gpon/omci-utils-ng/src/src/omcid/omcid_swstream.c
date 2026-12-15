/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_swstream.c — the OLT image stream's ring and readers (the design: omcid_swstream.h; the wire format: omng_oltimg.h). PURE
 * tier: the descriptors and the sends are the SYS side's (omcid_sys_swdl.c); this file only copies bytes and keeps positions. The
 * section path's cost (omcid_swstream_dl_data) is one bounded memcpy into the ring, plus — when a reader is too far behind — its
 * truncation: never a wait, never a send. */
#include "omcid_swstream.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <stdarg.h>

/* ⛔ No write, exec or ioctl primitive below this line: the readers' bytes leave through the SYS side's send only */
#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat pwrite fwrite unlink rename truncate ftruncate ioctl

#define R_FREE   0u
#define R_WAIT   1u      /* attached, waiting for the next download's Start */
#define R_STREAM 2u      /* following the download through the ring */
#define R_FIN    3u      /* the download ended: the rest of the ring, then its 'E' */
#define R_CUT    4u      /* lost the copy: its 'T', no more ring */
#define PRE_MAX  (2u * (OMNG_OLTIMG_HDR + 96u) + OMNG_OLTIMG_HDR + 8u)
#define FIN_MAX  (OMNG_OLTIMG_HDR + OMNG_OLTIMG_TEXT_MAX)

static struct rd {
	int  fd;
	u8   st;
	u64  pos;                              /* the ring position (absolute) of its next byte */
	u64  fstart, fend;                     /* the frame pos is in (pos == fend: on a frame boundary; pos == fstart: none of it sent) */
	u32  pad;                              /* cut inside a frame: that frame's missing bytes, sent as zeros so the 'T' stays a frame */
	u8   pre[PRE_MAX];                     /* hello / late / a start for a reader that came at byte 0: sent first */
	u32  pre_n, pre_off;
	u8   fin[FIN_MAX];                     /* its last frame ('E' or 'T') */
	u32  fin_n, fin_off;
	struct omng_oltimg_dec dec;            /* what it sends (a sink's reports) */
} g_rd[OMCID_SWSTREAM_READERS];
static u8  *g_ring;
static u64  g_w;                           /* bytes ever written to the ring (absolute); a position is g_w's past value */
static bool g_dl;                          /* a download is running (PRETEND, the newest Start) */
static u32  g_recv;                        /* its image bytes so far */
static u32  g_decl;                        /* its declared size */
static u8   g_inst;
static bool g_ext;
static struct omcid_swstream_status g_st;
static bool g_init;

static void init_once(void)
{
	if (g_init)
		return;
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)
		g_rd[i].fd = -1;
	g_init = true;
}

static bool follows(const struct rd *r) { return r->st == R_STREAM || r->st == R_FIN; }

static void ring_free_if_unused(void)
{
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)
		if (follows(&g_rd[i]))
			return;
	free(g_ring);
	g_ring = NULL;
	g_w = 0;
}

static bool ring_get(void)
{
	if (!g_ring)
		g_ring = malloc(OMCID_SWSTREAM_RING);
	return g_ring != NULL;
}

static void ring_put(const u8 *p, u32 n)
{
	u32 o = (u32)(g_w % OMCID_SWSTREAM_RING), k = OMCID_SWSTREAM_RING - o;
	if (k > n)
		k = n;
	memcpy(g_ring + o, p, k);
	memcpy(g_ring, p + k, n - k);
	g_w += n;
}

static u32 frame(u8 *buf, u32 cap, u8 type, const char *fmt, ...) ATTR_PRINTF(4, 5);
static u32 frame(u8 *buf, u32 cap, u8 type, const char *fmt, ...)
{
	va_list ap;
	int n;
	if (cap <= OMNG_OLTIMG_HDR)
		return 0;
	va_start(ap, fmt);
	n = vsnprintf((char *)buf + OMNG_OLTIMG_HDR, cap - OMNG_OLTIMG_HDR, fmt, ap);
	va_end(ap);
	if (n < 0)
		n = 0;
	if ((u32)n > cap - OMNG_OLTIMG_HDR - 1u)
		n = (int)(cap - OMNG_OLTIMG_HDR - 1u);
	if ((u32)n > OMNG_OLTIMG_TEXT_MAX)
		n = OMNG_OLTIMG_TEXT_MAX;
	omng_oltimg_hdr(buf, type, (u32)n);
	return OMNG_OLTIMG_HDR + (u32)n;
}

static void pre_add(struct rd *r, const u8 *f, u32 n)
{
	if (r->pre_n + n <= sizeof r->pre) {
		memcpy(r->pre + r->pre_n, f, n);
		r->pre_n += n;
	}
}

static u32 start_frame(u8 *f, u8 instance, bool extended, u32 declared)
{
	omng_oltimg_hdr(f, OMNG_OLTIMG_START, 8u);
	f[4] = instance;
	f[5] = extended ? 1u : 0u;
	f[6] = f[7] = 0;
	set_be32(f + 8, declared);
	return OMNG_OLTIMG_HDR + 8u;
}

static void st_recount(void)
{
	u32 n = 0;
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)
		n += g_rd[i].st != R_FREE;
	if (g_st.readers != n)
		g_st.changes++;
	g_st.readers = n;
}

/* the reader loses the copy (the download goes on) */
static void cut(struct rd *r, const char *why)
{
	r->pad = follows(r) && r->pos > r->fstart && r->fend > r->pos ? (u32)(r->fend - r->pos) : 0u;   /* (its stream stays framed) */
	r->st = R_CUT;
	r->fin_off = 0;
	r->fin_n = frame(r->fin, sizeof r->fin, OMNG_OLTIMG_TRUNC, "why=%s at=%u", why, g_recv);
	snprintf(g_st.why, sizeof g_st.why, "%s", why);
	g_st.why_at = g_recv;
	g_st.changes++;
	ring_free_if_unused();
	if (!g_ring && g_st.state == OMCID_SWSTREAM_STREAMING)
		g_st.state = OMCID_SWSTREAM_TRUNCATED;
}

int omcid_swstream_attach(int fd)
{
	u8 f[OMNG_OLTIMG_HDR + 96u];
	u32 n;
	init_once();
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++) {
		struct rd *r = &g_rd[i];
		if (r->st != R_FREE)
			continue;
		memset(r, 0, sizeof *r);
		r->fd = fd;
		r->st = R_WAIT;
		omng_oltimg_dec_init(&r->dec);
		n = frame(f, sizeof f, OMNG_OLTIMG_HELLO, "omcid-olt-image 1 state=%s received=%u", g_dl ? "downloading" : "idle", g_recv);
		pre_add(r, f, n);
		if (g_dl && g_recv) {
			n = frame(f, sizeof f, OMNG_OLTIMG_LATE, "received=%u declared=%u", g_recv, g_decl);
			pre_add(r, f, n);
		} else if (g_dl) {                         /* came between the Start and the first byte: it follows this one */
			r->st = R_STREAM;
			if (!ring_get()) {
				cut(r, "no memory for the stream's ring");
			} else {
				r->pos = r->fstart = r->fend = g_w;
				pre_add(r, f, start_frame(f, g_inst, g_ext, g_decl));
				g_st.state = OMCID_SWSTREAM_STREAMING;
			}
		}
		st_recount();
		return (int)i;
	}
	return -1;
}

void omcid_swstream_detach(int slot)
{
	struct rd *r;
	if (slot < 0 || (u32)slot >= OMCID_SWSTREAM_READERS)
		return;
	r = &g_rd[slot];
	r->st = R_FREE;
	r->fd = -1;
	ring_free_if_unused();
	if (!g_ring && g_dl && g_st.state == OMCID_SWSTREAM_STREAMING) {
		g_st.state = OMCID_SWSTREAM_TRUNCATED;
		snprintf(g_st.why, sizeof g_st.why, "the reader went away");
		g_st.why_at = g_recv;
	}
	st_recount();
}

int omcid_swstream_fd(int slot)
{
	init_once();
	return slot >= 0 && (u32)slot < OMCID_SWSTREAM_READERS && g_rd[slot].st != R_FREE ? g_rd[slot].fd : -1;
}

bool omcid_swstream_want_write(int slot)
{
	const struct rd *r;
	if (slot < 0 || (u32)slot >= OMCID_SWSTREAM_READERS)
		return false;
	r = &g_rd[slot];
	if (r->st == R_FREE)
		return false;
	return r->pre_off < r->pre_n || (follows(r) && r->pos < g_w) || ((r->st == R_FIN || r->st == R_CUT) && r->fin_n);
}

/* one send of buf[*off, n): true = all of it gone */
static int send_part(struct rd *r, const u8 *buf, u32 n, u32 *off, long (*tx)(void *, int, const void *, u32), void *user)
{
	long k;
	if (*off >= n)
		return 1;
	k = tx(user, r->fd, buf + *off, n - *off);
	if (k == -EAGAIN || k == 0)
		return 0;
	if (k < 0)
		return (int)k;
	*off += (u32)k;
	return *off >= n;
}

int omcid_swstream_flush(int slot, long (*tx)(void *user, int fd, const void *p, u32 n), void *user)
{
	struct rd *r;
	int k;
	if (slot < 0 || (u32)slot >= OMCID_SWSTREAM_READERS || g_rd[slot].st == R_FREE)
		return -EINVAL;
	r = &g_rd[slot];
	if ((k = send_part(r, r->pre, r->pre_n, &r->pre_off, tx, user)) <= 0)
		return k;
	while (follows(r) && g_ring && r->pos < g_w) {
		u32 o = (u32)(r->pos % OMCID_SWSTREAM_RING), n = OMCID_SWSTREAM_RING - o;
		u64 left;
		long s;
		if (r->pos == r->fend) {                    /* a frame starts here: where it ends (its header, maybe wrapped) */
			u8 h[OMNG_OLTIMG_HDR];
			for (u32 i = 0; i < OMNG_OLTIMG_HDR; i++)
				h[i] = g_ring[(r->pos + i) % OMCID_SWSTREAM_RING];
			r->fstart = r->pos;
			r->fend = r->pos + OMNG_OLTIMG_HDR + ((u32)h[1] << 16 | (u32)h[2] << 8 | h[3]);
		}
		left = r->fend - r->pos;                    /* one frame per send: fend stays known */
		if (n > left)
			n = (u32)left;
		s = tx(user, r->fd, g_ring + o, n);
		if (s == -EAGAIN || s == 0)
			return 0;
		if (s < 0)
			return (int)s;
		r->pos += (u64)s;
	}
	while (r->st == R_CUT && r->pad) {
		static const u8 zero[1024];
		long s = tx(user, r->fd, zero, r->pad < sizeof zero ? r->pad : (u32)sizeof zero);
		if (s == -EAGAIN || s == 0)
			return 0;
		if (s < 0)
			return (int)s;
		r->pad -= (u32)s;
	}
	if (r->st == R_FIN || r->st == R_CUT) {
		if ((k = send_part(r, r->fin, r->fin_n, &r->fin_off, tx, user)) <= 0)
			return k;
		if (r->st == R_FIN && r->fin[0] == OMNG_OLTIMG_END && g_st.state != OMCID_SWSTREAM_COMPLETE) {
			g_st.state = OMCID_SWSTREAM_COMPLETE;
			g_st.changes++;
		}
		return 1;
	}
	return 0;
}

static int on_report(void *user, u8 type, const u8 *p, u32 n, bool more)
{
	const char *t = (const char *)p;
	char b[16];
	(void)user; (void)n; (void)more;
	if (type != OMNG_OLTIMG_REPORT)
		return 0;
	g_st.sink = true;
	(void)omng_oltimg_field(t, "target", g_st.sink_target, sizeof g_st.sink_target);
	(void)omng_oltimg_field(t, "state", g_st.sink_state, sizeof g_st.sink_state);
	if (!omng_oltimg_field(t, "error", g_st.sink_error, sizeof g_st.sink_error) || !strcmp(g_st.sink_error, "-"))
		g_st.sink_error[0] = 0;
	g_st.sink_bytes = omng_oltimg_field(t, "bytes", b, sizeof b) ? (u32)strtoul(b, NULL, 10) : 0u;
	g_st.changes++;
	return 0;
}

void omcid_swstream_input(int slot, const u8 *p, u32 n)
{
	if (slot < 0 || (u32)slot >= OMCID_SWSTREAM_READERS || g_rd[slot].st == R_FREE)
		return;
	(void)omng_oltimg_feed(&g_rd[slot].dec, p, n, on_report, NULL);   /* a malformed report: ignored from then on */
}

void omcid_swstream_dl_start(u8 instance, bool extended, u32 declared)
{
	u8 f[OMNG_OLTIMG_HDR + 8u];
	u32 n = start_frame(f, instance, extended, declared);
	bool any = false;
	init_once();
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)   /* still on an earlier download (no End reached it): that one is over */
		if (g_rd[i].st == R_STREAM)
			cut(&g_rd[i], "a new download replaced it");
	g_dl = true;
	g_recv = 0;
	g_decl = declared;
	g_inst = instance;
	g_ext = extended;
	g_st.state = OMCID_SWSTREAM_OFF;
	g_st.bytes = 0;
	g_st.why[0] = 0;
	g_st.why_at = 0;
	g_st.changes++;
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)
		any |= g_rd[i].st == R_WAIT;
	if (!any)
		return;
	if (!ring_get()) {
		for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)
			if (g_rd[i].st == R_WAIT) {
				g_rd[i].st = R_STREAM;
				cut(&g_rd[i], "no memory for the stream's ring");
			}
		g_st.state = OMCID_SWSTREAM_TRUNCATED;
		return;
	}
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)
		if (g_rd[i].st == R_WAIT) {
			g_rd[i].st = R_STREAM;
			g_rd[i].pos = g_rd[i].fstart = g_rd[i].fend = g_w;
		}
	ring_put(f, n);
	g_st.state = OMCID_SWSTREAM_STREAMING;
}

void omcid_swstream_dl_data(const u8 *p, u32 n)
{
	u8 h[OMNG_OLTIMG_HDR];
	u32 len;
	if (!g_dl)
		return;
	g_recv += n;
	if (!g_ring || !n)
		return;
	len = OMNG_OLTIMG_HDR + n;
	for (;;) {                                    /* room: the slowest follower is cut until the frame fits */
		struct rd *slow = NULL;
		u64 lo = g_w;
		for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++)
			if (follows(&g_rd[i]) && g_rd[i].pos <= lo)
				lo = g_rd[i].pos, slow = &g_rd[i];
		if (!slow)
			return;                               /* (ring_free_if_unused freed it) */
		if (OMCID_SWSTREAM_RING - (g_w - lo) >= len)
			break;
		{
			char why[64];
			snprintf(why, sizeof why, "the reader fell behind by %u bytes", (u32)(g_w - slow->pos));
			cut(slow, why);
		}
		if (!g_ring)
			return;
	}
	omng_oltimg_hdr(h, OMNG_OLTIMG_DATA, n);
	ring_put(h, sizeof h);
	ring_put(p, n);
	g_st.bytes += n;
}

static void ver_text(const u8 *v, char *out)
{
	u32 k = 0;
	for (u32 i = 0; v && i < 14u && v[i]; i++)
		out[k++] = v[i] > 0x20 && v[i] < 0x7f ? (char)v[i] : '?';
	if (!k)
		out[k++] = '-';
	out[k] = 0;
}

void omcid_swstream_dl_end(const char *outcome, u32 received, u32 declared, s64 crc_olt, const char *format, const u8 *version,
			   const char *how)
{
	char v[16], c[12];
	bool any = false;
	if (!g_dl)
		return;
	g_dl = false;
	g_st.changes++;
	ver_text(version, v);
	if (crc_olt >= 0)
		snprintf(c, sizeof c, "%08x", (u32)crc_olt);
	else
		snprintf(c, sizeof c, "-");
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++) {
		struct rd *r = &g_rd[i];
		if (r->st != R_STREAM)
			continue;
		r->st = R_FIN;
		r->fin_off = 0;
		r->fin_n = frame(r->fin, sizeof r->fin, OMNG_OLTIMG_END, "outcome=%s received=%u declared=%u crc_olt=%s format=%s "
				 "version=%s how=%s", outcome ? outcome : "-", received, declared, c, format ? format : "unknown", v,
				 how ? how : "unknown");
		any = true;
	}
	if (!any && g_st.state == OMCID_SWSTREAM_STREAMING)
		g_st.state = OMCID_SWSTREAM_TRUNCATED;
}

void omcid_swstream_status(struct omcid_swstream_status *st)
{
	init_once();
	st_recount();
	*st = g_st;
}

void omcid_swstream_reset(void)
{
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++) {
		memset(&g_rd[i], 0, sizeof g_rd[i]);
		g_rd[i].fd = -1;
	}
	free(g_ring);
	g_ring = NULL;
	g_w = 0;
	g_dl = false;
	g_recv = 0;
	g_decl = 0;
	memset(&g_st, 0, sizeof g_st);
	g_init = true;
}
