/* SPDX-License-Identifier: GPL-2.0-only */
#include "ft.h"
#include "omng_status.h"
#include "omng_flashbad.h"
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <errno.h>
#include <stdio.h>

/* ---------------------------------------------------------------------------------------------- the facts */
bool ft_rows_set(struct ft_facts *f, int total)
{
	f->nm = total <= 0 ? 0 : (u32)total < FT_MTD_MAX ? (u32)total : FT_MTD_MAX;
	f->mtd_read = total > 0 && (u32)total <= FT_MTD_MAX;
	return f->mtd_read;
}

bool ft_parse_cmdline(const char *text, struct ft_facts *f)
{
	size_t n;
	const char *v = mtdparts_value(text, strlen(text), &n);
	f->mtdparts[0] = 0;
	if (!v || !n || n >= sizeof f->mtdparts) return false;            /* absent, empty, or a value we cannot hold: absent */
	memcpy(f->mtdparts, v, n);
	f->mtdparts[n] = 0;
	return true;
}

bool ft_root_is_flash(const char *mounts)
{
	for (const char *p = mounts; p && *p;) {
		const char *nl = strchr(p, '\n');
		if (!strncmp(p, "/dev/root /rom ", 15)) return true;
		p = nl ? nl + 1 : NULL;
	}
	return false;
}

/* image1 starts where U-Boot's partition at 0xC0000 ends (the image0 / image1 boundary moves: `omng flash_map layout`);
 * FT_FLASH_END = the single-slot layout; FT_SLOT1_OFF when no partition starts at 0xC0000 (an @offset-only table) */
u32 ft_boundary(const char *mtdparts)
{
	struct mtdparts_part p[FT_MTD_MAX];
	int n = mtdparts_parse(mtdparts, strlen(mtdparts), p, FT_MTD_MAX);
	for (int i = 0; i < n; i++)
		if (p[i].offset == FT_SLOT0_OFF && !p[i].rest && p[i].size && !(p[i].size % FT_BLOCK) &&
		    p[i].offset + p[i].size <= FT_FLASH_END)
			return (u32)(p[i].offset + p[i].size);
	return FT_SLOT1_OFF;
}

static s32 slot_at(s64 off, u32 b)
{
	return off == (s64)FT_SLOT0_OFF ? 0 : (off == (s64)b && b < FT_FLASH_END) ? 1 : -1;
}

int ft_mtdparts_booted(const char *mtdparts)
{
	/* "sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)": the partition named linux, by its offset */
	struct mtdparts_part p[FT_MTD_MAX];
	int n = mtdparts_parse(mtdparts, strlen(mtdparts), p, FT_MTD_MAX);
	int i = n > 0 ? mtdparts_find(p, n, "linux") : -1;
	return i < 0 || p[i].rest ? -1 : slot_at((s64)p[i].offset, ft_boundary(mtdparts));
}

/* ---------------------------------------------------------------------------------------------- the decision */
static const struct mtd_row *mtd_named(const struct ft_facts *f, const char *name)
{
	int i = mtd_row_find(f->m, f->nm, name);              /* two partitions with one name: ambiguous, none */
	return i >= 0 ? &f->m[i] : NULL;
}

void ft_decide(const struct ft_facts *f, s32 want, struct ft_target *t)
{
	memset(t, 0, sizeof *t);
	t->want = want;
	t->slot = t->booted = t->mtd = -1;
	if (!f->mtd_read) t->refuse |= OMNG_FR_NO_MTD;
	if (!f->mounts_read || !f->root_flash) t->refuse |= OMNG_FR_RAM_BOOT;

	/* a module with ONE firmware partition (omng_fr_one_slot): no slot to test, said alone */
	if (f->mtd_read && omng_fr_one_slot(f->m, f->nm)) {
		t->refuse |= OMNG_FR_ONE_SLOT;
		return;
	}

	/* the booted slot, three ways */
	s32 b_cmd = f->cmdline_read && f->mtdparts[0] ? ft_mtdparts_booted(f->mtdparts) : -1;
	if (b_cmd < 0) t->refuse |= OMNG_FR_NO_CMDLINE;
	const u32 bnd = f->cmdline_read && f->mtdparts[0] ? ft_boundary(f->mtdparts) : FT_SLOT1_OFF;
	const struct mtd_row *lin = mtd_named(f, "linux");
	s32 b_lin = lin ? slot_at(lin->offset, bnd) : -1;
	s32 b_name = mtd_slot_by_names(f->m, f->nm);
	/* the single-slot layout — one partition "linux" to the end of the flash, no image0 / image1: nothing to test */
	if (b_cmd == 0 && bnd == FT_FLASH_END && lin && lin->offset == FT_SLOT0_OFF && lin->size == FT_FLASH_END - FT_SLOT0_OFF &&
	    mtd_row_find(f->m, f->nm, "image0") == -1 && mtd_row_find(f->m, f->nm, "image1") == -1) {
		t->booted = 0;
		t->refuse |= OMNG_FR_SINGLE | (f->env_read ? 0 : OMNG_FR_ENV);
		return;
	}
	if (b_cmd < 0 || b_lin < 0 || b_name < 0 || b_cmd != b_lin || b_lin != b_name) t->refuse |= OMNG_FR_RUNNING_UNKNOWN;
	else t->booted = b_lin;

	/* the slot asked for */
	s32 s = want == FT_WANT_FREE ? (t->booted >= 0 ? 1 - t->booted : -1) : want;
	t->slot = s;
	if (s != 0 && s != 1) {
		t->refuse |= OMNG_FR_NO_SLOT;
	} else {
		char nm[8] = "image0";
		nm[5] = (char)('0' + s);
		const struct mtd_row *m = mtd_named(f, nm);
		if (s == t->booted) t->refuse |= OMNG_FR_BOOTED;
		if (!m) {
			t->refuse |= OMNG_FR_NO_SLOT;
		} else {
			t->mtd = (s32)m->idx;
			t->size = m->size;
			if (m->offset < 0) {
				t->refuse |= OMNG_FR_WINDOW;
			} else {
				u64 lo = (u64)m->offset, hi = lo + m->size;
				t->off = lo;
				if (lo < FT_MTD0_END) t->refuse |= OMNG_FR_MTD0;
				if (lo < FT_MTD1_END && hi > FT_MTD0_END) t->refuse |= OMNG_FR_MTD1;
				/* the slot as U-Boot's table on the command line places it (the boundary may have moved) */
				bool win = bnd > FT_SLOT0_OFF && bnd < FT_FLASH_END &&
					   ((s == 0 && lo == FT_SLOT0_OFF && m->size == bnd - FT_SLOT0_OFF) ||
					    (s == 1 && lo == bnd && m->size == FT_FLASH_END - bnd));
				if (!win || m->erasesize != FT_BLOCK) t->refuse |= OMNG_FR_WINDOW;
			}
			t->blocks = m->size / FT_BLOCK;
			if (t->blocks > FT_MAX_BLOCKS) {
				t->refuse |= OMNG_FR_WINDOW;
				t->blocks = 0;
			}
		}
	}

	/* the env */
	if (!f->env_read) t->refuse |= OMNG_FR_ENV;
	t->refuse |= omng_fr_start(f->env_read, f->committed, s, false);
	t->refuse |= omng_fr_running_valid(f->env_read, t->booted, t->booted >= 0 ? f->valid[t->booted] : -1);
	if ((s == 0 || s == 1) && f->flash_bad_present && ft_bad_names(f->flash_bad, s)) t->refuse |= OMNG_FR_RETIRED;
}

/* ---------------------------------------------------------------------------------------------- flash_bad */
bool ft_bad_names(const char *v, s32 s)
{
	return omng_flash_bad_names(v, (int)s);
}

int ft_bad_compose(const char *v, s32 s, const u32 *blocks, u32 n, char *out, u32 cap)
{
	strbuf sb;
	bool first = true;
	sb_init(&sb, out, cap);
	for (const char *p = v ? v : ""; *p;) {
		while (*p == ' ' || *p == '\t') p++;
		const char *e = p;
		while (*e && *e != ' ' && *e != '\t') e++;
		if (e > p && !omng_flash_bad_entry(p, e, (int)s)) {
			if (!first) sb_putc(&sb, ' ');
			sb_putn(&sb, p, (u32)(e - p));
			first = false;
		}
		p = e;
	}
	if (!first) sb_putc(&sb, ' ');
	sb_printf(&sb, "image%d", (int)s);
	for (u32 i = 0; i < n && i < FT_BAD_LIST_MAX; i++) sb_printf(&sb, "%c%u", i ? ',' : ':', blocks[i]);
	if (n > FT_BAD_LIST_MAX) sb_printf(&sb, ",+%u", n - FT_BAD_LIST_MAX);
	return sb_ok(&sb) ? 0 : -1;
}

/* ---------------------------------------------------------------------------------------------- the patterns */
static const char *const PAT_NAMES[FT_P_N] = { "00", "55", "aa", "addr", "prng" };

const char *ft_pattern_name(u8 p)
{
	return p < FT_P_N ? PAT_NAMES[p] : "?";
}

int ft_patterns_parse(const char *s, u8 *out, u32 *n)
{
	*n = 0;
	if (str_eq(s, "quick")) {
		out[(*n)++] = FT_P_ZERO;
		return 0;
	}
	if (str_eq(s, "full")) {
		out[(*n)++] = FT_P_55;
		out[(*n)++] = FT_P_AA;
		out[(*n)++] = FT_P_ADDR;
		out[(*n)++] = FT_P_PRNG;
		return 0;
	}
	for (const char *p = s; p && *p;) {
		const char *c = strchr(p, ',');
		u32 l = c ? (u32)(c - p) : (u32)strlen(p);
		u8 k;
		for (k = 0; k < FT_P_N; k++)
			if (strlen(PAT_NAMES[k]) == l && !strncmp(PAT_NAMES[k], p, l)) break;
		if (k == FT_P_N || *n >= FT_MAX_PATTERNS) return -1;
		out[(*n)++] = k;
		p = c ? c + 1 : NULL;
	}
	return *n ? 0 : -1;
}

static u32 mix32(u32 x)
{
	x ^= x >> 16;
	x *= 0x85ebca6bu;
	x ^= x >> 13;
	x *= 0xc2b2ae35u;
	x ^= x >> 16;
	return x;
}

void ft_fill(u8 pattern, u32 seed, u32 abs, u8 *buf, u32 n)
{
	switch (pattern) {
	case FT_P_ZERO: memset(buf, 0x00, n); return;
	case FT_P_55: memset(buf, 0x55, n); return;
	case FT_P_AA: memset(buf, 0xaa, n); return;
	default: break;
	}
	for (u32 i = 0; i + 4 <= n; i += 4) {
		u32 a = abs + i;
		u32 w = pattern == FT_P_ADDR ? a : mix32(a * 0x9e3779b1u ^ seed);
		buf[i] = (u8)(w >> 24);
		buf[i + 1] = (u8)(w >> 16);
		buf[i + 2] = (u8)(w >> 8);
		buf[i + 3] = (u8)w;
	}
}

/* ---------------------------------------------------------------------------------------------- the part */
void ft_part_caps(const char *part, bool ecc, bool latch, struct ft_part_caps *c)
{
	memset(c, 0, sizeof *c);
	c->ecc = ecc;
	c->latch = latch;
	if (!part || !part[0] || str_eq(part, "unknown")) return;
	strlcpy(c->name, part, sizeof c->name);
	c->known = true;
	if (str_startswith(part, "s25fl128s")) {
		c->erase_max_ms = 700;
		c->prog_max_ms = 300;
	} else if (str_startswith(part, "w25q128")) {
		/* W25Q128 datasheet: 64 KiB block erase max 2 s; page program max 3 ms x 256 pages = 768 ms (+ transfer) */
		c->erase_max_ms = 2100;
		c->prog_max_ms = 900;
	} else if (str_startswith(part, "gd25q64")) {
		c->erase_max_ms = 2100;
		c->prog_max_ms = 750;
	} else {
		c->known = false;
	}
}

u32 ft_estimate_s(const struct ft_part_caps *c, u32 blocks, u32 npat)
{
	u32 pass_ms, last_ms;
	if (c->known && str_startswith(c->name, "w25q128")) {
		pass_ms = 150 + 180 + 20;
		last_ms = 150 + 10;
	} else if (c->known && str_startswith(c->name, "gd25q64")) {
		pass_ms = 200 + 160 + 20;                   /* GD25Q64C typical: block erase 0.20 s, page program 0.6 ms x 256 */
		last_ms = 200 + 10;
	} else {
		pass_ms = 92 + 110 + 20 + (c->ecc ? 17 : 0);
		last_ms = 92 + 10;
	}
	return (blocks * (npat * pass_ms + last_ms) + 999) / 1000;
}

/* ---------------------------------------------------------------------------------------------- the engine */
const char *ft_state_name(u8 s)
{
	static const char *const n[] = { "idle", "running", "done", "refused", "interrupted", "failed" };
	return s < ARRAY_LEN(n) ? n[s] : "?";
}

const char *ft_phase_name(u8 p)
{
	static const char *const n[] = { "invalidate", "erase", "blank_check", "program", "verify", "retire", "end" };
	return p < ARRAY_LEN(n) ? n[p] : "?";
}

static u32 popc8(u8 x)
{
	u32 n = 0;
	for (; x; x &= (u8)(x - 1)) n++;
	return n;
}

static u16 ms16(u64 v)
{
	return v > 0xffffu ? 0xffffu : (u16)v;
}

static void progress(struct ft_run *r, const struct ft_ops *o)
{
	if (o->progress) o->progress(o->ctx, r);
}

static bool stopped(struct ft_run *r, const struct ft_ops *o)
{
	if (o->stop && o->stop(o->ctx)) {
		r->errors |= FT_E_INTERRUPTED;
		return true;
	}
	return false;
}

static void latch_check(struct ft_run *r, const struct ft_ops *o, struct ft_blk *b)
{
	if (!r->caps.latch || !o->latch) return;
	int l = o->latch(o->ctx);
	if (l == 1) b->flags |= FT_B_LATCH;
	else if (l == -EOPNOTSUPP) r->caps.latch = false;
}

static void ecc_check(struct ft_run *r, const struct ft_ops *o, u32 blk, struct ft_blk *b, u8 *st)
{
	if (!r->caps.ecc || !o->eccsr) return;
	u32 abs = (u32)r->t.off + blk * FT_BLOCK;
	int e = o->eccsr(o->ctx, (abs - FT_ECC_MIN) / 16u, st, FT_UNITS_PER_BLK);
	if (e == -EOPNOTSUPP) {
		r->caps.ecc = false;
		return;
	}
	if (e < 0) {
		b->flags |= FT_B_ECC_UNKNOWN;
		return;
	}
	for (u32 u = 0; u < FT_UNITS_PER_BLK; u++) {
		u8 v = st[u];
		if (v == 0xff) {
			b->flags |= FT_B_ECC_UNKNOWN;
			continue;
		}
		if (v & 0x06) {
			b->flags |= FT_B_ECC;
			b->ecc_units++;
		}
		if (v & 0x01) {
			b->flags |= FT_B_ECCDI;
			b->eccdi_units++;
		}
	}
}

/* erase every block, then read each back: all 0xFF */
static bool pass_erase(struct ft_run *r, const struct ft_ops *o, u8 *rb, u8 *skip)
{
	r->phase = FT_PH_ERASE;
	for (u32 k = 0; k < r->t.blocks; k++) {
		if (stopped(r, o)) return false;
		struct ft_blk *b = &r->b[k];
		r->block = k;
		u64 t0 = o->now_ms(o->ctx);
		int e = o->erase(o->ctx, k * FT_BLOCK, FT_BLOCK);
		u16 dt = ms16(o->now_ms(o->ctx) - t0);
		r->ops++;
		if (dt > b->erase_ms) b->erase_ms = dt;
		if (r->caps.erase_max_ms && dt > r->caps.erase_max_ms) b->flags |= FT_B_SLOW_ERASE;
		if (e < 0) {
			b->flags |= FT_B_ERASE_FAIL;
			skip[k] = 1;
		}
		latch_check(r, o, b);
		progress(r, o);
	}
	r->phase = FT_PH_BLANK;
	for (u32 k = 0; k < r->t.blocks; k++) {
		if (stopped(r, o)) return false;
		struct ft_blk *b = &r->b[k];
		r->block = k;
		if (o->read(o->ctx, k * FT_BLOCK, rb, FT_BLOCK) < 0) {
			b->flags |= FT_B_READ_FAIL;
			skip[k] = 1;
			continue;
		}
		u32 zeros = 0;
		for (u32 i = 0; i < FT_BLOCK; i++)
			if (rb[i] != 0xff) zeros += 8u - popc8(rb[i]);
		if (zeros) {
			b->flags |= FT_B_BLANK_FAIL;
			b->bits_stuck0 += zeros;
			skip[k] = 1;
		}
		progress(r, o);
	}
	return true;
}

static bool pass_pattern(struct ft_run *r, const struct ft_ops *o, u8 pat, u8 *buf, u8 *rb, const u8 *skip)
{
	r->phase = FT_PH_PROGRAM;
	for (u32 k = 0; k < r->t.blocks; k++) {
		if (stopped(r, o)) return false;
		if (skip[k]) continue;                         /* never program over a block that is not blank: once per erase */
		struct ft_blk *b = &r->b[k];
		r->block = k;
		ft_fill(pat, r->seed, (u32)r->t.off + k * FT_BLOCK, buf, FT_BLOCK);
		u64 t0 = o->now_ms(o->ctx);
		int e = o->program(o->ctx, k * FT_BLOCK, buf, FT_BLOCK);
		u16 dt = ms16(o->now_ms(o->ctx) - t0);
		r->ops++;
		if (dt > b->prog_ms) b->prog_ms = dt;
		if (r->caps.prog_max_ms && dt > r->caps.prog_max_ms) b->flags |= FT_B_SLOW_PROG;
		if (e < 0) b->flags |= FT_B_PROG_FAIL;
		latch_check(r, o, b);
		progress(r, o);
	}
	r->phase = FT_PH_VERIFY;
	for (u32 k = 0; k < r->t.blocks; k++) {
		if (stopped(r, o)) return false;
		if (skip[k]) continue;
		struct ft_blk *b = &r->b[k];
		r->block = k;
		if (o->read(o->ctx, k * FT_BLOCK, rb, FT_BLOCK) < 0) {
			b->flags |= FT_B_READ_FAIL;
			continue;
		}
		ft_fill(pat, r->seed, (u32)r->t.off + k * FT_BLOCK, buf, FT_BLOCK);
		u32 s1 = 0, s0 = 0;
		for (u32 i = 0; i < FT_BLOCK; i++) {
			u8 d = (u8)(rb[i] ^ buf[i]);
			if (!d) continue;
			s1 += popc8((u8)(d & rb[i]));          /* expected 0, read 1 */
			s0 += popc8((u8)(d & buf[i]));         /* expected 1, read 0 */
		}
		if (s1 || s0) {
			b->flags |= FT_B_VERIFY_FAIL;
			b->bits_stuck1 += s1;
			b->bits_stuck0 += s0;
		}
		ecc_check(r, o, k, b, rb);                 /* rb is free again: the ECC status bytes */
		progress(r, o);
	}
	return true;
}

u32 ft_failing_blocks(const struct ft_run *r, u32 *list, u32 cap)
{
	u32 n = 0;
	for (u32 k = 0; k < r->t.blocks; k++) {
		if (!(r->b[k].flags & FT_B_FAILING)) continue;
		if (n < cap) list[n] = k;
		n++;
	}
	return n;
}

static void retire(struct ft_run *r, const struct ft_ops *o)
{
	u32 list[FT_MAX_BLOCKS];
	u32 n = ft_failing_blocks(r, list, FT_MAX_BLOCKS);
	if (!n) return;
	r->phase = FT_PH_RETIRE;
	progress(r, o);
	if (ft_bad_compose(r->flash_bad_old, r->t.slot, list, n, r->flash_bad_new, sizeof r->flash_bad_new)) {
		r->errors |= FT_E_ENV_RETIRE;
		strlcpy(r->env_why, "the list of failing blocks does not fit", sizeof r->env_why);
		return;
	}
	char vn[20];
	snprintf(vn, sizeof vn, "image%d_is_valid", (int)r->t.slot);
	const char *names[2] = { vn, "flash_bad" }, *vals[2] = { "0", r->flash_bad_new };
	if (o->env_set(o->ctx, names, vals, 2, r->env_why, sizeof r->env_why)) r->errors |= FT_E_ENV_RETIRE;
	else r->retired = true;
}

u8 ft_engine(struct ft_run *r, const struct ft_ops *o, u8 *buf, u8 *rb)
{
	static u8 skip[FT_MAX_BLOCKS];
	r->state = FT_S_RUNNING;
	r->t0_ms = o->now_ms(o->ctx);
	r->passes = r->npat + 1;
	r->pass = 0;
	r->block = 0;
	r->end_erased = false;
	memset(r->b, 0, sizeof r->b);
	if (r->t.refuse || !r->t.blocks || r->t.blocks > FT_MAX_BLOCKS || !r->npat) {
		r->state = FT_S_REFUSED;
		return r->state;
	}

	/* 1. the slot invalid FIRST — U-Boot never selects it again; nothing is erased unless this landed */
	r->phase = FT_PH_INVALIDATE;
	progress(r, o);
	{
		char vn[20];
		snprintf(vn, sizeof vn, "image%d_is_valid", (int)r->t.slot);
		const char *names[1] = { vn }, *vals[1] = { "0" };
		if (o->env_set(o->ctx, names, vals, 1, r->env_why, sizeof r->env_why)) {
			r->errors |= FT_E_ENV_INVALIDATE;
			r->state = FT_S_FAILED;
			r->ms = o->now_ms(o->ctx) - r->t0_ms;
			return r->state;
		}
		r->invalidated = true;
	}

	/* 2. the patterns, then 3. the last erase */
	bool ok = true;
	for (r->pass = 0; ok && r->pass < r->passes; r->pass++) {
		memset(skip, 0, sizeof skip);
		ok = pass_erase(r, o, rb, skip);
		if (ok && r->pass < r->npat) ok = pass_pattern(r, o, r->pat[r->pass], buf, rb, skip);
		if (ok && r->pass == r->npat) {
			r->end_erased = true;
			for (u32 k = 0; k < r->t.blocks; k++)
				if (skip[k]) r->end_erased = false;
		}
	}
	if (!ok) r->pass = r->pass ? r->pass - 1 : 0;

	/* 4. a failing block retires the slot (also after an interruption: what was found stays found) */
	retire(r, o);
	r->phase = FT_PH_END;
	r->state = (r->errors & FT_E_INTERRUPTED) ? FT_S_INTERRUPTED : FT_S_DONE;
	r->ms = o->now_ms(o->ctx) - r->t0_ms;
	progress(r, o);
	return r->state;
}

int ft_exit_code(const struct ft_run *r)
{
	if (r->state == FT_S_REFUSED) return 3;
	if (r->state != FT_S_DONE || (r->errors & ~FT_E_INTERRUPTED)) return 2;
	u32 list[1];
	return ft_failing_blocks(r, list, 1) ? 1 : 0;
}

/* ---------------------------------------------------------------------------------------------- the document */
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

static void key_i(strbuf *sb, const char *k, s64 v, bool known)
{
	key(sb, k);
	if (known) sb_printf(sb, "%lld", (long long)v);
	else sb_puts(sb, "null");
}

static void key_b(strbuf *sb, const char *k, bool v)
{
	key(sb, k);
	omng_json_bool(sb, v);
}

static void key_s(strbuf *sb, const char *k, const char *v)
{
	key(sb, k);
	if (v) omng_json_str(sb, v);
	else sb_puts(sb, "null");
}

static const struct {
	u16 bit;
	const char *name;
} BLK[] = {
	{FT_B_ERASE_FAIL, "erase_failed"}, {FT_B_BLANK_FAIL, "not_blank"}, {FT_B_PROG_FAIL, "program_failed"},
	{FT_B_VERIFY_FAIL, "read_back_differs"}, {FT_B_ECC, "ecc_corrected"}, {FT_B_READ_FAIL, "read_failed"},
	{FT_B_LATCH, "error_latch"}, {FT_B_ECCDI, "ecc_off"}, {FT_B_SLOW_ERASE, "slow_erase"},
	{FT_B_SLOW_PROG, "slow_program"}, {FT_B_ECC_UNKNOWN, "ecc_status_unreadable"},
};

static const struct {
	u32 bit;
	const char *name;
} ERRS[] = {
	{FT_E_ENV_INVALIDATE, "env_invalidate"}, {FT_E_ENV_RETIRE, "env_retire"}, {FT_E_INTERRUPTED, "interrupted"},
	{FT_E_DEVICE, "device"}, {FT_E_OUTPUT, "output"},
};

/* the run's totals */
struct tot {
	u32 failing, ok, ecc_units, eccdi_units, slow;
	u64 stuck1, stuck0;
	u32 erase_max, prog_max;
	u64 erase_sum, prog_sum;
	u32 flags_or;
};

static void totals(const struct ft_run *r, struct tot *t)
{
	memset(t, 0, sizeof *t);
	for (u32 k = 0; k < r->t.blocks; k++) {
		const struct ft_blk *b = &r->b[k];
		if (b->flags & FT_B_FAILING) t->failing++;
		else t->ok++;
		t->ecc_units += b->ecc_units;
		t->eccdi_units += b->eccdi_units;
		t->stuck1 += b->bits_stuck1;
		t->stuck0 += b->bits_stuck0;
		if (b->flags & (FT_B_SLOW_ERASE | FT_B_SLOW_PROG)) t->slow++;
		if (b->erase_ms > t->erase_max) t->erase_max = b->erase_ms;
		if (b->prog_ms > t->prog_max) t->prog_max = b->prog_ms;
		t->erase_sum += b->erase_ms;
		t->prog_sum += b->prog_ms;
		t->flags_or |= b->flags;
	}
}

static const char *verdict(const struct ft_run *r, const struct tot *t, bool go)
{
	if (!go) return r->t.refuse ? "refused" : "plan";
	if (r->state == FT_S_REFUSED) return "refused";
	if (r->errors & FT_E_ENV_INVALIDATE) return "not_started";
	if (t->failing) return "failed";
	if (r->state != FT_S_DONE) return "incomplete";
	return "passed";
}

void ft_render(strbuf *sb, const struct ft_doc_in *d)
{
	const struct ft_run *r = d->r;
	const struct ft_target *t = &r->t;
	struct tot tt;
	totals(r, &tt);
	bool ran = d->go && r->state != FT_S_REFUSED && r->state != FT_S_IDLE;
	sb_puts(sb, "{\"version\":" FT_VERSION);
	key_s(sb, "mode", d->go ? "run" : "plan");
	key_s(sb, "state", d->go ? ft_state_name(r->state) : (t->refuse ? "refused" : "idle"));
	key_s(sb, "verdict", verdict(r, &tt, d->go));
	key_i(sb, "slot", t->slot, t->slot == 0 || t->slot == 1);
	key_i(sb, "booted", t->booted, t->booted >= 0);
	key_i(sb, "committed", d->f ? d->f->committed : -1, d->f && (d->f->committed == 0 || d->f->committed == 1));
	key_i(sb, "mtd", t->mtd, t->mtd >= 0);
	key_u(sb, "offset", t->off);
	key_u(sb, "size", t->size);
	key_u(sb, "blocks", t->blocks);
	key(sb, "refused");
	omng_fr_json(sb, t->refuse, false);
	key(sb, "part");
	sb_puts(sb, "{\"name\":");
	if (r->caps.name[0]) omng_json_str(sb, r->caps.name);
	else sb_puts(sb, "null");
	key_b(sb, "ecc", r->caps.ecc);
	key_b(sb, "error_latch", r->caps.latch);
	key_u(sb, "erase_max_ms", r->caps.erase_max_ms);
	key_u(sb, "program_max_ms", r->caps.prog_max_ms);
	sb_putc(sb, '}');
	/* what this part cannot show (the W25Q128: no ECC, no latch) */
	key(sb, "cannot_detect");
	sb_putc(sb, '[');
	bool first = true;
	if (!r->caps.ecc) {
		omng_json_str(sb, "weak_cells");                     /* a cell that reads right today but would not hold */
		sb_putc(sb, ',');
		omng_json_str(sb, "corrected_bits");
		first = false;
	}
	if (!r->caps.latch) {
		if (!first) sb_putc(sb, ',');
		omng_json_str(sb, "program_erase_errors");           /* a failed operation is seen only by the read back */
		first = false;
	}
	sb_putc(sb, ']');
	key(sb, "patterns");
	sb_putc(sb, '[');
	for (u32 i = 0; i < r->npat; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, ft_pattern_name(r->pat[i]));
	}
	sb_putc(sb, ']');
	key_u(sb, "seed", r->seed);
	key_u(sb, "estimate_s", d->est_s);
	key(sb, "progress");
	if (ran) {
		sb_puts(sb, "{\"pass\":");
		sb_putu(sb, r->pass);
		key_u(sb, "passes", r->passes);
		key_s(sb, "phase", ft_phase_name(r->phase));
		key_u(sb, "block", r->block);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	key(sb, "result");
	if (ran) {
		sb_puts(sb, "{\"blocks_ok\":");
		sb_putu(sb, tt.ok);
		key_u(sb, "blocks_failed", tt.failing);
		key(sb, "failed");
		sb_putc(sb, '[');
		u32 listed = 0;
		for (u32 k = 0; k < t->blocks && listed < FT_LIST_MAX; k++) {
			const struct ft_blk *b = &r->b[k];
			if (!(b->flags & FT_B_FAILING)) continue;
			if (listed++) sb_putc(sb, ',');
			sb_puts(sb, "{\"block\":");
			sb_putu(sb, k);
			key_u(sb, "addr", t->off + (u64)k * FT_BLOCK);
			key(sb, "why");
			sb_putc(sb, '[');
			bool f2 = true;
			for (u32 i = 0; i < ARRAY_LEN(BLK); i++) {
				if (!(b->flags & BLK[i].bit)) continue;
				if (!f2) sb_putc(sb, ',');
				omng_json_str(sb, BLK[i].name);
				f2 = false;
			}
			sb_putc(sb, ']');
			key_u(sb, "bits_stuck_1", b->bits_stuck1);
			key_u(sb, "bits_stuck_0", b->bits_stuck0);
			key_u(sb, "ecc_units", b->ecc_units);
			sb_putc(sb, '}');
		}
		sb_putc(sb, ']');
		key_b(sb, "failed_truncated", tt.failing > FT_LIST_MAX);
		key_u(sb, "bits_stuck_1", tt.stuck1);
		key_u(sb, "bits_stuck_0", tt.stuck0);
		key_u(sb, "ecc_corrected_units", tt.ecc_units);
		key_u(sb, "ecc_off_units", tt.eccdi_units);
		key_b(sb, "ecc_status_unreadable", (tt.flags_or & FT_B_ECC_UNKNOWN) != 0);
		key_u(sb, "slow_blocks", tt.slow);
		key_u(sb, "erase_ms_max", tt.erase_max);
		key_u(sb, "erase_ms_avg", t->blocks ? tt.erase_sum / t->blocks : 0);
		key_u(sb, "program_ms_max", tt.prog_max);
		key_u(sb, "program_ms_avg", t->blocks ? tt.prog_sum / t->blocks : 0);
		key_u(sb, "operations", r->ops);
		key_s(sb, "end_state", r->end_erased ? "erased" : r->invalidated ? "test_data" : "untouched");
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	key(sb, "env");
	sb_puts(sb, "{\"invalidated\":");
	omng_json_bool(sb, r->invalidated);
	key_b(sb, "retired", r->retired);
	key_s(sb, "flash_bad", r->retired ? r->flash_bad_new : (d->f && d->f->flash_bad_present ? d->f->flash_bad : NULL));
	key_s(sb, "error", r->env_why[0] ? r->env_why : NULL);
	sb_putc(sb, '}');
	key(sb, "errors");
	sb_putc(sb, '[');
	first = true;
	for (u32 i = 0; i < ARRAY_LEN(ERRS); i++) {
		if (!(r->errors & ERRS[i].bit)) continue;
		if (!first) sb_putc(sb, ',');
		omng_json_str(sb, ERRS[i].name);
		first = false;
	}
	sb_putc(sb, ']');
	key_u(sb, "ms", r->ms);
	sb_putc(sb, '}');
}

void ft_render_text(strbuf *sb, const struct ft_doc_in *d)
{
	const struct ft_run *r = d->r;
	const struct ft_target *t = &r->t;
	struct tot tt;
	totals(r, &tt);
	sb_puts(sb, "flash test of the free flash slot\n");
	if (t->slot == 0 || t->slot == 1)
		sb_printf(sb, "  slot            : image%d (mtd%d, 0x%06llx, %llu KiB, %u blocks)\n", (int)t->slot, (int)t->mtd,
			     (unsigned long long)t->off, (unsigned long long)(t->size >> 10), t->blocks);
	if (t->booted >= 0) sb_printf(sb, "  running from    : image%d\n", (int)t->booted);
	sb_printf(sb, "  flash chip      : %s; internal ECC %s; error latch %s\n", r->caps.name[0] ? r->caps.name : "unknown",
		     r->caps.ecc ? "yes" : "no", r->caps.latch ? "yes" : "no");
	if (!r->caps.ecc || !r->caps.latch)
		sb_puts(sb, "  note            : this chip cannot report weak or corrected bits"
			    "; the test can only compare what was written with what reads back\n");
	if (t->refuse) {
		for (u32 i = 0; i < OMNG_FR_N; i++)
			if (t->refuse & omng_fr_at(i)->bit) sb_printf(sb, "  refused         : %s\n", omng_fr_at(i)->text);
		return;
	}
	sb_puts(sb, "  patterns        :");
	for (u32 i = 0; i < r->npat; i++) sb_printf(sb, " %s", ft_pattern_name(r->pat[i]));
	sb_printf(sb, " (then erased)\n  estimate        : about %u s\n", d->est_s);
	if (!d->go) {
		sb_printf(sb, "  plan            : the slot is marked not bootable first, then erased and tested; nothing is written"
			      " without --go\n");
		return;
	}
	if (r->invalidated) sb_printf(sb, "  slot marked     : not bootable (image%d_is_valid=0)\n", (int)t->slot);
	if (r->state == FT_S_DONE || r->state == FT_S_INTERRUPTED) {
		sb_printf(sb, "  result          : %u of %u blocks passed%s\n", tt.ok, t->blocks,
			     r->state == FT_S_INTERRUPTED ? " (INTERRUPTED)" : "");
		for (u32 k = 0; k < t->blocks; k++) {
			const struct ft_blk *b = &r->b[k];
			if (!(b->flags & FT_B_FAILING)) continue;
			sb_printf(sb, "    block %3u at 0x%06llx:", k, (unsigned long long)(t->off + (u64)k * FT_BLOCK));
			for (u32 i = 0; i < ARRAY_LEN(BLK); i++)
				if (b->flags & BLK[i].bit) sb_printf(sb, " %s", BLK[i].name);
			sb_putc(sb, '\n');
		}
		sb_printf(sb, "  timing          : erase max %u ms, program max %u ms, %u slow blocks\n", tt.erase_max, tt.prog_max,
			     tt.slow);
		if (r->caps.ecc)
			sb_printf(sb, "  internal ECC    : %u corrected units, %u units with ECC off\n", tt.ecc_units, tt.eccdi_units);
		sb_printf(sb, "  slot now        : %s\n", r->end_erased ? "erased" : "holds test data");
	}
	if (r->retired) sb_printf(sb, "  retired         : yes — flash_bad=%s; nothing will write this slot again\n", r->flash_bad_new);
	if (r->errors & FT_E_ENV_INVALIDATE) sb_printf(sb, "  not started     : %s\n", r->env_why);
	if (r->errors & FT_E_ENV_RETIRE) sb_printf(sb, "  NOT retired     : %s\n", r->env_why);
}
