// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: an in-memory file tree. Its canonical order is depth-first with siblings in byte order — the order GNU tar
 * --sort=name writes, which is the order mkfs.erofs --tar=f reproduced the build's rootfs from (measured).
 */
#include "lr.h"
#include <stdlib.h>
#include <string.h>

/* '/' sorts before every other byte, so a directory's whole subtree comes before its next sibling ("a/b" < "a-c") */
int path_cmp(const char *a, const char *b)
{
	const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;

	for (;; x++, y++) {
		unsigned int cx = *x == '/' ? 1 : *x, cy = *y == '/' ? 1 : *y;

		if (cx != cy || !cx)
			return (int)cx - (int)cy;
	}
}

static int node_cmp(const void *a, const void *b)
{
	return path_cmp(((const struct node *)a)->path, ((const struct node *)b)->path);
}

void tree_sort(struct tree *t)
{
	if (!t->sorted) {
		qsort(t->v, t->n, sizeof(*t->v), node_cmp);
		t->sorted = true;
	}
}

struct node *tree_get(struct tree *t, const char *path)
{
	size_t lo = 0, hi;

	tree_sort(t);
	hi = t->n;
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		int c = path_cmp(t->v[mid].path, path);

		if (!c)
			return &t->v[mid];
		if (c < 0)
			lo = mid + 1;
		else
			hi = mid;
	}
	return NULL;
}

struct node *tree_add(struct tree *t, const char *path, uint32_t mode)
{
	struct node *n;

	if (t->n == t->cap) {
		t->cap = t->cap ? 2 * t->cap : 1024;
		t->v = realloc(t->v, t->cap * sizeof(*t->v));
		if (!t->v)
			die(RC_FAIL, "out of memory");
	}
	n = &t->v[t->n++];
	memset(n, 0, sizeof(*n));
	n->path = xstrdup(path);
	n->mode = mode;
	t->sorted = false;
	return n;
}

void tree_free(struct tree *t)
{
	size_t i;

	for (i = 0; i < t->n; i++) {
		free(t->v[i].path);
		free(t->v[i].data);
		free(t->v[i].link);
	}
	free(t->v);
	memset(t, 0, sizeof(*t));
}

/*
 * The walk of the image build's erofs_order_resolve.py (walk_order: os.walk, names sorted by bytes): a directory's files
 * in byte order, then its subdirectories in byte order, depth first. The order of two files depends on their two paths
 * alone: past their common directories, a file of the directory reached comes before anything deeper; otherwise the next
 * components decide, by bytes. So a tree with files added sorts its old files as before and each new one into its place.
 */
static int walk_cmp(const char *a, const char *b)
{
	for (;;) {
		const char *sa = strchr(a, '/'), *sb = strchr(b, '/');
		size_t la, lb;
		int c;

		if (!sa || !sb) {
			if (!sa && !sb)
				return strcmp(a, b);
			return sa ? 1 : -1;
		}
		la = (size_t)(sa - a);
		lb = (size_t)(sb - b);
		c = memcmp(a, b, la < lb ? la : lb);
		if (c)
			return c;
		if (la != lb)
			return la < lb ? -1 : 1;
		a = sa + 1;
		b = sb + 1;
	}
}

static int walk_cmp_q(const void *a, const void *b)
{
	return walk_cmp(*(const char *const *)a, *(const char *const *)b);
}

static bool is_reg(const struct node *nd)
{
	return (nd->mode & 0170000) == 0100000;
}

/* erofs_order_resolve.py's output for this tree: the named paths where the release's list put them, @rest = every other
 * regular file in walk order (the resolver's rule, which is why the order of a tree with files added is the build's) */
int order_hints(struct tree *t, const struct buf *order, struct buf *out, char *err, size_t errlen)
{
	char *text = NULL, *line, *next;
	bool *named;
	const char **rest;
	size_t nrest = 0, i;
	int marks = 0, pass, rc = -1;

	tree_sort(t);
	named = xcalloc(t->n + 1, sizeof(*named));
	rest = xcalloc(t->n + 1, sizeof(*rest));
	memset(out, 0, sizeof(*out));
	for (pass = 0; pass < 2; pass++) {
		free(text);	/* each pass cuts its own copy into lines */
		text = xstrndup((const char *)order->p, order->n);
		for (line = text; line && *line; line = next) {
			next = strchr(line, '\n');
			if (next)
				*next++ = 0;
			if (!*line)
				continue;
			if (!strcmp(line, "@rest")) {
				if (pass == 0) {
					marks++;
					continue;
				}
				for (i = 0; i < nrest; i++) {
					buf_adds(out, "./");
					buf_adds(out, rest[i]);
					buf_adds(out, "\n");
				}
				continue;
			}
			if (pass == 0) {
				struct node *nd = line[0] == '/' ? tree_get(t, line + 1) : NULL;

				if (!nd || !is_reg(nd)) {
					snprintf(err, errlen, "this program's file order names %s, which is not a file of the firmware", line);
					goto out;
				}
				if (named[nd - t->v]) {
					snprintf(err, errlen, "this program's file order names %s twice", line);
					goto out;
				}
				named[nd - t->v] = true;
			} else {
				buf_adds(out, ".");
				buf_adds(out, line);
				buf_adds(out, "\n");
			}
		}
		if (pass == 0) {
			if (marks != 1) {
				snprintf(err, errlen, "this program's file order is damaged (%d @rest lines)", marks);
				goto out;
			}
			for (i = 0; i < t->n; i++)
				if (!named[i] && is_reg(&t->v[i]))
					rest[nrest++] = t->v[i].path;
			qsort(rest, nrest, sizeof(*rest), walk_cmp_q);
		}
	}
	rc = 0;
out:
	if (rc)
		buf_free(out);
	free(named);
	free(rest);
	free(text);
	return rc;
}
