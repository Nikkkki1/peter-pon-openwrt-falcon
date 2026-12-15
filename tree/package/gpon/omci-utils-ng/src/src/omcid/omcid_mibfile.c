/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx) */
#include "omcid_config.h"  /* the transform stage's configuration and its edit log */
#include "omcid_uni.h"
#include "omcid_persona.h" /* the persona's circuit-pack vendor */
#include "omcid_present.h"
#include "omcid_olt.h"     /* the base's mode in force (its text's sections) */
#include "base/base.h"
#include "omng_mibtok.h"
#include <string.h>
#include <stdio.h>

/* C strtoul/strtoull/strtol with base 0 (uClibc semantics): leading white space, one sign, 0x / 0 prefixes, the
 * first invalid character ends it, no digits = 0, overflow clamps (unsigned: all ones; signed: LONG_MAX / LONG_MIN). */
static u64 c_strto(const char *s, u32 bits, bool is_signed)
{
	u64 v = 0, lim = bits >= 64 ? ~0ull : ((1ull << bits) - 1);
	u32 base = 10;
	bool neg = false, ovf = false;
	while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
		s++;
	if (*s == '+' || *s == '-')
		neg = *s++ == '-';
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X') && hex_digit(s[2]) >= 0) {
		base = 16;
		s += 2;
	} else if (s[0] == '0') {
		base = 8;
	}
	for (;;) {
		int d = hex_digit(*s);
		if (d < 0 || (u32)d >= base)
			break;
		if (v > (lim - (u64)d) / base)
			ovf = true;
		else
			v = v * base + (u64)d;
		s++;
	}
	if (is_signed) {
		u64 smax = lim >> 1;
		if (ovf || v > smax + (neg ? 1 : 0))
			return neg ? (smax + 1) & lim : smax;   /* LONG_MIN / LONG_MAX */
		return neg ? (0 - v) & lim : v;
	}
	if (ovf)
		return lim;
	return neg ? (0 - v) & lim : v;
}

static void say(struct omcid_mibfile_res *res, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void say(struct omcid_mibfile_res *res, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(res->msg, sizeof res->msg, fmt, ap);
	va_end(ap);
}

static void say_create(struct omcid_mibfile_res *res, const struct mib *m, u16 cls_id, u16 inst, int err, const char *why)
{
	char at[96] = "";   /* (all sixteen: 87 characters) */
	u32 n = 0;
	for (u8 a = 1; a <= 16 && n < sizeof at; a++)
		if (m->create_refused & (u16)(0x8000u >> (a - 1)))
			n += (u32)snprintf(at + n, sizeof at - n, "%s%u", n ? ", " : ": its class refuses attribute(s) ", (unsigned)a);
	say(res, "[omcid] Managed Entity %u@%u creation error %d%s%s", cls_id, inst, err, at, why);
}

static const struct me_attr *class_attr(const struct me_class *cls, u8 n)
{
	if (!cls)
		return NULL;
	for (u8 i = 0; i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

static void put_be(u8 *p, u64 v, u32 size)
{
	for (u32 i = 0; i < size; i++)
		p[i] = (u8)(v >> (8 * (size - 1 - i)));
}

static int line_image(struct omci_ctx *ctx, struct mib *m, struct omng_mibtok_state *st, char *buf, u32 line,
		      struct omcid_mibfile_res *res, u16 *cls_out, u16 *inst_out, u32 *flags_out, u8 *data, u32 *nstored)
{
	u32 flags, len, attr;
	u16 cls_id, inst;
	u32 inst_full;
	const struct me_class *cls;
	const struct omcid_model_class *mc;
	char *tok;
	(void)ctx;

	OMNG_MIBTOK_CUT(buf, len);
	if (len < 2)
		return 0;

	tok = omng_mibtok_next(st, buf);
	if (!tok)
		return 0;
	if (*tok == '*' || *tok == '?') {
		flags = *tok == '*' ? 0u : OMCID_MECREATE_ACTIVE | OMCID_MECREATE_HIDDEN;
		tok = omng_mibtok_next(st, NULL);
		if (!tok)
			return 0;
	} else {
		flags = OMCID_MECREATE_ACTIVE;
	}
	cls_id = (u16)c_strto(tok, 32, true);
	tok = omng_mibtok_next(st, NULL);
	if (!tok)
		return 0;
	inst_full = (u32)c_strto(tok, 32, false);
	inst = (u16)inst_full;
	if ((u16)((u32)cls_id | inst_full) == 0)
		return 0;
	if (!(flags & OMCID_MECREATE_ACTIVE)) {
		res->inactive++;
		say(res, "[omcid] Managed Entity isn't active: class_id=%u instance_id=%u (line %d)", cls_id, inst, (int)line);
	}
	cls = mib_class_lookup(m, cls_id);
	if (!cls) {
		res->unsupported++;
		say(res, "[omcid] Pass non-supported Managed Entity with id=%u (line %d)", cls_id, (int)line);
		return 0;
	}
	mc = omcid_model_of(cls);
	memset(data, 0, OMCID_ME_DATA_MAX);
	attr = 1;
	tok = omng_mibtok_next(st, NULL);
	while (tok) {
		const struct me_attr *at = class_attr(cls, (u8)attr);
		const struct omcid_model_attr *ma = omcid_model_attr(mc, (u8)attr);
		const struct omcid_lib_class *oem = omcid_persona_class_fact((u16)cls_id);
		u32 omask = ma ? ma->omcc_mask : (at ? 0xffffu : 0u);
		u32 fmt, dlen = 0;
		if (!(omask & omcid_omcc_mask(m->ctx)) && !(oem && attr <= 16 && (oem->present & omci_attr_bit((u8)attr)))) {
			say(res, "[omcid] Attribute #%u:  version mask (0x%x) not supported %u@%u (line %d)",
			    attr, omask, cls_id, inst, (int)line);
			break;
		}
		if (!at) {
			say(res, "[omcid] Can't get attribute #%u size of %u@%u (line %d)", attr, cls_id, inst, (int)line);
			break;
		}
		fmt = ma ? ma->fmt : (at->size == 1 || at->size == 2 || at->size == 4 || at->size == 8 ? OMCID_FMT_UINT
												   : OMCID_FMT_STR);
		if (omng_mibtok_decode(tok, &dlen)) {
			say(res, "[omcid] Can't parse token '%s' on line %u", tok, line);
			return -1;
		}
		if (at->offset + at->size > OMCID_ME_DATA_MAX)
			return -1;
		switch (fmt) {
		case OMCID_FMT_PTR:
		case OMCID_FMT_BF:
		case OMCID_FMT_SINT:
		case OMCID_FMT_UINT:
		case OMCID_FMT_ENUM:
			if (at->size == 1 || at->size == 2 || at->size == 4) {
				put_be(data + at->offset, c_strto(tok, 32, false), at->size);
			} else if (at->size == 8) {
				put_be(data + at->offset, c_strto(tok, 64, false), 8);
			} else {
				say(res, "[omcid] Invalid Managed Entity %u@%uattribute #%u size = %u", cls_id, inst, attr,
				    (u32)at->size);
				return -1;
			}
			break;
		case OMCID_FMT_STR:
			memcpy(data + at->offset, tok, dlen < at->size ? dlen : at->size);
			break;
		case OMCID_FMT_TBL:
			say(res, "[omcid] Managed Entities with tableattribute could not be created!");
			return -1;
		default:
			say(res, "[omcid] Unknow ME attribute!");
			return -1;
		}
		attr++;
		tok = omng_mibtok_next(st, NULL);
		if (attr == 17)
			break;
	}
	*cls_out = cls_id;
	*inst_out = inst;
	*flags_out = flags;
	*nstored = attr - 1;   /* the attributes the line stored (the loop stops at the first it cannot) */
	return 1;
}

static void xf_log(struct omcid_mib_xform *xf, u8 kind, u16 cls, u16 from, u16 to, u8 attr, const u8 *b, u32 len);

/* 0, or the failed creation's error (the load fails with it) */
static int xf_ip_hosts(struct omci_ctx *ctx, struct mib *m, struct omcid_mibfile_res *res, struct omcid_mib_xform *xf)
{
	static u8 zero[OMCID_ME_DATA_MAX];
	const struct me *own;
	u32 shown = 0;
	xf->ip_hosts_no_base = false;
	if (!xf->ip_hosts)
		return 0;
	own = omcid_iphost_pick(m);
	if (!own || !omcid_me_uploaded(m, own)) {
		xf->ip_hosts_no_base = true;   /* the OLT is shown no IP host of the module's: none added (logged by omcid_cfg_log, in the
						* status) */
		return 0;
	}
	for (const struct me *me = mib_me_next(m, 134, NULL); me; me = mib_me_next(m, 134, me))
		shown += omcid_me_uploaded(m, me) ? 1u : 0u;
	for (u16 k = 0; shown < xf->ip_hosts && k < OMCID_IP_HOSTS_MAX; k++) {
		int err = 0;
		struct me *me;
		if (mib_me_find(m, 134, k))
			continue;              /* the template's own line for it stands */
		me = mib_me_create_ex(ctx, m, 134, k, OMCID_MECREATE_ACTIVE | OMCID_MECREATE_NO_IF, zero, &err);
		if (!me) {
			say_create(res, m, 134u, k, err, " (gpon.onu.ip_hosts)");
			return err ? err : -1;
		}
		res->created++;
		xf_log(xf, OMCID_XF_EDIT_ADD, 134, k, k, 0, NULL, 0);
		if (!omcid_me_uploaded(m, me))
			break;                 /* (an instance the model in force holds out of the upload: another adds nothing) */
		shown++;
	}
	return 0;
}

static void xf_log(struct omcid_mib_xform *xf, u8 kind, u16 cls, u16 from, u16 to, u8 attr, const u8 *b, u32 len)
{
	struct omcid_xf_edit *e;
	if (xf->nedit >= OMCID_XF_EDIT_MAX) {
		xf->edit_trunc = true;
		return;
	}
	e = &xf->edit[xf->nedit++];
	memset(e, 0, sizeof *e);
	e->kind = kind;
	e->cls = cls;
	e->from = from;
	e->to = to;
	e->attr = attr;
	e->len = (u8)(len > sizeof e->bytes ? sizeof e->bytes : len);
	if (b)
		memcpy(e->bytes, b, e->len);
}

/* attribute `attr` := v[0..n) when the line stored it (attr <= nstored) and its bytes differ; logged as `kind` */
static void xf_set(struct omcid_mib_xform *xf, const struct me_class *cls, u16 cls_id, u16 inst, u8 *data, u32 nstored,
		   u8 attr, const u8 *v, u32 n, u8 kind)
{
	const struct me_attr *at = class_attr(cls, attr);
	if (!at || attr > nstored || at->size != n || at->offset + n > OMCID_ME_DATA_MAX)
		return;
	if (memcmp(data + at->offset, v, n) == 0)
		return;
	memcpy(data + at->offset, v, n);
	xf_log(xf, kind, cls_id, inst, inst, attr, v, n);
}

/* the UNI-side MEs whose id is slot then port (omcid.sh mib_slot_patch: ME 11, 264, 329 + the ALU per-UNI MEs) */
static bool xf_slot_port(u16 c)
{
	return c == 11 || c == 264 || c == 329 || c == 65297 || c == 65301 || c == 65305 || c == 65306;
}

static void xform_line(struct omcid_mib_xform *xf, const struct me_class *cls, u16 cls_id, u16 *inst, u8 *data, u32 nstored,
		       bool own)
{
	u16 in = *inst, out = in;
	if (own && xf->slot >= 0) {
		u16 ss = (u16)xf->slot;
		if ((cls_id == 5 || cls_id == 6) && (in & 0xffu) == 0x01u)
			out = (u16)(0x0100u | ss);
		/* every port of slot 1 0x01PP -> 0xSSPP (POTS UNI-G 0x06PP kept) */
		else if (xf_slot_port(cls_id) && (in >> 8) == 0x01u)
			out = (u16)(ss << 8 | (in & 0xffu));
		if (out != in)
			xf_log(xf, OMCID_XF_EDIT_MOVE, cls_id, in, out, 0, NULL, 0);
		/* a priority queue's related port (attribute 6) 0x01PPqqqq -> 0xSSPPqqqq (upstream 0x80.. kept) */
		if (cls_id == 277) {
			const struct me_attr *at = class_attr(cls, 6);
			if (at && at->size == 4 && nstored >= 6 && data[at->offset] == 0x01u) {
				u8 v[4];
				memcpy(v, data + at->offset, 4);
				v[0] = (u8)ss;
				xf_set(xf, cls, cls_id, out, data, nstored, 6, v, 4, OMCID_XF_EDIT_VALUE);
			}
		}
	}
	*inst = out;
	if (xf->prx126 && cls_id == 329) {   /* (a template's line alone: a generated 329 line is never laid — engine-owned) */
		/* the 8311 / PRX126 VEIP: its TCP/UDP pointer (attribute 4) is the null pointer 0xffff */
		static const u8 nullp[2] = { 0xff, 0xff };
		xf_set(xf, cls, cls_id, out, data, nstored, 4, nullp, 2, OMCID_XF_EDIT_VALUE);
	}
	if (xf->ident && xf->id) {
		const struct omcid_ident *id = xf->id;
		if (cls_id == 256 && in == 0) {
			if (id->vendor_src == OMCID_ID_CONFIG)
				xf_set(xf, cls, cls_id, out, data, nstored, 1, id->vendor, sizeof id->vendor, OMCID_XF_EDIT_IDENT);
			if (id->version_set)
				xf_set(xf, cls, cls_id, out, data, nstored, 2, id->version, sizeof id->version, OMCID_XF_EDIT_IDENT);
		}
		if (cls_id == 257 && in == 0 && (id->equip_src == OMCID_ID_CONFIG || id->equip_pad))
			xf_set(xf, cls, cls_id, out, data, nstored, 1, id->equip, sizeof id->equip, OMCID_XF_EDIT_IDENT);
		if (cls_id == 6 && !(id->card_laid & (1u << gk_ucell_kind_of(6, 5)))) {
			if (id->vendor_src == OMCID_ID_CONFIG && !omcid_persona_quirk(OMCID_PQ_CP_VENDOR_FROM_MIB))
				xf_set(xf, cls, cls_id, out, data, nstored, 5, id->vendor, 4, OMCID_XF_EDIT_IDENT);
		}
		if (cls_id == 5 || cls_id == 6) {
			unsigned kc, ka, kw;
			for (u32 i = 0; i < 6u && gk_ucell_kind(i, &kc, &ka, &kw); i++)
				if (kc == cls_id && (id->card_laid & (1u << i)))
					xf_set(xf, cls, cls_id, out, data, nstored, (u8)ka, id->card_val[i], kw, OMCID_XF_EDIT_IDENT);
		}
	}
}

static int parse_line(struct omci_ctx *ctx, struct mib *m, struct omng_mibtok_state *st, char *buf, u32 line,
		      struct omcid_mibfile_res *res, struct omcid_mib_xform *xf, int filt)
{
	u8 data[OMCID_ME_DATA_MAX];
	u16 cls_id = 0, inst = 0;
	u32 flags = 0, nstored = 0, nedit = xf ? xf->nedit : 0u;
	bool trunc = xf && xf->edit_trunc;
	int err = 0, rc = line_image(ctx, m, st, buf, line, res, &cls_id, &inst, &flags, data, &nstored);
	if (rc <= 0)
		return rc;
	if (filt == 2)
		omcid_persona_row_image(mib_class_lookup(m, cls_id), cls_id, inst, data);
	if (xf && xf->active)
		xform_line(xf, mib_class_lookup(m, cls_id), cls_id, &inst, data, nstored, filt != 2);
	if (filt == 1 && (cls_id == 5 || cls_id == 6)) {
		const struct me_attr *t = class_attr(mib_class_lookup(m, cls_id), 1);
		int ani = t && nstored >= 1 && omcid_present_pon_type(data[t->offset]) ? omcid_present_ani_id() : -1;
		if (ani >= 0)
			inst = (u16)ani;
	}
	if (filt == 1 && !omcid_persona_inst_line_at(m, cls_id, inst)) {
		if (xf) {
			xf->nedit = nedit;
			xf->edit_trunc = trunc;
		}
		return 0;
	}
	/* the line laid at an id a row in force gives takes that row's upload statement */
	if (filt == 1 && omcid_persona_row_hides(cls_id, inst))
		flags |= OMCID_MECREATE_HIDDEN;
	if (!mib_me_create_ex(ctx, m, cls_id, inst, flags, data, &err)) {
		say_create(res, m, cls_id, inst, err, "");
		return err ? err : -1;
	}
	res->created++;
	return 0;
}

int omcid_mibfile_line(struct omci_ctx *ctx, struct mib *m, char *line, struct omcid_mibfile_res *res, u16 *cls,
		       u16 *inst, u32 *flags, u8 *data)
{
	struct omcid_mibfile_res dummy;
	struct omng_mibtok_state st;
	u32 nstored = 0;
	if (!res)
		res = &dummy;
	memset(res, 0, sizeof *res);
	st.end = line;
	st.real_end = line;
	return line_image(ctx, m, &st, line, 0, res, cls, inst, flags, data, &nstored);
}

int omcid_mibfile_load(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res)
{
	return omcid_mibfile_load_x(ctx, m, text, len, res, NULL);
}

int omcid_mibfile_section(const char *line, u32 len, const struct omcid_persona *p, int mode)
{
	const char *e = memchr(line, ']', len), *q = line + 1, *w;
	u32 nid = 0;
	bool any = false;
	if (!len || line[0] != '[' || !e)
		return -1;
	for (const char *t = e + 1; t < line + len; t++)
		if (*t != ' ' && *t != '\t' && *t != '\r' && *t != '\n')
			return -1;   /* nothing after the header */
	while (q < e && *q == ' ')
		q++;
	w = q;
	while (q < e && *q != ' ')
		q++;
	if ((u32)(q - w) == 6u && !memcmp(w, "common", 6)) {
		while (q < e && *q == ' ')
			q++;
		return q == e ? 1 : -1;
	}
	if ((u32)(q - w) != 4u || memcmp(w, "mode", 4))
		return -1;
	for (;;) {
		bool known = false;
		while (q < e && *q == ' ')
			q++;
		if (q >= e)
			break;
		w = q;
		while (q < e && *q != ' ')
			q++;
		if (++nid > 8u)
			return -1;
		for (u8 k = 0; p && k < p->nmodes; k++)
			if (strlen(p->modes[k].name) == (size_t)(q - w) && !memcmp(p->modes[k].name, w, (size_t)(q - w))) {
				known = true;
				any = any || (int)k == mode;
			}
		if (!known)
			return -1;
	}
	return nid ? (any ? 1 : 0) : -1;
}

static long line_class(const char *buf)
{
	char tok[16];
	u32 n = 0;
	const char *p = buf;
	while (*p == ' ')
		p++;
	if (*p == '*' || *p == '?') {
		while (*p && *p != ' ' && *p != '\n' && *p != '\r')
			p++;
		while (*p == ' ')
			p++;
	}
	if (!*p || *p == '#' || *p == '\n' || *p == '\r' || *p == '\'' || *p == '"')
		return -1;
	while (*p && *p != ' ' && *p != '#' && *p != '\n' && *p != '\r' && n < sizeof tok - 1)
		tok[n++] = *p++;
	tok[n] = 0;
	return (long)(u16)c_strto(tok, 32, true);
}

static int load_text(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res,
		     struct omcid_mib_xform *xf, const struct omcid_persona *sp, int mode, int filt)
{
	static char buf[OMNG_MIBTOK_LINE_CAP];
	struct omng_mibtok_state st;
	u32 pos = 0;
	int use = 1;
	st.end = buf;
	st.real_end = buf;
	while (pos < len) {
		u32 n;
		int rc;
		OMNG_MIBTOK_GETLINE(text, len, pos, buf, n);
		res->lines++;
		if (buf[0] == '[') {
			use = omcid_mibfile_section(buf, n, sp, mode);
			if (use < 0) {
				say(res, "[omcid] Unknown MIB section '%.*s' on line %u", (int)(strcspn(buf, "\r\n") < 40u ?
				    strcspn(buf, "\r\n") : 40u), buf, res->lines);
				res->err = -1;
				res->err_line = res->lines;
				return -1;
			}
			res->sections++;
			continue;
		}
		if (!use) {
			res->mode_skipped++;
			continue;
		}
		if (filt) {   /* a class the other text gives (the module's template / the model's lines) */
			long c = line_class(buf);
			if (c >= 0 && !omcid_persona_inst_line((u16)c, filt == 2))
				continue;
		}
		rc = parse_line(ctx, m, &st, buf, res->lines, res, xf, filt);
		if (rc) {
			res->err = rc;
			res->err_line = res->lines;
			return rc;
		}
	}
	return 0;
}

int omcid_mibfile_load_x(struct omci_ctx *ctx, struct mib *m, const char *text, u32 len, struct omcid_mibfile_res *res,
			 struct omcid_mib_xform *xf)
{
	struct omcid_mibfile_res dummy;
	const struct omcid_persona *b = omcid_persona_get();
	/* the mode sections of the base's own text, read in the base's mode in force (before any header: every mode) */
	const struct omcid_persona *sp = omcid_persona_shape_in_force() ? b : NULL;
	bool rows = b && b->inst;
	int rc;
	if (!res)
		res = &dummy;
	memset(res, 0, sizeof *res);
	if (xf) {                    /* the edit log is the LAST build's */
		xf->builds++;
		xf->nedit = 0;
		xf->edit_trunc = false;
	}
	rc = load_text(ctx, m, text, len, res, xf, sp, omcid_mode_of(sp), rows && !sp ? 1 : 0);
	for (u8 k = 0; !rc && rows && k < 2u; k++) {
		u32 tl = 0;
		const char *t = omcid_persona_inst_text(k ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL, &tl);
		if (t)
			rc = load_text(ctx, m, t, tl, res, xf, b, omcid_mode_of(b), 2);
	}
	if (!rc && xf && xf->active) {
		rc = xf_ip_hosts(ctx, m, res, xf);   /* after the last line (err_line 0: no line stopped it) */
		if (rc)
			res->err = rc;
	}
	return rc;
}

/* does a MIB text state class cls — the instance of its first line of that class, read as the loader reads a
 * line (line_class: the class; the tokenizer: the instance after it), in any section; -1 = no line of the text states it (the
 * library's rule "a class is stated by one of the model's text and its rows", omcid_library.c text_rows_one) */
long omcid_mibfile_text_inst(const char *text, u32 len, u16 cls)
{
	static char buf[OMNG_MIBTOK_LINE_CAP];
	u32 pos = 0;
	while (text && pos < len) {
		struct omng_mibtok_state st;
		char *tok;
		u32 n;
		OMNG_MIBTOK_GETLINE(text, len, pos, buf, n);
		if (buf[0] == '[' || line_class(buf) != (long)cls)
			continue;
		OMNG_MIBTOK_CUT(buf, n);
		st.end = st.real_end = buf;
		tok = n >= 2u ? omng_mibtok_next(&st, buf) : NULL;
		if (tok && (*tok == '*' || *tok == '?'))
			tok = omng_mibtok_next(&st, NULL);   /* (the class, after its own '*' / '?' token) */
		tok = tok ? omng_mibtok_next(&st, NULL) : NULL;
		if (tok)
			return (long)(u16)c_strto(tok, 32, false);
	}
	return -1;
}
