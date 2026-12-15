/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "io/io.h"
#include "mono/mono.h"
#include "parse/parse.h"
#include "proc/proc.h"
#include "../common/omng_status.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#define W_MAX 8u
#define W_HTTP_MAX_S 25u
#define W_POLL_SUB_MS 2000u
#define W_POLL_MS 1000u
#define W_AFTER_MS 2000u
#define W_AFTER_STEP_MS 200u
#define W_RESUB_MS 5000u

enum { C_O5, C_PROV, C_DELIV };
struct cond { u8 kind; char svc[64]; bool holds; };

static struct ag_fbuf g_wb[3];

static bool doc_alive(struct jv d)
{
	return d.n && ag_pid_alive(jv_get_s64(d, "pid", 0));
}

/* the line as these conditions read it (telemetry's services and PON state too: ONE reading) */
void ag_line_read(struct ag_line *L)
{
	memset(L, 0, sizeof *L);
	L->ploam = -1;
	struct jv mon = jv_file_grow(ag_p(AG_D_MONITOR), &g_wb[0]), ev = jv_file_grow(ag_p(AG_D_EVENTS), &g_wb[1]),
		  sm = jv_file_grow(ag_p(AG_D_SVCMAP), &g_wb[2]);
	/* (the reading `state` gives: ag_state.c pon.ploam) */
	if (doc_alive(mon)) L->ploam = jv_get_s64(mon, "monitor.ploam.state", -1);
	else if (doc_alive(ev)) L->ploam = jv_get_s64(ev, "ngd_events.ploam_state.current", -1);
	s64 opid = ag_pid_of("omcid");
	L->omcid = opid > 0;
	L->map_current = sm.n && opid > 0 && jv_get_s64(sm, "pid", 0) == opid;
	struct jv arr, x, v;
	struct jit it;
	if (!L->map_current || !jv_get(sm, "services", &arr) || !jit_start(arr, &it)) return;
	while (jit_next(&it, NULL, &x)) {
		if (L->n == AG_LINE_SVC_MAX) { L->cut = true; break; }
		struct ag_svc *s = &L->s[L->n++];
		(void)jv_get_str(x, "id", s->id, sizeof s->id);
		(void)jv_get_str(x, "purpose", s->purpose, sizeof s->purpose);
		(void)jv_get_str(x, "role", s->role, sizeof s->role);
		(void)jv_get_str(x, "delivered", s->delivered, sizeof s->delivered);
		bool mc = false, absent = false;
		if (jv_get(x, "mc", &v)) (void)jv_bool(v, &mc);
		if (jv_get(x, "absent_uni", &v)) (void)jv_bool(v, &absent);
		s->internet = !mc && !str_eq(s->role, "broadcast") && !absent;
		if (s->internet) {
			L->internet++;
			if (str_eq(s->delivered, "yes")) L->delivered++;
		}
	}
}

static bool cond_holds(const struct cond *c, const struct ag_line *L)
{
	if (c->kind == C_O5) return L->ploam == 5;
	if (c->kind == C_PROV) return L->internet > 0;
	if (!c->svc[0]) return L->delivered > 0;
	for (u32 i = 0; i < L->n; i++)
		if ((str_eq(L->s[i].id, c->svc) || str_eq(L->s[i].purpose, c->svc)) && str_eq(L->s[i].delivered, "yes")) return true;
	return false;
}

static void cond_name(const struct cond *c, strbuf *sb)
{
	sb_puts(sb, c->kind == C_O5 ? "O5" : c->kind == C_PROV ? "provisioned" : "delivered");
	if (c->kind == C_DELIV && c->svc[0]) { sb_putc(sb, ':'); sb_puts(sb, c->svc); }
}

/* the conditions from --until: 0, or the usage refusal (printed) */
static int conds_of(const char *s, bool json, struct cond *c, u32 *n)
{
	*n = 0;
	if (!s || !*s)
		return ag_fail(AG_USAGE, json, "usage", "wait needs --until O5|provisioned|delivered[:SERVICE] (comma list: all must hold)");
	for (const char *p = s;;) {
		const char *e = strchr(p, ',');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		char w[80];
		if (!l || l >= sizeof w || *n == W_MAX)
			return ag_fail(AG_USAGE, json, "usage", "--until takes at most %u conditions, comma separated", W_MAX);
		memcpy(w, p, l);
		w[l] = 0;
		struct cond *k = &c[(*n)++];
		memset(k, 0, sizeof *k);
		if (str_eq(w, "O5") || str_eq(w, "o5")) k->kind = C_O5;
		else if (str_eq(w, "provisioned")) k->kind = C_PROV;
		else if (str_eq(w, "delivered")) k->kind = C_DELIV;
		else if (!strncmp(w, "delivered:", 10) && w[10]) {
			k->kind = C_DELIV;
			const char *q = w + 10;
			for (const char *t = q; *t; t++)
				if (!((*t >= 'a' && *t <= 'z') || (*t >= 'A' && *t <= 'Z') || (*t >= '0' && *t <= '9') || *t == '_' ||
				      *t == ':' || *t == '.' || *t == '-'))
					return ag_fail(AG_USAGE, json, "usage", "--until delivered:SERVICE: a service id of the Service Map "
						       "(get doc:service_map) or a purpose (internet tv voice management), not %s", q);
			strlcpy(k->svc, q, sizeof k->svc);
		} else
			return ag_fail(AG_USAGE, json, "usage", "--until: %s is not a condition (O5, provisioned, delivered, "
				       "delivered:SERVICE)", w);
		if (!e) return 0;
		p = e + 1;
	}
}

/* one `ubus -S subscribe OBJECT` child: its stdout's read end (fd), or -1 */
struct sub { const char *obj; int pid, fd; u64 next_try; };

static void sub_start(struct sub *s, u64 now)
{
	s->pid = -1;
	s->fd = -1;
	s->next_try = now + W_RESUB_MS;
	int p[2];
	if (pipe2(p, O_CLOEXEC)) return;
	const char *av[] = { ag_p(AG_UBUS), "-S", "subscribe", s->obj, NULL };
	struct proc_io io = { PROC_NULL, p[1], PROC_NULL };
	int pid = proc_spawn(av, NULL, &io, NULL);
	close(p[1]);
	if (pid < 0) { close(p[0]); return; }
	s->pid = pid;
	s->fd = p[0];
}

static void sub_stop(struct sub *s)
{
	if (s->pid > 0) {
		(void)kill(s->pid, SIGTERM);
		(void)proc_wait(s->pid, 1000);
	}
	if (s->fd >= 0) close(s->fd);
	s->pid = s->fd = -1;
}

/* the child has gone (its pipe closed, or it exited): reaped, to be made again later */
static void sub_gone(struct sub *s)
{
	if (s->fd >= 0) close(s->fd);
	s->fd = -1;
	if (s->pid > 0) {
		int st;
		if (waitpid(s->pid, &st, WNOHANG) != s->pid) { (void)kill(s->pid, SIGTERM); (void)proc_wait(s->pid, 1000); }
	}
	s->pid = -1;
}

void ag_line_put(strbuf *sb, const struct ag_line *L)
{
	sb_puts(sb, ",\"line\":{\"ploam\":");
	if (L->ploam >= 0) sb_printf(sb, "%lld", (long long)L->ploam); else sb_puts(sb, "null");
	sb_printf(sb, ",\"omcid_running\":%s,\"service_map\":%s,\"provisioned\":%s,\"internet_services\":%u,\"delivered\":%u,"
		  "\"services\":[", L->omcid ? "true" : "false", L->map_current ? "\"current\"" : "null", L->internet ? "true" : "false",
		  L->internet, L->delivered);
	for (u32 i = 0; i < L->n; i++) {
		const struct ag_svc *s = &L->s[i];
		sb_puts(sb, i ? ",{\"id\":" : "{\"id\":");
		omng_json_str(sb, s->id);
		sb_puts(sb, ",\"purpose\":");
		if (s->purpose[0]) omng_json_str(sb, s->purpose); else sb_puts(sb, "null");
		sb_puts(sb, ",\"role\":");
		if (s->role[0]) omng_json_str(sb, s->role); else sb_puts(sb, "null");
		sb_puts(sb, ",\"delivered\":");
		if (s->delivered[0]) omng_json_str(sb, s->delivered); else sb_puts(sb, "null");
		sb_printf(sb, ",\"internet\":%s}", s->internet ? "true" : "false");
	}
	sb_printf(sb, "],\"cut\":%s}", L->cut ? "true" : "false");
}

int ag_wait(int argc, char **argv)
{
	struct ag_args a;
	int pr = ag_parse(argc, argv, &a);
	if (pr) return pr;
	bool json = a.json;
	if (a.npos) return ag_fail(AG_USAGE, json, "usage", "wait: unknown argument %s", a.pos[0]);
	struct cond c[W_MAX];
	u32 nc = 0;
	if ((pr = conds_of(ag_str(&a, "--until"), json, c, &nc))) return pr;
	u32 tmo = ag_u32(&a, "--timeout", 60);
	if (ag_door() && tmo > W_HTTP_MAX_S)
		return ag_fail(AG_USAGE, json, "usage", "over HTTP --timeout is at most %u s (rpcd ends a call at 30 s): wait again "
			       "after it answers timeout", W_HTTP_MAX_S);
	u64 t0 = mono_ms(), deadline = t0 + (u64)tmo * 1000u, after_until = 0;
	struct sub subs[2] = { { "omci_ngd", -1, -1, 0 }, { "omcid", -1, -1, 0 } };
	u32 n_ev = 0, n_poll = 0;
	bool ever_sub = false, all = false;
	struct ag_line L;
	(void)signal(SIGPIPE, SIG_IGN);
	for (;;) {
		ag_line_read(&L);
		all = true;
		for (u32 i = 0; i < nc; i++) all &= (c[i].holds = cond_holds(&c[i], &L));
		u64 now = mono_ms();
		if (all || now >= deadline) break;
		bool subscribed = false;
		struct pollfd pf[2];
		u32 np = 0;
		for (u32 i = 0; i < 2; i++) {
			if (subs[i].fd < 0 && now >= subs[i].next_try) sub_start(&subs[i], now);
			if (subs[i].fd >= 0) {
				subscribed = ever_sub = true;
				pf[np++] = (struct pollfd){ subs[i].fd, POLLIN, 0 };
			}
		}
		u64 step = now < after_until ? W_AFTER_STEP_MS : subscribed ? W_POLL_SUB_MS : W_POLL_MS;
		if (now + step > deadline) step = deadline - now;
		int r = np ? poll(pf, np, (int)step) : (mono_sleep_ms((u32)step), 0);
		if (r > 0) {
			for (u32 k = 0; k < np; k++) {
				if (!pf[k].revents) continue;
				struct sub *s = subs[0].fd == pf[k].fd ? &subs[0] : &subs[1];
				char b[4096];
				long got = (pf[k].revents & POLLIN) ? read(pf[k].fd, b, sizeof b) : 0;
				if (got > 0) {
					n_ev++;
					after_until = mono_ms() + W_AFTER_MS;
				} else sub_gone(s);
			}
		} else if (r == 0) n_poll++;
	}
	for (u32 i = 0; i < 2; i++) sub_stop(&subs[i]);
	u64 waited = mono_ms() - t0;
	static char ob[16 * 1024];
	strbuf sb;
	sb_init(&sb, ob, sizeof ob);
	if (json) {
		if (all) ag_json_head(&sb, true, "met");
		else {
			ag_json_head(&sb, false, "timeout");
			sb_puts(&sb, ",\"error\":");
			omng_json_str(&sb, "the condition did not hold within the timeout: the line below is the last reading");
		}
		ag_json_clock(&sb);
		sb_puts(&sb, ",\"until\":[");
		for (u32 i = 0; i < nc; i++) {
			char nb[96];
			strbuf n;
			sb_init(&n, nb, sizeof nb);
			cond_name(&c[i], &n);
			sb_puts(&sb, i ? ",{\"cond\":" : "{\"cond\":");
			omng_json_str(&sb, sb_str(&n));
			sb_printf(&sb, ",\"holds\":%s}", c[i].holds ? "true" : "false");
		}
		sb_printf(&sb, "],\"timeout_s\":%u,\"waited_ms\":%llu,\"source\":\"%s\",\"wakeups\":{\"events\":%u,\"polls\":%u}", tmo,
			  (unsigned long long)waited, ever_sub ? "events" : "poll", n_ev, n_poll);
		ag_line_put(&sb, &L);
		sb_printf(&sb, ",\"rc\":%d}\n", all ? AG_OK : AG_TIMEOUT);
	} else {
		for (u32 i = 0; i < nc; i++) {
			cond_name(&c[i], &sb);
			sb_printf(&sb, ": %s\n", c[i].holds ? "holds" : "does not hold");
		}
		sb_printf(&sb, "%s after %llu ms (%s; PLOAM ", all ? "met" : "timed out", (unsigned long long)waited,
			  ever_sub ? "woken by events" : "polled");
		if (L.ploam >= 0) sb_printf(&sb, "O%lld", (long long)L.ploam); else sb_puts(&sb, "unknown");
		sb_printf(&sb, ", internet services %u, delivered %u)\n", L.internet, L.delivered);
	}
	if (!sb_ok(&sb)) return ag_fail(AG_REFUSED, json, "internal", "the answer does not fit its buffer");
	int orc = ag_out(&sb);
	if (orc) return orc;
	if (!all) {
		io_write_str(2, "omng agent: the condition did not hold within the timeout\n");
		return AG_TIMEOUT;
	}
	return AG_OK;
}
