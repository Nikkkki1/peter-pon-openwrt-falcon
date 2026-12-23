/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_MCC_H
#define OMCID_MCC_H
#include "omcid.h"
#include "base/base.h"
#include <sys/socket.h>

#define OMCID_MCC_PORTS            4u      /* DATA: MCC_PORT_MAX — mcc_init's 4 ports, every `sltiu ...,4` port bound */
#define OMCID_MCC_PKT_MAX          2048u
#define OMCID_MCC_VLAN_UNAWARE_SVID 4097u  /* DATA: the wlist vid "unaware" value (flow_control / rec_process `4097`) */

enum omci_mcc_vlan_mode { OMCI_MCC_VLAN_UNAWARE = 0, OMCI_MCC_VLAN_AWARE = 1 };

/* one multicast flow as the ME handlers describe it (DATA shape: stock's mcc_mc_flow {cvid, svid, da[16], sa[16], ca[16]};
 * an IPv4 address sits in bytes 12..15, an IPv6 address fills all 16 with byte 0 = 0xFF) */
struct omci_mcc_flow {
	u16 cvid, svid;
	u8 da[16], sa[16], ca[16];
};
struct omci_mcc_flow_range {   /* stock mcc_mc_flow_range {cvid, svid, {da_s, da_e, sa, ca}} */
	u16 cvid, svid;
	u8 da_s[16], da_e[16], sa[16], ca[16];
};

/* =============================================================================== the ME-side API (stock names) ===
 * me_id = the ME 310 / 311 instance (= its ME 47 bridge port). Return 0 or < 0 (stock: -2 a port out of range, -14 a bad
 * monitor type, an ioctl's error, -4 no free entry). */
int omci_mcc_vlan_mode_set(struct omci_ctx *ctx, u8 mode);
u8 omci_mcc_vlan_mode_get(void);   /* the mode last set (omcid_me_mcast.c's mode rule sets it again only on a change) */
void omci_mcc_ports_forget(struct omci_ctx *ctx);                           /* every port's groups: a MIB teardown */
int omci_mcc_port_reset(struct omci_ctx *ctx, u16 me_id);
int omci_mcc_port_static_flow_create(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow *f);
int omci_mcc_port_static_flow_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow *f);
int omci_mcc_port_static_flow_range_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow_range *r);
int omci_mcc_port_dynamic_flow_range_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow_range *r);
int omci_mcc_port_monitor_data_get(struct omci_ctx *ctx, u16 me_id, u8 type, u32 *val);
int omci_mcc_port_agl_get(struct omci_ctx *ctx, u16 me_id, u32 row, u8 *buf, u32 cap, u32 *num);
int omci_mcc_policy_lgl_get(struct omci_ctx *ctx, u16 class_id, u16 me_id, u8 *buf, u32 cap, u32 *num);

/* the owner's TV choice changes the tag the router sends its joins with; the
 * service package rows of ME 310 (attribute 6, VID UNI) name the tag the OLT's design expects there. While on, a join on
 * LAN port `port` whose client VID (the exception header's, 4096 = untagged) is `from` is matched as `to` — the router's tag
 * in the OLT's design. Set by the placement's compile (omcid_place.h R7's TV arm); off = every client VID as received */
void omci_mcc_tv_cvid_set(bool on, u8 port, u16 from, u16 to);
void omci_mcc_tv_block_set(struct omci_ctx *ctx, bool on, u8 port);

/* ======================================================================================= the daemon side ======== */
struct omci_mcc_io {
	void *user;
	/* re-inject one processed frame (exception header included) on the exception path; 0 or < 0 */
	int (*send)(void *user, const u8 *frame, u32 len);
	/* monotonic milliseconds (the aging timers, the 1-s rate-limit window). NULL = time stands at 0. */
	u64 (*now_ms)(void *user);
};
int  omci_mcc_init(struct omci_ctx *ctx, const struct omci_mcc_io *io);
void omci_mcc_reset(void);                       /* forget every port's state + the io (process start / tests; no ioctl) */
/* the same start-up step a NEW process runs, for the in-process re-registration (omcid_reload.c): the state reset
 * and omci_mcc_init again with the io the socket set up (kept apart from the state, which the MIB rebuild's omci_mcc_reset
 * clears; the socket stays open). Before any omci_mcc_init with an io: -1, nothing. */
int  omci_mcc_reinit(struct omci_ctx *ctx);
/* one frame from the exception socket: parsed, processed, re-injected through io->send unless dropped. Returns 1 sent,
 * 0 dropped (stock: an unsupported / blocked / malformed packet, a rate-limited or unauthorised report), < 0 a send error. */
int  omci_mcc_rx(struct omci_ctx *ctx, const u8 *frame, u32 len);
/* run every due MCC timer (group aging; ME 309/65531's 1-s subscriber refresh) — call on each loop turn */
void omci_mcc_tick(struct omci_ctx *ctx);
s64  omci_mcc_next_due_ms(void);                 /* the earliest due time (io->now_ms clock), -1 = nothing pending */
u64  omci_mcc_now_ms(void);                      /* io->now_ms, 0 without one (the ME group's 1-s timers use it too) */

/* what the core holds and did, for a reader; no decision of the core
 * reads any of it. omci_mcc_groups: every group, port by port and flow by flow in the core's list order, into out (cap
 * entries; NULL / 0 = count only) — the total returned (more than cap: the rest not written). Per group: the LAN port, its
 * flow's FID / client VID (4096 = none) and the group's svid (the outer tag's VID, 0 untagged), the address (IPv4 in da[0..3],
 * IPv6 whole — the core's form), EXCLUDE or INCLUDE, its LINKED sources (the RFC 3376 state the forwarding entry carries: an
 * INCLUDE group's allowed sources, an EXCLUDE group's blocked ones; *any* not listed) — nsrc counts them all, the first
 * OMCI_MCC_INFO_SRC kept —, its clients (the IGMP / MLD senders: the router's address) the same way, the largest imputed
 * bandwidth of its sources (ME 311's), the clock (io->now_ms) at its creation and at the last report record naming it, and
 * its aging timer (armed by a query, cleared by a report).
 * omci_mcc_change: moves whenever the groups may have changed (a group made / deleted, a report record processed).
 * omci_mcc_stats: per exception frame since the process started (a MIB rebuild forgets the groups, not these). */
#define OMCI_MCC_INFO_SRC 8u
#define OMCI_MCC_INFO_CLT 4u
struct omci_mcc_group_info {
	u8 port, fid;
	u16 cvid, svid;
	bool v6, is_static, exclude, age_armed;
	u8 da[16];
	u32 nsrc, nclt;
	u8 src[OMCI_MCC_INFO_SRC][16];
	u8 clt[OMCI_MCC_INFO_CLT][16];
	u32 ibw;
	u64 joined_ms, report_ms, age_due_ms;
};
u32 omci_mcc_groups(struct omci_mcc_group_info *out, u32 cap);
/* every group the core holds, in omci_mcc_groups' order, handed to fn one at a time (the info is
 * the caller's only for the call) — the count returned. A reader that must look at EVERY group (not the first `cap`) */
u32 omci_mcc_groups_each(void (*fn)(const struct omci_mcc_group_info *g, void *user), void *user);
u32 omci_mcc_change(void);
/* does profile prof (an ME 309 or 65531) carry access-control rows,
 * and does one of them — dynamic or static — name group da (the core's address form: IPv4 in da[0..3], IPv6 whole)? The
 * core's own row matchers (omci_policy_wlist's), the source ignored. -1 = the profile has no row at all (no list), 0 = rows,
 * none names it, 1 = a row names it. */
int omci_mcc_acl_covers(const struct me *prof, const u8 da[16]);
enum omci_mcc_bad {
	OMCI_MCC_BAD_EXCEPTION = 0,   /* no IGMP / MLD exception header (exception index other than 23) */
	OMCI_MCC_BAD_TAGGING,         /* a tag layout the core does not read, or PPPoE carrying other than IP */
	OMCI_MCC_BAD_CHECKSUM,        /* an IPv4 header checksum error */
	OMCI_MCC_BAD_NOT_IGMP,        /* not IGMP / MLD: an IP version other than 4 / 6, an IPv4 protocol other than IGMP, an IPv6
				       * packet without an MLD message (another next header, an extension header the walk ends on) */
	OMCI_MCC_BAD_SHORT,           /* a header runs past the frame or its packet, or a message is cut short */
	OMCI_MCC_BAD_TYPE,            /* an IGMP / ICMPv6 message type the core does not take (stats.last_type) */
	OMCI_MCC_BAD_DIRECTION,       /* the wrong way: a query from the router's side, a report or leave from the OLT's, an IGMPv1
				       * report (blocked everywhere) */
	OMCI_MCC_BAD_N
};

/* the step a report or query stopped at when its processing failed (stats.failed_why) */
enum omci_mcc_step {
	OMCI_MCC_STEP_SUBSCRIBER = 0, /* the port's ME 310 or its ME 309 profile (rate limit, port lookup) */
	OMCI_MCC_STEP_LIST,           /* the profile's access control lists and the restrictions they set */
	OMCI_MCC_STEP_BRIDGE,         /* the port's bridge and its forwarding id */
	OMCI_MCC_STEP_TABLE,          /* the multicast bridge ports' chain to ME 281 and ME 268 (the address table) */
	OMCI_MCC_STEP_MEMORY,         /* no room for a flow, group, client or rate limiter */
	OMCI_MCC_STEP_FORWARD,        /* writing the group's forwarding entries */
	OMCI_MCC_STEP_QUERY,          /* a query from the OLT's side */
	OMCI_MCC_STEP_N
};
#define OMCI_MCC_QVIDS 8u
struct omci_mcc_stats {
	u32 reports;        /* membership reports taken (IGMPv2/v3, MLDv1/v2 reports and leaves) */
	u32 leaves;         /* report RECORDS that leave a group: INCLUDE {} (IGMPv2 Leave, MLDv1 Done, a v3 TO_IN {}) */
	u32 queries;        /* queries taken (from the OLT's side) */
	u32 rate_dropped;   /* reports dropped by ME 309's upstream rate limit */
	u32 refused;        /* reports dropped because no record was allowed (the access control list, unauthorised joins) */
	u32 malformed;      /* frames the core could not take: the sum of why[] */
	u32 why[OMCI_MCC_BAD_N];   /* ... each by its reason */
	bool has_last_type;
	u8 last_type;       /* the message type of the last frame refused for its type (OMCI_MCC_BAD_TYPE) */
	u32 own;            /* the module's OWN frames sent on the exception interface (the socket sees every frame there, its
			     * own kernel's included — omci_mcc_own_frame); never parsed, never counted as malformed */
	u32 failed;         /* frames whose processing failed (a driver error, no memory): the sum of failed_why[] */
	u32 failed_why[OMCI_MCC_STEP_N];   /*... each by the step it stopped at */
	u32 outside_table;
	/* the VLANs the queries come on (the evidence for the TV's VLAN where the OLT names none): the
	 * first OMCI_MCC_QVIDS in first-seen order (vid 0 = untagged or priority-tagged), the queries on any further one apart */
	u8 nqvid;
	struct omci_mcc_qvid { u16 vid; u32 n; } qvid[OMCI_MCC_QVIDS];
	u32 qvid_other;
	/* ... and the LAST frame whose processing failed: the step it stopped at, the driver request that failed in it (when one
	 * did), its result, the core's time in seconds — "a join was taken and made its entry" told apart from "TV is set up" */
	bool has_failed_last, failed_last_has_req;
	u8 failed_last_step;
	u32 failed_last_req, failed_last_at_s;
	int failed_last_rc;
};
const struct omci_mcc_stats *omci_mcc_stats(void);
void omci_mcc_stats_reset(void);   /* tests */
/* the daemon's socket saw a frame the module itself SENT on the exception interface (PACKET_OUTGOING: another
 * sender's — the kernel's own IPv6 — never the core's re-injection, which the socket does not see): counted, nothing else */
void omci_mcc_own_frame(void);

#if defined(__mips__)
int omci_mcc_sys_open(struct omci_ctx *ctx);
int omci_mcc_sys_rx(struct omci_ctx *ctx);
#endif

#endif
