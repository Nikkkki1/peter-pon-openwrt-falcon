/* SPDX-License-Identifier: GPL-2.0-only */
#include "sid.h"
#include "sid_read.h"
#include "omng_status.h"
#include "omng_env.h"
#include "mtd/mtd.h"
#include "ui.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>

static const char *g_root = "";
static char g_cmdline[4096], g_sfp[4096];
static u8 g_chip[257];
static struct sid_kv g_kv[SID_MAX_ENV];
static char g_dev[160], g_release[64];

static void usage_fd(int fd);
static void usage(void) { usage_fd(2); }
static void usage_fd(int fd)
{
	io_write_str(fd, "usage: stick_id [--json | --write-model]\n"
	                "  which FALC ON SFP stick this is: the board (U-Boot and its flash map), the EEPROM (a physical chip or\n"
	                "  emulated, from the EEPROM driver's check of the router's I2C bus) and the maker's factory marks; everything\n"
	                "  is only read. --write-model: write the detected model to /tmp/sysinfo/model (the system's model, as LuCI\n"
	                "  and `ubus call system board` show it) and print nothing; without a detected model the file is left as it is\n");
}

/* a whole small file under --root (NUL-terminated); -1 absent / unreadable */
static long rd(const char *p, char *buf, u32 cap) { return sid_read_small(g_root, p, buf, cap); }

int main(int argc, char **argv, char **envp)
{
	u64 t0 = mono_ms();
	bool json = false, write_model = false;
	const char *envcfg = NULL, *envlock = NULL;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (str_eq(a, "--json")) json = true;
		else if (str_eq(a, "--write-model")) write_model = true;
		else if (str_eq(a, "--root") && i + 1 < argc) g_root = argv[++i];
		else if (str_eq(a, "--env-config") && i + 1 < argc) envcfg = argv[++i];
		else if (str_eq(a, "--env-lock") && i + 1 < argc) envlock = argv[++i];
		else if (str_eq(a, "--help") || str_eq(a, "-h")) { usage_fd(1); return 0; }
		else {
			dprintf(2, "stick_id: %s '%s'\n", a[0] == '-' ? "unknown option (or it needs a value)" : "unexpected argument",
				a);
			usage();
			return 2;
		}
	}
	/* the U-Boot partition, the document, the factory record */
	u8 *m = mmap(NULL, SID_UBOOT_CAP + SID_JSON_CAP + SID_FREC_CAP, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) {
		io_write_str(2, "stick_id: out of memory\n");
		return 1;
	}
	static struct sid_in in;
	static struct sid_out o;
	/* S1 */
	sid_uboot_dev(g_root, g_dev, sizeof g_dev);
	sid_read_uboot(&in, m, g_dev, g_release, sizeof g_release);
	/* S2 */
	sid_read_cmdline(&in, g_root, g_cmdline, sizeof g_cmdline);
	/* a board's factory record (only its MAC's prefix is used, and only when its own CRC holds) */
	sid_read_frec(&in, g_root, m + SID_UBOOT_CAP + SID_JSON_CAP, SID_FREC_CAP);
	long n = rd("/proc/driver/sfp_i2c/stats", g_sfp, sizeof g_sfp);
	if (n > 0) { in.sfp_stats = g_sfp; in.sfp_stats_len = (u32)n; }
	n = rd("/proc/driver/sfp_i2c/chip_a0", (char *)g_chip, sizeof g_chip);
	if (n > 0) { in.chip_a0 = g_chip; in.chip_a0_len = (u32)n; }
	/* S4: the env (names and the factory values; the reduction to codes happens in the core) */
	struct omng_uenv x = { .mem = NULL };
	sid_read_env(&in, &x, envcfg, envlock, g_kv);
	sid_eval(&in, &o);

	/* the ONE writer of the system's model — OpenWrt's /tmp/sysinfo/model (02_sysinfo put the device tree's family name
	 * there at preinit). Only a detected model replaces it; the boot runs this once (config_onu boot early, step M). */
	if (write_model) {
		omng_uenv_release(&x);
		if (!o.model) return 0;
		char path[256], line[96];
		snprintf(path, sizeof path, "%s/tmp/sysinfo/model", g_root);
		int ln = snprintf(line, sizeof line, "%s\n", o.model);
		if (ln <= 0 || (size_t)ln >= sizeof line || io_replace_file(path, line, (size_t)ln, 0644)) {
			dprintf(2, "stick_id: %s could not be written\n", path);
			return 1;
		}
		return 0;
	}
	u64 t1 = mono_ms();
	struct sid_cost c = { (u32)(t1 - t0), getpid(), (u32)((t1 - t0) / 1000u), (u32)(t1 / 1000u) };
	strbuf sb;
	sb_init(&sb, (char *)m + SID_UBOOT_CAP, SID_JSON_CAP);
	if (json) sid_render_json(&in, &o, &c, &sb);
	else sid_render_text(&in, &o, &sb);
	omng_uenv_release(&x);
	if (!sb_ok(&sb)) {
		io_write_str(2, "stick_id: the document does not fit\n");
		return 1;
	}
	return io_write_all(1, sb.buf, sb.len) < 0 ? 1 : 0;
}
