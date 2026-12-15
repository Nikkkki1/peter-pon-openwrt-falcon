/* SPDX-License-Identifier: GPL-2.0-only */
#include "ue.h"
#include "co_goi.h"
#include "uenv/uenv.h"
#include "crc32/crc32.h"
#include "sha256/sha256.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* ============================================================================================== the block map */
int ue_et_geometry(struct ue_et_geo *g, u32 devsize, u32 es, u32 envsize, u64 off0, u64 off1)
{
	memset(g, 0, sizeof *g);
	g->devsize = devsize, g->es = es, g->envsize = envsize, g->off[0] = off0, g->off[1] = off1;
	if (!es || !devsize || devsize % es || devsize / es > UE_ET_BLOCKS_MAX) return g->refused = "geometry_device", -1;
	g->nblocks = devsize / es;
	/* each copy: block aligned, a whole number of blocks, inside the device, the two apart */
	u32 span = (envsize + es - 1) / es * es;
	if (!envsize || off0 % es || off1 % es || off0 + span > devsize || off1 + span > devsize)
		return g->refused = "geometry_copies", -1;
	if (off0 < off1 + span && off1 < off0 + span) return g->refused = "geometry_overlap", -1;
	for (u32 b = 0; b < g->nblocks; b++) {
		u64 o = (u64)b * es;
		g->role[b] = (o >= off0 && o < off0 + span) ? UE_ET_COPY0 : (o >= off1 && o < off1 + span) ? UE_ET_COPY1 : UE_ET_UNUSED;
	}
	return 0;
}

const char *ue_et_role_name(u8 r)
{
	return r == UE_ET_COPY0 ? "copy0" : r == UE_ET_COPY1 ? "copy1" : "unused";
}

bool ue_et_block_ok(const struct ue_et_geo *g, u32 b, int sel)
{
	if (g->refused || b >= g->nblocks) return false;
	u8 r = g->role[b];
	if (r == UE_ET_UNUSED) return true;
	int t = r == UE_ET_COPY0 ? 0 : 1;
	return sel >= 0 && sel == !t;
}

/* ============================================================================================== the rebuilt area */
static bool same_name(const char *a, const char *b)
{
	while (*a && *a != '=' && *a == *b) a++, b++;
	return *a == '=' && *b == '=';
}

int ue_rebuild_area(const u8 *src, u32 slen, u8 *out, u32 cap, struct ue_rebuild *rb)
{
	memset(rb, 0, sizeof *rb);
	const char *last = NULL;
	u32 n = 0;
	for (const char *e = uenv_next(src, slen, NULL); e; e = uenv_next(src, slen, e)) {
		const char *eq = strchr(e, '=');
		if (!eq || eq == e) return rb->refused = "entry_without_name", -1;
		for (const char *f = uenv_next(src, slen, NULL); f && f != e; f = uenv_next(src, slen, f))
			if (same_name(f, e)) {
				u32 l = (u32)(eq - e) < sizeof rb->dup - 1 ? (u32)(eq - e) : sizeof rb->dup - 1;
				memcpy(rb->dup, e, l);
				rb->dup[l] = 0;
				return rb->refused = "duplicate", -1;
			}
		last = e;
		n++;
	}
	if (!last) return rb->refused = "empty", -1;
	/* the terminator: the byte after the last entry's NUL is NUL, strictly inside the area (uenv.c used_len) */
	u32 pos = (u32)(strlen(last) + (u32)(last - (const char *)src)) + 1;
	if (pos >= slen || src[pos] != 0) return rb->refused = "not_terminated", -1;
	u32 used = pos + 1;
	if (cap < slen) return rb->refused = "too_big", -1;
	memcpy(out, src, used);
	memset(out + used, 0, slen - used);
	rb->vars = n;
	rb->used = used;
	for (u32 i = used; i < slen; i++) rb->residue += src[i] != 0;
	return 0;
}

/* the rebuild's safety property: out = src's variables, byte for byte up to and including the terminator, and nothing after */
bool ue_rebuild_check(const u8 *src, u32 slen, const u8 *out, u32 olen)
{
	if (olen != slen || !slen) return false;
	const char *last = NULL;
	for (const char *e = uenv_next(src, slen, NULL); e; e = uenv_next(src, slen, e)) last = e;
	if (!last) return false;
	u32 used = (u32)(strlen(last) + (u32)(last - (const char *)src)) + 2;
	if (used > slen || src[used - 1] != 0) return false;
	if (memcmp(src, out, used)) return false;
	for (u32 i = used; i < olen; i++)
		if (out[i]) return false;
	return true;
}

/* ============================================================================================== the patterns */
const char *ue_pat_name(u8 p)
{
	static const char *const n[UE_PAT_N] = { "zeros", "0x55", "0xaa", "address", "random" };
	return p < UE_PAT_N ? n[p] : "?";
}

/* buf = pattern `kind` for the bytes at device offset dev_off.. (dev_off 4-aligned): 0x00 (every bit programmed), 0x55 / 0xAA
 * (alternate bits), address (each 32-bit word = its own device offset, big-endian: a stuck address line reads another word's
 * value), random (xorshift32 seeded per word from seed and the offset). env_sized: the block starts an env copy — a pattern whose
 * first env_sized bytes would be a CRC-valid env image gets byte 0 flipped, so no pattern is ever a copy any reader would boot
 * (p = 2^-32 per pattern; decided the same way when the block is read back). */
void ue_pattern(u8 *buf, u32 len, u8 kind, u32 dev_off, u32 seed, u32 env_sized)
{
	for (u32 i = 0; i < len; i++) {
		u32 o = dev_off + i, w = o & ~3u, v;
		switch (kind) {
		case UE_PAT_00: v = 0; break;
		case UE_PAT_55: v = 0x55555555u; break;
		case UE_PAT_AA: v = 0xaaaaaaaau; break;
		case UE_PAT_ADDR: v = w; break;
		default:
			v = (w >> 2) * 2654435761u ^ seed ^ 0x9e3779b9u;
			v ^= v << 13, v ^= v >> 17, v ^= v << 5;
			v ^= v << 13, v ^= v >> 17, v ^= v << 5;
			break;
		}
		buf[i] = (u8)(v >> (8 * (3 - (o & 3))));
	}
	if (env_sized && len >= env_sized && env_sized >= 5) {
		u32 stored = (u32)buf[0] << 24 | (u32)buf[1] << 16 | (u32)buf[2] << 8 | buf[3];
		if (crc32_ieee(0, buf + 5, env_sized - 5) == stored) buf[0] ^= 0xff;
	}
}

/* ============================================================================================== the calibration gate */
/* LOWER case only, on purpose (not lib/base's hex_digit): the gate file is ours, written by tohex below — a hand-edited
 * upper-case hash reads as unparsable */
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

static bool unhex(const char *s, u32 n, u8 *out)
{
	for (u32 i = 0; i < n; i++) {
		int h = hexval(s[2 * i]), l = h < 0 ? -1 : hexval(s[2 * i + 1]);
		if (l < 0) return false;
		out[i] = (u8)(h << 4 | l);
	}
	return s[2 * n] == 0 || s[2 * n] == '\n';
}

static void tohex(const u8 *b, u32 n, char *out)
{
	static const char hx[] = "0123456789abcdef";
	for (u32 i = 0; i < n; i++) out[2 * i] = hx[b[i] >> 4], out[2 * i + 1] = hx[b[i] & 15];
	out[2 * n] = 0;
}

const char *ue_gate_state_name(u8 s)
{
	return s == UE_GATE_VERIFIED ? "verified" : s == UE_GATE_DOWNLOADED ? "downloaded" : "none";
}

void ue_gate_hash(const u8 salt[UE_SALT_LEN], const char *value, u32 len, u8 out[32])
{
	struct sha256 c;
	sha256_init(&c);
	sha256_update(&c, salt, UE_SALT_LEN);
	sha256_update(&c, value, len);
	sha256_final(&c, out);
}

/* "omng unit_env calgate 1\nstate S\nboot B\nsalt H\nhash H\ntime T\n" — anything else is UE_GATE_NONE (-1) */
int ue_gate_parse(struct ue_gate *g, const char *text, u32 len)
{
	memset(g, 0, sizeof *g);
	char t[512];
	if (!text || len >= sizeof t) return -1;
	memcpy(t, text, len);
	t[len] = 0;
	if (strncmp(t, UE_GATE_MAGIC "\n", sizeof UE_GATE_MAGIC)) return -1;
	char st[16] = "", boot[40] = "", salt[40] = "", hash[72] = "";
	unsigned tm = 0;
	if (sscanf(t + sizeof UE_GATE_MAGIC, "state %15s\nboot %39s\nsalt %39s\nhash %71s\ntime %u", st, boot, salt, hash, &tm) != 5)
		return -1;
	u8 s = str_eq(st, "verified") ? UE_GATE_VERIFIED : str_eq(st, "downloaded") ? UE_GATE_DOWNLOADED : UE_GATE_NONE;
	if (s == UE_GATE_NONE || strlen(salt) != 2 * UE_SALT_LEN || strlen(hash) != 64 || !unhex(salt, UE_SALT_LEN, g->salt) ||
	    !unhex(hash, 32, g->hash)) {
		memset(g, 0, sizeof *g);
		return -1;
	}
	g->state = s;
	strlcpy(g->boot, boot, sizeof g->boot);
	g->time = tm;
	return 0;
}

int ue_gate_format(const struct ue_gate *g, char *out, u32 cap)
{
	char s[2 * UE_SALT_LEN + 1], h[65];
	tohex(g->salt, UE_SALT_LEN, s);
	tohex(g->hash, 32, h);
	int n = snprintf(out, cap, UE_GATE_MAGIC "\nstate %s\nboot %s\nsalt %s\nhash %s\ntime %u\n", ue_gate_state_name(g->state),
			 g->boot[0] ? g->boot : "-", s, h, g->time);
	return n > 0 && (u32)n < cap ? n : -1;
}

static bool names_value(const struct ue_gate *g, const char *v)
{
	u8 h[32];
	ue_gate_hash(g->salt, v, (u32)strlen(v), h);
	return !memcmp(h, g->hash, 32);
}

/* ⛔ THE GATE (mutation-tested): NULL = the env test / rebuild may run — the user downloaded this calibration in this boot and
 * uploaded it back byte for byte, and the env still holds exactly it. Else a fixed code. */
const char *ue_gate_check(const struct ue_gate *g, const char *boot, const char *env_goi)
{
	if (!env_goi || !env_goi[0]) return "calibration_missing";
	if (g->state != UE_GATE_VERIFIED) return "calibration_not_verified";
	if (!boot || !boot[0] || !str_eq(g->boot, boot)) return "calibration_not_verified";     /* another boot's proof */
	if (!names_value(g, env_goi)) return "calibration_changed";
	return NULL;
}

void ue_gate_trim(const char *in, u32 len, u32 *start, u32 *tlen)
{
	u32 a = 0, b = len;
	while (a < b && (in[a] == ' ' || in[a] == '\t' || in[a] == '\r' || in[a] == '\n')) a++;
	while (b > a && (in[b - 1] == ' ' || in[b - 1] == '\t' || in[b - 1] == '\r' || in[b - 1] == '\n')) b--;
	*start = a;
	*tlen = b - a;
}

/* An upload of the calibration backup. NULL = verified (g->state VERIFIED); else a fixed code and g->state DOWNLOADED (a
 * mismatching upload withdraws an earlier proof) or unchanged (nothing downloaded yet). The upload must equal the env's value
 * BYTE FOR BYTE once the blanks / line ends around it are taken off (a downloaded file saved with a final newline), and that
 * value must unpack with config_onu's parser (co_goi_unpack: what `config_onu update` would accept back). */
const char *ue_gate_verify(struct ue_gate *g, const char *boot, const char *env_goi, const char *up, u32 ulen)
{
	if (!env_goi || !env_goi[0]) return "calibration_missing";
	if (g->state == UE_GATE_NONE || !boot || !str_eq(g->boot, boot)) return "not_downloaded";
	if (!names_value(g, env_goi)) {
		g->state = UE_GATE_DOWNLOADED;
		return "calibration_changed";
	}
	u32 a, n;
	ue_gate_trim(up ? up : "", up ? ulen : 0, &a, &n);
	if (!n) {
		g->state = UE_GATE_DOWNLOADED;
		return "upload_empty";
	}
	if (n != (u32)strlen(env_goi) || memcmp(up + a, env_goi, n)) {
		g->state = UE_GATE_DOWNLOADED;
		return "upload_mismatch";
	}
	struct co_goi *cg = malloc(sizeof *cg);
	char wb[120];
	strbuf why;
	sb_init(&why, wb, sizeof wb);
	bool ok = cg && !co_goi_unpack(cg, env_goi, &why);
	if (cg) explicit_bzero(cg, sizeof *cg);
	free(cg);
	if (!ok) {
		g->state = UE_GATE_DOWNLOADED;
		return "calibration_invalid";
	}
	g->state = UE_GATE_VERIFIED;
	return NULL;
}
