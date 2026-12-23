/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ponfigurator: WHAT HAS BEEN RUN ON THE REAL THING — the one home of it. The program supports every board and host below; where
 * one has not been run as a real unit (a board) or a real computer (a host), it says so (about.c: the plan's notice, the
 * console's note, the About lead, the Connect page's line), and the README's "Tested" section is generated from this file
 * (tools/tested_gen.py). When a report arrives, the edit is adding the id to PONF_TESTED_BOARDS or PONF_TESTED_HOSTS and its
 * note to PONF_TESTED_NOTES (what it was run on, as the README says it; every id listed has one).
 * Read by C (about.c) and by tools/tested_gen.py and tools/about_gen.py: keep each list one #define line of quoted ids.
 */
#ifndef PONF_TESTED_H
#define PONF_TESTED_H

/* the boards this program installs on: the detect document's board.id, and the name a person reads */
#define PONF_BOARD_NAMES { "sps", "Huawei MA5671A" }, { "cig", "Nokia G-010S-A" }, { "tw", "Zyxel PMG3000-D20B" },
/* the host systems the programs are built for: id, the system's name, and the computer a person runs it on */
#define PONF_HOST_NAMES { "linux-x86_64", "Linux", "Linux PC" }, { "windows-x86_64", "Windows", "Windows PC" }, \
	{ "macos-x86_64", "macOS", "Mac" }, { "macos-arm64", "macOS", "Mac" },

/* RUN ON THE REAL THING (a build may set these on its command line: the tests build such variants) */
#ifndef PONF_TESTED_BOARDS
#define PONF_TESTED_BOARDS "sps", "cig",
#endif
#ifndef PONF_TESTED_HOSTS
#define PONF_TESTED_HOSTS "linux-x86_64", "windows-x86_64",
#endif
/* what each was run on: id, the README's words (tools/tested_gen.py reads it; the program does not) */
#define PONF_TESTED_NOTES { "sps", "a real module: upgrade in place, the other image, both images, the image switch, set-up, and a " \
	"cross-flash from the vendor's firmware line" }, { "cig", "an installation on a real module, by a user, in ten minutes" }, \
	{ "linux-x86_64", "a PC" }, \
	{ "windows-x86_64", "Windows 11 in a virtual machine: detect and an installation on a real module" },

#endif
