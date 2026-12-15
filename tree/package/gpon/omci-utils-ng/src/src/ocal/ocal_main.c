/* SPDX-License-Identifier: GPL-2.0-only */
#include "ocal.h"
#include "str/str.h"
#include <stdio.h>
#ifdef OCAL_HOSTED_TEST
#include "ngd_mod.h"
#endif

static const char ocal_main_usage[] =
	"usage: ocal\n"
	"The optical calibration server. It runs inside omci_ngd (/etc/init.d/omci_ngd) and takes commands\n"
	"on /tmp/pipe/ocal_0_cmd .. ocal_2_cmd; send them with ocal_pipe, e.g.\n"
	"  ocal_pipe help\n"
	"This command starts nothing.\n"
	"  -h, --help   show this text\n";

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc > 1) {
		if (str_eq(argv[1], "--help") || str_eq(argv[1], "-h")) {
			dprintf(1, "%s", ocal_main_usage);
			return 0;
		}
		dprintf(2, "ocal: unknown argument '%s' (it takes none)\n%s", argv[1], ocal_main_usage);
		return 2;
	}
#ifdef OCAL_HOSTED_TEST
	static struct ngd_mod m = { .name = "ocal", .run = ocal_module_run };
	return ngd_mod_host_main(&m);
#else
	dprintf(2, "ocal: the optical calibration server runs inside omci_ngd (/etc/init.d/omci_ngd); "
		   "send it commands with ocal_pipe\n");
	return 1;
#endif
}
