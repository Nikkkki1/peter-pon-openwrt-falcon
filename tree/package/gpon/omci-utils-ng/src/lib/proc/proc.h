/* SPDX-License-Identifier: GPL-2.0-only */
/* proc.h — start a program without a shell and wait for it with a deadline (MIPS programs).
 * Why ours: musl's posix_spawn does the start (proc_spawn calls it); what it cannot express is kept: a bare name searched in a
 * FIXED list, PROC_PATH (posix_spawnp reads the caller's PATH), and the bounded wait — TERM, a 500 ms grace, KILL, and the
 * child ALWAYS reaped — plus the capture of a child's stdout within the same deadline. */
#ifndef LIB_PROC_H
#define LIB_PROC_H

#include "base/base.h"

/* Spawn argv[0] (ABSOLUTE path, or a bare name searched in PROC_PATH, execvp's rule: EACCES remembered, ENOENT/ENOTDIR
 * skipped) with argv/envp arrays. NEVER a shell, never fork(): musl's posix_spawn (CLONE_VM|CLONE_VFORK, every signal blocked
 * around it, the exec failure REPORTED as -errno, never a silent exit 127). envp == NULL -> a minimal fixed environment (PATH
 * only), never the caller's. Returns the pid.
 * THE CHILD ALWAYS STARTS CLEAN: no signal blocked and every signal at its default action (POSIX_SPAWN_SETSIGMASK
 * with an empty mask + POSIX_SPAWN_SETSIGDEF with every signal). Without that a child inherits the CALLING THREAD's mask and
 * the process's ignored signals across the exec — a module thread of omci_ngd blocks every signal (ngd_mod.h) and the process
 * ignores SIGPIPE, so its children (the EEPROM monitor's config_onu, ocal's fw_setenv) ignored proc_wait's SIGTERM until the
 * SIGKILL 500 ms later, and started with SIGPIPE ignored.
 * io (NULL = stdio inherited): in / out / err = PROC_INHERIT, PROC_NULL (/dev/null), or an fd >= 0 to dup2 onto it (the same fd:
 * kept across the exec). opt (NULL = none): keep[0.. nkeep-1] = further descriptors the child keeps at their own numbers (their
 * close-on-exec cleared in the child only — omci_ngd's guardian gets its page and the driver handles so); setsid = the child
 * leads a session of its own (POSIX_SPAWN_SETSID), a DETACHED start: still the caller's child — the caller reaps it by pid
 * (WNOHANG from its loop), or init does once the caller has exited. */
#define PROC_PATH "/usr/sbin:/usr/bin:/sbin:/bin"      /* OpenWrt's default PATH: every GPON program is in /usr/sbin */
#define PROC_INHERIT (-1)
#define PROC_NULL (-2)
struct proc_io { int in, out, err; };
struct proc_opt { bool setsid; const int *keep; u32 nkeep; };
int proc_spawn(const char *const argv[], const char *const envp[], const struct proc_io *io, const struct proc_opt *opt);
int proc_wait(int pid, int timeout_ms);
#ifdef PROC_TEST_HOOKS
void proc_wait_pidfd_set(bool on);
u32 proc_wait_backoff_sleeps(void);
u32 proc_wait_backoff_sleeps_exited(void);
#endif
/* spawn + wait + capture stdout into buf (NUL-terminated; truncation reported as -ENOBUFS after reaping). The exit status
 * through *status. The capture pipe is read with poll, bounded by timeout_ms. The child gets the minimal environment and this
 * process's stderr: proc_capture_ex(argv, NULL, PROC_INHERIT, …). */
long proc_capture(const char *const argv[], char *buf, size_t cap, int timeout_ms, int *status);
#define PROC_STDOUT (-3)
long proc_capture_ex(const char *const argv[], const char *const envp[], int err, char *buf, size_t cap, int timeout_ms,
		     int *status, bool *truncated);

#endif
