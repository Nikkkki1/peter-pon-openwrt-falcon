/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include "gpon/gpon.h"
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define AG_OMCID_DOWN_S     30u
#define AG_OMCID_RESTARTS   3u
#define AG_O5_GRACE_S       60u
#define AG_O1_S             30u        /* in O1 this long (once synced): revert at once */
#define AG_RESETS_LOOP      3u
#define AG_RESETS_WINDOW_S  600u
#define AG_SETTLE_S         60u        /* the change's re-registration: its first O5 (after its omcid restart or in-process
                                        * re-registration) + this */
#define AG_BETTER_S         120u       /* better: not in O5 at the apply, in O5 now for this long */
#define AG_TICK_MS          1000u
#define AG_COOLDOWN_RETRY_S 15u        /* the deadline's close held by the cool-down: called again after this */
#define AG_CRED_GRACE_S     600u       /* a credential trial's O5 grace: fixes.uc COOLDOWN_S (not being admitted is no rejection) */
#define AG_REJECT_ASKS      3u         /* a refusal candidate the rule calls "not rejected": asked this often, then dropped */
#define AG_REJECT_RETRY_S   5u
#define AG_TV_QUIET_S       50u        /* a TV trial: no TV frame at the router for this long, across two counter reads (tv.json
                                        * reads its counters every 60 s, every 10 s while LuCI watches) */

struct tstate {
	char id[24], boot[48];
	s64 deadline, applied;
	bool keep_if_held, was_o5, omcid_was;
	u32 judge;                  /* the trial's judge classes: bit i = JCLASS[i] (below) */
	bool svc_answered;          /* router: omcid's check saw the router's request answered since the apply */
	int tv_before;              /* tv: TV reached the router at the apply: 1 yes, 0 no, -1 not known */
	bool tv_base_have;          /* the first counter read after the apply (its total and its read time, omcid's mono s) */
	s64 tv_base_pk, tv_base_rs;
	bool tv_after;              /* TV frames reached the router since that read */
	bool before_synced;         /* the journal's line at the apply was synced (O2-O7) */
	bool synced;                /* ... or this timer has seen it synced since: the O1 trigger is armed */
	u64 o1_since_ms;            /* when the line entered O1 (0 = not in O1) */
	bool base_have, moved;      /* the credential trigger: the line state this timer found first, and whether it moved since */
	int base_st, base_prev;
	u32 base_stamp;
	u32 heartbeat_s;
	s64 omcid_pid;              /* the omcid process seen last (0 none) */
	u32 restarts;
	u64 omcid_gone_ms;          /* when omcid was first seen not running (0 = running) */
	u64 o5_lost_ms;             /* when the line left O5 (0 = in O5, or never was) */
	u64 window_ms;              /* the settle point's start: the first O5 after the apply and its omcid restart or in-process
	                             * re-registration (0 = not yet) */
	s64 rr_last;                /* the running omcid's in-process re-registrations, as last read (-1 = not read) */
	bool left_o5;
	u64 o5_since_ms;
	s64 before_omcid_pid;       /* the journal's omcid at the apply (0 unknown) */
	s32 before_n;               /* the OLT's MIB resets in the AG_RESETS_WINDOW_S before the apply (-1 = not known) */
	s64 resets_last;
	u64 reset_t[16];            /* the resets AFTER the line settled (the newest 16) ... */
	u32 nreset;
	u32 after_n;                /* ... and their count */
	bool bounded;               /* a bounded trial — the deadline alone reverts it, the collector starts before */
	u32 collect_s;
	struct timespec beat_seen;
	bool beat_have;
	u64 beat_ms;
	const char *verdict;
};

enum jev { JE_NONE, JE_BETTER, JE_HELD, JE_WAITING };   /* no say · better · held (not better) · not seen yet: pending */
struct jclass {
	const char *name;
	u32 o5_grace_s;
	const char *o5_why;
	const char *(*line)(struct tstate *t, int ploam, int prev, u32 stamp, const char **trigger);
	const char *(*watch)(struct tstate *t, s64 pid);
	enum jev (*evidence)(const struct tstate *t);
};
static const char *cred_line(struct tstate *t, int ploam, int prev, u32 stamp, const char **trigger);
static const char *router_watch(struct tstate *t, s64 pid);
static enum jev router_evidence(const struct tstate *t);
static const char *tv_observe(struct tstate *t, s64 pid);
static enum jev tv_evidence(const struct tstate *t);
static enum jev host_evidence(const struct tstate *t);
static const struct jclass JCLASS[] = {
	{ "credential", AG_CRED_GRACE_S, "the line left O5 and was not back within 10 minutes", cred_line, NULL, NULL },
	{ "router", 0, NULL, NULL, router_watch, router_evidence },
	{ "tv", 0, NULL, NULL, tv_observe, tv_evidence },
	{ "host", 0, NULL, NULL, NULL, host_evidence },
};
#define JC_HAS(t, i) (((t)->judge >> (i)) & 1u)

static bool beat_mtime(struct timespec *ts)
{
	struct stat st;
	if (stat(ag_p(AG_BEAT), &st)) return false;
	*ts = st.st_mtim;
	return true;
}

static struct ag_fbuf g_j;

static int g_onu_fd = -2;

/* the PLOAM state: the driver (own handle), else the monitor's document; -1 unknown. *prev = the state before it (-1 unknown),
 * *stamp = the driver's time stamp of that change (0 from the document, which has none) */
static int ploam_now(int *prev, u32 *stamp)
{
	*prev = -1;
	*stamp = 0;
	if (!ag_root()[0]) {
		if (g_onu_fd == -2) g_onu_fd = gpon_open(GPON_ONU);
		if (g_onu_fd >= 0) {
			struct gpon_ploam_state st;
			if (gpon_onu_ploam_state(g_onu_fd, &st) == 0 && st.curr_state <= 7) {
				*prev = st.previous_state <= 7 ? (int)st.previous_state : -1;
				*stamp = st.elapsed_msec;
				return (int)st.curr_state;
			}
		}
	}
	static struct ag_fbuf b;
	struct jv d = jv_file_grow(ag_p(AG_D_MONITOR), &b);
	if (!d.n || !ag_pid_alive(jv_get_s64(d, "pid", 0))) return -1;
	s64 s = jv_get_s64(d, "monitor.ploam.state", -1), p = jv_get_s64(d, "monitor.ploam.previous", -1);
	*prev = p >= 0 && p <= 7 ? (int)p : -1;
	return s >= 0 && s <= 7 ? (int)s : -1;
}

struct odoc { s64 resets, rr_count; bool rr_active; };
static void omcid_doc(s64 pid, struct odoc *o)
{
	static struct ag_fbuf b;
	struct jv d = jv_file_grow(ag_p(AG_D_OMCID), &b), v;
	bool on = false;
	o->resets = o->rr_count = -1;
	o->rr_active = false;
	if (!d.n || jv_get_s64(d, "pid", 0) != pid) return;
	o->resets = jv_get_s64(d, "omcid.mib_state.resets.olt", -1);
	o->rr_count = jv_get_s64(d, "omcid.reregistrations.count", -1);
	o->rr_active = jv_get(d, "omcid.reregistrations.active", &v) && jv_bool(v, &on) && on;
}

static bool svc_check(s64 pid, s64 applied, char *st, u32 n)
{
	static struct ag_fbuf b;
	struct jv d = jv_file_grow(ag_p(AG_D_SVCMAP), &b);
	s64 since;
	if (!d.n || jv_get_s64(d, "pid", 0) != pid)
		return false;
	since = jv_get_s64(d, "service_check.since_s", -1);
	if (since < 0 || since * 1000 + 999 < applied)
		return false;
	return jv_get_str(d, "service_check.state", st, n);
}

static bool load(struct tstate *t)
{
	struct jv d = jv_file_grow(ag_p(AG_OPEN), &g_j);
	char state[24];
	if (!d.n || !jv_get_str(d, "state", state, sizeof state) ||
	    !(str_eq(state, "trial") || str_eq(state, "applying") || str_eq(state, "reverting"))) return false;
	jv_get_str(d, "id", t->id, sizeof t->id);
	jv_get_str(d, "boot", t->boot, sizeof t->boot);
	t->deadline = jv_get_s64(d, "deadline_up_ms", -1);
	t->applied = jv_get_s64(d, "applied_up_ms", 0);
	t->heartbeat_s = (u32)jv_get_s64(d, "heartbeat_s", 0);
	struct jv v;
	bool b = false;
	t->keep_if_held = jv_get(d, "keep_if_held", &v) && jv_bool(v, &b) && b;
	s64 bp = jv_get_s64(d, "before.ploam", -1);
	t->was_o5 = bp == 5;
	t->before_synced = bp >= 2 && bp <= 7;
	b = false;
	t->omcid_was = jv_get(d, "before.omcid_running", &v) && jv_bool(v, &b) && b;
	t->before_omcid_pid = jv_get_s64(d, "before.omcid_pid", 0);
	/* the trial's judge classes — the journal's `judge`, written by agent.uc from the option table's judge
	 * column (gpon_keys.h; a U-Boot credential's from agent.uc ENV_CRED): a bit per JCLASS row */
	t->judge = 0;
	struct jit it;
	struct jv jk, jc;
	if (jv_get(d, "judge", &v) && jit_start(v, &it))
		while (jit_next(&it, &jk, &jc)) {
			char cls[16];
			if (!jv_str(jc, cls, sizeof cls)) continue;
			for (u32 i = 0; i < ARRAY_LEN(JCLASS); i++)
				if (str_eq(cls, JCLASS[i].name)) t->judge |= 1u << i;
		}
	b = false;
	t->tv_before = (jv_get(d, "before.tv.reached_router", &v) && jv_bool(v, &b)) ? (b ? 1 : 0) : -1;
	s64 cs = jv_get_s64(d, "bounded.collect_s", -1);
	t->bounded = cs >= 0;
	t->collect_s = cs >= 0 ? (u32)cs : 0;
	return true;
}

/* the running omcid's tv.json — the router's LAN port's multicast frame total (one counter for every TV
 * service: the first service that carries it), when omcid read it (mono s), and the channels the router holds. false = none */
static bool tv_read(s64 pid, s64 *pk, s64 *rs, s64 *ch)
{
	static struct ag_fbuf b;
	struct jv d = jv_file_grow(ag_p(AG_D_TV), &b);
	if (!d.n || jv_get_s64(d, "pid", 0) != pid)
		return false;
	for (u32 i = 0; i < 8; i++) {
		char path[64];
		snprintf(path, sizeof path, "services.%u.traffic.to_router_packets", i);
		struct jv v;
		if (!jv_get(d, path, &v)) break;
		if (!jv_s64(v, pk)) continue;
		snprintf(path, sizeof path, "services.%u.traffic.read_s", i);
		*rs = jv_get_s64(d, path, -1);
		*ch = jv_get_s64(d, "watching.channels", 0);
		return *rs >= 0;
	}
	return false;
}

/* a TV trial's observation: the reason to revert now, or NULL (t->tv_after once TV frames reached the router since the apply) */
static const char *tv_observe(struct tstate *t, s64 pid)
{
	s64 pk = 0, rs = -1, ch = 0;
	if (pid <= 0 || !tv_read(pid, &pk, &rs, &ch) || rs * 1000 + 999 < t->applied)
		return NULL;                                    /* (no read since the apply yet) */
	if (!t->tv_base_have || pk < t->tv_base_pk) {          /* (the first read after the apply, or a counter made again) */
		t->tv_base_have = true;
		t->tv_base_pk = pk;
		t->tv_base_rs = rs;
		return NULL;
	}
	if (pk > t->tv_base_pk) {
		t->tv_after = true;
		return NULL;
	}
	if (t->tv_before == 1 && !t->tv_after && ch > 0 && rs - t->tv_base_rs >= (s64)AG_TV_QUIET_S)
		return "TV stopped reaching the router after the change: no TV frame at its port for 50 seconds while it still holds a channel";
	return NULL;
}

/* tv: held / better only once TV frames reached the router after the change (better when TV did not reach it at the apply) */
static enum jev tv_evidence(const struct tstate *t)
{
	return !t->tv_after ? JE_WAITING : (t->tv_before == 1) ? JE_HELD : JE_BETTER;
}

/* credential: the refusal trigger (the header's `refused`) — a refusal counts only once the line moved after this timer's first
 * look */
static const char *cred_line(struct tstate *t, int ploam, int prev, u32 stamp, const char **trigger)
{
	if (ploam < 0) return NULL;
	if (!t->base_have) {
		t->base_have = true;
		t->base_st = ploam;
		t->base_prev = prev;
		t->base_stamp = stamp;
	} else if (ploam != t->base_st || prev != t->base_prev || stamp != t->base_stamp) t->moved = true;
	if (t->moved && ploam == 7) {
		*trigger = "disabled";
		return "the OLT refused the new credentials: it switched the module off (O7)";
	}
	if (t->moved && ploam == 2 && prev >= 3 && prev <= 5) {
		*trigger = "refused";
		return "the OLT refused the new credentials";
	}
	return NULL;
}

/* router: the SERVICE — a router-side change the router's own requests show working or not: omcid watched
 * them since the change (its service-level check): asked and never answered = revert at once (no OLT re-registration is
 * involved: no trigger, as the omcid / O1 ones); answered = better (the line itself never moves for such a change, so the PLOAM
 * verdict alone always read "held") */
static const char *router_watch(struct tstate *t, s64 pid)
{
	char cs[16];
	if (pid > 0 && svc_check(pid, t->applied, cs, sizeof cs)) {
		if (str_eq(cs, "unanswered"))
			return "the router's DHCP / PPPoE requests got no answer after the change";
		if (str_eq(cs, "answered")) t->svc_answered = true;
	}
	return NULL;
}
static enum jev router_evidence(const struct tstate *t)
{
	return t->svc_answered ? JE_BETTER : JE_NONE;
}

static enum jev host_evidence(const struct tstate *t)
{
	(void)t;
	return JE_WAITING;
}

/* the strongest evidence of the trial's classes (JE_NONE: none has a say) */
static enum jev class_evidence(const struct tstate *t)
{
	enum jev e = JE_NONE;
	for (u32 i = 0; i < ARRAY_LEN(JCLASS); i++)
		if (JC_HAS(t, i) && JCLASS[i].evidence) {
			enum jev c = JCLASS[i].evidence(t);
			if (c > e) e = c;
		}
	return e;
}

static void write_verdict(const char *v)
{
	(void)io_replace_file(ag_p(AG_RUN_DIR "/agent.verdict"), v, strlen(v), 0644);
}

/* the environment of agent.uc's children: PATH, and the sandbox's variables when a test set them */
static const char *const *close_env(void)
{
	static char envs[8][400];
	static const char *envp[9];
	u32 k = 0;
	static const char *const pass[] = { "OMNG_AGENT_ROOT", "OMNG_AGENT_LIB", "OMNG_AGENT_UCODE", "OMNG_AGENT_SELF",
					    "OMCI_ASSIST_LIB", "OMNG_AGENT_TEST_EVENTS" };
	snprintf(envs[k], sizeof envs[k], "PATH=%s", PROC_PATH);
	envp[k] = envs[k];
	k++;
	for (u32 i = 0; i < ARRAY_LEN(pass) && k < 8; i++) {
		const char *v = getenv(pass[i]);
		if (!v) continue;
		snprintf(envs[k], sizeof envs[k], "%s=%s", pass[i], v);
		envp[k] = envs[k];
		k++;
	}
	envp[k] = NULL;
	return envp;
}

/* run agent.uc's `close <action> timer [--why …] [--trigger deadline|refused]` (action revert | keep): its exit code, or -1. The
 * timer executes agent.uc itself: the closer `timer` is this process's, never a word an API caller can pass */
static int run_close(const char *action, const char *why, const char *trigger)
{
	char prog[320], bin[320];
	ag_ucode_paths(prog, sizeof prog, bin, sizeof bin);
	const char *av[10] = { bin, prog, "close", action, "timer", NULL, NULL, NULL, NULL, NULL };
	u32 a = 5;
	if (why) { av[a++] = "--why"; av[a++] = why; }
	if (trigger) { av[a++] = "--trigger"; av[a++] = trigger; }
	const char *const *envp = close_env();
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_INHERIT };
	int pid = proc_spawn(av, envp, &io, NULL);
	if (pid < 0) return -1;
	int st = proc_wait(pid, 180000);
	if (st < 0) return -1;
	return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static char g_pidfile[320];
static void on_term(int sig)
{
	(void)sig;
	(void)unlink(g_pidfile);
	_exit(0);
}

/* the experiment is closed: this instance is not needed any more (procd would otherwise respawn it). `stop timer`: THIS
 * instance only (rc.common's procd stop takes an instance name) — a bare `stop` would end the idle switch-off's instance too */
static void stop_instance(void)
{
	struct stat st;
	(void)unlink(ag_p(AG_RUN_DIR "/agent.timer.pid"));
	if (stat(ag_p(AG_INIT), &st)) return;
	const char *av[] = { ag_p(AG_INIT), "stop", "timer", NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int pid = proc_spawn(av, NULL, &io, NULL);
	if (pid > 0) (void)proc_wait(pid, 15000);
}

/* the change's re-registration settled: AG_SETTLE_S after its settle point */
static bool settled(const struct tstate *t, u64 now)
{
	return t->window_ms && now >= t->window_ms + AG_SETTLE_S * 1000u;
}

/* a reset loop before the apply: its count over AG_RESETS_WINDOW_S, as the trigger counts one after */
static bool loop_before(const struct tstate *t)
{
	return t->before_n >= (s32)AG_RESETS_LOOP;
}

static void measure_before(struct tstate *t)
{
	u64 to = t->applied > 0 ? (u64)t->applied : 0, w = AG_RESETS_WINDOW_S * 1000u, from = to > w ? to - w : 0, oldest = 0;
	bool complete = false;
	s32 n = ag_rec_olt_resets(from, to, &complete, &oldest);
	t->before_n = (n >= (s32)AG_RESETS_LOOP || complete) ? n : -1;
	if (t->before_n > 0 && !complete) {
		u64 lo = oldest > from ? oldest : from, span = to > lo ? to - lo : 0, r;
		if (span < AG_SETTLE_S * 1000u) span = AG_SETTLE_S * 1000u;
		r = (u64)t->before_n * w / span;
		t->before_n = r > (u64)INT32_MAX ? INT32_MAX : (s32)r;
	}
}

/* the verdict while nothing is worse (the header's list) */
static const char *judge(const struct tstate *t, u64 now, int ploam)
{
	bool st = settled(t, now);
	enum jev ev = class_evidence(t);                        /* (a class whose evidence is not seen yet holds the verdict pending) */
	if (loop_before(t)) {
		/* the rates: the loop's before, the resets since the line settled; compared once the old rate would have brought 2 */
		u64 w = AG_RESETS_WINDOW_S * 1000u, obs = st ? now - (t->window_ms + AG_SETTLE_S * 1000u) : 0;
		u64 need = 2u * w / (u64)t->before_n;
		if (need < AG_SETTLE_S * 1000u) need = AG_SETTLE_S * 1000u;
		if (!t->window_ms) return ploam < 0 ? "no-signal" : "pending";
		if (!st || obs < need) return "settling";
		if (ev == JE_WAITING) return "pending";
		return (ploam == 5 && (u64)t->after_n * w * 2u <= (u64)t->before_n * obs) ? "better" : "same";
	}
	if (t->was_o5) {
		if (t->window_ms && !st) return "settling";
		if (!(ploam == 5 && st && !t->after_n)) return "pending";
		return ev == JE_WAITING ? "pending" : ev == JE_BETTER ? "better" : "held";
	}
	if (ev == JE_WAITING)
		return ploam < 0 ? "no-signal" : "pending";
	if (ploam == 5 && t->o5_since_ms && now - t->o5_since_ms >= AG_BETTER_S * 1000u && st && !t->after_n) return "better";
	if (ploam == 5 && t->o5_since_ms) return "settling";
	return ploam < 0 ? "no-signal" : "pending";
}

static void resettle(struct tstate *t)
{
	t->window_ms = 0;
	t->nreset = 0;
	t->after_n = 0;
}

/* one observation: the reason to revert now, or NULL (*trigger = "refused" for the credential trigger, else unchanged) */
static const char *observe(struct tstate *t, u64 now, const char **trigger)
{
	s64 pid = ag_pid_of("omcid");
	struct odoc od = { -1, -1, false };
	if (pid > 0) omcid_doc(pid, &od);
	if (pid <= 0) {
		if (!t->omcid_gone_ms) t->omcid_gone_ms = now ? now : 1;
	} else {
		t->omcid_gone_ms = 0;
		if (t->omcid_pid > 0 && pid != t->omcid_pid) t->restarts++;
		if (pid != t->omcid_pid) {
			t->resets_last = od.resets;
			if (t->before_omcid_pid > 0 && pid != t->before_omcid_pid) resettle(t);
		}
		if (od.rr_active || (pid == t->omcid_pid && od.rr_count >= 0 && t->rr_last >= 0 && od.rr_count != t->rr_last))
			resettle(t);
		if (od.rr_count >= 0 || pid != t->omcid_pid) t->rr_last = od.rr_count;
		t->omcid_pid = pid;
	}
	int prev = -1;
	u32 stamp = 0;
	int ploam = ploam_now(&prev, &stamp);
	/* the classes' line triggers (credential: the OLT's refusal) */
	u32 grace = AG_O5_GRACE_S;
	const char *grace_why = "the line left O5 and was not back within 60 seconds";
	for (u32 i = 0; i < ARRAY_LEN(JCLASS); i++) {
		if (!JC_HAS(t, i)) continue;
		if (JCLASS[i].o5_grace_s > grace) {
			grace = JCLASS[i].o5_grace_s;
			grace_why = JCLASS[i].o5_why;
		}
		const char *w = JCLASS[i].line ? JCLASS[i].line(t, ploam, prev, stamp, trigger) : NULL;
		if (w) return w;
	}
	/* the O1 trigger (above): a run of O1 readings; O0 / unknown break it (no revert on a state that cannot be read) */
	if (ploam >= 2 || t->before_synced) t->synced = true;
	if (ploam == 1) {
		if (!t->o1_since_ms) t->o1_since_ms = now ? now : 1;
	} else t->o1_since_ms = 0;
	if (ploam == 5) {
		t->o5_lost_ms = 0;
		if (!t->o5_since_ms) t->o5_since_ms = now;
		/* the settle point: the first O5 after the apply (and after the change's omcid restart or in-process re-registration:
		 * resettle) */
		if (!t->window_ms) t->window_ms = now ? now : 1;
	} else if (ploam >= 0) {
		t->o5_since_ms = 0;
		if (t->was_o5 && !t->o5_lost_ms) { t->o5_lost_ms = now ? now : 1; t->left_o5 = true; }
	}
	if (pid > 0) {
		s64 r = od.resets;
		if (r >= 0 && t->resets_last >= 0 && r > t->resets_last && settled(t, now)) {
			for (s64 i = t->resets_last; i < r; i++) {
				if (t->nreset == ARRAY_LEN(t->reset_t)) {
					memmove(t->reset_t, t->reset_t + 1, sizeof t->reset_t - sizeof t->reset_t[0]);
					t->nreset--;
				}
				t->reset_t[t->nreset++] = now;
				t->after_n++;
			}
		}
		if (r >= 0) t->resets_last = r;
	}
	if (t->omcid_was && t->omcid_gone_ms && now - t->omcid_gone_ms >= AG_OMCID_DOWN_S * 1000u)
		return "omcid has not been running for 30 seconds";
	if (t->restarts >= AG_OMCID_RESTARTS) return "omcid restarted 3 times since the change";
	if (t->synced && t->o1_since_ms && now - t->o1_since_ms >= AG_O1_S * 1000u)
		return "the line lost downstream sync (O1: no light reaches the module, or its optics) for 30 seconds";
	if (t->was_o5 && t->o5_lost_ms && now - t->o5_lost_ms >= grace * 1000u)
		return grace_why;
	u32 inwin = 0;
	for (u32 i = 0; i < t->nreset; i++)
		if (now - t->reset_t[i] <= AG_RESETS_WINDOW_S * 1000u) inwin++;
	if (inwin >= AG_RESETS_LOOP && !loop_before(t))
		return "after the change settled, the operator reset the MIB 3 times within 10 minutes: a reset loop the line did not have "
		       "before it";
	struct timespec bt;
	if (beat_mtime(&bt) && (!t->beat_have || bt.tv_sec != t->beat_seen.tv_sec || bt.tv_nsec != t->beat_seen.tv_nsec)) {
		t->beat_seen = bt;
		t->beat_have = true;
		t->beat_ms = now;
	}
	if (!t->beat_ms) t->beat_ms = now ? now : 1;
	if (t->heartbeat_s && now - t->beat_ms >= (u64)t->heartbeat_s * 1000u) return "the agent stopped calling (heartbeat)";
	/* the classes' own evidence (router: the service; tv: TV at the router) */
	for (u32 i = 0; i < ARRAY_LEN(JCLASS); i++) {
		const char *cw = JC_HAS(t, i) && JCLASS[i].watch ? JCLASS[i].watch(t, pid) : NULL;
		if (cw) return cw;
	}
	t->verdict = judge(t, now, ploam);
	return NULL;
}

/* a bounded trial's evidence collector, `agent.uc collect E<n>`, DETACHED (its own session: agent.uc's close kills
 * that session, never waits for it). agent.collect.pid holds "PID E<n>" — "0 E<n>" before the start, so a successor of a killed
 * timer that finds the file for this experiment starts none. -> its pid (this process reaps it), 0 started already, -1 failed */
static int start_collector(const char *id)
{
	char prog[320], bin[320], line[48], pf[320];
	strlcpy(pf, ag_p(AG_RUN_DIR "/agent.collect.pid"), sizeof pf);      /* (a copy: ag_p's buffers are a ring of 8) */
	char cur[48] = "";
	if (io_read_file(pf, cur, sizeof cur) > 0) {
		char *sp = strchr(cur, ' ');
		if (sp) {
			char *nl = strchr(sp + 1, '\n');
			if (nl) *nl = 0;
			if (str_eq(sp + 1, id)) return 0;
		}
	}
	snprintf(line, sizeof line, "0 %s\n", id);
	(void)io_replace_file(pf, line, strlen(line), 0644);
	ag_ucode_paths(prog, sizeof prog, bin, sizeof bin);
	const char *av[] = { bin, prog, "collect", id, NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	struct proc_opt opt = { .setsid = true, .keep = NULL, .nkeep = 0 };
	int pid = proc_spawn(av, close_env(), &io, &opt);
	if (pid < 0) return -1;
	snprintf(line, sizeof line, "%d %s\n", pid, id);
	(void)io_replace_file(pf, line, strlen(line), 0644);
	return pid;
}

int ag_timer(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	slog_open("omng agent", 0, LOG_DAEMON);
	char pid[24], cur[48];
	snprintf(pid, sizeof pid, "%d\n", (int)getpid());
	(void)mkdir(ag_p(AG_RUN_DIR), 0755);
	strlcpy(g_pidfile, ag_p(AG_RUN_DIR "/agent.timer.pid"), sizeof g_pidfile);
	struct sigaction sa;
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_term;
	sigemptyset(&sa.sa_mask);
	(void)sigaction(SIGTERM, &sa, NULL);
	(void)sigaction(SIGINT, &sa, NULL);
	(void)io_replace_file(g_pidfile, pid, strlen(pid), 0644);
	struct tstate t;
	memset(&t, 0, sizeof t);
	t.resets_last = -1;
	t.rr_last = -1;
	t.verdict = "pending";
	if (!load(&t)) {
		stop_instance();
		return 0;
	}
	ag_boot_id(cur, sizeof cur);
	if (!str_eq(cur, t.boot)) {
		/* the boot step owns an experiment of another boot (it rewrites the journal for this one when it keeps it) */
		slog(LOG_NOTICE, "agent: experiment %s belongs to an earlier boot; the boot step decides it", t.id);
		stop_instance();
		return 0;
	}
	measure_before(&t);                                             /* (the rate before the apply: once per experiment) */
	u32 tick = 0, failures = 0;
	u64 retry_at = 0;
	const char *why = NULL, *trig = NULL;
	bool held_noted = false, bounded_noted = false, coll_started = false;
	int coll_pid = -1;
	u32 asks = 0;
	char last_v[24] = "";
	for (;;) {
		struct tstate fresh = t;
		if (!load(&fresh)) break;                               /* closed: confirmed, reverted, or another experiment */
		if (!str_eq(fresh.id, t.id)) {                          /* --join keeps the id; a new id = a new experiment */
			memset(&t, 0, sizeof t);
			t.resets_last = -1;
			t.rr_last = -1;
			t.verdict = "pending";
			t.applied = fresh.applied;
			measure_before(&t);                             /* (the rate before the apply: once per experiment) */
			coll_started = bounded_noted = false;
		}
		/* the journal's own fields may move (extend, join): keep the observations, take its settings */
		strlcpy(t.id, fresh.id, sizeof t.id);
		t.deadline = fresh.deadline;
		t.keep_if_held = fresh.keep_if_held;
		t.heartbeat_s = fresh.heartbeat_s;
		t.was_o5 = fresh.was_o5;
		t.before_synced = fresh.before_synced;
		t.omcid_was = fresh.omcid_was;
		t.before_omcid_pid = fresh.before_omcid_pid;
		t.judge = fresh.judge;
		t.tv_before = fresh.tv_before;
		t.bounded = fresh.bounded;
		t.collect_s = fresh.collect_s;
		u64 now = ag_uptime_ms();
		const char *wt = NULL;
		const char *w = observe(&t, now, &wt);
		if (coll_pid > 0) {                                     /* (the collector's end: reaped, whoever ended it) */
			int cst;
			if (waitpid(coll_pid, &cst, WNOHANG) == coll_pid) coll_pid = -1;
		}
		if (t.bounded) {
			/* the deadline alone reverts a bounded trial — a trigger is said once and judged in the verdict */
			if (w && !bounded_noted) {
				slog(LOG_NOTICE, "agent: bounded trial %s: %s — it reverts at its deadline, after its evidence", t.id, w);
				bounded_noted = true;
			}
			if (w) {
				write_verdict("worse");
				strlcpy(last_v, "worse", sizeof last_v);
			}
			w = NULL;
			wt = NULL;
			if (!coll_started && t.deadline >= 0 && now + (u64)t.collect_s * 1000u >= (u64)t.deadline && now < (u64)t.deadline) {
				int cp = start_collector(t.id);
				coll_started = true;                    /* (once: 0 = a predecessor's already started) */
				if (cp > 0) {
					coll_pid = cp;
					slog(LOG_NOTICE, "agent: bounded trial %s: its evidence collector started (%u s before the revert)", t.id,
					     (unsigned)(((u64)t.deadline - now) / 1000u));
				} else if (cp < 0)
					slog(LOG_ERR, "agent: bounded trial %s: its evidence collector could not be started; it reverts at its deadline "
					     "all the same", t.id);
			}
		}
		if (w) {
			if (trig && str_eq(trig, "deadline")) { retry_at = 0; held_noted = false; }   /* (held by the cool-down: this one goes now) */
			why = w;
			trig = wt;
		}
		if (tick++ % 10 == 0 || w) {
			const char *v = (w || bounded_noted) ? "worse" : t.verdict;
			if (!str_eq(v, last_v)) { write_verdict(v); strlcpy(last_v, v, sizeof last_v); }
		}
		if (!why && t.deadline >= 0 && now >= (u64)t.deadline) {
			if (t.keep_if_held && (str_eq(t.verdict, "held") || str_eq(t.verdict, "better"))) {
				int rc = run_close("keep", NULL, NULL);
				if (rc == 0 || rc == AG_NOTHING) {
					slog(LOG_NOTICE, "agent: experiment %s kept at its deadline (verdict %s)", t.id, t.verdict);
					break;
				}
				if (rc == AG_BUSY) {                   /* (the lock is another write's: keep it at the next tick, as decided) */
					mono_sleep_ms(AG_TICK_MS);
					continue;
				}
			}
			why = t.bounded ? "the bounded trial's time ran out: it always reverts" : "the trial's time ran out without a confirm";
			trig = "deadline";
		}
		if (why && now >= retry_at) {
			if (!held_noted) slog(LOG_NOTICE, "agent: reverting experiment %s: %s", t.id, why);
			int rc = run_close("revert", why, trig);
			if (rc == 0 || rc == AG_NOTHING) break;
			if (rc == AG_NEED_ACK && trig && str_eq(trig, "refused")) {
				/* the rule found no rejection: the OLT has not admitted the module yet — ask again shortly, then drop the
				 * candidate and look for the next fall from where the line is now */
				if (++asks >= AG_REJECT_ASKS) {
					why = NULL;
					trig = NULL;
					asks = 0;
					t.base_have = false;
					t.moved = false;
				} else retry_at = now + AG_REJECT_RETRY_S * 1000u;
				mono_sleep_ms(AG_TICK_MS);
				continue;
			}
			if (rc == AG_NEED_ACK && trig && str_eq(trig, "deadline")) {
				/* the cool-down holds the deadline's revert while the apply's outcome is not known (above); another trigger
				 * found meanwhile replaces this reason at the next tick and reverts at once */
				if (!held_noted) {
					slog(LOG_NOTICE, "agent: experiment %s: its revert waits for the outcome of the change (at most 10 minutes "
					     "after it)", t.id);
					held_noted = true;
				}
				retry_at = now + AG_COOLDOWN_RETRY_S * 1000u;
				mono_sleep_ms(AG_TICK_MS);
				continue;
			}
			if (rc == AG_BUSY) {
				retry_at = now + (t.bounded ? 1000u : 5000u);
				mono_sleep_ms(AG_TICK_MS);
				continue;
			}
			failures++;
			slog(LOG_ERR, "agent: the revert of experiment %s failed (exit %d), attempt %u of 3", t.id, rc, failures);
			if (failures >= 3) {
				slog(LOG_ERR, "agent: experiment %s could not be reverted; the next boot reverts it before omcid starts", t.id);
				break;
			}
			static const u32 back[] = { 10, 30, 60 };
			retry_at = now + (u64)back[failures - 1] * 1000u;
		}
		mono_sleep_ms(AG_TICK_MS);
	}
	stop_instance();
	return 0;
}
