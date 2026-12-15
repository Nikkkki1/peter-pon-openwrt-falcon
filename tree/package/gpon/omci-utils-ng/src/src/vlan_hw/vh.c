/* SPDX-License-Identifier: GPL-2.0-only */
#include "vh.h"
#include "qh.h"                                     /* qh_field / qh_errorcode / qh_words: the CLI reply parsers */
#include "omng_status.h"
#include "ngd_live.h"                               /* the live sampler's never-list */
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

const struct vh_verb vh_verbs[] = {
	{ "gpegpg", "IND" },             /* gpe_gem_port_get: GTC 0x054 */
	{ "gpevtfg", "COP" },            /* gpe_vlan_tagging_filter_get: COP READ of 0x11 + <= 64 of 0x12, index < 128 */
	{ "gpetr", "COP/MBX" },          /* gpe_table_entry_read — ONLY through vh_cmd_tr: COP for 25/33/17/41/42/43, MBX for 65/67 */
};
const u32 vh_verbs_n = ARRAY_LEN(vh_verbs);

bool vh_verb_ok(const char *verb)
{
	for (u32 i = 0; i < vh_verbs_n; i++)
		if (str_eq(verb, vh_verbs[i].verb)) return true;
	return false;
}

int vh_cmd(char *buf, u32 cap, const char *verb, u32 arg)
{
	strbuf sb;
	if (!verb || !vh_verb_ok(verb)) return -1;
	if (ngd_live_verb_forbidden(verb)) return -1;
	if (str_eq(verb, "gpetr")) return -1;             /* ⛔ two arguments, bounded: vh_cmd_tr only */
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "%s %u", verb, arg);
	return sb_ok(&sb) ? (int)sb.len : -1;
}

/* the tables vh_cmd_tr accepts: id, rows (cop_tbl_cfg / pe_tbl_cfg), words in the reply, printed reversed (COP) or not (PE) */
static const struct { u8 id; u16 rows; u8 words; bool rev; } TBL[] = {
	{ 17, 128, 2, true },
	{ 25, 256, 4, true },    /* ONU_GPE_DS_GEM_PORT_TABLE */
	{ 33, 256, 2, true },    /* ONU_GPE_US_GEM_PORT_TABLE */
	{ 41, 128, 2, true },    /* ONU_GPE_EXTENDED_VLAN_TABLE */
	{ 42, 1024, 2, true },   /* ONU_GPE_VLAN_RULE_TABLE */
	{ 43, 1024, 2, true },   /* ONU_GPE_VLAN_TREATMENT_TABLE */
	{ 65, 88, 4, false },    /* ONU_GPE_BRIDGE_PORT_TABLE (PE) */
	{ 67, 8, 8, false },     /* ONU_GPE_LAN_PORT_TABLE (PE) */
};

static int tbl_ix(u32 table)
{
	for (u32 i = 0; i < ARRAY_LEN(TBL); i++)
		if (TBL[i].id == table) return (int)i;
	return -1;
}
u32 vh_table_rows(u32 table) { int i = tbl_ix(table); return i < 0 ? 0 : TBL[i].rows; }
u32 vh_table_words(u32 table) { int i = tbl_ix(table); return i < 0 ? 0 : TBL[i].words; }
bool vh_table_reversed(u32 table) { int i = tbl_ix(table); return i >= 0 && TBL[i].rev; }

/* ⛔ The COP READ command word takes the row UNMASKED in 7.5.1 and the PE read does not bound it: only
 * the tables above, only rows inside each, ever leave this function. */
int vh_cmd_tr(char *buf, u32 cap, u32 table, u32 row)
{
	strbuf sb;
	if (!vh_table_rows(table) || row >= vh_table_rows(table)) return -1;
	if (!vh_verb_ok("gpetr") || ngd_live_verb_forbidden("gpetr")) return -1;
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "gpetr %u %u", table, row);
	return sb_ok(&sb) ? (int)sb.len : -1;
}

/* ============================================================================================ the rule decoder */
#define B(w, b) (((w) >> (b)) & 1u)
#define F(w, lo, n) (((w) >> (lo)) & ((1u << (n)) - 1u))
#define RULE_W0_NAMED 0x1BFFFF07u
#define RULE_W1_NAMED 0xE3FBFFFFu
#define TREAT_W0_NAMED 0x000FFFFFu
#define TREAT_W1_NAMED 0x870FFFFFu

static const char *const ETHN[6] = { NULL, "ipoe", "pppoe", "arp", "ipv6", "filter5" };

static void put_u_or_null(strbuf *sb, const char *key, bool on, u32 v)
{
	if (on) sb_printf(sb, "\"%s\":%u", key, v);
	else sb_printf(sb, "\"%s\":null", key);
}

static void put_str_or_null(strbuf *sb, const char *key, const char *v)
{
	if (v) sb_printf(sb, "\"%s\":\"%s\"", key, v);
	else sb_printf(sb, "\"%s\":null", key);
}

/* one side of the rule's filter: outer = w0 bits, inner = w1 bits */
struct tagf { bool prio_en, vid_en, tpid, de_en; u32 prio, vid, de; };

static void put_tagf(strbuf *sb, const char *key, const struct tagf *f)
{
	sb_printf(sb, "\"%s\":{", key);
	put_u_or_null(sb, "prio", f->prio_en, f->prio);
	sb_putc(sb, ',');
	put_u_or_null(sb, "vid", f->vid_en, f->vid);
	sb_printf(sb, ",\"input_tpid\":%s,", f->tpid ? "true" : "false");
	put_u_or_null(sb, "de", f->de_en, f->de);
	sb_putc(sb, '}');
}

struct tagt { u32 treat, vid, tpid; };

static void put_tagt(strbuf *sb, const char *key, const struct tagt *t)
{
	sb_printf(sb, "\"%s\":{\"treatment\":%u,\"vid\":%u,\"tpid\":%u}", key, t->treat, t->vid, t->tpid);
}

/* a received tag's name in model.uc's vocabulary: for a double-tagged frame "outer"/"inner"; for a single-tagged frame the only
 * tag is "inner" (G.988 and model.uc call it so) — and in the GPE it is the OUTER position; a copy from a position the
 * frame does not have is "absent" (what 7.5.1's engine does then is not in the driver) */
static const char *copy_name(u32 n, bool want_outer)
{
	if (n == 2) return want_outer ? "outer" : "inner";
	if (n == 1 && want_outer) return "inner";
	return "absent";
}

void vh_rule_json(strbuf *sb, u32 row, const u32 r[2], const u32 t[2])
{
	u32 w0 = r[0], w1 = r[1], t0 = t[0], t1 = t[1];
	struct tagf o = { B(w0, 8), B(w0, 12), B(w0, 25), B(w0, 27), F(w0, 9, 3), F(w0, 13, 12), B(w0, 28) };
	struct tagf in = { B(w1, 0), B(w1, 4), B(w1, 17), B(w1, 19), F(w1, 1, 3), F(w1, 5, 12), B(w1, 20) };
	struct tagt ta = { F(t1, 0, 4), F(t1, 4, 13), F(t1, 17, 3) }, tb = { F(t0, 0, 4), F(t0, 4, 13), F(t0, 17, 3) };
	u32 counts[3], nc = 0, eth[5], ne = 0;
	bool discard = B(t1, 24), keep_outer = !B(t1, 25), keep_inner = !B(t1, 26);
	if (B(w0, 0)) counts[nc++] = 0;
	if (B(w0, 1)) counts[nc++] = 1;
	if (B(w0, 2)) counts[nc++] = 2;
	for (u32 k = 1; k <= 5; k++)
		if (B(w1, 20 + k)) eth[ne++] = k;

	sb_printf(sb, "{\"row\":%u,\"treatment_valid\":%u,\"raw\":\"%08x %08x %08x %08x\"", row, t1 >> 31, w0, w1, t0, t1);
	sb_puts(sb, ",\"filter\":{\"tags\":[");
	for (u32 k = 0; k < nc; k++) sb_printf(sb, "%s%u", k ? "," : "", counts[k]);
	sb_printf(sb, "],\"default\":%s,\"ethertype\":[", B(w1, 29) ? "true" : "false");
	for (u32 k = 0; k < ne; k++) sb_printf(sb, "%s%u", k ? "," : "", eth[k]);
	sb_puts(sb, "],");
	put_tagf(sb, "outer", &o);
	sb_putc(sb, ',');
	put_tagf(sb, "inner", &in);
	sb_printf(sb, "},\"treatment\":{\"discard\":%s,\"keep_outer\":%s,\"keep_inner\":%s,", discard ? "true" : "false",
		     keep_outer ? "true" : "false", keep_inner ? "true" : "false");
	put_tagt(sb, "taga", &ta);
	sb_putc(sb, ',');
	put_tagt(sb, "tagb", &tb);
	sb_putc(sb, '}');

	if (nc != 1) {
		sb_puts(sb, ",\"from\":null,\"to\":null");
	} else {
		u32 n = counts[0];
		/* from: the filter on the received frame; for a single-tagged frame the GPE filters its only tag with the OUTER fields */
		bool has_vid = false, has_prio = false;
		u32 vid = 0, prio = 0;
		sb_printf(sb, ",\"from\":{\"tags\":%u,", n);
		if (n >= 1) { has_vid = o.vid_en; vid = o.vid; has_prio = o.prio_en; prio = o.prio; }
		put_u_or_null(sb, "vid", has_vid, vid);
		sb_putc(sb, ',');
		put_u_or_null(sb, "prio", has_prio, prio);
		sb_putc(sb, ',');                                /* the inner filter: a double-tagged rule's only (else null) */
		put_u_or_null(sb, "inner_vid", n == 2 && in.vid_en, in.vid);
		sb_putc(sb, ',');
		put_u_or_null(sb, "inner_prio", n == 2 && in.prio_en, in.prio);
		sb_putc(sb, ',');
		put_str_or_null(sb, "ethertype", ne == 1 ? ETHN[eth[0]] : NULL);
		sb_putc(sb, '}');
		/* to: treatment applied — tags out = [taga][tagb][received outer if kept][received inner if kept] */
		if (discard) {
			sb_puts(sb, ",\"to\":{\"discard\":true,\"tags\":null,\"vid\":null,\"prio\":null,\"vid_copy\":null,"
				       "\"prio_copy\":null,\"added\":null,\"removed\":null,\"stack\":[]}");
		} else {
			const struct tagt *add[2];
			u32 na = 0, nk = 0, tv = 0, tp = 0;
			bool kept_o = n >= 1 && keep_outer, kept_i = n >= 2 && keep_inner, tv_on = false, tp_on = false;
			const char *vcopy = NULL, *pcopy = NULL;
			if (ta.treat <= 10) add[na++] = &ta;
			if (tb.treat <= 10) add[na++] = &tb;
			nk = (kept_o ? 1u : 0u) + (kept_i ? 1u : 0u);
			if (na) {
				const struct tagt *x = add[0];
				if (x->vid <= 4094) { tv_on = true; tv = x->vid; }
				else if (x->vid == 4096 || x->vid == 4097) {
					bool want_outer = x->vid == 4097;
					vcopy = copy_name(n, want_outer);
					if (n == 2) { tv_on = want_outer ? has_vid : in.vid_en; tv = want_outer ? vid : in.vid; }
					else if (n == 1 && want_outer) { tv_on = has_vid; tv = vid; }
				}
				if (x->treat <= 7) { tp_on = true; tp = x->treat; }
				else if (x->treat == 8) pcopy = copy_name(n, false);
				else if (x->treat == 9) pcopy = copy_name(n, true);
				else pcopy = "dscp";
			} else if (kept_o) {
				vcopy = n == 2 ? "outer" : "inner";
				tv_on = has_vid;
				tv = vid;
			} else if (kept_i) {
				vcopy = "inner";
				tv_on = in.vid_en;
				tv = in.vid;
			}
			sb_printf(sb, ",\"to\":{\"discard\":false,\"tags\":%u,", na + nk);
			put_u_or_null(sb, "vid", tv_on, tv);
			sb_putc(sb, ',');
			put_u_or_null(sb, "prio", tp_on, tp);
			sb_putc(sb, ',');
			put_str_or_null(sb, "vid_copy", vcopy);
			sb_putc(sb, ',');
			put_str_or_null(sb, "prio_copy", pcopy);
			sb_printf(sb, ",\"added\":%u,\"removed\":%u,\"stack\":[", na, n - nk);
			for (u32 k = 0; k < na; k++)
				sb_printf(sb, "%s{\"src\":\"%s\",\"vid_code\":%u,\"prio_code\":%u,\"tpid_code\":%u}", k ? "," : "",
					     add[k] == &ta ? "taga" : "tagb", add[k]->vid, add[k]->treat, add[k]->tpid);
			if (kept_o) sb_printf(sb, "%s{\"src\":\"rx_outer\",\"vid_code\":null,\"prio_code\":null,\"tpid_code\":null}",
						 na ? "," : "");
			if (kept_i) sb_printf(sb, "%s{\"src\":\"rx_inner\",\"vid_code\":null,\"prio_code\":null,\"tpid_code\":null}",
						 (na || kept_o) ? "," : "");
			sb_puts(sb, "]}");
		}
	}
	sb_printf(sb, ",\"unnamed_bits\":%s}",
		     ((w0 & ~RULE_W0_NAMED) || (w1 & ~RULE_W1_NAMED) || (t0 & ~TREAT_W0_NAMED) || (t1 & ~TREAT_W1_NAMED)) ? "true" :
		     "false");
}

/* ============================================================================================ the walk */
static int get(struct qh_io *io, const char *verb, u32 arg)
{
	char cmd[48];
	if (io->dead) return -1;
	if (vh_cmd(cmd, sizeof cmd, verb, arg) < 0) {
		qh_note(io, "refused", verb ? verb : "?");
		return -1;
	}
	return qh_xchg(io, cmd, verb);
}

/* one table row in DATA order (d[0] = the formatter's w0): 1 = read, 0 = not (refused, errorcode, dead, unparsable — noted) */
static int row(struct qh_io *io, u32 table, u32 r, u32 *d)
{
	char cmd[48];
	u32 p[8], n = vh_table_words(table);
	if (io->dead) return 0;
	if (vh_cmd_tr(cmd, sizeof cmd, table, r) < 0) {
		qh_note(io, "refused", "gpetr");
		return 0;
	}
	if (qh_xchg(io, cmd, "gpetr") != 1) return 0;
	if (!n || n > 8 || !qh_words(io->reply, p, n)) {
		qh_note(io, "parse", "gpetr");
		return 0;
	}
	for (u32 k = 0; k < n; k++) d[k] = vh_table_reversed(table) ? p[n - 1 - k] : p[k];
	return 1;
}

static void sep(strbuf *sb, bool *first)
{
	if (!*first) sb_putc(sb, ',');
	*first = false;
}

/* who points at an ext VLAN set */
enum { BY_GEM_US, BY_GEM_DS, BY_LAN_IN, BY_LAN_EG, BY_LAN_EG2, BY_LAN_MC_IN, BY_LAN_MC_EG, BY_N };
static const char *const BY_NAME[BY_N] = { "gem_us", "gem_ds", "lan_ingress", "lan_egress", "lan_egress2", "lan_mc_ingress",
					   "lan_mc_egress" };
#define VH_MAX_REFS 512u

struct walk {
	struct { u8 by; u8 ev; u16 who; u8 mode; } ref[VH_MAX_REFS];
	u32 nref;
	bool ev_used[VH_EXT_VLANS];
	bool tf_used[VH_FILTERS];
};

static void add_ref(struct walk *W, u32 by, u32 ev, u32 who, u32 mode)
{
	if (ev >= VH_EXT_VLANS) return;
	W->ev_used[ev] = true;
	if (W->nref < VH_MAX_REFS) {
		W->ref[W->nref].by = (u8)by;
		W->ref[W->nref].ev = (u8)ev;
		W->ref[W->nref].who = (u16)who;
		W->ref[W->nref].mode = (u8)mode;
		W->nref++;
	}
}

static void put_ev(strbuf *sb, const char *key, bool en, u32 idx, bool with_mode, u32 mode)
{
	if (!en) {
		sb_printf(sb, ",\"%s\":null", key);
		return;
	}
	sb_printf(sb, ",\"%s\":{\"index\":%u", key, idx);
	if (with_mode) sb_printf(sb, ",\"mode\":%u", mode);
	sb_putc(sb, '}');
}

static void gem_one(struct qh_io *io, strbuf *sb, struct walk *W, u32 id, bool *first)
{
	static const char *const nm[] = { "gem_port_id", "gem_port_index", "gem_port_is_omci", "gem_port_is_mc", "data_direction" };
	u32 v[5], us[2], ds[4];
	int gu, gd;
	if (get(io, "gpegpg", id) != 1) return;
	for (u32 i = 0; i < 5; i++)
		if (!qh_field(io->reply, nm[i], &v[i])) {
			qh_note(io, "parse", "gpegpg");
			return;
		}
	if (v[0] != id) return;
	gu = v[1] < VH_GPIX ? row(io, VH_TBL_US_GEM, v[1], us) : 0;
	gd = v[1] < VH_GPIX ? row(io, VH_TBL_DS_GEM, v[1], ds) : 0;
	sep(sb, first);
	sb_printf(sb, "{\"id\":%u,\"idx\":%u,\"is_omci\":%u,\"is_mc\":%u,\"direction\":%u", v[0], v[1], v[2], v[3], v[4]);
	/* US row: w1[31] valid; ext VLAN enable w0[15], index w0[14:8], egress mode w0[21:20], incremental w0[19] */
	if (!gu || !(us[1] >> 31)) {
		sb_printf(sb, ",\"us\":null");
	} else {
		bool en = B(us[0], 15);
		sb_printf(sb, ",\"us\":{\"incremental\":%u", B(us[0], 19));
		put_ev(sb, "ext_vlan", en, F(us[0], 8, 7), true, F(us[0], 20, 2));
		sb_putc(sb, '}');
		if (en) add_ref(W, BY_GEM_US, F(us[0], 8, 7), id, F(us[0], 20, 2));
	}
	/* DS row: w3[31] valid; ext VLAN enable w2[20], index w2[19:13], ingress mode w2[11:10]; LAN port w3[19:17],
	 * bridge ports index0..max (w0/w1 7-bit, max w3[14:12]) */
	if (!gd || !(ds[3] >> 31)) {
		sb_printf(sb, ",\"ds\":null");
	} else {
		bool en = B(ds[2], 20);
		u32 nb = F(ds[3], 12, 3) + 1u;
		sb_printf(sb, ",\"ds\":{\"lan_port\":%u,\"bridge_ports\":[", F(ds[3], 17, 3));
		for (u32 k = 0; k < nb; k++) sb_printf(sb, "%s%u", k ? "," : "", F(ds[k >> 2], 8 * (k & 3), 7));
		sb_putc(sb, ']');
		put_ev(sb, "ext_vlan", en, F(ds[2], 13, 7), true, F(ds[2], 10, 2));
		sb_putc(sb, '}');
		if (en) add_ref(W, BY_GEM_DS, F(ds[2], 13, 7), id, F(ds[2], 10, 2));
	}
	sb_putc(sb, '}');
}

static void w_gems(struct qh_io *io, strbuf *sb, struct walk *W, const struct qh_opts *o)
{
	bool first = true;
	sb_puts(sb, "\"gem_ports\":[");
	if (o->n_gem_ids) {
		for (u32 k = 0; k < o->n_gem_ids; k++)
			if (o->gem_ids[k] < VH_GEM_IDS) gem_one(io, sb, W, o->gem_ids[k], &first);
	} else {
		u32 end = o->gem_id_end > VH_GEM_IDS ? VH_GEM_IDS : o->gem_id_end;
		for (u32 id = 0; id < end && !io->dead; id++) gem_one(io, sb, W, id, &first);
	}
	sb_putc(sb, ']');
}

static void w_lans(struct qh_io *io, strbuf *sb, struct walk *W)
{
	bool first = true;
	sb_puts(sb, ",\"lan_ports\":[");
	for (u32 l = 0; l < VH_LAN_PORTS && !io->dead; l++) {
		u32 d[8];
		if (!row(io, VH_TBL_LAN_PORT, l, d) || !(d[0] >> 31)) continue;
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u,\"incremental\":%u", l, B(d[3], 20));
		put_ev(sb, "ingress", B(d[3], 7), F(d[3], 0, 7), true, F(d[3], 18, 2));
		put_ev(sb, "egress", B(d[3], 15), F(d[3], 8, 7), true, F(d[3], 16, 2));
		put_ev(sb, "egress2", B(d[5], 7), F(d[5], 0, 7), true, F(d[5], 8, 2));
		put_ev(sb, "mc_ingress", B(d[3], 31), F(d[2], 6, 7), false, 0);
		put_ev(sb, "mc_egress", B(d[4], 27), F(d[2], 19, 7), false, 0);
		sb_printf(sb, ",\"interworking\":{\"option\":%u,\"bridge_port\":%u,\"base_queue\":%u}", B(d[4], 7), F(d[4], 0, 7),
			     F(d[4], 8, 8));
		sb_putc(sb, '}');
		if (B(d[3], 7)) add_ref(W, BY_LAN_IN, F(d[3], 0, 7), l, F(d[3], 18, 2));
		if (B(d[3], 15)) add_ref(W, BY_LAN_EG, F(d[3], 8, 7), l, F(d[3], 16, 2));
		if (B(d[5], 7)) add_ref(W, BY_LAN_EG2, F(d[5], 0, 7), l, F(d[5], 8, 2));
		if (B(d[3], 31)) add_ref(W, BY_LAN_MC_IN, F(d[2], 6, 7), l, 0);
		if (B(d[4], 27)) add_ref(W, BY_LAN_MC_EG, F(d[2], 19, 7), l, 0);
	}
	sb_putc(sb, ']');
}

static void w_bridge_ports(struct qh_io *io, strbuf *sb, struct walk *W)
{
	bool first = true;
	sb_puts(sb, ",\"bridge_ports\":[");
	for (u32 b = 0; b < VH_BRIDGE_PORTS && !io->dead; b++) {
		u32 d[4];
		if (!row(io, VH_TBL_BRIDGE_PORT, b, d) || !(d[0] >> 31)) continue;
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u,\"bridge\":%u,\"tp_type\":%u,\"tp\":%u,\"state\":%u,", b, F(d[3], 16, 3), F(d[0], 8, 2),
			     F(d[0], 0, 8), F(d[3], 19, 2));
		put_u_or_null(sb, "ingress_filter", B(d[3], 1), F(d[2], 16, 7));
		sb_putc(sb, ',');
		put_u_or_null(sb, "egress_filter", B(d[3], 6), F(d[1], 0, 7));
		sb_printf(sb, ",\"ingress_untagged_drop\":%u,\"egress_untagged_drop\":%u}", B(d[3], 2), B(d[3], 7));
		if (B(d[3], 1)) W->tf_used[F(d[2], 16, 7)] = true;
		if (B(d[3], 6)) W->tf_used[F(d[1], 0, 7)] = true;
	}
	sb_putc(sb, ']');
}

/* the TCI list of a `gpevtfg` reply: vlan="<n × %u >" */
static bool tci_list(const char *reply, u32 *tci, u32 cap, u32 *n)
{
	const char *p = strstr(reply, " vlan=\"");
	*n = 0;
	if (!p) return false;
	p += 7;
	while (*p && *p != '"') {
		const char *e;
		u32 v;
		if (parse_u32(p, &e, 10, &v) || e == p || *e != ' ' || v > 0xffff || *n >= cap) return false;
		tci[(*n)++] = v;
		p = e + 1;
	}
	return *p == '"';
}

/* tagging filters: gpevtfg + the raw row for its w0[16] (named only by our header) */
static void w_filters(struct qh_io *io, strbuf *sb, const struct walk *W)
{
	static const char *const nm[] = { "index", "vlan_count", "vlan_mask", "pass_on_match_enable", "tagged_drop_enable",
					  "tagged_pass_enable" };
	bool first = true;
	sb_puts(sb, ",\"tagging_filters\":[");
	for (u32 k = 0; k < VH_FILTERS && !io->dead; k++) {
		u32 v[6], tci[VH_MAX_TCIS], n = 0, raw[2];
		bool ok = true, got_raw;
		const char *inv, *tagged;
		if (!W->tf_used[k]) continue;
		if (get(io, "gpevtfg", k) != 1) continue;
		for (u32 i = 0; i < 6 && ok; i++) ok = qh_field(io->reply, nm[i], &v[i]);
		if (!ok || !tci_list(io->reply, tci, VH_MAX_TCIS, &n) || n != v[1] || v[0] != k) {
			qh_note(io, "parse", "gpevtfg");
			continue;
		}
		got_raw = row(io, 17, k, raw) == 1;
		/* G.988 9.3.11 vocabulary (model.uc FWD84), INFERENCE from the field names */
		inv = v[2] == 0x0fff ? "vid" : v[2] == 0xe000 ? "prio" : (v[2] == 0xefff || v[2] == 0xffff) ? "tci" : v[2] ? "mask" : NULL;
		tagged = v[4] ? "drop" : v[5] ? "pass" : v[3] ? "positive" : "negative";
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u,\"tci_mask\":%u,\"pass_on_match\":%u,\"tagged_drop\":%u,\"tagged_pass\":%u,", k, v[2],
			     v[3], v[4], v[5]);
		put_str_or_null(sb, "investigate", inv);
		sb_printf(sb, ",\"tagged\":\"%s\",", tagged);
		put_u_or_null(sb, "untagged_drop_bit", got_raw, got_raw ? B(raw[0], 16) : 0);
		sb_puts(sb, ",\"tcis\":[");
		for (u32 i = 0; i < n; i++) sb_printf(sb, "%s%u", i ? "," : "", tci[i]);
		sb_puts(sb, "],\"vids\":[");
		for (u32 i = 0; i < n; i++) sb_printf(sb, "%s%u", i ? "," : "", tci[i] & 0xfffu);
		sb_puts(sb, "]}");
	}
	sb_putc(sb, ']');
}

/* ext VLAN sets: the row, then rule + treatment rows from the pointer until the end bit (≤ 64) */
static void w_ext_vlans(struct qh_io *io, strbuf *sb, const struct walk *W)
{
	bool first = true;
	sb_puts(sb, ",\"ext_vlans\":[");
	for (u32 i = 0; i < VH_EXT_VLANS && !io->dead; i++) {
		u32 e[2], ptr, k, nr = 0, rows = 0;
		bool end_seen = false, firstr = true, firstu = true;
		if (!W->ev_used[i]) continue;
		if (!row(io, VH_TBL_EXT_VLAN, i, e)) continue;
		sep(sb, &first);
		ptr = F(e[1], 16, 14);
		sb_printf(sb, "{\"idx\":%u,\"valid\":%u,\"input_tpid\":%u,\"output_tpid\":%u,\"rule_ptr\":%u,\"dscp_ptr\":%u,"
			     "\"used_by\":[", i, e[1] >> 31, F(e[0], 0, 16), F(e[0], 16, 16), ptr, F(e[1], 0, 3));
		for (u32 r = 0; r < W->nref; r++) {
			if (W->ref[r].ev != i) continue;
			if (!firstu) sb_putc(sb, ',');
			firstu = false;
			if (W->ref[r].by <= BY_GEM_DS)
				sb_printf(sb, "{\"by\":\"%s\",\"gem\":%u,\"lan_port\":null,\"mode\":%u}", BY_NAME[W->ref[r].by],
					     W->ref[r].who, W->ref[r].mode);
			else
				sb_printf(sb, "{\"by\":\"%s\",\"gem\":null,\"lan_port\":%u,\"mode\":%u}", BY_NAME[W->ref[r].by],
					     W->ref[r].who, W->ref[r].mode);
		}
		sb_puts(sb, "],\"rules\":[");
		for (k = 0; (e[1] >> 31) && k < VH_MAX_VLANS && ptr + k < VH_RULE_ROWS && !io->dead; k++) {
			u32 r[2], t[2];
			rows++;
			if (!row(io, VH_TBL_RULE, ptr + k, r)) break;
			if (r[1] >> 31) {                                   /* a valid rule: its treatment shares the row */
				if (!row(io, VH_TBL_TREAT, ptr + k, t)) break;
				if (!firstr) sb_putc(sb, ',');
				firstr = false;
				vh_rule_json(sb, ptr + k, r, t);
				nr++;
			}
			if (B(r[1], 30)) {
				end_seen = true;
				break;
			}
		}
		sb_printf(sb, "],\"rule_count\":%u,\"rows_read\":%u,\"end_seen\":%s}", nr, rows, end_seen ? "true" : "false");
	}
	sb_putc(sb, ']');
}

void vh_collect(struct qh_io *io, strbuf *sb, const struct qh_opts *o)
{
	static struct walk W;
	u64 t0 = io->now_ms ? io->now_ms() : 0;
	memset(&W, 0, sizeof W);
	io->calls = io->nerr = 0;
	io->dead = false;
	sb_putc(sb, '{');
	w_gems(io, sb, &W, o);
	w_lans(io, sb, &W);
	w_bridge_ports(io, sb, &W);
	w_filters(io, sb, &W);          /* after the bridge ports: the filters they reference */
	w_ext_vlans(io, sb, &W);        /* after the GEM and LAN rows: the sets they reference */
	sb_printf(sb, ",\"calls\":%u,\"errors\":[", io->calls);
	for (u32 i = 0; i < io->nerr; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, io->err[i]);
	}
	sb_printf(sb, "],\"cost_ms\":%u}", (u32)((io->now_ms ? io->now_ms() : 0) - t0));
}
