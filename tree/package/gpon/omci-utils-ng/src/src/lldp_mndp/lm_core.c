/* SPDX-License-Identifier: GPL-2.0-only */
/* lm_core.c — the PURE half of `omng lldp_mndp` (lm.h): the device guard and the LLDP / MNDP frame builders. No system call. */
#include "lm.h"
#include <string.h>

static const u8 LLDP_DST[6] = { 0x01, 0x80, 0xc2, 0x00, 0x00, 0x0e };     /* 802.1AB: nearest bridge */
static const u8 BCAST[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

bool lm_dev_ok(const char *name)
{
	return name && name[0] == 'l' && name[1] == 'c' && name[2] == 't' && name[3] >= '0' && name[3] <= '3' && !name[4];
}

void lm_text_clean(char *dst, const char *src, u32 cap)
{
	u32 i = 0;
	if (!cap) return;
	if (cap > LM_TEXT_MAX) cap = LM_TEXT_MAX;
	for (; src && src[i] && i + 1 < cap; i++) {
		unsigned char c = (unsigned char)src[i];
		dst[i] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
	}
	dst[i] = 0;
}

/* ---- a bounded writer ---- */
struct wb { u8 *p; u32 n, cap; bool bad; };

static void put(struct wb *w, const void *s, u32 n)
{
	if (w->bad || n > w->cap - w->n) { w->bad = true; return; }
	memcpy(w->p + w->n, s, n);
	w->n += n;
}
static void put8(struct wb *w, u8 v) { put(w, &v, 1); }
static void put16(struct wb *w, u16 v) { u8 b[2] = { (u8)(v >> 8), (u8)v }; put(w, b, 2); }
static void put32(struct wb *w, u32 v) { u8 b[4] = { (u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v }; put(w, b, 4); }

static void lldp_tlv(struct wb *w, u8 type, u32 len)
{
	put16(w, (u16)((u16)type << 9 | (len & 0x1ffu)));
}

static void lldp_text(struct wb *w, u8 type, const char *s)
{
	u32 n = (u32)strlen(s);
	if (!n) return;                           /* an empty text is no TLV (System Name / Description are optional) */
	lldp_tlv(w, type, n);
	put(w, s, n);
}

static void lldp_mgmt(struct wb *w, u8 af, const u8 *addr, u32 alen, u32 ifindex)
{
	lldp_tlv(w, 8, 1 + 1 + alen + 1 + 4 + 1);
	put8(w, (u8)(1 + alen));                  /* management address string length: subtype + address */
	put8(w, af);                              /* IANA address family: 1 IPv4, 6 802 (MAC) */
	put(w, addr, alen);
	put8(w, 2);                               /* interface numbering subtype: ifIndex */
	put32(w, ifindex);
	put8(w, 0);                               /* OID string length: none */
}

u32 lm_lldp_frame(const struct lm_info *in, u32 ttl_s, u8 *buf, u32 cap)
{
	struct wb w = { buf, 0, cap, false };
	u32 nl = (u32)strlen(in->ifname);
	put(&w, LLDP_DST, 6);
	put(&w, in->mac, 6);
	put16(&w, 0x88cc);
	lldp_tlv(&w, 1, 7);                       /* Chassis ID: MAC address */
	put8(&w, 4);
	put(&w, in->mac, 6);
	lldp_tlv(&w, 2, 1 + nl);                  /* Port ID: interface name */
	put8(&w, 5);
	put(&w, in->ifname, nl);
	lldp_tlv(&w, 3, 2);                       /* Time To Live */
	put16(&w, (u16)(ttl_s > 0xffffu ? 0xffffu : ttl_s));
	if (ttl_s) {                              /* the shutdown LLDPDU carries the mandatory TLVs only */
		char desc[2 * LM_TEXT_MAX + 4];   /* "<model>, <PRETTY_NAME>"; either alone when the other is absent */
		u32 dl = (u32)strlen(in->model), vl = (u32)strlen(in->version);
		memcpy(desc, in->model, dl);
		if (dl && vl) { memcpy(desc + dl, ", ", 2); dl += 2; }
		memcpy(desc + dl, in->version, vl);
		dl += vl;
		desc[dl] = 0;
		lldp_text(&w, 5, in->hostname);   /* System Name */
		lldp_text(&w, 6, desc);           /* System Description */
		if (in->has_ip) lldp_mgmt(&w, 1, in->ip, 4, in->ifindex);
		lldp_mgmt(&w, 6, in->mac, 6, in->ifindex);
	}
	lldp_tlv(&w, 0, 0);                       /* End of LLDPDU */
	while (!w.bad && w.n < 60) put8(&w, 0);   /* the Ethernet minimum (without FCS) */
	return w.bad ? 0 : w.n;
}

/* an MNDP TLV: 2-byte type, 2-byte length, big-endian */
static void mndp_tlv(struct wb *w, u16 type, const void *v, u32 len)
{
	put16(w, type);
	put16(w, (u16)len);
	put(w, v, len);
}

static void mndp_text(struct wb *w, u16 type, const char *s)
{
	u32 n = (u32)strlen(s);
	if (n) mndp_tlv(w, type, s, n);
}

u32 lm_mndp_payload(const struct lm_info *in, u16 seq, u8 *buf, u32 cap)
{
	struct wb w = { buf, 0, cap, false };
	u8 up[4] = { (u8)in->uptime_s, (u8)(in->uptime_s >> 8), (u8)(in->uptime_s >> 16), (u8)(in->uptime_s >> 24) };
	put16(&w, 0);                             /* header */
	put16(&w, seq);                           /* sequence number */
	mndp_tlv(&w, 1, in->mac, 6);              /* MAC address */
	mndp_text(&w, 5, in->hostname);           /* Identity */
	mndp_text(&w, 7, in->version);            /* Version */
	mndp_text(&w, 8, in->platform);           /* Platform */
	mndp_tlv(&w, 10, up, 4);                  /* Uptime: seconds, little-endian */
	mndp_text(&w, 12, in->model);             /* Board */
	mndp_text(&w, 16, in->ifname);            /* Interface name */
	if (in->has_ip) mndp_tlv(&w, 17, in->ip, 4);   /* IPv4 address */
	return w.bad ? 0 : w.n;
}

u32 lm_csum_add(u32 sum, const u8 *p, u32 len)
{
	u32 i;
	for (i = 0; i + 1 < len; i += 2) sum += (u32)p[i] << 8 | p[i + 1];
	if (len & 1) sum += (u32)p[len - 1] << 8;
	return sum;
}

u16 lm_csum_fold(u32 sum)
{
	while (sum >> 16) sum = (sum & 0xffffu) + (sum >> 16);
	return (u16)~sum;
}

u32 lm_mndp_frame(const struct lm_info *in, u16 seq, u8 *buf, u32 cap)
{
	static const u8 any[4] = { 0, 0, 0, 0 }, all[4] = { 255, 255, 255, 255 };
	const u8 *src = in->has_ip ? in->ip : any;
	u32 pl, udp_len, ip_len;
	u16 c;
	if (cap < 14 + 20 + 8) return 0;
	pl = lm_mndp_payload(in, seq, buf + 14 + 20 + 8, cap - (14 + 20 + 8));
	if (!pl) return 0;
	udp_len = 8 + pl;
	ip_len = 20 + udp_len;
	if (ip_len > 0xffffu) return 0;
	struct wb w = { buf, 0, cap, false };
	put(&w, BCAST, 6);
	put(&w, in->mac, 6);
	put16(&w, 0x0800);
	/* IPv4 header */
	put8(&w, 0x45);
	put8(&w, 0);
	put16(&w, (u16)ip_len);
	put16(&w, seq);                           /* identification */
	put16(&w, 0);                             /* flags / fragment offset */
	put8(&w, 64);                             /* TTL */
	put8(&w, 17);                             /* UDP */
	put16(&w, 0);                             /* header checksum, below */
	put(&w, src, 4);
	put(&w, all, 4);
	/* UDP header */
	put16(&w, LM_MNDP_PORT);
	put16(&w, LM_MNDP_PORT);
	put16(&w, (u16)udp_len);
	put16(&w, 0);                             /* checksum, below */
	if (w.bad) return 0;
	c = lm_csum_fold(lm_csum_add(0, buf + 14, 20));
	buf[14 + 10] = (u8)(c >> 8);
	buf[14 + 11] = (u8)c;
	{
		/* the UDP checksum: pseudo-header (source, destination, protocol, UDP length) + the UDP header and data */
		u32 s = lm_csum_add(0, src, 4);
		s = lm_csum_add(s, all, 4);
		s += 17u + udp_len;
		s = lm_csum_add(s, buf + 14 + 20, udp_len);
		c = lm_csum_fold(s);
		if (!c) c = 0xffffu;              /* RFC 768: a computed 0 is sent as all ones */
		buf[14 + 20 + 6] = (u8)(c >> 8);
		buf[14 + 20 + 7] = (u8)c;
	}
	return 14 + ip_len;
}
