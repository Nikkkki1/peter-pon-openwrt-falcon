/* SPDX-License-Identifier: GPL-2.0-only */
#include "mp.h"
#include "omng_status.h"
#include "str/str.h"
#include "parse/parse.h"
#include <string.h>
#include <errno.h>

/* /proc/net/dev: one line per interface, "  name: rxbytes rxpackets rxerrs rxdrop fifo frame compressed multicast
 * txbytes txpackets txerrs txdrop fifo colls carrier compressed" — 16 decimal counters after the colon. */
int mp_parse_netdev(const char *text, const char *dev, struct mp_ctr *c)
{
	size_t dn = strlen(dev);
	const char *p = text;
	memset(c, 0, sizeof *c);
	while (p && *p) {
		const char *colon = strchr(p, ':');
		const char *nl = strchr(p, '\n');
		if (colon && (!nl || colon < nl)) {
			const char *ns = p;
			const char *ne = colon;
			while (ns < ne && (*ns == ' ' || *ns == '\t')) ns++;      /* trim the right-justified name */
			while (ne > ns && (ne[-1] == ' ' || ne[-1] == '\t')) ne--;
			if ((size_t)(ne - ns) == dn && !strncmp(ns, dev, dn)) {
				u64 v[16];
				const char *q = colon + 1, *e;
				int i = 0;
				for (; i < 16; i++) {
					while (*q == ' ' || *q == '\t') q++;
					if (parse_u64(q, &e, 10, &v[i]) || e == q) break;
					q = e;
				}
				if (i < 16) return -1;                                /* a short/garbled row: not found */
				c->rx_bytes = v[0];  c->rx_packets = v[1];  c->rx_errors = v[2];  c->rx_dropped = v[3];
				c->tx_bytes = v[8];  c->tx_packets = v[9];  c->tx_errors = v[10]; c->tx_dropped = v[11];
				c->present = true;
				return 0;
			}
		}
		p = nl ? nl + 1 : NULL;
	}
	return -1;
}

u64 mp_rx(const struct mp_run *r)
{
	if (r->windowed && r->delta_ok) return r->c1.rx_packets - r->c0.rx_packets;
	return r->c0.rx_packets;
}

u64 mp_tx(const struct mp_run *r)
{
	if (r->windowed && r->delta_ok) return r->c1.tx_packets - r->c0.tx_packets;
	return r->c0.tx_packets;
}

enum mp_verdict mp_decide(const struct mp_run *r)
{
	if (!r->configured) return MP_V_NOT_CONFIGURED;
	if (!r->c0.present) return MP_V_NO_NETDEV;
	/* off fibre / not ranged — the most specific "cannot judge" */
	if (r->state >= 0 && r->state != MP_O5) return MP_V_NOT_O5;
	if (r->link.have && !r->link.up) return MP_V_PORT_DOWN;          /* admin down */
	if (r->link.carrier_known && !r->link.carrier) return MP_V_PORT_DOWN;   /* L1/carrier down (fibre-less, O1) */
	if (r->state < 0 && !(r->link.carrier_known && r->link.carrier)) return MP_V_NOT_O5;  /* cannot confirm the link */
	/* the link is believed up and ranged */
	if (r->link.leased) return MP_V_WORKING;
	if (mp_tx(r) == 0) return MP_V_NO_TX;
	if (mp_rx(r) > 0) return MP_V_VLAN_NOT_SERVED;                   /* (b) */
	return MP_V_VLAN_NOT_REACHING;                                  /* (a) */
}

const char *mp_verdict_name(enum mp_verdict v)
{
	switch (v) {
	case MP_V_NOT_CONFIGURED:    return "not_configured";
	case MP_V_NO_NETDEV:         return "no_netdev";
	case MP_V_NOT_O5:            return "not_o5";
	case MP_V_PORT_DOWN:         return "port_down";
	case MP_V_WORKING:           return "working";
	case MP_V_NO_TX:             return "no_tx";
	case MP_V_VLAN_NOT_SERVED:   return "vlan_not_served";
	case MP_V_VLAN_NOT_REACHING: return "vlan_not_reaching";
	}
	return "unknown";
}

const char *mp_diagnosis(enum mp_verdict v)
{
	switch (v) {
	case MP_V_WORKING:           return "working";
	case MP_V_VLAN_NOT_SERVED:   return "b";
	case MP_V_VLAN_NOT_REACHING: return "a";
	default:                     return NULL;        /* NO_TX / not-O5 / down / absent / unconfigured: no a/b yet */
	}
}

const char *mp_reason(enum mp_verdict v)
{
	switch (v) {
	case MP_V_NOT_CONFIGURED:
		return "No management VLAN is configured (gpon.onu.mgmt_vlan is unset). Nothing to probe.";
	case MP_V_NO_NETDEV:
		return "The IP-host netdev is not present; the management datapath is not up on this unit.";
	case MP_V_NOT_O5:
		return "The PON is not in O5 (off fibre, or not yet ranged). Cannot tell whether the management VLAN "
		       "reaches the module — run this while the link is up on fibre.";
	case MP_V_PORT_DOWN:
		return "The IP-host port is down (no carrier or administratively down). Cannot judge the management VLAN yet.";
	case MP_V_WORKING:
		return "An address is present on the management interface: the management VLAN is working.";
	case MP_V_NO_TX:
		return "The module is transmitting nothing on the IP-host port (no DHCP DISCOVER egressing). Our own datapath "
		       "is not emitting on the management VLAN — this is a module-side setup problem, not the operator's.";
	case MP_V_VLAN_NOT_SERVED:
		return "(b) The management VLAN reaches the module — frames arrive on the IP-host port — but no address was "
		       "obtained. The VLAN is carried to this ONU; the BNG is not serving DHCP to the module's MAC on it. Manage "
		       "the module through the router.";
	case MP_V_VLAN_NOT_REACHING:
		return "(a) Nothing arrives on the IP-host port while the module is transmitting: the management VLAN is not "
		       "carried down to this ONU. The OLT is not delivering this VLAN to the module.";
	}
	return "";
}

/* ----------------------------------------------------------------------------------------------------- render */
static void key_u64(strbuf *sb, const char *k, u64 v)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	sb_putu64(sb, v);
}

static void key_bool(strbuf *sb, const char *k, bool v)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	omng_json_bool(sb, v);
}

/* a tri-state bool: null when !known */
static void key_boolq(strbuf *sb, const char *k, bool known, bool v)
{
	sb_putc(sb, ',');
	omng_json_key(sb, k);
	if (known) omng_json_bool(sb, v);
	else sb_puts(sb, "null");
}

static void ctr_obj(strbuf *sb, const struct mp_ctr *c)
{
	sb_puts(sb, "{\"present\":");
	omng_json_bool(sb, c->present);
	key_u64(sb, "rx_packets", c->rx_packets);
	key_u64(sb, "rx_bytes", c->rx_bytes);
	key_u64(sb, "tx_packets", c->tx_packets);
	key_u64(sb, "tx_bytes", c->tx_bytes);
	key_u64(sb, "rx_errors", c->rx_errors);
	key_u64(sb, "rx_dropped", c->rx_dropped);
	key_u64(sb, "tx_errors", c->tx_errors);
	key_u64(sb, "tx_dropped", c->tx_dropped);
	sb_putc(sb, '}');
}

static const struct { u32 bit; const char *name; } ERRS[] = {
	{ MP_E_NO_NETDEV, "no_netdev" }, { MP_E_NO_STATUS, "no_status" }, { MP_E_NOT_O5, "not_o5" },
	{ MP_E_NO_CARRIER, "no_carrier" }, { MP_E_NO_UCI, "no_uci" }, { MP_E_LINK_UNREADABLE, "link_unreadable" },
	{ MP_E_INTERRUPTED, "interrupted" }, { MP_E_WINDOW_TORN, "window_torn" },
};

void mp_render(strbuf *sb, const struct mp_run *r)
{
	enum mp_verdict v = mp_decide(r);
	const char *diag = mp_diagnosis(v);
	bool first = true;

	sb_puts(sb, "{\"version\":\"" MP_VERSION "\"");
	key_bool(sb, "configured", r->configured);
	sb_puts(sb, ",\"mgmt_vlan\":");
	if (r->mgmt_vlan >= 0) sb_putu(sb, (u32)r->mgmt_vlan);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"iface\":");
	omng_json_str(sb, r->iface);
	sb_puts(sb, ",\"device\":");
	omng_json_str(sb, r->device);

	sb_puts(sb, ",\"fibre\":{\"ploam_state\":");
	if (r->state >= 0) sb_putu(sb, (u32)r->state);
	else sb_puts(sb, "null");
	key_bool(sb, "o5", r->state == MP_O5);
	key_boolq(sb, "carrier", r->link.carrier_known, r->link.carrier);
	key_boolq(sb, "up", r->link.have, r->link.up);
	sb_putc(sb, '}');

	sb_puts(sb, ",\"counters\":");
	ctr_obj(sb, &r->c0);

	sb_puts(sb, ",\"window\":");
	if (r->windowed) {
		sb_puts(sb, "{\"ms\":");
		sb_putu(sb, r->window_ms);
		key_bool(sb, "delta_ok", r->delta_ok);
		key_u64(sb, "rx_packets", r->delta_ok ? r->c1.rx_packets - r->c0.rx_packets : 0);
		key_u64(sb, "rx_bytes", r->delta_ok ? r->c1.rx_bytes - r->c0.rx_bytes : 0);
		key_u64(sb, "tx_packets", r->delta_ok ? r->c1.tx_packets - r->c0.tx_packets : 0);
		key_u64(sb, "tx_bytes", r->delta_ok ? r->c1.tx_bytes - r->c0.tx_bytes : 0);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}

	sb_puts(sb, ",\"lease\":{\"leased\":");
	omng_json_bool(sb, r->link.leased);
	sb_puts(sb, ",\"ipv4\":");
	if (r->link.leased && r->link.ipv4[0]) omng_json_str(sb, r->link.ipv4);
	else sb_puts(sb, "null");
	sb_putc(sb, '}');

	sb_puts(sb, ",\"verdict\":");
	omng_json_str(sb, mp_verdict_name(v));
	sb_puts(sb, ",\"diagnosis\":");
	if (diag) omng_json_str(sb, diag);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"reason\":");
	omng_json_str(sb, mp_reason(v));

	sb_puts(sb, ",\"errors\":[");
	for (u32 i = 0; i < ARRAY_LEN(ERRS); i++) {
		if (!(r->errors & ERRS[i].bit)) continue;
		if (!first) sb_putc(sb, ',');
		omng_json_str(sb, ERRS[i].name);
		first = false;
	}
	sb_puts(sb, "]");
	key_u64(sb, "cost_ms", r->cost_ms);
	sb_putc(sb, '}');
}

void mp_render_text(strbuf *sb, const struct mp_run *r)
{
	enum mp_verdict v = mp_decide(r);
	const char *diag = mp_diagnosis(v);
	sb_puts(sb, "management VLAN probe (IP-host path: LAN port 4 / EPN 68 / netdev ");
	sb_puts(sb, r->device);
	sb_puts(sb, ")\n");
	sb_puts(sb, "  management VLAN : ");
	if (r->mgmt_vlan >= 0) sb_putu(sb, (u32)r->mgmt_vlan);
	else sb_puts(sb, "(not configured)");
	sb_puts(sb, "\n  PLOAM state     : ");
	if (r->state >= 0) { sb_putu(sb, (u32)r->state); if (r->state == MP_O5) sb_puts(sb, " (O5)"); }
	else sb_puts(sb, "unknown");
	sb_puts(sb, "\n  TX (host)       : ");
	sb_putu64(sb, mp_tx(r));
	sb_puts(sb, " packets\n  RX (host)       : ");
	sb_putu64(sb, mp_rx(r));
	sb_puts(sb, r->windowed ? " packets (over the window)\n" : " packets (since boot)\n");
	sb_puts(sb, "  lease           : ");
	if (r->link.leased && r->link.ipv4[0]) sb_puts(sb, r->link.ipv4);
	else sb_puts(sb, "none");
	sb_puts(sb, "\n  verdict         : ");
	sb_puts(sb, mp_verdict_name(v));
	if (diag) { sb_puts(sb, "  [diagnosis "); sb_puts(sb, diag); sb_puts(sb, "]"); }
	sb_puts(sb, "\n  ");
	sb_puts(sb, mp_reason(v));
	sb_putc(sb, '\n');
}
