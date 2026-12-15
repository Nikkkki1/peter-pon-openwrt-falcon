/* SPDX-License-Identifier: GPL-2.0-only */
/* omng_status.c — the common status envelope (omng_status.h). */
#include "omng_status.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "parse/parse.h"
#include <time.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static void json_u4(strbuf *sb, u32 v)
{
	static const char hx[] = "0123456789abcdef";
	char e[6] = { '\\', 'u', hx[(v >> 12) & 15], hx[(v >> 8) & 15], hx[(v >> 4) & 15], hx[v & 15] };
	sb_putn(sb, e, 6);
}

static inline bool json_plain(u8 c)
{
	return c >= 0x20 && c < 0x7f && c != '"' && c != '\\';
}

/* the code point of the escaped unit at s[i] (a byte that is neither plain nor printable ASCII): a well-formed UTF-8 sequence's,
 * else the byte's own; returns the bytes it takes. ONE reading for the writer and the length below */
static u32 json_unit(const char *s, u32 i, u32 n, u32 *cp)
{
	u8 c = (u8)s[i];
	*cp = c;
	if (c >= 0xc2 && c <= 0xf4) {
		u32 need = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3, v = c & (0x3fu >> need), k = 1;
		for (; k <= need && i + k < n; k++) {
			u8 d = (u8)s[i + k];
			if ((d & 0xc0) != 0x80) break;
			v = (v << 6) | (d & 0x3fu);
		}
		if (k == need + 1 && !(need == 2 && v < 0x800) && !(need == 3 && (v < 0x10000 || v > 0x10ffff)) &&
		    !(v >= 0xd800 && v <= 0xdfff)) {
			*cp = v;
			return need + 1;
		}
	}
	return 1;
}

void omng_json_strn(strbuf *sb, const char *s, u32 n)
{
	sb_putc(sb, '"');
	for (u32 i = 0; i < n && s[i]; ) {
		u8 c = (u8)s[i];
		if (json_plain(c)) {
			u32 j = i + 1;
			while (j < n && json_plain((u8)s[j])) j++;
			if (!sb->overflow && j - i <= sb->cap - 1 - sb->len) {
				sb_putn(sb, s + i, j - i);
				i = j;
				continue;
			}
			for (; i < j; i++) sb_putc(sb, s[i]);
			continue;
		}
		if (c == '"' || c == '\\') {
			sb_putc(sb, '\\');
			sb_putc(sb, (char)c);
			i++;
			continue;
		}
		if (c >= 0x20 && c < 0x7f) {
			sb_putc(sb, (char)c);
			i++;
			continue;
		}
		u32 cp, len = json_unit(s, i, n, &cp);
		if (cp >= 0x10000) {
			json_u4(sb, 0xd800 + ((cp - 0x10000) >> 10));
			json_u4(sb, 0xdc00 + ((cp - 0x10000) & 0x3ff));
		} else {
			json_u4(sb, cp);
		}
		i += len;
	}
	sb_putc(sb, '"');
}

u64 omng_json_strn_len(const char *s, u32 n)
{
	u64 k = 2;                                    /* the quotes */
	for (u32 i = 0; i < n && s[i];) {
		u8 c = (u8)s[i];
		if (c >= 0x20 && c < 0x7f) {
			k += (c == '"' || c == '\\') ? 2u : 1u;
			i++;
			continue;
		}
		u32 cp, len = json_unit(s, i, n, &cp);
		k += cp >= 0x10000 ? 12u : 6u;              /* a surrogate pair, or one \uXXXX */
		i += len;
	}
	return k;
}

void omng_json_bool(strbuf *sb, bool v) { sb_puts(sb, v ? "true" : "false"); }

void omng_json_str(strbuf *sb, const char *s)
{
	omng_json_strn(sb, s, (u32)strlen(s));
}

void omng_json_key(strbuf *sb, const char *key)
{
	omng_json_str(sb, key);
	sb_putc(sb, ':');
}

void omng_json_kv_u(strbuf *sb, const char *k, u64 v, bool comma)
{
	if (comma) sb_putc(sb, ',');
	omng_json_key(sb, k);
	sb_printf(sb, "%llu", (unsigned long long)v);
}

void omng_json_kv_tri(strbuf *sb, const char *k, bool known, bool v)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (known) omng_json_bool(sb, v);
	else sb_puts(sb, "null");
}

void omng_env_open(strbuf *sb, const char *tool, const char *version, s32 pid)
{
	sb_puts(sb, "{\"schema\":\"" OMNG_SCHEMA "\",\"tool\":");
	omng_json_str(sb, tool);
	sb_puts(sb, ",\"version\":");
	omng_json_str(sb, version);
	sb_printf(sb, ",\"pid\":%d", (int)pid);
}

void omng_env_close(strbuf *sb, u32 uptime_s, u32 updated_s)
{
	sb_printf(sb, ",\"uptime_s\":%u,\"updated_s\":%u}\n", uptime_s, updated_s);
}

#if defined(__mips__)
static int mkdir_parents(const char *path)
{
	char b[256];
	size_t n = strlcpy(b, path, sizeof b);
	char *slash;
	if (n >= sizeof b) return -ENAMETOOLONG;
	slash = strrchr(b, '/');
	if (!slash || slash == b) return -ENOENT;
	*slash = 0;                                     /* b = the parent directory */
	n = (size_t)(slash - b);
	for (size_t i = 1; i <= n; i++) {
		if (b[i] != '/' && b[i] != 0) continue;
		char c = b[i];
		b[i] = 0;
		if (!(b[0] == '.' && b[1] == 0)) {
			int r = mkdir(b, 0755);
			if (r < 0) r = -errno;
			if (r && r != -EEXIST) return r;
		}
		b[i] = c;
	}
	return 0;
}

static int write_once(const char *path, const char *tmp, const char *buf, u32 len, u32 mode)
{
	int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, mode);
	if (fd < 0) fd = -errno;
	long w;
	int r;
	if (fd < 0) return fd;
	if (fchmod(fd, mode)) {                               /* an existing temp keeps its mode through O_TRUNC */
		r = -errno;
		close(fd);
		unlink(tmp);
		return r;
	}
	w = io_write_all(fd, buf, len);
	close(fd);
	if (w != (long)len) {
		unlink(tmp);
		return w < 0 ? (int)w : -EIO;
	}
	r = rename(tmp, path);
	if (r < 0) r = -errno;
	if (r) unlink(tmp);
	return r;
}

int omng_status_write_mode(const char *path, const char *buf, u32 len, u32 mode)
{
	char tmp[264];
	int r;
	if (snprintf(tmp, sizeof tmp, "%s.tmp", path) >= (int)sizeof tmp) return -ENAMETOOLONG;
	r = write_once(path, tmp, buf, len, mode);
	if (r == -ENOENT && mkdir_parents(path) == 0)
		r = write_once(path, tmp, buf, len, mode);
	return r;
}

int omng_status_write(const char *path, const char *buf, u32 len)
{
	return omng_status_write_mode(path, buf, len, OMNG_STATUS_MODE);
}

u32 omng_cpu_ms(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) < 0) return 0;
	return (u32)((u64)ts.tv_sec * 1000u + (u64)ts.tv_nsec / 1000000u);
}

s32 omng_rss_peak_kb(void)
{
	char b[4096];
	if (io_read_file("/proc/self/status", b, sizeof b) <= 0) return -1;
	const char *p = strstr(b, "VmHWM:");
	if (!p) return -1;
	u32 v;
	if (parse_u32(p + 6, NULL, 10, &v) < 0) return -1;
	return (s32)v;
}

int omng_publish(struct omng_pub *p, strbuf *doc, bool force)
{
	u32 body = doc->len;
	u64 now;
	int r;
	if (!sb_ok(doc)) { p->failures++; return -ENOBUFS; }
	if (!force && p->valid && p->len == body && memcmp(p->last, doc->buf, body) == 0) {
		p->skipped++;
		return 0;
	}
	now = mono_ms();
	omng_env_close(doc, (u32)((now - p->t0_ms) / (p->uptime_div_ms ? p->uptime_div_ms : 1000u)), (u32)(now / 1000u));
	if (!sb_ok(doc)) {
		doc->len = body; doc->buf[body] = 0; doc->overflow = false;
		p->failures++;
		return -ENOBUFS;
	}
	if (doc->len - body < sizeof p->tail) {              /* the tail as written (,"uptime_s":N,"updated_s":N}\n) */
		memcpy(p->tail, doc->buf + body, doc->len - body);
		p->tail_len = doc->len - body;
	} else {
		p->tail_len = 0;
	}
	r = omng_status_write_mode(p->path, doc->buf, doc->len, p->mode ? p->mode : OMNG_STATUS_MODE);
	doc->len = body;
	doc->buf[body] = 0;
	if (r) { p->failures++; p->valid = false; return r; }
	p->writes++;
	if (body <= p->cap) {
		memcpy(p->last, doc->buf, body);
		p->len = body;
		p->valid = true;
	} else {
		p->valid = false;
	}
	return 1;
}
#endif
