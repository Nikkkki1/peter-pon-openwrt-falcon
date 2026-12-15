/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_fwzone.c — the module's interfaces in the firewall zones' network lists, and the input reachability of its ssh / web
 * ports. PURE: the ucf model in, ops / verdicts out. Contract and rules: omng_fwzone.h. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "omng_fwzone.h"
#include "omng_status.h"

const struct omng_fw_home omng_fw_homes[] = {
	{ "lct", "lan" },        /* device lct0: the link to the host router — the only interface in an input-ACCEPT zone */
	{ "host", "wan" },       /* device host: the OMCI IP host on the PON side (omcid configures it) */
	{ "host6", "wan" },      /* @host: its IPv6 alias (omcid's IPv6 host ME) */
	{ "mgmt", "wan" },       /* @host: the operator management VLAN's DHCP client, while config_onu has it */
};
static const u32 omng_fw_nhomes = ARRAY_LEN(omng_fw_homes);
const u16 omng_fw_ports[OMNG_FW_NPORTS] = { 22, 80, 443 };

/* ------------------------------------------------------------------------------------------------------ model helpers */
static const char *opt1(const ucf_sec *s, const char *name)      /* an option's first value, NULL if absent */
{
	const ucf_opt *o = ucf_find_opt(s, name);
	return o && o->vals ? o->vals->v : NULL;
}

static bool sec_enabled(const ucf_sec *s)
{
	const char *e = opt1(s, "enabled");
	return !e || !(str_eq(e, "0") || str_eq(e, "no") || str_eq(e, "off") || str_eq(e, "false"));
}

static const ucf_sec *iface_sec(const ucf_pkg *net, const char *name)
{
	if (!net || !name || !*name) return NULL;
	for (const ucf_sec *s = net->secs; s; s = s->next)
		if (str_eq(s->type, "interface") && str_eq(s->name, name)) return s;
	return NULL;
}

/* the n-th zone section (config order) and its "@zone[n]" reference */
static const ucf_sec *zone_by_name(const ucf_pkg *fw, const char *name, u32 *idx)
{
	u32 i = 0;
	for (const ucf_sec *s = fw ? fw->secs : NULL; s; s = s->next) {
		if (!str_eq(s->type, "zone")) continue;
		if (str_eq(opt1(s, "name"), name)) { if (idx) *idx = i; return s; }
		i++;
	}
	return NULL;
}

/* every word of every value of option `name` (fw4 PARSE_LIST: a value is split on blanks), one callback each; stops on true */
typedef bool (*word_fn)(const char *w, u32 n, void *ctx);
static bool each_word(const ucf_sec *s, const char *name, word_fn fn, void *ctx)
{
	const ucf_opt *o = ucf_find_opt(s, name);
	for (const ucf_val *v = o ? o->vals : NULL; v; v = v->next) {
		const char *p = v->v;
		while (*p) {
			while (*p == ' ' || *p == '\t' || *p == '\n') p++;
			const char *b = p;
			while (*p && *p != ' ' && *p != '\t' && *p != '\n') p++;
			if (p > b && fn(b, (u32)(p - b), ctx)) return true;
		}
	}
	return false;
}

struct word_eq { const char *want; };
static bool w_eq(const char *w, u32 n, void *ctx)
{
	const char *want = ((struct word_eq *)ctx)->want;
	if (*w == '!') { w++; n--; }
	return strlen(want) == n && !memcmp(w, want, n);
}
static bool zone_lists(const ucf_sec *z, const char *iface)
{
	struct word_eq c = { iface };
	return z && each_word(z, "network", w_eq, &c);
}
static bool any_zone_lists(const ucf_pkg *fw, const char *iface)
{
	for (const ucf_sec *s = fw ? fw->secs : NULL; s; s = s->next)
		if (str_eq(s->type, "zone") && zone_lists(s, iface)) return true;
	return false;
}

/* ------------------------------------------------------------------------------------------------------------- plan */
static const struct omng_fw_home *home_of(const char *iface)
{
	for (u32 i = 0; i < omng_fw_nhomes; i++)
		if (str_eq(omng_fw_homes[i].iface, iface)) return &omng_fw_homes[i];
	return NULL;
}

static bool in_scope(const char *only, const char *iface) { return !only || str_eq(only, iface); }

/* the desired network list of one stock zone (lan or wan): built word by word, then compared with what the zone holds */
#define ZW 24
struct zlist { u32 n; char w[ZW][64]; bool overflow; };
static void zl_add(struct zlist *l, const char *w, u32 n)
{
	if (l->n == ZW || n >= sizeof l->w[0]) { l->overflow = true; return; }
	memcpy(l->w[l->n], w, n);
	l->w[l->n][n] = 0;
	l->n++;
}
static bool zl_has(const struct zlist *l, const char *w)
{
	for (u32 i = 0; i < l->n; i++) if (str_eq(l->w[i][0] == '!' ? l->w[i] + 1 : l->w[i], w)) return true;
	return false;
}

struct zbuild { struct zlist *out; const ucf_pkg *fw, *net; const char *zname, *only; struct omng_fw_plan *p; strbuf *done; };
static bool zb_word(const char *w, u32 n, void *ctx)
{
	struct zbuild *b = ctx;
	char name[64];
	const char *nm = w;
	u32 nn = n;
	if (*nm == '!') { nm++; nn--; }
	if (nn >= sizeof name) { zl_add(b->out, w, n); return false; }        /* not a name of ours: kept as it is */
	memcpy(name, nm, nn);
	name[nn] = 0;
	const struct omng_fw_home *h = home_of(name);
	if (!iface_sec(b->net, name) && (!b->only || str_eq(b->only, name))) {
		/* rule 1: a stale entry (stock's lan / wan / wan6, a deleted mgmt) */
		sb_printf(b->done, "zone %s no longer lists %s (no such interface). ", b->zname, name);
		return false;
	}
	if (h && in_scope(b->only, name) && !str_eq(h->zone, b->zname)) {
		/* rule 3: ours, in the other stock zone too */
		const ucf_sec *hz = zone_by_name(b->fw, h->zone, NULL);
		if (hz && zone_lists(hz, name)) {
			sb_printf(b->done, "zone %s no longer lists %s (its zone is %s). ", b->zname, name, h->zone);
			return false;
		}
	}
	if (!zl_has(b->out, name)) zl_add(b->out, w, n);                      /* a duplicate entry is dropped */
	return false;
}

static int push(struct omng_fw_op *ops, u32 *n, u32 cap, enum omng_fw_opk op, const char *sec, const char *opt, const char *val)
{
	if (*n == cap) return -E2BIG;
	struct omng_fw_op *o = &ops[(*n)++];
	o->op = op;
	if (strlcpy(o->sec, sec, sizeof o->sec) >= sizeof o->sec || strlcpy(o->opt, opt ? opt : "", sizeof o->opt) >= sizeof o->opt
	    || strlcpy(o->val, val ? val : "", sizeof o->val) >= sizeof o->val)
		return -E2BIG;
	return 0;
}

/* the zone's current entries exactly as stored (each value one entry) vs the desired list: equal = no op */
static bool same_list(const ucf_sec *z, const struct zlist *l)
{
	const ucf_opt *o = ucf_find_opt(z, "network");
	u32 i = 0;
	if (!o) return l->n == 0;
	if (!o->is_list && l->n) return false;           /* an `option network 'a b'` string is rewritten as a list */
	for (const ucf_val *v = o->vals; v; v = v->next, i++)
		if (i >= l->n || !str_eq(v->v, l->w[i])) return false;
	return i == l->n;
}

/* the ops turning the zone's stored list into `want`: a list that only loses entries and gains some at its end keeps its
 * place in the section (DEL_LIST / ADD_LIST, as LuCI edits it); anything else (an `option network 'a b'` string, a
 * duplicate) is rewritten whole (DELETE + ADD_LIST) */
static int list_ops(struct omng_fw_plan *p, const char *ref, const ucf_sec *z, const struct zlist *want)
{
	const ucf_opt *o = ucf_find_opt(z, "network");
	bool simple = o && o->is_list;
	u32 kept = 0;
	for (const ucf_val *v = o ? o->vals : NULL; simple && v; v = v->next) {
		for (const ucf_val *u = v->next; u; u = u->next) if (str_eq(u->v, v->v)) simple = false;
		bool in = false;
		for (u32 i = 0; i < want->n; i++) if (str_eq(want->w[i], v->v)) in = true;
		if (!in) continue;
		if (kept >= want->n || !str_eq(want->w[kept], v->v)) simple = false;
		kept++;
	}
	int rc;
	if (!simple) {
		if (o && (rc = push(p->fw, &p->nfw, OMNG_FW_OPS, OMNG_FW_DELETE, ref, "network", NULL))) return rc;
		kept = 0;
	} else {
		for (const ucf_val *v = o->vals; v; v = v->next) {
			bool in = false;
			for (u32 i = 0; i < want->n; i++) if (str_eq(want->w[i], v->v)) in = true;
			if (!in && (rc = push(p->fw, &p->nfw, OMNG_FW_OPS, OMNG_FW_DEL_LIST, ref, "network", v->v))) return rc;
		}
	}
	for (u32 i = kept; i < want->n; i++)
		if ((rc = push(p->fw, &p->nfw, OMNG_FW_OPS, OMNG_FW_ADD_LIST, ref, "network", want->w[i]))) return rc;
	return 0;
}

int omng_fw_plan(const ucf_pkg *fw, const ucf_pkg *net, const char *only, struct omng_fw_plan *p)
{
	char doneb[sizeof p->done], whyb[sizeof p->why];
	strbuf done, why;
	memset(p, 0, sizeof *p);
	sb_init(&done, doneb, sizeof doneb);
	sb_init(&why, whyb, sizeof whyb);
	int rc = 0;
	if (!fw || !net) {
		sb_puts(&why, fw ? "the network configuration cannot be read" : "the firewall configuration cannot be read");
		goto out;
	}
	static const char *const stock[2] = { "lan", "wan" };
	struct zlist want[2];
	const ucf_sec *z[2];
	u32 zi[2] = { 0, 0 };
	for (u32 k = 0; k < 2; k++) {
		memset(&want[k], 0, sizeof want[k]);
		z[k] = zone_by_name(fw, stock[k], &zi[k]);
		if (!z[k]) continue;
		struct zbuild b = { &want[k], fw, net, stock[k], only, p, &done };
		each_word(z[k], "network", zb_word, &b);
	}
	for (u32 i = 0; i < omng_fw_nhomes; i++) {                      /* rule 2: ours, listed by no zone -> its home zone */
		const struct omng_fw_home *h = &omng_fw_homes[i];
		if (!in_scope(only, h->iface) || !iface_sec(net, h->iface)) continue;
		u32 k = str_eq(h->zone, "lan") ? 0 : 1;
		if (!z[k]) {
			sb_printf(&why, "interface %s: there is no firewall zone %s. ", h->iface, h->zone);
			continue;
		}
		if (zl_has(&want[k], h->iface)) continue;
		if (any_zone_lists(fw, h->iface)) continue;
		zl_add(&want[k], h->iface, (u32)strlen(h->iface));
		sb_printf(&done, "zone %s lists %s. ", h->zone, h->iface);
	}
	for (u32 k = 0; k < 2; k++) {
		if (!z[k]) continue;
		if (want[k].overflow) { rc = -E2BIG; goto out; }
		if (same_list(z[k], &want[k])) continue;
		char ref[24];
		snprintf(ref, sizeof ref, "@zone[%u]", zi[k]);
		if ((rc = list_ops(p, ref, z[k], &want[k]))) goto out;
	}
	for (u32 i = 0; i < omng_fw_nhomes; i++) {                      /* rule 4: the interface-side zone, once a list has it */
		const struct omng_fw_home *h = &omng_fw_homes[i];
		const ucf_sec *s = iface_sec(net, h->iface);
		const char *iz = s ? opt1(s, "zone") : NULL;
		if (!in_scope(only, h->iface) || !iz) continue;
		bool listed = false;
		for (u32 k = 0; k < 2; k++) if (z[k] && zl_has(&want[k], h->iface)) listed = true;
		for (const ucf_sec *t = fw->secs; t; t = t->next)
			if (str_eq(t->type, "zone") && t != z[0] && t != z[1] && zone_lists(t, h->iface)) listed = true;
		if (!listed) {
			sb_printf(&why, "interface %s keeps its option zone '%s': no zone lists it. ", h->iface, iz);
			continue;
		}
		if ((rc = push(p->net, &p->nnet, ARRAY_LEN(p->net), OMNG_FW_DELETE, h->iface, "zone", NULL))) goto out;
		sb_printf(&done, "interface %s no longer names its zone itself (was '%s'). ", h->iface, iz);
	}
out:
	if (rc) p->nfw = p->nnet = 0;
	strlcpy(p->done, rc ? "" : doneb, sizeof p->done);
	strlcpy(p->why, rc ? "the firewall zones hold more entries than this tool edits" : whyb, sizeof p->why);
	/* trim the last blank */
	for (char *s = p->done; *s; s++) if (s[1] == 0 && *s == ' ') *s = 0;
	for (char *s = p->why; *s; s++) if (s[1] == 0 && *s == ' ') *s = 0;
	return rc;
}

/* --------------------------------------------------------------------------------------------------------- reachability */
/* an interface's device: `device`, an `@other` alias resolved (at most 4 levels) */
static const char *iface_device(const ucf_pkg *net, const ucf_sec *s)
{
	for (int d = 0; s && d < 5; d++) {
		const char *dev = opt1(s, "device");
		if (!dev) dev = opt1(s, "ifname");                          /* a pre-device config: netifd still reads it */
		if (!dev || dev[0] != '@') return dev;
		s = iface_sec(net, dev + 1);
	}
	return NULL;
}

/* does zone z reach device dev: one of its listed networks (or one naming z itself, legacy) has that device, or its `device`
 * option names it */
struct zdev { const ucf_pkg *net; const char *dev; };
static bool w_dev(const char *w, u32 n, void *ctx)
{
	struct zdev *c = ctx;
	char name[64];
	if (*w == '!') return false;                     /* an inverted entry matches every OTHER device: not modelled as a member */
	if (n >= sizeof name) return false;
	memcpy(name, w, n);
	name[n] = 0;
	return str_eq(iface_device(c->net, iface_sec(c->net, name)), c->dev);
}
static bool w_rawdev(const char *w, u32 n, void *ctx)
{
	const char *dev = ((struct zdev *)ctx)->dev;
	return strlen(dev) == n && !memcmp(w, dev, n);
}
static bool zone_has_dev(const ucf_pkg *net, const ucf_sec *z, const char *dev)
{
	struct zdev c = { net, dev };
	if (each_word(z, "network", w_dev, &c) || each_word(z, "device", w_rawdev, &c)) return true;
	const char *zn = opt1(z, "name");
	for (const ucf_sec *s = net->secs; s; s = s->next)          /* netifd's data.zone: fw4 adds the interface to that zone */
		if (str_eq(s->type, "interface") && zn && str_eq(opt1(s, "zone"), zn) && str_eq(iface_device(net, s), dev)) return true;
	return false;
}

static bool lc_eq(const char *a, const char *b)                     /* ASCII case-insensitive */
{
	if (!a || !b) return false;
	for (; *a && *b; a++, b++) {
		char x = *a, y = *b;
		if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
		if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
		if (x != y) return false;
	}
	return *a == *b;
}

struct pm { u16 port; bool hit, neg; };
static bool w_port(const char *w, u32 n, void *ctx)
{
	struct pm *c = ctx;
	char t[32];
	if (n >= sizeof t) return false;
	memcpy(t, w, n);
	t[n] = 0;
	const char *s = t;
	if (*s == '!') { c->neg = true; s++; }
	u32 lo = 0, hi = 0;
	char *e;
	lo = (u32)strtoul(s, &e, 10);
	hi = lo;
	if (*e == '-' || *e == ':') hi = (u32)strtoul(e + 1, &e, 10);
	if (*e) { c->neg = true; return false; }                         /* a service name (ssh, http …): not modelled */
	if (c->port >= lo && c->port <= hi) c->hit = true;
	return false;
}
struct proto_m { bool tcp; };
static bool w_proto(const char *w, u32 n, void *ctx)
{
	char t[16];
	if (n >= sizeof t) return false;
	memcpy(t, w, n);
	t[n] = 0;
	if (lc_eq(t, "tcp") || lc_eq(t, "tcpudp") || lc_eq(t, "all") || lc_eq(t, "any") || str_eq(t, "6"))
		((struct proto_m *)ctx)->tcp = true;
	return false;
}

/* the options of a rule the model evaluates; any other match option makes the rule CONDITIONAL */
static bool rule_conditional(const ucf_sec *s)
{
	static const char *const known[] = { "name", "src", "dest", "proto", "dest_port", "target", "enabled", "counter", "log",
					     "log_limit", "family" };
	for (const ucf_opt *o = s->opts; o; o = o->next) {
		bool k = false;
		for (u32 i = 0; i < ARRAY_LEN(known); i++) if (str_eq(o->name, known[i])) k = true;
		if (!k) return true;
		if (str_eq(o->name, "family") && o->vals && !lc_eq(o->vals->v, "any")) return true;   /* one family only */
	}
	return false;
}

/* one rule, port P, TCP: -1 no match, 0 drop/reject, 1 accept; *cond = the match carries something not evaluated */
static int rule_verdict(const ucf_sec *s, u16 port, bool *cond)
{
	if (ucf_find_opt(s, "dest")) return -1;                          /* a forward rule, not input */
	struct proto_m pr = { false };
	if (ucf_find_opt(s, "proto")) each_word(s, "proto", w_proto, &pr); else pr.tcp = true;   /* fw4 default tcpudp */
	if (!pr.tcp) return -1;
	struct pm pm = { port, false, false };
	if (ucf_find_opt(s, "dest_port")) {
		each_word(s, "dest_port", w_port, &pm);
		if (!pm.hit && !pm.neg) return -1;
	} else
		pm.hit = true;
	*cond = rule_conditional(s) || pm.neg;
	const char *t = opt1(s, "target");
	if (lc_eq(t, "accept")) return 1;
	if (lc_eq(t, "reject") || lc_eq(t, "drop")) return 0;
	return -1;                                                     /* mark / dscp / helper / notrack / none: decides nothing */
}

static u8 port_verdict(const ucf_pkg *fw, const ucf_sec *zone, u16 port)
{
	const char *zn = zone ? opt1(zone, "name") : NULL;
	bool some = false;
	/* fw4 chain input: the src '*' rules, then the zone's chain (its rules in order) */
	for (int phase = 0; phase < 2; phase++) {
		if (phase == 1 && !zn) break;
		for (const ucf_sec *s = fw->secs; s; s = s->next) {
			if (!str_eq(s->type, "rule") || !sec_enabled(s)) continue;
			const char *src = opt1(s, "src");
			if (phase == 0 ? !str_eq(src, "*") : !str_eq(src, zn)) continue;
			bool cond = false;
			int v = rule_verdict(s, port, &cond);
			if (v < 0) continue;
			if (v == 1 && !cond) return OMNG_FW_OPEN;
			if (v == 1) { some = true; continue; }
			if (!cond) return some ? OMNG_FW_OPEN_SOME : OMNG_FW_CLOSED;
		}
	}
	if (zn) {                                                      /* the zone's port redirections to this host */
		for (const ucf_sec *s = fw->secs; s; s = s->next) {
			if (!str_eq(s->type, "redirect") || !sec_enabled(s) || !str_eq(opt1(s, "src"), zn)) continue;
			const char *t = opt1(s, "target");
			if (t && !lc_eq(t, "dnat")) continue;
			if (ucf_find_opt(s, "dest_ip")) continue;              /* to another host: not this module's port */
			struct pm pm = { port, false, false };
			each_word(s, ucf_find_opt(s, "dest_port") ? "dest_port" : "src_dport", w_port, &pm);
			if (pm.hit) some = true;
		}
	}
	const char *pol = zone ? opt1(zone, "input") : NULL;
	if (!pol) {
		const ucf_sec *d = NULL;
		for (const ucf_sec *s = fw->secs; s; s = s->next) if (str_eq(s->type, "defaults")) { d = s; break; }
		pol = d ? opt1(d, "input") : NULL;
	}
	if (lc_eq(pol, "accept")) return OMNG_FW_OPEN;                  /* fw4's built-in default is drop */
	return some ? OMNG_FW_OPEN_SOME : OMNG_FW_CLOSED;
}

void omng_fw_reach_compute(const ucf_pkg *fw, const ucf_pkg *net, bool fw_enabled, struct omng_fw_reach *r)
{
	memset(r, 0, sizeof *r);
	r->fw_enabled = fw_enabled;
	r->fw_read = fw != NULL;
	if (!net) return;
	for (const ucf_sec *s = net->secs; s && r->n < OMNG_FW_MAXIF; s = s->next) {
		if (!str_eq(s->type, "interface") || str_eq(s->name, "loopback")) continue;
		const char *dev = iface_device(net, s);
		if (str_eq(dev, "lo")) continue;
		struct omng_fw_reach_if *e = &r->ifs[r->n++];
		strlcpy(e->iface, s->name, sizeof e->iface);
		strlcpy(e->device, dev ? dev : "", sizeof e->device);
		const ucf_sec *zone = NULL;
		for (const ucf_sec *z = fw ? fw->secs : NULL; z && dev; z = z->next)
			if (str_eq(z->type, "zone") && sec_enabled(z) && zone_has_dev(net, z, dev)) { zone = z; break; }
		if (zone) strlcpy(e->zone, opt1(zone, "name") ? opt1(zone, "name") : "", sizeof e->zone);
		for (u32 k = 0; k < OMNG_FW_NPORTS; k++)
			e->port[k] = !fw_enabled ? OMNG_FW_OPEN : !fw ? OMNG_FW_CLOSED : !dev ? OMNG_FW_CLOSED
				   : port_verdict(fw, zone, omng_fw_ports[k]);
	}
}

static const char *const port_word[OMNG_FW_NPORTS] = { "ssh", "http", "https" };
static const char *const verdict_word[3] = { "closed", "open", "some sources" };

static void entry_text(const struct omng_fw_reach_if *e, strbuf *sb)
{
	u32 open = 0, some = 0;
	for (u32 k = 0; k < OMNG_FW_NPORTS; k++) { open += e->port[k] == OMNG_FW_OPEN; some += e->port[k] == OMNG_FW_OPEN_SOME; }
	sb_puts(sb, e->iface);
	sb_puts(sb, " (");
	if (e->zone[0]) sb_printf(sb, "%s zone", e->zone); else sb_puts(sb, "no zone");
	if (open + some < OMNG_FW_NPORTS || some) {
		bool first = true;
		for (u32 k = 0; k < OMNG_FW_NPORTS; k++) {
			if (e->port[k] == OMNG_FW_CLOSED) continue;
			sb_printf(sb, "%s%s%s", first ? "; " : ", ", port_word[k], e->port[k] == OMNG_FW_OPEN_SOME ? " from some sources" : "");
			first = false;
		}
		if (first) sb_puts(sb, "; closed");
	}
	sb_putc(sb, ')');
}

void omng_fw_reach_text(const struct omng_fw_reach *r, strbuf *sb)
{
	if (!r->fw_read) { sb_puts(sb, "reachable from: unknown (the firewall configuration cannot be read)"); return; }
	if (!r->fw_enabled) { sb_puts(sb, "reachable from: every interface (the firewall service is disabled)"); return; }
	u32 nopen = 0;
	sb_puts(sb, "reachable from: ");
	for (u32 i = 0; i < r->n; i++) {
		const struct omng_fw_reach_if *e = &r->ifs[i];
		bool any = false;
		for (u32 k = 0; k < OMNG_FW_NPORTS; k++) any |= e->port[k] != OMNG_FW_CLOSED;
		if (!any) continue;
		if (nopen++) sb_puts(sb, ", ");
		entry_text(e, sb);
	}
	if (!nopen) sb_puts(sb, "no interface (ssh and the web interface are closed on every one)");
	else if (nopen == 1) sb_puts(sb, " only");
}

void omng_fw_reach_json(const struct omng_fw_reach *r, strbuf *sb)
{
	char tb[512];
	strbuf t;
	sb_init(&t, tb, sizeof tb);
	omng_fw_reach_text(r, &t);
	sb_puts(sb, "{\"firewall\":");
	omng_json_str(sb, !r->fw_read ? "unreadable" : r->fw_enabled ? "on" : "disabled");
	sb_puts(sb, ",\"reachable_from\":");
	omng_json_str(sb, sb_str(&t));
	sb_puts(sb, ",\"interfaces\":[");
	for (u32 i = 0; r->fw_read && i < r->n; i++) {
		const struct omng_fw_reach_if *e = &r->ifs[i];
		sb_puts(sb, i ? ",{\"interface\":" : "{\"interface\":");
		omng_json_str(sb, e->iface);
		sb_puts(sb, ",\"device\":");
		omng_json_str(sb, e->device);
		sb_puts(sb, ",\"zone\":");
		omng_json_str(sb, e->zone);
		for (u32 k = 0; k < OMNG_FW_NPORTS; k++) {
			sb_printf(sb, ",\"%s\":", port_word[k]);
			omng_json_str(sb, verdict_word[e->port[k]]);
		}
		sb_putc(sb, '}');
	}
	sb_puts(sb, "]}");
}
