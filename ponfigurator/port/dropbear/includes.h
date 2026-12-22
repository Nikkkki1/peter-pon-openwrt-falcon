/* SPDX-License-Identifier: GPL-2.0-only */
/* the two things dropbear's curve25519.c takes from dropbear (port/libssh2_ed25519.c): which parts to build, and SHA-512 —
   mbedTLS's here, behind dropbear's libtomcrypt-style names */
#ifndef PONF_DROPBEAR_INCLUDES_H
#define PONF_DROPBEAR_INCLUDES_H
#include <stddef.h>
#include <string.h>
#include <mbedtls/sha512.h>

#define DROPBEAR_CURVE25519_DEP 1
#define DROPBEAR_ED25519 1
#define DROPBEAR_SIGNKEY_VERIFY 1

typedef mbedtls_sha512_context hash_state;
static inline void sha512_init(hash_state *h)
{
	mbedtls_sha512_init(h);
	mbedtls_sha512_starts(h, 0);
}
static inline void sha512_process(hash_state *h, const unsigned char *m, unsigned long long n)
{
	mbedtls_sha512_update(h, m, (size_t)n);
}
static inline int sha512_done(hash_state *h, unsigned char *out)
{
	int r = mbedtls_sha512_finish(h, out);
	mbedtls_sha512_free(h);
	return r;
}
#endif
