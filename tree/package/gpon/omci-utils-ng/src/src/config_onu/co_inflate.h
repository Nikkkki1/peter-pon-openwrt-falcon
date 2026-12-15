/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_INFLATE_H
#define CO_INFLATE_H

#include "base/base.h"

#define CO_INF_EINPUT   (-1)   /* ran out of input */
#define CO_INF_EOUTPUT  (-2)   /* output would exceed outcap */
#define CO_INF_EBLOCK   (-3)   /* invalid block type (3) */
#define CO_INF_ESTORED  (-4)   /* stored block length / complement mismatch */
#define CO_INF_ECODE    (-5)   /* invalid Huffman code set or symbol */
#define CO_INF_EDIST    (-6)   /* distance reaches before the start of the output */
#define CO_INF_EGZHDR   (-7)   /* not a gzip member (magic, method 8, reserved flags) */
#define CO_INF_EGZCRC   (-8)   /* CRC32 or ISIZE trailer mismatch (or FHCRC mismatch) */
#define CO_INF_ETRAIL   (-9)   /* bytes after the gzip member */

/* Raw deflate stream. Returns the number of bytes written (>= 0) or a CO_INF_E* code. *consumed (may be NULL)
 * receives the number of input bytes used, rounded up to the byte holding the last bit. */
long co_inflate(const u8 *in, u32 inlen, u32 *consumed, u8 *out, u32 outcap);

/* One complete gzip member occupying EXACTLY inlen bytes (trailing bytes are refused: this is a strict parser).
 * FEXTRA/FNAME/FCOMMENT/FHCRC are honoured. The CRC32 and ISIZE trailer are verified. */
long co_gunzip(const u8 *in, u32 inlen, u8 *out, u32 outcap);

const char *co_inflate_strerror(long code);

#endif
