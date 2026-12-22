/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_qos.h"   /* the QoS group finishes ME 262 / 268 */
#include "omcid_mcast.h"
#include "omcid_persona.h"   /* omcid_accept_answers_done (the carry rules below) */
#include "omcid_present.h"   /* the one list "configured, not run as asked"; a pointer the binding sent nowhere */
#include "base/base.h"
#include <string.h>

static u16 dp_rd16(const struct me *m, u16 off) { return (u16)((u32)m->data[off] << 8 | m->data[off + 1]); }

/* the action (Create / Set) whose class validate is running — dp_create / dp_set set it around their validate
 * calls, 0 outside them (a validate called on its own carries nothing). The carry rules below read it: the profile's answer to a
 * refused write is per action (omcid_accept_answers_done) */
static u8 dp_vact;
static enum omci_result dp_validate(me_validate_fn vf, u8 act, struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	enum omci_result r;
	u8 was = dp_vact;
	dp_vact = act;
	r = vf(mib, me, data, exec);
	dp_vact = was;
	return r;
}

static bool carry_ok(const struct mib *mib, u16 cls)
{
	return dp_vact && mib && mib->origin == OMCID_ORIGIN_OLT && omcid_accept_answers_done(cls, dp_vact);
}

/* ================================================================== shared generic datapath action handlers
 * Exported (omcid.h): the later handler groups wire these same handlers into their classes (the bridge group does). */

u16 dp_sbc_layout(const struct me_class *cls)
{
	u16 m = 0;
	for (u8 i = 0; cls && i < cls->nattr; i++) {
		struct omcid_attr_shown sh;
		omcid_attr_shown(NULL, cls, cls->attrs[i].number, &sh);
		if (sh.set_by_create)
			m |= omci_attr_bit(cls->attrs[i].number);
	}
	return m;
}

/* the set-by-create attributes (dp_sbc_layout, in attribute-number order) positionally from a Create's content into
 * data (laid out like me.data); a content shorter than the sbc block leaves the remaining attributes as they were. */
void dp_sbc_parse(const struct me_class *cls, const struct omci_msg *req, u8 *data)
{
	u16 sbc = dp_sbc_layout(cls);
	u32 cur = 0;
	for (u8 i = 0; i < cls->nattr; i++) {
		const struct me_attr *at = &cls->attrs[i];
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if (!(sbc & bit))
			continue;
		if (cur + at->size > req->content_len)
			break;   /* content shorter than the sbc block: remaining attrs keep their init defaults */
		memcpy(data + at->offset, req->content + cur, at->size);
		cur += at->size;
	}
}

void dp_create_rsp(struct omci_rsp *rsp, enum omci_result result, u16 exec_mask)
{
	omci_rsp_put_u8(rsp, (u8)result);
	omci_rsp_put_be16(rsp, exec_mask);
}

/* Create (action 4): parse the set-by-create attributes into me.data, run the class's validate (if any), then
 * me_update to drive the hardware. The instance was already created by the dispatcher; on a validate or me_update
 * failure we remove it so a failed Create leaves no half-ME. Response: result + attribute execution mask
 * (dp_create_rsp); a set-by-create attribute failing validation -> PARAM_ERR with its bit in the mask; any other
 * failed attribute is a processing error (DATA: 4.5.0 create_action_handle l.781-856, OMCI_MR_CMD_ERROR). */
enum omci_result dp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result result = OMCI_MR_OK;
	dp_sbc_parse(me->cls, req, me->data);
	me_validate_fn vf = omcid_class_validate(me->cls);
	if (vf) {
		u16 exec = 0;
		result = dp_validate(vf, OMCI_ACT_CREATE, mib, me, me->data, &exec);
		/* the first validate is the create worker's, BEFORE mib_me_create: its rc -> 1, a
		 * set-by-create attribute flagged -> 3 + those; either refusal leaves no ME and runs no shutdown
		 * (mib_me_discard). A flagged attribute OUTSIDE the set-by-create mask passes here and fails in the init's
		 * me_data_write below (-7 -> 1, the ME deleted WITH its shutdown) */
		if (result != OMCI_MR_OK) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PROC_ERR, 0);
			return OMCI_MR_PROC_ERR;
		}
		exec &= dp_sbc_layout(me->cls);   /* (the attributes this Create's content carried) */
		if (exec) {
			(void)mib_me_discard(mib, me->class_id, me->instance);
			dp_create_rsp(rsp, OMCI_MR_PARAM_ERR, exec);
			return OMCI_MR_PARAM_ERR;
		}
		exec = 0;
		(void)dp_validate(vf, OMCI_ACT_CREATE, mib, me, me->data, &exec);
		if (exec & omcid_me_valid_mask(mib, me->cls))
			result = OMCI_MR_PROC_ERR;            /* -7 -> 1 */
	}
	if (result == OMCI_MR_OK && me->cls->update)
		result = me->cls->update(ctx, mib, me);
	if (result != OMCI_MR_OK) {
		/* the init failed inside mib_me_create: its shutdown runs, then the ME is freed */
		(void)mib_me_delete(mib, me->class_id, me->instance);
		dp_create_rsp(rsp, result, 0);
		return result;
	}
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void dp_set_rsp(struct omci_rsp *rsp, enum omci_result result, u16 exec_mask)
{
	omci_rsp_put_u8(rsp, (u8)result);
	omci_rsp_put_be16(rsp, 0);
	omci_rsp_put_be16(rsp, exec_mask);
}

enum omci_result dp_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			const struct omci_msg *req, struct omci_rsp *rsp)
{
	u16 mask;
	u8 stage[OMCID_ME_DATA_MAX];
	enum omci_result result = OMCI_MR_OK;
	if (!omcid_set_front(mib, me, req, rsp, &mask, stage, &result))
		return result;
	if (result == OMCI_MR_OK && omcid_me_changed(me, stage, mask) == 0) {
		dp_set_rsp(rsp, OMCI_MR_OK, 0);
		mib_data_sync_bump(mib);
		return OMCI_MR_OK;
	}
	if (result == OMCI_MR_OK && omcid_class_validate(me->cls)) {
		u16 exec = 0;
		enum omci_result v = dp_validate(omcid_class_validate(me->cls), OMCI_ACT_SET, mib, me, stage, &exec);
		if (v != OMCI_MR_OK) {
			result = OMCI_MR_PROC_ERR;
		} else if (exec & mask) {
			omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, (u16)(~exec & omcid_me_nsup_mask(mib, me->cls)), (u16)(exec & mask));
			return OMCI_MR_PARAM_ERR;
		}
	}
	if (result == OMCI_MR_OK) {
		u8 old[OMCID_ME_DATA_MAX];
		u16 held = me->held;
		memcpy(old, me->data, sizeof old);
		memcpy(me->data, stage, sizeof stage);   /* the old-style update reads me->data */
		me->held &= (u16)~mask;                  /* (what the OLT writes is driven: omcid_me_hold) */
		if (me->cls->update && me->cls->update(ctx, mib, me) != OMCI_MR_OK) {
			memcpy(me->data, old, sizeof old);
			me->held = held;
			dp_set_rsp(rsp, OMCI_MR_PARAM_ERR, mask);
			return OMCI_MR_PARAM_ERR;
		}
	}
	dp_set_rsp(rsp, result, result == OMCI_MR_ATTR_FAILED ? mask : 0);
	if (result == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return result;
}

/* Delete (action 6): issue the per-class omci_api destroy (which reads the stored attributes), then remove the
 * MIB instance. The baseline Delete response is the single result byte. */
enum omci_result dp_delete_common(struct mib *mib, struct me *me, struct omci_rsp *rsp)
{
	enum omci_result rc = mib_me_delete(mib, me->class_id, me->instance);
	omci_rsp_put_u8(rsp, (u8)rc);
	if (rc == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return rc;
}

enum omci_result omcid_generic_delete(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp)
{
	enum omci_result rc = mib_me_delete_ex(ctx, mib, me->class_id, me->instance);
	(void)req;
	omci_rsp_put_u8(rsp, (u8)rc);
	if (rc == OMCI_MR_OK)
		mib_data_sync_bump(mib);
	return rc;
}

/* ================================================================================ 262 T-CONT =============== */
static const struct me_attr tcont_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 1, .name = "Alloc-ID" },
	{ .number = 2, .size = 1, .offset = 2, .readable = 1, .writable = 0, .name = "Deprecated" },
	{ .number = 3, .size = 1, .offset = 3, .readable = 1, .writable = 1, .name = "Policy" },
};

static enum omci_result tcont_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	int rc;
	u16 alloc;
	(void)mib;
	if (!(me->flags & OMCI_ME_F_INITIALIZED)) {
		rc = omci_api_tcont_create(ctx, me->instance, me->data[3] /* attr3 Policy */);
		me->flags |= OMCI_ME_F_INITIALIZED;
		return rc < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
	}
	alloc = dp_rd16(me, 0);   /* attr1 Alloc-ID */
	if (alloc == 0xffu || alloc == 0xffffu) {
		if (omcid_iop_isset(ctx, 0x02u))
			return OMCI_MR_OK;
		rc = omci_api_tcont_delete(ctx, me->instance);
	} else {
		rc = omci_api_tcont_set(ctx, me->instance, alloc);
	}
	return rc < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

enum omci_result omcid_tcont_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	return omci_api_tcont_destroy(ctx, me->instance) ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

/* ================================================================================ 268 GEM port network CTP = */
static const struct me_attr gemctp_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0,  .readable = 1, .writable = 1, .name = "Port-ID" },
	{ .number = 2, .size = 2, .offset = 2,  .readable = 1, .writable = 1, .name = "T-CONT pointer" },
	{ .number = 3, .size = 1, .offset = 4,  .readable = 1, .writable = 1, .name = "Direction" },
	{ .number = 4, .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Traffic management pointer for upstream" },
	{ .number = 5, .size = 2, .offset = 7,  .readable = 1, .writable = 1, .name = "Traffic descriptor profile pointer for upstream" },
	{ .number = 6, .size = 1, .offset = 9,  .readable = 1, .writable = 0, .name = "UNI counter" },
	{ .number = 7, .size = 2, .offset = 10, .readable = 1, .writable = 1, .name = "Priority queue pointer for downstream" },
	{ .number = 8, .size = 1, .offset = 12, .readable = 1, .writable = 0, .name = "Encryption state" },
	{ .number = 9, .size = 2, .offset = 13, .readable = 1, .writable = 1, .name = "Traffic descriptor profile pointer for downstream" },
	{ .number = 10, .size = 1, .offset = 15, .readable = 1, .writable = 1, .name = "Encryption key ring" },
};


static struct omci_ctx *gemctp_vctx;

static bool us_pq_named(const struct omci_ctx *ctx, u8 tm)
{
	return tm == 0 || (tm == 2 && omcid_omcc_isset(ctx, 1020u));
}

static bool usq_carry(struct mib *mib, u16 tcont, u16 tm_us, u8 dir)
{
	return (dir & 1u) && mib_me_find(mib, 262, tcont) && !omcid_present_nowhere(mib, 277, tm_us) && carry_ok(mib, 268);
}

enum omci_result omcid_gemctp_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask)
{
	struct me *g = mib_me_find(mib, 256, 0);
	u16 tcont = get_be16(data + 2), tm_us = get_be16(data + 5);
	bool tcont_bad = false, pq_check = false;
	u8 tm;
	(void)me;
	if (!g)
		return OMCI_MR_PROC_ERR;
	if (!gemctp_vctx || omcid_me_attr_get(gemctp_vctx, mib, g, 4, &tm, 1) != 0)
		tm = g->data[26];
	if (data[4] == 2)
		return OMCI_MR_OK;
	if (tcont && !mib_me_find(mib, 262, tcont)) {
		*exec_mask |= 0x4000u;
		tcont_bad = true;
	}
	if (us_pq_named(gemctp_vctx, tm)) {
		pq_check = true;
	} else if (tm == 1) {
		if (tcont == tm_us && !mib_me_find(mib, 262, tm_us))
			*exec_mask |= 0x1000u;
	} else if (tcont_bad) {
		*exec_mask |= 0x1000u;
	}
	if (pq_check && !mib_me_find(mib, 277, tm_us) && !usq_carry(mib, tcont, tm_us, data[4]))
		*exec_mask |= 0x1000u;
	return OMCI_MR_OK;
}

static bool gem2pq_alloc(struct omci_ctx *ctx, struct mib *mib, const u8 *d, bool take, u16 *pq_out)
{
	struct me *sched = NULL, *pq[OMCID_QOS_GEM2PQ_MAX];
	u32 n = 0;
	u16 port = get_be16(d);
	for (struct me *m = mib_me_next(mib, 278, NULL); m; m = mib_me_next(mib, 278, m))
		if (m->data[0] == d[2] && m->data[1] == d[3]) {
			sched = m;
			break;
		}
	if (!sched)
		return false;
	for (struct me *m = mib_me_next(mib, 277, NULL); m; m = mib_me_next(mib, 277, m))
		if (get_be16(m->data + 13) == sched->instance) {
			if (n < OMCID_QOS_GEM2PQ_MAX)
				pq[n] = m;
			n++;
		}
	if (n == 0 || n > OMCID_QOS_GEM2PQ_MAX)
		return false;
	for (u32 i = 0; i < n; i++) {
		struct omci_qos_gem2pq *e = &ctx->api.qos.gem2pq[i];
		if (!e->mapped) {
			if (!take)
				return false;
			e->mapped = 1;
			e->pqueue_id = pq[i]->instance;
			e->gem_port_id = port;
			*pq_out = e->pqueue_id;
			return true;
		}
		if (e->gem_port_id == port) {
			*pq_out = e->pqueue_id;
			return true;
		}
	}
	return false;
}

static u16 tcont_first_queue(struct mib *mib, u16 tcont)
{
	for (struct me *m = mib_me_next(mib, 277, NULL); m; m = mib_me_next(mib, 277, m))
		if (get_be16(m->data + 9) == tcont)
			return m->instance;
	return (u16)(((tcont & 0x7fffu) + 0x1000u) << 3);
}

enum omcid_usq omcid_gemctp_us_queue(struct omci_ctx *ctx, struct mib *mib, const struct me *me, bool take, u16 *pq)
{
	const u8 *d = me->data;
	const struct me *g;
	u8 tm = omcid_traffic_management_opt(ctx);
	if (tm == 1 && d[4] == 3)
		return gem2pq_alloc(ctx, mib, d, take, pq) ? OMCID_USQ_ALLOC : OMCID_USQ_NONE;
	if (tm == 2 && d[4] == 3 && get_be16(d + 2) == get_be16(d + 5)) {
		*pq = tcont_first_queue(mib, get_be16(d + 2));
		return OMCID_USQ_TCONT_FIRST;
	}
	if ((d[4] & 1u) && (g = mib_me_find(mib, 256, 0)) != NULL && us_pq_named(ctx, g->data[26]) &&
	    !mib_me_find(mib, 277, get_be16(d + 5)) && mib_me_find(mib, 262, get_be16(d + 2))) {
		*pq = tcont_first_queue(mib, get_be16(d + 2));
		return OMCID_USQ_CARRIED;
	}
	*pq = get_be16(d + 5);
	return (d[4] & 1u) ? OMCID_USQ_STORED : OMCID_USQ_DOWN;
}

static enum omci_result gemctp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	u8 *d = me->data;
	u16 us_pq = 0, ds_pq = get_be16(d + 10);
	enum omcid_usq usq;
	int rc;
	if (!ctx)
		return OMCI_MR_PROC_ERR;   /* no omci ctx: no api state to provision through */
	usq = omcid_gemctp_us_queue(ctx, mib, me, true, &us_pq);
	if (usq == OMCID_USQ_NONE)
		return OMCI_MR_PROC_ERR;
	if (usq == OMCID_USQ_TCONT_FIRST) {
		if (!ctx->api.qos.ani_pcp_enabled) {
			if (omci_api_ani_pcp_set(ctx, 1) != 0)
				return OMCI_MR_PROC_ERR;   /* "ERR(%d) Can't enable ani_pcp_enable" */
			ctx->api.qos.ani_pcp_enabled = 1;
		}
		d[5] = (u8)(us_pq >> 8);
		d[6] = (u8)us_pq;
	}
	if (!mib_me_find(mib, 277, ds_pq))
		ds_pq = 0xffffu;
	rc = omci_api_gem_port_network_ctp_update(ctx, me->instance,
						  get_be16(d),    /* attr1 Port-ID */
						  get_be16(d + 2),    /* attr2 T-CONT pointer */
						  d[4],         /* attr3 Direction */
						  us_pq,        /* attr4: omcid_gemctp_us_queue's */
						  get_be16(d + 7),    /* attr5 Traffic descriptor profile pointer for upstream */
						  ds_pq,        /* attr7 Priority queue pointer for downstream (0xffff if absent) */
						  get_be16(d + 13));  /* attr9 Traffic descriptor profile pointer for downstream */
	if (rc < 0)
		return OMCI_MR_PROC_ERR;
	if (usq == OMCID_USQ_CARRIED)
		omcid_present_not_run_carried(268, me->instance, omci_attr_bit(4));
	return OMCI_MR_OK;
}

enum omci_result omcid_gemctp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	if (!ctx)
		return OMCI_MR_PROC_ERR;
	if (omci_api_gem_port_network_ctp_destroy(ctx, me->instance, dp_rd16(me, 0), dp_rd16(me, 7)) != 0)
		return OMCI_MR_PROC_ERR;
	if (ctx->api.qos.ani_pcp_enabled) {
		if (omci_api_ani_pcp_set(ctx, 0) != 0)
			return OMCI_MR_PROC_ERR;
		ctx->api.qos.ani_pcp_enabled = 0;
	}
	memset(ctx->api.qos.gem2pq, 0, sizeof ctx->api.qos.gem2pq);
	return OMCI_MR_OK;
}


static enum omci_result gemctp_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				      const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	gemctp_vctx = ctx;
	r = dp_create(ctx, mib, me, req, rsp);
	gemctp_vctx = NULL;
	return r;
}

static enum omci_result gemctp_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	enum omci_result r;
	gemctp_vctx = ctx;
	r = dp_set(ctx, mib, me, req, rsp);
	gemctp_vctx = NULL;
	return r;
}

/* ================================================================================ 266 GEM interworking TP === */
static const struct me_attr gemiwtp_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0,  .readable = 1, .writable = 1, .name = "GEM port network CTP connectivity pointer" },
	{ .number = 2, .size = 1, .offset = 2,  .readable = 1, .writable = 1, .name = "Interworking option" },
	{ .number = 3, .size = 2, .offset = 3,  .readable = 1, .writable = 1, .name = "Service profile pointer" },
	{ .number = 4, .size = 2, .offset = 5,  .readable = 1, .writable = 1, .name = "Interworking termination point pointer" },
	{ .number = 5, .size = 1, .offset = 7,  .readable = 1, .writable = 0, .name = "PPTP counter" },
	{ .number = 6, .size = 1, .offset = 8,  .readable = 1, .writable = 0, .name = "Operational state" },
	{ .number = 7, .size = 2, .offset = 9,  .readable = 1, .writable = 1, .name = "GAL profile pointer" },
	{ .number = 8, .size = 1, .offset = 11, .readable = 1, .writable = 1, .name = "GAL loopback configuration" },
};

static int iwtp_walk_pmapper(struct omci_ctx *ctx, struct mib *mib, struct me *p, struct omcid_iwtp_ports *l)
{
	u8 br[2], tp = 0, ptr[2];
	if (omcid_me_attr_get(ctx, mib, p, 1, br, 2) != 0 || omcid_me_attr_get(ctx, mib, p, 3, &tp, 1) != 0 ||
	    omcid_me_attr_get(ctx, mib, p, 4, ptr, 2) != 0)
		return -1;
	if (tp != 3 || (u16)((u32)ptr[0] << 8 | ptr[1]) != l->bridge_me_id || l->count >= OMCID_IWTP_PORTS)
		return 0;
	l->bridge_me_id = (u16)((u32)br[0] << 8 | br[1]);
	l->e[l->count].me_id = p->instance;
	if (omcid_me_attr_get(ctx, mib, p, 3, &l->e[l->count].tp_type, 1) != 0 ||
	    omcid_me_attr_get(ctx, mib, p, 4, ptr, 2) != 0)
		return -1;
	l->e[l->count].tp_ptr = (u16)((u32)ptr[0] << 8 | ptr[1]);
	l->count = OMCID_IWTP_PORTS;
	return 0;
}

static int iwtp_walk_bridge(struct omci_ctx *ctx, struct mib *mib, struct me *p, struct omcid_iwtp_ports *l)
{
	u8 br[2], ptr[2];
	if (omcid_me_attr_get(ctx, mib, p, 1, br, 2) != 0)
		return -1;
	if ((u16)((u32)br[0] << 8 | br[1]) != l->bridge_me_id || l->count >= OMCID_IWTP_PORTS)
		return 0;
	l->e[l->count].me_id = p->instance;
	if (omcid_me_attr_get(ctx, mib, p, 3, &l->e[l->count].tp_type, 1) != 0 ||
	    omcid_me_attr_get(ctx, mib, p, 4, ptr, 2) != 0)
		return -1;
	l->e[l->count].tp_ptr = (u16)((u32)ptr[0] << 8 | ptr[1]);
	l->count++;
	return 0;
}

static int iwtp_walk(struct omci_ctx *ctx, struct mib *mib, struct omcid_iwtp_ports *l,
		     int (*cb)(struct omci_ctx *, struct mib *, struct me *, struct omcid_iwtp_ports *))
{
	for (struct me *p = mib_me_next(mib, 47, NULL); p; p = mib_me_next(mib, 47, p)) {
		int rc = cb(ctx, mib, p, l);
		if (rc != 0)
			return rc;
	}
	return 0;
}

static enum omci_result gemiwtp_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct omcid_iwtp_ports l;
	struct me *ctp;
	u16 ctp_ptr = dp_rd16(me, 0);   /* attr1 GEM port network CTP connectivity pointer */
	u8 port[2];
	int rc = 0;
	memset(&l, 0xff, sizeof l);
	l.count = 0;
	if (ctp_ptr == 0)
		return OMCI_MR_OK;
	ctp = mib_me_find(mib, 268, ctp_ptr);
	if (!ctp || omcid_me_attr_get(ctx, mib, ctp, 1, port, 2) != 0)
		return OMCI_MR_PROC_ERR;
	if (me->data[2] == 1) {
		l.bridge_me_id = dp_rd16(me, 3);
		rc = iwtp_walk(ctx, mib, &l, iwtp_walk_bridge);
	} else if (me->data[2] == 5) {
		l.bridge_me_id = dp_rd16(me, 3);
		rc = iwtp_walk(ctx, mib, &l, iwtp_walk_pmapper);
		if (rc == 0 && l.count != 0) {
			l.count = 0;
			rc = iwtp_walk(ctx, mib, &l, iwtp_walk_bridge);
		}
	}
	if (rc != 0)
		return OMCI_MR_PROC_ERR;
	rc = omci_api_gem_interworking_tp_update(ctx, me->instance, (u16)((u32)port[0] << 8 | port[1]),
						 me->data[2],     /* attr2 Interworking option */
						 dp_rd16(me, 3),  /* attr3 Service profile pointer */
						 dp_rd16(me, 5),  /* attr4 Interworking termination point pointer */
						 me->data[11],    /* attr8 GAL loopback configuration */
						 &l);
	if (rc != 0)
		return OMCI_MR_PROC_ERR;
	if (me->data[2] != 1 && me->data[2] != 5 && me->data[2] != 6)
		omcid_present_not_run_carried(266, me->instance, omci_attr_bit(2));
	return OMCI_MR_OK;
}

static int gemiwtp_opstate(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *st)
{
	struct me *ctp;
	u8 port[2];
	if (!ctx)
		return -1;
	ctp = mib_me_find(mib, 268, dp_rd16(me, 0));
	if (!ctp)
		return -1;
	if (omcid_me_attr_get(ctx, mib, ctp, 1, port, 2) != 0)
		return -1;
	if (omci_api_gem_interworking_tp_op_state_get(ctx, me->instance, (u16)((u32)port[0] << 8 | port[1]), st) != 0)
		return -13;
	return 0;
}

static enum omci_result gemiwtp_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec)
{
	(void)me;
	if (mib && !mib_me_find(mib, 268, (u16)((u32)data[0] << 8 | data[1])))
		*exec |= 0x8000u;
	if (*exec == 0x4000u && carry_ok(mib, 266))
		*exec = 0;
	return OMCI_MR_OK;
}

static int gemiwtp_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	u8 st = 0;
	if (gemiwtp_opstate(ctx, mib, me, &st) == 0)
		data[8] = st;
	return 0;   /* (a failing getter leaves the stored value: the upload's and the read-out's rule) */
}

static enum omci_result gemiwtp_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	struct me tmp;
	bool failed = false;
	enum omci_result r;
	if (req->content_len < 2)
		return omci_generic_get(ctx, mib, me, req, rsp);
	tmp = *me;
	for (u32 i = omcid_get_read_count(me, (u16)((u32)req->content[0] << 8 | req->content[1]), req->extended); i > 0; i--) {
		u8 st = 0;
		if (gemiwtp_opstate(ctx, mib, me, &st) != 0)
			failed = true;
		else
			tmp.data[8] = st;
	}
	r = omci_generic_get(ctx, mib, &tmp, req, rsp);
	if (failed && rsp->clen > 0 && r == OMCI_MR_OK) {
		rsp->content[0] = (u8)OMCI_MR_ATTR_FAILED;
		r = OMCI_MR_ATTR_FAILED;
	}
	return r;
}

static void gemiwtp_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	struct me *ctp = mib_me_find(mib, 268, dp_rd16(me, 0));
	u8 port[2];
	if (!ctp || omcid_me_attr_get(ctx, mib, ctp, 1, port, 2) != 0)
		return;
	(void)omci_api_gem_interworking_tp_destroy(ctx, me->instance);
}

/* ================================================================================ 272 GAL Ethernet profile == */
static const struct me_attr gal_attrs[] = {
	{ .number = 1, .size = 2, .offset = 0, .readable = 1, .writable = 1, .name = "Maximum GEM payload size" },
};

static enum omci_result gal_update(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	int rc;
	(void)mib;
	rc = omci_api_gal_ethernet_profile_update(ctx, me->instance, dp_rd16(me, 0) /* attr1 max payload */);
	return rc < 0 ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
}

static enum omci_result gal_create(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	(void)ctx;
	dp_sbc_parse(me->cls, req, me->data);
	dp_create_rsp(rsp, OMCI_MR_OK, 0);
	mib_data_sync_bump(mib);
	return OMCI_MR_OK;
}

static void gal_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	(void)mib;
	(void)omci_api_gal_ethernet_profile_destroy(ctx, me->instance);
}

/* ================================================================================ the static me_class tables = */
static const struct me_class me_tcont = {
	.class_id = 262, .name = "T-CONT",
	.attrs = tcont_attrs, .nattr = (u8)ARRAY_LEN(tcont_attrs), .data_size = 4,
	.sbc_mask = 0,   /* ONU-auto-created: the OLT never issues Create (prop has no 'S') */
	.update = tcont_update,
	.shutdown_ex = omcid_qos_shutdown_ex,   /* T-CONT: no Delete action — torn down at the MIB rebuild */
	.actions = {
		[OMCI_ACT_GET] = omci_generic_get,
		[OMCI_ACT_SET] = dp_set,
	},
};

static const struct me_class me_gem_ctp = {
	.class_id = 268, .name = "GEM port network CTP",
	.attrs = gemctp_attrs, .nattr = (u8)ARRAY_LEN(gemctp_attrs), .data_size = 16,
	.sbc_mask = 0xFAC0,
	.validate = omcid_gemctp_validate,
	.update = gemctp_update,
	.shutdown_ex = omcid_qos_shutdown_ex,
	.actions = {
		[OMCI_ACT_CREATE] = gemctp_create,
		[OMCI_ACT_SET]    = gemctp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class me_gem_iwtp = {
	.class_id = 266, .name = "GEM interworking termination point",
	.attrs = gemiwtp_attrs, .nattr = (u8)ARRAY_LEN(gemiwtp_attrs), .data_size = 12,
	.sbc_mask = 0xF200,   /* set-by-create attrs 1,2,3,4,7 (DATA: model prop 'S') */
	.validate = gemiwtp_validate,
	.update = gemiwtp_update,
	.data_read = gemiwtp_data_read,
	.shutdown_ex = gemiwtp_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = dp_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = gemiwtp_get,
	},
};

static const struct me_class me_gal = {
	.class_id = 272, .name = "GAL Ethernet profile",
	.attrs = gal_attrs, .nattr = (u8)ARRAY_LEN(gal_attrs), .data_size = 2,
	.sbc_mask = 0x8000,   /* set-by-create attr 1 (DATA: model prop 'S') */
	.update = gal_update,
	.shutdown_ex = gal_shutdown,
	.actions = {
		[OMCI_ACT_CREATE] = gal_create,
		[OMCI_ACT_SET]    = dp_set,
		[OMCI_ACT_DELETE] = omcid_generic_delete,
		[OMCI_ACT_GET]    = omci_generic_get,
	},
};

static const struct me_class *const datapath[] = { &me_tcont, &me_gem_ctp, &me_gem_iwtp, &me_gal };

/* registered, not auto-instantiated; its state lives in ctx->api (emptied by the base group's reset hook) */
static const struct omcid_group datapath_group = { "datapath", datapath, (u32)ARRAY_LEN(datapath), NULL, 0, NULL };
OMCID_GROUP(datapath_group);
