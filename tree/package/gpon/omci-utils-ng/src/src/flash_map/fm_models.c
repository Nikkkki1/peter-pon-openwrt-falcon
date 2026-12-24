/* SPDX-License-Identifier: GPL-2.0-only */
/* fm_models.c — which ONT models of today's settings the firmware in another slot does not have: its model library, read from
 * that slot's root file system (slot_inspect's readers), against the names the settings use. Read-only. */
#define _GNU_SOURCE
#include "fm_models.h"
#include "si.h"
#include "omng_status.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <sys/mman.h>

#define LIB_PATH "/usr/share/omci-ng/personas.json"
#define CARRY 128u                    /* longer than any needle */

struct scan {
	const char *const *names;
	u32 n, have;
	s32 format;
	u32 fill;
	bool first;
	char w[CARRY + 4096];
};

static void look(struct scan *c)
{
	if (c->first) {
		c->first = false;
		static const char k[] = "{\"format\":";
		c->format = c->fill > sizeof k && !memcmp(c->w, k, sizeof k - 1) && c->w[sizeof k - 1] >= '0' && c->w[sizeof k - 1] <= '9' ?
			    c->w[sizeof k - 1] - '0' : -1;
	}
	for (u32 i = 0; i < c->n; i++) {
		char nd[CARRY];
		int l = snprintf(nd, sizeof nd, "\"name\":\"%s\"", c->names[i]);
		if (l > 0 && (u32)l < sizeof nd && memmem(c->w, c->fill, nd, (size_t)l)) c->have |= 1u << i;
	}
	if (c->fill > CARRY) {
		memmove(c->w, c->w + c->fill - CARRY, CARRY);
		c->fill = CARRY;
	}
}

static int sink(void *ctx, const u8 *p, u32 n)
{
	struct scan *c = ctx;
	while (n) {
		u32 k = sizeof c->w - c->fill < n ? sizeof c->w - c->fill : n;
		memcpy(c->w + c->fill, p, k);
		c->fill += k, p += k, n -= k;
		if (c->fill == sizeof c->w) look(c);
	}
	return 0;
}

int fm_library_has(long (*rd)(void *ctx, void *buf, u32 n, u64 off), void *ctx, u32 size, const char *const *names, u32 n,
		   u32 *have, s32 *format)
{
	static struct si s;
	static struct scan c;
	u8 *m = mmap(NULL, SI_MEM_TOTAL, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) return -1;
	struct si_mem mem = { m, m + SI_IN_CAP, m + SI_IN_CAP + SI_OUT_CAP, m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP,
			      m + SI_IN_CAP + SI_OUT_CAP + SI_XZ_CAP + SI_META_CAP, NULL, NULL, 0 };
	struct si_io io = { rd, ctx, size, mono_ms, mono_ms() + 10000 };
	void *fs;
	const struct si_fsops *ops;
	memset(&c, 0, sizeof c);
	c.names = names, c.n = n, c.first = true, c.format = -1;
	si_init(&s, &io, &mem);
	si_uimage_header(&s);
	int r = si_rootfs(&s, &fs, &ops);
	if (!r) r = si_fs_cat(&s, ops, fs, LIB_PATH, sink, &c);
	if (r >= 0) look(&c);
	munmap(m, SI_MEM_TOTAL);
	*have = c.have;
	*format = c.format;
	return r < 0 ? -1 : 0;
}
