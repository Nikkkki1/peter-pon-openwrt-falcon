/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_alu.h"
#include "omcid.h"
#include "omcid_mcast.h"    /* omci_mcast_msc_retag */
#include "omcid_olt.h"      /* omcid_olt_built */
#include "omcid_persona.h"
#include "omcid_profile.h"  /* omcid_profile_get: the family in force */
#include "omcid_table.h"    /* omci_tbl_attr, omci_attr_bit */
#include "str/str.h"
#include <string.h>

#define ALU_UNI_SM    65297u  /* Alu47UniSMV2: 3 MCVid (2 B), 4 MCPbit (1 B) */
#define ALU_DS_TAG    65305u  /* Alu40DsVlantagBehvSM1: 2 VlanTxModeTbl (6-byte rows) */
#define ALU_ENTRIES   5u
#define ALU_SLOTS     32u
#define ALU_FAMILY    "cig"   /* the OMCI software family whose daemon this is (engines.json `cig`: CIG's MecMgr) */
#define ALU_MCVID_ANY 0x1000u
#define ALU_PBIT_NONE 8u

/* gAlu40DsRules as MEC_Alu40DsVlanModeSubtableAction keeps it, for one MIB build */
static struct {
	u32 gen;                  /* the MIB build the rows belong to (mib->gen); another build reads none */
	bool any;
	struct { u16 key; struct { u8 mode; u16 vid; } s[ALU_SLOTS]; } e[ALU_ENTRIES];
} g_r;

bool omcid_alu40(void)
{
	const struct omcid_profile *p = omcid_profile_get();
	const struct omcid_olt_id *k = omcid_olt_built();
	return p && p->family && p->family->name && str_eq(p->family->name, ALU_FAMILY) && k && k->known &&
	       !memcmp(k->vendor, "ALCL", 4) && k->version[4] == 0x00 && k->version[5] == 0x02;
}

static bool rows_of(const struct mib *mib)
{
	return g_r.any && mib && g_r.gen == mib->gen;
}

/* the entry of key (the 65305 instance): the first whose key equals it — a free entry is key 0, as the original's — or -1 */
static int entry_of(u16 key)
{
	for (u32 i = 0; i < ALU_ENTRIES; i++)
		if (g_r.e[i].key == key)
			return (int)i;
	return -1;
}

static void row_take(const struct mib *mib, u16 inst, const u8 *r)
{
	u8 flags = r[1];
	u16 vid = get_be16(r + 2);
	int ei;
	if (!rows_of(mib)) {
		memset(&g_r, 0, sizeof g_r);
		g_r.gen = mib->gen;
		g_r.any = true;
	}
	ei = entry_of(inst);
	if (!(flags & 0x80u)) {
		for (u32 i = 0; ei >= 0 && i < ALU_SLOTS; i++)
			if (g_r.e[ei].s[i].vid == vid) {
				g_r.e[ei].s[i].mode = 0;
				g_r.e[ei].s[i].vid = 0;
				break;
			}
		return;
	}
	if (ei < 0) {
		ei = entry_of(0);
		if (ei < 0)
			return;       /* (the original writes through a NULL entry here: a sixth UNI — not copied) */
		g_r.e[ei].key = inst;
	}
	{
		u32 cand = 0;
		for (u32 i = 0; i < ALU_SLOTS; i++) {
			u32 c = cand ? cand : i;
			if (g_r.e[ei].s[i].vid == vid) {
				g_r.e[ei].s[i].mode = flags & 3u;
				return;
			}
			if (g_r.e[ei].s[i].vid == 0 && g_r.e[ei].s[i].mode == 0)
				cand = c;
		}
		g_r.e[ei].s[cand].vid = vid;
		g_r.e[ei].s[cand].mode = flags & 3u;
	}
}

u8 omcid_alu_tx_mode(const struct mib *mib, u16 inst, u16 vid)
{
	int ei = rows_of(mib) ? entry_of(inst) : -1;
	if (ei < 0 || vid == 0)
		return 0;
	for (u32 i = 0; i < ALU_SLOTS; i++)
		if (g_r.e[ei].s[i].vid == vid)
			return g_r.e[ei].s[i].mode;
	return 0;
}

static bool attr_u16(const struct me *m, u8 n, u16 *v)
{
	const struct me_attr *a = m && m->cls ? omci_tbl_attr(m->cls, n) : NULL;
	if (!a || a->size < 2u)
		return false;
	*v = get_be16(m->data + a->offset);
	return true;
}

static bool attr_u8(const struct me *m, u8 n, u8 *v)
{
	const struct me_attr *a = m && m->cls ? omci_tbl_attr(m->cls, n) : NULL;
	if (!a || a->size < 1u)
		return false;
	*v = m->data[a->offset];
	return true;
}

u8 omcid_alu_mc_tags(struct mib *mib, u16 sub, u8 *us_ctrl, u8 *ds_ctrl, u16 *ds_tci, u16 *us_inst, u16 *ds_inst)
{
	struct me *bp, *uni;
	u16 tp, mcvid;
	u8 pbit, tx;
	if (!mib || !omcid_alu40())
		return 0;
	if (!(bp = mib_me_find(mib, 47, sub)) || !attr_u16(bp, 4, &tp) || !(uni = mib_me_find(mib, ALU_UNI_SM, tp)) ||
	    !attr_u16(uni, 3, &mcvid) || !attr_u8(uni, 4, &pbit))
		return 0;
	*us_ctrl = 0;
	if (us_inst)
		*us_inst = tp;
	tx = omcid_alu_tx_mode(mib, tp, mcvid);
	switch (tx) {
	case 1:
		*ds_ctrl = 1;
		break;
	case 2:
		if (mcvid == ALU_MCVID_ANY) {
			*ds_ctrl = 0;
		} else if (pbit == ALU_PBIT_NONE) {
			*ds_ctrl = 4;
			*ds_tci = mcvid;
		} else {
			*ds_ctrl = 3;
			*ds_tci = (u16)(((u32)pbit << 13) + mcvid);
		}
		break;
	case 3:
		*ds_ctrl = pbit == ALU_PBIT_NONE ? 4u : 3u;
		*ds_tci = pbit == ALU_PBIT_NONE ? 0u : (u16)((u32)pbit << 13);
		break;
	default:
		return OMCID_ALU_US;
	}
	if (ds_inst)
		*ds_inst = tp;
	return OMCID_ALU_US | OMCID_ALU_DS;
}

void omcid_alu_olt_set(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u16 mask)
{
	if (!mib || !me || (me->class_id != ALU_UNI_SM && me->class_id != ALU_DS_TAG) || !omcid_alu40())
		return;
	if (me->class_id == ALU_DS_TAG) {
		const struct me_attr *a = me->cls ? omci_tbl_attr(me->cls, 2) : NULL;
		/* (attribute 1 alone: the original re-applies on a change of it, and nothing of the multicast record reads it) */
		if (!(mask & omci_attr_bit(2)) || !a || a->size < 4u)
			return;
		row_take(mib, me->instance, me->data + a->offset);   /* (the row the table framework's Set left in the image) */
	}
	for (struct me *m = mib_me_next(mib, 310, NULL); m; m = mib_me_next(mib, 310, m))
		(void)omci_mcast_msc_retag(ctx, mib, m->instance);
}
