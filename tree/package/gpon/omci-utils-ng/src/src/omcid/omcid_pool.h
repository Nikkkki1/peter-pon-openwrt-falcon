/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_POOL_H
#define OMCID_POOL_H
#include "omcid_rows.h"
#include "base/base.h"
#include <stddef.h>

struct omcid_pool {
	void *base;              /* the static first part (nbase elements), NULL = none */
	u32 nbase;
	u32 esize;               /* element size in bytes */
	u32 per;                 /* elements per grown chunk; 0 = 16 KiB worth (at least 4) */
	u32 used_off;            /* offset of the element's `bool used` */
	const char *what;        /* the name in the refusal's log line */
	struct omcid_rows dir;   /* the grown chunks: struct omcid_rows[nchunk] */
	u32 nchunk;
};

/* a pool over a file-static array ARR of TYPE whose held flag is USED */
#define OMCID_POOL_OVER(arr, type, used, name) \
	{ .base = (arr), .nbase = (u32)(sizeof (arr) / sizeof (arr)[0]), .esize = (u32)sizeof(type), .per = 0, \
	  .used_off = (u32)offsetof(type, used), .what = (name) }
/* a pool with no base (the owner keeps its own first part, e.g. inside a struct) */
#define OMCID_POOL_CHUNKS(type, used, name) \
	{ .base = NULL, .nbase = 0, .esize = (u32)sizeof(type), .per = 0, .used_off = (u32)offsetof(type, used), .what = (name) }

u32   omcid_pool_cap(const struct omcid_pool *p);                 /* elements addressable now: nbase + nchunk * per */
void *omcid_pool_at(const struct omcid_pool *p, u32 i);           /* element i, NULL when i >= cap */
int   omcid_pool_grow(struct omcid_pool *p);                      /* one more chunk (all unused): 0, or -4 (refused) */
void *omcid_pool_take(struct omcid_pool *p, u32 *idx);
int   omcid_pool_index(const struct omcid_pool *p, const void *e);  /* the index of an element pointer, -1 = not one */
void  omcid_pool_trim(struct omcid_pool *p);                      /* trailing grown chunks with no used element given back */
void  omcid_pool_release(struct omcid_pool *p);                   /* every grown chunk given back (the base is untouched) */
u32   omcid_pool_chunks(const struct omcid_pool *p);              /* grown chunks held now (tests, the state audit) */

static inline bool omcid_pool_used(const struct omcid_pool *p, const void *e)
{
	return *(const bool *)(const void *)((const u8 *)e + p->used_off);
}

#endif
