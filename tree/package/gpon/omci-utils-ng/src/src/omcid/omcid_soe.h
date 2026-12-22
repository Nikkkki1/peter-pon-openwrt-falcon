/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_SOE_H
#define OMCID_SOE_H
#include "omcid.h"
#include "../common/omng_soe.h"
struct omcid_rb_ops;

struct omcid_soe_hooks {
	void *user;
	bool (*read)(void *user, const char *path, char *out, u32 cap);    /* a file's text (false = none) */
	bool (*write)(void *user, const char *path, const char *text);     /* replace a file whole (temp + rename) */
	u32  (*wall)(void *user);                                          /* unix time */
};
void omcid_soe_hooks_set(const struct omcid_soe_hooks *h);
/* owner: gpon.onu.start_offset as stored; learn: gpon.onu.start_offset_learn's truth (omcid_config.c reads both) */
void omcid_soe_start(const char *owner, bool learn);
void omcid_soe_owner(const char *owner);
void omcid_soe_tick(u32 now_ms);
void omcid_soe_render(const struct omcid_rb_ops *rb);
u32  omcid_soe_writes(void);   /* the record writes since the start (the tests) */

#endif
