// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the set-up (setup.h).
 *
 * THE OPTIONS (DATA: what the firmware's own pages write): the management interface is `lct` — LuCI's interface page writes its
 * IPv4 address, netmask, gateway and DNS servers as network.lct.ipaddr / netmask / gateway and the list network.lct.dns
 * (luci-base protocol/static.js, luci-mod-network interfaces.js); the GPON identity page writes gpon.onu.nSerial,
 * gpon.onu.ploam_password (+ gpon.onu.ploam_password_fmt: text | hex), gpon.onu.omci_loid, gpon.onu.omci_lpwd and the ONT
 * model gpon.onu.persona, whose list it takes from `ubus call luci.gpon profile_library` (omcid's library.json); the module's
 * MAC toward the OLT is network.host_dev.macaddr (the option registry's one home of it). `config_onu key_check` knows every one
 * of them but network.lct.dns, whose entries are checked here as IPv4 addresses.
 * QUOTING: the values travel as `uci batch` lines, single-quoted; a value holding a quote, a backslash or a control character
 * is refused here (a PLOAM password with such bytes is given in its hex form).
 */
#include "setup.h"
#include "bar.h"
#include "probe.h"
#include "tr.h"
#include "json/json.h"
#include "omng_status.h"
#include <stdlib.h>
#include <string.h>

const struct su_item su_items[SU_N] = {
	[SU_ADDRESS] = { "address", "network.lct.ipaddr", "address", false, false, false },
	[SU_NETMASK] = { "netmask", "network.lct.netmask", "netmask", false, false, false },
	[SU_GATEWAY] = { "gateway", "network.lct.gateway", "gateway", false, false, true },
	[SU_DNS] = { "dns", "network.lct.dns", "name servers", false, false, true },
	[SU_ROOTPW] = { "root_password", NULL, "module password", true, true, false },
	[SU_MODEL] = { "model", "gpon.onu.persona", "ONT model", false, false, true },
	[SU_SERIAL] = { "serial", "gpon.onu.nSerial", "GPON serial number", true, false, true },
	[SU_PLOAM_FMT] = { "ploam_password_format", "gpon.onu.ploam_password_fmt", "PLOAM password format (text or hex)", false,
			   false, true },
	[SU_PLOAM] = { "ploam_password", "gpon.onu.ploam_password", "PLOAM password", true, true, true },
	[SU_LOID] = { "loid", "gpon.onu.omci_loid", "LOID", true, false, true },
	[SU_LOIDPW] = { "loid_password", "gpon.onu.omci_lpwd", "LOID password", true, true, true },
	[SU_MAC] = { "mac", "network.host_dev.macaddr", "MAC address (toward the OLT)", true, false, true },
};

#define T_SU 30000u
#define T_RELOAD 180000u
#define RECONNECT_S 90u

void su_values_free(struct su_values *v)
{
	for (int i = 0; i < SU_N; i++)
		if (v->v[i]) {
			volatile char *w = v->v[i];
			for (size_t k = 0; w[k]; k++)
				w[k] = 0;
			free(v->v[i]);
		}
	memset(v, 0, sizeof *v);
}

void su_state_free(struct su_state *s)
{
	for (int i = 0; i < SU_N; i++)
		free(s->value[i]);
	buf_free(&s->models);
	memset(s, 0, sizeof *s);
}

static int item_of(const char *key)
{
	for (int i = 0; i < SU_N; i++)
		if (!strcmp(su_items[i].key, key))
			return i;
	return -1;
}

/* four decimal numbers 0-255 joined by dots, nothing else */
static bool ipv4(const char *s)
{
	int parts = 0;
	for (const char *p = s;; p++) {
		size_t n = strspn(p, "0123456789");
		if (!n || n > 3 || atoi(p) > 255)
			return false;
		parts++;
		p += n;
		if (!*p)
			return parts == 4;
		if (*p != '.' || parts == 4)
			return false;
	}
}

int su_set(struct su_values *v, const char *key, const char *value, char *err, size_t errlen)
{
	int i = item_of(key);
	if (i < 0) {
		snprintf(err, errlen, "'%s' is not a set-up key (the keys: address netmask gateway dns root_password model serial "
			 "ploam_password_format ploam_password loid loid_password mac)", key);
		return RC_USAGE;
	}
	if (v->given[i]) {
		snprintf(err, errlen, "%s is given twice", key);
		return RC_USAGE;
	}
	for (const unsigned char *c = (const unsigned char *)value; *c; c++)
		if (*c < 0x20 || *c == 0x7f || *c == '\'' || *c == '\\') {
			snprintf(err, errlen, "%s holds a quote, a backslash or a control character, which the module's settings cannot "
				 "carry%s", su_items[i].label, i == SU_PLOAM ? " (give such a PLOAM password in its hex form)" : "");
			return RC_USAGE;
		}
	if (!*value && !su_items[i].removable) {
		snprintf(err, errlen, "%s cannot be removed, only changed", su_items[i].label);
		return RC_USAGE;
	}
	if (i == SU_DNS && *value) {
		char *d = xstrdup(value);
		for (char *s = strtok(d, " ,"); s; s = strtok(NULL, " ,"))
			if (!ipv4(s)) {
				snprintf(err, errlen, "the name server '%s' is not an IPv4 address", s);
				free(d);
				return RC_USAGE;
			}
		free(d);
	}
	v->given[i] = true;
	v->v[i] = xstrdup(value);
	return RC_OK;
}

int su_parse_file(const char *path, struct su_values *v, char *err, size_t errlen)
{
	struct buf b = { 0 };
	if (read_file(path, &b, 1u << 20)) {
		snprintf(err, errlen, "%s could not be read", path);
		return RC_USAGE;
	}
	int rc = RC_OK, line = 0;
	for (char *l = (char *)b.p; l && *l && !rc;) {
		char *e = strchr(l, '\n');
		if (e)
			*e = 0;
		line++;
		size_t n = strlen(l);
		if (n && l[n - 1] == '\r')
			l[--n] = 0;
		char *k = l + strspn(l, " \t");
		if (*k && *k != '#') {
			char *eq = strchr(k, '=');
			if (!eq) {
				snprintf(err, errlen, "%s line %d is not KEY=VALUE", path, line);
				rc = RC_USAGE;
				break;
			}
			*eq = 0;
			char *ke = eq;
			while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t'))
				*--ke = 0;
			char e2[400];
			if (su_set(v, k, eq + 1, e2, sizeof e2)) {
				snprintf(err, errlen, "%s line %d: %s", path, line, e2);
				rc = RC_USAGE;
			}
		}
		l = e ? e + 1 : NULL;
	}
	buf_wipe(&b);
	return rc;
}

/* ---------------------------------------------------------------------------------------------------- the state */
static void models_read(struct transport *t, struct su_state *s)
{
	struct tr_res r;
	buf_reset(&s->models);
	buf_adds(&s->models, "[");
	if (!tr_run(t, TR_PATH_SET "ubus call luci.gpon profile_library", NULL, 0, T_SU, &r) && !r.timed_out && r.rc == 0) {
		struct jv d = jv_at(buf_str(&r.out), buf_str(&r.out) + r.out.n), doc;
		if (jv_get(d, "doc", &doc)) {
			char *text = xmalloc(doc.n + 1);
			if (jv_str(doc, text, (u32)doc.n + 1)) {
				struct jv lib = jv_at(text, text + strlen(text)), devs, dv;
				struct jit it;
				if (jv_get(lib, "devices", &devs) && jit_start(devs, &it)) {
					s->models_known = true;
					bool first = true;
					while (jit_next(&it, NULL, &dv)) {
						char name[96] = "", label[160] = "";
						jv_get_str(dv, "name", name, sizeof name);
						jv_get_str(dv, "label", label, sizeof label);
						if (!name[0])
							continue;
						char tmp[600];
						strbuf sb;
						sb_init(&sb, tmp, sizeof tmp);
						sb_puts(&sb, first ? "{\"name\":" : ",{\"name\":");
						omng_json_str(&sb, name);
						sb_puts(&sb, ",\"label\":");
						omng_json_str(&sb, label);
						sb_puts(&sb, "}");
						if (sb_ok(&sb))
							buf_add(&s->models, tmp, sb.len);
						first = false;
					}
				}
			}
			free(text);
		}
	}
	tr_res_free(&r);
	buf_adds(&s->models, "]");
}

int su_state_read(struct transport *t, bool show, struct su_state *s, char *err, size_t errlen)
{
	su_state_free(s);
	struct buf cmd = { 0 };
	buf_adds(&cmd, TR_PATH_SET "for k in");
	for (int i = 0; i < SU_N; i++)
		if (su_items[i].uci)
			buf_printf(&cmd, " %s", su_items[i].uci);
	buf_adds(&cmd, "; do if uci -q get \"$k\" >/dev/null 2>&1; then echo \"S $k 1\"; else echo \"S $k 0\"; fi; done; for k in");
	for (int i = 0; i < SU_N; i++)
		if (su_items[i].uci && (show || !su_items[i].priv))
			buf_printf(&cmd, " %s", su_items[i].uci);
	buf_adds(&cmd, "; do printf 'V %s ' \"$k\"; uci -q get \"$k\" 2>/dev/null | tr '\\n' ' '; echo; done; "
		       "if grep -q '^root:[^:!*]' /etc/shadow 2>/dev/null; then echo 'S root_password 1'; else echo 'S root_password 0'; fi");
	struct tr_res r;
	int k = tr_run(t, buf_str(&cmd), NULL, 0, T_SU, &r);
	buf_free(&cmd);
	if (k || r.timed_out) {
		snprintf(err, errlen, "the module's settings could not be read: %s", k ? t->err : "no answer in time");
		tr_res_free(&r);
		return RC_FAIL;
	}
	for (int i = 0; i < SU_N; i++)
		s->set[i] = -1;
	for (char *l = (char *)r.out.p; l && *l;) {
		char *e = strchr(l, '\n');
		if (e)
			*e = 0;
		char key[64];
		int n = 0;
		if (l[0] && l[1] == ' ' && sscanf(l + 2, "%63s %n", key, &n) == 1) {
			for (int i = 0; i < SU_N; i++) {
				bool me = su_items[i].uci ? !strcmp(key, su_items[i].uci) : !strcmp(key, su_items[i].key);
				if (!me)
					continue;
				if (l[0] == 'S')
					s->set[i] = l[2 + n] == '1';
				else if (l[0] == 'V') {
					char *val = l + 2 + n;
					size_t vl = strlen(val);
					while (vl && val[vl - 1] == ' ')
						val[--vl] = 0;
					free(s->value[i]);
					s->value[i] = xstrdup(val);
				}
			}
		}
		l = e ? e + 1 : NULL;
	}
	buf_wipe(&r.out);
	tr_res_free(&r);
	models_read(t, s);
	return RC_OK;
}

void su_state_json(const struct su_state *s, struct buf *out)
{
	static char doc[65536];
	strbuf sb;
	sb_init(&sb, doc, sizeof doc);
	sb_puts(&sb, "{\"settings\":{");
	for (int i = 0; i < SU_N; i++) {
		if (i)
			sb_putc(&sb, ',');
		omng_json_key(&sb, su_items[i].key);
		sb_puts(&sb, "{\"set\":");
		sb_puts(&sb, s->set[i] < 0 ? "null" : s->set[i] ? "true" : "false");
		sb_puts(&sb, ",\"private\":");
		omng_json_bool(&sb, su_items[i].priv);
		sb_puts(&sb, ",\"option\":");
		if (su_items[i].uci)
			omng_json_str(&sb, su_items[i].uci);
		else
			sb_puts(&sb, "null");
		if (s->value[i]) {
			sb_puts(&sb, ",\"value\":");
			omng_json_str(&sb, s->value[i]);
		}
		sb_puts(&sb, "}");
	}
	sb_puts(&sb, "},\"models\":");
	sb_putn(&sb, buf_str(&s->models), (u32)s->models.n);
	sb_puts(&sb, ",\"models_known\":");
	omng_json_bool(&sb, s->models_known);
	sb_puts(&sb, "}");
	buf_reset(out);
	buf_add(out, doc, sb_ok(&sb) ? sb.len : 0);
}

/* ---------------------------------------------------------------------------------------------------- the apply */
/* a key_check message with the values of private items replaced, so that no identity value reaches a message */
static void masked(const char *msg, const struct su_values *v, char *out, size_t cap)
{
	struct buf b = { 0 };
	buf_adds(&b, msg);
	for (int i = 0; i < SU_N; i++) {
		if (!su_items[i].priv || !v->given[i] || !v->v[i][0])
			continue;
		const char *val = v->v[i];
		size_t vl = strlen(val);
		struct buf o = { 0 };
		for (const char *p = buf_str(&b); *p;) {
			const char *h = strstr(p, val);
			if (!h) {
				buf_adds(&o, p);
				break;
			}
			buf_add(&o, p, (size_t)(h - p));
			buf_adds(&o, "(the value given)");
			p = h + vl;
		}
		buf_wipe(&b);
		b = o;
	}
	snprintf(out, cap, "%s", buf_str(&b));
	buf_wipe(&b);
}

static bool is_network(int i)
{
	return su_items[i].uci && !strncmp(su_items[i].uci, "network.", 8);
}

/* the new address of the connection: the old one with its host replaced (its port kept); a simulated module stays where it is */
static void moved_address(const char *old, const char *host, char *out, size_t cap)
{
	if (!strncmp(old, "sim:", 4)) {
		snprintf(out, cap, "%s", old);
		return;
	}
	const char *c = strrchr(old, ':');
	if (c && old[0] != '[' && strchr(old, ':') == c)
		snprintf(out, cap, "%s%s", host, c);
	else
		snprintf(out, cap, "%s", host);
}

static void list_of(const char *v, char *out, size_t cap)
{
	/* the list as `uci get` prints it: its entries joined by one blank */
	out[0] = 0;
	char *d = xstrdup(v);
	size_t o = 0;
	for (char *s = strtok(d, " ,"); s; s = strtok(NULL, " ,"))
		o += (size_t)snprintf(out + o, o < cap ? cap - o : 0, "%s%s", o ? " " : "", s);
	free(d);
}

/* from here on the module is written: false when the user stopped the run before (bar.h: no stop comes in once it is said) */
static bool may_write(char *err, size_t errlen)
{
	bar_phase(BAR_WRITING);
	if (!bar_stopping())
		return true;
	stopped_words(NULL, false, err, errlen);
	return false;
}

int su_apply(struct transport *t, const char *address, const char *login, const char *password, const struct su_values *v,
	     const struct progress *p, struct buf *result, char *err, size_t errlen)
{
	static struct su_state before, now;
	int rc = su_state_read(t, false, &before, err, errlen);
	if (rc)
		return rc;
	bool any = false, gpon = false, net = false;
	for (int i = 0; i < SU_N; i++)
		if (v->given[i]) {
			any = true;
			gpon |= su_items[i].uci && !strncmp(su_items[i].uci, "gpon.", 5);
			net |= is_network(i);
		}
	if (!any) {
		snprintf(err, errlen, "nothing to change");
		return RC_USAGE;
	}

	/* 1. the module's own check of every value, before anything is stored */
	struct buf in = { 0 };
	for (int i = 0; i < SU_N; i++)
		if (v->given[i] && v->v[i][0] && su_items[i].uci && i != SU_DNS)
			buf_printf(&in, "%s=%s\n", su_items[i].uci, v->v[i]);
	bool moved = v->given[SU_ADDRESS] && (!before.value[SU_ADDRESS] || strcmp(before.value[SU_ADDRESS], v->v[SU_ADDRESS]));
	if (in.n)
		bar_add("check", 1, "Checking the values");
	if (gpon || net)
		bar_add("store", 1, "Storing the settings");
	if (v->given[SU_ROOTPW])
		bar_add("password", 1, "Setting the module password");
	if (gpon || net)
		bar_add("apply", 1, "Applying the settings");
	bar_add("readback", 1, "Reading the settings back");
	if (moved)
		bar_add("move", 1, "Waiting for the module at %s", v->v[SU_ADDRESS]);
	bar_add("now", 1, "Reading what the module holds now");
	struct tr_res r;
	if (in.n) {
		bar_step("check");
		int k = tr_run(t, TR_PATH_SET "config_onu key_check", in.p, in.n, T_SU, &r);
		buf_wipe(&in);
		if (k || r.timed_out || (r.rc != 0 && r.rc != 1)) {
			snprintf(err, errlen, "the module's check of the values did not run (%s): nothing was stored",
				 k ? t->err : r.timed_out ? "no answer in time" : "it checked nothing");
			tr_res_free(&r);
			return RC_FAIL;
		}
		int ended = r.rc;
		/* each refusal by its setting (the pages name the field) and the check's reason, the values masked out of it */
		struct buf why = { 0 }, list = { 0 };
		for (char *l = (char *)r.out.p; l && *l;) {
			char *e = strchr(l, '\n');
			if (e)
				*e = 0;
			char *t1 = strchr(l, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
			if (t1 && t2 && (!strncmp(l, "refused\t", 8) || !strncmp(l, "unknown\t", 8))) {
				char m[600], opt[128], item[1400];
				masked(t2 + 1, v, m, sizeof m);
				snprintf(opt, sizeof opt, "%.*s", (int)(t2 - t1 - 1), t1 + 1);
				const char *key = NULL, *label = NULL;
				for (int i = 0; i < SU_N; i++)
					if (su_items[i].uci && !strcmp(su_items[i].uci, opt)) {
						key = su_items[i].key;
						label = su_items[i].label;
					}
				const char *rs = m;
				size_t ol = strlen(opt);
				if (!strncmp(rs, opt, ol) && !strncmp(rs + ol, ": ", 2))
					rs += ol + 2;
				if (!strncmp(rs, "\"(the value given)\" is ", 23))
					rs += 23;
				buf_printf(&why, "%s%s: %s", why.n ? "; " : "", label ? label : opt, rs);
				strbuf sb;
				sb_init(&sb, item, sizeof item);
				sb_puts(&sb, "{\"key\":");
				if (key)
					omng_json_str(&sb, key);
				else
					sb_puts(&sb, "null");
				sb_puts(&sb, ",\"option\":");
				omng_json_str(&sb, opt);
				sb_puts(&sb, ",\"reason\":");
				omng_json_str(&sb, m);
				sb_puts(&sb, "}");
				if (sb_ok(&sb))
					buf_printf(&list, "%s%.*s", list.n ? "," : "", (int)sb.len, item);
			}
			l = e ? e + 1 : NULL;
		}
		buf_wipe(&r.out);
		tr_res_free(&r);
		if (why.n) {
			snprintf(err, errlen, "the module refuses %s — nothing was stored", buf_str(&why));
			buf_reset(result);
			buf_printf(result, "{\"refused\":[%s]}", buf_str(&list));
			buf_free(&why);
			buf_free(&list);
			return RC_REFUSED;
		}
		buf_free(&list);
		if (ended) {
			/* a refusal always names its value: a check that ends with a code and names none did not run to its end */
			snprintf(err, errlen, "the module's own check of the values did not run (it ended with code %d and named no value): nothing was "
				 "stored", ended);
			buf_free(&why);
			return RC_FAIL;
		}
		progress_say(p, "  every value passes");
	}

	/* 2. store: one uci batch, its lines on standard input, committed */
	struct buf bt = { 0 };
	for (int i = 0; i < SU_N; i++) {
		if (!v->given[i] || !su_items[i].uci)
			continue;
		const char *o = su_items[i].uci;
		if (!v->v[i][0]) {
			if (before.set[i] == 1)
				buf_printf(&bt, "delete %s\n", o);
		} else if (i == SU_DNS) {
			if (before.set[i] == 1)
				buf_printf(&bt, "delete %s\n", o);
			char *d = xstrdup(v->v[i]);
			for (char *s = strtok(d, " ,"); s; s = strtok(NULL, " ,"))
				buf_printf(&bt, "add_list %s='%s'\n", o, s);
			free(d);
		} else
			buf_printf(&bt, "set %s='%s'\n", o, v->v[i]);
	}
	if (gpon)
		buf_adds(&bt, "commit gpon\n");
	if (net)
		buf_adds(&bt, "commit network\n");
	if (gpon || net) {
		if (!may_write(err, errlen)) {
			buf_wipe(&bt);
			return RC_FAIL;
		}
		bar_step("store");
		int k = tr_run(t, TR_PATH_SET "uci batch", bt.p, bt.n, T_SU, &r);
		buf_wipe(&bt);
		if (k || r.timed_out || r.rc != 0) {
			snprintf(err, errlen, "storing the settings failed (%s): what the module holds is unknown — run set-up again to read "
				 "its state", k ? t->err : r.timed_out ? "no answer in time" : "the module refused a line");
			tr_res_free(&r);
			return RC_FAIL;
		}
		tr_res_free(&r);
	}
	buf_wipe(&bt);

	/* 3. the root password, as the System page sets it */
	if (v->given[SU_ROOTPW]) {
		struct buf pw = { 0 };
		buf_printf(&pw, "%s\n%s\n", v->v[SU_ROOTPW], v->v[SU_ROOTPW]);
		if (!may_write(err, errlen)) {
			buf_wipe(&pw);
			return RC_FAIL;
		}
		bar_step("password");
		int k = tr_run(t, TR_PATH_SET "passwd root", pw.p, pw.n, T_SU, &r);
		buf_wipe(&pw);
		bool ok = !k && !r.timed_out && r.rc == 0;
		tr_res_free(&r);
		if (!ok) {
			snprintf(err, errlen, "the module password was not set%s", gpon || net ? "; the other settings are "
				 "stored but not yet applied — run set-up again" : "");
			return RC_FAIL;
		}
		/* root logs in with it from here on, also when a later step fails: the caller hears of it either way */
		if (!strcmp(login, "root"))
			password = v->v[SU_ROOTPW];
		buf_reset(result);
		buf_adds(result, "{\"password_set\":true}");
	}

	/* 4. apply: what Save & Apply runs */
	if (gpon || net) {
		bar_step("apply");
		int k = tr_run(t, TR_PATH_SET "config_onu reload", NULL, 0, T_RELOAD, &r);
		bool ok = !k && !r.timed_out && r.rc == 0;
		tr_res_free(&r);
		if (!ok)
			progress_say(p, "  applying did not end cleanly (%s): the settings are stored; the module applies them at "
				     "its next start at the latest", k ? t->err : r.timed_out ? "no answer in time" : "it failed");
	}

	/* 5. read back: each value compared on the module with the one sent */
	bar_phase(BAR_NO_PHASE);
	bar_step("readback");
	struct buf rb = { 0 };
	unsigned asked = 0;
	for (int i = 0; i < SU_N; i++) {
		if (!v->given[i] || !su_items[i].uci)
			continue;
		char want[1024];
		if (i == SU_DNS)
			list_of(v->v[i], want, sizeof want);
		else
			snprintf(want, sizeof want, "%s", v->v[i]);
		buf_printf(&rb, "%s\n%s\n", su_items[i].uci, want);
		asked++;
	}
	struct buf readback = { 0 };
	bool all_same = true;
	if (rb.n) {
		int k = tr_run(t, TR_PATH_SET "while IFS= read -r k && IFS= read -r v; do g=$(uci -q get \"$k\" 2>/dev/null); "
			       "if [ \"$g\" = \"$v\" ]; then echo \"$k same\"; else echo \"$k differs\"; fi; done", rb.p, rb.n, T_SU, &r);
		buf_wipe(&rb);
		if (k || r.timed_out || r.rc != 0) {
			all_same = false;
			buf_adds(&readback, "{}");
		} else {
			buf_adds(&readback, "{");
			bool first = true;
			unsigned answered = 0;
			for (char *l = (char *)r.out.p; l && *l;) {
				char *e = strchr(l, '\n');
				if (e)
					*e = 0;
				char key[64], what[16];
				if (sscanf(l, "%63s %15s", key, what) == 2) {
					buf_printf(&readback, "%s\"%s\":\"%s\"", first ? "" : ",", key, what);
					first = false;
					answered++;
					if (strcmp(what, "same"))
						all_same = false;
				}
				l = e ? e + 1 : NULL;
			}
			buf_adds(&readback, "}");
			if (answered != asked)              /* (a value nothing was said about was not read back) */
				all_same = false;
		}
		tr_res_free(&r);
	} else
		buf_adds(&readback, "{}");
	progress_say(p, all_same ? "read back: the module holds every value sent" : "read back: a value differs from the one sent");

	/* 6. the network: reloaded on the module by itself (a new address ends this connection) */
	char newaddr[300] = "";
	bool reconnected = false;
	if (net) {
		progress_say(p, "reloading the module's network");
		tr_run(t, TR_PATH_SET "(trap '' HUP; sleep 2; /etc/init.d/network reload) </dev/null >/dev/null 2>&1 &", NULL, 0, T_SU, &r);
		tr_res_free(&r);
	}
	if (moved) {
		moved_address(address, v->v[SU_ADDRESS], newaddr, sizeof newaddr);
		progress_say(p, "the module moves to %s: reconnecting there", v->v[SU_ADDRESS]);
		tr_close(t);
		bar_step("move");
		bar_wait(RECONNECT_S, 0);
		sleep_ms(4000);
		uint64_t dl = now_ms() + RECONNECT_S * 1000u;
		while (now_ms() < dl) {
			if (!tr_open(t, newaddr, login, password, 10000)) {
				reconnected = true;
				break;
			}
			tr_close(t);
			sleep_ms(3000);
		}
		if (!reconnected) {
			snprintf(err, errlen, "the settings are stored and applied, and the module moved to %s (netmask %s%s%s), where it did "
				 "not answer within %u s. Reach it from a computer on that network: give this computer an address in "
				 "the same subnet (or connect it where the router serves that subnet), then run: " PONF_NAME " detect %s",
				 v->v[SU_ADDRESS], v->given[SU_NETMASK] ? v->v[SU_NETMASK] : before.value[SU_NETMASK] ? before.value[SU_NETMASK] : "?",
				 v->given[SU_GATEWAY] && v->v[SU_GATEWAY][0] ? ", gateway " : "",
				 v->given[SU_GATEWAY] ? v->v[SU_GATEWAY] : "", RECONNECT_S, v->v[SU_ADDRESS]);
			buf_free(&readback);
			return RC_FAIL;
		}
		progress_say(p, "  the module answers at %s", newaddr);
	}

	/* 7. what the module presents now */
	bar_step("now");
	if (su_state_read(t, false, &now, err, errlen)) {
		buf_free(&readback);
		return RC_FAIL;
	}
	if (moved && (!now.value[SU_ADDRESS] || strcmp(now.value[SU_ADDRESS], v->v[SU_ADDRESS])))
		all_same = false;
	progress_say(p, "what the module presents now:");
	for (int i = 0; i < SU_N; i++)
		progress_say(p, "  %-24s %s", su_items[i].key, now.value[i] && now.set[i] == 1 ? now.value[i]
			     : now.set[i] == 1 ? "set" : now.set[i] == 0 ? "unset" : "unknown");
	struct buf bj = { 0 }, nj = { 0 };
	su_state_json(&before, &bj);
	su_state_json(&now, &nj);
	buf_reset(result);
	buf_adds(result, "{\"before\":");
	buf_add(result, bj.p, bj.n);
	buf_adds(result, ",\"changed\":[");
	bool first = true;
	for (int i = 0; i < SU_N; i++)
		if (v->given[i]) {
			buf_printf(result, "%s\"%s\"", first ? "" : ",", su_items[i].key);
			first = false;
		}
	buf_adds(result, "],\"readback\":");
	buf_add(result, readback.p, readback.n);
	buf_printf(result, ",\"password_set\":%s,\"all_same\":%s,\"moved\":%s,\"address\":", v->given[SU_ROOTPW] ? "true" : "false",
		   all_same ? "true" : "false", moved ? "true" : "false");
	if (moved)
		buf_printf(result, "\"%s\",\"reconnected\":%s", newaddr, reconnected ? "true" : "false");
	else
		buf_adds(result, "null");
	buf_adds(result, ",\"now\":");
	buf_add(result, nj.p, nj.n);
	buf_adds(result, "}");
	buf_free(&bj);
	buf_free(&nj);
	buf_free(&readback);
	if (!all_same) {
		snprintf(err, errlen, "One or more settings did not read back as sent. Check the marked items and apply them again.");
		return RC_FAIL;
	}
	return RC_OK;
}

int su_open(struct transport *t, const char *address, const char *login, const char *password, char *revision, size_t revcap,
	    char *err, size_t errlen)
{
	static struct facts f;
	struct buf pj = { 0 }, pt = { 0 };
	struct probe_view pv;
	int rc = engine_open(t, &f, address, login, password, &pj, &pt, &pv, err, errlen);
	buf_free(&pj);
	buf_free(&pt);
	facts_free(&f);
	if (rc)
		return rc;
	if (strcmp(pv.verdict, "peterpon")) {
		snprintf(err, errlen, "set-up is for a module that runs Peter-Pon; this one runs %s: nothing was written",
			 !strcmp(pv.family, "vendor_sdk") ? "the vendor's firmware or a community build of it" : !strcmp(pv.family, "openwrt")
			 ? "a community OpenWrt build" : "a firmware this program does not know");
		tr_close(t);
		return RC_REFUSED;
	}
	snprintf(revision, revcap, "%s", pv.revision);
	return RC_OK;
}

int engine_setup(const char *address, const char *login, const char *password, const struct su_values *v, bool show,
		 const struct progress *p, struct buf *result, char *err, size_t errlen)
{
	struct transport t;
	char rev[32];
	int rc = su_open(&t, address, login, password, rev, sizeof rev, err, errlen);
	if (rc)
		return rc;
	static struct su_state st;
	rc = su_state_read(&t, show, &st, err, errlen);
	if (rc) {
		if (bar_stopping())
			stopped_words(NULL, false, err, errlen);
		tr_close(&t);
		return rc;
	}
	struct buf sj = { 0 }, aj = { 0 };
	su_state_json(&st, &sj);
	su_state_free(&st);
	if (v)
		rc = su_apply(&t, address, login, password, v, p, &aj, err, errlen);
	if (rc && bar_stopping())
		stopped_words(NULL, false, err, errlen);
	tr_close(&t);
	buf_reset(result);
	buf_printf(result, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"setup\",\"revision\":\"%s\",\"state\":", rev);
	buf_add(result, sj.p, sj.n);
	if (v) {
		buf_adds(result, ",\"apply\":");
		if (aj.n)
			buf_add(result, aj.p, aj.n);
		else
			buf_adds(result, "null");
	}
	buf_adds(result, "}\n");
	buf_free(&sj);
	buf_free(&aj);
	return rc;
}
