/* SPDX-License-Identifier: GPL-2.0-only */
/* dropbear's random source, as port/libssh2_ed25519.c gives it (mbedTLS's CTR-DRBG, libssh2's) */
#ifndef PONF_DROPBEAR_DBRANDOM_H
#define PONF_DROPBEAR_DBRANDOM_H
void genrandom(unsigned char *buf, unsigned int len);
#endif
