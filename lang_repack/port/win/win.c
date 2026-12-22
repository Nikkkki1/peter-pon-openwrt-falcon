// SPDX-License-Identifier: GPL-2.0-only
/*
 * lang_repack's Windows implementations of the POSIX calls declared in compat.h (compiled for the Windows target only).
 * Every descriptor this program and liberofs open is a regular file in BINARY mode; there are no symlinks, devices or
 * owners on the host side (the tree only exists inside the tar stream and the EROFS images).
 */
#ifdef _WIN32
#include "compat.h"
#include <windows.h>
#include <sys/stat.h>

/* compat.h renamed these; the CRT's own are needed here */
#undef stat
#undef fstat
#undef lstat
#undef st_atime
#undef st_mtime
#undef st_ctime

static HANDLE fd_handle(int fd)
{
	intptr_t h = _get_osfhandle(fd);
	return h == -1 ? INVALID_HANDLE_VALUE : (HANDLE)h;
}

/* positioned I/O that leaves the descriptor's own position where it was (POSIX pread/pwrite) */
static ssize_t positioned(int fd, void *buf, size_t count, off_t off, int write)
{
	HANDLE h = fd_handle(fd);
	LARGE_INTEGER zero = { 0 }, cur;
	OVERLAPPED ov;
	DWORD done = 0, want;
	BOOL ok;

	if (h == INVALID_HANDLE_VALUE) {
		errno = EBADF;
		return -1;
	}
	if (off < 0) {
		errno = EINVAL;
		return -1;
	}
	if (!SetFilePointerEx(h, zero, &cur, FILE_CURRENT)) {
		errno = EIO;
		return -1;
	}
	want = count > 0x40000000u ? 0x40000000u : (DWORD)count;
	memset(&ov, 0, sizeof(ov));
	ov.Offset = (DWORD)((uint64_t)off & 0xffffffffu);
	ov.OffsetHigh = (DWORD)((uint64_t)off >> 32);
	ok = write ? WriteFile(h, buf, want, &done, &ov) : ReadFile(h, buf, want, &done, &ov);
	{
		DWORD le = ok ? 0 : GetLastError();
		SetFilePointerEx(h, cur, NULL, FILE_BEGIN);
		if (!ok) {
			if (!write && le == ERROR_HANDLE_EOF)
				return 0;
			if (getenv("LR_WINDEBUG"))
				fprintf(stderr, "lr-win: %s fd %d off %lld len %lu: Win32 error %lu\n", write ? "WriteFile" : "ReadFile",
					fd, (long long)off, (unsigned long)want, (unsigned long)le);
			errno = EIO;
			return -1;
		}
	}
	return (ssize_t)done;
}

ssize_t pread(int fd, void *buf, size_t count, off_t off)
{
	return positioned(fd, buf, count, off, 0);
}

ssize_t pwrite(int fd, const void *buf, size_t count, off_t off)
{
	return positioned(fd, (void *)buf, count, off, 1);
}

static int g_umask = 022;   /* POSIX's usual default; erofs_rd.c sets 022 for the mkfs child */

int lr_umask(int mask)
{
	int old = g_umask;

	g_umask = mask & 0777;
	return old;
}

int lr_ftruncate(int fd, int64_t length)
{
	HANDLE h = fd_handle(fd);
	LARGE_INTEGER size, cur, pos, zero = { 0 };
	DWORD br, le;

	if (h == INVALID_HANDLE_VALUE) {
		errno = EBADF;
		return -1;
	}
	if (length < 0) {
		errno = EINVAL;
		return -1;
	}
	if (!GetFileSizeEx(h, &size) || !SetFilePointerEx(h, zero, &cur, FILE_CURRENT)) {
		errno = EIO;
		return -1;
	}
	if (getenv("LR_WINDEBUG"))
		fprintf(stderr, "lr-win: ftruncate fd %d from %lld to %lld\n", fd, (long long)size.QuadPart, (long long)length);
	/* growing: mark the file sparse first, so the new range takes no disk space (a volume without sparse files — FAT —
	 * refuses the request, and the extension then costs real space as before) */
	if (length > size.QuadPart)
		DeviceIoControl(h, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &br, NULL);
	pos.QuadPart = length;
	if (!SetFilePointerEx(h, pos, NULL, FILE_BEGIN) || !SetEndOfFile(h)) {
		le = GetLastError();
		SetFilePointerEx(h, cur, NULL, FILE_BEGIN);
		if (getenv("LR_WINDEBUG"))
			fprintf(stderr, "lr-win: ftruncate fd %d to %lld: Win32 error %lu\n", fd, (long long)length, (unsigned long)le);
		errno = (le == ERROR_DISK_FULL || le == ERROR_HANDLE_DISK_FULL) ? ENOSPC : EIO;
		return -1;
	}
	SetFilePointerEx(h, cur, NULL, FILE_BEGIN);
	return 0;
}

int fsync(int fd)
{
	return _commit(fd);
}

int mkstemp(char *tmpl)
{
	size_t n = strlen(tmpl);
	unsigned int tries;

	if (n < 6 || strcmp(tmpl + n - 6, "XXXXXX")) {
		errno = EINVAL;
		return -1;
	}
	for (tries = 0; tries < 1000; tries++) {
		static const char cs[] = "abcdefghijklmnopqrstuvwxyz0123456789";
		unsigned int v = (unsigned int)GetTickCount() ^ (unsigned int)GetCurrentProcessId() ^ (tries * 2654435761u);
		int i, fd;

		for (i = 0; i < 6; i++) {
			v = v * 1103515245u + 12345u;
			tmpl[n - 6 + i] = cs[(v >> 16) % (sizeof(cs) - 1)];
		}
		/* deleted when closed: liberofs unlink()s it while open, which Windows refuses */
		fd = _open(tmpl, _O_RDWR | _O_CREAT | _O_EXCL | _O_BINARY | _O_TEMPORARY, _S_IREAD | _S_IWRITE);
		if (fd >= 0 || errno != EEXIST)
			return fd;
	}
	errno = EEXIST;
	return -1;
}

/* Windows has no permission bits: fchmod remembers the mode of the FILE (its volume serial + file index, so a descriptor
 * number reused for another file never inherits it) and lr_fstat reports it. liberofs builds the packed (fragments)
 * inode from fstat() of its temporary file after fchmod(fd, 0666 & ~umask), so that inode's mode is the same as on Linux
 * (0644 under the umask 022 the mkfs child sets). */
#define FILE_MODES 64
static struct { DWORD vol, hi, lo; unsigned int mode; } file_mode[FILE_MODES];
static int file_modes;

static int file_id(int fd, DWORD *vol, DWORD *hi, DWORD *lo)
{
	BY_HANDLE_FILE_INFORMATION fi;
	HANDLE h = fd_handle(fd);

	if (h == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(h, &fi))
		return -1;
	*vol = fi.dwVolumeSerialNumber;
	*hi = fi.nFileIndexHigh;
	*lo = fi.nFileIndexLow;
	return 0;
}

int fchmod(int fd, mode_t mode)
{
	DWORD v, h, l;
	int i;

	if (file_id(fd, &v, &h, &l))
		return 0;
	for (i = 0; i < file_modes; i++)
		if (file_mode[i].vol == v && file_mode[i].hi == h && file_mode[i].lo == l)
			break;
	if (i == file_modes) {
		if (file_modes == FILE_MODES)
			return 0;
		file_modes++;
	}
	file_mode[i].vol = v;
	file_mode[i].hi = h;
	file_mode[i].lo = l;
	file_mode[i].mode = (unsigned int)mode & 07777;
	return 0;
}

char *realpath(const char *path, char *resolved)
{
	char *r = _fullpath(resolved, path, resolved ? MAX_PATH : 0);

	if (!r)
		errno = ENOENT;
	return r;
}

ssize_t readlink(const char *path, char *buf, size_t len)
{
	(void)path;
	(void)buf;
	(void)len;
	errno = EINVAL;
	return -1;
}

int symlink(const char *target, const char *path)
{
	(void)target;
	(void)path;
	errno = ENOSYS;
	return -1;
}

static void fill(struct lr_stat *st, const struct _stat64 *s)
{
	memset(st, 0, sizeof(*st));
	st->st_dev = (uint64_t)s->st_dev;
	st->st_ino = (uint64_t)s->st_ino;
	st->st_mode = (unsigned int)s->st_mode;
	st->st_nlink = (unsigned int)s->st_nlink;
	st->st_size = (int64_t)s->st_size;
	/* what Linux reports for a regular file on ext4 / tmpfs; liberofs uses it only to align its temporary buffers */
	st->st_blksize = 4096;
	st->st_blocks = (st->st_size + 511) / 512;
	st->st_atim.tv_sec = s->st_atime;
	st->st_mtim.tv_sec = s->st_mtime;
	st->st_ctim.tv_sec = s->st_ctime;
}

int lr_stat(const char *path, struct lr_stat *st)
{
	struct _stat64 s;

	if (_stat64(path, &s))
		return -1;
	fill(st, &s);
	return 0;
}

int lr_fstat(int fd, struct lr_stat *st)
{
	struct _stat64 s;

	if (_fstat64(fd, &s))
		return -1;
	fill(st, &s);
	{
		DWORD v, h, l;
		int i;

		if (!file_id(fd, &v, &h, &l))
			for (i = 0; i < file_modes; i++)
				if (file_mode[i].vol == v && file_mode[i].hi == h && file_mode[i].lo == l)
					st->st_mode = (st->st_mode & ~07777u) | file_mode[i].mode;
	}
	if (getenv("LR_WINDEBUG"))
		fprintf(stderr, "lr-win: fstat fd %d mode %o size %lld\n", fd, st->st_mode, (long long)st->st_size);
	return 0;
}

/* a read-only snapshot of a file region: the only mmap liberofs does here (fragments.c) */
void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off)
{
	char *p;
	size_t got = 0;

	(void)addr;
	(void)flags;
	if (prot != PROT_READ || !len)
		return MAP_FAILED;
	p = malloc(len);
	if (!p)
		return MAP_FAILED;
	while (got < len) {
		ssize_t r = pread(fd, p + got, len - got, off + (off_t)got);

		if (r <= 0) {
			free(p);
			return MAP_FAILED;
		}
		got += (size_t)r;
	}
	return p;
}

int munmap(void *addr, size_t len)
{
	(void)len;
	free(addr);
	return 0;
}

/* POSIX getline (the build's order-hints patch reads its list with it; the CRT has none): the line with its '\n', grown */
ssize_t getline(char **lineptr, size_t *n, FILE *f)
{
	size_t len = 0;
	int c;

	if (!lineptr || !n || !f) {
		errno = EINVAL;
		return -1;
	}
	if (!*lineptr || !*n) {
		*n = 128;
		*lineptr = realloc(*lineptr, *n);
		if (!*lineptr) {
			errno = ENOMEM;
			return -1;
		}
	}
	while ((c = fgetc(f)) != EOF) {
		if (len + 2 > *n) {
			size_t nn = *n * 2;
			char *p = realloc(*lineptr, nn);

			if (!p) {
				errno = ENOMEM;
				return -1;
			}
			*lineptr = p;
			*n = nn;
		}
		(*lineptr)[len++] = (char)c;
		if (c == '\n')
			break;
	}
	(*lineptr)[len] = 0;
	return len ? (ssize_t)len : -1;
}
#endif
