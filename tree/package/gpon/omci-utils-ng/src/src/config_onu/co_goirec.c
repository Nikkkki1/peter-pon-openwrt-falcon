/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_goirec.h"
#include "co_goi.h"
#include "co_inflate.h"
#include "crc32/crc32.h"
#include "str/str.h"
#include <string.h>

static bool blank(u8 c)
{
	return (c >= 0x09 && c <= 0x0d) || (c >= 0x1c && c <= 0x20) || c == 0x85 || c == 0xa0;
}

static bool word(u8 c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static bool quote(u8 c) { return c == '\'' || c == '"'; }

/* the rest of the line after a name / value: blanks, then nothing or a comment */
static bool tail_ok(const u8 *p, u32 i, u32 n)
{
	while (i < n && blank(p[i])) i++;
	return i == n || p[i] == '#';
}

/* p[*i..n): an optional quote, a name of word characters, an optional quote; the name -> *a, *l */
static bool name_at(const u8 *p, u32 *i, u32 n, u32 *a, u32 *l)
{
	u32 k = *i;
	if (k < n && quote(p[k])) k++;
	*a = k;
	while (k < n && word(p[k])) k++;
	*l = k - *a;
	if (!*l) return false;
	if (k < n && quote(p[k])) k++;
	*i = k;
	return true;
}

/* "kw" then at least one blank */
static bool keyword(const u8 *p, u32 *i, u32 n, const char *kw)
{
	u32 kl = (u32)strlen(kw), k = *i;
	if (n - k < kl || memcmp(p + k, kw, kl)) return false;
	k += kl;
	if (k >= n || !blank(p[k])) return false;
	while (k < n && blank(p[k])) k++;
	*i = k;
	return true;
}

int co_goirec_normal(const char *in, u32 len, char *out, u32 cap, u32 *olen, strbuf *why)
{
	strbuf sb;
	sb_init(&sb, out, cap);
	u32 ln = 0, nopt = 0;
	bool sect = false;
	const u8 *s = (const u8 *)in;
	for (u32 b = 0; b <= len;) {
		u32 e = b;
		while (e < len && s[e] != '\n') e++;
		ln++;
		u32 a = b, z = e;
		while (a < z && blank(s[a])) a++;
		while (z > a && blank(s[z - 1])) z--;
		const u8 *p = s + a;
		u32 n = z - a;
		b = e + 1;
		if (!n || p[0] == '#') continue;
		for (u32 k = 0; k < n; k++)
			if (!p[k]) { sb_printf(why, "line %u of its goi_config holds a NUL byte", ln); return -1; }
		u32 i = 0, na, nl;
		if (keyword(p, &i, n, "config") && keyword(p, &i, n, "goi") && name_at(p, &i, n, &na, &nl) && tail_ok(p, i, n)) {
			if (sect) sb_putc(&sb, '\n');
			sb_puts(&sb, "config goi '");
			sb_putn(&sb, p + na, nl);
			sb_puts(&sb, "'\n");
			sect = true;
			continue;
		}
		i = 0;
		u32 va = 0, vl = 0;
		bool ok = keyword(p, &i, n, "option") && name_at(p, &i, n, &na, &nl) && i < n && blank(p[i]);
		if (ok) {
			while (i < n && blank(p[i])) i++;
			if (i < n && quote(p[i])) {                          /* '…' or "…": no quote of either kind inside */
				u8 q = p[i++];
				va = i;
				while (i < n && !quote(p[i])) i++;
				ok = i < n && p[i] == q;
				vl = i - va;
				i++;
			} else {                                             /* bare: no blank, no quote, no '#' */
				va = i;
				while (i < n && !blank(p[i]) && !quote(p[i]) && p[i] != '#') i++;
				vl = i - va;
				ok = vl > 0;
			}
			ok = ok && tail_ok(p, i, n);
		}
		if (!ok) {
			sb_printf(why, "line %u of its goi_config is not a section, an option or a comment", ln);
			return -1;
		}
		if (!sect) { sb_printf(why, "line %u of its goi_config is an option before any section", ln); return -1; }
		sb_puts(&sb, "\toption ");
		sb_putn(&sb, p + na, nl);
		sb_puts(&sb, " '");
		sb_putn(&sb, p + va, vl);
		sb_puts(&sb, "'\n");
		nopt++;
	}
	if (!nopt) { sb_puts(why, "its goi_config holds no value"); return -1; }
	if (!sb_ok(&sb)) { sb_printf(why, "its goi_config is larger than %u bytes in the form the firmware reads", cap - 1); return -1; }
	*olen = (u32)sb.len;
	return 0;
}

/* the value of the first "\toption <key> '…'" line of a normalised goi_config (NULL: none) */
static const char *opt_value(const char *cfg, u32 len, const char *key, u32 *vl)
{
	char pre[80];
	int pl = snprintf(pre, sizeof pre, "\toption %s '", key);
	for (u32 b = 0; pl > 0 && b < len;) {
		u32 e = b;
		while (e < len && cfg[e] != '\n') e++;
		if (e - b > (u32)pl && !memcmp(cfg + b, pre, (size_t)pl) && cfg[e - 1] == '\'') {
			*vl = e - 1 - (b + (u32)pl);
			return cfg + b + pl;
		}
		b = e + 1;
	}
	return NULL;
}

static const struct co_goi_member *member(const struct co_goirec *r, const char *dir, const char *rel)
{
	char nm[160];
	snprintf(nm, sizeof nm, "%s/%s", dir, rel);
	for (u32 i = 0; i < r->nm; i++)
		if (str_eq(r->m[i].name, nm)) return &r->m[i];
	return NULL;
}

int co_goirec_extract(struct co_goirec *r, const u8 *rec, u32 len, const struct co_goirec_fmt *fmt, strbuf *why)
{
	char wb[200];
	strbuf w;
	memset(r->f, 0, sizeof r->f);
	r->tarlen = r->nm = r->cfglen = r->vapdlen = 0;
	r->vapd_built = false;
	if (len != fmt->size || len < 8 || fmt->file >= len || fmt->store + 8 > fmt->file) {
		sb_printf(why, "is %u bytes, not the %u of this board's record", len, fmt->size);
		return CO_GOIREC_E_SIZE;
	}
	if (get_be32(rec) != crc32_ieee(0, rec + 4, len - 4)) {
		sb_puts(why, "has a checksum that does not match (the block is damaged or erased)");
		return CO_GOIREC_E_CRC;
	}
	u32 fcrc = get_be32(rec + fmt->store), flen = get_be32(rec + fmt->store + 4);
	if (!flen || flen > len - fmt->file) {
		sb_puts(why, "holds no calibration archive");
		return CO_GOIREC_E_NOFILE;
	}
	const u8 *file = rec + fmt->file;
	if (fcrc != crc32_ieee(0, file, flen)) {
		sb_puts(why, "holds a calibration archive whose checksum does not match");
		return CO_GOIREC_E_FILECRC;
	}
	long t = co_gunzip(file, flen, r->tar, sizeof r->tar);
	if (t < 0) {
		sb_printf(why, "holds a calibration archive that does not unpack (gzip: %s)", co_inflate_strerror(t));
		return CO_GOIREC_E_ARCHIVE;
	}
	r->tarlen = (u32)t;
	sb_init(&w, wb, sizeof wb);
	if (co_tar_walk(r->tar, r->tarlen, r->m, CO_GOIREC_MEMBERS, &r->nm, r->tarlen, CO_TAR_SKIP_DIRS, NULL, 0, &w)) {
		sb_printf(why, "holds a calibration archive that does not unpack (%s)", sb_str(&w));
		return CO_GOIREC_E_ARCHIVE;
	}
	static const struct { const char *rel, *path; u32 mode; bool optional; } MAP[CO_GOIREC_NFILES] = {
		{ "optic/goi_table_laser_ref_base.csv", "etc/optic/goi_table_laser_ref_base.csv", 0644, false },
		{ "optic/goi_table_laser_ref.csv",      "etc/optic/goi_table_laser_ref.csv",      0644, false },
		{ "optic/goi_table_vapd_bd.csv",        "etc/optic/goi_table_vapd_bd.csv",        0644, true },
		{ "optic/goi_age",                      "etc/optic/goi_age",                      0755, false },
		{ "config/goi_config",                  "etc/config/goi_config",                  0755, false },
	};
	const struct co_goi_member *mm[CO_GOIREC_NFILES];
	for (u32 i = 0; i < CO_GOIREC_NFILES; i++) {
		mm[i] = member(r, fmt->dir, MAP[i].rel);
		if (!mm[i] && !MAP[i].optional) {
			sb_printf(why, "holds a calibration archive without %s/%s", fmt->dir, MAP[i].rel);
			return CO_GOIREC_E_CONTENT;
		}
		if (mm[i] && i != 4 && mm[i]->size > CO_GOIREC_FILE_MAX) {
			sb_printf(why, "holds a %s/%s larger than the firmware reads (%u bytes)", fmt->dir, MAP[i].rel, CO_GOIREC_FILE_MAX);
			return CO_GOIREC_E_CONTENT;
		}
	}
	sb_init(&w, wb, sizeof wb);
	if (co_goirec_normal((const char *)mm[4]->data, mm[4]->size, r->cfg, sizeof r->cfg, &r->cfglen, &w)) {
		sb_printf(why, "cannot be used: %s", sb_str(&w));
		return CO_GOIREC_E_CONTENT;
	}
	const u8 *vd;
	u32 vn;
	if (mm[2]) {
		vd = mm[2]->data;
		vn = mm[2]->size;
	} else {                                                    /* V2.50's own start: Tref; VAPD_bd_ref */
		u32 tl, bl;
		const char *tv = opt_value(r->cfg, r->cfglen, "Tref", &tl), *bv = opt_value(r->cfg, r->cfglen, "VAPD_bd_ref", &bl);
		if (!tv || !bv || !tl || !bl) {
			sb_puts(why, "holds neither an APD table nor the Tref and VAPD_bd_ref to build one");
			return CO_GOIREC_E_CONTENT;
		}
		strbuf v;
		sb_init(&v, r->vapd, sizeof r->vapd);
		sb_puts(&v, "# do not change Type;\nType=VAPD_BD;\n# Temp; Vref [V]\n");
		sb_putn(&v, tv, tl);
		sb_puts(&v, "; ");
		sb_putn(&v, bv, bl);
		sb_putc(&v, '\n');
		if (!sb_ok(&v)) { sb_puts(why, "holds a Tref or VAPD_bd_ref too long for an APD table"); return CO_GOIREC_E_CONTENT; }
		r->vapdlen = (u32)v.len;
		r->vapd_built = true;
		vd = (const u8 *)r->vapd;
		vn = r->vapdlen;
	}
	for (u32 i = 0; i < CO_GOIREC_NFILES; i++) {
		r->f[i].path = MAP[i].path;
		r->f[i].mode = MAP[i].mode;
		if (i == 2) { r->f[i].data = vd; r->f[i].size = vn; }
		else if (i == 4) { r->f[i].data = (const u8 *)r->cfg; r->f[i].size = r->cfglen; }
		else { r->f[i].data = mm[i]->data; r->f[i].size = mm[i]->size; }
	}
	return CO_GOIREC_OK;
}
