/* SPDX-License-Identifier: GPL-2.0-only */
/* arena.c — a bump allocator over caller storage (PURE tier): the tools have no heap; scoped use by mark + rewind. */
#include "arena/arena.h"
#include <string.h>
#include "base/base.h"

void arena_init(struct arena *a, void *mem, u32 size)
{
	a->base = mem;
	a->size = size;
	a->used = 0;
	a->high_water = 0;
	a->failed = false;
}

void *arena_alloc(struct arena *a, u32 size, u32 align)
{
	if (align == 0) align = 1;
	if (align & (align - 1)) { a->failed = true; return NULL; }    /* power of two only */
	uintptr_t base = (uintptr_t)a->base;
	uintptr_t cur = base + a->used;
	uintptr_t al = (cur + align - 1) & ~(uintptr_t)(align - 1);
	u32 off = (u32)(al - base);
	if (off < a->used || off > a->size || size > a->size - off) { a->failed = true; return NULL; }
	a->used = off + size;
	if (a->used > a->high_water) a->high_water = a->used;
	return (void *)al;
}

void *arena_zalloc(struct arena *a, u32 size, u32 align)
{
	void *p = arena_alloc(a, size, align);
	if (p) memset(p, 0, size);
	return p;
}

char *arena_strndup(struct arena *a, const char *s, u32 n)
{
	char *p = arena_alloc(a, n + 1, 1);
	if (!p) return NULL;
	memcpy(p, s, n);
	p[n] = 0;
	return p;
}

char *arena_strdup(struct arena *a, const char *s) { return arena_strndup(a, s, (u32)strlen(s)); }

void arena_rewind(struct arena *a, u32 mark)
{
	if (mark <= a->used) a->used = mark;
}
