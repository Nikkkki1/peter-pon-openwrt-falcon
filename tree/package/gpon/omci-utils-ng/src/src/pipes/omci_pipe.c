/* SPDX-License-Identifier: GPL-2.0-only */
#include "pipe_cli.h"
#include "omci_cli_call.h"
int main(int argc, char **argv, char **envp);

static int send_cli(int num, const char *req, u32 len)
{
	struct omci_cli_out out = { 1, NULL, 0, 0 };
	if (num != 0) {
		char d[12];
		pc_say(2, "Error: omcid has only pipe 0 (pipe ", pc_itoa(num, d), " asked); nothing sent\n", NULL);
		return 1;
	}
	return omci_cli_call(req, len, &out, omci_cli_total_ms(), 2);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return pc_cli_main(argc, argv, "omci", "omcid", "0", send_cli);
}
