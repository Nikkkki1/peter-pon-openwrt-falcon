/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "fm.h"
#include "fm_models.h"
#include "co_uboot.h"
#include "omng_status.h"
#include "omng_env.h"
#include "omng_envdoc.h"
#include "omng_envguard.h"
#include "omng_flashbad.h"
#include "omng_unitsnap.h"
#include "omng_board.h"
#include "omng_reboot.h"
#include "ucf/ucf.h"
#include "arena/arena.h"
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
#include <sys/resource.h>
#include <sched.h>
#include <ftw.h>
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
enum { J_IDLE = 0, J_RUNNING, J_DONE, J_REFUSED, J_FAILED, J_INTERRUPTED, J_RESTART, J_RESTARTING };
static const char *const JSTATE[] = { "idle", "running", "done", "refused", "failed", "interrupted", "restart_needed",
					 "restarting" };
static struct job {
	const char *verb, *mode, *op;              /* "copy" / "upgrade" / "start" / "finish" / "layout" / "preinit"; "plan" / "run"; own / today / grow / … */
	u8 state;
	const char *phase;
	omng_fr refuse;
	s32 target;                                /* copy: the slot written; start: the slot to start */
	u32 boundary;                              /* layout: the boundary asked (FM_FLASH_SIZE: single) */
	u32 done, total;                           /* progress (blocks) */
	u32 settings_len, settings_blocks;
	bool settings;                             /* copy, upgrade: with this unit's settings */
	bool invalidated, validated, env_layout, marker_set;
	char err[200];
	char sha_src[65], sha_dst[65];
	u64 t0;
} J;
/* what the job consists of, in milliseconds by phase (fm_speed): its percentage */
static struct { const char *phase; u32 ms; } W[6];
static u32 n_w;
static struct fm_speed SP;

/* the firmware a job writes: the running slot's (fd < 0) or an image file's; span: whole erase blocks */
static struct { int fd; u32 off, size, span; } S = { .fd = -1 };
/* the image file of an upgrade: why it is refused (code "" = accepted), what it says of itself */
static struct { bool looked; const char *code, *text; char name[33], rev[16], sha[65]; u32 kernel, bytes; } I;
/* what the other slot holds */
enum { H_UNKNOWN = 0, H_NONE, H_OURS, H_OTHER };
static struct { u8 holds; bool ok; char name[33], rev[16]; } O;
/* start --settings today: the model the settings use, when the other firmware lacks it */
static struct { bool looked, known; char missing[48]; } M;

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
	f->committed = f->valid[0] = f->valid[1] = f->start_marker = -1;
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
		f->committed = omng_boot_slot(uget(&x, "bootcmd"), uget(&x, "committed_image"));
		for (int s = 0; s < 2; s++) {
			const char *v = uget(&x, s ? "image1_is_valid" : "image0_is_valid");
			f->valid[s] = str_eq(v, "0") ? 0 : str_eq(v, "1") ? 1 : -1;
			f->flash_bad[s] = omng_flash_bad_names(uget(&x, "flash_bad"), s);
		}
		const char *m = uget(&x, FM_MARKER);
		f->marker = m && m[0];
		if (f->marker) strlcpy(f->marker_v, m, sizeof f->marker_v);
		const char *sm = uget(&x, FM_START_MARKER);
		f->start_marker = str_eq(sm, "0") ? 0 : str_eq(sm, "1") ? 1 : -1;
		const char *rm = uget(&x, FM_RESET_MARKER);
		f->reset_marker = rm && rm[0];
		fm_layout_parse(uget, &x, &f->lay);
		f->env_one_left = omng_envdoc_one_left(&x, FM_ROOT OMNG_ENVDOC_PATH);
		f->env_read = true;
	}
	omng_uenv_release(&x);
}

static bool own_var(const char *n)
{
	static const char *const OWN[] = { "image0_is_valid", "image1_is_valid", "committed_image", "addmtdparts0", "addmtdparts1",
					   "kernel1_offs", "image1_addr", FM_MARKER, FM_START_MARKER, "next_active",
					   "max_kernel_size", "bootcmd" };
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

static long slot_rd(void *ctx, u32 off, void *buf, u32 n)
{
	u32 base = (u32)(uintptr_t)ctx;
	return fl_read(base + off, buf, n) ? -1 : (long)n;
}

/* what the other slot holds: a firmware of ours by the name its build gave it, another one, or none (erased, or no kernel header
 * there); ok = the boot loader could start it */
static void look_other(struct cu_slotfact *sfo)
{
	struct cu_slotfact sf;
	memset(&O, 0, sizeof O);
	memset(&sf, 0, sizeof sf);
	sf.reason = "unreadable";
	s32 t = F.running >= 0 && F.lay.kind == FM_L_TWO ? 1 - F.running : -1;
	if (t >= 0) {
		cu_slot_check(slot_rd, (void *)(uintptr_t)fm_slot_off(&F.lay, t), fm_slot_size(&F.lay, t), &sf);
		O.ok = sf.ok;
		strlcpy(O.name, sf.name, sizeof O.name);
		if (fm_name_ours(sf.name, O.rev, sizeof O.rev)) O.holds = H_OURS;
		else if (str_eq(sf.reason, "empty") || str_eq(sf.reason, "no_uimage") || str_eq(sf.reason, "header_crc")) O.holds = H_NONE;
		else O.holds = str_eq(sf.reason, "unreadable") ? H_UNKNOWN : H_OTHER;
	}
	if (sfo) *sfo = sf;
}

static long slot_pread(void *ctx, void *buf, u32 n, u64 off)
{
	u32 base = (u32)(uintptr_t)ctx;
	return fl_read(base + (u32)off, buf, n) ? -EIO : (long)n;
}

static bool trial_open(void) { return access(FM_ROOT FM_TRIAL_PATH, F_OK) == 0; }

/* what stands against starting the other slot, the slot check apart (after look_other) */
static omng_fr start_refusals(bool today, s32 *t)
{
	return fm_start_decide(&F, today, t) | (trial_open() ? OMNG_FR_TRIAL : 0) | (today && O.holds == H_OTHER ? OMNG_FR_NOT_OURS : 0);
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
	static const char *const jobs[] = { "copy", "single", "factory", "boundary", "upgrade", "start_own", "start_today" };
	sb_puts(sb, ",\"refused\":{");
	for (u32 i = 0; i < sizeof jobs / sizeof *jobs; i++) {
		sb_printf(sb, "%s\"%s\":", i ? "," : "", jobs[i]);
		omng_fr_json(sb, OMNG_FR_ONE_SLOT, true);
	}
	sb_puts(sb, "},\"other\":null,\"last_start\":null}");
}

static void str_or_null(strbuf *sb, const char *v)
{
	if (v && v[0]) omng_json_str(sb, v);
	else sb_puts(sb, "null");
}

static void other_json(strbuf *sb)
{
	static const char *const H[] = { NULL, "none", "ours", "other" };
	if (F.running < 0 || F.lay.kind != FM_L_TWO) {
		sb_puts(sb, "null");
		return;
	}
	sb_printf(sb, "{\"slot\":%d,\"holds\":", (int)(1 - F.running));
	str_or_null(sb, H[O.holds]);
	sb_puts(sb, ",\"revision\":");
	str_or_null(sb, O.rev);
	sb_puts(sb, ",\"name\":");
	str_or_null(sb, O.name);
	sb_puts(sb, ",\"settings_unfinished\":");
	omng_json_bool(sb, F.start_marker == 1 - F.running);
	sb_putc(sb, '}');
}

/* why the last restart into the other slot did not happen: "<slot> <reason>\n" */
static void last_start_json(strbuf *sb)
{
	char t[256];
	long n = io_read_file(FM_ROOT FM_START_NOTE, t, sizeof t);
	if (n < 4 || (t[0] != '0' && t[0] != '1') || t[1] != ' ') {
		sb_puts(sb, "null");
		return;
	}
	if (t[n - 1] == '\n') t[n - 1] = 0;
	sb_printf(sb, "{\"target\":%c,\"error\":", t[0]);
	omng_json_str(sb, t + 2);
	sb_putc(sb, '}');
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
	/* upgrade: before an image is known; the other firmware's consent is the job's to ask (other.holds) */
	sb_puts(sb, ",\"upgrade\":");
	omng_fr_json(sb, fm_write_decide(&F, 0, 1, &t) | (trial_open() ? OMNG_FR_TRIAL : 0), true);
	for (int today = 0; today < 2; today++) {
		omng_fr q = start_refusals(today, &t);
		if (!q && !O.ok) q = OMNG_FR_TARGET_BAD;
		sb_puts(sb, today ? ",\"start_today\":" : ",\"start_own\":");
		omng_fr_json(sb, q, true);
	}
	sb_puts(sb, "},\"other\":");
	other_json(sb);
	sb_puts(sb, ",\"last_start\":");
	last_start_json(sb);
	sb_putc(sb, '}');
}

/* how much of the job is done, by the time its phases take; without that, the phase's own count. It never goes back: a phase without
 * a time of its own (the slot marked invalid, then valid) leaves it where it was */
static s32 percent(void)
{
	static u32 reached;
	u32 all = 0, before = 0, now = 0;
	bool found = false;
	if (J.state == J_DONE || J.state == J_RESTART || J.state == J_RESTARTING) return 100;
	if (J.state != J_RUNNING) return -1;
	for (u32 i = 0; i < n_w; i++) {
		all += W[i].ms;
		if (str_eq(W[i].phase, J.phase)) found = true, now = W[i].ms;
		else if (!found) before += W[i].ms;
	}
	if (!all) return J.total ? (s32)(100ull * J.done / J.total) : 0;
	u32 p = found ? (u32)((before + (J.total ? (u64)now * J.done / J.total : 0)) * 100 / all) : 0;
	if (p > reached) reached = p > 99 ? 99 : p;
	return (s32)reached;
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
	sb_printf(sb, ",\"progress\":{\"done\":%u,\"total\":%u},\"percent\":", J.done, J.total);
	ival(sb, percent());
	u32 all = 0;
	for (u32 i = 0; i < n_w; i++) all += W[i].ms;
	sb_puts(sb, ",\"seconds\":");
	if (SP.known && n_w) sb_putu(sb, (all + 999) / 1000);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"seconds_from\":");
	str_or_null(sb, !n_w ? NULL : SP.known == 'm' ? "measured" : SP.known == 'p' ? "part" : NULL);
	sb_puts(sb, ",\"settings\":{\"included\":");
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
	sb_puts(sb, "},\"image\":");
	if (!I.looked) sb_puts(sb, "null");
	else {
		sb_printf(sb, "{\"bytes\":%u,\"revision\":", I.bytes);
		str_or_null(sb, I.rev);
		sb_puts(sb, ",\"name\":");
		str_or_null(sb, I.name);
		sb_puts(sb, ",\"code\":");
		str_or_null(sb, I.code);
		sb_puts(sb, ",\"text\":");
		str_or_null(sb, I.text);
		sb_putc(sb, '}');
	}
	sb_puts(sb, ",\"other\":");
	other_json(sb);
	/* the models of today's settings the other firmware does not have (read: its library could be read) */
	sb_puts(sb, ",\"models\":");
	if (!M.looked) sb_puts(sb, "null");
	else {
		sb_puts(sb, "{\"read\":");
		omng_json_bool(sb, M.known);
		sb_puts(sb, ",\"missing\":[");
		if (M.missing[0]) omng_json_str(sb, M.missing);
		sb_puts(sb, "]}");
	}
	sb_puts(sb, ",\"error\":");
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
	for (u32 i = 0; i < OMNG_FR_N; i++)
		if (J.refuse & omng_fr_at(i)->bit) {
			n = snprintf(b, sizeof b, "  refused: %s\n", omng_fr_at(i)->text);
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
/* `sysupgrade -b FILE` (OpenWrt's own configuration backup: what sysupgrade's keep-settings carries, the web
 * server's key and certificate too: the archive stays on this module) into g_arch */
static int make_archive(u32 *len, int timeout_ms)
{
	struct stat sb, *st = &sb;
	char dir[96], file[128];
	snprintf(dir, sizeof dir, FM_ROOT FM_WORK_DIR);
	mkdir(FM_ROOT "/tmp", 0755);
	mkdir(FM_ROOT "/tmp/omci-ng", 0755);
	mkdir(dir, 0700);
	snprintf(file, sizeof file, "%s/sysupgrade.tgz", dir);
	unlink(file);
	const char *argv[] = { FM_ROOT "/sbin/sysupgrade", "--with-web-key", "-b", file, NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	int p = proc_spawn(argv, NULL, &io, NULL);
	if (p < 0) return p;
	int status = proc_wait(p, timeout_ms);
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

/* the JFFS2 image of the archive into g_jimg; its length, 0 when it does not fit there. The file's times are 0: the same settings
 * give the same bytes, which is how `start` knows a slot has them already */
static u32 jffs2_image(u32 len)
{
	struct fm_file f = { g_arch, len, 0100600u, 0, 0, 0 };
	return fm_jffs2_build(&f, g_jimg, sizeof g_jimg);
}

/* A settings area as every job here writes it: the image g_jimg[0, jlen) (0 = no settings), then clean blocks to its end. Its block
 * at `at` */
static const u8 *area_block(u32 at, u32 jlen)
{
	static u8 clean[FM_BLOCK];
	if (at < jlen) return g_jimg + at;
	fm_clean_block(clean);
	return clean;
}

/* ... into the erased (or clean) block at abs. The whole block is read back: the first start erases none of them again */
static int area_write(u32 abs, u32 at, u32 jlen)
{
	const u8 *k = area_block(at, jlen);
	int r = fl_program(abs, k, at < jlen ? FM_BLOCK : FM_CLEAN_LEN);
	if (r) return r;
	if ((r = fl_read(abs, blk_b, FM_BLOCK))) return r;
	return memcmp(k, blk_b, FM_BLOCK) ? -EIO : 0;
}

/* does the area [re, end) hold exactly that? 1 yes · 0 no · -1 it cannot be read */
static int area_same(u32 re, u32 end, u32 jlen)
{
	for (u32 o = re; o < end; o += FM_BLOCK) {
		if (fl_read(o, blk_a, FM_BLOCK)) return -1;
		if (memcmp(blk_a, area_block(o - re, jlen), FM_BLOCK)) return 0;
	}
	return 1;
}

/* ============================================================================================== copy and upgrade */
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
		progress("verify", o / FM_BLOCK, len / FM_BLOCK);
	}
	u8 d[SHA256_LEN];
	sha256_final(&c, d);
	hex(d, outhex);
	return 0;
}

/* block o of the firmware being written; an image file's last block is filled up with 0xFF, as an erased flash reads */
static int start_env(const struct cu_slotfact *sf, bool start, bool written);
static int src_read(u32 o, u8 *b)
{
	if (S.fd < 0) return fl_read(S.off + o, b, FM_BLOCK);
	u32 n = o >= S.size ? 0 : S.size - o < FM_BLOCK ? S.size - o : FM_BLOCK;
	if (n && io_pread_full(S.fd, b, n, o) != (long)n) return -EIO;
	memset(b + n, 0xff, FM_BLOCK - n);
	return 0;
}

static const char *flash_part(void)
{
	static char p[32];
	long n = io_read_file(FM_ROOT "/sys/bus/spi/devices/spi0.0/spi-nor/partname", p, sizeof p);
	while (n > 0 && (u8)p[n - 1] <= ' ') p[--n] = 0;
	return n > 0 ? p : "";
}

static void speed_read(void)
{
	char t[96];
	const char *part = flash_part();
	fm_speed_part(part, &SP);
	if (part[0] && io_read_file(FM_ROOT FM_SPEED_PATH, t, sizeof t) > 0) fm_speed_parse(t, part, &SP);
}

static bool near(u32 a, u32 b) { return a <= b + b / 4 && b <= a + a / 4; }

/* what this write took, kept for the next one's estimate; a figure close to the stored one writes nothing */
static void speed_store(u32 e, u32 w, u32 a)
{
	char t[96];
	const char *part = flash_part();
	if (!part[0] || !e || !w || !a || (SP.known == 'm' && near(SP.erase_ms, e) && near(SP.prog_ms, w) && near(SP.arch_ms, a))) return;
	int n = snprintf(t, sizeof t, "%s %u %u %u\n", part, e, w, a);
	mkdir(FM_ROOT "/etc/omci-ng", 0755);
	io_replace_file(FM_ROOT FM_SPEED_PATH, t, (size_t)n, 0644);
}

/* the job's phases and what each takes: this module's last figures, else its flash part's, else shares of the same proportion */
static void plan_write(u32 blocks, u32 span)
{
	speed_read();
	struct fm_speed v = SP;
	if (!v.known) v = (struct fm_speed){ 120, 150, 7000, 0 };
	u32 a = J.settings ? v.arch_ms : 0;
	n_w = 0;
	if (a) W[n_w].phase = "settings_check", W[n_w++].ms = a;
	W[n_w].phase = "erase", W[n_w++].ms = blocks * v.erase_ms;
	W[n_w].phase = "copy", W[n_w++].ms = span * v.prog_ms * 9 / 10;
	if (a) W[n_w].phase = "settings", W[n_w++].ms = a;
	W[n_w].phase = "verify", W[n_w++].ms = span * v.prog_ms / 10;
}

/* today's settings into g_jimg (or none: *jlen 0), judged against the room they get: an overlay of `room` bytes. 0, else the
 * refusal */
static omng_fr settings_image(bool with, u32 room, int timeout_ms, u32 *jlen)
{
	u32 alen = 0;
	if (with && make_archive(&alen, timeout_ms)) return OMNG_FR_ARCHIVE;
	if (!fm_overlay_fits(alen, room)) return OMNG_FR_NO_FIT;
	*jlen = with ? jffs2_image(alen) : 0;
	if (with && !*jlen) return OMNG_FR_ARCHIVE;
	J.settings_len = alen;
	J.settings_blocks = *jlen / FM_BLOCK;
	return 0;
}

/* a refusal found after the job was started in the background: the document says it in words too */
static int refuse_late(omng_fr r)
{
	J.refuse |= r;
	J.state = J_REFUSED;
	for (u32 i = 0; i < OMNG_FR_N && !J.err[0]; i++)
		if (r & omng_fr_at(i)->bit) set_err("%s", omng_fr_at(i)->text);
	return -EPERM;
}

/* does the target hold block o of the slot already, so that it is neither erased nor written? The firmware's when the slot was valid:
 * its writer had come to its end; behind the firmware a clean block, whose mark was written after its erase. The settings go over
 * a clean block as over an erased one */
static bool held_already(u32 dst, u32 o, u32 span, bool valid)
{
	if (o >= span) return !fl_read(dst + o, blk_b, FM_BLOCK) && !memcmp(blk_b, area_block(o - span, 0), FM_BLOCK);
	return valid && !src_read(o, blk_a) && !fl_read(dst + o, blk_b, 4096) && !memcmp(blk_a, blk_b, 4096) &&
	       !fl_read(dst + o, blk_b, FM_BLOCK) && !memcmp(blk_a, blk_b, FM_BLOCK);
}

static int copy_engine(void)
{
	static bool held[FM_FLASH_SIZE / FM_BLOCK];
	u32 erased = 0, written = 0;
	s32 t = J.target;
	u32 dst = fm_slot_off(&F.lay, t), tsize = fm_slot_size(&F.lay, t), span = S.span, jlen = 0;
	const char *vn = t ? "image1_is_valid" : "image0_is_valid";
	u64 t0 = mono_ms();
	/* 0. can the settings be saved, and do they fit: asked while the other slot is still whole */
	if (J.settings) {
		progress("settings_check", 0, 1);
		omng_fr q = settings_image(true, tsize - span, 120000, &jlen);
		if (q) return refuse_late(q);
	}
	u32 arch = (u32)(mono_ms() - t0);
	bool valid = F.valid[t] == 1;
	/* 1. the slot is not bootable before anything is erased */
	progress("invalidate", 0, 1);
	if (F.start_marker == t && env_one(FM_START_MARKER, "")) return -1;
	if (F.valid[t] != 0 && env_one(vn, "0")) return -1;
	J.invalidated = true;
	/* 2. erase the slot but for the blocks that hold what they are to hold, each one proven blank */
	t0 = mono_ms();
	for (u32 o = 0; o < tsize; o += FM_BLOCK) {
		if (g_stop) return -EINTR;
		progress("erase", o / FM_BLOCK, tsize / FM_BLOCK);
		if ((held[o / FM_BLOCK] = held_already(dst, o, span, valid))) continue;
		erased++;
		if (erase_blank(dst + o)) { set_err("erasing block %u of image%d failed", o / FM_BLOCK, (int)t); return -1; }
	}
	u32 erase = erased > 16 ? (u32)(mono_ms() - t0) / erased : 0;      /* too few to tell the flash's speed: 0 */
	/* 3. the firmware: block by block, each read back */
	struct sha256 c;
	u8 d[SHA256_LEN];
	sha256_init(&c);
	t0 = mono_ms();
	for (u32 o = 0; o < span; o += FM_BLOCK) {
		if (g_stop) return -EINTR;
		progress("copy", o / FM_BLOCK, span / FM_BLOCK);
		if (src_read(o, blk_a)) {
			set_err(S.fd < 0 ? "reading block %u of the running slot failed" : "reading block %u of the image file failed", o / FM_BLOCK);
			return -1;
		}
		sha256_update(&c, blk_a, FM_BLOCK);
		if (held[o / FM_BLOCK]) continue;
		written++;
		if (program_check(dst + o, blk_a, FM_BLOCK)) { set_err("writing block %u of image%d failed", o / FM_BLOCK, (int)t); return -1; }
	}
	sha256_final(&c, d);
	hex(d, J.sha_src);
	if (S.fd >= 0 && !str_eq(J.sha_src, I.sha)) { set_err("the image file changed while it was being written"); return -1; }
	speed_store(erase, written > 16 ? (u32)(mono_ms() - t0) / written * 10 / 9 : 0, arch);
	/* 4. the settings (sysupgrade's keep-settings JFFS2) as they are now, so that nothing saved during the write is missing, and the
	 * rest of their partition, erased in step 2, marked clean: the first start mounts it as it is */
	progress("settings", 0, 1);
	if (settings_image(J.settings, tsize - span, 120000, &jlen)) { set_err("the settings could not be saved"); return -1; }
	for (u32 o = 0; o < tsize - span; o += FM_BLOCK) {
		progress("settings", o / FM_BLOCK, (tsize - span) / FM_BLOCK);
		if (o >= jlen && held[(span + o) / FM_BLOCK]) continue;
		if (area_write(dst + span + o, o, jlen)) { set_err("writing the settings into image%d failed", (int)t); return -1; }
	}
	/* 5. verify: the whole firmware read again and hashed, the settings read again; the slot checker accepts it */
	progress("verify", 0, 1);
	if (sha_range(dst, span, J.sha_dst)) { set_err("the verification could not read the flash"); return -1; }
	if (!str_eq(J.sha_src, J.sha_dst)) { set_err("the firmware in image%d differs from the one written", (int)t); return -1; }
	if (area_same(dst + span, dst + tsize, jlen) != 1) { set_err("the settings in image%d differ from the ones written", (int)t); return -1; }
	struct cu_slotfact sf;
	cu_slot_check(slot_rd, (void *)(uintptr_t)dst, tsize, &sf);
	if (!sf.ok) { set_err("image%d does not hold a bootable firmware after the write (%s)", (int)t, sf.reason); return -1; }
	/* 6. bootable again, and read whole by the boot loader */
	progress("validate", 0, 1);
	if (start_env(&sf, false, true)) return -1;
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

/* the line comes first: the GPON drivers and their frames live on CPU 0, so a long write and the programs it starts stay on the
 * other one, behind everything else that wants it */
static void step_aside(void)
{
	cpu_set_t set;
	CPU_ZERO(&set);
	CPU_SET(1, &set);
	(void)sched_setaffinity(0, sizeof set, &set);
	(void)setpriority(PRIO_PROCESS, 0, 19);
}

static void job_signals(bool bg)
{
	signal(SIGTERM, on_sig);
	signal(SIGINT, on_sig);
	signal(SIGHUP, bg ? SIG_IGN : on_sig);
}

static int image_no(const char *code, const char *text)
{
	I.code = code, I.text = text;
	return -1;
}

static long file_rd(void *ctx, u32 off, void *buf, u32 n)
{
	(void)ctx;
	return off >= S.size ? 0 : io_pread_full(S.fd, buf, S.size - off < n ? S.size - off : n, off);
}

/* The image file, judged in ONE pass before anything is written: its end (the build's description and the checksum of the whole
 * file), whether it is for this module, a kernel and root file system the boot loader can start, and its hash. The rules are
 * sysupgrade's own check's (fwtool.sh, the platform's platform_check_image); the room in the slot is fm_write_decide's */
static int image_check(const char *path, bool settings)
{
	static u8 tail[8192];
	static char dev[96], compat[16];
	static u8 sysfile[8192], arena[24576];
	struct stat st;
	I.looked = true;
	S.fd = open(path, O_RDONLY | O_CLOEXEC);
	if (S.fd < 0 || fstat(S.fd, &st) || !S_ISREG(st.st_mode)) return image_no("unreadable", "The image file cannot be read.");
	I.bytes = st.st_size > 0xffffffff ? 0xffffffffu : (u32)st.st_size;
	if (st.st_size < 65536 || st.st_size > (off_t)FM_FLASH_SIZE) return image_no("not_firmware", "The file is not a firmware image.");
	u32 len = (u32)st.st_size, tl = sizeof tail, body, ce, want, mlen;
	const char *meta;
	if (io_pread_full(S.fd, tail, tl, len - tl) != (long)tl) return image_no("unreadable", "The image file cannot be read.");
	if (fm_trailers(tail, tl, len, &body, &ce, &want, &meta, &mlen))
		return image_no("incomplete", "The file is incomplete, or not an upgrade image of this firmware.");
	S.size = body;
	struct cu_slotfact sf;
	cu_slot_check(file_rd, NULL, body, &sf);
	strlcpy(I.name, sf.name, sizeof I.name);
	fm_name_ours(sf.name, I.rev, sizeof I.rev);
	I.kernel = sf.kernel;
	S.span = fm_blocks_up(sf.end);
	/* one pass: the checksum over the file up to its last trailer, the hash over the firmware as it will lie in the flash */
	u32 crc = 0;
	struct sha256 c;
	u8 d[SHA256_LEN];
	sha256_init(&c);
	for (u32 o = 0; o < ce || o < S.span; o += FM_BLOCK) {
		u32 n = o >= len ? 0 : len - o < FM_BLOCK ? len - o : FM_BLOCK;
		if (n && io_pread_full(S.fd, blk_a, n, o) != (long)n) return image_no("unreadable", "The image file cannot be read.");
		if (o < ce) crc = crc32_ieee(crc, blk_a, ce - o < n ? ce - o : n);
		if (o < S.span) {
			u32 k = o >= body ? 0 : body - o < FM_BLOCK ? body - o : FM_BLOCK;
			memset(blk_a + k, 0xff, FM_BLOCK - k);
			sha256_update(&c, blk_a, FM_BLOCK);
		}
	}
	sha256_final(&c, d);
	hex(d, I.sha);
	if (~crc != want) return image_no("damaged", "The file is damaged. Copy it to the module again.");
	long n = io_read_file(FM_ROOT "/tmp/sysinfo/board_name", dev, sizeof dev);
	while (n > 0 && (u8)dev[n - 1] <= ' ') dev[--n] = 0;
	struct ucf_dirs dirs = { FM_ROOT "/etc/config", FM_ROOT "/tmp/.uci" };
	struct arena ar;
	static ucf_pkg p;
	strbuf cb;
	arena_init(&ar, arena, sizeof arena);
	sb_init(&cb, compat, sizeof compat);
	if (ucf_init(&p, &ar, "system") || ucf_load(&p, &ar, "system", &dirs, (char *)sysfile, sizeof sysfile) ||
	    ucf_get_joined(&p, "@system[0]", "compat_version", &cb))
		compat[0] = 0;
	switch (fm_meta_judge(meta, mlen, n > 0 ? dev : "", compat)) {
	case 0: break;
	case 1: return image_no("other_device", "The image is for another device.");
	case 2: return image_no("incompatible", "The image cannot follow the firmware that runs now.");
	case 3:
		if (settings) return image_no("settings_incompatible", "The image cannot use the settings of the firmware that runs now.");
		break;
	default: return image_no("incomplete", "The file is incomplete, or not an upgrade image of this firmware.");
	}
	if (!sf.ok || sf.root != sf.kernel) return image_no("not_bootable", "The boot loader could not start this image.");
	return 0;
}

/* image NULL: the running firmware */
static int cmd_write(const char *image, bool run, bool settings, bool replace, bool drop, bool bg)
{
	J.verb = image ? "upgrade" : "copy", J.mode = run ? "run" : "plan", J.settings = settings;
	J.t0 = mono_ms();
	gather();
	look_other(NULL);
	s32 r0 = F.running;
	if (image && image_check(image, settings)) J.refuse |= OMNG_FR_IMAGE;
	if (!image && r0 >= 0) S.off = fm_slot_off(&F.lay, r0), S.span = F.span;
	for (int look = 0; look < 2; look++) {
		/* the plan: the smallest settings archive; the job itself judges the real one */
		J.refuse |= image ? fm_write_decide(&F, S.span, settings ? 1 : 0, &J.target) : fm_copy_decide(&F, settings ? 1 : 0, &J.target);
		if (image && O.holds != H_OURS && O.holds != H_NONE && J.target >= 0 && !replace) J.refuse |= OMNG_FR_OTHER_FW;
		if (image && trial_open()) J.refuse |= OMNG_FR_TRIAL;
		if (J.refuse || !run || look) break;
		/* the locks, then the boot settings again: a job may have ended since the first look */
		if (!take_locks()) {
			J.refuse |= OMNG_FR_BUSY;
			break;
		}
		env_facts(&F);
		look_other(NULL);
	}
	if (J.target >= 0 && S.span) plan_write(fm_slot_size(&F.lay, J.target) / FM_BLOCK, S.span / FM_BLOCK);
	if (J.refuse || !run) {
		J.state = J.refuse ? J_REFUSED : J_IDLE;
		if (run) say(LOG_NOTICE, "%s refused", image ? "upgrade into the other slot" : "copy of the running firmware");
		if (emit(!run)) return 2;
		return J.refuse ? 3 : 0;
	}
	unlink(FM_ROOT FM_START_NOTE);
	J.state = J_RUNNING;
	status_write();
	if (image) say(LOG_NOTICE, "writing the firmware %s to image%d%s", I.name, (int)J.target, settings ? " with the settings" : "");
	else say(LOG_NOTICE, "copying the running firmware (image%d) to image%d%s", (int)F.running, (int)J.target, settings ? " with its settings" : "");
	if (bg && !detach()) return 2;
	job_signals(bg);
	step_aside();
	int r = copy_engine();
	look_other(NULL);                                          /* the document says what the slot holds now */
	if (J.state != J_REFUSED) J.state = r == 0 ? J_DONE : r == -EINTR ? J_INTERRUPTED : J_FAILED;
	if (r == -EINTR) set_err("interrupted; image%d is marked not bootable", (int)J.target);
	status_write();
	if (r == 0 && drop) unlink(image);                         /* it lies in RAM */
	if (r == 0) say(LOG_NOTICE, "image%d now holds %s and is marked bootable", (int)J.target, image ? I.name : "a copy of the running firmware");
	else say(LOG_ERR, "%s to image%d did not finish: %s", image ? "the upgrade" : "copy", (int)J.target, J.err);
	if (!bg) emit(false);
	return r == 0 ? 0 : J.state == J_REFUSED ? 3 : (r == -EINTR || J.invalidated) ? 2 : 1;
}

/* ============================================================================================== start */
/* this board's U-Boot reads next_active beside committed_image; ver: the env's own version line */
#ifndef FM_SANDBOX
static const char *g_ver;
static bool ver_get(const char *name, char *o, size_t cap)
{
	(void)name;
	return strlcpy(o, g_ver, cap) < cap && o[0];
}
#endif

static bool board_next_active(const char *ver)
{
#ifdef FM_SANDBOX
	const struct omng_board_row *b = omng_board_match(NULL, NULL, 0, ver, NULL);
	return b && b->env_next_active;
#else
	g_ver = ver;
	return omng_board_get(ver ? ver_get : NULL, NULL)->env_next_active;
#endif
}

/* ONE transaction for the target slot. start: it boots next. written: this job has written it and read it back, so it is marked valid;
 * otherwise its valid flag is a condition and not touched: a job that did not finish left it 0, and then the slot holds an unfinished
 * firmware whatever the slot check says of its first and last bytes. The boot loader is made to read the slot's whole kernel */
static int start_env(const struct cu_slotfact *sf, bool start, bool written)
{
	static char ver[256], mks[24], now[64];
	const char *names[7], *values[7];
	char t[2] = { (char)('0' + J.target), 0 };
	u32 n = 0;
	struct omng_uenv x = { .mem = NULL };
	int r = env_open(&x, false);
	if (r) {
		set_err("the boot loader settings cannot be read (error %d)", r);
		omng_uenv_release(&x);
		return -1;
	}
	const char *v = uget(&x, "ver"), *m = uget(&x, "max_kernel_size");
	bool marked = uget(&x, FM_START_MARKER) != NULL;
	strlcpy(ver, v ? v : "", sizeof ver);
	strlcpy(now, m ? m : "", sizeof now);
	omng_uenv_release(&x);
	if (written) names[n] = J.target ? "image1_is_valid" : "image0_is_valid", values[n++] = "1";
	if (written && marked) names[n] = FM_START_MARKER, values[n++] = "";
	if (start) names[n] = "committed_image", values[n++] = t;
	/* a bootcmd that starts one slot directly: from now on the start setting decides, and this slot stays the one to go back to */
	if (start && F.lay.direct) {
		names[n] = "bootcmd", values[n++] = "run flash_flash";
		if (F.valid[1 - J.target] != 1 && !F.flash_bad[1 - J.target])
			names[n] = J.target ? "image0_is_valid" : "image1_is_valid", values[n++] = "1";
	}
	if (start && board_next_active(ver[0] ? ver : NULL)) names[n] = "next_active", values[n++] = t;
	if (fm_mks_raise(now, sf->kernel, mks, sizeof mks)) names[n] = "max_kernel_size", values[n++] = mks;
	return env_write(names, values, n, true, (int)J.target, true) ? -1 : 0;
}

/* The settings image g_jimg[0, jlen) as the whole settings area [re, end) of the target slot (area_block). A slot that has them
 * already, and whose firmware has not started since, is not touched. Otherwise it is marked not bootable first, with the marker that
 * says its firmware is whole, and stays so until start_env. late: give up before anything is erased. 0 as asked · 1 too late,
 * nothing changed · -1 */
static int settings_into(u32 re, u32 end, u32 jlen, bool late)
{
	int same = area_same(re, end, jlen);
	if (same < 0) { set_err("reading the settings in image%d failed", (int)J.target); return -1; }
	if (same) return 0;
	if (late) return 1;
	char t[2] = { (char)('0' + J.target), 0 };
	const char *names[2] = { J.target ? "image1_is_valid" : "image0_is_valid", FM_START_MARKER }, *values[2] = { "0", t };
	if (env_write(names, values, 2, false, -1, false)) return -1;
	J.invalidated = true;
	for (u32 o = re; o < end; o += FM_BLOCK) {
		u32 at = o - re;
		progress("settings_write", at / FM_BLOCK, (end - re) / FM_BLOCK);
		if (fl_read(o, blk_a, FM_BLOCK)) { set_err("reading the settings in image%d failed", (int)J.target); return -1; }
		if (!memcmp(blk_a, area_block(at, jlen), FM_BLOCK)) continue;
		/* a block that only looks blank is erased too: it may be one whose erase a power cut ended early */
		if (erase_blank(o) || area_write(o, at, jlen)) {
			set_err("writing the settings into image%d failed", (int)J.target);
			return -1;
		}
	}
	return 0;
}

/* a digest of everything the overlay holds: each file's name, kind, size, inode and times, added up so that the order in which a
 * directory lists them does not matter. Any change of a stored setting changes it. 0, or -1 (then nothing can be said) */
static u64 g_dig[4];
static int dig_one(const char *path, const struct stat *st, int kind, struct FTW *f)
{
	(void)kind, (void)f;
	struct sha256 c;
	u8 d[SHA256_LEN];
	u64 v[7] = { st->st_mode, st->st_ino, S_ISDIR(st->st_mode) ? 0 : (u64)st->st_size, (u64)st->st_mtim.tv_sec, (u64)st->st_mtim.tv_nsec,
		     (u64)st->st_ctim.tv_sec, (u64)st->st_ctim.tv_nsec };
	sha256_init(&c);
	sha256_update(&c, path, strlen(path) + 1);
	sha256_update(&c, v, sizeof v);
	sha256_final(&c, d);
	for (u32 i = 0; i < 4; i++) {
		u64 q;
		memcpy(&q, d + 8 * i, 8);
		g_dig[i] += q;
	}
	return 0;
}

static int overlay_digest(char out_hex[65])
{
	memset(g_dig, 0, sizeof g_dig);
	if (nftw(FM_ROOT "/overlay/upper", dig_one, 8, FTW_PHYS)) return -1;
	hex((const u8 *)g_dig, out_hex);
	return 0;
}

/* the models today's settings name, against the other firmware's library */
static void look_models(u32 off, u32 size)
{
	static u8 text[49152], ar_mem[196608];
	static ucf_pkg p;
	struct ucf_dirs dirs = { FM_ROOT "/etc/config", FM_ROOT "/tmp/.uci" };
	struct arena ar;
	char per[48] = "", base[48] = "", path[96], doc[24];
	strbuf sb;
	M.looked = true;
	arena_init(&ar, ar_mem, sizeof ar_mem);
	if (ucf_init(&p, &ar, "gpon") || ucf_load(&p, &ar, "gpon", &dirs, (char *)text, sizeof text)) return;
	sb_init(&sb, per, sizeof per);
	if (ucf_get_joined(&p, "onu", "persona", &sb)) per[0] = 0;
	const char *name = per;
	if (!strncmp(per, "u_", 2)) {                              /* an own profile: the model it is based on */
		sb_init(&sb, base, sizeof base);
		if (ucf_get_joined(&p, per, "base", &sb)) base[0] = 0;
		name = base;
	}
	if (!name[0]) {
		M.known = true;
		return;
	}
	u32 have;
	s32 format;
	if (fm_library_has(slot_pread, (void *)(uintptr_t)off, size, &name, 1, &have, &format)) return;
	M.known = true;
	bool there = have & 1;
	if (!strncmp(name, "x_", 2)) {                             /* an installed one goes along: the other firmware must know its form */
		snprintf(path, sizeof path, FM_ROOT "/etc/omci-ng/models/%s.json", name);
		int fd = open(path, O_RDONLY | O_CLOEXEC);
		long n = fd < 0 ? -1 : io_pread_full(fd, doc, sizeof doc - 1, 0);
		if (fd >= 0) close(fd);
		doc[n > 0 ? n : 0] = 0;
		there = !strncmp(doc, "{\"format\":", 10) && doc[10] - '0' == format;
	}
	if (!there) strlcpy(M.missing, name, sizeof M.missing);
}

static void start_note(s32 slot, const char *why)
{
	char t[256];
	int n = snprintf(t, sizeof t, "%d %s\n", (int)slot, why);
	io_replace_file(FM_ROOT FM_START_NOTE, t, (size_t)n < sizeof t ? (size_t)n : sizeof t - 1, 0644);
	sync();
}

/* the settings of now into the target, then the restart whose last act is `finish` */
static int start_today(const struct cu_slotfact *sf)
{
	u32 off = fm_slot_off(&F.lay, J.target), end = off + fm_slot_size(&F.lay, J.target), re = off + fm_blocks_up(sf->end), jlen = 0;
	char d0[65], d1[65];
	/* saved while the archive was being made: made again. The archive's own hook may store a file, so one repeat is normal */
	for (int i = 0;; i++) {
		if (g_stop) return -EINTR;
		progress("settings", (u32)i, 3);
		if (overlay_digest(d0)) { set_err("the settings partition cannot be read"); return -1; }
		omng_fr q = settings_image(true, end - re, 120000, &jlen);
		if (q) return refuse_late(q);
		if (overlay_digest(d1)) { set_err("the settings partition cannot be read"); return -1; }
		if (str_eq(d0, d1)) break;
		if (i == 2) { set_err("the settings keep changing"); return -1; }
	}
	/* the copy of the boot loader settings in the overlay is not renewed by the writes below: it would change the digest. The other
	 * firmware's start renews its own */
	omng_unitsnap_path = NULL;
	if (settings_into(re, end, jlen, false)) return -1;
	char req[160];
	int n = snprintf(req, sizeof req, "1 %d %u %s %llu\n", (int)J.target, jlen, d1, (unsigned long long)mono_ms());
	mkdir(FM_ROOT "/tmp/omci-ng", 0755);
	mkdir(FM_ROOT FM_WORK_DIR, 0700);
	if (io_replace_file(FM_ROOT FM_START_REQ, req, (size_t)n, 0600)) { set_err("the restart could not be prepared"); return -1; }
	progress("restart", 0, 1);
#ifdef FM_SANDBOX
	int fd = open("rebooting", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) close(fd);
#else
	char why[64];
	snprintf(why, sizeof why, "image%d is started with today's settings", (int)J.target);
	if (omng_reboot_start("flash_map", why, 1, 1000)) {
		unlink(FM_ROOT FM_START_REQ);
		set_err("the restart could not be started");
		return -1;
	}
#endif
	return 0;
}

static int cmd_start(bool run, bool today, bool bg)
{
	J.verb = "start", J.mode = run ? "run" : "plan", J.op = today ? "today" : "own", J.settings = today;
	J.t0 = mono_ms();
	gather();
	struct cu_slotfact sf;
	look_other(&sf);
	for (int look = 0; look < 2; look++) {
		J.refuse |= start_refusals(today, &J.target);
		if (!J.refuse && !sf.ok) J.refuse |= OMNG_FR_TARGET_BAD;
		if (!J.refuse && today && !fm_overlay_fits(1, fm_slot_size(&F.lay, J.target) - fm_blocks_up(sf.end))) J.refuse |= OMNG_FR_NO_FIT;
		if (J.refuse || !run || look) break;
		/* the locks, then the boot settings again: a job may have ended since the first look */
		if (!take_locks()) {
			J.refuse |= OMNG_FR_BUSY;
			break;
		}
		env_facts(&F);
		look_other(&sf);
	}
	if (J.refuse || !run) {
		if (!J.refuse && today) look_models(fm_slot_off(&F.lay, J.target), fm_slot_size(&F.lay, J.target));
		J.state = J.refuse ? J_REFUSED : J_IDLE;
		if (run) say(LOG_NOTICE, "starting the other firmware slot refused");
		if (emit(!run)) return 2;
		return J.refuse ? 3 : 0;
	}
	unlink(FM_ROOT FM_START_NOTE);
	if (!today) {
		progress("start", 0, 1);
		int r = start_env(&sf, true, false);
		J.state = r ? J_FAILED : J_RESTART;
		status_write();
		if (r) say(LOG_ERR, "image%d was not made the firmware to start: %s", (int)J.target, J.err);
		else say(LOG_NOTICE, "image%d starts at the next boot", (int)J.target);
		emit(false);
		return r ? 1 : 0;
	}
	speed_read();
	W[n_w].phase = "settings", W[n_w++].ms = SP.known ? SP.arch_ms : 7000;
	W[n_w].phase = "settings_write", W[n_w++].ms = 2000;
	J.state = J_RUNNING;
	status_write();
	if (bg && !detach()) return 2;
	job_signals(bg);
	step_aside();
	int r = start_today(&sf);
	if (J.state != J_REFUSED) J.state = r == 0 ? J_RESTARTING : r == -EINTR ? J_INTERRUPTED : J_FAILED;
	if (r == -EINTR) set_err("interrupted");
	status_write();
	if (r == 0) say(LOG_NOTICE, "the module restarts into image%d with today's settings", (int)J.target);
	else say(LOG_ERR, "image%d was not started: %s", (int)J.target, J.err);
	if (!bg) emit(false);
	return r == 0 ? 0 : J.state == J_REFUSED ? 3 : 1;
}

/* The last act of that restart: every service has been told to stop, the file systems are still there. The settings are in the
 * other slot since before the restart was asked; only what changed since is written again, and only while there is time for it
 * (FM_FINISH_REDO_MS). Then the one transaction that starts the other slot. Whatever fails: this slot starts, and the reason is kept for its page */
static int cmd_finish(void)
{
	char t[192], dig[65], now[65];
	int slot;
	unsigned jlen0;
	unsigned long long asked;
	long n = io_read_file(FM_ROOT FM_START_REQ, t, sizeof t);
	if (n <= 0) return 0;
	unlink(FM_ROOT FM_START_REQ);                              /* once: never by a later restart */
	g_preinit = true;                                          /* the log daemon has stopped: the kernel log */
	omng_unitsnap_path = NULL;
	J.verb = "finish", J.mode = "run", J.settings = true;
	if (sscanf(t, "1 %d %u %64s %llu", &slot, &jlen0, dig, &asked) != 4 || (slot != 0 && slot != 1)) return 0;
	if (asked > mono_ms() || mono_ms() - asked > FM_FINISH_STALE_MS) {
		say(LOG_NOTICE, "the start of image%d asked for earlier is not carried out by this restart", slot);
		start_note(slot, "the restart it was asked for did not come");
		return 0;
	}
	gather();
	struct cu_slotfact sf;
	look_other(&sf);
	J.refuse = fm_start_decide(&F, true, &J.target);
	if (!J.refuse && (!sf.ok || J.target != slot)) J.refuse |= OMNG_FR_TARGET_BAD;
	if (!J.refuse && !take_locks()) J.refuse |= OMNG_FR_BUSY;
	int r = J.refuse ? refuse_late(J.refuse) : 0;
	const char *how = "unchanged since the restart was asked";
	if (!r && (overlay_digest(now) || !str_eq(now, dig))) {
		u32 off = fm_slot_off(&F.lay, slot), end = off + fm_slot_size(&F.lay, slot), re = off + fm_blocks_up(sf.end), jlen;
		u64 due = asked + FM_FINISH_REDO_MS, t0 = mono_ms();
		how = "written again: something was stored while the services stopped";
		if (t0 + 1000 > due || settings_image(true, end - re, (int)(due - t0), &jlen))
			how = "as they were when the restart was asked: no time to save them again";
		else {
			int k = settings_into(re, end, jlen, mono_ms() > due);
			if (k == 1) how = "as they were when the restart was asked: no time to write them again";
			if (k < 0) r = -1;
		}
	}
	if (!r) r = start_env(&sf, true, true);
	if (!r) say(LOG_NOTICE, "image%d starts now; its settings: %s", slot, how);
	else {
		say(LOG_ERR, "image%d is not started: %s", slot, J.err);
		start_note(slot, J.err[0] ? J.err : "unknown error");
	}
	return 0;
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
	look_other(NULL);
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
	if (!J.refuse && op == FM_OP_SHRINK && make_archive(&alen, 120000)) J.refuse |= OMNG_FR_ARCHIVE;
	J.settings_len = alen;
	if (!J.refuse && op == FM_OP_SHRINK) {
		J.settings_blocks = fm_jffs2_len(alen) / FM_BLOCK;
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
	static const u8 end[4] = { FM_EOF_MAGIC >> 24, FM_EOF_MAGIC >> 16 & 0xff, FM_EOF_MAGIC >> 8 & 0xff, FM_EOF_MAGIC & 0xff };
	bool eof = !erase_blank(re) && !program_check(re, end, sizeof end);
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
	u32 jlen = have ? jffs2_image(len) : 0;
	for (u32 o = re; o < b; o += FM_BLOCK)
		if (erase_blank(o)) {
			phase2_give_up(re, "erasing the settings partition failed");
			return 0;
		}
	for (u32 o = re; o < b; o += FM_BLOCK)
		if (area_write(o, o - re, jlen)) {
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
	look_other(NULL);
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
			 "       flash_map upgrade plan|run IMAGE [--go] [--replace-other] [--no-settings] [--remove-image]\n"
			 "                 [--background] [--json]\n"
			 "       flash_map start plan|run [--go] --settings own|today [--background] [--json]\n"
			 "       flash_map layout plan|run [--go] (--boundary KIB | --factory | --single) [--background] [--json]\n"
			 "       flash_map backup [--part all|uboot_env|uboot|image0|image1] [--raw] [--plan|--sums --json]\n"
			 "       flash_map preinit | finish\n"
			 "       flash_map status [--json]\n"
			 "  copy: writes the running firmware into the other slot, with its settings. upgrade: the same with the firmware\n"
			 "  of an image file; the module works on meanwhile. Neither changes which slot starts.\n"
			 "  start: the other slot starts from the next boot on: with the settings it has (own), or with those of now\n"
			 "  (today), which are written into it, and the module restarts.\n"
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
		io_write_str(2, "flash_map: a command is needed: show, copy, upgrade, start, layout, backup, preinit or status\n");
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
	if (str_eq(verb, "copy") || str_eq(verb, "layout") || str_eq(verb, "start") || str_eq(verb, "upgrade")) {
		sub = argc > 2 ? argv[2] : NULL;
		if (!str_eq(sub, "plan") && !str_eq(sub, "run")) return bad("copy, upgrade, start and layout take plan or run, not", sub ? sub : "");
		i = 3;
	} else if (!str_eq(verb, "show") && !str_eq(verb, "backup") && !str_eq(verb, "preinit") && !str_eq(verb, "status") &&
		   !str_eq(verb, "finish")) {
		return bad(verb[0] == '-' ? "a command first, not" : "unknown command", verb);
	}
	bool go = false, bg = false, settings = true, single = false, factory = false, raw = false, plan = false, sums = false;
	u32 kib = 0;
	bool have_b = false;
	const char *part = "all", *with = NULL, *image = NULL;
	bool replace = false, drop = false;
	if (str_eq(verb, "upgrade")) {
		if (i >= argc || argv[i][0] == '-') return bad("upgrade needs the image file after plan or run, not", i < argc ? argv[i] : "");
		image = argv[i++];
	}
	for (; i < argc; i++) {
		const char *a = argv[i];
		if (str_eq(a, "--json")) g_json = true;
		else if (str_eq(a, "--go") && sub) go = true;
		else if (str_eq(a, "--background") && sub) bg = true;
		else if (str_eq(a, "--replace-other") && image) replace = true;
		else if (str_eq(a, "--remove-image") && image) drop = true;
		else if (str_eq(a, "--settings") && str_eq(verb, "start") && i + 1 < argc) with = argv[++i];
		else if (str_eq(a, "--no-settings") && (image || str_eq(verb, "copy"))) settings = false;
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
	if (str_eq(verb, "finish")) return cmd_finish();
	if (str_eq(verb, "backup")) {
		if ((plan || sums) && !g_json) return bad("--plan and --sums answer in JSON: add", "--json");
		if (plan && sums) return bad("one of --plan and --sums, not both:", "--sums");
		if (g_json && !plan && !sums) return bad("the archive is binary; --json goes with --plan or --sums, not alone:", "--json");
		return cmd_backup(part, raw, plan, sums);
	}
	if (str_eq(verb, "start")) {
		if (!str_eq(with, "own") && !str_eq(with, "today")) return bad("start needs --settings own or today, not", with ? with : "nothing");
		if (bg && str_eq(with, "own")) return bad("this is done at once; it takes no", "--background");
		return cmd_start(str_eq(sub, "run"), str_eq(with, "today"), bg);
	}
	if (str_eq(verb, "copy") || image) return cmd_write(image, str_eq(sub, "run"), settings, replace, drop, bg);
	/* layout */
	if ((int)single + (int)factory + (int)have_b != 1) {
		io_write_str(2, "flash_map: layout needs exactly one of --boundary KIB, --factory, --single\n");
		return usage_fd(2);
	}
	u32 b = factory ? FM_FACTORY_B : kib * 1024u;
	return cmd_layout(str_eq(sub, "run"), single, b, bg);
}
