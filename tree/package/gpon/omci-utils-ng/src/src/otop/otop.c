/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "top.h"

static const struct top_group otop_groups[] = {
	{ 0,   'c',  "configuration", NULL, otop_fmt_config, NULL, NULL },   /* PORTED; NO PLOAM pw — all optic config */
	{ 0,   'r',  "range settings", NULL, otop_fmt_range, NULL, NULL },
	{ 0,   'm',  "monitor calibr.", NULL, otop_fmt_monitor, NULL, NULL },
	{ 0,   'f',  "fusing registers", NULL, otop_fmt_fusing, NULL, NULL },
	{ 0,   's',  "status (1)", NULL, otop_fmt_status, NULL, NULL },      /* PORTED: the LuCI Overview group */
	{ 0,   'a',  "alarms", NULL, otop_fmt_alarms, NULL, NULL },
	{ 0,   'g',  "gain settings", "gainset", NULL, NULL, NULL },
	{ 0,   'T',  "temp trans table", "temptrans", NULL, NULL, NULL },
	{ 0,   't',  "temp tables", "temptable", NULL, NULL, NULL },
	{ 0,   'v',  "Version", "version", NULL, NULL, NULL },
	{ 0,   'S',  "Status (2)", "status", NULL, NULL, NULL },
};

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	struct top_ctx c = {
		.dev = "/dev/optic0",
		.procdir = "/proc/driver/optic",
		.groups = otop_groups,
		.ngroups = (int)(sizeof otop_groups / sizeof otop_groups[0]),
		.open_fail_msg = "Can't open device /dev/optic0",
		.fd = -1,
	};
	return top_main(&c, argc, argv);
}
