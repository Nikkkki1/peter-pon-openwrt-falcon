/* SPDX-License-Identifier: GPL-2.0-only */
/* base.h — the short fixed-width types, two attributes, ARRAY_LEN, the MIPS ioctl encoding, and the big-endian field and
 * hex-digit helpers every library and program here uses (static inline only: no object). Only the compiler's headers and
 * <sys/param.h> (musl's MIN / MAX; <string.h> too on Windows, for the two functions below that mingw-w64 lacks), so PURE code
 * compiles for the x86_64 host tests and the PC tool too. Why ours: shorthand no library
 * defines with these names (ARRAY_LEN: libubox's ARRAY_SIZE would collide in the programs that include it; musl's <endian.h>
 * swaps a WORD, it does not read a field at any byte offset), and an ioctl encoder that names the MIPS numbers on the host as
 * well (MIPS_IOC). */
#ifndef LIB_BASE_H
#define LIB_BASE_H

#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdbool.h>
#include <sys/param.h>          /* MIN, MAX */
#include <stdio.h>

/* A PURE file built for a host whose C library lacks these (Windows' mingw-w64 and macOS: ponfigurator, the PC tool, compiles the
 * unit identification core for them) gets the same meaning here; musl and glibc have both. */
#ifndef MIN
#define MIN(a, b) (((a) < (b)) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) (((a) > (b)) ? (a) : (b))
#endif
#if defined(_WIN32) || defined(__APPLE__)
static inline void explicit_bzero(void *p, size_t n)
{
	volatile unsigned char *b = p;            /* volatile: the stores stay, as explicit_bzero's must */
	while (n--) *b++ = 0;
}
#endif
#if defined(_WIN32)
#include <string.h>
/* mingw-w64 has neither: the BSD / glibc meanings */
static inline size_t strlcpy(char *d, const char *s, size_t n)
{
	size_t l = strlen(s);
	if (n) {
		size_t k = l < n - 1 ? l : n - 1;
		memcpy(d, s, k);
		d[k] = 0;
	}
	return l;
}
static inline void *memmem(const void *h, size_t hn, const void *nd, size_t nn)
{
	const unsigned char *a = h;
	if (!nn) return (void *)a;
	for (size_t i = 0; nn <= hn && i <= hn - nn; i++)
		if (a[i] == *(const unsigned char *)nd && !memcmp(a + i, nd, nn)) return (void *)(a + i);
	return NULL;
}
#endif

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;

#define ATTR_PRINTF(a, b) __attribute__((format(printf, a, b)))
#define ARRAY_LEN(a) (sizeof(a) / sizeof((a)[0]))

/* MIPS ioctl request numbers (arch/mips/include/uapi/asm/ioctl.h: 13 size bits, 3 direction bits NONE=1 READ=2 WRITE=4). The
 * GPON drivers' and MTD's request ids are MIPS ABI numbers; code also compiled for the x86_64 host tests (uenv.c, the omcid
 * hook) must name the SAME numbers there, which the host C library's _IOC does not (x86: 14 size bits, READ=2 at bit 30).
 * On MIPS these equal musl's _IO / _IOC (asserted in lib/io/io.c). */
#define MIPS_IOC_NONE 1u
#define MIPS_IOC_READ 2u
#define MIPS_IOC_WRITE 4u
#define MIPS_IOC(dir, type, nr, size) \
	((u32)(((u32)(dir) << 29) | (((u32)(size) & 0x1fffu) << 16) | ((u32)(type) << 8) | (u32)(nr)))
#define MIPS_IO(type, nr) MIPS_IOC(MIPS_IOC_NONE, type, nr, 0)
#define MIPS_IOR(type, nr, size) MIPS_IOC(MIPS_IOC_READ, type, nr, size)
#define MIPS_IOW(type, nr, size) MIPS_IOC(MIPS_IOC_WRITE, type, nr, size)

static inline u32 get_be16(const void *p)            /* u32, not u16: `get_be16(p) << 16` must not shift a promoted int */
{
	const u8 *b = p;
	return (u32)b[0] << 8 | b[1];
}
static inline u32 get_be32(const void *p)
{
	const u8 *b = p;
	return (u32)b[0] << 24 | (u32)b[1] << 16 | (u32)b[2] << 8 | b[3];
}
static inline void set_be16(void *p, u32 v)
{
	u8 *b = p;
	b[0] = (u8)(v >> 8);
	b[1] = (u8)v;
}
static inline void set_be32(void *p, u32 v)
{
	u8 *b = p;
	b[0] = (u8)(v >> 24);
	b[1] = (u8)(v >> 16);
	b[2] = (u8)(v >> 8);
	b[3] = (u8)v;
}
static inline int hex_digit(int c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

#endif
