/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_vlan.h"
#include "omcid_overlay.h"   /* omcid_ev_lan_held's declaration */
#include "omcid_equip.h"   /* the OMCC store */
#include "omcid_olt.h"
#include "omcid_mcast.h"   /* map 22 (multicast GEM IWTP -> CTP) + omci_api_ext_vlan_idx_release's prototype */
#include "omcid_qos.h"     /* map 19 (QOS_MAP_GEMCTP) */
#include "omcid_uni.h"     /* maps 30 / 31 (VEIP / xDSL -> LAN), the UNI group's */
#include "base/base.h"
#include <string.h>

/* ======================================================================================== the driver buffers == */
struct gpe_ext_vlan_buf {          /* 1044 B: the GET union; SET reads its first 1042 (DATA: DWARF gpe_ext_vlan) */
	u32 index;
	u32 max_vlans;
	u32 evt[2];                    /* extended_vlan_tbl: w0 = output_tpid << 16 | input_tpid; w1 = valid b31 | ptr b29..16 | dscp b2..0 */
	u32 rule[OMCID_EXT_VLAN_RULES][2];
	u32 treat[OMCID_EXT_VLAN_RULES][2];
	u16 num_valid_rules;
	u16 pad;
};
_Static_assert(sizeof(struct gpe_ext_vlan_buf) == OMCID_EXT_VLAN_BUF, "gpe_ext_vlan GET union is 1044 B");
_Static_assert(__builtin_offsetof(struct gpe_ext_vlan_buf, num_valid_rules) == EV_OFF_NUM_VALID, "num_valid_rules @0x410");

struct gpe_tagging_filter_create {
	u32 index;                      /* the out word: the new filter index */
	u32 count;
	u32 tci[64];
	u32 tci_mask;                   /* +0x108 */
	u32 pass_on_match;              /* +0x10c -> header bit 19 pass_on_match_enable (DWARF gpe_tagging_filter_table) */
	u32 tagged_drop;                /* +0x110 -> bit 18 tagged_drop_enable */
	u32 tagged_pass;                /* +0x114 -> bit 17 tagged_pass_enable */
};
_Static_assert(sizeof(struct gpe_tagging_filter_create) == 280, "tagging filter create is 280 B");

#define VMAP_CAP 128u
_Static_assert(VMAP_CAP >= OMCID_EXT_VLAN_ENTRIES, "a VLAN map holds every ext-VLAN entry the driver has");
struct vmap { u32 n; u32 id[VMAP_CAP]; u32 idx[VMAP_CAP]; };
enum { VM_EV_US, VM_EV_DS, VM_EV_LAN, VM_TFILTER, VM_NUM };
static struct vmap vmaps[VM_NUM];
static u8 ev_dscp_held[OMCID_EXT_VLAN_ENTRIES];
bool omci_olt_vendor_is(struct omci_ctx *ctx, const char *four)
{
	struct omcid_olt_id id;
	omcid_olt_named(ctx ? ctx->mib : NULL, &id, NULL);
	return memcmp(id.vendor, four, 4) == 0;
}

/* the ext-VLAN key whose table each LAN port's row names, 0 = none. A LAN port row holds ONE table per direction, so the last
 * one written is the one its frames meet — a table on a UNI's bridge port writes the row and never takes the map's slot */
#define EV_LANS 8u
static u32 ev_lan_run[EV_LANS];
/* ... and each GEM port's (both its rows, upstream and downstream) */
#define EV_GEMS 256u
static u32 ev_gem_run[EV_GEMS];

void omci_vlan_api_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	memset(vmaps, 0, sizeof vmaps);
	memset(ev_lan_run, 0, sizeof ev_lan_run);
	memset(ev_gem_run, 0, sizeof ev_gem_run);
	memset(ev_dscp_held, 0, sizeof ev_dscp_held);
}

static int vmap_get(u32 m, u32 id, u32 *idx)
{
	for (u32 i = 0; i < vmaps[m].n; i++)
		if (vmaps[m].id[i] == id) {
			*idx = vmaps[m].idx[i];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

static int vmap_explicit(u32 m, u32 id, u32 idx)   /* 4.5.0 explicit_map: both keys free */
{
	struct vmap *v = &vmaps[m];
	for (u32 i = 0; i < v->n; i++)
		if (v->id[i] == id || v->idx[i] == idx)
			return OMCI_API_ERROR;
	if (v->n >= VMAP_CAP)
		return OMCI_API_ERROR;
	v->id[v->n] = id;
	v->idx[v->n] = idx;
	v->n++;
	return OMCI_API_SUCCESS;
}

static int vmap_remove(u32 m, u32 id)
{
	struct vmap *v = &vmaps[m];
	for (u32 i = 0; i < v->n; i++)
		if (v->id[i] == id) {
			v->n--;
			v->id[i] = v->id[v->n];
			v->idx[i] = v->idx[v->n];
			return OMCI_API_SUCCESS;
		}
	return OMCI_API_NOT_FOUND;
}

bool omcid_ev_lan_held(u32 lan, u32 *key)
{
	for (u32 i = 0; i < vmaps[VM_EV_LAN].n; i++)
		if (vmaps[VM_EV_LAN].idx[i] == lan) {
			if (key)
				*key = vmaps[VM_EV_LAN].id[i];
			return true;
		}
	return false;
}

u32 omcid_ev_lan_runs(u32 lan) { return lan < EV_LANS ? ev_lan_run[lan] : 0u; }

static int ev_lan_write(struct omci_ctx *ctx, u32 key, u32 lan, u8 ds_en, u8 ds_idx, u8 us_en, u8 us_idx, u8 inc)
{
	int rc = omci_api_lan_port_ext_vlan_set(ctx, lan, ds_en, ds_idx, us_en, us_idx, inc);
	if (rc == 0 && lan < EV_LANS)
		ev_lan_run[lan] = key;
	return rc;
}

static int ev_gem_write(struct omci_ctx *ctx, u32 key, u32 gpix, u8 us_en, u8 us_idx, u8 inc, u8 ds_en, u8 ds_idx)
{
	int rc = omci_api_us_gem_ext_vlan_set(ctx, gpix, us_en, us_idx, inc);
	if (rc == 0)
		rc = omci_api_ds_gem_ext_vlan_set(ctx, gpix, ds_en, ds_idx);
	if (rc == 0 && gpix < EV_GEMS)
		ev_gem_run[gpix] = key;
	return rc;
}

/* the GEM ports whose rows name `key`'s table name none, but the n in keep[] */
static int ev_gems_leave(struct omci_ctx *ctx, u32 key, const u32 *keep, u32 n)
{
	for (u32 g = 0; g < EV_GEMS; g++) {
		bool stays = ev_gem_run[g] != key;
		int rc;
		for (u32 i = 0; i < n && !stays; i++)
			stays = (keep[i] & 0xffffu) == g;
		if (!stays && (rc = ev_gem_write(ctx, 0, g, 0, 0, 0, 0, 0)) != 0)
			return rc;
	}
	return 0;
}

static int foreign_map_get(u32 stock_type, u32 id, u32 *idx)
{
	if (stock_type == 30u)
		return omcid_uni_map_index_get(OMCID_UNI_MAP_VEIP, id, idx);
	if (stock_type == 31u)
		return omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, id, idx);
	return OMCI_API_NOT_FOUND;
}

/* ============================================================================================= ext-VLAN core == */
static int ev_get(struct omci_ctx *ctx, u32 idx, struct gpe_ext_vlan_buf *b)
{
	memset(b, 0, sizeof *b);
	b->index = idx;
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_GET, b, (u32)sizeof *b);
}

static int ev_set(struct omci_ctx *ctx, struct gpe_ext_vlan_buf *b)
{
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_SET, b, (u32)sizeof *b);   /* stock hands 1044 (size word 0x414) */
}

static int ev_free_idx(struct omci_ctx *ctx, u32 *idx)
{
	struct gpe_ext_vlan_buf b;
	for (u32 i = 0; i < OMCID_EXT_VLAN_ENTRIES; i++) {
		int rc = ev_get(ctx, i, &b);
		if (rc != 0)
			return rc;
		if (!(b.evt[1] >> 31)) {
			*idx = i;
			return OMCI_API_SUCCESS;
		}
	}
	return OMCI_API_NOT_FOUND;
}

static int ev_create(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	if (b.evt[1] >> 31)
		return OMCI_API_ERROR;
	if (idx * 64u >= 961u)
		return OMCI_API_ERROR;
	b.evt[1] |= 0x80000000u;
	b.max_vlans = OMCID_EXT_VLAN_RULES;
	b.evt[1] = (b.evt[1] & ~(0x3fffu << 16)) | (((idx << 6) & 0x3fffu) << 16);
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_idx_get(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx)
{
	u32 m = ds ? VM_EV_DS : VM_EV_US;
	int rc;
	if (vmap_get(m, key, idx) == OMCI_API_SUCCESS)
		return OMCI_API_SUCCESS;
	rc = ev_free_idx(ctx, idx);
	if (rc != 0)
		return rc;
	rc = vmap_explicit(m, key, *idx);
	if (rc != 0)
		return rc;
	return ev_create(ctx, *idx);
}

int omci_api_ext_vlan_idx_release(struct omci_ctx *ctx, u32 key, u8 ds, u32 *idx)
{
	u32 m = ds ? VM_EV_DS : VM_EV_US;
	(void)ctx;
	if (vmap_get(m, key, idx) != OMCI_API_SUCCESS)
		return OMCI_API_NOT_FOUND;
	return vmap_remove(m, key);
}

int omci_api_ext_vlan_idx_lookup(u32 key, u8 ds, u32 *idx)
{
	return vmap_get(ds ? VM_EV_DS : VM_EV_US, key, idx);
}

u8 omci_api_dscp_profile_create(struct omci_ctx *ctx, const u8 map[24])
{
	u8 free_idx = 255;
	for (u32 i = 0; i < OMCID_DSCP_PROFILES; i++) {
		struct omci_dscp_profile *p = &ctx->api.dscp[i];
		if (p->ref == 0) {
			if (free_idx == 255)
				free_idx = (u8)i;
		} else if (memcmp(map, p->map, 24) == 0) {
			p->ref++;
			return (u8)i;
		}
	}
	if (free_idx == 255)
		return 255;
	ctx->api.dscp[free_idx].ref = 1;
	memcpy(ctx->api.dscp[free_idx].map, map, 24);
	for (u32 g = 0; g < 64; g++) {
		u32 bit = g * 3u;
		u8 v = 0;
		for (u32 k = 0; k < 3; k++, bit++)
			if (map[bit / 8u] & (0x80u >> (bit % 8u)))
				v |= (u8)(4u >> k);
		ctx->api.pcp[free_idx][g] = v;
	}
	return free_idx;
}

void omci_api_dscp_profile_delete(struct omci_ctx *ctx, u8 profile)
{
	if (profile < OMCID_DSCP_PROFILES && ctx->api.dscp[profile].ref)
		ctx->api.dscp[profile].ref--;
}

int omci_api_dscp_profile_add(struct omci_ctx *ctx, u8 profile)
{
	struct gpe_table_entry e;
	if (profile >= OMCID_DSCP_PROFILES)
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 64; i++) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_DSCP_DECODING, ((u32)profile << 6) | i,
					OMCID_GPE_SZ_DSCP_DECODING, &e) != 0)
			return OMCI_API_ERROR;
		gte_set(&e, DSCP_PCP, ctx->api.pcp[profile][i]);
		gte_set(&e, DSCP_COLOR, 0);
		gte_set(&e, DSCP_DE, 0);
		(void)omci_api_table_write(ctx, OMCID_GPE_SZ_DSCP_DECODING, &e);
	}
	return OMCI_API_SUCCESS;
}

static void ev_dscp_take(struct omci_ctx *ctx, u32 idx, u8 profile)
{
	u8 old;
	if (idx >= OMCID_EXT_VLAN_ENTRIES || profile >= OMCID_DSCP_PROFILES)
		return;
	old = ev_dscp_held[idx];
	ev_dscp_held[idx] = (u8)(profile + 1u);
	if (old)
		omci_api_dscp_profile_delete(ctx, (u8)(old - 1u));
}

int omci_api_ext_vlan_delete(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	u32 ptr;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	if (idx < OMCID_EXT_VLAN_ENTRIES && ev_dscp_held[idx]) {
		omci_api_dscp_profile_delete(ctx, (u8)(ev_dscp_held[idx] - 1u));
		ev_dscp_held[idx] = 0;
	}
	ptr = (b.evt[1] >> 16) & 0x3fffu;
	memset(&b, 0, sizeof b);
	b.index = idx;
	b.evt[1] = ptr << 16;
	b.max_vlans = OMCID_EXT_VLAN_RULES;
	return ev_set(ctx, &b);
}

static u16 ev_tpid(u16 tpid)
{
	return tpid ? tpid : 0x8100u;
}

static int ev_modify(struct omci_ctx *ctx, u32 idx, u16 in_tpid, u16 out_tpid, u8 dscp)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	b.evt[0] = (u32)out_tpid << 16 | in_tpid;
	if (dscp != 255)
		b.evt[1] = (b.evt[1] & ~7u) | (dscp & 7u);
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_rule_clear(struct omci_ctx *ctx, u8 ds, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc;
	(void)ds;   /* only printed */
	rc = ev_get(ctx, idx, &b);
	if (rc != 0 || b.num_valid_rules == 0)
		return rc;
	b.num_valid_rules = 0;
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_rule_delete(struct omci_ctx *ctx, u32 key, u8 ds, u32 rule)
{
	struct gpe_ext_vlan_buf b;
	u32 idx;
	int rc = omci_api_ext_vlan_idx_get(ctx, key, ds, &idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0 || b.num_valid_rules == 0 || rule >= b.num_valid_rules)
		return rc;
	if (b.num_valid_rules >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	for (u32 i = rule; i + 1u < b.num_valid_rules; i++) {
		b.rule[i][0] = b.rule[i + 1][0];
		b.rule[i][1] = b.rule[i + 1][1];
		b.treat[i][0] = b.treat[i + 1][0];
		b.treat[i][1] = b.treat[i + 1][1];
	}
	b.num_valid_rules--;
	return ev_set(ctx, &b);
}

#define EV_ETY_CODES 5u
static const u16 ev_ety_val[EV_ETY_CODES + 1] = { 0, 0x0800, 0x8863, 0x0806, 0x86dd, 0x888e };

struct ev_rule { u8 group, num; s16 p[EVF_NUM]; };
static const struct ev_rule ev_rules[] = {
	{ 0,  1, { 15, 4096, 0, 15, 4096, 0, 0, 0, 15, -1, -1, 15, -1, -1 } },  /*  0 Do nothing (default flow) */
	{ 0,  2, { 15, 4096, 0, 15, 4096, 0, -44, 0, 15, -1, -1, 15, -1, -1 } },  /*  1 Do nothing (non-default flow) */
	{ 0,  3, { 15, 4096, 0, 15, 4096, 0, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /*  2 Drop all (default flow) */
	{ 0,  4, { 15, 4096, 0, 15, 4096, 0, -44, 3, 15, 4096, 0, 15, 4096, 0 } },  /*  3 Drop all (non-default flow) */
	{ 0,  5, { 15, 4096, 0, 15, 4096, 0, 0, 0, 15, -1, -1, -41, -4, -45 } },  /*  4 Insert one full tag X with fixed prio (default flow) */
	{ 0,  6, { 15, 4096, 0, 15, 4096, 0, 0, 0, 15, -1, -1, 10, -4, -45 } },  /*  5 Insert one full tag X with prio from DSCP (default flow) */
	{ 0,  7, { 15, 4096, 0, 15, 4096, 0, -44, 0, 15, -1, -1, 10, -4, -45 } },  /*  6 Insert one full tag X with prio from DSCP for filtered Ether */
	{ 0,  8, { 15, 4096, 0, 15, 4096, 0, -44, 0, 15, -1, -1, -41, -4, -45 } },  /*  7 Insert one full tag X with fixed prio for given Ethertype */
	{ 0,  9, { 15, 4096, 0, 15, 4096, 0, 0, 0, -41, -5, -45, -41, -4, -45 } },  /*  8 Insert two full tags (outer=Y, inner=X) (default flow) */
	{ 0, 10, { 15, 4096, 0, 15, 4096, 0, -44, 0, -41, -5, -45, -41, -4, -45 } },  /*  9 Insert two full tags (outer=Y, inner=X) */
	{ 1,  1, { 15, 4096, 0, 14, 4096, -43, 0, 0, 15, -1, -1, 15, -1, -1 } },  /* 10 Do nothing (default flow) */
	{ 1,  2, { 15, 4096, 0, 14, 4096, -43, 0, 0, 15, -1, -1, 8, -4, -41 } },  /* 11 Add an outer VID and copy prio (default flow) */
	{ 1,  3, { 15, 4096, 0, 14, 4096, -43, -44, 0, 15, -1, -1, 15, -1, -1 } },  /* 12 Do nothing (non-default flow) */
	{ 1,  4, { 15, 4096, 0, 14, 4096, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 13 Drop all (default flow) */
	{ 1,  5, { 15, 4096, 0, 14, -2, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 14 Drop all with VID filter (default flow) */
	{ 1,  6, { 15, 4096, 0, 14, 4096, -43, -44, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 15 Drop all (non-default flow) */
	{ 1,  7, { 15, 4096, 0, 8, 4096, -43, -42, 0, 15, -1, -1, -41, -4, -40 } },  /* 16 Insert one full tag X to all single-tagged, new priority */
	{ 1,  8, { 15, 4096, 0, 8, 4096, -43, -42, 0, 15, -1, -1, 8, -4, -40 } },  /* 17 Insert one full tag X to all single-tagged, copy priority */
	{ 1,  9, { 15, 4096, 0, 8, 4096, -43, -42, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 18 Drop all single-tagged with S-tag */
	{ 1, 10, { 15, 4096, 0, 8, -3, -43, -42, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 19 Drop all single-tagged with S-tag and VIDs */
	{ 1, 11, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, -41, -4, -40 } },  /* 20 Insert one full tag X if outer tag is C */
	{ 1, 12, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, 8, -4, -40 } },  /* 21 Insert one tag X if outer tag is C, copy prio form C */
	{ 1, 13, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, 10, -4, -40 } },  /* 22 Insert one tag X if outer tag is C, derive prio from DSCP */
	{ 1, 14, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, 10, -4, -40 } },  /* 23 Modify tag to X if outer tag is C, derive prio from DSCP */
	{ 1, 15, { 15, 4096, 0, 8, 4096, -43, -42, 0, -41, -5, -40, -41, -4, -40 } },  /* 24 Insert two full tags Y-X to all single-tagged */
	{ 1, 16, { 15, 4096, 0, 8, -2, -43, -42, 0, -41, -5, -40, -41, -4, -40 } },  /* 25 Insert two full tags Y-X to all single-tagged if outer tag i */
	{ 1, 17, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 26 Modify tag if tag is C (new VIDx, new prio Px) */
	{ 1, 18, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, 8, -4, -40 } },  /* 27 Modify tag if tag is C (new VIDx, keep prio Pc) */
	{ 1, 19, { 15, 4096, 0, 8, -2, -43, -42, 0, 15, -1, -1, 15, -1, -1 } },  /* 28 Do not modify anything if tag is C. */
	{ 1, 20, { 15, 4096, 0, -6, -2, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 29 Modify tag if tag is C with given prio (new VIDx, new prio P */
	{ 1, 21, { 15, 4096, 0, -6, -2, -43, -42, 1, 15, -1, -1, 8, -4, -40 } },  /* 30 Modify tag if tag is C with given prio (new VIDx, copy prio) */
	{ 1, 22, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 31 Modify tag if tag is C with any prio (new VIDx, new Px, defa */
	{ 1, 23, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, 8, -4, -40 } },  /* 32 Modify tag if tag is C with same prio (new VIDx, old Px, def */
	{ 1, 24, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, 8, 4096, -40 } },  /* 33 Do not modify tag if tag is C with any priority (old VIDc, o */
	{ 1, 25, { 15, 4096, 0, 14, -2, -43, -42, 1, 15, -1, -1, 10, 4096, -40 } },  /* 34 Modify tag if tag is C with prio from DSCP (old VIDc, new Pc */
	{ 1, 26, { 15, 4096, 0, -6, 4096, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 35 Modify tag if tag is anything with given prio (new VIDx, new */
	{ 1, 27, { 15, 4096, 0, -6, 4096, -43, -42, 1, 15, -1, -1, -41, 4096, -40 } },  /* 36 Modify TPID if tag is anything with given prio (new VIDx, ne */
	{ 1, 28, { 15, 4096, 0, 8, -2, -43, -42, 1, -41, -5, -1, -41, -4, -40 } },  /* 37 Modify a the existing tag (C->X) and add another one Y */
	{ 1, 29, { 15, 4096, 0, 8, -2, -43, -42, 1, -41, -5, -1, 8, -4, -40 } },  /* 38 Modify the existing tag (C->X, copy prio) and add another on */
	{ 1, 30, { 15, 4096, 0, 8, -2, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 39 Remove the tag, if tag is VIDc */
	{ 1, 31, { 15, 4096, 0, -6, -2, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 40 Remove the tag, if tag is VIDc and prio is Pc */
	{ 1, 32, { 15, 4096, 0, 8, 4096, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 41 Remove the tag, whatever it is */
	{ 1, 33, { 15, 4096, 0, 8, 4096, -43, -42, 1, 15, -1, -1, -41, -4, -40 } },  /* 42 Replace the tag, whatever it is, depending on Ethertype */
	{ 2,  1, { 14, 4096, -43, 14, 4096, -43, 0, 0, 15, -1, -1, 15, -1, -1 } },  /* 43 Do nothing (default flow) */
	{ 2,  2, { 14, 4096, -43, 14, 4096, -43, 0, 0, 15, -1, -1, 9, -4, -1 } },  /* 44 Add a 3rd tag VIDx, copy prio from outer */
	{ 2,  3, { 14, 4096, -43, 14, 4096, -43, -44, 0, 15, -1, -1, 15, -1, -1 } },  /* 45 Do nothing (non-default flow) */
	{ 2,  4, { 14, 4096, -43, 14, 4096, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 46 Drop all (default flow) */
	{ 2,  5, { 14, -3, -43, 14, -2, -43, 0, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 47 Drop all with VID filter (default flow) */
	{ 2,  6, { 14, 4096, -43, 14, 4096, -43, -44, 3, 15, 4096, 0, 15, 4096, 0 } },  /* 48 Drop all (non-default flow) */
	{ 2,  7, { 8, -3, -43, 8, -2, -43, -42, 0, 15, -1, -1, -41, -4, -41 } },  /* 49 Add another tag X to tags S (outer) and C (inner) with fixed */
	{ 2,  8, { 8, -3, -43, 8, -2, -43, -42, 0, 15, -1, -1, 9, -4, -41 } },  /* 50 Add another tag X to tags S (outer) and C (inner), copy prio */
	{ 2,  9, { 8, -3, -43, 8, -2, -43, -42, 0, -41, -5, -41, -41, -4, -41 } },  /* 51 Add two tags Y (outer) and  X (inner) to tags S (outer) and  */
	{ 2, 10, { 8, -3, -43, 8, -2, -43, -42, 0, 9, -5, -41, 8, -4, -41 } },  /* 52 Add two tags Y (outer) and  X (inner) to tags S (outer) and  */
	{ 2, 11, { 8, -3, -43, 8, -2, -43, -42, 1, 15, -1, -1, -41, -4, -41 } },  /* 53 Modify the outer tag to new VIDx and new prio */
	{ 2, 12, { 8, -3, -43, 14, 4096, -43, -42, 1, 15, -1, -1, 9, -4, -41 } },  /* 54 Modify the outer tag if outer tag matches */
	{ 2, 13, { -15, -3, -43, 8, 4096, -43, -42, 1, 15, -1, -1, -7, -4, -41 } },  /* 55 Modify the outer tag if outer tag and outer pbit matches */
	{ 2, 14, { -15, 4096, -43, 8, 4096, -43, -42, 1, 15, -1, -1, -7, 4096, -41 } },  /* 56 Modify outer VLAN TPID if outer pbit matches */
	{ 2, 15, { 8, -3, -43, 8, -2, -43, -42, 1, 15, -1, -1, 9, -4, -41 } },  /* 57 Modify the outer tag to new VID and keep prio for inner tag  */
	{ 2, 16, { 8, -3, -43, 8, 4096, -43, -42, 1, 15, -1, -1, 9, -4, -41 } },  /* 58 Modify the outer tag to new VID and keep prio for any inner  */
	{ 2, 17, { 8, -3, -43, 8, 4096, -43, -42, 0, 15, -1, -1, 15, -1, -1 } },  /* 59 Do nothing, if outer VID matches, ignore prio */
	{ 2, 18, { 8, -3, -43, 8, 4096, -43, -42, 1, 15, -1, -1, -41, -4, -41 } },  /* 60 Modify the outer VID and prio if outer VID matches */
	{ 2, 19, { 8, -3, -43, 8, -2, -43, -42, 2, -41, -5, -41, -41, -4, -41 } },  /* 61 Modify both tags to new fixed values and new prios */
	{ 2, 20, { 8, -3, -43, 8, -2, -43, -42, 2, 9, -5, -41, 8, -4, -41 } },  /* 62 Modify both tags to new fixed values and keep prios */
	{ 2, 21, { 8, -3, -43, 8, -2, -43, -42, 2, 8, 4096, -41, 9, 4097, -41 } },  /* 63 Swap both tags */
	{ 2, 22, { 8, -3, -43, 8, -2, -43, -42, 1, 15, -1, -1, 15, -1, -1 } },  /* 64 Remove the outer tag, if tags are S and C.. */
	{ 2, 23, { 8, -3, -43, 8, -2, -43, -42, 2, 15, -1, -1, 15, -1, -1 } },  /* 65 Remove both tags, if tags are S and C. */
	{ 2, 24, { 8, -3, -43, 8, -2, -43, -42, 2, 15, -1, -1, 9, -3, -41 } },  /* 66 Remove the inner tag, if tags are S and C. Retain the priori */
	{ 2, 25, { 8, 4096, -43, 8, 4096, -43, -42, 2, 15, -1, -1, 15, -1, -1 } },  /* 67 Remove both tags. */
};
#define EV_NRULES ((u32)ARRAY_LEN(ev_rules))
_Static_assert(ARRAY_LEN(ev_rules) == 68, "the 7.5.1 rule table has 68 rules");

static const s8 ev_map[][2][32] = {
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  0 = 0.1 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  1 = 0.2 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /*  2 = 0.3 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /*  3 = 0.4 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  4 = 0.5 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  5 = 0.6 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  6 = 0.7 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  7 = 0.8 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  8 = 0.9 */
	{ { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /*  9 = 0.10 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 10 = 1.1 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, 0, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 11 = 1.2 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 12 = 1.3 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 13 = 1.4 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 14 = 1.5 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 15 = 1.6 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 16 = 1.7 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 17 = 1.8 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 18 = 1.9 */
	{ { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 0, 0 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 19 = 1.10 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 20 = 1.11 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 21 = 1.12 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 10, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 22 = 1.13 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 0, 0, 1, 1 } },  /* 23 = 1.14 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 24 = 1.15 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 1 },
	  { 0, 0, 1, 0, 0, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 25 = 1.16 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 26 = 1.17 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 27 = 1.18 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 28 = 1.19 */
	{ { 0, 1, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 29 = 1.20 */
	{ { 0, 1, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 30 = 1.21 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 31 = 1.22 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 32 = 1.23 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 33 = 1.24 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 10, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 } },  /* 34 = 1.25 */
	{ { 0, 1, 0, 1, -22, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, 0, 6, 0, 1, 1 } },  /* 35 = 1.26 */
	{ { 0, 1, 0, 1, -22, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -18, 6, 0, 1, 1 } },  /* 36 = 1.27 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, -21, -25, -20, 8, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 8, -23, 6, 0, 1, 1 } },  /* 37 = 1.28 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 1, -25, 0, 0, 0, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -23, 6, 0, 1, 1 } },  /* 38 = 1.29 */
	{ { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 0, -23, 6, 0, 1, 1 } },  /* 39 = 1.30 */
	{ { 0, 1, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -22, -23, 6, 0, 1, 1 } },  /* 40 = 1.31 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 0, 0, 6, 0, 1, 1 } },  /* 41 = 1.32 */
	{ { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 1 },
	  { 0, 1, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 0, 0, 6, 0, 1, 1 } },  /* 42 = 1.33 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 0, 0 } },  /* 43 = 2.1 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 9, -18, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 44 = 2.2 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 } },  /* 45 = 2.3 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 46 = 2.4 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 1, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 47 = 2.5 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 1, 1, 1 },
	  { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 } },  /* 48 = 2.6 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 49 = 2.7 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 } },  /* 50 = 2.8 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 51 = 2.9 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 0, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 } },  /* 52 = 2.10 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -21, -25, -20, 0, 1, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 53 = 2.11 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -25, -20, 0, 1, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 54 = 2.12 */
	{ { 0, 0, 1, 1, -24, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 1, -17, 1, -18, 0, 0, 0, 1, -22, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -24, -26, 6, 0, 1, 0 } },  /* 55 = 2.13 */
	{ { 0, 0, 1, 1, -24, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 1, -17, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -24, -26, 6, 0, 1, 0 } },  /* 56 = 2.14 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 57 = 2.15 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 58 = 2.16 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 },
	  { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 0 } },  /* 59 = 2.17 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, -17, -18, -19, 0, 1, 0 },
	  { 0, 0, 1, 0, 0, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 9, -26, 6, 0, 1, 0 } },  /* 60 = 2.18 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, -26, 6, 9, -23, 6, 0, 1, 1 } },  /* 61 = 2.19 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, -21, -25, -20, -17, -18, -19, 0, 1, 1 },
	  { 0, 0, 1, 1, -21, 1, -25, 0, 0, 0, 1, -17, 1, -18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, -26, 6, 8, -23, 6, 0, 1, 1 } },  /* 62 = 2.20 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, -23, -20, 9, -26, -19, 0, 1, 1 },
	  { 0, 0, 1, 0, 0, 1, -23, 0, 0, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 8, -26, 6, 9, -23, 6, 0, 1, 1 } },  /* 63 = 2.21 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 0 },
	  { 0, 1, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 6, 15, 0, 0, 0, 0, 1 } },  /* 64 = 2.22 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, -14, 6, 15, -14, 6, 0, 1, 1 } },  /* 65 = 2.23 */
	{ { 0, 0, 1, 0, 0, 1, -26, 0, 0, 0, 0, 0, 1, -23, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 0, 1 },
	  { 0, 1, 0, 0, 0, 1, -26, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, -26, 6, 9, -23, 6, 0, 1, 1 } },  /* 66 = 2.24 */
	{ { 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0, 15, 0, 0, 0, 1, 1 },
	  { 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, -14, 6, 15, -14, 6, 0, 1, 1 } },  /* 67 = 2.25 */
};
_Static_assert(ARRAY_LEN(ev_map) == 68, "one action map per rule");

int omci_api_ext_vlan_find_rule(const u32 f[EVF_NUM])
{
	int found = -1;
	u32 count = 0;
	for (u32 i = 0; i < EV_NRULES; i++) {
		const s16 *p = ev_rules[i].p;
		u32 v;
		if ((s32)p[EVF_T_REMOVE] != (s32)f[EVF_T_REMOVE])
			continue;
		v = f[EVF_ETYPE];
		if (p[EVF_ETYPE] == -42) {
			if (v > EV_ETY_CODES)
				continue;
		} else if (p[EVF_ETYPE] == -44) {
			if (v - 1u >= EV_ETY_CODES)
				continue;
		} else if ((s32)p[EVF_ETYPE] != (s32)v)
			continue;
		if (p[EVF_O_PRIO] == -15 || p[EVF_O_PRIO] == -41) {
			if (f[EVF_O_PRIO] >= 8)
				continue;
		} else if ((s32)p[EVF_O_PRIO] != (s32)f[EVF_O_PRIO])
			continue;
		if (p[EVF_I_PRIO] == -6) {
			if (f[EVF_I_PRIO] >= 8)
				continue;
		} else if ((s32)p[EVF_I_PRIO] != (s32)f[EVF_I_PRIO])
			continue;
		if (p[EVF_O_PRIO] < 15) {
			if (p[EVF_O_VID] == -3) {
				if (f[EVF_O_VID] >= 4096)
					continue;
			} else if ((s32)p[EVF_O_VID] != (s32)f[EVF_O_VID])
				continue;
			if (p[EVF_O_TPID] == -43) {
				if (f[EVF_O_TPID] >= 8 || !((1u << f[EVF_O_TPID]) & 0xf1u))
					continue;
			} else if ((s32)p[EVF_O_TPID] != (s32)f[EVF_O_TPID])
				continue;
		}
		if (p[EVF_I_PRIO] < 15) {
			if (p[EVF_I_VID] == -2) {
				if (f[EVF_I_VID] >= 4096)
					continue;
			} else if ((s32)p[EVF_I_VID] != (s32)f[EVF_I_VID])
				continue;
			if (p[EVF_I_TPID] == -43) {
				if (f[EVF_I_TPID] >= 8 || !((1u << f[EVF_I_TPID]) & 0xf1u))
					continue;
			} else if ((s32)p[EVF_I_TPID] != (s32)f[EVF_I_TPID])
				continue;
		}
		if (p[EVF_T_REMOVE] != 3) {
			s32 tp;
			if (p[EVF_T_O_PRIO] == -41) {
				if (f[EVF_T_O_PRIO] >= 8)
					continue;
			} else if ((s32)p[EVF_T_O_PRIO] != (s32)f[EVF_T_O_PRIO])
				continue;
			tp = p[EVF_T_I_PRIO];
			if (tp == -7 || tp == -41) {
				if (f[EVF_T_I_PRIO] >= 8)
					continue;
			} else if (tp == 8 || tp == 9) {
				if (f[EVF_T_I_PRIO] != 8 && f[EVF_T_I_PRIO] != 9)
					continue;
			} else if (tp != (s32)f[EVF_T_I_PRIO])
				continue;
			if (f[EVF_T_O_PRIO] != 15 && f[EVF_T_O_VID] >= 4096)
				continue;
			if (f[EVF_T_I_PRIO] != 15) {
				v = f[EVF_T_I_VID];
				if (v == 4095 || v >= 4098)
					continue;
				if (p[EVF_T_I_VID] == -4) {
					if (v >= 4096)
						continue;   /* a real VID required */
				} else if (v < 4095)
					continue;       /* a copy (4096/4097) required */
			}
		}
		count++;
		found = (int)i;
	}
	if (count == 0)
		return -1;
	if (count >= 2)
		return -2;
	return found;
}

/* the resolver: -26..-17 name a filter field, anything else is the value itself */
static s32 ev_res(const u32 f[EVF_NUM], s32 v)
{
	static const u8 field[10] = { EVF_O_VID, EVF_T_O_VID, EVF_O_PRIO, EVF_I_VID, EVF_I_PRIO,
				      EVF_T_O_PRIO, EVF_T_O_TPID, EVF_T_I_TPID, EVF_T_I_VID, EVF_T_I_PRIO };
	if (v >= -26 && v <= -17)
		return (s32)f[field[v + 26]];
	return v;
}

static void a16(u8 *a, u32 off, s32 v) { a[off] = (u8)((u32)v >> 8); a[off + 1] = (u8)v; }

static void tpid_bits(u8 *a, u32 base, u32 code, bool ds)
{
	switch (code) {
	case 4: a[base + (ds ? 3u : 2u)] = 1; break;
	case 5: a[base + 3] = 1; break;
	case 6: a[base + 1] = 1; a[base + 3] = 1; break;
	case 7: a[base] = 1; a[base + 1] = 1; a[base + 3] = 1; break;
	default: break;
	}
}

static int ev_ethertype(u8 *a, u32 et)
{
	if (et == 0)
		return 0;
	a[EVA_DEF] = 0;
	if (et >= 1 && et <= EV_ETY_CODES) {
		a[EVA_ETY1 + et - 1] = 1;
		return 0;
	}
	return OMCI_API_ERROR;
}

/* the common head of both maps: rule kind bytes; false = no action in this direction */
static bool ev_map_head(const s8 *v, u8 *a)
{
	a[EVA_ZERO] = (u8)v[0];
	a[EVA_ONE]  = (u8)v[1];
	a[EVA_TWO]  = (u8)v[2];
	a[EVA_DEF]  = (u8)v[22];
	if (!a[EVA_ONE] && !a[EVA_ZERO] && !a[EVA_TWO])
		return false;
	a[EVA_VALID] = 1;
	return true;
}

static int ev_us_map(u32 rule, const u32 f[EVF_NUM], u8 *a)
{
	const s8 *v = ev_map[rule][0];
	s32 t35, t30;
	memset(a, 0, EVA_SIZE);
	if (!ev_map_head(v, a))
		return 0;
	a[EVA_O_VID_EN] = (u8)v[5];
	a16(a, EVA_O_VID, ev_res(f, v[6]));
	a[EVA_O_PRIO_EN] = (u8)v[3];
	a[EVA_O_PRIO] = (u8)ev_res(f, v[4]);
	a[EVA_I_VID_EN] = (u8)v[12];
	a16(a, EVA_I_VID, ev_res(f, v[13]));
	a[EVA_I_PRIO_EN] = (u8)v[10];
	a[EVA_I_PRIO] = (u8)ev_res(f, v[11]);
	a[EVA_TA] = (u8)ev_res(f, v[23]);
	a16(a, EVA_TA_VID, ev_res(f, v[24]));
	t35 = ev_res(f, v[25]);
	a[EVA_TA_TPID] = (u8)t35;
	a[EVA_TB] = (u8)ev_res(f, v[26]);
	a16(a, EVA_TB_VID, ev_res(f, v[27]));
	t30 = ev_res(f, v[28]);
	a[EVA_TB_TPID] = (u8)t30;
	a[EVA_OUTER_NOT_GEN] = (u8)v[30];
	a[EVA_INNER_NOT_GEN] = (u8)v[31];
	a[EVA_DISCARD] = (u8)v[29];
	if (v[0]) {
		if ((u8)t35 < 6)
			a[EVA_TA_TPID] = (u8)(((1u << t35) & 0x23u) ? 4 : ((1u << t35) & 0x0cu) ? 6 : a[EVA_TA_TPID]);
		if ((u8)t30 < 6)
			a[EVA_TB_TPID] = (u8)(((1u << t30) & 0x23u) ? 4 : ((1u << t30) & 0x0cu) ? 6 : a[EVA_TB_TPID]);
	}
	if (v[1])
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_I_TPID], false);
	if (v[2]) {
		tpid_bits(a, EVA_I_DE_FILTER, f[EVF_I_TPID], false);
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_O_TPID], false);
	}
	return ev_ethertype(a, f[EVF_ETYPE]);
}

static int ev_ds_map(u32 rule, u8 ds_mode, const u32 f[EVF_NUM], u8 *a)
{
	const s8 *v = ev_map[rule][1];
	bool vid, prio;
	memset(a, 0, EVA_SIZE);
	if (ev_rules[rule].num == 3 && ds_mode < 5 && rule >= 2)
		v = ev_map[rule - 2][1];
	if (!ev_map_head(v, a))
		return 0;
	vid = !(ds_mode == 4 || ds_mode == 7);
	prio = !(ds_mode == 3 || ds_mode == 6);
	if (vid) {
		a[EVA_O_VID_EN] = (u8)v[5];
		a16(a, EVA_O_VID, ev_res(f, v[6]));
		a[EVA_I_VID_EN] = (u8)v[12];
		a16(a, EVA_I_VID, ev_res(f, v[13]));
	}
	if (prio) {
		a[EVA_O_PRIO_EN] = (u8)v[3];
		a[EVA_O_PRIO] = (u8)ev_res(f, v[4]);
		a[EVA_I_PRIO_EN] = (u8)v[10];
		a[EVA_I_PRIO] = (u8)ev_res(f, v[11]);
	}
	a[EVA_TA] = (u8)ev_res(f, v[23]);
	a16(a, EVA_TA_VID, ev_res(f, v[24]));
	a[EVA_TA_TPID] = (u8)ev_res(f, v[25]);
	a[EVA_TB] = (u8)ev_res(f, v[26]);
	a16(a, EVA_TB_VID, ev_res(f, v[27]));
	a[EVA_TB_TPID] = (u8)ev_res(f, v[28]);
	a[EVA_OUTER_NOT_GEN] = (u8)v[30];
	a[EVA_INNER_NOT_GEN] = (u8)v[31];
	a[EVA_DISCARD] = ds_mode == 8 ? 1u : (u8)v[29];
	if (v[1])
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_I_TPID], true);
	if (v[2]) {
		if (f[EVF_I_TPID] == 6)
			a[EVA_I_DE_EN] = 1;
		else if (f[EVF_I_TPID] == 7) {
			a[EVA_I_DE_FILTER] = 1;
			a[EVA_I_DE_EN] = 1;
		}
		tpid_bits(a, EVA_O_DE_FILTER, f[EVF_O_TPID], true);
	}
	return ev_ethertype(a, f[EVF_ETYPE]);
}

int omci_api_ext_vlan_filter2action(struct omci_ctx *ctx, u8 ds_mode, const u32 f[EVF_NUM], u8 ds[EVA_SIZE], u8 us[EVA_SIZE])
{
	int rule, rc;
	(void)ctx;
	memset(us, 0, EVA_SIZE);
	memset(ds, 0, EVA_SIZE);
	rule = omci_api_ext_vlan_find_rule(f);
	if (rule < 0)
		return 0;
	rc = ev_us_map((u32)rule, f, us);
	if (rc != 0 || ds_mode == 1)
		return rc;
	return ev_ds_map((u32)rule, ds_mode, f, ds);
}

/* the action's Ethertype filter code: the one ETYn flag ev_ethertype set, 0 = none */
static u32 ev_ety_code(const u8 *a)
{
	for (u32 n = 1; n <= EV_ETY_CODES; n++)
		if (a[EVA_ETY1 + n - 1])
			return n;
	return 0;
}

static int ev_custom_ety(struct omci_ctx *ctx, u32 n)
{
	u32 w[8], v = ev_ety_val[n];
	memset(w, 0, sizeof w);
	if (omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_CUSTOM_GET, w, 32) != 0)
		return OMCI_API_ERROR;   /* "can't read custom vlan" */
	if ((w[n] & 0xffffu) == v)   /* w[n] = word 0x300 + n (DWARF gpe_ext_vlan_custom: ety1..5 = words 1..5) */
		return OMCI_API_SUCCESS;
	if ((w[n] & 0xffffu) != 0)
		return OMCI_API_ERROR;   /* slot n holds another Ethertype */
	w[n] = (w[n] & 0xffff0000u) | v;   /* the upper half (a mask: tse5.bin seeds 0xFFFF) and the other words as read */
	return omci_api_issue(ctx, OMCID_IOC_GPE_EXT_VLAN_CUSTOM_SET, w, 32u) != 0 ? OMCI_API_ERROR : 0;
}

int omci_api_ext_vlan_action_add(struct omci_ctx *ctx, u32 key, u8 ds, u32 entry, const u8 a[EVA_SIZE])
{
	struct gpe_ext_vlan_buf b;
	u32 idx, et, r0, r1, t0, t1;
	int rc;
	if (entry >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	rc = omci_api_ext_vlan_idx_get(ctx, key, ds, &idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	et = ev_ety_code(a);
	if (et && ev_custom_ety(ctx, et) != 0)
		return OMCI_API_ERROR;
	r0 = (u32)(a[EVA_O_DE_FILTER] & 1) << 28 | (u32)(a[EVA_O_DE_EN] & 1) << 27 | (u32)(a[EVA_O_REG_TPID] & 1) << 26 |
	     (u32)(a[EVA_O_IN_TPID] & 1) << 25 | (get_be16(a + EVA_O_VID) & 0xfffu) << 13 | (u32)(a[EVA_O_VID_EN] & 1) << 12 |
	     (u32)(a[EVA_O_PRIO] & 7) << 9 | (u32)(a[EVA_O_PRIO_EN] & 1) << 8 | (u32)(a[EVA_TWO] & 1) << 2 |
	     (u32)(a[EVA_ONE] & 1) << 1 | (u32)(a[EVA_ZERO] & 1);
	r1 = (u32)(a[EVA_VALID] & 1) << 31 | (u32)(a[EVA_DEF] & 1) << 29 | (u32)(a[EVA_ETY5] & 1) << 25 |
	     (u32)(a[EVA_ETY4] & 1) << 24 | (u32)(a[EVA_ETY3] & 1) << 23 | (u32)(a[EVA_ETY2] & 1) << 22 |
	     (u32)(a[EVA_ETY1] & 1) << 21 | (u32)(a[EVA_I_DE_FILTER] & 1) << 20 | (u32)(a[EVA_I_DE_EN] & 1) << 19 |
	     (u32)(a[EVA_I_REG_TPID] & 1) << 18 | (u32)(a[EVA_I_IN_TPID] & 1) << 17 | (get_be16(a + EVA_I_VID) & 0xfffu) << 5 |
	     (u32)(a[EVA_I_VID_EN] & 1) << 4 | (u32)(a[EVA_I_PRIO] & 7) << 1 | (u32)(a[EVA_I_PRIO_EN] & 1);
	t0 = (u32)(a[EVA_TB_TPID] & 7) << 17 | (get_be16(a + EVA_TB_VID) & 0x1fffu) << 4 | (a[EVA_TB] & 15u);
	t1 = (u32)(a[EVA_VALID] & 1) << 31 | (u32)(a[EVA_INNER_NOT_GEN] & 1) << 26 | (u32)(a[EVA_OUTER_NOT_GEN] & 1) << 25 |
	     (u32)(a[EVA_DISCARD] & 1) << 24 | (u32)(a[EVA_TA_TPID] & 7) << 17 | (get_be16(a + EVA_TA_VID) & 0x1fffu) << 4 |
	     (a[EVA_TA] & 15u);
	if (entry < b.num_valid_rules)
		idx = entry;                                   /* "replace existing %s rule %d" */
	else if (b.num_valid_rules < OMCID_EXT_VLAN_RULES)
		idx = b.num_valid_rules++;                     /* "add new %s rule" */
	else
		idx = OMCID_EXT_VLAN_RULES;                    /* full: nothing written, SET anyway */
	if (idx < OMCID_EXT_VLAN_RULES) {
		b.rule[idx][0] = r0;
		b.rule[idx][1] = r1;
		b.treat[idx][0] = t0;
		b.treat[idx][1] = t1;
	}
	return ev_set(ctx, &b);
}

int omci_api_ext_vlan_rules_open(struct omci_ctx *ctx, u32 key, u8 ds, u32 k, u32 *idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = omci_api_ext_vlan_idx_get(ctx, key, ds, idx);
	if (rc != 0)
		return rc;
	rc = ev_get(ctx, *idx, &b);
	if (rc != 0)
		return rc;
	if (b.num_valid_rules + k > OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	b.evt[0] = (u32)ev_tpid((u16)(b.evt[0] >> 16)) << 16 | ev_tpid((u16)b.evt[0]);
	for (u32 i = b.num_valid_rules; i-- > 0;) {
		memcpy(b.rule[i + k], b.rule[i], sizeof b.rule[0]);
		memcpy(b.treat[i + k], b.treat[i], sizeof b.treat[0]);
	}
	for (u32 i = 0; i < k; i++) {
		memset(b.rule[i], 0, sizeof b.rule[0]);
		memset(b.treat[i], 0, sizeof b.treat[0]);
	}
	b.num_valid_rules = (u16)(b.num_valid_rules + k);
	return ev_set(ctx, &b);
}

/* ... and the k head slots closed again (the rules after them move down; the freed tail zeroed). An entry the key does not
 * map: nothing to do (0) */
int omci_api_ext_vlan_rules_close(struct omci_ctx *ctx, u32 key, u8 ds, u32 k)
{
	struct gpe_ext_vlan_buf b;
	u32 idx, n;
	int rc;
	if (!k || vmap_get(ds ? VM_EV_DS : VM_EV_US, key, &idx) != OMCI_API_SUCCESS)
		return 0;
	rc = ev_get(ctx, idx, &b);
	if (rc != 0)
		return rc;
	n = b.num_valid_rules;
	if (k > n)
		k = n;
	for (u32 i = 0; i + k < n; i++) {
		memcpy(b.rule[i], b.rule[i + k], sizeof b.rule[0]);
		memcpy(b.treat[i], b.treat[i + k], sizeof b.treat[0]);
	}
	for (u32 i = n - k; i < n; i++) {
		memset(b.rule[i], 0, sizeof b.rule[0]);
		memset(b.treat[i], 0, sizeof b.treat[0]);
	}
	b.num_valid_rules = (u16)(n - k);
	return ev_set(ctx, &b);
}

/* ====================================================================== LAN-port / GEM-port / bridge-port == */
int omci_api_lan_port_ext_vlan_set(struct omci_ctx *ctx, u32 lan, u8 egress_en, u8 egress_idx, u8 ingress_en,
				   u8 ingress_idx, u8 incremental)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_LAN_PORT, lan, OMCID_GPE_SZ_LAN_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, LP_EXT_VLAN_ENABLE_EGRESS, egress_en);
	gte_set(&e, LP_EXT_VLAN_INDEX_EGRESS, egress_idx);
	gte_set(&e, LP_EXT_VLAN_ENABLE_INGRESS, ingress_en);
	gte_set(&e, LP_EXT_VLAN_INDEX_INGRESS, ingress_idx);
	gte_set(&e, LP_EXT_VLAN_INCREMENTAL, incremental);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_LAN_PORT, &e);
}

int omci_api_us_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx, u8 incremental)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix & 0xffffu, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, USG_EXT_VLAN_ENABLE, en);
	gte_set(&e, USG_EXT_VLAN_INDEX, idx);
	gte_set(&e, USG_EXT_VLAN_INCREMENTAL, incremental);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_US_GEM_PORT, &e);
}

int omci_api_ds_gem_ext_vlan_set(struct omci_ctx *ctx, u32 gpix, u8 en, u8 idx)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix & 0xffffu, OMCID_GPE_SZ_DS_GEM_PORT, &e) != 0)
		return OMCI_API_ERROR;
	gte_set(&e, DSG_EXT_VLAN_ENABLE, en);
	gte_set(&e, DSG_EXT_VLAN_INDEX, idx);
	return omci_api_table_write(ctx, OMCID_GPE_SZ_DS_GEM_PORT, &e);
}

static int bp_resolve(struct omci_ctx *ctx, u16 bp_me, s32 *kind, u32 *conn)
{
	static const s32 kinds[4] = { 0, -1, 2, 1 };
	struct gpe_table_entry e;
	u32 bp;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bp_me, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*kind = kinds[gte_get(&e, BP_TP_TYPE)];
	*conn = gte_get(&e, BP_TP_POINTER);
	return OMCI_API_SUCCESS;
}

static int pm_itp_get(struct omci_ctx *ctx, u32 pm, u32 itp[8])
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_PMAPPER, pm & 0xffffu, OMCID_GPE_SZ_PMAPPER, &e) != 0 ||
	    !gte_get(&e, PM_VALID))
		return OMCI_API_ERROR;
	for (u32 i = 0; i < 8; i++)
		itp[i] = gte_pm_itp_get(&e, i);
	return OMCI_API_SUCCESS;
}

int omci_api_ext_vlan_cfg_data_update(struct omci_ctx *ctx, u8 assoc, u16 me_id, u16 ptr, u16 in_tpid, u16 out_tpid,
				      const u8 dscp_map[24], u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id), idx[2] = { 0, 0 }, conn = 0, lan;
	u32 ndir = ds_mode == 1 ? 1u : 2u;
	s32 kind = 0;
	u32 pc[5];
	int rc;

	in_tpid = ev_tpid(in_tpid);
	out_tpid = ev_tpid(out_tpid);
	for (u32 d = 0; d < ndir; d++) {
		u8 profile;
		rc = omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx[d]);
		if (rc != 0)
			return rc;
		profile = omci_api_dscp_profile_create(ctx, dscp_map);
		if (profile < OMCID_DSCP_PROFILES)
			(void)omci_api_dscp_profile_add(ctx, profile);
		/* else stock prints "no more free dscp entries" and modifies with 255 (pointer unchanged) */
		rc = d == 0 ? ev_modify(ctx, idx[d], in_tpid, out_tpid, profile)
			    : ev_modify(ctx, idx[d], out_tpid, in_tpid, profile);
		if (rc != 0)
			return rc;   /* "Ext VLAN table modify failed" */
		ev_dscp_take(ctx, idx[d], profile);
	}
	memset(pc, 0, sizeof pc);
	if (omci_api_issue(ctx, OMCID_IOC_GPE_PARSER_CFG_GET, pc, (u32)sizeof pc) != 0)
		return OMCI_API_ERROR;   /* "Parser config update failed" */
	pc[3] = in_tpid;
	if (omci_api_issue(ctx, OMCID_IOC_GPE_PARSER_CFG_SET, pc, (u32)sizeof pc) != 0)
		return OMCI_API_ERROR;

	switch (assoc) {
	case 0:
		rc = bp_resolve(ctx, ptr, &kind, &conn);
		if (rc != 0)
			return rc;
		conn &= 0xffu;
		break;
	case 1:
		kind = 2;
		rc = omci_map_index_get(ctx, OMCI_MAP_DOT1PMAPPER, ptr, &conn);
		if (rc != 0)
			return rc;
		break;
	case 5:
		rc = omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, ptr, &conn);
		if (rc != 0)
			return rc;
		kind = 1;
		break;
	case 6: {
		u32 ctp;
		rc = omci_mcast_map22_get(ptr, &ctp);
		if (rc == 0)
			rc = omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp, &conn);
		if (rc != 0)
			return rc;
		conn &= 0xffffu;
		kind = 1;
		break;
	}
	case 2: case 3: case 4: case 10:
		if (assoc == 3) {
			conn = 4;
		} else {
			rc = assoc == 2 ? omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, ptr, &conn)
					: foreign_map_get(assoc == 4 ? 31u : 30u, ptr, &conn);
			if (rc != 0)
				return rc;
		}
		if (vmap_get(VM_EV_LAN, key, &lan) != OMCI_API_SUCCESS) {
			rc = vmap_explicit(VM_EV_LAN, key, conn);
			if (rc != 0)
				return rc;
		}
		break;
	default:
		return OMCI_API_ERROR;   /* 7, 8, 9: "Unsupported Association Type %u" */
	}

	if (assoc == 0)
		(void)vmap_remove(VM_EV_LAN, key);   /* (a bridge port's table holds no slot: one the placement gives back leaves its own) */
	/* the association moved: a LAN port it leaves names this table no longer */
	for (lan = 0; lan < EV_LANS; lan++)
		if (ev_lan_run[lan] == key && !(kind == 0 && lan == conn)) {
			rc = ev_lan_write(ctx, 0, lan, 0, 0, 0, 0, 0);
			if (rc != 0)
				return rc;
		}
	if (kind == 1) {
		rc = ev_gems_leave(ctx, key, &conn, 1);
		return rc != 0 ? rc : ev_gem_write(ctx, key, conn & 0xffffu, 1, (u8)idx[0], 1, ndir == 2u, (u8)idx[1]);
	}
	if (kind == 2) {
		u32 itp[8];
		rc = pm_itp_get(ctx, conn & 0xffffu, itp);
		if (rc != 0)
			return rc;   /* "pMapper at index %u get failed" */
		rc = ev_gems_leave(ctx, key, itp, 8);
		for (u32 i = 0; i < 8 && rc == 0; i++)
			if (itp[i] != 255)
				rc = ev_gem_write(ctx, key, itp[i], 1, (u8)idx[0], 1, ndir == 2u, (u8)idx[1]);
		if (rc != 0)
			return rc;
		return 0;
	}
	rc = ev_gems_leave(ctx, key, NULL, 0);
	if (rc != 0)
		return rc;
	if (kind == 0)
		return ev_lan_write(ctx, key, conn & 0xffffu, ds_mode != 1, (u8)idx[1], 1, (u8)idx[0], 1);
	return 0;
}

static int ev_destroy(struct omci_ctx *ctx, u32 key, bool absent_lan_is_error)
{
	u32 idx, lan;
	int rc;
	for (u32 m = VM_EV_US; m <= VM_EV_DS; m++)
		if (vmap_get(m, key, &idx) == OMCI_API_SUCCESS) {
			(void)vmap_remove(m, key);
			rc = omci_api_ext_vlan_delete(ctx, idx);
			if (rc != 0)
				return rc;
		}
	for (lan = 0; lan < EV_LANS; lan++)
		if (ev_lan_run[lan] == key) {
			rc = ev_lan_write(ctx, 0, lan, 0, 0, 0, 0, 0);
			if (rc != 0)
				return rc;
		}
	rc = ev_gems_leave(ctx, key, NULL, 0);
	if (rc != 0)
		return rc;
	if (vmap_get(VM_EV_LAN, key, &lan) != OMCI_API_SUCCESS)
		return absent_lan_is_error ? OMCI_API_NOT_FOUND : 0;
	(void)vmap_remove(VM_EV_LAN, key);
	return 0;
}

int omci_api_ext_vlan_cfg_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	return ev_destroy(ctx, omci_ext_vlan_key(171, me_id), false);
}

int omci_api_ext_vlan_tag_oper_table_entry_remove(struct omci_ctx *ctx, u16 me_id, u32 entry, u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id);
	if (entry >= OMCID_EXT_VLAN_RULES)
		return OMCI_API_ERROR;
	for (u32 d = 0; d < (ds_mode == 1 ? 1u : 2u); d++) {
		int rc = omci_api_ext_vlan_rule_delete(ctx, key, (u8)d, entry);
		if (rc != 0)
			return rc;
	}
	return 0;
}

int omci_api_ext_vlan_tag_oper_table_clear(struct omci_ctx *ctx, u16 me_id, u8 ds_mode)
{
	u32 key = omci_ext_vlan_key(171, me_id), idx;
	int rc = 0;
	for (u32 d = 0; d < (ds_mode == 1 ? 1u : 2u); d++) {
		rc = omci_api_ext_vlan_idx_get(ctx, key, (u8)d, &idx);
		if (rc != 0)
			return rc;
		(void)omci_api_ext_vlan_rule_clear(ctx, (u8)d, idx);
	}
	return rc;
}

int omci_api_sce_common_ip_handling(struct omci_ctx *ctx, u8 en)
{
	u32 sc[44];
	int rc;
	memset(sc, 0, sizeof sc);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sc, (u32)sizeof sc);
	if (rc != 0)
		return rc;
	sc[96 / 4] = en != 0;
	sc[80 / 4] = 1;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sc, (u32)sizeof sc);
}

static const u32 tf_ops_a[34] = {
	0x000000a4, 0x0100005c, 0x02000098, 0x030fff3c, 0x040fff38, 0x050fff0c, 0x060fff08, 0x07e0003c, 0x08e00038,
	0x09e0000c, 0x0ae00008, 0x0befff3c, 0x0cefff38, 0x0defff0c, 0x0eefff08, 0x0f0fff3c, 0x100fff38, 0x11e0003c,
	0x12e00038, 0x13efff3c, 0x14efff38, 0x150000b8, 0x160fff34, 0x170fff30, 0x18e00034, 0x19e00030, 0x1aefff34,
	0x1befff30, 0x1c0fff3c, 0x1d0fff38, 0x1ee0003c, 0x1fe00038, 0x20efff3c, 0x21efff38,
};
static const u32 tf_ops_b[34] = {
	0x000000a4, 0x0100005c, 0x02000098, 0x030fff34, 0x040fff30, 0x050fff0c, 0x060fff08, 0x07e00034, 0x08e00030,
	0x09e0000c, 0x0ae00008, 0x0befff34, 0x0cefff30, 0x0defff0c, 0x0eefff08, 0x0f0fff34, 0x100fff30, 0x11e00034,
	0x12e00030, 0x13efff34, 0x14efff30, 0x150000b0, 0x160fff34, 0x170fff30, 0x18e00034, 0x19e00030, 0x1aefff34,
	0x1befff30, 0x1c0fff3c, 0x1d0fff38, 0x1ee0003c, 0x1fe00038, 0x20efff3c, 0x21efff38,
};

/* the forward operation's TCI mask and flag byte from the table this file programs the filter with —
 * PURE, shared with the Service Map's placement reader (omcid_place.c port_takes), so both read one table. An op >= 34 reads
 * as op 0 (as the update does). flags: may be NULL */
u16 omcid_tf_op_mask(u8 fwd_op, u32 omcc_mask, u8 *flags)
{
	const u32 *ops = (omcc_mask & 0x380u) ? tf_ops_a : tf_ops_b;
	u32 w = ops[fwd_op < 34 ? fwd_op : 0];
	if (flags)
		*flags = (u8)(w & 0xffu);
	return (u16)((w >> 8) & 0xffffu);
}

int omci_api_vlan_tagging_filter_data_update(struct omci_ctx *ctx, u16 me_id, const u8 *tci_be, u8 count, u8 fwd_op,
					     u32 omcc_mask)
{
	struct gpe_tagging_filter_create c;
	struct gpe_table_entry e;
	u32 bp, old, dir, flags;
	u16 mask;
	u8 fl;
	int rc;

	if (count == 0)
		return 0;
	if (count >= 13)
		return OMCI_API_ERROR;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return -2;
	rc = vmap_get(VM_TFILTER, me_id, &old);
	if (rc == OMCI_API_SUCCESS) {
		u32 w = old;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_DELETE, &w, (u32)sizeof w);
		if (rc != 0)
			return rc;
		(void)vmap_remove(VM_TFILTER, me_id);
	}
	mask = omcid_tf_op_mask(fwd_op, omcc_mask, &fl);   /* the table by OMCC version, an op >= 34 as op 0 */
	memset(&c, 0, sizeof c);
	c.count = count;
	for (u32 k = 0; k < count; k++)
		c.tci[k] = mask & ((u32)tci_be[2 * k] << 8 | tci_be[2 * k + 1]);
	c.tci_mask = mask;
	flags = fl;
	c.pass_on_match = (flags >> 5) & 1u;
	c.tagged_drop = (flags >> 6) & 1u;
	c.tagged_pass = flags >> 7;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_CREATE, &c, (u32)sizeof c);
	if (rc != 0)
		return rc;                          /* "VLAN tagging filter create failed, ret=%d" — the old one is gone */
	rc = vmap_explicit(VM_TFILTER, me_id, c.index);
	if (rc != 0)
		return rc;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return -6;
	dir = (flags >> 3) & 3u;
	if (gte_get(&e, BP_TP_TYPE) & 2u)
		dir = (dir >> 1) | ((dir & 1u) << 1);
	gte_set(&e, BP_INGRESS_UNTAGGED_DROP, (flags & 4u) ? 0u : 1u);
	gte_set(&e, BP_EGRESS_UNTAGGED_DROP, (flags & 4u) ? 0u : 1u);
	if (dir & 1u) {
		gte_set(&e, BP_TAGGING_FILTER_INGRESS, c.index);
		gte_set(&e, BP_TAGGING_INGRESS_EN, 1);
	} else {
		gte_set(&e, BP_TAGGING_INGRESS_EN, 0);
	}
	if (dir & 2u) {
		gte_set(&e, BP_TAGGING_FILTER_EGRESS, c.index);
		gte_set(&e, BP_TAGGING_EGRESS_EN, 1);
	} else {
		gte_set(&e, BP_TAGGING_EGRESS_EN, 0);
	}
	if (omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return -7;
	return 0;
}

int omci_api_vlan_tagging_filter_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	struct gpe_table_entry e;
	u32 bp, idx;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) == OMCI_API_SUCCESS) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp & 0xffffu, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
			return -3;
		gte_set(&e, BP_TAGGING_INGRESS_EN, 0);
		gte_set(&e, BP_TAGGING_EGRESS_EN, 0);
		gte_set(&e, BP_TAGGING_FILTER_INGRESS, 0);
		gte_set(&e, BP_TAGGING_FILTER_EGRESS, 0);
		gte_set(&e, BP_INGRESS_UNTAGGED_DROP, 0);
		gte_set(&e, BP_EGRESS_UNTAGGED_DROP, 0);
		if (omci_api_table_write(ctx, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
			return -4;
	}
	if (vmap_get(VM_TFILTER, me_id, &idx) != OMCI_API_SUCCESS)
		return 0;
	{
		u32 w = idx;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_TAGGING_FILTER_DELETE, &w, (u32)sizeof w);
		if (rc != 0)
			return rc;
	}
	return vmap_remove(VM_TFILTER, me_id) == OMCI_API_SUCCESS ? 0 : -7;
}

static int ev78_get(struct omci_ctx *ctx, u32 idx, struct gpe_ext_vlan_buf *b, u16 num)
{
	int rc = ev_get(ctx, idx, b);
	if (rc != 0)
		return rc;
	if (!(b->evt[1] >> 31))
		return OMCI_API_ERROR;
	b->num_valid_rules = num;
	b->evt[0] = 0x81008100u;
	b->evt[1] &= ~7u;
	return 0;
}

/* treatment (T0, T1) "add one tag = tci": tagb 15, tagb TPID/VID 0; taga TPID 4, VID tci & 0xfff, prio tci >> 13 */
static void ev78_add_tag(struct gpe_ext_vlan_buf *b, u32 i, u16 tci, bool outer_not_generate)
{
	b->treat[i][0] = (b->treat[i][0] & ~(7u << 17) & 0xfffe000fu & ~0xfu) | 15u;
	b->treat[i][1] |= 1u << 26;                                  /* inner_not_generate */
	if (outer_not_generate)
		b->treat[i][1] |= 1u << 25;
	else
		b->treat[i][1] &= ~(1u << 25);
	b->treat[i][1] &= ~(1u << 24);                               /* discard 0 */
	b->treat[i][1] = (b->treat[i][1] & ~(7u << 17)) | (4u << 17);
	b->treat[i][1] = (b->treat[i][1] & 0xfffe000fu) | ((u32)(tci & 0xfffu) << 4);
	b->treat[i][1] = (b->treat[i][1] & ~0xfu) | ((u32)tci >> 13);
}

static int ev78_us_mode_1(struct omci_ctx *ctx, u32 idx, u16 tci)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 1);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u | 2u;          /* zero_enable | one_enable */
	b.rule[0][1] |= 1u << 29;         /* def */
	ev78_add_tag(&b, 0, tci, true);
	return ev_set(ctx, &b);
}

static int ev78_us_mode_2(struct omci_ctx *ctx, u32 idx, u16 tci)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 2);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u;               /* untagged */
	b.rule[0][1] |= 1u << 29;
	ev78_add_tag(&b, 0, tci, true);
	b.rule[1][0] |= 2u;               /* single tagged: the tag kept (outer generated), a new one added */
	b.rule[1][1] |= 1u << 29;
	ev78_add_tag(&b, 1, tci, false);
	return ev_set(ctx, &b);
}

static int ev78_ds_mode_1(struct omci_ctx *ctx, u32 idx)
{
	struct gpe_ext_vlan_buf b;
	int rc = ev78_get(ctx, idx, &b, 3);
	if (rc != 0)
		return rc;
	b.rule[0][0] |= 1u;  b.rule[0][1] |= 1u << 29;
	b.rule[1][0] |= 2u;  b.rule[1][1] |= 1u << 29;
	b.rule[2][0] |= 4u;  b.rule[2][1] |= 1u << 29;
	for (u32 i = 0; i < 3; i++) {
		b.treat[i][0] |= 15u;                               /* tagb 15 */
		b.treat[i][1] |= 15u;                               /* taga 15 */
		b.treat[i][1] |= (i < 2 ? (1u << 26) : 0u) | (1u << 25);
		if (i == 2)
			b.treat[i][1] &= ~(1u << 26);                   /* double tagged: the inner tag generated */
	}
	return ev_set(ctx, &b);
}

int omci_api_vlan_tagging_operation_conf_data_update(struct omci_ctx *ctx, u16 me_id, u8 us_mode, u16 us_tci,
						     u8 ds_mode, u8 assoc, u16 ptr)
{
	u32 key = omci_ext_vlan_key(78, me_id), us = 0, ds = 0, lan = 0xffffffffu, gpix = 0xffffffffu, tmp;
	int rc = 0;

	if (us_mode != 0) {
		if (omci_api_ext_vlan_idx_get(ctx, key, 0, &us) != 0)
			return OMCI_API_ERROR;
		if (us_mode == 1)
			rc = ev78_us_mode_1(ctx, us, us_tci);
		else if (us_mode == 2)
			rc = ev78_us_mode_2(ctx, us, us_tci);
	}
	if (ds_mode != 0) {
		if (omci_api_ext_vlan_idx_get(ctx, key, 1, &ds) != 0)
			return OMCI_API_ERROR;          /* "ExtVLAN index get failed" -> -1 */
		rc = ds_mode == 1 ? ev78_ds_mode_1(ctx, ds) : 0;
	}
	switch (assoc) {
	case 0: case 10:
		if (omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, &lan) != OMCI_API_SUCCESS)
			return OMCI_API_NOT_FOUND;
		rc = 0;
		break;
	case 4: case 11:
		if (foreign_map_get(assoc == 4 ? 31u : 30u, me_id, &tmp) != OMCI_API_SUCCESS)
			return OMCI_API_NOT_FOUND;
		lan = tmp;
		rc = 0;
		break;
	case 1:
		lan = 4;
		break;
	case 3: {
		s32 kind;
		u32 conn;
		rc = bp_resolve(ctx, ptr, &kind, &conn);
		if (rc != 0)
			return rc;
		if (kind == 0)
			lan = conn;
		else
			gpix = conn;
		rc = 0;
		break;
	}
	default:
		break;
	}
	if (lan != 0xffffffffu) {
		rc = ev_lan_write(ctx, key, lan & 0xffffu, ds_mode != 0, (u8)ds, us_mode != 0, (u8)us, 1);
		if (rc != 0)
			return rc;
		if (vmap_get(VM_EV_LAN, key, &tmp) != OMCI_API_SUCCESS) {
			rc = vmap_explicit(VM_EV_LAN, key, lan);
			if (rc != 0)
				return rc;
		}
	}
	if (gpix != 0xffffffffu) {
		return ev_gem_write(ctx, key, gpix & 0xffffu, us_mode != 0, (u8)us, 1, ds_mode != 0, (u8)ds);
	}
	return rc;
}

int omci_api_vlan_tagging_operation_conf_data_destroy(struct omci_ctx *ctx, u16 me_id)
{
	return ev_destroy(ctx, omci_ext_vlan_key(78, me_id), true);
}

