// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the release (release.h) — open it, find its root, prove its image, hand out its members proven.
 */
#include "release.h"
#include "omng_status.h"
#include "si.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>

#define IMAGES "images/"
#define MANIFEST IMAGES "IMAGES.manifest"
#define SUMS IMAGES "SHA256SUMS"
#define LANG_SUMS IMAGES "lang/SHA256SUMS"
#define REL_MAX ((size_t)256 << 20)        /* a release is ~10 MB; a file this large is not one */

/* the module-side scripts a release carries (the install step chooses among them by the probe) */
static const char *const SCRIPTS[] = { "install.sh", "g010sa.sh", "pmg3000.sh", "g010sa_pc.sh", "pmg3000_pc.sh" };

static char *join(const char *a, const char *b)
{
	struct buf p = { 0 };
	buf_adds(&p, a);
	if (p.n && p.p[p.n - 1] != '/' && p.p[p.n - 1] != '\\')
		buf_adds(&p, "/");
	buf_adds(&p, b);
	return (char *)p.p;
}

static bool file_is(const char *p, bool dir)
{
	struct stat st;
	return !stat(p, &st) && (dir ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode));
}

/* a member's raw bytes (no proof) by its path below the root: REL_OK / REL_MISSING / REL_BROKEN */
static int raw_get(struct release *r, const char *name, struct buf *out, char *err, size_t errlen)
{
	if (r->kind == REL_DIR) {
		char *p = join(r->root, name);
		int k = read_file(p, out, REL_MAX);
		free(p);
		if (k == -1) {
			snprintf(err, errlen, "the release has no %s", name);
			return REL_MISSING;
		}
		if (k) {
			snprintf(err, errlen, "%s/%s could not be read", r->root, name);
			return REL_BROKEN;
		}
		return REL_OK;
	}
	char *full = join(r->root, name);
	if (!r->root[0]) {
		free(full);
		full = xstrdup(name);
	}
	const struct rel_member *m = NULL;
	for (size_t i = 0; i < r->nm; i++)
		if (!strcmp(r->m[i].name, full))
			m = &r->m[i];
	free(full);
	if (!m) {
		snprintf(err, errlen, "the release has no %s", name);
		return REL_MISSING;
	}
	return r->kind == REL_ZIP ? zip_read(r, m, out, err, errlen) : sz_read(r, m, out, err, errlen);
}

/* the sha256 SHA256SUMS states for name, false when it lists none (images/lang/ has a list of its own) */
static bool sums_for(const struct release *r, const char *name, char out[65])
{
	bool lang = !strncmp(name, "lang/", 5);
	if (lang)
		name += 5;
	size_t nl = strlen(name);
	for (const char *l = buf_str(lang ? &r->lang_sums : &r->sha256sums); *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : "") {
		if (strspn(l, "0123456789abcdef") != 64 || l[64] != ' ')
			continue;
		const char *f = l + 65;
		if (*f == ' ' || *f == '*')
			f++;
		size_t fl = strcspn(f, "\r\n");
		if (fl == nl && !memcmp(f, name, nl)) {
			memcpy(out, l, 64);
			out[64] = 0;
			return true;
		}
	}
	return false;
}

bool release_lists(const struct release *r, const char *name)
{
	char h[65];
	return sums_for(r, name, h);
}

int release_get(struct release *r, const char *name, struct buf *out, char *err, size_t errlen)
{
	char want[65], got[65], sub[300];
	uint8_t h[32];
	snprintf(sub, sizeof sub, IMAGES "%s", name);
	if (!sums_for(r, name, want)) {
		struct buf tmp = { 0 };
		char e2[300];
		bool there = raw_get(r, sub, &tmp, e2, sizeof e2) != REL_MISSING;
		buf_free(&tmp);
		if (there)
			snprintf(err, errlen, "the release's SHA256SUMS does not list %s: it is not used", name);
		else
			snprintf(err, errlen, "the release has no %s", name);
		return there ? REL_UNLISTED : REL_MISSING;
	}
	int k = raw_get(r, sub, out, err, errlen);
	if (k)
		return k;
	sha256_raw(out->p ? out->p : (const uint8_t *)"", out->n, h);
	hex_of(h, 32, got);
	if (strcmp(want, got)) {
		snprintf(err, errlen, "%s is not the file the release's SHA256SUMS names (sha256 %.16s…, the list says %.16s…)", name, got,
			 want);
		buf_free(out);
		return REL_MISMATCH;
	}
	return REL_OK;
}

/* the release root: below a folder, the folder itself, its images/ parent, or its only subdirectory */
static int find_root_dir(struct release *r, char *err, size_t errlen)
{
	char *c = join(r->path, MANIFEST);
	bool here = file_is(c, false);
	free(c);
	if (here) {
		r->root = xstrdup(r->path);
		return RC_OK;
	}
	c = join(r->path, "IMAGES.manifest");
	here = file_is(c, false);
	free(c);
	if (here) {                                       /* the images/ folder itself: its parent is the root */
		r->root = join(r->path, "..");
		return RC_OK;
	}
	DIR *d = opendir(r->path);
	if (d) {
		struct dirent *e;
		char *found = NULL;
		int n = 0;
		while ((e = readdir(d))) {
			if (e->d_name[0] == '.')
				continue;
			char *sd = join(r->path, e->d_name);
			char *m = join(sd, MANIFEST);
			if (file_is(m, false)) {
				free(found);
				found = xstrdup(sd);
				n++;
			}
			free(m);
			free(sd);
		}
		closedir(d);
		if (n == 1) {
			r->root = found;
			return RC_OK;
		}
		free(found);
	}
	snprintf(err, errlen, "%s is not a complete Peter-Pon release. Download the release again.", r->path);
	return RC_REFUSED;
}

static int find_root_archive(struct release *r, char *err, size_t errlen)
{
	const char *tail = MANIFEST;
	size_t tl = strlen(tail);
	int n = 0;
	for (size_t i = 0; i < r->nm; i++) {
		const char *nm = r->m[i].name;
		size_t l = strlen(nm);
		if (l < tl || strcmp(nm + l - tl, tail) || (l > tl && nm[l - tl - 1] != '/'))
			continue;
		size_t pl = l - tl;
		if (memchr(nm, '/', pl ? pl - 1 : 0))           /* the root is at most one directory deep */
			continue;
		free(r->root);
		r->root = xstrndup(nm, pl ? pl - 1 : 0);
		n++;
	}
	if (n != 1) {
		snprintf(err, errlen, n ? "%s holds more than one release" : "%s is not a complete Peter-Pon release. Download the release again.", r->path);
		return RC_REFUSED;
	}
	return RC_OK;
}

/* an image buffer for slot_inspect */
struct memdev {
	const uint8_t *p;
	size_t n;
};
static long mem_pread(void *ctx, void *b, u32 n, u64 off)
{
	const struct memdev *m = ctx;
	if (off >= m->n)
		return 0;
	size_t k = m->n - (size_t)off < n ? m->n - (size_t)off : n;
	memcpy(b, m->p + off, k);
	return (long)k;
}

/* the image's kernel name and Peter-Pon revision, as the module's own reader reads them */
static int inspect_image(struct release *r, const struct buf *img, char *err, size_t errlen)
{
	uint8_t *mem = xcalloc(1, SI_MEM_TOTAL);
	struct memdev md = { img->p, img->n };
	struct si_io io = { mem_pread, &md, img->n, NULL, 0 };
	struct si_mem sm;
	memset(&sm, 0, sizeof sm);
	sm.in = mem;
	sm.out = sm.in + SI_IN_CAP;
	sm.xz = sm.out + SI_OUT_CAP;
	sm.meta = sm.xz + SI_XZ_CAP;
	sm.arena = sm.meta + SI_META_CAP;
	sm.json = (char *)sm.arena + SI_ARENA_CAP;
	static struct si s;
	si_init(&s, &io, &sm);
	si_inspect(&s);
	int rc = RC_OK;
	if (!s.have_uimage || !s.uimg.dcrc_ok) {
		snprintf(err, errlen, "The firmware image in %s is damaged or incomplete. Download the release again.", r->path);
		rc = RC_REFUSED;
	} else {
		snprintf(r->uimage_name, sizeof r->uimage_name, "%s", s.uimg.name);
		if (strncmp(s.uimg.name, "Peter-Pon ", 10)) {
			snprintf(err, errlen, "the release's image is not Peter-Pon's (its kernel is named '%s')", s.uimg.name);
			rc = RC_REFUSED;
		} else if (!s.file_text[3] || !kv_get(s.file_text[3], "PETERPON_REVISION", r->revision, sizeof r->revision)) {
			snprintf(err, errlen, "The firmware image in %s is damaged or incomplete. Download the release again.", r->path);
			rc = RC_REFUSED;
		} else if (strcmp(r->revision, r->label)) {
			snprintf(err, errlen, "the release's image is %s, its manifest says %s", r->revision, r->label);
			rc = RC_REFUSED;
		}
	}
	free(mem);
	return rc;
}

int release_open(const char *path, struct release *r, char *err, size_t errlen)
{
	memset(r, 0, sizeof *r);
	r->path = xstrdup(path);
	int rc;
	if (file_is(path, true)) {
		r->kind = REL_DIR;
		rc = find_root_dir(r, err, errlen);
	} else {
		int k = read_file(path, &r->data, REL_MAX);
		if (k) {
			snprintf(err, errlen, k == -1 ? "%s does not exist" : "%s could not be read (or is larger than a release)", path);
			return k == -1 ? RC_REFUSED : RC_FAIL;
		}
		if (r->data.n >= 4 && !memcmp(r->data.p, "PK\3\4", 4)) {
			r->kind = REL_ZIP;
			rc = zip_open(r, err, errlen);
		} else if (r->data.n >= 6 && !memcmp(r->data.p, "7z\xbc\xaf\x27\x1c", 6)) {
			r->kind = REL_7Z;
			rc = sz_open(r, err, errlen);
		} else {
			snprintf(err, errlen, "%s is not a Peter-Pon release (a .7z or .zip as you received it).", path);
			return RC_REFUSED;
		}
		if (rc == RC_OK)
			rc = find_root_archive(r, err, errlen);
	}
	if (rc)
		return rc;

	/* the manifest and the checksum list */
	struct buf man = { 0 };
	if (raw_get(r, MANIFEST, &man, err, errlen) || raw_get(r, SUMS, &r->sha256sums, err, errlen)) {
		buf_free(&man);
		snprintf(err, errlen, "%s is not a complete Peter-Pon release. Download the release again.", path);
		return RC_REFUSED;
	}
	char sz[32] = "", e2[300];
	if (raw_get(r, LANG_SUMS, &r->lang_sums, e2, sizeof e2))
		buf_free(&r->lang_sums);            /* (a release without languages) */
	kv_get(buf_str(&man), "label", r->label, sizeof r->label);
	kv_get(buf_str(&man), "kernel", r->kernel, sizeof r->kernel);
	kv_get(buf_str(&man), "built", r->built, sizeof r->built);
	/* flash=NAME flash_md5=… flash_size=… on one line */
	for (const char *l = buf_str(&man); *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : "") {
		if (strncmp(l, "flash=", 6))
			continue;
		sscanf(l, "flash=%159s", r->image);
		const char *m5 = strstr(l, "flash_md5="), *fs = strstr(l, "flash_size=");
		if (m5)
			sscanf(m5, "flash_md5=%39s", r->image_md5);
		if (fs)
			sscanf(fs, "flash_size=%31s", sz);
		break;
	}
	buf_free(&man);
	r->image_size = strtoull(sz, NULL, 10);
	if (!r->label[0] || !r->image[0] || strchr(r->image, '/')) {
		snprintf(err, errlen, "%s is not a complete Peter-Pon release. Download the release again.", path);
		return RC_REFUSED;
	}

	/* the image: proven, then read by the module's own reader */
	struct buf img = { 0 };
	int k = release_get(r, r->image, &img, err, errlen);
	if (k) {
		buf_free(&img);
		return k == REL_BROKEN ? RC_FAIL : RC_REFUSED;
	}
	char m5[33];
	md5_hex(img.p, img.n, m5);
	if ((r->image_size && img.n != r->image_size) || (r->image_md5[0] && strcmp(m5, r->image_md5))) {
		snprintf(err, errlen, "The firmware image in %s is damaged or incomplete. Download the release again.", path);
		buf_free(&img);
		return RC_REFUSED;
	}
	uint8_t h[32];
	sha256_raw(img.p, img.n, h);
	hex_of(h, 32, r->image_sha256);
	rc = inspect_image(r, &img, err, errlen);
	buf_free(&img);
	return rc;
}

void release_json(struct release *r, struct buf *out)
{
	static char doc[8192];
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	sb_puts(&sb, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"release\",\"kind\":");
	omng_json_str(&sb, r->kind == REL_DIR ? "folder" : r->kind == REL_ZIP ? "zip" : "7z");
	sb_puts(&sb, ",\"path\":");
	omng_json_str(&sb, r->path);
	sb_puts(&sb, ",\"label\":");
	omng_json_str(&sb, r->label);
	sb_puts(&sb, ",\"kernel\":");
	omng_json_str(&sb, r->kernel);
	sb_puts(&sb, ",\"built\":");
	omng_json_str(&sb, r->built);
	sb_puts(&sb, ",\"image\":{\"name\":");
	omng_json_str(&sb, r->image);
	sb_puts(&sb, ",\"size\":");
	sb_putu64(&sb, r->image_size);
	sb_puts(&sb, ",\"md5\":");
	omng_json_str(&sb, r->image_md5);
	sb_puts(&sb, ",\"sha256\":");
	omng_json_str(&sb, r->image_sha256);
	sb_puts(&sb, ",\"kernel_name\":");
	omng_json_str(&sb, r->uimage_name);
	sb_puts(&sb, ",\"revision\":");
	omng_json_str(&sb, r->revision);
	sb_puts(&sb, "},\"scripts\":{");
	for (size_t i = 0; i < sizeof SCRIPTS / sizeof SCRIPTS[0]; i++) {
		struct buf b = { 0 };
		char e[256];
		int k = release_get(r, SCRIPTS[i], &b, e, sizeof e);
		buf_free(&b);
		if (i)
			sb_putc(&sb, ',');
		omng_json_key(&sb, SCRIPTS[i]);
		omng_json_str(&sb, k == REL_OK ? "proven" : k == REL_MISSING ? "missing" : k == REL_UNLISTED ? "not_listed"
				    : k == REL_MISMATCH ? "mismatch" : "unreadable");
	}
	sb_puts(&sb, "}}\n");
	buf_reset(out);
	buf_add(out, doc, sb.len);
}

void release_close(struct release *r)
{
	for (size_t i = 0; i < r->nm; i++)
		free(r->m[i].name);
	free(r->m);
	sz_free(r);
	buf_free(&r->data);
	buf_free(&r->sha256sums);
	buf_free(&r->lang_sums);
	free(r->path);
	free(r->root);
	memset(r, 0, sizeof *r);
}
