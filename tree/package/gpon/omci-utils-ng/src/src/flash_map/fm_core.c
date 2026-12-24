/* SPDX-License-Identifier: GPL-2.0-only */
#include "fm.h"
#include "co_uboot.h"
#include "crc32/crc32.h"
#include "str/str.h"
#include "json/json.h"
#include <string.h>
#include <stdio.h>

/* ============================================================================================== the env layout */
#define MP_PFX "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),"

/* "0x" + 1-8 hex digits (either case) -> 0 and *v; -1 otherwise */
static int hex0x(const char *s, u32 *v)
{
	if (!s || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return -1;
	u32 n = 0, x = 0;
	for (const char *p = s + 2; *p; p++, n++) {
		char c = *p;
		u32 d = (c >= '0' && c <= '9') ? (u32)(c - '0') : (c >= 'a' && c <= 'f') ? (u32)(c - 'a' + 10)
			: (c >= 'A' && c <= 'F') ? (u32)(c - 'A' + 10) : 99u;
		if (d > 15 || n == 8) return -1;
		x = x << 4 | d;
	}
	if (!n) return -1;
	*v = x;
	return 0;
}

/* decimal, no leading zero, 1-5 digits -> *v; returns the bytes consumed or 0 */
static u32 dec(const char *s, u32 *v)
{
	u32 n = 0, x = 0;
	if (s[0] == '0') return 0;
	for (; s[n] >= '0' && s[n] <= '9'; n++) {
		if (n == 5) return 0;
		x = x * 10 + (u32)(s[n] - '0');
	}
	*v = x;
	return n;
}

/* "<A>k(<n1>),<C>k(<n2>)" or (two = false) "<A>k(<n1>)" after MP_PFX -> A, C (KiB) */
static bool mp_tail(const char *v, const char *n1, const char *n2, u32 *a, u32 *c)
{
	if (!v || strncmp(v, MP_PFX, sizeof MP_PFX - 1)) return false;
	const char *p = v + sizeof MP_PFX - 1;
	u32 k = dec(p, a);
	if (!k) return false;
	p += k;
	char want[40];
	snprintf(want, sizeof want, "k(%s)", n1);
	if (strncmp(p, want, strlen(want))) return false;
	p += strlen(want);
	if (!n2) return *p == 0;
	if (*p++ != ',') return false;
	k = dec(p, c);
	if (!k) return false;
	p += k;
	snprintf(want, sizeof want, "k(%s)", n2);
	return str_eq(p, want);
}

void fm_layout_parse(fm_get_fn get, const void *ctx, struct fm_layout *l)
{
	memset(l, 0, sizeof *l);
	l->kind = FM_L_UNSUPPORTED;
#define G(n) get(ctx, n)
#define BAD(n) do { l->why = n; return; } while (0)
	u32 v;
	l->direct = (u8)(omng_boot_direct(G("bootcmd")) + 1);
	if (!l->direct && !str_eq(G("bootcmd"), "run flash_flash")) BAD("bootcmd");
	if (!str_eq(G("flash_flash"), "run select_image boot_image")) BAD("flash_flash");
	if (!str_eq(G("boot_image"), "run boot_image${c_img};")) BAD("boot_image");
	const char *si = G("select_image");
	if (!si || !strstr(si, "$committed_image") || !strstr(si, "image0_is_valid") || !strstr(si, "image1_is_valid"))
		BAD("select_image");
	for (int s = 0; s < 2; s++) {
		static const char *const bi[2] = { "boot_image0", "boot_image1" };
		static const char *const kf[2] = { "kernel0_from_sf", "kernel1_from_sf" };
		static const char *const ks[2] = { "kernel0_from_sf_std", "kernel1_from_sf_std" };
		if (cu_parse_boot(G(bi[s]), s, NULL) < 0) BAD(bi[s]);
		if (cu_parse_sf(G(kf[s]), s, NULL) < 0) BAD(kf[s]);
		if (G(ks[s]) && cu_parse_sf(G(ks[s]), s, NULL) != 0) BAD(ks[s]);
	}
	if (hex0x(G("kernel0_offs"), &v) || v != FM_SLOT0_OFF) BAD("kernel0_offs");
	if (hex0x(G("image0_addr"), &v) || v != FM_ADDR_BASE + FM_SLOT0_OFF) BAD("image0_addr");
	if (cu_uboot_hex(G("max_kernel_size"), &l->mks)) BAD("max_kernel_size");   /* U-Boot's own reading */
	const char *m0 = G("addmtdparts0"), *m1 = G("addmtdparts1");
	u32 a = 0, c = 0, a1 = 0, c1 = 0, k1, ad1;
	if (mp_tail(m0, "linux", NULL, &a, &c)) {
		/* the single-slot layout: one partition, both slot definitions name it */
		if (a != FM_SINGLE_KIB) BAD("addmtdparts0");
		if (!str_eq(m1, m0)) BAD("addmtdparts1");
		if (hex0x(G("kernel1_offs"), &k1) || k1 != FM_SLOT0_OFF) BAD("kernel1_offs");
		if (hex0x(G("image1_addr"), &ad1) || ad1 != FM_ADDR_BASE + FM_SLOT0_OFF) BAD("image1_addr");
		l->b = FM_FLASH_SIZE;
		l->kind = FM_L_SINGLE;
		return;
	}
	if (!mp_tail(m0, "linux", "image1", &a, &c) || a % 64 || c % 64 || !a || !c || 768u + a + c != FM_FLASH_SIZE / 1024u)
		BAD("addmtdparts0");
	if (!mp_tail(m1, "image0", "linux", &a1, &c1) || a1 != a || c1 != c) BAD("addmtdparts1");
	u32 b = FM_SLOT0_OFF + a * 1024u;
	if (hex0x(G("kernel1_offs"), &k1) || k1 != b) BAD("kernel1_offs");
	if (hex0x(G("image1_addr"), &ad1) || ad1 != FM_ADDR_BASE + b) BAD("image1_addr");
	l->b = b;
	l->kind = FM_L_TWO;
#undef G
#undef BAD
}

int fm_mtdparts_text(bool single, u32 b, int slot, char *out, u32 cap)
{
	int n;
	if (single)
		n = snprintf(out, cap, MP_PFX "%uk(linux)", FM_SINGLE_KIB);
	else
		n = snprintf(out, cap, MP_PFX "%uk(%s),%uk(%s)", (b - FM_SLOT0_OFF) / 1024u, slot ? "image0" : "linux",
			     (FM_FLASH_SIZE - b) / 1024u, slot ? "linux" : "image1");
	return n < 0 || (u32)n >= cap ? -1 : n;
}

int fm_layout_compose(fm_get_fn get, const void *ctx, bool single, u32 b, const char **names, const char **values, char *buf,
		      u32 cap)
{
	static const char *const N[FM_LAYOUT_VARS] = { "addmtdparts0", "addmtdparts1", "kernel1_offs", "image1_addr" };
	u32 used = 0;
	int n = 0;
	for (int i = 0; i < FM_LAYOUT_VARS; i++) {
		char v[160];
		int k;
		if (i < 2) k = fm_mtdparts_text(single, b, i, v, sizeof v);
		else if (i == 2) k = snprintf(v, sizeof v, "0x%X", single ? FM_SLOT0_OFF : b);
		else k = snprintf(v, sizeof v, "0x%X", FM_ADDR_BASE + (single ? FM_SLOT0_OFF : b));
		if (k < 0 || used + (u32)k + 1 > cap) return -1;
		if (str_eq(get(ctx, N[i]), v)) continue;
		memcpy(buf + used, v, (u32)k + 1);
		names[n] = N[i];
		values[n++] = buf + used;
		used += (u32)k + 1;
	}
	return n;
}

/* ============================================================================================== the facts */
bool fm_rows_set(struct fm_facts *f, int total)
{
	f->nm = total <= 0 ? 0 : (u32)total < FM_MTD_MAX ? (u32)total : FM_MTD_MAX;
	f->mtd_read = total > 0 && (u32)total <= FM_MTD_MAX;
	return f->mtd_read;
}

static const struct mtd_row *row(const struct fm_facts *f, const char *name)
{
	int i = mtd_row_find(f->m, f->nm, name);
	return i >= 0 ? &f->m[i] : NULL;
}

s32 fm_running(const struct fm_facts *f)
{
	if (!f->mtd_read || !f->root_flash || !f->cmdline_read || !f->mtdparts[0]) return -1;
	struct mtdparts_part p[FM_MTD_MAX];
	int n = mtdparts_parse(f->mtdparts, strlen(f->mtdparts), p, FM_MTD_MAX);
	int li = n > 0 ? mtdparts_find(p, n, "linux") : -1;
	const struct mtd_row *lin = row(f, "linux");
	if (li < 0 || p[li].rest || !lin || lin->offset < 0) return -1;
	if ((u64)lin->offset != p[li].offset || (u64)lin->size != p[li].size) return -1;
	int i0 = mtd_row_find(f->m, f->nm, "image0"), i1 = mtd_row_find(f->m, f->nm, "image1");
	if (lin->offset == FM_SLOT0_OFF) {
		if (i1 >= 0 && i0 == -1) return 0;                             /* two slots, image0 runs */
		if (i0 == -1 && i1 == -1 && lin->size == FM_SINGLE_KIB * 1024u) return 0;   /* the single-slot layout */
		return -1;
	}
	return (i0 >= 0 && i1 == -1) ? 1 : -1;
}

/* the kernel's table is the env's layout */
static bool table_is_layout(const struct fm_facts *f, s32 run)
{
	const struct fm_layout *l = &f->lay;
	const struct mtd_row *lin = row(f, "linux");
	if (!lin || run < 0) return false;
	if (l->kind == FM_L_SINGLE)
		return run == 0 && lin->offset == FM_SLOT0_OFF && lin->size == FM_SINGLE_KIB * 1024u;
	if (l->kind != FM_L_TWO) return false;
	const struct mtd_row *oth = row(f, run ? "image0" : "image1");
	if (!oth || oth->offset < 0) return false;
	return (u64)lin->offset == fm_slot_off(l, run) && lin->size == fm_slot_size(l, run) &&
	       (u64)oth->offset == fm_slot_off(l, 1 - run) && oth->size == fm_slot_size(l, 1 - run);
}

bool fm_one_slot(const struct fm_facts *f)
{
	return f->mtd_read && omng_fr_one_slot(f->m, f->nm);
}

u32 fm_top_rows(const struct fm_facts *f, u32 *idx, u32 cap)
{
	u32 n = 0;
	for (u32 i = 0; i < f->nm && n < cap; i++) {
		const struct mtd_row *r = &f->m[i];
		bool inside = r->offset < 0 || !r->size;
		for (u32 k = 0; k < f->nm && !inside; k++) {
			const struct mtd_row *o = &f->m[k];
			inside = k != i && o->offset >= 0 && o->size > r->size && r->offset >= o->offset &&
				 (u64)r->offset + r->size <= (u64)o->offset + o->size;
		}
		if (inside) continue;
		u32 j = n++;
		for (; j && f->m[idx[j - 1]].offset > r->offset; j--) idx[j] = idx[j - 1];
		idx[j] = i;
	}
	return n;
}

u32 fm_flash_end(const struct fm_facts *f)
{
	u64 end = 0;
	for (u32 i = 0; i < f->nm; i++)
		if (f->m[i].offset >= 0 && (u64)f->m[i].offset + f->m[i].size > end) end = (u64)f->m[i].offset + f->m[i].size;
	return end > 0xffffffffu ? 0 : (u32)end;
}

/* ============================================================================================== the decisions */
omng_fr fm_refusals_common(const struct fm_facts *f)
{
	omng_fr r = 0;
	if (fm_one_slot(f)) return OMNG_FR_ONE_SLOT;           /* nothing of the two-slot model applies: said once, plainly */
	if (!f->mtd_read) r |= OMNG_FR_NO_MTD;
	if (!f->root_flash) r |= OMNG_FR_RAM_BOOT;
	s32 run = f->running;
	if (run < 0) r |= OMNG_FR_RUNNING_UNKNOWN;
	if (!f->env_read) r |= OMNG_FR_ENV;
	else if (f->lay.kind == FM_L_UNSUPPORTED) r |= OMNG_FR_LAYOUT;
	else if (run >= 0 && !table_is_layout(f, run)) r |= OMNG_FR_TABLE;
	/* (a running slot started directly starts again whatever its flag says) */
	if (run < 0 || f->lay.direct != run + 1) r |= omng_fr_running_valid(f->env_read, run, run >= 0 ? f->valid[run] : -1);
	if (f->env_one_left) r |= OMNG_FR_ENV_COPY;
	if (f->ft_busy || f->job_busy) r |= OMNG_FR_BUSY;
	if (f->marker || f->reset_marker) r |= OMNG_FR_PENDING;
	if (!f->span) r |= OMNG_FR_SPAN;
	return r;
}

/* JFFS2's write reserve (fs/jffs2/build.c jffs2_calc_trigger_levels, resv_blocks_write): 2 blocks for deletion + 2 % of the
 * partition + 100 bytes per block, rounded up to blocks. A write is refused once fewer blocks are free. */
u32 fm_jffs2_resv_blocks(u32 blocks)
{
	u64 size = (u64)blocks * FM_BLOCK / 50 + (u64)blocks * 100 + FM_BLOCK - 1;
	return 2 + (u32)(size / FM_BLOCK);
}

u32 fm_overlay_need(u32 alen, u32 blocks)
{
	u32 n = fm_jffs2_resv_blocks(blocks);
	if (alen) n += fm_jffs2_len(alen) / FM_BLOCK + (u32)(((u64)alen * FM_RESTORE_FACTOR + FM_BLOCK - 1) / FM_BLOCK);
	return n > FM_OVERLAY_MIN_BLOCKS ? n : FM_OVERLAY_MIN_BLOCKS;
}

omng_fr fm_copy_decide(const struct fm_facts *f, u32 alen, s32 *target)
{
	return fm_write_decide(f, f->span, alen, target) | (f->span ? 0 : fm_refusals_common(f) & OMNG_FR_SPAN);
}

omng_fr fm_write_decide(const struct fm_facts *f, u32 span, u32 alen, s32 *target)
{
	omng_fr r = fm_refusals_common(f) & ~OMNG_FR_SPAN;
	s32 t = f->running >= 0 ? 1 - f->running : -1;
	*target = t;
	if (r & OMNG_FR_ONE_SLOT) {
		*target = -1;
		return r;
	}
	if (f->lay.kind == FM_L_SINGLE) {
		r |= OMNG_FR_SINGLE;
		*target = -1;
		return r;
	}
	if (t < 0 || f->lay.kind != FM_L_TWO) return r;
	r |= omng_fr_start(f->env_read, f->committed, t, false);
	if (f->flash_bad[t]) r |= OMNG_FR_RETIRED;
	u32 tsize = fm_slot_size(&f->lay, t);
	if (span && (span > tsize || !fm_overlay_fits(alen, tsize - span))) r |= OMNG_FR_NO_FIT;
	return r;
}

omng_fr fm_start_decide(const struct fm_facts *f, bool today, s32 *target)
{
	/* the size of the running firmware does not matter to starting the other one. Nor does the running slot's own flag, unless the
	 * other slot stops being startable meanwhile (today: its settings are written): then this one must be what starts */
	omng_fr r = fm_refusals_common(f) & ~(OMNG_FR_SPAN | (today ? 0 : OMNG_FR_RUNNING_INVALID));
	/* with its own settings the start is one write, and it goes to the copy that is not in use: when it fails nothing has changed. It
	 * stays open, for the owner whose running firmware does not work */
	if (!today) r &= ~OMNG_FR_ENV_COPY;
	s32 t = f->running >= 0 && f->lay.kind == FM_L_TWO ? 1 - f->running : -1;
	*target = r & OMNG_FR_ONE_SLOT ? -1 : t;
	if (r & OMNG_FR_ONE_SLOT) return r;
	if (f->lay.kind == FM_L_SINGLE) return r | OMNG_FR_SINGLE;
	if (t < 0) return r;
	bool whole = f->valid[t] == 1 || (today && f->valid[t] == 0 && f->start_marker == t);
	r |= f->flash_bad[t] ? OMNG_FR_RETIRED : whole ? 0 : OMNG_FR_TARGET_INVALID;
	if (today && f->lay.direct == t + 1) r |= OMNG_FR_STARTS_TARGET;       /* its flag would not keep a cut from starting it */
	return r;
}

bool fm_mks_raise(const char *now, u32 kernel, char *out, u32 cap)
{
	u32 v, want = (u32)(((u64)kernel + kernel / 10 + 0xffffu) & ~(u64)0xffffu);
	bool read = cu_uboot_hex(now, &v) == 0;
	if (read && v >= kernel) return false;
	snprintf(out, cap, "%s%x", read && now[0] == '0' && now[1] == 'x' ? "0x" : "", want);
	return true;
}

bool fm_name_ours(const char *name, char *rev, u32 cap)
{
	static const char pfx[] = "Peter-Pon r";
	rev[0] = 0;
	if (strncmp(name, pfx, sizeof pfx - 1)) return false;
	const char *p = name + sizeof pfx - 2, *e = p + 1;
	while (*e >= '0' && *e <= '9') e++;
	if (e == p + 1 || (*e && *e != ' ') || (u32)(e - p) >= cap) return false;
	memcpy(rev, p, (size_t)(e - p));
	rev[e - p] = 0;
	return true;
}

/* ============================================================================================== what writing takes */
void fm_speed_part(const char *part, struct fm_speed *s)
{
	memset(s, 0, sizeof *s);
	if (str_startswith(part, "s25fl128s")) *s = (struct fm_speed){ 120, 150, 7000, 'p' };
}

int fm_speed_parse(const char *text, const char *part, struct fm_speed *s)
{
	char p[32];
	unsigned e, w, a;
	char tail;
	if (sscanf(text, "%31s %u %u %u%c", p, &e, &w, &a, &tail) != 5 || tail != '\n' || !str_eq(p, part)) return -1;
	if (!e || !w || e > 60000 || w > 60000 || a > 600000) return -1;
	*s = (struct fm_speed){ e, w, a, 'm' };
	return 0;
}

u32 fm_speed_s(const struct fm_speed *s, u32 blocks, u32 span, bool settings)
{
	return (blocks * s->erase_ms + span * s->prog_ms + (settings ? 2 * s->arch_ms : 0) + 999) / 1000;
}

/* ============================================================================================== an image file's end */
static u32 rd32(const u8 *p);

int fm_trailers(const u8 *tail, u32 n, u32 file_len, u32 *body, u32 *crc_end, u32 *crc, const char **meta, u32 *mlen)
{
	u32 at = n;                                            /* the end of what is left of tail */
	*meta = NULL;
	*crc_end = 0;
	while (at >= FM_TRAILER && rd32(tail + at - 16) == 0x46577830u) {
		u32 size = rd32(tail + at - 4);
		if (size < FM_TRAILER || size > at) return -1;
		if (!*crc_end) *crc_end = file_len - (n - at) - FM_TRAILER, *crc = rd32(tail + at - 12);
		if (tail[at - 8] == 1 && size > FM_TRAILER + 8 && !*meta) {  /* FWIMAGE_INFO: 8 bytes of header, then the text */
			*meta = (const char *)tail + at - size + 8;
			*mlen = size - FM_TRAILER - 8;
		}
		at -= size;
	}
	*body = file_len - (n - at);
	return *meta ? 0 : -1;
}

/* "1.0" -> 1 and 0 */
static bool compat_num(const char *s, u32 v[2])
{
	char tail;
	return sscanf(s, "%u.%u%c", &v[0], &v[1], &tail) == 2;
}

int fm_meta_judge(const char *meta, u32 mlen, const char *device, const char *compat)
{
	struct jv doc, list, el;
	struct jit it;
	char ic[16] = "", dev[64];
	u32 have[2], want[2];
	bool found = false;
	if (!jv_strict(meta, mlen, 16, true, &doc)) return 4;
	jv_get_str(doc, "compat_version", ic, sizeof ic);
	if (!ic[0]) strlcpy(ic, "1.0", sizeof ic);
	if (!compat[0]) compat = "1.0";
	if (!jv_get(doc, str_eq(ic, "1.0") ? "supported_devices" : "new_supported_devices", &list) || !jit_start(list, &it)) return 4;
	while (jit_next(&it, NULL, &el)) found = found || (device[0] && jv_str(el, dev, sizeof dev) && str_eq(dev, device));
	if (!found) return 1;
	if (!compat_num(ic, want) || !compat_num(compat, have)) return str_eq(ic, compat) ? 0 : 2;
	return have[0] != want[0] ? 2 : have[1] != want[1] ? 3 : 0;
}

void fm_boundary_range(u32 span, u32 *lo, u32 *hi)
{
	*lo = *hi = 0;
	if (!span) return;
	u64 need = (u64)span + (u64)FM_OVERLAY_MIN_BLOCKS * FM_BLOCK;
	u64 l = FM_SLOT0_OFF + need, h = FM_FLASH_SIZE > need ? FM_FLASH_SIZE - need : 0;
	l = (l + FM_BLOCK - 1) & ~(u64)(FM_BLOCK - 1);
	h &= ~(u64)(FM_BLOCK - 1);
	if (l > h) return;
	*lo = (u32)l;
	*hi = (u32)h;
}

omng_fr fm_refusals_layout(const struct fm_facts *f)
{
	omng_fr r = fm_refusals_common(f);
	if (r & OMNG_FR_ONE_SLOT) return r;
	if (f->running != 0) r |= OMNG_FR_NOT_IMAGE0;
	if (f->lay.direct) r |= OMNG_FR_LAYOUT;
	return r | omng_fr_start(f->env_read, f->committed, -1, true);
}

omng_fr fm_layout_decide(const struct fm_facts *f, bool single, u32 b, u32 alen, u8 *op)
{
	omng_fr r = fm_refusals_layout(f);
	*op = FM_OP_NONE;
	if (r & OMNG_FR_ONE_SLOT) return r;
	if (!single && (b % FM_BLOCK || b <= FM_SLOT0_OFF || b >= FM_FLASH_SIZE)) return r | OMNG_FR_BOUNDARY;
	if (f->lay.kind == FM_L_UNSUPPORTED) return r;
	u32 cur = f->lay.b;
	if (single) *op = f->lay.kind == FM_L_SINGLE ? FM_OP_NONE : FM_OP_SINGLE;
	else if (f->lay.kind == FM_L_SINGLE) *op = FM_OP_SHRINK;
	else *op = b == cur ? FM_OP_NONE : b > cur ? FM_OP_GROW : FM_OP_SHRINK;
	if (*op == FM_OP_NONE) r |= OMNG_FR_SAME;
	if (f->span) {
		u64 need = (u64)f->span + (u64)FM_OVERLAY_MIN_BLOCKS * FM_BLOCK;
		u64 s0 = single ? FM_FLASH_SIZE - FM_SLOT0_OFF : b - FM_SLOT0_OFF, s1 = single ? need : FM_FLASH_SIZE - b;
		if (s0 < need || s1 < need) r |= OMNG_FR_NO_FIT;
		/* a shrink carries the settings into the new, smaller overlay: it must hold them and their restore */
		if (*op == FM_OP_SHRINK && s0 >= f->span && !fm_overlay_fits(alen, (u32)(s0 - f->span))) r |= OMNG_FR_NO_FIT;
		if (!single && (f->lay.mks > s0 || f->lay.mks > s1)) r |= OMNG_FR_MKS;
	}
	return r;
}

/* ============================================================================================== the JFFS2 settings image */
u32 fm_jffs2_crc(u32 crc, const void *p, u32 n)
{
	return ~crc32_ieee(~crc, p, n);
}

static const u8 CLEAN[FM_CLEAN_LEN] = OMNG_JFFS2_CLEAN;

void fm_clean_block(u8 blk[FM_BLOCK])
{
	memcpy(blk, CLEAN, sizeof CLEAN);
	memset(blk + sizeof CLEAN, 0xff, FM_BLOCK - sizeof CLEAN);
}

/* mtd's generator (package/system/mtd/src/jffs2.c), its control flow kept line for line so the bytes are the same */
struct jw {
	u8 *out;
	u32 cap, outlen;                           /* bytes "written" (whole blocks) */
	u8 blk[FM_BLOCK];
	u32 ofs;
	bool overflow;
};

static void jw_pad(struct jw *w, u32 size)
{
	if ((w->ofs % size == 0) && (w->ofs < FM_BLOCK)) return;
	if (w->ofs < FM_BLOCK) {
		memset(w->blk + w->ofs, 0xff, size - (w->ofs % size));
		w->ofs += size - (w->ofs % size);
	}
	w->ofs %= FM_BLOCK;
	if (w->ofs == 0) {
		if (w->out && w->outlen + FM_BLOCK <= w->cap) memcpy(w->out + w->outlen, w->blk, FM_BLOCK);
		else if (w->out) w->overflow = true;
		w->outlen += FM_BLOCK;
	}
}

static void jw_prep(struct jw *w);
static void jw_data(struct jw *w, const void *p, u32 len)
{
	if (w->ofs + len > FM_BLOCK) {
		jw_pad(w, FM_BLOCK);
		jw_prep(w);
	}
	if (p) memcpy(w->blk + w->ofs, p, len);
	else memset(w->blk + w->ofs, 0, len);          /* count mode (fm_jffs2_len): no data */
	w->ofs += len;
}

static void jw_prep(struct jw *w)
{
	if (w->ofs > 0) return;
	jw_data(w, CLEAN, sizeof CLEAN);
}

static void be16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void be32w(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

#define J_DIRENT 40u
#define J_INODE  68u
static u32 jw_run(struct jw *w, const struct fm_file *f)
{
	static const char name[] = "sysupgrade.tgz";
	const u32 nl = sizeof name - 1;
	u32 last_ino = 1, last_version = 0;
	/* add_dirent(name, DT_REG, 1) */
	jw_prep(w);
	last_ino++;
	u8 *de = w->blk + w->ofs;
	memset(de, 0, J_DIRENT);
	be16(de + 0, 0x1985);
	be16(de + 2, 0xE001);
	de[29] = 8;                                            /* DT_REG */
	be32w(de + 36, fm_jffs2_crc(0, name, nl));
	u32 ino = last_ino++;
	be32w(de + 20, ino);
	be32w(de + 12, 1);
	be32w(de + 4, J_DIRENT + nl);
	be32w(de + 8, fm_jffs2_crc(0, de, 8));
	be32w(de + 16, last_version++);
	de[28] = (u8)nl;
	be32w(de + 32, fm_jffs2_crc(0, de, J_DIRENT - 8));
	memcpy(de + J_DIRENT, name, nl);
	w->ofs += J_DIRENT + nl;
	jw_pad(w, 4);
	/* the file's inode nodes */
	u8 ri[J_INODE];
	memset(ri, 0, sizeof ri);
	be16(ri + 0, 0x1985);
	be16(ri + 2, 0xE002);
	be32w(ri + 12, ino);
	be32w(ri + 20, f->mode);
	be32w(ri + 28, f->len);
	be32w(ri + 32, f->atime);
	be32w(ri + 36, f->mtime);
	be32w(ri + 40, f->ctime);
	u32 pos = 0;
	for (;;) {
		int len;
		for (;;) {
			len = (int)(FM_BLOCK - (w->ofs % FM_BLOCK)) - (int)J_INODE;
			if (len > 128) break;
			jw_pad(w, FM_BLOCK);
			jw_prep(w);
		}
		if (len > 4096) len = 4096;
		u32 l = f->len - pos < (u32)len ? f->len - pos : (u32)len;
		if (!l) break;
		be32w(ri + 4, J_INODE + l);
		be32w(ri + 8, fm_jffs2_crc(0, ri, 8));
		be32w(ri + 16, ++last_version);
		be32w(ri + 44, pos);
		be32w(ri + 48, l);
		be32w(ri + 52, l);
		be32w(ri + 64, fm_jffs2_crc(0, ri, J_INODE - 8));
		be32w(ri + 60, f->data ? fm_jffs2_crc(0, f->data + pos, l) : 0);
		pos += l;
		jw_data(w, ri, J_INODE);
		jw_data(w, f->data ? f->data + pos - l : NULL, l);
		jw_pad(w, 4);
		jw_prep(w);
	}
	jw_pad(w, FM_BLOCK);
	return w->outlen;
}

static struct jw g_jw;
u32 fm_jffs2_len(u32 file_len)
{
	/* the layout depends on the length only: the same walk without output or data (count mode) */
	struct fm_file f = { NULL, file_len, 0, 0, 0, 0 };
	memset(&g_jw, 0, sizeof g_jw);
	return jw_run(&g_jw, &f);
}

u32 fm_jffs2_build(const struct fm_file *f, u8 *out, u32 cap)
{
	memset(&g_jw, 0, sizeof g_jw);
	g_jw.out = out;
	g_jw.cap = cap;
	u32 n = jw_run(&g_jw, f);
	return g_jw.overflow ? 0 : n;
}

/* ============================================================================================== the stash */
void fm_stash_header(u8 hdr[FM_STASH_HDR], const struct fm_stash_hdr *h)
{
	memset(hdr, 0, FM_STASH_HDR);
	be32w(hdr + 0, FM_STASH_MAGIC);
	be32w(hdr + 4, 2);
	be32w(hdr + 8, h->idx);
	be32w(hdr + 12, h->count);
	be32w(hdr + 16, h->len);
	be32w(hdr + 20, h->crc);
	be32w(hdr + 24, h->b);
	be32w(hdr + 28, crc32_ieee(0, hdr, 28));
}

static u32 rd32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

int fm_stash_parse(const u8 *hdr, struct fm_stash_hdr *h)
{
	if (rd32(hdr) != FM_STASH_MAGIC || rd32(hdr + 4) != 2 || rd32(hdr + 28) != crc32_ieee(0, hdr, 28)) return -1;
	h->idx = rd32(hdr + 8);
	h->count = rd32(hdr + 12);
	h->len = rd32(hdr + 16);
	h->crc = rd32(hdr + 20);
	h->b = rd32(hdr + 24);
	if (!h->len || h->len > FM_ARCHIVE_MAX || h->count != fm_stash_count(h->len) || h->idx >= h->count || h->b % FM_BLOCK)
		return -1;
	return 0;
}

bool fm_block_clean(const u8 *blk, u32 n)
{
	u32 i = n >= sizeof CLEAN && !memcmp(blk, CLEAN, sizeof CLEAN) ? sizeof CLEAN : 0;
	for (; i < n; i++)
		if (blk[i] != 0xff) return false;
	return true;
}

int fm_marker_compose(u32 b, u32 phase, u32 len, u32 crc, char *out, u32 cap)
{
	int n = snprintf(out, cap, "shrink:%x:%u:%u:%08x", b, phase, len, crc);
	return n < 0 || (u32)n >= cap ? -1 : 0;
}

int fm_marker_parse(const char *v, u32 *b, u32 *phase, u32 *len, u32 *crc)
{
	char tail;
	unsigned bb, ph, ln, cr;
	if (!v || sscanf(v, "shrink:%x:%u:%u:%8x%c", &bb, &ph, &ln, &cr, &tail) != 4) return -1;
	char again[96];
	if (fm_marker_compose(bb, ph, ln, cr, again, sizeof again) || !str_eq(again, v)) return -1;   /* canonical form only */
	if (ph < 1 || ph > 2 || !ln || ln > FM_ARCHIVE_MAX || bb % FM_BLOCK || bb <= FM_SLOT0_OFF || bb >= FM_FLASH_SIZE) return -1;
	*b = bb, *phase = ph, *len = ln, *crc = cr;
	return 0;
}

/* ============================================================================================== the tar header */
void fm_tar_header(u8 h[512], const char *name, u64 size, u32 mtime)
{
	memset(h, 0, 512);
	strlcpy((char *)h, name, 100);
	memcpy(h + 100, "0000644", 8);
	memcpy(h + 108, "0000000", 8);
	memcpy(h + 116, "0000000", 8);
	snprintf((char *)h + 124, 12, "%011llo", (unsigned long long)size);
	snprintf((char *)h + 136, 12, "%011o", mtime);
	memset(h + 148, ' ', 8);
	h[156] = '0';
	memcpy(h + 257, "ustar", 6);
	memcpy(h + 263, "00", 2);
	strlcpy((char *)h + 265, "root", 32);
	strlcpy((char *)h + 297, "root", 32);
	u32 sum = 0;
	for (u32 i = 0; i < 512; i++) sum += h[i];
	snprintf((char *)h + 148, 8, "%06o", sum);
	h[155] = ' ';
}
