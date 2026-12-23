/* SPDX-License-Identifier: GPL-2.0-only */
/* cb_pure.c — see cb_pure.h. Every function names the shell construct it reproduces. */
#include "cb_pure.h"
#include "../../common/omng_host_lane.h"   /* THE host lane */
#include "str/str.h"
#include <string.h>
#include <stdio.h>

/* ------------------------------------------------------------------------------------------------- the CLI text */
bool cb_is_ifs(char ch)
{
	return ch == ' ' || ch == '\t' || ch == '\n';
}

void cb_cmd_init(struct cb_cmd *c, u32 bound)
{
	gpon_join_init(&c->j, c->s, CB_CMD_CAP, bound);
}

void cb_word(struct cb_cmd *c, const char *w)
{
	gpon_join_word(&c->j, w, (u32)strlen(w));
}

void cb_split(struct cb_cmd *c, const char *v)
{
	if (!v) return;
	for (const char *p = v; *p;) {
		while (*p && cb_is_ifs(*p)) p++;
		if (!*p) break;
		const char *e = p;
		while (*e && !cb_is_ifs(*e)) e++;
		gpon_join_word(&c->j, p, (u32)(e - p));
		p = e;
	}
}

void cb_cmd_shown(const struct cb_cmd *c, char *out, size_t cap)
{
	if (!cap) return;
	size_t n = c->j.len ? c->j.len - 1u : 0;  /* the joined words, without the join's last space */
	if (n >= cap) n = cap - 1;
	memcpy(out, c->s, n);
	out[n] = 0;
}

/* ------------------------------------------------------------------------------------------------- shell rules */
void cb_echo(const char *v, char *out, size_t cap)
{
	size_t o = 0;
	if (!cap) return;
	out[0] = 0;
	if (!v) return;
	for (const char *p = v; *p;) {
		while (*p && cb_is_ifs(*p)) p++;
		if (!*p) break;
		const char *e = p;
		while (*e && !cb_is_ifs(*e)) e++;
		if (o && o + 1 < cap) out[o++] = ' ';
		for (; p < e && o + 1 < cap; p++) out[o++] = *p;
		p = e;
	}
	out[o] = 0;
}

void cb_strip_nl(char *s)
{
	size_t n = strlen(s);
	while (n && s[n - 1] == '\n') s[--n] = 0;
}

/* `cut -d= -f2` of ONE line [l, l+n): field 2, or the whole line when it holds no '=' (cut without -s) */
static size_t cut_f2_line(const char *l, size_t n, char *out, size_t cap)
{
	const char *eq = memchr(l, '=', n);
	const char *b = l, *e = l + n;
	if (eq) {
		b = eq + 1;
		const char *eq2 = memchr(b, '=', (size_t)(e - b));
		if (eq2) e = eq2;
	}
	size_t k = (size_t)(e - b);
	if (k >= cap) k = cap ? cap - 1 : 0;
	memcpy(out, b, k);
	return k;
}

void cb_cut_f2(const char *text, char *out, size_t cap)
{
	if (!cap) return;
	out[0] = 0;
	if (!text) return;
	if (!strchr(text, '\n')) {
		out[cut_f2_line(text, strlen(text), out, cap)] = 0;
		return;
	}
	/* printf '%s\n' "$2" | cut -f2 -d= : every line, joined by newlines; $(…) strips the trailing ones */
	size_t o = 0;
	for (const char *p = text;;) {
		const char *nl = strchr(p, '\n');
		size_t n = nl ? (size_t)(nl - p) : strlen(p);
		o += cut_f2_line(p, n, out + o, cap - o);
		if (o + 1 < cap) out[o++] = '\n';
		if (!nl) break;
		p = nl + 1;
	}
	out[o < cap ? o : cap - 1] = 0;
	cb_strip_nl(out);
}

void cb_read_line(const char *text, char *out, size_t cap)
{
	if (!cap) return;
	out[0] = 0;
	if (!text) return;
	const char *b = text;
	while (*b == ' ' || *b == '\t') b++;
	const char *e = strchr(b, '\n');
	if (!e) e = b + strlen(b);
	while (e > b && (e[-1] == ' ' || e[-1] == '\t')) e--;
	size_t n = (size_t)(e - b);
	if (n >= cap) n = cap - 1;
	memcpy(out, b, n);
	out[n] = 0;
}

void cb_last_line(const char *text, char *out, size_t cap)
{
	if (!cap) return;
	const char *nl = text ? strrchr(text, '\n') : NULL;
	strlcpy(out, nl ? nl + 1 : (text ? text : ""), cap);
}

static bool word_char(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

bool cb_grep_w(const char *text, const char *word)
{
	size_t wl = strlen(word);
	if (!text || !wl) return false;
	for (const char *p = strstr(text, word); p; p = strstr(p + 1, word)) {
		bool before = p > text && word_char(p[-1]);
		bool after = word_char(p[wl]);
		if (!before && !after) return true;
	}
	return false;
}

const char *cb_or_default(const char *v, const char *def)
{
	return v && v[0] ? v : def;
}

/* ------------------------------------------------------------------------------------------------- lib/falcon.sh */
/* awk -F '[ \t]+:[ \t]': the end of the first separator at or after p (NULL = none), its start in *start */
static const char *fs_machine(const char *p, const char *end, const char **start)
{
	for (const char *s = p; s < end; s++) {
		if (*s != ' ' && *s != '\t') continue;
		const char *q = s;
		while (q < end && (*q == ' ' || *q == '\t')) q++;
		if (q + 1 < end && *q == ':' && (q[1] == ' ' || q[1] == '\t')) {
			*start = s;
			return q + 2;
		}
	}
	return NULL;
}

void cb_board_name(const char *cmdline, const char *cpuinfo, const char *dtmodel, char *out, size_t cap)
{
	static char machine[512], first[128];
	size_t o = 0;
	if (!cap) return;
	out[0] = 0;
	/* name=$(awk 'BEGIN{RS=" ";FS="="} /boardname/ {print $2}' /proc/cmdline) */
	for (const char *p = cmdline; p;) {
		const char *sp = strchr(p, ' ');
		size_t n = sp ? (size_t)(sp - p) : strlen(p);
		bool hit = false;
		for (size_t i = 0; i + 9 <= n && !hit; i++) hit = !memcmp(p + i, "boardname", 9);
		if (hit) {
			const char *eq = memchr(p, '=', n), *e = p + n;
			if (eq) {
				const char *b = eq + 1, *eq2 = memchr(b, '=', (size_t)(e - b));
				if (eq2) e = eq2;
				for (; b < e && o + 1 < cap; b++) out[o++] = *b;
			}
			if (o + 1 < cap) out[o++] = '\n';
		}
		p = sp ? sp + 1 : NULL;
	}
	out[o] = 0;
	cb_strip_nl(out);
	if (out[0]) return;
	/* machine=$(awk 'BEGIN{FS="[ \t]+:[ \t]"} /machine/ {print $2}' /proc/cpuinfo) */
	o = 0;
	machine[0] = 0;
	for (const char *l = cpuinfo; l && *l;) {
		const char *nl = strchr(l, '\n'), *end = nl ? nl : l + strlen(l);
		bool hit = false;
		for (const char *s = l; s + 7 <= end && !hit; s++) hit = !memcmp(s, "machine", 7);
		if (hit) {
			const char *st, *b = fs_machine(l, end, &st), *e = end;
			if (b) {
				const char *st2;
				if (fs_machine(b, end, &st2)) e = st2;
				for (; b < e && o + 1 < sizeof machine; b++) machine[o++] = *b;
			}
			if (o + 1 < sizeof machine) machine[o++] = '\n';
		}
		l = nl ? nl + 1 : NULL;
	}
	machine[o] = 0;
	cb_strip_nl(machine);
	if (!machine[0] && dtmodel) {               /* [ -e /proc/device-tree/model ] && machine=$(cat …) */
		strlcpy(machine, dtmodel, sizeof machine);
		cb_strip_nl(machine);
	}
	/* name=$(echo $machine | awk '{print tolower($1);}') */
	cb_echo(machine, first, sizeof first);
	char *sp = strchr(first, ' ');
	if (sp) *sp = 0;
	for (char *c = first; *c; c++)
		if (*c >= 'A' && *c <= 'Z') *c = (char)(*c - 'A' + 'a');
	if (str_eq(first, "mdu")) strlcpy(out, "MDU", cap);
	else if (str_eq(first, "sfp")) strlcpy(out, "SFP", cap);
	else strlcpy(out, first, cap);
}

bool cb_board_is_sfp(const char *name)
{
	return str_eq(name, "SFP") || (str_startswith(name, "easy98035") && !str_eq(name, "easy98035synce1588"));
}

const char *cb_estop(const char *v)
{
	return str_eq(v, "1") ? "1" : "0";
}

void cb_olt_type(const char *file, const char *env_v, const char *uci_v, char *out, size_t cap)
{
	char t[16];
	if (file) {
		cb_read_line(file, t, sizeof t);
		if (str_eq(t, "0") || str_eq(t, "1") || str_eq(t, "2")) {
			strlcpy(out, t, cap);
			return;
		}
	}
	if (env_v && env_v[0]) strlcpy(out, env_v, cap);
	else strlcpy(out, cb_or_default(uci_v, "0"), cap);
}

const char *cb_password_pick(const char *env_v, const char *uci_v)
{
	return env_v && env_v[0] ? env_v : (uci_v ? uci_v : "");
}

/* field k (1-based) of s split on ':' (awk FS=":"; a missing field is "") */
static void colon_field(const char *s, int k, char *out, size_t cap)
{
	const char *p = s;
	for (int i = 1; i < k && p; i++) {
		p = strchr(p, ':');
		if (p) p++;
	}
	out[0] = 0;
	if (!p) return;
	const char *e = strchr(p, ':');
	size_t n = e ? (size_t)(e - p) : strlen(p);
	if (n >= cap) n = cap - 1;
	memcpy(out, p, n);
	out[n] = 0;
}

void cb_serial_from_ethaddr(const char *ethaddr, char *out, size_t cap)
{
	char e[256], f[64];
	cb_echo(ethaddr, e, sizeof e);
	strlcpy(out, "SPTC", cap);
	for (int k = 3; k <= 6; k++) {
		colon_field(e, k, f, sizeof f);
		strlcat(out, f, cap);
	}
}

/* ------------------------------------------------------------------------------------------------- argument lists */
void cb_gtccs(struct cb_cmd *c, const char *const opt[7], const char *estop, const char *password)
{
	cb_word(c, "gtccs");
	cb_word(c, "3600000");
	cb_word(c, "5");
	cb_word(c, "9");
	cb_word(c, "10");
	for (int i = 0; i < 7; i++) cb_split(c, opt[i]);
	cb_split(c, estop);
	cb_split(c, password);
}

void cb_gtci(struct cb_cmd *c, const char *const v[8])
{
	cb_word(c, "gtci");
	for (int i = 0; i < 8; i++) cb_split(c, v[i]);
}

void cb_psmcs(struct cb_cmd *c, const char *psm_mode)
{
	cb_word(c, "psmcs");
	cb_split(c, psm_mode);
	for (int i = 0; i < 9; i++) cb_word(c, "0");
}

void cb_gpei(struct cb_cmd *c, const char *fw, const char *const uni[4], const char *pe, const char *olt)
{
	cb_word(c, "gpei");
	cb_split(c, fw);
	cb_split(c, "1 1 1");
	for (int r = 0; r < 2; r++)
		for (int i = 0; i < 4; i++) cb_split(c, uni[i]);
	cb_split(c, "1 1 0");
	cb_split(c, pe);
	cb_split(c, "0 0");
	cb_split(c, olt);
}

void cb_lanpcs(struct cb_cmd *c, const char *port, const char *lanpe, const char *phy, const char *mux, const char *mode,
	       const char *clk, const char *aneg)
{
	cb_word(c, "lanpcs");
	cb_split(c, port);
	cb_split(c, lanpe);
	cb_split(c, phy);
	cb_split(c, mux);
	cb_split(c, mode);
	cb_split(c, clk);
	cb_word(c, "1518");
	cb_word(c, "1");
	cb_split(c, aneg);
	cb_word(c, "0");                        /* $invtx */
	cb_word(c, "0");                        /* $invrx */
}
void cb_lanpcs_host(struct cb_cmd *c, int host_link, bool us_pause, const char *clk)
{
	const struct omng_host_lane *l = omng_host_lane(host_link, us_pause);
	cb_lanpcs(c, "0", "0", "-1", l->mux_words, l->mode_words, clk, l->aneg_words);
}

/* ------------------------------------------------------------------------------------------------- the wrappers' rules */
static void first_word(const char *reply, char *out, size_t cap)
{
	size_t n = 0;
	if (reply)
		while (reply[n] && reply[n] != ' ') n++;     /* ${result%% *} */
	if (n >= cap) n = cap - 1;
	memcpy(out, reply ? reply : "", n);
	out[n] = 0;
}

bool cb_onu_failed(const char *reply)
{
	char st[64];
	first_word(reply, st, sizeof st);
	return !str_eq(st, "errorcode=0");
}

bool cb_optic_failed(const char *reply)
{
	static char st[4096], line[4096];
	first_word(reply, st, sizeof st);
	const char *l = st;
	bool slow = st[0] == '-';
	for (const char *p = st; *p && !slow; p++)
		slow = *p == '\t' || *p == '\n' || *p == '*' || *p == '?' || *p == '[' || *p == '\\';
	if (slow) {                              /* `echo $status | cut -d= -f1` / `-f2` */
		cb_echo(st, line, sizeof line);
		l = line;
	}
	const char *eq = strchr(l, '=');
	if (!eq) return str_eq(l, "errorcode");  /* key = val = the word (cut's rule): "errorcode" != "0" */
	if ((size_t)(eq - l) != 9 || memcmp(l, "errorcode", 9)) return false;
	const char *v = eq + 1, *e = strchr(v, '=');
	size_t n = e ? (size_t)(e - v) : strlen(v);
	return !(n == 1 && v[0] == '0');
}

/* ------------------------------------------------------------------------------------------------- lct.sh `ip=` */
void cb_ip_fields(const char *ip, char *a, char *gw, char *nm, size_t cap)
{
	char e[512];
	cb_echo(ip, e, sizeof e);
	colon_field(e, 1, a, cap);
	colon_field(e, 3, gw, cap);
	colon_field(e, 4, nm, cap);
}

void cb_ip4(const char *v, u32 lim, char *out, size_t cap)
{
	char e[128];
	out[0] = 0;
	cb_echo(v, e, sizeof e);
	const char *p = e;
	for (int f = 0; f < 4; f++) {
		u32 x = 0, d = 0;
		while (*p >= '0' && *p <= '9') {
			x = x * 10u + (u32)(*p - '0');
			p++;
			d++;
			if (d > 3) return;
		}
		if (!d || x >= lim) return;
		if (f < 3) {
			if (*p != '.') return;
			p++;
		}
	}
	if (*p) return;
	strlcpy(out, e, cap);
}

/* ------------------------------------------------------------------------------------------------- the plan */
const struct cb_step CB_PLAN[] = {
	{ "A", CB_EARLY, "agent", "agent journal", 0, 0, NULL, 120 },
	{ "U", CB_EARLY, "unaligned", "unaligned_action.sh", 0, 0, NULL, 30 },
	{ "E0", CB_EARLY, "eeprom_early", "sfp_eeprom_early", 0, 0, NULL, 300 },
	{ "M", CB_EARLY, "model", "stick_id --write-model", 0, 0, NULL, 60 },
	/* The laser before everything that does not feed it: its calibration in the driver takes over three seconds from step O on
	 * and the PON line waits for its end, so what else the start-up does runs beside it. T right behind O: the driver reads
	 * the host's TX_DISABLE pin when that calibration ends and it switches the laser on. */
	{ "R", CB_OPTIC, "recover_goi", "recover_goi.sh", 0, 0, NULL, 300 },
	{ "O", CB_OPTIC, "optic", "optic.sh", CB_NEED_OPTIC, 0, NULL, 600 },
	{ "T", CB_OPTIC, "tx_pins", "pin_cfg.sh (the TX pins)", 0, 0, NULL, 120 },
	{ "I", CB_CHAIN, "init", "config_onu (start)", 0, CB_NEED_ONU, NULL, 600 },
	{ "N", CB_CHAIN, "onu", "onu.sh", 0, 0, "O", 1200 },
	{ "P", CB_LAN, "pins", "pin_cfg.sh (the LOS pin)", 0, 0, NULL, 120 },
	{ "L", CB_LAN, "lan", "lan.sh", 0, 0, NULL, 300 },
	{ "C", CB_LAN, "lct", "lct.sh", 0, 0, NULL, 120 },
	{ "H", CB_LAN, "host_pin", "lan_link_mode", 0, 0, NULL, 60 },
	/* after omcid's start: nothing here reaches a driver, and netifd runs by then */
	{ "D", CB_LCT, "lct_addr", "lct.sh (the address)", 0, 0, NULL, 600 },
	{ "B", CB_OCAL, "ocal_env", "load_ocal.sh (service_started)", 0, 0, NULL, 120 },
};
const u32 CB_NPLAN = sizeof CB_PLAN / sizeof CB_PLAN[0];
_Static_assert(sizeof CB_PLAN / sizeof CB_PLAN[0] <= CB_NPLAN_MAX, "CB_NPLAN_MAX");

static const char *const STAGE[CB_NSTAGE] = { "early", "optic", "chain", "lan", "lct", "ocal" };
static const char *const RES[CB_R_N] = { "ok", "failed", "crashed", "timeout", "skipped" };

const char *cb_res_name(int r)
{
	return r >= 0 && r < CB_R_N ? RES[r] : "?";
}

const char *cb_stage_name(enum cb_stage s)
{
	return (unsigned)s < CB_NSTAGE ? STAGE[s] : "?";
}

int cb_stage_parse(const char *s)
{
	for (int i = 0; i < CB_NSTAGE; i++)
		if (str_eq(s, STAGE[i])) return i;
	return -1;
}

u32 cb_stage_bound(enum cb_stage s)
{
	u32 b = 60;
	for (u32 i = 0; i < CB_NPLAN; i++)
		if (CB_PLAN[i].stage == s) b += CB_PLAN[i].bound_s;
	return b;
}

void cb_plan_text(char *out, size_t cap)
{
	size_t o = 0;
	if (!cap) return;
	out[0] = 0;
	for (u32 i = 0; i < CB_NPLAN; i++) {
		const struct cb_step *s = &CB_PLAN[i];
		int n = snprintf(out + o, cap - o, "%s %s %s %s\n", cb_stage_name(s->stage), s->id, s->name, s->replaces);
		if (n < 0 || (size_t)n >= cap - o) break;
		o += (size_t)n;
	}
}

u32 cb_stage_run(enum cb_stage st, const struct cb_ops *ops, void *ctx, int *res)
{
	unsigned asked = 0, met = 0;
	int r[CB_NPLAN_MAX];
	u32 bad = 0;
	for (u32 i = 0; i < CB_NPLAN; i++) {
		const struct cb_step *s = &CB_PLAN[i];
		r[i] = CB_R_SKIPPED;
		if (s->stage != st) continue;
		unsigned miss = 0, want = s->needs | s->waits;
		for (unsigned b = 1; b && b <= want; b <<= 1) {
			if (!(want & b)) continue;
			if (!(asked & b)) {
				asked |= b;
				if (ops->ready(b, ctx)) met |= b;
			}
			if ((s->needs & b) && !(met & b)) miss |= b;
		}
		const char *dep = NULL;
		for (u32 j = 0; s->after && j < i; j++) {
			if (!str_eq(CB_PLAN[j].id, s->after)) continue;
			int was = CB_PLAN[j].stage == st ? r[j] : ops->earlier(s->after, ctx);
			if (was == CB_R_SKIPPED || was == CB_R_TIMEOUT) dep = CB_PLAN[j].id;
		}
		if (miss || dep) {
			ops->skipped(s, miss, dep, ctx);
			r[i] = CB_R_SKIPPED;
		} else {
			r[i] = ops->run(s, ctx);
		}
		if (r[i] != CB_R_OK) bad++;
	}
	if (res)
		for (u32 i = 0; i < CB_NPLAN; i++) res[i] = r[i];
	return bad;
}

bool cb_wait(bool (*ready)(void *arg), void *arg, u32 bound_ms, u32 step_ms, u64 (*now)(void), void (*nap)(u32 ms))
{
	u64 t0 = now();
	for (;;) {
		if (ready(arg)) return true;
		u64 el = now() - t0;
		if (el >= bound_ms) return false;
		u64 rem = bound_ms - el;
		nap(step_ms && step_ms < rem ? step_ms : (u32)rem);
	}
}

int cb_shell_rc(int st)
{
	if (st < 0) return 128 + 9;                 /* a child stopped at its time-out (TERM, then KILL) */
	return (st & 0x7f) ? 128 + (st & 0x7f) : (st >> 8) & 0xff;
}

int cb_boot_allowed(enum cb_stage s, bool at_boot, bool force)
{
	(void)s;
	return at_boot || force ? 0 : 2;
}
