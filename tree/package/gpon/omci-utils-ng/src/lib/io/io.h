/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_IO_H
#define LIB_IO_H

#include "base/base.h"

/* ---- full I/O ---- */
long io_read_full(int fd, void *buf, size_t n);              /* until n or EOF; any error -errno; EINTR-retried */
long io_write_all(int fd, const void *buf, size_t n);        /* until n or error; EINTR retried, EAGAIN polled (5 s) */
long io_pread_full(int fd, void *buf, size_t n, s64 off);
long io_pwrite_all(int fd, const void *buf, size_t n, s64 off);
int io_write_str(int fd, const char *s);
/* Read a whole (small) file into buf (NUL-terminated); returns length, -EFBIG if it does not fit. */
long io_read_file(const char *path, char *buf, size_t cap);
/* Atomic replace: write `path.tmpXXXX` in the same directory (O_EXCL), fsync, fchmod(mode), rename over path, fsync the
 * directory. Readers see the old or the new file, never a torn one. mode < 0 = keep the old file's mode (0644 if none).
 * Returns 0 or -errno; the temporary is unlinked on every failure path. */
int io_replace_file(const char *path, const void *data, size_t n, int mode);
int io_set_nonblock(int fd, bool on);
int io_random(void *buf, size_t n);

/* ---- poll ---- */
/* Wait for `events` on one fd until the absolute monotonic deadline (ms, mono_ms(); 0 = no wait, UINT64_MAX = forever).
 * EINTR-retried with the remaining time. Returns revents (>0), 0 on timeout, or -errno. */
int io_poll_one(int fd, short events, u64 deadline_ms);

/* ---- locks ---- */
/* Whole-file BSD lock (flock): the lock uci (uci_open_stream) and U-Boot's fw_printenv/fw_setenv (/var/lock/fw_printenv.lock)
 * take, so it is the one that interoperates with them. timeout_ms: 0 = try once (-EWOULDBLOCK), otherwise poll with back-off
 * until the deadline (-ETIMEDOUT). */
int io_flock_timeout(int fd, int op, u32 timeout_ms);

/* ---- unix sockets by path (sockaddr_un filled, the name length checked: -ENAMETOOLONG) ---- */
int io_unix_connect(int fd, const char *path);               /* EINTR-retried */
int io_unix_bind(int fd, const char *path);

#if defined(__GLIBC__)
#include <unistd.h>
#include <sys/syscall.h>
static inline long io_host_getdents(int fd, void *buf, size_t n, int flags)
{
	(void)flags;
	return syscall(SYS_getdents64, fd, buf, n);
}
#define posix_getdents io_host_getdents
#endif

#endif
