/* SPDX-License-Identifier: GPL-2.0-only */
#include <pthread.h>                    /* the tcont_grant worker thread */
#include "ngd.h"
#include "ngd_live.h"
#include "ngd_shaper.h"
#include "ngd_drv.h"
#include "ngd_ubus.h"                   /* the `live` / `inventory` methods' replies (struct ngd_ub_rb) */
#include "ngd_drop.h"                   /* the drop recorder's columns */
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "crc32/crc32.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <dirent.h>

#if defined(NGD_SANDBOX) || defined(NGD_LIVE_BENCH)
#define ROOT "."
#else
#define ROOT ""
#endif
static const char P_stat[] = ROOT "/proc/stat";
static const char P_loadavg[] = ROOT "/proc/loadavg";
static const char P_meminfo[] = ROOT "/proc/meminfo";
static const char P_conntrack[] = ROOT "/proc/sys/net/netfilter/nf_conntrack_count";
static const char P_osrelease[] = ROOT "/proc/sys/kernel/osrelease";
static const char P_cmdline[] = ROOT "/proc/cmdline";
static const char P_cpuinfo[] = ROOT "/proc/cpuinfo";
static const char P_now[] = ROOT NGD_DIR "/live_now.json";          /* the newest FAST sample: rpcd's status(), the logger */
static const char P_bin[] = ROOT NGD_DIR "/live_slow.bin";
static const char P_peak[] = ROOT NGD_DIR "/live_peak.bin";      /* the boot's peaks across a daemon restart */
static const char P_inv[] = ROOT NGD_DIR "/live_inv.json";
static const char P_gtot[] = ROOT NGD_DIR "/live_gtc.state";    /* this boot's GTC error totals across a daemon restart */
static const char P_bootid[] = ROOT "/proc/sys/kernel/random/boot_id";
static const char P_irq[] = ROOT "/proc/interrupts";
static const char P_pe[] = ROOT "/proc/driver/onu/pe_live";
static const char P_onust[] = ROOT "/proc/driver/onu/status";
static const char P_gtca[] = ROOT "/proc/driver/onu/gtc_alarm";
static const char P_tcg[] = ROOT "/proc/driver/onu/tcont_grant";
static const char P_proc[] = ROOT "/proc";                         /* the irq/<n>-<name> kthreads' stat files */
/* 7.5.1's GEM port view (gpe_gem_port_dump: the GPT words, each valid port's GPIX configuration and its
 * Port-ID filter row — an RXPID_ADDR select + an RXPID_RD read, no wait, no clear-on-read register; the logger reads the same
 * view on its slow ticks) and the router lane's counters (lan_host_lane_get: memory only). Neither prints a key */
static const char P_gp[] = ROOT "/proc/driver/onu/gpe_gem_port";
static const char P_hl[] = ROOT "/proc/driver/onu/host_lane";
static const char P_up[] = ROOT "/proc/driver/onu/us_pause";
static char gpbuf[NGD_GP_FILE], hlbuf[2048];

static u64 fast_t[NGD_LIVE_FAST_CAP];
static s32 fast_v[NGD_LIVE_FAST_CAP * NGD_LIVE_MAX];
static u8 *bin_map;                               /* the SLOW ring's mapping (file-backed; anonymous when no file could be made) */
static u32 bin_len;
static bool bin_file;
static struct ngd_live L;
/* the drop recorder's 5-s read — the NGD_DROP_COLS rows (copies of their registry rows) in a sampler context
 * of their own, so their previous values and rates are their own: the live sampler's SLOW rates (which span the interval since
 * ITS previous read) and its peaks are not touched. Always on, every NGD_DROP_S5_MS; the SLOW sample hands the recorder its
 * values of the same columns (drop_lrow). */
static struct ngd_live_row drop_rows[NGD_DROP_COLS];
static u32 drop_lrow[NGD_DROP_COLS];             /* each column's row in L (NGD_LIVE_MAX: not in this registry) */
static struct ngd_live DL;
static bool drop_on;
static u64 drop_due;
static void (*drop_fn)(u32 kind, u64 t_ms, const s32 *v);
static void (*slow_fn)(const struct ngd_live_ring *R, u32 c_rx, u32 c_state);   /* the Rx-dip rule */
static char statbuf[16384], membuf[4096], smallbuf[256], cpubuf[4096], irqbuf[8192], pebuf[2048], onustbuf[8192], pidbuf[512],
	gtcabuf[4096];
static char clibuf[GPON_CLI_BUF];
static char clistore[12288];                      /* this sample's CLI replies (one call per command per sample) */
/* the sampler's own device handles */
static int lfd[2] = { -1, -1 };
static u64 lfd_next[2];
static bool lfd_logged[2];
static char outbuf[8192];
static struct ngd_live_inv inv;
static u32 inv_crc, inv_len;
static bool inv_valid;
static s32 my_pid;
static u64 t0_ms;
static ngd_live_logf logf_;
static u32 write_fail;
static void (*yield_)(void);

void ngd_live_set_yield(void (*fn)(void))
{
	yield_ = fn;
}

#ifdef NGD_SANDBOX
static const struct ngd_live_cli sbx_cli = { NGD_LIVE_DEV_ONU, 2, 1, 0, "sbxget", { 7, 0, 0, 0 }, "value" };
static const struct ngd_live_row sbx_row = { "sbx.cli", NGD_LK_GAUGE, NGD_LS_CLI, 0, NGD_LIVE_PER_FAST, NGD_OP_INT, 0,
					     { 0, 0 }, 1, 1, "value", &sbx_cli };
static struct ngd_live_row rows[NGD_LIVE_N + 1];
#endif

/* ================================================================================== reads */
static long read_into(const char *path, char *buf, u32 cap)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	long n;
	if (fd < 0) return fd;
	n = io_read_full(fd, buf, cap - 1u);
	close(fd);
	if (n < 0) return n;
	buf[n] = 0;
	return n;
}

/* ---- the sampler's own handles ---- */
static void dev_fail(int d, int err)
{
	ngd_drv_close(lfd[d]);
	lfd[d] = -1;
	lfd_next[d] = mono_ms() + NGD_EV_RETRY_MS;
	if (!lfd_logged[d] && logf_) {
		logf_(LOG_NOTICE, "live: %s handle failed (%d); its sources are null, retried every %u s",
		      d == NGD_LIVE_DEV_OPTIC ? "optic" : "onu", err, NGD_EV_RETRY_MS / 1000u);
		lfd_logged[d] = true;
	}
}

static int dev_fd(int d)
{
	int fd;
	if (lfd[d] >= 0) return lfd[d];
	if (mono_ms() < lfd_next[d]) return -1;
	fd = ngd_drv_open_live(d == NGD_LIVE_DEV_OPTIC ? NGD_DEV_OPTIC : NGD_DEV_ONU);
	if (fd < 0) {
		dev_fail(d, fd);
		return -1;
	}
	lfd[d] = fd;
	lfd_logged[d] = false;
	return fd;
}

/* a typed getter: true = the driver answered with error 0 */
static bool typed(int d, u32 req, void *buf, u32 len)
{
	int fd = dev_fd(d), r;
	if (fd < 0) return false;
	r = ngd_drv_typed(fd, req, buf, len);
	if (r < 0) dev_fail(d, r);                        /* the transport failed: reopen later */
	return r == 0;
}

static void gtot_feed(void);

/* one CLI command into clibuf: its length, or < 0 */
static long cli_call(const struct ngd_live_cli *c)
{
	char cmd[96];
	int d = c->dev, fd;
	long r;
	if (ngd_live_cli_cmd(c, cmd, sizeof cmd) < 0) return -EINVAL;  /* refused (never-list, reset mask, verb) */
	if ((fd = dev_fd(d)) < 0) return -ENODEV;
	r = ngd_drv_cli(d == NGD_LIVE_DEV_OPTIC ? NGD_DEV_OPTIC : NGD_DEV_ONU, fd, cmd, clibuf, sizeof clibuf);
	if (r < 0 && r != -EIO) dev_fail(d, (int)r); /* EIO = the driver's own error: the handle is fine */
	/* every gtctcg reply the sampler gets (its own reads: no call is added for it) counts into the since-boot totals */
	if (r >= 0 && d == NGD_LIVE_DEV_ONU && !c->nargs && !strcmp(c->verb, "gtctcg")) gtot_feed();
	return r;
}

static char tcg_txt[NGD_TCG_FILE];               /* the driver's worst case 4,384 bytes no longer fits 4 KiB */
static volatile long tcg_len;
static volatile u64 tcg_t0, tcg_t1;
static int tcg_req[2] = { -1, -1 }, tcg_done[2] = { -1, -1 };
static bool tcg_run, tcg_busy, tcg_have;
static u64 tcg_req_for, tcg_t_ms, tcg_req_ms;
static u32 tcg_read_ms;
static struct ngd_tcg tcg_res;

static u64 tcg_raw_us(void)
{
	struct timespec t = { 0, 0 };
	if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) return 0;
	return (u64)(u32)t.tv_sec * 1000000u + (u32)t.tv_nsec / 1000u;
}

static void *tcg_thread(void *arg)
{
	(void)arg;
	for (;;) {
		char b;
		long r, fd, got;
		do r = read(tcg_req[0], &b, 1); while (r < 0 && errno == EINTR);
		if (r <= 0) return NULL;                      /* the request pipe is gone: the thread ends */
		tcg_t0 = tcg_raw_us();
		do fd = open(P_tcg, O_RDONLY | O_CLOEXEC | O_LARGEFILE); while (fd < 0 && errno == EINTR);
		got = fd < 0 ? -errno : fd;
		if (fd >= 0) {
			got = 0;
			while (got < (long)sizeof tcg_txt) {      /* one byte more than the parser takes: an overlong file is refused */
				r = read(fd, tcg_txt + got, sizeof tcg_txt - (size_t)got);
				if (r < 0 && errno == EINTR) continue;
				if (r < 0) r = -errno;
				if (r < 0 && !got) got = r;
				if (r <= 0) break;
				got += r;
			}
			if (got >= (long)sizeof tcg_txt) got = -EFBIG;
			close(fd);
		}
		tcg_t1 = tcg_raw_us();
		tcg_len = got;
		b = 1;
		do r = write(tcg_done[1], &b, 1); while (r < 0 && errno == EINTR);
	}
}

static void tcg_start(void)
{
	sigset_t all, old;
	pthread_attr_t at;
	pthread_t th;
	int r = pipe2(tcg_req, O_CLOEXEC);
	if (r >= 0) r = pipe2(tcg_done, O_CLOEXEC | O_NONBLOCK);
	if (r < 0) { r = -errno; goto fail; }
	r = -pthread_attr_init(&at);
	if (!r) r = -pthread_attr_setstacksize(&at, 32768);   /* raw syscalls and a few locals: the default 128 KiB is waste */
	if (!r) {
		sigfillset(&all);
		sigprocmask(SIG_SETMASK, &all, &old);
		r = -pthread_create(&th, &at, tcg_thread, NULL);
		sigprocmask(SIG_SETMASK, &old, NULL);
		pthread_attr_destroy(&at);
	}
	if (r) goto fail;
	pthread_detach(th);
	tcg_run = true;
	return;
fail:
	for (int i = 0; i < 2; i++) {
		if (tcg_req[i] >= 0) close(tcg_req[i]);
		if (tcg_done[i] >= 0) close(tcg_done[i]);
		tcg_req[i] = tcg_done[i] = -1;
	}
	if (logf_) logf_(LOG_NOTICE, "live: no tcont_grant worker thread (%d); tcont_grant stays null", r);
}

/* every tick, before the SLOW sample: collect a finished read; request one NGD_TCG_LEAD_MS before each SLOW tick */
static void tcg_tick(u64 now)
{
	char b;
	if (!tcg_run) return;
	if (tcg_busy && read(tcg_done[0], &b, 1) == 1) {
		tcg_busy = false;
		tcg_have = tcg_len > 0 && ngd_tcg_parse(tcg_txt, (u32)tcg_len, &tcg_res);   /* else: absent now */
		tcg_t_ms = tcg_t1 / 1000u;
		tcg_read_ms = tcg_t1 > tcg_t0 ? (u32)((tcg_t1 - tcg_t0 + 500u) / 1000u) : 0u;
	}
	if (!tcg_busy && tcg_req_for != L.slow_due && now + NGD_TCG_LEAD_MS >= L.slow_due) {
		b = 1;
		if (write(tcg_req[1], &b, 1) == 1) {
			tcg_busy = true;
			tcg_req_ms = now;
		}
		tcg_req_for = L.slow_due;                     /* one request per SLOW tick, whatever its outcome */
	}
}

/* the SLOW files' "tcont_grant": null without a read, after a failed / absent one, or when the last good one is older than two
 * SLOW periods (a read stuck in the driver must not publish an old grant as current) */
static void tcg_body_hook(struct ngd_live_out *o, const void *arg)
{
	(void)arg;
	if (!tcg_have || mono_ms() > tcg_t_ms + 2u * NGD_LIVE_SLOW_MS) sb_puts(&o->sb, "null");
	else ngd_tcg_body(o, &tcg_res, tcg_t_ms, tcg_read_ms);
}

#define NGD_SH_YIELD_EVERY 8u
static struct ngd_sh SH;
static u32 sh_since_yield;

static long sh_call(void *ctx, const char *cmd, char *reply, u32 cap)
{
	int fd = dev_fd(NGD_LIVE_DEV_ONU);
	long r;
	(void)ctx;
	if (fd < 0) return -ENODEV;
	r = ngd_drv_cli(NGD_DEV_ONU, fd, cmd, reply, cap);
	if (r < 0 && r != -EIO) dev_fail(NGD_LIVE_DEV_ONU, (int)r);
	if (++sh_since_yield >= NGD_SH_YIELD_EVERY) {
		sh_since_yield = 0;
		if (yield_) yield_();
	}
	return r;
}

/* one SLOW tick of the shaper sampler: its own wall time goes into the document (cost_us) */
static void shaper_tick(u64 now)
{
	u64 us0 = mono_us();
	ngd_sh_tick(&SH, now);
	SH.cost_us = (u32)(mono_us() - us0);
}

void ngd_live_shaper_rescan(void)
{
	ngd_sh_rescan(&SH, NGD_SH_RESCAN_AFTER_RESET);
}

static struct { const char *name; s32 pid; } irqth[NGD_LIVE_IRQ_SRCS];
static u32 irqth_n;
static u64 irqth_walk_next;

static bool all_digits(const char *s)
{
	if (!*s) return false;
	for (; *s; s++)
		if (*s < '0' || *s > '9') return false;
	return true;
}

/* /proc/<pid>/stat into pidbuf: its comm and utime + stime */
static bool pid_stat(s32 pid, char *comm, u32 cap, u64 *ticks)
{
	char path[48];
	long n;
	snprintf(path, sizeof path, "%s/%d/stat", P_proc, (int)pid);
	n = read_into(path, pidbuf, sizeof pidbuf);
	return n > 0 && ngd_live_pid_stat(pidbuf, (u32)n, comm, cap, ticks);
}

static void irqth_walk(void)
{
	static u8 dbuf[2048] __attribute__((aligned(8)));
	int fd;
	for (u32 i = 0; i < irqth_n; i++) irqth[i].pid = 0;
	fd = open(P_proc, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
	if (fd < 0) return;
	for (;;) {
		long got = posix_getdents(fd, dbuf, sizeof dbuf, 0);
		if (got < 0) got = -errno;
		if (got <= 0) break;
		for (long o = 0; o + 19 < got;) {
			u16 reclen;
			const char *name = (const char *)dbuf + o + 19;
			char comm[24];
			u64 t;
			memcpy(&reclen, dbuf + o + 16, sizeof reclen);
			if (reclen == 0) break;
			o += reclen;
			if (!all_digits(name) || strlen(name) > 9) continue;
			s32 pid = 0;
			for (const char *q = name; *q; q++) pid = pid * 10 + (*q - '0');
			if (!pid_stat(pid, comm, sizeof comm, &t) || !str_startswith(comm, "irq/")) continue;
			for (u32 i = 0; i < irqth_n; i++)
				if (!irqth[i].pid && ngd_live_irq_comm(comm, irqth[i].name)) irqth[i].pid = pid;
		}
	}
	close(fd);
}

/* the ticks of the thread for key; false = no such thread (yet) */
static bool irqth_ticks(const char *key, u64 *ticks)
{
	u32 i;
	char comm[24];
	for (i = 0; i < irqth_n && !str_eq(irqth[i].name, key); i++) {}
	if (i == irqth_n) {
		if (irqth_n >= NGD_LIVE_IRQ_SRCS) return false;
		irqth[irqth_n].name = key;
		irqth[irqth_n++].pid = 0;
		irqth_walk_next = 0;                          /* a new name: walk at once */
	}
	if (irqth[i].pid > 0 && pid_stat(irqth[i].pid, comm, sizeof comm, ticks) && ngd_live_irq_comm(comm, key)) return true;
	irqth[i].pid = 0;
	if (mono_ms() < irqth_walk_next) return false;
	irqth_walk_next = mono_ms() + NGD_LIVE_SLOW_MS;
	irqth_walk();
	return irqth[i].pid > 0 && pid_stat(irqth[i].pid, comm, sizeof comm, ticks) && ngd_live_irq_comm(comm, key);
}

/* ---- one read ---- */
#define TY_N 8
enum { TY_RX, TY_TX, TY_LT, TY_DT, TY_VCC, TY_PLOAM, TY_PSM };
struct sample_cache {
	long nstat, nmem, nirq, npe, nonust, ngtca;
	bool stat_t, mem_t, irq_t, pe_t, onust_t, gtca_t, tree_t, gp_t, hl_t, qd_t, up_t;
	int up;                                       /* lane.pause: ngd_up_state, -1 = null */
	struct ngd_live_pe pe;                        /* (read_raw zeroes every member above pe; pe and ga are parsed on read) */
	struct ngd_live_pe_ring per;                  /* kept across reads: the last pe_live windows, one per read */
	struct ngd_live_ga ga;
	struct ngd_gp gp;                             /* gpe_gem_port counted, host_lane parsed */
	struct ngd_hl hl;
	s8 ty[TY_N];                                  /* 0 untried, 1 ok, -1 failed */
	u8 rx[32], tx[24], lt[2], dt[2], vcc[4], ploam[12], psm[8];
	struct { const struct ngd_live_cli *c; u32 off, len; s8 st; } cl[24];   /* 7 FAST/MID + 3 SLOW + 8 gpegtcg (phase 5) */
	u32 ncl, used;
};

static bool ty_get(struct sample_cache *sc, int k)
{
	static const struct { u32 req; u8 dev, len; } T[] = {
		[TY_RX] = { 0x4020cf0cu, NGD_LIVE_DEV_OPTIC, 32 }, [TY_TX] = { 0x4018cf0du, NGD_LIVE_DEV_OPTIC, 24 },
		[TY_LT] = { 0x4002cb03u, NGD_LIVE_DEV_OPTIC, 2 }, [TY_DT] = { 0x4002cb02u, NGD_LIVE_DEV_OPTIC, 2 },
		[TY_VCC] = { 0x4004cb0au, NGD_LIVE_DEV_OPTIC, 4 }, [TY_PLOAM] = { 0x400c0604u, NGD_LIVE_DEV_ONU, 12 },
		[TY_PSM] = { 0x40080802u, NGD_LIVE_DEV_ONU, 8 },
	};
	u8 *const buf[] = { sc->rx, sc->tx, sc->lt, sc->dt, sc->vcc, sc->ploam, sc->psm };
	if (!sc->ty[k]) sc->ty[k] = typed(T[k].dev, T[k].req, buf[k], T[k].len) ? 1 : -1;
	return sc->ty[k] > 0;
}

/* this sample's reply of command c (one call per command per sample), or NULL */
static const char *cli_get(struct sample_cache *sc, const struct ngd_live_cli *c)
{
	long n;
	for (u32 i = 0; i < sc->ncl; i++)
		if (sc->cl[i].c == c) return sc->cl[i].st > 0 ? clistore + sc->cl[i].off : NULL;
	n = cli_call(c);
	if (sc->ncl < ARRAY_LEN(sc->cl) && n >= 0 && sc->used + (u32)n + 1u <= sizeof clistore) {
		u32 i = sc->ncl++;
		sc->cl[i].c = c;
		sc->cl[i].off = sc->used;
		sc->cl[i].len = (u32)n;
		sc->cl[i].st = 1;
		memcpy(clistore + sc->used, clibuf, (size_t)n + 1u);
		sc->used += (u32)n + 1u;
		return clistore + sc->cl[i].off;
	}
	if (sc->ncl < ARRAY_LEN(sc->cl)) {        /* failed: remembered, not retried in this sample */
		sc->cl[sc->ncl].c = c;
		sc->cl[sc->ncl++].st = -1;
		return NULL;
	}
	return n >= 0 ? clibuf : NULL;                /* the cache is full: the reply is valid until the next call */
}

/* this sample's /proc/driver/onu/gtc_alarm, parsed once (the alarm rows and the PON tree read the same file); false = absent or
 * empty (the GTC block not mapped) */
static bool gtca_get(struct sample_cache *sc)
{
	if (!sc->gtca_t) {
		sc->ngtca = read_into(P_gtca, gtcabuf, sizeof gtcabuf);
		sc->gtca_t = true;
		if (sc->ngtca > 0) ngd_live_ga_parse(gtcabuf, (u32)sc->ngtca, &sc->ga);
	}
	return sc->ngtca > 0;
}

static struct ngd_tree tree;
/* the PLOAM state the last sample that read it saw (-1: none, or the read failed). The peak-only reads run only in O5: in
 * any other state no GEM port carries traffic. Learnt from the SLOW / FAST samples' own pon.state read, never by a read of its own,
 * so the gate follows a state change within one SLOW interval */
static s32 ploam_seen = -1;

static u32 be32_at(const u8 *b)
{
	return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
}

/* the shared fibre — the driver's /proc/driver/onu/pon_load (raw cumulative counters; no read effect), read in the same
 * sample as the tree above (the rows' arithmetic: ngd_live.c ngd_pl_*). Absent (an older driver, the host tests): every row null */
static const char P_pl[] = ROOT "/proc/driver/onu/pon_load";
static char plbuf[NGD_PL_FILE];
static struct ngd_pl_state pls;

static void pl_read(struct ngd_pl *p, u64 t_ms)
{
	long n = read_into(P_pl, plbuf, sizeof plbuf);
	if (n > 0) {
		ngd_pl_parse(plbuf, (u32)n, t_ms, p);
	} else {
		memset(p, 0, sizeof *p);
		p->t_ms = t_ms;
	}
}

static void pl_keep(u64 t_ms)
{
	struct ngd_pl p;
	pl_read(&p, t_ms);
	ngd_pl_keep(&pls, &p);
}

static void tree_read(struct sample_cache *sc, u64 t_ms)
{
	const u32 need = 1u << NGD_LIVE_GA_FRM_LAST | 1u << NGD_LIVE_GA_FRM_AGE;
	s32 ploam = -1;
	bool have;
	if (ty_get(sc, TY_PLOAM) && be32_at(sc->ploam) <= 7u) ploam = (s32)be32_at(sc->ploam);
	have = gtca_get(sc) && (sc->ga.frm_have & need) == need;
	ngd_tree_feed(&tree, t_ms, ploam, have, have ? sc->ga.frm[NGD_LIVE_GA_FRM_LAST] : 0u,
		      have ? sc->ga.frm[NGD_LIVE_GA_FRM_AGE] : 0u);
	{
		struct ngd_pl p;
		pl_read(&p, t_ms);
		ngd_pl_sample(&pls, &p, ngd_tree_class(&tree));
	}
}

static bool tree_value(int op, u64 t_ms, s64 *v)
{
	s32 x = op == NGD_OP_TREE_NOW ? tree.now_pm : op == NGD_OP_TREE_MAX ? ngd_tree_max_pm(&tree, t_ms) :
		op == NGD_OP_TREE_CLASS ? ngd_tree_class(&tree) : op == NGD_OP_PL_US_MEAN ? pls.us_mean_pm :
		op == NGD_OP_PL_OWN_DS ? pls.own_ds_kbps : op == NGD_OP_PL_MC_DS ? pls.mc_ds_kbps :
		op == NGD_OP_PL_TREE_DS ? pls.tree_ds_pm : op == NGD_OP_PL_TREE_DS_MAX ? pls.tree_ds_max_pm :
		op == NGD_OP_PL_SWEEP ? pls.sweep_state : op == NGD_OP_PL_DS_CAP ? pls.ds_cap_kbps : NGD_LIVE_NULL;
	if (x == NGD_LIVE_NULL) return false;
	*v = x;
	return true;
}

/* Σ over ingress queues 0..8 of `gpe_sce_counter_get 3 <q>` (MBX; a queue that fails makes the sum null) */
static bool sce_discard(s64 *v)
{
	struct ngd_live_cli c = ngd_live_cli_sce_discard;
	s64 sum = 0, x;
	for (u32 q = 0; q < 9; q++) {
		c.args[1] = q;
		if (cli_call(&c) < 0 || !ngd_live_cli_field(clibuf, "counter", &x)) return false;
		sum += x;
	}
	*v = sum;
	return true;
}

/* the egress queues' discards: one `gpetcg 0 <q>` per queue the shaper sampler's last scan gave a direction (the four colours
 * summed), fed to both directions' running sums — once per sample, for its two rows. Before the first complete scan (the first
 * SLOW tick) no queue is known and both rows are null */
static struct ngd_qd qd_up, qd_down;
static u8 qd_ok[NGD_QD_QUEUES];
static u64 qd_cnt[NGD_QD_QUEUES];
static bool qd_have[2];

static void qd_read(void)
{
	struct ngd_live_cli c = ngd_live_cli_qdrop;
	s64 x, e;
	for (u32 q = 0; q < NGD_QD_QUEUES; q++) {
		qd_ok[q] = 0;
		if (!SH.qmap || SH.qdir[q] == NGD_QD_NONE) continue;
		c.args[1] = q;
		/* errorcode 0 only: a failed read prints zeros, which must not become a new base */
		if (cli_call(&c) >= 0 && ngd_live_cli_field(clibuf, "errorcode", &e) && e == 0 && ngd_live_cli_sum(clibuf, c.field, &x) &&
		    x >= 0) {
			qd_cnt[q] = (u64)x;
			qd_ok[q] = 1;
		}
	}
	qd_have[0] = SH.qmap && ngd_qd_feed(&qd_up, SH.qdir, NGD_QD_UP, qd_ok, qd_cnt);
	qd_have[1] = SH.qmap && ngd_qd_feed(&qd_down, SH.qdir, NGD_QD_DOWN, qd_ok, qd_cnt);
}

/* Read every row due in `mask` (bit (1 << row.per)): each source at most once. need_fl: only rows carrying one of these
 * row.fl bits (0 = every due row) — the peak-only read. */
static void read_raw(const struct ngd_live *X, struct ngd_live_raw *raw, u32 mask, u8 need_fl)
{
	static struct sample_cache sc;
	u64 us0 = mono_us();
	memset(raw, 0, sizeof *raw);
	memset(&sc, 0, offsetof(struct sample_cache, pe));
	memset(sc.ty, 0, sizeof sc.ty);
	sc.ncl = sc.used = 0;
	raw->t_ms = mono_ms();
	for (u32 r = 0; r < X->nrow; r++) {
		const struct ngd_live_row *w = &X->row[r];
		u64 a = 0, b = 0;
		s64 v = 0;
		bool ok = false;
		if (!ngd_live_due_row(w, mask)) continue;
		if (need_fl && !(w->fl & need_fl)) continue;
		if (!ngd_live_row_gem_ok(w, inv.gem_in_use)) continue;
		switch (w->src) {
		case NGD_LS_CPU: case NGD_LS_CTXT: case NGD_LS_INTR:
			if (!sc.stat_t) { sc.nstat = read_into(P_stat, statbuf, sizeof statbuf); sc.stat_t = true; }
			if (sc.nstat <= 0) break;
			if (w->src == NGD_LS_CPU && w->op == NGD_OP_CPU_IRQ) ok = ngd_live_stat_cpu_irq(statbuf, (u32)sc.nstat, &a, &b);
			else if (w->src == NGD_LS_CPU) ok = ngd_live_stat_cpu_line(statbuf, (u32)sc.nstat, w->key ? w->key : "cpu", &a, &b);
			else ok = ngd_live_stat_u64(statbuf, (u32)sc.nstat, w->src == NGD_LS_CTXT ? "ctxt" : "intr", &a);
			break;
		case NGD_LS_LOAD1: {
			long n = read_into(P_loadavg, smallbuf, sizeof smallbuf);
			if (n > 0 && (ok = ngd_live_load1(smallbuf, (u32)n, &v))) a = (u64)v;
			break;
		}
		case NGD_LS_MEMINFO:
			if (!sc.mem_t) { sc.nmem = read_into(P_meminfo, membuf, sizeof membuf); sc.mem_t = true; }
			if (sc.nmem > 0 && (ok = ngd_live_meminfo(membuf, (u32)sc.nmem, w->key, &v))) a = (u64)v;
			break;
		case NGD_LS_CONNTRACK: {
			long n = read_into(P_conntrack, smallbuf, sizeof smallbuf);
			if (n > 0 && (ok = ngd_live_int_file(smallbuf, (u32)n, &v))) a = (u64)v;
			break;
		}
		case NGD_LS_PLOAM_CUR: case NGD_LS_PLOAM_PREV: {
			u32 k = w->src == NGD_LS_PLOAM_CUR ? 0u : 4u;
			if (ty_get(&sc, TY_PLOAM)) {
				u32 s = (u32)sc.ploam[k] << 24 | (u32)sc.ploam[k + 1] << 16 | (u32)sc.ploam[k + 2] << 8 | sc.ploam[k + 3];
				if (s <= 7u) { a = s; ok = true; }
			}
			break;
		}
		case NGD_LS_PSM:
			if (ty_get(&sc, TY_PSM)) {
				a = (u32)sc.psm[0] << 24 | (u32)sc.psm[1] << 16 | (u32)sc.psm[2] << 8 | sc.psm[3];
				ok = a <= 0xffffu;
			}
			break;
		case NGD_LS_BOSA_RX:
			if (ty_get(&sc, TY_RX) && (ok = ngd_live_bosa_rx(sc.rx, w->op, &v))) a = (u64)v;
			break;
		case NGD_LS_BOSA_TX:
			if (ty_get(&sc, TY_TX) && (ok = ngd_live_bosa_tx(sc.tx, w->op, &v))) a = (u64)v;
			break;
		case NGD_LS_LASER_T:
			if ((ok = ty_get(&sc, TY_LT))) a = (u64)ngd_live_kelvin_c100(sc.lt);
			break;
		case NGD_LS_DIE_T:
			if ((ok = ty_get(&sc, TY_DT))) a = (u64)ngd_live_kelvin_c100(sc.dt);
			break;
		case NGD_LS_VCC:
			if ((ok = ty_get(&sc, TY_VCC))) a = (u64)ngd_live_vcc_mv(sc.vcc);
			break;
		case NGD_LS_IRQ:
			if (!sc.irq_t) { sc.nirq = read_into(P_irq, irqbuf, sizeof irqbuf); sc.irq_t = true; }
			if (sc.nirq > 0) ok = ngd_live_irq(irqbuf, (u32)sc.nirq, w->key, &a);
			break;
		case NGD_LS_PE:
			if (!sc.pe_t) {
				sc.npe = read_into(P_pe, pebuf, sizeof pebuf);
				sc.pe_t = true;
				if (sc.npe > 0) {                 /* each read of pe_live is a new window: it enters the ring here, once */
					ngd_live_pe_parse(pebuf, (u32)sc.npe, &sc.pe);
					ngd_live_pe_keep(&sc.per, &sc.pe, raw->t_ms);
				}
			}
			if (sc.npe > 0 && (ok = ngd_live_pe_value(&sc.pe, w->op, w->key, &v))) a = (u64)v;
			break;
		case NGD_LS_CLI: {
			const char *rep;
			if (!w->cli || !(rep = cli_get(&sc, w->cli))) break;
			if (w->op == NGD_OP_SUM) ok = ngd_live_cli_sum(rep, w->key, &v);
			else if (w->op == NGD_OP_HEALTH) ok = ngd_live_sce_health(rep, &v);
			else if (w->op == NGD_OP_SPEED) ok = ngd_live_cli_field(rep, w->key, &v) && ngd_live_link_mbps(v, &v);
			else ok = ngd_live_cli_field(rep, w->key ? w->key : w->cli->field, &v);
			if (ok) a = (u64)v;
			break;
		}
		case NGD_LS_SCE_DISCARD:
			if ((ok = sce_discard(&v))) a = (u64)v;
			break;
		case NGD_LS_ONU_STATUS:
			if (!sc.onust_t) { sc.nonust = read_into(P_onust, onustbuf, sizeof onustbuf); sc.onust_t = true; }
			if (sc.nonust > 0) ok = ngd_live_isr_max_us(onustbuf, (u32)sc.nonust, w->key, &a);
			break;
		case NGD_LS_IRQ_THREAD:
			ok = w->key && irqth_ticks(w->key, &a);
			break;
		case NGD_LS_GTC_ALARM:                    /* one read per sample for all 36 rows */
			if (gtca_get(&sc) && (ok = ngd_live_ga_value(&sc.ga, w->op, w->key, &v))) a = (u64)v;
			break;
		case NGD_LS_TREE:                         /* one read per sample for its three rows */
			if (!sc.tree_t) { tree_read(&sc, raw->t_ms); sc.tree_t = true; }
			if ((ok = tree_value(w->op, raw->t_ms, &v))) a = (u64)v;
			break;
		case NGD_LS_GEM_PORTS:                    /* one read per sample for its two rows; counts only */
			if (!sc.gp_t) {
				long n = read_into(P_gp, gpbuf, sizeof gpbuf);
				ngd_gp_parse(gpbuf, n > 0 ? (u32)n : 0u, sizeof gpbuf, &sc.gp);
				if (n > 0) explicit_bzero(gpbuf, (size_t)n);   /* the Port-IDs do not outlive the parse (the bytes read: the
				                                                 * rest stays zero, and a failed read wrote none) */
				sc.gp_t = true;
			}
			if ((ok = sc.gp.have)) a = w->op == NGD_OP_GP_DS_ENC ? sc.gp.ds_enc : sc.gp.ds;
			break;
		case NGD_LS_HOST_LANE:                    /* one read per sample for its three rows */
			if (!sc.hl_t) {
				long n = read_into(P_hl, hlbuf, sizeof hlbuf);
				ngd_hl_parse(hlbuf, n > 0 ? (u32)n : 0u, &sc.hl);
				sc.hl_t = true;
			}
			if ((ok = ngd_hl_value(&sc.hl, w->op, &v))) a = (u64)v;
			break;
		case NGD_LS_US_PAUSE:                     /* one read per sample */
			if (!sc.up_t) {
				long n = read_into(P_up, hlbuf, sizeof hlbuf);
				sc.up = n > 0 ? ngd_up_state(hlbuf, (u32)n) : -1;
				sc.up_t = true;
			}
			if ((ok = sc.up >= 0)) a = (u64)sc.up;
			break;
		case NGD_LS_QDROP:                        /* one read of the queues per sample for its two rows */
			if (!sc.qd_t) { qd_read(); sc.qd_t = true; }
			if ((ok = qd_have[w->op == NGD_OP_QD_DOWN])) a = w->op == NGD_OP_QD_DOWN ? qd_down.total : qd_up.total;
			break;
		default:
			break;
		}
		if (ok) {
			raw->a[r] = a;
			raw->b[r] = b;
			raw->ok[r] = 1;
		}
	}
	if (need_fl & NGD_LIVE_F_PEAK) pl_keep(raw->t_ms);   /* the peak-only read carries the shared-fibre counters on */
	if (sc.ty[TY_PLOAM])                          /* this sample read the PLOAM state: the peak gate's view of it */
		ploam_seen = sc.ty[TY_PLOAM] > 0 ? (s32)be32_at(sc.ploam) : -1;
	for (u32 r = 0; r < X->nrow; r++)             /* the read's own cost, last: it includes every source above */
		if (X->row[r].src == NGD_LS_SELF && ngd_live_due_row(&X->row[r], mask)) {
			raw->a[r] = mono_us() - us0;
			raw->ok[r] = 1;
		}
}

/* ================================================================================== files */
struct fout { int fd; u32 bytes; };

static int flush_fd(struct ngd_live_out *o)
{
	struct fout *f = o->ctx;
	long w;
	if (!o->sb.len) return 0;
	w = io_write_all(f->fd, o->sb.buf, o->sb.len);
	if (w != (long)o->sb.len) return w < 0 ? (int)w : -EIO;
	f->bytes += o->sb.len;
	sb_reset(&o->sb);
	if (yield_) yield_();
	return 0;
}

typedef void (*render_fn)(struct ngd_live_out *o, const void *arg);

/* temp + rename; the renderer writes through the 8 KiB buffer */
static int write_file(const char *path, render_fn fn, const void *arg, u32 mode)
{
	char tmp[128];
	struct fout f = { -1, 0 };
	struct ngd_live_out o;
	int r;
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	f.fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, mode);
	if (f.fd < 0) { r = -errno; goto fail; }
	if (fchmod(f.fd, mode)) { r = -errno; close(f.fd); unlink(tmp); goto fail; }
	sb_init(&o.sb, outbuf, sizeof outbuf);
	o.flush = flush_fd;
	o.ctx = &f;
	o.err = 0;
	fn(&o, arg);
	r = o.err ? o.err : (sb_ok(&o.sb) ? flush_fd(&o) : -ENOBUFS);
	if (close(f.fd) && !r) r = -errno;               /* a failed close is a failed write: the old file stays */
	if (r) { unlink(tmp); goto fail; }
	r = rename(tmp, path);
	if (r < 0) r = -errno;
	if (r) { unlink(tmp); goto fail; }
	return 0;
fail:
	if (!write_fail++ && logf_) logf_(LOG_ERR, "live: cannot write %s (%d)", path, r);
	return r;
}

struct body_arg { int ring; u32 last; bool tier_fast; u32 period; u32 skip; };   /* skip: a method's window; files 0 */

/* the FAST documents are tool `live`, the SLOW ones tool `live_slow` (their `m` holds the SLOW ring's columns only) */
static void render_doc(struct ngd_live_out *o, const void *arg)
{
	const struct body_arg *b = arg;
	u64 now = mono_ms();
	bool slow = b->ring == NGD_LIVE_RING_SLOW;
	omng_env_open(&o->sb, slow ? "live_slow" : "live", NGD_VERSION, my_pid);
	sb_puts(&o->sb, slow ? ",\"live_slow\":" : ",\"live\":");
	ngd_live_body_win(o, &L, b->ring, b->last, b->skip, b->tier_fast, b->period);
	ngd_live_room(o, 64);
	omng_env_close(&o->sb, (u32)((now - t0_ms) / 1000u), (u32)(now / 1000u));
}

static void render_peak(struct ngd_live_out *o, const void *arg)
{
	(void)arg;
	ngd_live_peak_write(o, &L);
}

/* after every computed sample: a moved peak is persisted at once (a few hundred bytes on tmpfs; peaks move only while a
 * rate climbs to a new high) */
static void peak_persist(void)
{
	if (L.peak_changed) write_file(P_peak, render_peak, NULL, OMNG_STATUS_MODE);
}

static struct ngd_gtot G;
static char boot_id[48];

static void render_gtot_state(struct ngd_live_out *o, const void *arg)
{
	char line[400];
	u32 n = ngd_gtot_save(line, sizeof line, &G, boot_id);
	(void)arg;
	ngd_live_room(o, n + 1u);
	sb_putn(&o->sb, line, n);
}

static void gtot_feed(void)
{
	if (ngd_gtot_feed(&G, clibuf, mono_ms()) && G.changed) write_file(P_gtot, render_gtot_state, NULL, OMNG_STATUS_MODE);
}

static void gtot_body_hook(struct ngd_live_out *o, const void *arg)
{
	(void)arg;
	ngd_gtot_body(o, &G);
}

/* this boot's id (the restart memory's key): "" when unreadable */
static void gtot_begin(ngd_live_logf log)
{
	static char gb[512];
	long n = read_into(P_bootid, boot_id, sizeof boot_id);
	u32 k = n > 0 ? (u32)n : 0u;
	while (k && (boot_id[k - 1] == '\n' || boot_id[k - 1] == ' ')) k--;
	boot_id[k] = 0;
	for (u32 i = 0; i < k; i++)
		if (!((boot_id[i] >= '0' && boot_id[i] <= '9') || (boot_id[i] >= 'a' && boot_id[i] <= 'f') || boot_id[i] == '-')) {
			boot_id[0] = 0;                        /* not a boot id: unreadable */
			break;
		}
	n = read_into(P_gtot, gb, sizeof gb);
	if (n > 0 && ngd_gtot_restore(&G, gb, (u32)n, boot_id) && log)
		log(LOG_INFO, "live: this boot's GTC error totals carried over (%u reads)", G.reads);
	L.slow_gtot = gtot_body_hook;
}

static void pub_now(void)
{
	struct body_arg b = { NGD_LIVE_RING_FAST, 1, L.fast_on, L.fast_on ? NGD_LIVE_FAST_MS : NGD_LIVE_SLOW_MS, 0 };
	write_file(P_now, render_doc, &b, OMNG_STATUS_MODE);
}

static void pub_slow(void)
{
	if (bin_map) ngd_live_bin2_commit(bin_map, &L.slow);
}

/* ================================================================================== inventory */
/* a driver string (NUL-padded, 80 B): printable ASCII only */
static void printable(char *out, const char *in, u32 cap)
{
	u32 k = 0;
	for (u32 i = 0; i < 80 && in[i] && k + 1 < cap; i++) out[k++] = (in[i] >= 0x20 && in[i] < 0x7f) ? in[i] : '?';
	while (k && out[k - 1] == ' ') k--;
	out[k] = 0;
}

static void inv_read(void)
{
	long n;
	char b[80];
	s64 v;
	memset(&inv.kernel, 0, sizeof inv.kernel);
	n = read_into(P_osrelease, smallbuf, sizeof smallbuf);
	if (n > 0) {
		while (n && (smallbuf[n - 1] == '\n' || smallbuf[n - 1] == ' ')) smallbuf[--n] = 0;
		strlcpy(inv.kernel, smallbuf, sizeof inv.kernel);
	}
	n = read_into(P_cmdline, cpubuf, sizeof cpubuf);
	inv.have_cmdline = n >= 0;
	if (n >= 0) ngd_live_cmdline_clean(cpubuf, (u32)n, inv.cmdline, sizeof inv.cmdline, inv.cmdline_credentials,
					   sizeof inv.cmdline_credentials);
	else inv.cmdline[0] = inv.cmdline_credentials[0] = 0;
	inv.mem_total_kb = -1;
	n = read_into(P_meminfo, membuf, sizeof membuf);
	if (n > 0 && ngd_live_meminfo(membuf, (u32)n, "MemTotal", &v)) inv.mem_total_kb = v;
	inv.cpu_model[0] = 0;
	inv.bogomips_x100 = -1;
	n = read_into(P_cpuinfo, cpubuf, sizeof cpubuf);
	if (n > 0) {
		ngd_live_cpuinfo(cpubuf, (u32)n, "cpu model", inv.cpu_model, sizeof inv.cpu_model);
		if (ngd_live_cpuinfo(cpubuf, (u32)n, "BogoMIPS", b, sizeof b) && ngd_live_dec100(b, &v)) inv.bogomips_x100 = v;
	}
	/* phase 1b: the driver's versions and the packet engine's shape (NONE-class reads; gtcsg COR(o) covered by B27) */
	{
		static struct gpon_onu_version ver;
		inv.onu_version[0] = inv.pe_fw_version[0] = inv.cop_versions[0] = inv.optic_version[0] = 0;
		inv.onu_id = inv.pe_count = inv.pe_vms = inv.pool_segments = -1;
		inv.ds_fec = inv.us_fec = inv.response_time = -1;
		if (typed(NGD_LIVE_DEV_ONU, GPON_FIO_ONU_VERSION_GET, &ver, sizeof ver)) {
			printable(inv.onu_version, ver.onu_version, sizeof inv.onu_version);
			printable(inv.pe_fw_version, ver.fw_version, sizeof inv.pe_fw_version);
			printable(inv.cop_versions, ver.cop_version, sizeof inv.cop_versions);
		}
		if (cli_call(&ngd_live_cli_opticvg) >= 0)
			ngd_live_cli_str(clibuf, "version", inv.optic_version, sizeof inv.optic_version);
		if (cli_call(&ngd_live_cli_gtcsg) >= 0) {   /* ONE gtcsg (COR(o), B27); onu_id + fec + response_time from this reply */
			if (ngd_live_cli_field(clibuf, "onu_id", &v)) inv.onu_id = v;
			if (ngd_live_cli_field(clibuf, "ds_fec_enable", &v)) inv.ds_fec = v ? 1 : 0;
			if (ngd_live_cli_field(clibuf, "us_fec_enable", &v)) inv.us_fec = v ? 1 : 0;
			if (ngd_live_cli_field(clibuf, "onu_response_time", &v)) inv.response_time = v;
		}
		if (cli_call(&ngd_live_cli_gpesg) >= 0) {
			if (ngd_live_cli_field(clibuf, "num_pe", &v)) inv.pe_count = v;
			if (ngd_live_cli_field(clibuf, "ssb_size", &v)) inv.pool_segments = v;
		}
		if (cli_call(&ngd_live_cli_scesg) >= 0 && ngd_live_cli_field(clibuf, "tctrl0", &v))
			inv.pe_vms = __builtin_popcount((u32)v & 0xfu);   /* TCTRL0 bit 4p+v: PE 0's enabled VMs */
	}
	inv.gem_in_use = 0;
	for (u32 i = 0; i < NGD_LIVE_GEMS; i++) {
		bool used;
		if (cli_call(&ngd_live_cli_gpegtcg[i]) >= 0 && ngd_live_gem_used(clibuf, &used) && used) inv.gem_in_use |= 1u << i;
	}
	L.peak_watch = inv.gem_in_use != 0 && ploam_seen == 5;
}

static void render_inv(struct ngd_live_out *o, const void *arg)
{
	u64 now = mono_ms();
	(void)arg;
	omng_env_open(&o->sb, "live_inv", NGD_VERSION, my_pid);
	sb_puts(&o->sb, ",\"live_inv\":");
	ngd_live_inv_body(&o->sb, &inv, L.inv_seq);
	omng_env_close(&o->sb, (u32)((now - t0_ms) / 1000u), (u32)(now / 1000u));
}

/* live_inv.json's text is rendered ONCE per change into inv_doc (the capacity of the file writer's
 * buffer), then written from it, so the `inventory` method hands out the file's bytes with no read and no second rendering */
static char inv_doc[sizeof outbuf];
static u32 inv_doc_len;
static bool inv_doc_ok;

static void render_copy(struct ngd_live_out *o, const void *arg)
{
	(void)arg;
	sb_putn(&o->sb, inv_doc, inv_doc_len);
}

static void inv_render(void)
{
	struct ngd_live_out o;
	sb_init(&o.sb, inv_doc, sizeof inv_doc);
	o.flush = NULL;                                   /* (render_inv makes no room: one buffer) */
	o.ctx = NULL;
	o.err = 0;
	render_inv(&o, NULL);
	inv_doc_ok = sb_ok(&o.sb);
	inv_doc_len = inv_doc_ok ? o.sb.len : 0u;
}

/* re-read; publish only when the content (the body without inv_seq) changed — then inv_seq moves. true = changed.
 * The comparison key is the body of the file as last written: a failed write, or a body the key buffer cannot hold whole,
 * leaves no key, so the next refresh publishes again (whatever the content then is) */
static bool inv_refresh(void)
{
	static char b[3072];
	strbuf sb;
	u32 crc;
	inv_read();
	sb_init(&sb, b, sizeof b);
	ngd_live_inv_body(&sb, &inv, 0);
	crc = crc32_ieee(0, sb.buf, sb.len);
	if (inv_valid && crc == inv_crc && sb.len == inv_len) return false;
	L.inv_seq++;
	inv_render();
	inv_valid = false;                                /* no key until the file holds the body the `inventory` method serves */
	/* ROOT-ONLY: `cmdline_credentials` holds the /proc/cmdline tokens `cmdline` replaced (class secret) */
	if (write_file(P_inv, inv_doc_ok ? render_copy : render_inv, NULL, OMNG_STATUS_MODE_SECRET) == 0 && sb_ok(&sb)) {
		inv_crc = crc;
		inv_len = sb.len;
		inv_valid = true;
	}
	return true;
}

/* the previous daemon's inv_seq of this boot (so a client's cached inventory is never mistaken for the new one) */
static u32 inv_seq_prev(void)
{
	static char b[2048];
	long n = read_into(P_inv, b, sizeof b);
	const char *p;
	u32 v = 0;
	if (n <= 0 || !(p = strstr(b, "\"inv_seq\":"))) return 0;
	return parse_u32(p + 10, NULL, 10, &v) == 0 ? v : 0;
}

/* ================================================================================== the tick */
static void log_resets(void)
{
	if (!L.any_reset || !logf_) return;
	for (u32 r = 0; r < L.nrow; r++)
		if (L.reset[r]) logf_(LOG_NOTICE, "live: %s went back (a counter reset): null for this sample", L.row[r].id);
}

/* a FAST sample: the FAST rows, and every NGD_LIVE_MID_EVERY-th the MID rows too (MID / SLOW rows carry their last value in
 * between) */
static void sample_fast(u64 now)
{
	struct ngd_live_raw raw;
	s32 v[NGD_LIVE_MAX];
	u32 mask = 1u << NGD_LIVE_PER_FAST;
	if (L.fast_k++ % NGD_LIVE_MID_EVERY == 0) mask |= 1u << NGD_LIVE_PER_MID;
	read_raw(&L, &raw, mask, 0);
	ngd_live_compute(&L, &raw, v);
	log_resets();
	peak_persist();
	ngd_live_push(&L.fast, raw.t_ms, v);
	pub_now();
	L.fast_due += NGD_LIVE_FAST_MS;
	if (L.fast_due <= now) L.fast_due = now + NGD_LIVE_FAST_MS;   /* late: no burst of catch-up samples */
}

/* the SLOW ring's column of a row id (NGD_LIVE_MAX: the row is not kept there) */
static u32 slow_col(const char *id)
{
	for (u32 c = 0; c < L.slow.ncol; c++)
		if (!strcmp(L.row[L.slow.col[c]].id, id)) return c;
	return NGD_LIVE_MAX;
}

/* a SLOW sample: while FAST runs, the SLOW rows are read now and the FAST / MID rows come from the FAST reads of the interval
 * (the aggregate); without FAST every row is read now */
static void sample_slow(u64 now)
{
	s32 v[NGD_LIVE_MAX];
	struct ngd_live_raw raw;
	s32 dummy[NGD_LIVE_MAX];
	read_raw(&L, &raw, L.fast_on ? 1u << NGD_LIVE_PER_SLOW : NGD_LIVE_DUE_ALL, 0);
	ngd_live_compute(&L, &raw, dummy);
	log_resets();
	peak_persist();
	ngd_live_acc_take(&L, v);
	if (L.slow.t) ngd_live_push(&L.slow, now, v);    /* (no SLOW storage at all: bin_open could not even map memory) */
	if (drop_fn) {                                    /* the minute sample of the recorder's columns */
		s32 dv[NGD_DROP_COLS];
		for (u32 c = 0; c < NGD_DROP_COLS; c++) dv[c] = drop_lrow[c] < L.nrow ? v[drop_lrow[c]] : NGD_LIVE_NULL;
		drop_fn(60u, now, dv);
	}
	if (slow_fn && L.slow.t) slow_fn(&L.slow, slow_col("optic.rx_nw"), slow_col("pon.state"));
	shaper_tick(now);                                 /* before the SLOW files, which carry it */
	if (inv_refresh() && !L.fast_on) pub_now();       /* live_now.json carries inv_seq (the `live` reply too, at the call) */
	pub_slow();
	if (!L.fast_on) L.peak_due = now + NGD_LIVE_PEAK_MS;   /* the peak rows were just read: a full window to the next */
	L.slow_due += NGD_LIVE_SLOW_MS;
	if (L.slow_due <= now) L.slow_due = now + NGD_LIVE_SLOW_MS;
}

/* while no page watches, the F_PEAK rows (the in-use GEM indices) alone, every NGD_LIVE_PEAK_MS: their deltas go
 * through ngd_live_compute like any read (the SLOW aggregate of those rows is the same total delta / total interval), so
 * a peak is a 1 s rate with or without a page open. Nothing is published here: the files carry the peaks from the next
 * render (a page's first poll starts FAST, which renders at once). */
static void sample_peak(u64 now)
{
	struct ngd_live_raw raw;
	s32 dummy[NGD_LIVE_MAX];
	read_raw(&L, &raw, 1u << NGD_LIVE_PER_FAST, NGD_LIVE_F_PEAK);
	ngd_live_compute(&L, &raw, dummy);
	log_resets();
	peak_persist();
	L.peak_due += NGD_LIVE_PEAK_MS;
	if (L.peak_due <= now) L.peak_due = now + NGD_LIVE_PEAK_MS;
}

/* the drop recorder's 5-s read (its own context DL: rates over 5 s, nothing of L moves) */
static void sample_drop(u64 now)
{
	struct ngd_live_raw raw;
	s32 v[NGD_LIVE_MAX];
	read_raw(&DL, &raw, NGD_LIVE_DUE_ALL, 0);
	ngd_live_compute(&DL, &raw, v);
	memset(&DL.acc, 0, sizeof DL.acc);              /* DL keeps no aggregate (never taken) */
	if (drop_fn) drop_fn(5u, raw.t_ms, v);           /* DL's rows are the columns, in order */
	drop_due += NGD_DROP_S5_MS;
	if (drop_due <= now) drop_due = now + NGD_DROP_S5_MS;
}

static void drop_begin(u64 now_ms)
{
	struct ngd_live_raw raw;
	s32 dummy[NGD_LIVE_MAX];
	u32 found = 0;
#ifdef NGD_SANDBOX
	{
		struct stat st_;
		if (stat("./etc/drops_s5.test", &st_) != 0) return;
	}
#endif
	for (u32 c = 0; c < NGD_DROP_COLS; c++) {
		drop_lrow[c] = NGD_LIVE_MAX;
		for (u32 r = 0; r < L.nrow; r++)
			if (!strcmp(L.row[r].id, ngd_drop_cols[c])) {
				drop_rows[c] = L.row[r];
				drop_rows[c].fl &= (u8)~(NGD_LIVE_F_PEAK | NGD_LIVE_F_GEM);   /* no peak of its own, no GEM gate */
				drop_lrow[c] = r;
				found++;
				break;
			}
	}
	if (found != NGD_DROP_COLS) {                     /* (ngd_drop_test checks every id against the registry) */
		if (logf_) logf_(LOG_ERR, "drops: %u of %u sample columns are not in the registry: no 5-s samples", NGD_DROP_COLS - found,
				 NGD_DROP_COLS);
		return;
	}
	ngd_live_init(&DL, drop_rows, NGD_DROP_COLS, NULL, NULL, NULL, NULL, now_ms);   /* (no ring: the recorder keeps the samples) */
	read_raw(&DL, &raw, NGD_LIVE_DUE_ALL, 0);        /* the baseline: the first rates span 5 s */
	ngd_live_compute(&DL, &raw, dummy);
	memset(&DL.acc, 0, sizeof DL.acc);
	drop_due = now_ms + NGD_DROP_S5_MS;
	drop_on = true;
}

void ngd_live_set_drop(void (*fn)(u32 kind, u64 t_ms, const s32 *v))
{
	drop_fn = fn;
}

void ngd_live_set_slow(void (*fn)(const struct ngd_live_ring *R, u32 c_rx, u32 c_state))
{
	slow_fn = fn;
}

static void want_look(u64 now)
{
	int ev = ngd_live_want(&L, now);
	if (ev == NGD_LIVE_START) {
		if (logf_) logf_(LOG_INFO, "live: FAST sampling on (%u ms: a page is watching)", NGD_LIVE_FAST_MS);
		L.fast_k = 0;
		inv_refresh();
	} else if (ev == NGD_LIVE_STOP) {
		if (logf_) logf_(LOG_INFO, "live: FAST sampling off (no page for %u s); SLOW every %u s", NGD_LIVE_WANT_MS / 1000u,
				 NGD_LIVE_SLOW_MS / 1000u);
		pub_now();                                    /* live_now.json says "slow" now; the ring holds the session */
		L.peak_due = now + NGD_LIVE_PEAK_MS;          /* the peak-only reads take over, one window after the last FAST */
	}
}

static int bin_open(u64 now_ms)
{
	struct stat s;
	char tmp[sizeof P_bin + 8];
	u32 len = ngd_live_bin2_size(&L);
	int fd = open(P_bin, O_RDWR | O_CLOEXEC | O_NOFOLLOW), nfd, r = 0;
	void *p;
	if (fd < 0)
		fd = -errno;                               /* -ENOENT (no ring yet) is told apart below */
	if (fd >= 0 && fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_size == (s64)len) {
		p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
		if (p != MAP_FAILED) {
			int a = ngd_live_bin2_attach(&L, p, len, now_ms);
			if (a >= 0) {
				close(fd);
				bin_map = p;
				bin_len = len;
				bin_file = true;
				return a;
			}
			munmap(p, len);
			r = -EINVAL;
		}
	} else if (fd >= 0 || fd != -ENOENT) {
		r = -EINVAL;                               /* another size: another registry or version, not a file */
	}
	/* a new ring */
	snprintf(tmp, sizeof tmp, "%s.tmp", P_bin);
	nfd = open(tmp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
	if (nfd < 0) nfd = -errno;
	p = NULL;
	if (nfd >= 0 && ftruncate(nfd, len) == 0) {
		p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, nfd, 0);
		if (p == MAP_FAILED) p = NULL;
	}
	if (nfd >= 0) close(nfd);
	if (p) {
		bin_file = true;
	} else {
		if (nfd >= 0) unlink(tmp);
		p = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (p == MAP_FAILED) {                      /* not even memory: no SLOW ring at all */
			int e = -errno;                         /* before close / the logger can change errno */
			if (fd >= 0) close(fd);
			if (logf_) logf_(LOG_ERR, "live: no memory for the SLOW ring (%d)", e);
			return e;
		}
		if (logf_) logf_(LOG_WARNING, "live: %s cannot be made: the SLOW history is not kept across a restart", P_bin);
	}
	bin_map = p;
	bin_len = len;
	ngd_live_bin2_format(bin_map, &L);
	ngd_live_bin2_attach(&L, bin_map, len, now_ms);
	if (fd >= 0) close(fd);
	ngd_live_bin2_commit(bin_map, &L.slow);
	if (bin_file && rename(tmp, P_bin)) {
		unlink(tmp);
		if (logf_) logf_(LOG_WARNING, "live: %s not replaced: the SLOW history is not kept across a restart", P_bin);
	}
	return r;
}

void ngd_live_begin(u64 now_ms, s32 pid, ngd_live_logf log)
{
	const struct ngd_live_row *rp = ngd_live_rows;
	u32 nr = NGD_LIVE_N;
	struct ngd_live_raw raw;
	s32 dummy[NGD_LIVE_MAX];
	int rs;
	my_pid = pid;
	t0_ms = now_ms;
	logf_ = log;
#ifdef NGD_SANDBOX
	{
		struct stat s;
		if (stat("./etc/live_cli.test", &s) == 0) {
			memcpy(rows, ngd_live_rows, NGD_LIVE_N * sizeof ngd_live_rows[0]);
			rows[NGD_LIVE_N] = sbx_row;
			rp = rows;
			nr = NGD_LIVE_N + 1u;
		}
	}
#endif
	ngd_live_init(&L, rp, nr, fast_t, fast_v, NULL, NULL, now_ms);   /* the SLOW storage: bin_open */
	ngd_sh_init(&SH, sh_call, NULL, clibuf, sizeof clibuf);   /* its first scan at the first SLOW tick */
	L.slow_extra = ngd_sh_body_hook;
	L.slow_extra_arg = &SH;
	L.slow_tcg = tcg_body_hook;
	tcg_start();
	gtot_begin(log);                                  /* before the baseline read below, which is the first count */
	inv.start_uptime_s = (u32)(now_ms / 1000u);
	rs = bin_open(now_ms);
	if (rs > 0 && log) log(LOG_INFO, "live: SLOW history restored (%u samples, seq %u)", L.slow.n, L.slow.seq);
	else if (rs < 0 && log) log(LOG_NOTICE, "live: %s not restored (%d: another registry, or not this boot's)", P_bin, rs);
	{                                                 /* this boot's peaks of a previous daemon */
		static u8 pb[NGD_LIVE_PEAK_HDR + 16u * NGD_LIVE_MAX];
		int fd = open(P_peak, O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0);
		if (fd >= 0) {
			long n = io_read_full(fd, pb, sizeof pb);
			close(fd);
			if (n > 0 && ngd_live_peak_restore(&L, pb, (u32)n, now_ms) && log) log(LOG_INFO, "live: peaks restored");
		}
	}
	read_raw(&L, &raw, NGD_LIVE_DUE_ALL, 0);          /* the baseline: the first SLOW rates span a full interval */
	ngd_live_compute(&L, &raw, dummy);
	memset(&L.acc, 0, sizeof L.acc);               /* the baseline is not a sample of the first interval */
	L.inv_seq = inv_seq_prev();
	inv_refresh();
	L.peak_due = now_ms + NGD_LIVE_PEAK_MS;
	drop_begin(now_ms);
	pub_now();
}

bool ngd_live_watched(void)
{
	return L.fast_on;
}

u64 ngd_live_next(void)
{
	u64 d = ngd_live_due(&L);
	if (drop_on && drop_due < d) d = drop_due;        /* the recorder's 5-s read */
	if (tcg_run && !tcg_busy && tcg_req_for != L.slow_due) {     /* wake for the tcont_grant request */
		u64 r = L.slow_due > NGD_TCG_LEAD_MS ? L.slow_due - NGD_TCG_LEAD_MS : 0u;
		if (r < d) d = r;
	}
	return d;
}

void ngd_live_tick(u64 now, bool dump)
{
	u64 us0 = mono_us();
	bool did = false;
	want_look(now);
	tcg_tick(now);
	if (L.fast_on && now >= L.fast_due) {
		sample_fast(now);
		did = true;
	}
	if (now >= L.slow_due) {
		sample_slow(now);
		did = true;
	} else if (!L.fast_on && L.peak_watch && now >= L.peak_due) {
		sample_peak(now);
		did = true;
	}
	if (drop_on && now >= drop_due) {                /* the recorder's 5-s read (counted in the sampler's cost) */
		sample_drop(now);
		did = true;
	}
	if (dump) {
		inv_refresh();
		pub_now();
	}
	if (did) ngd_live_cost(&L, (u32)(mono_us() - us0));
}

#define NGD_UB_FAST_PAGE 64u            /* FAST samples per call at most (~0.75 KB each with 150 rows: one page ≈ 50 KB) */
#define NGD_UB_SLOW_PAGE 192u           /* SLOW samples per call at most (~0.3 KB each with 61 columns) */

static int flush_rb(struct ngd_live_out *o)
{
	const struct ngd_ub_rb *rb = o->ctx;
	if (!o->sb.len) return 0;
	if (rb->text_put(rb->u, o->sb.buf, o->sb.len) < 0) return -E2BIG;
	sb_reset(&o->sb);
	if (yield_) yield_();
	return 0;
}

/* one document of the reply (an array element): render_doc over b; -E2BIG = it does not fit the reply's room */
static int put_doc(const struct ngd_ub_rb *rb, const struct body_arg *b)
{
	struct ngd_live_out o;
	int r;
	if (rb->text_open(rb->u, NULL) < 0) return -ENOMEM;
	sb_init(&o.sb, outbuf, sizeof outbuf);
	o.flush = flush_rb;
	o.ctx = (void *)rb;
	o.err = 0;
	render_doc(&o, b);
	r = o.err ? o.err : (sb_ok(&o.sb) ? flush_rb(&o) : -ENOBUFS);
	if (r) {
		rb->text_abort(rb->u);
		return r;
	}
	rb->text_close(rb->u);
	return 0;
}

/* the samples > since of one ring (ngd_live_window), cut in half from its newest end until the page fits the reply */
static int live_doc(const struct ngd_ub_rb *rb, int ring, bool have_since, u32 since, u32 page, bool *more)
{
	const struct ngd_live_ring *R = ring == NGD_LIVE_RING_SLOW ? &L.slow : &L.fast;
	struct body_arg b;
	int r;
	memset(&b, 0, sizeof b);
	b.ring = ring;
	b.tier_fast = ring == NGD_LIVE_RING_FAST && L.fast_on;
	b.period = b.tier_fast ? NGD_LIVE_FAST_MS : NGD_LIVE_SLOW_MS;
	*more = ngd_live_window(R, have_since, since, page, &b.last, &b.skip);
	if (!b.last) b.last = 1;                         /* an empty ring: the empty document live_now.json is then */
	for (;;) {
		r = put_doc(rb, &b);
		if (r != -E2BIG || b.last == 1u) return r;
		b.skip += b.last - b.last / 2u;              /* keep the oldest half (the caller pages forward from it) */
		b.last /= 2u;
		*more = true;
	}
}

int ngd_live_api_live(const struct ngd_ub_call *c, const struct ngd_ub_rb *rb)
{
	void *u = rb->u;
	bool more = false, smore = false;
	u32 fpage = NGD_UB_FAST_PAGE, spage = NGD_UB_SLOW_PAGE;
	int r;
#ifdef NGD_SANDBOX
	{
		char pb[48];
		u32 f = 0, sl = 0, d = 0;
		long n = read_into("./api.page", pb, sizeof pb);
		if (n > 0 && sscanf(pb, "%u %u %u", &f, &sl, &d) == 3 && f && sl) {
			fpage = f;
			spage = sl;
		} else {
			d = 0;
		}
		ngd_ub_sbx_docs_max(d);
	}
#endif
	if (c->watch)                                     /* R3: the call is the heartbeat (FAST starts / stays at the tick); */
		ngd_live_touch(&L, mono_ms());           /* watch: false reads the rings without watching */
	rb->boolean(u, "ok", true);
	rb->u32(u, "seq", L.fast.seq);
	rb->u32(u, "pid", (u32)my_pid);
	rb->str(u, "tier", L.fast_on ? "fast" : "slow");
	rb->u32(u, "period_ms", L.fast_on ? NGD_LIVE_FAST_MS : NGD_LIVE_SLOW_MS);
	rb->u32(u, "inv_seq", L.inv_seq);
	rb->u32(u, "slow_seq", L.slow.seq);
	rb->array_open(u, "docs");
	r = live_doc(rb, NGD_LIVE_RING_FAST, c->have_since, c->since, fpage, &more);
	/* the SLOW page takes the room the FAST one left; when not even its oldest sample fits there, the reply carries no SLOW
	 * document and says slow_more: the caller's next call (slow_since unchanged) starts it — never an error, which lost the
	 * FAST page as well (a FAST page of 64 samples can end within one SLOW document of NGD_UB_DOCS_MAX) */
	if (!r && c->slow && L.slow.n &&
	    (r = live_doc(rb, NGD_LIVE_RING_SLOW, true, c->have_slow_since ? c->slow_since : 0u, spage, &smore)) == -E2BIG) {
		r = 0;
		smore = true;
	}
	rb->array_close(u);
	if (r) return (int)NGD_UB_ERR;                    /* not even one sample fitted the reply */
	rb->boolean(u, "more", more);
	if (c->slow) rb->boolean(u, "slow_more", smore);
	return 0;
}

int ngd_live_api_inventory(const struct ngd_ub_call *c, const struct ngd_ub_rb *rb)
{
	void *u = rb->u;
	if (!inv_doc_ok) {
		rb->boolean(u, "ok", false);
		rb->str(u, "error", "no_document");
		return 0;
	}
	rb->boolean(u, "ok", true);
	rb->u32(u, "inv_seq", L.inv_seq);
	if (c->have_inv_seq && c->inv_seq == L.inv_seq) {
		rb->boolean(u, "unchanged", true);
		return 0;
	}
	if (rb->text_open(u, "doc") < 0 || rb->text_put(u, inv_doc, inv_doc_len) < 0) {
		rb->text_abort(u);
		return (int)NGD_UB_ERR;
	}
	rb->text_close(u);
	return 0;
}

u32 ngd_live_inv_seq(void)
{
	return L.inv_seq;
}
