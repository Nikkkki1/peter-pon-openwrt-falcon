/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the configuration libssh2 1.11.1 reads (its build tools would generate it; here one hand-written file for the
 * four targets, the names of its own src/libssh2_config_cmake.h.in). The crypto backend is mbedTLS (-DLIBSSH2_MBEDTLS on the
 * command line); compression by zlib (LIBSSH2_HAVE_ZLIB, also on the command line).
 */
#ifndef PONF_LIBSSH2_CONFIG_H
#define PONF_LIBSSH2_CONFIG_H

#define HAVE_INTTYPES_H
#define HAVE_SNPRINTF
#define HAVE_STRTOLL
#define HAVE_GETTIMEOFDAY
#define HAVE_SYS_TIME_H
#define HAVE_UNISTD_H

#ifdef _WIN32
/* winsock: select(); libssh2 sets a socket non-blocking with ioctlsocket(FIONBIO) on _WIN32 by itself */
#define HAVE_SELECT
#else
#define HAVE_SYS_SELECT_H
#define HAVE_SYS_UIO_H
#define HAVE_SYS_SOCKET_H
#define HAVE_SYS_IOCTL_H
#define HAVE_SYS_UN_H
#define HAVE_POLL
#define HAVE_SELECT
#define HAVE_O_NONBLOCK
#ifdef __APPLE__
#define HAVE_MEMSET_S
#else
#define HAVE_EXPLICIT_BZERO
#endif
#endif

#endif
