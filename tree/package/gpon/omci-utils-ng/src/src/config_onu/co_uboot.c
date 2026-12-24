/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_uboot.h"
#include "../common/omng_board.h"
#include "../common/omng_bootslot.h"
#include "str/str.h"
#include "parse/parse.h"
#include "crc32/crc32.h"
#include "mtd/mtd.h"
#include <string.h>
#include <stdio.h>

/* ============================================================================================ small helpers */
static const char *nz(const char *s) { return s ? s : ""; }

static bool tokc(char c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
	       c == ',' || c == ':' || c == '=' || c == '/' || c == '+' || c == '-';
}

bool cu_token_ok(const char *t, u32 len)
{
	if (!len) return false;
	for (u32 i = 0; i < len; i++)
		if (!tokc(t[i])) return false;
	return true;
}

static bool teq(const char *t, u32 len, const char *lit) { return strlen(lit) == len && !memcmp(t, lit, len); }

static u32 keylen(const char *t, u32 len)
{
	for (u32 i = 0; i < len; i++)
		if (t[i] == '=') return i;
	return len;
}

static bool all_digits(const char *s, u32 min, u32 max)
{
	u32 n = 0;
	for (; s[n]; n++)
		if (s[n] < '0' || s[n] > '9') return false;
	return n >= min && n <= max;
}

int cu_uboot_hex(const char *s, u32 *v)
{
	if (!s || !s[0]) return -1;
	if (s[0] == '0' && s[1] == 'x' && hex_digit(s[2]) >= 0) s += 2;   /* lowercase x only, and only before a digit */
	u64 x = 0;
	for (; *s; s++) {
		int d = hex_digit(*s);
		if (d < 0) return -1;                  /* U-Boot stops here: *end != 0, `sf read` refuses the command */
		x = x << 4 | (u32)d;
		if (x > 0xffffffffu) return -1;        /* U-Boot's unsigned long is 32 bits: it would wrap, i.e. misread */
	}
	*v = (u32)x;
	return 0;
}

/* ============================================================================================ overlay */
static const char *ov_get(const void *ctx, const char *name)
{
	const struct cu_overlay *ov = ctx;
	for (u32 i = ov->d->n; i-- > 0;)
		if (str_eq(ov->d->name[i], name)) return ov->d->value[i] && ov->d->value[i][0] ? ov->d->value[i] : NULL;
	return cu_get(ov->base, name);
}

void cu_overlay_init(struct cu_env *out, struct cu_overlay *ov, const struct cu_env *base, const struct cu_diff *d)
{
	ov->base = base;
	ov->d = d;
	out->get = ov_get;
	out->ctx = ov;
}

/* ============================================================================================ templates */
#define FLASH_PFX "setenv bootargs"
#define MISC_PFX "setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype}"
#define MISC_SFX " ${mtdparts}"

/* " TOKEN" repeated over exactly [s, s+len); false on any other shape */
static bool split_tokens(const char *s, u32 len, struct cu_tokens *out)
{
	u32 i = 0;
	out->n = 0;
	while (i < len) {
		if (s[i] != ' ') return false;
		u32 b = ++i;
		while (i < len && s[i] != ' ') i++;
		if (!cu_token_ok(s + b, i - b) || out->n == CU_MAXTOK || i - b > 0xffff) return false;
		out->t[out->n] = s + b;
		out->len[out->n++] = (u16)(i - b);
	}
	return true;
}

bool cu_parse_flashargs(const char *v, struct cu_tokens *out)
{
	out->n = 0;
	u32 pl = sizeof FLASH_PFX - 1;
	if (!v || strncmp(v, FLASH_PFX, pl)) return false;
	if (split_tokens(v + pl, (u32)strlen(v + pl), out)) return true;
	out->n = 0;
	return false;
}

bool cu_parse_addmisc(const char *v, struct cu_tokens *out)
{
	out->n = 0;
	u32 pl = sizeof MISC_PFX - 1, sl = sizeof MISC_SFX - 1;
	if (!v) return false;
	u32 l = (u32)strlen(v);
	if (l < pl + sl || strncmp(v, MISC_PFX, pl) || strcmp(v + l - sl, MISC_SFX)) return false;
	if (split_tokens(v + pl, l - pl - sl, out)) return true;
	out->n = 0;
	return false;
}

/* RUN [";" RUN_STD] (co_uboot.h): retry = the stock-speed retry half, which U-Boot reaches only when the first bootm
 * RETURNED (or the first run failed: `&&` then skips that bootm and hush goes on after the `;`) */
static void boot_template(char *b, u32 cap, int slot, int addip, int retry)
{
	const char *ip = addip ? " addip" : "";
	if (retry)
		snprintf(b, cap, "run kernel%d_from_sf flashargs%s addmtdparts%d addmisc && bootm ${ram_addr};"
			    "run kernel%d_from_sf_std flashargs%s addmtdparts%d addmisc && bootm ${ram_addr}",
			    slot, ip, slot, slot, ip, slot);
	else
		snprintf(b, cap, "run kernel%d_from_sf flashargs%s addmtdparts%d addmisc && bootm ${ram_addr}", slot, ip, slot);
}

int cu_parse_boot(const char *v, int slot, bool *retry)
{
	char b[192];
	if (retry) *retry = false;
	if (!v) return -1;
	for (int r = 0; r < 2; r++)
		for (int a = 0; a < 2; a++) {
			boot_template(b, sizeof b, slot, a, r);
			if (!str_eq(v, b)) continue;
			if (retry) *retry = r;
			return a;
		}
	return -1;
}

static bool console_tok(const char *t, u32 len)
{
	static const char p[] = "console=ttyLTQ0,";
	u32 pl = sizeof p - 1;
	if (len <= pl || memcmp(t, p, pl)) return false;
	for (u32 i = pl; i < len; i++)
		if (t[i] < '0' || t[i] > '9') return false;
	return true;
}

static const char *const MANAGED[] = { "rootfstype=squashfs,jffs2", "maxvpes=1", "maxtcs=1", "ignore_loglevel",
				       "vpe1_load_addr=0x83f00000", "vpe1_mem=1M", "mem=63M", "init_debug=2", "no_gpei" };

bool cu_token_managed(const char *t, u32 len)
{
	if (console_tok(t, len)) return true;
	for (u32 i = 0; i < sizeof MANAGED / sizeof MANAGED[0]; i++)
		if (teq(t, len, MANAGED[i])) return true;
	return false;
}

void cu_parse(const struct cu_env *e, struct cu_parsed *p)
{
	p->flash_ok = cu_parse_flashargs(cu_get(e, "flashargs"), &p->flash);
	p->misc_ok = cu_parse_addmisc(cu_get(e, "addmisc"), &p->misc);
	p->addip[0] = cu_parse_boot(cu_get(e, "boot_image0"), 0, &p->retry[0]);
	p->addip[1] = cu_parse_boot(cu_get(e, "boot_image1"), 1, &p->retry[1]);
}

/* ============================================================================================ compose */
static const char *put_str(strbuf *sb, const char *pfx, const struct cu_tokens *t, const char *sfx)
{
	u32 at = sb->len;
	sb_puts(sb, pfx);
	for (u32 i = 0; i < t->n; i++) {
		sb_putc(sb, ' ');
		sb_putn(sb, t->t[i], t->len[i]);
	}
	sb_puts(sb, sfx);
	sb_putc(sb, 0);                         /* each string NUL-terminated inside buf */
	return sb_ok(sb) ? sb->buf + at : NULL;
}

static int add(struct cu_diff *d, const char *name, const char *value)
{
	if (d->n == CU_MAXCH) return -1;
	d->name[d->n] = name;
	d->value[d->n++] = value;
	return 0;
}

int cu_compose(const struct cu_env *e, const struct cu_draft *dr, struct cu_diff *out, char *buf, u32 cap)
{
	static const char *const bn[2] = { "boot_image0", "boot_image1" };
	struct cu_parsed p;
	strbuf sb;
	sb_init(&sb, buf, cap);
	cu_parse(e, &p);
	out->n = 0;
	if (dr->has_flash && p.flash_ok) {
		const char *v = put_str(&sb, FLASH_PFX, &dr->flash, "");
		if (!v) return -1;
		if (!str_eq(v, cu_get(e, "flashargs")) && add(out, "flashargs", v)) return -1;
	}
	if (dr->has_misc && p.misc_ok) {
		const char *v = put_str(&sb, MISC_PFX, &dr->misc, MISC_SFX);
		if (!v) return -1;
		if (!str_eq(v, cu_get(e, "addmisc")) && add(out, "addmisc", v)) return -1;
	}
	for (int s = 0; s < 2; s++) {
		if (dr->addip[s] < 0 || p.addip[s] < 0 || (dr->addip[s] ? 1 : 0) == p.addip[s]) continue;
		char b[192];
		boot_template(b, sizeof b, s, dr->addip[s], p.retry[s]);   /* the addip switch keeps the retry half as it is */
		u32 at = sb.len;
		sb_puts(&sb, b);
		sb_putc(&sb, 0);
		if (!sb_ok(&sb) || add(out, bn[s], sb.buf + at)) return -1;
	}
	for (u32 i = 0; i < dr->nset; i++)
		if (!str_eq(dr->set_value[i], cu_get(e, dr->set_name[i])) && add(out, dr->set_name[i], dr->set_value[i]))
			return -1;
	for (u32 i = 0; i < dr->ndel; i++)
		if (cu_get(e, dr->del[i]) && add(out, dr->del[i], NULL)) return -1;
	return 0;
}

/* ============================================================================================ the 100 MHz kernel read */
#define SF_PFX "sf probe 0"
static void sf_template(char *b, u32 cap, int slot, u32 arg)
{
	char a[16] = "";
	if (arg) snprintf(a, sizeof a, " %u", arg);
	snprintf(b, cap, SF_PFX "%s;sf read ${ram_addr} ${kernel%d_offs} ${max_kernel_size}", a, slot);
}

int cu_parse_sf(const char *v, int slot, u32 *arg)
{
	u32 pl = sizeof SF_PFX - 1, a = 0, n = 0;
	char b[112];
	if (!v || strncmp(v, SF_PFX, pl)) return -1;
	const char *q = v + pl;
	if (*q == ' ') {
		q++;
		if (*q < '1' || *q > '9') return -1;
		for (; *q >= '0' && *q <= '9'; q++, n++) {
			if (n == 9) return -1;
			a = a * 10 + (u32)(*q - '0');
		}
	}
	sf_template(b, sizeof b, slot, 0);
	if (!str_eq(q, b + pl)) return -1;       /* the rest is the bare template's tail, exactly */
	if (arg) *arg = a;
	return n ? 1 : 0;
}

/* kernelN_from_sf_std: absent or the stock text */
static bool sf_std_ok(const char *v, int slot)
{
	char b[112];
	if (!v) return true;
	sf_template(b, sizeof b, slot, 0);
	return str_eq(v, b);
}

static int put_one(strbuf *sb, struct cu_diff *out, const struct cu_env *e, const char *name, const char *want)
{
	const char *cur = cu_get(e, name);
	if (want ? str_eq(want, cur) : !cur) return 0;
	if (!want) return add(out, name, NULL);
	u32 at = sb->len;
	sb_puts(sb, want);
	sb_putc(sb, 0);
	return !sb_ok(sb) ? -1 : add(out, name, sb->buf + at);
}

int cu_sf_compose(const struct cu_env *e, int mode, struct cu_diff *out, char *buf, u32 cap, const char **why)
{
	static const char *const kn[2] = { "kernel0_from_sf", "kernel1_from_sf" };
	static const char *const sn[2] = { "kernel0_from_sf_std", "kernel1_from_sf_std" };
	static const char *const bn[2] = { "boot_image0", "boot_image1" };
	static const char *const wk[2][3] = {
		{ "kernel0_from_sf is not the stock script (sf probe 0[ HZ];sf read …): not rewritten",
		  "kernel0_from_sf_std is not the stock script: not rewritten", "boot_image0 is not the stock script: not rewritten" },
		{ "kernel1_from_sf is not the stock script (sf probe 0[ HZ];sf read …): not rewritten",
		  "kernel1_from_sf_std is not the stock script: not rewritten", "boot_image1 is not the stock script: not rewritten" } };
	strbuf sb;
	int addip[2];
	sb_init(&sb, buf, cap);
	out->n = 0;
	*why = NULL;
	if (mode != CU_SF_STOCK && mode != CU_SF_FAST && mode != CU_SF_FAST_ONLY) { *why = "unknown mode"; return -1; }
	/* recognise the WHOLE env first: nothing is composed for an env with one unknown script */
	for (int s = 0; s < 2; s++) {
		if (cu_parse_sf(cu_get(e, kn[s]), s, NULL) < 0) { *why = wk[s][0]; return -1; }
		if (!sf_std_ok(cu_get(e, sn[s]), s)) { *why = wk[s][1]; return -1; }
		if ((addip[s] = cu_parse_boot(cu_get(e, bn[s]), s, NULL)) < 0) { *why = wk[s][2]; return -1; }
	}
	const char *vf = cu_get(e, "verify");
	if (mode != CU_SF_STOCK && vf && vf[0] == 'n') {
		*why = "verify is off (bootm would check no CRC): the fast read is not set";
		return -1;
	}
	for (int s = 0; s < 2; s++) {
		char k[112], st[112], bt[192];
		sf_template(k, sizeof k, s, mode == CU_SF_STOCK ? 0 : CU_SF_FAST_ARG);
		sf_template(st, sizeof st, s, 0);
		boot_template(bt, sizeof bt, s, addip[s], mode == CU_SF_FAST);
		if (put_one(&sb, out, e, kn[s], k) || put_one(&sb, out, e, sn[s], mode == CU_SF_FAST ? st : NULL) ||
		    put_one(&sb, out, e, bn[s], bt)) {
			*why = "out of room";
			return -1;
		}
	}
	return 0;
}

int cu_defaults_compose(const struct cu_env *e, int sf_mode, struct cu_diff *out, char *buf, u32 cap, const char **why)
{
	if (cu_sf_compose(e, sf_mode, out, buf, cap, why)) return -1;
	if (str_eq(cu_get(e, "bootdelay"), CU_BOOTDELAY_STOCK) && add(out, "bootdelay", CU_BOOTDELAY_OURS)) {
		*why = "out of room";
		return -1;
	}
	return 0;
}

/* ============================================================================================ expand */
#define XV 8
static struct { char name[32]; char val[CU_LINE_MAX]; bool used; } g_xv[XV];
static char g_xcmd[9][CU_LINE_MAX];

static const char *xget(const struct cu_env *e, const char *name)
{
	for (u32 i = 0; i < XV; i++)
		if (g_xv[i].used && str_eq(g_xv[i].name, name)) return g_xv[i].val;
	return nz(cu_get(e, name));
}

static int xset(const char *name, const char *val)
{
	u32 free_ = XV;
	for (u32 i = 0; i < XV; i++) {
		if (g_xv[i].used && str_eq(g_xv[i].name, name)) { free_ = i; break; }
		if (!g_xv[i].used && free_ == XV) free_ = i;
	}
	if (free_ == XV || strlen(name) >= sizeof g_xv[0].name || strlen(val) >= sizeof g_xv[0].val) return -1;
	g_xv[free_].used = true;
	strlcpy(g_xv[free_].name, name, sizeof g_xv[0].name);
	strlcpy(g_xv[free_].val, val, sizeof g_xv[0].val);
	return 0;
}

static bool ws(char c) { return c == ' ' || c == '\t'; }

/* one word with ${x} substituted, appended to sb as whitespace-separated tokens (single spaces) */
static void subst_word(const struct cu_env *e, const char *w, u32 wl, strbuf *sb, bool *first)
{
	char tmp[CU_LINE_MAX];
	strbuf t;
	sb_init(&t, tmp, sizeof tmp);
	for (u32 i = 0; i < wl;) {
		if (w[i] == '$' && i + 1 < wl && w[i + 1] == '{') {
			u32 j = i + 2;
			while (j < wl && w[j] != '}') j++;
			if (j < wl) {
				char nm[64];
				u32 nl = j - i - 2;
				if (nl < sizeof nm) {
					memcpy(nm, w + i + 2, nl);
					nm[nl] = 0;
					sb_puts(&t, xget(e, nm));
				}
				i = j + 1;
				continue;
			}
		}
		sb_putc(&t, w[i++]);
	}
	if (!sb_ok(&t)) { sb->overflow = true; return; }
	for (const char *p = tmp; *p;) {
		while (*p && (ws(*p) || *p == '\n')) p++;
		if (!*p) break;
		const char *b = p;
		while (*p && !ws(*p) && *p != '\n') p++;
		if (!*first) sb_putc(sb, ' ');
		sb_putn(sb, b, (u32)(p - b));
		*first = false;
	}
}

static int xrun(const struct cu_env *e, const char *script, int depth);

static int xcmd(const struct cu_env *e, char *c, int depth)
{
	const char *w[64];
	u32 wl[64], n = 0;
	for (char *p = c; *p && n < 64;) {
		while (*p && ws(*p)) p++;
		if (!*p) break;
		w[n] = p;
		while (*p && !ws(*p)) p++;
		wl[n] = (u32)(p - w[n]);
		n++;
	}
	if (!n) return 0;
	if (wl[0] == 3 && !memcmp(w[0], "run", 3)) {
		for (u32 i = 1; i < n; i++) {
			char nm[64];
			if (wl[i] >= sizeof nm) continue;
			memcpy(nm, w[i], wl[i]);
			nm[wl[i]] = 0;
			if (xrun(e, xget(e, nm), depth + 1)) return -1;
		}
		return 0;
	}
	if (wl[0] == 6 && !memcmp(w[0], "setenv", 6) && n >= 2) {
		char nm[32], val[CU_LINE_MAX];
		strbuf sb;
		bool first = true;
		if (wl[1] >= sizeof nm) return 0;
		memcpy(nm, w[1], wl[1]);
		nm[wl[1]] = 0;
		sb_init(&sb, val, sizeof val);
		for (u32 i = 2; i < n; i++) subst_word(e, w[i], wl[i], &sb, &first);
		if (!sb_ok(&sb)) return -1;
		return xset(nm, val);
	}
	return 0;                                  /* sf, bootm, gpio, if/test … : not part of the line */
}

static int xrun(const struct cu_env *e, const char *script, int depth)
{
	if (depth > 8) return -1;
	if (strlcpy(g_xcmd[depth], script, CU_LINE_MAX) >= CU_LINE_MAX) return -1;
	char *s = g_xcmd[depth];
	for (char *p = s;;) {
		char *q = p;
		while (*q && *q != ';' && !(q[0] == '&' && q[1] == '&')) q++;
		char c = *q;
		*q = 0;
		if (xcmd(e, p, depth)) return -1;
		if (!c) break;
		p = q + (c == ';' ? 1 : 2);
	}
	return 0;
}

int cu_expand(const struct cu_env *e, int slot, char *out, u32 cap)
{
	char nm[16];
	for (u32 i = 0; i < XV; i++) g_xv[i].used = false;
	snprintf(nm, sizeof nm, "boot_image%d", slot);
	if (xrun(e, xget(e, nm), 0)) return -1;
	const char *v = xget(e, "bootargs");
	if (strlcpy(out, v, cap) >= cap) return -1;
	return (int)strlen(out);
}

/* ============================================================================================ the slot checker */
static u32 le32(const u8 *b) { return (u32)b[3] << 24 | (u32)b[2] << 16 | (u32)b[1] << 8 | b[0]; }

static bool all_ff(const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (b[i] != 0xff) return false;
	return true;
}

static bool tail_ok(cu_read_fn rd, void *ctx, u32 start, u32 end)
{
	static u8 b[4096];
	u32 off = end - 4096 > start && end > 4096 ? end - 4096 : start;
	long n = rd(ctx, off, b, sizeof b);
	return n > 0 && !all_ff(b, (u32)n);
}

/* reason codes (luci.gpon check_image's texts, in order): unreadable · empty · no_uimage · header_crc · not_mips_kernel ·
 * kernel_too_big · kernel_truncated · no_rootfs · rootfs_too_big · rootfs_truncated */
void cu_slot_check(cu_read_fn rd, void *ctx, u32 size, struct cu_slotfact *o)
{
	u8 h[64], sb[64];
	o->ok = false;
	o->kernel = o->root = o->end = 0;
	o->name[0] = 0;
	o->size = size;
	o->kind = 'b';
	if (rd(ctx, 0, h, 64) != 64) { o->reason = "unreadable"; return; }
	if (get_be32(h) != 0x27051956u) {
		o->kind = all_ff(h, 64) ? 'e' : 'b';
		o->reason = o->kind == 'e' ? "empty" : "no_uimage";
		return;
	}
	u32 hcrc = get_be32(h + 4);
	u8 hz[64];
	memcpy(hz, h, 64);
	memset(hz + 4, 0, 4);
	if (crc32_ieee(0, hz, 64) != hcrc) { o->reason = "header_crc"; return; }
	u32 i = 0;
	for (; i < 32 && h[32 + i]; i++) o->name[i] = (char)h[32 + i];
	o->name[i] = 0;
	while (i > 0 && o->name[i - 1] == ' ') o->name[--i] = 0;
	u32 lead = 0;
	while (o->name[lead] == ' ') lead++;
	if (lead) memmove(o->name, o->name + lead, strlen(o->name + lead) + 1);
	u32 ks = get_be32(h + 12);
	if (h[29] != 5 || h[30] != 2) { o->reason = "not_mips_kernel"; return; }
	if (!ks || (u64)64 + ks > size) { o->reason = "kernel_too_big"; return; }
	if (!tail_ok(rd, ctx, 64, 64 + ks)) { o->reason = "kernel_truncated"; return; }
	u64 sqoff = 0, used = 0;
	bool found = false;
	u32 offs[2] = { 64 + ks, (64 + ks + 0xffff) & ~0xffffu };
	for (u32 k = 0; k < 2 && !found; k++) {
		if (rd(ctx, offs[k], sb, 64) == 64 && !memcmp(sb, "hsqs", 4)) {
			sqoff = offs[k];
			used = le32(sb + 40);
			found = true;
			break;
		}
		u8 eb[40];
		if (rd(ctx, offs[k] + 1024, eb, 40) == 40 && le32(eb) == 0xE0F5E1E2u && eb[12] >= 9 && eb[12] <= 12) {
			sqoff = offs[k];
			used = (u64)le32(eb + 36) << eb[12];
			found = true;
		}
	}
	if (!found) { o->reason = "no_rootfs"; return; }
	if (!used || sqoff + used > size) { o->reason = "rootfs_too_big"; return; }
	if (!tail_ok(rd, ctx, (u32)sqoff, (u32)(sqoff + used))) { o->reason = "rootfs_truncated"; return; }
	o->ok = true;
	o->kernel = 64 + ks;
	o->root = (u32)sqoff;
	o->end = (u32)(sqoff + used);
	o->reason = "";
	static const char pfx[] = "MIPS OpenWrt Linux-", pp[] = "Peter-Pon ";
	o->kind = (str_startswith(o->name, pfx) && o->name[sizeof pfx - 1] >= '5' && o->name[sizeof pfx - 1] <= '9' &&
		   o->name[sizeof pfx] == '.') ? 'o' : 's';
	if (str_startswith(o->name, pp)) o->kind = 'o';
}

void cu_slots_from_proc_mtd(const char *text, u32 len, int idx[2], u32 size[2])
{
	struct mtd_row r[32];
	u32 n = mtd_rows(text, len, r, ARRAY_LEN(r));
	idx[0] = idx[1] = -1;
	size[0] = size[1] = 0;
	if (n > ARRAY_LEN(r)) return;                                  /* a table we cannot hold whole names nothing */
	for (int s = 0; s < 2; s++) {
		int i = mtd_row_find(r, n, s ? "image1" : "image0");
		if (i >= 0) { idx[s] = (int)r[i].idx; size[s] = r[i].size; }
	}
	int l = mtd_row_find(r, n, "linux");
	if (l < 0) return;
	/* the booting slot is "linux": by the names (lib/mtd), else — neither image0 nor image1 — by its length */
	int s = mtd_slot_by_names(r, n);
	if (s < 0 && mtd_row_find(r, n, "image0") == -1 && mtd_row_find(r, n, "image1") == -1) {
		/* the single-slot layout (`omng flash_map layout --single`): "linux" to the end of the flash, and BOTH slot
		 * definitions in the env name it (kernel1_offs = kernel0_offs, addmtdparts1 = addmtdparts0) — so both slots are it */
		if (r[l].size == 0xF40000) {
			idx[0] = idx[1] = (int)r[l].idx;
			size[0] = size[1] = r[l].size;
			return;
		}
		s = r[l].size == 0x740000 ? 0 : r[l].size == 0x800000 ? 1 : -1;
	}
	if (s >= 0) { idx[s] = (int)r[l].idx; size[s] = r[l].size; }
}

/* ============================================================================================ validate */
static void fnd(struct cu_findings *o, u8 level, const char *code, const char *arg)
{
	if (o->n == CU_MAXF) return;
	struct cu_finding *f = &o->f[o->n++];
	f->level = level;
	strlcpy(f->code, code, sizeof f->code);
	strlcpy(f->arg, nz(arg), sizeof f->arg);
}

static void fnd_slot(struct cu_findings *o, u8 level, const char *code, int s)
{
	char a[4] = { (char)('0' + s), 0 };
	fnd(o, level, code, a);
}

u32 cu_errors(const struct cu_findings *fs)
{
	u32 n = 0;
	for (u32 i = 0; i < fs->n; i++) n += fs->f[i].level == CU_ERROR;
	return n;
}

static const char *const SCRIPTS[4] = { "flashargs", "addmisc", "boot_image0", "boot_image1" };

void cu_validate(const struct cu_env *O, const struct cu_env *N, const struct cu_facts *F, struct cu_findings *out)
{
	static char line[CU_LINE_MAX];
	struct cu_parsed p;
	out->n = 0;
	cu_parse(N, &p);

	/* ---- slots: validity, committed */
	const char *vv[2], *vo[2], *bc = cu_get(N, "bootcmd");
	const s32 dir = omng_boot_direct(bc);
#define STARTABLE(s) (str_eq(vv[s], "1") || dir == (s))
	for (int s = 0; s < 2; s++) {
		char nm[20];
		snprintf(nm, sizeof nm, "image%d_is_valid", s);
		vv[s] = cu_get(N, nm);
		vo[s] = cu_get(O, nm);
		if (!str_eq(vv[s], "0") && !str_eq(vv[s], "1") && (dir < 0 || vv[s])) fnd_slot(out, CU_ERROR, "valid_format", s);
		if (!str_eq(vv[s], "1")) continue;
		if (!F->slot[s].present) fnd_slot(out, CU_CAUTION, "slot_unknown", s);
		else if (!F->slot[s].ok)
			fnd_slot(out, str_eq(vo[s], "1") ? CU_CAUTION : CU_ERROR, str_eq(vo[s], "1") ? "valid_bad_now" : "valid_bad", s);
	}
	if (dir < 0 && str_eq(vv[0], "0") && str_eq(vv[1], "0")) fnd(out, CU_ERROR, "valid_none", NULL);
	const s32 cs = omng_boot_slot(bc, cu_get(N, "committed_image"));
	if (cs < 0) fnd(out, CU_ERROR, "committed_format", NULL);
	else {
		if (!STARTABLE(cs)) fnd(out, CU_ERROR, "committed_invalid", NULL);
		else if (F->slot[cs].present && !F->slot[cs].ok) fnd_slot(out, CU_ERROR, "committed_bad", cs);
		else if (F->slot[cs].present && F->slot[cs].kind == 's') fnd(out, CU_CAUTION, "committed_stock", NULL);
	}

	/* ---- max_kernel_size */
	u32 mks;
	if (cu_uboot_hex(cu_get(N, "max_kernel_size"), &mks)) fnd(out, CU_ERROR, "mks_format", NULL);
	else {
		u32 maxk = 0, ram;
		for (int s = 0; s < 2; s++) {
			const struct cu_slotfact *sf = &F->slot[s];
			if (!STARTABLE(s) || !sf->present || !sf->ok) continue;
			if (mks < sf->kernel) fnd_slot(out, CU_ERROR, "mks_small", s);
			if (mks > sf->size) fnd_slot(out, CU_ERROR, "mks_big", s);
			if (sf->kernel > maxk) maxk = sf->kernel;
		}
		if (!cu_uboot_hex(cu_get(N, "ram_addr"), &ram) && (u64)ram + mks > CU_VPE1_BASE) fnd(out, CU_ERROR, "mks_vpe1", NULL);
		/* (kernel + kernel/4) rounded up to 64 KiB: platform.sh check 6's bound */
		if (maxk && (u64)mks > (((u64)maxk + maxk / 4 + 0xffffu) & ~(u64)0xffffu)) fnd(out, CU_INFO, "mks_slow", NULL);
	}

	/* ---- bootdelay, baudrate */
	const char *bd = cu_get(N, "bootdelay");
	int bdv = 1;                               /* "not zero" when absent or malformed */
	if (bd) {
		bool neg = bd[0] == '-';
		if (!all_digits(bd + neg, 1, 6)) fnd(out, CU_ERROR, "bootdelay_format", NULL);
		else {
			int v = 0;
			for (const char *q = bd + neg; *q; q++) v = v * 10 + (*q - '0');
			bdv = neg ? -v : v;
			if (bdv < 0) fnd(out, CU_ERROR, "bootdelay_negative", NULL);
			else if (bdv == 0) fnd(out, CU_DANGER, "bootdelay_zero", NULL);
			else if (bdv > 10) fnd(out, CU_CAUTION, "bootdelay_long", NULL);
		}
	}
	const char *br = cu_get(N, "baudrate");
	if (br) {
		static const char *const ok[] = { "9600", "19200", "38400", "57600", "115200" };
		bool in = false;
		for (u32 i = 0; i < 5; i++) in |= str_eq(br, ok[i]);
		if (!in) fnd(out, CU_ERROR, "baud_value", NULL);
		else if (!str_eq(br, cu_get(O, "baudrate"))) fnd(out, CU_CAUTION, "baud_change", NULL);
	}

	/* ---- the four scripts: template shape */
	bool shape[4] = { p.flash_ok, p.misc_ok, p.addip[0] >= 0, p.addip[1] >= 0 };
	for (int i = 0; i < 4; i++) {
		if (shape[i]) continue;
		const char *nv = cu_get(N, SCRIPTS[i]), *ov = cu_get(O, SCRIPTS[i]);
		if (!str_eq(nv, ov)) fnd(out, CU_ERROR, "script_template", SCRIPTS[i]);
		/* a value the board itself ships with (the board table's stock values: the G-010S-A's addmisc) is not a hand change */
		else if (omng_board_stock_env(F->board, SCRIPTS[i], ov)) fnd(out, CU_INFO, "stock_script", SCRIPTS[i]);
		else fnd(out, CU_INFO, "custom_script", SCRIPTS[i]);
	}
	/* kernelN_from_sf / kernelN_from_sf_std: only a CHANGE is judged; the retry half needs the stock script */
	for (int s = 0; s < 2; s++) {
		char nm[24], sn[24], bn[16];
		snprintf(nm, sizeof nm, "kernel%d_from_sf", s);
		snprintf(sn, sizeof sn, "kernel%d_from_sf_std", s);
		snprintf(bn, sizeof bn, "boot_image%d", s);
		bool chk = !str_eq(cu_get(N, nm), cu_get(O, nm)), chs = !str_eq(cu_get(N, sn), cu_get(O, sn));
		if (chk && cu_parse_sf(cu_get(N, nm), s, NULL) < 0) fnd(out, CU_ERROR, "script_template", nm);
		if (chs && !sf_std_ok(cu_get(N, sn), s)) fnd(out, CU_ERROR, "script_template", sn);
		if (p.addip[s] >= 0 && p.retry[s] && (!cu_get(N, sn) || !sf_std_ok(cu_get(N, sn), s))) {
			if (chs || !str_eq(cu_get(N, bn), cu_get(O, bn))) fnd_slot(out, CU_ERROR, "sf_fallback", s);
			else fnd_slot(out, CU_DANGER, "sf_fallback_now", s);
		}
	}

	/* ---- tokens */
	const char *tt[2 * CU_MAXTOK];
	u32 tl[2 * CU_MAXTOK], nt = 0;
	for (u32 i = 0; i < p.flash.n; i++) tt[nt] = p.flash.t[i], tl[nt++] = p.flash.len[i];
	for (u32 i = 0; i < p.misc.n; i++) tt[nt] = p.misc.t[i], tl[nt++] = p.misc.len[i];
	const char *kk[2 * CU_MAXTOK + 4];
	u32 kl[2 * CU_MAXTOK + 4], nk = 0;
	for (u32 i = 0; i < nt; i++) kk[nk] = tt[i], kl[nk++] = keylen(tt[i], tl[i]);
	if (p.misc_ok) {
		static const char *const fixed[] = { "ethaddr", "machtype", "mtdparts" };
		for (u32 i = 0; i < 3; i++) kk[nk] = fixed[i], kl[nk++] = (u32)strlen(fixed[i]);
	}
	if (p.addip[0] == 1 || p.addip[1] == 1) kk[nk] = "ip", kl[nk++] = 2;
	/* one token_dup per key, in the order the keys first appear */
	for (u32 i = 0; i < nk; i++) {
		u32 c = 0, first = i;
		for (u32 j = 0; j < nk; j++) {
			if (kl[j] != kl[i] || memcmp(kk[j], kk[i], kl[i])) continue;
			c++;
			if (j < first) first = j;
		}
		bool kern = false;
		for (u32 j = 0; j < nk && j < nt; j++)     /* an EXTRA token with a key the kernel appends */
			if (kl[j] == kl[i] && !memcmp(kk[j], kk[i], kl[i]) && !cu_token_managed(tt[j], tl[j]))
				kern |= teq(kk[i], kl[i], "maxvpes") || teq(kk[i], kl[i], "maxtcs") || teq(kk[i], kl[i], "rootfstype");
		if ((c < 2 && !kern) || first != i) continue;
		char k[40];
		snprintf(k, sizeof k, "%.*s", (int)(kl[i] < 36 ? kl[i] : 36), kk[i]);
		fnd(out, CU_ERROR, "token_dup", k);
	}
	bool mem_bad = false, gpei = false, con = false;
	u32 trio = 0;
	const char *cons = NULL;
	u32 consl = 0;
	for (u32 i = 0; i < nt; i++) {
		if (keylen(tt[i], tl[i]) == 3 && !memcmp(tt[i], "mem", 3) && !teq(tt[i], tl[i], "mem=63M")) mem_bad = true;
		if (teq(tt[i], tl[i], "no_gpei")) gpei = true;
		if (teq(tt[i], tl[i], "vpe1_load_addr=0x83f00000")) trio |= 1;
		if (teq(tt[i], tl[i], "vpe1_mem=1M")) trio |= 2;
		if (teq(tt[i], tl[i], "mem=63M")) trio |= 4;
		if (console_tok(tt[i], tl[i]) && !con) { con = true; cons = tt[i]; consl = tl[i]; }
	}
	bool both = p.flash_ok && p.misc_ok;
	if (mem_bad) fnd(out, CU_DANGER, "mem_value", NULL);
	if (both && trio != 7) fnd(out, CU_DANGER, "vpe1_removed", NULL);
	if (gpei) fnd(out, CU_DANGER, "no_gpei", NULL);
	if (con && br) {
		static const u32 pl = sizeof "console=ttyLTQ0," - 1;
		if (consl - pl != strlen(br) || memcmp(cons + pl, br, consl - pl)) fnd(out, CU_ERROR, "console_baud", NULL);
	}

	/* ---- line length per valid slot */
	for (int s = 0; s < 2; s++) {
		if (!STARTABLE(s)) continue;
		int l = cu_expand(N, s, line, sizeof line);
		if (l < 0 || (u32)l > CU_KNOWN_GOOD_LEN) fnd_slot(out, CU_CAUTION, "line_long", s);
	}

	/* ---- cross-checks */
	int console = omng_board_console(F->board, cu_get(N, "asc0"));
	if (both && console == 1 && !con) fnd(out, CU_CAUTION, "console_off", NULL);
	if (console == 0 && con) fnd(out, CU_CAUTION, "console_unused", NULL);
	if (both && bd && bdv == 0 && !con) fnd(out, CU_DANGER, "no_recovery", NULL);
	static const char *const UNUSED[] = { "mib_file", "omci_iop_mask" };
	for (u32 i = 0; i < ARRAY_LEN(UNUSED); i++)
		if (cu_get(N, UNUSED[i])) fnd(out, CU_INFO, "unused_variable", UNUSED[i]);
	const char *es = cu_get(N, "ploam_emergency_stop_state");
	if (es && !str_eq(es, "0")) fnd(out, CU_DANGER, "emergency_stop", NULL);
	if (F->identical == 0) fnd(out, CU_INFO, "copies_differ", NULL);   /* normal after any write: the other copy keeps the old values */
}

/* ============================================================================================ the write path */
static const char *const SET_NAMES[] = { "bootdelay", "baudrate", "committed_image", "image0_is_valid", "image1_is_valid",
					 "max_kernel_size", "flashargs", "addmisc", "boot_image0", "boot_image1",
					 "kernel0_from_sf", "kernel1_from_sf" };   /* the last two: the U-Boot kernel read */
static const char *const SETDEL_NAMES[] = { "kernel0_from_sf_std", "kernel1_from_sf_std" };   /* the retry's stock read */
static const char *const DEL_NAMES[] = { "mib_file", "omci_iop_mask", "ploam_emergency_stop_state" };
static const char *const BASE_EXTRA[] = { "asc0", "ram_addr", "kernel0_offs", "kernel1_offs" };

int cu_allowed(const char *name)
{
	for (u32 i = 0; i < sizeof SET_NAMES / sizeof SET_NAMES[0]; i++)
		if (str_eq(name, SET_NAMES[i])) return 1;
	for (u32 i = 0; i < sizeof SETDEL_NAMES / sizeof SETDEL_NAMES[0]; i++)
		if (str_eq(name, SETDEL_NAMES[i])) return 3;
	for (u32 i = 0; i < sizeof DEL_NAMES / sizeof DEL_NAMES[0]; i++)
		if (str_eq(name, DEL_NAMES[i])) return 2;
	return 0;
}

static u32 hash_one(u32 crc, const struct cu_env *e, const char *n)
{
	const char *v = cu_get(e, n);
	crc = crc32_ieee(crc, n, strlen(n));
	if (v) {
		crc = crc32_ieee(crc, "=", 1);
		crc = crc32_ieee(crc, v, strlen(v));
	}
	return crc32_ieee(crc, "\n", 1);
}

void cu_base_hash(const struct cu_env *e, char out[9])
{
	u32 c = 0;
	for (u32 i = 0; i < sizeof SET_NAMES / sizeof SET_NAMES[0]; i++) c = hash_one(c, e, SET_NAMES[i]);
	for (u32 i = 0; i < sizeof SETDEL_NAMES / sizeof SETDEL_NAMES[0]; i++) c = hash_one(c, e, SETDEL_NAMES[i]);
	for (u32 i = 0; i < sizeof DEL_NAMES / sizeof DEL_NAMES[0]; i++) c = hash_one(c, e, DEL_NAMES[i]);
	for (u32 i = 0; i < sizeof BASE_EXTRA / sizeof BASE_EXTRA[0]; i++) c = hash_one(c, e, BASE_EXTRA[i]);
	snprintf(out, 9, "%08x", c);
}

int cu_parse_batch(char *text, struct cu_diff *d, const char **why)
{
	d->n = 0;
	for (char *p = text; *p;) {
		char *e = p;
		while (*e && *e != '\n') e++;
		char c = *e;
		*e = 0;
		if (e > p && e[-1] == '\r') e[-1] = 0;
		if (*p && *p != '#') {
			char *eq = strchr(p, '=');
			if (eq) *eq = 0;
			u32 nl = (u32)strlen(p);
			bool ok = nl >= 1 && nl <= 63;
			for (u32 i = 0; i < nl && ok; i++)
				ok = (p[i] >= 'A' && p[i] <= 'Z') || (p[i] >= 'a' && p[i] <= 'z') || (p[i] >= '0' && p[i] <= '9') || p[i] == '_';
			if (!ok) { *why = "a name is not [A-Za-z0-9_]{1,63}"; return -1; }
			const char *v = eq && eq[1] ? eq + 1 : NULL;
			for (const char *q = v; q && *q; q++)
				if ((u8)*q < 0x20 || (u8)*q == 0x7f) { *why = "a value holds a control character"; return -1; }
			for (u32 i = 0; i < d->n; i++)
				if (str_eq(d->name[i], p)) { *why = "a name is given twice"; return -1; }
			if (d->n == CU_MAXCH) { *why = "too many names"; return -1; }
			d->name[d->n] = p;
			d->value[d->n++] = v;
		}
		if (!c) break;
		p = e + 1;
	}
	return 0;
}
