// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: ustar streams.
 *
 * tar_write_tree() writes the CANONICAL stream of a tree: the input mkfs.erofs --tar=f builds the rootfs from, and the
 * form two trees are compared in (equal trees <=> equal streams: every attribute the image carries is in the header —
 * path, type, permission bits, owner, size, contents, symlink target — and nothing else varies: the time is the image's
 * build time for every entry, no user/group names, no device numbers, entries in path_cmp order).
 * It mirrors what `tar --sort=name --format=posix --numeric-owner -C root .` writes for this rootfs (GNU tar's "./"
 * names, a trailing '/' on directories), which reproduced the build's rootfs byte for byte.
 * tar_read_tree() reads ustar streams: this program's, Python tarfile's USTAR (the payload) and the read child's.
 */
#include "lr.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifndef S_IFLNK
#define S_IFLNK 0120000
#endif

static void octal(char *dst, size_t width, uint64_t v)
{
	/* width-1 octal digits, then NUL (ustar's numeric fields) */
	size_t i = width - 1;

	dst[i] = 0;
	while (i--) {
		dst[i] = (char)('0' + (v & 7));
		v >>= 3;
	}
}

static int split_name(const char *full, char name[100], char prefix[155])
{
	size_t n = strlen(full);
	size_t i;

	memset(name, 0, 100);
	memset(prefix, 0, 155);
	if (n <= 100) {
		memcpy(name, full, n);
		return 0;
	}
	/* prefix '/' name: the split is at a '/', prefix <= 155 bytes, name <= 100 bytes */
	for (i = n; i-- > 0;) {
		if (full[i] != '/')
			continue;
		if (n - i - 1 > 100)
			return -1;
		if (i <= 155 && n - i - 1 > 0) {
			memcpy(prefix, full, i);
			memcpy(name, full + i + 1, n - i - 1);
			return 0;
		}
	}
	return -1;
}

static int header(struct buf *out, const char *tarname, const struct node *nd, char type, uint64_t size, uint64_t mtime,
		  const char *link)
{
	uint8_t h[512];
	char name[100], prefix[155];
	unsigned int sum = 0, i;

	if (split_name(tarname, name, prefix))
		return -1;
	if (link && strlen(link) > 100)
		return -1;
	memset(h, 0, sizeof(h));
	memcpy(h, name, 100);
	octal((char *)h + 100, 8, nd->mode & 07777);
	octal((char *)h + 108, 8, nd->uid);
	octal((char *)h + 116, 8, nd->gid);
	octal((char *)h + 124, 12, size);
	octal((char *)h + 136, 12, mtime);
	memset(h + 148, ' ', 8);
	h[156] = (uint8_t)type;
	if (link)
		memcpy(h + 157, link, strlen(link));
	memcpy(h + 257, "ustar", 6);
	memcpy(h + 263, "00", 2);
	octal((char *)h + 329, 8, 0);
	octal((char *)h + 337, 8, 0);
	memcpy(h + 345, prefix, 155);
	for (i = 0; i < 512; i++)
		sum += h[i];
	octal((char *)h + 148, 7, sum);
	h[155] = ' ';
	buf_add(out, h, 512);
	return 0;
}

int tar_write_tree(struct tree *t, uint64_t mtime, struct buf *out, char *err, size_t errlen)
{
	size_t i;

	tree_sort(t);
	for (i = 0; i < t->n; i++) {
		const struct node *nd = &t->v[i];
		char *tn = xmalloc(strlen(nd->path) + 4);
		int r;

		if (S_ISDIR(nd->mode)) {
			if (nd->path[0])
				sprintf(tn, "./%s/", nd->path);
			else
				strcpy(tn, "./");
			r = header(out, tn, nd, '5', 0, mtime, NULL);
		} else if (S_ISREG(nd->mode)) {
			sprintf(tn, "./%s", nd->path);
			r = header(out, tn, nd, '0', nd->size, mtime, NULL);
			if (!r) {
				buf_add(out, nd->data, nd->size);
				buf_addz(out, (512 - nd->size % 512) % 512);
			}
		} else if ((nd->mode & S_IFMT) == S_IFLNK) {
			sprintf(tn, "./%s", nd->path);
			r = header(out, tn, nd, '2', 0, mtime, nd->link);
		} else {
			snprintf(err, errlen, "/%s: a file type this program does not handle (mode %o)", nd->path, nd->mode);
			free(tn);
			return -1;
		}
		free(tn);
		if (r) {
			snprintf(err, errlen, "/%s: a name or link target too long for the tar stream", nd->path);
			return -1;
		}
	}
	buf_addz(out, 1024);
	return 0;
}

static uint64_t parse_octal(const uint8_t *p, size_t n, bool *bad)
{
	uint64_t v = 0;
	size_t i = 0;

	while (i < n && (p[i] == ' ' || p[i] == 0))
		i++;
	for (; i < n && p[i] >= '0' && p[i] <= '7'; i++)
		v = v * 8 + (uint64_t)(p[i] - '0');
	for (; i < n; i++)
		if (p[i] != ' ' && p[i] != 0)
			*bad = true;
	return v;
}

static char *clean_path(const char *s)
{
	char *p;
	size_t n;

	while (s[0] == '.' && s[1] == '/')
		s += 2;
	while (*s == '/')
		s++;
	if (!strcmp(s, "."))
		s = "";
	p = xstrdup(s);
	n = strlen(p);
	while (n && p[n - 1] == '/')
		p[--n] = 0;
	return p;
}

int tar_read_tree(const uint8_t *p, size_t n, struct tree *t, char *err, size_t errlen)
{
	size_t off = 0;
	int zeros = 0;

	memset(t, 0, sizeof(*t));
	while (off + 512 <= n) {
		const uint8_t *h = p + off;
		char full[260], name[101], prefix[156], link[101];
		unsigned int sum = 0, i;
		bool bad = false;
		uint64_t size, mode, uid, gid;
		struct node *nd;
		char *path;

		if (!h[0]) {
			for (i = 0; i < 512 && !h[i]; i++)
				;
			if (i == 512) {
				off += 512;
				if (++zeros == 2)
					break;
				continue;
			}
		}
		zeros = 0;
		for (i = 0; i < 512; i++)
			sum += (i >= 148 && i < 156) ? ' ' : h[i];
		if (memcmp(h + 257, "ustar", 5) || parse_octal(h + 148, 8, &bad) != sum) {
			snprintf(err, errlen, "a damaged tar header at offset %zu", off);
			return -1;
		}
		memcpy(name, h, 100);
		name[100] = 0;
		memcpy(prefix, h + 345, 155);
		prefix[155] = 0;
		memcpy(link, h + 157, 100);
		link[100] = 0;
		if (prefix[0])
			snprintf(full, sizeof(full), "%s/%s", prefix, name);
		else
			snprintf(full, sizeof(full), "%s", name);
		mode = parse_octal(h + 100, 8, &bad);
		uid = parse_octal(h + 108, 8, &bad);
		gid = parse_octal(h + 116, 8, &bad);
		size = parse_octal(h + 124, 12, &bad);
		if (bad) {
			snprintf(err, errlen, "a damaged tar number field at offset %zu", off);
			return -1;
		}
		off += 512;
		path = clean_path(full);
		switch (h[156]) {
		case '0':
		case 0:
			if (size > n - off) {
				snprintf(err, errlen, "a truncated tar stream (/%s)", path);
				free(path);
				return -1;
			}
			nd = tree_add(t, path, S_IFREG | (uint32_t)(mode & 07777));
			nd->size = size;
			nd->data = xmalloc((size_t)size);
			memcpy(nd->data, p + off, (size_t)size);
			off += (size_t)((size + 511) / 512 * 512);
			break;
		case '2':
			nd = tree_add(t, path, S_IFLNK | (uint32_t)(mode & 07777));
			nd->link = xstrdup(link);
			break;
		case '5':
			nd = tree_add(t, path, S_IFDIR | (uint32_t)(mode & 07777));
			break;
		default:
			snprintf(err, errlen, "/%s: tar entry type '%c' is not handled", path, h[156]);
			free(path);
			return -1;
		}
		nd->uid = (uint32_t)uid;
		nd->gid = (uint32_t)gid;
		free(path);
	}
	if (zeros != 2) {
		snprintf(err, errlen, "the tar stream has no end marker (truncated)");
		return -1;
	}
	{
		size_t i;

		tree_sort(t);
		for (i = 1; i < t->n; i++)
			if (!path_cmp(t->v[i - 1].path, t->v[i].path)) {
				snprintf(err, errlen, "/%s appears twice in the tar stream", t->v[i].path);
				return -1;
			}
	}
	return 0;
}
