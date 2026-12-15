/* SPDX-License-Identifier: GPL-2.0-only */
#define GK_TABLE_DEFINE
#include "gpon_keys.h"
#include <stdio.h>
#include <string.h>

#ifndef GK_NO_TEXTS
const char gk_texts_compiled[] = "texts";
#endif

/* a custom profile section's name — u_ + 1 to 22 of a-z 0-9 _ */
bool gk_profile_section(const char *name, size_t n)
{
	if (!name || n < 3 || n > 24 || name[0] != 'u' || name[1] != '_')
		return false;
	for (size_t i = 2; i < n; i++)
		if (!((name[i] >= 'a' && name[i] <= 'z') || (name[i] >= '0' && name[i] <= '9') || name[i] == '_'))
			return false;
	return true;
}

const char *gk_profile_option(const char *key, char *section, size_t cap)
{
	const char *sec, *dot;
	if (!key || strncmp(key, "gpon.", 5))
		return NULL;
	sec = key + 5;
	dot = strchr(sec, '.');
	if (!dot || !gk_profile_section(sec, (size_t)(dot - sec)) || !dot[1] || strchr(dot + 1, '.'))
		return NULL;
	if (section && cap) {
		size_t n = (size_t)(dot - sec) < cap ? (size_t)(dot - sec) : cap - 1;
		memcpy(section, sec, n);
		section[n] = 0;
	}
	return dot + 1;
}

const struct gpon_key *gk_row(const char *key)
{
	char t[96];
	const char *opt = gk_profile_option(key, NULL, 0);
	/* gpon.u_NAME.OPTION is judged by its TYPE key's row, gpon.@profile.OPTION */
	if (opt && (size_t)snprintf(t, sizeof t, "gpon.@profile.%s", opt) < sizeof t)
		key = t;
	for (unsigned i = 0; key && i < GPON_KEYS_N; i++)
		if (!strcmp(GPON_KEYS[i].key, key))
			return &GPON_KEYS[i];
	return NULL;
}

static bool blank(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

/* the item [s, s + n) of the def column equal to value [v, v + vn)? */
static bool def_item_is(const char *s, size_t n, const char *v, size_t vn)
{
	return n == vn && !memcmp(s, v, n);
}

static bool def_has_n(const struct gpon_key *k, const char *v, size_t vn)
{
	if (!k->def)
		return vn == 0;
	for (const char *p = k->def;;) {
		size_t n = strcspn(p, "|");
		if (def_item_is(p, n, v, vn))
			return true;
		if (!p[n])
			return false;
		p += n + 1;
	}
}

bool gk_def_has(const struct gpon_key *k, const char *value)
{
	return k && def_has_n(k, value ? value : "", value ? strlen(value) : 0);
}

bool gk_def_value(const struct gpon_key *k, char *out, size_t cap)
{
	if (cap)
		out[0] = 0;
	if (!k || !k->def || !cap)
		return false;
	for (const char *p = k->def;;) {
		size_t n = strcspn(p, "|");
		if (n) {
			if (n >= cap)
				return false;
			memcpy(out, p, n);
			out[n] = 0;
			return true;
		}
		if (!p[n])
			return false;
		p += n + 1;
	}
}

bool gk_flag(const char *key, const char *value)
{
	const struct gpon_key *k = gk_row(key);
	if (!k || k->kind != GKF_FLAG)
		return false;
	const char *v = value ? value : "";
	size_t n = strlen(v);
	while (n && blank(*v)) { v++; n--; }
	while (n && blank(v[n - 1])) n--;
	if (!n)
		return def_has_n(k, "", 0) && def_has_n(k, "1", 1);
	return n == 1 && v[0] == '1';
}

const char *gk_side_name(enum gk_side side)
{
	return side == GKS_OLT ? "olt" : side == GKS_ROUTER ? "router" : side == GKS_MODULE ? "module" : "?";
}

const char *gk_judge_name(enum gk_judge judge)
{
	switch (judge) {
	case GKJ_LINE: return "line";
	case GKJ_CREDENTIAL: return "credential";
	case GKJ_ROUTER: return "router";
	case GKJ_TV: return "tv";
	case GKJ_REBOOT: return "reboot";
	case GKJ_HOST: return "host";
	}
	return "?";
}

const char *gk_kind_name(enum gk_kind kind)
{
	static const char *const N[] = { [GKF_UINT] = "uint", [GKF_NUM] = "num", [GKF_ENUM] = "enum", [GKF_FLAG] = "flag",
		[GKF_WORD] = "word", [GKF_TEXT] = "text", [GKF_SAFE] = "safe", [GKF_FILE] = "file", [GKF_IDENT] = "ident",
		[GKF_SERIAL] = "serial", [GKF_PLOAM] = "ploam", [GKF_OMCC] = "omcc", [GKF_UVLAN] = "uvlan", [GKF_TVLAN] = "tvlan",
		[GKF_MGMT] = "mgmt", [GKF_IPV4] = "ipv4", [GKF_MAC] = "mac", [GKF_A0] = "a0", [GKF_BR] = "br",
		[GKF_PERSONA] = "persona", [GKF_MCVLAN] = "mcvlan", [GKF_PROW] = "prow", [GKF_HEX] = "hex", [GKF_PCELL] = "pcell",
		[GKF_PPOLICY] = "ppolicy", [GKF_UCELL] = "ucell", [GKF_A0BYTE] = "a0byte" };
	return (unsigned)kind < sizeof N / sizeof N[0] && N[kind] ? N[kind] : "?";
}

void gk_flags_text(unsigned flags, char *out, size_t cap)
{
	if (!cap)
		return;
	snprintf(out, cap, "%s%s%s%s%s", flags & GK_DECL ? "decl," : "", flags & GK_SECRET ? "secret," : "",
		 flags & GK_LUCI ? "luci," : "", flags & GK_OLT ? "olt," : "", flags & GK_OWNER ? "owner," : "");
	size_t n = strlen(out);
	if (n && out[n - 1] == ',')
		out[n - 1] = 0;
}
