/* SPDX-License-Identifier: GPL-2.0-only */
/* si_xz.c — the vendored xz-embedded decoders (src/slot_inspect/xz-embedded, 0BSD), compiled as ONE translation unit of
 * slot_inspect so the upstream files stay byte-identical: the tree's strict warnings are relaxed for them only.
 * Their kmalloc/vmalloc (xz_config.h) is si_xz_alloc: a bump allocator over si->mem.xz (SI_XZ_CAP); nothing is freed —
 * slot_inspect allocates each decoder once per run. */
#include "si.h"

static struct si *xz_owner;

void si_xz_bind(struct si *s)
{
	xz_owner = s;
}

void *si_xz_alloc(size_t n);
void *si_xz_alloc(size_t n)
{
	struct si *s = xz_owner;
	if (!s) return NULL;
	u32 at = (s->xz_used + 15u) & ~15u;
	if (n > SI_XZ_CAP || at > SI_XZ_CAP - (u32)n) return NULL;     /* xz_dec_*_alloc returns NULL -> reported */
	s->xz_used = at + (u32)n;
	return s->mem.xz + at;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-prototypes"
#pragma GCC diagnostic ignored "-Wstrict-prototypes"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#include "xz-embedded/xz_dec_stream.c"
#include "xz-embedded/xz_dec_lzma2.c"
#include "base/base.h"
#pragma GCC diagnostic pop
