/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the pages' jobs (jobs.c) — a backup or a set-up in a thread, its progress polled.
 */
#ifndef PONF_JOBS_H
#define PONF_JOBS_H

#include "ponf.h"

enum { JOB_BACKUP = 1, JOB_SETUP, JOB_INSTALL_PLAN, JOB_INSTALL_RUN };
struct su_values;
/* start one: its id, or -1 when a job runs already. release (a backup): the board script's backup from that release (NULL: the
 * plain one). v (set-up): the values move into the job (the caller's struct is spent) */
int jobs_start(int kind, const char *address, const char *login, const char *password, const char *folder,
	       const char *release, const struct su_values *v, bool show);
bool jobs_busy(void);
/* the install's plan (its session kept for the confirmation unless dry_run or refused): its id, or -1 busy */
int jobs_install_plan(const char *address, const char *login, const char *password, const char *release, const char *backup,
		      bool dry_run, const char *where, const char *start, bool no_carry, const char *lang,
		      const char *switch_to);
/* the confirmation of plan job `plan`: the run's id; -1 busy, -2 no such plan to confirm (refused, a dry run, or another job
 * came in between) */
int jobs_install_confirm(int plan);
/* job id asked to end while it only reads (bar.h): false when it does not run, or writes */
bool jobs_stop(int id);
/* before the program ends: a job that only reads is stopped and waited for (a few seconds), so that it cleans up behind itself */
void jobs_quit(void);
/* {"id","kind","state":"running|done","rc","error","live":{"steps":[…]},"bar":{…},"progress":[…],"confirmable","result":…}:
 * 0, or -1 no such job */
int jobs_status(int id, struct buf *out);

#endif
