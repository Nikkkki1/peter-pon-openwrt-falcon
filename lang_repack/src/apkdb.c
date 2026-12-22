// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: put language packages into a rootfs tree as the image build would have
 * (package/Makefile apk_install_rootfs: `apk add --no-scripts` from a repository, then include/rootfs.mk prepare_rootfs:
 * every post-install run with IPKG_INSTROOT and deleted from lib/apk/db/scripts.tar).
 *
 * What a package brings is in the payload, extracted by the REAL apk (tools/mkpayload.py): its paths, its
 * lib/apk/db/installed entry, its scripts.tar entries (pre-deinstall, post-upgrade; post-install is deleted, as the
 * build deletes it — for these packages it adds no user and enables nothing with IPKG_INSTROOT set). Composed here:
 *   paths        added; a directory that exists must match, any other existing path is a conflict (refused)
 *   installed    each package's entry inserted where apk sorts it (strcasecmp, then strcmp, of the name)
 *   etc/apk/world  the package name inserted the same way (a plain name, as the build's world lists every package)
 *   scripts.tar.gz the entries inserted before the archive's end, the end re-padded to whole 10 KiB records as GNU tar
 *                leaves it, re-compressed (zlib level 9, gzip header as gzip -9n writes it)
 *   the default  etc/uci-defaults/zz-luci-default-language, when --default is given
 * The project's release test compares the result with the real apk's on several sets.
 */
#include "lr.h"
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <zlib.h>

static int ascii_casecmp(const char *a, const char *b)
{
	for (;; a++, b++) {
		int x = (unsigned char)*a, y = (unsigned char)*b;

		if (x >= 'A' && x <= 'Z')
			x += 32;
		if (y >= 'A' && y <= 'Z')
			y += 32;
		if (x != y || !x)
			return x - y;
	}
}

/* apk_name_cmp_display (src/apk_database.h) */
static int apk_name_cmp(const char *a, const char *b)
{
	int r = ascii_casecmp(a, b);

	return r ? r : strcmp(a, b);
}

static const uint8_t *find2(const uint8_t *p, size_t n, const char *pat)
{
	size_t i;

	for (i = 0; i + 2 <= n; i++)
		if (p[i] == (uint8_t)pat[0] && p[i + 1] == (uint8_t)pat[1])
			return p + i;
	return NULL;
}

struct item {
	char *name;
	const uint8_t *p;
	size_t n;
	bool ours;
};

static int item_cmp(const void *a, const void *b)
{
	const struct item *x = a, *y = b;

	return apk_name_cmp(x->name, y->name);
}

static char *stanza_name(const uint8_t *p, size_t n)
{
	size_t i = 0;

	while (i < n) {
		size_t j = i;

		while (j < n && p[j] != '\n')
			j++;
		if (j - i > 2 && p[i] == 'P' && p[i + 1] == ':')
			return xstrndup((const char *)p + i + 2, j - i - 2);
		i = j + 1;
	}
	return NULL;
}

/* lib/apk/db/installed: entries "X:...\n" lines, each entry followed by an empty line */
static int compose_installed(struct node *nd, struct lang **langs, size_t nl, char *err, size_t errlen)
{
	struct item *it = NULL;
	size_t ni = 0, cap = 0, off = 0, i;
	struct buf out = { 0 };

	if (nd->size < 2 || nd->data[nd->size - 1] != '\n' || nd->data[nd->size - 2] != '\n') {
		snprintf(err, errlen, "lib/apk/db/installed does not end like apk writes it");
		return -1;
	}
	while (off < nd->size) {
		const uint8_t *s = nd->data + off;
		const uint8_t *e = find2(s, nd->size - off, "\n\n");
		size_t len;

		if (!e) {
			snprintf(err, errlen, "lib/apk/db/installed: an entry without its end");
			return -1;
		}
		len = (size_t)(e - s) + 2;
		if (ni == cap) {
			cap = cap ? 2 * cap : 256;
			it = realloc(it, (cap + nl) * sizeof(*it));
		}
		it[ni].p = s;
		it[ni].n = len;
		it[ni].ours = false;
		it[ni].name = stanza_name(s, len);
		if (!it[ni].name) {
			snprintf(err, errlen, "lib/apk/db/installed: an entry without a package name");
			return -1;
		}
		ni++;
		off += len;
	}
	if (!it)
		it = xmalloc(nl * sizeof(*it));
	for (i = 0; i < ni; i++)
		if (i && apk_name_cmp(it[i - 1].name, it[i].name) >= 0) {
			snprintf(err, errlen, "lib/apk/db/installed is not in apk's order (%s, %s)", it[i - 1].name, it[i].name);
			return -1;
		}
	for (i = 0; i < nl; i++) {
		size_t k;
		char *nm = stanza_name(langs[i]->stanza.p, langs[i]->stanza.n);

		if (!nm || strcmp(nm, langs[i]->package)) {
			snprintf(err, errlen, "the payload's database entry for %s is damaged", langs[i]->code);
			return -1;
		}
		for (k = 0; k < ni; k++)
			if (!strcmp(it[k].name, nm)) {
				snprintf(err, errlen, "the firmware already contains %s", nm);
				return -1;
			}
		it[ni].name = nm;
		it[ni].p = langs[i]->stanza.p;
		it[ni].n = langs[i]->stanza.n;
		it[ni].ours = true;
		ni++;
	}
	qsort(it, ni, sizeof(*it), item_cmp);
	for (i = 0; i < ni; i++) {
		buf_add(&out, it[i].p, it[i].n);
		free(it[i].name);
	}
	free(it);
	free(nd->data);
	nd->data = out.p;
	nd->size = out.n;
	return 0;
}

/* etc/apk/world: one dependency per line, sorted, a final newline (apk_deps_write_layer + "\n") */
static int compose_world(struct node *nd, struct lang **langs, size_t nl, char *err, size_t errlen)
{
	struct item *it = xcalloc(nd->size + nl + 1, sizeof(*it));
	size_t ni = 0, off = 0, i;
	struct buf out = { 0 };

	if (!nd->size || nd->data[nd->size - 1] != '\n') {
		snprintf(err, errlen, "etc/apk/world does not end like apk writes it");
		return -1;
	}
	while (off < nd->size) {
		const uint8_t *s = nd->data + off;
		const uint8_t *e = memchr(s, '\n', nd->size - off);
		size_t len = (size_t)(e - s);

		it[ni].name = xstrndup((const char *)s, len);
		ni++;
		off += len + 1;
	}
	for (i = 0; i < nl; i++)
		it[ni++].name = xstrdup(langs[i]->package);
	qsort(it, ni, sizeof(*it), item_cmp);
	for (i = 0; i < ni; i++) {
		if (i && !strcmp(it[i - 1].name, it[i].name)) {
			snprintf(err, errlen, "etc/apk/world already lists %s", it[i].name);
			return -1;
		}
	}
	for (i = 0; i < ni; i++) {
		buf_adds(&out, it[i].name);
		buf_adds(&out, "\n");
		free(it[i].name);
	}
	free(it);
	free(nd->data);
	nd->data = out.p;
	nd->size = out.n;
	return 0;
}

static int gunzip(const uint8_t *p, size_t n, struct buf *out)
{
	z_stream z;
	uint8_t tmp[65536];
	int r;

	memset(&z, 0, sizeof(z));
	if (inflateInit2(&z, 16 + MAX_WBITS) != Z_OK)
		return -1;
	z.next_in = (Bytef *)p;
	z.avail_in = (uInt)n;
	do {
		z.next_out = tmp;
		z.avail_out = sizeof(tmp);
		r = inflate(&z, Z_NO_FLUSH);
		if (r != Z_OK && r != Z_STREAM_END) {
			inflateEnd(&z);
			return -1;
		}
		buf_add(out, tmp, sizeof(tmp) - z.avail_out);
	} while (r != Z_STREAM_END);
	r = z.avail_in ? -1 : 0;	/* one member, nothing after it */
	inflateEnd(&z);
	return r;
}

/* gzip -9n's framing (no name, no time, XFL 2, OS 3) around zlib's raw deflate at level 9 */
static void gzip9n(const uint8_t *p, size_t n, struct buf *out)
{
	static const uint8_t hdr[10] = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 2, 3 };
	uint8_t tail[8], tmp[65536];
	uint32_t crc = crc32_zlib(0, p, n);
	z_stream z;
	int r;

	buf_add(out, hdr, sizeof(hdr));
	memset(&z, 0, sizeof(z));
	if (deflateInit2(&z, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK)
		die(RC_FAIL, "cannot start the compressor");
	z.next_in = (Bytef *)p;
	z.avail_in = (uInt)n;
	do {
		z.next_out = tmp;
		z.avail_out = sizeof(tmp);
		r = deflate(&z, Z_FINISH);
		buf_add(out, tmp, sizeof(tmp) - z.avail_out);
	} while (r == Z_OK);
	if (r != Z_STREAM_END)
		die(RC_FAIL, "the compressor failed");
	deflateEnd(&z);
	tail[0] = crc;
	tail[1] = crc >> 8;
	tail[2] = crc >> 16;
	tail[3] = crc >> 24;
	tail[4] = (uint8_t)n;
	tail[5] = (uint8_t)(n >> 8);
	tail[6] = (uint8_t)(n >> 16);
	tail[7] = (uint8_t)(n >> 24);
	buf_add(out, tail, sizeof(tail));
}

static bool zero_block(const uint8_t *p)
{
	size_t i;

	for (i = 0; i < 512; i++)
		if (p[i])
			return false;
	return true;
}

/* the offset where the entries end: the first all-zero block from which everything to the end is zero */
static int tar_data_end(const uint8_t *p, size_t n, size_t *end)
{
	size_t off = 0;

	if (n % 512)
		return -1;
	while (off + 512 <= n) {
		const uint8_t *h = p + off;
		size_t size = 0, i;

		if (zero_block(h)) {
			for (i = off; i < n; i++)
				if (p[i])
					return -1;
			*end = off;
			return 0;
		}
		if (memcmp(h + 257, "ustar", 5))
			return -1;
		for (i = 124; i < 136 && h[i] >= '0' && h[i] <= '7'; i++)
			size = size * 8 + (size_t)(h[i] - '0');
		off += 512 + (size + 511) / 512 * 512;
	}
	if (off != n)
		return -1;
	*end = n;	/* entries only, no end marker (the payload's raw entries) */
	return 0;
}

static int compose_scripts(struct node *nd, struct lang **langs, size_t nl, char *err, size_t errlen)
{
	struct buf tar = { 0 }, out = { 0 }, gz = { 0 };
	struct item *it = xcalloc(nl, sizeof(*it));
	size_t end, i;

	if (gunzip(nd->data, nd->size, &tar) || tar_data_end(tar.p, tar.n, &end)) {
		snprintf(err, errlen, "lib/apk/db/scripts.tar.gz is not the archive the build writes");
		return -1;
	}
	for (i = 0; i < nl; i++) {
		size_t e2;

		if (langs[i]->scripts.n % 512 ||
		    (langs[i]->scripts.n && (tar_data_end(langs[i]->scripts.p, langs[i]->scripts.n, &e2) || e2 != langs[i]->scripts.n))) {
			snprintf(err, errlen, "the payload's scripts for %s are damaged", langs[i]->code);
			return -1;
		}
		it[i].name = langs[i]->package;
		it[i].p = langs[i]->scripts.p;
		it[i].n = langs[i]->scripts.n;
	}
	qsort(it, nl, sizeof(*it), item_cmp);
	buf_add(&out, tar.p, end);
	for (i = 0; i < nl; i++)
		buf_add(&out, it[i].p, it[i].n);
	buf_addz(&out, 1024);
	buf_addz(&out, (10240 - out.n % 10240) % 10240);
	gzip9n(out.p, out.n, &gz);
	free(it);
	buf_free(&tar);
	buf_free(&out);
	free(nd->data);
	nd->data = gz.p;
	nd->size = gz.n;
	return 0;
}

static int add_paths(struct tree *t, struct lang *l, char *err, size_t errlen)
{
	size_t i;

	tree_sort(&l->files);
	for (i = 0; i < l->files.n; i++) {
		const struct node *s = &l->files.v[i];
		struct node *d = tree_get(t, s->path);

		if (S_ISDIR(s->mode)) {
			if (d && (d->mode != s->mode || d->uid != s->uid || d->gid != s->gid)) {
				snprintf(err, errlen, "/%s differs from what %s needs", s->path, l->package);
				return -1;
			}
			if (!d) {
				d = tree_add(t, s->path, s->mode);
				d->uid = s->uid;
				d->gid = s->gid;
			}
			continue;
		}
		if (d) {
			snprintf(err, errlen, "/%s is already in the firmware (%s brings it too)", s->path, l->package);
			return -1;
		}
		d = tree_add(t, s->path, s->mode);
		d->uid = s->uid;
		d->gid = s->gid;
		d->size = s->size;
		d->data = xmalloc((size_t)s->size);
		memcpy(d->data, s->data, (size_t)s->size);
		if (s->link)
			d->link = xstrdup(s->link);
	}
	return 0;
}

int apply_langs(struct tree *t, struct lang **langs, size_t n, const char *default_code, const char *default_name,
		char *err, size_t errlen)
{
	struct node *inst, *world, *scripts;
	size_t i;

	inst = tree_get(t, "lib/apk/db/installed");
	world = tree_get(t, "etc/apk/world");
	scripts = tree_get(t, "lib/apk/db/scripts.tar.gz");
	if (!inst || !world || !scripts || !S_ISREG(inst->mode) || !S_ISREG(world->mode) || !S_ISREG(scripts->mode)) {
		snprintf(err, errlen, "the firmware has no apk package database");
		return -1;
	}
	if (tree_get(t, "lib/apk/db/scripts.tar") || tree_get(t, DEFAULT_LANG_FILE)) {
		snprintf(err, errlen, "the firmware's package database is not in the form this program knows");
		return -1;
	}
	if (compose_installed(inst, langs, n, err, errlen) || compose_world(world, langs, n, err, errlen) ||
	    compose_scripts(scripts, langs, n, err, errlen))
		return -1;
	for (i = 0; i < n; i++)
		if (add_paths(t, langs[i], err, errlen))
			return -1;
	if (default_code) {
		struct node *d;
		struct buf s = { 0 };

		if (!tree_get(t, "etc/uci-defaults")) {
			snprintf(err, errlen, "the firmware has no /etc/uci-defaults");
			return -1;
		}
		buf_adds(&s, "#!/bin/sh\n# Written by add-languages: the web interface opens in ");
		buf_adds(&s, default_name);
		buf_adds(&s, ",\n# unless a language was already chosen on this unit (kept settings).\n"
			     "case \"$(uci -q get luci.main.lang)\" in\n\"\"|auto)\n\tuci set luci.main.lang='");
		buf_adds(&s, default_code);
		buf_adds(&s, "'\n\tuci commit luci\n\t;;\nesac\nexit 0\n");
		d = tree_add(t, DEFAULT_LANG_FILE, S_IFREG | 0644);
		d->data = s.p;
		d->size = s.n;
	}
	tree_sort(t);
	return 0;
}
