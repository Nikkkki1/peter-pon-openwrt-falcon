/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define OMCI_MIB "/usr/bin/omci_mib"

int main(int argc, char **argv, char **envp)
{
	static char name[] = "omci_mib";
	(void)argc;
	argv[0] = name;
	execve(OMCI_MIB, argv, envp);
	int e = errno;
	if (e == ENOENT)
		dprintf(2, "omng mib: the MIB viewer is not installed (" OMCI_MIB " is in the package omci-utils-ng-assist)\n");
	else
		dprintf(2, "omng mib: cannot run " OMCI_MIB ": %s\n", strerror(e));
	return 2;
}
