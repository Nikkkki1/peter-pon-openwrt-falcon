/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_alarm.h"   /* omcid_notify_enabled: the alarm group's switch (AVCs read it too) */
#include "omcid_ubusapi.h"
#include "omci_wire.h"
#include "omcid_asked.h"   /* an OLT retransmission counted in the ledger */
#include "omcid_olt.h"     /* the OLT's request read by the identification */
#include "omcid_qos.h"
#include "base/base.h"
#include <string.h>

#define RXQ_SLOTS 256u
#define RXQ_BYTES (128u * 1024u)

static struct {
	u32 head, tail, used;      /* byte ring offsets / bytes in use (each entry: u16 length + the frame) */
	u32 n;                     /* frames queued */
	u8  ring[RXQ_BYTES];
	u32 ohead;
	u8  org[RXQ_SLOTS];        /* each queued frame's origin (OMCID_ORIGIN_*: the OLT's FIFO, an rmr) for its drain */
} q;
static u8 g_qorigin;           /* the origin omcid_core_rx queues the next frame under */
static bool g_failsafe;
static bool g_retx_held[2];    /* a cache slot that has ever held a response (the pool count's view, above) */
static omcid_core_held_fn g_held;

void omcid_core_set_held(omcid_core_held_fn fn) { g_held = fn; }

/* the injection ids (omci_wire.h omio_injection_tci: 0xB3DD-0xB3DF, an ME 171 template's; 0xFE00-0xFEFF, omci-utils-ng's) */
bool omcid_core_injection_tci(u16 tci)
{
	return omio_injection_tci(tci);
}

static int core_send(struct omci_ctx *ctx, const struct mib *mib, const u8 *req, omcid_core_tx_fn tx, const u8 *rsp, u32 len)
{
	if (mib && mib->origin == OMCID_ORIGIN_CLI && omcid_core_injection_tci((u16)((u32)req[0] << 8 | req[1]))) {
		if (g_held)
			g_held(rsp, omci_tx_wire_len(rsp, len));
		return 0;
	}
	return tx ? tx(ctx, rsp, len) : 0;
}

void omcid_core_reset(void)
{
	q.head = q.tail = q.used = q.n = 0;
	q.ohead = 0;
	g_failsafe = false;
	g_retx_held[0] = g_retx_held[1] = false;
}

u32 omcid_core_queued(void) { return q.n; }

/* the in-process re-registration's step 4 — the ended session's frames still queued here (processing
 * disabled by `pe 0`) are dropped, as the ended session's FIFO frames are, and the pool count's cached-response slots start
 * empty: what a new process starts with. The failsafe switch is the operator's (kept, like `pe` itself). Returns how many
 * frames were dropped. */
u32 omcid_core_session_drop(void)
{
	u32 n = q.n;
	q.head = q.tail = q.used = q.n = 0;
	g_retx_held[0] = g_retx_held[1] = false;
	return n;
}

u32 omcid_core_pool_size(void) { return q.n + (u32)g_retx_held[0] + (u32)g_retx_held[1]; }

void omcid_core_failsafe_set(bool on) { g_failsafe = on; }
bool omcid_core_failsafe(void) { return g_failsafe; }

/* n <= RXQ_BYTES bytes at the tail / from the head: the part up to the ring's end, then the rest from its start */
static void ring_put(const u8 *p, u32 n)
{
	u32 first = n < RXQ_BYTES - q.tail ? n : RXQ_BYTES - q.tail;
	memcpy(&q.ring[q.tail], p, first);
	memcpy(q.ring, p + first, n - first);
	q.tail = (q.tail + n) % RXQ_BYTES;
}

static void ring_get(u8 *p, u32 n)
{
	u32 first = n < RXQ_BYTES - q.head ? n : RXQ_BYTES - q.head;
	if (p) {
		memcpy(p, &q.ring[q.head], first);
		memcpy(p + first, q.ring, n - first);
	}
	q.head = (q.head + n) % RXQ_BYTES;
}

int omcid_core_queue(const u8 *frame, u32 len)
{
	u8 hdr[2];
	if (!frame || len > OMCID_CORE_MSG_MAX)
		return -2;
	if (q.n >= RXQ_SLOTS)
		return -15;
	if (q.used + 2u + len > RXQ_BYTES)
		return -4;
	hdr[0] = (u8)(len >> 8);
	hdr[1] = (u8)len;
	ring_put(hdr, 2);
	ring_put(frame, len);
	q.used += 2u + len;
	q.org[(q.ohead + q.n) % RXQ_SLOTS] = g_qorigin;
	q.n++;
	return 0;
}

static bool dequeue(u8 *buf, u32 cap, u32 *len)
{
	u8 hdr[2];
	u32 n;
	if (!q.n)
		return false;
	ring_get(hdr, 2);
	n = (u32)hdr[0] << 8 | hdr[1];
	if (n <= cap) {
		ring_get(buf, n);
		*len = n;
	} else {
		ring_get(NULL, n);   /* cannot happen: OMCID_CORE_MSG_MAX <= every caller's buffer */
		*len = 0;
	}
	q.used -= 2u + n;
	q.n--;
	q.ohead = (q.ohead + 1u) % RXQ_SLOTS;
	return true;
}

static int failsafe_rsp(const u8 *req, u32 len, u8 *rsp, int rc, u32 cap)
{
	u8 mt;
	if (len < 8)
		return 0;
	mt = (u8)((req[2] & OMCI_MT_ACTION) | ((req[2] & OMCI_MT_AR) ? OMCI_MT_AK : 0u));
	if (req[3] == OMCI_DEV_BASELINE) {
		if (cap < OMCI_BASELINE_LEN)
			return 0;
		return omci_frame_baseline(rsp, (u16)((u32)req[0] << 8 | req[1]), mt, (u16)((u32)req[4] << 8 | req[5]),
					   (u16)((u32)req[6] << 8 | req[7]), NULL, 0);
	}
	if (rc <= 0)
		return 0;
	rsp[2] = mt;
	return rc;
}

int omcid_core_handle(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		      omcid_core_log_fn log)
{
	static u8 rsp[OMCI_FRAME_MAX];
	struct omci_msg m;
	const u8 *again;
	u32 again_len;
	int rc;
	bool parsed = omci_parse(frame, len, &m) == 0;
	if (ctx && parsed && m.mic_bad)
		ctx->run.mic_bad++;   /* (the extended-format latch is msg_handle's: omcid_notify_rx) */
	if (omcid_retx_lookup(frame, len, &again, &again_len)) {
		int t;
		if (mib && mib->origin == OMCID_ORIGIN_OLT)
			omcid_asked_retx((u16)((u32)frame[0] << 8 | frame[1]));   /* the OLT asked the same again (omcid_asked.h) */
		if (log)
			log("OMCI - retransmit tid 0x%04x", (int)((u32)frame[0] << 8 | frame[1]));
		t = core_send(ctx, mib, frame, tx, again, again_len);
		if (t != 0 && log)
			log("service_retransmission - omci_msg_send failed", 0);
		return 0;
	}
	rc = msg_handle(ctx, mib, frame, len, rsp, sizeof rsp);
	if (g_failsafe && omcid_msg_handle_failed()) {
		if (log)
			log("ActionThread - Got the %d error from msg_handle in failsafe mode", rc);
		rc = failsafe_rsp(frame, len, rsp, rc, sizeof rsp);
	}
	if (rc > 0 && omci_rsp_wants_reply(rsp, (u32)rc)) {
		int t = core_send(ctx, mib, frame, tx, rsp, (u32)rc);
		if (t && log)
			log("service_action - Got the %d error from omci_msg_send", t);
		omcid_retx_store(frame, len, rsp, (u32)rc);
		g_retx_held[(frame[0] >> 7) & 1u] = true;
	} else if (rc < 0 && log) {
		log("msg_handle: %d", rc);
	}
	/* THE IDENTIFICATION reads the OLT's request once it is answered — its MIB reset opens one, a rule of
	 * the walk's `identify` list identifies (omcid_olt.h; nothing without a persona stating modes). A retransmission above is
	 * no new request */
	if (parsed)
		omcid_olt_request(mib, &m);
	if (parsed && !m.ak && m.action == OMCI_ACT_SET && m.class_id == 131 && mib && mib->origin == OMCID_ORIGIN_OLT)
		omcid_td_unit_refresh(ctx, mib);
	omcid_api_frame_done(ctx, mib, frame, len, rsp, rc);
	return 0;
}

int omcid_core_rx(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len, omcid_core_tx_fn tx,
		  omcid_core_log_fn log)
{
	if (len > OMCID_CORE_MSG_MAX)
		return -2;
	g_qorigin = mib ? mib->origin : 0;
	if (!omcid_notify_enabled() || q.n)
		return omcid_core_queue(frame, len);
	return omcid_core_handle(ctx, mib, frame, len, tx, log);
}

/* the core thread's loop: while processing is enabled, the queued frames in order. Returns how many ran. */
u32 omcid_core_drain(struct omci_ctx *ctx, struct mib *mib, omcid_core_tx_fn tx, omcid_core_log_fn log)
{
	static u8 buf[OMCID_CORE_MSG_MAX];
	u32 n = 0, len;
	while (omcid_notify_enabled() && q.n) {
		u8 org = q.org[q.ohead], prev = mib ? mib->origin : 0;
		(void)dequeue(buf, sizeof buf, &len);
		if (mib)
			mib->origin = org;
		if (len)
			(void)omcid_core_handle(ctx, mib, buf, len, tx, log);
		if (mib)
			mib->origin = prev;
		n++;
	}
	return n;
}
