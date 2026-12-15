/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>

#define UI_CHUNK (64u << 10)


static void usage_fd(int fd)
{
	io_write_str(fd, "usage: uboot_inspect [<device>]   (default /dev/mtd0, U-Boot's partition)\n"
	                 "  one JSON document (omci-ng/1, tool uboot_inspect) on stdout; the device is only read\n"
	                 "  exit 0 when a document was printed - a device that cannot be read is an error INSIDE it\n"
	                 "  (\"errors\": open_failed, device_empty, ...), as is U-Boot's environment partition (env_partition)\n"
	                 "  exit 1 the document could not be written, 2 a usage error\n");
}

int main(int argc, char **argv, char **envp)
{
	u64 t0 = mono_ms();
	const char *devpath = NULL;
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_fd(1);
			return 0;
		}
		if (argv[i][0] == '-' || devpath) {
			dprintf(2, "uboot_inspect: %s '%s'\n", argv[i][0] == '-' ? "unknown option" : "one device only; also given",
				argv[i]);
			usage_fd(2);
			return 2;
		}
		devpath = argv[i];
	}
	if (!devpath) devpath = "/dev/mtd0";

	u8 *m = mmap(NULL, UI_DEV_CAP + UI_JSON_CAP, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) {
		io_write_str(2, "uboot_inspect: out of memory\n");
		return 1;
	}
	static struct ui u;
	const char *fail = NULL;
	u64 size = 0;
	u32 got = 0;
	int fd = open(devpath, O_RDONLY | O_CLOEXEC | O_LARGEFILE, 0);
	if (fd < 0) {
		fail = "open_failed";
	} else {
		s64 sz = lseek(fd, 0, SEEK_END);          /* an mtd char device answers its size (mtdchar_lseek) */
		size = sz > 0 ? (u64)sz : 0;
		if (!size) fail = "device_empty";
		else if (size > UI_DEV_CAP) fail = "device_too_big";
		else {
			while (got < size) {
				u32 n = (u32)MIN((u64)UI_CHUNK, size - got);
				long r = io_pread_full(fd, m + got, n, (s64)got);
				if (r != (long)n) {
					fail = "read_failed";
					break;
				}
				got += n;
			}
		}
		close(fd);
	}
	ui_init(&u, m, fail ? 0 : got, size);
	if (fail) ui_error(&u, fail);
	else ui_inspect(&u);
	for (u32 i = 0; i < u.nerr; i++)                 /* said plainly too (the document carries env_partition) */
		if (str_eq(u.err[i], "env_partition"))
			dprintf(2, "uboot_inspect: %s holds U-Boot's saved settings (its environment partition), not U-Boot - "
				   "nothing is reported from it; fw_printenv reads it\n", devpath);

	u64 t1 = mono_ms();
	struct ui_cost c = { devpath, (u32)(t1 - t0), omng_cpu_ms(), omng_rss_peak_kb(), getpid(), (u32)((t1 - t0) / 1000u),
	                     (u32)(t1 / 1000u) };
	strbuf sb;
	sb_init(&sb, (char *)m + UI_DEV_CAP, UI_JSON_CAP);
	ui_render(&u, &c, &sb);
	if (!sb_ok(&sb)) {
		io_write_str(2, "uboot_inspect: the document does not fit\n");
		return 1;
	}
	return io_write_all(1, sb.buf, sb.len) < 0 ? 1 : 0;
}
