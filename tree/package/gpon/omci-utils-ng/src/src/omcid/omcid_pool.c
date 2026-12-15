/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_pool.h"
#include <string.h>

static u32 per_of(const struct omcid_pool *p)
{
	u32 n;
	if (p->per)
		return p->per;
	n = p->esize ? 16384u / p->esize : 4u;
	return n < 4u ? 4u : n;
}

static struct omcid_rows *chunk(const struct omcid_pool *p, u32 c)
{
	return (struct omcid_rows *)p->dir.p + c;
}

u32 omcid_pool_cap(const struct omcid_pool *p)
{
	return p->nbase + p->nchunk * per_of(p);
}

u32 omcid_pool_chunks(const struct omcid_pool *p)
{
	return p->nchunk;
}

void *omcid_pool_at(const struct omcid_pool *p, u32 i)
{
	u32 per;
	if (i < p->nbase)
		return (u8 *)p->base + (size_t)i * p->esize;
	i -= p->nbase;
	per = per_of(p);
	if (i / per >= p->nchunk)
		return NULL;
	return (u8 *)chunk(p, i / per)->p + (size_t)(i % per) * p->esize;
}

int omcid_pool_grow(struct omcid_pool *p)
{
	struct omcid_rows *c;
	u32 per = per_of(p);
	/* the directory first (it may move: only this file reads it), then the chunk; a refused chunk leaves the directory one
	 * slot larger than used — harmless, the next growth reuses it */
	if (omcid_rows_fit(&p->dir, (p->nchunk + 1u) * (u32)sizeof(struct omcid_rows), p->what) != 0)
		return OMCID_ROWS_ERR_MEM;
	c = chunk(p, p->nchunk);
	memset(c, 0, sizeof *c);
	if (omcid_rows_fit(c, per * p->esize, p->what) != 0)
		return OMCID_ROWS_ERR_MEM;
	memset(c->p, 0, c->bytes);   /* a fresh anonymous mapping is zero already; a mapping is never recycled here */
	p->nchunk++;
	return 0;
}

void *omcid_pool_take(struct omcid_pool *p, u32 *idx)
{
	u32 cap = omcid_pool_cap(p);
	for (u32 i = 0; i < cap; i++) {
		void *e = omcid_pool_at(p, i);
		if (!omcid_pool_used(p, e)) {
			if (idx)
				*idx = i;
			return e;
		}
	}
	if (omcid_pool_grow(p) != 0)
		return NULL;
	if (idx)
		*idx = cap;
	return omcid_pool_at(p, cap);
}

int omcid_pool_index(const struct omcid_pool *p, const void *e)
{
	const u8 *q = e;
	u32 per = per_of(p);
	if (p->nbase && q >= (const u8 *)p->base && q < (const u8 *)p->base + (size_t)p->nbase * p->esize) {
		size_t off = (size_t)(q - (const u8 *)p->base);
		return off % p->esize ? -1 : (int)(off / p->esize);
	}
	for (u32 c = 0; c < p->nchunk; c++) {
		const u8 *b = chunk(p, c)->p;
		if (q >= b && q < b + (size_t)per * p->esize) {
			size_t off = (size_t)(q - b);
			return off % p->esize ? -1 : (int)(p->nbase + c * per + off / p->esize);
		}
	}
	return -1;
}

void omcid_pool_trim(struct omcid_pool *p)
{
	u32 per = per_of(p);
	while (p->nchunk) {
		struct omcid_rows *c = chunk(p, p->nchunk - 1u);
		for (u32 i = 0; i < per; i++)
			if (omcid_pool_used(p, (u8 *)c->p + (size_t)i * p->esize))
				return;
		omcid_rows_free(c);
		p->nchunk--;
	}
	omcid_rows_free(&p->dir);   /* no chunk left: the directory goes too */
}

void omcid_pool_release(struct omcid_pool *p)
{
	while (p->nchunk) {
		omcid_rows_free(chunk(p, p->nchunk - 1u));
		p->nchunk--;
	}
	omcid_rows_free(&p->dir);
}
