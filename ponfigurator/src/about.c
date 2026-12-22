// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: About — what the program is, what it is made of, its links, the people the project thanks, its licences.
 * Every fact but the version and the system it was built for comes from build/gen/about_data.h, which tools/about_gen.py
 * writes at build time from the files that own them (the firmware's About page for the people and the Discord address,
 * omci-utils-ng's package Makefile for the repository, SOURCES.txt for the libraries, the licence files that travel with
 * the programs). GET /api/about serves it to the pages; `ponfigurator about` prints it.
 */
#include "ponf.h"
#include "about.h"
#include "json/json.h"
#include "tested.h"
#include "about_data.h"
#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#define BUILT_SYSTEM "Windows"
#elif defined(__APPLE__)
#define BUILT_SYSTEM "macOS"
#elif defined(__linux__)
#define BUILT_SYSTEM "Linux"
#else
#define BUILT_SYSTEM "an unnamed system"
#endif
#if defined(__x86_64__)
#define BUILT_CPU "x86-64"
#elif defined(__aarch64__)
#define BUILT_CPU "ARM64"
#else
#define BUILT_CPU "an unnamed processor"
#endif
/* this build's id in tested.h's host list */
#if defined(_WIN32) && defined(__x86_64__)
#define BUILT_HOST "windows-x86_64"
#elif defined(__APPLE__) && defined(__aarch64__)
#define BUILT_HOST "macos-arm64"
#elif defined(__APPLE__) && defined(__x86_64__)
#define BUILT_HOST "macos-x86_64"
#elif defined(__linux__) && defined(__x86_64__)
#define BUILT_HOST "linux-x86_64"
#else
#define BUILT_HOST "other"
#endif

/* ---------------------------------------------------------------------------------------------------- run on the real thing */
struct named { const char *id, *name, *computer; };
struct board { const char *id, *name; };
static const struct board BOARDS[] = { PONF_BOARD_NAMES { NULL, NULL } };
static const struct named HOSTS[] = { PONF_HOST_NAMES { NULL, NULL, NULL } };
static const char *const TESTED_BOARDS[] = { PONF_TESTED_BOARDS NULL };
static const char *const TESTED_HOSTS[] = { PONF_TESTED_HOSTS NULL };

static bool listed(const char *const *list, const char *id)
{
	for (; *list; list++)
		if (!strcmp(*list, id))
			return true;
	return false;
}

/* this build's host when it has not been run on a real one: {system, computer}; NULL when it has (or it is not one of ours) */
static const struct named *host_untested(void)
{
	for (const struct named *h = HOSTS; h->id; h++)
		if (!strcmp(h->id, BUILT_HOST))
			return listed(TESTED_HOSTS, h->id) ? NULL : h;
	return NULL;
}

/* the project's Discord address, from the About facts (the firmware's About page, at build) */
static const char *discord(void)
{
	static char d[200];
	if (!d[0])
		jv_get_str(jv_at(ponf_about, ponf_about + sizeof ponf_about - 1), "links.discord", d, sizeof d);
	return d;
}

bool tested_board_note(const char *board_id, char *text, size_t cap, const char **link)
{
	text[0] = 0;
	*link = discord();
	for (const struct board *b = BOARDS; b->id; b++)
		if (board_id && !strcmp(b->id, board_id)) {
			if (listed(TESTED_BOARDS, b->id))
				return false;
			snprintf(text, cap, "This program has not yet been tested on a real %s. The installation itself is done by the "
				 "release's script, as when it is run by hand.", b->name);
			return true;
		}
	return false;
}

const char *board_display_name(const char *board_id)
{
	for (const struct board *b = BOARDS; b->id; b++)
		if (board_id && !strcmp(b->id, board_id))
			return b->name;
	return NULL;
}

void tested_host_note(void)
{
	const struct named *h = host_untested();
	if (h)
		fprintf(stderr, "Note: this %s build has not yet been tested on a real %s.\n", h->name, h->computer);
}

void about_json(struct buf *out)
{
	const struct named *h = host_untested();
	buf_adds(out, "{\"program\":\"" PONF_NAME "\",\"version\":\"" PONF_VERSION "\",\"system\":\"" BUILT_SYSTEM
		 "\",\"processor\":\"" BUILT_CPU "\",\"host_untested\":");
	if (h)
		buf_printf(out, "{\"system\":\"%s\",\"computer\":\"%s\"},", h->name, h->computer);
	else
		buf_adds(out, "null,");
	buf_add(out, ponf_about + 1, sizeof ponf_about - 2);   /* the generated object, its opening brace dropped */
	buf_adds(out, "\n");
}

static void pr(struct jv d, const char *path, const char *fmt)
{
	char s[1200] = "";
	jv_get_str(d, path, s, sizeof s);
	printf(fmt, s);
}

int cmd_about(int argc, char **argv)
{
	if (argc) {
		say("about: no argument is taken (%s)", argv[0]);
		return RC_USAGE;
	}
	struct jv d = jv_at(ponf_about, ponf_about + sizeof ponf_about - 1), parts, x;
	struct jit it;
	char lic[64] = "";
	jv_get_str(d, "licence", lic, sizeof lic);
	const struct named *h = host_untested();
	printf(PONF_NAME " " PONF_VERSION ", built for " BUILT_SYSTEM " on " BUILT_CPU "%s%s%s\n", h ? " — not yet tested on a real " : "",
	       h ? h->computer : "", h ? "." : "");
	pr(d, "what", "%s\n\nWhat it is made of:\n");
	printf("  %-20s this program — %s\n", PONF_NAME " " PONF_VERSION, lic);
	if (jv_get(d, "parts", &parts) && jit_start(parts, &it))
		while (jit_next(&it, NULL, &x)) {
			char n[64] = "", v[32] = "", l[80] = "", r[300] = "", nv[100];
			jv_get_str(x, "name", n, sizeof n);
			jv_get_str(x, "version", v, sizeof v);
			jv_get_str(x, "licence", l, sizeof l);
			jv_get_str(x, "role", r, sizeof r);
			snprintf(nv, sizeof nv, "%s %s", n, v);
			printf("  %-20s %s%s%s\n", nv, l, r[0] ? " — " : "", r);
		}
	printf("  Every write to a module is made by the release's own scripts or by the module's firmware, never by this program.\n"
	       "\nLinks:\n");
	pr(d, "links.repo", "  Source code        %s\n");
	pr(d, "links.issues", "  Report a problem   %s\n");
	pr(d, "links.discord", "  Discord            %s\n");
	printf("\nLicence: " PONF_NAME " is free software under %s. The libraries keep their own licences; their full texts are\n"
	       "on the About page (" PONF_NAME " gui).\n", lic);
	return RC_OK;
}
