// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: buffers, messages, hashes, randomness, time, quoting and the console (ponf.h).
 * MD5 (the module's md5sum is the check of every transfer) and the entropy source are mbedTLS's; SHA-256 is omci-utils-ng's
 * lib/sha256 (the identification core's own).
 */
#include "ponf.h"
#include "thr.h"
#include "sha256/sha256.h"
#include <mbedtls/md5.h>
#include <mbedtls/entropy.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <io.h>
#else
#include <time.h>
#include <termios.h>
#include <unistd.h>
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#endif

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

void *xrealloc(void *p, size_t n)
{
	p = realloc(p, n ? n : 1);
	if (!p)
		die(RC_FAIL, "out of memory");
	return p;
}

struct start {
	void (*fn)(void *arg);
	void *arg;
};

#ifdef _WIN32
static DWORD WINAPI thread_main(LPVOID a)
#else
static void *thread_main(void *a)
#endif
{
	struct start s = *(struct start *)a;
	free(a);
	s.fn(s.arg);
	return 0;
}

bool thread_start(void (*fn)(void *arg), void *arg)
{
	struct start *s = xmalloc(sizeof *s);
	*s = (struct start){ fn, arg };
#ifdef _WIN32
	HANDLE h = CreateThread(NULL, 0, thread_main, s, 0, NULL);
	bool ok = h != NULL;
	if (h)
		CloseHandle(h);
#else
	pthread_t t;
	bool ok = !pthread_create(&t, NULL, thread_main, s) && !pthread_detach(t);
#endif
	if (!ok)
		free(s);
	return ok;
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

static void buf_grow(struct buf *b, size_t more)
{
	if (b->n + more + 1 <= b->cap)
		return;
	size_t cap = b->cap ? b->cap : 256;
	while (cap < b->n + more + 1)
		cap *= 2;
	b->p = xrealloc(b->p, cap);
	b->cap = cap;
}

void buf_add(struct buf *b, const void *p, size_t n)
{
	buf_grow(b, n);
	if (n)
		memcpy(b->p + b->n, p, n);
	b->n += n;
	b->p[b->n] = 0;
}

void buf_adds(struct buf *b, const char *s)
{
	buf_add(b, s, strlen(s));
}

void buf_printf(struct buf *b, const char *fmt, ...)
{
	va_list ap, aq;
	va_start(ap, fmt);
	va_copy(aq, ap);
	int n = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if (n > 0) {
		buf_grow(b, (size_t)n);
		vsnprintf((char *)b->p + b->n, (size_t)n + 1, fmt, aq);
		b->n += (size_t)n;
	}
	va_end(aq);
}

void buf_reset(struct buf *b)
{
	b->n = 0;
	if (b->p)
		b->p[0] = 0;
}

void buf_free(struct buf *b)
{
	free(b->p);
	b->p = NULL;
	b->n = b->cap = 0;
}

void buf_wipe(struct buf *b)
{
	if (b->p) {
		volatile uint8_t *v = b->p;
		for (size_t i = 0; i < b->cap; i++)
			v[i] = 0;
	}
	buf_free(b);
}

const char *buf_str(const struct buf *b)
{
	return b->p ? (const char *)b->p : "";
}

void die(int rc, const char *fmt, ...)
{
	va_list ap;
	fputs(PONF_NAME ": ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(rc);
}

void say(const char *fmt, ...)
{
	va_list ap;
	fputs(PONF_NAME ": ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
}

int read_file(const char *path, struct buf *out, size_t max)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return errno == ENOENT ? -1 : -2;
	buf_reset(out);
	char c[65536];
	size_t n;
	while ((n = fread(c, 1, sizeof c, f)) > 0) {
		if (out->n + n > max) {
			fclose(f);
			return -2;
		}
		buf_add(out, c, n);
	}
	int bad = ferror(f);
	fclose(f);
	if (!out->p)
		buf_adds(out, "");
	return bad ? -2 : 0;
}

int write_file(const char *path, const void *p, size_t n)
{
	FILE *f = fopen(path, "wb");
	if (!f)
		return -1;
	int bad = n && fwrite(p, 1, n, f) != n;
	bad |= fflush(f) != 0;
	return fclose(f) || bad ? -1 : 0;
}

bool path_is_dir(const char *path)
{
	struct stat st;
	return !stat(path, &st) && S_ISDIR(st.st_mode);
}

bool dir_empty(const char *path)
{
	DIR *d = opendir(path);
	if (!d)
		return true;
	struct dirent *e;
	bool empty = true;
	while ((e = readdir(d)))
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
			empty = false;
	closedir(d);
	return empty;
}

int make_dir(const char *path)
{
#ifdef _WIN32
	int r = mkdir(path);
#else
	int r = mkdir(path, 0700);                    /* a backup holds the unit's identity: this user only */
#endif
	return r && !path_is_dir(path) ? -1 : 0;
}

int private_dir(char *out, size_t cap)
{
	const char *t = getenv("TMPDIR");
#ifdef _WIN32
	if (!t || !*t)
		t = getenv("TEMP");
#endif
	if (!t || !*t)
		t = "/tmp";
	for (int tries = 0; tries < 8; tries++) {
		uint8_t rb[8];
		char hx[17];
		if (random_bytes(rb, sizeof rb))
			return -1;
		hex_of(rb, sizeof rb, hx);
		snprintf(out, cap, "%s/" PONF_NAME "-%s", t, hx);
#ifdef _WIN32
		if (!mkdir(out))
#else
		if (!mkdir(out, 0700))
#endif
			return 0;
		if (errno != EEXIST)
			return -1;
	}
	return -1;
}

int remove_path(const char *path)
{
#ifdef _WIN32
	if (path_is_dir(path))
		return rmdir(path) ? -1 : 0;
#endif
	return remove(path) ? -1 : 0;
}

const char *home_dir(void)
{
	const char *h = getenv("HOME");
#ifdef _WIN32
	if (!h || !*h)
		h = getenv("USERPROFILE");
#endif
	return h && *h ? h : NULL;
}

void hex_of(const uint8_t *p, size_t n, char *out)
{
	static const char d[] = "0123456789abcdef";
	for (size_t i = 0; i < n; i++) {
		out[2 * i] = d[p[i] >> 4];
		out[2 * i + 1] = d[p[i] & 15];
	}
	out[2 * n] = 0;
}

void md5_hex(const void *p, size_t n, char out[33])
{
	uint8_t h[16];
	mbedtls_md5(p, n, h);
	hex_of(h, 16, out);
}

void sha256_raw(const void *p, size_t n, uint8_t out[32])
{
	struct sha256 c;
	sha256_init(&c);
	sha256_update(&c, p, n);
	sha256_final(&c, out);
}

void base64_of(const uint8_t *p, size_t n, char *out, size_t cap)
{
	static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t o = 0;
	for (size_t i = 0; i < n && o + 5 < cap; i += 3) {
		uint32_t v = (uint32_t)p[i] << 16 | (i + 1 < n ? (uint32_t)p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
		out[o++] = a[v >> 18 & 63];
		out[o++] = a[v >> 12 & 63];
		if (i + 1 < n)
			out[o++] = a[v >> 6 & 63];
		if (i + 2 < n)
			out[o++] = a[v & 63];
	}
	out[o] = 0;
}

int random_bytes(void *p, size_t n)
{
	/* the platform's source through mbedTLS's entropy poll (getrandom, BCryptGenRandom, getentropy / /dev/urandom) */
	mbedtls_entropy_context e;
	uint8_t *o = p;
	int rc = 0;
	mbedtls_entropy_init(&e);
	while (n) {
		size_t k = n < MBEDTLS_ENTROPY_BLOCK_SIZE ? n : MBEDTLS_ENTROPY_BLOCK_SIZE;
		if (mbedtls_entropy_func(&e, o, k)) {
			rc = -1;
			break;
		}
		o += k;
		n -= k;
	}
	mbedtls_entropy_free(&e);
	return rc;
}

uint64_t now_ms(void)
{
#ifdef _WIN32
	return GetTickCount64();
#else
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
#endif
}

void sleep_ms(unsigned ms)
{
#ifdef _WIN32
	Sleep(ms);
#else
	struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000L };
	while (nanosleep(&t, &t) && errno == EINTR)
		;
#endif
}

char *sh_quote(const char *s)
{
	struct buf b = { 0 };
	buf_adds(&b, "'");
	for (; *s; s++) {
		if (*s == '\'')
			buf_adds(&b, "'\\''");
		else
			buf_add(&b, s, 1);
	}
	buf_adds(&b, "'");
	return (char *)b.p;
}

bool kv_get(const char *text, const char *key, char *out, size_t cap)
{
	size_t kl = strlen(key);
	for (const char *l = text; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
		if (strncmp(l, key, kl) || l[kl] != '=')
			continue;
		const char *v = l + kl + 1, *e = v;
		while (*e && *e != '\n' && *e != '\r')
			e++;
		if (e > v + 1 && (*v == '"' || *v == '\'') && e[-1] == *v) {
			v++;
			e--;
		}
		size_t n = (size_t)(e - v) < cap - 1 ? (size_t)(e - v) : cap - 1;
		memcpy(out, v, n);
		out[n] = 0;
		return true;
	}
	return false;
}

void first_line(const char *s, char *out, size_t cap)
{
	size_t n = 0;
	while (s[n] && s[n] != '\n' && s[n] != '\r' && n + 1 < cap)
		n++;
	memcpy(out, s, n);
	out[n] = 0;
}

char *ask_line(const char *prompt, bool noecho)
{
	char line[512];
	bool ok;
#ifdef _WIN32
	HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
	DWORD mode = 0;
	if (!GetConsoleMode(in, &mode))
		return NULL;
	fprintf(stderr, "%s", prompt);
	fflush(stderr);
	if (noecho)
		SetConsoleMode(in, mode & ~(DWORD)ENABLE_ECHO_INPUT);
	ok = fgets(line, sizeof line, stdin) != NULL;
	SetConsoleMode(in, mode);
#else
	struct termios t, o;
	if (!isatty(0) || tcgetattr(0, &o))
		return NULL;
	fprintf(stderr, "%s", prompt);
	fflush(stderr);
	t = o;
	if (noecho)
		t.c_lflag &= ~(tcflag_t)ECHO;
	tcsetattr(0, TCSAFLUSH, &t);
	ok = fgets(line, sizeof line, stdin) != NULL;
	tcsetattr(0, TCSAFLUSH, &o);
#endif
	if (noecho)
		fputc('\n', stderr);
	if (!ok)
		return NULL;
	line[strcspn(line, "\r\n")] = 0;
	char *r = xstrdup(line);
	volatile char *v = line;
	for (size_t i = 0; i < sizeof line; i++)
		v[i] = 0;
	return r;
}

char *ask_password(const char *prompt)
{
	const char *e = getenv(PONF_PASSWORD_ENV);
	if (e)
		return xstrdup(e);
	return ask_line(prompt, true);
}

bool open_browser(const char *url)
{
#ifdef _WIN32
	return (INT_PTR)ShellExecuteA(NULL, "open", url, NULL, NULL, SW_SHOWNORMAL) > 32;
#else
#ifdef __APPLE__
	char *argv[] = { "open", (char *)url, NULL };
#else
	char *argv[] = { "xdg-open", (char *)url, NULL };
#endif
	pid_t pid;
	if (posix_spawnp(&pid, argv[0], NULL, NULL, argv, environ))
		return false;
	int st;
	return waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 0;
#endif
}
