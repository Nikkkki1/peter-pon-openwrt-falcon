/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_rows.h"
#include "omcid_oltreq.h"   /* omcid_oltreq_log: a syslog line (and nothing else) */
#include "omcid_persona.h"  /* a refused growth marks the RESOURCE REFUSAL's cause */
#include "omng_mem.h"       /* OMNG_MEM_FLOOR_KB */
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static long (*g_mem_kb)(void *user);
static void *g_mem_user;
static u64 g_mapped;
static u32 g_refused;

void omcid_rows_mem_set(long (*mem_kb)(void *user), void *user)
{
	g_mem_kb = mem_kb;
	g_mem_user = user;
}

u64 omcid_rows_mapped(void) { return g_mapped; }
u32 omcid_rows_refused(void) { return g_refused; }

static u32 page_bytes(void)
{
	long ps = sysconf(_SC_PAGESIZE);
	return ps > 0 && ps <= (1L << 20) ? (u32)ps : 4096u;
}

/* floor: the memory rule refused (else the mapping itself failed) */
static int refuse(struct omcid_rows *r, const char *what, u64 growth, long kb, bool floor)
{
	g_refused++;
	omcid_resource_mark(OMCID_RES_MEMORY);   /* the OLT's write could not fit (omcid_persona.h) */
	if (!r->warned) {
		r->warned = true;
		if (floor)
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] %s: refused — %llu more bytes would leave the unit under its "
					 "memory floor (MemAvailable %ld kB, floor %u kB); the OLT's request fails until memory is free",
					 what ? what : "table", (unsigned long long)growth, kb, OMNG_MEM_FLOOR_KB);
		else
			omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] %s: refused — %llu more bytes could not be mapped",
					 what ? what : "table", (unsigned long long)growth);
	}
	return OMCID_ROWS_ERR_MEM;
}

int omcid_rows_fit(struct omcid_rows *r, u32 need, const char *what)
{
	u64 want, pg = page_bytes(), growth;
	void *p;
	long kb;
	if (need <= r->bytes)
		return 0;
	want = (u64)r->bytes * 2u;
	if (want < need)
		want = need;
	want = (want + pg - 1u) / pg * pg;
	if (want > 0x7fffffffu)
		return refuse(r, what, want - r->bytes, -1, false);
	growth = want - r->bytes;
	kb = g_mem_kb ? g_mem_kb(g_mem_user) : -1;
	if (kb >= 0 && (u64)kb * 1024u < (u64)OMNG_MEM_FLOOR_KB * 1024u + growth)
		return refuse(r, what, growth, kb, true);
	p = mmap(NULL, (size_t)want, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED)
		return refuse(r, what, growth, kb, false);
	if (r->p) {
		memcpy(p, r->p, r->bytes);
		(void)munmap(r->p, r->bytes);
	}
	r->p = p;
	r->bytes = (u32)want;
	r->warned = false;
	g_mapped += growth;
	return 0;
}

void omcid_rows_free(struct omcid_rows *r)
{
	if (r->p) {
		(void)munmap(r->p, r->bytes);
		g_mapped -= r->bytes;
	}
	r->p = NULL;
	r->bytes = 0;
}
