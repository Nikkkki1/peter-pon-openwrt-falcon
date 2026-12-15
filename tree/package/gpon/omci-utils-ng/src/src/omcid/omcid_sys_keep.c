/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_sys_keep.c — the files of OUR omcid's KEPT logs: the first provisioning, the latest re-provisioning
 * and the distinct refused requests, beside omci.log in /var/run/omci-ng (the machine and the rules: src/common/omci_keep.h).
 * SYS tier, like its caller omcid_sys_log.c (omio_record hands it every record it wrote).
 *
 * · at the first record of this omcid: each kept log omcid finds (a valid format-3 log of its kind and size) is mapped and
 * continued — a pin still open when the previous omcid of this boot ended stays open (its quiet rule then judges the gap);
 * · a new one (a pin at its MIB reset, the refused log at its first refusal) is a temp file, sized, its header written, renamed
 * into place — a reader never sees a half-made header; the previous latest pin is replaced so, and let go;
 * · nothing is ever truncated or rewritten in place (omci_log.h's rule): `rm` is safe; omcid then keeps writing into the
 * removed file until it makes the next one (a pin: the next MIB reset; the refused log: until omcid's next start).
 * Cost: what omci_keep.h says (a pin open: one record copy per message; a refusal: a walk of the refused log); three mappings
 * (128 + 128 + 64 KiB of address space, the pages written only). */
#include "omcid.h"
#include "../common/omci_keep.h"
#include "omcid_keep.h"
#include "slog/slog.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/mman.h>

static struct okeep g_keep;
static bool g_attached;

static void *map_rw(int fd, u32 bytes)
{
	void *p = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	return p == MAP_FAILED ? NULL : p;
}

/* a kept log of `which` at its path: mapped when it is a valid one of its kind and size, else NULL (a new one replaces it) */
static void *open_kept(u32 which)
{
	struct stat st;
	void *p = NULL;
	u32 bytes = okeep_bytes(which);
	int fd = open(okeep_path(which), O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0);
	if (fd < 0)
		return NULL;
	if (fstat(fd, &st) == 0 && st.st_size == (s64)bytes) {
		p = map_rw(fd, bytes);
		if (p && (olog_check(p, bytes) != 0 || ((const struct olog_hdr *)p)->kind != which + 1u ||
			  ((const struct olog_hdr *)p)->bytes != bytes || ((const struct olog_hdr *)p)->tpos != 0u)) {
			munmap(p, bytes);
			p = NULL;
		}
	}
	close(fd);
	return p;
}

/* okeep.fresh: a new kept log for `which` (temp + size + header + rename), the old mapping let go */
static void *fresh(void *u, u32 which, u32 now_s)
{
	char tmp[96];
	u32 bytes = okeep_bytes(which);
	void *p;
	int fd;
	(void)u;
	(void)mkdir(OKEEP_DIR, 0755);
	snprintf(tmp, sizeof tmp, "%s.tmp", okeep_path(which));
	(void)unlink(tmp);
	fd = open(tmp, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
	if (fd < 0)
		return NULL;
	if (ftruncate(fd, (s64)bytes) != 0 || !(p = map_rw(fd, bytes))) {
		close(fd);
		(void)unlink(tmp);
		return NULL;
	}
	close(fd);
	olog_init_fresh(p, bytes, now_s, which + 1u);                /* (the file is all zero: only the header is written) */
	__atomic_thread_fence(__ATOMIC_RELEASE);
	if (rename(tmp, okeep_path(which)) != 0) {
		munmap(p, bytes);
		(void)unlink(tmp);
		return NULL;
	}
	if (g_keep.map[which])
		munmap(g_keep.map[which], bytes);
	if (which != OKEEP_REFUSED)
		slog(LOG_DAEMON | LOG_INFO, "[omcid] The OLT's MIB reset began %s; it is kept in %s",
			  which == OKEEP_FIRST ? "the first provisioning since the boot" : "a new provisioning", okeep_path(which));
	return p;
}

void omcid_keep_record(const void *main, u32 seq, u32 dir, u32 flags, u32 origin, u32 sec, u32 ms, const u8 *m, u32 len)
{
	if (!g_attached) {
		for (u32 i = 0; i < OKEEP_N; i++)
			g_keep.map[i] = open_kept(i);
		g_keep.fresh = fresh;
		okeep_attach(&g_keep);
		g_attached = true;
	}
	okeep_record(&g_keep, main, seq, dir, flags, origin, sec, ms, m, len);
}
