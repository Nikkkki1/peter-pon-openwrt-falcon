/* SPDX-License-Identifier: GPL-2.0-only */
#include "co_hold.h"
#include "co_sys.h"
#include "co_pure.h"
#include "co_goi.h"
#include "co_uboot.h"
#include "co_stall.h"
#include "co_cred.h"
#include "co_knobs.h"
#include "boot/cb.h"
#include "../common/omng_flashbad.h"
#include "../common/omng_lct.h"
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "arena/arena.h"
#include "crc32/crc32.h"
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/file.h>
#include <dirent.h>
#include "../common/omng_reboot.h"
#include "../common/gpon_keys.h"
#include "../common/gpon_keys_facts.h"
#include "../common/omng_service.h"      /* service_state */

#include "../common/omng_ident.h"
#include "../common/omng_loid.h"
#include "../common/omng_gpio.h"
#include "../common/omng_mac_home.h"   /* THE MAC rule and its resolver */
#include "../common/omng_cmdline.h"
#include "../common/omng_env.h"
#include "../common/omng_status.h"
#include "../common/omng_paths.h"
#include "../common/omng_fwzone.h"
#include "../sfp_i2c/sfp_img.h"
#include "../common/omng_board.h"

#define GOI_STAMP "/etc/optic/.goi_recovered"
#define GOI_BACKUP_PREV "/etc/optic/goi_config.env.prev"
#define GOI_BACKUP_ORIG "/etc/optic/goi_config.env.orig"
#define OMCID_BIN OMNG_BIN_OMCID


static void get_device_info(char *sn, size_t sncap, char *vendor, size_t vcap)
{
	char ns[CO_V];
	co_uci_get("gpon.onu.nSerial", ns, sizeof ns);
	co_sn_normalise(ns, sn, sncap, vendor, vcap);   /* ONE copy of the notation rule (co_pure.h), the boot's too */
}

/* ========================================================================== GPON identity (env/uci -> EEPROM) */
static const char *cred_shown(const u8 *b, u32 n, bool hex, char *out, size_t cap)
{
	for (u32 i = 0; i < n && !hex; i++)
		hex = b[i] < 0x21 || b[i] > 0x7e || b[i] == '"' || b[i] == '\'' || b[i] == ',';
	if (!hex) {
		u32 k = n < cap - 1 ? n : (u32)cap - 1;
		memcpy(out, b, k);
		out[k] = 0;
		return out;
	}
	static const char dig[] = "0123456789abcdef";
	u32 k = 0;
	for (u32 i = 0; i < n && k + 2 < cap; i++) {
		out[k++] = dig[b[i] >> 4];
		out[k++] = dig[b[i] & 15];
	}
	out[k] = 0;
	strlcat(out, " (hex)", cap);
	return out;
}

static bool clear_allowed(const char *name);     /* below cmd_reload */
static void update_sfp_i2c(int idx, const char *nv, const char *old, const char *name, bool init)
{
	/* every value is logged, the credentials (9 LOID, 10 LOID password, 11 PLOAM password) in cred_shown's form */
	static char sh[2 * CO_V + 8];
	bool secret = idx == 9 || idx == 10 || idx == 11;
	const char *shown = secret ? cred_shown((const u8 *)nv, (u32)strlen(nv), false, sh, sizeof sh) : nv;
	if (init) {
		if (nv[0]) {
			co_log("Setting %s: %s.", name, shown);
			co_sfp_i2c_set(idx, nv);
		}
	} else if (nv[0]) {
		if (!old || !str_eq(nv, old)) {
			co_log("Setting %s: %s.", name, shown);
			co_sfp_i2c_set(idx, nv);
		}
	} else if (clear_allowed(name)) {
		co_log("Clearing %s.", name);
		co_sfp_i2c_set(idx, "");
	}
}

static void apply_env_to_uci(void)
{
	char v[CO_V], a[CO_V];
	if (co_env_get("nSerial", v, sizeof v) == 0) {
		/* never change an identity value the user did not edit — vendor_id / equipment_id ARE what the OLT
		 * receives, so the SN does not overwrite them (stock set both from it here). */
		co_uci_set("gpon.onu.nSerial", v);
	}
	if (co_env_get("omci_loid", v, sizeof v) == 0) co_uci_set("gpon.onu.omci_loid", v);
	if (co_env_get("omci_lpwd", v, sizeof v) == 0) co_uci_set("gpon.onu.omci_lpwd", v);
	if (co_env_get("nPassword", v, sizeof v) == 0) {
		u8 b[CO_PLOAM_LEN];
		if (co_npassword_bytes(v, b, NULL) == CO_NPW_BAD) {
			co_log("nPassword in the U-Boot environment has no known form; ploam_password left unchanged.");
		} else if (co_ploam_notation(b, a, sizeof a)) {
			co_uci_set("gpon.onu.ploam_password", a);
			co_uci_set("gpon.onu.ploam_password_fmt", "hex");
		} else {
			co_uci_set("gpon.onu.ploam_password", a);
			co_uci_delete("gpon.onu.ploam_password_fmt");
		}
		explicit_bzero(b, sizeof b);
		explicit_bzero(a, sizeof a);
	}
	explicit_bzero(v, sizeof v);
	co_uci_commit("gpon.onu");
}

static bool a2_serial_stored(const char *sn)
{
	static u8 img[SFP_IMG];
	u8 want[8];
	if (!co_env_readable()) return false;           /* unknown: written, as before */
	const char *v = co_env_peek("sfp_a2_info");
	memset(img, 0, sizeof img);
	if (!v || sfp_decode(v, img, NULL) != 0) return false;
	sfp_sn_bytes(want, sn);
	return !memcmp(img + 233, want, 8);
}

static bool apply_gpon_sn(bool init, bool may_clear)
{
	char sn[CO_V], raw[CO_V];
	get_device_info(sn, sizeof sn, NULL, 0);
	co_uci_get("gpon.onu.nSerial", raw, sizeof raw);
	if (raw[0] && !str_eq(raw, sn)) {
		co_uci_set("gpon.onu.nSerial", sn);
		co_uci_commit("gpon.onu");
	}
	if (sn[0] && (init || !a2_serial_stored(sn))) {
		co_log("Setting GPON SN: %s.", sn);
		co_sfp_i2c_set(8, sn);
		return true;
	}
	if (!init && !sn[0] && may_clear && clear_allowed("GPON SN")) {
		co_log("Clearing GPON SN.");
		co_sfp_i2c_set(8, "");
		return true;
	}
	return false;
}

static void apply_loid(bool init)
{
	char v[CO_V], old[CO_V];
	co_uci_get("gpon.onu.omci_loid", v, sizeof v);
	co_env_get("omci_loid", old, sizeof old);
	update_sfp_i2c(9, v, old, "LOID", init);
}

static void apply_loid_password(bool init)
{
	char v[CO_V], old[CO_V];
	co_uci_get("gpon.onu.omci_lpwd", v, sizeof v);
	co_env_get("omci_lpwd", old, sizeof old);
	update_sfp_i2c(10, v, old, "LOID Password", init);
	explicit_bzero(v, sizeof v);
	explicit_bzero(old, sizeof old);
}

static void apply_ploam_password(bool init)
{
	static char v[CO_V], f[64], hex[CO_V], arg[CO_V];
	u8 nb[CO_PLOAM_LEN], ob[CO_PLOAM_LEN];
	co_uci_get_raw("gpon.onu.ploam_password", v, sizeof v);
	co_uci_get("gpon.onu.ploam_password_fmt", f, sizeof f);
	int r = co_ploam_bytes(f, v, nb);
	if (r < 0) {
		co_log("PLOAM password not written: the configured value is not valid (%s).", co_ploam_error(r));
	} else if (r == CO_PW_EMPTY) {
		if (!init && clear_allowed("Ploam Password")) {
			co_log("Clearing %s.", "Ploam Password");
			co_sfp_i2c_set(11, "");
		}
	} else {
		bool same = !init && co_env_get("nPassword", hex, sizeof hex) == 0 &&
			    co_npassword_bytes(hex, ob, NULL) > CO_NPW_EMPTY && !memcmp(nb, ob, sizeof nb);
		if (!same) {
			u32 z = 0;                                  /* the first 0x00; a non-zero byte after it needs -X */
			while (z < CO_PLOAM_LEN && nb[z]) z++;
			bool tail = false;
			for (u32 i = z; i < CO_PLOAM_LEN; i++) tail |= nb[i] != 0;
			co_log("Setting %s: %s.", "Ploam Password", cred_shown(nb, tail ? CO_PLOAM_LEN : z, tail, arg, sizeof arg));
			if (tail) {
				co_ploam_hex(nb, arg, sizeof arg);
				co_sfp_i2c_set_hex(11, arg);
			} else {
				memcpy(arg, nb, z);
				arg[z] = 0;
				co_sfp_i2c_set(11, arg);
			}
		}
	}
	explicit_bzero(v, sizeof v);
	explicit_bzero(hex, sizeof hex);
	explicit_bzero(arg, sizeof arg);
	explicit_bzero(nb, sizeof nb);
	explicit_bzero(ob, sizeof ob);
}

/* ========================================================================== network (uci -> U-Boot env) */
static void set_env1(const char *name, const char *val)
{
	const char *n[1] = { name }, *v[1] = { val };
	co_env_set(n, v, 1);
}

static void apply_lct_net(void)
{
	static char ip[CO_V], nm[CO_V], gw[CO_V], old[CO_V];
	char addr[16], mask[16], gwv[16], ok[16];
	const char *n[3], *v[3];
	u32 k = 0;
	bool addr_ok;
	co_uci_get("network.lct.ipaddr", ip, sizeof ip);
	co_uci_get("network.lct.netmask", nm, sizeof nm);
	{
		if ((addr_ok = co_lct_addr(ip, nm, addr, sizeof addr, mask, sizeof mask))) {
			co_env_get("ipaddr", old, sizeof old);
			if (!str_eq(addr, old)) {
				co_log("Setting IP Address: %s.", addr);
				n[k] = "ipaddr", v[k++] = addr;
			}
			co_env_get("netmask", old, sizeof old);
			if (mask[0] && !str_eq(mask, old)) {
				co_log("Setting Netmask: %s.", mask);
				n[k] = "netmask", v[k++] = mask;
			}
		} else if (ip[0])
			co_log("IP Address not written to the U-Boot environment: \"%s\" is not an IPv4 address the boot loader can hand over.", ip);
	}
	if (addr_ok) {                                  /* the gateway is judged against a usable address only */
		co_uci_get("network.lct.gateway", gw, sizeof gw);
		co_env_get("gatewayip", old, sizeof old);
		int why = co_lct_gw(ip, nm, gw, ok, sizeof ok);
		if (!gw[0] || (why != CO_GW_OK && why != CO_GW_NOT_IPV4)) {
			if (gw[0]) co_log("Gateway IP Address %s not used: %s.", gw, co_lct_gw_why(why));
			if (old[0]) {
				co_log("Removing Gateway IP Address.");
				n[k] = "gatewayip", v[k++] = "";
			}
		} else if (why == CO_GW_OK && co_lct_ip4(gw, strlen(gw), 255, gwv, sizeof gwv)) {
			if (!str_eq(gwv, old)) {
				co_log("Setting Gateway IP Address: %s.", gwv);
				n[k] = "gatewayip", v[k++] = gwv;
			}
		} else
			co_log("Gateway IP Address not written to the U-Boot environment: \"%s\" is not an IPv4 address.", gw);
	}
	if (k) co_env_set(n, v, k);
}

/* the boot's lct step (config_onu boot, step C) ends with the env made equal to network.lct (apply_lct_net) */
void co_cmd_lct_env(void)
{
	apply_lct_net();
}

static void apply_host_mac(void)
{
	char old[CO_V], canon[18], dev[64];
	struct omng_mac_pick r;
	co_mac_pick("host", 0, NULL, dev, sizeof dev, &r, false);
	if (!omng_mac_configured(&r)) {
		int rc = r.dev_idx >= 0 ? r.rc[0] : r.rc[1];
		if (rc < 0)
			co_log("Host MAC Address not written to the U-Boot environment: %s is %s; the unit keeps its MAC.",
			       r.dev_idx >= 0 ? "the device section of host" : "network.host.macaddr", omng_mac_why(rc));
		return;
	}
	omng_mac_fmt(r.mac, canon, true);
	co_env_get("ethaddr", old, sizeof old);
	co_upper(old);
	if (!str_eq(canon, old)) {      /* the same octets in another notation are rewritten canonically: falcon.sh reads ':' only */
		co_log("Setting Host MAC Address: %s.", canon);
		set_env1("ethaddr", canon);
	}
}

#ifdef CONFIG_ONU_SANDBOX
static int cmd_lct_mac(const char *arg)
{
	char dev[64], out[18];
	u8 mac[6];
	co_lct_mac_pick(arg, dev, sizeof dev, mac, true);     /* co_knobs.c: the ONE resolution (the live filter uses it too) */
	omng_mac_fmt(mac, out, false);
	dprintf(1, "%s\n", out);
	return 0;
}
/* `config_onu lct_gw IPADDR NETMASK GATEWAY`: lct.sh's boot-time gateway decision — co_lct_gw's rule (co_pure.h) over
 * the LCT's address (network.lct.ipaddr as `uci get` prints it, every entry of a list), its netmask option and the gateway
 * lct.sh is about to keep (`ip=`'s, else the configured one). Exit 0 with the canonical address on stdout when it is a usable
 * host of the LCT subnet; exit 1 with nothing on stdout otherwise (lct.sh then deletes network.lct.gateway), and ONE syslog
 * line saying why for a gateway that was set; exit 2 on a wrong command line. Writes nothing. */
static int cmd_lct_gw(int argc, char **argv)
{
	char out[16];
	if (argc != 5) {
		dprintf(2, "usage: config_onu lct_gw IPADDR NETMASK GATEWAY\n");
		return 2;
	}
	int why = co_lct_gw(argv[2], argv[3], argv[4], out, sizeof out);
	if (why == CO_GW_OK) {
		dprintf(1, "%s\n", out);
		return 0;
	}
	if (why != CO_GW_ABSENT) co_log("LCT gateway %s not used: %s.", argv[4], co_lct_gw_why(why));
	return 1;
}
#endif

static int cmd_mac(const char *name)
{
	static char cl[4096];
	char eth[64], out[18];
	u8 mac[6];
	int off = omng_mac_port_offset(name);
	if (off < 0) {
		if (name) dprintf(2, "config_onu mac: unknown port '%s' (host, lct0, lan1, wan)\n", name);
		else dprintf(2, "config_onu mac: a port name is needed (host, lct0, lan1, wan)\n");
		return 2;
	}
	if (io_read_file("/proc/cmdline", cl, sizeof cl) < 0) cl[0] = 0;
	(void)omng_cmdline_get(cl, "ethaddr", eth, sizeof eth);
	(void)omng_mac_unit(eth, (unsigned)off, mac);
	explicit_bzero(eth, sizeof eth);
	omng_mac_fmt(mac, out, false);
	dprintf(1, "%s\n", out);
	return 0;
}


#define MGMT_DEV "@host"               /* device of network.host6 as 02_network generates it: an alias of iface `host` */

/* the module's interfaces in the firewall zones' network lists (common/omng_fwzone.h: THE table, the four rules). only =
 * NULL: all of them (`config_onu fw_zones`: an image's first boot — target base-files uci-defaults/90-gpon-network — and a
 * configuration restore, unit_env); "mgmt": that one (the reconcile above). The firewall package is committed BEFORE the
 * network one, and the network one only when the firewall commit succeeded: an interface-side zone is dropped only once its
 * list entry is saved. Both packages are read into buffers of this function's own (the get cache may drop a model on its
 * next load). 0, or 1 when a change was due and could not be saved / planned (logged). */
static int co_fw_zones(const char *only, bool quiet)
{
	static struct omng_fw_plan plan;
	struct ucf_big bf = { 0 }, bn = { 0 };
	struct arena af, an;
	ucf_pkg fw, net;
	int rn = co_uci_load_own("network", &net, &an, &bn);
	int rf = co_uci_load_own("firewall", &fw, &af, &bf);
	int r = omng_fw_plan(rf ? NULL : &fw, rn ? NULL : &net, only, &plan);
	ucf_big_free(&bf);
	ucf_big_free(&bn);
	if (r) {
		co_log("Firewall zones not edited: %s.", plan.why);
		return 1;
	}
	char key[128];
	for (u32 i = 0; i < plan.nfw; i++) {
		const struct omng_fw_op *o = &plan.fw[i];
		snprintf(key, sizeof key, "firewall.%s.%s", o->sec, o->opt);
		if (o->op == OMNG_FW_ADD_LIST) co_uci_add_list(key, o->val);
		else if (o->op == OMNG_FW_DEL_LIST) co_uci_del_list(key, o->val);
		else co_uci_delete(key);
	}
	if (plan.nfw && co_uci_commit("firewall") < 0) return 1;
	for (u32 i = 0; i < plan.nnet; i++) {
		snprintf(key, sizeof key, "network.%s.%s", plan.net[i].sec, plan.net[i].opt);
		co_uci_delete(key);
	}
	if (plan.nnet && co_uci_commit("network") < 0) return 1;
	if (plan.done[0]) co_log("Firewall zones: %s", plan.done);
	if (plan.why[0] && !quiet) co_log("Firewall zones: %s", plan.why);
	if (!quiet) dprintf(1, "%s\n", plan.done[0] ? plan.done : "the firewall zones already list the module's interfaces");
	return 0;
}

struct mh_job { char netdev[OMNG_MAC_IFACES_N][64]; struct co_mh_plan plan[OMNG_MAC_IFACES_N]; };

static int mh_edit(ucf_pkg *p, void *ctx)
{
	struct mh_job *j = ctx;
	int n = 0;
	for (u32 k = 0; k < OMNG_MAC_IFACES_N; k++) {
		co_mac_home_plan(p, OMNG_MAC_IFACES[k].iface, j->netdev[k], &j->plan[k]);
		int r = co_mac_home_apply(p, &j->plan[k]);
		if (r < 0)
			return r;
		n += r;
	}
	return n;
}

static int cmd_mac_home(void)
{
	static struct mh_job j;
	char line[512];
	bool changed = false;
	memset(&j, 0, sizeof j);
	if (co_uci_pkg_err("network"))
		return 0;                                      /* no /etc/config/network: no interface to give a MAC home */
	for (u32 k = 0; k < OMNG_MAC_IFACES_N; k++) {
		if (str_eq(OMNG_MAC_IFACES[k].iface, "lct"))
			co_lct_device(j.netdev[k], sizeof j.netdev[k], false);   /* netifd's device, else its rule */
		else
			omng_mac_iface_netdev(co_cfg_get, NULL, OMNG_MAC_IFACES[k].iface, j.netdev[k], sizeof j.netdev[k]);
	}
	int r = co_uci_commit_edit("network", mh_edit, &j, &changed);
	if (r < 0)
		return 1;                                      /* logged by co_uci_commit_edit: nothing was written */
	/* the boot loader's ethaddr as it is now (after a restore's env transaction too: unit_env runs the table after it) —
	 * the line says a reset to defaults starts from a removed address only when ethaddr holds exactly that one */
	char eth[CO_V] = "";
	bool have_eth = false;
	for (u32 k = 0; k < OMNG_MAC_IFACES_N && !have_eth; k++)
		if (changed && j.plan[k].iface_mac == CO_MH_IF_DROPPED && j.plan[k].dropped == CO_MH_DROP_DIFFERS)
			have_eth = co_env_get("ethaddr", eth, sizeof eth) == 0;
	for (u32 k = 0; k < OMNG_MAC_IFACES_N; k++)
		if ((changed || !j.plan[k].sec) &&
		    co_mac_home_note(&j.plan[k], OMNG_MAC_IFACES[k].label, have_eth ? eth : NULL, line, sizeof line))
			co_log("%s", line);
	explicit_bzero(eth, sizeof eth);
	explicit_bzero(&j, sizeof j);
	return 0;
}

/* `config_onu fw_reach [--json]`: where TCP 22 / 80 / 443 (ssh, LuCI, the agent API) are accepted from, per the
 * committed firewall configuration (common/omng_fwzone.h, its limits). Writes nothing. 0, 1 when /etc/config/network cannot
 * be read, 2 on a wrong command line. */
static int cmd_fw_reach(int argc, char **argv)
{
	bool json = argc == 3 && str_eq(argv[2], "--json");
	if (argc > 3 || (argc == 3 && !json)) {
		dprintf(2, "usage: config_onu fw_reach [--json]\n");
		return 2;
	}
	static struct omng_fw_reach r;
	static char out[8192];
	strbuf sb;
	sb_init(&sb, out, sizeof out);
	int e = omng_fw_reach_read(NULL, NULL, &r);
	if (e) {
		dprintf(2, "config_onu fw_reach: /etc/config/network cannot be read (error %d)\n", -e);
		return 1;
	}
	if (json) omng_fw_reach_json(&r, &sb); else omng_fw_reach_text(&r, &sb);
	dprintf(1, "%s\n", sb_str(&sb));
	return 0;
}

static void apply_mgmt_vlan(void)
{
	char v[CO_V], ty[CO_V], dev[CO_V];
	u32 vid = 0;
	if (co_uci_pkg_err("gpon")) {          /* unreadable gpon = "every option absent"; do not act on a read failure */
		if (!co_uci_unread_quiet("gpon")) co_log("Management VLAN not reconciled: /etc/config/gpon cannot be read.");
		return;
	}
	co_uci_get("gpon.onu.mgmt_vlan", v, sizeof v);
	bool want = v[0] && co_digits(v) && parse_u32_full(v, 10, &vid) == 0 && vid >= 1 && vid <= 4094;
	bool exists = co_uci_get("network.mgmt", ty, sizeof ty) == 0;

	if (v[0] && !want) {                   /* set but not a VID: do nothing, do not create a broken interface */
		co_log("Management VLAN not applied: \"%s\" is not a VLAN ID (1-4094); interface mgmt left unchanged.", v);
		return;
	}
	if (!want) {                           /* unset/empty: remove the projection (idempotent) */
		if (exists) {
			co_uci_delete("network.mgmt");
			if (co_uci_commit("network") == 0)
				co_log("Management VLAN cleared: removed interface mgmt (and its wan firewall membership).");
			else
				return;
		}
		co_fw_zones("mgmt", true);     /* the wan zone's stale `mgmt` entry (nothing to do when there is none) */
		return;
	}
	if (!exists) {                         /* MISSING -> (re)create: this is also the self-heal of a user deletion */
		co_uci_set("network.mgmt", "interface");
		co_uci_set("network.mgmt.device", MGMT_DEV);
		co_uci_set("network.mgmt.proto", "dhcp");
		if (co_uci_commit("network") < 0) return;
		co_log("Management VLAN %u: created interface mgmt (device %s, proto dhcp, firewall zone wan) so a DHCP "
		       "client runs on the host port.", vid, MGMT_DEV);
		co_fw_zones("mgmt", true);
		return;
	}
	/* EXISTS: reconcile the two invariants we own (the @host binding and the wan zone's entry); keep the user's proto */
	co_uci_get("network.mgmt.device", dev, sizeof dev);
	if (!str_eq(dev, MGMT_DEV)) {
		co_uci_set("network.mgmt.device", MGMT_DEV);
		if (co_uci_commit("network") == 0)
			co_log("Management VLAN %u: repaired interface mgmt (device " MGMT_DEV "); its addressing (proto) was left "
			       "as configured.", vid);
	}
	co_fw_zones("mgmt", true);
}

/* ========================================================================== update / switch / asc / mod */
static struct co_goi g_goi_cur, g_goi_new;
static u8 g_goi_arena[64 * 1024] __attribute__((aligned(8)));
static char g_goival[16384];

static int goi_backup(const char *cur)
{
	mkdir("/etc/optic", 0755);
	size_t n = strlen(cur);
	int r = io_replace_file(GOI_BACKUP_PREV, cur, n, 0600);
	if (r) return r;
	if (access(GOI_BACKUP_ORIG, F_OK) && errno == ENOENT) {   /* the first value this tool ever replaced: kept forever */
		r = io_replace_file(GOI_BACKUP_ORIG, cur, n, 0600);
		if (r) return r;
	}
	return 0;
}

static void cmd_update_goi(void)
{
	char whyb[256], allow_text[2048], allow_buf[2048];
	const char *allow[CO_GOI_MAX_MEMBERS];
	strbuf why;
	struct arena a;
	sb_init(&why, whyb, sizeof whyb);
	arena_init(&a, g_goi_arena, sizeof g_goi_arena);
	if (co_uci_get("gpon.goi.goivalue", g_goival, sizeof g_goival) == 2) {
		sb_puts(&why, "gpon.goi.goivalue is longer than 16383 characters");
		goto refuse;
	}
	co_dbg_exec("/usr/sbin/fw_printenv goi_config 2>/dev/null");
	const char *goicur = co_env_peek("goi_config");
	if (!goicur && !co_env_readable()) co_dbg_fail(1, "/usr/sbin/fw_printenv goi_config 2>/dev/null");
	bool have_cur = goicur && goicur[0];
	long an = io_read_file("/etc/goiupgrade.conf", allow_text, sizeof allow_text);
	u32 nallow = co_goi_allowlist(an >= 0 ? allow_text : NULL, an >= 0 ? (size_t)an : 0, allow_buf, sizeof allow_buf,
				      allow, CO_GOI_MAX_MEMBERS);

	/* the new value is parsed completely and must keep every key of the current one */
	if (co_goi_parse(&g_goi_new, g_goival, allow, nallow, &a, &why)) goto refuse;
	if (have_cur) {
		char w2b[256];
		strbuf w2;
		sb_init(&w2, w2b, sizeof w2b);
		if (co_goi_parse(&g_goi_cur, goicur, NULL, 0, &a, &w2))
			co_log("goi_config: the current value does not parse (%s); it has no keys to keep.", w2b);
		else if (co_goi_compare(&g_goi_cur, &g_goi_new, &a, &why))
			goto refuse;
	}
	if (have_cur && str_eq(goicur, g_goival)) {
		/* stock could never see "unchanged" (it read at most 1023 bytes of fw_printenv) and rewrote it */
		co_log("goi_config unchanged: the U-Boot environment is not rewritten.");
		co_dbg_exec("rm -f " GOI_STAMP);
		unlink(GOI_STAMP);
	} else {
		if (have_cur) {
			int r = goi_backup(goicur);
			if (r) {
				co_log("goi_config not updated: the current value could not be backed up whole (error %d).", r);
				return;
			}
			co_log("goi_config: the previous value is saved in " GOI_BACKUP_PREV ".");
		}
		const char *n[1] = { "goi_config" }, *v[1] = { g_goival };
		omng_env_failed_forget();                       /* the owner's import: tried whatever failed earlier (omng_env.h 8.) */
		if (co_env_set(n, v, 1)) {
			co_log("goi_config not updated: the U-Boot environment write failed.");
			return;                                 /* overwrite/goivalue stay: retried at the next stop */
		}
		/* stock order was `rm -f` then fw_setenv; the stamp goes only after a write that read back identical
		 * (co_env_set returns 0 only then), so the next boot extracts the NEW value. uenv_setvars' contract
		 *: rc 0 = U-Boot and fw_env both select the new value, ANY error = both still select the old one —
		 * so the stamp (kept above) and the env agree after every failure. If rc 0 were followed by a read-back
		 * mismatch (a broken contract), overwrite/goivalue stay and the next stop takes the "unchanged" path,
		 * which removes the stamp then. */
		co_dbg_exec("rm -f " GOI_STAMP);
		unlink(GOI_STAMP);
		co_log("goi_config written to the U-Boot environment (%u characters, read back identical).",
		       (u32)strlen(g_goival));
	}
	co_uci_delete("gpon.goi.overwrite");
	co_uci_delete("gpon.goi.goivalue");
	co_uci_commit("gpon");
	return;
refuse:
	co_log("error goi config value or config value no change,will not update!");
	co_log("goi_config not updated: %s.", whyb);
}

static bool goi_import_pending(void)
{
	char ow[CO_V];
	co_uci_get("gpon.goi.overwrite", ow, sizeof ow);
	if (!gk_flag("gpon.goi.overwrite", ow)) return false;
	int r = co_uci_get("gpon.goi.goivalue", g_goival, sizeof g_goival);
	return r == 2 || g_goival[0];                 /* too long: cmd_update_goi refuses it, saying why */
}

/* the flash jobs' locks — `omng flash_map` (copy, layout change: src/flash_map/fm.h FM_LOCK_PATH) and `omng
 * flash_test` (ft.h FT_LOCK_PATH). A switch while one runs could commit a copy its job has not verified yet (the slot checker passes
 * once the firmware is written, before the settings and the verify), or a slot a test is erasing. Both taken for the switch's env
 * write (a job starting meanwhile finds them held and refuses as busy); -1 = one is held. */
static const char *const SWITCH_LOCKS[2] = { "/var/lock/omng_flash_map.lock", "/var/lock/omng_flash_test.lock" };
static int switch_locks_take(int fds[2])
{
	mkdir("/var/lock", 0755);
	for (int i = 0; i < 2; i++) {
		fds[i] = open(SWITCH_LOCKS[i], O_RDONLY | O_CREAT | O_CLOEXEC, 0644);
		if (fds[i] < 0 || flock(fds[i], LOCK_EX | LOCK_NB) < 0) return -1;
	}
	return 0;
}

static int cmd_switch_image(void)
{
	char mtd[4096];
	co_dbg_exec("cat /proc/mtd | grep image | cut -c 31");
	long n = io_read_file("/proc/mtd", mtd, sizeof mtd);
	char c = n > 0 ? co_mtd_slot_char(mtd, (size_t)n) : 0;
	if (!c) {
		/* the single-slot layout (`omng flash_map layout --single`): one partition, both slot definitions name it */
		if (n > 0) co_log("switch: this module has one flash slot (the single-slot layout); nothing changed.");
		return 0;
	}
	if (c != '0' && c != '1') {                     /* committed_image is 0 or 1 on this U-Boot */
		co_log("switch: /proc/mtd names no image0/image1 slot; nothing changed.");
		return 0;
	}
	int fds[2] = { -1, -1 };
	if (switch_locks_take(fds)) {
		co_log("switch: a flash job (a copy, a layout change or a flash test) is running; nothing changed.");
		dprintf(2, "config_onu switch: a flash job is running; nothing changed\n");
		for (int i = 0; i < 2; i++) if (fds[i] >= 0) close(fds[i]);
		return 1;
	}
	if (omng_flash_bad_names(co_env_peek(OMNG_FLASH_BAD_VAR), c - '0')) {
		co_log("switch: image%c was retired after a flash failure (flash_bad); nothing changed.", c);
		close(fds[0]), close(fds[1]);
		return 0;
	}
	char ci[2] = { c, 0 }, valid[20];
	snprintf(valid, sizeof valid, "image%c_is_valid", c);
	const char *names[3] = { "committed_image", valid, "next_active" }, *vals[3] = { ci, "1", ci };
	co_env_set(names, vals, co_board()->env_next_active ? 3 : 2);      /* one write for the batch */
	close(fds[0]), close(fds[1]);
	return 0;
}

static void cmd_switch_asc(void)
{
	char ae[CO_V], asc[CO_V];
	const struct omng_board_row *b = co_board();
	co_env_get("asc0", ae, sizeof ae);
	co_uci_get("gpon.onu.asc", asc, sizeof asc);
	bool on = omng_board_console_on(b, ae), want = gk_flag("gpon.onu.asc", asc);
	if (!on && want) {
		co_log("Enabling TTL console, reboot required ...");
		set_env1("asc0", "0");
	}
	if (on && !want) {
		co_log("Disabling TTL console, reboot required ...");
		set_env1("asc0", b->asc0_off);
	}
}

static void cmd_init_asc(void)
{
	char ae[CO_V], asc[CO_V];
	co_env_get("asc0", ae, sizeof ae);
	co_uci_get("gpon.onu.asc", asc, sizeof asc);
	bool on = omng_board_console_on(co_board(), ae), set = gk_flag("gpon.onu.asc", asc);
	if (on && !set) {
		co_log("TTL console enabled, syncing system config ...");
		co_uci_set("gpon.onu.asc", "1");
		co_uci_commit("gpon.onu.asc");
	}
	if (!on && set) {
		co_log("TTL console disabled, syncing system config ...");
		co_uci_delete("gpon.onu.asc");
		co_uci_commit("gpon.onu.asc");
	}
}

/* ========================================================================== rx_los / rx loss / reboot */

static void cmd_reboot_cause(void)
{
	char rc[CO_V];
	if (access("/tmp/rebootcause", 0) == 0) return;
	co_env_get("rebootcause", rc, sizeof rc);
	co_write_file("/tmp/rebootcause", rc);
	set_env1("rebootcause", "0");                   /* written only if it is not already 0 */
}

static void cmd_reboot_num(void)
{
	char t[CO_V], o[CO_V];
	if (co_env_get("reboottry", t, sizeof t) != 0 || !t[0]) strlcpy(t, "0", sizeof t);
	if (co_env_get("omcidreboot", o, sizeof o) != 0 || !o[0]) strlcpy(o, "0", sizeof o);
	co_write_file("/tmp/reboottrynum", t);
	co_write_file("/tmp/omcidrebootnum", o);
}

static void cmd_reboot_delay(void)
{
	char direct[CO_V], wait[CO_V];
	co_uci_get("gpon.onu.rebootdirect", direct, sizeof direct);
	co_uci_get("gpon.onu.rebootwait", wait, sizeof wait);
	if (gk_flag("gpon.onu.rebootdirect", direct) && wait[0]) {
		co_log("Reboot enabled, waiting ...");
		co_dbg_exec("reboot -d %s &", wait);
		if (!co_digits(wait)) {                     /* stock pasted it into a shell line */
			co_log("Reboot not scheduled: rebootwait is not a number.");
			return;
		}
		u32 n;
		if (parse_u32_full(wait, 10, &n) != 0) {
			co_log("Reboot not scheduled: rebootwait is out of range.");
			return;
		}
		int r = omng_reboot_start("config_onu", "Reboot Once (gpon.onu.rebootdirect)", n, 1000);
		if (r < 0) co_log("Reboot not scheduled: the reboot process could not be started.");
	}
}

#define INTENT_FILE "/var/run/omci-ng/config_onu.intent"
static const char *const INTENT_CRED[4] = { "gpon.onu.nSerial", "gpon.onu.omci_loid", "gpon.onu.omci_lpwd",
					    "gpon.onu.ploam_password" };
static const char *const INTENT_ACT[2] = { "gpon.onu.rebootdirect", "gpon.onu.rebootwait" };
static const char *const INTENT_ANCH[3] = { "gpon.onu.ont_version", "gpon.onu.omcid_version", "gpon.onu.asc" };
/* the host's CONFIGURED MAC (omng_mac_home.h omng_mac_pick: the home's, else the interface's where no device section names
 * host), recorded under the home's key — act_val of the key the resolver reads (intent_val) */
#define INTENT_HOST_MAC "network.host_dev.macaddr"
static const char *const INTENT_NET[1] = { INTENT_HOST_MAC };
static char g_intent[1024];
static bool g_intent_ok;

static void intent_load(void)
{
	long n = io_read_file(INTENT_FILE, g_intent, sizeof g_intent - 1);
	g_intent_ok = n > 0;
	g_intent[g_intent_ok ? n : 0] = 0;
}

/* the recorded value of key ("set" / "unset" / "v:<crc>:<len>"), or "" when the record lacks it */
static void intent_get(const char *key, char *out, size_t cap)
{
	out[0] = 0;
	if (!g_intent_ok) return;
	size_t kl = strlen(key);
	for (const char *l = g_intent; *l;) {
		const char *e = strchr(l, '\n');
		size_t ll = e ? (size_t)(e - l) : strlen(l);
		if (ll > kl && !strncmp(l, key, kl) && l[kl] == '=') {
			strlcpy(out, l + kl + 1, MIN(cap, ll - kl));
			return;
		}
		l += ll + (e ? 1 : 0);
	}
}

static bool cred_is_set(const char *key)
{
	char v[CO_V], f[64];
	bool set;
	if (str_eq(key, "gpon.onu.ploam_password")) {
		u8 b[CO_PLOAM_LEN];
		co_uci_get_raw(key, v, sizeof v);
		co_uci_get("gpon.onu.ploam_password_fmt", f, sizeof f);
		set = co_ploam_bytes(f, v, b) != CO_PW_EMPTY;     /* an invalid value is "set": never cleared because of a typo */
		explicit_bzero(b, sizeof b);
	} else {
		co_uci_get(key, v, sizeof v);
		set = v[0] != 0;
	}
	explicit_bzero(v, sizeof v);
	return set;
}

/* the credential `key` was configured at the last init / reload and is not any more: the user removed it */
static bool cred_removed(const char *key)
{
	char r[16];
	intent_get(key, r, sizeof r);
	return str_eq(r, "set") && !cred_is_set(key);
}

static void act_val(const char *key, char *out, size_t cap)
{
	char v[CO_V];
	co_uci_get_raw(key, v, sizeof v);
	snprintf(out, cap, "v:%08x:%u", crc32_ieee(0, v, strlen(v)), (u32)strlen(v));
}

/* the record's value of key: act_val, except the host MAC, whose key is the one THE resolver reads */
static void intent_val(const char *key, char *out, size_t cap)
{
	if (str_eq(key, INTENT_HOST_MAC)) {
		struct omng_mac_pick r;
		char dev[64];
		co_mac_pick("host", 0, NULL, dev, sizeof dev, &r, false);
		act_val(r.path[0] ? r.path : INTENT_HOST_MAC, out, cap);
		return;
	}
	act_val(key, out, cap);
}

/* has the Reboot Once pair changed since this boot last acted on it? (no record = compared with "absent") */
static bool act_changed(void)
{
	for (u32 i = 0; i < 2; i++) {
		char now[48], was[48];
		act_val(INTENT_ACT[i], now, sizeof now);
		intent_get(INTENT_ACT[i], was, sizeof was);
		if (!was[0]) snprintf(was, sizeof was, "v:%08x:0", crc32_ieee(0, "", 0));
		if (!str_eq(now, was)) return true;
	}
	return false;
}

/* the record of the configuration as this run leaves it (only when /etc/config/gpon could be read) */
static void intent_save(void)
{
	char out[1024], v[48];
	strbuf sb;
	if (co_uci_pkg_err("gpon")) return;
	sb_init(&sb, out, sizeof out);
	for (u32 i = 0; i < 4; i++) sb_printf(&sb, "%s=%s\n", INTENT_CRED[i], cred_is_set(INTENT_CRED[i]) ? "set" : "unset");
	for (u32 i = 0; i < 2; i++) {
		act_val(INTENT_ACT[i], v, sizeof v);
		sb_printf(&sb, "%s=%s\n", INTENT_ACT[i], v);
	}
	for (u32 i = 0; i < ARRAY_LEN(INTENT_ANCH); i++) {
		act_val(INTENT_ANCH[i], v, sizeof v);
		sb_printf(&sb, "%s=%s\n", INTENT_ANCH[i], v);
	}
	for (u32 i = 0; i < ARRAY_LEN(INTENT_NET); i++) {
		intent_val(INTENT_NET[i], v, sizeof v);
		sb_printf(&sb, "%s=%s\n", INTENT_NET[i], v);
	}
	mkdir("/var/run", 0755);
	mkdir("/var/run/omci-ng", 0755);
	if (io_replace_file(INTENT_FILE, out, sb.len, 0600))
		co_log("The Save & Apply record " INTENT_FILE " could not be written: a removed credential is not cleared until it "
		       "is.");
}

/* the factory serial `sfp_i2c -g` prints (the stored A2's, else the A0 vendor serial — which a
 * unit may hold in the 16-hex-digit notation) in THE env form: co_sn_config's "VVVVXXXXXXXX" (4 characters + 8 upper-case hex
 * digits) — what anchors_persist writes for a configured serial, what the next init rewrote it to, and what the factory envs hold
 * (DATA: a factory environment's nSerial is 12 characters). One spelling of one serial; a printed serial the boot could not
 * register is no anchor (out ""). */
static void factory_serial(char out[CO_SN_TEXT_LEN])
{
	static char gout[256], fac[64];
	out[0] = 0;
	fac[0] = 0;
	if (co_sfp_i2c_get(gout, sizeof gout) == 0) {
		cb_strip_nl(gout);
		cb_cut_f2(gout, fac, sizeof fac);
	}
	if (fac[0] && co_sn_config(fac, out) != CO_ID_SET) out[0] = 0;
	explicit_bzero(gout, sizeof gout);
	explicit_bzero(fac, sizeof fac);
}

static void anchor_add(const char **n, const char **v, u32 *k, const char *name, const char *val)
{
	char cur[CO_V];
	bool have = co_env_get(name, cur, sizeof cur) == 0;
	bool same = val[0] ? have && str_eq(cur, val) : !have;
	explicit_bzero(cur, sizeof cur);
	if (same) return;
	n[*k] = name;
	v[*k] = val;
	(*k)++;
}

static void anchors_persist(bool may_clear)
{
	static char cfg[CO_V], raw[CO_V], fmt[64], fac[64], lo[2][OMNG_LOID_MAX + 1];
	static char sn[CO_SN_TEXT_LEN], pw[CO_PW_WORDS_LEN];
	u8 b[CO_PLOAM_LEN];
	const char *n[4], *v[4];
	u32 k = 0;
	bool pw_clear = false;
	if (!co_env_readable()) return;                 /* nothing to compare with: nothing written (co_env_set would refuse) */
	/* the serial */
	co_uci_get("gpon.onu.nSerial", cfg, sizeof cfg);
	int r = co_sn_config(cfg, sn);
	fac[0] = 0;
	if (r == CO_ID_SET) {
		anchor_add(n, v, &k, "nSerial", sn);
	} else if (r == CO_ID_BLANK && may_clear && cred_removed("gpon.onu.nSerial") && clear_allowed("GPON SN anchor")) {
		factory_serial(fac);                       /* THE env form */
		if (fac[0]) anchor_add(n, v, &k, "nSerial", fac);
	}
	/* the PLOAM password */
	co_uci_get_raw("gpon.onu.ploam_password", raw, sizeof raw);
	co_uci_get("gpon.onu.ploam_password_fmt", fmt, sizeof fmt);
	r = co_pw_config(fmt, raw, pw, sizeof pw, b);
	explicit_bzero(b, sizeof b);
	if (r == CO_ID_SET) {
		anchor_add(n, v, &k, "nPassword", pw);
	} else if (r == CO_ID_BLANK && may_clear && cred_removed("gpon.onu.ploam_password") && clear_allowed("PLOAM password anchor")) {
		anchor_add(n, v, &k, "nPassword", "");        /* deleted — "no PLOAM password" has ONE form (co_sys.h) */
		pw_clear = true;
	}
	/* the LOID pair: omcid's own reading of the options (omng_loid.h) */
	for (int i = 0; i < 2; i++) {
		u8 src = OMNG_LOID_ENV;
		if (co_uci_get(OMNG_LOID_KEY(i), raw, sizeof raw) == 0) src = omng_loid_config(raw, OMNG_LOID_LEN(i), lo[i]);
		if (src == OMNG_LOID_CONFIG)
			anchor_add(n, v, &k, OMNG_LOID_ENVNAME(i), lo[i]);
		else if (src == OMNG_LOID_ENV && may_clear && cred_removed(OMNG_LOID_KEY(i)) &&
			 clear_allowed(i ? "LOID Password anchor" : "LOID anchor"))
			anchor_add(n, v, &k, OMNG_LOID_ENVNAME(i), "");
	}
	if (k) {
		char names[64];
		strbuf sb;
		sb_init(&sb, names, sizeof names);
		for (u32 i = 0; i < k; i++) sb_printf(&sb, "%s%s", i ? ", " : "", n[i]);
		if ((pw_clear ? co_env_set_pw_clear(n, v, k, 0, NULL) : co_env_set(n, v, k)) == 0)
			co_log("U-Boot environment: %s updated from /etc/config/gpon.", names);
	}
	explicit_bzero(cfg, sizeof cfg);
	explicit_bzero(raw, sizeof raw);
	explicit_bzero(fac, sizeof fac);
	explicit_bzero(lo, sizeof lo);
	explicit_bzero(sn, sizeof sn);
	explicit_bzero(pw, sizeof pw);
}

struct idfield {
	const char *key, *name;
	u32 len, off;
	int idx;
	const u8 *dflt;
};
static const u8 OMCID_VENDOR_DEFAULT[OMNG_ID_VENDOR_LEN] = { 'S', 'P', 'G', 'A' };
static const u8 OMCID_EQUIP_DEFAULT[OMNG_ID_EQUIP_LEN] = { 'S', 'P', 'G', 'M', 'A', 'C' };
static const struct idfield IDF[2] = {
	{ "gpon.onu.vendor_id", "Vendor ID", OMNG_ID_VENDOR_LEN, 532u, 7, OMCID_VENDOR_DEFAULT },
	{ "gpon.onu.equipment_id", "Equipment ID", OMNG_ID_EQUIP_LEN, 512u, 6, OMCID_EQUIP_DEFAULT },
};

/* what omcid presents for a field holding b */
static void id_effective(const struct idfield *f, const u8 *b, u8 *out)
{
	memcpy(out, b[0] ? b : f->dflt, f->len);
}

/* The field in the STORED A2 image (env sfp_a2_info), decoded exactly as `sfp_i2c -d yes` loads it at boot (into a
 * buffer pre-filled 0xff, 0, 0, …; a missing or undecodable image loads the 384 default bytes, so A2[512..535]
 * stay the zeros the driver starts with). 1 = from the image, 0 = the zero default, -1 = the env could not be read. */
static int id_stored(const struct idfield *f, u8 *out)
{
	static u8 img[SFP_IMG];
	if (!co_env_readable()) return -1;
	const char *v = co_env_peek("sfp_a2_info");
	memset(img, 0, sizeof img);
	img[0] = 0xff;
	bool ok = v && sfp_decode(v, img, NULL) == 0;
	if (ok) memcpy(out, img + f->off, f->len);
	else memset(out, 0, f->len);
	return ok ? 1 : 0;
}

/* The configured value decoded into the field (omng_ident.h). 0 = ok; -1 = cannot be written as configured (logged
 * unless quiet): a non-zero byte past the field (trailing \0 padding past it is fine), or a non-zero byte after a 0x00
 * inside it (sfp_i2c -s takes a C string). */
static int id_desired(const struct idfield *f, u8 *out, char *text, size_t cap, bool quiet)
{
	co_uci_get(f->key, text, cap);
	u32 n = omng_ident_decode(text, out, f->len);
	if (!omng_ident_fits(text, f->len)) {
		if (!quiet) co_log("%s not applied: it is %u bytes long, the field holds %u.", f->name, n, f->len);
		return -1;
	}
	if (!omng_ident_tail_zero(out, f->len)) {
		if (!quiet)
			co_log("%s not applied: a byte other than \\0 follows a \\0; only trailing \\0 padding can be written.",
			       f->name);
		return -1;
	}
	return 0;
}

static int id_field_plan(const struct idfield *f, u8 *want, char *text, size_t cap, bool quiet)
{
	u8 cur[OMNG_ID_EQUIP_LEN], ew[OMNG_ID_EQUIP_LEN], ec[OMNG_ID_EQUIP_LEN];
	if (id_desired(f, want, text, cap, quiet)) return -1;
	int s = id_stored(f, cur);
	if (s < 0) {
		if (!quiet) co_log("%s not applied: the U-Boot environment (the stored EEPROM image) cannot be read.", f->name);
		return -1;
	}
	id_effective(f, want, ew);
	id_effective(f, cur, ec);
	if (!memcmp(ew, ec, f->len)) return 0;
	return 1;
}

/* 1 = written (sfp_i2c -s ran), 0 = omcid already presents the configured value, -1 = not applied (logged) */
static int id_apply_field(const struct idfield *f)
{
	char text[CO_V], arg[OMNG_ID_EQUIP_LEN + 1];
	u8 want[OMNG_ID_EQUIP_LEN];
	int p = id_field_plan(f, want, text, sizeof text, false);
	if (p <= 0) return p;
	memcpy(arg, want, f->len);
	arg[f->len] = 0;                                /* the bytes up to the first 0x00; sfp_i2c pads the field with 0x00 */
	co_log("Setting %s: %s.", f->name, arg[0] ? text : "(empty: omcid's default)");
	return co_sfp_i2c_set(f->idx, arg) == 0 ? 1 : -1;
}

/* config_onu writes the EEPROM identity ONLY from a /etc/config/gpon it could read, and only after
 * every change it made to that file was saved. g_id_hold = an identity step (id_anchor) could not save; g_rc = the
 * exit code of `init` / `reload` (1 = the identity was refused; everything else in the verb still ran). */
static bool g_id_hold;
static int g_rc;

static bool id_gpon_readable(void)
{
	int e = co_uci_pkg_err("gpon");
	if (!e) return true;
	static bool said;
	if (!said && !co_uci_unread_quiet("gpon"))   /* the bring-up said it */
		co_log("Identity not applied: /etc/config/gpon cannot be read (error %d); the EEPROM identity is left as it is.", -e);
	said = true;
	return false;
}


/* The pid of a running omcid other than `not` (0: any): a process whose /proc/<pid>/exe is OMCID_BIN, /usr/sbin/omcid (or
 * that binary replaced under it: "… (deleted)", e.g. after `config_onu mod`). 0 = none. */

static int omcid_pid_other(int not)
{
	static u8 buf[2048] __attribute__((aligned(8)));
	int fd = open("/proc", O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
	int found = 0;
	if (fd < 0) return 0;
	for (;;) {
		long n = posix_getdents(fd, buf, sizeof buf, 0);
		if (n < 0) n = -errno;
		if (n <= 0) break;
		for (long o = 0; o + 19 < n;) {
			u16 reclen;                             /* struct linux_dirent64: ino 8, off 8, reclen 2, type 1, name */
			memcpy(&reclen, buf + o + 16, sizeof reclen);
			const char *name = (const char *)buf + o + 19;
			if (reclen == 0) break;
			if (name[0] >= '1' && name[0] <= '9' && co_digits(name) && strlen(name) <= 9 && co_atoi(name) != not) {
				char p[48], exe[64];
				snprintf(p, sizeof p, "/proc/%s/exe", name);
				long l = readlink(p, exe, sizeof exe - 1);
				if (l > 0) {
					exe[l] = 0;
					if (str_eq(exe, OMCID_BIN) || str_eq(exe, OMCID_BIN " (deleted)")) found = co_atoi(name);
				}
			}
			o += reclen;
		}
		if (found) break;
	}
	close(fd);
	return found;
}


/* init / reload: apply the two EEPROM fields. Returns true when the identity omcid will present changed (a field
 * written). */
static bool id_apply(void)
{
	if (g_id_hold) {                                /* id_anchor could not save what it read; nothing is applied */
		g_rc = 1;
		return false;
	}
	if (!id_gpon_readable()) { g_rc = 1; return false; }
	bool changed = false;
	for (u32 i = 0; i < 2; i++)
		if (id_apply_field(&IDF[i]) > 0) changed = true;
	return changed;
}

#define ANCHOR_ONT_ENV "nOntVersion"
#define ANCHOR_OMCID_ENV "nOmcidVersion"
static void id_anchor(void)
{
	char cfg[CO_V], envv[CO_V];
	bool dirty = false;
	/* every "absent" below must be a real absence — an unreadable file reads as all-absent, and the commit
	 * (which re-reads the file itself) would then overwrite what the user configured with the flash identity */
	if (!id_gpon_readable()) { g_id_hold = true; return; }

	if (co_uci_get("gpon.onu.nSerial", cfg, sizeof cfg) != 0) {
		char t[CO_SN_TEXT_LEN];
		if (co_env_get("nSerial", envv, sizeof envv) == 0 && co_sn_config(envv, t) == CO_ID_SET) {
			co_log("Identity anchor: GPON serial '%s' from the U-Boot environment.", envv);
			co_uci_set("gpon.onu.nSerial", envv);
			dirty = true;
		}
	}

	for (u32 i = 0; i < 2; i++) {
		const struct idfield *f = &IDF[i];
		u8 cur[OMNG_ID_EQUIP_LEN];
		char text[4 * OMNG_ID_EQUIP_LEN + 1];
		if (co_uci_get(f->key, cfg, sizeof cfg) == 0) continue;  /* the config names it (any value, incl. ''): leave it */
		if (id_stored(f, cur) <= 0 || !cur[0]) continue;  /* env unreadable, default image, or an empty field: omcid's own */
		omng_ident_render(cur, f->len, text);
		co_log("Identity anchor: %s '%s' from the stored EEPROM image.", f->key + 9, text);
		co_uci_set(f->key, text);
		dirty = true;
	}

	static const struct { const char *key, *env; } VER[2] = {
		{ "gpon.onu.ont_version", ANCHOR_ONT_ENV }, { "gpon.onu.omcid_version", ANCHOR_OMCID_ENV },
	};
	for (u32 i = 0; i < 2; i++) {
		if (co_uci_get(VER[i].key, cfg, sizeof cfg) == 0) continue;
		if (co_env_get(VER[i].env, envv, sizeof envv) == 0 && envv[0]) {
			co_log("Identity anchor: %s '%s' from the U-Boot environment.", VER[i].key + 9, envv);
			co_uci_set(VER[i].key, envv);
			dirty = true;
		}
	}
	/* not saved = the config still lacks what was read, and id_apply would write the EEPROM from that gap */
	if (dirty && co_uci_commit("gpon.onu") < 0) {
		co_log("Identity anchor not saved: /etc/config/gpon could not be written; the EEPROM identity is left as it is.");
		g_id_hold = true;
	}
}

static void id_sync_ver_env(bool ont_ch, bool omcid_ch)
{
	char ov[CO_V], mv[CO_V];
	const char *n[2], *v[2];
	u32 k = 0;
	if (ont_ch) {
		co_uci_get("gpon.onu.ont_version", ov, sizeof ov);
		if (!ov[0] && !clear_allowed("ONT version anchor")) ont_ch = false;
	}
	if (ont_ch) {
		co_log("Anchoring ONT version in the U-Boot environment: %s.", ov[0] ? ov : "(cleared)");
		n[k] = ANCHOR_ONT_ENV, v[k++] = ov;
	}
	if (omcid_ch) {
		co_uci_get("gpon.onu.omcid_version", mv, sizeof mv);
		if (!mv[0] && !clear_allowed("OMCI version anchor")) omcid_ch = false;
	}
	if (omcid_ch) {
		co_log("Anchoring OMCI version in the U-Boot environment: %s.", mv[0] ? mv : "(cleared)");
		n[k] = ANCHOR_OMCID_ENV, v[k++] = mv;
	}
	if (k) co_env_set(n, v, k);
}

#define OMNG_RUN_DIR "/var/run/omci-ng"
#define OMCID_EXIT_WAIT_MS 15000                         /* procd: SIGTERM, SIGKILL 5 s later; then a margin */
#define OMCID_INIT "/etc/init.d/omcid.sh"
#define UBUS_TIMEOUT_S "60"               /* omcid's re-registration takes seconds; its loop answers when it is done */

/* `ubus -t 60 call omcid <method> <json>`: the reply (JSON text, cut) in out; ubus's exit code (0 = answered) */
static int omcid_call(const char *method, const char *json, char *out, size_t cap)
{
	const char *argv[] = { CO_UBUS_BIN, "-t", UBUS_TIMEOUT_S, "call", "omcid", method, json, NULL };
	return co_run_capture(argv, out, cap, 75000);
}

static int omcid_process_restart(const char *why, bool capture)
{
	int pid0 = omcid_pid_other(0);
	if (pid0 <= 0) {
		co_log("%s; omcid is not running, so it uses the saved settings when it next starts.", why);
		return 1;
	}
	if (capture) {
		mkdir(OMNG_RUN_DIR, 0755);
		int c = co_omcid_stall_capture("", pid0, why, OMNG_RUN_DIR, OMNG_RUN_DIR "/omci.log");   /* omcid's log */
		if (c == 0) co_log("%s: what omcid (pid %d) was doing is saved in " OMNG_RUN_DIR "/" CO_STALL_TXT " (and its OMCI "
				   "recording in " CO_STALL_TRACE ").", why, pid0);
		else co_log("%s: saving what omcid (pid %d) was doing FAILED (%d).", why, pid0, c);
	}
	const char *argv[] = { OMCID_INIT, "restart", NULL };
	co_dbg_exec(OMCID_INIT " restart");
	int rc = co_run(argv, 90000);
	co_dbg_fail(rc, OMCID_INIT " restart");
	int pid1 = 0;
	for (int i = 0; i < OMCID_EXIT_WAIT_MS / 250 && pid1 <= 0; i++) {
		pid1 = omcid_pid_other(pid0);
		if (pid1 <= 0) mono_sleep_ms(250);
	}
	if (pid1 <= 0) {
		co_log("%s: omcid restart FAILED (" OMCID_INIT " restart exit %d; no new omcid process within %d s).", why, rc,
		       OMCID_EXIT_WAIT_MS / 1000);
		return 2;
	}
	co_log("%s: omcid restarted (pid %d -> %d); the new omcid switches the PON line off and on before it builds its MIB, "
	       "so the ONU re-registers with the OLT, which sets it up again.", why, pid0, pid1);
	return 0;
}

static bool label_ok(const char *by)
{
	bool ok = by && by[0] && strlen(by) <= 32;
	for (const char *s = by; ok && *s; s++)
		ok = (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '.' || *s == '_' ||
		     *s == '-';
	return ok;
}

/* `omcid_restart_process [by]`: the monitor's process restart; its two stall labels capture first */
static int cmd_omcid_restart_process(const char *by)
{
	char why[96];
	bool ok = label_ok(by);
	snprintf(why, sizeof why, "Restart requested (%s)", ok ? by : "config_onu omcid_restart_process");
	bool stall = ok && (str_eq(by, "monitor-fifo_overflow") || str_eq(by, "monitor-omcid_stuck"));
	return omcid_process_restart(why, stall);
}

/* `omcid_capture [by]`: save what the running omcid is doing (co_stall.h), nothing else; `by` names the header
 * (the monitor passes its stall label before its process restart). Prints the file's path. rc 0 saved, 1 omcid not running,
 * 2 the file could not be written. */
static int cmd_omcid_capture(const char *by)
{
	char why[96];
	int pid = omcid_pid_other(0);
	if (pid <= 0) {
		io_write_str(2, "config_onu: omcid is not running\n");
		return 1;
	}
	if (label_ok(by)) snprintf(why, sizeof why, "Restart requested (%s)", by);
	else strlcpy(why, "config_onu omcid_capture", sizeof why);
	mkdir(OMNG_RUN_DIR, 0755);
	int c = co_omcid_stall_capture("", pid, why, OMNG_RUN_DIR, OMNG_RUN_DIR "/omci.log");   /* omcid's log */
	if (c) {
		dprintf(2, "config_onu: cannot write " OMNG_RUN_DIR "/" CO_STALL_TXT " (%d)\n", c);
		return 2;
	}
	io_write_str(1, OMNG_RUN_DIR "/" CO_STALL_TXT "\n");
	return 0;
}

static int cmd_apply_rules(void)
{
	char out[4096];
	strbuf sb;
	sb_init(&sb, out, sizeof out);
	sb_puts(&sb, "omng-apply 1\n");
	for (u32 i = 0; i < GPON_KEYS_N; i++)
		if (GPON_KEYS[i].flags & GK_DECL)
			sb_printf(&sb, "%s %s %s\n", GPON_KEYS[i].key, GPON_KEYS[i].trigger, GPON_KEYS[i].effect);
	sb_puts(&sb, "cap reregister\n");
	if (!sb_ok(&sb))
		return 1;   /* never a declaration cut short (a page would read the missing rows as undeclared) */
	return io_write_all(1, out, sb.len) == (long)sb.len ? 0 : 1;
}

static void library_names_load(void)
{
	static bool done;
	static char out[GK_LIBRARY_NAMES_MAX + 1];
	const char *argv[] = { OMCID_BIN, "--library-names", NULL };
	size_t n;
	if (done)
		return;
	done = true;
	if (co_run_capture(argv, out, sizeof out, 10000) != 0 || (n = strlen(out)) >= sizeof out - 1)
		return;
	while (n && out[n - 1] == '\n')
		out[--n] = 0;
	(void)gk_library_names_set(out);
}

static int cmd_keys(void)
{
	static char out[384 * 1024];
	size_t n;
	library_names_load();
	if (!gk_keys_tsv(out, sizeof out, &n))
		return 1;
	return io_write_all(1, out, n) == (long)n ? 0 : 1;
}

/* `key_facts KEY…` — each named option's facts as one JSON object {KEY: facts, …}: gpon_keys_facts.c, THE printer
 * `omng agent get key:` answers with, so the agent API's journal (agent.uc key_facts: the option's effect, owner, judge class and
 * credential flag its plan and its rails read) reads the option table here, never through the API's own door — which the API's
 * switch closes. The facts of the table alone (no library is loaded: `get key:`'s bytes); an option without a row gets the
 * registry's answer. rc 0 printed · 1 the answer does not fit · 2 a usage error (no KEY, over KF_MAX, a KEY over 200 bytes) */
#define KF_MAX 64
static int cmd_key_facts(int argc, char **argv)
{
	static char out[512 * 1024];
	strbuf sb;
	if (argc < 3 || argc - 2 > KF_MAX) {
		dprintf(2, "config_onu key_facts: give 1 to %u option names (CONFIG.SECTION.OPTION)\n", KF_MAX);
		return 2;
	}
	sb_init(&sb, out, sizeof out);
	sb_putc(&sb, '{');
	for (int i = 2; i < argc; i++) {
		if (strlen(argv[i]) > 200) {
			dprintf(2, "config_onu key_facts: an option name over 200 bytes\n");
			return 2;
		}
		if (i > 2) sb_putc(&sb, ',');
		omng_json_str(&sb, argv[i]);
		sb_putc(&sb, ':');
		gk_key_facts_json(&sb, gk_row(argv[i]), argv[i]);
	}
	sb_puts(&sb, "}\n");
	if (!sb_ok(&sb)) {
		dprintf(2, "config_onu key_facts: the answer does not fit %u bytes\n", (unsigned)sizeof out);
		return 1;
	}
	return io_write_all(1, sb.buf, sb.len) == (long)sb.len ? 0 : 1;
}

/* `service_state NAME` — one service as procd sees it, {"name":NAME,"ok":…,"value":{…}|"error":…}:
 * src/common/omng_service.c, THE reader `omng agent get service:` answers with, so the agent API's journal (agent.uc service_of:
 * a service change's plan and the state its revert is decided on) reads procd here, never through the API's door. The root of
 * /bin/ubus and /etc/init.d is OMNG_AGENT_ROOT's (the journal passes its own: a test's sandbox; unset on the unit).
 * rc 0 read · 1 not read (procd did not answer and no init script, or no such service: the error says which) · 2 usage */
static int cmd_service_state(int argc, char **argv)
{
	static char out[96 * 1024];
	strbuf sb;
	if (argc != 3) {
		dprintf(2, "config_onu service_state: give one service name\n");
		return 2;
	}
	sb_init(&sb, out, sizeof out);
	sb_puts(&sb, "{\"name\":");
	omng_json_str(&sb, argv[2]);
	int r = omng_service_read(&sb, getenv("OMNG_AGENT_ROOT"), argv[2]);
	sb_puts(&sb, "}\n");
	if (!sb_ok(&sb)) {
		dprintf(2, "config_onu service_state: the answer does not fit %u bytes\n", (unsigned)sizeof out);
		return 1;
	}
	if (io_write_all(1, sb.buf, sb.len) != (long)sb.len) return 1;
	if (r == OMNG_SVC_USAGE) {                      /* (the answer above says so too: the journal reads it there) */
		dprintf(2, "config_onu service_state: not a service name: %s\n", argv[2]);
		return 2;
	}
	return r == OMNG_SVC_OK ? 0 : 1;
}

#define KC_MAX 1024
#define KC_IN_MAX (128u * 1024u)
static struct { char *k, *v; } g_kc[KC_MAX];
static u32 g_kcn;
static char g_kc_cfg[1024];
static const char *kc_get(void *u, const char *key);
static int kc_check(const char *k, const char *v, char *why, size_t cap)
{
	if (!strncmp(k, "cell:", 5)) {
		static char sp[GK_PERSONA_LIST_MAX + 64];
		if (gk_cell_form(k + 5, sp, sizeof sp, NULL))
			return gk_form_check(k, sp, v, why, cap);
		snprintf(why, cap, "%s: not a cell this module knows", k);
		return GK_UNKNOWN;
	}
	return gk_check(k, v, kc_get, NULL, why, cap);
}

/* the first item identity (gk_list_item_id) the items of a and of b (one space between items) share, into dup */
static void kc_dup(const struct gpon_key *f, const char *a, const char *b, char *dup, size_t cap)
{
	char x[GK_PCELL_ITEM_MAX + 1], y[GK_PCELL_ITEM_MAX + 1], ix[24], iy[24];
	for (const char *p = a; *p; p += strspn(p, " ")) {
		size_t l = strcspn(p, " ");
		snprintf(x, sizeof x, "%.*s", (int)l, p);
		p += l;
		if (!gk_list_item_id(f, x, ix, sizeof ix))
			continue;
		for (const char *q = b; *q; q += strspn(q, " ")) {
			size_t m = strcspn(q, " ");
			snprintf(y, sizeof y, "%.*s", (int)m, q);
			q += m;
			if (gk_list_item_id(f, y, iy, sizeof iy) && str_eq(ix, iy)) {
				snprintf(dup, cap, "%s", ix);
				return;
			}
		}
	}
}

static const char *kc_get(void *u, const char *key)
{
	(void)u;
	for (u32 i = 0; i < g_kcn; i++)
		if (str_eq(g_kc[i].k, key)) return g_kc[i].v;
	return co_uci_get(key, g_kc_cfg, sizeof g_kc_cfg) == 0 ? g_kc_cfg : NULL;
}

static int cmd_key_check(void)
{
	static char in[KC_IN_MAX + 1];
	long n = io_read_full(0, in, KC_IN_MAX);
	int rc = 0;
	if (n < 0) {
		dprintf(2, "config_onu key_check: standard input could not be read (error %ld): nothing was checked\n", n);
		return 2;
	}
	in[n] = 0;
	if ((u32)n == KC_IN_MAX) {
		char one;
		if (io_read_full(0, &one, 1) != 0) {
			dprintf(2, "config_onu key_check: more than %u bytes on standard input: nothing was checked\n", KC_IN_MAX);
			explicit_bzero(in, sizeof in);
			return 2;
		}
	}
	if (memchr(in, 0, (size_t)n)) {
		dprintf(2, "config_onu key_check: a NUL byte on standard input: nothing was checked\n");
		explicit_bzero(in, sizeof in);
		return 2;
	}
	g_kcn = 0;
	for (char *l = in; *l;) {
		char *nl = strchr(l, '\n'), *eq;
		if (nl) *nl = 0;
		if (*l) {
			if (!(eq = strchr(l, '=')) || eq == l) {
				dprintf(2, "config_onu key_check: a line that is not KEY=VALUE\n");
				explicit_bzero(in, sizeof in);
				return 2;
			}
			if (g_kcn == KC_MAX) {
				dprintf(2, "config_onu key_check: more than %u lines: nothing was checked\n", KC_MAX);
				explicit_bzero(in, sizeof in);
				return 2;
			}
			*eq = 0;
			g_kc[g_kcn].k = l;
			g_kc[g_kcn++].v = eq + 1;
		}
		if (!nl) break;
		l = nl + 1;
	}
	for (u32 i = 0; i < g_kcn; i++)
		if (gk_needs_library(g_kc[i].k, g_kc[i].v))
			library_names_load();
	static bool refused[KC_MAX];
	for (u32 i = 0; i < g_kcn; i++) {
		char why[320];
		int r = kc_check(g_kc[i].k, g_kc[i].v, why, sizeof why);
		refused[i] = r == GK_REFUSED;
		if (r == GK_OK) continue;
		dprintf(1, "%s\t%s\t%s\n", r == GK_REFUSED ? "refused" : "unknown", g_kc[i].k, why);
		if (r == GK_REFUSED) rc = 1;
	}
	/* a custom profile's cells, policy items and switches name a COORD / NAME / LAYER.KIND once (gpon_keys.h
	 * gk_list_item_id) — over every line of its key too (each line's own items gk_check judged); the later line reports */
	for (u32 i = 0; i < g_kcn; i++) {
		const struct gpon_key *f = gk_row(g_kc[i].k);
		char dup[24] = "";
		if (!gk_list_max(f) || refused[i])
			continue;
		for (u32 j = 0; j < i && !dup[0]; j++)
			if (str_eq(g_kc[j].k, g_kc[i].k) && !refused[j])
				kc_dup(f, g_kc[j].v, g_kc[i].v, dup, sizeof dup);
		if (!dup[0])
			continue;
		dprintf(1, "refused\t%s\t%s: %s is named twice (at most once in a list)\n", g_kc[i].k, g_kc[i].k, dup);
		refused[i] = true;
		rc = 1;
	}
	/* a row list (gpon_keys.h GKF_PROW) may come as one line per item — its items are counted over every line of its key
	 * (the first of them reports), unless a line of that key was refused already */
	for (u32 i = 0; i < g_kcn; i++) {
		unsigned max = gk_list_max(gk_row(g_kc[i].k)), items = 0;
		bool first = true, bad = false;
		if (!max)
			continue;
		for (u32 j = 0; j < g_kcn; j++)
			if (str_eq(g_kc[j].k, g_kc[i].k)) {
				first = first && j >= i;
				bad = bad || refused[j];
				items += gk_list_items(g_kc[j].v);
			}
		if (!first || bad || items <= max)
			continue;
		dprintf(1, "refused\t%s\t%s: %u rows, at most %u\n", g_kc[i].k, g_kc[i].k, items, max);
		rc = 1;
	}
	explicit_bzero(in, sizeof in);
	explicit_bzero(g_kc_cfg, sizeof g_kc_cfg);
	return rc;
}

/* false = omcid runs and did not take the settings (or could not say so) */
static bool omcid_handover(bool cred)
{
	int pid = omcid_pid_other(0);
	if (pid <= 0) {
		if (cred)
			co_log("GPON serial / PLOAM password not applied live: omcid is not running; the next boot applies them.");
		return true;
	}
	char json[128], out[4096];
	snprintf(json, sizeof json, "{\"by\":\"config_onu\",\"credentials\":%s}", cred ? "true" : "false");
	int rc = omcid_call("reload", json, out, sizeof out);
	if (rc == 0)                       /* omcid logged what it did (and a failure: its re-registration's own line) */
		return strstr(out, "\"result\": \"ok\"") || strstr(out, "\"result\": \"partial\"");
	int k = co_omcid_hup(pid);
	co_log("ubus call omcid reload FAILED (exit %d): %s%s", rc, k == 0 ? "SIGHUP sent to omcid, which reloads without a reply"
	       : "SIGHUP could not be sent either: omcid takes the saved settings at its next start",
	       cred ? "; the GPON serial / PLOAM password are applied at the next boot." : ".");
	return false;
}

/* The options of the corrected settings that only a start hands to the drivers (gpon_keys.h GK_BOOT: read by the bring-up) and that are not
 * what this start used, the defaults; "" = none */
static void start_only(char *out, size_t cap)
{
	char v[CO_V], def[64];
	out[0] = 0;
	for (unsigned i = 0; i < GPON_KEYS_N; i++) {
		const struct gpon_key *k = &GPON_KEYS[i];
		if (!k->reader || !str_eq(k->reader, GK_BOOT) || !str_startswith(k->key, "gpon.")) continue;
		if (co_uci_get(k->key, v, sizeof v) != 0 || !v[0]) continue;
		if (gk_def_value(k, def, sizeof def) && str_eq(v, def)) continue;
		if (gk_check(k->key, v, NULL, NULL, NULL, 0) == GK_REFUSED) continue;     /* a start uses the default */
		if (out[0]) strlcat(out, ", ", cap);
		strlcat(out, k->key, cap);
	}
}

/* the settings were not usable at the start, load now and were applied: the line goes up, as after a start with them (co_hold.h) */
static void hold_release(bool took)
{
	char keys[200];
	if (!took) {
		co_hold_set("restart", 0, "omcid did not take the corrected settings");
		co_log("The PON line stays off: omcid did not take the corrected settings. Restart the module.");
		cb_doc_write();
		return;
	}
	start_only(keys, sizeof keys);
	if (keys[0]) {
		co_hold_set("restart", 0, keys);
		co_log("The corrected settings are applied, but %s takes effect at a start only: the PON line stays off until the "
		       "module is restarted.", keys);
	} else {
		co_hold_clear();
		co_log("The corrected settings are applied%s.", co_line_held() ? "" : "; the PON line is no longer held down");
		co_knob_line();
		(void)co_cred_boot_check();
	}
	cb_doc_write();
}

/* gpon.onu.failsafe_delay, the owner's window to undo a setting before the module registers: `config_onu failsafe_hold SECONDS`
 * (omcid.sh, before it starts omcid) holds the PON line down, `config_onu failsafe_wait` (a procd instance beside omcid, so a stop
 * and a start of the service goes on where it was) lets it go when the time is over. 0 done · 1 the line could not be held / no
 * delay runs · 2 usage */
static int cmd_failsafe(bool wait, const char *arg)
{
	char have[16] = "";
	if (!wait) {
		if (!arg || !co_digits(arg) || strlen(arg) > 4 || !co_atoi(arg)) {
			dprintf(2, "usage: config_onu failsafe_hold SECONDS\n");
			return 2;
		}
		u32 s = MAX((u32)co_atoi(arg), CO_FAILSAFE_MIN_S);
		if (co_failsafe_set(mono_ms() + (u64)s * 1000u)) co_knob_line();
		if (io_read_file(OMNG_PON_LINE_PARAM, have, sizeof have) <= 0 || !str_startswith(have, "off")) {
			co_failsafe_clear();
			co_log("Delay before registering not applied: the PON line could not be held down.");
			return 1;
		}
		co_log("Delay before registering: the PON line is held down for %u seconds; the LAN port, SSH and the web interface work.", s);
		cb_doc_write();
		return 0;
	}
	u64 until = co_failsafe_until(), now;
	if (!until && access(OMNG_LINE_HOLD_FAILSAFE, F_OK) != 0) return 1;
	while ((now = mono_ms()) < until) mono_sleep_ms((u32)MIN(until - now, (u64)60000u));
	co_failsafe_clear();
	co_log("Delay before registering: over.");
	if (!co_hold_get(NULL)) co_knob_line();
	cb_doc_write();
	return 0;
}

/* `config_onu settings_again` (the monitor, when /etc/config/gpon changed while the line is held): settings that can be used now are
 * applied as a saved change is, by procd's config.change event. 0 sent · 1 not held, still not usable, or not sent */
static int cmd_settings_again(void)
{
	if (!co_hold_get(NULL)) return 1;
	struct co_hold h;
	if (co_hold_settings_bad(&h)) {
		co_hold_set(h.state, h.line, h.why);
		cb_doc_write();
		return 1;
	}
	const char *argv[] = { CO_UBUS_BIN, "-t", "10", "call", "service", "event",
			       "{\"type\":\"config.change\",\"data\":{\"package\":\"gpon\"}}", NULL };
	return co_run(argv, 15000) ? 1 : 0;
}

static bool reload_gpon_readable(void)
{
	int e = co_uci_pkg_err("gpon");
	if (!e) return true;
	co_log("Settings not applied: /etc/config/gpon cannot be read (error %d); no identity, credential or other GPON "
	       "setting was written and omcid was not asked to reload.", -e);
	g_rc = 1;
	return false;
}

static bool clear_allowed(const char *name)
{
	int e = co_uci_pkg_err("gpon");
	if (!e) return true;
	co_log("%s not cleared: /etc/config/gpon cannot be read (error %d).", name, -e);
	g_rc = 1;
	return false;
}

/* the GPON serial probe: does the driver answer FIO_GTC_SERIAL_NUMBER_GET (gtc_func_tbl nr 20, 8 B)? Off the unit
 * (no /dev/onu0) nothing is applied live */
#define FIO_GTC_SN_GET 0x40080314u

static bool user_changed(const char *key)
{
	char now[48], was[48];
	intent_get(key, was, sizeof was);
	if (!was[0]) return false;
	intent_val(key, now, sizeof now);
	return !str_eq(now, was);
}

enum { CR_NONE, CR_SET, CR_CLEAR };
struct crstep {
	int kind, idx;
	const char *key, *name, *envname;
	u8 field[24];
	char text[CO_V];
	bool tail;                                   /* PLOAM password: a non-zero byte after a 0x00 (-X, hex) */
};

static void cr_sim(u8 *img, const struct crstep *c, bool env_known, const u8 *env_pw)
{
	const struct sfp_field *f = &sfp_fields[c->idx];
	if (c->kind == CR_NONE) return;
	if (c->idx == 11) {                          /* set_field: the mode by THE rule (sfp_img.h sfp_pw_write_mode), then the bytes */
		bool wr;
		u8 m = sfp_pw_write_mode(c->field, img[232], &wr);
		if (!wr) return;
		img[232] = m;
		memcpy(img + f->off, c->field, f->len);
		return;
	}
	u8 prev = img[232], pwb[10];
	memcpy(pwb, img + 191, sizeof pwb);
	memcpy(img + f->off, c->field, f->len);
	if (sfp_loid_has_value(c->field, f->len)) {
		img[232] = 1;
	} else {
		const u8 *pw;
		img[232] = sfp_loid_write_mode((u32)c->idx, img, prev, pwb, env_known, env_pw, &pw);
		if (pw) memcpy(img + 191, pw, 10);
	}
}

static void cr_run(struct crstep *c)
{
	if (c->kind == CR_CLEAR) {
		if (!clear_allowed(c->name)) return;
		co_log("Clearing %s.", c->name);
		co_sfp_i2c_set(c->idx, "");
		return;
	}
	{
		static char sh[2 * CO_V + 8];
		bool pw = c->idx == 11;
		co_log("Setting %s: %s.", c->name, pw ? cred_shown(c->field, c->tail ? CO_PLOAM_LEN : (u32)strlen(c->text), c->tail, sh, sizeof sh)
						     : cred_shown((const u8 *)c->text, (u32)strlen(c->text), false, sh, sizeof sh));
		explicit_bzero(sh, sizeof sh);
	}
	if (c->idx == 11 && c->tail) {
		char hex[CO_V];
		co_ploam_hex(c->field, hex, sizeof hex);
		co_sfp_i2c_set_hex(11, hex);
		explicit_bzero(hex, sizeof hex);
	} else {
		co_sfp_i2c_set(c->idx, c->text);
	}
}

static void creds_reconcile(bool *loid, bool *pw)
{
	static struct crstep st[3];
	static u8 img[SFP_IMG], fin[SFP_IMG], t[SFP_IMG];
	static char raw[CO_V], fmt[64], envv[CO_V];
	u8 envb[10];
	*loid = *pw = false;
	memset(st, 0, sizeof st);
	st[0] = (struct crstep){ .idx = 9, .key = "gpon.onu.omci_loid", .name = "LOID", .envname = "omci_loid" };
	st[1] = (struct crstep){ .idx = 10, .key = "gpon.onu.omci_lpwd", .name = "LOID Password", .envname = "omci_lpwd" };
	st[2] = (struct crstep){ .idx = 11, .key = "gpon.onu.ploam_password", .name = "Ploam Password", .envname = "nPassword" };
	for (int i = 0; i < 2; i++) {
		co_uci_get(st[i].key, st[i].text, sizeof st[i].text);
		if (st[i].text[0]) {
			st[i].kind = CR_SET;
			sfp_field_fill(st[i].field, &sfp_fields[st[i].idx], st[i].text);
		} else if (cred_removed(st[i].key)) {
			st[i].kind = CR_CLEAR;
			sfp_field_fill(st[i].field, &sfp_fields[st[i].idx], "");
		}
	}
	co_uci_get_raw("gpon.onu.ploam_password", raw, sizeof raw);
	co_uci_get("gpon.onu.ploam_password_fmt", fmt, sizeof fmt);
	int r = co_ploam_bytes(fmt, raw, st[2].field);
	if (r < 0) {
		co_log("PLOAM password not written: the configured value is not valid (%s).", co_ploam_error(r));
	} else if (r == CO_PW_EMPTY) {
		if (cred_removed(st[2].key)) {
			st[2].kind = CR_CLEAR;
			memset(st[2].field, 0, sizeof st[2].field);
		}
	} else {
		u32 z = 0;                                  /* the first 0x00; a non-zero byte after it needs -X */
		while (z < CO_PLOAM_LEN && st[2].field[z]) z++;
		for (u32 i = z; i < CO_PLOAM_LEN; i++) st[2].tail |= st[2].field[i] != 0;
		memcpy(st[2].text, st[2].field, z);
		st[2].text[z] = 0;
		st[2].kind = CR_SET;
	}

	const char *s = co_env_readable() ? co_env_peek("sfp_a2_info") : NULL;
	memset(img, 0, sizeof img);
	img[0] = 0xff;
	bool have_img = s && sfp_decode(s, img, NULL) == 0;
	/* the auth-mode byte follows the field — a stored image saying "PLOAM password" over an EMPTY field (a host
	 * write, or a clear that left the byte) while the configuration names none is put right by the same clear (nothing of a
	 * credential is lost: the field is already empty) */
	if (have_img && r == CO_PW_EMPTY && st[2].kind == CR_NONE && img[232] == 2 && !sfp_pw_has_value(img + 191)) {
		st[2].kind = CR_CLEAR;
		memset(st[2].field, 0, sizeof st[2].field);
	}
	if (have_img) {
		const char *np = co_env_peek("nPassword");
		bool have_pw = np && sfp_npw_canon(np, envb);
		memcpy(fin, img, sizeof fin);
		for (int i = 0; i < 3; i++) cr_sim(fin, &st[i], true, have_pw ? envb : NULL);
		if (memcmp(fin, img, sizeof img)) {
			int k = 2;                               /* the SHORTEST tail first: k = 0 (every step) gives fin by definition */
			for (; k > 0; k--) {
				memcpy(t, img, sizeof t);
				for (int i = k; i < 3; i++) cr_sim(t, &st[i], true, have_pw ? envb : NULL);
				if (!memcmp(t, fin, sizeof t)) break;
			}
			for (int i = k; i < 3; i++) {
				if (st[i].kind == CR_NONE) continue;
				cr_run(&st[i]);
				if (i < 2) *loid = true;
				else *pw = true;
			}
		}
		explicit_bzero(envb, sizeof envb);
	} else {
		for (int i = 0; i < 3; i++) {
			if (st[i].kind == CR_NONE) continue;
			bool same = false;
			if (st[i].kind == CR_SET && co_env_get(st[i].envname, envv, sizeof envv) == 0) {
				if (i < 2) {
					same = str_eq(envv, st[i].text);
				} else {
					u8 ob[CO_PLOAM_LEN];
					same = co_npassword_bytes(envv, ob, NULL) > CO_NPW_EMPTY && !memcmp(ob, st[2].field, CO_PLOAM_LEN);
					explicit_bzero(ob, sizeof ob);
				}
			}
			if (same) continue;
			cr_run(&st[i]);
			if (i < 2) *loid = true;
			else *pw = true;
		}
	}
	explicit_bzero(st, sizeof st);
	explicit_bzero(raw, sizeof raw);
	explicit_bzero(envv, sizeof envv);
	explicit_bzero(img, sizeof img);
	explicit_bzero(fin, sizeof fin);
	explicit_bzero(t, sizeof t);
}

static void omcc_coherence(void)
{
	char v[CO_V], why[192];
	co_uci_get("gpon.onu.omcc_version", v, sizeof v);
	if (co_omcc_check(v, why, sizeof why) == 0)
		return;
	co_log("Identity not applied as configured: %s. The GPON service ignores it, as if the field were empty; to send what the "
	       "original firmware sent, enter 130.", why);
	g_rc = 1;
}

static const char *const FR_GPON[] = { "gpon.onu.nSerial", "gpon.onu.ploam_password", "gpon.onu.ploam_password_fmt",
				       "gpon.onu.omci_loid", "gpon.onu.omci_lpwd", "gpon.onu.vendor_id", "gpon.onu.equipment_id",
				       "gpon.onu.ont_version", "gpon.onu.omcid_version", "gpon.onu.omcid_version2", "gpon.onu.persona" };
static void cmd_factory_reset(void)
{
	co_log("Factory Resetting ...");
	/* the canonical stores first: a value the configuration still held would be written back by the next init */
	/* (a missing file or section holds nothing to reset; a file that exists and cannot be read or written stops the verb. One
	 * commit per package: a commit applies its own package's queue and drops the rest) */
	char sec[16];
	int cr = co_uci_pkg_err("gpon");
	if (cr == 0) {
		for (u32 i = 0; i < ARRAY_LEN(FR_GPON); i++) co_uci_delete(FR_GPON[i]);
		cr = co_uci_commit("gpon.onu");
	} else if (cr == -ENOENT || cr == -ENODATA) {
		cr = 0;
	}
	if (cr >= 0 && co_uci_get("network.lct", sec, sizeof sec) == 0) {
		co_uci_set("network.lct.ipaddr", OMNG_LCT_DEFAULT_ADDR);
		co_uci_set("network.lct.netmask", OMNG_LCT_DEFAULT_MASK);
		co_uci_delete("network.lct.gateway");
		cr = co_uci_commit("network.lct");
	} else if (cr >= 0 && co_uci_pkg_err("network") != 0 && co_uci_pkg_err("network") != -ENOENT) {
		cr = co_uci_pkg_err("network");
	}
	if (cr < 0) {
		co_log("Factory reset stopped: /etc/config/gpon or /etc/config/network could not be saved; nothing else was changed.");
		g_rc = 1;
		return;
	}
	for (int i = 6; i <= 11; i++) co_sfp_i2c_set(i, "");
	const char *n[4] = { "ipaddr", "netmask", "gatewayip", "ethaddr" };
	/* the LCT address of every reset to defaults (src/common/omng_lct.h, the user's Q2) and
	 * NO gateway — stock wrote 192.168.1.10 and Huawei's 192.168.2.0, the network address of another subnet, which lct.sh
	 * copied into network.lct.gateway at every boot */
	const char *v[4] = { OMNG_LCT_DEFAULT_ADDR, OMNG_LCT_DEFAULT_MASK, "", "ac:9a:96:00:00:00" };
	/* the credentials' env anchors, as a configuration without any leaves them — the factory
	 * serial of the cleared image, no PLOAM password (deleted: R2 #5), no LOID pair, no version anchors */
	static char fac[64];
	const char *nn[10], *vv[10];
	u32 k = 0, keep = 0;
	for (u32 i = 0; i < 4; i++) {
		/* the keep-this-MAC bit is the ethaddr ROW's, taken from its name where the batch is built — a
		 * reordered batch moves the bit with the row */
		if (strcmp(n[i], "ethaddr") == 0) keep |= 1u << k;
		nn[k] = n[i], vv[k++] = v[i];
	}
	factory_serial(fac);                             /* THE env form (co_sn_config), never -g's notation */
	if (fac[0]) nn[k] = "nSerial", vv[k++] = fac;
	nn[k] = "nPassword", vv[k++] = "";
	nn[k] = "omci_loid", vv[k++] = "";
	nn[k] = "omci_lpwd", vv[k++] = "";
	nn[k] = ANCHOR_ONT_ENV, vv[k++] = "";
	nn[k] = ANCHOR_OMCID_ENV, vv[k++] = "";
	u32 kept = 0;
	co_env_set_pw_clear(nn, vv, k, keep, &kept);     /* one write instead of four */
	explicit_bzero(fac, sizeof fac);
	if (kept & keep) {
		char eth[CO_V];
		if (co_env_get("ethaddr", eth, sizeof eth) == 0) co_log("Factory reset keeps this unit's ethaddr %s.", eth);
		else co_log("Factory reset keeps this unit's ethaddr.");
	}
	intent_save();          /* the starting point of the next Save & Apply: the configuration this verb left */
}

static void init_settings(void);

/* `reload` — the ONE Save & Apply transaction (the section header above: persist -> driver knobs -> omcid). */
static void cmd_reload(void)
{
	intent_load();
	bool gpon_ok = reload_gpon_readable(), loid = false, pw = false;
	/* the start had no usable settings: what it left out comes first; still not usable, the record names today's reason */
	struct co_hold h;
	const bool held = co_hold_get(NULL);
	if (held && gpon_ok) {
		init_settings();
		cmd_init_asc();
	} else if (held && co_hold_settings_bad(&h)) {
		co_hold_set(h.state, h.line, h.why);
		cb_doc_write();
	}
	/* ---- 1 persist ---- */
	if (gpon_ok) {
		/* the version anchors follow a user change (the intent record) */
		bool ont_ch = user_changed("gpon.onu.ont_version");
		bool omcid_ch = user_changed("gpon.onu.omcid_version");
		(void)apply_gpon_sn(false, cred_removed("gpon.onu.nSerial"));
		id_apply();
		omcc_coherence();                      /* an OMCC version omcid would not present as configured */
		id_sync_ver_env(ont_ch, omcid_ch);     /* ont_version / omcid_version -> the env anchors */
		creds_reconcile(&loid, &pw);
		anchors_persist(true);                 /* the credentials' env anchors, from the configuration */
		if (user_changed("gpon.onu.asc")) cmd_switch_asc();
		if (act_changed()) cmd_reboot_delay(); /* Reboot Once: an action, once per change (the intent record) */
		/* reconcile network.mgmt against gpon.onu.mgmt_vlan (it also self-heals a user edit/delete). Inside gpon_ok: a
		 * GPON read failure must not tear it down (apply_mgmt_vlan re-checks too). */
		apply_mgmt_vlan();
		if (goi_import_pending()) cmd_update_goi();     /* the calibration import, at the Save & Apply that committed it */
	}
	/* the LCT address / netmask / gateway -> the env, always (network.lct is the ONE source: apply_lct_net); the
	 * host MAC when the user CHANGED it since the last init / reload (the intent record: ethaddr is the unit's own MAC, which a
	 * configuration that names none must not overwrite — the section header). Each writes only what differs from the env. */
	apply_lct_net();
	if (user_changed(INTENT_HOST_MAC)) apply_host_mac();
	/* ---- 2 driver knobs (co_knobs.h). An unreadable gpon file reads as "every option absent": the knobs that read it would
	 * switch things off — only the two LCT steps, which read network, run then. */
	if (gpon_ok) {
		co_knobs_apply();
	} else {
		co_knob_lct_mac();
		co_knob_lct_vlan();
		return;                                /* omcid would resolve an unreadable file as every option absent */
	}
	u8 probe[8];
	bool live = co_onu_typed(FIO_GTC_SN_GET, probe, 8) == 0;
	explicit_bzero(probe, sizeof probe);
	(void)loid;
	(void)pw;
	bool took = omcid_handover(live);
	intent_save();
	if (held) hold_release(took);
}

static bool cstr_field(const u8 *p, u32 len, char *out)
{
	u32 i = 0;
	for (; i < len && p[i]; i++) {
		if (p[i] < 0x20 || p[i] > 0x7e) return false;
		out[i] = (char)p[i];
	}
	out[i] = 0;
	return true;
}

/* one field of the stored image `img` into the configuration: 1 set, 0 already the configured value, -1 refused */
static int host_field(u32 b, const u8 *img, char *v, size_t cap)
{
	static char raw[CO_V], fmt[64], t[CO_SN_TEXT_LEN], cur[CO_SN_TEXT_LEN], lo[OMNG_LOID_MAX + 1];
	int r = -1;
	if (b == SFP_ID_SERIAL) {
		int bad;
		bool ctrl;
		if (sfp_a2_serial(img, v, &bad, &ctrl) == 1 && co_sn_config(v, t) == CO_ID_SET) {
			co_uci_get("gpon.onu.nSerial", raw, sizeof raw);
			r = co_sn_config(raw, cur) == CO_ID_SET && str_eq(cur, t) ? 0 : 1;
			if (r) co_uci_set("gpon.onu.nSerial", t);
		}
	} else if (b == SFP_ID_PLOAM) {
		if (img[232] == 2) {
			u8 cb[CO_PLOAM_LEN], zero[CO_PLOAM_LEN] = { 0 };
			co_uci_get_raw("gpon.onu.ploam_password", raw, sizeof raw);
			co_uci_get("gpon.onu.ploam_password_fmt", fmt, sizeof fmt);
			int c = co_ploam_bytes(fmt, raw, cb);
			bool same = c == CO_PW_SET ? !memcmp(cb, img + 191, CO_PLOAM_LEN)
						   : c == CO_PW_EMPTY && !memcmp(zero, img + 191, CO_PLOAM_LEN);
			explicit_bzero(cb, sizeof cb);
			r = same ? 0 : 1;
			if (r) {
				bool hex = co_ploam_notation(img + 191, v, cap) == 1;
				if (!v[0]) {
					co_uci_delete("gpon.onu.ploam_password");
					co_uci_delete("gpon.onu.ploam_password_fmt");
				} else {
					co_uci_set("gpon.onu.ploam_password", v);
					if (hex) co_uci_set("gpon.onu.ploam_password_fmt", "hex");
					else co_uci_delete("gpon.onu.ploam_password_fmt");
				}
			}
		}
	} else if (b == SFP_ID_LOID || b == SFP_ID_LPWD) {
		int i = b == SFP_ID_LPWD;
		if (img[232] == 1 && cstr_field(img + (i ? 215 : 191), OMNG_LOID_LEN(i), v)) {
			bool have = co_uci_get(OMNG_LOID_KEY(i), raw, sizeof raw) == 0;
			u8 src = have ? omng_loid_config(raw, OMNG_LOID_LEN(i), lo) : OMNG_LOID_ENV;
			bool same = src == OMNG_LOID_CONFIG ? str_eq(lo, v) : src == OMNG_LOID_ENV && !v[0];
			r = same ? 0 : 1;
			if (r && v[0]) co_uci_set(OMNG_LOID_KEY(i), v);
			else if (r) co_uci_delete(OMNG_LOID_KEY(i));
		}
	} else {
		const struct idfield *f = &IDF[b == SFP_ID_EQUIP ? 1 : 0];
		u8 want[OMNG_ID_EQUIP_LEN];
		r = id_field_plan(f, want, raw, sizeof raw, true) == 0 ? 0 : 1;
		if (r) {
			omng_ident_render(img + f->off, f->len, v);
			if (v[0]) co_uci_set(f->key, v);
			else co_uci_delete(f->key);
		}
	}
	explicit_bzero(raw, sizeof raw);
	explicit_bzero(lo, sizeof lo);
	explicit_bzero(t, sizeof t);
	explicit_bzero(cur, sizeof cur);
	return r;
}

static int cmd_host_identity(const char *fields)
{
	static u8 img[SFP_IMG];
	static char v[4 * OMNG_ID_EQUIP_LEN + 1];
	static const char *const NAME[6] = { "GPON serial", "PLOAM password", "LOID", "LOID password", "Equipment ID",
					     "Vendor ID" };
	u32 mask;
	char took[128], who[128];
	strbuf sb, sr;
	if (sfp_ident_parse(fields, &mask)) {
		dprintf(2, "config_onu host_identity: the argument must be a comma list of nSerial, ploam_password, omci_loid, "
			   "omci_lpwd, equipment_id, vendor_id\n");
		return 2;
	}
	if (!reload_gpon_readable()) return 1;
	const char *s = co_env_readable() ? co_env_peek("sfp_a2_info") : NULL;
	memset(img, 0, sizeof img);
	if (!s || sfp_decode(s, img, NULL)) {
		co_log("The router's change of the module's identity not taken: the stored EEPROM image cannot be read.");
		return 1;
	}
	sb_init(&sb, took, sizeof took);
	sb_init(&sr, who, sizeof who);
	for (u32 i = 0; i < 6; i++) {
		if (!(mask >> i & 1)) continue;
		int r = host_field(1u << i, img, v, sizeof v);
		if (r) {
			strbuf *d = r > 0 ? &sb : &sr;
			sb_printf(d, "%s%s", d->len ? ", " : "", NAME[i]);
		}
	}
	explicit_bzero(v, sizeof v);
	explicit_bzero(img, sizeof img);
	if (sr.len)
		co_log("The router wrote the %s into the module's EEPROM in a form the module cannot use: the settings keep "
		       "their value.", who);
	if (!sb.len) return sr.len ? 1 : 0;
	if (co_uci_commit("gpon.onu") < 0) {
		co_log("The router's change of the %s not taken: /etc/config/gpon could not be written.", took);
		return 1;
	}
	const char *argv[] = { CO_UBUS_BIN, "-t", "10", "call", "service", "event",
			       "{\"type\":\"config.change\",\"data\":{\"package\":\"gpon\"}}", NULL };
	int e = co_run(argv, 15000);
	if (e) {
		co_log("The router wrote the %s into the module's EEPROM: saved in the settings; applying it failed (ubus exit %d), "
		       "so it takes effect at the next Save & Apply or start.", took, e);
		return 1;
	}
	co_log("The router wrote the %s into the module's EEPROM: saved in the settings and applied as a settings change.", took);
	return sr.len ? 1 : 0;
}

/* would `init`'s three credential writes (LOID -> A2[232]:= 1, LOID password -> 1, PLOAM password -> 2, in
 * that order; the LOID and the password SHARE A2[191..200]) leave the STORED A2 image exactly as it is? Then they are
 * skipped: each `sfp_i2c -s` saves the image it leaves, and the LOID step's image (mode 1, the LOID over the password) differs
 * from the stored one even when the three steps end where they began, so a unit with a LOID and a PLOAM password rewrote the
 * U-Boot env twice at every boot, restoring what was already there. The device EEPROM was loaded from that
 * same stored image at boot, so it presents the configured values already. Stock writes on every -s (4 per boot). */
static bool init_creds_stored(void)
{
	static u8 img[SFP_IMG], want[SFP_IMG];
	char v[3][CO_V], f11[64];
	u8 pw[CO_PLOAM_LEN];
	static const char *const key[3] = { "gpon.onu.omci_loid", "gpon.onu.omci_lpwd", "gpon.onu.ploam_password" };
	static const u8 mode[3] = { 1, 1, 2 };
	if (!co_env_readable()) return false;
	const char *s = co_env_peek("sfp_a2_info");
	if (!s) return false;
	memset(img, 0, sizeof img);
	img[0] = 0xff;
	if (sfp_decode(s, img, NULL) != 0) return false;
	memcpy(want, img, sizeof want);
	bool any = false, bad = false;
	for (int i = 0; i < 3; i++) {
		const struct sfp_field *f = &sfp_fields[9 + i];
		if (i == 2) {                                   /* the PLOAM password: its 10 bytes in either notation */
			co_uci_get_raw(key[i], v[i], sizeof v[i]);
			co_uci_get("gpon.onu.ploam_password_fmt", f11, sizeof f11);
			int r = co_ploam_bytes(f11, v[i], pw);
			if (r == CO_PW_EMPTY) continue;
			if (r < 0) { bad = true; break; }      /* apply_ploam_password says why */
			memcpy(want + f->off, pw, CO_PLOAM_LEN);
		} else {
			co_uci_get(key[i], v[i], sizeof v[i]);
			if (!v[i][0]) continue;
			sfp_field_fill(want + f->off, f, v[i]);
		}
		want[232] = mode[i];
		any = true;
	}
	bool same = any && !bad && !memcmp(want, img, sizeof img);
	explicit_bzero(pw, sizeof pw);
	explicit_bzero(v, sizeof v);
	explicit_bzero(want, sizeof want);
	explicit_bzero(img, sizeof img);
	return same;
}

static void report_retired(void)
{
#ifndef CONFIG_ONU_SANDBOX
	static const char *const argv[] = { "/usr/libexec/omci-ng/gpon_config_migrate", "--report-retired", NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_NULL };
	struct proc_opt o = { .setsid = true, .keep = NULL, .nkeep = 0 };
	if (access(argv[0], X_OK) == 0)
		(void)proc_spawn(argv, NULL, &io, &o);   /* (the minimal environment: PATH) */
#endif
}

static void cmd_init(void)
{
	(void)omng_env_boot_check(NULL, "config_onu");
	/* settings that cannot be used write nothing, neither into the file nor into the environment or the EEPROM (co_hold.h) */
	const bool usable = id_gpon_readable();         /* (it says so) */
	if (usable) init_settings();
	else g_rc = 1;
	cmd_reboot_cause();
	cmd_reboot_num();
	co_pins(CO_PINS_LOS, NULL);                     /* the LOS half (co_knobs.c, by name), as at every boot */
	if (!usable) return;
	cmd_init_asc();
	apply_mgmt_vlan();      /* reconcile network.mgmt at boot so a preset mgmt_vlan (or a lost interface) is restored */
	intent_save();
	report_retired();
}

/* what a start stores from the settings, and into them (the identity's and the credentials' other homes) */
static void init_settings(void)
{
	apply_gpon_sn(true, false);
	id_anchor();                                    /* env/EEPROM -> config (a fresh flash is never blank) */
	id_apply();
	if (init_creds_stored()) {
		co_log("LOID and passwords: the stored EEPROM image already holds them as configured; not written again.");
	} else {
		apply_loid(true);
		apply_loid_password(true);
		apply_ploam_password(true);
	}
	if (!g_id_hold) anchors_persist(false);     /* the credentials' env anchors, from the configuration */
	co_uci_delete("gpon.onu.rebootdirect");
	co_uci_commit("gpon.onu");
}

int co_cmd_init(void)
{
	cmd_init();
	return g_rc;
}

static const char co_usage[] =
	"usage: config_onu <command> [arguments]\n"
	"Applies /etc/config/gpon to the module (U-Boot environment, EEPROM, driver settings, omcid).\n"
	"Commands for a person:\n"
	"  reload              apply a changed /etc/config/gpon now (what Save & Apply runs)\n"
	"  load                copy the GPON serial, LOID, LOID password and PLOAM password from the U-Boot\n"
	"                      environment into /etc/config/gpon\n"
	"  keys                the option table: every gpon / network / sfp option, what a change does, which\n"
	"                      source file reads it, the values it takes and what it means (tab-separated)\n"
	"  key_facts KEY...    the same facts of the named options as one JSON object (what omng agent get key:\n"
	"                      answers); exit 2 = no option named, more than 64, or a name over 200 bytes\n"
	"  service_state NAME  one service as procd sees it, as JSON (what omng agent get service: answers);\n"
	"                      exit 1 = not read (no such service, or procd did not answer), 2 = no name given\n"
	"  key_check         check option values before they are stored: KEY=VALUE lines on standard input,\n"
	"                      one line per item of a list option;\n"
	"                      prints one line per value the module would refuse (exit 1), nothing when all pass;\n"
	"                      exit 2 = nothing checked (a line that is not KEY=VALUE, over 1024 lines or 128 KiB)\n"
	"  switch              boot the other flash slot at the next reboot\n"
	"  factoryreset        clear the GPON identity (serial number, PLOAM password, LOID, LOID password,\n"
	"                      vendor id, equipment id, versions, the ONT model) from /etc/config/gpon, the EEPROM and the\n"
	"                      U-Boot environment, and put the LCT address back to 192.168.1.1, no gateway, in\n"
	"                      /etc/config/network and the U-Boot environment; no reboot (the module registers\n"
	"                      with its own identity at the next start)\n"
	"  mac NAME            the module's MAC address for port NAME (host, lct0, lan1, wan)\n"
	"  fw_reach [--json]   which interfaces reach ssh (22) and the web interface (80, 443) through the firewall\n"
	"  fw_zones            list the module's interfaces in the firewall zones (lct in lan; host, host6, mgmt in wan)\n"
	"  mac_home            keep the MAC address of the LCT and of the host interface in the device section of its port\n"
	"                      (network.lct0_dev, network.host_dev), the one the network service uses, moving the\n"
	"                      interface's own macaddr there when that one was in use\n"
	"  omcid_capture       save what the running omcid is doing to /var/run/omci-ng/omcid_stall.txt\n"
	"  uboot_state         the U-Boot settings LuCI shows, as JSON\n"
	"  uboot_set NAME VAL  set one of them;  uboot_undo  put the last change back\n"
	"  uboot_check FILE    what uboot_set would say about FILE's changes, nothing written\n"
	"Run by the system: boot (the GPON start-up), init and update (when the service stops), cred_check\n"
	"  (omcid's start), apply_rules (LuCI), omcid_restart_process (the monitor), uboot_defaults (the first\n"
	"  boot after an upgrade), uboot_sf (U-Boot's kernel read speed), host_identity (the EEPROM service, when the router writes the module's identity)\n"
	"  -h, --help          show this text\n";

#ifdef CONFIG_ONU_SANDBOX
static int co_sbx_verb(const char *c, int argc, char **argv)
{
	if (str_eq(c, "ignore")) co_knob_ignore_rx_loss();
	else if (str_eq(c, "disable")) co_pins(CO_PINS_LOS, NULL);
	else if (str_eq(c, "switchasc")) cmd_switch_asc();
	else if (str_eq(c, "initasc")) cmd_init_asc();
	else if (str_eq(c, "rebootcause")) cmd_reboot_cause();
	else if (str_eq(c, "rebootnum")) cmd_reboot_num();
	else if (str_eq(c, "reboot")) cmd_reboot_delay();
	else if (str_eq(c, "lct_mac")) return cmd_lct_mac(argc > 2 ? argv[2] : NULL);
	else if (str_eq(c, "lct_gw")) return cmd_lct_gw(argc, argv);
	else if (str_eq(c, "pins")) return co_pins_verb(argc, argv);
	else if (str_eq(c, "knobs")) co_knobs_onu_boot();
	else if (str_eq(c, "lct_vlan")) co_knob_lct_vlan();
	else return -1;
	return 0;
}
#endif

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc < 2) {
		dprintf(2, "config_onu: a command is needed\n%s", co_usage);
		return 2;
	}
	if (str_eq(argv[1], "--help") || str_eq(argv[1], "-h") || str_eq(argv[1], "help")) {
		dprintf(1, "%s", co_usage);
		return 0;
	}
	co_log_init();
	char vd[CO_V];
	co_uci_get("gpon.onu.vlandebug", vd, sizeof vd);
	co_debug = gk_flag("gpon.onu.vlandebug", vd);
	const char *c = argv[1];
#ifdef CONFIG_ONU_SANDBOX
	int sr = co_sbx_verb(c, argc, argv);
	if (sr >= 0) return sr;
#endif
	/* what the owner asks for has the environment's flash tried again, whatever failed earlier in this start (omng_env.h 8.) */
	static const char *const OWNER[] = { "reload", "switch", "factoryreset", "uboot_set", "uboot_undo" };
	for (u32 i = 0; i < ARRAY_LEN(OWNER); i++) if (str_eq(c, OWNER[i])) omng_env_failed_forget();
	if (str_eq(c, "load")) apply_env_to_uci();                    /* by hand: the env's credentials into the config */
	else if (str_eq(c, "init")) { cmd_init(); return g_rc; }      /* 1 = the identity was refused */
	else if (str_eq(c, "reload")) { cmd_reload(); return g_rc; }
	else if (str_eq(c, "update")) cmd_update_goi();
	else if (str_eq(c, "switch")) return cmd_switch_image();       /* 1 = a flash job holds the slots */
	else if (str_eq(c, "factoryreset")) { cmd_factory_reset(); return g_rc; }   /* 1 = nothing changed */
	else if (str_eq(c, "mac")) return cmd_mac(argc > 2 ? argv[2] : NULL);   /* the unit's MAC for the shell */
	else if (str_eq(c, "fw_zones")) return argc == 2 ? co_fw_zones(NULL, false) : (dprintf(2, "usage: config_onu fw_zones\n"), 2);
	else if (str_eq(c, "fw_reach")) return cmd_fw_reach(argc, argv);   /* where ssh / the web are reachable from */
	else if (str_eq(c, "mac_home"))                                /* the MACs' one home (the migration table's row 10) */
		return argc == 2 ? cmd_mac_home() : (dprintf(2, "usage: config_onu mac_home\n"), 2);
	else if (str_eq(c, "apply_rules")) return cmd_apply_rules();   /* I1, the declaration for LuCI */
	else if (str_eq(c, "keys")) return cmd_keys();
	else if (str_eq(c, "key_check")) return cmd_key_check();       /* THE validator for a writer that is not C */
	else if (str_eq(c, "key_facts")) return cmd_key_facts(argc, argv);
	else if (str_eq(c, "service_state")) return cmd_service_state(argc, argv);
	else if (str_eq(c, "omcid_restart_process"))                   /* the monitor's process restart */
		return cmd_omcid_restart_process(argc > 2 ? argv[2] : NULL);
	else if (str_eq(c, "omcid_capture")) return cmd_omcid_capture(argc > 2 ? argv[2] : NULL);
	else if (str_eq(c, "failsafe_hold")) return cmd_failsafe(false, argc > 2 ? argv[2] : NULL);
	else if (str_eq(c, "failsafe_wait")) return cmd_failsafe(true, NULL);
	else if (str_eq(c, "settings_again")) return cmd_settings_again();
	else if (str_eq(c, "cred_check")) return co_cred_boot_check();  /* once per boot; omcid.sh at omcid's start */
	else if (str_eq(c, "host_identity")) return cmd_host_identity(argc > 2 ? argv[2] : NULL);   /* sfp_i2c's daemon */
	else if (str_eq(c, "uboot_state")) return co_uboot_state();    /* the LuCI U-Boot page (co_uboot_cmd.c) */
	else if (str_eq(c, "uboot_set")) return co_uboot_set(argc > 2 ? argv[2] : NULL, argc > 3 ? argv[3] : NULL);
	else if (str_eq(c, "uboot_undo")) return co_uboot_undo();
	else if (str_eq(c, "uboot_check")) return co_uboot_check(argc > 2 ? argv[2] : NULL);   /* the agent API */
	else if (str_eq(c, "uboot_sf")) return co_uboot_sf(argc > 2 ? argv[2] : "");   /* U-Boot's 100 MHz kernel read */
	else if (str_eq(c, "uboot_defaults")) return co_uboot_defaults(argc > 2 ? argv[2] : "");
	else if (str_eq(c, "boot")) return co_boot_verb(argc, argv);
	else {                                          /* stock: any verb exited 0 silently */
		dprintf(2, "config_onu: unknown command '%s'\n%s", c, co_usage);
		return 2;
	}
	return 0;
}
