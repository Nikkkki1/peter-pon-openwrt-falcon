/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv, char **envp)
{
	const char *cmd = argc > 1 ? argv[1] : "";
	const char *cls = argc > 2 ? argv[2] : "";
	const char *inst = argc > 3 ? argv[3] : "";
	(void)envp;
	/* a person's --help / -h gets the usage (omcid never passes a word starting with '-': its commands are names such
	 * as MIB_RESET), and any other such word is a usage error (it was logged as a command) */
	if (cmd[0] == '-' && cmd[1]) {
		bool help = !strcmp(cmd, "--help") || !strcmp(cmd, "-h");
		if (!help) dprintf(2, "omci_hook: unknown option '%s'\n", cmd);
		dprintf(help ? 1 : 2, "usage: omci_hook <command> <class> <instance>\n"
			"  omcid's callback: it prints \"[omcid-hook] cmd <command> class <class> instance <instance>\" and exits 0\n");
		return help ? 0 : 2;
	}
	dprintf(1, "[omcid-hook] cmd %s class %s instance %s\n", cmd, cls, inst);
	return 0;
}
