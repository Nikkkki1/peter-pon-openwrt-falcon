// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: run this same program as a child (its --x-read / --x-mkfs modes) and wait for it.
 * Linux: posix_spawn of /proc/self/exe. Windows: CreateProcessA (UTF-8 under the program's manifest) with each argument
 * quoted by the rules the C runtime parses back (backslashes before a quote doubled).
 */
#include "lr.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#endif

#ifdef _WIN32
static void quote(struct buf *b, const char *a)
{
	const char *p;

	if (*a && !strpbrk(a, " \t\n\v\"")) {
		buf_adds(b, a);
		return;
	}
	buf_adds(b, "\"");
	for (p = a;; p++) {
		size_t bs = 0;

		while (*p == '\\') {
			p++;
			bs++;
		}
		if (!*p) {
			while (bs--)
				buf_adds(b, "\\\\");
			break;
		}
		if (*p == '"') {
			while (bs--)
				buf_adds(b, "\\\\");
			buf_adds(b, "\\\"");
		} else {
			while (bs--)
				buf_adds(b, "\\");
			buf_add(b, p, 1);
		}
	}
	buf_adds(b, "\"");
}
#endif

int run_child(const char *const *args, char *err, size_t errlen)
{
	const char *self = self_path();
#ifdef _WIN32
	struct buf cl = { 0 };
	STARTUPINFOA si;
	PROCESS_INFORMATION pi;
	DWORD code = 1;
	size_t i;

	quote(&cl, self);
	for (i = 0; args[i]; i++) {
		buf_adds(&cl, " ");
		quote(&cl, args[i]);
	}
	memset(&si, 0, sizeof(si));
	si.cb = sizeof(si);
	if (!CreateProcessA(self, (char *)cl.p, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
		snprintf(err, errlen, "cannot start a helper process (Windows error %lu)", (unsigned long)GetLastError());
		buf_free(&cl);
		return -1;
	}
	buf_free(&cl);
	WaitForSingleObject(pi.hProcess, INFINITE);
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return (int)code;
#else
	size_t n = 0, i;
	char **argv;
	pid_t pid;
	int st, r;

	while (args[n])
		n++;
	argv = xcalloc(n + 2, sizeof(*argv));
	argv[0] = (char *)self;
	for (i = 0; i < n; i++)
		argv[i + 1] = (char *)args[i];
	r = posix_spawn(&pid, self, NULL, NULL, argv, environ);
	free(argv);
	if (r) {
		snprintf(err, errlen, "cannot start a helper process (%s)", strerror(r));
		return -1;
	}
	while (waitpid(pid, &st, 0) < 0)
		if (errno != EINTR) {
			snprintf(err, errlen, "lost the helper process (%s)", strerror(errno));
			return -1;
		}
	if (WIFEXITED(st))
		return WEXITSTATUS(st);
	snprintf(err, errlen, "the helper process was killed (signal %d)", WIFSIGNALED(st) ? WTERMSIG(st) : 0);
	return -1;
#endif
}
