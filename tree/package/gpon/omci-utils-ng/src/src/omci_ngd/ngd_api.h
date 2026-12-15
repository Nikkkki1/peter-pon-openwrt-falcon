/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef NGD_API_H
#define NGD_API_H

#include "base/base.h"
#include "ngd_ev.h"
#include "ngd_ubus.h"

/* the version of a document text (a, then b: the body and its envelope tail) */
u64 ngd_api_seq(const char *a, u32 an, const char *b, u32 bn);

/* where the announcer sends: the libubus side (ngd_ubus.h ngd_ub_ev_*), or the host test's recorder */
struct ngd_api_evsink {
	void *u;
	bool (*subscribed)(void *u);
	const struct ngd_ub_rb *(*begin)(void *u);
	int (*send)(void *u, const char *type);          /* 0 sent, < 0 not delivered */
};

struct ngd_api_ann {
	bool primed;
	u32 tl_n, al_n, lk_n, os_n;          /* the rings' pushed counts announced up to */
	u32 inv_seq;
	u32 ev;                              /* the last `ev` number used */
	u32 sent, undelivered, lost;         /* events sent / not delivered / ring entries overwritten before their turn */
};

/* Announce what changed since the last call (see the head). inv_seq: the live sampler's current one. */
void ngd_api_announce(struct ngd_api_ann *a, const struct ngd_ev *m, u32 inv_seq, const struct ngd_api_evsink *s);

#endif
