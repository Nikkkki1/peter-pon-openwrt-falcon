/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_MAC_HOME_H
#define OMNG_MAC_HOME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "omng_mac.h"

/* `uci -q get PATH` into out (cap > 0, always terminated): the value's length (>= 0) when found, < 0 when not */
typedef long (*omng_cfg_get)(void *u, const char *path, char *out, unsigned cap);

/* the interfaces of ours with a MAC setting: the interface, its offset on octet 5 (omng_mac_port_offset: lct* 2, host 0), the
 * word a log line names it by */
struct omng_mac_iface { const char *iface; unsigned offset; const char *label; };
#define OMNG_MAC_IFACES_N 2
static const struct omng_mac_iface OMNG_MAC_IFACES[OMNG_MAC_IFACES_N] = { { "lct", 2u, "LCT" }, { "host", 0u, "Host" } };
#define OMNG_MAC_HOME_SUFFIX "_dev"
#define OMNG_MAC_NETDEV_MAX 24          /* a netdev name this rule handles (IFNAMSIZ 16, with room); longer = no netdev */

/* netifd's rule for an interface's netdev over the configuration (interface.c: a `device` option, even an empty one, beats the
 * legacy `ifname`, whose first word is taken): netifd_dev = netifd's own answer when a caller has one ("" / NULL = none),
 * device / ifname NULL = the option does not exist. out "" = no netdev; a name that does not fit is no netdev (never cut).
 * gpon_keys.c gk_lct_device is this rule (omcid's -g and config_onu's LCT port). */
static inline void omng_netdev_rule(char *out, size_t cap, const char *netifd_dev, const char *device, const char *ifname)
{
	const char *src = netifd_dev && netifd_dev[0] ? netifd_dev : device ? device : ifname ? ifname : "";
	size_t n = src == ifname ? strcspn(src, " \t") : strlen(src);
	if (!cap)
		return;
	if (n >= cap)
		n = 0;
	memcpy(out, src, n);
	out[n] = 0;
}

/* the netdev of network.<iface> by netifd's rule over the configuration (no netifd answer) */
static inline void omng_mac_iface_netdev(omng_cfg_get get, void *u, const char *iface, char *out, size_t cap)
{
	char key[64], dv[64], iv[64];
	bool hd, hi;
	snprintf(key, sizeof key, "network.%s.device", iface);
	hd = get && get(u, key, dv, sizeof dv) >= 0;
	snprintf(key, sizeof key, "network.%s.ifname", iface);
	hi = get && get(u, key, iv, sizeof iv) >= 0;
	omng_netdev_rule(out, cap, NULL, hd ? dv : NULL, hi ? iv : NULL);
}

/* the home: the index N of the LAST `config device` (network.@device[N]) whose `name` is netdev — the one netifd applies — or
 * -1 when none names it; *count (may be NULL) = how many name it (netifd ignores all but the last) */
static inline int omng_mac_home_find(omng_cfg_get get, void *u, const char *netdev, unsigned *count)
{
	char key[48], v[OMNG_MAC_NETDEV_MAX + 8];
	int last = -1;
	unsigned n = 0;
	for (unsigned i = 0; get && netdev && netdev[0] && i < 4096u; i++) {
		snprintf(key, sizeof key, "network.@device[%u]", i);
		if (get(u, key, v, sizeof v) < 0)
			break;
		snprintf(key, sizeof key, "network.@device[%u].name", i);
		if (get(u, key, v, sizeof v) >= 0 && !strcmp(v, netdev)) {
			last = (int)i;
			n++;
		}
	}
	if (count)
		*count = n;
	return last;
}

enum { OMNG_MAC_SRC_DEVICE = 0, OMNG_MAC_SRC_IFACE = 1, OMNG_MAC_SRC_ETHADDR = 2, OMNG_MAC_SRC_VENDOR = 3 };
struct omng_mac_pick {
	unsigned char mac[6];
	int src;                         /* OMNG_MAC_SRC_* */
	int rc[3];                       /* omng_mac_check of the home's, the interface's (EMPTY when not read), ethaddr */
	int dev_idx;                     /* the home: network.@device[dev_idx]; -1 = no `config device` names the netdev */
	unsigned ndev;                   /* how many name it */
	char path[64];                   /* the key of the configured candidate read — the home's macaddr when a device section names
					  * the netdev, else the interface's — whether it is set and usable or not ("" = no reader) */
};

/* the order alone, on the values (PURE core; NULL / "" = not set): dev_mac the home's, if_mac the interface's (pass NULL where a
 * device section names the netdev: netifd's rule), ethaddr the command line's, offset the netdev's */
static inline void omng_mac_resolve(const char *dev_mac, const char *if_mac, const char *ethaddr, unsigned offset,
				    struct omng_mac_pick *r)
{
	const char *cand[2] = { dev_mac, if_mac };
	unsigned char base[6];
	r->src = OMNG_MAC_SRC_VENDOR;
	r->rc[0] = r->rc[1] = r->rc[2] = OMNG_MAC_EMPTY;
	for (int i = 0; i < 2; i++) {
		r->rc[i] = omng_mac_check(cand[i], r->mac);
		if (r->rc[i] == OMNG_MAC_OK) {
			r->src = i;
			if (i == 0)
				r->rc[1] = OMNG_MAC_EMPTY;
			return;
		}
	}
	r->rc[2] = omng_mac_check(ethaddr, base);
	r->src = omng_mac_unit(ethaddr, offset, r->mac) ? OMNG_MAC_SRC_ETHADDR : OMNG_MAC_SRC_VENDOR;
	if (omng_mac_bytes_rc(r->mac) == OMNG_MAC_OK)
		return;
	/* not reachable today (the derivation changes octet 5 only, never through zero, and keeps octet 1's multicast bit), kept
	 * so that a future offset rule can never hand out an unusable MAC */
	r->src = OMNG_MAC_SRC_VENDOR;
	omng_mac_derive(OMNG_MAC_VENDOR_BASE, offset, r->mac);
}

/* THE PICK for interface iface on netdev (see the header): get / u the configuration, ethaddr the command line's (NULL = none) */
static inline void omng_mac_pick(omng_cfg_get get, void *u, const char *iface, const char *netdev, const char *ethaddr,
				 unsigned offset, struct omng_mac_pick *r)
{
	char dk[64], dv[64], iv[64];
	bool hd = false, hi = false;
	memset(r, 0, sizeof *r);
	r->dev_idx = omng_mac_home_find(get, u, netdev, &r->ndev);
	if (r->dev_idx >= 0) {
		snprintf(dk, sizeof dk, "network.@device[%d].macaddr", r->dev_idx);
		hd = get(u, dk, dv, sizeof dv) >= 0;
	} else if (get) {
		snprintf(dk, sizeof dk, "network.%s.macaddr", iface);
		hi = get(u, dk, iv, sizeof iv) >= 0;
	}
	omng_mac_resolve(hd ? dv : NULL, hi ? iv : NULL, ethaddr, offset, r);
	if (get)
		snprintf(r->path, sizeof r->path, "%s", dk);
}

/* the MAC is the configuration's (the home's, or the interface's where no device section names the netdev) */
static inline bool omng_mac_configured(const struct omng_mac_pick *r)
{
	return r->src == OMNG_MAC_SRC_DEVICE || r->src == OMNG_MAC_SRC_IFACE;
}

static inline bool omng_mac_pick_note(const struct omng_mac_pick *r, const char *iface, const char *netdev, char *out, size_t cap)
{
	char names[3][64];
	size_t at;
	bool any = false;
	if (!cap)
		return false;
	out[0] = 0;
	snprintf(names[0], sizeof names[0], "the device section of %s (network: config device)", netdev);
	snprintf(names[1], sizeof names[1], "network.%s.macaddr", iface);
	snprintf(names[2], sizeof names[2], "the U-Boot ethaddr");
	at = (size_t)snprintf(out, cap, "%s MAC: ", netdev);
	for (int i = 0; i < 3 && i < r->src && at < cap; i++) {
		if (r->rc[i] >= 0)
			continue;
		at += (size_t)snprintf(out + at, cap - at, "%s%s is %s", any ? "; " : "", names[i], omng_mac_why(r->rc[i]));
		any = true;
	}
	if (!any) {
		out[0] = 0;
		return false;
	}
	if (at < cap) {
		static const char *const used[4] = { "its device section", "", "the MAC derived from the U-Boot ethaddr",
						     "the vendor's default MAC" };
		snprintf(out + at, cap - at, "; not usable for %s, so it uses %s.", netdev,
			 r->src == OMNG_MAC_SRC_IFACE ? names[1] : used[r->src]);
	}
	return true;
}

#ifdef LIB_UCF_H
/* omng_cfg_get over a ucf model (u = const ucf_pkg *): `uci -q get` on it (ucf_get_joined: a section answers its type, a list
 * its items joined by ' '). For a writer deciding on the model it holds under its commit lock (ucf_commit_edit). */
static inline long omng_ucf_get(void *u, const char *path, char *out, unsigned cap)
{
	char pb[160];
	char *pk, *se, *op, *va;
	strbuf o;
	if (!cap)
		return -1;
	out[0] = 0;
	if (snprintf(pb, sizeof pb, "%s", path) >= (int)sizeof pb || ucf_split_ptr(pb, &pk, &se, &op, &va) || va || !se ||
	    strcmp(pk, ((const ucf_pkg *)u)->name))
		return -1;
	sb_init(&o, out, cap);
	if (ucf_get_joined((const ucf_pkg *)u, se, op, &o) < 0)
		return -1;
	return (long)strlen(out);
}
#endif

#endif
