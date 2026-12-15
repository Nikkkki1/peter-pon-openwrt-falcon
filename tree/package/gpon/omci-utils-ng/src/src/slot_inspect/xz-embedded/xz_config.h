/* xz_config.h — omci-utils-ng's configuration of xz-embedded for a userspace build with NO heap
 * (src/slot_inspect/). NOT an upstream file: upstream's userspace/xz_config.h is the model; xz_private.h includes this
 * header whenever __KERNEL__ is not defined. SPDX-License-Identifier: 0BSD (same terms as the code it configures).
 *
 * What is enabled: the .xz stream decoder (xz_dec_stream.c, squashfs-xz blocks) and the MicroLZMA decoder
 * (xz_dec_lzma2.c, EROFS lzma pclusters). No BCJ filter: a stream that names one is XZ_OPTIONS_ERROR, reported, never
 * guessed. XZ_DEC_ANY_CHECK is NOT defined (as in the kernel): a stream whose check is not CRC32/none is XZ_OPTIONS_ERROR
 * (squashfs-tools writes CRC32; single-call mode could not continue past XZ_UNSUPPORTED_CHECK anyway).
 * Memory: kmalloc/vmalloc are si_xz_alloc — a bump allocator over caller memory (src/slot_inspect/si_xz.c); free is a
 * no-op: every decoder is allocated once per run. */
#ifndef XZ_CONFIG_H
#define XZ_CONFIG_H

#define XZ_DEC_MICROLZMA

#define XZ_INTERNAL_CRC32 0

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "xz.h"
#include "crc32/crc32.h"
#define xz_crc32(buf, size, crc) crc32_ieee((crc), (buf), (size))

void *si_xz_alloc(size_t n);
#define kmalloc(size, flags) si_xz_alloc(size)
#define kfree(ptr) ((void)(ptr))
#define vmalloc(size) si_xz_alloc(size)
#define vfree(ptr) ((void)(ptr))

#define memeq(a, b, size) (memcmp(a, b, size) == 0)
#define memzero(buf, size) memset(buf, 0, size)

#ifndef min
#	define min(x, y) ((x) < (y) ? (x) : (y))
#endif
#define min_t(type, x, y) min(x, y)

#ifndef fallthrough
#	define fallthrough __attribute__((__fallthrough__))
#endif
#ifndef __always_inline
#	define __always_inline inline __attribute__((__always_inline__))
#endif

static inline uint32_t get_le32(const uint8_t *buf)
{
	return (uint32_t)buf[0] | ((uint32_t)buf[1] << 8) | ((uint32_t)buf[2] << 16) | ((uint32_t)buf[3] << 24);
}

#endif
