/* SPDX-License-Identifier: GPL-2.0-only */
/* sid_core.c — `omng stick_id`'s PURE core: the three verdicts, the safety line and the two renderings (sid.h). */
#include "sid.h"
#include "sfp_rd.h"
#include "omng_status.h"
#include "sfp_img.h"
#include "crc32/crc32.h"
#include <string.h>

#include "sticks_gen.h"

void sid_error(struct sid_out *o, const char *code)
{
	for (u32 i = 0; i < o->nerrs; i++)
		if (str_eq(o->errs[i], code)) return;
	if (o->nerrs < SID_MAX_ERRS) o->errs[o->nerrs++] = code;
	else o->errs[SID_MAX_ERRS - 1] = "errors_truncated";
}

static bool is_alnum(char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static bool is_digit(char c) { return c >= '0' && c <= '9'; }
static bool is_hex(char c) { return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static char upper(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }

static bool eqn(const char *a, u32 al, const char *b)
{
	u32 bl = (u32)strlen(b);
	return al == bl && !memcmp(a, b, al);
}

/* ------------------------------------------------------------------------------------------------ inputs */
const char *sid_env_get(const struct sid_in *in, const char *k, u32 *vl)
{
	for (u32 i = 0; i < in->nenv; i++)
		if (eqn(in->env[i].k, in->env[i].kl, k)) {
			if (vl) *vl = in->env[i].vl;
			return in->env[i].v;
		}
	return NULL;
}

u32 sid_mtdparts(const char *cmdline, u32 len, struct sid_mtdpart *parts, u32 cap, const char **val, u32 *vlen)
{
	/* the LAST mtdparts= word (the kernel's own parse keeps the last one too) and its sflash device — lib/mtd's parser */
	struct mtdparts_part p[SID_MAX_PARTS];
	size_t vl;
	*val = NULL;
	*vlen = 0;
	if (!cmdline) return 0;
	const char *v = mtdparts_value(cmdline, len, &vl);
	if (!v) return 0;
	*val = v;
	*vlen = (u32)vl;
	int n = mtdparts_parse(v, vl, p, cap < SID_MAX_PARTS ? cap : SID_MAX_PARTS);
	if (n <= 0) return 0;
	for (int i = 0; i < n; i++) {
		if (p[i].size % 1024) return 0;                         /* a partition is whole KiB on these boards */
		parts[i].size_k = (u32)(p[i].size / 1024);
		parts[i].rest = p[i].rest;
	}
	return (u32)n;
}

/* ------------------------------------------------------------------------------------------------ board */
static void hexs(const u8 *b, u32 n, char *out)
{
	static const char h[] = "0123456789abcdef";
	for (u32 i = 0; i < n; i++) {
		out[2 * i] = h[b[i] >> 4];
		out[2 * i + 1] = h[b[i] & 15];
	}
	out[2 * n] = 0;
}

static void eval_board(const struct sid_in *in, struct sid_out *o)
{
	o->uboot_row = o->map_row = o->board_row = -1;
	o->uboot_known = in->uboot_read;
	if (in->uboot_read) {
		char hx[65];
		hexs(in->uboot_sha256, 32, hx);
		for (u32 r = 0; r < SID_NBOARDS && o->uboot_row < 0; r++)
			for (u32 j = 0; j < SID_BOARDS[r].nsha; j++)
				if (str_eq(SID_BOARDS[r].sha[j], hx)) { o->uboot_row = (int)r; break; }
	}
	o->nparts = sid_mtdparts(in->cmdline, in->cmdline_len, o->parts, SID_MAX_PARTS, &o->mtdparts, &o->mtdparts_len);
	o->map_source = o->nparts ? "uboot" : "none";
	if (in->cmdline && o->mtdparts && !o->nparts) sid_error(o, "mtdparts_unparsable");
	for (u32 r = 0; r < SID_NBOARDS && o->map_row < 0 && o->nparts; r++)
		for (u32 m = 0; m < SID_BOARDS[r].nmaps; m++) {
			if (SID_BOARDS[r].nparts[m] != o->nparts) continue;
			bool same = true;
			for (u32 i = 0; i < o->nparts && same; i++)
				same = !o->parts[i].rest && o->parts[i].size_k == SID_BOARDS[r].maps[m][i];
			if (same) { o->map_row = (int)r; break; }
		}
	o->converted = o->conv_map = false;
	if (o->uboot_row >= 0 && SID_BOARDS[o->uboot_row].nconv_parts && o->nparts == SID_BOARDS[o->uboot_row].nconv_parts) {
		const struct sid_board_row *b = &SID_BOARDS[o->uboot_row];
		bool same = true;
		for (u32 i = 0; i < o->nparts && same; i++)
			same = !o->parts[i].rest && o->parts[i].size_k == b->conv_map[i];
		o->conv_map = same;
		for (u32 k = 0; k < b->nconv_env && same; k++) {
			u32 vl = 0;
			const char *v = sid_env_get(in, b->conv_key[k], &vl);
			same = v && vl == strlen(b->conv_val[k]) && !memcmp(v, b->conv_val[k], vl);
		}
		if (same) {
			o->converted = true;
			o->map_row = o->uboot_row;
		}
	}
	if (o->conv_map && !o->converted && o->map_row != o->uboot_row) {
		/* the board's own U-Boot with exactly its converted map — this firmware's layout, the map of every board
		 * we convert — but not that conversion's boot settings (converted another way: by hand, an older tool): the U-Boot
		 * names the board and the map contradicts nothing */
		o->board_verdict = "converted_layout";
		o->board_row = o->uboot_row;
	} else if (o->uboot_row >= 0 && o->map_row >= 0) {
		if (o->uboot_row == o->map_row) {
			o->board_verdict = "certain";
			o->board_row = o->uboot_row;
		} else
			o->board_verdict = "conflicting";
	} else if (o->uboot_row >= 0 || o->map_row >= 0) {
		o->board_verdict = "likely";
		o->board_row = o->uboot_row >= 0 ? o->uboot_row : o->map_row;
	} else
		o->board_verdict = "unknown";
}

/* ------------------------------------------------------------------------------------------------ eeprom + safety */
/* the census of the router's bus mod_sfp_i2c took before the emulation existed, and the engine's collision guard — read
 * from its stats view by the one parser (sfp_rd.c sfp_census_parse) */
static void eval_eeprom(const struct sid_in *in, struct sid_out *o)
{
	static const char *const W[] = { "unknown", "free", "occupied" };
	struct sfp_census c;
	o->census[0] = o->census[1] = NULL;
	o->chip_valid = -1;
	o->chip_cc_ok = -1;
	o->chip_br = o->chip_diag = o->chip_compl = -1;
	o->contention[0] = o->contention[1] = 0;
	o->eeprom_basis = "none";
	o->eeprom_verdict = "not_measured";
	o->safety = "unknown";
	if (!in->sfp_stats) return;
	char t[4096];
	u32 n = in->sfp_stats_len < sizeof t - 1 ? in->sfp_stats_len : (u32)sizeof t - 1;
	memcpy(t, in->sfp_stats, n);
	t[n] = 0;
	if (sfp_census_parse(t, &c) != 0) {
		sid_error(o, "sfp_stats_no_census");
		return;
	}
	o->contention[0] = c.contention[0];
	o->contention[1] = c.contention[1];
	if (c.ran) {
		o->census[0] = W[c.v[0]];
		o->census[1] = W[c.v[1]];
		o->eeprom_basis = "census";
		o->eeprom_verdict = c.v[0] == SFP_CENSUS_OCCUPIED ? "chip" : c.v[0] == SFP_CENSUS_FREE ? "emulated" : "undecided";
		o->safety = "ok";
	} else if (c.nodrive) {
		o->eeprom_basis = "census";
	}
	if (in->chip_a0 && in->chip_a0_len == 256) {
		u8 base = 0, ext = 0;
		for (u32 i = 0; i < 63; i++) base = (u8)(base + in->chip_a0[i]);
		for (u32 i = 64; i < 95; i++) ext = (u8)(ext + in->chip_a0[i]);
		o->chip_valid = in->chip_a0[0] == 0x03 && in->chip_a0[1] == 0x04;
		o->chip_cc_ok = base == in->chip_a0[63] && ext == in->chip_a0[95];
		/* what the chip presents to the router — its six vendor fields, the same renderer as the env's
		 * stored image (sfp_a0v_render). The serial is personal (the schema's class, as sfp_i2c's identity.vendor_sn): shown on
		 * the unit, stripped from a report made without consent */
		if (str_eq(o->eeprom_verdict, "chip")) {
			sfp_a0v_render(SFP_A0V_NAME, in->chip_a0, o->chip_vendor, sizeof o->chip_vendor);
			sfp_a0v_render(SFP_A0V_PN, in->chip_a0, o->chip_pn, sizeof o->chip_pn);
			sfp_a0v_render(SFP_A0V_REV, in->chip_a0, o->chip_rev, sizeof o->chip_rev);
			sfp_a0v_render(SFP_A0V_SN, in->chip_a0, o->chip_sn, sizeof o->chip_sn);
			sfp_a0v_render(SFP_A0V_DATE, in->chip_a0, o->chip_date, sizeof o->chip_date);
			/* the OUI always renders "XX:XX:XX"; 00:00:00 is SFF-8472's "unspecified": empty, like a blank text field */
			if (in->chip_a0[37] | in->chip_a0[38] | in->chip_a0[39])
				sfp_a0v_render(SFP_A0V_OUI, in->chip_a0, o->chip_oui, sizeof o->chip_oui);
			o->chip_text = true;
			o->chip_br = in->chip_a0[12];
			o->chip_diag = in->chip_a0[92];
			o->chip_compl = in->chip_a0[94];
		}
	}
	/* one contention may be a timing accident (the engine then listens again, and a NAK frees it); a contention FOLLOWED
	 * by two foreign ACKs on that bank is another device answering at its address */
	for (int k = 0; k < 2; k++)
		if (o->contention[k] && c.foreign_ack[k] >= 2) o->safety = "collision";
}

/* ------------------------------------------------------------------------------------------------ maker */
static const struct sid_vendor_row *vendor_row(const char *id, u32 n)
{
	for (u32 i = 0; i < SID_NVENDORS; i++)
		if (strlen(SID_VENDORS[i].id) == n && !memcmp(SID_VENDORS[i].id, id, n)) return &SID_VENDORS[i];
	return NULL;
}

/* the first 4 characters when they are 4 printable alnum (a GPON serial's vendor code), else "" */
static void vcode(const char *v, u32 vl, char out[5])
{
	out[0] = 0;
	if (!v || vl < 4) return;
	for (u32 i = 0; i < 4; i++)
		if (!is_alnum(v[i])) return;
	memcpy(out, v, 4);
	out[4] = 0;
}

/* V<digits>R<digits> then [A-Za-z0-9] up to cap-1: the source version of a swlog line */
static bool vrp_version(const char *v, u32 vl, char *out, u32 cap)
{
	if (vl < 4 || v[0] != 'V' || !is_digit(v[1])) return false;
	u32 i = 1;
	while (i < vl && is_digit(v[i])) i++;
	if (i >= vl || v[i] != 'R' || i + 1 >= vl || !is_digit(v[i + 1])) return false;
	u32 n = 0;
	while (n < vl && n + 1 < cap && is_alnum(v[n])) { out[n] = v[n]; n++; }
	out[n] = 0;
	return true;
}

static u32 mark_matches(const struct sid_in *in, struct sid_out *o, u32 m)
{
	const struct sid_mark_row *r = &SID_MARKS[m];
	u32 hits = 0;
	if (r->without && sid_env_get(in, r->without, NULL)) return 0;
	if (r->kind == SID_MK_KEY_VENDOR) {
		u32 vl = 0;
		const char *v = sid_env_get(in, r->key, &vl);
		if (!v) return 0;
		char code[5];
		vcode(v, vl, code);
		if (code[0] && !str_eq(code, r->vendor)) {          /* a readable code of another vendor: listed, not counted */
			o->gserial_odd = true;
			memcpy(o->gserial_code_buf, code, 5);
			o->gserial_code = o->gserial_code_buf;
			return 0;
		}
		if (code[0]) {
			memcpy(o->gserial_code_buf, code, 5);
			o->gserial_code = o->gserial_code_buf;
		}
		return 1;
	}
	if (r->kind == SID_MK_KEY_PREFIX_VERSION) {
		u32 pl = (u32)strlen(r->key), ml = (u32)strlen(r->marker);
		for (u32 i = 0; i < in->nenv; i++) {
			const struct sid_kv *e = &in->env[i];
			if (e->kl <= pl || memcmp(e->k, r->key, pl)) continue;
			bool digits = true;
			for (u32 j = pl; j < e->kl; j++) digits = digits && is_digit(e->k[j]);
			if (!digits) continue;
			o->nswlog++;
			for (u32 j = 0; j + ml < e->vl; j++)
				if (!memcmp(e->v + j, r->marker, ml)) {
					char ver[24];
					if (vrp_version(e->v + j + ml, e->vl - j - ml, ver, sizeof ver)) {
						if (!hits) memcpy(o->swlog_version, ver, sizeof ver);
						hits++;
					}
					break;
				}
		}
		return hits;
	}
	if (r->kind == SID_MK_KEY_VALUE_PREFIX) {              /* the key's value starts with the marker */
		u32 vl = 0, ml = (u32)strlen(r->marker);
		const char *v = sid_env_get(in, r->key, &vl);
		return v && vl >= ml && !memcmp(v, r->marker, ml) ? 1 : 0;
	}
	for (u32 k = 0; k < r->nkeys; k++)
		if (sid_env_get(in, r->keys[k], NULL)) hits++;
	return hits;
}

static void eval_maker(const struct sid_in *in, struct sid_out *o)
{
	o->maker_vendor = NULL;
	if (!in->env_readable) { o->maker_verdict = "unknown"; return; }
	const char *vend[SID_NMARKS];
	u32 cnt[SID_NMARKS], nv = 0;
	for (u32 m = 0; m < SID_NMARKS && m < ARRAY_LEN(o->mark_hit); m++) {
		u32 h = mark_matches(in, o, m);
		o->mark_hit[m] = h;
		if (!h) continue;
		/* ONE mark however many entries carry it (swlog_0, swlog_1… are one writer's log): weight 1 */
		u32 w = h ? 1 : 0;
		u32 i = 0;
		while (i < nv && !str_eq(vend[i], SID_MARKS[m].vendor)) i++;
		if (i == nv) { vend[nv] = SID_MARKS[m].vendor; cnt[nv] = 0; nv++; }
		cnt[i] += w;
	}
	if (nv == 0) o->maker_verdict = "unknown";
	else if (nv > 1) o->maker_verdict = "conflicting";
	else {
		o->maker_verdict = cnt[0] >= 2 ? "factory" : "probably";
		o->maker_vendor = vend[0];
	}
}

/* ------------------------------------------------------------------------------------------------ user_set */
static void eval_user(const struct sid_in *in, struct sid_out *o)
{
	u32 vl = 0;
	const char *v = sid_env_get(in, "nSerial", &vl);
	vcode(v, vl, o->nserial_code);
	o->oui[0] = 0;
	v = sid_env_get(in, "ethaddr", &vl);
	if (v && vl >= 8 && is_hex(v[0]) && is_hex(v[1]) && v[2] == ':' && is_hex(v[3]) && is_hex(v[4]) && v[5] == ':' &&
	    is_hex(v[6]) && is_hex(v[7])) {
		for (u32 i = 0; i < 8; i++) o->oui[i] = upper(v[i]);
		o->oui[8] = 0;
	}
	v = sid_env_get(in, "preboot", &vl);
	o->preboot_class = v ? "other" : "absent";
	for (u32 i = 0; v && i < SID_NPREBOOT; i++)
		if (eqn(v, vl, SID_PREBOOT[i].value)) { o->preboot_class = SID_PREBOOT[i].id; break; }
	/* the EEPROM text of the env's stored A0h image (what `sfp_i2c -d yes` loads; the chip's own text is never read) */
	o->eeprom_text = false;
	v = sid_env_get(in, "sfp_a0_low_128", &vl);
	if (v && vl < 2048) {
		char s[2048];
		u8 img[SFP_IMG];
		u32 dec = 0;
		memcpy(s, v, vl);
		s[vl] = 0;
		memset(img, 0, sizeof img);
		if (sfp_decode(s, img, &dec) == 0 && dec >= 56) {
			sfp_a0v_render(SFP_A0V_NAME, img, o->eeprom_vendor, sizeof o->eeprom_vendor);
			sfp_a0v_render(SFP_A0V_PN, img, o->eeprom_pn, sizeof o->eeprom_pn);
			o->eeprom_text = true;
		} else
			sid_error(o, "eeprom_image_undecodable");
	}
}

/* a verdict that names one kind of EEPROM (chip / emulated); undecided and not_measured fit every model */
static bool eeprom_decided(const struct sid_out *o)
{
	return str_eq(o->eeprom_verdict, "chip") || str_eq(o->eeprom_verdict, "emulated");
}

u32 sid_frec_parts(const char **names, u32 cap)
{
	u32 n = 0;
	for (u32 i = 0; i < SID_NBOARDS; i++) {
		const char *p = SID_BOARDS[i].frec_part;
		bool seen = false;
		if (!p) continue;
		for (u32 k = 0; k < n; k++) seen = seen || str_eq(names[k], p);
		if (!seen && n < cap) names[n++] = p;
	}
	return n;
}

/* S5: the named board's factory record — whole, its own CRC right — and its MAC's prefix (the three bytes a registry assigns;
 * the rest of the MAC is the unit's and is never copied out) */
static void eval_frec(const struct sid_in *in, struct sid_out *o)
{
	static const char hx[] = "0123456789ABCDEF";
	o->frec_state = NULL;
	o->factory_oui[0] = 0;
	if (o->board_row < 0) return;
	const struct sid_board_row *b = &SID_BOARDS[o->board_row];
	if (!b->frec_part) return;
	if (!in->frec || !in->frec_part || !str_eq(in->frec_part, b->frec_part)) {
		o->frec_state = "not_read";
		return;
	}
	if (in->frec_len != b->frec_size || b->frec_size < 8 || b->frec_mac < 4 || b->frec_mac + 3 > b->frec_size) {
		o->frec_state = "wrong_size";
		return;
	}
	const u8 *r = in->frec;
	u32 want = (u32)r[0] << 24 | (u32)r[1] << 16 | (u32)r[2] << 8 | (u32)r[3];
	if (crc32_ieee(0, r + 4, b->frec_size - 4) != want) {
		o->frec_state = "crc_bad";
		return;
	}
	o->frec_state = "read";
	for (u32 i = 0; i < 3; i++) {
		u8 v = r[b->frec_mac + i];
		o->factory_oui[3 * i] = hx[v >> 4];
		o->factory_oui[3 * i + 1] = hx[v & 15];
		o->factory_oui[3 * i + 2] = i < 2 ? ':' : 0;
	}
}

void sid_eval(const struct sid_in *in, struct sid_out *o)
{
	memset(o, 0, sizeof *o);
	for (u32 i = 0; i < in->nerrs; i++) sid_error(o, in->errs[i]);
	if (in->env_cut) sid_error(o, "env_truncated");
	eval_board(in, o);
	eval_eeprom(in, o);
	eval_maker(in, o);
	eval_user(in, o);
	eval_frec(in, o);
	/* the one model name — fits the EEPROM verdict and carries the maker's vendor; else the one that fits whose factory MAC prefix
	 * is the factory record's; else the only fit */
	o->model = o->model_basis = NULL;
	if (o->board_row >= 0) {
		const struct sid_board_row *b = &SID_BOARDS[o->board_row];
		int by_maker = -1, by_oui = -1, only = -1;
		u32 nfit = 0, nmaker = 0, noui = 0;
		for (u32 i = 0; i < b->nmodels; i++) {
			bool fits = !eeprom_decided(o) || str_eq(b->model_eeprom[i], "unknown") ||
				    str_eq(b->model_eeprom[i], o->eeprom_verdict);
			if (!fits) continue;
			nfit++;
			only = (int)i;
			if (o->maker_vendor && b->model_vendor[i] && str_eq(b->model_vendor[i], o->maker_vendor)) {
				nmaker++;
				by_maker = (int)i;
			}
			if (o->factory_oui[0] && b->model_oui[i] && str_eq(b->model_oui[i], o->factory_oui)) {
				noui++;
				by_oui = (int)i;
			}
		}
		if (nmaker == 1) {
			o->model = b->models[by_maker];
			o->model_basis = "maker";
		} else if (noui == 1) {
			o->model = b->models[by_oui];
			o->model_basis = "factory_oui";
		} else if (nfit == 1) {
			o->model = b->models[only];
			o->model_basis = "eeprom";
		}
	}
}

/* ------------------------------------------------------------------------------------------------ rendering */
static void jstr(strbuf *sb, const char *s) { if (s) omng_json_str(sb, s); else sb_puts(sb, "null"); }
static void jstrn(strbuf *sb, const char *s, u32 n) { if (s) omng_json_strn(sb, s, n); else sb_puts(sb, "null"); }

static bool model_fits(const struct sid_out *o, const struct sid_board_row *b, u32 i)
{
	return !eeprom_decided(o) || str_eq(b->model_eeprom[i], "unknown") || str_eq(b->model_eeprom[i], o->eeprom_verdict);
}

/* a user value: printable ASCII only, at most 64 bytes (a firmware name), else null */
static void juser(strbuf *sb, const struct sid_in *in, const char *key)
{
	u32 vl = 0;
	const char *v = sid_env_get(in, key, &vl);
	if (!v) { sb_puts(sb, "null"); return; }
	if (vl > 64) vl = 64;
	for (u32 i = 0; i < vl; i++)
		if ((u8)v[i] < 0x20 || (u8)v[i] > 0x7e) { vl = i; break; }
	omng_json_strn(sb, v, vl);
}

static void jvendor(strbuf *sb, const char *code)
{
	const struct sid_vendor_row *r = (code && *code) ? vendor_row(code, (u32)strlen(code)) : NULL;
	jstr(sb, r ? r->name : NULL);
}

static const char *oui_name(const char *oui)
{
	for (u32 i = 0; i < SID_NOUIS; i++)
		if (str_eq(SID_OUIS[i].oui, oui)) {
			if (SID_OUIS[i].name) return SID_OUIS[i].name;
			const struct sid_vendor_row *r = vendor_row(SID_OUIS[i].vendor, (u32)strlen(SID_OUIS[i].vendor));
			return r ? r->name : NULL;
		}
	return NULL;
}

void sid_render_json(const struct sid_in *in, const struct sid_out *o, const struct sid_cost *c, strbuf *sb)
{
	omng_env_open(sb, SID_TOOL, SID_VERSION, c->pid);
	sb_puts(sb, ",\"" SID_TOOL "\":{\"version\":1");
	/* board */
	const struct sid_board_row *b = o->board_row >= 0 ? &SID_BOARDS[o->board_row] : NULL;
	sb_puts(sb, ",\"board\":{\"verdict\":");
	jstr(sb, o->board_verdict);
	sb_puts(sb, ",\"id\":");
	jstr(sb, b ? b->id : NULL);
	sb_puts(sb, ",\"name\":");
	jstr(sb, b ? b->name : NULL);
	sb_puts(sb, ",\"models\":[");
	for (u32 i = 0; b && i < b->nmodels; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, b->models[i]);
	}
	sb_puts(sb, "],\"fits\":[");
	for (u32 i = 0, n = 0; b && i < b->nmodels; i++)
		if (model_fits(o, b, i)) {
			if (n++) sb_putc(sb, ',');
			omng_json_str(sb, b->models[i]);
		}
	sb_puts(sb, "],\"uboot\":{\"read\":");
	omng_json_bool(sb, in->uboot_read);
	sb_puts(sb, ",\"dev\":");
	jstr(sb, in->uboot_dev);
	sb_puts(sb, ",\"bytes\":");
	if (in->uboot_read) sb_putu(sb, in->uboot_bytes); else sb_puts(sb, "null");
	sb_puts(sb, ",\"sha256\":");
	if (in->uboot_read) {
		char hx[65];
		hexs(in->uboot_sha256, 32, hx);
		omng_json_str(sb, hx);
	} else
		sb_puts(sb, "null");
	sb_puts(sb, ",\"release\":");
	jstr(sb, in->uboot_release);
	sb_puts(sb, ",\"match\":");
	jstr(sb, o->uboot_row >= 0 ? SID_BOARDS[o->uboot_row].id : NULL);
	sb_puts(sb, "},\"flash_map\":{\"source\":");
	jstr(sb, o->map_source);
	sb_puts(sb, ",\"mtdparts\":");
	jstrn(sb, o->mtdparts, o->mtdparts_len);
	sb_puts(sb, ",\"sizes_k\":[");
	for (u32 i = 0; i < o->nparts; i++) {
		if (i) sb_putc(sb, ',');
		if (o->parts[i].rest) sb_puts(sb, "null"); else sb_putu(sb, o->parts[i].size_k);
	}
	sb_puts(sb, "],\"match\":");
	jstr(sb, o->map_row >= 0 ? SID_BOARDS[o->map_row].id : NULL);
	sb_puts(sb, "},\"converted\":");
	omng_json_bool(sb, o->converted);
	sb_puts(sb, ",\"model\":");
	jstr(sb, o->model);
	sb_puts(sb, ",\"model_basis\":");
	jstr(sb, o->model_basis);
	sb_puts(sb, ",\"factory_record\":");
	jstr(sb, o->frec_state);
	sb_puts(sb, ",\"factory_oui\":");
	jstr(sb, o->factory_oui[0] ? o->factory_oui : NULL);
	/* eeprom */
	sb_puts(sb, "},\"eeprom\":{\"verdict\":");
	jstr(sb, o->eeprom_verdict);
	sb_puts(sb, ",\"basis\":");
	jstr(sb, o->eeprom_basis);
	sb_puts(sb, ",\"census\":");                     /* the router's bus before the emulation; null = no census */
	if (!o->census[0])
		sb_puts(sb, "null");
	else {
		sb_puts(sb, "{\"a0\":");
		jstr(sb, o->census[0]);
		sb_puts(sb, ",\"a2\":");
		jstr(sb, o->census[1]);
		sb_putc(sb, '}');
	}
	sb_puts(sb, ",\"chip_valid\":");
	sb_puts(sb, o->chip_valid < 0 ? "null" : o->chip_valid ? "true" : "false");
	sb_puts(sb, ",\"chip_cc_ok\":");
	sb_puts(sb, o->chip_cc_ok < 0 ? "null" : o->chip_cc_ok ? "true" : "false");
	{
		static const char *const K[] = { ",\"chip_br\":", ",\"chip_diag\":", ",\"chip_sff8472\":" };
		const s32 v[] = { o->chip_br, o->chip_diag, o->chip_compl };
		for (u32 i = 0; i < 3; i++) {
			sb_puts(sb, K[i]);
			if (v[i] < 0) sb_puts(sb, "null");
			else sb_putu(sb, (u32)v[i]);
		}
	}
	sb_printf(sb, ",\"contention\":[%u,%u]", o->contention[0], o->contention[1]);
	sb_puts(sb, "},\"safety\":");
	jstr(sb, o->safety);
	/* maker */
	sb_puts(sb, ",\"maker\":{\"verdict\":");
	jstr(sb, o->maker_verdict);
	sb_puts(sb, ",\"vendor\":");
	jstr(sb, o->maker_vendor);
	const struct sid_vendor_row *mv = o->maker_vendor ? vendor_row(o->maker_vendor, (u32)strlen(o->maker_vendor)) : NULL;
	sb_puts(sb, ",\"name\":");
	jstr(sb, mv ? mv->name : NULL);
	sb_puts(sb, ",\"aka\":");
	jstr(sb, mv ? mv->aka : NULL);
	sb_puts(sb, ",\"marks\":[");
	for (u32 m = 0, n = 0; m < SID_NMARKS; m++) {
		if (!o->mark_hit[m]) continue;
		const struct sid_vendor_row *r = vendor_row(SID_MARKS[m].vendor, (u32)strlen(SID_MARKS[m].vendor));
		if (n++) sb_putc(sb, ',');
		sb_puts(sb, "{\"id\":");
		omng_json_str(sb, SID_MARKS[m].id);
		sb_puts(sb, ",\"vendor\":");
		omng_json_str(sb, SID_MARKS[m].vendor);
		sb_puts(sb, ",\"name\":");
		jstr(sb, r ? r->name : NULL);
		sb_puts(sb, ",\"text\":");
		omng_json_str(sb, SID_MARKS[m].text);
		sb_puts(sb, "}");
	}
	sb_puts(sb, "],\"gserial_vendor\":");
	jstr(sb, o->gserial_code);
	sb_puts(sb, ",\"gserial_unexpected\":");
	omng_json_bool(sb, o->gserial_odd);
	sb_puts(sb, ",\"swlog_entries\":");
	sb_putu(sb, (u32)o->nswlog);
	sb_puts(sb, ",\"swlog_version\":");
	jstr(sb, o->swlog_version[0] ? o->swlog_version : NULL);
	/* user_set */
	sb_puts(sb, "},\"user_set\":{\"nserial_vendor\":");
	jstr(sb, o->nserial_code[0] ? o->nserial_code : NULL);
	sb_puts(sb, ",\"nserial_vendor_name\":");
	jvendor(sb, o->nserial_code);
	sb_puts(sb, ",\"mac_oui\":");
	jstr(sb, o->oui[0] ? o->oui : NULL);
	sb_puts(sb, ",\"mac_oui_name\":");
	jstr(sb, o->oui[0] ? oui_name(o->oui) : NULL);
	sb_puts(sb, ",\"eeprom_vendor\":");
	jstr(sb, o->eeprom_text ? o->eeprom_vendor : NULL);
	sb_puts(sb, ",\"eeprom_part_number\":");
	jstr(sb, o->eeprom_text ? o->eeprom_pn : NULL);
	sb_puts(sb, ",\"chip_vendor\":");
	jstr(sb, o->chip_text && o->chip_vendor[0] ? o->chip_vendor : NULL);
	sb_puts(sb, ",\"chip_pn\":");
	jstr(sb, o->chip_text && o->chip_pn[0] ? o->chip_pn : NULL);
	sb_puts(sb, ",\"chip_oui\":");
	jstr(sb, o->chip_text && o->chip_oui[0] ? o->chip_oui : NULL);
	sb_puts(sb, ",\"chip_rev\":");
	jstr(sb, o->chip_text && o->chip_rev[0] ? o->chip_rev : NULL);
	sb_puts(sb, ",\"chip_date\":");
	jstr(sb, o->chip_text && o->chip_date[0] ? o->chip_date : NULL);
	sb_puts(sb, ",\"chip_sn\":");                    /* personal (the schema): never in a report made without consent */
	jstr(sb, o->chip_text && o->chip_sn[0] ? o->chip_sn : NULL);
	sb_puts(sb, ",\"image_name\":");
	juser(sb, in, "image_name");
	sb_puts(sb, ",\"image0_version\":");
	juser(sb, in, "image0_version");
	sb_puts(sb, ",\"image1_version\":");
	juser(sb, in, "image1_version");
	sb_puts(sb, ",\"preboot\":");
	jstr(sb, in->env_readable ? o->preboot_class : NULL);
	sb_puts(sb, "},\"env\":{\"readable\":");
	omng_json_bool(sb, in->env_readable);
	sb_puts(sb, ",\"entries\":");
	sb_putu(sb, in->nenv);
	sb_puts(sb, "},\"errors\":[");
	for (u32 i = 0; i < o->nerrs; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, o->errs[i]);
	}
	sb_puts(sb, "],\"cost_ms\":");
	sb_putu(sb, c->cost_ms);
	sb_puts(sb, "}");
	omng_env_close(sb, c->uptime_s, c->updated_s);
}

void sid_render_text(const struct sid_in *in, const struct sid_out *o, strbuf *sb)
{
	const struct sid_board_row *b = o->board_row >= 0 ? &SID_BOARDS[o->board_row] : NULL;
	sb_puts(sb, "Board:   ");
	if (b) {
		sb_printf(sb, "%s (", b->name);
		for (u32 i = 0; i < b->nmodels; i++) sb_printf(sb, "%s%s", i ? " / " : "", b->models[i]);
		sb_printf(sb, ") - %s", o->board_verdict);
		if (o->converted)
			sb_printf(sb, " (U-Boot matches; the flash map and the boot settings are those of %s)\n",
				  b->conv_text ? b->conv_text : "a layout conversion");
		else if (str_eq(o->board_verdict, "converted_layout"))
			sb_printf(sb, " (U-Boot matches; the flash map is this firmware's layout, as after %s, with other boot settings)\n",
				  b->conv_text ? b->conv_text : "a layout conversion");
		else if (str_eq(o->board_verdict, "certain")) sb_puts(sb, " (U-Boot and flash map both match)\n");
		else sb_printf(sb, " (%s matches; %s)\n", o->uboot_row >= 0 ? "U-Boot" : "the flash map",
			       o->uboot_row >= 0 ? (o->nparts ? "the flash map does not" : "U-Boot passed no flash map")
						 : (in->uboot_read ? "U-Boot is not one we know" : "U-Boot could not be read"));
	} else if (str_eq(o->board_verdict, "conflicting"))
		sb_printf(sb, "conflicting: U-Boot is %s's, the flash map %s's\n", SID_BOARDS[o->uboot_row].name,
			  SID_BOARDS[o->map_row].name);
	else
		sb_puts(sb, "an unknown FALC ON stick (neither U-Boot nor the flash map is one we know)\n");
	if (o->model)
		sb_printf(sb, "Model:   %s - %s\n", o->model, str_eq(o->model_basis, "maker") ?
			  "the board's model whose maker the factory marks name" : str_eq(o->model_basis, "factory_oui") ?
			  "the board's model whose maker's MAC prefix the module's factory record holds" :
			  "the only model of this board its EEPROM fits");
	sb_puts(sb, "EEPROM:  ");
	if (str_eq(o->eeprom_verdict, "chip")) {
		sb_printf(sb, "a physical EEPROM chip on the module (it answers the router at 0x50%s",
			  o->chip_valid == 1 ? (o->chip_cc_ok == 0 ? " with module data, checksum wrong" : " with valid module data")
			  : o->chip_valid == 0 ? ", without valid module data" : "");
		if (o->chip_valid == 1)
			sb_printf(sb, "; it declares %s (A0h byte 92 0x%02x, byte 94 0x%02x) and a nominal bit rate of %u MBd (byte 12)",
				  (o->chip_diag & 0x40) && o->chip_compl ? "digital diagnostics: a router may read the live readings at A2h"
					: "no digital diagnostics: a router that follows SFF-8472 does not read the live readings at A2h",
				  (unsigned)o->chip_diag, (unsigned)o->chip_compl, (unsigned)o->chip_br * 100u);
		sb_puts(sb, "); the emulated A0h is off");
	} else if (str_eq(o->eeprom_verdict, "emulated")) sb_puts(sb, "emulated by the SoC: nothing else answers the router at 0x50");
	else if (str_eq(o->eeprom_verdict, "undecided"))
		sb_puts(sb, "not decided yet: the router's I2C bus gave no clear answer at boot; the emulation listens and decides on "
			    "the router's first read");
	else if (str_eq(o->eeprom_basis, "census"))
		sb_puts(sb, "not measured: the EEPROM driver could not drive the router's I2C bus for its check; the emulation listens "
			    "and decides on the router's first read");
	else sb_puts(sb, "not measured: the EEPROM driver reports no census of the router's I2C bus");
	if (o->census[1] && str_eq(o->census[1], "occupied")) sb_puts(sb, "; another device answers at 0x51 too: A2h is off");
	sb_puts(sb, "\n");
	if (b) {
		sb_puts(sb, "Fits:    ");
		for (u32 i = 0, n = 0; i < b->nmodels; i++)
			if (model_fits(o, b, i)) sb_printf(sb, "%s%s", n++ ? ", " : "", b->models[i]);
		sb_puts(sb, "\n");
	}
	sb_puts(sb, "Maker:   ");
	const struct sid_vendor_row *mv = o->maker_vendor ? vendor_row(o->maker_vendor, (u32)strlen(o->maker_vendor)) : NULL;
	if (str_eq(o->maker_verdict, "factory") || str_eq(o->maker_verdict, "probably")) {
		sb_printf(sb, "%s %s%s%s%s", str_eq(o->maker_verdict, "factory") ? "factory:" : "probably", mv ? mv->name : o->maker_vendor,
			  mv && mv->aka ? " (" : "", mv && mv->aka ? mv->aka : "", mv && mv->aka ? ")" : "");
	} else if (str_eq(o->maker_verdict, "conflicting"))
		sb_puts(sb, "conflicting factory marks");
	else if (!in->env_readable)
		sb_puts(sb, "unknown - the U-Boot environment could not be read");
	else
		sb_puts(sb, "unknown - no factory mark of any maker (an FS module and a module that never ran its maker's firmware look the same)");
	for (u32 m = 0, n = 0; m < SID_NMARKS; m++)
		if (o->mark_hit[m]) {
			const struct sid_vendor_row *r = vendor_row(SID_MARKS[m].vendor, (u32)strlen(SID_MARKS[m].vendor));
			sb_printf(sb, "%s%s (%s)", n++ ? "; " : " - marks: ", SID_MARKS[m].text, r ? r->name : SID_MARKS[m].vendor);
		}
	sb_puts(sb, "\n");
	if (o->gserial_odd) sb_printf(sb, "         the factory serial key gSerial carries vendor %s, not the factory's\n", o->gserial_code);
	if (str_eq(o->safety, "collision"))
		sb_printf(sb, "WARNING: another device answered the router at the emulated EEPROM's address (A0h %u, A2h %u collision(s)); "
			      "the emulation stopped and switched that address off\n", o->contention[0], o->contention[1]);
	sb_puts(sb, "Can be set by anyone, never decides:");
	if (o->oui[0]) {
		const char *nm = oui_name(o->oui);
		sb_printf(sb, " MAC prefix %s%s%s%s;", o->oui, nm ? " (" : "", nm ? nm : "", nm ? ")" : "");
	}
	sb_printf(sb, " boot-loader preboot %s\n", in->env_readable ? o->preboot_class : "unread");
	for (u32 i = 0; i < o->nerrs; i++) sb_printf(sb, "error: %s\n", o->errs[i]);
}
