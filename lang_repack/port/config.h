/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * config.h for erofs-utils 1.9.4's liberofs + mkfs, as lang_repack builds them (both targets: x86_64 Linux musl, x86_64
 * Windows mingw-w64, one `zig cc`). Written by hand instead of running erofs-utils' configure: the feature set is the
 * SMALLEST that runs `mkfs.erofs --tar=f` with LZMA and reads an image back, so no zlib / zstd / lz4 / libdeflate /
 * selinux / curl / openssl / uuid / threads in liberofs.
 *
 * What makes the output equal to the OpenWrt build's host mkfs.erofs (which has EROFS_MT_ENABLED, zlib and zstd):
 *  - EROFS_MAX_BLOCK_SIZE 16384 = OpenWrt's tools/erofs-utils MAX_BLOCK_SIZE; the block size itself is passed (-b4096);
 *  - no EROFS_MT_ENABLED: with -Ededupe, 1.9.4's mkfs runs single-threaded anyway ("multi-threaded dedupe is NOT
 *    implemented"), and the program's own self-check (a rebuild of the release rootfs, byte for byte) proves it per run.
 */
#ifndef LANG_REPACK_EROFS_CONFIG_H
#define LANG_REPACK_EROFS_CONFIG_H

#define PACKAGE "erofs-utils"
#define PACKAGE_NAME "erofs-utils"
#define PACKAGE_VERSION "1.9.4"
#define PACKAGE_STRING "erofs-utils 1.9.4"
#define PACKAGE_TARNAME "erofs-utils"
#define PACKAGE_BUGREPORT "linux-erofs@lists.ozlabs.org"
#define PACKAGE_URL ""
#define VERSION "1.9.4"

#define EROFS_MAX_BLOCK_SIZE 16384

#define HAVE_LIBLZMA 1
#define HAVE_LZMA_H 1

#define HAVE_STDINT_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_LIMITS_H 1
#define HAVE_UNISTD_H 1
#define HAVE_FCNTL_H 1
#define HAVE_GETOPT_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_TIME_H 1
#define HAVE_DIRENT_H 1
#define HAVE_STRDUP 1
#define HAVE_STRERROR 1
#define HAVE_STRRCHR 1
#define HAVE_STRTOULL 1
#define HAVE_MEMSET 1
#define HAVE_STRUCT_STAT_ST_ATIM 1

#ifdef __linux__
#define HAVE_PREAD64 1
#define HAVE_PWRITE64 1
#define HAVE_FALLOCATE 1
#define HAVE_SYS_SYSMACROS_H 1
#define HAVE_SYSCONF 1
#define HAVE_MEMRCHR 1
#define HAVE_STRUCT_STAT_ST_RDEV 1
#define HAVE_LINUX_TYPES_H 1
#define HAVE_SYS_IOCTL_H 1
#endif

#endif
