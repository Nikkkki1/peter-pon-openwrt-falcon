/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_asked.h"
#include "omcid_persona.h"
#include "../common/omng_prof_rows.h"   /* omng_prow_format: the text of the owner's row that answered */
#include "omcid_oltreq.h"   /* omcid_oltreq_mono: the CLOCK_MONOTONIC second every record of omcid's documents uses */
#include "omcid_equip.h"    /* omcid_equip_uptime_us: the envelope's uptime_s */
#include "omcid_rbjson.h"
#include "../common/omng_status.h"
#include "sysglue/omcid_rb.h"
#include <stdio.h>
#include <string.h>
#if defined(__mips__)
#include "slog/slog.h"
#include <syslog.h>
#include <unistd.h>
#endif

static struct omcid_asked_row g_row[OMCID_ASKED_ROWS];
static u32 g_nrow;
static struct omcid_asked_cls g_cls[OMCID_ASKED_CLASSES];
static u32 g_ncls;
static struct omcid_asked_counts g_c;
static bool g_have_reset;
static u32 g_touch;                   /* requests recorded (the eviction's order) */
/* the refusal whose NEXT request is not seen yet (its `after`), and the newest refusal since the last OLT MIB reset */
static struct { bool on; u32 row; u16 cls, inst, tci; u8 action; } g_pend;
static s32 g_last_ref = -1;
static struct {
	s32 pid;
	const char *path;
	u32 since_s;
	bool dirty, wrote;
	u64 last_write_ms;
} D;

u32 omcid_asked_bytes(void)
{
	return (u32)(sizeof g_row + sizeof g_cls + sizeof g_c + sizeof g_pend + sizeof D);
}

void omcid_asked_reset(void)
{
	memset(g_row, 0, sizeof g_row);
	memset(g_cls, 0, sizeof g_cls);
	memset(&g_c, 0, sizeof g_c);
	memset(&g_pend, 0, sizeof g_pend);
	g_nrow = g_ncls = 0;
	g_have_reset = false;
	g_touch = 0;
	g_last_ref = -1;
	D.since_s = omcid_oltreq_mono();
	D.dirty = true;
	D.wrote = false;
	D.last_write_ms = 0;
}

void omcid_asked_init(s32 pid, const char *path)
{
	D.pid = pid;
	D.path = path;
	omcid_asked_reset();
}

void omcid_asked_counts(struct omcid_asked_counts *c)
{
	if (c)
		*c = g_c;
}
const struct omcid_asked_row *omcid_asked_row_at(u32 i) { return i < g_nrow ? &g_row[i] : NULL; }
const struct omcid_asked_cls *omcid_asked_cls_at(u32 i) { return i < g_ncls ? &g_cls[i] : NULL; }

/* ================================================================================================ the names */
const char *omcid_asked_kind_name(u8 k)
{
	static const char *const n[OMCID_ASK__N] = { "carried_out", "kept", "as_oem", "refused", "owner" };
	return k < OMCID_ASK__N ? n[k] : "carried_out";
}

const char *omcid_asked_why_name(u8 w)
{
	static const char *const n[OMCID_WHY__N] = {
		NULL, "processing", "not_supported", "parameter", "unknown_class", "unknown_instance", "busy", "exists", "attribute",
		"other", "driver", "memory", "mib_full", "oem_refuses", "own_entity", "oem_lacks_class",
	};
	return w < OMCID_WHY__N ? n[w] : "other";
}

const char *omcid_asked_action_name(u8 a)
{
	switch (a) {
	case OMCI_ACT_CREATE:            return "create";
	case OMCI_ACT_DELETE:            return "delete";
	case OMCI_ACT_SET:               return "set";
	case OMCI_ACT_GET:               return "get";
	case OMCI_ACT_GET_ALL_ALARMS:    return "get_all_alarms";
	case OMCI_ACT_GET_ALL_ALARMS_NEXT: return "get_all_alarms_next";
	case OMCI_ACT_MIB_UPLOAD:        return "mib_upload";
	case OMCI_ACT_MIB_UPLOAD_NEXT:   return "mib_upload_next";
	case OMCI_ACT_MIB_RESET:         return "mib_reset";
	case OMCI_ACT_TEST:              return "test";
	case OMCI_ACT_SW_DL_START:       return "start_download";
	case OMCI_ACT_SW_DL_SECTION:     return "download_section";
	case OMCI_ACT_SW_DL_END:         return "end_download";
	case OMCI_ACT_SW_ACTIVATE:       return "activate_image";
	case OMCI_ACT_SW_COMMIT:         return "commit_image";
	case OMCI_ACT_SYNC_TIME:         return "synchronize_time";
	case OMCI_ACT_REBOOT:            return "reboot";
	case OMCI_ACT_GET_NEXT:          return "get_next";
	case OMCI_ACT_GET_CURRENT:       return "get_current_data";
	case OMCI_ACT_SET_TABLE:         return "set_table";
	default:                         return "other";
	}
}

/* the responses with no result byte (G.988 A.2.13 / A.2.14 / A.2.11 / A.2.12): MIB upload (its first bytes are the number of
 * upload-next commands), MIB upload next (an ME's class, instance and data), Get all alarms (the command count), Get all alarms
 * next (an ME's alarm bitmap) */
static bool no_result_byte(u8 a)
{
	return a == OMCI_ACT_MIB_UPLOAD || a == OMCI_ACT_MIB_UPLOAD_NEXT || a == OMCI_ACT_GET_ALL_ALARMS ||
	       a == OMCI_ACT_GET_ALL_ALARMS_NEXT;
}

static bool is_write(u8 a)
{
	return a == OMCI_ACT_CREATE || a == OMCI_ACT_DELETE || a == OMCI_ACT_SET || a == OMCI_ACT_SET_TABLE;
}

/* ================================================================================================ the answer */
static u8 why_of_code(u8 r)
{
	switch (r) {
	case OMCI_MR_PROC_ERR:        return OMCID_WHY_PROCESSING;
	case OMCI_MR_NOT_SUPPORTED:   return OMCID_WHY_NOT_SUPPORTED;
	case OMCI_MR_PARAM_ERR:       return OMCID_WHY_PARAMETER;
	case OMCI_MR_UNKNOWN_ME:      return OMCID_WHY_UNKNOWN_CLASS;
	case OMCI_MR_UNKNOWN_ME_INST: return OMCID_WHY_UNKNOWN_INSTANCE;
	case OMCI_MR_DEVICE_BUSY:     return OMCID_WHY_BUSY;
	case OMCI_MR_INSTANCE_EXISTS: return OMCID_WHY_EXISTS;
	case OMCI_MR_ATTR_FAILED:     return OMCID_WHY_ATTRIBUTE;
	default:                      return OMCID_WHY_OTHER;
	}
}

static bool promiscuous(void) { return omcid_persona_unsupported() == OMCID_UNSUP_SUCCESS; }

u8 omcid_asked_result(u8 action, const struct omci_rsp *r)
{
	if (!r || !r->clen || no_result_byte(action))
		return (u8)OMCI_MR_OK;
	return r->content[0];
}

u8 omcid_asked_classify(const struct omcid_asked_obs *o, u8 *why)
{
	bool policy = !omcid_persona_replaces_policy();   /* the default policy answered (no strict / promiscuous device) */
	u8 w = OMCID_WHY_NONE, k;
	if (o->fixed) {
		/* a fixed answer, whatever the result — the owner's row, or the stock ONT's own (the library's) */
		k = o->owner ? OMCID_ASK_OWNER : OMCID_ASK_AS_OEM;
	} else if (o->result == 0xff) {
		k = OMCID_ASK_CARRIED_OUT;                     /* the protocol asks no answer (an AR=0 download section) */
	} else if (o->result == OMCI_MR_OK) {
		if (o->served || o->held_read)
			k = OMCID_ASK_KEPT;                    /* the store answered, or a Get carries a value it HELD */
		else if (o->rewritten)
			k = is_write(o->action) && (!promiscuous() || o->kept) ? OMCID_ASK_KEPT : OMCID_ASK_AS_OEM;
		else if (omcid_persona_sink(o->cls) && is_write(o->action))
			k = OMCID_ASK_KEPT;                    /* a persona's store-only class */
		else
			k = OMCID_ASK_CARRIED_OUT;
	} else {
		k = OMCID_ASK_REFUSED;
		if (o->cause == OMCID_RES_DRIVER)
			w = OMCID_WHY_DRIVER;
		else if (o->cause == OMCID_RES_MEMORY)
			w = OMCID_WHY_MEMORY;
		else if (o->cause == OMCID_RES_MIB)
			w = OMCID_WHY_MIB_FULL;
		else if (o->oem_value || (policy && !o->served && omcid_persona_refusal(o->cls, o->action)))
			w = OMCID_WHY_OEM_REFUSES;
		else if (policy && !o->served && !o->rewritten && omcid_accept_excepted(o->cls) &&
			 (is_write(o->action) || o->own == OMCI_MR_UNKNOWN_ME || o->own == OMCI_MR_UNKNOWN_ME_INST))
			w = OMCID_WHY_OWN_ENTITY;
		else if (policy && !o->served && !o->rewritten && !omcid_persona_known(o->cls))
			w = OMCID_WHY_OEM_LACKS_CLASS;
		else
			w = why_of_code(o->result);
	}
	if (why)
		*why = w;
	return k;
}

/* ================================================================================================ the record */
static struct omcid_asked_row *row_get(u16 cls, u8 action, u8 kind, u8 result, u8 why, const char *text, u32 now, u32 *idx,
				       u8 own)
{
	u32 i, old = OMCID_ASKED_ROWS;
	struct omcid_asked_row *r;
	if (!text)
		text = "";
	for (i = 0; i < g_nrow; i++) {
		r = &g_row[i];
		if (r->cls == cls && r->action == action && r->kind == kind && r->result == result && r->why == why &&
		    str_eq(r->row, text)) {
			*idx = i;
			return r;
		}
	}
	if (g_nrow < OMCID_ASKED_ROWS) {
		i = g_nrow++;
	} else {
		/* full: the oldest carried_out row gives way (a refusal row never does: `after` lands on it) */
		for (i = 0; i < g_nrow; i++)
			if (g_row[i].kind == OMCID_ASK_CARRIED_OUT && (old == OMCID_ASKED_ROWS || g_row[i].touch < g_row[old].touch))
				old = i;
		if (old == OMCID_ASKED_ROWS) {
			g_c.rows_dropped++;
			return NULL;
		}
		i = old;
		g_c.rows_evicted++;
	}
	r = &g_row[i];
	memset(r, 0, sizeof *r);
	strlcpy(r->row, text, sizeof r->row);
	r->cls = cls;
	r->action = action;
	r->kind = kind;
	r->result = result;
	r->why = why;
	r->own = own;
	r->first_s = now;
	*idx = i;
	return r;
}

static void row_inst(struct omcid_asked_row *r, u16 inst)
{
	for (u32 i = 0; i < r->ninst; i++)
		if (r->inst[i] == inst)
			return;
	if (r->ninst < OMCID_ASKED_INST)
		r->inst[r->ninst++] = inst;
	else
		r->inst_more = true;
}

static struct omcid_asked_cls *cls_get(u16 cls, u32 now)
{
	u32 i, old = 0;
	struct omcid_asked_cls *c;
	for (i = 0; i < g_ncls; i++)
		if (g_cls[i].cls == cls)
			return &g_cls[i];
	if (g_ncls < OMCID_ASKED_CLASSES) {
		i = g_ncls++;
	} else {
		for (i = 1; i < g_ncls; i++)   /* full: the class seen least lately gives way */
			if (g_cls[i].touch < g_cls[old].touch)
				old = i;
		i = old;
		g_c.classes_dropped++;
	}
	c = &g_cls[i];
	memset(c, 0, sizeof *c);
	c->cls = cls;
	c->first_s = now;
	return c;
}

static void sat_inc(u32 *v)
{
	if (*v != 0xffffffffu)
		(*v)++;
}

static void mask_count(u32 cnt[16], u16 mask)
{
	for (u32 n = 1; n <= 16; n++)
		if (mask & (0x8000u >> (n - 1)))
			sat_inc(&cnt[n - 1]);
}

static void expects(const struct omcid_asked_obs *o, u32 now)
{
	struct omcid_asked_cls *c;
	u16 mask = o->content && o->content_len >= 2 ? (u16)((u32)o->content[0] << 8 | o->content[1]) : 0;
	switch (o->action) {
	case OMCI_ACT_GET: case OMCI_ACT_GET_CURRENT: case OMCI_ACT_GET_NEXT:
	case OMCI_ACT_SET: case OMCI_ACT_SET_TABLE:
	case OMCI_ACT_CREATE: case OMCI_ACT_DELETE: case OMCI_ACT_TEST:
		break;
	default:
		return;   /* the MIB itself (reset / upload), alarms, the download, time, reboot: the ledger's rows say them */
	}
	c = cls_get(o->cls, now);
	c->last_s = now;
	c->touch = g_touch;
	switch (o->action) {
	case OMCI_ACT_GET: case OMCI_ACT_GET_CURRENT: case OMCI_ACT_GET_NEXT:
		mask_count(c->read, mask);
		break;
	case OMCI_ACT_SET: case OMCI_ACT_SET_TABLE:
		mask_count(c->written, mask);
		break;
	case OMCI_ACT_CREATE:
		sat_inc(&c->creates);
		break;
	case OMCI_ACT_DELETE:
		sat_inc(&c->deletes);
		break;
	default: {   /* Test: which test (the select byte), never a value */
		u8 sel;
		bool have = false;
		sat_inc(&c->tests);
		if (!o->content || !o->content_len)
			break;
		sel = o->content[0];
		for (u32 i = 0; i < c->ntest; i++)
			have |= c->test_sel[i] == sel;
		if (!have && c->ntest < OMCID_ASKED_TESTSEL)
			c->test_sel[c->ntest++] = sel;
		else if (!have)
			c->test_more = true;
		break;
	}
	}
}

void omcid_asked_note(const struct omcid_asked_obs *o)
{
	u32 now = omcid_oltreq_mono(), idx = 0;
	struct omcid_asked_row *r;
	u8 kind, why;
	bool reset;
	if (!o)
		return;
	reset = o->cls == 2 && o->action == OMCI_ACT_MIB_RESET;
	sat_inc(&g_c.requests);
	g_touch++;
	/* what the OLT did after the previous refusal: this request */
	if (g_pend.on) {
		struct omcid_asked_row *p = &g_row[g_pend.row];
		if (reset)
			sat_inc(&p->reset);
		else if (o->cls == g_pend.cls && o->action == g_pend.action && o->inst == g_pend.inst)
			sat_inc(&p->retried);
		else
			sat_inc(&p->moved_on);
		g_pend.on = false;
	}
	if (reset) {
		sat_inc(&g_c.mib_resets);
		g_c.last_reset_s = now;
		g_have_reset = true;
		if (g_last_ref >= 0)
			sat_inc(&g_row[g_last_ref].last_before_reset);
		g_last_ref = -1;
	}
	kind = omcid_asked_classify(o, &why);
	sat_inc(&g_c.by_kind[kind]);
	{
		char text[32] = "";
		if (kind == OMCID_ASK_OWNER && o->owner)
			omng_prow_format(o->owner, text, sizeof text);
		r = row_get(o->cls, o->action, kind, o->result, why, text, now, &idx, o->own);
	}
	if (r) {
		sat_inc(&r->n);
		r->last_s = now;
		r->touch = g_touch;
		row_inst(r, o->inst);
		if (kind == OMCID_ASK_REFUSED) {
			g_pend.on = true;
			g_pend.row = idx;
			g_pend.cls = o->cls;
			g_pend.inst = o->inst;
			g_pend.action = o->action;
			g_pend.tci = o->tci;
			g_last_ref = (s32)idx;
		}
	}
	expects(o, now);
	D.dirty = true;
}

void omcid_asked_retx(u16 tci)
{
	sat_inc(&g_c.retransmitted);
	if (g_pend.on && g_pend.tci == tci) {
		sat_inc(&g_row[g_pend.row].retried);
		g_pend.on = false;
	}
	D.dirty = true;
}

/* ================================================================================================ the document */
static const char *class_name(u16 cls)
{
	const struct omcid_model_class *mc = omcid_model_find(cls);
	return mc && mc->name && mc->name[0] ? mc->name : NULL;
}

static const char *rule_name(void)
{
	if (!omcid_persona_replaces_policy())
		return "default";
	return promiscuous() ? "promiscuous" : "strict";
}

static void attr_map(const struct omcid_rb_ops *rb, const char *name, const u32 cnt[16])
{
	char k[4];
	rb->table_open(rb->u, name);
	for (u32 n = 1; n <= 16; n++)
		if (cnt[n - 1]) {
			snprintf(k, sizeof k, "%u", (unsigned)n);
			rb->u32(rb->u, k, cnt[n - 1]);
		}
	rb->table_close(rb->u);
}

static void render_row(const struct omcid_rb_ops *rb, const struct omcid_asked_row *r)
{
	rb->table_open(rb->u, NULL);
	rb->u32(rb->u, "class", r->cls);
	omcid_rb_kstr(rb, "name", class_name(r->cls));
	rb->str(rb->u, "action", omcid_asked_action_name(r->action));
	rb->u32(rb->u, "mt", r->action);
	rb->str(rb->u, "answer", omcid_asked_kind_name(r->kind));
	if (r->result == 0xff)
		rb->null(rb->u, "result");
	else
		rb->u32(rb->u, "result", r->result);
	omcid_rb_kstr(rb, "why", omcid_asked_why_name(r->why));
	rb->u32(rb->u, "n", r->n);
	rb->u32(rb->u, "first_s", r->first_s);
	rb->u32(rb->u, "last_s", r->last_s);
	rb->array_open(rb->u, "instances");
	for (u32 i = 0; i < r->ninst; i++)
		rb->u32(rb->u, NULL, r->inst[i]);
	rb->array_close(rb->u);
	rb->boolean(rb->u, "instances_more", r->inst_more);
	if (r->kind == OMCID_ASK_REFUSED) {
		rb->table_open(rb->u, "after");
		rb->u32(rb->u, "retried", r->retried);
		rb->u32(rb->u, "moved_on", r->moved_on);
		rb->u32(rb->u, "reset", r->reset);
		rb->u32(rb->u, "last_before_reset", r->last_before_reset);
		rb->table_close(rb->u);
	} else {
		rb->null(rb->u, "after");
	}
	if (r->kind == OMCID_ASK_OWNER && r->row[0])
		rb->str(rb->u, "row", r->row);   /* the owner's gpon.onu.persona_answer row that answered */
	else
		rb->null(rb->u, "row");
	rb->table_close(rb->u);
}

static void render_cls(const struct omcid_rb_ops *rb, const struct omcid_asked_cls *c)
{
	rb->table_open(rb->u, NULL);
	rb->u32(rb->u, "class", c->cls);
	omcid_rb_kstr(rb, "name", class_name(c->cls));
	attr_map(rb, "read", c->read);
	attr_map(rb, "written", c->written);
	rb->u32(rb->u, "creates", c->creates);
	rb->u32(rb->u, "deletes", c->deletes);
	rb->u32(rb->u, "tests", c->tests);
	rb->array_open(rb->u, "test_select");
	for (u32 i = 0; i < c->ntest; i++)
		rb->u32(rb->u, NULL, c->test_sel[i]);
	rb->array_close(rb->u);
	rb->boolean(rb->u, "test_select_more", c->test_more);
	rb->u32(rb->u, "first_s", c->first_s);
	rb->u32(rb->u, "last_s", c->last_s);
	rb->table_close(rb->u);
}

static void members(const struct omcid_rb_ops *rb)
{
	const struct omcid_persona *p = omcid_persona_get();
	u32 ord[OMCID_ASKED_CLASSES];
	rb->u32(rb->u, "since_s", D.since_s);
	rb->str(rb->u, "rule", rule_name());
	omcid_rb_kstr(rb, "persona", p ? p->name : NULL);
	rb->u32(rb->u, "requests", g_c.requests);
	rb->u32(rb->u, "retransmitted", g_c.retransmitted);
	rb->u32(rb->u, "mib_resets", g_c.mib_resets);
	if (g_have_reset)
		rb->u32(rb->u, "last_reset_s", g_c.last_reset_s);
	else
		rb->null(rb->u, "last_reset_s");
	rb->table_open(rb->u, "totals");
	for (u8 k = 0; k < OMCID_ASK__N; k++)
		rb->u32(rb->u, omcid_asked_kind_name(k), g_c.by_kind[k]);
	rb->table_close(rb->u);
	rb->u32(rb->u, "rows_dropped", g_c.rows_dropped);
	rb->u32(rb->u, "rows_evicted", g_c.rows_evicted);
	rb->u32(rb->u, "classes_dropped", g_c.classes_dropped);
	rb->array_open(rb->u, "asked");
	for (u32 i = 0; i < g_nrow; i++)
		render_row(rb, &g_row[i]);
	rb->array_close(rb->u);
	/* the expectations by class number (an insertion sort of indexes: at most OMCID_ASKED_CLASSES) */
	for (u32 i = 0; i < g_ncls; i++) {
		u32 j = i;
		while (j && g_cls[ord[j - 1]].cls > g_cls[i].cls) {
			ord[j] = ord[j - 1];
			j--;
		}
		ord[j] = i;
	}
	rb->array_open(rb->u, "expects");
	for (u32 i = 0; i < g_ncls; i++)
		render_cls(rb, &g_cls[ord[i]]);
	rb->array_close(rb->u);
}

void omcid_asked_ubus(const struct omcid_rb_ops *rb)
{
	members(rb);
}

u32 omcid_asked_doc(char *buf, u32 cap, u32 uptime_s, u32 mono_s)
{
	struct omcid_rbjson j;
	strbuf sb;
	sb_init(&sb, buf, cap);
	omng_env_open(&sb, OMCID_ASKED_TOOL, "omci-utils-ng omcid 1", D.pid);
	sb_puts(&sb, ",\"" OMCID_ASKED_TOOL "\":{");
	members(omcid_rbjson_init(&j, &sb, false));
	sb_putc(&sb, '}');
	omng_env_close(&sb, uptime_s, mono_s);
	return sb.overflow ? 0u : sb.len;
}

/* false = the write failed: the caller tries again. (A document over its bound is no failed write: it would not fit the next time) */
static bool doc_write(void)
{
	bool ok = true;
#if defined(__mips__)
	_Static_assert(OMCID_ASKED_DOC_CAP <= OMCID_DOC_SCRATCH_MAX, "the ledger's bound fits the documents' array");
	char *const buf = omcid_doc_scratch;   /* (omcid_rbjson.h: shared with the other status files' writers) */
	u64 us = 0;
	u32 n;
	if (!D.path)
		return true;
	(void)omcid_equip_uptime_us(&us);
	n = omcid_asked_doc(buf, OMCID_ASKED_DOC_CAP, (u32)(us / 1000000u), omcid_oltreq_mono());
	if (n)
		ok = omng_status_write(D.path, buf, n) == 0;
	else
		slog(LOG_ERR, "[omcid] %s not written: larger than %u bytes", D.path, (unsigned)OMCID_ASKED_DOC_CAP);
#endif
	return ok;
}

void omcid_asked_tick(u64 now_ms)
{
	if (!D.dirty || (D.wrote && now_ms - D.last_write_ms < OMCID_ASKED_WRITE_MS))
		return;
	D.wrote = true;
	D.last_write_ms = now_ms;
	D.dirty = !doc_write();   /* (a write that failed: again when the interval ends) */
}

void omcid_asked_flush(void)
{
	if (D.dirty)
		D.dirty = !doc_write();
}

u32 omcid_asked_reads(u16 cls, u8 attr)
{
	for (u32 i = 0; attr >= 1u && attr <= 16u && i < g_ncls; i++)
		if (g_cls[i].cls == cls)
			return g_cls[i].read[attr - 1u];
	return 0;
}

void omcid_asked_unknown_render(const struct omcid_rb_ops *rb, const char *const *attrs, u32 n)
{
	rb->array_open(rb->u, "asked_unknown");
	for (u32 i = 0; i < n; i++) {
		unsigned c = 0, a = 0;
		char tail;
		u32 r;
		if (!attrs[i] || sscanf(attrs[i], "%u.%u%c", &c, &a, &tail) != 2 || c > 0xffffu || a < 1u || a > 16u)
			continue;   /* (not CLASS.ATTRIBUTE: a coordinate of another form names no attribute the OLT reads) */
		if (!(r = omcid_asked_reads((u16)c, (u8)a)))
			continue;
		rb->table_open(rb->u, NULL);
		rb->str(rb->u, "attr", attrs[i]);
		rb->u32(rb->u, "reads", r);
		rb->table_close(rb->u);
	}
	rb->array_close(rb->u);
}
