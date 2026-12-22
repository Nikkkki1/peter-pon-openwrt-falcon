/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ssh-ed25519 host keys and curve25519 key exchange for libssh2 1.11.1's mbedTLS backend (patches/libssh2-1.11.1-mbedtls-ed25519.patch
 * turns LIBSSH2_ED25519 on there and declares libssh2_ed25519_ctx): the functions libssh2's generic code calls with it on —
 * crypto.h's list, called by hostkey.c (the ssh-ed25519 method) and kex.c (curve25519-sha256 / @libssh.org). mbedTLS 3.6 has no
 * EdDSA and no X25519 of its own, so the arithmetic is dropbear's curve25519.c: TweetNaCl 20140427 (public domain) as dropbear
 * keeps it, with verification that refuses a non-canonical S or point (S < L, y < p), from the dropbear tarball OpenWrt's build
 * pins (SOURCES.txt), built unchanged against port/dropbear/'s two shim headers (SHA-512 is mbedTLS's).
 *   _libssh2_curve25519_new     a fresh X25519 key pair from mbedTLS's CTR-DRBG (the session's allocator, as kex.c frees it)
 *   _libssh2_curve25519_gen_k   the shared secret into K as RFC 8731 says (the 32 bytes as an unsigned big-endian integer); an
 *                               all-zero secret (a low-order point) is refused
 *   _libssh2_ed25519_new_public the server's 32-byte public key · _libssh2_ed25519_verify its 64-byte signature
 *   _libssh2_ed25519_new_private[_frommemory]  an OpenSSH ed25519 private key file (openssh-key-v1, through libssh2's own
 *                               _libssh2_openssh_pem_parse_memory: a passphrase as it handles one) · _libssh2_ed25519_sign
 *   the security-key (sk-ssh-ed25519) variants are refused: no such key is used here
 */
#include "libssh2_priv.h"
#include "curve25519.h"

#if LIBSSH2_ED25519

struct libssh2_mbedtls_ed25519 {
    unsigned char pub[LIBSSH2_ED25519_KEY_LEN];
    unsigned char seed[LIBSSH2_ED25519_KEY_LEN];      /* the private key's seed (OpenSSH's first 32 of its 64 bytes) */
    int has_private;
};

/* the random bytes dropbear's key maker would take (never called here: no key is made, but the file references it) */
void genrandom(unsigned char *buf, unsigned int len);
void genrandom(unsigned char *buf, unsigned int len)
{
    if(_libssh2_random(buf, len))
        memset(buf, 0, len);
}

int
_libssh2_curve25519_new(LIBSSH2_SESSION *session, uint8_t **out_public_key, uint8_t **out_private_key)
{
    static const unsigned char basepoint[32] = { 9 };
    uint8_t *priv = LIBSSH2_ALLOC(session, LIBSSH2_ED25519_KEY_LEN);
    uint8_t *pub = LIBSSH2_ALLOC(session, LIBSSH2_ED25519_KEY_LEN);
    if(!priv || !pub || _libssh2_random(priv, LIBSSH2_ED25519_KEY_LEN)) {
        if(priv) {
            _libssh2_explicit_zero(priv, LIBSSH2_ED25519_KEY_LEN);
            LIBSSH2_FREE(session, priv);
        }
        if(pub)
            LIBSSH2_FREE(session, pub);
        return -1;
    }
    priv[0] &= 248;                                     /* RFC 7748 section 5's clamping (the scalar multiplication clamps too) */
    priv[31] &= 127;
    priv[31] |= 64;
    dropbear_curve25519_scalarmult(pub, priv, basepoint);
    if(out_private_key)
        *out_private_key = priv;
    else {
        _libssh2_explicit_zero(priv, LIBSSH2_ED25519_KEY_LEN);
        LIBSSH2_FREE(session, priv);
    }
    if(out_public_key)
        *out_public_key = pub;
    else
        LIBSSH2_FREE(session, pub);
    return 0;
}

int
_libssh2_curve25519_gen_k(_libssh2_bn **k, uint8_t private_key[LIBSSH2_ED25519_KEY_LEN],
                          uint8_t server_public_key[LIBSSH2_ED25519_KEY_LEN])
{
    unsigned char s[LIBSSH2_ED25519_KEY_LEN];
    unsigned char any = 0;
    int i, rc;
    if(!k || !*k)
        return -1;
    dropbear_curve25519_scalarmult(s, private_key, server_public_key);
    for(i = 0; i < LIBSSH2_ED25519_KEY_LEN; i++)
        any |= s[i];
    rc = any && !mbedtls_mpi_read_binary(*k, s, sizeof s) ? 0 : -1;
    _libssh2_explicit_zero(s, sizeof s);
    return rc;
}

int
_libssh2_ed25519_new_public(libssh2_ed25519_ctx **ed_ctx, LIBSSH2_SESSION *session, const unsigned char *raw_pub_key,
                            const size_t key_len)
{
    libssh2_ed25519_ctx *ctx;
    (void)session;
    if(!ed_ctx || key_len != LIBSSH2_ED25519_KEY_LEN)
        return -1;
    ctx = calloc(1, sizeof *ctx);
    if(!ctx)
        return -1;
    memcpy(ctx->pub, raw_pub_key, LIBSSH2_ED25519_KEY_LEN);
    *ed_ctx = ctx;
    return 0;
}

int
_libssh2_ed25519_verify(libssh2_ed25519_ctx *ctx, const uint8_t *s, size_t s_len, const uint8_t *m, size_t m_len)
{
    if(!ctx || s_len != LIBSSH2_ED25519_SIG_LEN || m_len > 0xffffffffu)
        return -1;
    return dropbear_ed25519_verify(m, (unsigned long)m_len, s, (unsigned long)s_len, ctx->pub) == 0 ? 0 : -1;
}

int
_libssh2_ed25519_sign(libssh2_ed25519_ctx *ctx, LIBSSH2_SESSION *session, uint8_t **out_sig, size_t *out_sig_len,
                      const uint8_t *message, size_t message_len)
{
    unsigned char *sig;
    unsigned long n = 0;
    if(!ctx || !ctx->has_private || message_len > 0xffffffffu)
        return -1;
    sig = LIBSSH2_ALLOC(session, LIBSSH2_ED25519_SIG_LEN);
    if(!sig)
        return -1;
    dropbear_ed25519_sign(message, (unsigned long)message_len, sig, &n, ctx->seed, ctx->pub);
    if(n != LIBSSH2_ED25519_SIG_LEN) {
        LIBSSH2_FREE(session, sig);
        return -1;
    }
    *out_sig = sig;
    *out_sig_len = LIBSSH2_ED25519_SIG_LEN;
    return 0;
}

/* an openssh-key-v1 private key holding one ssh-ed25519 key: string type, string pub (32), string priv (64: seed || pub) */
int
_libssh2_ed25519_new_private_frommemory(libssh2_ed25519_ctx **ed_ctx, LIBSSH2_SESSION *session, const char *filedata,
                                        size_t filedata_len, unsigned const char *passphrase)
{
    struct string_buf *d = NULL;
    unsigned char *name = NULL, *pub = NULL, *priv = NULL;
    size_t name_len = 0, pub_len = 0, priv_len = 0;
    libssh2_ed25519_ctx *ctx = NULL;
    int rc = -1;
    if(_libssh2_openssh_pem_parse_memory(session, passphrase, filedata, filedata_len, &d))
        return _libssh2_error(session, LIBSSH2_ERROR_FILE, "Not an OpenSSH private key (or a wrong passphrase)");
    if(_libssh2_get_string(d, &name, &name_len) || name_len != 11 || memcmp(name, "ssh-ed25519", 11) ||
       _libssh2_get_string(d, &pub, &pub_len) || pub_len != LIBSSH2_ED25519_KEY_LEN ||
       _libssh2_get_string(d, &priv, &priv_len) || priv_len != LIBSSH2_ED25519_PRIVATE_KEY_LEN ||
       memcmp(priv + LIBSSH2_ED25519_KEY_LEN, pub, LIBSSH2_ED25519_KEY_LEN)) {
        _libssh2_error(session, LIBSSH2_ERROR_PROTO, "Private key is not an ED25519 key");
        goto out;
    }
    ctx = calloc(1, sizeof *ctx);
    if(!ctx)
        goto out;
    memcpy(ctx->pub, pub, LIBSSH2_ED25519_KEY_LEN);
    memcpy(ctx->seed, priv, LIBSSH2_ED25519_KEY_LEN);
    ctx->has_private = 1;
    *ed_ctx = ctx;
    rc = 0;
out:
    if(d)
        _libssh2_string_buf_free(session, d);
    return rc;
}

int
_libssh2_ed25519_new_private(libssh2_ed25519_ctx **ed_ctx, LIBSSH2_SESSION *session, const char *filename,
                             const uint8_t *passphrase)
{
    FILE *f = fopen(filename, "rb");
    char *data = NULL;
    long n;
    int rc;
    if(!f)
        return _libssh2_error(session, LIBSSH2_ERROR_FILE, "Unable to open the private key file");
    if(fseek(f, 0, SEEK_END) || (n = ftell(f)) <= 0 || n > 1 << 20 || fseek(f, 0, SEEK_SET) ||
       !(data = malloc((size_t)n)) || fread(data, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(data);
        return _libssh2_error(session, LIBSSH2_ERROR_FILE, "Unable to read the private key file");
    }
    fclose(f);
    rc = _libssh2_ed25519_new_private_frommemory(ed_ctx, session, data, (size_t)n, passphrase);
    _libssh2_explicit_zero(data, (size_t)n);
    free(data);
    return rc;
}

int
_libssh2_ed25519_new_private_sk(libssh2_ed25519_ctx **ed_ctx, unsigned char *flags, const char **application,
                                const unsigned char **key_handle, size_t *handle_len, LIBSSH2_SESSION *session,
                                const char *filename, const uint8_t *passphrase)
{
    (void)ed_ctx; (void)flags; (void)application; (void)key_handle; (void)handle_len; (void)filename; (void)passphrase;
    return _libssh2_error(session, LIBSSH2_ERROR_FILE, "Security-key (sk) ED25519 keys are not supported");
}

int
_libssh2_ed25519_new_private_frommemory_sk(libssh2_ed25519_ctx **ed_ctx, unsigned char *flags, const char **application,
                                           const unsigned char **key_handle, size_t *handle_len, LIBSSH2_SESSION *session,
                                           const char *filedata, size_t filedata_len, unsigned const char *passphrase)
{
    (void)ed_ctx; (void)flags; (void)application; (void)key_handle; (void)handle_len; (void)filedata; (void)filedata_len;
    (void)passphrase;
    return _libssh2_error(session, LIBSSH2_ERROR_FILE, "Security-key (sk) ED25519 keys are not supported");
}

void
_libssh2_ed25519_free(libssh2_ed25519_ctx *ctx)
{
    if(ctx) {
        _libssh2_explicit_zero(ctx, sizeof *ctx);
        free(ctx);
    }
}

#endif /* LIBSSH2_ED25519 */
