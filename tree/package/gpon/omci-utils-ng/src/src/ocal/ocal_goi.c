/* SPDX-License-Identifier: GPL-2.0-only */
#include "ocal.h"
#include "omng_board.h"
#include "io/io.h"
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

void og_err(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	oc_vout(stderr, fmt, ap);
	va_end(ap);
}

static u32 og_hash(const char *s)
{
	u32 h = 0x811c9dc5u;
	const signed char *p = (const signed char *)s;
	while (*p) {
		h *= 0x01000193u;
		p++;
		h ^= (u32)(s32)*p;
	}
	return h % OG_NB;
}

static int og_put(struct og_tab *t, const char *key, const char *val, bool ordered)
{
	struct og_ent **head = &t->b[ordered ? 0 : og_hash(key)];
	for (struct og_ent *e = *head; e; e = e->next) {
		if (strcmp(e->key, key) == 0) {
			char *v = strdup(val);
			if (!v) return -1;
			free(e->val);
			e->val = v;
			return 0;
		}
	}
	struct og_ent *e = malloc(sizeof *e);
	if (!e) return -1;
	e->key = strdup(key);
	e->val = strdup(val);
	if (!e->key || !e->val) {
		free(e->key); free(e->val); free(e);
		return -1;
	}
	e->next = *head;
	*head = e;
	return 0;
}

const char *og_get(const struct og_tab *t, const char *key)
{
	for (const struct og_ent *e = t->b[og_hash(key)]; e; e = e->next)
		if (strcmp(e->key, key) == 0) return e->val;
	return 0;
}

void og_free(struct og_tab *t)
{
	for (u32 i = 0; i < OG_NB; i++) {
		struct og_ent *e = t->b[i];
		while (e) {
			struct og_ent *n = e->next;
			free(e->key); free(e->val); free(e);
			e = n;
		}
		t->b[i] = 0;
	}
}

static const char *const OG_CFG[] = {
	"config \"goi\" \"%63[^\"]", "config 'goi' '%63[^']", "config goi \"%63[^\"]", "config goi '%63[^']", "config goi %63s",
};
static const char *const OG_OPT[] = {
	" option \"%63[^\"]\" \"%63[^\"]", " option %63s \"%63[^\"]", " option '%63[^']' '%63[^']", " option %63s '%63[^']",
	" option %63s %63s",
};

int og_parse(const char *path, struct og_tab *t, bool ordered)
{
	FILE *f = fopen(path, "re");
	if (!f) return -1;
	char sect[64] = "", line[512], a[64], b[64], key[512];
	int n = 0;
	while (fgets(line, sizeof line, f)) {
		n++;
		if (sscanf(line, " # %1s", a) == 1) continue;
		if (strlen(line) == 1 && line[0] == '\n') continue;
		bool done = false;
		for (u32 i = 0; i < sizeof OG_CFG / sizeof OG_CFG[0] && !done; i++)
			if (sscanf(line, OG_CFG[i], sect) == 1) done = true;
		for (u32 i = 0; i < sizeof OG_OPT / sizeof OG_OPT[0] && !done; i++) {
			if (sscanf(line, OG_OPT[i], a, b) == 2) {
				snprintf(key, sizeof key, "%s.%s", sect, a);
				if (og_put(t, key, b, ordered) != 0) { fclose(f); return -1; }
				done = true;
			}
		}
		if (!done) og_err("%s: ignoring line %d '%s'\n", path, n, line);
	}
	fclose(f);
	return 0;
}

/* the board's own goi_defaults values (src/common/omng_board.h) over the file's, before goi_config: config_apply's
 * rule (optic_cal.c cal_load_inputs) for ocal's loader too — and its sanitizer's legacy V0K_Tref rewrite only where the board's
 * optic CLI has it */
static int og_board_defaults(struct og_tab *t)
{
	const struct omng_board_row *b = omng_board_get(NULL, NULL);
	char key[160];
	for (u32 i = 0; i < b->ngoi; i++) {
		snprintf(key, sizeof key, "%s.%s", b->goi[i].section, b->goi[i].key);
		if (og_put(t, key, b->goi[i].value, false) != 0) return -1;
	}
	return 0;
}

int og_load(struct og_tab *t, int flag)
{
	memset(t, 0, sizeof *t);
	if (flag == 1 && (og_parse(OG_DEFAULTS, t, false) != 0 || og_board_defaults(t) != 0)) {
		og_err("Can't read default GOI config from '%s'\n", OG_DEFAULTS);
		return -1;
	}
	if (og_parse(OG_CONFIG, t, false) != 0) {
		og_err("Can't read GOI config from '%s'\n", OG_CONFIG);
		if (flag == 0) return -1;
	}
	if (flag != 1) return 0;
	char age[512] = "";
	FILE *f = fopen("/etc/optic/goi_age", "re");
	if (f) {
		/* the vendor's "%[^\n]31s" puts the whole first line into a 32-byte buffer (a longer one overruns its stack);
		 * ours reads it whole into a buffer that holds any line the loader itself could */
		if (fscanf(f, "%511[^\n]", age) != 1) age[0] = 0;
		fclose(f);
	}
	if (!age[0]) {
		og_err("Can't read laser age, assuming 0\n");
		strcpy(age, "0");
	}
	return og_put(t, "LaserAge", age, false) != 0;
}

char *og_load_get(const char *key)
{
	struct og_tab t;
	int r = og_load(&t, 1);
	if (r != 0) {
		og_err("goi_config_load error %d\n", r);
		og_free(&t);
		return 0;
	}
	const char *v = og_get(&t, key);
	char *d = v ? strdup(v) : 0;
	og_free(&t);
	return d;
}

/* ======================================================================= the engine's first phase ===== */
void og_out(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	oc_vout(stdout, fmt, ap);
	va_end(ap);
}

static bool og_getd(const struct og_tab *t, const char *key, double *d)
{
	const char *v = og_get(t, key);
	if (!v) return false;
	*d = strtod(v, 0);
	return true;
}

static void og_del(struct og_tab *t, const char *key)
{
	struct og_ent **pp = &t->b[og_hash(key)];
	for (struct og_ent *e = *pp; e; pp = &e->next, e = e->next) {
		if (strcmp(e->key, key) == 0) {
			*pp = e->next;
			free(e->key); free(e->val); free(e);
			return;
		}
	}
}

static int og_version(const struct og_tab *t, u32 v[3])
{
	const char *s = og_get(t, "global.CalibrationTimestamp");
	if (!s || !*s) return -1;
	const char *p = strstr(s, "; OCAL V");
	if (p) return sscanf(p, "; OCAL V%u.%u.%u", &v[0], &v[1], &v[2]);
	p = strstr(s, "OCAL");
	if (p) return sscanf(p, "OCAL%u.%u.%u", &v[0], &v[1], &v[2]);
	return -1;
}

static const char *const OG_SECTIONS[] = {
	"global", "ranges", "temperature_tables", "dcdc_apd", "transmitter", "transmit_power", "monitor", "measurement",
	"omu", "bosa", "fcsi",
};

/* a whole table file put in place at once: the text written into memory (`*mf`, open_memstream), then the library's atomic
 * replace (a temporary beside it, renamed over it; the old file's mode kept). 0, or -1 with the old file whole. */
static int og_commit(const char *path, FILE *mf, char **mb, size_t *ml)
{
	int r = fclose(mf) == 0 && *mb ? io_replace_file(path, *mb, *ml, -1) : -1;
	free(*mb);
	*mb = 0;
	return r == 0 ? 0 : -1;
}

static int og_save(const struct og_tab *t)
{
	char *mb = 0;
	size_t ml = 0;
	FILE *f = open_memstream(&mb, &ml);
	if (!f) return -1;
	for (u32 s = 0; s < sizeof OG_SECTIONS / sizeof OG_SECTIONS[0]; s++) {
		const char *sec = OG_SECTIONS[s];
		size_t sl = strlen(sec);
		fprintf(f, "config 'goi' '%s'\n", sec);
		for (u32 b = 0; b < OG_NB; b++)
			for (const struct og_ent *e = t->b[b]; e; e = e->next)
				if (strlen(e->key) >= sl + 1 && memcmp(e->key, sec, sl) == 0 && e->key[sl] == '.')
					fprintf(f, "\toption '%s' '%s'\n", e->key + sl + 1, e->val);
		fputc('\n', f);
	}
	if (og_commit(OG_CONFIG, f, &mb, &ml) != 0) return -1;
	og_out("%s setting updated\n", OG_CONFIG);
	return 0;
}

static int og_vapd_write(u16 T, float v)
{
	static const char name[] = "goi_table_vapd_bd.csv";
	char pnew[64], ptmp[64];
	snprintf(pnew, sizeof pnew, "/etc/optic/%.32s", name);
	snprintf(ptmp, sizeof ptmp, "/etc/optic/temp_%.27s", name);
	FILE *in = fopen(pnew, "re");
	if (!in) {
		og_err("config table %s not found\n", ptmp);
		FILE *e = fopen(pnew, "we");                 /* the vendor's arm: the new table is left EMPTY */
		if (e) fclose(e);
		return -1;
	}
	char *mb = 0;
	size_t ml = 0;
	FILE *out = open_memstream(&mb, &ml);
	if (!out) {
		og_err("config table %s not found\n", pnew);
		fclose(in);
		return -1;
	}
	int r = 0, seen = 0;
	char buf[256], pre[256];
	while (fgets(buf, sizeof buf, in)) {
		size_t n = strcspn(buf, "#");
		if (n == 0) { fputs(buf, out); continue; }
		if (n >= 127) { og_err("read line too long\n"); r = -1; break; }
		memcpy(pre, buf, n);
		pre[n] = 0;
		if (seen || !strstr(pre, "Type=")) break;
		if (!strstr(pre, "VAPD_BD")) { og_err("table type: %s expect: %s\n", pre, "VAPD_BD"); r = -1; break; }
		fputs(buf, out);
		seen = 1;
	}
	char x[48];
	oc_f3(x, sizeof x, (double)v);
	fprintf(out, "%d;%s\n", T, x);
	fclose(in);
	if (og_commit(pnew, out, &mb, &ml) != 0) {
		og_err("config table %s not found\n", pnew);
		return -1;
	}
	return r;
}

static s32 og_fixd(double x)
{
	if (x != x) return signbit(x) ? (s32)0x80000000u : 0x7fffffff;
	if (x >= 2147483647.0) return 0x7fffffff;
	if (x <= -2147483648.0) return (s32)0x80000000u;
	return (s32)x;
}

int og_sanitize(bool *calibrated, int *ver_n, u32 ver[3])
{
	static const char *const CAL[] = {
		"monitor.Dcalref0_PL0", "monitor.Dcalref1_PL0", "monitor.Dcalref0_PL1", "monitor.Dcalref1_PL1",
		"monitor.Dcalref0_PL2", "monitor.Dcalref1_PL2", "monitor.Dref0_PL0", "monitor.Dref1_PL0",
		"monitor.Dref0_PL1", "monitor.Dref1_PL1", "monitor.Dref0_PL2", "monitor.Dref1_PL2",
	};
	static const struct { u16 v[3]; const char *key, *val; } VERDEF[] = {
		{ { 7, 0, 5 }, "monitor.TiaGain_PL0", "0" }, { { 7, 0, 5 }, "monitor.TiaGain_PL1", "1" },
		{ { 7, 0, 5 }, "monitor.TiaGain_PL2", "2" }, { { 7, 0, 5 }, "bosa.LoopMode", "1" },
		{ { 7, 0, 5 }, "fcsi.GVS", "0xFEA5" },
	};
	static const char *const NONZERO[] = {
		"measurement.Tscal_ref", "monitor.Dcalref0_PL0", "monitor.Dcalref1_PL0", "monitor.Dcalref0_PL1",
		"monitor.Dcalref1_PL1", "monitor.Dcalref0_PL2", "monitor.Dcalref1_PL2", "ranges.Overcurrent_Ibias_Thr",
		"ranges.Overcurrent_Imod_Thr", "ranges.Overcurrent_IbiasImod_Thr",
	};
	static const struct { const char *key; u16 lim; } LIMIT[] = {
		{ "ranges.Overcurrent_Ibias_Thr", 78 }, { "ranges.Overcurrent_Imod_Thr", 95 },
		{ "ranges.Overcurrent_IbiasImod_Thr", 173 },
	};
	static const struct { const char *nkey, *okey; } MOVED[] = {
		{ "dcdc_apd.VAPD_offset", "temperature_tables.VAPD_offset" },
		{ "dcdc_apd.VAPD_ext_inductivity", "temperature_tables.VAPD_ext_inductivity" },
		{ "dcdc_apd.VAPD_ext_supply", "temperature_tables.VAPD_ext_supply" },
		{ "dcdc_apd.VAPD_efficiency", "temperature_tables.VAPD_efficiency" },
		{ "dcdc_apd.VAPD_current_limit", "temperature_tables.VAPD_current_limit" },
	};
	struct og_tab t;
	double d, e;
	*calibrated = false;
	if (og_load(&t, 0) == 0) {
		for (u32 i = 0; i < sizeof CAL / sizeof CAL[0] && !*calibrated; i++)
			*calibrated = og_getd(&t, CAL[i], &d);
		u32 v[3] = { 0, 0, 0 };
		int vn = og_version(&t, v);
		u32 n = 0;
		if (!*calibrated) {
			og_out("%s is not yet calibrated\n", OG_CONFIG);
		} else {
			for (u32 i = 0; i < sizeof VERDEF / sizeof VERDEF[0]; i++) {
				if (og_getd(&t, VERDEF[i].key, &d)) continue;
				if (vn >= 3 && (VERDEF[i].v[0] < v[0] || VERDEF[i].v[1] < v[1] || VERDEF[i].v[2] < v[2])) continue;
				og_put(&t, VERDEF[i].key, VERDEF[i].val, false);
				og_out("%s updated to %s\n", VERDEF[i].key, VERDEF[i].val);
				n++;
			}
			if (n) og_out("%s calibration setting updated\n", OG_CONFIG);
		}
		if (og_getd(&t, "temperature_tables.Tref", &d) && og_getd(&t, "temperature_tables.VAPD_bd_ref", &e) &&
		    d >= 0.0 && d <= 1000.0) {
			const char *sc = og_get(&t, "temperature_tables.VAPD_scal_ref");
			char *scal = sc ? strdup(sc) : 0;
			if (og_vapd_write((u16)oc_fixuns(d), (float)e) == 0) {
				og_out("%s set up\n", "goi_table_vapd_bd.csv");
				n++;
				if (scal) {
					og_put(&t, "temperature_tables.VAPD_scal_ref_low", scal, false);
					og_put(&t, "temperature_tables.VAPD_scal_ref_high", scal, false);
				}
			} else {
				og_err("%s could not be written\n", "goi_table_vapd_bd.csv");
			}
			free(scal);
		}
		for (u32 i = 0; i < sizeof NONZERO / sizeof NONZERO[0]; i++) {
			if (!og_getd(&t, NONZERO[i], &d) || d != 0.0) continue;
			og_err("%s=0 is not allowed ..", NONZERO[i]);
			og_del(&t, NONZERO[i]);
			og_out("removed from %s\n", OG_CONFIG);
			n++;
		}
		if (omng_board_get(NULL, NULL)->goi_legacy_tref && !og_getd(&t, "measurement.V0K_Tref", &d)) {
			og_put(&t, "measurement.V0K_Tref", "1255", false);
			if (og_getd(&t, "measurement.Tscal_ref", &d) && d != 0.0) {
				char nv[64];
				snprintf(nv, sizeof nv, "%.12f", 321.0 / (321.0 / d + 55.0));
				og_put(&t, "measurement.Tscal_ref", nv, false);
			}
			n++;
		}
		for (u32 i = 0; i < sizeof CAL / sizeof CAL[0]; i++) {
			if (!og_getd(&t, CAL[i], &d)) continue;
			s16 q = (s16)og_fixd(1.0 * d);
			if ((double)q == d) continue;
			og_err("%s = %d is out of range (0xFFFF) ..", CAL[i], q);
			og_del(&t, CAL[i]);
			og_out("removed from %s\n", OG_CONFIG);
			n++;
		}
		for (u32 i = 0; i < sizeof LIMIT / sizeof LIMIT[0]; i++) {
			if (!og_getd(&t, LIMIT[i].key, &d) || !(d > (double)LIMIT[i].lim)) continue;
			og_err("%s = %s is out of range (> %d) ..", LIMIT[i].key, og_get(&t, LIMIT[i].key), LIMIT[i].lim);
			og_del(&t, LIMIT[i].key);
			og_out("removed from %s\n", OG_CONFIG);
			n++;
		}
		if (n && og_save(&t) != 0) og_err("Can't save GOI config to '%s'\n", OG_CONFIG);
	}
	og_free(&t);
	int r = og_load(&t, 1);
	if (r != 0) {
		og_err("goi_config_load error %d\n", r);
		og_free(&t);
		return -2;
	}
	u32 n = 0;
	struct og_tab cfg;
	bool old_wins = omng_board_get(NULL, NULL)->goi_dcdc_old_place && og_load(&cfg, 0) == 0;
	for (u32 i = 0; i < sizeof MOVED / sizeof MOVED[0]; i++) {
		const char *v = og_get(&t, MOVED[i].okey);
		if (og_getd(&t, MOVED[i].nkey, &d) && !(old_wins && v && !og_get(&cfg, MOVED[i].nkey))) continue;
		if (!v) continue;
		og_put(&t, MOVED[i].nkey, v, false);
		og_del(&t, MOVED[i].okey);
		og_err("%s moved to %s\n", MOVED[i].okey, MOVED[i].nkey);
		n++;
	}
	if (omng_board_get(NULL, NULL)->goi_dcdc_old_place) og_free(&cfg);
	if (!og_getd(&t, "dcdc_apd.VAPD_enable", &d)) {
		og_put(&t, "dcdc_apd.VAPD_enable", "1", false);
		og_err("%s set to %s\n", "dcdc_apd.VAPD_enable", "1");
		n++;
	}
	if (n && og_save(&t) != 0) og_err("Can't save GOI config to '%s'\n", OG_CONFIG);
	*ver_n = og_version(&t, ver);
	og_free(&t);
	return 0;
}
