/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_SHA512CRYPT_H
#define LIB_SHA512CRYPT_H

/* crypt()'s own output buffer size (musl src/crypt/crypt.c): the longest "$6$rounds=N$<16>$<86>" fits */
#define SHA512CRYPT_OUT 128u

/* key: a C string (refused when longer than 256 bytes); setting: "$6$[rounds=N$]salt[$]"; output: SHA512CRYPT_OUT bytes.
 * Returns output holding the hash, or the constant "*" when the key or the setting is refused or the routine's built-in self-test
 * fails — never NULL; a caller tests for the "$6$" prefix. */
char *crypt_sha512(const char *key, const char *setting, char *output);

#endif
