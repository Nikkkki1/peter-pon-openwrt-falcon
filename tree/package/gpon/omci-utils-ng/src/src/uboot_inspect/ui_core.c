/* SPDX-License-Identifier: GPL-2.0-only */
#include "ui.h"
#include "omng_status.h"
#include "str/str.h"
#include "crc32/crc32.h"
#include <string.h>
#include <stdio.h>
#include <time.h>

void ui_init(struct ui *u, const u8 *buf, u32 len, u64 dev_bytes)
{
	memset(u, 0, sizeof *u);
	u->buf = buf;
	u->len = len;
	u->dev_bytes = dev_bytes;
}

void ui_error(struct ui *u, const char *code)
{
	for (u32 i = 0; i < u->nerr; i++)
		if (str_eq(u->err[i], code)) return;
	if (u->nerr < UI_MAX_ERRS - 1) u->err[u->nerr++] = code;
	else if (u->nerr == UI_MAX_ERRS - 1) u->err[u->nerr++] = "errors_truncated";
}

/* ------------------------------------------------------------------------------------------------ strings */
static bool printable(u8 c)
{
	return c >= 0x20 && c < 0x7f;
}

static bool is_digit(u8 c)
{
	return c >= '0' && c <= '9';
}

/* the printable NUL-terminated string that starts at off: its length, or 0 when it is not one (a byte that is not
 * printable before the NUL, no NUL inside buf, or longer than max) */
static u32 cstr_at(const struct ui *u, u32 off, u32 max)
{
	u32 i = off;
	while (i < u->len && i - off <= max) {
		u8 c = u->buf[i];
		if (!c) return i - off;
		if (!printable(c)) return 0;
		i++;
	}
	return 0;
}

static const u8 *find(const u8 *h, u32 hn, const char *needle, u32 from)
{
	u32 n = (u32)strlen(needle);
	for (u32 i = from; i + n <= hn; i++)
		if (h[i] == (u8)needle[0] && memcmp(h + i, needle, n) == 0) return h + i;
	return NULL;
}

/* "U-Boot <release> (<Mon DD YYYY> - <HH:MM:SS>)<ident>" — U-Boot's version_string (version.h: "U-Boot " PLAIN_VERSION
 * " (" U_BOOT_DATE " - " U_BOOT_TIME ")" CONFIG_IDENT_STRING). release.len stays 0 when the text does not parse. */
static void parse_banner(const struct ui *u, struct ui_banner *b)
{
	const u8 *s = u->buf + b->text.off;
	u32 n = b->text.len, i = 7;                      /* after "U-Boot " */
	u32 r0 = i;
	while (i < n && s[i] != ' ') i++;
	if (i == r0 || i + 2 >= n || s[i + 1] != '(') return;
	u32 r1 = i;
	u32 d0 = i + 2, d1;
	/* the date: "Mon DD YYYY" (11 bytes) */
	if (d0 + 11 > n) return;
	for (u32 k = 0; k < 11; k++) {
		u8 c = s[d0 + k];
		bool ok = (k < 3) ? ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) : (k == 3 || k == 6) ? c == ' ' : (is_digit(c) || (k == 4 && c == ' '));
		if (!ok) return;
	}
	d1 = d0 + 11;
	if (d1 + 3 + 8 + 1 > n || memcmp(s + d1, " - ", 3) != 0) return;
	u32 t0 = d1 + 3;
	for (u32 k = 0; k < 8; k++) {
		u8 c = s[t0 + k];
		if ((k == 2 || k == 5) ? c != ':' : !is_digit(c)) return;
	}
	if (s[t0 + 8] != ')') return;
	b->release = (struct ui_str){ b->text.off + r0, r1 - r0 };
	b->date = (struct ui_str){ b->text.off + d0, 11 };
	b->time = (struct ui_str){ b->text.off + t0, 8 };
	b->ident = (struct ui_str){ b->text.off + t0 + 9, n - (t0 + 9) };
}

static void scan_banners(struct ui *u)
{
	for (const u8 *p = find(u->buf, u->used, "U-Boot ", 0); p; p = find(u->buf, u->used, "U-Boot ", (u32)(p - u->buf) + 1)) {
		u32 off = (u32)(p - u->buf);
		if (off + 8 > u->used) break;
		/* a version, not a message: "U-Boot " + a digit or "SPL " */
		if (!is_digit(p[7]) && !(off + 11 <= u->used && memcmp(p + 7, "SPL ", 4) == 0)) continue;
		u32 n = cstr_at(u, off, UI_STR_MAX);
		if (!n) continue;
		if (u->nbanners == UI_MAX_BANNERS) {
			ui_error(u, "banners_truncated");
			break;
		}
		struct ui_banner *b = &u->banners[u->nbanners++];
		memset(b, 0, sizeof *b);
		b->text = (struct ui_str){ off, n };
		parse_banner(u, b);
	}
}

/* every NUL-delimited printable string of used: the toolchain strings, "Board: ", the build name after "%s, Build: %s",
 * the prompt (a short string ending in "=> ") — the first of each */
#define UI_BUILD_GAP 16u    /* the build name is the C string that starts at most this many bytes after "%s, Build: %s" */
static bool text_char(u8 c)
{
	return printable(c) || c == '\n' || c == '\r' || c == '\t';
}

static bool space(u8 c)
{
	return c == ' ' || c == '\n' || c == '\r' || c == '\t';
}

/* every NUL-delimited C string of used (printable + \n \r \t, starting after a NUL): the first compiler string
 * ("…gcc… (" — U-Boot's CC_VERSION_STRING), "GNU ld …", "Board: <x>", the build name (the identifier string at most
 * UI_BUILD_GAP bytes after the format "…%s, Build: %s…"), the prompt (a short string ending in "=> "); a string holding
 * '%' is a format, never one of them. Reported without the surrounding white space (the prompt as it is). */
static void scan_strings(struct ui *u)
{
	bool build_next = false;
	u32 build_end = 0;
	u32 i = 0;
	while (i < u->used) {
		if (!text_char(u->buf[i])) {
			i++;
			continue;
		}
		u32 s = i;
		while (i < u->used && text_char(u->buf[i])) i++;
		if (build_next && s > build_end + UI_BUILD_GAP) build_next = false;
		/* a C string: NUL-terminated, starting after a NUL (or at 0) — otherwise it is binary data */
		if (i >= u->used || u->buf[i] != 0 || (s > 0 && u->buf[s - 1] != 0) || i - s > UI_STR_MAX) {
			build_next = false;
			continue;
		}
		const u8 *raw = u->buf + s;
		u32 rawn = i - s;
		u32 ts = s, te = i;                          /* the trimmed view */
		while (ts < te && space(u->buf[ts])) ts++;
		while (te > ts && space(u->buf[te - 1])) te--;
		const u8 *p = u->buf + ts;
		u32 n = te - ts;
		struct ui_str str = { ts, n };
		bool fmt = find(raw, rawn, "%", 0) != NULL;
		bool oneline = n && !find(p, n, "\n", 0) && !find(p, n, "\r", 0);
		if (build_next) {
			bool ident = n >= 2 && n <= 64 && n == rawn;
			for (u32 k = 0; ident && k < n; k++)
				ident = (p[k] >= 'a' && p[k] <= 'z') || (p[k] >= 'A' && p[k] <= 'Z') || is_digit(p[k]) || p[k] == '_' ||
				        p[k] == '-';
			if (ident && !u->build.len) u->build = str;
			build_next = false;
		}
		if (!fmt && oneline) {
			if (!u->compiler.len && n > 6) {
				const u8 *g = find(p, n, "gcc", 0), *par = find(p, n, " (", 0);
				if (g && par && par > g) u->compiler = str;
			}
			if (!u->linker.len && n > 7 && memcmp(p, "GNU ld ", 7) == 0) u->linker = str;
			if (!u->board.len && n > 7 && memcmp(p, "Board: ", 7) == 0) u->board = (struct ui_str){ ts + 7, n - 7 };
			if (!u->prompt.len && rawn >= 4 && rawn <= 32 && memcmp(raw + rawn - 3, "=> ", 3) == 0 &&
			    !find(raw, rawn, "\n", 0))
				u->prompt = (struct ui_str){ s, rawn };
		}
		if (find(raw, rawn, "%s, Build: %s", 0)) {
			build_next = true;
			build_end = i;
		}
	}
}

/* ------------------------------------------------------------------------------------------------ default env */
static bool name_first(u8 c)
{
	return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static bool name_char(u8 c)
{
	return name_first(c) || is_digit(c) || c == '.' || c == '#' || c == '-' || c == ':';
}

/* buf[s..e) as "name=value": the name length, or 0 when it is not an env entry */
static u32 entry_ok(const struct ui *u, u32 s, u32 e)
{
	if (e <= s || !name_first(u->buf[s])) return 0;
	u32 i = s;
	while (i < e && name_char(u->buf[i])) i++;
	if (i == e || u->buf[i] != '=' || i - s > UI_NAME_MAX) return 0;
	u32 nlen = i - s;
	if (e - i - 1 > UI_VALUE_MAX) return 0;
	for (i++; i < e; i++) {
		u8 c = u->buf[i];
		if (!printable(c) && c != '\t' && c != '\n' && c != '\r') return 0;
	}
	return nlen;
}

/* the env whose empty terminator is the NUL at z (buf[z-1] is the NUL ending its last entry): walk back over the
 * entries. The first entry may begin with bytes that are not part of it (the block is not always preceded by a NUL):
 * then the LONGEST valid suffix of that string is the entry (trimmed). Returns the entry count found (0 = none). */
static u32 walk_block(const struct ui *u, u32 z, u32 *first, bool *trimmed)
{
	u32 e = z - 1, count = 0;
	*trimmed = false;
	for (;;) {
		u32 s = e;
		while (s > 0 && u->buf[s - 1] != 0 && e - s <= UI_NAME_MAX + 1 + UI_VALUE_MAX) s--;
		if (entry_ok(u, s, e)) {
			count++;
			*first = s;
			if (s == 0) break;
			if (u->buf[s - 1] != 0) break;             /* the string is longer than any entry may be */
			e = s - 1;
			if (e == 0 || u->buf[e - 1] == 0) break;    /* an empty string before it: the start of the block */
			continue;
		}
		/* not a whole entry: its longest valid suffix is the block's first entry (or there is none). A suffix lies
		 * inside the run of value bytes that ends at e, so only its NAME is checked per start (bounded, linear). */
		u32 p = e;
		while (p > s && (printable(u->buf[p - 1]) || u->buf[p - 1] == '\t' || u->buf[p - 1] == '\n' ||
		                 u->buf[p - 1] == '\r'))
			p--;
		for (u32 t = p; t < e; t++) {
			if (!name_first(u->buf[t])) continue;
			u32 i = t;
			while (i < e && i - t <= UI_NAME_MAX && name_char(u->buf[i])) i++;
			if (i < e && u->buf[i] == '=' && i - t <= UI_NAME_MAX && e - i - 1 <= UI_VALUE_MAX) {
				count++;
				*first = t;
				*trimmed = true;
				break;
			}
		}
		break;
	}
	return count;
}

static void fill_block(struct ui *u, struct ui_block *b, u32 first, u32 z)
{
	b->off = first;
	b->bytes = z + 1 - first;
	b->count = 0;
	b->cut = false;
	u32 s = first;
	while (s < z) {
		u32 e = s;
		while (e < z && u->buf[e]) e++;
		u32 nlen = entry_ok(u, s, e);
		if (b->count == UI_MAX_ENTRIES) {
			b->cut = true;
			ui_error(u, "env_truncated");
			break;
		}
		b->e[b->count++] = (struct ui_entry){ s, nlen, e - s - nlen - 1 };
		s = e + 1;
	}
}

static void scan_env(struct ui *u)
{
	/* z = an empty string's NUL that follows the NUL of a non-empty string: the end of a candidate block */
	for (u32 z = 2; z < u->used; z++) {
		if (u->buf[z] || u->buf[z - 1] || !u->buf[z - 2]) continue;
		u32 first;
		bool trimmed;
		u32 n = walk_block(u, z, &first, &trimmed);
		if (n < UI_ENV_MIN) continue;
		if (u->nblocks == UI_MAX_BLOCKS) {
			ui_error(u, "env_blocks_truncated");
			return;
		}
		struct ui_block *b = &u->blocks[u->nblocks++];
		b->trimmed = trimmed;
		fill_block(u, b, first, z);
	}
	if (!u->nblocks) ui_error(u, "no_default_env");
}

/* the copy at index i holds the same entries as copy 0 */
static bool same_as_first(const struct ui *u, u32 i)
{
	const struct ui_block *a = &u->blocks[0], *b = &u->blocks[i];
	if (a->count != b->count || a->cut != b->cut) return false;
	for (u32 k = 0; k < a->count; k++) {
		u32 la = a->e[k].nlen + 1 + a->e[k].vlen, lb = b->e[k].nlen + 1 + b->e[k].vlen;
		if (la != lb || a->e[k].nlen != b->e[k].nlen || memcmp(u->buf + a->e[k].off, u->buf + b->e[k].off, la)) return false;
	}
	return true;
}

/* the U-Boot ENVIRONMENT partition (/dev/mtd1 here) is not U-Boot. Given it, the scan below found its
 * SAVED settings and reported them as U-Boot's compiled-in "default_env". It is refused plainly instead (error
 * env_partition; nothing is reported from it as U-Boot). Recognised by what U-Boot writes there: at offset 0 a CRC-32 of
 * the environment area, then (redundant layout) a flag byte, then the name=value strings — DATA, a Falcon module's mtd1: the
 * big-endian CRC over 0x10000 - 5 bytes matches at 0x0 and at 0x40000, flags 0x00 / 0x01. Any common environment size
 * (8 KiB.. 256 KiB), either header (4 = single copy, 5 = redundant) and either byte order is accepted; a U-Boot image
 * starts with code, so its first word is never the CRC of what follows. */
static bool env_partition_crc(const struct ui *u)
{
	static const u32 sizes[] = { 0x2000u, 0x4000u, 0x8000u, 0x10000u, 0x20000u, 0x40000u };
	if (u->len < 8) return false;
	u32 be = ((u32)u->buf[0] << 24) | ((u32)u->buf[1] << 16) | ((u32)u->buf[2] << 8) | u->buf[3];
	u32 le = ((u32)u->buf[3] << 24) | ((u32)u->buf[2] << 16) | ((u32)u->buf[1] << 8) | u->buf[0];
	for (u32 hdr = 4; hdr <= 5; hdr++) {
		u32 crc = 0, at = hdr;                     /* chained: each size extends the previous CRC */
		for (u32 i = 0; i < sizeof sizes / sizeof sizes[0] && sizes[i] <= u->len; i++) {
			crc = crc32_ieee(crc, u->buf + at, sizes[i] - at);
			at = sizes[i];
			if (crc == be || crc == le) return true;
		}
	}
	return false;
}

/* ------------------------------------------------------------------------------------------------ inspect */
void ui_inspect(struct ui *u)
{
	u32 used = u->len;
	while (used > 0 && u->buf[used - 1] == 0xFF) used--;
	u->used = used;

	struct ui_md5 m;
	struct ui_sha256 h;
	ui_md5_init(&m);
	ui_sha256_init(&h);
	ui_md5_update(&m, u->buf, used);
	ui_sha256_update(&h, u->buf, used);
	struct ui_md5 m2 = m;
	struct ui_sha256 h2 = h;
	ui_md5_final(&m, u->d_used.md5);
	ui_sha256_final(&h, u->d_used.sha256);
	ui_md5_update(&m2, u->buf + used, u->len - used);
	ui_sha256_update(&h2, u->buf + used, u->len - used);
	ui_md5_final(&m2, u->d_whole.md5);
	ui_sha256_final(&h2, u->d_whole.sha256);
	u->hashed = true;

	if (!used) {
		ui_error(u, "erased");
		return;
	}
	if (env_partition_crc(u)) {
		ui_error(u, "env_partition");
		return;
	}
	scan_banners(u);
	if (!u->nbanners) ui_error(u, "no_banner");
	scan_strings(u);
	scan_env(u);
	/* the same partition with both CRCs bad: an environment that starts right after a CRC header (offset 4 or 5) —
	 * U-Boot's image begins with its reset code, never with name=value strings */
	if (u->nblocks && u->blocks[0].off <= 5) {
		u->nblocks = 0;
		ui_error(u, "env_partition");
	}
}

/* ------------------------------------------------------------------------------------------------ document */
static void kv_str(strbuf *sb, const struct ui *u, const char *k, struct ui_str s, bool present, bool comma)
{
	if (comma) sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (present) omng_json_strn(sb, (const char *)u->buf + s.off, s.len);
	else sb_puts(sb, "null");
}

static void hexd(strbuf *sb, const char *alg, const u8 *d, u32 n)
{
	static const char hx[] = "0123456789abcdef";
	sb_putc(sb, '"');
	sb_puts(sb, alg);
	sb_putc(sb, ':');
	for (u32 i = 0; i < n; i++) {
		sb_putc(sb, hx[d[i] >> 4]);
		sb_putc(sb, hx[d[i] & 15]);
	}
	sb_putc(sb, '"');
}

static void digest(strbuf *sb, const struct ui_digest *d)
{
	sb_puts(sb, "{\"md5\":");
	hexd(sb, "md5", d->md5, 16);
	sb_puts(sb, ",\"sha256\":");
	hexd(sb, "sha256", d->sha256, 32);
	sb_putc(sb, '}');
}

static void entries(strbuf *sb, const struct ui *u, const struct ui_block *b)
{
	sb_putc(sb, '[');
	for (u32 k = 0; k < b->count; k++) {
		if (k) sb_putc(sb, ',');
		const struct ui_entry *e = &b->e[k];
		sb_putc(sb, '{');
		omng_json_key(sb, "name");
		omng_json_strn(sb, (const char *)u->buf + e->off, e->nlen);
		sb_putc(sb, ',');
		omng_json_key(sb, "value");
		omng_json_strn(sb, (const char *)u->buf + e->off + e->nlen + 1, e->vlen);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
}

static void block_head(strbuf *sb, const struct ui_block *b)
{
	omng_json_kv_u(sb, "offset", b->off, false);
	omng_json_kv_u(sb, "bytes", b->bytes, true);
	omng_json_kv_u(sb, "count", b->count, true);
	sb_puts(sb, ",\"trimmed\":");
	omng_json_bool(sb, b->trimmed);
}

/* "Mon DD YYYY" + "HH:MM:SS" -> "YYYY-MM-DD HH:MM:SS" into out[20]; false when the month is not one */
static bool iso_date(const struct ui *u, const struct ui_banner *b, char out[20])
{
	static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
	const u8 *d = u->buf + b->date.off, *t = u->buf + b->time.off;
	u32 mo = 0;
	for (u32 i = 0; i < 12; i++)
		if (memcmp(d, months + 3 * i, 3) == 0) mo = i + 1;
	if (!mo) return false;
	snprintf(out, 20, "%.4s-%02u-%c%c %.8s", (const char *)d + 7, mo, d[4] == ' ' ? '0' : d[4], d[5], (const char *)t);
	return true;
}

void ui_render(const struct ui *u, const struct ui_cost *c, strbuf *sb)
{
	omng_env_open(sb, UI_TOOL, UI_VERSION, c->pid);
	sb_putc(sb, ',');
	omng_json_key(sb, UI_TOOL);
	sb_putc(sb, '{');
	omng_json_key(sb, "dev");
	omng_json_str(sb, c->dev ? c->dev : "");
	omng_json_kv_u(sb, "dev_bytes", u->dev_bytes, true);
	omng_json_kv_u(sb, "used_bytes", u->used, true);
	sb_puts(sb, ",\"digest\":");
	if (u->hashed) {
		sb_puts(sb, "{\"used\":");
		digest(sb, &u->d_used);
		sb_puts(sb, ",\"whole\":");
		digest(sb, &u->d_whole);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}

	kv_str(sb, u, "version", u->nbanners ? u->banners[0].text : (struct ui_str){ 0, 0 }, u->nbanners > 0, true);
	sb_puts(sb, ",\"banners\":[");
	for (u32 i = 0; i < u->nbanners; i++) {
		const struct ui_banner *b = &u->banners[i];
		bool parsed = b->release.len > 0;
		if (i) sb_putc(sb, ',');
		sb_putc(sb, '{');
		omng_json_kv_u(sb, "offset", b->text.off, false);
		kv_str(sb, u, "text", b->text, true, true);
		kv_str(sb, u, "release", b->release, parsed, true);
		kv_str(sb, u, "date", b->date, parsed, true);
		kv_str(sb, u, "time", b->time, parsed, true);
		kv_str(sb, u, "ident", b->ident, parsed, true);
		char iso[20];
		sb_puts(sb, ",\"built\":");
		if (parsed && iso_date(u, b, iso)) omng_json_str(sb, iso);
		else sb_puts(sb, "null");
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	kv_str(sb, u, "compiler", u->compiler, u->compiler.len > 0, true);
	kv_str(sb, u, "linker", u->linker, u->linker.len > 0, true);
	kv_str(sb, u, "board", u->board, u->board.len > 0, true);
	kv_str(sb, u, "build", u->build, u->build.len > 0, true);
	kv_str(sb, u, "prompt", u->prompt, u->prompt.len > 0, true);

	sb_puts(sb, ",\"default_env\":");
	if (u->nblocks) {
		sb_putc(sb, '{');
		block_head(sb, &u->blocks[0]);
		sb_puts(sb, ",\"entries\":");
		entries(sb, u, &u->blocks[0]);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	sb_puts(sb, ",\"other_env_blocks\":[");
	for (u32 i = 1; i < u->nblocks; i++) {
		bool same = same_as_first(u, i);
		if (i > 1) sb_putc(sb, ',');
		sb_putc(sb, '{');
		block_head(sb, &u->blocks[i]);
		sb_puts(sb, ",\"same_as_first\":");
		omng_json_bool(sb, same);
		sb_puts(sb, ",\"entries\":");
		if (same) sb_puts(sb, "null");
		else entries(sb, u, &u->blocks[i]);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');

	omng_json_kv_u(sb, "cost_ms", c->cost_ms, true);
	omng_json_kv_u(sb, "cpu_ms", c->cpu_ms, true);
	omng_json_kv_u(sb, "read_bytes", u->len, true);
	sb_puts(sb, ",\"rss_peak_kb\":");
	if (c->rss_peak_kb >= 0) sb_printf(sb, "%d", (int)c->rss_peak_kb);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"errors\":[");
	for (u32 i = 0; i < u->nerr; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, u->err[i]);
	}
	sb_puts(sb, "]}");
	omng_env_close(sb, c->uptime_s, c->updated_s);
}
