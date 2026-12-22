/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * lang_repack's Windows port of the POSIX surface erofs-utils 1.9.4's liberofs + mkfs main use (force-included into
 * every Windows compile; the stub headers beside it — sys/uio.h, sys/mman.h, regex.h, ... — only include this file).
 *
 * Scope: what `mkfs.erofs --tar=f` and the EROFS reader reach in this program, nothing more. Everything else answers
 * ENOSYS (regex: the -x/--exclude and compress-hints options, which the program never passes; ioctl: block devices;
 * mmap: absent, liberofs has read() fallbacks). Files are opened in BINARY mode program-wide (_fmode in main.c).
 * pread/pwrite keep the descriptor's own position, as POSIX does (mkfs reads the tar with read() on one descriptor and
 * writes the image with pwrite on another; a shared position would still be correct, but the semantics are kept).
 */
#ifndef LANG_REPACK_WIN_COMPAT_H
#define LANG_REPACK_WIN_COMPAT_H
#ifdef _WIN32

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- sys/uio.h ---- */
struct iovec {
	void *iov_base;
	size_t iov_len;
};

/* ---- file I/O at an offset, sync, temp files, paths (win.c) ---- */
/* ftruncate that extends a file SPARSE, as Linux does (win.c): liberofs' tar mode parks its data buffer at 1 TiB of a 2 TiB
 * image file (lib/diskbuf.c); the runtime's own ftruncate writes the zeros — on the first Windows run it filled the disk */
int lr_ftruncate(int fd, int64_t length);
/* umask that keeps the whole POSIX mask (win.c): the runtime's _umask keeps only its write bit and drops 022, so liberofs'
 * temporary files reported 0666 and the packed inode's mode byte differed from Linux (the self-check refused, rc 6) */
int lr_umask(int mask);
#define umask lr_umask
#define ftruncate lr_ftruncate
#define ftruncate64 lr_ftruncate
ssize_t pread(int fd, void *buf, size_t count, off_t off);
ssize_t pwrite(int fd, const void *buf, size_t count, off_t off);
#define pread64 pread
#define pwrite64 pwrite
int fsync(int fd);
int mkstemp(char *tmpl);
int fchmod(int fd, mode_t mode);
char *realpath(const char *path, char *resolved);
ssize_t readlink(const char *path, char *buf, size_t len);
int symlink(const char *target, const char *path);
static inline int getpagesize(void) { return 4096; }
ssize_t getline(char **lineptr, size_t *n, FILE *f);	/* the build's --order-hints patch reads its list with it */

/* ---- struct stat with the POSIX members liberofs reads (win.c fills it from _stat64) ---- */
struct lr_timespec_compat { int64_t tv_sec; long tv_nsec; };
struct lr_stat {
	uint64_t st_dev, st_ino;
	unsigned int st_mode, st_nlink, st_uid, st_gid;
	uint64_t st_rdev;
	int64_t st_size;
	int64_t st_blksize, st_blocks;
	struct timespec st_atim, st_mtim, st_ctim;
};
#define st_atime st_atim.tv_sec
#define st_mtime st_mtim.tv_sec
#define st_ctime st_ctim.tv_sec
int lr_stat(const char *path, struct lr_stat *st);
int lr_fstat(int fd, struct lr_stat *st);
#define stat lr_stat
#define fstat lr_fstat
#define lstat lr_stat

/* ---- mmap: liberofs maps a region of a file read-only (fragments.c); win.c reads it into memory instead ---- */
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_PRIVATE 2
#define MAP_FAILED ((void *)-1)
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off);
int munmap(void *addr, size_t len);

/* ---- dirent d_type constants (inode.c tables) ---- */
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12

typedef unsigned int uint;

/* ---- ids, devices, links: a Windows host has none of these; the tar stream carries them ---- */
#ifndef S_IFLNK
#define S_IFLNK 0120000
#endif
#ifndef S_IFSOCK
#define S_IFSOCK 0140000
#endif
#ifndef S_IFBLK
#define S_IFBLK 0060000
#endif
#ifndef S_ISLNK
#define S_ISLNK(m) (((m) & S_IFMT) == S_IFLNK)
#endif
#ifndef S_ISSOCK
#define S_ISSOCK(m) (((m) & S_IFMT) == S_IFSOCK)
#endif
#ifndef S_ISBLK
#define S_ISBLK(m) (((m) & S_IFMT) == S_IFBLK)
#endif
#ifndef S_ISUID
#define S_ISUID 04000
#define S_ISGID 02000
#define S_ISVTX 01000
#endif
#ifndef S_IRWXU
#define S_IRWXU 0700
#define S_IRWXG 0070
#define S_IRWXO 0007
#endif
#define major(d) ((unsigned int)(((d) >> 8) & 0xfff))
#define minor(d) ((unsigned int)(((d) & 0xff) | (((d) >> 12) & 0xfff00)))
#define makedev(ma, mi) ((((ma) & 0xfff) << 8) | ((mi) & 0xff) | (((mi) & 0xfff00) << 12))
typedef unsigned int uid_t;
typedef unsigned int gid_t;
static inline uid_t getuid(void) { return 0; }
static inline gid_t getgid(void) { return 0; }
static inline uid_t geteuid(void) { return 0; }

/* ---- regex.h: never used (no -x / --exclude-regex / compress hints passed) ---- */
typedef struct { int unused; } regex_t;
typedef struct { int rm_so, rm_eo; } regmatch_t;
#define REG_EXTENDED 1
#define REG_NOSUB 4
#define REG_NOMATCH 1
static inline int regcomp(regex_t *r, const char *p, int f) { (void)r; (void)p; (void)f; return ENOSYS; }
static inline int regexec(const regex_t *r, const char *s, size_t n, regmatch_t *m, int f)
{ (void)r; (void)s; (void)n; (void)m; (void)f; return REG_NOMATCH; }
static inline void regfree(regex_t *r) { (void)r; }
static inline size_t regerror(int e, const regex_t *r, char *b, size_t n)
{ (void)e; (void)r; if (n) b[0] = 0; return 0; }

/* ---- ioctl: no block devices ---- */
static inline int lr_ioctl(int fd, unsigned long req, void *arg) { (void)fd; (void)req; (void)arg; errno = ENOTTY; return -1; }
#define ioctl(fd, req, arg) lr_ioctl((fd), (unsigned long)(req), (void *)(arg))

/* ---- misc ---- */
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_NOATIME
#define O_NOATIME 0
#endif

#ifdef __cplusplus
}
#endif
#endif /* _WIN32 */
#endif
