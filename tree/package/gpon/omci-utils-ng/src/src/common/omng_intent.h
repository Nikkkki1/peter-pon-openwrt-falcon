/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_INTENT_H
#define OMNG_INTENT_H
#include "base/base.h"

/* nest (0 = none): a tvlan pair "R:S.R" — the router's VLAN R is carried INSIDE operator VLAN S: towards the operator the module
 * adds an outer tag S (TPID 0x8100) over the router's tag R, towards the router it removes S from the operator's [S, R]. Then
 * from_vid = R, to_vid = S (the operator VLAN the service is keyed on, as for a pair R:V), from_pcp = to_pcp = -1, outer 0. It
 * is a flag of its own so that `outer` keeps meaning an outer tag on the ROUTER's side for every reader of it */
/* inner (0 = none): a tvlan pair "u:V.R" — the router's UNTAGGED frames are carried as [V, R]: towards the operator the module
 * adds two tags, outer V and inner R (TPID 0x8100, priority 0 on both), towards the router it removes both from the operator's
 * [V, R]. Then from_vid = 0, to_vid = V (the operator VLAN the service is keyed on), inner = R, from_pcp = -1, to_pcp = 0 (the
 * priority the two tags get, as uvlan N's tag), outer 0, nest 0. It is a member of its own so that from_vid keeps meaning a tag
 * of the router's for every reader of it: the router side of this pair is untagged */
struct omcid_vid_map { u16 from_vid, to_vid; s8 from_pcp, to_pcp; u16 outer; u8 nest; u16 inner; };
#define OMCID_INTENT_OUTER_MIN 1u
static inline bool omcid_vid_map_stacked(const struct omcid_vid_map *m) { return m->outer != 0; }
static inline bool omcid_vid_map_nested(const struct omcid_vid_map *m) { return m->nest != 0; }
static inline bool omcid_vid_map_wrapped(const struct omcid_vid_map *m) { return m->inner != 0; }
#define OMCID_VID_DROP (-2)
static inline bool omcid_vid_map_off(const struct omcid_vid_map *m) { return m->from_pcp == OMCID_VID_DROP; }
#define OMCID_INTENT_TR_MAX 16u
#define OMCID_INTENT_VID_MAX 4094u
#define OMCID_INTENT_MGMT_MIN 1u
#define OMCID_INTENT_PCP_MAX 8u
/* a part of the option texts the parse did not use (the Service Map's local.refused[]): the option, the text (cut to fit)
 * and why. At most OMCID_INTENT_REF_MAX are kept (the first ones) */
#define OMCID_INTENT_REF_MAX 4u
struct omcid_intent_ref { char opt[12], text[28], why[72]; };
struct omcid_intent { u8 has_untag; struct omcid_vid_map untag; u8 n_tr; struct omcid_vid_map tr[OMCID_INTENT_TR_MAX];
		      u16 mgmt_vid; u8 has_mc, mc_untag, mc_off; u16 mc_vid; u8 n_ref; struct omcid_intent_ref ref[OMCID_INTENT_REF_MAX]; };

int  omcid_svc_intent_parse(const char *uvlan, const char *tvlan, const char *mgmt_vlan, struct omcid_intent *out);
int  omcid_svc_intent_parse_mc(const char *mc_vlan, struct omcid_intent *out);

#endif
