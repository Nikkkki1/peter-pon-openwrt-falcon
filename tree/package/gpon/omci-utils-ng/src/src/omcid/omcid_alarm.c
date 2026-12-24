/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_alarm.h"
#include "omcid_present.h"
#include "omcid_pool.h"      /* the Get-all-alarms snapshot past its static part */
#include "omcid_loopdet.h"   /* ME 65528: its timers ride on this group's tick, its event 21 on the switch below */
#include "omcid_equip.h"     /* the U-Boot env write hook: the PLOAM emergency-stop state (driver event 3) */
#include "omcid_mcc.h"       /* omci_mcc_port_reset: leaving O5 resets every ME 310's MCC port (driver event 3) */
#include "omcid_powershed.h" /* ME 133's AC-power timers ride on this group's tick (acoff / acon) */
#include "omcid_pots.h"
#include "omcid_ubusapi.h"
#include "omcid_qos.h"       /* omci_api_lport2port: the driver's port map (ctx->portmap) */
#include "omcid_persona.h"   /* omcid_persona_class_denied — a class the OLT holds no copy of */
#include "base/base.h"
#include <string.h>
#include <errno.h>

struct alarm_class {
	u16 class_id;
	u16 prop;
	u16 avc;
	u8  arc, arci;
	u8  admin;
};
static const struct alarm_class g_classes[] = {
	{     5, 0x8002, 0x8900,  0,  0, 0 },
	{     6, 0x8002, 0x0200,  0,  0, 6 },  /* Circuit pack */
	{    11, 0x8006, 0x4410, 12, 13, 5 },  /* Physical path termination point Ethernet UNI */
	{    24, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet performance monitoring history data */
	{    51, 0x800a, 0x0000,  0,  0, 0 },  /* MAC bridge performance monitoring history data */
	{    52, 0x800a, 0x0000,  0,  0, 0 },  /* MAC bridge port performance monitoring history data */
	{    53, 0x8004, 0xa080,  3,  4, 1 },  /* Physical path termination point POTS UNI (ARC but no alarm bitmap) */
	{    83, 0x8001, 0x0000,  0,  0, 1 },  /* Physical path termination point LCT UNI */
	{    89, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet performance monitoring history data 2 */
	{   133, 0x8000, 0x0020,  0,  0, 0 },  /* ONU power shedding */
	{   134, 0x8000, 0x00fe,  0,  0, 0 },  /* IP host config data */
	{   135, 0x8012, 0x0000,  0,  0, 0 },  /* IP host performance monitoring history data */
	{   160, 0x8002, 0x0000,  0,  0, 0 },  /* Equipment extension package */
	{   256, 0x8002, 0xe160,  0,  0, 7 },  /* ONU-G */
	{   257, 0x8000, 0x4000,  0,  0, 0 },  /* ONU2-G */
	{   263, 0x8006, 0x0100,  8,  9, 0 },  /* ANI-G */
	{   264, 0x8000, 0x0000,  0,  0, 2 },  /* UNI-G */
	{   266, 0x8002, 0x0000,  0,  0, 0 },  /* GEM interworking termination point */
	{   267, 0x800a, 0x0000,  0,  0, 0 },  /* GEM port performance monitoring history data */
	{   268, 0x8002, 0x0000,  0,  0, 0 },  /* GEM port network CTP */
	{   276, 0x800a, 0x0000,  0,  0, 0 },  /* GAL Ethernet performance monitoring history data */
	{   277, 0x8002, 0x0000,  0,  0, 0 },  /* Priority queue */
	{   281, 0x8002, 0x0400,  0,  0, 0 },  /* Multicast GEM interworking termination point */
	{   296, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet performance monitoring history data 3 */
	{   302, 0x8002, 0x0000,  0,  0, 0 },  /* Dot1ag MEP */
	{   309, 0x8002, 0x0000,  0,  0, 0 },  /* Multicast operations profile */
	{   312, 0x800a, 0x0000,  0,  0, 0 },  /* FEC performance monitoring history data */
	{   321, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet frame performance monitoring history data downstream */
	{   322, 0x800a, 0x0000,  0,  0, 0 },  /* Ethernet frame performance monitoring history data upstream */
	{   329, 0x8002, 0x4000,  0,  0, 1 },  /* Virtual Ethernet interface point */
	{   334, 0x8012, 0x0000,  0,  0, 0 },  /* Ethernet frame extended PM */
	{   341, 0x800a, 0x0000,  0,  0, 0 },  /* GEM port network CTP performance monitoring history data */
	{   343, 0x800a, 0x0000,  0,  0, 0 },  /* Energy consumption performance monitoring history data */
	{   425, 0x8012, 0x0000,  0,  0, 0 },  /* Ethernet frame extended PM 64-bit */
	{ 65528, 0x8002, 0x0000,  0,  0, 0 },  /* ONU loop detection */
	{ 65530, 0x0001, 0x6000,  0,  0, 0 },  /* LOID authentication */
	{ 65531, 0x8002, 0x0000,  0,  0, 0 },  /* Extended multicast operations profile */
};

static const struct alarm_class *class_info(u16 class_id)
{
	for (u32 i = 0; i < ARRAY_LEN(g_classes); i++)
		if (g_classes[i].class_id == class_id)
			return &g_classes[i];
	return NULL;
}

u16 omcid_class_prop(u16 class_id)
{
	const struct alarm_class *c = class_info(class_id);
	return c ? c->prop : 0;
}

u16 omcid_class_avc_mask(u16 class_id)
{
	const struct alarm_class *c = class_info(class_id);
	return c ? c->avc : 0;
}

/* ======================================================================== module state (INFERENCE: ours) */
struct alarm_rec {
	u8  bitmap[OMCID_ALARM_BITMAP_SIZE];
	u8  arc_armed;
	u64 arc_deadline;  /* absolute ms */
};

_Static_assert(sizeof(struct alarm_rec) <= sizeof(((struct mib_node *)0)->alarm), "the alarm record fits its MIB node's room");
struct arc_ent { bool used; const struct alarm_rec *r; u64 due; };
static struct arc_ent g_arc_base[64];
static struct omcid_pool g_arc = OMCID_POOL_OVER(g_arc_base, struct arc_ent, used, "ARC: a timer");
static void arc_drop(const struct alarm_rec *r)
{
	for (u32 i = 0; i < omcid_pool_cap(&g_arc); i++) {
		struct arc_ent *e = omcid_pool_at(&g_arc, i);
		if (e->used && e->r == r)
			e->used = false;
	}
}
static void arc_note(const struct alarm_rec *r)
{
	struct arc_ent *e;
	arc_drop(r);
	if (r->arc_armed && (e = omcid_pool_take(&g_arc, NULL))) {   /* a refused entry costs only the wake-up time: the tick scans */
		e->used = true;
		e->r = r;
		e->due = r->arc_deadline;
	}
}
static struct alarm_copy_ent { u16 class_id, instance; u8 bitmap[OMCID_ALARM_BITMAP_SIZE]; bool used; } g_copy_base[OMCID_MIB_POOL];
static struct omcid_pool g_copy = OMCID_POOL_OVER(g_copy_base, struct alarm_copy_ent, used, "Get all alarms: an entry");
static u32  g_copy_n;
static u64  g_copy_deadline;     /* 0 = no cleanup armed */
static u8   g_seq;
static bool g_ext;
static bool g_enabled = true;
static u64  g_now;               /* the last tick */
static omcid_notify_fn g_hook;

/* ---- helpers ---------------------------------------------------------------------------------------------- */

static const struct me_attr *attr_find(const struct me_class *cls, u8 n)
{
	if (!cls || !cls->attrs)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

/* the ME's byte value of attribute n (1-byte attributes only: ARC, ARC interval, admin state); false if absent */
static bool attr_u8(const struct me *me, u8 n, u8 *v)
{
	const struct me_attr *a = attr_find(me->cls, n);
	if (!a || a->size != 1 || (u32)a->offset >= OMCID_ME_DATA_MAX)
		return false;
	*v = me->data[a->offset];
	return true;
}

/* the record of an ME (NULL when the ME is not in ctx's MIB pool). A record is reset the first time an ME that does not
 * carry OMCI_ME_F_ALARM is seen — i.e. once per ME lifetime. */
static struct alarm_rec *node_rec(struct mib_node *n) { return (struct alarm_rec *)(void *)n->alarm; }

static struct alarm_rec *rec_of(struct omci_ctx *ctx, struct me *me)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	struct alarm_rec *r;
	int idx;
	if (!mib || !me || (idx = mib_me_node(mib, me)) < 0)
		return NULL;
	r = node_rec(mib_node_at(mib, (u32)idx));
	if (!(me->flags & OMCI_ME_F_ALARM)) {
		arc_drop(r);   /* a previous ME's timer in this node dies with it */
		memset(r, 0, sizeof *r);
		me->flags |= OMCI_ME_F_ALARM;
	}
	return r;
}

/* the read-only view: the record if the ME already has one, else NULL (an ME never touched has an all-zero bitmap) */
static const struct alarm_rec *rec_peek(struct omci_ctx *ctx, const struct me *me)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	int idx;
	if (!mib || !me || !(me->flags & OMCI_ME_F_ALARM) || (idx = mib_me_node(mib, me)) < 0)
		return NULL;
	return node_rec(mib_node_at(mib, (u32)idx));
}

static bool bitmap_empty(const u8 *b)
{
	for (u32 i = 0; i < OMCID_ALARM_BITMAP_SIZE; i++)
		if (b[i])
			return false;
	return true;
}

/* ======================================================================== the outbound seam + the format latch */
void omcid_notify_hook_set(omcid_notify_fn fn) { g_hook = fn; }
static omcid_rxlow_fn g_rxlow;
void omcid_rxlow_hook_set(omcid_rxlow_fn fn) { g_rxlow = fn; }

int omcid_notify_issue(struct omci_ctx *ctx, const u8 *frame, u32 len)
{
	return g_hook ? g_hook(ctx, frame, len) : 0;
}

void omcid_notify_rx(const struct omci_msg *m)
{
	if (m && m->dev_id == OMCI_DEV_EXTENDED && m->content_len < 1967u)
		g_ext = true;
}

bool omcid_notify_extended(void) { return g_ext; }
void omcid_notify_format_reset(void) { g_ext = false; }
void omcid_notify_enable(bool on) { g_enabled = on; }
bool omcid_notify_enabled(void) { return g_enabled; }

static int notify_emit(struct omci_ctx *ctx, u8 mt, u16 class_id, u16 instance, const u8 *content, u32 clen)
{
	static struct omci_rsp r;   /* 2 KiB: static, the daemon is single-threaded (INFERENCE) */
	u8 frame[OMCI_FRAME_MAX];
	u32 n = 0;
	int rc;
	memset(&r, 0, sizeof r);
	r.tci = 0;
	r.mt = mt;
	r.class_id = class_id;
	r.instance = instance;
	r.extended = g_ext;
	r.dev_id = g_ext ? OMCI_DEV_EXTENDED : OMCI_DEV_BASELINE;
	omci_rsp_put_bytes(&r, content, clen);
	omcid_present_rsp_out(ctx ? ctx->mib : NULL, &r);
	rc = omci_rsp_finalize(&r, frame, sizeof frame, &n);
	if (rc < 0)
		return rc;
	return omcid_notify_issue(ctx, frame, n);
}

bool omcid_alarm_me_suppressed(const struct me *me)
{
	const struct alarm_class *c;
	u8 v;
	if (!me)
		return true;
	c = class_info(me->class_id);
	return c && c->admin && attr_u8(me, c->admin, &v) && v == 1;
}

/* AN INSTANCE OF A CLASS THE OLT IS TOLD DOES NOT EXIST — the stock ONT's class set leaves it out (the owner's
 * class row, a model's set) and the policy answers such a class by its own word, its upload holding none of it: the ONE predicate
 * the upload reads (omcid_persona_class_denied: the dispatcher's own decision, with its exception of a class the model's rows give,
 * which the upload carries) — announces nothing: no AVC, no alarm or TCA here, no sequence number in omcid_alarm_set, no entry in
 * Get all alarms. The module's own state stays the module's (the bitmap, the ARC, the stored values): shown again, it is whole */
static bool me_quiet(struct omci_ctx *ctx, const struct me *me)
{
	(void)ctx;
	return (me->flags & OMCI_ME_F_NO_UPLOAD) || omcid_alarm_me_suppressed(me) ||
	       omcid_persona_class_denied(me->class_id);
}

int omcid_alarm_send(struct omci_ctx *ctx, const struct me *me, const u8 bitmap[OMCID_ALARM_BITMAP_SIZE], u8 seq)
{
	u8 c[32];
	if (!me || !bitmap)
		return -EINVAL;
	if (me_quiet(ctx, me))
		return 0;
	memset(c, 0, sizeof c);
	memcpy(c, bitmap, OMCID_ALARM_BITMAP_SIZE);
	if (g_ext) {
		c[OMCID_ALARM_BITMAP_SIZE] = seq;
		return notify_emit(ctx, OMCID_MT_ALARM, me->class_id, me->instance, c, OMCID_ALARM_MSG_EXT_LEN);
	}
	c[OMCI_BASELINE_CONTENT - 1] = seq;
	return notify_emit(ctx, OMCID_MT_ALARM, me->class_id, me->instance, c, OMCI_BASELINE_CONTENT);
}

u8 omcid_alarm_seq_get(void) { return g_seq; }
void omcid_alarm_seq_reset(void) { g_seq = 0; }

static bool has_bitmap(const struct me *me)
{
	return (omcid_class_prop(me->class_id) & OMCID_ME_PROP_HAS_ALARMS) != 0;
}

int omcid_alarm_get(struct omci_ctx *ctx, const struct me *me, u8 alarm, bool *active)
{
	const struct alarm_rec *r;
	if (!me || !active || !has_bitmap(me))
		return -EINVAL;
	if (alarm >= OMCID_ALARMS_NUM)
		return -ERANGE;
	r = rec_peek(ctx, me);
	*active = r && (r->bitmap[alarm / 8u] & (u8)(1u << (7u - alarm % 8u)));
	return 0;
}

int omcid_alarm_bitmap_get(struct omci_ctx *ctx, const struct me *me, u8 out[OMCID_ALARM_BITMAP_SIZE])
{
	const struct alarm_rec *r;
	if (!me || !out || !has_bitmap(me))
		return -EINVAL;
	r = rec_peek(ctx, me);
	if (r)
		memcpy(out, r->bitmap, OMCID_ALARM_BITMAP_SIZE);
	else
		memset(out, 0, OMCID_ALARM_BITMAP_SIZE);
	return 0;
}

static void bit_put(u8 *b, u8 alarm, bool on)
{
	u8 m = (u8)(1u << (7u - alarm % 8u));
	if (on)
		b[alarm / 8u] |= m;
	else
		b[alarm / 8u] &= (u8)~m;
}

int omcid_alarm_set(struct omci_ctx *ctx, struct me *me, u8 alarm, bool active)
{
	struct alarm_rec *r;
	bool cur, quiet = false;
	int rc;
	if (!ctx || !me)
		return -EINVAL;
	rc = omcid_alarm_get(ctx, me, alarm, &cur);
	if (rc < 0)
		return rc;
	if (cur == active)
		return 0;
	r = rec_of(ctx, me);
	if (!r)
		return -ENOENT;
	bit_put(r->bitmap, alarm, active);

	if (active) {
		const struct alarm_class *c = class_info(me->class_id);
		u8 arc = 0, arci = 0;
		bool have = false;
		if (c && c->arc && (c->prop & OMCID_ME_PROP_HAS_ARC)) {
			if (ctx->mib) {
				rc = omcid_me_attr_get(ctx, ctx->mib, me, c->arc, &arc, 1);
				if (rc == 0)
					rc = omcid_me_attr_get(ctx, ctx->mib, me, c->arci, &arci, 1);
				if (rc != 0)
					return rc;
				have = true;
			} else {
				have = attr_u8(me, c->arc, &arc) && attr_u8(me, c->arci, &arci);   /* a unit test's bare ME */
			}
		}
		if (have && arc == OMCID_ARC_ENABLED) {
			quiet = true;
			if (arci == 0) {
				u8 off = OMCID_ARC_DISABLED;
				rc = omcid_attr_write(ctx, me, c->arc, &off, 1, 0);
				if (rc < 0)
					return rc;
			}
		}
	}

	if (omcid_class_prop(me->class_id) & OMCID_ME_PROP_PM) {
		u8 tca[OMCID_ALARM_BITMAP_SIZE];
		memset(tca, 0, sizeof tca);
		if (active)
			bit_put(tca, alarm, true);
		return omcid_alarm_send(ctx, me, tca, 0);
	}
	if (quiet || omcid_persona_class_denied(me->class_id))
		return 0;   /* (a class the OLT holds no copy of has no alarm: no number either) */
	g_seq = g_seq == 255u ? 1u : (u8)(g_seq + 1u);
	return omcid_alarm_send(ctx, me, r->bitmap, g_seq);
}

int omcid_alarm_set_by_id(struct omci_ctx *ctx, u16 class_id, u16 instance, u8 alarm, bool active)
{
	struct me *me;
	if (!ctx || !ctx->mib)
		return -EINVAL;
	me = mib_me_find(ctx->mib, class_id, instance);
	if (!me)
		return -ENOENT;
	return omcid_alarm_set(ctx, me, alarm, active);
}

int omcid_avc_send(struct omci_ctx *ctx, const struct me *me, u8 attr)
{
	const struct me_attr *a;
	u8 c[OMCI_EXT_CONTENT_MAX];
	u32 size;
	if (!me)
		return -EINVAL;
	if (me_quiet(ctx, me))
		return 0;
	a = attr_find(me->cls, attr);
	if (!a || attr < 1 || attr > 16)
		return -EINVAL;
	size = a->size;
	if ((u32)a->offset + size > OMCID_ME_DATA_MAX)
		return -EINVAL;
	if (!g_ext && size > OMCID_AVC_BASELINE_VALUES)
		return -ERANGE;
	if (size + 2u > sizeof c)
		return -ERANGE;
	memset(c, 0, sizeof c);
	set_be16(c, (u16)(1u << (16u - attr)));
	if (ctx && ctx->mib) {
		int rc = omcid_me_attr_get(ctx, ctx->mib, (struct me *)me, attr, c + 2, size);
		if (rc != 0)
			return rc;
	} else {
		memcpy(c + 2, me->data + a->offset, size);   /* no MIB to read through (a unit test's bare ME) */
	}
	if (!g_enabled)
		return 0;
	{
		/* an AVC names only an attribute the OLT is SHOWN (omcid_mib.c omcid_attr_shown, `defined`). To the OLT
		 * an attribute it is not shown does not exist — one the stock ONT's record lacks or holds unsupported, or one an
		 * owner's `=absent` row hides —, and the stock ONT that lacks it never announces it: nothing is sent, 0, as for
		 * processing disabled above. The write that changed it stands (the value is the module's), and the read above ran,
		 * so what the driver is asked does not depend on what the OLT is shown. Every AVC names one attribute (the mask
		 * above): a write over a shown and a hidden one sends the shown one's alone */
		struct omcid_attr_shown sh;
		omcid_attr_shown(ctx ? ctx->mib : NULL, me->cls, attr, &sh);
		if (!sh.defined)
			return 0;
	}
	return notify_emit(ctx, OMCID_MT_AVC, me->class_id, me->instance, c,
			   g_ext ? size + 2u : OMCI_BASELINE_CONTENT);
}

int omcid_avc_send_empty(struct omci_ctx *ctx, const struct me *me)
{
	u8 c[OMCI_BASELINE_CONTENT];
	if (!me)
		return -EINVAL;
	if (me_quiet(ctx, me) || !g_enabled)
		return 0;
	memset(c, 0, sizeof c);
	return notify_emit(ctx, OMCID_MT_AVC, me->class_id, me->instance, c, g_ext ? 2u : OMCI_BASELINE_CONTENT);
}

int omcid_attr_write(struct omci_ctx *ctx, struct me *me, u8 attr, const void *buf, u32 size, u16 suppress_avc)
{
	const struct me_attr *a;
	u16 bit;
	if (!me || !buf || attr < 1 || attr > 16)
		return -EINVAL;
	a = attr_find(me->cls, attr);
	if (!a || a->size != size || (u32)a->offset + size > OMCID_ME_DATA_MAX)
		return -EINVAL;
	bit = (u16)(0x8000u >> (attr - 1u));
	if (!ctx || !ctx->mib) {
		/* a unit test's bare ME (no MIB, no class handlers to run): store and announce */
		if (memcmp(me->data + a->offset, buf, size) == 0)
			return 0;
		memcpy(me->data + a->offset, buf, size);
		if ((omcid_class_avc_mask(me->class_id) & bit) && !(suppress_avc & bit))
			return omcid_avc_send(ctx, me, attr);
		return 0;
	}
	{
		u8 local[OMCID_ME_DATA_MAX];          /* on the stack: an update may itself write another ME (me_update's `old`) */
		u8 stored[OMCID_ME_DATA_MAX];
		struct mib *mib = ctx->mib;
		u16 upd, exec = 0;
		memcpy(stored, me->data, sizeof stored);
		omcid_me_data_read(ctx, mib, me, local);
		memcpy(me->data, stored, sizeof stored);
		memcpy(local + a->offset, buf, size);
		upd = omcid_me_changed(me, local, bit);
		if (!upd)
			return 0;
		(void)omcid_me_validate(ctx, mib, me, local, &exec);
		if (exec & bit)
			return -EACCES;
		if (me->flags & OMCI_ME_F_INACTIVE) {
			if (ctx->run.hook)
				ctx->run.hook(ctx, "update", me->class_id, me->instance);
			memcpy(me->data, local, OMCID_ME_DATA_MAX);
			omcid_mib_touch(mib, OMCID_CHG_NONE, me->class_id, me->instance, bit);
		} else if (omcid_me_update(ctx, mib, me, local, bit) != OMCI_MR_OK) {   /* commits the image on success */
			return -EIO;
		}
		omcid_mib_event(mib, OMCID_CHG_SET, me->class_id, me->instance, bit);
		if ((omcid_class_avc_mask(me->class_id) & upd & bit) && !(suppress_avc & bit))
			return omcid_avc_send(ctx, me, attr);
		return 0;
	}
}

/* ======================================================================== ARC */
int omcid_arc_interval_set(struct omci_ctx *ctx, struct me *me, u8 interval)
{
	const struct alarm_class *c;
	const struct me_attr *ai;
	struct alarm_rec *r;
	u8 arc;
	if (!ctx || !me)
		return -EINVAL;
	c = class_info(me->class_id);
	if (!c || !c->arc || !(c->prop & OMCID_ME_PROP_HAS_ARC))
		return -EINVAL;
	ai = attr_find(me->cls, c->arci);
	if (!ai || ai->size != 1 || !attr_u8(me, c->arc, &arc))
		return -EINVAL;
	r = rec_of(ctx, me);
	if (!r)
		return -ENOENT;
	r->arc_armed = 0;
	r->arc_deadline = 0;
	if (arc == OMCID_ARC_ENABLED && (u8)(interval - 1u) < 254u) {
		r->arc_armed = 1;
		r->arc_deadline = g_now + (u64)interval * 60000u;
	}
	arc_note(r);
	me->data[ai->offset] = interval;
	return 0;
}

static void arc_expire(struct omci_ctx *ctx, struct me *me)
{
	const struct alarm_class *c = class_info(me->class_id);
	u8 off = OMCID_ARC_DISABLED;
	if (c && c->arc)
		(void)omcid_attr_write(ctx, me, c->arc, &off, 1, 0);
}

/* ======================================================================== Get all alarms (ONU-Data 11 / 12) */
static void snapshot_clear(void)
{
	for (u32 i = 0; i < g_copy_n; i++)
		((struct alarm_copy_ent *)omcid_pool_at(&g_copy, i))->used = false;
	g_copy_n = 0;
	g_copy_deadline = 0;
	omcid_pool_trim(&g_copy);
}

u16 omcid_alarm_snapshot(struct omci_ctx *ctx, struct mib *mib, u8 mode)
{
	u32 n = 0;
	struct alarm_copy_ent *e;
	if (!mib)
		return 0;
	snapshot_clear();
	for (u32 i = 0; i < mib->nclass; i++) {
		for (int node = mib->classes[i].head; node >= 0; node = mib_node_at(mib, (u32)node)->next) {
			struct me *me = &mib_node_at(mib, (u32)node)->me;
			const struct alarm_rec *r;
			if (mode == OMCID_GAA_MODE_NO_ARC) {
				const struct alarm_class *c = class_info(me->class_id);
				u8 arc = 0;
				if (c && c->arc && (c->prop & OMCID_ME_PROP_HAS_ARC) &&
				    omcid_me_attr_get(ctx, mib, me, c->arc, &arc, 1) == 0 && arc == OMCID_ARC_ENABLED)
					continue;
			}
			if (!has_bitmap(me))
				continue;
			if (omcid_persona_class_denied(me->class_id))
				continue;       /* (a class the OLT holds no copy of is listed by no Get all alarms) */
			if (omcid_present_internal(me))
				continue;
			if (omcid_class_prop(me->class_id) & OMCID_ME_PROP_PM)
				continue;
			r = rec_peek(ctx, me);
			if (!r || bitmap_empty(r->bitmap))
				continue;
			if (n >= omcid_pool_cap(&g_copy) && omcid_pool_grow(&g_copy) != 0)
				continue;
			e = omcid_pool_at(&g_copy, n);
			e->class_id = me->class_id;
			e->instance = me->instance;
			memcpy(e->bitmap, r->bitmap, OMCID_ALARM_BITMAP_SIZE);
			e->used = true;
			n++;
		}
	}
	g_copy_n = n;
	g_seq = 0;
	g_copy_deadline = g_now + OMCID_ALARM_COPY_TIMEOUT_MS;
	return (u16)n;
}

u32 omcid_alarm_snapshot_count(void) { return g_copy_n; }

u32 omcid_alarm_snapshot_read(struct omci_ctx *ctx, u16 seq, u32 per, u8 *out, u32 cap)
{
	u32 start, k = 0;
	(void)ctx;
	if (!out || !per)
		return 0;
	if (g_copy_n == 0)
		return 0;
	start = (u32)seq * per;
	for (u32 i = start; i < g_copy_n && i < start + per; i++, k++) {
		u8 *o = out + k * OMCID_ALARM_REC_SIZE;
		if ((k + 1u) * OMCID_ALARM_REC_SIZE > cap)
			break;
		const struct alarm_copy_ent *e = omcid_pool_at(&g_copy, i);
		set_be16(o, e->class_id);
		set_be16(o + 2, e->instance);
		memcpy(o + 4, e->bitmap, OMCID_ALARM_BITMAP_SIZE);
	}
	g_copy_deadline = g_now + OMCID_ALARM_COPY_TIMEOUT_MS;
	return k;
}

enum omci_result omcid_alarm_action_get_all_alarms(struct omci_ctx *ctx, struct mib *mib, struct me *me,
						   const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 mode;
	u16 n;
	(void)me;
	if (!req || !rsp)
		return OMCI_MR_PROC_ERR;
	if (!req->extended) {
		mode = req->content_len ? req->content[0] : 0;
	} else {
		if (req->content_len != 1)
			return OMCI_MR_PARAM_ERR;
		mode = req->content[0];
	}
	n = omcid_alarm_snapshot(ctx, mib, mode);
	if (!req->extended) {
		omci_rsp_put_be16(rsp, n);
	} else {
		u16 cmds = (u16)((n + OMCID_ALARM_NEXT_PER_EXT - 1u) / OMCID_ALARM_NEXT_PER_EXT);
		omci_rsp_put_be16(rsp, cmds);
	}
	return OMCI_MR_OK;
}

enum omci_result omcid_alarm_action_get_all_alarms_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
							const struct omci_msg *req, struct omci_rsp *rsp)
{
	static u8 out[OMCID_ALARM_NEXT_PER_EXT * OMCID_ALARM_REC_SIZE];
	u16 seq;
	u32 k;
	(void)mib; (void)me;
	if (!req || !rsp)
		return OMCI_MR_PROC_ERR;
	if (req->content_len < 2)
		return OMCI_MR_OK;              /* baseline: 32 zero bytes (the codec pads); extended: length 0 */
	seq = (u16)((u32)req->content[0] << 8 | req->content[1]);
	if (!req->extended) {
		k = omcid_alarm_snapshot_read(ctx, seq, 1, out, OMCID_ALARM_REC_SIZE);
		if (k)
			omci_rsp_put_bytes(rsp, out, OMCID_ALARM_REC_SIZE);
	} else {
		k = omcid_alarm_snapshot_read(ctx, seq, OMCID_ALARM_NEXT_PER_EXT, out, sizeof out);
		omci_rsp_put_bytes(rsp, out, k * OMCID_ALARM_REC_SIZE);
	}
	return OMCI_MR_OK;
}

static bool uni_on(struct omci_ctx *ctx, u8 u, u8 lport)
{
	u8 port;
	return omci_api_lport2port(ctx, u, &port) == OMCI_API_SUCCESS && port == lport;
}

typedef void (*uni_fn)(struct omci_ctx *ctx, struct me *me, const void *arg);
static void for_each_uni(struct omci_ctx *ctx, u8 lport, uni_fn fn, const void *arg)
{
	for (u8 u = 0; u < ctx->portmap.cnt_lport; u++) {
		u32 id = 0;
		struct me *me;
		if (!uni_on(ctx, u, lport))
			continue;
		if (omci_map_id_get(ctx, OMCI_MAP_PPTPETHUNI, &id, u) != OMCI_API_SUCCESS)
			continue;
		me = mib_me_find(ctx->mib, 11, (u16)id);
		if (!me)
			continue;
		fn(ctx, me, arg);
	}
}

struct link_arg { u8 up, cfg; };
static void link_apply(struct omci_ctx *ctx, struct me *me, const void *arg)
{
	const struct link_arg *l = arg;
	if (omcid_attr_write(ctx, me, 7, &l->cfg, 1, 0) < 0)
		return;
	(void)omcid_alarm_set(ctx, me, 0, !l->up);
}

static void init_apply(struct omci_ctx *ctx, struct me *me, const void *arg)
{
	u8 op = *(const u8 *)arg ? 0u : 1u;
	(void)omcid_attr_write(ctx, me, 6, &op, 1, 0);
}

static u64 g_o7_deadline;

static int emergency_stop_state(struct omci_ctx *ctx, u8 state)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	if (ctx->run.emerg_stop == state)
		return 0;
	if (h && h->estop_set && h->estop_set(h->user, state) != 0)
		return -1;
	ctx->run.emerg_stop = state;
	return 0;
}

static void ploam_state_change(struct omci_ctx *ctx, u32 cur, u32 prev)
{
	if (cur == 7u) {
		if (prev == 0u)
			return;
		g_o7_deadline = g_now + 2000u;                      /* re-armed: the old one removed first */
	} else if (cur == 2u && prev == 7u) {
		g_o7_deadline = 0;
		(void)emergency_stop_state(ctx, 0);                 /* "PLOAM O7 leave handling failed" is only logged */
	}
	if (prev == 5u && cur != 5u && ctx->mib) {
		struct mib *mib = ctx->mib;
		mib_lock(mib);
		for (struct me *me = mib_me_next(mib, 310, NULL); me; me = mib_me_next(mib, 310, me))
			(void)omci_mcc_port_reset(ctx, me->instance);   /* "MSCD walk failed" only logged */
		mib_unlock(mib);
	}
}

static void ploam_o7_tick(struct omci_ctx *ctx, u64 now_ms)
{
	if (!g_o7_deadline || now_ms < g_o7_deadline || !ctx)
		return;
	g_o7_deadline = 0;
	(void)emergency_stop_state(ctx, 1);                         /* with record word 1 */
}

int omcid_alarm_onu_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len)
{
	if (!ctx || !ctx->mib)
		return -EINVAL;
	switch (id) {
	case OMCID_ONU_EV_ALARM: {
		u32 kind;
		if (!data || len < 8)
			return 1;
		kind = get_be32(data);
		if (kind > 1)
			return 1;
		mib_lock(ctx->mib);
		(void)omcid_alarm_set_by_id(ctx, 263, OMCID_ANIG_INSTANCE, kind == 0 ? 3 : 2, get_be32(data + 4) != 0);
		mib_unlock(ctx->mib);
		return 1;
	}
	case OMCID_ONU_EV_LINK_STATE_CHANGE: {
		u8 cfgbuf[OMCID_LAN_PORT_CFG_SIZE];
		struct link_arg l;
		u32 port, speed;
		if (!data || len < 20)
			return 1;
		port = get_be32(data);
		memset(cfgbuf, 0, sizeof cfgbuf);
		{
			u32 w = (u32)(u8)port;
			memcpy(cfgbuf, &w, sizeof w);
		}
		if (omci_api_issue(ctx, OMCID_IOC_LAN_PORT_CFG_GET, cfgbuf, sizeof cfgbuf) != 0)
			return 1;
		l.up = get_be32(data + 8) != 0;
		l.cfg = 0;
		if (l.up) {
			speed = get_be32(data + 12);
			switch (speed) {
			case 1: l.cfg = 1; break;
			case 2: l.cfg = 2; break;
			case 4: case 5: l.cfg = 3; break;
			default: l.cfg = 0; break;
			}
			if (get_be32(data + 16) == 2)
				l.cfg |= 0x10;
		}
		mib_lock(ctx->mib);
		for_each_uni(ctx, (u8)port, link_apply, &l);
		mib_unlock(ctx->mib);
		return 1;
	}
	case OMCID_ONU_EV_LAN_PORT_INIT: {
		u8 init;
		if (!data || len < 8)
			return 1;
		init = get_be32(data + 4) != 0;
		mib_lock(ctx->mib);
		for_each_uni(ctx, (u8)get_be32(data), init_apply, &init);
		mib_unlock(ctx->mib);
		return 1;
	}
	case OMCID_ONU_EV_LAN_LOOP_DETECT: {
		u8 lport;
		if (!data || len < 4)
			return 1;
		lport = (u8)get_be32(data);
		for (u8 u = 0; u < ctx->portmap.cnt_lport; u++) {
			u32 uni_id = 0;
			if (!uni_on(ctx, u, lport) || omci_map_id_get(ctx, OMCI_MAP_PPTPETHUNI, &uni_id, u) != OMCI_API_SUCCESS)
				continue;
			(void)omcid_loopdet_event(ctx, 0, (u16)uni_id);
		}
		return 1;
	}
	case OMCID_ONU_EV_PLOAM_STATE:
		if (!data || len < 8)
			return 1;
		omcid_api_ev_session(get_be32(data), get_be32(data + 4));
		ploam_state_change(ctx, get_be32(data), get_be32(data + 4));
		return 1;
	default:
		/* 4 (OMCI), 14 (15-min interval end) belong to other subsystems */
		return 0;
	}
}

int omcid_alarm_optic_event(struct omci_ctx *ctx, u32 id, const u8 *data, u32 len)
{
	u32 code;
	bool active;
	u16 cls = 263, inst = OMCID_ANIG_INSTANCE;
	u8 alarm;
	if (!ctx || !ctx->mib)
		return -EINVAL;
	if (id != OMCID_OPTIC_EV_ALARM)
		return 0;
	if (!data || len < 8)
		return 1;
	code = get_be32(data);
	active = get_be32(data + 4) != 0;
	switch (code) {
	case 5: cls = 256; inst = OMCID_ONUG_INSTANCE; alarm = 8; break;   /* ONU-G temperature yellow */
	case 6: cls = 256; inst = OMCID_ONUG_INSTANCE; alarm = 9; break;   /* ONU-G temperature red */
	case 7: alarm = 6; break;    /* ANI-G laser bias current */
	case 8: alarm = 5; break;    /* ANI-G high transmit optical power */
	case 9: alarm = 4; break;    /* ANI-G low transmit optical power */
	case 10: alarm = 1; break;   /* ANI-G high received optical power */
	case 11: alarm = 0; break;   /* ANI-G low received optical power */
	default:
		return 1;
	}
	if ((code == 8 || code == 9) && omci_api_ani_g_tx_alarm_held(code, active))
		return 1;                       /* measured against limits that are not this laser's yet */
	mib_lock(ctx->mib);
	{
		/* the low-Rx bit's change, for its observer (omcid_rxlow_hook_set): the bit read before and after the set */
		struct me *me = cls == 263 && alarm == 0 && g_rxlow ? mib_me_find(ctx->mib, cls, inst) : NULL;
		bool was = false, now = false;
		if (me)
			(void)omcid_alarm_get(ctx, me, alarm, &was);
		(void)omcid_alarm_set_by_id(ctx, cls, inst, alarm, active);
		if (me)
			(void)omcid_alarm_get(ctx, me, alarm, &now);
		mib_unlock(ctx->mib);
		if (me && was != now)
			g_rxlow(ctx, now);
	}
	return 1;
}

/* ======================================================================== timers */
void omcid_alarm_tick(struct omci_ctx *ctx, u64 now_ms)
{
	struct mib *mib = ctx ? ctx->mib : NULL;
	g_now = now_ms;
	if (g_copy_deadline && now_ms >= g_copy_deadline) {
		snapshot_clear();
	}
	omcid_loopdet_tick(ctx, now_ms);   /* ME 65528's send / recovery timers (omcid_me_loopdet.c) */
	ploam_o7_tick(ctx, now_ms);        /* the PLOAM O7-entry timer (driver event 3) */
	omcid_powershed_tick(ctx, now_ms); /* ME 133's shedding / restore timers (omcid_powershed.c) */
	omcid_pots_tick(ctx, now_ms);      /* ME 53's Administrative state 2 -> 1 (omcid_me_pots.c) */
	if (!mib)
		return;
	/* every node, used or not (a deleted ME's timer stays armed in its node until this walk drops it), in index order. A node of
	 * the static part is read in place; only a grown one needs the accessor's registry search. The node count is read once, and
	 * again after an expiry: its attribute write runs the class's update, which may change it. */
	for (u32 i = 0, cap = mib_node_cap(mib); i < cap; i++) {
		struct mib_node *n = i < OMCID_MIB_POOL ? &mib->pool[i] : mib_node_at(mib, i);
		struct alarm_rec *r = node_rec(n);
		struct me *me = &n->me;
		if (!r->arc_armed || now_ms < r->arc_deadline)
			continue;
		r->arc_armed = 0;
		r->arc_deadline = 0;
		arc_drop(r);
		if (!n->used || !(me->flags & OMCI_ME_F_ALARM))
			continue;
		mib_lock(mib);
		arc_expire(ctx, me);
		mib_unlock(mib);
		cap = mib_node_cap(mib);
	}
}

u64 omcid_alarm_next_deadline(void)
{
	u64 d = g_copy_deadline, ld = omcid_loopdet_next_deadline();
	for (u32 i = 0; i < omcid_pool_cap(&g_arc); i++) {
		const struct arc_ent *e = omcid_pool_at(&g_arc, i);
		if (e->used && (!d || e->due < d))
			d = e->due;
	}
	if (ld && (!d || ld < d))
		d = ld;
	if (g_o7_deadline && (!d || g_o7_deadline < d))
		d = g_o7_deadline;
	ld = omcid_powershed_next_deadline();
	if (ld && (!d || ld < d))
		d = ld;
	ld = omcid_pots_next_deadline();
	if (ld && (!d || ld < d))
		d = ld;
	return d;
}

/* ======================================================================== the group: no classes, a reset hook */
static void alarm_reset(struct omci_ctx *ctx)
{
	/* every per-ME record dies with its ME (the OMCI_ME_F_ALARM bit is gone with the memset, the record with its MIB node);
	 * drop the ARC timers */
	memset(g_arc_base, 0, sizeof g_arc_base);
	omcid_pool_release(&g_arc);
	g_ext = false;
	if (!ctx) {
		/* MIB build = daemon start: everything empty */
		g_seq = 0;
		snapshot_clear();
		g_now = 0;
		g_o7_deadline = 0;
		omcid_powershed_reset();    /* ME 133's AC-power timers (the same) */
	}
}

static const struct omcid_group alarm_group = { "alarm", NULL, 0, NULL, 0, alarm_reset };
OMCID_GROUP(alarm_group);
