/* SPDX-License-Identifier: GPL-2.0-only */
#include "ag.h"
#include "io/io.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

long ag_read_grow(const char *path, struct ag_fbuf *b)
{
	struct stat st;
	if (stat(path, &st)) return -errno;
	if ((u64)st.st_size >= AG_JV_FILE_MAX) return -EFBIG;
	/* (the file may grow between the stat and the read: room for twice its size, and a read that fills it is retried once
	 * with more) */
	for (int t = 0; t < 2; t++) {
		u32 want = (u32)st.st_size * 2u + 64u;
		if (want > AG_JV_FILE_MAX) want = AG_JV_FILE_MAX;
		if (b->cap < want) {
			char *np = realloc(b->p, want);
			if (!np) return -ENOMEM;
			b->p = np;
			b->cap = want;
		}
		long n = io_read_file(path, b->p, b->cap);
		if (n < 0) return n;
		if ((u32)n < b->cap) {
			b->p[n] = 0;
			return n;
		}
		st.st_size = (off_t)b->cap;
	}
	return -EFBIG;
}

struct jv jv_file_grow(const char *path, struct ag_fbuf *b)
{
	struct jv v = { NULL, 0 };
	long n = ag_read_grow(path, b);
	return n > 0 ? jv_at(b->p, b->p + n) : v;
}
