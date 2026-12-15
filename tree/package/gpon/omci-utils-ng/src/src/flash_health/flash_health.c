/* SPDX-License-Identifier: GPL-2.0-only */
#include "fh.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>

/* every path the program opens: the real ones; the sandbox reads them under its working directory (a test tree) */
#ifdef FH_SANDBOX
#define FH_ROOT "."
#else
#define FH_ROOT ""
#endif

static char status_buf[2048];
static char uid_buf[256];
static char sfdp_buf[FH_SFDP_LEN + 1];
static char nor_dir[160];                      /* the spi-nor sysfs directory partname was read from ("" none) */
static char mounts_buf[32768];
static char mtd_buf[4096];
static char line_buf[256];
static u8 ecc_buf[FH_READ_MAX];
static char out[32768];
static struct fh_run run;
static struct mtd_row mtds[FH_MTD_MAX];

/* ---------------------------------------------------------------------------------- the I/O (real / sandbox split) */
#ifdef FH_SANDBOX
static struct {
	u32 status_busy, uid_busy, ecc_busy, sfdp_busy;
	u32 status_errno, uid_errno, ecc_errno, sfdp_errno;
	u32 neio;
	u32 eio_a[8], eio_b[8];
	u32 ecc_cap;
} F;

static void faults_load(void)
{
	static char fb[1024];
	F.ecc_cap = FH_READ_MAX;
	if (io_read_file("fh_faults", fb, sizeof fb) < 0) return;
	for (const char *p = fb; p && *p;) {
		const char *nl = strchr(p, '\n'), *e;
		u32 v = 0, w = 0;
		const char *sp = strchr(p, ' ');
		if (sp && (!nl || sp < nl) && !parse_u32(sp + 1, &e, 10, &v)) {
			u32 kn = (u32)(sp - p);
			if (kn == 11 && !strncmp(p, "status_busy", kn)) F.status_busy = v;
			else if (kn == 8 && !strncmp(p, "uid_busy", kn)) F.uid_busy = v;
			else if (kn == 8 && !strncmp(p, "ecc_busy", kn)) F.ecc_busy = v;
			else if (kn == 12 && !strncmp(p, "status_errno", kn)) F.status_errno = v;
			else if (kn == 9 && !strncmp(p, "uid_errno", kn)) F.uid_errno = v;
			else if (kn == 9 && !strncmp(p, "ecc_errno", kn)) F.ecc_errno = v;
			else if (kn == 9 && !strncmp(p, "sfdp_busy", kn)) F.sfdp_busy = v;
			else if (kn == 10 && !strncmp(p, "sfdp_errno", kn)) F.sfdp_errno = v;
			else if (kn == 7 && !strncmp(p, "ecc_cap", kn) && v > 0 && v <= FH_READ_MAX) F.ecc_cap = v;
			else if (kn == 3 && !strncmp(p, "eio", kn) && !parse_u32(e, &e, 10, &w) && w >= v && F.neio < 8) {
				F.eio_a[F.neio] = v;
				F.eio_b[F.neio++] = w;
			}
		}
		p = nl ? nl + 1 : NULL;
	}
}

static long read_status(char *buf, size_t cap)
{
	if (F.status_busy) { F.status_busy--; return -EBUSY; }
	if (F.status_errno) return -(long)F.status_errno;
	return io_read_file(FH_ROOT FH_DIR "/status", buf, cap);
}

static long read_uid(char *buf, size_t cap)
{
	if (F.uid_busy) { F.uid_busy--; return -EBUSY; }
	if (F.uid_errno) return -(long)F.uid_errno;
	return io_read_file(FH_ROOT FH_DIR "/unique_id", buf, cap);
}

static long read_sfdp(char *buf, size_t cap)
{
	if (F.sfdp_busy) { F.sfdp_busy--; return -EBUSY; }
	if (F.sfdp_errno) return -(long)F.sfdp_errno;
	return io_read_file(FH_ROOT FH_DIR "/sfdp", buf, cap);
}

/* the door's read(): the per-read cap, a short read before a unit that fails, -EIO at one */
static long ecc_pread(int fd, u8 *buf, u32 n, u32 unit)
{
	if (F.ecc_busy) { F.ecc_busy--; return -EBUSY; }
	if (F.ecc_errno) return -(long)F.ecc_errno;
	if (unit >= FH_UNITS) return 0;
	if (n > F.ecc_cap) n = F.ecc_cap;
	if (n > FH_UNITS - unit) n = FH_UNITS - unit;
	for (u32 i = 0; i < F.neio; i++) {
		if (unit + n > F.eio_a[i] && unit <= F.eio_b[i]) {
			u32 bad = unit >= F.eio_a[i] ? unit : F.eio_a[i];
			if (bad == unit) return -EIO;
			n = bad - unit;
		}
	}
	ssize_t r = pread(fd, buf, n, (off_t)unit);
	return r < 0 ? -errno : (long)r;
}

static void nap_ms(u32 ms)
{
	(void)ms;
}
#else
static void faults_load(void)
{
}

static long read_status(char *buf, size_t cap)
{
	return io_read_file(FH_ROOT FH_DIR "/status", buf, cap);
}

static long read_uid(char *buf, size_t cap)
{
	return io_read_file(FH_ROOT FH_DIR "/unique_id", buf, cap);
}

static long read_sfdp(char *buf, size_t cap)
{
	return io_read_file(FH_ROOT FH_DIR "/sfdp", buf, cap);
}

static long ecc_pread(int fd, u8 *buf, u32 n, u32 unit)
{
	long r;
	do r = pread(fd, buf, n, (off_t)unit); while (r < 0 && errno == EINTR);
	return r < 0 ? -errno : r;
}

static void nap_ms(u32 ms)
{
	mono_sleep_ms(ms);
}
#endif

static int usage_fd(int fd);
static int usage(void) { return usage_fd(2); }
static int usage_fd(int fd)
{
	io_write_str(fd, "usage: flash_health [--json] [--scan none|linux|all]\n"
			"  the flash part's own health registers through the kernel's read-only door\n"
			"  (" FH_DIR "): status/configuration registers, program/erase error latches, the\n"
			"  internal-ECC status of every 16-byte unit (--scan linux = the booted slot, all = 0xC0000 to the end;\n"
			"  default none), the factory unique ID, and the part's SFDP tables (the door reads them on a Macronix\n"
			"  part and a GigaDevice GD25Q64; for a part the door does not know, spi-nor's copy from start-up).\n"
			"  --json = one omci-ng/1 document (tool flash_health).\n"
			"  exit 0 ok, 1 no door / the part has no ECC or error latch, 2 error\n");
	return 2;
}

/* one door text file, -EBUSY retried; the read's result */
static long read_retry(long (*rd)(char *, size_t), char *buf, size_t cap)
{
	long r;
	u32 tries = 0;
	for (;;) {
		r = rd(buf, cap);
		if (r != -EBUSY || tries >= FH_BUSY_RETRIES) return r;
		tries++;
		run.busy_retries++;
		nap_ms(FH_BUSY_SLEEP_MS);
	}
}

/* spi-nor's partname: spi0.0 first, else the first SPI device that has one */
static bool sysfs_partname(char *outp, u32 cap)
{
	static u8 dbuf[2048] __attribute__((aligned(8)));
	if (io_read_file(FH_ROOT FH_SPI_DEVS "/spi0.0/spi-nor/partname", line_buf, sizeof line_buf) > 0 &&
	    fh_parse_line(line_buf, outp, cap)) {
		strlcpy(nor_dir, FH_ROOT FH_SPI_DEVS "/spi0.0/spi-nor", sizeof nor_dir);
		return true;
	}
	int fd = open(FH_ROOT FH_SPI_DEVS, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
	bool found = false;
	if (fd < 0) return false;
	for (;;) {
		long n = posix_getdents(fd, dbuf, sizeof dbuf, 0);
		if (n < 0) n = -errno;
		if (n <= 0) break;
		for (long o = 0; o + 19 < n && !found;) {
			u16 reclen;                     /* struct linux_dirent64: ino 8, off 8, reclen 2, type 1, name */
			memcpy(&reclen, dbuf + o + 16, sizeof reclen);
			const char *name = (const char *)dbuf + o + 19;
			if (reclen == 0) break;
			if (name[0] != '.') {
				char d[160], p[176];
				strbuf sd, sb;
				sb_init(&sd, d, sizeof d);
				sb_puts(&sd, FH_ROOT FH_SPI_DEVS "/");
				sb_puts(&sd, name);
				sb_puts(&sd, "/spi-nor");
				sb_init(&sb, p, sizeof p);
				sb_puts(&sb, d);
				sb_puts(&sb, "/partname");
				if (sb_ok(&sd) && sb_ok(&sb) && io_read_file(p, line_buf, sizeof line_buf) > 0 &&
				    fh_parse_line(line_buf, outp, cap)) {
					found = true;
					strlcpy(nor_dir, d, sizeof nor_dir);
				}
			}
			o += reclen;
		}
		if (found) break;
	}
	close(fd);
	return found;
}

/* spi-nor's copy of the SFDP space (a sysfs binary attribute: the bytes spi-nor read at probe), at most FH_SFDP_LEN into
 * run.sfdp_raw: the bytes read · 0 no copy (no attribute: spi-nor read no SFDP; an empty one) · -errno */
static long read_nor_sfdp(void)
{
	char p[192];
	strbuf sb;
	long n;
	if (!nor_dir[0]) return 0;
	sb_init(&sb, p, sizeof p);
	sb_puts(&sb, nor_dir);
	sb_puts(&sb, "/sfdp");
	if (!sb_ok(&sb)) return 0;
	int fd = open(p, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) return errno == ENOENT ? 0 : -errno;
	n = io_read_full(fd, run.sfdp_raw, FH_SFDP_LEN);
	close(fd);
	return n;
}

/* /proc/mtd + each partition's absolute offset from sysfs; the count (0 when unreadable or no row) */
static u32 load_mtds(void)
{
	int n = mtd_rows_load(FH_ROOT, mtds, FH_MTD_MAX, mtd_buf, sizeof mtd_buf);
	if (n <= 0) {
		run.errors |= FH_E_NO_MTD;
		return 0;
	}
	return (u32)n < FH_MTD_MAX ? (u32)n : FH_MTD_MAX;
}

/* stream the eccsr file over the planned range */
static void scan(void)
{
	struct fh_scan *s = &run.scan;
	u64 t0 = mono_ms();
	int fd = open(FH_ROOT FH_DIR "/eccsr", O_RDONLY | O_CLOEXEC | O_LARGEFILE, 0);
	if (fd < 0) fd = -errno;
	u32 u = s->u0, tries = 0;
	if (fd < 0) {
		run.errors |= FH_E_SCAN_READ;
		return;
	}
	while (u < s->u1) {
		u32 want = s->u1 - u < FH_READ_MAX ? s->u1 - u : FH_READ_MAX;
		long r = ecc_pread(fd, ecc_buf, want, u);
		if (r == -EBUSY) {
			if (tries >= FH_BUSY_RETRIES) {
				run.errors |= FH_E_SCAN_BUSY;
				break;
			}
			tries++;
			s->busy_retries++;
			nap_ms(FH_BUSY_SLEEP_MS);
			continue;
		}
		tries = 0;
		s->reads++;
		if (r == -EIO) {
			fh_scan_unreadable(s, u);
			u++;
			if (s->unreadable > FH_UNREADABLE_MAX) {
				run.errors |= FH_E_SCAN_UNREADABLE_MAX;
				break;
			}
			continue;
		}
		if (r == -EOPNOTSUPP) {
			run.errors |= FH_E_SCAN_REFUSED;
			break;
		}
		if (r < 0) {
			run.errors |= FH_E_SCAN_READ;
			break;
		}
		if (r == 0) {
			run.errors |= FH_E_SCAN_SHORT;
			break;
		}
		if ((u32)r > want) r = want;               /* never trust a read to stay inside the buffer we asked for */
		fh_scan_feed(s, u, ecc_buf, (u32)r);
		u += (u32)r;
	}
	s->done = u >= s->u1;
	close(fd);
	s->ms = mono_ms() - t0;
}

int main(int argc, char **argv, char **envp)
{
	u64 t0 = mono_ms();
	bool json = false;
	int mode = FH_SCAN_NONE;
	long r;
	strbuf sb;
	(void)envp;

	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--json")) {
			json = true;
		} else if (str_eq(argv[i], "--scan") && i + 1 < argc) {
			if ((mode = fh_mode_parse(argv[++i])) < 0) {
				dprintf(2, "flash_health: --scan is none, linux or all, not '%s'\n", argv[i]);
				return usage();
			}
		} else if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_fd(1);
			return 0;
		} else {
			dprintf(2, "flash_health: %s '%s'\n", str_eq(argv[i], "--scan") ? "this option needs a value:" :
				argv[i][0] == '-' ? "unknown option" : "unexpected argument", argv[i]);
			return usage();
		}
	}
	faults_load();
	memset(&run, 0, sizeof run);
	run.uid_bits = -1;
	run.scan.mode = mode;

	/* the status file: the door's presence, the part, its registers */
	r = read_retry(read_status, status_buf, sizeof status_buf);
	if (r >= 0) {
		run.available = true;
		if (fh_parse_status(status_buf, &run.st)) run.errors |= FH_E_STATUS_MALFORMED;
		else run.status_read = true;
	} else if (r == -ENOENT || r == -ENOTDIR) {
		long m = io_read_file(FH_ROOT "/proc/mounts", mounts_buf, sizeof mounts_buf);
		if (m < 0) run.errors |= FH_E_MOUNTS_UNREADABLE | FH_E_NO_DOOR;
		else run.errors |= fh_debugfs_mounted(mounts_buf) ? FH_E_NO_DOOR : FH_E_DEBUGFS_NOT_MOUNTED;
	} else if (r == -EACCES || r == -EPERM) {
		run.errors |= FH_E_NO_PERMISSION;
	} else {
		run.available = true;
		run.errors |= r == -EBUSY ? FH_E_STATUS_BUSY : FH_E_STATUS_READ;
	}

	if (run.status_read) {
		if (run.st.unknown_keys) run.errors |= FH_E_STATUS_UNKNOWN_KEY;
		if (!run.st.part_known) {
			run.errors |= FH_E_PART_UNKNOWN;      /* the door issues no unique-ID read to a part it does not know */
		} else {
			r = read_retry(read_uid, uid_buf, sizeof uid_buf);
			if (r >= 0) {
				run.uid_bits = fh_parse_uid(uid_buf, run.uid, sizeof run.uid);
				if (run.uid_bits < 0) run.errors |= FH_E_UID_MALFORMED;
				else run.uid_read = true;
			} else if (r != -EOPNOTSUPP) {
				run.errors |= r == -EBUSY ? FH_E_UID_BUSY : FH_E_UID_READ;
			}
		}
		/* the SFDP space (Macronix c22018: the status says `sfdp present|absent`): which of the parts sharing the ID it is */
		if (run.st.sfdp >= 0) {
			r = read_retry(read_sfdp, sfdp_buf, sizeof sfdp_buf);
			if (r >= 8) {
				run.sfdp_len = (u32)r;
				memcpy(run.sfdp_raw, sfdp_buf, run.sfdp_len);
				fh_sfdp_decode(run.sfdp_raw, run.sfdp_len, &run.sfdp);
				fh_sfdp_for_part(&run.sfdp, run.st.jedec);
				run.sfdp_read = true;
				run.sfdp_source = "door";
				if (run.sfdp.signature != (run.st.sfdp == 1)) run.errors |= FH_E_SFDP_MISMATCH;
			} else {
				run.errors |= r == -EBUSY ? FH_E_SFDP_BUSY : FH_E_SFDP_READ;
			}
		}
		run.sysfs_seen = sysfs_partname(run.sysfs_part, sizeof run.sysfs_part);
		if (!run.sysfs_seen) run.errors |= FH_E_SYSFS_PART_MISSING;
		else if (run.st.part_known && !str_eq(run.st.part, run.sysfs_part)) run.errors |= FH_E_PART_MISMATCH;
		/* a part the door does not know: its SFDP space from spi-nor's copy (the door issues no RDSFDP to it) */
		if (!run.st.part_known && run.st.sfdp < 0) {
			long nr = read_nor_sfdp();
			if (nr >= 8) {
				run.sfdp_len = (u32)nr;
				fh_sfdp_decode(run.sfdp_raw, run.sfdp_len, &run.sfdp);
				fh_sfdp_for_part(&run.sfdp, run.st.jedec);
				run.sfdp_read = true;
				run.sfdp_source = "spi-nor";
			} else if (nr != 0) {
				run.errors |= FH_E_SFDP_READ;
			}
		}
	}

	if (mode != FH_SCAN_NONE) {
		u32 n = load_mtds();
		if (fh_scan_plan(&run.scan, mode, mtds, n)) {
			run.errors |= FH_E_NO_LINUX;
		} else if (run.status_read && !run.st.ecc_supported) {
			run.errors |= FH_E_SCAN_UNSUPPORTED;
		} else if (run.status_read) {
			scan();
		}
	}
	run.cost_ms = mono_ms() - t0;

	sb_init(&sb, out, sizeof out);
	if (json) {
		omng_env_open(&sb, "flash_health", "omci-utils-ng flash_health " FH_VERSION, getpid());
		sb_puts(&sb, ",\"flash_health\":");
		fh_render(&sb, &run);
		omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	} else {
		fh_render_text(&sb, &run);
	}
	if (!sb_ok(&sb)) {
		dprintf(2, "flash_health: the document does not fit in %u bytes\n", (u32)sizeof out);
		return 2;
	}
	if (io_write_all(1, sb.buf, sb.len) != (long)sb.len) {
		dprintf(2, "flash_health: cannot write the output\n");
		return 2;
	}
	int rc = fh_exit_code(&run);
	if (rc == 2)            /* a non-zero exit is said on stderr too (the output carries the detail) */
		dprintf(2, "flash_health: the flash part's status could not be read; the output says why\n");
	else if (rc == 1)
		dprintf(2, "flash_health: not every health register can be read on this unit; the output says which\n");
	return rc;
}
