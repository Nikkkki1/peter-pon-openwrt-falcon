// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the .zip reader of a release (release.h). The end-of-central-directory record, then each central directory
 * entry (name, method, CRC-32, sizes, the local header's offset); a member's bytes are the local header's data, stored or
 * deflated (zlib's raw inflate), and its CRC-32 is checked. Refused: ZIP64 (no release comes near 4 GiB), encryption, other
 * methods, an entry that points outside the file.
 */
#include "release.h"
#include <zlib.h>
#include <stdlib.h>
#include <string.h>

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

int zip_open(struct release *r, char *err, size_t errlen)
{
	const uint8_t *a = r->data.p;
	size_t n = r->data.n;
	if (n < 22) {
		snprintf(err, errlen, "%s is not a zip archive (too short)", r->path);
		return RC_REFUSED;
	}
	/* the end record: its signature in the last 22 + 65535 bytes (a comment may follow it) */
	size_t e = n - 22, stop = n > 22 + 65535 ? n - 22 - 65535 : 0;
	for (;; e--) {
		if (le32(a + e) == 0x06054b50u && e + 22 + le16(a + e + 20) == n)
			break;
		if (e == stop) {
			snprintf(err, errlen, "%s is not a zip archive (no end record)", r->path);
			return RC_REFUSED;
		}
	}
	uint32_t count = le16(a + e + 10), cdsize = le32(a + e + 12), cdoff = le32(a + e + 16);
	if (count == 0xffff || cdoff == 0xffffffffu || (uint64_t)cdoff + cdsize > e) {
		snprintf(err, errlen, "%s: a ZIP64 or damaged archive (its central directory is not where it says)", r->path);
		return RC_REFUSED;
	}
	r->m = xcalloc(count ? count : 1, sizeof *r->m);
	size_t p = cdoff;
	for (uint32_t i = 0; i < count; i++) {
		if (p + 46 > (size_t)cdoff + cdsize || le32(a + p) != 0x02014b50u) {
			snprintf(err, errlen, "%s: entry %u of its central directory is damaged", r->path, i);
			return RC_REFUSED;
		}
		uint32_t flags = le16(a + p + 8), method = le16(a + p + 10), nl = le16(a + p + 28), xl = le16(a + p + 30),
			 cl = le16(a + p + 32);
		if (p + 46 + nl > (size_t)cdoff + cdsize) {
			snprintf(err, errlen, "%s: entry %u's name runs past the central directory", r->path, i);
			return RC_REFUSED;
		}
		struct rel_member *m = &r->m[r->nm++];
		m->name = xstrndup((const char *)a + p + 46, nl);
		m->crc = le32(a + p + 16);
		m->has_crc = true;
		m->csize = le32(a + p + 20);
		m->size = le32(a + p + 24);
		m->off = le32(a + p + 42);
		m->method = (int)method;
		m->readable = !(flags & 1) && (method == 0 || method == 8) && m->size != 0xffffffffu && m->csize != 0xffffffffu;
		p += 46 + nl + xl + cl;
	}
	return RC_OK;
}

int zip_read(struct release *r, const struct rel_member *m, struct buf *out, char *err, size_t errlen)
{
	const uint8_t *a = r->data.p;
	size_t n = r->data.n;
	if (!m->readable) {
		snprintf(err, errlen, "%s: %s is encrypted or packed by a method this program does not read", r->path, m->name);
		return REL_BROKEN;
	}
	if (m->off + 30 > n || le32(a + m->off) != 0x04034b50u) {
		snprintf(err, errlen, "%s: %s's local header is damaged", r->path, m->name);
		return REL_BROKEN;
	}
	uint64_t d = m->off + 30 + le16(a + m->off + 26) + le16(a + m->off + 28);
	if (d + m->csize > n) {
		snprintf(err, errlen, "%s: %s runs past the end of the archive (a cut download?)", r->path, m->name);
		return REL_BROKEN;
	}
	buf_reset(out);
	if (m->method == 0) {
		if (m->csize != m->size) {
			snprintf(err, errlen, "%s: %s's sizes disagree", r->path, m->name);
			return REL_BROKEN;
		}
		buf_add(out, a + d, (size_t)m->size);
	} else {
		z_stream z;
		memset(&z, 0, sizeof z);
		if (inflateInit2(&z, -15) != Z_OK) {
			snprintf(err, errlen, "the deflate decoder did not start");
			return REL_BROKEN;
		}
		uint8_t *o = xmalloc((size_t)m->size + 1);
		z.next_in = (Bytef *)(a + d);
		z.avail_in = (uInt)m->csize;
		z.next_out = o;
		z.avail_out = (uInt)m->size + 1;
		int zr = inflate(&z, Z_FINISH);
		uint64_t got = z.total_out;
		inflateEnd(&z);
		if (zr != Z_STREAM_END || got != m->size) {
			free(o);
			snprintf(err, errlen, "%s: %s does not inflate to its size (a damaged archive)", r->path, m->name);
			return REL_BROKEN;
		}
		buf_add(out, o, (size_t)got);
		free(o);
	}
	if ((uint32_t)crc32(0, out->p, (uInt)out->n) != m->crc) {
		snprintf(err, errlen, "%s: %s fails its CRC-32 in the archive (a damaged archive)", r->path, m->name);
		return REL_BROKEN;
	}
	return REL_OK;
}
