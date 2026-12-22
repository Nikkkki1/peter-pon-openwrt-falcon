/* SPDX-License-Identifier: GPL-2.0-only */
/* ponfigurator: About (about.c) — the program's facts, gathered at build time (tools/about_gen.py) */
#ifndef PONF_ABOUT_H
#define PONF_ABOUT_H
#include "ponf.h"

/* the About document: program, version, system, processor, then the generated facts (what, licence, parts, links, vias,
   credits, thanks, licences) — one JSON object and a newline, appended to out */
void about_json(struct buf *out);
/* `ponfigurator about`: the same facts as plain text */
int cmd_about(int argc, char **argv);
/* a board (the detect document's board.id) this program has not been run on as a real unit (tested.h): true, the notice's text
   (its ask follows it: the console's "Tell us how it went: <link>.", the pages' "Tell us how it went on Discord.") */
bool tested_board_note(const char *board_id, char *text, size_t cap, const char **link);
/* a board this program installs on, by the name a person reads ("Huawei MA5671A"); NULL for any other id */
const char *board_display_name(const char *board_id);
/* this build's host, when it has not been run on a real one (tested.h): its one-line note on stderr */
void tested_host_note(void);
#endif
