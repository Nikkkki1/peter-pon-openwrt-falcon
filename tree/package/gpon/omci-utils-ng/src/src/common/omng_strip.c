/* SPDX-License-Identifier: GPL-2.0-only */
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "base/base.h"
#include "str/str.h"
#include "arena/arena.h"
#include "io/io.h"
#include <string.h>
#include <sys/mman.h>

#define STRIP_MAX_FILE (1u << 20)
#define SPEC_MAX_DEPTH 64

/* ------------------------------------------------------------------------------------------------ the JSON tree */
enum { J_NONE, J_NULL, J_TRUE, J_FALSE, J_INT, J_FLOAT, J_STR, J_ARR, J_OBJ };

struct jn {                  /* one value; node 0 is unused, so 0 means "none" in every link */
	u32 off, len;            /* the token (scalars; containers: the bracket) */
	u32 koff, klen;          /* an object member: its key token, quotes included (klen 0 otherwise) */
	u32 kid, next;           /* containers: first child · every node: next sibling */
	u8 kind;
	u8 esc, kesc;            /* the token / the key token holds a backslash escape */
};
struct jdoc {
	const char *s;
	u32 n, nn, cap, root;
	struct jn *nd;
};
struct frame { u32 node, last; };

static bool is_digit(u8 c) { return c >= '0' && c <= '9'; }
static bool is_hex(u8 c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static u32 hexval(u8 c) { return is_digit(c) ? (u32)(c - '0') : (u32)((c | 0x20) - 'a' + 10); }

/* The node count bound for n bytes of text: every value but the root is preceded by a separator of its own ('[', ',' or
   ':') and has at least one byte of its own, so values <= (n + 1) / 2; + node 0. (Containers, hence parse depth, too.) */
static u32 value_bound(u32 n) { return n / 2 + 2; }

/* a string token at p ('"'): the index after its closing quote, or 0 (Python's strict scanstring: raw bytes < 0x20
   refused, escapes \" \\ \/ \b \f \n \r \t \uXXXX only); *esc = it holds an escape */
static u32 lex_string(const char *s, u32 n, u32 p, u8 *esc)
{
	u32 i = p + 1;
	*esc = 0;
	for (;;) {
		if (i >= n) return 0;
		u8 c = (u8)s[i];
		if (c == '"') return i + 1;
		if (c < 0x20) return 0;
		if (c != '\\') { i++; continue; }
		*esc = 1;
		if (n - i < 2) return 0;
		u8 e = (u8)s[i + 1];
		if (e == 'u') {
			if (n - i < 6) return 0;
			for (u32 k = 2; k < 6; k++)
				if (!is_hex((u8)s[i + k])) return 0;
			i += 6;
		} else if (e == '"' || e == '\\' || e == '/' || e == 'b' || e == 'f' || e == 'n' || e == 'r' || e == 't')
			i += 2;
		else
			return 0;
	}
}

/* a number token at p: its end, or 0; *kind J_INT or J_FLOAT (Python's _match_number: '.' needs a digit after it, an
   exponent without digits is not part of the number — what is left over is then a syntax error either way) */
static u32 lex_number(const char *s, u32 n, u32 p, u8 *kind)
{
	u32 i = p;
	bool fl = false;
	if (s[i] == '-') i++;
	if (i >= n) return 0;
	if (s[i] == '0') i++;
	else if (s[i] >= '1' && s[i] <= '9') { while (i < n && is_digit((u8)s[i])) i++; }
	else return 0;
	if (i + 1 < n && s[i] == '.' && is_digit((u8)s[i + 1])) {
		i += 2;
		while (i < n && is_digit((u8)s[i])) i++;
		fl = true;
	}
	if (i < n && (s[i] == 'e' || s[i] == 'E')) {
		u32 j = i + 1;
		if (j < n && (s[j] == '+' || s[j] == '-')) j++;
		if (j < n && is_digit((u8)s[j])) {
			while (j < n && is_digit((u8)s[j])) j++;
			i = j;
			fl = true;
		}
	}
	*kind = fl ? J_FLOAT : J_INT;
	return i;
}

static bool lit(const char *s, u32 n, u32 p, const char *w, u32 wl) { return n - p >= wl && memcmp(s + p, w, wl) == 0; }

/* a scalar token at p: its end, or 0 */
static u32 lex_scalar(const char *s, u32 n, u32 p, u8 *kind, u8 *esc)
{
	u8 c = (u8)s[p];
	if (c == '"') { *kind = J_STR; return lex_string(s, n, p, esc); }
	if (c == 't') { *kind = J_TRUE; return lit(s, n, p, "true", 4) ? p + 4 : 0; }
	if (c == 'f') { *kind = J_FALSE; return lit(s, n, p, "false", 5) ? p + 5 : 0; }
	if (c == 'n') { *kind = J_NULL; return lit(s, n, p, "null", 4) ? p + 4 : 0; }
	if (c == 'N') { *kind = J_FLOAT; return lit(s, n, p, "NaN", 3) ? p + 3 : 0; }
	if (c == 'I') { *kind = J_FLOAT; return lit(s, n, p, "Infinity", 8) ? p + 8 : 0; }
	if (c == '-' && lit(s, n, p, "-Infinity", 9)) { *kind = J_FLOAT; return p + 9; }
	if (c == '-' || is_digit(c)) return lex_number(s, n, p, kind);
	return 0;
}

/* Strict JSON (Python's grammar) -> the tree in d->nd. Iterative (no depth limit of its own); 0 or -1 (a syntax error). */
enum { S_VAL, S_VAL_OR_CLOSE, S_KEY_OR_CLOSE, S_KEY, S_COLON, S_NEXT, S_END };
static int parse(struct jdoc *d, struct frame *stk)
{
	const char *s = d->s;
	u32 n = d->n, p = 0, dep = 0, koff = 0, klen = 0;
	u8 kesc = 0;
	int st = S_VAL;
	d->nn = 1;
	d->root = 0;
	for (;;) {
		while (p < n && (s[p] == ' ' || s[p] == '\t' || s[p] == '\n' || s[p] == '\r')) p++;
		if (p == n) break;
		u8 c = (u8)s[p];
		switch (st) {
		case S_VAL:
		case S_VAL_OR_CLOSE: {
			if (st == S_VAL_OR_CLOSE && c == ']') { dep--; p++; break; }
			if (d->nn >= d->cap) return -1;
			u32 id = d->nn++;
			struct jn *x = &d->nd[id];
			memset(x, 0, sizeof *x);
			x->off = p;
			if (dep == 0) d->root = id;
			else {
				struct frame *f = &stk[dep - 1];
				struct jn *par = &d->nd[f->node];
				if (par->kind == J_OBJ) { x->koff = koff; x->klen = klen; x->kesc = kesc; }
				if (f->last) d->nd[f->last].next = id;
				else par->kid = id;
				f->last = id;
			}
			if (c == '{' || c == '[') {
				x->kind = c == '{' ? J_OBJ : J_ARR;
				x->len = 1;
				stk[dep].node = id;
				stk[dep].last = 0;
				dep++;
				p++;
				st = c == '{' ? S_KEY_OR_CLOSE : S_VAL_OR_CLOSE;
				continue;
			}
			u8 k = J_NONE;
			u32 e = lex_scalar(s, n, p, &k, &x->esc);
			if (!e) return -1;
			x->kind = k;
			x->len = e - p;
			p = e;
			break;
		}
		case S_KEY_OR_CLOSE:
		case S_KEY: {
			if (st == S_KEY_OR_CLOSE && c == '}') { dep--; p++; break; }
			if (c != '"') return -1;
			u32 e = lex_string(s, n, p, &kesc);
			if (!e) return -1;
			koff = p;
			klen = e - p;
			p = e;
			st = S_COLON;
			continue;
		}
		case S_COLON:
			if (c != ':') return -1;
			p++;
			st = S_VAL;
			continue;
		case S_NEXT: {
			u8 tk = d->nd[stk[dep - 1].node].kind;
			if (c == ',') { p++; st = tk == J_OBJ ? S_KEY : S_VAL; continue; }
			if ((c == '}' && tk == J_OBJ) || (c == ']' && tk == J_ARR)) { dep--; p++; break; }
			return -1;
		}
		default:
			return -1;                   /* S_END: data after the document */
		}
		st = dep ? S_NEXT : S_END;       /* a value was completed */
	}
	return st == S_END ? 0 : -1;
}

/* the code point of the (valid) key/string character at t[*i], advancing *i; a surrogate escape is returned as is — it
   is never printable ASCII, which is all the comparisons below need */
static u32 next_cp(const char *t, u32 *i)
{
	u8 c = (u8)t[*i];
	if (c != '\\') { (*i)++; return c; }
	u8 e = (u8)t[*i + 1];
	if (e == 'u') {
		u32 cp = hexval((u8)t[*i + 2]) << 12 | hexval((u8)t[*i + 3]) << 8 | hexval((u8)t[*i + 4]) << 4 | hexval((u8)t[*i + 5]);
		*i += 6;
		return cp;
	}
	*i += 2;
	switch (e) {
	case 'b': return 8;
	case 'f': return 12;
	case 'n': return 10;
	case 'r': return 13;
	case 't': return 9;
	default: return e;               /* '"' '\\' '/' */
	}
}

/* Does the string token t (quotes included) decode to name (nlen bytes of PRINTABLE ASCII)? Exactly Python's str equality
   for such a name: a code point outside 0x20-0x7e never equals one of its bytes (a raw byte is its latin-1 code point). */
static bool key_eq(const char *t, u32 tlen, bool esc, const char *name, u32 nlen)
{
	if (!esc) return tlen - 2 == nlen && memcmp(t + 1, name, nlen) == 0;   /* raw bytes: each is its code point */
	u32 i = 1, end = tlen - 1, j = 0;
	while (i < end) {
		u32 cp = next_cp(t, &i);
		if (j >= nlen || cp != (u8)name[j]) return false;
		j++;
	}
	return j == nlen;
}

/* the decoded bytes of a string token (*out_len of them, NOT NUL-terminated: without an escape they are the token's own);
   NULL when a character is outside printable ASCII (or no memory) */
static const char *decode_printable(struct arena *a, const char *t, u32 tlen, bool esc, u32 *out_len)
{
	if (!esc) {
		for (u32 i = 1; i + 1 < tlen; i++)
			if ((u8)t[i] < 0x20 || (u8)t[i] > 0x7e) return NULL;
		*out_len = tlen - 2;
		return t + 1;
	}
	char *o = arena_alloc(a, tlen + 1, 1);
	if (!o) return NULL;
	u32 i = 1, end = tlen - 1, j = 0;
	while (i < end) {
		u32 cp = next_cp(t, &i);
		if (cp < 0x20 || cp > 0x7e) return NULL;
		o[j++] = (char)cp;
	}
	o[j] = 0;
	*out_len = j;
	return o;
}

/* ------------------------------------------------------------------------------------------------ the schema */
enum { SP_LEAF = 1, SP_LIST, SP_OBJ, SP_MAP };
enum { B_INT = 1, B_NUM, B_STR, B_BOOL, B_SCALAR };
enum { C_DIAG = 0, C_PERSONAL, C_SECRET, C_OWN, C_AUTH };
struct spec;
struct skey { const char *name, *tok; u32 nlen, toklen; struct spec *sp; };
struct spec {
	u8 kind, base, nullable, diag, state;   /* diag: a leaf KEPT in this run's mode; state: 0 new, 1 compiling, 2 done */
	u8 cls;
	const char *inst;                       /* SP_OBJ: its "__installed__" member path (NULL: none), inst_len bytes */
	u32 inst_len;
	struct spec *item;                      /* SP_LIST, SP_MAP */
	struct skey *keys;                      /* SP_OBJ: every key but __nullable__ (a repeated key: its last value) */
	u32 nk;
};

struct ctx {
	struct arena a;
	struct jdoc sch, doc;
	struct spec **memo;                     /* per schema node */
	struct arena *ka;                       /* where the compiled specs and keys go: &a here, the library's own */
	struct spec *leaves[64];                /* the library's shared leaves (leaf_keep) */
	u32 nleaf;
	u32 defs;                               /* the schema's defs object (0 = none) */
	const char *err;
	strbuf *out;
	bool keep_personal;                     /* --keep-personal: personal leaves kept too (secret never) */
	bool inst;                              /* emitting under an object that says its model document is installed */
};

static int fail(struct ctx *c, const char *msg) { if (!c->err) c->err = msg; return -1; }

/* the LAST member of object node o whose key is name (Python's dict), or 0 */
static u32 obj_get(const struct jdoc *d, u32 o, const char *name, u32 nlen)
{
	u32 hit = 0;
	for (u32 m = d->nd[o].kid; m; m = d->nd[m].next)
		if (key_eq(d->s + d->nd[m].koff, d->nd[m].klen, d->nd[m].kesc, name, nlen)) hit = m;
	return hit;
}

static bool bytes_eq(const char *a, u32 an, const char *b, u32 bn) { return an == bn && memcmp(a, b, an) == 0; }

/* status_check._leaf + the .uc's leaf(): "<type>[?]|<class>" */
static int leaf(struct ctx *c, struct spec *sp, const char *v, u32 vl)
{
	u32 bar = 0;
	while (bar < vl && v[bar] != '|') bar++;
	if (bar == vl) return fail(c, "schema: a leaf without a class");
	const char *cls = v + bar + 1;
	u32 cl = vl - bar - 1, tl = bar, bl = bar;
	while (bl && v[bl - 1] == '?') bl--;
	if (bytes_eq(v, bl, "int", 3)) sp->base = B_INT;
	else if (bytes_eq(v, bl, "num", 3)) sp->base = B_NUM;
	else if (bytes_eq(v, bl, "str", 3)) sp->base = B_STR;
	else if (bytes_eq(v, bl, "bool", 4)) sp->base = B_BOOL;
	else if (bytes_eq(v, bl, "scalar", 6)) sp->base = B_SCALAR;
	else return fail(c, "schema: a leaf with an invalid type or class");
	if (bytes_eq(cls, cl, "diagnostic", 10)) { sp->diag = 1; sp->cls = C_DIAG; }
	else if (bytes_eq(cls, cl, "personal", 8)) { sp->diag = c->keep_personal; sp->cls = C_PERSONAL; }
	else if (bytes_eq(cls, cl, "own", 3)) sp->cls = C_OWN;
	else if (bytes_eq(cls, cl, "authored", 8)) sp->cls = C_AUTH;
	else if (bytes_eq(cls, cl, "secret", 6)) sp->cls = C_SECRET;
	else return fail(c, "schema: a leaf with an invalid type or class");
	if (tl - bl > 1) return fail(c, "schema: an unknown type");     /* "int??" */
	sp->nullable = tl != bl;
	sp->kind = SP_LEAF;
	return 0;
}

static struct spec *compile_node(struct ctx *c, u32 x, int depth);

/* a compiled leaf where the compiled schema keeps it: in this program it already is (one arena); in the library the
   leaves are SHARED — one spec per distinct (type, nullable, class, kept) of the ~2,900 leaf strings in v1, which hold a few
   dozen — so the kept mapping holds the schema's shape, not one copy of a leaf per field */
static struct spec *leaf_keep(struct ctx *c, struct spec *sp)
{
	if (c->ka == &c->a) return sp;
	for (u32 i = 0; i < c->nleaf; i++) {
		struct spec *l = c->leaves[i];
		if (l->base == sp->base && l->nullable == sp->nullable && l->diag == sp->diag && l->cls == sp->cls) return l;
	}
	struct spec *k = arena_alloc(c->ka, sizeof *k, 8);
	if (!k) return NULL;
	*k = *sp;
	if (c->nleaf < ARRAY_LEN(c->leaves)) c->leaves[c->nleaf++] = k;
	return k;
}

/* a key the compiled schema keeps, re-homed in c->ka when that is not the schema's own arena (the library, which unmaps
   the schema's text and tree once it is compiled): the token copied, the name pointing into the copy or copied decoded */
static bool key_keep(struct ctx *c, struct skey *k)
{
	if (c->ka == &c->a) return true;
	const char *tok = arena_strndup(c->ka, k->tok, k->toklen);
	const char *name = !tok ? NULL : k->name == k->tok + 1 ? tok + 1 : arena_strndup(c->ka, k->name, k->nlen);
	if (!name) return false;
	k->tok = tok;
	k->name = name;
	return true;
}

/* a spec as found in the schema: "$name" is resolved ONCE (status_check._resolve), then compiled */
static struct spec *compile(struct ctx *c, u32 x, int depth)
{
	const struct jdoc *d = &c->sch;
	if (depth > SPEC_MAX_DEPTH) { fail(c, "schema: nested too deep (or a $reference cycle)"); return NULL; }
	u32 nl = 0;
	const struct jn *n = &d->nd[x];
	const char *name = n->kind == J_STR && (n->esc || (n->len > 2 && d->s[n->off + 1] == '$'))
	                   ? decode_printable(&c->a, d->s + n->off, n->len, n->esc, &nl) : NULL;
	if (name && nl && name[0] == '$') {                  /* decoded first: "\u0024x" is a reference too, as in Python */
		u32 def = c->defs ? obj_get(d, c->defs, name + 1, nl - 1) : 0;
		if (!def) { fail(c, "schema: an undefined $reference"); return NULL; }
		x = def;
	}
	return compile_node(c, x, depth);
}

static struct spec *compile_node(struct ctx *c, u32 x, int depth)
{
	const struct jdoc *d = &c->sch;
	struct spec *sp = c->memo[x];
	if (sp) {
		if (sp->state == 2) return sp;
		fail(c, "schema: a $reference cycle");
		return NULL;
	}
	const struct jn *n = &d->nd[x];
	sp = arena_zalloc(n->kind == J_STR ? &c->a : c->ka, sizeof *sp, 8);     /* a leaf: kept by leaf_keep */
	if (!sp) { fail(c, "out of memory"); return NULL; }
	c->memo[x] = sp;
	sp->state = 1;
	if (n->kind == J_STR) {
		u32 vl;
		const char *v = decode_printable(&c->a, d->s + n->off, n->len, n->esc, &vl);
		if (!v) { fail(c, "schema: a leaf with an invalid type or class"); return NULL; }
		if (leaf(c, sp, v, vl)) return NULL;
		if (!(sp = c->memo[x] = leaf_keep(c, sp))) { fail(c, "out of memory"); return NULL; }
	} else if (n->kind == J_ARR) {
		u32 i0 = n->kid, i1 = i0 ? d->nd[i0].next : 0;
		if (!i1) { fail(c, "schema: a list spec without an item"); return NULL; }
		/* ["map", spec] (status_check._is_map: the first element IS the string "map", escapes decoded) */
		sp->kind = d->nd[i0].kind == J_STR && key_eq(d->s + d->nd[i0].off, d->nd[i0].len, d->nd[i0].esc, "map", 3) ? SP_MAP : SP_LIST;
		sp->item = compile(c, i1, depth + 1);
		if (!sp->item) return NULL;
	} else if (n->kind == J_OBJ) {
		u32 nk = 0;
		for (u32 m = n->kid; m; m = d->nd[m].next) nk++;
		sp->kind = SP_OBJ;
		sp->keys = arena_zalloc(c->ka, (nk ? nk : 1) * (u32)sizeof *sp->keys, 8);
		if (!sp->keys) { fail(c, "out of memory"); return NULL; }
		for (u32 m = n->kid; m; m = d->nd[m].next) {
			struct skey k = { 0 };
			k.tok = d->s + d->nd[m].koff;
			k.toklen = d->nd[m].klen;
			k.name = decode_printable(&c->a, k.tok, k.toklen, d->nd[m].kesc, &k.nlen);
			if (!k.name) { fail(c, "schema: an object key outside printable ASCII"); return NULL; }
			if (obj_get(d, x, k.name, k.nlen) != m) continue;        /* a repeated key: its last value only */
			if (bytes_eq(k.name, k.nlen, "__nullable__", 12) || bytes_eq(k.name, k.nlen, "__optional__", 12)) continue;
			if (bytes_eq(k.name, k.nlen, "__installed__", 13)) {   /* the member path that says it */
				const struct jn *iv = &d->nd[m];
				if (iv->kind != J_STR) { fail(c, "schema: \"__installed__\" is not a member path"); return NULL; }
				const char *ip = decode_printable(&c->a, d->s + iv->off, iv->len, iv->esc, &sp->inst_len);
				char *kp = ip ? arena_alloc(c->ka, sp->inst_len + 1, 1) : NULL;   /* (kept: the library unmaps the schema's text) */
				if (!kp) { fail(c, "schema: \"__installed__\" outside printable ASCII"); return NULL; }
				memcpy(kp, ip, sp->inst_len); kp[sp->inst_len] = 0;
				sp->inst = kp;
				continue;
			}
			k.sp = compile(c, m, depth + 1);
			if (!k.sp) return NULL;
			if (!key_keep(c, &k)) { fail(c, "out of memory"); return NULL; }
			sp->keys[sp->nk++] = k;
		}
		/* status_check._check_own: an object holding an own leaf (or a list of own scalars) classes "class" str|diagnostic */
		bool own = false, cls_ok = false;
		for (u32 i = 0; i < sp->nk; i++) {
			const struct spec *v = sp->keys[i].sp;
			if (v->kind == SP_LIST) v = v->item;
			if (v->kind == SP_LEAF && v->cls == C_OWN) own = true;
			const struct spec *k = sp->keys[i].sp;
			if (bytes_eq(sp->keys[i].name, sp->keys[i].nlen, "class", 5) && k->kind == SP_LEAF && k->base == B_STR &&
			    !k->nullable && k->cls == C_DIAG) cls_ok = true;
		}
		if (own && !cls_ok) { fail(c, "schema: an object with an own leaf needs \"class\": \"str|diagnostic\""); return NULL; }
	} else {
		fail(c, "schema: a spec that is neither a leaf, a list nor an object");
		return NULL;
	}
	sp->state = 2;
	return sp;
}

/* ------------------------------------------------------------------------------------------------ the strip */
static bool type_ok(const struct spec *l, const struct jn *v)
{
	switch (v->kind) {
	case J_NULL: return l->nullable;
	case J_INT: return l->base == B_INT || l->base == B_NUM || l->base == B_SCALAR;
	case J_FLOAT: return l->base == B_NUM || l->base == B_SCALAR;
	case J_STR: return l->base == B_STR || l->base == B_SCALAR;
	case J_TRUE:
	case J_FALSE: return l->base == B_BOOL || l->base == B_SCALAR;
	default: return false;               /* an object or a list is no leaf value */
	}
}

/* status_check._own_ok for object node obj: its "class" member (the last) a string this mode keeps, "secret" absent or false */
static bool own_ok(const struct ctx *c, u32 obj)
{
	const struct jdoc *d = &c->doc;
	u32 k = obj_get(d, obj, "class", 5), s = obj_get(d, obj, "secret", 6);
	if (!k || d->nd[k].kind != J_STR) return false;
	const char *t = d->s + d->nd[k].off;
	u32 tl = d->nd[k].len;
	bool esc = d->nd[k].esc;
	if (!key_eq(t, tl, esc, "diagnostic", 10) && !(c->keep_personal && key_eq(t, tl, esc, "personal", 8))) return false;
	return !s || d->nd[s].kind == J_FALSE;
}

/* a leaf's keep flag in this object: an own leaf follows its object (own), an authored one its object's verdict (auth), any other
   its class in this mode */
static bool leaf_keeps(const struct spec *l, bool own, bool auth) { return l->cls == C_OWN ? own : l->cls == C_AUTH ? auth : l->diag; }

/* status_check._installed: object obj says its model document is installed — the member path p (dot-separated) is true */
static bool installed(const struct ctx *c, u32 obj, const char *p, u32 pl)
{
	const struct jdoc *d = &c->doc;
	u32 x = obj;
	for (u32 i = 0; p && i < pl; ) {
		u32 j = i;
		while (j < pl && p[j] != '.') j++;
		if (!x || d->nd[x].kind != J_OBJ) return false;
		x = obj_get(d, x, p + i, j - i);
		i = j + 1;
	}
	return p && x && d->nd[x].kind == J_TRUE;
}
/* status_check._strip's verdict on an object's authored leaves: this mode keeps personal, or no installed model document above,
   or the object's own "source" is the shipped library's / the module's ("family", "module") */
static bool auth_ok(const struct ctx *c, u32 obj)
{
	if (c->keep_personal || !c->inst) return true;
	const struct jdoc *d = &c->doc;
	u32 s = obj_get(d, obj, "source", 6);
	if (!s || d->nd[s].kind != J_STR) return false;
	const char *t = d->s + d->nd[s].off;
	return key_eq(t, d->nd[s].len, d->nd[s].esc, "family", 6) || key_eq(t, d->nd[s].len, d->nd[s].esc, "module", 6);
}

/* status_check._strip's keep flag, decided before anything is printed (own: the enclosing object passed own_ok; auth: auth_ok) */
static bool keeps(const struct ctx *c, const struct spec *sp, const struct jn *v, bool own, bool auth)
{
	if (sp->kind == SP_LEAF) return leaf_keeps(sp, own, auth) && type_ok(sp, v);
	if (sp->kind == SP_LIST) {
		if (v->kind != J_ARR) return false;
		if (sp->item->kind != SP_LEAF) return true;
		if (!leaf_keeps(sp->item, own, auth)) return false;
		for (u32 x = v->kid; x; x = c->doc.nd[x].next)
			if (!type_ok(sp->item, &c->doc.nd[x])) return false;
		return true;
	}
	if (sp->kind == SP_MAP) return v->kind == J_OBJ;
	return v->kind == J_NULL || v->kind == J_OBJ;      /* a null object carries nothing */
}

static void put_tok(struct ctx *c, const struct jn *v) { sb_putn(c->out, c->doc.s + v->off, v->len); }

static int emit_obj(struct ctx *c, const struct skey *keys, u32 nk, u32 obj, const char *ip, u32 ipl);
static int emit_map(struct ctx *c, const struct spec *item, u32 obj);

static int emit(struct ctx *c, const struct spec *sp, u32 vi)
{
	const struct jn *v = &c->doc.nd[vi];
	if (sp->kind == SP_LEAF) { put_tok(c, v); return 0; }
	if (sp->kind == SP_LIST) {
		sb_putc(c->out, '[');
		bool first = true;
		for (u32 x = v->kid; x; x = c->doc.nd[x].next) {
			if (sp->item->kind != SP_LEAF && !keeps(c, sp->item, &c->doc.nd[x], false, true)) continue;
			if (!first) sb_putc(c->out, ',');
			first = false;
			if (emit(c, sp->item, x)) return -1;
		}
		sb_putc(c->out, ']');
		return 0;
	}
	if (sp->kind == SP_MAP) return emit_map(c, sp->item, vi);
	if (v->kind == J_NULL) { put_tok(c, v); return 0; }
	return emit_obj(c, sp->keys, sp->nk, vi, sp->inst, sp->inst_len);
}

/* a map key: its decoded bytes when they are 1-64 characters of [A-Za-z0-9_.-] (MAP_KEY), else NULL (the member is dropped) */
static const char *map_key(struct ctx *c, u32 m, u32 *len)
{
	const struct jn *x = &c->doc.nd[m];
	const char *k = decode_printable(&c->a, c->doc.s + x->koff, x->klen, x->kesc, len);
	if (!k || !*len || *len > 64) return NULL;
	for (u32 i = 0; i < *len; i++) {
		u8 ch = (u8)k[i];
		if (!(is_digit(ch) || (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || ch == '_' || ch == '.' || ch == '-')) return NULL;
	}
	return k;
}

/* a ["map", item] object: every member with a MAP_KEY key, at its FIRST position with its LAST value (Python's dict), the key
   printed decoded (as the .uc's %J prints it); quadratic in the member count (the producers' maps hold <= ~100 members) */
static int emit_map(struct ctx *c, const struct spec *item, u32 obj)
{
	u32 mark = arena_mark(&c->a), n = 0;
	const struct jdoc *d = &c->doc;
	for (u32 m = d->nd[obj].kid; m; m = d->nd[m].next) n++;
	const char **kn = arena_zalloc(&c->a, (n + 1) * (u32)sizeof *kn, 8);
	u32 *kl = arena_zalloc(&c->a, (n + 1) * 4, 4), *node = arena_zalloc(&c->a, (n + 1) * 4, 4);
	if (!kn || !kl || !node) return fail(c, "out of memory");
	u32 i = 0;
	for (u32 m = d->nd[obj].kid; m; m = d->nd[m].next, i++) { node[i] = m; kn[i] = map_key(c, m, &kl[i]); }
	sb_putc(c->out, '{');
	bool sep = false;
	for (i = 0; i < n; i++) {
		if (!kn[i]) continue;
		bool seen = false;
		for (u32 j = 0; j < i && !seen; j++) seen = kn[j] && bytes_eq(kn[i], kl[i], kn[j], kl[j]);
		if (seen) continue;                               /* its value was printed at the first position */
		u32 last = node[i];
		for (u32 j = i + 1; j < n; j++) if (kn[j] && bytes_eq(kn[i], kl[i], kn[j], kl[j])) last = node[j];
		if (!keeps(c, item, &d->nd[last], false, true)) continue;
		if (sep) sb_putc(c->out, ',');
		sep = true;
		sb_putc(c->out, '"');
		sb_putn(c->out, kn[i], kl[i]);
		sb_puts(c->out, "\":");
		if (emit(c, item, last)) return -1;
	}
	sb_putc(c->out, '}');
	arena_rewind(&c->a, mark);
	return 0;
}

/* an object: each schema key present keeps its FIRST position and takes its LAST value; everything else is dropped */
static int emit_obj(struct ctx *c, const struct skey *keys, u32 nk, u32 obj, const char *ip, u32 ipl)
{
	u32 mark = arena_mark(&c->a);
	u32 *first = arena_zalloc(&c->a, (nk + 1) * 4, 4), *last = arena_zalloc(&c->a, (nk + 1) * 4, 4);
	u32 *order = arena_zalloc(&c->a, (nk + 1) * 4, 4);
	if (!first || !last || !order) return fail(c, "out of memory");
	const struct jdoc *d = &c->doc;
	u32 np = 0;
	for (u32 m = d->nd[obj].kid; m; m = d->nd[m].next) {
		const char *t = d->s + d->nd[m].koff;
		u32 tl = d->nd[m].klen;
		bool esc = d->nd[m].kesc;
		for (u32 k = 0; k < nk; k++) {
			if (!key_eq(t, tl, esc, keys[k].name, keys[k].nlen)) continue;
			if (!first[k]) { first[k] = m; order[np++] = k; }    /* members come in document order */
			last[k] = m;
			break;
		}
	}
	bool own = own_ok(c, obj);                            /* for this object's own leaves */
	bool was = c->inst;                                   /* an installed model document from here down */
	if (ip && installed(c, obj, ip, ipl)) c->inst = true;
	bool auth = auth_ok(c, obj);
	sb_putc(c->out, '{');
	bool sep = false;
	for (u32 i = 0; i < np; i++) {
		const struct skey *k = &keys[order[i]];
		const struct jn *v = &d->nd[last[order[i]]];
		if (!keeps(c, k->sp, v, own, auth)) continue;
		if (sep) sb_putc(c->out, ',');
		sep = true;
		sb_putn(c->out, k->tok, k->toklen);
		sb_putc(c->out, ':');
		if (emit(c, k->sp, last[order[i]])) return -1;
	}
	sb_putc(c->out, '}');
	c->inst = was;
	arena_rewind(&c->a, mark);
	return 0;
}

/* ------------------------------------------------------------------------------------------------ the entry */
/* The work memory omng_strip_run needs for these two inputs (bytes; an over-estimate). */
static u32 omng_strip_need(u32 slen, u32 dlen)
{
	u64 sn = value_bound(slen), dn = value_bound(dlen);
	u64 per = sizeof(struct jn) + sizeof(struct frame) + 8;
	u64 need = (sn + dn) * per + sn * (sizeof(struct spec) + sizeof(struct skey) + sizeof(void *) + 32) + 6ull * slen
	           + (u64)dlen * 7 + 256 * 1024;
	return need > 0xffff0000u ? 0 : (u32)need;
}

static int schema_parse(struct ctx *c, const char *schema, u32 slen, u32 *env, u32 *tools, const char **err)
{
	c->sch.s = schema;
	c->sch.n = slen;
	c->sch.cap = value_bound(slen);
	c->sch.nd = arena_alloc(&c->a, c->sch.cap * (u32)sizeof(struct jn), 8);
	u32 mark = arena_mark(&c->a);
	struct frame *stk = arena_alloc(&c->a, c->sch.cap * (u32)sizeof(struct frame), 8);
	if (!c->sch.nd || !stk) { *err = "out of memory"; return -1; }
	if (parse(&c->sch, stk)) { *err = "the schema is not JSON"; return -1; }
	arena_rewind(&c->a, mark);
	c->memo = arena_zalloc(&c->a, c->sch.nn * (u32)sizeof(struct spec *), 8);
	if (!c->memo) { *err = "out of memory"; return -1; }
	u32 root = c->sch.root;
	*env = *tools = 0;
	if (c->sch.nd[root].kind == J_OBJ) {
		*env = obj_get(&c->sch, root, "envelope", 8);
		*tools = obj_get(&c->sch, root, "tools", 5);
		c->defs = obj_get(&c->sch, root, "defs", 4);
		if (c->defs && c->sch.nd[c->defs].kind != J_OBJ) c->defs = 0;
	}
	if (!*env || !*tools || c->sch.nd[*env].kind != J_OBJ || c->sch.nd[*tools].kind != J_OBJ) {
		*err = "the schema has no envelope or tools";
		return -1;
	}
	return 0;
}

/* the schema's "bare" list (tools whose document is the section itself, no envelope): every entry a string naming a tool;
   *bare = it names `tool` (tl bytes; "" names none) */
static int schema_bare(struct ctx *c, u32 tools, const char *tool, u32 tl, bool *bare_out, const char **err)
{
	bool bare = false;
	u32 root = c->sch.root;
	u32 bl = c->sch.nd[root].kind == J_OBJ ? obj_get(&c->sch, root, "bare", 4) : 0;
	if (bl) {
		if (c->sch.nd[bl].kind != J_ARR) { *err = "schema: \"bare\" is not a list"; return -1; }
		for (u32 m = c->sch.nd[bl].kid; m; m = c->sch.nd[m].next) {
			u32 nl;
			const char *nm = c->sch.nd[m].kind == J_STR ? decode_printable(&c->a, c->sch.s + c->sch.nd[m].off, c->sch.nd[m].len, c->sch.nd[m].esc, &nl) : NULL;
			u32 t = nm ? obj_get(&c->sch, tools, nm, nl) : 0;
			if (!t || c->sch.nd[t].kind != J_OBJ) { *err = "schema: a bare tool that is not a tool"; return -1; }
			if (bytes_eq(nm, nl, tool, tl)) bare = true;
		}
	}
	*bare_out = bare;
	return 0;
}

static int schema_compile(struct ctx *c, u32 env, u32 tools, const char *tool, bool *bare, u32 *ne, const char **err)
{
	if (schema_bare(c, tools, tool, (u32)strlen(tool), bare, err)) return -1;
	/* every tool and every envelope entry is checked, whichever tool this run strips (status_check's import-time check) */
	*ne = 0;
	for (u32 pass = 0; pass < 2; pass++)
		for (u32 m = c->sch.nd[pass ? env : tools].kid; m; m = c->sch.nd[m].next) {
			u32 nl;
			const char *nm = decode_printable(&c->a, c->sch.s + c->sch.nd[m].koff, c->sch.nd[m].klen, c->sch.nd[m].kesc, &nl);
			if (!nm) { *err = "schema: an object key outside printable ASCII"; return -1; }
			*ne += pass;
			if (obj_get(&c->sch, pass ? env : tools, nm, nl) != m) continue;   /* a repeated key: its last value only */
			if (!compile(c, m, 0)) { *err = c->err; return -1; }
		}
	return 0;
}

static int strip_body(struct ctx *c, const struct skey *top, u32 nt, const struct spec *tsp, bool bare, const char *doc, u32 dlen,
                      const char **out_s, u32 *out_n, const char **err);

#ifndef OMNG_STRIP_LIB                    /* the program builds the top level from the tree; the library from its tables */
static int strip_doc(struct ctx *c, u32 env, u32 ts, const char *tool, bool bare, u32 ne, const char *doc, u32 dlen,
                     const char **out_s, u32 *out_n, const char **err)
{
	u32 tl = (u32)strlen(tool);
	/* the top level: the tool's section first (`if k == tool`), then every envelope key but one named like the tool */
	struct skey *top = arena_zalloc(&c->a, (ne + 1) * (u32)sizeof *top, 8);
	if (!top) { *err = "out of memory"; return -1; }
	u32 nt = 0;
	top[nt].tok = c->sch.s + c->sch.nd[ts].koff;
	top[nt].toklen = c->sch.nd[ts].klen;
	top[nt].name = tool;
	top[nt].nlen = tl;
	top[nt++].sp = c->memo[ts];
	for (u32 m = c->sch.nd[env].kid; m; m = c->sch.nd[m].next) {
		struct skey k = { 0 };
		k.tok = c->sch.s + c->sch.nd[m].koff;
		k.toklen = c->sch.nd[m].klen;
		k.name = decode_printable(&c->a, k.tok, k.toklen, c->sch.nd[m].kesc, &k.nlen);
		if (!k.name || obj_get(&c->sch, env, k.name, k.nlen) != m || bytes_eq(k.name, k.nlen, tool, tl)) continue;
		k.sp = compile(c, m, 0);
		if (!k.sp) { *err = c->err; return -1; }
		top[nt++] = k;
	}
	return strip_body(c, top, nt, c->memo[ts], bare, doc, dlen, out_s, out_n, err);
}
#endif

/* the document parsed and stripped: the top level `top` (the tool's section first), or with bare the tool's spec tsp alone */
static int strip_body(struct ctx *c, const struct skey *top, u32 nt, const struct spec *tsp, bool bare, const char *doc, u32 dlen,
                      const char **out_s, u32 *out_n, const char **err)
{
	/* the document */
	c->doc.s = doc;
	c->doc.n = dlen;
	c->doc.cap = value_bound(dlen);
	c->doc.nd = arena_alloc(&c->a, c->doc.cap * (u32)sizeof(struct jn), 8);
	u32 mark = arena_mark(&c->a);
	struct frame *stk = arena_alloc(&c->a, c->doc.cap * (u32)sizeof(struct frame), 8);
	if (!c->doc.nd || !stk) { *err = "out of memory"; return -1; }
	if (parse(&c->doc, stk)) { *err = "the document is not strict JSON"; return -1; }
	arena_rewind(&c->a, mark);
	if (c->doc.nd[c->doc.root].kind != J_OBJ) { *err = "the document is not a JSON object"; return -1; }
	u32 ocap = dlen * 7 + 64;
	char *ob = arena_alloc(&c->a, ocap, 1);
	if (!ob) { *err = "out of memory"; return -1; }
	strbuf out;
	sb_init(&out, ob, ocap);
	c->out = &out;
	c->inst = false;
	int er = bare ? emit_obj(c, tsp->keys, tsp->nk, c->doc.root, tsp->inst, tsp->inst_len) : emit_obj(c, top, nt, c->doc.root, NULL, 0);
	if (er) { *err = c->err ? c->err : "strip failed"; return -1; }
	/* an allocation that failed on the way (map_key's decoded key, the program's envelope key) dropped a member instead of
	   refusing: the arena's latch makes every exhausted arena a refusal */
	if (c->a.failed) { *err = "out of memory"; return -1; }
	sb_putc(&out, '\n');
	if (!sb_ok(&out)) { *err = "the output does not fit"; return -1; }
	*out_s = ob;
	*out_n = out.len;
	return 0;
}

#ifndef OMNG_STRIP_LIB
/* Strip doc for tool by the schema, into *out_s, *out_n (inside work). 0, or -1 with *err set (never quoting the document).
   The checks in this order: the schema's JSON and shape, the tool, the "bare" list and every spec, then the document. */
static int omng_strip_run(const char *schema, u32 slen, const char *tool, const char *doc, u32 dlen, void *work, u32 wsize,
                          bool keep_personal, const char **out_s, u32 *out_n, const char **err)
{
	struct ctx c;
	memset(&c, 0, sizeof c);
	c.keep_personal = keep_personal;
	arena_init(&c.a, work, wsize);
	c.ka = &c.a;
	u32 env, tools, ne;
	bool bare;
	if (schema_parse(&c, schema, slen, &env, &tools, err)) return -1;
	u32 ts = obj_get(&c.sch, tools, tool, (u32)strlen(tool));
	if (!ts || c.sch.nd[ts].kind != J_OBJ) { *err = "unknown tool (not in the schema's tools)"; return -1; }
	if (schema_compile(&c, env, tools, tool, &bare, &ne, err)) return -1;
	return strip_doc(&c, env, ts, tool, bare, ne, doc, dlen, out_s, out_n, err);
}
#endif

#ifdef OMNG_STRIP_LIB
#include <errno.h>
#include <stdlib.h>
#include "omng_strip.h"

struct lib_tool { struct skey k; bool obj, bare; };
struct omng_strip_schema {
	bool keep_personal;
	struct lib_tool *tools;               /* in the kept mapping */
	struct skey *env;
	u32 ntools, nenv;
	void *map;                            /* the kept mapping: specs, keys, their tokens, the two tables */
	size_t map_len;
};

static void *lib_map(size_t n)
{
	void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	return p == MAP_FAILED ? NULL : p;
}

static size_t lib_page(void)
{
	long p = sysconf(_SC_PAGESIZE);
	return p > 0 ? (size_t)p : 4096;
}

/* slurp() as this program reads its inputs (a regular file of at most 1 MiB; a read error, or a file that grew while read,
   refused) into a fresh mapping of the text + 1 + extra(size) bytes (*map_len) */
static char *lib_slurp(const char *path, u32 *len, u32 (*extra)(u32 size), size_t *map_len, struct stat *st)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) return NULL;
	char *b = NULL;
	struct stat s;
	if (fstat(fd, &s) == 0 && S_ISREG(s.st_mode) && s.st_size <= STRIP_MAX_FILE) {
		u32 x = extra ? extra((u32)s.st_size) : 0;
		size_t n = (size_t)s.st_size + 1 + x;
		if ((!extra || x) && (b = lib_map(n))) {
			size_t got = 0;
			ssize_t r = 0;
			while (got < (size_t)s.st_size + 1 && ((r = read(fd, b + got, (size_t)s.st_size + 1 - got)) > 0 || (r < 0 && errno == EINTR)))
				if (r > 0) got += (size_t)r;
			if (r < 0 || got > (size_t)s.st_size) { munmap(b, n); b = NULL; }
			else { *len = (u32)got; *map_len = n; if (st) *st = s; }
		}
	}
	close(fd);
	return b;
}

/* the schema's scratch mapping after its text: alignment + the arena (omng_strip_need with no document; 0 = too big) */
static u32 lib_schema_extra(u32 size) { u32 n = omng_strip_need(size, 0); return n ? n + 8 : 0; }

/* the tool and envelope tables, in the kept arena (c->ka) */
static int lib_tables(struct ctx *c, struct omng_strip_schema *s, u32 env, u32 tools, const char **err)
{
	const struct jdoc *d = &c->sch;
	u32 n = 0;
	for (u32 m = d->nd[tools].kid; m; m = d->nd[m].next) n++;
	s->tools = arena_zalloc(c->ka, (n + 1) * (u32)sizeof *s->tools, 8);
	n = 0;
	for (u32 m = d->nd[env].kid; m; m = d->nd[m].next) n++;
	s->env = arena_zalloc(c->ka, (n + 1) * (u32)sizeof *s->env, 8);
	if (!s->tools || !s->env) { *err = "out of memory"; return -1; }
	for (u32 pass = 0; pass < 2; pass++)
		for (u32 m = d->nd[pass ? env : tools].kid; m; m = d->nd[m].next) {
			struct skey k = { 0 };
			k.tok = d->s + d->nd[m].koff;
			k.toklen = d->nd[m].klen;
			k.name = decode_printable(&c->a, k.tok, k.toklen, d->nd[m].kesc, &k.nlen);
			if (!k.name) { *err = "schema: an object key outside printable ASCII"; return -1; }
			if (obj_get(d, pass ? env : tools, k.name, k.nlen) != m) continue;   /* a repeated key: its last value only */
			k.sp = compile(c, m, 0);         /* compiled already (schema_compile): the memo's spec */
			if (!k.sp) { *err = c->err; return -1; }
			if (!key_keep(c, &k)) { *err = "out of memory"; return -1; }
			if (pass) { s->env[s->nenv++] = k; continue; }
			struct lib_tool *t = &s->tools[s->ntools++];
			t->k = k;
			t->obj = d->nd[m].kind == J_OBJ;
			if (schema_bare(c, tools, k.name, k.nlen, &t->bare, err)) return -1;
		}
	return 0;
}

struct omng_strip_schema *omng_strip_schema_load(const char *path, int keep_personal, struct stat *st, const char **err)
{
	struct omng_strip_schema *s = calloc(1, sizeof *s);
	if (!s) { *err = "out of memory"; return NULL; }
	u32 slen = 0;
	size_t tlen = 0;
	struct stat fst;
	char *text = lib_slurp(path, &slen, lib_schema_extra, &tlen, &fst);
	if (!text) { free(s); *err = "cannot read the schema (or it is over 1 MiB)"; return NULL; }
	if (st) *st = fst;
	u32 need = omng_strip_need(slen, 0);
	s->map = need ? lib_map(need) : NULL;
	if (!s->map) { munmap(text, tlen); free(s); *err = "out of memory"; return NULL; }
	s->map_len = need;
	s->keep_personal = keep_personal != 0;
	struct ctx c;
	struct arena keep;
	memset(&c, 0, sizeof c);
	c.keep_personal = s->keep_personal;
	u32 off = (slen + 1 + 7) & ~7u;
	arena_init(&c.a, text + off, (u32)(tlen - off));
	arena_init(&keep, s->map, need);
	c.ka = &keep;
	u32 env, tools, ne;
	bool bare;
	int rc = schema_parse(&c, text, slen, &env, &tools, err) || schema_compile(&c, env, tools, "", &bare, &ne, err) ||
	         lib_tables(&c, s, env, tools, err);
	munmap(text, tlen);                   /* the text, its tree and the memo: nothing kept points into them */
	if (rc) { munmap(s->map, s->map_len); free(s); return NULL; }
	size_t pg = lib_page(), used = (keep.used + pg - 1) & ~(pg - 1);
	if (used < s->map_len) { munmap((char *)s->map + used, s->map_len - used); s->map_len = used; }
	mprotect(s->map, s->map_len, PROT_READ);
	return s;
}

void omng_strip_schema_free(struct omng_strip_schema *s)
{
	if (!s) return;
	munmap(s->map, s->map_len);
	free(s);
}

size_t omng_strip_schema_bytes(const struct omng_strip_schema *s) { return s ? s->map_len : 0; }

/* The work memory omng_strip_doc's arena needs for a document of dlen bytes with the compiled schema s: what it allocates, each
   term at its worst case (dn = value_bound(dlen), the document tree's node count bound; every alignment pad counted at its most):
     top      the top-level keys: (nenv + 1) skeys                                                   [kept]
     tree     the document's nodes: dn jn                                                            [kept]
     then the larger of
       stack  the parse stack: dn frames (rewound before the output is allocated)
       out    the output: 7 * dlen + 64 bytes, and under it the emit chain's scratch, which emit_obj / emit_map rewind on return:
              - the top-level object: 3 u32 arrays of nt + 1 (nt <= nenv + 1) and a 3-byte pad;
              - every other level is one compiled spec, and no spec appears twice on a chain (compile_node refuses a cycle):
                an object level takes 12 * (nk + 1) + 3 bytes, at most the spec + its keys array (both in the kept mapping,
                the static assertion below); a map level takes (n + 1) pointer + 2 * u32 entries and a 7-byte pad — its "+ 1"
                and the pad at most the spec — plus, for its n members, n * (pointer + 8) bytes and each member's decoded key
                (klen + 1 bytes): the members of the levels of one chain are distinct nodes (<= dn) and their key tokens
                distinct spans of the text (<= dlen bytes). So: map_len + dn * (pointer + 8) + dlen + dn.
   An arena that still runs out refuses the document (strip_body: "out of memory"). */
_Static_assert(sizeof(struct skey) >= 12 && sizeof(struct spec) >= sizeof(char *) + 15,
	       "a spec in the kept mapping must cover its emit level's scratch (lib_doc_need)");
static u32 lib_doc_need(const struct omng_strip_schema *s, u32 dlen)
{
	u64 dn = value_bound(dlen), nt = (u64)s->nenv + 1;
	u64 top = nt * sizeof(struct skey) + 7, tree = dn * sizeof(struct jn) + 7, stack = dn * sizeof(struct frame) + 7;
	u64 out = (u64)dlen * 7 + 64 + 12 * (nt + 1) + 3 + s->map_len + dn * (sizeof(char *) + 8) + dlen + dn;
	u64 need = top + tree + (stack > out ? stack : out);
	return need > 0xffff0000u ? 0 : (u32)need;
}

int omng_strip_doc(const struct omng_strip_schema *s, const char *tool, const char *doc, size_t dlen, char **out, size_t *out_len,
                   const char **err)
{
	*out = NULL;
	*out_len = 0;
	if (dlen > STRIP_MAX_FILE) { *err = "cannot read the document (or it is over 1 MiB)"; return -1; }
	/* the tool: the LAST member of "tools" its name decodes to (obj_get), and it must be an object */
	u32 tl = (u32)strlen(tool);
	const struct lib_tool *t = NULL;
	for (u32 i = 0; i < s->ntools && !t; i++)
		if (bytes_eq(s->tools[i].k.name, s->tools[i].k.nlen, tool, tl)) t = &s->tools[i];
	if (!t || !t->obj) { *err = "unknown tool (not in the schema's tools)"; return -1; }
	u32 need = lib_doc_need(s, (u32)dlen);
	void *work = need ? lib_map(need) : NULL;
	if (!work) { *err = "out of memory"; return -1; }
	struct ctx c;
	memset(&c, 0, sizeof c);
	c.keep_personal = s->keep_personal;
	arena_init(&c.a, work, need);
	c.ka = &c.a;
	int rc = -1;
	/* the top level: the tool's section first, then every envelope key but one named like the tool (strip_doc's order) */
	struct skey *top = arena_zalloc(&c.a, (s->nenv + 1) * (u32)sizeof *top, 8);
	if (!top) *err = "out of memory";
	else {
		u32 nt = 0;
		top[nt] = t->k;
		top[nt].name = tool;
		top[nt++].nlen = tl;
		for (u32 i = 0; i < s->nenv; i++)
			if (!bytes_eq(s->env[i].name, s->env[i].nlen, tool, tl)) top[nt++] = s->env[i];
		const char *o = NULL;
		u32 on = 0;
		if (!strip_body(&c, top, nt, t->k.sp, t->bare, doc, (u32)dlen, &o, &on, err)) {
			if ((*out = malloc((size_t)on + 1))) {
				memcpy(*out, o, on);
				(*out)[on] = 0;
				*out_len = on;
				rc = 0;
			} else
				*err = "out of memory";
		}
	}
	munmap(work, need);
	return rc;
}

int omng_strip_path(const struct omng_strip_schema *s, const char *tool, const char *path, char **out, size_t *out_len,
                    const char **err)
{
	u32 dlen = 0;
	size_t ml = 0;
	*out = NULL;
	*out_len = 0;
	char *doc = lib_slurp(path, &dlen, NULL, &ml, NULL);
	if (!doc) { *err = "cannot read the document (or it is over 1 MiB)"; return -1; }
	int rc = omng_strip_doc(s, tool, doc, dlen, out, out_len, err);
	munmap(doc, ml);
	return rc;
}
#endif /* OMNG_STRIP_LIB */

#ifndef OMNG_STRIP_LIB
/* ------------------------------------------------------------------------------------------------ main (I/O only) */
/* per platform: die() (one stderr line, exit 2), slurp() (a whole regular file of at most STRIP_MAX_FILE bytes into fresh
   memory; NULL on any failure, a file that grew while read included), get_mem(), put_out() (all of it, or false) */
#if defined(__mips__)
static _Noreturn void die(const char *msg)
{
	dprintf(2, "omng_strip: %s\n", msg);
	_exit(2);
}
static void *get_mem(u32 n)
{
	void *p = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	return p == MAP_FAILED ? NULL : p;
}
static char *slurp(const char *path, u32 *len)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) return NULL;
	struct stat st;
	char *b = NULL;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= STRIP_MAX_FILE &&
	    (b = get_mem((u32)st.st_size + 1))) {
		long n = io_read_full(fd, b, (size_t)st.st_size + 1);           /* one byte more: a file that grew is refused */
		if (n < 0 || n > (long)st.st_size) b = NULL;
		else *len = (u32)n;
	}
	close(fd);
	return b;
}
static bool put_out(const char *s, u32 n) { return io_write_all(1, s, n) == (long)n; }
static void put_mem(const void *p) { (void)p; }           /* the process ends right after: its memory goes with it */
#else /* the host test build (HOST_TEST): the same core, libc for the I/O */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
static void die(const char *msg)
{
	fprintf(stderr, "omng_strip: %s\n", msg);
	exit(2);
}
static void *get_mem(u32 n) { return malloc(n); }
static char *slurp(const char *path, u32 *len)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) return NULL;
	struct stat st;
	char *b = NULL;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size <= STRIP_MAX_FILE && (b = malloc((size_t)st.st_size + 1))) {
		size_t got = 0;
		ssize_t r;
		while (got < (size_t)st.st_size + 1 && (r = read(fd, b + got, (size_t)st.st_size + 1 - got)) > 0) got += (size_t)r;
		if (got > (size_t)st.st_size) { free(b); b = NULL; }
		else *len = (u32)got;
	}
	close(fd);
	return b;
}
static bool put_out(const char *s, u32 n) { return fwrite(s, 1, n, stdout) == n && fflush(stdout) == 0; }
static void put_mem(const void *p) { free((void *)p); }   /* LeakSanitizer counts what is not freed on the success path */
#endif

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
#define STRIP_USAGE "usage: omng_strip [--keep-personal] <status_schema_v1.json> <tool> <doc.json>\n" \
	"  the status document <doc.json> of <tool> with its personal values removed (as the logger's report keeps it),\n" \
	"  on stdout; --keep-personal keeps them\n"
	/* --help on stdout, rc 0; an unknown option is named (it read as a wrong argument count) */
	if (argc == 2 && (str_eq(argv[1], "--help") || str_eq(argv[1], "-h"))) {
		dprintf(1, "%s", STRIP_USAGE);
		return 0;
	}
	for (int i = 1; i < argc; i++)
		if (argv[i][0] == '-' && argv[i][1] && !(i == 1 && str_eq(argv[i], "--keep-personal"))) {
			dprintf(2, "omng_strip: unknown option '%s'\n", argv[i]);
			die("usage: omng_strip [--keep-personal] <status_schema_v1.json> <tool> <doc.json>");
		}
	bool keep_personal = argc == 5 && str_eq(argv[1], "--keep-personal");
	if (keep_personal) { argv++; argc--; }
	if (argc != 4) die("usage: omng_strip [--keep-personal] <status_schema_v1.json> <tool> <doc.json>");
	u32 slen = 0, dlen = 0;
	const char *schema = slurp(argv[1], &slen);
	if (!schema) die("cannot read the schema (or it is over 1 MiB)");
	const char *doc = slurp(argv[3], &dlen);
	if (!doc) die("cannot read the document (or it is over 1 MiB)");
	u32 need = omng_strip_need(slen, dlen);
	void *work = need ? get_mem(need) : NULL;
	if (!work) die("out of memory");
	const char *out = NULL, *err = NULL;
	u32 on = 0;
	if (omng_strip_run(schema, slen, argv[2], doc, dlen, work, need, keep_personal, &out, &on, &err)) die(err);
	if (!put_out(out, on)) die("cannot write the output");
	put_mem(work);
	put_mem(doc);
	put_mem(schema);
	return 0;
}
#endif /* !OMNG_STRIP_LIB */
