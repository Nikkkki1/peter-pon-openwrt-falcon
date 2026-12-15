/* SPDX-License-Identifier: GPL-2.0-only */
/* ucf.c — UCI codec (PURE) + file layer (SYS). Semantics and their libuci sources: ucf.h. */
#include "ucf/ucf.h"
#include "str/str.h"
#include "parse/parse.h"
#include "arena/arena.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/file.h>

/* ================================================================================== validators (util.c) */
static bool is_alnum(u8 c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }
static bool is_space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'; }

static bool validate_str(const char *s, bool name, bool package)
{
	if (!s || !*s) return false;
	for (; *s; s++) {
		u8 c = (u8)*s;
		if (is_alnum(c) || c == '_') continue;
		if (c == '-' && package) continue;
		if (name || c < 33 || c > 126) return false;
	}
	return true;
}
bool ucf_valid_name(const char *s) { return validate_str(s, true, false); }
bool ucf_valid_type(const char *s) { return validate_str(s, false, false); }
bool ucf_valid_package(const char *s)
{
	if (!s || !*s) return false;
	for (; *s; s++)
		if (!is_alnum((u8)*s) && *s != '_' && *s != '-') return false;
	return true;
}

static bool valid_text(const char *s)
{
	for (; *s; s++) {
		u8 c = (u8)*s;
		if (c < 32 && c != '\t' && c != '\n' && c != '\r') return false;
	}
	return true;
}

/* ================================================================================== model helpers (list.c) */
static u32 djbhash(u32 hash, const char *s)
{
	if (hash == ~0u) hash = 5381;
	for (; *s; s++) hash = ((hash << 5) + hash) + (u32)(s32)(signed char)*s;
	return hash & 0x7fffffffu;
}

int ucf_init(ucf_pkg *p, struct arena *a, const char *pkgname)
{
	memset(p, 0, sizeof *p);
	p->a = a;
	if (!ucf_valid_package(pkgname) || strlcpy(p->name, pkgname, sizeof p->name) >= sizeof p->name)
		return -EINVAL;
	return 0;
}

static ucf_sec *sec_alloc(ucf_pkg *p, const char *type, const char *name, ucf_sec **link_after_prev)
{
	ucf_sec *s = arena_zalloc(p->a, sizeof *s, _Alignof(__typeof__(*s)));
	if (!s) return NULL;
	s->type = arena_strdup(p->a, type);
	if (!s->type) return NULL;
	p->n_section++;
	if (name && *name) {
		s->name = arena_strdup(p->a, name);
		if (!s->name) return NULL;
	} else {
		char buf[24];
		s->anonymous = true;
		snprintf(buf, sizeof buf, "cfg%02x%04x", (unsigned)p->n_section, (unsigned)(djbhash(~0u, type) % (1u << 16)));
		s->name = arena_strdup(p->a, buf);
		if (!s->name) return NULL;
	}
	if (link_after_prev) {                 /* replace in place: *link_after_prev is the slot pointing to old */
		s->next = (*link_after_prev)->next;
		*link_after_prev = s;
	} else {
		ucf_sec **pp = &p->secs;
		while (*pp) pp = &(*pp)->next;
		*pp = s;
	}
	return s;
}

static ucf_sec **sec_slot(ucf_pkg *p, const ucf_sec *s)
{
	ucf_sec **pp = &p->secs;
	while (*pp && *pp != s) pp = &(*pp)->next;
	return *pp ? pp : NULL;
}

ucf_sec *ucf_find_sec(const ucf_pkg *p, const char *sec)
{
	if (!sec || !*sec) return NULL;
	if (sec[0] != '@') {
		for (ucf_sec *s = p->secs; s; s = s->next)
			if (str_eq(s->name, sec)) return s;
		return NULL;
	}
	/* @type[N] / @[N] (list.c:uci_lookup_ext_section) */
	const char *lb = strchr(sec, '[');
	if (!lb) return NULL;
	const char *rb = strchr(lb, ']');
	if (!rb || rb[1]) return NULL;
	char type[128];
	u32 tl = (u32)(lb - (sec + 1));
	if (tl >= sizeof type) return NULL;
	memcpy(type, sec + 1, tl);
	type[tl] = 0;
	if (tl && !ucf_valid_type(type)) return NULL;
	char idxs[16];
	u32 il = (u32)(rb - (lb + 1));
	if (il == 0 || il >= sizeof idxs) return NULL;
	memcpy(idxs, lb + 1, il);
	idxs[il] = 0;
	s32 idx;
	if (parse_s32_full(idxs, 10, &idx)) return NULL;
	if (idx < 0) {
		s32 c = 0;
		for (ucf_sec *s = p->secs; s; s = s->next)
			if (!tl || str_eq(s->type, type)) c++;
		idx += c;
		if (idx < 0) return NULL;
	}
	for (ucf_sec *s = p->secs; s; s = s->next) {
		if (tl && !str_eq(s->type, type)) continue;
		if (idx-- == 0) return s;
	}
	return NULL;
}

ucf_opt *ucf_find_opt(const ucf_sec *s, const char *opt)
{
	for (ucf_opt *o = s ? s->opts : NULL; o; o = o->next)
		if (str_eq(o->name, opt)) return o;
	return NULL;
}

static ucf_opt **opt_slot(ucf_sec *s, const char *opt)
{
	ucf_opt **pp = &s->opts;
	while (*pp && !str_eq((*pp)->name, opt)) pp = &(*pp)->next;
	return pp;       /* points at the matching slot, or at the terminating NULL */
}

static ucf_val *val_alloc(ucf_pkg *p, const char *v)
{
	ucf_val *x = arena_zalloc(p->a, sizeof *x, _Alignof(__typeof__(*x)));
	if (!x) return NULL;
	x->v = arena_strdup(p->a, v);
	return x->v ? x : NULL;
}

/* returns 1 if something changed, 0 if not, <0 error */
static int set_option(ucf_pkg *p, ucf_sec *s, const char *opt, const char *value)
{
	ucf_opt **pp = opt_slot(s, opt);
	if (!*value) {                                         /* empty value = delete (uci_set) */
		if (!*pp) return 0;
		*pp = (*pp)->next;
		return 1;
	}
	if (*pp && !(*pp)->is_list && str_eq((*pp)->vals->v, value)) return 0;
	ucf_opt *o = arena_zalloc(p->a, sizeof *o, _Alignof(__typeof__(*o)));
	if (!o || !(o->name = arena_strdup(p->a, opt)) || !(o->vals = val_alloc(p, value))) return -ENOMEM;
	if (*pp) { o->next = (*pp)->next; *pp = o; }            /* replace, position kept */
	else *pp = o;
	return 1;
}

static int add_list(ucf_pkg *p, ucf_sec *s, const char *opt, const char *value)
{
	ucf_opt **pp = opt_slot(s, opt);
	ucf_val *nv = val_alloc(p, value);
	if (!nv) return -ENOMEM;
	if (!*pp) {
		ucf_opt *o = arena_zalloc(p->a, sizeof *o, _Alignof(__typeof__(*o)));
		if (!o || !(o->name = arena_strdup(p->a, opt))) return -ENOMEM;
		o->is_list = true;
		*pp = o;
	} else if (!(*pp)->is_list) {
		(*pp)->is_list = true;                               /* old string becomes item 0 */
	}
	ucf_val **vp = &(*pp)->vals;
	while (*vp) vp = &(*vp)->next;
	*vp = nv;
	return 1;
}

/* ================================================================================== mutators (public) */
int ucf_set(ucf_pkg *p, const char *sec, const char *opt, const char *value)
{
	if (!sec || !value) return -EINVAL;
	if (!valid_text(value)) return -EINVAL;
	ucf_sec *s = ucf_find_sec(p, sec);
	if (!opt) {
		if (*value && !ucf_valid_type(value)) return -EINVAL;
		if (!*value) {
			if (!s) return 0;
			ucf_sec **pp = sec_slot(p, s);
			*pp = s->next;
			return 1;
		}
		if (!s) {
			if (!ucf_valid_name(sec)) return -EINVAL;   /* @type[N] cannot create */
			return sec_alloc(p, value, sec, NULL) ? 1 : -ENOMEM;
		}
		if (str_eq(s->type, value)) return 0;
		char *t = arena_strdup(p->a, value);
		if (!t) return -ENOMEM;
		s->type = t;                                           /* retype in place (uci reallocs, same result) */
		return 1;
	}
	if (!ucf_valid_name(opt)) return -EINVAL;
	if (!s) return *value ? -ENOENT : 0;
	return set_option(p, s, opt, value);
}

int ucf_delete(ucf_pkg *p, const char *sec, const char *opt)
{
	ucf_sec *s = ucf_find_sec(p, sec);
	if (!s) return -ENOENT;
	if (!opt) {
		ucf_sec **pp = sec_slot(p, s);
		*pp = s->next;
		return 1;
	}
	ucf_opt **pp = opt_slot(s, opt);
	if (!*pp) return -ENOENT;
	*pp = (*pp)->next;
	return 1;
}

/* uci_rename of a SECTION (libuci list.c uci_rename: the element's name replaced, `anonymous` cleared) — the section keeps its
 * place in the package, its options and their order, so every @type[N] index stays what it was. Stricter than libuci, which
 * renames onto a name another section holds: -EEXIST then (the package would have two sections answering one name). */
int ucf_rename(ucf_pkg *p, const char *sec, const char *name)
{
	if (!name || !ucf_valid_name(name)) return -EINVAL;
	ucf_sec *s = ucf_find_sec(p, sec);
	if (!s) return -ENOENT;
	if (!s->anonymous && str_eq(s->name, name)) return 0;
	for (ucf_sec *x = p->secs; x; x = x->next)
		if (x != s && str_eq(x->name, name)) return -EEXIST;
	char *nn = arena_strdup(p->a, name);
	if (!nn) return -ENOMEM;
	s->name = nn;
	s->anonymous = false;
	return 1;
}

int ucf_add_list(ucf_pkg *p, const char *sec, const char *opt, const char *value)
{
	if (!opt || !value || !ucf_valid_name(opt) || !valid_text(value)) return -EINVAL;
	ucf_sec *s = ucf_find_sec(p, sec);
	if (!s) return -ENOENT;
	return add_list(p, s, opt, value);
}

int ucf_del_list(ucf_pkg *p, const char *sec, const char *opt, const char *value)
{
	ucf_sec *s = ucf_find_sec(p, sec);
	ucf_opt *o = ucf_find_opt(s, opt);
	if (!o) return -ENOENT;
	if (!o->is_list) return -EINVAL;
	int changed = 0;
	for (ucf_val **vp = &o->vals; *vp;) {
		if (str_eq((*vp)->v, value)) { *vp = (*vp)->next; changed = 1; }
		else vp = &(*vp)->next;
	}
	return changed;
}

/* ================================================================================== getters */
int ucf_get_joined(const ucf_pkg *p, const char *sec, const char *opt, strbuf *out)
{
	ucf_sec *s = ucf_find_sec(p, sec);
	if (!s) return -ENOENT;
	sb_reset(out);
	if (!opt) {
		sb_puts(out, s->type);
	} else {
		ucf_opt *o = ucf_find_opt(s, opt);
		if (!o) return -ENOENT;
		for (ucf_val *v = o->vals; v; v = v->next) {
			if (v != o->vals) sb_putc(out, ' ');
			sb_puts(out, v->v);
		}
	}
	return sb_ok(out) ? 0 : -ENOBUFS;
}

/* ================================================================================== tokenizer (file.c) */
struct pc {
	const char *t;
	u32 n, i, line;
	ucf_pkg *p;
	const char *err;
	bool eol_comment;        /* a '#' ended the current token: the rest of the line is a comment */
};

static int peek(const struct pc *c) { return c->i < c->n ? (u8)c->t[c->i] : 0; }

/* backslash-newline (also "\r\n" when that is the end of the line): continuation, both dropped */
static bool is_continuation(struct pc *c)
{
	u32 j = c->i + 1;       /* c->i at the backslash */
	if (j >= c->n || c->t[j] == 0) { c->i = j; return true; }
	if (c->t[j] == '\n') { c->i = j + 1; c->line++; return true; }
	if (c->t[j] == '\r' && j + 1 < c->n && c->t[j + 1] == '\n') { c->i = j + 2; c->line++; return true; }
	return false;
}

/* Parse one argument into the arena. Returns the string ("" when none), NULL on error (c->err set).
 * *semicolon: the token was ended by ';' (not consumed). */
static char *parse_str(struct pc *c, bool *semicolon)
{
	struct arena *a = c->p->a;
	u32 mark = arena_mark(a);
	u32 room = c->n - c->i + 1;
	char *out = arena_alloc(a, room, 1);
	u32 o = 0;
	bool next = true;
	*semicolon = false;
	if (!out) { c->err = "out of memory"; return NULL; }

	do {
		int ch = peek(c);
		if (ch == '\'') {
			c->i++;
			for (;;) {
				if (c->i >= c->n || c->t[c->i] == 0) { c->err = "EOF with unterminated '"; return NULL; }
				char x = c->t[c->i++];
				if (x == '\'') break;
				if (x == '\n') c->line++;
				out[o++] = x;
			}
		} else if (ch == '"') {
			c->i++;
			for (;;) {
				if (c->i >= c->n || c->t[c->i] == 0) { c->err = "EOF with unterminated \""; return NULL; }
				char x = c->t[c->i];
				if (x == '"') { c->i++; break; }
				if (x == '\\') {
					if (is_continuation(c)) continue;
					c->i++;
					x = c->t[c->i];
				}
				if (x == '\n') c->line++;
				out[o++] = x;
				c->i++;
			}
		} else if (ch == '#') {
			c->eol_comment = true;
			goto done;
		} else if (ch == 0) {
			goto done;
		} else if (ch == ';') {
			next = false;
			*semicolon = true;
			goto done;
		} else if (ch == '\\') {
			if (is_continuation(c)) continue;
			c->i++;
			out[o++] = c->t[c->i++];
		} else {
			out[o++] = (char)ch;
			c->i++;
		}
	} while (peek(c) && !is_space(peek(c)));
done:
	/* uci skips the one whitespace byte that ended an unquoted token; a '\n' is the line end and stays */
	if (peek(c) && next && peek(c) != '\n' && !c->eol_comment) c->i++;
	out[o] = 0;
	arena_rewind(a, mark + o + 1);
	return out;
}

static void skip_inline_ws(struct pc *c)
{
	while (c->i < c->n && is_space(c->t[c->i]) && c->t[c->i] != '\n') c->i++;
}

static void skip_to_eol(struct pc *c)
{
	while (c->i < c->n && c->t[c->i] != '\n') c->i++;
}

/* next_arg: returns "" at end of line / on ';' (consumed) */
static char *next_arg(struct pc *c, bool required, const char *what)
{
	skip_inline_ws(c);
	if (c->eol_comment) return "";
	if (peek(c) == ';') { c->i++; if (required) { c->err = "insufficient arguments"; return NULL; } return ""; }
	if (peek(c) == '\n' || peek(c) == 0) {
		if (required) { c->err = what; return NULL; }
		return "";
	}
	bool semi;
	char *s = parse_str(c, &semi);
	if (!s) return NULL;
	if (required && !*s) { c->err = "insufficient arguments"; return NULL; }
	return s;
}

static int assert_eol(struct pc *c)
{
	char *x = next_arg(c, false, NULL);
	if (!x) return -1;
	if (*x) { c->err = "too many arguments"; return -1; }     /* STRICT (libuci default) */
	return 0;
}

static void finish_line(struct pc *c)
{
	if (c->eol_comment) { skip_to_eol(c); c->eol_comment = false; }
}

int ucf_parse(ucf_pkg *p, const char *text, u32 len)
{
	struct pc c = { .t = text, .n = len, .i = 0, .line = 1, .p = p };
	ucf_sec *cur = NULL;

	while (c.i < c.n) {
		/* skip whitespace incl. blank lines */
		while (c.i < c.n && is_space(c.t[c.i])) { if (c.t[c.i] == '\n') c.line++; c.i++; }
		if (c.i >= c.n || c.t[c.i] == 0) break;
		u32 w0 = c.i;
		while (c.i < c.n && c.t[c.i] != ' ' && c.t[c.i] != '\t' && c.t[c.i] != '\n' && c.t[c.i] != 0) c.i++;
		u32 wl = c.i - w0;
		const char *w = c.t + w0;
		if (w[0] == '#') { skip_to_eol(&c); continue; }
		bool at_end = c.i >= c.n || c.t[c.i] == '\n' || c.t[c.i] == 0;
		if (!at_end) c.i++;                      /* the separator strtok consumed */
		int kw = 0;
#define KW(full, ch) ((wl == 1 && w[0] == ch) || (wl == sizeof(full) - 1 && strncmp(w, full, wl) == 0))
		if (KW("package", 'p')) kw = 'p';
		else if (KW("config", 'c')) kw = 'c';
		else if (KW("option", 'o')) kw = 'o';
		else if (KW("list", 'l')) kw = 'l';
#undef KW
		if (!kw) { c.err = "invalid command"; goto fail; }
		if (at_end) {
			c.err = kw == 'p' ? "package without name" : kw == 'c' ? "config without name" : "option without name";
			goto fail;
		}
		if (kw == 'p') {
			char *name = next_arg(&c, true, "package without name");
			if (!name) goto fail;
			if (!ucf_valid_package(name)) { c.err = "invalid character in name field"; goto fail; }
			if (assert_eol(&c)) goto fail;
		} else if (kw == 'c') {
			char *type = next_arg(&c, true, "config without name");
			if (!type) goto fail;
			if (!ucf_valid_type(type)) { c.err = "invalid character in type field"; goto fail; }
			char *name = next_arg(&c, false, NULL);
			if (!name) goto fail;
			if (*name && !ucf_valid_name(name)) { c.err = "invalid character in name field"; goto fail; }
			if (assert_eol(&c)) goto fail;
			if (!*name) {
				cur = sec_alloc(p, type, NULL, NULL);
			} else {
				cur = ucf_find_sec(p, name);
				if (cur && !str_eq(cur->type, type)) {
					c.err = "section of different type overwrites prior section with same name";
					goto fail;
				}
				if (!cur) cur = sec_alloc(p, type, name, NULL);
			}
			if (!cur) { c.err = "out of memory"; goto fail; }
		} else {
			if (!cur) { c.err = "option/list command found before the first section"; goto fail; }
			char *name = next_arg(&c, true, "option without name");
			if (!name) goto fail;
			if (!ucf_valid_name(name)) { c.err = "invalid character in name field"; goto fail; }
			char *value = next_arg(&c, false, NULL);
			if (!value) goto fail;
			if (assert_eol(&c)) goto fail;
			int r = kw == 'l' ? add_list(p, cur, name, value) : set_option(p, cur, name, value);
			if (r < 0) { c.err = "out of memory"; goto fail; }
		}
		finish_line(&c);
		/* a ';' was consumed by next_arg; the loop continues on the same line */
	}
	return 0;
fail:
	p->err = c.err;
	p->err_line = (int)c.line;
	return -EBADMSG;
}

/* ================================================================================== export (file.c) */
static void put_escaped(strbuf *o, const char *s)
{
	for (; *s; s++) {
		if (*s == '\'') sb_puts(o, "'\\''");
		else sb_putc(o, *s);
	}
}

int ucf_export(const ucf_pkg *p, strbuf *o)
{
	for (ucf_sec *s = p->secs; s; s = s->next) {
		sb_puts(o, "\nconfig ");
		put_escaped(o, s->type);
		if (!s->anonymous) { sb_puts(o, " '"); put_escaped(o, s->name); sb_putc(o, '\''); }
		sb_putc(o, '\n');
		for (ucf_opt *op = s->opts; op; op = op->next) {
			for (ucf_val *v = op->vals; v; v = v->next) {
				sb_puts(o, op->is_list ? "\tlist " : "\toption ");
				put_escaped(o, op->name);
				sb_puts(o, " '");
				put_escaped(o, v->v);
				sb_puts(o, "'\n");
				if (!op->is_list) break;
			}
		}
	}
	sb_putc(o, '\n');
	return sb_ok(o) ? 0 : -ENOBUFS;
}

/* ================================================================================== ptr + delta (util.c, delta.c) */
static char *strsep_dot(char **s)
{
	char *r = *s;
	if (!r) return NULL;
	char *d = strchr(r, '.');
	if (d) { *d = 0; *s = d + 1; } else *s = NULL;
	return r;
}

int ucf_split_ptr(char *s, char **pkg, char **sec, char **opt, char **val)
{
	char *v = strchr(s, '=');
	if (v) *v++ = 0;
	char *rest = s;
	char *pk = strsep_dot(&rest);
	char *se = strsep_dot(&rest);
	char *op = strsep_dot(&rest);
	if (rest) return -EINVAL;                       /* a 4th component */
	if (!pk || !ucf_valid_package(pk)) return -EINVAL;
	if (op && !ucf_valid_name(op)) return -EINVAL;
	if (v && !valid_text(v)) return -EINVAL;
	if (pkg) *pkg = pk;
	if (sec) *sec = se;
	if (opt) *opt = op;
	if (val) *val = v;
	return 0;
}

static int apply_delta_line(ucf_pkg *p, char *arg)
{
	static const char cmds[] = "+-@^|~";
	char cmd = 0;
	if (*arg && strchr(cmds, *arg)) cmd = *arg++;
	char *pk, *se, *op, *va;
	if (ucf_split_ptr(arg, &pk, &se, &op, &va)) return -EINVAL;
	if (!str_eq(pk, p->name) || !se) return -EINVAL;
	if (!ucf_valid_name(se)) return -EINVAL;         /* UCI_LOOKUP_EXTENDED is refused in deltas */
	if (cmd != '-' && !va) return -EINVAL;
	switch (cmd) {
	case '^': {                                             /* REORDER section to position */
		if (op) return -EINVAL;
		ucf_sec *s = ucf_find_sec(p, se);
		u32 pos;
		if (!s || parse_u32_full(va, 10, &pos)) return -ENOENT;
		ucf_sec **pp = sec_slot(p, s);
		*pp = s->next;
		pp = &p->secs;
		while (pos-- && *pp) pp = &(*pp)->next;
		s->next = *pp;
		*pp = s;
		return 1;
	}
	case '@': {                                             /* RENAME section or option */
		if (!ucf_valid_name(va)) return -EINVAL;
		ucf_sec *s = ucf_find_sec(p, se);
		if (!s) return -ENOENT;
		char *nn = arena_strdup(p->a, va);
		if (!nn) return -ENOMEM;
		if (!op) { s->name = nn; s->anonymous = false; return 1; }
		ucf_opt *o = ucf_find_opt(s, op);
		if (!o) return -ENOENT;
		o->name = nn;
		return 1;
	}
	case '-': {
		ucf_sec *s = ucf_find_sec(p, se);
		if (!s) return -ENOENT;
		if (op && va) {                                     /* list element by index */
			ucf_opt *o = ucf_find_opt(s, op);
			s32 idx;
			if (o && o->is_list && !parse_s32(va, NULL, 10, &idx)) {
				for (ucf_val **vp = &o->vals; *vp; vp = &(*vp)->next)
					if (idx-- == 0) { *vp = (*vp)->next; return 1; }
				return 0;
			}
		}
		return ucf_delete(p, se, op);
	}
	case '|':
		if (!op) return -EINVAL;
		return ucf_add_list(p, se, op, va);
	case '~':
		if (!op) return -EINVAL;
		return ucf_del_list(p, se, op, va);
	case '+': {
		int r = ucf_set(p, se, op, va);
		if (r >= 0 && !op) {
			ucf_sec *s = ucf_find_sec(p, se);
			if (s) s->anonymous = true;
		}
		return r;
	}
	default:
		return ucf_set(p, se, op, va);
	}
}

int ucf_apply_delta(ucf_pkg *p, const char *text, u32 len, u32 *applied, u32 *skipped)
{
	struct pc c = { .t = text, .n = len, .i = 0, .line = 1, .p = p };
	u32 ok = 0, bad = 0;
	int ret = 0;
	bool failed0 = p->a->failed;             /* the latch as handed in: only a failure HERE is this delta's */
	while (c.i < c.n) {
		u32 mark = arena_mark(p->a);
		skip_inline_ws(&c);
		if (peek(&c) == '\n') { c.i++; continue; }
		if (!peek(&c)) break;
		bool semi;
		c.eol_comment = false;
		char *arg = parse_str(&c, &semi);
		if (!arg && p->a->failed && !failed0) { ret = -ENOMEM; break; }
		bool line_ok = arg != NULL && !semi;
		if (arg && c.eol_comment) {                        /* '#' ends the argument; the rest is ignored */
			skip_to_eol(&c);
			if (peek(&c) == '\n') c.i++;
		} else if (arg) {
			/* exactly one whitespace byte may follow: normally the '\n' */
			if (peek(&c) == '\n') c.i++;
			else if (peek(&c)) line_ok = false;
		}
		if (!line_ok) {                                   /* malformed: skip the line, like libuci */
			c.err = NULL;
			skip_to_eol(&c);
			if (peek(&c) == '\n') c.i++;
			bad++;
			arena_rewind(p->a, mark);
			continue;
		}
		int r = apply_delta_line(p, arg);
		if (r == -ENOMEM || (p->a->failed && !failed0)) { ret = -ENOMEM; break; }
		if (r < 0) bad++;
		else ok++;
	}
	if (applied) *applied = ok;
	if (skipped) *skipped = bad;
	return ret;
}

/* ================================================================================== file layer (SYS) */
#if defined(__mips__)
#define UCI_CONFDIR "/etc/config"
#define UCI_SAVEDIR "/tmp/.uci"
#define UCI_FILEMODE 0600
#define UCI_LOCK_MS 5000           /* ONE budget for the whole lock acquisition of a commit, re-opens included */
#define UCI_REOPEN_TRIES 5         /* a commit re-opens at most this often when the locked file was replaced */

static const char *confdir(const struct ucf_dirs *d) { return d && d->confdir ? d->confdir : UCI_CONFDIR; }
static const char *savedir(const struct ucf_dirs *d) { return d && d->savedir ? d->savedir : UCI_SAVEDIR; }

/* read an open fd fully into a fresh arena buffer (NUL-terminated) */
static long slurp(int fd, struct arena *a, char **out)
{
	struct stat st;
	int r = fstat(fd, &st);
	if (r < 0) r = -errno;
	if (r) return r;
	if (!S_ISREG(st.st_mode)) return -EINVAL;
	if (st.st_size > 16 * 1024 * 1024) return -EFBIG;
	u32 cap = (u32)st.st_size + 1;
	char *b = arena_alloc(a, cap, 1);
	if (!b) return -ENOMEM;
	long n = io_pread_full(fd, b, cap - 1, 0);
	if (n < 0) return n;
	b[n] = 0;
	*out = b;
	return n;
}

int ucf_load(ucf_pkg *p, struct arena *a, const char *pkg, const struct ucf_dirs *d, char *buf, u32 bufcap)
{
	char pb[256];
	strbuf sb;
	int r = ucf_init(p, a, pkg);
	if (r) return r;
	sb_init(&sb, pb, sizeof pb);
	if (!sb_path_join(&sb, confdir(d), pkg)) return -ENAMETOOLONG;
	int fd = open(pb, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) return -errno;
	r = io_flock_timeout(fd, LOCK_SH, UCI_LOCK_MS);
	if (r && r != -ENOSYS) { close(fd); return r; }
	struct stat st;
	r = fstat(fd, &st) ? -errno : 0;
	if (!r && !S_ISREG(st.st_mode)) r = -EINVAL;
	long n = 0;
	if (!r) {
		n = io_read_full(fd, buf, bufcap);
		if (n >= 0 && (u32)n >= bufcap) r = -EFBIG;      /* no room left to prove EOF */
		else if (n < 0) r = (int)n;
	}
	close(fd);
	if (r) return r;
	r = ucf_parse(p, buf, (u32)n);
	if (r) return r;
	/* pending delta (uci get shows it) */
	if (!sb_path_join(&sb, savedir(d), pkg)) return -ENAMETOOLONG;
	fd = open(pb, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	if (fd < 0) return fd == -ENOENT ? 0 : fd;
	r = io_flock_timeout(fd, LOCK_SH, UCI_LOCK_MS);
	char *dt = NULL;
	long dn = (r && r != -ENOSYS) ? r : slurp(fd, a, &dt);
	close(fd);
	if (dn < 0) return (int)dn;
	return ucf_apply_delta(p, dt, (u32)dn, NULL, NULL);
}

static int resolve_target(const char *path, char *out, u32 cap)
{
	struct stat st;
	int r = lstat(path, &st);
	if (r < 0) r = -errno;
	if (r) return r;
	if ((st.st_mode & S_IFMT) != 0120000) return strlcpy(out, path, cap) < cap ? 0 : -ENAMETOOLONG;
	char link[240];
	long n = readlink(path, link, sizeof link - 1);
	if (n < 0) n = -errno;
	if (n < 0) return (int)n;
	if ((u32)n >= sizeof link - 1) return -ENAMETOOLONG;
	link[n] = 0;
	if (link[0] == '/') return strlcpy(out, link, cap) < cap ? 0 : -ENAMETOOLONG;
	const char *sl = strrchr(path, '/');
	strbuf sb;
	sb_init(&sb, out, cap);
	sb_putn(&sb, path, sl ? (u32)(sl - path + 1) : 0);
	sb_puts(&sb, link);
	return sb_ok(&sb) ? 0 : -ENAMETOOLONG;
}

int ucf_commit_edit(const char *pkg, ucf_edit_fn edit, void *ctx, const struct ucf_dirs *d, struct arena *a, bool *changed)
{
	char path[256], dpath[256], tmp[288], target[256];
	strbuf sb;
	ucf_pkg p;
	bool dirty = false;
	int dfd = -1, r;
	if (changed) *changed = false;
	r = ucf_init(&p, a, pkg);
	if (r) return r;
	sb_init(&sb, path, sizeof path);
	if (!sb_path_join(&sb, confdir(d), pkg)) return -ENAMETOOLONG;
	sb_init(&sb, dpath, sizeof dpath);
	if (!sb_path_join(&sb, savedir(d), pkg)) return -ENAMETOOLONG;

	int fd = -1;
	struct stat st;
	u64 lock_end = mono_ms() + UCI_LOCK_MS;
	for (int tries = 0;; tries++) {
		fd = open(path, O_RDWR | O_CLOEXEC, 0);
		if (fd < 0) return -errno;
		u64 now = mono_ms();
		r = io_flock_timeout(fd, LOCK_EX, now < lock_end ? (u32)(lock_end - now) : 1);
		if (r && r != -ENOSYS) goto out;
		r = fstat(fd, &st) ? -errno : 0;
		if (r) goto out;
		struct stat at;
		r = stat(path, &at) ? -errno : 0;
		if (r) goto out;
		if (at.st_dev == st.st_dev && at.st_ino == st.st_ino) break;
		close(fd);
		fd = -1;
		if (tries + 1 >= UCI_REOPEN_TRIES) return -EAGAIN;   /* replaced under us again and again */
	}
	char *text;
	long n = slurp(fd, a, &text);
	if (n < 0) { r = (int)n; goto out; }
	r = ucf_parse(&p, text, (u32)n);
	if (r) goto out;

	dfd = open(dpath, O_RDWR | O_CLOEXEC, 0);
	if (dfd < 0) dfd = -errno;
	if (dfd >= 0) {
		r = io_flock_timeout(dfd, LOCK_EX, UCI_LOCK_MS);
		if (r && r != -ENOSYS) goto out;
		char *dt;
		long dn = slurp(dfd, a, &dt);
		if (dn < 0) { r = (int)dn; goto out; }
		if (dn > 0) {
			r = ucf_apply_delta(&p, dt, (u32)dn, NULL, NULL);
			if (r < 0) goto out;   /* out of arena: nothing written, the delta kept (the caller grows and retries) */
			dirty = true;        /* even a fully-skipped delta is consumed, as uci commit does */
		}
	} else if (dfd != -ENOENT) {
		r = dfd;
		dfd = -1;
		goto out;
	}

	r = edit ? edit(&p, ctx) : 0;   /* on the model read UNDER the lock, the pending delta applied */
	if (r < 0) goto out;             /* nothing written: the transaction is all-or-nothing */
	if (r > 0) dirty = true;
	r = 0;
	if (!dirty) goto out;

	/* export into the rest of the arena */
	u32 room = a->size - a->used;
	char *eb = arena_alloc(a, room, 1);
	if (!eb) { r = -ENOMEM; goto out; }
	strbuf es;
	sb_init(&es, eb, room);
	r = ucf_export(&p, &es);
	if (r) goto out;
	r = resolve_target(path, target, sizeof target);
	if (r) goto out;
	/* temp in the config dir: .<pkg>.uci-XXXXXX */
	int tfd = -1;
	for (int tries = 0; tries < 16 && tfd < 0; tries++) {
		u32 salt = (u32)getpid() * 2654435761u ^ (u32)mono_us() ^ (u32)tries * 40503u;
		strbuf ts;
		sb_init(&ts, tmp, sizeof tmp);
		sb_printf(&ts, "%s/.%s.uci-%06x", confdir(d), pkg, salt & 0xffffff);
		if (!sb_ok(&ts)) { r = -ENAMETOOLONG; goto out; }
		tfd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, UCI_FILEMODE);
		if (tfd < 0) tfd = -errno;
		if (tfd < 0 && tfd != -EEXIST) { r = tfd; goto out; }
	}
	if (tfd < 0) { r = -EEXIST; goto out; }
	long w = io_write_all(tfd, es.buf, es.len);
	r = w < 0 ? (int)w : 0;
	if (!r && fchmod(tfd, st.st_mode & 07777)) r = -errno;
	if (!r && fsync(tfd)) r = -errno;
	int cr = close(tfd);
	if (cr < 0) cr = -errno;
	if (!r) r = cr;
	if (!r && rename(tmp, target)) r = -errno;
	if (r) { unlink(tmp); goto out; }
	{   /* make the rename durable (uci does not; cheap and bounded) */
		char dir[256];
		strlcpy(dir, target, sizeof dir);
		char *sl = strrchr(dir, '/');
		if (sl) {
			*sl = 0;
			int dd = open(dir[0] ? dir : "/", O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
			if (dd >= 0) { fsync(dd); close(dd); }
		}
	}
	if (dfd >= 0) ftruncate(dfd, 0);
	if (changed) *changed = true;
out:
	if (dfd >= 0) close(dfd);
	if (fd >= 0) close(fd);             /* releases the flock */
	return r;
}

struct ops_ctx { const struct ucf_op *ops; u32 n; };

static int ops_edit(ucf_pkg *p, void *ctx)
{
	const struct ops_ctx *c = ctx;
	bool dirty = false;
	for (u32 i = 0; i < c->n; i++) {
		const struct ucf_op *o = &c->ops[i];
		int r;
		switch (o->op) {
		case UCF_SET: r = ucf_set(p, o->sec, o->opt, o->val); break;
		case UCF_DELETE: r = ucf_delete(p, o->sec, o->opt); if (r == -ENOENT) r = 0; break;
		case UCF_ADD_LIST: r = ucf_add_list(p, o->sec, o->opt, o->val); break;
		case UCF_DEL_LIST: r = ucf_del_list(p, o->sec, o->opt, o->val); if (r == -ENOENT) r = 0; break;
		default: r = -EINVAL;
		}
		if (r < 0) return r;
		if (r > 0) dirty = true;
	}
	return dirty ? 1 : 0;
}

int ucf_commit_ops(const char *pkg, const struct ucf_op *ops, u32 nops, const struct ucf_dirs *d,
			     struct arena *a, bool *changed)
{
	struct ops_ctx c = { ops, nops };
	return ucf_commit_edit(pkg, ops_edit, &c, d, a, changed);
}

/* see ucf.h "GROWING BUFFERS" */
bool ucf_grow(void **mem, u32 *cap, void *stat_mem, u32 want, u32 max)
{
	if (*cap >= max) return false;
	u32 n = *cap > max / 2 ? max : *cap * 2;
	if (want > n) n = want > max ? max : want;
	n = (n + 4095u) & ~4095u;
	if (!n) return false;
	void *m = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) return false;
	if (*mem && *mem != stat_mem) munmap(*mem, *cap);
	*mem = m;
	*cap = n;
	return true;
}

void ucf_big_free(struct ucf_big *b)
{
	if (b->file) munmap(b->file, b->file_cap);
	if (b->arena) munmap(b->arena, b->arena_cap);
	b->file = b->arena = NULL;
	b->file_cap = b->arena_cap = 0;
}

#define UCI_BIG_FILE0 (64u * 1024)          /* first sizes: an ordinary package fits at once (the monitor's old buffers) */
#define UCI_BIG_ARENA0 (128u * 1024)

/* the size the file buffer needs for the package file as it is now (+ room to prove EOF) */
static u32 big_file_want(const char *pkg, const struct ucf_dirs *d)
{
	char pb[256];
	strbuf sb;
	struct stat st;
	sb_init(&sb, pb, sizeof pb);
	if (!sb_path_join(&sb, confdir(d), pkg) || stat(pb, &st) != 0 || st.st_size < 0) return UCI_BIG_FILE0;
	return st.st_size >= (s64)UCF_FILE_MAX ? UCF_FILE_MAX : (u32)st.st_size + 4096u;
}

int ucf_load_grow(ucf_pkg *p, struct arena *a, const char *pkg, const struct ucf_dirs *d, struct ucf_big *b)
{
	for (int pass = 0; pass < 32; pass++) {
		if (!b->file) {
			u32 w = big_file_want(pkg, d);
			if (!ucf_grow(&b->file, &b->file_cap, NULL, w < UCI_BIG_FILE0 ? UCI_BIG_FILE0 : w, UCF_FILE_MAX))
				return -ENOMEM;
		}
		if (!b->arena && !ucf_grow(&b->arena, &b->arena_cap, NULL, UCI_BIG_ARENA0, UCF_ARENA_MAX))
			return -ENOMEM;
		arena_init(a, b->arena, b->arena_cap);
		int r = ucf_load(p, a, pkg, d, b->file, b->file_cap);
		bool oom = a->failed || r == -ENOMEM;   /* an arena exhausted inside the parse comes back as -EBADMSG */
		if (r == 0 && !oom) return 0;
		if (r == -EFBIG) {                       /* the file grew past the buffer (or was bigger than its size said) */
			if (!ucf_grow(&b->file, &b->file_cap, NULL, big_file_want(pkg, d), UCF_FILE_MAX)) return r;
			continue;
		}
		if (!oom) return r;
		if (!ucf_grow(&b->arena, &b->arena_cap, NULL, 0, UCF_ARENA_MAX)) return -ENOMEM;
	}
	return -ENOMEM;
}

int ucf_get_str(const char *path, char *out, u32 cap)
{
	char pb[256];
	char *pk, *se, *op, *va;
	struct ucf_big b = { 0 };
	struct arena a;
	ucf_pkg p;
	strbuf o;
	if (strlcpy(pb, path, sizeof pb) >= sizeof pb) return -ENAMETOOLONG;
	if (ucf_split_ptr(pb, &pk, &se, &op, &va) || va || !se) return -EINVAL;
	int r = ucf_load_grow(&p, &a, pk, NULL, &b);
	if (!r) {
		sb_init(&o, out, cap);
		r = ucf_get_joined(&p, se, op, &o);
	}
	ucf_big_free(&b);
	return r;
}
#endif
