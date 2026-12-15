/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_logcap.h"
#include "base/base.h"
#include <string.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

static void put(struct omcid_logcap *l, const char *line)
{
	char buf[OMCID_LOG_PATH_MAX + 320];
	u32 n = (u32)strlcpy(buf, line, sizeof buf - 1);
	if (n > sizeof buf - 2)
		n = sizeof buf - 2;
	buf[n++] = '\n';
	if (l->ops->write(l->ops->user, l->fd, buf, n) > 0)
		l->bytes += n;
}

/* a new generation: <path> -> <path>.1 and a fresh <path>; else (either step failed) the file emptied in place */
static void rotate(struct omcid_logcap *l)
{
	char note[OMCID_LOG_PATH_MAX + 96];
	const struct omcid_logcap_ops *o = l->ops;
	l->rotations++;
	if (o->rename(o->user, l->path, l->old) == 0) {
		int fd = o->open_trunc(o->user, l->path);
		if (fd >= 0) {
			o->close(o->user, l->fd);
			l->fd = fd;
			l->bytes = 0;
			snprintf(note, sizeof note, "[omcid] the earlier log lines are in %s (each file holds at most %u KiB)",
				    l->old, l->cap / 1024u);
			put(l, note);
			return;
		}
		(void)o->rename(o->user, l->old, l->path);   /* the open failed: the file keeps its name, emptied below */
	}
	(void)o->truncate(o->user, l->fd);
	l->bytes = 0;
	snprintf(note, sizeof note, "[omcid] the log was emptied: it reached its size limit (%u KiB)", l->cap / 1024u);
	put(l, note);
}

int omcid_logcap_open(struct omcid_logcap *l, const struct omcid_logcap_ops *ops, const char *path, u32 cap)
{
	int fd;
	if (!path || !path[0] || !ops)
		return -EINVAL;
	if (strlen(path) >= OMCID_LOG_PATH_MAX)
		return -ENAMETOOLONG;
	fd = ops->open_trunc(ops->user, path);
	if (fd < 0)
		return fd;
	if (l->ops && l->fd >= 0)
		l->ops->close(l->ops->user, l->fd);
	l->ops = ops;
	l->fd = fd;
	l->bytes = 0;
	l->cap = cap < 1024u ? 1024u : cap;
	l->rotations = 0;
	strlcpy(l->path, path, sizeof l->path);
	snprintf(l->old, sizeof l->old, "%s.1", path);
	return 0;
}

void omcid_logcap_line(struct omcid_logcap *l, const char *line)
{
	u32 n;
	if (!l->ops || l->fd < 0)
		return;
	n = (u32)strlen(line) + 1u;
	if (l->bytes && l->bytes + n > l->cap)
		rotate(l);
	put(l, line);
}

void omcid_logcap_close(struct omcid_logcap *l)
{
	if (l->ops && l->fd >= 0)
		l->ops->close(l->ops->user, l->fd);
	l->fd = -1;
}
