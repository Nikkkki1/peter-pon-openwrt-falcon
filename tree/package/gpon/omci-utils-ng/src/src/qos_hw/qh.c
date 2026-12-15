/* SPDX-License-Identifier: GPL-2.0-only */
#include "qh.h"
#include "omng_status.h"
#include "ngd_live.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

const struct qh_verb qh_verbs[] = {
	{ "gpe_tcont_get", "NONE" },     /* gtc 0x158+4i, octrlg: 0 writes */
	{ "gpegpg", "IND" },             /* gpe_gem_port_get: GTC RXPID_ADDR 0x054 */
	{ "gpeeqcg", "IND" },            /* gpe_egress_queue_cfg_get: QMTC 0x270, SBIT 0x410 */
	{ "gpeeqg", "IND" },             /* gpe_egress_queue_get: QMTC 0x270 */
	{ "gpescg", "IND" },             /* gpe_scheduler_cfg_get: SBIT 0x410, SBOT 0x430 */
	{ "gpe_scheduler_get", "IND" },  /* SBIT 0x410, SBOT 0x430 */
	{ "gpetbscg", "IND" },           /* gpe_token_bucket_shaper_cfg_get: TBST 0x550 */
	{ "gpetbsg", "IND" },            /* gpe_token_bucket_shaper_get: TBST 0x550 */
	{ "gpemcg", "IND" },             /* gpe_meter_cfg_get: TBM 0x750 */
	{ "gpeepcg", "IND" },            /* gpe_egress_port_cfg_get: EPMT 0x340 */
	{ "gpetr", "COP" },              /* gpe_table_entry_read: cop_read, LINKC1 READ — ONLY through qh_cmd_tr (25/33, row < 256) */
	{ "gpetcg", "IND" },
};
const u32 qh_verbs_n = ARRAY_LEN(qh_verbs);

bool qh_verb_ok(const char *verb)
{
	for (u32 i = 0; i < qh_verbs_n; i++)
		if (str_eq(verb, qh_verbs[i].verb)) return true;
	return false;
}

int qh_cmd(char *buf, u32 cap, const char *verb, u32 arg)
{
	strbuf sb;
	if (!verb || !qh_verb_ok(verb)) return -1;          /* ⛔ the list above, and nothing else */
	if (ngd_live_verb_forbidden(verb)) return -1;       /* ⛔ and never a verb of the live sampler's never-list */
	if (str_eq(verb, "gpetr")) return -1;             /* ⛔ two arguments, bounded: qh_cmd_tr only */
	if (str_eq(verb, "gpetcg")) return -1;            /* two arguments, the first fixed: qh_cmd_qd only */
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "%s %u", verb, arg);
	return sb_ok(&sb) ? (int)sb.len : -1;
}

int qh_cmd_tr(char *buf, u32 cap, u32 table, u32 row)
{
	strbuf sb;
	if ((table != QH_TBL_US_GEM && table != QH_TBL_DS_GEM) || row >= QH_GPIX) return -1;
	if (!qh_verb_ok("gpetr") || ngd_live_verb_forbidden("gpetr")) return -1;
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "gpetr %u %u", table, row);
	return sb_ok(&sb) ? (int)sb.len : -1;
}

int qh_cmd_qd(char *buf, u32 cap, u32 queue)
{
	strbuf sb;
	if (queue >= QH_QUEUES || !qh_verb_ok("gpetcg") || ngd_live_verb_forbidden("gpetcg")) return -1;
	sb_init(&sb, buf, cap);
	sb_printf(&sb, "gpetcg 0 %u", queue);                /* counter type 0: an egress queue */
	return sb_ok(&sb) ? (int)sb.len : -1;
}

/* ============================================================================================ reply parsing */
static bool is_ws(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

static const char *value_at(const char *reply, const char *field)
{
	u32 fl = (u32)strlen(field);
	if (!fl) return NULL;
	for (const char *p = reply; (p = strstr(p, field)) != NULL; p += fl) {
		if (p != reply && !is_ws(p[-1])) continue;   /* "sbin_enable=" is not "enable=" */
		if (p[fl] == '=') return p + fl + 1;
	}
	return NULL;
}

bool qh_field(const char *reply, const char *field, u32 *v)
{
	const char *q = value_at(reply, field);
	u64 x = 0;
	u32 base = 10, n = 0;
	if (!q) return false;
	if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) { base = 16; q += 2; }
	for (;; q++, n++) {
		u32 d;
		if (*q >= '0' && *q <= '9') d = (u32)(*q - '0');
		else if (base == 16 && *q >= 'a' && *q <= 'f') d = (u32)(*q - 'a' + 10);
		else if (base == 16 && *q >= 'A' && *q <= 'F') d = (u32)(*q - 'A' + 10);
		else break;
		x = x * base + d;
		if (x > 0xffffffffull) return false;
	}
	if (!n || (*q && !is_ws(*q))) return false;         /* the first `field=` decides: no guessing past it */
	*v = (u32)x;
	return true;
}

bool qh_errorcode(const char *reply, s32 *v)
{
	const char *q = value_at(reply, "errorcode");
	s64 x = 0;
	bool neg = false;
	u32 n = 0;
	if (!q) return false;
	if (*q == '-') { neg = true; q++; }
	for (; *q >= '0' && *q <= '9'; q++, n++) {
		x = x * 10 + (*q - '0');
		if (x > 0x80000000ll) return false;
	}
	if (!n || (*q && !is_ws(*q)) || (!neg && x > 0x7fffffffll)) return false;
	*v = (s32)(neg ? -x : x);
	return true;
}

bool qh_words(const char *reply, u32 *w, u32 n)
{
	const char *q = value_at(reply, "data");
	if (!q || !n) return false;
	for (u32 k = 0; k < n; k++) {
		u32 x = 0;
		for (u32 d = 0; d < 8; d++, q++) {
			int h = hex_digit(*q);
			if (h < 0) return false;
			x = (x << 4) | (u32)h;
		}
		if (*q != ' ') return false;                 /* the driver's "%08x " */
		q++;
		w[k] = x;
	}
	for (; *q; q++)
		if (!is_ws(*q)) return false;               /* exactly n words: a wider row is not this table */
	return true;
}

bool qh_list(const char *reply, const char *field, u32 *v, u32 n)
{
	const char *q = value_at(reply, field);
	if (!q || *q++ != '"') return false;
	for (u32 k = 0; k < n; k++) {
		u64 x = 0;
		u32 d = 0;
		if (k && *q++ != ' ') return false;          /* the driver's "%u %u %u %u" */
		for (; *q >= '0' && *q <= '9'; q++, d++) {
			x = x * 10u + (u32)(*q - '0');
			if (x > 0xffffffffull) return false;
		}
		if (!d) return false;
		v[k] = (u32)x;
	}
	return *q == '"';                                    /* exactly n numbers */
}

/* ============================================================================================ the walk */
void qh_note(struct qh_io *io, const char *kind, const char *verb)
{
	char e[40];
	snprintf(e, sizeof e, "%s:%s", kind, verb);
	for (u32 i = 0; i < io->nerr; i++)
		if (str_eq(io->err[i], e)) return;
	if (io->nerr < QH_MAX_ERRORS) strlcpy(io->err[io->nerr++], e, sizeof io->err[0]);
}

/* One exchange. 1 = answered errorcode 0 (the reply is in io->reply), 0 = answered with another code (or refused by the
 * driver: -EIO), -1 = transport failed / no errorcode in the reply (each noted in errors). */
int qh_xchg(struct qh_io *io, const char *cmd, const char *verb)
{
	long r;
	s32 code;
	io->calls++;
	io->reply[0] = 0;
	r = io->call(io->ctx, cmd, io->reply, io->cap);
	if (r == -EIO) return 0;
	if (r < 0) {
		io->dead = true;                                  /* the device went away: stop, say so */
		qh_note(io, "transport", verb);
		return -1;
	}
	io->reply[io->cap - 1] = 0;
	if (!qh_errorcode(io->reply, &code)) {
		qh_note(io, "parse", verb);
		return -1;
	}
	return code == 0 ? 1 : 0;
}

/* One getter of qh_verbs[] (one integer argument): xchg's answer, or -1 = not asked (dead transport, refused — noted). */
static int get(struct qh_io *io, const char *verb, u32 arg)
{
	char cmd[48];
	if (io->dead) return -1;
	if (qh_cmd(cmd, sizeof cmd, verb, arg) < 0) {
		qh_note(io, "refused", verb ? verb : "?");
		return -1;
	}
	return qh_xchg(io, cmd, verb);
}

/* One queue's discard counters (`gpetcg 0 <q>`): xchg's answer, or -1 = not asked (dead transport, a queue out of range). */
static int get_qd(struct qh_io *io, u32 queue)
{
	char cmd[48];
	if (io->dead) return -1;
	if (qh_cmd_qd(cmd, sizeof cmd, queue) < 0) {
		qh_note(io, "refused", "gpetcg");
		return -1;
	}
	return qh_xchg(io, cmd, "gpetcg");
}

/* One GEM port table row (`gpetr <table> <row>`): xchg's answer, or -1 = not asked (dead transport, a row out of range). */
static int get_tr(struct qh_io *io, u32 table, u32 row)
{
	char cmd[48];
	if (io->dead) return -1;
	if (qh_cmd_tr(cmd, sizeof cmd, table, row) < 0) {
		qh_note(io, "refused", "gpetr");
		return -1;
	}
	return qh_xchg(io, cmd, "gpetr");
}

/* the fields of the current reply, all or nothing (a missing one = a parse error for that verb, the object is skipped) */
static bool fields(struct qh_io *io, const char *verb, const char *const *names, u32 *v, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (!qh_field(io->reply, names[i], &v[i])) {
			qh_note(io, "parse", verb);
			return false;
		}
	return true;
}

static void sep(strbuf *sb, bool *first)
{
	if (!*first) sb_putc(sb, ',');
	*first = false;
}

static void put_port(strbuf *sb, const char *key, u32 epn)
{
	if (epn >= QH_EPORTS) sb_printf(sb, ",\"%s\":null", key);
	else sb_printf(sb, ",\"%s\":%u", key, epn);
}

static void put_opt(strbuf *sb, const char *key, bool on, u32 v)
{
	if (on) sb_printf(sb, ",\"%s\":%u", key, v);
	else sb_printf(sb, ",\"%s\":null", key);
}

/* what a later section resolves against */
struct walk {
	bool tc_valid[QH_TCONTS];
	u32 tc_reg[QH_TCONTS], tc_pre[QH_TCONTS];
	bool s_kept[QH_SCHEDULERS];
	u32 s_use_tcont[QH_SCHEDULERS], s_port[QH_SCHEDULERS], s_conn[QH_SCHEDULERS];
	s16 shaper_at[QH_SBINS];                     /* scheduler input -> the enabled shaper on it, -1 none */
	bool q_kept[QH_QUEUES];
	u32 q_epn[QH_QUEUES];
	s16 q_tcont[QH_QUEUES];
	u8 q_dir[QH_QUEUES];                         /* NGD_QD_* */
	bool q_drop_ok[QH_QUEUES];
	u32 q_drop[QH_QUEUES][4];                    /* the discards per colour: unassigned, green, yellow, red */
	u8 epn_used[QH_EPORTS];
};

static void w_tconts(struct qh_io *io, strbuf *sb, struct walk *W)
{
	static const char *const nm[] = { "tcont_idx", "alloc_id", "reg_egress_port", "pre_egress_port" };
	bool first = true;
	sb_puts(sb, "\"tconts\":[");
	for (u32 i = 0; i < QH_TCONTS; i++) {
		u32 v[4];
		if (get(io, "gpe_tcont_get", i) != 1 || !fields(io, "gpe_tcont_get", nm, v, 4) || v[0] != i) continue;
		if (v[1] == QH_ALLOC_NONE) continue;
		W->tc_valid[i] = true;
		W->tc_reg[i] = v[2];
		W->tc_pre[i] = v[3];
		if (v[2] < QH_EPORTS) W->epn_used[v[2]] = 1;
		if (v[3] < QH_EPORTS) W->epn_used[v[3]] = 1;
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u,\"alloc_id\":%u", i, v[1]);
		put_port(sb, "egress_port", v[2]);
		put_port(sb, "preempt_port", v[3]);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

static void w_schedulers(struct qh_io *io, strbuf *sb, struct walk *W)
{
	static const char *const cf[] = { "index", "output_enable", "weight" };
	static const char *const nm[] = { "index", "use_tcont", "level", "scheduler_id", "port_idx", "connected_scheduler_index",
					  "use_regular", "scheduler_policy", "priority_weight" };
	bool first = true;
	sb_puts(sb, ",\"schedulers\":[");
	for (u32 s = 0; s < QH_SCHEDULERS && !io->dead; s++) {
		u32 c[3], v[9];
		if (get(io, "gpescg", s) != 1 || !fields(io, "gpescg", cf, c, 3) || c[0] != s || c[1] != 1) continue;
		if (get(io, "gpe_scheduler_get", s) != 1 || !fields(io, "gpe_scheduler_get", nm, v, 9) || v[0] != s) continue;
		W->s_kept[s] = true;
		W->s_use_tcont[s] = v[1];
		W->s_port[s] = v[4];
		W->s_conn[s] = v[5];
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u,\"weight\":%u,\"level\":%u,\"use_tcont\":%u,\"scheduler_id\":%u,\"port_idx\":%u,"
			     "\"connected\":%u,\"use_regular\":%u,\"policy\":%u,\"priority_weight\":%u}", s, c[2], v[2], v[1], v[3],
			     v[4], v[5], v[6], v[7], v[8]);
	}
	sb_putc(sb, ']');
}

static void w_shapers(struct qh_io *io, strbuf *sb, struct walk *W)
{
	static const char *const cf[] = { "index", "enable", "mode", "cir", "pir", "cbs", "pbs" };
	static const char *const ln[] = { "index", "tbs_scheduler_block_input" };
	bool first = true;
	sb_puts(sb, ",\"shapers\":[");
	for (u32 i = 0; i < QH_SHAPERS && !io->dead; i++) {
		u32 v[7], l[2];
		if (get(io, "gpetbscg", i) != 1 || !fields(io, "gpetbscg", cf, v, 7) || v[0] != i || v[1] != 1) continue;
		if (get(io, "gpetbsg", i) != 1 || !fields(io, "gpetbsg", ln, l, 2) || l[0] != i) continue;
		if (l[1] < QH_SBINS && W->shaper_at[l[1]] < 0) W->shaper_at[l[1]] = (s16)i;
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u,\"mode\":%u,\"cir\":%u,\"pir\":%u,\"cbs\":%u,\"pbs\":%u,\"sbin\":%u,\"scheduler\":%u,"
			     "\"input\":%u}", i, v[2], v[3], v[4], v[5], v[6], l[1], l[1] >> 3, l[1] & 7u);
	}
	sb_putc(sb, ']');
}

/* A queue's scheduler path: its own scheduler, then each scheduler the previous one feeds (gpe_scheduler_get: not a T-CONT /
 * port end, connected_scheduler_index < 128, port_idx 255), up to QH_PATH_MAX, never a scheduler twice. A scheduler that is not
 * kept (output disabled, or its getter failed) ends the path after it is listed. */
static void put_path(strbuf *sb, const struct walk *W, u32 sbin)
{
	u32 path[QH_PATH_MAX], n = 0, s = sbin >> 3;
	sb_puts(sb, ",\"path\":[");
	while (s < QH_SCHEDULERS && n < QH_PATH_MAX) {
		bool seen = false;
		for (u32 k = 0; k < n; k++) seen |= path[k] == s;
		if (seen) break;
		if (n) sb_putc(sb, ',');
		sb_printf(sb, "%u", s);
		path[n++] = s;
		/* (an unkept scheduler's zeroed port_idx would end the path too: the kept test states it explicitly) */
		if (!W->s_kept[s] || W->s_use_tcont[s] || W->s_port[s] != QH_SCHED_NONE) break;
		s = W->s_conn[s];
	}
	sb_putc(sb, ']');
}

/* a queue's ,"dir":…,"dropped":{…}|null */
static void put_qdrop(strbuf *sb, const struct walk *W, u32 q)
{
	sb_printf(sb, ",\"dir\":%s", W->q_dir[q] == NGD_QD_UP ? "\"up\"" : W->q_dir[q] == NGD_QD_DOWN ? "\"down\"" : "null");
	if (W->q_drop_ok[q])
		sb_printf(sb, ",\"dropped\":{\"unassigned\":%u,\"green\":%u,\"yellow\":%u,\"red\":%u}", W->q_drop[q][0],
			     W->q_drop[q][1], W->q_drop[q][2], W->q_drop[q][3]);
	else
		sb_puts(sb, ",\"dropped\":null");
}

static void w_queues(struct qh_io *io, strbuf *sb, struct walk *W)
{
	static const char *const nm[] = { "index", "enable", "sbin_enable", "weight", "wred_enable", "avg_weight",
					  "drop_threshold_unassigned", "reservation_threshold", "drop_threshold_red",
					  "drop_threshold_green_max", "drop_threshold_green_min", "drop_threshold_yellow_max",
					  "drop_threshold_yellow_min", "drop_probability_green", "drop_probability_yellow",
					  "coloring_mode" };
	static const char *const tp[] = { "index", "egress_port_number", "scheduler_input" };
	bool first = true;
	sb_puts(sb, ",\"queues\":[");
	for (u32 q = 0; q < QH_QUEUES && !io->dead; q++) {
		u32 v[16], t[3];
		s32 tc = -1;
		if (get(io, "gpeeqcg", q) != 1 || !fields(io, "gpeeqcg", nm, v, 16) || v[0] != q || v[1] != 1) continue;
		if (get(io, "gpeeqg", q) != 1 || !fields(io, "gpeeqg", tp, t, 3) || t[0] != q) continue;
		if (t[1] < QH_EPORTS) W->epn_used[t[1]] = 1;
		for (u32 i = 0; i < QH_TCONTS && tc < 0; i++)
			if (W->tc_valid[i] && (W->tc_reg[i] == t[1] || W->tc_pre[i] == t[1])) tc = (s32)i;
		W->q_kept[q] = true;
		W->q_epn[q] = t[1];
		W->q_tcont[q] = (s16)tc;
		W->q_dir[q] = ngd_qd_dir(tc >= 0, t[1]);
		{
			static const char *const cn[] = { "cnt_type", "index" };
			u32 c[2];
			W->q_drop_ok[q] = get_qd(io, q) == 1 && fields(io, "gpetcg", cn, c, 2) && c[0] == 0 && c[1] == q;
			if (W->q_drop_ok[q] && !qh_list(io->reply, "dropped_frames", W->q_drop[q], 4)) {
				qh_note(io, "parse", "gpetcg");
				W->q_drop_ok[q] = false;
			}
		}
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u", q);
		put_port(sb, "egress_port", t[1]);
		sb_printf(sb, ",\"sbin\":%u,\"scheduler\":%u,\"input\":%u", t[2], t[2] >> 3, t[2] & 7u);
		if (tc < 0) sb_puts(sb, ",\"tcont\":null");
		else sb_printf(sb, ",\"tcont\":%d", (int)tc);
		sb_printf(sb, ",\"weight\":%u,\"mode\":%u,\"sbin_enable\":%u,\"wred\":%u,\"avg_weight\":%u,\"size\":%u,"
			     "\"reservation\":%u,\"thr_red\":%u,\"thr_green_max\":%u,\"thr_green_min\":%u,\"thr_yellow_max\":%u,"
			     "\"thr_yellow_min\":%u,\"p_green\":%u,\"p_yellow\":%u", v[3], v[15], v[2], v[4], v[5], v[6], v[7], v[8],
			     v[9], v[10], v[11], v[12], v[13], v[14]);
		put_path(sb, W, t[2]);
		put_opt(sb, "shaper", t[2] < QH_SBINS && W->shaper_at[t[2]] >= 0, t[2] < QH_SBINS ? (u32)W->shaper_at[t[2]] : 0);
		put_qdrop(sb, W, q);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

static void w_meters(struct qh_io *io, strbuf *sb)
{
	static const char *const nm[] = { "index", "cir", "pir", "cbs", "pbs", "color_aware", "mode" };
	bool first = true;
	sb_puts(sb, ",\"meters\":[");
	for (u32 m = 0; m < QH_METERS && !io->dead; m += 2) {
		u32 v[7];
		if (get(io, "gpemcg", m) != 1 || !fields(io, "gpemcg", nm, v, 7) || v[0] != m) continue;
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u,\"cir\":%u,\"pir\":%u,\"cbs\":%u,\"pbs\":%u,\"color_aware\":%u,\"mode\":%u}", m, v[1], v[2],
			     v[3], v[4], v[5], v[6]);
	}
	sb_putc(sb, ']');
}

/* one GEM port table row in DATA order (d[0] = the formatter's w0): 1 = read, 0 = not read (refused, errorcode, dead), and
 * then `<key>_valid` is null; a reply whose words do not parse is noted parse:gpetr */
static int tbl_row(struct qh_io *io, u32 table, u32 gpix, u32 *d, u32 n)
{
	u32 p[4];
	if (gpix >= QH_GPIX) {
		qh_note(io, "range", "gpetr");
		return 0;
	}
	if (get_tr(io, table, gpix) != 1) return 0;
	if (!qh_words(io->reply, p, n)) {
		qh_note(io, "parse", "gpetr");
		return 0;
	}
	for (u32 k = 0; k < n; k++) d[k] = p[n - 1 - k];
	return 1;
}

static void put_us(strbuf *sb, const struct walk *W, int got, const u32 *d)
{
	u32 q = d[0] & 0xffu;
	if (!got) {
		sb_puts(sb, ",\"us_valid\":null,\"us\":null");
		return;
	}
	sb_printf(sb, ",\"us_valid\":%u", d[1] >> 31);
	if (!(d[1] >> 31)) {
		sb_puts(sb, ",\"us\":null");
		return;
	}
	sb_printf(sb, ",\"us\":{\"queue\":%u", q);
	put_port(sb, "egress_port", W->q_kept[q] ? W->q_epn[q] : QH_EPORTS);
	put_opt(sb, "tcont", W->q_kept[q] && W->q_tcont[q] >= 0, W->q_kept[q] ? (u32)W->q_tcont[q] : 0);
	put_opt(sb, "meter", d[0] >> 31, d[1] & 0x1ffu);
	sb_printf(sb, ",\"queue_marking\":%u,\"color_marking\":%u,\"exception_profile\":%u", (d[0] >> 22) & 7u, (d[0] >> 16) & 7u,
		     (d[0] >> 28) & 7u);
	put_opt(sb, "ext_vlan", (d[0] >> 15) & 1u, (d[0] >> 8) & 0x7fu);
	sb_putc(sb, '}');
}

static void put_ds(strbuf *sb, int got, const u32 *d)
{
	u32 nb;
	if (!got) {
		sb_puts(sb, ",\"ds_valid\":null,\"ds\":null");
		return;
	}
	sb_printf(sb, ",\"ds_valid\":%u", d[3] >> 31);
	if (!(d[3] >> 31)) {
		sb_puts(sb, ",\"ds\":null");
		return;
	}
	nb = ((d[3] >> 12) & 7u) + 1;                              /* max bridge index + 1 entries */
	sb_puts(sb, ",\"ds\":{\"bridge_ports\":[");
	for (u32 k = 0; k < nb; k++) sb_printf(sb, "%s%u", k ? "," : "", (d[k >> 2] >> (8 * (k & 3))) & 0x7fu);
	sb_printf(sb, "],\"loop\":%u,\"lan_port\":%u,\"queue_select\":%u,\"queue_offset\":%u,\"mc\":%u,\"interworking\":%u",
		     (d[3] >> 28) & 1u, (d[3] >> 17) & 7u, (d[3] >> 21) & 1u, (d[3] >> 3) & 7u, (d[3] >> 20) & 1u, d[3] & 7u);
	put_opt(sb, "meter", (d[2] >> 9) & 1u, d[2] & 0x1ffu);
	sb_printf(sb, ",\"color_marking\":%u,\"exception_profile\":%u", (d[2] >> 26) & 7u, (d[2] >> 21) & 7u);
	put_opt(sb, "ext_vlan", (d[2] >> 20) & 1u, (d[2] >> 13) & 0x7fu);
	sb_putc(sb, '}');
}

static void gem_one(struct qh_io *io, strbuf *sb, const struct walk *W, u32 id, bool *first)
{
	static const char *const nm[] = { "gem_port_id", "gem_port_index", "gem_port_is_omci", "gem_port_is_mc", "data_direction",
					  "gem_port_enable", "encryption_enable" };
	u32 v[7], us[2], ds[4];
	int gu, gd;
	if (get(io, "gpegpg", id) != 1 || !fields(io, "gpegpg", nm, v, 7) || v[0] != id) return;
	gu = tbl_row(io, QH_TBL_US_GEM, v[1], us, 2);
	gd = tbl_row(io, QH_TBL_DS_GEM, v[1], ds, 4);
	sep(sb, first);
	sb_printf(sb, "{\"id\":%u,\"idx\":%u,\"is_omci\":%u,\"is_mc\":%u,\"direction\":%u,\"enable\":%u,\"encryption\":%u", v[0],
		     v[1], v[2], v[3], v[4], v[5], v[6]);
	put_us(sb, W, gu, us);
	put_ds(sb, gd, ds);
	sb_putc(sb, '}');
}

static void w_gems(struct qh_io *io, strbuf *sb, const struct walk *W, const struct qh_opts *o)
{
	bool first = true;
	sb_puts(sb, ",\"gem_ports\":[");
	if (o->n_gem_ids) {
		for (u32 k = 0; k < o->n_gem_ids; k++)
			if (o->gem_ids[k] < QH_GEM_IDS) gem_one(io, sb, W, o->gem_ids[k], &first);
	} else {
		u32 end = o->gem_id_end > QH_GEM_IDS ? QH_GEM_IDS : o->gem_id_end;
		for (u32 id = 0; id < end && !io->dead; id++) gem_one(io, sb, W, id, &first);
	}
	sb_putc(sb, ']');
}

static void w_eports(struct qh_io *io, strbuf *sb, const struct walk *W)
{
	static const char *const nm[] = { "epn", "enable", "egress_port_threshold_unassigned", "egress_port_threshold_green",
					  "egress_port_threshold_yellow", "egress_port_threshold_red" };
	bool first = true;
	sb_puts(sb, ",\"egress_ports\":[");
	for (u32 e = 0; e < QH_EPORTS && !io->dead; e++) {
		u32 v[6];
		if (!W->epn_used[e]) continue;
		if (get(io, "gpeepcg", e) != 1 || !fields(io, "gpeepcg", nm, v, 6) || v[0] != e) continue;
		sep(sb, &first);
		sb_printf(sb, "{\"epn\":%u,\"enable\":%u,\"thr_unassigned\":%u,\"thr_green\":%u,\"thr_yellow\":%u,\"thr_red\":%u}", e,
			     v[1], v[2], v[3], v[4], v[5]);
	}
	sb_putc(sb, ']');
}

/* the queues' discards summed per direction (the four colours of every queue of it) */
static void w_drops(strbuf *sb, const struct walk *W)
{
	static const struct { u8 dir; const char *name; } D[] = { { NGD_QD_UP, "up" }, { NGD_QD_DOWN, "down" } };
	sb_puts(sb, ",\"drops\":{");
	for (u32 k = 0; k < ARRAY_LEN(D); k++) {
		u32 n = 0, unread = 0, top_q = 0;
		u64 total = 0, top = 0;
		for (u32 q = 0; q < QH_QUEUES; q++) {
			u64 s;
			if (!W->q_kept[q] || W->q_dir[q] != D[k].dir) continue;
			n++;
			if (!W->q_drop_ok[q]) {
				unread++;
				continue;
			}
			s = (u64)W->q_drop[q][0] + W->q_drop[q][1] + W->q_drop[q][2] + W->q_drop[q][3];
			total += s;
			if (s > top) {
				top = s;
				top_q = q;
			}
		}
		sb_printf(sb, "%s\"%s\":{\"queues\":%u,\"unread\":%u,\"total\":%llu,\"busiest\":", k ? "," : "", D[k].name, n, unread,
			     (unsigned long long)total);
		if (top) sb_printf(sb, "{\"queue\":%u,\"dropped\":%llu}}", top_q, (unsigned long long)top);
		else sb_puts(sb, "null}");
	}
	sb_putc(sb, '}');
}

/* --drops' queues: {idx, dir, dropped} of the kept queues whose discards are not all zero, or could not be read */
static void w_qdrops(strbuf *sb, const struct walk *W)
{
	bool first = true;
	sb_puts(sb, "\"queues\":[");
	for (u32 q = 0; q < QH_QUEUES; q++) {
		const u32 *d = W->q_drop[q];
		if (!W->q_kept[q] || (W->q_drop_ok[q] && !(d[0] | d[1] | d[2] | d[3]))) continue;
		sep(sb, &first);
		sb_printf(sb, "{\"idx\":%u", q);
		put_qdrop(sb, W, q);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

/* the view's `key=` value (the rest of its line) into out[cap]; false when the key is absent or the value does not fit */
static bool view_val(const char *v, const char *key, char *out, u32 cap)
{
	u32 kl = (u32)strlen(key);
	for (const char *p = v; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
		if (strncmp(p, key, kl) || p[kl] != '=') continue;
		const char *s = p + kl + 1, *e = strchr(s, '\n');
		u32 n = e ? (u32)(e - s) : (u32)strlen(s);
		if (n >= cap) return false;
		memcpy(out, s, n);
		out[n] = 0;
		return true;
	}
	return false;
}

static bool view_u64(const char *v, const char *key, u64 *x)
{
	char b[24];
	u64 r = 0;
	if (!view_val(v, key, b, sizeof b) || !b[0]) return false;
	for (const char *p = b; *p; p++) {
		if (*p < '0' || *p > '9' || r > (~0ull - 9u) / 10u) return false;
		r = r * 10u + (u64)(*p - '0');
	}
	*x = r;
	return true;
}

/* one of the router's pause bits: 0 / 1 from the view, null when no page came (the link none or not negotiated, or "-") */
static void put_bit(strbuf *sb, const char *view, const char *key, bool paged)
{
	u64 b;
	if (paged && view_u64(view, key, &b) && b <= 1u) sb_printf(sb, "%llu", (unsigned long long)b);
	else sb_puts(sb, "null");
}

void qh_us_pause(strbuf *sb, const char *view)
{
	static const char *const words[] = { "mode", "why", "link", "flow_mac" };
	static const char *const nums[] = { "in_force", "assert_used", "release_used", "used_now" };
	char w[4][24], d[24];
	u64 n[4];
	bool ok = view && view_val(view, "us_pause_version", d, sizeof d) && !strcmp(d, "1");
	for (u32 i = 0; ok && i < 4; i++) ok = view_val(view, words[i], w[i], sizeof w[i]) && view_u64(view, nums[i], &n[i]);
	if (!ok || !view_val(view, "partner_pause", d, sizeof d) || !view_val(view, "partner_asym", d, sizeof d)) {
		sb_puts(sb, ",\"us_pause\":null");
		return;
	}
	const bool paged = !strcmp(w[2], "negotiated") || !strcmp(w[2], "router_declined");
	sb_puts(sb, ",\"us_pause\":{\"mode\":");
	omng_json_str(sb, w[0]);
	sb_printf(sb, ",\"in_force\":%llu,\"why\":", (unsigned long long)n[0]);
	if (strcmp(w[1], "-")) omng_json_str(sb, w[1]);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"link\":");
	omng_json_str(sb, w[2]);
	sb_puts(sb, ",\"partner_pause\":");
	put_bit(sb, view, "partner_pause", paged);
	sb_puts(sb, ",\"partner_asym\":");
	put_bit(sb, view, "partner_asym", paged);
	sb_puts(sb, ",\"flow_mac\":");
	if (strcmp(w[3], "-")) omng_json_str(sb, w[3]);
	else sb_puts(sb, "null");
	sb_printf(sb, ",\"assert_used\":%llu,\"release_used\":%llu,\"used_now\":%llu}", (unsigned long long)n[1],
		  (unsigned long long)n[2], (unsigned long long)n[3]);
}

void qh_collect(struct qh_io *io, strbuf *sb, const struct qh_opts *o)
{
	static struct walk W;
	u64 t0 = io->now_ms ? io->now_ms() : 0;
	memset(&W, 0, sizeof W);
	for (u32 i = 0; i < QH_SBINS; i++) W.shaper_at[i] = -1;
	io->calls = io->nerr = 0;
	io->dead = false;
	sb_putc(sb, '{');
	if (o->drops_only) {            /* the walk that finds the queues and their direction, printed into nothing (a zero-capacity
	                                   builder), then the compact section */
		strbuf none;
		sb_init(&none, NULL, 0);
		w_tconts(io, &none, &W);
		w_queues(io, &none, &W);
		w_qdrops(sb, &W);
	} else {
		w_tconts(io, sb, &W);
		w_schedulers(io, sb, &W);       /* before the queues: their paths */
		w_shapers(io, sb, &W);          /* before the queues: the shaper on each queue's input */
		w_queues(io, sb, &W);
		w_meters(io, sb);
		w_gems(io, sb, &W, o);          /* after the queues: each GEM port's queue -> egress port -> T-CONT */
		w_eports(io, sb, &W);
	}
	w_drops(sb, &W);
	{
		static char view[2048];
		long n = io->read_view ? io->read_view(io->ctx, view, sizeof view) : -1;
		qh_us_pause(sb, n >= 0 ? view : NULL);
	}
	sb_printf(sb, ",\"calls\":%u,\"errors\":[", io->calls);
	for (u32 i = 0; i < io->nerr; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, io->err[i]);
	}
	sb_printf(sb, "],\"cost_ms\":%u}", (u32)((io->now_ms ? io->now_ms() : 0) - t0));
}
