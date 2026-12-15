/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "io/io.h"
#include "slog/slog.h"
#include "arena/arena.h"
#include "ucf/ucf.h"
#include "../common/omng_status.h"
#include "../common/omng_paths.h"
#include "../common/omng_release.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------------------------------------------ telemetry */
static struct ag_fbuf g_tb[5];

static bool doc_alive(struct jv d)
{
	return d.n && ag_pid_alive(jv_get_s64(d, "pid", 0));
}

/* a JSON value at path, else null */
static void put_at(strbuf *sb, struct jv d, const char *path)
{
	struct jv v;
	if (d.n && jv_get(d, path, &v)) jv_put(sb, v);
	else sb_puts(sb, "null");
}

static bool num_at(struct jv d, const char *path, double *x)
{
	struct jv v;
	s64 i;
	char b[48];
	if (!d.n || !jv_get(d, path, &v) || jv_is_null(v)) return false;
	if (jv_s64(v, &i) && !memchr(v.p, '.', v.n) && !memchr(v.p, 'e', v.n)) { *x = (double)i; return true; }
	if (v.n >= sizeof b) return false;
	memcpy(b, v.p, v.n);
	b[v.n] = 0;
	char *e;
	double r = strtod(b, &e);
	if (e == b) return false;
	*x = r;
	return true;
}

/* metric `id`'s value at sample idx of the SLOW document's m{} (a metric id holds dots: never a jv_get path) */
static bool metric_at(struct jv m, const char *id, u32 idx, s64 *out)
{
	struct jv k, col, v;
	struct jit it, ic;
	char name[64];
	if (!jit_start(m, &it)) return false;
	while (jit_next(&it, &k, &col)) {
		if (!jv_str(k, name, sizeof name) || !str_eq(name, id) || !jit_start(col, &ic)) continue;
		for (u32 i = 0; jit_next(&ic, NULL, &v); i++)
			if (i == idx) return jv_s64(v, out);
		return false;
	}
	return false;
}

#define AG_TELEMETRY_VERSION 3u

/* the errors{} members: omci_ngd's gtc_totals names (ngd_live.c ngd_gtot_fields), the same words */
static const char *const g_err[] = { "bip", "hec_corrected", "hec_uncorrected", "fec_corrected_bytes", "fec_corrected_codewords",
				     "fec_uncorrectable_codewords" };

/* metric `id` (°C x 100) of the minute sample as °C, 1 decimal (half away from zero), else null */
static void put_c100(strbuf *sb, struct jv m, bool have, const char *id, u32 idx)
{
	s64 c;
	if (!have || !metric_at(m, id, idx, &c)) { sb_puts(sb, "null"); return; }
	s64 t = c >= 0 ? (c + 5) / 10 : -((-c + 5) / 10), a = t < 0 ? -t : t;
	sb_printf(sb, "%s%lld.%lld", t < 0 ? "-" : "", (long long)(a / 10), (long long)(a % 10));
}

/* a GPON vendor code at path: exactly four letters or digits, else null (whatever else the field held never leaves) */
static void put_vendor_code(strbuf *sb, struct jv d, const char *path)
{
	struct jv v;
	char c[8];
	bool ok = d.n && jv_get(d, path, &v) && jv_str(v, c, sizeof c) && strlen(c) == 4u;
	for (u32 i = 0; ok && i < 4u; i++)
		ok = (c[i] >= 'A' && c[i] <= 'Z') || (c[i] >= 'a' && c[i] <= 'z') || (c[i] >= '0' && c[i] <= '9');
	if (ok) omng_json_str(sb, c); else sb_puts(sb, "null");
	explicit_bzero(c, sizeof c);
}

int ag_telemetry(int argc, char **argv)
{
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	bool json = a.json;
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "telemetry: unknown argument %s", a.pos[0]);
	struct jv mon = jv_file_grow(ag_p(AG_D_MONITOR), &g_tb[0]), ev = jv_file_grow(ag_p(AG_D_EVENTS), &g_tb[1]),
		  sfp = jv_file_grow(ag_p(AG_D_SFP), &g_tb[2]), om = jv_file_grow(ag_p(AG_D_OMCID), &g_tb[3]),
		  pd = jv_file_grow(ag_p(AG_D_PERSONA), &g_tb[4]);
	struct ag_line L;
	ag_line_read(&L);
	u64 up = ag_uptime_ms();
	char rev[64], built[64], boot[48];
	omng_release_get(ag_p(OMNG_RELEASE), "PETERPON_REVISION", rev, sizeof rev);
	omng_release_get(ag_p(OMNG_RELEASE), "PETERPON_BUILD_DATE", built, sizeof built);
	ag_boot_id(boot, sizeof boot);
	boot[8] = 0;                                      /* the boot's short id, as `state` gives it (unit.boot) */
	/* omci_ngd's newest minute sample (never the 1-s sampling a page starts): the link, the temperatures, the counters; and
	 * omcid's document only while that omcid runs */
	struct jv md = { NULL, 0 }, m = { NULL, 0 }, k, col, v;
	u32 idx = 0;
	u64 t_ms = 0;
	bool have_min = ag_live_newest(&md, &idx, &t_ms) && jv_get(md, "live_slow.m", &m);
	s64 opid = ag_pid_of("omcid");
	bool om_ok = om.n && opid > 0 && jv_get_s64(om, "pid", 0) == opid, pd_ok = pd.n && opid > 0 && jv_get_s64(pd, "pid", 0) == opid;
	struct jv od = om_ok ? om : (struct jv){ NULL, 0 }, ped = pd_ok ? pd : (struct jv){ NULL, 0 };   /* each read by its own pid */
	static char ob[48 * 1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	ag_json_head(&sb, true, "telemetry");
	ag_json_clock(&sb);
	sb_printf(&sb, ",\"telemetry_version\":%u", AG_TELEMETRY_VERSION);
	sb_puts(&sb, ",\"unit\":{\"revision\":");
	if (rev[0]) omng_json_str(&sb, rev); else sb_puts(&sb, "null");
	/* uptime_s: the MODULE's (the kernel's clock since boot), never a daemon's; boot changes at every reboot */
	sb_printf(&sb, ",\"uptime_s\":%llu,\"boot\":", (unsigned long long)(up / 1000u));
	if (boot[0]) omng_json_str(&sb, boot); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"build_date\":");
	if (built[0]) omng_json_str(&sb, built); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"die_temp_c\":");
	put_c100(&sb, m, have_min, "soc.die_c100", idx);
	/* the GPON serial's 4-letter vendor code ONLY (omcid's own cut of it): never the serial, the PLOAM password, the LOID or a
	 * MAC — the monitoring key is a third-party tool's login */
	sb_puts(&sb, ",\"serial_vendor\":");
	put_vendor_code(&sb, ped, "persona.serial_maker_code");
	sb_puts(&sb, "}");

	/* the PON line (the readings `state` gives) */
	bool mon_ok = doc_alive(mon), ev_ok = doc_alive(ev);
	sb_puts(&sb, ",\"pon\":{\"state\":");
	if (L.ploam >= 0) sb_printf(&sb, "%lld,\"state_name\":\"O%lld\"", (long long)L.ploam, (long long)L.ploam);
	else sb_puts(&sb, "null,\"state_name\":null");
	sb_puts(&sb, ",\"o5\":");
	sb_puts(&sb, L.ploam < 0 ? "null" : L.ploam == 5 ? "true" : "false");
	sb_puts(&sb, ",\"previous\":");
	put_at(&sb, mon_ok ? mon : (struct jv){ NULL, 0 }, "monitor.ploam.previous");
	sb_puts(&sb, ",\"since_s\":");
	s64 since = ev_ok ? jv_get_s64(ev, "ngd_events.ploam_state.since_ms", -1) : -1;
	if (since >= 0 && (u64)since <= up) sb_printf(&sb, "%llu", (unsigned long long)((up - (u64)since) / 1000u));
	else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"los\":");
	put_at(&sb, mon_ok ? mon : (struct jv){ NULL, 0 }, "monitor.optic.los");
	sb_puts(&sb, "}");

	/* the optics: the SFP EEPROM's DDM (what the router reads too), received power by the assistant's rule */
	bool sfp_ok = doc_alive(sfp);
	struct jv sd = sfp_ok ? sfp : (struct jv){ NULL, 0 };
	double rmw = 0, tmw = 0, x;
	const char *rsrc = ag_rx_mw(sfp, mon, &rmw);
	sb_puts(&sb, ",\"optic\":{\"rx_dbm\":");
	ag_put_dbm(&sb, rmw, rsrc != NULL);
	sb_puts(&sb, ",\"rx_source\":");
	if (rsrc) omng_json_str(&sb, rsrc); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"tx_dbm\":");
	bool have_tx = num_at(sd, "sfp_i2c.ddm.tx_mw", &tmw);    /* (before the call: argument order is unspecified) */
	ag_put_dbm(&sb, tmw, have_tx);
	sb_puts(&sb, ",\"temp_c\":");
	if (num_at(sd, "sfp_i2c.ddm.temp_c", &x)) sb_printf(&sb, "%.1f", x); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"vcc_v\":");
	if (num_at(sd, "sfp_i2c.ddm.vcc_v", &x)) sb_printf(&sb, "%.2f", x); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"bias_ma\":");
	if (num_at(sd, "sfp_i2c.ddm.bias_ma", &x)) sb_printf(&sb, "%.2f", x); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"laser_on\":");
	put_at(&sb, mon_ok ? mon : (struct jv){ NULL, 0 }, "monitor.optic.tx_enable");
	sb_puts(&sb, ",\"laser_temp_c\":");                /* the driver's own laser temperature reading (temp_c: the EEPROM's) */
	put_c100(&sb, m, have_min, "optic.laser_c100", idx);
	sb_puts(&sb, "}");

	/* the router link and the counters: omci_ngd's newest minute sample */
	sb_puts(&sb, ",\"link\":{\"up\":");
	s64 lk = -1, sp = -1;
	if (have_min) {
		if (!metric_at(m, "uni.link", idx, &lk)) lk = -1;
		if (!metric_at(m, "uni.speed_mbps", idx, &sp)) sp = -1;
	}
	sb_puts(&sb, lk < 0 ? "null" : lk ? "true" : "false");
	sb_puts(&sb, ",\"speed_mbps\":");
	if (sp >= 0) sb_printf(&sb, "%lld", (long long)sp); else sb_puts(&sb, "null");
	sb_puts(&sb, "},\"minute\":");
	if (have_min) {
		sb_printf(&sb, "{\"t_ms\":%llu", (unsigned long long)t_ms);
		ag_put_wall(&sb, t_ms);
		sb_puts(&sb, ",\"age_s\":");
		if (up >= t_ms) sb_printf(&sb, "%llu", (unsigned long long)((up - t_ms) / 1000u)); else sb_puts(&sb, "null");
		sb_puts(&sb, ",\"m\":{");
		struct jit it, ic;
		u32 n = 0;
		if (jit_start(m, &it))
			while (jit_next(&it, &k, &col)) {
				if (!jit_start(col, &ic)) continue;
				struct jv cell = { NULL, 0 };
				for (u32 i = 0; jit_next(&ic, NULL, &v); i++)
					if (i == idx) { cell = v; break; }
				if (n++) sb_putc(&sb, ',');
				jv_put(&sb, k);
				sb_putc(&sb, ':');
				if (cell.n) jv_put(&sb, cell); else sb_puts(&sb, "null");
			}
		sb_puts(&sb, "}}");
	} else sb_puts(&sb, "null");

	/* the GTC error counters as TOTALS SINCE THE MODULE BOOTED (omci_ngd's gtc_totals, as of its newest read of the driver — at
	 * most 5 s old; rendered at the same `live` call, no read of its own): they never go down within one boot, and start again
	 * from 0 when `boot` changes. Every member null while omci_ngd has none (not running, or no read yet) */
	struct jv gt = { NULL, 0 };
	bool have_gt = md.n && jv_get(md, "live_slow.gtc_totals", &gt) && jv_is(gt, '{');
	s64 gt_ms = have_gt ? jv_get_s64(gt, "t_ms", -1) : -1;
	sb_puts(&sb, ",\"errors\":{\"boot\":");
	if (boot[0]) omng_json_str(&sb, boot); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"t_ms\":");
	if (gt_ms >= 0) {
		sb_printf(&sb, "%lld", (long long)gt_ms);
		ag_put_wall(&sb, (u64)gt_ms);
		sb_puts(&sb, ",\"age_s\":");
		if (up >= (u64)gt_ms) sb_printf(&sb, "%llu", (unsigned long long)((up - (u64)gt_ms) / 1000u)); else sb_puts(&sb, "null");
	} else sb_puts(&sb, "null,\"wall\":null,\"age_s\":null");
	for (u32 i = 0; i < ARRAY_LEN(g_err); i++) {
		s64 ev_n = have_gt && gt_ms >= 0 ? jv_get_s64(gt, g_err[i], -1) : -1;
		sb_printf(&sb, ",\"%s\":", g_err[i]);
		if (ev_n >= 0) sb_printf(&sb, "%lld", (long long)ev_n); else sb_puts(&sb, "null");
	}
	sb_puts(&sb, "}");

	/* the services (the Service Map of the running omcid) */
	sb_printf(&sb, ",\"services\":{\"service_map\":%s,\"provisioned\":%s,\"internet\":%u,\"delivered\":%u,\"list\":[",
		  L.map_current ? "\"current\"" : "null", L.internet ? "true" : "false", L.internet, L.delivered);
	for (u32 i = 0; i < L.n; i++) {
		sb_puts(&sb, i ? ",{\"id\":" : "{\"id\":");
		omng_json_str(&sb, L.s[i].id);
		sb_puts(&sb, ",\"purpose\":");
		if (L.s[i].purpose[0]) omng_json_str(&sb, L.s[i].purpose); else sb_puts(&sb, "null");
		sb_puts(&sb, ",\"delivered\":");
		if (L.s[i].delivered[0]) omng_json_str(&sb, L.s[i].delivered); else sb_puts(&sb, "null");
		sb_printf(&sb, ",\"internet\":%s}", L.s[i].internet ? "true" : "false");
	}
	sb_printf(&sb, "],\"cut\":%s}", L.cut ? "true" : "false");

	/* omcid and the persona in force (its document only while that omcid runs) */
	sb_printf(&sb, ",\"omcid\":{\"running\":%s,\"mib_resets_olt\":", opid > 0 ? "true" : "false");
	put_at(&sb, od, "omcid.mib_state.resets.olt");
	sb_puts(&sb, ",\"reregistrations\":");
	put_at(&sb, od, "omcid.reregistrations.count");
	sb_puts(&sb, ",\"olt_vendor\":");
	put_at(&sb, od, "omcid.olt.vendor_id");
	sb_puts(&sb, ",\"olt_version\":");                /* the OLT's OLT-G attributes, as the OLT sent them */
	put_at(&sb, od, "omcid.olt.version");
	sb_puts(&sb, ",\"olt_equipment_id\":");
	put_at(&sb, od, "omcid.olt.equipment_id");
	sb_puts(&sb, "},\"persona\":{\"device\":");
	put_at(&sb, ped, "persona.name");
	sb_puts(&sb, ",\"label\":");
	put_at(&sb, ped, "persona.label");
	sb_puts(&sb, ",\"chosen_by\":");
	char by[16];
	if (ped.n && jv_get_str(ped, "persona.base.by", by, sizeof by)) omng_json_str(&sb, str_eq(by, "owner") ? "owner" : "auto");
	else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"family\":");
	put_at(&sb, ped, "persona.family.name");
	sb_puts(&sb, "}}\n");
	ag_live_release();                                /* (md and m point into the minute reader's memory: read no further) */
	if (!sb_ok(&sb)) return ag_fail(AG_REFUSED, json, "internal", "the snapshot does not fit its buffer");
	if (json) return ag_out(&sb);
	/* the text form: one "section.key value" line per scalar of the JSON (the JSON is the reference) */
	static char hb[64 * 1024];
	strbuf h;
	sb_init(&h, hb, sizeof hb);
	struct jv s = jv_at(sb.buf, sb.buf + sb.len), sec, key, val, k2, v2;
	struct jit it, it2, it3;
	if (jit_start(s, &it))
		while (jit_next(&it, &key, &sec)) {
			if (!jv_is(sec, '{') || (key.n == 7 && !memcmp(key.p, "\"clock\"", 7))) continue;
			if (jit_start(sec, &it2))
				while (jit_next(&it2, &k2, &val)) {
					if (jv_is(val, '[')) continue;
					if (jv_is(val, '{')) {
						if (jit_start(val, &it3))
							while (jit_next(&it3, &k, &v2)) {
								sb_putn(&h, k.p + 1, k.n - 2);
								sb_putc(&h, ' ');
								sb_putn(&h, v2.p, v2.n);
								sb_putc(&h, '\n');
							}
						continue;
					}
					sb_putn(&h, key.p + 1, key.n - 2);
					sb_putc(&h, '.');
					sb_putn(&h, k2.p + 1, k2.n - 2);
					sb_putc(&h, ' ');
					sb_putn(&h, val.p, val.n);
					sb_putc(&h, '\n');
				}
		}
	for (u32 i = 0; i < L.n; i++)
		sb_printf(&h, "service %s %s delivered %s\n", L.s[i].id, L.s[i].purpose[0] ? L.s[i].purpose : "-",
			  L.s[i].delivered[0] ? L.s[i].delivered : "-");
	return ag_out(&h);
}

/* ---------------------------------------------------------------------------------------------------------- monitor_key */
static u8 g_ma[64 * 1024] __attribute__((aligned(8)));

static int set_switch(bool on)
{
	char cd[300], sd[300];
	snprintf(cd, sizeof cd, "%s/etc/config", ag_root());
	snprintf(sd, sizeof sd, "%s/tmp/.uci", ag_root());
	struct ucf_dirs d = { cd, sd };
	struct ucf_op op = { UCF_SET, "main", "monitor", on ? "1" : "0" };
	struct arena a;
	bool ch = false;
	arena_init(&a, g_ma, sizeof g_ma);
	int r = ucf_commit_ops(AG_CONF_PKG, &op, 1, &d, &a, &ch);
	ag_conf_reload();
	return r;
}

int ag_monitor_key(int argc, char **argv)
{
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	bool json = a.json;
	const char *act = a.npos ? a.pos[0] : "status";
	if (a.npos > 1) return ag_fail(AG_USAGE, json, "usage", "monitor_key: one action (status, on, off, rotate, token)");
	bool st = str_eq(act, "status"), on = str_eq(act, "on"), off = str_eq(act, "off"), rot = str_eq(act, "rotate"),
	     tk = str_eq(act, "token");
	if (!(st || on || off || rot || tk))
		return ag_fail(AG_USAGE, json, "usage", "monitor_key: %s is not an action (status, on, off, rotate, token)", act);
	if (ag_door())
		return ag_fail(AG_REFUSED, json, "owner-only", "the monitoring key is the owner's to switch: on the LuCI PON Logger "
			       "page, or over ssh (omng agent monitor_key on)");
	slog_open("omng agent", 0, LOG_DAEMON);
	bool en = ag_monitor_enabled();
	struct auth_res r;
	memset(&r, 0, sizeof r);
	r.sessions = 0;
	if (rot && !en)
		return ag_fail(AG_NOTHING, json, "off", "the monitoring key is off: omng agent monitor_key on makes one");
	if (on || off || rot) {
		if ((on || off) && en != on && set_switch(on))
			return ag_fail(AG_REFUSED, json, "failed", "/etc/config/omci_agent cannot be written");
		int rc = ag_mon_sync(on || rot, rot, &r);
		if (rc) return ag_fail(rc, json, "failed", "the monitoring login: %s", r.error);
		if (r.changed || r.sessions > 0 || on != en)
			slog(LOG_NOTICE, "agent: monitoring key %s by the owner%s", off ? "switched off" : rot ? "replaced" : "switched on",
			     r.sessions > 0 ? "; its open sessions were ended" : "");
		en = on || rot;
	}
	char tok[48] = "";
	bool ready = en && ag_mon_login_ready();
	bool show = ready && (on || rot || tk) && ag_mon_token_read(tok, sizeof tok);
	if (tk && !show)
		return ag_fail(AG_NOTHING, json, "off", "no monitoring key: it is off (omng agent monitor_key on makes one)");
	static char ob[1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	if (json) {
		ag_json_head(&sb, true, en ? "on" : "off");
		sb_printf(&sb, ",\"enabled\":%s,\"user\":\"%s\",\"ready\":%s,\"object\":\"omci.monitor\",\"methods\":[\"telemetry\"],"
			  "\"changed\":%s,\"new_token\":%s,\"sessions_ended\":", en ? "true" : "false", AG_MON_USER, ready ? "true" : "false",
			  r.changed ? "true" : "false", r.rotated ? "true" : "false");
		if (r.sessions >= 0) sb_printf(&sb, "%d", r.sessions); else sb_puts(&sb, "null");
		sb_puts(&sb, ",\"token\":");
		if (show) omng_json_str(&sb, tok); else sb_puts(&sb, "null");
		sb_puts(&sb, "}\n");
	} else {
		sb_printf(&sb, "monitoring key: %s%s\n", en ? "ON" : "OFF", en && !ready ? " (the login is not set up: run "
			  "/etc/init.d/omci_agent reload)" : "");
		if (en) sb_printf(&sb, "login: user %s, object omci.monitor, method telemetry (read only)\n", AG_MON_USER);
		if (show) sb_printf(&sb, "key: %s\n", tok);
		if (r.sessions > 0) sb_printf(&sb, "sessions ended: %d\n", r.sessions);
	}
	explicit_bzero(tok, sizeof tok);
	return ag_out(&sb);
}
