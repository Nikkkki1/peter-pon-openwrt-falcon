/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef GPON_KEYS_H
#define GPON_KEYS_H

#include <stddef.h>
#include <stdbool.h>

#define GK_DECL   1u
#define GK_SECRET 2u
#define GK_LUCI   4u
#define GK_OLT    8u
#define GK_OWNER  16u

#define GK_PART "\f"
#ifdef GK_NO_TEXTS
#define GK_T(s) NULL
#else
#define GK_T(s) s
#endif

enum gk_kind { GKF_UINT = 1, GKF_NUM, GKF_ENUM, GKF_FLAG, GKF_WORD, GKF_TEXT, GKF_SAFE, GKF_FILE, GKF_IDENT, GKF_SERIAL, GKF_PLOAM,
	       GKF_OMCC, GKF_UVLAN, GKF_TVLAN, GKF_MGMT, GKF_IPV4, GKF_MAC, GKF_A0, GKF_BR, GKF_PERSONA, GKF_MCVLAN, GKF_PROW,
	       GKF_HEX, GKF_PCELL, GKF_PPOLICY, GKF_UCELL, GKF_A0BYTE };
enum gk_side { GKS_OLT = 1, GKS_ROUTER, GKS_MODULE };
enum gk_judge { GKJ_LINE = 0, GKJ_CREDENTIAL, GKJ_ROUTER, GKJ_TV, GKJ_REBOOT, GKJ_HOST };

struct gpon_key_bit {
	unsigned bit;
	const char *word;
	bool known;
	const char *src;
	const char *label, *detail, *when, *verify, *risk;
	const char *stage, *helps, *tech;
	bool untested;
	const char *suggest;
};

struct gpon_key {
	const char *key;
	const char *trigger, *effect, *owner, *reader;
	unsigned flags;
	enum gk_judge judge;
	enum gk_kind kind;
	unsigned lo, hi;
	const char *arg;            /* GKF_ENUM: the values, '|' separated · GKF_FLAG: NULL ("0|1") or "1" · GKF_PROW: the row kind */
	const char *def;
	enum gk_side side;
	const char *meaning, *detail, *when, *verify, *risk, *also;
	const char *report;         /* a custom profile's option (gpon.@profile.*) only: its value's class in a report (COLUMNS) */
	const char *label;          /* the option's own label (gpon.onu.persona and the last-resort rows — the COLUMNS' label) */
	bool rescue;
	const char *stage, *helps, *tech;
	bool untested;
	const char *suggest;
};

#define GK_MIB_FILE_MAX 71u

#define GK_CO   "omci-utils-ng/src/config_onu/config_onu.c"
#define GK_KN   "omci-utils-ng/src/config_onu/co_knobs.c"
/* THE MAC resolver every reader of an interface's MAC asks (config_onu, omcid, the monitor, unit_env) */
#define GK_MACH "omci-utils-ng/src/common/omng_mac_home.h"
#define GK_OMC  "omci-utils-ng/src/omcid/omcid_config.c"
#define GK_MON  "omci-utils-ng/src/monitor/mon_core.c"
#define GK_SFP  "omci-utils-ng/src/sfp_i2c/sfp_daemon.c"
#define GK_SFPIMG "omci-utils-ng/src/sfp_i2c/sfp_img.c"
#define GK_SFPI2C "omci-utils-ng/src/sfp_i2c/sfp_i2c.c"
#define GK_BOOT  "omci-utils-ng/src/config_onu/boot/cb_steps.c"
#define GK_LUCI_RPC "owrt:package/luci-app-gpon/root/usr/share/rpcd/ucode/luci.gpon"

extern const struct gpon_key GPON_KEYS[];
extern const unsigned GPON_KEYS_N;
extern const struct gpon_key_bit GK_IOP_BITS[];   /* the IOP mask's bits (the policy row iop_mask) */
/* defined by gpon_keys_table.c only when it was built WITH the texts (THE INSTANCE above) */
extern const char gk_texts_compiled[];

#ifdef GK_TABLE_DEFINE
const struct gpon_key GPON_KEYS[] = {
	/* the router point follows the OLT's plan — the type is what the OLT sees, not where services go */
	{ .key = "gpon.onu.uni_type", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("Port type presented to the OLT"),
	  .helps = GK_T("The line registers, but the OLT refuses the module's Ethernet port."),
	  .tech = GK_T("Presents the Ethernet port as a PPTP Ethernet UNI (ME 11) or as a VEIP (ME 329), each with its own MIB template."),
	  .suggest = "me.uni_type",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_ENUM, .lo = 1u, .arg = "pptp|veip", .side = GKS_OLT,
	  .meaning = GK_T("How the Ethernet port is presented to the OLT: pptp (a PPTP Ethernet UNI) or veip (a virtual Ethernet interface); empty = the presented ONT model's, else pptp"),
	  .detail = GK_T("Match the port type to the operator's ONT. Some OLTs reject the other type.\nChoose PPTP for a fibre box with an"
		  " Ethernet port connected to a separate router. Choose VEIP for a virtual port inside a combined ONT and router."
		  " Each type has its own MIB template. MIB Template (Expert mode) offers other operators' variants. The MIB page"
		  " shows the active template." GK_PART
		  "It changes only what the OLT sees; the services reach the router either way."),
	  .when = GK_T("the OLT refuses or retries the Ethernet port's entities (PPTP UNI ME 11 / VEIP ME 329) in doc:olt_asked; assistant "
		  "me.uni_type"),
	  .verify = GK_T("doc:olt_asked: no refusal of ME 11 / ME 329; doc:service_map services delivered"),
	  .risk = GK_T("re-registration (an attempt); it changes only what the OLT sees: the services reach the router on either type. "
		  "Under a model with its own MIB layout, the other type replaces that layout with the module's own (get profile: "
		  "the cells[] row shape.template, in_force.from); ignored with an explicit mib_file") },
	{ .key = "gpon.onu.mib_file", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("MIB template"),
	  .helps = GK_T("The line registers, but the OLT keeps requesting items this module does not have."),
	  .tech = GK_T("Loads another MIB template from /etc/mibs: another port numbering, other upstream schedulers or phone ports in the MIB the OLT uploads."),
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_FILE, .hi = 71u, .side = GKS_OLT,
	  .meaning = GK_T("The OMCI MIB template omcid loads from /etc/mibs (a file name); empty or auto.ini = the presented ONT model's template, else the module's for the UNI type"),
	  .detail = GK_T("Each port type has a default template. Other supplied templates reflect different operators' ONTs and may change"
		  " the Ethernet port slot, upstream schedulers or phone ports. Choose one only if a set-up guide for this line"
		  " names it. The MIB page shows the active template."),
	  .when = GK_T("the OLT expects another port numbering or scheduler set than the automatic template gives (unknown-instance refusals in"
		  " doc:olt_asked)"),
	  .verify = GK_T("state omcid.mib.template names the file; doc:olt_asked refusals fall"),
	  .risk = GK_T("re-registration (an attempt); a template whose ports or schedulers differ from what the OLT expects keeps services from"
		  " being set up") },
	{ .key = "gpon.onu.omcc_version", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "registered", .label = GK_T("OMCC version"),
	  .helps = GK_T("The OLT repeatedly switches the module off shortly after registering it."),
	  .tech = GK_T("Sets the OMCC version the module reports in ONU2-G (attribute 2) and runs, for example 128 (0x80) instead of the model's or the maker's own."),
	  .suggest = "reg.deact_omcc",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_OMCC, .side = GKS_OLT,
	  .meaning = GK_T("The OMCI channel version omcid reports to the OLT (ONU2-G attribute 2); empty = what the presented ONT model or the serial's maker sends (a Huawei serial: 133, 0x85), else 160 (0xA0)"),
	  .detail = GK_T("Change this decimal OMCI version only if the operator's own ONT reports a different value.\nThe module announces"
		  " and runs the version set here. When off, it runs 160, the G.988 baseline. It announces the model's or maker's"
		  " version (133 for Huawei), falling back to 160. Versions 161-164 are later G.988 revisions. Versions 176-180"
		  " also announce the extended message set. Features added by running 161-164 or 177-180 include IPv6 (MLD)"
		  " multicast and, unless the model specifies otherwise, ONU-G's logical ONU ID attributes in the upload. Versions"
		  " 128-134 and 150 (G.984.4) use the older VLAN filter table, which filters only one direction for some"
		  " operations."),
	  .when = GK_T("the OLT stops OMCI right after reading ONU2-G, or the operator's device is known to report another version (a Huawei "
		  "serial: 133)"),
	  .verify = GK_T("get profile: the cells[] row omcc (in_force); state omcid.omcc_version"),
	  .risk = GK_T("re-registration (an attempt); a version the OLT does not handle can stop OMCI provisioning") },
	{ .key = "gpon.onu.omcc_learned", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_OLT, .kind = GKF_OMCC, .side = GKS_OLT,
	  .meaning = GK_T("The OMCC version the module learned on this line (its own repair); under the owner's own, over the model's"),
	  .when = GK_T("the module's own (omci_assist auto)"),
	  .verify = GK_T("doc:omcid omcc_version.learned"),
	  .risk = GK_T("re-registration (an attempt)") },
	{ .key = "gpon.onu.omcc_learned_for", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_OLT, .kind = GKF_WORD, .side = GKS_OLT,
	  .meaning = GK_T("The model omcc_learned was learned under; another model in force: not applied"),
	  .when = GK_T("the module's own"), .verify = GK_T("doc:omcid omcc_version.learned.for"), .risk = GK_T("none of its own") },
	{ .key = "gpon.onu.omcc_learned_was", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = 0, .kind = GKF_OMCC, .side = GKS_MODULE,
	  .meaning = GK_T("The OMCC version the OLT kept switching off before omcc_learned (shown only)"),
	  .when = GK_T("the module's own"), .verify = GK_T("doc:omcid omcc_version.learned.was"), .risk = GK_T("none: shown, never applied") },
	{ .key = "gpon.onu.pon_slot", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("Ethernet port slot"),
	  .helps = GK_T("The line registers, but the OLT looks for the Ethernet port in another place."),
	  .tech = GK_T("Moves the Ethernet port and the entities of its slot (ME 11, 329, 264 and the related ones) from slot 1 (0x01PP) to the given slot in the MIB the OLT uploads."),
	  .suggest = "me.unknown_instance",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_NUM, .hi = 255u, .side = GKS_OLT,
	  .meaning = GK_T("The slot number of the Ethernet port in the MIB the OLT reads; empty = the template's (slot 1)"),
	  .detail = GK_T("Leave empty unless the Connection page reports that the OLT requested another slot. Enter the number shown"
		  " there.\nThe OLT locates the Ethernet port by slot and port number, here slot 1, port 1. Operators' ONTs may use"
		  " other slots, often slot 10.\nThe number is written into the MIB file omcid loads for the Ethernet port, card"
		  " and downstream queues. Only what the OLT sees changes. Services still reach the router."),
	  .when = GK_T("the assistant reports me.unknown_instance with a slot: the OLT addresses the Ethernet port at another slot (10 is "
		  "common)"),
	  .verify = GK_T("doc:olt_asked: no unknown-instance answers for the port's entities"),
	  .risk = GK_T("re-registration (an attempt)") },
	{ .key = "gpon.onu.veip_layout", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("VEIP layout"),
	  .helps = GK_T("The line registers, but the OLT looks for the virtual port at slot 14."),
	  .tech = GK_T("With a VEIP and the automatic template, numbers the VEIP (ME 329) 0x0E01 and sets its TCP/UDP config pointer to 0xFFFF."),
	  .untested = true,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_ENUM, .lo = 1u, .arg = "stock|prx126", .side = GKS_OLT,
	  .meaning = GK_T("With uni_type veip and no mib_file: stock (VEIP 0x0101) or prx126 (the 8311 / PRX126 shape, slot 14)"),
	  .detail = GK_T("The OLT sees the virtual port (VEIP) in slot 1 (0x0101) with Stock, as in the original firmware.\nPRX126 / 8311"
		  " uses slot 14 (0x0e01), as on the WAS-110 module with the 8311 firmware. Choose it only if the line expects that"
		  " module.\nOnly the slot reported to the OLT changes. Services reach the router either way. This setting is"
		  " ignored if you choose a MIB template explicitly. If set, \"Ethernet Port Slot\" below overrides slot 14."),
	  .when = GK_T("uni_type veip, no mib_file, and the OLT addresses the VEIP at slot 14 as on a WAS-110 / 8311 module (assistant "
		  "me.unknown_instance)"),
	  .verify = GK_T("get profile: the cells[] row shape.veip_layout (in_force); get doc:owner: its changes[] row (state unused) says why it does not apply; "
		  "doc:olt_asked: no unknown-instance answers"),
	  .risk = GK_T("re-registration (an attempt); ignored with an explicit mib_file, uni_type pptp or a model's own MIB layout; the "
		  "services reach the router either way") },
	/* the IP host config data (ME 134) instances in omcid's MIB — the added ones change the MIB upload */
	{ .key = "gpon.onu.ip_hosts", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("IP hosts offered"),
	  .helps = GK_T("The line registers, but the OLT keeps retrying settings for more internet connections than the module offers."),
	  .tech = GK_T("Adds IP host config data instances (ME 134) to the MIB the OLT uploads, up to 10; the module runs no interface on the added ones."),
	  .untested = true, .suggest = "me.ip_hosts",
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_UINT, .lo = 1u, .hi = 10u, .side = GKS_OLT,
	  .meaning = GK_T("How many IP host instances (ME 134) the module offers the OLT; empty = 1"),
	  .detail = GK_T("Some OLTs (ZTE) provision several internet connections on the ONT, one per IP host. The module offers one IP"
		  " host.\nFor extra hosts it responds to the operator as the selected device would. The router runs those"
		  " connections. The Connection page offers a host count when needed."),
	  .when = GK_T("the OLT provisions several IP hosts (ZTE) and refuses or retries ME 134 instances (assistant me.ip_hosts)"),
	  .verify = GK_T("get me:134; doc:olt_asked: no refusal of ME 134"),
	  .risk = GK_T("re-registration (an attempt); the added instances change the MIB the OLT uploads") },
	/* what omcid does with an OLT-pushed software image; applied inside the re-registration */
	{ .key = "gpon.onu.olt_fw_download", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "pretend|refuse", .def = "pretend|", .side = GKS_OLT,
	  .meaning = GK_T("What omcid does with a firmware image the OLT pushes: pretend (keep it in RAM, never install it, report it running) or refuse"),
	  .detail = GK_T("The module never installs firmware sent by the operator. It keeps the current firmware and settings.\nWith"
		  " \"Download and keep it\" (default), the module checks the download and keeps a copy in memory if space permits."
		  " You can download it from the Connection page. The image is never written to flash. When the OLT requests"
		  " activation, the module reports the new version to prevent another download.\nWith \"Refuse\", the module"
		  " reports failure and some OLTs repeatedly resend the image."),
	  .when = GK_T("the OLT keeps pushing a firmware image (doc:olt_requests sw_download)"),
	  .verify = GK_T("doc:olt_requests sw_download.mode"),
	  .risk = GK_T("refuse: some operators then send it again and again; pretend (the default) reports it running so the OLT stops. Neither"
		  " installs it") },
	{ .key = "gpon.onu.olt_fw_version", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .rescue = true, .stage = "olt", .label = GK_T("Firmware version to report"),
	  .helps = GK_T("The OLT repeatedly pushes the same firmware image to the module."),
	  .tech = GK_T("Sets the version the software image (ME 7) reports for the image the OLT last pushed, where the version read from the image is missing or wrong."),
	  .flags = GK_DECL | GK_OLT | GK_LUCI, .kind = GKF_IDENT, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The software version the module reports for the firmware the OLT last pushed (ME 7, 14 bytes); empty = the version read from the image"),
	  .detail = GK_T("When the operator sends firmware, the module reads the version from the image if possible and reports it to the"
		  " OLT as the operator's ONT would after installation. If the Connection page reports an unreadable version or the"
		  " version is wrong, enter the version shown by that firmware on the operator's ONT. This applies immediately to"
		  " the last image pushed by the OLT and to the next push.\nUse \"\\xHH\" for a byte you cannot type."),
	  .when = GK_T("the OLT pushed a firmware whose version the module could not read (doc:olt_requests sw_download.version_source null, version_why says why)"),
	  .verify = GK_T("doc:olt_requests sw_download.version_source owner; get me:7"),
	  .risk = GK_T("a version the OLT does not expect makes it push the firmware again") },
	/* what the module does with the power-saving mode the OLT sets in ME 336: the OLT reads its own setting back under both
	 * values, and what ME 336 advertises (its capability) is the model's under both; only what the driver is handed differs
	 * (omcid_me_equip.c, the one rule of both layouts). Live: a change tells the driver at once (never: mode 0; olt: the mode the
	 * OLT set, if any). The two parts of the detail are the two values' texts, in the order of arg: ONU Configuration ›
	 * Advanced shows them as the field's two choices */
	{ .key = "gpon.onu.power_saving", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .label = GK_T("Power saving"),
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "never|olt", .def = "|never", .side = GKS_OLT,
	  .meaning = GK_T("What the module does with the power-saving mode the OLT sets (ME 336 attribute 2): never (stays awake; the mode is stored and read back as written) or olt (the mode is used); empty = never"),
	  .detail = GK_T("Never (the default): the module stays awake, whatever the OLT requests." GK_PART
		  "Follow the OLT: the module uses the power-saving mode the OLT sets. Not yet tried on a line."),
	  .when = GK_T("the owner wants the module to doze or sleep as the OLT sets it; omcid's log says \"The OLT set power saving (mode N)\" at each Set of ME 336"),
	  .verify = GK_T("get me:336 (attribute 2: the OLT's mode, as written, unchanged by the switch); omcid's log says \"Power saving switched to\" at the Save & Apply, and each later Set of ME 336 names the value in force"),
	  .risk = GK_T("olt: the module dozes or sleeps when the OLT sets a mode (1 doze, 2 cyclic sleep, 4 watchful sleep) — not yet tried on a line; a module that does not wake when the OLT expects it can lose the line. never changes nothing the OLT reads") },
	{ .key = "gpon.onu.olt_image_sink", .trigger = "change", .effect = "live", .owner = "olt_image",
	  .reader = "omci-utils-ng/src/olt_image/olt_image.c",
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_SAFE, .hi = 200u, .side = GKS_MODULE,
	  .meaning = GK_T("Where each firmware the OLT pushes is sent while it arrives: tcp://HOST:PORT, tftp://HOST[:PORT][/NAME] or ftp://[USER:PASS@]HOST[:PORT][/PATH]; empty = not sent"),
	  .detail = GK_T("The module never installs firmware sent by the operator. It can stream images of any size to a computer without"
		  " holding the entire image in memory. Enter tcp://HOST:PORT for a listener such as nc -l PORT > image.bin,"
		  " tftp://HOST/NAME for a TFTP server accepting uploads or ftp://USER:PASS@HOST/DIR/ for an FTP server. The"
		  " computer must be listening before the push starts. The Connection page shows the last result. Leave empty"
		  " (default) to send nothing automatically. You can still fetch the firmware with ssh root@MODULE omng olt_image"
		  " follow --wait > image.bin."),
	  .when = GK_T("the owner wants a copy of every firmware the operator pushes, including ones larger than the module's memory"),
	  .verify = GK_T("doc:olt_requests sw_download.sink (state waiting, then sending / done; error says why)"),
	  .risk = GK_T("none on the line: the push is answered as before whatever happens to the copy; the target and any password are stored on the module") },
	{ .key = "gpon.onu.vendor_id", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 4u, .side = GKS_OLT,
	  .meaning = GK_T("The vendor id the OLT reads (ONU-G, 4 bytes); \\0 = a zero byte, \\xHH = any byte; empty = the module's own"),
	  .detail = GK_T("The maker code read by the OLT is the first 4 letters of the serial number on the operator's ONT. Examples"
		  " include HWTC (Huawei), ALCL (Nokia/Alcatel-Lucent) and ZTEG (ZTE). Disable this setting to send the model's"
		  " value.\nUse \"\\xHH\" for bytes you cannot type and \"\\0\" for trailing padding."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row vendor_id (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected; it also takes "
		  "part in choosing the device the module answers as") },
	{ .key = "gpon.onu.equipment_id", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 20u, .side = GKS_OLT,
	  .meaning = GK_T("The equipment id the OLT reads (ONU2-G, 20 bytes), in the identity grammar (\\0, \\xHH)"),
	  .detail = GK_T("Enter the model name from the sticker on the operator's ONT, for example HG8245H (up to 20 characters). The OLT"
		  " reads this name. Some OLTs serve only their own models. A recognised model also determines how the module"
		  " responds. Disable this setting to send the model's value.\nUse \"\\xHH\" for bytes you cannot type and \"\\0\""
		  " for trailing padding."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row equipment_id (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected; it also takes "
		  "part in choosing the device the module answers as") },
	{ .key = "gpon.onu.ont_version", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The hardware version the OLT reads (ONU-G version, 14 bytes), in the identity grammar (\\0, \\xHH)"),
	  .detail = GK_T("The OLT reads this hardware version. Find it under Device Information on the operator's ONT web page. Enter up"
		  " to 14 characters. Disable this setting to send the model's value.\nUse \"\\xHH\" for bytes you cannot type and"
		  " \"\\0\" for trailing padding."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row ont_version (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected") },
	{ .key = "gpon.onu.omcid_version", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The software version the OLT reads for image 0 (ME 7, 14 bytes), and for image 1 when omcid_version2 is empty; empty = the presented ONT model's, else omcid's own"),
	  .detail = GK_T("The OLT reads this software version. Some OLTs accept only versions from their own ONTs. Find \"Software"
		  " version\" on the operator's ONT web page (for example V5R019C10S125). Enter up to 14 characters. Disable this"
		  " setting to send the model's value.\nUse \"\\xHH\" for bytes you cannot type and \"\\0\" for trailing padding."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row sw_version_0 (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected") },
	{ .key = "gpon.onu.omcid_version2", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_IDENT, .lo = 1u, .hi = 14u, .side = GKS_OLT,
	  .meaning = GK_T("The software version the OLT reads for image 1 (ME 7, 14 bytes); empty = omcid_version, else the presented ONT model's"),
	  .detail = GK_T("Some operators check the second software image too. Enter the second version reported by the operator's ONT."
		  " Disable this setting to send the model's value.\nUse \"\\xHH\" for bytes you cannot type and \"\\0\" for"
		  " trailing padding."),
	  .when = GK_T("OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the "
		  "assistant reports id.olt_checks_identity"),
	  .verify = GK_T("get profile: the cells[] row sw_version_1 (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads"),
	  .risk = GK_T("re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected") },
	{ .key = "gpon.onu.persona", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI | GK_OLT, .kind = GKF_PERSONA, .lo = 1u, .side = GKS_OLT,
	  .meaning = GK_T("The stock ONT the module answers the OLT as: empty or auto = the device the vendor id and equipment id name (none named: the answers of the serial's maker), generic = no device (the serial maker's answers only), a device of the persona library (a shipped one, or an imported profile named x_…), or a custom profile of this unit (a section u_NAME: the model it is made on, with its values over that model's)"),
	  .detail = GK_T("Automatic chooses the model from the Vendor ID and Equipment ID, and the module answers the OLT as that"
		  " model does. Choose another only if the OLT refuses the module with the automatic choice.\nA model whose"
		  " IDs differ from the ones on this tab may itself be refused."),
	  .when = GK_T("the OLT refuses the module with the automatic choice (doc:olt_asked refusals, omci.reset_loop), or get profile: "
		  "base.identity_match is false"),
	  .verify = GK_T("get profile: base (name, by) and base.identity_match; doc:olt_asked refusals fall after the re-registration"),
	  .risk = GK_T("re-registration (an attempt); a device whose vendor id and equipment id are not the configured ones may make the OLT "
		  "refuse the module"),
	  .label = GK_T("The operator's ONT model") },
	{ .key = "gpon.onu.unit_cell", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_LUCI | GK_OLT, .kind = GKF_UCELL, .hi = 48u, .side = GKS_OLT,
	  .meaning = GK_T("The card identity of the operator's ONT, one value per item: CLASS.INSTANCE.ATTR=VALUE — a cardholder's (5) expected or actual equipment id (4, 5: 20 bytes) or a circuit pack's (6) serial number (3: 8 bytes), version (4: 14), vendor id (5: 4) or equipment id (9: 20), each coordinate at most once, VALUE in the identity grammar (\\0, \\xHH; a blank written \\x20). Shown to the OLT on that card wherever the model in force presents it, over the model's value; a card it does not present: set aside"),
	  .when = GK_T("the OLT reads the cards (ME 5 / ME 6: a Get or the MIB upload) and then refuses the module, and the operator's ONT's "
		  "card values are known"),
	  .verify = GK_T("omcid's log: \"The unit's own card values: K of N shown\" after the re-registration; doc:olt_asked shows the OLT going "
		  "on past the card reads"),
	  .risk = GK_T("re-registration (an attempt); the values are this unit's own and never leave it in an exported profile") },
	{ .key = "gpon.@profile.label", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_TEXT, .hi = 64u, .side = GKS_MODULE,
	  .report = "personal",
	  .meaning = GK_T("The custom profile's name as the pages show it (printable text, up to 64 characters); the OLT never reads it") },
	{ .key = "gpon.@profile.base", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PERSONA, .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("The model the custom profile is made on: auto (the model the vendor id and equipment id name), generic (no model) or a device of the persona library; never another custom profile") },
	{ .key = "gpon.@profile.cell", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PCELL, .hi = 32u, .side = GKS_OLT,
	  .report = "cell",
	  .meaning = GK_T("Values the OLT reads that replace the model's, one per item: COORD=VALUE, COORD a cell of the identity that is not set on the unit itself (257.3, 7.0.5), each at most once, VALUE in that cell's form (a blank written \\x20)") },
	{ .key = "gpon.@profile.class", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 32u, .arg = "class", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("Whether the model has a class, one per item: CLASS=absent or CLASS=present") },
	{ .key = "gpon.@profile.attr", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 32u, .arg = "attr", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("The access of one attribute as the model has it, one per item: CLASS.N=r, rw, absent or present") },
	{ .key = "gpon.@profile.answer", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 32u, .arg = "answer", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("Fixed answers, one per item: CLASS.ACTION[.INSTANCE][/MASK]=RESULT answers the OLT's matching request (/MASK: that attribute mask only) with RESULT before anything else, nothing carried out (0 = done)") },
	{ .key = "gpon.@profile.policy", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PPOLICY, .hi = 16u, .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("The answer policy and the settings that replace the model's, one per item: NAME=WORD, NAME a row of the answer policy (unknown_class, unsupported, card_identity, iop_mask, dying_gasp, …), each at most once, WORD one of its words or a number in its range") },
	{ .key = "gpon.@profile.fact", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .kind = GKF_PROW, .hi = 16u, .arg = "fact", .side = GKS_OLT,
	  .report = "diagnostic",
	  .meaning = GK_T("Evidence switches, one per item: +LAYER.KIND applies what the model or the family holds of a fact kind or a cell, not yet confirmed; -LAYER.KIND sets it aside; LAYER model or family, each pair at most once") },
	{ .key = "gpon.onu.omci_loid", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI | GK_SECRET, .judge = GKJ_CREDENTIAL, .kind = GKF_SAFE, .hi = 24u, .side = GKS_OLT,
	  .meaning = GK_T("The LOID (logical ONU id) for an OLT that authenticates by LOID: up to 24 letters, digits or . _ @ : + = % , / ^ -"),
	  .detail = GK_T("Some OLTs authenticate by Logical ONU ID (LOID) alone or alongside the SN. This is common with some operators in"
		  " Asia. Copy up to 24 characters from the operator's original ONT or provisioning data.\nThe module always sends"
		  " a configured LOID to the OLT. Leave empty if the operator authenticates by SN or PLOAM password."),
	  .when = GK_T("the OLT refuses the LOID: doc:olt_requests logical_id_check (assistant id.loid)"),
	  .verify = GK_T("doc:olt_requests logical_id_check reports success and services are set up (doc:service_map)"),
	  .risk = GK_T("counts as an attempt; a wrong LOID keeps the services from being set up") },
	{ .key = "gpon.onu.omci_lpwd", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI | GK_SECRET, .judge = GKJ_CREDENTIAL, .kind = GKF_SAFE, .hi = 12u, .side = GKS_OLT,
	  .meaning = GK_T("The LOID password: up to 12 letters, digits or . _ @ : + = % , / ^ -"),
	  .detail = GK_T("The LOID password (also called check code). Only used together with LOID authentication. Up to 12 characters."),
	  .when = GK_T("the OLT refuses the LOID and its password: doc:olt_requests logical_id_check (assistant id.loid)"),
	  .verify = GK_T("doc:olt_requests logical_id_check reports success"),
	  .risk = GK_T("counts as an attempt; a wrong password keeps the services from being set up") },
	{ .key = "gpon.onu.omci_log_level", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_UINT, .hi = 4u, .def = "|3", .side = GKS_MODULE,
	  .meaning = GK_T("omcid's log level: 0 everything, 1 details, 2 warnings and errors, 3 errors only (the default), 4 off"),
	  .detail = GK_T("Detail of the OMCI log: 0 = everything, 3 = errors only (the default), 4 = off. Lower levels fill the log"
		  " in RAM; use 0-1 only while troubleshooting."),
	  .when = GK_T("omcid's own messages are needed to explain a fault (3, the default, logs errors only); the owner sets it on the "
		  "LuCI PON Logger page, card OMCI log (Expert mode)"),
	  .verify = GK_T("doc:omcid log.level; get file:/tmp/log/omcid_debug"),
	  .risk = GK_T("0-1 fill the log in RAM fast: set 3 again after the trouble-shooting") },
	{ .key = "gpon.onu.omci_log_to_console", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = omcid's log also goes to the serial console"),
	  .detail = GK_T("Sends the OMCI log (the GPON service's) to the serial console instead of /tmp/log/omcid_debug. Without a"
		  " serial console the log stays in /tmp/log/omcid_debug and the system log."),
	  .when = GK_T("only with a serial console attached, to read omcid's log there; the owner sets it on the LuCI PON Logger page, card "
		  "OMCI log (shown while the serial console is on)"),
	  .verify = GK_T("doc:omcid log.target"),
	  .risk = GK_T("1 sends the log to the console and none to the file: set 0 or remove the option to undo") },
	/* the boot's recovery window: the PON line held down after the boot's first omcid start (config_onu/co_hold.h) */
	{ .key = "gpon.onu.failsafe_delay", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = "owrt:package/gpon/gpon-stack-config/files/etc/init.d/omcid.sh",
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_UINT, .hi = 3600u, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("Seconds the PON line stays down after a start while the LAN, SSH and the web interface work (a recovery window; at least 5)"),
	  .detail = GK_T("The module stays off the operator's network for this many seconds after boot. Use this time to undo a setting on"
		  " this page that caused the OLT to reject or disconnect the module.\nApplies from the next boot."),
	  .when = GK_T("a setting may make the OLT reject or disconnect the module, and a window to undo it at boot is wanted"),
	  .verify = GK_T("get uci:gpon.onu.failsafe_delay; it applies from the next boot"),
	  .risk = GK_T("the module stays off the operator's network for that long after every boot") },
	{ .key = "gpon.onu.omci_record", .trigger = "change", .effect = "live", .owner = "omcid", .reader = "omci-utils-ng/src/omcid/omcid_main.c",
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "0|1|no|yes|off|on|false|true|disabled|enabled", .def = "|1|yes|on|true|enabled", .side = GKS_MODULE,
	  .meaning = GK_T("Keep the recent OMCI messages in memory (on by default); 0, no, off, false or disabled = off"),
	  .detail = GK_T("The 128 KiB log in RAM stores every message exchanged with the OLT in full, with a timestamp. It is lost at"
		  " reboot. The Connection and MIB pages read it.\nReports and recordings \"for sharing\" always omit the serial"
		  " number, LOID and passwords. Without consent to personal data, reports also mask identity and address values"
		  " while preserving the service structure."),
	  .when = GK_T("an OMCI exchange must be read (trace rc 7 = the recording is off); the owner sets it on the LuCI PON Logger page, "
		  "card OMCI log (Expert mode)"),
	  .verify = GK_T("omng agent trace --last 10 answers"),
	  .risk = GK_T("128 KiB of RAM while on") },
	/* config_onu reconciles network.mgmt on every apply + at boot; netifd applies it */
	{ .key = "gpon.onu.mgmt_vlan", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .rescue = true, .stage = "service", .label = GK_T("Management VLAN"),
	  .helps = GK_T("The line is registered, but no service starts until the module itself has an address on a management VLAN."),
	  .tech = GK_T("Terminates the given VLAN on the module with a DHCP client of its own, apart from the router's traffic."),
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_ROUTER, .kind = GKF_MGMT, .side = GKS_OLT,
	  .meaning = GK_T("The management VLAN the module terminates itself (1-4094, an interface with a DHCP client); empty = none"),
	  .detail = GK_T("Some operators require the module to have an address on a separate management VLAN before providing internet"
		  " access. Enter the management VLAN here. Do not enter the internet VLAN. The module requests its own address"
		  " without affecting router traffic.\nChanges under Network › Interfaces are reverted. Leave empty to disable this"
		  " setting."),
	  .when = GK_T("the operator grants internet only once the module has an address on its management VLAN (assistant mgmt.*; inspect -- "
		  "mgmt_probe --json)"),
	  .verify = GK_T("inspect -- mgmt_probe --json reads working; doc:service_map the management service"),
	  .risk = GK_T("it creates a host-side interface (also=): a wrong VLAN can take traffic away from the router; use --heartbeat"),
	  .also = GK_T("config_onu creates the network interface mgmt (device @host, a DHCP client, firewall zone wan); "
		  "clearing the option removes it") },
	{ .key = "sfp_eeprom.default.allow_host_boot_env", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFP,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the router may change the module's boot settings through the EEPROM"),
	  .detail = GK_T("The host router can send commands through the module's EEPROM (time of day, serial console). Some also change"
		  " how the module boots.\n\"Off\" (default) blocks and logs boot changes but allows other commands. \"On\" allows"
		  " boot changes too."),
	  .when = GK_T("doc:sfp_i2c env.refused grows: the router sent a time-of-day or serial-console command whose boot loader change "
		  "was refused, and the owner wants it applied"),
	  .verify = GK_T("doc:sfp_i2c policy.allow_host_boot_env; env.refused stops growing"),
	  .risk = GK_T("on: the router can change the boot loader's asc0 / preboot; a console on the SFP pins makes some routers drop the "
		  "port (gpon.onu.asc)") },
	/* the SFF-8472 A0h vendor fields the HOST reads (the host reads A0h when the module is plugged in) */
	{ .key = "sfp_eeprom.default.a0_vendor_name", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .side = GKS_ROUTER,
	  .meaning = GK_T("The SFP vendor name the router reads (EEPROM A0h, up to 16 printable characters, not starting with a space); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by vendor name (doc:sfp_i2c identity.vendor) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.vendor; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_oui", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 1u, .side = GKS_ROUTER,
	  .meaning = GK_T("The vendor's IEEE company id the router reads (three hex bytes, e.g. 00:E0:4C); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by vendor OUI (doc:sfp_i2c identity.vendor_oui) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.vendor_oui; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_pn", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 2u, .side = GKS_ROUTER,
	  .meaning = GK_T("The part number the router reads (up to 16 printable characters); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by part number (doc:sfp_i2c identity.part_number) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.part_number; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_rev", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 3u, .side = GKS_ROUTER,
	  .meaning = GK_T("The part revision the router reads (up to 4 printable characters); empty = keep the module's"),
	  .when = GK_T("the router accepts or sets up SFP modules by part revision (doc:sfp_i2c identity.revision) and treats this one "
		  "wrongly"),
	  .verify = GK_T("doc:sfp_i2c identity.revision; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_vendor_sn", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 4u, .side = GKS_ROUTER,
	  .meaning = GK_T("The module serial number the router reads (up to 16 printable characters); empty = keep the module's"),
	  .when = GK_T("the router keys a setting to the module's SFP serial (doc:sfp_i2c identity.vendor_sn), e.g. a replaced module"),
	  .verify = GK_T("doc:sfp_i2c identity.vendor_sn; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	{ .key = "sfp_eeprom.default.a0_date_code", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPIMG,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0, .lo = 5u, .side = GKS_ROUTER,
	  .meaning = GK_T("The manufacturing date code the router reads: YYMMDD and an optional 1-2 character lot code; empty = keep the module's"),
	  .when = GK_T("the owner's preference; no symptom (doc:sfp_i2c identity.date_code)"),
	  .verify = GK_T("doc:sfp_i2c identity.date_code; host_reads.a0 shows the router read A0h again"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own "
		  "EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting "
		  "change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) "
		  "to undo") },
	/* A0h byte 12 — the same SIGHUP re-derives it */
	{ .key = "sfp_eeprom.default.a0_br_nominal", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .rescue = true, .stage = "router", .label = GK_T("Speed shown to the router"),
	  .helps = GK_T("The router links at 1 Gbit/s on a 2.5 Gbit/s port."),
	  .tech = GK_T("Sets the nominal bit rate of EEPROM page A0h (byte 12, in units of 100 Mbit/s), which a router may trust to choose its link speed."),
	  .untested = true,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_BR, .side = GKS_ROUTER,
	  .meaning = GK_T("The bit rate the module tells the router (A0h byte 12, units of 100 Mbit/s): 1-255, factory (the stored value) or empty (follow the host lane: the stored value when gpon.onu.host_link is 1g, else 2.5 Gbit/s); where the board's own EEPROM chip answers A0h, a number or factory is written into that chip while sfp_eeprom.default.chip_write is 1, and empty leaves it"),
	  .detail = GK_T("The module reports a nominal bit rate to the router (EEPROM page A0h, in units of 100 Mbit/s). Factory data"
		  " reports 1.2 Gbit/s although the module runs at 2.5 Gbit/s. A router using that value links at 1"
		  " Gbit/s.\nAutomatic (empty, the default) reports 2.5 Gbit/s unless \"Link speed to the router\" is 1"
		  " Gbit/s.\nChoose Factory to restore the factory value if the link fails after a change.\nWhere the board's own"
		  " EEPROM chip answers the router (Zyxel PMG3000-D20B and Nokia boards), a number is written only if \"Store these"
		  " values in the module's chip\" is enabled. Automatic leaves the chip unchanged. Not yet tried on such a board."
		  " The router gets the new value at the module's next power-on or when it reads the module again."),
	  .when = GK_T("the router links at 1 Gbit/s on a 2.5 Gbit/s port because it trusts the EEPROM's nominal rate (on a board whose own "
		  "chip answers A0h: doc:sfp_i2c chip_write.supported true)"),
	  .verify = GK_T("doc:sfp_i2c host_reads.a0 shows the router read A0h again; the router's own link speed; on a chip board "
		  "doc:sfp_i2c chip_write.state ok"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, restart its SFP port, or the module's next power-on); "
		  "if it then does not link, restore the factory value; on a board's own chip a number is a lasting write of that chip (and "
		  "on the Zyxel of the U-Boot environment's copy of it), undone by factory") },
	/* the module's link to the router: the lane of LAN port 0 (src/common/omng_host_lane.h, its one home). Read by the boot's lan
	 * step (boot/cb_steps.c), by every Save & Apply (co_knobs.c co_knob_host_link: the lane programmed again when it differs) and
	 * by the EEPROM monitor (sfp_i2c.c sfp_br_host_link: A0h byte 12 while a0_br_nominal is empty) */
	{ .key = "gpon.onu.host_link", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "router", .label = GK_T("Link speed to the router"),
	  .helps = GK_T("The link to the router does not come up, or comes up at the wrong speed."),
	  .tech = GK_T("Automatic follows the router: the module tries 2.5 Gbit/s and 1 Gbit/s until the link holds. A fixed speed ends that search and is also the speed the module shows the router in its EEPROM."),
	  .untested = true,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_HOST, .kind = GKF_ENUM, .arg = "auto|1g|2g5", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("The lane of the module's link to the router (LAN port 0): auto (or empty, the default) = the module tries 2.5 Gbit/s and 1 Gbit/s until the link holds; 1g = 1 Gbit/s only (1000BASE-X, or SGMII when the router sends SGMII pages); 2g5 = 2.5 Gbit/s only (2500BASE-X); applied at once (the lane taken down and brought up again), and the EEPROM's nominal bit rate follows it while sfp_eeprom.default.a0_br_nominal is empty (1g: the stored value, else 2.5 Gbit/s)"),
	  .detail = GK_T("Automatic suits nearly every router. Choose a speed only when the link does not hold or settles at the wrong one.\nThe router must run the same speed. A router that takes the speed from the module reads it when it starts: restart the router after the change, or set the speed on the router's port.\nThe change is a trial: if you do not keep it, because the module cannot be reached any more, it goes back by itself."),
	  .when = GK_T("the router's link to the module does not come up or settles at the wrong speed (get file:/proc/driver/onu/host_lane: in_sync, speed)"),
	  .verify = GK_T("get file:/proc/driver/onu/host_lane: speed as chosen, in_sync yes; the router's link speed; then confirm over the new link"),
	  .risk = GK_T("a speed the router does not run cuts the module off: the trial reverts at its deadline unless confirmed over the new link (no verdict keeps it)"),
	  .also = GK_T("the EEPROM's nominal bit rate (A0h byte 12) while sfp_eeprom.default.a0_br_nominal is empty: once the lane changed, config_onu asks the EEPROM monitor to read the choice again (co_knobs.c co_knob_host_link, sfp_daemon.c br_live)") },
	/* A0h byte 93 — the same SIGHUP re-derives it (sfp_daemon.c eo_live; sfp_img.h SFP-EO) */
	{ .key = "sfp_eeprom.default.a0_enh_options", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .rescue = true, .stage = "router", .label = GK_T("Status signals shown to the router"),
	  .helps = GK_T("The router intermittently drops its link to the module on its own."),
	  .tech = GK_T("Sets the enhanced options of EEPROM page A0h (byte 93), which tell a router whose SFP cage lacks the TX fault and loss of signal pins to poll those states in page A2h instead."),
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_A0BYTE, .side = GKS_ROUTER,
	  .meaning = GK_T("The enhanced options byte the module tells the router (A0h byte 93: bit 6 soft TX disable, bit 5 soft TX fault, bit 4 soft loss of signal): 0-255 or 0x00-0xff, factory or empty (the module's stored value); emulated EEPROM only"),
	  .detail = GK_T("The enhanced option flags (EEPROM page A0h, byte 93) tell the router which signals it can read over I2C. Bit 6"
		  " covers TX disable, bit 5 TX fault and bit 4 loss of signal. A router without the corresponding SFP pin polls"
		  " over I2C. A failed read can appear as a fault and bring the link down.\nClearing a bit hides that state from"
		  " routers without the pin. Routers with the pin are unaffected.\nFactory (empty, the default) uses the factory"
		  " value, for example 0xE0 (bits 7, 6 and 5).\nThis setting has no effect if the board's own EEPROM chip responds"
		  " to the router."),
	  .when = GK_T("a router without the TX fault / loss of signal pins takes the module's link down at random (its log: module "
		  "transmit fault indicated) while doc:sfp_i2c a2_110.tx_fault reads false"),
	  .verify = GK_T("doc:sfp_i2c enh_options; host_reads.a0 shows the router read A0h again; the router stops polling A2h 110"),
	  .risk = GK_T("the router reads it only at its next read of the module (re-plug, or restart its SFP port); a router without the "
		  "pins no longer sees a real TX fault or loss of signal whose bit is cleared") },
	/* the SDK's EEPROM write protection, put into (or lifted from) the driver at the same SIGHUP */
	{ .key = "sfp_eeprom.default.write_protect", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the router cannot change what the module tells it (EEPROM write protection)"),
	  .detail = GK_T("Protection prevents the router from changing the identity and settings it reads from the module's EEPROM. The"
		  " router can still use the user area and switch the laser off. The original firmware leaves protection off."),
	  .when = GK_T("a router writes into the EEPROM and changes the identity or settings it reads back"),
	  .verify = GK_T("doc:sfp_i2c"),
	  .risk = GK_T("the router reads the new value only at its next read of the module (re-plug, or restart its SFP port)") },
	{ .key = "sfp_eeprom.default.a0_source", .trigger = "change", .effect = "live", .owner = "sfp_i2c", .reader = GK_SFPI2C,
	  .rescue = true, .stage = "router", .label = GK_T("Identity source"),
	  .helps = GK_T("The router does not recognise the module, or reads the wrong identity from it."),
	  .tech = GK_T("Chooses what answers the router at EEPROM page A0h, the board's own EEPROM chip or the emulated one, instead of the choice made at boot."),
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "auto|chip|emulated", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("Who answers the router at EEPROM page A0h (the module's identity): auto (or empty) = what answers on the router's I2C bus at start decides, chip = the module's own EEPROM chip (the emulated A0h off; ignored when nothing else answers there), emulated = the emulated A0h (ignored beside a chip holding valid module data); applied at once"),
	  .detail = GK_T("With Automatic (the default), the module checks A0h at boot before responding on the router's I2C bus. The"
		  " router reads the identity from a responding chip unless it is blank (every byte 0xFF). If the chip is blank or"
		  " absent, the emulated EEPROM responds. If the check is inconclusive, emulation waits for the router's first read"
		  " and responds only if no other device does.\n\"The module's own EEPROM chip\" disables the emulated identity, so"
		  " the router no longer receives the fields above. If nothing else responds at A0h, this choice is ignored so the"
		  " router still receives an identity.\n\"Emulated\" supplies the emulated identity. To prevent simultaneous"
		  " responses, the module ignores this choice if a chip holds valid module data."),
	  .when = GK_T("the board has an EEPROM chip of its own and the router should (or should not) read the identity from it"),
	  .verify = GK_T("doc:sfp_i2c"),
	  .risk = GK_T("the router reads the identity only at its next read of the module (re-plug, or restart its SFP port)") },
	/* the LCT port omcid's LCT ME sits on (-gN from network.lct.device, else .ifname) */
	{ .key = "network.lct.device", .trigger = "change", .effect = "reregister", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL, .kind = GKF_ENUM, .arg = "lct0|lct1|lct2|lct3|lct8", .side = GKS_OLT,
	  .meaning = GK_T("The LAN port of the local management interface (LCT); omcid puts the LCT ME on it"),
	  .when = GK_T("the LCT should be on another LAN port, or no LCT device is set (doc:omcid lct.device null)"),
	  .verify = GK_T("doc:omcid lct.device, lct.port; status reach.interfaces[]"),
	  .risk = GK_T("re-registration (an attempt: omcid moves the LCT ME); a device netifd does not have cuts LuCI, SSH and this API "
		  "on the LAN: use --heartbeat") },
	/* ==== everything else (not in LuCI's declaration: the page's texts for these are its own) ==== */
	/* the a0_* vendor fields above written into the board's OWN EEPROM chip, where that chip answers the router at A0h — only
	 * with this switch; read by the EEPROM monitor at the same SIGHUP (sfp_daemon.c a0v_live -> sfp_chipw.c) and at every start
	 * (an unfinished write is completed only while it is 1). The switch of ONU Configuration › Module EEPROM, shown only on a
	 * board whose chip can be written; the page draws no apply text of its own for it (no GK_DECL) */
	{ .key = "sfp_eeprom.default.chip_write", .trigger = "change", .effect = "live", .owner = "sfp_i2c",
	  .reader = "omci-utils-ng/src/sfp_i2c/sfp_chipw.c",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the a0_* vendor fields are written into the board's own EEPROM chip where it answers the router at A0h; 0 or empty = never"),
	  .detail = GK_T("If the board's own EEPROM chip responds to the router at A0h, the router only receives vendor fields written to"
		  " that chip. When enabled, Save & Apply writes the six vendor fields and both checksums. It also writes the bit"
		  " rate if \"Speed shown to the router\" contains a number. No other fields change. The module keeps the original"
		  " chip contents. After a power loss, it completes any interrupted write at the next boot. On the Zyxel"
		  " PMG3000-D20B the boot loader reloads the chip from the U-Boot environment at every power-on. The module updates"
		  " that copy first so the values persist."),
	  .when = GK_T("the router should read other vendor fields from the board's own chip (doc:sfp_i2c chip_write.supported)"),
	  .verify = GK_T("doc:sfp_i2c chip_write.state, .reason"),
	  .risk = GK_T("a lasting change of the chip; its first content stays in /etc/omci-ng/chip_a0.original. Where the boot loader "
		  "copies the chip from the U-Boot environment at every power-on (the Zyxel: eeproma0_1 / eeproma0_2), that copy is "
		  "written first and its first content kept in /etc/omci-ng/chip_a0.env_original. The environment there has a single "
		  "copy: a power cut inside that write (under a second) loses it, the boot loader falls back to its built-in settings, "
		  "which do not know this firmware's layout, and the module stops at the boot loader's prompt (the serial console and "
		  "the recovery lines are the way back) — do not cut the power while it saves. A trial's revert "
		  "writes the chip again only with each restored a0_* value set and this switch still 1: an emptied field, or the switch "
		  "back to 0, leaves the chip as written; run -- sfp_i2c --chip-test checks the write path (one unused byte, put back)") },
	{ .key = "gpon.onu.nSerial", .trigger = "change", .effect = "reregister", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_CREDENTIAL, .kind = GKF_SERIAL, .side = GKS_OLT,
	  .meaning = GK_T("The GPON serial number the module registers with: 4 letters and 8 hex digits (HWTC1234ABCD) or 16 hex digits"),
	  .detail = GK_T("Disconnect the operator's ONT first. Two devices with the same serial number on one fibre conflict.\nThe OLT"
		  " uses this number to identify the module. Copy it from the ONT label as 4 letters and 8 hex digits"
		  " (HWTC1234ABCD) or in the 16-digit form (485754431234ABCD), converted automatically.\nLeave empty to keep the"
		  " stored serial number. A serial number written by the router overrides this setting."),
	  .when = GK_T("stuck in O3 with no ONU-ID (events --kinds ploam,ploam_msg: O3, no Assign_ONU-ID; assistant reg.no_id / id.serial): the OLT does not know this serial"),
	  .verify = GK_T("events --kinds ploam reaches O5"),
	  .risk = GK_T("counts as an attempt; two ONUs with the same serial on one OLT collide, and an OLT may disable the serial (O7)") },
	{ .key = "gpon.onu.ploam_password", .trigger = "change", .effect = "reregister", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI | GK_SECRET, .judge = GKJ_CREDENTIAL, .kind = GKF_PLOAM, .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM password the module registers with (10 bytes): as text (up to 10 printable characters) or as hex (20 hex digits), per ploam_password_fmt"),
	  .detail = GK_T("The registration password (also called SLID or registration ID) some operators check when the module"
		  " connects. Enter it as the operator supplied it; the line under the field shows the 10 bytes sent.\nA"
		  " password the router writes into the module replaces this setting." GK_PART
		  "No password from the operator: leave it empty, and the module sends ten zero bytes. Some OLTs expect ten"
		  " \"0\" characters (0x30, the module's factory value) or ten spaces (0x20) instead: if registration fails"
		  " with an empty password, try those."),
	  .when = GK_T("Request_Password followed by Deactivate_ONU-ID or Disable_Serial_Number (events --kinds ploam_msg; assistant "
		  "id.password)"),
	  .verify = GK_T("events --kinds ploam_msg: no Deactivate after Request_Password; the line reaches O5"),
	  .risk = GK_T("counts as an attempt; a wrong password keeps the line out of O5. With no password from the operator an empty value "
		  "sends ten 0x00 bytes; some OLTs expect ten '0' characters or ten spaces instead") },
	{ .key = "gpon.onu.ploam_password_fmt", .trigger = "change", .effect = "reregister", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_DECL | GK_LUCI, .kind = GKF_ENUM, .arg = "text|hex", .side = GKS_OLT,
	  .meaning = GK_T("How ploam_password is written: text (or empty) or hex"),
	  .detail = GK_T("Use Text for up to 10 characters as typed. Shorter passwords are padded with zero bytes.\nUse Hex for passwords"
		  " supplied in hex or containing bytes you cannot type. Enter 20 hex digits. Shorter values prefixed with 0x (for"
		  " example 0x1234) are padded with zeros.\nSwitching formats preserves the same bytes. The line below the password"
		  " shows the 10 bytes sent."),
	  .when = GK_T("the password the operator gave is in the other notation (text, or the 10 bytes as 20 hex digits)"),
	  .verify = GK_T("as for gpon.onu.ploam_password: the line reaches O5"),
	  .risk = GK_T("changing the format alone changes the bytes sent: convert the password in the same change") },
	{ .key = "network.lct.ifname", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_TEXT, .hi = 64u, .side = GKS_ROUTER,
	  .meaning = GK_T("The older name of network.lct.device (a configuration from another firmware): read only when device is absent, its first word"),
	  .when = GK_T("none on this image: read only while network.lct.device is absent (a configuration from another firmware)"),
	  .verify = GK_T("doc:omcid lct.device"),
	  .risk = GK_T("as network.lct.device while device is absent: a wrong port cuts LuCI and SSH on the LAN") },
	{ .key = "gpon.onu.uvlan", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_ROUTER, .kind = GKF_UVLAN, .side = GKS_ROUTER,
	  .meaning = GK_T("The VLAN the router's untagged frames are sent on to the operator (0-4094), or u (they pass untagged): the service on that VLAN reaches the router untagged, the owner's choice; empty = as the OLT set up the router's port (the module never picks one)"),
	  .detail = GK_T("The module adds this VLAN tag to untagged frames from the router towards the operator and removes it on"
		  " return.\nLeave empty for automatic selection. The module keeps the operator's rule if it reaches a service."
		  " Otherwise it finds the VLAN itself. The Connection page shows which VLAN is used.\nEnter a value to override"
		  " it, or \"u\" to forward frames untagged."),
	  .when = GK_T("services are set up but the router's untagged frames go nowhere or to the wrong service (doc:service_map untagged, "
		  "services[].delivery)"),
	  .verify = GK_T("doc:service_map services[].delivery; state services.list delivered"),
	  .risk = GK_T("a wrong value can cut the router's internet and this API's host link: use --heartbeat") },
	{ .key = "gpon.onu.tvlan", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .stage = "service", .label = GK_T("VLAN translation"),
	  .helps = GK_T("A service is set up, but nothing it sends reaches the OLT."),
	  .tech = GK_T("Re-marks the service's upstream 802.1p priority (router:operator@priority) to one for which the OLT's 802.1p mapper (ME 130) has a GEM port."),
	  .untested = true, .suggest = "svc.pbit_gap",
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_ROUTER, .kind = GKF_TVLAN, .side = GKS_ROUTER,
	  .meaning = GK_T("VLAN translation pairs router:operator, comma separated, e.g. 2:41,3:43,4:u,5:44@5,x:46 (VLAN 0-4094, operator side also u, @0-8 a priority; at most 16 pairs); a pair R:V is the owner's choice for the service on operator VLAN V: the router gets it on VLAN R (V:V = tagged as the operator sends it); S.V:V = the router gets it double-tagged, inside outer VLAN S (1-4094); R:V.R = the router sends and gets VLAN R (1-4094) alone and the module carries it inside operator VLAN V, adding V towards the operator and removing it towards the router; u:V.R = the router sends and gets untagged frames and the module carries them as VLAN R (1-4094) inside operator VLAN V, adding both towards the operator and removing both towards the router (one per router port, not with uvlan); x:V = the service on operator VLAN V is not delivered"),
	  .detail = GK_T("Enter up to 16 comma-separated \"router:operator\" VLAN pairs. Use VLAN 0-4094, \"u\" for untagged, \"@0-7\" for"
		  " priority, \"@8\" for the router's priority and \"x:V\" to block delivery of operator VLAN V to the router.\nFor"
		  " example, 2:41,3:43,4:u,5:44@5,x:46 maps router VLAN 2 to operator VLAN 41, 3 to 43, 4 to untagged and 5 to 44"
		  " with 802.1p priority 5. Operator VLAN 46 is blocked towards the router.\nWith \"S.V:V\" (for example"
		  " 200.41:41), the router sends and receives double-tagged frames with operator VLAN V inside VLAN S (TPID"
		  " 0x8100). The module removes VLAN S towards the operator.\nUse \"R:V.R\" (for example 100:1001.100) if the"
		  " operator requires VLAN R inside VLAN V and the router cannot double-tag. The router sends and receives VLAN R"
		  " alone. The module adds outer VLAN V (TPID 0x8100) towards the operator and removes it towards the router. A"
		  " router that double-tags needs no such pair.\nUse \"u:V.R\" (for example u:1001.100) for an untagged router"
		  " port. The module adds VLAN V with VLAN R inside (TPID 0x8100, priority 0) towards the operator and removes both"
		  " towards the router. Use only one such pair per router port. Do not combine it with a PVID.\nUntagged frames"
		  " from the router pass unchanged unless a PVID or a u:V.R pair is set."),
	  .when = GK_T("the router uses its own VLANs for services the OLT carries on others, or a service the router does not use should not reach it (doc:service_map services[].delivery, router.vid)"),
	  .verify = GK_T("doc:service_map services[].delivery; state services.list delivered"),
	  .risk = GK_T("a wrong pair can cut the router's internet and this API's host link: use --heartbeat") },
	/* the TV's delivery at the router's port — omcid's TV arm of R7 (omcid_place.h), live like uvlan / tvlan */
	{ .key = "gpon.onu.mc_vlan", .trigger = "change", .effect = "live", .owner = "omcid", .reader = GK_OMC,
	  .flags = GK_DECL | GK_LUCI, .judge = GKJ_TV, .kind = GKF_MCVLAN, .side = GKS_ROUTER,
	  .meaning = GK_T("How the router gets the TV (multicast): u = untagged, 0-4094 = on that VLAN (its channel requests go back to the OLT as it expects them), x = not delivered (the router's channel requests are not passed on); empty = as the OLT set it up"),
	  .when = GK_T("TV is set up (doc:tv services[]) but channels do not play and the router expects TV on another VLAN or untagged, or the router should not get the TV at all"),
	  .verify = GK_T("doc:tv watching.channels and their traffic after the change: the trial's verdict does not watch the TV"),
	  .risk = GK_T("the router's TV stops if it expects the delivery it had") },
	{ .key = "gpon.onu.vlandebug", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = config_onu and the monitor log the commands they run"),
	  .detail = GK_T("For troubleshooting, log the settings service's commands and failures in Status › System Log on every run. The"
		  " log also includes the GPON monitor's commands during its first five rounds after start-up. Leave off otherwise."),
	  .when = GK_T("the commands a Save & Apply or the monitor runs, and their failures, must be read (inspect -- logread)"),
	  .verify = GK_T("inspect -- logread -e config_onu"),
	  .risk = GK_T("more lines in the RAM system log only") },
	/* G · the driver knobs: config_onu's driver-knob phase, ONE owner, at boot and at every Save & Apply (co_knobs.c) */
	{ .key = "gpon.onu.disable_rx_los_status", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .arg = "1", .def = "1", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the LAN link stays up whatever the fibre does (the shipped default); remove the option to report loss of signal to the router (never 0)"),
	  .detail = GK_T("\"On\" (default) reports a signal to the router even without fibre, keeping the LAN link and this page"
		  " accessible.\n\"Off\" reports loss of signal when the fibre is down, as in the original firmware. Many routers"
		  " then disable the port.\nApplied immediately on Save & Apply."),
	  .when = GK_T("the router should drop its port while the fibre is down (a failover set-up); registration never needs it"),
	  .verify = GK_T("doc:sfp_i2c a2_110.rx_los follows the fibre"),
	  .risk = GK_T("removing it makes RX_LOS follow the fibre: many routers then drop the port, and this API's host link, while the fibre "
		  "is down; use --heartbeat") },
	{ .key = "gpon.onu.ignore_rx_loss", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "registered", .label = GK_T("Ignore PLOAM receive losses"),
	  .helps = GK_T("The line drops briefly and repeatedly, while the system log reports lost PLOAM messages."),
	  .tech = GK_T("Makes the driver ignore events of lost PLOAM messages instead of restarting the link."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = the driver ignores short PLOAM receive losses"),
	  .detail = GK_T("The driver ignores \"PLOAM Rx - message lost\" events instead of restarting the link. Enable only if the system"
		  " log shows this message during brief disconnections. Disable again if the disconnections continue."),
	  .when = GK_T("only when inspect -- the system log has 'PLOAM Rx - message lost' lines together with short drops (doc:drops)"),
	  .verify = GK_T("doc:drops: no new records; state pon.o5_losses stays"),
	  .risk = GK_T("a real loss of the PLOAM channel no longer restarts the link") },
	{ .key = "gpon.onu.o1_watchdog", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "registered", .label = GK_T("Reboot when light is present but unsynchronised"),
	  .helps = GK_T("Light is present, but the module does not start registering until it is restarted."),
	  .tech = GK_T("Reboots the module after about 2 minutes in O1 (no downstream synchronisation) while light is present."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when light is present but the ONU stays in O1 for about 2 minutes"),
	  .detail = GK_T("Arms the ONU driver's \"stuck in O1\" watchdog; only calibrated modules can arm it. It triggers after about 2"
		  " minutes in O1 (initial) with light present but no synchronisation with the OLT's downstream signal. The module"
		  " logs \"Reboot forced due GTC stuck in O1\" and reboots cleanly.\nThe watchdog does not trigger without light or"
		  " during registration or operation (O2-O5).\nOff by default. If the cause persists, such as a degraded or"
		  " incompatible fibre signal, the module reboots every few minutes. Applied immediately on Save & Apply."),
	  .when = GK_T("the line sits in O1 with light present (state pon.los false) and only a reboot recovers it"),
	  .verify = GK_T("get doc:boot / get env:rebootcause after a trip"),
	  .risk = GK_T("if the cause persists the module reboots every few minutes") },
	{ .key = "gpon.onu.lan_watchdog", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "router", .label = GK_T("Reboot when LAN upstream is stuck"),
	  .helps = GK_T("Traffic from the router stops after receive errors, and only a restart brings it back."),
	  .tech = GK_T("Reboots the module once when the driver finds the LAN upstream path stuck after receive errors."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when the driver finds the LAN upstream path stuck; 0 = only log it"),
	  .detail = GK_T("The module always monitors the LAN port. If upstream traffic stops immediately after receive errors, the log"
		  " shows \"LAN upstream traffic stuck!\"\nWith \"Off\" (default), it only logs the event, at most once a"
		  " minute.\nWith \"On\", it also reboots once. A burst of bad frames followed by one quiet second can trigger the"
		  " check. A reboot would then interrupt a working link. The original firmware froze until the hardware watchdog"
		  " reset it. Applied immediately on Save & Apply."),
	  .when = GK_T("the LAN upstream stops passing frames after receive errors and only a reboot recovers it"),
	  .verify = GK_T("get doc:boot / get env:rebootcause after a trip"),
	  .risk = GK_T("it can trip on a burst of bad frames followed by one quiet second: a reboot then takes a working link down") },
	{ .key = "gpon.onu.lan_policer", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "0|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = police what the LAN sends to the module itself at lan_policer_cir / lan_policer_cbs"),
	  .detail = GK_T("Limits traffic from the LAN to the module itself (this web page and SSH). The router's internet traffic is"
		  " unaffected. The original firmware's limit of about 1,000 frames per second can stall pages.\n\"Off\" (default)"
		  " sets no limit.\n\"On\" applies the two values below.\nApplied immediately on Save & Apply."),
	  .when = GK_T("the router floods the module's own address (its pages, SSH)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/lan_exc_policer reads the rate,burst pair, or off"),
	  .risk = GK_T("on: the module's own pages and SSH can stall under load; the router's internet traffic never takes this path") },
	{ .key = "gpon.onu.lan_policer_cir", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 3u, .hi = 312500000u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LAN policer's committed rate in the meter's units; empty = 8000000"),
	  .detail = GK_T("The sustained rate of the limit, in the packet engine's own unit (not bit/s). Empty = 8000000, the original"
		  " firmware's value (about 1,000 frames per second whatever their size); higher lets more through. From 3 to"
		  " 312500000."),
	  .when = GK_T("lan_policer is on and the module's pages or SSH stall under the limit (raise it), or the router still floods them "
		  "(lower it)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/lan_exc_policer"),
	  .risk = GK_T("only while lan_policer is 1; the packet engine's meter unit, not bit/s; a value the driver refuses is logged and "
		  "not applied") },
	{ .key = "gpon.onu.lan_policer_cbs", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1048575u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LAN policer's burst size in the meter's units; empty = 240000"),
	  .detail = GK_T("How much may arrive at once above the rate before frames are dropped, in the packet engine's own unit."
		  " Empty = 240000, the original firmware's value. From 1 to 1048575."),
	  .when = GK_T("lan_policer is on and short bursts to the module's pages are dropped (raise it)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/lan_exc_policer"),
	  .risk = GK_T("only while lan_policer is 1; the packet engine's meter unit; a value the driver refuses is logged and not applied") },
	{ .key = "gpon.onu.sn_power_cycling", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "registered", .label = GK_T("Discovery power stepping"),
	  .helps = GK_T("The line stops at Registered: the OLT requests the serial number but never accepts the module."),
	  .tech = GK_T("Until an ONU-ID is assigned, steps the launch power full, -3 dB and -6 dB every 10 serial number responses."),
	  .untested = true, .suggest = "reg.power_stepping",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = until the OLT assigns an ONU-ID, step the launch power full, -3 dB, -6 dB (discovery power stepping)"),
	  .detail = GK_T("Use only if the OLT requests serial numbers but never registers the module. The signal reaching the OLT may be"
		  " too weak or too strong.\nWith \"On\", the module starts at the requested power and changes it every 10 serial"
		  " number responses until registration (full, −3 dB, −6 dB, then full again). Later OLT power commands still"
		  " apply.\n\"Off\" (default) keeps the requested level, as in the original firmware. If the OLT already receives"
		  " the signal, stepping only delays registration. Applied immediately on Save & Apply."),
	  .when = GK_T("the OLT requests serial numbers but never assigns an ONU-ID (stuck in O3, no Assign_ONU-ID in events --kinds ploam_msg; assistant reg.power_stepping)"),
	  .verify = GK_T("events --kinds ploam reaches O4 / O5"),
	  .risk = GK_T("on an OLT that already receives the module it only slows registration") },
	{ .key = "gpon.onu.power_level", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "olt|normal", .def = "|olt", .side = GKS_OLT,
	  .meaning = GK_T("olt or empty (the default): the OLT's power-level requests (Upstream_Overhead power bits, "
		  "Change_Power_Level) set the launch power, as in the original firmware; normal: not applied, the laser stays at "
		  "full power (and no discovery power stepping)"),
	  .detail = GK_T("The OLT can ask the module to transmit at a lower power. Switch this on to keep normal power. Off by"
		  " default.")
 },
	{ .key = "gpon.onu.start_offset", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "traffic", .label = GK_T("Upstream grant timing"),
	  .helps = GK_T("The upload is far below the plan, and the line does not drop."),
	  .tech = GK_T("Forces the BW-map start offset scheme (with the header offset, without an offset, or changed only on deactivation) instead of the automatic one."),
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "off|auto|header|zero", .def = "|auto", .side = GKS_OLT,
	  .meaning = GK_T("the upstream start offset (the OLT's BW-map scheme): auto = also changed in service when the OLT's grants are "
		  "refused for 3 s; off = only when the OLT deactivates the module (the original firmware); header / zero = forced; "
		  "empty = auto"),
	  .when = GK_T("upload far below the service on an OLT that never deactivates the module, with refused grants (us_grant "
		  "load refused; get file:/proc/driver/onu/gtc_alarm allocations_lost climbing, bwm_early_prev / bwm_early_cur > 0); "
		  "header or zero only to force a scheme auto does not reach"),
	  .verify = GK_T("get file:/proc/driver/onu/gtc_alarm: start_offset_mode, start_offset_bytes, start_offset_last_* (the "
		  "change made, its evidence); allocations_lost stops climbing during an upload"),
	  .risk = GK_T("a forced value the OLT does not use makes the module refuse its grants (upload falls) until it is changed; "
		  "auto changes the offset at most once each way per module start, with no interruption of the service"),
	  .detail = GK_T("The OLT uses one of two upstream timing schemes.\nAutomatic (default) adjusts the module's timing when the OLT's"
		  " grants are refused.\n\"As the original firmware\" adjusts it only when the OLT restarts registration.\nIf"
		  " Automatic fails to find the correct timing, force one scheme with \"Always with the header offset\" or \"Always"
		  " without an offset\".\nApplied immediately on Save & Apply.") },
	/* the upstream grant scheme's STARTING POINT (common/omng_soe.h) — what worked last with this OLT, and its
	 * maker's usual scheme, applied at boot before ranging and then `auto`; this one switch backs both out */
	{ .key = "gpon.onu.start_offset_learn", .trigger = "change", .effect = "next_boot", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|1", .side = GKS_OLT,
	  .meaning = GK_T("1 (the default) = start each boot with the upstream timing that worked last with this OLT (else its maker's "
		  "usual one), then automatic; 0 = always start automatic from the original firmware's own starting point. Only "
		  "while gpon.onu.start_offset is not set"),
	  .when = GK_T("a line whose upload is slow for the first seconds after each start (0 is not needed: a wrong remembered timing "
		  "is dropped by itself when the OLT changes or keeps refusing the module's upstream)"),
	  .verify = GK_T("doc:omcid start_offset (source, why); get file:/etc/omci-ng/start_offset_hint"),
	  .risk = GK_T("off: every start begins as the original firmware does, and the module finds the timing again only once upstream "
		  "grants are refused"),
	  .detail = GK_T("The module saves the upstream timing that worked with this OLT for the next boot. It keeps checking and adjusts"
		  " the timing automatically if needed.\nWith \"Off\", each boot starts with the original firmware's"
		  " timing.\nChanges apply at the next boot.") },
	/* mod_onu's pon_load_sweep (the whole-fibre downstream sweep); a sweep its safety check switched off is never switched
	 * on again by the knob — only by the owner's off and on (co_knobs.c co_knob_pon_load_sweep) */
	{ .key = "gpon.onu.pon_load_sweep", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = measure how busy the whole fibre's downstream is, all homes on it together; empty or 0 = off"),
	  .detail = GK_T("The fibre to this home is shared with other homes.\nOn: the module measures how busy the whole fibre is"
		  " downstream. To do so, its chip briefly accepts the other homes' traffic as well, a small part at a time,"
		  " counts it and discards it immediately: that traffic is never read, kept or passed on, and only one total"
		  " figure remains. A safety check switches the measurement off automatically at the first sign"
		  " that it could disturb this home's own service; it then stays off until the option is switched off and on"
		  " again or the module restarts.\nOff (default): this module's own traffic, the shared TV and the upstream are still"
		  " measured. Applied immediately on Save & Apply."),
	  .when = GK_T("you want the whole fibre's downstream load (live pon.tree_ds_pm), not only this module's own (pon.own_ds_kbps)"),
	  .verify = GK_T("live pon.sweep_state reads 1 and pon.tree_ds_pm gets values; 2 = its safety check switched it off"),
	  .risk = GK_T("the chip briefly accepts other homes' frames to count them (discarded at once, never read); its safety check "
		  "switches it off by itself, and it stays off until the option is switched off and on again or the module restarts") },
	/* mod_onu's us_pause, the upstream pause (the chip's own PAUSE frames to the router while its packet memory
	 * fills), and the router lane's flow word (omng_host_lane.h: the page that asks the router to accept them) — co_knobs.c
	 * co_knob_us_pause, the boot's lan step and co_knob_host_link */
	{ .key = "gpon.onu.us_pause", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .rescue = true, .stage = "router", .label = GK_T("Hold the router back when the upload queue fills"),
	  .helps = GK_T("Uploads to far servers are much slower than to near ones."),
	  .tech = GK_T("The module's upload queue is short. When the module's packet memory fills, it sends the router Ethernet PAUSE frames, so the router holds the packets instead of the module dropping them."),
	  .flags = GK_LUCI, .judge = GKJ_HOST, .kind = GKF_ENUM, .arg = "auto|on|off", .def = "|auto", .side = GKS_ROUTER,
	  .meaning = GK_T("auto or empty (the default): the chip sends the router PAUSE frames while more than 6,144 of its 18,432 "
		  "packet-memory segments are in use, only while the link to the router runs at 2.5 Gbit/s; on: at any speed; off: "
		  "never. auto and on also ask for PAUSE in the link page (flow word 2: both pause bits offered, PAUSE sent when the "
		  "router's page has the PAUSE bit, never obeyed; off: 4) and send it unasked on a link with no page"),
	  .detail = GK_T("Automatic uses it when the link to the router runs at 2.5 Gbit/s. It has an effect when the router accepts"
		  " PAUSE frames (flow control) on the port the module is in. The module asks for that when the link is negotiated, and"
		  " a router that offers it switches it on by itself. Where the router declines, or the link is not negotiated and the"
		  " router ignores the frames, PAUSE reception has to be switched on at the router.\nOn a 1 Gbit/s link choose On only"
		  " if the line's download speed is not above 1 Gbit/s: a faster download would fill the module's memory too and hold"
		  " the router back.\nChoose Off if the router's link becomes unstable."),
	  .also = GK_T("the router lane's flow word (co_knobs.c co_knob_host_link): the link to the router goes down and up once") },
	{ .key = "gpon.onu.line", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "on|off", .def = "|on", .side = GKS_OLT,
	  .meaning = GK_T("on or empty (the default): the module is on the PON line; off: the line is taken down as if the fibre were "
		  "unplugged (PLOAM O0, no upstream, no service) and stays down, across restarts, until it is on again"),
	  .detail = GK_T("The module leaves the PON as if the fibre were unplugged: the laser is off and there is no service until this"
		  " switch is turned off.")
 },
	{ .key = "gpon.onu.host_shaper", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_OLT,
	  .meaning = GK_T("1 = limit what the OLT sends the module's own IP host (its management VLAN, DHCP, TR-069) to host_shaper_rate / host_shaper_burst; empty or 0 = no limit"),
	  .detail = GK_T("The operator can access the module over a management VLAN on the fibre, for example for TR-069. The original"
		  " firmware limited this path to 512 kbit/s. By default this module sets no limit.\n\"On\" applies the two values"
		  " below.\nThis does not affect the router's internet, TV or voice traffic, this page or SSH access from the"
		  " router. Applied immediately on Save & Apply."),
	  .when = GK_T("the operator's own traffic to the module (management, TR-069) should be limited as the original firmware did"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/host_shaper reads rate,burst in bytes/s and bytes, or off"),
	  .risk = GK_T("too low a rate slows the operator's management of the module; the router's internet traffic never takes this path") },
	{ .key = "gpon.onu.host_shaper_rate", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 20u, .hi = 2500000u, .side = GKS_OLT,
	  .meaning = GK_T("The host path limit's rate in kbit/s; empty = 512"),
	  .detail = GK_T("The sustained rate of the limit, in kbit/s. From 20 to 2500000."),
	  .when = GK_T("host_shaper is on and the operator's management of the module is too slow (inspect -- mgmt_probe)"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/host_shaper (bytes/s = kbit/s x 125)"),
	  .risk = GK_T("only while host_shaper is 1; too low slows the operator's management; the router's traffic never takes this path") },
	{ .key = "gpon.onu.host_shaper_burst", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 16777215u, .side = GKS_OLT,
	  .meaning = GK_T("The host path limit's burst size in bytes; empty = 2048"),
	  .detail = GK_T("How many bytes may arrive at once above the rate before the limit holds them back. From 1 to 16777215."),
	  .when = GK_T("host_shaper is on and bursts to the module's own IP host are held back"),
	  .verify = GK_T("get file:/sys/module/mod_onu/parameters/host_shaper"),
	  .risk = GK_T("only while host_shaper is 1; too small delays the operator's management traffic") },
	{ .key = "sfp_pins.los.pin", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_UINT, .hi = 999999999u, .side = GKS_ROUTER,
	  .meaning = GK_T("The SoC GPIO that carries RX_LOS to the router (bank x 32 + offset); 255 = none"),
	  .when = GK_T("only on a board whose RX_LOS line is wired to another SoC pin than the shipped 5"),
	  .verify = GK_T("doc:sfp_i2c a2_110.rx_los; inspect -- logread -e pin_cfg"),
	  .risk = GK_T("a wrong pin drives another SoC line in place of RX_LOS: the router's RX_LOS then follows nothing the module sets") },
	{ .key = "sfp_pins.tx_disable.pin", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_UINT, .hi = 999999999u, .side = GKS_ROUTER,
	  .meaning = GK_T("The SoC GPIO the router's TX_DISABLE arrives on (bank x 32 + offset); 255 = none"),
	  .when = GK_T("only on a board whose TX_DISABLE line from the router reaches a SoC pin (shipped 255 = none)"),
	  .verify = GK_T("doc:sfp_i2c a2_110.tx_disable_state follows the router; inspect -- logread -e pin_cfg"),
	  .risk = GK_T("a wrong pin makes the laser follow another line: it can stay off (no registration) or ignore the router") },
	{ .key = "gpon.ploam.ploam_timeout_1", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "11000|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM ranging timer TO1 in milliseconds (gtc_cfg_set ploam_timeout_1)"),
	  .when = GK_T("no symptom calls for it: 11000 ms is the shipped ranging timer (TO1)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam"),
	  .risk = GK_T("too short aborts ranging before the OLT completes it (O3/O4 back to O2); too long slows recovery from a failed "
		  "ranging") },
	{ .key = "gpon.ploam.ploam_timeout_2", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "100|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM POPUP timer TO2 in milliseconds (gtc_cfg_set ploam_timeout_2)"),
	  .when = GK_T("no symptom calls for it: 100 ms is the shipped POPUP timer (TO2)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam"),
	  .risk = GK_T("it bounds the wait in O6 before the module starts over from O1: a wrong value slows recovery after a short loss") },
	{ .key = "gpon.ploam.rogue_msg_id_upstream_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 255u, .def = "255|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM message id that resets the upstream of a rogue ONU (an 8-bit register field)"),
	  .when = GK_T("no symptom calls for it: 255 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("with rogue_msg_enable 1, an OLT message of that id resets the module's upstream") },
	{ .key = "gpon.ploam.rogue_msg_repeat_upstream_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .lo = 1u, .hi = 3u, .def = "3|", .side = GKS_OLT,
	  .meaning = GK_T("How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included)"),
	  .when = GK_T("no symptom calls for it: 3 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("outside 1-3 the driver would refuse the whole PLOAM set-up, password included: the start-up uses 3 instead") },
	{ .key = "gpon.ploam.rogue_msg_id_device_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 255u, .def = "255|", .side = GKS_OLT,
	  .meaning = GK_T("The PLOAM message id that resets a rogue ONU (an 8-bit register field)"),
	  .when = GK_T("no symptom calls for it: 255 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("with rogue_msg_enable 1, an OLT message of that id resets the module") },
	{ .key = "gpon.ploam.rogue_msg_repeat_device_reset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .lo = 1u, .hi = 3u, .def = "3|", .side = GKS_OLT,
	  .meaning = GK_T("How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included)"),
	  .when = GK_T("no symptom calls for it: 3 is shipped; it acts only with rogue_msg_enable 1"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("outside 1-3 the driver would refuse the whole PLOAM set-up, password included: the start-up uses 3 instead") },
	{ .key = "gpon.ploam.rogue_msg_enable", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("1 = the rogue-ONU reset messages are acted on"),
	  .when = GK_T("only when the operator's OLT uses the rogue-ONU reset messages and expects them obeyed; no symptom shows it"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("on: the OLT's messages of the two ids reset the module's upstream or the module") },
	{ .key = "gpon.gtc.dlos_enable", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("1 = the downstream loss-of-signal detector is on (gtc_init dlos_enable)"),
	  .when = GK_T("no symptom calls for it: off as shipped; light loss is seen by the optics (state pon.los)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("on, with a window or threshold that does not fit the line, it can declare loss of signal with light present: the "
		  "line drops") },
	{ .key = "gpon.gtc.dlos_inversion", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("1 = the downstream loss-of-signal input is inverted (gtc_init dlos_inversion)"),
	  .when = GK_T("no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("inverted, the detector takes light for its loss: the line drops while the fibre is fine") },
	{ .key = "gpon.gtc.dlos_window_size", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The downstream loss-of-signal window (gtc_init dlos_window_size)"),
	  .when = GK_T("no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the unit is the driver's; a wrong window reports loss of signal too early or too late") },
	{ .key = "gpon.gtc.dlos_trigger_threshold", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The downstream loss-of-signal trigger threshold (gtc_init dlos_trigger_threshold)"),
	  .when = GK_T("no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the unit is the driver's; a wrong threshold reports loss of signal too early or too late") },
	{ .key = "gpon.gtc.psm_mode", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The power saving mode handed to psm_cfg_set (0 = off)"),
	  .when = GK_T("no symptom calls for it: 0 = power saving off, as shipped; only for an OLT that grants ONU power saving"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; doc:monitor tx_guard"),
	  .risk = GK_T("non-zero lets the module enter power-saving states with the laser off; an OLT that does not expect it can take "
		  "the module for lost") },
	{ .key = "gpon.gtc.laser_gap", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser gap (gtc_init laser_gap)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.gtc.laser_offset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser offset (gtc_init laser_offset)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.gtc.laser_en_end_ext", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser enable end extension (gtc_init laser_en_end_ext)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.gtc.laser_en_start_ext", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .hi = 4294967295u, .def = "0|", .side = GKS_OLT,
	  .meaning = GK_T("The laser enable start extension (gtc_init laser_en_start_ext)"),
	  .when = GK_T("no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst"),
	  .verify = GK_T("get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays"),
	  .risk = GK_T("the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts "
		  "and deactivate the module") },
	{ .key = "gpon.ethernet.uni_port_enable0", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 0 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: port 0 is the module's lane to the router (lct0)"),
	  .verify = GK_T("get doc:boot after the reboot; status reach"),
	  .risk = GK_T("0 cuts the router lane from the next boot, and with it LuCI, SSH and this API") },
	{ .key = "gpon.ethernet.uni_port_enable1", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 1 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: 1 is shipped"),
	  .verify = GK_T("get doc:boot after the reboot"),
	  .risk = GK_T("0 disables LAN port 1 of the packet engine at boot; the router lane is port 0") },
	{ .key = "gpon.ethernet.uni_port_enable2", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 2 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: 1 is shipped"),
	  .verify = GK_T("get doc:boot after the reboot"),
	  .risk = GK_T("0 disables LAN port 2 of the packet engine at boot; the router lane is port 0") },
	{ .key = "gpon.ethernet.uni_port_enable3", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_FLAG, .def = "1|", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = LAN port 3 is enabled at boot (gpe_init)"),
	  .when = GK_T("no symptom calls for it: 1 is shipped"),
	  .verify = GK_T("get doc:boot after the reboot"),
	  .risk = GK_T("0 disables LAN port 3 of the packet engine at boot; the router lane is port 0") },
	{ .key = "gpon.gpe.num_pe", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_UINT, .lo = 1u, .hi = 6u, .def = "6|", .side = GKS_MODULE,
	  .meaning = GK_T("How many of the GPE's packet engines run (gpe_init num_pe, 1-6; 6 shipped)"),
	  .when = GK_T("no symptom calls for it: 6, every packet engine, is shipped"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("fewer engines can lower the packet engine's forwarding capacity (the original firmware ran 4)") },
	{ .key = "nmea.message.format", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_ENUM, .arg = "0|1", .def = "1|", .side = GKS_MODULE,
	  .meaning = GK_T("The NMEA time message (gpe_tod_nmea_cfg_set format): 0 GPZDA, 1 GPZDG"),
	  .when = GK_T("only for a router that reads the module's NMEA time messages (doc:sfp_i2c tod.enabled) and expects the other "
		  "sentence (0 GPZDA, 1 GPZDG shipped)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("a sentence the router does not parse leaves it without the module's time; nothing else") },   /* gpe_tod_nmea_cfg_set */
	{ .key = "nmea.message.time_offset", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .def = "19|", .side = GKS_MODULE,
	  .meaning = GK_T("The NMEA time offset (gpe_tod_nmea_cfg_set time_offset)"),
	  .when = GK_T("only with nmea.message.format 0 (GPZDA): the shipped configuration notes it is ignored with GPZDG"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the unit is the driver's; a wrong offset shifts the time the router reads; nothing else") },
	{ .key = "synce.ethernet.synce_mode", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("The SyncE mode (lan_synce_cfg_set synce_mode; 255 = the default)"),
	  .when = GK_T("only when the router takes its clock from the module's Ethernet lane (SyncE); no symptom on the PON"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the modes are the driver's (255 = its default); a wrong mode changes how the router lane is clocked") },
	{ .key = "synce.ethernet.sgmii_squelch_enable", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("The SyncE SGMII squelch switch (lan_synce_cfg_set sgmii_squelch_enable)"),
	  .when = GK_T("only when the router takes its clock from the module's Ethernet lane (SyncE); no symptom on the PON"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("the driver's SyncE squelch switch for the router lane; what it changes on the lane is not decoded") },
	{ .key = "synce_pins.nGPIO_ExtPLL_LD.pin", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_MODULE,
	  .meaning = GK_T("The SoC GPIO of the external PLL's lock-detect line (lan_synce_pin_cfg_set); -1 = none"),
	  .when = GK_T("only on a board with an external PLL for SyncE (none shipped: -1)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("a wrong pin makes the driver read another SoC line as the PLL's lock detect") },
	{ .key = "synce_pins.nGPIO_ExtPLL_CF.pin", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_MODULE,
	  .meaning = GK_T("The SoC GPIO of the external PLL's control line (lan_synce_pin_cfg_set); -1 = none"),
	  .when = GK_T("only on a board with an external PLL for SyncE (none shipped: -1)"),
	  .verify = GK_T("get doc:boot refused[] after the reboot"),
	  .risk = GK_T("a wrong pin makes the driver drive another SoC line as the PLL's control") },
	{ .key = "gpon.default.olt_type", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_OLT,
	  .meaning = GK_T("The OLT type the boot uses when the U-Boot environment names none"),
	  .when = GK_T("practically never: the boot reads omcid's learned /etc/omci-ng/olt_type first, then the boot loader's olt_type; "
		  "this counts only when both are missing"),
	  .verify = GK_T("get file:/etc/omci-ng/olt_type; get env:olt_type"),
	  .risk = GK_T("a wrong type sets the packet engine up for another OLT family at boot until omcid's learned value takes over") },   /* falcon_olt_type_get's last resort */
	{ .key = "sfp_eeprom.default.eeprom", .trigger = "change", .effect = "next_boot", .owner = "boot", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("The EEPROM emulation's start mode at boot (1 = the shipped default)"),
	  .when = GK_T("no symptom calls for it: 1 (A2h) is the shipped EEPROM instance the start-up selects"),
	  .verify = GK_T("get doc:boot steps[] (the EEPROM steps' result); doc:sfp_i2c"),
	  .risk = GK_T("it changes the driver's current EEPROM instance at boot (0 A0h, 1 A2h); the effect of 0 on the router's reads is "
		  "not decoded") },
	/* I · network <-> the U-Boot env, and the LCT port's two GPE settings (config_onu at every Save & Apply) */
	{ .key = "network.lct.ipaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .kind = GKF_IPV4, .lo = 1u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT (local management) address, an IPv4 address, optionally with /prefix"),
	  .when = GK_T("the owner wants the module at another address on the router side (LuCI, SSH, this API)"),
	  .verify = GK_T("status reach; get env:ipaddr (config_onu copies it)"),
	  .risk = GK_T("a wrong address loses LuCI, SSH and this API's host link: use --heartbeat; it also changes the boot loader's "
		  "ipaddr"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (ipaddr)") },
	{ .key = "network.lct.netmask", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .kind = GKF_IPV4, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's netmask (IPv4)"),
	  .when = GK_T("the LCT's subnet must match the router's LAN"),
	  .verify = GK_T("status reach; get env:netmask"),
	  .risk = GK_T("a wrong mask can cut the module off from the router's hosts: use --heartbeat; it also changes the boot loader's "
		  "netmask"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (netmask)") },
	{ .key = "network.lct.gateway", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_CO,
	  .kind = GKF_IPV4, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's gateway (IPv4)"),
	  .when = GK_T("the module must reach hosts outside the LCT subnet through the router"),
	  .verify = GK_T("get env:gatewayip"),
	  .risk = GK_T("a gateway outside the LCT subnet is not used (logged) and is removed from the boot loader's environment"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (gatewayip)") },
	{ .key = "network.host_dev.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_OLT,
	  .meaning = GK_T("The MAC address of the host interface, the module's IP host toward the OLT (six hex pairs), set on its port host"),
	  .detail = GK_T("The MAC address of the module's own IP host, which the OLT reads. It is the address of the host interface: "
		  "change it on Network › Interfaces › Devices."),
	  .when = GK_T("the operator's network must see the module's IP host at another MAC (the boot loader's ethaddr follows it)"),
	  .verify = GK_T("get file:/sys/class/net/host/address; get env:ethaddr (config_onu copies it)"),
	  .risk = GK_T("it rewrites the boot loader's ethaddr, this unit's own MAC (an unusable one is refused and logged); the IP host's "
		  "MAC filter follows it at once"),
	  .also = GK_T("config_onu copies it into the boot loader's environment (ethaddr)") },
	{ .key = "network.lct0_dev.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's MAC address (six hex pairs), set on its port lct0; the LAN port's MAC filter follows it"),
	  .when = GK_T("the LCT must answer from another MAC (the LAN port's MAC filter follows it)"),
	  .verify = GK_T("get file:/sys/class/net/lct0/address (the device: doc:omcid lct.device)"),
	  .risk = GK_T("a MAC the router does not reach cuts LuCI, SSH and this API on the LAN: use --heartbeat") },
	{ .key = "network.host.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_OLT,
	  .meaning = GK_T("The host interface's MAC where no device section names host (read only then; else network.host_dev.macaddr)"),
	  .when = GK_T("only on a configuration without a device section for host (LuCI's Devices tab can remove it): "
		  "else set network.host_dev.macaddr"),
	  .verify = GK_T("get file:/sys/class/net/host/address; get env:ethaddr"),
	  .risk = GK_T("no effect while a device section names host; without one it is the host MAC, with network.host_dev.macaddr's "
		  "effects") },
	{ .key = "network.lct.macaddr", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_MACH,
	  .kind = GKF_MAC, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's MAC where no device section names lct0 (read only then; else network.lct0_dev.macaddr)"),
	  .when = GK_T("only on a configuration without a device section for lct0 (LuCI's Devices tab can remove it): "
		  "else set network.lct0_dev.macaddr"),
	  .verify = GK_T("get file:/sys/class/net/lct0/address (the device: doc:omcid lct.device)"),
	  .risk = GK_T("no effect while a device section names lct0; without one it is the LCT's MAC: a MAC the router does not reach "
		  "cuts LuCI, SSH and this API on the LAN") },
	{ .key = "network.lct.vlan", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the LCT is reached on VLAN vlan_id"),
	  .when = GK_T("the router reaches the module's LAN interface on a VLAN (tagged)"),
	  .verify = GK_T("status reach; inspect -- logread -e LCT"),
	  .risk = GK_T("on while the router does not tag, or off while it tags, cuts LuCI, SSH and this API: use --heartbeat") },   /* applied at boot too (the lct step) */
	{ .key = "network.lct.vlan_id", .trigger = "change", .effect = "live", .owner = "config_onu", .reader = GK_KN,
	  .kind = GKF_UINT, .lo = 1u, .hi = 4094u, .side = GKS_ROUTER,
	  .meaning = GK_T("The LCT's VLAN id (1-4094), used when vlan is 1"),
	  .when = GK_T("network.lct.vlan is 1 and the router tags another VLAN"),
	  .verify = GK_T("status reach; inspect -- logread -e LCT"),
	  .risk = GK_T("only with network.lct.vlan 1; a VLAN the router does not tag cuts LuCI, SSH and this API: use --heartbeat") },
	/* netifd applies it; the boot's lct step reads it (a log line and a commit when it is not static) */
	{ .key = "network.lct.proto", .trigger = "change", .effect = "live", .owner = "netifd", .reader = GK_BOOT,
	  .kind = GKF_WORD, .side = GKS_ROUTER,
	  .meaning = GK_T("netifd's protocol of the LCT (static by default)"),
	  .when = GK_T("none: the LCT is static by design"),
	  .verify = GK_T("get uci:network.lct.proto reads static"),
	  .risk = GK_T("anything but static loses the LCT's static address (LuCI, SSH, this API); the boot only logs that it sets it back") },
	/* the module's LLDP / MNDP announcements on its host link, transmit only (src/lldp_mndp/lm.h). The service
	 * /etc/init.d/lldp_mndp is the option's one reader: an instance only while it is 1 — off, no process, no socket, no timer */
	{ .key = "gpon.onu.lldp_mndp", .trigger = "change", .effect = "live", .owner = "lldp_mndp",
	  .reader = "omci-utils-ng/src/lldp_mndp/files/lldp_mndp.init",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = announce the module to the router every 30 s with LLDP and MikroTik's MNDP (hostname, model, firmware version, the LCT address and MAC); 0 or empty = nothing is sent"),
	  .detail = GK_T("Enable this to find the module's address in the router's neighbour list (for example MikroTik IP › Neighbors) or"
		  " to document the network.\nEvery 30 seconds the module announces its hostname, model, firmware version and"
		  " management interface address and MAC via LLDP (IEEE 802.1AB) and MNDP (MikroTik neighbour discovery). No"
		  " information about the fibre link, operator or GPON credentials is sent. Nothing is sent towards the fibre.\nOff"
		  " by default, with no announcements. Applied immediately on Save & Apply."),
	  .when = GK_T("the owner wants the module listed in the router's neighbour table (LLDP / MikroTik MNDP), e.g. to find its management address"),
	  .verify = GK_T("inspect -- logread -e lldp_mndp (it says when it starts announcing and why a round sends nothing)"),
	  .risk = GK_T("none on the line: frames go only to the router on the LCT interface; the router learns the hostname, model, firmware version and the LCT address") },
	/* K · U-Boot / actions / calibration */
	{ .key = "gpon.onu.asc", .trigger = "change", .effect = "uboot", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_ROUTER,
	  .meaning = GK_T("1 = the serial console (ASC0) is on at the next boot (U-Boot)"),
	  .detail = GK_T("The serial console uses SFP edge pins (3.3 V UART). On the Huawei MA5671A family, a host may interpret console"
		  " signals as a transmitter fault (TX_FAULT). On the Nokia G-010S-A, the console uses the module-present and"
		  " TX_DISABLE pins. While it is enabled, routers that check module-present cannot detect the module.\nSave & Apply"
		  " switches the pins immediately where supported (G-010S-A). Otherwise the change applies at the next boot. The"
		  " module retains this setting so the console can be used for recovery."),
	  .when = GK_T("only when the serial console on the SFP edge pins is needed"),
	  .verify = GK_T("get env:asc0; it applies at the next boot"),
	  .risk = GK_T("on the MA5671A family some routers read the console pins as TX_FAULT and drop the port after the reboot; on the "
		  "G-010S-A the console holds module-present and TX_DISABLE, and a router that checks module-present sees no module. "
		  "The module then cannot be reached until the owner re-plugs it. Ask the owner first") },
	{ .key = "gpon.onu.rebootdirect", .trigger = "change", .effect = "action", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .judge = GKJ_REBOOT, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = Save & Apply reboots the module once, after rebootwait seconds"),
	  .detail = GK_T("For a one-shot reboot, set a delay in seconds below and select Save & Apply. Without a delay, nothing happens."
		  " The setting clears at the next boot."),
	  .when = GK_T("the owner's one-shot delayed reboot; an agent reboots with omng agent do reboot instead"),
	  .verify = GK_T("get env:rebootcause; get doc:boot after the reboot"),
	  .risk = GK_T("never try it: a reboot is an outage and the line registers again; without rebootwait nothing happens") },
	{ .key = "gpon.onu.rebootwait", .trigger = "change", .effect = "action", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 86400u, .side = GKS_MODULE,
	  .meaning = GK_T("Seconds before the one-time reboot of rebootdirect"),
	  .detail = GK_T("Seconds to wait before the one-shot reboot. 60-300 is recommended."),
	  .when = GK_T("with rebootdirect 1: the delay before that one reboot"),
	  .verify = GK_T("inspect -- logread -e Reboot"),
	  .risk = GK_T("a value that is not a number or out of range schedules nothing (logged)") },
	{ .key = "gpon.goi.overwrite", .trigger = "change", .effect = "uboot", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the next boot writes goivalue over the module's optic calibration (U-Boot goi_config)"),
	  .when = GK_T("only to restore this unit's own calibration from its backup, when inspect -- goi_decode shows goi_config damaged "
		  "or missing"),
	  .verify = GK_T("inspect -- logread -e goi_config (read back identical); inspect -- goi_decode; both options removed after the "
		  "write"),
	  .risk = GK_T("door goi_config; the calibration is per unit: another unit's or a damaged value can keep the laser from working "
		  "(no registration); a refused value is logged and both options stay") },
	{ .key = "gpon.goi.goivalue", .trigger = "change", .effect = "uboot", .owner = "config_onu", .reader = GK_CO,
	  .flags = GK_LUCI, .kind = GKF_TEXT, .hi = 65535u, .side = GKS_MODULE,
	  .meaning = GK_T("The optic calibration text written when overwrite is 1"),
	  .when = GK_T("with gpon.goi.overwrite 1: the calibration text to write, this unit's own backup only"),
	  .verify = GK_T("inspect -- logread -e goi_config; inspect -- goi_decode"),
	  .risk = GK_T("door goi_config; a value that drops a key of the current one is refused; another unit's values can keep the laser "
		  "from working") },
	/* L · maintenance: the monitor re-reads them at its HUP (its own procd trigger) */
	{ .key = "gpon.onu.tryreboot", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "registered", .label = GK_T("Reboot when not registered"),
	  .helps = GK_T("The line stays unregistered for long periods after the fibre is connected, and a restart brings it back."),
	  .tech = GK_T("Reboots the module when it stays out of O5 with the fibre connected, up to the number of attempts set on ONU Configuration."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when the ONU stays out of O5 after the fibre is connected"),
	  .detail = GK_T("Reboots the module when it stays unregistered (out of O5, the operation state) after the fibre is"
		  " connected, up to the attempt limit below. Off by default."),
	  .when = GK_T("the line stays out of O5 for long periods after the fibre is connected and a reboot recovers it"),
	  .verify = GK_T("get doc:boot; get env:rebootcause"),
	  .risk = GK_T("up to totalreboottry reboots while the line is out of O5; each one is an outage") },
	{ .key = "gpon.onu.totalrebootwait", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("Checks before such a reboot"),
	  .detail = GK_T("How many consecutive checks must find the ONU out of O5 before it reboots. 5-10 is recommended."),
	  .when = GK_T("tryreboot is on and the module reboots too soon or too late after the line leaves O5 with light present (one "
		  "check every 5-10 s)"),
	  .verify = GK_T("get doc:monitor reboot.waitnum, reboot.trynum"),
	  .risk = GK_T("only with tryreboot on and totalreboottry set; too low reboots on a short outage (each reboot is an outage)") },
	{ .key = "gpon.onu.totalreboottry", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("Reboot attempts before the monitor gives up"),
	  .detail = GK_T("Maximum number of automatic reboots while the ONU cannot reach O5, after which it stops trying. 5-10 is recommended."),
	  .when = GK_T("tryreboot is on and the module keeps rebooting without reaching O5 (doc:monitor reboot.trynum)"),
	  .verify = GK_T("get doc:monitor reboot.trynum; get env:reboottry"),
	  .risk = GK_T("only with tryreboot on; each try is a reboot (an outage); the count is kept in the boot loader's reboottry") },
	{ .key = "gpon.onu.lct_restart_try", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "router", .label = GK_T("Restart LAN port when unreachable"),
	  .helps = GK_T("The link to the router stops passing traffic, and only a link restart brings it back."),
	  .tech = GK_T("Switches the LAN port off for 5 seconds and on again when both track addresses set on ONU Configuration stop answering."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = restart the LCT port when both track IPs stop answering"),
	  .detail = GK_T("If both addresses below stop responding, the module switches its LAN port (the router link) off for 5 seconds"
		  " and on again. Enter both addresses. Set \"Checks Before LAN Port Restart\" and \"LAN Port Restart Attempts\" to"
		  " at least 1 each. Off by default."),
	  .when = GK_T("the module's link to the router stops passing traffic and only a link restart recovers it (both track IPs stop "
		  "answering)"),
	  .verify = GK_T("get doc:monitor lct_restarts, lct_port_off"),
	  .risk = GK_T("needs trackip1, trackip2, total_lct_wait and total_lct_try; each restart takes the router link, and this API, "
		  "down for 5 s; a wrong track IP causes restarts") },
	{ .key = "gpon.onu.total_lct_try", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("LCT restart attempts"),
	  .detail = GK_T("After this many LAN port restarts, failures are only logged until the monitor restarts. With 0 or an empty"
		  " field, the port never restarts. 5-10 is recommended."),
	  .when = GK_T("lct_restart_try is on and the restarts should stop after this many (doc:monitor lct_restarts)"),
	  .verify = GK_T("get doc:monitor lct_restarts"),
	  .risk = GK_T("0 or empty: no restart at all; each restart takes the router link down for 5 s") },
	{ .key = "gpon.onu.total_lct_wait", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 1u, .hi = 1000u, .side = GKS_MODULE,
	  .meaning = GK_T("Checks before an LCT restart"),
	  .detail = GK_T("How many consecutive failed checks are tolerated; the next one restarts the LAN port. 0 or empty switches the check "
		  "off. 5-10 is recommended."),
	  .when = GK_T("lct_restart_try is on and the port restarts on short losses of the track IPs (raise it; one check every 15-30 s)"),
	  .verify = GK_T("get doc:monitor lct_restarts"),
	  .risk = GK_T("0 or empty switches the check off; too low restarts the router link on a short ping loss") },
	{ .key = "gpon.onu.trackip1", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_IPV4, .side = GKS_MODULE,
	  .meaning = GK_T("An always-reachable LAN address the monitor pings (the router)"),
	  .detail = GK_T("Use an IPv4 address that always responds to pings, such as the router's LAN address. The LAN port restarts when"
		  " both track IPs are unreachable, so a wrong address can cause restarts. Avoid leading zeros. The monitor skips"
		  " addresses such as 010.0.0.1."),
	  .when = GK_T("lct_restart_try is on: an address that always answers on the LAN (the router's)"),
	  .verify = GK_T("get doc:monitor lct_restarts stays while the router answers"),
	  .risk = GK_T("a wrong or silent address, with trackip2 silent too, restarts the router link; one with leading zeros is skipped") },
	{ .key = "gpon.onu.trackip2", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_IPV4, .side = GKS_MODULE,
	  .meaning = GK_T("A second always-reachable LAN address"),
	  .detail = GK_T("A second IPv4 address to ping. The LAN port restarts only when both track IPs fail."),
	  .when = GK_T("lct_restart_try is on: a second address that always answers; restarts need both silent"),
	  .verify = GK_T("get doc:monitor lct_restarts stays while the router answers"),
	  .risk = GK_T("a wrong or silent address, with trackip1 silent too, restarts the router link") },
	{ .key = "gpon.onu.disable_sigstatus", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the loss-of-signal check and the reset it can trigger are off"),
	  .detail = GK_T("This option disables the fibre-loss check and \"Restore Defaults After 5 Signal Losses\". It also cancels any"
		  " pending restore. Off by default, so the check runs."),
	  .when = GK_T("the owner wants no fibre-loss check and no los_restore; no other symptom calls for it"),
	  .verify = GK_T("get doc:monitor checks.sigstatus reads false"),
	  .risk = GK_T("1 switches the check off (0 or no option switches it on); it cancels a pending los_restore") },
	{ .key = "gpon.onu.los_restore", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = restore the default settings and reboot after 5 fibre losses within los_restore_window"),
	  .detail = GK_T("After 5 fibre signal losses within the window below, the signal must return for 10 seconds. The module then"
		  " restores the defaults and reboots. Another loss during those 10 seconds or disabling the fibre-loss check"
		  " cancels the restore. The module's address and netmask return to the defaults, and its gateway is removed. The"
		  " root password is removed. The module keeps its MAC address. Off by default."),
	  .when = GK_T("never for a test: an owner's switch for a module that must return to defaults after repeated fibre losses"),
	  .verify = GK_T("get uci:gpon.onu.los_restore"),
	  .risk = GK_T("the restore resets the LCT address (network.lct and the U-Boot ipaddr, netmask, gatewayip: doc:monitor"
		  " los.restore_address) and removes the root password, then reboots;"
		  " kept after a trial, it can fire long after the trial ended") },
	{ .key = "gpon.onu.los_restore_window", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_UINT, .lo = 10u, .hi = 86400u, .def = "|600", .side = GKS_MODULE,
	  .meaning = GK_T("Seconds of the loss-of-signal window (default 600)"),
	  .detail = GK_T("The monitor service measures the window from the first signal loss. All 5 losses must occur and the signal must"
		  " return within this window. Enter 10-86400 seconds. The default is 600 (10 minutes)."),
	  .when = GK_T("los_restore is on and the owner's gesture (5 fibre losses) needs a longer or shorter window"),
	  .verify = GK_T("get doc:monitor los.window_s"),
	  .risk = GK_T("only with los_restore on; a long window lets ordinary losses add up to a restore (addresses and root password "
		  "reset, then a reboot)") },
	{ .key = "gpon.onu.cop_reboot", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "traffic", .label = GK_T("Reboot on COP error"),
	  .helps = GK_T("Traffic stops while the packet engine keeps reporting a self-check error."),
	  .tech = GK_T("Reboots the module when the packet engine's COP check reports an error, instead of only logging it."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = reboot when the packet engine's COP check reports an error"),
	  .detail = GK_T("Reboots the module when the packet engine's self-check reports an error. Off by default: the error is only"
		  " logged."),
	  .when = GK_T("the packet engine's self-check keeps reporting an error (doc:monitor cop_errorcode below -4000) and only a reboot "
		  "clears it"),
	  .verify = GK_T("get doc:monitor checks.cop_reboot; inspect -- logread -e copreboot"),
	  .risk = GK_T("an error that persists reboots the module again after every boot; each reboot is an outage") },
	{ .key = "gpon.onu.fifo_overflow_action", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "olt", .label = GK_T("On event queue overflow"),
	  .helps = GK_T("The module keeps losing the OLT while the system log shows event queue overflows."),
	  .tech = GK_T("Chooses what follows an overflow of the driver's event queue (FIFO overflow): restart the GPON service, reboot the module, or only log it."),
	  .flags = GK_LUCI, .kind = GKF_ENUM, .arg = "restart|reboot|log", .def = "|restart", .side = GKS_MODULE,
	  .meaning = GK_T("What the monitor does when omcid stops reading the ONU driver's event queue: restart omcid (the default), reboot, or only log it"),
	  .detail = GK_T("If the GPON service stops reading driver events (PLOAM, alarms, link changes), the queue overflows. Choose what"
		  " happens after more than 25 new \"FIFO[device] overflow\" lines in the kernel log.\n\"Restart the GPON service\""
		  " (default) registers the module with the OLT again, at most once every 5 minutes.\n\"Reboot the module\""
		  " restarts the entire module in about 75 seconds, as the original firmware did.\n\"Only log it\" records one line"
		  " per episode and takes no other action.\nApplied within a second on Save & Apply."),
	  .when = GK_T("the kernel log shows 'FIFO[device] overflow' (inspect -- logread)"),
	  .verify = GK_T("inspect -- logread -e omcid"),
	  .risk = GK_T("restart = omcid restarts and the line re-registers (an attempt)") },
	{ .key = "gpon.onu.enable_txstatus", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .rescue = true, .stage = "registered", .label = GK_T("Laser auto re-enable"),
	  .helps = GK_T("The line does not come back after the OLT stopped the module, because the laser stays off."),
	  .tech = GK_T("The monitor switches the laser back on when it finds it off after an emergency stop (O7) or power saving."),
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the monitor switches the laser back on when it finds it off"),
	  .detail = GK_T("Leave this off unless you have confirmed the laser stays off unexpectedly. The laser emits invisible infrared"
		  " light. When enabled, the monitor switches the laser back on if it stays off after an emergency stop from the"
		  " OLT (O7) or after power saving. A laser switched off deliberately or already off when the monitor started stays"
		  " off."),
	  .when = GK_T("the laser is known to stay off after an emergency stop (O7) or power saving ended"),
	  .verify = GK_T("state pon reaches O5 again after such a stop"),
	  .risk = GK_T("the monitor switches the laser back on by itself (invisible infrared light); leave it off unless the laser is known to "
		  "stay off") },
	{ .key = "gpon.onu.rebootlog", .trigger = "change", .effect = "live", .owner = "monitor", .reader = GK_MON,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = keep a debug log in /root across automatic reboots"),
	  .detail = GK_T("Saves a debug log to /root/ before an automatic reboot, so the cause can be read afterwards. It is written to flash, so"
		  " enable it only while investigating."),
	  .when = GK_T("the cause of the monitor's automatic reboots must be read after them"),
	  .verify = GK_T("after an automatic reboot: get file:/root/one_click"),
	  .risk = GK_T("each automatic reboot writes the log to flash: leave it off otherwise") },
	/* the OLT firmware guard: read per call by omcid's PATH wrappers */
	{ .key = "gpon.onu.olt_fw_guard", .trigger = "change", .effect = "live", .owner = "fwguard", .reader = "omci-utils-ng/src/fwguard/files/common.sh",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|1", .side = GKS_MODULE,
	  .meaning = GK_T("1 (the default) = omcid's firmware guard is on: no flash write or env write from an OLT download; 0 = off"),
	  .detail = GK_T("This firmware never installs the operator's firmware, with or without the safety net. The safety net is a second "
		  "line of defence: it stops the GPON service from writing firmware to flash or choosing which firmware starts."
		  "" GK_PART "On: the GPON service cannot write firmware to flash or choose which firmware starts." GK_PART "Off:"
		  " only the safety net is off. The module still never installs the operator's firmware."),
	  .when = GK_T("not needed with this firmware: its GPON service never writes the operator's firmware to flash"),
	  .verify = GK_T("doc:olt_requests sw_download"),
	  .risk = GK_T("off removes the second line of defence against firmware written to flash; omcid never installs the operator's firmware "
		  "either way") },
	/* M · LuCI's own state and the logger */
	{ .key = "gpon.ui.expert", .trigger = "change", .effect = "ui", .owner = "luci", .reader = GK_LUCI_RPC,
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "|0", .side = GKS_MODULE,
	  .meaning = GK_T("1 = LuCI shows the Expert pages and fields"),
	  .when = GK_T("the owner's preference (LuCI's Simple / Expert switch); no symptom"),
	  .verify = GK_T("get uci:gpon.ui.expert"),
	  .risk = GK_T("try changes only the option; LuCI's own switch also swaps the menu (help actions: luci.gpon.ui_mode_set)") },
	{ .key = "pon_watch.main.enabled", .trigger = "change", .effect = "live", .owner = "pon_watch", .reader = "owrt:package/gpon/gpon-pon-watch/files/pon_watch.init",
	  .flags = GK_LUCI, .kind = GKF_FLAG, .def = "1|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the logger runs"),
	  .when = GK_T("a report is needed and state logger.running is false, or the owner wants no logging"),
	  .verify = GK_T("state logger.running; omng agent report"),
	  .risk = GK_T("0 stops every report (report rc 7) and the history a later diagnosis reads; even a manual start is refused") },
	{ .key = "pon_watch.main.collect_personal", .trigger = "change", .effect = "live", .owner = "pon_watch", .reader = "owrt:package/gpon/gpon-pon-watch/src/pon_watch.c",
	  .flags = GK_LUCI | GK_OWNER, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the logger's reports keep personal data (never the cloning credentials)"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the owner's consent, on the PON Logger page"),
	  .verify = GK_T("get uci:pon_watch.main.collect_personal; state logger.personal_data"),
	  .risk = GK_T("1 = the logger's reports keep personal data (never the serial, PLOAM password or LOID pair)") },
	{ .key = "omci_agent.main.enabled", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/agent.c",
	  .flags = GK_LUCI | GK_OWNER, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the agent API is on"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the API's switch, on the PON Logger page; off, every verb but status and help "
		  "answers rc 5"),
	  .verify = GK_T("omng agent status enabled"),
	  .risk = GK_T("an agent never switches its own access") },
	{ .key = "omci_agent.main.revert_after", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/agent.uc",
	  .flags = GK_OWNER, .kind = GKF_UINT, .lo = 1u, .hi = 4294967295u, .side = GKS_MODULE,
	  .meaning = GK_T("Seconds after which an agent's change is reverted unless confirmed (the default trial time)"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the trial time of a try without --revert-after"),
	  .verify = GK_T("get uci:omci_agent.main.revert_after; try --dry-run trial.revert_in_s"),
	  .risk = GK_T("a long default keeps a bad change in force longer before it reverts") },
	{ .key = "omci_agent.main.max_revert_after", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/agent.uc",
	  .flags = GK_OWNER, .kind = GKF_UINT, .lo = 1u, .hi = 4294967295u, .side = GKS_MODULE,
	  .meaning = GK_T("The longest trial time an agent may ask for, in seconds"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the longest --revert-after or --heartbeat a try may ask"),
	  .verify = GK_T("get uci:omci_agent.main.max_revert_after"),
	  .risk = GK_T("it bounds every trial and heartbeat") },
	/* the switch-off after this many seconds with no agent call (the idle instance re-reads it every tick) and the
	 * issue page `omng agent issue` points the owner to (read at each call) */
	{ .key = "omci_agent.main.idle_off", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/ag_auth.c",
	  .flags = GK_OWNER, .kind = GKF_UINT, .hi = 4294967295u, .side = GKS_MODULE,
	  .meaning = GK_T("Seconds with no agent call after which the agent API switches itself off; 0 = never"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the API switches itself off after this many seconds without a call; 0 = never"),
	  .verify = GK_T("omng agent status login.idle_off_s, login.off_in_s"),
	  .risk = GK_T("0 leaves the API and its HTTP login on until the owner switches them off") },
	{ .key = "omci_agent.main.monitor", .trigger = "change", .effect = "live", .owner = "agent", .reader = "omci-utils-ng/src/agent/ag_auth.c",
	  .flags = GK_LUCI | GK_OWNER, .kind = GKF_FLAG, .def = "0|", .side = GKS_MODULE,
	  .meaning = GK_T("1 = the read-only monitoring key is on: an HTTP login that can read the telemetry snapshot and nothing else"),
	  .when = GK_T("the owner's (try refuses it, rc 6): the read-only telemetry login for a monitoring system, on the PON Logger page"),
	  .verify = GK_T("omng agent status monitor.enabled, monitor.ready"),
	  .risk = GK_T("on, that login reads the telemetry snapshot only (no credential, no write)") },
};
const unsigned GPON_KEYS_N = sizeof GPON_KEYS / sizeof GPON_KEYS[0];
const struct gpon_key_bit GK_IOP_BITS[] = {
		{ .bit = 0x01u, .word = "multicast", .known = true, .src = "omcid_mcc.c omcid_me_mcast.c",
		  .stage = "service", .helps = GK_T("TV is set up, but the channels the router asks for do not play."),
		  .tech = GK_T("Forwards multicast without regard to its VLAN and carries channel requests the multicast profile marks unauthorised."),
		  .label = GK_T("TV: pass channel requests the OLT has not authorised, and forward TV whatever VLAN it arrives on"),
		  .detail = GK_T("TV is forwarded VLAN-unaware even where the OLT has named a VLAN for the channels (without the bit that happens only for"
		    " an OLT whose vendor id is ALCL, or while the OLT has named none), and channel requests the profile marks unauthorised are"
		    " carried instead of dropped (only with the bit, on ALCL too)"),
		  .when = GK_T("TV is set up (doc:tv services[]) but the channels the router asks for do not play"),
		  .verify = GK_T("doc:tv watching.channels and their traffic"),
		  .risk = GK_T("channels the OLT did not authorise are passed on") },
		{ .bit = 0x02u, .word = "tcont_keep", .known = true, .src = "omcid_me_datapath.c",
		  .stage = "traffic", .helps = GK_T("The upload stops after a while although the line stays registered."),
		  .tech = GK_T("Keeps a T-CONT whose Alloc-ID the OLT sets to 0xFF or 0xFFFF instead of deleting it."),
		  .untested = true,
		  .label = GK_T("Keep an upstream channel (T-CONT) when the OLT releases it"),
		  .detail = GK_T("a T-CONT whose Alloc-ID the OLT sets to 0xFF or 0xFFFF (de-allocation) is kept instead of deleted"),
		  .when = GK_T("upstream stops after the OLT resets a T-CONT while the line stays in O5 (inspect -- qos_hw: the T-CONT gone; inspect --"
		    " us_grant: no grant)"),
		  .verify = GK_T("inspect -- qos_hw keeps the T-CONT across the OLT's reset"),
		  .risk = GK_T("upstream bandwidth stays held for a T-CONT the OLT meant to free") },
		{ .bit = 0x04u, .word = "ds_discard", .known = true, .src = "omcid_me_vlan.c",
		  .stage = "service", .helps = GK_T("The router receives traffic of VLANs no service uses."),
		  .tech = GK_T("Makes every downstream default rule of the extended VLAN tagging (ME 171) discard once an upstream rule changes tags, except on Huawei and Alcatel-Lucent OLTs."),
		  .untested = true,
		  .label = GK_T("Once a VLAN rule changes upstream tags, drop downstream traffic no rule matches (not on Huawei or Alcatel-Lucent "
		    "OLTs)"),
		  .detail = GK_T("only for an OLT that is neither Huawei (HWTC) nor Alcatel-Lucent (ALCL): when any extended-VLAN row's upstream action "
		    "is not the default one, every downstream default rule discards, so downstream frames no specific rule matches are "
		    "dropped"),
		  .when = GK_T("the router receives downstream frames of VLANs no service needs (inspect -- vlan_hw: the default downstream rules pass)"),
		  .verify = GK_T("inspect -- vlan_hw: the default downstream rules discard"),
		  .risk = GK_T("downstream traffic that only a default rule carried stops") },
		{ .bit = 0x08u, .word = "ds_no_prio", .known = true, .src = "omcid_me_vlan.c",
		  .stage = "traffic", .helps = GK_T("Some downstream traffic does not reach the router while the rest does."),
		  .tech = GK_T("Makes every downstream extended VLAN rule (ME 171) ignore 802.1p priority when matching."),
		  .untested = true,
		  .label = GK_T("Downstream VLAN rules ignore the priority bits (802.1p) when matching"),
		  .detail = GK_T("every downstream extended-VLAN rule's two priority-match enables (outer and inner tag) are cleared: the rules stop "
		    "matching on the 802.1p priority"),
		  .when = GK_T("downstream frames of one priority miss the rule meant for them (inspect -- vlan_hw)"),
		  .verify = GK_T("inspect -- vlan_hw: the downstream rules no longer match on priority"),
		  .risk = GK_T("rules that separate traffic by priority no longer do") },
		{ .bit = 0x10u, .word = "rate_x125", .known = true, .src = "omcid_me_qos.c",
		  .stage = "traffic", .helps = GK_T("A service runs at a small fraction of the plan, about 1/125 of it."),
		  .tech = GK_T("Reads the GEM traffic descriptor's CIR and PIR (ME 280) as kbit/s instead of bytes/s, multiplying them by 125."),
		  .label = GK_T("The OLT's speed limits are in kbit/s: multiply them by 125"),
		  .detail = GK_T("a GEM traffic descriptor's CIR and PIR are multiplied by 125: the OLT's numbers are read as kbit/s instead of G.988's "
		    "bytes/s. Off, the module decides: kbit/s from a Huawei OLT to an ONT presented as HWTC at OMCC 0x80, bytes/s otherwise "
		    "(doc:service_map td_unit says which and why)"),
		  .when = GK_T("a service is limited to about 1/125 of the plan while doc:service_map td_unit reads bytes (doc:qos_prov rates; "
		    "inspect -- qos_hw shaper rates)"),
		  .verify = GK_T("doc:service_map td_unit: unit kbit, by owner; inspect -- qos_hw: the meter rates are 125 times the descriptor's"),
		  .risk = GK_T("on an OLT that sends bytes/s the limits become 125 times too high (no effective limit)") },
		{ .bit = 0x20u, .word = "common_ip", .known = false, .src = "omcid_me_vlan.c",
		  .label = GK_T("Common IP handling for VLAN rules, with Layer 2 metering only"),
		  .detail = GK_T("at each extended-VLAN set-up the packet engine's common IP handling and Layer 2-only metering are switched on; what "
		    "this changes in the traffic is not decoded"),
		  .risk = GK_T("unknown: the effect on traffic is not decoded, and no line is known to need it") },
		{ .bit = 0 } };
#endif

/* THE LOOKUPS (gpon_keys_table.c: no other dependency, so a reader that only needs a flag links the table alone) */
/* the row of key, or NULL */
const struct gpon_key *gk_row(const char *key);
bool gk_flag(const char *key, const char *value);
/* is value (NULL or "" = the option absent) one of the stored forms of the def column (the default)? NULL = the option absent only */
bool gk_def_has(const struct gpon_key *k, const char *value);
bool gk_def_value(const struct gpon_key *k, char *out, size_t cap);
/* the words of a column: a side ("olt", "router", "module"), a judge class ("line", "credential", "router", "tv", "reboot",
 * "host"), a
 * kind ("uint", "num", "enum", "flag", "word", …: the GKF_ name in lower case) — "?" for a value without a word */
const char *gk_side_name(enum gk_side side);
const char *gk_judge_name(enum gk_judge judge);
const char *gk_kind_name(enum gk_kind kind);
/* the flags as `config_onu keys` prints them: decl, secret, luci, olt, owner joined by ',' ("" for none) */
void gk_flags_text(unsigned flags, char *out, size_t cap);

bool gk_keys_tsv(char *out, size_t cap, size_t *len);

/* THE VALIDATOR (gpon_keys.c). get(u, key) answers a related option's value as the caller sees it (the staged one where a
 * change is being made; NULL = absent); get may be NULL (every related option absent). Returns GK_OK, GK_REFUSED (why = the
 * plain reason, without the value when the option is a credential) or GK_UNKNOWN (no row: why says so). */
#define GK_OK 0
#define GK_REFUSED 1
#define GK_UNKNOWN 2
typedef const char *(*gk_get_fn)(void *u, const char *key);
/* THE VALIDATOR BY FORM: value against a form in gk_form_spec's grammar — the form a cell row's `form` gives (a
 * PROFILE_FIELDS cell: `config_onu key_check`'s cell:COORD lines), so the page's validator by kind and this one are the pair the
 * shared vectors prove. The kinds a cell's form has: uint, num, enum, ident, omcc, hex. name = what a refusal names (the cell
 * row's home). Returns GK_OK, GK_REFUSED (why) or GK_UNKNOWN (a form of another kind, or none: why says so) */
int gk_form_check(const char *name, const char *form, const char *value, char *why, size_t cap);
void gk_form_text(const char *form, char *out, size_t cap);
size_t gk_tsv_text(const char *s, char *out, size_t cap);
int gk_check(const char *key, const char *value, gk_get_fn get, void *u, char *why, size_t cap);
/* THE validator ITEM BY ITEM — a list option's value (gk_list_max > 0: a row list, a custom profile's cells or
 * policy) judged as gk_check judges it, each item reported in its order: cb(u, item, len, GK_OK | GK_REFUSED, why) — item points
 * into value (len bytes, no NUL), why = gk_check's own words for that item (NULL when taken). An item its grammar refuses names
 * no COORD / NAME / LAYER.KIND; the LATER of two items naming one is refused. A fault of the value as a whole (a blank at either
 * end, an empty item, a kind the validator does not know: the walk ends there) and more items than the list holds are reported
 * with item NULL. Returns what gk_check returns for the same value (GK_OK = every report taken; "" = GK_OK, nothing reported);
 * GK_UNKNOWN for a key that is no list option (nothing reported). omcid's profile_resolve answers checks[] with it */
typedef void (*gk_item_fn)(void *u, const char *item, size_t len, int verdict, const char *why);
int gk_check_items(const char *key, const char *value, gk_item_fn cb, void *u);
/* the format as plain words ("a number from 1 to 3", "one of: pptp, veip", …), for the reference and the key table */
void gk_format_text(const struct gpon_key *f, char *out, size_t cap);
/* THE validator's words for a text of key it refuses — "it is not " and the row's format text — never the
 * text itself (a refused text may be anything: owner.json's why, omcid.json's omcc_version.rejected / log.level_rejected) */
void gk_refused_words(const char *key, char *out, size_t cap);
/* the word of a GKF_ENUM row's list that value names — the row's own spelling (a row of lo 1 is read in any
 * case) — into out (cap bytes): true; false when THE validator does not take value as one of them (or key is no enum) */
bool gk_enum_word(const char *key, const char *value, char *out, size_t cap);
bool gk_num(const char *s, unsigned *out);
void gk_lct_device(char *out, size_t cap, const char *netifd_dev, const char *device, const char *ifname);
void gk_form_spec(const struct gpon_key *f, char *out, size_t cap);
/* the most items of a list (GKF_PROW, GKF_PCELL, GKF_PPOLICY, GKF_UCELL: hi), 0 for an option that is no list */
unsigned gk_list_max(const struct gpon_key *f);
/* the longest ITEM a list takes, in bytes: a row of the row grammar (longer is no row of any kind), a custom profile's cell
 * (COORD=VALUE: 7.0.5 with every byte of its 25 written \xHH is 106) */
#define GK_PROW_ITEM_MAX 95u
#define GK_PCELL_ITEM_MAX 127u
struct gk_ucell { unsigned short cls, inst; unsigned char attr, len; unsigned char b[20]; };
#define GK_UCELL_KINDS 6u
unsigned gk_ucell_width(unsigned cls, unsigned attr);
bool gk_ucell_kind(unsigned i, unsigned *cls, unsigned *attr, unsigned *width);   /* the i-th coordinate kind (0..GK_UCELL_KINDS) */
bool gk_ucell_parse(const char *item, struct gk_ucell *out, char *why, size_t cap);
enum gk_card_src { GK_CS_NONE = 0, GK_CS_SERIAL, GK_CS_SERIAL_VENDOR, GK_CS_ONT_VERSION, GK_CS_EQUIPMENT_ID, GK_CS_VENDOR_ID,
		   GK_CS_MAC, GK_CS_EMPTY, GK_CS__N };
const char *gk_card_src_word(unsigned s);
int gk_card_src_of(const char *w);
bool gk_card_src_fits(unsigned s, unsigned width);
int gk_ucell_kind_of(unsigned cls, unsigned attr);
/* what a list names AT MOST ONCE — a custom profile's cell (its COORD), policy item (its NAME) or switch (its
 * LAYER.KIND) — of one item of f into id (cap bytes): true; false for an item of a list without the rule, or no such item */
bool gk_list_item_id(const struct gpon_key *f, const char *item, char *id, size_t cap);
/* the form of cell COORD's value (PROFILE_FIELDS: its own form, else its option's — gk_form_spec) into out, and
 * whether the cell is one of the six common ones (*common, may be NULL): true; false = not a cell of the identity, or its form
 * does not fit cap bytes */
bool gk_cell_form(const char *coord, char *out, size_t cap, bool *common);
/* the buffer a cell's form needs at most: every cell row's form is a constant of the tables (no runtime list, as a persona
 * row's is) — keys_test CF checks each one against it */
#define GK_CELL_FORM_MAX 128u
/* a custom profile section's name — u_ + 1 to 22 of a-z 0-9 _ (the prefix reserved: no fixed section starts so) */
bool gk_profile_section(const char *name, size_t n);
/* key gpon.u_NAME.OPTION -> OPTION (a pointer into key), NAME into section (cap bytes, may be NULL); NULL for any other key */
const char *gk_profile_option(const char *key, char *section, size_t cap);

struct gk_cmp_side { const char *value, *hex; };
enum { GK_CMP_NONE = 0, GK_CMP_SAME, GK_CMP_DIFFERS };
int gk_compare(const char *form, const struct gk_cmp_side *owner, const struct gk_cmp_side *model);
/* two values of one form, equal by MEANING, not spelling: num (decimal or 0x hex: 16 = 0x10 = 016), uint / omcc (decimal: 016 =
 * 16), hex (the digits' case), ident:N (the N bytes the field holds: \x41 = A, a trailing \0 = the padding the grammar adds),
 * enumi (the word in any case: VEIP = veip); every other form (enum, text, file …) by its spelling. A value its form refuses
 * compares by its spelling */
bool gk_form_same(const char *form, const char *a, const char *b);
/* the items a value of a row list holds (blank-separated words; "" = 0) */
unsigned gk_list_items(const char *value);
/* GKF_PERSONA: the device names of the INSTALLED persona library, '|' separated ("fgw6|ma5671a_own|…"), as the program
 * learned them — omcid from the library it loaded (omcid_library.h), config_onu by asking omcid (`omcid --library-names`: THE
 * loader, the shipped library + the local profiles; gk_library_names_set below). NULL = none known: gk_check then takes only
 * auto and generic for gpon.onu.persona (the form "enum:auto|generic") — a writer never accepts a name the reader would not
 * find. The copy is kept in a static buffer (the library's own caps: 192 devices + the local profiles, a name of at most 24
 * characters); false = it did not fit or a name is not a library name (a-z first, then a-z 0-9 _, at most 24; never auto or
 * generic): nothing is kept */
#define GK_PERSONA_LIST_MAX 4992u      /* 192 x 26 */
bool gk_persona_devices_set(const char *list);
const char *gk_persona_devices(void);   /* the list kept (NULL = none known) */
bool gk_persona_name_ok(const char *s);  /* a device name by the library's rule (omcid_library.c name_ok) */
/* the answer of `omcid --library-names` (one line per name: "d DEVICE") -> the list above. NULL, or a line of another shape, or a
 * name the rule refuses, or a list that does not fit: the list set to NULL (none known), false */
#define GK_LIBRARY_NAMES_MAX 8192u     /* the most bytes that answer holds: (2 + 24 + 1) x (196 devices + 64 stacks) = 7020 */
bool gk_library_names_set(const char *text);
bool gk_needs_library(const char *key, const char *value);

#endif
