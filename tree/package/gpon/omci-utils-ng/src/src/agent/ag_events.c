/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "ag.h"
#include "trace_dec.h"
#include "io/io.h"
#include "mono/mono.h"
#include "parse/parse.h"
#include "proc/proc.h"
#include "../common/omng_status.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define EV_MAX 2048
#define REF_BURST_MS 2000u      /* refused: the same (class, action, result) within this of the previous one = one event */
struct ev {
	u64 t;
	u8 kind;                /* an index of KIND */
	u32 k;                  /* the rank among same-time events (set after sorting) */
	u32 off, len;           /* the event's extra JSON members (",\"x\":…") in g_em->extra */
	u32 count;              /* refused: the burst's answers (0: no count member) */
};
enum { K_BOOT, K_PLOAM, K_PLOAM_MSG, K_ALARM, K_LINK, K_OPTIC, K_DROP, K_MIB_RESET, K_MIB_UPLOAD, K_REFUSED, K_OMCID, K_AGENT,
       K_RX_DIP, K_N };
static const char *const KIND[K_N] = { "boot", "ploam", "ploam_msg", "alarm", "link", "optic", "drop", "mib_reset", "mib_upload",
				       "refused", "omcid_start", "agent", "rx_dip" };
struct ev_mem {
	struct ev ev[EV_MAX];
	char extra[384 * 1024];
	char ob[AG_REPLY_MAX + 64 * 1024];
	char hb[AG_REPLY_MAX + 64 * 1024];
};
static struct ev_mem *g_em;
static struct ev *g_ev;         /* g_em->ev */
static u32 g_nev;
static strbuf g_x;              /* into g_em->extra */
static char g_lost[12288];

static struct ev *add(u64 t, u8 kind)
{
	if (g_nev >= EV_MAX) return NULL;
	struct ev *e = &g_ev[g_nev++];
	e->t = t;
	e->kind = kind;
	e->off = g_x.len;
	e->len = 0;
	e->count = 0;
	return e;
}

static void done(struct ev *e)
{
	if (e) e->len = g_x.len - e->off;
}

/* one loss row: kind's source dropped `dropped` entries (< 0: not counted); from_ms = its oldest entry still held */
static void lost_add(u8 kind, const char *source, s64 dropped, u64 from_ms)
{
	char row[192], d[24];
	if (dropped < 0) strlcpy(d, "null", sizeof d);
	else snprintf(d, sizeof d, "%lld", (long long)dropped);
	snprintf(row, sizeof row, "%s{\"kind\":\"%s\",\"source\":\"%s\",\"dropped\":%s,\"from_t_ms\":%llu}", g_lost[0] ? "," : "",
		 KIND[kind], source, d, (unsigned long long)from_ms);
	strlcat(g_lost, row, sizeof g_lost);
}

/* one GAP row: kind's device was not read in [gap_from, gap_to] (gap_to < 0: still open, not read now) — dropped null
 * (no driver counts those elements), from_t_ms = the moment the source is complete again (null while open) */
static void lost_gap(u8 kind, const char *source, u64 gap_from, s64 gap_to)
{
	char row[256], to[24];
	if (gap_to < 0) strlcpy(to, "null", sizeof to);
	else snprintf(to, sizeof to, "%lld", (long long)gap_to);
	snprintf(row, sizeof row, "%s{\"kind\":\"%s\",\"source\":\"%s\",\"dropped\":null,\"from_t_ms\":%s,\"gap\":{\"from_ms\":%llu,"
		 "\"to_ms\":%s}}", g_lost[0] ? "," : "", KIND[kind], source, to, (unsigned long long)gap_from, to);
	strlcat(g_lost, row, sizeof g_lost);
}

/* the window (cursor .. now) reaches before a source's oldest held entry: from the start, or a cursor older than it */
static bool reaches(bool from_start, u64 since_t, u64 oldest)
{
	return from_start || oldest == UINT64_MAX || since_t < oldest;
}

/* --------------------------------------------------------------------------------------------- events.json (omci_ngd) */
static struct ag_fbuf g_evdoc;
/* drops.json, read once per collect (read_ngd takes its `restarts`, read_drops its records and `replaced`) */
static struct ag_fbuf g_dropbuf;
static struct jv g_drops;

/* one ring's entries as events; *oldest = its oldest entry's time (UINT64_MAX: none) */
static void ring(struct jv d, const char *path, u8 kind, u64 *oldest)
{
	struct jv arr, e, v;
	struct jit it;
	if (!jv_get(d, path, &arr) || !jit_start(arr, &it)) return;
	while (jit_next(&it, NULL, &e)) {
		s64 t = jv_get_s64(e, "mono_ms", -1);
		if (t < 0) continue;
		if ((u64)t < *oldest) *oldest = (u64)t;
		struct ev *x = add((u64)t, kind);
		if (!x) return;
		struct jit it2;
		struct jv k;
		if (jit_start(e, &it2))
			while (jit_next(&it2, &k, &v)) {
				if (k.n == 9 && !memcmp(k.p, "\"mono_ms\"", 9)) continue;
				if (k.n == 12 && !memcmp(k.p, "\"elapsed_ms\"", 12)) continue;   /* = driver_ms (a v1 key) */
				if (k.n == 11 && !memcmp(k.p, "\"driver_ms\"", 11)) continue;
				sb_putc(&g_x, ',');
				if (k.n == 6 && !memcmp(k.p, "\"kind\"", 6)) sb_puts(&g_x, "\"type\"");   /* (the event's kind is ours) */
				else sb_putn(&g_x, k.p, k.n);
				sb_putc(&g_x, ':');
				jv_put(&g_x, v);
			}
		done(x);
	}
}

/* the rings, and what each LOST: its own counter (lost{}: entries pushed out of the full ring since omci_ngd started) */
static void read_ngd(u64 since_t, bool from_start, u32 kinds)
{
	static const struct { const char *path, *lost, *source; u8 kind; } R[] = {
		{ "ngd_events.timeline", "ngd_events.lost.timeline", "timeline", K_PLOAM },
		{ "ngd_events.alarms", "ngd_events.lost.alarms", "alarms", K_ALARM },
		{ "ngd_events.link", "ngd_events.lost.link", "link", K_LINK },
		{ "ngd_events.optic_states", "ngd_events.lost.optic_states", "optic_states", K_OPTIC },
		{ "ngd_events.rx_dips", "ngd_events.lost.rx_dips", "rx_dips", K_RX_DIP },   /* the daemon's own observation */
	};
	struct jv d = jv_file_grow(ag_p(AG_D_EVENTS), &g_evdoc), v;
	if (!d.n) return;
	for (u32 i = 0; i < ARRAY_LEN(R); i++) {
		u64 oldest = UINT64_MAX;
		ring(d, R[i].path, R[i].kind, &oldest);
		s64 n = jv_get_s64(d, R[i].lost, 0);
		if (n > 0 && (kinds & (1u << R[i].kind)) && reaches(from_start, since_t, oldest))
			lost_add(R[i].kind, R[i].source, n, oldest == UINT64_MAX ? 0 : oldest);
	}
	/* the PLOAM messages: the 48-entry ring + the entries it pushed out near a state change (ploam_kept). Gone for good: every
	 * entry pushed out of the ring (lost.ploam) that ploam_kept does not hold now (never kept, or kept and pushed out of it) */
	u64 oldest = UINT64_MAX, kept_oldest = UINT64_MAX;
	ring(d, "ngd_events.ploam", K_PLOAM_MSG, &oldest);
	ring(d, "ngd_events.ploam_kept", K_PLOAM_MSG, &kept_oldest);
	s64 pushed = jv_get_s64(d, "ngd_events.lost.ploam", 0), held = jv_get(d, "ngd_events.ploam_kept", &v) ? (s64)jv_count(v) : 0;
	if (pushed > held && (kinds & (1u << K_PLOAM_MSG)) && reaches(from_start, since_t, oldest))
		lost_add(K_PLOAM_MSG, "ploam", pushed - held, oldest == UINT64_MAX ? 0 : oldest);
	/* THE GAPS: the windows omci_ngd did not read a device (its overflow flag, a stall, a handle down) — events.json
	 * gaps[], newest first; a window is said for every kind that device feeds when the asked window reaches it */
	struct jv gaps, gp;
	struct jit gi;
	u64 gap_oldest = UINT64_MAX;
	if (jv_get(d, "ngd_events.gaps", &gaps) && jit_start(gaps, &gi))
		while (jit_next(&gi, NULL, &gp)) {
			char dev[8] = "", cause[16] = "", src[32];
			s64 from = jv_get_s64(gp, "from_ms", -1), to = jv_get_s64(gp, "to_ms", -1);
			if (from < 0 || !jv_get_str(gp, "device", dev, sizeof dev) || !jv_get_str(gp, "cause", cause, sizeof cause))
				continue;
			if ((u64)from < gap_oldest) gap_oldest = (u64)from;
			if (!(from_start || to < 0 || since_t < (u64)to)) continue;
			snprintf(src, sizeof src, "%s %s", dev, cause);
			static const u8 ONU_K[] = { K_PLOAM, K_PLOAM_MSG, K_ALARM, K_LINK }, OPT_K[] = { K_OPTIC, K_ALARM };
			bool onu_dev = str_eq(dev, "onu");
			const u8 *ks = onu_dev ? ONU_K : OPT_K;
			u32 nk = onu_dev ? ARRAY_LEN(ONU_K) : ARRAY_LEN(OPT_K);
			for (u32 i = 0; i < nk; i++)
				if (kinds & (1u << ks[i])) lost_gap(ks[i], src, (u64)from, to);
		}
	/* gap windows pushed out of their own ring (lost.gaps): before the oldest one held, more windows may hide */
	if (jv_get_s64(d, "ngd_events.lost.gaps", 0) > 0 && gap_oldest != UINT64_MAX && reaches(from_start, since_t, gap_oldest)) {
		static const u8 GK[] = { K_PLOAM, K_PLOAM_MSG, K_ALARM, K_LINK, K_OPTIC };
		for (u32 i = 0; i < ARRAY_LEN(GK); i++)
			if (kinds & (1u << GK[i])) lost_add(GK[i], "gaps", -1, gap_oldest);
	}
	/* AN omci_ngd RESTART OF THIS BOOT: the rings and their lost{} counters are the running daemon's, so what an earlier
	 * omci_ngd held is gone and counted nowhere — complete only from the running one's subscription (since_ms of the device the
	 * kind comes from; alarm: both devices). The restart count is the drop store's (it outlives a daemon: drops.json restarts) */
	if (jv_get_s64(g_drops, "drops.restarts", 0) <= 0) return;
	s64 onu = jv_get_s64(d, "ngd_events.onu.since_ms", -1), opt = jv_get_s64(d, "ngd_events.optic.since_ms", -1);
	static const u8 RK[] = { K_PLOAM, K_PLOAM_MSG, K_ALARM, K_LINK, K_OPTIC, K_RX_DIP };
	for (u32 i = 0; i < ARRAY_LEN(RK); i++) {   /* (rx_dip: the running daemon's ring, from about its start — its subscription) */
		s64 from = (RK[i] == K_OPTIC || RK[i] == K_RX_DIP) ? opt : RK[i] == K_ALARM ? (onu > opt ? onu : opt) : onu;
		if (from > 0 && (kinds & (1u << RK[i])) && reaches(from_start, since_t, (u64)from))
			lost_add(RK[i], "omci_ngd restart", -1, (u64)from);
	}
}

static void read_drops(u64 since_t, bool from_start, u32 kinds)
{
	struct jv d = g_drops, arr, e, k, v;
	struct jit it, im;
	u64 oldest = UINT64_MAX;
	if (!d.n || !jv_get(d, "drops.records", &arr) || !jit_start(arr, &it)) return;
	while (jit_next(&it, NULL, &e)) {
		s64 t = jv_get_s64(e, "mono_ms", -1);
		struct ev *x;
		if (t >= 0 && (u64)t < oldest) oldest = (u64)t;
		if (t < 0 || !(x = add((u64)t, K_DROP))) continue;
		if (jit_start(e, &im))
			while (jit_next(&im, &k, &v)) {
				if ((k.n == 9 && !memcmp(k.p, "\"mono_ms\"", 9)) || (k.n == 6 && !memcmp(k.p, "\"wall\"", 6)) || jv_is(v, '[') ||
				    jv_is(v, '{'))
					continue;
				sb_putc(&g_x, ',');
				sb_putn(&g_x, k.p, k.n);
				sb_putc(&g_x, ':');
				jv_put(&g_x, v);
			}
		done(x);
	}
	/* the store keeps its newest NGD_DROP_N records: `replaced` = the older ones of this boot it overwrote */
	s64 gone = jv_get_s64(d, "drops.replaced", 0);
	if (gone > 0 && (kinds & (1u << K_DROP)) && reaches(from_start, since_t, oldest))
		lost_add(K_DROP, "drops", gone, oldest == UINT64_MAX ? 0 : oldest);
}

/* --------------------------------------------------------------------------------------------------- the recording */
static struct trc_rec g_rec;


struct rec_map { void *map, *work; size_t size; u32 wb; };

static int rec_open(struct rec_map *m, struct trc_src *src, struct trc_info *inf)
{
	struct stat st;
	int fd = open(ag_p(AG_OMCI_LOG), O_RDONLY | O_CLOEXEC);
	if (fd < 0) return -errno;
	if (fstat(fd, &st) || st.st_size < 64 || st.st_size > (s64)(64u << 20)) {
		close(fd);
		return -EINVAL;
	}
	m->size = (size_t)st.st_size;
	m->map = mmap(NULL, m->size, PROT_READ, MAP_SHARED, fd, 0);
	close(fd);
	if (m->map == MAP_FAILED) return -ENOMEM;
	m->wb = trc_work_bytes(m->map, m->size);
	m->work = m->wb ? mmap(NULL, m->wb, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : NULL;
	if (m->wb && m->work == MAP_FAILED) {
		munmap(m->map, m->size);
		return -ENOMEM;
	}
	int r = trc_load(m->map, m->size, m->work, m->wb, src, inf);
	if (r) {
		if (m->work) munmap(m->work, m->wb);
		munmap(m->map, m->size);
		return -EINVAL;
	}
	return 0;
}

static void rec_close(struct rec_map *m)
{
	if (m->work) munmap(m->work, m->wb);
	munmap(m->map, m->size);
}

static u64 rec_t(const struct trc_rec *r)
{
	return (u64)r->clock_s * 1000u + r->ms;
}

static void read_recording(u64 since_t, bool from_start, u32 kinds)
{
	struct rec_map m;
	struct trc_src src;
	struct trc_info inf;
	if (rec_open(&m, &src, &inf)) return;
	trc_select(&src, false, 0, 0);
	bool wrapped = inf.head > inf.held, b_on = false;
	struct ev *burst = NULL;
	u32 b_cls = 0, b_act = 0, b_res = 0;
	u64 b_t = 0, oldest = UINT64_MAX;
	for (u32 i = src.lo; i < src.hi; i++) {
		trc_get(&src, i, &g_rec);
		u64 t = rec_t(&g_rec);
		if (t < oldest) oldest = t;
		if (g_rec.len < 8) continue;
		const u8 *b = g_rec.msg;
		u32 mt = b[2], action = mt & 0x1fu, cls = (u32)b[4] << 8 | b[5], inst = (u32)b[6] << 8 | b[7];
		bool ext = b[3] == 0x0b, down = g_rec.dir == 0;
		/* trace_dec's direction: OMIO_DIR_DOWN 0 (OLT -> ONU), OMIO_DIR_UP 1 */
		if (down && (mt & 0x40) && action == 15) {
			struct ev *e = add(t, K_MIB_RESET);
			if (e) { sb_printf(&g_x, ",\"seq\":%u,\"by\":\"olt\"", g_rec.seq); done(e); }
			continue;
		}
		if (down && (mt & 0x40) && action == 13) {
			struct ev *e = add(t, K_MIB_UPLOAD);
			if (e) { sb_printf(&g_x, ",\"seq\":%u,\"phase\":\"begin\"", g_rec.seq); done(e); }
			continue;
		}
		if (!down && (mt & 0x20) && ((OMIO_RESULT_ACTIONS >> action) & 1u)) {   /* omci_wire.h: an AK of these carries a result */
			u32 ro = ext ? 10u : 8u;
			if (g_rec.len <= ro) continue;
			u32 res = b[ro];
			if (!res) continue;
			if (b_on && b_cls == cls && b_act == action && b_res == res && t - b_t <= REF_BURST_MS) {
				if (burst) burst->count++;
				b_t = t;
				continue;
			}
			b_on = true;
			b_cls = cls; b_act = action; b_res = res; b_t = t;
			if (wrapped && t - oldest <= REF_BURST_MS) {   /* (records are in time order: oldest is the first one's) */
				burst = NULL;
				continue;
			}
			burst = add(t, K_REFUSED);
			if (!burst) break;
			burst->count = 1;
			const char *cn = trc_class_name(cls), *an = trc_type_name(action), *rn = trc_result_name(res);
			sb_printf(&g_x, ",\"seq\":%u,\"class\":%u,\"inst\":%u,\"action\":%u,\"result\":%u", g_rec.seq, cls, inst, action, res);
			sb_puts(&g_x, ",\"class_name\":");
			if (cn) omng_json_str(&g_x, cn); else sb_puts(&g_x, "null");
			sb_puts(&g_x, ",\"action_name\":");
			if (an) omng_json_str(&g_x, an); else sb_puts(&g_x, "null");
			sb_puts(&g_x, ",\"result_name\":");
			if (rn) omng_json_str(&g_x, rn); else sb_puts(&g_x, "null");
			done(burst);              /* (count: the ev's own field, printed with it) */
			continue;
		}
	}
	rec_close(&m);
	/* the recording keeps its newest records: written - held were overwritten, and the events they held with them */
	if (!wrapped || oldest == UINT64_MAX) return;
	for (u8 k = K_MIB_RESET; k <= K_REFUSED; k++) {
		u64 from = k == K_REFUSED ? oldest + REF_BURST_MS + 1u : oldest;
		if ((kinds & (1u << k)) && reaches(from_start, since_t, from))
			lost_add(k, "recording", (s64)(inf.head - inf.held), from);
	}
}

s32 ag_rec_olt_resets(u64 from_ms, u64 to_ms, bool *complete, u64 *oldest_ms)
{
	struct rec_map m;
	struct trc_src src;
	struct trc_info inf;
	*complete = false;
	*oldest_ms = UINT64_MAX;
	if (rec_open(&m, &src, &inf)) return -1;
	trc_select(&src, false, 0, 0);
	u64 oldest = UINT64_MAX;
	s32 n = 0;
	for (u32 i = src.lo; i < src.hi; i++) {
		trc_get(&src, i, &g_rec);
		u64 t = rec_t(&g_rec);
		if (t < oldest) oldest = t;
		if (g_rec.len < 8 || g_rec.dir != 0 || t < from_ms || t >= to_ms) continue;
		if ((g_rec.msg[2] & 0x40) && (g_rec.msg[2] & 0x1fu) == 15) n++;
	}
	rec_close(&m);
	/* (a ring that never wrapped holds everything since omcid started: complete whatever its oldest record) */
	*complete = inf.head <= inf.held || oldest <= from_ms;
	*oldest_ms = oldest;
	return n;
}

/* ------------------------------------------------------------------------------------- omcid, agent, boot */
static char g_tmp[64 * 1024];

/* the running omcid's start, at the moment it stored (start.mono_ms). An omcid that started again this boot (start kind restart /
 * respawn) had predecessors whose starts nothing keeps: said in lost[] (not counted) */
static void read_omcid(u64 up, u64 since_t, bool from_start, u32 kinds)
{
	static struct ag_fbuf ob;
	struct jv d = jv_file_grow(ag_p(AG_D_OMCID), &ob);
	s64 t = jv_get_s64(d, "omcid.start.mono_ms", -1);
	if (t < 0 || (u64)t > up) return;
	struct ev *e = add((u64)t, K_OMCID);
	if (!e) return;
	struct jv v;
	char kind[16] = "";
	sb_printf(&g_x, ",\"pid\":%lld,\"start\":", (long long)jv_get_s64(d, "pid", 0));
	if (jv_get(d, "omcid.start.kind", &v)) jv_put(&g_x, v); else sb_puts(&g_x, "null");
	sb_puts(&g_x, ",\"mib_loaded\":");
	if (jv_get(d, "omcid.mib.loaded", &v)) jv_put(&g_x, v); else sb_puts(&g_x, "null");
	sb_puts(&g_x, ",\"mib_error\":");
	if (jv_get(d, "omcid.mib.error", &v)) jv_put(&g_x, v); else sb_puts(&g_x, "null");
	sb_printf(&g_x, ",\"running\":%s", ag_pid_alive(jv_get_s64(d, "pid", 0)) ? "true" : "false");
	done(e);
	if (jv_get_str(d, "omcid.start.kind", kind, sizeof kind) && !str_eq(kind, "boot") && (kinds & (1u << K_OMCID)) &&
	    reaches(from_start, since_t, (u64)t))
		lost_add(K_OMCID, "omcid.json", -1, (u64)t);
}

/* one agent event at the monotonic time the journal stored (<stamp>_up_ms) when its boot (<stamp>_boot) is this one; false: not
 * placeable on this boot's clock (another boot's, or a record without the stamp — written before the stamps existed, which a
 * new image's first boot never shows: a sysupgrade reboots, and only this boot's records are events) */
static struct ev *agent_at(struct jv e, const char *ms_key, const char *boot_key, u64 up, const char *boot8)
{
	char b[48];
	s64 t = jv_get_s64(e, ms_key, -1);
	if (!jv_get_str(e, boot_key, b, sizeof b) || strncmp(b, boot8, 8) || t < 0 || (u64)t > up) return NULL;
	return add((u64)t, K_AGENT);
}

static void put_member(struct jv e, const char *key, const char *as)
{
	struct jv v;
	if (!jv_get(e, key, &v)) return;
	sb_printf(&g_x, ",\"%s\":", as ? as : key);
	jv_put(&g_x, v);
}

/* a history line (closed) or the open journal: its phases. An experiment: `started` (by, note, the changes it began with),
 * one `joined` per --join (the changes it added), and — once closed — `closed` (outcome, verdict, by_close, why, changes_n).
 * An action or a command: one `done`. Each phase's fields are what was true AT that phase: none is rewritten later. */
static void agent_record(struct jv e, u64 up, const char *boot8, bool open)
{
	char rec[24] = "experiment";
	jv_get_str(e, "kind", rec, sizeof rec);
	struct jv v;
	u32 nch = jv_get(e, "changes", &v) ? jv_count(v) : 0;
	struct ev *x;
	if (!str_eq(rec, "experiment")) {
		if (open || !(x = agent_at(e, "closed_up_ms", "closed_boot", up, boot8))) return;
		put_member(e, "id", NULL);
		sb_printf(&g_x, ",\"record\":\"%s\",\"phase\":\"done\"", rec);
		put_member(e, "action", NULL);
		put_member(e, "rc", NULL);
		put_member(e, "by", NULL);
		put_member(e, "note", NULL);
		if (nch) sb_printf(&g_x, ",\"doors_n\":%u", nch);
		done(x);
		return;
	}
	/* the joins first: how many changes each added (the start's count is what remains) */
	struct jv joins, j;
	struct jit it;
	u32 joined = 0;
	if (jv_get(e, "joins", &joins) && jit_start(joins, &it))
		while (jit_next(&it, NULL, &j)) {
			s64 n = jv_get_s64(j, "n", 0);
			joined += n > 0 ? (u32)n : 0u;
			if (!(x = agent_at(j, "up_ms", "boot", up, boot8))) continue;
			put_member(e, "id", NULL);
			sb_printf(&g_x, ",\"record\":\"experiment\",\"phase\":\"joined\",\"changes_n\":%lld", (long long)n);
			done(x);
		}
	if ((x = agent_at(e, "started_up_ms", "started_boot", up, boot8))) {
		s64 n0 = jv_get_s64(e, "start_n", -1);
		put_member(e, "id", NULL);
		sb_puts(&g_x, ",\"record\":\"experiment\",\"phase\":\"started\"");
		put_member(e, "by", NULL);
		put_member(e, "note", NULL);
		sb_printf(&g_x, ",\"changes_n\":%u", n0 >= 0 ? (u32)n0 : nch > joined ? nch - joined : nch);
		done(x);
	}
	if (open || !(x = agent_at(e, "closed_up_ms", "closed_boot", up, boot8))) return;
	put_member(e, "id", NULL);
	sb_puts(&g_x, ",\"record\":\"experiment\",\"phase\":\"closed\"");
	put_member(e, "outcome", NULL);
	put_member(e, "verdict", NULL);
	put_member(e, "by_close", NULL);
	put_member(e, "why", NULL);
	sb_printf(&g_x, ",\"changes_n\":%u", nch);
	done(x);
}

static void read_agent(u64 up, const char *boot8)
{
	/* (history.1.jsonl too: a rotation must not take this boot's events away) */
	static const char *const files[] = { AG_HISTORY1, AG_HISTORY };
	for (u32 f = 0; f < ARRAY_LEN(files); f++) {
		long n = io_read_file(ag_p(files[f]), g_tmp, sizeof g_tmp);
		for (char *p = g_tmp; n > 0 && p < g_tmp + n;) {
			char *nl = memchr(p, '\n', (size_t)(g_tmp + n - p));
			if (!nl) break;
			agent_record(jv_at(p, nl), up, boot8, false);
			p = nl + 1;
		}
	}
	static struct ag_fbuf ob;
	struct jv o = jv_file_grow(ag_p(AG_OPEN), &ob);
	if (o.n) agent_record(o, up, boot8, true);
}

static int cmp_ev(const void *a, const void *b)
{
	const struct ev *x = a, *y = b;
	/* time, then the order the sources were read in (a source's own order: the recording's seq, a ring's) */
	if (x->t != y->t) return x->t < y->t ? -1 : 1;
	return x->off < y->off ? -1 : x->off > y->off;
}

/* every source (a rank — the cursor's k — counts the same set whatever --kinds says); lost[] for the asked kinds */
static void collect(u64 since_t, bool from_start, u64 up, const char *boot8, u32 kinds)
{
	g_nev = 0;
	g_lost[0] = 0;
	sb_init(&g_x, g_em->extra, sizeof g_em->extra);
	struct ev *b = add(0, K_BOOT);
	done(b);
	g_drops = jv_file_grow(ag_p(AG_D_DROPS), &g_dropbuf);
	read_ngd(since_t, from_start, kinds);
	read_drops(since_t, from_start, kinds);
	read_recording(since_t, from_start, kinds);
	read_omcid(up, since_t, from_start, kinds);
	read_agent(up, boot8);
	qsort(g_ev, g_nev, sizeof g_ev[0], cmp_ev);
	for (u32 i = 0; i < g_nev; i++) g_ev[i].k = (i && g_ev[i - 1].t == g_ev[i].t) ? g_ev[i - 1].k + 1 : 0;
}

/* the sources' identity: a change of any re-reads them (the long-poll) */
static u64 sources_sig(void)
{
	static const char *const f[] = { AG_D_EVENTS, AG_D_DROPS, AG_OMCI_LOG, AG_D_OMCID, AG_HISTORY, AG_HISTORY1, AG_OPEN };
	u64 h = 1469598103934665603ULL;
	for (u32 i = 0; i < ARRAY_LEN(f); i++) {
		struct stat st;
		u64 v = stat(ag_p(f[i]), &st) ? 0 : ((u64)st.st_mtim.tv_sec * 1000000000ULL + (u64)st.st_mtim.tv_nsec) ^ (u64)st.st_size ^
			((u64)st.st_ino << 20);
		h = (h ^ v) * 1099511628211ULL;
	}
	return h;
}

static bool parse_cursor(const char *c, char *boot8, u64 *t, u32 *k)
{
	/* "0" = from the start of this boot */
	if (str_eq(c, "0")) { boot8[0] = 0; *t = 0; *k = 0; return true; }
	const char *d1 = strchr(c, '.'), *d2 = d1 ? strchr(d1 + 1, '.') : NULL;
	char tb[24], kb[12];
	if (!d1 || !d2 || d1 - c != 8 || (size_t)(d2 - d1 - 1) >= sizeof tb || strlen(d2 + 1) >= sizeof kb) return false;
	memcpy(boot8, c, 8);
	boot8[8] = 0;
	memcpy(tb, d1 + 1, (size_t)(d2 - d1 - 1));
	tb[d2 - d1 - 1] = 0;
	strlcpy(kb, d2 + 1, sizeof kb);
	u64 tv;
	u32 kv;
	if (parse_u64_full(tb, 10, &tv) || parse_u32_full(kb, 10, &kv)) return false;
	*t = tv;
	*k = kv;
	return true;
}

/* --from-ms T: a moment of this boot in ms (the t_ms axis; a text option, as the uptime passes 2^32 ms after 49.7 days). false =
 * not a number (the refusal printed, *rc set) */
static bool from_ms_of(const struct ag_args *pa, bool json, u64 *out, int *rc)
{
	const char *s = ag_str(pa, "--from-ms");
	*out = 0;
	if (!s) return true;
	if (parse_u64_full(s, 10, out)) {
		*rc = ag_fail(AG_USAGE, json, "usage", "--from-ms takes a moment of this boot in ms (the t_ms of events), not %s", s);
		return false;
	}
	return true;
}

/* sb's text is a JSON object closed by '}': replace that '}' with ,"wall":…} */
static void close_with_wall(strbuf *sb, u64 t_ms)
{
	if (sb->len && sb->buf[sb->len - 1] == '}') sb->len--;
	ag_put_wall(sb, t_ms);
	sb_putc(sb, '}');
}

static int events_verb(int argc, char **argv)
{
	struct ag_args pa;
	int pr = ag_parse(argc, argv, &pa);
	if (pr) return pr;
	bool json = pa.json;
	u32 wait = ag_u32(&pa, "--wait", 0), max = ag_u32(&pa, "--max", 200), kinds = 0;
	const char *since = ag_str(&pa, "--since") ? ag_str(&pa, "--since") : "0", *kl = ag_str(&pa, "--kinds");
	if (pa.npos) return ag_fail(AG_USAGE, json, "usage", "events: unknown argument %s", pa.pos[0]);
	if (kl) {
		char b[256];
		strlcpy(b, kl, sizeof b);
		for (char *save = NULL, *t = strtok_r(b, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
			u32 k;
			for (k = 0; k < K_N && !str_eq(t, KIND[k]); k++) {}
			if (k == K_N) return ag_fail(AG_USAGE, json, "usage", "unknown event kind '%s' (boot ploam ploam_msg alarm link optic "
						     "drop mib_reset mib_upload refused omcid_start agent rx_dip)", t);
			kinds |= 1u << k;
		}
	}
	if (!kinds) kinds = (1u << K_N) - 1u;
	char cboot[16], boot[48];
	u64 ct = 0;
	u32 ck = 0;
	if (!parse_cursor(since, cboot, &ct, &ck))
		return ag_fail(AG_USAGE, json, "usage", "--since takes 0 or a cursor this verb returned (BOOT8.T_MS.K), not %s", since);
	ag_boot_id(boot, sizeof boot);
	boot[8] = 0;
	bool boot_changed = cboot[0] && strncmp(cboot, boot, 8);
	if (boot_changed || !cboot[0]) { ct = 0; ck = 0; }
	bool from_start = !cboot[0] || boot_changed;
	u64 deadline = mono_ms() + (u64)wait * 1000u, sig = 0;
	u32 first = 0;
	if (!(g_em = calloc(1, sizeof *g_em)))             /* (given back by ag_events) */
		return ag_fail(AG_REFUSED, json, "internal", "out of memory");
	g_ev = g_em->ev;
	for (;;) {
		u64 s2 = sources_sig();
		if (s2 != sig) {
			sig = s2;
			collect(from_start ? 0 : ct, from_start, ag_uptime_ms(), boot, kinds);
			for (first = 0; first < g_nev; first++) {
				struct ev *e = &g_ev[first];
				if (!(kinds & (1u << e->kind))) continue;
				if (from_start || e->t > ct || (e->t == ct && e->k > ck)) break;
			}
			/* (kinds filter applied below too: `first` is the first candidate) */
			bool any = false;
			for (u32 i = first; i < g_nev && !any; i++) any = (kinds & (1u << g_ev[i].kind)) != 0;
			if (any || mono_ms() >= deadline) break;
		} else if (mono_ms() >= deadline) break;
		mono_sleep_ms(500);
	}
	strbuf sb;
	sb_init(&sb, g_em->ob, sizeof g_em->ob);
	u32 n = 0, i;
	u64 lt = from_start ? 0 : ct;
	u32 lk = from_start ? 0 : ck;
	bool more = false, have_last = !from_start;
	ag_json_head(&sb, true, "events");
	ag_json_clock(&sb);
	sb_puts(&sb, ",\"boot\":");
	omng_json_str(&sb, boot);
	sb_printf(&sb, ",\"boot_changed\":%s,\"lost\":[%s],\"events\":[", boot_changed ? "true" : "false", g_lost);
	for (i = first; i < g_nev; i++) {
		struct ev *e = &g_ev[i];
		if (!(kinds & (1u << e->kind))) continue;
		/* --max, and the reply's bound (an event is at most a few hundred bytes: the cursor continues after the last one) */
		if (n == max || sb.len > AG_REPLY_MAX - 4096u) { more = true; break; }
		if (n) sb_putc(&sb, ',');
		sb_printf(&sb, "\n{\"t_ms\":%llu,\"kind\":\"%s\"", (unsigned long long)e->t, KIND[e->kind]);
		sb_putn(&sb, g_em->extra + e->off, e->len);
		if (e->count) sb_printf(&sb, ",\"count\":%u", e->count);
		sb_putc(&sb, '}');
		close_with_wall(&sb, e->t);
		lt = e->t;
		lk = e->k;
		have_last = true;
		n++;
	}
	sb_puts(&sb, "],\"cursor\":");
	char cur[64];
	if (have_last) snprintf(cur, sizeof cur, "%.8s.%llu.%u", boot, (unsigned long long)lt, lk);
	else strlcpy(cur, "0", sizeof cur);
	omng_json_str(&sb, cur);
	sb_printf(&sb, ",\"more\":%s,\"count\":%u}\n", more ? "true" : "false", n);
	if (!sb_ok(&sb)) return ag_fail(AG_REFUSED, json, "internal", "the events do not fit the answer buffer (use --max)");
	if (json) return ag_out(&sb);
	strbuf h;
	sb_init(&h, g_em->hb, sizeof g_em->hb);
	struct jv d = jv_at(sb.buf, sb.buf + sb.len), arr, e, row;
	struct jit it;
	char w[48];
	if (ag_wall(ag_uptime_ms(), w, sizeof w)) sb_printf(&h, "# now %s (uptime %llu ms)\n", w, (unsigned long long)ag_uptime_ms());
	if (boot_changed) sb_puts(&h, "# the cursor is from another boot: this boot's events from its start\n");
	if (jv_get(d, "lost", &arr) && jit_start(arr, &it))
		while (jit_next(&it, NULL, &row)) {
			sb_puts(&h, "# lost: ");
			sb_putn(&h, row.p, row.n);
			sb_putc(&h, '\n');
		}
	if (jv_get(d, "events", &arr) && jit_start(arr, &it))
		while (jit_next(&it, NULL, &e)) {
			sb_putn(&h, e.p, e.n);
			sb_putc(&h, '\n');
		}
	sb_printf(&h, "# cursor %s%s\n", cur, more ? " (more: call again with --since it)" : "");
	return ag_out(&h);
}

int ag_events(int argc, char **argv)
{
	int r = events_verb(argc, argv);
	free(g_em);
	g_em = NULL;
	g_ev = NULL;
	return r;
}

/* ---------------------------------------------------------------------------------------------------------------- trace */
#define TF_MAX 32u
struct tfilt {
	bool to_set, seq_set, raw, summary;
	u64 to_ms;
	u32 seq_lo, seq_hi;
	u32 ncls, cls[TF_MAX];
	u32 acts;                 /* bit per action 0..31; 0 = any */
	int dir;                  /* -1 any, 0 down, 1 up (trace_dec: OMIO_DIR_DOWN 0) */
};

/* an action's name as --action takes it: the decoder's name in lower case, spaces as '_' ("MIB upload next" -> mib_upload_next) */
static bool action_named(const char *w, u32 *out)
{
	for (u32 a = 0; a < 32u; a++) {
		const char *n = trc_type_name(a);
		if (!n) continue;
		u32 i = 0;
		for (; n[i] && w[i]; i++) {
			char c = n[i] == ' ' ? '_' : (n[i] >= 'A' && n[i] <= 'Z') ? (char)(n[i] - 'A' + 'a') : n[i];
			if (c != w[i]) break;
		}
		if (!n[i] && !w[i]) { *out = a; return true; }
	}
	return false;
}

/* the comma list s: false = a word that is no number <= max (nor, names: an action's name); *bad = it */
static bool list_words(const char *s, bool names, u32 max, u32 *vals, u32 cap, u32 *n, char *bad, u32 bcap)
{
	char w[40];
	*n = 0;
	for (const char *p = s;;) {
		const char *e = strchr(p, ',');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (!l || l >= sizeof w || *n >= cap) { strlcpy(bad, l ? p : "(empty)", bcap); return false; }
		memcpy(w, p, l);
		w[l] = 0;
		u32 v;
		if (parse_u32_full(w, 10, &v) == 0 && v <= max) vals[(*n)++] = v;
		else if (names && action_named(w, &v)) vals[(*n)++] = v;
		else { strlcpy(bad, w, bcap); return false; }
		if (!e) return true;
		p = e + 1;
	}
}

struct twords { const char *to, *seq, *cls, *act, *dir; bool raw, summary; };

/* the filters from the words: 0, or the usage refusal's rc (printed) */
static int tfilt_of(const struct twords *w, bool json, struct tfilt *f)
{
	memset(f, 0, sizeof *f);
	f->dir = -1;
	f->raw = w->raw;
	f->summary = w->summary;
	if (f->raw && f->summary) return ag_fail(AG_USAGE, json, "usage", "trace: --raw and --summary are two outputs (take one)");
	char bad[48];
	const char *s;
	if ((s = w->to)) {
		if (parse_u64_full(s, 10, &f->to_ms))
			return ag_fail(AG_USAGE, json, "usage", "--to-ms takes a moment of this boot in ms (the t_ms of events), not %s", s);
		f->to_set = true;
	}
	if ((s = w->seq)) {
		const char *d = strchr(s, '-');
		char a[16], b[16];
		bool ok = false;
		if (!d) {
			ok = strlen(s) < sizeof a && parse_u32_full(s, 10, &f->seq_lo) == 0;
			f->seq_hi = f->seq_lo;
		} else if ((size_t)(d - s) < sizeof a && strlen(d + 1) < sizeof b) {
			memcpy(a, s, (size_t)(d - s));
			a[d - s] = 0;
			strlcpy(b, d + 1, sizeof b);
			ok = parse_u32_full(a, 10, &f->seq_lo) == 0 && parse_u32_full(b, 10, &f->seq_hi) == 0 && f->seq_lo <= f->seq_hi;
		}
		if (!ok) return ag_fail(AG_USAGE, json, "usage", "--seq takes a record number N or a range A-B (A <= B), not %s", s);
		f->seq_set = true;
	}
	if ((s = w->cls) && !list_words(s, false, 65535u, f->cls, TF_MAX, &f->ncls, bad, sizeof bad))
		return ag_fail(AG_USAGE, json, "usage", "--class takes ME class numbers 0-65535, comma separated (at most %u): not %s",
			       TF_MAX, bad);
	if ((s = w->act)) {
		u32 v[TF_MAX], n = 0;
		if (!list_words(s, true, 31u, v, TF_MAX, &n, bad, sizeof bad))
			return ag_fail(AG_USAGE, json, "usage", "--action takes action numbers 0-31 or names (get, set, create, delete, "
				       "mib_reset, mib_upload, mib_upload_next, get_next, set_table, test, reboot, ...), comma separated: not %s",
				       bad);
		for (u32 i = 0; i < n; i++) f->acts |= 1u << v[i];
	}
	if ((s = w->dir)) {
		if (str_eq(s, "down")) f->dir = 0;
		else if (str_eq(s, "up")) f->dir = 1;
		else return ag_fail(AG_USAGE, json, "usage", "--dir takes up (module -> OLT) or down (OLT -> module), not %s", s);
	}
	return 0;
}

static bool tfiltered(const struct tfilt *f)
{
	return f->to_set || f->seq_set || f->ncls || f->acts || f->dir >= 0;
}

/* does record r pass the filters (the start is trc_select's / --from-ms's) */
static bool tmatch(const struct tfilt *f, const struct trc_rec *r)
{
	if (f->to_set && rec_t(r) >= f->to_ms) return false;
	if (f->seq_set && (r->seq < f->seq_lo || r->seq > f->seq_hi)) return false;
	if (f->dir >= 0 && (int)r->dir != f->dir) return false;
	if (!f->ncls && !f->acts) return true;
	if (r->len < 8) return false;
	if (f->acts && !(f->acts & (1u << (r->msg[2] & OMIO_MT_ACTION)))) return false;
	if (f->ncls) {
		u32 c = (u32)r->msg[4] << 8 | r->msg[5], i;
		for (i = 0; i < f->ncls && f->cls[i] != c; i++) {}
		if (i == f->ncls) return false;
	}
	return true;
}

/* an answer's result (an OMIO_RESULT_ACTIONS action), -1 when the message carries none */
static int rec_result(const struct trc_rec *r)
{
	if (r->len < 8) return -1;
	u32 mt = r->msg[2], action = mt & OMIO_MT_ACTION, ro = r->msg[3] == OMIO_DEV_EXT ? 10u : 8u;
	if (!(mt & OMIO_MT_AK) || (mt & OMIO_MT_AR) || !((OMIO_RESULT_ACTIONS >> action) & 1u) || r->len <= ro) return -1;
	return r->msg[ro] & 15;
}

/* --raw: one record's header and bytes, nothing decoded (hex = the message's bytes as recorded, len of them) */
static void raw_json(strbuf *sb, const struct trc_rec *r)
{
	u32 n = r->len < r->n ? r->len : r->n;
	const char *o = olog_origin_name(r->origin);
	sb_printf(sb, "{\"seq\":%u,\"mono_ms\":%llu,\"dir\":\"%s\",\"origin\":", r->seq, (unsigned long long)rec_t(r),
		  r->dir == 0 ? "down" : "up");
	if (o) omng_json_str(sb, o); else sb_puts(sb, "null");
	sb_printf(sb, ",\"len\":%u,\"sent\":%s,\"secret\":%s", r->len, (r->flags & OMIO_TRF_DROPPED) ? "false" : "true",
		  r->secret ? "true" : "false");
	if (r->len >= 8)
		sb_printf(sb, ",\"tci\":%u,\"action\":%u,\"class\":%u,\"inst\":%u", (u32)r->msg[0] << 8 | r->msg[1],
			  r->msg[2] & OMIO_MT_ACTION, (u32)r->msg[4] << 8 | r->msg[5], (u32)r->msg[6] << 8 | r->msg[7]);
	sb_puts(sb, ",\"hex\":\"");
	for (u32 i = 0; i < n; i++) sb_printf(sb, "%02x", r->msg[i]);
	sb_putc(sb, '"');
	sb_putc(sb, '}');
}

/* --summary: what the selection holds, counted */
#define TS_ROWS 256u
struct tsum_row { u8 dir, action; u16 cls; s16 result; u32 n; };
struct tsum {
	u32 records, olt_resets, olt_uploads, olt_writes, refused, answers;
	u64 first_ms, last_ms;
	u32 nrow;
	bool cut;
	struct tsum_row row[TS_ROWS];
};
static struct tsum g_sum;

static void tsum_add(struct tsum *t, const struct trc_rec *r)
{
	u64 ms = rec_t(r);
	if (!t->records++) t->first_ms = ms;
	t->last_ms = ms;
	if (r->len < 8) return;
	u32 mt = r->msg[2], action = mt & OMIO_MT_ACTION, cls = (u32)r->msg[4] << 8 | r->msg[5];
	bool down = r->dir == 0, req = (mt & OMIO_MT_AR) && !(mt & OMIO_MT_AK);
	int res = rec_result(r);
	if (down && req && action == 15) t->olt_resets++;
	if (down && req && action == 13) t->olt_uploads++;
	if (down && req && (action == 4 || action == 6 || action == 8 || action == 29)) t->olt_writes++;
	if (res >= 0) { t->answers++; if (res) t->refused++; }
	for (u32 i = 0; i < t->nrow; i++) {
		struct tsum_row *w = &t->row[i];
		if (w->dir == r->dir && w->action == action && w->cls == cls && w->result == res) { w->n++; return; }
	}
	if (t->nrow == TS_ROWS) { t->cut = true; return; }
	t->row[t->nrow++] = (struct tsum_row){ r->dir, (u8)action, (u16)cls, (s16)res, 1 };
}

/* the most frequent first; ties by class, action, direction, result */
static int tsum_cmp(const void *a, const void *b)
{
	const struct tsum_row *x = a, *y = b;
	if (x->n != y->n) return x->n < y->n ? 1 : -1;
	if (x->cls != y->cls) return x->cls < y->cls ? -1 : 1;
	if (x->action != y->action) return x->action < y->action ? -1 : 1;
	if (x->dir != y->dir) return x->dir < y->dir ? -1 : 1;
	return x->result < y->result ? -1 : x->result > y->result;
}

static void tsum_json(strbuf *sb, const struct tsum *t)
{
	sb_printf(sb, ",\"summary\":{\"records\":%u,\"first_ms\":", t->records);
	if (t->records) sb_printf(sb, "%llu", (unsigned long long)t->first_ms); else sb_puts(sb, "null");
	sb_puts(sb, ",\"last_ms\":");
	if (t->records) sb_printf(sb, "%llu", (unsigned long long)t->last_ms); else sb_puts(sb, "null");
	sb_printf(sb, ",\"olt_mib_resets\":%u,\"olt_mib_uploads\":%u,\"olt_writes\":%u,\"answers\":%u,\"refused\":%u,\"cut\":%s,"
		  "\"rows\":[", t->olt_resets, t->olt_uploads, t->olt_writes, t->answers, t->refused, t->cut ? "true" : "false");
	for (u32 i = 0; i < t->nrow; i++) {
		const struct tsum_row *w = &t->row[i];
		const char *an = trc_type_name(w->action), *cn = trc_class_name(w->cls);
		sb_printf(sb, "%s{\"dir\":\"%s\",\"class\":%u,\"class_name\":", i ? "," : "", w->dir == 0 ? "down" : "up", w->cls);
		if (cn) omng_json_str(sb, cn); else sb_puts(sb, "null");
		sb_printf(sb, ",\"action\":%u,\"action_name\":", w->action);
		if (an) omng_json_str(sb, an); else sb_puts(sb, "null");
		sb_puts(sb, ",\"result\":");
		if (w->result >= 0) sb_printf(sb, "%d", w->result); else sb_puts(sb, "null");
		sb_printf(sb, ",\"n\":%u}", w->n);
	}
	sb_puts(sb, "]}");
}

static void tsum_text(strbuf *sb, const struct tsum *t)
{
	sb_printf(sb, "records %u; the OLT: %u MIB resets, %u MIB uploads, %u writes; the module's answers: %u, refused %u%s\n",
		  t->records, t->olt_resets, t->olt_uploads, t->olt_writes, t->answers, t->refused,
		  t->cut ? " (more kinds than listed)" : "");
	for (u32 i = 0; i < t->nrow; i++) {
		const struct tsum_row *w = &t->row[i];
		const char *an = trc_type_name(w->action);
		sb_printf(sb, "%6u %-4s class %u %s", w->n, w->dir == 0 ? "down" : "up", w->cls, an ? an : "?");
		if (w->result >= 0) sb_printf(sb, " result %d", w->result);
		sb_putc(sb, '\n');
	}
}

int ag_trace(int argc, char **argv)
{
	struct ag_args pa;
	int pr = ag_parse(argc, argv, &pa);
	if (pr) return pr;
	bool json = pa.json, since_set = ag_flag(&pa, "--since"), from_set = ag_flag(&pa, "--from-ms"), last_set = ag_flag(&pa, "--last");
	u32 since = ag_u32(&pa, "--since", 0), last = ag_u32(&pa, "--last", 0), wait = ag_u32(&pa, "--wait", 0);
	u64 from_ms;
	struct tfilt f;
	if (pa.npos) return ag_fail(AG_USAGE, json, "usage", "trace: unknown argument %s", pa.pos[0]);
	if (!from_ms_of(&pa, json, &from_ms, &pr)) return pr;
	struct twords tw = { ag_str(&pa, "--to-ms"), ag_str(&pa, "--seq"), ag_str(&pa, "--class"), ag_str(&pa, "--action"),
			     ag_str(&pa, "--dir"), ag_flag(&pa, "--raw"), ag_flag(&pa, "--summary") };
	if ((pr = tfilt_of(&tw, json, &f))) return pr;
	if (from_set && (since_set || last_set))
		return ag_fail(AG_USAGE, json, "usage", "trace: --from-ms takes the place of --since and --last (one start)");
	if (from_set && f.to_set && f.to_ms <= from_ms)
		return ag_fail(AG_USAGE, json, "usage", "trace: --to-ms must be later than --from-ms");
	/* the default start: the newest 50 — unless the selection bounds itself (a record range, an end moment) or counts (a
	 * summary: every record the recording holds that matches) */
	if (!since_set && !last_set && !from_set && !f.seq_set && !f.to_set && !f.summary) last = 50;
	bool filtered = tfiltered(&f);
	u64 deadline = mono_ms() + (u64)wait * 1000u;
	struct rec_map m;
	struct trc_src src;
	struct trc_info inf;
	u32 matches = 0;
	int r;
	for (;;) {
		r = rec_open(&m, &src, &inf);
		if (r) {
			if (mono_ms() >= deadline)
				return ag_fail(AG_NOTHING, json, "no-recording", "no OMCI recording to read (%s): is omcid running, and is "
					       "gpon.onu.omci_record on?", AG_OMCI_LOG);
		} else {
			/* --last counts MATCHES: the record numbers' own window only when nothing filters */
			trc_select(&src, since_set, since, (from_set || filtered) ? 0 : last);
			if (from_set) {                      /* the first record at or after the moment (the records are in time order) */
				while (src.lo < src.hi) {
					trc_get(&src, src.lo, &g_rec);
					if (rec_t(&g_rec) >= from_ms) break;
					src.lo++;
				}
			}
			matches = 0;
			for (u32 i = src.lo; i < src.hi; i++) {
				if (filtered) {
					trc_get(&src, i, &g_rec);
					if (!tmatch(&f, &g_rec)) continue;
				}
				matches++;
			}
			if (matches || mono_ms() >= deadline) break;
			rec_close(&m);
		}
		mono_sleep_ms(500);
	}
	/* a filtered selection's --last N: the newest N matches (the older ones skipped) */
	u32 skip = filtered && last && matches > last ? matches - last : 0;
	const u32 ob_cap = AG_REPLY_MAX + 128u * 1024u;
	char *ob = malloc(ob_cap);
	if (!ob) { rec_close(&m); return ag_fail(AG_REFUSED, json, "internal", "out of memory"); }
	strbuf sb;
	sb_init(&sb, ob, ob_cap);
	u32 next = since, n = 0;
	bool more = false;
	if (f.summary) memset(&g_sum, 0, sizeof g_sum);
	if (json) {
		ag_json_head(&sb, true, "trace");
		ag_json_clock(&sb);
		sb_printf(&sb, ",\"recording\":{\"enabled\":%s,\"written\":%u,\"held\":%u}", inf.enabled ? "true" : "false", inf.head,
			  inf.held);
		if (!f.summary) sb_puts(&sb, ",\"records\":[");
	}
	for (u32 i = src.lo; i < src.hi; i++) {
		/* THE REPLY IS BOUNDED (item 4): below AG_REPLY_MAX, then more true; the caller continues with --since next_seq */
		if (!f.summary && sb.len > AG_REPLY_MAX - 8192u) { more = true; break; }
		trc_get(&src, i, &g_rec);
		if (g_rec.seq > next) next = g_rec.seq;
		if (filtered && !tmatch(&f, &g_rec)) continue;
		if (skip) { skip--; continue; }
		if (f.summary) tsum_add(&g_sum, &g_rec);
		else if (json) {
			if (n) sb_putc(&sb, ',');
			sb_putc(&sb, '\n');
			if (f.raw) raw_json(&sb, &g_rec);
			else trc_json(&sb, &g_rec);
			close_with_wall(&sb, rec_t(&g_rec));
		} else if (f.raw) trc_raw(&sb, &g_rec);
		else trc_text(&sb, &g_rec);
		n++;
	}
	rec_close(&m);
	if (f.summary) {
		qsort(g_sum.row, g_sum.nrow, sizeof g_sum.row[0], tsum_cmp);
		if (json) {
			tsum_json(&sb, &g_sum);
			sb_printf(&sb, ",\"next_seq\":%u,\"more\":false,\"count\":%u}\n", next, n);
		} else tsum_text(&sb, &g_sum);
		int rc = sb_ok(&sb) ? ag_out(&sb) : ag_fail(AG_REFUSED, json, "internal", "the summary does not fit the answer buffer");
		free(ob);
		return rc;
	}
	if (!sb_ok(&sb)) {
		free(ob);
		return ag_fail(AG_REFUSED, json, "internal", "the records do not fit the answer buffer");
	}
	if (json) sb_printf(&sb, "],\"next_seq\":%u,\"more\":%s,\"count\":%u}\n", next, more ? "true" : "false", n);
	else sb_printf(&sb, "# next: omng agent trace --since %u%s%s\n", next, more ? " (more: the reply was full)" : "",
		       inf.enabled ? "" : " (the recording is off)");
	int rc = ag_out(&sb);
	free(ob);
	return rc;
}

/* ----------------------------------------------------------------------------------------------------------------- live */
#define LV_PAGE_MAX 192u
#define LV_SAMPLES (1440u + LV_PAGE_MAX)
#define LV_COLS 80u
static u64 g_lt[LV_SAMPLES];
static u32 g_lseq[LV_SAMPLES];
static u32 g_ln;
struct lv_col { char id[48]; strbuf v; };
static struct lv_col g_col[LV_COLS];
static u32 g_ncol;
/* The reader's memory — ubus's answer and one document — taken at the first ubus call (lv_call): all telemetry needs. The verb's
 * own — the columns and the JSON answer, plus the text answer only when that is asked — taken by the verb before its first call.
 * Both given back by ag_live as it returns and by telemetry once it has read its sample (ag_live_release). */
struct lv_mem {
	char ub[512 * 1024];
	char doc[320 * 1024];
};
#define LV_HB_SIZE (AG_REPLY_MAX + 64u * 1024u)
struct lv_out {
	char colmem[LV_COLS][24 * 1024];
	char ob[AG_REPLY_MAX + 64 * 1024];
	char hb[];                                     /* LV_HB_SIZE bytes: the text answer only */
};
static struct lv_mem *g_lm;
static struct lv_out *g_lo;

void ag_live_release(void)
{
	free(g_lm);
	g_lm = NULL;
	free(g_lo);
	g_lo = NULL;
}

/* telemetry's read (ag_live_newest): a failure returns its rc and prints nothing */
static bool g_lv_quiet;

/* one ubus call: the SLOW samples after slow_since. 0 and the ring's newest seq / held count, or the rc already printed */
static int lv_call(u32 slow_since, bool json, u32 *slow_seq, struct jv *slow_doc)
{
	char args[160];
	if (!g_lm && !(g_lm = calloc(1, sizeof *g_lm)))
		return g_lv_quiet ? AG_REFUSED : ag_fail(AG_REFUSED, json, "internal", "out of memory");
	char *ub = g_lm->ub, *doc = g_lm->doc;
	/* since 2^32-1 = past every FAST sample: the FAST document comes as its newest one only (the smallest the method gives) */
	snprintf(args, sizeof args, "{\"since\":4294967295,\"slow\":true,\"slow_since\":%u,\"watch\":false}", slow_since);
	const char *av[] = { ag_p(AG_UBUS), "-t", "10", "call", "omci_ngd", "live", args, NULL };
	int st = 0;
	bool trunc = false;
	long n = proc_capture_ex(av, NULL, PROC_NULL, ub, sizeof g_lm->ub - 1, 20000, &st, &trunc);
	ub[n > 0 ? n : 0] = 0;
	if (n <= 0 || !WIFEXITED(st) || WEXITSTATUS(st) || trunc)
		return g_lv_quiet ? AG_NOTHING : ag_fail(AG_NOTHING, json, "no-sampler", "omci_ngd's live sampler did not answer (ubus %s): is omci_ngd running?",
			       n <= 0 ? "gave nothing" : trunc ? "answered more than this reader holds" : "failed");
	struct jv r = jv_at(ub, ub + n), docs, d;
	struct jit it;
	*slow_seq = (u32)jv_get_s64(r, "slow_seq", 0);
	slow_doc->p = NULL;
	slow_doc->n = 0;
	if (!jv_get(r, "docs", &docs) || !jit_start(docs, &it))
		return g_lv_quiet ? AG_REFUSED : ag_fail(AG_REFUSED, json, "internal", "omci_ngd's live answer has no documents");
	while (jit_next(&it, NULL, &d)) {
		if (!jv_str(d, doc, sizeof g_lm->doc)) continue;
		struct jv x = jv_at(doc, doc + strlen(doc)), tool;
		char tn[24];
		if (jv_get(x, "tool", &tool) && jv_str(tool, tn, sizeof tn) && str_eq(tn, "live_slow")) {
			*slow_doc = x;
			return 0;
		}
	}
	return 0;                                          /* (no SLOW document: the ring is empty) */
}

/* the metric is asked: no --metrics, or one of its comma words is the id or (ending in '.') its prefix */
static bool lv_wanted(const char *id, const char *list)
{
	if (!list || !list[0]) return true;
	size_t il = strlen(id);
	for (const char *p = list; *p;) {
		const char *c = strchr(p, ',');
		size_t l = c ? (size_t)(c - p) : strlen(p);
		if (l && ((l == il && !memcmp(p, id, l)) || (p[l - 1] == '.' && l <= il && !memcmp(p, id, l)))) return true;
		p += l + (c ? 1 : 0);
	}
	return false;
}

static struct lv_col *lv_col(const char *id)
{
	for (u32 c = 0; c < g_ncol; c++)
		if (str_eq(g_col[c].id, id)) return &g_col[c];
	if (g_ncol == LV_COLS) return NULL;
	struct lv_col *c = &g_col[g_ncol];
	strlcpy(c->id, id, sizeof c->id);
	sb_init(&c->v, g_lo->colmem[g_ncol], sizeof g_lo->colmem[0]);   /* (g_lo: live_verb took it before its first call) */
	g_ncol++;
	return c;
}

/* a column holds a value per sample: pad it with nulls to n (a metric absent from a page) */
static void lv_pad(struct lv_col *c, u32 n)
{
	u32 have = c->v.len ? 1u : 0u;
	for (const char *p = c->v.buf; p < c->v.buf + c->v.len; p++) have += *p == ',';
	for (; have < n; have++) {
		if (c->v.len) sb_putc(&c->v, ',');
		sb_puts(&c->v, "null");
	}
}

/* the samples of one SLOW document with seq > after (and t >= from_ms), at most `limit` in all, into the columns */
static void lv_take(struct jv doc, u32 after, u64 from_ms, const char *metrics, u32 limit)
{
	struct jv t, m, k, col, x;
	struct jit it, ic, ix;
	s64 dseq = jv_get_s64(doc, "live_slow.seq", -1);
	if (dseq < 0 || !jv_get(doc, "live_slow.t", &t) || !jv_get(doc, "live_slow.m", &m)) return;
	u32 nt = jv_count(t), first = (u32)dseq - nt + 1u, base = g_ln;
	bool take[LV_PAGE_MAX * 2];
	u32 k0 = 0;
	if (jit_start(t, &it))
		for (u32 i = 0; jit_next(&it, NULL, &x) && i < ARRAY_LEN(take); i++) {
			s64 tv;
			u32 sq = first + i;
			take[i] = jv_s64(x, &tv) && sq > after && (u64)tv >= from_ms && g_ln < LV_SAMPLES && g_ln < limit;
			if (take[i]) { g_lt[g_ln] = (u64)tv; g_lseq[g_ln] = sq; g_ln++; }
			k0++;
		}
	char id[64];
	if (!jit_start(m, &ic)) return;
	while (jit_next(&ic, &k, &col)) {
		if (!jv_str(k, id, sizeof id) || !lv_wanted(id, metrics)) continue;
		struct lv_col *c = lv_col(id);
		if (!c || !jit_start(col, &ix)) continue;
		lv_pad(c, base);                              /* (a column that first appears on a later page: nulls before it) */
		for (u32 i = 0; i < k0 && jit_next(&ix, NULL, &x); i++)
			if (take[i]) {
				if (c->v.len) sb_putc(&c->v, ',');
				sb_putn(&c->v, x.p, x.n);
			}
	}
}

/* an answer's SLOW document holds the ring's newest sample: present, its seq the ring's, at least one sample time */
static bool lv_newest_in(struct jv doc, u32 seq, struct jv *t)
{
	return seq && doc.n && jv_get(doc, "live_slow.t", t) && jv_count(*t) &&
	       jv_get_s64(doc, "live_slow.seq", -1) == (s64)seq;
}

/* the newest minute sample (telemetry): the first call — slow_since past the ring's newest — answers with that sample alone; a
 * second call asks for it by its seq only when that answer did not hold it. The sample is the first answer's instant. */
bool ag_live_newest(struct jv *doc, u32 *idx, u64 *t_ms)
{
	u32 seq = 0;
	struct jv t, x;
	struct jit it;
	g_lv_quiet = true;
	int r = lv_call(0xffffffffu, false, &seq, doc);
	if (!r && seq && !lv_newest_in(*doc, seq, &t)) r = lv_call(seq - 1u, false, &seq, doc);
	g_lv_quiet = false;
	if (r || !lv_newest_in(*doc, seq, &t)) return false;
	u32 nt = jv_count(t);
	*idx = nt - 1u;
	*t_ms = 0;
	if (jit_start(t, &it))
		for (u32 i = 0; jit_next(&it, NULL, &x); i++) {
			s64 v;
			if (i == nt - 1u && jv_s64(x, &v) && v >= 0) *t_ms = (u64)v;
		}
	return true;
}

static int live_verb(int argc, char **argv)
{
	struct ag_args pa;
	int pr = ag_parse(argc, argv, &pa);
	if (pr) return pr;
	bool json = pa.json, since_set = ag_flag(&pa, "--since"), from_set = ag_flag(&pa, "--from-ms"), last_set = ag_flag(&pa, "--last");
	u32 since = ag_u32(&pa, "--since", 0), last = ag_u32(&pa, "--last", 60);
	u64 from_ms;
	const char *metrics = ag_str(&pa, "--metrics");
	if (pa.npos) return ag_fail(AG_USAGE, json, "usage", "live: unknown argument %s", pa.pos[0]);
	if (!from_ms_of(&pa, json, &from_ms, &pr)) return pr;
	if ((since_set + from_set + last_set) > 1)
		return ag_fail(AG_USAGE, json, "usage", "live: one start only (--since, --from-ms or --last)");
	if (!(g_lo = calloc(1, sizeof *g_lo + (json ? 0u : LV_HB_SIZE))))
		return ag_fail(AG_REFUSED, json, "internal", "out of memory");
	u32 seq = 0;
	struct jv doc;
	int r = lv_call(0xffffffffu, json, &seq, &doc);       /* the newest sample: the ring's seq */
	if (r) return r;
	u32 after = since;
	if (!since_set && !from_set) after = seq > last ? seq - last : 0;
	g_ln = 0;
	g_ncol = 0;
	/* the samples per answer: what fits AG_REPLY_MAX — a sample is ~ 10 bytes per column + its time and wall */
	u32 per = 40u, cols = 0;
	if (doc.n) {
		struct jv m, k, v;
		struct jit it;
		char id[64];
		if (jv_get(doc, "live_slow.m", &m) && jit_start(m, &it))
			while (jit_next(&it, &k, &v)) if (jv_str(k, id, sizeof id) && lv_wanted(id, metrics)) cols++;
	}
	per += cols * 10u;
	u32 limit = (AG_REPLY_MAX - 16384u) / per, cur = after;
	if (limit > LV_SAMPLES) limit = LV_SAMPLES;
	for (u32 page = 0; page < 16 && seq > cur && g_ln < limit; page++) {
		r = lv_call(cur, json, &seq, &doc);
		if (r) return r;
		if (!doc.n) break;
		lv_take(doc, cur, from_set ? from_ms : 0, metrics, limit);
		s64 dseq = jv_get_s64(doc, "live_slow.seq", -1);
		if (dseq <= (s64)cur) break;
		cur = (u32)dseq;
	}
	/* next = the last sample given (nothing given: as far as the ring was read); more = the ring holds samples after it */
	u32 next = g_ln ? g_lseq[g_ln - 1] : cur;
	bool more = next < seq;
	strbuf sb;
	sb_init(&sb, g_lo->ob, sizeof g_lo->ob);
	ag_json_head(&sb, true, "live");
	ag_json_clock(&sb);
	sb_printf(&sb, ",\"source\":\"omci_ngd SLOW ring\",\"newest_seq\":%u,\"samples\":%u,\"seq\":[", seq, g_ln);
	for (u32 i = 0; i < g_ln; i++) sb_printf(&sb, i ? ",%u" : "%u", g_lseq[i]);
	sb_puts(&sb, "],\"t_ms\":[");
	for (u32 i = 0; i < g_ln; i++) sb_printf(&sb, i ? ",%llu" : "%llu", (unsigned long long)g_lt[i]);
	sb_puts(&sb, "],\"wall\":[");
	for (u32 i = 0; i < g_ln; i++) {
		char w[40];
		if (i) sb_putc(&sb, ',');
		if (ag_wall(g_lt[i], w, sizeof w)) omng_json_str(&sb, w); else sb_puts(&sb, "null");
	}
	sb_puts(&sb, "],\"m\":{");
	for (u32 c = 0; c < g_ncol; c++) {
		lv_pad(&g_col[c], g_ln);
		if (c) sb_putc(&sb, ',');
		omng_json_str(&sb, g_col[c].id);
		sb_puts(&sb, ":[");
		sb_putn(&sb, g_col[c].v.buf, g_col[c].v.len);
		sb_putc(&sb, ']');
	}
	sb_printf(&sb, "},\"next_seq\":%u,\"more\":%s}\n", next, more ? "true" : "false");
	if (!sb_ok(&sb)) return ag_fail(AG_REFUSED, json, "internal", "the samples do not fit the answer (use --metrics)");
	if (json) return ag_out(&sb);
	/* the human form: a header line (the metric ids), then one line per sample: seq t_ms wall and each metric's value */
	strbuf h;
	sb_init(&h, g_lo->hb, LV_HB_SIZE);
	static const char *pos[LV_COLS];
	sb_puts(&h, "# seq t_ms wall");
	for (u32 c = 0; c < g_ncol; c++) {
		sb_printf(&h, " %s", g_col[c].id);
		sb_putc(&g_col[c].v, 0);                      /* (each column's values: "v,v,…", walked once below) */
		pos[c] = g_col[c].v.buf;
	}
	sb_putc(&h, '\n');
	for (u32 i = 0; i < g_ln; i++) {
		char w[40];
		sb_printf(&h, "%u %llu %s", g_lseq[i], (unsigned long long)g_lt[i], ag_wall(g_lt[i], w, sizeof w) ? w : "-");
		for (u32 c = 0; c < g_ncol; c++) {
			const char *p = pos[c], *e = p ? strchr(p, ',') : NULL;
			size_t l = p ? (e ? (size_t)(e - p) : strlen(p)) : 0;
			sb_putc(&h, ' ');
			if (l) sb_putn(&h, p, (u32)l); else sb_putc(&h, '-');
			pos[c] = e ? e + 1 : NULL;
		}
		sb_putc(&h, '\n');
	}
	sb_printf(&h, "# next: omng agent live --since %u%s\n", next, more ? " (more)" : "");
	return ag_out(&h);
}

int ag_live(int argc, char **argv)
{
	int r = live_verb(argc, argv);
	ag_live_release();
	return r;
}
