/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_env.c — see omng_env.h. SYS (MIPS). */
#include "omng_env.h"
#include "omng_envguard.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "slog/slog.h"
#include "mono/mono.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/file.h>
#include <sys/sysmacros.h>

#if defined(__mips__)
#define LOCK_PATH "/var/lock/fw_printenv.lock"   /* fw_env_main.c's, the one both images' fw_* tools take */

void (*omng_env_written_hook)(struct omng_uenv *x);
void (*omng_env_doc_hook)(const struct omng_uenv *x, int r, bool written);

int omng_mtd_guard_dev(const char *path, bool is_chr, bool write_switch, bool accept_deleted, bool *deleted)
{
	return omng_mtd_guard_named(path, is_chr, write_switch, accept_deleted, deleted, "uboot_env");
}

/* 1. (b): this process runs as the installed program */
static bool exe_is_program(bool accept_deleted, bool *deleted)
{
	char exe[160];
	long xl = readlink("/proc/self/exe", exe, sizeof exe - 1);
	if (xl < 0) return false;
	exe[xl] = 0;
	return omng_exe_is(exe, OMNG_PROGRAM_PATH, accept_deleted, deleted);
}

int omng_mtd_guard_named(const char *path, bool is_chr, bool write_switch, bool accept_deleted, bool *deleted, const char *want)
{
	bool del = false;
	if (deleted) *deleted = false;
	if (!is_chr) return OMNG_MTD_OK;
	if (!write_switch) return OMNG_MTD_SWITCH;
	if (!exe_is_program(accept_deleted, &del)) return OMNG_MTD_EXE;
	if (deleted) *deleted = del;
	u32 idx;
	if (!str_startswith(path, "/dev/mtd") || parse_u32_full(path + 8, 10, &idx)) return OMNG_MTD_NOTMTD;
	char mtd[2048], name[32];
	long n = io_read_file("/proc/mtd", mtd, sizeof mtd);
	if (n < 0 || !mtd_name_of(mtd, (size_t)n, idx, name, sizeof name) || !want || !str_eq(name, want))
		return OMNG_MTD_NAME;
	return OMNG_MTD_OK;
}

int omng_env_child_guard(bool write_switch, bool accept_deleted, char *path, u32 cap)
{
	char text[1024];                               /* the size uenv_open reads it with */
	struct uenv_cfg cfg;
	bool del;
	if (path && cap) path[0] = 0;
	long n = io_read_file("/etc/fw_env.config", text, sizeof text);
	if (n < 0 || uenv_parse_config(text, (u32)n, &cfg)) {
		if (!write_switch) return OMNG_MTD_SWITCH;
		return exe_is_program(accept_deleted, &del) ? OMNG_MTD_OK : OMNG_MTD_EXE;
	}
	for (u32 i = 0; i < cfg.ndev; i++) {
		struct stat st;
		bool chr = stat(cfg.dev[i].path, &st) == 0 && S_ISCHR(st.st_mode);
		int g = omng_mtd_guard_dev(cfg.dev[i].path, chr, write_switch, accept_deleted, NULL);
		if (g != OMNG_MTD_OK) {
			if (path && cap) strlcpy(path, cfg.dev[i].path, cap);
			return g;
		}
	}
	return OMNG_MTD_OK;
}

static void lock_drop(struct omng_uenv *x)
{
	if (!x->own_lock) return;
	flock(x->lockfd, LOCK_UN);
	close(x->lockfd);
	x->own_lock = false;
	x->lockfd = -1;
}

static void lock_holder(int fd, char *out, u32 cap)
{
	struct stat st;
	char buf[1024], line[256];
	u32 ll = 0;
	long pid = -1;
	strlcpy(out, "another process", cap);
	if (fstat(fd, &st)) return;
	int lf = open("/proc/locks", O_RDONLY | O_CLOEXEC);
	if (lf < 0) return;
	while (pid <= 0) {
		ssize_t n;
		do n = read(lf, buf, sizeof buf); while (n < 0 && errno == EINTR);
		if (n <= 0) break;
		for (ssize_t i = 0; i < n && pid <= 0; i++) {
			if (buf[i] != '\n') {
				if (ll < sizeof line - 1) line[ll++] = buf[i];
				continue;
			}
			line[ll] = 0;
			ll = 0;
			long p;
			unsigned maj, min;
			unsigned long long ino;
			if (sscanf(line, "%*u: %*s %*s %*s %ld %x:%x:%llu", &p, &maj, &min, &ino) == 4 &&
			    maj == major(st.st_dev) && min == minor(st.st_dev) && ino == (unsigned long long)st.st_ino && p > 0)
				pid = p;
		}
	}
	close(lf);
	if (pid <= 0) return;
	char cp[32], comm[24];
	snprintf(cp, sizeof cp, "/proc/%ld/comm", pid);
	long cn = io_read_file(cp, comm, sizeof comm);
	while (cn > 0 && (comm[cn - 1] == '\n' || comm[cn - 1] == ' ')) comm[--cn] = 0;
	if (cn > 0) snprintf(out, cap, "pid %ld (%s)", pid, comm);
	else snprintf(out, cap, "pid %ld", pid);
}

/* the same file, open flags and flock(LOCK_EX) as fw_env_main.c and uenv: every fw_* tool serialises with us. A bounded wait
 * says nothing for OMNG_UENV_LOCK_NOTICE_MS (a reader's normal hold), then names the holder (omng_env.h) */
static int lock_take(struct omng_uenv *x, const char *lock, u32 lock_ms, const char *tag)
{
	const char *path = lock ? lock : LOCK_PATH;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	if (fd < 0) return -errno;
	int r = io_flock_timeout(fd, LOCK_EX, 0);
	if (r == -EWOULDBLOCK) {
		u32 quiet = lock_ms < OMNG_UENV_LOCK_NOTICE_MS ? lock_ms : OMNG_UENV_LOCK_NOTICE_MS;
		char who[64];
		r = io_flock_timeout(fd, LOCK_EX, quiet);
		if (r == -ETIMEDOUT && lock_ms > quiet) {
			lock_holder(fd, who, sizeof who);
			slog(LOG_NOTICE, "%s%sU-Boot environment lock %s held by %s for %u ms already: waiting up to %u ms more",
				  tag ? tag : "", tag ? ": " : "", path, who, quiet, lock_ms - quiet);
			r = io_flock_timeout(fd, LOCK_EX, lock_ms - quiet);
		}
		if (r == -ETIMEDOUT) {
			lock_holder(fd, who, sizeof who);
			slog(LOG_WARNING, "%s%sU-Boot environment lock %s still held by %s after %u ms: gave up waiting",
				  tag ? tag : "", tag ? ": " : "", path, who, lock_ms);
		}
	}
	if (r) { close(fd); return r; }
	x->lockfd = fd;
	x->own_lock = true;
	return 0;
}

int omng_uenv_open(struct omng_uenv *x, const char *cfg, const char *lock, u32 uenv_flags, bool writer, u32 lock_ms,
		  const char *tag)
{
	u32 len = (writer ? 3u : 2u) * UENV_MAX_SIZE;
	omng_uenv_unlock(x);
	if (x->mem && x->len < len) omng_uenv_release(x);
	if (!x->mem) {                                /* a mapping still held is REUSED: its address stays (config_onu's
						       * co_env_peek pointers keep their earlier lifetime) */
		void *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED) return -errno;
		x->mem = m;
		x->len = len;
	}
	if (!lock) mkdir("/var/lock", 0755);       /* fw_env_main.c's lock dir (/var -> /tmp on both images) */
	int r = 0;
	if (lock_ms != OMNG_UENV_RT_LOCK) {
		r = lock_take(x, lock, lock_ms, tag);
		uenv_flags |= UENV_NO_LOCK;
	}
	if (!r)
		r = uenv_open(&x->e, cfg, lock, x->mem, x->mem + UENV_MAX_SIZE, writer ? x->mem + 2 * UENV_MAX_SIZE : NULL,
				 UENV_MAX_SIZE, uenv_flags);
	if (r) { lock_drop(x); return r; }               /* nothing locked; the mapping stays for a retry (release frees it) */
	x->locked = true;
	return 0;
}

void omng_uenv_unlock(struct omng_uenv *x)
{
	if (!x->locked) return;
	uenv_close(&x->e);
	lock_drop(x);
	x->locked = false;
}

void omng_uenv_release(struct omng_uenv *x)
{
	omng_uenv_unlock(x);
	lock_drop(x);
	if (x->mem) munmap(x->mem, x->len);
	x->mem = NULL;
	x->len = 0;
}

/* ------------------------------------------------------------------------------------------------ 3. safe to write */
static void copy_geo(const struct uenv_dev *d, struct omng_envsafe_geo *g)
{
	g->known = false;
	u32 idx;
	if (d->is_chr && omng_envsafe_mtd_index(d->path, &idx)) {
		char p[64], t[32];
		u64 base;
		snprintf(p, sizeof p, "/sys/class/mtd/mtd%u/offset", idx);
		long n = io_read_file(p, t, sizeof t - 1);
		if (n <= 0) return;
		t[n] = 0;
		if (parse_u64_full(t, 10, &base) || d->offset < 0) return;
		g->abs = base + (u64)d->offset;
		g->known = true;
		return;
	}
#ifdef OMNG_ENVSAFE_TEST_HOOKS
	const char *fb = getenv("OMNG_ENVSAFE_FILE_BASE");
	u64 base;
	if (!d->is_chr && fb && !parse_u64_full(fb, 16, &base) && d->offset >= 0) {
		g->abs = base + (u64)d->offset;
		g->known = true;
	}
#endif
}

int omng_uenv_safety(const struct omng_uenv *x, char *why, u32 cap)
{
	const struct uenv *e = &x->e;
	struct omng_envsafe_geo geo[2] = { { false, 0 }, { false, 0 } };
	if (!x->locked) {
		if (why && cap) snprintf(why, cap, "the U-Boot environment is not open");
		return OMNG_ENVSAFE_UNREADABLE;
	}
	for (u32 i = 0; i < e->cfg.ndev && i < 2; i++) copy_geo(&e->cfg.dev[i], &geo[i]);
	return omng_envsafe_check(e->img[0], e->redundant ? e->img[1] : NULL, e->envsize, e->current,
				  e->redundant && e->scheme == UENV_FLAG_BOOLEAN, geo, why, cap);
}

/* 8. */
void omng_env_failed_forget(void) { unlink(OMNG_ENV_FAILED_PATH); }

static void failed_note(const struct uenv *e, int r)
{
	char t[64];
	int n = snprintf(t, sizeof t, "error %d copy %d uptime_s %u\n", r, e->redundant ? !e->current : 0, (u32)(mono_ms() / 1000));
	mkdir("/var/run", 0755);
	mkdir("/var/run/omci-ng", 0755);
	io_replace_file(OMNG_ENV_FAILED_PATH, t, (size_t)n, 0644);
}

/* 8. and 9., after uenv_setvars / uenv_setimage */
static void write_note(const struct omng_uenv *x, int r, bool written)
{
	const struct uenv *e = &x->e;
	if (written) omng_env_failed_forget();             /* the flash took a write */
	else if (r && e->touched && !e->resync) failed_note(e, r);   /* (a resync's one try is not held against the writers after it) */
	if (e->touched && omng_env_doc_hook) omng_env_doc_hook(x, r, written);
}

int omng_uenv_setvars(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n, bool *written,
		      char *why, u32 cap)
{
	struct uenv *e = &x->e;
	*written = false;
	if (why && cap) why[0] = 0;
	if (!x->locked || !e->work || e->current < 0) return uenv_setvars(e, names, values, n, written);
	/* would it write? the same edit uenv_setvars makes, on its own work buffer (it rebuilds it from the current copy) */
	u32 hdr = e->redundant ? 5 : 4;
	memcpy(e->work, e->img[e->current], e->envsize);
	bool any = false;
	for (u32 i = 0; i < n; i++) {
		bool ch = false;
		if (uenv_set(e->work + hdr, e->envsize - hdr, names[i], values ? values[i] : NULL, &ch)) {
			any = true;                                   /* let uenv_setvars return its own error */
			break;
		}
		any |= ch;
	}
	if (!any && !(e->flags & UENV_SYNC_COPIES)) return 0;
	char w[200];
	int v = omng_uenv_safety(x, w, sizeof w);
	if (v != OMNG_ENVSAFE_OK) {
		if (why && cap) strlcpy(why, w, cap);
		return -EPROTO;
	}
	int r = uenv_setvars(e, names, values, n, written);
	write_note(x, r, *written);
	if (!r && *written && omng_env_written_hook) omng_env_written_hook(x);
	return r;
}

int omng_uenv_setimage(struct omng_uenv *x, const u8 *data, u32 dlen, bool force, bool *written, char *why, u32 cap)
{
	struct uenv *e = &x->e;
	*written = false;
	if (why && cap) why[0] = 0;
	if (!x->locked || !e->work || e->current < 0) return uenv_setimage(e, data, dlen, force, written);
	/* would it write? (uenv_setimage's own rule: forced, or the area differs from the current copy's) */
	u32 hdr = e->redundant ? 5 : 4;
	bool differs = dlen > e->envsize - hdr || memcmp(e->img[e->current] + hdr, data, dlen) != 0;
	for (u32 i = dlen; !differs && i < e->envsize - hdr; i++) differs = e->img[e->current][hdr + i] != 0;
	if (!force && !differs) return 0;
	char w[200];
	if (omng_uenv_safety(x, w, sizeof w) != OMNG_ENVSAFE_OK) {          /* the verdict, as for omng_uenv_setvars */
		if (why && cap) strlcpy(why, w, cap);
		return -EPROTO;
	}
	int r = uenv_setimage(e, data, dlen, force, written);
	write_note(x, r, *written);
	if (r == 0 && *written && omng_env_written_hook != NULL) omng_env_written_hook(x);   /* the write-through */
	return r;
}

/* ------------------------------------------------------------------------------------------------ 6. the write sequence */
/* "name=value" is a variable of the batch (the tripwire leaves those to the guard) */
static bool wr_in_batch(const char *entry, const char *const *names, const struct omng_uenv_wr *w)
{
	for (u32 k = 0; k < w->nb; k++) {
		const char *nm = names[w->idx[k]];
		size_t l = strlen(nm);
		if (!strncmp(entry, nm, l) && entry[l] == '=') return true;
	}
	return false;
}

static int wr_end(struct omng_uenv_wr *w, int step, int r)
{
	w->step = step;
	return r;
}

int omng_uenv_write(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n, struct omng_uenv_wr *w)
{
	struct uenv *e = &x->e;
	w->step = OMNG_UENV_WR_OK;
	w->written = w->exe_deleted = false;
	w->nb = w->at = w->kept = 0;
	w->var[0] = w->why[0] = 0;
	w->mtd_verdict = OMNG_MTD_OK;
	w->mtd_path = NULL;
	if (!x->locked || !e->work || e->current < 0) return wr_end(w, OMNG_UENV_WR_REFUSED, -EINVAL);   /* not opened as a writer */
	if (n > OMNG_UENV_WR_MAX) return wr_end(w, OMNG_UENV_WR_FIT, -E2BIG);
	u32 hdr = e->redundant ? 5 : 4, dlen = e->envsize - hdr;
	const u8 *cur = e->img[e->current] + hdr;
	u8 *sim = e->work + hdr;
	for (u32 i = 0; i < n; i++) {
		bool keep = (w->keep_mac >> i) & 1u;
		const char *st = w->same || keep ? uenv_get(cur, dlen, names[i]) : NULL, *val = values[i];
		if (keep && omng_env_is_mac(st)) {
			w->kept |= 1u << i;
			continue;
		}
		if (st && w->same && w->same(i, st, w->ctx, &val)) continue;
		w->idx[w->nb] = i;
		w->val[w->nb] = val;                  /* the callback's value, when it built one from the stored */
		w->nb++;
	}
	for (u32 k = 0; k < w->nb; k++) {
		const char *pv = uenv_get(cur, dlen, names[w->idx[k]]), *v = w->val[k];
		w->chg[k] = v[0] ? !pv || !str_eq(pv, v) : pv != NULL;   /* a delete of an absent variable is no change */
		if (omng_env_refuse_delete_reset(names[w->idx[k]], v, pv && pv[0], w->pw_clear)) {
			w->at = k;
			return wr_end(w, OMNG_UENV_WR_GUARD, -EPERM);
		}
	}
	/* simulate the batch on the work image: refuse what does not fit, and know whether anything changes */
	memcpy(e->work, e->img[e->current], e->envsize);
	for (u32 k = 0; k < w->nb; k++) {
		bool ch;
		int r = uenv_set(sim, dlen, names[w->idx[k]], w->val[k], &ch);
		if (r) return wr_end(w, OMNG_UENV_WR_FIT, r);
	}
	bool resync = (e->flags & UENV_SYNC_COPIES) && e->redundant &&
		      (e->info.data_differ || !e->info.crc_ok[0] || !e->info.crc_ok[1]);
	if (!memcmp(sim, cur, dlen) && !resync) return 0;   /* no real change (and no copy to resync): no erase, no write */
	/* tripwire: every variable outside the batch (goi_config above all) must survive the write byte-identical */
	for (const char *v = uenv_next(cur, dlen, NULL); v; v = uenv_next(cur, dlen, v)) {
		if (wr_in_batch(v, names, w)) continue;
		const char *eq = strchr(v, '=');
		if (!eq) continue;
		size_t nl = (size_t)(eq - v) + 1;
		strlcpy(w->var, v, nl < sizeof w->var ? nl : sizeof w->var);
		const char *nv = uenv_get(sim, dlen, w->var);
		if (!nv || !str_eq(nv, eq + 1)) return wr_end(w, OMNG_UENV_WR_TRIPWIRE, -EIO);
	}
	w->var[0] = 0;
	/* 1.: the MTD guard on every copy */
	for (u32 i = 0; i < e->cfg.ndev; i++) {
		const struct uenv_dev *d = &e->cfg.dev[i];
		bool del = false;
		int g = omng_mtd_guard_dev(d->path, d->is_chr, w->mtd_switch, w->accept_deleted, &del);
		w->exe_deleted |= del;
		if (g != OMNG_MTD_OK) {
			w->mtd_verdict = g;
			w->mtd_path = d->path;
			return wr_end(w, OMNG_UENV_WR_MTD, -EPERM);
		}
	}
	/* 3.: never write an env U-Boot would not boot from, or one at another place than /etc/fw_env.config says (a non-Huawei
	 * stick's layout) — refused whole, nothing written; then the write (CRC last) and the hook */
	const char *nm[OMNG_UENV_WR_MAX];
	for (u32 k = 0; k < w->nb; k++) nm[k] = names[w->idx[k]];
	if (access(OMNG_ENV_FAILED_PATH, F_OK) == 0) {     /* 8.: the block is not erased again for every writer of this start */
		strlcpy(w->why, "its flash block failed a write earlier in this start and is not erased again until the next one", sizeof w->why);
		return wr_end(w, OMNG_UENV_WR_UNSAFE, -EIO);
	}
	int r = omng_uenv_setvars(x, nm, w->val, w->nb, &w->written, w->why, sizeof w->why);
	if (r) return wr_end(w, r == -EPROTO ? OMNG_UENV_WR_UNSAFE : e->touched ? OMNG_UENV_WR_WRITE : OMNG_UENV_WR_REFUSED, r);
	return 0;
}

int omng_env_boot_check(const char *flag, const char *tag)
{
	const char *f = flag ? flag : OMNG_ENV_UNSAFE_FLAG;
	struct omng_uenv x = { .mem = NULL, .lockfd = -1 };
	char why[200];
	u32 fl = 0;
#ifdef OMNG_ENVSAFE_TEST_HOOKS
	fl = UENV_FORCE_BOOLEAN;                           /* the tests' file envs stand for the NOR pair */
#endif
	int v, r = omng_uenv_open(&x, NULL, NULL, fl, false, OMNG_UENV_RT_LOCK, tag);
	if (r) {
		v = OMNG_ENVSAFE_UNREADABLE;
		snprintf(why, sizeof why, "the U-Boot environment cannot be read through /etc/fw_env.config (%d)", r);
	} else {
		v = omng_uenv_safety(&x, why, sizeof why);
	}
	if (omng_env_doc_hook) omng_env_doc_hook(r ? NULL : &x, r, false);
	omng_uenv_release(&x);
	if (v == OMNG_ENVSAFE_OK) {
		unlink(f);
		return v;
	}
	char line[256];
	int len = snprintf(line, sizeof line, "%s: %s\n", omng_envsafe_name(v), why);
	if (len < 0 || (u32)len >= sizeof line) len = (int)strlen(line);
	char dir[128];
	strlcpy(dir, f, sizeof dir);
	char *sl = strrchr(dir, '/');
	if (sl && sl != dir) { *sl = 0; mkdir(dir, 0755); }
	int fd = open(f, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		io_write_all(fd, line, (size_t)len);
		close(fd);
	}
	slog(LOG_ERR, "%s%sU-Boot environment NOT safe to write (%s): %s; every env writer of this image is off this boot",
		  tag ? tag : "", tag ? ": " : "", omng_envsafe_name(v), why);
	return v;
}

const char *omng_uenv_preinit_cfg(const char *tmpcfg)
{
	if (access("/etc/fw_env.config", F_OK) == 0) return NULL;
	char t[4096];
	struct mtd_row r[32];
	long n = io_read_file("/proc/mtd", t, sizeof t);
	u32 nr = n > 0 ? mtd_rows(t, (size_t)n, r, 32) : 0;
	int at = mtd_row_find(r, nr < 32 ? nr : 32, "uboot_env");
	u32 copies = at >= 0 ? omng_envsafe_copies(r[at].size) : 0;
	if (!copies) {
		unlink(tmpcfg);
		return tmpcfg;
	}
	char c[160];
	u32 i = r[at].idx;
	int l = copies == 2 ? snprintf(c, sizeof c, "/dev/mtd%u 0x0 0x10000 0x10000\n/dev/mtd%u 0x40000 0x10000 0x10000\n", i, i)
			    : snprintf(c, sizeof c, "/dev/mtd%u 0x0 0x10000 0x10000\n", i);
	io_replace_file(tmpcfg, c, (size_t)l, 0644);
	return tmpcfg;
}
#endif
