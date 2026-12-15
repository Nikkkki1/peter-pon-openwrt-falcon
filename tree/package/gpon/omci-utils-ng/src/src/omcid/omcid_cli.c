/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_cli.h"
#include "omcid_alarm.h"   /* meas: omcid_alarm_set_by_id; meads: omcid_avc_send / omcid_class_avc_mask */
#include "omcid_table.h"   /* meg / mda: a table attribute's rows (the class's tbl->copy) */
#include "omcid_qos.h"     /* omcid_omcc_mask: the daemon's OMCC bit */
#include "omcid_misc.h"    /* the misc group's get hooks and table copies (kept outside its me_class) */
#include "omcid_equip.h"   /* omcid_onu_g_logical_readout: ONU-G 10 / 11 as the OLT reads them */
#include "omcid_swimage.h"  /* swiu: the ME 7 class + the download CRC */
#include "omcid_powershed.h"   /* acoff / acon: ME 133's AC-power arms */
#include "omcid_pm.h"          /* ie: pm_interval_end */
#include "omcid_ubusapi.h"
#include "omcid_persona.h"     /* a class the stock ONT denies is not uploaded (omcid_persona_class_denied) */
#include "omcid_present.h"     /* a shown entity's record (omcid_mer_collect_shown) */
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>

enum {
	CE_OK = 0,
	CE_ERROR = -1,
	CE_BOUNDS = -2,
	CE_NO_BITMAP = -3,       /* meas: the class carries no alarm bitmap */
	CE_ATTR = -7,
	CE_CLASS = -8,
	CE_EXISTS = -10,         /* mec: the instance exists */
	CE_ME = -11,
	CE_PARAM = -14,          /* meads: byte count != size, attribute not writable / not valid; meg: interval >= 3 */
};

static omcid_cli_rx_fn g_rx;
#define CLI_ACTION_TIMEOUT_DEFAULT 900u
static u32 g_action_timeout = CLI_ACTION_TIMEOUT_DEFAULT;

void omcid_cli_set_rx(omcid_cli_rx_fn fn) { g_rx = fn; }
u32 omcid_cli_action_timeout(void) { return g_action_timeout; }
static void dbg_levels_reset(void);
static bool g_quit;
void omcid_cli_reset(void)
{
	g_action_timeout = CLI_ACTION_TIMEOUT_DEFAULT;
	g_quit = false;
	dbg_levels_reset();
}

struct cli {
	struct omci_ctx *ctx;
	struct mib *mib;
	strbuf *out;
};

static void pr(struct cli *c, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void pr(struct cli *c, const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	sb_vprintf(c->out, fmt, ap);
	va_end(ap);
}

/* =========================================================================================== lib_cli pieces */
static bool c_space(char ch) { return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\v' || ch == '\f' || ch == '\r'; }

/* lib_cli remove_whitespaces: leading white space dropped; within, a run keeps its FIRST character unless the run reaches
 * the end of the string (one trailing blank of a longer run survives — faithful) */
static char *ws_squeeze(char *str)
{
	char *buf = str, *rd, *wr;
	int i = 0;
	while (*buf && c_space(*buf))
		buf++;
	rd = wr = buf;
	for (; *rd; rd++) {
		if (c_space(*rd)) {
			if (i == 0 && rd[1] != '\0') {
				*wr++ = *rd;
				i++;
			}
		} else {
			i = 0;
			*wr++ = *rd;
		}
	}
	if (wr != rd)
		*wr = '\0';
	return buf;
}

/* lib_cli 2.7.2 cmd_check_help: for each token in order, its FIRST occurrence counts if it
 * starts the string or follows white space, and ends it or is followed by white space */
static bool is_help(const char *args)
{
	static const char *const tok[] = { "-h", "--help", "/h", "-?" };
	for (u32 i = 0; i < ARRAY_LEN(tok); i++) {
		const char *p = strstr(args, tok[i]);
		u32 n = (u32)strlen(tok[i]);
		if (!p)
			continue;
		if (p > args && !c_space(p[-1]))
			continue;
		if (p[n] == '\0' || c_space(p[n]))
			return true;
	}
	return false;
}

/* returns true (and prints the usage) when args asks for help — cli_check_help__file's "> 0" */
static bool help(struct cli *c, const char *args, const char *usage)
{
	if (!is_help(args))
		return false;
	pr(c, "%s", usage);
	return true;
}

static int digit(char ch)
{
	if (ch >= '0' && ch <= '9') return ch - '0';
	if (ch >= 'a' && ch <= 'z') return ch - 'a' + 10;
	if (ch >= 'A' && ch <= 'Z') return ch - 'A' + 10;
	return 99;
}

static u32 c_strto(const char *s, const char **end, int base, bool is_signed, bool *neg_out, bool *ovf_out)
{
	const char *p = s;
	bool neg = false, any = false, ovf = false;
	u64 v = 0;
	while (c_space(*p))
		p++;
	if (*p == '+' || *p == '-')
		neg = *p++ == '-';
	if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit(p[2]) < 16) {
		p += 2;
		base = 16;
	} else if (base == 0) {
		base = p[0] == '0' ? 8 : 10;
	}
	for (; digit(*p) < base; p++) {
		any = true;
		v = v * (u64)base + (u64)digit(*p);
		if (v > 0xffffffffull) {
			ovf = true;
			v = 0x100000000ull;   /* keep it saturated: one bit past 32 */
		}
	}
	if (end)
		*end = any ? p : s;
	if (!any)
		return 0;
	if (neg_out) *neg_out = neg;
	if (ovf_out) *ovf_out = ovf;
	if (is_signed) {
		/* strtol: the magnitude past LONG_MAX (or LONG_MIN's) clamps */
		if (!neg)
			return ovf || v > 0x7fffffffull ? 0x7fffffffu : (u32)v;
		return ovf || v > 0x80000000ull ? 0x80000000u : (u32)(0u - (u32)v);
	}
	if (ovf)
		return 0xffffffffu;
	return neg ? 0u - (u32)v : (u32)v;
}

static s32 c_strtol(const char *s, const char **end, int base) { return (s32)c_strto(s, end, base, true, NULL, NULL); }
static u32 c_strtoul(const char *s, const char **end, int base) { return c_strto(s, end, base, false, NULL, NULL); }

/* lib_cli cli_sscanf for the conversions omcid's commands use: %hi %hu %i %d %u %bu (base 0 for every one), and %s. Before each
 * conversion ' ' / '\t' are skipped and an end of string stops; a conversion counts even when it consumed nothing. */
static int cli_scan(const char *s, const char *fmt, ...)
{
	va_list ap;
	int ret = 0;
	va_start(ap, fmt);
	for (const char *p = fmt; *p; p++) {
		int bits = 32;
		bool sgn;
		const char *e;
		u32 v;
		if (*p != '%')
			continue;
		while (*s == ' ' || *s == '\t')
			s++;
		if (!*s)
			break;
		p++;
		if (*p == 's') {
			char *dst = va_arg(ap, char *);
			u32 cap = va_arg(ap, u32), k = 0;
			while (s[k] && s[k] != ' ' && s[k] != '\t' && s[k] != '\n' && s[k] != '\r')
				k++;
			if (k + 1u > cap)
				break;
			memcpy(dst, s, k);
			dst[k] = 0;
			s += k;
			ret++;
			continue;
		}
		if (*p == 'h') { bits = 16; p++; }
		else if (*p == 'b') { bits = 8; p++; }
		sgn = *p == 'd' || *p == 'i';
		v = sgn ? (u32)c_strtol(s, &e, 0) : c_strtoul(s, &e, 0);
		s = e;
		if (bits == 16)
			*va_arg(ap, u16 *) = (u16)v;
		else if (bits == 8)
			*va_arg(ap, u8 *) = (u8)v;
		else
			*va_arg(ap, u32 *) = v;
		ret++;
	}
	va_end(ap);
	return ret;
}

static int hex_bytes(char *str, u8 *buf, u32 max, u32 skip)
{
	u32 n = 0;
	char *p = str;
	for (;;) {
		char *t;
		while (*p == ' ')
			p++;
		if (!*p)
			return (int)n;
		t = p;
		while (*p && *p != ' ')
			p++;
		if (*p)
			*p++ = '\0';
		if (skip) {
			skip--;
			continue;
		}
		if (n >= max)
			return -1;
		buf[n++] = (u8)c_strtol(t, NULL, 16);
	}
}

/* ======================================================================== the model the dumps print (DATA) */
struct cli_attr {
	bool valid;              /* omcid_attr_valid: the version mask covers this daemon's OMCC or one of our deliberate
	                          * differences opens the attribute for the OLT — the read-out shows what the OLT can read */
	u8 n, size, fmt;
	u16 prop;
	const char *name;
};

static bool attr_info(struct omci_ctx *ctx, u16 class_id, const struct me_class *cls, u8 n, struct cli_attr *a)
{
	const struct omcid_model_class *mc = cls ? omcid_model_of(cls) : omcid_model_find(class_id);
	const struct omcid_model_attr *ma = mc ? omcid_model_attr(mc, n) : NULL;
	struct omcid_attr_shown sh;
	memset(a, 0, sizeof *a);
	a->n = n;
	/* the owner reads what the OLT is SHOWN (omcid_attr_shown, no OMCC gate: the version is `valid`) —
	 * the model's word with its R / W / S / not-supported bits the accessor's */
	omcid_attr_shown(NULL, cls ? cls : omcid_class_resolve(class_id), n, &sh);   /* (no MIB class: omcid's own) */
	if (ma) {
		a->size = ma->size;
		a->fmt = ma->fmt;
		a->prop = (u16)((ma->prop & ~(OMCID_AP_RD | OMCID_AP_WR | OMCID_AP_SBC | OMCID_AP_NOT_SUPP)) |
				(sh.readable ? OMCID_AP_RD : 0u) | (sh.writable ? OMCID_AP_WR : 0u) |
				(sh.set_by_create ? OMCID_AP_SBC : 0u) | (!sh.defined ? OMCID_AP_NOT_SUPP : 0u));
		a->name = ma->name;
		a->valid = omcid_attr_valid(ctx, class_id, n) || sh.held;
		return true;
	}
	for (u8 i = 0; cls && i < cls->nattr; i++)
		if (cls->attrs[i].number == n) {
			a->size = cls->attrs[i].size;
			a->fmt = (a->size == 1 || a->size == 2 || a->size == 4) ? OMCID_FMT_UINT : OMCID_FMT_STR;
			a->prop = (u16)((sh.readable ? OMCID_AP_RD : 0u) | (sh.writable ? OMCID_AP_WR : 0u));
			a->name = cls->attrs[i].name;
			a->valid = true;
			return true;
		}
	return false;
}

static const char *class_name(u16 class_id, const struct me_class *cls)
{
	const struct omcid_model_class *mc = omcid_model_find(class_id);
	if (mc && mc->name)
		return mc->name;
	return cls && cls->name ? cls->name : "";
}

static u16 class_prop(u16 class_id)
{
	const struct omcid_model_class *mc = omcid_model_find(class_id);
	return mc ? mc->flags : 0;
}

static int attr_size_get(struct cli *c, u16 class_id, u32 attr, u32 *size)
{
	const struct me_class *cls = mib_class_lookup(c->mib, class_id);
	struct cli_attr a;
	if (!cls)
		return CE_CLASS;
	if (attr - 1u >= 16u || !attr_info(c->ctx, class_id, cls, (u8)attr, &a))
		return CE_ATTR;
	*size = a.size;
	return CE_OK;
}

/* the offset of attribute n in our ME image (the class's me_attr table; the model's cumulative layout for a fallback) */
static const struct me_attr *me_attr_of(const struct me_class *cls, u8 n)
{
	for (u8 i = 0; cls && i < cls->nattr; i++)
		if (cls->attrs[i].number == n)
			return &cls->attrs[i];
	return NULL;
}

/* ============================================================================================== the ME dump */
static const char *const g_types[] = { "PTR", "BF", "SINT", "UINT", "STR", "ENUM", "TBL" };   /* indexed by type - 1 */

static void prop_string(u16 prop, char out[12])
{
	static const char letters[] = "RWSAOUTPNEY";   /* letter i stands for property bit 1 << i */
	for (u32 i = 0; i < 11; i++)
		out[i] = (prop & (1u << i)) ? letters[i] : '-';
	out[11] = 0;
}

static void prop_xml(struct cli *c, u16 prop)
{
	static const char *const names[] = { "r", "w", "sbc", "avc", "optional", "upload", "table", "no_swap",
					      "not_supported", "template", "partly" };
	pr(c, " ");
	for (u32 i = 0; i < 11; i++)
		if (prop & (1u << i))
			pr(c, " %s=\"x\"", names[i]);
}

static bool table_rows(struct cli *c, struct me *me, u8 n, u8 *buf, u32 cap, u32 *len)
{
	*len = 0;
	if (me->cls && me->cls->tbl && me->cls->tbl->copy)
		return me->cls->tbl->copy(c->ctx, c->mib, me, n, buf, cap, len) == OMCI_MR_OK;
	return true;
}

static void me_read(struct cli *c, struct me *me, u8 *data)
{
	omcid_me_data_read(c->ctx, c->mib, me, data);
	(void)omcid_misc_read_hook(c->mib, me, data);
}

/* the READ-OUT's image (meg / mda / meadg / me.get / mib.dump — never meads' read-modify-write, which would store it): the
 * whole-ME read + ONU-G attributes 10 / 11 as the OLT's Get reads them below OMCC 0xA1 */
static void me_view(struct cli *c, struct me *me, u8 *data)
{
	me_read(c, me, data);
	omcid_onu_g_logical_readout(me, data);
}

static struct omcid_mer g_mer;

struct omcid_mer *omcid_mer_scratch(void) { return &g_mer; }

static const char *mer_upload(const struct mib *mib, u16 cprop, const struct me *me)
{
	struct omcid_attr_shown cs;
	omcid_attr_shown(mib, me->cls, 0, &cs);
	return ((!cs.uploaded && !(cprop & (OMCID_MP_PM | OMCID_MP_PM_INTERNAL))) || (me->flags & OMCI_ME_F_NO_UPLOAD) ||
		omcid_persona_class_denied(me->class_id)) ? "no" : !cs.uploaded ? "no_pm" : "yes";
}

/* sh: a SHOWN entry of the presentation table (omcid_mer_collect_shown), else NULL (an instance of the MIB) */
static int mer_collect(struct omci_ctx *ctx, struct mib *mib, u16 class_id, u16 inst, u32 interval, u16 want, bool values,
		       struct omcid_present_ent *sh, struct omcid_mer *r)
{
	struct cli c = { ctx, mib, NULL };
	const struct me_class *cls = sh ? sh->me.cls : mib_class_lookup(mib, class_id);
	struct cli_attr at[16];
	struct me *me;
	u32 off = 0;
	memset(r, 0, offsetof(struct omcid_mer, data));
	r->tlen = 0;
	r->class_id = class_id;
	r->inst = inst;
	r->values = values;
	if (!cls) {
		r->err = CE_CLASS;
		return r->err;
	}
	r->cprop = class_prop(class_id);
	r->name = class_name(class_id, cls);
	{
		const struct omcid_lib_class *lib = cls->attrs ? omcid_persona_lib_of(cls) : NULL;
		const struct omcid_model_class *mc = omcid_model_of(cls);
		r->added = lib ? lib->added : 0u;
		r->layout = (lib && !lib->added) ? 0u : (mc && mc == omcid_model_layout(class_id, 2u)) ? 2u : 1u;
	}
	for (u8 n = 1; n <= 16; n++)
		if (!attr_info(ctx, class_id, cls, n, &at[n - 1]))
			at[n - 1].valid = false;
	me = sh ? &sh->me : mib_me_find(mib, class_id, inst);
	if (!me && (r->cprop & OMCID_MP_HAS_ALARMS))
		r->err = CE_ME;
	else if (interval >= 3u)
		r->err = CE_PARAM;
	else if (!me)
		r->err = CE_ME;
	if (r->err != CE_OK)
		return r->err;
	r->me = me;
	r->upload = sh ? (sh->hidden ? "no" : "yes") : mer_upload(mib, r->cprop, me);
	if (values && sh) {
		/* what the OLT reads of it: its image (the model's values, the OLT's kept writes) — no getter, no alarm */
		memset(r->data, 0, sizeof r->data);
		memcpy(r->data, sh->me.data, sizeof sh->me.data);
	} else if (values) {
		if (r->cprop & OMCID_MP_HAS_ALARMS)
			r->has_alarms = omcid_alarm_bitmap_get(ctx, me, r->alarms) == 0;
		if (r->cprop & OMCID_MP_HAS_ALARMS && !r->has_alarms) {
			memset(r->alarms, 0, sizeof r->alarms);
			r->has_alarms = true;
		}
		/* prints the current data for every interval < 3 (no consumer asks for a history interval) */
		me_view(&c, me, r->data);
	} else {
		memset(r->data, 0, sizeof r->data);
	}
	for (u8 n = 1; n <= 16; n++) {
		const struct cli_attr *a = &at[n - 1];
		struct omcid_mer_attr *ra;
		const struct me_attr *ma;
		if (!a->valid)
			continue;
		ma = me_attr_of(cls, n);
		ra = &r->at[r->nattr++];
		ra->n = n;
		ra->size = a->size;
		ra->fmt = a->fmt;
		ra->prop = a->prop;
		ra->name = a->name ? a->name : "";
		ra->off = (u16)(ma ? ma->offset : off);
		ra->kind = OMCID_MER_VAL;
		if (a->prop & OMCID_AP_TABLE) {
			u32 len = 0;
			ra->kind = OMCID_MER_ROWS;
			ra->toff = r->tlen;
			if (!values || !(want & (0x8000u >> (n - 1u))) || sh) {
				ra->skipped = true;                /* not asked for (or a shown entity's: its rows are not in the image) */
			} else if (!table_rows(&c, me, n, r->tbl + r->tlen, (u32)sizeof r->tbl - r->tlen, &len)) {
				ra->kind = OMCID_MER_TBLERR;
			} else {
				ra->tlen = len;
				r->tlen += len;
			}
		}
		off += a->size;
	}
	return CE_OK;
}

int omcid_mer_collect(struct omci_ctx *ctx, struct mib *mib, u16 class_id, u16 inst, u32 interval, u16 want,
		      bool values, struct omcid_mer *r)
{
	return mer_collect(ctx, mib, class_id, inst, interval, want, values, NULL, r);
}

int omcid_mer_collect_shown(struct omci_ctx *ctx, struct mib *mib, struct omcid_present_ent *e, u16 want, bool values,
			    struct omcid_mer *r)
{
	return mer_collect(ctx, mib, e->me.class_id, e->me.instance, 0, want, values, e, r);
}

const char *omcid_mer_type_name(u8 fmt)
{
	return fmt >= 1 && fmt <= 7 ? g_types[fmt - 1] : "";
}

void omcid_mer_props(u16 prop, char out[12])
{
	prop_string(prop, out);
}

static void mer_text(struct cli *c, const struct omcid_mer *r)
{
	char ps[12];
	if (r->err != CE_OK) {
		pr(c, "errorcode=%d\n", r->err);
		return;
	}
	pr(c, "Class ID    = %d (%s)\nInstance ID = %d\n", r->class_id, r->name, r->inst);
	pr(c, "Upload      = %s\nAlarms      = ", r->upload);
	if (!r->has_alarms) {
		pr(c, "-");
	} else {
		for (u32 i = 0; i < 28; i++) {
			pr(c, "0x%02x ", r->alarms[i]);
			if (i == 13)
				pr(c, "\n              ");
		}
	}
	pr(c, "\n%s", omcid_cli_dash);
	for (u32 k = 0; k < r->nattr; k++) {
		const struct omcid_mer_attr *a = &r->at[k];
		const u8 *v = r->data + a->off;
		prop_string(a->prop, ps);
		pr(c, "%2u %-25s %5db %-5s%s\n   ", (unsigned)(a->n - 1u), a->name, a->size, omcid_mer_type_name(a->fmt), ps);
		if (a->prop & OMCID_AP_TABLE) {
			if (a->kind == OMCID_MER_TBLERR) {
				pr(c, "table get error(%d)", CE_ERROR);
			} else {
				const u8 *t = r->tbl + a->toff;
				for (u32 i = 0; i < a->tlen; i++) {
					pr(c, "0x%02x ", t[i]);
					if (a->size && (i + 1u) % a->size == 0)
						pr(c, "\n   ");
				}
			}
		} else if (a->prop & OMCID_AP_NO_SWAP) {
			for (u32 i = 0; i < a->size; i++)
				pr(c, "0x%02x ", v[i]);
			pr(c, "\n   ");
			for (u32 i = 0; i < a->size; i++) {
				if (v[i] >= 0x20 && v[i] < 0x7f)
					pr(c, "%c", v[i]);
				else
					pr(c, "\\x%02X", v[i]);
			}
		} else if (a->size == 1) {
			pr(c, "0x%02x", v[0]);
			if (a->fmt == OMCID_FMT_SINT)
				pr(c, " (%d)", (int)(s8)v[0]);
			else
				pr(c, " (%u)", (unsigned)v[0]);
		} else if (a->size == 2) {
			u16 w = (u16)((u32)v[0] << 8 | v[1]);
			pr(c, "0x%04x", w);
			if (a->fmt == OMCID_FMT_SINT)
				pr(c, " (%d)", (int)(s16)w);
			else
				pr(c, " (%u)", (unsigned)w);
		} else if (a->size == 4) {
			u32 w = (u32)v[0] << 24 | (u32)v[1] << 16 | (u32)v[2] << 8 | v[3];
			pr(c, "0x%08x", w);
			if (a->fmt == OMCID_FMT_SINT)
				pr(c, " (%d)", (int)(s32)w);
			else
				pr(c, " (%u)", w);
		} else {
			for (u32 i = 0; i < a->size; i++)
				pr(c, "0x%02x ", v[i]);
		}
		pr(c, "\n%s", omcid_cli_dash);
	}
}

static void mer_xml(struct cli *c, const struct omcid_mer *r)
{
	if (r->err != CE_OK)
		return;
	pr(c, "<me class_id=\"%d\" name=\"%s\" instance_id=\"%d\" upload=\"%s\" alarms=\"", r->class_id, r->name, r->inst,
	   r->upload);
	if (!r->has_alarms) {
		pr(c, "-");
	} else {
		for (u32 i = 0; i < 28; i++)
			pr(c, "0x%02x ", r->alarms[i]);
	}
	pr(c, "\">\n");
	for (u32 k = 0; k < r->nattr; k++) {
		const struct omcid_mer_attr *a = &r->at[k];
		const u8 *v = r->data + a->off;
		pr(c, "\t<attribute name=\"%s\" size=\"%d\" pos=\"%d\" type=\"%s\"", a->name, a->size, (int)(a->n - 1u),
		   omcid_mer_type_name(a->fmt));
		prop_xml(c, a->prop);
		pr(c, " values=\"");
		if (a->prop & OMCID_AP_TABLE) {
			const u8 *t = r->tbl + a->toff;
			for (u32 i = 0; a->kind == OMCID_MER_ROWS && i < a->tlen; i++)
				pr(c, "0x%02x ", t[i]);
		} else if (a->prop & OMCID_AP_NO_SWAP) {
			for (u32 i = 0; i < a->size; i++)
				pr(c, "0x%02x ", v[i]);
		} else if (a->size == 1) {
			pr(c, "0x%02x", v[0]);
		} else if (a->size == 2) {
			pr(c, "0x%04x", (unsigned)((u32)v[0] << 8 | v[1]));
		} else if (a->size == 4) {
			pr(c, "0x%08x", (u32)v[0] << 24 | (u32)v[1] << 16 | (u32)v[2] << 8 | v[3]);
		} else {
			for (u32 i = 0; i < a->size; i++)
				pr(c, "0x%02x ", v[i]);
		}
		pr(c, "\"/>\n");
	}
	pr(c, "</me>\n");
}

static int dump_me(struct cli *c, u16 class_id, u16 inst, u32 interval, bool xml)
{
	(void)omcid_mer_collect(c->ctx, c->mib, class_id, inst, interval, 0xFFFFu, true, &g_mer);
	if (xml)
		mer_xml(c, &g_mer);
	else
		mer_text(c, &g_mer);
	return 0;
}

struct me *omcid_mib_walk(struct mib *m, struct me *prev)
{
	u32 ci = 0;
	if (prev) {
		struct me *n = mib_me_next(m, prev->class_id, prev);
		if (n)
			return n;
		for (ci = 0; ci < m->nclass && m->classes[ci].class_id != prev->class_id; ci++)
			;
		ci++;
	}
	for (; ci < m->nclass; ci++) {
		struct me *n = mib_me_next(m, m->classes[ci].class_id, NULL);
		if (n)
			return n;
	}
	return NULL;
}

static struct me *next_me(struct mib *m, struct me *prev) { return omcid_mib_walk(m, prev); }

/* ============================================================================================== the commands */
static void c_md(struct cli *c, char *args)
{
	u32 n = c->mib->me_count;
	if (help(c, args, omcid_cli_usage_md))
		return;
	pr(c, "Found %d Managed Entities in the MIB:\n", (int)n);
	pr(c, "%s| Class id |  Instance id   | Class name\n%s", omcid_cli_md_rule, omcid_cli_md_rule);
	for (struct me *me = next_me(c->mib, NULL); me; me = next_me(c->mib, me)) {
		struct omcid_attr_shown cs;   /* the accessor's (the class's own entry); a PM class is not "hidden" */
		pr(c, "|    %5d | %5d (0x%04x) | %s", me->class_id, me->instance, me->instance, class_name(me->class_id, me->cls));
		omcid_attr_shown(c->mib, me->cls, 0, &cs);
		if ((!cs.uploaded && !(class_prop(me->class_id) & (OMCID_MP_PM | OMCID_MP_PM_INTERNAL))) ||
		    (me->flags & OMCI_ME_F_NO_UPLOAD) || omcid_persona_class_denied(me->class_id))
			pr(c, " (hidden)");
		pr(c, "\n");
	}
	pr(c, "%serrorcode=%d\n", omcid_cli_md_rule, CE_OK);
}

/* mda: every ME's dump, no legend, then "errorcode=%d" */
static void c_mda(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_mda))
		return;
	for (struct me *me = next_me(c->mib, NULL); me; me = next_me(c->mib, me))
		(void)dump_me(c, me->class_id, me->instance, 0, false);
	pr(c, "errorcode=%d\n", CE_OK);
}

/* meg: "%hi %hi %d" — fewer than 2 -> usage; the dump, the legend, "errorcode=0" */
static void c_meg(struct cli *c, char *args)
{
	u16 cls = 0, inst = 0;
	u32 interval = 0;
	int k;
	if (help(c, args, omcid_cli_usage_meg))
		return;
	k = cli_scan(args, "%hi %hi %d", &cls, &inst, &interval);
	if (k < 2) {
		pr(c, "%s", omcid_cli_usage_meg);
		return;
	}
	(void)dump_me(c, cls, inst, k == 3 ? interval : 0, false);
	pr(c, "%serrorcode=%d\n", omcid_cli_legend, CE_OK);
}

static int create_code(u16 class_id, u8 result, u16 exec)
{
	switch (result) {
	case OMCI_MR_OK:              return CE_OK;
	case OMCI_MR_PROC_ERR:        return -13;
	case OMCI_MR_UNKNOWN_ME_INST: return CE_ME;
	case OMCI_MR_PARAM_ERR:       return exec ? CE_ATTR : CE_ME;
	case OMCI_MR_INSTANCE_EXISTS: return CE_EXISTS;
	default:                      return CE_ERROR;
	}
}

static int me_for_attr(struct cli *c, u16 cls, u16 inst, u32 attr, struct me **out)
{
	struct cli_attr a;
	struct me *me = mib_me_find(c->mib, cls, inst);
	if (!me)
		return CE_ME;
	if (!attr_info(c->ctx, cls, me->cls, (u8)attr, &a) || !a.valid)
		return CE_PARAM;
	*out = me;
	return CE_OK;
}

/* meadg's checks without the read: 0, -8 / -7 (attr_size_get), -11 / -14 (me_for_attr) — me.get's "refused" */
int omcid_core_attr_check(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr)
{
	struct cli c = { ctx, mib, NULL };
	struct me *me = NULL;
	u32 size = 0;
	int rc = attr_size_get(&c, cls, attr, &size);
	if (rc == CE_OK)
		rc = me_for_attr(&c, cls, inst, attr, &me);
	return rc;
}

int omcid_core_attr_get(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr, u8 *out, u32 cap, u32 *size)
{
	static u8 data[OMCID_ME_DATA_MAX];
	struct cli c = { ctx, mib, NULL };
	struct me *me = NULL;
	const struct me_attr *ma;
	int rc;
	*size = 0;
	rc = attr_size_get(&c, cls, attr, size);
	if (rc == CE_OK)
		rc = me_for_attr(&c, cls, inst, attr, &me);
	if (rc != CE_OK)
		return rc;
	me_view(&c, me, data);
	ma = me_attr_of(me->cls, (u8)attr);
	for (u32 i = 0; i < *size && i < cap; i++)
		out[i] = ma && ma->offset + i < OMCID_ME_DATA_MAX ? data[ma->offset + i] : 0u;
	return CE_OK;
}

/* meadg: "%hi %hi %i" < 3 -> usage; then the core above */
static void c_meadg(struct cli *c, char *args)
{
	u8 v[256];
	u16 cls = 0, inst = 0;
	u32 attr = 0, size = 0;
	int rc;
	if (help(c, args, omcid_cli_usage_meadg))
		return;
	if (cli_scan(args, "%hi %hi %i", &cls, &inst, &attr) < 3) {
		pr(c, "%s", omcid_cli_usage_meadg);
		return;
	}
	rc = omcid_core_attr_get(c->ctx, c->mib, cls, inst, attr, v, sizeof v, &size);
	if (rc != CE_OK) {
		pr(c, "errorcode=%d\n", rc);
		return;
	}
	pr(c, "errorcode=%d", CE_OK);
	if (size) {
		pr(c, " attr_data=");
		for (u32 i = 0; i < size; i++)
			pr(c, "%02x ", i < sizeof v ? v[i] : 0u);
	}
	pr(c, "\n");
}

int omcid_core_attrs_set(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, const struct omcid_attr_val *av, u32 n,
			 bool avc, bool *changed, bool *avc_sent)
{
	static u8 image[OMCID_ME_DATA_MAX];
	struct cli c = { ctx, mib, NULL };
	u16 mask = 0, upd, exec = 0;
	struct me *me = NULL;
	u32 k;
	int rc;
	if (changed)
		*changed = false;
	if (avc_sent)
		*avc_sent = false;
	if (!n || n > 16u)
		return CE_PARAM;
	for (k = 0; k < n; k++) {
		const struct me_attr *ma;
		u32 size = 0;
		rc = attr_size_get(&c, cls, av[k].attr, &size);
		if (rc != CE_OK)
			return rc;
		if (av[k].nval != (int)size)
			return CE_PARAM;
		rc = me_for_attr(&c, cls, inst, av[k].attr, &me);
		ma = me ? me_attr_of(me->cls, (u8)av[k].attr) : NULL;
		if (rc == CE_OK && (!ma || !ma->writable || ma->size != size))
			rc = CE_PARAM;
		if (rc != CE_OK)
			return rc;
	}
	/* me_attr_write: the whole ME through the getters, the values put in, me_data_write(mask = the attributes, suppress 1) */
	me_read(&c, me, image);
	for (k = 0; k < n; k++) {
		const struct me_attr *ma = me_attr_of(me->cls, (u8)av[k].attr);
		memcpy(image + ma->offset, av[k].val, ma->size);
		mask |= (u16)(0x8000u >> (av[k].attr - 1u));
	}
	upd = omcid_me_changed(me, image, mask);
	if (upd) {
		(void)omcid_me_validate(ctx, mib, me, image, &exec);
		if (exec & mask)
			return CE_ATTR;
		if (me->flags & OMCI_ME_F_INACTIVE) {
			if (ctx && ctx->run.hook)
				ctx->run.hook(ctx, "update", me->class_id, me->instance);
			memcpy(me->data, image, OMCID_ME_DATA_MAX);
			omcid_mib_touch(mib, OMCID_CHG_NONE, cls, inst, mask);
		} else {
			enum omci_result r = omcid_me_update(ctx, mib, me, image, mask);   /* (B5 moves seq) */
			if (r != OMCI_MR_OK)
				return create_code(me->class_id, (u8)r, 0xFFFFu);
		}
		omcid_ifevent_stored(mib, me, image);           /* THE IP host: the ifup listener's baseline (omcid_ifevent.c) */
		/* ME 2's MIB data sync is ONE value: the counter the OLT reads and every create / set / delete moves (struct mib)
		 * — a write here sets it: after `meads 2 0 1 <v>`, `meadg 2 0 1` and every later dump read the written value */
		for (k = 0; k < n; k++)
			if (me->class_id == 2 && av[k].attr == 1)
				mib_data_sync_set(mib, av[k].val[0]);
		omcid_mib_event(mib, OMCID_CHG_SET, cls, inst, mask);
		if (changed)
			*changed = true;
		for (k = 0; avc && k < n; k++) {
			u16 bit = (u16)(0x8000u >> (av[k].attr - 1u));
			if (omcid_class_avc_mask(me->class_id) & upd & bit & (u16)~1u) {
				(void)omcid_avc_send(ctx, me, (u8)av[k].attr);
				if (avc_sent)
					*avc_sent = true;
			}
		}
	}
	return CE_OK;
}

int omcid_core_attr_set(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr, const u8 *val, int nval,
			bool avc, bool *changed, bool *avc_sent)
{
	const struct omcid_attr_val one = { attr, val, nval };
	return omcid_core_attrs_set(ctx, mib, cls, inst, &one, 1, avc, changed, avc_sent);
}

/* meads: "%hi %hi %i" < 3 -> usage; size (-8 / -7) before the value is parsed; then the core above */
static void c_meads(struct cli *c, char *args)
{
	u8 val[58];
	u16 cls = 0, inst = 0;
	u32 attr = 0, size = 0;
	int rc, n;
	if (help(c, args, omcid_cli_usage_meads))
		return;
	if (cli_scan(args, "%hi %hi %i", &cls, &inst, &attr) < 3) {
		pr(c, "%s", omcid_cli_usage_meads);
		return;
	}
	rc = attr_size_get(c, cls, attr, &size);
	if (rc != CE_OK) {
		pr(c, "errorcode=%d\n", rc);
		return;
	}
	n = hex_bytes(args, val, sizeof val, 3);
	rc = omcid_core_attr_set(c->ctx, c->mib, cls, inst, attr, val, n, true, NULL, NULL);
	pr(c, "errorcode=%d\n", rc);
}

static int mec_create(struct cli *c, u16 cls_id, u16 inst, u32 flags, const u8 *image)
{
	const struct me_class *cls = mib_class_lookup(c->mib, cls_id);
	me_action_fn create = cls ? cls->actions[OMCI_ACT_CREATE] : NULL;
	static u8 sbc[OMCID_ME_DATA_MAX];
	struct omci_msg req;
	static struct omci_rsp rsp;
	struct mib *mib = c->mib;
	struct omci_ctx *prev;
	enum omci_result hr;
	enum omci_result why = OMCI_MR_OK;
	struct me *me;
	u32 n = 0;
	u16 lay;
	u8 sync, result;
	int err = 0;
	if (!cls || cls->init_ex || !create || create == dp_create || !(flags & OMCID_MECREATE_ACTIVE)) {
		if (!mib_me_create_ex(c->ctx, mib, cls_id, inst, flags, image, &err))
			return err ? err : CE_ERROR;
		return CE_OK;
	}
	me = mib_me_create(mib, cls_id, inst, &why);
	if (!me)
		return why == OMCI_MR_INSTANCE_EXISTS ? CE_EXISTS : -4;
	if (flags & OMCID_MECREATE_HIDDEN)
		me->flags |= OMCI_ME_F_NO_UPLOAD;
	memcpy(me->data, image, OMCID_ME_DATA_MAX);
	lay = dp_sbc_layout(cls);
	for (u8 i = 0; i < cls->nattr; i++) {                    /* the set-by-create values, in attribute order */
		const struct me_attr *at = &cls->attrs[i];
		if (!(lay & (0x8000u >> (at->number - 1u))) || n + at->size > sizeof sbc)
			continue;
		memcpy(sbc + n, image + at->offset, at->size);
		n += at->size;
	}
	memset(&req, 0, sizeof req);
	req.mt = (u8)(OMCI_ACT_CREATE | OMCI_MT_AR);
	req.dev_id = OMCI_DEV_BASELINE;
	req.class_id = cls_id;
	req.instance = inst;
	req.action = OMCI_ACT_CREATE;
	req.ar = true;
	req.content = sbc;
	req.content_len = (u16)n;
	omci_rsp_start(&rsp, &req);
	sync = mib_data_sync_get(mib);
	mib_lock(mib);
	prev = mib->ctx;
	if (c->ctx)
		mib->ctx = c->ctx;
	hr = create(c->ctx, mib, me, &req, &rsp);
	mib->ctx = prev;
	mib_unlock(mib);
	mib_data_sync_set(mib, sync);
	result = rsp.clen ? rsp.content[0] : (u8)hr;
	if (result != OMCI_MR_OK && mib_me_find(mib, cls_id, inst))
		(void)mib_me_delete_ex(c->ctx, mib, cls_id, inst);
	if (result == OMCI_MR_OK && cls_id == 84 && (me = mib_me_find(mib, cls_id, inst)) != NULL)
		memset(me->data, 0, OMCID_ME_DATA_MAX);
	return create_code(cls_id, result, rsp.clen >= 3 ? (u16)((u32)rsp.content[1] << 8 | rsp.content[2]) : 0u);
}

/* mec's core: one line of the MIB template grammar, cut at 1023 bytes, through the template's own
 * line parser -> the create (a class not in the MIB: 0, nothing made) */
int omcid_core_create_line(struct omci_ctx *ctx, struct mib *mib, const char *args)
{
	static char line[1024];
	static u8 image[OMCID_ME_DATA_MAX];
	struct cli c = { ctx, mib, NULL };
	struct omcid_mibfile_res res;
	u16 cls = 0, inst = 0;
	u32 n, flags = 0;
	int rc;
	n = (u32)strnlen(args, sizeof line - 1u);
	memcpy(line, args, n);
	line[n] = 0;
	rc = omcid_mibfile_line(ctx, mib, line, &res, &cls, &inst, &flags, image);
	if (rc > 0) {
		rc = mec_create(&c, cls, inst, flags, image);
		if (rc == CE_OK)
			omcid_mib_touch(mib, OMCID_CHG_CREATE, cls, inst, 0);   /* B3c (an inactive ME has no update: no B5) */
	}
	return rc;
}

int omcid_core_create(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 flags, const u8 *image)
{
	struct cli c = { ctx, mib, NULL };
	int rc = mec_create(&c, cls, inst, flags, image);
	if (rc == CE_OK)
		omcid_mib_touch(mib, OMCID_CHG_CREATE, cls, inst, 0);
	return rc;
}

/* mec: the usage on a help token, else the core above -> "errorcode=%d" */
static void c_mec(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_mec))
		return;
	pr(c, "errorcode=%d\n", omcid_core_create_line(c->ctx, c->mib, args));
}

int omcid_core_delete(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst)
{
	int rc = CE_OK;
	if (!mib_me_find(mib, cls, inst))
		return CE_ME;
	mib_lock(mib);
	if (mib_me_delete_ex(ctx, mib, cls, inst) != OMCI_MR_OK)
		rc = CE_ME;
	mib_unlock(mib);
	if (rc == CE_OK)
		omcid_mib_touch(mib, OMCID_CHG_DELETE, cls, inst, 0);   /* B3d (a delete runs no update) */
	return rc;
}

/* med: "%hu %hu" == 2 else usage; the core -> "errorcode=%d " (with the space) */
static void c_med(struct cli *c, char *args)
{
	u16 cls = 0, inst = 0;
	if (help(c, args, omcid_cli_usage_med))
		return;
	if (cli_scan(args, "%hu %hu", &cls, &inst) != 2) {
		pr(c, "%s", omcid_cli_usage_med);
		return;
	}
	pr(c, "errorcode=%d \n", omcid_core_delete(c->ctx, c->mib, cls, inst));
}

static void c_rmr(struct cli *c, char *args)
{
	static u8 frame[1976];
	int n;
	if (help(c, args, omcid_cli_usage_rmr))
		return;
	if (!*args) {
		pr(c, "%s", omcid_cli_usage_rmr);
		return;
	}
	n = hex_bytes(args, frame, sizeof frame, 0);
	if (n < 0) {
		pr(c, "Parse error: too long command!");
		return;
	}
	pr(c, "errorcode=%d\n", g_rx ? g_rx(c->ctx, c->mib, frame, (u32)n) : CE_OK);
}

static void c_meas(struct cli *c, char *args)
{
	u16 cls = 0, inst = 0;
	u32 alarm = 0;
	u8 active = 0;
	int rc;
	if (help(c, args, omcid_cli_usage_meas))
		return;
	if (cli_scan(args, "%hu %hu %u %bu", &cls, &inst, &alarm, &active) != 4) {
		pr(c, "%s", omcid_cli_usage_meas);
		return;
	}
	rc = omcid_alarm_set_by_id(c->ctx, cls, inst, (u8)alarm, active != 0);
	if (rc == -ENOENT)
		rc = CE_ME;
	else if (rc == -EINVAL)
		rc = CE_NO_BITMAP;
	else if (rc == -ERANGE)
		rc = CE_BOUNDS;
	else if (rc)
		rc = CE_ERROR;
	pr(c, "errorcode=%d \n", rc);
}

static void c_atg(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_atg))
		return;
	pr(c, "errorcode=%d action_timeout=%u \n", CE_OK, g_action_timeout);
}


static void c_ats(struct cli *c, char *args)
{
	u32 v = 0;
	if (help(c, args, omcid_cli_usage_ats))
		return;
	if (cli_scan(args, "%u", &v) != 1) {
		pr(c, "%s", omcid_cli_usage_ats);
		return;
	}
	g_action_timeout = v;
	pr(c, "errorcode=%d \n", CE_OK);
}

static void c_mng(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_mng))
		return;
	pr(c, "errorcode=%d num=%u \n", CE_OK, omcid_core_queued());
}

static omcid_cli_stdout_fn g_stdout;
static const struct omcid_cli_file_ops *g_fops;

void omcid_cli_set_stdout(omcid_cli_stdout_fn fn) { g_stdout = fn; }
void omcid_cli_set_file_ops(const struct omcid_cli_file_ops *ops) { g_fops = ops; }

static void out(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void out(const char *fmt, ...)
{
	char buf[512];
	va_list ap;
	int n;
	if (!g_stdout)
		return;
	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof buf, fmt, ap);
	va_end(ap);
	if (n > 0)
		g_stdout(buf, (u32)n < sizeof buf ? (u32)n : (u32)sizeof buf - 1u);
}

static void c_img(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_img))
		return;
	pr(c, "errorcode=%d iop_mask=%u \n", c->ctx ? CE_OK : -3, c->ctx ? c->ctx->iop_mask : 0u);
}

static void c_ims(struct cli *c, char *args)
{
	u32 set = 0, clr = 0;
	if (help(c, args, omcid_cli_usage_ims))
		return;
	if (cli_scan(args, "%u %u", &set, &clr) != 2) {
		pr(c, "%s", omcid_cli_usage_ims);
		return;
	}
	if (c->ctx) {
		c->ctx->iop_mask = (c->ctx->iop_mask | set) & ~clr;
		c->ctx->iop_by = OMCID_IOP_BY_OWNER;
		if (c->mib && ((set | clr) & 0x10u))   /* (the rate_x125 bit typed: the descriptors follow) */
			omcid_td_unit_refresh(c->ctx, c->mib);
	}
	pr(c, "errorcode=%d \n", c->ctx ? CE_OK : -3);
}

static void c_mps(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_mps))
		return;
	pr(c, "errorcode=%d size=%u \n", CE_OK, omcid_core_pool_size());
}

static int avc_code(int rc)
{
	if (rc == -EINVAL)
		return CE_ATTR;
	if (rc == -ERANGE)
		return CE_BOUNDS;
	return rc;
}

static void c_aas(struct cli *c, char *args)
{
	u16 cls = 0, inst = 0;
	u32 attr = 0;
	struct me *me;
	int rc;
	if (help(c, args, omcid_cli_usage_aas))
		return;
	if (cli_scan(args, "%hu %hu %u", &cls, &inst, &attr) != 3) {
		pr(c, "%s", omcid_cli_usage_aas);
		return;
	}
	me = mib_me_find(c->mib, cls, inst);
	if (!me)
		rc = CE_ME;
	else if (attr - 1u >= 16u)
		rc = CE_ATTR;
	else
		rc = avc_code(omcid_avc_send(c->ctx, me, (u8)attr));
	pr(c, "errorcode=%d \n", rc);
}

/* the attributes `ac` announces: omcid_cli_text.c's table */
static bool has_get_handler(u16 class_id, u32 attr)
{
	for (u32 i = 0; i < omcid_cli_get_masks_n; i++)
		if (omcid_cli_get_masks[i].class_id == class_id)
			return attr - 1u < 16u && (omcid_cli_get_masks[i].mask & (0x8000u >> (attr - 1u)));
	return false;
}

static void c_ac(struct cli *c, char *args)
{
	u16 cls = 0, inst = 0, attr = 0;
	struct cli_attr a;
	struct me *me;
	int rc;
	if (help(c, args, omcid_cli_usage_ac))
		return;
	if (cli_scan(args, "%hu %hu %hu", &cls, &inst, &attr) != 3) {
		pr(c, "%s", omcid_cli_usage_ac);
		return;
	}
	me = mib_me_find(c->mib, cls, inst);
	if (!me) {
		rc = CE_ME;
	} else if (attr - 1u >= 16u || !attr_info(c->ctx, cls, me->cls, (u8)attr, &a) || !a.prop) {
		rc = CE_ATTR;
	} else if (!(a.prop & OMCID_AP_AVC)) {
		out("ERROR(%d) non-volatile attribute has been changed (%u@%u #%u)\n", 1, cls, inst, attr);
		rc = -1;
	} else if (!has_get_handler(cls, attr)) {
		out("ERROR(%d) no get handler for volatile attribute (%u@%u #%u)\n", 1, cls, inst, attr);
		rc = -1;
	} else {
		rc = avc_code(omcid_avc_send(c->ctx, me, (u8)attr));
	}
	pr(c, "errorcode=%d \n", rc);
}

static void c_meag(struct cli *c, char *args)
{
	u16 cls = 0, inst = 0;
	u32 alarm = 0;
	bool active = false;
	struct me *me;
	int rc;
	if (help(c, args, omcid_cli_usage_meag))
		return;
	if (cli_scan(args, "%hu %hu %u", &cls, &inst, &alarm) != 3) {
		pr(c, "%s", omcid_cli_usage_meag);
		return;
	}
	me = mib_me_find(c->mib, cls, inst);
	if (!me) {
		rc = CE_ME;
	} else {
		rc = omcid_alarm_get(c->ctx, me, (u8)alarm, &active);
		if (rc == -EINVAL)
			rc = CE_NO_BITMAP;
		else if (rc == -ERANGE)
			rc = CE_BOUNDS;
	}
	pr(c, "errorcode=%d active=%u \n", rc, rc == CE_OK && active ? 1u : 0u);
}

static void c_pe(struct cli *c, char *args)
{
	u8 on = 0;
	if (help(c, args, omcid_cli_usage_pe))
		return;
	if (cli_scan(args, "%bu", &on) != 1) {
		pr(c, "%s", omcid_cli_usage_pe);
		return;
	}
	omcid_notify_enable(on != 0);
	pr(c, "errorcode=%d \n", CE_OK);
}

static void c_fe(struct cli *c, char *args)
{
	u8 on = 0;
	if (help(c, args, omcid_cli_usage_fe))
		return;
	if (cli_scan(args, "%bu", &on) != 1) {
		pr(c, "%s", omcid_cli_usage_fe);
		return;
	}
	omcid_core_failsafe_set(on != 0);
	pr(c, "errorcode=%d \n", CE_OK);
}

static void c_asnr(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_asnr))
		return;
	omcid_alarm_seq_reset();
	pr(c, "errorcode=%d \n", CE_OK);
}

static void c_mr(struct cli *c, char *args)
{
	int rc;
	if (help(c, args, omcid_cli_usage_mr))
		return;
	mib_lock(c->mib);
	rc = mib_reset_ex(c->ctx, c->mib, false);
	mib_unlock(c->mib);
	pr(c, "errorcode=%d \n", rc);
}

struct almd_pair { u32 type, id, idx; };
static struct { u32 n; struct almd_pair p[512]; } g_almd;

static void almd_add(void *user, u32 type, u32 id, u32 idx)
{
	(void)user;
	if (g_almd.n < ARRAY_LEN(g_almd.p)) {
		g_almd.p[g_almd.n].type = type;
		g_almd.p[g_almd.n].id = id;
		g_almd.p[g_almd.n].idx = idx;
		g_almd.n++;
	}
}

static void c_almd(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_almd))
		return;
	if (!c->ctx) {
		pr(c, "errorcode=%d \n", -3);
		return;
	}
	g_almd.n = 0;
	omci_api_maps_visit(c->ctx, almd_add, NULL);
	omcid_uni_maps_visit(almd_add, NULL);
	omci_mcast_maps_visit(almd_add, NULL);
	out("%s\n%s\n%s\n", omcid_cli_almd_rule, omcid_cli_almd_head, omcid_cli_almd_rule);
	for (u32 t = 0; t < 49; t++) {
		bool any = false;
		for (u32 i = 0; i < g_almd.n; i++) {
			if (g_almd.p[i].type != t)
				continue;
			any = true;
			out("| 0x%02x ", t);
			for (u32 k = 0; k < omcid_cli_map_names_n; k++)
				if (t >= omcid_cli_map_names[k].type && t <= omcid_cli_map_names[k].type + omcid_cli_map_names[k].count - 1u) {
					out("%-45s ", omcid_cli_map_names[k].name);
					break;
				}
			out("| 0x%08x | 0x%08x\n", g_almd.p[i].id, g_almd.p[i].idx);
		}
		if (any)
			out("%s\n", omcid_cli_almd_rule);
	}
	pr(c, "errorcode=%d \n", CE_OK);
}

#define OMCID_IOC_GPE_OMCI_WINDOW_SET 0x9f040477u
#define SWIU_WINDOW 2048u
#define SWIU_END_TIMEOUT_MS 300000u
struct swiu_window_io { u32 len; u8 data[7936]; };   /* the whole struct zeroed (7940 bytes), len = n (< 7937), the bytes copied */

static int swiu_step(struct cli *c, u16 image, u8 action, const u8 *content, u32 clen, u32 retries)
{
	static struct omci_rsp rsp;
	struct omci_msg req;
	struct me *me = mib_me_find(c->mib, OMCID_SWIMAGE_CLASS, image);
	me_action_fn h;
	struct omci_ctx *prev;
	u8 result;
	if (!me)
		return CE_ME;
	h = me->cls ? me->cls->actions[action] : NULL;
	if (!h) {
		out("ERROR(%d) Unsupported action %d for Managed Entity class id = %u\n", 0, action, OMCID_SWIMAGE_CLASS);
		return CE_OK;
	}
	memset(&req, 0, sizeof req);
	req.mt = (u8)(action | (action == OMCI_ACT_SW_DL_SECTION ? OMCI_MT_AR : 0u));
	req.dev_id = OMCI_DEV_BASELINE;
	req.class_id = OMCID_SWIMAGE_CLASS;
	req.instance = image;
	req.action = action;
	req.ar = action == OMCI_ACT_SW_DL_SECTION;
	req.content = content;
	req.content_len = (u16)clen;
	omci_rsp_start(&rsp, &req);
	for (;;) {
		mib_lock(c->mib);
		prev = c->mib->ctx;
		if (c->ctx)
			c->mib->ctx = c->ctx;
		(void)h(c->ctx, c->mib, me, &req, &rsp);
		c->mib->ctx = prev;
		mib_unlock(c->mib);
		result = rsp.clen ? rsp.content[0] : 0u;
		if (result != OMCI_MR_DEVICE_BUSY || !retries)
			break;
		retries--;
		rsp.clen = 0;
	}
	if (result) {
		out("ERROR(%d) omci_sw_updt_action_handler - message failed, MR=%u\n", 0, result);
		return -9;
	}
	return CE_OK;
}


static int swiu_upgrade(struct cli *c, u16 image, u8 commit, u8 activate, const char *path)
{
	static struct swiu_window_io win;
	static u8 sect[1 + SWIU_WINDOW];
	u8 start[5], end[12];
	long size;
	u32 total = 0, window = 0, crc = 0xFFFFFFFFu;
	int rc;
	size = g_fops && g_fops->size ? g_fops->size(path) : -1;
	if (size < 0) {
		out("ERROR(%d) %s file statistics get failed\n", 0, path);
		return -1;
	}
	if (size == 0) {
		out("ERROR(%d) %s file has zero size\n", 0, path);
		return -1;
	}
	if (!g_fops->read || g_fops->read(path, 0, sect, 0) < 0) {
		out("ERROR(%d) %s file open failed\n", 0, path);
		return -1;
	}
	start[0] = 0xff;
	set_be32(start + 1, (u32)size);
	rc = swiu_step(c, image, OMCI_ACT_SW_DL_START, start, sizeof start, (u32)size / 1000u);
	if (rc) {
		out("ERROR(%d) SW Image upgrade start failed, error=%d\n", 0, rc);
		return rc;
	}
	while (total < (u32)size) {
		long n = g_fops->read(path, total, sect + 1, SWIU_WINDOW);
		if (n <= 0) {
			out("ERROR(%d) %s file window %u read failed\n", 0, path, window);
			return -1;
		}
		memset(&win, 0, sizeof win);
		win.len = (u32)n;
		memcpy(win.data, sect + 1, (u32)n);
		rc = c->ctx ? omci_api_issue(c->ctx, OMCID_IOC_GPE_OMCI_WINDOW_SET, &win, (u32)sizeof win) : -1;
		if (rc) {
			out("ERROR(%d) SW Image window set failed, api_ret=%d\n", 0, rc);
			return -13;
		}
		sect[0] = 0;
		rc = swiu_step(c, image, OMCI_ACT_SW_DL_SECTION, sect, 1u + (u32)n, 0);
		if (rc)
			return rc;
		window++;
		total += (u32)n;
		crc = omcid_swimage_crc_update(crc, sect + 1, (u32)n);
	}
	set_be32(end, ~crc);
	set_be32(end + 4, (u32)size);
	set_be32(end + 8, SWIU_END_TIMEOUT_MS);
	rc = swiu_step(c, image, OMCI_ACT_SW_DL_END, end, 8, SWIU_END_TIMEOUT_MS / 1000u);
	if (rc) {
		out("ERROR(%d) SW Image upgrade end failed, error=%d\n", 0, rc);
		return rc;
	}
	if (commit) {
		rc = swiu_step(c, image, OMCI_ACT_SW_COMMIT, NULL, 0, 0);
		if (rc) {
			out("ERROR(%d) SW Image commit failed, error=%d\n", 0, rc);
			return rc;
		}
	}
	if (activate) {
		rc = swiu_step(c, image, OMCI_ACT_SW_ACTIVATE, NULL, 0, 0);
		if (rc)
			out("ERROR(%d) SW Image activate failed, error=%d\n", 0, rc);
	}
	return rc;
}

static void c_swiu(struct cli *c, char *args)
{
	static char path[256];
	u16 image = 0;
	u8 commit = 0, activate = 0;
	int n;
	if (help(c, args, omcid_cli_usage_swiu))
		return;
	n = cli_scan(args, "%hu %bu %bu %s", &image, &commit, &activate, path, (u32)sizeof path);
	out("fct_ret=%d\n", n);
	if (n < 4) {
		pr(c, "%s", omcid_cli_usage_swiu);
		return;
	}
	pr(c, "errorcode=%d\n", swiu_upgrade(c, image, commit, activate, path));
	omcid_mib_touch(c->mib, OMCID_CHG_OTHER, OMCID_SWIMAGE_CLASS, image, 0);
}

enum rec_field { RF_OFFSET, RF_SIZE, RF_PROP, RF_VERSION, RF_TYPE };

static int rec_get(struct cli *c, u16 class_id, u32 attr, enum rec_field f, u32 *val)
{
	const struct me_class *cls = mib_class_lookup(c->mib, class_id);
	const struct omcid_model_class *mc = omcid_model_find(class_id);
	struct cli_attr a;
	if (!cls)
		return CE_CLASS;
	if (attr - 1u >= 16u)
		return CE_ATTR;
	if (f == RF_VERSION) {
		const struct omcid_model_attr *ma = mc ? omcid_model_attr(mc, (u8)attr) : NULL;
		*val = ma ? ma->omcc_mask : (attr_info(c->ctx, class_id, cls, (u8)attr, &a) ? 0x3ffu : 0u);
		return CE_OK;
	}
	if (!attr_info(c->ctx, class_id, cls, (u8)attr, &a) || !a.prop)
		return CE_ATTR;
	switch (f) {
	case RF_SIZE: *val = a.size; break;
	case RF_PROP: *val = a.prop; break;
	case RF_TYPE: *val = a.fmt; break;
	default: {
		u32 o = 0;
		if (mc) {
			for (u8 n = 1; n < attr; n++) {
				const struct omcid_model_attr *ma = omcid_model_attr(mc, n);
				if (ma)
					o += ma->size;
			}
		} else {
			const struct me_attr *ma = me_attr_of(cls, (u8)attr);
			o = ma ? ma->offset : 0u;
		}
		*val = o;
		break;
	}
	}
	return CE_OK;
}

static void rec_cmd(struct cli *c, char *args, const char *usage, enum rec_field f, const char *fmt)
{
	u16 cls = 0;
	u32 attr = 0, v = 0;
	int rc;
	if (help(c, args, usage))
		return;
	if (cli_scan(args, "%hu %u", &cls, &attr) != 2) {
		pr(c, "%s", usage);
		return;
	}
	rc = rec_get(c, cls, attr, f, &v);
	pr(c, fmt, rc, rc == CE_OK ? v : 0u);
}

static void c_meaog(struct cli *c, char *args) { rec_cmd(c, args, omcid_cli_usage_meaog, RF_OFFSET, "errorcode=%d attr_offset=%u \n"); }
static void c_measg(struct cli *c, char *args) { rec_cmd(c, args, omcid_cli_usage_measg, RF_SIZE, "errorcode=%d attr_size=%u \n"); }
static void c_meapg(struct cli *c, char *args) { rec_cmd(c, args, omcid_cli_usage_meapg, RF_PROP, "errorcode=%d attr_prop=%u \n"); }
static void c_meavg(struct cli *c, char *args) { rec_cmd(c, args, omcid_cli_usage_meavg, RF_VERSION, "errorcode=%d mask=%u \n"); }
static void c_meatg(struct cli *c, char *args) { rec_cmd(c, args, omcid_cli_usage_meatg, RF_TYPE, "errorcode=%d attr_type=%u \n"); }

static void c_cpg(struct cli *c, char *args)
{
	u16 cls = 0;
	if (help(c, args, omcid_cli_usage_cpg))
		return;
	if (cli_scan(args, "%hu", &cls) != 1) {
		pr(c, "%s", omcid_cli_usage_cpg);
		return;
	}
	if (!mib_class_lookup(c->mib, cls))
		pr(c, "errorcode=%d me_prop=%u \n", CE_CLASS, 0u);
	else
		pr(c, "errorcode=%d me_prop=%u \n", CE_OK, (unsigned)class_prop(cls));
}

/* meis: "%hu" exactly 1 else the usage; omci_me_is_supported = the class lookup (-8 / 0) */
static void c_meis(struct cli *c, char *args)
{
	u16 cls = 0;
	if (help(c, args, omcid_cli_usage_meis))
		return;
	if (cli_scan(args, "%hu", &cls) != 1) {
		pr(c, "%s", omcid_cli_usage_meis);
		return;
	}
	pr(c, "errorcode=%d \n", mib_class_lookup(c->mib, cls) ? CE_OK : CE_CLASS);
}

/* mecg: omci_me_count_get = the MIB's ME count -> "errorcode=%d count=%lu \n" */
static void c_mecg(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_mecg))
		return;
	pr(c, "errorcode=%d count=%u \n", CE_OK, (unsigned)c->mib->me_count);
}

static int class_dump(struct cli *c, u16 class_id, bool xml)
{
	const struct me_class *cls = mib_class_lookup(c->mib, class_id);
	struct cli_attr a;
	char ps[12];
	u16 cprop;
	if (!cls)
		return CE_CLASS;
	cprop = class_prop(class_id);
	if (!xml)
		pr(c, "Class ID    = %d (%s)\n", class_id, class_name(class_id, cls));
	else
		pr(c, "<class id=\"%d\" class_name=\"%s\"%s>\n", class_id, class_name(class_id, cls),
		   (cprop & 0x8000u) ? " review=\"x\"" : "");
	for (u8 n = 1; n <= 16; n++) {
		const char *ty;
		if (!attr_info(c->ctx, class_id, cls, n, &a) || !a.prop)
			continue;
		ty = a.fmt >= 1 && a.fmt <= 7 ? g_types[a.fmt - 1] : "";
		if (!xml) {
			prop_string(a.prop, ps);
			pr(c, "%2u %-25s %5db %-5s%s\n", (unsigned)(n - 1u), a.name ? a.name : "", a.size, ty, ps);
		} else {
			pr(c, "\t<attribute attr_name=\"%s\" size=\"%d\" pos=\"%d\" type=\"%s\"", a.name ? a.name : "", a.size,
			   (int)(n - 1u), ty);
			prop_xml(c, a.prop);
			pr(c, "/>\n");
		}
	}
	if (xml)
		pr(c, "</class>\n");
	return CE_OK;
}

static u32 class_slots(u16 *out, u32 cap)
{
	u32 n = 0;
	for (u32 i = 0; i < omcid_vendor_class_order_n && n < cap; i++) {
		u16 v = omcid_vendor_class_order[i];
		u32 j = n++;
		while (j > 0 && out[j - 1] > v) {
			out[j] = out[j - 1];
			j--;
		}
		out[j] = v;
	}
	return n;
}

/* cg: "%hi" exactly 1 else "errorcode=-1" (no usage); the class dump; "errorcode=%d\n" */
static void c_cg(struct cli *c, char *args)
{
	u16 cls = 0;
	if (help(c, args, omcid_cli_usage_cg))
		return;
	if (cli_scan(args, "%hi", &cls) != 1) {
		pr(c, "errorcode=%d\n", CE_ERROR);
		return;
	}
	pr(c, "errorcode=%d\n", class_dump(c, cls, false));
}

/* cda: every class slot's dump until the first error; "errorcode=%d\n" */
static void c_cda(struct cli *c, char *args)
{
	u16 slots[128];
	u32 n;
	int rc = CE_OK;
	if (help(c, args, omcid_cli_usage_cda))
		return;
	n = class_slots(slots, ARRAY_LEN(slots));
	for (u32 i = 0; i < n && rc == CE_OK; i++)
		rc = class_dump(c, slots[i], false);
	pr(c, "errorcode=%d\n", rc);
}

/* cdx: "<classes>" + every class slot's XML dump (errors ignored) + "</classes>" (no newline) */
static void c_cdx(struct cli *c, char *args)
{
	u16 slots[128];
	u32 n;
	if (help(c, args, omcid_cli_usage_cdx))
		return;
	n = class_slots(slots, ARRAY_LEN(slots));
	pr(c, "<classes>");
	for (u32 i = 0; i < n; i++)
		(void)class_dump(c, slots[i], true);
	pr(c, "</classes>");
}

/* mdx: omci_me_count_get + omci_me_list_get (the MIB's order), "<mib>", every ME's XML dump (the record dump
 * with xml 1, interval 0), "</mib>" (no newline) */
static void c_mdx(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_mdx))
		return;
	pr(c, "<mib>");
	for (struct me *me = next_me(c->mib, NULL); me; me = next_me(c->mib, me))
		(void)dump_me(c, me->class_id, me->instance, 0, true);
	pr(c, "</mib>");
}

/* ======================================================== the debug levels dlg / dls / dmlg / dmls */
#define DBG_MODULES 11u
static const u32 g_lvl_init[DBG_MODULES] = { 4, 1, 1, 1, 1, 4, 1, 4, 4, 4, 4 };   /* the vendor's initial levels */
static u32 g_lvl[DBG_MODULES] = { 4, 1, 1, 1, 1, 4, 1, 4, 4, 4, 4 };
static u8  g_api_lvl = 2;     /* omci_api's level, initially 2; module 2 reads and writes it */
static u32 g_ifxos_lvl = 3;   /* the IFXOS level, initially 3; module 8 writes it */

static void dbg_levels_reset(void)
{
	memcpy(g_lvl, g_lvl_init, sizeof g_lvl);
	g_api_lvl = 2;
	g_ifxos_lvl = 3;
}

int omcid_dbg_module_level_set(u32 module, u32 level)
{
	if (module >= DBG_MODULES || level >= 5u)
		return CE_BOUNDS;
	if (module == 8u) {
		if (level == 0u)
			level = 1u;
		g_ifxos_lvl = level;
	}
	g_lvl[module] = level;
	if (module == 2u)
		g_api_lvl = (u8)level;
	return CE_OK;
}

int omcid_dbg_module_level_get(u32 module, u32 *level)
{
	if (!level)
		return CE_NO_BITMAP;
	if (module >= DBG_MODULES) {
		*level = 0;
		return CE_BOUNDS;
	}
	*level = module == 2u ? g_api_lvl : module == 9u ? 4u : g_lvl[module];
	return CE_OK;
}

int omcid_dbg_level_set(u32 level)
{
	if (level >= 5u)
		return CE_BOUNDS;
	for (u32 m = 0; m < DBG_MODULES; m++)
		(void)omcid_dbg_module_level_set(m, level);
	return CE_OK;
}

void omcid_dbg_mib_reset(void)
{
	u32 saved[DBG_MODULES];
	if (g_lvl[7] != 4u)
		return;
	memcpy(saved, g_lvl, sizeof saved);
	for (u32 m = 0; m < DBG_MODULES; m++)
		(void)omcid_dbg_module_level_set(m, saved[m]);
}

/* dlg: every module's level read first (0..10; a failure -> "errorcode=%d\n" alone), then the table of modules
 * 1..10 and "errorcode=%d \n" */
static void c_dlg(struct cli *c, char *args)
{
	static const char *const names[] = { "", "CORE ", "API  ", "MIB  ", "ME   ", "MSG  ", "PM   ", "MIBRS", "IFXOS",
					      "VoIP ", "MCC  " };
	static const char *const cols[] = {
		"   (+)   |         |         |         |         |", "         |   (+)   |         |         |         |",
		"         |         |   (+)   |         |         |", "         |         |         |   (+)   |         |",
		"         |         |         |         |   (+)   |" };
	static const char rule[] = "+----+-------+---------+---------+---------+---------+---------+---------------\n";
	u32 lv[DBG_MODULES];
	if (help(c, args, omcid_cli_usage_dlg))
		return;
	for (u32 m = 0; m < DBG_MODULES; m++) {
		int rc = omcid_dbg_module_level_get(m, &lv[m]);
		if (rc != CE_OK) {
			pr(c, "errorcode=%d\n", rc);
			return;
		}
	}
	pr(c, "%s| No | name  | MSG (%u) | PRN (%u) | WRN (%u) | ERR (%u) | OFF (%u) |\n%s", rule, 0u, 1u, 2u, 3u, 4u, rule);
	for (u32 m = 1; m < DBG_MODULES; m++)
		pr(c, "| %2d | %s |%s\n", (int)m, names[m],
		   lv[m] < 5u ? cols[lv[m]] : "    ?    |    ?    |    ?    |    ?    |    ?    |");
	pr(c, "%serrorcode=%d \n", rule, CE_OK);
}

/* dls: "%u" exactly 1 else the usage; omci_dbg_level_set -> "errorcode=%d \n" */
static void c_dls(struct cli *c, char *args)
{
	u32 v = 0;
	if (help(c, args, omcid_cli_usage_dls))
		return;
	if (cli_scan(args, "%u", &v) != 1) {
		pr(c, "%s", omcid_cli_usage_dls);
		return;
	}
	pr(c, "errorcode=%d \n", omcid_dbg_level_set(v));
}

/* dmlg: "%u" exactly 1 else the usage -> "errorcode=%d level=%u \n" */
static void c_dmlg(struct cli *c, char *args)
{
	u32 m = 0, v = 0;
	int rc;
	if (help(c, args, omcid_cli_usage_dmlg))
		return;
	if (cli_scan(args, "%u", &m) != 1) {
		pr(c, "%s", omcid_cli_usage_dmlg);
		return;
	}
	rc = omcid_dbg_module_level_get(m, &v);
	pr(c, "errorcode=%d level=%u \n", rc, v);
}

/* dmls: "%u %u" exactly 2 else the usage -> "errorcode=%d \n" */
static void c_dmls(struct cli *c, char *args)
{
	u32 m = 0, v = 0;
	if (help(c, args, omcid_cli_usage_dmls))
		return;
	if (cli_scan(args, "%u %u", &m, &v) != 2) {
		pr(c, "%s", omcid_cli_usage_dmls);
		return;
	}
	pr(c, "errorcode=%d \n", omcid_dbg_module_level_set(m, v));
}

/* ==================================================================== the versions vig / omcivg */
#define OMCID_IOC_ONU_VERSION_GET 0x41e00104u
#define OMCID_SW_VERSION    "6BA1896SPE2C05"            /* the vendor's value */
#define OMCID_SW_INTERNAL   "1620-00802-05-00-000D-01"  /* the vendor's value */

static void c_vig(struct cli *c, char *args)
{
	static u8 buf[480];
	char onu[80];
	const char *api = "7.5.1";
	u32 n;
	if (help(c, args, omcid_cli_usage_vig))
		return;
	memset(buf, 0, sizeof buf);
	if (omci_api_issue(c->ctx, OMCID_IOC_ONU_VERSION_GET, buf, sizeof buf) == 0 &&
	    (n = (u32)strnlen((const char *)buf, sizeof buf)) < sizeof onu) {
		memcpy(onu, buf, n);
		onu[n] = 0;
	} else {
		strlcpy(onu, "n/a", sizeof onu);
		api = "n/a";
	}
	pr(c, "errorcode=%d omci_version=\"%s\" ifxos_version=\"%u.%u.%u\" onu_version=\"%s\" firmware_version=\"%s\" "
	   "omci_api_version=\"%s\" \n", CE_OK, "7.5.1", 1u, 6u, 6u, onu, "n/a", api);
}

/* omcivg: the two version constants, errorcode 0 */
static void c_omcivg(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_omcivg))
		return;
	pr(c, "errorcode=%d software_Version=%s, internal_version = %s\n", CE_OK, OMCID_SW_VERSION, OMCID_SW_INTERNAL);
}

static void c_rms(struct cli *c, char *args)
{
	static u8 frame[1976];
	static u8 ex[4 + 1980];
	u32 count;
	int n, rc;
	if (help(c, args, omcid_cli_usage_rms))
		return;
	if (!*args) {
		pr(c, "%s", omcid_cli_usage_rms);
		return;
	}
	memset(frame, 0, sizeof frame);
	n = hex_bytes(args, frame, sizeof frame, 0);
	if (n < 0) {
		pr(c, "Parse error: too long command!");
		return;
	}
	if (frame[3] == OMCI_DEV_BASELINE && n == 40) {
		memcpy(ex + 4, frame, 40);
		ex[44] = 0; ex[45] = 0; ex[46] = 0; ex[47] = 0x28;
		count = 44;
	} else if (frame[3] == OMCI_DEV_EXTENDED && (u32)n < 1980u) {
		memcpy(ex + 4, frame, (u32)n);
		count = (u32)n;
	} else {
		pr(c, "errorcode=%d\n", CE_ERROR);
		return;
	}
	ex[0] = (u8)(count >> 24); ex[1] = (u8)(count >> 16); ex[2] = (u8)(count >> 8); ex[3] = (u8)count;
	rc = omci_api_issue(c->ctx, OMCID_IOC_OMCI_SEND, ex, count + 4u);
	pr(c, "errorcode=%d\n", rc > 0 ? 0 : rc);
}

static void c_acoff(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_acoff))
		return;
	(void)omcid_power_ac_off(c->ctx);
	pr(c, "errorcode=%d\n", CE_OK);
}

static void c_acon(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_acon))
		return;
	(void)omcid_power_ac_on(c->ctx);
	pr(c, "errorcode=%d\n", CE_OK);
}

/* ie: "%bu" exactly 1 else the usage; pm_interval_end with that byte as
 * the interval end time (`ie 300` = 44) — the 15-min interval end walk run by hand -> "errorcode=%d \n" */
static void c_ie(struct cli *c, char *args)
{
	u8 v = 0;
	if (help(c, args, omcid_cli_usage_ie))
		return;
	if (cli_scan(args, "%bu", &v) != 1) {
		pr(c, "%s", omcid_cli_usage_ie);
		return;
	}
	pr(c, "errorcode=%d \n", omcid_pm_interval_end(c->ctx, c->mib, v));
}

/* ======================================================== lib_cli 2.7.2's built-ins what / quit */
bool omcid_cli_quit_requested(void) { return g_quit; }

/* what: "CLI Library, Version 2.7.2.\n" whatever the arguments */
static void c_what(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_what))
		return;
	pr(c, "%s", omcid_cli_what);
}

static void c_quit(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_quit))
		return;
	g_quit = true;
}

/* ============================================================================================== the table */
struct cli_cmd {
	const char *sh, *lg;
	void (*fn)(struct cli *c, char *args);
};
static const struct cli_cmd g_cmds[] = {
	{ "aas",   "attr_avc_send",                c_aas },
	{ "ac",    "attr_change",                  c_ac },
	{ "acoff", "ac_power_off",                 c_acoff },
	{ "acon",  "ac_power_on",                  c_acon },
	{ "almd",  "al_mapper_dump",               c_almd },
	{ "asnr",  "alarm_seq_num_reset",          c_asnr },
	{ "atg",   "action_timeout_get",           c_atg },
	{ "ats",   "action_timeout_set",           c_ats },
	{ "cda",   "class_dump_all",               c_cda },
	{ "cdx",   "class_dump_xml",               c_cdx },
	{ "cg",    "class_get",                    c_cg },
	{ "cpg",   "class_prop_get",               c_cpg },
	{ "dlg",   "dbg_level_get",                c_dlg },
	{ "dls",   "dbg_level_set",                c_dls },
	{ "dmlg",  "dbg_module_level_get",         c_dmlg },
	{ "dmls",  "dbg_module_level_set",         c_dmls },
	{ "fe",    "failsafe_enable",              c_fe },
	{ "ie",    "interval_end",                 c_ie },
	{ "img",   "iop_mask_get",                 c_img },
	{ "ims",   "iop_mask_set",                 c_ims },
	{ "md",    "mib_dump",                     c_md },
	{ "mda",   "mib_dump_all",                 c_mda },
	{ "mdx",   "mib_dump_xml",                 c_mdx },
	{ "meadg", "managed_entity_attr_data_get", c_meadg },
	{ "meads", "managed_entity_attr_data_set", c_meads },
	{ "meag",  "managed_entity_alarm_get",     c_meag },
	{ "meaog", "managed_entity_attr_offset_get", c_meaog },
	{ "meapg", "managed_entity_attr_prop_get", c_meapg },
	{ "meas",  "managed_entity_alarm_set",     c_meas },
	{ "measg", "managed_entity_attr_size_get", c_measg },
	{ "meatg", "managed_entity_attr_type_get", c_meatg },
	{ "meavg", "managed_entity_attr_version_get", c_meavg },
	{ "mec",   "managed_entity_create",        c_mec },
	{ "mecg",  "managed_entity_count_get",     c_mecg },
	{ "med",   "managed_entity_delete",        c_med },
	{ "meg",   "managed_entity_get",           c_meg },
	{ "meis",  "managed_entity_is_supported",  c_meis },
	{ "mng",   "msg_num_get",                  c_mng },
	{ "mps",   "msg_pool_size",                c_mps },
	{ "mr",    "mib_reset",                    c_mr },
	{ "omcivg", "omci_current_version_get",    c_omcivg },
	{ "pe",    "processing_enable",            c_pe },
	{ "rmr",   "raw_message_recv",             c_rmr },
	{ "rms",   "raw_message_send",             c_rms },
	{ "swiu",  "sw_image_upgrade",             c_swiu },
	{ "vig",   "version_information_get",      c_vig },
};

/* lib_cli's built-in `help` (libcli 2.7.2): the registered commands by group, then the three built-ins. Its own usage =
 * lib_cli's own `help -h` reply. */
static void c_help(struct cli *c, char *args)
{
	if (help(c, args, omcid_cli_usage_help))
		return;
	pr(c, "== Group: <CLI commands (misc)> ===\n");
	for (u32 i = 0; i < ARRAY_LEN(g_cmds); i++) {
		char nm[24];
		snprintf(nm, sizeof nm, "%s,", g_cmds[i].sh);
		pr(c, "   %-15s%s\n", nm, g_cmds[i].lg);
	}
	pr(c, "== Group: <CLI built-in commands> ===\n");
	pr(c, "   %-15s%s\n", "help,", "Help");
	pr(c, "   %-15s%s\n", "quit,", "Quit");
	pr(c, "   %-15s%s\n", "what,", "what_string");
}

static void exec_cmd(struct cli *c, char *name, char *args)
{
	static char empty[1];
	name = ws_squeeze(name);
	empty[0] = '\0';
	args = args ? ws_squeeze(args) : empty;
	if (str_eq(name, "help")) {
		c_help(c, args);
		return;
	}
	if (str_eq(name, "what")) {
		c_what(c, args);
		return;
	}
	if (str_eq(name, "quit")) {
		c_quit(c, args);
		return;
	}
	for (u32 i = 0; i < ARRAY_LEN(g_cmds); i++)
		if (str_eq(name, g_cmds[i].sh) || str_eq(name, g_cmds[i].lg)) {
			g_cmds[i].fn(c, args);
			return;
		}
	pr(c, "errorcode=-1 (unknown command)\n");
}

void omcid_cli_request(struct omci_ctx *ctx, struct mib *mib, char *req, u32 len, strbuf *out)
{
	struct cli c = { ctx, mib, out };
	char *p = req, *end = req + len;
	u8 org = mib ? omcid_mib_origin(mib, OMCID_ORIGIN_CLI) : 0;
	*end = '\0';
	while (p < end && *p) {
		char *line = p, *e = p, *name, *args = NULL;
		u32 before;
		while (*e && *e != '\n')
			e++;
		p = *e ? e + 1 : e;
		*e = '\0';
		if (!*line)
			continue;                                   /* strtok_r(…, "\n") skips empty lines */
		/* the command word: strtok_r(line, " \t\n"); its arguments: strtok_r(NULL, "\n") = the rest after ONE delimiter */
		name = line;
		while (*name == ' ' || *name == '\t')
			name++;
		if (!*name)
			continue;                                   /* a blank line: no token */
		{
			char *q = name;
			while (*q && *q != ' ' && *q != '\t')
				q++;
			if (*q) {
				*q = '\0';
				args = q + 1;
				if (!*args)
					args = NULL;
			}
		}
		before = out->len;
		exec_cmd(&c, name, args);
		if (g_quit)
			break;                                      /* `quit`: the CLI loop ends, nothing more is run */
		if (out->len - before == 1u)
			break;                                      /* lib_cli's "quit" contract: a return value of 1 ends the request */
	}
	if (mib)
		(void)omcid_mib_origin(mib, org);
}
