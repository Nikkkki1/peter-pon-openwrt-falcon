/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CO_KNOBS_H
#define CO_KNOBS_H

#include "co_sys.h"
#include "base/base.h"

enum { CO_PINS_HOST = 1u, CO_PINS_TX = 2u, CO_PINS_LOS = 4u, CO_PINS_ALL = 7u };

void co_pins(unsigned what, const char *log_tag);
int co_pins_verb(int argc, char **argv);

void co_knob_ignore_rx_loss(void);
void co_knob_o1_watchdog(void);        /* onu.sh o1_watchdog */
void co_knob_lan_watchdog(void);       /* onu.sh lan_watchdog */
void co_knob_lan_policer(void);        /* onu.sh lan_policer */
void co_knob_sn_power_cycling(void);   /* mod_onu's sn_power_cycling (no shell predecessor) */
void co_knob_host_shaper(void);        /* mod_onu's host_shaper, the host netdev's path limit (no shell predecessor) */
void co_knob_pon_load_sweep(void);     /* mod_onu's pon_load_sweep; never re-arms a sweep its safety check latched off */
void co_knob_start_offset(void);
void co_knob_us_pause(void);           /* mod_onu's us_pause, the upstream pause (silent where the driver has none) */
void co_knob_power_level(void);        /* mod_onu's power_level: the OLT's power-level requests (silent where the driver has none) */
void co_knob_line(void);               /* mod_onu's pon_line: the PON line taken down as if the fibre were unplugged (B75) */
void co_knobs_onu_boot(void);
/* the link to the router (gpon.onu.host_link, its flow word gpon.onu.us_pause's): LAN port 0's lane programmed again when it differs
 * from the choice's, every other
 * field of the port kept; then the EEPROM monitor reads the choice again. A Save & Apply's only: the boot's lan step programs the
 * lane at boot */
void co_knob_host_link(void);
/* the LCT VLAN (network.lct.vlan / vlan_id) against the driver's own `lanplvcg 0`: written only when it differs */
void co_knob_lct_vlan(void);
/* the LCT interface's device as netifd uses it (netifd's answer; without one, netifd's rule over the configuration:
 * device, else ifname's first word); "" = none. at_boot: netifd is not started yet and not asked, its rule is read over the configuration */
void co_lct_device(char *dev, size_t cap, bool at_boot);
struct co_lct_mac_target { char dev[64], port[64], raw[18]; u8 mac[6]; };
bool co_lct_mac_target(struct co_lct_mac_target *t, bool at_boot);
bool co_lct_mac_apply(const struct co_lct_mac_target *t, bool announce);
bool co_host_mac_boot(void);           /* the boot: the host netdev's configured MAC, before omcid and netifd (false: not set) */
void co_knob_lct_mac(void);

void co_knobs_apply(void);

/* the LCT netdev and its ONE usable MAC (`config_onu lct_mac`'s resolution, src/common/omng_mac_home.h omng_mac_pick): dev =
 * arg, else the LCT's device as netifd uses it (co_lct_device), else lct0; the note line is logged when a set candidate was
 * refused (log_note) */
void co_lct_mac_pick(const char *arg, char *dev, size_t devcap, u8 mac[6], bool log_note);
/* THE pick (omng_mac_home.h) for interface iface over config_onu's own configuration reader, with this boot's ethaddr (the
 * kernel command line); netdev NULL = the interface's netdev by netifd's rule over the configuration (dev, devcap: the netdev
 * used). The note line is logged when a set candidate was refused (log_note). N3: the LCT step and the host MAC's env writer. */
struct omng_mac_pick;
void co_mac_pick(const char *iface, unsigned offset, const char *netdev, char *dev, size_t devcap, struct omng_mac_pick *r,
		 bool log_note);
/* omng_cfg_get over co_uci_get (trimmed, as every reader of the MAC options read them) */
long co_cfg_get(void *u, const char *path, char *out, unsigned cap);

#endif
