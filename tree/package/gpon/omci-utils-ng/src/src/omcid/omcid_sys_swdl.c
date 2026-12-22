/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_oltreq.h"
#include "omcid_swimage.h"
#include "omng_yield.h"         /* ask the logger for memory before a capture */
#include "omcid_swstream.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>

#if defined(__mips__)
#include <sys/vfs.h>          /* statfs: the capture directory must be tmpfs */

#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp ioctl
#pragma GCC poison proc_spawn omci_api_issue omci_api_issue_optic omci_api_issue_fd dev_ctl
#pragma GCC poison env_set reboot

#define DL_WINDOW_PROC "/proc/driver/onu/gpe_omci_dl_data"
#define TMPFS_MAGIC_ 0x01021994u

/* ================================================================================ the one write gate */
static int gate(const char *path)
{
	if (omcid_swdl_path_ok(path))
		return 0;
	slog(LOG_DAEMON | LOG_ERR, "[omcid] REFUSED a write to %s (not an OLT-request path)", path ? path : "?");
	return -EPERM;
}

/* replace a small file (the document, the mask, the state): temp + rename in the same directory */
static int replace(const char *path, const char *tmp, const void *data, u32 n, int mode)
{
	int fd, r;
	long w;
	if (gate(path) || gate(tmp))
		return -EPERM;
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
	if (fd < 0)
		return -errno;
	w = io_write_all(fd, data, n);
	r = close(fd);
	if (w != (long)n || r) {
		(void)unlink(tmp);
		return w < 0 ? (int)w : -EIO;
	}
	r = rename(tmp, path);
	if (r < 0) r = -errno;
	if (r)
		(void)unlink(tmp);
	return r;
}

/* ================================================================================ the document + the log */
static void hk_log(void *user, int prio, const char *line)
{
	(void)user;
	slog(LOG_DAEMON | prio, "%s", line);
}

static bool g_oltreq_due;   /* the last write of olt_requests.json failed */
static void hk_publish(void *user, const char *doc, u32 len)
{
	(void)user;
	(void)mkdir("/var/run/omci-ng", 0755);
	g_oltreq_due = replace(OMCID_OLTREQ_PATH, OMCID_OLTREQ_PATH ".tmp", doc, len, 0644) != 0;
}

bool omcid_sys_oltreq_due(void) { return g_oltreq_due; }

static bool hk_wall(void *user, u64 *s)
{
	s64 t = (s64)time(NULL);
	(void)user;
	if (t < 1600000000)
		return false;
	*s = (u64)t;
	return true;
}

static bool hk_mono(void *user, u64 *s)
{
	(void)user;
	if (mono_error() != 0)
		return false;
	*s = mono_ms() / 1000u;
	return mono_error() == 0;
}

/* ================================================================================ the software-image seams */
static long hk_mem_kb(void *user)
{
	char buf[2048];
	const char *p;
	long n = io_read_file("/proc/meminfo", buf, sizeof buf), kb = 0;
	(void)user;
	if (n <= 0)
		return -1;
	p = strstr(buf, "MemAvailable:");
	if (!p)
		return -1;
	p += 13;
	while (*p == ' ')
		p++;
	if (*p < '0' || *p > '9')
		return -1;
	while (*p >= '0' && *p <= '9')
		kb = kb * 10 + (*p++ - '0');
	return kb;
}

/* the logger gives back its history before the capture's admission reading (omcid_swimage.h "THE LOGGER GIVES BACK
 * FIRST"); bounded by OMNG_YIELD_WAIT_MS, at once when no logger runs. The paths are the allowlist's (the request, its
 * temporary, the answer the client removes) — asked of the gate first like every other write here */
static long hk_mem_yield(void *user, u32 kb)
{
	struct omng_yield_ans a;
	int r;
	(void)user;
	if (gate(OMCID_YIELD_REQ) || gate(OMCID_YIELD_TMP) || gate(OMCID_YIELD_ACK))
		return -EPERM;
	r = omng_yield_ask(OMNG_YIELD_DIR, OMNG_YIELD_LOCK, "/proc", "omcid", kb, OMNG_YIELD_WAIT_MS, &a);
	if (r == 0)
		slog(LOG_DAEMON | LOG_INFO, "[omcid] asked the logger for %u kB before an OLT image capture: it gave back %ld kB in %u ms",
		     kb, a.freed_kb, a.waited_ms);
	else if (r != -ESRCH)
		slog(LOG_DAEMON | LOG_NOTICE, "[omcid] asked the logger for %u kB before an OLT image capture: no answer in %u ms (%d)",
		     kb, a.waited_ms, r);
	return r == 0 ? a.freed_kb : r;
}

static long hk_dl_window(void *user, u8 *buf, u32 cap)
{
	int fd;
	long n;
	(void)user;
	fd = open(DL_WINDOW_PROC, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	n = io_read_full(fd, buf, cap);           /* a seq file: records of <= 0x200 bytes until EOF */
	(void)close(fd);
	return n;
}

static int g_cap_fd = -1;

static int hk_cap_begin(void *user, u32 size)
{
	struct statfs sf;
	(void)user;
	(void)size;
	if (g_cap_fd >= 0) {
		(void)close(g_cap_fd);
		g_cap_fd = -1;
	}
	(void)mkdir(OMCID_SWDL_CAPTURE_DIR, 0700);
	/* RAM only: the directory must be on tmpfs (on this image /tmp is) — anything else and nothing is captured */
	if (statfs(OMCID_SWDL_CAPTURE_DIR, &sf) != 0 || (u32)sf.f_type != TMPFS_MAGIC_)
		return -EXDEV;
	/* one image at a time: the previous one goes */
	if (!gate(OMCID_SWDL_CAPTURE_FILE))
		(void)unlink(OMCID_SWDL_CAPTURE_FILE);
	if (gate(OMCID_SWDL_CAPTURE_PART))
		return -EPERM;
	g_cap_fd = open(OMCID_SWDL_CAPTURE_PART, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (g_cap_fd < 0) g_cap_fd = -errno;
	return g_cap_fd < 0 ? g_cap_fd : 0;
}

static int hk_cap_write(void *user, const u8 *p, u32 n)
{
	(void)user;
	if (g_cap_fd < 0)
		return -EBADF;
	return io_write_all(g_cap_fd, p, n) == (long)n ? 0 : -EIO;
}

static int hk_cap_end(void *user, bool keep, char *path, u32 cap)
{
	int r = 0;
	(void)user;
	if (g_cap_fd >= 0) {
		r = close(g_cap_fd);
		g_cap_fd = -1;
	}
	if (keep && !r && !gate(OMCID_SWDL_CAPTURE_PART) && !gate(OMCID_SWDL_CAPTURE_FILE) &&
	    rename(OMCID_SWDL_CAPTURE_PART, OMCID_SWDL_CAPTURE_FILE) == 0) {
		if (path && cap)
			strlcpy(path, OMCID_SWDL_CAPTURE_FILE, cap);
		return 0;
	}
	if (!gate(OMCID_SWDL_CAPTURE_PART))
		(void)unlink(OMCID_SWDL_CAPTURE_PART);
	if (path && cap)
		path[0] = 0;
	return keep ? -EIO : 0;
}

/* the memory rule's pressure release on a COMPLETE capture (omcid_swimage.h): remove it. 0, or -errno (-ENOENT: it was gone) */
static int hk_cap_drop(void *user)
{
	(void)user;
	if (gate(OMCID_SWDL_CAPTURE_FILE))
		return -EPERM;
	return unlink(OMCID_SWDL_CAPTURE_FILE) ? -errno : 0;
}

static long hk_cap_read(void *user, u32 off, u8 *buf, u32 n)
{
	int fd;
	long r;
	(void)user;
	fd = open(OMCID_SWDL_CAPTURE_FILE, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	r = pread(fd, buf, n, (s64)off);
	if (r < 0) r = -errno;
	(void)close(fd);
	return r;
}

static int hk_pretend_load(void *user, struct omcid_swdl_pretend *p)
{
	char buf[1024];
	long n = io_read_file(OMCID_SWDL_STATE_PATH, buf, sizeof buf);
	(void)user;
	if (n <= 0)
		return -1;
	if (omcid_swdl_pretend_parse(buf, (u32)n, p) != 0) {
		slog(LOG_DAEMON | LOG_WARNING, "[omcid] %s is not a valid pretence record: ignored", OMCID_SWDL_STATE_PATH);
		return -1;
	}
	return 0;
}

static int hk_pretend_save(void *user, const struct omcid_swdl_pretend *p)
{
	char buf[1024];
	strbuf sb;
	(void)user;
	if (!p) {
		if (gate(OMCID_SWDL_STATE_PATH))
			return -EPERM;
		return unlink(OMCID_SWDL_STATE_PATH) == 0 ? 0 : -ENOENT;
	}
	sb_init(&sb, buf, sizeof buf);
	omcid_swdl_pretend_render(p, &sb);
	if (!sb_ok(&sb))
		return -ENOSPC;
	(void)mkdir("/etc/omci-ng", 0755);
	return replace(OMCID_SWDL_STATE_PATH, OMCID_SWDL_STATE_PATH ".tmp", sb.buf, sb.len, 0600);
}

static int hk_boot_id(void *user, u8 out[16])
{
	char buf[64];
	long n = io_read_file("/proc/sys/kernel/random/boot_id", buf, sizeof buf - 1u);
	u32 k = 0;
	(void)user;
	if (n <= 0)
		return -1;
	for (long i = 0; i < n && k < 32u; i++) {
		int d = hex_digit(buf[i]);
		if (buf[i] == '-')
			continue;
		if (d < 0)
			break;
		out[k / 2u] = (u8)(k & 1u ? out[k / 2u] | (u8)d : (u8)(d << 4));
		k++;
	}
	return k == 32u ? 0 : -1;
}

/* the daemon's wiring (omcid_main.c): the record's hooks and the swimage group's file seams; the caller adds the ones
 * that need the daemon (proc_mtd, test_mode, reregister) */
void omcid_sys_swdl_hooks(struct omcid_swimage_hooks *h, s32 pid)
{
	static struct omcid_oltreq_hooks oh;
	oh.user = NULL;
	oh.log = hk_log;
	oh.publish = hk_publish;
	oh.wall_s = hk_wall;
	oh.mono_s = hk_mono;
	oh.pid = pid;
	omcid_oltreq_hooks_set(&oh);
	h->dl_window = hk_dl_window;
	h->mem_kb = hk_mem_kb;
	h->mem_yield = hk_mem_yield;
	h->cap_begin = hk_cap_begin;
	h->cap_write = hk_cap_write;
	h->cap_end = hk_cap_end;
	h->cap_drop = hk_cap_drop;
	h->cap_read = hk_cap_read;
	h->pretend_load = hk_pretend_load;
	h->pretend_save = hk_pretend_save;
	h->boot_id = hk_boot_id;
}

static int g_lfd = -1;

int omcid_sys_swstream_open(void)
{
	struct sockaddr_un a;
	int fd;
	if (g_lfd >= 0)
		return g_lfd;
	if (gate(OMNG_OLTIMG_SOCK) != 0)
		return -EPERM;
	(void)mkdir("/var/run/omci-ng", 0755);
	(void)unlink(OMNG_OLTIMG_SOCK);
	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
	if (fd < 0)
		return -errno;
	memset(&a, 0, sizeof a);
	a.sun_family = AF_UNIX;
	strlcpy(a.sun_path, OMNG_OLTIMG_SOCK, sizeof a.sun_path);
	if (bind(fd, (const struct sockaddr *)&a, sizeof a) != 0 || chmod(OMNG_OLTIMG_SOCK, 0600) != 0 || listen(fd, 4) != 0) {
		int e = -errno;
		close(fd);
		slog(LOG_DAEMON | LOG_WARNING, "[omcid] OLT image stream: %s could not be opened (%d): no stream", OMNG_OLTIMG_SOCK, e);
		return e;
	}
	g_lfd = fd;
	return fd;
}

u32 omcid_sys_swstream_pollfds(struct pollfd *pf, u32 max)
{
	u32 n = 0;
	if (max < 1u + OMCID_SWSTREAM_READERS)
		return 0;
	pf[n].fd = g_lfd;
	pf[n].events = POLLIN;
	pf[n++].revents = 0;
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++, n++) {
		pf[n].fd = omcid_swstream_fd((int)i);
		pf[n].events = (short)(POLLIN | (omcid_swstream_want_write((int)i) ? POLLOUT : 0));
		pf[n].revents = 0;
	}
	return n;
}

static long hk_send(void *user, int fd, const void *p, u32 n)
{
	ssize_t k;
	(void)user;
	k = send(fd, p, n, MSG_DONTWAIT | MSG_NOSIGNAL);
	if (k < 0)
		return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? -EAGAIN : -errno;
	return (long)k;
}

static void reader_close(int slot)
{
	int fd = omcid_swstream_fd(slot);
	omcid_swstream_detach(slot);
	if (fd >= 0)
		close(fd);
}

void omcid_sys_swstream_service(const struct pollfd *pf, u32 n)
{
	if (n < 1u + OMCID_SWSTREAM_READERS || g_lfd < 0)
		return;
	if (pf[0].revents & POLLIN) {
		for (;;) {
			int c = accept4(g_lfd, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
			if (c < 0)
				break;
			if (omcid_swstream_attach(c) < 0) {
				static const u8 busy[] = { OMNG_OLTIMG_TRUNC, 0, 0, 25, 'w','h','y','=','t','o','o',' ','m','a','n','y',' ',
							   'r','e','a','d','e','r','s',' ','a','t','=','0' };
				(void)send(c, busy, sizeof busy, MSG_DONTWAIT | MSG_NOSIGNAL);
				close(c);
			}
		}
	}
	for (u32 i = 0; i < OMCID_SWSTREAM_READERS; i++) {
		short re = pf[1u + i].revents;
		if (pf[1u + i].fd < 0 || omcid_swstream_fd((int)i) != pf[1u + i].fd)
			continue;
		if (re & POLLIN) {
			u8 b[512];
			ssize_t k = recv(pf[1u + i].fd, b, sizeof b, MSG_DONTWAIT);
			const int e = errno;
			if (k > 0)
				omcid_swstream_input((int)i, b, (u32)k);
			else if (k == 0 || (e != EAGAIN && e != EWOULDBLOCK && e != EINTR)) {
				reader_close((int)i);
				continue;
			}
		}
		if (re & (POLLERR | POLLHUP | POLLNVAL)) {
			reader_close((int)i);
			continue;
		}
		if (omcid_swstream_want_write((int)i) && omcid_swstream_flush((int)i, hk_send, NULL) != 0)
			reader_close((int)i);
	}
}
#endif

