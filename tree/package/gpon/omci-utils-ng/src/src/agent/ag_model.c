/* SPDX-License-Identifier: GPL-2.0-only */
#include "ag.h"
#include "../common/omng_paths.h"
#include "../common/omng_release.h"
#include "../common/omng_status.h"
#include "ag_verbs.h"
#include <string.h>

#define AG_MODEL_READY_S 3600u
#define AG_D_ASKED       AG_RUN_DIR "/olt_asked.json"
#define AG_MODEL_REQ_MAX 128u

static struct ag_fbuf g_mb[5];
struct ag_req { s64 cls; char act[24]; s64 n; };   /* one (class, action) pair of the OLT's requests, summed */

static void put_or_null(strbuf *sb, struct jv d, const char *path)
{
	struct jv v;
	if (d.n && jv_get(d, path, &v)) jv_put(sb, v); else sb_puts(sb, "null");
}

int ag_model_report(int argc, char **argv)
{
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	bool json = a.json, personal = ag_flag(&a, "--personal");
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "model_report: unknown argument %s", a.pos[0]);
	const char *orig = ag_str(&a, "--original");
	if (!orig) orig = "unknown";
	if (!str_eq(orig, "yes") && !str_eq(orig, "no") && !str_eq(orig, "unknown"))
		return ag_fail(AG_USAGE, json, "usage", "model_report: --original is yes, no or unknown");
	s64 opid = ag_pid_of("omcid");
	struct jv pd = jv_file_grow(ag_p(AG_D_PERSONA), &g_mb[0]), om = jv_file_grow(ag_p(AG_D_OMCID), &g_mb[1]),
		  ev = jv_file_grow(ag_p(AG_D_EVENTS), &g_mb[2]), ak = jv_file_grow(ag_p(AG_D_ASKED), &g_mb[3]), v;
	/* (omcid's documents only while the omcid that wrote them runs: a dead one's model is not this line's) */
	if (!(pd.n && opid > 0 && jv_get_s64(pd, "pid", 0) == opid)) pd = (struct jv){ NULL, 0 };
	if (!(om.n && opid > 0 && jv_get_s64(om, "pid", 0) == opid)) om = (struct jv){ NULL, 0 };
	if (!(ak.n && opid > 0 && jv_get_s64(ak, "pid", 0) == opid)) ak = (struct jv){ NULL, 0 };
	if (!(ev.n && ag_pid_alive(jv_get_s64(ev, "pid", 0)))) ev = (struct jv){ NULL, 0 };
	struct ag_line L;
	ag_line_read(&L);
	u64 up = ag_uptime_ms();
	s64 since = ev.n && jv_get_s64(ev, "ngd_events.ploam_state.current", -1) == 5 ?
		    jv_get_s64(ev, "ngd_events.ploam_state.since_ms", -1) : -1;
	s64 o5_s = L.ploam == 5 && since >= 0 && (u64)since <= up ? (s64)((up - (u64)since) / 1000u) : -1;
	bool ok = o5_s >= (s64)AG_MODEL_READY_S && L.delivered > 0;
	char rev[64];
	omng_release_get(ag_p(OMNG_RELEASE), "PETERPON_REVISION", rev, sizeof rev);

	static char ob[64 * 1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	ag_json_head(&sb, true, "model_report");
	sb_puts(&sb, ok ? ",\"v\":1,\"report\":\"model_works\",\"ready\":{\"ok\":" : ",\"v\":1,\"report\":\"not_proven\",\"ready\":{\"ok\":");
	sb_puts(&sb, ok ? "true" : "false");
	sb_printf(&sb, ",\"need_o5_s\":%u,\"why\":", AG_MODEL_READY_S);
	if (ok) sb_puts(&sb, "null");
	else if (L.ploam != 5) sb_puts(&sb, "\"the line is not in O5\"");
	else if (o5_s < (s64)AG_MODEL_READY_S) sb_puts(&sb, "\"the line has not been in O5 for an hour yet\"");
	else sb_puts(&sb, "\"no internet service is delivered\"");
	sb_puts(&sb, "},\"model\":{\"device\":");
	put_or_null(&sb, pd, "persona.name");
	sb_puts(&sb, ",\"model_key\":");
	put_or_null(&sb, pd, "persona.model_key");
	sb_puts(&sb, ",\"family\":");
	put_or_null(&sb, pd, "persona.family.name");
	sb_puts(&sb, ",\"mode\":");
	put_or_null(&sb, pd, "persona.mode.name");
	sb_puts(&sb, "},\"build\":{\"revision\":");
	if (rev[0]) omng_json_str(&sb, rev); else sb_puts(&sb, "null");
	sb_puts(&sb, "},\"fidelity\":");
	put_or_null(&sb, pd, "persona.fidelity");
	sb_puts(&sb, ",\"asked_unknown\":");
	put_or_null(&sb, pd, "persona.fidelity.asked_unknown");
	sb_puts(&sb, ",\"olt\":{\"vendor\":");
	put_or_null(&sb, om, "omcid.olt.vendor_id");
	if (personal) {
		sb_puts(&sb, ",\"version\":");
		put_or_null(&sb, om, "omcid.olt.version");
		sb_puts(&sb, ",\"equipment_id\":");
		put_or_null(&sb, om, "omcid.olt.equipment_id");
	}
	sb_puts(&sb, "},\"line\":{\"ploam\":");
	if (L.ploam >= 0) sb_printf(&sb, "%lld", (long long)L.ploam); else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"o5_s\":");
	if (o5_s >= 0) sb_printf(&sb, "%lld,\"hours_o5\":%lld", (long long)o5_s, (long long)(o5_s / 3600)); else sb_puts(&sb, "null,\"hours_o5\":null");
	sb_puts(&sb, ",\"reregistrations\":");
	put_or_null(&sb, om, "omcid.reregistrations.count");
	sb_puts(&sb, "},\"services\":");
	if (!L.map_current) sb_puts(&sb, "null");
	else {
		sb_putc(&sb, '[');
		for (u32 i = 0; i < L.n; i++) {
			sb_puts(&sb, i ? ",{\"role\":" : "{\"role\":");
			omng_json_str(&sb, L.s[i].role);
			sb_puts(&sb, ",\"purpose\":");
			omng_json_str(&sb, L.s[i].purpose);
			sb_puts(&sb, ",\"delivered\":");
			omng_json_str(&sb, L.s[i].delivered);
			sb_printf(&sb, ",\"internet\":%s}", L.s[i].internet ? "true" : "false");
		}
		sb_putc(&sb, ']');
	}
	/* the OLT's requests by class and action (the ledger's rows summed: answers and instances left out) */
	sb_puts(&sb, ",\"requests\":");
	struct jit it;
	struct jv row;
	if (!ak.n || !jv_get(ak, "olt_asked.asked", &v) || !jit_start(v, &it)) sb_puts(&sb, "null,\"requests_cut\":false");
	else {
		static struct ag_req t[AG_MODEL_REQ_MAX];
		u32 nt = 0;
		bool cut = false;
		while (jit_next(&it, NULL, &row)) {
			s64 c = jv_get_s64(row, "class", -1), n = jv_get_s64(row, "n", 0);
			char act[24] = "";
			(void)jv_get_str(row, "action", act, sizeof act);
			u32 k;
			for (k = 0; k < nt && !(t[k].cls == c && str_eq(t[k].act, act)); k++) {}
			if (k == nt) {
				if (nt == AG_MODEL_REQ_MAX) { cut = true; continue; }
				t[nt].cls = c;
				strlcpy(t[nt].act, act, sizeof t[nt].act);
				t[nt++].n = 0;
			}
			t[k].n += n;
		}
		sb_putc(&sb, '[');
		for (u32 k = 0; k < nt; k++) {
			sb_printf(&sb, "%s{\"class\":%lld,\"action\":", k ? "," : "", (long long)t[k].cls);
			omng_json_str(&sb, t[k].act);
			sb_printf(&sb, ",\"n\":%lld}", (long long)t[k].n);
		}
		sb_putc(&sb, ']');
		sb_printf(&sb, ",\"requests_cut\":%s", cut ? "true" : "false");
	}
	sb_puts(&sb, ",\"original_is_model\":");
	omng_json_str(&sb, orig);
	sb_puts(&sb, "}\n");
	if (sb.overflow) return ag_fail(AG_REFUSED, json, "failed", "model_report: the document is larger than its buffer");
	if (json) return ag_out(&sb);
	/* the human form: the same values, a few lines (the JSON is the reference) */
	static char hb[8 * 1024];
	strbuf h;
	sb_init(&h, hb, sizeof hb);
	struct jv d = jv_at(sb.buf, sb.buf + sb.len);
	char dev[64] = "", vend[16] = "";
	(void)jv_get_str(d, "model.device", dev, sizeof dev);
	(void)jv_get_str(d, "olt.vendor", vend, sizeof vend);
	sb_printf(&h, "model %s · OLT %s · ready %s", dev[0] ? dev : "(none)", vend[0] ? vend : "(not known)", ok ? "yes" : "no");
	if (!ok && jv_get(d, "ready.why", &v)) { sb_puts(&h, " ("); sb_putn(&h, v.p + 1, v.n - 2); sb_puts(&h, ")"); }
	sb_putc(&h, '\n');
	sb_printf(&h, "O5 for %lld s · re-registrations ", (long long)(o5_s < 0 ? 0 : o5_s));
	put_or_null(&h, d, "line.reregistrations");
	sb_printf(&h, " · internet services delivered %u of %u\n", L.delivered, L.internet);
	sb_puts(&h, "fidelity ");
	put_or_null(&h, d, "fidelity");
	sb_puts(&h, "\n(the whole document: --json)\n");
	return ag_out(&h);
}
