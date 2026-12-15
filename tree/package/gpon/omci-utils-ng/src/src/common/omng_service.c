/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_service.c — ONE SERVICE AS PROCD SEES IT: what `omng agent get service:NAME` answers and what
 * `config_onu service_state NAME` prints — ONE reader, so the agent API's callers and the module's own journal (agent.uc: a
 * trial's service change is planned, and its revert decided, on this reading) read the same, and the journal never reads it
 * through the API's own door, which the API's switch closes. Moved here from src/agent/ag_state.c unchanged but for its root
 * (root = the prefix of /bin/ubus and /etc/init.d: "" on the unit, a test's sandbox otherwise). */
#include "omng_service.h"
#include "omng_status.h"
#include "json/json.h"
#include "proc/proc.h"
#include "str/str.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>

static char g_list[64 * 1024];

static const char *rp(const char *root, const char *rel)
{
	static char ring[4][320];
	static u32 k;
	char *o = ring[k++ & 3u];
	snprintf(o, sizeof ring[0], "%s%s", root ? root : "", rel);
	return o;
}

/* the member NAME of object o, by its exact key (jv_get reads a dot as a path step: "omcid.sh" is one key here) */
static bool member(struct jv o, const char *name, struct jv *out)
{
	struct jit it;
	struct jv k;
	char kb[96];
	if (!jit_start(o, &it)) return false;
	while (jit_next(&it, &k, out))
		if (jv_str(k, kb, sizeof kb) && str_eq(kb, name)) return true;
	return false;
}

/* the program an instance runs (its command's first word, the directory cut): omcid for "/usr/sbin/omcid" */
static bool cmd_is(struct jv inst, const char *prog)
{
	char c0[160];
	if (!jv_get_str(inst, "command.0", c0, sizeof c0)) return false;
	const char *b = strrchr(c0, '/');
	return str_eq(b ? b + 1 : c0, prog);
}

int omng_service_read(strbuf *sb, const char *root, const char *name)
{
	for (const char *c = name; *c; c++)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-' || *c == '.')) {
			sb_puts(sb, ",\"ok\":false,\"error\":\"not a service name\"");
			return OMNG_SVC_USAGE;
		}
	const char *av[] = { rp(root, "/bin/ubus"), "-t", "5", "call", "service", "list", "{}", NULL };
	int st = 0;
	bool trunc = false;
	long n = proc_capture_ex(av, NULL, PROC_NULL, g_list, sizeof g_list - 1, 20000, &st, &trunc);
	g_list[n > 0 ? n : 0] = 0;
	struct stat sst;
	char init[160];
	snprintf(init, sizeof init, "/etc/init.d/%s", name);
	bool has_init = stat(rp(root, init), &sst) == 0;
	struct jv r = jv_at(g_list, g_list + strlen(g_list)), svc, insts, in, key, run;
	if (n <= 0 || !WIFEXITED(st) || WEXITSTATUS(st) || trunc || !r.n) {
		if (!has_init) {
			sb_printf(sb, ",\"ok\":false,\"error\":\"procd did not answer, and there is no init script /etc/init.d/%s\"", name);
			return OMNG_SVC_REFUSED;
		}
		sb_puts(sb, ",\"ok\":true,\"value\":{\"service\":");
		omng_json_str(sb, name);
		sb_puts(sb, ",\"init_script\":true,\"state\":null,\"note\":\"procd did not answer\"}");
		return 0;
	}
	/* the service itself, else the service with an instance running program NAME */
	char svcname[96];
	strlcpy(svcname, name, sizeof svcname);
	bool found = member(r, name, &svc);
	if (!found) {
		struct jit it, ii;
		if (jit_start(r, &it))
			while (!found && jit_next(&it, &key, &svc))
				if (jv_get(svc, "instances", &insts) && jit_start(insts, &ii))
					while (jit_next(&ii, NULL, &in))
						if (cmd_is(in, name)) {
							found = jv_str(key, svcname, sizeof svcname);
							break;
						}
	}
	if (!found && !has_init) {
		static char list[2048];
		strbuf l;
		struct jit it;
		sb_init(&l, list, sizeof list);
		if (jit_start(r, &it))
			while (jit_next(&it, &key, NULL)) {
				char k[96];
				if (jv_str(key, k, sizeof k)) { sb_puts(&l, l.len ? " " : ""); sb_puts(&l, k); }
			}
		static char msg[2400];
		snprintf(msg, sizeof msg, "no service %s: procd runs no service and no program of that name (its services: %.*s)", name,
			 (int)l.len, l.buf);
		sb_puts(sb, ",\"ok\":false,\"error\":");
		omng_json_str(sb, msg);
		return OMNG_SVC_REFUSED;
	}
	snprintf(init, sizeof init, "/etc/init.d/%s", svcname);
	has_init = stat(rp(root, init), &sst) == 0;
	u32 running = 0, total = 0;
	if (found && jv_get(svc, "instances", &insts)) {
		struct jit it;
		if (jit_start(insts, &it))
			while (jit_next(&it, NULL, &in)) {
				bool b = false;
				total++;
				if (jv_get(in, "running", &run) && jv_bool(run, &b) && b) running++;
			}
	}
	const char *state = running ? "running" : total ? "crash-loop or stopped" : "stopped";
	sb_puts(sb, ",\"ok\":true,\"value\":{\"service\":");
	omng_json_str(sb, svcname);
	sb_printf(sb, ",\"init_script\":%s,\"state\":\"%s\",\"instances\":%u,\"running\":%u,\"procd\":",
		  has_init ? "true" : "false", state, total, running);
	if (found) jv_put(sb, svc); else sb_puts(sb, "null");
	sb_putc(sb, '}');
	return 0;
}
