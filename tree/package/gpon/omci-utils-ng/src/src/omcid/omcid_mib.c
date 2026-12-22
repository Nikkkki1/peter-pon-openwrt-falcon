/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_overlay.h"   /* the MIB upload is the OLT's view */
#include "omcid_cli.h"   /* omcid_dbg_mib_reset: the debug levels around a MIB reset */
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx): the one OMCC bit (ctx->omcc_mask) */
#include "omcid_table.h"   /* struct omci_tbl_class: a class's table attributes and its staged-data update */
#include "omcid_equip.h"   /* omcid_equip_volatile_read: the equipment classes' get handlers */
#include "omcid_uni.h"     /* omcid_uni_refresh_me: the UNI classes' get handlers */
#include "omcid_alarm.h"   /* omcid_notify_format_reset: the ONE notification-format latch */
#include "omcid_ubusapi.h"
#include "omcid_pool.h"     /* the nodes and upload entries past the static parts */
#include "omcid_persona.h"  /* a persona's classes register first */
#include "omcid_profile.h"  /* the upload plan in force (the model layer, its evidence slot) */
#include "omcid_present.h"
#include "omcid_olt.h"      /* the modes fixed at each build */
#include "omcid_library.h"  /* the loader's bounds the class table holds */
#include "omcid_oltreq.h"   /* omcid_oltreq_log: a class the table could not hold is said */
#include "base/base.h"
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <sys/socket.h>

#define MIBX_N 8u   /* MIBs with grown parts at the same time (the daemon has one; the tests a few) — a 9th is refused (-4) */
static struct mibx {
	const struct mib *m;
	struct omcid_pool nodes;     /* node OMCID_MIB_POOL + i = element i */
	struct omcid_rows copies;    /* upload entry OMCID_MIB_COPY_MAX + i = element i */
} g_mibx[MIBX_N];

static struct mibx *mibx(const struct mib *m, bool make)
{
	struct mibx *fr = NULL;
	for (u32 i = 0; i < MIBX_N; i++) {
		if (g_mibx[i].m == m)
			return &g_mibx[i];
		if (!g_mibx[i].m && !fr)
			fr = &g_mibx[i];
	}
	if (!make || !fr)
		return NULL;
	memset(fr, 0, sizeof *fr);
	fr->m = m;
	fr->nodes = (struct omcid_pool)OMCID_POOL_CHUNKS(struct mib_node, used, "MIB: an ME");
	return fr;
}

/* the registry entry dropped once it holds nothing */
static void mibx_tidy(struct mibx *x)
{
	if (x && !omcid_pool_chunks(&x->nodes) && !x->copies.bytes)
		memset(x, 0, sizeof *x);
}

/* every grown part of m given back (the build's memset, mib_free) */
static void mibx_release(const struct mib *m)
{
	struct mibx *x = mibx(m, false);
	if (!x)
		return;
	omcid_pool_release(&x->nodes);
	omcid_rows_free(&x->copies);
	memset(x, 0, sizeof *x);
}

static struct mib_node *nd(const struct mib *m, int n)
{
	const struct mibx *x;
	if ((u32)n < OMCID_MIB_POOL)
		return (struct mib_node *)&m->pool[n];
	x = mibx(m, false);
	return x ? omcid_pool_at(&x->nodes, (u32)n - OMCID_MIB_POOL) : NULL;
}

u32 mib_node_cap(const struct mib *m)
{
	const struct mibx *x = mibx(m, false);
	return OMCID_MIB_POOL + (x ? omcid_pool_cap(&x->nodes) : 0u);
}

struct mib_node *mib_node_at(struct mib *m, u32 n)
{
	return n < mib_node_cap(m) ? nd(m, (int)n) : NULL;
}

int mib_me_node(const struct mib *m, const struct me *me)
{
	const u8 *p = (const u8 *)me, *b = (const u8 *)m->pool;
	const struct mibx *x;
	int i;
	if (!me)
		return -1;
	if (p >= b && p < b + sizeof m->pool) {
		size_t off = (size_t)(p - b);
		i = off % sizeof m->pool[0] == offsetof(struct mib_node, me) ? (int)(off / sizeof m->pool[0]) : -1;
		return i >= 0 && m->pool[i].used ? i : -1;
	}
	x = mibx(m, false);
	if (!x)
		return -1;
	i = omcid_pool_index(&x->nodes, p - offsetof(struct mib_node, me));
	return i >= 0 && nd(m, (int)OMCID_MIB_POOL + i)->used ? (int)OMCID_MIB_POOL + i : -1;
}

u32 mib_nodes_grown(const struct mib *m)
{
	const struct mibx *x = mibx(m, false);
	return x ? omcid_pool_cap(&x->nodes) : 0u;
}

void mib_free(struct mib *m)
{
	mibx_release(m);
}

static int pool_alloc(struct mib *m)
{
	struct mibx *x;
	struct mib_node *e;
	u32 i;
	for (i = m->pool_free_lo; i < OMCID_MIB_POOL; i++)
		if (!m->pool[i].used) {
			m->pool[i].used = true;
			m->pool[i].next = MIB_NODE_UNLINKED;
			m->pool_free_lo = i + 1u;
			return (int)i;
		}
	m->pool_free_lo = OMCID_MIB_POOL;
	x = mibx(m, true);
	if (!x || !(e = omcid_pool_take(&x->nodes, &i))) {
		mibx_tidy(x);
		return -1;
	}
	e->used = true;
	e->next = MIB_NODE_UNLINKED;
	return (int)(OMCID_MIB_POOL + i);
}

/* a node given back. Its chunk is NOT unmapped here: a caller may still read the struct me it just deleted (harmless in a
 * static pool, a fault in an unmapped page) — trailing chunks with no ME are given back when the MIB is destroyed
 * (mib_destroy_ex, i.e. at every MIB reset and rebuild) and by mib_free / the next build. */
static void pool_free(struct mib *m, int n)
{
	nd(m, n)->used = false;
	if ((u32)n < m->pool_free_lo)
		m->pool_free_lo = (u32)n;
}

/* the grown node chunks no ME uses given back (after a destroy) */
static void pool_trim(struct mib *m)
{
	struct mibx *x = mibx(m, false);
	if (!x)
		return;
	omcid_pool_trim(&x->nodes);
	mibx_tidy(x);
}

static struct mib_class *class_slot(struct mib *m, u16 class_id)
{
	u32 lo = 0, hi = m->nclass;
	while (lo < hi) {
		u32 mid = (lo + hi) / 2u;
		u16 c = m->classes[mid].class_id;
		if (c == class_id)
			return &m->classes[mid];
		if (c < class_id)
			lo = mid + 1u;
		else
			hi = mid;
	}
	return NULL;
}

const struct me_class *mib_class_lookup(struct mib *m, u16 class_id)
{
	struct mib_class *c = class_slot(m, class_id);
	return c ? c->cls : NULL;
}

const struct omcid_model_class *omcid_model_of(const struct me_class *cls)
{
	const struct omcid_lib_class *lib = cls && cls->attrs ? omcid_persona_lib_of(cls) : NULL;
	/* a persona's class of its own has no model row; a DERIVED class is omcid's class with the OEM's attributes
	 * appended: omcid's model stays its model (what its handlers drive) */
	if (!cls || (lib && !lib->added))
		return NULL;
	return omcid_model_find(cls->class_id);
}

bool mib_class_repoint(struct mib *m, u16 class_id, const struct me_class *cls)
{
	struct mib_class *c = class_slot(m, class_id);
	if (!c || !cls || cls->class_id != class_id)
		return false;
	c->cls = cls;
	return true;
}

/* ---- data sync (the increment: 255 -> 1, 0 -> 1; the clear) ---- */
u8 mib_data_sync_get(const struct mib *m) { return m->mib_data_sync; }

void mib_data_sync_set(struct mib *m, u8 v)
{
	struct me *od;
	m->mib_data_sync = v;
	od = mib_me_find(m, 2, 0);
	if (od)
		od->data[0] = v;   /* ONU data attr 1 = the counter (the snapshot and a Get read the same byte) */
}

void mib_data_sync_bump(struct mib *m)
{
	mib_data_sync_set(m, m->mib_data_sync == 255u ? 1u : (u8)(m->mib_data_sync + 1u));  /* wrap 1..255, skip 0 */
}

/* ---- the lock: a depth counter that checks lock and unlock pair up; it does not keep two threads apart ---- */
void mib_lock(struct mib *m)   { m->lock.depth++; }
void mib_unlock(struct mib *m) { if (m->lock.depth > 0) m->lock.depth--; }

/* ---- find / create / delete ------------------------------------------------------------------------------- */
struct me *mib_me_find(struct mib *m, u16 class_id, u16 instance)
{
	struct mib_class *c = class_slot(m, class_id);
	if (!c)
		return NULL;
	for (int n = c->head; n >= 0; n = nd(m, n)->next) {
		if (nd(m, n)->me.instance == instance)
			return &nd(m, n)->me;
		if (nd(m, n)->me.instance > instance)
			break;   /* sorted: past it */
	}
	return NULL;
}

static int me_alloc_node(struct mib *m, struct mib_class *c, u16 instance, enum omci_result *why)
{
	int node, cur;
	struct me *me;
	for (cur = c->head; cur >= 0; cur = nd(m, cur)->next) {
		if (nd(m, cur)->me.instance == instance) {
			if (why) *why = OMCI_MR_INSTANCE_EXISTS;
			return -1;
		}
		if (nd(m, cur)->me.instance > instance)
			break;
	}
	node = pool_alloc(m);
	if (node < 0) {
		if (why) *why = OMCI_MR_DEVICE_BUSY;   /* out of instance storage */
		return -1;
	}
	me = &nd(m, node)->me;
	memset(me, 0, sizeof *me);
	me->class_id = c->class_id;
	me->instance = instance;
	me->cls = c->cls;
	me->origin = m->origin;
	if (why) *why = OMCI_MR_OK;
	return node;
}

/* the sorted insert of an allocated node into its class list */
static void me_link(struct mib *m, struct mib_class *c, int node)
{
	int prev = -1, cur;
	u16 instance = nd(m, node)->me.instance;
	for (cur = c->head; cur >= 0; prev = cur, cur = nd(m, cur)->next)
		if (nd(m, cur)->me.instance > instance)
			break;
	if (prev < 0) {
		nd(m, node)->next = c->head;
		c->head = node;
	} else {
		nd(m, node)->next = nd(m, prev)->next;
		nd(m, prev)->next = node;
	}
	m->me_count++;
}

/* allocate + link a zeroed ME (no init hook). why: OK / UNKNOWN_ME / INSTANCE_EXISTS / DEVICE_BUSY (pool full). */
static struct me *me_alloc(struct mib *m, struct mib_class *c, u16 instance, enum omci_result *why)
{
	int node = me_alloc_node(m, c, instance, why);
	if (node < 0)
		return NULL;
	me_link(m, c, node);
	return &nd(m, node)->me;
}

/* unlink + free without the shutdown hook */
static void me_free(struct mib *m, struct mib_class *c, int prev, int cur)
{
	if (prev < 0)
		c->head = nd(m, cur)->next;
	else
		nd(m, prev)->next = nd(m, cur)->next;
	pool_free(m, cur);
	m->me_count--;
}

struct me *mib_me_create(struct mib *m, u16 class_id, u16 instance, enum omci_result *why)
{
	struct mib_class *c = class_slot(m, class_id);
	struct me *me;
	if (!c) {
		if (why) *why = OMCI_MR_UNKNOWN_ME;
		return NULL;
	}
	me = me_alloc(m, c, instance, why);
	if (me && c->cls && c->cls->init)
		c->cls->init(m, me);
	return me;
}

enum omci_result mib_me_delete(struct mib *m, u16 class_id, u16 instance)
{
	return mib_me_delete_ex(m->ctx, m, class_id, instance);
}

/* the same with an explicit context for the shutdown hooks (a MIB built ctx-less by mib_init, a group's teardown) */
enum omci_result mib_me_delete_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance)
{
	struct mib_class *c = class_slot(m, class_id);
	int prev = -1, cur;
	if (!c)
		return OMCI_MR_UNKNOWN_ME;
	for (cur = c->head; cur >= 0; prev = cur, cur = nd(m, cur)->next) {
		if (nd(m, cur)->me.instance == instance) {
			struct me *me = &nd(m, cur)->me;
			if (!ctx)
				ctx = m->ctx;
			if (!(me->flags & OMCI_ME_F_INACTIVE)) {
				omcid_me_shutdown(ctx, m, me);
			} else {
				const struct omcid_model_class *mc = omcid_model_of(me->cls);
				bool has = mc ? mc->stock_shutdown != 0
					      : (me->cls && (me->cls->shutdown || me->cls->shutdown_ex));
				if (has && ctx && ctx->run.hook)
					ctx->run.hook(ctx, "shutdown", class_id, instance);
			}
			me_free(m, c, prev, cur);
			omcid_accept_rows_gone(class_id, instance);   /* the rows the store kept of it go with it */
			omcid_persona_companions_gone(ctx, m, class_id, instance);
			return OMCI_MR_OK;
		}
		if (nd(m, cur)->me.instance > instance)
			break;
	}
	return OMCI_MR_UNKNOWN_ME_INST;
}

enum omci_result mib_me_discard(struct mib *m, u16 class_id, u16 instance)
{
	struct mib_class *c = class_slot(m, class_id);
	int prev = -1, cur;
	if (!c)
		return OMCI_MR_UNKNOWN_ME;
	for (cur = c->head; cur >= 0; prev = cur, cur = nd(m, cur)->next) {
		if (nd(m, cur)->me.instance == instance) {
			me_free(m, c, prev, cur);
			return OMCI_MR_OK;
		}
		if (nd(m, cur)->me.instance > instance)
			break;
	}
	return OMCI_MR_UNKNOWN_ME_INST;
}

struct me *mib_me_next(struct mib *m, u16 class_id, const struct me *prev)
{
	struct mib_class *c = class_slot(m, class_id);
	int at;
	if (!c)
		return NULL;
	at = mib_me_node(m, prev);
	if (at >= 0 && nd(m, at)->me.class_id == class_id && nd(m, at)->next != MIB_NODE_UNLINKED) {
		int n = nd(m, at)->next;
		return n >= 0 ? &nd(m, n)->me : NULL;
	}
	for (int n = c->head; n >= 0; n = nd(m, n)->next)
		if (!prev || nd(m, n)->me.instance > prev->instance)
			return &nd(m, n)->me;   /* the list is sorted by instance: the first one past prev */
	return NULL;
}

/* ---- the hook dispatchers: the _ex form when the class has one ------------------------- */
static enum omci_result me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask);

enum omci_result omcid_me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask)
{
	u16 held = me->held;
	enum omci_result r;
	if (new_data)
		me->held &= (u16)~attr_mask;
	r = me_update(ctx, mib, me, new_data, attr_mask);
	if (r != OMCI_MR_OK)
		me->held = held;
	if (r == OMCI_MR_OK && mib)
		omcid_mib_touch(mib, OMCID_CHG_NONE, me->class_id, me->instance, attr_mask);
	return r;
}

static enum omci_result me_update(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 attr_mask)
{
	const struct me_class *cls = me->cls;
	const u8 *d = new_data ? new_data : me->data;
	const struct omcid_lib_class *lib;
	u16 ds;
	enum omci_result r;
	if (!cls)
		return OMCI_MR_OK;
	ds = cls->data_size < OMCID_ME_DATA_MAX ? cls->data_size : (u16)OMCID_ME_DATA_MAX;
	/* a DERIVED class's appended attributes (the OEM's, omcid's class lacks them) are stored, never driven: the class's
	 * update never sees their bits, and a write of nothing else is stored without it */
	lib = cls->attrs ? omcid_persona_lib_of(cls) : NULL;
	if (lib && (attr_mask & lib->added)) {
		attr_mask &= (u16)~lib->added;
		if (!attr_mask) {
			if (new_data && new_data != me->data)
				memcpy(me->data, new_data, ds);
			return OMCI_MR_OK;
		}
	}
	if (cls->update_ex || (cls->tbl && cls->tbl->update)) {
		if (cls->update_ex)
			r = cls->update_ex(ctx, mib, me, d, attr_mask);
		else
			r = cls->tbl->update(ctx, mib, me, d, attr_mask) ? OMCI_MR_PROC_ERR : OMCI_MR_OK;
		if (r == OMCI_MR_OK && new_data && new_data != me->data)
			memcpy(me->data, new_data, ds);
		return r;
	}
	if (new_data && new_data != me->data) {
		u8 old[OMCID_ME_DATA_MAX];   /* on the stack: an update may itself update another ME */
		memcpy(old, me->data, ds);
		memcpy(me->data, new_data, ds);
		r = cls->update ? cls->update(ctx, mib, me) : OMCI_MR_OK;
		if (r != OMCI_MR_OK)
			memcpy(me->data, old, ds);
		return r;
	}
	return cls->update ? cls->update(ctx, mib, me) : OMCI_MR_OK;
}

enum omci_result omcid_me_validate(struct omci_ctx *ctx, struct mib *mib, const struct me *me, const u8 *data,
				   u16 *exec_mask)
{
	const struct me_class *cls = me->cls;
	if (!cls)
		return OMCI_MR_OK;
	if (cls->validate_ex)
		return cls->validate_ex(ctx, mib, me, data, exec_mask);
	return omcid_class_validate(cls) ? omcid_class_validate(cls)(mib, me, data, exec_mask) : OMCI_MR_OK;
}

void omcid_me_shutdown(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	const struct me_class *cls = me->cls;
	if (!cls)
		return;
	if (cls->shutdown_ex)
		cls->shutdown_ex(ctx, mib, me);
	else if (cls->shutdown)
		cls->shutdown(mib, me);
}

enum omci_result omcid_me_refresh(struct omci_ctx *ctx, struct mib *mib, struct me *me)
{
	if (me->flags & OMCI_ME_F_INACTIVE) {
		if (ctx && ctx->run.hook)
			ctx->run.hook(ctx, "update", me->class_id, me->instance);
		return OMCI_MR_OK;
	}
	return omcid_me_update(ctx, mib, me, NULL, omcid_me_drive_mask(mib, me->cls));
}

u16 omcid_me_hold(const struct mib *mib, struct me *me, u16 shuts)
{
	if (mib && mib->reset_in_progress && !(me->flags & OMCI_ME_F_INITIALIZED))
		me->held = shuts;   /* the build's own creation (one from the command line is somebody's word: driven) */
	return me->held;
}

static const struct me_attr *cls_attr(const struct me_class *cls, u8 n);

int omcid_me_attr_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *out, u32 size)
{
	const struct me_class *cls = me->cls;
	u8 data[OMCID_ME_DATA_MAX];
	if (!cls)
		return -1;
	for (u8 i = 0; i < cls->nattr; i++) {
		const struct me_attr *at = &cls->attrs[i];
		if (at->number != attr)
			continue;
		if (at->size != size)
			return -1;
		omcid_me_data_read(ctx, mib, me, data);
		memcpy(out, data + at->offset, size);
		return 0;
	}
	return -1;
}

int omcid_me_data_read(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 *data)
{
	const struct me_class *cls = me->cls;
	int rc = 0;
	if (ctx)
		omcid_uni_refresh_me(ctx, mib, me);
	memcpy(data, me->data, OMCID_ME_DATA_MAX);
	if (!cls)
		return 0;
	(void)omcid_equip_volatile_read(ctx, me, data, 0xFFFFu, false);
	if (cls->data_read)
		rc = cls->data_read(ctx, mib, me, data);
	omcid_persona_companion_present(mib, me, data);
	return rc;
}

enum omci_result omcid_me_getters_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				      struct omci_rsp *rsp)
{
	struct me tmp;
	u16 mask, failed = 0;
	u32 used = 0, max;
	if (req->content_len < 2 || !me->cls)
		return omci_generic_get(ctx, mib, me, req, rsp);
	mask = (u16)((u32)req->content[0] << 8 | req->content[1]);
	max = req->extended ? 1959u : OMCI_BASELINE_GET_VALUES_MAX;
	tmp = *me;
	for (u8 a = 1; a <= 16; a++) {
		const struct me_attr *at = cls_attr(me->cls, a);
		if (!(mask & (u16)(0x8000u >> (a - 1))))
			continue;
		if (at && used + at->size > max)   /* an attribute the class lacks: size 0, still read (omcid_get_read_count) */
			break;
		if (omcid_me_data_read(ctx, mib, me, tmp.data) != 0)
			failed |= (u16)(0x8000u >> (a - 1));
		else
			used += at ? at->size : 0u;
	}
	return omci_generic_get_failed(ctx, mib, &tmp, req, rsp, failed);
}

u32 omcid_get_read_count(const struct me *me, u16 mask, bool extended)
{
	u32 n = 0, used = 0;
	if (!me || !me->cls)
		return 0;
	for (u8 a = 1; a <= 16; a++) {
		const struct me_attr *at = NULL;
		if (!(mask & (0x8000u >> (a - 1))))
			continue;
		for (u8 i = 0; i < me->cls->nattr; i++)
			if (me->cls->attrs[i].number == a)
				at = &me->cls->attrs[i];
		if (at && !extended && used + at->size > OMCI_BASELINE_GET_VALUES_MAX)
			break;
		used += at ? at->size : 0u;
		n++;
	}
	return n;
}

static bool drive_valid_in(const struct omci_ctx *ctx, const struct omcid_model_class *mc, u16 class_id, u8 n);
/* the stock ONT's own facts come first — an attribute its class LACKS (class fact `absent`, or left out of its
 * restatement) is undefined for the OLT and the owner's read-out, one its class HAS (`present`, the restatement's set) is
 * defined at every OMCC version; any other attribute keeps the rule below. lc = the class fact in force (NULL = none) */
static bool attr_valid_in(const struct omci_ctx *ctx, const struct omcid_model_class *mc, const struct omcid_lib_class *lc,
			  u16 class_id, u8 n)
{
	if (lc && (lc->absent & omci_attr_bit(n)))
		return false;
	if (lc && (lc->present & omci_attr_bit(n)))
		return true;
	return drive_valid_in(ctx, mc, class_id, n);
}

static bool drive_valid_in(const struct omci_ctx *ctx, const struct omcid_model_class *mc, u16 class_id, u8 n)
{
	const struct omcid_model_attr *ma = omcid_model_attr(mc, n);
	if (!ma || (ma->omcc_mask & omcid_omcc_mask(ctx)))
		return true;
	if (class_id == 256 && n >= 10 && n <= 12 && omcid_onu_g_logical_any_omcc())
		return true;
	if (class_id == 310 && n == 6)
		return true;
	return false;
}

bool omcid_attr_valid(const struct omci_ctx *ctx, u16 class_id, u8 n)
{
	const struct me_class *pc = omcid_persona_class(class_id);
	return attr_valid_in(ctx, pc ? omcid_model_of(pc) : omcid_model_find(class_id), omcid_persona_class_fact(class_id),
			     class_id, n);
}

void omcid_attr_shown(const struct mib *mib, const struct me_class *cls, u8 n, struct omcid_attr_shown *out)
{
	const struct omcid_model_class *mc;
	const struct omcid_model_attr *ma;
	const struct omcid_lib_class *lc, *lu, *own;
	const struct me_attr *at = NULL;
	u16 bit, prop;
	bool supported;
	memset(out, 0, sizeof *out);
	if (!cls || n > 16)
		return;
	mc = omcid_model_of(cls);
	lc = omcid_persona_class_fact(cls->class_id);
	if (n == 0) {
		out->uploaded = !(mc && (mc->flags & (OMCID_MP_NO_UPLOAD | OMCID_MP_PM | OMCID_MP_PM_INTERNAL)));
		return;
	}
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			at = &cls->attrs[i];
	if (!at)
		return;
	own = omcid_persona_lib_of(cls);
	lu = own ? own : lc;
	bit = omci_attr_bit(n);
	ma = omcid_model_attr(mc, n);
	prop = ma ? ma->prop : (u16)((at->readable ? OMCID_AP_RD : 0u) | (at->writable ? OMCID_AP_WR : 0u) |
				     ((cls->sbc_mask & bit) ? OMCID_AP_SBC : 0u));
	supported = !(prop & OMCID_AP_NOT_SUPP) || (lc && (lc->present & bit));
	out->defined = supported && (!mib || attr_valid_in(mib->ctx, mc, lc, cls->class_id, n));
	out->readable = ((prop & OMCID_AP_RD) || (lc && (lc->rd_on & bit))) && !(lc && (lc->rd_off & bit));
	out->writable = ((prop & OMCID_AP_WR) || (lc && (lc->wr_on & bit))) && !(lc && (lc->wr_off & bit));
	out->set_by_create = ((prop & OMCID_AP_SBC) || (lc && (lc->sbc_on & bit))) && !(lc && (lc->sbc_off & bit));
	out->set_by_create = out->set_by_create && !(lc && (lc->absent & ~lc->unsupported & bit));
	out->held = lc && (lc->unsupported & bit);
	out->uploaded = !(prop & (OMCID_AP_TABLE | OMCID_AP_NO_UPLOAD)) && !(cls->tbl && (cls->tbl->tbl_mask & bit)) &&
			(!(prop & OMCID_AP_NOT_SUPP) || (lu && (lu->present & bit))) &&
			((prop & OMCID_AP_RD) || (lu && (lu->rd_on & bit))) && !(lu && (lu->rd_off & bit)) &&
			(((ma ? ma->omcc_mask : 0xffffu) & omcid_omcc_mask(mib ? mib->ctx : NULL)) || (lu && (lu->present & bit))) &&
			!(lu && ((lu->absent | lu->not_uploaded) & bit));
}

u16 omcid_me_valid_mask(const struct mib *mib, const struct me_class *cls)
{
	const struct omcid_model_class *mc;
	const struct omcid_lib_class *lc;
	u16 mask = 0;
	if (!cls)
		return 0;
	mc = omcid_model_of(cls);
	lc = omcid_persona_class_fact(cls->class_id);
	for (u8 i = 0; i < cls->nattr; i++)
		if (attr_valid_in(mib->ctx, mc, lc, cls->class_id, cls->attrs[i].number))
			mask |= (u16)(0x8000u >> (cls->attrs[i].number - 1));
	return mask;
}

u16 omcid_me_drive_mask(const struct mib *mib, const struct me_class *cls)
{
	const struct omcid_model_class *mc;
	const struct omcid_lib_class *lib;
	u16 mask = 0;
	if (!cls)
		return 0;
	mc = omcid_model_of(cls);
	lib = omcid_persona_lib_of(cls);
	for (u8 i = 0; i < cls->nattr; i++)
		if (!(lib && (lib->added & omci_attr_bit(cls->attrs[i].number))) &&   /* a derived class's are never driven */
		    drive_valid_in(mib->ctx, mc, cls->class_id, cls->attrs[i].number))
			mask |= (u16)(0x8000u >> (cls->attrs[i].number - 1));
	return mask;
}

/* An attribute the hardware does not follow yet (omcid_me_hold) counts too: the stored value written again must reach it */
u16 omcid_me_changed(const struct me *me, const u8 *data, u16 attr_mask)
{
	const struct me_class *cls = me->cls;
	const struct omcid_model_class *mc;
	u16 upd = 0;
	if (!cls)
		return 0;
	mc = omcid_model_of(cls);
	for (u8 i = 0; i < cls->nattr; i++) {
		const struct me_attr *at = &cls->attrs[i];
		const struct omcid_model_attr *ma = omcid_model_attr(mc, at->number);
		u16 bit = (u16)(0x8000u >> (at->number - 1));
		if (!(attr_mask & bit))
			continue;
		if ((ma && (ma->prop & OMCID_AP_TABLE)) || (cls->tbl && (cls->tbl->tbl_mask & bit)) || (me->held & bit) ||
		    memcmp(data + at->offset, me->data + at->offset, at->size))
			upd |= bit;
	}
	return upd;
}

enum omci_result mib_me_default_init(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	static const u8 zero[OMCID_ME_DATA_MAX];
	const struct me_class *cls = me->cls;
	const u8 *img = init_data ? init_data : zero;
	u16 mask;
	if (!cls)
		return OMCI_MR_OK;
	mask = omcid_me_drive_mask(mib, cls);   /* what the init drives is the module's rule, whatever the stock ONT presents */
	{
		u16 exec = 0;
		enum omci_result v = omcid_me_validate(ctx, mib, me, img, &exec);
		if (exec & mask) {
			mib->refusing = me;   /* the creation names the attributes (mib_me_create_ex) */
			mib->refused_exec = (u16)(exec & mask);
			return OMCI_MR_PARAM_ERR;
		}
		(void)v;
	}
	return omcid_me_update(ctx, mib, me, img, mask);   /* the commit (memcpy of the image) is the dispatcher's */
}

enum omci_result mib_me_init_patched(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data,
				     me_init_fn patch)
{
	const struct me_class *cls = me->cls;
	u16 ds = cls ? (cls->data_size < OMCID_ME_DATA_MAX ? cls->data_size : (u16)OMCID_ME_DATA_MAX) : 0;
	if (init_data)
		memcpy(me->data, init_data, ds);
	if (patch)
		patch(mib, me);
	return mib_me_default_init(ctx, mib, me, me->data);   /* validate + update the patched image (no second commit) */
}

struct me *mib_me_create_ex(struct omci_ctx *ctx, struct mib *m, u16 class_id, u16 instance, u32 flags,
			    const u8 *init_data, int *err)
{
	struct mib_class *c = class_slot(m, class_id);
	enum omci_result why = OMCI_MR_OK;
	struct me *me;
	int node;
	if (err)
		*err = 0;
	m->create_refused = 0;   /* set again below when THIS creation's validator refuses */
	m->refusing = NULL;
	if (!c) {
		if (err) *err = -8;          /* OMCI_ERROR_ME_NOT_SUPPORTED (class_entry_find) */
		return NULL;
	}
	node = me_alloc_node(m, c, instance, &why);
	if (node < 0) {
		if (err) *err = why == OMCI_MR_INSTANCE_EXISTS ? -10 : -4;
		return NULL;
	}
	me = &nd(m, node)->me;
	if (flags & OMCID_MECREATE_HIDDEN)
		me->flags |= OMCI_ME_F_NO_UPLOAD;
	if (flags & OMCID_MECREATE_NO_IF)
		me->flags |= OMCI_ME_F_NO_IF;   /* before the init, which reads it (omcid_me_uni.c iph_ifname) */
	if (!(flags & OMCID_MECREATE_ACTIVE)) {
		me->flags |= OMCI_ME_F_INACTIVE | OMCI_ME_F_INITIALIZED;
		if (ctx && ctx->run.hook)
			ctx->run.hook(ctx, "init", class_id, instance);
		me_link(m, c, node);
		return me;
	}
	if (me->cls) {
		enum omci_result r = me->cls->init_ex ? me->cls->init_ex(ctx, m, me, init_data)
						      : mib_me_default_init(ctx, m, me, init_data);
		if (r != OMCI_MR_OK) {
			/* the attributes THIS ME's validator refused — the record is keyed by the ME, so another
			 * ME's refusal (one the init created) is never named here — read before the shutdown and stored after it */
			u16 refused = m->refusing == me && r == OMCI_MR_PARAM_ERR ? m->refused_exec : 0;
			omcid_me_shutdown(ctx ? ctx : m->ctx, m, me);
			pool_free(m, node);
			m->create_refused = refused;
			m->refusing = NULL;
			if (err) *err = r == OMCI_MR_PARAM_ERR ? -7 : -1;
			return NULL;
		}
	}
	me->flags |= OMCI_ME_F_INITIALIZED;
	me_link(m, c, node);
	return me;
}

/* ---- register classes ---------------------------------------------------------------------------------------- */
/* NO MODEL THE LOADER ADMITS CAN COST THE MODULE A CLASS — the table holds a model's every class entry (one
 * table document's and the model's own, each possibly a number omcid lacks) beside the module's own */
_Static_assert(OMCID_MIB_CLASSES >= OMCID_LIB_TABLE_CLASSES_MAX + OMCID_LIB_CLASSES_MAX + OMCID_MODULE_CLASSES_MAX,
	       "the MIB's class table holds a model's every class beside the module's own");

static int mib_register_class(struct mib *m, const struct me_class *cls)
{
	u32 at = 0;
	if (!cls)
		return 0;
	while (at < m->nclass && m->classes[at].class_id < cls->class_id)
		at++;
	if (at < m->nclass && m->classes[at].class_id == cls->class_id)
		return 0;
	if (m->nclass >= OMCID_MIB_CLASSES)
		return -1;
	for (u32 i = m->nclass; i > at; i--)
		m->classes[i] = m->classes[i - 1];
	m->classes[at].class_id = cls->class_id;
	m->classes[at].cls = cls;
	m->classes[at].head = -1;
	m->nclass++;
	return 0;
}

static void mib_register_classes(struct mib *m)
{
	const struct me_class *pc;
	u32 lost = 0;
	m->nclass = 0;
	omcid_olt_build(m);         /* the live MIB, and the modes fixed on the kept OLT (before any class is picked) */
	omcid_persona_mib_bind();   /* the base these classes come from stays live until the next build */
	for (u32 i = 0; (pc = omcid_persona_class_at(i)) != NULL; i++)
		lost += mib_register_class(m, pc) != 0;
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		for (u32 i = 0; i < grp->nclasses; i++)
			if (!grp->classes[i]->persona_gated || omcid_persona_states(grp->classes[i]->class_id))   /* a capability */
				lost += mib_register_class(m, omcid_class_variant(grp->classes[i])) != 0;   /* ME 336's OMCC 0xA4 / 0xB4 layout */
	}
	for (u32 i = 0; i < omcid_model_nclasses; i++)
		lost += mib_register_class(m, omcid_model_classes[i].fallback) != 0;
	m->nclass_lost = lost;
	if (lost)
		omcid_oltreq_log(OMCID_LOG_ERR, "[omcid] The managed-entity class table is full (%u classes): %u classes were not "
				 "registered, and requests naming them are answered as for an unknown class.", (unsigned)OMCID_MIB_CLASSES,
				 (unsigned)lost);
}

static void mib_create_defaults(struct mib *m)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		for (u32 i = 0; i < grp->ndefault; i++)
			if (!omcid_class_is_capability(grp->default_ids[i]))
				mib_me_create(m, grp->default_ids[i], 0, NULL);
	}
}

/* a persona capability the MIB registered (its class stated by the persona in force) gets its default instance after the
 * template, the ONU's own (the stock ONT creates it itself: Nokia's ONT3Gpon at omciMgr's start); a template that holds it keeps
 * its own */
static void mib_create_capabilities(struct omci_ctx *ctx, struct mib *m)
{
	for (u32 g = 0; g < omcid_group_count(); g++) {
		const struct omcid_group *grp = omcid_group_at(g);
		for (u32 i = 0; i < grp->ndefault; i++) {
			u16 id = grp->default_ids[i];
			int err = 0;
			if (omcid_class_is_capability(id) && mib_class_lookup(m, id) && !mib_me_find(m, id, 0))
				(void)mib_me_create_ex(ctx, m, id, 0, OMCID_MECREATE_ACTIVE, NULL, &err);
		}
	}
}

/* ---- destroy / LCT / reset (DATA: see the file head) --------------------------------------------------------- */
/* every ME of one class; mib_me_delete_ex runs each one's shutdown (or omci_hook) under ctx */
static void class_drop_all(struct omci_ctx *ctx, struct mib *m, struct mib_class *c)
{
	while (c->head >= 0) {
		struct me *me = &nd(m, c->head)->me;
		(void)mib_me_delete_ex(ctx, m, me->class_id, me->instance);
	}
}

int mib_destroy_ex(struct omci_ctx *ctx, struct mib *m)
{
	/* the shutdown hooks run under the caller's context — the ones that delete a child (45 -> 46, 47 -> 79/48/49/50,
	 * 302 -> 303/304) reach it through m->ctx, so it is the caller's for the walk (as the dispatcher does) */
	struct omci_ctx *prev = m->ctx;
	if (ctx)
		m->ctx = ctx;
	m->teardown = true;
	for (u32 i = 0; i < omcid_vendor_class_order_n; i++) {
		struct mib_class *c = class_slot(m, omcid_vendor_class_order[i]);
		if (c)
			class_drop_all(ctx, m, c);
	}
	for (u32 i = 0; i < m->nclass; i++)
		class_drop_all(ctx, m, &m->classes[i]);
	m->teardown = false;
	m->ctx = prev;
	pool_trim(m);   /* every ME gone — the grown node chunks given back */
	omcid_groups_reset(ctx);
	return ctx ? omci_api_mib_destroy_tail(ctx) : 0;
}

/* the LCT ME: lct_port 0 -> -1; find the UNI index i whose LAN port
 * (portmap) is lct_port - 1; the LAST ME 11 instance (ascending) whose low byte is (i + 1) & 0xff gets an ME 83 */
int mib_lct_create(struct omci_ctx *ctx, struct mib *m)
{
	u8 lct, n, i;
	int inst = -1, err = 0;
	struct me *me = NULL;
	if (!ctx)
		return -1;
	lct = ctx->run.lct_port;
	if (lct == 0)
		return -1;
	n = ctx->portmap.cnt_lport;
	for (i = 0; i < n; i++) {
		if (i >= sizeof ctx->portmap.map)
			return -1;
		if (ctx->portmap.map[i] == (u8)(lct - 1))
			break;
	}
	if (i == n)
		return -1;
	for (me = mib_me_next(m, 11, NULL); me; me = mib_me_next(m, 11, me))
		if ((me->instance & 0xffu) == (u8)(i + 1))
			inst = me->instance;
	if (inst < 0)
		return -1;
	(void)mib_me_create_ex(ctx, m, 83, (u16)inst, OMCID_MECREATE_ACTIVE, NULL, &err);
	return err;
}

int mib_reset_ex(struct omci_ctx *ctx, struct mib *m, bool force)
{
	int rc = 0;
	omcid_notify_format_reset();
	omcid_mib_reset_noted(m, ctx && ctx->run.now_ms ? ctx->run.now_ms() : 0);
	m->reset_in_progress = true;
	omcid_retx_clear();
	omcid_dbg_mib_reset();
	if (force || m->mib_data_sync != 0 || m->copy_num == 0) {
		rc = mib_destroy_ex(ctx, m);
		if (rc == 0) {
			struct me *od;
			u8 org;
			omcid_accept_reset();   /* what the default policy stored for the OLT goes with its MIB */
			omcid_persona_record_reset();
			omcid_olt_build(m);     /* each MIB build fixes the modes on the kept OLT (the classes, the template) */
			mib_data_sync_set(m, 0);
			m->copy_num = 0;
			m->copy_expire_ms = 0;
			for (u32 i = 0; i < m->nclass; i++) {
				const struct me_class *b = omcid_persona_class_build(m->classes[i].class_id);
				if (b)
					m->classes[i].cls = b;
			}
			org = omcid_mib_origin(m, OMCID_ORIGIN_TEMPLATE);
			if (ctx && ctx->run.tmpl_load)
				rc = ctx->run.tmpl_load(ctx, m);
			else
				mib_create_defaults(m);
			od = mib_me_find(m, 2, 0);
			if (od)
				m->mib_data_sync = od->data[0];   /* the template's ONU data line ("2 0 0") */
			(void)omcid_mib_origin(m, OMCID_ORIGIN_ONU);           /* the LCT ME is the ONU's own */
			mib_create_capabilities(ctx, m);                       /* so is a persona capability's */
			if (ctx && ctx->run.lct_port != 0xFFu)
				(void)mib_lct_create(ctx, m);
			if (ctx)
				omcid_persona_companions_build(ctx, m);
			omcid_present_build(ctx, m);
			omcid_iphost_settle(ctx, m);
			(void)omcid_mib_origin(m, org);
			(void)mib_copy_ex(ctx, m);
			omcid_mib_built(m);
		}
	} else {
		omcid_mib_reset_kept(m);
	}
	m->reset_hint = 0;
	m->reset_in_progress = false;
	return rc;
}

int mib_init_ex(struct omci_ctx *ctx, struct mib *m)
{
	u32 gen = m->gen;
	mibx_release(m);   /* a previous build's grown parts (by address: nothing is read from the struct itself) */
	memset(m, 0, sizeof *m);
	m->gen = gen;
	m->reset_hint = gen ? OMCID_RESET_BY_REREGISTER : OMCID_RESET_BY_START;
	m->ctx = ctx;
	omcid_groups_reset(NULL);   /* drop every group's private state (ctx-held state is already empty at build) */
	mib_register_classes(m);
	return mib_reset_ex(ctx, m, true);
}

void mib_init(struct mib *m)
{
	(void)mib_init_ex(NULL, m);
}

void mib_reset(struct mib *m)
{
	(void)mib_reset_ex(NULL, m, true);
}

static struct mib_copy_entry *cp(const struct mib *m, u32 i)
{
	const struct mibx *x;
	if (i < OMCID_MIB_COPY_MAX)
		return (struct mib_copy_entry *)&m->copy[i];
	x = mibx(m, false);
	i -= OMCID_MIB_COPY_MAX;
	return x && (u64)(i + 1u) * sizeof(struct mib_copy_entry) <= x->copies.bytes ? (struct mib_copy_entry *)x->copies.p + i : NULL;
}

/* the grown upload entries given back (the snapshot cleared) */
static void copy_trim(struct mib *m)
{
	struct mibx *x = mibx(m, false);
	if (!x)
		return;
	omcid_rows_free(&x->copies);
	mibx_tidy(x);
}

/* THE END OF A SNAPSHOT'S COPY (rc: 0 = every ME the MIB uploads is in it). A copy that stopped half-way leaves NO snapshot: a part
 * of the MIB served as the whole would tell the OLT that the rest does not exist. The next upload copies again (copy_failed).
 * Said once until a copy succeeds: an OLT that gets no answer asks again */
static int copy_end(struct mib *m, int rc)
{
	if (rc) {
		m->copy_num = 0;
		m->copy_num_ext = 0;
		copy_trim(m);
		if (!m->copy_failed)
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] The MIB could not be copied for the OLT's upload (%d): MIB uploads "
					 "are not answered until a copy succeeds.", rc);
	}
	m->copy_failed = rc != 0;
	return rc;
}

static int copy_new_at(struct mib *m, u16 cls, u16 inst)
{
	struct mib_copy_entry *e;
	if (m->copy_num >= OMCID_MIB_COPY_MAX) {
		struct mibx *x = mibx(m, true);
		u32 need = (m->copy_num - OMCID_MIB_COPY_MAX + 1u) * (u32)sizeof(struct mib_copy_entry);
		if (!x || omcid_rows_fit(&x->copies, need, "MIB upload: an entry") != 0) {
			mibx_tidy(x);
			return -4;
		}
	}
	e = cp(m, m->copy_num);
	memset(e, 0, sizeof *e);
	e->class_id = cls;
	e->instance = inst;
	return (int)m->copy_num;
}

static const struct me_attr *cls_attr(const struct me_class *cls, u8 n)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static void me_image(struct omci_ctx *ctx, struct mib *m, const struct me *me, u8 *data)
{
	const struct me_class *cls = me->cls;
	memcpy(data, me->data, OMCID_ME_DATA_MAX);
	omcid_overlay_olt_image(me, data);   /* the OLT's own values, never the overlay's */
	if (me->class_id == 2)
		data[0] = m->mib_data_sync;
	(void)omcid_equip_volatile_read(ctx, me, data, 0xFFFFu, true);
	if (cls && cls->data_read)
		(void)cls->data_read(ctx, m, me, data);
	/* THE ACCESSOR's second place — the model's bytes of a module-made companion laid after the getters, as in
	 * omcid_me_data_read (omcid_persona.c THE MODULE'S OWN COMPANIONS) */
	omcid_persona_companion_present(m, me, data);
	omcid_present_over_upload(m, me, data);
	omcid_present_marker_upload(m, me, data);
}

static int img_copy(struct mib *m, u16 cls_id, u16 inst, const struct me_class *cls, const u8 *data, u32 *total)
{
	int cur = -1;
	u32 sum = 0;
	*total = 0;
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at = cls_attr(cls, n);
		struct omcid_attr_shown sh;
		if (!at)
			continue;
		omcid_attr_shown(m, cls, n, &sh);
		if (!sh.uploaded)
			continue;
		if (sum + at->size <= OMCID_MIB_COPY_VALUES) {
			if (cur < 0 && (cur = copy_new_at(m, cls_id, inst)) < 0)
				return cur;
		} else {
			if (sum == 0)
				continue;
			cp(m, (u32)cur)->nvalues = (u8)sum;
			*total += sum;
			m->copy_num++;
			if ((cur = copy_new_at(m, cls_id, inst)) < 0)
				return cur;
			sum = 0;
		}
		if (sum + at->size > OMCID_MIB_COPY_VALUES)
			return -1;
		memcpy(cp(m, (u32)cur)->values + sum, data + at->offset, at->size);
		cp(m, (u32)cur)->attr_mask |= (u16)(0x8000u >> (n - 1));
		sum += at->size;
	}
	if (cur >= 0) {
		cp(m, (u32)cur)->nvalues = (u8)sum;
		*total += sum;
	} else if (copy_new_at(m, cls_id, inst) < 0) {
		return -4;
	}
	m->copy_num++;
	return 0;
}

static int me_copy(struct omci_ctx *ctx, struct mib *m, const struct me *me, u32 *total)
{
	u8 data[OMCID_ME_DATA_MAX];
	me_image(ctx, m, me, data);
	return img_copy(m, me->class_id, me->instance, me->cls, data, total);
}

bool omcid_me_upload_held(struct mib *m, const struct me *me)
{
	if (me->flags & OMCI_ME_F_NO_UPLOAD)
		return true;
	if (omcid_persona_class_denied(me->class_id) && !omcid_persona_mib_alone(me->class_id))
		return true;
	if (omcid_persona_companion_hidden(m, me))
		return true;   /*... and so is a companion of the module's alone, at the instance (no row in
				* force gives it, its class decoded: omcid_persona.c THE MODULE'S OWN COMPANIONS) */
	return omcid_overlay_is_local(me->class_id, me->instance);   /* a LOCAL instance of the overlay (and the
								      * children of a local ME 47) */
}

bool omcid_me_uploaded(struct mib *m, const struct me *me)
{
	struct omcid_attr_shown cs;
	omcid_attr_shown(m, me->cls, 0, &cs);   /* the class's own entry through THE accessor */
	return cs.uploaded && !omcid_me_upload_held(m, me);
}

static const struct omcid_upload_plan *plan_in_force(void)
{
	const struct omcid_persona *d = omcid_persona_get();
	const struct omcid_profile *p = omcid_profile_get();
	int l = omcid_prof_role(p, OMCID_PK_MODEL), k;
	if (!d || !d->inst || !d->inst->nplans || l < 0)
		return NULL;
	k = omcid_mode_of(d);
	for (u32 i = 0; i < d->inst->nplans; i++) {
		const struct omcid_upload_plan *pl = &d->inst->plans[i];
		if ((!pl->modes || (k >= 0 && k < 8 && (pl->modes >> k & 1u))) &&
		    omcid_prof_in(p, OMCID_PF_INSTANCES, (u32)l, pl->evidence))
			return pl;
	}
	return NULL;
}

/* a record of the plan names (cls, inst) — whatever its kind, and whether or not the MIB holds the instance */
static int plan_copy(struct mib *m, u16 cls_id, u16 inst, const struct me_class *cls, const u8 *data,
		     const struct omcid_upload_rec *r)
{
	struct mib_copy_entry *e;
	int cur = copy_new_at(m, cls_id, inst);
	u32 sum = 0;
	if (cur < 0)
		return cur;
	e = cp(m, (u32)cur);
	for (u8 n = 1; n <= 16; n++) {
		const struct me_attr *at = (r->mask & omci_attr_bit(n)) ? cls_attr(cls, n) : NULL;
		const u8 *v;
		if (!at)
			continue;
		v = data + at->offset;
		for (u32 q = 0; r->kind == OMCID_UPR_VALUES && q + 2u <= r->len; q += 2u + r->body[q + 1u])
			if (r->body[q] == n && r->body[q + 1u] == at->size)
				v = r->body + q + 2u;
		if (sum + at->size > OMCID_MIB_COPY_VALUES)
			return -1;
		memcpy(e->values + sum, v, at->size);
		e->attr_mask |= omci_attr_bit(n);
		sum += at->size;
	}
	e->nvalues = (u8)sum;
	m->copy_num++;
	return 0;
}

/* the snapshot's extended-message count (copy_num_ext) over its entries: an ME's consecutive entries are one record of
 * (their values + 6) bytes, a record that would leave fewer than 1 byte of the budget opens a message — mib_copy_ex's own rule,
 * read off the entries as mib_upload_next_ext reads them */
static void copy_ext_count(struct mib *m)
{
	s32 rem = 0;
	m->copy_num_ext = 0;
	for (u32 i = 0; i < m->copy_num;) {
		u16 cls = cp(m, i)->class_id, inst = cp(m, i)->instance;
		s32 v = 6;
		while (i < m->copy_num && cp(m, i)->class_id == cls && cp(m, i)->instance == inst)
			v += cp(m, i++)->nvalues;
		if (rem - v < 1) {
			m->copy_num_ext++;
			rem = OMCID_EXT_UPLOAD_BUDGET;
		}
		rem -= v;
	}
}

static bool shown_uploaded(struct mib *m, const struct omcid_present_ent *e)
{
	if (e->kind != OMCID_PRESENT_SHOWN || e->hidden)
		return false;
	return !omcid_me_upload_held(m, &e->me);
}

static void snap_out(struct mib *m, const struct me *me, u32 first)
{
	if (!omcid_present_active())
		return;
	for (u32 i = first; i < m->copy_num; i++)
		omcid_present_snap(m, me, cp(m, i)->attr_mask, cp(m, i)->values, cp(m, i)->nvalues, &cp(m, i)->instance);
}

static void copy_sort(struct mib *m, u32 first)
{
	for (u32 i = first + 1u; i < m->copy_num; i++)
		for (u32 k = i; k > first && cp(m, k - 1u)->instance > cp(m, k)->instance; k--) {
			struct mib_copy_entry t = *cp(m, k - 1u);
			*cp(m, k - 1u) = *cp(m, k);
			*cp(m, k) = t;
		}
}

/* one instance of the class-ordered walk (the snapshot without a plan): rem counts the extended messages as the walk always did,
 * per instance */
static int walk_one(struct mib *m, u32 total, s32 *rem)
{
	s32 v = (s32)total + 6;
	if (*rem - v < 1) {
		m->copy_num_ext++;
		*rem = OMCID_EXT_UPLOAD_BUDGET;
	}
	*rem -= v;
	return 0;
}

static int walk_classes(struct omci_ctx *ctx, struct mib *m, s32 *rem)
{
	u32 j = 0, nt = omcid_present_count();
	for (u32 i = 0; i <= m->nclass; i++) {
		struct mib_class *c = i < m->nclass ? &m->classes[i] : NULL;
		struct omcid_attr_shown cs;
		int node;
		for (; j < nt && (!c || omcid_present_at(j)->me.class_id < c->class_id); j++) {
			const struct omcid_present_ent *e = omcid_present_at(j);
			u32 total;
			int rc;
			if (!shown_uploaded(m, e))
				continue;
			if ((rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)) != 0)
				return rc;
			(void)walk_one(m, total, rem);
		}
		if (!c)
			break;
		omcid_attr_shown(m, c->cls, 0, &cs);
		if (omcid_present_class_on(c->class_id)) {
			u32 c0 = m->copy_num;
			for (node = c->head; node >= 0; node = nd(m, node)->next) {
				struct me *me = &nd(m, node)->me;
				u32 total = 0, f0 = m->copy_num;
				int rc;
				if (!cs.uploaded)
					continue;
				if (omcid_present_internal(me)) {
					u8 d[OMCID_ME_DATA_MAX];
					if (ctx)
						omcid_uni_refresh_me(ctx, m, me);
					me_image(ctx, m, me, d);
					continue;
				}
				if (omcid_me_upload_held(m, me))
					continue;
				if (ctx)
					omcid_uni_refresh_me(ctx, m, me);
				if ((rc = me_copy(ctx, m, me, &total)) != 0)
					return rc;
				snap_out(m, me, f0);
				(void)walk_one(m, total, rem);
			}
			for (; j < nt && omcid_present_at(j)->me.class_id == c->class_id; j++) {
				const struct omcid_present_ent *e = omcid_present_at(j);
				u32 total = 0;
				int rc;
				if (!shown_uploaded(m, e))
					continue;
				if ((rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)) != 0)
					return rc;
				(void)walk_one(m, total, rem);
			}
			copy_sort(m, c0);
			continue;
		}
		for (node = c->head;;) {
			struct me *me = node >= 0 ? &nd(m, node)->me : NULL;
			const struct omcid_present_ent *e = j < nt && omcid_present_at(j)->me.class_id == c->class_id ?
							    omcid_present_at(j) : NULL;
			u32 total = 0;
			int rc;
			if (!me && !e)
				break;
			if (e && (!me || e->me.instance < me->instance)) {
				j++;
				if (!shown_uploaded(m, e))
					continue;
				if ((rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)) != 0)
					return rc;
				(void)walk_one(m, total, rem);
				continue;
			}
			node = nd(m, node)->next;
			if (!cs.uploaded || omcid_me_upload_held(m, me))
				continue;
			if (ctx)
				omcid_uni_refresh_me(ctx, m, me);
			{
				u32 f0 = m->copy_num;
				if ((rc = me_copy(ctx, m, me, &total)) != 0)
					return rc;
				snap_out(m, me, f0);
			}
			(void)walk_one(m, total, rem);
		}
	}
	return 0;
}

static u64 *g_ptag;
static u32 g_ptag_cap;
static bool ptag_set(struct mib *m, u32 first, u64 tag)
{
	if (m->copy_num > g_ptag_cap) {
		u32 cap = m->copy_num + 64u;
		u64 *t = realloc(g_ptag, cap * sizeof *t);
		if (!t)
			return false;
		g_ptag = t;
		g_ptag_cap = cap;
	}
	for (u32 i = first; i < m->copy_num; i++)
		g_ptag[i] = tag;
	return true;
}
#define PTAG_TAIL(cls, inst) (0x100000000ull | (u64)(cls) << 16 | (u64)(inst))

int mib_copy_plan(struct omci_ctx *ctx, struct mib *m, const struct omcid_upload_plan *pl)
{
	u8 data[OMCID_ME_DATA_MAX];
	int rc = 0;
	m->copy_num = 0;
	m->copy_num_ext = 0;
	m->copy_expire_ms = 0;
	for (u32 i = 0; i < pl->nrecs && !rc; i++) {   /* the RAW records */
		const struct omcid_upload_rec *r = &pl->recs[i];
		int cur;
		if (r->kind != OMCID_UPR_RAW)
			continue;
		if ((cur = copy_new_at(m, r->cls, r->inst)) < 0) {
			rc = cur;
			break;
		}
		memcpy(cp(m, (u32)cur)->values, r->body, r->len);
		cp(m, (u32)cur)->attr_mask = r->mask;
		cp(m, (u32)cur)->nvalues = r->len;
		m->copy_num++;
		rc = ptag_set(m, m->copy_num - 1u, i) ? 0 : -4;
	}
	for (u32 j = 0; !rc && omcid_present_at(j); j++) {
		const struct omcid_present_ent *e = omcid_present_at(j);
		bool named = false;
		if (!shown_uploaded(m, e))
			continue;
		for (u32 i = 0; i < pl->nrecs && !rc; i++) {
			const struct omcid_upload_rec *r = &pl->recs[i];
			u32 f0 = m->copy_num;
			if (r->cls != e->me.class_id || r->inst != e->me.instance)
				continue;
			named = true;   /* (a RAW record of it names it too: its bytes stand there, the instance is not uploaded twice) */
			if (r->kind != OMCID_UPR_RAW && !(rc = plan_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, r)))
				rc = ptag_set(m, f0, i) ? 0 : -4;
		}
		if (!named && !rc) {
			u32 f0 = m->copy_num, total = 0;
			if (!(rc = img_copy(m, e->me.class_id, e->me.instance, e->me.cls, e->me.data, &total)))
				rc = ptag_set(m, f0, PTAG_TAIL(e->me.class_id, e->me.instance)) ? 0 : -4;
		}
	}
	/* the MIB's MEs in the template's order */
	for (u32 k = 0; !rc && k < m->nclass; k++) {
		struct mib_class *c = &m->classes[k];
		struct omcid_attr_shown cs;
		omcid_attr_shown(m, c->cls, 0, &cs);
		for (int node = c->head; !rc && node >= 0; node = nd(m, node)->next) {
			struct me *me = &nd(m, node)->me;
			u16 shown = omcid_present_shown_id(me->class_id, me->instance);
			bool named = false;
			if (omcid_present_internal(me)) {
				if (cs.uploaded) {   /* (its getters, as without the model; its image dropped) */
					if (ctx)
						omcid_uni_refresh_me(ctx, m, me);
					me_image(ctx, m, me, data);
				}
				continue;
			}
			if (!omcid_me_uploaded(m, me))
				continue;
			if (ctx)
				omcid_uni_refresh_me(ctx, m, me);
			me_image(ctx, m, me, data);
			for (u32 i = 0; i < pl->nrecs && !rc; i++) {
				const struct omcid_upload_rec *r = &pl->recs[i];
				u32 f0 = m->copy_num;
				if (r->cls != me->class_id || r->inst != shown)
					continue;
				named = true;   /* (a RAW record names it too) */
				if (r->kind != OMCID_UPR_RAW && !(rc = plan_copy(m, me->class_id, me->instance, me->cls, data, r))) {
					snap_out(m, me, f0);   /* (a bound entity's record at its shown id, in its shown image) */
					rc = ptag_set(m, f0, i) ? 0 : -4;
				}
			}
			if (!named && !rc) {
				u32 f0 = m->copy_num, total = 0;
				if (!(rc = img_copy(m, me->class_id, me->instance, me->cls, data, &total))) {
					snap_out(m, me, f0);
					rc = ptag_set(m, f0, PTAG_TAIL(me->class_id, shown)) ? 0 : -4;
				}
			}
		}
	}
	if (rc)
		return copy_end(m, rc);
	for (u32 i = 1; i < m->copy_num; i++)   /* (stable: an ME's entries keep their order) */
		for (u32 k = i; k > 0 && g_ptag[k - 1u] > g_ptag[k]; k--) {
			struct mib_copy_entry t = *cp(m, k - 1u);
			u64 tt = g_ptag[k - 1u];
			*cp(m, k - 1u) = *cp(m, k);
			*cp(m, k) = t;
			g_ptag[k - 1u] = g_ptag[k];
			g_ptag[k] = tt;
		}
	copy_ext_count(m);
	return copy_end(m, 0);
}

int mib_copy_ex(struct omci_ctx *ctx, struct mib *m)
{
	s32 rem = 0;
	int rc;
	const struct omcid_upload_plan *pl = plan_in_force();
	omcid_present_upload_begin(ctx);
	if (pl) {
		rc = mib_copy_plan(ctx, m, pl);   /* the OEM's record list (none: the walk below, byte for byte) */
		omcid_present_upload_end();
		return rc;
	}
	m->copy_num = 0;
	m->copy_num_ext = 0;
	m->copy_expire_ms = 0;
	rc = walk_classes(ctx, m, &rem);
	if (!rc && omcid_present_active())
		copy_ext_count(m);
	omcid_present_upload_end();
	return copy_end(m, rc);
}

u32 mib_copy_latch(struct mib *m)
{
	(void)mib_copy_ex(NULL, m);
	return m->copy_num;
}

const struct mib_copy_entry *mib_copy_at(const struct mib *m, u32 index)
{
	return index < m->copy_num ? cp(m, index) : NULL;
}

void mib_copy_arm(struct omci_ctx *ctx, struct mib *m)
{
	m->copy_expire_ms = ctx && ctx->run.now_ms ? ctx->run.now_ms() + OMCID_COPY_TIMEOUT_MS : 0;
}

bool mib_copy_expire(struct mib *m, u64 now_ms)
{
	if (!m->copy_expire_ms || now_ms < m->copy_expire_ms)
		return false;
	m->copy_num = 0;
	m->copy_expire_ms = 0;
	copy_trim(m);   /* the grown entries given back with the snapshot */
	return true;
}

u32 mib_upload_next_ext(const struct mib *m, u16 seq, u8 *out, u32 cap)
{
	s32 rem = OMCID_EXT_UPLOAD_BUDGET;
	u32 msg = 0, o = 0, i = 0;
	if (m->copy_num == 0)
		return 0;
	while (i < m->copy_num) {
		u16 cls = cp(m, i)->class_id, inst = cp(m, i)->instance;
		u32 j = i, sum = 0;
		s32 size;
		while (j < m->copy_num && cp(m, j)->class_id == cls && cp(m, j)->instance == inst)
			sum += cp(m, j++)->nvalues;
		size = (s32)sum + 6;
		if (rem - size < 1) {
			if (msg == seq)
				return (u32)(OMCID_EXT_UPLOAD_BUDGET - rem);
			msg++;
			rem = OMCID_EXT_UPLOAD_BUDGET;
		}
		rem -= size;
		if (msg == seq && o + (u32)size <= cap) {
			u16 mask = 0;
			u32 vo = o + 6;
			for (u32 k = i; k < j; k++) {
				memcpy(out + vo, cp(m, k)->values, cp(m, k)->nvalues);
				vo += cp(m, k)->nvalues;
				mask |= cp(m, k)->attr_mask;
			}
			out[o] = (u8)(cls >> 8); out[o + 1] = (u8)cls;
			out[o + 2] = (u8)(inst >> 8); out[o + 3] = (u8)inst;
			out[o + 4] = (u8)(mask >> 8); out[o + 5] = (u8)mask;
			o += (u32)size;
		}
		i = j;
	}
	return msg == seq ? (u32)(OMCID_EXT_UPLOAD_BUDGET - rem) : 0;
}
