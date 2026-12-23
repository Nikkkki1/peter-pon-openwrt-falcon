/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_laser.c — see omcid_laser.h. PURE: the decision and the wait over struct omcid_laser_ops. */
#include "omcid_laser.h"

static bool starting(int s)
{
	return (s >= OMCID_OPTIC_CONFIG && s <= OMCID_OPTIC_TABLE_CALC) || s == OMCID_OPTIC_CALIBRATE;
}

enum omcid_laser_res omcid_laser_wait(const struct omcid_laser_ops *o, void *u, u32 bound_ms)
{
	if (!o->calibrated(u) || o->line_off(u) || !starting(o->state(u)))
		return OMCID_LASER_NO_WAIT;
	enum omcid_laser_res res = OMCID_LASER_LATE;
	u64 end = o->now_ms() + bound_ms;
	if (o->listen(u) != 0)
		return res;
	/* asked again: a change between the first look and listen() is announced to nobody */
	for (int s = o->state(u);;) {
		if (s == OMCID_OPTIC_RUN) {
			res = OMCID_LASER_WAITED;
			break;
		}
		u64 now = o->now_ms();
		if (s == -2 || now >= end)
			break;
		s = o->next_state(u, (u32)(end - now));
	}
	o->unlisten(u);
	return res;
}
