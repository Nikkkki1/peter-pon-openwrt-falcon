/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_vlan.h"
#include "omcid_qos.h"
#include "omcid_uni.h"      /* the VEIP / xDSL maps (ev_port_leads) */
#include "omcid_mcast.h"    /* ... and the multicast GEM IW TP's */
#include "omcid_equip.h"
#include "omcid_kb_ids.h"   /* the OLT vendor ids, generated from src/kb/kb.json */
#include "omcid_rows.h"     /* each table's rows grown under the memory floor */
#include "omcid_overlay.h"  /* the overlay's rows */
#include "omcid_place.h"
#include "omcid_persona.h"  /* the persona's ME 171 TPID default */
#include "base/base.h"
#include <stdio.h>
#include <string.h>


/* ===================================================================================== the create/delete glue */
static void create_rsp(struct omci_rsp *rsp, enum omci_result r, u16 exec) { dp_create_rsp(rsp, r, exec); }

static enum omci_result create_validate(struct mib *mib, struct me *me, struct omci_rsp *rsp)
{
	u16 exec = 0;
	enum omci_result r;
	me_validate_fn vf = omcid_class_validate(me->cls);
	if (!vf)
		return OMCI_MR_OK;
	r = vf(mib, me, me->data, &exec);
	if (r == OMCI_MR_OK && (exec & dp_sbc_layout(me->cls))) {   /* (the attributes the Create's content carried) */
		(void)mib_me_discard(mib, me->class_id, me->instance);   /* refused before mib_me_create: no shutdown */
		create_rsp(rsp, OMCI_MR_PARAM_ERR, (u16)(exec & dp_sbc_layout(me->cls)));
		return OMCI_MR_PARAM_ERR;
	}
	if (r != OMCI_MR_OK || exec) {
		(void)mib_me_discard(mib, me->class_id, me->instance);
		create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	return OMCI_MR_OK;
}

/* default_me_validate's range checks (INFERENCE, as group 2's d1pm_validate: an ENUM outside its code
 * points or a UINT outside [min,max] flags its attribute) */
static void range_check(u16 *exec, u8 attr, u32 v, u32 max)
{
	if (v > max)
		*exec |= omci_attr_bit(attr);
}

/* ============================================================== 171 Extended VLAN tagging operation config data */
static const struct me_attr evcd_attrs[] = {
	{ .number = 1, .size = 1,  .offset = 0,  .readable = 1, .writable = 1, .name = "Association type" },
	{ .number = 2, .size = 2,  .offset = 1,  .readable = 1, .writable = 0, .name = "Received frame VLAN tagging operation table max size" },
	{ .number = 3, .size = 2,  .offset = 3,  .readable = 1, .writable = 1, .name = "Input TPID" },
	{ .number = 4, .size = 2,  .offset = 5,  .readable = 1, .writable = 1, .name = "Output TPID" },
	{ .number = 5, .size = 1,  .offset = 7,  .readable = 1, .writable = 1, .name = "Downstream mode" },
	{ .number = 6, .size = 16, .offset = 8,  .readable = 1, .writable = 1, .name = "Received frame VLAN tagging operation table" },
	{ .number = 7, .size = 2,  .offset = 24, .readable = 1, .writable = 1, .name = "Associated ME pointer" },
	{ .number = 8, .size = 24, .offset = 26, .readable = 1, .writable = 1, .name = "DSCP to P-bit mapping" },
};
#define EV_D_ASSOC 0
#define EV_D_IN    3
#define EV_D_OUT   5
#define EV_D_DS    7
#define EV_D_ROW   8
#define EV_D_PTR   24
#define EV_D_DSCP  26
#define EV_TBL_BIT 0x0400u   /* attribute 6 */

struct ev_row { u8 data[16]; u32 idx; u8 def;
		u8 ours, has_olt; u8 olt[16]; };   /* an overlay row, over the OLT's olt[] */
struct ev_inst {
	bool used;
	u16 me_id;
	u8 ds_mode;                   /* the last DS mode a shutdown needs (stock reads me->data[7]) */
	u32 n, ndef;
	struct ev_row *r;             /* n rows in list order (= rmem.p; NULL while empty) */
	struct omcid_rows rmem;
	bool sink;                    /* associated with a persona's SINK (omcid_persona.h): stored, nothing driven */
	bool away;                    /* on a bridge port that leads nowhere here (ev_port_leads): its rows kept, nothing driven */
	u32 nown, ndrop;
	u8 own[OMCID_EV_OWN_MAX][16];
	u16 drop[OMCID_INTENT_TR_MAX];   /* the operator VLANs the owner turned off (tvlan x:V) ev_program last cut */
};
static struct ev_inst ev_insts[OMCID_EV_INST_MAX];
_Static_assert(OMCID_EV_INST_MAX >= 961u / 64u + 1u, "one ME 171 per ext-VLAN entry the driver can have (ev_create's bound)");

static struct ev_inst *ev_inst(u16 me_id)
{
	for (u32 i = 0; i < OMCID_EV_INST_MAX; i++)
		if (ev_insts[i].used && ev_insts[i].me_id == me_id)
			return &ev_insts[i];
	return NULL;
}

static int ev_room(struct ev_inst *in, u32 need)
{
	char what[40];
	snprintf(what, sizeof what, "ME 171 0x%04x RX VLAN table", (unsigned)in->me_id);
	if (omcid_rows_fit(&in->rmem, need * (u32)sizeof(struct ev_row), what) != 0)
		return -4;
	in->r = in->rmem.p;
	return 0;
}
static void ev_rows_free(struct ev_inst *in) { omcid_rows_free(&in->rmem); in->r = NULL; }

static struct omcid_rows ev_scratch;

static const u8 ev_defaults[3][16] = {
	{ 0xf8, 0, 0, 0, 0xf8, 0, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
	{ 0xf8, 0, 0, 0, 0xe8, 0, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
	{ 0xe8, 0, 0, 0, 0xe8, 0, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 0, 0 },
};

static bool ev_is_delete(const u8 *e)
{
	return (e[8] & 0xc0) == 0xc0 && (e[9] & 0x0f) == 0x0f && (((u32)e[10] << 5) | (e[11] >> 3)) == 0x1fff &&
	       (e[11] & 7) == 7 && (e[13] & 0x0f) == 0x0f && (((u32)e[14] << 5) | (e[15] >> 3)) == 0x1fff &&
	       (e[15] & 7) == 7;
}

/* the filter-key compare: the 8 filter bytes, with the fields a filter does not test masked out — when
 * both rows filter UNTAGGED frames (both priorities 15) both VIDs and TPID/DE codes are ignored; when both filter
 * SINGLE-tagged frames (outer 15, inner not) the outer VID and TPID/DE are ignored. CORRECTED vs 4.5.0 (a plain 8-byte
 * memcmp). 0 = the same filter. */
static int ev_key_cmp(const u8 *a, const u8 *b)
{
	u8 A[8], B[8];
	bool ao = (a[0] & 0xf0) == 0xf0, ai = (a[4] & 0xf0) == 0xf0;
	bool bo = (b[0] & 0xf0) == 0xf0, bi = (b[4] & 0xf0) == 0xf0;
	memcpy(A, a, 8);
	memcpy(B, b, 8);
	if (ao && ai && bo && bi) {
		for (u32 w = 0; w < 8; w += 4) {   /* word &= 0xf0007fff, then the TPID/DE byte &= 0x8f */
			A[w] &= 0xf0; A[w + 1] = 0; A[w + 2] &= 0x7f & 0x8f; B[w] &= 0xf0; B[w + 1] = 0; B[w + 2] &= 0x7f & 0x8f;
		}
	} else if (ao && !ai && bo && !bi) {
		A[0] &= 0xf0; A[1] = 0; A[2] &= 0x7f & 0x8f;
		B[0] &= 0xf0; B[1] = 0; B[2] &= 0x7f & 0x8f;
	}
	return memcmp(A, B, 8);
}

/* the 14 filter values of a row */
static void ev_filter(const u8 *e, u32 f[EVF_NUM])
{
	f[EVF_O_PRIO]   = e[0] >> 4;
	f[EVF_O_VID]    = (((u32)e[0] << 24 | (u32)e[1] << 16 | (u32)e[2] << 8 | e[3]) >> 15) & 0x1fffu;
	f[EVF_O_TPID]   = (e[2] >> 4) & 7u;
	f[EVF_I_PRIO]   = e[4] >> 4;
	f[EVF_I_VID]    = (((u32)e[4] << 24 | (u32)e[5] << 16 | (u32)e[6] << 8 | e[7]) >> 15) & 0x1fffu;
	f[EVF_I_TPID]   = (e[6] >> 4) & 7u;
	f[EVF_ETYPE]    = e[7] & 15u;
	f[EVF_T_REMOVE] = e[8] >> 6;
	f[EVF_T_O_PRIO] = e[9] & 15u;
	f[EVF_T_O_VID]  = get_be16(e + 10) >> 3;
	f[EVF_T_O_TPID] = e[11] & 7u;
	f[EVF_T_I_PRIO] = e[13] & 15u;
	f[EVF_T_I_VID]  = get_be16(e + 14) >> 3;
	f[EVF_T_I_TPID] = e[15] & 7u;
}

enum ev_vendor { EV_HWTC, EV_ALCL, EV_COMM };

static const u8 ev_iop_ds[EVA_SIZE] = {
	1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
	0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0f, 0, 0, 0, 0x0f, 1, 1, 0,
};

static const struct ev_row *ev_at_idx(const struct ev_inst *in, u32 k)
{
	const struct ev_row *hit = NULL;
	for (u32 j = 0; j < in->n; j++)
		if (in->r[j].idx == k)
			hit = &in->r[j];
	return hit;
}


/* is `row` one of the owner's rows (byte for byte) */
static bool ev_owned_row(const u8 (*own)[16], u32 nown, const u8 *row)
{
	for (u32 i = 0; i < nown; i++)
		if (!memcmp(own[i], row, 16))
			return true;
	return false;
}

static u32 ev_owner_rows(struct omci_ctx *ctx, const struct ev_inst *in, u8 (*own)[16], u16 *vids, u32 *nv)
{
	u8 want[OMCID_EV_OWN_MAX][16];
	u32 n = ctx && ctx->mib ? omcid_place_owner_rows(ctx->mib, in->me_id, want, OMCID_EV_OWN_MAX) : 0, k = 0;
	*nv = 0;
	for (u32 i = 0; i < n; i++) {
		struct omcid_ev_fields f;
		bool held = false;
		u16 wo;
		for (u32 j = 0; j < in->n && !held; j++)
			held = !memcmp(in->r[j].data, want[i], 16);
		if (!held)
			continue;
		memcpy(own[k++], want[i], 16);
		omcid_ev_row_decode(want[i], &f);
		if (f.t_remove != 3 && f.t_o_prio == 15 && f.t_i_prio != 15 && f.t_i_vid < 4096)
			vids[(*nv)++] = f.t_i_vid;   /* (an "R:S.R" row too: it owns S, the tag it adds) */
		else if (omcid_place_outer_row(want[i], NULL, NULL))
			vids[(*nv)++] = f.f_i_vid;
		else if (omcid_place_wrapped_row(want[i], &wo, NULL))
			vids[(*nv)++] = wo;          /* "u:V.R" owns V, the outer of the two tags it adds */
	}
	return k;
}

static void ev_outer_push(u8 a[EVA_SIZE], u16 s, u16 v, u8 ds_mode)
{
	memset(a, 0, EVA_SIZE);
	a[EVA_VALID] = 1;
	a[EVA_ONE] = 1;
	set_be16(a + EVA_O_VID, (u16)(v & 0x0fffu));
	a[EVA_O_VID_EN] = 1;
	a[EVA_TA] = 15;
	a[EVA_TB] = 9;
	set_be16(a + EVA_TB_VID, (u16)(s & 0x0fffu));
	a[EVA_TB_TPID] = 4;
	a[EVA_INNER_NOT_GEN] = 1;
	a[EVA_DISCARD] = ds_mode == 8;
}

/* The owner's tvlan "R:S.R" carries the router's VLAN R inside operator VLAN S. Its row is G.988's "one tag R -> add one tag S
 * outside it, priority copied, TPID 0x8100" (omcid_place.c omcid_place_row_tvlan): the vendor table's UPSTREAM action for that
 * row is exactly the owner's form towards the OLT ([R] -> [S, R]). The table's DOWNSTREAM inverse of that rule is "two tags,
 * outer S, ANY inner -> remove the outer", which would also hand the router [x] for every other [S, x] the operator sends, so the
 * program puts THIS action in its place: two tags, outer VID S and inner VID R (no priority filter) -> the outer tag not
 * generated, the inner kept, nothing added — the vendor's own shape for "remove the outer tag if the tags are S and C" (its
 * upstream action for that row), made non-default like every VID-keyed rule. Downstream mode 8 discards it, as every inverse;
 * mode 1 programs no downstream set (the walk then says not in force). */
static void ev_nested_pop(u8 a[EVA_SIZE], u16 s, u16 r, u8 ds_mode)
{
	memset(a, 0, EVA_SIZE);
	a[EVA_VALID] = 1;
	a[EVA_TWO] = 1;
	set_be16(a + EVA_O_VID, (u16)(s & 0x0fffu));
	a[EVA_O_VID_EN] = 1;
	set_be16(a + EVA_I_VID, (u16)(r & 0x0fffu));
	a[EVA_I_VID_EN] = 1;
	a[EVA_TA] = 15;
	a[EVA_TB] = 15;
	a[EVA_OUTER_NOT_GEN] = 1;
	a[EVA_DISCARD] = ds_mode == 8;
}

/* The owner's tvlan "u:V.R" carries the router's untagged frames as [V, R]. Its row is G.988's untagged default row given "add two
 * tags, outer V and inner R, priority 0, TPID 0x8100" (omcid_place.c omcid_place_row_tvlan): the vendor table's UPSTREAM action
 * for that row is exactly the owner's form towards the OLT ([] -> [V, R]: no tag, tag A = V, tag B = R, the default rule of
 * untagged frames). The table's DOWNSTREAM inverse of that rule is "two tags, ANY VIDs -> remove both", the default rule of
 * double-tagged frames, which would hand the router every other [x, y] the operator sends untagged, so the program puts THIS
 * action in its place: two tags, outer VID V and inner VID R (no priority filter) -> both tags not generated, nothing added — the
 * vendor's own shape for "remove both tags if the tags are S and C" (its upstream action for that row), made non-default like
 * every VID-keyed rule. Downstream mode 8 discards it, as every inverse; mode 1 programs no downstream set (the walk then says not
 * in force). */
static void ev_wrapped_pop(u8 a[EVA_SIZE], u16 v, u16 r, u8 ds_mode)
{
	memset(a, 0, EVA_SIZE);
	a[EVA_VALID] = 1;
	a[EVA_TWO] = 1;
	set_be16(a + EVA_O_VID, (u16)(v & 0x0fffu));
	a[EVA_O_VID_EN] = 1;
	set_be16(a + EVA_I_VID, (u16)(r & 0x0fffu));
	a[EVA_I_VID_EN] = 1;
	a[EVA_TA] = 15;
	a[EVA_TB] = 15;
	a[EVA_OUTER_NOT_GEN] = 1;
	a[EVA_INNER_NOT_GEN] = 1;
	a[EVA_DISCARD] = ds_mode == 8;
}

/* an owner's row's two actions: filter2action's, with the downstream push of an "S.V:V" row (ev_outer_push), the downstream
 * removal of an "R:S.R" row (ev_nested_pop) or that of a "u:V.R" row (ev_wrapped_pop) in place of the table's inverse */
static int ev_owner_actions(struct omci_ctx *ctx, u8 ds_mode, const u8 *row, const u32 f[EVF_NUM], u8 ds[EVA_SIZE],
			    u8 us[EVA_SIZE])
{
	u16 so, si;
	int rc = omci_api_ext_vlan_filter2action(ctx, ds_mode, f, ds, us);
	if (rc == 0 && ds[EVA_VALID] && omcid_place_outer_row(row, &so, &si))
		ev_outer_push(ds, so, si, ds_mode);
	else if (rc == 0 && ds[EVA_VALID] && omcid_place_nested_row(row, &so, &si))
		ev_nested_pop(ds, so, si, ds_mode);
	else if (rc == 0 && ds[EVA_VALID] && omcid_place_wrapped_row(row, &so, &si))
		ev_wrapped_pop(ds, so, si, ds_mode);
	return rc;
}

static void ev_drop_rule(u8 a[EVA_SIZE], u8 tags, s32 vid)
{
	memset(a, 0, EVA_SIZE);
	a[EVA_VALID] = 1;
	a[tags == 0 ? EVA_ZERO : tags == 1 ? EVA_ONE : EVA_TWO] = 1;
	if (vid >= 0) {
		set_be16(a + EVA_O_VID, (u16)(vid & 0x0fff));
		a[EVA_O_VID_EN] = 1;
	}
	a[EVA_TA] = 15;
	a[EVA_TB] = 15;
	if (tags == 0)
		a[EVA_INNER_NOT_GEN] = a[EVA_OUTER_NOT_GEN] = 1;   /* (rule 2's bytes) */
	a[EVA_DISCARD] = 1;
}

/* an upstream action that sends a frame on a VLAN the owner turned off: its outer added tag's VID (tag A, else tag B) is one */
static bool ev_us_cut(const u8 *us, const u16 *drop, u32 ndrop)
{
	u16 vid;
	if (!ndrop || !us[EVA_VALID] || us[EVA_DISCARD])
		return false;
	if ((us[EVA_TA] & 15u) <= 10u)
		vid = get_be16(us + EVA_TA_VID) & 0x1fffu;
	else if ((us[EVA_TB] & 15u) <= 10u)
		vid = get_be16(us + EVA_TB_VID) & 0x1fffu;
	else
		return false;   /* (no tag added: a received tag V is the head rules' to drop) */
	for (u32 i = 0; i < ndrop; i++)
		if (vid == drop[i])
			return true;
	return false;
}

/* a DOWNSTREAM rule keyed on an owned operator VID: single- or double-tag, its outer VID filter enabled on one of vids */
static bool ev_ds_keys(const u8 *ds, const u16 *vids, u32 nv)
{
	if (!(ds[EVA_ONE] || ds[EVA_TWO]) || !ds[EVA_O_VID_EN])
		return false;
	for (u32 i = 0; i < nv; i++)
		if ((get_be16(ds + EVA_O_VID) & 0x0fffu) == vids[i])
			return true;
	return false;
}

static int ev_emit(struct omci_ctx *ctx, struct omcid_ev_prog *rec, u32 key, u8 ds, u32 entry, const u8 *a)
{
	if (!rec)
		return omci_api_ext_vlan_action_add(ctx, key, ds, entry, a);
	if (entry >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;   /* action_add's own bound: the 65th rule of a direction fails */
	memcpy(ds ? rec->ds[entry] : rec->us[entry], a, EVA_SIZE);
	if (ds)
		rec->nds = entry + 1u;
	else
		rec->nus = entry + 1u;
	return 0;
}

static int ev_program_to(struct omci_ctx *ctx, struct ev_inst *in, u8 ds_mode, enum ev_vendor vendor, struct omcid_ev_prog *rec,
			 bool owners)
{
	u32 key = omci_ext_vlan_key(171, in->me_id), us_i = 0, ds_i = 0, nown, nv = 0, ndrop;
	u8 own[OMCID_EV_OWN_MAX][16];
	u16 vids[OMCID_EV_OWN_MAX + OMCID_INTENT_TR_MAX], drop[OMCID_INTENT_TR_MAX];
	bool iop4_discard = false;
	int rc;
#define order(k) ev_at_idx(in, (k))
	nown = owners ? ev_owner_rows(ctx, in, own, vids, &nv) : 0;
	ndrop = owners && ctx && ctx->mib ? omcid_place_owner_drops(ctx->mib, in->me_id, drop, OMCID_INTENT_TR_MAX) : 0;
	for (u32 d = 0; d < ndrop; d++)
		vids[nv++] = drop[d];
	if (rec) {
		rec->nus = rec->nds = 0;
	} else {
		rc = omci_api_ext_vlan_tag_oper_table_clear(ctx, in->me_id, ds_mode);
		(void)rc;
		in->nown = nown;
		memcpy(in->own, own, sizeof in->own);
		in->ndrop = ndrop;
		memcpy(in->drop, drop, ndrop * sizeof drop[0]);
	}

	for (u32 d = 0; d < ndrop; d++)
		for (u8 t = 1; t <= 2; t++) {
			u8 a[EVA_SIZE];
			ev_drop_rule(a, t, drop[d]);
			if (ev_emit(ctx, rec, key, 0, us_i++, a) != 0)
				return -13;
			if (ds_mode != 1 && ev_emit(ctx, rec, key, 1, ds_i++, a) != 0)
				return -13;
		}

	if (vendor == EV_COMM && omcid_iop_isset(ctx, 0x04u))
		for (u32 k = 0; k < in->n; k++) {
			u32 f[EVF_NUM];
			u8 ds[EVA_SIZE], us[EVA_SIZE];
			if (!order(k))
				continue;
			ev_filter(order(k)->data, f);
			if (omci_api_ext_vlan_filter2action(ctx, ds_mode, f, ds, us) != 0)
				break;
			if (us[EVA_VALID] && !us[EVA_DEF]) {
				iop4_discard = true;
				break;
			}
		}

	for (u32 pass = nown ? 0u : 1u; pass < 2u; pass++)
		for (u32 k = 0; k < in->n; k++) {
			u32 f[EVF_NUM];
			u8 ds[EVA_SIZE], us[EVA_SIZE];
			bool mine;
			if (!order(k))
				continue;
			mine = ev_owned_row((const u8 (*)[16])own, nown, order(k)->data);
			if (mine != (pass == 0u))
				continue;
			ev_filter(order(k)->data, f);
			if ((mine ? ev_owner_actions(ctx, ds_mode, order(k)->data, f, ds, us) :
			     omci_api_ext_vlan_filter2action(ctx, ds_mode, f, ds, us)) != 0)
				return -13;   /* "DRV ERR(%d) Can't map ExtVLAN filter to action" */
			if (ev_us_cut(us, drop, ndrop))
				us[EVA_DISCARD] = 1;   /* it would send a VLAN the owner turned off */
			if (us[EVA_VALID]) {
				if (ev_emit(ctx, rec, key, 0, us_i, us) != 0)
					return -13;   /* "Can't set US ExtVLAN action" */
				us_i++;
			}
			if (!ds[EVA_VALID])
				continue;
			if (!mine && ev_ds_keys(ds, vids, nv))
				continue;   /* an owned operator VID reaches the router in the owner's form only */
			if (vendor == EV_COMM && ds[EVA_DEF] && iop4_discard)
				ds[EVA_DISCARD] = 1;
			if (omcid_iop_isset(ctx, 0x08u)) {
				ds[EVA_O_PRIO_EN] = 0;
				ds[EVA_I_PRIO_EN] = 0;
			}
			if (vendor == EV_ALCL && ds[EVA_DEF] && ds[EVA_ONE]) {
				if (ev_emit(ctx, rec, key, 1, ds_i, ev_iop_ds) != 0)
					return -13;   /* "Can't set IOP DS ExtVLAN action" */
				ds_i++;
			}
			if (ev_emit(ctx, rec, key, 1, ds_i, ds) != 0)
				return -13;   /* "Can't set DS ExtVLAN action" */
			ds_i++;
		}
	return 0;
#undef order
}

static int ev_program(struct omci_ctx *ctx, struct ev_inst *in, u8 ds_mode, enum ev_vendor vendor)
{
	if (in->away)
		return 0;
	return ev_program_to(ctx, in, ds_mode, vendor, NULL, true);
}

static enum ev_vendor ev_vendor_now(struct omci_ctx *ctx)
{
	return omci_olt_vendor_is(ctx, KB_VENDOR_HWTC) ? EV_HWTC : omci_olt_vendor_is(ctx, KB_VENDOR_ALCL) ? EV_ALCL : EV_COMM;
}

static void ev_insert(struct ev_inst *in, u32 pos, const u8 *row, u8 def)
{
	for (u32 k = in->n; k > pos; k--)
		in->r[k] = in->r[k - 1];
	memcpy(in->r[pos].data, row, 16);
	in->r[pos].def = def;
	in->r[pos].idx = 0;
	in->r[pos].ours = 0;
	in->r[pos].has_olt = 0;
	in->n++;
	if (def)
		in->ndef++;
}

static void ev_remove(struct ev_inst *in, u32 pos)
{
	if (in->r[pos].def)
		in->ndef--;
	for (u32 k = pos; k + 1 < in->n; k++)
		in->r[k] = in->r[k + 1];
	in->n--;
}

static int ev_sort(struct ev_inst *in)
{
	u32 *pos, m = 0;
	if (in->n && omcid_rows_fit(&ev_scratch, in->n * (u32)sizeof(u32), "ME 171: the sort") != 0)
		return -4;
	pos = ev_scratch.p;
	for (u32 k = 0; k < in->n; k++)
		if (!in->r[k].def)
			pos[m++] = k;
	for (u32 i = 1; i < m; i++) {   /* insertion sort: no ties among non-default rows */
		u32 x = pos[i], j = i;
		while (j > 0 && memcmp(in->r[pos[j - 1]].data, in->r[x].data, 8) > 0) {
			pos[j] = pos[j - 1];
			j--;
		}
		pos[j] = x;
	}
	for (u32 k = 0; k < in->n; k++)
		if (in->r[k].def)
			pos[m++] = k;
	for (u32 i = 0; i < in->n; i++)
		in->r[pos[i]].idx = i;
	return 0;
}

/* who wrote the row just stored — the overlay (OURS: the OLT's row it took the place of
 * kept as its shadow, or the shadow of the overlay row it replaced carried over), the OLT, or the OLT's own row put back */
static void ev_mark(struct ev_row *r, const struct ev_row *was)
{
	if (omcid_overlay_rows_mode() != OMCID_OV_ROWS_OURS) {
		r->ours = 0;
		r->has_olt = 0;
		return;
	}
	r->ours = 1;
	if (was && was->ours) {
		r->has_olt = was->has_olt;
		memcpy(r->olt, was->olt, 16);
	} else if (was) {
		r->has_olt = 1;
		memcpy(r->olt, was->data, 16);
	} else {
		r->has_olt = 0;
	}
}

static int ev_entry_set(struct omci_ctx *ctx, struct ev_inst *in, const u8 *row, u8 ds_mode, u8 def)
{
	enum ev_vendor vendor;
	u32 k;

	if (ev_is_delete(row)) {
		u32 idx;
		for (k = 0; k < in->n; k++)
			if (!in->r[k].def && memcmp(in->r[k].data, row, 8) == 0)
				break;
		if (k == in->n)
			return 0;
		idx = in->r[k].idx;
		ev_remove(in, k);
		for (u32 j = 0; j < in->n; j++)
			if (in->r[j].idx > idx)
				in->r[j].idx--;
		return ev_program(ctx, in, ds_mode, omci_olt_vendor_is(ctx, KB_VENDOR_HWTC) ? EV_HWTC :
					       omci_olt_vendor_is(ctx, KB_VENDOR_ALCL) ? EV_ALCL : EV_COMM) != 0 ? -13 : 0;
	}

	vendor = omci_olt_vendor_is(ctx, KB_VENDOR_HWTC) ? EV_HWTC : omci_olt_vendor_is(ctx, KB_VENDOR_ALCL) ? EV_ALCL : EV_COMM;
	/* the overlay's row (OURS) and the OLT's row it puts back (RESTORE) take the place of the row of
	 * their filter key on EVERY vendor — its list position and default flag kept. HWTC's REPLACE is the arm of the OLT's own
	 * writes: through it an overlay row over the OLT's untagged default moved to the head as a non-default, so the OLT's table
	 * read back (and matched) in another order, and the undo put the default back there, no longer a default (an OLT delete
	 * of its key then removed it). A row of a new key goes where the vendor puts a new row */
	if (vendor == EV_HWTC && omcid_overlay_rows_mode() == OMCID_OV_ROWS_OLT) {
		struct ev_row was;
		bool had = false;
		u32 pos;
		for (k = 0; k < in->n; k++)
			if (ev_key_cmp(in->r[k].data, row) == 0) {
				was = in->r[k];
				had = true;
				ev_remove(in, k);
				break;
			}
		if (ev_room(in, in->n + 1u) != 0)
			return -4;
		pos = def ? in->n : 0;
		ev_insert(in, pos, row, def);
		ev_mark(&in->r[pos], had ? &was : NULL);
		for (k = 0; k < in->n; k++)
			in->r[k].idx = k;
	} else {
		for (k = 0; k < in->n; k++)
			if (ev_key_cmp(in->r[k].data, row) == 0) {
				struct ev_row was = in->r[k];
				memcpy(in->r[k].data, row, 16);
				ev_mark(&in->r[k], &was);
				break;
			}
		if (k == in->n) {
			u32 pos = vendor == EV_HWTC && !def ? 0 : in->n;
			if (ev_room(in, in->n + 1u) != 0)
				return -4;
			ev_insert(in, pos, row, def);
			ev_mark(&in->r[pos], NULL);
		}
		if (vendor == EV_HWTC) {
			for (k = 0; k < in->n; k++)
				in->r[k].idx = k;
		} else if (ev_sort(in) != 0) {
			return -4;
		}
	}
	return ev_program(ctx, in, ds_mode, vendor);
}

/* does bridge port `port` lead to a point this module has: is its TP in the map its
 * type uses (a VEIP the module lacks: placed at its only one, omcid_place_veip_fallback)? A port row whose TP was never set reads
 * type 0, pointer 0 — LAN port 0, the router's. Taken at its word, a VLAN table the OLT attaches to the
 * bridge port of a UNI the module lacks took the router port's place for its table (one per LAN port and direction, the last
 * one written): the router's services lost the OLT's own VLAN handling whenever the other UNI's table came after it. Such a
 * table is kept as the OLT's — answered done, read back, deleted by the OLT — and nothing is driven for it */
static bool ev_port_leads(struct omci_ctx *ctx, struct mib *mib, u16 port)
{
	const struct me *bp = mib ? mib_me_find(mib, 47, port) : NULL;
	u16 tp, v;
	u32 x;
	if (!bp)
		return false;  /* (the OLT deleted the port under its table) */
	tp = (u16)get_be16(bp->data + 4);
	switch (bp->data[3]) {
	case 1:
		return omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, tp, &x) == OMCI_API_SUCCESS;
	case 3:
		return omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, tp, &x) == OMCI_API_SUCCESS;
	case 4: case 0xff:
		return true;
	case 5:
		return omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, tp, &x) == OMCI_API_SUCCESS;
	case 6:
		return omci_mcast_map22_get(tp, &x) == 0;
	case 7:
		return omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, tp, &x) == OMCI_API_SUCCESS;
	case 11:
		return omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, tp, &x) == OMCI_API_SUCCESS ||
		       (!mib_me_find(mib, 329, tp) && omcid_place_veip_fallback(mib, 0xffffu, tp, &v));
	default:
		return false;  /* a TP type no part of the module drives */
	}
}

/* ... and a ME 171's association: a bridge port's by the port, a VEIP the module lacks by the fallback (evcd_ptr) — which goes
 * to the table that names the module's only VEIP itself once the OLT makes one, whichever came first */
static bool evcd_leads(struct omci_ctx *ctx, struct mib *mib, u16 self, u8 assoc, u16 ptr)
{
	u16 v;
	if (assoc == 0)
		return ev_port_leads(ctx, mib, ptr);
	return assoc != 10 || !mib || mib_me_find(mib, 329, ptr) || omcid_place_veip_fallback(mib, self, ptr, &v);
}

/* ME 171 `me_id` leaves the point it is realised at (its rows kept): the place is another table's now */
static void ev_leave(struct omci_ctx *ctx, struct ev_inst *in)
{
	if (!in->away)
		(void)omci_api_ext_vlan_cfg_data_destroy(ctx, in->me_id);   /* (nothing is there at its Create) */
	in->away = true;
}
void omcid_ev_leave(struct omci_ctx *ctx, u16 me_id)
{
	struct ev_inst *in = ev_inst(me_id);
	if (in && !in->sink)
		ev_leave(ctx, in);
}

static u16 evcd_ptr(struct mib *mib, const struct me *me, const u8 *nd);
static const u16 ev_target[11] = { 47, 130, 11, 134, 98, 266, 281, 162, 91, 286, 329 };

static int evcd_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	struct ev_inst *in = ev_inst(me->instance);
	bool back = false;
	if (!in)
		return -4;
	if (nd[EV_D_ASSOC] <= 10 && omcid_persona_sink(ev_target[nd[EV_D_ASSOC]])) {
		in->sink = true;
		in->ds_mode = nd[EV_D_DS];
		return 0;
	}
	if (!evcd_leads(ctx, mib, me->instance, nd[EV_D_ASSOC], (u16)get_be16(nd + EV_D_PTR))) {
		ev_leave(ctx, in);
	} else {
		back = in->away;
		in->away = false;
	}
	if (!in->away && (back || (mask & (u16)~EV_TBL_BIT))) {
		if (omci_api_ext_vlan_cfg_data_update(ctx, nd[EV_D_ASSOC], me->instance, evcd_ptr(mib, me, nd), get_be16(nd + EV_D_IN),
						      get_be16(nd + EV_D_OUT), nd + EV_D_DSCP, nd[EV_D_DS]) != 0) {
			if (back)
				ev_leave(ctx, in);   /* still where it was: nothing driven */
			return -13;   /* "DRV ERR(%d) Can't update Managed Entity" */
		}
	}
	in->ds_mode = nd[EV_D_DS];
	if (in->n == 0)
		for (u32 i = 0; i < 3; i++) {
			int rc = ev_entry_set(ctx, in, ev_defaults[i], nd[EV_D_DS], 1);
			if (rc != 0)
				return rc;
		}
	if (mask & EV_TBL_BIT)
		return ev_entry_set(ctx, in, nd + EV_D_ROW, nd[EV_D_DS], 0);
	return back ? ev_program(ctx, in, in->ds_mode, ev_vendor_now(ctx)) : 0;
}

/* a table whose place came or went since it was written — the OLT moved, deleted or made the bridge port it is on, or the GEM port
 * behind that one; the VEIP it reached by the fallback has a table of its own, or no longer: its association runs again */
void omcid_ev_ports_sync(struct omci_ctx *ctx, struct mib *mib)
{
	struct me *me;
	for (me = mib_me_next(mib, 171, NULL); me; me = mib_me_next(mib, 171, me)) {
		const struct ev_inst *in = ev_inst(me->instance);
		u32 lan, key;
		if (in && in->away && me->data[EV_D_ASSOC] == 10 && omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, evcd_ptr(mib, me, me->data), &lan) == 0 &&
		    omcid_ev_lan_held(lan, &key))
			continue;   /* (another table of the OLT's has that VEIP) */
		if (in && !in->sink && in->away == evcd_leads(ctx, mib, me->instance, me->data[EV_D_ASSOC], (u16)get_be16(me->data + EV_D_PTR)))
			(void)omcid_me_update(ctx, mib, me, NULL, 0x8200u);
	}
	for (me = mib_me_next(mib, 78, NULL); me; me = mib_me_next(mib, 78, me)) {
		u32 key = omci_ext_vlan_key(78, me->instance), x;
		bool on = omci_api_ext_vlan_idx_lookup(key, 0, &x) == 0 || omci_api_ext_vlan_idx_lookup(key, 1, &x) == 0;
		if (me->data[4] == 3 && (me->data[0] || me->data[3]) &&
		    on != ev_port_leads(ctx, mib, (u16)get_be16(me->data + 5)))
			(void)omcid_me_update(ctx, mib, me, NULL, 0x1800u);
	}
}

static enum omci_result evcd_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	const u16 *target = ev_target;
	u16 veip;
	range_check(exec, 1, d[EV_D_ASSOC], 10);
	range_check(exec, 5, d[EV_D_DS], 8);
	if (d[EV_D_ASSOC] > 10 || !mib_me_find(mib, target[d[EV_D_ASSOC]], get_be16(d + EV_D_PTR))) {
		if (!(d[EV_D_ASSOC] == 10 && omcid_place_veip_fallback(mib, me->instance, get_be16(d + EV_D_PTR), &veip)))
			*exec |= 0x8200u;
	}
	return OMCI_MR_OK;
}

static u16 evcd_ptr(struct mib *mib, const struct me *me, const u8 *nd)
{
	u16 ptr = (u16)get_be16(nd + EV_D_PTR), veip;
	if (nd[EV_D_ASSOC] == 10 && mib && !mib_me_find(mib, 329, ptr) &&
	    omcid_place_veip_fallback(mib, me->instance, ptr, &veip))
		return veip;
	return ptr;
}

static enum omci_result evcd_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				  u32 *size)
{
	const struct ev_inst *in = ev_inst(me->instance);
	(void)ctx; (void)mib;
	*size = 0;
	if (attr != 6 || !in)
		return OMCI_MR_PROC_ERR;
	if (in->n * 16u > cap)
		return OMCI_MR_PROC_ERR;   /* the copy refused (stock: a malloc failure, -4): evcd_need sizes it */
	if (omcid_overlay_view_on()) {   /* the OLT reads its own rows, never the overlay's */
		*size = omcid_ev_olt_rows(me->instance, (u8 (*)[16])buf, cap / 16u) * 16u;
		return OMCI_MR_OK;
	}
	for (u32 k = 0; k < in->n; k++)
		if (in->r[k].idx < in->n)
			memcpy(buf + in->r[k].idx * 16u, in->r[k].data, 16);
	*size = in->n * 16u;
	return OMCI_MR_OK;
}

static int evcd_teardown(struct omci_ctx *ctx, struct ev_inst *in)
{
	u16 me_id = in->me_id;
	if (in->sink) {               /* nothing was driven */
		memset(in, 0, sizeof *in);
		return 0;
	}
	for (u32 k = 0; k < in->n && !in->away; k++)
		(void)omci_api_ext_vlan_tag_oper_table_entry_remove(ctx, me_id, in->r[k].idx, in->ds_mode);
	ev_rows_free(in);
	memset(in, 0, sizeof *in);
	return omci_api_ext_vlan_cfg_data_destroy(ctx, me_id) != 0 ? -13 : 0;
}

static enum omci_result evcd_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct ev_inst *in = NULL;
	enum omci_result r;
	int rc;
	dp_sbc_parse(me->cls, req, me->data);
	if (omcid_persona_quirk(OMCID_PQ_EVTOCD_TPID_8100)) {
		set_be16(me->data + EV_D_IN, 0x8100u);
		set_be16(me->data + EV_D_OUT, 0x8100u);
	}
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	for (u32 i = 0; i < OMCID_EV_INST_MAX && !in; i++)
		if (!ev_insts[i].used)
			in = &ev_insts[i];
	if (!in) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* evcd_shutdown: no state -> nothing */
		create_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0);
		return OMCI_MR_DEVICE_BUSY;
	}
	memset(in, 0, sizeof *in);
	in->used = true;
	in->me_id = me->instance;
	rc = evcd_update(ctx, mib, me, me->data, (u16)(0xff00u & ~EV_TBL_BIT));
	if (rc == 0 && omcid_iop_isset(ctx, 0x20u) && omci_api_sce_common_ip_handling(ctx, 1) != 0)
		rc = -13;
	if (rc != 0) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* the init failed: its shutdown (evcd_shutdown) runs */
		create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void evcd_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct ev_inst *in = ev_inst(me->instance);
	(void)mib;
	if (in)
		(void)evcd_teardown(ctx, in);   /* an error is only logged: the delete goes on (mib_me_delete) */
}

static u32 evcd_need(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	(void)ctx;
	const struct ev_inst *in = ev_inst(me->instance);
	return in && attr == 6 ? in->n * 16u : 0u;
}

static const struct omci_tbl_class evcd_tbl = {
	.tbl_mask = EV_TBL_BIT,
	.copy = evcd_copy,
	.update = evcd_update,
	.ops = NULL,   /* stock's is NULL too */
	.need = evcd_need,
};

/* =========================================================================== 84 VLAN tagging filter data ===== */
static const struct me_attr vtfd_attrs[] = {
	{ .number = 1, .size = 24, .offset = 0,  .readable = 1, .writable = 1, .name = "VLAN filter list" },
	{ .number = 2, .size = 1,  .offset = 24, .readable = 1, .writable = 1, .name = "Forward operation" },
	{ .number = 3, .size = 1,  .offset = 25, .readable = 1, .writable = 1, .name = "Number of entries" },
};

static int vtfd_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	u8 tci[24];
	u8 count = nd[25];
	(void)mask;
	if (count >= 13)
		return -14;
	memset(tci, 0, sizeof tci);
	memcpy(tci, nd, (u32)count * 2u);
	if (omci_olt_vendor_is(ctx, KB_VENDOR_ALCL)) {
		struct me *bp = mib_me_find(mib, 47, me->instance);
		const struct me_attr *at = bp ? omci_tbl_attr(bp->cls, 3) : NULL;
		u8 tp;
		if (!bp || !at)
			return -11;
		tp = bp->data[at->offset];
		if (tp == 3 || tp == 5 || tp == 6) {
			u32 k;
			for (k = 0; k < count; k++)
				if (get_be16(tci + 2 * k) == 0)
					break;
			if (k == count) {
				if (count == 12)
					return -16;
				tci[2 * count] = 0;
				tci[2 * count + 1] = 0;
				count++;
			}
		}
	}
	if (omci_api_vlan_tagging_filter_data_update(ctx, me->instance, tci, count, nd[24],
						     omcid_omcc_bit()) != 0)
		return -13;
	return 0;
}

static enum omci_result vtfd_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	(void)mib; (void)me;
	range_check(exec, 2, d[24], 33);
	range_check(exec, 3, d[25], 12);
	if (d[24] >= 21 && !omcid_omcc_supports(1020u))
		*exec |= 0x4000u;
	return OMCI_MR_OK;
}

static enum omci_result vtfd_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	if (!mib_me_find(mib, 47, me->instance)) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* the init failed: its shutdown (the destroy) runs */
		create_rsp(rsp, OMCI_MR_PARAM_ERR, 0);
		return OMCI_MR_PARAM_ERR;
	}
	(void)vtfd_update(ctx, mib, me, me->data, 0xe000u);
	create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void vtfd_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_vlan_tagging_filter_data_destroy(ctx, me->instance);
}

static const struct omci_tbl_class vtfd_tbl = { .tbl_mask = 0, .copy = NULL, .update = vtfd_update, .ops = NULL };

/* ================================================================ 78 VLAN tagging operation configuration data */
static const struct me_attr vtocd_attrs[] = {
	{ .number = 1, .size = 1, .offset = 0, .readable = 1, .writable = 1, .name = "Upstream VLAN tagging operation mode" },
	{ .number = 2, .size = 2, .offset = 1, .readable = 1, .writable = 1, .name = "Upstream VLAN tag TCI value" },
	{ .number = 3, .size = 1, .offset = 3, .readable = 1, .writable = 1, .name = "Downstream VLAN tagging operation mode" },
	{ .number = 4, .size = 1, .offset = 4, .readable = 1, .writable = 1, .name = "Association type" },
	{ .number = 5, .size = 2, .offset = 5, .readable = 1, .writable = 1, .name = "Associated ME pointer" },
};

#define M78_MAX 4u
#define M78_ROWS 17u   /* uvlan + 16 tvlan pairs */
static struct { bool used; u16 inst; u32 k_us, k_ds, rows; int rc; } m78[M78_MAX];

static int m78_slot(u16 inst, bool make)
{
	int free_i = -1;
	for (u32 i = 0; i < M78_MAX; i++) {
		if (m78[i].used && m78[i].inst == inst)
			return (int)i;
		if (!m78[i].used && free_i < 0)
			free_i = (int)i;
	}
	if (!make || free_i < 0)
		return -1;
	memset(&m78[free_i], 0, sizeof m78[free_i]);
	m78[free_i].used = true;
	m78[free_i].inst = inst;
	return free_i;
}

bool omcid_me78_merged(u16 inst, u32 *rows, int *rc)
{
	int i = m78_slot(inst, false);
	if (i < 0)
		return false;
	*rows = m78[i].rows;
	*rc = m78[i].rc;
	return true;
}

static void m78_unmerge(struct omci_ctx *ctx, u16 inst)
{
	int i = m78_slot(inst, false);
	u32 key = omci_ext_vlan_key(78, inst);
	if (i < 0)
		return;
	(void)omci_api_ext_vlan_rules_close(ctx, key, 0, m78[i].k_us);
	(void)omci_api_ext_vlan_rules_close(ctx, key, 1, m78[i].k_ds);
	m78[i].used = false;
}

/* the VLANs the owner turned off head both sets as
 * on a ME 171; where the ME 78's upstream mode TAGS every router frame with a VLAN turned off (attribute 1 = 1 tag / 2 prepend,
 * G.988 9.3.12, its TCI's VID one of them), every upstream frame is dropped (rule 2's / rule 18's / rule 46's shapes, no filter) */
static int m78_merge(struct omci_ctx *ctx, u16 inst, u8 us_mode, u16 us_tci, u8 ds_mode, const u8 (*rows)[16], u32 n,
		     const u16 *drop, u32 ndrop, u32 lan)
{
	u8 us[M78_ROWS + 2u * OMCID_INTENT_TR_MAX + 3u][EVA_SIZE], ds[M78_ROWS + 2u * OMCID_INTENT_TR_MAX][EVA_SIZE];
	u32 nus = 0, nds = 0, iu = 0, id = 0, key = omci_ext_vlan_key(78, inst);
	int s = m78_slot(inst, true), rc = 0;
	bool all = false;
	if (s < 0)
		return OMCI_API_ERROR;
	for (u32 d = 0; d < ndrop && d < OMCID_INTENT_TR_MAX; d++) {
		for (u8 t = 1; t <= 2; t++) {
			ev_drop_rule(us[nus++], t, drop[d]);
			ev_drop_rule(ds[nds++], t, drop[d]);
		}
		all = all || ((us_mode == 1 || us_mode == 2) && (us_tci & 0x0fffu) == drop[d]);
	}
	for (u8 t = 0; all && t <= 2; t++)
		ev_drop_rule(us[nus++], t, -1);
	for (u32 r = 0; r < n && r < M78_ROWS; r++) {
		u32 f[EVF_NUM];
		u8 a_ds[EVA_SIZE], a_us[EVA_SIZE];
		ev_filter(rows[r], f);
		if (ev_owner_actions(ctx, 0, rows[r], f, a_ds, a_us) != 0) {
			rc = OMCI_API_ERROR;
			goto out;
		}
		if (a_us[EVA_VALID])
			memcpy(us[nus++], a_us, EVA_SIZE);
		if (a_ds[EVA_VALID])
			memcpy(ds[nds++], a_ds, EVA_SIZE);
	}
	if (nus && (rc = omci_api_ext_vlan_rules_open(ctx, key, 0, nus, &iu)) != 0)
		goto out;
	m78[s].k_us = nus;
	for (u32 k = 0; k < nus && rc == 0; k++)
		rc = omci_api_ext_vlan_action_add(ctx, key, 0, k, us[k]);
	if (rc == 0 && nds && (rc = omci_api_ext_vlan_rules_open(ctx, key, 1, nds, &id)) == 0)
		m78[s].k_ds = nds;
	for (u32 k = 0; k < nds && rc == 0; k++)
		rc = omci_api_ext_vlan_action_add(ctx, key, 1, k, ds[k]);
	if (rc == 0) {
		if (us_mode && !nus)
			rc = omci_api_ext_vlan_idx_get(ctx, key, 0, &iu);
		if (rc == 0 && ds_mode && !nds)
			rc = omci_api_ext_vlan_idx_get(ctx, key, 1, &id);
		if (rc == 0)
			rc = omci_api_lan_port_ext_vlan_set(ctx, lan & 0xffffu, ds_mode != 0 || nds, (u8)id, us_mode != 0 || nus,
							    (u8)iu, 1);
	}
out:
	m78[s].rows = n + ndrop;
	m78[s].rc = rc;
	return rc;
}

static int vtocd_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *nd, u16 mask)
{
	u8 rows[M78_ROWS][16];
	u16 drop[OMCID_INTENT_TR_MAX];
	u32 n = 0, lan = 0, ndrop = 0;
	int rc;
	bool want = omcid_place_me78_rows(mib, me->instance, rows, M78_ROWS, &n, &lan, drop, &ndrop) && (n || ndrop);
	(void)mask;
	m78_unmerge(ctx, me->instance);
	if (nd[4] == 3 && !ev_port_leads(ctx, mib, (u16)get_be16(nd + 5))) {
		(void)omci_api_vlan_tagging_operation_conf_data_destroy(ctx, me->instance);
		return 0;
	}
	rc = omci_api_vlan_tagging_operation_conf_data_update(ctx, me->instance, nd[0], get_be16(nd + 1), nd[3], nd[4],
							      get_be16(nd + 5));
	if (rc == 0 && want)
		(void)m78_merge(ctx, me->instance, nd[0], get_be16(nd + 1), nd[3], (const u8 (*)[16])rows, n, drop, ndrop, lan);
	return rc != 0 ? -13 : 0;
}

static enum omci_result vtocd_validate(struct mib *mib, const struct me *me, const u8 *d, u16 *exec)
{
	static const u16 target[11] = { 134, 130, 47, 98, 266, 281, 162, 91, 286, 11, 329 };
	u8 t = d[4];
	(void)me;
	range_check(exec, 1, d[0], 2);
	range_check(exec, 3, d[3], 1);
	range_check(exec, 4, t, 11);
	if (t >= 1 && t <= 10 && !mib_me_find(mib, target[t - 1], get_be16(d + 5)))
		*exec |= 0x1800u;
	return OMCI_MR_OK;
}

static enum omci_result vtocd_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	dp_sbc_parse(me->cls, req, me->data);
	r = create_validate(mib, me, rsp);
	if (r != OMCI_MR_OK)
		return r;
	if (vtocd_update(ctx, mib, me, me->data, 0xf800u) != 0) {
		(void)mib_me_delete(mib, me->class_id, me->instance);   /* the init failed: its shutdown (the destroy) runs */
		create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
		return OMCI_MR_PROC_ERR;
	}
	create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void vtocd_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	int i = m78_slot(me->instance, false);
	(void)mib;
	if (i >= 0)
		m78[i].used = false;
	(void)omci_api_vlan_tagging_operation_conf_data_destroy(ctx, me->instance);
}

static const struct omci_tbl_class vtocd_tbl = { .tbl_mask = 0, .copy = NULL, .update = vtocd_update, .ops = NULL };

u32 omcid_ev_olt_rows(u16 inst, u8 (*rows)[16], u32 max)
{
	const struct ev_inst *in = ev_inst(inst);
	u32 n = 0;
	if (!in)
		return 0;
	for (u32 k = 0; k < in->n; k++) {
		const struct ev_row *r = ev_at_idx(in, k);
		if (!r || (r->ours && !r->has_olt))
			continue;
		if (rows && n < max)
			memcpy(rows[n], r->ours ? r->olt : r->data, 16);
		n++;
	}
	return rows && n > max ? max : n;
}

bool omcid_ev_row_find(u16 inst, const u8 *key, struct omcid_ev_rowinfo *ri)
{
	const struct ev_inst *in = ev_inst(inst);
	for (u32 k = 0; in && k < in->n; k++)
		if (ev_key_cmp(in->r[k].data, key) == 0) {
			if (ri) {
				memcpy(ri->data, in->r[k].data, 16);
				ri->ours = in->r[k].ours != 0;
				ri->has_olt = in->r[k].has_olt != 0;
				memcpy(ri->olt, in->r[k].olt, 16);
			}
			return true;
		}
	return false;
}

/* the table's own row semantics for a reader outside the group (the placement replays a VLAN operation the module
 * stored for a point it lacks, omcid_place.c R5): the delete test and the filter-key compare */
bool omcid_ev_row_is_delete(const u8 *row) { return ev_is_delete(row); }
int  omcid_ev_row_key_cmp(const u8 *a, const u8 *b) { return ev_key_cmp(a, b); }

/* the row decoder (G.988 9.3.13 attribute 6; the 14 values ev_filter reads, + the padding of treatment word 1) */
void omcid_ev_row_decode(const u8 *row, struct omcid_ev_fields *f)
{
	u32 v[EVF_NUM];
	ev_filter(row, v);
	f->f_o_prio = (u8)v[EVF_O_PRIO];
	f->f_o_vid = (u16)v[EVF_O_VID];
	f->f_o_tpid = (u8)v[EVF_O_TPID];
	f->f_i_prio = (u8)v[EVF_I_PRIO];
	f->f_i_vid = (u16)v[EVF_I_VID];
	f->f_i_tpid = (u8)v[EVF_I_TPID];
	f->f_ety = (u8)v[EVF_ETYPE];
	f->t_remove = (u8)v[EVF_T_REMOVE];
	f->pad = (u16)(((u32)row[8] << 24 | (u32)row[9] << 16 | (u32)row[10] << 8 | row[11]) >> 20 & 0x3ffu);
	f->t_o_prio = (u8)v[EVF_T_O_PRIO];
	f->t_o_vid = (u16)v[EVF_T_O_VID];
	f->t_o_tpid = (u8)v[EVF_T_O_TPID];
	f->t_i_prio = (u8)v[EVF_T_I_PRIO];
	f->t_i_vid = (u16)v[EVF_T_I_VID];
	f->t_i_tpid = (u8)v[EVF_T_I_TPID];
}

/* the placement's owner rows changed for ME 171 inst (or went): its table re-programmed when the rows ev_program last put first
 * differ from the ones the table now holds of them (no write otherwise) */
void omcid_ev_owner_sync(struct omci_ctx *ctx, u16 inst)
{
	struct ev_inst *in = ev_inst(inst);
	u8 own[OMCID_EV_OWN_MAX][16];
	u16 vids[OMCID_EV_OWN_MAX], drop[OMCID_INTENT_TR_MAX];
	u32 nv = 0, n, ndrop;
	if (!in || in->sink || !in->n)
		return;
	n = ev_owner_rows(ctx, in, own, vids, &nv);
	ndrop = ctx && ctx->mib ? omcid_place_owner_drops(ctx->mib, inst, drop, OMCID_INTENT_TR_MAX) : 0;
	if (n == in->nown && !memcmp(own, in->own, n * 16u) && ndrop == in->ndrop && !memcmp(drop, in->drop, ndrop * sizeof drop[0]))
		return;
	(void)ev_program(ctx, in, in->ds_mode, ev_vendor_now(ctx));
}

static bool ev_act_match(const u8 *a, const struct omcid_ev_frame *f)
{
	bool ety = false;
	for (u32 n = 1; n <= 5; n++)
		ety = ety || a[EVA_ETY1 + n - 1];
	if (ety && (f->ety < 1 || f->ety > 5 || !a[EVA_ETY1 + f->ety - 1]))
		return false;
	if (f->ntags == 0)
		return a[EVA_ZERO] != 0;
	if (f->ntags == 1 ? !a[EVA_ONE] : !a[EVA_TWO])
		return false;
	if (a[EVA_O_VID_EN] && (get_be16(a + EVA_O_VID) & 0x0fffu) != f->vid[0])
		return false;
	if (a[EVA_O_PRIO_EN] && (a[EVA_O_PRIO] & 7u) != f->pcp[0])
		return false;
	if (f->ntags == 2) {
		if (a[EVA_I_VID_EN] && (get_be16(a + EVA_I_VID) & 0x0fffu) != f->vid[1])
			return false;
		if (a[EVA_I_PRIO_EN] && (a[EVA_I_PRIO] & 7u) != f->pcp[1])
			return false;
	}
	return true;
}

static int ev_act_treat(const u8 *a, const struct omcid_ev_frame *f, struct omcid_ev_frame *o)
{
	static const u8 tsel[2] = { EVA_TA, EVA_TB }, vsel[2] = { EVA_TA_VID, EVA_TB_VID };
	struct omcid_ev_frame r;
	if (a[EVA_DISCARD])
		return -1;
	memset(&r, 0, sizeof r);
	r.ety = f->ety;
	for (u32 t = 0; t < 2; t++) {
		u8 tr = a[tsel[t]] & 15u;
		u16 vc = get_be16(a + vsel[t]) & 0x1fffu;
		s32 vid, pcp;
		if (tr > 10)
			continue;
		vid = vc <= 4094 ? (s32)vc : vc == 4096 ? (f->ntags == 2 ? (s32)f->vid[1] : -1) :
		      vc == 4097 ? (f->ntags >= 1 ? (s32)f->vid[0] : -1) : -1;
		pcp = tr <= 7 ? (s32)tr : tr == 8 && f->ntags == 2 ? (s32)f->pcp[1] : tr == 9 && f->ntags >= 1 ? (s32)f->pcp[0] :
		      (s32)OMCID_EV_PCP_UNKNOWN;   /* (a copy from a tag the frame lacks; 10: from the DSCP) */
		if (vid < 0 || r.ntags >= 2)
			return -2;
		r.vid[r.ntags] = (u16)vid;
		r.pcp[r.ntags++] = (u8)pcp;
	}
	if (f->ntags >= 1 && !a[EVA_OUTER_NOT_GEN]) {
		if (r.ntags >= 2)
			return -2;
		r.vid[r.ntags] = f->vid[0];
		r.pcp[r.ntags++] = f->pcp[0];
	}
	if (f->ntags >= 2 && !a[EVA_INNER_NOT_GEN]) {
		if (r.ntags >= 2)
			return -2;
		r.vid[r.ntags] = f->vid[1];
		r.pcp[r.ntags++] = f->pcp[1];
	}
	*o = r;
	return 1;
}

static int ev_walk_acts(const u8 (*acts)[EVA_SIZE], u32 n, const struct omcid_ev_frame *f, struct omcid_ev_frame *o,
			const u8 **hit)
{
	for (u32 pass = 0; pass < 2u; pass++)
		for (u32 i = 0; i < n; i++)
			if (acts[i][EVA_VALID] && (acts[i][EVA_DEF] != 0) == (pass == 1u) && ev_act_match(acts[i], f)) {
				if (hit)
					*hit = acts[i];
				return ev_act_treat(acts[i], f, o);
			}
	if (hit)
		*hit = NULL;
	*o = *f;
	return 0;
}

int omcid_ev_prog_walk(const struct omcid_ev_prog *p, u8 ds, const struct omcid_ev_frame *f, struct omcid_ev_frame *o,
		       const u8 **hit)
{
	return ds ? ev_walk_acts((const u8 (*)[EVA_SIZE])p->ds, p->nds, f, o, hit) :
		    ev_walk_acts((const u8 (*)[EVA_SIZE])p->us, p->nus, f, o, hit);
}

int omcid_ev_prog_of(struct omci_ctx *ctx, u16 inst, struct omcid_ev_prog *p)
{
	struct ev_inst *in = ev_inst(inst);
	if (!in || in->sink || ev_program_to(ctx, in, in->ds_mode, ev_vendor_now(ctx), p, true) != 0)
		return -3;
	return 0;
}

int omcid_ev_walk(struct omci_ctx *ctx, u16 inst, u8 ds, const struct omcid_ev_frame *f, struct omcid_ev_frame *o)
{
	static struct omcid_ev_prog rec;
	if (omcid_ev_prog_of(ctx, inst, &rec) != 0)
		return -3;
	return omcid_ev_prog_walk(&rec, ds, f, o, NULL);
}

int omcid_ev_prog_rows(struct omci_ctx *ctx, const u8 (*rows)[16], u32 n, struct omcid_ev_prog *p)
{
	p->nus = p->nds = 0;
	if (n > OMCID_EV_WALK_MAX)
		return -3;
	for (u32 r = 0; r < n; r++) {
		u32 fv[EVF_NUM];
		u8 a_ds[EVA_SIZE], a_us[EVA_SIZE];
		ev_filter(rows[r], fv);
		if (ev_owner_actions(ctx, 0, rows[r], fv, a_ds, a_us) != 0)
			return -3;
		if (a_us[EVA_VALID])
			memcpy(p->us[p->nus++], a_us, EVA_SIZE);
		if (a_ds[EVA_VALID])
			memcpy(p->ds[p->nds++], a_ds, EVA_SIZE);
	}
	return 0;
}

int omcid_ev_walk_rows(struct omci_ctx *ctx, const u8 (*rows)[16], u32 n, u8 ds, const struct omcid_ev_frame *f,
		       struct omcid_ev_frame *o)
{
	static struct omcid_ev_prog p;
	if (omcid_ev_prog_rows(ctx, rows, n, &p) != 0)
		return -3;
	return omcid_ev_prog_walk(&p, ds, f, o, NULL);
}

/* R5's judge — a table as it WOULD be programmed (omcid_ev_prog_over, omcid_overlay.h). The rows are kept in a
 * scratch instance of their own (the holder's OLT rows, then the written ones), ordered as the vendor arm orders them */
#define EV_HYP_ROWS (2u * OMCID_EV_WALK_MAX + 3u)
static struct ev_row ev_hyp_r[EV_HYP_ROWS];
static struct ev_inst ev_hyp;

static void ev_hyp_order(enum ev_vendor vendor)
{
	if (vendor == EV_HWTC) {
		for (u32 k = 0; k < ev_hyp.n; k++)
			ev_hyp.r[k].idx = k;
	}
}

/* one row written as the overlay writes it (ev_entry_set, the module's rows: a row of a held filter in its place, its default
 * flag kept; a new one at the head on HWTC, else at the tail) -> 0, -3 no room */
static int ev_hyp_put(const u8 *row, u8 def, enum ev_vendor vendor)
{
	u32 k;
	for (k = 0; k < ev_hyp.n; k++)
		if (ev_key_cmp(ev_hyp.r[k].data, row) == 0) {
			memcpy(ev_hyp.r[k].data, row, 16);
			return 0;
		}
	if (ev_hyp.n >= EV_HYP_ROWS)
		return -3;
	ev_insert(&ev_hyp, vendor == EV_HWTC && !def ? 0 : ev_hyp.n, row, def);
	return 0;
}

int omcid_ev_prog_over(struct omci_ctx *ctx, const u16 *holder, u8 ds_mode, const u8 (*rows)[16], u32 n,
		       struct omcid_ev_prog *p)
{
	enum ev_vendor vendor = ev_vendor_now(ctx);
	const struct ev_inst *in = NULL;
	p->nus = p->nds = 0;
	if (holder && (!(in = ev_inst(*holder)) || in->sink))
		return -3;
	memset(&ev_hyp, 0, sizeof ev_hyp);
	ev_hyp.used = true;
	ev_hyp.me_id = holder ? *holder : 0xffffu;
	ev_hyp.ds_mode = ds_mode;
	ev_hyp.r = ev_hyp_r;
	if (in) {
		/* the OLT's rows in their places: an overlay row taken off (the OLT's under it put back), one of its own dropped */
		for (u32 k = 0; k < in->n; k++) {
			const struct ev_row *r = &in->r[k];
			if (r->ours && !r->has_olt)
				continue;
			if (ev_hyp.n >= EV_HYP_ROWS)
				return -3;
			ev_hyp_r[ev_hyp.n] = *r;
			if (r->ours)
				memcpy(ev_hyp_r[ev_hyp.n].data, r->olt, 16);
			ev_hyp_r[ev_hyp.n].ours = ev_hyp_r[ev_hyp.n].has_olt = 0;
			if (r->def)
				ev_hyp.ndef++;
			ev_hyp.n++;
		}
	} else {
		for (u32 d = 0; d < 3u; d++)
			if (ev_hyp_put(ev_defaults[d], 1, vendor) != 0)
				return -3;
	}
	for (u32 r = 0; r < n; r++)
		if (!ev_is_delete(rows[r]) && ev_hyp_put(rows[r], 0, vendor) != 0)
			return -3;
	ev_hyp_order(vendor);
	if (vendor != EV_HWTC && ev_sort(&ev_hyp) != 0)
		return -3;
	return ev_program_to(ctx, &ev_hyp, ds_mode, vendor, p, false) != 0 ? -3 : 0;
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_vtocd = {
	.class_id = 78, .name = "VLAN tagging operation configuration data",
	.attrs = vtocd_attrs, .nattr = (u8)ARRAY_LEN(vtocd_attrs), .data_size = 7,
	.sbc_mask = 0xF800,   /* set-by-create attrs 1-5 (DATA: model prop 'S') */
	.validate = vtocd_validate,
	.shutdown_ex = vtocd_shutdown,
	.tbl = &vtocd_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = vtocd_create,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_SET]    = omci_tbl_set,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_vtfd = {
	.class_id = 84, .name = "VLAN tagging filter data",
	.attrs = vtfd_attrs, .nattr = (u8)ARRAY_LEN(vtfd_attrs), .data_size = 26,
	.sbc_mask = 0xE000,   /* set-by-create attrs 1-3 (DATA: model prop 'S') */
	.validate = vtfd_validate,
	.shutdown_ex = vtfd_shutdown,
	.tbl = &vtfd_tbl,
	.actions = {
		[OMCI_ACT_CREATE] = vtfd_create,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_SET]    = omci_tbl_set,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_evcd = {
	.class_id = 171, .name = "Extended VLAN tagging operation configuration data",
	.attrs = evcd_attrs, .nattr = (u8)ARRAY_LEN(evcd_attrs), .data_size = 50,
	.sbc_mask = 0x8200,   /* set-by-create attrs 1, 7 (DATA: model prop 'S') */
	.validate = evcd_validate,
	.shutdown_ex = evcd_shutdown,
	.tbl = &evcd_tbl,
	.actions = {
		[OMCI_ACT_CREATE]    = evcd_create,
		[OMCI_ACT_DELETE]    = omcid_generic_delete,
		[OMCI_ACT_SET]       = omci_tbl_set,
		[OMCI_ACT_GET]       = omci_tbl_get,
		[OMCI_ACT_GET_NEXT]  = omci_tbl_get_next,
		[OMCI_ACT_SET_TABLE] = omci_tbl_set_table,
	},
};

static const struct me_class *const vlan_classes[] = { &me_vtocd, &me_vtfd, &me_evcd };

static void vlan_reset(struct omci_ctx *ctx)
{
	if (!ctx)
		omci_tbl_copy_reset();
	for (u32 i = 0; i < OMCID_EV_INST_MAX; i++)
		ev_rows_free(&ev_insts[i]);   /* every table's mapping given back */
	memset(ev_insts, 0, sizeof ev_insts);
	omcid_rows_free(&ev_scratch);
	omci_vlan_api_reset(ctx);
}

static const struct omcid_group vlan_group = {
	"vlan", vlan_classes, (u32)ARRAY_LEN(vlan_classes), NULL, 0, vlan_reset
};
OMCID_GROUP(vlan_group);
