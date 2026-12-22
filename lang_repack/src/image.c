// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack: the sysupgrade image, as target/linux/lantiq/image/Makefile builds it for this device:
 *     IMAGE/sysupgrade.bin := append-kernel | append-rootfs | pad-rootfs | check-size | append-metadata
 *   append-kernel   the uImage (64-byte header + LZMA kernel), padded inside to a 64 KiB multiple (falcon.mk pad-offset)
 *   append-rootfs   the EROFS image, `blocks << blkszbits` bytes
 *   pad-rootfs      padjffs2 with 4 8 16 64 128 256 (KiB): 0xff to each boundary, then the JFFS2 end mark de ad c0 de
 *   check-size      the file so far <= IMAGE_SIZE (7424k)
 *   append-metadata fwtool -I: an 8-byte header (version 0, flags 0), the metadata JSON, a 16-byte trailer
 *                   {"FWx0", crc32 (no final inversion, over EVERYTHING before the trailer), type 1, pad, size}
 * The image is not signed (CONFIG_SIGN_FIRMWARE has no key here: the last trailer is type 1); a signed one is refused,
 * as a repack could not carry a valid signature. Every field is re-derived from the bytes and checked on read; a
 * rebuilt image keeps the uImage and the metadata block byte for byte.
 */
#include "lr.h"
#include <string.h>

#define UIMAGE_MAGIC 0x27051956u
#define FW_MAGIC 0x46577830u	/* "FWx0" */

static uint32_t fwtool_crc(uint32_t state, const uint8_t *p, size_t n)
{
	/* fwtool's crc32_block(): reflected 0xedb88320, the caller's state in and out, no inversion = ~zlib(~state) */
	return ~crc32_zlib(~state, p, n);
}

/* padjffs2 <file> 4 8 16 64 128 256 (tools/padjffs2/src/padjffs2.c, no -x, eof mark de ad c0 de) */
static void padjffs2(size_t in_len, struct buf *out)
{
	static const uint8_t mark[4] = { 0xde, 0xad, 0xc0, 0xde };
	uint32_t pad_mask = (4u | 8u | 16u | 64u | 128u | 256u) << 10;
	size_t out_len = in_len;

	while (pad_mask) {
		uint32_t mask = 0;
		int i;

		for (i = 10; i < 32; i++) {
			mask = 1u << i;
			if (pad_mask & mask)
				break;
		}
		in_len = (in_len + mask - 1) & ~((size_t)mask - 1);
		for (i = 10; i < 32; i++) {
			mask = 1u << i;
			if ((in_len & (mask - 1)) == 0)
				pad_mask &= ~mask;
		}
		while (out_len < in_len) {
			uint8_t ff[512];
			size_t k = in_len - out_len > sizeof(ff) ? sizeof(ff) : in_len - out_len;

			memset(ff, 0xff, k);
			buf_add(out, ff, k);
			out_len += k;
		}
		buf_add(out, mark, sizeof(mark));
		out_len += sizeof(mark);
	}
}

int fw_parse(const uint8_t *p, size_t n, struct fwimage *fw, char *err, size_t errlen)
{
	uint8_t hdr[64];
	uint32_t ih_size, tr_size, crc;
	size_t sb, fw_end;
	struct buf pad = { 0 };
	const uint8_t *tr;

	memset(fw, 0, sizeof(*fw));
	if (n < 64 + 1024 + 128 + 16 || be32(p) != UIMAGE_MAGIC) {
		snprintf(err, errlen, "this is not a firmware file of this kind (no uImage header)");
		return -1;
	}
	memcpy(hdr, p, 64);
	memset(hdr + 4, 0, 4);
	if (crc32_zlib(0, hdr, 64) != be32(p + 4)) {
		snprintf(err, errlen, "the firmware file's kernel header is damaged (header checksum)");
		return -1;
	}
	ih_size = be32(p + 12);
	if (ih_size > n - 64) {
		snprintf(err, errlen, "the firmware file is truncated (the kernel is cut short)");
		return -1;
	}
	if (crc32_zlib(0, p + 64, ih_size) != be32(p + 24)) {
		snprintf(err, errlen, "the firmware file's kernel is damaged (data checksum)");
		return -1;
	}
	fw->kernel_len = 64 + (size_t)ih_size;
	if (fw->kernel_len % ERASE_BLOCK) {
		snprintf(err, errlen, "the kernel does not end on a 64 KiB boundary (not a firmware file of this release)");
		return -1;
	}
	sb = fw->kernel_len + 1024;
	if (sb + 128 > n || le32(p + sb) != 0xe0f5e1e2u) {
		snprintf(err, errlen, "no EROFS file system after the kernel (not a firmware file of this release)");
		return -1;
	}
	if (p[sb + 12] < 9 || p[sb + 12] > 16) {
		snprintf(err, errlen, "the file system's block size is not one this program knows");
		return -1;
	}
	fw->rootfs_len = (size_t)le32(p + sb + 0x24) << p[sb + 12];
	fw->build_time = le64(p + sb + 0x18);
	if (fw->rootfs_len > n - fw->kernel_len) {
		snprintf(err, errlen, "the firmware file is truncated (the file system is cut short)");
		return -1;
	}
	padjffs2(fw->kernel_len + fw->rootfs_len, &pad);
	fw_end = fw->kernel_len + fw->rootfs_len + pad.n;
	if (fw_end + 8 + 16 > n || memcmp(p + fw->kernel_len + fw->rootfs_len, pad.p, pad.n)) {
		buf_free(&pad);
		snprintf(err, errlen, "the padding after the file system is not what the build writes (truncated or modified)");
		return -1;
	}
	buf_free(&pad);
	tr = p + n - 16;
	if (be32(tr) != FW_MAGIC) {
		snprintf(err, errlen, "the firmware file has no metadata trailer (truncated or not a sysupgrade image)");
		return -1;
	}
	if (tr[8] != 1) {
		snprintf(err, errlen, "the firmware file is signed; a signed image cannot be rebuilt");
		return -1;
	}
	tr_size = be32(tr + 12);
	if (tr_size != n - fw_end) {
		snprintf(err, errlen, "the metadata trailer does not end the file where the build puts it (truncated or modified)");
		return -1;
	}
	fw->meta_off = fw_end;
	fw->meta_len = tr_size - 16;
	if (memcmp(p + fw_end, "\0\0\0\0\0\0\0\0", 8) || p[fw_end + 8] != '{') {
		snprintf(err, errlen, "the metadata block is not fwtool's (version 0, JSON)");
		return -1;
	}
	crc = fwtool_crc(0xffffffffu, p, n - 16);
	if (crc != be32(tr + 4)) {
		snprintf(err, errlen, "the firmware file is damaged (metadata checksum)");
		return -1;
	}
	buf_add(&fw->raw, p, n);
	return 0;
}

void fw_assemble(const struct fwimage *in, const uint8_t *rootfs, size_t rootfs_len, struct buf *out)
{
	uint8_t tr[16];

	memset(out, 0, sizeof(*out));
	buf_add(out, in->raw.p, in->kernel_len);
	buf_add(out, rootfs, rootfs_len);
	padjffs2(in->kernel_len + rootfs_len, out);
	buf_add(out, in->raw.p + in->meta_off, in->meta_len);
	memset(tr, 0, sizeof(tr));
	put_be32(tr, FW_MAGIC);
	tr[8] = 1;
	put_be32(tr + 12, (uint32_t)(in->meta_len + 16));
	put_be32(tr + 4, fwtool_crc(0xffffffffu, out->p, out->n));
	buf_add(out, tr, sizeof(tr));
}

int fw_fits(size_t kernel_len, size_t rootfs_len, size_t *free_blocks, char *err, size_t errlen)
{
	struct buf pad = { 0 };
	size_t end = kernel_len + rootfs_len, used = (end + ERASE_BLOCK - 1) / ERASE_BLOCK * ERASE_BLOCK, sz;

	padjffs2(end, &pad);
	sz = end + pad.n;
	buf_free(&pad);
	*free_blocks = used <= SLOT_IMAGE0 ? (SLOT_IMAGE0 - used) / ERASE_BLOCK : 0;
	if (sz > SLOT_IMAGE0) {
		snprintf(err, errlen, "the firmware would be %zu bytes, more than the %u-byte flash slot", sz, SLOT_IMAGE0);
		return -1;
	}
	if (*free_blocks < MIN_OVERLAY_BLOCKS) {
		snprintf(err, errlen, "the firmware would leave %zu erase block(s) for the settings; at least %d are needed",
			 *free_blocks, MIN_OVERLAY_BLOCKS);
		return -1;
	}
	return 0;
}
