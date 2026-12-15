/* SPDX-License-Identifier: GPL-2.0-only */
/* pipe_cli.h — the shared command line of omci_pipe / ocal_pipe (pipe_cli.c). */
#ifndef PIPE_CLI_H
#define PIPE_CLI_H
#include "pipe_client.h"
#include "base/base.h"
/* one request (len bytes, ending in '\n') on pipe num: the exit code (0 / 1, the stock tool's) */
typedef int (*pc_send_fn)(int num, const char *req, u32 len);
/* name "omci" / "ocal" (the program is <name>_pipe); server = what the texts call the other end; nums = the pipe numbers the
 * usage names ("0" or "0|1|2"); send = the transport */
int pc_cli_main(int argc, char **argv, const char *name, const char *server, const char *nums, pc_send_fn send);
#endif
