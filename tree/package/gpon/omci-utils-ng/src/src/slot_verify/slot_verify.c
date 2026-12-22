/* SPDX-License-Identifier: GPL-2.0-only */
#include "sv.h"
#include "si.h"
#include "ft.h"
#include "fh.h"
#include "omng_status.h"
#include "omng_env.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "uenv/uenv.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

#ifdef SV_SANDBOX
#define SV_ROOT "."
#define SV_ENV_CFG "etc/fw_env.config"
#define SV_ENV_LOCK "var/lock/fw_printenv.lock"
#else
#define SV_ROOT ""
#define SV_ENV_CFG NULL
#define SV_ENV_LOCK NULL
#endif

static char mtd_buf[4096], cmd_buf[4096], mounts_buf[16384], line[128], st_buf[2048];
static struct ft_facts F;
static struct sv_run R;
static struct si S;
static u8 cmp_a[65536], cmp_b[65536];


static int usage_fd(int fd);
static int usage(void) { return usage_fd(2); }
static int bad(const char *what, const char *arg)
{
	dprintf(2, "slot_verify: %s '%s'\n", what, arg);
	return usage();
}
static int usage_fd(int fd)
{
	io_write_str(fd, "usage: slot_verify [--slot running|free|0|1] [--compare FILE] [--no-ecc] [--timeout-ms MS] [--json]\n"
			"  checks a flash slot without writing anything: the kernel's checksum, every file of the root file system,\n"
			"  the flash chip's own error status, and (with --compare) the bytes against the firmware file\n"
			"  exit 0 intact, 1 damaged / empty / no image, 2 not complete or usage\n");
	return 2;
}

static void gather(void)
{
	memset(&F, 0, sizeof F);
	F.committed = F.valid[0] = F.valid[1] = -1;
	ft_rows_set(&F, mtd_rows_load(SV_ROOT, F.m, FT_MTD_MAX, mtd_buf, sizeof mtd_buf));
	if (io_read_file(SV_ROOT "/proc/cmdline", cmd_buf, sizeof cmd_buf) >= 0) {
		F.cmdline_read = true;
		ft_parse_cmdline(cmd_buf, &F);
	}
	if (io_read_file(SV_ROOT "/proc/mounts", mounts_buf, sizeof mounts_buf) >= 0) {
		F.mounts_read = true;
		F.root_flash = ft_root_is_flash(mounts_buf);
	}
	struct omng_uenv x = { .mem = NULL };
	u32 fl = 0;
#ifdef SV_SANDBOX
	fl |= UENV_FORCE_BOOLEAN;
#endif
	if (!omng_uenv_open(&x, SV_ENV_CFG, SV_ENV_LOCK, fl, false, 10000, "slot_verify")) {
		const char *c = uenv_getvar(&x.e, "committed_image");
		F.committed = str_eq(c, "0") ? 0 : str_eq(c, "1") ? 1 : -1;
		for (int s = 0; s < 2; s++) {
			const char *v = uenv_getvar(&x.e, s ? "image1_is_valid" : "image0_is_valid");
			F.valid[s] = str_eq(v, "0") ? 0 : str_eq(v, "1") ? 1 : -1;
		}
		const char *b = uenv_getvar(&x.e, "flash_bad");
		if (b && b[0]) {
			F.flash_bad_present = true;
			strlcpy(F.flash_bad, b, sizeof F.flash_bad);
		}
		F.env_read = true;
	}
	omng_uenv_release(&x);
}

/* the slot's mtd: running / free from the booted slot (flash_test's three-way rule), N from the flash map */
static int resolve(const char *want)
{
	struct ft_target t;
	ft_decide(&F, FT_WANT_FREE, &t);
	s32 slot = -1;
	if (str_eq(want, "running")) slot = t.booted;
	else if (str_eq(want, "free")) slot = t.booted >= 0 ? 1 - t.booted : -1;
	else if (str_eq(want, "0")) slot = 0;
	else if (str_eq(want, "1")) slot = 1;
	if (slot < 0) return -1;
	/* the slots where U-Boot's table on the command line puts them (`omng flash_map layout` moves the boundary; the
	 * single-slot layout has image0 only, to the end of the flash) */
	u64 b = F.mtdparts[0] ? ft_boundary(F.mtdparts) : FT_SLOT1_OFF;
	if (slot == 1 && b >= FT_FLASH_END) return -1;
	u64 off = slot ? b : FT_SLOT0_OFF, size = slot ? FT_FLASH_END - b : b - FT_SLOT0_OFF;
	for (u32 i = 0; i < F.nm; i++) {
		const struct mtd_row *m = &F.m[i];
		char nm[8] = "image0";
		nm[5] = (char)('0' + slot);
		if (m->offset != (s64)off || m->size != size || (!str_eq(m->name, "linux") && !str_eq(m->name, nm))) continue;
		R.slot = slot;
		R.mtd = (s32)m->idx;
		R.slot_off = off;
		R.slot_size = size;
		R.booted = t.booted == slot;
		R.committed_known = F.committed == 0 || F.committed == 1;
		R.committed = F.committed == slot;
		R.valid_known = F.valid[slot] == 0 || F.valid[slot] == 1;
		R.valid = F.valid[slot] == 1;
		R.retired = F.flash_bad_present && ft_bad_names(F.flash_bad, slot);
		snprintf(R.dev, sizeof R.dev, "/dev/mtd%u", m->idx);
		return 0;
	}
	return -1;
}

/* the part, from the door (no door: spi-nor's name, no ECC) */
static void part(void)
{
	struct fh_status st;
	if (io_read_file(SV_ROOT FH_DIR "/status", st_buf, sizeof st_buf) >= 0 && !fh_parse_status(st_buf, &st) && st.part_known) {
		strlcpy(R.part, st.part, sizeof R.part);
		R.part_ecc = R.ecc.supported = st.ecc_supported;
		return;
	}
	if (io_read_file(SV_ROOT FH_SPI_DEVS "/spi0.0/spi-nor/partname", line, sizeof line) > 0)
		fh_parse_line(line, R.part, sizeof R.part);
}

/* the slot's ECC status through the door, streamed */
static void ecc_scan(u64 deadline)
{
	static u8 st[FH_READ_MAX];
	struct sv_ecc *e = &R.ecc;
	e->slot_off = R.slot_off;
	e->slot_size = R.slot_size;
	u64 k_end = R.slot_off + (S.have_uimage ? 64u + (u64)S.uimg.size : 0);
	u64 r_end = S.rootfs_type && S.rootfs_sized ? R.slot_off + S.rootfs_off + S.rootfs_bytes : k_end;
	e->r_end[SV_R_KERNEL] = k_end;
	e->r_end[SV_R_ROOTFS] = r_end > k_end ? r_end : k_end;
	e->r_end[SV_R_REST] = R.slot_off + R.slot_size;
	int fd = open(SV_ROOT FH_DIR "/eccsr", O_RDONLY | O_CLOEXEC | O_LARGEFILE);
	if (fd < 0) return;
	e->scanned = true;
	u32 u = (u32)((R.slot_off - FH_ECC_MIN) / 16u), end = (u32)((R.slot_off + R.slot_size - FH_ECC_MIN) / 16u), tries = 0;
	while (u < end) {
		if (mono_ms() >= deadline) break;
		u32 want = end - u < FH_READ_MAX ? end - u : FH_READ_MAX;
		long r = pread(fd, st, want, (off_t)u);
		if (r < 0) r = -errno;
		if (r == -EINTR) continue;
		if (r == -EBUSY && tries++ < FH_BUSY_RETRIES) {
			mono_sleep_ms(FH_BUSY_SLEEP_MS);
			continue;
		}
		tries = 0;
		if (r == -EIO) {
			st[0] = 0xff;
			sv_ecc_feed(e, FH_ECC_MIN + (u64)u * 16u, st, 1);
			u++;
			continue;
		}
		if (r <= 0) break;
		if ((u32)r > want) r = want;
		sv_ecc_feed(e, FH_ECC_MIN + (u64)u * 16u, st, (u32)r);
		u += (u32)r;
	}
	e->done = u >= end;
	close(fd);
}

/* --compare: the slot's kernel + root file system against the file's first bytes, as a stream that stops at the first
 * difference. It runs BEFORE the kernel's CRC, the walk and the ECC scan (main): what it needs is the span, from the uImage
 * header and the root file system's superblock; the first read is the 64-byte uImage header alone, so another release (its
 * header differs: a time stamp, a CRC, a size) is answered after a few hundred bytes of the slot. Equal is every byte compared. */
static void compare(struct si_dev *d)
{
	int fd = open(R.cmp_file, O_RDONLY | O_CLOEXEC | O_LARGEFILE);
	if (fd < 0 || !S.rootfs_type || !S.rootfs_sized) {
		R.cmp_file_bad = fd < 0;
		if (fd >= 0) close(fd);
		return;
	}
	u64 n = S.rootfs_off + S.rootfs_bytes;
	s64 flen = lseek(fd, 0, SEEK_END);
	if (flen < (s64)64 || io_pread_full(fd, cmp_a, 4, 0) != 4 || cmp_a[0] != 0x27 || cmp_a[1] != 0x05 || cmp_a[2] != 0x19 ||
	    cmp_a[3] != 0x56) {
		R.cmp_file_bad = true;
		close(fd);
		return;
	}
	R.cmp_bytes = n;
	R.cmp_equal = true;
	if ((u64)flen < n) {                                 /* a shorter file: it differs where it ends */
		R.cmp_equal = false;
		R.cmp_first_diff = (u64)flen;
		n = (u64)flen;
	}
	u32 k;
	for (u64 o = 0; o < n; o += k) {
		k = o ? (u32)sizeof cmp_a : 64u;             /* the header first, then whole buffers */
		if (k > n - o) k = (u32)(n - o);
		if (io_pread_full(fd, cmp_a, k, (s64)o) != (long)k || si_dev_pread(d, cmp_b, k, o) != (long)k) {
			R.cmp_file_bad = true;
			close(fd);
			return;
		}
		if (memcmp(cmp_a, cmp_b, k)) {
			for (u32 i = 0; i < k; i++)
				if (cmp_a[i] != cmp_b[i]) {
					R.cmp_first_diff = o + i;
					break;
				}
			R.cmp_equal = false;
			break;
		}
	}
	R.cmp_done = true;
	close(fd);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	u64 t0 = mono_ms();
	const char *want = "running";
	bool json = false, ecc = true;
	u32 timeout_ms = 120000;
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--json")) json = true;
		else if (str_eq(argv[i], "--no-ecc")) ecc = false;
		else if (str_eq(argv[i], "--slot") && i + 1 < argc) want = argv[++i];
		else if (str_eq(argv[i], "--compare") && i + 1 < argc) R.cmp_file = argv[++i];
		else if (str_eq(argv[i], "--timeout-ms") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 10, &timeout_ms) || !timeout_ms)
				return bad("--timeout-ms takes milliseconds 1 or more, not", argv[i]);
		} else if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_fd(1);
			return 0;
		} else return bad(argv[i][0] == '-' ? "unknown option (or it needs a value)" : "unexpected argument", argv[i]);
	}
	if (!str_eq(want, "running") && !str_eq(want, "free") && !str_eq(want, "0") && !str_eq(want, "1"))
		return bad("--slot is running, free, 0 or 1, not", want);
	R.slot = R.mtd = -1;
	R.sb_crc = -1;
	R.s = &S;
	gather();
	if (resolve(want)) {
		io_write_str(2, "slot_verify: that flash slot cannot be found (the running slot is not known without doubt, or the"
				" flash map is not this module's)\n");
		return 2;
	}
	part();
	R.ecc.requested = ecc && R.ecc.supported;   /* the scan this run asks for: not with --no-ecc */

	u8 *m = mmap(NULL, SI_MEM_TOTAL, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) {
		io_write_str(2, "slot_verify: out of memory\n");
		return 2;
	}
	/* the decode cache: one whole LZMA extent (sv.h SV_CACHE_CAP; untouched pages cost nothing) */
	u8 *cache = mmap(NULL, SV_CACHE_CAP, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	struct si_mem mem = { m, m + SI_IN_CAP, m + SI_IN_CAP + SI_OUT_CAP, m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP,
			      m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP,
			      (char *)m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP + SI_ARENA_CAP,
			      cache == MAP_FAILED ? NULL : cache, cache == MAP_FAILED ? 0 : SV_CACHE_CAP };
	char path[48];
	snprintf(path, sizeof path, SV_ROOT "%s", R.dev);
	struct si_dev d = { open(path, O_RDONLY | O_CLOEXEC | O_LARGEFILE) };
	u64 deadline = t0 + timeout_ms;
	struct si_io io = { si_dev_pread, &d, 0, mono_ms, deadline };
	if (d.fd >= 0) {
		s64 sz = lseek(d.fd, 0, SEEK_END);
		io.size = sz > 0 ? (u64)sz : 0;
	}
	si_init(&S, &io, &mem);
	if (d.fd < 0) {
		si_error(&S, "open_failed");
	} else if (io.size != R.slot_size) {
		si_error(&S, "device_size");
	} else {
		void *fs;
		const struct si_fsops *ops;
		/* the uImage header and the root file system's superblock (a few hundred bytes), then --compare: a file that
		 * differs is answered there — the slot is not that image, its verdict is damaged whatever else holds, so the
		 * kernel's CRC, the walk and the ECC scan (megabytes of flash at SPI speed) are not run for it. Every other case
		 * runs every check, as before. */
		si_uimage_header(&S);
		bool open_ok = si_rootfs(&S, &fs, &ops) == 0;
		if (R.cmp_file) compare(&d);
		bool differs = R.cmp_done && !R.cmp_equal;
		if (!differs) si_uimage_crc(&S);
		if (open_ok) {
			if (str_eq(S.rootfs_type, "erofs") && S.rootfs_bs >= 2048u && S.rootfs_bs <= 65536u &&
			    !si_read(&S, S.rootfs_off, mem.in, S.rootfs_bs))
				R.sb_crc = sv_erofs_sb_crc(mem.in, S.rootfs_bs);
			if (!differs) {
				sv_walk_tree(&S, ops, fs, &R.w);
				R.walked = true;
			}
		}
		if (S.rootfs_type && S.rootfs_sized) {
			u8 h[8];
			R.overlay_off = R.slot_off + ((S.rootfs_off + S.rootfs_bytes + 0xffffu) & ~(u64)0xffffu);
			if (R.overlay_off < R.slot_off + R.slot_size && si_dev_pread(&d, h, 8, R.overlay_off - R.slot_off) == 8) {
				static const u8 ff[8] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
				if (h[0] == 0x19 && h[1] == 0x85) R.overlay_kind = "jffs2";
				else if (h[0] == 0xde && h[1] == 0xad && h[2] == 0xc0 && h[3] == 0xde) R.overlay_kind = "jffs2_new";
				else if (!memcmp(h, ff, 8)) R.overlay_kind = "erased";
				else R.overlay_kind = "other";
			} else {
				R.overlay_off = 0;
			}
		}
		if (R.ecc.requested && !differs) ecc_scan(deadline);
	}
	if (d.fd >= 0) close(d.fd);
	R.cost_ms = (u32)(mono_ms() - t0);

	strbuf sb;
	sb_init(&sb, mem.json, SI_JSON_CAP);
	if (json) {
		omng_env_open(&sb, "slot_verify", "omci-utils-ng slot_verify " SV_VERSION, getpid());
		sb_puts(&sb, ",\"slot_verify\":");
		sv_render(&sb, &R);
		omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	} else {
		sv_render_text(&sb, &R);
	}
	if (!sb_ok(&sb) || io_write_all(1, sb.buf, sb.len) != (long)sb.len) return 2;
	return sv_exit_code(&R);
}
