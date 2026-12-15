/* SPDX-License-Identifier: GPL-2.0-only */
/* mon_core.c — PURE logic of the libc-free `monitor` (see mon_core.h for the contract and its sources). */
#include "mon_core.h"
#include "str/str.h"
#include "parse/parse.h"
#include "ucf/ucf.h"
#include "../common/gpon_keys.h"   /* gk_flag, THE flag truth rule */
#include <string.h>
#include <signal.h>

/* ------------------------------------------------------------------------------------------------- config */
s32 mon_atoi(const char *s)
{
	s64 v = 0;
	bool neg = false;
	if (!s) return 0;
	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r' || *s == '\v' || *s == '\f') s++;
	if (*s == '+' || *s == '-') neg = *s++ == '-';
	while (*s >= '0' && *s <= '9') {
		v = v * 10 + (*s++ - '0');
		if (v > 0x80000000LL) v = 0x80000000LL;             /* saturate (atoi is UB here; never wrap) */
	}
	if (neg) return v >= 0x80000000LL ? (s32)0x80000000 : (s32)-v;
	return v > 0x7fffffffLL ? 0x7fffffff : (s32)v;
}

void mon_trim(char *s)
{
	u32 n = (u32)strlen(s), a = 0;
	while (a < n && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) a++;
	while (n > a && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) n--;
	if (a) memmove(s, s + a, n - a);
	s[n - a] = 0;
}

void mon_cfg_defaults(struct mon_cfg *c)
{
	memset(c, 0, sizeof *c);
	c->sigstatus = true;                                  /* active unless disable_sigstatus is "1" */
	c->los_window_s = MON_LOS_WINDOW_DEFAULT;
}

/* `uci -q get gpon.onu.<opt>` as shell_uci_get sees it: list items space-joined, trimmed, "" when absent. */
static void opt_get(const ucf_pkg *p, const char *opt, char *out, u32 cap)
{
	strbuf sb;
	sb_init(&sb, out, cap);
	if (ucf_get_joined(p, "onu", opt, &sb) < 0) out[0] = 0;
	mon_trim(out);
}


void mon_cfg_from_uci(struct mon_cfg *c, const ucf_pkg *p)
{
	char v[256];
	mon_cfg_defaults(c);
	if (!p) return;
	opt_get(p, "vlandebug", v, sizeof v); c->vlandebug = gk_flag("gpon.onu.vlandebug", v);
	opt_get(p, "lct_restart_try", v, sizeof v); c->lct_restart_try = gk_flag("gpon.onu.lct_restart_try", v);
	opt_get(p, "total_lct_wait", v, sizeof v); c->total_lct_wait = v[0] ? mon_atoi(v) : 0;
	opt_get(p, "total_lct_try", v, sizeof v); c->total_lct_try = v[0] ? mon_atoi(v) : 0;
	opt_get(p, "trackip1", c->trackip1, sizeof c->trackip1);
	opt_get(p, "trackip2", c->trackip2, sizeof c->trackip2);
	opt_get(p, "rebootlog", v, sizeof v); c->rebootlog = gk_flag("gpon.onu.rebootlog", v);
	opt_get(p, "tryreboot", v, sizeof v); c->tryreboot = gk_flag("gpon.onu.tryreboot", v);
	opt_get(p, "totalrebootwait", v, sizeof v); c->totalrebootwait = mon_atoi(v);
	opt_get(p, "totalreboottry", v, sizeof v); c->totalreboottry = mon_atoi(v);
	opt_get(p, "disable_sigstatus", v, sizeof v); c->sigstatus = !gk_flag("gpon.onu.disable_sigstatus", v);
	opt_get(p, "enable_txstatus", v, sizeof v); c->txstatus = gk_flag("gpon.onu.enable_txstatus", v);
	opt_get(p, "los_restore", v, sizeof v); c->los_restore = gk_flag("gpon.onu.los_restore", v);
	opt_get(p, "los_restore_window", v, sizeof v);
	u32 w;
	if (v[0] && parse_u32_full(v, 10, &w) == 0)
		c->los_window_s = w < MON_LOS_WINDOW_MIN ? MON_LOS_WINDOW_MIN : w > MON_LOS_WINDOW_MAX ? MON_LOS_WINDOW_MAX : w;
	opt_get(p, "cop_reboot", v, sizeof v); c->cop_reboot = gk_flag("gpon.onu.cop_reboot", v);
	opt_get(p, "fifo_overflow_action", v, sizeof v);
	c->fifo_action = str_eq(v, "reboot") ? MON_FIFO_REBOOT : str_eq(v, "log") ? MON_FIFO_LOG : MON_FIFO_RESTART;
	c->fifo_action_bad = v[0] && !str_eq(v, "restart") && !str_eq(v, "reboot") && !str_eq(v, "log");
}

void mon_los_init(struct mon_los *g) { memset(g, 0, sizeof *g); }

static void los_reset(struct mon_los *g) { g->st = MON_LOS_IDLE; g->n = 0; g->head = 0; }

static u32 los_oldest(const struct mon_los *g) { return g->ev[(g->head + MON_LOS_EVENTS - g->n) % MON_LOS_EVENTS]; }

u32 mon_los_in_window(const struct mon_los *g, u32 now, u32 window_s)
{
	u32 c = 0;
	for (u32 i = 0; i < g->n; i++) {
		u32 t = g->ev[(g->head + MON_LOS_EVENTS - 1 - i) % MON_LOS_EVENTS];
		if (now - t <= window_s) c++;
	}
	return c;
}

u32 mon_los_step(struct mon_los *g, u32 now, int prev, int cur, bool enabled, u32 window_s, u32 confirm_s)
{
	u32 r = 0;
	bool gap = g->stepped && now - g->t_last > MON_LOS_GAP_S;   /* the caller did not sample for a while */
	g->t_last = now;
	g->stepped = true;
	if (!enabled && g->st != MON_LOS_IDLE) { los_reset(g); r |= MON_LA_CANCEL; }
	/* the confirmation must OBSERVE the signal every second. An unreadable sample or a gap in the samples
	 * is not "signal present": it cancels, so a later good sample can never fire a restore nobody saw coming. */
	if (g->st == MON_LOS_CONFIRM && (cur < 0 || gap)) { los_reset(g); return r | MON_LA_CANCEL | MON_LA_UNKNOWN; }
	if (prev == 0 && cur == 1) {                          /* signal -> loss: stock's "0, sleep 1, 1" */
		g->total++;
		r |= MON_LA_EDGE;
		if (g->st == MON_LOS_CONFIRM) { los_reset(g); return r | MON_LA_CANCEL; }   /* the cancel arm, made real */
		g->ev[g->head] = now;
		g->head = (g->head + 1) % MON_LOS_EVENTS;
		if (g->n < MON_LOS_EVENTS) g->n++;
		if (g->st == MON_LOS_IDLE && g->n == MON_LOS_EVENTS && now - los_oldest(g) <= window_s) {
			if (enabled) { g->st = MON_LOS_ARMED; g->t_first = los_oldest(g); r |= MON_LA_ARMED; }
			else { los_reset(g); r |= MON_LA_IGNORED; }
		}
		return r;
	}
	switch (g->st) {
	case MON_LOS_ARMED:
		if (now - g->t_first > window_s) { los_reset(g); r |= MON_LA_EXPIRED; break; }
		if (cur == 0) { g->st = MON_LOS_CONFIRM; g->t_confirm = now; r |= MON_LA_CONFIRMING; }
		break;
	case MON_LOS_CONFIRM:
		if (cur == 1) { los_reset(g); r |= MON_LA_CANCEL; break; }        /* loss seen without a known prev */
		if (cur == 0 && now - g->t_confirm >= confirm_s) r |= MON_LA_RESTORE;
		break;
	default:
		break;
	}
	return r;
}

u32 mon_los_off(struct mon_los *g)
{
	u32 r = g->st != MON_LOS_IDLE ? MON_LA_CANCEL : 0;
	los_reset(g);                                         /* the series too: the check saw nothing while it was off */
	g->stepped = false;
	return r;
}

void mon_tx_init(struct mon_tx *t) { memset(t, 0, sizeof *t); }

bool mon_psm_laser_off(int psm_state) { return psm_state > MON_PSM_ACTIVE_MAX; }

enum mon_txd mon_tx_decide(struct mon_tx *t, u32 now, int tx_enable, int ploam_state, int psm_state)
{
	enum mon_txd d;
	if (tx_enable < 0) { d = MON_TXD_UNKNOWN_TX; goto out; }   /* no information: nothing changes */
	if (tx_enable != 0) {
		if (!t->on_run) { t->on_run = true; t->on_since = now; }
		/* the back-off is forgotten only after TX has STAYED on, not after one "on" sample */
		if (t->backoff && now - t->on_since >= MON_TX_STABLE_S) { t->backoff = 0; t->next_try = 0; }
		t->seen_on = true;
		t->cause = MON_TXC_NONE;
		d = MON_TXD_ON;
		goto out;
	}
	t->on_run = false;
	bool drv = ploam_state == 7 || mon_psm_laser_off(psm_state);
	if (t->cause == MON_TXC_NONE) {                       /* the first off sample of this period: classify it once */
		if (!t->seen_on) t->cause = MON_TXC_HOLD_START;
		else if (drv) t->cause = MON_TXC_DRIVER;
		else if (ploam_state < 0 || psm_state < 0) t->cause = MON_TXC_HOLD_UNKNOWN;
		else t->cause = MON_TXC_HOLD_DELIBERATE;
	}
	if (t->cause != MON_TXC_DRIVER) { d = MON_TXD_HOLD; goto out; }     /* never undo a deliberate disable */
	if (ploam_state == 7) { d = MON_TXD_O7; goto out; }                  /* OLT emergency stop: never fight it */
	if (mon_psm_laser_off(psm_state)) { d = MON_TXD_PSM; goto out; }     /* the driver's power save: never fight it */
	if (ploam_state < 0 || psm_state < 0) { d = MON_TXD_UNKNOWN_STATE; goto out; }   /* never act on an unknown state */
	/* the driver's own cause ended and TX is still off: re-enable, with back-off */
	if (t->backoff && (s32)(now - t->next_try) < 0) { d = MON_TXD_BACKOFF; goto out; }
	t->backoff = t->backoff ? MIN(t->backoff * 2, (u32)MON_TX_BACKOFF_MAX) : 1;
	t->next_try = now + t->backoff;
	t->attempts++;
	d = MON_TXD_ENABLE;
out:
	t->last = d;
	return d;
}

/* ------------------------------------------------------------------------------------------------ parsers */
bool mon_cli_errorcode(const char *reply, s32 *out)
{
	const char *eq = strchr(reply, '=');
	if (!eq) return false;
	*out = mon_atoi(eq + 1);                                /* atoi stops at the space stock NUL-terminates at */
	return true;
}

static bool has(const char *s, u32 n, const char *pat)
{
	u32 m = (u32)strlen(pat);
	if (m > n) return false;
	for (u32 i = 0; i + m <= n; i++)
		if (s[i] == pat[0] && memcmp(s + i, pat, m) == 0) return true;
	return false;
}

bool mon_kmsg_seq(const char *s, u32 n, u32 *seq)
{
	u32 i = 0;
	u64 v = 0;
	while (i < n && s[i] >= '0' && s[i] <= '9') i++;      /* the priority/facility number */
	if (!i || i >= n || s[i] != ',') return false;
	u32 d0 = ++i;
	while (i < n && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (u64)(s[i] - '0'); i++; }
	if (i == d0 || i >= n || s[i] != ',') return false;
	*seq = (u32)v;                                        /* the kernel's u64; the low 32 bits compare wrap-safe */
	return true;
}

void mon_kseq_init(struct mon_kseq *s) { memset(s, 0, sizeof *s); }

static void kseq_add(struct mon_kseq *s, u32 seq, u8 pat)
{
	if (s->have_last && (s32)(seq - s->last) <= 0) return;   /* already seen (never expected from one reader) */
	s->last = seq;
	s->have_last = true;
	if (s->n == MON_KSEQ_CAP) { s->overflow = true; return; }
	s->seq[s->head] = seq;
	s->pat[s->head] = pat;
	s->head = (s->head + 1) % MON_KSEQ_CAP;
	s->n++;
}

void mon_kseq_retire(struct mon_kseq *s, u32 oldest)
{
	while (s->n) {
		u32 t = (s->head + MON_KSEQ_CAP - s->n) % MON_KSEQ_CAP;   /* the oldest remembered */
		if ((s32)(s->seq[t] - oldest) >= 0) break;
		s->n--;
	}
}

void mon_kseq_counts(const struct mon_kseq *s, u32 *fifo, u32 *fsm_o5, u32 *ploam_lost)
{
	*fifo = *fsm_o5 = *ploam_lost = 0;
	for (u32 i = 0; i < s->n; i++) {
		u8 p = s->pat[(s->head + MON_KSEQ_CAP - 1 - i) % MON_KSEQ_CAP];
		if (p & MON_KP_FIFO) (*fifo)++;
		if (p & MON_KP_FSM_O5) (*fsm_o5)++;
		if (p & MON_KP_PLOAM_LOST) (*ploam_lost)++;
	}
}

u32 mon_kseq_count_after(const struct mon_kseq *s, u8 pat, u32 after)
{
	u32 c = 0;
	for (u32 i = 0; i < s->n; i++) {
		u32 k = (s->head + MON_KSEQ_CAP - 1 - i) % MON_KSEQ_CAP;
		if ((s->pat[k] & pat) && (s32)(s->seq[k] - after) > 0) c++;
	}
	return c;
}

bool mon_kseq_last(const struct mon_kseq *s, u8 pat, u32 *seq)
{
	for (u32 i = 0; i < s->n; i++) {                      /* newest first */
		u32 k = (s->head + MON_KSEQ_CAP - 1 - i) % MON_KSEQ_CAP;
		if (s->pat[k] & pat) { *seq = s->seq[k]; return true; }
	}
	return false;
}

static void kline(struct mon_kcount *k, const char *s, u32 n)
{
	u8 pat = 0;
	if (k->kmsg && n && s[0] == ' ') return;             /* /dev/kmsg dictionary continuation line (dmesg: a line) */
	k->lines++;
	if (has(s, n, "FIFO[device] overflow")) { k->fifo_overflow++; pat |= MON_KP_FIFO; }
	if (has(s, n, "FSM O5")) { k->fsm_o5++; pat |= MON_KP_FSM_O5; }
	if (has(s, n, "PLOAM Rx - message lost")) { k->ploam_lost++; pat |= MON_KP_PLOAM_LOST; }
	if (k->kmsg && k->ks && pat) {
		u32 seq;
		if (mon_kmsg_seq(s, n, &seq)) kseq_add(k->ks, seq, pat);
		else k->ks->overflow = true;                  /* cannot be tracked: the caller counts the whole ring */
	}
}

void mon_kcount_init(struct mon_kcount *k) { memset(k, 0, sizeof *k); }

void mon_kcount_feed(struct mon_kcount *k, const char *buf, u32 n)
{
	u32 i = 0;
	while (i < n) {
		const char *nl = memchr(buf + i, '\n', n - i);
		u32 len = nl ? (u32)(nl - (buf + i)) : n - i;
		if (k->plen || !nl) {                               /* continue / start a carried line */
			u32 room = (u32)sizeof k->part - k->plen, c = MIN(len, room);
			memcpy(k->part + k->plen, buf + i, c);
			k->plen += c;
			if (c < len) k->part_trunc = true;
			if (nl) { kline(k, k->part, k->plen); k->plen = 0; k->part_trunc = false; }
		} else {
			kline(k, buf + i, len);
		}
		i += len + (nl ? 1 : 0);
	}
}

void mon_kcount_end(struct mon_kcount *k)
{
	if (k->plen) { kline(k, k->part, k->plen); k->plen = 0; }
}

bool mon_ping_all_lost(const char *out) { return strstr(out, "100% packet loss") != NULL; }

bool mon_ipv4_ok(const char *s)
{
	for (int part = 0; part < 4; part++) {
		u32 v = 0, d = 0;
		const char *st = s;
		while (*s >= '0' && *s <= '9' && d < 3) { v = v * 10 + (u32)(*s++ - '0'); d++; }
		if (!d || v > 255) return false;
		if (d > 1 && st[0] == '0') return false;          /* ping/inet_aton read a leading 0 as OCTAL */
		if (part < 3) { if (*s++ != '.') return false; }
	}
	return *s == 0;
}

/* ------------------------------------------------------------------------------ omcid stuck */
enum mon_stk mon_stuck_page(struct mon_stuck *s, u32 now, bool o5, bool page_ok, u32 inst, const struct mon_stuck_in *p)
{
	if (!page_ok || !p) {                               /* no page: nothing to follow, every episode ends */
		memset(s, 0, sizeof *s);
		return MON_STK_NONE;
	}
	if (!s->armed) {                                    /* the first look: no news yet */
		memset(s, 0, sizeof *s);
		s->armed = true;
		s->inst = inst;
		s->pg = p->down;
		s->pg_since = now;
		s->rs = p->rsp;
		s->rs_since = now;
		s->rq0 = p->req;
		s->dl_start = p->dl_start;
		s->dl_start_at = now;
		return MON_STK_NONE;
	}
	if (inst != s->inst) {                              /* another omcid (or none): what the page did so far was not its */
		s->inst = inst;
		s->moved = false;
		s->base_ok = false;
		s->full = false;
		s->fired = false;
		s->pg_since = now;
		s->rq_full = false;
		s->fired_b = false;
		s->rs_since = now;
		s->rq0 = p->req;
	}
	if (p->dl_start != s->dl_start) {
		s->dl_start = p->dl_start;
		s->dl_start_at = now;
	}
	if (p->rsp != s->rs) {                              /* B: omcid answered: a new episode */
		s->rs = p->rsp;
		s->rs_since = now;
		s->rq0 = p->req;
		s->rq_full = false;
		s->fired_b = false;
	} else if (!s->rq_full && p->req - s->rq0 >= MON_STUCK_MSGS && p->req - s->rq0 < 0x80000000u) {
		s->rq_full = true;
		s->rq_full_at = now;
	}
	if (p->down != s->pg) {                             /* A: omcid took a message: a new episode */
		s->pg = p->down;
		s->pg_since = now;
		s->moved = inst != 0;
		s->base_ok = false;
		s->full = false;
		s->fired = false;
	}
	if (!s->moved || !o5) return MON_STK_NONE;          /* out of O5 the episodes PAUSE, nothing is forgotten */
	if ((s32)(p->dl_start - p->dl_end) > 0 && now - s->dl_start_at < MON_STUCK_DL_S) {
		s->base_ok = false;                         /* a download runs: the driver count is not omcid's */
		s->full = false;
		return MON_STK_NONE;
	}
	if (!s->fired_b && s->rq_full && now - s->rq_full_at >= MON_STUCK_AGE_S && now - s->rs_since >= MON_STUCK_S) {
		s->fired_b = true;
		s->rq_n = p->req - s->rq0;
		return MON_STK_DEAF;
	}
	if (s->fired || now - s->pg_since < MON_STUCK_READ_S) return MON_STK_NONE;
	if (!s->base_ok) return MON_STK_READ;               /* the base */
	return now - s->drv_at >= MON_STUCK_READ_S ? MON_STK_READ : MON_STK_NONE;   /* then every MON_STUCK_READ_S */
}

/* "<key>":<decimal u32> found at or after p (within end): the value; false when the key is not there or not a number */
static bool doc_u32(const char *p, const char *end, const char *key, u32 *out)
{
	u32 kl = (u32)strlen(key), v = 0;
	for (; p + kl < end; p++) {
		if (memcmp(p, key, kl)) continue;
		const char *q = p + kl;
		if (q >= end || *q < '0' || *q > '9') return false;
		for (; q < end && *q >= '0' && *q <= '9'; q++) {
			if (v > 429496729u) return false;
			v = v * 10u + (u32)(*q - '0');
		}
		*out = v;
		return true;
	}
	return false;
}

bool mon_stuck_doc(const char *doc, u32 len, struct mon_stuck_in *in, s32 *pid)
{
	static const char tool[] = "\"tool\":\"omcid\"", omci[] = "\"omci\":{";
	const char *end = doc + len, *o = NULL;
	u32 v = 0, ans = 0, fail = 0;
	if (!doc || !len) return false;
	for (const char *p = doc; p + sizeof omci - 1 <= end; p++)
		if (!memcmp(p, omci, sizeof omci - 1)) { o = p + sizeof omci - 1; break; }
	/* the envelope's pid: before every section (omng_env_open writes schema, tool, version, pid first) */
	if (!o || len < sizeof tool || !doc_u32(doc, o, "\"pid\":", &v) || v > 0x7fffffffu) return false;
	{
		bool t = false;
		for (const char *p = doc; p + sizeof tool - 1 <= o && !t; p++) t = !memcmp(p, tool, sizeof tool - 1);
		if (!t) return false;
	}
	*pid = (s32)v;
	/* the omci object is flat but for sw_download: its keys before its first '}' + that one's (rendered by omcid_ubusapi.c) */
	const char *oe = o;
	while (oe < end && *oe != '}') oe++;
	if (oe < end) oe++;
	while (oe < end && *oe != '}') oe++;
	if (!doc_u32(o, oe, "\"down\":", &in->down) || !doc_u32(o, oe, "\"requests\":", &in->req) ||
	    !doc_u32(o, oe, "\"answers\":", &ans) || !doc_u32(o, oe, "\"send_failed\":", &fail) ||
	    !doc_u32(o, oe, "\"start\":", &in->dl_start) || !doc_u32(o, oe, "\"end\":", &in->dl_end))
		return false;
	in->rsp = ans + fail;
	return true;
}

bool mon_onu_status_omci_down(const char *b, u32 *v)
{
	static const char key[] = "OMCI downstream = ";
	const char *p = strstr(b, key);
	if (!p) return false;
	p += sizeof key - 1;
	bool neg = *p == '-';
	if (neg) p++;
	if (*p < '0' || *p > '9') return false;
	u32 x = 0;
	while (*p >= '0' && *p <= '9') x = x * 10u + (u32)(*p++ - '0');
	*v = neg ? 0u - x : x;
	return true;
}

bool mon_stuck_drv(struct mon_stuck *s, u32 now, u32 drv)
{
	if (!s->armed || !s->moved || s->fired) return false;
	s->drv_at = now;
	if (!s->base_ok || (s32)(drv - s->drv0) < 0) {     /* the base (or the count went back: mod_onu reloaded) */
		s->base_ok = true;
		s->full = false;
		s->drv0 = drv;
		return false;
	}
	if (!s->full && drv - s->drv0 >= MON_STUCK_MSGS) {
		s->full = true;
		s->full_at = now;
	}
	if (s->full && now - s->full_at >= MON_STUCK_AGE_S && now - s->pg_since >= MON_STUCK_S) {
		s->fired = true;
		s->drv_n = drv - s->drv0;
		return true;
	}
	return false;
}

int mon_aw_step(struct mon_aw *w, u32 now, int state)
{
	int r = MON_AW_NONE;
	bool gap_ok;
	if (state < 0)
		return MON_AW_NONE;
	gap_ok = !w->woke || now - w->last_wake >= MON_AW_GAP_S;
	if (w->prev == 5 && state != 5) {                     /* an exit from O5 */
		w->exit_at[w->head] = now;
		w->head = (w->head + 1u) % MON_AW_EXITS;
		if (w->nexit < MON_AW_EXITS)
			w->nexit++;
		/* the oldest of the newest MON_AW_EXITS exits inside the window */
		if (w->nexit == MON_AW_EXITS && now - w->exit_at[w->head] <= MON_AW_WINDOW_S && gap_ok)
			r = MON_AW_LOOP;
	}
	if (state == 5 && w->prev != 5) {
		w->o5_since = now;
		w->held_woken = false;
	}
	if (r == MON_AW_NONE && state == 5 && !w->held_woken && now - w->o5_since >= MON_AW_HOLD_S) {
		if (gap_ok) {
			w->held_woken = true;
			r = MON_AW_HOLD;
		}
	}
	w->prev = state;
	if (r != MON_AW_NONE) {
		w->woke = true;
		w->last_wake = now;
	}
	return r;
}
