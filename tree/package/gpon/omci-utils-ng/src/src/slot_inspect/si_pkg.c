/* SPDX-License-Identifier: GPL-2.0-only */
/* si_pkg.c — the package database of an image, names + versions only, streamed line by line (no whole-file buffer).
 *   apk  (/lib/apk/db/installed, our image): records separated by a blank line; "P:<name>", "V:<version>".
 *   opkg (/usr/lib/opkg/status, older OpenWrt): records separated by a blank line; "Package: <name>",
 *        "Version: <version>", "Status: <want> <flag> <state>" — a record with a Status is listed only when its state is
 *        "installed" (opkg keeps removed packages' records as "... not-installed").
 * Every other line (file lists, checksums, dependencies) is skipped; a line longer than the buffer is ignored whole
 * (a name or version never is that long: 255 bytes). Over SI_MAX_PKGS packages or the arena: packages_truncated. PURE. */
#include "si.h"
#include "str/str.h"
#include "arena/arena.h"
#include <string.h>

void si_pkg_begin(struct si_pkgparse *p, struct si *s, bool opkg)
{
	memset(p, 0, sizeof *p);
	p->s = s;
	p->opkg = opkg;
	s->npkgs = 0;
	s->pkgs = arena_alloc(&s->arena, SI_MAX_PKGS * (u32)sizeof *s->pkgs, 8);
	if (!s->pkgs) p->full = true;
}

static void commit(struct si_pkgparse *p)
{
	struct si *s = p->s;
	if (p->name && !p->full && (!p->opkg || !p->has_status || p->installed)) {
		if (s->npkgs >= SI_MAX_PKGS) {
			p->full = true;
			si_error(s, "packages_truncated");
		} else {
			s->pkgs[s->npkgs].name = p->name;
			s->pkgs[s->npkgs].version = p->version ? p->version : "";
			s->npkgs++;
		}
	}
	p->name = p->version = NULL;
	p->installed = p->has_status = false;
}

static const char *keep(struct si_pkgparse *p, const char *v)
{
	while (*v == ' ' || *v == '\t') v++;
	u32 n = (u32)strlen(v);
	while (n && (v[n - 1] == ' ' || v[n - 1] == '\t' || v[n - 1] == '\r')) n--;
	char *c = arena_strndup(&p->s->arena, v, n);
	if (!c && !p->full) {
		p->full = true;
		si_error(p->s, "packages_truncated");
	}
	return c;
}

static void line(struct si_pkgparse *p)
{
	const char *l = p->line;
	if (!l[0] || (l[0] == '\r' && !l[1])) {
		commit(p);
		return;
	}
	if (p->full) return;
	if (!p->opkg) {
		if (l[0] == 'P' && l[1] == ':') p->name = keep(p, l + 2);
		else if (l[0] == 'V' && l[1] == ':') p->version = keep(p, l + 2);
		return;
	}
	if (str_startswith(l, "Package:")) p->name = keep(p, l + 8);
	else if (str_startswith(l, "Version:")) p->version = keep(p, l + 8);
	else if (str_startswith(l, "Status:")) {
		p->has_status = true;
		/* the last word is the state: "installed" (not "not-installed", "half-installed", ...) */
		const char *e = l + strlen(l);
		while (e > l && (e[-1] == ' ' || e[-1] == '\r')) e--;
		const char *w = e;
		while (w > l && w[-1] != ' ') w--;
		p->installed = (u32)(e - w) == 9u && memcmp(w, "installed", 9) == 0;
	}
}

int si_pkg_sink(void *ctx, const u8 *b, u32 n)
{
	struct si_pkgparse *p = ctx;
	for (u32 i = 0; i < n; i++) {
		u8 c = b[i];
		if (c == '\n') {
			if (!p->overlong) {
				p->line[p->len] = 0;
				line(p);
			}
			p->len = 0;
			p->overlong = false;
			continue;
		}
		if (p->overlong) continue;
		if (c == 0) c = ' ';                     /* a NUL never ends a name early */
		if (p->len >= sizeof p->line - 1u) {
			p->overlong = true;
			continue;
		}
		p->line[p->len++] = (char)c;
	}
	return 0;
}

void si_pkg_end(struct si_pkgparse *p)
{
	if (p->len && !p->overlong) {
		p->line[p->len] = 0;
		line(p);
	}
	commit(p);
}
