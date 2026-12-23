/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_laser.h — the PON line is enabled only once the laser's start-up calibration is over.
 *
 * mod_optic calibrates for over three seconds after the bring-up's optic step — the laser's levels in the state TABLE_CALC, then
 * its measurement path in CALIBRATE — and switches the laser driver on when it enters its RUN state. omcid now starts right after the bring-up, so it can be ready before that. A line
 * enabled then answers the OLT's first requests with no light, and an OLT that orders another power level in its first message
 * (Upstream_Overhead) starts a second calibration on top of the one still running. So the start waits for RUN: on the
 * driver's own event, at most OMCID_LASER_BOUND_MS, then enables the line anyway and says so.
 * It waits ONLY while the driver is on its way there (CONFIG, TABLE_INIT, TABLE_CALC, CALIBRATE): never on a module without a calibration of its own, never with the line
 * switched off (gpon.onu.line), never when the laser runs already (an omcid started again), and a re-registration does not come
 * here at all (the line is enabled already: omci_api_start_resume). */
#ifndef OMCID_LASER_H
#define OMCID_LASER_H

#include "base/base.h"

#define OMCID_LASER_BOUND_MS 5000u
#define OMCID_OPTIC_CONFIG 2
#define OMCID_OPTIC_TABLE_CALC 4
#define OMCID_OPTIC_CALIBRATE 8
#define OMCID_OPTIC_RUN 9

struct omcid_laser_ops {
	bool (*calibrated)(void *u);           /* the module's own laser calibration was found on its flash */
	bool (*line_off)(void *u);             /* the driver keeps the line down (its parameter pon_line) */
	int  (*state)(void *u);                /* the optic driver's state now; < 0 = not known */
	int  (*listen)(void *u);               /* from now on the driver's state changes reach next_state; 0 = yes */
	int  (*next_state)(void *u, u32 ms);   /* waits at most ms: a state the driver announced; -1 none; -2 it cannot be told */
	void (*unlisten)(void *u);
	u64  (*now_ms)(void);
};

enum omcid_laser_res { OMCID_LASER_NO_WAIT = 0, OMCID_LASER_WAITED, OMCID_LASER_LATE };

/* PURE */
enum omcid_laser_res omcid_laser_wait(const struct omcid_laser_ops *o, void *u, u32 bound_ms);

/* on the module (omcid_sys_laser.c): called by the daemon's struct omcid_run.before_line */
struct omci_ctx;
enum omcid_laser_res omcid_sys_laser_wait(struct omci_ctx *ctx);
/* the driver keeps the PON line down (mod_onu's parameter pon_line reads "off"): 1 yes · 0 no · -1 a driver without it */
int omcid_sys_line_off(void);

#endif
