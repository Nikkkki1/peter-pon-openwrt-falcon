/* SPDX-License-Identifier: GPL-2.0-only */
#define PROFILE_FIELDS_DEF   /* profile_fields.h: its tables are defined here, once for every program (declared in every other file) */
#include "omng_prof_rows.h"
#include "profile_fields.h"   /* the policy rows and their words, the fact kinds, the cell rows (no list of our own) */
#include <stdio.h>
#include <string.h>

static const char *const ACTION_WORDS[] = { "create", "delete", "set", "get", "get_next", "get_current_data", "set_table",
					    "test", NULL };
static const char *const ACCESS_WORDS[] = { "r", "rw", "absent", "present", NULL };   /* OMNG_PA_* */

const char *const *omng_prow_action_words(void) { return ACTION_WORDS; }

static const char *const LAYER_WORDS[] = { "model", "family", NULL };                /* OMNG_PL_* */
const char *const *omng_prow_layer_words(void) { return LAYER_WORDS; }

const char *omng_prow_switch_word(unsigned i)
{
	for (size_t k = 0; k < PROFILE_FACTS_N; k++)
		if (PROFILE_FACTS[k].sw && !i--)
			return PROFILE_FACTS[k].kind;
	for (size_t k = 0; k < PROFILE_FIELDS_N; k++)
		if (PROFILE_FIELDS[k].cell && !i--)
			return PROFILE_FIELDS[k].id;
	return NULL;
}

const char *omng_prow_switch_kind(const struct omng_prow *r)
{
	if (!r || r->kind != OMNG_PROW_SWITCH)
		return "";
	if (r->pick == OMNG_SW_CELL)
		return r->word < PROFILE_FIELDS_N && PROFILE_FIELDS[r->word].cell ? PROFILE_FIELDS[r->word].id : "";
	return r->word < PROFILE_FACTS_N && PROFILE_FACTS[r->word].sw ? PROFILE_FACTS[r->word].kind : "";
}

/* the KIND s[0..n) of a switch -> r's pick and word (a fact kind a switch may name: its row, which IS the kind; else a cell
 * row: its index in PROFILE_FIELDS); false = neither */
static bool switch_at(const char *s, size_t n, struct omng_prow *r)
{
	for (size_t k = 0; k < PROFILE_FACTS_N; k++)
		if (PROFILE_FACTS[k].sw && strlen(PROFILE_FACTS[k].kind) == n && !memcmp(PROFILE_FACTS[k].kind, s, n)) {
			r->pick = OMNG_SW_KIND;
			r->word = (unsigned char)k;
			return true;
		}
	for (size_t k = 0; k < PROFILE_FIELDS_N; k++)
		if (PROFILE_FIELDS[k].cell && strlen(PROFILE_FIELDS[k].id) == n && !memcmp(PROFILE_FIELDS[k].id, s, n)) {
			r->pick = OMNG_SW_CELL;
			r->word = (unsigned char)k;
			return true;
		}
	return false;
}

bool omng_num_parse(const char *s, unsigned *out)
{
	unsigned long long x = 0;
	unsigned base = 10, n = 0;
	if (!s)
		return false;
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		base = 16;
		s += 2;
	}
	for (; *s; s++, n++) {
		unsigned d;
		if (*s >= '0' && *s <= '9') d = (unsigned)(*s - '0');
		else if (base == 16 && *s >= 'a' && *s <= 'f') d = (unsigned)(*s - 'a' + 10);
		else if (base == 16 && *s >= 'A' && *s <= 'F') d = (unsigned)(*s - 'A' + 10);
		else return false;
		x = x * base + d;
		if (x > 0xffffffffull)
			return false;
	}
	if (!n)
		return false;
	if (out)
		*out = (unsigned)x;
	return true;
}

/* the word s[0..n) in the table: its index, or -1 */
static int word_at(const char *const *w, const char *s, size_t n)
{
	for (int i = 0; w[i]; i++)
		if (strlen(w[i]) == n && !memcmp(w[i], s, n))
			return i;
	return -1;
}

/* 1-maxdig decimal digits at *s, at most max: the value, *s past them; false = no number there, or too large */
static bool number(const char **s, unsigned maxdig, unsigned max, unsigned *out)
{
	const char *q = *s;
	unsigned v = 0, n = 0;
	while (*q >= '0' && *q <= '9' && n < maxdig) {
		v = v * 10u + (unsigned)(*q - '0');
		q++;
		n++;
	}
	if (!n || (*q >= '0' && *q <= '9') || v > max)
		return false;
	*s = q;
	*out = v;
	return true;
}

static bool no(char *why, size_t cap, const char *text)
{
	if (why && cap)
		snprintf(why, cap, "%s", text);
	return false;
}

bool omng_prow_action_masked(unsigned action)
{
	return action == OMNG_PACT_SET || action == OMNG_PACT_GET || action == OMNG_PACT_GET_NEXT ||
	       action == OMNG_PACT_GET_CURRENT_DATA || action == OMNG_PACT_SET_TABLE;
}

/* 0x + 1-4 hex digits at *s (either case), 1-0xffff: the value, *s past them; false = no mask there */
static bool hex_mask(const char **s, unsigned *out)
{
	const char *q = *s;
	unsigned v = 0, n = 0;
	if (q[0] != '0' || q[1] != 'x')
		return false;
	for (q += 2; n < 5; q++, n++) {
		unsigned d = (*q >= '0' && *q <= '9') ? (unsigned)(*q - '0') : (*q >= 'a' && *q <= 'f') ? (unsigned)(*q - 'a' + 10) :
			     (*q >= 'A' && *q <= 'F') ? (unsigned)(*q - 'A' + 10) : 16u;
		if (d == 16u)
			break;
		v = v << 4 | d;
	}
	if (!n || n > 4 || !v)
		return false;
	*s = q;
	*out = v;
	return true;
}

/* CLASS.ACTION[.INSTANCE][/MASK]=RESULT */
static bool answer_row(const char *s, struct omng_prow *r, char *why, size_t cap)
{
	const char *q = s, *e;
	unsigned cls, inst = 0, mask = 0;
	int a;
	if (!number(&q, 5, 65535, &cls) || *q != '.')
		return no(why, cap, "an answer is written CLASS.ACTION=RESULT, CLASS.ACTION.INSTANCE=RESULT or either with /MASK "
			  "before the =, CLASS 0-65535");
	q++;
	e = q;
	while ((*e >= 'a' && *e <= 'z') || *e == '_')
		e++;
	if ((a = word_at(ACTION_WORDS, q, (size_t)(e - q))) < 0)
		return no(why, cap, "its ACTION is not one of create, delete, set, get, get_next, get_current_data, set_table, test");
	q = e;
	r->any_inst = 1;
	if (*q == '.') {
		q++;
		if (!number(&q, 5, 65535, &inst))
			return no(why, cap, "its INSTANCE is not a number 0-65535 (leave it out for every instance)");
		r->any_inst = 0;
	}
	if (*q == '/') {
		q++;
		if (!hex_mask(&q, &mask))
			return no(why, cap, "its MASK is not an attribute mask 0x0001-0xffff (leave it out for any mask)");
		if (!omng_prow_action_masked((unsigned)a))
			return no(why, cap, "a MASK is only for a request that carries one: set, get, get_next, get_current_data, set_table");
	}
	if (*q != '=' || !((q[1] >= '0' && q[1] <= '7') || q[1] == '9') || q[2])
		return no(why, cap, "it does not end =RESULT, a result code 0-7 or 9 (0 = done)");
	r->cls = (unsigned short)cls;
	r->inst = (unsigned short)inst;
	r->action = (unsigned char)a;
	r->mask = (unsigned short)mask;
	r->result = (unsigned char)(q[1] - '0');
	return true;
}

/* CLASS.N=r | rw | absent | present */
static bool attr_row(const char *s, struct omng_prow *r, char *why, size_t cap)
{
	const char *q = s;
	unsigned cls, n;
	int a;
	if (!number(&q, 5, 65535, &cls) || *q++ != '.')
		return no(why, cap, "an attribute change is written CLASS.N=r, CLASS.N=rw, CLASS.N=absent or CLASS.N=present, CLASS "
			  "0-65535");
	if (!number(&q, 2, 16, &n) || !n)
		return no(why, cap, "its N is not an attribute's number 1-16");
	if (*q++ != '=' || (a = word_at(ACCESS_WORDS, q, strlen(q))) < 0)
		return no(why, cap, "it does not end =r, =rw, =absent or =present");
	r->cls = (unsigned short)cls;
	r->attr = (unsigned char)n;
	r->access = (unsigned char)a;
	return true;
}

/* CLASS=absent | present */
static bool class_row(const char *s, struct omng_prow *r, char *why, size_t cap)
{
	const char *q = s;
	unsigned cls;
	int a;
	if (!number(&q, 5, 65535, &cls) || *q++ != '=' || (a = word_at(ACCESS_WORDS, q, strlen(q))) < OMNG_PA_ABSENT)
		return no(why, cap, "a class change is written CLASS=absent or CLASS=present: CLASS 0-65535");
	r->cls = (unsigned short)cls;
	r->access = (unsigned char)a;
	return true;
}

/* +LAYER.KIND | -LAYER.KIND (a custom profile's `list fact`) */
static bool switch_row(const char *s, struct omng_prow *r, char *why, size_t cap)
{
	const char *dot = strchr(s, '.');
	int ly;
	if ((s[0] != '+' && s[0] != '-') || !dot || (ly = word_at(LAYER_WORDS, s + 1, (size_t)(dot - s - 1))) < 0)
		return no(why, cap, "a switch is written +LAYER.KIND (apply what the layer holds) or -LAYER.KIND (set it aside), "
			  "LAYER model or family");
	if (!switch_at(dot + 1, strlen(dot + 1), r))
		return no(why, cap, "its KIND is neither a kind of fact nor a cell the module knows");
	r->on = s[0] == '+';
	r->scope = (unsigned char)ly;
	return true;
}

/* NAME=WORD | NAME=VALUE (a custom profile's `list policy`) — VALUE of the row's form, a `num:LO:HI` one */
static bool policy_row(const char *s, struct omng_prow *r, char *why, size_t cap)
{
	const char *eq = strchr(s, '=');
	const struct profile_policy *p = NULL;
	unsigned i, lo = 0, hi = 0, v = 0;
	for (i = 0; eq && i < PP__N; i++)
		if (strlen(PROFILE_POLICY[i].name) == (size_t)(eq - s) && !memcmp(PROFILE_POLICY[i].name, s, (size_t)(eq - s))) {
			p = &PROFILE_POLICY[i];
			break;
		}
	if (!p)
		return no(why, cap, "a policy item is written NAME=WORD, NAME a row of the answer policy");
	r->word = (unsigned char)i;
	if (!eq[1])
		return no(why, cap, "its WORD is missing (leave the item out to use the model's)");
	if (p->words) {
		int w = profile_policy_word(p, eq + 1);
		if (w < 0)
			return no(why, cap, "its WORD is not one of that row's words");
		r->pick = (unsigned char)w;
		return true;
	}
	if (!p->form || sscanf(p->form, "num:%u:%u", &lo, &hi) != 2)
		return no(why, cap, "that row takes a value of a form this grammar does not read");
	if (!omng_num_parse(eq + 1, &v) || v < lo || v > hi)
		return no(why, cap, "its value is not a number of that row's range (decimal, or hex after 0x)");
	r->pick = OMNG_PICK_VALUE;
	r->num = v;
	return true;
}

bool omng_prow_parse(enum omng_prow_kind kind, const char *item, struct omng_prow *out, char *why, size_t cap)
{
	struct omng_prow r;
	bool ok;
	memset(&r, 0, sizeof r);
	r.kind = (unsigned char)kind;
	if (why && cap)
		why[0] = 0;
	if (!item)
		item = "";
	switch (kind) {
	case OMNG_PROW_ANSWER: ok = answer_row(item, &r, why, cap); break;
	case OMNG_PROW_ATTR:   ok = attr_row(item, &r, why, cap); break;
	case OMNG_PROW_CLASS:  ok = class_row(item, &r, why, cap); break;
	case OMNG_PROW_POLICY: ok = policy_row(item, &r, why, cap); break;
	case OMNG_PROW_SWITCH: ok = switch_row(item, &r, why, cap); break;
	default:               ok = no(why, cap, "not a kind of row"); break;
	}
	if (ok && out)
		*out = r;
	return ok;
}

void omng_prow_format(const struct omng_prow *r, char *out, size_t cap)
{
	if (!out || !cap)
		return;
	out[0] = 0;
	if (!r)
		return;
	switch (r->kind) {
	case OMNG_PROW_ANSWER:
	{
		char inst[8] = "", mask[8] = "";
		if (r->action >= OMNG_PACT__N)
			break;
		if (!r->any_inst)
			snprintf(inst, sizeof inst, ".%u", (unsigned)r->inst);
		if (r->mask)
			snprintf(mask, sizeof mask, "/0x%04x", (unsigned)r->mask);
		snprintf(out, cap, "%u.%s%s%s=%u", (unsigned)r->cls, ACTION_WORDS[r->action], inst, mask, (unsigned)r->result);
		break;
	}
	case OMNG_PROW_ATTR:
		if (r->access <= OMNG_PA_PRESENT)
			snprintf(out, cap, "%u.%u=%s", (unsigned)r->cls, (unsigned)r->attr, ACCESS_WORDS[r->access]);
		break;
	case OMNG_PROW_CLASS:
		if (r->access == OMNG_PA_ABSENT || r->access == OMNG_PA_PRESENT)
			snprintf(out, cap, "%u=%s", (unsigned)r->cls, ACCESS_WORDS[r->access]);
		break;
	case OMNG_PROW_SWITCH:
		if (r->scope <= OMNG_PL_FAMILY && omng_prow_switch_kind(r)[0])
			snprintf(out, cap, "%c%s.%s", r->on ? '+' : '-', LAYER_WORDS[r->scope], omng_prow_switch_kind(r));
		break;
	case OMNG_PROW_POLICY: {
		char w[32];
		if (r->word >= PP__N)
			break;
		if (r->pick == OMNG_PICK_VALUE)
			snprintf(out, cap, "%s=%u", PROFILE_POLICY[r->word].name, r->num);   /* a num value: decimal */
		else if (profile_list_item(PROFILE_POLICY[r->word].words, r->pick, w, sizeof w))
			snprintf(out, cap, "%s=%s", PROFILE_POLICY[r->word].name, w);
		break;
	}
	default:
		break;
	}
}
