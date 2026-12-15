/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCI_CRED_H
#define OMCI_CRED_H

#include "omci_wire.h"
#include "base/base.h"
#include <string.h>

static inline __attribute__((always_inline)) u32 omio_tr_whole(u32 cls)
{
	return cls == 65530u || cls == 148u || cls == 250u || cls == 65296u || cls == 65317u || cls == 65323u || cls == 65349u;
}
static inline __attribute__((always_inline)) const u8 *omio_tr_layout(u32 cls, u32 *sec_out, u32 *known_out)
{
	/* the ONU-G attribute sizes: attributes 1-9 as Lantiq's omcid declares them (struct omci_me_onu_g: 4, 14, 8, 1, 1, 1,
	 * 1, 1, 1), 10-13 per G.988 9.1.1 (logical ONU ID 24, logical password 12, credentials status 1, extended TC-layer
	 * options 2); the secret ones are 3, 10 and 11 */
	static const u8 onu_g_size[13] = { 4, 14, 8, 1, 1, 1, 1, 1, 1, 24, 12, 1, 2 };
	const u32 secret = (1u << (16 - 3)) | (1u << (16 - 10)) | (1u << (16 - 11));
	static const u8 ont3_g_size[16] = { 1, 1, 14, 4, 1, 4, 4, 4, 4, 10, 4, 4, 1, 1, 2, 1 };
	const u32 secret247 = (1u << (16 - 10));
	/* the circuit pack (ME 6) as omcid declares it (me751.json, = G.988 9.1.6: type 1, number of ports 1, serial
	 * number 8, version 14, vendor id 4, administrative state 1, operational state 1, bridged or IP 1, equipment id 20,
	 * card configuration 1, T-CONT buffers 1, priority queues 1, traffic schedulers 1, power shed override 4); the secret
	 * one is 3, the serial number (attributes 15-16 do not exist: sizes unknown, fail closed like ONU-G's 14-16) */
	static const u8 cpack_size[14] = { 1, 1, 8, 14, 4, 1, 1, 1, 20, 1, 1, 1, 1, 4 };
	const u32 secret6 = (1u << (16 - 3));
	switch (cls) {
	case OMIO_CLASS_ONU: *sec_out = secret; *known_out = 0xfff8u; return onu_g_size;
	case 247u: *sec_out = secret247; *known_out = 0xffffu; return ont3_g_size;
	case 6u: *sec_out = secret6; *known_out = 0xfffcu; return cpack_size;
	default: *sec_out = 0; *known_out = 0; return NULL;
	}
}

/* 1 for a walked class (omio_tr_layout has its layout) */
static inline __attribute__((always_inline)) u32 omio_tr_walked(u32 cls)
{
	u32 sec, known;
	return omio_tr_layout(cls, &sec, &known) != NULL;
}

static inline __attribute__((always_inline)) u32 omio_secret_attr(u32 cls, u32 a)
{
	u32 sec, known;
	if (a < 1u || a > 16u) return 0;
	if (omio_tr_whole(cls)) return 1;
	if (!omio_tr_layout(cls, &sec, &known)) return 0;
	return (((sec | ~known) & 0xffffu) >> (16u - a)) & 1u;
}

/* Message kinds that carry no attribute value (by message type, per AR/AK kind): requests delete 6, get 9, test 18,
 * synchronize time 24, reboot 25, get next 26, get current data 28; responses create 4, delete 6, set 8, test 18,
 * synchronize time 24, reboot 25; the alarm notification 16. Every other kind on a sensitive class goes through the rule
 * (the ones it does not understand are marked whole: fail closed). */
#define OMIO_TR_NOVAL_AR ((1u << 6) | (1u << 9) | (1u << 18) | (1u << 24) | (1u << 25) | (1u << 26) | (1u << 28))
#define OMIO_TR_NOVAL_AK ((1u << 4) | (1u << 6) | (1u << 8) | (1u << 18) | (1u << 24) | (1u << 25))
#define OMIO_TR_NOVAL_N  (1u << 16)
static inline __attribute__((always_inline)) u32 omio_tr_noval(u32 kind, u32 act)
{
	u32 set = kind == OMIO_MT_AR ? OMIO_TR_NOVAL_AR : kind == OMIO_MT_AK ? OMIO_TR_NOVAL_AK : kind == 0u ? OMIO_TR_NOVAL_N : 0u;
	return (set >> act) & 1u;
}

/* map[lo..hi) = 1 (clipped to the lim bytes held; map may be NULL: only the answer). 1 = a non-empty range: SECRET even when
 * the bytes are 0 (the rule applied; whether the value happened to be zero is not the reader's business) */
static inline u32 omio_tr_mark(u8 *map, u32 lo, u32 hi, u32 lim)
{
	if (hi > lim) hi = lim;
	if (lo >= hi) return 0;
	if (map)
		for (; lo < hi; lo++) map[lo] = 1;
	return 1;
}

/* the values of class cls starting at vstart (mask = its attribute mask, or 0x10000 = "no mask in this message type":
 * every value byte), up to end; ext = extended; lim = the bytes b holds */
static inline u32 omio_tr_values(const u8 *b, u8 *map, u32 cls, u32 mask, u32 vstart, u32 end, u32 ext, u32 lim)
{
	u32 sec, known, off, a, f = 0;
	const u8 *size;
	if (vstart >= end) return 0;
	if (omio_tr_whole(cls)) return omio_tr_mark(map, vstart, end, lim);
	size = omio_tr_layout(cls, &sec, &known);
	if (!size) return 0;
	if (ext) return omio_tr_mark(map, vstart, end, lim);                 /* extended: the layout is not walked */
	if (mask & 0x10000u) return omio_tr_mark(map, vstart, end, lim);     /* no mask (create, get next): every value */
	off = vstart;
	for (u32 bits = mask & known; bits && off < end; bits &= ~(0x8000u >> a)) {      /* set bits of the known ones, in order */
		a = (u32)__builtin_clz(bits) - 16u;                     /* attribute a + 1 (bits holds 16 bits) */
		if ((0x8000u >> a) & sec) f |= omio_tr_mark(map, off, off + size[a] < end ? off + size[a] : end, lim);
		off += size[a];
	}
	if (off >= end) return f;
	if (mask & ~known & 0xffffu) return f | omio_tr_mark(map, off, end, lim);   /* ONU-G attributes 14-16: sizes unknown, fail closed */
	/* past the last attribute: padding (0 from omcid). Marked too, SECRET only when it is not zero — so nothing an OLT or a
	 * bug placed after the declared attributes leaves the unit unmasked */
	{
		u32 z = 0, i;
		for (i = off; i < end && i < lim; i++) z |= b[i];
		omio_tr_mark(map, off, end, lim);
		return f | (z != 0);
	}
}

static inline u32 omio_trace_secret_map_n(const u8 *b, u32 n, u32 lim, u8 *map)
{
	u32 nb = n < lim ? n : lim, ext, c0, end, mt, act, kind, cls, f = 0;
	if (nb < 8u) return 0;
	if (b[3] != OMIO_DEV_BASE && b[3] != OMIO_DEV_EXT) return omio_tr_mark(map, 8, lim, lim);
	ext = b[3] == OMIO_DEV_EXT;
	c0 = ext ? 10u : 8u;
	end = ext ? lim : 40u;
	mt = b[2];
	act = mt & OMIO_MT_ACTION;
	kind = mt & (OMIO_MT_AR | OMIO_MT_AK);
	cls = (u32)b[4] << 8 | b[5];
	if (cls == OMIO_CLASS_DATA && kind == OMIO_MT_AK && act == OMIO_ACT_MIB_UPLOAD_NEXT) {
		if (ext)                                                /* entries not parsed: all but the first entry's header */
			f = omio_tr_mark(map, c0 + 8u, lim, lim);
		else
			f = omio_tr_values(b, map, (u32)b[8] << 8 | b[9], (u32)b[12] << 8 | b[13], 14u, end, 0, lim);
	} else if (omio_tr_whole(cls) || omio_tr_walked(cls)) {
		u32 vstart, mask;
		if (kind == OMIO_MT_AR && (act == OMIO_ACT_SET || act == 29u)) {          /* Set, Set table: mask, values */
			mask = (u32)b[c0] << 8 | b[c0 + 1u]; vstart = c0 + 2u;
		} else if (kind == 0u && act == 17u) {                                    /* AVC: mask, values */
			mask = (u32)b[c0] << 8 | b[c0 + 1u]; vstart = c0 + 2u;
		} else if (kind == OMIO_MT_AK && act == OMIO_ACT_GET) {                  /* Get response: result, mask, values */
			mask = (u32)b[c0 + 1u] << 8 | b[c0 + 2u]; vstart = c0 + 3u;
			if (!ext) end = c0 + 28u;       /* baseline: 25 value bytes, then the optional / execution masks */
		} else if (kind == OMIO_MT_AR && act == OMIO_ACT_CREATE) {               /* Create: set-by-create values, no mask */
			mask = 0x10000u; vstart = c0;
		} else if (kind == OMIO_MT_AK && act == 26u) {                           /* Get next response: result, values */
			mask = 0x10000u; vstart = c0 + 1u;
		} else if (omio_tr_noval(kind, act)) {
			mask = 0; vstart = end;                                          /* no attribute values in these */
		} else {
			mask = 0x10000u; vstart = c0;                                    /* not understood: fail closed */
		}
		f = omio_tr_values(b, map, cls, mask, vstart, end, ext, lim);
	}
	if (f && !ext) omio_tr_mark(map, 44u, OMIO_TRACE_MSG, lim);                    /* the CRC over the marked bytes */
	return f;
}

/* the rule on the version-2 ring's 48-byte window (b[0..48), zero past n; map NULL or 48 bytes) */
static inline u32 omio_trace_secret_map(const u8 *b, u32 n, u8 *map)
{
	return omio_trace_secret_map_n(b, n, OMIO_TRACE_MSG, map);
}

/* Blank (in place, b[0..48) as for omio_trace_secret_map) every byte the rule marks: what the logger's export shows
 * (omci_trace --mask; the tests' model of it). Returns OMIO_TRF_SECRET when the message carries a credential, else 0.
 * (Inline: its only callers are the reader's tests.) */
static inline u32 omio_trace_redact(u8 *b, u32 n)
{
	u8 map[OMIO_TRACE_MSG];
	u32 f;
	memset(map, 0, sizeof map);
	f = omio_trace_secret_map(b, n, map);
	for (u32 i = 0; i < OMIO_TRACE_MSG; i++)
		if (map[i]) b[i] = 0;
	return f ? OMIO_TRF_SECRET : 0;
}

#endif
