/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_olt.h"
#include "omcid.h"
#include "omcid_equip.h"
#include "omcid_oltreq.h"   /* omcid_oltreq_log: the pure tier's syslog line */
#include "omcid_persona.h"
#include "omcid_profile.h"
#include "sysglue/omcid_rb.h"
#include <stdio.h>
#include <string.h>

static const struct omcid_olt_hooks *g_hooks;
static struct mib *g_live;                 /* the live MIB of the last build (the row's default) */
static struct omcid_olt_id g_kept;         /* the kept record (g_loaded: read once) */
static u8 g_kept_act;                      /* its event: 0 = the OLT-G rule, else the rule's action … */
static u16 g_kept_cls;                     /* … on this class */
static bool g_loaded;
static struct omcid_olt_id g_build;        /* the record as the last MIB build took it: what a model's modes are decided on … */
static u8 g_build_act;                     /* … and its event (as g_kept_act / g_kept_cls) */
static u16 g_build_cls;
static bool g_epoch;                       /* an OLT MIB reset was seen (the identification it opens) … */
static bool g_made;                        /* … and an identification has been made since */
static bool g_kept_said;                   /* … and an OLT-G Set after it, not read, was counted and logged */
static bool g_rereg_queued;                /* one re-registration per build */
static u64 g_changed_ms;                   /* the newest change of the record in this process (0 = none) */
static struct omcid_olt_stats g_stats;
static const char REREG_LINE[] = "the OLT changed; the module restarts its registration as the stock ONT would";
static const char OLT_G_AFTER_LINE[] = "[omcid] the OLT named itself in an OLT-G Set after another of its requests had already "
				       "identified it since its last MIB reset: the module follows the OLT-G Set, where the stock ONT "
				       "keeps the first identification";
/* the same moment under a list that reads OLT-G only while the OLT is unidentified: the Set is not read, said once a session */
static const char OLT_G_KEPT_LINE[] = "[omcid] the OLT named itself in an OLT-G Set after another of its requests had already "
				      "identified it since its last MIB reset: the module keeps the first identification";

/* omcid.json `olt`: the provider's OLT-G Sets since the start — not cleared by a MIB reset */
static struct {
	bool set[3];                           /* vendor id (1), equipment id (2), version (3) */
	u8 vendor[4], equip[20], version[14];
	u64 ms;
} g_facts;

static const u8 G_SIZE[3] = { 4, 20, 14 };
static struct {
	const struct mib *mib;
	u8 a[3][20];                           /* attribute 1, 2, 3 (G_SIZE bytes of each) */
} g_note;
/* what the engine took of the frame omcid_olt_request last read (omcid_olt_g_frame) */
static struct {
	bool taken;                            /* a Set of OLT-G the engine's own class would take */
	u16 held;                              /* its attributes 1-3 the identity holds as it wrote them */
} g_frame;

void omcid_olt_hooks_set(const struct omcid_olt_hooks *h) { g_hooks = h; }

static int hexv(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c = (char)(c | 0x20);
	return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* "olt_g" | "set N" | "create N" (N 1-65535) of t[0..n) -> act, cls; false = not an event */
static bool by_parse(const char *t, u32 n, u8 *act, u16 *cls)
{
	u32 k, v = 0;
	if (n == 5u && !memcmp(t, "olt_g", 5)) {
		*act = 0;
		*cls = 0;
		return true;
	}
	if (n > 4u && !memcmp(t, "set ", 4)) {
		*act = OMCI_ACT_SET;
		k = 4;
	} else if (n > 7u && !memcmp(t, "create ", 7)) {
		*act = OMCI_ACT_CREATE;
		k = 7;
	} else {
		return false;
	}
	if (n - k > 5u || t[k] == '0')
		return false;
	for (; k < n; k++) {
		if (t[k] < '0' || t[k] > '9')
			return false;
		v = v * 10u + (u32)(t[k] - '0');
	}
	if (!v || v > 65535u)
		return false;
	*cls = (u16)v;
	return true;
}

/* the event act / cls as the record and the status spell it ("olt_g" | "set N" | "create N") into out; its length (0 = none fits) */
static u32 by_fmt(char *out, u32 cap, u8 act, u16 cls)
{
	int n = act ? snprintf(out, cap, "%s %u", act == OMCI_ACT_SET ? "set" : "create", (unsigned)cls) :
		      snprintf(out, cap, "olt_g");
	return n > 0 && (u32)n < cap ? (u32)n : 0u;
}

const struct omcid_olt_id *omcid_olt_kept(void)
{
	char t[64];
	long n;
	u32 e;
	if (g_loaded)
		return &g_kept;
	if (!g_hooks || !g_hooks->load)
		return &g_kept;
	g_loaded = true;
	memset(&g_kept, 0, sizeof g_kept);
	g_kept_act = 0;
	g_kept_cls = 0;
	g_stats.loads++;
	n = g_hooks->load(g_hooks->user, t, sizeof t);
	if (n < 38 || n > (long)OMCID_OLT_KEPT_MAX || t[36] != ' ')
		return &g_kept;   /* none, or not ours (the step-4 line had no event): no record — the next change rewrites it */
	e = (u32)n - (t[n - 1] == '\n' ? 1u : 0u);
	for (u32 i = 0; i < 18u; i++) {
		int h = hexv(t[2 * i]), l = hexv(t[2 * i + 1]);
		if (h < 0 || l < 0)
			return &g_kept;
		if (i < 4u)
			g_kept.vendor[i] = (u8)(h << 4 | l);
		else
			g_kept.version[i - 4u] = (u8)(h << 4 | l);
	}
	if (!by_parse(t + 37, e - 37u, &g_kept_act, &g_kept_cls)) {
		memset(&g_kept, 0, sizeof g_kept);
		g_kept_act = 0;
		g_kept_cls = 0;
		return &g_kept;
	}
	g_kept.known = true;
	return &g_kept;
}

u8 omcid_olt_kept_by(u16 *cls)
{
	(void)omcid_olt_kept();
	if (cls)
		*cls = g_kept_cls;
	return g_kept_act;
}

static bool vendor_named(const u8 v[4])
{
	return memcmp(v, "    ", 4) != 0 && memcmp(v, "\0\0\0\0", 4) != 0;
}

void omcid_olt_row(const struct mib *mib, struct omcid_olt_id *out)
{
	struct me *me;
	memset(out->vendor, ' ', sizeof out->vendor);
	memset(out->version, ' ', sizeof out->version);
	out->known = false;
	if (!mib)
		mib = g_live;
	me = mib ? mib_me_next((struct mib *)mib, 131, NULL) : NULL;
	if (!me || !me->cls)
		return;
	for (u8 i = 0; i < me->cls->nattr; i++) {
		const struct me_attr *a = &me->cls->attrs[i];
		if (a->offset + a->size > OMCID_ME_DATA_MAX)
			continue;
		if (a->number == 1 && a->size == sizeof out->vendor)
			memcpy(out->vendor, me->data + a->offset, sizeof out->vendor);
		else if (a->number == 3 && a->size == sizeof out->version)
			memcpy(out->version, me->data + a->offset, sizeof out->version);
	}
	out->known = vendor_named(out->vendor);
}

static void note_blank(const struct mib *mib)
{
	g_note.mib = mib;
	for (u32 i = 0; i < 3u; i++)
		memset(g_note.a[i], ' ', sizeof g_note.a[i]);   /* (the OLT-G init's own bytes: olt_g_init) */
}

/* OLT-G attribute n (1-3) of cls in its G.988 size, NULL = the class has none such */
static const struct me_attr *g_attr(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; cls && i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return cls->attrs[i].size == G_SIZE[n - 1u] && cls->attrs[i].offset + cls->attrs[i].size <= OMCID_ME_DATA_MAX ?
			       &cls->attrs[i] : NULL;
	return NULL;
}

/* the class in force takes the OLT's write of OLT-G attribute n: the row holds what the OLT wrote (else the note) */
static bool row_takes(const struct mib *mib, const struct me_class *cls, u8 n)
{
	struct omcid_attr_shown sh;
	omcid_attr_shown(mib, cls, n, &sh);
	return sh.writable;
}

/* the identity's attributes 1-3 (G_SIZE bytes of each, the rest of each 20 blank) */
static void named_read(const struct mib *mib, u8 a[3][20])
{
	struct me *me;
	for (u32 i = 0; i < 3u; i++)
		memset(a[i], ' ', sizeof a[i]);
	if (!mib)
		mib = g_live;
	me = mib ? mib_me_next((struct mib *)mib, 131, NULL) : NULL;
	if (!me || !me->cls)
		return;
	for (u8 n = 1; n <= 3; n++) {
		const struct me_attr *at = g_attr(me->cls, n);
		if (row_takes(mib, me->cls, n)) {
			if (at)
				memcpy(a[n - 1u], me->data + at->offset, G_SIZE[n - 1u]);
		} else if (g_note.mib == mib) {
			memcpy(a[n - 1u], g_note.a[n - 1u], G_SIZE[n - 1u]);
		}
	}
}

void omcid_olt_named(const struct mib *mib, struct omcid_olt_id *out, u8 *equip)
{
	u8 a[3][20];
	named_read(mib, a);
	memcpy(out->vendor, a[0], sizeof out->vendor);
	memcpy(out->version, a[2], sizeof out->version);
	out->known = vendor_named(out->vendor);
	if (equip)
		memcpy(equip, a[1], G_SIZE[1]);
}

static bool own_takes(const struct mib *mib, const struct me *me, const struct omci_msg *m, const u8 *val[3])
{
	const struct omcid_model_class *mc = omcid_model_of(me->cls);
	u16 mask, valid = omcid_me_drive_mask(mib, me->cls);
	u32 cur = 2;
	val[0] = val[1] = val[2] = NULL;
	if (m->content_len < 2u)
		return false;
	mask = (u16)((u32)m->content[0] << 8 | m->content[1]);
	for (u8 n = 1; n <= 16; n++) {
		u16 bit = (u16)(0x8000u >> (n - 1));
		const struct me_attr *at = NULL;
		const struct omcid_model_attr *ma;
		u16 prop;
		if (!(mask & bit))
			continue;
		for (u8 i = 0; i < me->cls->nattr; i++)
			if (me->cls->attrs[i].number == n)
				at = &me->cls->attrs[i];
		if (!at || !(valid & bit))
			return false;
		ma = omcid_model_attr(mc, n);
		prop = ma ? ma->prop : (u16)(at->writable ? OMCID_AP_WR : 0u);
		if (!(prop & OMCID_AP_WR) || (prop & OMCID_AP_NOT_SUPP))
			return false;
		if (cur + at->size > m->content_len)
			return false;
		if (n <= 3 && at->size == G_SIZE[n - 1u])
			val[n - 1u] = m->content + cur;
		cur += at->size;
	}
	return true;
}

static void olt_g_request(const struct mib *mib, const struct omci_msg *m)
{
	struct me *me = mib_me_find((struct mib *)mib, 131, m->instance);
	const u8 *val[3];
	u8 before[3][20], after[3][20];
	if (!me || !me->cls || !own_takes(mib, me, m, val))
		return;
	g_frame.taken = true;
	named_read(mib, before);
	for (u8 n = 1; n <= 3; n++)
		if (val[n - 1u] && !row_takes(mib, me->cls, n)) {
			if (g_note.mib != mib)
				note_blank(mib);
			memcpy(g_note.a[n - 1u], val[n - 1u], G_SIZE[n - 1u]);
		}
	named_read(mib, after);
	for (u8 n = 1; n <= 3; n++)
		if (val[n - 1u] && !memcmp(after[n - 1u], val[n - 1u], G_SIZE[n - 1u]))
			g_frame.held |= (u16)(0x8000u >> (n - 1));
	if (!memcmp(before, after, sizeof before))
		return;   /* nothing new for the engine */
	{
		struct omcid_olt_id id;
		omcid_olt_named(mib, &id, NULL);
		omcid_equip_olt_type(&id, val[0] != NULL);
	}
	omcid_olt_set(mib);
}

bool omcid_olt_g_frame(u16 *held)
{
	bool t = g_frame.taken;
	if (held)
		*held = g_frame.held;
	g_frame.taken = false;
	g_frame.held = 0;
	return t;
}

bool omcid_olt_cond_holds(const struct omcid_olt_cond *c, const struct omcid_olt_id *id)
{
	if (!c || !c->vlen)
		return true;
	return memcmp(id->version + c->voff, c->vmin, c->vlen) >= 0 &&
	       memcmp(id->version + c->voff, c->vmax, c->vlen) <= 0;
}

bool omcid_olt_mode_holds(const struct omcid_mode *m, const struct omcid_olt_id *id)
{
	bool named = id->known && vendor_named(id->vendor);
	if (m->ident && id->known != (m->ident == 1))
		return false;
	if (m->vendor_op && (named && memcmp(id->vendor, m->vendor, 4) == 0) != (m->vendor_op == 1))
		return false;
	return omcid_olt_cond_holds(&m->ver, id);
}

int omcid_mode_for(const struct omcid_persona *p, const struct omcid_olt_id *id)
{
	if (!p || !p->nmodes)
		return -1;
	for (u8 i = 0; i + 1u < p->nmodes; i++)
		if (omcid_olt_mode_holds(&p->modes[i], id))
			return i;
	return p->nmodes - 1;   /* the last: unconditional (the loader's rule) */
}

/* the record p's list is decided on: a family's follows the record at once (it shapes no MIB), a model's is the last build's */
static const struct omcid_olt_id *rec_of(const struct omcid_persona *p)
{
	return p && p->kind == OMCID_PK_FAMILY ? &g_kept : &g_build;
}

/* the event that made rec_of(p) (as omcid_olt_kept_by) */
static u8 rec_by(const struct omcid_persona *p, u16 *cls)
{
	bool now = p && p->kind == OMCID_PK_FAMILY;
	*cls = now ? g_kept_cls : g_build_cls;
	return now ? g_kept_act : g_build_act;
}

int omcid_mode_of(const struct omcid_persona *p)
{
	return omcid_mode_for(p, rec_of(p));
}

const struct omcid_olt_id *omcid_olt_built(void)
{
	return &g_build;
}

const struct omcid_persona *omcid_olt_walk(const struct omcid_profile *p)
{
	if (p && p->base && p->base->nmodes)
		return p->base;
	return p && p->family && p->family->nmodes ? p->family : NULL;
}

static bool moded(const struct omcid_profile *p)
{
	return omcid_olt_walk(p) != NULL;
}

void omcid_olt_build(struct mib *m)
{
	g_live = m;
	g_rereg_queued = false;
	if (g_note.mib == m)
		note_blank(m);   /* (the note goes with the row: the build's OLT-G is the init's blank) */
	if (!moded(omcid_profile_get())) {
		memset(&g_build, 0, sizeof g_build);   /* no persona states modes: nothing of the mechanism runs */
		g_build_act = 0;
		g_build_cls = 0;
		return;
	}
	g_build = *omcid_olt_kept();
	g_build_act = g_kept_act;
	g_build_cls = g_kept_cls;
	g_stats.decisions++;
}

void omcid_olt_unbind(void) { g_live = NULL; }

static void record_change(const struct omcid_profile *p, const struct omcid_olt_id *id, u8 act, u16 cls)
{
	char line[OMCID_OLT_KEPT_MAX + 1u];
	static const char HEX[] = "0123456789abcdef";
	u32 n;
	g_kept = *id;
	g_kept.known = true;
	g_kept_act = act;
	g_kept_cls = cls;
	for (u32 i = 0; i < 18u; i++) {
		u8 b = i < 4u ? g_kept.vendor[i] : g_kept.version[i - 4u];
		line[2 * i] = HEX[b >> 4];
		line[2 * i + 1] = HEX[b & 15u];
	}
	line[36] = ' ';
	n = by_fmt(line + 37, (u32)sizeof line - 38u, act, cls);   /* (room for the newline: OMCID_OLT_KEPT_MAX counts it) */
	if (n)
		line[37u + n++] = '\n';
	g_stats.stores++;
	g_changed_ms = g_hooks && g_hooks->now_ms ? g_hooks->now_ms(g_hooks->user) : 0;
	if (!g_changed_ms)
		g_changed_ms = 1;
	if (g_hooks && g_hooks->store && n)
		(void)g_hooks->store(g_hooks->user, line, 37u + n);
	if (p->base && p->base->nmodes && !g_rereg_queued &&
	    omcid_mode_for(p->base, &g_kept) != omcid_mode_of(p->base)) {
		g_rereg_queued = true;
		g_stats.reregs++;
		if (g_hooks && g_hooks->reregister)
			g_hooks->reregister(g_hooks->user, REREG_LINE);
	}
}

/* p's walk states OLT-G's own Set as a rule: it identifies only while the OLT is unidentified (the Huawei HGUs) */
static bool olt_g_while_open(const struct omcid_profile *p)
{
	const struct omcid_persona *q = omcid_olt_walk(p);
	for (u8 i = 0; q && i < q->nidentify; i++)
		if (q->identify[i].action == OMCI_ACT_SET && q->identify[i].cls == 131)
			return q->identify[i].open_only;
	return false;
}

void omcid_olt_set(const struct mib *m)
{
	const struct omcid_profile *p = omcid_profile_get();
	struct omcid_olt_id row;
	bool after;
	if (!moded(p) || !m || m->origin != OMCID_ORIGIN_OLT)
		return;   /* (the provider's OLT alone identifies: a command-line Set of OLT-G never does) */
	omcid_olt_named(m, &row, NULL);   /* (the identity: the row where the class takes the write, else the note — M23) */
	if (!row.known)
		return;   /* no OLT named: nothing to keep */
	after = g_epoch && g_made;   /* an identification was made since the OLT's last MIB reset */
	g_made = true;
	(void)omcid_olt_kept();
	if (g_kept.known && !memcmp(g_kept.vendor, row.vendor, 4) && !memcmp(g_kept.version, row.version, 14))
		return;   /* the same OLT: the record is not written again */
	/* Such a list keeps the session's first identification: else an OLT whose requests identify it one way and whose OLT-G
	 * another would move the record, and re-register the module, in every session. Only an identification made since the OLT's
	 * last MIB reset keeps OLT-G unread: where none was seen since the start OLT-G is read (the stock ONT starts on its
	 * saved type there), so an OLT that never resets the MIB identifies a module that has just started */
	if (after && olt_g_while_open(p)) {
		if (!g_kept_said) {
			g_kept_said = true;
			g_stats.olt_g_after++;
			omcid_oltreq_log(OMCID_LOG_NOTICE, "%s", OLT_G_KEPT_LINE);
		}
		return;
	}
	if (after) {
		g_stats.olt_g_after++;
		omcid_oltreq_log(OMCID_LOG_NOTICE, "%s", OLT_G_AFTER_LINE);
	}
	record_change(p, &row, 0, 0);
}

void omcid_olt_request(const struct mib *mib, const struct omci_msg *m)
{
	const struct omcid_profile *p;
	const struct omcid_persona *q;
	const struct omcid_ident_rule *r = NULL;
	struct omcid_olt_id id;
	g_frame.taken = false;
	g_frame.held = 0;
	if (!mib || !m || m->ak || m->db)
		return;
	if (m->action == OMCI_ACT_SET && m->class_id == 131)
		olt_g_request(mib, m);
	if (mib->origin != OMCID_ORIGIN_OLT || !moded(p = omcid_profile_get()))
		return;   /* (no persona states modes: nothing of the mechanism runs) */
	if (m->action == OMCI_ACT_MIB_RESET) {
		g_epoch = true;   /* the stock ONT starts an identification at every MIB reset (omcid_olt.h) */
		g_made = false;
		g_kept_said = false;
		g_stats.opened++;
		return;
	}
	if (m->action == OMCI_ACT_SET && m->class_id == 131)
		return;   /* (OLT-G's own rule names no vendor: it is read where the Set was learned, omcid_olt_set) */
	q = omcid_olt_walk(p);
	for (u8 i = 0; q && i < q->nidentify; i++)
		if (q->identify[i].action == m->action && q->identify[i].cls == m->class_id) {
			r = &q->identify[i];
			break;
		}
	if (!r || (r->open_only && !(g_epoch && !g_made)))
		return;
	g_made = true;
	g_stats.rule_fires++;
	(void)omcid_olt_kept();
	memset(id.vendor, ' ', sizeof id.vendor);   /* (the OLT-G init's blank: a vendor and a version none was named) */
	memset(id.version, ' ', sizeof id.version);
	id.known = true;
	if (vendor_named(r->vendor))
		memcpy(id.vendor, r->vendor, 4);
	if (g_kept.known && !memcmp(g_kept.vendor, id.vendor, 4))
		return;   /* the vendor the record holds: nothing new (a rule names no version) */
	record_change(p, &id, r->action, r->cls);
}

void omcid_olt_mode_render(const struct omcid_rb_ops *rb, const char *key, const struct omcid_profile *p)
{
	const struct omcid_persona *q = omcid_olt_walk(p);
	const struct omcid_olt_id *rec = rec_of(q);
	int k = omcid_mode_of(q);
	if (!q || k < 0) {
		rb->null(rb->u, key);
		return;
	}
	rb->table_open(rb->u, key);
	rb->str(rb->u, "name", q->modes[k].name);
	rb->array_open(rb->u, "modes");
	for (u8 i = 0; i < q->nmodes; i++)
		rb->str(rb->u, NULL, q->modes[i].name);
	rb->array_close(rb->u);
	rb->str(rb->u, "from", q == p->base ? "model" : "family");   /* THE LAYER WORDS */
	{
		bool known = true;
		for (u8 i = 0; i < q->nmib_unknown; i++)
			known = known && strcmp(q->mib_unknown[i], q->modes[k].name) != 0;
		rb->boolean(rb->u, "mib_known", known);
	}
	if (rec->known) {
		char by[16];
		u16 cls;
		u8 act = rec_by(q, &cls);
		rb->table_open(rb->u, "kept_olt");
		rb->hex(rb->u, "vendor", rec->vendor, sizeof rec->vendor);
		rb->hex(rb->u, "version", rec->version, sizeof rec->version);
		(void)by_fmt(by, sizeof by, act, cls);
		rb->str(rb->u, "by", by);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "kept_olt");
	}
	if (g_changed_ms)
		omcid_rb_unum(rb, "changed_s", g_changed_ms / 1000u);
	else
		rb->null(rb->u, "changed_s");
	rb->table_close(rb->u);
}

/* ---------------------------------------------------------------------- omcid.json `olt`: the provider's OLT-G Sets */
void omcid_olt_facts_note(const struct mib *mib, u16 held, u64 now_ms)
{
	u8 a[3][20];
	u8 *dst[3] = { g_facts.vendor, g_facts.equip, g_facts.version };
	named_read(mib, a);
	for (u8 n = 1; n <= 3; n++)
		if (held & (0x8000u >> (n - 1u))) {
			memcpy(dst[n - 1u], a[n - 1u], G_SIZE[n - 1u]);
			g_facts.set[n - 1u] = true;
		}
	g_facts.ms = now_ms;
}

static void facts_hex(const struct omcid_rb_ops *rb, const char *key, const u8 *b, u32 n, bool known)
{
	if (known)
		rb->hex(rb->u, key, b, n);
	else
		rb->null(rb->u, key);
}

void omcid_olt_facts_render(const struct omcid_rb_ops *rb)
{
	rb->table_open(rb->u, "olt");
	rb->boolean(rb->u, "known", g_facts.set[0]);
	facts_hex(rb, "vendor_id", g_facts.vendor, 4, g_facts.set[0]);
	facts_hex(rb, "equipment_id", g_facts.equip, 20, g_facts.set[1]);
	facts_hex(rb, "version", g_facts.version, 14, g_facts.set[2]);
	if (g_facts.set[0] || g_facts.set[1] || g_facts.set[2])
		omcid_rb_unum(rb, "set_mono_ms", g_facts.ms);
	else
		rb->null(rb->u, "set_mono_ms");
	rb->table_close(rb->u);
}

bool omcid_olt_facts_known(void) { return g_facts.set[0]; }

const struct omcid_olt_stats *omcid_olt_stats(void) { return &g_stats; }

void omcid_olt_reset(void)
{
	g_live = NULL;
	memset(&g_kept, 0, sizeof g_kept);
	memset(&g_build, 0, sizeof g_build);
	memset(&g_stats, 0, sizeof g_stats);
	memset(&g_facts, 0, sizeof g_facts);
	memset(&g_note, 0, sizeof g_note);
	memset(&g_frame, 0, sizeof g_frame);
	g_kept_act = 0;
	g_kept_cls = 0;
	g_build_act = 0;
	g_build_cls = 0;
	g_loaded = false;
	g_epoch = false;
	g_made = false;
	g_kept_said = false;
	g_rereg_queued = false;
	g_changed_ms = 0;
}
