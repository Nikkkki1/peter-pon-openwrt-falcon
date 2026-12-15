/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_LINE_H
#define OMNG_LINE_H

#include "base/base.h"

#define OMNG_LINE_FIO_LINE_ENABLE_SET 0x80040107u      /* u32 in */
#define OMNG_LINE_FIO_LINE_ENABLE_GET 0x40040108u      /* u32 out */
#define OMNG_LINE_FIO_PLOAM_STATE_GET 0x400c0604u      /* {curr, previous, elapsed_ms} */
#define OMNG_LINE_FIO_GTC_STATUS_GET  0x402c0304u      /* 44 B; onu_id = word 7 */
#define OMNG_LINE_FIO_GTC_PLOAM_SEND  0x800d030du      /* 13 B: msg[12] (byte 0 = ONU-ID, byte 1 = message id), repeat */
#define OMNG_LINE_GTC_STATUS_SIZE 44u
#define OMNG_LINE_ONU_ID_OFF 28u
#define OMNG_LINE_PLOAM_DYING_GASP 0x03u               /* G.984.3 upstream message id */
#define OMNG_LINE_DG_REPEAT 3u
#define OMNG_LINE_DG_GRACE_MS 1000u                    /* ~1 s before the line goes off (the same test) */
#define OMNG_LINE_DYING_GASP_NO_PERSONA true          /* no persona / no published decision: a reboot announces */

enum omng_line_why { OMNG_LINE_REREGISTER = 0, OMNG_LINE_REBOOT = 1, OMNG_LINE_UPGRADE = 2 };

/* what became of one leave's Dying_Gasp (the status documents' word: omng_line_dg_word) */
enum omng_line_dg {
	OMNG_LINE_DG_OFF = 0,          /* "off": not wanted (a re-registration; a reboot under a persona whose OEM sends none) */
	OMNG_LINE_DG_SENT,             /* "sent": the driver took it */
	OMNG_LINE_DG_NOT_O5,           /* "not_in_o5": the ONU was not registered (it would never reach the OLT) */
	OMNG_LINE_DG_NO_ONU_ID,        /* "no_onu_id": O5, but no ONU-ID (254 / 255) */
	OMNG_LINE_DG_NO_STATE,         /* "state_unreadable": the PLOAM state or the GTC status could not be read */
	OMNG_LINE_DG_SEND_FAILED,      /* "send_failed": the driver refused the send */
};

struct omng_line_ops {
	/* one typed driver call: the driver's errorcode (0 = OK) or a negative errno. in/out through buf (len bytes). */
	int (*ioctl)(void *user, u32 req, void *buf, u32 len);
	void (*sleep_ms)(void *user, u32 ms);
	void *user;
};

struct omng_line_res {
	s8 o_state;            /* the PLOAM state read first (0-7), -1 unknown (read only when a Dying_Gasp is wanted) */
	s16 onu_id;            /* the ONU-ID the Dying_Gasp carried, -1 none sent */
	bool gasp_sent;        /* FIO_GTC_PLOAM_SEND answered 0 */
	u8 dg;                 /* enum omng_line_dg */
	bool line_asked;       /* the line was switched off by this call */
	bool line_off;         /* ... and reads back off */
	int rc;                /* 0 = what was asked was done; < 0 = a driver call failed (the last such) */
};

const char *omng_line_why_name(enum omng_line_why why);
const char *omng_line_dg_word(u8 dg);   /* "off" · "sent" · "not_in_o5" · "no_onu_id" · "state_unreadable" · "send_failed" */
const char *omng_line_dg_text(u8 dg);   /* the same in plain words for a log line ("" for "off": nothing to say) */

/* The leave. Returns res->rc. dying_gasp is the persona's decision; a re-registration ignores it (never announced). Never sleeps
 * unless a Dying_Gasp was sent. */
int omng_line_leave(const struct omng_line_ops *ops, enum omng_line_why why, bool dying_gasp, struct omng_line_res *res);

#define OMNG_LINE_DOC_NO_ROW (-1)
#define OMNG_LINE_DOC_BAD    (-2)
int omng_line_doc_dying_gasp(const char *doc, u32 len);

#if defined(__mips__)
/* the decision for a program outside omcid: the document at path (omng_status.h OMNG_PERSONA_DOC on the unit) read whole, in a
 * static buffer of the document's bound (OMNG_PERSONA_DOC_MAX: touched at a reboot alone); no decision (no file, unreadable,
 * larger than its bound, not whole, not omcid's, no row) = OMNG_LINE_DYING_GASP_NO_PERSONA, and *why (may be NULL) the reason in
 * plain words for the caller's one log line — NULL when the document decided */
bool omng_line_dying_gasp_wanted(const char *path, const char **why);

/* The same on a /dev/onu0 of its own (a reboot / sysupgrade: the caller holds no handle). With dying_gasp false and a reboot
 * or upgrade it opens nothing (nothing to do; res->dg "off"). who names the caller in the one syslog line written when it
 * acted. res (may be NULL) = the outcome, for the caller's own record (omng_reboot.c: the kernel log). */
int omng_line_leave_dev(const char *who, enum omng_line_why why, bool dying_gasp, struct omng_line_res *res);
#endif

#endif
