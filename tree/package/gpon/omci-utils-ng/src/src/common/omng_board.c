/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE                                         /* memmem (glibc host builds; musl has it by default) */
#include "omng_board.h"
#include "str/str.h"
#include "sha256/sha256.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#include "omng_board_gen.h"

static const struct omng_board_row DEFAULT_ROW = { "default", "no board row", { NULL }, 0, { NULL }, 0, NULL, 0, false, "1", false,
						   NULL, 0, true, false, NULL, 0, 0, 0, NULL, { 0 }, 0, false, false, NULL, 0 };

const struct omng_board_row *omng_board_default(void) { return &DEFAULT_ROW; }

const struct omng_board_row *omng_board_by_id(const char *id)
{
	for (u32 i = 0; i < NBOARDS; i++)
		if (str_eq(BOARDS[i].id, id)) return &BOARDS[i];
	return NULL;
}

static u32 asc0_low2(const char *v)
{
	u32 r = 0, base = 10;
	if (!v) return 0;
	if (v[0] == '0' && v[1] == 'x' && isxdigit((unsigned char)v[2])) base = 16, v += 2;
	for (;; v++) {
		u32 d = *v >= '0' && *v <= '9' ? (u32)(*v - '0') : *v >= 'a' && *v <= 'f' ? (u32)(*v - 'a' + 10)
			: *v >= 'A' && *v <= 'F' ? (u32)(*v - 'A' + 10) : 16;
		if (d >= base) return r;
		r = (r * base + d) & 3;
	}
}

int omng_board_console(const struct omng_board_row *b, const char *v)
{
	if (b && b->asc0_bit0) return (asc0_low2(v) & 1) == 0;
	if (!v || !v[0]) return -1;
	return str_eq(v, "0");
}

bool omng_board_console_on(const struct omng_board_row *b, const char *v)
{
	return omng_board_console(b, v) == 1;
}

bool omng_board_stock_env(const struct omng_board_row *b, const char *name, const char *v)
{
	for (u32 i = 0; b && name && v && i < b->nstock_env; i++)
		if (str_eq(b->stock_env[i].name, name) && str_eq(b->stock_env[i].value, v)) return true;
	return false;
}

u32 omng_board_asc0_mode(const struct omng_board_row *b, const char *v)
{
	if (b && b->asc0_bit0) return asc0_low2(v);
	return !v ? 0 : str_eq(v, "3") ? 3 : str_eq(v, "2") ? 2 : str_eq(v, "1") ? 1 : 0;
}

static void hex(const u8 *h, char out[65])
{
	static const char d[] = "0123456789abcdef";
	for (u32 i = 0; i < 32; i++) { out[2 * i] = d[h[i] >> 4]; out[2 * i + 1] = d[h[i] & 15]; }
	out[64] = 0;
}

/* "U-Boot <release> (" in n bytes of p */
static bool banner_in(const void *p, size_t n, const char *release)
{
	char needle[96];
	int l = snprintf(needle, sizeof needle, "U-Boot %s (", release);
	return l > 0 && (size_t)l < sizeof needle && n >= (size_t)l && memmem(p, n, needle, (size_t)l) != NULL;
}

const struct omng_board_row *omng_board_match(const u8 *sha, const u8 *part, u32 plen, const char *ver, const char **basis)
{
	if (basis) *basis = "none";
	if (sha) {
		char hx[65];
		hex(sha, hx);
		for (u32 i = 0; i < NBOARDS; i++)
			for (u32 j = 0; j < BOARDS[i].nsha; j++)
				if (str_eq(BOARDS[i].sha[j], hx)) {
					if (basis) *basis = "uboot_sha256";
					return &BOARDS[i];
				}
	}
	if (part) {
		for (u32 i = 0; i < NBOARDS; i++)
			for (u32 j = 0; j < BOARDS[i].nrelease; j++)
				if (banner_in(part, plen, BOARDS[i].release[j])) {
					if (basis) *basis = "uboot_release";
					return &BOARDS[i];
				}
		return NULL;                                  /* the partition was read: the env never overrides its bytes */
	}
	if (ver)
		for (u32 i = 0; i < NBOARDS; i++)
			for (u32 j = 0; j < BOARDS[i].nrelease; j++)
				if (banner_in(ver, strlen(ver), BOARDS[i].release[j])) {
					if (basis) *basis = "env_ver";
					return &BOARDS[i];
				}
	return NULL;
}

bool omng_board_has_pad(const struct omng_board_row *b, u32 pin)
{
	for (u32 i = 0; b && i < b->nno_pads; i++)
		if (b->no_pads[i] == pin) return false;
	return true;
}

u32 omng_board_goi_text(const struct omng_board_row *b, const char *def, u32 len, char *out, u32 cap)
{
	if (!b || !b->ngoi || !def) return 0;
	strbuf sb;
	sb_init(&sb, out, cap);
	sb_putn(&sb, def, len);
	if (len && def[len - 1] != '\n') sb_putc(&sb, '\n');
	sb_printf(&sb, "\n# This module's board (%s): its own default values (the firmware's board table). A key in goi_config still wins.\n",
		  b->name);
	for (u32 i = 0; i < b->ngoi; i++) {
		bool first = true;
		for (u32 k = 0; k < i; k++) first &= !str_eq(b->goi[k].section, b->goi[i].section);
		if (!first) continue;                         /* one block per section, in the row's order */
		sb_printf(&sb, "config goi '%s'\n", b->goi[i].section);
		for (u32 k = i; k < b->ngoi; k++)
			if (str_eq(b->goi[k].section, b->goi[i].section))
				sb_printf(&sb, "\toption %s '%s'\n", b->goi[k].key, b->goi[k].value);
	}
	return sb_ok(&sb) ? (u32)sb.len : 0;
}

