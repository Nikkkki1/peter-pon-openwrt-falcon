/* SPDX-License-Identifier: GPL-2.0-only */
#include "ft.h"
#include "fh.h"
#include "omng_status.h"
#include "omng_env.h"
#include "omng_envguard.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "slog/slog.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <sys/sysmacros.h>

#ifdef FT_SANDBOX
#define FT_ROOT "."
#define FT_ENV_CFG "etc/fw_env.config"
#define FT_ENV_LOCK "var/lock/fw_printenv.lock"
#else
#define FT_ROOT ""
#define FT_ENV_CFG NULL
#define FT_ENV_LOCK NULL
#endif
#ifndef FLASH_TEST_MTD_WRITE
#define FLASH_TEST_MTD_WRITE 0
#endif

static char mtd_buf[4096], cmd_buf[4096], mounts_buf[32768], st_buf[2048], line[128];
static char out[32768];
static u8 blk_a[FT_BLOCK], blk_b[FT_BLOCK];
static struct ft_facts F;
static struct ft_run R;
static volatile sig_atomic_t g_stop;
static bool g_json;
static int g_lockfd = -1;

/* ============================================================================================== the env */
struct envr {
	bool ok;
	char why[160];
};

static int env_open(struct omng_uenv *x, bool writer)
{
	u32 fl = 0;
#ifdef FT_SANDBOX
	fl |= UENV_FORCE_BOOLEAN;
#else
	if (writer) fl |= UENV_ALLOW_MTD_WRITE;
#endif
	return omng_uenv_open(x, FT_ENV_CFG, FT_ENV_LOCK, fl, writer, 10000, "flash_test");
}

/* the facts the decision needs, read-only */
static void env_facts(struct ft_facts *f)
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
	int v = omng_uenv_safety(&x, why, sizeof why);
	if (v != OMNG_ENVSAFE_OK) {
		strlcpy(f->env_why, why, sizeof f->env_why);
	} else {
		const char *c = uenv_getvar(&x.e, "committed_image");
		f->committed = str_eq(c, "0") ? 0 : str_eq(c, "1") ? 1 : -1;
		for (int s = 0; s < 2; s++) {
			const char *val = uenv_getvar(&x.e, s ? "image1_is_valid" : "image0_is_valid");
			f->valid[s] = str_eq(val, "0") ? 0 : str_eq(val, "1") ? 1 : -1;
		}
		const char *b = uenv_getvar(&x.e, "flash_bad");
		if (b && b[0]) {
			f->flash_bad_present = true;
			strlcpy(f->flash_bad, b, sizeof f->flash_bad);
		}
		f->env_read = true;
	}
	omng_uenv_release(&x);
}

/* ONE transaction of flash_test's own variables, then a fresh read: every value as asked */
static bool own_var(const char *n)
{
	return str_eq(n, "image0_is_valid") || str_eq(n, "image1_is_valid") || str_eq(n, "flash_bad");
}

static int env_write(const char *const *names, const char *const *values, u32 n, char *why, u32 cap)
{
	struct omng_uenv x = { .mem = NULL };
	for (u32 i = 0; i < n; i++)
		if (!own_var(names[i]) || omng_env_protected(names[i])) {
			snprintf(why, cap, "refusing to write %s", names[i]);
			return -EPERM;
		}
	int r = env_open(&x, true);
	if (r) {
		snprintf(why, cap, "the boot loader settings cannot be opened (error %d)", r);
		omng_uenv_release(&x);
		return r;
	}
	if (x.e.cfg.ndev && x.e.cfg.dev[0].is_chr) {
		int g = omng_mtd_guard_dev(x.e.cfg.dev[0].path, true, FLASH_TEST_MTD_WRITE, false, NULL);
		if (!g && x.e.cfg.ndev > 1)
			g = omng_mtd_guard_dev(x.e.cfg.dev[1].path, x.e.cfg.dev[1].is_chr, FLASH_TEST_MTD_WRITE, false, NULL);
		if (g) {
			snprintf(why, cap, "the boot loader settings may not be written by this program (guard %d)", g);
			omng_uenv_release(&x);
			return -EPERM;
		}
	}
	bool written = false;
	r = omng_uenv_setvars(&x, names, values, n, &written, why, cap);
	omng_uenv_release(&x);
	if (r) {
		if (!why[0]) snprintf(why, cap, "the boot loader settings were not written (error %d)", r);
		return r;
	}
	/* read back through a fresh open, as U-Boot's next read will select */
	r = env_open(&x, false);
	if (r) {
		snprintf(why, cap, "the boot loader settings cannot be read back (error %d)", r);
		omng_uenv_release(&x);
		return r;
	}
	for (u32 i = 0; i < n && !r; i++) {
		const char *v = uenv_getvar(&x.e, names[i]);
		if (!str_eq(v ? v : "", values[i])) {
			snprintf(why, cap, "the boot loader setting %s did not read back", names[i]);
			r = -EIO;
		}
	}
	omng_uenv_release(&x);
	return r;
}

/* ============================================================================================== the door */
static long door_read(const char *name, char *buf, size_t cap)
{
	char p[128];
	snprintf(p, sizeof p, FT_ROOT FH_DIR "/%s", name);
	long r;
	for (u32 tries = 0;; tries++) {
		r = io_read_file(p, buf, cap);
		if (r != -EBUSY || tries >= FH_BUSY_RETRIES) return r;
		mono_sleep_ms(FH_BUSY_SLEEP_MS);
	}
}

static void door_caps(struct ft_part_caps *c, char *part, u32 cap)
{
	struct fh_status st;
	part[0] = 0;
	if (door_read("status", st_buf, sizeof st_buf) >= 0 && !fh_parse_status(st_buf, &st) && st.part_known) {
		strlcpy(part, st.part, cap);
		ft_part_caps(part, st.ecc_supported, st.latch_supported, c);
		return;
	}
	/* no door: spi-nor's own name, no ECC and no latch we can read */
	if (io_read_file(FT_ROOT FH_SPI_DEVS "/spi0.0/spi-nor/partname", line, sizeof line) > 0 && fh_parse_line(line, part, cap))
		ft_part_caps(part, false, false, c);
	else
		ft_part_caps(NULL, false, false, c);
}

/* ============================================================================================== the device */
struct dev {
	int fd;
	u32 base;                          /* the slot's absolute offset */
	u64 now;                           /* sandbox clock */
	u32 ops;                           /* mutating operations (+ env transactions) */
	u32 envn;
#ifdef FT_SANDBOX
	int prog_fd;
#endif
};
static struct dev D = { .fd = -1 };

#ifdef FT_SANDBOX
#define NF 32
static struct fault {
	char kind[16];
	u32 a, b;
} FL[NF];
static u32 nfl, cut_after, env_fail;

static void faults_load(void)
{
	static char fb[4096];
	if (io_read_file("ft_faults", fb, sizeof fb) < 0) return;
	for (char *p = fb; p && *p;) {
		char *nl = strchr(p, '\n');
		if (nl) *nl = 0;
		char k[16];
		unsigned a = 0, b = 0;
		int n = sscanf(p, "%15s %i %i", k, (int *)&a, (int *)&b);
		if (n >= 2) {
			if (!strcmp(k, "cut_after")) cut_after = a;
			else if (!strcmp(k, "env_fail")) env_fail = a;
			else if (nfl < NF) {
				strlcpy(FL[nfl].kind, k, sizeof FL[nfl].kind);
				FL[nfl].a = a;
				FL[nfl].b = b;
				nfl++;
			}
		}
		p = nl ? nl + 1 : NULL;
	}
}

static const struct fault *fault(const char *kind, u32 abs_block)
{
	for (u32 i = 0; i < nfl; i++)
		if (!strcmp(FL[i].kind, kind) && (FL[i].a & ~(FT_BLOCK - 1)) == abs_block) return &FL[i];
	return NULL;
}

static void op_done(void)
{
	D.ops++;
	if (cut_after && D.ops >= cut_after) _exit(99);           /* the power cut: nothing after this operation happens */
}

static u32 redirect(u32 abs)                                   /* an address line that aliases block a onto block b */
{
	for (u32 i = 0; i < nfl; i++)
		if (!strcmp(FL[i].kind, "alias") && (abs & ~(FT_BLOCK - 1)) == FL[i].a) return FL[i].b + (abs & (FT_BLOCK - 1));
	return abs;
}

static int sb_erase(void *ctx, u32 off, u32 len)
{
	(void)ctx;
	u32 abs = redirect(D.base + off);
	const struct fault *s = fault("slow", abs);
	static u8 ff[FT_BLOCK];
	D.now += s ? s->b : 92;
	memset(ff, 0xff, FT_BLOCK);
	bool fail = fault("erase_fail", abs) != NULL;
	u32 n = fail ? len / 2 : len;                               /* a failed erase leaves the block half done */
	for (u32 i = 0; i < nfl; i++)
		if (!strcmp(FL[i].kind, "stuck0") && FL[i].a >= abs && FL[i].a < abs + n) ff[FL[i].a - abs] &= (u8)~(1u << FL[i].b);
	if (io_pwrite_all(D.fd, ff, n, abs) != (long)n) return -EIO;
	static u8 z[FT_UNITS_PER_BLK];
	memset(z, 0, sizeof z);
	if (io_pwrite_all(D.prog_fd, z, n / 16u, abs / 16u) != (long)(n / 16u)) return -EIO;
	op_done();
	return fail ? -EIO : 0;
}

static int sb_program(void *ctx, u32 off, const u8 *buf, u32 n)
{
	(void)ctx;
	u32 abs = redirect(D.base + off);
	const struct fault *s = fault("slow", abs);
	D.now += s ? s->b : 110;
	static u8 cur[FT_BLOCK], cnt[FT_UNITS_PER_BLK];
	if (n > FT_BLOCK || io_pread_full(D.fd, cur, n, abs) != (long)n) return -EIO;
	for (u32 i = 0; i < n; i++) cur[i] &= buf[i];                /* NOR: a program clears bits only */
	for (u32 i = 0; i < nfl; i++)
		if (!strcmp(FL[i].kind, "stuck1") && FL[i].a >= abs && FL[i].a < abs + n) cur[FL[i].a - abs] |= (u8)(1u << FL[i].b);
		else if (!strcmp(FL[i].kind, "stuck0") && FL[i].a >= abs && FL[i].a < abs + n)
			cur[FL[i].a - abs] &= (u8)~(1u << FL[i].b);
	bool fail = fault("prog_fail", abs) != NULL;
	if (fail) cur[n / 2] |= 0x01;                               /* the failed page: one bit left unprogrammed */
	if (io_pwrite_all(D.fd, cur, n, abs) != (long)n) return -EIO;
	if (io_pread_full(D.prog_fd, cnt, n / 16u, abs / 16u) != (long)(n / 16u)) return -EIO;
	for (u32 u = 0; u < n / 16u; u++) if (cnt[u] < 255) cnt[u]++;
	if (io_pwrite_all(D.prog_fd, cnt, n / 16u, abs / 16u) != (long)(n / 16u)) return -EIO;
	op_done();
	return fail ? -EIO : 0;
}

static int sb_read(void *ctx, u32 off, u8 *buf, u32 n)
{
	(void)ctx;
	u32 abs = redirect(D.base + off);
	if (fault("read_fail", abs)) return -EIO;
	return io_pread_full(D.fd, buf, n, abs) == (long)n ? 0 : -EIO;
}

static int sb_eccsr(void *ctx, u32 unit, u8 *o, u32 n)
{
	(void)ctx;
	if (!R.caps.ecc) return -EOPNOTSUPP;
	u32 abs = redirect(FT_ECC_MIN + unit * 16u);
	if (io_pread_full(D.prog_fd, o, n, abs / 16u) != (long)n) return -EIO;
	for (u32 u = 0; u < n; u++) {
		u8 c = o[u];
		o[u] = c > 1 ? FH_ECCDI : 0;
		for (u32 i = 0; i < nfl; i++)
			if (!strcmp(FL[i].kind, "ecc") && FL[i].a / 16u == abs / 16u + u && c == 1) o[u] |= FH_EECCD;
	}
	return 0;
}

static u32 last_abs;
static int sb_latch(void *ctx)
{
	(void)ctx;
	if (!R.caps.latch) return -EOPNOTSUPP;
	return fault("latch", last_abs) ? 1 : 0;
}

static int sb_erase_t(void *ctx, u32 off, u32 len) { last_abs = redirect(D.base + off); return sb_erase(ctx, off, len); }
static int sb_program_t(void *ctx, u32 off, const u8 *b, u32 n) { last_abs = redirect(D.base + off); return sb_program(ctx, off, b, n); }

static u64 sb_now(void *ctx)
{
	(void)ctx;
	return D.now;
}
#endif

/* ---- the real device (the o32 MTD ABI: lib/mtd) ---- */
#ifndef FT_SANDBOX
static int hw_erase(void *ctx, u32 off, u32 len)
{
	(void)ctx;
	return mtd_erase(D.fd, off, len, false);       /* never unlocks: dev_open refused a slot with a locked block (OMNG_FR_LOCKED) */
}

static int hw_program(void *ctx, u32 off, const u8 *buf, u32 n)
{
	(void)ctx;
	long w = io_pwrite_all(D.fd, buf, n, off);
	return w == (long)n ? 0 : w < 0 ? (int)w : -EIO;
}

static int hw_read(void *ctx, u32 off, u8 *buf, u32 n)
{
	(void)ctx;
	long r = io_pread_full(D.fd, buf, n, off);
	return r == (long)n ? 0 : r < 0 ? (int)r : -EIO;
}

/* the door's eccsr, streamed: a unit whose status the door cannot read (-EIO) is 0xFF */
static int hw_eccsr(void *ctx, u32 unit, u8 *o, u32 n)
{
	(void)ctx;
	int fd = open(FH_DIR "/eccsr", O_RDONLY | O_CLOEXEC | O_LARGEFILE);
	if (fd < 0) return errno == EOPNOTSUPP ? -EOPNOTSUPP : -errno;
	u32 got = 0, tries = 0;
	int ret = 0;
	while (got < n) {
		long r = pread(fd, o + got, n - got, (off_t)(unit + got));
		if (r < 0) r = -errno;
		if (r == -EINTR) continue;
		if (r == -EBUSY && tries++ < FH_BUSY_RETRIES) {
			mono_sleep_ms(FH_BUSY_SLEEP_MS);
			continue;
		}
		tries = 0;
		if (r == -EIO) {
			o[got++] = 0xff;
			continue;
		}
		if (r <= 0) {
			ret = r == 0 ? -EIO : (int)r;
			break;
		}
		got += (u32)r;
	}
	close(fd);
	return ret;
}

static int hw_latch(void *ctx)
{
	(void)ctx;
	struct fh_status st;
	if (door_read("status", st_buf, sizeof st_buf) < 0 || fh_parse_status(st_buf, &st)) return -EIO;
	if (!st.latch_supported) return -EOPNOTSUPP;
	return st.p_err == 1 || st.e_err == 1;
}

static u64 hw_now(void *ctx)
{
	(void)ctx;
	return mono_ms();
}
#endif

static int env_set_op(void *ctx, const char *const *names, const char *const *values, u32 n, char *why, u32 cap)
{
	(void)ctx;
	why[0] = 0;
#ifdef FT_SANDBOX
	if (env_fail && ++D.envn == env_fail) {
		snprintf(why, cap, "injected env failure");
		return -EIO;
	}
#endif
	int r = env_write(names, values, n, why, cap);
#ifdef FT_SANDBOX
	if (!r) op_done();
#endif
	return r;
}

static bool stop_op(void *ctx)
{
	(void)ctx;
	return g_stop != 0;
}

/* ============================================================================================== the status file */
static u32 g_prog_calls;
static u8 g_last_phase = 0xff;

static void render(strbuf *sb, bool go)
{
	struct ft_doc_in d = { &R, &F, go, ft_estimate_s(&R.caps, R.t.blocks, R.npat) };
	sb_init(sb, out, sizeof out);
	if (g_json) {
		omng_env_open(sb, "flash_test", "omci-utils-ng flash_test " FT_VERSION, getpid());
		sb_puts(sb, ",\"flash_test\":");
		ft_render(sb, &d);
		omng_env_close(sb, 0, (u32)(mono_ms() / 1000u));
	} else {
		ft_render_text(sb, &d);
	}
}

static void status_write(void)
{
	static char doc[32768];
	strbuf sb;
	struct ft_doc_in d = { &R, &F, true, ft_estimate_s(&R.caps, R.t.blocks, R.npat) };
	sb_init(&sb, doc, sizeof doc);
	omng_env_open(&sb, "flash_test", "omci-utils-ng flash_test " FT_VERSION, getpid());
	sb_puts(&sb, ",\"flash_test\":");
	ft_render(&sb, &d);
	omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	if (!sb_ok(&sb)) return;
	mkdir(FT_ROOT "/var/run/omci-ng", 0755);
	io_replace_file(FT_ROOT FT_STATUS_PATH, sb.buf, sb.len, 0644);
}

static void progress_op(void *ctx, const struct ft_run *r)
{
	(void)ctx;
	if (r->phase != g_last_phase || ++g_prog_calls % 16u == 0) {
		g_last_phase = r->phase;
		status_write();
	}
}

/* ============================================================================================== the facts */
static void gather(void)
{
	memset(&F, 0, sizeof F);
	F.committed = F.valid[0] = F.valid[1] = -1;
	ft_rows_set(&F, mtd_rows_load(FT_ROOT, F.m, FT_MTD_MAX, mtd_buf, sizeof mtd_buf));
	if (io_read_file(FT_ROOT "/proc/cmdline", cmd_buf, sizeof cmd_buf) >= 0) {
		F.cmdline_read = true;
		ft_parse_cmdline(cmd_buf, &F);
	}
	if (io_read_file(FT_ROOT "/proc/mounts", mounts_buf, sizeof mounts_buf) >= 0) {
		F.mounts_read = true;
		F.root_flash = ft_root_is_flash(mounts_buf);
	}
	env_facts(&F);
}

/* open the slot device and prove it is the partition examined */
static int dev_open(void)
{
	char p[64];
#ifdef FT_SANDBOX
	(void)p;
	D.fd = open("flash.img", O_RDWR | O_CLOEXEC);
	D.prog_fd = open("flash.prog", O_RDWR | O_CLOEXEC);
	if (D.fd < 0 || D.prog_fd < 0) return OMNG_FR_DEVICE;
	D.base = (u32)R.t.off;
	return 0;
#else
	bool del;
	char exe[160];
	long xl = readlink("/proc/self/exe", exe, sizeof exe - 1);
	if (!FLASH_TEST_MTD_WRITE || xl < 0) return OMNG_FR_DEVICE;
	exe[xl] = 0;
	if (!omng_exe_is(exe, OMNG_PROGRAM_PATH, false, &del)) return OMNG_FR_DEVICE;
	snprintf(p, sizeof p, "/dev/mtd%d", (int)R.t.mtd);
	D.fd = open(p, O_RDWR | O_CLOEXEC | O_LARGEFILE);
	if (D.fd < 0) return OMNG_FR_DEVICE;
	struct stat st;
	struct mtdio_info mi;
	if (fstat(D.fd, &st) || !S_ISCHR(st.st_mode) || major(st.st_rdev) != 90 || minor(st.st_rdev) != (unsigned)(2 * R.t.mtd))
		return OMNG_FR_DEVICE;
	if (ioctl(D.fd, MTDIO_GETINFO, &mi) < 0 || mi.type != MTDIO_NORFLASH || mi.size != R.t.size || mi.erasesize != FT_BLOCK)
		return OMNG_FR_DEVICE;
	/* the offset again, now that the device is open (the partition table could have changed since the decision) */
	snprintf(p, sizeof p, "/sys/class/mtd/mtd%d/offset", (int)R.t.mtd);
	s64 off;
	if (io_read_file(p, line, sizeof line) <= 0 || parse_s64(line, NULL, 10, &off) || (u64)off != R.t.off) return OMNG_FR_DEVICE;
	struct mtdio_erase ei = { 0, (u32)R.t.size };
	int lk = ioctl(D.fd, MTDIO_ISLOCKED, &ei);
	if (lk > 0) return OMNG_FR_LOCKED;
	D.base = (u32)R.t.off;
	return 0;
#endif
}

/* ============================================================================================== main */
static int usage_fd(int fd);
static int usage(void) { return usage_fd(2); }
static int bad(const char *what, const char *arg)
{
	dprintf(2, "flash_test: %s '%s'\n", what, arg);
	return usage();
}
static int usage_fd(int fd)
{
	io_write_str(fd, "usage: flash_test plan [--slot free|0|1] [--patterns quick|full|LIST] [--json]\n"
			"       flash_test run --go [--slot free|0|1] [--patterns …] [--seed N] [--background] [--json]\n"
			"       flash_test status [--json]\n"
			"  erases and tests the flash slot the module is NOT running from; the slot is marked not bootable first\n"
			"  and ends erased. A slot with a failing block is retired (flash_bad) and never written again.\n"
			"  patterns: quick = 00; full = 55,aa,addr,prng (default); or a list of 00,55,aa,addr,prng\n"
			"  exit: plan 0 may test / 3 refused; run 0 passed, 1 failed (retired), 2 error, 3 refused;\n"
			"        status 0 finished, 4 running, 5 died while running, 1 none\n");
	return 2;
}

static void on_sig(int s)
{
	(void)s;
	g_stop = 1;
}

static int emit(bool go)
{
	strbuf sb;
	render(&sb, go);
	if (!sb_ok(&sb) || io_write_all(1, sb.buf, sb.len) != (long)sb.len) return -1;
	return 0;
}

static int cmd_status(void)
{
	static char doc[32768];
	long n = io_read_file(FT_ROOT FT_STATUS_PATH, doc, sizeof doc);
	if (n < 0) {
		if (g_json) io_write_str(1, "null\n");
		else io_write_str(1, "no flash test has run since the module started\n");
		return 1;
	}
	int fd = open(FT_ROOT FT_LOCK_PATH, O_RDONLY | O_CLOEXEC);
	bool held = false;
	if (fd >= 0) {
		held = flock(fd, LOCK_SH | LOCK_NB) < 0 && errno == EWOULDBLOCK;
		close(fd);
	}
	bool says_running = strstr(doc, "\"state\":\"running\"") != NULL;
	io_write_all(1, doc, (size_t)n);
	/* `omng flash_map`'s jobs hold this lock too (one flash job at a time): held while the document says finished = another
	 * job runs, this test's result stands */
	if (held && says_running) return 4;
	return says_running && !held ? 5 : 0;
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	const char *verb = argc > 1 ? argv[1] : NULL;
	const char *slot_s = "free", *pat_s = "full";
	bool go = false, bg = false;
	u32 seed = 0;
	bool seed_set = false;
	if (verb && (str_eq(verb, "--help") || str_eq(verb, "-h") || str_eq(verb, "help"))) {
		usage_fd(1);
		return 0;
	}
	if (!verb) {
		io_write_str(2, "flash_test: a command is needed: plan, run or status\n");
		return usage();
	}
	if (!str_eq(verb, "plan") && !str_eq(verb, "run") && !str_eq(verb, "status"))
		return bad(verb[0] == '-' ? "a command first (plan, run, status), not" : "unknown command", verb);
	for (int i = 2; i < argc; i++) {
		if (str_eq(argv[i], "--json")) g_json = true;
		else if (str_eq(argv[i], "--go")) go = true;
		else if (str_eq(argv[i], "--background")) bg = true;
		else if (str_eq(argv[i], "--slot") && i + 1 < argc) slot_s = argv[++i];
		else if (str_eq(argv[i], "--patterns") && i + 1 < argc) pat_s = argv[++i];
		else if (str_eq(argv[i], "--seed") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 0, &seed)) return bad("--seed takes a number, not", argv[i]);
			seed_set = true;
		} else if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_fd(1);
			return 0;
		} else return bad(argv[i][0] == '-' ? "unknown option (or it needs a value)" : "unexpected argument", argv[i]);
	}
#ifdef FT_SANDBOX
	slog_set_socket("dev/log");
	slog_set_kmsg(NULL);
	faults_load();
#endif
	slog_open("flash_test", SLOG_PID, LOG_DAEMON);
	if (str_eq(verb, "status")) {
		if (go || bg) return bad("status takes no", go ? "--go" : "--background");
		return cmd_status();
	}
	if (str_eq(verb, "plan") && (go || bg)) return bad("plan never writes; it takes no", go ? "--go" : "--background");
	if (str_eq(verb, "run") && !go) {
		io_write_str(2, "flash_test: nothing was written; add --go to erase and test the slot\n");
		return 2;
	}
	s32 want = str_eq(slot_s, "free") ? FT_WANT_FREE : str_eq(slot_s, "0") ? 0 : str_eq(slot_s, "1") ? 1 : -1;
	if (want < 0) return bad("--slot is free, 0 or 1, not", slot_s);

	memset(&R, 0, sizeof R);
	if (ft_patterns_parse(pat_s, R.pat, &R.npat)) return bad("--patterns is quick, full or a list of 00,55,aa,addr,prng, not",
								 pat_s);
	if (!seed_set) {
#ifdef FT_SANDBOX
		seed = 0x5eed1234u;
#else
		if (io_random(&seed, sizeof seed)) seed = (u32)mono_us();
#endif
	}
	R.seed = seed;
	char part[32];
	door_caps(&R.caps, part, sizeof part);
	gather();
	ft_decide(&F, want, &R.t);
	if (!R.caps.known) R.t.refuse |= OMNG_FR_PART_LIMITS;   /* a part whose limits we lack is named and never tested */
	R.flash_bad_old = F.flash_bad_present ? F.flash_bad : NULL;

	if (str_eq(verb, "plan")) {
		if (emit(false)) return 2;
		return R.t.refuse ? 3 : 0;
	}

	/* run: one test at a time */
	mkdir(FT_ROOT "/var/lock", 0755);
	g_lockfd = open(FT_ROOT FT_LOCK_PATH, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
	if (g_lockfd < 0 || flock(g_lockfd, LOCK_EX | LOCK_NB) < 0) R.t.refuse |= OMNG_FR_BUSY;
	if (!R.t.refuse) R.t.refuse |= (u32)dev_open();
	if (R.t.refuse) {
		R.state = FT_S_REFUSED;
		emit(true);
		slog(LOG_NOTICE, "flash test of image%d refused", (int)R.t.slot);
		return 3;
	}
	R.state = FT_S_RUNNING;
	status_write();
	slog(LOG_NOTICE, "flash test of image%d (mtd%d) started: the slot is marked not bootable, then erased and tested",
	     (int)R.t.slot, (int)R.t.mtd);
	if (bg) {
		pid_t pid = fork();
		if (pid < 0) return 2;
		if (pid > 0) {
			/* the child holds the lock (the same open file); this process only reports the start */
			close(g_lockfd);
			emit(true);
			return 0;
		}
		setsid();
		int nul = open("/dev/null", O_RDWR | O_CLOEXEC);
		if (nul >= 0) {
			dup2(nul, 0);
			dup2(nul, 1);
			dup2(nul, 2);
			if (nul > 2) close(nul);
		}
	}
	signal(SIGTERM, on_sig);
	signal(SIGINT, on_sig);
	signal(SIGHUP, bg ? SIG_IGN : on_sig);

#ifdef FT_SANDBOX
	struct ft_ops o = { &D, sb_erase_t, sb_program_t, sb_read, sb_eccsr, sb_latch, env_set_op, sb_now, stop_op, progress_op };
#else
	struct ft_ops o = { &D, hw_erase, hw_program, hw_read, hw_eccsr, hw_latch, env_set_op, hw_now, stop_op, progress_op };
#endif
	ft_engine(&R, &o, blk_a, blk_b);
	status_write();
	u32 list[1];
	u32 nf = ft_failing_blocks(&R, list, 1);
	if (R.errors & FT_E_ENV_INVALIDATE)
		slog(LOG_ERR, "flash test of image%d not started: %s", (int)R.t.slot, R.env_why);
	else if (nf && R.retired)
		slog(LOG_ERR, "flash test of image%d: %u blocks failed; the slot is retired (flash_bad=%s)", (int)R.t.slot, nf,
		     R.flash_bad_new);
	else if (nf)
		slog(LOG_ERR, "flash test of image%d: %u blocks failed, but the slot could not be retired: %s", (int)R.t.slot, nf,
		     R.env_why);
	else if (R.state == FT_S_INTERRUPTED)
		slog(LOG_WARNING, "flash test of image%d interrupted; the slot holds test data and is not bootable", (int)R.t.slot);
	else
		slog(LOG_NOTICE, "flash test of image%d passed: all %u blocks; the slot is erased and not bootable", (int)R.t.slot,
		     R.t.blocks);
	if (!bg && emit(true)) R.errors |= FT_E_OUTPUT;
	return ft_exit_code(&R);
}
