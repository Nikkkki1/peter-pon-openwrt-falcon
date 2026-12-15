/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE
#include "gh_issue.h"
#include <mbedtls/base64.h>
#include <mbedtls/bignum.h>
#include <mbedtls/ecdh.h>
#include <mbedtls/ecp.h>
#include <mbedtls/gcm.h>
#include <mbedtls/hkdf.h>
#include <mbedtls/md.h>
#include <mbedtls/platform_util.h>
#include <zlib.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>

static const char PROJECT_KEY_PEM[] =
	"-----BEGIN PUBLIC KEY-----\n"
	"MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEkbgS4HZ6lqXlek9VAO3FD9b3CqW7\n"
	"0wBnqcSC7eqo+Zht3xB62VWSKoti/Q/nRKTog3E+5XksE9u1OwArFWRWew==\n"
	"-----END PUBLIC KEY-----\n";

/* a P-256 SubjectPublicKeyInfo is 91 bytes: this fixed head (SEQUENCE, AlgorithmIdentifier id-ecPublicKey + prime256v1, BIT
 * STRING of 66 bytes with no unused bits) and the 65-byte uncompressed point */
static const u8 SPKI_P256_HEAD[26] = {
	0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d,
	0x03, 0x01, 0x07, 0x03, 0x42, 0x00 };

/* the public key's 65-byte point from a PEM "PUBLIC KEY" text (only P-256 is taken) */
static bool pem_point(const char *pem, u8 pt[GH_SEAL_POINT], char *why, u32 cap)
{
	static const char b[] = "-----BEGIN PUBLIC KEY-----", e[] = "-----END PUBLIC KEY-----";
	const char *p = strstr(pem, b), *q = p ? strstr(p, e) : NULL;
	if (!p || !q) { snprintf(why, cap, "the key is not a PEM public key"); return false; }
	p += sizeof b - 1;
	char b64[256];
	u32 n = 0;
	for (; p < q; p++) {
		if (*p == '\n' || *p == '\r' || *p == ' ' || *p == '\t') continue;
		if (n + 1 >= sizeof b64) { snprintf(why, cap, "the key is not a P-256 public key"); return false; }
		b64[n++] = *p;
	}
	u8 der[128];
	size_t dl = 0;
	if (mbedtls_base64_decode(der, sizeof der, &dl, (const u8 *)b64, n) || dl != sizeof SPKI_P256_HEAD + GH_SEAL_POINT ||
	    memcmp(der, SPKI_P256_HEAD, sizeof SPKI_P256_HEAD) || der[sizeof SPKI_P256_HEAD] != 0x04) {
		snprintf(why, cap, "the key is not a P-256 public key");
		return false;
	}
	memcpy(pt, der + sizeof SPKI_P256_HEAD, GH_SEAL_POINT);
	return true;
}

static int rng(void *ctx, unsigned char *out, size_t n)
{
	(void)ctx;
	while (n) {
		ssize_t g = getrandom(out, n, 0);
		if (g < 0) {
			if (errno == EINTR) continue;
			return MBEDTLS_ERR_ECP_RANDOM_FAILED;
		}
		out += g;
		n -= (size_t)g;
	}
	return 0;
}

static void b64_lines(strbuf *sb, const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i += 57) {                    /* 57 bytes = 76 base64 characters per line */
		gh_b64(sb, p + i, MIN(57u, n - i));
		sb_putc(sb, '\n');
	}
}

int gh_seal(const u8 *in, u32 n, const char *key_pem, char **text, u32 *tlen, char *why, u32 cap)
{
	*text = NULL;
	*tlen = 0;
	if (n > GH_SEAL_IN_MAX) {
		snprintf(why, cap, "the file is larger than a sealed block takes (%u bytes)", GH_SEAL_IN_MAX);
		return -EFBIG;
	}
	u8 R[GH_SEAL_POINT];
	if (!pem_point(key_pem ? key_pem : PROJECT_KEY_PEM, R, why, cap)) return -EINVAL;
	/* P: the input compressed */
	uLongf zl = compressBound(n);
	u32 hdr = 1u + GH_SEAL_POINT + GH_SEAL_NONCE;
	u8 *blob = malloc(hdr + zl + GH_SEAL_TAG), *z = malloc(zl);
	if (!blob || !z) { free(blob); free(z); snprintf(why, cap, "out of memory"); return -ENOMEM; }
	if (compress2(z, &zl, in, n, 9) != Z_OK) {
		free(blob); free(z);
		snprintf(why, cap, "the file could not be compressed");
		return -EIO;
	}
	u32 blen = hdr + (u32)zl + GH_SEAL_TAG;
	if (gh_seal_text_len(blen) > GH_SEAL_TEXT_MAX) {
		free(blob); free(z);
		snprintf(why, cap, "the sealed block would be %llu characters, more than a gist file takes (%u): send a smaller file",
			 (unsigned long long)gh_seal_text_len(blen), GH_SEAL_TEXT_MAX);
		return -EFBIG;
	}
	/* e, E and Z */
	int rc = -EIO;
	mbedtls_ecp_group g;
	mbedtls_mpi d, zs;
	mbedtls_ecp_point Q, Rp;
	mbedtls_ecp_group_init(&g);
	mbedtls_mpi_init(&d);
	mbedtls_mpi_init(&zs);
	mbedtls_ecp_point_init(&Q);
	mbedtls_ecp_point_init(&Rp);
	u8 Z[32], K[32], salt[2 * GH_SEAL_POINT], aad[sizeof GH_SEAL_MAGIC - 1 + GH_SEAL_POINT];
	size_t ol = 0;
	mbedtls_gcm_context gcm;
	mbedtls_gcm_init(&gcm);
	blob[0] = GH_SEAL_VERSION;
	if (mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1) ||
	    mbedtls_ecp_point_read_binary(&g, &Rp, R, sizeof R) || mbedtls_ecp_check_pubkey(&g, &Rp)) {
		snprintf(why, cap, "the key is not a point of P-256");
		rc = -EINVAL;
		goto out;
	}
	if (mbedtls_ecdh_gen_public(&g, &d, &Q, rng, NULL) ||
	    mbedtls_ecp_point_write_binary(&g, &Q, MBEDTLS_ECP_PF_UNCOMPRESSED, &ol, blob + 1, GH_SEAL_POINT) || ol != GH_SEAL_POINT ||
	    mbedtls_ecdh_compute_shared(&g, &zs, &Rp, &d, rng, NULL) || mbedtls_mpi_write_binary(&zs, Z, sizeof Z)) {
		snprintf(why, cap, "the key agreement failed");
		goto out;
	}
	memcpy(salt, blob + 1, GH_SEAL_POINT);
	memcpy(salt + GH_SEAL_POINT, R, GH_SEAL_POINT);
	if (mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), salt, sizeof salt, Z, sizeof Z, (const u8 *)GH_SEAL_INFO,
			 sizeof GH_SEAL_INFO - 1, K, sizeof K)) {
		snprintf(why, cap, "the key derivation failed");
		goto out;
	}
	if (rng(NULL, blob + 1 + GH_SEAL_POINT, GH_SEAL_NONCE)) {
		snprintf(why, cap, "no random bytes");
		goto out;
	}
	memcpy(aad, GH_SEAL_MAGIC, sizeof GH_SEAL_MAGIC - 1);
	memcpy(aad + sizeof GH_SEAL_MAGIC - 1, blob + 1, GH_SEAL_POINT);
	if (mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, K, 256) ||
	    mbedtls_gcm_crypt_and_tag(&gcm, MBEDTLS_GCM_ENCRYPT, zl, blob + 1 + GH_SEAL_POINT, GH_SEAL_NONCE, aad, sizeof aad, z,
				      blob + hdr, GH_SEAL_TAG, blob + hdr + zl)) {
		snprintf(why, cap, "the encryption failed");
		goto out;
	}
	/* the text */
	u32 tcap = (u32)gh_seal_text_len(blen) + 1u;
	char *t = malloc(tcap);
	if (!t) { snprintf(why, cap, "out of memory"); rc = -ENOMEM; goto out; }
	strbuf sb;
	sb_init(&sb, t, tcap);
	sb_puts(&sb, GH_SEAL_MAGIC "\n");
	b64_lines(&sb, blob, blen);
	if (sb.overflow) { free(t); snprintf(why, cap, "the sealed block did not fit"); goto out; }
	*text = t;
	*tlen = sb.len;
	rc = 0;
out:
	mbedtls_platform_zeroize(Z, sizeof Z);
	mbedtls_platform_zeroize(K, sizeof K);
	mbedtls_gcm_free(&gcm);
	mbedtls_mpi_free(&d);                                 /* (mbedtls_mpi_free wipes the limbs) */
	mbedtls_mpi_free(&zs);
	mbedtls_ecp_point_free(&Q);
	mbedtls_ecp_point_free(&Rp);
	mbedtls_ecp_group_free(&g);
	explicit_bzero(z, zl);
	free(z);
	free(blob);
	return rc;
}
