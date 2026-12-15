/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_stall.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>

#define CS_OUT_CAP (96u * 1024u)
#define CS_FILE_CAP (32u * 1024u)
#define CS_STACK_BYTES 8192u           /* how far above sp the code addresses are looked for */
#define CS_STACK_ADDRS 48u             /* at most this many per thread */
#define CS_FD_MAX 64u

static char out[CS_OUT_CAP];
static char fbuf[CS_FILE_CAP];
static struct cs_map maps[CS_MAP_MAX];
static u32 nmaps;

/* <root><path> into fbuf (NUL-terminated); bytes read or -errno */
static long slurp(const char *root, const char *path)
{
	char p[160];
	snprintf(p, sizeof p, "%s%s", root, path);
	int fd = open(p, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	if (fd < 0) { fbuf[0] = 0; return fd; }
	long n = 0, r;
	while (n < (long)CS_FILE_CAP - 1 && ((r = read(fd, fbuf + n, CS_FILE_CAP - 1 - (size_t)n)) > 0 || (r < 0 && errno == EINTR)))
		if (r > 0) n += r;
	close(fd);
	fbuf[n] = 0;
	return n;
}

static void chomp(char *s)
{
	size_t n = strlen(s);
	while (n && (s[n - 1] == '\n' || s[n - 1] == ' ')) s[--n] = 0;
}

static void maps_section(strbuf *sb, const char *root, int pid)
{
	char p[48];
	snprintf(p, sizeof p, "/proc/%d/maps", pid);
	nmaps = 0;
	sb_puts(sb, "== executable mappings and the stacks (/proc/<pid>/maps)\n");
	if (slurp(root, p) < 0) { sb_puts(sb, "  unreadable\n"); return; }
	for (char *l = fbuf; *l;) {
		char *e = strchr(l, '\n');
		if (e) *e = 0;
		struct cs_map m;
		bool x, st;
		if (cs_map_parse(l, &m, &x, &st) && (x || st)) {
			sb_printf(sb, "  %s\n", l);
			if (x && nmaps < CS_MAP_MAX) maps[nmaps++] = m;
		}
		if (!e) break;
		l = e + 1;
	}
}

/* the lines of a status file the capture keeps */
static void status_lines(strbuf *sb, const char *text)
{
	static const char *const keep[] = { "SigPnd:", "ShdPnd:", "SigBlk:", "SigIgn:", "SigCgt:", "Cpus_allowed_list:",
					     "voluntary_ctxt_switches:", "nonvoluntary_ctxt_switches:" };
	for (const char *l = text; *l;) {
		const char *e = strchr(l, '\n');
		size_t n = e ? (size_t)(e - l) : strlen(l);
		for (u32 i = 0; i < ARRAY_LEN(keep); i++)
			if (strncmp(l, keep[i], strlen(keep[i])) == 0) {
				sb_puts(sb, "    ");
				sb_putn(sb, l, (u32)n);
				sb_putc(sb, '\n');
			}
		if (!e) break;
		l = e + 1;
	}
}

static void ustack(strbuf *sb, int memfd, unsigned long sp)
{
	static unsigned long w[CS_STACK_BYTES / sizeof(unsigned long)];
	u32 got = 0;
	if (memfd < 0) { sb_puts(sb, "    user stack: /proc/<pid>/mem unreadable\n"); return; }
	while (got < CS_STACK_BYTES) {                   /* in 1 KiB steps: the stack's top ends the read */
		long r = pread(memfd, (char *)w + got, 1024, (s64)(sp + got));
		if (r < 0) r = -errno;
		if (r <= 0) break;
		got += (u32)r;
		if (r < 1024) break;
	}
	sb_printf(sb, "    user stack: %u bytes read above sp, code addresses in order:\n", got);
	if (!cs_scan(sb, w, got / (u32)sizeof(unsigned long), maps, nmaps, CS_STACK_ADDRS, "     "))
		sb_puts(sb, "     (none)\n");
}

static void thread(strbuf *sb, const char *root, int pid, const char *tid, int memfd)
{
	char p[80], comm[32] = "?";
	snprintf(p, sizeof p, "/proc/%d/task/%.11s/comm", pid, tid);
	if (slurp(root, p) > 0) { chomp(fbuf); strlcpy(comm, fbuf, sizeof comm); }
	sb_printf(sb, "-- thread %s (%s)\n", tid, comm);
	snprintf(p, sizeof p, "/proc/%d/task/%.11s/stat", pid, tid);
	struct cs_stat st;
	if (slurp(root, p) > 0 && cs_stat_parse(fbuf, &st))
		sb_printf(sb, "    state %c · cpu %d · policy %lu rt_priority %lu · utime %lu stime %lu ticks\n", st.state, st.cpu,
			     st.policy, st.rtprio, st.utime, st.stime);
	else
		sb_puts(sb, "    stat unreadable\n");
	snprintf(p, sizeof p, "/proc/%d/task/%.11s/wchan", pid, tid);
	if (slurp(root, p) >= 0) { chomp(fbuf); sb_printf(sb, "    wchan %s\n", fbuf[0] ? fbuf : "0"); }
	snprintf(p, sizeof p, "/proc/%d/task/%.11s/status", pid, tid);
	if (slurp(root, p) > 0) status_lines(sb, fbuf);
	snprintf(p, sizeof p, "/proc/%d/task/%.11s/syscall", pid, tid);
	long nr = 0;
	unsigned long sp = 0, pc = 0;
	bool have = false;
	if (slurp(root, p) > 0) {
		chomp(fbuf);
		sb_printf(sb, "    syscall %s\n", fbuf);
		have = cs_syscall_parse(fbuf, &nr, &sp, &pc);
	}
	if (have) {
		sb_puts(sb, "    pc ");
		if (!cs_addr(sb, maps, nmaps, pc)) sb_printf(sb, "0x%lx", pc);
		sb_putc(sb, '\n');
	}
	snprintf(p, sizeof p, "/proc/%d/task/%.11s/stack", pid, tid);
	if (slurp(root, p) > 0) {
		sb_puts(sb, "    kernel stack:\n");
		for (char *l = fbuf; *l;) {
			char *e = strchr(l, '\n');
			if (e) *e = 0;
			if (*l) sb_printf(sb, "      %s\n", l);
			if (!e) break;
			l = e + 1;
		}
	}
	if (have) ustack(sb, memfd, sp);
}

/* the decimal entries of <root><dir>, in directory order, into names[] (at most max); count */
static u32 list_dir(const char *root, const char *dir, char names[][12], u32 max)
{
	static u8 buf[4096] __attribute__((aligned(8)));
	char p[96];
	u32 n = 0;
	snprintf(p, sizeof p, "%s%s", root, dir);
	int fd = open(p, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
	if (fd < 0) return 0;
	for (;;) {
		long got = posix_getdents(fd, buf, sizeof buf, 0);
		if (got < 0) got = -errno;
		if (got <= 0) break;
		for (long o = 0; o + 19 < got;) {
			u16 reclen;                              /* struct linux_dirent64: ino 8, off 8, reclen 2, type 1, name */
			memcpy(&reclen, buf + o + 16, sizeof reclen);
			const char *name = (const char *)buf + o + 19;
			if (!reclen) break;
			bool num = name[0] >= '0' && name[0] <= '9' && strlen(name) < 12;
			for (const char *c = name; num && *c; c++) num = *c >= '0' && *c <= '9';
			if (num && n < max) strlcpy(names[n++], name, 12);
			o += reclen;
		}
	}
	close(fd);
	return n;
}

static int write_atomic(const char *path, const void *data, size_t len, int mode)
{
	char tmp[160];
	if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp) return -ENAMETOOLONG;   /* never a truncated name */
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, mode);
	if (fd < 0) return -errno;
	long w = io_write_all(fd, data, len);
	close(fd);
	if (w != (long)len) { unlink(tmp); return w < 0 ? (int)w : -EIO; }
	int r = rename(tmp, path);
	if (r < 0) r = -errno;
	if (r < 0) unlink(tmp);
	return r;
}

static void rotate(const char *dir, const char *cur, const char *old)
{
	char a[160], b[160];
	snprintf(a, sizeof a, "%s/%s", dir, cur);
	snprintf(b, sizeof b, "%s/%s", dir, old);
	rename(a, b);                                     /* ENOENT: no previous capture */
}

/* the recording (omcid's log), byte for byte (mode 0600); a line in the text says how it went */
static void copy_trace(strbuf *sb, const char *root, const char *trace, const char *dir)
{
	static char tb[CS_FILE_CAP];
	char src[160], dst[160], tmp[168];
	snprintf(src, sizeof src, "%s%s", root, trace);
	snprintf(dst, sizeof dst, "%s/%s", dir, CO_STALL_TRACE);
	snprintf(tmp, sizeof tmp, "%s.new", dst);
	int in = open(src, O_RDONLY | O_CLOEXEC, 0);
	if (in < 0) in = -errno;
	if (in < 0) { sb_printf(sb, "== OMCI recording: %s not copied (open: %d)\n", trace, in); return; }
	int o = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
	if (o < 0) o = -errno;
	long total = 0, r = 0;
	if (o >= 0) {
		while ((r = read(in, tb, sizeof tb)) > 0 || (r < 0 && errno == EINTR)) {
			if (r <= 0) continue;
			if (io_write_all(o, tb, (size_t)r) != r) { r = -EIO; break; }
			total += r;
		}
		close(o);
	}
	close(in);
	if (o < 0 || r < 0 || rename(tmp, dst) < 0) {
		unlink(tmp);
		sb_printf(sb, "== OMCI recording: copy FAILED (%d)\n", o < 0 ? o : (int)r);
		return;
	}
	sb_printf(sb, "== OMCI recording: %ld bytes copied to %s (read it with: omci_trace --file %s --mask)\n", total, dst, dst);
}

int co_omcid_stall_capture(const char *root, int pid, const char *why, const char *dir, const char *trace)
{
	static char tids[64][12], fds[CS_FD_MAX][12];
	strbuf sb;
	char p[96], up[32] = "?";
	sb_init(&sb, out, sizeof out);
	if (slurp(root, "/proc/uptime") > 0) {
		char *sp = strchr(fbuf, ' ');
		if (sp) *sp = 0;
		strlcpy(up, fbuf, sizeof up);
	}
	sb_printf(&sb, "# omcid stall capture: %s\n# pid %d · uptime %s s\n"
		     "# what it holds: thread states, kernel wait points, syscalls, CODE addresses (file+offset) — no data words\n",
		     why, pid, up);
	snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
	long n = slurp(root, p);
	if (n > 0) {
		for (long i = 0; i < n - 1; i++) if (!fbuf[i]) fbuf[i] = ' ';
		sb_printf(&sb, "# %s\n", fbuf);
	}
	maps_section(&sb, root, pid);
	snprintf(p, sizeof p, "%s/proc/%d/mem", root, pid);
	int memfd = open(p, O_RDONLY | O_CLOEXEC, 0);
	if (memfd < 0) memfd = -errno;
	snprintf(p, sizeof p, "/proc/%d/task", pid);
	u32 nt = list_dir(root, p, tids, ARRAY_LEN(tids));
	sb_printf(&sb, "== %u thread(s)\n", nt);
	for (u32 i = 0; i < nt; i++) thread(&sb, root, pid, tids[i], memfd);
	if (memfd >= 0) close(memfd);
	snprintf(p, sizeof p, "/proc/%d/fd", pid);
	u32 nf = list_dir(root, p, fds, CS_FD_MAX);
	sb_printf(&sb, "== %u open descriptor(s)\n", nf);
	for (u32 i = 0; i < nf; i++) {
		char l[160], t[128];
		if (snprintf(l, sizeof l, "%s/proc/%d/fd/%.11s", root, pid, fds[i]) >= (int)sizeof l) continue;
		long k = readlink(l, t, sizeof t - 1);
		if (k < 0) k = 0;
		t[k] = 0;
		sb_printf(&sb, "  %s -> %s\n", fds[i], t);
	}
	rotate(dir, CO_STALL_TRACE, CO_STALL_TRACE1);
	if (trace) copy_trace(&sb, root, trace, dir);
	if (!sb_ok(&sb)) sb_puts(&sb, "");             /* full: what fitted is kept (strbuf stops at the cap) */
	rotate(dir, CO_STALL_TXT, CO_STALL_TXT1);
	char path[160];
	snprintf(path, sizeof path, "%s/%s", dir, CO_STALL_TXT);
	return write_atomic(path, out, strlen(out), 0644);
}
