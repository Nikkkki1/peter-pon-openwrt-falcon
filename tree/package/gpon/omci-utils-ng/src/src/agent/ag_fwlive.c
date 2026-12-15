/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "proc/proc.h"
#include "../common/omng_fwzone.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FL_OUT_MAX   (1024u * 1024u)
#define FL_MAXRULES  2048u
#define FL_MAXCHAINS 256u
#define FL_DEPTH     16

enum { M_FALSE, M_TRUE, M_UNKNOWN };
enum { V_CONT, V_ACCEPT, V_DROP };

struct fl_chain { char family[8], table[48], name[64], policy[8]; bool input_base; };
struct fl_rule { u32 chain; struct jv expr; };
struct fl {
	struct fl_chain ch[FL_MAXCHAINS];
	u32 nch;
	struct fl_rule r[FL_MAXRULES];
	u32 nr;
};
struct fl_pkt { const char *dev; u32 port; bool some; char zone[32]; };

static struct fl g_fl;

static int chain_find(const struct fl *f, const char *family, const char *table, const char *name)
{
	for (u32 i = 0; i < f->nch; i++)
		if (str_eq(f->ch[i].family, family) && str_eq(f->ch[i].table, table) && str_eq(f->ch[i].name, name)) return (int)i;
	return -1;
}

/* the listing: every chain, then every rule (with the index of its chain) in the order nft prints them */
static int fl_parse(struct fl *f, struct jv doc)
{
	struct jv arr, el, v;
	struct jit it;
	f->nch = f->nr = 0;
	if (!jv_get(doc, "nftables", &arr) || !jit_start(arr, &it)) return -EINVAL;
	while (jit_next(&it, NULL, &el)) {
		if (jv_get(el, "chain", &v)) {
			if (f->nch == FL_MAXCHAINS) return -E2BIG;
			struct fl_chain *c = &f->ch[f->nch++];
			char hook[16] = "", type[16] = "";
			memset(c, 0, sizeof *c);
			jv_get_str(v, "family", c->family, sizeof c->family);
			jv_get_str(v, "table", c->table, sizeof c->table);
			jv_get_str(v, "name", c->name, sizeof c->name);
			jv_get_str(v, "policy", c->policy, sizeof c->policy);
			jv_get_str(v, "hook", hook, sizeof hook);
			jv_get_str(v, "type", type, sizeof type);
			c->input_base = str_eq(hook, "input") && str_eq(type, "filter");
		} else if (jv_get(el, "rule", &v)) {
			char fam[8] = "", tab[48] = "", chn[64] = "";
			struct jv e;
			jv_get_str(v, "family", fam, sizeof fam);
			jv_get_str(v, "table", tab, sizeof tab);
			jv_get_str(v, "chain", chn, sizeof chn);
			int ci = chain_find(f, fam, tab, chn);
			if (ci < 0 || !jv_get(v, "expr", &e)) continue;
			if (f->nr == FL_MAXRULES) return -E2BIG;
			f->r[f->nr++] = (struct fl_rule){ (u32)ci, e };
		}
	}
	return 0;
}

/* does the right side of a match hold the value (a string for names / states, a number for a port)? */
static bool holds(struct jv right, const char *s, u32 n, bool num)
{
	struct jv set, el, a, b;
	struct jit it;
	s64 x, lo, hi;
	char t[64];
	if (jv_is(right, '{') && jv_get(right, "set", &set)) {
		if (!jit_start(set, &it)) return false;
		while (jit_next(&it, NULL, &el))
			if (holds(el, s, n, num)) return true;
		return false;
	}
	if (jv_is(right, '{') && jv_get(right, "range", &set)) {
		if (!num || !jv_get(set, "0", &a) || !jv_get(set, "1", &b) || !jv_s64(a, &lo) || !jv_s64(b, &hi)) return false;
		return (s64)n >= lo && (s64)n <= hi;
	}
	if (jv_is(right, '[')) {                         /* (a flag list: ct state { established, related } as an array) */
		if (!jit_start(right, &it)) return false;
		while (jit_next(&it, NULL, &el))
			if (holds(el, s, n, num)) return true;
		return false;
	}
	if (num) return jv_s64(right, &x) && x == (s64)n;
	return jv_str(right, t, sizeof t) && str_eq(t, s);
}

/* a payload of a transport header that is not TCP's: matching it at all requires that protocol, so a TCP packet never matches
 * (whatever the operator: nft adds the protocol check to the expression) */
static bool other_l4(const char *proto)
{
	static const char *const p[] = { "udp", "udplite", "icmp", "icmpv6", "sctp", "dccp", "igmp", "esp", "ah", "comp", "gre" };
	for (u32 i = 0; i < ARRAY_LEN(p); i++)
		if (str_eq(proto, p[i])) return true;
	return false;
}

static int match_of(struct jv m, const struct fl_pkt *p)
{
	struct jv left, right, k, el;
	struct jit it;
	char op[8] = "==", key[32] = "", proto[16] = "", field[16] = "";
	jv_get_str(m, "op", op, sizeof op);
	if (!jv_get(m, "left", &left) || !jv_get(m, "right", &right)) return M_UNKNOWN;
	if (jv_get(left, "concat", &k)) {
		if (jit_start(k, &it))
			while (jit_next(&it, NULL, &el)) {
				struct jv pl;
				if (jv_get(el, "payload", &pl) && jv_get_str(pl, "protocol", proto, sizeof proto) && other_l4(proto)) return M_FALSE;
			}
		return M_UNKNOWN;
	}
	if (jv_get(left, "payload", &k) && jv_get_str(k, "protocol", proto, sizeof proto) && other_l4(proto)) return M_FALSE;
	bool neg = str_eq(op, "!=");
	if (!neg && !str_eq(op, "==") && !str_eq(op, "in")) return M_UNKNOWN;
	int r = -1;
	if (jv_get(left, "meta", &k) && jv_get_str(k, "key", key, sizeof key)) {
		if (str_eq(key, "iifname") || str_eq(key, "iif")) r = holds(right, p->dev, 0, false);
		else if (str_eq(key, "l4proto")) r = holds(right, "tcp", 0, false);
	} else if (jv_get(left, "payload", &k) && jv_get_str(k, "protocol", proto, sizeof proto)) {
		jv_get_str(k, "field", field, sizeof field);
		if ((str_eq(proto, "tcp") || str_eq(proto, "th")) && str_eq(field, "dport")) r = holds(right, NULL, p->port, true);
		/* ip protocol / ip6 nexthdr: another transport never matches; tcp holds for that family only (UNKNOWN below) */
		else if ((str_eq(proto, "ip") && str_eq(field, "protocol")) || (str_eq(proto, "ip6") && str_eq(field, "nexthdr")))
			return (holds(right, "tcp", 0, false) != neg) ? M_UNKNOWN : M_FALSE;
		/* a source / destination address (ip6 saddr fe80::/10): a condition on who sends — UNKNOWN, rightly */
	} else if (jv_get(left, "ct", &k) && jv_get_str(k, "key", key, sizeof key) && str_eq(key, "state")) {
		r = holds(right, "new", 0, false);
	}
	if (r < 0) return M_UNKNOWN;
	return (r != 0) != neg ? M_TRUE : M_FALSE;
}

static int eval_chain(const struct fl *f, u32 ci, struct fl_pkt *p, int depth, bool cond);

/* a verdict object ({"accept":null}, {"jump":{"target":…}}, …) applied: V_ACCEPT / V_DROP / V_CONT, or -1 = this chain returns */
static int verdict_of(const struct fl *f, u32 ci, struct jv e, struct fl_pkt *p, int depth, bool cond)
{
	struct jv t;
	char target[64];
	if (jv_get(e, "accept", &t)) {
		if (cond) { p->some = true; return V_CONT; }
		return V_ACCEPT;
	}
	if (jv_get(e, "drop", &t) || jv_get(e, "reject", &t)) return cond ? V_CONT : V_DROP;
	if (jv_get(e, "return", &t)) return cond ? V_CONT : -1;
	bool jump = jv_get(e, "jump", &t), go = !jump && jv_get(e, "goto", &t);
	if ((jump || go) && jv_get_str(t, "target", target, sizeof target)) {
		int ti = chain_find(f, f->ch[ci].family, f->ch[ci].table, target);
		if (ti < 0 || depth >= FL_DEPTH) return V_CONT;
		if (!cond && !p->zone[0] && !strncmp(target, "input_", 6)) strlcpy(p->zone, target + 6, sizeof p->zone);
		int v = eval_chain(f, (u32)ti, p, depth + 1, cond);
		if (cond) return V_CONT;
		if (go) return v == V_CONT ? -1 : v;
		return v;
	}
	return V_CONT;                               /* (queue, a statement with no verdict) */
}

static int eval_chain(const struct fl *f, u32 ci, struct fl_pkt *p, int depth, bool cond)
{
	for (u32 i = 0; i < f->nr; i++) {
		if (f->r[i].chain != ci) continue;
		struct jit it;
		struct jv e, x, set, el;
		int m = M_TRUE, v = V_CONT;
		bool decided = false;
		if (!jit_start(f->r[i].expr, &it)) continue;
		while (!decided && jit_next(&it, NULL, &e)) {
			if (jv_get(e, "match", &x)) {
				int mm = match_of(x, p);
				if (mm == M_FALSE) { m = M_FALSE; break; }
				if (mm == M_UNKNOWN) m = M_UNKNOWN;
				continue;
			}
			if (jv_get(e, "vmap", &x)) {
				/* ct state vmap { established : accept, … } / iifname vmap { "lct0" : jump input_lan, … }: the packet's key */
				struct jv key, kk, data, k2;
				char kn[16] = "";
				const char *want = NULL;
				if (jv_get(x, "key", &key)) {
					if (jv_get(key, "ct", &kk) && jv_get_str(kk, "key", kn, sizeof kn) && str_eq(kn, "state")) want = "new";
					else if (jv_get(key, "meta", &kk) && jv_get_str(kk, "key", kn, sizeof kn) &&
						 (str_eq(kn, "iifname") || str_eq(kn, "iif"))) want = p->dev;
				}
				struct jit si;
				if (jv_get(x, "data", &data) && jv_get(data, "set", &set) && jit_start(set, &si))
					while (!decided && jit_next(&si, NULL, &el)) {
						if (!jv_get(el, "0", &k2) || !jv_get(el, "1", &kk)) continue;
						bool hit = want && holds(k2, want, 0, false);
						if (!want || m == M_UNKNOWN) {
							(void)verdict_of(f, ci, kk, p, depth, true);
						} else if (hit) {
							v = verdict_of(f, ci, kk, p, depth, cond);
							decided = true;
						}
					}
				break;
			}
			if (jv_get(e, "limit", &x) || jv_get(e, "quota", &x) || jv_get(e, "counter", &x) || jv_get(e, "log", &x)) continue;
			if (jv_get(e, "accept", &x) || jv_get(e, "drop", &x) || jv_get(e, "reject", &x) || jv_get(e, "return", &x) ||
			    jv_get(e, "jump", &x) || jv_get(e, "goto", &x)) {
				v = verdict_of(f, ci, e, p, depth, cond || m == M_UNKNOWN);
				decided = true;
			}
		}
		if (m == M_FALSE || !decided) continue;
		if (v == -1) return V_CONT;                  /* (return / a goto that came back: this chain ends here) */
		if (v != V_CONT) return v;
	}
	return V_CONT;
}

/* one port on one device through every input base chain */
static u8 port_live(const struct fl *f, const char *dev, u32 port, char *zone, u32 zcap)
{
	for (u32 ci = 0; ci < f->nch; ci++) {
		if (!f->ch[ci].input_base) continue;
		struct fl_pkt p = { dev, port, false, "" };
		int v = eval_chain(f, ci, &p, 0, false);
		if (p.zone[0] && !zone[0]) strlcpy(zone, p.zone, zcap);
		if (v == V_CONT) v = str_eq(f->ch[ci].policy, "drop") ? V_DROP : V_ACCEPT;
		if (v == V_DROP) return p.some ? OMNG_FW_OPEN_SOME : OMNG_FW_CLOSED;
	}
	return OMNG_FW_OPEN;
}

int ag_fw_live(struct omng_fw_reach *r, bool *loaded)
{
	char bin[320];
	snprintf(bin, sizeof bin, "%s/usr/sbin/nft", ag_root());
	const char *av[5] = { bin, "-j", "list", "ruleset", NULL };
	char *buf = malloc(FL_OUT_MAX);
	if (!buf) return -ENOMEM;
	int st = 0;
	bool trunc = false;
	long n = proc_capture_ex(av, NULL, PROC_NULL, buf, FL_OUT_MAX, 15000, &st, &trunc);
	int rc = 0;
	if (n < 0) rc = (int)n;
	else if (st != 0) rc = -EIO;
	else if (trunc) rc = -E2BIG;
	else if (n == 0) {                                /* (nft prints nothing at all for an empty ruleset on some versions) */
		memcpy(buf, "{\"nftables\":[]}", 16);
		n = 15;
	}
	if (!rc) rc = fl_parse(&g_fl, jv_at(buf, buf + n));
	if (!rc) {
		*loaded = false;
		for (u32 ci = 0; ci < g_fl.nch; ci++) *loaded |= g_fl.ch[ci].input_base;
		for (u32 i = 0; i < r->n; i++) {
			struct omng_fw_reach_if *e = &r->ifs[i];
			char zone[32] = "";
			for (u32 k = 0; k < OMNG_FW_NPORTS; k++)
				e->port[k] = e->device[0] ? port_live(&g_fl, e->device, omng_fw_ports[k], zone, sizeof zone) : OMNG_FW_CLOSED;
			strlcpy(e->zone, zone, sizeof e->zone);
		}
		r->fw_read = true;
		r->fw_enabled = *loaded;
	}
	free(buf);
	return rc;
}
