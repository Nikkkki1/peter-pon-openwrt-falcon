/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef SFP_EARLY_H
#define SFP_EARLY_H

#define SFPE_VAR		"sfp_snapshot"
#define SFPE_COPY_SIZE		0x10000u	/* one copy of the U-Boot environment (64 KiB) */
#define SFPE_COPY1_OFF		0x40000u	/* the redundant copy's offset in a 512 KiB uboot_env partition */
#define SFPE_BIN_LEN		396u
#define SFPE_B64_LEN		528u		/* 396 / 3 * 4: no padding */
#define SFPE_VERSION		1u
#define SFPE_PAYLOAD		384u
#define SFPE_A0_OFF		8u
#define SFPE_A0_LEN		256u
#define SFPE_A2_OFF		264u
#define SFPE_A2_LEN		128u
#define SFPE_A2_STATIC		96u		/* A2h 0..95 as served; 96..127 the fixed not-ready block */
#define SFPE_A2_READY		110u		/* SFF-8472 A2h 110: bit 0 Data_Ready_Bar (1 = the live values are not ready) */
#define SFPE_CRC_OFF		392u
#define SFPE_BANK_A0		1u
#define SFPE_BANK_A2		2u

enum sfpe_err {
	SFPE_OK = 0,
	SFPE_NO_ENV,		/* no copy of the environment has a valid CRC */
	SFPE_DISAGREE,		/* both copies valid, different, and U-Boot's rule and fw_env's name different copies */
	SFPE_ABSENT,		/* no sfp_snapshot variable (or an environment without a terminator before it) */
	SFPE_LENGTH,		/* the value is not 528 characters */
	SFPE_ALPHABET,		/* a character outside the base64 alphabet (padding included) */
	SFPE_MAGIC,
	SFPE_VERSION_BAD,
	SFPE_PAYLOAD_BAD,
	SFPE_CRC,
	SFPE_BANKS,		/* an unknown bank bit, or none set */
	SFPE_A0,		/* A0h served: no identifier (byte 0 is 0x00 / 0xFF), or a wrong CC_BASE / CC_EXT */
	SFPE_A2,		/* A2h served: a wrong CC_DMI */
	SFPE_NOT_READY,		/* A2h 96..127 are not the not-ready block (or a bank not served holds a byte) */
	SFPE_N
};

static inline const char *sfpe_err_name(int e)
{
	static const char *const n[SFPE_N] = {
		"ok", "no valid copy of the U-Boot environment", "the two U-Boot environment copies disagree",
		"no snapshot stored", "the snapshot's length is wrong", "the snapshot is not base64", "the snapshot's magic is wrong",
		"an unknown snapshot version", "the snapshot's payload length is wrong", "the snapshot's CRC is wrong",
		"the snapshot's bank bits are wrong", "the snapshot's A0h is not a valid page",
		"the snapshot's A2h checksum is wrong", "the snapshot's A2h is not marked not-ready" };
	return e >= 0 && e < SFPE_N ? n[e] : "?";
}

static inline u32 sfpe_be32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

/* zlib's crc32(0, p, n) */
static inline u32 sfpe_crc32(const u8 *p, u32 n)
{
#ifdef SFPE_CRC32_LE
	return ~SFPE_CRC32_LE(~0u, p, n);
#else
	u32 c = ~0u, i;
	int k;

	for (i = 0; i < n; i++) {
		c ^= p[i];
		for (k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
	}
	return ~c;
#endif
}

/* how many copies a uboot_env partition of `size` bytes holds — omci-utils-ng omng_envsafe.h omng_envsafe_copies, by size alone:
 * 2 = the redundant pair at +0 / +0x40000 (5-byte header: CRC + flag), 1 = one copy at +0 (4-byte header: a 64 KiB partition,
 * the T&W board), 0 = none fits */
static inline u32 sfpe_copies(u64 size)
{
	return size >= SFPE_COPY1_OFF + SFPE_COPY_SIZE ? 2 : size >= SFPE_COPY_SIZE ? 1 : 0;
}

/* The copy to read, each SFPE_COPY_SIZE bytes (c1 unused for one copy). U-Boot 2011.12's rule (omci-utils-ng lib/uenv
 * uenv_select_uboot): one valid CRC -> that copy; both valid -> copy 0 ONLY for flags (1, 0), every other pair -> copy 1. Where
 * fw_env's boolean rule (uenv_select: (0,1) -> 1, equal -> 0, 0xFF -> that copy, else 0) names the other copy AND the data differ,
 * the environment is not read at all (omng_envsafe.h DISAGREE: then nobody can say which one the unit holds). The canonical pairs
 * (1,0) / (0,1) — the only ones U-Boot's saveenv, fw_setenv and omci-utils-ng's writer leave — never disagree.
 * Returns 0 / 1, or -SFPE_NO_ENV / -SFPE_DISAGREE. */
static inline int sfpe_select(u32 ncopies, const u8 *c0, const u8 *c1)
{
	u32 hdr = ncopies == 2 ? 5 : 4;
	bool ok0, ok1;
	u8 f0, f1;
	int ub, fw;

	if (ncopies < 1 || ncopies > 2)
		return -SFPE_NO_ENV;
	ok0 = sfpe_crc32(c0 + hdr, SFPE_COPY_SIZE - hdr) == sfpe_be32(c0);
	if (ncopies == 1)
		return ok0 ? 0 : -SFPE_NO_ENV;
	ok1 = sfpe_crc32(c1 + hdr, SFPE_COPY_SIZE - hdr) == sfpe_be32(c1);
	if (!ok0 && !ok1)
		return -SFPE_NO_ENV;
	if (ok0 != ok1)
		return ok0 ? 0 : 1;
	f0 = c0[4];
	f1 = c1[4];
	ub = f0 == 1 && f1 == 0 ? 0 : 1;
	fw = f0 == 1 && f1 == 0 ? 0 : f0 == 0 && f1 == 1 ? 1 : f0 == f1 ? 0 : f0 == 0xFF ? 0 : f1 == 0xFF ? 1 : 0;
	if (ub != fw && memcmp(c0 + 5, c1 + 5, SFPE_COPY_SIZE - 5) != 0)
		return -SFPE_DISAGREE;
	return ub;
}

/* The value of `name` in an environment data area ("name=value\0 … \0\0", len bytes): the first entry whose name matches (U-Boot's
 * and fw_env's envmatch: the first one wins). An entry without a NUL inside the area ends the search (never read past it). NULL when
 * absent; *vlen = the value's length. */
static inline const char *sfpe_var(const u8 *data, u32 len, const char *name, u32 *vlen)
{
	u32 i = 0;

	while (i < len && data[i]) {
		u32 s = i, k = 0;

		while (i < len && data[i])
			i++;
		if (i >= len)
			return NULL;		/* unterminated: nothing after it is an entry */
		while (name[k] && s + k < i && data[s + k] == (u8)name[k])
			k++;
		if (!name[k] && s + k < i && data[s + k] == '=') {
			*vlen = i - (s + k + 1);
			return (const char *)data + s + k + 1;
		}
		i++;				/* past the NUL */
	}
	return NULL;
}

static inline int sfpe_b64(char c)
{
	return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
	     : c == '+' ? 62 : c == '/' ? 63 : -1;
}

/* the value -> the 396 bytes; 0 or -SFPE_LENGTH / -SFPE_ALPHABET (out partly written then) */
static inline int sfpe_decode(const char *v, u32 vlen, u8 *out)
{
	u32 i, o = 0;

	if (vlen != SFPE_B64_LEN)
		return -SFPE_LENGTH;
	for (i = 0; i < SFPE_B64_LEN; i += 4) {
		int a = sfpe_b64(v[i]), b = sfpe_b64(v[i + 1]), c = sfpe_b64(v[i + 2]), d = sfpe_b64(v[i + 3]);

		if ((a | b | c | d) < 0)
			return -SFPE_ALPHABET;
		out[o++] = (u8)(a << 2 | b >> 4);
		out[o++] = (u8)(b << 4 | c >> 2);
		out[o++] = (u8)(c << 6 | d);
	}
	return 0;
}

static inline u8 sfpe_sum(const u8 *p, u32 n)
{
	u8 s = 0;

	while (n--)
		s = (u8)(s + *p++);
	return s;
}

/* the decoded snapshot's checks, in this order; 0 or -SFPE_* */
static inline int sfpe_check(const u8 *b)
{
	const u8 *a0 = b + SFPE_A0_OFF, *a2 = b + SFPE_A2_OFF;
	u8 banks = b[5];
	u32 i;

	if (b[0] != 'S' || b[1] != 'F' || b[2] != 'P' || b[3] != 'S')
		return -SFPE_MAGIC;
	if (b[4] != SFPE_VERSION)
		return -SFPE_VERSION_BAD;
	if (((u32)b[6] << 8 | b[7]) != SFPE_PAYLOAD)
		return -SFPE_PAYLOAD_BAD;
	if (sfpe_crc32(b, SFPE_CRC_OFF) != sfpe_be32(b + SFPE_CRC_OFF))
		return -SFPE_CRC;
	if (!banks || (banks & ~(SFPE_BANK_A0 | SFPE_BANK_A2)))
		return -SFPE_BANKS;
	if (banks & SFPE_BANK_A0) {
		if (a0[0] == 0x00 || a0[0] == 0xFF || sfpe_sum(a0, 63) != a0[63] || sfpe_sum(a0 + 64, 31) != a0[95])
			return -SFPE_A0;
	} else {
		for (i = 0; i < SFPE_A0_LEN; i++)
			if (a0[i])
				return -SFPE_NOT_READY;
	}
	if (banks & SFPE_BANK_A2) {
		if (sfpe_sum(a2, 95) != a2[95])
			return -SFPE_A2;
		for (i = SFPE_A2_STATIC; i < SFPE_A2_LEN; i++)
			if (a2[i] != (i == SFPE_A2_READY ? 0x01 : 0x00))
				return -SFPE_NOT_READY;
	} else {
		for (i = 0; i < SFPE_A2_LEN; i++)
			if (a2[i])
				return -SFPE_NOT_READY;
	}
	return 0;
}

/* THE CENSUS RULE: the banks the early answer serves — those the snapshot says userland served AND the module's own census at this
 * init found FREE (verdict[n] == free_v; an occupied or undecided address is never answered early: another device may be there).
 * Bit 0 = A0h at 0x50, bit 1 = A2h at 0x51. */
static inline u8 sfpe_serve(u8 banks, const unsigned char verdict[2], unsigned char free_v)
{
	return (u8)(((banks & SFPE_BANK_A0) && verdict[0] == free_v ? SFPE_BANK_A0 : 0) |
		    ((banks & SFPE_BANK_A2) && verdict[1] == free_v ? SFPE_BANK_A2 : 0));
}

/* the whole read: the copies as read from the partition (c1 NULL for one copy) -> the decoded, checked snapshot in out[396].
 * 0 or -SFPE_* */
static inline int sfpe_load(u32 ncopies, const u8 *c0, const u8 *c1, u8 *out)
{
	int sel = sfpe_select(ncopies, c0, c1), r;
	u32 hdr = ncopies == 2 ? 5 : 4, vlen = 0;
	const u8 *c;
	const char *v;

	if (sel < 0)
		return sel;
	c = sel ? c1 : c0;
	v = sfpe_var(c + hdr, SFPE_COPY_SIZE - hdr, SFPE_VAR, &vlen);
	if (!v)
		return -SFPE_ABSENT;
	r = sfpe_decode(v, vlen, out);
	return r ? r : sfpe_check(out);
}

#endif
