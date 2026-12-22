// SPDX-License-Identifier: Apache-2.0
// GENERATED from omci-utils-ng/src/common/gpon_keys.h — DO NOT EDIT.
// Every help text and switch label the GPON pages take from the module at run time (GPON_KEY_GUIDE detail parts,
// GPON_KEY_BITS labels; gpon.js keyText / profileTables translate them), as _() literals, so that LuCI's i18n-scan.pl extracts each
// one as a msgid for the translation pass. Never loaded, never installed (luci.mk ships htdocs/ and root/ only).
'use strict';

// gpon.onu.uni_type
_('Match the port type to the operator\'s ONT. Some OLTs reject the other type.\nChoose PPTP for a fibre box with an Ethernet port connected to a separate router. Choose VEIP for a virtual port inside a combined ONT and router. Each type has its own MIB template. MIB Template (Expert mode) offers other operators\' variants. The MIB page shows the active template.');
_('It changes only what the OLT sees; the services reach the router either way.');
_('Port type presented to the OLT');
_('The line registers, but the OLT refuses the module\'s Ethernet port.');
_('Presents the Ethernet port as a PPTP Ethernet UNI (ME 11) or as a VEIP (ME 329), each with its own MIB template.');
// gpon.onu.mib_file
_('Each port type has a default template. Other supplied templates reflect different operators\' ONTs and may change the Ethernet port slot, upstream schedulers or phone ports. Choose one only if a set-up guide for this line names it. The MIB page shows the active template.');
_('MIB template');
_('The line registers, but the OLT keeps requesting items this module does not have.');
_('Loads another MIB template from /etc/mibs: another port numbering, other upstream schedulers or phone ports in the MIB the OLT uploads.');
// gpon.onu.omcc_version
_('Change this decimal OMCI version only if the operator\'s own ONT reports a different value.\nThe module announces and runs the version set here. When off, it runs 160, the G.988 baseline. It announces the model\'s or maker\'s version (133 for Huawei), falling back to 160. Versions 161-164 are later G.988 revisions. Versions 176-180 also announce the extended message set. Features added by running 161-164 or 177-180 include IPv6 (MLD) multicast and, unless the model specifies otherwise, ONU-G\'s logical ONU ID attributes in the upload. Versions 128-134 and 150 (G.984.4) use the older VLAN filter table, which filters only one direction for some operations.');
_('OMCC version');
_('The OLT repeatedly switches the module off shortly after registering it.');
_('Sets the OMCC version the module reports in ONU2-G (attribute 2) and runs, for example 128 (0x80) instead of the model\'s or the maker\'s own.');
// gpon.onu.pon_slot
_('Leave empty unless the Connection page reports that the OLT requested another slot. Enter the number shown there.\nThe OLT locates the Ethernet port by slot and port number, here slot 1, port 1. Operators\' ONTs may use other slots, often slot 10.\nThe number is written into the MIB file omcid loads for the Ethernet port, card and downstream queues. Only what the OLT sees changes. Services still reach the router.');
_('Ethernet port slot');
_('The line registers, but the OLT looks for the Ethernet port in another place.');
_('Moves the Ethernet port and the entities of its slot (ME 11, 329, 264 and the related ones) from slot 1 (0x01PP) to the given slot in the MIB the OLT uploads.');
// gpon.onu.veip_layout
_('The OLT sees the virtual port (VEIP) in slot 1 (0x0101) with Stock, as in the original firmware.\nPRX126 / 8311 uses slot 14 (0x0e01), as on the WAS-110 module with the 8311 firmware. Choose it only if the line expects that module.\nOnly the slot reported to the OLT changes. Services reach the router either way. This setting is ignored if you choose a MIB template explicitly. If set, "Ethernet Port Slot" below overrides slot 14.');
_('VEIP layout');
_('The line registers, but the OLT looks for the virtual port at slot 14.');
_('With a VEIP and the automatic template, numbers the VEIP (ME 329) 0x0E01 and sets its TCP/UDP config pointer to 0xFFFF.');
// gpon.onu.ip_hosts
_('Some OLTs (ZTE) provision several internet connections on the ONT, one per IP host. The module offers one IP host.\nFor extra hosts it responds to the operator as the selected device would. The router runs those connections. The Connection page offers a host count when needed.');
_('IP hosts offered');
_('The line registers, but the OLT keeps retrying settings for more internet connections than the module offers.');
_('Adds IP host config data instances (ME 134) to the MIB the OLT uploads, up to 10; the module runs no interface on the added ones.');
// gpon.onu.olt_fw_download
_('The module never installs firmware sent by the operator. It keeps the current firmware and settings.\nWith "Download and keep it" (default), the module checks the download and keeps a copy in memory if space permits. You can download it from the Connection page. The image is never written to flash. When the OLT requests activation, the module reports the new version to prevent another download.\nWith "Refuse", the module reports failure and some OLTs repeatedly resend the image.');
// gpon.onu.olt_fw_version
_('When the operator sends firmware, the module reads the version from the image if possible and reports it to the OLT as the operator\'s ONT would after installation. If the Connection page reports an unreadable version or the version is wrong, enter the version shown by that firmware on the operator\'s ONT. This applies immediately to the last image pushed by the OLT and to the next push.\nUse "\\xHH" for a byte you cannot type.');
_('Firmware version to report');
_('The OLT repeatedly pushes the same firmware image to the module.');
_('Sets the version the software image (ME 7) reports for the image the OLT last pushed, where the version read from the image is missing or wrong.');
// gpon.onu.power_saving
_('Never (the default): the module stays awake, whatever the OLT requests.');
_('Follow the OLT: the module uses the power-saving mode the OLT sets. Not yet tried on a line.');
_('Power saving');
// gpon.onu.olt_image_sink
_('The module never installs firmware sent by the operator. It can stream images of any size to a computer without holding the entire image in memory. Enter tcp://HOST:PORT for a listener such as nc -l PORT > image.bin, tftp://HOST/NAME for a TFTP server accepting uploads or ftp://USER:PASS@HOST/DIR/ for an FTP server. The computer must be listening before the push starts. The Connection page shows the last result. Leave empty (default) to send nothing automatically. You can still fetch the firmware with ssh root@MODULE omng olt_image follow --wait > image.bin.');
// gpon.onu.vendor_id
_('The maker code read by the OLT is the first 4 letters of the serial number on the operator\'s ONT. Examples include HWTC (Huawei), ALCL (Nokia/Alcatel-Lucent) and ZTEG (ZTE). Disable this setting to send the model\'s value.\nUse "\\xHH" for bytes you cannot type and "\\0" for trailing padding.');
// gpon.onu.equipment_id
_('Enter the model name from the sticker on the operator\'s ONT, for example HG8245H (up to 20 characters). The OLT reads this name. Some OLTs serve only their own models. A recognised model also determines how the module responds. Disable this setting to send the model\'s value.\nUse "\\xHH" for bytes you cannot type and "\\0" for trailing padding.');
// gpon.onu.ont_version
_('The OLT reads this hardware version. Find it under Device Information on the operator\'s ONT web page. Enter up to 14 characters. Disable this setting to send the model\'s value.\nUse "\\xHH" for bytes you cannot type and "\\0" for trailing padding.');
// gpon.onu.omcid_version
_('The OLT reads this software version. Some OLTs accept only versions from their own ONTs. Find "Software version" on the operator\'s ONT web page (for example V5R019C10S125). Enter up to 14 characters. Disable this setting to send the model\'s value.\nUse "\\xHH" for bytes you cannot type and "\\0" for trailing padding.');
// gpon.onu.omcid_version2
_('Some operators check the second software image too. Enter the second version reported by the operator\'s ONT. Disable this setting to send the model\'s value.\nUse "\\xHH" for bytes you cannot type and "\\0" for trailing padding.');
// gpon.onu.persona
_('Automatic chooses the model from the Vendor ID and Equipment ID, and the module answers the OLT as that model does. Choose another only if the OLT refuses the module with the automatic choice.\nA model whose IDs differ from the ones on this tab may itself be refused.');
_('The operator\'s ONT model');
// gpon.onu.omci_loid
_('Some OLTs authenticate by Logical ONU ID (LOID) alone or alongside the SN. This is common with some operators in Asia. Copy up to 24 characters from the operator\'s original ONT or provisioning data.\nThe module always sends a configured LOID to the OLT. Leave empty if the operator authenticates by SN or PLOAM password.');
// gpon.onu.omci_lpwd
_('The LOID password (also called check code). Only used together with LOID authentication. Up to 12 characters.');
// gpon.onu.omci_log_level
_('Detail of the OMCI log: 0 = everything, 3 = errors only (the default), 4 = off. Lower levels fill the log in RAM; use 0-1 only while troubleshooting.');
// gpon.onu.omci_log_to_console
_('Sends the OMCI log (the GPON service\'s) to the serial console instead of /tmp/log/omcid_debug. Without a serial console the log stays in /tmp/log/omcid_debug and the system log.');
// gpon.onu.failsafe_delay
_('The module stays off the operator\'s network for this many seconds after boot. Use this time to undo a setting on this page that caused the OLT to reject or disconnect the module.\nApplies from the next boot.');
// gpon.onu.omci_record
_('The 128 KiB log in RAM stores every message exchanged with the OLT in full, with a timestamp. It is lost at reboot. The Connection and MIB pages read it.\nReports and recordings "for sharing" always omit the serial number, LOID and passwords. Without consent to personal data, reports also mask identity and address values while preserving the service structure.');
// gpon.onu.mgmt_vlan
_('Some operators require the module to have an address on a separate management VLAN before providing internet access. Enter the management VLAN here. Do not enter the internet VLAN. The module requests its own address without affecting router traffic.\nChanges under Network › Interfaces are reverted. Leave empty to disable this setting.');
_('Management VLAN');
_('The line is registered, but no service starts until the module itself has an address on a management VLAN.');
_('Terminates the given VLAN on the module with a DHCP client of its own, apart from the router\'s traffic.');
// sfp_eeprom.default.allow_host_boot_env
_('The host router can send commands through the module\'s EEPROM (time of day, serial console). Some also change how the module boots.\n"Off" (default) blocks and logs boot changes but allows other commands. "On" allows boot changes too.');
// sfp_eeprom.default.a0_br_nominal
_('The module reports a nominal bit rate to the router (EEPROM page A0h, in units of 100 Mbit/s). Factory data reports 1.2 Gbit/s although the module runs at 2.5 Gbit/s. A router using that value links at 1 Gbit/s.\nAutomatic (empty, the default) reports 2.5 Gbit/s unless "Link speed to the router" is 1 Gbit/s.\nChoose Factory to restore the factory value if the link fails after a change.\nWhere the board\'s own EEPROM chip answers the router (Zyxel PMG3000-D20B and Nokia boards), a number is written only if "Store these values in the module\'s chip" is enabled. Automatic leaves the chip unchanged. Not yet tried on such a board. The router gets the new value at the module\'s next power-on or when it reads the module again.');
_('Speed shown to the router');
_('The router links at 1 Gbit/s on a 2.5 Gbit/s port.');
_('Sets the nominal bit rate of EEPROM page A0h (byte 12, in units of 100 Mbit/s), which a router may trust to choose its link speed.');
// gpon.onu.host_link
_('Automatic suits nearly every router. Choose a speed only when the link does not hold or settles at the wrong one.\nThe router must run the same speed. A router that takes the speed from the module reads it when it starts: restart the router after the change, or set the speed on the router\'s port.\nThe change is a trial: if you do not keep it, because the module cannot be reached any more, it goes back by itself.');
_('Link speed to the router');
_('The link to the router does not come up, or comes up at the wrong speed.');
_('Automatic follows the router: the module tries 2.5 Gbit/s and 1 Gbit/s until the link holds. A fixed speed ends that search and is also the speed the module shows the router in its EEPROM.');
// sfp_eeprom.default.a0_enh_options
_('The enhanced option flags (EEPROM page A0h, byte 93) tell the router which signals it can read over I2C. Bit 6 covers TX disable, bit 5 TX fault and bit 4 loss of signal. A router without the corresponding SFP pin polls over I2C. A failed read can appear as a fault and bring the link down.\nClearing a bit hides that state from routers without the pin. Routers with the pin are unaffected.\nFactory (empty, the default) uses the factory value, for example 0xE0 (bits 7, 6 and 5).\nThis setting has no effect if the board\'s own EEPROM chip responds to the router.');
_('Status signals shown to the router');
_('The router intermittently drops its link to the module on its own.');
_('Sets the enhanced options of EEPROM page A0h (byte 93), which tell a router whose SFP cage lacks the TX fault and loss of signal pins to poll those states in page A2h instead.');
// sfp_eeprom.default.write_protect
_('Protection prevents the router from changing the identity and settings it reads from the module\'s EEPROM. The router can still use the user area and switch the laser off. The original firmware leaves protection off.');
// sfp_eeprom.default.a0_source
_('With Automatic (the default), the module checks A0h at boot before responding on the router\'s I2C bus. The router reads the identity from a responding chip unless it is blank (every byte 0xFF). If the chip is blank or absent, the emulated EEPROM responds. If the check is inconclusive, emulation waits for the router\'s first read and responds only if no other device does.\n"The module\'s own EEPROM chip" disables the emulated identity, so the router no longer receives the fields above. If nothing else responds at A0h, this choice is ignored so the router still receives an identity.\n"Emulated" supplies the emulated identity. To prevent simultaneous responses, the module ignores this choice if a chip holds valid module data.');
_('Identity source');
_('The router does not recognise the module, or reads the wrong identity from it.');
_('Chooses what answers the router at EEPROM page A0h, the board\'s own EEPROM chip or the emulated one, instead of the choice made at boot.');
// sfp_eeprom.default.chip_write
_('If the board\'s own EEPROM chip responds to the router at A0h, the router only receives vendor fields written to that chip. When enabled, Save & Apply writes the six vendor fields and both checksums. It also writes the bit rate if "Speed shown to the router" contains a number. No other fields change. The module keeps the original chip contents. After a power loss, it completes any interrupted write at the next boot. On the Zyxel PMG3000-D20B the boot loader reloads the chip from the U-Boot environment at every power-on. The module updates that copy first so the values persist.');
// gpon.onu.nSerial
_('Disconnect the operator\'s ONT first. Two devices with the same serial number on one fibre conflict.\nThe OLT uses this number to identify the module. Copy it from the ONT label as 4 letters and 8 hex digits (HWTC1234ABCD) or in the 16-digit form (485754431234ABCD), converted automatically.\nLeave empty to keep the stored serial number. A serial number written by the router overrides this setting.');
// gpon.onu.ploam_password
_('The registration password (also called SLID or registration ID) some operators check when the module connects. Enter it as the operator supplied it; the line under the field shows the 10 bytes sent.\nA password the router writes into the module replaces this setting.');
_('No password from the operator: leave it empty, and the module sends ten zero bytes. Some OLTs expect ten "0" characters (0x30, the module\'s factory value) or ten spaces (0x20) instead: if registration fails with an empty password, try those.');
// gpon.onu.ploam_password_fmt
_('Use Text for up to 10 characters as typed. Shorter passwords are padded with zero bytes.\nUse Hex for passwords supplied in hex or containing bytes you cannot type. Enter 20 hex digits. Shorter values prefixed with 0x (for example 0x1234) are padded with zeros.\nSwitching formats preserves the same bytes. The line below the password shows the 10 bytes sent.');
// gpon.onu.uvlan
_('The module adds this VLAN tag to untagged frames from the router towards the operator and removes it on return.\nLeave empty for automatic selection. The module keeps the operator\'s rule if it reaches a service. Otherwise it finds the VLAN itself. The Connection page shows which VLAN is used.\nEnter a value to override it, or "u" to forward frames untagged.');
// gpon.onu.tvlan
_('Enter up to 16 comma-separated "router:operator" VLAN pairs. Use VLAN 0-4094, "u" for untagged, "@0-7" for priority, "@8" for the router\'s priority and "x:V" to block delivery of operator VLAN V to the router.\nFor example, 2:41,3:43,4:u,5:44@5,x:46 maps router VLAN 2 to operator VLAN 41, 3 to 43, 4 to untagged and 5 to 44 with 802.1p priority 5. Operator VLAN 46 is blocked towards the router.\nWith "S.V:V" (for example 200.41:41), the router sends and receives double-tagged frames with operator VLAN V inside VLAN S (TPID 0x8100). The module removes VLAN S towards the operator.\nUse "R:V.R" (for example 100:1001.100) if the operator requires VLAN R inside VLAN V and the router cannot double-tag. The router sends and receives VLAN R alone. The module adds outer VLAN V (TPID 0x8100) towards the operator and removes it towards the router. A router that double-tags needs no such pair.\nUse "u:V.R" (for example u:1001.100) for an untagged router port. The module adds VLAN V with VLAN R inside (TPID 0x8100, priority 0) towards the operator and removes both towards the router. Use only one such pair per router port. Do not combine it with a PVID.\nUntagged frames from the router pass unchanged unless a PVID or a u:V.R pair is set.');
_('VLAN translation');
_('A service is set up, but nothing it sends reaches the OLT.');
_('Re-marks the service\'s upstream 802.1p priority (router:operator@priority) to one for which the OLT\'s 802.1p mapper (ME 130) has a GEM port.');
// gpon.onu.vlandebug
_('For troubleshooting, log the settings service\'s commands and failures in Status › System Log on every run. The log also includes the GPON monitor\'s commands during its first five rounds after start-up. Leave off otherwise.');
// gpon.onu.disable_rx_los_status
_('"On" (default) reports a signal to the router even without fibre, keeping the LAN link and this page accessible.\n"Off" reports loss of signal when the fibre is down, as in the original firmware. Many routers then disable the port.\nApplied immediately on Save & Apply.');
// gpon.onu.ignore_rx_loss
_('The driver ignores "PLOAM Rx - message lost" events instead of restarting the link. Enable only if the system log shows this message during brief disconnections. Disable again if the disconnections continue.');
_('Ignore PLOAM receive losses');
_('The line drops briefly and repeatedly, while the system log reports lost PLOAM messages.');
_('Makes the driver ignore events of lost PLOAM messages instead of restarting the link.');
// gpon.onu.o1_watchdog
_('Arms the ONU driver\'s "stuck in O1" watchdog; only calibrated modules can arm it. It triggers after about 2 minutes in O1 (initial) with light present but no synchronisation with the OLT\'s downstream signal. The module logs "Reboot forced due GTC stuck in O1" and reboots cleanly.\nThe watchdog does not trigger without light or during registration or operation (O2-O5).\nOff by default. If the cause persists, such as a degraded or incompatible fibre signal, the module reboots every few minutes. Applied immediately on Save & Apply.');
_('Reboot when light is present but unsynchronised');
_('Light is present, but the module does not start registering until it is restarted.');
_('Reboots the module after about 2 minutes in O1 (no downstream synchronisation) while light is present.');
// gpon.onu.lan_watchdog
_('The module always monitors the LAN port. If upstream traffic stops immediately after receive errors, the log shows "LAN upstream traffic stuck!"\nWith "Off" (default), it only logs the event, at most once a minute.\nWith "On", it also reboots once. A burst of bad frames followed by one quiet second can trigger the check. A reboot would then interrupt a working link. The original firmware froze until the hardware watchdog reset it. Applied immediately on Save & Apply.');
_('Reboot when LAN upstream is stuck');
_('Traffic from the router stops after receive errors, and only a restart brings it back.');
_('Reboots the module once when the driver finds the LAN upstream path stuck after receive errors.');
// gpon.onu.lan_policer
_('Limits traffic from the LAN to the module itself (this web page and SSH). The router\'s internet traffic is unaffected. The original firmware\'s limit of about 1,000 frames per second can stall pages.\n"Off" (default) sets no limit.\n"On" applies the two values below.\nApplied immediately on Save & Apply.');
// gpon.onu.lan_policer_cir
_('The sustained rate of the limit, in the packet engine\'s own unit (not bit/s). Empty = 8000000, the original firmware\'s value (about 1,000 frames per second whatever their size); higher lets more through. From 3 to 312500000.');
// gpon.onu.lan_policer_cbs
_('How much may arrive at once above the rate before frames are dropped, in the packet engine\'s own unit. Empty = 240000, the original firmware\'s value. From 1 to 1048575.');
// gpon.onu.sn_power_cycling
_('Use only if the OLT requests serial numbers but never registers the module. The signal reaching the OLT may be too weak or too strong.\nWith "On", the module starts at the requested power and changes it every 10 serial number responses until registration (full, −3 dB, −6 dB, then full again). Later OLT power commands still apply.\n"Off" (default) keeps the requested level, as in the original firmware. If the OLT already receives the signal, stepping only delays registration. Applied immediately on Save & Apply.');
_('Discovery power stepping');
_('The line stops at Registered: the OLT requests the serial number but never accepts the module.');
_('Until an ONU-ID is assigned, steps the launch power full, -3 dB and -6 dB every 10 serial number responses.');
// gpon.onu.power_level
_('The OLT can ask the module to transmit at a lower power. Switch this on to keep normal power. Off by default.');
// gpon.onu.start_offset
_('The OLT uses one of two upstream timing schemes.\nAutomatic (default) adjusts the module\'s timing when the OLT\'s grants are refused.\n"As the original firmware" adjusts it only when the OLT restarts registration.\nIf Automatic fails to find the correct timing, force one scheme with "Always with the header offset" or "Always without an offset".\nApplied immediately on Save & Apply.');
_('Upstream grant timing');
_('The upload is far below the plan, and the line does not drop.');
_('Forces the BW-map start offset scheme (with the header offset, without an offset, or changed only on deactivation) instead of the automatic one.');
// gpon.onu.start_offset_learn
_('The module saves the upstream timing that worked with this OLT for the next boot. It keeps checking and adjusts the timing automatically if needed.\nWith "Off", each boot starts with the original firmware\'s timing.\nChanges apply at the next boot.');
// gpon.onu.pon_load_sweep
_('The fibre to this home is shared with other homes.\nOn: the module measures how busy the whole fibre is downstream. To do so, its chip briefly accepts the other homes\' traffic as well, a small part at a time, counts it and discards it immediately: that traffic is never read, kept or passed on, and only one total figure remains. A safety check switches the measurement off automatically at the first sign that it could disturb this home\'s own service; it then stays off until the option is switched off and on again or the module restarts.\nOff (default): this module\'s own traffic, the shared TV and the upstream are still measured. Applied immediately on Save & Apply.');
// gpon.onu.us_pause
_('Automatic uses it when the link to the router runs at 2.5 Gbit/s. It has an effect when the router accepts PAUSE frames (flow control) on the port the module is in. The module asks for that when the link is negotiated, and a router that offers it switches it on by itself. Where the router declines, or the link is not negotiated and the router ignores the frames, PAUSE reception has to be switched on at the router.\nOn a 1 Gbit/s link choose On only if the line\'s download speed is not above 1 Gbit/s: a faster download would fill the module\'s memory too and hold the router back.\nChoose Off if the router\'s link becomes unstable.');
_('Hold the router back when the upload queue fills');
_('Uploads to far servers are much slower than to near ones.');
_('The module\'s upload queue is short. When the module\'s packet memory fills, it sends the router Ethernet PAUSE frames, so the router holds the packets instead of the module dropping them.');
// gpon.onu.line
_('The module leaves the PON as if the fibre were unplugged: the laser is off and there is no service until this switch is turned off.');
// gpon.onu.host_shaper
_('The operator can access the module over a management VLAN on the fibre, for example for TR-069. The original firmware limited this path to 512 kbit/s. By default this module sets no limit.\n"On" applies the two values below.\nThis does not affect the router\'s internet, TV or voice traffic, this page or SSH access from the router. Applied immediately on Save & Apply.');
// gpon.onu.host_shaper_rate
_('The sustained rate of the limit, in kbit/s. From 20 to 2500000.');
// gpon.onu.host_shaper_burst
_('How many bytes may arrive at once above the rate before the limit holds them back. From 1 to 16777215.');
// network.host_dev.macaddr
_('The MAC address of the module\'s own IP host, which the OLT reads. It is the address of the host interface: change it on Network › Interfaces › Devices.');
// gpon.onu.lldp_mndp
_('Enable this to find the module\'s address in the router\'s neighbour list (for example MikroTik IP › Neighbors) or to document the network.\nEvery 30 seconds the module announces its hostname, model, firmware version and management interface address and MAC via LLDP (IEEE 802.1AB) and MNDP (MikroTik neighbour discovery). No information about the fibre link, operator or GPON credentials is sent. Nothing is sent towards the fibre.\nOff by default, with no announcements. Applied immediately on Save & Apply.');
// gpon.onu.asc
_('The serial console uses SFP edge pins (3.3 V UART). On the Huawei MA5671A family, a host may interpret console signals as a transmitter fault (TX_FAULT). On the Nokia G-010S-A, the console uses the module-present and TX_DISABLE pins. While it is enabled, routers that check module-present cannot detect the module.\nSave & Apply switches the pins immediately where supported (G-010S-A). Otherwise the change applies at the next boot. The module retains this setting so the console can be used for recovery.');
// gpon.onu.rebootdirect
_('For a one-shot reboot, set a delay in seconds below and select Save & Apply. Without a delay, nothing happens. The setting clears at the next boot.');
// gpon.onu.rebootwait
_('Seconds to wait before the one-shot reboot. 60-300 is recommended.');
// gpon.onu.tryreboot
_('Reboots the module when it stays unregistered (out of O5, the operation state) after the fibre is connected, up to the attempt limit below. Off by default.');
_('Reboot when not registered');
_('The line stays unregistered for long periods after the fibre is connected, and a restart brings it back.');
_('Reboots the module when it stays out of O5 with the fibre connected, up to the number of attempts set on ONU Configuration.');
// gpon.onu.totalrebootwait
_('How many consecutive checks must find the ONU out of O5 before it reboots. 5-10 is recommended.');
// gpon.onu.totalreboottry
_('Maximum number of automatic reboots while the ONU cannot reach O5, after which it stops trying. 5-10 is recommended.');
// gpon.onu.lct_restart_try
_('If both addresses below stop responding, the module switches its LAN port (the router link) off for 5 seconds and on again. Enter both addresses. Set "Checks Before LAN Port Restart" and "LAN Port Restart Attempts" to at least 1 each. Off by default.');
_('Restart LAN port when unreachable');
_('The link to the router stops passing traffic, and only a link restart brings it back.');
_('Switches the LAN port off for 5 seconds and on again when both track addresses set on ONU Configuration stop answering.');
// gpon.onu.total_lct_try
_('After this many LAN port restarts, failures are only logged until the monitor restarts. With 0 or an empty field, the port never restarts. 5-10 is recommended.');
// gpon.onu.total_lct_wait
_('How many consecutive failed checks are tolerated; the next one restarts the LAN port. 0 or empty switches the check off. 5-10 is recommended.');
// gpon.onu.trackip1
_('Use an IPv4 address that always responds to pings, such as the router\'s LAN address. The LAN port restarts when both track IPs are unreachable, so a wrong address can cause restarts. Avoid leading zeros. The monitor skips addresses such as 010.0.0.1.');
// gpon.onu.trackip2
_('A second IPv4 address to ping. The LAN port restarts only when both track IPs fail.');
// gpon.onu.disable_sigstatus
_('This option disables the fibre-loss check and "Restore Defaults After 5 Signal Losses". It also cancels any pending restore. Off by default, so the check runs.');
// gpon.onu.los_restore
_('After 5 fibre signal losses within the window below, the signal must return for 10 seconds. The module then restores the defaults and reboots. Another loss during those 10 seconds or disabling the fibre-loss check cancels the restore. The module\'s address and netmask return to the defaults, and its gateway is removed. The root password is removed. The module keeps its MAC address. Off by default.');
// gpon.onu.los_restore_window
_('The monitor service measures the window from the first signal loss. All 5 losses must occur and the signal must return within this window. Enter 10-86400 seconds. The default is 600 (10 minutes).');
// gpon.onu.cop_reboot
_('Reboots the module when the packet engine\'s self-check reports an error. Off by default: the error is only logged.');
_('Reboot on COP error');
_('Traffic stops while the packet engine keeps reporting a self-check error.');
_('Reboots the module when the packet engine\'s COP check reports an error, instead of only logging it.');
// gpon.onu.fifo_overflow_action
_('If the GPON service stops reading driver events (PLOAM, alarms, link changes), the queue overflows. Choose what happens after more than 25 new "FIFO[device] overflow" lines in the kernel log.\n"Restart the GPON service" (default) registers the module with the OLT again, at most once every 5 minutes.\n"Reboot the module" restarts the entire module in about 75 seconds, as the original firmware did.\n"Only log it" records one line per episode and takes no other action.\nApplied within a second on Save & Apply.');
_('On event queue overflow');
_('The module keeps losing the OLT while the system log shows event queue overflows.');
_('Chooses what follows an overflow of the driver\'s event queue (FIFO overflow): restart the GPON service, reboot the module, or only log it.');
// gpon.onu.enable_txstatus
_('Leave this off unless you have confirmed the laser stays off unexpectedly. The laser emits invisible infrared light. When enabled, the monitor switches the laser back on if it stays off after an emergency stop from the OLT (O7) or after power saving. A laser switched off deliberately or already off when the monitor started stays off.');
_('Laser auto re-enable');
_('The line does not come back after the OLT stopped the module, because the laser stays off.');
_('The monitor switches the laser back on when it finds it off after an emergency stop (O7) or power saving.');
// gpon.onu.rebootlog
_('Saves a debug log to /root/ before an automatic reboot, so the cause can be read afterwards. It is written to flash, so enable it only while investigating.');
// gpon.onu.olt_fw_guard
_('This firmware never installs the operator\'s firmware, with or without the safety net. The safety net is a second line of defence: it stops the GPON service from writing firmware to flash or choosing which firmware starts.');
_('On: the GPON service cannot write firmware to flash or choose which firmware starts.');
_('Off: only the safety net is off. The module still never installs the operator\'s firmware.');
// iop_mask 0x01 multicast
_('TV: pass channel requests the OLT has not authorised, and forward TV whatever VLAN it arrives on');
_('TV is set up, but the channels the router asks for do not play.');
_('Forwards multicast without regard to its VLAN and carries channel requests the multicast profile marks unauthorised.');
// iop_mask 0x02 tcont_keep
_('Keep an upstream channel (T-CONT) when the OLT releases it');
_('The upload stops after a while although the line stays registered.');
_('Keeps a T-CONT whose Alloc-ID the OLT sets to 0xFF or 0xFFFF instead of deleting it.');
// iop_mask 0x04 ds_discard
_('Once a VLAN rule changes upstream tags, drop downstream traffic no rule matches (not on Huawei or Alcatel-Lucent OLTs)');
_('The router receives traffic of VLANs no service uses.');
_('Makes every downstream default rule of the extended VLAN tagging (ME 171) discard once an upstream rule changes tags, except on Huawei and Alcatel-Lucent OLTs.');
// iop_mask 0x08 ds_no_prio
_('Downstream VLAN rules ignore the priority bits (802.1p) when matching');
_('Some downstream traffic does not reach the router while the rest does.');
_('Makes every downstream extended VLAN rule (ME 171) ignore 802.1p priority when matching.');
// iop_mask 0x10 rate_x125
_('The OLT\'s speed limits are in kbit/s: multiply them by 125');
_('A service runs at a small fraction of the plan, about 1/125 of it.');
_('Reads the GEM traffic descriptor\'s CIR and PIR (ME 280) as kbit/s instead of bytes/s, multiplying them by 125.');
// iop_mask 0x20 common_ip
_('Common IP handling for VLAN rules, with Layer 2 metering only');
// the identity's tables (common/profile_fields.h: `config_onu keys` group / cell / word / fact rows)
_('Custom profiles');
_('A custom profile changes values of a model without changing the model. The profile in use is the one the module answers with.');
_('Presented values');
_('Values the OLT reads besides the label values. Each one here replaces the model\'s.');
_('Ports and cards');
_('How the MIB the OLT uploads is laid out.');
_('Answers');
_('How the module answers what the OLT requests.');
_('Compatibility switches');
_('Workarounds for particular OLTs, each off unless the chosen model sets it. Switch one on only for the symptom it names under "What each switch does", or when a set-up guide for this line names it.');
_('Leaving the line');
_('What the module tells the OLT before it goes off the line.');
_('Vendor ID');
_('Equipment ID');
_('ONT version');
_('Software version');
_('Software version (image 1)');
_('OMCC version');
_('Traffic management option');
_('The OLT uses this number to configure upload queues. With 0, queues run in priority order. With 1, each gets a fixed share of the upload speed. With 2 (default), both apply. A wrong value can slow or stop uploads. Change it only if a set-up guide for this line specifies a value or uploads fail while everything else works. T&W firmware reports 2 to Huawei OLTs and 0 to others. Vivo and Movistar lines use 1.');
_('Vendor product code');
_('The product code the OLT reads in ONU2-G. Where the model states none, the MIB\'s own value is sent.');
_('Image 0 committed');
_('Whether software image 0 is the committed one, as the OLT reads it. The unit\'s own state is sent unless the model states both images.');
_('Image 0 active');
_('Whether software image 0 is the running one, as the OLT reads it. The unit\'s own state is sent unless the model states both images.');
_('Image 0 valid');
_('Whether software image 0 is valid, as the OLT reads it. The unit\'s own state is sent unless the model states both images.');
_('Image 0 product code');
_('The product code of software image 0 the OLT reads. None unless the model states it.');
_('Image 0 hash');
_('The 16-byte hash of software image 0 the OLT reads. None unless the model states it.');
_('Image 1 committed');
_('Whether software image 1 is the committed one, as the OLT reads it. The unit\'s own state is sent unless the model states both images.');
_('Image 1 active');
_('Whether software image 1 is the running one, as the OLT reads it. The unit\'s own state is sent unless the model states both images.');
_('Image 1 valid');
_('Whether software image 1 is valid, as the OLT reads it. The unit\'s own state is sent unless the model states both images.');
_('Image 1 product code');
_('The product code of software image 1 the OLT reads. None unless the model states it.');
_('Image 1 hash');
_('The 16-byte hash of software image 1 the OLT reads. None unless the model states it.');
_('MIB template');
_('UNI type');
_('VEIP layout');
_('PON slot');
_('IP hosts');
_('Unknown class');
_('The module\'s own answer');
_('Unknown entity (result 4)');
_('Done, with nothing (result 0)');
_('What the module answers when the OLT addresses a class the stock ONT does not have. Done, with nothing: the module reports success, stores nothing, applies nothing and returns no values.');
_('Create of an unknown class');
_('As for an unknown class');
_('What the module answers when the OLT creates an entity of a class the stock ONT does not have. As for an unknown class: the same answer as for any other request about that class.');
_('Absent instance');
_('Unknown instance (result 5)');
_('What the module answers when the OLT addresses an instance the stock ONT does not have.');
_('Request unsupported by the class');
_('Command not supported (result 2)');
_('What the module answers when the OLT creates or sets an entity whose class, in the stock ONT, does not take that request.');
_('Undefined attribute');
_('Processing error (result 1)');
_('Parameter error (result 3)');
_('Attribute failed (result 9) without masks');
_('Attribute failed (result 9) with masks');
_('What the module answers when the OLT reads a value the entity does not have.');
_('Table with other values');
_('As the stock ONT');
_('All of them');
_('A read of a table together with other values answers all of them at once.');
_('What the module cannot carry out');
_('Accept and store');
_('Refuse');
_('Accept without storing');
_('For OLT requests the module cannot fulfil, "Accept and store" reports success and keeps the request. The Connection page lists it. "Refuse" reports that the module cannot fulfil the request. "Accept without storing" reports success and stores nothing. When this is not set, the module follows the rule of the operator\'s ONT model above.');
_('VLAN rule tag type read as 0x8100');
_('Off');
_('On');
_('The OLT reads the tag type 0x8100 in a new VLAN rule table, as this model reports it. Traffic uses 0x8100 either way until the OLT sets one.');
_('Card vendor code from the MIB');
_('The cards report the vendor code of the MIB template, not the module\'s.');
_('Card of any type');
_('A cardholder or circuit pack of any plug-in type is accepted.');
_('Power saving, newer layout');
_('Power saving is reported in the newer layout; the module itself never sleeps.');
_('Optical test of any kind');
_('Any optical test the OLT requests runs the self test.');
_('Activation keeps the commit');
_('When the OLT activates the other software image, the module reports it running and keeps the committed one, as this model does. Until the OLT commits it, a restart of the module comes back on the committed image.');
_('Card identity');
_('The ONT version on every card');
_('The ONT version, vendor ID and equipment ID on every card');
_('Use this only if the OLT rejects the module after you copy the identity from the operator\'s ONT. The OLT reads hardware versions for the module and each card. Some OLTs reject mismatches. The second choice copies the ONT Version to every card. The third choice also copies the vendor and equipment ID when all three are set. If ONT Version is empty, this setting has no effect.');
_('One switch per bit of the compatibility mask the GPON service starts with; each switch shows its bit value.');
_('Dying Gasp');
_('Announce it');
_('Do not announce it');
_('A Dying Gasp tells the OLT that the module is about to go off the line, so the OLT does not report a fault.');
_('Answer policy');
_('How the stock ONT answers what it does not have or cannot do, and its own behaviours.');
_('Known classes');
_('The classes the stock ONT has.');
_('Absent classes');
_('Classes the stock ONT does not have.');
_('Success classes');
_('Classes the stock ONT answers with success although it does not have them.');
_('Refusals');
_('Requests the stock ONT refuses, each with the result it gives.');
_('Fixed answers');
_('Requests the stock ONT always answers with one result.');
_('Class facts');
_('How the stock ONT lays out a class\'s attributes and which of them it lets the OLT read or set.');
_('Extended lengths');
_('The lengths of the stock ONT\'s extended answers.');
_('Instances');
_('The instances the stock ONT makes by itself, and their values.');
