/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_untag.h"
#include "omcid.h"
#include "omcid_lct.h"   /* omci_api_lan_exception_setup (a profile's masks, OMCID_LAN_EXC_NO_PORT: no port leg), LAN_EXC_CFG_GET */
#include "omcid_mcast.h" /* FIO_GPE_EXCEPTION_QUEUE_CFG_GET */
#include "omcid_qos.h"   /* FIO_GPE_ANI_EXCEPTION_CFG_GET, struct gpe_ani_exception_cfg */
#include <string.h>

#define UT_MACS       4u
#define UT_RETRY_MS   5000u     /* a refused exception write is tried again after this */

static struct {
	struct omcid_ut_state pub;
	u8   mac[UT_MACS][6];      /* the MACs that asked (the router; a second one behind it) */
	u8   nmac;
	u32  chk_t;
	bool exc;                  /* the exception bits are set */
	u8   lan_prof;             /* ... on this LAN profile (the one the router's port is bound to, read by obs_ready) */
	u32  exc_fail_t;           /* the last refused write (0 = none) */
	bool exc_failed;
	u32  flags;                /* bits for the next tick: 2 document */
} U;

static u16 be16(const u8 *p) { return (u16)((u32)p[0] << 8 | p[1]); }

const struct omcid_ut_state *omcid_ut_state(void) { return &U.pub; }
bool omcid_ut_exc_on(void) { return U.exc; }

void omcid_ut_reset(void)
{
	memset(&U, 0, sizeof U);
	U.pub.check_vid = -2;
}

bool omcid_ut_index(const u8 *frame, u32 len)
{
	u32 i;
	if (!frame || len < 4)
		return false;
	i = frame[3] & 31u;
	return i == OMCID_UT_EXC_DHCP || i == OMCID_UT_EXC_PPPOE || i == OMCID_UT_EXC_PPPOE_BC;
}

/* the exception header (as the multicast core reads it, omcid_mcc.c pkt_parse): byte 3 bits 4..0 the exception index, bit 5
 * an 8-byte header (else 4), bits 7..6 the direction (both clear = from the UNI); byte 7 the Ethertype's offset in the
 * Ethernet frame (12 untagged, 16 / 20 / 24 one to three tags) */
int omcid_ut_parse(const u8 *d, u32 len, struct omcid_ut_frame *f)
{
	const u8 *eth, *p, *end;
	u32 hl, eo, et;
	if (!d || !f || len < 8u || !omcid_ut_index(d, len))
		return -1;   /* (byte 7 is read whatever the header's length: the multicast core reads it from a zero-padded copy) */
	memset(f, 0, sizeof *f);
	hl = (d[3] & 0x20u) ? 8u : 4u;
	eo = d[7];
	if (eo != 12 && eo != 16 && eo != 20 && eo != 24)
		return -1;
	if (len < hl + eo + 2u)
		return -1;
	end = d + len;
	eth = d + hl;
	f->up = (d[3] >> 6) == 0;
	memcpy(f->dst, eth, 6);
	memcpy(f->src, eth + 6, 6);
	f->vid = eo >= 16 ? (s32)(be16(eth + 14) & 0x0fffu) : -1;
	et = be16(eth + eo);
	p = eth + eo + 2;
	if (et == 0x8863) {
		if (p + 6 > end)
			return -1;
		f->proto = OMCID_UT_P_PPPOE;
		f->msg = p[1];
		if (f->up && (p[1] == 0x09 || p[1] == 0x19))
			f->kind = OMCID_UT_K_REQUEST;      /* PADI / PADR */
		else if (!f->up && (p[1] == 0x07 || p[1] == 0x65))
			f->kind = OMCID_UT_K_ANSWER;       /* PADO / PADS */
		else
			return -1;
		memcpy(f->client, f->up ? f->src : f->dst, 6);
		return 0;
	}
	if (et == 0x0800) {                     /* IPv4 / UDP / BOOTP (RFC 2131): op, chaddr @28, the cookie @236, options */
		u32 ihl, sport, dport;
		const u8 *u, *b, *o;
		if (p + 20 > end || (p[0] >> 4) != 4 || p[9] != 17)
			return -1;
		ihl = (p[0] & 15u) * 4u;
		if (ihl < 20 || p + ihl + 8 > end)
			return -1;
		u = p + ihl;
		sport = be16(u);
		dport = be16(u + 2);
		if (!((sport == 68 && dport == 67) || (sport == 67 && dport == 68)))
			return -1;
		b = u + 8;
		if (b + 240 > end || b[236] != 99 || b[237] != 130 || b[238] != 83 || b[239] != 99)
			return -1;
		memcpy(f->client, b + 28, 6);
		for (o = b + 240; o < end && *o != 255;) {
			if (*o == 0) {
				o++;
				continue;
			}
			if (o + 2 > end || o + 2 + o[1] > end)
				return -1;
			if (o[0] == 53 && o[1] >= 1) {
				f->msg = o[2];
				break;
			}
			o += 2 + o[1];
		}
		f->proto = OMCID_UT_P_DHCP;
		if (f->up && (f->msg == 1 || f->msg == 3))
			f->kind = OMCID_UT_K_REQUEST;      /* DISCOVER / REQUEST */
		else if (!f->up && (f->msg == 2 || f->msg == 5 || f->msg == 6))
			f->kind = OMCID_UT_K_ANSWER;       /* OFFER / ACK / NAK: the server answered */
		else
			return -1;
		return 0;
	}
	return -1;
}

static bool mac_known(const u8 *m)
{
	for (u8 i = 0; i < U.nmac; i++)
		if (!memcmp(U.mac[i], m, 6))
			return true;
	return false;
}

static void mac_add(const u8 *m)
{
	if (mac_known(m))
		return;
	if (U.nmac < UT_MACS)
		memcpy(U.mac[U.nmac++], m, 6);
	else {
		memmove(U.mac[0], U.mac[1], (UT_MACS - 1u) * 6u);
		memcpy(U.mac[UT_MACS - 1u], m, 6);
	}
}

void omcid_ut_observe(const struct omcid_ut_frame *f, u32 now_ms)
{
	struct omcid_ut_state *s = &U.pub;
	(void)now_ms;
	if (!f || f->kind == OMCID_UT_K_NONE)
		return;
	if (f->kind == OMCID_UT_K_REQUEST) {
		mac_add(f->client);
		if (s->check == OMCID_UT_C_WATCHING) {
			s->check_requests++;
			s->check_proto = f->proto;
			U.flags |= 2u;
		}
		return;
	}
	/* an answer: only one to a MAC that asked counts (a frame for another host on the OLT's side is none of the router's) */
	if (!mac_known(f->client) && !mac_known(f->dst))
		return;
	if (s->check == OMCID_UT_C_WATCHING) {
		s->check_answers++;
		s->check = OMCID_UT_C_ANSWERED;
		s->check_vid = f->vid;
		s->check_proto = f->proto;
		U.flags |= 2u;
	}
}

void omcid_ut_check_arm(u32 now_ms)
{
	struct omcid_ut_state *s = &U.pub;
	s->check = OMCID_UT_C_WATCHING;
	s->check_reason = OMCID_UT_REASON_NONE;
	s->check_proto = OMCID_UT_P_NONE;
	s->check_vid = -2;
	s->check_requests = s->check_answers = 0;
	s->check_since_ms = now_ms;
	U.chk_t = now_ms;
	U.flags |= 2u;
}

/* THE OBSERVER'S PRECONDITION (omcid_untag.h): true = each of the three rows copies (snooping 1) to a queue the "exc" netdev
 * reads, the router's LAN port's profile is read (into U.lan_prof) and every GEM port of omcid's is on the GEM profile; false =
 * anything else, a refused read included — then no bit may go on */
static bool obs_ready(struct omci_ctx *ctx)
{
	static const u8 rows[3] = { OMCID_UT_EXC_PPPOE_BC, OMCID_UT_EXC_DHCP, OMCID_UT_EXC_PPPOE };
	const struct omci_map *g = &ctx->api.qos.gemctp;
	struct gpe_lan_exception_cfg_751 l;
	for (u32 i = 0; i < 3u; i++) {
		u32 q[5] = { rows[i], 0, 0, 0, 0 };   /* {index} -> {index, queue, snooping, no_exception_policer, remove_meta} */
		if (omci_api_issue(ctx, OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_GET, q, sizeof q) != 0 || q[2] != 1u ||
		    q[1] < OMCID_UT_EXC_QUEUE_LO || q[1] > OMCID_UT_EXC_QUEUE_HI)
			return false;
	}
	memset(&l, 0, sizeof l);
	l.lan_port_index = OMCID_UT_LAN_PORT;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_LAN_EXC_CFG_GET, &l, sizeof l) != 0 || l.exception_profile >= 8u)
		return false;
	for (u32 i = 0; i < g->n; i++) {
		struct gpe_ani_exception_cfg a = { g->idx[i] & 0xffffu, 0, 0 };   /* the CTP map's value: gem_port_id << 16 | gpix */
		if (omci_api_issue(ctx, OMCID_IOC_GPE_ANI_EXC_CFG_GET, &a, sizeof a) != 0 ||
		    a.ds_exception_profile != OMCID_UT_GEM_PROFILE)
			return false;
	}
	U.lan_prof = (u8)l.exception_profile;
	return true;
}

/* the precondition does not hold: nothing is watched — a check ends unavailable and says why */
static void unavailable(void)
{
	struct omcid_ut_state *s = &U.pub;
	if (s->check == OMCID_UT_C_WATCHING) {
		s->check = OMCID_UT_C_UNAVAILABLE;
		s->check_reason = OMCID_UT_REASON_OBSERVER;
		U.flags |= 2u;
	}
}

/* the exception bits on / off: the router's LAN port's profile (its requests, ingress) and the GEM ports' (the answers,
 * downstream ingress) */
static int exc_set(struct omci_ctx *ctx, bool on)
{
	u32 set = on ? OMCID_UT_EXC_MASK : 0u, clr = on ? 0u : OMCID_UT_EXC_MASK;
	int rc = omci_api_lan_exception_setup(ctx, OMCID_LAN_EXC_NO_PORT, U.lan_prof, set, clr, 0, 0);
	if (rc == 0)
		rc = omci_api_lan_exception_setup(ctx, OMCID_LAN_EXC_NO_PORT, OMCID_UT_GEM_PROFILE, set, clr, 0, 0);
	return rc;
}

int omcid_ut_stop(struct omci_ctx *ctx)
{
	int rc;
	if (!U.exc || !ctx)
		return 0;
	rc = exc_set(ctx, false);
	if (rc == 0)
		U.exc = false;
	return rc;
}

u32 omcid_ut_tick(struct omci_ctx *ctx, u32 now_ms)
{
	struct omcid_ut_state *s = &U.pub;
	u32 out;
	bool want;
	if (s->check == OMCID_UT_C_WATCHING && (u32)(now_ms - U.chk_t) >= OMCID_UT_CHECK_MS) {
		s->check = s->check_requests >= 2u ? OMCID_UT_C_UNANSWERED : OMCID_UT_C_NO_REQUEST;
		U.flags |= 2u;
	}
	want = s->check == OMCID_UT_C_WATCHING;
	if (ctx && want != U.exc && (!U.exc_failed || (u32)(now_ms - U.exc_fail_t) >= UT_RETRY_MS)) {
		if (want && !obs_ready(ctx))
			unavailable();   /* the precondition read right before every write (a check that cannot watch ends at its
					  * first tick, not after its window; a retried write never acts on an earlier answer) */
		else if (exc_set(ctx, want) == 0) {
			U.exc = want;
			U.exc_failed = false;
		} else {
			U.exc_failed = true;
			U.exc_fail_t = now_ms;
		}
	}
	out = U.flags;
	U.flags = 0;
	return out;
}
