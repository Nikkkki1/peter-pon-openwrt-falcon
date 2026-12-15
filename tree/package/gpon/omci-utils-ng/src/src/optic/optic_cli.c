/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include "../common/omng_build.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/ioctl.h>
#include "optic_cal.h"

#define FIO_OPTIC_VERSION_GET      0x40a0c804u   /* _IOR, 160 B */
#define FIO_GOI_EXT_STATUS_GET     0x405cc90fu   /* _IOR, 92 B  */
#define FIO_OPTIC_EVENT_ENABLE_SET 0x8004dc01u   /* _IOW, 4 B   */
#define FIO_OPTIC_EVENT_FIFO       0x4010dc00u   /* _IOR, 16 B  */
#define FIO_MM_CFG_GET             0x4036cb01u   /* _IOR, 54 B  */
#define FIO_MM_LASER_TEMPERATURE_SET 0x8002cb04u /* _IOW, 2 B   */

static int g_help = -1, g_version = -1, g_daemon = -1, g_tempmon = -1;  /* vendor inits the four flags to -1 */
static const char *g_logfile;
static char g_logbuf[255];

static char cmdbuf[GPON_OPTIC_IO_BUF_SIZE];     /* 5120; holds the joined command AND, in place, the reply */

static int optic_iocmd(int fd, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	int r = ioctl(fd, req, &x);
	if (r < 0) r = -errno;
	if (r != 0) {
		dprintf(2, "ERROR: ioctl.err = %i, ex.error = %i\n", r, x.error);
		return x.error;
	}
	if (x.error != 0)
		dprintf(2, "ERROR: ex.error = %i\n", x.error);
	return x.error;
}

static int optic_open(void)
{
	return open(GPON_OPTIC_DEV, O_RDWR, 0644);      /* vendor optic_open: open("/dev/optic0", O_RDWR, 0644); no O_CLOEXEC, as the vendor */
}

/* -h / --help, and the screen of a call without a command: which build this is, then the usage. The usage follows
 * the help of the optic tool published with the Lantiq GPON optic driver package (gpon_optic_drv 4.5.0, tools/optic,
 * BSD-2-Clause OR GPL-2.0); the -t and -f rows are this tool's own. */
static void optic_usage(const char *a0)
{
	const char *rec = omng_build_record(), *sl = strrchr(a0, '/');
	if (rec)
		dprintf(1, "%s, part of %s\n", sl ? sl + 1 : a0, rec);
	else
		dprintf(1, "%s, part of omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)\n", sl ? sl + 1 : a0);
	dprintf(1, "usage: %s [options] | <cli command>\n", a0);
	dprintf(1, "example: %s vg\n", a0);
	dprintf(1, " --help         (-h)\t- help screen\n");
	dprintf(1, " --version      (-v)\t- version\n");
	dprintf(1, " --daemon       (-d)\t- daemon\n");
	dprintf(1, " --tempmon      (-t)\t- feed the driver an external sensor's temperature, read from FILE\n");
	dprintf(1, " --log-file     (-f)\t- with -d: write the events to FILE\n");
}

/* (a device struct the kernel filled in native big-endian MIPS order is read with lib/base's get_be16 / get_be32) */

static int optic_version(void)
{
	u8 e[92];
	memset(e, 0, sizeof e);
	int fd = optic_open();
	if (fd < 0) {
		dprintf(2, "ERROR: can't open device /dev/optic0.\n");
		return -1;
	}
	char v[160];
	memset(v, 0, sizeof v);
	int r = optic_iocmd(fd, FIO_OPTIC_VERSION_GET, v, sizeof v);
	if (r == 0) {
		v[sizeof v - 1] = 0;
		dprintf(1, "%s\n", v);                 /* vendor: fprintf(stdout, "%s\n", version) on success only */
	}
	r = optic_iocmd(fd, FIO_GOI_EXT_STATUS_GET, e, sizeof e);
	if (r != 0) { close(fd); return r; }
	dprintf(1, "\x08" "chip=%u fuse_format=%u", get_be16(e + 0), e[2]);
	dprintf(1, " state_history=(%u %u %u %u %u %u %u %u %u %u)",
		e[3], e[4], e[5], e[6], e[7], e[8], e[9], e[10], e[11], e[12]);
	dprintf(1, " table_read=(%u %u %u %u %u)", e[13], e[14], e[15], e[16], e[17]);
	dprintf(1, " config_read=(%u %u %u %u %u %u %u %u)",
		e[18], e[19], e[20], e[21], e[22], e[23], e[24], e[25]);
	dprintf(1, " mode=%u rx_offset=%d", e[26], (int)(s16)get_be16(e + 28));
	dprintf(1, " mod_max=%u bias_max=%u", get_be16(e + 30), get_be16(e + 32));
	dprintf(1, " rx_enable=%u tx_enable=%u", get_be32(e + 36), get_be32(e + 40));
	dprintf(1, " bias_current=%u modulation_current=%u", get_be16(e + 44), get_be16(e + 46));
	dprintf(1, " meas_power_1490_rssi=%u", get_be32(e + 60) & 0xffffu);
	dprintf(1, " meas_power_1550_rssi=%u", get_be32(e + 64) & 0xffffu);
	dprintf(1, " meas_power_1550_rf=%u", get_be32(e + 68) & 0xffffu);
	dprintf(1, " meas_voltage_1490_rssi=%u", get_be16(e + 48));
	dprintf(1, " meas_current_1490_rssi = %u", get_be16(e + 50));
	dprintf(1, " meas_voltage_1550_rf=%u", get_be16(e + 52));
	dprintf(1, " meas_voltage_1550_rssi = %u", get_be16(e + 54));
	dprintf(1, " pll_lock_status=%u loss_of_signal=%u", get_be32(e + 72), get_be32(e + 76));
	dprintf(1, " loss_of_lock=%u", get_be32(e + 80));
	dprintf(1, " temp_alarm_yellow=%u temp_alarm_red=%u\n", get_be32(e + 84), get_be32(e + 88));
	close(fd);
	return 0;
}

/* -d / --daemon ("opticd": enable the event FIFO, then a select loop printing the four event lines). FAITHFUL best
 * effort; no caller on our image. */
static int optic_daemon(void)
{
	int fd = optic_open();
	if (fd < 0) {
		dprintf(2, "ERROR: can't open device /dev/optic0.\n");
		return -1;
	}
	int out = 1;
	if (g_logfile) {
		out = open(g_logfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (out < 0) out = -errno;
		if (out < 0) {
			dprintf(2, "[opticd] ERROR: can't open log file.\n");
			close(fd);
			return -1;
		}
	}
	u32 mask = 0xffffffffu;                                 /* vendor enables every event id */
	if (optic_iocmd(fd, FIO_OPTIC_EVENT_ENABLE_SET, &mask, 4) != 0) {
		dprintf(2, "ERROR: can't enable event FIFO\n");
		if (out != 1) close(out);
		close(fd);
		return -1;
	}
	for (;;) {
		int pr = io_poll_one(fd, POLLIN, (u64)-1);       /* select on the event fd (forever) */
		if (pr < 0) { dprintf(2, "ERROR: select error.\n"); break; }
		s32 ev[4];
		memset(ev, 0, sizeof ev);
		if (optic_iocmd(fd, FIO_OPTIC_EVENT_FIFO, ev, sizeof ev) != 0)
			continue;
		switch (ev[0]) {                                    /* {id, a, b, c}; id selects the line */
		case 0: dprintf(out, "OPTIC_STATE_CHANGE: state = %d\n", ev[1]); break;
		case 1: dprintf(out, "OPTIC_FIFO_TABLE_REQUEST: tbl = %d\n", ev[1]); break;
		case 2: dprintf(out, "OPTIC_ALARM: alarm = %d, set=%u\n", ev[1], (u32)ev[2]); break;
		case 3: dprintf(out, "OPTIC_TIMESTAMP: time = %d\n", ev[1]); break;
		default: break;
		}
	}
	if (out != 1) close(out);
	close(fd);
	return 0;
}

/* -t / --tempmon ("tempmon"): refuse unless the driver's measurement temperature source is "external" (MM_CFG wire
 * field == 2); else loop reading a hwmon file (K = (m°C + 273150)/1000) and FIO_MM_LASER_TEMPERATURE_SET it. The
 * loop is FAITHFUL best effort (no caller). */
static int optic_tempmon(const char *file)
{
	int fd = optic_open();
	if (fd < 0) {
		dprintf(2, "ERROR: can't open device /dev/optic0.\n");
		return -1;
	}
	u8 mm[54];
	memset(mm, 0, sizeof mm);
	if (optic_iocmd(fd, FIO_MM_CFG_GET, mm, sizeof mm) != 0) { close(fd); return -1; }
	u32 tsrc = ((u32)get_be16(mm + 46) << 16) | get_be16(mm + 48);
	if (tsrc != 2) {
		dprintf(2, "ERROR: external sensor not configured in driver\n");
		close(fd);
		return -1;
	}
	if (!file) file = "/sys/class/hwmon/hwmon0/device/temp1_input";
	s16 last = (s16)0x8000;
	for (;;) {
		char buf[16];
		long n = io_read_file(file, buf, sizeof buf - 1);
		if (n > 0) {
			buf[n] = 0;
			long m = 0; int i = 0, neg = 0;
			if (buf[0] == '-') { neg = 1; i = 1; }
			while (buf[i] >= '0' && buf[i] <= '9') m = m * 10 + (buf[i++] - '0');
			if (neg) m = -m;
			s16 k = (s16)((m + 273150) / 1000);
			if (k != last) {
				last = k;
				optic_iocmd(fd, FIO_MM_LASER_TEMPERATURE_SET, &k, 2);
			}
		}
		mono_sleep_ms(1000);
	}
	/* not reached */
}

/* The leading-option gate: the vendor runs getopt_long("hvdtf:") only when argc>=2 && argv[1][0]=='-'. We hand-roll it
 * to emit uClibc's exact getopt messages (musl's differ) and the vendor's own "Sorry, …" line. Returns the index of
 * the first non-option word (for the CLI/config dispatch), or -1 when an option was unrecognised (caller exits 255). */
static int parse_options(int argc, char **argv)
{
	int i = 1;
	if (!(argc >= 2 && argv[1][0] == '-'))
		return 1;
	for (; i < argc; i++) {
		char *a = argv[i];
		if (a[0] != '-' || a[1] == 0)
			break;                                 /* a non-option word (or bare "-") */
		if (a[1] == '-') {                             /* long option */
			const char *n = a + 2;
			if (n[0] == 0) { i++; break; }         /* "--" ends options */
			const char *eq = n;
			while (*eq && *eq != '=') eq++;
			u32 nl = (u32)(eq - n);
			if (nl == 4 && !strncmp(n, "help", 4)) g_help = 1;
			else if (nl == 7 && !strncmp(n, "version", 7)) g_version = 1;
			else if (nl == 6 && !strncmp(n, "daemon", 6)) g_daemon = 1;
			else if (nl == 7 && !strncmp(n, "tempmon", 7)) g_tempmon = 1;
			else if (nl == 8 && !strncmp(n, "log-file", 8)) {
				const char *arg = NULL;
				if (*eq == '=') arg = eq + 1;
				else if (i + 1 < argc) arg = argv[++i];
				else { dprintf(2, "%s: option `--log-file' requires an argument\n", argv[0]);
					dprintf(2, "Sorry, there is an unrecognized option\n"); return -1; }
				if (arg && strlen(arg) < 255) { strlcpy(g_logbuf, arg, sizeof g_logbuf); g_logfile = g_logbuf;
					dprintf(1, "using log file %s\n", arg); }
				else dprintf(1, "missing log file name\n");
			} else { dprintf(2, "%s: unrecognized option `%s'\n", argv[0], a);
				dprintf(2, "Sorry, there is an unrecognized option\n"); return -1; }
		} else {                                       /* short option cluster */
			for (char *c = a + 1; *c; c++) {
				switch (*c) {
				case 'h': g_help = 1; break;
				case 'v': g_version = 1; break;
				case 'd': g_daemon = 1; break;
				case 't': g_tempmon = 1; break;
				case 'f': {
					const char *arg = NULL;
					if (c[1]) arg = c + 1;
					else if (i + 1 < argc) arg = argv[++i];
					else { dprintf(2, "%s: option requires an argument -- %c\n", argv[0], 'f');
						dprintf(2, "Sorry, there is an unrecognized option\n"); return -1; }
					if (arg && strlen(arg) < 255) { strlcpy(g_logbuf, arg, sizeof g_logbuf);
						g_logfile = g_logbuf; dprintf(1, "using log file %s\n", arg); }
					else dprintf(1, "missing log file name\n");
					goto next;
				}
				default: dprintf(2, "%s: invalid option -- %c\n", argv[0], *c);
					dprintf(2, "Sorry, there is an unrecognized option\n"); return -1;
				}
			}
		}
	next: ;
	}
	return i;
}

static int optctl_cli(int fd, int wc, char **words)
{
	u32 w = gpon_cli_args(cmdbuf, sizeof cmdbuf, GPON_OPTIC_CLI_DROP, wc, words);
	int r = optic_iocmd(fd, GPON_FIO_OPTIC_CLI, cmdbuf, w);   /* length = strlen(buf), trailing space included */
	if (r == 0) {
		u32 rl = (u32)strlen(cmdbuf);
		io_write_all(1, cmdbuf, rl);               /* raw reply to stdout, NO added newline */
	} else {
		dprintf(2, "ERROR: can't cli from device.\n");
	}
	return 0;                                          /* vendor optctl_cli returns 0 unconditionally */
}

static void cal_err(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vdprintf(2, fmt, ap);
	va_end(ap);
}
static void cal_out(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vdprintf(1, fmt, ap);
	va_end(ap);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	int s0 = parse_options(argc, argv);
	if (s0 < 0)
		return 2;                                  /* a usage error (the message above names the option); the vendor: 255 */
	if (g_help == 1) { optic_usage(argv[0]); return 0; }
	if (g_version == 1) return optic_version();
	if (g_daemon == 1) return optic_daemon();
	if (g_tempmon == 1) {
		const char *file = (s0 < argc) ? argv[s0] : NULL;   /* -t [source file] */
		return optic_tempmon(file);
	}

	int fd = optic_open();
	if (fd < 0) {
		/* one plain line on stderr (the vendor's "oops fd -1 (errno=2)" on stdout was a debug print) */
		dprintf(2, "optic: cannot open /dev/optic0: %s (is the GPON driver loaded?)\n", strerror(errno));
		return -1;
	}
	if (s0 >= argc) {                                  /* no verb after the options: usage */
		optic_usage(argv[0]);
		close(fd);
		return 0;
	}
	int r;
	if (str_eq(argv[s0], "config_apply")) {
		struct optic_cal_lines l = { cal_err, cal_out, false, { 0, 0, 0 }, true, NULL, 0, NULL };   /* this unit's board */
		r = optic_cal_apply_ex(fd, &l);
	}
	else if (str_eq(argv[s0], "config_save"))
		r = optic_cal_save(fd);
	else
		r = optctl_cli(fd, argc - s0, &argv[s0]);
	close(fd);
	if (str_eq(argv[s0], "config_apply") || str_eq(argv[s0], "config_save")) return r;
	return 0;
}
