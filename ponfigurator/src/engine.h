/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the engine — what both faces (the console verbs and the pages) call. Each call connects, does its one job and
 * disconnects; nothing is kept between calls but what the caller keeps. A long call reports its steps through a progress
 * callback (the console prints them, the pages' job keeps them for the page to poll). No step ever names an identity value.
 */
#ifndef PONF_ENGINE_H
#define PONF_ENGINE_H

#include "ponf.h"

#define ENGINE_TIMEOUT_MS 15000u            /* the connection and the login */

struct progress {
	void (*fn)(void *ctx, const char *line);
	void *ctx;
	/* optional: a structured event for the pages, kind "step" (json: the script's step record). How far the run is goes to its
	 * bar (bar.h), not through here */
	void (*event)(void *ctx, const char *kind, const char *json);
};
__attribute__((format(printf, 2, 3))) void progress_say(const struct progress *p, const char *fmt, ...);
void progress_event(const struct progress *p, const char *kind, const char *json);

/* what the probe found, for a call that goes on after it */
struct probe_view {
	char verdict[16], board[16], board_verdict[16], layout[16], running[16], family[16], revision[32];
};
struct transport;
struct facts;
/* the message of a run the user stopped while it only read (bar.h). folder: the backup folder, NULL none; complete: every copy of
 * the backup is in it */
void stopped_words(const char *folder, bool complete, char *err, size_t errlen);
/* connect and probe, the connection left open for the caller: RC_OK, or RC_FAIL (err) */
int engine_open(struct transport *t, struct facts *f, const char *address, const char *login, const char *password,
		struct buf *json, struct buf *text, struct probe_view *v, char *err, size_t errlen);

/* detect: connect, run the probe, evaluate. json / text = the document and the console summary. Returns RC_OK (a document was
 * made: the verdict is inside it) or RC_FAIL (err says why; nothing was written: the probe only reads) */
int engine_detect(const char *address, const char *login, const char *password, struct buf *json, struct buf *text,
		  char *err, size_t errlen);

/* backup (backup.c): every flash partition into folder (it must be new or empty), each read ONCE and proven by the md5 the
 * module computed over the bytes it sent; the folder as the board scripts' PC helpers write it (NAME.bin, MD5SUMS,
 * SHA256SUMS, manifest.txt), so their restore and compare take it; ponfigurator.log beside the files. RC_OK / RC_REFUSED (the
 * folder is not empty, or the flash map cannot be read: nothing was read) / RC_FAIL (err: the module was only read) */
int engine_backup(const char *address, const char *login, const char *password, const char *folder,
		  const struct progress *p, struct buf *result, char *err, size_t errlen);

/* the same on an open connection (the facts and view of its probe) */
int backup_on(struct transport *t, const struct facts *f, const struct probe_view *v, const char *address, const char *folder,
	      const struct progress *p, struct buf *result, char *err, size_t errlen);
/* the board's PC helper's own protocol (g010sa_pc.sh / pmg3000_pc.sh backup), driven by the script's machine records: the script
 * (its proven text) sent to /tmp, its `backup` (its lines are manifest.txt; its backup record names the partitions, their md5,
 * how each is kept and where the copies go back), its `read NAME` of each (the read record's md5 of the bytes sent, compared),
 * each copy uploaded back and its `verify-backup NAME` (its end record: verified) — the proof its convert needs in the same
 * start. script = "g010sa.sh" | "pmg3000.sh" */
int backup_helper(struct transport *t, const char *script, const struct buf *text, const char *folder, const struct progress *p,
		  struct buf *result, char *err, size_t errlen);

/* the pages (gui.c): serve on 127.0.0.1 until asked to stop. port 0 = a free one; open = start the browser */
int gui_serve(unsigned short port, bool open);

#endif
