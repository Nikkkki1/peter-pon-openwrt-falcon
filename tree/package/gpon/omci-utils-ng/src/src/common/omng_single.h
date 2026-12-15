/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_SINGLE_H
#define OMNG_SINGLE_H

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#define OMNG_SINGLE_DIR "/var/run/omci-ng"

/* Returns the held lock's fd (>= 0, keep it open), -1 when ANOTHER copy holds it (a message is printed on stderr naming its
 * pid when known), or -2 when the lock could not be taken for another reason (the caller runs unguarded; *why says what). */
static inline int omng_single_take(const char *prog, const char *path, const char **why)
{
	*why = NULL;
	(void)mkdir(OMNG_SINGLE_DIR, 0755);
	int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0644);
	if (fd < 0) { *why = strerror(errno); return -2; }
	if (flock(fd, LOCK_EX | LOCK_NB) == 0) {
		char b[16];
		int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
		if (ftruncate(fd, 0) == 0 && n > 0) (void)!pwrite(fd, b, (size_t)n, 0);
		return fd;
	}
	int e = errno;
	if (e != EWOULDBLOCK) { close(fd); *why = strerror(e); return -2; }
	char b[16] = { 0 };
	ssize_t n = pread(fd, b, sizeof b - 1, 0);
	close(fd);
	int pid = 0;
	for (ssize_t i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++) pid = pid * 10 + (b[i] - '0');
	if (pid > 0)
		dprintf(2, "%s: another %s is already running (pid %d); this one exits\n", prog, prog, pid);
	else
		dprintf(2, "%s: another %s is already running; this one exits\n", prog, prog);
	return -1;
}

#endif
