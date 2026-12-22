// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: the release payload appended to this program by tools/mkpayload.py at zip time.
 *
 * Layout at the END of the program file (the 64-byte footer last):
 *     <xz data> <footer: "LRPAYLD1" | u64le xz length | u64le tar length | sha256(xz data) | "LRPAYEND">
 * The xz data is a ustar archive:
 *     release                     label=, image_name=, image_size=, image_sha256=   (the ONE firmware file it fits)
 *     order                       the release's file order: erofs_order_resolve.py's list for its root, the @rest block
 *                                 left as the line "@rest" (one image path per line; order_hints in tree.c expands it)
 *     langs/<code>/meta           code=, name=, key= (luci.languages option), package=, version=
 *     langs/<code>/installed      the package's lib/apk/db/installed entry, as the real apk wrote it
 *     langs/<code>/scripts.tar    its lib/apk/db/scripts.tar entries (raw blocks), post-install removed
 *     langs/<code>/root/...       its paths, as the real apk installed them (modes, owners, contents)
 */
#include "lr.h"
#include <string.h>
#include <stdlib.h>
#include <lzma.h>

#define FOOTER 64

static char *kv(const uint8_t *p, size_t n, const char *key)
{
	size_t kl = strlen(key), i = 0;

	while (i < n) {
		size_t j = i;

		while (j < n && p[j] != '\n')
			j++;
		if (j - i > kl && !memcmp(p + i, key, kl) && p[i + kl] == '=')
			return xstrndup((const char *)p + i + kl + 1, j - i - kl - 1);
		i = j + 1;
	}
	return NULL;
}

static bool code_ok(const char *c)
{
	size_t i;

	if (!c || !*c || strlen(c) > 16)
		return false;
	for (i = 0; c[i]; i++)
		if (!((c[i] >= 'a' && c[i] <= 'z') || c[i] == '-' || c[i] == '_'))
			return false;
	return true;
}

static bool name_ok(const char *s)
{
	return s && *s && !strpbrk(s, "'\\\n\r\"$`");
}

static int lang_cmp(const void *a, const void *b)
{
	return strcmp(((const struct lang *)a)->code, ((const struct lang *)b)->code);
}

int payload_load(struct payload *pl, char *err, size_t errlen)
{
	struct buf self = { 0 }, tarb = { 0 };
	const uint8_t *f;
	uint64_t xzlen, tarlen;
	uint8_t digest[32];
	struct tree t;
	size_t i, inpos = 0, outpos = 0;
	uint64_t memlimit = UINT64_MAX;
	struct node *rel;

	memset(pl, 0, sizeof(*pl));
	if (read_file(self_path(), &self)) {
		snprintf(err, errlen, "cannot read this program's own file");
		return -1;
	}
	if (self.n < FOOTER || memcmp(self.p + self.n - 8, "LRPAYEND", 8) || memcmp(self.p + self.n - FOOTER, "LRPAYLD1", 8)) {
		snprintf(err, errlen, "this program carries no languages (it was not prepared for a release)");
		return -1;
	}
	f = self.p + self.n - FOOTER;
	xzlen = le64(f + 8);
	tarlen = le64(f + 16);
	if (xzlen > self.n - FOOTER || tarlen > (1ull << 31)) {
		snprintf(err, errlen, "this program's language data is damaged");
		return -1;
	}
	sha256(self.p + self.n - FOOTER - xzlen, (size_t)xzlen, digest);
	if (memcmp(digest, f + 24, 32)) {
		snprintf(err, errlen, "this program's language data is damaged (checksum) — download it again");
		return -1;
	}
	tarb.p = xmalloc((size_t)tarlen + 1);
	tarb.n = (size_t)tarlen;
	if (lzma_stream_buffer_decode(&memlimit, 0, NULL, self.p + self.n - FOOTER - xzlen, &inpos, (size_t)xzlen,
				      tarb.p, &outpos, (size_t)tarlen) != LZMA_OK || outpos != tarlen || inpos != xzlen) {
		snprintf(err, errlen, "this program's language data cannot be unpacked");
		return -1;
	}
	buf_free(&self);
	if (tar_read_tree(tarb.p, tarb.n, &t, err, errlen))
		return -1;
	rel = tree_get(&t, "release");
	if (!rel) {
		snprintf(err, errlen, "this program's language data has no release identity");
		return -1;
	}
	{
		char *sha = kv(rel->data, rel->size, "image_sha256"), *sz = kv(rel->data, rel->size, "image_size");

		pl->label = kv(rel->data, rel->size, "label");
		pl->image_name = kv(rel->data, rel->size, "image_name");
		if (!sha || strlen(sha) != 64 || !sz || !pl->label || !pl->image_name) {
			snprintf(err, errlen, "this program's release identity is incomplete");
			return -1;
		}
		for (i = 0; i < 32; i++) {
			unsigned int v;

			if (sscanf(sha + 2 * i, "%2x", &v) != 1) {
				snprintf(err, errlen, "this program's release identity is damaged");
				return -1;
			}
			pl->image_sha256[i] = (uint8_t)v;
		}
		pl->image_size = strtoull(sz, NULL, 10);
		free(sha);
		free(sz);
	}
	/* languages: every langs/<code>/meta, then its pieces */
	for (i = 0; i < t.n; i++) {
		const struct node *nd = &t.v[i];
		size_t pl_len = strlen(nd->path);
		struct lang *l;
		char pre[64];
		size_t k;

		if (pl_len < 12 || strncmp(nd->path, "langs/", 6) || strcmp(nd->path + pl_len - 5, "/meta"))
			continue;
		pl->langs = realloc(pl->langs, (pl->nlangs + 1) * sizeof(*pl->langs));
		l = &pl->langs[pl->nlangs++];
		memset(l, 0, sizeof(*l));
		l->code = kv(nd->data, nd->size, "code");
		l->name = kv(nd->data, nd->size, "name");
		l->package = kv(nd->data, nd->size, "package");
		l->version = kv(nd->data, nd->size, "version");
		{
			char *key = kv(nd->data, nd->size, "key");

			if (!code_ok(l->code) || !code_ok(key) || !name_ok(l->name) || !l->package || !l->version ||
			    strncmp(nd->path + 6, l->code, strlen(l->code)) || nd->path[6 + strlen(l->code)] != '/') {
				snprintf(err, errlen, "this program's data for a language is damaged (%s)", nd->path);
				return -1;
			}
			l->key = key;
		}
		snprintf(pre, sizeof(pre), "langs/%s/", l->code);
		for (k = 0; k < t.n; k++) {
			const struct node *s = &t.v[k];
			const char *rest;

			if (strncmp(s->path, pre, strlen(pre)))
				continue;
			rest = s->path + strlen(pre);
			if (!strcmp(rest, "installed"))
				buf_add(&l->stanza, s->data, s->size);
			else if (!strcmp(rest, "scripts.tar"))
				buf_add(&l->scripts, s->data, s->size);
			else if (!strncmp(rest, "root/", 5)) {
				struct node *d = tree_add(&l->files, rest + 5, s->mode);

				d->uid = s->uid;
				d->gid = s->gid;
				d->size = s->size;
				if (s->size || (s->mode & 0170000) == 0100000) {
					d->data = xmalloc((size_t)s->size);
					memcpy(d->data, s->data, (size_t)s->size);
				}
				if (s->link)
					d->link = xstrdup(s->link);
			}
		}
		if (!l->stanza.n || !l->files.n) {
			snprintf(err, errlen, "this program's data for %s is incomplete", l->code);
			return -1;
		}
	}
	if (!pl->nlangs) {
		snprintf(err, errlen, "this program carries no languages");
		return -1;
	}
	rel = tree_get(&t, "order");
	if (!rel || !rel->size) {
		snprintf(err, errlen, "this program's language data has no file order");
		return -1;
	}
	buf_add(&pl->order, rel->data, (size_t)rel->size);
	qsort(pl->langs, pl->nlangs, sizeof(*pl->langs), lang_cmp);
	tree_free(&t);
	pl->raw = tarb;
	return 0;
}

struct lang *payload_lang(struct payload *pl, const char *code)
{
	size_t i;

	for (i = 0; i < pl->nlangs; i++)
		if (!strcmp(pl->langs[i].code, code))
			return &pl->langs[i];
	return NULL;
}
