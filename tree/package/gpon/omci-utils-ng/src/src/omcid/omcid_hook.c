/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_hook.h"
#include "omci_counters.h"   /* the OMCI counters */
#include "omci_wire.h"
#include "base/base.h"
#include "gpon/gpon.h"
#include <string.h>


_Static_assert(GPON_FIO_ONU_EVENT_FIFO == OMIO_IOC_EVENT, "event fifo id");
_Static_assert(OMIO_HOOK_SEND == OMIO_IOC_SEND && OMIO_HOOK_EVENT == OMIO_IOC_EVENT, "omcid_hook.h's ids are omci_wire.h's");
_Static_assert(GPON_ONU_EVENT_OMCI_RECEIVE == OMIO_EV_RX, "receive id");
/* The binary's command id. nr is 0x24, not the 0x2A in the older header. */
_Static_assert(MIPS_IOW(4, 0x24, 1984) == OMIO_IOC_SEND, "send id");

typedef omio_next_fn ioctl_fn;


/* big-endian words of a message / an event-FIFO element */
static u32 rd32(const u8 *p)
{
	return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}

static u16 rd16(const u8 *p)
{
	return (u16)(((u16)p[0] << 8) | (u16)p[1]);
}

/* class id -> slot, for ids below OMIO_ME_CLASS_LIMIT (one load; unlisted ids read 0 = "other") */
#define SLOT(c, s) [c] = s
static const u8 me_slot_tab[OMIO_ME_CLASS_LIMIT] = {
	SLOT(2, 1), SLOT(7, 2), SLOT(47, 3), SLOT(84, 4), SLOT(130, 5), SLOT(131, 6), SLOT(171, 7), SLOT(256, 8),
	SLOT(257, 9), SLOT(262, 10), SLOT(266, 11), SLOT(268, 12),
};
#undef SLOT

static inline __attribute__((always_inline)) u32 me_slot(u16 cls)
{
	return cls < OMIO_ME_CLASS_LIMIT ? me_slot_tab[cls] : 0u;
}

u32 omio_me_slot(u16 cls)
{
	return me_slot(cls);
}

/* One error-ring record (omci_counters.h struct omio_err). Runs only for a response with a non-zero result. always_inline,
 * and no call inside (the ME word is built from byte loads, not rd32): an out-of-line call made omio_count a non-leaf with
 * a stack frame that EVERY counted message paid (5 to 6 instructions more). seq = 2n+2 names
 * the record (a reader tells a slot of an earlier lap, or one never written, by it). No payload byte is stored: message
 * bytes 4..7 are the ME class and instance. */
static inline __attribute__((always_inline)) void ring_put(struct omio_stats *s, u32 dir, u32 action, u32 r,
							   const u8 *m, u32 now)
{
	u32 n = s->err_head++;
	struct omio_err *e = &s->err[n % OMIO_ERR_SLOTS];
	e->clock_s = now;
	e->me = (u32)m[4] << 24 | (u32)m[5] << 16 | (u32)m[6] << 8 | (u32)m[7];
	e->info = dir << 16 | action << 8 | r;
	e->seq = 2u * n + 2u;
}

/* which OMIO_ME_* counter a request action feeds; 4 = none */
static inline __attribute__((always_inline)) u32 me_op(u32 action)
{
	return action == OMIO_ACT_CREATE ? OMIO_ME_CREATE : action == OMIO_ACT_DELETE ? OMIO_ME_DELETE :
	       action == OMIO_ACT_SET ? OMIO_ME_SET : 4u;
}

void omio_count(struct omio_stats *s, u32 dir, const u8 *m, u32 len)
{
	struct omio_dir_stats *d;
	u32 mt, action, op, now, rpos, r;
	u16 cls;

	if (len < 8u) { s->short_msg++; return; }
	if (m[3] != OMIO_DEV_BASE && m[3] != OMIO_DEV_EXT) { s->other_dev++; return; }
	d = &s->dir[dir & 1u];
	mt = m[2];
	action = mt & OMIO_MT_ACTION;
	now = s->clock_s;
	d->last_s = now;
	d->action[action]++;
	d->arak[(mt >> 5) & 3u]++;
	if (m[3] == OMIO_DEV_EXT) d->extended++;
	if (mt & OMIO_MT_AR) {                                    /* a request */
		cls = rd16(m + 4);
		op = me_op(action);
		if (op < 4u) {
			s->me[me_slot(cls)][op]++;
		} else if (cls == OMIO_CLASS_DATA && action == OMIO_ACT_RESET) {
			s->mib_reset++;
			s->mib_reset_last_s = now;
		} else if (cls == OMIO_CLASS_DATA && action == OMIO_ACT_MIB_UPLOAD) {
			s->mib_upload++;
			s->mib_upload_last_s = now;
		}
	} else if ((mt & OMIO_MT_AK) && ((OMIO_RESULT_ACTIONS >> action) & 1u)) {   /* a response with a result */
		rpos = m[3] == OMIO_DEV_EXT ? 10u : 8u;
		if (len <= rpos) return;
		r = m[rpos] & 15u;
		d->result[r]++;
		if (r) {
			op = me_op(action);
			if (op < 4u) s->me[me_slot(rd16(m + 4))][OMIO_ME_ERR]++;
			ring_put(s, dir & 1u, action, r, m, now);
		}
	}
}

void omio_count_send(struct omio_stats *s, const u8 *p_data, u32 exchange_len)
{
	u32 mlen, avail;
	if (!s || !p_data || exchange_len < 4u) return;
	mlen = rd32(p_data);
	avail = exchange_len - 4u;
	if (mlen < avail) avail = mlen;
	omio_count(s, OMIO_DIR_UP, p_data + 4, avail);
}

/* the downstream element's count, as omio_on_recv_count counted it (its parse of the FIFO header, verbatim; the event verdict
 * that followed it is the hook's own omio_on_recv since step 3) */
void omio_count_recv(struct omio_stats *st, const u8 *p_data, u32 n)
{
	u32 id, hlen, payload, inner, frame_len;

	if (!p_data || n < 12u) return;
	id = rd32(p_data);
	if (id != OMIO_EV_RX) return;
	hlen = rd32(p_data + 4);
	payload = n - 8u;
	if (hlen < payload) payload = hlen;
	if (payload < 4u + 8u) {
		if (st) st->short_msg++;
		return;
	}
	frame_len = payload - 4u;
	inner = rd32(p_data + 8);
	if (inner >= 4u && inner - 4u < frame_len) frame_len = inner - 4u;
	if (st) omio_count(st, OMIO_DIR_DOWN, p_data + 12, frame_len);
}

static struct omio_stats g_counts;

const struct omio_stats *omio_counters(void)
{
	return &g_counts;
}

/* omcid's loop: the clock word every stamp takes (once per pass, no clock read per message); the first call stamps created_s */
void omio_counters_clock(u64 now_ms)
{
	u32 s = (u32)(now_ms / 1000u);
	if (!g_counts.created_s)
		g_counts.created_s = s;
	g_counts.clock_s = s;
}

static u32 later(u32 a, u32 b) { return a > b ? a : b; }

void omio_counters_add(struct omio_stats *c, const struct omio_stats *p)
{
	u32 i, k;
	if (!c || !p)
		return;
	if (p->created_s && (!c->created_s || p->created_s < c->created_s))
		c->created_s = p->created_s;
	c->attaches += p->attaches;
	c->other_dev += p->other_dev;
	c->short_msg += p->short_msg;
	c->send_fail += p->send_fail;
	c->mib_reset += p->mib_reset;
	c->mib_reset_last_s = later(c->mib_reset_last_s, p->mib_reset_last_s);
	c->mib_upload += p->mib_upload;
	c->mib_upload_last_s = later(c->mib_upload_last_s, p->mib_upload_last_s);
	for (i = 0; i < 2; i++) {
		struct omio_dir_stats *d = &c->dir[i];
		const struct omio_dir_stats *e = &p->dir[i];
		d->last_s = later(d->last_s, e->last_s);
		d->extended += e->extended;
		for (k = 0; k < 4; k++) d->arak[k] += e->arak[k];
		for (k = 0; k < 32; k++) d->action[k] += e->action[k];
		for (k = 0; k < 16; k++) d->result[k] += e->result[k];
	}
	for (i = 0; i < OMIO_ME_SLOTS; i++)
		for (k = 0; k < 4; k++) c->me[i][k] += p->me[i][k];
	if (!c->err_head) {                      /* the previous omcid's last error answers, while this one has none of its own */
		c->err_head = p->err_head;
		memcpy(c->err, p->err, sizeof c->err);
	}
}

void omio_counters_restore(const struct omio_stats *prev)
{
	omio_counters_add(&g_counts, prev);
}

/* the send path's count after the driver returned rc (omci_ioctl, verbatim) */
static inline __attribute__((always_inline)) void page_count_send(int rc, const u8 *p_data, u32 length)
{
	if (rc < 0) g_counts.send_fail++;
	else omio_count_send(&g_counts, p_data, length);
}

/* the receive path's count (omci_ioctl: omio_on_recv_count's counting half) */
static inline __attribute__((always_inline)) void page_count_recv(const u8 *p_data, u32 n)
{
	omio_count_recv(&g_counts, p_data, n);
}


/* {u32 length; u8 message[]}: the message's bytes (the smaller of the length word and what the exchange holds) */
static inline __attribute__((always_inline)) u32 ex_avail(const u8 *p_data, u32 exchange_len)
{
	u32 mlen = (u32)p_data[0] << 24 | (u32)p_data[1] << 16 | (u32)p_data[2] << 8 | p_data[3], avail = exchange_len - 4u;
	return mlen < avail ? mlen : avail;
}

/* an upstream exchange as sent */
static __attribute__((noinline)) void rec_send(const u8 *p_data, u32 exchange_len)
{
	if (!p_data || exchange_len < 4u)
		return;
	(void)omio_record(OMIO_DIR_UP, 0, p_data + 4, ex_avail(p_data, exchange_len));
}

/* one event-FIFO element: an id-4 OMCI frame as received (cut by the element's length word, then by the payload's own
 * length word) */
static __attribute__((noinline)) void rec_recv(const u8 *p, u32 n)
{
	u32 hlen, payload, inner, frame_len;
	if (!p || n < 12u)
		return;
	if (((u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]) != OMIO_EV_RX)
		return;
	hlen = (u32)p[4] << 24 | (u32)p[5] << 16 | (u32)p[6] << 8 | p[7];
	payload = n - 8u;
	if (hlen < payload)
		payload = hlen;
	if (payload < 4u + 8u)
		return;
	frame_len = payload - 4u;
	inner = (u32)p[8] << 24 | (u32)p[9] << 16 | (u32)p[10] << 8 | p[11];
	if (inner >= 4u && inner - 4u < frame_len)
		frame_len = inner - 4u;
	omcid_api_omci_count(OMIO_DIR_DOWN, p + 12, frame_len);
	(void)omio_record(OMIO_DIR_DOWN, 0, p + 12, frame_len);
}

void omio_inproc_record_held(const u8 *msg, u32 len)
{
	if (!msg || len > 2048u)
		return;
	(void)omio_record(OMIO_DIR_UP, OMIO_TRF_DROPPED | OMIO_TRF_INTERNAL, msg, len);
}

/* The two OMCI ids. Out of line so that ioctl() itself stays a frameless tail jump for every other request. */
static __attribute__((noinline)) int omci_ioctl(int fd, unsigned long request, void *arg, ioctl_fn next)
{
	struct gpon_exchange ex;
	int rc;

	if ((u32)request == OMIO_IOC_SEND) {
		if (!arg)
			return next(fd, request, arg);
		memcpy(&ex, arg, sizeof ex);
		rc = next(fd, request, arg);
		page_count_send(rc, ex.p_data, ex.length);         /* the OMCI counters (omci_counters.h) */
		if (rc < 0)
			omcid_api_omci_send_failed();
		else if (ex.p_data && ex.length >= 4u)
			omcid_api_omci_count(OMIO_DIR_UP, (const u8 *)ex.p_data + 4, ex_avail(ex.p_data, ex.length));
		if (rc >= 0)
			rec_send(ex.p_data, ex.length);
		return rc;
	}

	rc = next(fd, request, arg);
	if (rc < 0 || !arg) return rc;
	memcpy(&ex, arg, sizeof ex);
	if (ex.error < 0 || !ex.p_data) return rc;
	page_count_recv(ex.p_data, ex.length);             /* the OMCI counters (omci_counters.h) */
	rec_recv(ex.p_data, ex.length);
	return rc;
}

int omio_hook(int fd, u32 req, void *arg, omio_next_fn next)
{
	return omci_ioctl(fd, req, arg, next);
}

void omio_hook_init(void)
{
	g_counts.attaches = 1u;
}
