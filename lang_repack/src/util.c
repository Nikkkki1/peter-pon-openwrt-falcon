// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: buffers, messages, files, hashes, and the few calls that differ between Linux and Windows.
 * On Windows the program's manifest sets the process code page to UTF-8, so the C runtime's narrow functions take UTF-8
 * paths and every string here is UTF-8 on both systems.
 */
#include "lr.h"
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <zlib.h>
#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <io.h>
#else
#include <unistd.h>
#include <limits.h>
#endif
#include "liberofs_sha256.h"

int lr_quiet;
void (*lr_before_exit)(void);

void *xmalloc(size_t n)
{
	void *p = malloc(n ? n : 1);

	if (!p)
		die(RC_FAIL, "out of memory");
	return p;
}

void *xcalloc(size_t a, size_t b)
{
	void *p = calloc(a ? a : 1, b ? b : 1);

	if (!p)
		die(RC_FAIL, "out of memory");
	return p;
}

char *xstrdup(const char *s)
{
	return xstrndup(s, strlen(s));
}

char *xstrndup(const char *s, size_t n)
{
	char *p = xmalloc(n + 1);

	memcpy(p, s, n);
	p[n] = 0;
	return p;
}

void buf_add(struct buf *b, const void *p, size_t n)
{
	if (b->n + n + 1 > b->cap) {
		size_t c = b->cap ? b->cap : 4096;

		while (c < b->n + n + 1)
			c *= 2;
		b->p = realloc(b->p, c);
		if (!b->p)
			die(RC_FAIL, "out of memory");
		b->cap = c;
	}
	if (n)
		memcpy(b->p + b->n, p, n);
	b->n += n;
	b->p[b->n] = 0;		/* always NUL-terminated, for text */
}

void buf_addz(struct buf *b, size_t n)
{
	static const uint8_t z[512];

	while (n) {
		size_t k = n > sizeof(z) ? sizeof(z) : n;

		buf_add(b, z, k);
		n -= k;
	}
}

void buf_adds(struct buf *b, const char *s)
{
	buf_add(b, s, strlen(s));
}

void buf_free(struct buf *b)
{
	free(b->p);
	memset(b, 0, sizeof(*b));
}

void die(int rc, const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	fputs("add-languages: ", stderr);
	vfprintf(stderr, fmt, ap);
	fputc('\n', stderr);
	va_end(ap);
	fflush(stderr);
	if (lr_before_exit)
		lr_before_exit();
	exit(rc);
}

void say(const char *fmt, ...)
{
	va_list ap;

	if (lr_quiet)
		return;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	putchar('\n');
	va_end(ap);
	fflush(stdout);
}

int read_file(const char *path, struct buf *out)
{
	FILE *f = fopen(path, "rb");
	uint8_t tmp[65536];
	size_t k;

	memset(out, 0, sizeof(*out));
	if (!f)
		return -errno;
	while ((k = fread(tmp, 1, sizeof(tmp), f)) > 0)
		buf_add(out, tmp, k);
	if (ferror(f)) {
		int e = errno ? errno : EIO;

		fclose(f);
		buf_free(out);
		return -e;
	}
	fclose(f);
	if (!out->p)
		buf_add(out, "", 0);
	return 0;
}

int write_file(const char *path, const void *p, size_t n)
{
	FILE *f = fopen(path, "wb");
	int e = 0;

	if (!f)
		return -errno;
	if (n && fwrite(p, 1, n, f) != n)
		e = errno ? errno : EIO;
	if (!e && fflush(f))
		e = errno ? errno : EIO;
#ifdef _WIN32
	if (!e && _commit(_fileno(f)))
		e = errno ? errno : EIO;
#else
	if (!e && fsync(fileno(f)))
		e = errno ? errno : EIO;
#endif
	if (fclose(f) && !e)
		e = errno ? errno : EIO;
	return -e;
}

void sha256(const void *p, size_t n, uint8_t out[32])
{
	struct sha256_state md;
	const uint8_t *q = p;

	erofs_sha256_init(&md);
	while (n) {
		size_t k = n > (1u << 30) ? (1u << 30) : n;

		erofs_sha256_process(&md, q, (unsigned long)k);
		q += k;
		n -= k;
	}
	erofs_sha256_done(&md, out);
}

void hex(const uint8_t *p, size_t n, char *out)
{
	static const char h[] = "0123456789abcdef";
	size_t i;

	for (i = 0; i < n; i++) {
		out[2 * i] = h[p[i] >> 4];
		out[2 * i + 1] = h[p[i] & 15];
	}
	out[2 * n] = 0;
}

uint32_t be32(const uint8_t *p)
{
	return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

void put_be32(uint8_t *p, uint32_t v)
{
	p[0] = v >> 24;
	p[1] = v >> 16;
	p[2] = v >> 8;
	p[3] = v;
}

uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

uint64_t le64(const uint8_t *p)
{
	return (uint64_t)le32(p + 4) << 32 | le32(p);
}

uint32_t crc32_zlib(uint32_t crc, const void *p, size_t n)
{
	const uint8_t *q = p;

	while (n) {
		uInt k = n > (1u << 30) ? (1u << 30) : (uInt)n;

		crc = (uint32_t)crc32(crc, q, k);
		q += k;
		n -= k;
	}
	return crc;
}

const char *self_path(void)
{
	static char path[4096];

	if (path[0])
		return path;
#ifdef _WIN32
	{
		DWORD k = GetModuleFileNameA(NULL, path, sizeof(path));

		if (!k || k >= sizeof(path))
			die(RC_BROKEN, "cannot find where this program is");
	}
#else
	{
		ssize_t k = readlink("/proc/self/exe", path, sizeof(path) - 1);

		if (k <= 0)
			die(RC_BROKEN, "cannot find where this program is (/proc/self/exe)");
		path[k] = 0;
	}
#endif
	return path;
}

const char *temp_root(void)
{
	static char t[4096];

	if (t[0])
		return t;
#ifdef _WIN32
	{
		DWORD k = GetTempPathA(sizeof(t), t);

		if (!k || k >= sizeof(t))
			die(RC_FAIL, "cannot find the folder for temporary files");
		while (k > 3 && (t[k - 1] == '\\' || t[k - 1] == '/'))
			t[--k] = 0;
	}
#else
	{
		const char *e = getenv("TMPDIR");

		snprintf(t, sizeof(t), "%s", e && *e ? e : "/tmp");
	}
#endif
	return t;
}

char *path_join(const char *a, const char *b)
{
	size_t la = strlen(a);
	char *p = xmalloc(la + strlen(b) + 2);

#ifdef _WIN32
	const char sep = '\\';
#else
	const char sep = '/';
#endif
	if (la && (a[la - 1] == '/' || a[la - 1] == '\\'))
		sprintf(p, "%s%s", a, b);
	else
		sprintf(p, "%s%c%s", a, sep, b);
	return p;
}

char *dir_of(const char *path)
{
	const char *s = strrchr(path, '/');
#ifdef _WIN32
	const char *t = strrchr(path, '\\');

	if (t && (!s || t > s))
		s = t;
#endif
	if (!s)
		return xstrdup(".");
	if (s == path)
		return xstrdup("/");
	return xstrndup(path, (size_t)(s - path));
}

bool file_exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0;
}

int remove_file(const char *path)
{
	return remove(path) ? -errno : 0;
}

int rename_file(const char *from, const char *to)
{
#ifdef _WIN32
	if (!MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
		return -EIO;
	return 0;
#else
	return rename(from, to) ? -errno : 0;
#endif
}

int make_dir(const char *path)
{
#ifdef _WIN32
	return _mkdir(path) ? -errno : 0;
#else
	return mkdir(path, 0700) ? -errno : 0;
#endif
}

int remove_dir(const char *path)
{
#ifdef _WIN32
	return _rmdir(path) ? -errno : 0;
#else
	return rmdir(path) ? -errno : 0;
#endif
}

char *read_line(char *buf, size_t n)
{
#ifdef _WIN32
	/* the console's narrow input loses non-ASCII text (a dragged path in a folder named with accents): read it wide */
	HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
	DWORD mode, got = 0;

	if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
		wchar_t w[2048];
		int k;

		if (!ReadConsoleW(h, w, (DWORD)(sizeof(w) / sizeof(w[0]) - 1), &got, NULL) || !got)
			return NULL;
		w[got] = 0;
		k = WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, (int)n, NULL, NULL);
		if (k <= 0)
			return NULL;
		return buf;
	}
#endif
	return fgets(buf, (int)n, stdin);
}
