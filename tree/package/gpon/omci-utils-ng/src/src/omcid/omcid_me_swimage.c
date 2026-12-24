/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_swimage.h"
#include "omcid_equip.h"
#include "omcid_oltreq.h"
#include "omcid_fwver.h"
#include "omcid_swstream.h"
#include "omcid_fwfmt.h"
#include "omcid_config.h"   /* the configured software version */
#include "omcid_persona.h"  /* a template device's presented images */
#include "str/str.h"
#include "sha256/sha256.h"
#include "io/io.h"
#include "proc/proc.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

/* ⛔ No write, exec or ioctl primitive may appear below this line (the safety property in the header above): */
#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat write pwrite fwrite unlink rename truncate ftruncate ioctl
#pragma GCC poison io_write_all io_write_str io_pwrite_all io_replace_file
#pragma GCC poison mkdir mkfifo rmdir fchmod chmod fsync sync
#pragma GCC poison proc_spawn kill mmap socket io_read_file
#pragma GCC poison omci_api_issue omci_api_issue_optic omci_api_issue_fd dev_issue dev_issue_optic dev_ctl env_set reboot

/* ================================================================================ hooks, mode, boot snapshot */
static struct omcid_swimage_hooks g_hooks;
static u32 g_mode = OMCID_SWDL_PRETEND;
static s32 g_tm = -1;                /* the driver's download test mode as we last set it: -1 unknown, 0 off, 1 on */

void omcid_swimage_hooks_set(const struct omcid_swimage_hooks *h)
{
	if (h)
		g_hooks = *h;
	else
		memset(&g_hooks, 0, sizeof g_hooks);
}

void omcid_swimage_mode_set(u32 mode) { g_mode = mode == OMCID_SWDL_REFUSE ? OMCID_SWDL_REFUSE : OMCID_SWDL_PRETEND; }
u32  omcid_swimage_mode(void) { return g_mode; }
static bool pretend(void) { return g_mode == OMCID_SWDL_PRETEND; }

void omcid_swimage_test_mode_note(bool on, int rc)
{
	g_tm = rc == 0 ? (on ? 1 : 0) : -1;
}

static struct swim_boot {
	bool taken;
	int  status;                                   /* 0, or < 0 when /proc/mtd could not be read */
	u8   version[2][OMCID_SWIMAGE_VERSION_LEN];    /* the values ME 7 serves (the pretence laid over the real ones) */
	u8   committed[2], active[2], valid[2];
	u8   rversion[2][OMCID_SWIMAGE_VERSION_LEN];   /* the REAL ones (env + /proc/mtd) */
	u8   rcommitted[2], ractive[2], rvalid[2];
} g_boot;

static struct omcid_swdl_pretend g_pr;   /* the pretence in force (PRETEND mode) */
static u32 g_olt;                        /* bit i: instance i's RAM data holds an OLT-pushed version */
static struct { u8 sha[32]; u32 size; bool unread; } g_img[2];   /* the stored download per instance (the pretence's information);
                                          * unread: stored without a version (none could be read, the owner states none) */
/* the image the OLT activated although its version could not be read (the record's `unread`): the module went on reporting the
 * version it had, so an OLT that wants the new one sends the same file again and restarts the module, for ever. The first push
 * is answered as the original ONT answers it; the SAME file again is not stored (end_pretend_ok) and the OLT leaves it there. */
static bool g_unread_set;
static u8 g_unread[32];

static int env_read(const char *name, char *buf, u32 cap)
{
	const struct omcid_equip_hooks *h = omcid_equip_hooks_get();
	int r;
	memset(buf, 0, cap);
	if (!h->env_get)
		return OMCID_ENV_ABSENT;
	r = h->env_get(h->user, name, buf, cap);
	buf[cap - 1] = 0;
	if (r != 0)
		return r;
	return buf[0] ? 0 : OMCID_ENV_ABSENT;
}

static u8 boot_valid(u32 img)
{
	char v[65];
	if (env_read(img ? "image1_is_valid" : "image0_is_valid", v, sizeof v) != 0)
		return 0;
	return v[0] == '1';
}

static u8 boot_committed(u32 img)
{
	char v[65];
	if (env_read("committed_image", v, sizeof v) != 0)
		return 0;
	return (v[0] == '0' && img == 0) || (v[0] == '1' && img == 1);
}

static void boot_version(u32 img, u8 valid, u8 out[OMCID_SWIMAGE_VERSION_LEN])
{
	char v[65];
	memset(out, 0, OMCID_SWIMAGE_VERSION_LEN);
	if (!valid || env_read(img ? "image1_version" : "image0_version", v, sizeof v) != 0) {
		memcpy(out, OMCID_SWIMAGE_DEFAULT_VERSION, OMCID_SWIMAGE_VERSION_LEN);
		return;
	}
	for (u32 i = 0; i < OMCID_SWIMAGE_VERSION_LEN && v[i]; i++)
		out[i] = (u8)v[i];
}

u32 omcid_swimage_running_from_mtd(const char *text)
{
	const char *p = text ? strchr(text, '\n') : NULL;
	while (p && *p) {
		const char *q, *e;
		char name[17];
		u32 n = 0;
		p++;                                              /* the start of an entry line */
		q = strchr(p, ':');
		if (!q)
			break;
		q = strchr(q, '"');
		if (!q)
			break;
		q++;
		e = q;
		while (*e && *e != '"' && n < 16)
			name[n++] = *e++;
		name[n] = 0;
		if (str_eq(name, "image0"))
			return 1;
		if (str_eq(name, "image1"))
			return 0;
		p = strchr(e, '\n');
	}
	return 0;
}

static void presented_basis(struct omcid_swdl_pretend *b)
{
	const struct omcid_ident *id = omcid_ident_get();
	b->basis_active = g_boot.active[1];
	b->basis_committed = g_boot.committed[1];
	for (u32 i = 0; i < 2; i++) {
		b->basis_valid[i] = g_boot.valid[i];
		memcpy(b->basis_ver[i], id && id->sw_set[i] ? id->sw[i] : g_boot.version[i], OMCID_SWIMAGE_VERSION_LEN);
	}
}
static struct omcid_swdl_pretend g_basis;   /* presented_basis() of the snapshot in force (taken at each boot / reboot read) */

static bool keeps_commit(void) { return omcid_persona_quirk(OMCID_PQ_ACTIVATE_KEEPS_COMMIT); }

/* the kernel's boot id now (the boot_id hook): false = not known */
static bool boot_now(u8 out[16])
{
	return g_hooks.boot_id && g_hooks.boot_id(g_hooks.user, out) == 0;
}

/* PRETEND: lay a persisted pretence over the presented snapshot — unless the picture it was made on moved under it */
static void pretend_overlay(void)
{
	struct omcid_swdl_pretend p;
	bool same, spent = false, bare;
	if (!g_hooks.pretend_load || g_hooks.pretend_load(g_hooks.user, &p) != 0 || !p.valid)
		return;
	if (!pretend()) {
		omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: an OLT-image pretence is stored, but "
				 "gpon.onu.olt_fw_download is refuse: ME 7 reports the images without it");
		return;
	}
	same = p.basis_active == g_basis.basis_active && p.basis_committed == g_basis.basis_committed &&
	       p.basis_valid[0] == g_basis.basis_valid[0] && p.basis_valid[1] == g_basis.basis_valid[1] &&
	       memcmp(p.basis_ver[0], g_basis.basis_ver[0], OMCID_SWIMAGE_VERSION_LEN) == 0 &&
	       memcmp(p.basis_ver[1], g_basis.basis_ver[1], OMCID_SWIMAGE_VERSION_LEN) == 0;
	if (!same) {
		/* the picture it was made on changed since the OLT's activate (the identity's versions, the identity itself, or — with
		 * no identity version — the unit's own slots): the pretence would now hide that change */
		omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: the OLT-image pretence is dropped — the images it was "
				 "made on changed since (the identity's software versions, or the module's own firmware slots)");
		if (g_hooks.pretend_save)
			(void)g_hooks.pretend_save(g_hooks.user, NULL);
		return;
	}
	if (p.active != p.committed) {
		u8 now[16];
		if (boot_now(now) && (!p.boot_set || memcmp(now, p.boot, sizeof now) != 0)) {
			omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: the module restarted since the OLT activated image %u "
					 "without committing it — image %u, the committed one, runs again (as the ONT boots it)", p.active,
					 p.committed);
			p.active = p.committed;
			p.boot_set = false;
			memset(p.boot, 0, sizeof p.boot);
			spent = true;
		}
	}
	/* nothing of the OLT's left to present (no image of its own, the slots the picture's own): the record goes, or stays only for
	 * the image whose version could not be read */
	bare = !p.over && (p.active == 1u) == (g_basis.basis_active != 0) && (p.committed == 1u) == (g_basis.basis_committed != 0);
	g_unread_set = p.unread_set;
	memcpy(g_unread, p.unread, sizeof g_unread);
	if (spent && g_hooks.pretend_save)
		(void)g_hooks.pretend_save(g_hooks.user, bare && !p.unread_set ? NULL : &p);
	if (bare && (spent || p.unread_set))
		return;
	g_pr = p;
	for (u32 img = 0; img < 2; img++) {
		g_boot.active[img] = p.active == img;
		g_boot.committed[img] = p.committed == img;
		if (p.over & (1u << img)) {
			memcpy(g_boot.version[img], p.ver[img], OMCID_SWIMAGE_VERSION_LEN);
			g_boot.valid[img] = 1;
			memcpy(g_img[img].sha, p.sha256[img], 32);
			g_img[img].size = p.size[img];
		}
	}
	omcid_oltreq_pretend(&g_pr);
	omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] software image: the OLT-image pretence is in force — ME 7 reports image %u "
			 "running, image %u committed (the unit really runs image %u; nothing was installed)", p.active,
			 p.committed, g_boot.ractive[1] ? 1u : 0u);
}

int omcid_swimage_boot_read(void)
{
	char mtd[2048];
	long n = -1;
	u32 running = 0;
	if (g_boot.taken)
		return g_boot.status;
	memset(&g_boot, 0, sizeof g_boot);
	g_boot.taken = true;
	if (g_hooks.proc_mtd) {
		memset(mtd, 0, sizeof mtd);
		n = g_hooks.proc_mtd(g_hooks.user, mtd, sizeof mtd);
		mtd[sizeof mtd - 1] = 0;
	}
	if (n < 0)
		g_boot.status = -1;
	else
		running = omcid_swimage_running_from_mtd(mtd);
	for (u32 img = 0; img < 2; img++) {
		g_boot.rvalid[img] = boot_valid(img);
		g_boot.rcommitted[img] = boot_committed(img);
		g_boot.ractive[img] = running == img;
		boot_version(img, g_boot.rvalid[img], g_boot.rversion[img]);
		g_boot.valid[img] = g_boot.rvalid[img];
		g_boot.committed[img] = g_boot.rcommitted[img];
		g_boot.active[img] = g_boot.ractive[img];
		memcpy(g_boot.version[img], g_boot.rversion[img], OMCID_SWIMAGE_VERSION_LEN);
	}
	{
		const struct omcid_ident *id = omcid_ident_get();
		if (id && id->sw_set[0]) {
			g_boot.committed[0] = g_boot.active[0] = g_boot.valid[0] = 1;
			g_boot.committed[1] = g_boot.active[1] = 0;
			g_boot.valid[1] = 1;
		}
	}
	for (u32 img = 0; img < 2; img++) {
		struct omcid_persona_swimg ps;
		memcpy(ps.version, g_boot.version[img], OMCID_SWIMAGE_VERSION_LEN);
		ps.committed = g_boot.committed[img];
		ps.active = g_boot.active[img];
		ps.valid = g_boot.valid[img];
		if (!omcid_persona_swimage(img, &ps))
			continue;
		memcpy(g_boot.version[img], ps.version, OMCID_SWIMAGE_VERSION_LEN);
		g_boot.committed[img] = ps.committed;
		g_boot.active[img] = ps.active;
		g_boot.valid[img] = ps.valid;
	}
	presented_basis(&g_basis);
	if (g_boot.status == 0)
		pretend_overlay();
	return g_boot.status;
}

int omcid_swimage_reboot_read(void)
{
	memset(&g_boot, 0, sizeof g_boot);
	memset(&g_pr, 0, sizeof g_pr);
	memset(g_img, 0, sizeof g_img);
	g_unread_set = false;
	omcid_oltreq_pretend(NULL);
	return omcid_swimage_boot_read();
}

bool omcid_swimage_boot_values(u32 img, u8 version[OMCID_SWIMAGE_VERSION_LEN], u8 *committed, u8 *active, u8 *valid)
{
	if (img > 1)
		return false;
	(void)omcid_swimage_boot_read();
	if (version)
		memcpy(version, g_boot.version[img], OMCID_SWIMAGE_VERSION_LEN);
	if (committed)
		*committed = g_boot.committed[img];
	if (active)
		*active = g_boot.active[img];
	if (valid)
		*valid = g_boot.valid[img];
	return true;
}

bool omcid_swimage_real_values(u32 img, u8 version[OMCID_SWIMAGE_VERSION_LEN], u8 *committed, u8 *active, u8 *valid)
{
	if (img > 1)
		return false;
	(void)omcid_swimage_boot_read();
	if (version)
		memcpy(version, g_boot.rversion[img], OMCID_SWIMAGE_VERSION_LEN);
	if (committed)
		*committed = g_boot.rcommitted[img];
	if (active)
		*active = g_boot.ractive[img];
	if (valid)
		*valid = g_boot.rvalid[img];
	return true;
}

#define SWIM_IDLE        0u
#define SWIM_DOWNLOADING 1u
#define SWIM_STORED      3u
#define SWIM_TAIL        166u
static struct swim_dl {
	u32 state;
	u8  window;
	u32 size;          /* the image size the Start announced */
	u32 crc;
	u32 bytes;         /* section bytes taken (internal+20), never past size */
	bool armed;        /* the 15-min timer */
	u64 deadline_us;
	/* PRETEND */
	bool extended;
	u8  src;           /* OMCID_SWDL_SRC_* */
	bool capturing;    /* this download owns the capture file (keep it while every check passes) */
	bool said_ar0;     /* the "AR = 0 sections reach omcid" line was logged */
	struct sha256 sha;
	u8  head[64];
	u8  tail[SWIM_TAIL];
	u8  prev_ver[OMCID_SWIMAGE_VERSION_LEN];
	bool prev_olt;
} g_dl[2];
static struct omcid_swdl_status g_st;     /* the newest download's record (the document) */
static s32 g_cap_owner = -1;              /* the instance whose download writes the capture file, -1 none */
/* the capture FILE omcid made, for the memory rule's pressure release (omcid_swimage.h) */
#define CAPF_NONE 0u
#define CAPF_PART 1u                      /* being written: OMCID_SWDL_CAPTURE_PART, owned by g_cap_owner */
#define CAPF_FILE 2u                      /* complete: OMCID_SWDL_CAPTURE_FILE */
static u8  g_cap_file;
static u32 g_cap_gen;                     /* the g_st.gen of the download the file belongs to */
static struct omcid_fwver_stream g_fs;
static s32 g_fs_owner = -1;               /* the instance whose download feeds g_fs, -1 none */
static struct omcid_fwfmt_scan g_fx;
static u8 g_owner_ver[OMCID_SWIMAGE_VERSION_LEN];
static void swimage_present(const struct me *me, u8 *data);
static void dl_expire(u32 img);
static u64 g_mem_next_ms;                 /* the tick's next MemAvailable read, CLOCK_MONOTONIC ms (0: not scheduled) */

bool omcid_swimage_dl_state(u32 img, u32 *state, u32 *bytes, u32 *size)
{
	if (img > 1)
		return false;
	if (state)
		*state = g_dl[img].state;
	if (bytes)
		*bytes = g_dl[img].bytes;
	if (size)
		*size = g_dl[img].size;
	return true;
}

void omcid_swimage_dl_status(struct omcid_swdl_status *st)
{
	if (st)
		*st = g_st;
}

u32 omcid_swimage_crc_update(u32 crc, const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		crc ^= (u32)p[i] << 24;
		for (int b = 0; b < 8; b++)
			crc = (crc & 0x80000000u) ? (crc << 1) ^ 0x04C11DB7u : crc << 1;
	}
	return crc;
}

/* the record's timestamps (the document's start_up_s / end_up_s): CLOCK_MONOTONIC, as every `up_s` of olt_requests.json */
static u32 now_s(void)
{
	return omcid_oltreq_mono();
}

static void st_publish(void)
{
	omcid_oltreq_swdl(&g_st);
}

static void stream_end(u32 img, const char *outcome)
{
	if (!pretend() || (s32)img != (s32)g_st.instance)
		return;
	omcid_swstream_dl_end(outcome, g_st.received, g_st.declared, g_st.crc_known ? (s64)g_st.crc_olt : -1,
			      omcid_fwver_format_name(g_st.fw.format), g_st.have_version ? g_st.version : NULL,
			      g_st.have_version ? omcid_fwver_source_name(g_st.fw.source) : "unknown");
}

/* the capture: one file at a time (omcid_sys_swdl.c: OMCID_SWDL_CAPTURE_PART while it downloads, renamed to
 * OMCID_SWDL_CAPTURE_FILE when kept). why / code = the reason a capture stops being kept (NULL / WHY_NONE: it is kept). */
static void cap_stop(u32 img, bool keep, const char *why, u8 code)
{
	struct swim_dl *dl = &g_dl[img];
	char path[64];
	if (!dl->capturing)
		return;
	dl->capturing = false;
	if ((s32)img == g_cap_owner)
		g_cap_owner = -1;
	path[0] = 0;
	if (g_hooks.cap_end && g_hooks.cap_end(g_hooks.user, keep, path, sizeof path) != 0)
		keep = false, why = why ? why : "the capture file could not be closed", code = OMCID_SWDL_WHY_ERROR;
	g_cap_file = keep ? CAPF_FILE : CAPF_NONE;
	if ((s32)img == (s32)g_st.instance) {
		g_st.kept = keep;
		strlcpy(g_st.path, keep ? path : "", sizeof g_st.path);
		g_st.capture = keep ? OMCID_SWDL_CAP_KEPT : OMCID_SWDL_CAP_NOT_KEPT;
		g_st.capture_reason = keep ? OMCID_SWDL_WHY_NONE : code;
		if (!keep)
			strlcpy(g_st.not_kept, why ? why : "", sizeof g_st.not_kept);
	}
}

static bool mem_admit(u32 size, char *why, u32 cap, long *kb, long *gave, u8 *code)
{
	u64 need = (u64)size + (u64)OMCID_SWDL_MEM_ADMIT_KB * 1024u;
	u32 need_kb = (u32)((need + 1023u) / 1024u);
	*gave = -1;
	*kb = g_hooks.mem_kb ? g_hooks.mem_kb(g_hooks.user) : -1;
	if (*kb < 0) {
		snprintf(why, cap, "MemAvailable unknown");
		*code = OMCID_SWDL_WHY_MEM_UNKNOWN;
		return false;
	}
	if ((u64)*kb * 1024u < need && g_hooks.mem_yield) {
		long g = g_hooks.mem_yield(g_hooks.user, need_kb - (u32)*kb);
		long again = g_hooks.mem_kb(g_hooks.user);
		*gave = g;
		if (again >= 0)
			*kb = again;
	}
	if ((u64)*kb * 1024u < need) {
		if (*gave >= 0)                               /* (the record's not_kept holds 63 characters) */
			snprintf(why, cap, "MemAvailable %ld kB < %u kB after the logger gave %ld kB", *kb, need_kb, *gave);
		else
			snprintf(why, cap, "MemAvailable %ld kB < %u kB (image + %u kB)", *kb, need_kb, OMCID_SWDL_MEM_ADMIT_KB);
		*code = OMCID_SWDL_WHY_ADMISSION;
		return false;
	}
	return true;
}

/* the memory rule's PRESSURE RELEASE (omcid_swimage.h): MemAvailable read kb < OMCID_SWDL_MEM_DROP_KB with a capture file
 * there — the FILE goes, the record stays (sizes, CRC, SHA-256 once complete), the download (if any) goes on uncaptured */
static void cap_drop_pressure(long kb)
{
	char why[96], line[300];
	bool mine = g_st.any && g_cap_gen == g_st.gen;
	u8 cap = OMCID_SWDL_CAP_DROPPED;
	const char *what;
	snprintf(why, sizeof why, "MemAvailable %ld kB < %u kB: dropped under memory pressure", kb, OMCID_SWDL_MEM_DROP_KB);
	if (g_cap_file == CAPF_PART && g_cap_owner >= 0) {
		what = "the capture being written (" OMCID_SWDL_CAPTURE_PART ") is deleted; the download goes on, not kept";
		cap_stop((u32)g_cap_owner, false, why, OMCID_SWDL_WHY_PRESSURE);
	} else {
		int r = g_hooks.cap_drop ? g_hooks.cap_drop(g_hooks.user) : -ENOSYS;
		if (r != 0 && r != -ENOENT) {
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] OLT software image capture: MemAvailable %ld kB < %u kB but "
					 OMCID_SWDL_CAPTURE_FILE " could not be removed (%d); tried again in %u s", kb,
					 OMCID_SWDL_MEM_DROP_KB, r, OMCID_SWDL_MEM_POLL_MS / 1000u);
			return;
		}
		if (r == -ENOENT) {
			cap = OMCID_SWDL_CAP_REMOVED;
			what = OMCID_SWDL_CAPTURE_FILE " was already gone (removed by hand)";
		} else {
			what = "the complete image (" OMCID_SWDL_CAPTURE_FILE ") is deleted";
		}
		if (mine) {
			g_st.kept = false;
			g_st.path[0] = 0;
			strlcpy(g_st.not_kept, cap == OMCID_SWDL_CAP_REMOVED ? "the file was removed" : why, sizeof g_st.not_kept);
		}
	}
	g_cap_file = CAPF_NONE;
	g_mem_next_ms = 0;
	if (mine) {
		g_st.capture = cap;
		g_st.capture_reason = cap == OMCID_SWDL_CAP_REMOVED ? OMCID_SWDL_WHY_NONE : OMCID_SWDL_WHY_PRESSURE;
		g_st.capture_mem_kb = (s32)kb;
		st_publish();
	}
	snprintf(line, sizeof line, "[omcid] OLT software image capture %s: MemAvailable %ld kB < %u kB — %s; the record (sizes, "
		    "CRC, SHA-256 once complete) is kept", cap == OMCID_SWDL_CAP_REMOVED ? "not dropped" : "DROPPED", kb,
		    OMCID_SWDL_MEM_DROP_KB, what);
	omcid_oltreq_log(OMCID_LOG_NOTICE, "%s", line);
}

void omcid_swimage_tick(u64 now_ms)
{
	long kb;
	/* the 15-minute timer fires when it is due, not only at the OLT's next action on that image: an OLT that stops
	 * sending ends the download (and its capture in tmpfs) all the same */
	for (u32 img = 0; img < 2; img++)
		dl_expire(img);
	{
		static u32 seen;
		struct omcid_swstream_status ss;
		omcid_swstream_status(&ss);
		if (ss.changes != seen) {
			seen = ss.changes;
			st_publish();
			omcid_oltreq_publish();
		}
	}
	if (g_cap_file == CAPF_NONE || !g_hooks.mem_kb) {
		g_mem_next_ms = 0;
		return;
	}
	if (!g_mem_next_ms) {                     /* the Start's admission was the last read: the next one a poll period (OMCID_SWDL_MEM_POLL_MS) from now */
		g_mem_next_ms = now_ms + OMCID_SWDL_MEM_POLL_MS;
		return;
	}
	if (now_ms < g_mem_next_ms)
		return;
	g_mem_next_ms = now_ms + OMCID_SWDL_MEM_POLL_MS;
	kb = g_hooks.mem_kb(g_hooks.user);
	if (kb < 0 || (u64)kb >= OMCID_SWDL_MEM_DROP_KB)
		return;
	cap_drop_pressure(kb);
}

static void take(u32 img, const u8 *p, u32 n)
{
	struct swim_dl *dl = &g_dl[img];
	u32 off = dl->bytes;
	if (off >= dl->size)
		return;
	if (n > dl->size - off)
		n = dl->size - off;
	if (!n)
		return;
	dl->crc = omcid_swimage_crc_update(dl->crc, p, n);
	if (pretend()) {
		sha256_update(&dl->sha, p, n);
		for (u32 i = 0; i < n; i++) {             /* the header and the trailer, wherever the window boundaries fall */
			u32 o = off + i;
			if (o < sizeof dl->head)
				dl->head[o] = p[i];
			if (dl->size >= SWIM_TAIL && o >= dl->size - SWIM_TAIL)
				dl->tail[o - (dl->size - SWIM_TAIL)] = p[i];
		}
		if (dl->capturing && (!g_hooks.cap_write || g_hooks.cap_write(g_hooks.user, p, n) != 0))
			cap_stop(img, false, "the capture file could not be written (tmpfs full?)", OMCID_SWDL_WHY_ERROR);
		if ((s32)img == g_fs_owner) {
			omcid_fwver_stream_feed(&g_fs, p, n);
			omcid_fwfmt_feed(&g_fx, p, n);
		}
		if ((s32)img == (s32)g_st.instance && g_st.state == SWIM_DOWNLOADING)
			omcid_swstream_dl_data(p, n);
	}
	dl->bytes += n;
	if ((s32)img == (s32)g_st.instance)
		g_st.received = dl->bytes;
}

static void dl_arm(struct swim_dl *dl)
{
	u64 now;
	dl->armed = false;
	if (omcid_equip_uptime_us(&now)) {
		dl->deadline_us = now + (u64)OMCID_SWIMAGE_TIMEOUT_MS * 1000u;
		dl->armed = true;
	}
}

static void dl_expire(u32 img)
{
	struct swim_dl *dl = &g_dl[img];
	u64 now;
	if (dl->armed && omcid_equip_uptime_us(&now) && now >= dl->deadline_us) {
		dl->armed = false;
		dl->state = SWIM_IDLE;
		if (pretend() && (s32)img == (s32)g_st.instance && g_st.state == SWIM_DOWNLOADING) {
			char line[200];
			cap_stop(img, false, "the download timed out (15 minutes without an End)", OMCID_SWDL_WHY_ENDED);
			g_st.state = SWIM_IDLE;
			g_st.outcome = OMCID_SWDL_OUT_TIMEOUT;
			g_st.t_end = now_s();
			g_st.w_end = omcid_oltreq_wall();
			stream_end(img, "timeout");
			st_publish();
			snprintf(line, sizeof line, "[omcid] OLT software download TIMEOUT: ME 7 instance %u, %u of %u bytes after "
				    "15 minutes without an End; dropped", img, dl->bytes, dl->size);
			omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, (u16)img, "timeout", 0, OMCID_LOG_NOTICE, line);
		}
	}
}

static void dl_reset(void)
{
	for (u32 img = 0; img < 2; img++) {
		if (g_dl[img].state == SWIM_DOWNLOADING && pretend() && (s32)img == (s32)g_st.instance &&
		    g_st.state == SWIM_DOWNLOADING) {
			char line[160];
			cap_stop(img, false, "a MIB reset ended the download", OMCID_SWDL_WHY_ENDED);
			g_st.state = SWIM_IDLE;
			g_st.outcome = OMCID_SWDL_OUT_ABORTED;
			g_st.t_end = now_s();
			g_st.w_end = omcid_oltreq_wall();
			stream_end(img, "aborted");
			st_publish();
			snprintf(line, sizeof line, "[omcid] OLT software download ABORTED: ME 7 instance %u, %u of %u bytes — a MIB "
				    "reset ended it", img, g_dl[img].bytes, g_dl[img].size);
			omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, (u16)img, "aborted", 0, OMCID_LOG_NOTICE, line);
		}
		cap_stop(img, false, "a MIB reset ended the download", OMCID_SWDL_WHY_ENDED);
	}
	memset(g_dl, 0, sizeof g_dl);
	g_fs_owner = -1;
	if (g_st.state == SWIM_STORED)
		g_st.state = SWIM_IDLE;
}

void omcid_swimage_config_reset(void)
{
	memset(&g_boot, 0, sizeof g_boot);
	omcid_swimage_hooks_set(NULL);
	memset(g_dl, 0, sizeof g_dl);
	memset(&g_st, 0, sizeof g_st);
	memset(&g_pr, 0, sizeof g_pr);
	memset(g_img, 0, sizeof g_img);
	g_unread_set = false;
	g_olt = 0;
	g_cap_owner = -1;
	g_cap_file = CAPF_NONE;
	g_cap_gen = 0;
	g_mem_next_ms = 0;
	omcid_swstream_reset();
	g_fs_owner = -1;
	memset(g_owner_ver, 0, sizeof g_owner_ver);
	g_mode = OMCID_SWDL_PRETEND;
	g_tm = -1;
}

/* ================================================================================ helpers */
static u32 img_of(const struct me *me) { return me->instance & 1u; }

static void ram_invalidate(struct me *me)
{
	me->data[OMCID_SWIMAGE_OFF_VALID] = 0;
	memset(me->data + OMCID_SWIMAGE_OFF_VERSION, 0, OMCID_SWIMAGE_VERSION_LEN);
	g_olt &= ~(1u << img_of(me));
}

static bool ram_committed_or_active(const struct me *me)
{
	return me->data[OMCID_SWIMAGE_OFF_COMMITTED] == 1 || me->data[OMCID_SWIMAGE_OFF_ACTIVE] == 1;
}

static void put_rsp(struct omci_rsp *rsp, u8 result, u8 b1, u32 len)
{
	omci_rsp_put_u8(rsp, result);
	if (len > 1)
		omci_rsp_put_u8(rsp, b1);
	for (u32 i = 2; i < len; i++)
		omci_rsp_put_u8(rsp, 0);
}

static u32 be32_in(const struct omci_msg *req, u32 off)
{
	u32 v = 0;
	for (u32 i = 0; i < 4; i++)
		v = v << 8 | (off + i < req->content_len ? req->content[off + i] : 0u);
	return v;
}


/* the driver's download test mode, set only when it is not already what this download needs */
static bool test_mode(bool on)
{
	if (g_tm == (on ? 1 : 0))
		return true;
	if (!g_hooks.test_mode || g_hooks.test_mode(g_hooks.user, on) != 0) {
		g_tm = -1;
		return false;
	}
	g_tm = on ? 1 : 0;
	return true;
}

static void swimage_init(struct mib *mib, struct me *me)
{
	u32 img = img_of(me);
	(void)mib;
	if (me->instance >> 8)
		return;
	(void)omcid_swimage_boot_read();
	memcpy(me->data + OMCID_SWIMAGE_OFF_VERSION, g_boot.version[img], OMCID_SWIMAGE_VERSION_LEN);
	me->data[OMCID_SWIMAGE_OFF_COMMITTED] = g_boot.committed[img];
	me->data[OMCID_SWIMAGE_OFF_ACTIVE] = g_boot.active[img];
	me->data[OMCID_SWIMAGE_OFF_VALID] = g_boot.valid[img];
	{
		struct omcid_persona_swcell scv;
		const struct omcid_persona_swcell *sc = omcid_persona_swcells(img, &scv) ? &scv : NULL;
		for (u8 i = 0; sc && me->cls && i < me->cls->nattr; i++) {
			const struct me_attr *at = &me->cls->attrs[i];
			if (at->number == 5 && sc->has_pc && at->size == sizeof sc->product_code)
				memcpy(me->data + at->offset, sc->product_code, sizeof sc->product_code);
			if (at->number == 6 && sc->has_hash && at->size == sizeof sc->image_hash)
				memcpy(me->data + at->offset, sc->image_hash, sizeof sc->image_hash);
		}
	}
	cap_stop(img, false, "the ME was re-created (MIB reset)", OMCID_SWDL_WHY_ENDED);
	memset(&g_dl[img], 0, sizeof g_dl[img]);
	/* the pretence's OLT versions are in the boot values; anything else the RAM held is gone */
	if (g_pr.valid && (g_pr.over & (1u << img)))
		g_olt |= 1u << img;
	else
		g_olt &= ~(1u << img);
}

static enum omci_result swimage_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	(void)init_data;
	if (me->instance >> 8)
		return OMCI_MR_PROC_ERR;
	return mib_me_init_patched(ctx, mib, me, NULL, swimage_init);
}

static void start_pretend(struct me *me, struct swim_dl *dl, u8 window, bool extended, const u8 pv[2][OMCID_SWIMAGE_VERSION_LEN])
{
	u32 img = img_of(me);
	char why[96], line[320], lg[64];
	bool keep;
	u32 gen = g_st.gen + 1u;
	long kb = -1, gave = -1;
	u8 code = OMCID_SWDL_WHY_NONE;
	why[0] = 0;
	/* where the bytes come from (the head of this file): the driver's window for a baseline download when the test mode is
	 * (or can be set) on; else every section's message */
	dl->extended = extended;
	if (!extended && test_mode(true))
		dl->src = OMCID_SWDL_SRC_DRIVER;
	else {
		if (extended)
			(void)test_mode(false);       /* the driver's accumulator assumes the baseline layout */
		dl->src = OMCID_SWDL_SRC_MESSAGE;
	}
	sha256_init(&dl->sha);
	memset(dl->head, 0, sizeof dl->head);
	memset(dl->tail, 0, sizeof dl->tail);
	omcid_fwver_stream_init(&g_fs, dl->size);
	omcid_fwfmt_init(&g_fx, dl->size, pv[0], pv[1], true);
	g_fs_owner = (s32)img;
	/* ONE kept image at a time: this download replaces the capture (whoever held it) */
	if (g_cap_owner >= 0)
		cap_stop((u32)g_cap_owner, false, "a new download replaced it", OMCID_SWDL_WHY_ENDED);
	keep = false;
	if (!dl->size) {
		strlcpy(why, "the image is empty", sizeof why);
		code = OMCID_SWDL_WHY_EMPTY;
	} else if (!g_hooks.cap_begin || !g_hooks.cap_write || !g_hooks.cap_end) {
		strlcpy(why, "no capture in this build", sizeof why);
		code = OMCID_SWDL_WHY_ERROR;
	} else if (mem_admit(dl->size, why, sizeof why, &kb, &gave, &code)) {   /* the memory rule's ADMISSION (omcid_swimage.h) */
		int r = g_hooks.cap_begin(g_hooks.user, dl->size);
		if (r == 0)
			keep = true;
		else {
			snprintf(why, sizeof why, "the capture file could not be created (%d)", r);
			code = OMCID_SWDL_WHY_ERROR;
		}
	}
	dl->capturing = keep;
	if (keep) {
		g_cap_owner = (s32)img;
		g_cap_file = CAPF_PART;               /* cap_begin replaced any complete file of an earlier download */
		g_cap_gen = gen;
		g_mem_next_ms = 0;                    /* the pressure release's first read: a poll period after the tick next sees it */
	}
	/* the record */
	memset(&g_st, 0, sizeof g_st);
	g_st.gen = gen;
	g_st.capture = keep ? OMCID_SWDL_CAP_WRITING : OMCID_SWDL_CAP_NOT_KEPT;
	g_st.capture_reason = keep ? OMCID_SWDL_WHY_NONE : code;
	g_st.capture_mem_kb = kb >= 0 ? (s32)kb : -1;
	g_st.any = true;
	g_st.state = SWIM_DOWNLOADING;
	g_st.instance = (u8)img;
	g_st.window = window;
	g_st.extended = extended;
	g_st.source = dl->src;
	g_st.declared = dl->size;
	g_st.kept = keep;
	strlcpy(g_st.not_kept, keep ? "" : why, sizeof g_st.not_kept);
	strlcpy(g_st.path, keep ? OMCID_SWDL_CAPTURE_PART : "", sizeof g_st.path);
	g_st.t_start = now_s();
	g_st.w_start = omcid_oltreq_wall();
	omcid_swstream_dl_start((u8)img, extended, dl->size);
	st_publish();
	lg[0] = 0;
	if (keep && gave > 0)                     /* the memory came from the logger's history */
		snprintf(lg, sizeof lg, " (the logger gave back %ld kB first)", gave);
	snprintf(line, sizeof line, "[omcid] OLT software download START: ME 7 instance %u, %u bytes declared, window %u "
		    "sections, %s frames, bytes from the %s; %s%s%s", img, dl->size, (u32)window + 1u,
		    extended ? "extended" : "baseline", dl->src == OMCID_SWDL_SRC_DRIVER ? "driver's window" : "messages",
		    keep ? "kept in RAM, " OMCID_SWDL_CAPTURE_FILE " when complete — never installed" : "NOT kept: ",
		    keep ? "" : why, lg);
	omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_START, me->instance, "start", 0, OMCID_LOG_NOTICE, line);
}

static enum omci_result swim_start(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	struct swim_dl *dl = &g_dl[img];
	u8 window;
	u32 size;
	(void)ctx;
	dl_expire(img);
	if (req->extended && req->content_len < 3) {          /* content length < 3 -> 1, nothing else done */
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 3);
		return OMCI_MR_PROC_ERR;
	}
	dl->armed = false;                                    /* the timer is stopped first */
	if (pretend() && dl->state == SWIM_DOWNLOADING && (s32)img == (s32)g_st.instance && g_st.state == SWIM_DOWNLOADING) {
		cap_stop(img, false, "the OLT started the download again", OMCID_SWDL_WHY_ENDED);
		g_st.outcome = OMCID_SWDL_OUT_ABORTED;
		g_st.state = SWIM_IDLE;
		g_st.t_end = now_s();
		stream_end(img, "aborted");
		st_publish();
	}
	if (ram_committed_or_active(me)) {                    /* -> 3 */
		put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 3);
		omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_START, me->instance, "start", OMCI_MR_PARAM_ERR, OMCID_LOG_NOTICE,
				       pretend() ? "[omcid] OLT software download START refused: the target image is the "
				       "active or committed one (the vendor's answer 3)" : NULL);
		return OMCI_MR_PARAM_ERR;
	}
	/* baseline echoes the OLT's window (content[0]); an extended Start answers 4 whatever was asked */
	window = req->extended ? 4u : (req->content_len ? req->content[0] : 0u);
	size = be32_in(req, 1);
	dl->window = window;
	dl->size = size;
	dl->bytes = 0;                                        /* no byte received yet */
	dl->crc = 0xFFFFFFFFu;                                /* the CRC-32 starts at all ones */
	if (me->instance >> 8) {                              /* -1, abort -> 1 (unreachable: see swimage_init) */
		put_rsp(rsp, OMCI_MR_PROC_ERR, window, 3);
		return OMCI_MR_PROC_ERR;
	}
	u8 pv[2][OMCID_SWIMAGE_VERSION_LEN];
	for (u32 i = 0; i < 2; i++) {
		const struct me *m = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)i);
		u8 d[OMCID_SWIMAGE_DATA_SIZE];
		memset(pv[i], 0, sizeof pv[i]);
		if (!m)
			continue;
		memcpy(d, m->data, sizeof d);
		swimage_present(m, d);
		memcpy(pv[i], d + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN);
	}
	memcpy(dl->prev_ver, me->data + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN);
	dl->prev_olt = (g_olt & (1u << img)) != 0;
	ram_invalidate(me);                                   /* RAM is_valid 0, version zeroed */
	mib_data_sync_bump(mib);                              /* ONU-Data(2) attr 1 ++ */
	dl_arm(dl);                                           /* 900000 ms */
	dl->state = SWIM_DOWNLOADING;                         /* state 1 */
	if (pretend())
		start_pretend(me, dl, window, req->extended, (const u8 (*)[OMCID_SWIMAGE_VERSION_LEN])pv);
	put_rsp(rsp, OMCI_MR_OK, window, 3);                  /* content[0] = 0 */
	return OMCI_MR_OK;
}


static u8 window_take(u32 img, struct swim_dl *dl, const struct omci_msg *req)
{
	static u8 win[OMCID_SWDL_WINDOW_MAX + 16u];
	long n;
	g_st.windows++;
	if (dl->bytes >= dl->size)
		return OMCI_MR_OK;
	n = g_hooks.dl_window ? g_hooks.dl_window(g_hooks.user, win, sizeof win) : -1;
	if (n <= 0 || n > (long)OMCID_SWDL_WINDOW_MAX || req->content_len < 1u + OMCID_SWDL_SECTION ||
	    (u32)n < OMCID_SWDL_SECTION ||
	    memcmp(win + (u32)n - OMCID_SWDL_SECTION, req->content + 1, OMCID_SWDL_SECTION) != 0) {
		g_st.bad_windows++;
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] OLT software download: ME 7 instance %u, window %u refused (%s; %ld "
				 "bytes read): answered 1, the OLT re-sends it", img, g_st.windows,
				 n < 0 ? "the driver's window could not be read" : n == 0 ? "the driver published no bytes" :
				 n > (long)OMCID_SWDL_WINDOW_MAX ? "more than the driver's buffer" :
				 "its last section is not this one", n);
		return OMCI_MR_PROC_ERR;
	}
	take(img, win, (u32)n);
	return OMCI_MR_OK;
}

static enum omci_result swim_section(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				     const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	struct swim_dl *dl = &g_dl[img];
	u8 section = req->content_len ? req->content[0] : 0u;
	u8 result = OMCI_MR_OK;
	(void)ctx; (void)mib;
	dl_expire(img);
	if (!pretend()) {
		if (dl->state == SWIM_DOWNLOADING && req->content_len > 1 && dl->bytes < dl->size)
			take(img, req->content + 1, req->content_len - 1u);
		if (!req->ar)                                 /* AR clear -> return before any response byte */
			return OMCI_RESULT_NO_REPLY;
		/* [result, section number]; ours has no read to fail: 0 */
		put_rsp(rsp, OMCI_MR_OK, section, 2);
		return OMCI_MR_OK;
	}
	if (dl->state == SWIM_DOWNLOADING) {
		if (!req->ar) {
			/* an AR = 0 section reached omcid: the driver is not keeping them (no test mode, or an extended download) —
			 * take it from the message; a DRIVER download switches to MESSAGE for the rest (its earlier windows came
			 * through the driver, in order: nothing is taken twice) */
			if (dl->src == OMCID_SWDL_SRC_DRIVER) {
				dl->src = OMCID_SWDL_SRC_MESSAGE;
				g_st.source = dl->src;
				if (!dl->said_ar0)
					omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] OLT software download: AR=0 sections reach omcid (the "
							 "driver's download test mode is off): taking them from the messages");
				dl->said_ar0 = true;
			}
			if (req->content_len > 1)
				take(img, req->content + 1, req->content_len - 1u);
			return OMCI_RESULT_NO_REPLY;
		}
		/* the command pipe's `swiu` (omcid_cli.c) carries its whole window IN the request (content_len up to 2049, which no
		 * OLT frame has: a parsed baseline frame has 32): its bytes are the message's, whatever the source */
		if (dl->src == OMCID_SWDL_SRC_DRIVER && (req->extended || req->content_len <= 32u)) {
			result = window_take(img, dl, req);
		} else {
			g_st.windows++;
			if (req->content_len > 1)
				take(img, req->content + 1, req->content_len - 1u);
		}
		/* (the memory rule's pressure release is omcid_swimage_tick's, on omcid's loop — not a per-window read) */
		st_publish();
	} else if (!req->ar) {
		return OMCI_RESULT_NO_REPLY;
	}
	put_rsp(rsp, result, section, 2);
	return (enum omci_result)result;
}


static bool store_check(struct swim_dl *dl, char *why, u32 cap)
{
	if (dl->size < SWIM_TAIL) {
		snprintf(why, cap, "%u bytes: too short for a uImage with a version trailer", dl->size);
		return false;
	}
	if (get_be32(dl->head) != 0x27051956u) {
		snprintf(why, cap, "not a uImage (magic 0x%08x)", get_be32(dl->head));
		return false;
	}
	if (dl->head[29] != 5u) {
		snprintf(why, cap, "not a MIPS image (uImage arch %u)", dl->head[29]);
		return false;
	}
	return true;
}

/* reader 2's bytes when the stream could not read them (below): the kept capture file, read-only through the daemon's hook
 * (omcid_sys_swdl.c hk_cap_read) */
static long cap_rd(void *user, u32 off, u8 *buf, u32 n)
{
	(void)user;
	return g_hooks.cap_read(g_hooks.user, off, buf, n);
}

/* a cramfs superblock magic at offset 0, either byte order (what the first 64 bytes can say without the capture) */
static bool head_cramfs(const struct swim_dl *dl)
{
	u32 m = get_be32(dl->head);
	return dl->size >= 4u && (m == 0x28cd3d45u || m == 0x453dcd28u);
}

/* the version's text for a log line: "…" escaped, or "unknown" */
static void ver_words(const struct omcid_fwver *fw, bool known, char *out, u32 cap)
{
	char v[OMCID_OLTREQ_TEXT];
	if (!known) {
		snprintf(out, cap, "version unknown (%s)", fw->why ? omcid_fwver_why_text(fw->why) : "no reader found one");
		return;
	}
	(void)omcid_oltreq_escape(fw->version, OMCID_SWIMAGE_VERSION_LEN, v, sizeof v);
	snprintf(out, cap, "version \"%s\" (%s%s)", v, omcid_fwver_source_name(fw->source), fw->derived ? ", derived" : "");
}

/* an image whose CRC and size are right but which is NOT stored */
static enum omci_result end_not_stored(struct me *me, struct swim_dl *dl, struct omci_rsp *rsp, const char *why)
{
	u32 img = img_of(me);
	char line[360], sha[17];
	g_st.have_version = false;
	memset(g_st.version, 0, sizeof g_st.version);
	for (u32 i = 0; i < 8; i++)
		snprintf(sha + 2 * i, 3, "%02x", g_st.sha256[i]);
	ram_invalidate(me);
	g_img[img].unread = false;
	dl->state = SWIM_IDLE;
	g_st.state = SWIM_IDLE;
	g_st.outcome = OMCID_SWDL_OUT_REJECTED;
	stream_end(img, "rejected");
	snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, %u bytes, CRC %08x ok, but %s: not stored, "
		    "ME 7 reports it invalid as the vendor's store would; sha256 %s…; %s", img, dl->size, g_st.crc_ours, why, sha,
		    g_st.kept ? "kept in RAM: " OMCID_SWDL_CAPTURE_FILE : "not kept");
	st_publish();
	omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, me->instance, "rejected", OMCI_MR_DEVICE_BUSY, OMCID_LOG_NOTICE, line);
	put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 2);
	return OMCI_MR_DEVICE_BUSY;
}

static enum omci_result end_pretend_ok(struct mib *mib, struct me *me, struct swim_dl *dl, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	char why[96], line[360], vw[160], sha[17], fmtw[40];
	bool pass = store_check(dl, why, sizeof why), mine = dl->capturing, from_copy = false;
	bool streamed = (s32)img == g_fs_owner;
	struct omcid_fwver *fw = &g_st.fw;
	(void)mib;
	g_st.have_hdr = dl->size >= sizeof dl->head;
	memcpy(g_st.hdr, dl->head, sizeof g_st.hdr);
	g_st.have_tail = dl->size >= SWIM_TAIL;
	memcpy(g_st.tail24, dl->tail, 24);
	sha256_final(&dl->sha, g_st.sha256);
	g_st.have_sha = true;
	g_st.t_end = now_s();
	g_st.w_end = omcid_oltreq_wall();
	cap_stop(img, true, NULL, OMCID_SWDL_WHY_NONE);
	memset(fw, 0, sizeof *fw);
	if (dl->size < OMCID_SWDL_IMAGE_MIN) {
		fw->format = OMCID_FWVER_FMT_UNKNOWN;
		fw->why = OMCID_FWVER_WHY_TOO_SHORT;
		snprintf(why, sizeof why, "%u bytes: %s", dl->size, omcid_fwver_why_text(OMCID_FWVER_WHY_TOO_SHORT));
		return end_not_stored(me, dl, rsp, why);
	}
	if (pass) {
		fw->format = OMCID_FWVER_FMT_UIMAGE;
		fw->source = OMCID_FWVER_SRC_UIMAGE_TRAILER;
		memcpy(fw->version, dl->tail + 24, OMCID_SWIMAGE_VERSION_LEN);
	} else {
		bool readable = mine && g_cap_file == CAPF_FILE && g_hooks.cap_read;
		pass = streamed && omcid_fwver_stream_result(&g_fs, fw);
		if (!pass && readable && (!streamed || fw->why == OMCID_FWVER_WHY_PASSED || fw->why == OMCID_FWVER_WHY_LIMIT)) {
			pass = omcid_fwver_cramfs(cap_rd, NULL, dl->size, fw);
			from_copy = true;
		} else if (!pass && !streamed) {
			(void)omcid_fwver_cramfs(NULL, NULL, dl->size, fw);      /* neither: why not_kept */
		}
		if (!streamed && !readable && head_cramfs(dl))
			fw->format = OMCID_FWVER_FMT_CRAMFS;
		if (!pass && streamed && fw->format != OMCID_FWVER_FMT_CRAMFS) {
			u32 hn;
			const u8 *h = omcid_fwver_stream_head(&g_fs, &hn);
			struct omcid_fwver t;
			bool ran;
			memset(&t, 0, sizeof t);
			if (omcid_fwfmt_table(h, hn, &g_fx, &t)) {
				*fw = t;
				pass = true;
			} else if (t.format) {
				*fw = t;                                  /* a known container without a readable version */
			}
			if (!pass) {
				t = *fw;
				if (omcid_fwfmt_shape(&g_fx, &t, &ran)) {
					*fw = t;
					pass = true;
				} else if (ran && t.why == OMCID_FWVER_WHY_AMBIGUOUS) {
					fw->why = t.why;
				}
			}
		}
	}
	/* the owner's value wins over a read one (gpon.onu.olt_fw_version) */
	if (g_owner_ver[0]) {
		memcpy(fw->version, g_owner_ver, OMCID_SWIMAGE_VERSION_LEN);
		fw->source = OMCID_FWVER_SRC_OWNER;
		fw->derived = false;
		fw->why = OMCID_FWVER_WHY_NONE;
		pass = true;
	}
	if (!fw->format)
		fw->format = OMCID_FWVER_FMT_UNKNOWN;
	if (!pass && g_unread_set && !memcmp(g_unread, g_st.sha256, sizeof g_unread))
		return end_not_stored(me, dl, rsp, "the OLT activated this same image before and its version is still unknown "
				      "(gpon.onu.olt_fw_version states it)");
	g_st.have_version = pass;
	memcpy(g_st.version, fw->version, OMCID_SWIMAGE_VERSION_LEN);
	for (u32 i = 0; i < 8; i++)
		snprintf(sha + 2 * i, 3, "%02x", g_st.sha256[i]);
	me->data[OMCID_SWIMAGE_OFF_VALID] = 1;
	if (pass) {
		memcpy(me->data + OMCID_SWIMAGE_OFF_VERSION, g_st.version, OMCID_SWIMAGE_VERSION_LEN);
		g_olt |= 1u << img;
	} else {
		memcpy(me->data + OMCID_SWIMAGE_OFF_VERSION, dl->prev_ver, OMCID_SWIMAGE_VERSION_LEN);
		if (dl->prev_olt)
			g_olt |= 1u << img;
	}
	memcpy(g_img[img].sha, g_st.sha256, 32);
	g_img[img].size = dl->size;
	g_img[img].unread = !pass;
	dl->state = SWIM_STORED;
	g_st.state = SWIM_STORED;
	g_st.outcome = OMCID_SWDL_OUT_OK;
	stream_end(img, "stored");
	ver_words(fw, pass, vw, sizeof vw);
	if (fw->format == OMCID_FWVER_FMT_UIMAGE) {
		char nm[OMCID_OLTREQ_TEXT];
		(void)omcid_oltreq_escape(dl->head + 32, 32, nm, sizeof nm);   /* the uImage name: 32 bytes at 32 */
		snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, %u bytes, CRC %08x ok, uImage \"%s\" "
			    "arch %u, %s, sha256 %s…; stored; %s — never installed", img, dl->size, g_st.crc_ours, nm, dl->head[29], vw, sha,
			    g_st.kept ? "kept in RAM: " OMCID_SWDL_CAPTURE_FILE : "not kept");
	} else {
		if (fw->format == OMCID_FWVER_FMT_CRAMFS)
			snprintf(fmtw, sizeof fmtw, "cramfs (%s-endian at %u)", fw->big_endian ? "big" : "little", fw->offset);
		else if (fw->format == OMCID_FWVER_FMT_UNKNOWN)
			snprintf(fmtw, sizeof fmtw, "format unknown (first bytes %02x%02x%02x%02x)", dl->head[0], dl->head[1], dl->head[2],
				 dl->head[3]);
		else
			snprintf(fmtw, sizeof fmtw, "%s", omcid_fwver_format_name(fw->format));
		snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, %u bytes, CRC %08x ok, %s, %s%s, sha256 "
			    "%s…; stored; %s — never installed", img, dl->size, g_st.crc_ours, fmtw, vw,
			    from_copy ? ", read from the kept copy" : streamed ? ", read as it arrived" : "", sha, g_st.kept ? "kept in RAM: " OMCID_SWDL_CAPTURE_FILE : "not kept");
	}
	st_publish();
	omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, me->instance, "end", OMCI_MR_DEVICE_BUSY, OMCID_LOG_NOTICE, line);
	put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 2);
	return OMCI_MR_DEVICE_BUSY;
}

void omcid_swimage_owner_version(struct mib *mib, const u8 *v, u32 n)
{
	u8 nv[OMCID_SWIMAGE_VERSION_LEN];
	u32 img;
	struct me *m;
	char line[200], t[OMCID_OLTREQ_TEXT];
	memset(nv, 0, sizeof nv);
	if (v)
		memcpy(nv, v, n < sizeof nv ? n : sizeof nv);
	if (!memcmp(nv, g_owner_ver, sizeof nv))
		return;
	memcpy(g_owner_ver, nv, sizeof nv);
	if (!nv[0] || !pretend() || !g_st.any || g_st.outcome != OMCID_SWDL_OUT_OK || !mib)
		return;
	img = g_st.instance & 1u;
	m = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)img);
	if (!m || !m->data[OMCID_SWIMAGE_OFF_VALID])
		return;
	memcpy(m->data + OMCID_SWIMAGE_OFF_VERSION, nv, sizeof nv);
	g_olt |= 1u << img;
	g_img[img].unread = false;
	memcpy(g_st.version, nv, sizeof nv);
	memcpy(g_st.fw.version, nv, sizeof nv);
	g_st.fw.source = OMCID_FWVER_SRC_OWNER;
	g_st.fw.derived = false;
	g_st.fw.why = OMCID_FWVER_WHY_NONE;
	g_st.have_version = true;
	if (g_pr.valid) {                     /* an Activate / Commit since: the pretence carries the owner's version from now on */
		g_pr.over |= (u8)(1u << img);
		memcpy(g_pr.ver[img], nv, sizeof nv);
		memcpy(g_pr.sha256[img], g_img[img].sha, 32);
		g_pr.size[img] = g_img[img].size;
		omcid_oltreq_pretend(&g_pr);
		if (g_hooks.pretend_save)
			(void)g_hooks.pretend_save(g_hooks.user, &g_pr);
	}
	st_publish();
	(void)omcid_oltreq_escape(nv, OMCID_SWIMAGE_VERSION_LEN, t, sizeof t);
	snprintf(line, sizeof line, "[omcid] OLT software image %u: ME 7 now reports the owner's version \"%s\" (gpon.onu.olt_fw_version)",
		 img, t);
	omcid_oltreq_log(OMCID_LOG_NOTICE, "%s", line);
}

static enum omci_result swim_end(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				 const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	struct swim_dl *dl = &g_dl[img];
	u32 crc, size;
	(void)ctx;
	dl_expire(img);
	if (req->extended && req->content_len < 5) {          /* content length < 5 -> 1 */
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 2);
		return OMCI_MR_PROC_ERR;
	}
	crc = be32_in(req, 0);
	size = be32_in(req, 4);
	if (pretend() && dl->state == SWIM_STORED) {          /* state 3: answer 0, state 0 */
		dl->state = SWIM_IDLE;
		if ((s32)img == (s32)g_st.instance)
			g_st.state = SWIM_IDLE;
		st_publish();
		put_rsp(rsp, OMCI_MR_OK, 0, 2);
		return OMCI_MR_OK;
	}
	if (dl->state != SWIM_DOWNLOADING) {                  /* state 0 -> 1 (no download in progress) */
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 2);
		return OMCI_MR_PROC_ERR;
	}
	dl->armed = false;                                    /* timer stopped */
	if (ram_committed_or_active(me)) {                    /* -> 3; the state stays 1 (DATA) */
		put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 2);
		return OMCI_MR_PARAM_ERR;
	}
	if (pretend()) {
		g_st.crc_known = true;
		g_st.crc_olt = crc;
		g_st.crc_ours = ~dl->crc;
	}
	if (crc != ~dl->crc || dl->size != size) {            /* the CRC, then the size -> 1 */
		dl->state = SWIM_IDLE;
		if (pretend()) {
			char line[200];
			bool bad_crc = crc != ~dl->crc;
			cap_stop(img, false, bad_crc ? "the CRC did not match" : "the size did not match the Start's", OMCID_SWDL_WHY_ENDED);
			g_st.state = SWIM_IDLE;
			g_st.outcome = bad_crc ? OMCID_SWDL_OUT_CRC : OMCID_SWDL_OUT_SIZE;
			g_st.t_end = now_s();
			g_st.w_end = omcid_oltreq_wall();
			stream_end(img, bad_crc ? "crc_mismatch" : "size_mismatch");
			st_publish();
			if (bad_crc)
				snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, CRC mismatch (OLT "
					    "%08x, received %08x over %u of %u bytes): refused (answer 1)", img, crc, ~dl->crc, dl->bytes,
					    dl->size);
			else
				snprintf(line, sizeof line, "[omcid] OLT software download END: ME 7 instance %u, size %u differs from "
					    "the Start's %u: refused (answer 1)", img, size, dl->size);
			omcid_oltreq_swdl_step(OMCI_ACT_SW_DL_END, me->instance, bad_crc ? "crc_mismatch" : "size_mismatch",
					       OMCI_MR_PROC_ERR, OMCID_LOG_NOTICE, line);
		}
		put_rsp(rsp, OMCI_MR_PROC_ERR, 0, 2);
		return OMCI_MR_PROC_ERR;
	}
	if (pretend())
		return end_pretend_ok(mib, me, dl, rsp);
	ram_invalidate(me);
	dl->state = SWIM_IDLE;
	put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 2);
	return OMCI_MR_DEVICE_BUSY;
}

static enum omci_result swim_refuse(u32 img, struct omci_rsp *rsp)
{
	struct swim_dl *dl = &g_dl[img];
	dl_expire(img);
	if (dl->state != SWIM_IDLE) {                         /* -> 6 */
		put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 1);
		return OMCI_MR_DEVICE_BUSY;
	}
	put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 1);
	return OMCI_MR_PARAM_ERR;
}

/* PRETEND: the checks both actions share (state 0 or 3 only; RAM is_valid);
 * OMCI_MR_OK when the action may proceed */
static enum omci_result pretend_gate(u32 img, const struct me *me, struct omci_rsp *rsp)
{
	struct swim_dl *dl = &g_dl[img];
	dl_expire(img);
	if (dl->state != SWIM_IDLE && dl->state != SWIM_STORED) {
		put_rsp(rsp, OMCI_MR_DEVICE_BUSY, 0, 1);
		return OMCI_MR_DEVICE_BUSY;
	}
	if (!me->data[OMCID_SWIMAGE_OFF_VALID]) {
		put_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 1);
		return OMCI_MR_PARAM_ERR;
	}
	return OMCI_MR_OK;
}

/* the pretence after this action: the slots as the vendor's unit would have them in its env, the OLT's versions per
 * instance, and the real state it was made on (a new pretence takes the real snapshot; an existing one keeps its own) */
static void pretend_make(struct mib *mib, u32 active, u32 committed)
{
	struct omcid_swdl_pretend p;
	memset(&p, 0, sizeof p);
	p.valid = true;
	p.active = (u8)active;
	p.committed = (u8)committed;
	for (u32 i = 0; i < 2; i++) {
		struct me *m = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)i);
		if (!(g_olt & (1u << i)) || !m)
			continue;
		p.over |= (u8)(1u << i);
		memcpy(p.ver[i], m->data + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN);
		memcpy(p.sha256[i], g_img[i].sha, 32);
		p.size[i] = g_img[i].size;
	}
	if (g_pr.valid) {
		p.basis_active = g_pr.basis_active;
		p.basis_committed = g_pr.basis_committed;
		memcpy(p.basis_valid, g_pr.basis_valid, sizeof p.basis_valid);
		memcpy(p.basis_ver, g_pr.basis_ver, sizeof p.basis_ver);
		p.since_wall_s = g_pr.since_wall_s;
	} else {
		/* the picture presented without a pretence (presented_basis: the identity's, a device's, else the real slots) */
		p.basis_active = g_basis.basis_active;
		p.basis_committed = g_basis.basis_committed;
		memcpy(p.basis_valid, g_basis.basis_valid, sizeof p.basis_valid);
		memcpy(p.basis_ver, g_basis.basis_ver, sizeof p.basis_ver);
		p.since_wall_s = omcid_oltreq_wall();
	}
	if (p.active != p.committed)
		p.boot_set = boot_now(p.boot);
	for (u32 i = 0; i < 2; i++)
		if (g_img[i].unread && (active == i || committed == i)) {
			memcpy(g_unread, g_img[i].sha, sizeof g_unread);
			g_unread_set = true;
		}
	p.unread_set = g_unread_set;
	memcpy(p.unread, g_unread, sizeof p.unread);
	g_pr = p;
	omcid_oltreq_pretend(&g_pr);
}

static enum omci_result swim_activate(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				      const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	enum omci_result r;
	struct me *other;
	char ver[OMCID_OLTREQ_TEXT], line[360], cw[96];
	u8 shown[OMCID_SWIMAGE_DATA_SIZE];
	int sv = -1, rr = -1;
	u32 committed = img_of(me);
	(void)ctx; (void)req;
	if (!pretend()) {
		r = swim_refuse(img, rsp);
		omcid_oltreq_swdl_step(OMCI_ACT_SW_ACTIVATE, me->instance, "activate", (u8)r, OMCID_LOG_NOTICE,
				       "[omcid] OLT ACTIVATE software image refused (gpon.onu.olt_fw_download is refuse): answer 3");
		return r;
	}
	r = pretend_gate(img, me, rsp);
	if (r != OMCI_MR_OK) {
		omcid_oltreq_swdl_step(OMCI_ACT_SW_ACTIVATE, me->instance, "activate", (u8)r, OMCID_LOG_NOTICE, NULL);
		return r;
	}
	me->data[OMCID_SWIMAGE_OFF_ACTIVE] = 1;
	other = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)(me->instance ^ 1u));
	if (other)
		other->data[OMCID_SWIMAGE_OFF_ACTIVE] = 0;
	mib_data_sync_bump(mib);
	if (keeps_commit()) {
		committed = me->data[OMCID_SWIMAGE_OFF_COMMITTED] == 1 ? img
			    : other && other->data[OMCID_SWIMAGE_OFF_COMMITTED] == 1 ? img ^ 1u
			    : g_pr.valid ? g_pr.committed : (g_boot.committed[1] ? 1u : 0u);
	}
	pretend_make(mib, img, committed);
	if (g_hooks.pretend_save)
		sv = g_hooks.pretend_save(g_hooks.user, &g_pr);
	if (g_hooks.reregister)
		rr = g_hooks.reregister(g_hooks.user, OMCID_SWDL_REREG_DELAY_MS, "the OLT activated a software image");
	memcpy(shown, me->data, sizeof shown);
	swimage_present(me, shown);
	(void)omcid_oltreq_escape(shown + OMCID_SWIMAGE_OFF_VERSION, OMCID_SWIMAGE_VERSION_LEN, ver, sizeof ver);
	if (committed == img)
		snprintf(cw, sizeof cw, "%u running + committed", img);
	else
		snprintf(cw, sizeof cw, "%u running, %u stays committed (as the model's ONT) until the OLT commits", img, committed);
	snprintf(line, sizeof line, "[omcid] OLT ACTIVATE image %u (\"%s\"%s): PRETENDED, nothing installed, real image %u "
		    "runs; ME 7: %s%s; %s", img, ver, (g_olt & (1u << img)) ? ", OLT's" : ", a real slot",
		    g_boot.ractive[1] ? 1u : 0u, cw, sv == 0 ? " (saved)" : " (NOT saved)",
		    rr == 0 ? "re-registering in 10 s" : "NO re-registration started");
	omcid_oltreq_swdl_step(OMCI_ACT_SW_ACTIVATE, me->instance, "activate", OMCI_MR_OK, OMCID_LOG_NOTICE, line);
	put_rsp(rsp, OMCI_MR_OK, 0, 1);
	return OMCI_MR_OK;
}

static enum omci_result swim_commit(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp)
{
	u32 img = img_of(me);
	enum omci_result r;
	struct me *other;
	char line[240];
	int sv = -1;
	(void)ctx; (void)req;
	if (!pretend()) {
		r = swim_refuse(img, rsp);
		omcid_oltreq_swdl_step(OMCI_ACT_SW_COMMIT, me->instance, "commit", (u8)r, OMCID_LOG_NOTICE,
				       "[omcid] OLT COMMIT software image refused (gpon.onu.olt_fw_download is refuse): answer 3");
		return r;
	}
	r = pretend_gate(img, me, rsp);
	if (r != OMCI_MR_OK) {
		omcid_oltreq_swdl_step(OMCI_ACT_SW_COMMIT, me->instance, "commit", (u8)r, OMCID_LOG_NOTICE, NULL);
		return r;
	}
	me->data[OMCID_SWIMAGE_OFF_COMMITTED] = 1;
	other = mib_me_find(mib, OMCID_SWIMAGE_CLASS, (u16)(me->instance ^ 1u));
	if (other)
		other->data[OMCID_SWIMAGE_OFF_COMMITTED] = 0;
	mib_data_sync_bump(mib);
	pretend_make(mib, g_pr.valid ? g_pr.active : (g_boot.active[1] ? 1u : 0u), img);
	if (g_hooks.pretend_save)
		sv = g_hooks.pretend_save(g_hooks.user, &g_pr);
	snprintf(line, sizeof line, "[omcid] OLT COMMIT software image %u: PRETENDED — ME 7 reports it committed%s; the U-Boot "
		    "env is not touched", img, sv == 0 ? " (saved)" : " (NOT saved: until omcid restarts)");
	omcid_oltreq_swdl_step(OMCI_ACT_SW_COMMIT, me->instance, "commit", OMCI_MR_OK, OMCID_LOG_NOTICE, line);
	put_rsp(rsp, OMCI_MR_OK, 0, 1);
	return OMCI_MR_OK;
}

/* ================================================================================ the class + registration */
/* attribute metadata: DATA, src/omcid/me_desc/omcid751_me.json "7" (all R, none W/S) */
static const struct me_attr swimage_attrs[] = {
	{ 1, OMCID_SWIMAGE_VERSION_LEN, OMCID_SWIMAGE_OFF_VERSION,   1, 0, "Version" },
	{ 2, 1,                         OMCID_SWIMAGE_OFF_COMMITTED, 1, 0, "Is committed" },
	{ 3, 1,                         OMCID_SWIMAGE_OFF_ACTIVE,    1, 0, "Is active" },
	{ 4, 1,                         OMCID_SWIMAGE_OFF_VALID,     1, 0, "Is valid" },
};

static void swimage_present(const struct me *me, u8 *data)
{
	const struct omcid_ident *id = omcid_ident_get();
	u32 img = img_of(me);
	if (!id || (me->instance >> 8) || !id->sw_set[img] || (g_olt & (1u << img)))
		return;
	memcpy(data + OMCID_SWIMAGE_OFF_VERSION, id->sw[img], OMCID_SWIMAGE_VERSION_LEN);
}

static int swimage_data_read(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u8 *data)
{
	(void)ctx;
	(void)mib;
	swimage_present(me, data);
	return 0;
}

static enum omci_result swimage_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				    struct omci_rsp *rsp)
{
	struct me tmp = *me;
	swimage_present(me, tmp.data);
	return omci_generic_get(ctx, mib, &tmp, req, rsp);
}

static const struct me_class me_software_image = {
	.class_id = OMCID_SWIMAGE_CLASS, .name = "Software image",
	.attrs = swimage_attrs, .nattr = (u8)ARRAY_LEN(swimage_attrs), .data_size = OMCID_SWIMAGE_DATA_SIZE,
	.init = swimage_init, .init_ex = swimage_init_ex, .data_read = swimage_data_read,
	.actions = {
		[OMCI_ACT_GET]            = swimage_get,
		[OMCI_ACT_SW_DL_START]    = swim_start,
		[OMCI_ACT_SW_DL_SECTION]  = swim_section,
		[OMCI_ACT_SW_DL_END]      = swim_end,
		[OMCI_ACT_SW_ACTIVATE]    = swim_activate,
		[OMCI_ACT_SW_COMMIT]      = swim_commit,
	},
};

static void swimage_reset(struct omci_ctx *ctx)
{
	(void)ctx;
	dl_reset();
}

static const struct me_class *const swimage_classes[] = { &me_software_image };
static const struct omcid_group swimage_group = {
	"swimage", swimage_classes, (u32)ARRAY_LEN(swimage_classes), NULL, 0, swimage_reset
};
OMCID_GROUP(swimage_group);
