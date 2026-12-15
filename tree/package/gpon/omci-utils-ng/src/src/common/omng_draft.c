/* SPDX-License-Identifier: GPL-2.0-only */
#include "omng_draft.h"
#include "gpon_keys.h"
#include "json/json.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int no(char *why, u32 cap, const char *fmt, ...) ATTR_PRINTF(3, 4);
static int no(char *why, u32 cap, const char *fmt, ...)
{
	va_list ap;
	if (why && cap) {
		va_start(ap, fmt);
		vsnprintf(why, cap, fmt, ap);
		va_end(ap);
	}
	return -1;
}

u32 omng_draft_olt_keys(void)
{
	u32 n = 0;
	for (u32 i = 0; i < GPON_KEYS_N; i++)
		n += (GPON_KEYS[i].flags & GK_OLT) != 0;
	return n;
}

u32 omng_draft_profile_keys(void)
{
	u32 n = 0;
	for (u32 i = 0; i < GPON_KEYS_N; i++)
		n += !strncmp(GPON_KEYS[i].key, "gpon.@profile.", 14);
	return n;
}

static const struct gpon_key *olt_key(const char *key)
{
	if (gk_profile_option(key, NULL, 0))
		return gk_row(key);
	for (u32 i = 0; key && i < GPON_KEYS_N; i++)
		if ((GPON_KEYS[i].flags & GK_OLT) && !strcmp(GPON_KEYS[i].key, key))
			return &GPON_KEYS[i];
	return NULL;
}

const struct omng_draft_kv *omng_draft_find(const struct omng_draft *d, const char *key)
{
	for (u32 i = 0; d && key && i < d->n; i++)
		if (!strcmp(d->kv[i].key, key))
			return &d->kv[i];
	return NULL;
}

int omng_draft_section(const struct omng_draft *d, const char *saved_persona, char *why, u32 cap)
{
	const struct omng_draft_kv *p = omng_draft_find(d, "gpon.onu.persona");
	const char *want = p ? p->val : saved_persona ? saved_persona : "";
	if (!d || !d->section[0] || !strcmp(want, d->section))
		return 0;
	for (u32 i = 0; i < d->n; i++)
		if (gk_profile_option(d->kv[i].key, NULL, 0))
			return no(why, cap, "%s: a draft sets the custom profile gpon.onu.persona names (%s), not %s", d->kv[i].key,
				  want[0] ? want : "none", d->section);
	return 0;
}

/* a raw JSON string span escapes a control character (\u0000-\u001f; \n \t \r \b \f): the reader would carry it, or cut the text
 * at a \u0000 */
static bool raw_ctl(struct jv v)
{
	for (u32 i = 1; i + 1 < v.n; i++)
		if (v.p[i] == '\\') {
			char e = v.p[i + 1];
			if (e == 'n' || e == 't' || e == 'r' || e == 'b' || e == 'f')
				return true;
			if (e == 'u' && i + 5 < v.n && v.p[i + 2] == '0' && v.p[i + 3] == '0' && (v.p[i + 4] == '0' || v.p[i + 4] == '1'))
				return true;
			i++;
		}
	return false;
}

static bool has_ctl(const char *s)
{
	for (; *s; s++)
		if ((unsigned char)*s < 0x20u || (unsigned char)*s == 0x7fu)
			return true;
	return false;
}

/* one string value into out (cap bytes): 1 = taken, 0 = not a string, -1 = too long / a control character (why) */
static int str_of(struct jv v, const char *key, char *out, u32 cap, char *why, u32 wcap)
{
	if (!jv_is(v, '"'))
		return 0;
	if (raw_ctl(v))
		return no(why, wcap, "%s: a value holds a control character", key);
	if (!jv_str(v, out, cap))
		return no(why, wcap, "%s: the value is longer than %u bytes", key, (unsigned)(cap - 1u));
	if (has_ctl(out))
		return no(why, wcap, "%s: a value holds a control character", key);
	return 1;
}

int omng_draft_parse(const char *text, u32 n, struct omng_draft *d, char *why, u32 cap)
{
	static char item[OMNG_DRAFT_VALUE + 1];
	struct jv doc, k, v;
	struct jit it;
	memset(d, 0, sizeof *d);
	if (!text || n > OMNG_DRAFT_TEXT_MAX)
		return no(why, cap, "the draft is larger than %u bytes", (unsigned)OMNG_DRAFT_TEXT_MAX);
	if (!jv_strict(text, n, 4, true, &doc) || !jv_is(doc, '{'))
		return no(why, cap, "the draft is not one JSON object of options and their values");
	jit_start(doc, &it);
	while (jit_next(&it, &k, &v)) {
		char key[OMNG_DRAFT_KEY_MAX], sec[sizeof d->section];
		const struct gpon_key *row;
		struct omng_draft_kv *kv;
		unsigned max, items;
		if (!jv_str(k, key, sizeof key) || !(row = olt_key(key))) {
			if (!jv_str(k, key, sizeof key))
				snprintf(key, sizeof key, "?");
			memset(d, 0, sizeof *d);
			return no(why, cap, "%s is not an option of the identity (the label, model and change options of gpon.onu, or "
				  "the options of a custom profile)", key);
		}
		if (omng_draft_find(d, key)) {
			memset(d, 0, sizeof *d);
			return no(why, cap, "%s is given twice", key);
		}
		if (d->n >= OMNG_DRAFT_KEYS) {
			memset(d, 0, sizeof *d);
			return no(why, cap, "the draft names more than %u options", (unsigned)OMNG_DRAFT_KEYS);
		}
		/* the options of ONE custom profile section */
		if (gk_profile_option(key, sec, sizeof sec)) {
			if (d->section[0] && strcmp(d->section, sec)) {
				char first[sizeof d->section];
				strlcpy(first, d->section, sizeof first);
				memset(d, 0, sizeof *d);
				return no(why, cap, "%s: a draft sets one custom profile, and it names %s already", key, first);
			}
			strlcpy(d->section, sec, sizeof d->section);
		}
		kv = &d->kv[d->n];
		strlcpy(kv->key, key, sizeof kv->key);
		max = gk_list_max(row);
		kv->list = max > 0;
		if (jv_is(v, '"')) {
			int r = str_of(v, key, kv->val, sizeof kv->val, why, cap);
			if (r < 0) {
				memset(d, 0, sizeof *d);
				return -1;
			}
			if (kv->list) {
				/* a list as UCI's C readers join it: the items, one blank between (blanks at either end and twice dropped) */
				char *w = item;
				const char *p = kv->val;
				items = 0;
				while (*p) {
					size_t l;
					p += strspn(p, " ");
					if (!*p)
						break;
					l = strcspn(p, " ");
					if (w != item)
						*w++ = ' ';
					memcpy(w, p, l);
					w += l;
					p += l;
					items++;
				}
				*w = 0;
				strlcpy(kv->val, item, sizeof kv->val);
				if (items > max) {
					memset(d, 0, sizeof *d);
					return no(why, cap, "%s holds at most %u items", key, max);
				}
			}
		} else if (jv_is(v, '[')) {
			struct jit li;
			struct jv x;
			u32 at = 0;
			if (!kv->list) {
				memset(d, 0, sizeof *d);
				return no(why, cap, "%s takes one value, not a list", key);
			}
			items = 0;
			jit_start(v, &li);
			while (jit_next(&li, NULL, &x)) {
				size_t l;
				int r = str_of(x, key, item, sizeof item, why, cap);
				if (r <= 0) {
					memset(d, 0, sizeof *d);
					return r < 0 ? -1 : no(why, cap, "%s: every item of the list is a text", key);
				}
				l = strlen(item);
				if (!l || strchr(item, ' ')) {
					memset(d, 0, sizeof *d);
					return no(why, cap, "%s: an item of the list is empty or holds a blank", key);
				}
				if (++items > max) {
					memset(d, 0, sizeof *d);
					return no(why, cap, "%s holds at most %u items", key, max);
				}
				if (at + (at ? 1u : 0u) + l > OMNG_DRAFT_VALUE) {
					memset(d, 0, sizeof *d);
					return no(why, cap, "%s: the list is longer than %u bytes", key, (unsigned)OMNG_DRAFT_VALUE);
				}
				if (at)
					kv->val[at++] = ' ';
				memcpy(kv->val + at, item, l);
				at += (u32)l;
				kv->val[at] = 0;
			}
		} else {
			memset(d, 0, sizeof *d);
			return no(why, cap, "%s: the value is a text%s (\"\" to unset it)", key, kv->list ? " or a list of texts" : "");
		}
		d->n++;
	}
	return 0;
}

int omng_draft_words(const struct omng_draft *d, char *buf, u32 cap, const char **words, u32 max)
{
	u32 at = 0, nw = 0;
#define PUT(...) do { \
		int l_ = snprintf(buf + at, cap - at, __VA_ARGS__); \
		if (l_ < 0 || (u32)l_ >= cap - at || nw >= max) \
			return -1; \
		words[nw++] = buf + at; \
		at += (u32)l_ + 1u; \
	} while (0)
	if (!buf || !cap)
		return -1;
	for (u32 i = 0; d && i < d->n; i++) {
		const struct omng_draft_kv *kv = &d->kv[i];
		if (!kv->list || !kv->val[0]) {
			PUT("uci:%s=%s", kv->key, kv->val);
			continue;
		}
		PUT("uci:%s=", kv->key);
		for (const char *p = kv->val; *p;) {
			size_t l = strcspn(p, " ");
			PUT("uci:%s+=%.*s", kv->key, (int)l, p);
			p += l;
			p += strspn(p, " ");
		}
	}
#undef PUT
	return (int)nw;
}
