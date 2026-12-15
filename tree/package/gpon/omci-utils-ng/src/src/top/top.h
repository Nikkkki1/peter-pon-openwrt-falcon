/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_TOP_H
#define OMNG_TOP_H

#include "base/base.h"

#define TOP_FIO_GPE_CAPABILITY_GET 0x401c0461u   /* _IOR, 28 B — gtop device_open */
#define TOP_FIO_GPE_SCE_STATUS_GET 0x401c0440u
#define TOP_FIO_ONU_TEST_MODE_SET  0x8020010bu   /* _IOW, 32 B — Ctrl-V / Ctrl-B: "raw_mode=1" / "raw_mode=0" */
#define TOP_FIO_ONU_COUNTERS_RESET 0x8004010eu   /* _IOW, 4 B — Ctrl-R: BE32(1) */

#define TOP_PROC_MAX_BYTES 25000000u
#define TOP_PROC_MAX_LINES 25000u
#define TOP_PROC_MORE      "... more data available"

struct top_ctx;

struct top_group {
	u32 prefix;             /* 0 = top-level (key shown in -h); else a sub-key group (name-only in -h) */
	u32 key;                /* the single-char key for a 1-char `-g` match (prefix-0 rows only) */
	const char *name;       /* the display name ("Page: <name>"), and the strcmp target for a long `-g` */
	const char *proc;       /* non-NULL: a /proc/driver/<dev>/<proc> dump; NULL: a formatted group */
	int (*fmt)(const struct top_ctx *c, int fd);
	void (*enter)(const struct top_ctx *c);
	void (*leave)(const struct top_ctx *c);
};

struct top_ctx {
	const char *dev;                /* "/dev/onu0" or "/dev/optic0" */
	const char *procdir;            /* "/proc/driver/onu" or "/proc/driver/optic" */
	const struct top_group *groups;
	int ngroups;
	int (*open_check)(struct top_ctx *c);           /* after open(): gtop's CAPABILITY_GET into cap[]; != 0 = failed */
	int (*activity_check)(const struct top_ctx *c, int fd); /* before each page's fetch; != 0 = failed, its message
	                                                 * already written to fd (the caller adds "activity check failed") */
	int (*custom_key)(const struct top_ctx *c, int key); /* a key the dispatcher does not know: 0 = handled */
	const char *open_fail_msg;      /* the open()-failure stderr line (DATA per tool) */
	const char *cap_fail_msg;       /* the open_check-failure stderr line (gtop only) */
	u32 delay_ms;                   /* interactive refresh period (vendor default 1000; -d/--delay overrides). 0 at
	                                 * init -> top_main seeds 1000. The status line shows "Delay: %ums". */
	int fd;                         /* open device fd */
	unsigned char cap[28];          /* the open_check (gtop CAPABILITY_GET) reply, retained for the GPE-capability /
	                                 * FW-status groups that read it instead of issuing their own fetch (DATA) */
};

int gtop_iocmd(int fd, u32 req, void *data, u32 len);

/* The whole program: parse argv, open the device, dispatch -h/-v/batch. Returns the process exit code
 * (0 in every observed path; a device-open failure returns 1). dname is the sim's record tag ("onu"/"optic"). */
int top_main(struct top_ctx *c, int argc, char **argv);

/* The Help page's body: the keys of the live display, then every group of the table in two columns ("<key>" or
 * "<prefix>-<key>", name). gtop's Help group prints it, the live display shows it for '?'. */
void top_help_body(const struct top_ctx *c, int fd);

int otop_fmt_status(const struct top_ctx *c, int outfd);   /* status (1) — src/otop/otop_status.c */
int otop_fmt_config(const struct top_ctx *c, int outfd);   /* configuration — src/otop/otop_config.c */
int otop_fmt_range(const struct top_ctx *c, int outfd);    /* range settings — src/otop/otop_range.c */
int otop_fmt_monitor(const struct top_ctx *c, int outfd);  /* monitor calibr. — src/otop/otop_monitor.c */
int otop_fmt_fusing(const struct top_ctx *c, int outfd);   /* fusing registers — src/otop/otop_fusing.c */
int otop_fmt_alarms(const struct top_ctx *c, int outfd);   /* alarms — src/otop/otop_alarms.c */

int gtop_fmt_gtc_alarms(const struct top_ctx *c, int outfd);   /* GTC alarms — src/gtop/gtop_fmt.c */
int gtop_fmt_gtc_counters(const struct top_ctx *c, int outfd); /* GTC counters — src/gtop/gtop_fmt.c */
int gtop_fmt_gpe_capability(const struct top_ctx *c, int outfd); /* GPE capability — src/gtop/gtop_fmt.c */
int gtop_fmt_config(const struct top_ctx *c, int outfd);
/* the remaining 10 formatted gtop groups, src/gtop/gtop_fmt.c */
int gtop_fmt_help(const struct top_ctx *c, int outfd);          /* Help (?) — fixed key legend + group table */
int gtop_fmt_status(const struct top_ctx *c, int outfd);        /* Status (a) — 10 fixed fields + per-GEM rows */
int gtop_fmt_alloc_id(const struct top_ctx *c, int outfd);      /* Alloc ID (f) — 32 rows (zeroed _IOWR input) */
int gtop_fmt_bridge_port(const struct top_ctx *c, int outfd);   /* Bridge port counter (s) — 32 rows, 64-bit */
int gtop_fmt_upstream_flow(const struct top_ctx *c, int outfd); /* Upstream flow (u) — header + per-GEM rows */
int gtop_fmt_fw_perfmeter(const struct top_ctx *c, int outfd);  /* FW perfmeter (x) — the sampler's two lines */
void gtop_fw_perfmeter_enter(const struct top_ctx *c);
void gtop_fw_perfmeter_leave(const struct top_ctx *c);
int gtop_fmt_bwm_trace(const struct top_ctx *c, int outfd);     /* BWM trace (tb) — 2 _IOR + 21 lines */
int gtop_fmt_fw_detailed(const struct top_ctx *c, int outfd);   /* FW detailed status (td) — per-entity 10-line blocks */
int gtop_fmt_meter(const struct top_ctx *c, int outfd);         /* Meter (te) — 256 meters, 2D _IOWR loop */
int gtop_fmt_fw_status(const struct top_ctx *c, int outfd);     /* FW status (ts) — header + per-PE rows */

#endif
