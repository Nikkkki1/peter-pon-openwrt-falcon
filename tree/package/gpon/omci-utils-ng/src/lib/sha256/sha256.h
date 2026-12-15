/* SPDX-License-Identifier: GPL-2.0-only */
/* sha256.h — FIPS 180-4 SHA-256 and RFC 2104 HMAC over it (PURE: host tests too).
 * Why ours: musl has no hash (its crypt's SHA-256 is internal); a keyed digest of a credential that never leaves the unit
 * and uboot_inspect's partition digests need one. Streaming: init, update any number of times, final.
 * hmac_sha256_final wipes the context; the key is copied into the two prepared hash states only (wiped from the stack). */
#ifndef LIB_SHA256_H
#define LIB_SHA256_H

#include "base/base.h"

#define SHA256_LEN 32
struct sha256 {
	u32 h[8];
	u64 n;
	u8 blk[64];
};
void sha256_init(struct sha256 *c);
void sha256_update(struct sha256 *c, const void *p, size_t n);
void sha256_final(struct sha256 *c, u8 out[SHA256_LEN]);
struct hmac_sha256 {
	struct sha256 in, out;
};
void hmac_sha256_init(struct hmac_sha256 *m, const void *key, size_t klen);
void hmac_sha256_update(struct hmac_sha256 *m, const void *p, size_t n);
void hmac_sha256_final(struct hmac_sha256 *m, u8 out[SHA256_LEN]);

#endif
