/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_net_cfg.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>

static bool all_zero(const u8 *p, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (p[i])
			return false;
	return true;
}

#define OPT1(c, k, val) ((c)->o[(c)->n++] = (struct omcid_net_opt){ (k), 1, { (val), NULL } })

/* ============================================================================== 134 IP host config data ==== */
static void cid_hex(char *out, const u8 *id)
{
	static const char hx[] = "0123456789abcdef";
	u32 k = 0;
	out[k++] = '0';                                  /* the type byte: 0 */
	out[k++] = '0';
	for (u32 i = 0; i < 25u && id[i]; i++) {
		out[k++] = hx[id[i] >> 4];
		out[k++] = hx[id[i] & 15u];
	}
	out[k] = 0;
}

static void quad(char *out, u32 cap, const u8 *a)
{
	snprintf(out, cap, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
}

bool omcid_iph_addressed(const u8 *nd)
{
	return (nd[0] & 1u) || !all_zero(nd + 32, 4);
}

bool omcid_iph_cfg_build(struct omcid_iph_cfg *c, const u8 *nd)
{
	c->n = 0;
	if (!omcid_iph_addressed(nd))
		return false;                                    /* static with no address: no interface */
	OPT1(c, OMCID_NK_DEVICE, OMCID_NET_DEVICE);
	if (nd[0] & 1u) {
		OPT1(c, OMCID_NK_PROTO, "dhcp");
		if (nd[7]) {
			cid_hex(c->cid, nd + 7);
			OPT1(c, OMCID_NK_CLIENTID, c->cid);
		}
		return true;
	}
	quad(c->ip, sizeof c->ip, nd + 32);
	quad(c->nm, sizeof c->nm, nd + 36);
	OPT1(c, OMCID_NK_PROTO, "static");
	OPT1(c, OMCID_NK_IPADDR, c->ip);
	OPT1(c, OMCID_NK_NETMASK, c->nm);
	if (!all_zero(nd + 40, 4)) {
		quad(c->gw, sizeof c->gw, nd + 40);
		OPT1(c, OMCID_NK_GATEWAY, c->gw);
	}
	return true;
}

/* ============================================================================== 347 IPv6 host config data == */
bool omcid_ip6h_addressed(const u8 *nd)
{
	return (nd[0] & 1u) && ((nd[0] & 6u) != 0 || !all_zero(nd + 48, 16));
}

bool omcid_ip6h_cfg_build(struct omcid_ip6h_cfg *c, const u8 *nd)
{
	bool st = (nd[0] & 6u) == 0;
	c->n = 0;
	if (!omcid_ip6h_addressed(nd))
		return false;
	OPT1(c, OMCID_NK_DEVICE, OMCID_NET_DEVICE);
	OPT1(c, OMCID_NK_PROTO, st ? "static" : "dhcpv6");
	if (!st && nd[7]) {
		memcpy(c->cid, nd + 7, 25);
		c->cid[25] = 0;
		OPT1(c, OMCID_NK_CLIENTID, c->cid);
	}
	if (!st)
		return true;
	omcid_v6_fmt(c->a6, sizeof c->a6, nd + 48);
	OPT1(c, OMCID_NK_IP6ADDR, c->a6);
	if (!all_zero(nd + 194, 16) && nd[193] != 0) {
		char p[48];
		omcid_v6_fmt(p, sizeof p, nd + 194);
		snprintf(c->pfx, sizeof c->pfx, "%s/%u", p, nd[193]);
		OPT1(c, OMCID_NK_IP6PREFIX, c->pfx);
	}
	if (!all_zero(nd + 64, 16)) {
		omcid_v6_fmt(c->gw6, sizeof c->gw6, nd + 64);
		OPT1(c, OMCID_NK_IP6GW, c->gw6);
	}
	if (!all_zero(nd + 80, 16) || !all_zero(nd + 96, 16)) {
		struct omcid_net_opt d = { OMCID_NK_DNS, 0, { NULL, NULL } };
		if (!all_zero(nd + 80, 16)) {
			omcid_v6_fmt(c->d1, sizeof c->d1, nd + 80);
			d.v[d.n++] = c->d1;
		}
		if (!all_zero(nd + 96, 16) && (all_zero(nd + 80, 16) || memcmp(nd + 80, nd + 96, 16) != 0)) {
			omcid_v6_fmt(c->d2, sizeof c->d2, nd + 96);
			d.v[d.n++] = c->d2;
		}
		c->o[c->n++] = d;
	}
	return true;
}

/* the IPv6 text forms (INFERENCE: what uClibc's inet_ntop/inet_pton print/accept — RFC 4291 text, the longest run of >= 2
 * zero groups compressed, lower-case hex, the BSD v4-tail forms ::a.b.c.d / ::ffff:a.b.c.d) */
void omcid_v6_fmt(char *out, u32 cap, const u8 a[16])
{
	u16 w[8];
	int best = -1, blen = 0;
	strbuf sb;
	for (int i = 0; i < 8; i++)
		w[i] = (u16)(a[2 * i] << 8 | a[2 * i + 1]);
	for (int i = 0; i < 8;) {
		int j = i;
		while (j < 8 && w[j] == 0)
			j++;
		if (j - i > blen) {
			blen = j - i;
			best = i;
		}
		i = j > i ? j : i + 1;
	}
	if (blen < 2)
		best = -1;
	sb_init(&sb, out, cap);
	for (int i = 0; i < 8; i++) {
		if (i == best) {
			sb_puts(&sb, i == 0 ? "::" : ":");
			i += blen - 1;
			continue;
		}
		if (best == 0 && i == 6 && (blen == 6 || (blen == 5 && w[5] == 0xffffu))) {
			sb_printf(&sb, "%u.%u.%u.%u", a[12], a[13], a[14], a[15]);
			break;
		}
		sb_printf(&sb, "%x", w[i]);
		if (i < 7)
			sb_putc(&sb, ':');
	}
}
