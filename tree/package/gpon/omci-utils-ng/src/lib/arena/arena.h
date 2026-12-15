/* SPDX-License-Identifier: GPL-2.0-only */
/* arena.h — a bump allocator over caller-provided storage (PURE: host tests too).
 * Why ours: the tools keep no heap (a fixed footprint, no fragmentation over months of uptime); musl's malloc is a general
 * allocator. No free of single objects; mark + rewind for scoped use. Exhaustion returns NULL and latches `failed` (check
 * once, like strbuf). */
#ifndef LIB_ARENA_H
#define LIB_ARENA_H

#include "base/base.h"

struct arena {
	u8 *base;
	u32 size, used, high_water;
	bool failed;
};
void arena_init(struct arena *a, void *mem, u32 size);
void *arena_alloc(struct arena *a, u32 size, u32 align);
void *arena_zalloc(struct arena *a, u32 size, u32 align);
char *arena_strdup(struct arena *a, const char *s);
char *arena_strndup(struct arena *a, const char *s, u32 n);
static inline u32 arena_mark(const struct arena *a) { return a->used; }
void arena_rewind(struct arena *a, u32 mark);

#endif
