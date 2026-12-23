/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_mcc.h"
#include "omcid_mcast.h"
#include "omcid_qos.h"     /* omci_api_uni2lan, omcid_iop_isset, the SCE constants ids */
#include "omcid_equip.h"   /* omcid_omcc_supports */
#include "omcid_alarm.h"   /* omcid_alarm_set_by_id (the lost-group alarm) */
#include "omcid_pool.h"     /* the entities past the static parts */
#include "base/base.h"
#include <string.h>
#include <signal.h>
#include <sys/socket.h>

/* ======================================================================================== intrusive lists == */
struct ml { struct ml *next, *prev; };
struct mlist { struct ml head; u32 num; };
#define ML_ENTRY(p, T, m) ((T *)(void *)((u8 *)(p) - __builtin_offsetof(T, m)))

static void ml_self(struct ml *e) { e->next = e->prev = e; }
static void ml_init(struct mlist *l) { ml_self(&l->head); l->num = 0; }
static void ml_detach(struct ml *e)
{
	e->next->prev = e->prev;
	e->prev->next = e->next;
	ml_self(e);
}
static void ml_insert(struct ml *e, struct ml *after)   /* 8.6.3 mcc_list_add */
{
	ml_detach(e);
	after->next->prev = e;
	e->next = after->next;
	after->next = e;
	e->prev = after;
}
static void ml_add_tail(struct mlist *l, struct ml *e) { ml_insert(e, l->head.prev); l->num++; }
static void ml_remove(struct mlist *l, struct ml *e) { ml_detach(e); if (l && l->num) l->num--; }

/* ======================================================================================== the entities == */
#define IP_LEN 16u
enum { FM_NA = 0, FM_INCLUDE = 1, FM_EXCLUDE = 2 };      /* mcc_flt_mode */
enum { SM_NA = 0, SM_ALLOW = 1, SM_BLOCK = 2 };          /* mcc_src_mode */
enum { SA_NA = 0, SA_ADD = 1, SA_REM = 2 };              /* mcc_sa_action */
enum { RL_NA = 0, RL_PORT = 1, RL_SERVICE = 2 };         /* mcc_rl_type */
enum { V_NA = 0, V_IGMP2 = 2, V_IGMP3 = 3, V_MLD1 = 16, V_MLD2 = 17 };   /* mcc_prot_version */

struct grp;
struct clt;
struct src {
	u8 sa[IP_LEN];
	u32 ibw;
	u8 ibw_any, lost;
	bool is_static, used;
	u32 wlist_id;              /* class << 16 | instance (the union {u16 class, u16 instance} as one word) */
	struct clt *clt;
	struct ml src_le, grp_le, clt_le, fwd_le, prt_le;
};
struct clt {
	u8 ca[IP_LEN];
	struct mlist src_list;
	u8 fmode, smode;
	bool is_static, used;
	struct grp *grp;
	struct ml le;
};
struct flw;
struct grp {
	u8 da[IP_LEN];
	struct mlist clt_list, src_link;
	u8 fmode, lost;
	bool is_static, used, age_armed;
	u64 age_due;
	struct flw *flw;
	struct ml le;
	u16 svid;
	u64 joined_ms, report_ms;  /* the clock (io->now_ms) at the group's creation and at the
				    * last report record that named it; nothing reads them but omci_mcc_groups */
};
struct flw {
	u8 id, port;
	u16 cvid, svid;
	struct mlist grp_list;
	struct ml le;
	bool used;
};
struct rl {
	u16 cvid;
	u32 msg_cnt, rate;
	u64 ref_ms;
	struct ml le;
	bool used;
};
struct port {
	u32 join, exce;
	struct mlist flw_list;
	u8 rl_type;
	struct mlist rl_list;
};
struct rec {
	u8 unauth, pass_unauth, discard, version;
	struct { u8 id, port; u16 cvid, svid; } flw;
	u8 da[IP_LEN], ca[IP_LEN];
	struct mlist src_list;
	u8 fmode, smode;
};
struct wlist {
	struct mlist src_list;
	u16 vid;
	u8 pass_unauth;
	u32 prot_mask;
};

#define POOL_SRC 1024u
#define POOL_CLT 256u
#define POOL_GRP 256u
#define POOL_FLW 64u
#define POOL_RL  32u
static struct src src_base[POOL_SRC];
static struct clt clt_base[POOL_CLT];
static struct grp grp_base[POOL_GRP];
static struct flw flw_base[POOL_FLW];
static struct rl  rl_base[POOL_RL];
static struct omcid_pool src_pool = OMCID_POOL_OVER(src_base, struct src, used, "MCC: a source");
static struct omcid_pool clt_pool = OMCID_POOL_OVER(clt_base, struct clt, used, "MCC: a client");
static struct omcid_pool grp_pool = OMCID_POOL_OVER(grp_base, struct grp, used, "MCC: a group");
static struct omcid_pool flw_pool = OMCID_POOL_OVER(flw_base, struct flw, used, "MCC: a flow");
static struct omcid_pool rl_pool  = OMCID_POOL_OVER(rl_base, struct rl, used, "MCC: a rate limiter");

static struct {
	struct omci_mcc_io io;
	u8 vlan_mode;
	struct port port[OMCID_MCC_PORTS];
	struct rec rec;
	bool inited;
} mcc;

#define MCC_ERR_MEM   (-4)    /* OMCI_ERROR_MEMORY */
#define MCC_ERR_GEN   (-1)    /* OMCI_ERROR */
#define MCC_NOT_FOUND (-11)
#define MCC_NO_TABLE  (-16)
#define MCC_NO_MATCH  (-17)

u64 omci_mcc_now_ms(void) { return mcc.io.now_ms ? mcc.io.now_ms(mcc.io.user) : 0; }

/* a counter that moves whenever the groups the core holds may have changed
 * (a group made or deleted, a report record processed), and what the core did with each exception frame since the process
 * started (omcid_mcc.h struct omci_mcc_stats). Outside `mcc`: a MIB rebuild (omci_mcc_reset) forgets the groups, not these.
 * No decision of the core reads either. */
static u32 g_mcc_chg;
static struct omci_mcc_stats g_mcc_st;
static void mcc_changed(void) { g_mcc_chg++; }
static u8 g_mcc_step;
#define MCC_STEP(s) (g_mcc_step = (u8)(s))
u32 omci_mcc_change(void) { return g_mcc_chg; }
const struct omci_mcc_stats *omci_mcc_stats(void) { return &g_mcc_st; }
void omci_mcc_stats_reset(void) { memset(&g_mcc_st, 0, sizeof g_mcc_st); g_mcc_chg = 0; }
void omci_mcc_own_frame(void) { g_mcc_st.own++; }

static bool ip_is_v6(const u8 *ip) { return ip[0] == 0xff; }
static bool ip_is_any(const u8 *ip)
{
	static const u8 any[IP_LEN];
	return memcmp(ip, any, IP_LEN) == 0;
}
static void ip_from_flow(const u8 raw[IP_LEN], u8 out[IP_LEN])
{
	memset(out, 0, IP_LEN);
	if (raw[0] == 0xff)
		memcpy(out, raw, IP_LEN);
	else
		memcpy(out, raw + 12, 4);
}

/* ======================================================================================== pools ========= */
static struct src *src_alloc(void)
{
	struct src *e = omcid_pool_take(&src_pool, NULL);   /* the static part, then a chunk under the floor */
	if (!e)
		return NULL;
	memset(e, 0, sizeof *e);
	e->used = true;
	ml_self(&e->src_le); ml_self(&e->grp_le); ml_self(&e->clt_le); ml_self(&e->fwd_le); ml_self(&e->prt_le);
	return e;
}

static struct src *src_create(struct mlist *list, bool is_static, struct clt *clt, const u8 *sa, u32 ibw, u32 wlist_id)
{
	struct src *e = src_alloc();
	if (!e)
		return NULL;
	memcpy(e->sa, sa, IP_LEN);
	e->ibw = ibw;
	e->is_static = is_static;
	e->clt = clt;
	e->wlist_id = wlist_id;
	if (list)
		ml_add_tail(list, &e->src_le);
	return e;
}

static struct src *src_find(const struct mlist *l, const u8 *sa)
{
	for (struct ml *le = l->head.next; le != &l->head; le = le->next) {
		struct src *e = ML_ENTRY(le, struct src, src_le);
		if (memcmp(e->sa, sa, IP_LEN) == 0)
			return e;
	}
	return NULL;
}

static void src_delete(struct mlist *l, struct src *e)
{
	ml_detach(&e->grp_le);
	ml_detach(&e->clt_le);
	ml_detach(&e->fwd_le);
	ml_detach(&e->prt_le);
	ml_remove(l, &e->src_le);
	e->used = false;
}

static void src_list_delete(struct mlist *l)
{
	while (l->head.next != &l->head)
		src_delete(l, ML_ENTRY(l->head.next, struct src, src_le));
	l->num = 0;
}

static void src_list_clean(struct mlist *l)
{
	static const u8 any[IP_LEN];
	struct ml *le, *nle;
	if (src_find(l, any))
		for (le = l->head.next, nle = le->next; le != &l->head; le = nle, nle = le->next) {
			struct src *e = ML_ENTRY(le, struct src, src_le);
			if (!ip_is_any(e->sa))
				src_delete(l, e);
		}
	for (struct ml *r = l->head.next; r != &l->head; r = r->next) {
		struct src *re = ML_ENTRY(r, struct src, src_le);
		for (le = r->next, nle = le->next; le != &l->head; le = nle, nle = le->next) {
			struct src *e = ML_ENTRY(le, struct src, src_le);
			if (memcmp(re->sa, e->sa, IP_LEN) == 0)
				src_delete(l, e);
		}
	}
}

static void src_list_subtract(struct mlist *l1, const struct mlist *l2)   /* l1 \= l2 */
{
	struct ml *le, *nle;
	for (le = l1->head.next, nle = le->next; le != &l1->head; le = nle, nle = le->next)
		if (src_find(l2, ML_ENTRY(le, struct src, src_le)->sa))
			src_delete(l1, ML_ENTRY(le, struct src, src_le));
}

static int src_list_copy(struct mlist *l1, const struct mlist *l2)
{
	for (const struct ml *le = l2->head.next; le != &l2->head; le = le->next) {
		const struct src *e = ML_ENTRY(le, struct src, src_le);
		if (!src_create(l1, e->is_static, NULL, e->sa, e->ibw, e->wlist_id))
			return MCC_ERR_MEM;
	}
	return 0;
}

static u8 src_action(u8 fmode, u8 smode)
{
	if (smode == SM_NA)
		return SA_ADD;
	if ((smode == SM_ALLOW && fmode == FM_INCLUDE) || (smode == SM_BLOCK && fmode == FM_EXCLUDE))
		return SA_ADD;
	if ((smode == SM_ALLOW && fmode == FM_EXCLUDE) || (smode == SM_BLOCK && fmode == FM_INCLUDE))
		return SA_REM;
	return SA_NA;
}

/* ============================================================================================ clients ===== */
static struct clt *clt_find(const struct mlist *l, const u8 *ca)
{
	for (struct ml *le = l->head.next; le != &l->head; le = le->next) {
		struct clt *e = ML_ENTRY(le, struct clt, le);
		if (memcmp(e->ca, ca, IP_LEN) == 0)
			return e;
	}
	return NULL;
}

static struct clt *clt_create(struct mlist *l, struct grp *g, bool is_static, const u8 *ca)
{
	struct clt *e = omcid_pool_take(&clt_pool, NULL);   /* the static part, then a chunk under the floor */
	if (!e)
		return NULL;
	memset(e, 0, sizeof *e);
	e->used = true;
	memcpy(e->ca, ca, IP_LEN);
	ml_init(&e->src_list);
	ml_self(&e->le);
	e->fmode = FM_INCLUDE;
	e->is_static = is_static;
	e->grp = g;
	ml_add_tail(l, &e->le);
	return e;
}

static void clt_delete(struct mlist *l, struct clt *c)
{
	src_list_delete(&c->src_list);
	ml_remove(l, &c->le);
	c->used = false;
}

static int clt_refresh(const struct mlist *rsl, struct mlist *clist, struct clt *c)
{
	u8 action;
	if (c->smode == SM_NA)
		src_list_delete(&c->src_list);
	action = src_action(c->fmode, c->smode);
	if (action != SA_NA) {
		for (const struct ml *le = rsl->head.next; le != &rsl->head; le = le->next) {
			const struct src *e = ML_ENTRY(le, struct src, src_le);
			struct src *s = src_find(&c->src_list, e->sa);
			if (action == SA_ADD) {
				if (!s) {
					if (!src_create(&c->src_list, e->is_static, c, e->sa, e->ibw, e->wlist_id))
						return MCC_ERR_MEM;
				} else {
					s->lost = 0;
				}
			} else if (s && s->is_static == c->is_static) {
				src_delete(&c->src_list, s);
			}
		}
		if (c->fmode == FM_INCLUDE) {
			static const u8 any[IP_LEN];
			struct src *s = src_find(&c->src_list, any);
			if (s)
				src_delete(&c->src_list, s);
		}
	}
	if ((c->src_list.num == 0 && (c->fmode == FM_INCLUDE || c->smode == SM_BLOCK)) ||
	    (rsl->num == 0 && c->fmode == FM_INCLUDE))
		clt_delete(clist, c);
	return 0;
}

/* ============================================================================================= groups ===== */
static struct grp *grp_find(const struct mlist *l, const u8 *da)
{
	for (struct ml *le = l->head.next; le != &l->head; le = le->next) {
		struct grp *e = ML_ENTRY(le, struct grp, le);
		if (memcmp(e->da, da, IP_LEN) == 0)
			return e;
	}
	return NULL;
}

static struct grp *grp_create(struct mlist *l, struct flw *f, bool is_static, const u8 *da, u16 svid)
{
	struct grp *e = omcid_pool_take(&grp_pool, NULL);   /* the static part, then a chunk under the floor */
	if (!e)
		return NULL;
	memset(e, 0, sizeof *e);
	e->used = true;
	memcpy(e->da, da, IP_LEN);
	ml_init(&e->clt_list);
	ml_init(&e->src_link);
	ml_self(&e->le);
	e->fmode = FM_INCLUDE;
	e->is_static = is_static;
	e->flw = f;
	e->svid = svid;
	e->joined_ms = e->report_ms = omci_mcc_now_ms();
	ml_add_tail(l, &e->le);
	mcc_changed();
	return e;
}

static void slist_clr(struct mlist *gl)   /* unchain every linked source from the group list and from its client ring */
{
	while (gl->head.next != &gl->head) {
		struct src *e = ML_ENTRY(gl->head.next, struct src, grp_le);
		ml_detach(&e->grp_le);
		ml_detach(&e->clt_le);
	}
	gl->num = 0;
}

static void grp_delete(struct mlist *l, struct grp *g)
{
	slist_clr(&g->src_link);
	while (g->clt_list.head.next != &g->clt_list.head)
		clt_delete(&g->clt_list, ML_ENTRY(g->clt_list.head.next, struct clt, le));
	ml_remove(l, &g->le);
	g->used = false;
	mcc_changed();
}

static struct src *slink_find(const struct mlist *l, const u8 *sa)   /* a group's linked list holds sources by grp_le */
{
	for (struct ml *le = l->head.next; le != &l->head; le = le->next) {
		struct src *e = ML_ENTRY(le, struct src, grp_le);
		if (memcmp(e->sa, sa, IP_LEN) == 0)
			return e;
	}
	return NULL;
}

static void slist_link(struct mlist *l1, struct src *e) { ml_insert(&e->grp_le, l1->head.prev); l1->num++; }

static void slist_intersect(struct mlist *l1, const struct mlist *l2)
{
	struct ml *le, *nle;
	bool any = false;
	if (l2->num == 0)
		return;
	if (l1->num == 0) {
		for (struct ml *s = l2->head.next; s != &l2->head; s = s->next)
			slist_link(l1, ML_ENTRY(s, struct src, src_le));
		return;
	}
	if (l2->num == 1)
		any = ip_is_any(ML_ENTRY(l2->head.next, struct src, src_le)->sa);
	for (le = l1->head.next, nle = le->next; le != &l1->head; le = nle, nle = le->next) {
		struct src *e1 = ML_ENTRY(le, struct src, grp_le);
		bool hit = false;
		for (struct ml *s = l2->head.next; s != &l2->head && !hit; s = s->next) {
			struct src *e2 = ML_ENTRY(s, struct src, src_le);
			if (memcmp(e1->sa, e2->sa, IP_LEN) == 0) {
				hit = true;
				ml_insert(&e2->clt_le, e1->clt_le.prev);
			}
		}
		if (!hit)
			ml_remove(l1, le);
	}
	if (any && l1->num == 0)
		slist_link(l1, ML_ENTRY(l2->head.next, struct src, src_le));
}

static void slist_subtract(struct mlist *l1, const struct mlist *l2)
{
	struct ml *le, *nle;
	if (l1->num == 0 || l2->num == 0)
		return;
	for (le = l1->head.next, nle = le->next; le != &l1->head; le = nle, nle = le->next)
		if (src_find(l2, ML_ENTRY(le, struct src, grp_le)->sa))
			ml_remove(l1, le);
}

static void slist_unite(struct mlist *l1, const struct mlist *l2)
{
	if (l2->num == 0)
		return;
	if (l1->num == 0) {
		for (struct ml *s = l2->head.next; s != &l2->head; s = s->next)
			slist_link(l1, ML_ENTRY(s, struct src, src_le));
		return;
	}
	for (struct ml *s = l2->head.next; s != &l2->head; s = s->next) {
		struct src *e2 = ML_ENTRY(s, struct src, src_le);
		bool add = true;
		for (struct ml *le = l1->head.next; le != &l1->head; le = le->next) {
			struct src *e1 = ML_ENTRY(le, struct src, grp_le);
			if (memcmp(e1->sa, e2->sa, IP_LEN) == 0) {
				ml_insert(&e1->clt_le, e2->clt_le.prev);
				add = false;
				break;
			}
		}
		if (add)
			slist_link(l1, e2);
	}
}

static void grp_state_update(struct grp *g)
{
	for (struct ml *le = g->clt_list.head.next; le != &g->clt_list.head; le = le->next) {
		struct clt *c = ML_ENTRY(le, struct clt, le);
		if (c->fmode == FM_INCLUDE)
			g->fmode = FM_INCLUDE;
		if (c->fmode == FM_EXCLUDE)
			g->fmode = FM_EXCLUDE;
	}
	slist_clr(&g->src_link);
	if (g->fmode == FM_EXCLUDE) {
		for (struct ml *le = g->clt_list.head.next; le != &g->clt_list.head; le = le->next) {
			struct clt *c = ML_ENTRY(le, struct clt, le);
			if (c->fmode == FM_EXCLUDE)
				slist_intersect(&g->src_link, &c->src_list);
		}
		for (struct ml *le = g->clt_list.head.next; le != &g->clt_list.head; le = le->next) {
			struct clt *c = ML_ENTRY(le, struct clt, le);
			if (c->fmode == FM_INCLUDE)
				slist_subtract(&g->src_link, &c->src_list);
		}
	} else if (g->fmode == FM_INCLUDE) {
		for (struct ml *le = g->clt_list.head.next; le != &g->clt_list.head; le = le->next)
			slist_unite(&g->src_link, &ML_ENTRY(le, struct clt, le)->src_list);
	}
}

static void grp_refresh(struct flw *f, struct grp *g)
{
	grp_state_update(g);
	g->age_armed = false;
	if ((g->fmode == FM_INCLUDE && g->src_link.num == 0) || g->clt_list.num == 0)
		grp_delete(&f->grp_list, g);
	else
		g->lost = 0;
}

/* ============================================================================================== flows ===== */
static struct flw *flw_find(const struct mlist *l, u8 fid)
{
	for (struct ml *le = l->head.next; le != &l->head; le = le->next) {
		struct flw *e = ML_ENTRY(le, struct flw, le);
		if (e->id == fid)
			return e;
	}
	return NULL;
}

static struct flw *flw_create(struct mlist *l, u8 id, u8 port, u16 cvid, u16 svid)
{
	struct flw *e = omcid_pool_take(&flw_pool, NULL);   /* the static part, then a chunk under the floor */
	if (!e)
		return NULL;
	memset(e, 0, sizeof *e);
	e->used = true;
	e->id = id;
	e->port = port;
	e->cvid = cvid;
	e->svid = svid;
	ml_init(&e->grp_list);
	ml_self(&e->le);
	ml_add_tail(l, &e->le);
	return e;
}

static void flw_delete(struct mlist *l, struct flw *f)
{
	while (f->grp_list.head.next != &f->grp_list.head)
		grp_delete(&f->grp_list, ML_ENTRY(f->grp_list.head.next, struct grp, le));
	ml_remove(l, &f->le);
	f->used = false;
}

/* =========================================================================================== dev layer ===== */
struct mc_port4 { u32 dir, fid, lport, igmp; u8 ip[4]; };
struct mc_port6 { u32 dir, fid, lport, igmp; u8 ip[16]; };
_Static_assert(sizeof(struct mc_port4) == 20, "gpe_ipv4_mc_port is 20 B");
_Static_assert(sizeof(struct mc_port6) == 32, "gpe_ipv6_mc_port is 32 B");
struct mc_fsrc { u32 port_mask; u8 ip[16]; };
struct mc_filter4 { u32 one, fid, bridge, port_map, igmp; u8 ip[4]; u32 include, count; struct mc_fsrc src[8]; };
struct mc_filter6 { u32 one, fid, bridge, port_map, igmp; u8 ip[16]; u32 include, count; struct mc_fsrc src[8]; };
_Static_assert(sizeof(struct mc_filter4) == 192, "the IPv4 MC filter is 192 B");
_Static_assert(sizeof(struct mc_filter6) == 204, "the IPv6 MC filter is 204 B");
#define MC_DIR_REMOVE 0u
#define MC_DIR_DS     1u   /* a general query's destination */
#define MC_DIR_US     2u   /* a report's destination */

static bool dev_ok(int rc) { return rc == 0 || rc == -3011 || rc == -4128 || rc == -4004; }

static int dev_port_ctrl(struct omci_ctx *ctx, u32 dir, bool add, u8 port, u8 fid, const u8 *da)
{
	int rc;
	if (ip_is_v6(da)) {
		struct mc_port6 m = { dir, fid, port, 1, { 0 } };
		memcpy(m.ip, da, 16);
		rc = omci_api_issue(ctx, add ? OMCID_IOC_GPE_IPV6_MC_PORT_ADD : OMCID_IOC_GPE_IPV6_MC_PORT_DELETE, &m, sizeof m);
	} else {
		struct mc_port4 m = { dir, fid, port, 1, { 0 } };
		memcpy(m.ip, da, 4);
		rc = omci_api_issue(ctx, add ? OMCID_IOC_GPE_IPV4_MC_PORT_ADD : OMCID_IOC_GPE_IPV4_MC_PORT_DELETE, &m, sizeof m);
	}
	return dev_ok(rc) ? 0 : rc;
}

static int dev_fid_get(struct omci_ctx *ctx, u16 vid, u8 *fid)
{
	u32 v;
	int rc;
	if (vid == 0) {
		*fid = 0;
		return 0;
	}
	v = vid & 0xfffu;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_VLAN_FID_ADD, &v, sizeof v);
	if (rc != 0)
		return rc;
	*fid = (u8)v;
	return 0;
}

static int dev_vlan_unaware(struct omci_ctx *ctx, u32 en)
{
	u32 sce[OMCID_SCE_CONSTANTS_WORDS];
	int rc;
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, sizeof sce);
	if (rc != 0)
		return rc;
	sce[4] = en;
	return omci_api_issue(ctx, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce, sizeof sce);
}

static int dev_fwd_update(struct omci_ctx *ctx, u8 fid, bool include, u32 bridge, u8 port_map, const u8 *da,
			  const struct mlist *fsl)
{
	union { struct mc_filter4 v4; struct mc_filter6 v6; } f;
	bool v6 = ip_is_v6(da);
	struct mc_fsrc *srcs = v6 ? f.v6.src : f.v4.src;
	u32 n = 0;
	int rc;
	memset(&f, 0, sizeof f);
	f.v4.one = 1;
	f.v4.fid = fid;
	f.v4.bridge = bridge;
	f.v4.port_map = port_map;
	f.v4.igmp = 1;
	if (v6) {
		memcpy(f.v6.ip, da, 16);
		f.v6.include = include;
	} else {
		memcpy(f.v4.ip, da, 4);
		f.v4.include = include;
	}
	for (const struct ml *le = fsl->head.next; le != &fsl->head; le = le->next) {
		const struct src *e = ML_ENTRY(le, struct src, fwd_le);
		u32 mask;
		if (!e->clt || !e->clt->grp || ip_is_v6(e->clt->grp->da) != v6)
			continue;
		if (!include && ip_is_any(e->sa))
			continue;
		memcpy(srcs[n].ip, e->sa, 16);
		mask = e->clt->grp->flw ? 1u << e->clt->grp->flw->port : 0;
		for (const struct ml *p = e->prt_le.next; p != &e->prt_le; p = p->next) {
			const struct src *o = ML_ENTRY(p, struct src, prt_le);
			if (o->clt && o->clt->grp && o->clt->grp->flw)
				mask |= 1u << o->clt->grp->flw->port;
		}
		srcs[n].port_mask = mask;
		if (++n >= 8)
			break;   /* "Source filter limit reached, skipping source entries" */
	}
	if (v6) {
		f.v6.count = n;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_IPV6_MC_FILTER_ADD, &f.v6, sizeof f.v6);
	} else {
		f.v4.count = n;
		rc = omci_api_issue(ctx, OMCID_IOC_GPE_IPV4_MC_FILTER_ADD, &f.v4, sizeof f.v4);
	}
	return (rc == 0 || rc == -3011 || rc == -4004) ? 0 : rc;
}

/* ========================================================================================= omci layer ===== */
/* attribute reads from the ME store (BE, the class's own offsets) */
static struct me *me_get(struct omci_ctx *ctx, u16 cls, u16 inst) { return ctx && ctx->mib ? mib_me_find(ctx->mib, cls, inst) : NULL; }

static int omci_port_idx_get(struct omci_ctx *ctx, u16 me_id, u8 *port)
{
	struct me *bp = me_get(ctx, 47, me_id);
	if (!bp)
		return MCC_NOT_FOUND;
	return omci_api_uni2lan(ctx, get_be16(bp->data + 4), port) != 0 ? MCC_ERR_GEN : 0;
}

static int omci_bridge_info(struct omci_ctx *ctx, u8 port, u16 *br_id, u16 *bp_id)
{
	if (!ctx || !ctx->mib)
		return MCC_NOT_FOUND;
	for (struct me *m = mib_me_next(ctx->mib, 47, NULL); m; m = mib_me_next(ctx->mib, 47, m)) {
		u8 tp = m->data[3];
		if ((tp == 1 || tp == 11) && m->data[5] == (u8)(port + 1u)) {
			*br_id = get_be16(m->data);
			*bp_id = m->instance;
			return 0;
		}
	}
	return MCC_NOT_FOUND;
}

static int omci_port_me_get(struct omci_ctx *ctx, u8 port, u8 version, struct me **out)
{
	u16 br, bp;
	int rc;
	if (!omcid_omcc_supports(0x300u) && (u8)(version - 16u) < 2u)
		return MCC_NOT_FOUND;
	rc = omci_bridge_info(ctx, port, &br, &bp);
	if (rc != 0)
		return rc;
	*out = me_get(ctx, 310, bp);
	return *out ? 0 : MCC_NOT_FOUND;
}

static struct me *omci_profile(struct omci_ctx *ctx, u16 id)
{
	struct me *m = me_get(ctx, 309, id);
	return m ? m : me_get(ctx, 65531, id);
}

static const struct omci_msc_inst *msc_rows(const struct me *msc) { return omci_mcast_msc(msc->instance); }

static int match_309_v4(const struct omci_mop_node *n, const u8 *da, u8 *sa)
{
	static const u8 zero[10];
	const u8 *p0 = n->part[0], *p1 = n->part[1], *p2 = n->part[2];
	if (!n->have[0])
		return 0;
	if (n->have[1] && n->have[2]) {
		/* both MSB parts must hold an IPv4-mapped prefix: bytes 2..11 zero, bytes 12..13 0000 or ffff */
		const u8 *q[2] = { p1, p2 };
		if (memcmp(zero, p1 + 2, 10) != 0 || memcmp(zero, p2 + 2, 10) != 0)
			return 0;
		for (u32 k = 0; k < 2; k++)
			if (!((q[k][12] == 0 && q[k][13] == 0) || (q[k][12] == 0xff && q[k][13] == 0xff)))
				return 0;
	}
	if (memcmp(p0 + 10, da, 4) > 0 || memcmp(da, p0 + 14, 4) > 0)
		return 0;
	memset(sa, 0, IP_LEN);
	memcpy(sa, p0 + 6, 4);
	return memcmp(zero, p0 + 6, 4) == 0 ? 3 : 1;
}

static int match_309_v6(const struct omci_mop_node *n, const u8 *da, u8 *sa)
{
	const u8 *p0 = n->part[0], *p1 = n->part[1], *p2 = n->part[2];
	u16 k0, k1, k2;
	if (!n->have[0] || !n->have[1] || !n->have[2])
		return 0;
	if ((p0[0] & 0x38) != 0 || (p1[0] & 0x38) != 8 || (p2[0] & 0x38) != 16)
		return 0;
	k0 = (u16)((p0[0] & 3u) << 8 | p0[1]);
	k1 = (u16)((p1[0] & 3u) << 8 | p1[1]);
	k2 = (u16)((p2[0] & 3u) << 8 | p2[1]);
	if (k0 != k1 || k0 != k2)
		return 0;
	if (memcmp(p0 + 10, da + 12, 4) > 0 || memcmp(da + 12, p0 + 14, 4) > 0)
		return 0;
	if (memcmp(p2 + 2, da, 12) != 0)
		return 0;
	memset(sa, 0, IP_LEN);
	memcpy(sa + 12, p0 + 6, 4);
	memcpy(sa, p1 + 2, 12);
	return ip_is_any(sa) ? 3 : 1;
}

static int match_65531_v4(const struct omci_emop_node *n, const u8 *da, u8 *sa)
{
	static const u8 zero[12];
	const u8 *b = n->part[0];   /* the 120-B node (4 x 30 B, contiguous) */
	if (memcmp(zero, b + 32, 12) != 0 || memcmp(zero, b + 62, 12) != 0)
		return 0;
	if (memcmp(b + 44, da, 4) > 0 || memcmp(da, b + 74, 4) > 0)
		return 0;
	memset(sa, 0, IP_LEN);
	return 3;
}

static int match_65531_v6(const struct omci_emop_node *n, const u8 *da, u8 *sa)
{
	const u8 *b = n->part[0];
	u16 k0, k1, k2;
	if ((b[0] & 0x30) != 0 || (b[30] & 0x30) != 16 || (b[60] & 0x30) != 32)
		return 0;
	k0 = (u16)((b[0] & 1u) << 8 | b[1]);
	k1 = (u16)((b[30] & 1u) << 8 | b[31]);
	k2 = (u16)((b[60] & 1u) << 8 | b[61]);
	if (k0 != k1 || k0 != k2)
		return 0;
	if (memcmp(b + 32, da, 16) > 0 || memcmp(da, b + 62, 16) > 0)
		return 0;
	memset(sa, 0, IP_LEN);
	return 3;
}

static int omci_policy_wlist(struct omci_ctx *ctx, struct me *prof, u16 svid, u8 version, u8 opt, const u8 *da,
			     struct wlist *w)
{
	bool is309 = prof->class_id == 309;
	const u8 *d = prof->data;
	u8 pver, skip = 0;
	u32 mask = 0, wid = (u32)prof->class_id << 16 | prof->instance;
	bool v6 = da[0] == 0xff, found = false;
	(void)ctx;
	w->pass_unauth = d[is309 ? MOP_D_UNAUTH : EMOP_D_UNAUTH];      /* attribute 15 -> wlist +14 */
	pver = d[MOP_D_VERSION];                                         /* attribute 1 (offset 0 in both classes) */
	if (opt == 0) {
		mask = pver == 2 ? 4u : pver == 3 ? 12u : pver == 16 ? 0x10000u : pver == 17 ? 0x30000u : 0u;
	} else if (opt == 1) {
		if (pver == 2) {
			mask = 0x30004u; skip = version != 2;
		} else if (pver == 3) {
			mask = 0x3000cu; skip = !((u8)(version - 2u) < 2u);
		} else if (pver == 16) {
			mask = 0x1000cu; skip = version != 16;
		} else if (pver == 17) {
			mask = 0x3000cu; skip = !((u8)(version - 16u) < 2u);
		}
	} else {
		return OMCID_MCAST_ERR_INVAL;   /* "unsupported protocol version option" (-14) */
	}
	if (!((1u << (version & 31u)) & mask))
		return 0;                       /* "policy protocol version mismatch": nothing added */
	w->prot_mask |= mask;
	if (is309) {
		const struct omci_mop_inst *in = omci_mcast_mop(prof->instance);
		if (!in || in->nd == 0 || skip)
			goto any;
		for (u32 i = 0; i < in->nd; i++) {
			u8 sa[IP_LEN];
			const struct omci_mop_node *n = &in->d[i];
			int m = v6 ? match_309_v6(n, da, sa) : match_309_v4(n, da, sa);
			if (!m)
				continue;
			if (!found)
				w->vid = n->have[0] ? get_be16(n->part[0] + 4) : 0;
			if (!src_create(&w->src_list, false, NULL, sa, n->have[0] ? get_be32(n->part[0] + 18) : 0, wid))
				return MCC_ERR_MEM;
			found = true;
			if (m & 2)
				break;
		}
		return 0;
	} else {
		const struct omci_emop_inst *in = omci_mcast_emop(prof->instance);
		if (!in || in->nd == 0 || skip)
			goto any;
		for (u32 i = 0; i < in->nd; i++) {
			u8 sa[IP_LEN];
			const struct omci_emop_node *n = &in->d[i];
			int m = v6 ? match_65531_v6(n, da, sa) : match_65531_v4(n, da, sa);
			if (!m)
				continue;
			if (!found)
				w->vid = get_be16(n->part[0] + 4);
			if (!src_create(&w->src_list, false, NULL, sa, get_be32(n->part[0] + 6), wid))
				return MCC_ERR_MEM;
			found = true;
			if (m & 2)
				break;
		}
		return 0;
	}
any:	/* "DACL is empty / skipped, *ANY* match added": one *any* source (ibw 0), vid = the record's svid */
	{
		static const u8 any[IP_LEN];
		if (!src_create(&w->src_list, false, NULL, any, 0, wid))
			return MCC_ERR_MEM;
		w->vid = svid;
	}
	return 0;
}

static int omci_flw_wlist(struct omci_ctx *ctx, struct me *msc, u16 cvid, u16 svid, u8 version, const u8 *da,
			  struct wlist *w)
{
	const struct omci_msc_inst *in = msc_rows(msc);
	int rc;
	if (in && in->n) {
		for (u32 i = 0; i < in->n; i++) {
			const u8 *row = in->pkg[i];
			u16 vid = get_be16(row + 2);
			struct me *prof;
			if (vid != 0xffffu && vid != cvid)
				continue;
			prof = omci_profile(ctx, get_be16(row + 10));
			if (!prof)
				return MCC_NOT_FOUND;
			rc = omci_policy_wlist(ctx, prof, svid, version, 0, da, w);
			if (rc != 0)
				return rc;
		}
	} else {
		struct me *prof = omci_profile(ctx, get_be16(msc->data + MSC_D_MOP));
		if (!prof)
			return MCC_NOT_FOUND;
		rc = omci_policy_wlist(ctx, prof, svid, version, 1, da, w);
		if (rc != 0)
			return rc;
	}
	src_list_clean(&w->src_list);
	return 0;
}

static u32 omci_policy_gmi(const struct me *prof)
{
	bool is309 = prof->class_id == 309;
	const u8 *d = prof->data;
	u32 robust = d[is309 ? MOP_D_ROBUST : EMOP_D_ROBUST];
	u32 qi = get_be32(d + (is309 ? MOP_D_QI : EMOP_D_QI));
	u32 qmrt = get_be32(d + (is309 ? MOP_D_QMRT : EMOP_D_QMRT));
	if (!robust || !qi || !qmrt)
		return 0;
	return robust * qi * 1000u + qmrt * 100u;
}

static int omci_flw_gmi(struct omci_ctx *ctx, const struct flw *f, u32 *gmi)
{
	struct me *msc;
	const struct omci_msc_inst *in;
	int rc;
	*gmi = 0;
	rc = omci_port_me_get(ctx, f->port, 0, &msc);
	if (rc == MCC_NOT_FOUND)
		return 0;
	if (rc != 0)
		return rc;
	in = msc_rows(msc);
	if (in && in->n) {
		for (u32 i = 0; i < in->n && *gmi == 0; i++) {
			struct me *prof;
			if (get_be16(in->pkg[i] + 2) != f->cvid)
				continue;
			prof = omci_profile(ctx, get_be16(in->pkg[i] + 10));
			if (!prof)
				return MCC_NOT_FOUND;
			*gmi = omci_policy_gmi(prof);
		}
		return 0;
	}
	{
		struct me *prof = omci_profile(ctx, get_be16(msc->data + MSC_D_MOP));
		if (!prof)
			return MCC_NOT_FOUND;
		*gmi = omci_policy_gmi(prof);
	}
	return 0;
}

struct cap { u32 str; u64 ibw; };

static int omci_service_cap(struct omci_ctx *ctx, u8 port, u16 cvid, struct cap *c)
{
	struct me *msc;
	const struct omci_msc_inst *in;
	int rc = omci_port_me_get(ctx, port, 0, &msc);
	c->str = 0;
	c->ibw = 0;
	if (rc != 0)
		return rc;
	in = msc_rows(msc);
	for (u32 i = 0; in && i < in->n; i++)
		if (get_be16(in->pkg[i] + 2) == cvid) {
			c->str = get_be16(in->pkg[i] + 4);
			c->ibw = get_be32(in->pkg[i] + 6);
		}
	return 0;
}

static int omci_total_cap(struct omci_ctx *ctx, u8 port, struct cap *c, u8 *enf)
{
	struct me *msc;
	int rc = omci_port_me_get(ctx, port, 0, &msc);
	if (rc != 0)
		return rc;
	c->str = get_be16(msc->data + MSC_D_MAXGRP);
	c->ibw = get_be32(msc->data + MSC_D_MAXBW);
	*enf = msc->data[MSC_D_BWENF];
	return 0;
}

static int omci_rl_get(struct omci_ctx *ctx, u8 port, u8 *type, u32 *rate)
{
	struct me *msc, *prof;
	const struct omci_msc_inst *in;
	int rc = omci_port_me_get(ctx, port, 0, &msc);
	*type = RL_NA;
	*rate = 0;
	if (rc == MCC_NOT_FOUND)
		return 0;
	if (rc != 0)
		return rc;
	in = msc_rows(msc);
	if (in && in->n) {
		*type = RL_SERVICE;
		return 0;
	}
	prof = omci_profile(ctx, get_be16(msc->data + MSC_D_MOP));
	if (!prof)
		return MCC_NOT_FOUND;
	*rate = get_be32(prof->data + MOP_D_US_RATE);   /* attribute 6 at offset 6 in both classes */
	*type = RL_PORT;
	return 0;
}

static int omci_mc_table_match(u16 mgi_id, u16 gem_port, const u8 *da)
{
	const struct omci_mgi_inst *in = omci_mcast_mgi(mgi_id);
	if (ip_is_v6(da)) {
		if (!in || in->n6 == 0)
			return MCC_NO_TABLE;
		for (u32 i = 0; i < in->n6; i++) {
			const u8 *r = in->v6[i];
			if (get_be16(r) == gem_port && memcmp(r + 4, da + 12, 4) <= 0 && memcmp(da + 12, r + 8, 4) <= 0 &&
			    memcmp(r + 12, da, 12) == 0)
				return 0;
		}
	} else {
		if (!in || in->n4 == 0)
			return MCC_NO_TABLE;
		for (u32 i = 0; i < in->n4; i++) {
			const u8 *r = in->v4[i];
			if (get_be16(r) == gem_port && memcmp(r + 4, da, 4) <= 0 && memcmp(da, r + 8, 4) <= 0)
				return 0;
		}
	}
	return MCC_NO_MATCH;
}

static int omci_mc_addr_table_match(struct omci_ctx *ctx, u8 port, u8 version, const u8 *da)
{
	u16 br, bp, mgi[4];
	u32 n = 0;
	int rc;
	if (!omcid_omcc_supports(0x300u) && (u8)(version - 16u) < 2u)
		return MCC_NO_TABLE;
	rc = omci_bridge_info(ctx, port, &br, &bp);
	if (rc != 0)
		return rc;
	for (struct me *m = mib_me_next(ctx->mib, 47, NULL); m; m = mib_me_next(ctx->mib, 47, m)) {
		if (get_be16(m->data) != br || m->data[3] != 6)
			continue;
		if (n >= 4)
			return MCC_ERR_GEN;
		mgi[n++] = m->instance;
	}
	rc = 0;
	while (n--) {
		struct me *bpm = me_get(ctx, 47, mgi[n]), *iw, *ctp;
		if (!bpm || !(iw = me_get(ctx, 281, get_be16(bpm->data + 4))) || !(ctp = me_get(ctx, 268, get_be16(iw->data + MGI_D_CTP))))
			return MCC_NOT_FOUND;
		rc = omci_mc_table_match(iw->instance, get_be16(ctp->data), da);
		if (rc != MCC_NO_MATCH)
			return rc;
	}
	return rc;
}

static void __attribute__((unused)) omci_grp_lost_alarm(struct omci_ctx *ctx, const struct grp *g)
{
	for (const struct ml *le = g->src_link.head.next; le != &g->src_link.head; le = le->next) {
		const struct src *s = ML_ENTRY(le, struct src, grp_le);
		u16 cls = (u16)(s->wlist_id >> 16);
		if (cls == 309 || cls == 65531)
			(void)omcid_alarm_set_by_id(ctx, cls, (u16)s->wlist_id, 0, g->lost != 0);
	}
}

/* ====================================================================================== forwarding ===== */
/* the forwarding source list (8.6.3 mcc_fwd_slist_*: fwd_le collects, prt_le rings sources of equal address on other ports) */
static void fwd_link(struct mlist *l1, struct src *e) { ml_insert(&e->fwd_le, l1->head.prev); l1->num++; }

static void fwd_intersect(struct mlist *l1, const struct mlist *l2)
{
	struct ml *le, *nle;
	bool any = false;
	if (l2->num == 0)
		return;
	if (l1->num == 0) {
		for (struct ml *s = l2->head.next; s != &l2->head; s = s->next)
			fwd_link(l1, ML_ENTRY(s, struct src, grp_le));
		return;
	}
	if (l2->num == 1)
		any = ip_is_any(ML_ENTRY(l2->head.next, struct src, grp_le)->sa);
	for (le = l1->head.next, nle = le->next; le != &l1->head; le = nle, nle = le->next) {
		struct src *e1 = ML_ENTRY(le, struct src, fwd_le);
		bool hit = false;
		for (struct ml *s = l2->head.next; s != &l2->head && !hit; s = s->next) {
			struct src *e2 = ML_ENTRY(s, struct src, grp_le);
			if (memcmp(e1->sa, e2->sa, IP_LEN) == 0) {
				hit = true;
				ml_insert(&e2->prt_le, e1->prt_le.prev);
			}
		}
		if (!hit)
			ml_remove(l1, le);
	}
	if (any && l1->num == 0)
		fwd_link(l1, ML_ENTRY(l2->head.next, struct src, grp_le));
}

static void fwd_subtract(struct mlist *l1, const struct mlist *l2)
{
	struct ml *le, *nle;
	if (l1->num == 0 || l2->num == 0)
		return;
	for (le = l1->head.next, nle = le->next; le != &l1->head; le = nle, nle = le->next) {
		const u8 *sa = ML_ENTRY(le, struct src, fwd_le)->sa;
		for (struct ml *s = l2->head.next; s != &l2->head; s = s->next)
			if (memcmp(sa, ML_ENTRY(s, struct src, grp_le)->sa, IP_LEN) == 0) {
				ml_remove(l1, le);
				break;
			}
	}
}

static void fwd_unite(struct mlist *l1, const struct mlist *l2)
{
	if (l2->num == 0)
		return;
	if (l1->num == 0) {
		for (struct ml *s = l2->head.next; s != &l2->head; s = s->next)
			fwd_link(l1, ML_ENTRY(s, struct src, grp_le));
		return;
	}
	for (struct ml *s = l2->head.next; s != &l2->head; s = s->next) {
		struct src *e2 = ML_ENTRY(s, struct src, grp_le);
		bool add = true;
		for (struct ml *le = l1->head.next; le != &l1->head; le = le->next) {
			struct src *e1 = ML_ENTRY(le, struct src, fwd_le);
			if (memcmp(e1->sa, e2->sa, IP_LEN) == 0) {
				ml_insert(&e1->prt_le, e2->prt_le.prev);
				add = false;
				break;
			}
		}
		if (add)
			fwd_link(l1, e2);
	}
}

static void fwd_clear(struct mlist *l)
{
	while (l->head.next != &l->head) {
		struct src *e = ML_ENTRY(l->head.next, struct src, fwd_le);
		ml_detach(&e->fwd_le);
		ml_detach(&e->prt_le);
	}
	l->num = 0;
}

static int fwd_refresh(struct omci_ctx *ctx, u8 lan_port, u8 fid, const u8 *da)
{
	struct grp *g[OMCID_MCC_PORTS];
	struct mlist fsl;
	u16 br_ref, bp;
	u8 port_map = 0, mode = FM_NA;
	u32 bidx;
	int rc = omci_bridge_info(ctx, lan_port, &br_ref, &bp);
	if (rc != 0)
		return rc;
	ml_init(&fsl);
	for (u8 p = 0; p < OMCID_MCC_PORTS; p++) {
		u16 br;
		struct flw *f;
		g[p] = NULL;
		if (omci_bridge_info(ctx, p, &br, &bp) != 0 || br != br_ref)
			continue;
		f = flw_find(&mcc.port[p].flw_list, fid);
		if (!f || !(g[p] = grp_find(&f->grp_list, da)))
			continue;
		port_map |= (u8)(1u << p);
		if (g[p]->fmode == FM_INCLUDE)
			mode = FM_INCLUDE;
		if (g[p]->fmode == FM_EXCLUDE)
			mode = FM_EXCLUDE;
	}
	if (mode == FM_EXCLUDE) {
		for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
			if (g[p] && g[p]->fmode == FM_EXCLUDE)
				fwd_intersect(&fsl, &g[p]->src_link);
		for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
			if (g[p] && g[p]->fmode == FM_INCLUDE)
				fwd_subtract(&fsl, &g[p]->src_link);
	} else if (mode == FM_INCLUDE) {
		for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
			if (g[p])
				fwd_unite(&fsl, &g[p]->src_link);
	} else {
		return dev_port_ctrl(ctx, MC_DIR_REMOVE, false, lan_port, fid, da);
	}
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, br_ref, &bidx) != OMCI_API_SUCCESS) {
		fwd_clear(&fsl);
		return MCC_ERR_GEN;
	}
	rc = dev_fwd_update(ctx, fid, mode == FM_INCLUDE, bidx, port_map, da, &fsl);
	fwd_clear(&fsl);
	return rc;
}

/* ===================================================================================== capacities ===== */
static void port_service_cap(u8 port, u16 cvid, struct cap *c)   /* 8.6.3 shape: the linked sources of the client VID */
{
	c->str = 0;
	c->ibw = 0;
	for (struct ml *fl = mcc.port[port].flw_list.head.next; fl != &mcc.port[port].flw_list.head; fl = fl->next) {
		struct flw *f = ML_ENTRY(fl, struct flw, le);
		if (cvid != 0xffffu && f->cvid != cvid)
			continue;
		for (struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next) {
			struct grp *g = ML_ENTRY(gl, struct grp, le);
			for (struct ml *sl = g->src_link.head.next; sl != &g->src_link.head; sl = sl->next) {
				struct src *s = ML_ENTRY(sl, struct src, grp_le);
				c->str++;
				c->ibw += s->ibw;
				if (s->ibw_any)
					break;
			}
		}
	}
}

static u32 port_ibw_max(u8 port)
{
	u32 max = 0;
	for (struct ml *fl = mcc.port[port].flw_list.head.next; fl != &mcc.port[port].flw_list.head; fl = fl->next) {
		struct flw *f = ML_ENTRY(fl, struct flw, le);
		for (struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next) {
			struct grp *g = ML_ENTRY(gl, struct grp, le);
			for (struct ml *sl = g->src_link.head.next; sl != &g->src_link.head; sl = sl->next) {
				struct src *s = ML_ENTRY(sl, struct src, grp_le);
				if (s->ibw > max)
					max = s->ibw;
				if (s->ibw_any)
					break;
			}
		}
	}
	return max;
}

/* ======================================================================================= records ===== */
static int rec_wlist_apply(struct mlist *wl, struct rec *r)
{
	static const u8 any[IP_LEN];
	struct src *a;
	if (r->src_list.num == 0 || wl->num == 0)
		return 0;
	a = src_find(wl, any);
	if (a) {
		for (struct ml *le = r->src_list.head.next; le != &r->src_list.head; le = le->next) {
			struct src *e = ML_ENTRY(le, struct src, src_le);
			e->ibw_any = 1;
			e->ibw = a->ibw;
			e->wlist_id = a->wlist_id;
		}
		return 0;
	}
	if (r->fmode == FM_EXCLUDE) {
		r->fmode = FM_INCLUDE;
		src_list_subtract(wl, &r->src_list);
		src_list_delete(&r->src_list);
		return src_list_copy(&r->src_list, wl);
	}
	{
		struct ml *le, *nle;
		for (le = r->src_list.head.next, nle = le->next; le != &r->src_list.head; le = nle, nle = le->next) {
			struct src *e = ML_ENTRY(le, struct src, src_le);
			struct src *w = src_find(wl, e->sa);
			if (w) {
				e->ibw = w->ibw;
				e->wlist_id = w->wlist_id;
			} else {
				src_delete(&r->src_list, e);
			}
		}
	}
	return 0;
}

static int rec_restrict(struct omci_ctx *ctx, struct wlist *w, struct rec *r)
{
	struct cap max, cur, incr = { 0, 0 };
	struct flw *f;
	struct grp *g = NULL;
	u8 fmode = FM_INCLUDE, action, enf = 0, bw_exc = 0;
	int rc;
	if (!(w->prot_mask & (1u << (r->version & 31u)))) {
		r->discard = 1;
		return 0;
	}
	if (r->fmode == FM_INCLUDE && r->src_list.num == 0)
		return 0;                     /* a leave: nothing to restrict */
	if (w->src_list.num == 0) {
		r->unauth = 1;
		return 0;
	}
	rc = rec_wlist_apply(&w->src_list, r);
	if (rc != 0)
		return rc;
	if (r->src_list.num == 0) {
		r->unauth = 1;
		return 0;
	}
	f = flw_find(&mcc.port[r->flw.port].flw_list, r->flw.id);
	if (f && (g = grp_find(&f->grp_list, r->da)) != NULL)
		fmode = g->fmode;
	action = src_action(fmode, r->smode);
	if (action == SA_REM || action == SA_NA)
		return 0;
	for (struct ml *le = r->src_list.head.next; le != &r->src_list.head; le = le->next) {
		struct src *e = ML_ENTRY(le, struct src, src_le);
		if (e->ibw_any) {
			if (!g) {
				incr.str = 1;
				incr.ibw = e->ibw;
			}
			break;
		}
		if (g && slink_find(&g->src_link, e->sa))
			continue;
		incr.str++;
		incr.ibw += e->ibw;
	}
	mcc.port[r->flw.port].join++;
	if (incr.str == 0)
		return 0;
	rc = omci_total_cap(ctx, r->flw.port, &max, &enf);   /* ibw_enf first (8.6.3 order), same ME */
	if (rc != 0)
		return rc;
	rc = omci_service_cap(ctx, r->flw.port, r->flw.cvid, &max);
	if (rc != 0)
		return rc;
	port_service_cap(r->flw.port, r->flw.cvid, &cur);
	cur.str += incr.str;
	cur.ibw += incr.ibw;
	if (max.str && cur.str > max.str)
		r->discard = 1;
	if (max.ibw && cur.ibw > max.ibw) {
		if (enf)
			r->discard = 1;
		bw_exc = 1;
	}
	rc = omci_total_cap(ctx, r->flw.port, &max, &enf);
	if (rc != 0)
		return rc;
	port_service_cap(r->flw.port, 0xffffu, &cur);
	cur.str += incr.str;
	cur.ibw += incr.ibw;
	if (max.str && cur.str > max.str)
		r->discard = 1;
	if (max.ibw && cur.ibw > max.ibw) {
		if (enf)
			r->discard = 1;
		bw_exc = 1;
	}
	if (bw_exc)
		mcc.port[r->flw.port].exce++;
	return 0;
}

static int rec_process(struct omci_ctx *ctx, struct rec *r)
{
	u16 svid;
	struct me *msc = NULL;
	struct port *pt;
	struct flw *f;
	struct grp *g;
	struct clt *c;
	int rc;
	if (mcc.vlan_mode == OMCI_MCC_VLAN_UNAWARE)
		svid = 0;
	else if (mcc.vlan_mode == OMCI_MCC_VLAN_AWARE)
		svid = r->flw.svid;
	else
		return MCC_ERR_GEN;
	MCC_STEP(OMCI_MCC_STEP_SUBSCRIBER);
	rc = omci_port_me_get(ctx, r->flw.port, r->version, &msc);
	if (rc == MCC_NOT_FOUND) {
		MCC_STEP(OMCI_MCC_STEP_BRIDGE);
		rc = dev_fid_get(ctx, svid, &r->flw.id);
		if (rc != 0)
			return rc;
	} else if (rc != 0) {
		return rc;
	} else {
		struct wlist w;
		memset(&w, 0, sizeof w);
		ml_init(&w.src_list);
		MCC_STEP(OMCI_MCC_STEP_LIST);
		rc = omci_flw_wlist(ctx, msc, r->flw.cvid, r->flw.svid, r->version, r->da, &w);
		if (rc != 0) {
			src_list_delete(&w.src_list);
			return rc;
		}
		if (mcc.vlan_mode == OMCI_MCC_VLAN_AWARE)
			svid = w.vid == OMCID_MCC_VLAN_UNAWARE_SVID ? 0 : w.vid;
		MCC_STEP(OMCI_MCC_STEP_BRIDGE);
		rc = dev_fid_get(ctx, svid, &r->flw.id);
		if (rc == 0) {
			MCC_STEP(OMCI_MCC_STEP_LIST);
			rc = rec_restrict(ctx, &w, r);
		}
		src_list_delete(&w.src_list);
		if (rc != 0)
			return rc;
		r->pass_unauth = w.pass_unauth;
		if (r->discard)
			return 0;
		if (r->unauth && !omcid_iop_isset(ctx, 0x01u))
			return 0;
	}
	MCC_STEP(OMCI_MCC_STEP_TABLE);
	rc = omci_mc_addr_table_match(ctx, r->flw.port, r->version, r->da);
	if (rc == MCC_NO_MATCH) {
		g_mcc_st.outside_table++;
		return 0;
	}
	if (rc != 0 && rc != MCC_NO_TABLE)
		return rc;
	MCC_STEP(OMCI_MCC_STEP_MEMORY);
	pt = &mcc.port[r->flw.port];
	f = flw_find(&pt->flw_list, r->flw.id);
	if (!f && !(f = flw_create(&pt->flw_list, r->flw.id, r->flw.port, r->flw.cvid, r->flw.svid)))
		return MCC_ERR_MEM;
	g = grp_find(&f->grp_list, r->da);
	if (!g && !(g = grp_create(&f->grp_list, f, false, r->da, r->flw.svid)))
		return MCC_ERR_MEM;
	c = clt_find(&g->clt_list, r->ca);
	if (!c && !(c = clt_create(&g->clt_list, g, false, r->ca)))
		return MCC_ERR_MEM;
	if (r->fmode != FM_NA)
		c->fmode = r->fmode;
	if (r->smode != SM_NA)
		c->smode = r->smode;
	g->report_ms = omci_mcc_now_ms();
	mcc_changed();
	MCC_STEP(OMCI_MCC_STEP_FORWARD);
	rc = clt_refresh(&r->src_list, &g->clt_list, c);
	if (rc != 0)
		return rc;
	grp_refresh(f, g);
	if (f->grp_list.num == 0)
		flw_delete(&pt->flw_list, f);
	return fwd_refresh(ctx, r->flw.port, r->flw.id, r->da);
}

/* =============================================================================== the packet layer ===== */
static struct {
	u8 d[OMCID_MCC_PKT_MAX + 64];   /* zero-padded: every fixed-offset read stays inside */
	u32 len;
	bool drop;
	const u8 *eth;
	u32 tags;
	u8 ip4[20], ip6[40];
	bool is4, is6;
	const u8 *igmp, *mld;
	u32 plen;                         /* the IGMP / MLD message length */
	int type;
	u8 why;                           /* why a report was dropped — PK_WHY_* (the stats) */
} pk;
enum { PK_WHY_NONE = 0, PK_WHY_RATE, PK_WHY_REFUSED };

enum { PT_IGMP_QUERY, PT_IGMP_V1, PT_IGMP_V2, PT_IGMP_LEAVE, PT_IGMP_V3, PT_MLD_QUERY, PT_MLD_V1, PT_MLD_DONE, PT_MLD_V2 };

static const u8 *msg(void) { return pk.igmp ? pk.igmp : pk.mld; }

static u32 p_version(void)
{
	const u8 *m = msg();
	u8 t = m[0];
	if (pk.igmp) {
		if (t >= 24)
			return t == 34 ? 3u : 0u;
		if (t >= 22)
			return 2;
		if (t == 17) {
			u32 ihl4 = (pk.ip4[0] & 15u) * 4u, tot = get_be16(pk.ip4 + 2);
			if (!(ihl4 < tot))
				return 0;
			return (tot - ihl4) < 9u ? 2u : 3u;
		}
		return t == 18 ? 1u : 0u;
	}
	if (t >= 133)
		return t == 143 ? 5u : 0u;
	if (t >= 131)
		return 4;
	if (t == 130)
		return pk.plen < 28u ? 4u : 5u;
	return 0;
}

static bool p_accept(void)
{
	bool up = !(pk.d[3] & 0xc0u);
	u8 t = msg()[0];
	if (pk.igmp) {
		if (t == 17)
			return !up;
		return (t == 22 || t == 23 || t == 34) && up;
	}
	if (t == 130)
		return !up;
	return (t == 131 || t == 132 || t == 143) && up;
}

static int p_type(void)
{
	/* the message type byte = ops +8 */
	switch (msg()[0]) {
	case 0x11: return PT_IGMP_QUERY;
	case 0x12: return PT_IGMP_V1;
	case 0x16: return PT_IGMP_V2;
	case 0x17: return PT_IGMP_LEAVE;
	case 0x22: return PT_IGMP_V3;
	case 130:  return PT_MLD_QUERY;
	case 131:  return PT_MLD_V1;
	case 132:  return PT_MLD_DONE;
	case 143:  return PT_MLD_V2;
	default:   return -1;
	}
}

static void p_ga(u8 *out)
{
	memset(out, 0, IP_LEN);
	if (pk.igmp)
		memcpy(out, pk.igmp + 4, 4);
	else
		memcpy(out, pk.mld + 8, 16);
}

static u32 p_rec_num(void)
{
	const u8 *m = msg();
	if (pk.igmp)
		return m[0] < 22 ? 0u : m[0] < 24 ? 1u : m[0] == 34 ? get_be16(m + 6) : 0u;
	return m[0] < 131 ? 0u : m[0] < 133 ? 1u : m[0] == 143 ? get_be16(m + 6) : 0u;
}

static const u8 *p_rec(u32 idx)
{
	const u8 *m = msg();
	u32 n = p_rec_num(), off = 8;    /* offsets from the message start, held to plen (no pointer leaves the buffer) */
	if (idx >= n || p_version() != (pk.igmp ? 3u : 5u) || off >= pk.plen)
		return NULL;
	for (u32 i = 0;; i++) {
		u32 aux = m[off + 1], ns = get_be16(m + off + 2);
		u32 rl = pk.igmp ? (aux + ns + 2u) * 4u : (aux + 5u + 4u * ns) * 4u;
		if (i == idx)
			return off + rl > pk.plen ? NULL : m + off;
		off += rl;
		if (!(off < pk.plen))
			return NULL;
	}
}

static u32 p_rec_snum(const u8 *r) { return r ? get_be16(r + 2) : 0u; }   /* ops +20 (no record 0) */

static u32 p_rec_type(const u8 *r)
{
	u32 v = p_version();
	u8 t = msg()[0];
	if (pk.igmp) {
		if (v == 3)
			return r ? r[0] : 0u;
		if (v == 2)
			return t == 22 ? 4u : t == 23 ? 3u : 0u;
		return 0;
	}
	if (v == 4)
		return t == 131 ? 4u : t == 132 ? 3u : 0u;
	if (v == 5)
		return r ? r[0] : 0u;
	return 0;
}

static int p_rec_ga(u32 idx, u8 *out)
{
	u32 v = p_version();
	if (v == 3 || v == 5) {
		const u8 *r = p_rec(idx);
		if (!r)
			return MCC_ERR_GEN;
		memset(out, 0, IP_LEN);
		memcpy(out, r + 4, pk.igmp ? 4u : 16u);   /* ops +32: record + 4 */
		return 0;
	}
	if (v == 2 || v == 4) {
		p_ga(out);
		return 0;
	}
	return MCC_ERR_GEN;
}

static int p_rec_sa(u32 idx, u32 s, u8 *out)
{
	u32 v = p_version();
	const u8 *r;
	if (v != 3 && v != 5)
		return MCC_ERR_GEN;
	r = p_rec(idx);
	if (!r || s >= p_rec_snum(r))
		return MCC_ERR_GEN;
	memset(out, 0, IP_LEN);
	if (pk.igmp)   /* ops +36 (IGMP: record + (s + 1) x 4 + 4 / MLD: record + (s + 1) x 16 + 4) */
		memcpy(out, r + 8 + 4u * s, 4);
	else
		memcpy(out, r + 20 + 16u * s, 16);
	return 0;
}

static void p_da(u8 *out)
{
	memset(out, 0, IP_LEN);
	if (pk.is4)
		memcpy(out, pk.ip4 + 16, 4);
	else
		memcpy(out, pk.ip6 + 24, 16);
}

static void p_ca(u8 *out)
{
	memset(out, 0, IP_LEN);
	if (pk.igmp)
		memcpy(out, pk.ip4 + 12, 4);
	else
		memcpy(out, pk.ip6 + 8, 16);
}

static u16 p_svid(void) { return pk.tags ? (u16)(get_be16(pk.eth + 14) & 0xfffu) : 0u; }
static u8 p_port(void) { return (u8)(pk.d[1] >> 6); }
static struct { bool on; u8 port; u16 from, to; } tv_cvid;   /* omci_mcc_tv_cvid_set */
static struct { bool on; u8 port; } tv_block;                /* omci_mcc_tv_block_set */
void omci_mcc_tv_cvid_set(bool on, u8 port, u16 from, u16 to)
{
	tv_cvid.on = on;
	tv_cvid.port = port;
	tv_cvid.from = from;
	tv_cvid.to = to;
}
static u16 p_cvid(void)
{
	u16 v = (pk.d[4] & 0x80u) ? (u16)((pk.d[4] & 15u) << 8 | pk.d[5]) : 4096u;
	return tv_cvid.on && v == tv_cvid.from && p_port() == tv_cvid.port ? tv_cvid.to : v;
}

static u32 p_mrt(void)
{
	if (pk.igmp) {
		u32 c = pk.igmp[1];
		if (c == 0)
			return 10000;
		if (c < 128)
			return c * 100u;
		return (((c & 15u) | 16u) << (((c >> 4) & 7u) + 3u)) * 100u;
	}
	{
		u32 c = get_be16(pk.mld + 4);
		if (c == 0)
			return 10000;
		if (c < 0x8000u)
			return c;
		return ((c & 0xfffu) | 0x1000u) << (((c >> 12) & 7u) + 3u);
	}
}

static u32 p_gmi(void)
{
	u32 v = p_version(), mrt = p_mrt();
	if (v == 2 || v == 4)
		return 2u * 125000u + mrt;
	if (v == 3 || v == 5) {
		const u8 *m = msg();
		u32 qrv = (pk.igmp ? m[8] : m[24]) & 7u, qqic = pk.igmp ? m[9] : m[25], qi;
		if (qrv == 0)
			qrv = 2;
		if (qqic == 0)
			qi = 125000u;
		else if (qqic < 128)
			qi = qqic * 1000u;
		else
			qi = (((qqic & 15u) | 16u) << (((qqic >> 4) & 7u) + 3u)) * 1000u;
		return qrv * qi + mrt;
	}
	return mrt;
}

#define PK_BAD(why) ((int)(why) + 1)
static int pkt_parse(const u8 *frame, u32 len)
{
	const u8 *l3, *end;
	u32 hl, et_off, et;
	memset(&pk, 0, sizeof pk);
	if (len > OMCID_MCC_PKT_MAX)
		len = OMCID_MCC_PKT_MAX;
	memcpy(pk.d, frame, len);
	pk.len = len;
	end = pk.d + len;
	if ((pk.d[3] & 31u) != OMCID_MCC_EXC_INDEX)
		return PK_BAD(OMCI_MCC_BAD_EXCEPTION);   /* "MCC got unexpected exception with idx=%u" */
	hl = (pk.d[3] & 0x20u) ? 8u : 4u;
	pk.eth = pk.d + hl;
	et_off = pk.d[7];
	if (et_off != 12 && et_off != 16 && et_off != 20 && et_off != 24)
		return PK_BAD(OMCI_MCC_BAD_TAGGING);     /* "got unsupported tagging with ethtype offset %hhu" */
	pk.tags = (et_off - 12u) / 4u;
	et = get_be16(pk.eth + et_off);
	l3 = pk.eth + et_off + 2;
	if (et == 0x8864) {                          /* PPPoE session: IPv4 (0x21) / IPv6 (0x57) only */
		u32 proto = get_be16(l3 + 6);
		if (proto != 0x21 && proto != 0x57)
			return PK_BAD(OMCI_MCC_BAD_TAGGING);
		l3 += 8;
	}
	if ((l3[0] & 0xf0u) == 0x40) {
		u32 ihl4 = (l3[0] & 15u) * 4u, sum = 0, tot;
		if (ihl4 < 20u)
			return PK_BAD(OMCI_MCC_BAD_SHORT);
		memcpy(pk.ip4, l3, 20);
		pk.is4 = true;
		for (u32 i = 0; i + 1 < ihl4; i += 2)
			sum += get_be16(l3 + i);
		while (sum >> 16)
			sum = (sum & 0xffffu) + (sum >> 16);
		if (sum != 0xffffu)
			return PK_BAD(OMCI_MCC_BAD_CHECKSUM);    /* "IPv4 wrong checksum, packet will be dropped" */
		if (pk.ip4[9] != 2)
			return PK_BAD(OMCI_MCC_BAD_NOT_IGMP);    /* "unsupported IP proto %u" */
		if (l3 + ihl4 >= end)
			return PK_BAD(OMCI_MCC_BAD_SHORT);
		pk.igmp = l3 + ihl4;
		tot = get_be16(pk.ip4 + 2);
		pk.plen = tot > ihl4 ? tot - ihl4 : 0;
		if (pk.plen > (u32)(end - pk.igmp))
			pk.plen = (u32)(end - pk.igmp);
	} else if ((l3[0] & 0xf0u) == 0x60) {
		u32 off = (u32)(l3 - pk.d) + 40u, plen, nh, mo = 0;   /* offsets into pk.d (it is OMCID_MCC_PKT_MAX + 64 long) */
		memcpy(pk.ip6, l3, 40);
		pk.is6 = true;
		plen = get_be16(pk.ip6 + 4);
		nh = pk.ip6[6];
		if (nh == 0) {                           /* hop-by-hop: a router alert 0 (MLD) points at the next header */
			u32 xl = ((u32)pk.d[off + 1] + 1u) * 8u;
			if (off + xl > len || xl > plen)
				return PK_BAD(OMCI_MCC_BAD_SHORT);   /* the header runs past the frame or the IPv6 payload */
			plen -= xl;
			if (get_be32(pk.d + off + 2) == 0x05020000u && pk.d[off] == 58) {
				mo = off + xl;
			} else {
				nh = pk.d[off];
				off += xl;
			}
		}
		while (!mo && off < 40u + 114u) {        /* stock's bound: the header walk ends 154 B into the frame */
			if (nh == 43 || nh == 60) {
				u32 xl = ((u32)pk.d[off + 1] + 1u) * 8u;
				if (off + xl > len || xl > plen)
					return PK_BAD(OMCI_MCC_BAD_SHORT);   /* the header runs past the frame or the IPv6 payload */
				nh = pk.d[off];
				plen -= xl;
				off += xl;
			} else if (nh == 58) {
				mo = off;
			} else {
				break;                           /* "unsupported next_hdr %u" */
			}
		}
		if (mo) {
			if (mo >= len)
				return PK_BAD(OMCI_MCC_BAD_SHORT);
			pk.mld = pk.d + mo;
			pk.plen = plen > len - mo ? len - mo : plen;
		}
	} else {
		return PK_BAD(OMCI_MCC_BAD_NOT_IGMP);    /* "unsupported IP version %u" */
	}
	if (!pk.igmp && !pk.mld)
		return PK_BAD(OMCI_MCC_BAD_NOT_IGMP);    /* "IGMP or MLD packet not found" */
	pk.type = p_type();
	if (pk.type < 0) {
		g_mcc_st.has_last_type = true;
		g_mcc_st.last_type = msg()[0];
		return PK_BAD(OMCI_MCC_BAD_TYPE);        /* "packet info update failed" */
	}
	/* a message cut short: IGMP and the MLDv2 report have 8 bytes before anything optional, every other MLD message 24 (its
	 * group the last 16) — the group would be read from past the message */
	if (pk.plen < (pk.igmp || pk.type == PT_MLD_V2 ? 8u : 24u))
		return PK_BAD(OMCI_MCC_BAD_SHORT);
	if (!p_accept())
		return PK_BAD(OMCI_MCC_BAD_DIRECTION);   /* "packet is not supported and will be dropped" */
	return 0;
}

static int fwd_dest_update(struct omci_ctx *ctx)
{
	u8 fid, da[IP_LEN];
	int rc;
	if ((1u << pk.type) & 476u) {                /* types 2,3,4,6,7,8: rep_update */
		p_da(da);
		rc = dev_fid_get(ctx, p_svid(), &fid);
		if (rc != 0)
			return rc;
		return dev_port_ctrl(ctx, MC_DIR_US, true, p_port(), fid, da);
	}
	if ((1u << pk.type) & 33u) {                 /* types 0,5: qry_update, the general query only */
		u8 ga[IP_LEN];
		p_ga(ga);
		if (!ip_is_any(ga))
			return 0;
		p_da(da);
		for (u8 p = 0; p < OMCID_MCC_PORTS; p++) {
			rc = dev_fid_get(ctx, p_svid(), &fid);
			if (rc != 0)
				return rc;
			rc = dev_port_ctrl(ctx, MC_DIR_DS, true, p, fid, da);
			if (rc != 0)
				return rc;
		}
	}
	return 0;
}

static int qry_process(struct omci_ctx *ctx)
{
	u8 ga[IP_LEN];
	bool general;
	u64 now = omci_mcc_now_ms();
	int rc = fwd_dest_update(ctx);
	if (rc != 0)
		return rc;
	p_ga(ga);
	general = ip_is_any(ga);
	for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
		for (struct ml *fl = mcc.port[p].flw_list.head.next; fl != &mcc.port[p].flw_list.head; fl = fl->next) {
			struct flw *f = ML_ENTRY(fl, struct flw, le);
			u32 gmi;
			if (f->grp_list.num == 0)
				continue;
			rc = omci_flw_gmi(ctx, f, &gmi);
			if (rc != 0)
				return rc;
			for (struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next) {
				struct grp *g = ML_ENTRY(gl, struct grp, le);
				if (!general && memcmp(g->da, ga, IP_LEN) != 0)
					continue;
				if (g->age_armed)
					continue;
				if (gmi == 0)
					gmi = p_gmi();
				if (gmi == 0)
					return MCC_ERR_GEN;
				g->age_armed = true;
				g->age_due = now + gmi;
			}
		}
	return 0;
}

static int rec_get(u32 idx, struct rec *r)
{
	u32 sn, rt;
	const u8 *pr;
	src_list_delete(&r->src_list);
	r->discard = r->unauth = r->pass_unauth = 0;
	switch (pk.type) {
	case PT_IGMP_V2: case PT_IGMP_LEAVE: r->version = V_IGMP2; break;
	case PT_IGMP_V3: r->version = V_IGMP3; break;
	case PT_MLD_V1: case PT_MLD_DONE: r->version = V_MLD1; break;
	case PT_MLD_V2: r->version = V_MLD2; break;
	default: r->version = V_NA; break;
	}
	r->flw.port = p_port();
	r->flw.cvid = p_cvid();
	r->flw.svid = p_svid();
	r->flw.id = 0;
	if (p_rec_ga(idx, r->da) != 0)
		return MCC_ERR_GEN;
	p_ca(r->ca);
	pr = p_rec(idx);
	sn = p_rec_snum(pr);
	rt = p_rec_type(pr);
	r->fmode = FM_NA;
	r->smode = SM_NA;
	if (rt == 1 || rt == 3)
		r->fmode = FM_INCLUDE;
	else if (rt == 2 || rt == 4)
		r->fmode = FM_EXCLUDE;
	else if (rt == 5 && sn)
		r->smode = SM_ALLOW;
	else if (rt == 6 && sn)
		r->smode = SM_BLOCK;
	else
		return MCC_ERR_GEN;
	if (r->fmode == FM_EXCLUDE && sn == 0) {
		static const u8 any[IP_LEN];
		if (!src_create(&r->src_list, false, NULL, any, 0, 0))
			return MCC_ERR_MEM;
	}
	for (u32 s = 0; s < sn; s++) {
		u8 sa[IP_LEN];
		if (p_rec_sa(idx, s, sa) != 0)
			return MCC_ERR_GEN;
		if (src_find(&r->src_list, sa))
			continue;
		if (!src_create(&r->src_list, false, NULL, sa, 0, 0))
			return MCC_ERR_MEM;
	}
	return 0;
}

static int rep_process(struct omci_ctx *ctx)
{
	struct port *pt = &mcc.port[p_port()];
	u16 cvid = p_cvid(), key;
	struct rl *e = NULL;
	u32 n, discard = 0, unauth = 0;
	u8 pass = 0;
	u64 now = omci_mcc_now_ms();
	int rc;
	if (pt->rl_type != RL_NA) {
		key = pt->rl_type == RL_PORT ? 0xffffu : cvid;
		for (struct ml *le = pt->rl_list.head.next; le != &pt->rl_list.head && !e; le = le->next)
			if (ML_ENTRY(le, struct rl, le)->cvid == key)
				e = ML_ENTRY(le, struct rl, le);
	}
	if (!e) {
		u8 type;
		u32 rate;
		MCC_STEP(OMCI_MCC_STEP_SUBSCRIBER);
		rc = omci_rl_get(ctx, p_port(), &type, &rate);
		if (rc != 0)
			return rc;
		if (type != RL_NA) {
			pt->rl_type = type;
			e = omcid_pool_take(&rl_pool, NULL);   /* the static part, then a chunk under the floor */
			if (!e) {
				MCC_STEP(OMCI_MCC_STEP_MEMORY);
				return MCC_ERR_MEM;
			}
			memset(e, 0, sizeof *e);
			e->used = true;
			e->cvid = type == RL_PORT ? 0xffffu : cvid;
			e->rate = rate;
			e->ref_ms = now;
			ml_self(&e->le);
			ml_add_tail(&pt->rl_list, &e->le);
		}
	}
	if (e && e->rate) {
		e->msg_cnt++;
		if (now - e->ref_ms > 1000u) {
			e->msg_cnt = 0;
			e->ref_ms = now;
		}
		if (e->msg_cnt > e->rate) {
			pk.drop = true;
			pk.why = PK_WHY_RATE;
		}
	}
	if (pk.drop)
		return 0;
	n = p_rec_num();
	for (u32 i = 0; i < n; i++) {
		rc = rec_get(i, &mcc.rec);
		if (rc == 0 && mcc.rec.fmode == FM_INCLUDE && mcc.rec.src_list.num == 0)
			g_mcc_st.leaves++;   /* an INCLUDE {} record — IGMPv2 Leave, MLDv1 Done, a v3 TO_IN {} */
		if (rc == 0)
			rc = rec_process(ctx, &mcc.rec);
		if (rc != 0)
			return rc;
		discard += mcc.rec.discard;
		unauth += mcc.rec.unauth;
		if (mcc.rec.pass_unauth)
			pass = 1;
	}
	if (unauth == n && !omcid_iop_isset(ctx, 0x01u) && !pass)
		pk.drop = true;
	if (discard == n)
		pk.drop = true;
	if (pk.drop)
		pk.why = PK_WHY_REFUSED;
	if (!pk.drop) {
		MCC_STEP(OMCI_MCC_STEP_FORWARD);
		return fwd_dest_update(ctx);
	}
	return 0;
}

/* a query's VLAN counted */
static void qvid_count(u16 vid)
{
	for (u8 i = 0; i < g_mcc_st.nqvid; i++)
		if (g_mcc_st.qvid[i].vid == vid) {
			g_mcc_st.qvid[i].n++;
			return;
		}
	if (g_mcc_st.nqvid < OMCI_MCC_QVIDS) {
		g_mcc_st.qvid[g_mcc_st.nqvid].vid = vid;
		g_mcc_st.qvid[g_mcc_st.nqvid++].n = 1;
	} else {
		g_mcc_st.qvid_other++;
	}
}

int omci_mcc_rx(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	u32 fseq = omci_api_issue_failed(NULL);   /* did a driver request fail in this frame? */
	int rc;
	if (!mcc.inited || !frame)
		return 0;
	if ((rc = pkt_parse(frame, len)) != 0) {
		g_mcc_st.malformed++;
		if (rc > 0 && rc <= (int)OMCI_MCC_BAD_N)
			g_mcc_st.why[rc - 1]++;           /* by its reason */
		return 0;                                 /* "packet receive failed": not re-injected */
	}
	if ((1u << pk.type) & 476u) {
		g_mcc_st.reports++;
		if (tv_block.on && p_port() == tv_block.port) {
			pk.drop = true;                   /* the owner turned the TV off (omci_mcc_tv_block_set) */
			pk.why = PK_WHY_REFUSED;
			rc = 0;
		} else {
			MCC_STEP(OMCI_MCC_STEP_SUBSCRIBER);
			rc = rep_process(ctx);
		}
	} else if ((1u << pk.type) & 33u) {
		g_mcc_st.queries++;
		qvid_count(p_svid());
		MCC_STEP(OMCI_MCC_STEP_QUERY);
		rc = qry_process(ctx);
	} else {
		pk.drop = true; rc = 0;                   /* IGMPv1: "drop as deprecated" (blocked by validate already) */
	}
	if (rc != 0) {
		g_mcc_st.failed++;
		g_mcc_st.failed_why[g_mcc_step < OMCI_MCC_STEP_N ? g_mcc_step : OMCI_MCC_STEP_SUBSCRIBER]++;
		g_mcc_st.has_failed_last = true;
		g_mcc_st.failed_last_step = g_mcc_step < OMCI_MCC_STEP_N ? g_mcc_step : (u8)OMCI_MCC_STEP_SUBSCRIBER;
		g_mcc_st.failed_last_has_req = omci_api_issue_failed(&g_mcc_st.failed_last_req) != fseq;
		g_mcc_st.failed_last_rc = rc;
		g_mcc_st.failed_last_at_s = (u32)(omci_mcc_now_ms() / 1000u);
		return 0;                                 /* "packet process failed": not re-injected */
	}
	if (pk.drop) {
		if (pk.why == PK_WHY_RATE)
			g_mcc_st.rate_dropped++;
		else if (pk.why == PK_WHY_REFUSED)
			g_mcc_st.refused++;
		return 0;
	}
	if (!mcc.io.send)
		return 1;
	rc = mcc.io.send(mcc.io.user, pk.d, pk.len);
	return rc < 0 ? rc : 1;
}

static void port_groups_drop(struct omci_ctx *ctx, u8 port)
{
	if (port >= OMCID_MCC_PORTS)
		return;
	for (struct ml *fl = mcc.port[port].flw_list.head.next; fl != &mcc.port[port].flw_list.head; fl = fl->next) {
		struct flw *f = ML_ENTRY(fl, struct flw, le);
		struct ml *gl, *ngl;
		for (gl = f->grp_list.head.next, ngl = gl->next; gl != &f->grp_list.head; gl = ngl, ngl = gl->next) {
			struct grp *g = ML_ENTRY(gl, struct grp, le);
			u8 da[IP_LEN];
			if (g->is_static)
				continue;
			memcpy(da, g->da, IP_LEN);
			grp_delete(&f->grp_list, g);
			(void)fwd_refresh(ctx, port, f->id, da);
		}
	}
}

void omci_mcc_tv_block_set(struct omci_ctx *ctx, bool on, u8 port)
{
	if (on && mcc.inited && (!tv_block.on || tv_block.port != port))
		port_groups_drop(ctx, port);
	tv_block.on = on;
	tv_block.port = on ? port : 0u;
}

/* ============================================================================================ timers ===== */
void omci_mcc_tick(struct omci_ctx *ctx)
{
	u64 now = omci_mcc_now_ms();
	for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
		for (struct ml *fl = mcc.port[p].flw_list.head.next; fl != &mcc.port[p].flw_list.head; fl = fl->next) {
			struct flw *f = ML_ENTRY(fl, struct flw, le);
			struct ml *gl, *ngl;
			for (gl = f->grp_list.head.next, ngl = gl->next; gl != &f->grp_list.head; gl = ngl, ngl = gl->next) {
				struct grp *g = ML_ENTRY(gl, struct grp, le);
				if (!g->age_armed || now < g->age_due)
					continue;
				g->age_armed = false;
				(void)dev_port_ctrl(ctx, MC_DIR_REMOVE, false, f->port, f->id, g->da);
				grp_delete(&f->grp_list, g);
			}
		}
	omci_mcast_timers_run(ctx, now);
	omcid_pool_trim(&src_pool);
	omcid_pool_trim(&clt_pool);
	omcid_pool_trim(&grp_pool);
	omcid_pool_trim(&flw_pool);
	omcid_pool_trim(&rl_pool);
}

s64 omci_mcc_next_due_ms(void)
{
	s64 best = omci_mcast_timers_next();
	for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
		for (struct ml *fl = mcc.port[p].flw_list.head.next; fl != &mcc.port[p].flw_list.head; fl = fl->next) {
			struct flw *f = ML_ENTRY(fl, struct flw, le);
			for (struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next) {
				struct grp *g = ML_ENTRY(gl, struct grp, le);
				if (g->age_armed && (best < 0 || (s64)g->age_due < best))
					best = (s64)g->age_due;
			}
		}
	return best;
}

/* one group as a reader sees it — see omcid_mcc.h */
static void group_info(u8 p, const struct flw *f, const struct grp *g, struct omci_mcc_group_info *o)
{
	memset(o, 0, sizeof *o);
	o->port = p;
	o->fid = f->id;
	o->cvid = f->cvid;
	o->svid = g->svid;
	o->v6 = ip_is_v6(g->da);
	o->is_static = g->is_static;
	o->exclude = g->fmode == FM_EXCLUDE;
	memcpy(o->da, g->da, IP_LEN);
	for (const struct ml *sl = g->src_link.head.next; sl != &g->src_link.head; sl = sl->next) {
		const struct src *e = ML_ENTRY(sl, struct src, grp_le);
		if (e->ibw > o->ibw)
			o->ibw = e->ibw;
		if (ip_is_any(e->sa))
			continue;   /* (*any*: an EXCLUDE {} group's — no source to name) */
		if (o->nsrc < OMCI_MCC_INFO_SRC)
			memcpy(o->src[o->nsrc], e->sa, IP_LEN);
		o->nsrc++;
	}
	for (const struct ml *cl = g->clt_list.head.next; cl != &g->clt_list.head; cl = cl->next) {
		const struct clt *c = ML_ENTRY(cl, struct clt, le);
		for (const struct ml *sl = c->src_list.head.next; sl != &c->src_list.head; sl = sl->next) {
			const struct src *e = ML_ENTRY(sl, struct src, src_le);
			if (e->ibw > o->ibw)
				o->ibw = e->ibw;   /* (the ring's imputed bandwidth: ME 311's own source of it) */
		}
		if (o->nclt < OMCI_MCC_INFO_CLT)
			memcpy(o->clt[o->nclt], c->ca, IP_LEN);
		o->nclt++;
	}
	o->joined_ms = g->joined_ms;
	o->report_ms = g->report_ms;
	o->age_armed = g->age_armed;
	o->age_due_ms = g->age_due;
}

/* every group, port by port, flow by flow, in list order, to fn — see omcid_mcc.h */
u32 omci_mcc_groups_each(void (*fn)(const struct omci_mcc_group_info *g, void *user), void *user)
{
	struct omci_mcc_group_info o;
	u32 n = 0;
	for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
		for (const struct ml *fl = mcc.port[p].flw_list.head.next; fl != &mcc.port[p].flw_list.head; fl = fl->next) {
			const struct flw *f = ML_ENTRY(fl, struct flw, le);
			for (const struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next) {
				n++;
				if (!fn)
					continue;
				group_info(p, f, ML_ENTRY(gl, struct grp, le), &o);
				fn(&o, user);
			}
		}
	return n;
}

/* the first `cap` groups into out — see omcid_mcc.h */
struct groups_cap { struct omci_mcc_group_info *out; u32 cap, n; };
static void groups_copy(const struct omci_mcc_group_info *g, void *user)
{
	struct groups_cap *c = user;
	if (c->n < c->cap)
		c->out[c->n] = *g;
	c->n++;
}
u32 omci_mcc_groups(struct omci_mcc_group_info *out, u32 cap)
{
	struct groups_cap c = { out, out ? cap : 0u, 0 };
	return omci_mcc_groups_each(c.cap ? groups_copy : NULL, &c);
}

/* profile prof's access-control rows — dynamic and static — against group da, with the core's
 * own row matchers (the ones omci_policy_wlist walks; the source a row names is not this question) — see omcid_mcc.h */
int omci_mcc_acl_covers(const struct me *prof, const u8 da[16])
{
	bool v6 = ip_is_v6(da), rows = false;
	u8 sa[IP_LEN];
	if (!prof)
		return -1;
	if (prof->class_id == 309) {
		const struct omci_mop_inst *in = omci_mcast_mop(prof->instance);
		for (u32 l = 0; in && l < 2; l++) {
			const struct omci_mop_node *nodes = l ? in->s : in->d;
			u32 nn = l ? in->ns : in->nd;
			for (u32 i = 0; i < nn; i++) {
				if (!nodes[i].have[0])
					continue;   /* (no part 0: no range — the matchers match nothing on it) */
				rows = true;
				if (v6 ? match_309_v6(&nodes[i], da, sa) : match_309_v4(&nodes[i], da, sa))
					return 1;
			}
		}
	} else if (prof->class_id == 65531) {
		const struct omci_emop_inst *in = omci_mcast_emop(prof->instance);
		for (u32 l = 0; in && l < 2; l++) {
			const struct omci_emop_node *nodes = l ? in->s : in->d;
			u32 nn = l ? in->ns : in->nd;
			for (u32 i = 0; i < nn; i++) {
				rows = true;
				if (v6 ? match_65531_v6(&nodes[i], da, sa) : match_65531_v4(&nodes[i], da, sa))
					return 1;
			}
		}
	}
	return rows ? 0 : -1;
}

/* ====================================================================================== the public API ===== */
static void ports_init(void)
{
	for (u32 p = 0; p < OMCID_MCC_PORTS; p++) {
		memset(&mcc.port[p], 0, sizeof mcc.port[p]);
		ml_init(&mcc.port[p].flw_list);
		ml_init(&mcc.port[p].rl_list);
	}
	ml_init(&mcc.rec.src_list);
}

void omci_mcc_reset(void)
{
	memset(&mcc, 0, sizeof mcc);
	memset(src_base, 0, sizeof src_base);
	memset(clt_base, 0, sizeof clt_base);
	memset(grp_base, 0, sizeof grp_base);
	memset(flw_base, 0, sizeof flw_base);
	memset(rl_base, 0, sizeof rl_base);
	omcid_pool_release(&src_pool);   /* the grown chunks given back */
	omcid_pool_release(&clt_pool);
	omcid_pool_release(&grp_pool);
	omcid_pool_release(&flw_pool);
	omcid_pool_release(&rl_pool);
	ports_init();
}

int omci_mcc_vlan_mode_set(struct omci_ctx *ctx, u8 mode)
{
	int rc;
	if (mode >= 2)
		return OMCI_API_NOT_FOUND;
	rc = dev_vlan_unaware(ctx, 1u ^ mode);
	if (rc != 0)
		return rc;
	mcc.vlan_mode = mode;
	return 0;
}

u8 omci_mcc_vlan_mode_get(void) { return mcc.vlan_mode; }

/* the io the socket set up, kept OUTSIDE `mcc` — a MIB build (mcast_reset, ctx NULL) runs omci_mcc_reset, which
 * forgets mcc.io, and an in-process re-registration rebuilds the MIB with the socket still open */
static struct omci_mcc_io kept_io;
static bool kept_io_ok;

int omci_mcc_init(struct omci_ctx *ctx, const struct omci_mcc_io *io)
{
	u32 q[5] = { OMCID_MCC_EXC_INDEX, OMCID_MCC_EXC_QUEUE, 0, 0, 0 };
	int rc;
	omci_mcc_reset();
	if (io) {
		mcc.io = *io;
		kept_io = *io;
		kept_io_ok = true;
	}
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_EXCEPTION_QUEUE_CFG_SET, q, sizeof q);
	if (rc != 0)
		return rc;
	mcc.inited = true;
	return omci_mcc_vlan_mode_set(ctx, OMCI_MCC_VLAN_UNAWARE);
}

int omci_mcc_reinit(struct omci_ctx *ctx)
{
	struct omci_mcc_io io;
	if (!kept_io_ok)
		return -1;
	io = kept_io;
	return omci_mcc_init(ctx, &io);
}

static void flw_cleanup(struct omci_ctx *ctx, struct port *pt)
{
	while (pt->flw_list.head.next != &pt->flw_list.head) {
		struct flw *f = ML_ENTRY(pt->flw_list.head.next, struct flw, le);
		for (struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next)
			(void)dev_port_ctrl(ctx, MC_DIR_REMOVE, false, f->port, f->id, ML_ENTRY(gl, struct grp, le)->da);
		flw_delete(&pt->flw_list, f);
	}
}

static void rl_delete(struct port *pt)
{
	while (pt->rl_list.head.next != &pt->rl_list.head) {
		struct rl *e = ML_ENTRY(pt->rl_list.head.next, struct rl, le);
		ml_remove(&pt->rl_list, &e->le);
		e->used = false;
	}
	pt->rl_type = RL_NA;
}

static int port_of(struct omci_ctx *ctx, u16 me_id, u8 *port)
{
	int rc = omci_port_idx_get(ctx, me_id, port);
	if (rc != 0)
		return rc;
	return *port < OMCID_MCC_PORTS ? 0 : OMCI_API_NOT_FOUND;   /* "Bounds error (port_idx > MCC_PORT_MAX - 1)" -> -2 */
}

static void port_forget(struct omci_ctx *ctx, u8 port)
{
	flw_cleanup(ctx, &mcc.port[port]);
	rl_delete(&mcc.port[port]);
	mcc.port[port].join = mcc.port[port].exce = 0;
}

int omci_mcc_port_reset(struct omci_ctx *ctx, u16 me_id)
{
	u8 port;
	int rc = port_of(ctx, me_id, &port);
	if (rc != 0)
		return rc;
	port_forget(ctx, port);
	return 0;
}

/* every port's groups, at a MIB teardown. A port's own reset (the shutdown's mcc_port_reset) goes through its ME 310 alone, so on a line whose OLT makes no subscriber a group the router joined before a MIB reset was
 * still counted, and still held in the multicast table, under the MIB built after it. A port with no group: nothing is written */
void omci_mcc_ports_forget(struct omci_ctx *ctx)
{
	for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
		port_forget(ctx, p);
}

static int flow_control(struct omci_ctx *ctx, u8 port, bool add, bool is_static, const struct omci_mcc_flow *fl)
{
	struct port *pt = &mcc.port[port];
	u16 svid = fl->svid == OMCID_MCC_VLAN_UNAWARE_SVID ? 0 : fl->svid;
	u8 fid, ip[IP_LEN];
	struct flw *f;
	struct grp *g;
	struct clt *c;
	bool all = false;
	int rc = dev_fid_get(ctx, svid, &fid);
	if (rc != 0)
		return rc;
	f = flw_find(&pt->flw_list, fid);
	if (!f) {
		if (!add)
			return MCC_ERR_GEN;
		if (!(f = flw_create(&pt->flw_list, fid, port, fl->cvid, svid)))
			return MCC_ERR_MEM;
	}
	ip_from_flow(fl->da, ip);
	g = grp_find(&f->grp_list, ip);
	if (!g) {
		if (!add)
			return MCC_ERR_GEN;
		if (!(g = grp_create(&f->grp_list, f, is_static, ip, svid)))
			return MCC_ERR_MEM;
	} else if (g->is_static != is_static) {
		return MCC_ERR_GEN;
	}
	ip_from_flow(fl->ca, ip);
	c = clt_find(&g->clt_list, ip);
	if (!c) {
		if (add) {
			if (!(c = clt_create(&g->clt_list, g, is_static, ip)))
				return MCC_ERR_MEM;
		} else {
			if (!ip_is_any(ip) || g->clt_list.num == 0)
				return MCC_ERR_GEN;
			c = ML_ENTRY(g->clt_list.head.next, struct clt, le);
			all = true;
		}
	} else if (c->is_static != is_static) {
		return MCC_ERR_GEN;
	}
	for (;;) {
		struct mlist sl;
		struct clt *next = NULL;
		bool g_gone, f_gone;
		u8 da[IP_LEN];
		ml_init(&sl);
		ip_from_flow(fl->sa, ip);
		if (ip_is_any(ip)) {
			c->fmode = add ? FM_EXCLUDE : FM_INCLUDE;
			if (add && !src_create(&sl, true, c, ip, 0, 0))
				return MCC_ERR_MEM;
		} else {
			c->smode = add ? SM_ALLOW : SM_BLOCK;
			if (!src_create(&sl, true, c, ip, 0, 0))
				return MCC_ERR_MEM;
		}
		if (all && c->le.next != &g->clt_list.head)
			next = ML_ENTRY(c->le.next, struct clt, le);
		rc = clt_refresh(&sl, &g->clt_list, c);
		if (rc == 0) {
			u32 before = f->grp_list.num;
			grp_refresh(f, g);
			g_gone = f->grp_list.num != before;
			f_gone = f->grp_list.num == 0;
			if (f_gone)
				flw_delete(&pt->flw_list, f);
			ip_from_flow(fl->da, da);
			rc = fwd_refresh(ctx, port, fid, da);
			if (g_gone || f_gone)
				next = NULL;      /* the group (and its clients) went with the last client */
		}
		src_list_delete(&sl);
		if (rc != 0 || !next)
			return rc;
		c = next;
	}
}

static int flow_range_delete(struct omci_ctx *ctx, u8 port, bool is_static, const struct omci_mcc_flow_range *r)
{
	u16 svid = r->svid == OMCID_MCC_VLAN_UNAWARE_SVID ? 0 : r->svid;
	u8 fid, s[IP_LEN], e[IP_LEN];
	struct flw *f;
	struct ml *le, *nle;
	int rc = dev_fid_get(ctx, svid, &fid);
	if (rc != 0)
		return rc;
	f = flw_find(&mcc.port[port].flw_list, fid);
	if (!f || f->grp_list.num == 0)
		return MCC_ERR_GEN;
	ip_from_flow(r->da_s, s);
	ip_from_flow(r->da_e, e);
	for (le = f->grp_list.head.next; le != &f->grp_list.head; le = nle) {
		struct grp *g = ML_ENTRY(le, struct grp, le);
		struct omci_mcc_flow fl;
		nle = le->next;   /* flow_control touches this group only: the next one stays valid */
		if (memcmp(g->da, s, IP_LEN) < 0 || memcmp(g->da, e, IP_LEN) > 0)
			continue;
		memset(&fl, 0, sizeof fl);
		fl.cvid = r->cvid;
		fl.svid = r->svid;
		memcpy(fl.ca, r->ca, IP_LEN);
		memcpy(fl.sa, r->sa, IP_LEN);
		if (ip_is_v6(g->da))
			memcpy(fl.da, g->da, IP_LEN);
		else
			memcpy(fl.da + 12, g->da, 4);
		(void)flow_control(ctx, port, false, is_static, &fl);
		if (!flw_find(&mcc.port[port].flw_list, fid))
			break;                 /* the flow went with its last group */
	}
	return 0;
}

static int flow_api(struct omci_ctx *ctx, u16 me_id, bool add, bool is_static, const struct omci_mcc_flow *f)
{
	u8 port;
	int rc = port_of(ctx, me_id, &port);
	return rc != 0 ? rc : flow_control(ctx, port, add, is_static, f);
}

int omci_mcc_port_static_flow_create(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow *f)
{ return flow_api(ctx, me_id, true, true, f); }
int omci_mcc_port_static_flow_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow *f)
{ return flow_api(ctx, me_id, false, true, f); }

int omci_mcc_port_static_flow_range_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow_range *r)
{
	u8 port;
	int rc = port_of(ctx, me_id, &port);
	return rc != 0 ? rc : flow_range_delete(ctx, port, true, r);
}
int omci_mcc_port_dynamic_flow_range_delete(struct omci_ctx *ctx, u16 me_id, const struct omci_mcc_flow_range *r)
{
	u8 port;
	int rc = port_of(ctx, me_id, &port);
	return rc != 0 ? rc : flow_range_delete(ctx, port, false, r);
}

int omci_mcc_port_monitor_data_get(struct omci_ctx *ctx, u16 me_id, u8 type, u32 *val)
{
	u8 port;
	int rc = port_of(ctx, me_id, &port);
	if (rc != 0)
		return rc;
	switch (type) {
	case 0: *val = port_ibw_max(port); return 0;
	case 1: *val = mcc.port[port].join; return 0;
	case 2: *val = mcc.port[port].exce; return 0;
	default: return OMCID_MCAST_ERR_INVAL;
	}
}

int omci_mcc_port_agl_get(struct omci_ctx *ctx, u16 me_id, u32 row, u8 *buf, u32 cap, u32 *num)
{
	u8 port;
	bool v6;
	u32 n = 0, max;
	int rc;
	*num = 0;
	if (row != 24 && row != 58)
		return OMCI_API_NOT_FOUND;
	rc = port_of(ctx, me_id, &port);
	if (rc != 0)
		return rc;
	v6 = row == 58;
	max = buf ? cap / row : 0;
	for (struct ml *fl = mcc.port[port].flw_list.head.next; fl != &mcc.port[port].flw_list.head; fl = fl->next) {
		struct flw *f = ML_ENTRY(fl, struct flw, le);
		for (struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next) {
			struct grp *g = ML_ENTRY(gl, struct grp, le);
			if (g->lost || ip_is_v6(g->da) != v6)
				continue;
			for (struct ml *sl = g->src_link.head.next; sl != &g->src_link.head; sl = sl->next) {
				struct src *s = ML_ENTRY(sl, struct src, grp_le);
				struct src *r = s;
				do {
					if (buf && max) {
						u8 *o = buf + (n < max ? n : max - 1u) * row;
						const u8 *sa = g->fmode == FM_EXCLUDE ? NULL : s->sa;
						const u8 *ca = r->clt ? r->clt->ca : NULL;
						memset(o, 0, row);
						o[0] = (u8)(g->svid >> 8);
						o[1] = (u8)g->svid;
						if (v6) {
							if (sa) memcpy(o + 2, sa, 16);
							memcpy(o + 18, g->da, 16);
							o[34] = (u8)(r->ibw >> 24); o[35] = (u8)(r->ibw >> 16);
							o[36] = (u8)(r->ibw >> 8); o[37] = (u8)r->ibw;
							if (ca) memcpy(o + 38, ca, 16);
						} else {
							if (sa) memcpy(o + 2, sa, 4);
							memcpy(o + 6, g->da, 4);
							o[10] = (u8)(r->ibw >> 24); o[11] = (u8)(r->ibw >> 16);
							o[12] = (u8)(r->ibw >> 8); o[13] = (u8)r->ibw;
							if (ca) memcpy(o + 14, ca, 4);
						}
					}
					if (!buf || n < max)
						n++;
					r = ML_ENTRY(r->clt_le.next, struct src, clt_le);
				} while (r != s);
				if (g->fmode == FM_EXCLUDE)
					break;
			}
		}
	}
	*num = n;
	return 0;
}

int omci_mcc_policy_lgl_get(struct omci_ctx *ctx, u16 class_id, u16 me_id, u8 *buf, u32 cap, u32 *num)
{
	u32 wid = (u32)class_id << 16 | me_id, n = 0, max = buf ? cap / 22u : 0;
	(void)ctx;
	for (u8 p = 0; p < OMCID_MCC_PORTS; p++)
		for (struct ml *fl = mcc.port[p].flw_list.head.next; fl != &mcc.port[p].flw_list.head; fl = fl->next) {
			struct flw *f = ML_ENTRY(fl, struct flw, le);
			for (struct ml *gl = f->grp_list.head.next; gl != &f->grp_list.head; gl = gl->next) {
				struct grp *g = ML_ENTRY(gl, struct grp, le);
				for (struct ml *sl = g->src_link.head.next; sl != &g->src_link.head; sl = sl->next) {
					struct src *s = ML_ENTRY(sl, struct src, grp_le);
					if (s->wlist_id != wid || !g->lost)
						continue;
					if (buf && n < max) {
						u8 *o = buf + n * 22u;
						memset(o, 0, 22);
						o[0] = (u8)(g->svid >> 8);
						o[1] = (u8)g->svid;
						if (g->fmode != FM_EXCLUDE)
							memcpy(o + 2, ip_is_v6(g->da) ? s->sa + 12 : s->sa, 4);
						if (ip_is_v6(g->da))
							memcpy(o + 6, g->da, 16);
						else
							memcpy(o + 18, g->da, 4);
					}
					n++;
					if (g->fmode == FM_EXCLUDE)
						break;
				}
			}
		}
	*num = buf ? (n < max ? n : max) : n;
	return 0;
}
