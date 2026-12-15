/* SPDX-License-Identifier: GPL-2.0-only */
#include "fh.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>

/* ------------------------------------------------------------------------------------------------------- helpers */
static bool is_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool is_tok(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '-' || c == '.' ||
	       c == ',';
}

/* the line [p, e) without trailing blanks / CR */
static const char *rtrim(const char *p, const char *e)
{
	while (e > p && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) e--;
	return e;
}

static bool kv_is(const char *k, u32 kn, const char *want)
{
	return strlen(want) == kn && !strncmp(k, want, kn);
}

/* copy printable ASCII of [p, e) into out (cap), "" when none */
static void copy_text(char *out, u32 cap, const char *p, const char *e)
{
	u32 n = 0;
	for (; p < e && n + 1 < cap; p++)
		if (*p >= 0x20 && *p < 0x7f) out[n++] = *p;
	out[n] = 0;
}

/* "unsupported (why)" -> why; "unsupported" -> ""; anything else -> false */
static bool unsupported_reason(const char *v, const char *e, char *out, u32 cap)
{
	static const char U[] = "unsupported";
	u32 n = (u32)(e - v);
	if (n < sizeof U - 1 || strncmp(v, U, sizeof U - 1)) return false;
	v += sizeof U - 1;
	if (v == e) {
		out[0] = 0;
		return true;
	}
	if (*v != ' ') return false;
	while (v < e && *v == ' ') v++;
	if (v < e && *v == '(' && e[-1] == ')') copy_text(out, cap, v + 1, e - 1);
	else copy_text(out, cap, v, e);
	return true;
}

/* "0x00".."0xff" (the door's "%s 0x%02x") */
static bool reg_value(const char *v, const char *e, s32 *out)
{
	char tmp[8];
	u32 x;
	if (e - v < 3 || e - v > 4 || v[0] != '0' || (v[1] != 'x' && v[1] != 'X')) return false;   /* <= 2 digits: <= 0xff */
	copy_text(tmp, sizeof tmp, v, e);
	if (parse_u32_full(tmp, 16, &x)) return false;
	*out = (s32)x;
	return true;
}

/* "p_err=N e_err=N", N 0 or 1 */
static bool latch_value(const char *v, const char *e, s32 *p, s32 *er)
{
	if (e - v != 15 || strncmp(v, "p_err=", 6) || strncmp(v + 7, " e_err=", 7)) return false;
	if ((v[6] != '0' && v[6] != '1') || (v[14] != '0' && v[14] != '1')) return false;
	*p = v[6] - '0';
	*er = v[14] - '0';
	return true;
}

/* ---------------------------------------------------------------------------------------------- the status file */
int fh_parse_status(const char *text, struct fh_status *s)
{
	bool bad = false, have_jedec = false;
	memset(s, 0, sizeof *s);
	s->sr1 = s->sr2 = s->sr3 = s->cr1 = s->scur = -1;
	s->sfdp = -1;
	s->p_err = s->e_err = -1;
	for (const char *p = text; p && *p;) {
		const char *nl = strchr(p, '\n');
		const char *le = rtrim(p, nl ? nl : p + strlen(p));
		const char *k = p, *ke = p, *v;
		while (ke < le && *ke != ' ') ke++;
		v = ke;
		while (v < le && *v == ' ') v++;
		u32 kn = (u32)(ke - k);
		if (kn == 0) {
			/* an empty line */
		} else if (kv_is(k, kn, "part")) {
			const char *q = v;
			while (q < le && is_tok(*q) && *q != ',') q++;
			if (q != le || q == v || le - v >= (long)sizeof s->part) bad = true;
			else {
				copy_text(s->part, sizeof s->part, v, le);
				s->have_part = true;
				s->part_known = !str_eq(s->part, "unknown");
			}
		} else if (kv_is(k, kn, "jedec")) {
			const char *q = v;
			while (q < le && is_hex(*q)) q++;
			if (q != le || le - v < 2 || le - v > 12 || (le - v) % 2) bad = true;
			else {
				copy_text(s->jedec, sizeof s->jedec, v, le);
				for (char *c = s->jedec; *c; c++)
					if (*c >= 'A' && *c <= 'F') *c = (char)(*c - 'A' + 'a');
				have_jedec = true;
			}
		} else if (kv_is(k, kn, "sr1")) {
			if (!reg_value(v, le, &s->sr1)) bad = true;
		} else if (kv_is(k, kn, "sr2")) {
			if (!reg_value(v, le, &s->sr2)) bad = true;
		} else if (kv_is(k, kn, "sr3")) {
			if (!reg_value(v, le, &s->sr3)) bad = true;
		} else if (kv_is(k, kn, "cr1")) {
			if (!reg_value(v, le, &s->cr1)) bad = true;
		} else if (kv_is(k, kn, "scur")) {            /* the Macronix security register */
			if (!reg_value(v, le, &s->scur)) bad = true;
		} else if (kv_is(k, kn, "sfdp")) {            /* "present" / "absent" */
			if (le - v == 7 && !strncmp(v, "present", 7)) s->sfdp = 1;
			else if (le - v == 6 && !strncmp(v, "absent", 6)) s->sfdp = 0;
			else bad = true;
		} else if (kv_is(k, kn, "err_latch")) {
			if (latch_value(v, le, &s->p_err, &s->e_err)) {
				s->latch_seen = s->latch_supported = true;
				s->latch_reason[0] = 0;
			} else if (unsupported_reason(v, le, s->latch_reason, sizeof s->latch_reason)) {
				s->latch_seen = true;
				s->latch_supported = false;
				s->p_err = s->e_err = -1;
			} else {
				bad = true;
			}
		} else if (kv_is(k, kn, "ecc")) {
			if (le - v == 9 && !strncmp(v, "supported", 9)) {
				s->ecc_seen = s->ecc_supported = true;
				s->ecc_reason[0] = 0;
			} else if (unsupported_reason(v, le, s->ecc_reason, sizeof s->ecc_reason)) {
				s->ecc_seen = true;
				s->ecc_supported = false;
			} else {
				bad = true;
			}
		} else {
			s->unknown_keys++;
		}
		p = nl ? nl + 1 : NULL;
	}
	if (bad || !s->have_part || !have_jedec || !s->latch_seen || !s->ecc_seen) return -1;
	return 0;
}

int fh_parse_uid(const char *text, char *hex, u32 cap)
{
	const char *p = text, *e;
	u32 n;
	while (*p == ' ' || *p == '\t') p++;
	e = p;
	while (is_hex(*e)) e++;
	n = (u32)(e - p);
	/* only blanks after the digits */
	for (const char *q = e; *q; q++)
		if (*q != '\n' && *q != ' ' && *q != '\r' && *q != '\t') return -1;
	if (n < 2 || n > 32 || n % 2 || n + 1 > cap) return -1;
	for (u32 i = 0; i < n; i++) {
		char c = p[i];
		hex[i] = (c >= 'A' && c <= 'F') ? (char)(c - 'A' + 'a') : c;
	}
	hex[n] = 0;
	return (int)(n * 4);
}

bool fh_parse_line(const char *text, char *out, u32 cap)
{
	const char *p = text, *e;
	while (*p == ' ' || *p == '\t') p++;
	e = p;
	while (is_tok(*e)) e++;
	if (e == p || (u32)(e - p) + 1 > cap) return false;
	for (const char *q = e; *q && *q != '\n'; q++)
		if (*q != ' ' && *q != '\r' && *q != '\t') return false;
	copy_text(out, cap, p, e);
	return true;
}

bool fh_debugfs_mounted(const char *mounts)
{
	for (const char *p = mounts; p && *p;) {
		const char *nl = strchr(p, '\n');
		const char *le = nl ? nl : p + strlen(p);
		const char *f[3];
		const char *fe[3];
		u32 nf = 0;
		const char *q = p;
		while (nf < 3 && q < le) {
			while (q < le && *q == ' ') q++;
			if (q >= le) break;
			f[nf] = q;
			while (q < le && *q != ' ') q++;
			fe[nf++] = q;
		}
		if (nf == 3 && fe[1] - f[1] == (long)(sizeof FH_DEBUGFS - 1) && !strncmp(f[1], FH_DEBUGFS, sizeof FH_DEBUGFS - 1) &&
		    fe[2] - f[2] == 7 && !strncmp(f[2], "debugfs", 7))
			return true;
		p = nl ? nl + 1 : NULL;
	}
	return false;
}

/* --------------------------------------------------------------------------------------------- the sfdp file */
static u32 le32_at(const u8 *b)
{
	return (u32)b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}

/* JESD216: the header (signature, revision, NPH) at 0, parameter headers of 8 bytes from 8 (ID LSB, minor, major, length in
 * DWORDs, 24-bit pointer, ID MSB); the basic table (id 0xff00): DWORD1 bits 16/20/21/22 = 1-1-2/1-2-2/1-4-4/1-1-4 fast read,
 * DWORD2 = the density (bit 31 clear: bits - 1; set: 2^N bits), DWORD3 = the 1-4-4 and 1-1-4 dummy clocks + opcodes, DWORD5
 * bits 0/4 = 2-2-2/4-4-4, DWORD15 bits 22:20 = QER; the Macronix table (id 0xffc2): DWORD2 bits 12/13 = program/erase suspend
 * (every c22018 datasheet that publishes it: same layout).
 * QER -> the bit spi-nor sets (6.18 drivers/mtd/spi-nor/sfdp.c spi_nor_parse_bfpt, values sfdp.h BFPT_DWORD15_QER_*): 000b none;
 * 001b, 100b, 101b SR2 bit 1; 010b SR1 bit 6; 011b SR2 bit 7; 110b and 111b it reserves ("reserved value used") and keeps its
 * default, SR2 bit 1 (core.c spi_nor_init_default_params) — read back with 35h, written with 01h and two bytes. */
static const struct { const char *reg; s8 bit; bool deflt; } QER_BIT[8] = {
	{NULL, -1, false}, {"sr2", 1, false}, {"sr1", 6, false}, {"sr2", 7, false},
	{"sr2", 1, false}, {"sr2", 1, false}, {"sr2", 1, true}, {"sr2", 1, true},
};

int fh_sfdp_decode(const u8 *b, u32 n, struct fh_sfdp *s)
{
	memset(s, 0, sizeof *s);
	s->bfpt_dwords = s->op114 = s->dummy114 = s->qer = -1;
	s->r112 = s->r122 = s->r114 = s->r144 = s->r222 = s->r444 = s->mx_suspend = -1;
	s->qe_bit = -1;
	if (n < 8) return -1;
	if (b[0] != 'S' || b[1] != 'F' || b[2] != 'D' || b[3] != 'P') return 0;
	s->signature = true;
	s->minor = b[4];
	s->major = b[5];
	s->nhdr = (u32)b[6] + 1;
	for (u32 i = 0; i < s->nhdr && i < FH_SFDP_HDRS; i++) {
		const u8 *h = b + 8 + 8 * i;
		if (8 + 8 * i + 8 > n) break;
		struct fh_sfdp_hdr *d = &s->hdr[s->ndec++];
		d->id = (u16)(h[7] << 8 | h[0]);
		d->minor = h[1];
		d->major = h[2];
		d->dwords = h[3];
		d->ptr = (u32)h[4] | (u32)h[5] << 8 | (u32)h[6] << 16;
	}
	for (u32 i = 0; i < s->ndec; i++) {
		const struct fh_sfdp_hdr *d = &s->hdr[i];
		u32 len = 4u * d->dwords;
		if (d->id == 0xff84) s->has_4bait = true;
		if (!d->dwords || d->ptr >= n || len > n - d->ptr) continue;    /* the table must lie inside the bytes read */
		const u8 *t = b + d->ptr;
		if (d->id == 0xff00 && s->bfpt_dwords < 0) {
			s->bfpt_dwords = d->dwords;
			if (d->dwords >= 1) {
				u32 w1 = le32_at(t);
				s->r112 = (s8)!!(w1 & 1u << 16);
				s->r122 = (s8)!!(w1 & 1u << 20);
				s->r144 = (s8)!!(w1 & 1u << 21);
				s->r114 = (s8)!!(w1 & 1u << 22);
			}
			if (d->dwords >= 2) {
				u32 w2 = le32_at(t + 4);
				s->density = (w2 & 1u << 31) ? ((w2 & 0x7fffffffu) >= 3 && (w2 & 0x7fffffffu) < 64 ?
								(u64)1 << ((w2 & 0x7fffffffu) - 3) : 0)
							     : ((u64)w2 + 1) / 8;
			}
			if (d->dwords >= 3 && s->r114 == 1) {
				u32 w3 = le32_at(t + 8);
				s->dummy114 = (s32)(w3 >> 16 & 0x1f);
				s->op114 = (s32)(w3 >> 24);
			}
			if (d->dwords >= 5) {
				u32 w5 = le32_at(t + 16);
				s->r222 = (s8)!!(w5 & 1u);
				s->r444 = (s8)!!(w5 & 1u << 4);
			}
			if (d->dwords >= 15) {
				s->qer = (s32)(le32_at(t + 56) >> 20 & 7);
				s->qe_reg = QER_BIT[s->qer].reg;
				s->qe_bit = QER_BIT[s->qer].bit;
				s->qe_from = !s->qe_reg ? NULL : QER_BIT[s->qer].deflt ? "spi-nor default" : "sfdp";
			}
		} else if (d->id == 0xffc2 && s->mx_suspend < 0 && d->dwords >= 2) {
			u32 w2 = le32_at(t + 4);
			s->mx_suspend = (s8)((w2 >> 12 & 3) == 3);
		}
	}
	s->match = fh_sfdp_match(s);
	return 0;
}

/* the SFDP tables Macronix PUBLISHES for its c22018 parts (datasheet table pages): revision, headers, basic-table DWORDs, 4BAIT,
 * the 1-1-2 / 1-2-2 / 1-4-4 / 1-1-4 / 4-4-4 bits, Macronix-table suspend. Every row differs from every other in one field at least. */
static const struct {
	const char *part;
	u8 major, minor, nhdr, dwords, bait, r112, r122, r144, r114, r444, susp;
} MX_SFDP[] = {
	{"MX25L12835E", 1, 0, 2, 9, 0, 1, 1, 1, 1, 0, 0},   /* MX25L12835E rev 1.3 pp. 64-67 (Tables 9-11) */
	{"MX25L12836E", 1, 0, 2, 9, 0, 1, 0, 0, 1, 0, 0},   /* MX25L12836E rev 1.7 pp. 36-39 (Tables a-c) */
	{"MX25L12845E", 1, 0, 2, 9, 0, 0, 1, 1, 0, 0, 0},   /* MX25L12845E rev 1.9 pp. 37-40 (Tables a-c) */
	{"MX25L12873F", 1, 0, 2, 9, 0, 1, 1, 1, 1, 1, 1},   /* MX25L12873F rev 1.2 pp. 77-80 */
	{"MX25L12845G", 1, 6, 3, 16, 1, 1, 1, 1, 1, 1, 1},  /* MX25L12845G rev 1.8 pp. 83-94 (Tables 16-19) */
};

const char *fh_sfdp_match(const struct fh_sfdp *s)
{
	if (!s->signature) return NULL;
	for (u32 i = 0; i < ARRAY_LEN(MX_SFDP); i++) {
		if (s->major == MX_SFDP[i].major && s->minor == MX_SFDP[i].minor && s->nhdr == MX_SFDP[i].nhdr &&
		    s->bfpt_dwords == MX_SFDP[i].dwords && s->has_4bait == !!MX_SFDP[i].bait && s->r112 == MX_SFDP[i].r112 &&
		    s->r122 == MX_SFDP[i].r122 && s->r144 == MX_SFDP[i].r144 && s->r114 == MX_SFDP[i].r114 &&
		    s->r444 == MX_SFDP[i].r444 && s->mx_suspend == MX_SFDP[i].susp)
			return MX_SFDP[i].part;
	}
	return NULL;
}

bool fh_jedec_mx(const char *jedec)
{
	return str_startswith(jedec, "c22018");
}

void fh_sfdp_for_part(struct fh_sfdp *s, const char *jedec)
{
	if (!fh_jedec_mx(jedec)) s->match = NULL;
}

static bool door_sr2_is_35h(const char *jedec)
{
	return str_eq(jedec, "ef4018") || str_eq(jedec, "c84017");
}

int fh_qe_set(const struct fh_sfdp *f, const struct fh_status *st)
{
	s32 reg;
	if (!f->signature || !f->qe_reg || f->qe_bit < 0) return -1;
	if (str_eq(f->qe_reg, "sr1")) reg = st->sr1;
	else if (str_eq(f->qe_reg, "sr2") && door_sr2_is_35h(st->jedec)) reg = st->sr2;
	else return -1;
	return reg < 0 ? -1 : (reg >> f->qe_bit) & 1;
}

/* ---------------------------------------------------------------------------------------------------------- the scan */
const char *fh_mode_name(int mode)
{
	return mode == FH_SCAN_LINUX ? "linux" : mode == FH_SCAN_ALL ? "all" : "none";
}

int fh_mode_parse(const char *s)
{
	if (str_eq(s, "none")) return FH_SCAN_NONE;
	if (str_eq(s, "linux")) return FH_SCAN_LINUX;
	if (str_eq(s, "all")) return FH_SCAN_ALL;
	return -1;
}

/* the units of the flash bytes [lo, hi) clipped to the door's range: false when nothing is left */
static bool units_of(u64 lo, u64 hi, u32 *u0, u32 *u1)
{
	if (lo < FH_ECC_MIN) lo = FH_ECC_MIN;
	if (hi > FH_DOOR_END) hi = FH_DOOR_END;
	if (lo >= hi) return false;
	*u0 = (u32)((lo - FH_ECC_MIN) / FH_ECC_UNIT);
	*u1 = (u32)((hi - FH_ECC_MIN + FH_ECC_UNIT - 1) / FH_ECC_UNIT);
	return *u1 > *u0;
}

int fh_scan_plan(struct fh_scan *s, int mode, const struct mtd_row *m, u32 n)
{
	int mode_keep = mode;
	memset(s, 0, sizeof *s);
	s->mode = mode_keep;
	if (mode == FH_SCAN_ALL) {
		u64 end = 0;
		for (u32 i = 0; i < n; i++)          /* the chip's end: the kernel cuts every partition at it (an 8 MiB part: 8 MiB) */
			if (m[i].offset >= 0 && m[i].size && (u64)m[i].offset + m[i].size > end) end = (u64)m[i].offset + m[i].size;
		s->u0 = 0;
		s->u1 = FH_UNITS;
		if (end > FH_ECC_MIN) units_of(FH_ECC_MIN, end, &s->u0, &s->u1);   /* (a table inside mtd0/mtd1 only: the window) */
	} else if (mode == FH_SCAN_LINUX) {
		u32 i;
		for (i = 0; i < n; i++)
			if (str_eq(m[i].name, "linux") && m[i].offset >= 0) break;
		if (i == n || !units_of((u64)m[i].offset, (u64)m[i].offset + m[i].size, &s->u0, &s->u1)) return -1;
	} else {
		return -1;
	}
	s->planned = true;
	for (u32 i = 0; i < n && s->nparts < FH_MTD_MAX; i++) {
		u32 a, b;
		if (m[i].offset < 0 || !m[i].size) continue;
		if (!units_of((u64)m[i].offset, (u64)m[i].offset + m[i].size, &a, &b)) continue;
		if (a < s->u0) a = s->u0;
		if (b > s->u1) b = s->u1;
		if (a >= b) continue;
		/* insert in mtd order */
		u32 j = s->nparts++;
		while (j > 0 && s->p[j - 1].idx > m[i].idx) {
			s->p[j] = s->p[j - 1];
			j--;
		}
		memset(&s->p[j], 0, sizeof s->p[j]);
		s->p[j].idx = m[i].idx;
		strlcpy(s->p[j].name, m[i].name, sizeof s->p[j].name);
		s->p[j].offset = (u64)m[i].offset;
		s->p[j].size = m[i].size;
		s->p[j].u0 = a;
		s->p[j].u1 = b;
	}
	return 0;
}

void fh_scan_feed(struct fh_scan *s, u32 unit, const u8 *b, u32 n)
{
	/* the units read per partition: the overlap of [unit, unit + n) with each */
	for (u32 k = 0; k < s->nparts; k++) {
		u32 a = unit > s->p[k].u0 ? unit : s->p[k].u0;
		u32 e = unit + n < s->p[k].u1 ? unit + n : s->p[k].u1;
		if (e > a) s->p[k].units += e - a;
	}
	s->units += n;
	for (u32 i = 0; i < n; i++) {
		u8 v = b[i] & FH_ECCSR_MASK;
		u32 u = unit + i;
		if (!v) {
			s->run_open = false;
			continue;
		}
		s->flagged++;
		if (v & FH_ECCDI) s->eccdi++;
		if (v & FH_EECCD) s->eeccd++;
		if (v & FH_EECC) s->eecc++;
		for (u32 k = 0; k < s->nparts; k++) {
			if (u < s->p[k].u0 || u >= s->p[k].u1) continue;
			if (v & FH_ECCDI) s->p[k].eccdi++;
			if (v & FH_EECCD) s->p[k].eeccd++;
			if (v & FH_EECC) s->p[k].eecc++;
		}
		if (v & (FH_EECCD | FH_EECC)) {
			if (s->nev < FH_LIST_MAX) {
				s->ev[s->nev].addr = fh_unit_addr(u);
				s->ev[s->nev].v = v;
				s->nev++;
			} else {
				s->ev_trunc = true;
			}
		}
		if (s->run_open && s->run_next == u && s->runs[s->nruns - 1].v == v) {
			s->runs[s->nruns - 1].units++;
			s->run_next = u + 1;
		} else if (s->nruns < FH_RUNS_MAX) {
			s->runs[s->nruns].addr = fh_unit_addr(u);
			s->runs[s->nruns].units = 1;
			s->runs[s->nruns].v = v;
			s->nruns++;
			s->run_open = true;
			s->run_next = u + 1;
		} else {
			s->runs_trunc = true;
			s->run_open = false;
		}
	}
}

void fh_scan_unreadable(struct fh_scan *s, u32 unit)
{
	s->unreadable++;
	s->run_open = false;
	if (s->nunr < FH_LIST_MAX) s->unr[s->nunr++] = fh_unit_addr(unit);
	else s->unr_trunc = true;
	for (u32 k = 0; k < s->nparts; k++)
		if (unit >= s->p[k].u0 && unit < s->p[k].u1) s->p[k].unreadable++;
}

/* ------------------------------------------------------------------------------------------------------- the run */
int fh_exit_code(const struct fh_run *r)
{
	if (r->errors & FH_E_HARD) return 2;
	if (!r->available) return 1;
	if (!r->status_read) return 2;
	if (!r->st.part_known || !r->st.ecc_supported || !r->st.latch_supported || (r->errors & FH_E_SCAN_UNSUPPORTED)) return 1;
	return 0;
}

const char *fh_reason(const struct fh_run *r)
{
	if (r->available) return NULL;
	if (r->errors & FH_E_NO_PERMISSION) return "no_permission";
	if (r->errors & FH_E_DEBUGFS_NOT_MOUNTED) return "debugfs_not_mounted";
	return "no_door";
}

static const struct {
	u32 bit;
	const char *name;
} ERRS[] = {
	{FH_E_DEBUGFS_NOT_MOUNTED, "debugfs_not_mounted"},
	{FH_E_NO_DOOR, "no_door"},
	{FH_E_NO_PERMISSION, "no_permission"},
	{FH_E_MOUNTS_UNREADABLE, "mounts_unreadable"},
	{FH_E_STATUS_BUSY, "status_busy"},
	{FH_E_STATUS_READ, "status_read"},
	{FH_E_STATUS_MALFORMED, "status_malformed"},
	{FH_E_STATUS_UNKNOWN_KEY, "status_unknown_key"},
	{FH_E_PART_UNKNOWN, "part_unknown"},
	{FH_E_UID_BUSY, "unique_id_busy"},
	{FH_E_UID_READ, "unique_id_read"},
	{FH_E_UID_MALFORMED, "unique_id_malformed"},
	{FH_E_SYSFS_PART_MISSING, "sysfs_part_missing"},
	{FH_E_PART_MISMATCH, "part_mismatch"},
	{FH_E_NO_MTD, "no_mtd"},
	{FH_E_NO_LINUX, "no_linux_partition"},
	{FH_E_SCAN_UNSUPPORTED, "scan_unsupported"},
	{FH_E_SCAN_BUSY, "scan_busy"},
	{FH_E_SCAN_READ, "scan_read"},
	{FH_E_SCAN_UNREADABLE_MAX, "scan_unreadable_limit"},
	{FH_E_SCAN_SHORT, "scan_short"},
	{FH_E_SCAN_REFUSED, "scan_refused"},
	{FH_E_SFDP_BUSY, "sfdp_busy"},
	{FH_E_SFDP_READ, "sfdp_read"},
	{FH_E_SFDP_MISMATCH, "sfdp_mismatch"},
};

static void key(strbuf *sb, const char *k)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
}

static void key_u(strbuf *sb, const char *k, u64 v)
{
	key(sb, k);
	sb_putu64(sb, v);
}

static void key_b(strbuf *sb, const char *k, bool v)
{
	key(sb, k);
	omng_json_bool(sb, v);
}

static void key_str(strbuf *sb, const char *k, const char *v)       /* NULL -> null */
{
	key(sb, k);
	if (v) omng_json_str(sb, v);
	else sb_puts(sb, "null");
}

static void key_reg(strbuf *sb, const char *k, s32 v, bool known)
{
	key(sb, k);
	if (known && v >= 0) sb_putu(sb, (u32)v);
	else sb_puts(sb, "null");
}

static void render_scan(strbuf *sb, const struct fh_scan *s)
{
	sb_puts(sb, "{\"mode\":");
	omng_json_str(sb, fh_mode_name(s->mode));
	key(sb, "start");
	if (s->planned) sb_putu(sb, fh_unit_addr(s->u0));
	else sb_puts(sb, "null");
	key(sb, "end");
	if (s->planned) sb_putu(sb, fh_unit_addr(s->u1));
	else sb_puts(sb, "null");
	key_u(sb, "units_planned", s->planned ? s->u1 - s->u0 : 0);
	key_b(sb, "done", s->done);
	key_u(sb, "units", s->units);
	key_u(sb, "unreadable", s->unreadable);
	key_u(sb, "eccdi", s->eccdi);
	key_u(sb, "eeccd", s->eeccd);
	key_u(sb, "eecc", s->eecc);
	key(sb, "ecc_events");
	sb_putc(sb, '[');
	for (u32 i = 0; i < s->nev; i++) {
		sb_puts(sb, i ? ",{\"addr\":" : "{\"addr\":");
		sb_putu(sb, s->ev[i].addr);
		key_u(sb, "eccsr", s->ev[i].v);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	key_b(sb, "ecc_events_truncated", s->ev_trunc);
	key(sb, "unreadable_units");
	sb_putc(sb, '[');
	for (u32 i = 0; i < s->nunr; i++) {
		if (i) sb_putc(sb, ',');
		sb_putu(sb, s->unr[i]);
	}
	sb_putc(sb, ']');
	key_b(sb, "unreadable_truncated", s->unr_trunc);
	key(sb, "runs");
	sb_putc(sb, '[');
	for (u32 i = 0; i < s->nruns; i++) {
		sb_puts(sb, i ? ",{\"addr\":" : "{\"addr\":");
		sb_putu(sb, s->runs[i].addr);
		key_u(sb, "units", s->runs[i].units);
		key_u(sb, "eccsr", s->runs[i].v);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	key_b(sb, "runs_truncated", s->runs_trunc);
	key(sb, "partitions");
	sb_putc(sb, '[');
	for (u32 i = 0; i < s->nparts; i++) {
		const struct fh_part *p = &s->p[i];
		sb_puts(sb, i ? ",{\"mtd\":" : "{\"mtd\":");
		sb_putu(sb, p->idx);
		key_str(sb, "name", p->name);
		key_u(sb, "offset", p->offset);
		key_u(sb, "size", p->size);
		key_u(sb, "units_planned", p->u1 - p->u0);
		key_u(sb, "units", p->units);
		key_u(sb, "unreadable", p->unreadable);
		key_u(sb, "eccdi", p->eccdi);
		key_u(sb, "eeccd", p->eeccd);
		key_u(sb, "eecc", p->eecc);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	key_u(sb, "reads", s->reads);
	key_u(sb, "busy_retries", s->busy_retries);
	key_u(sb, "ms", s->ms);
	sb_putc(sb, '}');
}

static void key_s8(strbuf *sb, const char *k, s8 v)            /* 1/0 -> true/false, -1 -> null */
{
	key(sb, k);
	if (v < 0) sb_puts(sb, "null");
	else omng_json_bool(sb, v == 1);
}

static void key_i(strbuf *sb, const char *k, s32 v)             /* -1 -> null */
{
	key(sb, k);
	if (v < 0) sb_puts(sb, "null");
	else sb_putu(sb, (u32)v);
}

/* the sfdp object */
static void render_sfdp(strbuf *sb, const struct fh_run *r)
{
	static const char HX[] = "0123456789abcdef";
	const struct fh_sfdp *s = &r->sfdp;
	char rev[8];
	sb_puts(sb, "{\"present\":");
	omng_json_bool(sb, s->signature);
	key(sb, "revision");
	if (s->signature) {
		snprintf(rev, sizeof rev, "%u.%u", s->major, s->minor);
		omng_json_str(sb, rev);
	} else {
		sb_puts(sb, "null");
	}
	key_u(sb, "headers", s->signature ? s->nhdr : 0);
	key(sb, "tables");
	sb_putc(sb, '[');
	for (u32 i = 0; i < s->ndec; i++) {
		sb_puts(sb, i ? ",{\"id\":" : "{\"id\":");
		sb_putu(sb, s->hdr[i].id);
		snprintf(rev, sizeof rev, "%u.%u", s->hdr[i].major, s->hdr[i].minor);
		key_str(sb, "revision", rev);
		key_u(sb, "dwords", s->hdr[i].dwords);
		key_u(sb, "ptr", s->hdr[i].ptr);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	key_i(sb, "bfpt_dwords", s->bfpt_dwords);
	key_s8(sb, "read_1_1_2", s->r112);
	key_s8(sb, "read_1_2_2", s->r122);
	key_s8(sb, "read_1_1_4", s->r114);
	key_s8(sb, "read_1_4_4", s->r144);
	key_s8(sb, "read_4_4_4", s->r444);
	key_i(sb, "op_1_1_4", s->op114);
	key_i(sb, "dummy_1_1_4", s->dummy114);
	key_i(sb, "qer", s->qer);
	key_b(sb, "four_byte_table", s->has_4bait);
	key_s8(sb, "suspend", s->mx_suspend);
	key_str(sb, "published_match", s->match);
	key_str(sb, "source", r->sfdp_source);
	key(sb, "density");
	if (s->density) sb_putu64(sb, s->density);
	else sb_puts(sb, "null");
	key(sb, "quad_enable");
	if (s->qe_reg) {
		sb_puts(sb, "{\"register\":");
		omng_json_str(sb, s->qe_reg);
		key_u(sb, "bit", (u32)s->qe_bit);
		key_str(sb, "from", s->qe_from);
		int qs = fh_qe_set(s, &r->st);
		omng_json_kv_tri(sb, "set", qs >= 0, qs == 1);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	/* the bytes in address order, one DWORD (8 hex digits) per word: JESD216's own unit, and no 32-digit hex run, so the
	 * logger's credential rule (pon_watch hex_run32) keeps this part-type constant; it holds no unit identity */
	key(sb, "bytes");
	sb_putc(sb, '"');
	for (u32 i = 0; i < r->sfdp_len; i++) {
		if (i && !(i & 3)) sb_putc(sb, ' ');
		sb_putc(sb, HX[r->sfdp_raw[i] >> 4]);
		sb_putc(sb, HX[r->sfdp_raw[i] & 15]);
	}
	sb_putc(sb, '"');
	sb_putc(sb, '}');
}

void fh_render(strbuf *sb, const struct fh_run *r)
{
	const struct fh_status *st = &r->st;
	bool sr = r->status_read;
	bool first = true;
	sb_puts(sb, "{\"version\":" FH_VERSION);
	key_b(sb, "available", r->available);
	key_str(sb, "reason", fh_reason(r));
	key_b(sb, "supported", sr && st->part_known && st->ecc_supported && st->latch_supported);
	key_str(sb, "part", sr ? st->part : NULL);
	key_str(sb, "jedec", sr ? st->jedec : NULL);
	key_str(sb, "sysfs_part", r->sysfs_seen ? r->sysfs_part : NULL);
	omng_json_kv_tri(sb, "part_match", sr && st->part_known && r->sysfs_seen, str_eq(st->part, r->sysfs_part));
	key(sb, "registers");
	sb_puts(sb, "{\"sr1\":");
	if (sr && st->sr1 >= 0) sb_putu(sb, (u32)st->sr1);    /* null: not printed (an unknown part gets none) */
	else sb_puts(sb, "null");
	key_reg(sb, "sr2", st->sr2, sr);
	key_reg(sb, "sr3", st->sr3, sr);
	key_reg(sb, "cr1", st->cr1, sr);
	key_reg(sb, "scur", st->scur, sr);
	sb_putc(sb, '}');
	key(sb, "err_latch");
	sb_puts(sb, "{\"supported\":");
	if (sr) omng_json_bool(sb, st->latch_supported);
	else sb_puts(sb, "null");
	omng_json_kv_tri(sb, "p_err", sr && st->latch_supported, st->p_err == 1);
	omng_json_kv_tri(sb, "e_err", sr && st->latch_supported, st->e_err == 1);
	key_str(sb, "reason", sr && !st->latch_supported ? st->latch_reason : NULL);
	sb_putc(sb, '}');
	key(sb, "ecc");
	sb_puts(sb, "{\"supported\":");
	if (sr) omng_json_bool(sb, st->ecc_supported);
	else sb_puts(sb, "null");
	key_str(sb, "reason", sr && !st->ecc_supported ? st->ecc_reason : NULL);
	sb_putc(sb, '}');
	key_str(sb, "unique_id", r->uid_read ? r->uid : NULL);
	key(sb, "unique_id_bits");
	if (r->uid_read) sb_putu(sb, (u32)r->uid_bits);
	else sb_puts(sb, "null");
	key(sb, "sfdp");
	if (r->sfdp_read) render_sfdp(sb, r);
	else sb_puts(sb, "null");
	key(sb, "scan");
	if (r->scan.mode == FH_SCAN_NONE) sb_puts(sb, "null");
	else render_scan(sb, &r->scan);
	key(sb, "errors");
	sb_putc(sb, '[');
	for (u32 i = 0; i < ARRAY_LEN(ERRS); i++) {
		if (!(r->errors & ERRS[i].bit)) continue;
		if (!first) sb_putc(sb, ',');
		omng_json_str(sb, ERRS[i].name);
		first = false;
	}
	sb_putc(sb, ']');
	key_u(sb, "busy_retries", r->busy_retries);
	key_u(sb, "cost_ms", r->cost_ms);
	sb_putc(sb, '}');
}

/* ------------------------------------------------------------------------------------------------- the human text */
static void reg_text(strbuf *sb, const char *name, s32 v)
{
	if (v < 0) return;
	sb_printf(sb, "  %s 0x%02x", name, (u32)v);
}

void fh_render_text(strbuf *sb, const struct fh_run *r)
{
	const struct fh_status *st = &r->st;
	const struct fh_scan *s = &r->scan;
	const char *why = fh_reason(r);
	sb_puts(sb, "flash health (the flash part's own registers, read-only)\n");
	if (why) {
		sb_printf(sb, "  not available   : %s\n", why);
	} else if (!r->status_read) {
		sb_puts(sb, "  status          : not read\n");
	} else {
		sb_printf(sb, "  part            : %s (JEDEC %s)", st->part, st->jedec);
		if (st->part_known && r->sysfs_seen && str_eq(st->part, r->sysfs_part))
			sb_puts(sb, ", spi-nor agrees");
		else if (st->part_known && r->sysfs_seen)
			sb_printf(sb, ", spi-nor says %s", r->sysfs_part);
		else if (r->sysfs_seen)
			sb_printf(sb, "; spi-nor found %s", r->sysfs_part);
		sb_putc(sb, '\n');
		if (st->part_known) {
			sb_puts(sb, "  registers       :");
			reg_text(sb, "sr1", st->sr1);
			reg_text(sb, "sr2", st->sr2);
			reg_text(sb, "sr3", st->sr3);
			reg_text(sb, "cr1", st->cr1);
			reg_text(sb, "scur", st->scur);
			sb_putc(sb, '\n');
		} else {
			sb_puts(sb, "  registers       : not read (the kernel's health door does not know this part)\n");
		}
		if (r->sfdp_read && r->sfdp.signature) {
			const struct fh_sfdp *f = &r->sfdp;
			sb_printf(sb, "  SFDP            : revision %u.%u, %u table(s), basic table %d DWORDs", f->major, f->minor,
				     f->nhdr, (int)f->bfpt_dwords);
			if (f->density) sb_printf(sb, ", %u KiB", (u32)(f->density >> 10));
			if (f->match) sb_printf(sb, "; the published table of %s", f->match);
			else if (fh_jedec_mx(st->jedec)) sb_puts(sb, "; no published Macronix table");
			if (str_eq(r->sfdp_source, "spi-nor")) sb_puts(sb, " (spi-nor's copy, read at start-up)");
			sb_putc(sb, '\n');
			if (f->qe_reg) {
				int qs = fh_qe_set(f, st);
				sb_printf(sb, "  quad enable     : %s bit %d%s, %s\n", f->qe_reg, (int)f->qe_bit,
					     str_eq(f->qe_from, "sfdp") ? "" : " (spi-nor's default for this part's SFDP)",
					     qs == 1 ? "set" : qs == 0 ? "clear" : "not read");
			}
		} else if (r->sfdp_read) {
			sb_puts(sb, fh_jedec_mx(st->jedec) ? "  SFDP            : absent (an MX25L12805D)\n" : "  SFDP            : absent\n");
		}
		if (st->latch_supported)
			sb_printf(sb, "  error latches   : P_ERR %d  E_ERR %d\n", (int)st->p_err, (int)st->e_err);
		else
			sb_printf(sb, "  error latches   : unsupported (%s)\n", st->latch_reason);
		if (st->ecc_supported) sb_puts(sb, "  internal ECC    : supported\n");
		else sb_printf(sb, "  internal ECC    : unsupported (%s)\n", st->ecc_reason);
		if (r->uid_read) sb_printf(sb, "  unique id       : %s (%d bits)\n", r->uid, (int)r->uid_bits);
	}
	if (s->mode != FH_SCAN_NONE) {
		if (!s->planned) {
			sb_printf(sb, "  scan (%s)    : no range\n", fh_mode_name(s->mode));
		} else {
			sb_printf(sb, "  scan (%s) 0x%06x-0x%06x: %u units read, %u unreadable%s; ECCDI %u, EECCD %u, EECC %u\n",
				     fh_mode_name(s->mode), fh_unit_addr(s->u0), fh_unit_addr(s->u1), s->units, s->unreadable,
				     s->done ? "" : " (INCOMPLETE)", s->eccdi, s->eeccd, s->eecc);
			for (u32 i = 0; i < s->nparts; i++)
				sb_printf(sb, "    mtd%u %-12s %u units, %u unreadable; ECCDI %u, EECCD %u, EECC %u\n", s->p[i].idx,
					     s->p[i].name, s->p[i].units, s->p[i].unreadable, s->p[i].eccdi, s->p[i].eeccd, s->p[i].eecc);
			for (u32 i = 0; i < s->nev; i++)
				sb_printf(sb, "    corrected/ECC error at 0x%06x: ECCSR 0x%x\n", s->ev[i].addr, s->ev[i].v);
		}
	}
	if (r->errors) {
		bool first = true;
		sb_puts(sb, "  errors          :");
		for (u32 i = 0; i < ARRAY_LEN(ERRS); i++) {
			if (!(r->errors & ERRS[i].bit)) continue;
			sb_puts(sb, first ? " " : ", ");
			sb_puts(sb, ERRS[i].name);
			first = false;
		}
		sb_putc(sb, '\n');
	}
}
