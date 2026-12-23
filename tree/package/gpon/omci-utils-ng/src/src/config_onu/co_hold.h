/* SPDX-License-Identifier: GPL-2.0-only */
/* co_hold.h — the PON line held down since the start: the module's settings could not be used, or the owner's delay before
 * registering (gpon.onu.failsafe_delay) runs. While a record of either is there, co_knob_line keeps the line down whatever the
 * settings say. omcid runs meanwhile, because the LAN port works only with it.
 *
 * THE SETTINGS.
 * /etc/config/gpon that does not load (a mistake in a hand edit), is missing, or has no section 'onu' (empty; zeros after a write
 * that a full flash or a power cut ended; one of these that got another section since) says nothing about the owner's identity, so nothing may reach the operator's network from it. The LAN
 * port works only once omcid runs, so omcid is started all the same, on the shipped defaults, and mod_onu keeps the line down
 * (its parameter pon_line, co_knobs.c co_knob_line): SSH and the web interface answer, the PON stays silent. The settings that
 * load again are applied by the next `config_onu reload`, which lets the line go once omcid took them.
 * The record (OMNG_LINE_HOLD_SETTINGS, RAM) is there exactly while the line is held: one line "<state>\t<line>\t<why>". */
#ifndef CO_HOLD_H
#define CO_HOLD_H

#include "base/base.h"

#define CO_HOLD_MISSING "the file is missing"
#define CO_HOLD_EMPTY "the file is empty"

struct co_hold {
	char state[12];    /* "unread": the settings cannot be used · "restart": they load again, but only a start applies them */
	int  line;         /* unread: the line of the file the parser stopped at; 0 = not a parse error */
	char why[200];     /* unread: the parser's reason, or what is wrong with the file (never its text) · restart: the options only a start reads, or what failed */
};
bool co_hold_get(struct co_hold *h);                               /* false = the line is not held (h may be NULL) */
void co_hold_set(const char *state, int line, const char *why);
void co_hold_clear(void);
/* can /etc/config/gpon not be used? true: the record says why (h filled, may be NULL) */
bool co_hold_settings_bad(struct co_hold *h);
/* the same as a sentence part: "line 12 is not valid (too many arguments)" · "the file is missing" */
void co_hold_text(const struct co_hold *h, char *out, size_t cap);

/* THE DELAY (OMNG_LINE_HOLD_FAILSAFE, RAM; omcid.sh sets it at the start's first omcid and a second procd instance waits it out:
 * config_onu.c cmd_failsafe). At least CO_FAILSAFE_MIN_S: omcid does not wait for the laser's calibration on a line that is held, and
 * it is over by then. */
#define CO_FAILSAFE_MIN_S 5u
u64  co_failsafe_until(void);              /* the uptime in ms at which it ends, 0 = none runs (a record past its time holds nothing) */
bool co_failsafe_set(u64 until_ms);
void co_failsafe_clear(void);
bool co_line_held(void);                   /* either */

#endif
