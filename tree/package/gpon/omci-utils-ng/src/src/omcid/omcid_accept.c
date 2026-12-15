/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_persona.h"
#include "omcid_asked.h"
#include "omcid_table.h"
#include "omcid_rows.h"   /* the store grows under the memory floor */
#include "base/base.h"
#include <string.h>

#define ACC_RAW      4u    /* layout-free writes kept per entry */
#define ACC_RAW_LEN  32u   /* bytes of one (a baseline Set carries 30) */
#define ACC_ROWS     16u   /* table rows kept per entry */
#define ACC_ROW_BYTES 384u
#define ACC_CLS      16u   /* classes with a table attribute in the store at once */

enum { ACC_FREE = 0, ACC_CREATED, ACC_CONFIGURED, ACC_HELD };

struct acc_raw { u16 mask; u8 len; u8 v[ACC_RAW_LEN]; };
struct acc_row { u8 attr, len; u16 off; };   /* a table row: its attribute, its bytes at rowb[off] */
struct acc_ent {
	u8 kind;
	u8 rec;                           /* RECORD ONLY: kept under a model's `success` rule — answers nothing */
	u8 nraw, nrows;
	u16 held;                         /* HELD: the attributes whose OLT value is in me.data */
	u16 rused;                        /* rowb bytes taken */
	struct me me;                     /* class_id, instance, cls (the layout; NULL = none), data */
	struct acc_raw raw[ACC_RAW];      /* no layout: the writes as sent, oldest first */
	struct acc_row rows[ACC_ROWS];    /* table rows, arrival order */
	u8 rowb[ACC_ROW_BYTES];
};
static struct omcid_rows g_store;     /* the entries (slot i at (struct acc_ent *)g_store.p + i; a zero slot is free) */
static u32 g_full;                    /* requests the store could not take (the memory floor: answered as omcid refuses) */

static u32 acc_cap(void) { return g_store.bytes / (u32)sizeof(struct acc_ent); }
static struct acc_ent *acc_at(u32 i) { return (struct acc_ent *)g_store.p + i; }

/* a class with a table attribute: the stand-in with the table framework wired to the stored rows */
static struct { u16 id; struct me_class c; struct omci_tbl_class t; } g_cls[ACC_CLS];
static u32 g_ncls;

static bool is_write(u8 a)
{
	return a == OMCI_ACT_CREATE || a == OMCI_ACT_DELETE || a == OMCI_ACT_SET || a == OMCI_ACT_SET_TABLE;
}

static bool is_probe(u8 a)
{
	return a == OMCI_ACT_GET || a == OMCI_ACT_GET_NEXT || a == OMCI_ACT_GET_CURRENT || a == OMCI_ACT_TEST;
}

static bool excepted(u16 cls)
{
	return cls == 2 || cls == 7 || cls == 256 || cls == 257;
}
bool omcid_accept_excepted(u16 cls) { return excepted(cls); }

/* ------------------------------------------------------------------------------ THE RESOURCE REFUSAL's cause
 * omcid_persona.h: marked by the driver seam (omci_api_issue / _optic / _fd), omcid_rows (the memory floor) and the
 * dispatcher (no room in the MIB); read by omcid_persona_answer for the frame the dispatcher began */
static u8 g_res;
static bool g_took;   /* this frame's write was KEPT by the store (omcid_accept_took) */
void omcid_resource_begin(void)
{
	g_res = OMCID_RES_NONE;
	g_took = false;   /* (the frame the dispatcher began: what the store keeps of it is said per frame too) */
}
void omcid_resource_mark(u8 cause)
{
	if (g_res == OMCID_RES_NONE)
		g_res = cause;
}
u8 omcid_resource_cause(void) { return g_res; }

void omcid_accept_reset(void)
{
	omcid_rows_free(&g_store);   /* emptied, the memory given back */
	/* the synthesized classes stay (their tables are rebuilt from the same model) */
}

/* the entry of (class, instance): rec 0 = one that ANSWERS (every answering path), 1 = a record-only one, 2 = either
 * (the record's readers) */
static struct acc_ent *acc_lookup(u16 cls, u16 inst, u8 rec)
{
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		struct acc_ent *e = acc_at(i);
		if (e->kind != ACC_FREE && e->me.class_id == cls && e->me.instance == inst && (rec == 2 || e->rec == rec))
			return e;
	}
	return NULL;
}

static struct acc_ent *acc_find(u16 cls, u16 inst)
{
	return acc_lookup(cls, inst, 0);
}

static void acc_drop(struct acc_ent *e)
{
	if (e)
		memset(e, 0, sizeof *e);
}

static u16 tbl_mask_of(u16 cls)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	u16 m = 0;
	for (u8 i = 0; mc && i < mc->nattr; i++)
		if (mc->attrs[i].prop & OMCID_AP_TABLE)
			m |= omci_attr_bit(mc->attrs[i].n);
	return m;
}

/* a layout's table attributes: the model's, and the layout's own (a class of the model's own: its entry's tables) */
static u16 layout_tm(const struct me_class *k, u16 cls)
{
	return (u16)(tbl_mask_of(cls) | (k && k->tbl ? k->tbl->tbl_mask : 0u));
}

enum omci_result omcid_accept_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap, u32 *size)
{
	const struct acc_ent *e = acc_find(me->class_id, me->instance);
	u32 n = 0;
	(void)ctx; (void)mib;
	for (u32 i = 0; e && i < e->nrows; i++) {
		if (e->rows[i].attr != attr)
			continue;
		if (n + e->rows[i].len > cap)
			return OMCI_MR_PROC_ERR;
		memcpy(buf + n, e->rowb + e->rows[i].off, e->rows[i].len);
		n += e->rows[i].len;
	}
	*size = n;
	return OMCI_MR_OK;
}

/* THE ONE LAYOUT of a class — the probe of an instance nobody created (fake_probe) and every entry of the
 * store: the model's store-only stand-in (a table class: its copy with the stored rows as the table), else the class entry in
 * force (omcid_persona_layout: the entry's own layout — its table read from the store by the class's own copy hook), else none */
static const struct me_class *acc_layout(u16 cls)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	const struct omcid_lib_class *lc;
	u16 tm;
	if (!mc || !mc->fallback) {
		lc = omcid_persona_layout(cls);
		return lc && lc->cls.attrs ? &lc->cls : NULL;
	}
	tm = tbl_mask_of(cls);
	if (!tm)
		return mc->fallback;
	for (u32 i = 0; i < g_ncls; i++)
		if (g_cls[i].id == cls && g_cls[i].c.attrs == mc->fallback->attrs)
			return &g_cls[i].c;
	if (g_ncls >= ACC_CLS)
		return mc->fallback;   /* (16 table classes at once: the rows read back as the stand-in's last one) */
	g_cls[g_ncls].id = cls;
	g_cls[g_ncls].c = *mc->fallback;
	g_cls[g_ncls].t.tbl_mask = tm;
	g_cls[g_ncls].t.copy = omcid_accept_tbl_copy;
	g_cls[g_ncls].c.tbl = &g_cls[g_ncls].t;
	return &g_cls[g_ncls++].c;
}

static void acc_image(struct me *me)
{
	memset(me->data, 0, sizeof me->data);
	(void)omcid_persona_image_of(omcid_persona_class_fact(me->class_id), me->cls, me->class_id, me->instance, 0,
				     me->data);
}

/* a free slot, else the store grows by one slot (omcid_rows doubles the mapping; the new slots are zero = free) */
static struct acc_ent *acc_new(u16 cls, u16 inst, u8 kind)
{
	struct acc_ent *e = NULL;
	u32 n = acc_cap();
	for (u32 i = 0; i < n && !e; i++)
		if (acc_at(i)->kind == ACC_FREE)
			e = acc_at(i);
	if (!e) {
		if (omcid_rows_fit(&g_store, (n + 1u) * (u32)sizeof *e, "the store of the OLT's requests the module keeps") != 0) {
			g_full++;
			return NULL;
		}
		e = acc_at(n);
	}
	memset(e, 0, sizeof *e);
	e->kind = kind;
	e->me.class_id = cls;
	e->me.instance = inst;
	e->me.cls = acc_layout(cls);
	e->me.origin = OMCID_ORIGIN_OLT;
	if (e->me.cls)
		acc_image(&e->me);
	return e;
}

static void raw_add(struct acc_ent *e, u16 mask, const u8 *v, u32 len);
static bool acc_write(struct mib *mib, struct acc_ent *e, const struct omci_msg *m, struct omci_rsp *rsp);

/* THE RECORD's two kinds (ONE way under every profile that answers the write done) — a Create the module could not carry
 * out: the instance the stock ONT holds (acc_new's image), the Create's content over it; a class with no layout keeps the content
 * as sent (mask 0). NULL = no room (the memory floor) */
static struct acc_ent *rec_created(const struct omci_msg *m)
{
	struct acc_ent *e = acc_new(m->class_id, m->instance, ACC_CREATED);
	if (!e)
		return NULL;
	if (e->me.cls)
		dp_sbc_parse(e->me.cls, m, e->me.data);
	else if (m->content_len)
		raw_add(e, 0, m->content, m->content_len);   /* (mask 0: the set-by-create values, kept for the record) */
	return e;
}

/* ... a Set / Set table of an instance the module does not have, written into `had` (the entry of that id already there) or a new
 * CONFIGURED entry: 1 kept (*out the entry), 0 no room (the memory floor), -1 the class refuses those attributes (rsp holds its
 * answer, 9 — a new entry is given back) */
static int rec_configured(struct mib *mib, const struct omci_msg *m, struct acc_ent *had, struct omci_rsp *rsp, struct acc_ent **out)
{
	struct acc_ent *e = had ? had : acc_new(m->class_id, m->instance, ACC_CONFIGURED);
	*out = NULL;
	if (!e)
		return 0;
	if (!acc_write(mib, e, m, rsp)) {
		if (e != had)
			acc_drop(e);
		return -1;
	}
	*out = e;
	return 1;
}

static void row_add(struct acc_ent *e, u8 attr, const u8 *v, u32 len)
{
	for (u32 i = 0; i < e->nrows; i++)
		if (e->rows[i].attr == attr && e->rows[i].len == len && !memcmp(e->rowb + e->rows[i].off, v, len))
			return;   /* the same row again: kept once */
	if (e->nrows >= ACC_ROWS || len > 255u || e->rused + len > ACC_ROW_BYTES)
		return;   /* (past the entry's rows: answered, not kept — the store's bound) */
	e->rows[e->nrows].attr = attr;
	e->rows[e->nrows].len = (u8)len;
	e->rows[e->nrows].off = e->rused;
	memcpy(e->rowb + e->rused, v, len);
	e->rused = (u16)(e->rused + len);
	e->nrows++;
}

static void raw_add(struct acc_ent *e, u16 mask, const u8 *v, u32 len)
{
	if (len > ACC_RAW_LEN)
		len = ACC_RAW_LEN;
	if (e->nraw >= ACC_RAW) {
		memmove(&e->raw[0], &e->raw[1], sizeof e->raw[0] * (ACC_RAW - 1));
		e->nraw = ACC_RAW - 1;
	}
	e->raw[e->nraw].mask = mask;
	e->raw[e->nraw].len = (u8)len;
	memcpy(e->raw[e->nraw].v, v, len);
	e->nraw++;
}

/* the attribute numbers a Set table's rows (extended, action 29: mask + rows) and a Set carry, written into an entry with a
 * layout: the table rows kept, every other attribute into me.data. false = the class refuses the attributes (a read-only,
 * undefined or unsupported one: omcid_set_front's 9) — rsp then holds that answer */
static bool acc_write(struct mib *mib, struct acc_ent *e, const struct omci_msg *m, struct omci_rsp *rsp)
{
	u8 stage[OMCID_ME_DATA_MAX];
	u16 mask, tm;
	enum omci_result res = OMCI_MR_OK;
	if (!e->me.cls) {
		if (m->content_len < 2)
			return false;
		raw_add(e, m->action == OMCI_ACT_CREATE ? 0 : get_be16(m->content), m->content + 2, m->content_len - 2u);
		return true;
	}
	if (m->action == OMCI_ACT_SET_TABLE) {
		const struct me_attr *at;
		u8 n = 0;
		if (m->content_len < 2)
			return false;
		mask = get_be16(m->content);
		for (u8 k = 1; k <= 16; k++)
			if (mask & omci_attr_bit(k))
				n = n ? 0xff : k;
		at = (n && n != 0xff) ? omci_tbl_attr(e->me.cls, n) : NULL;
		if (!at || !(layout_tm(e->me.cls, e->me.class_id) & omci_attr_bit(n)) || !at->size)
			return false;
		for (u32 off = 2; off + at->size <= m->content_len; off += at->size)
			row_add(e, n, m->content + off, at->size);
		return true;
	}
	if (!omcid_set_front(mib, &e->me, m, rsp, &mask, stage, &res))
		return false;
	tm = layout_tm(e->me.cls, e->me.class_id);
	for (u8 i = 0; i < e->me.cls->nattr; i++) {
		const struct me_attr *at = &e->me.cls->attrs[i];
		u16 bit = omci_attr_bit(at->number);
		if (!(mask & bit))
			continue;
		if (tm & bit)
			row_add(e, at->number, stage + at->offset, at->size);
		else
			memcpy(e->me.data + at->offset, stage + at->offset, at->size);
	}
	return true;
}

/* the result omcid's own path answers a request on a stored entry (the record's `result`): the instance is absent */
static u8 own_result(struct mib *mib, u16 cls)
{
	return mib_class_lookup(mib, cls) ? (u8)OMCI_MR_UNKNOWN_ME_INST : (u8)OMCI_MR_UNKNOWN_ME;
}

/* a success as the class's own handler answers it (G.988 11.2: Create = result + execution mask; Set = result + optional +
 * execution masks; Delete / Set table = the result) */
static void ok_rsp(struct omci_rsp *rsp, u8 action)
{
	memset(rsp->content, 0, rsp->clen);
	rsp->clen = 0;
	rsp->overflow = false;
	if (action == OMCI_ACT_SET) {
		omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);
		return;
	}
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	if (action == OMCI_ACT_CREATE)
		omci_rsp_put_be16(rsp, 0);
}

/* a Get of a stored entry with no layout: the newest write naming exactly these attributes, if no later one changed part of
 * them; else 0 and no attribute */
static void raw_get(const struct acc_ent *e, const struct omci_msg *m, struct omci_rsp *rsp)
{
	static const u8 pad[OMCI_BASELINE_GET_VALUES_MAX];
	u16 mask = m->content_len >= 2 ? get_be16(m->content) : 0;
	const struct acc_raw *hit = NULL;
	u32 n = 0;
	for (u32 i = e->nraw; i-- > 0;) {
		if (e->raw[i].mask == mask && mask) {
			hit = &e->raw[i];
			break;
		}
		if (e->raw[i].mask & mask)
			break;   /* a newer write changed part of them: their values are not known one by one */
	}
	if (hit)
		n = m->extended ? hit->len : (hit->len < OMCI_BASELINE_GET_VALUES_MAX ? hit->len : OMCI_BASELINE_GET_VALUES_MAX);
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	omci_rsp_put_be16(rsp, hit ? mask : 0);
	if (m->extended) {
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, 0);
		if (hit)
			omci_rsp_put_bytes(rsp, hit->v, n);
	} else {
		if (hit)
			omci_rsp_put_bytes(rsp, hit->v, n);
		omci_rsp_put_bytes(rsp, pad, OMCI_BASELINE_GET_VALUES_MAX - n);
		omci_rsp_put_be16(rsp, 0);
		omci_rsp_put_be16(rsp, 0);
	}
}

static bool acc_takes(struct mib *mib, const struct omci_msg *m)
{
	const struct me_class *k;
	if (!omcid_persona_replaces_policy())
		return true;   /* the default policy: every request it answers (below) */
	if (!omcid_persona_row_unheld(mib, m->class_id, m->instance))
		return false;
	k = mib_class_lookup(mib, m->class_id);
	return !k || omcid_accept_unheld_answer(k, m->action) == 0xff;
}

/* a Get of a stored or probed instance laid out (me->cls), the mask cut to cut: its table framework's or the generic Get */
static void acc_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *m, struct omci_rsp *rsp, u16 cut)
{
	struct omci_msg cm = *m;
	u8 cc[OMCI_EXT_CONTENT_MAX];
	if (m->content_len >= 2 && m->content_len <= sizeof cc) {
		memcpy(cc, m->content, m->content_len);
		set_be16(cc, cut);
		cm.content = cc;
	}
	if (me->cls->tbl)
		(void)omci_tbl_get(ctx, mib, me, &cm, rsp);
	else
		(void)omci_generic_get(ctx, mib, me, &cm, rsp);
}

/* ------------------------------------------------------------------------------- before the dispatch: the store */
bool omcid_accept_serve(struct omci_ctx *ctx, struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp)
{
	struct acc_ent *e;
	/* (an OLT Create of an id the record holds under a model — the module tries it, its class's own answer; carried out, the
	 * module holds the instance and the record of it is over; refused, omcid_accept_record records it again) */
	if (mib && m && m->action == OMCI_ACT_CREATE)
		acc_drop(acc_lookup(m->class_id, m->instance, 1));
	if (!mib || !m || !rsp || !acc_takes(mib, m))
		return false;
	e = acc_find(m->class_id, m->instance);
	if (!e || e->kind == ACC_HELD)
		return false;
	switch (m->action) {
	case OMCI_ACT_CREATE:
		if (e->kind == ACC_CREATED) {
			omci_rsp_put_u8(rsp, (u8)OMCI_MR_INSTANCE_EXISTS);   /* the OLT created it: G.988's answer to a second Create */
			omci_rsp_put_be16(rsp, 0);
			return true;
		}
		acc_drop(e);   /* configured, never created: the module tries the Create (refused again -> stored as CREATED) */
		return false;
	case OMCI_ACT_DELETE:
		omcid_persona_note(m, own_result(mib, m->class_id));
		acc_drop(e);
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
		mib_data_sync_bump(mib);
		return true;
	case OMCI_ACT_SET:
	case OMCI_ACT_SET_TABLE:
		if (omcid_persona_replaces_policy()) {
			struct omci_rsp scratch;
			memset(&scratch, 0, sizeof scratch);
			if (!acc_write(mib, e, m, &scratch))
				return false;
		} else if (!acc_write(mib, e, m, rsp)) {
			return true;
		}
		omcid_persona_note(m, own_result(mib, m->class_id));
		ok_rsp(rsp, m->action);
		mib_data_sync_bump(mib);
		return true;
	case OMCI_ACT_GET:
	case OMCI_ACT_GET_CURRENT:
	case OMCI_ACT_GET_NEXT:
		/* created OR set by the OLT — the stored values read back (a request answered done is never then
		 * reported absent); a PROBE of what nobody created or set has no entry and never reaches here */
		if (e->kind != ACC_CREATED && e->kind != ACC_CONFIGURED)
			return false;
		if (!e->me.cls) {
			if (m->action == OMCI_ACT_GET_NEXT) {
				omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);   /* no table is known of it */
				return true;
			}
			raw_get(e, m, rsp);
			return true;
		}
		if (m->action == OMCI_ACT_GET_NEXT && e->me.cls->tbl)
			(void)omci_tbl_get_next(ctx, mib, &e->me, m, rsp);
		else if (m->action == OMCI_ACT_GET_NEXT)
			omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);
		else if (m->action == OMCI_ACT_GET && m->content_len >= 2)
			acc_get(ctx, mib, &e->me, m, rsp,
				omcid_persona_replaces_policy() ? omcid_persona_get_mask(mib, &e->me, get_be16(m->content))
								: get_be16(m->content));
		else if (m->action == OMCI_ACT_GET && e->me.cls->tbl)
			(void)omci_tbl_get(ctx, mib, &e->me, m, rsp);
		else
			(void)omci_generic_get(ctx, mib, &e->me, m, rsp);
		return true;
	default:
		return false;   /* Test and the rest: as today */
	}
}

/* ------------------------------------------------------------------- after the handler: an ME the module HAS */
bool omcid_accept_after(struct mib *mib, struct me *me, const struct omci_msg *m, struct omci_rsp *rsp)
{
	struct acc_ent *e;
	bool read = false;
	if (omcid_persona_replaces_policy() || !mib || !me || !m || !rsp || !rsp->clen)
		return false;
	e = acc_find(m->class_id, m->instance);
	if (!e || e->kind != ACC_HELD)
		return false;
	if (rsp->content[0] != OMCI_MR_OK)
		return false;
	if (m->action == OMCI_ACT_DELETE) {
		acc_drop(e);   /* the ME is gone: what was held with it too */
		return false;
	}
	if ((m->action == OMCI_ACT_SET) && m->content_len >= 2) {
		e->held &= (u16)~get_be16(m->content);   /* the class took these values now: they are the module's again */
		if (!e->held && !e->nrows)
			acc_drop(e);
		return false;
	}
	if (m->action == OMCI_ACT_GET && me->cls) {
		/* the held values in the answer, attribute by attribute (a table attribute in it: left as the class answered) */
		u16 am = get_be16(rsp->content + 1), tm = layout_tm(me->cls, m->class_id);
		u32 off = m->extended ? 7u : 3u;
		if (am & tm)
			return false;
		for (u8 n = 1; n <= 16; n++) {
			const struct me_attr *at;
			if (!(am & omci_attr_bit(n)))
				continue;
			at = omci_tbl_attr(me->cls, n);
			if (!at || off + at->size > rsp->clen)
				return read;
			if (e->held & omci_attr_bit(n)) {
				memcpy(rsp->content + off, e->me.data + at->offset, at->size);
				read = true;
			}
			off += at->size;
		}
	}
	return read;
}

/* the stock ONT's documented refusal of this request (omcid_persona_refusal: the device's or the stack's row) — the
 * OEM's own result where the row states one (the answer rewritten: that result, every other content byte 0), else omcid's
 * own answer stands. true = rewritten */
static bool oem_refusal(const struct omcid_refusal_row *r, struct omci_rsp *rsp)
{
	if (r->result < 0 || !rsp->clen)
		return false;
	memset(rsp->content, 0, rsp->clen);
	rsp->content[0] = (u8)r->result;
	return true;
}

static bool oem_absent(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp, u8 res)
{
	if (omcid_persona_slot(OMCID_POL_ABSENT_INSTANCE) != OMCID_AI_5 || m->action == OMCI_ACT_CREATE ||
	    (res != OMCI_MR_UNKNOWN_ME && res != OMCI_MR_UNKNOWN_ME_INST))
		return false;
	if (!omcid_persona_instances_closed(mib, m->class_id, m->instance))
		return false;
	memset(rsp->content, 0, rsp->clen);
	rsp->content[0] = (u8)OMCI_MR_UNKNOWN_ME_INST;
	return true;
}

static bool fake_probe(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp, u8 res)
{
	static const struct acc_ent none;
	const struct omcid_refusal_row *row;
	struct me tmp;
	if ((res != OMCI_MR_UNKNOWN_ME && res != OMCI_MR_UNKNOWN_ME_INST) || excepted(m->class_id))
		return false;
	if ((row = omcid_persona_refusal(m->class_id, m->action)) != NULL)
		return oem_refusal(row, rsp);
	if (!omcid_persona_known(m->class_id))
		return false;   /* the stock ONT lacks the class (its class set, model / maker evidence): omcid's answer */
	if (oem_absent(mib, m, rsp, res))
		return true;    /* the stock ONT has the class, not the instance: 5 */
	memset(&tmp, 0, sizeof tmp);
	tmp.class_id = m->class_id;
	tmp.instance = m->instance;
	tmp.cls = acc_layout(m->class_id);
	acc_image(&tmp);
	tmp.origin = OMCID_ORIGIN_OLT;
	memset(rsp->content, 0, rsp->clen);
	rsp->clen = 0;
	rsp->overflow = false;
	if (m->action == OMCI_ACT_TEST || (!tmp.cls && m->action == OMCI_ACT_GET_NEXT))
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_OK);
	else if (!tmp.cls)
		raw_get(&none, m, rsp);
	else if (m->action == OMCI_ACT_GET_NEXT && tmp.cls->tbl)
		(void)omci_tbl_get_next(NULL, mib, &tmp, m, rsp);
	else if (m->action == OMCI_ACT_GET_NEXT)
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);   /* no table attribute: as an existing ME answers (G.988) */
	else {
		u16 keep = 0, valid = omcid_me_valid_mask(mib, tmp.cls), asked = m->content_len >= 2 ? get_be16(m->content) : 0;
		bool held = omcid_persona_replaces_policy();
		for (u8 i = 0; !held && i < tmp.cls->nattr; i++) {
			u16 bit = omci_attr_bit(tmp.cls->attrs[i].number);
			struct omcid_attr_shown sh;   /* what the OLT is shown */
			omcid_attr_shown(mib, tmp.cls, tmp.cls->attrs[i].number, &sh);
			if (sh.readable && (valid & bit))
				keep |= bit;
		}
		acc_get(NULL, mib, &tmp, m, rsp, held ? omcid_persona_get_mask(mib, &tmp, asked) : asked & keep);
	}
	omcid_persona_note(m, res);
	return true;
}

/* ------------------------------------------------------------------ the answer: a refused configuration request */
bool omcid_accept_answer(struct mib *mib, const struct omci_msg *m, struct omci_rsp *rsp)
{
	u8 res;
	struct me *real;
	struct acc_ent *e = NULL;
	struct omci_rsp scratch;
	if (!mib || !m || !rsp || !rsp->clen || !acc_takes(mib, m))
		return false;
	res = rsp->content[0];
	if (is_probe(m->action))
		return fake_probe(mib, m, rsp, res);   /* assume the stock ONT has it */
	if (!is_write(m->action))
		return false;
	/* kept: success; "instance exists" (the OLT's view and the module's agree it is there); "device busy" (the OLT retries) */
	if (res == OMCI_MR_OK || res == OMCI_MR_INSTANCE_EXISTS || res == OMCI_MR_DEVICE_BUSY || excepted(m->class_id))
		return false;
	/* the stock ONT's documented refusal (its own result, or omcid's), and a class it lacks: never stored */
	{
		const struct omcid_refusal_row *row = omcid_persona_refusal(m->class_id, m->action);
		if (row)
			return oem_refusal(row, rsp);
		if (!omcid_persona_known(m->class_id))
			return false;
		if (oem_absent(mib, m, rsp, res))
			return true;   /* a Set / Delete / Set table of an instance the stock ONT lacks: 5, nothing stored */
	}
	/* the instance the dispatcher saw: absent for 4 / 5 (a LOCAL overlay instance answers as absent too) */
	real = (res == OMCI_MR_UNKNOWN_ME || res == OMCI_MR_UNKNOWN_ME_INST) ? NULL : mib_me_find(mib, m->class_id, m->instance);
	memset(&scratch, 0, sizeof scratch);
	switch (m->action) {
	case OMCI_ACT_DELETE:
		if (real)
			return false;   /* the module still holds and runs it: a success would part the OLT's view from it */
		break;              /* nothing there: the state the OLT asked for holds */
	case OMCI_ACT_CREATE:
		if (real)
			return false;
		if (!(e = rec_created(m)))
			return false;
		break;
	default:   /* Set / Set table */
		if (real) {
			u8 stage[OMCID_ME_DATA_MAX];
			u16 mask, fail, tm;
			enum omci_result r2 = OMCI_MR_OK;
			if (m->action == OMCI_ACT_SET_TABLE)
				break;   /* a row the class refused on an ME it has: answered done, kept in the record (its table answers
				          * what the module holds) */
			if (!real->cls || !omcid_set_front(mib, real, m, &scratch, &mask, stage, &r2))
				return false;
			fail = mask;
			if (res == OMCI_MR_ATTR_FAILED && rsp->clen >= 5 && (get_be16(rsp->content + 1) | get_be16(rsp->content + 3)))
				fail = mask & (u16)(get_be16(rsp->content + 1) | get_be16(rsp->content + 3));
			tm = layout_tm(real->cls, m->class_id);
			fail &= (u16)~tm;      /* a table row: answered done, kept in the record only */
			if (fail) {
				e = acc_find(m->class_id, m->instance);
				if (!e && !(e = acc_new(m->class_id, m->instance, ACC_HELD)))
					return false;
				for (u8 i = 0; i < real->cls->nattr; i++) {
					const struct me_attr *at = &real->cls->attrs[i];
					if (fail & omci_attr_bit(at->number))
						memcpy(e->me.data + at->offset, stage + at->offset, at->size);
				}
				e->held |= fail;
			}
			break;
		}
		{
			/* (an entry of this id already: a LOCAL overlay instance answers the OLT as absent, so its Sets come here
			 * each time rather than through omcid_accept_serve) */
			struct acc_ent *had = acc_find(m->class_id, m->instance);
			int k = rec_configured(mib, m, had && had->kind == ACC_CONFIGURED ? had : NULL, &scratch, &e);
			if (k == 0)
				return false;
			if (k < 0) {
				if (!scratch.clen)
					return false;
				/* the class refuses those attributes even where it exists (9): the answer an existing ME gives */
				memcpy(rsp->content, scratch.content, scratch.clen);
				rsp->clen = scratch.clen;
				rsp->overflow = false;
				omcid_persona_note(m, res);
				return true;
			}
		}
		break;
	}
	ok_rsp(rsp, m->action);
	mib_data_sync_bump(mib);   /* a request answered done counts as one carried out (G.988 MIB data sync) */
	omcid_persona_note(m, res);
	g_took = e != NULL;
	return true;
}

bool omcid_accept_took(void) { return g_took; }

bool omcid_accept_answers_done(u16 cls, u8 action)
{
	u8 u = omcid_persona_unsupported();
	if (u == OMCID_UNSUP_SUCCESS)
		return true;
	if (u != OMCID_UNSUP_DEFAULT || excepted(cls))
		return false;
	return !omcid_persona_refusal(cls, action) && omcid_persona_known(cls);
}

/* THE RECORD UNDER A MODEL'S OWN `success` RULE — omcid_persona_answer has answered the OLT's write 0 (the
 * rule's answer, untouched here); what the default policy would have recorded of it is recorded, RECORD ONLY (acc_ent.rec: it
 * answers nothing, the file's head). res = the result the module's own path gave. The same cases as the default policy's record:
 * a write the module refused (not 0, 7 or 6), of a class outside the exceptions, that no resource refusal ended (the owner's
 * refused[] is that one's record), on what the module does NOT hold (a Create it could not carry out: CREATED; a Set / Set table
 * of an absent instance: CONFIGURED, into the record of that id if one is there; a Delete: the record of that id goes — the state
 * the OLT asked for holds). An ME the module holds is the module's: its refused values are an answer of the default policy
 * (HELD), never the record. A growth the memory floor refuses records nothing and leaves the frame's resource cause as it was. */
void omcid_accept_record(struct mib *mib, const struct omci_msg *m, u8 res)
{
	struct acc_ent *e = NULL, *had;
	struct omci_rsp scratch;
	const u32 full = g_full;
	if (!mib || !m || !is_write(m->action) || res == OMCI_MR_OK || res == OMCI_MR_INSTANCE_EXISTS || res == OMCI_MR_DEVICE_BUSY ||
	    excepted(m->class_id) || g_res != OMCID_RES_NONE)
		return;
	if (res != OMCI_MR_UNKNOWN_ME && res != OMCI_MR_UNKNOWN_ME_INST && mib_me_find(mib, m->class_id, m->instance))
		return;
	had = acc_lookup(m->class_id, m->instance, 1);
	memset(&scratch, 0, sizeof scratch);
	switch (m->action) {
	case OMCI_ACT_DELETE:
		acc_drop(had);
		return;
	case OMCI_ACT_CREATE:
		acc_drop(had);   /* (a Create of an id recorded before: the record starts again from it) */
		e = rec_created(m);
		break;
	default:
		(void)rec_configured(mib, m, had, &scratch, &e);
		break;
	}
	/* (g_took stays false: the ledger, omcid_asked.c, says how the OLT was ANSWERED — `as_oem`, the model's rule —, and the record
	 * answers nothing; its `kept` is the default policy's answer from the store) */
	if (e)
		e->rec = 1;
	/* a growth the floor refused: no cause for this frame (entered with none) and no request the store "could not take" — the
	 * OLT's request was answered by the rule (the memory warning omcid_rows logs once stays: the owner's) */
	g_res = OMCID_RES_NONE;
	g_full = full;
}

/* the tests: the record's entry of (class, instance) under any profile — 0 none, 1 created, 2 configured (a HELD entry,
 * an answer of the default policy, reads 0) — and *rec whether it is record only */
int omcid_accept_recorded(u16 cls, u16 inst, bool *rec)
{
	const struct acc_ent *e = acc_lookup(cls, inst, 2);
	if (rec)
		*rec = e && e->rec;
	return e && (e->kind == ACC_CREATED || e->kind == ACC_CONFIGURED) ? e->kind : 0;
}

u8 omcid_accept_unheld_answer(const struct me_class *k, u8 action)
{
	if (action == OMCI_ACT_CREATE)
		return (u8)OMCI_MR_INSTANCE_EXISTS;
	if (!k || !k->actions[action])
		return (u8)OMCI_MR_NOT_SUPPORTED;
	if (action == OMCI_ACT_GET || action == OMCI_ACT_GET_NEXT || action == OMCI_ACT_SET || action == OMCI_ACT_SET_TABLE)
		return 0xff;
	return (u8)OMCI_MR_PROC_ERR;
}

/* a row the OLT wrote into a table attribute of an ME the module HOLDS whose class is the model's own (its
 * class keeps no table: omcid_persona.c omcid_persona_tbl_update) — kept in the ME's entry in the store's discipline (arrival
 * order, an identical row once, the entry's bound), read back by the class's table copy. -1 = the store could not grow (the
 * memory floor: a resource refusal, omcid_rows marks it) */
int omcid_accept_rows_put(u16 cls, u16 inst, u8 attr, const u8 *v, u32 len)
{
	struct acc_ent *e = acc_find(cls, inst);
	if (!e && !(e = acc_new(cls, inst, ACC_HELD)))
		return -1;
	row_add(e, attr, v, len);
	return 0;
}

/* ... and the ME gone (mib_me_delete_ex, any cause): an entry holding its rows with it — the next instance at that id starts with
 * no row (an entry holding refused values alone is ended by the OLT's Delete, omcid_accept_after, as before) */
void omcid_accept_rows_gone(u16 cls, u16 inst)
{
	struct acc_ent *e = acc_find(cls, inst);
	if (e && e->kind == ACC_HELD && e->nrows)
		acc_drop(e);
}

u32 omcid_accept_stored(u32 *full)
{
	u32 n = 0;
	for (u32 i = 0, k = acc_cap(); i < k; i++)
		n += acc_at(i)->kind != ACC_FREE;
	if (full)
		*full = g_full;
	return n;
}

/* the tests: an entry's kind (0 = none) and held mask */
int omcid_accept_kind(u16 cls, u16 inst, u16 *held)
{
	const struct acc_ent *e = acc_find(cls, inst);
	if (held)
		*held = e ? e->held : 0;
	return e ? e->kind : 0;
}

/* THE RECORD's READERS (below): every entry the OLT created or configured, record-only ones included (under a model's
 * `success` rule as under the default policy) */
/* what the OLT CREATED here that the module could not, read-only — the next
 * stored entity of class cls after prev (NULL = the first) as an ME (its layout's image; a class with no layout is skipped),
 * and its table rows of attribute attr in arrival order (row i; NULL past the last) */
/* does the store hold an entity of class cls the OLT created or configured (any layout: the placement's
 * SIP test — omcid models neither ME 150 nor 153, so the OLT's SIP provisioning lives only here) */
bool omcid_accept_class_held(u16 cls)
{
	for (u32 i = 0, n = acc_cap(); i < n; i++)
		if ((acc_at(i)->kind == ACC_CREATED || acc_at(i)->kind == ACC_CONFIGURED) && acc_at(i)->me.class_id == cls)
			return true;
	return false;
}

const struct me *omcid_accept_created_next(u16 cls, const struct me *prev)
{
	bool after = prev == NULL;
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		const struct acc_ent *e = acc_at(i);
		if (!after) {
			after = &e->me == prev;
			continue;
		}
		if (e->kind == ACC_CREATED && e->me.class_id == cls && e->me.cls)
			return &e->me;
	}
	return NULL;
}

/* the next entry of class cls after prev (NULL = the first) the OLT CREATED or CONFIGURED, with a layout — the
 * values the OLT wrote to an instance the module does not hold (the placement's read of a class that names a service) */
const struct me *omcid_accept_written_next(u16 cls, const struct me *prev)
{
	bool after = prev == NULL;
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		const struct acc_ent *e = acc_at(i);
		if (!after) {
			after = &e->me == prev;
			continue;
		}
		if ((e->kind == ACC_CREATED || e->kind == ACC_CONFIGURED) && e->me.class_id == cls && e->me.cls)
			return &e->me;
	}
	return NULL;
}

const u8 *omcid_accept_row_at(const struct me *me, u8 attr, u32 i, u32 *len)
{
	const struct acc_ent *e = me ? acc_lookup(me->class_id, me->instance, 2) : NULL;   /* (the record's reader) */
	for (u32 k = 0; e && k < e->nrows; k++)
		if (e->rows[k].attr == attr && i-- == 0) {
			if (len)
				*len = e->rows[k].len;
			return e->rowb + e->rows[k].off;
		}
	return NULL;
}

/* the next entity of class cls the OLT CONFIGURED where
 * nothing existed (a Set the default policy stored) after instance prev (-1 = the first): its instance, -1 past the last.
 * *admin = its attribute 1 — a one-byte administrative state (G.988 9.13.1 / 9.13.2) — as the OLT last wrote it (-1 = no write
 * carried it); a class with a layout: the stored image's value */
s32 omcid_accept_configured_next(u16 cls, s32 prev, s32 *admin)
{
	bool after = prev < 0;
	for (u32 i = 0, n = acc_cap(); i < n; i++) {
		const struct acc_ent *e = acc_at(i);
		if (e->kind != ACC_CONFIGURED || e->me.class_id != cls)
			continue;
		if (!after) {
			after = (s32)e->me.instance == prev;
			continue;
		}
		if (admin) {
			*admin = -1;
			if (e->me.cls) {
				for (u8 k = 0; k < e->me.cls->nattr; k++)
					if (e->me.cls->attrs[k].number == 1 && e->me.cls->attrs[k].size == 1)
						*admin = e->me.data[e->me.cls->attrs[k].offset];
			} else {
				for (u8 k = 0; k < e->nraw; k++)   /* oldest first: the last write carrying attribute 1 stands */
					if ((e->raw[k].mask & omci_attr_bit(1)) && e->raw[k].len)
						*admin = e->raw[k].v[0];
			}
		}
		return (s32)e->me.instance;
	}
	return -1;
}
