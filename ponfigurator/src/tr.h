/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the transport — how the engine reaches a module. Two backends with the same three primitives:
 *
 *   ssh  (tr_ssh.c)  libssh2 over mbedTLS, password login (keyboard-interactive answered with the same password when the server
 *                    offers only that), the old algorithms the vendors' dropbear needs. The host key is shown and accepted for
 *                    the session, never stored (every unit makes a new one on a fresh overlay).
 *   sim  (tr_sim.c)  a simulated module: a local directory tree driven through a pipe by a helper program (the tests' module
 *                    simulator, named by the environment variable PONF_SIM_ENV). The address is "sim:<the tree>".
 *
 * THE PRIMITIVES
 *   tr_run    run ONE shell command on the module: its stdout, stderr and exit code kept apart, binary safe, stdin bytes fed to
 *             it (then end of file), a time limit after which the command is abandoned (timed_out; its channel closed).
 *             A TRANSFER (tr_run_sink with still_ms, and the primitives below) has no limit on its whole time, only on its
 *             stillness: as long as bytes move it goes on, and when none has moved for TR_STILL_MS the connection has stopped.
 *             Each command and every byte are told to the run's progress (bar.h).
 *   tr_send   a file onto the module by streaming it into `cat > PATH` and comparing the md5 the module's md5sum computes over
 *             what it wrote with the md5 of the bytes sent (the vendors' sshd has no scp or sftp). The module's /tmp is its
 *             memory: a file larger than what is free there is not sent, and one that arrives cut short is removed there
 *   tr_fetch  a file (or a partition's device) from the module: its bytes on stdout and, in the same command, the module's md5sum
 *             of the same path on stderr — compared with the md5 of what arrived
 * A command is the text of ONE `sh -c` on the module; each command starts its own shell, so nothing (cwd, variables) carries over.
 */
#ifndef PONF_TR_H
#define PONF_TR_H

#include "ponf.h"

#define PONF_SIM_ENV "PONFIGURATOR_SIM"
/* the start of every command this program sends: an SSH session on a vendor firmware may begin with a short PATH, and the
 * programs live in /usr/sbin, /sbin and /opt/lantiq/bin as well */
#define TR_PATH_SET "PATH=/usr/sbin:/usr/bin:/sbin:/bin:/opt/lantiq/bin:$PATH; export PATH; "
#define TR_DEFAULT_PORT "22"

struct tr_res {
	struct buf out, err;
	int rc;            /* the command's exit code; -1 when it ended by a signal or none was reported */
	bool timed_out;    /* the time limit passed: what out / err hold arrived before it */
};
void tr_res_free(struct tr_res *r);
void tr_err_text(const struct tr_res *r, char *out, size_t cap);   /* what the command printed as an error, on one line, for a message */

/* a consumer of stdout as it arrives (tr_run_sink): 0 = go on, other = stop (the command is abandoned like a timeout) */
typedef int (*tr_sink)(void *ctx, const void *p, size_t n);

struct transport;
struct tr_ops {
	int (*run)(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, unsigned still_ms,
		   tr_sink sink, void *sctx, struct tr_res *r);
	void (*close)(struct transport *t);
};
struct transport {
	const struct tr_ops *ops;
	void *impl;
	const char *kind;          /* "ssh" | "sim" */
	char address[256];         /* as given */
	char host_key_type[32];    /* ssh: "ssh-rsa", "ecdsa-sha2-nistp256", ... */
	char host_key_sha256[64];  /* ssh: "SHA256:<base64>", as OpenSSH prints a fingerprint */
	char kex[64], cipher[64];  /* ssh: what the handshake agreed */
	char err[512];             /* the last failure, in words */
	bool lost;                 /* the connection is gone: no further command can run */
	bool still;                /* because nothing moved on it (t->err says for how long) */
	bool cleaning;             /* tr_clean's command: a stop asked for does not end it */
};

/* open: address "host", "host:port", "[v6]:port" or "sim:<dir>". password NULL with a key file in PONF_KEY_ENV: key login.
 * 0 ok, -1 failed (t->err) */
#define PONF_KEY_ENV "PONFIGURATOR_KEY_FILE"
int tr_open(struct transport *t, const char *address, const char *login, const char *password, unsigned timeout_ms);
void tr_close(struct transport *t);
#define TR_STILL_MS 60000u
/* 0 = the command ran (or timed out: r->timed_out) and r holds its result; -1 = the transport failed (t->err, t->lost): the
 * connection ended, or nothing moved for still_ms. timeout_ms, still_ms: 0 = no such limit */
int tr_run(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, struct tr_res *r);
int tr_run_sink(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, unsigned still_ms,
		tr_sink sink, void *sctx, struct tr_res *r);
/* 0 = written and the module's md5 equals the sent bytes'; -1 transport failure; -2 the command failed (t->err: its stderr)
 * or the file does not fit in the module's memory (nothing sent);
 * -3 the md5 differs (t->err names both) */
int tr_send(struct transport *t, const void *data, size_t n, const char *path);
/* the same results for a fetch into out */
int tr_fetch(struct transport *t, const char *path, struct buf *out);

/* a device or file read ONCE: its bytes to sink as they arrive, and in the same command the module's md5sum of exactly those
 * bytes (tee into md5sum through a fifo in the module's /tmp, as the board scripts' own `read` does — a partition the firmware
 * writes while it runs reads the same only once). 0 = read, *bytes and md5 (32 hex) set; -1 transport failure; -2 the read
 * failed on the module (t->err) */
int tr_stream(struct transport *t, const char *path, tr_sink sink, void *sctx, uint64_t *bytes, char md5[33]);
/* the run was asked to stop (bar.h): nothing more is started, and the command that runs is ended as one past its limit is, the
 * connection staying (the backends ask; t->err says so) */
bool tr_stopped(struct transport *t);
/* what this program left on the module removed by cmd, also when the run was stopped or failed; its result does not matter */
void tr_clean(struct transport *t, const char *cmd);
/* the connection given up because nothing moved on it for still_ms: t->lost, t->still, t->err (the backends) */
void tr_still(struct transport *t, unsigned still_ms);

/* the backends */
int tr_ssh_open(struct transport *t, const char *host, const char *port, const char *login, const char *password,
		unsigned timeout_ms);
int tr_sim_open(struct transport *t, const char *dir, const char *login, const char *password, unsigned timeout_ms);
/* the SSH library's version and what it was built with, for --version */
const char *tr_ssh_version(void);

#endif
