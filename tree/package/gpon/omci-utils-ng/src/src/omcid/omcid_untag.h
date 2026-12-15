/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_UNTAG_H
#define OMCID_UNTAG_H
#include "base/base.h"

struct omci_ctx;

#define OMCID_UT_EXC_PPPOE_BC  13u      /* the exception offsets (drv_onu_resource_gpe.h) */
#define OMCID_UT_EXC_DHCP      20u
#define OMCID_UT_EXC_PPPOE     26u
#define OMCID_UT_EXC_MASK      ((1u << OMCID_UT_EXC_PPPOE_BC) | (1u << OMCID_UT_EXC_DHCP) | (1u << OMCID_UT_EXC_PPPOE))
#define OMCID_UT_LAN_PORT      0u       /* the router's port: lport 0, the module's one Ethernet port */
#define OMCID_UT_GEM_PROFILE   5u       /* every GEM port's (omcid_qos.h OMCID_EXC_PROFILE_GEM, omcid_api_gem.c binds it) */
#define OMCID_UT_EXC_QUEUE_LO  176u     /* the queues the "exc" netdev reads: CPU egress port 0x46's */
#define OMCID_UT_EXC_QUEUE_HI  183u

#define OMCID_UT_CHECK_MS   180000u     /* the check's window after it is armed */

enum { OMCID_UT_K_NONE, OMCID_UT_K_REQUEST, OMCID_UT_K_ANSWER };
enum { OMCID_UT_P_NONE, OMCID_UT_P_DHCP, OMCID_UT_P_PPPOE };
/* one exception frame, classified */
struct omcid_ut_frame {
	bool up;                 /* entering from the router's port (the exception header's direction bits clear) */
	s32  vid;                /* the outer tag's VID as the exception saw it; -1 untagged */
	u8   kind, proto, msg;   /* msg: the DHCP message type / the PPPoE discovery code */
	u8   src[6], dst[6];
	u8   client[6];          /* DHCP: the client hardware address (an OFFER may be broadcast); PPPoE: = dst / src */
};
/* frame = the exception header + the Ethernet frame (as the "exc" socket delivers it): 0 = a request or an answer (*f), < 0 =
 * neither (another exception, a frame cut short, another DHCP / PPPoE message) */
int omcid_ut_parse(const u8 *frame, u32 len, struct omcid_ut_frame *f);
/* is this exception frame one of the observer's (its index DHCP / PPPoE discovery)? The socket layer hands it back unchanged */
bool omcid_ut_index(const u8 *frame, u32 len);
/* one frame seen (the socket layer, on every frame omcid_ut_index takes) */
void omcid_ut_observe(const struct omcid_ut_frame *f, u32 now_ms);

/* arm the check (omcid_svc.c: the start, a re-registration, a router-side setting changed) */
void omcid_ut_check_arm(u32 now_ms);
/* every main-loop pass (omcid_svc_tick): the timers; the exception bits set / cleared on ctx as the watch needs them.
 * Bit 1 = the published state changed (write the document) */
u32  omcid_ut_tick(struct omci_ctx *ctx, u32 now_ms);
/* the exception bits as omcid_ut_tick last left them (true = set) */
bool omcid_ut_exc_on(void);
/* forget everything (the start, a MIB rebuilt keeps the check) */
void omcid_ut_reset(void);
/* the daemon's exit: the exception bits cleared when they are set (no one reads the copies). 0 = done or nothing to do. A crash
 * leaves them set: they went on only over rows that COPY (the precondition above), so the frames are still forwarded and only
 * the copies wait on the exc queue — INFERENCE */
int  omcid_ut_stop(struct omci_ctx *ctx);

/* UNAVAILABLE: the observer's precondition does not hold (above) — nothing was watched */
enum { OMCID_UT_C_OFF, OMCID_UT_C_WATCHING, OMCID_UT_C_ANSWERED, OMCID_UT_C_UNANSWERED, OMCID_UT_C_NO_REQUEST,
       OMCID_UT_C_UNAVAILABLE };
/* the reason code of a check that could not watch (published as `reason`; none = null) */
enum { OMCID_UT_REASON_NONE, OMCID_UT_REASON_OBSERVER };
struct omcid_ut_state {
	u8   check;                          /* OMCID_UT_C_* */
	u8   check_reason;                   /* OMCID_UT_REASON_*: the check could not watch */
	u8   check_proto;
	s32  check_vid;                      /* the VLAN the last answer came on (-1 untagged, -2 none) */
	u32  check_requests, check_answers;
	u32  check_since_ms;
};
const struct omcid_ut_state *omcid_ut_state(void);

#endif
