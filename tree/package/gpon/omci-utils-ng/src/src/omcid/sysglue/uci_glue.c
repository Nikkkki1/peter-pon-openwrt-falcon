/* SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <uci.h>
#include "omcid_glue.h"

/* `uci get` output for a found element (the CLI's uci_show_value with quoting off and the option's list joined by " ";
 * a section answers its type): s written at `at`, cut to cap - 1 (out stays NUL-terminated); returns the position after s as
 * if nothing were cut, so the caller's total is the value's full length and a value longer than out shows as >= cap */
static long put(char *out, uint32_t cap, uint32_t at, const char *s)
{
	size_t n = strlen(s), w = n;
	if (at < cap) {
		if (w > cap - 1u - at)
			w = cap - 1u - at;
		memcpy(out + at, s, w);
		out[at + w] = 0;
	}
	return (long)(at + n);
}

static struct uci_context *g_batch;      /* the batch's context (NULL until its first read) */
static unsigned g_batch_depth;

void omcid_glue_uci_batch_begin(void)
{
	g_batch_depth++;
}

void omcid_glue_uci_batch_end(void)
{
	if (!g_batch_depth || --g_batch_depth)
		return;
	if (g_batch)
		uci_free_context(g_batch);
	g_batch = NULL;
}

long omcid_glue_uci_get(const char *path, char *out, uint32_t cap)
{
	struct uci_context *c;
	struct uci_ptr p;
	char buf[256];
	long n = -1;
	if (!cap)
		return -1;
	out[0] = 0;
	if (strlen(path) >= sizeof buf)
		return -1;
	strcpy(buf, path);   /* uci_lookup_ptr writes into its string */
	if (g_batch_depth && !g_batch)
		g_batch = uci_alloc_context();
	c = g_batch_depth ? g_batch : uci_alloc_context();
	if (!c)
		return -1;
	if (uci_lookup_ptr(c, &p, buf, true) == UCI_OK && (p.flags & UCI_LOOKUP_COMPLETE)) {
		if (p.o && p.o->type == UCI_TYPE_STRING) {
			n = put(out, cap, 0, p.o->v.string);
		} else if (p.o && p.o->type == UCI_TYPE_LIST) {
			struct uci_element *e;
			uint32_t at = 0;
			n = 0;
			uci_foreach_element(&p.o->v.list, e) {
				if (at)
					at = (uint32_t)put(out, cap, at, " ");
				at = (uint32_t)put(out, cap, at, e->name);
			}
			n = (long)at;
		} else if (!p.option && p.s) {
			n = put(out, cap, 0, p.s->type);
		}
	}
	if (!g_batch_depth)
		uci_free_context(c);
	return n;
}

/* a gpon package without the section 'onu', which holds the identity, is no configuration (config_onu's rule, co_sys.c pkg_usable) */
static int pkg_no_onu(struct uci_context *c, const char *pkg, struct uci_package *p)
{
	return !strcmp(pkg, "gpon") && !uci_lookup_section(c, p, "onu");
}

int omcid_glue_uci_pkg_ok(const char *pkg)
{
	struct uci_context *c = uci_alloc_context();
	struct uci_package *p = NULL;
	int ok;
	if (!c)
		return -1;
	ok = uci_load(c, pkg, &p) == UCI_OK && p && !pkg_no_onu(c, pkg, p);
	uci_free_context(c);
	return ok ? 0 : -1;
}

int omcid_glue_uci_pkg_err(const char *pkg, char *why, uint32_t cap)
{
	char path[128];
	struct uci_context *c;
	struct uci_package *p = NULL;
	char *s = NULL;
	int ok, no_onu;
	if (cap)
		why[0] = 0;
	if (snprintf(path, sizeof path, "/etc/config/%s", pkg) >= (int)sizeof path)
		return -1;
	if (access(path, F_OK) != 0) {
		if (cap)
			snprintf(why, cap, "the file is missing");
		return 1;
	}
	c = uci_alloc_context();
	if (!c) {
		if (cap)
			snprintf(why, cap, "no memory to read it");
		return -1;
	}
	ok = uci_load(c, pkg, &p) == UCI_OK && p;
	if (!ok) {
		uci_get_errorstr(c, &s, NULL);
		if (cap)
			snprintf(why, cap, "%s", s ? s : "it does not load");
		free(s);
	}
	no_onu = ok && pkg_no_onu(c, pkg, p);
	if (no_onu && cap)
		snprintf(why, cap, "%s", uci_list_empty(&p->sections) ? "the file is empty" : "it has no section 'onu'");
	uci_free_context(c);
	return no_onu ? 2 : ok ? 0 : -1;
}
