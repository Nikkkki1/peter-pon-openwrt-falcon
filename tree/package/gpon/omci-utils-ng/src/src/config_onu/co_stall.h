/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_STALL_H
#define CO_STALL_H

#include "base/base.h"
#include "str/str.h"

#define CO_STALL_TXT "omcid_stall.txt"
#define CO_STALL_TXT1 "omcid_stall.1.txt"
#define CO_STALL_TRACE "omcid_stall.trace"
#define CO_STALL_TRACE1 "omcid_stall.1.trace"

/* an executable mapping of the process (/proc/<pid>/maps) */
#define CS_MAP_MAX 48
struct cs_map {
	unsigned long lo, hi, off;    /* [lo, hi) and the file offset of lo */
	char name[40];                /* the path's last component; "[anon]" for none, "[vdso]"-style names kept */
};
/* One maps line. Returns true when it parsed; *exec = the mapping is CODE: executable and not writable (perms "r-x"; the
 * executable stacks of this uClibc userland are "rwx" and are data), *stack = a "[stack" mapping. m is filled for every
 * parsed line. */
bool cs_map_parse(const char *line, struct cs_map *m, bool *exec, bool *stack);
/* Append "<name>+0x<off>" for address a when it lies in one of the n mappings (false: in none, nothing appended). */
bool cs_addr(strbuf *sb, const struct cs_map *m, u32 n, unsigned long a);

/* the fields of /proc/<pid>/task/<tid>/stat the capture prints (proc(5) numbering) */
struct cs_stat {
	char state;                   /* 3 */
	unsigned long utime, stime;   /* 14, 15: clock ticks */
	int cpu;                      /* 39 */
	unsigned long rtprio, policy; /* 40, 41 */
};
/* Parse a stat line (the comm may hold spaces and ')'; fields are read after the LAST ')'). */
bool cs_stat_parse(const char *line, struct cs_stat *s);

/* /proc/<pid>/task/<tid>/syscall: "<nr> <a1>..<a6> <sp> <pc>", "-1 <sp> <pc>" (blocked outside a syscall) or "running".
 * Returns true with nr/sp/pc for the first two forms, false for "running" or anything else. */
bool cs_syscall_parse(const char *line, long *nr, unsigned long *sp, unsigned long *pc);

/* Append, from the n native words w (a stack read upwards from sp), at most max code addresses (each a word inside one
 * of the nm mappings) as " <name>+0x<off>", 4 per line after `indent`. Returns how many were appended. */
u32 cs_scan(strbuf *sb, const unsigned long *w, u32 n, const struct cs_map *m, u32 nm, u32 max, const char *indent);

/* co_stall_sys.c: write <dir>/omcid_stall.txt about process `pid` read under <root>/proc ("" on the unit) and copy
 * <root><trace> to <dir>/omcid_stall.trace. Returns 0, or -errno when the text file could not be written (the trace copy
 * is best effort: its failure is a line in the text). */
int co_omcid_stall_capture(const char *root, int pid, const char *why, const char *dir, const char *trace);

#endif
