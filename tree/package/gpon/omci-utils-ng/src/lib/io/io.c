/* SPDX-License-Identifier: GPL-2.0-only */
/* io.c — the descriptor and file COMPOSITES no C library has (io.h), over musl's system calls.
 *
 * the thin system-call wrappers (rt_open, rt_read, … ~60 of them, each `-1/errno -> -errno`) are gone —
 * every caller calls musl and reads errno itself. What is here is a behaviour musl does not offer: full reads/writes that
 * retry EINTR (and poll on EAGAIN), the bounded FIFO open/read, the atomic file replace, the flock with a deadline, a whole
 * file mapped, a unix socket by path, n random bytes or none. -errno returns (their callers propagate them), O_CLOEXEC. */
#include "base/base.h"
#include "io/io.h"
#include "str/str.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/timerfd.h>

_Static_assert(MIPS_IOC(MIPS_IOC_READ | MIPS_IOC_WRITE, 'M', 7, 1984) == _IOC(_IOC_READ | _IOC_WRITE, 'M', 7, 1984) &&
	       MIPS_IO(1, 255) == _IO(1, 255), "MIPS_IOC is musl's _IOC on MIPS");

#if __BYTE_ORDER__ != __ORDER_BIG_ENDIAN__
#error "big-endian MIPS only (U-Boot env CRC byte order)"
#endif


/* n random bytes from the kernel's CRNG — getrandom(2) with flags 0 (it blocks only until the CRNG is
 * first seeded, seconds into a boot at most), EINTR retried, a short read continued; on ENOSYS (a kernel older than 3.17)
 * /dev/urandom. 0 = all n bytes, else -errno and the buffer wiped (never a partial or a predictable value). */
int io_random(void *buf, size_t n)
{
	u8 *p = buf;
	size_t got = 0;
	int r = 0;
	while (got < n) {
		ssize_t k = getrandom(p + got, n - got, 0);
		if (k > 0) { got += (size_t)k; continue; }
		if (k < 0 && errno == EINTR) continue;
		r = k < 0 ? -errno : -EIO;
		break;
	}
	if (got < n && r == -ENOSYS) {
		int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
		r = fd < 0 ? -errno : 0;
		if (fd >= 0) {
			long k = io_read_full(fd, p, n);
			close(fd);
			r = k == (long)n ? 0 : k < 0 ? (int)k : -EIO;
			got = r ? got : n;
		}
	} else if (got == n) {
		r = 0;
	}
	if (r) explicit_bzero(buf, n);
	return r;
}

/* ------------------------------------------------------------------------------------------ full I/O */
long io_read_full(int fd, void *buf, size_t n)
{
	size_t got = 0;
	while (got < n) {
		ssize_t r = read(fd, (u8 *)buf + got, n - got);
		if (r < 0 && errno == EINTR) continue;
		if (r < 0) return -errno;   /* the bytes before it are not the file: a read error is never an early EOF */
		if (r == 0) break;
		got += (size_t)r;
	}
	return (long)got;
}

long io_write_all(int fd, const void *buf, size_t n)
{
	size_t done = 0;
	while (done < n) {
		ssize_t r = write(fd, (const u8 *)buf + done, n - done);
		if (r < 0) {
			int e = errno;
			if (e == EINTR) continue;
			if (e == EAGAIN) {                             /* nonblocking fd: wait for room, bounded */
				int p = io_poll_one(fd, POLLOUT, mono_ms() + 5000);
				if (p == 0) return -ETIMEDOUT;
				if (p < 0) return p;
				continue;
			}
			return -e;
		}
		if (r == 0) return -EIO;
		done += (size_t)r;
	}
	return (long)done;
}

long io_pread_full(int fd, void *buf, size_t n, s64 off)
{
	size_t got = 0;
	while (got < n) {
		ssize_t r = pread(fd, (u8 *)buf + got, n - got, (off_t)(off + (s64)got));
		if (r < 0 && errno == EINTR) continue;
		if (r < 0) return -errno;
		if (r == 0) break;
		got += (size_t)r;
	}
	return (long)got;
}
long io_pwrite_all(int fd, const void *buf, size_t n, s64 off)
{
	size_t done = 0;
	while (done < n) {
		ssize_t r = pwrite(fd, (const u8 *)buf + done, n - done, (off_t)(off + (s64)done));
		if (r < 0 && errno == EINTR) continue;
		if (r < 0) return -errno;
		if (r == 0) return -EIO;
		done += (size_t)r;
	}
	return (long)done;
}

int io_write_str(int fd, const char *s)
{
	long r = io_write_all(fd, s, strlen(s));
	return r < 0 ? (int)r : 0;
}

long io_read_file(const char *path, char *buf, size_t cap)
{
	if (cap == 0) return -EINVAL;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) return -errno;
	long n = io_read_full(fd, buf, cap - 1);          /* leave room for the terminator */
	if (n == (long)(cap - 1)) {
		char x;
		ssize_t more;
		do more = read(fd, &x, 1); while (more < 0 && errno == EINTR);
		if (more != 0) n = more < 0 ? -errno : -EFBIG;   /* more data than fits: never a silent cut */
	}
	close(fd);
	if (n >= 0) buf[n] = 0;
	return n;
}

int io_replace_file(const char *path, const void *data, size_t n, int mode)
{
	char tmp[288], dir[256];
	strbuf sb;
	struct stat st;
	if (mode < 0) mode = stat(path, &st) == 0 ? (int)(st.st_mode & 07777) : 0644;
	strlcpy(dir, path, sizeof dir);
	char *sl = strrchr(dir, '/');
	if (sl) *sl = 0; else strlcpy(dir, ".", sizeof dir);
	int fd = -1;
	for (int tries = 0; tries < 16; tries++) {
		sb_init(&sb, tmp, sizeof tmp);
		sb_printf(&sb, "%s.tmp%05x", path, ((u32)getpid() * 2654435761u ^ (u32)mono_us() ^ (u32)tries) & 0xfffff);
		if (!sb_ok(&sb)) return -ENAMETOOLONG;
		fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (fd >= 0) break;
		if (errno != EEXIST) return -errno;
	}
	if (fd < 0) return -EEXIST;
	long w = io_write_all(fd, data, n);
	int r = w < 0 ? (int)w : 0;
	if (!r && fchmod(fd, (mode_t)mode)) r = -errno;
	if (!r && fsync(fd)) r = -errno;
	if (close(fd) && !r) r = -errno;
	if (!r && rename(tmp, path)) r = -errno;
	if (r) { unlink(tmp); return r; }
	int dd = open(dir[0] ? dir : "/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dd >= 0) { fsync(dd); close(dd); }
	return 0;
}

int io_set_nonblock(int fd, bool on)
{
	int fl = fcntl(fd, F_GETFL);
	if (fl < 0) return -errno;
	int nf = on ? fl | O_NONBLOCK : fl & ~O_NONBLOCK;
	return nf == fl || fcntl(fd, F_SETFL, nf) == 0 ? 0 : -errno;
}

/* ------------------------------------------------------------------------------------------ poll */
int io_poll_one(int fd, short events, u64 deadline_ms)
{
	struct pollfd p = { fd, events, 0 };
	for (;;) {
		int to;
		if (deadline_ms == ~(u64)0) to = -1;
		else {
			u64 now = mono_ms();
			to = deadline_ms > now ? (int)MIN(deadline_ms - now, 0x7fffffffu) : 0;
		}
		int r = poll(&p, 1, to);
		if (r < 0 && errno == EINTR) continue;
		if (r < 0) return -errno;
		if (r == 0) return 0;
		return p.revents;
	}
}

/* ------------------------------------------------------------------------------------------ locks */
int io_flock_timeout(int fd, int op, u32 timeout_ms)
{
	if (!flock(fd, op | LOCK_NB)) return 0;
	if (errno != EWOULDBLOCK || timeout_ms == 0) return -errno;
	u64 deadline = mono_ms() + timeout_ms;
	u32 backoff = 1;
	for (;;) {
		u64 now = mono_ms();
		if (now >= deadline) return -ETIMEDOUT;
		mono_sleep_ms(MIN(backoff, (u32)(deadline - now)));
		if (backoff < 50) backoff *= 2;
		if (!flock(fd, op | LOCK_NB)) return 0;
		if (errno != EWOULDBLOCK && errno != EINTR) return -errno;
	}
}

/* ------------------------------------------------------------------------------------------ unix sockets by path */
static int fill_un(struct sockaddr_un *sa, const char *path)
{
	memset(sa, 0, sizeof *sa);
	sa->sun_family = AF_UNIX;
	size_t n = strlen(path);
	if (n >= sizeof sa->sun_path) return -ENAMETOOLONG;
	memcpy(sa->sun_path, path, n);
	return (int)(2 + n + 1);
}
int io_unix_connect(int fd, const char *path)
{
	struct sockaddr_un sa;
	int l = fill_un(&sa, path);
	if (l < 0) return l;
	int r;
	do r = connect(fd, (const struct sockaddr *)&sa, (socklen_t)l); while (r < 0 && errno == EINTR);
	return r < 0 ? -errno : 0;
}
int io_unix_bind(int fd, const char *path)
{
	struct sockaddr_un sa;
	int l = fill_un(&sa, path);
	if (l < 0) return l;
	return bind(fd, (const struct sockaddr *)&sa, (socklen_t)l) ? -errno : 0;
}
