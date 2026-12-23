/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_PLACE_H
#define OMCID_PLACE_H
#include "base/base.h"
#include "omcid_svc.h"

struct omci_ctx;
struct mib;

#ifndef OMCID_PLACE_R6_REALISE
#define OMCID_PLACE_R6_REALISE 1
#endif

/* compile the overlay from the MIB in ctx->mib and the intent, realise it (omcid_overlay_apply) and keep the Service Map's
 * model: the number of entries in force, < 0 = a write was refused (the map says which in conflicts) */
int  omcid_place_compile(struct omci_ctx *ctx, const struct omcid_intent *in, u32 now_ms);
bool omcid_place_lan_owner(struct omci_ctx *ctx, u16 bp_inst);
/* bp_uni_core, after the LAN owner wrote the LAN port's own row: which bridge port holds the LAN now (the compile re-runs the
 * update of the port it names when another one holds it) */
void omcid_place_lan_bound(struct omci_ctx *ctx, u16 bp_inst);
void omcid_place_olt_ev(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 inst, const u8 *content, u32 len);
/* ... before a Create of ME 78 runs (content: its set-by-create attributes) */
void omcid_place_olt_78(struct omci_ctx *ctx, struct mib *mib, u16 inst, const u8 *content, u32 len);
/* TV281, msg_handle, an OLT Create / Set of an ME 47 making it a bridge port of TP type 6 (attributes 3 / 4), before the handler
 * runs: the LOCAL TP-6 port a service profile pointer gave that ME 281 (omcid_place.c place_mc_attach) is deleted first — the
 * OLT's port wins and the GEM port is never bridged twice; the next compile names none */
void omcid_place_olt_bp(struct omci_ctx *ctx, struct mib *mib, u8 action, u16 inst, const u8 *content, u32 len);
bool omcid_place_mc_tags(const struct mib *mib, u16 sub, u8 *us_ctrl, u16 *us_tci, u8 *ds_ctrl, u16 *ds_tci);
bool omcid_place_me78_rows(const struct mib *mib, u16 inst, u8 (*rows)[16], u32 max, u32 *n, u32 *lan, u16 *drop, u32 *ndrop);
u32  omcid_place_owner_rows(const struct mib *mib, u16 inst, u8 (*rows)[16], u32 max);
u32  omcid_place_owner_drops(const struct mib *mib, u16 inst, u16 *vids, u32 max);
bool omcid_place_outer_row(const u8 *row, u16 *outer, u16 *inner);
/* is `row` the row of an owner's tvlan "R:S.R" (the router's VLAN R carried inside operator VLAN S) the last compile placed (P's
 * ME 171 or the ME 78 merge) — true + *outer S / *inner R (either may be NULL). Its upstream action is the vendor table's (S
 * added over the router's tag); its downstream one, S removed from [S, R], is omcid_me_vlan.c's */
bool omcid_place_nested_row(const u8 *row, u16 *outer, u16 *inner);
/* is `row` the row of the owner's tvlan pair u:V.R (the router's untagged frames carried as [V, R]) the last compile placed (P's ME
 * 171 or the ME 78 merge) — true + *outer V / *inner R (either may be NULL). Its upstream action is the vendor table's (both tags
 * added); its downstream one, both removed from [V, R], is omcid_me_vlan.c's */
bool omcid_place_wrapped_row(const u8 *row, u16 *outer, u16 *inner);
bool omcid_place_veip_fallback(struct mib *mib, u16 self, u16 ptr, u16 *veip);

u32  omcid_bridge_pmapper_resolve(struct omci_ctx *ctx, struct mib *mib);

#define OMCID_PL_SVC_MAX  24u
#define OMCID_PL_VIDS     8u
#define OMCID_PL_CONF_MAX 8u
/* a conflict's source (conf[].src, the map's conflicts[].source "olt" / "owner" / "module"): whose intent it could not place */
enum { OMCID_PL_BY_OLT, OMCID_PL_BY_OWNER, OMCID_PL_BY_MODULE };
#define OMCID_PL_UNK_MAX  8u
#define OMCID_PL_TC_MAX   16u
#define OMCID_PL_VID_UNTAGGED (-1)    /* router_vid / olt_vid: untagged */
#define OMCID_PL_VID_NULL     (-2)    /* not established */
#define OMCID_PL_VID_ANY      (-3)    /* every VID (a multicast flow with no VID list; an IGMP join as the router sent it) */
#define OMCID_PL_VID_SEVERAL  (-4)    /* r_vid of a downstream-only service on several router VLANs: written null, its pairs say each */
struct omcid_pl_vid { s32 router_vid, olt_vid; s8 pcp;    /* pcp -1 = null (the priority is copied or not set) */
		      s8 rpcp;                           /* the router-side priority the row filters on (-1 = any) */
		      u8 ety; };                         /* the row's Ethertype filter (G.988 9.3.13 code; 0 = none) */
#define OMCID_PL_STK_MAX 4u
struct omcid_pl_stk {
	s32 router_outer;                 /* the router's outer tag's VID; OMCID_PL_VID_NULL = none: the router's own tag rides inside */
	s32 olt_outer;
	s32 inner;                        /* the inner tag, kept both ways: a VID, or OMCID_PL_VID_ANY (a VID no other row names) */
	s32 tpid;                         /* the TPID the outer tag reaches the OLT with: 0x8100, the table's output TPID (ME 171
					   * attr 4), -1 = copied from the router's own frame (not known) */
};
/* what the OLT provisioned for one GEM port of a service (its CTP, ME 268, and what its pointers name), read at the compile.
 * A pointer that names no ME reads as absent (has_* false) */
struct omcid_pl_rate { u32 cir, pir; };            /* ME 280 attrs 1 / 2, bytes per second (G.988 9.2.12) */
#define OMCID_PL_GEMS 8u
struct omcid_pl_gem {
	u16 id, ctp;                      /* GEM port id (ME 268 attr 1), the CTP's instance */
	u8  dir;                          /* ME 268 attr 3 (G.988 9.2.3): 1 UNI-to-ANI (up), 2 ANI-to-UNI (down), 3 both */
	u8  pbits;                        /* bit p = p-bit p selects this GEM port (the service's 802.1p mapper); has_pbits */
	bool has_pbits, has_tcont, has_alloc, has_queue, has_up, has_down;
	u16 tcont, alloc;                 /* ME 262 instance (attr 2), its Alloc-ID (ME 262 attr 1; none = 0x00ff / 0xffff) */
	u16 queue, q_prio;                /* the upstream priority queue the module programs for it (omcid_gemctp_us_queue -> ME 277;
					   * has_queue false: none, or no ME 277 of that id) and its priority (attr 6 bits 15:0) */
	u8  q_weight, q_policy;           /* ME 277 attr 8; the policy serving it: its scheduler's (ME 278 attr 3), else its
					   * T-CONT's (ME 262 attr 3) — 1 strict priority, 2 weighted round robin, else unknown */
	struct omcid_pl_rate up, down;    /* ME 268 attr 5 / attr 9 -> ME 280 */
	s32 tcont_olt, queue_olt;
};
/* the multicast subscriber of the router's bridge port and its profile, as omcid's own handlers realise them
 * (msc_update, omcid_me_mcast.c; G.988 9.3.27 / 9.3.28) */
struct omcid_pl_igmp {
	bool has_sub, has_prof;
	u16 sub;                          /* ME 310 instance (= the router's bridge port, G.988 9.3.28) */
	u16 prof_cls, prof_inst;          /* ME 309 / 65531: the first package row's profile, else attr 2 */
	u8  version;                      /* 309 attr 1: 1-3 IGMP, 16 / 17 MLD v1 / v2 */
	u8  us_ctrl, ds_ctrl;             /* attr 5; attr 16 byte 0 (0 when a ZTE ME 65282 of the profile's id exists) — as
					   * realised: a G-010G-R's ALU 4.0 rule over them (omcid_alu.h) */
	u16 us_tci, ds_tci;
	bool zte;                         /* a ZTE ME 65282 of the profile's id sets the downstream tags */
	u8  alu;
	u16 alu_us, alu_ds;               /* ... the 65297 / 65305 instance that decided each */
	u32 groups;                       /* the dynamic access control list's rows (309 attr 7 / 65531 attr 7) */
};
struct omcid_pl_svc {
	u16 me47, bridge, tp_cls, tp_inst;
	u8  port_num, ngem, nus, nds;
	bool mc;
	bool unbridged;
	bool absent_uni;                  /* its bridge serves only UNIs (PPTP / VEIP) this module does not have */
	bool video;                       /* an RF video UNI (PPTP video UNI, ME 82 tp_inst) the OLT set up — the
					   * module has no RF output (id video:0x<inst>, no bridge, no ANI side) */
	struct omcid_pl_igmp igmp;        /* multicast only */
	struct omcid_pl_gem gem[OMCID_PL_GEMS];   /* sorted by GEM port id */
	struct omcid_pl_vid us[OMCID_PL_VIDS], ds[OMCID_PL_VIDS];
	u8  nstk;
	struct omcid_pl_stk stk[OMCID_PL_STK_MAX];
	const char *role;                 /* unicast | multicast | broadcast | rf (video) */
	const char *delivered;            /* yes | no | unknown */
	char why[144];
	u16 rules;                        /* bit n-1 = Rn (R1-R8: R9 places no row) */
	/* the three columns of the Connection page, codes for the page to translate */
	struct {
		bool has_point, point_present;   /* the UNI-side point of its bridge (the router point's in P's bridge) */
		u16 point_cls, point_inst;
		bool any;                        /* its ANI port admits every VID (no filter) */
		u8  nvids;
		u16 vids[12];                    /* the operator VIDs its ANI port's filter admits */
		u8  nolt;
		struct { s32 router_vid, olt_vid; } olt[OMCID_PL_VIDS];   /* the pairs the OLT's own rows at P give it */
	} plan;
	const char *decision;             /* passed | translated | routed | stored_only | owner_override | not_delivered */
	const char *reason;
	const char *purpose;              /* internet | tv | voice | management | unknown */
	const char *purpose_src;          /* how it was decided (NULL with unknown) */
	s32 r_vid;                        /* the router side: OMCID_PL_VID_UNTAGGED, a VID, OMCID_PL_VID_ANY, OMCID_PL_VID_SEVERAL,
					   * NULL when not delivered */
	s8  r_pcp;                        /* the priority the router must send (a row keys on it), -1 none */
	bool stored;                      /* the OLT's Create of its bridge port was stored, not realised */
	/* how the service reaches the router and who chose it — `delivery` in the document: the operator VID a
	 * choice of the owner's keys on (its only VID, no other unicast service of its bridge taking it; NULL = none: not choosable),
	 * the delivery in force (tagged / untagged / vlan / stacked / nested / wrapped / any / mixed / none) and whose rule made it
	 * (engine / owner) */
	s32 d_olt_vid;
	const char *d_choice, *d_by;
	u16 d_outer;
	/* ... and the IP host the OLT ends one of its VLANs at (the `ip_host` member; has false = none) */
	struct {
		bool has;
		u16 port, cls, inst;              /* the OLT's IP-host bridge port (TP type 4) and the IP host it names (ME 134 / 347) */
		u16 vid;                          /* the VID (the first of the service's that the IP-host port takes) */
		bool passed;                      /* R8's IP-host arm delivers it to the router as well */
		const char *kept;                 /* not passed: mgmt_vlan · olt_address · two_services · router_filter; NULL */
		const char *address;              /* the IP host's addressing the OLT configured: dhcp · static; NULL = none */
		bool sip;                         /* the OLT set up SIP (a SIP agent / user, ME 150 / 153) */
		bool has_mac;
		u8 mac[6];                        /* the IP host's MAC as the OLT last read it (ME 134 attr 2) — personal */
	} host;
	struct {
		bool has;
		u8  pbit;                         /* the p-bit the router's frames reach the mapper with */
		u8  slots;                        /* bit p = p-bit p names a GEM port with an upstream direction (0: none does) */
		s8  to_pbit;                      /* the slot the owner's re-marking takes: a priority an OLT row of the service sets when
						   * its slot has a GEM port, else the lowest such slot; -1 = no slot has one */
		bool router_own;                  /* the p-bit is the router's own (copied or left as sent) */
		bool unmarked;                    /* the frames reach the mapper untagged: its unmarked frame option gave the p-bit */
		s32 router_vid;                   /* the router form judged (a VID, OMCID_PL_VID_UNTAGGED) */
	} gap;
};
#define OMCID_PL_REASON_PBIT_GAP "pbit_gap"
/* how the router's untagged frames are handled (untagged.source) — reported, never chosen by the module */
#define OMCID_PL_UT_NONE   0u   /* the router's port is on no bridge of the OLT's yet */
#define OMCID_PL_UT_OLT    1u   /* as the OLT set up the router's port: its ME 171 / ME 78 rule, its filters, or no VLAN
				 * operation at all (unchanged) — whether or not a service takes them */
#define OMCID_PL_UT_OWNER  2u   /* the owner's uvlan */
struct omcid_pl_untag {
	u8  source;
	s32 vid;                          /* what the OLT receives for them: a VID, OMCID_PL_VID_UNTAGGED, OMCID_PL_VID_NULL (dropped
					   * or not known) */
	s8  pcp;                          /* the priority added (-1 none / not known) */
	char why[160];
};
/* how the router point was chosen (router_point.source) */
#define OMCID_PL_SRC_PLAN   1u   /* the OLT's own port whose bridge carries its services is on this point (R1) */
#define OMCID_PL_SRC_ROUTED 2u   /* the OLT put its services on another point (one the module lacks, or another LAN): they are
				  * realised at this point (R2 / R5) */
#define OMCID_PL_SRC_MODULE 3u   /* no point of the OLT's carries a service: the module's own point P0 (R1 / R2 on a port
				  * without services, R3, or no LAN yet) */
#define OMCID_PL_PLAN_MAX   8u   /* the plan's points the map lists */
struct omcid_pl_plan { u16 port, bridge, cls, inst; bool present; u8 services; };
/* where a local setting (uvlan / tvlan pair / mgmt_vlan) stands, as a code (struct omcid_pl_local.reason).
 * Not in force: */
#define OMCID_PL_R_OLT_ME78        "olt_me78"         /* the OLT sets the router port's VLAN handling with ME 78; its rule stands */
#define OMCID_PL_R_LAN_SLOT_HELD   "lan_slot_held"    /* the router port's VLAN handling slot is taken by another ME of the OLT's */
#define OMCID_PL_R_NO_LOCAL_ID     "no_local_id"      /* no free instance for the module's own rule / management port */
#define OMCID_PL_R_NO_BRIDGE       "no_bridge"        /* the OLT has put the router's port on no bridge yet */
#define OMCID_PL_R_NO_ROUTER_POINT "no_router_point"  /* the MIB file in use has no Ethernet UNI or VEIP for the router */
#define OMCID_PL_R_WRITE_FAILED    "write_failed"     /* the module could not write its rule (or create its management port) */
#define OMCID_PL_R_PAIR_REPLACED   "pair_replaced"    /* a later pair with the same router VLAN and priority is the one used */
#define OMCID_PL_R_NOT_RECEIVED    "not_received"     /* written, but the walk of the programmed sets (first match) says the
							* router does not receive its operator VLAN in this form, or its frames in
							* this form do not reach that VLAN (another local setting for it comes first) */
#define OMCID_PL_R_FILTER_REFUSES  "filter_refuses"   /* a service carries it, but the router's own bridge port's VLAN filter does
							* not admit it and cannot take it (R7's admission: why names it) */
#define OMCID_PL_R_OLT_MGMT_PORT   "olt_mgmt_port"    /* the OLT sets up the module's own management port itself */
#define OMCID_PL_R_NO_IP_HOST      "no_ip_host"       /* the MIB file in use has no IP host of the module (THE IP host, omcid_me_uni.c) to end the VLAN on */
/* the owner's TV delivery (local.tv.reason). Not in force: */
#define OMCID_PL_R_NO_TV           "no_tv"            /* the OLT set up no TV (multicast) service that reaches the router's port */
#define OMCID_PL_R_PROFILE_NO_SUBSCRIBER "profile_no_subscriber" /* a multicast profile of the OLT's, no subscriber
						       * (ME 310) for the router's port */
#define OMCID_PL_R_NO_PORT_VLAN_SET "no_port_vlan_set" /* no subscriber, and the router's port has no VLAN handling of
						       * its own: the TV's tag would reach every frame */
#define OMCID_PL_R_JOINS_DROPPED   "joins_dropped"    /* the router's channel requests on the chosen VLAN would not reach
						       * the operator (the router port's rules drop them, or no service takes them) */
#define OMCID_PL_R_ZTE_TAGS        "zte_tags"         /* the OLT's ZTE ME 65282 sets the TV's downstream tags itself */
#define OMCID_PL_R_JOIN_VLAN_UNKNOWN "join_vlan_unknown" /* the module cannot tell which VLAN the OLT expects the joins on,
						       * or where the router port's rules send them */
#define OMCID_PL_R_TWO_TAGS        "two_tags"         /* the OLT expects the joins with two tags: the module cannot add both */
#define OMCID_PL_R_OLT_CONTROL     "olt_control"      /* the OLT's profile names a tag control the module does not realise */
/* In force (with `carried`): */
#define OMCID_PL_R_IN_FORCE        "in_force"         /* in force, and a service of the OLT carries what it sends */
#define OMCID_PL_R_NOT_CARRIED     "not_carried"      /* in force, but no port towards the OLT in the router's bridge admits it */
#define OMCID_PL_R_PER_GEM_RULE    "per_gem_rule"     /* in force; only a port behind its own per-GEM VLAN rule takes it (unknown) */
#define OMCID_PL_R_MAP_FULL        "map_full"         /* in force; the OLT set up more services than the map holds (unknown) */

struct omcid_pl_map {
	bool compiled;
	u32 mib_gen, compiled_ms;
	bool has_p, has_lan;
	u16 p_cls, p_inst, lan_bridge, lan_port;
	u8  lan_rule;
	u8  p_src;                        /* OMCID_PL_SRC_* */
	bool p_held;                      /* the choice was kept against a later plan: traffic has passed on it */
	char p_why[160];
	u32 nplan;
	struct omcid_pl_plan plan[OMCID_PL_PLAN_MAX];
	u32 nsvc;
	struct omcid_pl_svc svc[OMCID_PL_SVC_MAX];
	struct omcid_intent intent;
	bool untag_placed, mgmt_placed;   /* IN FORCE after the realisation (the handler's row / port), not only decided */
	u16 tr_placed;                    /* bit i = tvlan entry i in force */
	s8  mgmt_delivered;
	struct omcid_pl_local { char why[160]; s8 carried; const char *reason; } untag_st, tr_st[OMCID_INTENT_TR_MAX], mgmt_st;
	struct omcid_pl_untag ut;
	const char *dbl;
	/* the owner's TV delivery (gpon.onu.mc_vlan, local.tv) — tv_st its state (carried: never judged);
	 * tv_placed = IN FORCE (the subscriber's update programmed the controls below); tv_sub the ME 310; the controls realised
	 * (G.988 9.3.27: us_ctrl attr 5 — OMCID_MC_US_STRIP ours —, us_tci attr 4, ds_ctrl / ds_tci attr 16); tv_join the VID the
	 * joins leave the module on (OMCID_PL_VID_UNTAGGED / a VID / OMCID_PL_VID_NULL not established) */
	struct omcid_pl_local tv_st;
	/* the router's port has NO subscriber (tv_nosub; its LAN tv_lan): a choice is the LAN port's multicast egress set
	 * alone, keyed by the router's bridge port (tv_sub), the joins crossing as its plain rules send them; tv_s the VID the TV
	 * comes with when the OLT names one (OMCID_PL_VID_UNTAGGED / a VID / OMCID_PL_VID_NULL) */
	bool tv_nosub;
	u8 tv_lan;
	s32 tv_s;
	struct omcid_pl_local tv_can;
	bool tv_can_ok;
	s32 tv_now;
	bool tv_placed, tv_want;
	/* gpon.onu.mc_vlan "x" — the TV not delivered: tv_off = IN FORCE (the multicast core passes none of the router's joins
	 * on and holds none of its groups, omcid_mcc.h omci_mcc_tv_block_set, on LAN tv_off_lan); tv_can_off = the dry verdict for
	 * it (tv.json choosable.off: a TV service reaches the router's port and its LAN port is known — the tag checks above do not
	 * apply, nothing of the TV's tags is changed) */
	bool tv_off, tv_off_want, tv_can_off;
	u8 tv_off_lan;
	u16 tv_sub;
	u8  tv_us_ctrl, tv_ds_ctrl;
	u16 tv_us_tci, tv_ds_tci;
	s32 tv_join;
	u32 nconf;
	/* `src` = whose intent the entry could not place, set by conflict() from the rule —
	 * OMCID_PL_BY_OWNER for R7 (the owner's uvlan / tvlan / mgmt_vlan, the local intent); OMCID_PL_BY_MODULE for R8 (the module's
	 * own pass of the OLT's VLANs to the router, decision Q13) and for no rule (0: the module's own limits — the bridge ports past
	 * PL_PORTS, a refused write that names no entry); OMCID_PL_BY_OLT for R1-R6 (the OLT's provisioning, realised at the router
	 * point) */
	struct { u8 rule, src; char text[128]; } conf[OMCID_PL_CONF_MAX];
	u32 nunk;
	struct { u16 cls, inst; char field[24]; u32 raw; } unk[OMCID_PL_UNK_MAX];
	/* the T-CONTs with an Alloc-ID that no service's GEM port uses, with the GEM ports (outside every service) on them */
	u32 ntc;
	struct { u16 inst, alloc; u8 ngem; u16 gems[OMCID_PL_GEMS]; } tc[OMCID_PL_TC_MAX];
};
const struct omcid_pl_map *omcid_place_map(void);
/* forget the model (every compile's start, a MIB rebuilt, the start) */
void omcid_place_reset(void);
/* forget the last choice and which port holds the LAN (a MIB rebuilt, the start: the hysteresis starts again) */
void omcid_place_forget(void);

/* the ME 171 rows the intent asks for (uvlan, tvlan, mgmt_vlan): 0 = none */
bool omcid_place_row_untag(const struct omcid_vid_map *m, u8 row[16]);
bool omcid_place_row_tvlan(const struct omcid_vid_map *m, u8 row[16]);
void omcid_place_row_discard_untagged(u8 row[16]);

#endif
