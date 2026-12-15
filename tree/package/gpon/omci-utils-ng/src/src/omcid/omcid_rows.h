/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_ROWS_H
#define OMCID_ROWS_H
#include "base/base.h"

#define OMCID_ROWS_ERR_MEM (-4)

struct omcid_rows {
	void *p;        /* the mapping, NULL = none */
	u32 bytes;      /* its size (a whole number of pages), 0 = none */
	bool warned;    /* a refusal of this table was logged; cleared by its next successful growth */
};

/* r->bytes >= need afterwards (the contents kept, r->p possibly moved) -> 0; refused by the memory rule or by mmap -> -4,
 * r unchanged. what = the table's name for the refusal's log line ("ME 309 0x0101 DACL"). */
int  omcid_rows_fit(struct omcid_rows *r, u32 need, const char *what);
void omcid_rows_free(struct omcid_rows *r);   /* the mapping given back; r empty (NULL-safe, idempotent) */

/* the MemAvailable reader (kB, < 0 = unknown); NULL = none (every growth admitted) */
void omcid_rows_mem_set(long (*mem_kb)(void *user), void *user);

/* the store's totals (the tests; the state audit): bytes mapped now, growths refused since the start */
u64  omcid_rows_mapped(void);
u32  omcid_rows_refused(void);

#endif
