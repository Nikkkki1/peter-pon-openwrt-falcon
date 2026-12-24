/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * A RE-REGISTRATION (omcid's reload, omcid's start after a restart or a crash) switches the line off and reads that back
 * (omng_line_leave); its caller switches it on again. It never announces itself: the line is back about half a second later, and an
 * OLT that was told the ONU leaves takes longer to let it in again.
 *
 * A RESTART leaves the line alone until its very end: the services stop with the traffic running, and the driver itself says
 * goodbye right before the reset (mod_onu's module parameter dying_gasp: Dying_Gasp, then the line off). Whether it does is the
 * ONT model's or the owner's setting (omcid_persona.h `dying_gasp`: on without a model and for every model whose maker's software
 * announces a restart). omcid hands that decision to the driver at its start and with every change (omng_line_goodbye).
 */
#ifndef OMNG_LINE_H
#define OMNG_LINE_H

#include "base/base.h"

#define OMNG_LINE_FIO_LINE_ENABLE_SET 0x80040107u      /* u32 in */
#define OMNG_LINE_FIO_LINE_ENABLE_GET 0x40040108u      /* u32 out */
#define OMNG_LINE_DYING_GASP_NO_PERSONA true          /* without a model a restart is announced */

struct omng_line_ops {
	/* one typed driver call: the driver's errorcode (0 = OK) or a negative errno. in/out through buf (len bytes). */
	int (*ioctl)(void *user, u32 req, void *buf, u32 len);
	void *user;
};

struct omng_line_res {
	bool line_asked;       /* the line was switched off by this call */
	bool line_off;         /* ... and reads back off */
	int rc;                /* 0 = done; < 0 = a driver call failed */
};

/* the line off, and read back off. Returns res->rc */
int omng_line_leave(const struct omng_line_ops *ops, struct omng_line_res *res);

/* AN UPGRADE OVER THE RUNNING VERSION, AND A RESTART, are no leave either: the line stays in O5 until the reset at their end. What
 * omcid set up in the driver (GEM ports, bridges, VLAN rules, forwarding) needs nobody to go on working, so with a note that one of
 * the two is going on omcid ends without taking it down: the traffic runs while the services stop and the flash is written. The
 * note is written by /sbin/sysupgrade right before the hand-over, and by the last stop script of a shutdown (/etc/init.d/umount).
 * txt/len = the note (OMNG_UPGRADE_NOTE), uptime_s = now. true only when it was written within the last OMNG_LINE_UPGRADE_NOTE_S
 * seconds: the stop of any other time (a refused upgrade whose note was left behind, a restart of omcid) tears down as always. PURE. */
#define OMNG_LINE_UPGRADE_NOTE_S 20u
bool omng_line_upgrade_near(const char *txt, long len, u32 uptime_s);

#if defined(__mips__)
/* the decision handed to the driver (OMNG_GOODBYE_PARAM), when it changed since the last call; a driver without the parameter: nothing */
void omng_line_goodbye(bool on);
#endif

#endif
