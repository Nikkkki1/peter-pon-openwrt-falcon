/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_SWIMAGE_H
#define OMCID_SWIMAGE_H

#include "omcid.h"
#include "omcid_oltreq.h"
#include "omng_mem.h"     /* the unit's memory floor and reserve */
#include "base/base.h"

#define OMCID_SWIMAGE_CLASS        7u
#define OMCID_SWIMAGE_VERSION_LEN  14u
#define OMCID_SWIMAGE_OFF_VERSION  0u
#define OMCID_SWIMAGE_OFF_COMMITTED 14u
#define OMCID_SWIMAGE_OFF_ACTIVE   15u
#define OMCID_SWIMAGE_OFF_VALID    16u
#define OMCID_SWIMAGE_DATA_SIZE    17u
#define OMCID_SWIMAGE_DEFAULT_VERSION "6BA1896SPE2C05"
#define OMCID_SWIMAGE_TIMEOUT_MS   900000u

/* ================================================================================ the modes */
#define OMCID_SWDL_PRETEND 0u            /* the default (a zeroed configuration) */
#define OMCID_SWDL_REFUSE  1u
void omcid_swimage_mode_set(u32 mode);   /* the daemon, before omci_api_init_seq (the startup's test-mode row reads it) */
u32  omcid_swimage_mode(void);

#define OMCID_SWDL_WINDOW_MAX   0x2010u
#define OMCID_SWDL_SECTION      31u      /* the image bytes of one baseline Download Section (content[1..31]) */
#define OMCID_SWDL_IMAGE_MIN    64u
#define OMCID_SWDL_MEM_MARGIN_KB 2048u
#define OMCID_SWDL_MEM_ADMIT_KB (OMNG_MEM_FLOOR_KB + OMCID_SWDL_MEM_MARGIN_KB)
#define OMCID_SWDL_MEM_DROP_KB  OMNG_MEM_FLOOR_KB
#define OMCID_SWDL_MEM_POLL_MS  1000u
#define OMCID_SWDL_REREG_DELAY_MS 10000u

#ifndef OMCI_RESULT_NO_REPLY
#define OMCI_RESULT_NO_REPLY ((enum omci_result)0x100)
#endif

struct omcid_swimage_hooks {
	void *user;
	long (*proc_mtd)(void *user, char *buf, u32 cap);
	int  (*test_mode)(void *user, bool on);
	long (*dl_window)(void *user, u8 *buf, u32 cap);       /* the bytes of /proc/driver/onu/gpe_omci_dl_data, < 0 = error */
	long (*mem_kb)(void *user);                            /* MemAvailable in kB, < 0 unknown */
	long (*mem_yield)(void *user, u32 kb);                 /* ask the logger to give back kb kB of its history
	                                                          first (omng_yield.h; bounded: OMNG_YIELD_WAIT_MS): the kB it gave
	                                                          back, < 0 no logger / no answer. NULL = never asked */
	int  (*cap_begin)(void *user, u32 size);               /* a new capture (replaces any kept image): 0 ok */
	int  (*cap_write)(void *user, const u8 *p, u32 n);     /* append: 0 ok */
	int  (*cap_end)(void *user, bool keep, char *path, u32 cap);   /* keep: the file stays (its path), else removed */
	int  (*cap_drop)(void *user);                          /* remove the COMPLETE capture file: 0, -ENOENT it was gone */
	long (*cap_read)(void *user, u32 off, u8 *buf, u32 n); /* READ the complete kept capture (n bytes at off; the count, < 0
	                                                          error): reader 2's fallback when the stream could not decide,
	                                                          omcid_fwver.h — never a write */
	int  (*pretend_load)(void *user, struct omcid_swdl_pretend *p);         /* 0 = one was read */
	int  (*pretend_save)(void *user, const struct omcid_swdl_pretend *p);   /* NULL p = remove it */
	int  (*reregister)(void *user, u32 delay_ms, const char *why);
	int  (*boot_id)(void *user, u8 out[16]);
};
void omcid_swimage_hooks_set(const struct omcid_swimage_hooks *h);   /* copied; NULL clears */

int  omcid_swimage_boot_read(void);
/* the snapshot taken again (and the pretence re-read) — the in-process re-registration standing in for a restart */
int  omcid_swimage_reboot_read(void);
/* the snapshot of one image (0/1): version (14 B), committed, active, valid — false if img > 1 */
bool omcid_swimage_boot_values(u32 img, u8 version[OMCID_SWIMAGE_VERSION_LEN], u8 *committed, u8 *active, u8 *valid);
/* the REAL boot values (no pretence laid over), for the tests and the document */
bool omcid_swimage_real_values(u32 img, u8 version[OMCID_SWIMAGE_VERSION_LEN], u8 *committed, u8 *active, u8 *valid);
u32  omcid_swimage_running_from_mtd(const char *text);
/* the download progress of one image (0/1), for the test and a status reader: state 0 idle / 1 downloading / 3 stored, the
 * section bytes counted, and the image size the Start announced. false if img > 1. */
bool omcid_swimage_dl_state(u32 img, u32 *state, u32 *bytes, u32 *size);
/* the newest download's record (the document's sw_download) */
void omcid_swimage_dl_status(struct omcid_swdl_status *st);
/* (forgetting the pretence is rpcd's luci.gpon olt_fw_forget: it removes OMCID_SWDL_STATE_PATH and, when asked, restarts
 * omcid — the next start reports the real images; omcid itself writes the file only at an Activate / Commit) */
void omcid_swimage_test_mode_note(bool on, int rc);
u32  omcid_swimage_crc_update(u32 crc, const u8 *p, u32 n);
/* omcid's loop calls it on every pass with CLOCK_MONOTONIC ms. It ends a download whose 15-minute timer has run out, and
 * it is the memory rule's PRESSURE RELEASE (above): it reads MemAvailable at most every OMCID_SWDL_MEM_POLL_MS, and only
 * while a capture file exists */
void omcid_swimage_tick(u64 now_ms);
void omcid_swimage_owner_version(struct mib *mib, const u8 *v, u32 n);
/* tests: drop the snapshot, the hooks, the download state and the pretence; the mode back to PRETEND */
void omcid_swimage_config_reset(void);

/* the daemon's file seams + the OLT-requests record's hooks (omcid_sys_swdl.c, MIPS only): fills h's dl_window, mem_kb,
 * cap_*, pretend_* and sets the record's log / publish / wall-clock hooks */
void omcid_sys_swdl_hooks(struct omcid_swimage_hooks *h, s32 pid);
/* the last write of olt_requests.json failed: the daemon's document tick publishes it again (omcid_oltreq_publish) */
bool omcid_sys_oltreq_due(void);

#endif /* OMCID_SWIMAGE_H */
