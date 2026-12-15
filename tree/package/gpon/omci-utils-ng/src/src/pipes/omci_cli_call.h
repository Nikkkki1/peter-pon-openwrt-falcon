/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCI_CLI_CALL_H
#define OMCI_CLI_CALL_H

#include "base/base.h"

/* where the reply's text goes: buf == NULL -> written to fd (all of it); else at most cap - 1 bytes into buf, NUL-terminated,
 * the length in len (the rest of the reply is still read, and dropped) */
struct omci_cli_out {
	int fd;
	char *buf;
	u32 cap, len;
};

/* the request (len bytes: one command line, more lines separated by '\n'; a request that is only "\n" is answered at once
 * with nothing, as lib_cli ran nothing for it), within total_ms (omcid busy: asked again until then). 0 = the whole reply
 * delivered; 1 = a failure, said in one plain line on err_fd (none when err_fd < 0). */
int omci_cli_call(const char *req, u32 len, struct omci_cli_out *out, u32 total_ms, int err_fd);

/* OMCI_PIPE_TOTAL_MS from the environment (decimal ms, 1..3600000), else 30000 */
u32 omci_cli_total_ms(void);

#endif
