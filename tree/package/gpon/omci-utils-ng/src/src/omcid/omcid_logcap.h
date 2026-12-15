/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_LOGCAP_H
#define OMCID_LOGCAP_H
#include "omcid.h"
#include "base/base.h"
#include <stdio.h>
#include <unistd.h>

#define OMCID_LOG_CAP    65536u
#define OMCID_LOG_PATH_MAX 256u

struct omcid_logcap_ops {
	int  (*open_trunc)(void *user, const char *path);   /* a write-only, O_APPEND, O_TRUNC, created fd, or a negative errno */
	long (*write)(void *user, int fd, const void *p, u32 n);
	int  (*rename)(void *user, const char *from, const char *to);   /* 0 or < 0 */
	int  (*truncate)(void *user, int fd);                /* the file emptied: 0 or < 0 */
	void (*close)(void *user, int fd);
	void *user;
};

struct omcid_logcap {
	const struct omcid_logcap_ops *ops;
	int fd;                     /* -1 = no file */
	u32 bytes;                  /* in the current generation */
	u32 cap;
	u32 rotations;              /* generations started since open (renames + in-place restarts) */
	char path[OMCID_LOG_PATH_MAX];
	char old[OMCID_LOG_PATH_MAX + 2];   /* <path>.1 */
};

/* open (or reopen at another path: the previous fd closed only once the new one is open); 0, or a negative errno (the old file
 * kept) */
int  omcid_logcap_open(struct omcid_logcap *l, const struct omcid_logcap_ops *ops, const char *path, u32 cap);
/* one line (no newline in it: one is added); nothing when no file is open */
void omcid_logcap_line(struct omcid_logcap *l, const char *line);
void omcid_logcap_close(struct omcid_logcap *l);

#endif
