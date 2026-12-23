/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_sys.h"
#include "co_pure.h"
#include "co_cred.h"
#include "../common/omng_status.h"
#include "../common/omng_loid.h"
#include "../sfp_i2c/sfp_img.h"
#include "str/str.h"
#include "io/io.h"
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/stat.h>

#define CRED_DIR    "/etc/omci-ng"
#define CRED_STATE  CRED_DIR "/cred_change.state"
#define CRED_RUN    "/var/run/omci-ng"
#define CRED_DOC    CRED_RUN "/cred_change.json"
#define CRED_MARK   CRED_RUN "/cred_change.boot"
#define CRED_VERSION "omci-utils-ng config_onu cred_change 1"

/* this boot's values as the boot's consumers read them. Pointers into the env snapshot / the static buffers. */
static u8 g_wire[8], g_pw[CO_PLOAM_LEN];
static char g_cfgpw[256], g_sncfg[CO_V], g_sn[CO_SN_TEXT_LEN], g_pwfmt[64], g_pwwords[CO_PW_WORDS_LEN], g_stored[24];

/* the serial the stored EEPROM images hold, as `sfp_i2c -g` prints it (sfp_img.h sfp_a2_serial / sfp_a0_serial — the
 * same rule, the same inputs: env sfp_a2_info, else env sfp_a0_low_128 with the record of the original A0 fields and sfp_eeprom's a0_vendor_sn).
 * false = -g would print nothing (no image, an undecodable one, a byte >= 0x80 in the A2 serial) */
static bool stored_serial(char *out, size_t cap)
{
	static u8 img[SFP_IMG], orig[96];
	static char rec[SFP_A0V_REC_LEN + 8], cfg[80];
	int bad;
	bool ctrl;
	out[0] = 0;
	if (cap < 24) return false;
	const char *v = co_env_peek("sfp_a2_info");
	if (v) {
		memset(img, 0, sizeof img);
		if (sfp_decode(v, img, NULL)) return false;
		int r = sfp_a2_serial(img, out, &bad, &ctrl);
		if (r) return r > 0;
	}
	v = co_env_peek("sfp_a0_low_128");
	if (!v) return false;
	memset(img, 0, sizeof img);
	if (sfp_decode(v, img, NULL)) return false;
	long n = io_read_file(SFP_A0V_RECORD, rec, sizeof rec);
	bool have = n > 0 && sfp_a0v_rec_parse(rec, (u32)n, orig);
	bool set = !have && co_uci_get("sfp_eeprom.default.a0_vendor_sn", cfg, sizeof cfg) == 0 && cfg[0];
	explicit_bzero(cfg, sizeof cfg);
	(void)sfp_a0_serial(img, have ? orig : NULL, set, out);
	return true;
}
static char g_cfgraw[CO_V], g_loid[2][OMNG_LOID_MAX + 1];   /* the configured LOID pair, omcid's reading (omng_loid.h) */

static void ploam_input(struct co_cred_in *in, const char *v, s8 src)
{
	u32 cnt = 0;
	in->ploam_src = src;
	if (co_npassword_bytes(v, g_pw, &cnt) > CO_NPW_EMPTY) {   /* PAIRS or TOKENS: the 10 bytes onu gtccs is handed */
		in->v[CC_PLOAM] = g_pw;
		in->n[CC_PLOAM] = CO_PLOAM_LEN;
		in->form[CC_PLOAM] = CC_FORM_WIRE;
		in->vendor_default = co_cred_ploam_is_default(g_pw);
	} else {                                                   /* not a known form: digested as its text */
		in->v[CC_PLOAM] = (const u8 *)v;
		in->n[CC_PLOAM] = (u32)strlen(v);
		in->form[CC_PLOAM] = CC_FORM_TEXT;
		in->vendor_default = -1;
	}
}

static void cred_inputs(struct co_cred_in *in)
{
	memset(in, 0, sizeof *in);
	in->vendor_default = -1;
	/* the boot's chain (boot/cb_steps.c ploam_config): the configured serial when the driver can take it, else the env
	 * anchor when it can, else the serial the stored EEPROM image holds (what the boot's `sfp_i2c -g` prints — sfp_img.h's ONE
	 * rule, read here in process), else the env's text as it is (a value the driver cannot take: digested as text) */
	if (co_uci_get("gpon.onu.nSerial", g_sncfg, sizeof g_sncfg) != 0) g_sncfg[0] = 0;
	const char *s = NULL, *e = co_env_peek("nSerial");
	u8 sw[8];
	if (co_sn_config(g_sncfg, g_sn) == CO_ID_SET) s = g_sn;
	else if (e && co_sn_boot_wire(e, sw) == 0) s = e;
	else if (stored_serial(g_stored, sizeof g_stored) && g_stored[0]) s = g_stored;
	else s = e;
	if (s && s[0]) {
		if (co_cred_serial_wire(s, g_wire) == 8) {
			in->v[CC_SERIAL] = g_wire;
			in->n[CC_SERIAL] = 8;
			in->form[CC_SERIAL] = CC_FORM_WIRE;
		} else {
			in->v[CC_SERIAL] = (const u8 *)s;
			in->n[CC_SERIAL] = (u32)strlen(s);
			in->form[CC_SERIAL] = CC_FORM_TEXT;
		}
	}
	const char *p = co_env_peek("nPassword");
	u8 b[CO_PLOAM_LEN];
	if (co_uci_get_raw("gpon.onu.ploam_password", g_cfgpw, sizeof g_cfgpw) != 0) g_cfgpw[0] = 0;
	if (co_uci_get("gpon.onu.ploam_password_fmt", g_pwfmt, sizeof g_pwfmt) != 0) g_pwfmt[0] = 0;
	int cfg = co_pw_config(g_pwfmt, g_cfgpw, g_pwwords, sizeof g_pwwords, b);   /* the configured one first */
	explicit_bzero(b, sizeof b);
	explicit_bzero(g_cfgpw, sizeof g_cfgpw);
	if (cfg == CO_ID_SET) {
		ploam_input(in, g_pwwords, CC_SRC_SETTINGS);
	} else if (p && p[0]) {
		ploam_input(in, p, CC_SRC_ENV);
	} else {
		strlcpy(g_cfgpw, CO_PW_VENDOR_DEFAULT_WORDS, sizeof g_cfgpw);
		ploam_input(in, g_cfgpw, CC_SRC_DEFAULT);
	}
	for (int i = 0; i < 2; i++) {
		u8 src = OMNG_LOID_ENV;
		if (co_uci_get(OMNG_LOID_KEY(i), g_cfgraw, sizeof g_cfgraw) == 0)
			src = omng_loid_config(g_cfgraw, OMNG_LOID_LEN(i), g_loid[i]);
		explicit_bzero(g_cfgraw, sizeof g_cfgraw);
		if (src == OMNG_LOID_CONFIG) {
			in->v[CC_LOID + i] = (const u8 *)g_loid[i];
			in->n[CC_LOID + i] = (u32)strlen(g_loid[i]);
			in->form[CC_LOID + i] = CC_FORM_TEXT;
			continue;
		}
		const char *v = co_env_peek(OMNG_LOID_ENVNAME(i));
		if (v && v[0]) {
			/* omcid copies at most 24 (LOID) / 12 (LOID password) bytes of the env value into ME 65530 / ONU-G — digest
			 * exactly what the OLT can receive (sfp_i2c -g never writes longer values, so no existing record changes) */
			u32 len = (u32)strlen(v), cap = i ? 12u : 24u;
			in->v[CC_LOID + i] = (const u8 *)v;
			in->n[CC_LOID + i] = len < cap ? len : cap;
			in->form[CC_LOID + i] = CC_FORM_TEXT;
		}
	}
}

static void publish(const struct co_cred_cmp *c)
{
	static char doc[2048];
	strbuf sb;
	struct timespec ts;
	sb_init(&sb, doc, sizeof doc);
	omng_env_open(&sb, "cred_change", CRED_VERSION, getpid());
	sb_puts(&sb, ",\"cred_change\":");
	co_cred_section(c, &sb);
	u32 now = clock_gettime(CLOCK_MONOTONIC, &ts) == 0 ? (u32)ts.tv_sec : 0;
	omng_env_close(&sb, 0, now);
	int r = sb_ok(&sb) ? omng_status_write(CRED_DOC, doc, sb.len) : -ENOBUFS;
	if (r) co_log("Credential check: %s not written (error %d).", CRED_DOC, r);
}

static void report(struct co_cred_cmp *c)
{
	static char line[1024];
	strbuf sb;
	sb_init(&sb, line, sizeof line);
	co_cred_line(c, &sb);
	co_log("%s", line);
	publish(c);
}

/* 0 = checked now (or already this boot); 1 = nothing compared (env unreadable, no salt) or the record not saved */
int co_cred_boot_check(void)
{
	static char prevtxt[CO_CRED_REC_MAX + 1], curtxt[CO_CRED_REC_MAX + 1];
	static struct co_cred_rec prev, cur;
	struct co_cred_in in;
	struct co_cred_cmp cmp;
	int rc = 0;

	/* settings that cannot be used say nothing about the credentials: compared once they load again (config_onu.c hold_release) */
	if (co_uci_pkg_err("gpon")) return 0;

	/* once per boot: the marker lives in RAM (/var/run), created exclusively — two omcid starts cannot both compare */
	int fd = open(CRED_MARK, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (fd < 0) fd = -errno;
	if (fd == -ENOENT) {
		mkdir(CRED_RUN, 0755);
		fd = open(CRED_MARK, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
		if (fd < 0) fd = -errno;
	}
	if (fd == -EEXIST) return 0;
	if (fd < 0) {
		co_log("Credential check skipped: %s cannot be created (error %d).", CRED_MARK, fd);
		return 1;
	}
	close(fd);

	if (!co_env_readable()) {
		co_cred_unknown(&cmp, CC_ST_ENV_UNREADABLE);
		cmp.saved = false;
		report(&cmp);
		return 1;
	}
	cred_inputs(&in);

	long n = io_read_file(CRED_STATE, prevtxt, sizeof prevtxt);
	bool have_prev = n >= 0 && co_cred_parse(prevtxt, (size_t)n, &prev) == 0;
	u8 state = have_prev ? CC_ST_COMPARED : n == -ENOENT ? CC_ST_NO_PREVIOUS : CC_ST_PREV_UNREADABLE;

	memset(&cur, 0, sizeof cur);
	if (have_prev) {
		memcpy(cur.salt, prev.salt, sizeof cur.salt);       /* the unit's salt, made once */
	} else if (io_random(cur.salt, sizeof cur.salt) != 0) {
		co_cred_unknown(&cmp, CC_ST_NO_SALT);
		cmp.saved = false;
		report(&cmp);
		rc = 1;
		goto out;
	}
	co_cred_fill(&cur, &in);
	co_cred_compare(have_prev ? &prev : NULL, &cur, &in, &cmp);
	cmp.state = state;

	strbuf sb;
	sb_init(&sb, curtxt, sizeof curtxt);
	co_cred_render(&cur, &sb);
	struct stat st;
	bool same = have_prev && sb_ok(&sb) && (size_t)n == sb.len && !memcmp(prevtxt, curtxt, sb.len) &&
		    stat(CRED_STATE, &st) == 0 && (st.st_mode & 07777) == 0600;
	if (same) {
		cmp.saved = true;                                      /* the record on flash is already this boot's: no write */
	} else if (!sb_ok(&sb)) {
		cmp.saved = false;
	} else {
		(void)mkdir(CRED_DIR, 0755);                       /* the package ships it; a missing one is made */
		int r = io_replace_file(CRED_STATE, curtxt, sb.len, 0600);
		cmp.saved = r == 0;
		if (r) co_log("Credential check: %s not written (error %d).", CRED_STATE, r);
	}
	if (!cmp.saved) rc = 1;
	report(&cmp);
out:
	explicit_bzero(prevtxt, sizeof prevtxt);
	explicit_bzero(curtxt, sizeof curtxt);
	explicit_bzero(&prev, sizeof prev);
	explicit_bzero(&cur, sizeof cur);
	explicit_bzero(&in, sizeof in);
	explicit_bzero(g_wire, sizeof g_wire);
	explicit_bzero(g_pw, sizeof g_pw);
	explicit_bzero(g_cfgpw, sizeof g_cfgpw);
	explicit_bzero(g_sncfg, sizeof g_sncfg);
	explicit_bzero(g_sn, sizeof g_sn);
	explicit_bzero(g_stored, sizeof g_stored);
	explicit_bzero(g_pwwords, sizeof g_pwwords);
	explicit_bzero(g_loid, sizeof g_loid);
	return rc;
}
