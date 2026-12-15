/* SPDX-License-Identifier: GPL-2.0-only */
#include "pipe_client.h"
#include "pipe_cli.h"
#include "str/str.h"
#include <string.h>

static char req[PC_REQ_MAX + 1];
_Static_assert(PC_REQ_MAX == 63999u, "the too-long message below spells the limit out");
#define PC_TOO_LONG "Error: command too long (max 63999 bytes incl. newline); nothing sent\n"

static void usage(int fd, const char *name, const char *server, const char *nums)
{
	pc_say(fd, "usage: ", name, "_pipe [", nums, "] <command> [arguments]\n"
	       "  sends one command to ", server, " and prints its answer; '", name, "_pipe help' lists the commands.\n", NULL);
	if (str_eq(nums, "0"))
		pc_say(fd, "  0: the pipe number of the vendor's command line (", server, " has only 0; it may be left out).\n", NULL);
	else
		pc_say(fd, "  ", nums, ": the pipe to use (default 0).\n", NULL);
}

int pc_cli_main(int argc, char **argv, const char *name, const char *server, const char *nums, pc_send_fn send)
{
	pc_process_init();
	int num = 0, i = 1;
	if (argc > 1 && (str_eq(argv[1], "0") || str_eq(argv[1], "1") || str_eq(argv[1], "2"))) {
		num = argv[1][0] - '0';
		i = 2;
	}
	if (i < argc && argv[i][0] == '-' && argv[i][1]) {
		if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage(1, name, server, nums);
			return 0;
		}
		pc_say(2, name, "_pipe: unknown option '", argv[i], "' (a command never starts with -); nothing sent\n", NULL);
		usage(2, name, server, nums);
		return 2;
	}
	strbuf sb;
	sb_init(&sb, req, sizeof req);           /* holds at most PC_REQ_MAX bytes + NUL */
	for (int k = i; k < argc; k++) {
		if (strchr(argv[k], '\n')) {
			char d[12];
			pc_say(2, "Error: newline in argument ", pc_itoa(k, d), " (it would inject a second ", name,
			       " command); nothing sent\n", NULL);
			return 1;
		}
		sb_puts(&sb, argv[k]);
		if (k < argc - 1) sb_putc(&sb, ' ');
	}
	sb_putc(&sb, '\n');
	if (!sb_ok(&sb)) {
		pc_say(2, PC_TOO_LONG, NULL);
		return 1;
	}
	return send(num, req, sb.len);
}
