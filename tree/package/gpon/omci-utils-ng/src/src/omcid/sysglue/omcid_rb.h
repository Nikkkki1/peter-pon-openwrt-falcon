/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_RB_H
#define OMCID_RB_H
#include <stdbool.h>
#include <stdint.h>
#include "base/base.h"

struct omcid_rb_mark { uint32_t len, depth, first; };

struct omcid_rb_ops {
	void *u;
	void     (*table_open)(void *u, const char *name);     /* name NULL inside an array */
	void     (*table_close)(void *u);
	void     (*array_open)(void *u, const char *name);
	void     (*array_close)(void *u);
	void     (*u32)(void *u, const char *name, uint32_t v);
	void     (*s32)(void *u, const char *name, int32_t v);
	void     (*u64)(void *u, const char *name, uint64_t v);
	void     (*boolean)(void *u, const char *name, bool v);
	void     (*str)(void *u, const char *name, const char *s);
	void     (*hex)(void *u, const char *name, const uint8_t *p, uint32_t n);   /* lowercase hex, no separator */
	void     (*null)(void *u, const char *name);
	uint32_t (*size)(void *u);                              /* bytes of the reply built so far */
	void     (*mark)(void *u, struct omcid_rb_mark *m);
	void     (*rewind)(void *u, const struct omcid_rb_mark *m);
};

static inline void omcid_rb_num(const struct omcid_rb_ops *rb, const char *n, int64_t v)
{
	if (v < 0)
		rb->s32(rb->u, n, (int32_t)v);
	else if (v <= 0xffffffffll)
		rb->u32(rb->u, n, (uint32_t)v);
	else
		rb->u64(rb->u, n, (uint64_t)v);
}
static inline void omcid_rb_unum(const struct omcid_rb_ops *rb, const char *n, uint64_t v)
{
	if (v <= 0xffffffffull)
		rb->u32(rb->u, n, (uint32_t)v);
	else
		rb->u64(rb->u, n, v);
}
static inline void omcid_rb_kstr(const struct omcid_rb_ops *rb, const char *n, const char *s)
{
	if (s && *s)
		rb->str(rb->u, n, s);
	else
		rb->null(rb->u, n);
}

enum {
	OMCID_API_STATUS = 1, OMCID_API_MIB_STATE, OMCID_API_MIB_DUMP, OMCID_API_ME_GET, OMCID_API_CLI,
	OMCID_API_SERVICES,                  /* the Service Map document (omcid_svc.h) */
	OMCID_API_TV,                        /* the TV / multicast overview (omcid_tv.h) */
	OMCID_API_OLT_ASKED,                 /* what the OLT asked and how it was answered (omcid_asked.h) */
	OMCID_API_PROFILE_EXPORT,            /* the applied profile as an export (omcid_profile.h) */
	OMCID_API_PROFILE_RESOLVE,           /* what the OLT would see with a DRAFT of the owner's identity options (ptext:
					      * the draft as JSON, src/common/omng_draft.h) — omcid_profile.h omcid_profile_draft_render */
	OMCID_API_UNIT_CELLS,
	OMCID_API__N
};
#define OMCID_API_CLASSES_MAX 64u
#define OMCID_API_ATTRS_MAX   16u
#define OMCID_API_CURSOR_MAX  40u
#define OMCID_API_PAGE_MIN    4096u
#define OMCID_API_PAGE_MAX    786432u   /* under ubus's 1 MiB message with room for its framing */
#define OMCID_API_PAGE_DEF    262144u
#define OMCID_API_SET_MAX     16384u    /* profile_resolve's draft as JSON text, at most (= omng_draft.h OMNG_DRAFT_TEXT_MAX:
					 * omcid_ubusapi.c asserts it) */

struct omcid_api_req {
	int      kind;                       /* OMCID_API_* */
	uint32_t slot;                       /* the deferred request's handle (omcid_glue_api_send) */
	uint32_t seq;                        /* the slot's request number (the queue's oldest-first order) */
	uint32_t have;                       /* OMCID_AH_* : which optional arguments were given */
	uint32_t cls, inst, interval;        /* me.get: class / instance / interval */
	uint32_t nattrs;                     /* me.get's attrs[] */
	uint32_t attrs[OMCID_API_ATTRS_MAX];
	uint32_t nclasses;                   /* mib.dump's classes[] */
	uint32_t classes[OMCID_API_CLASSES_MAX];
	uint32_t max_bytes;
	bool     values, meta;
	bool     shown;                      /* mib.dump / me.get: the presentation table's SHOWN entities too (default false) */
	char     cursor[OMCID_API_CURSOR_MAX + 1];
	const char *ptext;
	uint32_t ptext_len;
	uint32_t more;
	int      bad;                        /* the glue found a value it could not take (odd hex, too long, ...): the rt side
	                                      * answers {"ok": false, "error": "invalid", "detail": why} */
	char     why[64];
};
enum {
	OMCID_AH_CLS = 0x1, OMCID_AH_INST = 0x2,
	OMCID_AH_ATTRS = 0x20, OMCID_AH_INTERVAL = 0x40, OMCID_AH_CLASSES = 0x80, OMCID_AH_CURSOR = 0x100,
	OMCID_AH_LINE = 0x10000, OMCID_AH_MORE = 0x20000, OMCID_AH_SET = 0x40000,
};

/* the rt side's answer to a full queue ({"ok": false, "error": "busy"}; omcid_ubusapi.c) — called by the glue */
void omcid_api_busy(const struct omcid_rb_ops *rb);

/* the two notifying objects */
enum { OMCID_EV_OBJ_MAIN = 0, OMCID_EV_OBJ_OMCI = 1, OMCID_EV_OBJ_N = 2 };
/* what the glue counts per object (status "events") */
struct omcid_ev_counts { uint32_t sent, dropped, failed, no_subscriber; uint32_t outq_unknown; };

#endif
