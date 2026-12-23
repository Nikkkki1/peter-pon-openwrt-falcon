/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: the run's progress (bar.c) — which step runs, how much of it is done, how long it has been still. ONE run at a
 * time, as the engine works on one module at a time, so its state is one, behind a lock: the engine and the transport tell it
 * what happened; the console (a thread of its own) and the pages (the job's status) read it whenever they draw.
 *
 * WHAT IT MAY SAY. The bar moves only by what is done: bytes that went over the connection, blocks the firmware counts, steps
 * that ended. It never goes back, and it is full only when the run has ended well. A step nobody can measure has no figure, only
 * the time it has taken — and what is usual where that was measured (BAR_USUAL_*).
 * STILLNESS. Every byte and every step record is a sign of life; without one for BAR_STILL_S the words say how long. The limits
 * are the transport's own (tr.c names each command's as it starts), so what is announced is what will happen.
 * A STOP asked for by the user is taken only while the run reads (BAR_READING), under the same lock that changes the phase: once
 * a run has said that it writes, no stop reaches it, and one that was asked before is seen before the first write.
 */
#ifndef PONF_BAR_H
#define PONF_BAR_H

#include "ponf.h"

#define BAR_STILL_S 15u             /* no sign of life for this long: said */
/* seconds from the hand-over or the restart until the module answers, measured on MA5671A modules: an upgrade in place (it is
 * written in that time: 82 and 95), a restart of an image that has started before (26 to 29, then the questions that follow) */
#define BAR_USUAL_UPGRADE_S 90u
#define BAR_USUAL_RESTART_S 40u

/* what the run does to the module now: the one fixed line under the bar */
enum bar_phase { BAR_READING, BAR_WRITING, BAR_RESTARTING, BAR_NO_PHASE };
/* what a step is measured by */
enum bar_by { BAR_NONE, BAR_SENT, BAR_GOT, BAR_COUNTED };

void bar_init(void);                              /* once, before any thread */
/* the console's own drawing, for the rest of the program: on a terminal the last line; else a line at each step and at most one
 * every 10 s in it; json: a progress record instead of each of those lines. Every line of a run then goes through bar_say */
void bar_console(bool json);
void bar_say(const char *line);

/* a run begins. text: what it does until its steps are known (bar_prepare changes it) */
void bar_start(enum bar_phase phase, const char *text);
void bar_prepare(const char *text);
/* its steps, in order, each with its share of the bar (bytes, or 1 each); bar_after: one that comes after every bar_add */
__attribute__((format(printf, 3, 4))) void bar_add(const char *id, uint64_t share, const char *fmt, ...);
__attribute__((format(printf, 3, 4))) void bar_after(const char *id, uint64_t share, const char *fmt, ...);
void bar_drop(const char *id);                    /* a step that turned out not to be needed, before it began */
void bar_begin(void);                             /* the steps are known: they are counted from here on */
void bar_step(const char *id);                    /* this step runs now: the ones before it are over (an id not in the list: nothing) */
void bar_done(const char *id);                    /* this step is over */
void bar_phase(enum bar_phase phase);
/* the running step is measured from here on (total 0: not any more); BAR_COUNTED: bar_count says how far it is */
void bar_measure(enum bar_by by, uint64_t total);
void bar_count(uint64_t done);
/* the running step is a wait for the module itself, limit_s at most (usual_s 0: not known) */
void bar_wait(unsigned limit_s, unsigned usual_s);
void bar_end(bool ok);
/* the user asks for the run's end (the pages' button, Ctrl-C on the console): false when it does not only read */
bool bar_ask_stop(void);
bool bar_stopping(void);                          /* it was asked for: the transport starts nothing more but the clean-up */

/* the transport's: a command starts, with its limits (0: none) · bytes went (BAR_SENT, BAR_GOT; BAR_NONE: a sign of life only) */
void bar_command(unsigned limit_ms, unsigned still_ms);
void bar_bytes(enum bar_by by, size_t n);

/* the run as it stands, for the pages and --json: a JSON object, null before the first run */
void bar_json(struct buf *out);

#endif
