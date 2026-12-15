/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "io/io.h"
#include "gpon/gpon.h"
#include "../common/omng_build.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

static int g_help, g_version, g_daemon, g_console, g_silence, g_timestamp, g_ioctldump;
static const char *g_logfile;
static char g_logbuf[255];

static char cmdbuf[GPON_ONU_IO_BUF_SIZE];  /* 10600; holds the joined command AND, in place, the reply */

int onu_iocmd(int fd, u32 req, void *data, u32 len);
int onu_iocmd(int fd, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	int r = ioctl(fd, req, &x);
	if (r < 0) r = -errno;
	if (r != 0) {
		dprintf(2, "ERROR: ioctl.err = %i, ex.error = %i\n", r, x.error);
		return -1;
	}
	if (req == GPON_FIO_ONU_EVENT_FIFO && x.error == 1) {
		dprintf(2, "WARN: fifo overflow\n");
		return 0;
	}
	return x.error;
}

static int onu_open(void)
{
	return open(GPON_ONU_DEV, O_RDWR, 0644);      /* vendor: open("/dev/onu0", 2, 0644); no O_CLOEXEC, as the vendor */
}

static int onu_version(void)
{
	int fd = onu_open();
	if (fd < 0) {
		dprintf(2, "ERROR: can't open device /dev/onu0.\n");
		return -1;
	}
	char v[480];
	memset(v, 0, sizeof v);
	int r = onu_iocmd(fd, GPON_FIO_ONU_VERSION_GET, v, sizeof v);
	if (r != 0) {
		dprintf(2, "ERROR: can't read version from device.\n");
		close(fd);
		return -1;
	}
	v[79] = v[159] = v[239] = v[319] = v[399] = 0;   /* each 80-byte field is NUL-bounded before %s */
	dprintf(1, "driver version: %s\n", v + 0);
	dprintf(1, "fw version:     %s\n", v + 80);
	dprintf(1, "cop version:    %s\n", v + 160);
	dprintf(1, "sce version:    %s\n", v + 240);
	dprintf(1, "chip id:        %s\n", v + 320);
	close(fd);
	return 0;
}

/* -h / --help: which build this is, then the usage. The usage follows the help of the onu tool published with the Lantiq
 * GPON driver package (gpon_onu_drv 4.5.0, tools/onu, BSD-2-Clause OR GPL-2.0). -c is accepted and has no effect here, so it
 * is not listed. */
static void onu_usage(const char *a0)
{
	const char *rec = omng_build_record(), *sl = strrchr(a0, '/');
	if (rec)
		dprintf(1, "%s, part of %s\n", sl ? sl + 1 : a0, rec);
	else
		dprintf(1, "%s, part of omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)\n", sl ? sl + 1 : a0);
	dprintf(1, "usage: %s [options] | <cli command>\n", a0);
	dprintf(1, "example: %s vig\n", a0);
	dprintf(1, "\nto dump SCE table use: %s <format> <table> <index>\n", a0);
	dprintf(1, "where format is 'xml_table', 'json_table', 'xml_wrapper' or 'json_wrapper' and index can be -1 to dump all entries\n\n");
	dprintf(1, " --help         (-h)\t- help screen\n");
	dprintf(1, " --version      (-v)\t- version\n");
	dprintf(1, " --daemon       (-d)\t- daemon\n");
	dprintf(1, " --log-file     (-f)\t- write log to specified file\n");
	dprintf(1, " --silence      (-s)\t- no output\n");
	dprintf(1, " --times-tamp   (-t)\t- enable the timestamp\n");
	dprintf(1, " --ioctl-dump   (-i)\t- dump ioctl as CLI command\n");
}

static int onu_daemon(void)
{
	dprintf(2, "onu_cli: -d (the onud event logger) is not supported\n");
	return -1;
}

int sce_dump(int fd, int argc, char **argv);

static bool streq(const char *a, const char *b) { return strcmp(a, b) == 0; }

/* A long-option name match that terminates at a '=' (uClibc `--opt=value` syntax): `n` is the text after
 * "--", which may carry an "=value" tail: getopt_long splits on '=', and the vendor's tool relies on it
 * (`--log-file=mylog`). */
static bool long_is(const char *n, const char *name)
{
	while (*name) { if (*n != *name) return false; n++; name++; }
	return *n == 0 || *n == '=';
}

static void onu_set_logfile(const char *optarg)
{
	if (optarg && strlen(optarg) < 255) {
		strlcpy(g_logbuf, optarg, sizeof g_logbuf);
		g_logfile = g_logbuf;
		dprintf(1, "using log file %s\n", optarg);
	} else {
		dprintf(1, "missing log file name\n");
	}
}

static bool is_table_format(const char *s)
{
	return streq(s, "xml_table") || streq(s, "json_table") ||
	       streq(s, "xml_wrapper") || streq(s, "json_wrapper");
}

static int parse_options(int argc, char **argv)
{
	if (!(argc >= 2 && argv[1][0] == '-'))
		return 0;
	for (int i = 1; i < argc; i++) {
		char *a = argv[i];
		if (a[0] != '-' || a[1] == 0)
			break;                         /* a non-option word (or bare "-") ends the scan */
		if (a[1] == '-') {
			char *n = a + 2;
			if (n[0] == 0)
				break;                 /* "--" ends options */
			char *eq = n;
			while (*eq && *eq != '=') eq++;   /* split off an "=value" tail (getopt_long long syntax) */
			if (long_is(n, "help"))           g_help = 1;
			else if (long_is(n, "version"))   g_version = 1;
			else if (long_is(n, "daemon"))    g_daemon = 1;
			else if (long_is(n, "log-console")) g_console = 1;
			else if (long_is(n, "silence"))   g_silence = 1;
			else if (long_is(n, "times-tamp")) g_timestamp = 1;
			else if (long_is(n, "ioctl-dump")) g_ioctldump = 1;
			else if (long_is(n, "log-file")) {
				if (*eq == '=') onu_set_logfile(eq + 1);
				else if (i + 1 < argc) onu_set_logfile(argv[++i]);
				else {
					dprintf(2, "%s: option `--log-file' requires an argument\n", argv[0]);
					return -1;
				}
			}
			else { dprintf(2, "%s: unrecognized option `%s'\n", argv[0], a); return -1; }
		} else {
			for (char *c = a + 1; *c; c++) {
				switch (*c) {
				case 'h': g_help = 1; break;
				case 'v': g_version = 1; break;
				case 'd': g_daemon = 1; break;
				case 'c': g_console = 1; break;
				case 's': g_silence = 1; break;
				case 't': g_timestamp = 1; break;
				case 'i': g_ioctldump = 1; break;
				case 'f':
					if (c[1]) onu_set_logfile(c + 1);            /* -fFILE: the rest of the cluster */
					else if (i + 1 < argc) onu_set_logfile(argv[++i]);
					else {
						dprintf(2, "%s: option requires an argument -- %c\n", argv[0], 'f');
						return -1;
					}
					goto next_arg;                              /* the argument consumed the cluster */
				default: dprintf(2, "%s: invalid option -- %c\n", argv[0], *c); return -1;
				}
			}
		}
	next_arg: ;
	}
	return 0;
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;                                    /* applet.h prototype is 3-arg; onu uses only argc/argv */
	if (parse_options(argc, argv) < 0)
		return 2;                              /* a usage error (the message above names the option); the vendor: 255 */

	if (g_help) { onu_usage(argv[0]); return 0; }
	if (g_version) return onu_version();
	if (g_daemon) return onu_daemon();

	int fd = onu_open();
	if (fd < 0) {
		/* one plain line on stderr (the vendor's "oops fd -1 (errno=2)" on stdout was a debug print) */
		dprintf(2, "onu: cannot open /dev/onu0: %s (is the GPON driver loaded?)\n", strerror(errno));
		return -1;
	}

	if (argc >= 4 && is_table_format(argv[1])) {
		int r = sce_dump(fd, argc, argv);
		close(fd);
		return r;
	}

	/* the command line exactly as the vendor joins it: argv[1..] RAW, option words included (lib/gpon cli_join.c) */
	u32 len = gpon_cli_args(cmdbuf, sizeof cmdbuf, GPON_ONU_CLI_DROP, argc - 1, argv + 1);
	int r = onu_iocmd(fd, GPON_FIO_ONU_CLI, cmdbuf, len);
	if (r != 0) {
		dprintf(2, "ERROR: can't execute command.\n");
		close(fd);
		return r;                              /* -1 → 255 */
	}

	int rc = strncmp(cmdbuf, "errorcode=0", 11) == 0 ? 0 : -1;
	if (!g_silence) {
		u32 rl = (u32)strlen(cmdbuf);
		if (rl >= GPON_ONU_IO_BUF_SIZE)
			rl = GPON_ONU_CLI_DROP;        /* vendor caps at 10599 */
		cmdbuf[rl] = 0;
		io_write_all(1, cmdbuf, rl);
		if (rl == 0 || cmdbuf[rl - 1] != '\n')
			io_write_all(1, "\n", 1);
	}
	close(fd);
	return rc;                                     /* -1 → 255 */
}
