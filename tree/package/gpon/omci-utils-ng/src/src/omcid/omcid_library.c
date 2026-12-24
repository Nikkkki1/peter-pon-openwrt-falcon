/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_library.h"
#include "omcid_persona.h"
#include "omcid_profile.h"          /* which fact kinds a family states (a model's `leaves`) */
#include "omcid_table.h"
#include "omcid_asked.h"            /* THE action words: the ledger's (omcid_asked_action_name) */
#include "omcid_config.h"           /* OMCID_ME6_*: the modes a device's cp_hw_ver_sync names */
#include "omcid_pm.h"               /* a PM class's handlers and its attributes' source words */
#include "omcid_oltreq.h"
#include "../common/omng_prof_rows.h"
#include "../common/gpon_keys.h"
#include "../common/omng_ident.h"
#include "json/json.h"
#include "sha256/sha256.h"
#include "str/str.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the persona classes' handlers (omcid_persona.c; the tables name them) */
enum omci_result omcid_persona_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
					u32 *size);
enum omci_result omcid_persona_cls_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				       struct omci_rsp *rsp);

/* ------------------------------------------------------------------------------------------------ the memory */
/* an ARENA per parsed text: everything an entry points to lives in the arena of the text it was read from, and goes with it */
struct blk { struct blk *next; u32 used, cap; u8 *mem; };
struct arena { struct blk *blocks; };

static void *aalloc(struct arena *A, u32 n)
{
	struct blk *b = A->blocks;
	n = (n + 7u) & ~7u;
	if (!b || b->used + n > b->cap) {
		u32 cap = n > 16384u ? n : 16384u;
		struct blk *nb = calloc(1, sizeof *nb + cap);
		if (!nb)
			return NULL;
		nb->mem = (u8 *)(nb + 1);
		nb->cap = cap;
		nb->next = A->blocks;
		A->blocks = b = nb;
	}
	b->used += n;
	return b->mem + b->used - n;
}

static void arena_free(struct arena *A)
{
	for (struct blk *b = A->blocks, *n; b; b = n) {
		n = b->next;
		free(b);
	}
	A->blocks = NULL;
}

/* A PARSED TEXT: the shipped library (its devices, then its stacks) or ONE local profile (its device) */
struct src {
	struct src *next;               /* the cache's list */
	struct arena A;
	u8   key[SHA256_LEN];           /* SHA-256 over what it was read from */
	const struct src *ship;         /* a local profile: the shipped text it was checked against; NULL = the shipped text itself */
	struct omcid_persona *p;
	u32  n, ndev;
	bool ok;                        /* it loaded */
	char error[OMCID_LIB_WHY_MAX];  /* why not: one reason, whole */
	bool cached, mark;
	u32  pins;                      /* holders of an entry of its own array (omcid_library_hold) */
	const struct omcid_fid_ask *fasks;
	u32  nfasks;
	struct oem_tab *tabs;
	u32  ntabs;
	/* a local profile's file (its directory + x_<name>.json; "" = a text handed over, never read from a
	 * directory) and the SHA-256 of its text — its rows document is read from it again for the persona in force (rows_text) */
	char path[OMCID_LIB_PATH_MAX + OMCID_LIB_NAME_MAX + sizeof ".json"];
	u8   text_sha[SHA256_LEN];
	struct later *later;            /* a shipped text of which only the index was read (omcid_library_start); NULL = read whole */
};

/* WHAT A START LEFT UNREAD of the shipped library: its text, and where each device's entry and model stand in it. The device's
 * element of src.p holds its name, evidence and match list until entry_read reads it whole, in place */
struct later {
	char *text;
	u32  len, next, hashed;         /* next: the first device omcid_library_step has not looked at; hashed: bytes of text in h */
	struct sha256 h;
	const char *tmpl_dir;
	omcid_lib_read_fn rd;
	void *user;
	struct { struct jv e, m; bool done; } dev[OMCID_LIB_DEV_MAX];
};
static void later_free(struct src *S)
{
	if (S->later)
		free(S->later->text);
	free(S->later);
	S->later = NULL;
}

/* A LIBRARY: the shipped text + the local profiles that loaded, as one array of entries */
struct lib_full {
	struct omcid_library pub;
	struct lib_full *next;          /* the cache's list */
	struct src *ship;
	struct src *loc[OMCID_LIB_LOCAL_MAX];
	u32  nloc;
	struct omcid_persona *arr;      /* pub.p when a local device is in it (the entries' structs copied: devices, local
					 * devices, stacks), else NULL: pub.p is the shipped text's own array */
	bool mark;
	u32  pins;                      /* holders of an entry of its own array (arr) */
	omcid_lib_read_fn rd;
	void *user;
	char tdir[OMCID_LIB_PATH_MAX + sizeof "oem_tables/"], rdir[OMCID_LIB_PATH_MAX + sizeof "mib_rows/"];   /* (its directory: at most
					 * OMCID_LIB_PATH_MAX - 1, the shipped path being refused past OMCID_LIB_PATH_MAX) */
};

static void src_free(struct src *S)
{
	if (!S)
		return;
	later_free(S);
	arena_free(&S->A);
	free(S);
}

/* ------------------------------------------------------------------------------------------------ the context */
struct oem_tab {
	const char *id, *label;
	u8 sha[32];
	struct omcid_persona p;         /* its known / nknown, classes / nclasses, gets / ngets */
};

#define WHY_FITS(fmt, word, args, cap) \
	_Static_assert(sizeof fmt + (word) <= OMCID_LIB_WHY_WORDS && sizeof fmt + (word) + (args) <= (cap), "a reason can be cut: " fmt)
/* where a parse stands ("device fgw6", "oem table x", "the rows of x"): words and an id (a name is shorter) */
#define WHERE_MAX (OMCID_LIB_WHY_WORDS + OMCID_LIB_ID_MAX)
/* one message of fail(): its words and a template's path (the longest it formats: "mib <path>: larger than 32 KiB") */
#define FAIL_MAX  (OMCID_LIB_WHY_WORDS + OMCID_LIB_PATH_MAX + OMCID_LIB_MIB_FILE_MAX)
_Static_assert(OMCID_LIB_NAME_MAX <= OMCID_LIB_ID_MAX && OMCID_LIB_ID_MAX <= OMCID_LIB_LABEL_MAX,
	       "a name fits where an id does, an id where a label does (the forms below count the longer)");
_Static_assert(sizeof OMCID_LIB_SHIPPED - 1u <= OMCID_LIB_PATH_MAX && sizeof OMCID_LIB_TEMPLATES - 1u <= OMCID_LIB_PATH_MAX &&
	       sizeof OMCID_LIB_LOCAL_DIR - 1u <= OMCID_LIB_PATH_MAX, "the daemon's own paths are within the loader's bound");

struct pctx {
	struct arena *A;
	const struct oem_tab *tabs;     /* the tables a device may name (the shipped text's) */
	u32 ntabs;
	char err[WHERE_MAX + 2u + FAIL_MAX];   /* "<where>: <message>", whole */
	char where[WHERE_MAX];          /* "device fgw6", "family huawei" */
	const char *tmpl_dir;           /* where a shipped device's `mib` file is read from */
	omcid_lib_read_fn rd;
	void *user;
	const struct src *ship;         /* a profile document (one device): the shipped entries it is checked against */
	const struct omcid_mode *modes; /* the modes a class entry / a value refusal of the entry being parsed may name */
	u8 nmodes;
	bool table;
	const struct omcid_fid_ask *fasks;
	u32 nfasks;
	struct later *later;            /* a start's reading of the shipped text: the devices' index alone, the rest noted here */
};

static bool fail(struct pctx *c, const char *fmt, ...) ATTR_PRINTF(2, 3);
_Static_assert(sizeof ((struct pctx *)0)->err <= OMCID_LIB_WHY_MAX, "a parse error is one reason (copied whole into a reason's buffer)");

static bool fail(struct pctx *c, const char *fmt, ...)
{
	char m[FAIL_MAX];
	va_list ap;
	if (c->err[0])
		return false;
	va_start(ap, fmt);
	vsnprintf(m, sizeof m, fmt, ap);
	va_end(ap);
	if (c->where[0])
		snprintf(c->err, sizeof c->err, "%s: %s", c->where, m);
	else
		snprintf(c->err, sizeof c->err, "%s", m);
	return false;
}

static char *lstrn(struct pctx *c, const char *s, u32 n)
{
	char *d = aalloc(c->A, n + 1u);
	if (!d)
		return NULL;
	memcpy(d, s, n);
	d[n] = 0;
	return d;
}

/* ---------------------------------------------------------------------------- the JSON helpers */
static bool key_text(struct jv k, char *out, u32 cap) { return jv_str(k, out, cap); }

#define MV_MAX   64u
#define MV_DEPTH 8u
static struct mview { struct jv obj; u32 n; struct jv k[MV_MAX], v[MV_MAX]; } g_mv[MV_DEPTH];
static u32 g_nmv;

static u32 mv_depth(void) { return g_nmv; }
static void mv_release(u32 depth) { g_nmv = depth < g_nmv ? depth : g_nmv; }
static void mv_hold(struct jv obj)
{
	struct mview *w = g_nmv < MV_DEPTH ? &g_mv[g_nmv] : NULL;
	struct jit it;
	struct jv k, v;
	if (!w || !obj.n || !jit_start(obj, &it) || !it.obj)
		return;
	w->obj = obj;
	w->n = 0;
	while (jit_next(&it, &k, &v)) {
		if (w->n == MV_MAX)
			return;   /* (too many members: not held) */
		w->k[w->n] = k;
		w->v[w->n++] = v;
	}
	g_nmv++;
}

static const struct mview *mv_of(struct jv obj)
{
	for (u32 d = g_nmv; d-- > 0;)
		if (g_mv[d].obj.p == obj.p && g_mv[d].obj.n == obj.n)
			return &g_mv[d];
	return NULL;
}

/* the member `key` of an object, false when absent */
static bool member(struct jv obj, const char *key, struct jv *out)
{
	const struct mview *w;
	struct jit it;
	struct jv k, v;
	char kt[48];
	if (!obj.n)
		return false;
	if ((w = mv_of(obj)) != NULL) {
		for (u32 i = 0; i < w->n; i++)
			if (key_text(w->k[i], kt, sizeof kt) && str_eq(kt, key)) {
				*out = w->v[i];
				return true;
			}
		return false;
	}
	if (!jit_start(obj, &it) || !it.obj)
		return false;
	while (jit_next(&it, &k, &v))
		if (key_text(k, kt, sizeof kt) && str_eq(kt, key)) {
			*out = v;
			return true;
		}
	return false;
}

static bool is_text_key(const char *k)
{
	size_t n = strlen(k);
	return str_eq(k, "src") || str_eq(k, "note") || str_eq(k, "about") || (n > 4 && !strcmp(k + n - 4, "_src"));
}

static bool in_list(const char *k, const char *const *allowed)
{
	for (u32 i = 0; allowed[i]; i++)
		if (str_eq(k, allowed[i]))
			return true;
	return false;
}

/* every key of an object is allowed (the fence: an unknown field is refused, never ignored); extra = more keys taken
 * (a NULL-ended list; NULL = none) */
static bool keys_ok(struct pctx *c, struct jv obj, const char *const *allowed, const char *what, const char *const *extra)
{
	const struct mview *w = mv_of(obj);   /* (its members, when they are held) */
	u32 i = 0;
	struct jit it;
	struct jv k, v;
	char kt[48];
	if (!obj.n)
		return true;
	if (!jit_start(obj, &it) || !it.obj)
		return fail(c, "%s is not an object", what);
	while (w ? i < w->n : jit_next(&it, &k, &v)) {
		if (w) {
			k = w->k[i];
			v = w->v[i++];
		}
		if (!key_text(k, kt, sizeof kt))
			return fail(c, "%s: a key longer than 47 characters", what);
		if (!is_text_key(kt) && !in_list(kt, allowed) && !(extra && in_list(kt, extra)))
			return fail(c, "%s: unknown field \"%s\"", what, kt);
		if (is_text_key(kt) && !jv_is(v, '"') && !jv_is_null(v))
			return fail(c, "%s: \"%s\" must be a text", what, kt);
	}
	return true;
}

static bool text_rule(const char *s)
{
	for (const u8 *q = (const u8 *)s; *q; q++) {
		if (*q < 0x20u || *q == 0x7fu)
			return false;
		if (*q == 0xc2u && q[1] >= 0x80u && q[1] <= 0x9fu)
			return false;
	}
	return true;
}

#ifdef OMCID_LIB_TEXT_REPORT
struct omcid_lib_text omcid_lib_texts[OMCID_LIB_TEXTS_N];
u32 omcid_lib_ntexts;
bool omcid_lib_texts_over;
void omcid_lib_texts_reset(void)
{
	for (u32 i = 0; i < omcid_lib_ntexts; i++)
		omcid_lib_texts[i].prof = 0, omcid_lib_texts[i].prof_reached = false;
}
static void text_seen(const struct pctx *c, const char *what, u32 bound, u32 len)
{
	char w[sizeof omcid_lib_texts[0].what];
	u32 n = 0, i;
	for (const char *s = what; *s && n + 1u < sizeof w; s++)
		if (*s < '0' || *s > '9')
			w[n++] = *s;
		else if (!n || w[n - 1] != 'N')
			w[n++] = 'N';
	w[n] = 0;
	for (i = 0; i < omcid_lib_ntexts && !(str_eq(omcid_lib_texts[i].what, w) && omcid_lib_texts[i].bound == bound); i++)
		;
	if (i == omcid_lib_ntexts) {
		if (i == OMCID_LIB_TEXTS_N) {
			omcid_lib_texts_over = true;
			return;
		}
		memset(&omcid_lib_texts[i], 0, sizeof omcid_lib_texts[i]);
		memcpy(omcid_lib_texts[i].what, w, n + 1u);
		omcid_lib_texts[i].bound = bound;
		omcid_lib_ntexts++;
	}
	if (len > omcid_lib_texts[i].any)
		omcid_lib_texts[i].any = len;
	omcid_lib_texts[i].any_reached = true;
	if (c->ship) {
		if (len > omcid_lib_texts[i].prof)
			omcid_lib_texts[i].prof = len;
		omcid_lib_texts[i].prof_reached = true;
	}
}
#endif

static bool vstr(struct pctx *c, struct jv v, u32 maxlen, const char *what, const char **out)
{
	char t[256];
	if (maxlen >= sizeof t)
		maxlen = sizeof t - 1u;
	if (!jv_is(v, '"') || !jv_str(v, t, maxlen + 1u))
		return fail(c, "%s must be a text of at most %u characters", what, (unsigned)maxlen);
#ifdef OMCID_LIB_TEXT_REPORT
	text_seen(c, what, maxlen, (u32)strlen(t));
#endif
	if (!text_rule(t))
		return fail(c, "%s holds a control character", what);
	if (!(*out = lstrn(c, t, (u32)strlen(t))))
		return fail(c, "out of memory");
	return true;
}

static bool fstr(struct pctx *c, struct jv o, const char *key, u32 maxlen, bool need, const char **out)
{
	struct jv v;
	*out = NULL;
	if (!member(o, key, &v))
		return need ? fail(c, "\"%s\" is missing", key) : true;
	return vstr(c, v, maxlen, key, out);
}

static bool vint(struct pctx *c, struct jv v, s64 lo, s64 hi, const char *what, s64 *out)
{
	s64 x;
	if (!jv_is(v, '0') || !jv_s64(v, &x) || x < lo || x > hi)
		return fail(c, "%s must be a whole number %lld-%lld", what, (long long)lo, (long long)hi);
	for (u32 i = 0; i < v.n; i++)
		if (v.p[i] == '.' || v.p[i] == 'e' || v.p[i] == 'E')
			return fail(c, "%s must be a whole number", what);
	*out = x;
	return true;
}

static bool vbool(struct pctx *c, struct jv v, const char *what, bool *out)
{
	return jv_bool(v, out) ? true : fail(c, "%s must be true or false", what);
}

static bool word_of(struct pctx *c, struct jv v, const char *const *words, const char *what, u32 *out)
{
	char t[32] = "";
	if (!jv_str(v, t, sizeof t))
		return fail(c, "%s must be one of its words", what);
	for (u32 i = 0; words[i]; i++)
		if (str_eq(t, words[i])) {
			*out = i;
			return true;
		}
	return fail(c, "%s \"%s\" is not one of its words", what, t);
}

static int cmp_u16(const void *a, const void *b) { return (int)*(const u16 *)a - (int)*(const u16 *)b; }

/* a list of distinct class ids (1-65535); sorted when asked */
static bool vids(struct pctx *c, struct jv v, const char *what, bool sorted, const u16 **out, u32 *n)
{
	struct jit it;
	struct jv x;
	u32 k = 0, cnt = jv_count(v);
	u16 *a;
	*out = NULL;
	*n = 0;
	if (!jv_is(v, '['))
		return fail(c, "%s must be a list of class ids", what);
	if (!cnt)
		return true;
	if (cnt > OMCID_LIB_CLASS_IDS_MAX)
		return fail(c, "%s: a list of at most %u class ids", what, (unsigned)OMCID_LIB_CLASS_IDS_MAX);
	if (!(a = aalloc(c->A, cnt * 2u)))
		return fail(c, "%s: out of memory", what);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		s64 id;
		if (!vint(c, x, 1, 65535, what, &id))
			return false;
		for (u32 i = 0; i < k; i++)
			if (a[i] == (u16)id)
				return fail(c, "%s names class %u twice", what, (unsigned)id);
		a[k++] = (u16)id;
	}
	if (sorted)
		qsort(a, k, sizeof *a, cmp_u16);
	*out = a;
	*n = k;
	return true;
}

/* a value of the owner's option `opt` (gpon.onu.<option>) as a library field: a text — or, number true, a whole number,
 * kept as its decimal text — that THE option validator takes (gpon_keys.c gk_check: one grammar for the option and the
 * library) */
static bool opt_value(struct pctx *c, struct jv o, const char *key, const char *opt, bool number, const char **out)
{
	struct jv v;
	char t[100] = "", form[160];
	*out = NULL;
	if (!member(o, key, &v))
		return true;
	if (number) {
		s64 x;
		if (!vint(c, v, 0, 4294967295ll, key, &x))
			return false;
		snprintf(t, sizeof t, "%lld", (long long)x);
	} else if (!jv_is(v, '"') || !jv_str(v, t, sizeof t)) {
		return fail(c, "%s must be a text of at most %u characters", key, (unsigned)sizeof t - 1u);
	}
	if (!t[0] || gk_check(opt, t, NULL, NULL, NULL, 0) != GK_OK) {
		const struct gpon_key *f = gk_row(opt);
		form[0] = 0;
		if (f)
			gk_format_text(f, form, sizeof form);
		return fail(c, "%s \"%s\" is not a value of the option %s (%s)", key, t, opt + 9, form);
	}
	{
		/* a word option is kept in the row's own spelling (THE validator reads the port type and the VEIP layout in
		 * any case), so every reader of the model compares words, never cases */
		char w[16];
		if (gk_enum_word(opt, t, w, sizeof w))
			strlcpy(t, w, sizeof t);
	}
	if (!(*out = lstrn(c, t, (u32)strlen(t))))
		return fail(c, "out of memory");
	return true;
}

static bool row_value(struct pctx *c, struct jv o, const char *key, const char **out)
{
	const struct profile_field *f = profile_field_find(key);
	struct jv v;
	char t[100] = "", why[200];
	*out = NULL;
	if (!member(o, key, &v))
		return true;
	if (!f || !f->form || !jv_is(v, '"') || !jv_str(v, t, sizeof t))
		return fail(c, "%s must be a text of at most %u characters", key, (unsigned)sizeof t - 1u);
	if (!t[0] || gk_form_check(key, f->form, t, why, sizeof why) != GK_OK)
		return fail(c, "%s \"%s\" is not one of its values (%s)", key, t, f->form);
	if (!(*out = lstrn(c, t, (u32)strlen(t))))
		return fail(c, "out of memory");
	return true;
}

/* ---------------------------------------------------------------------------- evidence and the facts */
static const char *const EV_WORDS[] = { "model", "maker", "provisional", NULL };

/* a fact's evidence: its own, else def (the entry's) */
static bool fact_ev(struct pctx *c, struct jv obj, u8 def, u8 *ev)
{
	struct jv v;
	u32 w = def;
	if (member(obj, "evidence", &v) && !word_of(c, v, EV_WORDS, "evidence", &w))
		return false;
	*ev = (u8)w;
	return true;
}

/* a fact object {v, evidence, src}: its value in *val */
static bool fact_obj(struct pctx *c, struct jv obj, const char *fact, struct jv *val)
{
	static const char *const ok[] = { "v", "evidence", NULL };
	if (!jv_is(obj, '{'))
		return fail(c, "\"%s\" must be an object {v, evidence, src}", fact);
	if (!keys_ok(c, obj, ok, fact, NULL))
		return false;
	if (!member(obj, "v", val))
		return fail(c, "\"%s\" has no v", fact);
	return true;
}

/* ---------------------------------------------------------------------------- the action words and the policy vocabulary */
static const u8 FACT_ACTS[] = { OMCI_ACT_CREATE, OMCI_ACT_DELETE, OMCI_ACT_SET, OMCI_ACT_GET, OMCI_ACT_GET_NEXT,
				OMCI_ACT_GET_CURRENT, OMCI_ACT_TEST, OMCI_ACT_SET_TABLE, OMCI_ACT_GET_ALL_ALARMS,
				OMCI_ACT_MIB_UPLOAD, OMCI_ACT_MIB_RESET, OMCI_ACT_SW_DL_START, OMCI_ACT_SW_DL_SECTION,
				OMCI_ACT_SW_DL_END, OMCI_ACT_SW_ACTIVATE, OMCI_ACT_SW_COMMIT, OMCI_ACT_SYNC_TIME, OMCI_ACT_REBOOT };
/* ... and the eight a FIXED ANSWER may name, in ../common/omng_prof_rows.h's order (OMNG_PACT_*: the owner's
 * gpon.onu.persona_answer rows name the same ones) */
static const u8 PACT_IDS[OMNG_PACT__N] = { OMCI_ACT_CREATE, OMCI_ACT_DELETE, OMCI_ACT_SET, OMCI_ACT_GET, OMCI_ACT_GET_NEXT,
					   OMCI_ACT_GET_CURRENT, OMCI_ACT_SET_TABLE, OMCI_ACT_TEST };

static bool act_of(struct pctx *c, struct jv v, const char *what, u8 *id)
{
	char t[32] = "";
	if (!jv_str(v, t, sizeof t))
		return fail(c, "%s must be one of its words", what);
	for (u32 i = 0; i < ARRAY_LEN(FACT_ACTS); i++)
		if (str_eq(t, omcid_asked_action_name(FACT_ACTS[i]))) {
			*id = FACT_ACTS[i];
			return true;
		}
	return fail(c, "%s \"%s\" is not one of its words", what, t);
}

static const u8 UNSUP_OF[] = { OMCID_UNSUP_DEFAULT, OMCID_UNSUP_REFUSE, OMCID_UNSUP_SUCCESS };   /* the row's word i -> OMCID_UNSUP_* */

/* the word of v among PROFILE_POLICY row r's (*out its index), else refused naming `what` */
static bool pp_word(struct pctx *c, struct jv v, u32 r, const char *what, u32 *out)
{
	char t[32] = "";
	int i;
	if (!jv_str(v, t, sizeof t))
		return fail(c, "%s must be one of its words", what);
	if ((i = profile_policy_word(&PROFILE_POLICY[r], t)) < 0)
		return fail(c, "%s \"%s\" is not one of its words", what, t);
	*out = (u32)i;
	return true;
}

const char *omcid_library_pol_name(u32 slot) { return slot < OMCID_POL__N ? PROFILE_POLICY[slot].name : NULL; }

const char *omcid_library_pol_word(u32 slot, u32 v)
{
	static char w[16];
	return slot < OMCID_POL__N && profile_list_item(PROFILE_POLICY[slot].words, v, w, sizeof w) ? w : NULL;
}

const char *omcid_library_behaviour_word(u32 i, u32 *bit)
{
	if (i >= PP_BEH_N)
		return NULL;
	if (bit)
		*bit = 1u << i;
	return PROFILE_POLICY[PP_BEH0 + i].name;
}

u8 omcid_library_unsup_of(u32 word)
{
	return word < ARRAY_LEN(UNSUP_OF) ? UNSUP_OF[word] : (u8)OMCID_UNSUP_DEFAULT;
}

const char *omcid_library_unsup_word(u8 unsup)
{
	static char w[16];
	for (u32 i = 0; i < ARRAY_LEN(UNSUP_OF); i++)
		if (UNSUP_OF[i] == unsup && profile_list_item(PROFILE_POLICY[PP_UNSUPPORTED].words, i, w, sizeof w))
			return w;
	return NULL;
}

bool omcid_library_policy_item(const struct omcid_policy *pol, u32 i, char *out, size_t cap)
{
	out[0] = 0;
	if (i < OMCID_POL__N) {   /* a slot: NAME=WORD unless it holds the module's own answer (word 0) */
		if (pol && pol->slot[i] && omcid_library_pol_word(i, pol->slot[i]))
			snprintf(out, cap, "%s=%s", PROFILE_POLICY[i].name, omcid_library_pol_word(i, pol->slot[i]));
		return true;
	}
	i -= OMCID_POL__N;
	if (i >= PP_BEH_N)
		return false;
	if (pol && (pol->behaviours & (1u << i)))   /* a behaviour: its name while on */
		snprintf(out, cap, "%s", PROFILE_POLICY[PP_BEH0 + i].name);
	return true;
}

static const char *const ANS_WORDS[] = { "strict", "promiscuous", NULL };

const char *omcid_library_answers_word(u32 ans) { return ans < ARRAY_LEN(ANS_WORDS) - 1u ? ANS_WORDS[ans] : NULL; }

static const char *const EVFROM_WORDS[] = { "firmware", "recording", NULL };
static const u32 EVFROM_BITS[] = { OMCID_PEF_FIRMWARE, OMCID_PEF_RECORDING };

const char *omcid_library_evfrom_word(u32 i, u32 *bit)
{
	if (i >= ARRAY_LEN(EVFROM_BITS))
		return NULL;
	if (bit)
		*bit = EVFROM_BITS[i];
	return EVFROM_WORDS[i];
}

static bool policy_of(struct pctx *c, struct jv v, struct omcid_policy *pol)
{
	struct jit it;
	struct jv k, x, y;
	memset(pol, 0, sizeof *pol);
	if (!jv_is(v, '{'))
		return fail(c, "policy must be an object {slot: word, behaviours: [words]}");
	(void)jit_start(v, &it);
	while (jit_next(&it, &k, &x)) {
		char key[40] = "";
		u32 s, w;
		if (!key_text(k, key, sizeof key))
			return fail(c, "policy: a key too long");
		if (is_text_key(key))
			continue;
		if (str_eq(key, "behaviours")) {
			struct jit bi;
			if (!jv_is(x, '['))
				return fail(c, "policy.behaviours must be a list of behaviours");
			(void)jit_start(x, &bi);
			while (jit_next(&bi, NULL, &y)) {
				char t[32] = "";
				for (w = 0; w < PP_BEH_N && !(jv_str(y, t, sizeof t) && str_eq(t, PROFILE_POLICY[PP_BEH0 + w].name)); w++)
					;
				if (w == PP_BEH_N)
					return fail(c, t[0] ? "behaviour \"%s\" is not one of its words" : "behaviour must be one of its words", t);
				if (pol->behaviours & (1u << w))
					return fail(c, "policy.behaviours: %s listed twice", PROFILE_POLICY[PP_BEH0 + w].name);
				pol->behaviours |= 1u << w;
			}
			continue;
		}
		for (s = 0; s < OMCID_POL__N && !str_eq(key, PROFILE_POLICY[s].name); s++)
			;
		if (s == OMCID_POL__N) {
			char names[128] = "";
			for (u32 i = 0; i < OMCID_POL__N; i++)
				snprintf(names + strlen(names), sizeof names - strlen(names), "%s, ", PROFILE_POLICY[i].name);
			return fail(c, "policy: \"%s\" is not a slot (%sbehaviours)", key, names);
		}
		if (!pp_word(c, x, s, PROFILE_POLICY[s].name, &w))
			return false;
		pol->slot[s] = (u8)w;
	}
	return true;
}

/* ---------------------------------------------------------------------------- the classes */
static const char *const ACCESS[] = { "R", "RW", "RWS", "RS", "W", "-", "WS", NULL };
enum { ACC_R = 1u, ACC_W = 2u, ACC_S = 4u };
static u32 acc_bits(u32 word)
{
	static const u8 B[] = { ACC_R, ACC_R | ACC_W, ACC_R | ACC_W | ACC_S, ACC_R | ACC_S, ACC_W, 0, ACC_W | ACC_S };
	return word < ARRAY_LEN(B) ? B[word] : 0u;
}
static void acc_masks(struct omcid_lib_class *lc, u8 n, u32 word, bool model_rd)
{
	u16 bit = omci_attr_bit(n);
	u32 b = acc_bits(word);
	lc->rd_off = (u16)((b & ACC_R) ? lc->rd_off & ~bit : lc->rd_off | bit);
	lc->rd_on = (u16)((b & ACC_R) && !model_rd ? lc->rd_on | bit : lc->rd_on & ~bit);
	if (b & ACC_W) {
		lc->wr_on |= bit;
		lc->wr_off &= (u16)~bit;
	} else {
		lc->wr_off |= bit;
		lc->wr_on &= (u16)~bit;
	}
	if (b & ACC_S) {
		lc->sbc_on |= bit;
		lc->sbc_off &= (u16)~bit;
	} else {
		lc->sbc_off |= bit;
		lc->sbc_on &= (u16)~bit;
	}
}

/* THE ACCESS TABLE asked by its properties (omcid_library.h) — the export's one vocabulary */
int omcid_library_access_index(bool readable, bool writable, bool set_by_create)
{
	u32 want = (readable ? ACC_R : 0u) | (writable ? ACC_W : 0u) | (set_by_create ? ACC_S : 0u);
	for (int i = 0; ACCESS[i]; i++)
		if (acc_bits((u32)i) == want)
			return i;
	return -1;
}
const char *omcid_library_access_word(int word) { return word >= 0 && word < (int)ARRAY_LEN(ACCESS) - 1 ? ACCESS[word] : NULL; }

/* THE SETTERS of one attribute (omcid_library.h) — one_class's, and the owner's row's */
void omcid_library_attr_absent(struct omcid_lib_class *lc, u8 n)
{
	u16 bit = omci_attr_bit(n), keep = (u16)~bit;
	lc->absent |= bit;
	lc->wr_on &= keep;
	lc->wr_off &= keep;
}
void omcid_library_attr_unsupported(struct omcid_lib_class *lc, u8 n)
{
	u16 bit = omci_attr_bit(n);
	lc->absent |= bit;
	lc->unsupported |= bit;
	lc->present &= (u16)~bit;
	lc->not_uploaded &= (u16)~bit;   /* (an absent one is never uploaded: the bit would say nothing) */
}
void omcid_library_attr_present(struct omcid_lib_class *lc, u8 n)
{
	lc->present |= omci_attr_bit(n);
	lc->absent &= (u16)~omci_attr_bit(n);
	lc->unsupported &= (u16)~omci_attr_bit(n);
}
void omcid_library_attr_word(struct omcid_lib_class *lc, u8 n, u32 word, bool model_rd)
{
	omcid_library_attr_present(lc, n);
	acc_masks(lc, n, word, model_rd);
}
void omcid_library_attr_writable(struct omcid_lib_class *lc, u8 n, bool writable)
{
	u16 bit = omci_attr_bit(n);
	if (writable) {
		lc->wr_on |= bit;
		lc->wr_off &= (u16)~bit;
	} else {
		lc->wr_off |= bit;
		lc->wr_on &= (u16)~bit;
	}
}
static bool hex_bytes(struct pctx *c, struct jv v, u8 *out, u32 want, const char *what);

static bool ver_of(struct pctx *c, struct jv o, const char *what, struct omcid_olt_cond *w)
{
	struct jv v, x;
	char t[12];
	memset(w, 0, sizeof *w);
	if (member(o, "olt_version", &v)) {
		struct jit it;
		u32 n = 0;
		if (!jv_is(v, '[') || jv_count(v) != 2)
			return fail(c, "%s: olt_version is [min, max]", what);
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			u32 len;
			if (!jv_str(x, t, sizeof t) || !(len = (u32)strlen(t) / 2u) || len > 4u || strlen(t) != 2u * len ||
			    (n && len != w->vlen) || !hex_bytes(c, x, n ? w->vmax : w->vmin, len, what))
				return fail(c, "%s: olt_version: two hex texts of 1-4 bytes, the same length", what);
			w->vlen = (u8)len;
			n++;
		}
		if (memcmp(w->vmin, w->vmax, w->vlen) > 0)
			return fail(c, "%s: olt_version min above max", what);
	}
	if (member(o, "olt_version_at", &v)) {
		s64 at;
		if (!w->vlen)
			return fail(c, "%s: olt_version_at without olt_version", what);
		if (!vint(c, v, 0, 13, "olt_version_at", &at) || (u32)at + w->vlen > 14u)
			return fail(c, "%s: olt_version_at past the OLT version's 14 bytes", what);
		w->voff = (u8)at;
	}
	return true;
}

static bool when_of(struct pctx *c, struct jv o, const char *what, struct omcid_olt_cond **out)
{
	static const char *const ok[] = { "olt_version", "olt_version_at", NULL };
	struct omcid_olt_cond *w;
	if (!jv_is(o, '{') || !keys_ok(c, o, ok, what, NULL))
		return fail(c, "%s: when is {olt_version, olt_version_at} — the OLT's maker is a mode, never a when", what);
	if (!(w = aalloc(c->A, (u32)sizeof *w)))
		return fail(c, "out of memory");
	if (!ver_of(c, o, what, w))
		return false;
	if (!w->vlen)
		return fail(c, "%s: when states no condition", what);
	*out = w;
	return true;
}

/* an entry's `modes` [{name, when},..., {name}] — 2-8 named modes, the first whose `when` holds on the
 * KEPT OLT in force (omcid_olt.h), the last unconditional (every other states a when); a when's atoms: olt_identified (bool),
 * olt_vendor | olt_vendor_not (4 characters), olt_version / olt_version_at (ver_of). Sets c's modes in scope */
static bool modes_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const mok[] = { "name", "when", NULL };
	static const char *const wok[] = { "olt_identified", "olt_vendor", "olt_vendor_not", "olt_version", "olt_version_at", NULL };
	struct omcid_mode *m;
	struct jv v, x, w, y;
	struct jit it;
	u32 n, k = 0;
	char t[24];
	c->modes = NULL;
	c->nmodes = 0;
	if (!member(o, "modes", &v))
		return true;
	n = jv_count(v);
	if (!jv_is(v, '[') || n < 2u || n > 8u)
		return fail(c, "modes: a list of 2-8 named modes");
	if (!(m = aalloc(c->A, n * (u32)sizeof *m)))
		return fail(c, "out of memory");
	memset(m, 0, n * sizeof *m);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_mode *e = &m[k];
		if (!jv_is(x, '{') || !keys_ok(c, x, mok, "a mode", NULL) || !member(x, "name", &y) || !jv_str(y, t, sizeof t) ||
		    !t[0] || strlen(t) > 16u)
			return fail(c, "modes: each mode {name: a-z, 0-9, _ (at most 16), when}");
		for (const char *q = t; *q; q++)
			if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_'))
				return fail(c, "modes: the name %s is not a-z, 0-9, _", t);
		for (u32 i = 0; i < k; i++)
			if (str_eq(m[i].name, t))
				return fail(c, "modes: %s named twice", t);
		if (!(e->name = lstrn(c, t, (u32)strlen(t))))
			return fail(c, "out of memory");
		if (member(x, "when", &w) != (k + 1u < n))
			return fail(c, "modes: every mode but the last states when; the last is unconditional");
		if (k + 1u < n) {
			char what[40];
			snprintf(what, sizeof what, "mode %s", e->name);
			if (!jv_is(w, '{') || !keys_ok(c, w, wok, what, NULL))
				return fail(c, "%s: when is {olt_identified, olt_vendor | olt_vendor_not, olt_version, olt_version_at}", what);
			if (member(w, "olt_identified", &y)) {
				bool b;
				if (!vbool(c, y, "olt_identified", &b))
					return false;
				e->ident = (u8)(b ? 1 : 2);
			}
			for (u32 j = 0; j < 2; j++)
				if (member(w, j ? "olt_vendor_not" : "olt_vendor", &y)) {
					if (e->vendor_op || !jv_str(y, t, sizeof t) || strlen(t) != 4)
						return fail(c, "%s: when names one OLT vendor id of 4 characters", what);
					memcpy(e->vendor, t, 4);
					e->vendor_op = (u8)(j ? 2 : 1);
				}
			if (!ver_of(c, w, what, &e->ver))
				return false;
			if (!e->ident && !e->vendor_op && !e->ver.vlen)
				return fail(c, "%s: when states no condition", what);
		}
		k++;
	}
	p->modes = m;
	p->nmodes = (u8)k;
	c->modes = m;
	c->nmodes = (u8)k;
	return true;
}

/* a `mode` member (a class entry, a value refusal) -> 1 + its index in the modes in scope */
static bool mode_ref(struct pctx *c, struct jv v, const char *what, u8 *out)
{
	char t[24];
	if (!jv_str(v, t, sizeof t))
		return fail(c, "%s: mode names one of the entry's modes", what);
	for (u8 i = 0; i < c->nmodes; i++)
		if (str_eq(c->modes[i].name, t)) {
			*out = (u8)(i + 1u);
			return true;
		}
	return fail(c, "%s: mode %s is not one of the entry's modes", what, t);
}

/* an entry's `identify` [{on: {set: CLASS} | {create: CLASS}, while: "unidentified", as: {vendor:
 * "XXXX" | ""}},...] — 1-OMCID_IDENT_MAX rules BESIDE the entry's own `modes` (the document that states the modes states its
 * rules), each request (action, class) once. OLT-G's Set is {on: {set: 131}, while: "unidentified"} and nothing else: the
 * vendor is the one the Set names, and a list not stating it reads OLT-G at any time (every model's own rule, omcid_olt.h).
 * After modes_of (p's own modes: a device naming oem_tables has none — its table document's rules travel with the table's
 * modes) */
static bool identify_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const rok[] = { "on", "while", "as", NULL };
	static const char *const ook[] = { "set", "create", NULL };
	static const char *const aok[] = { "vendor", NULL };
	struct omcid_ident_rule *r;
	struct jv v, x, y, z;
	struct jit it;
	u32 n, k = 0;
	char t[16];
	p->identify = NULL;
	p->nidentify = 0;
	if (!member(o, "identify", &v))
		return true;
	if (!p->nmodes)
		return fail(c, "identify: only beside the entry's own modes (the document that states the modes states its rules)");
	n = jv_count(v);
	if (!jv_is(v, '[') || n < 1u || n > OMCID_IDENT_MAX)
		return fail(c, "identify: a list of 1-%u rules", (unsigned)OMCID_IDENT_MAX);
	if (!(r = aalloc(c->A, n * (u32)sizeof *r)))
		return fail(c, "out of memory");
	memset(r, 0, n * sizeof *r);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_ident_rule *e = &r[k];
		s64 cls;
		if (!jv_is(x, '{') || !keys_ok(c, x, rok, "an identify rule", NULL) || !member(x, "on", &y) || !jv_is(y, '{') ||
		    !keys_ok(c, y, ook, "an identify rule's on", NULL) || jv_count(y) != 1u)
			return fail(c, "identify: each rule {on: {set: CLASS} | {create: CLASS}, while, as: {vendor}}");
		if (member(y, "set", &z)) {
			e->action = OMCI_ACT_SET;
		} else {
			(void)member(y, "create", &z);
			e->action = OMCI_ACT_CREATE;
		}
		if (!vint(c, z, 1, 65535, "identify: on's class", &cls))
			return false;
		e->cls = (u16)cls;
		for (u32 j = 0; j < k; j++)
			if (r[j].action == e->action && r[j].cls == e->cls)
				return fail(c, "identify: two rules on the same request (the second never fires)");
		if (member(x, "while", &y)) {
			if (!jv_str(y, t, sizeof t) || !str_eq(t, "unidentified"))
				return fail(c, "identify: while is \"unidentified\" or absent");
			e->open_only = true;
		}
		if (e->action == OMCI_ACT_SET && e->cls == 131) {
			if (!e->open_only || member(x, "as", &y))
				return fail(c, "identify: a Set of OLT-G is {on: {set: 131}, while: \"unidentified\"}, no as (the Set "
					    "names the vendor)");
			k++;
			continue;
		}
		if (!member(x, "as", &y) || !jv_is(y, '{') || !keys_ok(c, y, aok, "an identify rule's as", NULL) ||
		    !member(y, "vendor", &z) || !jv_str(z, t, sizeof t) || (t[0] && strlen(t) != 4u))
			return fail(c, "identify: as is {vendor: 4 characters, or \"\" for an OLT that names none}");
		if (t[0])
			memcpy(e->vendor, t, 4);
		k++;
	}
	p->identify = r;
	p->nidentify = (u8)k;
	return true;
}

static bool hex_bytes(struct pctx *c, struct jv v, u8 *out, u32 want, const char *what)
{
	char t[2 * 255 + 2];
	if (!jv_str(v, t, sizeof t) || strlen(t) != want * 2u)
		return fail(c, "%s: hex of %u byte(s) expected", what, (unsigned)want);
	for (u32 i = 0; i < want * 2u; i++) {
		char h = (char)(t[i] | 0x20);
		if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f')))
			return fail(c, "%s: not hex", what);
	}
	for (u32 i = 0; i < want; i++) {
		char h0 = (char)(t[2 * i] | 0x20), h1 = (char)(t[2 * i + 1] | 0x20);
		u8 a = (u8)(h0 <= '9' ? h0 - '0' : h0 - 'a' + 10), b = (u8)(h1 <= '9' ? h1 - '0' : h1 - 'a' + 10);
		out[i] = (u8)(a << 4 | b);
	}
	return true;
}

static const struct me_attr *attr_of(const struct me_class *k, u8 n)
{
	for (u8 i = 0; k && i < k->nattr; i++)
		if (k->attrs[i].number == n)
			return &k->attrs[i];
	return NULL;
}

static const struct me_attr *def_attr_at(struct pctx *c, const struct omcid_lib_class *lc, const struct me_class *layout,
					 const struct me_class *oc, const struct omcid_model_class *mc, u8 n, const char *what)
{
	u16 bit = (u16)(0x8000u >> (n - 1));
	const struct me_attr *a = attr_of(layout, n);
	const struct omcid_model_attr *ma = omcid_model_attr(mc, n);
	if (!a || (lc->absent & ~lc->unsupported & bit)) {
		(void)fail(c, "%s: default of attribute %u, which the class entry does not list", what, (unsigned)n);
		return NULL;
	}
	if ((layout->tbl && (layout->tbl->tbl_mask & bit)) ||
	    (!lc->cls.attrs && ((oc && oc->tbl && (oc->tbl->tbl_mask & bit)) || (ma && ma->fmt == OMCID_FMT_TBL)))) {
		(void)fail(c, "%s: attribute %u is a table (no default)", what, (unsigned)n);
		return NULL;
	}
	return a;
}

struct gl { struct omcid_persona_get v[64]; u32 n; };

/* the entry's attributes at[0..k) (tblm: its table attributes) CLASH with omcid's class lay — an attribute
 * both have, not a table of the entry's, of another size: another class under that number */
static bool lay_clash(const struct me_class *lay, const struct me_attr *at, u32 k, u16 tblm)
{
	for (u32 i = 0; lay && i < k; i++) {
		const struct me_attr *oa = attr_of(lay, at[i].number);
		if (oa && !(tblm & omci_attr_bit(at[i].number)) && oa->size != at[i].size)
			return true;
	}
	return false;
}

#define WHY_NOT_READ_OWN "%s: not_read leaves omcid's attributes standing — only a restatement of omcid's class has them"
static bool not_read_of(struct pctx *c, struct jv v, const struct me_class *oc, u16 listed, const char *what, u16 *out)
{
	struct jit it;
	struct jv x;
	u8 prev = 0;
	*out = 0;
	if (!jv_is(v, '[') || !jv_count(v))
		return fail(c, "%s: not_read must list attributes", what);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		s64 n;
		if (!vint(c, x, 1, 16, "not_read n", &n) || n <= prev || !attr_of(oc, (u8)n))
			return fail(c, "%s: not_read names attributes of omcid's class, ascending", what);
		if (listed & omci_attr_bit((u8)n))
			return fail(c, "%s attribute %u: both listed and not_read (an attribute is read or not)", what, (unsigned)n);
		*out |= omci_attr_bit((u8)n);
		prev = (u8)n;
	}
	return true;
}

/* an entry's `unsupported` [n…]
 * — attributes of the entry's LAYOUT the stock ONT's record holds under a support word outside its stack's defined ones
 * (gen_oem_classes.entry). Each n is, by the entry's form: a restatement's or a class of its own's `attrs` item (have: the
 * items' mask), a bare entry's attribute of omcid's class (have: that layout's) — never one the entry states `absent` or
 * `present` (a bare entry's lists, read before this: stated, its mask of present). Each is laid by
 * omcid_library_attr_unsupported: absent for the OLT, held */
#define WHY_UNSUPP_BARE "%s: unsupported names attributes of the class's layout — a known-false entry without attrs has none"
static bool unsupported_of(struct pctx *c, struct jv v, struct omcid_lib_class *lc, u16 have, u16 stated, const char *what)
{
	struct jit it;
	struct jv x;
	u8 prev = 0;
	if (!jv_is(v, '[') || !jv_count(v))
		return fail(c, "%s: unsupported must list attributes", what);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		s64 n;
		u16 bit;
		if (!vint(c, x, 1, 16, "unsupported n", &n) || n <= prev)
			return fail(c, "%s: unsupported names attributes 1-16, ascending", what);
		bit = omci_attr_bit((u8)n);
		if (!(have & bit))
			return fail(c, "%s attribute %u: unsupported names an attribute of the entry's layout (an item of its attrs, or of "
				    "omcid's class for an entry without attrs)", what, (unsigned)n);
		if ((lc->absent | stated) & bit)
			return fail(c, "%s attribute %u: unsupported beside absent or present (the record lacks it, holds it unsupported, or "
				    "shows it)", what, (unsigned)n);
		omcid_library_attr_unsupported(lc, (u8)n);
		prev = (u8)n;
	}
	return true;
}

/* one `classes` entry into lc (its final place: the class points at its own table record); its evidence is the caller's */
static bool one_class(struct pctx *c, struct jv o, bool template_dev, u8 ev, struct omcid_lib_class *lc, struct gl *gl)
{
	static const char *const ok[] = { "class", "name", "evidence", "creatable", "attrs", "get_values", "defaults",
					  "zero_defaults", "access", "absent", "present", "refuse", "not_uploaded", "pm", "replaces", "when",
					  "mode", "known", "actions", "layout", "not_read", "unsupported", "service", NULL };
	static const char *const aok[] = { "n", "name", "size", "access", "table", "source", NULL };
	static const char *const gok[] = { "n", "hex", NULL };
	struct jv v, x;
	struct jit it;
	s64 id;
	const struct omcid_model_class *mc;
	const struct me_class *layout, *oc;
	char what[48];
	bool creatable = false, pm = false, replaces = false, named = false, kept, restated = false, unsup_read = false;
	u16 unread = 0;
	u8 lay = 1;
	memset(lc, 0, sizeof *lc);
	if (!jv_is(o, '{'))
		return fail(c, "classes: an entry is not an object");
	if (!member(o, "class", &v) || !vint(c, v, 1, 65535, "classes: class", &id))
		return fail(c, "classes: an entry without a class id");
	snprintf(what, sizeof what, "class %u", (unsigned)id);
	if (!keys_ok(c, o, ok, what, NULL))
		return false;
	lc->evidence = ev;
	lc->cls.class_id = (u16)id;
	if (member(o, "name", &v) && !vstr(c, v, 63, what, &lc->cls.name))
		return false;
	if (member(o, "creatable", &v) && !vbool(c, v, "creatable", &creatable))
		return false;
	if (member(o, "pm", &v) && !vbool(c, v, "pm", &pm))
		return false;
	if (member(o, "replaces", &v) && !vbool(c, v, "replaces", &replaces))
		return false;
	if (member(o, "when", &v)) {
		struct omcid_olt_cond *w;
		if (!when_of(c, v, what, &w))
			return false;
		lc->when = w;
	}
	if (member(o, "mode", &v) && !mode_ref(c, v, what, &lc->mode))   /* the mode it applies in */
		return false;
	/* `layout` — which of omcid's layouts of a class the module has in more than one (ME 336: its OMCC 0xA4 /
	 * 0xB4 one, the second) the entry is laid on; absent = the first, so the member is written only past it
	 * (gen_oem_classes.entry: the generator judges a restatement against EACH layout and names the one it fits) */
	if (member(o, "layout", &v)) {
		s64 n;
		u8 nl = omcid_class_nlayouts((u16)id);
		if (!vint(c, v, 1, 255, "layout", &n))
			return false;
		if (n < 2 || n > nl)
			return fail(c, "%s: layout names one of omcid's layouts of the class past the first (it has %u)", what, (unsigned)nl);
		lay = (u8)n;
		named = true;
	}
	if (member(o, "actions", &v)) {
		s64 w = 0;
		if (!c->table)
			return fail(c, "%s: actions is an OEM table document's word (a class entry of a model or a family states none)",
				    what);
		if (!jv_is_null(v) && !vint(c, v, 0, 0x7fffffff, "actions", &w))
			return false;
		lc->actions = (u32)w;
		lc->act_word = !jv_is_null(v);
	} else if (c->table && !member(o, "known", &x)) {
		return fail(c, "%s: no actions member (every entry of an OEM table states its table's word: an integer as read, or "
			    "null — not read)", what);
	}
	if (member(o, "known", &v)) {
		static const char *const kok[] = { "class", "name", "evidence", "when", "mode", "known", "attrs", "defaults",
						   "zero_defaults", "layout", "not_read", "unsupported", NULL };
		bool k;
		if (!vbool(c, v, "known", &k) || k)
			return fail(c, "%s: known is false or absent", what);
		if (!keys_ok(c, o, kok, what, NULL))
			return fail(c, "%s: known false states the class absent (only its mode / when and its record's layout beside it)",
				    what);
		lc->unknown = true;
		if (!member(o, "attrs", &v)) {
			/* (a record's defaults are laid out by its layout) */
			if (member(o, "defaults", &x) || member(o, "zero_defaults", &x))
				return fail(c, "%s: known false with defaults and no attrs (a default needs its record's layout)", what);
			if (member(o, "not_read", &x))
				return fail(c, WHY_NOT_READ_OWN, what);
			if (member(o, "unsupported", &x))
				return fail(c, WHY_UNSUPP_BARE, what);
			return true;
		}
	}
	mc = omcid_model_layout((u16)id, lay);
	oc = omcid_class_layout((u16)id, lay);
	/* a
	 * known-false entry of a class the module keeps carries the RESTATEMENT of the module's class (gen_oem_classes.restated: the
	 * OEM's attribute set and access words at omcid's sizes, its defaults at omcid's widths) — read below as a known entry's,
	 * its defaults laid on omcid's layout: a row's instance in a mode whose tables lack the class starts from them, and the
	 * class stays the module's. Any other known-false entry's attrs are its record's own layout (the class for the MIB alone) */
	kept = lc->unknown && oc && omcid_module_keeps((u16)id);
	if (named && (replaces || (lc->unknown && !kept) || !oc))
		return fail(c, "%s: layout names the layout of omcid's class an entry is laid on (a class of its own lays itself out)",
			    what);
	if (member(o, "attrs", &v) && oc && !replaces && (!lc->unknown || kept)) {
		u8 prev = 0, last = 0, nadd = 0;
		u16 all = 0, add_off = 0;
		struct me_attr addv[16];
		if (creatable || pm)
			return fail(c, "%s restates omcid's class: creatable / pm are omcid's", what);
		if (template_dev && member(o, "get_values", &x))
			return fail(c, "%s: a template device's restatement takes no get_values (omcid's class answers with its own "
				    "values)", what);
		if (member(o, "absent", &x) || member(o, "present", &x))
			return fail(c, "%s: a restatement states the attribute set itself (no absent / present beside it)", what);
		if (!jv_is(v, '[') || jv_count(v) > 16u)
			return fail(c, "%s: attrs must list 0-16 attributes", what);
		for (u8 i = 0; i < oc->nattr; i++) {
			all |= omci_attr_bit(oc->attrs[i].number);
			if (oc->attrs[i].number > last)
				last = oc->attrs[i].number;
		}
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n, size;
			u32 acc = 0;
			bool tbl = false, has_acc;
			struct jv y;
			const struct me_attr *a;
			if (!keys_ok(c, x, aok, what, NULL))
				return false;
			if (!member(x, "n", &y) || !vint(c, y, 1, 16, "attribute n", &n) || n <= prev)
				return fail(c, "%s: attributes numbered 1-16, ascending", what);
			if (member(x, "source", &y))
				return fail(c, "%s attribute %u: a restatement gives no source (omcid's class counts its own)", what,
					    (unsigned)n);
			if (!member(x, "size", &y) || !vint(c, y, 1, 255, "attribute size", &size))
				return fail(c, "%s attribute %u: a size 1-255", what, (unsigned)n);
			if (member(x, "table", &y) && !vbool(c, y, "table", &tbl))
				return false;
			if ((has_acc = member(x, "access", &y)) && !word_of(c, y, ACCESS, "access", &acc))
				return false;
			if (!(a = attr_of(oc, (u8)n))) {
				/* an attribute omcid's class lacks — appended (a derived class) after omcid's last, with its size and
				 * the OEM's access; a table attribute has no row store in omcid's class: refused */
				if (!has_acc)
					return fail(c, "%s attribute %u: omcid's class lacks it — appended, it needs its access", what,
						    (unsigned)n);
				if (tbl)
					return fail(c, "%s attribute %u: a table attribute omcid's class lacks (no row store to append it to)",
						    what, (unsigned)n);
				if (n <= last)
					return fail(c, "%s attribute %u: omcid's class lacks it inside its own numbering (an attribute is "
						    "appended past omcid's last, %u)", what, (unsigned)n, (unsigned)last);
				addv[nadd].number = (u8)n;
				addv[nadd].size = (u8)size;
				addv[nadd].offset = (u16)(oc->data_size + add_off);
				addv[nadd].readable = (acc_bits(acc) & ACC_R) != 0;
				addv[nadd].writable = (acc_bits(acc) & ACC_W) != 0;
				addv[nadd].name = NULL;
				if (member(x, "name", &y) && !vstr(c, y, 63, "attribute name", &addv[nadd].name))
					return false;
				add_off = (u16)(add_off + size);
				lc->added |= omci_attr_bit((u8)n);
				nadd++;
			} else {
				/* a persona capability (omcid has the class only as one: ME 441) — the OEM's own layout restates it
				 * when it agrees (its access is the capability's) */
				if (has_acc && omcid_class_is_capability((u16)id) &&
				    ((acc_bits(acc) & ACC_S) || !(acc_bits(acc) & ACC_R) || !(acc_bits(acc) & ACC_W) != !a->writable))
					return fail(c, "%s attribute %u: access %s, omcid's capability %s — another layout (the capability takes "
						    "the OEM's it was built for)", what, (unsigned)n, ACCESS[acc], a->writable ? "RW" : "R");
				if (!tbl && !(oc->tbl && (oc->tbl->tbl_mask & omci_attr_bit((u8)n))) && a->size != size)
					return fail(c, "%s attribute %u: %u bytes, omcid's class %u — another class under that number: replaces "
						    "(a template device)", what, (unsigned)n, (unsigned)size, (unsigned)a->size);
			}
			if (has_acc) {
				/* the model's R of this attribute (an appended one has none: its own me_attr says the word's) */
				const struct omcid_model_attr *ma = a ? omcid_model_attr(mc, (u8)n) : NULL;
				omcid_library_attr_word(lc, (u8)n, acc, a ? (ma ? (ma->prop & OMCID_AP_RD) != 0 : a->readable) : true);
			} else {
				omcid_library_attr_present(lc, (u8)n);
			}
			prev = (u8)n;
		}
		if (member(o, "not_read", &x) && !not_read_of(c, x, oc, lc->present, what, &unread))
			return false;
		lc->absent = (u16)(all & ~lc->present & ~unread);
		restated = true;
		lc->restated = true;
		layout = mc && mc->fallback ? mc->fallback : oc;
		if (nadd) {
			/* the DERIVED class: omcid's class (its handlers, its attributes at their offsets) + the appended ones */
			struct me_attr *at = aalloc(c->A, (u32)(oc->nattr + nadd) * (u32)sizeof *at);
			if (!at)
				return fail(c, "out of memory");
			if ((u32)oc->data_size + add_off > OMCID_ME_DATA_MAX)
				return fail(c, "%s: %u bytes of attributes with the appended ones (at most %u)", what,
					    (unsigned)(oc->data_size + add_off), (unsigned)OMCID_ME_DATA_MAX);
			memcpy(at, oc->attrs, oc->nattr * sizeof *at);
			memcpy(at + oc->nattr, addv, nadd * sizeof *at);
			lc->cls = *oc;
			lc->cls.attrs = at;
			lc->cls.nattr = (u8)(oc->nattr + nadd);
			lc->cls.data_size = (u16)(oc->data_size + add_off);
			layout = &lc->cls;
		}
	} else if (member(o, "attrs", &v)) {
		struct me_attr *at;
		u32 na = jv_count(v), k = 0;
		u16 off = 0, tblm = 0, sbc = 0, wrm = 0, have = 0;
		u8 prev = 0;
		struct jv u;
		if (replaces && !oc)
			return fail(c, "%s: replaces, but omcid has no class of that number", what);
		if (!jv_is(v, '[') || na > 16u)
			return fail(c, "%s: attrs must list 0-16 attributes", what);
		if (!(at = aalloc(c->A, (na ? na : 1u) * (u32)sizeof *at)))
			return fail(c, "out of memory");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n, size;
			u32 acc;
			bool tbl = false;
			struct jv y;
			if (!keys_ok(c, x, aok, what, NULL))
				return false;
			if (!member(x, "n", &y) || !vint(c, y, 1, 16, "attribute n", &n) || n <= prev)
				return fail(c, "%s: attributes numbered 1-16, ascending", what);
			if (!member(x, "size", &y) || !vint(c, y, 1, 255, "attribute size", &size))
				return fail(c, "%s attribute %u: a size 1-255", what, (unsigned)n);
			if (!member(x, "access", &y) || !word_of(c, y, ACCESS, "access", &acc))
				return fail(c, "%s attribute %u: access R / RW / RWS / RS / W / - / WS", what, (unsigned)n);
			if (member(x, "table", &y) && !vbool(c, y, "table", &tbl))
				return false;
			if (member(x, "source", &y)) {
				char t[32] = "";
				u8 s;
				if (!pm)
					return fail(c, "%s attribute %u: a source counts a PM class's attribute (pm)", what, (unsigned)n);
				if (!jv_str(y, t, sizeof t))
					return fail(c, "%s attribute %u: source must be one of its words", what, (unsigned)n);
				for (s = 1; omcid_pm_source_word(s) && !str_eq(t, omcid_pm_source_word(s)); s++)
					;
				if (!omcid_pm_source_word(s))
					return fail(c, "%s attribute %u: source \"%s\" is not one of its words", what, (unsigned)n, t);
				lc->src[n - 1] = s;
			}
			at[k].number = (u8)n;
			at[k].size = (u8)size;
			at[k].offset = off;
			at[k].readable = (acc_bits(acc) & ACC_R) != 0;   /* the word's three properties */
			at[k].writable = (acc_bits(acc) & ACC_W) != 0;
			if (member(x, "name", &y) && !vstr(c, y, 63, "attribute name", &at[k].name))
				return false;
			if (at[k].writable)
				wrm |= omci_attr_bit((u8)n);
			have |= omci_attr_bit((u8)n);
			if (tbl)
				tblm |= (u16)(0x8000u >> (n - 1));
			if (acc_bits(acc) & ACC_S)
				sbc |= (u16)(0x8000u >> (n - 1));
			off = (u16)(off + size);
			prev = (u8)n;
			k++;
		}
		for (u8 n = 1; replaces && n <= omcid_class_nlayouts((u16)id); n++)
			if (!lay_clash(omcid_class_layout((u16)id, n), at, k, tblm))
				return fail(c, "%s: replaces a class whose layout agrees with omcid's%s (restate it instead)", what,
					    n > 1u ? " second" : "");
		/* (a known-false entry's layout is its record's, whatever omcid models: no clash rule, no handler but the store's) */
		if (off > OMCID_ME_DATA_MAX)
			return fail(c, "%s: %u bytes of attributes (at most %u)", what, (unsigned)off, (unsigned)OMCID_ME_DATA_MAX);
		lc->cls.attrs = at;
		lc->cls.nattr = (u8)k;
		lc->cls.data_size = off;
		lc->cls.sbc_mask = sbc;
		/* a class of its own's `unsupported` is read HERE — its layout is this list — before the messages the
		 * class takes are registered: for the OLT a held attribute is as absent, so it never makes the class take a message it
		 * would not take without it (a Set from a held attribute's write bit, a Get next from a held table). Its storage, its S
		 * (the Create's layout: sbc_mask) and its table's row store stay */
		if (member(o, "unsupported", &u) && !unsupported_of(c, u, lc, have, 0u, what))
			return false;
		unsup_read = true;
		lc->cls.actions[OMCI_ACT_GET] = omcid_persona_cls_get;
		if (tblm) {
			lc->tbl.tbl_mask = tblm;
			lc->tbl.copy = omcid_persona_tbl_copy;
			lc->cls.tbl = &lc->tbl;
			if (tblm & ~lc->unsupported)
				lc->cls.actions[OMCI_ACT_GET_NEXT] = omci_tbl_get_next;
		}
		if (wrm & ~lc->unsupported)
			lc->cls.actions[OMCI_ACT_SET] = tblm ? omcid_persona_cls_set : dp_set;
		if (creatable) {
			lc->cls.actions[OMCI_ACT_CREATE] = dp_create;
			lc->cls.actions[OMCI_ACT_DELETE] = omcid_generic_delete;
		}
		/* a PM history class of its own — attribute 1 the interval end time (1 byte), 2 the threshold data id (2 bytes);
		 * the PM group's Create / Delete / Set / Get / Get current data (intervals, thresholds, each attribute's source:
		 * omcid_pm.h omcid_pm_persona_class) */
		if (pm) {
			const struct me_attr *a1 = attr_of(&lc->cls, 1), *a2 = attr_of(&lc->cls, 2);
			if (!a1 || a1->size != 1u || !a2 || a2->size != 2u || tblm)
				return fail(c, "%s: a PM class has attribute 1 of 1 byte, attribute 2 of 2 bytes and no table", what);
			if (!creatable)
				return fail(c, "%s: a PM class is created by the OLT (creatable)", what);
			lc->pm = true;
			omcid_pm_persona_class(&lc->cls);
		}
		layout = &lc->cls;
	} else {
		if (pm || replaces)
			return fail(c, "%s: pm / replaces lay a class out (attrs)", what);
		bool only_acc = !member(o, "get_values", &x) && !member(o, "defaults", &x) && !member(o, "zero_defaults", &x) &&
				(member(o, "access", &x) || member(o, "absent", &x) || member(o, "present", &x) ||
				 member(o, "refuse", &x) || member(o, "not_uploaded", &x) || member(o, "unsupported", &x) ||
				 member(o, "actions", &x));
		if (template_dev && !only_acc)
			return fail(c, "%s: a template device's class needs its attrs", what);
		if ((!mc || !mc->fallback) && !(oc && omcid_class_is_capability((u16)id)))
			return fail(c, "%s: no attrs, and omcid does not model the class (its layout is unknown)", what);
		layout = mc && mc->fallback ? mc->fallback : oc;
	}
	if (member(o, "not_read", &v) && !restated)
		return fail(c, WHY_NOT_READ_OWN, what);
	if (member(o, "access", &v) || member(o, "absent", &v) || member(o, "present", &v)) {
		if (lc->cls.attrs)
			return fail(c, "%s: access / absent / present restate a modelled class (a class of its own, or a derived one, "
				    "gives its attrs' access)", what);
	}
	if (member(o, "access", &v)) {
		static const char *const xok[] = { "n", "access", NULL };
		if (!jv_is(v, '[') || !jv_count(v))
			return fail(c, "%s: access must list attributes", what);
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n;
			u32 acc;
			struct jv y;
			if (!keys_ok(c, x, xok, what, NULL) || !member(x, "n", &y) || !vint(c, y, 1, 16, "access n", &n) ||
			    !attr_of(layout, (u8)n))
				return fail(c, "%s: access names an attribute n the class has", what);
			if (!member(x, "access", &y) || !word_of(c, y, ACCESS, "access", &acc))
				return fail(c, "%s attribute %u: access R / RW / RWS / RS / W / - / WS", what, (unsigned)n);
			omcid_library_attr_writable(lc, (u8)n, (acc_bits(acc) & ACC_W) != 0);
		}
	}
	if (member(o, "absent", &v)) {
		if (!jv_is(v, '[') || !jv_count(v))
			return fail(c, "%s: absent must list attributes", what);
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n;
			if (!vint(c, x, 1, 16, "absent n", &n) || !attr_of(layout, (u8)n))
				return fail(c, "%s: absent names an attribute n the class has", what);
			omcid_library_attr_absent(lc, (u8)n);
		}
	}
	if (member(o, "present", &v)) {
		if (!jv_is(v, '[') || !jv_count(v))
			return fail(c, "%s: present must list attributes", what);
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n;
			if (!vint(c, x, 1, 16, "present n", &n) || !attr_of(layout, (u8)n))
				return fail(c, "%s: present names an attribute n the class has", what);
			if (lc->absent & omci_attr_bit((u8)n))   /* (before the setter: it takes the attribute out of absent) */
				return fail(c, "%s: an attribute both absent and present", what);
			omcid_library_attr_present(lc, (u8)n);
		}
	}
	/* `unsupported` [n…] — in EVERY entry form, read after the set it names its attributes in: a restatement's
	 * items (present), a bare entry's omcid's class (after its `absent` / `present` lists); a class of its own's was read with
	 * its attributes, above */
	if (!unsup_read && member(o, "unsupported", &v)) {
		u16 have = restated ? lc->present : 0;
		const struct me_class *k = restated ? NULL : layout;   /* (a bare entry: omcid's class) */
		for (u8 i = 0; k && i < k->nattr; i++)
			have |= omci_attr_bit(k->attrs[i].number);
		if (!unsupported_of(c, v, lc, have, restated ? 0u : lc->present, what))
			return false;
	}
	/* `not_uploaded` [n...] — attributes the class HAS (a Get / Set reaches them) that the stock ONT leaves out of its MIB
	 * upload (the DPN-FX3060V's option-word filter); an absent attribute is never uploaded anyway */
	if (member(o, "not_uploaded", &v)) {
		if (!jv_is(v, '[') || !jv_count(v))
			return fail(c, "%s: not_uploaded must list attributes", what);
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n;
			if (!vint(c, x, 1, 16, "not_uploaded n", &n) || !attr_of(layout, (u8)n))
				return fail(c, "%s: not_uploaded names an attribute n the class has", what);
			lc->not_uploaded |= (u16)(0x8000u >> (n - 1));
		}
		if (lc->not_uploaded & lc->unsupported)   /* (the member written named) */
			return fail(c, "%s: an attribute both unsupported and not_uploaded (an unsupported one is never uploaded)", what);
		if (lc->not_uploaded & lc->absent)
			return fail(c, "%s: an attribute both absent and not_uploaded (an absent one is never uploaded)", what);
	}
	if (member(o, "refuse", &v)) {
		static const char *const rok[] = { "n", "min", "max", "result", "mode", NULL };
		struct omcid_val_refusal *rr;
		u32 nr = jv_count(v), k = 0;
		if (!jv_is(v, '[') || !nr || nr > 16u)
			return fail(c, "%s: refuse must list 1-16 rules", what);
		if (!(rr = aalloc(c->A, nr * (u32)sizeof *rr)))
			return fail(c, "out of memory");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n, lo = 0, hi, res;
			struct jv y;
			const struct me_attr *a;
			if (!keys_ok(c, x, rok, what, NULL) || !member(x, "n", &y) || !vint(c, y, 1, 16, "refuse n", &n) ||
			    !(a = attr_of(layout, (u8)n)) || a->size > 4u)
				return fail(c, "%s: refuse names an attribute n of the class, of at most 4 bytes", what);
			hi = a->size == 4u ? 0xffffffffll : (1ll << (8 * a->size)) - 1;
			if (member(x, "min", &y) && !vint(c, y, 0, hi, "refuse min", &lo))
				return false;
			if (member(x, "max", &y) && !vint(c, y, lo, hi, "refuse max", &hi))
				return fail(c, "%s attribute %u: refuse max from min to the attribute's largest", what, (unsigned)n);
			if (!member(x, "result", &y) || !vint(c, y, 1, 9, "refuse result", &res) || res == 8)
				return fail(c, "%s attribute %u: refuse names the OEM's result 1-7 or 9", what, (unsigned)n);
			rr[k].mode = 0;
			if (member(x, "mode", &y) && !mode_ref(c, y, what, &rr[k].mode))
				return false;
			rr[k].n = (u8)n;
			rr[k].result = (u8)res;
			rr[k].min = (u32)lo;
			rr[k].max = (u32)hi;
			k++;
		}
		lc->refuse = rr;
		lc->nrefuse = (u8)k;
	}
	if (member(o, "get_values", &v)) {
		if (!jv_is(v, '['))
			return fail(c, "%s: get_values must be a list", what);
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			s64 n;
			struct jv y;
			const struct me_attr *a;
			if (!keys_ok(c, x, gok, what, NULL) || !member(x, "n", &y) || !vint(c, y, 1, 16, "get_values n", &n))
				return fail(c, "%s: a get value names its attribute n", what);
			a = attr_of(layout, (u8)n);
			if (!a || a->size > 4u)
				return fail(c, "%s: get_values attribute %u is not one of its attributes of at most 4 bytes", what,
					    (unsigned)n);
			if (gl->n >= ARRAY_LEN(gl->v))
				return fail(c, "too many get_values");
			if (!member(x, "hex", &y) || !hex_bytes(c, y, gl->v[gl->n].v, a->size, what))
				return false;
			gl->v[gl->n].cls = (u16)id;
			gl->v[gl->n].attr = (u8)n;
			gl->v[gl->n].len = a->size;
			gl->n++;
		}
	}
	if (member(o, "defaults", &v) || member(o, "zero_defaults", &v)) {
		u8 *img;
		if (!(img = aalloc(c->A, OMCID_ME_DATA_MAX)))
			return fail(c, "out of memory");
		if (member(o, "defaults", &v)) {
			if (!jv_is(v, '['))
				return fail(c, "%s: defaults must be a list", what);
			(void)jit_start(v, &it);
			while (jit_next(&it, NULL, &x)) {
				s64 n;
				struct jv y;
				const struct me_attr *a;
				if (!keys_ok(c, x, gok, what, NULL) || !member(x, "n", &y) || !vint(c, y, 1, 16, "defaults n", &n))
					return fail(c, "%s: a default names its attribute n", what);
				if (!(a = def_attr_at(c, lc, layout, oc, mc, (u8)n, what)))
					return false;
				if (!member(x, "hex", &y) || !hex_bytes(c, y, img + a->offset, a->size, what))
					return false;
				lc->def_mask |= (u16)(0x8000u >> (n - 1));
			}
		}
		if (member(o, "zero_defaults", &v)) {
			char zw[80];
			s64 z;
			snprintf(zw, sizeof zw, "%s: zero_defaults (an attribute mask)", what);
			if (!vint(c, v, 1, 0xffff, zw, &z))
				return false;
			for (u8 n = 1; n <= 16; n++) {
				u16 bit = (u16)(0x8000u >> (n - 1));
				const struct me_attr *a;
				if (!((u32)z & bit))
					continue;
				if (!(a = def_attr_at(c, lc, layout, oc, mc, n, what)))
					return false;
				if (lc->def_mask & bit)
					return fail(c, "%s: attribute %u has a default and a zero default", what, (unsigned)n);
				memset(img + a->offset, 0, a->size);
				lc->def_mask |= bit;
			}
		}
		lc->def = img;
	}
	/* (stored for EVERY entry, defaults or none — the compiled `layout` is the one fact, and def_on is where it is
	 * kept: omcid_layout_of(def_on) names the layout of omcid's class the entry was laid on, which the module registers while
	 * the entry is in force — omcid_fallback.c omcid_layout_stated) */
	lc->def_on = layout;
	/* `service` {tp_attr, vid_attr[, pcp_attr]} — the attributes of an instance of the class that give a service the
	 * OLT set up with no bridge port: tp a GEM interworking TP's id (2 bytes), vid its VLAN (2 bytes, the low 12 bits), pcp its
	 * priority (1 or 2 bytes); each an attribute the entry's layout has */
	if (member(o, "service", &v)) {
		static const char *const sok[] = { "tp_attr", "vid_attr", "pcp_attr", NULL };
		static const char *const sk[3] = { "tp_attr", "vid_attr", "pcp_attr" };
		u8 *dst[3] = { &lc->svc_tp, &lc->svc_vid, &lc->svc_pcp };
		if (!jv_is(v, '{') || !keys_ok(c, v, sok, what, NULL) || !member(v, "tp_attr", &x) || !member(v, "vid_attr", &x))
			return fail(c, "%s: service names its tp_attr and vid_attr", what);
		for (u32 k = 0; k < 3; k++) {
			s64 n;
			const struct me_attr *a;
			if (!member(v, sk[k], &x))
				continue;
			if (!vint(c, x, 1, 16, "service attribute", &n) || !(a = attr_of(layout, (u8)n)) || a->size < (k == 2 ? 1u : 2u) ||
			    a->size > 2u)
				return fail(c, "%s: service %s names attribute n of the class of %s bytes", what, sk[k],
					    k == 2 ? "1 or 2" : "2");
			*dst[k] = (u8)n;
		}
	}
	return true;
}

static bool one_class_held(struct pctx *c, struct jv o, bool template_dev, u8 ev, struct omcid_lib_class *lc, struct gl *gl)
{
	u32 d = mv_depth();
	bool ok;
	mv_hold(o);
	ok = one_class(c, o, template_dev, ev, lc, gl);
	mv_release(d);
	return ok;
}

static bool gets_keep(struct pctx *c, struct omcid_persona *p, const struct gl *gl)
{
	struct omcid_persona_get *g;
	if (!gl->n)
		return true;
	if (!(g = aalloc(c->A, gl->n * (u32)sizeof *g)))
		return fail(c, "out of memory");
	memcpy(g, gl->v, gl->n * sizeof *g);
	p->gets = g;
	p->ngets = gl->n;
	return true;
}

static bool classes_of(struct pctx *c, struct jv o, struct omcid_persona *p, u32 max)
{
	struct jv v, x;
	struct jit it;
	struct omcid_lib_class *a;
	struct gl *gl;
	u32 n, k = 0;
	bool ok = false;
	if (!member(o, "classes", &v))
		return true;
	n = jv_count(v);
	if (!jv_is(v, '[') || n > max)
		return fail(c, "classes must be a list of at most %u entries", (unsigned)max);
	if (!n)
		return true;
	if (!(a = aalloc(c->A, n * (u32)sizeof *a)) || !(gl = calloc(1, sizeof *gl)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_lib_class *lc;
		u8 ev;
		if (!fact_ev(c, x, p->evidence, &ev))
			goto out;
		lc = &a[k];
		if (!one_class_held(c, x, p->mib != NULL, ev, lc, gl))
			goto out;
		/* a class may have one entry per mode and OLT release — every earlier entry of it states `mode` or
		 * `when` (the last may state neither); the first in force is the class's */
		for (u32 i = 0; i < k; i++) {
			const struct omcid_lib_class *o2 = &a[i];
			if (o2->cls.class_id == lc->cls.class_id && !o2->when && !o2->mode) {
				(void)fail(c, "classes: class %u twice (an earlier entry of a class states mode or when)",
					   (unsigned)lc->cls.class_id);
				goto out;
			}
		}
		for (u32 i = 0; k && i + 1 < k; i++)
			if (a[i].cls.class_id == lc->cls.class_id && a[k - 1].cls.class_id != lc->cls.class_id) {
				(void)fail(c, "classes: the entries of class %u are not one after the other",
					   (unsigned)lc->cls.class_id);
				goto out;
			}
		for (u32 i = 0; i < k; i++)
			if (a[i].cls.class_id == lc->cls.class_id &&
			    (a[i].evidence == OMCID_PEV_PROVISIONAL) != (lc->evidence == OMCID_PEV_PROVISIONAL)) {
				(void)fail(c, "classes: class %u is stated under a confirmed and a provisional evidence (one evidence a class)",
					   (unsigned)lc->cls.class_id);
				goto out;
			}
		k++;
	}
	p->classes = a;
	p->nclasses = k;
	ok = gets_keep(c, p, gl);
out:
	free(gl);
	return ok;
}

/* ---------------------------------------------------------------------------- the facts both kinds carry */
static bool refusals_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const ok[] = { "class", "actions", "result", "evidence", NULL };
	struct jv v, x, y;
	struct jit it, it2;
	struct omcid_refusal_row *r;
	u32 n, k = 0;
	if (!member(o, "refusals", &v))
		return true;
	n = jv_count(v);
	if (!jv_is(v, '[') || n > 256u)
		return fail(c, "refusals must be a list");
	if (!n)
		return true;
	if (!(r = aalloc(c->A, n * (u32)sizeof *r)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_refusal_row row;
		s64 id, res = -1;
		struct jv w1;
		memset(&row, 0, sizeof row);
		if (!keys_ok(c, x, ok, "refusal", NULL))
			return false;
		if (!member(x, "class", &y) || !vint(c, y, 1, 65535, "refusal class", &id))
			return fail(c, "a refusal names its class");
		if (member(x, "result", &y) && (!vint(c, y, 1, 9, "refusal result", &res) || res == 8))
			return fail(c, "refusal of class %u: result 1-7 or 9", (unsigned)id);
		if (!member(x, "actions", &y) || !jv_is(y, '[') || !jv_count(y))
			return fail(c, "refusal of class %u: a list of actions", (unsigned)id);
		if (!fact_ev(c, x, p->evidence, &row.evidence))
			return false;
		row.cls = (u16)id;
		row.result = (s16)res;
		(void)jit_start(y, &it2);
		while (jit_next(&it2, NULL, &w1)) {
			u8 act;
			if (!act_of(c, w1, "refusal action", &act))
				return false;
			row.actions |= 1u << act;
		}
		/* one row key (the class and an action) under one evidence */
		for (u32 i = 0; i < k; i++)
			if (r[i].cls == row.cls && (r[i].actions & row.actions) &&
			    (r[i].evidence == OMCID_PEV_PROVISIONAL) != (row.evidence == OMCID_PEV_PROVISIONAL))
				return fail(c, "refusals: class %u is refused under a confirmed and a provisional evidence for one action",
					    (unsigned)id);
		r[k++] = row;
	}
	p->refusals = r;
	p->nrefusals = k;
	return true;
}

static bool fixed_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const ok[] = { "class", "action", "instance", "mask", "result", "evidence", NULL };
	struct jv v, x, y;
	struct jit it;
	struct omcid_fixed_answer *r;
	u32 n, k = 0, w;
	if (!member(o, "fixed_answers", &v))
		return true;
	n = jv_count(v);
	if (!jv_is(v, '[') || n > OMNG_PROW_MAX)
		return fail(c, "fixed_answers must be a list of at most %u rows", (unsigned)OMNG_PROW_MAX);
	if (!n)
		return true;
	if (!(r = aalloc(c->A, n * (u32)sizeof *r)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_fixed_answer row;
		s64 id, inst = 0, res, mask = 0;
		memset(&row, 0, sizeof row);
		if (!keys_ok(c, x, ok, "fixed answer", NULL))
			return false;
		if (!member(x, "class", &y) || !vint(c, y, 0, 65535, "fixed answer class", &id))
			return fail(c, "a fixed answer names its class (0-65535)");
		if (!member(x, "action", &y) || !word_of(c, y, omng_prow_action_words(), "fixed answer action", &w))
			return fail(c, "fixed answer of class %u: its action is one of the requests it may answer", (unsigned)id);
		row.any_inst = !member(x, "instance", &y);
		if (!row.any_inst && !vint(c, y, 0, 65535, "fixed answer instance", &inst))
			return false;
		if (member(x, "mask", &y)) {
			if (!vint(c, y, 1, 65535, "fixed answer mask", &mask))
				return false;
			if (!omng_prow_action_masked(w))
				return fail(c, "fixed answer of class %u: a mask is only for a request that carries one (set, get, get_next, "
					    "get_current_data, set_table)", (unsigned)id);
		}
		if (!member(x, "result", &y) || !vint(c, y, 0, 9, "fixed answer result", &res) || res == 8)
			return fail(c, "fixed answer of class %u: result 0-7 or 9", (unsigned)id);
		if (!fact_ev(c, x, p->evidence, &row.evidence))
			return false;
		row.cls = (u16)id;
		row.inst = (u16)inst;
		row.mask = (u16)mask;
		row.action = PACT_IDS[w];
		row.result = (u8)res;
		for (u32 i = 0; i < k; i++) {
			const struct omcid_fixed_answer *q = &r[i];
			if (q->cls == row.cls && q->action == row.action && q->any_inst == row.any_inst && q->inst == row.inst &&
			    q->mask == row.mask)
				return fail(c, "fixed_answers: the request of class %u is answered twice", (unsigned)id);
		}
		r[k++] = row;
	}
	p->fixed = r;
	p->nfixed = k;
	return true;
}

/* `ext_lengths` — a fact {v: [{actions: [words], result 0-9 or a list of them (absent = any),
 * len 1-64}...], evidence, src}: the content length of an EXTENDED answer as the OEM's stack builds it (omcid_persona_ext_shape;
 * the table in force, G.988's when no persona states one). A result needs an answer that carries one (Get all alarms / MIB
 * upload answer a command count) */
static bool ext_results(struct pctx *c, struct jv y, u16 *out)
{
	struct jv w;
	struct jit it;
	s64 res;
	*out = 0;
	if (!jv_is(y, '[')) {
		if (!vint(c, y, 0, 9, "ext_lengths result", &res))
			return false;
		*out = (u16)(1u << res);
		return true;
	}
	if (!jv_count(y))
		return fail(c, "ext_lengths: a result list names at least one result");
	(void)jit_start(y, &it);
	while (jit_next(&it, NULL, &w)) {
		if (!vint(c, w, 0, 9, "ext_lengths result", &res))
			return false;
		*out |= (u16)(1u << res);
	}
	return true;
}

static bool ext_lengths_of(struct pctx *c, struct jv e, struct omcid_persona *p)
{
	static const char *const ok[] = { "actions", "result", "len", NULL };
	struct jv o, v, x, y, w1;
	struct jit it, it2;
	struct omcid_ext_len *r;
	u8 ev;
	u32 n, k = 0;
	if (!member(e, "ext_lengths", &o))
		return true;
	if (!fact_obj(c, o, "ext_lengths", &v) || !fact_ev(c, o, p->evidence, &ev))
		return false;
	n = jv_count(v);
	if (!jv_is(v, '[') || !n || n > 32u)
		return fail(c, "ext_lengths: a list of 1-32 rows {actions, result, len}");
	if (!(r = aalloc(c->A, n * (u32)sizeof *r)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		s64 len;
		u16 res = 0;
		if (!keys_ok(c, x, ok, "ext_lengths row", NULL))
			return false;
		if (!member(x, "len", &y) || !vint(c, y, 1, 64, "ext_lengths len", &len))
			return fail(c, "an ext_lengths row names its len (1-64)");
		if (member(x, "result", &y) && !ext_results(c, y, &res))
			return false;
		if (!member(x, "actions", &y) || !jv_is(y, '[') || !jv_count(y))
			return fail(c, "an ext_lengths row names its actions");
		r[k].results = res;
		r[k].len = (u8)len;
		r[k].actions = 0;
		(void)jit_start(y, &it2);
		while (jit_next(&it2, NULL, &w1)) {
			u8 act;
			if (!act_of(c, w1, "ext_lengths action", &act))
				return false;
			if (res && (act == OMCI_ACT_GET_ALL_ALARMS || act == OMCI_ACT_MIB_UPLOAD))
				return fail(c, "ext_lengths: the %s answer carries no result", omcid_asked_action_name(act));
			r[k].actions |= 1u << act;
		}
		k++;
	}
	p->ext_len = r;
	p->next_len = k;
	p->fact_ev[OMCID_PF_EXT_LEN] = ev;
	return true;
}

/* a class-set fact {v: [class ids], evidence}: known_classes, success_classes, absent_classes */
static bool ids_fact(struct pctx *c, struct jv e, const char *key, u8 kind, struct omcid_persona *p)
{
	struct jv o, v;
	struct omcid_persona *dst = p;
	u8 ev;
	const u16 *a;
	u32 k;
	if (!member(e, key, &o))
		return true;
	if (!fact_obj(c, o, key, &v) || !fact_ev(c, o, p->evidence, &ev) || !vids(c, v, key, true, &a, &k))
		return false;
	if (kind == OMCID_PF_KNOWN) {
		dst->known = a;
		dst->nknown = k;
	} else if (kind == OMCID_PF_SUCCESS) {
		dst->success = a;
		dst->nsuccess = k;
	} else {
		dst->absent = a;
		dst->nabsent = k;
	}
	dst->fact_ev[kind] = ev;
	return true;
}

static bool dying_gasp_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v;
	bool b = true;
	p->dying_gasp = true;
	if (!member(o, "dying_gasp", &v))
		return true;
	if (!vbool(c, v, "dying_gasp", &b))
		return false;
	p->dying_gasp = b;
	p->dying_gasp_set = true;   /* the entry states it (the row `dying_gasp`'s in_force.from: model) */
	return true;
}

/* a FAMILY's policy — a fact {v: {slot: word, behaviours}, evidence, src} (a model's is its plain object, at its
 * entry's evidence: device_of) */
static bool family_policy_of(struct pctx *c, struct jv e, struct omcid_persona *p)
{
	struct jv o, v;
	u8 ev;
	if (!member(e, "policy", &o))
		return true;
	if (!fact_obj(c, o, "policy", &v) || !fact_ev(c, o, p->evidence, &ev) || !policy_of(c, v, &p->policy))
		return false;
	p->policy_set = true;
	p->fact_ev[OMCID_PF_POLICY] = ev;
	return true;
}

static bool facts_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v;
	if (member(o, "absent_classes", &v) && member(o, "known_classes", &v))
		return fail(c, "absent_classes beside known_classes: the class set already says which classes the stock ONT lacks");
	if (!ids_fact(c, o, "known_classes", OMCID_PF_KNOWN, p) || !refusals_of(c, o, p) || !classes_of(c, o, p, OMCID_LIB_CLASSES_MAX))
		return false;
	if (!ids_fact(c, o, "success_classes", OMCID_PF_SUCCESS, p) || !ids_fact(c, o, "absent_classes", OMCID_PF_ABSENT, p) ||
	    !fixed_of(c, o, p) || !ext_lengths_of(c, o, p))
		return false;
	if (p->kind == OMCID_PK_FAMILY) {
		struct jv f;
		u8 ev;
		u32 w;
		if (!family_policy_of(c, o, p))
			return false;
		p->answers_ev = -1;
		if (member(o, "answers", &f)) {
			/* (answers is shown whatever its evidence: answer-format data, never a rule by itself) */
			if (!fact_obj(c, f, "answers", &v) || !word_of(c, v, ANS_WORDS, "answers", &w) || !fact_ev(c, f, p->evidence, &ev))
				return false;
			p->answers = (u8)w;
			p->answers_ev = (s8)ev;
		}
		/* `start_offset` {v: [{olt, scheme}], evidence, src} — olt an OLT-G maker code (4 characters), scheme
		 * header | zero, at most 4; a starting hint whatever its evidence (the keeper and the driver's own detection correct it) */
		p->nsoe = 0;
		if (member(o, "start_offset", &f)) {
			static const char *const sok[] = { "olt", "scheme", NULL };
			static const char *const SOE_WORDS[] = { "zero", "header", NULL };
			struct jit it;
			struct jv x, y;
			if (!fact_obj(c, f, "start_offset", &v) || !fact_ev(c, f, p->evidence, &ev) || !jv_is(v, '['))
				return fail(c, "start_offset is {v: [{olt, scheme}], evidence, src}");
			(void)jit_start(v, &it);
			while (jit_next(&it, NULL, &x)) {
				char mk[8];
				if (p->nsoe >= ARRAY_LEN(p->soe) || !keys_ok(c, x, sok, "start_offset", NULL) || !member(x, "olt", &y) ||
				    !jv_str(y, mk, sizeof mk) || strlen(mk) != 4 || !member(x, "scheme", &y))
					return fail(c, "start_offset: at most 4 items {olt: a maker code of 4 characters, scheme}");
				if (!word_of(c, y, SOE_WORDS, "start_offset scheme", &w))
					return false;
				memcpy(p->soe[p->nsoe].olt, mk, 5);
				p->soe[p->nsoe].flag = (u8)w;
				p->nsoe++;
			}
		}
	}
	return true;
}

/* w is one of the '|'-separated words of list */
static bool enum_word(const char *list, const char *w)
{
	char item[16];
	for (unsigned i = 0; profile_list_item(list, i, item, sizeof item); i++)
		if (str_eq(item, w))
			return true;
	return false;
}

static bool cells_of(struct pctx *c, struct jv o, struct omcid_persona *p, bool family)
{
	struct omcid_cell a[PROFILE_FIELDS_N];
	bool txt[PROFILE_FIELDS_N];
	const struct profile_field *row[PROFILE_FIELDS_N];
	struct jv v, k, x, y;
	struct jit it;
	u32 n = 0;
	if (!member(o, "cells", &v))
		return true;
	if (!jit_start(v, &it) || !it.obj)
		return fail(c, "cells must be an object {coordinate: cell}");
	memset(a, 0, sizeof a);
	while (jit_next(&it, &k, &x)) {
		static const char *const ok[] = { "text", "hex", "v", "per_unit", "not_known", "inferred", "typed", "evidence", "modes",
						  NULL };
		const struct profile_field *f;
		struct omcid_cell *e;
		char kt[24], form[256], t[80];
		unsigned cls = 0, inst = 0, attr = 0, w = 0, lo = 0, hi = 0;
		u32 states = 0;
		char what[40];
		bool num;
		u8 *b;
		if (!key_text(k, kt, sizeof kt))
			return fail(c, "cells: a coordinate longer than 23 characters");
		if (is_text_key(kt))
			continue;
		snprintf(what, sizeof what, "cells: %s", kt);
		if (!profile_cell_parse(kt, &cls, &inst, &attr) || !(f = profile_field_cell(cls, inst, attr)))
			return fail(c, "cells: %s is not a coordinate the library takes", kt);
		if (family && !str_eq(kt, "257.2"))
			return fail(c, "cells: %s — only a model states it, a family its OMCC version (257.2) alone", kt);
		for (u32 i = 0; i < n; i++)
			if (a[i].cls == cls && a[i].inst == inst && a[i].attr == attr)
				return fail(c, "cells: %s twice", kt);
		if (!jv_is(x, '{') || !keys_ok(c, x, ok, "cells", NULL))
			return fail(c, "cells: %s must be an object {text | hex | v | per_unit | not_known}", kt);
		if (!family && member(x, "evidence", &y))
			return fail(c, "cells: %s — a model's cell is at its entry's evidence (no evidence of its own)", kt);
		if (member(x, "modes", &y)) {
			struct jit mi;
			struct jv mk, mv, vv;
			if (family || cls != 256 || attr != 4 || !jit_start(y, &mi) || !mi.obj || !jv_count(y) || jv_count(y) > 8u)
				return fail(c, "cells: %s — modes {MODE: {\"v\": 0-2}} on a model's 256.4 alone", kt);
			p->ntm_mode = 0;
			while (jit_next(&mi, &mk, &mv)) {
				char mn[24];
				s64 mv_n;
				if (!key_text(mk, mn, sizeof mn) || !mn[0] || !member(mv, "v", &vv) || !vint(c, vv, 0, 2, "cells: 256.4 modes v", &mv_n) ||
				    !(p->tm_mode[p->ntm_mode] = lstrn(c, mn, (u32)strlen(mn))))
					return fail(c, "cells: %s — modes {MODE: {\"v\": 0-2}}", kt);
				p->tm_mode_v[p->ntm_mode++] = (u8)mv_n;
			}
		}
		txt[n] = false;
		row[n] = f;
		e = &a[n++];
		e->cls = (u16)cls;
		e->inst = (u16)inst;
		e->attr = (u8)attr;
		if (!fact_ev(c, x, family ? OMCID_PEV_PROVISIONAL : p->evidence, &e->ev))
			return false;
		/* the row's form: its own, else its option's (gk_form_spec: the very text the pages validate with) */
		if (f->form)
			strlcpy(form, f->form, sizeof form);
		else
			gk_form_spec(gk_row(f->uci), form, sizeof form);
		num = !strncmp(form, "num:", 4) || !strncmp(form, "enum:", 5) || !strncmp(form, "omcc:", 5);
		if (num) {
			lo = 0;
			hi = 255;
			if (!strncmp(form, "num:", 4) && sscanf(form + 4, "%u:%u", &lo, &hi) != 2)
				return fail(c, "cells: %s: its form %s", kt, form);
		} else if ((!strncmp(form, "ident:", 6) && sscanf(form + 6, "%u", &w) == 1) ||
			   (!strncmp(form, "hex:", 4) && sscanf(form + 4, "%u", &w) == 1)) {
			if (!w || w > 64)
				return fail(c, "cells: %s: its form %s", kt, form);
		} else {
			return fail(c, "cells: %s: its form %s is no cell's", kt, form);
		}
		for (u32 i = 0; i < 5; i++) {
			static const char *const st[] = { "text", "hex", "v", "per_unit", "not_known" };
			states += member(x, st[i], &y) ? 1u : 0u;
		}
		if (states != 1u)
			return fail(c, "cells: %s in one state: text, hex, v, per_unit or not_known", kt);
		if (member(x, "typed", &y) && (strncmp(form, "ident:", 6) || member(x, "per_unit", &y) || member(x, "not_known", &y)))
			return fail(c, "cells: %s — typed is the text of a value, on an identity text's cell", kt);
		if (member(x, "per_unit", &y) || member(x, "not_known", &y)) {
			e->state = member(x, "per_unit", &y) ? OMCID_CELL_PER_UNIT : OMCID_CELL_NOT_KNOWN;
			if (member(x, "inferred", &v))
				return fail(c, "cells: %s — inferred says what a VALUE is inferred from", kt);
			if (!vstr(c, y, 300, "cells: per_unit / not_known", &e->words) || !e->words || !e->words[0])
				return fail(c, "cells: %s — per_unit / not_known say in words what a unit holds / what would settle it", kt);
			continue;
		}
		e->state = OMCID_CELL_VALUE;
		if (member(x, "inferred", &y) &&
		    (!vstr(c, y, 300, "cells: inferred", &e->words) || !e->words || !e->words[0]))
			return fail(c, "cells: %s — inferred says in words what the value is inferred from", kt);
		if (num) {
			s64 i64;
			if (!member(x, "v", &y) || !vint(c, y, lo, hi, what, &i64))
				return fail(c, "cells: %s is a number %u-%u as {\"v\": N}", kt, lo, hi);
			if (!strncmp(form, "enum:", 5)) {
				char want[8];
				snprintf(want, sizeof want, "%u", (unsigned)i64);
				if (!enum_word(form + 5, want))
					return fail(c, "cells: %s is one of %s", kt, form + 5);
			}
			e->len = hi > 255u ? 2u : 1u;
			if (!(b = aalloc(c->A, e->len)))
				return fail(c, "out of memory");
			if (e->len == 2u)
				*b++ = (u8)(i64 >> 8);
			*b = (u8)i64;
			e->bytes = e->len == 2u ? b - 1 : b;
			continue;
		}
		if (!(b = aalloc(c->A, w)))
			return fail(c, "out of memory");
		memset(b, 0, w);
		if (member(x, "text", &y)) {
			u32 tl;
			if (!jv_is(y, '"') || !jv_str(y, t, sizeof t) || !(tl = (u32)strlen(t)) || tl > w || t[0] == ' ' || t[tl - 1] == ' ')
				return fail(c, "cells: %s is a text of 1-%u printable characters, no blank at either end", kt, w);
			for (u32 i = 0; i < tl; i++)
				if ((u8)t[i] < 0x20u || (u8)t[i] > 0x7eu)
					return fail(c, "cells: %s is a text of 1-%u printable characters, no blank at either end", kt, w);
			memcpy(b, t, tl);
		} else if (!member(x, "hex", &y) || !hex_bytes(c, y, b, w, what)) {
			return fail(c, "cells: %s is a value as {\"text\"} or {\"hex\"} (%u bytes)", kt, w);
		}
		/* the value's text as its option holds it (omng_ident.h): it decodes to the value's bytes exactly, the zero padding
		 * included; none = the render of the bytes is the text */
		if (member(x, "typed", &y)) {
			char tt[OMCID_PROF_TEXT_MAX];
			u8 db[64];
			if (!jv_is(y, '"') || !jv_str(y, tt, sizeof tt) || !tt[0] || !omng_ident_fits(tt, w) ||
			    (omng_ident_decode(tt, db, w), memcmp(db, b, w)))
				return fail(c, "cells: %s — typed is the value's text as its option holds it (\\0, \\xHH), at most %u "
					       "characters, decoding to the value's bytes", kt, OMCID_PROF_TEXT_MAX - 1u);
			if (!(e->typed = lstrn(c, tt, (u32)strlen(tt))))
				return fail(c, "out of memory");
		}
		txt[n - 1] = !strncmp(form, "ident:", 6);
		e->len = (u8)w;
		e->bytes = b;
	}
	if (!n)
		return true;
	{
		/* the whole set: an ME 7 picture is every flag of both images, or none; a picture's versions are values; a product code
		 * / hash rides on a version that is a value */
		const struct omcid_cell *ver[2] = { NULL, NULL };
		u32 flags[2] = { 0, 0 };
		bool rides[2] = { false, false }, pc[2] = { false, false }, own[2] = { false, false };
		for (u32 i = 0; i < n; i++) {
			if (a[i].cls == 7 && a[i].inst <= 1u && a[i].attr == 1 && a[i].state == OMCID_CELL_PER_UNIT)
				own[a[i].inst] = true;
			if (a[i].cls != 7 || a[i].inst > 1u || a[i].state != OMCID_CELL_VALUE)
				continue;
			if (a[i].attr == 1)
				ver[a[i].inst] = &a[i];
			else if (a[i].attr >= 2 && a[i].attr <= 4)
				flags[a[i].inst]++;
			else if (a[i].attr == 5)
				pc[a[i].inst] = true;
			else
				rides[a[i].inst] = true;
		}
		for (u32 i = 0; i < 2; i++)
			rides[i] = rides[i] || (pc[i] && !own[i]);
		if ((flags[0] != 0 && flags[0] != 3u) || flags[0] != flags[1])
			return fail(c, "cells: the software images' flags (7.I.2-4) are values for both images, all three each, or for "
				       "neither (an ME 7 picture)");
		if (flags[0] && (!ver[0] || !ver[1]))
			return fail(c, "cells: an ME 7 picture is both images: its versions (7.0.1, 7.1.1) are values");
		for (u32 i = 0; i < 2; i++)
			if (rides[i] && !ver[i])
				return fail(c, "cells: image %u's product code / hash rides on its version (7.%u.1), which is no value (a "
					       "product code: nor the unit's own)", i, i);
		/* a text an owner's option of the row takes: the identity texts, and a version that is no picture's */
		for (u32 i = 0; i < n; i++) {
			const struct profile_field *f = row[i];
			char t[4 * 25 + 1];
			if (a[i].state != OMCID_CELL_VALUE || !txt[i] || !f->uci || (a[i].cls == 7 && flags[0])) {
				if (a[i].typed)
					return fail(c, "cells: %s — typed: no option's text is read there (an ME 7 picture's version)", f->cell);
				continue;
			}
			if (a[i].typed)
				strlcpy(t, a[i].typed, sizeof t);
			else
				(void)omng_ident_render(a[i].bytes, a[i].len, t);
			if (!t[0] || gk_check(f->uci, t, NULL, NULL, NULL, 0) != GK_OK)
				return fail(c, "cells: %s is a text the option %s takes", f->cell, f->uci + 9);
		}
	}
	{
		struct omcid_cell *keep = aalloc(c->A, n * (u32)sizeof *keep);
		u32 j = 0;
		if (!keep)
			return fail(c, "out of memory");
		for (u32 r = 0; r < PROFILE_FIELDS_N; r++)   /* in PROFILE_FIELDS' order */
			for (u32 i = 0; i < n; i++)
				if (PROFILE_FIELDS[r].cell && row[i] == &PROFILE_FIELDS[r])
					keep[j++] = a[i];
		p->cells = keep;
		p->ncells = j;
	}
	return true;
}

/* a model's `leaves` [KIND…] — the facts of its FAMILY its own evidence shows do not hold for it: each a
 * fact kind a family states (omcid_prof_family_kind), at most once; the resolver sets the family's statement of each aside
 * (omcid_profile.h (A); facts[].why `the model leaves it`). That the family states it, and that the model does not take it too,
 * are the compiler's joins (src/presets/lib_dist.py), which know the family */
static bool leaves_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v, x;
	struct jit it;
	char t[24];
	p->leaves = 0;
	if (!member(o, "leaves", &v))
		return true;
	if (!jv_is(v, '[') || !jv_count(v) || jv_count(v) > OMCID_PF__N)
		return fail(c, "leaves: a list of 1-%u fact kinds of the family", (unsigned)OMCID_PF__N);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		u8 k = 0;
		if (!jv_is(x, '"') || !jv_str(x, t, sizeof t))
			return fail(c, "leaves: each item a fact kind's name");
		while (k < OMCID_PF__N && !str_eq(omcid_persona_fact_name(k), t))
			k++;
		if (!omcid_prof_family_kind(k))
			return fail(c, "leaves: %s is not a fact a family states", t);
		if (p->leaves >> k & 1u)
			return fail(c, "leaves: %s named twice", t);
		p->leaves |= 1u << k;
	}
	return true;
}

/* ---------------------------------------------------------------------------- a device */
static const char *const ENTRY_KEYS[] = { "name", "label", "oem", "evidence", "evidence_from", "match", "model", "lines",
					  "operators", "router_advice", "provisional_in_force", "fidelity", "builds", "build_of",
					  "build", NULL };

static const char *const FID_LINES[] = { "none", "runs", "matched", NULL };
static const char *const FID_SOURCES[] = { "recording", "firmware", "display", "text", "identity", NULL };
static const char *const FID_WHERE[] = { "original", "module", NULL };

const char *omcid_fid_word(u32 kind, u32 i)
{
	const char *const *w = kind ? FID_SOURCES : FID_LINES;
	for (u32 k = 0; w[k]; k++)
		if (k == i)
			return w[k];
	return NULL;
}

static bool fid_word(struct pctx *c, struct jv o, const char *key, const char *const *words, u8 *out)
{
	char t[16] = "";
	struct jv v;
	if (!member(o, key, &v) || !jv_str(v, t, sizeof t))
		return fail(c, "fidelity: %s is missing", key);
	for (u8 k = 0; words[k]; k++)
		if (str_eq(t, words[k])) {
			*out = k;
			return true;
		}
	return fail(c, "fidelity: %s \"%s\" is not one of its words", key, t);
}

static bool fid_id_ok(const char *s)
{
	u32 n = s ? (u32)strlen(s) : 0u;
	if (!n || n > OMCID_FID_ID_MAX || !((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= '0' && s[0] <= '9')))
		return false;
	for (u32 i = 0; i < n; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_' || s[i] == '.' || s[i] == '-'))
			return false;
	return true;
}

/* the shipped text's `fidelity_asks` {ID: {where, family, cmds [1-8], doc}} -> c->fasks / c->nfasks (src/presets/lib_dist.py
 * fidelity_of: the one writer) */
static bool fid_asks_of(struct pctx *c, struct jv v)
{
	static const char *const ok[] = { "where", "family", "cmds", "doc", "private", NULL };
	struct jit it;
	struct jv k, x, y, z;
	u32 n = jv_count(v);
	struct omcid_fid_ask *a;
	if (!jv_is(v, '{') || n > 64u)
		return fail(c, "fidelity_asks is an object of at most 64 asks");
	if (!(a = aalloc(c->A, (n ? n : 1u) * (u32)sizeof *a)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, &k, &x)) {
		struct omcid_fid_ask *q = &a[c->nfasks];
		char t[OMCID_FID_ID_MAX + 2u] = "";
		struct jit ic;
		u8 w;
		memset(q, 0, sizeof *q);
		if (!jv_str(k, t, sizeof t) || !fid_id_ok(t) || !(q->id = lstrn(c, t, (u32)strlen(t))))
			return fail(c, "fidelity_asks: an ask id is a-z, 0-9, _ . -, 1-%u characters", (unsigned)OMCID_FID_ID_MAX);
		if (!jv_is(x, '{') || !keys_ok(c, x, ok, "an ask", NULL) || !fid_word(c, x, "where", FID_WHERE, &w) ||
		    !fstr(c, x, "family", 48, true, &q->family) || !fstr(c, x, "doc", OMCID_FID_ID_MAX, true, &q->doc) ||
		    !fid_id_ok(q->doc))
			return fail(c, "fidelity_asks %s: {where, family, cmds, doc}", q->id);
		q->where = FID_WHERE[w];
		if (!member(x, "private", &y) || !vbool(c, y, "fidelity_asks: private", &q->priv))
			return false;
		if (!member(x, "cmds", &y) || !jv_is(y, '[') || !jv_count(y) || jv_count(y) > OMCID_FID_CMDS_MAX)
			return fail(c, "fidelity_asks %s: cmds is a list of 1-%u commands", q->id, (unsigned)OMCID_FID_CMDS_MAX);
		(void)jit_start(y, &ic);
		while (jit_next(&ic, NULL, &z))
			if (!vstr(c, z, OMCID_FID_CMD_MAX, "a command", &q->cmds[q->ncmds++]))
				return false;
		c->nfasks++;
	}
	c->fasks = a;
	return true;
}

/* a shipped device's `fidelity` {g, l, s, k, i, u, z, ua, asks} -> p->fid; never on a profile document (the library's own) */
static bool fid_coord_ok(const char *s)
{
	unsigned c = 0, a = 0;
	u32 d = 0;
	if (*s == '0')
		return false;
	while (*s >= '0' && *s <= '9' && d < 6u)
		c = c * 10u + (unsigned)(*s++ - '0'), d++;
	if (!d || c > 65535u || *s++ != '.')
		return false;
	if (*s >= 'a' && *s <= 'z') {
		for (d = 0; (*s >= 'a' && *s <= 'z') || (d && *s == '_'); s++)
			if (++d > 11u)
				return false;
		return !*s;
	}
	if (*s == '0')
		return false;
	for (d = 0; *s >= '0' && *s <= '9' && d < 3u; d++)
		a = a * 10u + (unsigned)(*s++ - '0');
	return d && !*s && a >= 1u && a <= 16u;
}

static bool fid_of(struct pctx *c, struct jv v, struct omcid_persona *p)
{
	static const char *const ok[] = { "g", "l", "s", "k", "i", "u", "p", "z", "ua", "asks", NULL };
	static const char *const NUM[] = { "k", "i", "u", "z" };
	struct omcid_fid *f;
	struct jv x, y;
	struct jit it;
	s64 n;
	u16 *num[4];
	if (c->ship)
		return fail(c, "fidelity: a profile document never carries it (the library's own, by its device)");
	if (!jv_is(v, '{') || !keys_ok(c, v, ok, "fidelity", NULL))
		return fail(c, "fidelity is {g, l, s, k, i, u, p, z, ua, asks}");
	if (!(f = aalloc(c->A, (u32)sizeof *f)))
		return fail(c, "out of memory");
	memset(f, 0, sizeof *f);
	num[0] = &f->k;
	num[1] = &f->i;
	num[2] = &f->u;
	num[3] = &f->z;
	if (!member(v, "g", &x) || !vint(c, x, 1, 3, "fidelity: g", &n))
		return false;
	f->g = (u8)n;
	if (!fid_word(c, v, "l", FID_LINES, &f->l) || !fid_word(c, v, "s", FID_SOURCES, &f->s))
		return false;
	for (u32 i = 0; i < 4u; i++) {
		if (!member(v, NUM[i], &x) || !vint(c, x, 0, 65535, "fidelity: a count", &n))
			return false;
		*num[i] = (u16)n;
	}
	if (member(v, "p", &x)) {   /* (the fourth count: absent until fidelity.json states it) */
		if (!vint(c, x, 0, 65535, "fidelity: p", &n))
			return false;
		f->p = (u16)n;
		f->has_p = true;
	}
	if (!member(v, "ua", &x) || !jv_is(x, '[') || jv_count(x) > OMCID_FID_UA_MAX)
		return fail(c, "fidelity: ua is a list of at most %u coordinates", (unsigned)OMCID_FID_UA_MAX);
	if (jv_count(x)) {
		const char **ua = aalloc(c->A, jv_count(x) * (u32)sizeof *ua);
		if (!ua)
			return fail(c, "out of memory");
		(void)jit_start(x, &it);
		while (jit_next(&it, NULL, &y)) {
			if (!vstr(c, y, 17, "fidelity: ua", &ua[f->nua]) || !fid_coord_ok(ua[f->nua]))
				return fail(c, "fidelity: ua names CLASS.ATTR or CLASS.WORD (a class 1-65535, an attribute 1-16)");
			f->nua++;
		}
		f->ua = ua;
	}
	if (!member(v, "asks", &x) || !jv_is(x, '[') || jv_count(x) > OMCID_FID_ASKS_MAX)
		return fail(c, "fidelity: asks is a list of at most %u ask ids", (unsigned)OMCID_FID_ASKS_MAX);
	(void)jit_start(x, &it);
	while (jit_next(&it, NULL, &y)) {
		char t[OMCID_FID_ID_MAX + 2u] = "";
		const char *id = NULL;
		for (u32 k = 0; jv_str(y, t, sizeof t) && k < c->nfasks && !id; k++)
			if (str_eq(c->fasks[k].id, t))
				id = c->fasks[k].id;
		if (!id)
			return fail(c, "fidelity: asks names \"%s\", which is no ask of the library's table", t);
		f->asks[f->nasks++] = id;
	}
	p->fid = f;
	return true;
}
static const char *const MODEL_KEYS[] = { "id", "family", "leaves", "cells", "modes", "identify", "mib", "mib_values", "mib_not_known", "mib_rows",
					  "module_mib", "uni_type", "veip_layout", "pon_slot", "ip_hosts", "ident_pad", "cp_hw_ver_sync", "iop_mask", "router_point", "unsupported", "dying_gasp",
					  "sink_classes", "me_types", "test_readings", "policy", "oem_tables", "classes",
					  "known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers",
					  "ext_lengths", NULL };

static bool mib_unknown_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v, x;
	struct jit it;
	const char **names;
	u32 n;
	if (!member(o, "mib_not_known", &v))
		return true;
	n = jv_count(v);
	if (!jv_is(v, '[') || !n || n > 7u)
		return fail(c, "mib_not_known: a list of 1-7 mode names");
	if (!(names = aalloc(c->A, n * (u32)sizeof *names)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x))
		if (!vstr(c, x, OMCID_LIB_MODE_WORD_MAX, "mib_not_known", &names[p->nmib_unknown++]))
			return false;
	p->mib_unknown = names;
	return true;
}

static bool model_id_ok(const char *s);
static bool str_rfc(struct jv v, char *out, u32 cap);
static bool rows_frame(struct pctx *c, const char *text, u32 len, const char *want_id, struct jv *doc);
static bool rows_beside_of(struct pctx *c, struct jv doc, bool *out);
static const char *const ROW_EV[] = { "model", "provisional", NULL };   /* a row's evidence words (bit k of rows_on: ROW_EV[k]) */
/* a profile document's `rows_in_force` — 0-2 of the rows' evidence words
 * (model, provisional), each once: which of its rows apply (the export writes the classes in force where it was made). Only
 * beside mib_rows_text; that a named class has a row is the attach's (rows_get: the rows are read there) */
#define WHY_ROWS_ON_MISSING "its list of instances does not say which of its rows apply (rows_in_force): export the profile again " \
			    "from the module it came from"
static bool rows_on_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v, x;
	struct jit it;
	u32 w;
	if (!member(o, "rows_in_force", &v))
		return true;
	if (!member(o, "mib_rows_text", &x))
		return fail(c, "rows_in_force: only beside the rows document it speaks of (mib_rows_text)");
	if (!jv_is(v, '[') || jv_count(v) > 2u)
		return fail(c, "rows_in_force is a list of the rows' evidence classes in force: model, provisional, each once");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		if (!word_of(c, x, ROW_EV, "rows_in_force", &w))
			return false;
		if (p->rows_on >> w & 1u)
			return fail(c, "rows_in_force: \"%s\" twice", ROW_EV[w]);
		p->rows_on |= (u8)(1u << w);
	}
	p->rows_on_stated = true;
	return true;
}

bool omcid_shown_over_owned(u32 cls)
{
	return cls == 11 || cls == 263 || cls == 264 || cls == 329;
}

#define WHY_TEXT_ROWS "class %u, instance %u, is stated by the model's text and by its rows"
WHY_FITS(WHY_TEXT_ROWS, 0, 10u, FAIL_MAX);
static bool text_rows_one(struct pctx *c, const struct omcid_persona *p, struct jv doc)
{
	static const char *const LIST[] = { "rows", "not_created", "not_decoded" };
	struct jv ins, v, x, y;
	struct jit it;
	s64 cls;
	long i;
	if (!p->mib || !member(doc, "instances", &ins) || !jv_is(ins, '{'))
		return true;   /* (no text — or no instances: rows_body refuses the document) */
	for (u32 k = 0; k < ARRAY_LEN(LIST); k++) {
		if (!member(ins, LIST[k], &v) || !jv_is(v, '['))
			continue;
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			if (!(k ? jv_s64(x, &cls) : member(x, "class", &y) && jv_s64(y, &cls)) || cls < 1 || cls > 65535)
				continue;   /* (a malformed row: rows_body's to refuse) */
			if (!k && (cls == 262 || cls == 277 || cls == 278 || omcid_shown_over_owned((u32)cls)))
				continue;
			if ((i = omcid_mibfile_text_inst(p->mib, p->mib_len, (u16)cls)) >= 0)
				return fail(c, WHY_TEXT_ROWS, (unsigned)cls, (unsigned)i);
		}
	}
	return true;
}

static bool rows_named_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v;
	bool b = false;
	if (c->ship) {
		struct jv d;
		char *t;
		bool ok;
		if (member(o, "mib_rows", &v))
			return fail(c, "mib_rows: a profile document carries its rows document inline (mib_rows_text)");
		if (!member(o, "mib_rows_text", &v))
			return rows_on_of(c, o, p);   /* (rows_in_force alone: refused by name) */
		if (!(t = malloc(OMCID_LIB_ROWS_TEXT_MAX + 1u)))
			return fail(c, "out of memory");
		ok = jv_is(v, '"') && str_rfc(v, t, OMCID_LIB_ROWS_TEXT_MAX + 1u) ? rows_frame(c, t, (u32)strlen(t), NULL, &d) :
		     fail(c, "mib_rows_text must be a rows document's text of at most %u KiB", OMCID_LIB_ROWS_TEXT_MAX / 1024u);
		/* a profile document carrying its template (mib_text) beside rows that say they are the model's whole
		 * statement of instances is refused by name (rows that say beside_text may come without the text: an export writes it
		 * only where it is the shape) */
		if (ok && (!rows_beside_of(c, d, &b) ||
			   (p->mib && !b &&
			    !fail(c, "mib_text beside rows that say they are the model's whole list of instances (beside_text)"))))
			ok = false;
		ok = ok && text_rows_one(c, p, d);
		free(t);
		if (!ok || !fstr(c, o, "id", 40, true, &p->model_id) || !rows_on_of(c, o, p))
			return false;
		/* ONE SPELLING — the rows document and the evidence classes of it in force are stated together or
		 * not at all (an export always writes both); "absent = every row" was a second spelling of the list naming all */
		if (!p->rows_on_stated)
			return fail(c, WHY_ROWS_ON_MISSING);
		p->rows_named = true;
		return true;
	}
	if (!member(o, "mib_rows", &v))
		return true;
	if (!jv_bool(v, &b) || !b)
		return fail(c, "mib_rows is true (the model states its own instances as rows) or absent");
	if (!fstr(c, o, "id", 40, true, &p->model_id) || !model_id_ok(p->model_id))
		return fail(c, "mib_rows: the model's id names its rows document (1-40 of A-Z, a-z, 0-9, _)");
	p->rows_named = true;
	return true;
}

/* p's mode names hold — every name of mib_not_known is one of its modes, and every section header of its own template
 * (omcid_mibfile_section) reads; false + why (cap: at least MODES_WHY_MAX) */
#define MODES_SECTION_SHOWN 40u   /* a section header the reason names: its first 40 bytes (a line of the text, not a label) */
#define MODES_WHY_MAX (OMCID_LIB_WHY_WORDS + MODES_SECTION_SHOWN)
#define WHY_MODE_UNKNOWN  "mib_not_known: %s is not one of its modes"
#define WHY_MODE_SECTION  "its template's section %.*s is not [common] or [mode <its modes>]"
WHY_FITS(WHY_MODE_UNKNOWN, 0, OMCID_LIB_MODE_WORD_MAX, MODES_WHY_MAX);
WHY_FITS(WHY_MODE_SECTION, 0, MODES_SECTION_SHOWN, MODES_WHY_MAX);
_Static_assert(MODES_WHY_MAX <= FAIL_MAX && MODES_WHY_MAX <= OMCID_LIB_WHY_MAX, "a modes reason is a message and a reason");
static bool modes_why(const struct omcid_persona *p, char *why, size_t cap)
{
	for (u8 i = 0; i < p->nmib_unknown; i++) {
		bool hit = false;
		for (u8 k = 0; k < p->nmodes; k++)
			hit = hit || str_eq(p->modes[k].name, p->mib_unknown[i]);
		if (!hit) {
			snprintf(why, cap, WHY_MODE_UNKNOWN, p->mib_unknown[i]);
			return false;
		}
	}
	for (const char *s = p->mib; s && *s;) {
		const char *e = strchr(s, '\n');
		u32 len = e ? (u32)(e - s) : (u32)strlen(s);
		if (*s == '[' && omcid_mibfile_section(s, len, p, 0) < 0) {
			snprintf(why, cap, WHY_MODE_SECTION, (int)(len < MODES_SECTION_SHOWN ? len : MODES_SECTION_SHOWN), s);
			return false;
		}
		s = e ? e + 1 : s + len;
	}
	return true;
}

static bool modes_check(struct pctx *c, const struct omcid_persona *p)
{
	char why[MODES_WHY_MAX];
	return modes_why(p, why, sizeof why) || fail(c, "%s", why);
}

/* test_readings [{type 1-255, hex (2 bytes)}] (1-4) — the ANI-G self-test readings after the five */
static bool shape_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v, x, y;
	struct jit it;
	s64 i64;
	u32 n;
	if (member(o, "test_readings", &v)) {
		struct omcid_persona_reading *a;
		if (!jv_is(v, '[') || !(n = jv_count(v)) || n > 4u || !(a = aalloc(c->A, n * (u32)sizeof *a)))
			return fail(c, "test_readings: 1-4 readings");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			static const char *const ok[] = { "type", "hex", NULL };
			u8 b[2];
			if (!keys_ok(c, x, ok, "test_readings", NULL) || !member(x, "type", &y) || !vint(c, y, 1, 255, "type", &i64))
				return fail(c, "test_readings: a type 1-255");
			a[p->nreadings].type = (u8)i64;
			if (!member(x, "hex", &y) || !hex_bytes(c, y, b, 2, "test_readings hex"))
				return false;
			a[p->nreadings++].value = (u16)(b[0] << 8 | b[1]);
		}
		p->readings = a;
	}
	return true;
}

static bool name_ok(const char *s)
{
	if (!s || !s[0] || strlen(s) > OMCID_LIB_NAME_MAX || !(s[0] >= 'a' && s[0] <= 'z'))
		return false;
	for (const char *q = s; *q; q++)
		if (!((*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_'))
			return false;
	return true;
}

/* a template's text into the entry, its comment and blank lines dropped (the MIB loader skips them too) */
static bool template_keep(struct pctx *c, const char *file, const char *raw, u32 n, struct omcid_persona *p)
{
	char *out = aalloc(c->A, n + 1u);
	u32 o = 0;
	if (!out)
		return fail(c, "out of memory");
	for (const char *s = raw; s < raw + n;) {
		const char *e = memchr(s, '\n', (size_t)(raw + n - s));
		const char *t = s;
		u32 len = e ? (u32)(e - s + 1) : (u32)(raw + n - s);
		while (t < s + len && (*t == ' ' || *t == '\t' || *t == '\r'))
			t++;
		if (t < s + len && *t != '\n' && *t != '#') {
			memcpy(out + o, s, len);
			o += len;
		}
		s += len;
	}
	out[o] = 0;
	p->mib = out;
	p->mib_len = o;
	if (!(p->mib_file = lstrn(c, file, (u32)strlen(file))))
		return fail(c, "out of memory");
	return true;
}

#define WHY_MIB_NAME   "mib \"%s\": a template file name ending .ini"
#define WHY_MIB_PLAIN  "mib \"%s\": not a plain file name"
#define WHY_MIB_UNREAD "mib %s: cannot be read"
#define WHY_MIB_PATH   "mib %s: %s"
WHY_FITS(WHY_MIB_NAME, 0, OMCID_LIB_MIB_FILE_MAX, FAIL_MAX);
WHY_FITS(WHY_MIB_PLAIN, 0, OMCID_LIB_MIB_FILE_MAX, FAIL_MAX);
WHY_FITS(WHY_MIB_UNREAD, 0, OMCID_LIB_MIB_FILE_MAX, FAIL_MAX);
WHY_FITS(WHY_MIB_PATH, sizeof "larger than 32 KiB", OMCID_LIB_PATH_MAX + OMCID_LIB_MIB_FILE_MAX, FAIL_MAX);
static bool read_template(struct pctx *c, const char *file, struct omcid_persona *p)
{
	char path[OMCID_LIB_PATH_MAX + OMCID_LIB_MIB_FILE_MAX + 1u], *raw;   /* (the templates' directory and a file name) */
	long n;
	bool ok;
	size_t fl = strlen(file);
	if (fl < 5 || fl > OMCID_LIB_MIB_FILE_MAX || strcmp(file + fl - 4, ".ini"))
		return fail(c, WHY_MIB_NAME, file);
	for (const char *q = file; *q; q++)
		if (!((*q >= 'a' && *q <= 'z') || (*q >= 'A' && *q <= 'Z') || (*q >= '0' && *q <= '9') || *q == '_' || *q == '-' ||
		      *q == '.') || (q[0] == '.' && q[1] == '.'))
			return fail(c, WHY_MIB_PLAIN, file);
	snprintf(path, sizeof path, "%s%s", c->tmpl_dir ? c->tmpl_dir : "", file);
	if (!c->rd || !(raw = malloc(OMCID_LIB_TMPL_MAX)))
		return fail(c, WHY_MIB_UNREAD, file);
	n = c->rd(c->user, path, raw, OMCID_LIB_TMPL_MAX);
	if (n <= 0) {
		free(raw);
		return fail(c, WHY_MIB_PATH, path, n == -EFBIG ? "larger than 32 KiB" : n == 0 ? "empty" : "cannot be read");
	}
	ok = template_keep(c, file, raw, (u32)n, p);
	free(raw);
	return ok;
}

static bool tok_span(const char *s, const char *end, const char **b, const char **e)
{
	while (s < end && *s == ' ')
		s++;
	if (s >= end)
		return false;
	*b = s;
	if (*s == '\'' || *s == '"') {
		const char *q = memchr(s + 1, *s, (size_t)(end - s - 1));
		*e = q ? q + 1 : end;
	} else {
		const char *q = memchr(s, ' ', (size_t)(end - s));
		*e = q ? q : end;
	}
	return true;
}

static bool mib_value_lay(struct pctx *c, struct omcid_persona *p, u32 cls, u32 inst, u32 attr, const char *tok)
{
	const char *t = p->mib, *tend = p->mib + p->mib_len;
	while (t < tend) {
		const char *nl = memchr(t, '\n', (size_t)(tend - t)), *le = nl ? nl : tend, *h = memchr(t, '#', (size_t)(le - t));
		const char *end = h ? h : le, *b, *e, *at = t;
		char num[16];
		u32 k = 0, v[2] = { 0, 0 };
		bool ok = true;
		if (end > t && end[-1] == '\r')
			end--;
		/* the class and the instance: '?' / '*' open a flag token of their own, as the loader consumes it */
		if (tok_span(at, end, &b, &e) && (*b == '?' || *b == '*'))
			at = e;
		for (; k < 2 && ok; k++) {
			char *x;
			if (!(ok = tok_span(at, end, &b, &e)) || e - b >= (long)sizeof num)
				break;
			memcpy(num, b, (size_t)(e - b));
			num[e - b] = 0;
			v[k] = (u32)strtoul(num, &x, 0);
			ok = *x == 0;
			at = e;
		}
		if (ok && k == 2 && v[0] == cls && v[1] == inst) {
			char *out;
			u32 n;
			for (k = 1; k <= attr; k++) {
				if (!tok_span(at, end, &b, &e))
					return fail(c, "mib_values: the line %u %u of %s holds no attribute %u", (unsigned)cls, (unsigned)inst,
						    p->mib_file ? p->mib_file : "the template", (unsigned)attr);
				if (k < attr)
					at = e;
			}
			n = (u32)(b - p->mib) + (u32)strlen(tok) + (u32)(tend - e);
			if (n >= OMCID_LIB_TMPL_MAX || !(out = aalloc(c->A, n + 1u)))
				return fail(c, "mib_values: the text grows past %u bytes", (unsigned)OMCID_LIB_TMPL_MAX);
			memcpy(out, p->mib, (size_t)(b - p->mib));
			memcpy(out + (b - p->mib), tok, strlen(tok));
			memcpy(out + (b - p->mib) + strlen(tok), e, (size_t)(tend - e));
			out[n] = 0;
			p->mib = out;
			p->mib_len = n;
			return true;
		}
		t = nl ? nl + 1 : tend;
	}
	return fail(c, "mib_values: %s has no line of class %u instance %u", p->mib_file ? p->mib_file : "the template", (unsigned)cls,
		    (unsigned)inst);
}

static bool mib_values_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const ok[] = { "class", "id", "attr", "written", NULL };
	struct jv v, x, y;
	struct jit it;
	if (!member(o, "mib_values", &v))
		return true;
	if (c->ship)
		return fail(c, "mib_values: a profile document carries its template inline, laid already");
	if (!p->mib)
		return fail(c, "mib_values over no template: a build's values lie over its base's text (mib)");
	if (!jv_is(v, '[') || !jv_count(v) || jv_count(v) > OMCID_MIB_VALUES_MAX)
		return fail(c, "mib_values must be a list of 1-%u values", (unsigned)OMCID_MIB_VALUES_MAX);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		s64 cls, inst, attr;
		const char *tok;
		if (!jv_is(x, '{') || !keys_ok(c, x, ok, "a mib value", NULL) || !member(x, "class", &y) ||
		    !vint(c, y, 1, 65535, "mib_values class", &cls) || !member(x, "id", &y) || !vint(c, y, 0, 65535, "mib_values id", &inst) ||
		    !member(x, "attr", &y) || !vint(c, y, 1, 16, "mib_values attr", &attr) || !fstr(c, x, "written", 254, true, &tok))
			return false;
		if (!tok[0] || strpbrk(tok, " '\"#"))
			return fail(c, "mib_values written \"%s\": one template token (no blank, quote or '#')", tok);
		if (!mib_value_lay(c, p, (u32)cls, (u32)inst, (u32)attr, tok))
			return false;
	}
	return true;
}

static bool builds_of(struct pctx *c, struct jv e, struct omcid_persona *p)
{
	static const char *const ok[] = { "build", "name", NULL };
	struct jv v, x, y;
	struct jit it;
	if (c->ship && (member(e, "builds", &v) || member(e, "build_of", &v) || member(e, "build", &v)))
		return fail(c, "builds / build_of / build: a device's builds are the shipped library's — a profile document carries none");
	if ((member(e, "build_of", &v) != member(e, "build", &x)) ||
	    !fstr(c, e, "build_of", 40, false, &p->build_of) || !fstr(c, e, "build", OMCID_BUILD_MAX, false, &p->build))
		return fail(c, "build_of and build: a build variant states both");
	if (!member(e, "builds", &v))
		return true;
	if (p->build_of)
		return fail(c, "builds beside build_of: a variant is no base");
	if (!jv_is(v, '[') || jv_count(v) < 2u || jv_count(v) > OMCID_BUILDS_MAX)
		return fail(c, "builds must be a list of 2-%u builds (the default first)", (unsigned)OMCID_BUILDS_MAX);
	{
		struct omcid_build *b = aalloc(c->A, jv_count(v) * (u32)sizeof *b);
		if (!b)
			return fail(c, "out of memory");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			if (!jv_is(x, '{') || !keys_ok(c, x, ok, "a build", NULL) || !member(x, "build", &y) ||
			    !vstr(c, y, OMCID_BUILD_MAX, "builds: build", &b[p->nbuilds].build) || !b[p->nbuilds].build[0] ||
			    !member(x, "name", &y) || !vstr(c, y, 40, "builds: name", &b[p->nbuilds].name))
				return fail(c, "builds: a build is {build (1-%u characters), name}", (unsigned)OMCID_BUILD_MAX);
			for (u32 k = 0; k < p->nbuilds; k++)
				if (!strcmp(b[k].build, b[p->nbuilds].build))
					return fail(c, "builds: %s twice", b[k].build);
			p->nbuilds++;
		}
		if (strcmp(b[0].name, p->name ? p->name : ""))
			return fail(c, "builds: the first build is the device's own (its default)");
		p->builds = b;
	}
	return true;
}

/* `lines` (the lines the device is proven on: the count is kept) and `operators` (who issues the model) */
static bool lines_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const ok[] = { "operator", "country", "olt_vendor", "image", NULL };
	struct jv v, x, y;
	struct jit it;
	const char *t;
	u32 n;
	if (member(o, "lines", &v)) {
		if (!jv_is(v, '[') || (n = jv_count(v)) > 16u)
			return fail(c, "lines must be a list of at most 16 lines");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			if (!jv_is(x, '{') || !keys_ok(c, x, ok, "lines", NULL))
				return fail(c, "lines: a line is an object {operator, country, olt_vendor, image}");
			if (member(x, "operator", &y) && (!vstr(c, y, 40, "lines: operator", &t) || !t[0]))
				return fail(c, "lines: operator is a text of 1-40 characters");
			if (member(x, "country", &y) && (!vstr(c, y, 2, "lines: country", &t) || strlen(t) != 2 ||
							 t[0] < 'A' || t[0] > 'Z' || t[1] < 'A' || t[1] > 'Z'))
				return fail(c, "lines: country is two capital letters");
			if (member(x, "olt_vendor", &y) && (!vstr(c, y, 4, "lines: olt_vendor", &t) || strlen(t) != 4))
				return fail(c, "lines: olt_vendor is 4 characters");
			if (member(x, "image", &y) && (!vstr(c, y, 24, "lines: image", &t) || !t[0]))
				return fail(c, "lines: image is a text of 1-24 characters");
		}
		p->nlines = n;
	}
	if (member(o, "operators", &v)) {
		const char **a = NULL;
		if (!jv_is(v, '[') || (n = jv_count(v)) > 16u)
			return fail(c, "operators must be a list of at most 16 names");
		if (n && !(a = aalloc(c->A, n * (u32)sizeof *a)))
			return fail(c, "out of memory");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			if (!vstr(c, x, 40, "operators: a name", &a[p->noperators]) || !a[p->noperators][0])
				return fail(c, "operators: a name is a text of 1-40 characters");
			p->noperators++;
		}
		p->operators = a;
	}
	return true;
}

/* `router_advice` — what the router must do outside OMCI (shown, never applied). The kinds are a CLOSED list and each
 * takes only its own keys: never a value that identifies a unit (no MAC, no address) */
static const char *const RA_KINDS[] = { "wan_vlan", "wan_proto", "dhcp_vendor_class", "dhcp_client_id", "wan_mac_gateway",
					"igmp_version", "mtu", NULL };   /* OMCID_RA_* */
static bool advice_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const KEYS[OMCID_RA__N][7] = {
		{ "kind", "required", "evidence", "lines", "vid", "tagged", NULL },
		{ "kind", "required", "evidence", "lines", "proto", NULL },
		{ "kind", "required", "evidence", "lines", "text", NULL },
		{ "kind", "required", "evidence", "lines", "form", NULL },
		{ "kind", "required", "evidence", "lines", NULL },
		{ "kind", "required", "evidence", "lines", "v", NULL },
		{ "kind", "required", "evidence", "lines", "bytes", NULL },
	};
	static const char *const PROTO[] = { "dhcp", "pppoe", "static", NULL };
	static const char *const FORM[] = { "mac", "text", NULL };
	struct jv v, x, y;
	struct jit it;
	struct omcid_router_advice *a;
	u32 n, w;
	if (!member(o, "router_advice", &v))
		return true;
	if (!jv_is(v, '[') || (n = jv_count(v)) > 8u)
		return fail(c, "router_advice must be a list of at most 8 rows");
	if (!n)
		return true;
	if (!(a = aalloc(c->A, n * (u32)sizeof *a)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_router_advice *r = &a[p->nadvice];
		char what[48];
		s64 i64 = 0;
		memset(r, 0, sizeof *r);
		if (!jv_is(x, '{') || !member(x, "kind", &y) || !word_of(c, y, RA_KINDS, "router_advice kind", &w))
			return fail(c, "router_advice: a row names its kind");
		snprintf(what, sizeof what, "router_advice %s", RA_KINDS[w]);
		if (!keys_ok(c, x, KEYS[w], what, NULL))
			return false;
		r->kind = (u8)w;
		if (!member(x, "required", &y) || !vbool(c, y, "required", &r->required))
			return fail(c, "%s: required is true or false", what);
		if (!fact_ev(c, x, p->evidence, &r->evidence))
			return false;
		if (member(x, "lines", &y)) {
			if (!vint(c, y, 0, 255, "router_advice lines", &i64))
				return false;
			r->lines = (u8)i64;
		}
		switch (w) {
		case OMCID_RA_WAN_VLAN:
			if (!member(x, "vid", &y) || !vint(c, y, 1, 4094, "vid", &i64) || !member(x, "tagged", &y) ||
			    !vbool(c, y, "tagged", &r->tagged))
				return fail(c, "%s: vid 1-4094 and tagged true or false", what);
			r->num = (u16)i64;
			break;
		case OMCID_RA_WAN_PROTO:
			if (!member(x, "proto", &y) || !word_of(c, y, PROTO, "proto", &w))
				return fail(c, "%s: proto dhcp, pppoe or static", what);
			r->text = PROTO[w];
			break;
		case OMCID_RA_DHCP_VENDOR_CLASS:
			if (!member(x, "text", &y) || !vstr(c, y, 32, "text", &r->text) || !r->text[0])
				return fail(c, "%s: text of 1-32 characters", what);
			for (const char *q = r->text; *q; q++)
				if (*q < 0x20 || *q > 0x7e)
					return fail(c, "%s: text of plain characters", what);
			break;
		case OMCID_RA_DHCP_CLIENT_ID:
			if (!member(x, "form", &y) || !word_of(c, y, FORM, "form", &w))
				return fail(c, "%s: form mac or text", what);
			r->text = FORM[w];
			break;
		case OMCID_RA_IGMP_VERSION:
			if (!member(x, "v", &y) || !vint(c, y, 2, 3, "v", &i64))
				return fail(c, "%s: v 2 or 3", what);
			r->num = (u16)i64;
			break;
		case OMCID_RA_MTU:
			if (!member(x, "bytes", &y) || !vint(c, y, 576, 9216, "bytes", &i64))
				return fail(c, "%s: bytes 576-9216", what);
			r->num = (u16)i64;
			break;
		default:   /* wan_mac_gateway: the kind says it all */
			break;
		}
		p->nadvice++;
	}
	p->advice = a;
	return true;
}

/* the family of that name among S's entries, else NULL */
static const struct omcid_persona *src_family(const struct src *S, const char *name)
{
	for (u32 i = S ? S->ndev : 0; S && i < S->n; i++)
		if (str_eq(S->p[i].name, name))
			return &S->p[i];
	return NULL;
}

/* a JSON string decoded BY RFC 8259 into out (cap bytes, NUL-terminated): a \uXXXX escape is a code point, written as
 * UTF-8 (a surrogate pair as one); a raw byte stands for itself. lib/json's jv_str reads \u0080-\u00ff as ONE byte (the pair
 * of the status writer's rule for a byte that is no text, omng_status.c) — right for a status value read back, wrong for a
 * template's text another writer made: an export's "\u00a7" (the G-010G-R template's section sign) must come back as the
 * two bytes it was. false = it does not fit, or an escape is malformed */
static bool str_rfc(struct jv v, char *out, u32 cap)
{
	u32 o = 0;
	if (!cap || v.n < 2 || v.p[0] != '"')
		return false;
	for (u32 i = 1; i + 1 < v.n; i++) {
		u32 cp = (u8)v.p[i], nb;
		if (v.p[i] == '\\' && i + 2 < v.n) {
			char e = v.p[++i];
			switch (e) {
			case 'n': cp = '\n'; break;
			case 't': cp = '\t'; break;
			case 'r': cp = '\r'; break;
			case 'b': cp = '\b'; break;
			case 'f': cp = '\f'; break;
			case 'u': {
				u32 w[2] = { 0, 0 }, nw = 1;
				for (u32 k = 0; k < nw; k++) {
					if (i + 4 >= v.n)
						return false;
					for (u32 d = 1; d <= 4; d++) {
						char h = (char)(v.p[i + d] | 0x20);
						if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f')))
							return false;
						w[k] = w[k] * 16u + (u32)(h <= '9' ? h - '0' : h - 'a' + 10);
					}
					i += 4;
					/* a high surrogate takes the low one that follows it */
					if (!k && w[0] >= 0xd800u && w[0] <= 0xdbffu && i + 6 < v.n && v.p[i + 1] == '\\' && v.p[i + 2] == 'u') {
						i += 2;
						nw = 2;
					}
				}
				cp = nw == 2 && w[1] >= 0xdc00u && w[1] <= 0xdfffu ? 0x10000u + ((w[0] - 0xd800u) << 10) + (w[1] - 0xdc00u) : w[0];
				if (nw == 2 && !(w[1] >= 0xdc00u && w[1] <= 0xdfffu))
					return false;
				nb = cp < 0x80u ? 1u : cp < 0x800u ? 2u : cp < 0x10000u ? 3u : 4u;
				if (o + nb >= cap)
					return false;
				if (nb == 1u) {
					out[o++] = (char)cp;
				} else if (nb == 2u) {
					out[o++] = (char)(0xc0u | (cp >> 6));
					out[o++] = (char)(0x80u | (cp & 0x3fu));
				} else if (nb == 3u) {
					out[o++] = (char)(0xe0u | (cp >> 12));
					out[o++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
					out[o++] = (char)(0x80u | (cp & 0x3fu));
				} else {
					out[o++] = (char)(0xf0u | (cp >> 18));
					out[o++] = (char)(0x80u | ((cp >> 12) & 0x3fu));
					out[o++] = (char)(0x80u | ((cp >> 6) & 0x3fu));
					out[o++] = (char)(0x80u | (cp & 0x3fu));
				}
				continue;
			}
			default: cp = (u8)e; break;
			}
		}
		if (o + 1 >= cap)
			return false;
		out[o++] = (char)cp;
	}
	out[o] = 0;
	return true;
}

/* an entry's evidence word and its match list: the two members of it that choose a device by the configured identity */
static bool evidence_of(struct pctx *c, struct jv e, struct omcid_persona *p)
{
	struct jv v;
	u32 w;
	if (member(e, "evidence", &v)) {
		if (!word_of(c, v, EV_WORDS, "evidence", &w))
			return false;
		p->evidence = (u8)w;
	}
	return true;
}

static bool match_of(struct pctx *c, struct jv e, struct omcid_persona *p)
{
	struct jv v, x;
	struct jit it;
	if (member(e, "match", &v)) {
		struct omcid_persona_id *ids;
		u32 n;
		if (!jv_is(v, '[') || !(n = jv_count(v)) || n > 32u)
			return fail(c, "match must be a list of 1-32 identities");
		if (!(ids = aalloc(c->A, n * (u32)sizeof *ids)))
			return fail(c, "out of memory");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			static const char *const ok[] = { "vendor_id", "equipment_id_prefix", NULL };
			struct jv y;
			if (!keys_ok(c, x, ok, "match", NULL))
				return false;
			if (!member(x, "vendor_id", &y) || !vstr(c, y, 4, "vendor_id", &ids[p->nids].vendor) ||
			    strlen(ids[p->nids].vendor) != 4)
				return fail(c, "match: a vendor_id of 4 characters");
			if (!member(x, "equipment_id_prefix", &y) || !vstr(c, y, 20, "equipment_id_prefix", &ids[p->nids].equip) ||
			    !ids[p->nids].equip[0])
				return fail(c, "match: an equipment_id_prefix of 1-20 characters");
			for (u32 k = 0; k < p->nids; k++)
				if (str_eq(ids[k].vendor, ids[p->nids].vendor) && str_eq(ids[k].equip, ids[p->nids].equip))
					return fail(c, "match: an identity listed twice");
			p->nids++;
		}
		p->ids = ids;
	}
	return true;
}

static const char *const MODEL_INLINE_KEYS[] = { "mib_text", "mib_rows_text", "rows_in_force", NULL };
static bool oem_link(struct pctx *c, struct jv o, struct omcid_persona *p);
static bool device_of(struct pctx *c, struct jv e, struct jv o, struct omcid_persona *p)
{
	struct jv v, x;
	struct jit it;
	u32 w;
	s64 i64;
	const char *mib = NULL, *pad = NULL;
	p->kind = OMCID_PK_MODEL;
	p->unsupported = OMCID_UNSUP_DEFAULT;
	if (!keys_ok(c, e, ENTRY_KEYS, "the entry", NULL) || !keys_ok(c, o, MODEL_KEYS, "the model", c->ship ? MODEL_INLINE_KEYS : NULL))
		return false;
	if (!fstr(c, e, "label", OMCID_LIB_LABEL_MAX, true, &p->label) || !fstr(c, e, "oem", 200, false, &p->oem))
		return false;
	if (!evidence_of(c, e, p))
		return false;
	/* what the facts were confirmed from — a list of 1-2 distinct words (shown, never a rule) */
	if (member(e, "evidence_from", &v)) {
		if (!jv_is(v, '[') || !jv_count(v) || jv_count(v) > ARRAY_LEN(EVFROM_BITS))
			return fail(c, "evidence_from must be a list of 1-2 of: firmware, recording");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			if (!word_of(c, x, EVFROM_WORDS, "evidence_from", &w))
				return false;
			if (p->evidence_from & EVFROM_BITS[w])
				return fail(c, "evidence_from: \"%s\" listed twice", EVFROM_WORDS[w]);
			p->evidence_from |= (u8)EVFROM_BITS[w];
		}
	}
	if (c->ship) {
		/* a local profile: never automatic, whatever its file says (the owner's pick by name is the consent); made on this
		 * module, so confirmed from nothing */
		p->evidence = OMCID_PEV_PROVISIONAL;
		p->evidence_from = 0;
		p->local = true;
	}
	if (!match_of(c, e, p))
		return false;
	if (member(e, "provisional_in_force", &v)) {
		static const char *const ok[] = { "by", "date", NULL };
		const char *by = NULL;
		if (c->ship)
			return fail(c, "provisional_in_force: a local profile never states it (the owner's own profile consents by being his)");
		if (!jv_is(v, '{') || !keys_ok(c, v, ok, "provisional_in_force", NULL) || !fstr(c, v, "by", 8, true, &by) ||
		    !str_eq(by, "owner") || !fstr(c, v, "date", 10, true, &p->pif_date) || strlen(p->pif_date) != 10u)
			return fail(c, "provisional_in_force is {\"by\": \"owner\", \"date\": \"YYYY-MM-DD\"}");
		if (!omcid_persona_automatic(p))
			return fail(c, "provisional_in_force on a device that is not automatic");
		p->pif = true;
	}
	if (member(e, "fidelity", &v) && !fid_of(c, v, p))
		return false;
	if (!fstr(c, o, "family", 24, false, &p->family_name))
		return false;
	if (p->family_name && (!name_ok(p->family_name) || (c->ship && !src_family(c->ship, p->family_name))))
		return fail(c, "family \"%s\" is not a family of the library", p->family_name);
	if (!leaves_of(c, o, p))
		return false;
	if (!cells_of(c, o, p, false) || !lines_of(c, e, p) || !advice_of(c, e, p))
		return false;
	if (member(o, "unsupported", &v)) {
		if (!pp_word(c, v, PP_UNSUPPORTED, "unsupported", &w))
			return false;
		p->unsupported = UNSUP_OF[w];
		p->unsupported_set = true;   /* the model states it (the row `unsupported`'s in_force.from: model) */
	}
	/* the shape's source: the device's own template (`mib`; a profile document: `mib_text`), a module template by name
	 * (`module_mib`), or neither */
	if (!fstr(c, o, "mib", OMCID_LIB_MIB_FILE_MAX, false, &mib) || !opt_value(c, o, "module_mib", "gpon.onu.mib_file", false, &p->module_mib))
		return false;
	if (c->ship && mib)
		return fail(c, "mib: a profile document carries its template inline (mib_text)");
	if (member(o, "mib_text", &v)) {
		char *t, nm[40];
		bool ok;
		if (!(t = malloc(OMCID_LIB_TMPL_MAX)))
			return fail(c, "out of memory");
		snprintf(nm, sizeof nm, "%s.ini", p->name);
		ok = jv_is(v, '"') && str_rfc(v, t, OMCID_LIB_TMPL_MAX) && t[0] ? template_keep(c, nm, t, (u32)strlen(t), p) :
		     fail(c, "mib_text must be a template's text of at most 32 KiB");
		free(t);
		if (!ok)
			return false;
	} else if (mib && !read_template(c, mib, p)) {
		return false;
	}
	if (!mib_values_of(c, o, p) || !builds_of(c, e, p))
		return false;
	if (p->mib && p->module_mib)
		return fail(c, "mib and module_mib: a device has one template");
	/* its MODES — stated by the entry, or (oem_tables) its OEM table's, merged at the attach; then the modes whose MIB is
	 * not known, and its own template's [mode...] sections, against them (a table device's: at the attach) */
	if (member(o, "modes", &v) && member(o, "oem_tables", &x))
		return fail(c, "modes beside oem_tables: the OEM table states its modes");
	if (!modes_of(c, o, p) || !identify_of(c, o, p) || !mib_unknown_of(c, o, p) ||
	    (!member(o, "oem_tables", &x) && !modes_check(c, p)))
		return false;
	if (!rows_named_of(c, o, p))
		return false;
	if (!opt_value(c, o, "uni_type", "gpon.onu.uni_type", false, &p->uni_type) ||
	    !opt_value(c, o, "veip_layout", "gpon.onu.veip_layout", false, &p->veip_layout) ||
	    !opt_value(c, o, "pon_slot", "gpon.onu.pon_slot", true, &p->pon_slot) ||
	    !opt_value(c, o, "ip_hosts", "gpon.onu.ip_hosts", true, &p->ip_hosts))
		return false;
	if (p->mib && (p->uni_type || p->veip_layout))
		return fail(c, "uni_type / veip_layout choose the module's template: a device with its own (mib) has none");
	if (!row_value(c, o, "ident_pad", &pad))
		return false;
	if (pad)
		p->ident_pad = str_eq(pad, "space") ? 2u : 1u;
	if (member(o, "cp_hw_ver_sync", &v)) {
		u32 cw;
		if (jv_is(v, '{')) {
			struct jit ci;
			struct jv cx, kv;
			char k[16], cw2[24];
			(void)jit_start(v, &ci);
			while (jit_next(&ci, &kv, &cx)) {
				unsigned cl = 0, at = 0, cls, attr, wd;
				int ki, s;
				if (!jv_str(kv, k, sizeof k) || sscanf(k, "%u.%u", &cl, &at) != 2 || (ki = gk_ucell_kind_of(cl, at)) < 0)
					return fail(c, "cp_hw_ver_sync: %s is not a kind of the card identity (5.4, 5.5, 6.3, 6.4, 6.5, 6.9)", k);
				if (!jv_str(cx, cw2, sizeof cw2) || (s = gk_card_src_of(cw2)) < 0)
					return fail(c, "cp_hw_ver_sync %s: one of serial, serial_vendor, ont_version, equipment_id, vendor_id, mac, empty", k);
				(void)gk_ucell_kind((unsigned)ki, &cls, &attr, &wd);
				if (!gk_card_src_fits((unsigned)s, wd))
					return fail(c, "cp_hw_ver_sync %s: %s does not fit its %u bytes", k, cw2, wd);
				if (p->card[ki])
					return fail(c, "cp_hw_ver_sync: %s named twice", k);
				p->card[ki] = (u8)s;
			}
		} else {
			if (!pp_word(c, v, PP_CARD_IDENTITY, "cp_hw_ver_sync", &cw))
				return false;
			omcid_card_preset(cw, p->card);
		}
		p->card_stated = true;
	}
	if (member(o, "iop_mask", &v)) {
		if (!vint(c, v, 0, 4294967295ll, "iop_mask", &i64))
			return false;
		p->iop_mask = (u32)i64;
		p->iop_set = true;
	}
	if (member(o, "router_point", &v)) {
		if (!vint(c, v, 11, 329, "router_point", &i64) || (i64 != 11 && i64 != 329))
			return fail(c, "router_point 11 or 329");
		p->router_cls = (u16)i64;
	}
	/* the SHAPE-BOUND facts need the device's own template (omcid_profile.h R4: they apply only while it is the shape). The
	 * other three a template device shipped with — me_types, sw_images, test_readings — apply under any shape, so a device
	 * without a template of its own may state them: an export of a template device under a template the owner named keeps
	 * them */
	if (!p->mib && (p->router_cls || member(o, "sink_classes", &v)))
		return fail(c, "router_point / sink_classes shape a template device (mib)");
	if (!shape_of(c, o, p))
		return false;
	if (member(o, "sink_classes", &v)) {
		if (!vids(c, v, "sink_classes", false, &p->sink, &p->nsink))
			return false;
		for (u32 k = 0; k < p->nsink; k++)
			if (!omcid_model_find(p->sink[k]))
				return fail(c, "sink class %u is not one of omcid's model classes", (unsigned)p->sink[k]);
	}
	if (member(o, "me_types", &v) && !vids(c, v, "me_types", false, &p->me_types, &p->nme_types))
		return false;
	if (member(o, "policy", &v)) {
		if (!policy_of(c, v, &p->policy))
			return false;
		p->policy_set = true;
		p->fact_ev[OMCID_PF_POLICY] = p->evidence;   /* a model's statement has its entry's evidence */
	}
	return dying_gasp_of(c, o, p) && facts_of(c, o, p) && oem_link(c, o, p);
}

static bool device_held(struct pctx *c, struct jv e, struct jv o, struct omcid_persona *p)
{
	u32 d = mv_depth();
	bool ok;
	mv_hold(e);
	mv_hold(o);
	ok = device_of(c, e, o, p);
	mv_release(d);
	return ok;
}

/* hex text of n bytes -> out */
static bool hex_n(const char *t, u8 *out, u32 n)
{
	if (strlen(t) != 2u * n)
		return false;
	for (u32 i = 0; i < 2u * n; i++) {
		char h = (char)(t[i] | 0x20);
		u8 d = (u8)(h <= '9' ? h - '0' : h - 'a' + 10);
		if (!((h >= '0' && h <= '9') || (h >= 'a' && h <= 'f')))
			return false;
		out[i / 2] = (u8)(i % 2 ? out[i / 2] | d : d << 4);
	}
	return true;
}

#define WHY_TAB_NEWER "this profile needs the %s tables of a newer firmware: update the module first"
WHY_FITS(WHY_TAB_NEWER, 0, OMCID_LIB_LABEL_MAX, FAIL_MAX);   /* (a label, or the table's id: shorter) */
static bool oem_link(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	static const char *const ok[] = { "id", "sha256", "label", NULL };
	struct jv r, v;
	char id[48] = "", sha[72] = "", lab[OMCID_LIB_LABEL_MAX + 1u] = "";
	u8 want[32];
	const struct oem_tab *t = NULL;
	if (!member(o, "oem_tables", &r))
		return true;
	if (!jv_is(r, '{') || !keys_ok(c, r, ok, "oem_tables", NULL) || !member(r, "id", &v) || !jv_str(v, id, sizeof id) ||
	    !id[0] || !member(r, "sha256", &v) || !jv_str(v, sha, sizeof sha) || !hex_n(sha, want, 32))
		return fail(c, "oem_tables is {\"id\", \"sha256\": 64 hex digits[, \"label\"]}");
	if (member(r, "label", &v) && !jv_str(v, lab, sizeof lab))
		return fail(c, "oem_tables label: a text of at most %u characters", (unsigned)OMCID_LIB_LABEL_MAX);
	if (!text_rule(lab))
		return fail(c, "oem_tables label holds a control character");
	for (u32 i = 0; i < c->ntabs && !t; i++)
		if (!memcmp(c->tabs[i].sha, want, 32))
			t = &c->tabs[i];
	if (!t)
		return fail(c, WHY_TAB_NEWER, lab[0] ? lab : id);
	p->oem_id = t->id;
	p->oem_label = t->label;
	memcpy(p->oem_sha, t->sha, 32);
	/* (the merge reads one class's entries one after the other: the entry's own are in class order) */
	for (u32 i = 1; i < p->nclasses; i++)
		if (p->classes[i].cls.class_id < p->classes[i - 1].cls.class_id)
			return fail(c, "classes beside oem_tables are in class order");
	return true;
}

/* the table t merged into p (a copy of a device naming it; its arrays allocated in A): the table's class set unless p
 * states its own, its Get values unless p states some, and the class entries — the table's, an entry p states itself in place
 * of the table's of that class; in class order, one class's entries one after the other (the MIB build's pick reads its
 * neighbours). false = out of memory */
static bool oem_merge(struct arena *A, struct omcid_persona *p, const struct oem_tab *t)
{
	struct omcid_lib_class *m;
	u32 n = 0, k = 0, j = 0;
	if (!p->nknown && !p->nabsent) {
		p->known = t->p.known;
		p->nknown = t->p.nknown;
		p->fact_ev[OMCID_PF_KNOWN] = t->p.fact_ev[OMCID_PF_KNOWN];
		p->oem_known = true;
	}
	if (!p->ngets) {
		p->gets = t->p.gets;
		p->ngets = t->p.ngets;
	}
	if (!(m = aalloc(A, (t->p.nclasses + p->nclasses + 1u) * (u32)sizeof *m)))
		return false;
	while (n < t->p.nclasses || k < p->nclasses) {
		u32 ct = n < t->p.nclasses ? t->p.classes[n].cls.class_id : 0x10000u;
		u32 cp = k < p->nclasses ? p->classes[k].cls.class_id : 0x10000u;
		if (cp <= ct) {
			while (k < p->nclasses && p->classes[k].cls.class_id == cp)
				m[j++] = p->classes[k++];
			while (n < t->p.nclasses && t->p.classes[n].cls.class_id == cp)
				n++;
		} else {
			m[j] = t->p.classes[n++];
			m[j++].lib = true;
		}
	}
	p->classes = m;
	p->nclasses = j;
	p->oem_merged = true;
	return true;
}

/* ---------------------------------------------------------------------------- a family */
/* a FAMILY — a layer document of its own: the model's family, else the one the serial's maker code names */
static const char *const FAM_KEYS[] = { "name", "label", "maker", "software", "maker_codes", "evidence", "answers", "start_offset", "cells",
					"known_classes", "success_classes", "absent_classes", "refusals", "fixed_answers",
					"classes", "policy", "ext_lengths", "modes", "identify", NULL };

static bool family_of(struct pctx *c, struct jv o, struct omcid_persona *p)
{
	struct jv v, x;
	struct jit it;
	u32 n, w;
	p->kind = OMCID_PK_FAMILY;
	p->unsupported = OMCID_UNSUP_DEFAULT;
	p->evidence = OMCID_PEV_PROVISIONAL;   /* a family's statement that names no evidence is provisional (held) */
	for (u32 k = 0; MODEL_KEYS[k]; k++)
		if (!in_list(MODEL_KEYS[k], FAM_KEYS) && member(o, MODEL_KEYS[k], &v))
			return fail(c, "%s: only a model states it, never a family", MODEL_KEYS[k]);
	if (!keys_ok(c, o, FAM_KEYS, "the entry", NULL))
		return false;
	if (!fstr(c, o, "label", OMCID_LIB_LABEL_MAX, true, &p->label) || !fstr(c, o, "maker", 80, true, &p->maker) ||
	    !fstr(c, o, "software", 120, true, &p->software))
		return false;
	if (member(o, "evidence", &v)) {
		if (!word_of(c, v, EV_WORDS, "evidence", &w))
			return false;
		p->evidence = (u8)w;
	}
	/* the serial maker codes that name the family where the model names none: 0-8 (a family only models name has none) */
	if (member(o, "maker_codes", &v)) {
		const char **pre = NULL;
		if (!jv_is(v, '[') || (n = jv_count(v)) > 8u || (n && !(pre = aalloc(c->A, n * (u32)sizeof *pre))))
			return fail(c, "maker_codes: at most 8 serial maker codes");
		(void)jit_start(v, &it);
		while (jit_next(&it, NULL, &x)) {
			if (!vstr(c, x, 4, "maker code", &pre[p->nmaker_codes]) || strlen(pre[p->nmaker_codes]) != 4)
				return fail(c, "maker_codes: 4 characters each");
			p->nmaker_codes++;
		}
		p->maker_codes = pre;
	}
	return cells_of(c, o, p, true) && modes_of(c, o, p) && facts_of(c, o, p);   /* the modes its rows may name, before them */
}

/* ---------------------------------------------------------------------------- the shipped document */
static bool tab_id_ok(const char *s);
/* a model's id — 1-40 of A-Z a-z 0-9 _ (a model document's file name in the source; a local one's: its device's) */
static bool model_id_ok(const char *s) { return tab_id_ok(s); }

struct model_ix { struct jv x; char id[48]; };
static void models_index(struct jv models, struct model_ix *ix, u32 n)
{
	struct jit it;
	struct jv x, v;
	u32 i = 0;
	if (!jit_start(models, &it))
		return;
	while (i < n && jit_next(&it, NULL, &x)) {
		ix[i].x = x;
		if (!jv_is(x, '{') || !member(x, "id", &v) || !jv_str(v, ix[i].id, sizeof ix[i].id))
			ix[i].id[0] = 0;
		i++;
	}
}

/* the model of that id among the n models of ix — the first element whose id it is (each named once: used[] counts), else fails.
 * id is never "" (model_id_ok: 1-40 characters), so an element without an id is never it */
static bool model_find(struct pctx *c, const struct model_ix *ix, u32 n, const char *id, u8 *used, struct jv *out)
{
	for (u32 i = 0; i < n; i++)
		if (str_eq(ix[i].id, id)) {
			if (used[i]++)
				return fail(c, "model %s is named by two devices (a model's statements take its ONE entry's evidence)", id);
			*out = ix[i].x;
			return true;
		}
	return fail(c, "model \"%s\" is not a model of the library", id);
}

/* the entries of one kind into out (room for every element of list): the devices (each with the model it names, of the
 * nm_models models of ix) or the families */
static bool entries_of(struct pctx *c, struct jv list, struct jv models, const struct model_ix *ix, u32 nm_models, bool dev,
		       struct omcid_persona *out, u32 *n)
{
	struct jit it;
	struct jv x, nm, mv, m;
	char name[32], mid[48];
	const char *kind = dev ? "device" : "family";
	u8 *used = NULL;
	u32 d0 = mv_depth();
	*n = 0;
	if (dev && models.n && !jv_is(models, '['))
		return fail(c, "models must be a list");
	if (dev && nm_models && !(used = aalloc(c->A, nm_models)))
		return fail(c, "out of memory");
	if (used)
		memset(used, 0, nm_models);
	if (!list.n) {
		if (nm_models)
			return fail(c, "a model no device names");
		return true;
	}
	if (!jv_is(list, '['))
		return fail(c, "%s must be a list", dev ? "devices" : "families");
	(void)jit_start(list, &it);
	while (jit_next(&it, NULL, &x)) {
		mv_release(d0);
		mv_hold(x);
		if (!jv_is(x, '{') || !member(x, "name", &nm) || !jv_str(nm, name, sizeof name) || !name_ok(name))
			return fail(c, "a %s without a name (a-z, 0-9, _; at most 24)", kind);
		for (u32 k = 0; k < *n; k++)
			if (str_eq(out[k].name, name))
				return fail(c, "two %s named %s", dev ? "devices" : "families", name);
		memset(&out[*n], 0, sizeof out[*n]);
		WHY_FITS("%s %s", sizeof "device", OMCID_LIB_NAME_MAX, sizeof c->where);   /* (kind: "device" or "family") */
		snprintf(c->where, sizeof c->where, "%s %s", kind, name);
		if (!(out[*n].name = lstrn(c, name, (u32)strlen(name))))
			return fail(c, "out of memory");
		if (dev) {
			if (!member(x, "model", &mv) || !jv_str(mv, mid, sizeof mid) || !model_id_ok(mid))
				return fail(c, "a device names its model (1-40 of A-Z, a-z, 0-9, _)");
			if (!model_find(c, ix, nm_models, mid, used, &m))
				return false;
			if (c->later) {
				out[*n].kind = OMCID_PK_MODEL;
				if (!evidence_of(c, x, &out[*n]) || !match_of(c, x, &out[*n]))
					return false;
				c->later->dev[*n].e = x;
				c->later->dev[*n].m = m;
			} else if (!device_held(c, x, m, &out[*n])) {
				return false;
			}
		} else if (!family_of(c, x, &out[*n]) || !identify_of(c, x, &out[*n])) {   /* its rules, beside its modes */
			return false;
		}
		c->where[0] = 0;
		(*n)++;
	}
	for (u32 i = 0; i < nm_models; i++)
		if (!used[i])
			return fail(c, "a model no device names (the models list's entry %u)", (unsigned)i + 1u);
	return true;
}

static bool entries(struct pctx *c, struct jv list, struct jv models, bool dev, struct omcid_persona *out, u32 *n)
{
	u32 nm_models = dev ? jv_count(models) : 0, d = mv_depth();
	struct model_ix *ix = NULL;
	bool ok;
	if (nm_models && jv_is(models, '[')) {   /* (models that are no list: entries_of refuses them before any lookup) */
		if (!(ix = malloc(nm_models * sizeof *ix))) {
			*n = 0;
			return fail(c, "out of memory");
		}
		models_index(models, ix, nm_models);
	}
	ok = entries_of(c, list, models, ix, nm_models, dev, out, n);
	mv_release(d);
	free(ix);
	return ok;
}

static bool cross_checks(struct pctx *c, struct omcid_persona *p, u32 ndev, u32 n)
{
	for (u32 i = 0; i < n; i++) {
		/* gpon.onu.persona's two words are never a device's name (the option would mean two things) */
		if (i < ndev && (str_eq(p[i].name, "auto") || str_eq(p[i].name, "generic")))
			return fail(c, "a device named %s: the name is reserved (gpon.onu.persona %s)", p[i].name, p[i].name);
		/* x_ is the prefix of the owner's local profiles — a shipped name is never shadowed */
		if (!strncmp(p[i].name, "x_", 2))
			return fail(c, "%s: a name starting x_ is a local profile's", p[i].name);
		for (u32 j = ndev; i < ndev && j < n; j++)
			if (str_eq(p[i].name, p[j].name))
				return fail(c, "%s names a device and a family", p[i].name);
		if (i < ndev && p[i].family_name) {
			bool has = false;
			for (u32 j = ndev; j < n; j++)
				has |= str_eq(p[i].family_name, p[j].name);
			if (!has)
				return fail(c, "device %s: family \"%s\" is not a family of the library", p[i].name, p[i].family_name);
		}
	}
	/* the identities two AUTOMATIC devices match must not overlap (the choice would depend on the order) */
	for (u32 i = 0; i < ndev; i++) {
		for (u32 j = i + 1; omcid_persona_automatic(&p[i]) && j < ndev; j++)
			for (u32 a = 0; omcid_persona_automatic(&p[j]) && a < p[i].nids; a++)
				for (u32 b = 0; b < p[j].nids; b++) {
					const struct omcid_persona_id *x = &p[i].ids[a], *y = &p[j].ids[b];
					if (str_eq(x->vendor, y->vendor) && (str_startswith(x->equip, y->equip) ||
									  str_startswith(y->equip, x->equip)))
						return fail(c, "devices %s and %s: %s / %s and %s / %s overlap (the choice would depend "
							    "on the order)", p[i].name, p[j].name, x->vendor, x->equip, y->vendor, y->equip);
				}
	}
	for (u32 i = ndev; i < n; i++)
		for (u32 j = i + 1; j < n; j++)
			for (u32 a = 0; a < p[i].nmaker_codes; a++)
				for (u32 b = 0; b < p[j].nmaker_codes; b++)
					if (str_eq(p[i].maker_codes[a], p[j].maker_codes[b]))
						return fail(c, "families %s and %s both claim the maker code %s", p[i].name, p[j].name,
							    p[i].maker_codes[a]);
	return true;
}

/* an OEM table id — its document's file name: 1-40 of A-Z a-z 0-9 _ */
static bool tab_id_ok(const char *s)
{
	size_t n = strlen(s);
	if (!n || n > OMCID_LIB_ID_MAX)
		return false;
	for (size_t i = 0; i < n; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '_'))
			return false;
	return true;
}

static bool tabs_of(struct pctx *c, struct src *S, struct jv v)
{
	static const char *const ok[] = { "id", "sha256", "label", NULL };
	struct jit it;
	struct jv x, y;
	u32 n = jv_count(v), k = 0;
	if (!jv_is(v, '[') || n > OMCID_LIB_TABLES_MAX)
		return fail(c, "oem_tables must be a list of at most %u tables", (unsigned)OMCID_LIB_TABLES_MAX);
	if (!(S->tabs = aalloc(c->A, (n ? n : 1u) * (u32)sizeof *S->tabs)))
		return fail(c, "out of memory");
	memset(S->tabs, 0, (n ? n : 1u) * sizeof *S->tabs);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct oem_tab *t = &S->tabs[k];
		char id[48] = "", sha[72] = "", lab[OMCID_LIB_LABEL_MAX + 1u] = "";
		/* the table named in the refusal is THIS one — `where` before the id's check (until
		 * then the message named the table before it) */
		if (!jv_is(x, '{') || !member(x, "id", &y) || !jv_str(y, id, sizeof id))
			id[0] = 0;
		WHY_FITS("oem table %s", 0, sizeof id, sizeof c->where);   /* (the id before its check: what its buffer holds) */
		snprintf(c->where, sizeof c->where, "oem table %s", id[0] ? id : "(no id)");
		if (!tab_id_ok(id))
			return fail(c, "its id is not 1-40 of A-Z, a-z, 0-9, _");
		if (!keys_ok(c, x, ok, "the table", NULL))
			return false;
		if (!member(x, "sha256", &y) || !jv_str(y, sha, sizeof sha) || !hex_n(sha, t->sha, 32))
			return fail(c, "sha256: 64 hex digits (the OEM binary's the table was read from)");
		if (member(x, "label", &y) && !jv_str(y, lab, sizeof lab))
			return fail(c, "label: a text of at most %u characters", (unsigned)OMCID_LIB_LABEL_MAX);
		if (!text_rule(lab))
			return fail(c, "label holds a control character");
		for (u32 i = 0; i < k; i++)
			if (str_eq(S->tabs[i].id, id) || !memcmp(S->tabs[i].sha, t->sha, 32))
				return fail(c, "the id or the OEM binary twice");
		if (!(t->id = lstrn(c, id, (u32)strlen(id))) || !(t->label = lstrn(c, lab[0] ? lab : id, (u32)strlen(lab[0] ? lab : id))))
			return fail(c, "out of memory");
		k++;
	}
	c->where[0] = 0;
	S->ntabs = k;
	c->tabs = S->tabs;
	c->ntabs = k;
	return true;
}

/* ONE OEM table document (oem_tables/<sha256>.json: {id, sha256, known_classes, classes} — its index entry's id and
 * OEM binary) -> t->p: library data of evidence model, its classes read as a template device's (no template: a device
 * without its own registers none) */
static bool tab_body(struct pctx *c, struct oem_tab *t, const char *text, u32 len)
{
	static const char *const ok[] = { "id", "sha256", "modes", "identify", "known_classes", "classes", NULL };
	struct jv x, y;
	char id[48] = "", sha[72] = "";
	u8 got[32];
	bool parsed;
	WHY_FITS("oem table %s", 0, OMCID_LIB_ID_MAX, sizeof c->where);
	snprintf(c->where, sizeof c->where, "oem table %s", t->id);
	if (!jv_strict(text, len, 32, true, &x) || !jv_is(x, '{'))
		return fail(c, "not one JSON object");
	if (!keys_ok(c, x, ok, "the table", NULL))
		return false;
	if (!member(x, "id", &y) || !jv_str(y, id, sizeof id) || !str_eq(id, t->id) || !member(x, "sha256", &y) ||
	    !jv_str(y, sha, sizeof sha) || !hex_n(sha, got, 32) || memcmp(got, t->sha, 32))
		return fail(c, "the document is not the one the library's index names (its id and OEM binary)");
	t->p.kind = OMCID_PK_MODEL;
	t->p.evidence = OMCID_PEV_MODEL;
	t->p.name = t->id;
	t->p.mib = "";
	/* the OEM firmware's own modes (its front end's), before the class entries that name them */
	if (!modes_of(c, x, &t->p) || !identify_of(c, x, &t->p) || !ids_fact(c, x, "known_classes", OMCID_PF_KNOWN, &t->p))
		return false;
	c->table = true;
	parsed = classes_of(c, x, &t->p, OMCID_LIB_TABLE_CLASSES_MAX);
	c->table = false;
	if (!parsed)
		return false;
	if (t->p.nknown && t->p.fact_ev[OMCID_PF_KNOWN] == OMCID_PEV_PROVISIONAL)
		return fail(c, "an OEM table's facts are of evidence model");
	for (u32 i = 0; i < t->p.nclasses; i++)
		if (t->p.classes[i].evidence == OMCID_PEV_PROVISIONAL)
			return fail(c, "an OEM table's facts are of evidence model");
	return true;
}

/* the shipped text -> S's entries, or c->err */
static bool ship_parse(struct pctx *c, struct src *S, const char *text, u32 len)
{
	static const char *const TOP[] = { "format", "devices", "models", "families", "oem_tables", "fidelity_asks", NULL };
	struct jv sd, sdev = { NULL, 0 }, smod = { NULL, 0 }, sstk = { NULL, 0 }, v;
	struct omcid_persona *p;
	u32 nd = 0, ns = 0, wd, ws;
	s64 fmt;
	if (!jv_strict(text, len, 32, true, &sd) || !jv_is(sd, '{'))
		return fail(c, "the library is not one JSON object");
	mv_hold(sd);
	if (member(sd, "format", &v) && jv_s64(v, &fmt) && fmt >= 1 && fmt < PROFILE_FORMAT)
		return fail(c, "the library was %s", PROFILE_FORMAT_EARLIER);
	if (!member(sd, "format", &v) || !jv_s64(v, &fmt) || fmt != PROFILE_FORMAT)
		return fail(c, "the library is not format 4");
	if (!keys_ok(c, sd, TOP, "the library", NULL))
		return false;
	if (member(sd, "oem_tables", &v) && !tabs_of(c, S, v))   /* before the devices that name them */
		return false;
	if (member(sd, "fidelity_asks", &v) && !fid_asks_of(c, v))
		return false;
	S->fasks = c->fasks;
	S->nfasks = c->nfasks;
	(void)member(sd, "devices", &sdev);
	(void)member(sd, "models", &smod);
	(void)member(sd, "families", &sstk);
	wd = jv_count(sdev);
	ws = jv_count(sstk);
	/* (the local profiles are devices too: the library's bound holds with every one of them loaded) */
	if (wd > OMCID_LIB_DEV_MAX - OMCID_LIB_LOCAL_MAX)
		return fail(c, "more than %u devices", (unsigned)(OMCID_LIB_DEV_MAX - OMCID_LIB_LOCAL_MAX));
	if (ws > OMCID_LIB_STK_MAX)
		return fail(c, "more than %u families", (unsigned)OMCID_LIB_STK_MAX);
	if (!(p = aalloc(c->A, (wd + ws ? wd + ws : 1u) * (u32)sizeof *p)))
		return fail(c, "out of memory");
	/* (the families first: a model's family is checked against them — cross_checks) */
	if (!entries(c, sdev, smod, true, p, &nd) || !entries(c, sstk, smod, false, p + nd, &ns))
		return false;
	if (!cross_checks(c, p, nd, nd + ns))
		return false;
	S->p = p;
	S->ndev = nd;
	S->n = nd + ns;
	return true;
}

static bool ship_parse_held(struct pctx *c, struct src *S, const char *text, u32 len)
{
	u32 d = mv_depth();
	bool ok = ship_parse(c, S, text, len);
	mv_release(d);
	return ok;
}

/* the shipped library's text parsed: a text that did not load carries the reason (ok false). NULL = out of memory. later (it
 * names this text; NULL = read whole): the index alone is read, and a text that loads keeps later */
static struct src *ship_new(const char *text, u32 len, const char *tmpl_dir, omcid_lib_read_fn rd, void *user, struct later *later)
{
	struct pctx c;
	struct src *S = calloc(1, sizeof *S);
	if (!S)
		return NULL;
	memset(&c, 0, sizeof c);
	c.A = &S->A;
	c.tmpl_dir = tmpl_dir;
	c.rd = rd;
	c.user = user;
	c.later = later;
	if (!text || !len) {
		snprintf(S->error, sizeof S->error, "no library file");
	} else if (ship_parse_held(&c, S, text, len)) {
		S->ok = true;
		S->later = later;
	} else {
		snprintf(S->error, sizeof S->error, "%s", c.err[0] ? c.err : "the library does not load");
		arena_free(&S->A);
		S->p = NULL;
		S->n = S->ndev = 0;
	}
	return S;
}

/* ---------------------------------------------------------------------------- a profile document (a local profile) */
/* the members of an export document beside its device: typed here, read by the importer */
static bool export_members(struct pctx *c, struct jv doc)
{
	struct jv v;
	char t[40];
	if (!member(doc, "kind", &v) || !jv_str(v, t, sizeof t) || !str_eq(t, "export"))
		return fail(c, "kind must be \"export\"");
	if (member(doc, "made_with", &v) && (!jv_is(v, '"') || !jv_str(v, t, sizeof t)))
		return fail(c, "made_with must be a text of at most 39 characters");
	if (member(doc, "based_on", &v) && !jv_is(v, '{'))
		return fail(c, "based_on must be an object");
	if (member(doc, "changes", &v) && !jv_is(v, '['))
		return fail(c, "changes must be a list");
	if (member(doc, "line", &v) && !jv_is(v, '{') && !jv_is_null(v))
		return fail(c, "line must be an object");
	if (member(doc, "verdict", &v) && !jv_is(v, '{') && !jv_is_null(v))
		return fail(c, "verdict must be an object");
	return true;
}

/* ONE profile document -> a parsed text holding its device, checked against ship's entries. file (may be NULL) = the name
 * it has in the local directory: the device's name + ".json". export_ok: an export document is taken too. The result is
 * never NULL but on an allocation failure; ok false = why in its error; name (28 bytes) = the device's name as far as read */
static struct src *local_new(const struct src *ship, const char *file, const char *text, u32 len, bool export_ok, char *name)
{
	static const char *const TOP[] = { "format", "device", "model", "based_on", NULL };
	static const char *const XTOP[] = { "format", "device", "model", "kind", "made_with", "based_on", "changes", "line",
					    "verdict", NULL };
	struct pctx c;
	struct src *S = calloc(1, sizeof *S);
	struct jv doc, dev, mod, v, nm;
	struct omcid_persona *p;
	char n[32] = "", want[40];
	s64 fmt;
	bool xdoc, ok = false;
	name[0] = 0;
	if (!S)
		return NULL;
	memset(&c, 0, sizeof c);
	c.A = &S->A;
	c.ship = ship;
	c.tabs = ship ? ship->tabs : NULL;   /* a profile names the shipped library's OEM tables */
	c.ntabs = ship ? ship->ntabs : 0;
	S->ship = ship;
	if (!jv_strict(text, len, 32, true, &doc) || !jv_is(doc, '{')) {
		(void)fail(&c, "not one JSON object");
		goto out;
	}
	if (member(doc, "format", &v) && jv_s64(v, &fmt) && fmt >= 1 && fmt < PROFILE_FORMAT) {
		(void)fail(&c, "%s", PROFILE_FORMAT_EARLIER);
		goto out;
	}
	if (!member(doc, "format", &v) || !jv_s64(v, &fmt) || fmt != PROFILE_FORMAT) {
		(void)fail(&c, "not format 4");
		goto out;
	}
	xdoc = export_ok && member(doc, "kind", &v);
	if (!keys_ok(&c, doc, xdoc ? XTOP : TOP, "the profile", NULL))
		goto out;
	if (xdoc && !export_members(&c, doc))
		goto out;
	if (!member(doc, "device", &dev) || !jv_is(dev, '{')) {
		(void)fail(&c, "\"device\" is missing (a profile holds one device)");
		goto out;
	}
	if (!member(doc, "model", &mod) || !jv_is(mod, '{')) {
		(void)fail(&c, "\"model\" is missing (a profile holds its device's model)");
		goto out;
	}
	if (!member(dev, "name", &nm) || !jv_str(nm, n, sizeof n) || !name_ok(n) || strncmp(n, "x_", 2) || !n[2]) {
		(void)fail(&c, "the device's name must start x_ (a-z, 0-9, _; at most 24)");
		goto out;
	}
	snprintf(name, 28, "%s", n);
	{
		/* one device, one model: the entry names it, the model is that id (the device's own name) */
		char mid[48] = "", eid[48] = "";
		if (!member(dev, "model", &v) || !jv_str(v, eid, sizeof eid) || !member(mod, "id", &v) || !jv_str(v, mid, sizeof mid) ||
		    !str_eq(eid, n) || !str_eq(mid, n)) {
			(void)fail(&c, "the device names its model, the model's id is the device's name (%s)", n);
			goto out;
		}
	}
	snprintf(want, sizeof want, "%s.json", n);
	if (file && !str_eq(file, want)) {
		(void)fail(&c, "the device is named %s: its file must be %s", n, want);
		goto out;
	}
	if (!(p = aalloc(&S->A, (u32)sizeof *p))) {
		(void)fail(&c, "out of memory");
		goto out;
	}
	memset(p, 0, sizeof *p);
	WHY_FITS("device %s", 0, OMCID_LIB_NAME_MAX, sizeof c.where);
	snprintf(c.where, sizeof c.where, "device %s", n);
	if (!(p->name = lstrn(&c, n, (u32)strlen(n)))) {
		(void)fail(&c, "out of memory");
		goto out;
	}
	if (!device_held(&c, dev, mod, p))
		goto out;
	if (member(doc, "based_on", &v)) {
		struct jv bn;
		char bt[32] = "";
		if (!jv_is(v, '{'))
			(void)fail(&c, "based_on must be an object");
		else if (member(v, "name", &bn) && jv_str(bn, bt, sizeof bt) && name_ok(bt) && !(p->based_on = lstrn(&c, bt, (u32)strlen(bt))))
			(void)fail(&c, "out of memory");
		if (c.err[0])
			goto out;
	}
	S->p = p;
	S->n = S->ndev = 1;
	ok = true;
out:
	S->ok = ok;
	if (!ok) {
		snprintf(S->error, sizeof S->error, "%s", c.err[0] ? c.err : "the profile does not load");
		arena_free(&S->A);
		S->p = NULL;
		S->n = S->ndev = 0;
	}
	return S;
}

/* ------------------------------------------------------------------------------------------------ the cache */
static struct src *g_srcs;                 /* every parsed text a cached library holds */
static struct lib_full *g_views;           /* every library omcid_library_refresh gave and the sweep has not freed */
static const struct omcid_library *g_cur;
static struct omcid_library g_empty;       /* before any load: nothing (the default policy) */

const struct omcid_library *omcid_library_current(void) { return g_cur ? g_cur : &g_empty; }

static struct src *src_find(const u8 key[SHA256_LEN], const struct src *ship)
{
	for (struct src *S = g_srcs; S; S = S->next)
		if (S->ship == ship && !memcmp(S->key, key, SHA256_LEN))
			return S;
	return NULL;
}

static void src_cache(struct src *S)
{
	if (S->cached)
		return;
	S->cached = true;
	S->next = g_srcs;
	g_srcs = S;
}

/* the local profiles of one library being put together */
struct lset {
	struct src *loc[OMCID_LIB_LOCAL_MAX];
	u32 nloc;
	struct omcid_lib_local shown[OMCID_LIB_LOCAL_SHOWN];
	u32 nshown, more;
};

static struct omcid_lib_local *lset_row(struct lset *L, const char *file)
{
	struct omcid_lib_local *r;
	if (L->nshown >= OMCID_LIB_LOCAL_SHOWN) {
		L->more++;
		return NULL;
	}
	r = &L->shown[L->nshown++];
	memset(r, 0, sizeof *r);
	snprintf(r->file, sizeof r->file, "%s", file);   /* (a name local_file_ok took, or "": whole — asserted below) */
	return r;
}

static void lset_refuse(struct lset *L, const char *file, const char *why)
{
	struct omcid_lib_local *r = lset_row(L, file);
	if (r)
		snprintf(r->error, sizeof r->error, "%s", why);
}

/* x_<name>.json, <name> of a-z 0-9 _ (the whole device name at most 24) — the only name a row of local[] holds */
_Static_assert(OMCID_LIB_NAME_MAX + sizeof ".json" - 1u < sizeof ((struct omcid_lib_local *)0)->file,
	       "a local document's name fits local[].file whole");
static bool local_file_ok(const char *f)
{
	char n[32];
	size_t l = strlen(f);
	if (l < 8 || l > 24 + 5 || strcmp(f + l - 5, ".json") || strncmp(f, "x_", 2))
		return false;
	memcpy(n, f, l - 5);
	n[l - 5] = 0;
	return name_ok(n);
}

static int cmp_name(const void *a, const void *b) { return strcmp(*(const char *const *)a, *(const char *const *)b); }

static void sha_of(const char *text, size_t n, u8 out[SHA256_LEN]);
static void locals_load(struct lset *L, const struct src *ship, const char *dir, omcid_lib_read_fn rd, omcid_lib_list_fn ls,
			void *user)
{
	static char names[4096];
	const char *list[64];
	u32 nlist = 0, tried = 0;
	char *text = NULL;
	long nn;
	memset(L, 0, sizeof *L);
	if (!ship || !ship->ok || !dir || !ls || !rd)
		return;
	nn = ls(user, dir, names, sizeof names);
	if (nn == -ENOENT || nn == 0)
		return;
	if (nn < 0 || nn > (long)sizeof names || names[nn - 1]) {
		lset_refuse(L, "", nn == -EFBIG ? "the local profiles' directory holds too many files to list" :
			    "the local profiles' directory cannot be read");
		return;
	}
	for (const char *s = names; s < names + nn; s += strlen(s) + 1u) {
		size_t l = strlen(s);
		if (l < 5 || strcmp(s + l - 5, ".json"))
			continue;
		if (nlist < ARRAY_LEN(list))
			list[nlist++] = s;
		else
			L->more++;
	}
	qsort(list, nlist, sizeof list[0], cmp_name);
	/* the profiles the library reads: the first OMCID_LIB_LOCAL_MAX files with a profile's name, each with its row */
	for (u32 i = 0; i < nlist && tried < OMCID_LIB_LOCAL_MAX; i++) {
		const char *f = list[i];
		char path[OMCID_LIB_PATH_MAX + OMCID_LIB_NAME_MAX + sizeof ".json"], name[28];   /* (the directory, a profile's file:
										     * local_file_ok's x_<name>.json) */
		struct sha256 h;
		u8 key[SHA256_LEN];
		struct src *S;
		struct omcid_lib_local *r;
		long n;
		if (!local_file_ok(f))
			continue;
		tried++;
		list[i] = NULL;   /* (read: the second pass names the others) */
		r = lset_row(L, f);   /* (never NULL: at most OMCID_LIB_LOCAL_MAX rows are taken here) */
		snprintf(path, sizeof path, "%s%s", dir, f);
		if (!text && !(text = malloc(OMCID_LIB_LOCAL_TEXT_MAX + 1u))) {
			snprintf(r->error, sizeof r->error, "out of memory");
			continue;
		}
		n = rd(user, path, text, OMCID_LIB_LOCAL_TEXT_MAX + 1u);
		if (n <= 0) {
			WHY_FITS("larger than %u KiB", 0, 10u, sizeof r->error);
			if (n == -EFBIG)
				snprintf(r->error, sizeof r->error, "larger than %u KiB", OMCID_LIB_LOCAL_TEXT_MAX / 1024u);
			else
				snprintf(r->error, sizeof r->error, "%s", n == 0 ? "empty" : "cannot be read");
			continue;
		}
		sha256_init(&h);
		sha256_update(&h, "L", 1);
		sha256_update(&h, f, strlen(f) + 1u);
		sha256_update(&h, text, (size_t)n);
		sha256_final(&h, key);
		S = src_find(key, ship);
		if (!S) {
			if (!(S = local_new(ship, f, text, (u32)n, false, name))) {
				snprintf(r->error, sizeof r->error, "out of memory");
				continue;
			}
			if (!S->ok) {
				snprintf(r->error, sizeof r->error, "%s", S->error);
				src_free(S);
				continue;
			}
			memcpy(S->key, key, sizeof key);
			snprintf(S->path, sizeof S->path, "%s%s", dir, f);   /* (whole: path's bound) */
			sha_of(text, (size_t)n, S->text_sha);
		}
		snprintf(r->name, sizeof r->name, "%s", S->p[0].name);
		r->loaded = true;
		L->loc[L->nloc++] = S;
	}
	for (u32 i = 0; i < nlist; i++)
		if (list[i] && local_file_ok(list[i]))
			lset_refuse(L, list[i], "more local profiles than the library takes (4): not read");
		else if (list[i])
			L->more++;
	free(text);
}

/* the fresh (not cached) texts of L, freed (the library was not made) */
static void lset_drop(struct lset *L)
{
	for (u32 i = 0; i < L->nloc; i++)
		if (!L->loc[i]->cached)
			src_free(L->loc[i]);
	L->nloc = 0;
}

/* a library of the shipped text and L's local profiles. NULL = out of memory (nothing of L or ship is freed) */
static struct lib_full *view_new(struct src *ship, const struct lset *L)
{
	struct lib_full *V = calloc(1, sizeof *V);
	if (!V)
		return NULL;
	V->ship = ship;
	V->pub.loaded = ship->ok;
	snprintf(V->pub.error, sizeof V->pub.error, "%s", ship->error);
	V->pub.p = ship->p;
	V->pub.n = ship->n;
	V->pub.ndev = ship->ndev;
	V->pub.fasks = ship->fasks;
	V->pub.nfasks = ship->nfasks;
	if (L->nloc) {
		struct omcid_persona *a = malloc((ship->n + L->nloc) * sizeof *a);
		if (!a) {
			free(V);
			return NULL;
		}
		memcpy(a, ship->p, ship->ndev * sizeof *a);
		for (u32 i = 0; i < L->nloc; i++)
			a[ship->ndev + i] = L->loc[i]->p[0];
		memcpy(a + ship->ndev + L->nloc, ship->p + ship->ndev, (ship->n - ship->ndev) * sizeof *a);
		V->arr = V->pub.p = a;
		V->pub.ndev = ship->ndev + L->nloc;
		V->pub.n = ship->n + L->nloc;
	}
	for (u32 i = 0; i < L->nloc; i++)
		V->loc[i] = L->loc[i];
	V->nloc = L->nloc;
	memcpy(V->pub.local, L->shown, sizeof V->pub.local);
	V->pub.nlocal = L->nshown;
	V->pub.local_more = L->more;
	return V;
}

static void view_free(struct lib_full *V)
{
	free(V->arr);
	free(V);
}

/* the content key of a library: its shipped text's and what each local file gave */
static void view_key(const struct src *ship, const struct lset *L, u8 key[SHA256_LEN])
{
	struct sha256 h;
	u32 li = 0;
	sha256_init(&h);
	sha256_update(&h, "V", 1);
	sha256_update(&h, ship->key, SHA256_LEN);
	for (u32 i = 0; i < L->nshown; i++) {
		const struct omcid_lib_local *r = &L->shown[i];
		sha256_update(&h, r->file, strlen(r->file) + 1u);
		sha256_update(&h, r->loaded ? "1" : "0", 1);
		if (r->loaded)
			sha256_update(&h, L->loc[li++]->key, SHA256_LEN);
		else
			sha256_update(&h, r->error, strlen(r->error) + 1u);
	}
	sha256_update(&h, &L->more, sizeof L->more);
	sha256_final(&h, key);
}

/* where V's OEM table documents are read from — the shipped file's directory + oem_tables/, through its reader */
/* a path the loader takes is at most OMCID_LIB_PATH_MAX bytes (NULL = none: 0) */
static bool path_long(const char *s) { return s && strlen(s) > OMCID_LIB_PATH_MAX; }

static void view_tables_at(struct lib_full *V, const char *shipped_path, omcid_lib_read_fn rd, void *user)
{
	const char *sl = shipped_path && !path_long(shipped_path) ? strrchr(shipped_path, '/') : NULL;   /* (a longer one loads
													   * nothing: no directory) */
	V->rd = rd;
	V->user = user;
	snprintf(V->tdir, sizeof V->tdir, "%.*soem_tables/", sl ? (int)(sl - shipped_path + 1) : 0, sl ? shipped_path : "");
	snprintf(V->rdir, sizeof V->rdir, "%.*smib_rows/", sl ? (int)(sl - shipped_path + 1) : 0, sl ? shipped_path : "");
}

static void att_sweep(const struct omcid_persona *const *bases, u32 nb);

/* the library whose reading was left unfinished does not load after all: it holds no device from here on (as one refused at once) */
static void ship_refuse(struct src *S, const char *why)
{
	S->ok = false;
	snprintf(S->error, sizeof S->error, "%s", why[0] ? why : "the library does not load");
	later_free(S);
	for (struct lib_full *V = g_views; V; V = V->next)
		if (V->ship == S) {
			V->pub.loaded = false;
			V->pub.n = V->pub.ndev = 0;
			snprintf(V->pub.error, sizeof V->pub.error, "%s", S->error);
		}
}

/* the device i of S read whole, in place (and in every library that holds a copy of its entry); false = the library was refused */
static bool entry_read(struct src *S, u32 i)
{
	struct later *t = S->later;
	struct omcid_persona p;
	struct pctx c;
	if (!t || i >= S->ndev || t->dev[i].done)
		return true;
	memset(&c, 0, sizeof c);
	c.A = &S->A;
	c.tabs = S->tabs;
	c.ntabs = S->ntabs;
	c.fasks = S->fasks;
	c.nfasks = S->nfasks;
	c.tmpl_dir = t->tmpl_dir;
	c.rd = t->rd;
	c.user = t->user;
	memset(&p, 0, sizeof p);
	p.name = S->p[i].name;
	WHY_FITS("device %s", 0, OMCID_LIB_NAME_MAX, sizeof c.where);
	snprintf(c.where, sizeof c.where, "device %s", p.name);
	if (!device_held(&c, t->dev[i].e, t->dev[i].m, &p)) {
		ship_refuse(S, c.err);
		return false;
	}
	t->dev[i].done = true;
	S->p[i] = p;
	for (struct lib_full *V = g_views; V; V = V->next)
		if (V->ship == S && V->arr)
			V->arr[i] = p;
	return true;
}

static bool entry_of(const struct omcid_persona *d, struct lib_full **pv, struct src **ps, u32 *pi);
const struct omcid_persona *omcid_library_entry(const struct omcid_persona *d)
{
	struct lib_full *V;
	struct src *S;
	u32 i;
	return d && entry_of(d, &V, &S, &i) && !entry_read(S, i) ? NULL : d;
}

#define WHY_LIB_READ "%s: %s"
#define WHY_LIB_LONG "a path of the library is longer than %u bytes"
static char g_planned[OMCID_BUILD_MAX + 1u];
static void planned_read(omcid_lib_read_fn rd, void *user)
{
	char buf[1024];
	struct omcid_swdl_pretend pr;
	long n = rd ? rd(user, OMCID_SWDL_STATE_PATH, buf, sizeof buf - 1u) : -ENOENT;
	u32 k = 0;
	g_planned[0] = 0;
	if (n <= 0 || omcid_swdl_pretend_parse(buf, (u32)n, &pr) != 0 || !pr.valid || pr.active > 1u || !(pr.over & (1u << pr.active)))
		return;
	for (; k < OMCID_BUILD_MAX && k < sizeof pr.ver[0] && pr.ver[pr.active][k]; k++)
		g_planned[k] = (char)pr.ver[pr.active][k];
	while (k && g_planned[k - 1] == ' ')
		k--;
	g_planned[k] = 0;
}

const char *omcid_library_planned(void)
{
	return g_planned;
}

bool omcid_library_unread(void)
{
	const struct src *S = g_srcs;
	while (S && !S->later)
		S = S->next;
	return S != NULL;
}

/* the library V's content key, once its shipped text's is known */
static void view_key_late(struct lib_full *V)
{
	struct lset L;
	memset(&L, 0, sizeof L);
	memcpy(L.loc, V->loc, sizeof L.loc);
	L.nloc = V->nloc;
	memcpy(L.shown, V->pub.local, sizeof L.shown);
	L.nshown = V->pub.nlocal;
	L.more = V->pub.local_more;
	view_key(V->ship, &L, V->pub.key);
}

/* A STEP of what a start left: one device, or 16 KiB of the text's content key; the last one checks the devices against each
 * other. One text at most is unread: the first one loaded */
bool omcid_library_step(void)
{
	struct src *S = g_srcs;
	struct later *t;
	struct pctx c;
	while (S && !S->later)
		S = S->next;
	if (!S)
		return false;
	t = S->later;
	while (t->next < S->ndev && t->dev[t->next].done)
		t->next++;
	if (t->next < S->ndev)
		return entry_read(S, t->next);
	if (t->hashed < t->len) {
		u32 n = MIN(t->len - t->hashed, 16384u);
		sha256_update(&t->h, t->text + t->hashed, n);
		t->hashed += n;
		return true;
	}
	memset(&c, 0, sizeof c);
	if (!cross_checks(&c, S->p, S->ndev, S->n)) {
		ship_refuse(S, c.err);
		return false;
	}
	sha256_final(&t->h, S->key);
	later_free(S);
	for (struct lib_full *V = g_views; V; V = V->next)
		if (V->ship == S)
			view_key_late(V);
	return false;
}

static const struct omcid_library *refresh(const char *shipped_path, const char *tmpl_dir, const char *local_dir,
					   omcid_lib_read_fn rd, omcid_lib_list_fn ls, void *user, bool index)
{
	char *sbuf;
	struct later *later = NULL;
	while (omcid_library_step())   /* (the content keys compared below are whole texts') */
		;
	sbuf = malloc(OMCID_LIB_TEXT_MAX);
	if (!sbuf)
		return omcid_library_current();
	bool too_long = path_long(shipped_path) || path_long(tmpl_dir) || path_long(local_dir);
	long sn = too_long ? -ENAMETOOLONG : rd ? rd(user, shipped_path, sbuf, OMCID_LIB_TEXT_MAX) : -ENOENT;
	struct sha256 h;
	u8 key[SHA256_LEN];
	struct src *ship;
	struct lset L;
	struct lib_full *V;
	/* the shipped text: parsed once per content (a file that cannot be read is a content too: its reason) */
	sha256_init(&h);
	sha256_update(&h, "S", 1);
	/* the index alone: the devices and the key (a hash of the whole text) come in omcid_library_step */
	if (index && sn > 0 && (later = calloc(1, sizeof *later)) != NULL) {
		later->text = sbuf;
		later->len = (u32)sn;
		later->h = h;
		later->tmpl_dir = tmpl_dir;
		later->rd = rd;
		later->user = user;
		memset(key, 0, sizeof key);
		ship = ship_new(sbuf, (u32)sn, tmpl_dir, rd, user, later);
		if (ship && ship->later) {
			sbuf = NULL;   /* (the text is the library's now) */
			goto shipped;
		}
		src_free(ship);        /* (it does not load: read below as any text, for its reason) */
		free(later);
	}
	if (sn > 0)
		sha256_update(&h, sbuf, (size_t)sn);
	else
		sha256_update(&h, sn == -ENOENT ? "a" : sn == -EFBIG ? "b" : sn == 0 ? "e" : sn == -ENAMETOOLONG ? "n" : "x", 1);
	sha256_final(&h, key);
	if (!(ship = src_find(key, NULL))) {
		if (!(ship = ship_new(sn > 0 ? sbuf : NULL, sn > 0 ? (u32)sn : 0u, tmpl_dir, rd, user, NULL))) {
			free(sbuf);
			return omcid_library_current();
		}
		WHY_FITS(WHY_LIB_LONG, 0, 10u, sizeof ship->error);   /* (a u32 in digits) */
		WHY_FITS(WHY_LIB_READ, sizeof "larger than the loader reads", OMCID_LIB_PATH_MAX, sizeof ship->error);
		if (sn == -ENAMETOOLONG)
			snprintf(ship->error, sizeof ship->error, WHY_LIB_LONG, (unsigned)OMCID_LIB_PATH_MAX);
		else if (sn <= 0)
			snprintf(ship->error, sizeof ship->error, WHY_LIB_READ, shipped_path, sn == -ENOENT ? "absent" : sn == -EFBIG ?
				 "larger than the loader reads" : sn == 0 ? "empty" : "cannot be read");
		memcpy(ship->key, key, sizeof key);
	}
shipped:
	free(sbuf);
	planned_read(rd, user);
	/* the local profiles (each read into a buffer of its own: locals_load) */
	locals_load(&L, ship, local_dir, rd, ls, user);
	view_key(ship, &L, key);
	for (V = g_views; V; V = V->next)
		if (!memcmp(V->pub.key, key, sizeof key)) {
			lset_drop(&L);
			if (!ship->cached)
				src_free(ship);
			view_tables_at(V, shipped_path, rd, user);
			return g_cur = &V->pub;
		}
	if (!(V = view_new(ship, &L))) {
		lset_drop(&L);
		if (!ship->cached)
			src_free(ship);
		return omcid_library_current();
	}
	view_tables_at(V, shipped_path, rd, user);
	memcpy(V->pub.key, key, sizeof key);
	src_cache(ship);
	for (u32 i = 0; i < V->nloc; i++)
		src_cache(V->loc[i]);
	V->next = g_views;
	g_views = V;
	return g_cur = &V->pub;
}

const struct omcid_library *omcid_library_refresh(const char *shipped_path, const char *tmpl_dir, const char *local_dir,
						  omcid_lib_read_fn rd, omcid_lib_list_fn ls, void *user)
{
	return refresh(shipped_path, tmpl_dir, local_dir, rd, ls, user, false);
}

const struct omcid_library *omcid_library_start(const char *shipped_path, const char *tmpl_dir, const char *local_dir,
						omcid_lib_read_fn rd, omcid_lib_list_fn ls, void *user)
{
	return refresh(shipped_path, tmpl_dir, local_dir, rd, ls, user, true);
}

void omcid_library_keep(const struct omcid_library *const *live, u32 n, const struct omcid_persona *const *bases, u32 nb)
{
	struct lib_full **pv = &g_views;
	struct src **ps = &g_srcs;
	for (struct src *S = g_srcs; S; S = S->next)
		S->mark = S->pins > 0;
	for (struct lib_full *V = g_views; V; V = V->next) {
		V->mark = &V->pub == g_cur || V->pins > 0;
		for (u32 i = 0; i < n && !V->mark; i++)
			V->mark = live[i] == &V->pub;
		if (!V->mark)
			continue;
		V->ship->mark = true;
		for (u32 i = 0; i < V->nloc; i++)
			V->loc[i]->mark = true;
	}
	while (*pv) {
		struct lib_full *V = *pv;
		if (V->mark) {
			pv = &V->next;
			continue;
		}
		*pv = V->next;
		view_free(V);
	}
	att_sweep(bases, nb);   /* the merged copies (they mark the parsed text each was made from) */
	while (*ps) {
		struct src *S = *ps;
		if (S->mark) {
			ps = &S->next;
			continue;
		}
		*ps = S->next;
		src_free(S);
	}
}

u32 omcid_library_cached(u32 *texts)
{
	u32 nv = 0, ns = 0;
	for (const struct lib_full *V = g_views; V; V = V->next)
		nv++;
	for (const struct src *S = g_srcs; S; S = S->next)
		ns++;
	if (texts)
		*texts = ns;
	return nv;
}

struct tab_doc;
static struct tab_doc *tdoc_get(const struct lib_full *V, const struct omcid_persona *d, char *why, size_t cap);
static bool doc_rows_check(const struct lib_full *V, const struct omcid_persona *d, const char *text, u32 len, char *why, size_t cap);

bool omcid_library_check_profile(const struct omcid_library *lib, const char *file, const char *text, u32 len,
				 struct omcid_lib_local *res)
{
	const struct lib_full *V = (const struct lib_full *)(const void *)lib;
	struct omcid_lib_local r;
	struct src *S;
	bool ok = false;
	memset(&r, 0, sizeof r);
	if (file && local_file_ok(file))
		snprintf(r.file, sizeof r.file, "%s", file);   /* (whole: local_file_ok's bound, asserted above) */
	if (file && !local_file_ok(file)) {
		snprintf(r.error, sizeof r.error, "not a local profile's file name (x_<name>.json: a-z, 0-9, _)");
	} else if (!lib || lib == &g_empty || !lib->loaded) {
		snprintf(r.error, sizeof r.error, "the device profiles are not loaded: a profile is checked against them");
	} else if (!text || !len) {
		snprintf(r.error, sizeof r.error, "empty");
	} else if (len > OMCID_LIB_LOCAL_TEXT_MAX) {
		snprintf(r.error, sizeof r.error, "larger than %u KiB", OMCID_LIB_LOCAL_TEXT_MAX / 1024u);
	} else if (!(S = local_new(V->ship, file, text, len, true, r.name))) {
		snprintf(r.error, sizeof r.error, "out of memory");
	} else {
		ok = S->ok;
		if (!ok)
			snprintf(r.error, sizeof r.error, "%s", S->error);
		/* the OEM table it names loads too (the index names it; the document is what the module will read) */
		else if (S->p[0].oem_id && !tdoc_get(V, &S->p[0], r.error, sizeof r.error))
			ok = false;
		/* and its rows, as the attach will read them (what an owner's rows may state) */
		else if (!doc_rows_check(V, &S->p[0], text, len, r.error, sizeof r.error))
			ok = false;
		src_free(S);
	}
	r.loaded = ok;
	if (res)
		*res = r;
	return ok;
}

const struct omcid_persona *omcid_library_find(const char *name)
{
	const struct omcid_library *lib = omcid_library_current();
	for (u32 i = 0; name && i < lib->n; i++)
		if (str_eq(name, lib->p[i].name))
			return omcid_library_attach(omcid_library_entry(&lib->p[i]), NULL, 0);
	return NULL;
}

/* THE COMPILED ROWS (omcid_library.h, the form member by member) of ONE model, read for the persona in force alone
 * (omcid_library_attach) into the attachment's own arena. The loader BOUNDS every member and checks what it can see alone: the
 * members and their types, the mode names against the model's modes (its own, or its OEM table's — merged before), the ids a
 * set, what a row names within 1-16 and its values among them, a text's section headers. What needs the class layouts is the
 * compile's (lib_dist.py); what is BUILT from the rows is the MIB's (omcid_mibfile.c, omcid_persona.c THE MODEL'S OWN
 * INSTANCES) — nothing here */

/* a list of the model's mode names (1-8, each once) -> the bit set (bit k = p's mode k) */
static bool inst_modes(struct pctx *c, struct jv v, const struct omcid_persona *p, const char *what, u8 *out)
{
	struct jit it;
	struct jv x;
	*out = 0;
	if (!jv_is(v, '[') || !jv_count(v) || jv_count(v) > 8u)
		return fail(c, "%s: a list of 1-8 of the model's mode names", what);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		char m[24] = "";
		u8 k = 0;
		if (!jv_is(x, '"') || !jv_str(x, m, sizeof m))
			return fail(c, "%s: a mode name is a text of at most 16 characters", what);
		while (k < p->nmodes && !str_eq(p->modes[k].name, m))
			k++;
		if (k == p->nmodes)
			return fail(c, "%s: \"%s\" is not one of the model's modes", what, m);
		if (*out & (1u << k))
			return fail(c, "%s: \"%s\" twice", what, m);
		*out |= (u8)(1u << k);
	}
	return true;
}

/* a SET of ids 0-65535 (min-OMCID_INST_IDS_MAX of them, each once), the document's order kept */
static bool inst_ids(struct pctx *c, struct jv v, u32 min, const char *what, const u16 **out, u16 *n)
{
	static u8 seen[65536 / 8];
	struct jit it;
	struct jv x;
	u32 cnt = jv_count(v), k = 0;
	u16 *a;
	*out = NULL;
	*n = 0;
	if (!jv_is(v, '[') || cnt < min || cnt > OMCID_INST_IDS_MAX)
		return fail(c, "%s: a list of %u-%u ids", what, (unsigned)min, (unsigned)OMCID_INST_IDS_MAX);
	if (!cnt)
		return true;
	if (!(a = aalloc(c->A, cnt * 2u)))
		return fail(c, "out of memory");
	memset(seen, 0, sizeof seen);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		s64 id;
		if (!vint(c, x, 0, 65535, what, &id))
			return false;
		if (seen[id >> 3] & (1u << (id & 7)))
			return fail(c, "%s: id %u twice (the ids are a set)", what, (unsigned)id);
		seen[id >> 3] |= (u8)(1u << (id & 7));
		a[k++] = (u16)id;
	}
	*out = a;
	*n = (u16)k;
	return true;
}

/* what a row NAMES: a list of 1-16 attributes, ascending, each once -> the attribute mask */
static bool inst_named(struct pctx *c, struct jv v, const char *what, u16 *mask)
{
	struct jit it;
	struct jv x;
	s64 last = 0;
	*mask = 0;
	if (!jv_is(v, '[') || !jv_count(v) || jv_count(v) > 16u)
		return fail(c, "%s: a list of 1-16 attributes", what);
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		s64 n;
		if (!vint(c, x, 1, 16, what, &n))   /* (an attribute past 16 is refused here) */
			return false;
		if (n <= last)
			return fail(c, "%s: the attributes are ascending, each once", what);
		*mask |= omci_attr_bit((u8)n);
		last = n;
	}
	return true;
}

/* a decimal text 1-max (no sign, no leading zero) -> *out */
static bool inst_dec(const char *t, u32 max, u32 *out)
{
	u32 v = 0;
	if (!t[0] || (t[0] == '0' && t[1]) || strlen(t) > 5)
		return false;
	for (const char *q = t; *q; q++) {
		if (*q < '0' || *q > '9')
			return false;
		v = v * 10u + (u32)(*q - '0');
	}
	*out = v;
	return v <= max;
}

static bool inst_vals_to(struct pctx *c, struct jv v, const char *what, const struct omcid_inst_val **out, u16 *nout)
{
	struct jit it;
	struct jv k, x;
	u32 n = jv_count(v);
	struct omcid_inst_val *a;
	u16 seen = 0;
	*nout = 0;
	if (!jv_is(v, '{') || !n || n > 16u)
		return fail(c, "%s: values is an object of 1-16 attributes", what);
	if (!(a = aalloc(c->A, n * (u32)sizeof *a)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, &k, &x)) {
		char kt[8] = "", h[512];
		u32 attr, len;
		u8 *b;
		if (!jv_str(k, kt, sizeof kt) || !inst_dec(kt, 16, &attr) || !attr || (seen & omci_attr_bit((u8)attr)))
			return fail(c, "%s: a value's attribute is a decimal 1-16, each once", what);
		if (!jv_is(x, '"') || !jv_str(x, h, sizeof h) || !(len = (u32)strlen(h) / 2u) || len > 255u || strlen(h) % 2u ||
		    !(b = aalloc(c->A, len)) || !hex_n(h, b, len))
			return fail(c, "%s: attribute %u's value is the hex of 1-255 bytes", what, (unsigned)attr);
		seen |= omci_attr_bit((u8)attr);
		a[(*nout)++] = (struct omcid_inst_val){ (u8)attr, (u8)len, b };
	}
	*out = a;
	return true;
}

static bool inst_vals(struct pctx *c, struct jv v, const char *what, struct omcid_inst_row *r)
{
	return inst_vals_to(c, v, what, &r->vals, &r->nvals);
}

struct idv_dst {
	const char *mv, *mc;                     /* the members' names */
	const struct omcid_inst_idval **idv;
	u16 *nidv;
	const struct omcid_inst_val **icv;
	u16 *nicv;
};
static bool inst_idvals(struct pctx *c, const struct jv *vv, const struct jv *vc, const char *what, const struct omcid_inst_row *r,
			const struct idv_dst *d)
{
	struct jit it;
	struct jv key, y;
	u32 n = vv ? jv_count(*vv) : 0;
	struct omcid_inst_idval *a = NULL, *x;
	u16 cmask = 0, nown = 0;
	if (vc) {
		if (!inst_vals_to(c, *vc, what, d->icv, d->nicv))
			return false;
		for (u16 k = 0; k < *d->nicv; k++)
			cmask |= omci_attr_bit((*d->icv)[k].attr);
	}
	if (vv) {
		if (!jv_is(*vv, '{') || !n || n > r->nids)
			return fail(c, "%s: %s is an object of 1-%u of its ids", what, d->mv, (unsigned)r->nids);
		if (!(a = aalloc(c->A, n * (u32)sizeof *a)))
			return fail(c, "out of memory");
		(void)jit_start(*vv, &it);
	}
	while (vv && jit_next(&it, &key, &y)) {
		char kt[8] = "";
		u32 id;
		u16 i;
		if (!jv_str(key, kt, sizeof kt) || !inst_dec(kt, 65535, &id))
			return fail(c, "%s: %s: an id is a decimal 0-65535", what, d->mv);
		for (i = 0; i < r->nids && r->ids[i] != id; i++)
			;
		if (i == r->nids)
			return fail(c, "%s: %s names id %u, which is not one of its ids", what, d->mv, (unsigned)id);
		for (i = 0; i < nown; i++)
			if (a[i].id == id)
				return fail(c, "%s: %s names id %u twice", what, d->mv, (unsigned)id);
		a[nown].id = (u16)id;
		if (!inst_vals_to(c, y, what, &a[nown].vals, &a[nown].nvals))
			return false;
		for (i = 0; i < a[nown].nvals; i++)
			if (cmask & omci_attr_bit(a[nown].vals[i].attr))
				return fail(c, "%s: %s states attribute %u at id %u, which %s states for every id", what, d->mv,
					    (unsigned)a[nown].vals[i].attr, (unsigned)id, d->mc);
		nown++;
	}
	if (!*d->nicv) {
		*d->idv = a;
		*d->nidv = nown;
		return true;
	}
	if (!(x = aalloc(c->A, r->nids * (u32)sizeof *x)))
		return fail(c, "out of memory");
	for (u16 j = 0; j < r->nids; j++) {
		const struct omcid_inst_val *by[17] = { NULL };
		const struct omcid_inst_idval *o = NULL;
		struct omcid_inst_val *w;
		u16 m = 0;
		for (u16 i = 0; i < nown && !o; i++)
			if (a[i].id == r->ids[j])
				o = &a[i];
		for (u16 k = 0; k < *d->nicv; k++)
			by[(*d->icv)[k].attr] = &(*d->icv)[k];
		for (u16 k = 0; o && k < o->nvals; k++)
			by[o->vals[k].attr] = &o->vals[k];
		if (!(w = aalloc(c->A, (*d->nicv + (o ? o->nvals : 0u)) * (u32)sizeof *w)))
			return fail(c, "out of memory");
		for (u8 t = 1; t <= 16u; t++)
			if (by[t])
				w[m++] = *by[t];
		x[j] = (struct omcid_inst_idval){ r->ids[j], m, w };
	}
	*d->idv = x;
	*d->nidv = r->nids;
	return true;
}

static bool inst_parents(struct pctx *c, struct jv v, const char *what, struct omcid_inst_row *r)
{
	static const char *const ok[] = { "class", "except_ids", NULL };
	struct jit it;
	struct jv x, y;
	u32 n = jv_count(v);
	struct omcid_inst_parent *a;
	if (!jv_is(v, '[') || !n || n > 8u)
		return fail(c, "%s: parents is a list of 1-8 parent classes", what);
	if (!(a = aalloc(c->A, n * (u32)sizeof *a)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_inst_parent *q = &a[r->nparents];
		s64 cls;
		memset(q, 0, sizeof *q);
		if (!jv_is(x, '{') || !keys_ok(c, x, ok, what, NULL) || !member(x, "class", &y) || !vint(c, y, 0, 65535, what, &cls))
			return fail(c, "%s: a parent is {class[, except_ids]}", what);
		q->cls = (u16)cls;
		if (member(x, "except_ids", &y) && !inst_ids(c, y, 1, what, &q->except, &q->nexcept))
			return false;
		r->nparents++;
	}
	r->parents = a;
	return true;
}

/* ONE row of `instances.rows` */
static bool inst_row(struct pctx *c, struct jv x, const struct omcid_persona *p, u32 k, struct omcid_inst_row *r)
{
	static const char *const LIST[] = { "class", "evidence", "ids", "modes", "named", "unit", "named_by_id", "not_uploaded",
					    "not_uploaded_in", "id_common", "id_values", "id_get_common", "id_get_values",
					    "get_own", "default_alloc_ids", "unassigned_alloc_id", NULL };
	static const char *const PARENT[] = { "class", "evidence", "parents", "modes", "values", "named", "unit", "not_uploaded",
					      "not_uploaded_in", NULL };
	char what[40], sub[56];
	struct jv v;
	s64 cls;
	u32 w;
	bool par, b;
	memset(r, 0, sizeof *r);
	snprintf(what, sizeof what, "row %u", (unsigned)k);
	if (!jv_is(x, '{'))
		return fail(c, "%s is not an object", what);
	par = member(x, "parents", &v);
	if (par == member(x, "ids", &v))
		return fail(c, "%s: exactly one of ids (a list row) and parents (a parent row)", what);
	if (!keys_ok(c, x, par ? PARENT : LIST, what, NULL))
		return false;
	snprintf(sub, sizeof sub, "%s: class", what);
	if (!member(x, "class", &v) || !vint(c, v, 0, 65535, sub, &cls))
		return fail(c, "%s: its class is a whole number 0-65535", what);
	r->cls = (u16)cls;
	snprintf(what, sizeof what, "row %u (class %u)", (unsigned)k, (unsigned)r->cls);
	snprintf(sub, sizeof sub, "%s: evidence", what);
	if (!member(x, "evidence", &v) || !word_of(c, v, ROW_EV, sub, &w))
		return fail(c, "%s: its evidence is model or provisional", what);
	r->evidence = w ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL;
	r->parent = par;
	snprintf(sub, sizeof sub, "%s: modes", what);
	if (member(x, "modes", &v) && !inst_modes(c, v, p, sub, &r->modes))
		return false;
	snprintf(sub, sizeof sub, "%s: named", what);
	if (member(x, "named", &v) && !inst_named(c, v, sub, &r->named))
		return false;
	/* of what it names, the per-unit attributes — within `named` (the compiler writes both) */
	snprintf(sub, sizeof sub, "%s: unit", what);
	if (member(x, "unit", &v) && !inst_named(c, v, sub, &r->unit))
		return false;
	if (r->unit & ~r->named)
		return fail(c, "%s: unit names an attribute the row does not name", what);
	if (par) {
		if (!member(x, "parents", &v) || !inst_parents(c, v, what, r))
			return false;
		if (member(x, "values", &v) && !inst_vals(c, v, what, r))
			return false;
		for (u16 i = 0; i < r->nvals; i++)
			if (!(r->named & omci_attr_bit(r->vals[i].attr)))
				return fail(c, "%s: attribute %u has a value and is not named", what, (unsigned)r->vals[i].attr);
			else if (r->unit & omci_attr_bit(r->vals[i].attr))   /* (a per-unit attribute holds no value) */
				return fail(c, "%s: attribute %u has a value and is per unit", what, (unsigned)r->vals[i].attr);
		if (member(x, "not_uploaded", &v) && (!jv_bool(v, &b) || !b))
			return fail(c, "%s: not_uploaded on a parent row is true", what);
		r->not_uploaded = member(x, "not_uploaded", &v);
		if (member(x, "not_uploaded_in", &v)) {
			if (!r->not_uploaded)
				return fail(c, "%s: not_uploaded_in without not_uploaded", what);
			if (!inst_modes(c, v, p, what, &r->nu_modes))
				return false;
			if (r->modes && (r->nu_modes & ~r->modes))
				return fail(c, "%s: not_uploaded_in names a mode the row does not hold in", what);
		}
		return true;
	}
	if (!member(x, "ids", &v) || !inst_ids(c, v, 1, what, &r->ids, &r->nids))
		return false;
	/* a list row of a class decoded in its ids alone states its upload with its ids (the class has no
	 * line to carry a `?`): `not_uploaded` true — every id of the row; a list of ids is not carried (no shipped document states
	 * one) — and `not_uploaded_in` within the row's modes. Checked against ids_alone once it is read (rows_body) */
	if (member(x, "not_uploaded", &v) && (!jv_bool(v, &b) || !b))
		return fail(c, "%s: not_uploaded on a list row is true (every id of the row: a list of ids is not carried)", what);
	r->not_uploaded = member(x, "not_uploaded", &v);
	if (member(x, "not_uploaded_in", &v)) {
		if (!r->not_uploaded)
			return fail(c, "%s: not_uploaded_in without not_uploaded", what);
		if (!inst_modes(c, v, p, what, &r->nu_modes))
			return false;
		if (r->modes && (r->nu_modes & ~r->modes))
			return fail(c, "%s: not_uploaded_in names a mode the row does not hold in", what);
	}
	if (member(x, "default_alloc_ids", &v)) {
		if (r->cls != 262 || !inst_ids(c, v, 1, what, &r->dalloc, &r->ndalloc))
			return r->cls != 262 ? fail(c, "%s: default_alloc_ids on a T-CONT (262) row alone", what) : false;
		for (u16 i = 0; i < r->ndalloc; i++) {
			bool in = false;
			for (u16 j = 0; j < r->nids && !in; j++)
				in = r->ids[j] == r->dalloc[i];
			if (!in)
				return fail(c, "%s: default_alloc_ids names %u, not an id of the row", what, (unsigned)r->dalloc[i]);
		}
	}
	if (member(x, "unassigned_alloc_id", &v)) {
		u8 mk[2];
		if (r->cls != 262 || !hex_bytes(c, v, mk, 2, "unassigned_alloc_id"))
			return r->cls != 262 ? fail(c, "%s: unassigned_alloc_id on a T-CONT (262) row alone", what) : false;
		r->unalloc = (u16)(mk[0] << 8 | mk[1]);
		if (r->unalloc != 0x00ffu && r->unalloc != 0xffffu)
			return fail(c, "%s: unassigned_alloc_id is 00ff or ffff", what);
		r->has_unalloc = true;
	}
	if (member(x, "named_by_id", &v)) {
		struct jit it;
		struct jv key, y;
		u32 n = jv_count(v);
		struct omcid_inst_byid *a;
		if (!jv_is(v, '{') || !n || n > r->nids)
			return fail(c, "%s: named_by_id is an object of 1-%u of its ids", what, (unsigned)r->nids);
		if (!(a = aalloc(c->A, n * (u32)sizeof *a)))
			return fail(c, "out of memory");
		(void)jit_start(v, &it);
		while (jit_next(&it, &key, &y)) {
			char kt[8] = "";
			u32 id;
			u16 i;
			if (!jv_str(key, kt, sizeof kt) || !inst_dec(kt, 65535, &id))
				return fail(c, "%s: named_by_id: an id is a decimal 0-65535", what);
			for (i = 0; i < r->nids && r->ids[i] != id; i++)
				;
			if (i == r->nids)
				return fail(c, "%s: named_by_id names id %u, which is not one of its ids", what, (unsigned)id);
			for (i = 0; i < r->nbyid; i++)
				if (a[i].id == id)
					return fail(c, "%s: named_by_id names id %u twice", what, (unsigned)id);
			a[r->nbyid].id = (u16)id;
			if (!inst_named(c, y, what, &a[r->nbyid].named))
				return false;
			r->nbyid++;
		}
		r->byid = a;
	}
	{
		const struct idv_dst dv = { "id_values", "id_common", &r->idv, &r->nidv, &r->icv, &r->nicv },
				     dg = { "id_get_values", "id_get_common", &r->gdv, &r->ngdv, &r->gcv, &r->ngcv };
		struct jv vc;
		bool hv = member(x, "id_values", &v), hc = member(x, "id_common", &vc);
		if ((hv || hc) && !inst_idvals(c, hv ? &v : NULL, hc ? &vc : NULL, what, r, &dv))
			return false;
		if (member(x, "get_own", &v) && !inst_named(c, v, what, &r->gown))
			return false;
		hv = member(x, "id_get_values", &v);
		hc = member(x, "id_get_common", &vc);
		if ((hv || hc) && !inst_idvals(c, hv ? &v : NULL, hc ? &vc : NULL, what, r, &dg))
			return false;
	}
	return true;
}

/* a text of the generated lines: 1 to OMCID_LIB_TMPL_MAX - 1 bytes, ending \n, its section headers ones the template loader
 * reads (omcid_mibfile_section on p's modes) — and, where p has modes, beginning with one; none where it has none */
static bool inst_text(struct pctx *c, struct jv v, const struct omcid_persona *p, const char *ev, struct omcid_inst *in, u32 k)
{
	char *t;
	u32 n;
	if (!jv_is(v, '"') || v.n > 6u * OMCID_LIB_TMPL_MAX || !(t = aalloc(c->A, v.n)) || !jv_str(v, t, v.n) ||
	    !(n = (u32)strlen(t)) || n >= OMCID_LIB_TMPL_MAX || t[n - 1] != '\n')
		return fail(c, "texts %s: lines of the template loader's grammar, at most %u bytes, the last ending a line", ev,
			    (unsigned)OMCID_LIB_TMPL_MAX - 1u);
	if ((t[0] == '[') != (p->nmodes != 0))
		return fail(c, "texts %s: %s", ev, p->nmodes ? "the model has modes: the text begins with a section header" :
			    "the model has no modes: a text holds no section header");
	for (const char *s = t; *s;) {
		const char *e = strchr(s, '\n');
		if (*s == '[' && omcid_mibfile_section(s, (u32)(e - s), p, 0) < 0)
			return fail(c, "texts %s: the section %.*s is not [common] or [mode <the model's modes>]", ev,
				    (int)(e - s < 40 ? e - s : 40), s);
		s = e + 1;
	}
	in->text[k] = t;
	in->text_len[k] = n;
	return true;
}

/* a rows document's FRAME (text, len bytes): one object of format model-instances-1 whose id names want_id's model (NULL = a
 * profile document's copy: the id names the model it was compiled for, any well-formed id) -> *doc; false = why (c->err) */
static bool rows_frame(struct pctx *c, const char *text, u32 len, const char *want_id, struct jv *doc)
{
	static const char *const TOP[] = { "format", "id", "texts", "instances", "upload", NULL };
	struct jv v;
	char s[48] = "";
	if (!jv_strict(text, len, 32, true, doc) || !jv_is(*doc, '{'))
		return fail(c, "not one JSON object");
	if (!keys_ok(c, *doc, TOP, "the document", NULL))
		return false;
	if (!member(*doc, "format", &v) || !jv_str(v, s, sizeof s) || !str_eq(s, "model-instances-1"))
		return fail(c, "format is \"model-instances-1\"");
	if (!member(*doc, "id", &v) || !jv_str(v, s, sizeof s) || (want_id ? !str_eq(s, want_id) : !model_id_ok(s)))
		return fail(c, want_id ? "the document is not the one the index names (its id)" :
			    "the document's id names the model it was compiled for (1-40 of A-Z, a-z, 0-9, _)");
	return true;
}

/* a framed rows document's instances.beside_text -> *out (true; absent = false: the rows are the model's whole
 * statement of instances); false = why. The one reader: the rows (rows_body) and a profile document (rows_named_of) */
static bool rows_beside_of(struct pctx *c, struct jv doc, bool *out)
{
	struct jv v, y;
	*out = false;
	if (!member(doc, "instances", &v) || !jv_is(v, '{') || !member(v, "beside_text", &y))
		return true;
	if (!jv_bool(y, out) || !*out)
		return fail(c, "instances.beside_text is true (the rows stand beside the model's MIB text) or absent");
	return true;
}

/* ONE compiled upload plan's records (hex of the packed records, THE COMPILED ROWS `upload`) -> pl, in c's
 * arena. The loader BOUNDS what it reads (the compile checked the facts: lib_dist.py upload_compile): 1-OMCID_UPLOAD_RECS_MAX
 * records of class (2) id (2) mask (2) kind (1) length (1) body; a PLAIN record no body, a RAW one at most 26 bytes, a VALUES one
 * (attribute 1-16 of its mask, ascending, length 1-26, bytes)… holding 1-26 bytes in all; nothing past the last record */
static bool upload_recs(struct pctx *c, struct jv v, const char *what, struct omcid_upload_plan *pl)
{
	char *t;
	u8 *b = NULL;
	u32 n = 0, nb, o, k = 0;
	bool ok;
	struct omcid_upload_rec *r;
	/* (the hex text is read into a buffer of its own, given back at once: the attachment keeps the bytes alone) */
	t = jv_is(v, '"') ? malloc(v.n + 1u) : NULL;
	ok = t && jv_str(v, t, v.n + 1u) && (n = (u32)strlen(t)) && !(n % 2u) && (b = aalloc(c->A, n / 2u)) && hex_n(t, b, n / 2u);
	free(t);
	if (!ok)
		return fail(c, "%s: records is hex of the packed records, not empty", what);
	nb = n / 2u;
	for (o = 0; o + 8u <= nb; o += 8u + b[o + 7])
		k++;
	if (o != nb || !k || k > OMCID_UPLOAD_RECS_MAX)
		return fail(c, "%s: records holds 1-%u whole records", what, (unsigned)OMCID_UPLOAD_RECS_MAX);
	if (!(r = aalloc(c->A, k * (u32)sizeof *r)))
		return fail(c, "out of memory");
	pl->recs = r;
	pl->nrecs = (u16)k;
	for (o = 0; o < nb; o += 8u + b[o + 7], r++) {
		r->cls = get_be16(b + o);
		r->inst = get_be16(b + o + 2u);
		r->mask = get_be16(b + o + 4u);
		r->kind = b[o + 6];
		r->len = b[o + 7];
		r->body = b + o + 8u;
		if (r->kind > OMCID_UPR_RAW || (r->kind == OMCID_UPR_PLAIN && r->len) || (r->kind == OMCID_UPR_VALUES && !r->len) ||
		    (r->kind == OMCID_UPR_RAW && r->len > OMCID_MIB_COPY_VALUES))
			return fail(c, "%s: record %u (class %u): a plain record has no body, a values one some, a raw one at most %u "
				    "bytes", what, (unsigned)(r - pl->recs), (unsigned)r->cls, (unsigned)OMCID_MIB_COPY_VALUES);
		if (r->kind == OMCID_UPR_VALUES) {
			u32 q = 0, sum = 0;
			u8 last = 0;
			while (q < r->len) {
				u8 a = r->body[q], l = q + 1u < r->len ? r->body[q + 1u] : 0;
				if (a < 1u || a > 16u || a <= last || !(r->mask & omci_attr_bit(a)) || !l || q + 2u + l > r->len)
					return fail(c, "%s: record %u (class %u): an upload-only value is (attribute of its mask, ascending, "
						    "length 1-%u, its bytes)", what, (unsigned)(r - pl->recs), (unsigned)r->cls,
						    (unsigned)OMCID_MIB_COPY_VALUES);
				last = a;
				sum += l;
				q += 2u + l;
			}
			if (sum > OMCID_MIB_COPY_VALUES)
				return fail(c, "%s: record %u (class %u): its upload-only values hold more than %u bytes", what,
					    (unsigned)(r - pl->recs), (unsigned)r->cls, (unsigned)OMCID_MIB_COPY_VALUES);
		}
	}
	return true;
}

/* the rows document's `upload` (absent: none) -> out->plans: 1-OMCID_UPLOAD_PLANS_MAX plans {modes, evidence,
 * unknown, records}, at most one holding in a mode (a plan without modes holds in every mode: then it is the only one) */
static bool upload_plans(struct pctx *c, struct jv doc, const struct omcid_persona *p, struct omcid_inst *out)
{
	static const char *const PLAN[] = { "modes", "evidence", "unknown", "records", NULL };
	struct jv v, x, y;
	struct jit it;
	struct omcid_upload_plan *a;
	u32 n, k = 0;
	char what[24];
	if (!member(doc, "upload", &v))
		return true;
	if (!jv_is(v, '[') || !(n = jv_count(v)) || n > OMCID_UPLOAD_PLANS_MAX)
		return fail(c, "upload is a list of 1-%u plans", (unsigned)OMCID_UPLOAD_PLANS_MAX);
	if (!(a = aalloc(c->A, n * (u32)sizeof *a)))
		return fail(c, "out of memory");
	(void)jit_start(v, &it);
	while (jit_next(&it, NULL, &x)) {
		struct omcid_upload_plan *pl = &a[k];
		u32 w;
		s64 u;
		memset(pl, 0, sizeof *pl);
		snprintf(what, sizeof what, "upload plan %u", (unsigned)k);
		if (!jv_is(x, '{') || !keys_ok(c, x, PLAN, what, NULL))
			return fail(c, "%s: {modes, evidence, unknown, records}", what);
		if (member(x, "modes", &y) && !inst_modes(c, y, p, what, &pl->modes))
			return false;
		if (!member(x, "evidence", &y) || !word_of(c, y, ROW_EV, what, &w))
			return fail(c, "%s: its evidence is model or provisional", what);
		pl->evidence = w ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL;
		if (!member(x, "records", &y) || !upload_recs(c, y, what, pl))
			return false;
		if (member(x, "unknown", &y)) {
			if (!vint(c, y, 1, pl->nrecs, what, &u))
				return fail(c, "%s: unknown is 1 to its record count", what);
			pl->unknown = (u16)u;
		}
		for (u32 q = 0; q < k; q++)
			if (!a[q].modes || !pl->modes || (a[q].modes & pl->modes))
				return fail(c, "%s: holds in a mode plan %u holds in (one plan a mode)", what, (unsigned)q);
		k++;
	}
	out->plans = a;
	out->nplans = k;
	return true;
}

/* THE DOCUMENT (text, len bytes) of p's rows -> *out (want_id: rows_frame's; shipped: p is a model of the shipped index, else a
 * profile document's — its text-or-not checked at its parse, rows_named_of), every member in c's arena; false = why */
static bool rows_body(struct pctx *c, const struct omcid_persona *p, const char *text, u32 len, const char *want_id,
		      bool shipped, struct omcid_inst *out)
{
	static const char *const INST[] = { "rows", "not_created", "not_decoded", "ids_alone", "values_not_decoded", "beside_text",
					    "value_unknown", NULL };
	static const char *const TEXTS[] = { "model", "provisional", NULL };
	struct jv x, v, y;
	struct jit it;
	u32 n, k = 0;
	struct omcid_inst_row *rows;
	WHY_FITS("the rows of %s", 0, OMCID_LIB_ID_MAX, sizeof c->where);
	snprintf(c->where, sizeof c->where, "the rows of %s", p->model_id);
	memset(out, 0, sizeof *out);
	if (!rows_frame(c, text, len, want_id, &x))
		return false;
	if (!text_rows_one(c, p, x))
		return false;
	if (!upload_plans(c, x, p, out))   /* the upload plans (x is the document until the rows reuse it) */
		return false;
	if (!member(x, "texts", &v) || !jv_is(v, '{') || !keys_ok(c, v, TEXTS, "texts", NULL))
		return fail(c, "texts is an object {model, provisional}");
	for (u32 e = 0; e < 2u; e++)
		if (member(v, TEXTS[e], &y) && !inst_text(c, y, p, TEXTS[e], out, e))
			return false;
	if (!member(x, "instances", &v) || !jv_is(v, '{') || !keys_ok(c, v, INST, "instances", NULL))
		return fail(c, "instances: {rows, not_created, not_decoded, ids_alone, value_unknown, values_not_decoded, beside_text}");
	if (!rows_beside_of(c, x, &out->beside_text))
		return false;
	/* a SHIPPED model's index says whether it states its own MIB text, and its rows must say the same */
	if (shipped && p->mib && !out->beside_text)
		return fail(c, "the model states its MIB text and the rows do not say they stand beside it (beside_text)");
	if (shipped && !p->mib && out->beside_text)
		return fail(c, "beside_text: the rows stand beside a MIB text the model does not state");
	if (!member(v, "rows", &y) || !jv_is(y, '[') || (n = jv_count(y)) > OMCID_INST_ROWS_MAX)
		return fail(c, "instances.rows is a list of at most %u rows", (unsigned)OMCID_INST_ROWS_MAX);
	if (!(rows = aalloc(c->A, (n ? n : 1u) * (u32)sizeof *rows)))
		return fail(c, "out of memory");
	(void)jit_start(y, &it);
	while (jit_next(&it, NULL, &x)) {
		if (!inst_row(c, x, p, k, &rows[k]))
			return false;
		k++;
	}
	out->rows = rows;
	out->nrows = k;
	if (member(v, "not_created", &y) && (jv_count(y) > OMCID_INST_ROWS_MAX ||
					     !vids(c, y, "not_created", false, &out->not_created, &out->nnot_created)))
		return fail(c, "not_created is a list of at most %u classes", (unsigned)OMCID_INST_ROWS_MAX);
	if (member(v, "not_decoded", &y) && (jv_count(y) > OMCID_INST_ROWS_MAX ||
					     !vids(c, y, "not_decoded", false, &out->not_decoded, &out->nnot_decoded)))
		return fail(c, "not_decoded is a list of at most %u classes", (unsigned)OMCID_INST_ROWS_MAX);
	/* the classes DECODED IN THEIR IDS ALONE — bounded, ascending (omcid_persona_module_gives searches them), each a
	 * class a row of the document states */
	if (member(v, "value_unknown", &y)) {
		s64 u;
		if (!vint(c, y, 1, 0x7fffffff, "value_unknown", &u))
			return fail(c, "value_unknown is a whole number 1 or more (absent = none)");
		out->value_unknown = (u32)u;
	}
	if (member(v, "ids_alone", &y)) {
		if (jv_count(y) > OMCID_INST_ROWS_MAX || !vids(c, y, "ids_alone", false, &out->ids_alone, &out->nids_alone) ||
		    !out->nids_alone)
			return fail(c, "ids_alone is a list of 1-%u classes", (unsigned)OMCID_INST_ROWS_MAX);
		for (u32 i = 0; i < out->nids_alone; i++) {
			bool stated = false;
			if (i && out->ids_alone[i - 1] >= out->ids_alone[i])
				return fail(c, "ids_alone is ascending");
			for (u32 r = 0; r < k && !stated; r++)
				stated = rows[r].cls == out->ids_alone[i];
			if (!stated)
				return fail(c, "ids_alone names class %u, which no row states", (unsigned)out->ids_alone[i]);
		}
	}
	/* (a list row's upload statement is the ids-alone rows' alone — any other list row's instances carry it in their
	 * lines' `?`) */
	for (u32 r = 0; r < k; r++) {
		bool alone = false;
		for (u32 i = 0; i < out->nids_alone && !alone; i++)
			alone = out->ids_alone[i] == rows[r].cls;
		bool qos = rows[r].cls == 262 || rows[r].cls == 277 || rows[r].cls == 278;
		bool uni = omcid_shown_over_owned(rows[r].cls);
		if (!rows[r].parent && rows[r].not_uploaded && !alone && !qos)
			return fail(c, "row %u (class %u): not_uploaded on a list row of a class not in ids_alone (its lines carry it)",
				    (unsigned)r, (unsigned)rows[r].cls);
		if (rows[r].nidv && !alone && !qos && !uni)
			return fail(c, "row %u (class %u): id_values on a list row of a class not in ids_alone (its lines carry them)",
				    (unsigned)r, (unsigned)rows[r].cls);
		if ((rows[r].ngdv || rows[r].gown) && !alone && !uni)
			return fail(c, "row %u (class %u): id_get_values on a list row of a class not in ids_alone, nor the UNI / VEIP",
				    (unsigned)r, (unsigned)rows[r].cls);
	}
	if (member(v, "values_not_decoded", &y)) {
		char *w;
		if (!jv_is(y, '"') || y.n > 6u * OMCID_INST_WORDS_MAX || !(w = aalloc(c->A, y.n)) || !jv_str(y, w, y.n) || !w[0] ||
		    strlen(w) > OMCID_INST_WORDS_MAX)
			return fail(c, "values_not_decoded is the model's words, 1-%u characters", (unsigned)OMCID_INST_WORDS_MAX);
		if (!text_rule(w))
			return fail(c, "values_not_decoded holds a control character");
		out->words = w;
	}
	c->where[0] = 0;
	return true;
}

/* ---------------------------------------------------------------------------- what an owner's rows may state */
#define OWN_LAYOUTS 8u
static u32 own_layouts(const struct omcid_persona *p, u16 cls, const struct me_class **out)
{
	u32 n = 0;
	u8 nl = omcid_class_nlayouts(cls);
	for (u8 k = 1; k <= nl && n < OWN_LAYOUTS; k++)
		if ((out[n] = omcid_class_layout(cls, k)) != NULL)
			n++;
	for (u32 i = 0; i < p->nclasses && n < OWN_LAYOUTS; i++)
		if (p->classes[i].cls.class_id == cls && p->classes[i].cls.attrs)
			out[n++] = &p->classes[i].cls;
	return n;
}

/* a line of class cls in a template text (the loader's grammar: "[? ]CLASS INSTANCE …", section headers between) */
static bool text_has_class(const char *t, u32 len, u16 cls)
{
	for (u32 pos = 0; t && pos < len;) {
		const char *s = t + pos, *e = memchr(s, '\n', len - pos);
		u32 n = e ? (u32)(e - s) : len - pos, v = 0, k = 0;
		pos += n + 1u;
		if (n && s[0] == '?')
			k = s[1] == ' ' ? 2u : 1u;
		if (k >= n || s[k] < '0' || s[k] > '9')
			continue;
		for (; k < n && s[k] >= '0' && s[k] <= '9' && v <= 65535u; k++)
			v = v * 10u + (u32)(s[k] - '0');
		if (v == cls && k < n && s[k] == ' ')
			return true;
	}
	return false;
}

#define WHY_OWN_LAYOUT "class %u has no layout on this module, so no instance of it can be shown"
#define WHY_OWN_MADE   "class %u: the module makes its instances itself, so a row gives no values of them"
#define WHY_OWN_TEXT   "class %u is listed by its ids alone, and the entity texts also give lines of it"
#define WHY_OWN_NONE   "class %u: the row lists instances that nothing makes; list the class in ids_alone to show them"
#define WHY_OWN_CELL   "class %u, instance %u: attribute %u is part of the identity; the identity settings give it"
#define WHY_OWN_ATTR   "class %u has no attribute %u"
#define WHY_OWN_TABLE  "class %u: attribute %u is a table, and a row gives no value of a table"
#define WHY_OWN_WIDTH  "class %u: attribute %u has a size of %u, and the row gives %u"
#define WHY_OWN_TWICE  "class %u, instance %u, is given by two rows"
WHY_FITS(WHY_OWN_CELL, 0, 15u, FAIL_MAX);
WHY_FITS(WHY_OWN_WIDTH, 0, 15u, FAIL_MAX);

/* one value (attribute v->attr, v->len bytes) a row gives class cls at instance id, against the class's layouts k[0..nk) — nk 0:
 * the original's own class, whose widths are its decode's (below), the identity cells alone judged */
static bool own_value(struct pctx *c, u16 cls, u16 id, const struct me_class *const *k, u32 nk, const struct omcid_inst_val *v)
{
	u16 bit = omci_attr_bit(v->attr);
	bool has = false, table = false, width = false;
	u8 size = 0;
	if (profile_field_cell(cls, id, v->attr))
		return fail(c, WHY_OWN_CELL, (unsigned)cls, (unsigned)id, (unsigned)v->attr);
	if (!nk)
		return true;
	for (u32 i = 0; i < nk; i++) {
		const struct me_attr *a = attr_of(k[i], v->attr);
		if (!a)
			continue;
		has = true;
		size = a->size;
		if (k[i]->tbl && (k[i]->tbl->tbl_mask & bit))
			table = true;
		else if (a->size == v->len)
			width = true;
	}
	for (u8 n = 1; n <= omcid_class_nlayouts(cls); n++) {   /* (the module's model says which of its attributes are tables) */
		const struct omcid_model_attr *ma = omcid_model_attr(omcid_model_layout(cls, n), v->attr);
		if (ma && (ma->prop & OMCID_AP_TABLE))
			table = true, width = false;
	}
	if (!has)
		return fail(c, WHY_OWN_ATTR, (unsigned)cls, (unsigned)v->attr);
	if (!width && table)
		return fail(c, WHY_OWN_TABLE, (unsigned)cls, (unsigned)v->attr);
	if (!width)
		return fail(c, WHY_OWN_WIDTH, (unsigned)cls, (unsigned)v->attr, (unsigned)size, (unsigned)v->len);
	return true;
}

static bool own_values(struct pctx *c, u16 cls, const struct me_class *const *k, u32 nk, const struct omcid_inst_idval *iv, u16 n)
{
	for (u16 j = 0; j < n; j++)
		for (u16 x = 0; x < iv[j].nvals; x++)
			if (!own_value(c, cls, iv[j].id, k, nk, &iv[j].vals[x]))
				return false;
	return true;
}

/* tab: the original's OEM table (its class set and entries), NULL where the model names none */
static bool rows_owned(struct pctx *c, const struct omcid_persona *p, const struct omcid_persona *tab, const struct omcid_inst *in)
{
	snprintf(c->where, sizeof c->where, "the rows of %s", p->model_id ? p->model_id : "the profile");
	for (u32 r = 0; r < in->nrows; r++) {
		const struct omcid_inst_row *w = &in->rows[r];
		const struct me_class *k[OWN_LAYOUTS];
		u32 nk = own_layouts(p, w->cls, k), kv = nk;
		bool orig = false;
		/* (a class the original's OEM table has: its rows' widths are the decode's records, which the table document holds and
		 * the loader does not read — the compile judged them, and the module lays a value only at its own width, counting
		 * the rest as value unknown: an ONT's circuit packs may give attribute 14 in 1 byte, the module's is 4. Its
		 * layout too is the table's to give: a library whose transcription of that binary was corrected — an entry dropped —
		 * keeps loading the owner's copy, as before these rules; the row then makes nothing, as the build always did) */
		for (u32 i = 0; tab && i < tab->nknown && !orig; i++)
			orig = tab->known[i] == w->cls;
		if (orig)
			kv = 0;
		bool alone = false;
		for (u32 i = 0; i < in->nids_alone && !alone; i++)
			alone = in->ids_alone[i] == w->cls;
		if (!nk && !orig)
			return fail(c, WHY_OWN_LAYOUT, (unsigned)w->cls);
		if (w->parent) {
			for (u16 x = 0; x < w->nvals; x++)
				if (!own_value(c, w->cls, 0, k, kv, &w->vals[x]))
					return false;
			continue;
		}
		/* (the module's own instances: a row lists their ids, and their bytes are the module's — a value there is never read;
		 * the engine-owned classes whose rows do carry values are the shown ones and the QoS plan's) */
		if ((w->nidv || w->ngdv) && (omcid_module_made(w->cls) ||
					     (omcid_engine_owned(w->cls) && !omcid_shown_over_owned(w->cls) && w->cls != 83 &&
					      w->cls != 262 && w->cls != 277 && w->cls != 278)))
			return fail(c, WHY_OWN_MADE, (unsigned)w->cls);
		if (alone && (text_has_class(in->text[0], in->text_len[0], w->cls) ||
			      text_has_class(in->text[1], in->text_len[1], w->cls)))
			return fail(c, WHY_OWN_TEXT, (unsigned)w->cls);
		/* (a class the original lacks — outside its OEM table's class set — with no line anywhere: nothing makes the row's
		 * instances, and no template gives the class either; the original's own classes are the compile's; rows beside a text
		 * the document does not carry — an export off its text — are not judged: the lines are that text's) */
		if (!alone && tab && kv && (p->mib || !in->beside_text) && !omcid_engine_owned(w->cls) && !omcid_module_made(w->cls) &&
		    !omcid_shown_over_owned(w->cls) &&
		    !text_has_class(in->text[0], in->text_len[0], w->cls) && !text_has_class(in->text[1], in->text_len[1], w->cls) &&
		    !(p->mib && omcid_mibfile_text_inst(p->mib, p->mib_len, w->cls) >= 0))
			return fail(c, WHY_OWN_NONE, (unsigned)w->cls);
		if (!own_values(c, w->cls, k, kv, w->idv, w->nidv) || !own_values(c, w->cls, k, kv, w->gdv, w->ngdv))
			return false;
		for (u32 s = 0; s < r; s++) {   /* (one row an id of a class in a mode) */
			const struct omcid_inst_row *o = &in->rows[s];
			if (o->parent || o->cls != w->cls || (o->modes && w->modes && !(o->modes & w->modes)))
				continue;
			for (u16 i = 0; i < w->nids; i++)
				for (u16 j = 0; j < o->nids; j++)
					if (w->ids[i] == o->ids[j])
						return fail(c, WHY_OWN_TWICE, (unsigned)w->cls, (unsigned)w->ids[i]);
		}
	}
	c->where[0] = 0;
	return true;
}

struct oem_att;
static const struct omcid_persona *att_table(const struct omcid_persona *a);
bool omcid_library_rows_owned(const struct omcid_persona *a, char *why, size_t cap)
{
	struct pctx c;
	memset(&c, 0, sizeof c);
	if (!a || !a->inst || rows_owned(&c, a, att_table(a), a->inst))
		return true;
	snprintf(why, cap, "%s", c.err);
	return false;
}

/* ONE table document read (oem_tables/<sha256>.json): shared by every entry naming that OEM binary, in any library */
struct tab_doc {
	struct tab_doc *next;
	struct arena A;
	struct oem_tab t;               /* id, label (in A) and the class set / entries */
	u32 refs;                       /* the attachments holding it (the sweep's count) */
};

struct oem_att {
	struct oem_att *next;
	struct src *S;                  /* the parsed text the entry is in */
	u32 idx;                        /* its index in S->p */
	struct tab_doc *T;              /* NULL = the entry names no OEM table (a model with rows alone) */
	u32 pins;                       /* holders (omcid_library_hold: the running profile, the MIB) */
	struct arena A;                 /* the merged class array */
	struct arena RA;
	struct omcid_inst inst;
	struct omcid_persona p;         /* the entry, its table merged, its rows attached */
};

static struct tab_doc *g_tdocs;
static struct oem_att *g_atts;

/* the OEM table of an attached copy a (NULL: none, or not an attached copy) */
static const struct omcid_persona *att_table(const struct omcid_persona *a)
{
	for (const struct oem_att *x = g_atts; x; x = x->next)
		if (&x->p == a)
			return x->T ? &x->T->t.p : NULL;
	return NULL;
}

/* the library view whose entries hold d, the parsed text d was read from and its index there; false = none */
static bool entry_of(const struct omcid_persona *d, struct lib_full **pv, struct src **ps, u32 *pi)
{
	for (struct lib_full *V = g_views; V; V = V->next) {
		u32 i, nd;
		if (!V->pub.p || d < V->pub.p || d >= V->pub.p + V->pub.ndev)
			continue;
		i = (u32)(d - V->pub.p);
		nd = V->ship->ndev;
		*pv = V;
		if (!V->arr || i < nd) {
			*ps = V->ship;
			*pi = i;
		} else {
			*ps = V->loc[i - nd];   /* (a local profile: its one device) */
			*pi = 0;
		}
		return true;
	}
	return false;
}

/* the table document of d's OEM binary: the one read before, else read from V's directory (a buffer of
 * OMCID_LIB_TABLE_TEXT_MAX for the read alone). NULL = why */
#define WHY_DOC_TAB  "the %s tables (%s) %s"
#define WHY_DOC_ROWS "the rows of %s (%s) %s"
#define WHY_DOC_RD   "the rows of %s: %s"
#define WHY_DOC_WORD sizeof "are larger than the loader reads"   /* the longest word of either (absent / empty / not read) */
WHY_FITS(WHY_DOC_TAB, WHY_DOC_WORD, OMCID_LIB_LABEL_MAX + OMCID_LIB_DOC_PATH_MAX, OMCID_LIB_WHY_MAX);
WHY_FITS(WHY_DOC_ROWS, WHY_DOC_WORD, OMCID_LIB_LABEL_MAX + OMCID_LIB_PATH_MAX + sizeof "mib_rows/.json" + OMCID_LIB_ID_MAX,
	 OMCID_LIB_WHY_MAX);
WHY_FITS(WHY_DOC_RD, sizeof "out of memory", OMCID_LIB_ID_MAX, OMCID_LIB_WHY_MAX);
_Static_assert(OMCID_LIB_PATH_MAX + sizeof "mib_rows/.json" - 1u + OMCID_LIB_ID_MAX <= OMCID_LIB_DOC_PATH_MAX,
	       "a rows document's path is no longer than a table document's");
static struct tab_doc *tdoc_get(const struct lib_full *V, const struct omcid_persona *d, char *why, size_t cap)
{
	struct tab_doc *T;
	struct pctx c;
	char path[OMCID_LIB_DOC_PATH_MAX + 1u], hex[65];
	char *buf;
	long n;
	for (T = g_tdocs; T; T = T->next)
		if (!memcmp(T->t.sha, d->oem_sha, 32))
			return T;
	for (u32 i = 0; i < 32; i++)
		snprintf(hex + 2u * i, 3, "%02x", d->oem_sha[i]);
	snprintf(path, sizeof path, "%s%s.json", V->tdir, hex);
	buf = malloc(OMCID_LIB_TABLE_TEXT_MAX);
	T = calloc(1, sizeof *T);
	if (!buf || !T || !V->rd) {
		free(buf);
		free(T);
		snprintf(why, cap, "%s", V->rd ? "out of memory" : "no reader");
		return NULL;
	}
	n = V->rd(V->user, path, buf, OMCID_LIB_TABLE_TEXT_MAX);
	memset(&c, 0, sizeof c);
	c.A = &T->A;
	memcpy(T->t.sha, d->oem_sha, 32);
	if (n <= 0) {
		snprintf(why, cap, WHY_DOC_TAB, d->oem_label, path, n == -ENOENT ? "are absent" : n == -EFBIG ?
			 "are larger than the loader reads" : n == 0 ? "are empty" : "cannot be read");
	} else if (!(T->t.id = lstrn(&c, d->oem_id, (u32)strlen(d->oem_id))) ||
		   !(T->t.label = lstrn(&c, d->oem_label, (u32)strlen(d->oem_label)))) {
		snprintf(why, cap, "out of memory");
	} else if (!tab_body(&c, &T->t, buf, (u32)n)) {
		snprintf(why, cap, "%s", c.err[0] ? c.err : "the table does not load");
	} else {
		free(buf);
		T->next = g_tdocs;
		g_tdocs = T;
		return T;
	}
	free(buf);
	arena_free(&T->A);
	free(T);
	return NULL;
}

/* the SHA-256 of n bytes of text */
static void sha_of(const char *text, size_t n, u8 out[SHA256_LEN])
{
	struct sha256 h;
	sha256_init(&h);
	sha256_update(&h, text, n);
	sha256_final(&h, out);
}

#define WHY_DOC_LOCAL "the rows of %s (%s) %s"
WHY_FITS(WHY_DOC_LOCAL, sizeof "changed since the library read them", OMCID_LIB_LABEL_MAX + sizeof ((struct src *)0)->path,
	 OMCID_LIB_WHY_MAX);
static long rows_text(const struct lib_full *V, const struct src *S, const struct omcid_persona *d, char *buf, u32 cap,
		      char *why, size_t wcap)
{
	const char *who = d->label ? d->label : d->model_id;
	char path[OMCID_LIB_DOC_PATH_MAX + 1u], *raw;
	long n;
	if (!V->rd) {
		snprintf(why, wcap, WHY_DOC_RD, d->model_id, "no reader");
		return -1;
	}
	if (!S->ship) {
		snprintf(path, sizeof path, "%s%s.json", V->rdir, d->model_id);
		n = V->rd(V->user, path, buf, cap);
		if (n <= 0)
			snprintf(why, wcap, WHY_DOC_ROWS, who, path, n == -ENOENT ? "are absent" : n == -EFBIG ?
				 "are larger than the loader reads" : n == 0 ? "are empty" : "cannot be read");
		return n > 0 ? n : -1;
	}
	if (!(raw = malloc(OMCID_LIB_LOCAL_TEXT_MAX + 1u))) {
		snprintf(why, wcap, WHY_DOC_RD, d->model_id, "out of memory");
		return -1;
	}
	n = S->path[0] ? V->rd(V->user, S->path, raw, OMCID_LIB_LOCAL_TEXT_MAX + 1u) : -ENOENT;
	{
		u8 sha[SHA256_LEN];
		struct jv doc, mod, v;
		if (n > 0)
			sha_of(raw, (size_t)n, sha);
		if (n <= 0 || memcmp(sha, S->text_sha, sizeof sha)) {
			snprintf(why, wcap, WHY_DOC_LOCAL, who, S->path, n > 0 ? "changed since the library read them" : n == -ENOENT ?
				 "are absent" : "cannot be read");
			n = -1;
		} else if (!jv_strict(raw, (u32)n, 32, true, &doc) || !jv_get(doc, "model", &mod) ||
			   !jv_get(mod, "mib_rows_text", &v) || !str_rfc(v, buf, cap + 1u)) {
			snprintf(why, wcap, WHY_DOC_LOCAL, who, S->path, "cannot be read");   /* (the library read it: not reached) */
			n = -1;
		} else {
			n = (long)strlen(buf);
		}
	}
	free(raw);
	return n;
}

static u32 arena_bytes(const struct arena *A);
/* the rows document text (n bytes) of p — a shipped model's (local false) or a profile document's (local: its id the one it was
 * compiled for, any, and what an owner's rows may state judged too) — parsed into inst, in arena A; false = why */
static bool rows_read(struct arena *A, const struct omcid_persona *p, const struct omcid_persona *tab, const char *buf, u32 n,
		      bool local, struct omcid_inst *inst, char *why, size_t cap)
{
	struct pctx c;
	bool ok;
	memset(&c, 0, sizeof c);
	c.A = A;
	if (!(ok = rows_body(&c, p, buf, n, local ? NULL : p->model_id, !local, inst)))
		snprintf(why, cap, "%s", c.err[0] ? c.err : "the rows do not load");
	for (u32 e = 0; ok && p->rows_on_stated && e < 1u; e++) {
		bool any = false;
		for (u32 r = 0; r < inst->nrows && !any; r++)
			any = inst->rows[r].evidence == (e ? OMCID_PEV_PROVISIONAL : OMCID_PEV_MODEL);
		if ((p->rows_on >> e & 1u) && !any) {
			snprintf(why, cap, "the rows of %s: rows_in_force names %s, which no row of the document is", p->model_id,
				 ROW_EV[e]);
			ok = false;
		}
	}
	if (ok && local && !rows_owned(&c, p, tab, inst)) {
		snprintf(why, cap, "%s", c.err);
		ok = false;
	}
	return ok;
}

static bool shown_present(struct arena *A, struct omcid_persona *p)
{
	const struct omcid_inst *in = p->inst;
	for (u32 r = 0; in && r < in->nrows; r++) {
		const struct omcid_inst_row *w = &in->rows[r];
		bool alone = false, in_set = false;
		u32 k;
		for (u32 i = 0; i < in->nids_alone && !alone; i++)
			alone = in->ids_alone[i] == w->cls;
		if (w->parent || !alone || !(p->rows_on >> (w->evidence == OMCID_PEV_PROVISIONAL ? 1u : 0u) & 1u) ||
		    (w->not_uploaded && !w->nu_modes))
			continue;
		for (k = 0; k < p->nknown && p->known[k] < w->cls; k++)
			;
		in_set = k < p->nknown && p->known[k] == w->cls;
		if (p->nknown && !in_set) {   /* (a class set stated: the class joins it, ascending) */
			u16 *a = aalloc(A, (p->nknown + 1u) * 2u);
			if (!a)
				return false;
			memcpy(a, p->known, k * 2u);
			a[k] = w->cls;
			memcpy(a + k + 1u, p->known + k, (p->nknown - k) * 2u);
			p->known = a;
			p->nknown++;
		}
		for (k = 0; k < p->nabsent; k++)
			if (p->absent[k] == w->cls) {   /* (and leaves the classes the original lacks) */
				u16 *a = aalloc(A, p->nabsent * 2u);
				if (!a)
					return false;
				memcpy(a, p->absent, k * 2u);
				memcpy(a + k, p->absent + k + 1u, (p->nabsent - k - 1u) * 2u);
				p->absent = a;
				p->nabsent--;
				break;
			}
	}
	return true;
}

static bool rows_get(const struct lib_full *V, struct oem_att *a, char *why, size_t cap)
{
	char *buf;
	long n;
	bool ok = false;
	if (!(buf = malloc(OMCID_LIB_ROWS_TEXT_MAX + 1u))) {
		snprintf(why, cap, WHY_DOC_RD, a->p.model_id, "out of memory");
		return false;
	}
	n = rows_text(V, a->S, &a->p, buf, OMCID_LIB_ROWS_TEXT_MAX, why, cap);
	ok = n > 0 && rows_read(&a->RA, &a->p, a->T ? &a->T->t.p : NULL, buf, (u32)n, a->S->ship != NULL, &a->inst, why, cap);
	if (ok) {
		struct sha256 h;
		sha256_init(&h);
		sha256_update(&h, buf, (size_t)n);
		sha256_final(&h, a->inst.sha);
	}
	free(buf);
	if (!ok) {
		arena_free(&a->RA);
		return false;
	}
	a->inst.bytes = arena_bytes(&a->RA);
	a->p.inst = &a->inst;
	if (a->S->ship && !shown_present(&a->RA, &a->p)) {   /* (a profile document: the classes its rows show are present) */
		snprintf(why, cap, WHY_DOC_RD, a->p.model_id, "out of memory");
		arena_free(&a->RA);
		a->p.inst = NULL;
		return false;
	}
	return true;
}

/* A PROFILE DOCUMENT'S ROWS, JUDGED AT ITS CHECK (omcid_library_check_profile: the import, its plan, `omcid --check-profile`) as
 * the attach would judge them — its OEM table merged into a scratch copy of its device d, the rows read from the document's own
 * text (len bytes) and parsed with what an owner's rows may state; nothing kept. true = taken (or no rows); false = why */
static bool doc_rows_check(const struct lib_full *V, const struct omcid_persona *d, const char *text, u32 len, char *why, size_t cap)
{
	struct arena A = { NULL }, RA = { NULL };
	struct omcid_persona p;
	struct omcid_inst inst;
	struct tab_doc *T = NULL;
	struct jv doc, mod, v;
	char *buf;
	bool ok = false;
	if (!d->rows_named)
		return true;
	p = *d;
	if (d->oem_id) {
		T = tdoc_get(V, d, why, cap);
		if (!T)
			return false;
		p.modes = T->t.p.modes;
		p.nmodes = T->t.p.nmodes;
		p.modes_tab = T->t.p.nmodes != 0;
		if (!modes_why(&p, why, cap))
			return false;
		if (!oem_merge(&A, &p, &T->t)) {
			arena_free(&A);
			snprintf(why, cap, "out of memory");
			return false;
		}
	}
	if (!(buf = malloc(OMCID_LIB_ROWS_TEXT_MAX + 1u))) {
		arena_free(&A);
		snprintf(why, cap, "out of memory");
		return false;
	}
	if (!jv_strict(text, len, 32, true, &doc) || !jv_get(doc, "model", &mod) || !jv_get(mod, "mib_rows_text", &v) ||
	    !str_rfc(v, buf, OMCID_LIB_ROWS_TEXT_MAX + 1u))
		snprintf(why, cap, "the rows of %s cannot be read", d->model_id);   /* (the document's parse read them: not reached) */
	else
		ok = rows_read(&RA, &p, T ? &T->t.p : NULL, buf, (u32)strlen(buf), true, &inst, why, cap);
	free(buf);
	arena_free(&RA);
	arena_free(&A);
	return ok;
}

long omcid_library_rows_text(const struct omcid_persona *d, char *buf, u32 cap, char *why, size_t wcap)
{
	if (cap <= OMCID_LIB_ROWS_TEXT_MAX) {
		snprintf(why, wcap, "a buffer of %u KiB holds the rows", OMCID_LIB_ROWS_TEXT_MAX / 1024u + 1u);
		return -1;
	}
	for (const struct oem_att *a = g_atts; a; a = a->next) {
		if (&a->p != d || !a->p.inst)
			continue;
		for (const struct lib_full *V = g_views; V; V = V->next) {
			bool in = V->ship == a->S;
			long n;
			for (u32 i = 0; i < V->nloc && !in; i++)
				in = V->loc[i] == a->S;
			if (!in)
				continue;
			n = rows_text(V, a->S, d, buf, OMCID_LIB_ROWS_TEXT_MAX, why, wcap);
			if (n >= 0)
				buf[n] = 0;
			return n;
		}
	}
	snprintf(why, wcap, "the model in force has no rows of its own attached");
	return -1;
}

const struct omcid_persona *omcid_library_attach(const struct omcid_persona *d, char *why, size_t cap)
{
	char w[OMCID_LIB_WHY_MAX];
	struct lib_full *V;
	struct src *S;
	struct tab_doc *T = NULL;
	struct oem_att *a;
	u32 idx;
	if (!why || !cap) {
		why = w;
		cap = sizeof w;
	}
	why[0] = 0;
	if (!d || (!d->oem_id && !d->rows_named) || d->oem_merged || d->inst)
		return d;
	if (!entry_of(d, &V, &S, &idx)) {
		snprintf(why, cap, "the device is not an entry of a loaded library");
		return NULL;
	}
	for (a = g_atts; a; a = a->next) {
		if (!a->T) {   /* (a copy of a model with rows that names no OEM table) */
			if (a->S == S && a->idx == idx && !d->oem_id)
				return &a->p;
			continue;
		}
		if (a->S == S && a->idx == idx && !memcmp(a->T->t.sha, d->oem_sha, 32))
			return &a->p;
	}
	if (d->oem_id && !(T = tdoc_get(V, d, why, cap)))
		return NULL;
	if (!(a = calloc(1, sizeof *a))) {
		snprintf(why, cap, "out of memory");
		return NULL;   /* (a table no entry holds goes at the next sweep) */
	}
	a->S = S;
	a->idx = idx;
	a->T = T;
	a->p = *d;
	if (T) {
		/* the OEM table's modes are the device's (its class entries name them) */
		a->p.modes = T->t.p.modes;
		a->p.nmodes = T->t.p.nmodes;
		a->p.modes_tab = T->t.p.nmodes != 0;
		a->p.identify = T->t.p.identify;   /* its rules travel with its modes */
		a->p.nidentify = T->t.p.nidentify;
		if (!modes_why(&a->p, why, cap)) {
			free(a);
			return NULL;
		}
		if (!oem_merge(&a->A, &a->p, &T->t)) {
			arena_free(&a->A);
			free(a);
			snprintf(why, cap, "out of memory");
			return NULL;
		}
	}
	if (d->rows_named && !rows_get(V, a, why, cap)) {
		arena_free(&a->A);
		free(a);
		return NULL;
	}
	a->next = g_atts;
	g_atts = a;
	return &a->p;
}

/* THE LIFETIME RULE, in one place. A merged copy lives while something HOLDS it (omcid_library_hold: the
 * running profile, the profile the MIB was built from) or a live configuration names it as its base (bases[], the daemon's
 * sweep after each refresh); it keeps the parsed text it was made from and its table document. A library view lives while it
 * is current, a live configuration's, or one of its entries is held; a parsed text while a live view, a live copy or a held
 * entry of its own array needs it. Nothing a request, the MIB or the running profile points into is freed by a sweep */
static void att_sweep(const struct omcid_persona *const *bases, u32 nb)
{
	struct oem_att **pa = &g_atts;
	struct tab_doc **pt = &g_tdocs;
	for (struct tab_doc *T = g_tdocs; T; T = T->next)
		T->refs = 0;
	while (*pa) {
		struct oem_att *a = *pa;
		bool keep = a->pins > 0;
		for (u32 i = 0; i < nb && !keep; i++)
			keep = bases[i] == &a->p;
		if (keep) {
			if (a->T)
				a->T->refs++;
			a->S->mark = true;
			pa = &a->next;
			continue;
		}
		*pa = a->next;
		arena_free(&a->A);
		arena_free(&a->RA);
		free(a);
	}
	while (*pt) {
		struct tab_doc *T = *pt;
		if (T->refs) {
			pt = &T->next;
			continue;
		}
		*pt = T->next;
		arena_free(&T->A);
		free(T);
	}
}

/* the holder count of the memory p lives in: a merged copy's, the view whose own array holds it, or the parsed text's */
static u32 *pins_of(const struct omcid_persona *p)
{
	for (struct oem_att *a = g_atts; a; a = a->next)
		if (p == &a->p)
			return &a->pins;
	for (struct lib_full *V = g_views; V; V = V->next)
		if (V->arr && p >= V->arr && p < V->arr + V->pub.n)
			return &V->pins;
	for (struct src *S = g_srcs; S; S = S->next)
		if (S->p && p >= S->p && p < S->p + S->n)
			return &S->pins;
	return NULL;
}

void omcid_library_hold(const struct omcid_persona *p)
{
	u32 *c = p ? pins_of(p) : NULL;
	if (c)
		(*c)++;
}

void omcid_library_release(const struct omcid_persona *p)
{
	u32 *c = p ? pins_of(p) : NULL;
	if (c && *c)
		(*c)--;
}

u32 omcid_library_holds(const struct omcid_persona *p)
{
	u32 *c = p ? pins_of(p) : NULL;
	return c ? *c : 0;
}


static u32 arena_bytes(const struct arena *A)
{
	u32 n = 0;
	for (const struct blk *b = A->blocks; b; b = b->next)
		n += (u32)sizeof *b + b->cap;
	return n;
}

u32 omcid_library_tables_held(u32 *docs, u32 *bytes)
{
	u32 na = 0, nt = 0, nb = 0;
	for (const struct oem_att *a = g_atts; a; a = a->next) {
		na++;
		nb += (u32)sizeof *a + arena_bytes(&a->A);
	}
	for (const struct tab_doc *T = g_tdocs; T; T = T->next) {
		nt++;
		nb += (u32)sizeof *T + arena_bytes(&T->A);
	}
	if (docs)
		*docs = nt;
	if (bytes)
		*bytes = nb;
	return na;
}

u32 omcid_library_rows_held(u32 *bytes)
{
	u32 n = 0, b = 0;
	for (const struct oem_att *a = g_atts; a; a = a->next)
		if (a->p.inst) {
			n++;
			b += a->inst.bytes;
		}
	if (bytes)
		*bytes = b;
	return n;
}

static u16 rows_drive_clash(const struct omcid_persona *a)
{
	for (u32 r = 0; omcid_persona_rows_whole(a) && r < a->inst->nrows; r++) {
		u16 cls = a->inst->rows[r].cls;
		bool module = omcid_module_keeps(cls);
		for (u32 k = 0; module && k < a->nclasses; k++) {
			const struct omcid_lib_class *lc = &a->classes[k];
			/* (a layout of the entry's own — `replaces`; a known-false entry of a kept class is its restatement) */
			if (lc->cls.class_id == cls && lc->cls.attrs && !lc->added)
				return cls;
		}
	}
	return 0;
}

#define WHY_CHECK_DEV   "device %s: %s"
#define WHY_CHECK_CLASH "device %s: its rows state class %u, which its tables give a class of its own (another layout, or a " \
			"mode whose tables lack it) while the module's own code makes or drives that class — the module keeps its class there"
_Static_assert(sizeof WHY_CHECK_DEV <= OMCID_LIB_WHY_WORDS && sizeof WHY_CHECK_DEV + OMCID_LIB_NAME_MAX + OMCID_LIB_WHY_MAX <=
	       OMCID_LIB_CHECK_WHY_MAX, "a check's reason: the device and its reason, whole");
_Static_assert(sizeof WHY_CHECK_CLASH + OMCID_LIB_NAME_MAX + 10u <= OMCID_LIB_CHECK_WHY_MAX,
	       "a check's reason: the clash (its name, a class in digits), whole");
bool omcid_library_check_tables(const struct omcid_library *lib, char *why, size_t cap)
{
	char w[OMCID_LIB_WHY_MAX];
	for (u32 i = 0; lib && i < lib->ndev; i++) {
		const struct omcid_persona *a;
		u16 bad;
		if (!lib->p[i].oem_id && !lib->p[i].rows_named)
			continue;
		if (!(a = omcid_library_attach(&lib->p[i], w, sizeof w))) {
			snprintf(why, cap, WHY_CHECK_DEV, lib->p[i].name, w);
			return false;
		}
		if ((bad = rows_drive_clash(a)) != 0) {
			snprintf(why, cap, WHY_CHECK_CLASH, lib->p[i].name, (unsigned)bad);
			return false;
		}
	}
	if (cap)
		why[0] = 0;
	return true;
}
