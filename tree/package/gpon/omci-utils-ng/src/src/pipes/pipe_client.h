/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef PIPE_CLIENT_H
#define PIPE_CLIENT_H

#include "base/base.h"

#define PC_REQ_MAX 63999u        /* lib_cli reads the request into a 64000-byte memset(0) buffer: 63999 + NUL */
#define PC_DEF_FIRST_MS 3000u    /* stock: 3 s for the first reply byte */
#define PC_DEF_TOTAL_MS 30000u   /* ours: whole reply (stock omci: 100 ms idle heuristic; stock ocal: 3 s per chunk) */
#define PC_OCAL_DRAIN_MS (10u * 60u * 1000u)

struct pc_cfg {
	const char *name;        /* "omci" | "ocal" : /tmp/pipe/<name>_<num>_{cmd,ack}, /var/lock/<name>_pipe_<num>.lock */
	int num;                 /* 0..2 */
	const char *what;        /* timeout text: "response" (omci_pipe) | "OCAL response" (ocal_pipe) */
	u32 first_ms;            /* connect budget, and first-byte budget after the request is sent */
	u32 total_ms;            /* lock-wait budget, and whole-reply budget (received AND written out) after the send */
	u32 drain_ms;            /* 0 = on a timeout, close ack (omcid ignores SIGPIPE); > 0 = a detached child reads the
	                          * rest to EOF for at most this long (ocal dies of SIGPIPE) */
	int out_fd;              /* where the reply bytes go (1) */
	/* two optional sinks, both off after pc_cfg_init, so the
	 * applets behave as before. out_buf != NULL: the reply goes to out_buf (at most out_cap-1 bytes, NUL-terminated,
	 * the length in *out_len when out_len != NULL; the rest is still read to EOF and dropped, never blocking) and
	 * out_fd is not used — no temp file, no write/read-back per request. err_fd: where the client's own error texts
	 * go (2); -1 = nowhere (a request whose stderr the original sent to /dev/null). */
	char *out_buf;
	u32 out_cap;
	u32 *out_len;
	int err_fd;
};

/* Fill defaults and apply <PFX>_TIMEOUT_MS / <PFX>_TOTAL_MS from the environment (decimal ms, 1..3600000; any
 * other value is ignored). pfx is "OCAL_PIPE" (the tests' FIFO hosts use "OMCI_PIPE"). */
void pc_cfg_init(struct pc_cfg *c, const char *name, int num, const char *what, const char *env_pfx);
/* <pfx><sfx> from the environment: decimal ms 1..3600000, else def */
u32 pc_env_ms(const char *pfx, const char *sfx, u32 def);

/* Run one request (len bytes, normally ending in '\n'). Streams the reply to c->out_fd. Prints the stock stderr
 * texts on failure. Returns the exit code the stock tool would use: 0 = reply read to EOF, 1 = any failure. */
int pc_transact(const struct pc_cfg *c, const char *req, u32 len);

/* Process hygiene every applet does first: SIGPIPE ignored (a vanished reader is EPIPE, never death), and fds 0-2
 * open (else a FIFO could be opened as fd 1 and receive our own output). */
void pc_process_init(void);

/* uClibc 0.9.33 strerror() texts for the errnos these tools can print (MIPS numbering); tmp >= 32 bytes. */
const char *pc_strerror(int err_positive, char *tmp);

/* Write the concatenation of the NULL-terminated string list to fd, in ONE write() when it fits 512 bytes (a
 * message line is never interleaved with another process's). No formatter: keeps each binary ~3 KiB smaller. */
void pc_say(int fd, ...) __attribute__((sentinel));
/* Decimal text of v into buf (>= 12 bytes); returns buf. */
const char *pc_itoa(int v, char *buf);

#endif
