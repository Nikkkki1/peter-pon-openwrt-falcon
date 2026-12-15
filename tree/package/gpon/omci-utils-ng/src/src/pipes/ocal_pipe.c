/* SPDX-License-Identifier: GPL-2.0-only */
#include "pipe_cli.h"
int main(int argc, char **argv, char **envp);

static int send_fifo(int num, const char *req, u32 len)
{
	struct pc_cfg c;
	pc_cfg_init(&c, "ocal", num, "OCAL response", "OCAL_PIPE");
	c.drain_ms = PC_OCAL_DRAIN_MS;
	return pc_transact(&c, req, len);
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return pc_cli_main(argc, argv, "ocal", "ocal (the optical calibration server)", "0|1|2", send_fifo);
}
