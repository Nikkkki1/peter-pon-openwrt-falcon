/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "../common/omng_paths.h"
#include "../common/omng_release.h"
#include "io/io.h"
#include "arena/arena.h"
#include "parse/parse.h"
#include "proc/proc.h"
#include "ucf/ucf.h"
#include "../common/omng_status.h"
#include "../common/omng_ubus.h"
#include "../common/gpon_keys.h"
#include "../common/gpon_keys_facts.h"   /* the facts of a key — config_onu key_facts prints the same */
#include "../common/omng_service.h"      /* service:NAME — config_onu service_state prints the same */
#include "ag_verbs.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

static struct ag_fbuf g_doc[6];

static struct jv doc(u32 slot, const char *rel)
{
	return jv_file_grow(ag_p(rel), &g_doc[slot]);
}

static bool doc_live(struct jv d)
{
	return d.n && ag_pid_alive(jv_get_s64(d, "pid", 0));
}

#define RSSI_MW_DIV 131072.0
const char *ag_rx_mw(struct jv sfp, struct jv mon, double *mw)
{
	s64 d4 = doc_live(sfp) ? jv_get_s64(sfp, "sfp_i2c.ddm.raw.4", -1) : -1;
	s64 raw = doc_live(mon) ? jv_get_s64(mon, "monitor.optic.rx_power_raw", -1) : -1;
	if (d4 > 1) { *mw = (double)d4 / 10000.0; return "sfp_i2c"; }
	if (raw > 0) { *mw = (double)raw / RSSI_MW_DIV; return "monitor"; }
	return NULL;
}

/* a power in mW as dBm, 1 decimal rounded half away from zero (the assistant's round1); null when there is no reading */
void ag_put_dbm(strbuf *sb, double mw, bool have)
{
	if (!have || !(mw > 0.0)) { sb_puts(sb, "null"); return; }
	double d = 10.0 * log10(mw);
	sb_printf(sb, "%.1f", (d < 0 ? -1.0 : 1.0) * floor(fabs(d) * 10.0 + 0.5) / 10.0);
}

static void put_num_or_null(strbuf *sb, struct jv d, const char *path)
{
	struct jv v;
	s64 x;
	if (jv_get(d, path, &v) && jv_s64(v, &x)) sb_printf(sb, "%lld", (long long)x);
	else sb_puts(sb, "null");
}

static void put_val_or_null(strbuf *sb, struct jv d, const char *path)
{
	struct jv v;
	if (d.n && jv_get(d, path, &v)) jv_put(sb, v);
	else sb_puts(sb, "null");
}

/* the booting slot: U-Boot names the booting partition "linux" and the other "image0" / "image1" (the flash map) */
static const char *booted_slot(void)
{
	static char m[2048];
	if (io_read_file(ag_p("/proc/mtd"), m, sizeof m) <= 0) return NULL;
	if (strstr(m, "\"image1\"")) return "image0";
	if (strstr(m, "\"image0\"")) return "image1";
	return NULL;
}

static s64 meminfo_kb(const char *key)
{
	static char m[4096];
	if (io_read_file(ag_p("/proc/meminfo"), m, sizeof m) <= 0) return -1;
	char *p = strstr(m, key);
	if (!p) return -1;
	p += strlen(key);
	while (*p == ' ' || *p == ':') p++;
	return strtoll(p, NULL, 10);
}

/* ---------------------------------------------------------------------------------------------------- services digest */
#define SVC_MAX  16u
#define PAIR_MAX 16u
#define GEM_MAX  16u

static bool jv_same(struct jv a, struct jv b)
{
	return a.n == b.n && (!a.n || !memcmp(a.p, b.p, a.n));
}

struct vpair { struct jv r, o; bool up, down; };

/* the pairs of one direction's list into pr[]: true when one was left out (PAIR_MAX) */
static bool add_pairs(struct jv svc, const char *member, bool up, struct vpair *pr, u32 *np)
{
	struct jv arr, el, r, o;
	struct jit it;
	bool cut = false;
	if (!jv_get(svc, member, &arr) || !jit_start(arr, &it)) return false;
	while (jit_next(&it, NULL, &el)) {
		if (!jv_get(el, "router_vid", &r)) r = (struct jv){ NULL, 0 };
		if (!jv_get(el, "olt_vid", &o)) o = (struct jv){ NULL, 0 };
		u32 k;
		for (k = 0; k < *np && !(jv_same(pr[k].r, r) && jv_same(pr[k].o, o)); k++) {}
		if (k == *np) {
			if (*np == PAIR_MAX) { cut = true; continue; }
			pr[k] = (struct vpair){ r, o, false, false };
			(*np)++;
		}
		if (up) pr[k].up = true; else pr[k].down = true;
	}
	return cut;
}

/* the services member's list (and *cut); false when the map has no services[] */
static bool put_services(strbuf *sb, struct jv sm, bool *cut)
{
	struct jv arr, svc, v;
	struct jit it;
	*cut = false;
	if (!sm.n || !jv_get(sm, "services", &arr) || !jit_start(arr, &it)) return false;
	sb_putc(sb, '[');
	u32 n = 0;
	while (jit_next(&it, NULL, &svc)) {
		if (n == SVC_MAX) { *cut = true; break; }
		if (n++) sb_putc(sb, ',');
		sb_puts(sb, "{\"id\":");
		put_val_or_null(sb, svc, "id");
		sb_puts(sb, ",\"role\":");
		put_val_or_null(sb, svc, "role");
		sb_puts(sb, ",\"purpose\":");
		put_val_or_null(sb, svc, "purpose");
		sb_puts(sb, ",\"delivered\":");
		put_val_or_null(sb, svc, "delivered");
		/* a multicast service's frames toward the router (seen | not_seen | unknown; null otherwise) —
		 * `delivered` is the set-up's, not the frames' */
		sb_puts(sb, ",\"traffic\":");
		put_val_or_null(sb, svc, "traffic.state");
		sb_puts(sb, ",\"why\":");
		put_val_or_null(sb, svc, "why");
		sb_puts(sb, ",\"reason\":");
		put_val_or_null(sb, svc, "reason");
		/* (the three members an owner's choice keys on, by name: a member the map gains later stays in the map) */
		sb_puts(sb, ",\"delivery\":");
		if (jv_get(svc, "delivery", &v) && jv_is(v, '{')) {
			sb_puts(sb, "{\"choice\":");
			put_val_or_null(sb, v, "choice");
			sb_puts(sb, ",\"by\":");
			put_val_or_null(sb, v, "by");
			sb_puts(sb, ",\"olt_vid\":");
			put_val_or_null(sb, v, "olt_vid");
			sb_putc(sb, '}');
		} else sb_puts(sb, "null");
		struct vpair pr[PAIR_MAX];
		u32 np = 0;
		if (add_pairs(svc, "us", true, pr, &np)) *cut = true;
		if (add_pairs(svc, "ds", false, pr, &np)) *cut = true;
		sb_puts(sb, ",\"vlans\":[");
		for (u32 k = 0; k < np; k++) {
			sb_puts(sb, k ? ",{\"router\":" : "{\"router\":");
			jv_put(sb, pr[k].r);
			sb_puts(sb, ",\"olt\":");
			jv_put(sb, pr[k].o);
			sb_printf(sb, ",\"dir\":\"%s\"}", pr[k].up && pr[k].down ? "both" : pr[k].up ? "up" : "down");
		}
		sb_puts(sb, "],\"gems\":[");
		struct jit g;
		struct jv gp;
		u32 ng = 0;
		if (jv_get(svc, "gem_ports", &v) && jit_start(v, &g))
			while (jit_next(&g, NULL, &gp)) {
				if (ng == GEM_MAX) { *cut = true; break; }
				sb_puts(sb, ng++ ? ",{\"gem\":" : "{\"gem\":");
				put_val_or_null(sb, gp, "id");
				sb_puts(sb, ",\"alloc_id\":");
				put_val_or_null(sb, gp, "tcont.alloc_id");
				sb_puts(sb, ",\"dir\":");
				put_val_or_null(sb, gp, "direction");
				sb_puts(sb, ",\"up_limit\":");
				put_val_or_null(sb, gp, "rate_up.pir");
				sb_puts(sb, ",\"up_limit_kbps\":");
				put_val_or_null(sb, gp, "rate_up.pir_kbps");
				sb_putc(sb, '}');
			}
		sb_puts(sb, "]}");
	}
	sb_putc(sb, ']');
	return true;
}


/* ---------------------------------------------------------------------------------------------------------------- state */
int ag_state(int argc, char **argv)
{
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	bool json = a.json, full = ag_flag(&a, "--full");
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "state: unknown argument %s", a.pos[0]);
	struct jv mon = doc(0, AG_D_MONITOR), ev = doc(1, AG_D_EVENTS), om = doc(2, AG_D_OMCID), sm = doc(3, AG_D_SVCMAP),
		  pw = doc(4, AG_D_PONWATCH), sfp = doc(5, AG_D_SFP), v;
	static char ob[48 * 1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	char rev[64], boot[48], tmp[128];
	omng_release_get(ag_p(OMNG_RELEASE), "PETERPON_REVISION", rev, sizeof rev);
	ag_boot_id(boot, sizeof boot);
	boot[8] = 0;
	u64 up = ag_uptime_ms();
	const char *slot = booted_slot();

	ag_json_head(&sb, true, "state");
	ag_json_clock(&sb);
	sb_puts(&sb, ",\"unit\":{\"revision\":");
	if (rev[0]) omng_json_str(&sb, rev); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"slot\":");
	if (slot) omng_json_str(&sb, slot); else sb_puts(&sb, "null");
	sb_printf(&sb, ",\"uptime_s\":%llu,\"boot\":", (unsigned long long)(up / 1000u));
	omng_json_str(&sb, boot);
	sb_puts(&sb, "}");

	/* the PON line: the monitor's PLOAM / LOS (1-s tick), omci_ngd's timeline for when and how often O5 was left */
	bool mon_ok = doc_live(mon), ev_ok = doc_live(ev);
	sb_puts(&sb, ",\"pon\":{\"ploam\":");
	if (mon_ok) put_num_or_null(&sb, mon, "monitor.ploam.state");
	else if (ev_ok) put_num_or_null(&sb, ev, "ngd_events.ploam_state.current");
	else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"previous\":");
	if (mon_ok) put_num_or_null(&sb, mon, "monitor.ploam.previous"); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"since_s\":");
	s64 since = ev_ok ? jv_get_s64(ev, "ngd_events.ploam_state.since_ms", -1) : -1;
	if (since >= 0 && (u64)since <= up) sb_printf(&sb, "%llu", (unsigned long long)((up - (u64)since) / 1000u));
	else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"los\":");
	if (mon_ok) put_val_or_null(&sb, mon, "monitor.optic.los"); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"o5_losses\":");
	if (pw.n && ag_pid_alive(jv_get_s64(pw, "pid", 0))) put_num_or_null(&sb, pw, "o5_losses");
	else if (ev_ok && jv_get(ev, "ngd_events.timeline", &v)) {
		struct jit it;
		struct jv e;
		u32 n = 0;
		if (jit_start(v, &it))
			while (jit_next(&it, NULL, &e))
				if (jv_get_s64(e, "previous", -1) == 5 && jv_get_s64(e, "state", -1) != 5) n++;
		sb_printf(&sb, "%u", n);
	} else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"rx_dbm\":");
	double rx_mw = 0;
	const char *rx_src = ag_rx_mw(sfp, mon, &rx_mw);
	ag_put_dbm(&sb, rx_mw, rx_src != NULL);
	sb_puts(&sb, ",\"rx_source\":");
	if (rx_src) omng_json_str(&sb, rx_src); else sb_puts(&sb, "null");
	sb_puts(&sb, "}");

	/* omcid: its document is the running omcid's only when its envelope pid is alive */
	s64 opid = ag_pid_of("omcid");
	bool om_ok = om.n && jv_get_s64(om, "pid", 0) == opid && opid > 0;
	sb_printf(&sb, ",\"omcid\":{\"running\":%s,\"pid\":", opid > 0 ? "true" : "false");
	if (opid > 0) sb_printf(&sb, "%lld", (long long)opid); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"document\":");
	sb_puts(&sb, om.n ? (om_ok ? "\"current\"" : "\"stale\"") : "null");
	sb_puts(&sb, ",\"start\":");
	put_val_or_null(&sb, om_ok ? om : (struct jv){ NULL, 0 }, "omcid.start.kind");
	sb_puts(&sb, ",\"omcc_version\":");
	put_val_or_null(&sb, om, "omcid.omcc_version.value");
	sb_puts(&sb, ",\"mib\":{\"template\":");
	put_val_or_null(&sb, om, "omcid.mib.template");
	sb_puts(&sb, ",\"loaded\":");
	put_val_or_null(&sb, om, "omcid.mib.loaded");
	sb_puts(&sb, ",\"error\":");
	put_val_or_null(&sb, om, "omcid.mib.error");
	sb_puts(&sb, ",\"gen\":");
	put_val_or_null(&sb, om, "omcid.mib_state.gen");
	sb_puts(&sb, ",\"mes\":");
	put_val_or_null(&sb, om, "omcid.mib_state.me_count");
	sb_puts(&sb, ",\"resets_olt\":");
	put_val_or_null(&sb, om, "omcid.mib_state.resets.olt");
	sb_puts(&sb, ",\"last_reset\":");
	put_val_or_null(&sb, om, "omcid.mib_state.last_reset");
	sb_puts(&sb, "},\"olt\":{\"vendor\":");
	if (jv_get_str(om, "omcid.olt.vendor_id", tmp, sizeof tmp) && tmp[0]) omng_json_str(&sb, tmp); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"known\":");
	put_val_or_null(&sb, om, "omcid.olt.known");
	sb_puts(&sb, "},\"reregistrations\":");
	put_val_or_null(&sb, om, "omcid.reregistrations.count");
	sb_puts(&sb, "}");

	/* the services as omcid compiled them (its Service Map: every service's delivery verdict is in the document,
	 * `get doc:service_map`) — the engine's last tick that stood here is gone with the engine */
	sb_puts(&sb, ",\"services\":{\"document\":");
	sb_puts(&sb, sm.n ? (opid > 0 && jv_get_s64(sm, "pid", 0) == opid ? "\"current\"" : "\"stale\"") : "null");
	sb_puts(&sb, ",\"router_point\":");
	put_val_or_null(&sb, sm, "router_point");
	sb_puts(&sb, ",\"conflicts\":");
	put_val_or_null(&sb, sm, "conflicts");
	sb_puts(&sb, ",\"td_unit\":");
	put_val_or_null(&sb, sm, "td_unit");
	bool svc_cut = false;
	sb_puts(&sb, ",\"list\":");
	if (!put_services(&sb, sm, &svc_cut)) sb_puts(&sb, "null");
	sb_printf(&sb, ",\"cut\":%s", svc_cut ? "true" : "false");
	sb_puts(&sb, ",\"map\":\"omng agent get doc:service_map\"},\"assistant\":{\"report\":\"omci_assist --json\"}");

	/* the logger */
	bool pw_ok = pw.n && ag_pid_alive(jv_get_s64(pw, "pid", 0));
	struct stat st;
	/* the report's personal data and path from the logger's own document (the running logger's mode), never the UCI option:
	 * an option changed and not applied yet says the opposite of the file */
	char rp[200];
	const int pd = ag_report_of(pw, rp, sizeof rp);
	sb_printf(&sb, ",\"logger\":{\"running\":%s,\"personal_data\":\"%s\"", pw_ok ? "true" : "false", ag_pd_name(pd));
	sb_puts(&sb, ",\"pack_age_s\":");
	s64 pack_up = pw.n ? jv_get_s64(pw, "pack_up", -1) : -1;
	if (pack_up >= 0 && stat(ag_p(rp), &st) == 0 && up / 1000u >= (u64)pack_up)
		sb_printf(&sb, "%lld", (long long)(up / 1000u - (u64)pack_up));
	else sb_puts(&sb, "null");
	sb_puts(&sb, "}");

	s64 avail = meminfo_kb("MemAvailable");
	sb_puts(&sb, ",\"memory\":{\"avail_kb\":");
	if (avail >= 0) sb_printf(&sb, "%lld", (long long)avail); else sb_puts(&sb, "null");
	sb_puts(&sb, "}");

	static struct ag_fbuf op;
	struct jv o = jv_file_grow(ag_p(AG_OPEN), &op);
	sb_printf(&sb, ",\"agent\":{\"enabled\":%s,\"open\":", ag_enabled() ? "true" : "false");
	if (o.n && jv_get(o, "id", &v)) jv_put(&sb, v); else sb_puts(&sb, "null");
	sb_puts(&sb, "}");
	if (full) {
		sb_puts(&sb, ",\"documents\":[");
		DIR *d = opendir(ag_p(AG_RUN_DIR));
		bool first = true;
		if (d) {
			struct dirent *e;
			while ((e = readdir(d))) {
				size_t l = strlen(e->d_name);
				if (l < 6 || strcmp(e->d_name + l - 5, ".json")) continue;
				if (!first) sb_putc(&sb, ',');
				first = false;
				omng_json_strn(&sb, e->d_name, (u32)(l - 5));
			}
			closedir(d);
		}
		sb_puts(&sb, "]");
	}
	sb_puts(&sb, "}\n");
	if (json) return ag_out(&sb);
	/* the human form: the same values, one per line (the JSON is the reference) */
	static char hb[48 * 1024];
	strbuf h;
	sb_init(&h, hb, sizeof hb);
	struct jv s = jv_at(sb.buf, sb.buf + sb.len), sec, key, val;
	struct jit it, it2;
	if (jit_start(s, &it))
		while (jit_next(&it, &key, &sec)) {
			if (!jv_is(sec, '{')) continue;
			sb_putn(&h, key.p + 1, key.n - 2);
			sb_puts(&h, ":");
			struct jv rows = { NULL, 0 };
			if (jit_start(sec, &it2))
				while (jit_next(&it2, &key, &val)) {
					/* (the services' list: one line per service below the section's line, never cut) */
					if (key.n == 6 && !memcmp(key.p, "\"list\"", 6) && jv_is(val, '[')) { rows = val; continue; }
					sb_putc(&h, ' ');
					sb_putn(&h, key.p + 1, key.n - 2);
					sb_putc(&h, '=');
					sb_putn(&h, val.p, val.n > 200 ? 200 : val.n);
				}
			sb_putc(&h, '\n');
			struct jit ir;
			struct jv row;
			if (rows.n && jit_start(rows, &ir))
				while (jit_next(&ir, NULL, &row)) {
					sb_puts(&h, "  service ");
					sb_putn(&h, row.p, row.n);
					sb_putc(&h, '\n');
				}
		}
	return ag_out(&h);
}

/* ------------------------------------------------------------------------------------------------------------------ get */
static char g_val[64 * 1024];

/* uci:CFG[.SEC[.OPT]] */
static int get_uci(strbuf *sb, const char *spec)
{
	char b[256], *pkg, *sec, *opt, *val;
	char cd[300], sd[300];
	struct ucf_big big = {0};
	struct arena a;
	ucf_pkg p;
	if (strlcpy(b, spec, sizeof b) >= sizeof b || ucf_split_ptr(b, &pkg, &sec, &opt, &val) || val || !pkg ||
	    !ucf_valid_package(pkg)) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"not a UCI path (uci:CONFIG[.SECTION[.OPTION]])\"");
		return AG_USAGE;
	}
	snprintf(cd, sizeof cd, "%s/etc/config", ag_root());
	snprintf(sd, sizeof sd, "%s/tmp/.uci", ag_root());
	struct ucf_dirs d = { cd, sd };
	int r = ucf_load_grow(&p, &a, pkg, &d, &big);
	if (r == -ENOENT) { ucf_big_free(&big); sb_puts(sb, ",\"ok\":true,\"exists\":false,\"value\":null"); return 0; }
	if (r) {
		ucf_big_free(&big);
		sb_printf(sb, ",\"ok\":false,\"error\":\"cannot read /etc/config/%s: %s\"", pkg, strerror(-r));
		return AG_REFUSED;
	}
	if (sec && opt) {
		strbuf o;
		sb_init(&o, g_val, sizeof g_val);
		r = ucf_get_joined(&p, sec, opt, &o);
		sb_printf(sb, ",\"ok\":true,\"exists\":%s,\"value\":", r == 0 ? "true" : "false");
		if (r == 0) omng_json_str(sb, g_val); else sb_puts(sb, "null");
		char k[200];
		snprintf(k, sizeof k, "%s.%s.%s", pkg, sec, opt);
		const struct gpon_key *row = gk_row(k);
		sb_printf(sb, ",\"secret\":%s,\"key\":", row && (row->flags & GK_SECRET) ? "true" : "false");
		if (row) gk_key_facts_json(sb, row, k); else sb_puts(sb, "null");
		if (!row && gk_registry_covers(k)) {       /* (a typo shows here; a network option is no news: `key:` says that one) */
			sb_puts(sb, ",\"note\":");
			omng_json_str(sb, GK_NOTE_NONE);
		}
		ucf_big_free(&big);
		return 0;
	}
	/* a whole package or section: {section: {".type": T, option: value | [values]}} */
	sb_puts(sb, ",\"ok\":true,\"exists\":true,\"value\":{");
	bool fs = true;
	for (ucf_sec *s = p.secs; s; s = s->next) {
		if (sec && !str_eq(s->name, sec)) continue;
		if (!fs) sb_putc(sb, ',');
		fs = false;
		omng_json_str(sb, s->name);
		sb_puts(sb, ":{\".type\":");
		omng_json_str(sb, s->type);
		for (ucf_opt *o = s->opts; o; o = o->next) {
			sb_putc(sb, ',');
			omng_json_str(sb, o->name);
			sb_putc(sb, ':');
			if (o->is_list) {
				sb_putc(sb, '[');
				for (ucf_val *v = o->vals; v; v = v->next) {
					omng_json_str(sb, v->v);
					if (v->next) sb_putc(sb, ',');
				}
				sb_putc(sb, ']');
			} else omng_json_str(sb, o->vals ? o->vals->v : "");
		}
		sb_putc(sb, '}');
	}
	sb_putc(sb, '}');
	if (sec && fs) { sb_puts(sb, ",\"note\":\"no such section\""); }
	ucf_big_free(&big);
	return 0;
}

static int get_key(strbuf *sb, const char *k)
{
	const struct gpon_key *row = gk_row(k);
	sb_printf(sb, ",\"ok\":true,\"known\":%s,\"value\":", row ? "true" : "false");
	gk_key_facts_json(sb, row, k);
	sb_puts(sb, ",\"reader\":");
	if (row) omng_json_str(sb, row->reader); else sb_puts(sb, "null");
	if (!row) {
		sb_puts(sb, ",\"note\":");
		omng_json_str(sb, gk_registry_covers(k) ? GK_NOTE_NONE : GK_NOTE_UNKNOWN);
	}
	return 0;
}

/* run argv, its stdout into g_val: the exit status, or < 0 */
static int capture(const char *const *av, int timeout_ms)
{
	int st = 0;
	bool trunc = false;
	long n = proc_capture_ex(av, NULL, PROC_NULL, g_val, sizeof g_val, timeout_ms, &st, &trunc);
	if (n < 0) return (int)n;
	return st;
}

static int get_env(strbuf *sb, const char *name)
{
	if (!str_eq(name, "*"))
		for (const char *c = name; *c; c++)
			if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_')) {
				sb_puts(sb, ",\"ok\":false,\"error\":\"not a U-Boot variable name\"");
				return AG_USAGE;
			}
	long n = ag_env_read(g_val, sizeof g_val);
	if (n < 0) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"the U-Boot environment cannot be read\"");
		return AG_REFUSED;
	}
	if (!str_eq(name, "*")) {
		const char *v = ag_env_value(g_val, name);
		sb_printf(sb, ",\"ok\":true,\"exists\":%s,\"value\":", v ? "true" : "false");
		if (v) omng_json_str(sb, v); else sb_puts(sb, "null");
		return 0;
	}
	sb_puts(sb, ",\"ok\":true,\"value\":{");
	bool first = true;
	for (char *p = g_val; *p;) {
		char *nl = strchr(p, '\n');
		if (nl) *nl = 0;
		char *eq = strchr(p, '=');
		if (eq) {
			*eq = 0;
			if (!first) sb_putc(sb, ',');
			first = false;
			omng_json_str(sb, p);
			sb_putc(sb, ':');
			omng_json_str(sb, eq + 1);
		}
		if (!nl) break;
		p = nl + 1;
	}
	sb_putc(sb, '}');
	return 0;
}

static bool name_ok(const char *n)
{
	size_t l = strlen(n);
	if (!l || l > 63 || n[0] == '.') return false;
	for (const char *c = n; *c; c++)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-' ||
		      *c == '.'))
			return false;
	return true;
}

/* me:CLASS[.INST[.ATTR]] — omcid's own answer (me.get / mib.dump over its ubus API) */
static int get_me(strbuf *sb, const char *spec)
{
	u32 cls = 0, inst = 0, attr = 0;
	int k = 0;
	char b[64], *f[3] = { NULL, NULL, NULL };
	strlcpy(b, spec, sizeof b);
	for (char *p = b, *save = NULL, *t = strtok_r(p, ".", &save); t && k < 3; t = strtok_r(NULL, ".", &save)) f[k++] = t;
	if (!k || parse_u32_full(f[0], 0, &cls) || cls > 65535 || (f[1] && (parse_u32_full(f[1], 0, &inst) || inst > 65535)) ||
	    (f[2] && (parse_u32_full(f[2], 10, &attr) || !attr || attr > 16))) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"not an ME (me:CLASS[.INSTANCE[.ATTRIBUTE]], numbers)\"");
		return AG_USAGE;
	}
	char args[128];
	int rc;
	if (f[1]) {
		if (f[2]) snprintf(args, sizeof args, "{\"class\":%u,\"inst\":%u,\"attrs\":[%u],\"shown\":true}", cls, inst, attr);
		else snprintf(args, sizeof args, "{\"class\":%u,\"inst\":%u,\"shown\":true}", cls, inst);
		rc = omng_ubus_call("omcid", "me.get", args, 10, g_val, sizeof g_val, true);
	} else {
		snprintf(args, sizeof args, "{\"classes\":[%u],\"values\":true,\"meta\":true,\"shown\":true}", cls);
		rc = omng_ubus_call("omcid", "mib.dump", args, 10, g_val, sizeof g_val, true);
	}
	struct jv r = jv_at(g_val, g_val + strlen(g_val));
	if (rc != 0 || !r.n) {
		sb_printf(sb, ",\"ok\":false,\"error\":\"omcid did not answer (%s)\"", rc == 255 ? "no ubus" : rc == 4 ? "omcid is not running"
			  : rc < 0 ? "the ubus command could not run" : "a failed call");
		return AG_REFUSED;
	}
	sb_puts(sb, ",\"ok\":true,\"value\":");
	jv_put(sb, r);
	return 0;
}

static int get_service(strbuf *sb, const char *name)
{
	int r = omng_service_read(sb, ag_root(), name);
	return r == OMNG_SVC_USAGE ? AG_USAGE : r == OMNG_SVC_REFUSED ? AG_REFUSED : 0;
}

static int get_driver(strbuf *sb, int argc, char **argv, int *used)
{
	/* driver:onu VERB [ARGS…] — the rest of the command line up to the next option or target */
	const char *dev = argv[0] + 7;
	int n = 1;
	while (n < argc && argv[n][0] != '-' && !strchr(argv[n], ':')) n++;
	*used = n;
	if (!str_eq(dev, "onu") && !str_eq(dev, "optic")) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"driver:onu or driver:optic\"");
		return AG_USAGE;
	}
	if (n < 2) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"a getter verb is needed (driver:onu VERB [ARGS])\"");
		return AG_USAGE;
	}
	const char *verb = argv[1];
	size_t vl = strlen(verb);
	if (!vl || verb[vl - 1] != 'g') {
		sb_puts(sb, ",\"ok\":false,\"error\":\"only getter verbs are read here (their name ends in g); a setter is a change: "
			"use omng agent run, which records it\"");
		return AG_REFUSED;
	}
	const char *why = NULL;
	if (ag_read_clears_verb(verb, (const char *const *)argv + 2, (u32)(n - 2), &why)) {
		/* the command that makes it, word for word: run's */
		char cmd[256];
		strbuf c;
		sb_init(&c, cmd, sizeof cmd);
		sb_puts(&c, dev);
		for (int k = 1; k < n; k++) { sb_putc(&c, ' '); sb_puts(&c, argv[k]); }
		char m[480];
		snprintf(m, sizeof m, "this read changes the driver's state (%s): it is a change, made with omng agent run -- %s "
			 "(recorded)", why, cmd);
		sb_puts(sb, ",\"ok\":false,\"error\":");
		omng_json_str(sb, m);
		return AG_REFUSED;
	}
	char bin[320];
	snprintf(bin, sizeof bin, "%s/usr/sbin/%s", ag_root(), dev);
	const char *av[24];
	int k = 0;
	av[k++] = bin;
	for (int i = 1; i < n && k < 23; i++) av[k++] = argv[i];
	av[k] = NULL;
	int st = capture(av, 15000);
	if (st < 0) {
		sb_printf(sb, ",\"ok\":false,\"error\":\"cannot run %s: %s\"", dev, strerror(-st));
		return AG_REFUSED;
	}
	sb_printf(sb, ",\"ok\":true,\"rc\":%d,\"value\":", st);
	omng_json_str(sb, g_val);
	return 0;
}

/* files no read verb returns, whatever path names them (a symlink, a hard link: compared by device + inode) -> the refusal's
 * words, or NULL. The owner's GitHub login (gh_issue's token, a pending login's device code) is the owner's credential on ANOTHER
 * service — write access to every public repository of the owner's account — not a value of this module. The keys of the two
 * HTTP logins (the agent's own, the monitoring key): an ACL group that grants only the read verbs must never lead to a login that
 * may write. (A `run` is the owner's root shell: it reads any file, these included — the reference says so.) */
static const char *private_file(const char *full)
{
	static const struct { const char *path; const char *why; } secret[] = {
		{ OMNG_GH_TOKEN, "the owner's GitHub login is never read through this API" },
		{ OMNG_GH_PENDING, "the owner's GitHub login is never read through this API" },
		{ AG_TOKEN, "a login's key is never read through this API (the agent's own login is in the text the owner gave it)" },
		{ AG_MON_TOKEN, "a login's key is never read through this API (the monitoring key is the owner's: the PON Logger page)" },
	};
	struct stat a, b;
	if (stat(full, &a)) return NULL;
	for (u32 i = 0; i < ARRAY_LEN(secret); i++)
		if (!stat(ag_p(secret[i].path), &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino) return secret[i].why;
	return NULL;
}

/* the status documents `get file:` reads at their own bound (a document is at most MAX - 1 bytes: its
 * writer's buffer keeps one byte for the terminator) — every other file at 64 KiB (g_val). Named by device + inode, as the
 * owner's GitHub login is: a link to one (/tmp/run/omci-ng/…) is the same document */
static const struct { const char *path; u32 max; } FILE_DOCS[] = {
	{ OMNG_OMCID_DOC, OMNG_OMCID_DOC_MAX },
	{ OMNG_PERSONA_DOC, OMNG_PERSONA_DOC_MAX },
	{ OMNG_OWNER_DOC, OMNG_OWNER_DOC_MAX },
	{ AG_D_LIBRARY, AG_LIBRARY_DOC_MAX },
};
#define FILE_DOC_TEXT_MAX AG_LIBRARY_DOC_MAX    /* the largest of them (get's human form holds one value of it) */
_Static_assert(OMNG_OMCID_DOC_MAX <= FILE_DOC_TEXT_MAX && OMNG_PERSONA_DOC_MAX <= FILE_DOC_TEXT_MAX &&
	       OMNG_OWNER_DOC_MAX <= FILE_DOC_TEXT_MAX, "FILE_DOC_TEXT_MAX is the largest document bound");
_Static_assert(FILE_DOC_TEXT_MAX <= AG_JV_FILE_MAX, "a document bound fits the growing reader");

/* the bound of the status document at full (0: none of them) */
static u32 file_doc_max(const char *full)
{
	struct stat a, b;
	if (stat(full, &a)) return 0;
	for (u32 i = 0; i < ARRAY_LEN(FILE_DOCS); i++)
		if (!stat(ag_p(FILE_DOCS[i].path), &b) && a.st_dev == b.st_dev && a.st_ino == b.st_ino) return FILE_DOCS[i].max;
	return 0;
}

static int get_file(strbuf *sb, const char *path)
{
	const char *why = NULL;
	if (path[0] != '/') {
		sb_puts(sb, ",\"ok\":false,\"error\":\"an absolute path is needed\"");
		return AG_USAGE;
	}
	const char *priv = private_file(ag_p(path));
	if (priv) {
		sb_puts(sb, ",\"ok\":false,\"error\":");
		omng_json_str(sb, priv);
		return AG_REFUSED;
	}
	if (str_startswith(path, "/proc/driver/onu/") && ag_read_clears_proc(path + 17, &why)) {
		char m[400];
		snprintf(m, sizeof m, "reading %s changes the driver's state (%s): it is a change, made with omng agent run -- cat %s "
			 "(recorded)", path, why, path);
		sb_puts(sb, ",\"ok\":false,\"error\":");
		omng_json_str(sb, m);
		return AG_REFUSED;
	}
	u32 dmax = file_doc_max(ag_p(path));
	if (dmax) {
		static struct ag_fbuf db;
		long dn = ag_read_grow(ag_p(path), &db);
		if (dn >= 0 && (u64)dn >= dmax) {
			sb_printf(sb, ",\"ok\":false,\"error\":\"%ld bytes: larger than this status document can be (at most %u bytes); "
				  "read it over ssh\"", dn, dmax - 1u);
			return AG_REFUSED;
		}
		if (dn == -EFBIG) {
			sb_printf(sb, ",\"ok\":false,\"error\":\"larger than this status document can be (at most %u bytes); read it over "
				  "ssh\"", dmax - 1u);
			return AG_REFUSED;
		}
		if (dn < 0) {
			sb_printf(sb, ",\"ok\":true,\"exists\":false,\"value\":null,\"note\":\"%s\"", strerror((int)-dn));
			return 0;
		}
		sb_puts(sb, ",\"ok\":true,\"exists\":true,\"value\":");
		omng_json_strn(sb, db.p, (u32)dn);
		return 0;
	}
	long n = io_read_file(ag_p(path), g_val, sizeof g_val);
	if (n == -EFBIG) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"larger than 64 KiB: read it over ssh\"");
		return AG_REFUSED;
	}
	if (n < 0) {
		sb_printf(sb, ",\"ok\":true,\"exists\":false,\"value\":null,\"note\":\"%s\"", strerror((int)-n));
		return 0;
	}
	sb_puts(sb, ",\"ok\":true,\"exists\":true,\"value\":");
	omng_json_strn(sb, g_val, (u32)n);
	return 0;
}

static int get_profile(strbuf *sb, const char *rest)
{
	static struct ag_fbuf db;
	struct jv d, p;
	if (rest[0]) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"profile: takes no name (the profile in force is one; the library's devices: "
			"get file:/var/run/omci-ng/library.json)\"");
		return AG_USAGE;
	}
	long n = ag_read_grow(ag_p(AG_D_PERSONA), &db);
	d = n > 0 ? jv_at(db.p, db.p + n) : (struct jv){ NULL, 0 };
	if (!jv_get(d, "persona", &p)) {
		sb_puts(sb, ",\"ok\":true,\"exists\":false,\"value\":null,\"writer_running\":null,\"note\":\"omcid has written no "
			"profile yet (persona.json absent or without persona)\"");
		return 0;
	}
	s64 pid = jv_get_s64(d, "pid", 0);
	sb_puts(sb, ",\"ok\":true,\"exists\":true,\"writer_running\":");
	sb_puts(sb, pid > 0 ? (ag_pid_alive(pid) ? "true" : "false") : "null");
	sb_puts(sb, ",\"value\":");
	jv_put(sb, p);
	return 0;
}

#define PROC_MAX 192u
#define PROC_CMD 160u
#define PROC_PF_KTHREAD 0x00200000u      /* include/linux/sched.h PF_KTHREAD: "I am a kernel thread" (stat field 9, flags) */
struct prow { u32 pid, ppid, threads; u64 rss_kb, vsz_kb, cpu_ms, start_ms; char st; char name[20]; };

/* "KEY:   N kB" of a /proc/PID/status text: true and *kb */
static bool status_kb(const char *t, const char *key, u64 *kb)
{
	size_t kl = strlen(key);
	for (const char *p = t; p && *p;) {
		if (!strncmp(p, key, kl) && p[kl] == ':') return parse_u64(p + kl + 1, NULL, 10, kb) == 0;
		p = strchr(p, '\n');
		if (p) p++;
	}
	return false;
}

/* one process's row from its stat and status files: 1 a user process, 0 a kernel thread, -1 gone / unreadable */
static int proc_row(u32 pid, struct prow *r)
{
	char p[64], b[2048];
	snprintf(p, sizeof p, "/proc/%u/stat", pid);
	if (io_read_file(ag_p(p), b, sizeof b) <= 0) return -1;
	/* "PID (COMM) S PPID …": COMM may hold spaces and parentheses, so the fields start after the LAST ')' */
	char *o = strchr(b, '('), *c = strrchr(b, ')');
	if (!o || !c || c < o || c[1] != ' ' || !c[2] || c[3] != ' ') return -1;      /* (a cut line: no state, no fields) */
	*c = 0;
	strlcpy(r->name, o + 1, sizeof r->name);
	r->pid = pid;
	r->st = c[2];
	/* the fields after the state, by their number in proc(5): 4 ppid, 9 flags, 14 utime, 15 stime, 20 threads, 22 starttime
	 * (clock ticks: USER_HZ, 100 a second on every Linux ABI) */
	u64 f[23] = { 0 };
	const char *q = c + 3;
	for (u32 k = 4; k <= 22; k++) {
		const char *e;
		while (*q == ' ') q++;
		if (*q == '-') q++;                       /* (tpgid and the priority may be negative: their value is not used) */
		if (parse_u64(q, &e, 10, &f[k])) return -1;
		q = e;
	}
	r->ppid = (u32)f[4];
	r->cpu_ms = (f[14] + f[15]) * 10u;
	r->threads = (u32)f[20];
	r->start_ms = f[22] * 10u;
	if (f[9] & PROC_PF_KTHREAD) return 0;
	/* its memory: absent for a process that ended and waits to be reaped (state Z) — 0, still a process */
	snprintf(p, sizeof p, "/proc/%u/status", pid);
	r->rss_kb = r->vsz_kb = 0;
	if (io_read_file(ag_p(p), b, sizeof b) <= 0) return -1;
	(void)status_kb(b, "VmSize", &r->vsz_kb);
	(void)status_kb(b, "VmRSS", &r->rss_kb);
	return 1;
}

static int prow_cmp(const void *a, const void *b)
{
	const struct prow *x = a, *y = b;
	if (x->rss_kb != y->rss_kb) return x->rss_kb > y->rss_kb ? -1 : 1;
	return x->pid < y->pid ? -1 : x->pid > y->pid;
}

static int get_proc(strbuf *sb, const char *name)
{
	static struct prow rows[PROC_MAX];
	if (name[0] && (!name_ok(name) || strlen(name) > 15)) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"proc: takes nothing (every process) or a process name of at most 15 characters "
			"(proc:omcid)\"");
		return AG_USAGE;
	}
	DIR *d = opendir(ag_p("/proc"));
	if (!d) {
		sb_printf(sb, ",\"ok\":false,\"error\":\"/proc cannot be read: %s\"", strerror(errno));
		return AG_REFUSED;
	}
	u32 n = 0, total = 0, kthreads = 0;
	bool cut = false;
	struct dirent *e;
	while ((e = readdir(d))) {
		u32 pid;
		struct prow r;
		if (parse_u32_full(e->d_name, 10, &pid)) continue;
		int k = proc_row(pid, &r);
		if (k < 0) continue;
		if (k == 0) { kthreads++; continue; }
		total++;
		if (name[0] && !str_eq(r.name, name)) continue;
		if (n == PROC_MAX) { cut = true; continue; }
		rows[n++] = r;
	}
	closedir(d);
	qsort(rows, n, sizeof rows[0], prow_cmp);
	u64 up = ag_uptime_ms();
	sb_printf(sb, ",\"ok\":true,\"exists\":%s,\"value\":{\"processes\":%u,\"kernel_threads\":%u,\"cut\":%s,\"list\":[",
		  n || !name[0] ? "true" : "false", total, kthreads, cut ? "true" : "false");
	for (u32 i = 0; i < n; i++) {
		const struct prow *r = &rows[i];
		char p[64], cmd[PROC_CMD + 1], st[2] = { r->st, 0 };
		sb_printf(sb, "%s{\"pid\":%u,\"ppid\":%u,\"name\":", i ? "," : "", r->pid, r->ppid);
		omng_json_str(sb, r->name);
		sb_puts(sb, ",\"state\":");
		omng_json_str(sb, st);
		sb_printf(sb, ",\"threads\":%u,\"rss_kb\":%llu,\"vsz_kb\":%llu,\"cpu_ms\":%llu,\"age_s\":", r->threads,
			  (unsigned long long)r->rss_kb, (unsigned long long)r->vsz_kb, (unsigned long long)r->cpu_ms);
		if (up >= r->start_ms) sb_printf(sb, "%llu", (unsigned long long)((up - r->start_ms) / 1000u));
		else sb_puts(sb, "null");
		/* the command line: its words are NUL-separated (a space here); cut at PROC_CMD bytes; "" when it cannot be read */
		snprintf(p, sizeof p, "/proc/%u/cmdline", r->pid);
		long cn = 0;
		int fd = open(ag_p(p), O_RDONLY | O_CLOEXEC);
		if (fd >= 0) {
			cn = io_read_full(fd, cmd, PROC_CMD);
			close(fd);
		}
		if (cn < 0) cn = 0;
		while (cn > 0 && (cmd[cn - 1] == 0 || cmd[cn - 1] == '\n')) cn--;
		for (long k = 0; k < cn; k++)
			if (cmd[k] == 0) cmd[k] = ' ';
		sb_puts(sb, ",\"cmd\":");
		omng_json_strn(sb, cmd, (u32)cn);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "]}");
	return 0;
}

static const struct ag_doc *doc_row(const char *name, bool by_file)
{
	for (u32 i = 0; i < ARRAY_LEN(AG_DOCS); i++)
		if (by_file ? AG_DOCS[i].file && str_eq(AG_DOCS[i].file, name) : str_eq(AG_DOCS[i].name, name)) return &AG_DOCS[i];
	return NULL;
}

static s64 live_sample_age(struct jv d, u64 up)
{
	struct jv t, x, last = { NULL, 0 };
	struct jit it;
	s64 v;
	if (!jv_get(d, "live.t", &t) || !jit_start(t, &it)) return -1;
	while (jit_next(&it, NULL, &x)) last = x;
	if (!last.n || !jv_s64(last, &v) || v < 0 || (u64)v > up) return -1;
	return (s64)(up - (u64)v);
}

static int get_doc(strbuf *sb, const char *name)
{
	char rel[160];
	if (!name_ok(name) || strchr(name, '.')) {
		sb_puts(sb, ",\"ok\":false,\"error\":\"a document name (doc:omcid, doc:monitor, ...)\"");
		return AG_USAGE;
	}
	const struct ag_doc *row = doc_row(name, false), *other = row ? NULL : doc_row(name, true);
	char msg[300];
	if (other) {
		snprintf(msg, sizeof msg, "no document doc:%s: the file %s.json is the document doc:%s (help docs: the first word is a "
			 "document's name)", name, name, other->name);
		sb_puts(sb, ",\"ok\":false,\"error\":");
		omng_json_str(sb, msg);
		return AG_USAGE;
	}
	if (row && !row->file) {
		snprintf(msg, sizeof msg, "doc:%s is no file: it comes from %s", name, row->src);
		sb_puts(sb, ",\"ok\":true,\"exists\":false,\"value\":null,\"note\":");
		omng_json_str(sb, msg);
		return 0;
	}
	snprintf(rel, sizeof rel, AG_RUN_DIR "/%s.json", row ? row->file : name);
	static struct ag_fbuf db;
	long n = ag_read_grow(ag_p(rel), &db);
	if (n == -ENOENT) {
		sb_puts(sb, ",\"ok\":true,\"exists\":false,\"value\":null");
		if (!row) sb_puts(sb, ",\"note\":\"no document of that name (help docs lists them)\"");
		return 0;
	}
	if (n < 0) {
		sb_printf(sb, ",\"ok\":false,\"exists\":true,\"error\":\"%s cannot be read: %s\"", rel,
			  n == -EFBIG ? "it is larger than 1 MiB" : strerror((int)-n));
		return AG_REFUSED;
	}
	const char *text = db.p;
	struct jv d = jv_at(text, text + n);
	s64 upd = d.n ? jv_get_s64(d, "updated_s", -1) : -1, pid = d.n ? jv_get_s64(d, "pid", 0) : 0;
	u64 up_s = ag_uptime_ms() / 1000u;
	sb_puts(sb, ",\"ok\":true,\"exists\":true,\"age_s\":");
	if (upd >= 0 && (u64)upd <= up_s) sb_printf(sb, "%llu", (unsigned long long)(up_s - (u64)upd)); else sb_puts(sb, "null");
	sb_puts(sb, ",\"writer_running\":");
	sb_puts(sb, pid > 0 ? (ag_pid_alive(pid) ? "true" : "false") : "null");
	if (str_eq(name, "live")) {
		s64 sa = live_sample_age(d, ag_uptime_ms());
		sb_puts(sb, ",\"sample_age_s\":");
		if (sa >= 0) sb_printf(sb, "%lld", (long long)(sa / 1000)); else sb_puts(sb, "null");
		if (sa < 0 || sa > 10000) {
			snprintf(msg, sizeof msg, "its newest sample is %s: this file is rewritten every second only while a LuCI page "
				 "watches the module, and keeps the last such sample otherwise; the minute history is omng agent live",
				 sa < 0 ? "missing" : "old");
			sb_puts(sb, ",\"note\":");
			omng_json_str(sb, msg);
		}
	}
	sb_puts(sb, ",\"value\":");
	if (d.n) jv_put(sb, d); else omng_json_strn(sb, text, (u32)n);
	return 0;
}

int ag_get(int argc0, char **argv0)
{
	struct ag_args pa;
	int pr = ag_parse(argc0, argv0, &pa);
	if (pr) return pr;
	bool json = pa.json;
	/* the targets and a driver target's words, in order (the options are out of the list); argv[0] stays the verb */
	static char *words[ARRAY_LEN(pa.pos) + 1];
	words[0] = argv0[0];
	for (u32 k = 0; k < pa.npos; k++) words[k + 1] = (char *)pa.pos[k];
	char **argv = words;
	int argc = (int)pa.npos + 1;
	int ntargets = 0;
	for (int i = 1; i < argc; i++) {
		if (strchr(argv[i], ':')) ntargets++;
		else if (i == 1 || !str_startswith(argv[i - 1], "driver:")) {
			/* a word with no kind: only a driver target's verb and arguments follow their target */
			int j = i;
			while (j > 1 && !strchr(argv[j - 1], ':')) j--;
			if (j == 1 || !str_startswith(argv[j - 1], "driver:"))
				return ag_fail(AG_USAGE, json, "usage", "get: '%s' is no target (KIND:WHAT; omng agent help targets)", argv[i]);
		}
	}
	if (!ntargets) return ag_fail(AG_USAGE, json, "usage", "get needs a TARGET (omng agent help targets lists them)");
	const u32 ob_cap = AG_JV_FILE_MAX + 128u * 1024u;
	char *ob = malloc(ob_cap);
	if (!ob) return ag_fail(AG_REFUSED, json, "internal", "out of memory");
	strbuf sb;
	sb_init(&sb, ob, ob_cap);
	int worst = 0;
	sb_puts(&sb, ",\"values\":[");
	bool first = true;
	for (int i = 1; i < argc; i++) {
		const char *t = argv[i];
		if (t[0] == '-' || !strchr(t, ':')) continue;
		if (!first) sb_putc(&sb, ',');
		first = false;
		sb_puts(&sb, "{\"target\":");
		int rc, used = 1;
		if (str_startswith(t, "driver:")) {
			char full[512];
			strbuf f;
			int n = 1;
			while (i + n < argc && argv[i + n][0] != '-' && !strchr(argv[i + n], ':')) n++;
			sb_init(&f, full, sizeof full);
			for (int k = 0; k < n; k++) { if (k) sb_putc(&f, ' '); sb_puts(&f, argv[i + k]); }
			omng_json_str(&sb, full);
			rc = get_driver(&sb, argc - i, argv + i, &used);
		} else {
			omng_json_str(&sb, t);
			if (str_startswith(t, "uci:")) rc = get_uci(&sb, t + 4);
			else if (str_startswith(t, "key:")) rc = get_key(&sb, t + 4);
			else if (str_startswith(t, "env:")) rc = get_env(&sb, t + 4);
			else if (str_startswith(t, "me:")) rc = get_me(&sb, t + 3);
			else if (str_startswith(t, "service:")) rc = get_service(&sb, t + 8);
			else if (str_startswith(t, "file:")) rc = get_file(&sb, t + 5);
			else if (str_startswith(t, "doc:")) rc = get_doc(&sb, t + 4);
			else if (str_startswith(t, "profile:")) rc = get_profile(&sb, t + 8);
			else if (str_startswith(t, "proc:")) rc = get_proc(&sb, t + 5);
			else {
				sb_puts(&sb, ",\"ok\":false,\"error\":\"unknown target kind (uci: key: env: me: service: driver: file: doc: proc: "
					"profile:)\"");
				rc = AG_USAGE;
			}
		}
		sb_putc(&sb, '}');
		i += used - 1;
		/* the worst code wins: usage > refused */
		if (rc == AG_USAGE || (rc && !worst)) worst = rc;
	}
	sb_puts(&sb, "]}\n");
	if (!sb_ok(&sb)) { free(ob); return ag_fail(AG_REFUSED, json, "internal", "the values do not fit the answer buffer (ask for fewer targets)"); }
	if (worst)        /* every failing target said why in its own row; stderr gets one line */
		dprintf(2, "omng agent: get: a target was %s (see its row)\n", worst == AG_USAGE ? "malformed" : "not read");
	/* the whole answer: the head, then the rows */
	const u32 whole_cap = ob_cap + 1024u;
	char *whole = malloc(whole_cap);
	if (!whole) { free(ob); return ag_fail(AG_REFUSED, json, "internal", "out of memory"); }
	strbuf w;
	sb_init(&w, whole, whole_cap);
	ag_json_head(&w, worst == 0, worst == 0 ? "get" : worst == AG_USAGE ? "usage" : "refused");
	ag_json_clock(&w);
	sb_putn(&w, sb.buf, sb.len);
	free(ob);
	if (json) {
		int r = ag_out(&w);
		free(whole);
		return r ? r : worst;
	}
	/* the human form: one "target: value" per row; a structured value as JSON */
	struct jv d = jv_at(w.buf, w.buf + w.len), arr, row, v;
	struct jit it;
	char *tb = malloc(ob_cap);
	char *s = malloc(FILE_DOC_TEXT_MAX);
	if (!tb || !s) { free(s); free(tb); free(whole); return ag_fail(AG_REFUSED, json, "internal", "out of memory"); }
	strbuf h;
	sb_init(&h, tb, ob_cap);
	if (jv_get(d, "values", &arr) && jit_start(arr, &it))
		while (jit_next(&it, NULL, &row)) {
			char t[512];
			jv_get_str(row, "target", t, sizeof t);
			sb_puts(&h, t);
			/* a document's age (doc:): what a reader needs before trusting it */
			s64 age = jv_get(row, "age_s", &v) && !jv_is_null(v) ? jv_get_s64(row, "age_s", -1) : -1;
			if (age >= 0) sb_printf(&h, " (written %lld s ago)", (long long)age);
			sb_puts(&h, ": ");
			bool known = true, have = true, b, setting = str_startswith(t, "uci:") || str_startswith(t, "env:");
			if (jv_get(row, "known", &v) && jv_bool(v, &b)) known = b;
			if (jv_get(row, "exists", &v) && jv_bool(v, &b)) have = b;
			char note[512];
			bool has_note = jv_get_str(row, "note", note, sizeof note) && note[0];
			if (jv_get(row, "error", &v)) {
				if (jv_str(v, s, FILE_DOC_TEXT_MAX)) { sb_puts(&h, "ERROR "); sb_puts(&h, s); }
			} else if (!known && has_note) {
				sb_puts(&h, note);                     /* key: of an option the registry does not know: the note IS the answer */
				has_note = false;
			} else if (!have) {
				sb_puts(&h, setting ? "(not set)" : "(absent)");
			} else if (jv_get(row, "value", &v)) {
				if (jv_is(v, '"') && jv_str(v, s, FILE_DOC_TEXT_MAX)) {
					if (s[0]) sb_puts(&h, s); else sb_puts(&h, setting ? "\"\" (set, empty)" : "\"\"");
				} else jv_put(&h, v);
			}
			if (has_note) { sb_puts(&h, " — "); sb_puts(&h, note); }
			sb_putc(&h, '\n');
		}
	int r = ag_out(&h);
	free(s);
	free(tb);
	free(whole);
	return r ? r : worst;
}
