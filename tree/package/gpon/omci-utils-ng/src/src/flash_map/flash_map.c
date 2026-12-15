/* SPDX-License-Identifier: GPL-2.0-only */
#include "fm.h"
#include "co_uboot.h"
#include "omng_status.h"
#include "omng_env.h"
#include "omng_envguard.h"
#include "omng_flashbad.h"
#include "omng_unitsnap.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include "uenv/uenv.h"
#include "crc32/crc32.h"
#include "sha256/sha256.h"
#include "proc/proc.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <time.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/sysmacros.h>

#ifdef FM_SANDBOX
#define FM_ROOT "."
#define FM_ENV_CFG "etc/fw_env.config"
#define FM_ENV_LOCK "var/lock/fw_printenv.lock"
#else
#define FM_ROOT ""
#define FM_ENV_CFG NULL
#define FM_ENV_LOCK NULL
#endif
#ifndef FLASH_MAP_MTD_WRITE
#define FLASH_MAP_MTD_WRITE 0
#endif
#define FM_UE_LOCK "/var/lock/unit_env_envtest.lock"      /* unit_env's env test / rebuild (ue.h UE_RUN_LOCK) */
#define FM_PREINIT_CFG "/tmp/flash_map.fw_env.config"
#define FM_RO_DIR "/tmp/.flash_map_ro"
#define FM_JFFS2_MAX ((FM_STASH_BLOCKS + 3u) * FM_BLOCK)

static char mtd_buf[4096], cmd_buf[4096], mounts_buf[32768];
static char out[65536];
static u8 blk_a[FM_BLOCK], blk_b[FM_BLOCK];
static u8 g_arch[FM_ARCHIVE_MAX];                      /* the settings archive */
static u8 g_jimg[FM_JFFS2_MAX];                        /* its JFFS2 image / the stash */
static struct fm_facts F;
static volatile sig_atomic_t g_stop;
static bool g_json, g_preinit;
static int g_lockfd = -1, g_ftfd = -1;

/* ============================================================================================== the job */
enum { J_IDLE = 0, J_RUNNING, J_DONE, J_REFUSED, J_FAILED, J_INTERRUPTED, J_RESTART };
static const char *const JSTATE[] = { "idle", "running", "done", "refused", "failed", "interrupted", "restart_needed" };
static struct job {
	const char *verb, *mode, *op;              /* "copy" / "layout" / "preinit"; "plan" / "run"; grow / shrink / single */
	u8 state;
	const char *phase;
	u32 refuse;
	s32 target;                                /* copy: the slot written */
	u32 boundary;                              /* layout: the boundary asked (FM_FLASH_SIZE: single) */
	u32 done, total;                           /* progress (blocks) */
	u32 settings_len, settings_blocks;
	bool settings;                             /* copy: with this unit's settings */
	bool invalidated, validated, env_layout, marker_set;
	char err[200];
	char sha_src[65], sha_dst[65];
	u64 t0;
} J;

static void set_err(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void set_err(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(J.err, sizeof J.err, fmt, ap);
	va_end(ap);
}

/* ============================================================================================== the log */
#ifndef FM_SANDBOX
static int g_kfd = -1;
#endif
static void say(int pri, const char *fmt, ...) ATTR_PRINTF(2, 3);
static void say(int pri, const char *fmt, ...)
{
	char b[400];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b + 14, sizeof b - 15, fmt, ap);
	va_end(ap);
	if (!g_preinit) {
		slog(pri, "%s", b + 14);
		return;
	}
	/* preinit has no syslog: the kernel log */
	memcpy(b, "<5>flash_map: ", 14);
	size_t l = strlen(b);
	b[l++] = '\n';
#ifdef FM_SANDBOX
	int fd = open("kmsg", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd >= 0) { io_write_all(fd, b, l); close(fd); }
#else
	if (g_kfd < 0) g_kfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (g_kfd >= 0) io_write_all(g_kfd, b, l);
#endif
}

/* ============================================================================================== the sandbox faults */
static u32 g_ops;
#ifdef FM_SANDBOX
#define NF 16
static struct { char k[16]; u32 a; } FL[NF];
static u32 nfl, cut_after, env_fail, envn;
static void ops_write(void)
{
	char b[16];
	int n = snprintf(b, sizeof b, "%u\n", g_ops);
	int fd = open("fm_ops", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) { io_write_all(fd, b, (size_t)n); close(fd); }
}
static void faults_load(void)
{
	atexit(ops_write);                     /* the operation count of an uncut run: the tests' cut matrix ends there */
	static char fb[2048];
	if (io_read_file("fm_faults", fb, sizeof fb) < 0) return;
	for (char *p = fb; p && *p;) {
		char *nl = strchr(p, '\n');
		if (nl) *nl = 0;
		char k[16];
		unsigned a = 0;
		if (sscanf(p, "%15s %i", k, (int *)&a) == 2) {
			if (!strcmp(k, "cut_after")) cut_after = a;
			else if (!strcmp(k, "env_fail")) env_fail = a;
			else if (nfl < NF) { strlcpy(FL[nfl].k, k, sizeof FL[nfl].k); FL[nfl++].a = a; }
		}
		p = nl ? nl + 1 : NULL;
	}
}
static bool fault(const char *k, u32 abs)
{
	for (u32 i = 0; i < nfl; i++)
		if (!strcmp(FL[i].k, k) && (FL[i].a & ~(FM_BLOCK - 1)) == (abs & ~(FM_BLOCK - 1))) return true;
	return false;
}
#endif
static void op_done(void)
{
	g_ops++;
#ifdef FM_SANDBOX
	if (cut_after && g_ops >= cut_after) _exit(99);      /* the power cut: nothing after this operation happens */
#endif
}

/* ============================================================================================== the env */
static int env_open(struct omng_uenv *x, bool writer)
{
	u32 fl = 0;
	const char *cfg = FM_ENV_CFG;
#ifdef FM_SANDBOX
	fl |= UENV_FORCE_BOOLEAN;
#else
	if (writer) fl |= UENV_ALLOW_MTD_WRITE;
	if (g_preinit && access("/etc/fw_env.config", F_OK)) cfg = omng_uenv_preinit_cfg(FM_PREINIT_CFG);
#endif
	return omng_uenv_open(x, cfg, FM_ENV_LOCK, fl, writer, 10000, "flash_map");
}

static const char *uget(const void *ctx, const char *n) { return uenv_getvar(&((const struct omng_uenv *)ctx)->e, n); }
static const char *cget(const void *ctx, const char *n) { return uenv_getvar(&((const struct omng_uenv *)ctx)->e, n); }

static void env_facts(struct fm_facts *f)
{
	struct omng_uenv x = { .mem = NULL };
	f->committed = f->valid[0] = f->valid[1] = -1;
	int r = env_open(&x, false);
	if (r) {
		snprintf(f->env_why, sizeof f->env_why, "the boot loader settings cannot be read (error %d)", r);
		omng_uenv_release(&x);
		return;
	}
	char why[160] = "";
	if (omng_uenv_safety(&x, why, sizeof why) != OMNG_ENVSAFE_OK) {
		strlcpy(f->env_why, why, sizeof f->env_why);
	} else {
		const char *c = uget(&x, "committed_image");
		f->committed = str_eq(c, "0") ? 0 : str_eq(c, "1") ? 1 : -1;
		for (int s = 0; s < 2; s++) {
			const char *v = uget(&x, s ? "image1_is_valid" : "image0_is_valid");
			f->valid[s] = str_eq(v, "0") ? 0 : str_eq(v, "1") ? 1 : -1;
			f->flash_bad[s] = omng_flash_bad_names(uget(&x, "flash_bad"), s);
		}
		const char *m = uget(&x, FM_MARKER);
		f->marker = m && m[0];
		if (f->marker) strlcpy(f->marker_v, m, sizeof f->marker_v);
		const char *rm = uget(&x, FM_RESET_MARKER);
		f->reset_marker = rm && rm[0];
		fm_layout_parse(uget, &x, &f->lay);
		f->env_read = true;
	}
	omng_uenv_release(&x);
}

static bool own_var(const char *n)
{
	static const char *const OWN[] = { "image0_is_valid", "image1_is_valid", "committed_image", "addmtdparts0", "addmtdparts1",
					   "kernel1_offs", "image1_addr", FM_MARKER };
	for (u32 i = 0; i < ARRAY_LEN(OWN); i++)
		if (str_eq(n, OWN[i])) return true;
	return false;
}

/* config_onu's U-Boot validator (co_uboot.h) on the env this batch makes: the ERROR findings it adds (0 = none). Slot facts: the
 * running slot accepted (it runs), a slot this batch marks valid as `fact_ok` says. */
static u32 validator_new_errors(struct omng_uenv *x, const char *const *names, const char *const *values, u32 n, int ok_slot,
				bool fact_ok, char *first, u32 cap)
{
	struct cu_env base = { cget, x }, nw;
	struct cu_diff d = { .n = 0 };
	for (u32 i = 0; i < n && i < CU_MAXCH; i++) {
		d.name[d.n] = names[i];
		d.value[d.n++] = values[i][0] ? values[i] : NULL;
	}
	struct cu_overlay ov;
	cu_overlay_init(&nw, &ov, &base, &d);
	static struct cu_facts fa;
	memset(&fa, 0, sizeof fa);
	fa.identical = -1;
	for (int s = 0; s < 2; s++) {
		bool on = (s == F.running) || (s == ok_slot);
		fa.slot[s].present = on;
		fa.slot[s].ok = on && (s == F.running || fact_ok);
		fa.slot[s].kind = on ? 'o' : 0;
		fa.slot[s].size = F.lay.kind ? fm_slot_size(&F.lay, s) : 0;
		fa.slot[s].reason = "";
	}
	static struct cu_findings a, b;
	cu_validate(&base, &base, &fa, &a);
	cu_validate(&base, &nw, &fa, &b);
	u32 extra = 0;
	for (u32 i = 0; i < b.n; i++) {
		if (b.f[i].level != CU_ERROR) continue;
		bool old = false;
		for (u32 k = 0; k < a.n && !old; k++)
			old = a.f[k].level == CU_ERROR && str_eq(a.f[k].code, b.f[i].code) && str_eq(a.f[k].arg, b.f[i].arg);
		if (old) continue;
		if (!extra && first) snprintf(first, cap, "%s%s%s", b.f[i].code, b.f[i].arg[0] ? ":" : "", b.f[i].arg);
		extra++;
	}
	return extra;
}

/* ONE transaction of this tool's variables ("" = delete), then a fresh read: every value as asked. validate: config_onu's
 * validator must find no new error (ok_slot / fact_ok: the slot this batch marks valid and whether it was proven). */
static int env_write(const char *const *names, const char *const *values, u32 n, bool validate, int ok_slot, bool fact_ok)
{
	struct omng_uenv x = { .mem = NULL };
	char why[200] = "";
	for (u32 i = 0; i < n; i++)
		if (!own_var(names[i]) || omng_env_protected(names[i])) {
			set_err("refusing to write %s", names[i]);
			return -EPERM;
		}
#ifdef FM_SANDBOX
	if (env_fail && ++envn == env_fail) {
		set_err("injected env failure");
		return -EIO;
	}
#endif
	int r = env_open(&x, true);
	if (r) {
		set_err("the boot loader settings cannot be opened (error %d)", r);
		omng_uenv_release(&x);
		return r;
	}
	if (validate) {
		char first[80] = "";
		if (validator_new_errors(&x, names, values, n, ok_slot, fact_ok, first, sizeof first)) {
			set_err("the boot loader settings would not pass the U-Boot page's checks (%s)", first);
			omng_uenv_release(&x);
			J.refuse |= OMNG_FR_VALIDATOR;
			return -EINVAL;
		}
	}
	if (x.e.cfg.ndev && x.e.cfg.dev[0].is_chr) {
		int g = omng_mtd_guard_dev(x.e.cfg.dev[0].path, true, FLASH_MAP_MTD_WRITE, false, NULL);
		if (!g && x.e.cfg.ndev > 1)
			g = omng_mtd_guard_dev(x.e.cfg.dev[1].path, x.e.cfg.dev[1].is_chr, FLASH_MAP_MTD_WRITE, false, NULL);
		if (g) {
			set_err("the boot loader settings may not be written by this program (guard %d)", g);
			omng_uenv_release(&x);
			return -EPERM;
		}
	}
	bool written = false;
	r = omng_uenv_setvars(&x, names, values, n, &written, why, sizeof why);
	omng_uenv_release(&x);
	if (r) {
		set_err("%s", why[0] ? why : "the boot loader settings were not written");
		return r;
	}
	if (written) op_done();
	r = env_open(&x, false);
	if (r) {
		set_err("the boot loader settings cannot be read back (error %d)", r);
		omng_uenv_release(&x);
		return r;
	}
	for (u32 i = 0; i < n && !r; i++) {
		const char *v = uget(&x, names[i]);
		if (!str_eq(v ? v : "", values[i])) {
			set_err("the boot loader setting %s did not read back", names[i]);
			r = -EIO;
		}
	}
	omng_uenv_release(&x);
	return r;
}

static int env_one(const char *name, const char *value)
{
	const char *n[1] = { name }, *v[1] = { value };
	return env_write(n, v, 1, false, -1, false);
}

/* ============================================================================================== the flash (absolute offsets) */
#ifdef FM_SANDBOX
static int g_img = -1;
static int img(void)
{
	if (g_img < 0) g_img = open("flash.img", O_RDWR | O_CLOEXEC);
	return g_img;
}
static int fl_read(u32 abs, u8 *b, u32 n)
{
	if (fault("read_fail", abs)) return -EIO;
	return io_pread_full(img(), b, n, abs) == (long)n ? 0 : -EIO;
}
static int fl_erase(u32 abs)
{
	static u8 ff[FM_BLOCK];
	memset(ff, 0xff, sizeof ff);
	bool fail = fault("erase_fail", abs);
	u32 n = fail ? FM_BLOCK / 2 : FM_BLOCK;
	if (io_pwrite_all(img(), ff, n, abs) != (long)n) return -EIO;
	op_done();
	return fail ? -EIO : 0;
}
static int fl_program(u32 abs, const u8 *b, u32 n)
{
	static u8 cur[FM_BLOCK];
	if (n > FM_BLOCK || io_pread_full(img(), cur, n, abs) != (long)n) return -EIO;
	for (u32 i = 0; i < n; i++) cur[i] &= b[i];                 /* NOR: a program clears bits only */
	bool fail = fault("prog_fail", abs);
	if (fail) cur[n / 2] |= 1;
	/* stuck ADDR: a bit that does not program, and the part says nothing (a silent failure: only a read-back sees it) */
	for (u32 i = 0; i < nfl; i++)
		if (!strcmp(FL[i].k, "stuck") && FL[i].a >= abs && FL[i].a < abs + n) cur[FL[i].a - abs] |= 0x01;
	if (io_pwrite_all(img(), cur, n, abs) != (long)n) return -EIO;
	/* disturb ADDR: programming the block after ADDR's flips one bit at ADDR (a cell that read right when written) */
	for (u32 i = 0; i < nfl; i++)
		if (!strcmp(FL[i].k, "disturb") && abs >= FM_BLOCK && (FL[i].a & ~(FM_BLOCK - 1)) == abs - FM_BLOCK) {
			u8 c;
			if (io_pread_full(img(), &c, 1, FL[i].a) == 1) {
				c ^= 0x01;
				io_pwrite_all(img(), &c, 1, FL[i].a);
			}
		}
	op_done();
	return fail ? -EIO : 0;
}
#else
struct mtdh { int fd; bool rw; };
static struct mtdh MH[FM_MTD_MAX];
/* the row of the current table holding [abs, abs+n): the smallest such partition */
static int row_for(u32 abs, u32 n)
{
	int best = -1;
	for (u32 i = 0; i < F.nm; i++) {
		const struct mtd_row *r = &F.m[i];
		if (r->offset < 0 || (u64)abs < (u64)r->offset || (u64)abs + n > (u64)r->offset + r->size) continue;
		if (best < 0 || r->size < F.m[best].size) best = (int)i;
	}
	return best;
}
static int mtd_fd(int ri, bool write)
{
	const struct mtd_row *r = &F.m[ri];
	struct mtdh *h = &MH[r->idx < FM_MTD_MAX ? r->idx : 0];
	if (h->fd > 0 && (h->rw || !write)) return h->fd;
	char p[32], line[64];
	snprintf(p, sizeof p, "/dev/mtd%u", r->idx);
	if (write) {
		if (!str_eq(r->name, "image0") && !str_eq(r->name, "image1") && !str_eq(r->name, "rootfs_data")) return -EPERM;
		/* never under a mounted file system (rootfs_data is not mounted in preinit, and the other slot never is) */
		char want[32];
		snprintf(want, sizeof want, "/dev/mtdblock%u ", r->idx);
		if (io_read_file("/proc/mounts", mounts_buf, sizeof mounts_buf) < 0 || strstr(mounts_buf, want)) return -EBUSY;
		if (omng_mtd_guard_named(p, true, FLASH_MAP_MTD_WRITE, false, NULL, r->name) != OMNG_MTD_OK) return -EPERM;
	}
	int fd = open(p, (write ? O_RDWR : O_RDONLY) | O_CLOEXEC | O_LARGEFILE);
	if (fd < 0) return -errno;
	struct stat st;
	struct mtdio_info mi;
	s64 off;
	snprintf(line, sizeof line, "/sys/class/mtd/mtd%u/offset", r->idx);
	char t[32];
	if (fstat(fd, &st) || !S_ISCHR(st.st_mode) || major(st.st_rdev) != 90 || minor(st.st_rdev) != 2 * r->idx ||
	    ioctl(fd, MTDIO_GETINFO, &mi) < 0 || mi.type != MTDIO_NORFLASH || mi.size != r->size || mi.erasesize != FM_BLOCK ||
	    io_read_file(line, t, sizeof t) <= 0 || parse_s64(t, NULL, 10, &off) || off != r->offset) {
		close(fd);
		J.refuse |= OMNG_FR_DEVICE;
		return -ENODEV;
	}
	if (h->fd > 0) close(h->fd);
	h->fd = fd;
	h->rw = write;
	return fd;
}
static int fl_read(u32 abs, u8 *b, u32 n)
{
	int ri = row_for(abs, n);
	if (ri < 0) return -ERANGE;
	int fd = mtd_fd(ri, false);
	if (fd < 0) return fd;
	long r = io_pread_full(fd, b, n, (s64)abs - F.m[ri].offset);
	return r == (long)n ? 0 : r < 0 ? (int)r : -EIO;
}
static int fl_erase(u32 abs)
{
	int ri = row_for(abs, FM_BLOCK);
	if (ri < 0) return -ERANGE;
	int fd = mtd_fd(ri, true);
	if (fd < 0) return fd;
	/* unlock = true: the erased block is written next (by this job or the overlay's JFFS2) — mtd's and unit_env's rule */
	int r = mtd_erase(fd, (u32)((s64)abs - F.m[ri].offset), FM_BLOCK, true);
	op_done();
	return r;
}
static int fl_program(u32 abs, const u8 *b, u32 n)
{
	int ri = row_for(abs, n);
	if (ri < 0) return -ERANGE;
	int fd = mtd_fd(ri, true);
	if (fd < 0) return fd;
	long w = io_pwrite_all(fd, b, n, (s64)abs - F.m[ri].offset);
	op_done();
	return w == (long)n ? 0 : w < 0 ? (int)w : -EIO;
}
#endif

/* erase one block and prove it blank */
static int erase_blank(u32 abs)
{
	int r = fl_erase(abs);
	if (r) return r;
	if ((r = fl_read(abs, blk_b, FM_BLOCK))) return r;
	for (u32 i = 0; i < FM_BLOCK; i++)
		if (blk_b[i] != 0xff) return -EIO;
	return 0;
}

/* program n bytes (a whole block, padded with 0xFF by the caller) at abs and read them back */
static int program_check(u32 abs, const u8 *b, u32 n)
{
	int r = fl_program(abs, b, n);
	if (r) return r;
	if ((r = fl_read(abs, blk_b, n))) return r;
	return memcmp(b, blk_b, n) ? -EIO : 0;
}

/* ============================================================================================== the facts */
/* the facts start with the env's (gather_env); preinit reads the rest (gather_rest) only when the env holds a layout marker */
static void gather_env(void)
{
	memset(&F, 0, sizeof F);
	F.committed = F.valid[0] = F.valid[1] = F.running = -1;
	F.rootfs_data_off = -1;
	env_facts(&F);
}

static void gather_rest(void)
{
	fm_rows_set(&F, mtd_rows_load(FM_ROOT, F.m, FM_MTD_MAX, mtd_buf, sizeof mtd_buf));
	if (io_read_file(FM_ROOT "/proc/cmdline", cmd_buf, sizeof cmd_buf) >= 0) {
		size_t n;
		const char *v = mtdparts_value(cmd_buf, strlen(cmd_buf), &n);
		F.cmdline_read = true;
		if (v && n && n < sizeof F.mtdparts) {
			memcpy(F.mtdparts, v, n);
			F.mtdparts[n] = 0;
		}
	}
	/* the flash root: "/dev/root /rom" once mount_root has moved it under the overlay, "/dev/root /" in PREINIT (before
	 * 80_mount_root, where `preinit` runs); a RAM boot's root is rootfs / tmpfs, never /dev/root */
	if (io_read_file(FM_ROOT "/proc/mounts", mounts_buf, sizeof mounts_buf) >= 0)
		F.root_flash = strstr(mounts_buf, "/dev/root /rom ") != NULL || strstr(mounts_buf, "/dev/root / ") != NULL;
	F.running = fm_running(&F);
	int rd = mtd_row_find(F.m, F.nm, "rootfs_data");
	if (rd >= 0 && F.running >= 0 && F.lay.kind != FM_L_UNSUPPORTED) {
		s64 off = F.m[rd].offset;
		u32 so = fm_slot_off(&F.lay, F.running);
		F.rootfs_data_off = off;
		if (off > (s64)so && !((u64)(off - so) % FM_BLOCK) && (u64)off < (u64)so + fm_slot_size(&F.lay, F.running))
			F.span = (u32)(off - so);
	} else if (rd >= 0 && F.root_flash && fm_one_slot(&F)) {
		/* one firmware partition: the running image's span inside "linux" (fm_one_slot found exactly one) */
		const struct mtd_row *lin = &F.m[mtd_row_find(F.m, F.nm, "linux")];
		s64 off = F.m[rd].offset;
		F.rootfs_data_off = off;
		if (lin->offset >= 0 && off > lin->offset && !((u64)(off - lin->offset) % FM_BLOCK) && off < lin->offset + (s64)lin->size)
			F.span = (u32)(off - lin->offset);
	}
	/* the other jobs' locks: free = flock succeeds (released at once; the run takes them for good below) */
	const char *locks[3] = { FM_ROOT FM_LOCK_PATH, FM_ROOT FM_FT_LOCK_PATH, FM_ROOT FM_UE_LOCK };
	for (int i = 0; i < 3; i++) {
		int fd = open(locks[i], O_RDONLY | O_CLOEXEC);
		if (fd < 0) continue;
		if (flock(fd, LOCK_SH | LOCK_NB) < 0 && errno == EWOULDBLOCK) {
			if (i == 1) F.ft_busy = true;
			else F.job_busy = true;
		}
		close(fd);
	}
}

static void gather(void)
{
	gather_env();
	gather_rest();
}

/* take this job's lock and flash_test's: refusing OMNG_FR_BUSY when either is held */
static bool take_locks(void)
{
	mkdir(FM_ROOT "/var/lock", 0755);
	g_lockfd = open(FM_ROOT FM_LOCK_PATH, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
	g_ftfd = open(FM_ROOT FM_FT_LOCK_PATH, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
	if (g_lockfd < 0 || flock(g_lockfd, LOCK_EX | LOCK_NB) < 0) return false;
	if (g_ftfd < 0 || flock(g_ftfd, LOCK_EX | LOCK_NB) < 0) return false;
	return true;
}

/* ============================================================================================== the document */
static void ival(strbuf *sb, s32 v)
{
	if (v < 0) sb_puts(sb, "null");
	else sb_printf(sb, "%d", (int)v);
}

/* A part of the flash the map draws and the backup reads. mtd: the kernel's index when the row came from the kernel's table,
 * else -1 (map_json matches it by offset and size). */
struct bpart { const char *name, *file; u32 off, size; s32 mtd; };
/* a layout this tool does not know (FM_L_UNSUPPORTED: a hand-edited boot command, another firmware's variables) — the
 * kernel's own slot partitions, by offset: "linux" (the booted one, whatever U-Boot named it) and image0 / image1, from
 * FM_SLOT0_OFF up; the one AT FM_SLOT0_OFF is image0, any other image1. The map lists them (from_kernel) and the backup reads
 * them: ONE rule, so the Flash page never drops a part the backup holds. p[n..max) receives them; returns the new count. */
static u32 kernel_slots(struct bpart *p, u32 n, u32 max)
{
	for (u32 i = 0; i < F.nm && n < max; i++) {
		const struct mtd_row *r = &F.m[i];
		if (r->offset < (s64)FM_SLOT0_OFF) continue;
		if (!str_eq(r->name, "linux") && !str_eq(r->name, "image0") && !str_eq(r->name, "image1")) continue;
		bool s0 = r->offset == FM_SLOT0_OFF;
		p[n++] = (struct bpart){ s0 ? "image0" : "image1", s0 ? "image0.bin" : "image1.bin", (u32)r->offset, r->size,
					 (s32)r->idx };
	}
	return n;
}

/* the map of a module with ONE firmware partition (fm_one_slot): the kernel's top-level partitions as they are, the firmware's
 * "linux" with the slot keys, nothing about slots it does not have; every job refused with one_slot */
static void map_json_one(strbuf *sb)
{
	sb_printf(sb, "{\"flash_size\":%u,\"erase_size\":%u,\"running\":null,\"ram_boot\":", fm_flash_end(&F), FM_BLOCK);
	omng_json_bool(sb, !F.root_flash);
	sb_puts(sb, ",\"committed\":null,\"layout\":{\"kind\":\"one_slot\",\"boundary\":null,\"factory\":false,\"why\":null,"
		"\"max_kernel_size\":null,\"table_matches\":false,\"pending\":null},\"partitions\":[");
	u32 idx[FM_MTD_MAX], n = fm_top_rows(&F, idx, FM_MTD_MAX);
	for (u32 i = 0; i < n; i++) {
		const struct mtd_row *r = &F.m[idx[i]];
		if (i) sb_putc(sb, ',');
		sb_puts(sb, "{\"name\":");
		omng_json_str(sb, r->name);
		sb_printf(sb, ",\"offset\":%u,\"size\":%u,\"mtd\":%u", (u32)r->offset, r->size, r->idx);
		if (str_eq(r->name, "linux")) {
			sb_puts(sb, ",\"from_kernel\":true,\"running\":");
			omng_json_bool(sb, F.root_flash);
			sb_puts(sb, ",\"valid\":null,\"committed\":false,\"retired\":false,\"image_span\":");
			if (F.root_flash && F.span) sb_putu(sb, F.span);
			else sb_puts(sb, "null");
		}
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],\"fit\":{\"image_span\":");
	if (F.span) sb_putu(sb, F.span);
	else sb_puts(sb, "null");
	sb_printf(sb, ",\"overlay_min_blocks\":%u,\"boundary_min\":null,\"boundary_max\":null,\"factory_boundary\":%u,"
		  "\"settings_max\":%u}", FM_OVERLAY_MIN_BLOCKS, FM_FACTORY_B, FM_ARCHIVE_MAX);
	sb_puts(sb, ",\"refused\":{\"copy\":");
	omng_fr_json(sb, OMNG_FR_ONE_SLOT, true);
	sb_puts(sb, ",\"single\":");
	omng_fr_json(sb, OMNG_FR_ONE_SLOT, true);
	sb_puts(sb, ",\"factory\":");
	omng_fr_json(sb, OMNG_FR_ONE_SLOT, true);
	sb_puts(sb, ",\"boundary\":");
	omng_fr_json(sb, OMNG_FR_ONE_SLOT, true);
	sb_puts(sb, "}}");
}

static void map_json(strbuf *sb)
{
	if (fm_one_slot(&F)) {
		map_json_one(sb);
		return;
	}
	sb_puts(sb, "{\"flash_size\":");
	sb_putu(sb, FM_FLASH_SIZE);
	sb_printf(sb, ",\"erase_size\":%u,\"running\":", FM_BLOCK);
	ival(sb, F.running);
	sb_puts(sb, ",\"ram_boot\":");
	omng_json_bool(sb, !F.root_flash);
	sb_puts(sb, ",\"committed\":");
	ival(sb, F.committed);
	sb_puts(sb, ",\"layout\":{\"kind\":");
	omng_json_str(sb, F.env_read ? fm_kind_name(F.lay.kind) : "unknown");
	sb_puts(sb, ",\"boundary\":");
	if (F.lay.kind) sb_putu(sb, F.lay.b);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"factory\":");
	omng_json_bool(sb, F.lay.kind == FM_L_TWO && F.lay.b == FM_FACTORY_B);
	sb_puts(sb, ",\"why\":");
	if (F.lay.why) omng_json_str(sb, F.lay.why);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"max_kernel_size\":");
	if (F.lay.kind) sb_putu(sb, F.lay.mks);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"table_matches\":");
	omng_json_bool(sb, F.lay.kind && !(fm_refusals_common(&F) & OMNG_FR_TABLE) && F.running >= 0);
	sb_puts(sb, ",\"pending\":");
	if (F.marker) omng_json_str(sb, F.marker_v);
	else sb_puts(sb, "null");
	sb_puts(sb, "},\"partitions\":[");
	/* U-Boot, its settings, then each slot as the env layout declares it (the kernel's mtd beside it); a layout this tool does
	 * not know: the slots as the kernel's table has them (kernel_slots, from_kernel true — the backup reads the same parts) */
	struct bpart P[4] = { { "uboot", 0, 0, FM_UBOOT_SIZE, -1 }, { "uboot_env", 0, FM_ENV_OFF, FM_ENV_SIZE, -1 },
			      { "image0", 0, 0, 0, -1 }, { "image1", 0, 0, 0, -1 } };
	u32 np = 2;
	bool from_kernel = !F.lay.kind;
	if (F.lay.kind) {
		P[2].off = FM_SLOT0_OFF, P[2].size = fm_slot_size(&F.lay, 0), np = 3;
		if (F.lay.kind == FM_L_TWO) P[3].off = F.lay.b, P[3].size = fm_slot_size(&F.lay, 1), np = 4;
	} else {
		np = kernel_slots(P, np, 4);
	}
	for (u32 i = 0; i < np; i++) {
		if (i) sb_putc(sb, ',');
		sb_puts(sb, "{\"name\":");
		omng_json_str(sb, P[i].name);
		sb_printf(sb, ",\"offset\":%u,\"size\":%u,\"mtd\":", P[i].off, P[i].size);
		int mi = P[i].mtd;
		for (u32 k = 0; P[i].mtd < 0 && k < F.nm; k++)
			if (F.m[k].offset == (s64)P[i].off && F.m[k].size == P[i].size &&
			    (i < 2 || str_eq(F.m[k].name, "linux") || str_eq(F.m[k].name, P[i].name))) mi = (int)F.m[k].idx;
		ival(sb, mi);
		if (i >= 2) {
			s32 s = P[i].off == FM_SLOT0_OFF ? 0 : 1;
			sb_puts(sb, ",\"from_kernel\":");
			omng_json_bool(sb, from_kernel);
			sb_puts(sb, ",\"running\":");
			omng_json_bool(sb, F.running == s);
			sb_puts(sb, ",\"valid\":");
			ival(sb, F.valid[s]);
			sb_puts(sb, ",\"committed\":");
			omng_json_bool(sb, F.committed == s);
			sb_puts(sb, ",\"retired\":");
			omng_json_bool(sb, F.flash_bad[s]);
			sb_puts(sb, ",\"image_span\":");
			if (F.running == s && F.span) sb_putu(sb, F.span);
			else sb_puts(sb, "null");
		}
		sb_putc(sb, '}');
	}
	if (F.lay.kind == FM_L_SINGLE) sb_puts(sb, ",{\"name\":\"image1\",\"alias_of\":\"image0\"}");
	sb_puts(sb, "],\"fit\":{\"image_span\":");
	if (F.span) sb_putu(sb, F.span);
	else sb_puts(sb, "null");
	u32 lo, hi;
	fm_boundary_range(F.span, &lo, &hi);
	sb_printf(sb, ",\"overlay_min_blocks\":%u,\"boundary_min\":", FM_OVERLAY_MIN_BLOCKS);
	if (hi) sb_putu(sb, lo);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"boundary_max\":");
	if (hi) sb_putu(sb, hi);
	else sb_puts(sb, "null");
	sb_printf(sb, ",\"factory_boundary\":%u,\"settings_max\":%u}", FM_FACTORY_B, FM_ARCHIVE_MAX);
	/* what each job would refuse NOW (the page greys a button with its text) */
	s32 t;
	u8 op;
	sb_puts(sb, ",\"refused\":{\"copy\":");
	omng_fr_json(sb, fm_copy_decide(&F, 1, &t), true);               /* 1: the settings' size is known only when the job makes them */
	sb_puts(sb, ",\"single\":");
	omng_fr_json(sb, fm_layout_decide(&F, true, 0, 1, &op), true);
	sb_puts(sb, ",\"factory\":");
	omng_fr_json(sb, fm_layout_decide(&F, false, FM_FACTORY_B, 1, &op), true);
	sb_puts(sb, ",\"boundary\":");
	omng_fr_json(sb, fm_refusals_layout(&F), true);
	sb_puts(sb, "}}");
}

static void job_json(strbuf *sb)
{
	sb_puts(sb, "{\"verb\":");
	omng_json_str(sb, J.verb ? J.verb : "show");
	sb_puts(sb, ",\"mode\":");
	omng_json_str(sb, J.mode ? J.mode : "plan");
	sb_puts(sb, ",\"state\":");
	omng_json_str(sb, JSTATE[J.state]);
	sb_puts(sb, ",\"op\":");
	if (J.op) omng_json_str(sb, J.op);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"phase\":");
	if (J.phase) omng_json_str(sb, J.phase);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"refused\":");
	omng_fr_json(sb, J.refuse, true);
	sb_puts(sb, ",\"target\":");
	ival(sb, J.target);
	sb_puts(sb, ",\"boundary\":");
	if (J.boundary) sb_putu(sb, J.boundary);
	else sb_puts(sb, "null");
	sb_printf(sb, ",\"progress\":{\"done\":%u,\"total\":%u},\"settings\":{\"included\":", J.done, J.total);
	omng_json_bool(sb, J.settings);
	sb_printf(sb, ",\"bytes\":%u,\"blocks\":%u}", J.settings_len, J.settings_blocks);
	sb_puts(sb, ",\"env\":{\"invalidated\":");
	omng_json_bool(sb, J.invalidated);
	sb_puts(sb, ",\"layout_written\":");
	omng_json_bool(sb, J.env_layout);
	sb_puts(sb, ",\"marker\":");
	omng_json_bool(sb, J.marker_set);
	sb_puts(sb, ",\"validated\":");
	omng_json_bool(sb, J.validated);
	sb_puts(sb, "},\"verify\":{\"source_sha256\":");
	if (J.sha_src[0]) omng_json_str(sb, J.sha_src);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"target_sha256\":");
	if (J.sha_dst[0]) omng_json_str(sb, J.sha_dst);
	else sb_puts(sb, "null");
	sb_puts(sb, "},\"error\":");
	if (J.err[0]) omng_json_str(sb, J.err);
	else sb_puts(sb, "null");
	sb_printf(sb, ",\"elapsed_ms\":%llu}", (unsigned long long)(J.t0 ? mono_ms() - J.t0 : 0));
}

static void render(strbuf *sb, bool with_map)
{
	sb_init(sb, out, sizeof out);
	omng_env_open(sb, "flash_map", "omci-utils-ng flash_map " FM_VERSION, getpid());
	sb_puts(sb, ",\"flash_map\":{\"map\":");
	if (with_map) map_json(sb);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"job\":");
	job_json(sb);
	sb_putc(sb, '}');
	omng_env_close(sb, 0, (u32)(mono_ms() / 1000u));
}

static void status_write(void)
{
	strbuf sb;
	render(&sb, false);
	if (!sb_ok(&sb)) return;
	mkdir(FM_ROOT "/var/run", 0755);
	mkdir(FM_ROOT "/var/run/omci-ng", 0755);
	io_replace_file(FM_ROOT FM_STATUS_PATH, sb.buf, sb.len, 0644);
}

static void text_out(void)
{
	char b[512];
	int n = snprintf(b, sizeof b, "flash_map %s %s: %s%s%s\n", J.verb ? J.verb : "show", J.mode ? J.mode : "", JSTATE[J.state],
			 J.err[0] ? " — " : "", J.err);
	io_write_all(1, b, (size_t)n);
	for (u32 bit = 1; bit; bit <<= 1)
		if (J.refuse & bit) {
			n = snprintf(b, sizeof b, "  refused: %s\n", omng_fr_text(bit));
			io_write_all(1, b, (size_t)n);
		}
}

static int emit(bool with_map)
{
	if (!g_json) {
		text_out();
		return 0;
	}
	strbuf sb;
	render(&sb, with_map);
	if (!sb_ok(&sb) || io_write_all(1, sb.buf, sb.len) != (long)sb.len) return -1;
	return 0;
}

static void progress(const char *phase, u32 done, u32 total)
{
	static u32 calls;
	bool ph = J.phase != phase;
	J.phase = phase;
	J.done = done;
	J.total = total;
	if (ph || ++calls % 8 == 0 || done == total) status_write();
}

/* ============================================================================================== the settings archive */
/* `sysupgrade -b FILE` (OpenWrt's own configuration backup: what sysupgrade's keep-settings carries) into g_arch */
static int make_archive(u32 *len, struct stat *st)
{
	char dir[96], file[128];
	snprintf(dir, sizeof dir, FM_ROOT FM_WORK_DIR);
	mkdir(FM_ROOT "/tmp", 0755);
	mkdir(FM_ROOT "/tmp/omci-ng", 0755);
	mkdir(dir, 0700);
	snprintf(file, sizeof file, "%s/sysupgrade.tgz", dir);
	unlink(file);
	const char *argv[] = { FM_ROOT "/sbin/sysupgrade", "-b", file, NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int p = proc_spawn(argv, NULL, &io, NULL);
	if (p < 0) return p;
	int status = proc_wait(p, 120000);
	if (status == -ETIMEDOUT) { unlink(file); return -ETIMEDOUT; }
	if (status < 0) return -ECHILD;
	int fd = open(file, O_RDONLY | O_CLOEXEC);
	int r = -EIO;
	if (WIFEXITED(status) && WEXITSTATUS(status) == 0 && fd >= 0 && !fstat(fd, st) && st->st_size > 0 &&
	    st->st_size <= (off_t)FM_ARCHIVE_MAX && io_read_full(fd, g_arch, (size_t)st->st_size) == (long)st->st_size) {
		*len = (u32)st->st_size;
		r = 0;
	} else if (fd >= 0 && st->st_size > (off_t)FM_ARCHIVE_MAX) {
		r = -EFBIG;
	}
	if (fd >= 0) close(fd);
	unlink(file);
	rmdir(dir);
	return r;
}

/* the JFFS2 image of the archive (or, without settings, one end-marker block) into g_jimg; its length */
static u32 jffs2_image(bool with, u32 len, const struct stat *st, u32 mtime)
{
	if (!with) {
		memset(g_jimg, 0xff, FM_BLOCK);
		g_jimg[0] = 0xde, g_jimg[1] = 0xad, g_jimg[2] = 0xc0, g_jimg[3] = 0xde;
		return FM_BLOCK;
	}
	struct fm_file f = { g_arch, len, st ? (u32)st->st_mode : 0100644u, st ? (u32)st->st_mtime : mtime,
			     st ? (u32)st->st_ctime : mtime, st ? (u32)st->st_atime : mtime };
	return fm_jffs2_build(&f, g_jimg, sizeof g_jimg);
}

/* ============================================================================================== copy */
static void hex(const u8 *d, char *o)
{
	for (u32 i = 0; i < SHA256_LEN; i++) snprintf(o + 2 * i, 3, "%02x", d[i]);
}

static int sha_range(u32 abs, u32 len, char outhex[65])
{
	struct sha256 c;
	sha256_init(&c);
	for (u32 o = 0; o < len; o += FM_BLOCK) {
		u32 n = len - o < FM_BLOCK ? len - o : FM_BLOCK;
		int r = fl_read(abs + o, blk_a, n);
		if (r) return r;
		sha256_update(&c, blk_a, n);
	}
	u8 d[SHA256_LEN];
	sha256_final(&c, d);
	hex(d, outhex);
	return 0;
}

static long slot_rd(void *ctx, u32 off, void *buf, u32 n)
{
	u32 base = (u32)(uintptr_t)ctx;
	return fl_read(base + off, buf, n) ? -1 : (long)n;
}

static int copy_engine(u32 jlen)
{
	s32 t = J.target, s = F.running;
	u32 src = fm_slot_off(&F.lay, s), dst = fm_slot_off(&F.lay, t), tsize = fm_slot_size(&F.lay, t), span = F.span;
	char v[2] = { '0', 0 };
	const char *vn = t ? "image1_is_valid" : "image0_is_valid";
	/* 1. the slot is not bootable before anything is erased */
	progress("invalidate", 0, 1);
	if (F.valid[t] != 0 && env_one(vn, "0")) return -1;
	J.invalidated = true;
	/* 2. erase the whole slot, each block proven blank */
	for (u32 o = 0; o < tsize; o += FM_BLOCK) {
		if (g_stop) return -EINTR;
		progress("erase", o / FM_BLOCK, tsize / FM_BLOCK);
		if (erase_blank(dst + o)) { set_err("erasing block %u of image%d failed", o / FM_BLOCK, (int)t); return -1; }
	}
	/* 3. the firmware: block by block, each read back */
	for (u32 o = 0; o < span; o += FM_BLOCK) {
		if (g_stop) return -EINTR;
		progress("copy", o / FM_BLOCK, span / FM_BLOCK);
		if (fl_read(src + o, blk_a, FM_BLOCK)) { set_err("reading block %u of the running slot failed", o / FM_BLOCK); return -1; }
		if (program_check(dst + o, blk_a, FM_BLOCK)) { set_err("writing block %u of image%d failed", o / FM_BLOCK, (int)t); return -1; }
	}
	/* 4. the settings (sysupgrade's keep-settings JFFS2) and the end marker */
	for (u32 o = 0; o < jlen; o += FM_BLOCK) {
		progress("settings", o / FM_BLOCK, jlen / FM_BLOCK);
		if (program_check(dst + span + o, g_jimg + o, FM_BLOCK)) { set_err("writing the settings into image%d failed", (int)t); return -1; }
	}
	/* 5. verify: both spans read again and hashed; the slot checker accepts the copy */
	progress("verify", 0, 1);
	if (sha_range(src, span, J.sha_src) || sha_range(dst, span, J.sha_dst)) { set_err("the verification could not read the flash"); return -1; }
	if (!str_eq(J.sha_src, J.sha_dst)) { set_err("the copy in image%d differs from the running firmware", (int)t); return -1; }
	struct cu_slotfact sf;
	cu_slot_check(slot_rd, (void *)(uintptr_t)dst, tsize, &sf);
	if (!sf.ok) { set_err("image%d does not hold a bootable firmware after the copy (%s)", (int)t, sf.reason); return -1; }
	/* 6. bootable again */
	progress("validate", 0, 1);
	v[0] = '1';
	const char *n1[1] = { vn }, *v1[1] = { v };
	if (env_write(n1, v1, 1, true, t, true)) return -1;
	J.validated = true;
	progress("done", 1, 1);
	return 0;
}

static void on_sig(int s) { (void)s; g_stop = 1; }

static bool detach(void)
{
	pid_t pid = fork();
	if (pid < 0) return false;
	if (pid > 0) {
		close(g_lockfd);
		close(g_ftfd);
		emit(false);
		_exit(0);
	}
	setsid();
	int nul = open("/dev/null", O_RDWR | O_CLOEXEC);
	if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
	return true;
}

static int cmd_copy(bool run, bool settings, bool bg)
{
	J.verb = "copy", J.mode = run ? "run" : "plan", J.settings = settings;
	J.t0 = mono_ms();
	gather();
	u32 alen = 0;
	struct stat st;
	memset(&st, 0, sizeof st);
	J.refuse = fm_copy_decide(&F, settings ? 1 : 0, &J.target);      /* the plan: the smallest settings archive */
	if (!run) {
		J.state = J.refuse ? J_REFUSED : J_IDLE;
		if (emit(true)) return 2;
		return J.refuse ? 3 : 0;
	}
	if (!J.refuse && !take_locks()) J.refuse |= OMNG_FR_BUSY;
	u32 jlen = 0;
	if (!J.refuse) {
		if (settings && make_archive(&alen, &st)) J.refuse |= OMNG_FR_ARCHIVE;
		jlen = J.refuse ? 0 : jffs2_image(settings, alen, &st, 0);
		if (!J.refuse && !jlen) J.refuse |= OMNG_FR_ARCHIVE;
		J.settings_len = alen;
		J.settings_blocks = jlen ? jlen / FM_BLOCK - 1 : 0;
		J.refuse |= fm_copy_decide(&F, alen, &J.target);
	}
	if (J.refuse) {
		J.state = J_REFUSED;
		emit(false);
		say(LOG_NOTICE, "copy of the running firmware refused");
		return 3;
	}
	J.state = J_RUNNING;
	status_write();
	say(LOG_NOTICE, "copying the running firmware (image%d) to image%d%s", (int)F.running, (int)J.target,
	    settings ? " with its settings" : "");
	if (bg && !detach()) return 2;
	signal(SIGTERM, on_sig);
	signal(SIGINT, on_sig);
	signal(SIGHUP, bg ? SIG_IGN : on_sig);
	int r = copy_engine(jlen);
	J.state = r == 0 ? J_DONE : r == -EINTR ? J_INTERRUPTED : J_FAILED;
	if (r == -EINTR) set_err("interrupted; image%d is marked not bootable", (int)J.target);
	status_write();
	if (r == 0) say(LOG_NOTICE, "image%d now holds a copy of the running firmware and is marked bootable", (int)J.target);
	else say(LOG_ERR, "copy to image%d did not finish: %s", (int)J.target, J.err);
	if (!bg) emit(false);
	return r == 0 ? 0 : (r == -EINTR || J.invalidated) ? 2 : 1;
}

/* ============================================================================================== layout */
static int layout_vars(bool single, u32 b, const char **names, const char **values, char *buf, u32 cap)
{
	struct omng_uenv x = { .mem = NULL };
	int r = env_open(&x, false);
	if (r) { omng_uenv_release(&x); return -1; }
	int n = fm_layout_compose(uget, &x, single, b, names, values, buf, cap);
	omng_uenv_release(&x);
	return n;
}

static int write_file_sync(const char *path, const u8 *d, u32 n)
{
	char dir[128];
	strlcpy(dir, path, sizeof dir);
	char *sl = strrchr(dir, '/');
	if (sl) { *sl = 0; mkdir(dir, 0700); }
	char tmp[160];
	snprintf(tmp, sizeof tmp, "%s.tmp", path);
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (fd < 0) return -errno;
	long w = io_write_all(fd, d, n);
	int r = (w == (long)n && !fsync(fd)) ? 0 : -EIO;
	close(fd);
	if (!r && rename(tmp, path)) r = -errno;
	if (r) unlink(tmp);
	sync();
	return r;
}

/* the shrink's settings file and its directory out of the (mounted) overlay */
static void layout_file_remove(void)
{
	unlink(FM_ROOT FM_LAYOUT_FILE);
	char dir[128];
	strlcpy(dir, FM_ROOT FM_LAYOUT_FILE, sizeof dir);
	char *sl = strrchr(dir, '/');
	if (sl) { *sl = 0; rmdir(dir); }
}

static int layout_engine(u8 op, bool single, u32 b, u32 alen)
{
	static char buf[512];
	const char *names[8], *values[8];
	if (op == FM_OP_SHRINK) {
		/* the settings go into the overlay as a file; preinit carries them to the new overlay (fm.h) */
		progress("settings", 0, 1);
		if (write_file_sync(FM_ROOT FM_LAYOUT_FILE, g_arch, alen)) {
			layout_file_remove();
			set_err("the settings backup could not be kept");
			return -1;
		}
		static char mk[96];
		fm_marker_compose(b, 1, alen, crc32_ieee(0, g_arch, alen), mk, sizeof mk);
		names[0] = "image1_is_valid", values[0] = "0", names[1] = FM_MARKER, values[1] = mk;
		progress("marker", 0, 1);
		if (env_write(names, values, 2, false, -1, false)) {
			layout_file_remove();
			return -1;
		}
		J.invalidated = J.marker_set = true;
		progress("done", 1, 1);
		return 0;
	}
	/* grow / single: 1. image1 not bootable; 2. the region image0 takes over erased; 3. the layout in ONE transaction */
	progress("invalidate", 0, 1);
	if (F.valid[1] != 0 && env_one("image1_is_valid", "0")) return -1;
	J.invalidated = true;
	u32 end = single ? FM_FLASH_SIZE : b, from = F.lay.b;
	for (u32 o = from; o < end; o += FM_BLOCK) {
		if (g_stop) return -EINTR;
		progress("erase", (o - from) / FM_BLOCK, (end - from) / FM_BLOCK);
		if (erase_blank(o)) { set_err("erasing the block at 0x%x failed", o); return -1; }
	}
	int n = layout_vars(single, b, names, values, buf, sizeof buf);
	if (n < 0) { set_err("the boot loader settings cannot be read"); return -1; }
	if (single) {
		names[n] = "image1_is_valid", values[n++] = F.valid[0] == 1 ? "1" : "0";
		names[n] = "committed_image", values[n++] = "0";
	}
	progress("layout", 0, 1);
	if (env_write(names, values, (u32)n, true, single ? 1 : -1, single)) return -1;
	J.env_layout = true;
	progress("done", 1, 1);
	return 0;
}

static int cmd_layout(bool run, bool single, u32 b, bool bg)
{
	J.verb = "layout", J.mode = run ? "run" : "plan";
	J.boundary = single ? FM_FLASH_SIZE : b;
	J.t0 = mono_ms();
	J.target = -1;
	gather();
	u8 op;
	J.refuse = fm_layout_decide(&F, single, b, 1, &op);                /* the plan: the smallest settings archive */
	J.op = fm_op_name(op);
	J.settings = op == FM_OP_SHRINK;
	if (!run) {
		J.state = J.refuse ? J_REFUSED : J_IDLE;
		if (emit(true)) return 2;
		return J.refuse ? 3 : 0;
	}
	if (!J.refuse && !take_locks()) J.refuse |= OMNG_FR_BUSY;
	u32 alen = 0;
	struct stat st;
	if (!J.refuse && op == FM_OP_SHRINK && make_archive(&alen, &st)) J.refuse |= OMNG_FR_ARCHIVE;
	J.settings_len = alen;
	if (!J.refuse && op == FM_OP_SHRINK) {
		J.settings_blocks = fm_jffs2_len(alen) / FM_BLOCK - 1;
		J.refuse |= fm_layout_decide(&F, single, b, alen, &op);
	}
	if (J.refuse) {
		J.state = J_REFUSED;
		emit(false);
		say(LOG_NOTICE, "flash layout change refused");
		return 3;
	}
	J.state = J_RUNNING;
	status_write();
	say(LOG_NOTICE, "flash layout change (%s, image1 at 0x%x) started", J.op, J.boundary);
	if (bg && !detach()) return 2;
	signal(SIGTERM, on_sig);
	signal(SIGINT, on_sig);
	signal(SIGHUP, bg ? SIG_IGN : on_sig);
	int r = layout_engine(op, single, b, alen);
	J.state = r == 0 ? J_RESTART : r == -EINTR ? J_INTERRUPTED : J_FAILED;
	status_write();
	if (r == 0)
		say(LOG_NOTICE, "flash layout change (%s) written; it takes effect at the next start%s", J.op,
		    op == FM_OP_SHRINK ? " (the settings are carried over then)" : "");
	else say(LOG_ERR, "flash layout change (%s) did not finish: %s", J.op, J.err);
	if (!bg) emit(false);
	return r == 0 ? 0 : (r == -EINTR || J.invalidated) ? 2 : 1;
}

/* ============================================================================================== preinit (the shrink's second half) */
/* the stash for (len, crc): every block start in [b, end of flash) whose header names this archive; its pieces into g_arch. 0 found
 * whole and its CRC right, -1 otherwise */
static int stash_find(u32 b, u32 len, u32 crc)
{
	u32 count = fm_stash_count(len), have = 0;
	for (u32 o = b; o < FM_FLASH_SIZE; o += FM_BLOCK) {
		u8 hb[FM_STASH_HDR];
		struct fm_stash_hdr h;
		if (fl_read(o, hb, sizeof hb) || fm_stash_parse(hb, &h) || h.len != len || h.crc != crc || h.b != b || h.count != count)
			continue;
		u32 at = h.idx * FM_STASH_CHUNK, n = len - at < FM_STASH_CHUNK ? len - at : FM_STASH_CHUNK;
		if (fl_read(o + FM_STASH_HDR, g_arch + at, n)) continue;
		have |= 1u << h.idx;
	}
	if (have != (1u << count) - 1 || crc32_ieee(0, g_arch, len) != crc) return -1;
	return 0;
}

/* blocks for the stash in [b, end) — from the end — each either in the old image1 (not bootable, its content is lost anyway) or
 * clean in the old overlay's JFFS2 (erased, or only a cleanmarker): writing there costs the old layout nothing */
static int stash_place(u32 b, u32 old_b, u32 count, u32 *at)
{
	u32 k = 0;
	for (u32 o = FM_FLASH_SIZE - FM_BLOCK; o >= b && k < count; o -= FM_BLOCK) {
		bool ok = (F.lay.kind == FM_L_TWO && o >= old_b) || (!fl_read(o, blk_a, FM_BLOCK) && fm_block_clean(blk_a, FM_BLOCK));
		if (ok) at[k++] = o;
	}
	return k == count ? 0 : -1;
}

static int stash_write(const u32 *at, u32 len, u32 crc, u32 b)
{
	u32 count = fm_stash_count(len);
	for (u32 k = 0; k < count; k++) {
		struct fm_stash_hdr h = { k, count, len, crc, b };
		u32 n = len - k * FM_STASH_CHUNK < FM_STASH_CHUNK ? len - k * FM_STASH_CHUNK : FM_STASH_CHUNK;
		memset(g_jimg, 0xff, FM_BLOCK);
		fm_stash_header(g_jimg, &h);
		memcpy(g_jimg + FM_STASH_HDR, g_arch + k * FM_STASH_CHUNK, n);
		if (erase_blank(at[k]) || program_check(at[k], g_jimg, FM_BLOCK)) return -1;
	}
	return 0;
}

/* the archive from the old overlay (its JFFS2 mounted read-only; the sandbox: the tree) */
static int archive_from_overlay(u32 len, u32 crc)
{
	char p[160];
	long n;
#ifdef FM_SANDBOX
	snprintf(p, sizeof p, "." FM_LAYOUT_FILE);
	n = io_read_file(p, (char *)g_arch, sizeof g_arch);
#else
	int rd = mtd_row_find(F.m, F.nm, "rootfs_data");
	if (rd < 0) return -1;
	char dev[32];
	snprintf(dev, sizeof dev, "/dev/mtdblock%u", F.m[rd].idx);
	mkdir(FM_RO_DIR, 0700);
	if (mount(dev, FM_RO_DIR, "jffs2", MS_RDONLY, NULL)) return -1;
	snprintf(p, sizeof p, FM_RO_DIR "/upper" FM_LAYOUT_FILE);
	n = io_read_file(p, (char *)g_arch, sizeof g_arch);
	umount(FM_RO_DIR);
	rmdir(FM_RO_DIR);
#endif
	if (n != (long)len || crc32_ieee(0, g_arch, len) != crc) return -1;
	return 0;
}

static void overlay_file_remove(void)
{
#ifdef FM_SANDBOX
	layout_file_remove();
#else
	int rd = mtd_row_find(F.m, F.nm, "rootfs_data");
	u8 m4[4];
	if (rd < 0 || F.m[rd].offset < 0 || fl_read((u32)F.m[rd].offset, m4, sizeof m4) ||
	    (m4[0] == 0xde && m4[1] == 0xad && m4[2] == 0xc0 && m4[3] == 0xde))
		return;
	char dev[32];
	snprintf(dev, sizeof dev, "/dev/mtdblock%u", F.m[rd].idx);
	mkdir(FM_RO_DIR, 0700);
	if (!mount(dev, FM_RO_DIR, "jffs2", 0, NULL)) {
		unlink(FM_RO_DIR "/upper" FM_LAYOUT_FILE);
		rmdir(FM_RO_DIR "/upper/.pp_layout");
		umount(FM_RO_DIR);
	}
	rmdir(FM_RO_DIR);
#endif
}

/* start 1 gives the change up: the old layout stays as it is, with its settings; the file and then the marker go (a power loss
 * between them: the next start finds no settings file and withdraws again) */
static void withdraw(const char *why)
{
	say(LOG_ERR, "%s; the flash layout change is withdrawn, the module keeps its layout and its settings", why);
	overlay_file_remove();
	if (env_one(FM_MARKER, "")) say(LOG_ERR, "the flash layout marker could not be removed (%s)", J.err);
}

static void phase2_give_up(u32 re, const char *why)
{
	jffs2_image(false, 0, NULL, 0);
	bool eof = !erase_blank(re) && !program_check(re, g_jimg, FM_BLOCK);
	say(LOG_ERR, "%s; the flash layout change is finished without the settings: this start begins with default settings%s", why,
	    eof ? "" : " (the settings partition could not be cleared)");
	if (env_one(FM_MARKER, "")) say(LOG_ERR, "the flash layout marker could not be removed (%s)", J.err);
}

static void preinit_reboot(void)
{
	say(LOG_NOTICE, "restarting into the new flash layout");
#ifdef FM_SANDBOX
	int fd = open("rebooted", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) close(fd);
	_exit(0);
#else
	sync();
	reboot(RB_AUTOBOOT);
	_exit(0);
#endif
}

static int cmd_preinit(void)
{
	g_preinit = true;
	omng_unitsnap_path = NULL;
	J.verb = "preinit", J.mode = "run";
	J.target = -1;
	gather_env();
	if (!F.env_read || !F.marker) return 0;                 /* the every-start case: one read of the env, nothing to do */
	gather_rest();
	u32 b, phase, len, crc;
	if (fm_marker_parse(F.marker_v, &b, &phase, &len, &crc)) {
		say(LOG_ERR, "the flash layout marker '%s' is not one this tool wrote; it is removed, nothing else changed", F.marker_v);
		env_one(FM_MARKER, "");
		return 0;
	}
	J.boundary = b, J.op = "shrink", J.settings_len = len;
	if (F.running != 0) {
		say(LOG_ERR, "a flash layout change waits, but this start is not from image0; nothing done");
		return 0;
	}
	if (phase == 1) {
		/* the kernel still has the old table: the env's layout and the table must agree, and image0 must be larger */
		if (fm_refusals_common(&F) & (OMNG_FR_TABLE | OMNG_FR_LAYOUT) || b >= F.lay.b) {
			withdraw("the flash layout change cannot start (the partition table is not the expected one)");
			return 0;
		}
		if (F.span && (F.span > b - FM_SLOT0_OFF || !fm_overlay_fits(len, b - FM_SLOT0_OFF - F.span))) {
			withdraw("the settings are too big for the smaller settings partition of the new layout");
			return 0;
		}
		if (stash_find(b, len, crc)) {
			if (archive_from_overlay(len, crc)) {
				withdraw("the settings backup for the flash layout change was not found");
				return 0;
			}
			u32 at[FM_STASH_BLOCKS];
			if (stash_place(b, F.lay.b, fm_stash_count(len), at) || stash_write(at, len, crc, b)) {
				withdraw("there is no room to keep the settings during the flash layout change");
				return 0;
			}
		}
		/* the new layout + the marker's phase 2 in ONE transaction */
		static char buf[512], mk[96], why[224];
		const char *names[8], *values[8];
		int n = layout_vars(false, b, names, values, buf, sizeof buf);
		if (n < 0) {
			withdraw("the boot loader settings cannot be read");
			return 0;
		}
		fm_marker_compose(b, 2, len, crc, mk, sizeof mk);
		names[n] = "image1_is_valid", values[n++] = "0";
		names[n] = FM_MARKER, values[n++] = mk;
		if (env_write(names, values, (u32)n, true, -1, false)) {
			/* no retry: a start that repeats this fails the same way (a validator finding, a write that does not read back) */
			snprintf(why, sizeof why, "the new flash layout could not be written (%s)", J.err);
			withdraw(why);
			return 0;
		}
		preinit_reboot();
		return 0;
	}
	/* phase 2: this start must run the new table */
	if (F.lay.kind != FM_L_TWO || F.lay.b != b || (fm_refusals_common(&F) & OMNG_FR_TABLE)) {
		say(LOG_ERR, "the new flash layout is written but this start does not use it; nothing done");
		return 0;
	}
	int rd = mtd_row_find(F.m, F.nm, "rootfs_data");
	if (rd < 0 || F.m[rd].offset < 0 || (u64)F.m[rd].offset + F.m[rd].size != b) {
		say(LOG_ERR, "the settings partition is not where the new layout puts it; nothing done");
		return 0;
	}
	u32 re = (u32)F.m[rd].offset;
	bool have = stash_find(b, len, crc) == 0;
	if (!have) say(LOG_ERR, "the settings kept for the flash layout change are gone; this start begins with default settings");
	else if (!fm_overlay_fits(len, b - re)) {
		say(LOG_ERR, "the settings kept for the flash layout change do not fit the new settings partition; this start begins "
			     "with default settings");
		have = false;
	}
	u32 mtime = (u32)time(NULL);
	u32 jlen = jffs2_image(have, len, NULL, mtime);
	if (!jlen) jlen = jffs2_image(false, 0, NULL, 0);
	for (u32 o = re; o < b; o += FM_BLOCK)
		if (erase_blank(o)) {
			phase2_give_up(re, "erasing the settings partition failed");
			return 0;
		}
	for (u32 o = 0; o < jlen && re + o < b; o += FM_BLOCK)
		if (program_check(re + o, g_jimg + o, FM_BLOCK)) {
			phase2_give_up(re, "writing the settings failed");
			return 0;
		}
	if (env_one(FM_MARKER, "")) {
		say(LOG_ERR, "the flash layout marker could not be removed (%s); the next start restores the settings again", J.err);
		return 0;
	}
	say(LOG_NOTICE, "flash layout changed: image0 %u KiB, image1 %u KiB; the settings are restored now",
	    (b - FM_SLOT0_OFF) / 1024u, (FM_FLASH_SIZE - b) / 1024u);
	return 0;
}

/* ============================================================================================== backup */
#define FM_BACKUP_MAX 8u
static char g_bfile[FM_BACKUP_MAX][40];
static u32 backup_parts(struct bpart *p)
{
	u32 n = 0;
	if (fm_one_slot(&F)) {
		u32 idx[FM_MTD_MAX], nt = fm_top_rows(&F, idx, FM_MTD_MAX);
		for (int pass = 0; pass < 2; pass++)
			for (u32 i = 0; i < nt && n < FM_BACKUP_MAX; i++) {
				const struct mtd_row *r = &F.m[idx[i]];
				if (str_eq(r->name, "uboot_env") != !pass) continue;
				snprintf(g_bfile[n], sizeof g_bfile[n], "%s.bin", r->name);
				p[n] = (struct bpart){ r->name, g_bfile[n], (u32)r->offset, r->size, (s32)r->idx };
				n++;
			}
		return n;
	}
	p[n++] = (struct bpart){ "uboot_env", "uboot_env.bin", FM_ENV_OFF, FM_ENV_SIZE, -1 };
	p[n++] = (struct bpart){ "uboot", "uboot.bin", 0, FM_UBOOT_SIZE, -1 };
	if (F.lay.kind != FM_L_UNSUPPORTED) {
		p[n++] = (struct bpart){ "image0", "image0.bin", FM_SLOT0_OFF, fm_slot_size(&F.lay, 0), -1 };
		if (F.lay.kind == FM_L_TWO) p[n++] = (struct bpart){ "image1", "image1.bin", F.lay.b, fm_slot_size(&F.lay, 1), -1 };
		return n;
	}
	return kernel_slots(p, n, 4);                               /* a layout this tool does not know */
}

/* the part holds the running firmware: its image span is hashed apart (the manifest's image_sha256) */
static bool part_live(const struct bpart *p)
{
	if (fm_one_slot(&F)) return F.root_flash && str_eq(p->name, "linux");
	return F.running >= 0 && F.lay.kind && p->off == fm_slot_off(&F.lay, F.running);
}

static int put(const void *d, u32 n)
{
	return io_write_all(1, d, n) == (long)n ? 0 : -EIO;
}

static int cmd_backup(const char *part, bool raw, bool plan, bool sums)
{
	J.verb = "backup", J.mode = plan ? "plan" : "run";
	gather();
	struct bpart P[FM_BACKUP_MAX];
	u32 np = backup_parts(P), sel = 0;
	bool all = str_eq(part, "all");
	for (u32 i = 0; i < np; i++)
		if (all || str_eq(part, P[i].name)) sel |= 1u << i;
	if (!sel || (raw && (all || __builtin_popcount(sel) != 1))) {
		char names[200] = "";
		for (u32 i = 0, k = 0; i < np; i++, k += strlen(names + k))
			snprintf(names + k, sizeof names - k, "%s%s", i + 1 == np ? " or " : ", ", P[i].name);
		dprintf(2, "flash_map: backup --part is all%s (one part with --raw), not '%s'\n", names, part);
		return 2;
	}
	if (!F.mtd_read) {
		dprintf(2, "flash_map: the partition table cannot be read\n");
		return 2;
	}
	u8 dig[FM_BACKUP_MAX][SHA256_LEN], pre[SHA256_LEN];
	bool have_pre = false;
	u32 now = (u32)time(NULL);
	if (plan) {
		strbuf sb;
		sb_init(&sb, out, sizeof out);
		omng_env_open(&sb, "flash_map", "omci-utils-ng flash_map " FM_VERSION, getpid());
		sb_puts(&sb, ",\"flash_map\":{\"backup\":{\"parts\":[");
		u64 total = 0;
		bool first = true;
		for (u32 i = 0; i < np; i++) {
			if (!(sel & (1u << i))) continue;
			if (!first) sb_putc(&sb, ',');
			first = false;
			sb_puts(&sb, "{\"name\":");
			omng_json_str(&sb, P[i].name);
			sb_puts(&sb, ",\"file\":");
			omng_json_str(&sb, P[i].file);
			sb_printf(&sb, ",\"offset\":%u,\"size\":%u,\"live\":", P[i].off, P[i].size);
			omng_json_bool(&sb, part_live(&P[i]));
			sb_putc(&sb, '}');
			total += P[i].size;
		}
		u32 members = (u32)__builtin_popcount(sel);
		sb_printf(&sb, "],\"tar_bytes\":%llu,\"layout\":", (unsigned long long)(total + 512ull * (members + 2) + 2048ull + 1024ull +
										 (members * 100ull + 1023ull) / 512 * 512));
		omng_json_str(&sb, fm_one_slot(&F) ? "one_slot" : F.env_read ? fm_kind_name(F.lay.kind) : "unknown");
		sb_puts(&sb, ",\"command\":\"/usr/sbin/omng flash_map backup\"}}");
		omng_env_close(&sb, 0, now);
		return io_write_all(1, sb.buf, sb.len) == (long)sb.len ? 0 : 2;
	}
	u32 span_pre = ((F.running >= 0 || fm_one_slot(&F)) && F.span) ? F.span : 0;
	static char sumtxt[1024];
	strbuf ss;
	sb_init(&ss, sumtxt, sizeof sumtxt);
	for (u32 i = 0; i < np; i++) {
		if (!(sel & (1u << i))) continue;
		if (!raw && !sums) {
			u8 h[512];
			fm_tar_header(h, P[i].file, P[i].size, now);
			if (put(h, 512)) return 2;
		}
		struct sha256 c, cp;
		sha256_init(&c);
		bool live = part_live(&P[i]) && span_pre;
		if (live) sha256_init(&cp);
		for (u32 o = 0; o < P[i].size; o += FM_BLOCK) {
			u32 n = P[i].size - o < FM_BLOCK ? P[i].size - o : FM_BLOCK;
			if (fl_read(P[i].off + o, blk_a, n)) {
				dprintf(2, "flash_map: reading %s failed at 0x%x\n", P[i].name, P[i].off + o);
				return 2;
			}
			sha256_update(&c, blk_a, n);
			if (live && o < span_pre) sha256_update(&cp, blk_a, n);
			if (!sums && put(blk_a, n)) return 2;
		}
		sha256_final(&c, dig[i]);
		if (live) { sha256_final(&cp, pre); have_pre = true; }
		char hx[65];
		hex(dig[i], hx);
		sb_printf(&ss, "%s  %s\n", hx, P[i].file);
	}
	if (raw) return 0;
	if (sums) {
		strbuf sb;
		sb_init(&sb, out, sizeof out);
		omng_env_open(&sb, "flash_map", "omci-utils-ng flash_map " FM_VERSION, getpid());
		sb_puts(&sb, ",\"flash_map\":{\"sums\":[");
		bool first = true;
		for (u32 i = 0; i < np; i++) {
			if (!(sel & (1u << i))) continue;
			char hx[65];
			hex(dig[i], hx);
			if (!first) sb_putc(&sb, ',');
			first = false;
			sb_puts(&sb, "{\"name\":");
			omng_json_str(&sb, P[i].name);
			sb_printf(&sb, ",\"size\":%u,\"sha256\":\"%s\"}", P[i].size, hx);
		}
		sb_puts(&sb, "]}");
		omng_env_close(&sb, 0, now);
		return io_write_all(1, sb.buf, sb.len) == (long)sb.len ? 0 : 2;
	}
	/* SHA256SUMS, manifest.json, the end of the archive */
	static char man[2048];
	strbuf mb;
	sb_init(&mb, man, sizeof man);
	sb_puts(&mb, "{\"schema\":\"omci-ng/1\",\"tool\":\"flash_map\",\"backup\":{\"flash_size\":");
	sb_putu(&mb, fm_one_slot(&F) ? fm_flash_end(&F) : FM_FLASH_SIZE);
	sb_puts(&mb, ",\"layout\":");
	omng_json_str(&mb, fm_one_slot(&F) ? "one_slot" : F.env_read ? fm_kind_name(F.lay.kind) : "unknown");
	sb_puts(&mb, ",\"running\":");
	ival(&mb, F.running);
	sb_puts(&mb, ",\"parts\":[");
	bool first = true;
	for (u32 i = 0; i < np; i++) {
		if (!(sel & (1u << i))) continue;
		char hx[65];
		hex(dig[i], hx);
		if (!first) sb_putc(&mb, ',');
		first = false;
		sb_puts(&mb, "{\"name\":");
		omng_json_str(&mb, P[i].name);
		sb_printf(&mb, ",\"file\":\"%s\",\"offset\":%u,\"size\":%u,\"sha256\":\"%s\"", P[i].file, P[i].off, P[i].size, hx);
		bool live = have_pre && part_live(&P[i]);
		if (live) {
			char hp[65];
			hex(pre, hp);
			sb_printf(&mb, ",\"live\":true,\"image_span\":%u,\"image_sha256\":\"%s\"", span_pre, hp);
		}
		sb_putc(&mb, '}');
	}
	sb_puts(&mb, "]}}\n");
	if (!sb_ok(&ss) || !sb_ok(&mb)) return 2;
	const struct { const char *n; const char *d; u32 l; } T[2] = { { "SHA256SUMS", ss.buf, ss.len }, { "manifest.json", mb.buf, mb.len } };
	for (u32 i = 0; i < 2; i++) {
		u8 h[512];
		fm_tar_header(h, T[i].n, T[i].l, now);
		if (put(h, 512) || put(T[i].d, T[i].l)) return 2;
		u32 padn = (512 - T[i].l % 512) % 512;
		memset(h, 0, sizeof h);
		if (padn && put(h, padn)) return 2;
	}
	memset(blk_a, 0, 1024);
	return put(blk_a, 1024) ? 2 : 0;
}

/* ============================================================================================== show / status */
static int cmd_show(void)
{
	J.verb = "show", J.mode = "plan", J.target = -1;
	gather();
	if (!g_json && fm_one_slot(&F)) {
		const struct mtd_row *lin = &F.m[mtd_row_find(F.m, F.nm, "linux")];
		char b[256];
		int n = snprintf(b, sizeof b, "layout: one firmware slot (linux, %u KiB); nothing to copy, switch or test\nrunning: %s\n",
				 lin->size / 1024u, F.root_flash ? "linux" : "unknown");
		io_write_all(1, b, (size_t)n);
		return 0;
	}
	if (!g_json) {
		char b[512];
		int n = snprintf(b, sizeof b, "layout: %s", F.env_read ? fm_kind_name(F.lay.kind) : "unknown");
		if (F.lay.kind == FM_L_TWO) n += snprintf(b + n, sizeof b - (size_t)n, ", image0 %u KiB, image1 %u KiB",
							  fm_slot_size(&F.lay, 0) / 1024u, fm_slot_size(&F.lay, 1) / 1024u);
		if (F.lay.why) n += snprintf(b + n, sizeof b - (size_t)n, " (%s is not in the known form)", F.lay.why);
		if (!F.lay.kind) {                              /* the slots as the kernel's table has them */
			struct bpart k[2];
			u32 nk = kernel_slots(k, 0, 2);
			for (u32 i = 0; i < nk; i++)
				n += snprintf(b + n, sizeof b - (size_t)n, "%s %s %u KiB", i ? "," : "; from the kernel's partitions:",
					      k[i].name, k[i].size / 1024u);
		}
		n += snprintf(b + n, sizeof b - (size_t)n, "\nrunning: %s\n", F.running == 0 ? "image0" : F.running == 1 ? "image1" : "unknown");
		io_write_all(1, b, (size_t)n);
		return 0;
	}
	return emit(true) ? 2 : 0;
}

static int cmd_status(void)
{
	static char doc[65536];
	long n = io_read_file(FM_ROOT FM_STATUS_PATH, doc, sizeof doc);
	if (n < 0) {
		io_write_str(1, g_json ? "null\n" : "no flash job has run since the module started\n");
		return 1;
	}
	int fd = open(FM_ROOT FM_LOCK_PATH, O_RDONLY | O_CLOEXEC);
	bool held = false;
	if (fd >= 0) {
		held = flock(fd, LOCK_SH | LOCK_NB) < 0 && errno == EWOULDBLOCK;
		close(fd);
	}
	bool says_running = strstr(doc, "\"state\":\"running\"") != NULL;
	io_write_all(1, doc, (size_t)n);
	if (held) return 4;
	return says_running ? 5 : 0;
}

/* ============================================================================================== main */
static int usage_fd(int fd)
{
	io_write_str(fd, "usage: flash_map show [--json]\n"
			 "       flash_map copy plan|run [--go] [--no-settings] [--background] [--json]\n"
			 "       flash_map layout plan|run [--go] (--boundary KIB | --factory | --single) [--background] [--json]\n"
			 "       flash_map backup [--part all|uboot_env|uboot|image0|image1] [--raw] [--plan|--sums --json]\n"
			 "       flash_map preinit\n"
			 "       flash_map status [--json]\n"
			 "  copy: writes the running firmware and its settings into the other slot; which slot starts is not changed.\n"
			 "  layout: moves the boundary between image0 and image1 (KIB from the start of the flash, in 64 KiB steps), or\n"
			 "  makes image0 the only slot; only while running from image0. backup: every partition as a tar stream.\n"
			 "  exit: plan 0 allowed / 3 refused; run 0 done, 1 failed, 2 error or interrupted, 3 refused;\n"
			 "        status 0 finished, 4 running, 5 died while running, 1 none\n");
	return 2;
}
static int bad(const char *what, const char *arg)
{
	dprintf(2, "flash_map: %s '%s'\n", what, arg);
	return usage_fd(2);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	const char *verb = argc > 1 ? argv[1] : NULL;
	if (verb && (str_eq(verb, "--help") || str_eq(verb, "-h") || str_eq(verb, "help"))) {
		usage_fd(1);
		return 0;
	}
	if (!verb) {
		io_write_str(2, "flash_map: a command is needed: show, copy, layout, backup, preinit or status\n");
		return usage_fd(2);
	}
#ifdef FM_SANDBOX
	slog_set_socket("dev/log");
	slog_set_kmsg("slog.kmsg");                     /* what would reach the kernel log with no logd (preinit): a file here */
	faults_load();
	/* the write-through as /usr/sbin/omng installs it for every applet (src/omng/omng.c), on the sandbox's own path */
	omng_unitsnap_path = "etc/omci-ng/unit_env.snapshot";
	omng_unitsnap_install_hook();
#endif
	slog_open("flash_map", SLOG_PID, LOG_DAEMON);
	int i = 2;
	const char *sub = NULL;
	if (str_eq(verb, "copy") || str_eq(verb, "layout")) {
		sub = argc > 2 ? argv[2] : NULL;
		if (!str_eq(sub, "plan") && !str_eq(sub, "run")) return bad("copy and layout take plan or run, not", sub ? sub : "");
		i = 3;
	} else if (!str_eq(verb, "show") && !str_eq(verb, "backup") && !str_eq(verb, "preinit") && !str_eq(verb, "status")) {
		return bad(verb[0] == '-' ? "a command first, not" : "unknown command", verb);
	}
	bool go = false, bg = false, settings = true, single = false, factory = false, raw = false, plan = false, sums = false;
	u32 kib = 0;
	bool have_b = false;
	const char *part = "all";
	for (; i < argc; i++) {
		const char *a = argv[i];
		if (str_eq(a, "--json")) g_json = true;
		else if (str_eq(a, "--go") && sub) go = true;
		else if (str_eq(a, "--background") && sub) bg = true;
		else if (str_eq(a, "--no-settings") && str_eq(verb, "copy")) settings = false;
		else if (str_eq(a, "--single") && str_eq(verb, "layout")) single = true;
		else if (str_eq(a, "--factory") && str_eq(verb, "layout")) factory = true;
		else if (str_eq(a, "--boundary") && str_eq(verb, "layout") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 10, &kib) || kib > FM_FLASH_SIZE / 1024u) return bad("--boundary takes KiB, not", argv[i]);
			have_b = true;
		} else if (str_eq(a, "--part") && str_eq(verb, "backup") && i + 1 < argc) part = argv[++i];
		else if (str_eq(a, "--raw") && str_eq(verb, "backup")) raw = true;
		else if (str_eq(a, "--plan") && str_eq(verb, "backup")) plan = true;
		else if (str_eq(a, "--sums") && str_eq(verb, "backup")) sums = true;
		else if (str_eq(a, "--help") || str_eq(a, "-h")) { usage_fd(1); return 0; }
		else return bad(a[0] == '-' ? "unknown option here (or it needs a value)" : "unexpected argument", a);
	}
	if (str_eq(sub, "run") && !go) {
		io_write_str(2, "flash_map: nothing was written; add --go to run it\n");
		return 2;
	}
	if (str_eq(sub, "plan") && (go || bg)) return bad("plan never writes; it takes no", go ? "--go" : "--background");
	if (str_eq(verb, "show")) return cmd_show();
	if (str_eq(verb, "status")) return cmd_status();
	if (str_eq(verb, "preinit")) return cmd_preinit();
	if (str_eq(verb, "backup")) {
		if ((plan || sums) && !g_json) return bad("--plan and --sums answer in JSON: add", "--json");
		if (plan && sums) return bad("one of --plan and --sums, not both:", "--sums");
		if (g_json && !plan && !sums) return bad("the archive is binary; --json goes with --plan or --sums, not alone:", "--json");
		return cmd_backup(part, raw, plan, sums);
	}
	if (str_eq(verb, "copy")) return cmd_copy(str_eq(sub, "run"), settings, bg);
	/* layout */
	if ((int)single + (int)factory + (int)have_b != 1) {
		io_write_str(2, "flash_map: layout needs exactly one of --boundary KIB, --factory, --single\n");
		return usage_fd(2);
	}
	u32 b = factory ? FM_FACTORY_B : kib * 1024u;
	return cmd_layout(str_eq(sub, "run"), single, b, bg);
}
