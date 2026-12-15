/* SPDX-License-Identifier: GPL-2.0-only */
/* sfp_io_rt.c — the drop-in's device seam: plain syscalls (see sfp_io.h). */
#include "sfp_io.h"
#include "slog/slog.h"
#include "omng_paths.h"
#include "proc/proc.h"
#include "mono/mono.h"
#include <syslog.h>
#include <sys/wait.h>
#include "io/io.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/stat.h>

int sio_open(const char *path) { int fd = open(path, O_RDWR | O_CLOEXEC, 0644); return fd < 0 ? -errno : fd; }
int sio_close(int fd) { return close(fd) ? -errno : 0; }
int sio_ioctl(int fd, u32 req, void *arg)
{
	int r;
	do r = ioctl(fd, req, arg); while (r < 0 && errno == EINTR);
	return r < 0 ? -errno : r;
}
#ifndef SIO_PROGRAM_PATH
#define SIO_PROGRAM_PATH OMNG_PROGRAM_PATH
#endif
#define SIO_KIDS 4u                                   /* a host write is saved at most every 30 s, plus one reboot */
static struct { int pid; char what[48]; } kids[SIO_KIDS];

void sio_reap(void)
{
	for (u32 i = 0; i < SIO_KIDS; i++) {
		if (kids[i].pid <= 0) continue;
		int st = 0;
		long w;
		while ((w = waitpid(kids[i].pid, &st, WNOHANG)) < 0 && errno == EINTR) {}
		if (w == 0) continue;                                 /* still running */
		if (w > 0 && !(WIFEXITED(st) && WEXITSTATUS(st) == 0))
			slog(LOG_ERR, "%s ended with status 0x%x", kids[i].what, (u32)st);
		kids[i].pid = 0;                                      /* reaped (or not ours any more: ECHILD) */
	}
}

static int detach(const char *const argv[], const char *what)
{
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	struct proc_opt detached = { .setsid = true };
	u32 i;
	sio_reap();
	for (i = 0; i < SIO_KIDS && kids[i].pid > 0; i++) {}
	if (i == SIO_KIDS) return -EBUSY;                             /* never: see SIO_KIDS */
	int pid = proc_spawn(argv, NULL, &io, &detached);
	if (pid < 0) return pid;
	kids[i].pid = pid;
	strlcpy(kids[i].what, what, sizeof kids[i].what);
	return 0;
}

/* the one reboot every omci-utils-ng program does (omng_reboot.h), started as omcid starts it: `omng reboot_unit` — a fresh
 * process runs the sequence (and detaches it) and exits at once */
int sio_reboot(const char *why)
{
	const char *const argv[] = { SIO_PROGRAM_PATH, "reboot_unit", "--who", "sfp_i2c", "--why", why, NULL };
	return detach(argv, "the reboot command (omng reboot_unit)");
}

/* `omng config_onu host_identity <fields>` (stdio on /dev/null, the minimal environment, every signal unblocked and at
 * its default). Waited for (wait_ms > 0): up to wait_ms (TERM, grace, KILL after it). Detached (0): its own session, reaped by
 * sio_reap. */
int sio_handover(const char *fields, int wait_ms)
{
	char f[128];
	strlcpy(f, fields, sizeof f);
	const char *const argv[] = { SIO_PROGRAM_PATH, "config_onu", "host_identity", f, NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	if (wait_ms > 0) {
		int pid = proc_spawn(argv, NULL, &io, NULL);
		if (pid < 0) return pid;
		int st = proc_wait(pid, wait_ms);
		if (st < 0) return st;
		return WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -EAGAIN;
	}
	return detach(argv, "config_onu host_identity (the router's EEPROM write)");
}
int sio_poll(struct pollfd *fds, u32 n, int timeout_ms) { int r = poll(fds, n, timeout_ms); return r < 0 ? -errno : r; }
long sio_read_vpe1_stats(char *buf, u32 cap) { return io_read_file(SFP_VPE1_STATS_PATH, buf, cap); }
long sio_read_chip_a0(u8 *buf, u32 cap) { return io_read_file(SFP_CHIP_A0_PATH, (char *)buf, cap); }
/* the driver takes the whole image in ONE call and returns only when the write is over; a partial or repeated write is never
 * made here (a second call would be a second write) */
long sio_write_chip_a0(const u8 *img, u32 len)
{
	int fd = open(SFP_CHIP_A0_PATH, O_WRONLY | O_CLOEXEC);
	if (fd < 0) return -errno;
	long r = write(fd, img, len);
	if (r < 0) r = -errno;
	close(fd);
	return r;
}
int sio_chip_a0_writable(void)
{
	struct stat st;
	if (stat(SFP_CHIP_A0_PATH, &st)) return -errno;
	return (st.st_mode & S_IWUSR) ? 1 : 0;
}
int sio_write_file(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	long r = io_write_all(fd, text, strlen(text));
	close(fd);
	return r < 0 ? (int)r : 0;
}
