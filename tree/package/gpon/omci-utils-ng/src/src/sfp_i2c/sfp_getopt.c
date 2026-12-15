/* SPDX-License-Identifier: GPL-2.0-only */
#include "sfp_getopt.h"
#include "base/base.h"

static void emit(struct sfp_getopt *g, const char *a, const char *b, const char *c, const char *d)
{
	if (!g->err) return;
	const char *parts[4] = { a, b, c, d };
	char line[512];
	u32 n = 0;
	for (int i = 0; i < 4; i++)
		for (const char *p = parts[i]; p && *p && n < sizeof line - 1; p++) line[n++] = *p;
	g->err(g->ctx, line, n);
}

static bool streq_n(const char *a, const char *b, u32 n)
{
	for (u32 i = 0; i < n; i++) if (a[i] != b[i]) return false;
	return true;
}
static u32 slen(const char *s) { u32 n = 0; while (s[n]) n++; return n; }

/* glibc exchange(): swap [first_nonopt, last_nonopt) with [last_nonopt, optind) */
static void exchange(struct sfp_getopt *g, char **argv)
{
	int bottom = g->first_nonopt, middle = g->last_nonopt, top = g->optind;
	while (top > middle && middle > bottom) {
		if (top - middle > middle - bottom) {
			int len = middle - bottom;
			for (int i = 0; i < len; i++) {
				char *t = argv[bottom + i];
				argv[bottom + i] = argv[top - (middle - bottom) + i];
				argv[top - (middle - bottom) + i] = t;
			}
			top -= len;
		} else {
			int len = top - middle;
			for (int i = 0; i < len; i++) {
				char *t = argv[bottom + i];
				argv[bottom + i] = argv[middle + i];
				argv[middle + i] = t;
			}
			bottom += len;
		}
	}
	g->first_nonopt += (g->optind - g->last_nonopt);
	g->last_nonopt = g->optind;
}

void sfp_getopt_init(struct sfp_getopt *g, bool posixly_correct)
{
	g->optind = 1;
	g->optarg = 0;
	g->nextchar = 0;
	g->first_nonopt = g->last_nonopt = 1;
	g->require_order = posixly_correct;
	g->posixly = posixly_correct;
}

int sfp_getopt_long(struct sfp_getopt *g, int argc, char **argv, const char *optstring,
		    const struct sfp_option *longopts)
{
	g->optarg = 0;
	if (!g->nextchar || !*g->nextchar) {
		if (g->last_nonopt > g->optind) g->last_nonopt = g->optind;
		if (g->first_nonopt > g->optind) g->first_nonopt = g->optind;
		if (!g->require_order) {
			if (g->first_nonopt != g->last_nonopt && g->last_nonopt != g->optind) exchange(g, argv);
			else if (g->last_nonopt != g->optind) g->first_nonopt = g->optind;
			while (g->optind < argc && (argv[g->optind][0] != '-' || argv[g->optind][1] == 0)) g->optind++;
			g->last_nonopt = g->optind;
		}
		if (g->optind != argc && argv[g->optind][0] == '-' && argv[g->optind][1] == '-' && !argv[g->optind][2]) {
			g->optind++;
			if (g->first_nonopt != g->last_nonopt && g->last_nonopt != g->optind) exchange(g, argv);
			else if (g->first_nonopt == g->last_nonopt) g->first_nonopt = g->optind;
			g->last_nonopt = argc;
			g->optind = argc;
		}
		if (g->optind == argc) {
			if (g->first_nonopt != g->last_nonopt) g->optind = g->first_nonopt;
			return -1;
		}
		if (argv[g->optind][0] != '-' || argv[g->optind][1] == 0) {
			if (g->require_order) return -1;
			g->optarg = argv[g->optind++];
			return 1;
		}
		g->nextchar = argv[g->optind] + 1 + (longopts && argv[g->optind][1] == '-');
	}

	if (longopts && argv[g->optind][1] == '-') {
		char *nameend = g->nextchar;
		while (*nameend && *nameend != '=') nameend++;
		u32 nlen = (u32)(nameend - g->nextchar);
		const struct sfp_option *pfound = 0;
		bool exact = false, ambig = false;
		int indfound = -1;
		for (int i = 0; longopts[i].name; i++) {
			const struct sfp_option *p = &longopts[i];
			if (!streq_n(p->name, g->nextchar, nlen)) continue;
			if (nlen == slen(p->name)) { pfound = p; indfound = i; exact = true; break; }
			if (!pfound) { pfound = p; indfound = i; }
			else if (pfound->has_arg != p->has_arg || pfound->val != p->val) ambig = true;
		}
		if (ambig && !exact) {
			emit(g, argv[0], ": option `", argv[g->optind], "' is ambiguous\n");
			g->nextchar += slen(g->nextchar);
			g->optind++;
			return '?';
		}
		if (pfound) {
			(void)indfound;
			g->optind++;
			if (*nameend) {
				if (pfound->has_arg) g->optarg = nameend + 1;
				else {
					emit(g, argv[0], ": option `--", pfound->name, "' doesn't allow an argument\n");
					g->nextchar += slen(g->nextchar);
					return '?';
				}
			} else if (pfound->has_arg == 1) {
				if (g->optind < argc) g->optarg = argv[g->optind++];
				else {
					emit(g, argv[0], ": option `", argv[g->optind - 1], "' requires an argument\n");
					g->nextchar += slen(g->nextchar);
					return optstring[0] == ':' ? ':' : '?';
				}
			}
			g->nextchar += slen(g->nextchar);
			return pfound->val;
		}
		emit(g, argv[0], ": unrecognized option `--", g->nextchar, "'\n");
		g->nextchar = (char *)"";
		g->optind++;
		return '?';
	}

	char c = *g->nextchar++;
	const char *temp = 0;
	for (const char *o = optstring; *o; o++) if (*o == c) { temp = o; break; }
	if (!*g->nextchar) ++g->optind;
	if (!temp || c == ':') {
		char cs[2] = { c, 0 };
		emit(g, argv[0], g->posixly ? ": illegal option -- " : ": invalid option -- ", cs, "\n");
		return '?';
	}
	if (temp[1] == ':') {
		if (temp[2] == ':') {
			if (*g->nextchar) { g->optarg = g->nextchar; g->optind++; }
			g->nextchar = 0;
		} else {
			if (*g->nextchar) { g->optarg = g->nextchar; g->optind++; }
			else if (g->optind == argc) {
				char cs[2] = { c, 0 };
				emit(g, argv[0], ": option requires an argument -- ", cs, "\n");
				c = optstring[0] == ':' ? ':' : '?';
			} else g->optarg = argv[g->optind++];
			g->nextchar = 0;
		}
	}
	return (unsigned char)c;
}
