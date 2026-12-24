omng agent: API for an AI agent on this GPON ONT SFP module (a Lantiq FALC ON stick, Peter-Pon OpenWrt firmware; which board: help about). Text = records; each topic opens with L: (its legend; "-" = none/absent).
RULE: change the module ONLY via `omng agent try` (a trial: reverts by itself unless `omng agent confirm`). A refusal that needs the owner's consent (rc 3: a one-way door, a re-registration limit) says what to ask the owner, the sentence to tell them, then the flag: pass it only after the owner agrees.
Read topics: omng agent help TOPIC[,TOPIC...] (--all = all; --json). HTTP: omci.agent help {"args":["TOPIC"]}. Index (L: topic bytes scope):
start 2662 the first calls and the last ones (workflow)
actions 9840 every LuCI button and the agent's call that does the same: route, door, undo
about 6635 what the module is: two sides, five stages, who does what
inspect 6127 read-only programs (beyond get): what each shows, its arguments; run with omng agent inspect
verbs 27982 every verb: arguments, options, exit codes, reply codes, side effects
exit 1655 exit codes and the reply envelope
profile 20957 the module's identity to the OLT (the profile): base, family, changes, whose value, row grammar, fields
targets 4661 what get reads and try writes (TARGET grammar)
safety 24573 the trial: what reverts it, verdicts, doors, attempt limit, privacy
keys 11410 every option of the module's registry: effect of a change, owner, format
keys.meaning 21588 what each option of the registry means (and its default)
keys.guide 47103 when to change an option, what to read after, what a wrong value costs; every bit of a bit option
keys.rescue 8075 the last-resort settings: the ladder step, the two sentences, the findings that propose each
docs 10837 every status document: what it holds, source, writer, cadence (fields: doc.NAME)
events 4095 omng agent events: every kind and its fields
assist 19452 the Connection assistant's codes: stages, findings, evidence, fixes, results
diagnose 19542 symptom -> what to read -> what it means (analysis order: light, registration, OMCI, services, traffic)
issue 3434 drafting a GitHub issue for the firmware's maintainers (omng agent issue)
http 3662 the same API over HTTP (no ssh): login, call, methods, the error codes you meet
monitor 5557 the read-only monitoring key (Home Assistant, Prometheus): switch, login, the one call, examples
model 3909 how well the module knows the ONT model in force (its fidelity), what it gathers by itself, and how the owner improves it
files 3680 where things are on the module
terms 2346 GPON / G.988 terms: O-states, PLOAM messages, OMCI actions and results, optic states
me 8275 OMCI managed-entity class names (G.988) the recording decoder knows
doc.NAME (bytes): doc.uboot_env(679) doc.cred_change(672) doc.monitor(1409) doc.sfp_i2c(5221) doc.omci_ngd(904) doc.ngd_events(4205) doc.live(8054) doc.live_slow(5357) doc.live_inv(640) doc.qos_hw(2722) doc.vlan_hw(3134) doc.slot_inspect(752) doc.uboot_inspect(844) doc.mib(2755) doc.qos_prov(2018) doc.us_grant(1487) doc.mgmt_probe(1088) doc.flash_health(3505) doc.flash_test(1278) doc.flash_map(3862) doc.service_map(22984) doc.tv(6543) doc.slot_verify(1074) doc.omcid(8188) doc.persona(12799) doc.owner(918) doc.omci_stats(1845) doc.olt_requests(5959) doc.model_report(1675) doc.olt_asked(2344) doc.library(2494) doc.unit_env(731) doc.unit_env_vars(388) doc.unit_env_reset(731) doc.unit_env_envtest(753) doc.unit_env_calgate(372) doc.stick_id(4874) doc.boot(1142) doc.assist(2675) doc.agent(2749) doc.drops(2793) doc.defs(7583)

[start] the first calls and the last ones (workflow)
L: n step cmd why
1 omng agent status | API on? open experiment? attempts today; login = the HTTP login, its idle switch-off; reach = which interfaces reach the module. Answers while OFF (rc 0, says OFF); every other verb then rc 5: ask the user to switch it on (LuCI PON Logger page, or uci set omci_agent.main.enabled=1; uci commit omci_agent; /etc/init.d/omci_agent reload). Never switch it on yourself.
2 omng agent state | one snapshot: PLOAM state, omcid + MIB, OLT maker, services, logger, memory
3 omng agent events --since 0 | this boot's timeline, oldest first; keep `cursor`, pass it back; --wait 20 = long-poll; lost[] = what its sources no longer hold
3b omng agent live | the minute history (24 h): traffic, light, PON state, errors, alarms; --from-ms T for a moment (help verbs)
4 omng agent history | earlier experiments + outcome (open one last, OPEN). Never repeat a failed attempt.
5 omng agent inspect -- omci_assist --json | the Connection assistant's diagnosis (codes: help assist); `omng agent run -- omci_assist apply ID` applies a finding's fix (prefer it to a hand-made change; revert EID or `run -- omci_assist undo ID` takes it back)
5b [actions] | what each LuCI button does through this API (route, door, undo); the read-only plans and every program's --help: help inspect
6 [diagnose] | symptom -> reads -> meaning
7 omng agent try CHANGE --dry-run | old values, effect, side effects (also), door / refusal, costs (re-registrations, can it get a verdict); nothing written
8 omng agent try CHANGE | the trial (help safety); watch: wait --until O5,provisioned --timeout 25, events --since CURSOR --wait 20, status (verdict)
9 omng agent confirm | keep what worked; omng agent revert = undo now
end omng agent report | the logger packs /tmp/pon_report.tgz now; tell the user the file (LuCI PON Logger: download; or ssh root@MODULE cat /tmp/pon_report.tgz > pon_report.tgz; scp needs -O: no SFTP server) and to send it to the firmware's maintainers — when its personal_data is not masked, privately, never on a public page
bug omng agent issue --symptom "the user's words" | drafts a GitHub issue (help issue); search the existing issues first; posted only with --submit and the owner's go
end switch off | remind the user to switch agent access off (LuCI PON Logger, or uci set omci_agent.main.enabled=0; uci commit omci_agent; /etc/init.d/omci_agent reload); switching off reverts your open trial
never leave a trial open | confirm what works, revert the rest
never send the user elsewhere for an answer | this module replaces the operator's ONT: every answer is in the module

[actions] every LuCI button and the agent's call that does the same: route, door, undo
L: KEY | LuCI page > control | the agent's route | door | undo. KEY = the LuCI method (luci.gpon.M) or file grant it uses. door: trial = try (reverts by itself unless confirm; revert EID later) · accept:DOOR = a one-way door (help safety: ask the owner, then --accept-one-way=DOOR) · run = recorded; revertible when help safety run.save names it (revert EID) · action = do (recorded, not undoable) · read = no change · owner = the owner's own control (ask them). Settings: every LuCI option is try uci:CFG.SEC.OPT=V (help keys)
luci.gpon.goi_store | Optical Calibration > Save System Calibration to U-Boot | run --accept-one-way=goi_config -- /usr/libexec/omci-ng/goi_store_uboot.sh | accept:goi_config | - (it writes only where the boot loader holds no calibration)
luci.gpon.slot_switch | Flash > Start this firmware | run --accept-one-way=slot -- omng flash_map start run --go --settings own | accept:slot | after the restart, the same command from the other firmware (what boots is never a trial)
luci.gpon.logger_control | PON Logger > Start / Stop, Start at boot | start / stop: try service:pon_watch=running|stopped (+ uci:pon_watch.main.enabled=1 when it reads 0); at boot: run -- /etc/init.d/pon_watch enable|disable | trial; run | revert EID (the start at boot: run.save.boot)
luci.gpon.logger_pack | PON Logger > Download report | omng agent report | read | -
luci.gpon.omcid_restart | ONU Configuration > Re-register Now | omng agent do reregister | action | - (a re-registration: attempt-counted)
luci.gpon.reboot | Reboot | omng agent do reboot [--why TEXT] | action | - (an --across-reboot trial survives it once; never try uci:gpon.onu.rebootdirect)
luci.gpon.assist_apply | Connection > a finding's fix | run -- omci_assist apply ID [--set OPT=VALUE]... | run | revert EID (runs omci_assist undo ID)
luci.gpon.assist_undo | Connection > Undo a fix | run -- omci_assist undo ID [--force], or revert EID of the run that applied it | run | the fix again
luci.gpon.rescue_try | Connection > Last-resort settings > Try | run -- omci_assist rescue try KEY=VALUE [--i-understand] (KEY: CFG.SEC.OPT or iop:0xNN; a fix: the finding's own when one proposes it) | run | run -- omci_assist rescue undo KEY, or revert EID of its trial
luci.gpon.rescue_undo | Connection > Last-resort settings > Undo | run -- omci_assist rescue undo KEY [--force] | run | the try again
luci.gpon.guard_set | Connection > the firmware guard on / off | try uci:gpon.onu.olt_fw_guard=1|0 | trial | revert EID
luci.gpon.uboot_apply | Boot loader > Apply | try env:NAME=V; a slot / wipe variable: run --accept-one-way=slot|wipe -- fw_setenv NAME V | trial; accept:slot / accept:wipe | revert EID (a run's fw_setenv too: run.save.env)
luci.gpon.uboot_undo | Boot loader > Undo last change | revert EID (the agent's own change); LuCI's own undo: run --accept-one-way=slot -- config_onu uboot_undo | trial; accept:slot | -
luci.gpon.uboot_value | Boot loader > Not known to this page > Show | get env:NAME | read | -
omci.agent.page_keys | PON Logger > the text for the agent, the monitoring key | the owner's (help monitor: key) | owner | -
luci.gpon.ui_mode_set | Simple / Expert switch | the owner's: LuCI's switch also swaps the menu (try uci:gpon.ui.expert=0|1 changes only the option) | owner | -
luci.gpon.mib_refresh | MIB > Read again | inspect -- omci_mib --json | read | -
luci.gpon.clock_sync | Overview > set the module's clock from the browser | run -- date -u -s 'YYYY-MM-DD hh:mm:ss' (when a reply's clock.synced is false) | run | - (time moves on; NTP corrects it)
luci.gpon.olt_fw_forget | Connection > forget the OLT software-image pretence | run -- rm /etc/omci-ng/olt_fw.state, then omng agent do restart:omcid | run | revert EID (run.save.olt_fw), then do restart:omcid
luci.gpon.olt_fw_image_delete | Connection, PON Logger > delete the captured OLT image | run -- rm /tmp/olt_fw/olt_image.bin | run | - (RAM only: the OLT sends it again)
luci.gpon.unit_env_reset | System > Backup / Flash > Perform reset | run --accept-one-way=wipe -- omng unit_env reset --go (--other-slot: also --accept-one-way=slot) | accept:wipe | revert EID before the next start (reset --cancel)
luci.gpon.unit_env_reset_cancel | Perform reset > Cancel | revert EID of the reset's run, or run -- omng unit_env reset --cancel | run | -
luci.gpon.unit_env_calgate_download | Flash > Boot settings test > download the calibration | run -- omng unit_env calgate download --out /tmp/goi_config.txt --json | run | run -- omng unit_env calgate clear
luci.gpon.unit_env_calgate_verify | Flash > Boot settings test > verify the copy | run -- omng unit_env calgate verify FILE --json | run | run -- omng unit_env calgate clear
luci.gpon.unit_env_envtest | Flash > Boot settings test / repair | run --accept-one-way=goi_config -- omng unit_env envtest|rebuild --go [--full] (after the calibration gate; plan: help inspect) | accept:goi_config | - (mtd1 rewritten block by block; the module stays startable)
luci.gpon.flash_test_start | Flash > Test this part of the flash (erases it) | run --accept-one-way=slot -- omng flash_test run --go [--slot free|0|1] [--patterns quick|full] [--background] | accept:slot | - (the slot ends erased; a failing one is retired)
luci.gpon.flash_copy_start | Flash > Copy the running firmware here | run --accept-one-way=slot -- omng flash_map copy run --go [--no-settings] [--background] | accept:slot | -
luci.gpon.flash_upgrade_start | Flash firmware > Into the other slot | run --accept-one-way=slot -- omng flash_map upgrade run /tmp/FILE --go [--no-settings] [--replace-other: over a firmware not ours] [--background] | accept:slot | - (the running slot untouched; start: next row)
luci.gpon.flash_start | Flash > Start this firmware | run --accept-one-way=slot -- omng flash_map start run --go --settings today|own (today: the current settings written into it, the module restarts) | accept:slot | the same from the other firmware
luci.gpon.flash_layout_start | Flash > Slot sizes / single slot | run --accept-one-way=slot -- omng flash_map layout run --go with one of --boundary KIB, --factory, --single | accept:slot | -
luci.gpon.profile_import_try | ONT Profile > Upload | try profile:FILE (a file on the module), or try profile:- with the export's text on standard input (HTTP: the try method's "stdin") | trial (door identity for an answer row of ME 2 / 7 / 256 / 257) | revert EID
luci.gpon.profile_remove | ONT Profile > Installed from a profile file > Remove | run -- omng profile remove NAME | run | revert EID (run.save.profiles)
luci.gpon.profile_doc_put | ONT Profile > the profile editor's Check / Save | check: run -- omng profile import FILE --plan --json (nothing written); save: run -- omng profile import FILE --install-only --replace --json | run | revert EID (run.save.profiles)
luci.gpon.profile_try | ONT Profile > Try it first / Use it now | try uci:gpon.onu.OPTION=V ... or try profile:NAME | trial | revert EID
luci.gpon.trial_confirm | the trial bar > Keep now; ONT Profile > Keep this profile | omng agent confirm EID | trial | revert EID
luci.gpon.trial_revert | the trial bar > Undo now | omng agent revert EID | trial | -
luci.gpon.gh_send | PON Logger > Report to the project > Send (action submit) / Continue in this browser (action fallback: when the module has no internet access, or its own way failed) | submit: issue --submit --accept-one-way=github --symptom TEXT [--kind bug|feature] [--country --isp --ont --olt-maker] (help issue); fallback: issue (the draft's fallback.new_issue_url, with fallback.paste where the text did not fit: the user opens it and attaches the report) | accept:github (submit) / read (fallback) | - (the owner deletes the issue / gist on GitHub)
luci.gpon.gh_login_start | PON Logger > Report to the project > Log in to GitHub | run -- /usr/libexec/omci-ng/gh_issue login start (the owner enters the code at github.com/login/device) | run | gh_issue logout
luci.gpon.gh_login_poll | PON Logger > Report to the project > (the login, while it waits for the code) | run -- /usr/libexec/omci-ng/gh_issue login poll, at its interval_s | run | gh_issue logout
luci.gpon.gh_logout | PON Logger > Report to the project > Sign out | run -- /usr/libexec/omci-ng/gh_issue logout (and the owner revokes on GitHub: its revoke_url) | run | - (log in again)
luci.gpon.foreign_put | Report to the project > Data from my original ONT (the file's frames, 256 a call) | run -- /usr/libexec/omci-ng/gh_issue foreign put --input FILE ({id, seq, frames, dir}; seq 0 starts a session) | run | - (/tmp only)
luci.gpon.foreign_done | Report to the project > Data from my original ONT (the frames all sent) | run -- /usr/libexec/omci-ng/gh_issue foreign done --input FILE ({id}): the session scrubbed (help model: send) | run | - (/tmp only)
luci.gpon.foreign_seal | Report to the project > Data from my original ONT > Send it sealed | run -- /usr/libexec/omci-ng/gh_issue seal --in FILE --out FILE (help model: sealed) | run | - (/tmp only)
file:/tmp/omci-ng-foreign.upload | Report to the project > Send it sealed (the file's upload) | scp -O FILE root@MODULE:/tmp/omci-ng-foreign.upload | read | -
exec:/usr/sbin/omng flash_map backup | Flash > Full backup, a partition's backup | ssh root@MODULE omng flash_map backup [--part P] > backup.tar (ssh only: an archive is megabytes, past an HTTP reply's bound); its plan / checksums: inspect -- flash_map backup --json --plan|--sums | read | -
file:/tmp/pp_compare.bin | Flash > Verify > compare with an image (its upload) | the image put on the module over ssh (scp -O), then inspect -- slot_verify --compare /tmp/FILE | read | -
cgi-io.upload | the uploads above | over ssh: scp -O FILE root@MODULE:/tmp/; a profile's text: try profile:- | read | -

[about] what the module is: two sides, five stages, who does what
L: k v
what GPON ONT on an SFP stick (Lantiq FALC-ON SoC, MIPS 34Kc, 64 MB RAM; SPI flash and firmware slots by board: 16 MB with two slots image0/image1, or 8 MB with one; the owner can change a 16 MB layout: help doc.flash_map, map.layout.kind); replaces the operator's ONT; Linux (OpenWrt)
board one image runs on several FALC ON sticks (Huawei MA5671A, Nokia G-010S-P, FS GPON-ONU-34-20BI, ...); which one: inspect -- stick_id --json (board.model, else board.name; help doc.stick_id)
side.pon fibre to the operator's OLT (1490 nm down, 1310 nm up laser)
side.host the router's SFP cage = the LAN you reach the module on (address: LuCI / network.lct.ipaddr); break it and you lose the module: use --heartbeat
stage.1 light: the fibre carries signal (pon.los false, pon.rx_dbm about -8..-27)
stage.2 registration: PLOAM states O1..O7 (help terms); O5 = registered (stages 3 to 5 follow); the OLT checks serial (gpon.onu.nSerial), PLOAM password, LOID pair
stage.3 OMCI: the OLT reads the module's identity (ONU-G, ONU2-G, software image) and writes its MIB (managed entities)
stage.4 services: omcid compiles the OLT's MIB into the Service Map (GEM ports, T-CONTs, VLAN rules, the router point) and programs the packet engine
stage.5 traffic: frames pass between fibre and router
d.omcid OMCI daemon: answers the OLT, owns the MIB (template /etc/mibs, OLT edits), writes omcid.json, persona.json (the identity in force), owner.json (the owner's settings as read), omci_stats.json, service_map.json, tv.json, olt_requests.json, olt_asked.json, the OMCI recording omci.log; ubus object omcid
d.omci_ngd status daemon: ngd.json (doc:omci_ngd), events.json (doc:ngd_events: PLOAM state / message, alarm, link, optic, Rx-dip rings), drops.json (doc:drops: a record frozen at every exit from O5 and every host-link drop), live_now.json (doc:live, the newest 1-s sample while a LuCI page watches) and the minute history (omng agent live), sfp_i2c.json (its EEPROM module); ubus object omci_ngd
d.monitor line watchdog: LOS, laser TX check, reboot policy; monitor.json
d.config_onu applies settings (LuCI Save & Apply, uci commit triggers) and runs the bring-up (config_onu boot); boot.json
d.omci_assist the Connection assistant: diagnosis + one-call fixes (help assist)
d.pon_watch the PON logger: packs reports /tmp/pon_report.tgz; guide for a report reader /usr/share/pon_watch/README.md
d.sfp_i2c the SFP EEPROM (SFF-8472 A0h/A2h) the router reads, emulated by the SoC; identity fields from /etc/config/sfp_eeprom
store.uci /etc/config/{gpon,sfp_eeprom,network,omci_agent,pon_watch,...}: settings (help keys)
store.env U-Boot environment (fw_printenv): boot settings, the laser calibration goi_config (unique per module), credential anchors nSerial/nPassword
store.run /var/run/omci-ng/*.json: status documents, RAM, die at reboot (help docs)
reach status.reach = where ssh (22) and the web / HTTP door (80, 443) are accepted, per interface, off the LIVE firewall (source live: nft -j list ruleset, every input chain evaluated for a new TCP connection; firewall on|not-loaded) — source configuration (what fw4 loads: firewall on|disabled|unreadable) only when it cannot be read; each port open|some sources (an accept behind a condition: a source address, a family)|closed; configuration_differs = the configuration would make another port open or closed (it applies at the firewall's next reload); null: no network configuration; the PON side (host, mgmt) is never meant to reach it
services state services.list = one row per service of omcid's Service Map: purpose internet|tv|voice|management|unknown; delivered yes|no|unknown + why (the set-up's, not the frames': a TV row's traffic seen|not_seen|unknown = TV frames counted towards the router); reason = why not delivered, as a code (null: delivered); delivery = how the router receives it: choice tagged|untagged|vlan|stacked|nested|wrapped|any|mixed|none (mixed = a broadcast whose VLANs reach the router in different forms: read its vlans), by engine|owner, olt_vid = the operator VLAN an owner's choice keys on (null: not choosable) — values and the rest (decision, router.vid, ip_host{}, the filters): help doc.service_map. Every service the OLT sets up goes to the router (as the OLT set up the router's port, else as the operator sends it; the owner may change it); what stays on the module says why (reason needs_uni|needs_phone|needs_rf|module_ip_host, ip_host.kept); vlans = the router VID <-> OLT VID pairs it carries (a number, any, untagged; router null = not towards the router), dir both|up|down; gems = its GEM ports, each with its T-CONT's Alloc-ID (null: none) and its upload limit: up_limit = the OLT's PIR as sent (a number without a unit), up_limit_kbps = the limit as programmed (null: no limit sent); td_unit = the unit the OLT's limits are read in (unit kbit|bytes), who chose it (by owner|line|model|default) and why (why, text): a Huawei OLT sends kbit/s to an ONT presented as HWTC at OMCC 0x80 (no limit above 2,500,000) and bytes per second at 0x85 / 0xA0 and to its other vendors, so the module reads them so unless the owner's custom profile sets the compatibility switch rate_x125 (policy iop_mask bit 0x10) — a wrong unit holds the upload to 1/125 of the plan, or leaves it unlimited. Tie a VLAN to a GEM port only through its row (a multicast row may name the same T-CONT); router_point = the module's port the router's LAN is on, source plan (the OLT's own port there) | routed (the OLT's services on a port the module lacks: carried through this one) | module (none yet), held true = kept because traffic passed, plan[] = the OLT's UNI-side ports and services; cut true = rows / pairs left out (get doc:service_map has all)
rules none: no rules engine, no rule file read (a rule file a configuration still carries is removed at the first start, each in the system log); omcid answers the OLT as the profile in force (help profile), by its default policy and the MIB template
lang LuCI ships in English; another language is one package, luci-i18n-peterpon-LANG, the user installs in LuCI System > Software > Upload Package (an upgrade drops it). get uci:luci.main.lang = LuCI's language; try uci:luci.main.lang=LANG switches among installed ones; inspect -- apk info lists what is installed; run -- apk add FILE | apk del luci-i18n-peterpon-LANG (recorded, not a trial; FILE must be on the module)
cli omng = one program, every tool an applet (`omng` alone lists them); each takes --help; the read-only ones: help inspect (run them with omng agent inspect -- PROGRAM ARGS)

[inspect] read-only programs (beyond get): what each shows, its arguments; run with omng agent inspect
L: PROGRAM ARGS | shows. Run: omng agent inspect -- PROGRAM ARGS (HTTP: omci.agent inspect {"args":["--","PROGRAM","ARG",...]}): a READ (no experiment, no door). ARGS: [x] optional, <x> required (in that order), --opt=u a number, =w a word, =p an absolute path, =e:a|b one of, <--flag> a flag that form needs; several lines of one PROGRAM = its read-only forms; PROGRAM --help alone = its usage (the syntax of its write forms too, before a run); only these arguments are accepted
omci_assist [--json] | the Connection assistant's diagnosis: stages, findings, fixes (help assist); its fixes are applied through run (omci_assist apply ID)
omci_assist <e:rescue> [--json] | the last-resort settings (help keys.rescue): each one's ladder step, value, default, who set it and the finding proposing it now; one is tried through run (omci_assist rescue try KEY=VALUE)
omci_mib [--json] [--text] [--list] [--share] | the whole MIB decoded: each ME, its origin (template / OLT / omcid); --share masks credentials
omci_trace [--json] [--assist] [--raw] [--mask] [--no-mask] [--since=u] [--last=u] | the OMCI recording decoded (both directions); live, as it grows: the owner over ssh, omng omci_trace --follow (it does not end, so never through inspect)
vlan_hw [--gem-ids=w] [--gem-max=u] | what the packet engine does to VLAN tags: ext-VLAN rules, filters, bridge / LAN ports (JSON)
qos_hw [--gem-ids=w] [--gem-max=u] [--drops] | queues and each one's discards, T-CONTs, GEM ports in the chip (JSON); --drops: drops and the queues that dropped only (small)
us_grant [--window=u] [--no-split] | the upstream the OLT really grants (measure during an upload; JSON)
mgmt_probe [--window=u] [--vlan=u] [--json] | does the management-VLAN IP host work; if not, the OLT or the DHCP server
goi_decode - | the laser calibration explained (JSON)
flash_health [--json] [--scan=e:none|linux|all] | flash part, bit-rot, program / erase failure flags, unique id (personal); on a Macronix part its security register and SFDP tables, on a GigaDevice GD25Q64 its SFDP tables; on a part the kernel's door does not know, spi-nor's SFDP copy (size, quad-enable bit) (doc.flash_health)
slot_inspect [--slot=e:0|1] <mtd> | what a firmware slot holds (kernel, rootfs, release)
uboot_inspect - | boot loader build, built-in vs in-use settings (JSON)
stick_id [--json] | which stick: board, flash, images
flash_map <e:show|status> [--json] | flash layout, slots
flash_map <e:copy> <e:plan> [--json] [--no-settings] | may the running firmware be copied into the other slot, and how (LuCI's Copy plan; the copy: help actions)
flash_map <e:start> <e:plan> [--settings=e:own|today] [--json] | may the other slot be started, and why not
flash_map <e:upgrade> <e:plan> <path> [--json] [--no-settings] [--replace-other] | may that image go into the other slot
flash_map <e:layout> <e:plan> [--json] [--boundary=u] [--factory] [--single] | the plan of a slot-size change: one of --boundary KIB, --factory, --single
flash_map <e:backup> <--json> [--plan] [--sums] [--part=e:all|uboot_env|uboot|image0|image1] | the full backup: --plan its files and sizes, --sums each partition's SHA-256 (the archive itself: help actions)
flash_test <e:plan|status> [--slot=e:free|0|1] [--patterns=w] [--json] | plan: may that slot be erase-tested, and how (quick, full or a list 00,55,aa,addr,prng); status: the last or running test (the test: help actions)
slot_verify [--slot=e:running|free|0|1] [--no-ecc] [--timeout-ms=u] [--compare=p] [--json] | a read-only check of a firmware slot (its kernel and root file system, ECC); about 25 s on the running slot: --timeout-ms 20000 under inspect --timeout 25 (exit 2 = not complete), or --no-ecc; --compare FILE = the image written there (a file on the module)
unit_env <e:plan> [--archive=p] [--json] | every boot loader variable, its class and what a restore does with it; --archive FILE: what restoring that backup would do (names, never a value)
unit_env <e:calgate> <e:status> [--json] | the calibration gate of the boot loader settings test: downloaded and verified this boot or not
unit_env <e:envtest|rebuild> <--plan> [--full] [--json] | the plan of the boot loader settings test / rebuild (the run: help actions)
unit_env <e:reset> <--plan> [--other-slot] [--json] | the plan of the reset to defaults (the reset: help actions)
omci_qos_prov [--json] [--text] [--no-hw] [--iop-mask=u] | which operator rate limit (traffic descriptor, ME 280) programmed which shaper / meter of the chip (doc.qos_prov); --no-hw = the prediction from the MIB alone; --iop-mask N = as under that IOP mask
logread [-e=w] [-l=u] | the system log (syslog ring); -e PATTERN filters, -l N the last N lines
profile <e:export> [--json] [--operator=w] [--country=w] | the identity in force as a profile file's text (what try profile:FILE / profile:- take; refused, naming the field, when it holds a credential or a value of this module's own identity); --operator / --country = the line it ran on (one word each)
profile <e:list> [--json] | the installed models: name, label, grade, named_by[] (the settings that use each: gpon.onu.persona, a custom profile's base; remove is refused while one does), loaded / error (omcid's loader)
profile <e:import> <path> <--plan> [--json] | what try profile:FILE would do, after its loader and credential scan: name, label, base, grade; overrides[] = the rows doc:persona cells[] would hold with same false once FILE is installed and chosen (omcid's own resolve of this module's settings with FILE as the model: common and shape rows, {id, owner, model} as rendered), checks[] = doc:owner's rows for the same settings {uci, item, ok, why} (FILE on the module; over HTTP: try profile:- --dry-run)
apk <e:info> | the installed packages, one name a line (a language: luci-i18n-peterpon-LANG)
also omng agent get me:CLASS[.INST[.ATTR]] (one ME), get driver:onu VERB (a driver getter), trace --last 50 (the OMCI messages); a driver setter changes state: run
also omng gtop / omng otop are live screens (a tty): ssh only

[verbs] every verb: arguments, options, exit codes, reply codes, side effects
L: "v NAME KIND IMPL ARGS": KIND r=read w=write(API on; changes the module or sends from it; IMPL u: recorded) s=system-only (never call) o=the owner's (ssh only, never over HTTP); IMPL c=C program u=ucode. Indented: do=what; o=OPTION TYPE DEFAULT MEANING (TYPE f=flag, u:LO-HI=integer in that range (cfg:OPT = /etc/config/omci_agent main.OPT), s=text, s:N=text <= N chars, e:A|B=one of); rc=exit codes (help exit); c=reply `code` values; out=JSON reply members beside ok,code,error,rc ({} nested, [] list); fx=side effects. Every verb also takes --json (one JSON object on stdout) and --help.
v help r c [TOPIC[,TOPIC...]]
 do no topic: the index (preamble + one line per topic); TOPIC: that topic; unknown topic: rc 2 naming the topics
 o --all f - every topic
 rc 0 2 6
 c help usage not-installed internal
 out version enabled http path text
 fx none; answers while the API is off. The index is the text of the call without a topic (one record per topic: name bytes scope); a topic fetch carries only its topics
v status r c -
 do is the API on, the open experiment, the revert timer, the attempts
 rc 0 2 6
 c status usage internal
 out version enabled http guide_path login{user,ready,idle_off_s,off_in_s} monitor{enabled,user,ready,object} reach{source,firewall,reachable_from,interfaces[]{interface,device,zone,ssh,http,https},configuration_differs} open{id,state,revert_in_s,verdict,changes_n,across_reboot,keep_if_held} timer attempts_24h journal{bytes,entries} history[]
 fx none; answers while the API is off; history[] = the last 10 history entries (help docs: doc.agent history[]); login.off_in_s = seconds until the idle switch-off (null: not counting); the token is never in it; reach: help about (reach)
v state r c -
 do one snapshot from the status documents (no driver call); an absent / other-boot document reads null
 o --full f - also documents[]: the names under /var/run/omci-ng
 rc 0 2 5 6
 c state usage off internal
 out unit{revision,slot,uptime_s,boot} pon{ploam,previous,since_s,los,o5_losses,rx_dbm,rx_source} omcid{running,pid,document,start,omcc_version,mib{template,loaded,error,gen,mes,resets_olt,last_reset},olt{vendor,known},reregistrations} services{document,router_point,conflicts,td_unit{unit,by,why,text,olt_vendor,onu_vendor,omcc,largest},list[]{id,role,purpose,delivered,traffic,why,reason,delivery{choice,by,olt_vid},vlans[]{router,olt,dir},gems[]{gem,alloc_id,dir,up_limit,up_limit_kbps}},cut,map} assistant{report} logger{running,personal_data,pack_age_s} memory{avail_kb} agent{enabled,open} documents[]
 fx none. pon.ploam 0-7 (O-state); pon.rx_dbm dBm 1 decimal, rx_source sfp_i2c (the EEPROM's DDM reading) | monitor (the driver's raw RSSI) — the Connection assistant's own source and rule; omcid.document / services.document current|stale|null; omcid.omcc_version = the OMCI version omcid runs (the option's), not always what the OLT reads — doc:omcid omcc_version.presented is that (and presented_from whose) (get profile: cells[] row omcc: in_force = what the OLT reads, runs = what the module runs); uptime_s/since_s/pack_age_s seconds; services.list: help about (services); logger.personal_data masked|included|unknown = the RUNNING logger's mode (pon_watch.json personal: every report on disk was made in it), unknown when no logger runs — take it as included; never the setting
v events r c -
 do one timeline of this boot (help events), oldest first, after the cursor
 o --since s 0 a cursor this verb returned ("BOOT8.T_MS.K"), or BOOT8.T_MS.0 = from the moment T_MS (BOOT8 = the reply's boot), or 0 = this boot's start; another boot's cursor = from the start, boot_changed true
 o --wait u:0-25 0 seconds to wait for an event newer than the cursor (long-poll); empty list at the bound
 o --kinds e:boot|ploam|ploam_msg|alarm|link|optic|drop|mib_reset|mib_upload|refused|omcid_start|agent|rx_dip all comma list of kinds
 o --max u:1-1000 200 events per call; more=true (or a full reply): call again with the returned cursor
 rc 0 2 5 6
 c events usage off internal
 out boot boot_changed lost[]{kind,source,dropped,from_t_ms,gap{from_ms,to_ms}} events[] cursor more count
 fx none. lost[]: per asked kind, what its source no longer holds in your window (help events)
v trace r c -
 do omcid's OMCI recording (both directions): decoded, raw bytes (--raw) or counted (--summary); never masked (secret / secret_mask only mark a credential's bytes)
 o --since u:0- - records with seq above this (a next_seq this verb returned)
 o --last u:1- 50 the newest N matching records (default start unless --seq / --to-ms / --summary)
 o --from-ms s - from this moment of this boot, ms (events' t_ms axis); instead of --since / --last
 o --to-ms s - before this moment, ms
 o --seq s - record N or records A-B
 o --class s - ME classes (the header's), comma list
 o --action s - actions, comma list of numbers or names (get set create delete mib_reset mib_upload_next get_next set_table test ...): a request and its answer
 o --dir e:up|down - up = module to OLT
 o --raw f - records as header + bytes only: seq mono_ms wall dir origin len sent secret tci action class inst hex
 o --summary f - counts instead of records (summary; rows[]{dir,class,class_name,action,action_name,result,n} most frequent first)
 o --wait u:0-25 0 seconds to wait for a matching record newer than --since
 rc 0 2 5 6 7
 c trace usage off no-recording internal
 out recording{enabled,written,held} records[]{seq,clock_s,mono_ms,wall,origin,dir,len,truncated,secret,masked,extended,sent,injected_answer,tci,type,type_name,action,ar,ak,dev,class,class_name,inst,uploaded,result,result_name,mask,upload_commands,attrs,hex,secret_mask} summary{records,first_ms,last_ms,olt_mib_resets,olt_mib_uploads,olt_writes,answers,refused,cut,rows} next_seq more count
 fx none. no-recording (rc 7): omcid not running or gpon.onu.omci_record off. A reply stops at ~380 KB: more true = call again with --since next_seq (the newest record looked at). clock_s = monotonic s, mono_ms = ms (events' t_ms axis); origin olt | onu (omcid's own) | injected (a test's); dir down=OLT->ONU; type/result: help terms; olt_writes = Create Delete Set Set-table; refused = answers with result != 0
v live r c -
 do the minute history, 24 h: traffic (uni.*, gem.*), light (optic.rx_nw, pon.los), PON state, GTC errors, alarms (alarm.*), CPU, memory (every metric: help doc.live_slow)
 o --since u:0- - samples with seq above this (a next_seq this verb returned)
 o --last u:1-1440 60 the newest N samples
 o --from-ms s - from this moment of this boot, ms; instead of --since / --last
 o --metrics s - comma list of names or prefixes ending in . (uni.,alarm.); default all
 rc 0 2 5 6 7
 c live usage off no-sampler internal
 out source newest_seq samples seq[] t_ms[] wall[] m next_seq more
 fx none (it never starts the 1-s sampling a page starts). Sample i = seq[i] t_ms[i] wall[i] m[NAME][i], oldest first (null: not measured). more: --since next_seq. no-sampler: omci_ngd not running
v get r c TARGET...
 do one row per target (help targets); credentials read in clear. A read that changes the driver's state (a clear-on-read latch, a queue pop) is refused, the row says why: it is a change, made with run (recorded)
 rc 0 2 5 6
 c get usage refused off internal
 out values[]{target,ok,exists,value,error,known,secret,key,note,age_s,writer_running,sample_age_s,rc,reader}
 fx none; worst row wins: usage > refused
v history r c -
 do the experiment log, oldest first; the open experiment last, marked OPEN
 o --last u:1-1000 20 the newest N entries
 o --id s - only experiment / action EID (E<number>)
 rc 0 2 5 6
 c history usage off internal
 out entries[] open
 fx none. entries[] fields: help docs (doc.agent history[])
v report r c -
 do asks the logger to pack a report now and waits for it
 o --wait u:0-120 60 seconds to wait for the new pack
 rc 0 2 5 6 7
 c packed stale usage off logger-off failed internal
 out path bytes age_s fresh personal_data agent_entries experiments experiments_in_report
 fx the logger (pon_watch) packs its report (path = its pon_watch.json pack_file, /tmp/pon_report.tgz when it names none). personal_data: masked|included|unknown — the running logger's mode, unknown when none runs (take it as included: share only privately); never the setting. experiments: in-report|not-in-report|none-recorded. stale = the previous pack (it did not repack within --wait). logger-off rc 7: start it (/etc/init.d/pon_watch start)
v issue w c -
 do drafts a bug report / feature request for the firmware's maintainers from what the module knows (help issue): gh_issue's dry run (what a post sends) + the agent's section; writes nothing. With --submit (a one-way door: --accept-one-way=github) the module posts it to GitHub
 o --symptom s:2000 - required: the user's own words (what goes wrong, or the feature wanted)
 o --kind e:bug|feature bug bug: + the assistant, the services, what is still wrong and the stripped report; feature: the request, the module, the experiments
 o --last u:0-50 10 earlier experiments shown beside this boot's
 o --wait u:0-120 12 --submit: seconds to wait for the logger's new pack (over HTTP keep it <= 12); the draft shows the last pack
 o --submit f - post it (help issue: post): a public issue (the user's words, firmware, board) linking a secret gist (the agent's section, the line details, the report); needs --accept-one-way=github and the module's GitHub login
 o --accept-one-way=github f - the owner's go for THIS issue (ask first: the sentence the refusal gives); never reuse it for another issue
 o --country s:64 - --submit: the line's country, as the owner said it (the gist only, never the issue)
 o --isp s:96 - --submit: the operator, as the owner said it (the gist only)
 o --ont s:96 - --submit: the operator's own ONT model the module replaces (the gist only)
 o --olt-maker s:64 - --submit: the OLT's maker (the gist only; get doc:omcid olt.vendor_id)
 rc 0 2 3 5 6 8
 c issue posted already-posted needs-ack not-logged-in login-expired unreachable consent-missing gist-refused issue-refused not-configured bad-input busy running usage off failed internal
 out kind repo title labels[] body gist{public,bytes,files[],readme,details} report{bytes,sha256,fresh,parts,path,personal} report_note fallback{new_issue_url,url_bytes,paste,how} section; --submit: issue{url,number} gist{url,public,reused} report{bytes,sha256,fresh,parts,path,personal}
 fx runs /usr/libexec/omci-ng/gh_issue (the draft: submit --dry-run, no network; --submit: submit, which asks the logger for a fresh no-consent pack and posts to github.com / api.github.com only; the refusal without the door: consent) and omci_assist --json (bug); one send at a time on the module (LuCI's form included: busy); posting twice the same words within 10 min answers already-posted with the first issue; over HTTP --submit runs as gh_issue's detached job: not ended within the call's 25 s = rc 8 running (it goes on: never repeat it; its result: get file:/var/run/omci_github.job)
v inspect r c -- PROGRAM ARGS...
 do runs one read-only program of help inspect with the arguments it accepts (no experiment, no door, nothing recorded); anything else is rc 2
 o --timeout u:1-25 20 seconds before the program is stopped
 rc 0 2 5 6
 c inspect usage off failed internal
 out program argv[] exit timed_out duration_ms truncated stdout stdout_json stderr_tail
 fx whatever the program reads (each is read-only: help inspect); rc 0 even when the program failed: read exit (-1 when it was stopped at --timeout: timed_out true); stdout = its whole output up to 192 KiB (truncated true beyond); stdout_json = stdout parsed (use it, not stdout) when whole and one JSON object / array, else null; stderr_tail = its last 2 KiB
v wait r c -
 do returns once every condition holds (woken by omci_ngd's / omcid's ubus events, else polling), or at --timeout
 o --until s - required, comma list (all must hold): O5 (pon.ploam 5) | provisioned (the running omcid's Service Map has an internet service: not multicast, broadcast or on a UNI the module lacks) | delivered (one reaches the router) | delivered:S (service S does: an id of doc:service_map or a purpose internet tv voice management)
 o --timeout u:0-3600 60 seconds to wait; 0 = read once; over HTTP at most 25 (wait again after a timeout)
 rc 0 2 5 6 9
 c met timeout usage off internal
 out until[]{cond,holds} timeout_s waited_ms source wakeups{events,polls} line{ploam,omcid_running,service_map,provisioned,internet_services,delivered,services,cut}
 fx none. source events = a ubus subscription woke it, poll = none (documents polled every 1-2 s). line.services[] = {id,purpose,role,delivered,internet}; delivered = the set-up's verdict, not the frames' (TV frames: get doc:tv). rc 9 timeout: ok false, the reading in line
v telemetry r c -
 do one snapshot for a monitoring tool (Home Assistant, Prometheus): PON state, optical levels and temperatures, router link, the error counters since boot, the newest minute counters, services, OLT, persona (help monitor); answers while the API is off
 rc 0 2 6
 c telemetry usage internal
 out telemetry_version unit{revision,uptime_s,boot,build_date,die_temp_c,serial_vendor} pon{state,state_name,o5,previous,since_s,los} optic{rx_dbm,rx_source,tx_dbm,temp_c,vcc_v,bias_ma,laser_on,laser_temp_c} link{up,speed_mbps} minute{t_ms,wall,age_s,m} errors{boot,t_ms,wall,age_s,bip,hec_corrected,hec_uncorrected,fec_corrected_bytes,fec_corrected_codewords,fec_uncorrectable_codewords} services{service_map,provisioned,internet,delivered,list,cut} omcid{running,mib_resets_olt,reregistrations,olt_vendor,olt_version,olt_equipment_id} persona{device,label,chosen_by,family}
 fx none: no driver call, no heartbeat (polling it never keeps the agent API on). services.list[] = {id,purpose,delivered,internet}; minute.m = omci_ngd's newest minute sample (help doc.live_slow); every field: help monitor
v model_report r c -
 do the "this model works on my line" document (help model): the model in force, its fidelity statement, the OLT's maker, the line's hours in O5, the services, the OLT's requests by class and action, which of the model's unknown values the OLT read; answers while the API is off
 o --original e:yes|no|unknown unknown the owner's answer to "is your operator's own ONT this model?"
 o --personal f - also the OLT's version and equipment id (personal: never in the public report; the PON Logger asks for them only in a report made with personal data)
 rc 0 2 6
 c model_report usage failed internal
 out v report ready{ok,need_o5_s,why} model{device,model_key,family,mode} build{revision} fidelity asked_unknown olt{vendor,version,equipment_id} line{ploam,o5_s,hours_o5,reregistrations} services requests requests_cut original_is_model
 fx none: reads the daemons' documents only, no driver call, no heartbeat; nothing personal in it (no serial, password, LOID, MAC, address, Alloc-ID, Port-ID, ONU-ID). ready.ok = the line in O5 for an hour without a break and an internet service delivered: before that LuCI does not offer the report
v monitor_key o c [status|on|off|rotate|token]
 do the read-only monitoring key (help monitor): status (default) | on (login omci-monitor made, key printed) | off (login, key, sessions removed) | rotate (a new key) | token
 rc 0 2 6 7
 c on off usage owner-only failed internal
 out enabled user ready object methods changed new_token sessions_ended token
 fx /etc/config/omci_agent main.monitor, /etc/config/rpcd, /etc/omci_monitor.token; refused through the HTTP door (owner-only)
v try w u CHANGE...
 do a trial: old values saved, changes applied in order (undone in reverse); reverts by itself (help safety) unless confirm. CHANGE: uci:CFG.SEC.OPT=V, uci:CFG.SEC.OPT= (delete), uci:CFG.SEC.LIST+=V / -=V, uci:gpon.u_NAME=profile / uci:gpon.u_NAME= (a custom profile made / removed: help profile), env:NAME=V, env:NAME= (unset), service:NAME=running|stopped, profile:NAME | profile:FILE (help profile, help targets)
 o --dry-run f - show the diff (old -> new [class]), each change's effect class, side effects (also), doors, refusals; write nothing; never rc 3: needs[] lists the flags the real call would need (--accept-one-way=DOOR, --i-understand); preview = what the OLT would see with the call's identity changes (help profile: preview)
 o --revert-after u:1-cfg:max_revert_after cfg:revert_after seconds until it reverts (default 300, at most 3600; with --bounded 30-120, default 120)
 o --bounded f - a BOUNDED trial (help safety: trial.bounded): every change of the call ONE experiment, applied together (one re-registration), reverted at its deadline ALWAYS (at most 120 s, never kept, extended or joined), its evidence saved on the module before the revert; refused, nothing changed, when the overlay lacks room for it
 o --wait f - with --bounded: stay until the revert and answer its verdict (one line: reverted at T s, the archive, settings equal to the saved ones)
 o --permanent f - no trial: kept at once (still revertible later: revert EID); not with --revert-after/--keep-if-held/--heartbeat
 o --keep-if-held f - at the deadline a verdict held or better keeps it instead of reverting
 o --across-reboot f - the trial survives ONE announced reboot (omng agent do reboot); set by itself for next_boot / uboot effects
 o --heartbeat u:1-cfg:max_revert_after - revert if no omng agent call for this many seconds (use when a change can cut you off)
 o --join s - add these changes to the open experiment EID
 o --note s:200 - why (kept in history as the note: personal, in a report only with the user's consent, never in an issue)
 o --i-understand f - pass a re-registration limit, once the owner agreed
 o --accept-one-way=DOOR e:goi_config|identity|chip - pass a door a trial can hold: goi_config (the calibration: env:goi_config, or the import's options uci:gpon.goi.*), identity (an answer row of ME 2 / 7 / 256 / 257 added to or removed from a custom profile's answer list, uci:gpon.u_NAME.answer), chip (the board's own EEPROM chip: door.chip.write); what boots and the overlay are never a trial (help safety)
 rc 0 2 3 4 5 6 7 8
 c applied dry-run unchanged usage needs-ack attempt-limit busy off refused failed experiment-open nothing-open internal not-installed running
 out id changes[]{target,from,to,effect,class,owner,olt_visible,door,note,also} diff[] effects{} olt_before trial{revert_in_s,keep_if_held,across_reboot,heartbeat_s,bounded,collect_in_s,archive} verdict{line,reverted_at_s,archive,archive_bytes,settings_equal,differs[],collection} attempts_24h limit retry_in_s needs_reboot warning revert_costs costs{reregistrations,counted,verdict,host_link,why[]} needs[] ask errors[] preview{same,plan,checks[],changes[],cells[],suggest[],name,label,base,grade,overrides[],error,detail}
 fx writes uci (with a config change event: the owner applies it, help keys) / fw_setenv / starts-stops a service; journal on flash; starts the revert timer; a reregister effect or a credential change is a re-registration. changes[] has ONE shape in every reply, values in clear (a file's text, or a value over 1 KiB, by its size); class = what applying it costs: live (applied at once) | re-registration (the line re-registers with the OLT) | reboot (read at the next boot) | action | none (nothing reads it) | unknown (outside the registry); diff[] / effects{CLASS:[targets]} (dry-run); olt_before (applied) = what the OLT did in the trial's length before the apply (help safety: trial.olt); ask (dry-run): the real call's question for the owner; costs: reregistrations = how many the OLT will see (the apply, and the revert unless confirmed), counted = they count now (help safety: attempts), verdict possible|not-possible|unknown (not-possible: no light, the trial ends undecided), host_link true = the router link changes: only a confirm keeps it, why[] = the reasons in words
v confirm w u [EID]
 do keep the open trial (its old values stay kept: revert EID undoes it later)
 rc 0 2 4 5 6 7 8
 c kept usage busy off not-trial nothing-open refused internal failed not-installed running
 out id olt{before,after,says}
 fx stops the revert timer; history entry outcome kept
v revert w u [EID]
 do undo the open experiment now, or a confirmed one / a revertible run by EID (while its old values are kept)
 o --force f - restore also values changed by someone else since the experiment wrote them (person only)
 o --why s - your reason: added to the record's note (personal: in a report only with the user's consent, never in an issue)
 o --i-understand f - pass the cool-down, once the owner agreed
 rc 0 2 3 4 5 6 7 8
 c reverted partly revert-failed usage attempt-limit pending busy off nothing-open not-revertible no-such-experiment internal failed not-installed running
 out id restored[]{target,from,to,why} kept[]{target,why} failed[]{target,why} restarted[] attempts_24h limit retry_in_s olt{before,after,says} verdict{line,reverted_at_s,archive,archive_bytes,settings_equal,differs[],collection}
 fx restores old values; partly = a value changed since was kept (changed-since); restarted = programs started again after the restore (omcid, when it ran at the apply and does not now); a value that cannot be read (the boot loader settings unreadable) is never written over: revert-failed, the boot step retries; undoing an OLT-visible change is an attempt (help safety: attempts.cooldown). EID not open and not kept: no-such-experiment = never made; not-revertible = closed already, a command / action, or its old values pruned
v extend w u [EID]
 do more time for the open trial
 o --by u:1-cfg:max_revert_after - required: seconds to add (the trial ends at most max_revert_after from now)
 rc 0 2 4 5 6 7 8
 c extended usage busy off nothing-open refused internal failed not-installed running
 out id revert_in_s warning
 fx journal rewritten
v do w u reregister|restart:SERVICE|reboot
 do one recorded action, not undoable; reregister = omcid re-registers with the OLT; restart:omcid; reboot = announced reboot (an --across-reboot trial survives it once)
 o --why s - your reason (the record's note: personal; never sent to the reboot record or the log)
 o --i-understand f - pass a re-registration limit, once the owner agreed
 rc 0 2 3 4 5 6 8
 c done failed usage attempt-limit refused busy off internal not-installed running
 out id action attempts_24h limit retry_in_s warning
 fx restart:omci_agent refused (it runs the revert timer); reboot, and any other restart, tells the OLT with a PLOAM Dying_Gasp right before the reset when the identity in force does (doc:persona cells[] row dying_gasp: in_force.value on); reregister and restart:omcid never send one (the OLT re-admits a quick return sooner without it)
v run w u -- COMMAND ARGS...
 do runs any command (no shell), recorded with its exit and output; the boot loader settings, the configuration, the installed models (/etc/omci-ng/models), the OLT-image pretence and the start-at-boot links are read before and after it, whatever the command, and what it changed is kept (help safety: run.save), so revert EID undoes it; use try when it can express the change, and inspect for a read (help inspect)
 o --why s - your reason (the record's note: personal)
 o --timeout u:1-600 60 seconds before the command is killed (over HTTP the call answers rc 8 running after 25 s and the command goes on)
 o --accept-one-way=DOOR e:goi_config|uboot|slot|wipe|identity|github|chip - the command reaches a one-way door's effect (best-effort scan of its words, the door lines of help safety)
 rc 0 2 3 4 5 6 8
 c done usage needs-ack busy off refused failed internal not-installed running
 out id exit duration_ms stdout_tail stderr_tail doors[] revertible saved[] warning needs[]
 fx whatever the command does, under the shared lock (other write verbs answer busy meanwhile; a trial's automatic revert waits for it); a command naming omci_agent or collect_personal is refused (help safety: owner_only); the boot loader settings unreadable before the command = nothing run (rc 6 failed); rc 0 even when the command failed: read exit; stdout_tail / stderr_tail = the last 4096 bytes of each stream, all the run keeps; a process the command leaves running with its output open is waited for, up to --timeout. revertible true = what it changed is kept (saved[] = those targets: env:NAME, file:PATH, link:/etc/rc.d/X, or cmd:… a program's own undo — help safety: run.undo) and omng agent revert EID restores it (a value changed again since is kept, as for a trial)
v timer s c -
 do the revert timer (procd instance omci_agent/timer while a trial is open)
 rc 0
 c -
 out -
 fx reverts or keeps the trial (help safety)
v boot s c [rest]
 do the boot step (before omcid starts), once per boot: an open trial not kept for an announced reboot is reverted (closed by boot); another module's journal moved aside; rest = what it leaves when no trial was open (agent.json, another module's kept records), run by /etc/init.d/omci_agent
 rc 0 7
 c -
 out -
 fx journal
v off s c -
 do the switch went off (run by /etc/init.d/omci_agent's reload): the open experiment made through the API is reverted, closed by switch (one the module made itself — the Connection assistant's identity fix, omng profile import — goes on until its own end); refused while the API is on
 rc 0 2 6
 c nothing-open usage refused
 out -
 fx journal; the history names the switch as the closer
v close s u revert timer|switch, or keep timer
 do the system's close of the open experiment: run by the revert timer and by off, which execute agent.uc themselves (no omng agent verb and no HTTP method reaches it: who closed an experiment is never a caller's word)
 o --why s - reason (kept in history)
 o --trigger e:deadline|refused|disabled - the timer's reason
 rc 0 2 3 4 6 7
 c reverted partly revert-failed kept usage attempt-limit pending busy nothing-open not-trial internal failed
 out id restored[]{target,from,to,why} kept[]{target,why} failed[]{target,why} restarted[] attempts_24h limit retry_in_s olt{before,after,says} verdict{line,reverted_at_s,archive,archive_bytes,settings_equal,differs[],collection}
 fx as revert / confirm, closed by timer or switch; a bounded trial's close also packs its evidence and writes its verdict
v collect s u EID
 do a bounded trial's evidence, while the trial is in force: started by the revert timer alone, COLLECT_S before the deadline, in a session of its own (no omng agent verb and no HTTP method reaches it); the close kills it if it still runs
 rc 0 2 6 7
 c collected usage nothing-open failed internal
 out id bytes
 fx /etc/omci-ng/agent/evidence/EID.tgz (0600), staged in /tmp; reads only (help safety: trial.bounded); bytes = the archive's size (null when the collection stopped before packing: the close packs what it gathered); nothing-open = EID is not a bounded trial in force
v fingerprint s c -
 do this module's salted fingerprint (for the journal): the flash part's unique ID and the calibration (goi_config), each hashed with a random salt; the boot step reverts a journal one of them proves this module's
 rc 0 6
 c failed
 out salt uid bits calibration
 fx none
v auth s c -
 do makes the HTTP login follow the switch: on = rpcd login omci-agent with a new random token (ACL: the omci.agent object only); off = removed, its sessions ended (run by /etc/init.d/omci_agent)
 rc 0 2 6
 c on off usage failed
 out user changed new_token sessions_ended monitor{on,user,changed,new_token,sessions_ended}
 fx /etc/config/rpcd, /etc/omci_agent.token; never prints the token
v idle s c -
 do switches the API off after omci_agent.main.idle_off seconds with no agent call (procd instance omci_agent/idle)
 rc 0 2
 c usage
 out -
 fx omci_agent.main.enabled 0, then the login removed and an open trial reverted
v doc s u -
 do re-renders /var/run/omci-ng/agent.json from the journal
 rc 0
 c -
 out -
 fx writes agent.json

[exit] exit codes and the reply envelope
L: rc meaning (every non-zero exit says why on stderr, one line "omng agent: ...")
0 done (also unchanged, dry run)
2 unknown verb / option, a malformed target
3 needs --i-understand or --accept-one-way=DOOR; nothing was written
4 another action holds the lock
5 the agent API is switched off
6 refused by a checker, or failed; nothing left half-done
7 nothing to act on
8 still running (the HTTP door only): it goes on to its end, its outcome in status / history; never repeat it
9 wait: the condition did not hold within --timeout (the reply carries the last reading)
json every --json reply is ONE object: ok (bool), code (str: help verbs c=), rc (int, = the exit code; HTTP adds it too); ok false => error (one plain sentence) and often needs[] (the flags that would pass)
clock state, events, trace, live, get, history and status carry clock: mono_ms (now, ms of this boot: the axis of t_ms, mono_ms, uptime_s x 1000), wall (now, UTC), synced (the kernel's NTP status: false = the clock may be off; it starts at a file's time at boot), tz (the module's time zone, as syslog prints it); a moment T of this boot is wall - (mono_ms - T); events, trace and live give each moment's wall too
json.http rc -1 = the program gave no answer; code timeout = a read stopped after 28 s; code too-large (rc 6) = the answer was over 512 KiB, more than one HTTP reply carries: its error says what to ask instead (events, trace and live page themselves below it); a write verb is never stopped: rc 8 code running = still running after 25 s, it goes on to its end (never repeat it: status / history --last 1 give its outcome)

[profile] the module's identity to the OLT (the profile): base, family, changes, whose value, row grammar, fields
L: k v; f ID CLASS HOME | ME (read by the OLT at) | MODULE (the value if none other); HOME gpon.onu.HOME; never.CLASS = never in a profile
model what the OLT sees = the BASE (a stock ONT model: gpon.onu.persona; empty/auto = the one the identity names, generic = none; a u_NAME = the custom profile gpon.u_NAME, on its own base) + its FAMILY (the OMCI software family the model names, else the serial maker's) + the owner's CHANGES (gpon.onu options, and the items of the custom profile gpon.onu.persona names); get profile: = omcid's result
router the router gets the services as the OLT set them up (never.delivery) + router_advice[]: advice, never applied or checked
order per value: the owner's value (when valid: a gpon.onu option, or the custom profile's item) > the base > the family > the module; a refused one is named (doc:owner changes[] state refused, never quoted)
evidence model / maker facts (the OEM ONT's own answers) apply alone; provisional ones apply on a model only a name chooses, and on a model an identity applies only by the custom profile's switch +LAYER.KIND (gpon.u_NAME.fact) — a model presents the same whether its name or its identity chose it; lines = lines it worked on
change one option or list item per change: OPT=V, OPT= (the base's again), OPT+=ITEM, OPT-=ITEM; a revert restores the exact old list
names get doc:library = every device (devices[].name: what persona and profile:NAME take; auto true = the identity can choose it by itself; installed true = a model document installed from a profile file) and families[] (each family's label, maker, software); shipped in /usr/share/omci-ng/personas.json, installed ones in /etc/omci-ng/models/x_NAME.json (at most 4: omng profile list, and inspect -- profile list for what names each)
read get profile: (what is in force: base, family, cells[], facts[]: help doc.persona); get doc:owner (what became of each option and custom-profile item the owner set: help doc.owner); inspect -- profile export = the same as a file's text; get doc:olt_asked = what the OLT asked and how each rule answered
whose per row of cells[] (get profile:): model = what the layers under the owner give, owner = the owner's own value (store unit: a gpon.onu option; profile: the custom profile's item), in_force = what the OLT is shown or the module runs, in_force.from = whose value it is: unit (a gpon.onu option) | profile (the custom profile) | model | family | module; same false = the owner's value replaces the model's (the one judge of it: never compare the halves yourself), true = it equals what would apply without it; runs = what the module runs where it differs from what it presents
custom a custom profile = the section gpon.u_NAME (type profile; NAME 1-22 of a-z 0-9 _): label, base (the model it starts from), its cell / policy / class / attr / answer / fact lists (row.* below); it is in force while gpon.onu.persona names it. try uci:gpon.u_NAME=profile makes it (empty: its label, base and items are changes of the same call, after it), uci:gpon.u_NAME= removes it with every item (refused while gpon.onu.persona names it after the call: name another in the same call; its answer list goes through the identity door); a revert removes what the trial made, or makes it again whole, at its place — a section changed since the trial is kept
profile.NAME try profile:NAME = persona NAME and nothing else (the model chooser's choice): every option the owner set stays his and wins
profile.FILE try profile:FILE = omng profile import FILE --plan (loader, credential scan; a refusal is the error) + the file installed (profile:x_NAME) + persona x_NAME, nothing else; the revert removes it
shown an INSTANCE the original lacks (the class row CLASS=present makes a class answered, never an instance): the profile document (omng profile doc NAME) holds it — on the page: GPON > ONT Profile, Edit, Everything else > What the model states > Add a statement "An entity the original does not have" (class, instance, the values; the search's Show it opens it); by hand: model.mib_rows_text's instances.rows gets {class, evidence provisional, ids [ID...], id_common {ATTR: hex of the attribute's size}} and instances.ids_alone the class (ascending), model.rows_in_force provisional; imported, the instance is SHOWN: in the MIB upload (after the original's records), a Get answered from its values (else the class's defaults, else zero), an OLT Set kept and read back, nothing reaching a handler or the driver (an ME 336 so shown never puts the module to sleep); its class is then answered (the class set gains it). The loader refuses the document (inspect -- profile import FILE --plan, try profile:FILE), naming the class: a class with no layout, an attribute the class lacks, a value of the wrong size / at a table / at an identity cell, values of a class the module makes itself, an instance two rows give, a class listed in ids_alone that the entity texts also give lines of, a row of a class the original lacks that nothing makes (ids_alone forgotten)
oem a base built on an OEM's own tables (device.oem_tables {id, sha256, label}: its class set and class layouts, library data) is NAMED in an export, never carried: the import takes the tables from this firmware's library, found by the OEM binary's hash (a corrected transcription still serves an old export); a firmware without that binary's tables refuses the file ("this profile needs the LABEL tables of a newer firmware: update the module first"); a class entry's `unsupported` [n…] names the attributes the stock ONT's record holds and does not serve the OLT (no Get, Set or upload reaches them; the module keeps their place in a Create and their default) — another thing than the answer policy's row unsupported, which is what the module answers for a request it cannot carry out
preview try … --dry-run: preview = omcid's own resolver on the call's identity options (gpon.onu label / model / change options and a custom profile's options gpon.u_NAME.OPTION, at the values the call gives, "" = unset) over the saved settings, nothing written — the options of one custom profile only, the one gpon.onu.persona names (the call's, else the saved; another: error refused, detail naming it): same (the OLT sees no difference), plan{reregister[],live[],refused[]} (what applying does, by effect), checks[]{uci,item,ok,why} (the option validator; a list's items one row each, item null for a value that is no list item), changes[] (each change's state applied|same|refused|unused and why, as doc:owner), cells[] (the draft's doc:persona cells[], each row as get profile: renders it: whose shows which value would be in force), suggest[] (answer rows offered from what the OLT asked and was refused: row, evidence, source; help profile row.*); null = the call changes no identity option. A profile:FILE (or profile:-) is previewed by its import plan instead (omng profile import FILE --plan: the file as the model chosen, over the saved settings): name, label, base, grade, overrides[] (the cells[] rows with same false once it is in force: {id, owner, model}), checks[] (doc:owner's rows for the saved settings {uci,item,ok,why}: ok false = a value that would be refused); error not_running | combined (a profile file and another identity option in one call: the plan judges the saved settings — preview each alone) | refused | failed, detail = why
ex omng agent try profile:fgw6 | base fgw6, no change
ex omng agent try uci:gpon.u_new=profile uci:gpon.u_new.label=Mine uci:gpon.u_new.base=fgw6 uci:gpon.u_new.cell+=256.4=2 uci:gpon.onu.persona=u_new | a custom profile made and put in force, as one trial
ex omng agent try uci:gpon.u_mine.policy+=unknown_class=4 | an answer slot in the custom profile u_mine (gpon.onu.persona names it)
ex omng agent try uci:gpon.u_mine.answer+=350.create=0 | ME 350 creates answered done, not carried out
ex omng agent try uci:gpon.u_mine.answer+=256.get=6 --accept-one-way=identity | door identity: after the owner agreed
ex omng agent try uci:gpon.u_mine.fact+=-family.refusals | the family's refusals set aside
ex omng agent try profile:/tmp/x.ontprofile.json | an export as a trial
row.answer CLASS.ACTION[.INSTANCE][/MASK]=RESULT
row.attr CLASS.N=r|rw|absent|present
row.class CLASS=absent|present
row.policy NAME=WORD|NAME=VALUE
row.fact +LAYER.KIND|-LAYER.KIND
row.words ACTION create delete set get get_next get_current_data set_table test; KIND policy known_classes absent_classes success_classes refusals fixed_answers classes ext_lengths instances (or a cell row's id: the cell rows below); LAYER model|family; NAME a policy row (cell rows of kind policy, with their words); RESULT 0-7|9; CLASS, INSTANCE 0-65535; MASK 0x0001-0xffff (set get get_next get_current_data set_table); N 1-16; no blank
f vendor_id label vendor_id | 256.1, 6.5 | the EEPROM's, else SPGA
f equipment_id label equipment_id | 257.1 | the EEPROM's, else SPGMAC
f ont_version label ont_version | 256.2 | the EEPROM's
f sw_version_0 label omcid_version | 7.0.1 | the boot loader's image0_version
f sw_version_1 label omcid_version2 | 7.1.1 | the boot loader's image1_version
f omcc model omcc_version | 257.2 | 160
f shape.template model mib_file | the MIB upload | automatic
f shape.uni_type model uni_type | the MIB upload | pptp
f shape.veip_layout model veip_layout | the MIB upload | stock
f shape.pon_slot model pon_slot | the MIB upload | the template's
f shape.ip_hosts model ip_hosts | the MIB upload | 1
f base change persona | - | automatic
custom (no option of the unit: an item of the custom profile — a cell, a policy row, its class / attr / answer / fact lists: the cell rows' homes below — or an import brings it) tm_option ident_pad card_identity iop_mask product_code sw_committed_0 sw_active_0 sw_valid_0 sw_product_0 sw_hash_0 sw_committed_1 sw_active_1 sw_valid_1 sw_product_1 sw_hash_1 sw_image_state sink_classes router_point me_types test_readings ext_lengths refusals accept policy class_set class_facts oem_tables fixed_answers dying_gasp modes leaves family fact_switches router_advice
never.delivery uvlan tvlan mc_vlan mgmt_vlan
never.credential nSerial ploam_password ploam_password_fmt omci_loid omci_lpwd
never.hardware mib_data tconts queues schedulers firmware_slots measurements network.host_dev.macaddr eeprom_a0
group profiles Custom profiles | A custom profile changes values of a model without changing the model. The profile in use is the one the module answers with.
group values Presented values | Values the OLT reads besides the label values. Each one here replaces the model's.
group ports Ports and cards | How the MIB the OLT uploads is laid out.
group answers Answers | How the module answers what the OLT requests.
group iop Compatibility switches | Workarounds for particular OLTs, each off unless the chosen model sets it. Switch one on only for the symptom it names under "What each switch does", or when a set-up guide for this line names it.
group leave Leaving the line | What the module tells the OLT before it goes off the line.
cell vendor_id attribute 256.1 values ident:4:1 common unit gpon.onu.vendor_id | Vendor ID
cell equipment_id attribute 257.1 values ident:20:1 common unit gpon.onu.equipment_id | Equipment ID
cell ont_version attribute 256.2 values ident:14:1 common unit gpon.onu.ont_version | ONT version
cell sw_version_0 attribute 7.0.1 values ident:14:1 common unit gpon.onu.omcid_version | Software version
cell sw_version_1 attribute 7.1.1 values ident:14:1 common unit gpon.onu.omcid_version2 | Software version (image 1)
cell omcc attribute 257.2 values omcc:128,129,130,131,132,133,134,150,160,161,162,163,164,176,177,178,179,180 common unit gpon.onu.omcc_version | OMCC version
cell tm_option attribute 256.4 values enum:0|1|2 profile cell:256.4 | Traffic management option | The OLT uses this number to configure upload queues. With 0, queues run in priority order. With 1, each gets a fixed share of the upload speed. With 2 (default), both apply. A wrong value can slow or stop uploads. Change it only if a set-up guide for this line specifies a value or uploads fail while everything else works. T&W firmware reports 2 to Huawei OLTs and 0 to others. Vivo and Movistar lines use 1.
cell product_code attribute 257.3 values num:0:65535 profile cell:257.3 | Vendor product code | The product code the OLT reads in ONU2-G. Where the model states none, the MIB's own value is sent.
cell sw_committed_0 attribute 7.0.2 values enum:0|1 profile cell:7.0.2 | Image 0 committed | Whether software image 0 is the committed one, as the OLT reads it. The unit's own state is sent unless the model states both images.
cell sw_active_0 attribute 7.0.3 values enum:0|1 profile cell:7.0.3 | Image 0 active | Whether software image 0 is the running one, as the OLT reads it. The unit's own state is sent unless the model states both images.
cell sw_valid_0 attribute 7.0.4 values enum:0|1 profile cell:7.0.4 | Image 0 valid | Whether software image 0 is valid, as the OLT reads it. The unit's own state is sent unless the model states both images.
cell sw_product_0 attribute 7.0.5 values ident:25 profile cell:7.0.5 | Image 0 product code | The product code of software image 0 the OLT reads. None unless the model states it.
cell sw_hash_0 attribute 7.0.6 values hex:16 profile cell:7.0.6 | Image 0 hash | The 16-byte hash of software image 0 the OLT reads. None unless the model states it.
cell sw_committed_1 attribute 7.1.2 values enum:0|1 profile cell:7.1.2 | Image 1 committed | Whether software image 1 is the committed one, as the OLT reads it. The unit's own state is sent unless the model states both images.
cell sw_active_1 attribute 7.1.3 values enum:0|1 profile cell:7.1.3 | Image 1 active | Whether software image 1 is the running one, as the OLT reads it. The unit's own state is sent unless the model states both images.
cell sw_valid_1 attribute 7.1.4 values enum:0|1 profile cell:7.1.4 | Image 1 valid | Whether software image 1 is valid, as the OLT reads it. The unit's own state is sent unless the model states both images.
cell sw_product_1 attribute 7.1.5 values ident:25 profile cell:7.1.5 | Image 1 product code | The product code of software image 1 the OLT reads. None unless the model states it.
cell sw_hash_1 attribute 7.1.6 values hex:16 profile cell:7.1.6 | Image 1 hash | The 16-byte hash of software image 1 the OLT reads. None unless the model states it.
cell hardware.iphost_mac attribute - - mac unit network.host_dev.macaddr | IP host MAC address
cell shape.template shape - ports file:71 unit gpon.onu.mib_file | MIB template
cell shape.uni_type shape - ports enumi:pptp|veip unit gpon.onu.uni_type | UNI type
cell shape.veip_layout shape - ports enumi:stock|prx126 unit gpon.onu.veip_layout | VEIP layout
cell shape.pon_slot shape - ports num:0:255 unit gpon.onu.pon_slot | PON slot
cell shape.ip_hosts shape - ports uint:1:10 unit gpon.onu.ip_hosts | IP hosts
cell unknown_class policy - answers enum:default|4|0 profile policy:unknown_class | Unknown class | What the module answers when the OLT addresses a class the stock ONT does not have. Done, with nothing: the module reports success, stores nothing, applies nothing and returns no values.
 words default=The module's own answer; 4=Unknown entity (result 4); 0=Done, with nothing (result 0)
cell create_unknown_class policy - answers enum:unknown_class|default|4|0 profile policy:create_unknown_class | Create of an unknown class | What the module answers when the OLT creates an entity of a class the stock ONT does not have. As for an unknown class: the same answer as for any other request about that class.
 words unknown_class=As for an unknown class; default=The module's own answer; 4=Unknown entity (result 4); 0=Done, with nothing (result 0)
cell absent_instance policy - answers enum:default|5 profile policy:absent_instance | Absent instance | What the module answers when the OLT addresses an instance the stock ONT does not have.
 words default=The module's own answer; 5=Unknown instance (result 5)
cell absent_action policy - answers enum:default|2 profile policy:absent_action | Request unsupported by the class | What the module answers when the OLT creates or sets an entity whose class, in the stock ONT, does not take that request.
 words default=The module's own answer; 2=Command not supported (result 2)
cell get_undefined policy - answers enum:default|1|3|9_bare|9_masks profile policy:get_undefined | Undefined attribute | What the module answers when the OLT reads a value the entity does not have.
 words default=The module's own answer; 1=Processing error (result 1); 3=Parameter error (result 3); 9_bare=Attribute failed (result 9) without masks; 9_masks=Attribute failed (result 9) with masks
cell table_with_others policy - answers enum:stock|all profile policy:table_with_others | Table with other values | A read of a table together with other values answers all of them at once.
 words stock=As the stock ONT; all=All of them
cell unsupported policy - answers enum:default|refuse|success profile policy:unsupported | What the module cannot carry out | For OLT requests the module cannot fulfil, "Accept and store" reports success and keeps the request. The Connection page lists it. "Refuse" reports that the module cannot fulfil the request. "Accept without storing" reports success and stores nothing. When this is not set, the module follows the rule of the operator's ONT model above.
 words default=Accept and store; refuse=Refuse; success=Accept without storing
cell ext_vlan_tpid_8100 policy - answers enum:off|on profile policy:ext_vlan_tpid_8100 | VLAN rule tag type read as 0x8100 | The OLT reads the tag type 0x8100 in a new VLAN rule table, as this model reports it. Traffic uses 0x8100 either way until the OLT sets one.
 words off=Off; on=On
cell cp_vendor_from_mib policy - answers enum:off|on profile policy:cp_vendor_from_mib | Card vendor code from the MIB | The cards report the vendor code of the MIB template, not the module's.
 words off=Off; on=On
cell cp_type_any policy - answers enum:off|on profile policy:cp_type_any | Card of any type | A cardholder or circuit pack of any plug-in type is accepted.
 words off=Off; on=On
cell dyn_pwr_later policy - answers enum:off|on profile policy:dyn_pwr_later | Power saving, newer layout | Power saving is reported in the newer layout; the module itself never sleeps.
 words off=Off; on=On
cell ani_g_test_any_select policy - answers enum:off|on profile policy:ani_g_test_any_select | Optical test of any kind | Any optical test the OLT requests runs the self test.
 words off=Off; on=On
cell activate_keeps_commit policy - answers enum:off|on profile policy:activate_keeps_commit | Activation keeps the commit | When the OLT activates the other software image, the module reports it running and keeps the committed one, as this model does. Until the OLT commits it, a restart of the module comes back on the committed image.
 words off=Off; on=On
cell card_identity policy - values enum:0|1|all profile policy:card_identity | Card identity | Use this only if the OLT rejects the module after you copy the identity from the operator's ONT. The OLT reads hardware versions for the module and each card. Some OLTs reject mismatches. The second choice copies the ONT Version to every card. The third choice also copies the vendor and equipment ID when all three are set. If ONT Version is empty, this setting has no effect.
 words 0=Off; 1=The ONT version on every card; all=The ONT version, vendor ID and equipment ID on every card
cell iop_mask policy - iop num:0:4294967295 profile policy:iop_mask | Compatibility switches | One switch per bit of the compatibility mask the GPON service starts with; each switch shows its bit value.
cell dying_gasp policy - leave enum:on|off profile policy:dying_gasp | Dying Gasp | A Dying Gasp tells the OLT that the module is about to go off the line, so the OLT does not report a fault.
 words on=Announce it; off=Do not announce it
fact policy Answer policy | How the stock ONT answers what it does not have or cannot do, and its own behaviours.
fact known_classes Known classes | The classes the stock ONT has.
fact absent_classes Absent classes | Classes the stock ONT does not have.
fact success_classes Success classes | Classes the stock ONT answers with success although it does not have them.
fact refusals Refusals | Requests the stock ONT refuses, each with the result it gives.
fact fixed_answers Fixed answers | Requests the stock ONT always answers with one result.
fact classes Class facts | How the stock ONT lays out a class's attributes and which of them it lets the OLT read or set.
fact ext_lengths Extended lengths | The lengths of the stock ONT's extended answers.
fact instances Instances | The instances the stock ONT makes by itself, and their values.

[targets] what get reads and try writes (TARGET grammar)
L: target verbs reads/writes
uci:CFG[.SEC[.OPT]] get,try a UCI package / section / option (/etc/config); reply exists, value, secret, key (the option's facts); try changes options, and of sections only a custom profile (uci:gpon.u_NAME=profile makes it, uci:gpon.u_NAME= removes it: help profile)
key:CFG.SEC.OPT get the option's registry facts: effect owner trigger secret owner_only judge note format meaning default unchanged[] (the stored values that are its default; null = the option absent) also[] side detail (the text LuCI shows for it) when verify risk bits[]{bit,word,known,label,does,when,verify,risk} (help keys, keys.guide)
env:NAME get,try one U-Boot variable (fw_printenv); env:* = all
me:CLASS[.INST[.ATTR]] get omcid's MIB: one ME (me.get) or every instance of a class with values (mib.dump), and the instances the module shows the OLT without holding them (shown true: their values as the OLT reads them, its kept writes included); numbers; ATTR 1-16
service:NAME get,try a procd service: init_script, state (running|stopped|crash-loop or stopped), instances, running, procd
driver:onu|optic VERB [ARGS] get a driver CLI GETTER (its name ends in g); the words after it up to the next option or target
file:PATH get an absolute path, up to 64 KiB; a status document of omcid whole, up to its own bound (/var/run/omci-ng/omcid.json 16383 bytes, /var/run/omci-ng/persona.json 98303 bytes, /var/run/omci-ng/owner.json 65535 bytes, /var/run/omci-ng/library.json 131071 bytes): one larger is refused; /proc/driver/onu/{gtc,gtc_clear,merge} are refused (a read of them changes the driver: run reads them, recorded)
proc:[NAME] get the processes, from /proc (none started): value {processes, kernel_threads (counted, not listed), cut, list[]{pid, ppid, name, state (the kernel's letter: R running, S sleeping, D waiting on I/O, Z ended and not reaped, T stopped), threads, rss_kb, vsz_kb (memory held / mapped), cpu_ms (CPU time since it started), age_s (since it started; small beside the uptime = restarted), cmd}}, largest rss_kb first; proc:NAME = only those named NAME (exists false: none)
profile: get,try the module's identity to the OLT: get = doc:persona persona + writer_running; try: help profile
doc:NAME get a status document by its name in help docs (the first word: doc:ngd_events is events.json) + age_s (seconds since written, monotonic; null for a bare document: help docs age=no) + writer_running; a name that is not a file says where it comes from; doc:live adds sample_age_s (its newest sample's age: help docs)
change.op TARGET=VALUE set · TARGET= delete (uci) / unset (env) · uci:...LIST+=V add a list item · uci:...LIST-=V remove one
change.uci named sections only (CFG.SEC.OPT); a section that does not exist is refused; effect from help keys
change.env effect uboot (read at the next boot); an ordinary trial unless a door says otherwise (help safety): env:goi_config = door goi_config (old value stored and read back before the write); a variable that picks what boots or a value that keeps U-Boot from starting a firmware (bootdelay < 0) = door slot, the reset's marker pp_reset = door wipe: both refused (never a trial: run with the door when the user asks); the boot loader settings unreadable = refused, nothing written; the boot loader page's checker findings on an ordinary change come as its note
change.derived a change of a UCI option whose owner writes a U-Boot variable (help safety: door.*.uci) brings that variable as a change of its own: derived, not written by the trial, its old value kept and restored by the revert
change.unread an option whose facts the option table did not give (its program failed or timed out) refuses the whole try, rc 6 refused "the option table could not be read for NAMES: nothing was changed" — no change is made or recorded without knowing whether its value is a credential
change.profile profile:NAME (auto, generic, a device) | profile:FILE (an export, absolute path) | profile:- (the export's text on standard input, <= 480 KiB: over HTTP the try method's stdin, at most about 64 KiB per request — uhttpd's limit): a trial of gpon.onu changes (help profile)
change.service effect live; NAME = a procd service or the program one runs (service:omcid = omcid.sh); service:omci_agent=stopped refused (it runs the revert timer); its revert reads procd first: a state that could not be read puts it back to its state before the trial, said in restored[].why (from null)
key.covered gpon.* and sfp_eeprom.default.* : the registry lists every reader; an option of theirs without a row = effect none (nothing reads it)

[safety] the trial: what reverts it, verdicts, doors, attempt limit, privacy
L: k v (times in seconds unless named)
door goi_config the laser calibration (U-Boot variable goi_config, in the boot loader settings partition mtd1): unique per module, without it the laser never fires
ask.goi_config this rewrites the laser calibration, which exists only on this module: a wrong value stops the laser, and only the old value kept by this trial can bring it back
door.goi_config.trial yes: try passes it with --accept-one-way=goi_config (the old value stored and read back before the write)
door.goi_config.env try env:NAME for NAME matching (anchored): goi_config
door.goi_config.uci try uci:gpon.goi.overwrite / uci:gpon.goi.goivalue (the calibration import: config_onu writes gpon.goi.goivalue into goi_config when gpon is committed with gpon.goi.overwrite 1) — when goi_config would get ANOTHER value, from the import the change arms or the one its revert re-arms (an import of the value in place writes nothing: no door); while such an import is pending also any try that commits gpon, and any run; the trial keeps goi_config's old value as a change of its own, its revert restores it
door.goi_config.run mtd write / erase of the boot loader settings (mtd1) · dd onto mtd1 · flash_erase of mtd1 · omng unit_env envtest / rebuild --go (rewrites mtd1 block by block) · luci.gpon unit_env_envtest (the same test) · fw_setenv -s FILE (any variable) · config_onu update (the calibration import) · a command naming gpon.goi.* (the calibration import's options) · goi_store_uboot.sh / luci.gpon goi_store (the calibration written into the boot loader settings)
door uboot the boot loader itself (mtd0): a module whose boot loader does not start needs a serial cable
ask.uboot this rewrites the boot loader itself: if the write fails or the new one does not start, the module never starts again until someone connects a serial cable to it
door.uboot.trial no: try refuses it (rc 6 refused, the error gives the run command); run passes it with --accept-one-way=uboot
door.uboot.run mtd write / erase of the boot loader (mtd0) · dd onto mtd0 · flash_erase of mtd0
door slot what boots: a firmware image (sysupgrade, a write to a firmware partition), a boot loader setting that picks the slot or the boot command, or one that stops U-Boot from starting a firmware by itself
ask.slot this changes which firmware the module starts, or whether it starts one at all: if that firmware does not start, nothing can undo it without a serial cable
door.slot.trial no: try refuses it (rc 6 refused, the error gives the run command); run passes it with --accept-one-way=slot
door.slot.env try env:NAME for NAME matching (anchored): bootcmd altbootcmd preboot bootargs committed_image image[0-9]+_is_valid select_image flash_flash boot_image[0-9]* kernel[0-9]*_from_sf(_std)? kernel[0-9]*_offs image[0-9]+_addr max_kernel_size ram_addr loadaddr flashargs addmisc addmtdparts[0-9]* mtdparts magic_addr magic_val act_img_addr activate_image c_img bootcount bootlimit upgrade_available — and every script the boot command runs (run NAME, followed from bootcmd / preboot / altbootcmd in the module's own settings)
door.slot.value try env:bootdelay=V when the boot loader checker (config_onu uboot_check) finds bootdelay_negative / bootdelay_format: a negative or malformed bootdelay: U-Boot never starts the firmware by itself, only a serial console can; a checker that cannot judge the value counts as the door
door.slot.run sysupgrade · mtd write / erase of a firmware partition · dd onto a firmware partition · flash_erase of a firmware partition · omng flash_test run · omng flash_map copy / upgrade / start / layout run, preinit, finish (the other slot, which slot boots or the layout) · config_onu uboot_set / uboot_undo / uboot_sf / uboot_defaults (boot loader scripts) · omng unit_env restore (rewrites the boot scripts flashargs / addmisc) · omng unit_env reset --other-slot (erases the other firmware slot) · fw_setenv -s FILE (any variable) · luci.gpon slot_switch / uboot_apply / uboot_undo / flash_copy_start / flash_upgrade_start / flash_start / flash_layout_start / flash_test_start · rpc-sys upgrade_start (a sysupgrade)
door identity what the module answers the operator about its own identity (ONU data, software image, ONU-G, ONU2-G): the operator judges the module by these answers
ask.identity this makes the module answer the operator differently about what device it is: the operator may then treat it as another device, refuse it or restart its set-up until the trial reverts
door.identity.trial yes: try passes it with --accept-one-way=identity (the old value stored and read back before the write)
door.identity.item try uci:gpon.@profile.answer when an item added or removed matches (2|7|256|257)\..*: an answer row of ME 2, 7, 256 or 257
door.identity.run a command naming a custom profile's answer list (gpon.u_NAME.answer)
door github a public issue and a secret gist posted to GitHub under the owner's GitHub login (gh_issue submit, LuCI's report form, omng agent issue --submit): it cannot be taken back from the module, only deleted on GitHub
ask.github this posts a public issue on the project's GitHub page under the owner's GitHub login, with a secret gist that anyone with its link can read (the module's report without personal data and the details sent with it): it cannot be taken back from the module, only deleted on GitHub
door.github.trial no: try refuses it (rc 6 refused, the error gives the run command); run passes it with --accept-one-way=github
door.github.run gh_issue submit (an issue and a gist posted to GitHub) · luci.gpon gh_send (the same post)
door wipe the overlay (every setting, the configuration, the journal of this API and its saved old values): nothing is left to restore from, so no revert can undo it
ask.wipe this erases every setting of the module, with the saved old values that undo every other change: nothing can be restored afterwards
door.wipe.trial no: try refuses it (rc 6 refused, the error gives the run command); run passes it with --accept-one-way=wipe
door.wipe.env try env:NAME for NAME matching (anchored): pp_reset
door.wipe.run firstboot / jffs2reset / jffs2mark (the overlay erased, now or at the next start) · omng unit_env reset --go / --preinit (the reset to defaults: the overlay erased at the next start, the GPON identity back to the factory serial) · luci.gpon unit_env_reset (the same reset) · mtd write / erase of the overlay partition (rootfs_data) · fw_setenv -s FILE (any variable: the reset marker pp_reset among them) · rpc-sys factory (the overlay erased)
door chip the board's own EEPROM chip (on a board whose chip answers the router at A0h and can be written): the six vendor fields written into it; a revert restores the settings, never the chip
ask.chip this writes the module's own EEPROM chip. Taking the setting back does not take the chip back: what the chip held before the first write is kept in /etc/omci-ng/chip_a0.original
door.chip.trial yes: try passes it with --accept-one-way=chip (the old value stored and read back before the write)
door.chip.write try uci:sfp_eeprom.default.chip_write=1 (switched on), or uci:OPTION=V (a value, not the one in place) while chip_write is 1 (before or by the same call), OPTION one of a0_vendor_name a0_vendor_oui a0_vendor_pn a0_vendor_rev a0_vendor_sn a0_date_code — when doc:sfp_i2c chip_write.supported is true or cannot be read (false: ordinary settings): the EEPROM monitor writes the set a0_* fields into the board's own chip at the commit while chip_write is 1; switching it off or emptying an OPTION is no door; the revert restores the settings, never the device
door.chip.run a write into /proc/driver/sfp_i2c/chip_a0 (the chip itself) · a command setting sfp_eeprom.default.chip_write to 1
door.run run -- COMMAND reaches door.DOOR.run (a best-effort scan of its words); run -- fw_setenv NAME [VALUE]: NAME's door from the env and value lines above, as try would judge env:NAME=VALUE
owner_only omci_agent.* (try uci:omci_agent.SEC.OPT, a run command naming omci_agent): refused rc 6 — the agent API's own settings (omci_agent: the switch, the idle switch-off, the trial times) are the owner's to change, on the PON Logger page — an agent cannot change its own access; read them with omng agent status or get uci:omci_agent.main.OPTION
owner_only uci:pon_watch.main.collect_personal (try, a run command naming collect_personal): refused rc 6 — pon_watch.main.collect_personal: the owner's (try refuses it, rc 6): the owner's consent, on the PON Logger page — an agent never changes it; read it with get uci:pon_watch.main.collect_personal
run.save every run -- COMMAND reads the state below before the command and again after it, whatever the command (a script, an editor, cp, sed -i ...); what it changed is kept and revert EID restores it (a value changed again since is kept, as for a trial); saved[] names each target (env:NAME, file:PATH, link:PATH, cmd:...); a command that changed none of it has nothing to revert. The boot loader settings unreadable before the command = nothing run (rc 6)
run.save.env every boot loader variable (fw_printenv): the ones the command changed, created or deleted, with their old and new values
run.save.config every file of /etc/config: the ones the command changed, created or removed (text and mode); the revert announces each file it restores to its package, as a Save does
run.save.profiles every file of /etc/omci-ng/models (the models installed from profile files): the ones the command changed, created or removed
run.save.olt_fw the file /etc/omci-ng/olt_fw.state (the OLT software-image pretence): changed, created or removed
run.save.boot every link of /etc/rc.d (which services start at boot: /etc/init.d/NAME enable / disable, or any other way): the ones the command made, changed or removed
run.undo.unit_env_reset a reset to defaults left pending (omng unit_env reset --go: the boot loader settings gained its marker pp_reset): the revert runs omng unit_env reset --cancel, which refuses once the reset has begun; the run is then that program's: its revert runs the program's undo and restores nothing else the snapshot saw
run.undo.assist a fix of the Connection assistant (omci_assist apply ID: the assistant's record of applied fixes gained ID): the revert runs omci_assist undo ID; the run is then that program's: its revert runs the program's undo and restores nothing else the snapshot saw
run.undo a command that REMOVES such a record (omci_assist undo ID, omng unit_env reset --cancel, by any spelling) is the program's too and not revertible (revertible false, warning says so): a restore would put a fix back behind the assistant's record, or re-arm a reset to defaults no one acknowledged; the program's own command redoes it
trial.default 300 s (omci_agent.main.revert_after); longest 3600 s (main.max_revert_after); --revert-after / extend --by inside it
revert.deadline the trial's time ran out without confirm (--keep-if-held: verdict held/better keeps it)
revert.omcid omcid not running for 30 s while it ran at the apply, or 3 new omcid processes
revert.o5 the line was in O5 at the apply, left it, not back within 60 s
revert.o1 the line sits in O1 (no downstream sync: no light reaches the module, or its optics) for 30 s without a break, once it was synced (O2-O7) at the apply or since: reverted at once, whatever the trial changed (the OLT cannot put a module in O1, and a revert in O1 costs no attempt); O2-O4 never trigger it (that is the OLT's pace: some take minutes)
revert.reset_loop 3 or more OLT MIB resets within 600 s after the change settled, on a line that had no reset loop before it (fewer than 3 OLT MIB resets in omcid's recording in the 600 s before the apply). A line already looping is never reverted early for looping on: its verdict says better or same
revert.heartbeat --heartbeat S: no omng agent call for S s
revert.tv a TV delivery trial (uci:gpon.onu.mc_vlan): TV reached the router at the apply (doc:tv services[].traffic, the router port's multicast frames) and no TV frame reached it for 50 s across two counter reads after the change while the router still holds a channel (watching.channels); such a trial is held or better only once TV frames reached the router after the change, else pending (closed undecided: --keep-if-held never keeps it); its olt{before,after} sides carry tv{reached_router,to_router_packets,to_router_pps,read_s,channels,since_apply}
revert.retry a failed revert is retried 3 times (10, 30, 60 s), then left revert-failed for the next boot
verdict.settle the change settles 60 s after the first O5 that follows the apply and the re-registration it causes (an omcid restart, or omcid's in-process re-registration: an O5 seen before the line went down is not it): the OLT MIB resets before that are the re-registration's own and the loop the line may already have been in, never counted. held = in O5 at the apply and now, no reset since it settled; better = a reset loop before (its rate from omcid's recording: the resets it holds over the span it covers, when it does not reach back the whole window) stopped or slowed to at most half, judged once the old rate would have brought 2 resets (at least 60 s after settling), in O5 now — or not in O5 at the apply, in O5 for 120 s, no reset since it settled; same = the loop goes on; a trial closed before a verdict while settling is too-short. Written every 10 s (status: open.verdict)
attempts.verdict each attempt's outcome, judged from the line's record after it (the module's own leave, down to O0/O1, starts it; omci_assist --json attempts[] lists them)
attempts.window each outcome is decided over the whole 600 s after the attempt, by persistence and the final result — never by the first event: an OLT may reject a correct credential for a few discovery windows, then admit it (seen: a Nokia, 3)
attempts.state.accepted at any point in the window an O5 held 60 s with the OLT's OMCI in it, also after rejections
attempts.state.refused the window ended with no acceptance and at least one real rejection: a Deactivate_ONU-ID / Disable_Serial_Number for the module within 30 s after its upstream Password (events: ploam), the OLT's LOID verdict 2/3/4 (doc:olt_requests logical_id_check), or O7
attempts.state.unknown the window ended with neither (or no record to judge it): counted with the accepted ones
attempts.state.pending the window has not ended, no acceptance yet (rejections so far decide nothing)
attempts.accepted 4 accepted (or pending, unknown) in 24 h are free; the 5th needs --i-understand (rc 3 attempt-limit, limit accepted)
attempts.refused after 1 refused in 24 h a warning; after 2 the next needs --i-understand (rc 3 attempt-limit, limit refused): some operators block a line after 3 refused attempts
attempts.cooldown every re-registration of yours (try, revert, do, the timer's revert at the deadline) waits for the previous one's outcome: until it is accepted or 600 s have passed, rc 3 attempt-limit, limit cooldown, retry_in_s = seconds left (wait, or --i-understand after the owner agreed); taking back a change the OLT refused goes at once; the owner's own changes in LuCI are never held
revert.refused_credentials a trial that changes a credential (the serial, the PLOAM password, the LOID pair) reverts after 4 CONSECUTIVE real rejections with no acceptance between them (one more than the 3 windows a Nokia rejected a correct password for; a CTC OLT rejecting a wrong one every ~10 s reaches it in ~40 s), or at O7; never for not being admitted yet: its O5 grace is 600 s, not 60
ask.accepted the module has already re-registered with the operator several times today: each time cuts the connection for a moment, and a line that keeps doing it can look faulty to the operator
ask.refused the operator has already refused this module more than once today, and some operators block a line after three refused attempts until a technician unblocks it
ask.cooldown the operator has not finished with the last re-registration yet, and coming back before it has can make it hold the line for several more minutes
credentials (value never in history / agent.json; shown (hidden); a change counts as an attempt, but env:goi_config / env:sfp_a2_info's — no registration reads them at once): env:goi_config env:nPassword env:nSerial env:omci_loid env:omci_lpwd env:sfp_a2_info uci:gpon.onu.nSerial uci:gpon.onu.omci_loid uci:gpon.onu.omci_lpwd uci:gpon.onu.ploam_password
trial.one one experiment at a time: another try while one is open = rc 6 experiment-open (use --join EID); the module's own trial (the Connection assistant's, a profile import) takes no --join from the API: rc 6 refused
trial.full a flash too full for the experiment's record: try = rc 6 failed, its changes undone; confirm = rc 6 failed, the trial goes on and reverts at its deadline; extend = rc 6 failed, the deadline it had stands. Free room first (run -- df -h /overlay), then again
trial.order changes applied in order; a failure undoes this call's changes (reverse) and says which one
trial.changed_since a value someone changed after the trial wrote it is kept at the revert (outcome partly, kept[]), unless revert --force
trial.boot a reboot not announced (omng agent do reboot with --across-reboot) reverts the trial before omcid starts, once the journal is proven this module's (its flash unique ID or its calibration matches the fingerprint taken at the apply; neither readable: moved aside, not applied — try's warning says so); an announced one keeps it for that one boot (deadline restarts)
trial.signals a write verb is never ended half-done by a signal (TERM, HUP, INT, PIPE: it finishes its journal, its timer and the lock, then exits); only a power cut or SIGKILL stops one mid-way, and the boot step resolves that
trial.off switching the API off (omci_agent.main.enabled=0 + /etc/init.d/omci_agent reload) reverts the open trial made through the API (a trial the module made itself — the Connection assistant's, omng profile import — goes on until its own end)
trial.olt what the OLT did, before vs after: try's olt_before, then the close's olt{before,after,says} (confirm, revert, the timer's close: history --last 1); each side {from_ms,to_ms,window_s,mib_resets,mib_uploads,writes,answers,refused,top_refused[],ploam,provisioned,internet_services,delivered,services[]} = the OMCI recording counted (trace --summary) and the line (wait's reading); before = the trial's length ending at the apply (<= 1800 s), after = the apply to the close; after null when a reboot or the switch closed it, or agent access was off at the close
trial.independent the timer needs no network, ubus, omcid or agent: it reads the journal on flash, /proc and the driver
trial.bounded try --bounded [--revert-after 30-120] [--wait] CHANGE...: the changes are ONE experiment (set, unset, list items: e.g. the model and the typed identity values it replaces), applied together and announced once per package = ONE re-registration at the apply and ONE at the revert, never a reboot; it reverts at its deadline ALWAYS (default and at most 120 s): confirm, extend, --join, --keep-if-held, --across-reboot, --heartbeat, do and run are refused while it is open, the timer's other triggers are logged, not acted on, and the cool-down never holds its revert; revert (a person) and the switch going off still revert it at once
trial.bounded.evidence 25 s before the deadline the timer starts the collector (its own process and session): the OMCI round as omcid keeps it (omci_first / omci_latest / omci_refused.log and the ring omci.log, binary: omci_trace --file FILE), the Service Map + omcid.json, omng vlan_hw, omng qos_hw, omng us_grant --window 3000, the logger's snapshot (pon_watch --once, its plan minus the change and latch tiers and GTC_REJ_TC), the service-level check's counters, the system log from the trial's start line — in that order, cut from the bottom when time or the 192 KiB bound runs short (MANIFEST.txt says what and why, with each item's ms); never /proc/driver/onu/gtc, gtc_clear, gtcag, usstat / usestat, ictrlg_table
trial.bounded.archive /etc/omci-ng/agent/evidence/EID.tgz (0600, the directory 0700): the owner's private data, in no logger report and no issue; its verdict line beside it (EID.verdict), in the system log and in the close's reply verdict{} (collection complete | cut: the collector still ran at the revert and was killed, what it finished is kept | not-started | interrupted); delete both: rm /etc/omci-ng/agent/evidence/EID.*; try refuses (nothing changed) when the overlay has under 256 KiB free (archive 192 + 64 left free)
trial.bounded.boot a power cut or a reboot during a bounded trial: the boot step restores the saved values (the journal /etc/omci-ng/agent/open.json, written before the first change) before omcid starts, and marks the archive interrupted; a module whose journal cannot be proven its own (no flash unique ID, no calibration) refuses a bounded trial
verdict pending the trial runs, no result yet (the line has not reached O5 since the apply; a TV delivery trial: no TV frame has reached the router since the change, revert.tv)
verdict settling the change's re-registration is still settling: too soon to judge (resets in it are the re-registration's own, never counted)
verdict held O5 throughout, no OLT MIB reset after the line settled (a TV delivery trial: and TV frames reached the router since the change; better: TV reaches it now and did not at the apply)
verdict better the line settled and is better than before the change: a reset loop it had stopped or slowed to at most half its rate, or it reached O5 and held it, or a router-side change's requests are answered
verdict same the line was in a reset loop before the change and still is, at more than half the old rate: the change did not help (its deadline reverts it; never reverted early for it)
verdict worse a revert reason fired (reverted at once)
verdict no-signal the PLOAM state cannot be read
verdict undecided closed before a result
verdict too-short closed while the change's re-registration was still settling: too short to judge (never worse)
verdict no-effect closed; no program reads any option it changed (effect none)
outcome kept | reverted | partly (some values kept: changed-since) | revert-failed (the boot retries) | apply-failed | done (action/run)
by_close person | timer | boot | switch (who closed it)
door.how a door is an EFFECT on the module (the door lines above), held on EVERY route to it — a U-Boot variable, a value the boot loader checker finds one-way, an option whose owner writes it, a list item, a command: needs --accept-one-way=DOOR (rc 3 needs-ack, needs[] names it); the error says, in this order: ask the owner, the sentence to tell them (ask.DOOR), the flag — pass it only after the owner agreed, every time. A trial door (door.*.trial yes) is never refused once acknowledged; a door that is not a trial is refused by try and passed by run only (the agent API has no slot features: only when the user asks, and is near the module). Every other change is a trial whose old value is saved
attempts re-registrations (effect reregister, a credential change, do reregister/reboot/restart:omcid, and the undo of such a change) are judged by the OLT's verdict on each and counted together with the Connection assistant's fixes (the attempts.* lines; the list: omci_assist --json attempts[])
attempts.dark a re-registration the OLT cannot see is not counted: in O1 (no downstream sync, no light) the module sends nothing upstream. A trial applied in O1 counts its apply at the close if the line came back meanwhile; dry-run's costs say what a change will cost and whether it can get a verdict at all
privacy everything you read goes to the company that runs you, credentials included: read a credential only when needed. Before anything leaves the module (forum, chat) use the logger's report as it is made by default, or run -- pon_watch --scrub-omci /var/run/omci-ng/omci.log (the OMCI recording as text; --pcap: for Wireshark): neither holds the serial, LOID, passwords, MAC or IP addresses. omci_mib --share = the MIB without credentials and identity values. omng omci_trace --mask leaves out the credentials alone: not for sharing
never copy goi_config, a serial number or a MAC address from one module to another
never read clear-on-read registers / files without a reason (get refuses them and names why; run reads one, recorded)

[keys] every option of the module's registry: effect of a change, owner, format
L: target effect owner flags form side [also=TEXT]. target = the option as try takes it: omng agent try TARGET=VALUE (e.g. try uci:gpon.onu.uvlan=11). effect: reregister = omcid re-registers with the OLT in process when what it presents changes: the OLT sees it; counts as an attempt; live = its owner applies it at once; next_boot = read at boot only: try --across-reboot, then omng agent do reboot; uboot = read by the boot loader: next boot; action = the option is an action (a reboot setting); ui = LuCI's own state; no backend reader; none = no row in a covered package (gpon.*, sfp_eeprom.default.*): nothing reads it, the change changes nothing; unknown = outside the registry (network, firewall, ...): its effect is not known here. owner = the program that applies a change. flags: D declared to LuCI (its page says the effect), S secret (a credential: counts as an attempt; never in history or a report), L written by a LuCI page, P part of what the OLT sees (a field of the profile: help profile), O the owner's only (try refuses it: the agent's own access and the personal-data consent, set on the LuCI PON Logger page), - none. form = the values the option takes (every writer's validator refuses others; try's dry run asks it): u:LO-HI a number, e:A|B one of, text<=N / safe<=N / file<=N / ident<=N at most N characters, row:K<=N a list of at most N rows of grammar K (help profile), any other word = a grammar of its own (get key:KEY says it in words). side = where a change shows: olt (the OLT reads it or meets its effect), router (the router meets it: delivery, the EEPROM it reads, the host lane, the LCT), module (the module's own behaviour). What each option means: help keys.meaning; when to change it, what to read after, what a wrong value costs, and every bit of a bit option: help keys.guide. get key:NAME = these facts + the text LuCI shows for it, NAME = the target without uci:.
uci:gpon.onu.uni_type reregister omcid DLP e:pptp|veip olt
uci:gpon.onu.mib_file reregister omcid DLP file<=71 olt
uci:gpon.onu.omcc_version reregister omcid DLP omcc olt
uci:gpon.onu.omcc_learned reregister omcid P omcc olt
uci:gpon.onu.omcc_learned_for reregister omcid P word olt
uci:gpon.onu.omcc_learned_was live omcid - omcc module
uci:gpon.onu.pon_slot reregister omcid DLP num olt
uci:gpon.onu.veip_layout reregister omcid DLP e:stock|prx126 olt
uci:gpon.onu.ip_hosts reregister omcid DLP u:1-10 olt
uci:gpon.onu.olt_fw_download reregister omcid DL e:pretend|refuse olt
uci:gpon.onu.olt_fw_version live omcid DLP ident<=14 olt
uci:gpon.onu.power_saving live omcid DL e:never|olt olt
uci:gpon.onu.olt_image_sink live olt_image DL safe<=200 module
uci:gpon.onu.vendor_id reregister omcid DLP ident<=4 olt
uci:gpon.onu.equipment_id reregister omcid DLP ident<=20 olt
uci:gpon.onu.ont_version reregister omcid DLP ident<=14 olt
uci:gpon.onu.omcid_version reregister omcid DLP ident<=14 olt
uci:gpon.onu.omcid_version2 reregister omcid DLP ident<=14 olt
uci:gpon.onu.persona reregister omcid DLP persona olt
uci:gpon.onu.unit_cell reregister omcid LP ucell olt
uci:gpon.@profile.label live omcid - text<=64 module
uci:gpon.@profile.base reregister omcid - persona olt
uci:gpon.@profile.cell reregister omcid - pcell olt
uci:gpon.@profile.class reregister omcid - row:class<=32 olt
uci:gpon.@profile.attr reregister omcid - row:attr<=32 olt
uci:gpon.@profile.answer live omcid - row:answer<=32 olt
uci:gpon.@profile.policy reregister omcid - ppolicy olt
uci:gpon.@profile.fact reregister omcid - row:fact<=16 olt
uci:gpon.onu.omci_loid reregister omcid DSL safe<=24 olt
uci:gpon.onu.omci_lpwd reregister omcid DSL safe<=12 olt
uci:gpon.onu.omci_log_level live omcid DL u:0-4 module
uci:gpon.onu.omci_log_to_console live omcid DL e:0|1 module
uci:gpon.onu.failsafe_delay next_boot boot DL u:0-3600 module
uci:gpon.onu.omci_record live omcid DL e:0|1|no|yes|off|on|false|true|disabled|enabled module
uci:gpon.onu.mgmt_vlan live config_onu DL mgmt olt also=config_onu creates the network interface mgmt (device @host, a DHCP client, firewall zone wan); clearing the option removes it
uci:sfp_eeprom.default.allow_host_boot_env live sfp_i2c DL e:0|1 router
uci:sfp_eeprom.default.a0_vendor_name live sfp_i2c DL a0 router
uci:sfp_eeprom.default.a0_vendor_oui live sfp_i2c DL a0 router
uci:sfp_eeprom.default.a0_vendor_pn live sfp_i2c DL a0 router
uci:sfp_eeprom.default.a0_vendor_rev live sfp_i2c DL a0 router
uci:sfp_eeprom.default.a0_vendor_sn live sfp_i2c DL a0 router
uci:sfp_eeprom.default.a0_date_code live sfp_i2c DL a0 router
uci:sfp_eeprom.default.a0_br_nominal live sfp_i2c DL br router
uci:gpon.onu.host_link live config_onu DL e:auto|1g|2g5 router also=the EEPROM's nominal bit rate (A0h byte 12) while sfp_eeprom.default.a0_br_nominal is empty: once the lane changed, config_onu asks the EEPROM monitor to read the choice again (co_knobs.c co_knob_host_link, sfp_daemon.c br_live)
uci:sfp_eeprom.default.a0_enh_options live sfp_i2c DL a0byte router
uci:sfp_eeprom.default.write_protect live sfp_i2c DL e:0|1 router
uci:sfp_eeprom.default.a0_source live sfp_i2c DL e:auto|chip|emulated router
uci:network.lct.device reregister omcid D e:lct0|lct1|lct2|lct3|lct8 olt
uci:sfp_eeprom.default.chip_write live sfp_i2c L e:0|1 router
uci:gpon.onu.nSerial reregister config_onu DL serial olt
uci:gpon.onu.ploam_password reregister config_onu DSL ploam olt
uci:gpon.onu.ploam_password_fmt reregister config_onu DL e:text|hex olt
uci:network.lct.ifname live config_onu - text<=64 router
uci:gpon.onu.uvlan live omcid DL uvlan router
uci:gpon.onu.tvlan live omcid DL tvlan router
uci:gpon.onu.mc_vlan live omcid DL mcvlan router
uci:gpon.onu.vlandebug live config_onu L e:0|1 module
uci:gpon.onu.disable_rx_los_status live config_onu L e:1 router
uci:gpon.onu.ignore_rx_loss live config_onu L e:0|1 olt
uci:gpon.onu.o1_watchdog live config_onu L e:0|1 module
uci:gpon.onu.lan_watchdog live config_onu L e:0|1 module
uci:gpon.onu.lan_policer live config_onu L e:0|1 router
uci:gpon.onu.lan_policer_cir live config_onu L u:3-312500000 router
uci:gpon.onu.lan_policer_cbs live config_onu L u:1-1048575 router
uci:gpon.onu.sn_power_cycling live config_onu L e:0|1 olt
uci:gpon.onu.power_level live config_onu L e:olt|normal olt
uci:gpon.onu.start_offset live config_onu L e:off|auto|header|zero olt
uci:gpon.onu.start_offset_learn next_boot config_onu L e:0|1 olt
uci:gpon.onu.pon_load_sweep live config_onu L e:0|1 olt
uci:gpon.onu.us_pause live config_onu L e:auto|on|off router also=the router lane's flow word (co_knobs.c co_knob_host_link): the link to the router goes down and up once
uci:gpon.onu.line live config_onu L e:on|off olt
uci:gpon.onu.host_shaper live config_onu L e:0|1 olt
uci:gpon.onu.host_shaper_rate live config_onu L u:20-2500000 olt
uci:gpon.onu.host_shaper_burst live config_onu L u:1-16777215 olt
uci:sfp_pins.los.pin live config_onu - u:0-999999999 router
uci:sfp_pins.tx_disable.pin live config_onu - u:0-999999999 router
uci:gpon.ploam.ploam_timeout_1 next_boot boot - u:0-4294967295 olt
uci:gpon.ploam.ploam_timeout_2 next_boot boot - u:0-4294967295 olt
uci:gpon.ploam.rogue_msg_id_upstream_reset next_boot boot - u:0-255 olt
uci:gpon.ploam.rogue_msg_repeat_upstream_reset next_boot boot - u:1-3 olt
uci:gpon.ploam.rogue_msg_id_device_reset next_boot boot - u:0-255 olt
uci:gpon.ploam.rogue_msg_repeat_device_reset next_boot boot - u:1-3 olt
uci:gpon.ploam.rogue_msg_enable next_boot boot - e:0|1 olt
uci:gpon.gtc.dlos_enable next_boot boot - e:0|1 olt
uci:gpon.gtc.dlos_inversion next_boot boot - e:0|1 olt
uci:gpon.gtc.dlos_window_size next_boot boot - u:0-4294967295 olt
uci:gpon.gtc.dlos_trigger_threshold next_boot boot - u:0-4294967295 olt
uci:gpon.gtc.psm_mode next_boot boot - u:0-4294967295 olt
uci:gpon.gtc.laser_gap next_boot boot - u:0-4294967295 olt
uci:gpon.gtc.laser_offset next_boot boot - u:0-4294967295 olt
uci:gpon.gtc.laser_en_end_ext next_boot boot - u:0-4294967295 olt
uci:gpon.gtc.laser_en_start_ext next_boot boot - u:0-4294967295 olt
uci:gpon.ethernet.uni_port_enable0 next_boot boot - e:0|1 router
uci:gpon.ethernet.uni_port_enable1 next_boot boot - e:0|1 router
uci:gpon.ethernet.uni_port_enable2 next_boot boot - e:0|1 router
uci:gpon.ethernet.uni_port_enable3 next_boot boot - e:0|1 router
uci:gpon.gpe.num_pe next_boot boot - u:1-6 module
uci:nmea.message.format next_boot boot - e:0|1 module
uci:nmea.message.time_offset next_boot boot - word module
uci:synce.ethernet.synce_mode next_boot boot - word router
uci:synce.ethernet.sgmii_squelch_enable next_boot boot - word router
uci:synce_pins.nGPIO_ExtPLL_LD.pin next_boot boot - word module
uci:synce_pins.nGPIO_ExtPLL_CF.pin next_boot boot - word module
uci:gpon.default.olt_type next_boot boot - word olt
uci:sfp_eeprom.default.eeprom next_boot boot - word router
uci:network.lct.ipaddr live config_onu - ipv4 router also=config_onu copies it into the boot loader's environment (ipaddr)
uci:network.lct.netmask live config_onu - ipv4 router also=config_onu copies it into the boot loader's environment (netmask)
uci:network.lct.gateway live config_onu - ipv4 router also=config_onu copies it into the boot loader's environment (gatewayip)
uci:network.host_dev.macaddr live config_onu - mac olt also=config_onu copies it into the boot loader's environment (ethaddr)
uci:network.lct0_dev.macaddr live config_onu - mac router
uci:network.host.macaddr live config_onu - mac olt
uci:network.lct.macaddr live config_onu - mac router
uci:network.lct.vlan live config_onu - e:0|1 router
uci:network.lct.vlan_id live config_onu - u:1-4094 router
uci:network.lct.proto live netifd - word router
uci:gpon.onu.lldp_mndp live lldp_mndp L e:0|1 router
uci:gpon.onu.asc uboot config_onu L e:0|1 router
uci:gpon.onu.rebootdirect action config_onu L e:0|1 module
uci:gpon.onu.rebootwait action config_onu L u:1-86400 module
uci:gpon.goi.overwrite uboot config_onu L e:0|1 module
uci:gpon.goi.goivalue uboot config_onu L text<=65535 module
uci:gpon.onu.tryreboot live monitor L e:0|1 module
uci:gpon.onu.totalrebootwait live monitor L u:1-1000 module
uci:gpon.onu.totalreboottry live monitor L u:1-1000 module
uci:gpon.onu.lct_restart_try live monitor L e:0|1 module
uci:gpon.onu.total_lct_try live monitor L u:1-1000 module
uci:gpon.onu.total_lct_wait live monitor L u:1-1000 module
uci:gpon.onu.trackip1 live monitor L ipv4 module
uci:gpon.onu.trackip2 live monitor L ipv4 module
uci:gpon.onu.disable_sigstatus live monitor L e:0|1 module
uci:gpon.onu.los_restore live monitor L e:0|1 module
uci:gpon.onu.los_restore_window live monitor L u:10-86400 module
uci:gpon.onu.cop_reboot live monitor L e:0|1 module
uci:gpon.onu.fifo_overflow_action live monitor L e:restart|reboot|log module
uci:gpon.onu.enable_txstatus live monitor L e:0|1 module
uci:gpon.onu.rebootlog live monitor L e:0|1 module
uci:gpon.onu.olt_fw_guard live fwguard L e:0|1 module
uci:gpon.ui.expert ui luci L e:0|1 module
uci:pon_watch.main.enabled live pon_watch L e:0|1 module
uci:pon_watch.main.collect_personal live pon_watch LO e:0|1 module
uci:omci_agent.main.enabled live agent LO e:0|1 module
uci:omci_agent.main.revert_after live agent O u:1-4294967295 module
uci:omci_agent.main.max_revert_after live agent O u:1-4294967295 module
uci:omci_agent.main.idle_off live agent O u:0-4294967295 module
uci:omci_agent.main.monitor live agent LO e:0|1 module

[keys.meaning] what each option of the registry means (and its default)
L: target meaning [default=V: what the option empty or absent means, V as the module ships it | shipped=V: the value the module ships, while the option empty is another setting]. target = the option as try takes it
uci:gpon.onu.uni_type How the Ethernet port is presented to the OLT: pptp (a PPTP Ethernet UNI) or veip (a virtual Ethernet interface); empty = the presented ONT model's, else pptp
uci:gpon.onu.mib_file The OMCI MIB template omcid loads from /etc/mibs (a file name); empty or auto.ini = the presented ONT model's template, else the module's for the UNI type
uci:gpon.onu.omcc_version The OMCI channel version omcid reports to the OLT (ONU2-G attribute 2); empty = what the presented ONT model or the serial's maker sends (a Huawei serial: 133, 0x85), else 160 (0xA0)
uci:gpon.onu.omcc_learned The OMCC version the module learned on this line (its own repair); under the owner's own, over the model's
uci:gpon.onu.omcc_learned_for The model omcc_learned was learned under; another model in force: not applied
uci:gpon.onu.omcc_learned_was The OMCC version the OLT kept switching off before omcc_learned (shown only)
uci:gpon.onu.pon_slot The slot number of the Ethernet port in the MIB the OLT reads; empty = the template's (slot 1)
uci:gpon.onu.veip_layout With uni_type veip and no mib_file: stock (VEIP 0x0101) or prx126 (the 8311 / PRX126 shape, slot 14)
uci:gpon.onu.ip_hosts How many IP host instances (ME 134) the module offers the OLT; empty = 1
uci:gpon.onu.olt_fw_download What omcid does with a firmware image the OLT pushes: pretend (keep it in RAM, never install it, report it running) or refuse default=pretend
uci:gpon.onu.olt_fw_version The software version the module reports for the firmware the OLT last pushed (ME 7, 14 bytes); empty = the version read from the image
uci:gpon.onu.power_saving What the module does with the power-saving mode the OLT sets (ME 336 attribute 2): never (stays awake; the mode is stored and read back as written) or olt (the mode is used); empty = never default=never
uci:gpon.onu.olt_image_sink Where each firmware the OLT pushes is sent while it arrives: tcp://HOST:PORT, tftp://HOST[:PORT][/NAME] or ftp://[USER:PASS@]HOST[:PORT][/PATH]; empty = not sent
uci:gpon.onu.vendor_id The vendor id the OLT reads (ONU-G, 4 bytes); \0 = a zero byte, \xHH = any byte; empty = the module's own
uci:gpon.onu.equipment_id The equipment id the OLT reads (ONU2-G, 20 bytes), in the identity grammar (\0, \xHH)
uci:gpon.onu.ont_version The hardware version the OLT reads (ONU-G version, 14 bytes), in the identity grammar (\0, \xHH)
uci:gpon.onu.omcid_version The software version the OLT reads for image 0 (ME 7, 14 bytes), and for image 1 when omcid_version2 is empty; empty = the presented ONT model's, else omcid's own
uci:gpon.onu.omcid_version2 The software version the OLT reads for image 1 (ME 7, 14 bytes); empty = omcid_version, else the presented ONT model's
uci:gpon.onu.persona The stock ONT the module answers the OLT as: empty or auto = the device the vendor id and equipment id name (none named: the answers of the serial's maker), generic = no device (the serial maker's answers only), a device of the persona library (a shipped one, or an imported profile named x_…), or a custom profile of this unit (a section u_NAME: the model it is made on, with its values over that model's)
uci:gpon.onu.unit_cell The card identity of the operator's ONT, one value per item: CLASS.INSTANCE.ATTR=VALUE — a cardholder's (5) expected or actual equipment id (4, 5: 20 bytes) or a circuit pack's (6) serial number (3: 8 bytes), version (4: 14), vendor id (5: 4) or equipment id (9: 20), each coordinate at most once, VALUE in the identity grammar (\0, \xHH; a blank written \x20). Shown to the OLT on that card wherever the model in force presents it, over the model's value; a card it does not present: set aside
uci:gpon.@profile.label The custom profile's name as the pages show it (printable text, up to 64 characters); the OLT never reads it
uci:gpon.@profile.base The model the custom profile is made on: auto (the model the vendor id and equipment id name), generic (no model) or a device of the persona library; never another custom profile
uci:gpon.@profile.cell Values the OLT reads that replace the model's, one per item: COORD=VALUE, COORD a cell of the identity that is not set on the unit itself (257.3, 7.0.5), each at most once, VALUE in that cell's form (a blank written \x20)
uci:gpon.@profile.class Whether the model has a class, one per item: CLASS=absent or CLASS=present
uci:gpon.@profile.attr The access of one attribute as the model has it, one per item: CLASS.N=r, rw, absent or present
uci:gpon.@profile.answer Fixed answers, one per item: CLASS.ACTION[.INSTANCE][/MASK]=RESULT answers the OLT's matching request (/MASK: that attribute mask only) with RESULT before anything else, nothing carried out (0 = done)
uci:gpon.@profile.policy The answer policy and the settings that replace the model's, one per item: NAME=WORD, NAME a row of the answer policy (unknown_class, unsupported, card_identity, iop_mask, dying_gasp, …), each at most once, WORD one of its words or a number in its range
uci:gpon.@profile.fact Evidence switches, one per item: +LAYER.KIND applies what the model or the family holds of a fact kind or a cell, not yet confirmed; -LAYER.KIND sets it aside; LAYER model or family, each pair at most once
uci:gpon.onu.omci_loid The LOID (logical ONU id) for an OLT that authenticates by LOID: up to 24 letters, digits or . _ @ : + = % , / ^ -
uci:gpon.onu.omci_lpwd The LOID password: up to 12 letters, digits or . _ @ : + = % , / ^ -
uci:gpon.onu.omci_log_level omcid's log level: 0 everything, 1 details, 2 warnings and errors, 3 errors only (the default), 4 off default=3
uci:gpon.onu.omci_log_to_console 1 = omcid's log also goes to the serial console default=0
uci:gpon.onu.failsafe_delay Seconds the PON line stays down after a start while the LAN, SSH and the web interface work (a recovery window; at least 5) default=0
uci:gpon.onu.omci_record Keep the recent OMCI messages in memory (on by default); 0, no, off, false or disabled = off default=1
uci:gpon.onu.mgmt_vlan The management VLAN the module terminates itself (1-4094, an interface with a DHCP client); empty = none
uci:sfp_eeprom.default.allow_host_boot_env 1 = the router may change the module's boot settings through the EEPROM default=0
uci:sfp_eeprom.default.a0_vendor_name The SFP vendor name the router reads (EEPROM A0h, up to 16 printable characters, not starting with a space); empty = keep the module's
uci:sfp_eeprom.default.a0_vendor_oui The vendor's IEEE company id the router reads (three hex bytes, e.g. 00:E0:4C); empty = keep the module's
uci:sfp_eeprom.default.a0_vendor_pn The part number the router reads (up to 16 printable characters); empty = keep the module's
uci:sfp_eeprom.default.a0_vendor_rev The part revision the router reads (up to 4 printable characters); empty = keep the module's
uci:sfp_eeprom.default.a0_vendor_sn The module serial number the router reads (up to 16 printable characters); empty = keep the module's
uci:sfp_eeprom.default.a0_date_code The manufacturing date code the router reads: YYMMDD and an optional 1-2 character lot code; empty = keep the module's
uci:sfp_eeprom.default.a0_br_nominal The bit rate the module tells the router (A0h byte 12, units of 100 Mbit/s): 1-255, factory (the stored value) or empty (follow the host lane: the stored value when gpon.onu.host_link is 1g, else 2.5 Gbit/s); where the board's own EEPROM chip answers A0h, a number or factory is written into that chip while sfp_eeprom.default.chip_write is 1, and empty leaves it
uci:gpon.onu.host_link The lane of the module's link to the router (LAN port 0): auto (or empty, the default) = the module tries 2.5 Gbit/s and 1 Gbit/s until the link holds; 1g = 1 Gbit/s only (1000BASE-X, or SGMII when the router sends SGMII pages); 2g5 = 2.5 Gbit/s only (2500BASE-X); applied at once (the lane taken down and brought up again), and the EEPROM's nominal bit rate follows it while sfp_eeprom.default.a0_br_nominal is empty (1g: the stored value, else 2.5 Gbit/s) default=auto
uci:sfp_eeprom.default.a0_enh_options The enhanced options byte the module tells the router (A0h byte 93: bit 6 soft TX disable, bit 5 soft TX fault, bit 4 soft loss of signal): 0-255 or 0x00-0xff, factory or empty (the module's stored value); emulated EEPROM only
uci:sfp_eeprom.default.write_protect 1 = the router cannot change what the module tells it (EEPROM write protection) default=0
uci:sfp_eeprom.default.a0_source Who answers the router at EEPROM page A0h (the module's identity): auto (or empty) = what answers on the router's I2C bus at start decides, chip = the module's own EEPROM chip (the emulated A0h off; ignored when nothing else answers there), emulated = the emulated A0h (ignored beside a chip holding valid module data); applied at once default=auto
uci:network.lct.device The LAN port of the local management interface (LCT); omcid puts the LCT ME on it
uci:sfp_eeprom.default.chip_write 1 = the a0_* vendor fields are written into the board's own EEPROM chip where it answers the router at A0h; 0 or empty = never default=0
uci:gpon.onu.nSerial The GPON serial number the module registers with: 4 letters and 8 hex digits (HWTC1234ABCD) or 16 hex digits
uci:gpon.onu.ploam_password The PLOAM password the module registers with (10 bytes): as text (up to 10 printable characters) or as hex (20 hex digits), per ploam_password_fmt
uci:gpon.onu.ploam_password_fmt How ploam_password is written: text (or empty) or hex
uci:network.lct.ifname The older name of network.lct.device (a configuration from another firmware): read only when device is absent, its first word
uci:gpon.onu.uvlan The VLAN the router's untagged frames are sent on to the operator (0-4094), or u (they pass untagged): the service on that VLAN reaches the router untagged, the owner's choice; empty = as the OLT set up the router's port (the module never picks one)
uci:gpon.onu.tvlan VLAN translation pairs router:operator, comma separated, e.g. 2:41,3:43,4:u,5:44@5,x:46 (VLAN 0-4094, operator side also u, @0-8 a priority; at most 16 pairs); a pair R:V is the owner's choice for the service on operator VLAN V: the router gets it on VLAN R (V:V = tagged as the operator sends it); S.V:V = the router gets it double-tagged, inside outer VLAN S (1-4094); R:V.R = the router sends and gets VLAN R (1-4094) alone and the module carries it inside operator VLAN V, adding V towards the operator and removing it towards the router; u:V.R = the router sends and gets untagged frames and the module carries them as VLAN R (1-4094) inside operator VLAN V, adding both towards the operator and removing both towards the router (one per router port, not with uvlan); x:V = the service on operator VLAN V is not delivered
uci:gpon.onu.mc_vlan How the router gets the TV (multicast): u = untagged, 0-4094 = on that VLAN (its channel requests go back to the OLT as it expects them), x = not delivered (the router's channel requests are not passed on); empty = as the OLT set it up
uci:gpon.onu.vlandebug 1 = config_onu and the monitor log the commands they run default=0
uci:gpon.onu.disable_rx_los_status 1 = the LAN link stays up whatever the fibre does (the shipped default); remove the option to report loss of signal to the router (never 0) shipped=1
uci:gpon.onu.ignore_rx_loss 1 = the driver ignores short PLOAM receive losses default=0
uci:gpon.onu.o1_watchdog 1 = reboot when light is present but the ONU stays in O1 for about 2 minutes default=0
uci:gpon.onu.lan_watchdog 1 = reboot when the driver finds the LAN upstream path stuck; 0 = only log it default=0
uci:gpon.onu.lan_policer 1 = police what the LAN sends to the module itself at lan_policer_cir / lan_policer_cbs default=0
uci:gpon.onu.lan_policer_cir The LAN policer's committed rate in the meter's units; empty = 8000000
uci:gpon.onu.lan_policer_cbs The LAN policer's burst size in the meter's units; empty = 240000
uci:gpon.onu.sn_power_cycling 1 = until the OLT assigns an ONU-ID, step the launch power full, -3 dB, -6 dB (discovery power stepping) default=0
uci:gpon.onu.power_level olt or empty (the default): the OLT's power-level requests (Upstream_Overhead power bits, Change_Power_Level) set the launch power, as in the original firmware; normal: not applied, the laser stays at full power (and no discovery power stepping) default=olt
uci:gpon.onu.start_offset the upstream start offset (the OLT's BW-map scheme): auto = also changed in service when the OLT's grants are refused for 3 s; off = only when the OLT deactivates the module (the original firmware); header / zero = forced; empty = auto default=auto
uci:gpon.onu.start_offset_learn 1 (the default) = start each boot with the upstream timing that worked last with this OLT (else its maker's usual one), then automatic; 0 = always start automatic from the original firmware's own starting point. Only while gpon.onu.start_offset is not set default=1
uci:gpon.onu.pon_load_sweep 1 = measure how busy the whole fibre's downstream is, all homes on it together; empty or 0 = off default=0
uci:gpon.onu.us_pause auto or empty (the default): the chip sends the router PAUSE frames while more than 6,144 of its 18,432 packet-memory segments are in use, only while the link to the router runs at 2.5 Gbit/s; on: at any speed; off: never. auto and on also ask for PAUSE in the link page (flow word 2: both pause bits offered, PAUSE sent when the router's page has the PAUSE bit, never obeyed; off: 4) and send it unasked on a link with no page default=auto
uci:gpon.onu.line on or empty (the default): the module is on the PON line; off: the line is taken down as if the fibre were unplugged (PLOAM O0, no upstream, no service) and stays down, across restarts, until it is on again default=on
uci:gpon.onu.host_shaper 1 = limit what the OLT sends the module's own IP host (its management VLAN, DHCP, TR-069) to host_shaper_rate / host_shaper_burst; empty or 0 = no limit default=0
uci:gpon.onu.host_shaper_rate The host path limit's rate in kbit/s; empty = 512
uci:gpon.onu.host_shaper_burst The host path limit's burst size in bytes; empty = 2048
uci:sfp_pins.los.pin The SoC GPIO that carries RX_LOS to the router (bank x 32 + offset); 255 = none
uci:sfp_pins.tx_disable.pin The SoC GPIO the router's TX_DISABLE arrives on (bank x 32 + offset); 255 = none
uci:gpon.ploam.ploam_timeout_1 The PLOAM ranging timer TO1 in milliseconds (gtc_cfg_set ploam_timeout_1) default=11000
uci:gpon.ploam.ploam_timeout_2 The PLOAM POPUP timer TO2 in milliseconds (gtc_cfg_set ploam_timeout_2) default=100
uci:gpon.ploam.rogue_msg_id_upstream_reset The PLOAM message id that resets the upstream of a rogue ONU (an 8-bit register field) default=255
uci:gpon.ploam.rogue_msg_repeat_upstream_reset How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included) default=3
uci:gpon.ploam.rogue_msg_id_device_reset The PLOAM message id that resets a rogue ONU (an 8-bit register field) default=255
uci:gpon.ploam.rogue_msg_repeat_device_reset How often that message must repeat: 1, 2 or 3 (gtc_cfg_set refuses any other value, and then sets nothing, the PLOAM password included) default=3
uci:gpon.ploam.rogue_msg_enable 1 = the rogue-ONU reset messages are acted on default=0
uci:gpon.gtc.dlos_enable 1 = the downstream loss-of-signal detector is on (gtc_init dlos_enable) default=0
uci:gpon.gtc.dlos_inversion 1 = the downstream loss-of-signal input is inverted (gtc_init dlos_inversion) default=0
uci:gpon.gtc.dlos_window_size The downstream loss-of-signal window (gtc_init dlos_window_size) default=0
uci:gpon.gtc.dlos_trigger_threshold The downstream loss-of-signal trigger threshold (gtc_init dlos_trigger_threshold) default=0
uci:gpon.gtc.psm_mode The power saving mode handed to psm_cfg_set (0 = off) default=0
uci:gpon.gtc.laser_gap The laser gap (gtc_init laser_gap) default=0
uci:gpon.gtc.laser_offset The laser offset (gtc_init laser_offset) default=0
uci:gpon.gtc.laser_en_end_ext The laser enable end extension (gtc_init laser_en_end_ext) default=0
uci:gpon.gtc.laser_en_start_ext The laser enable start extension (gtc_init laser_en_start_ext) default=0
uci:gpon.ethernet.uni_port_enable0 1 = LAN port 0 is enabled at boot (gpe_init) default=1
uci:gpon.ethernet.uni_port_enable1 1 = LAN port 1 is enabled at boot (gpe_init) default=1
uci:gpon.ethernet.uni_port_enable2 1 = LAN port 2 is enabled at boot (gpe_init) default=1
uci:gpon.ethernet.uni_port_enable3 1 = LAN port 3 is enabled at boot (gpe_init) default=1
uci:gpon.gpe.num_pe How many of the GPE's packet engines run (gpe_init num_pe, 1-6; 6 shipped) default=6
uci:nmea.message.format The NMEA time message (gpe_tod_nmea_cfg_set format): 0 GPZDA, 1 GPZDG default=1
uci:nmea.message.time_offset The NMEA time offset (gpe_tod_nmea_cfg_set time_offset) default=19
uci:synce.ethernet.synce_mode The SyncE mode (lan_synce_cfg_set synce_mode; 255 = the default)
uci:synce.ethernet.sgmii_squelch_enable The SyncE SGMII squelch switch (lan_synce_cfg_set sgmii_squelch_enable)
uci:synce_pins.nGPIO_ExtPLL_LD.pin The SoC GPIO of the external PLL's lock-detect line (lan_synce_pin_cfg_set); -1 = none
uci:synce_pins.nGPIO_ExtPLL_CF.pin The SoC GPIO of the external PLL's control line (lan_synce_pin_cfg_set); -1 = none
uci:gpon.default.olt_type The OLT type the boot uses when the U-Boot environment names none
uci:sfp_eeprom.default.eeprom The EEPROM emulation's start mode at boot (1 = the shipped default)
uci:network.lct.ipaddr The LCT (local management) address, an IPv4 address, optionally with /prefix
uci:network.lct.netmask The LCT's netmask (IPv4)
uci:network.lct.gateway The LCT's gateway (IPv4)
uci:network.host_dev.macaddr The MAC address of the host interface, the module's IP host toward the OLT (six hex pairs), set on its port host
uci:network.lct0_dev.macaddr The LCT's MAC address (six hex pairs), set on its port lct0; the LAN port's MAC filter follows it
uci:network.host.macaddr The host interface's MAC where no device section names host (read only then; else network.host_dev.macaddr)
uci:network.lct.macaddr The LCT's MAC where no device section names lct0 (read only then; else network.lct0_dev.macaddr)
uci:network.lct.vlan 1 = the LCT is reached on VLAN vlan_id default=0
uci:network.lct.vlan_id The LCT's VLAN id (1-4094), used when vlan is 1
uci:network.lct.proto netifd's protocol of the LCT (static by default)
uci:gpon.onu.lldp_mndp 1 = announce the module to the router every 30 s with LLDP and MikroTik's MNDP (hostname, model, firmware version, the LCT address and MAC); 0 or empty = nothing is sent default=0
uci:gpon.onu.asc 1 = the serial console (ASC0) is on at the next boot (U-Boot) default=0
uci:gpon.onu.rebootdirect 1 = Save & Apply reboots the module once, after rebootwait seconds default=0
uci:gpon.onu.rebootwait Seconds before the one-time reboot of rebootdirect
uci:gpon.goi.overwrite 1 = the next boot writes goivalue over the module's optic calibration (U-Boot goi_config) default=0
uci:gpon.goi.goivalue The optic calibration text written when overwrite is 1
uci:gpon.onu.tryreboot 1 = reboot when the ONU stays out of O5 after the fibre is connected default=0
uci:gpon.onu.totalrebootwait Checks before such a reboot
uci:gpon.onu.totalreboottry Reboot attempts before the monitor gives up
uci:gpon.onu.lct_restart_try 1 = restart the LCT port when both track IPs stop answering default=0
uci:gpon.onu.total_lct_try LCT restart attempts
uci:gpon.onu.total_lct_wait Checks before an LCT restart
uci:gpon.onu.trackip1 An always-reachable LAN address the monitor pings (the router)
uci:gpon.onu.trackip2 A second always-reachable LAN address
uci:gpon.onu.disable_sigstatus 1 = the loss-of-signal check and the reset it can trigger are off default=0
uci:gpon.onu.los_restore 1 = restore the default settings and reboot after 5 fibre losses within los_restore_window default=0
uci:gpon.onu.los_restore_window Seconds of the loss-of-signal window (default 600) default=600
uci:gpon.onu.cop_reboot 1 = reboot when the packet engine's COP check reports an error default=0
uci:gpon.onu.fifo_overflow_action What the monitor does when omcid stops reading the ONU driver's event queue: restart omcid (the default), reboot, or only log it default=restart
uci:gpon.onu.enable_txstatus 1 = the monitor switches the laser back on when it finds it off default=0
uci:gpon.onu.rebootlog 1 = keep a debug log in /root across automatic reboots default=0
uci:gpon.onu.olt_fw_guard 1 (the default) = omcid's firmware guard is on: no flash write or env write from an OLT download; 0 = off default=1
uci:gpon.ui.expert 1 = LuCI shows the Expert pages and fields default=0
uci:pon_watch.main.enabled 1 = the logger runs default=1
uci:pon_watch.main.collect_personal 1 = the logger's reports keep personal data (never the cloning credentials) default=0
uci:omci_agent.main.enabled 1 = the agent API is on default=0
uci:omci_agent.main.revert_after Seconds after which an agent's change is reverted unless confirmed (the default trial time)
uci:omci_agent.main.max_revert_after The longest trial time an agent may ask for, in seconds
uci:omci_agent.main.idle_off Seconds with no agent call after which the agent API switches itself off; 0 = never
uci:omci_agent.main.monitor 1 = the read-only monitoring key is on: an HTTP login that can read the telemetry snapshot and nothing else default=0

[keys.guide] when to change an option, what to read after, what a wrong value costs; every bit of a bit option
L: target | when | verify | risk. when = the symptom that makes a change the right move, and the field or command that shows it; verify = what to read after the change; risk = what a wrong value costs, beyond the effect class of help keys; - = not written. A bit option has one line per bit too: target bit=0xNN WORD | does | when | verify | risk; does = what the bit does, read from omcid's source (effect=unknown at its start: what it changes in the traffic is not decoded). One option alone: get key:NAME (these texts and the one LuCI shows)
uci:gpon.onu.uni_type | the OLT refuses or retries the Ethernet port's entities (PPTP UNI ME 11 / VEIP ME 329) in doc:olt_asked; assistant me.uni_type | doc:olt_asked: no refusal of ME 11 / ME 329; doc:service_map services delivered | re-registration (an attempt); it changes only what the OLT sees: the services reach the router on either type. Under a model with its own MIB layout, the other type replaces that layout with the module's own (get profile: the cells[] row shape.template, in_force.from); ignored with an explicit mib_file
uci:gpon.onu.mib_file | the OLT expects another port numbering or scheduler set than the automatic template gives (unknown-instance refusals in doc:olt_asked) | state omcid.mib.template names the file; doc:olt_asked refusals fall | re-registration (an attempt); a template whose ports or schedulers differ from what the OLT expects keeps services from being set up
uci:gpon.onu.omcc_version | the OLT stops OMCI right after reading ONU2-G, or the operator's device is known to report another version (a Huawei serial: 133) | get profile: the cells[] row omcc (in_force); state omcid.omcc_version | re-registration (an attempt); a version the OLT does not handle can stop OMCI provisioning
uci:gpon.onu.omcc_learned | the module's own (omci_assist auto) | doc:omcid omcc_version.learned | re-registration (an attempt)
uci:gpon.onu.omcc_learned_for | the module's own | doc:omcid omcc_version.learned.for | none of its own
uci:gpon.onu.omcc_learned_was | the module's own | doc:omcid omcc_version.learned.was | none: shown, never applied
uci:gpon.onu.pon_slot | the assistant reports me.unknown_instance with a slot: the OLT addresses the Ethernet port at another slot (10 is common) | doc:olt_asked: no unknown-instance answers for the port's entities | re-registration (an attempt)
uci:gpon.onu.veip_layout | uni_type veip, no mib_file, and the OLT addresses the VEIP at slot 14 as on a WAS-110 / 8311 module (assistant me.unknown_instance) | get profile: the cells[] row shape.veip_layout (in_force); get doc:owner: its changes[] row (state unused) says why it does not apply; doc:olt_asked: no unknown-instance answers | re-registration (an attempt); ignored with an explicit mib_file, uni_type pptp or a model's own MIB layout; the services reach the router either way
uci:gpon.onu.ip_hosts | the OLT provisions several IP hosts (ZTE) and refuses or retries ME 134 instances (assistant me.ip_hosts) | get me:134; doc:olt_asked: no refusal of ME 134 | re-registration (an attempt); the added instances change the MIB the OLT uploads
uci:gpon.onu.olt_fw_download | the OLT keeps pushing a firmware image (doc:olt_requests sw_download) | doc:olt_requests sw_download.mode | refuse: some operators then send it again and again; pretend (the default) reports it running so the OLT stops. Neither installs it
uci:gpon.onu.olt_fw_version | the OLT pushed a firmware whose version the module could not read (doc:olt_requests sw_download.version_source null, version_why says why) | doc:olt_requests sw_download.version_source owner; get me:7 | a version the OLT does not expect makes it push the firmware again
uci:gpon.onu.power_saving | the owner wants the module to doze or sleep as the OLT sets it; omcid's log says "The OLT set power saving (mode N)" at each Set of ME 336 | get me:336 (attribute 2: the OLT's mode, as written, unchanged by the switch); omcid's log says "Power saving switched to" at the Save & Apply, and each later Set of ME 336 names the value in force | olt: the module dozes or sleeps when the OLT sets a mode (1 doze, 2 cyclic sleep, 4 watchful sleep) — not yet tried on a line; a module that does not wake when the OLT expects it can lose the line. never changes nothing the OLT reads
uci:gpon.onu.olt_image_sink | the owner wants a copy of every firmware the operator pushes, including ones larger than the module's memory | doc:olt_requests sw_download.sink (state waiting, then sending / done; error says why) | none on the line: the push is answered as before whatever happens to the copy; the target and any password are stored on the module
uci:gpon.onu.vendor_id | OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the assistant reports id.olt_checks_identity | get profile: the cells[] row vendor_id (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads | re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected; it also takes part in choosing the device the module answers as
uci:gpon.onu.equipment_id | OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the assistant reports id.olt_checks_identity | get profile: the cells[] row equipment_id (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads | re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected; it also takes part in choosing the device the module answers as
uci:gpon.onu.ont_version | OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the assistant reports id.olt_checks_identity | get profile: the cells[] row ont_version (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads | re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected
uci:gpon.onu.omcid_version | OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the assistant reports id.olt_checks_identity | get profile: the cells[] row sw_version_0 (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads | re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected
uci:gpon.onu.omcid_version2 | OMCI stops right after the OLT reads the identity (trace --last 50: ONU-G 256, ONU2-G 257, software image 7), or the assistant reports id.olt_checks_identity | get profile: the cells[] row sw_version_1 (in_force) carries the value; doc:olt_asked shows the OLT going on past the identity reads | re-registration (an attempt); a value the OLT does not accept stops provisioning until it is corrected
uci:gpon.onu.persona | the OLT refuses the module with the automatic choice (doc:olt_asked refusals, omci.reset_loop), or get profile: base.identity_match is false | get profile: base (name, by) and base.identity_match; doc:olt_asked refusals fall after the re-registration | re-registration (an attempt); a device whose vendor id and equipment id are not the configured ones may make the OLT refuse the module
uci:gpon.onu.unit_cell | the OLT reads the cards (ME 5 / ME 6: a Get or the MIB upload) and then refuses the module, and the operator's ONT's card values are known | omcid's log: "The unit's own card values: K of N shown" after the re-registration; doc:olt_asked shows the OLT going on past the card reads | re-registration (an attempt); the values are this unit's own and never leave it in an exported profile
uci:gpon.onu.omci_loid | the OLT refuses the LOID: doc:olt_requests logical_id_check (assistant id.loid) | doc:olt_requests logical_id_check reports success and services are set up (doc:service_map) | counts as an attempt; a wrong LOID keeps the services from being set up
uci:gpon.onu.omci_lpwd | the OLT refuses the LOID and its password: doc:olt_requests logical_id_check (assistant id.loid) | doc:olt_requests logical_id_check reports success | counts as an attempt; a wrong password keeps the services from being set up
uci:gpon.onu.omci_log_level | omcid's own messages are needed to explain a fault (3, the default, logs errors only); the owner sets it on the LuCI PON Logger page, card OMCI log (Expert mode) | doc:omcid log.level; get file:/tmp/log/omcid_debug | 0-1 fill the log in RAM fast: set 3 again after the trouble-shooting
uci:gpon.onu.omci_log_to_console | only with a serial console attached, to read omcid's log there; the owner sets it on the LuCI PON Logger page, card OMCI log (shown while the serial console is on) | doc:omcid log.target | 1 sends the log to the console and none to the file: set 0 or remove the option to undo
uci:gpon.onu.failsafe_delay | a setting may make the OLT reject or disconnect the module, and a window to undo it at boot is wanted | get uci:gpon.onu.failsafe_delay; it applies from the next boot | the module stays off the operator's network for that long after every boot
uci:gpon.onu.omci_record | an OMCI exchange must be read (trace rc 7 = the recording is off); the owner sets it on the LuCI PON Logger page, card OMCI log (Expert mode) | omng agent trace --last 10 answers | 128 KiB of RAM while on
uci:gpon.onu.mgmt_vlan | the operator grants internet only once the module has an address on its management VLAN (assistant mgmt.*; inspect -- mgmt_probe --json) | inspect -- mgmt_probe --json reads working; doc:service_map the management service | it creates a host-side interface (also=): a wrong VLAN can take traffic away from the router; use --heartbeat
uci:sfp_eeprom.default.allow_host_boot_env | doc:sfp_i2c env.refused grows: the router sent a time-of-day or serial-console command whose boot loader change was refused, and the owner wants it applied | doc:sfp_i2c policy.allow_host_boot_env; env.refused stops growing | on: the router can change the boot loader's asc0 / preboot; a console on the SFP pins makes some routers drop the port (gpon.onu.asc)
uci:sfp_eeprom.default.a0_vendor_name | the router accepts or sets up SFP modules by vendor name (doc:sfp_i2c identity.vendor) and treats this one wrongly | doc:sfp_i2c identity.vendor; host_reads.a0 shows the router read A0h again | the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) to undo
uci:sfp_eeprom.default.a0_vendor_oui | the router accepts or sets up SFP modules by vendor OUI (doc:sfp_i2c identity.vendor_oui) and treats this one wrongly | doc:sfp_i2c identity.vendor_oui; host_reads.a0 shows the router read A0h again | the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) to undo
uci:sfp_eeprom.default.a0_vendor_pn | the router accepts or sets up SFP modules by part number (doc:sfp_i2c identity.part_number) and treats this one wrongly | doc:sfp_i2c identity.part_number; host_reads.a0 shows the router read A0h again | the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) to undo
uci:sfp_eeprom.default.a0_vendor_rev | the router accepts or sets up SFP modules by part revision (doc:sfp_i2c identity.revision) and treats this one wrongly | doc:sfp_i2c identity.revision; host_reads.a0 shows the router read A0h again | the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) to undo
uci:sfp_eeprom.default.a0_vendor_sn | the router keys a setting to the module's SFP serial (doc:sfp_i2c identity.vendor_sn), e.g. a replaced module | doc:sfp_i2c identity.vendor_sn; host_reads.a0 shows the router read A0h again | the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) to undo
uci:sfp_eeprom.default.a0_date_code | the owner's preference; no symptom (doc:sfp_i2c identity.date_code) | doc:sfp_i2c identity.date_code; host_reads.a0 shows the router read A0h again | the router reads it only at its next read of the module (re-plug, or restart its SFP port); on a board whose own EEPROM chip answers A0h it reaches the router only written into that chip (sfp_eeprom.default.chip_write 1: a lasting change); emptying the option keeps the value: set identity_original's (on the chip: /etc/omci-ng/chip_a0.original's) to undo
uci:sfp_eeprom.default.a0_br_nominal | the router links at 1 Gbit/s on a 2.5 Gbit/s port because it trusts the EEPROM's nominal rate (on a board whose own chip answers A0h: doc:sfp_i2c chip_write.supported true) | doc:sfp_i2c host_reads.a0 shows the router read A0h again; the router's own link speed; on a chip board doc:sfp_i2c chip_write.state ok | the router reads it only at its next read of the module (re-plug, restart its SFP port, or the module's next power-on); if it then does not link, restore the factory value; on a board's own chip a number is a lasting write of that chip (and on the Zyxel of the U-Boot environment's copy of it), undone by factory
uci:gpon.onu.host_link | the router's link to the module does not come up or settles at the wrong speed (get file:/proc/driver/onu/host_lane: in_sync, speed) | get file:/proc/driver/onu/host_lane: speed as chosen, in_sync yes; the router's link speed; then confirm over the new link | a speed the router does not run cuts the module off: the trial reverts at its deadline unless confirmed over the new link (no verdict keeps it)
uci:sfp_eeprom.default.a0_enh_options | a router without the TX fault / loss of signal pins takes the module's link down at random (its log: module transmit fault indicated) while doc:sfp_i2c a2_110.tx_fault reads false | doc:sfp_i2c enh_options; host_reads.a0 shows the router read A0h again; the router stops polling A2h 110 | the router reads it only at its next read of the module (re-plug, or restart its SFP port); a router without the pins no longer sees a real TX fault or loss of signal whose bit is cleared
uci:sfp_eeprom.default.write_protect | a router writes into the EEPROM and changes the identity or settings it reads back | doc:sfp_i2c | the router reads the new value only at its next read of the module (re-plug, or restart its SFP port)
uci:sfp_eeprom.default.a0_source | the board has an EEPROM chip of its own and the router should (or should not) read the identity from it | doc:sfp_i2c | the router reads the identity only at its next read of the module (re-plug, or restart its SFP port)
uci:network.lct.device | the LCT should be on another LAN port, or no LCT device is set (doc:omcid lct.device null) | doc:omcid lct.device, lct.port; status reach.interfaces[] | re-registration (an attempt: omcid moves the LCT ME); a device netifd does not have cuts LuCI, SSH and this API on the LAN: use --heartbeat
uci:sfp_eeprom.default.chip_write | the router should read other vendor fields from the board's own chip (doc:sfp_i2c chip_write.supported) | doc:sfp_i2c chip_write.state, .reason | a lasting change of the chip; its first content stays in /etc/omci-ng/chip_a0.original. Where the boot loader copies the chip from the U-Boot environment at every power-on (the Zyxel: eeproma0_1 / eeproma0_2), that copy is written first and its first content kept in /etc/omci-ng/chip_a0.env_original. The environment there has a single copy: a power cut inside that write (under a second) loses it, the boot loader falls back to its built-in settings, which do not know this firmware's layout, and the module stops at the boot loader's prompt (the serial console and the recovery lines are the way back) — do not cut the power while it saves. A trial's revert writes the chip again only with each restored a0_* value set and this switch still 1: an emptied field, or the switch back to 0, leaves the chip as written; run -- sfp_i2c --chip-test checks the write path (one unused byte, put back)
uci:gpon.onu.nSerial | stuck in O3 with no ONU-ID (events --kinds ploam,ploam_msg: O3, no Assign_ONU-ID; assistant reg.no_id / id.serial): the OLT does not know this serial | events --kinds ploam reaches O5 | counts as an attempt; two ONUs with the same serial on one OLT collide, and an OLT may disable the serial (O7)
uci:gpon.onu.ploam_password | Request_Password followed by Deactivate_ONU-ID or Disable_Serial_Number (events --kinds ploam_msg; assistant id.password) | events --kinds ploam_msg: no Deactivate after Request_Password; the line reaches O5 | counts as an attempt; a wrong password keeps the line out of O5. With no password from the operator an empty value sends ten 0x00 bytes; some OLTs expect ten '0' characters or ten spaces instead
uci:gpon.onu.ploam_password_fmt | the password the operator gave is in the other notation (text, or the 10 bytes as 20 hex digits) | as for gpon.onu.ploam_password: the line reaches O5 | changing the format alone changes the bytes sent: convert the password in the same change
uci:network.lct.ifname | none on this image: read only while network.lct.device is absent (a configuration from another firmware) | doc:omcid lct.device | as network.lct.device while device is absent: a wrong port cuts LuCI and SSH on the LAN
uci:gpon.onu.uvlan | services are set up but the router's untagged frames go nowhere or to the wrong service (doc:service_map untagged, services[].delivery) | doc:service_map services[].delivery; state services.list delivered | a wrong value can cut the router's internet and this API's host link: use --heartbeat
uci:gpon.onu.tvlan | the router uses its own VLANs for services the OLT carries on others, or a service the router does not use should not reach it (doc:service_map services[].delivery, router.vid) | doc:service_map services[].delivery; state services.list delivered | a wrong pair can cut the router's internet and this API's host link: use --heartbeat
uci:gpon.onu.mc_vlan | TV is set up (doc:tv services[]) but channels do not play and the router expects TV on another VLAN or untagged, or the router should not get the TV at all | doc:tv watching.channels and their traffic after the change: the trial's verdict does not watch the TV | the router's TV stops if it expects the delivery it had
uci:gpon.onu.vlandebug | the commands a Save & Apply or the monitor runs, and their failures, must be read (inspect -- logread) | inspect -- logread -e config_onu | more lines in the RAM system log only
uci:gpon.onu.disable_rx_los_status | the router should drop its port while the fibre is down (a failover set-up); registration never needs it | doc:sfp_i2c a2_110.rx_los follows the fibre | removing it makes RX_LOS follow the fibre: many routers then drop the port, and this API's host link, while the fibre is down; use --heartbeat
uci:gpon.onu.ignore_rx_loss | only when inspect -- the system log has 'PLOAM Rx - message lost' lines together with short drops (doc:drops) | doc:drops: no new records; state pon.o5_losses stays | a real loss of the PLOAM channel no longer restarts the link
uci:gpon.onu.o1_watchdog | the line sits in O1 with light present (state pon.los false) and only a reboot recovers it | get doc:boot / get env:rebootcause after a trip | if the cause persists the module reboots every few minutes
uci:gpon.onu.lan_watchdog | the LAN upstream stops passing frames after receive errors and only a reboot recovers it | get doc:boot / get env:rebootcause after a trip | it can trip on a burst of bad frames followed by one quiet second: a reboot then takes a working link down
uci:gpon.onu.lan_policer | the router floods the module's own address (its pages, SSH) | get file:/sys/module/mod_onu/parameters/lan_exc_policer reads the rate,burst pair, or off | on: the module's own pages and SSH can stall under load; the router's internet traffic never takes this path
uci:gpon.onu.lan_policer_cir | lan_policer is on and the module's pages or SSH stall under the limit (raise it), or the router still floods them (lower it) | get file:/sys/module/mod_onu/parameters/lan_exc_policer | only while lan_policer is 1; the packet engine's meter unit, not bit/s; a value the driver refuses is logged and not applied
uci:gpon.onu.lan_policer_cbs | lan_policer is on and short bursts to the module's pages are dropped (raise it) | get file:/sys/module/mod_onu/parameters/lan_exc_policer | only while lan_policer is 1; the packet engine's meter unit; a value the driver refuses is logged and not applied
uci:gpon.onu.sn_power_cycling | the OLT requests serial numbers but never assigns an ONU-ID (stuck in O3, no Assign_ONU-ID in events --kinds ploam_msg; assistant reg.power_stepping) | events --kinds ploam reaches O4 / O5 | on an OLT that already receives the module it only slows registration
uci:gpon.onu.start_offset | upload far below the service on an OLT that never deactivates the module, with refused grants (us_grant load refused; get file:/proc/driver/onu/gtc_alarm allocations_lost climbing, bwm_early_prev / bwm_early_cur > 0); header or zero only to force a scheme auto does not reach | get file:/proc/driver/onu/gtc_alarm: start_offset_mode, start_offset_bytes, start_offset_last_* (the change made, its evidence); allocations_lost stops climbing during an upload | a forced value the OLT does not use makes the module refuse its grants (upload falls) until it is changed; auto changes the offset at most once each way per module start, with no interruption of the service
uci:gpon.onu.start_offset_learn | a line whose upload is slow for the first seconds after each start (0 is not needed: a wrong remembered timing is dropped by itself when the OLT changes or keeps refusing the module's upstream) | doc:omcid start_offset (source, why); get file:/etc/omci-ng/start_offset_hint | off: every start begins as the original firmware does, and the module finds the timing again only once upstream grants are refused
uci:gpon.onu.pon_load_sweep | you want the whole fibre's downstream load (live pon.tree_ds_pm), not only this module's own (pon.own_ds_kbps) | live pon.sweep_state reads 1 and pon.tree_ds_pm gets values; 2 = its safety check switched it off | the chip briefly accepts other homes' frames to count them (discarded at once, never read); its safety check switches it off by itself, and it stays off until the option is switched off and on again or the module restarts
uci:gpon.onu.host_shaper | the operator's own traffic to the module (management, TR-069) should be limited as the original firmware did | get file:/sys/module/mod_onu/parameters/host_shaper reads rate,burst in bytes/s and bytes, or off | too low a rate slows the operator's management of the module; the router's internet traffic never takes this path
uci:gpon.onu.host_shaper_rate | host_shaper is on and the operator's management of the module is too slow (inspect -- mgmt_probe) | get file:/sys/module/mod_onu/parameters/host_shaper (bytes/s = kbit/s x 125) | only while host_shaper is 1; too low slows the operator's management; the router's traffic never takes this path
uci:gpon.onu.host_shaper_burst | host_shaper is on and bursts to the module's own IP host are held back | get file:/sys/module/mod_onu/parameters/host_shaper | only while host_shaper is 1; too small delays the operator's management traffic
uci:sfp_pins.los.pin | only on a board whose RX_LOS line is wired to another SoC pin than the shipped 5 | doc:sfp_i2c a2_110.rx_los; inspect -- logread -e pin_cfg | a wrong pin drives another SoC line in place of RX_LOS: the router's RX_LOS then follows nothing the module sets
uci:sfp_pins.tx_disable.pin | only on a board whose TX_DISABLE line from the router reaches a SoC pin (shipped 255 = none) | doc:sfp_i2c a2_110.tx_disable_state follows the router; inspect -- logread -e pin_cfg | a wrong pin makes the laser follow another line: it can stay off (no registration) or ignore the router
uci:gpon.ploam.ploam_timeout_1 | no symptom calls for it: 11000 ms is the shipped ranging timer (TO1) | get doc:boot refused[] after the reboot; events --kinds ploam | too short aborts ranging before the OLT completes it (O3/O4 back to O2); too long slows recovery from a failed ranging
uci:gpon.ploam.ploam_timeout_2 | no symptom calls for it: 100 ms is the shipped POPUP timer (TO2) | get doc:boot refused[] after the reboot; events --kinds ploam | it bounds the wait in O6 before the module starts over from O1: a wrong value slows recovery after a short loss
uci:gpon.ploam.rogue_msg_id_upstream_reset | no symptom calls for it: 255 is shipped; it acts only with rogue_msg_enable 1 | get doc:boot refused[] after the reboot | with rogue_msg_enable 1, an OLT message of that id resets the module's upstream
uci:gpon.ploam.rogue_msg_repeat_upstream_reset | no symptom calls for it: 3 is shipped; it acts only with rogue_msg_enable 1 | get doc:boot refused[] after the reboot | outside 1-3 the driver would refuse the whole PLOAM set-up, password included: the start-up uses 3 instead
uci:gpon.ploam.rogue_msg_id_device_reset | no symptom calls for it: 255 is shipped; it acts only with rogue_msg_enable 1 | get doc:boot refused[] after the reboot | with rogue_msg_enable 1, an OLT message of that id resets the module
uci:gpon.ploam.rogue_msg_repeat_device_reset | no symptom calls for it: 3 is shipped; it acts only with rogue_msg_enable 1 | get doc:boot refused[] after the reboot | outside 1-3 the driver would refuse the whole PLOAM set-up, password included: the start-up uses 3 instead
uci:gpon.ploam.rogue_msg_enable | only when the operator's OLT uses the rogue-ONU reset messages and expects them obeyed; no symptom shows it | get doc:boot refused[] after the reboot | on: the OLT's messages of the two ids reset the module's upstream or the module
uci:gpon.gtc.dlos_enable | no symptom calls for it: off as shipped; light loss is seen by the optics (state pon.los) | get doc:boot refused[] after the reboot | on, with a window or threshold that does not fit the line, it can declare loss of signal with light present: the line drops
uci:gpon.gtc.dlos_inversion | no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped) | get doc:boot refused[] after the reboot | inverted, the detector takes light for its loss: the line drops while the fibre is fine
uci:gpon.gtc.dlos_window_size | no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped) | get doc:boot refused[] after the reboot | the unit is the driver's; a wrong window reports loss of signal too early or too late
uci:gpon.gtc.dlos_trigger_threshold | no symptom calls for it: used only with gpon.gtc.dlos_enable 1 (off as shipped) | get doc:boot refused[] after the reboot | the unit is the driver's; a wrong threshold reports loss of signal too early or too late
uci:gpon.gtc.psm_mode | no symptom calls for it: 0 = power saving off, as shipped; only for an OLT that grants ONU power saving | get doc:boot refused[] after the reboot; doc:monitor tx_guard | non-zero lets the module enter power-saving states with the laser off; an OLT that does not expect it can take the module for lost
uci:gpon.gtc.laser_gap | no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst | get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays | the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts and deactivate the module
uci:gpon.gtc.laser_offset | no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst | get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays | the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts and deactivate the module
uci:gpon.gtc.laser_en_end_ext | no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst | get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays | the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts and deactivate the module
uci:gpon.gtc.laser_en_start_ext | no symptom calls for it: 0 is the shipped value; it times the laser around each upstream burst | get doc:boot refused[] after the reboot; events --kinds ploam reaches O5 and stays | the unit is the driver's; a wrong value moves the laser's edges around each burst: the OLT can lose the bursts and deactivate the module
uci:gpon.ethernet.uni_port_enable0 | no symptom calls for it: port 0 is the module's lane to the router (lct0) | get doc:boot after the reboot; status reach | 0 cuts the router lane from the next boot, and with it LuCI, SSH and this API
uci:gpon.ethernet.uni_port_enable1 | no symptom calls for it: 1 is shipped | get doc:boot after the reboot | 0 disables LAN port 1 of the packet engine at boot; the router lane is port 0
uci:gpon.ethernet.uni_port_enable2 | no symptom calls for it: 1 is shipped | get doc:boot after the reboot | 0 disables LAN port 2 of the packet engine at boot; the router lane is port 0
uci:gpon.ethernet.uni_port_enable3 | no symptom calls for it: 1 is shipped | get doc:boot after the reboot | 0 disables LAN port 3 of the packet engine at boot; the router lane is port 0
uci:gpon.gpe.num_pe | no symptom calls for it: 6, every packet engine, is shipped | get doc:boot refused[] after the reboot | fewer engines can lower the packet engine's forwarding capacity (the original firmware ran 4)
uci:nmea.message.format | only for a router that reads the module's NMEA time messages (doc:sfp_i2c tod.enabled) and expects the other sentence (0 GPZDA, 1 GPZDG shipped) | get doc:boot refused[] after the reboot | a sentence the router does not parse leaves it without the module's time; nothing else
uci:nmea.message.time_offset | only with nmea.message.format 0 (GPZDA): the shipped configuration notes it is ignored with GPZDG | get doc:boot refused[] after the reboot | the unit is the driver's; a wrong offset shifts the time the router reads; nothing else
uci:synce.ethernet.synce_mode | only when the router takes its clock from the module's Ethernet lane (SyncE); no symptom on the PON | get doc:boot refused[] after the reboot | the modes are the driver's (255 = its default); a wrong mode changes how the router lane is clocked
uci:synce.ethernet.sgmii_squelch_enable | only when the router takes its clock from the module's Ethernet lane (SyncE); no symptom on the PON | get doc:boot refused[] after the reboot | the driver's SyncE squelch switch for the router lane; what it changes on the lane is not decoded
uci:synce_pins.nGPIO_ExtPLL_LD.pin | only on a board with an external PLL for SyncE (none shipped: -1) | get doc:boot refused[] after the reboot | a wrong pin makes the driver read another SoC line as the PLL's lock detect
uci:synce_pins.nGPIO_ExtPLL_CF.pin | only on a board with an external PLL for SyncE (none shipped: -1) | get doc:boot refused[] after the reboot | a wrong pin makes the driver drive another SoC line as the PLL's control
uci:gpon.default.olt_type | practically never: the boot reads omcid's learned /etc/omci-ng/olt_type first, then the boot loader's olt_type; this counts only when both are missing | get file:/etc/omci-ng/olt_type; get env:olt_type | a wrong type sets the packet engine up for another OLT family at boot until omcid's learned value takes over
uci:sfp_eeprom.default.eeprom | no symptom calls for it: 1 (A2h) is the shipped EEPROM instance the start-up selects | get doc:boot steps[] (the EEPROM steps' result); doc:sfp_i2c | it changes the driver's current EEPROM instance at boot (0 A0h, 1 A2h); the effect of 0 on the router's reads is not decoded
uci:network.lct.ipaddr | the owner wants the module at another address on the router side (LuCI, SSH, this API) | status reach; get env:ipaddr (config_onu copies it) | a wrong address loses LuCI, SSH and this API's host link: use --heartbeat; it also changes the boot loader's ipaddr
uci:network.lct.netmask | the LCT's subnet must match the router's LAN | status reach; get env:netmask | a wrong mask can cut the module off from the router's hosts: use --heartbeat; it also changes the boot loader's netmask
uci:network.lct.gateway | the module must reach hosts outside the LCT subnet through the router | get env:gatewayip | a gateway outside the LCT subnet is not used (logged) and is removed from the boot loader's environment
uci:network.host_dev.macaddr | the operator's network must see the module's IP host at another MAC (the boot loader's ethaddr follows it) | get file:/sys/class/net/host/address; get env:ethaddr (config_onu copies it) | it rewrites the boot loader's ethaddr, this unit's own MAC (an unusable one is refused and logged); the IP host's MAC filter follows it at once
uci:network.lct0_dev.macaddr | the LCT must answer from another MAC (the LAN port's MAC filter follows it) | get file:/sys/class/net/lct0/address (the device: doc:omcid lct.device) | a MAC the router does not reach cuts LuCI, SSH and this API on the LAN: use --heartbeat
uci:network.host.macaddr | only on a configuration without a device section for host (LuCI's Devices tab can remove it): else set network.host_dev.macaddr | get file:/sys/class/net/host/address; get env:ethaddr | no effect while a device section names host; without one it is the host MAC, with network.host_dev.macaddr's effects
uci:network.lct.macaddr | only on a configuration without a device section for lct0 (LuCI's Devices tab can remove it): else set network.lct0_dev.macaddr | get file:/sys/class/net/lct0/address (the device: doc:omcid lct.device) | no effect while a device section names lct0; without one it is the LCT's MAC: a MAC the router does not reach cuts LuCI, SSH and this API on the LAN
uci:network.lct.vlan | the router reaches the module's LAN interface on a VLAN (tagged) | status reach; inspect -- logread -e LCT | on while the router does not tag, or off while it tags, cuts LuCI, SSH and this API: use --heartbeat
uci:network.lct.vlan_id | network.lct.vlan is 1 and the router tags another VLAN | status reach; inspect -- logread -e LCT | only with network.lct.vlan 1; a VLAN the router does not tag cuts LuCI, SSH and this API: use --heartbeat
uci:network.lct.proto | none: the LCT is static by design | get uci:network.lct.proto reads static | anything but static loses the LCT's static address (LuCI, SSH, this API); the boot only logs that it sets it back
uci:gpon.onu.lldp_mndp | the owner wants the module listed in the router's neighbour table (LLDP / MikroTik MNDP), e.g. to find its management address | inspect -- logread -e lldp_mndp (it says when it starts announcing and why a round sends nothing) | none on the line: frames go only to the router on the LCT interface; the router learns the hostname, model, firmware version and the LCT address
uci:gpon.onu.asc | only when the serial console on the SFP edge pins is needed | get env:asc0; it applies at the next boot | on the MA5671A family some routers read the console pins as TX_FAULT and drop the port after the reboot; on the G-010S-A the console holds module-present and TX_DISABLE, and a router that checks module-present sees no module. The module then cannot be reached until the owner re-plugs it. Ask the owner first
uci:gpon.onu.rebootdirect | the owner's one-shot delayed reboot; an agent reboots with omng agent do reboot instead | get env:rebootcause; get doc:boot after the reboot | never try it: a reboot is an outage and the line registers again; without rebootwait nothing happens
uci:gpon.onu.rebootwait | with rebootdirect 1: the delay before that one reboot | inspect -- logread -e Reboot | a value that is not a number or out of range schedules nothing (logged)
uci:gpon.goi.overwrite | only to restore this unit's own calibration from its backup, when inspect -- goi_decode shows goi_config damaged or missing | inspect -- logread -e goi_config (read back identical); inspect -- goi_decode; both options removed after the write | door goi_config; the calibration is per unit: another unit's or a damaged value can keep the laser from working (no registration); a refused value is logged and both options stay
uci:gpon.goi.goivalue | with gpon.goi.overwrite 1: the calibration text to write, this unit's own backup only | inspect -- logread -e goi_config; inspect -- goi_decode | door goi_config; a value that drops a key of the current one is refused; another unit's values can keep the laser from working
uci:gpon.onu.tryreboot | the line stays out of O5 for long periods after the fibre is connected and a reboot recovers it | get doc:boot; get env:rebootcause | up to totalreboottry reboots while the line is out of O5; each one is an outage
uci:gpon.onu.totalrebootwait | tryreboot is on and the module reboots too soon or too late after the line leaves O5 with light present (one check every 5-10 s) | get doc:monitor reboot.waitnum, reboot.trynum | only with tryreboot on and totalreboottry set; too low reboots on a short outage (each reboot is an outage)
uci:gpon.onu.totalreboottry | tryreboot is on and the module keeps rebooting without reaching O5 (doc:monitor reboot.trynum) | get doc:monitor reboot.trynum; get env:reboottry | only with tryreboot on; each try is a reboot (an outage); the count is kept in the boot loader's reboottry
uci:gpon.onu.lct_restart_try | the module's link to the router stops passing traffic and only a link restart recovers it (both track IPs stop answering) | get doc:monitor lct_restarts, lct_port_off | needs trackip1, trackip2, total_lct_wait and total_lct_try; each restart takes the router link, and this API, down for 5 s; a wrong track IP causes restarts
uci:gpon.onu.total_lct_try | lct_restart_try is on and the restarts should stop after this many (doc:monitor lct_restarts) | get doc:monitor lct_restarts | 0 or empty: no restart at all; each restart takes the router link down for 5 s
uci:gpon.onu.total_lct_wait | lct_restart_try is on and the port restarts on short losses of the track IPs (raise it; one check every 15-30 s) | get doc:monitor lct_restarts | 0 or empty switches the check off; too low restarts the router link on a short ping loss
uci:gpon.onu.trackip1 | lct_restart_try is on: an address that always answers on the LAN (the router's) | get doc:monitor lct_restarts stays while the router answers | a wrong or silent address, with trackip2 silent too, restarts the router link; one with leading zeros is skipped
uci:gpon.onu.trackip2 | lct_restart_try is on: a second address that always answers; restarts need both silent | get doc:monitor lct_restarts stays while the router answers | a wrong or silent address, with trackip1 silent too, restarts the router link
uci:gpon.onu.disable_sigstatus | the owner wants no fibre-loss check and no los_restore; no other symptom calls for it | get doc:monitor checks.sigstatus reads false | 1 switches the check off (0 or no option switches it on); it cancels a pending los_restore
uci:gpon.onu.los_restore | never for a test: an owner's switch for a module that must return to defaults after repeated fibre losses | get uci:gpon.onu.los_restore | the restore resets the LCT address (network.lct and the U-Boot ipaddr, netmask, gatewayip: doc:monitor los.restore_address) and removes the root password, then reboots; kept after a trial, it can fire long after the trial ended
uci:gpon.onu.los_restore_window | los_restore is on and the owner's gesture (5 fibre losses) needs a longer or shorter window | get doc:monitor los.window_s | only with los_restore on; a long window lets ordinary losses add up to a restore (addresses and root password reset, then a reboot)
uci:gpon.onu.cop_reboot | the packet engine's self-check keeps reporting an error (doc:monitor cop_errorcode below -4000) and only a reboot clears it | get doc:monitor checks.cop_reboot; inspect -- logread -e copreboot | an error that persists reboots the module again after every boot; each reboot is an outage
uci:gpon.onu.fifo_overflow_action | the kernel log shows 'FIFO[device] overflow' (inspect -- logread) | inspect -- logread -e omcid | restart = omcid restarts and the line re-registers (an attempt)
uci:gpon.onu.enable_txstatus | the laser is known to stay off after an emergency stop (O7) or power saving ended | state pon reaches O5 again after such a stop | the monitor switches the laser back on by itself (invisible infrared light); leave it off unless the laser is known to stay off
uci:gpon.onu.rebootlog | the cause of the monitor's automatic reboots must be read after them | after an automatic reboot: get file:/root/one_click | each automatic reboot writes the log to flash: leave it off otherwise
uci:gpon.onu.olt_fw_guard | not needed with this firmware: its GPON service never writes the operator's firmware to flash | doc:olt_requests sw_download | off removes the second line of defence against firmware written to flash; omcid never installs the operator's firmware either way
uci:gpon.ui.expert | the owner's preference (LuCI's Simple / Expert switch); no symptom | get uci:gpon.ui.expert | try changes only the option; LuCI's own switch also swaps the menu (help actions: luci.gpon.ui_mode_set)
uci:pon_watch.main.enabled | a report is needed and state logger.running is false, or the owner wants no logging | state logger.running; omng agent report | 0 stops every report (report rc 7) and the history a later diagnosis reads; even a manual start is refused
uci:pon_watch.main.collect_personal | the owner's (try refuses it, rc 6): the owner's consent, on the PON Logger page | get uci:pon_watch.main.collect_personal; state logger.personal_data | 1 = the logger's reports keep personal data (never the serial, PLOAM password or LOID pair)
uci:omci_agent.main.enabled | the owner's (try refuses it, rc 6): the API's switch, on the PON Logger page; off, every verb but status and help answers rc 5 | omng agent status enabled | an agent never switches its own access
uci:omci_agent.main.revert_after | the owner's (try refuses it, rc 6): the trial time of a try without --revert-after | get uci:omci_agent.main.revert_after; try --dry-run trial.revert_in_s | a long default keeps a bad change in force longer before it reverts
uci:omci_agent.main.max_revert_after | the owner's (try refuses it, rc 6): the longest --revert-after or --heartbeat a try may ask | get uci:omci_agent.main.max_revert_after | it bounds every trial and heartbeat
uci:omci_agent.main.idle_off | the owner's (try refuses it, rc 6): the API switches itself off after this many seconds without a call; 0 = never | omng agent status login.idle_off_s, login.off_in_s | 0 leaves the API and its HTTP login on until the owner switches them off
uci:omci_agent.main.monitor | the owner's (try refuses it, rc 6): the read-only telemetry login for a monitoring system, on the PON Logger page | omng agent status monitor.enabled, monitor.ready | on, that login reads the telemetry snapshot only (no credential, no write)
policy:iop_mask bit=0x01 multicast | TV is forwarded VLAN-unaware even where the OLT has named a VLAN for the channels (without the bit that happens only for an OLT whose vendor id is ALCL, or while the OLT has named none), and channel requests the profile marks unauthorised are carried instead of dropped (only with the bit, on ALCL too) | TV is set up (doc:tv services[]) but the channels the router asks for do not play | doc:tv watching.channels and their traffic | channels the OLT did not authorise are passed on
policy:iop_mask bit=0x02 tcont_keep | a T-CONT whose Alloc-ID the OLT sets to 0xFF or 0xFFFF (de-allocation) is kept instead of deleted | upstream stops after the OLT resets a T-CONT while the line stays in O5 (inspect -- qos_hw: the T-CONT gone; inspect -- us_grant: no grant) | inspect -- qos_hw keeps the T-CONT across the OLT's reset | upstream bandwidth stays held for a T-CONT the OLT meant to free
policy:iop_mask bit=0x04 ds_discard | only for an OLT that is neither Huawei (HWTC) nor Alcatel-Lucent (ALCL): when any extended-VLAN row's upstream action is not the default one, every downstream default rule discards, so downstream frames no specific rule matches are dropped | the router receives downstream frames of VLANs no service needs (inspect -- vlan_hw: the default downstream rules pass) | inspect -- vlan_hw: the default downstream rules discard | downstream traffic that only a default rule carried stops
policy:iop_mask bit=0x08 ds_no_prio | every downstream extended-VLAN rule's two priority-match enables (outer and inner tag) are cleared: the rules stop matching on the 802.1p priority | downstream frames of one priority miss the rule meant for them (inspect -- vlan_hw) | inspect -- vlan_hw: the downstream rules no longer match on priority | rules that separate traffic by priority no longer do
policy:iop_mask bit=0x10 rate_x125 | a GEM traffic descriptor's CIR and PIR are multiplied by 125: the OLT's numbers are read as kbit/s instead of G.988's bytes/s. Off, the module decides: kbit/s from a Huawei OLT to an ONT presented as HWTC at OMCC 0x80, bytes/s otherwise (doc:service_map td_unit says which and why) | a service is limited to about 1/125 of the plan while doc:service_map td_unit reads bytes (doc:qos_prov rates; inspect -- qos_hw shaper rates) | doc:service_map td_unit: unit kbit, by owner; inspect -- qos_hw: the meter rates are 125 times the descriptor's | on an OLT that sends bytes/s the limits become 125 times too high (no effective limit)
policy:iop_mask bit=0x20 common_ip | effect=unknown at each extended-VLAN set-up the packet engine's common IP handling and Layer 2-only metering are switched on; what this changes in the traffic is not decoded | - | - | unknown: the effect on traffic is not decoded, and no line is known to need it

[keys.rescue] the last-resort settings: the ladder step, the two sentences, the findings that propose each
L: target stage [untested] [suggest=CODE|…] | helps | tech. Last resort = exists to reach O5 or a working service where the automation did not (every one set is a missed case: assist.json last_resort). stage: light registered olt service traffic router; untested: no line of ours has shown it works; suggest: the finding codes whose one fix proposes it (its value); helps: the owner's symptom; tech: what it changes. (suggested only): listed while a finding proposes it. An IOP bit whose effect is not decoded (effect=unknown) is none. Read: inspect -- omci_assist rescue --json; try: run -- omci_assist rescue try KEY=VALUE; back: run -- omci_assist rescue undo KEY
uci:gpon.onu.uni_type olt suggest=me.uni_type | The line registers, but the OLT refuses the module's Ethernet port. | Presents the Ethernet port as a PPTP Ethernet UNI (ME 11) or as a VEIP (ME 329), each with its own MIB template.
uci:gpon.onu.mib_file olt | The line registers, but the OLT keeps requesting items this module does not have. | Loads another MIB template from /etc/mibs: another port numbering, other upstream schedulers or phone ports in the MIB the OLT uploads.
uci:gpon.onu.omcc_version registered suggest=reg.deact_omcc | The OLT repeatedly switches the module off shortly after registering it. | Sets the OMCC version the module reports in ONU2-G (attribute 2) and runs, for example 128 (0x80) instead of the model's or the maker's own.
uci:gpon.onu.pon_slot olt suggest=me.unknown_instance | The line registers, but the OLT looks for the Ethernet port in another place. | Moves the Ethernet port and the entities of its slot (ME 11, 329, 264 and the related ones) from slot 1 (0x01PP) to the given slot in the MIB the OLT uploads.
uci:gpon.onu.veip_layout olt untested | The line registers, but the OLT looks for the virtual port at slot 14. | With a VEIP and the automatic template, numbers the VEIP (ME 329) 0x0E01 and sets its TCP/UDP config pointer to 0xFFFF.
uci:gpon.onu.ip_hosts olt untested suggest=me.ip_hosts | The line registers, but the OLT keeps retrying settings for more internet connections than the module offers. | Adds IP host config data instances (ME 134) to the MIB the OLT uploads, up to 10; the module runs no interface on the added ones.
uci:gpon.onu.olt_fw_version olt | The OLT repeatedly pushes the same firmware image to the module. | Sets the version the software image (ME 7) reports for the image the OLT last pushed, where the version read from the image is missing or wrong.
uci:gpon.onu.mgmt_vlan service | The line is registered, but no service starts until the module itself has an address on a management VLAN. | Terminates the given VLAN on the module with a DHCP client of its own, apart from the router's traffic.
uci:sfp_eeprom.default.a0_br_nominal router untested | The router links at 1 Gbit/s on a 2.5 Gbit/s port. | Sets the nominal bit rate of EEPROM page A0h (byte 12, in units of 100 Mbit/s), which a router may trust to choose its link speed.
uci:gpon.onu.host_link router untested | The link to the router does not come up, or comes up at the wrong speed. | Automatic follows the router: the module tries 2.5 Gbit/s and 1 Gbit/s until the link holds. A fixed speed ends that search and is also the speed the module shows the router in its EEPROM.
uci:sfp_eeprom.default.a0_enh_options router | The router intermittently drops its link to the module on its own. | Sets the enhanced options of EEPROM page A0h (byte 93), which tell a router whose SFP cage lacks the TX fault and loss of signal pins to poll those states in page A2h instead.
uci:sfp_eeprom.default.a0_source router | The router does not recognise the module, or reads the wrong identity from it. | Chooses what answers the router at EEPROM page A0h, the board's own EEPROM chip or the emulated one, instead of the choice made at boot.
uci:gpon.onu.tvlan service untested suggest=svc.pbit_gap (suggested only) | A service is set up, but nothing it sends reaches the OLT. | Re-marks the service's upstream 802.1p priority (router:operator@priority) to one for which the OLT's 802.1p mapper (ME 130) has a GEM port.
uci:gpon.onu.ignore_rx_loss registered | The line drops briefly and repeatedly, while the system log reports lost PLOAM messages. | Makes the driver ignore events of lost PLOAM messages instead of restarting the link.
uci:gpon.onu.o1_watchdog registered | Light is present, but the module does not start registering until it is restarted. | Reboots the module after about 2 minutes in O1 (no downstream synchronisation) while light is present.
uci:gpon.onu.lan_watchdog router | Traffic from the router stops after receive errors, and only a restart brings it back. | Reboots the module once when the driver finds the LAN upstream path stuck after receive errors.
uci:gpon.onu.sn_power_cycling registered untested suggest=reg.power_stepping | The line stops at Registered: the OLT requests the serial number but never accepts the module. | Until an ONU-ID is assigned, steps the launch power full, -3 dB and -6 dB every 10 serial number responses.
uci:gpon.onu.start_offset traffic | The upload is far below the plan, and the line does not drop. | Forces the BW-map start offset scheme (with the header offset, without an offset, or changed only on deactivation) instead of the automatic one.
uci:gpon.onu.us_pause router | Uploads to far servers are much slower than to near ones. | The module's upload queue is short. When the module's packet memory fills, it sends the router Ethernet PAUSE frames, so the router holds the packets instead of the module dropping them.
uci:gpon.onu.tryreboot registered | The line stays unregistered for long periods after the fibre is connected, and a restart brings it back. | Reboots the module when it stays out of O5 with the fibre connected, up to the number of attempts set on ONU Configuration.
uci:gpon.onu.lct_restart_try router | The link to the router stops passing traffic, and only a link restart brings it back. | Switches the LAN port off for 5 seconds and on again when both track addresses set on ONU Configuration stop answering.
uci:gpon.onu.cop_reboot traffic | Traffic stops while the packet engine keeps reporting a self-check error. | Reboots the module when the packet engine's COP check reports an error, instead of only logging it.
uci:gpon.onu.fifo_overflow_action olt | The module keeps losing the OLT while the system log shows event queue overflows. | Chooses what follows an overflow of the driver's event queue (FIFO overflow): restart the GPON service, reboot the module, or only log it.
uci:gpon.onu.enable_txstatus registered | The line does not come back after the OLT stopped the module, because the laser stays off. | The monitor switches the laser back on when it finds it off after an emergency stop (O7) or power saving.
policy:iop_mask bit=0x01 multicast service | TV is set up, but the channels the router asks for do not play. | Forwards multicast without regard to its VLAN and carries channel requests the multicast profile marks unauthorised.
policy:iop_mask bit=0x02 tcont_keep traffic untested | The upload stops after a while although the line stays registered. | Keeps a T-CONT whose Alloc-ID the OLT sets to 0xFF or 0xFFFF instead of deleting it.
policy:iop_mask bit=0x04 ds_discard service untested | The router receives traffic of VLANs no service uses. | Makes every downstream default rule of the extended VLAN tagging (ME 171) discard once an upstream rule changes tags, except on Huawei and Alcatel-Lucent OLTs.
policy:iop_mask bit=0x08 ds_no_prio traffic untested | Some downstream traffic does not reach the router while the rest does. | Makes every downstream extended VLAN rule (ME 171) ignore 802.1p priority when matching.
policy:iop_mask bit=0x10 rate_x125 traffic | A service runs at a small fraction of the plan, about 1/125 of it. | Reads the GEM traffic descriptor's CIR and PIR (ME 280) as kbit/s instead of bytes/s, multiplying them by 125.

[docs] every status document: what it holds, source, writer, cadence (fields: doc.NAME)
L: doc fields age=yes|no src | writer | cadence | what it holds. NAME (the first word) is the one name of a document: omng agent get doc:NAME reads it when src is a file under /var/run/omci-ng, and help doc.NAME lists its fields (legend below); another src = where it comes from (a command: omng agent inspect -- PROGRAM; the minute history: omng agent live). age=yes: the document carries updated_s (monotonic s when written) and pid (its envelope's, or a bare document's own), so get doc: answers age_s (seconds since written) and writer_running; age=no: both null.
uboot_env 16 age=yes /var/run/omci-ng/uboot_env.json | omng (every applet that writes the environment) | at the start's check, then after each write | the boot loader settings: the state of their two copies, this start's writes
cred_change 16 age=yes /var/run/omci-ng/cred_change.json | config_onu | once per boot (omcid's first start) | did a GPON credential change since the previous boot (booleans only, no value)
monitor 36 age=yes /var/run/omci-ng/monitor.json | monitor | 1 s tick, written on change; raw analog words at most every 5 s | the line watchdog: PLOAM state, LOS, laser TX check, reboot policy counters
sfp_i2c 163 age=yes /var/run/omci-ng/sfp_i2c.json | omci_ngd (its EEPROM module) | on host writes, saves, alarm changes; DDM at most every 5 s | the SFP EEPROM the router reads (SFF-8472 A0h/A2h): identity, DDM, thresholds, host reads/writes
omci_ngd 24 age=yes /var/run/omci-ng/ngd.json | omci_ngd | at most every 5 s, on change; also ubus call omci_ngd status | the status daemon's own view: the omcid it follows, the OLT's identity, the OMCI recording, its link to omcid's events
ngd_events 137 age=yes /var/run/omci-ng/events.json | omci_ngd | on a new ring entry at most every 5 s; counters within 60 s; also ubus call omci_ngd events | PLOAM / alarm / link / optic / Rx-dip event rings of this boot (omng agent events reads them)
live 198 age=yes /var/run/omci-ng/live_now.json | omci_ngd (live sampler) | every second while a LuCI page polls; with none, the last such sample stays (its age: get doc:live sample_age_s) and the minute history is omng agent live | live samples: m["GROUP.METRIC"][] = a series, newest last
live_slow 156 age=yes omng agent live (ubus call omci_ngd live, watch false) | omci_ngd | one sample a minute, always; the newest 1440 (24 h) kept | the minute history of the live sampler (not a file): traffic, light, PON state, errors, alarms; omng agent live reads it
live_inv 22 age=yes /var/run/omci-ng/live_inv.json | omci_ngd | at start, then when it changed | what the live sampler can read (inventory)
qos_hw 121 age=yes omng qos_hw | omng qos_hw | on demand; the logger's slow ticks (the whole document at a run's first slow tick and every 30th, --drops in the others) | queues, T-CONTs, GEM ports as programmed in the chip, and each queue's discards; omng qos_hw --drops prints a subset of the same document: drops, calls, errors, cost_ms and queues reduced to {idx, dir, dropped} of the queues whose discards are not all zero or could not be read (no other member)
vlan_hw 113 age=yes omng vlan_hw | omng vlan_hw | on demand | what the packet engine does to VLAN tags
slot_inspect 32 age=yes omng slot_inspect /dev/mtdN --json | omng slot_inspect | on demand | what a firmware slot holds
uboot_inspect 41 age=yes omng uboot_inspect --json | omng uboot_inspect | on demand | the boot loader: version, built-in vs in-use settings
mib 145 age=yes /var/run/omci-ng/mib.json | omci_mib --build | on demand (LuCI MIB page, the logger) | the whole MIB decoded with each ME's origin (omci_mib --json prints it)
qos_prov 86 age=yes omci_qos_prov --json | omci_qos_prov | on demand | QoS the OLT provisioned in OMCI
us_grant 50 age=yes omng us_grant --json | omng us_grant | on demand (measure during an upload) | upstream bandwidth the OLT really grants
mgmt_probe 32 age=yes omng mgmt_probe --json | omng mgmt_probe | on demand | does the management-VLAN IP host work
flash_health 85 age=yes omng flash_health --json | omng flash_health | on demand | the flash part, bit-rot, program/erase failures
flash_test 54 age=yes /var/run/omci-ng/flash_test.json | omng flash_test | while a test runs | a flash test of a free slot
flash_map 105 age=yes /var/run/omci-ng/flash_map.json | omng flash_map | while a job runs; omng flash_map show --json for the map | the flash layout and a running copy/backup job
service_map 206 age=yes /var/run/omci-ng/service_map.json | omcid | every compile: 1 s after an OLT write burst, on a uvlan/tvlan/mgmt_vlan/mc_vlan change; a service's traffic (multicast, or placed nowhere): its state at once, its counts at most once a minute (read every 10 s); also ubus call omcid services | the OLT's services decoded: GEM ports, T-CONTs, VLAN steps, whether each reaches the router
tv 152 age=yes /var/run/omci-ng/tv.json | omcid | on a compile or a join / leave (at most 1/s); counters every 60 s, every 10 s while read over ubus; none without multicast | the TV service: the OLT's set-up (source olt), the router's channels (router), the multicast core's counts (module), traffic (measured)
slot_verify 58 age=yes /var/run/omci-ng/slot_verify.SLOT.json | omng slot_verify | on demand (read with file:, the name has a dot) | a slot's image verified against its checksums
omcid 144 age=yes /var/run/omci-ng/omcid.json | omcid | at each start and after every MIB template load (start, OLT MIB reset) | omcid's configuration, MIB template and edits, identity presented, OLT identity, MIB state, re-registrations (the identity in force: persona.json)
persona 159 age=yes /var/run/omci-ng/persona.json | omcid | with omcid.json, at the same writes: each start, every MIB template load, every change of omcid's facts; and when the OLT first reads one of the model's unknown values (fidelity.asked_unknown), a count alone at most every 300 s | the identity omcid shows the OLT: the model in force and its layers, every value the OLT reads and who gives it (the owner's settings as read are owner.json's), the answer rule, the Dying Gasp decision, what was answered without being carried out
owner 8 age=yes /var/run/omci-ng/owner.json | omcid | with omcid.json and persona.json, at the same writes | the owner's settings as read: every option of the owner's that is part of what the OLT sees, and every item of the custom profile in use, with what became of each; a text the option's validator refuses is named by its option and place, never shown
omci_stats 97 age=yes /var/run/omci-ng/omci_stats.json | omcid | at most every 5 s while a counter moved | OMCI message counters, newest refusals, the set-up's refusal tally
olt_requests 120 age=yes /var/run/omci-ng/olt_requests.json | omcid | at start, at every ME 158 Set and software-download step | what the OLT asked for beyond the MIB: software download (blocked by the firmware guard), LOID check, remote control
model_report 45 age=no omng agent model_report --json | omng | computed on demand | the 'this model works on my line' document: what the module gathered by itself about the model in force (help model)
olt_asked 44 age=yes /var/run/omci-ng/olt_asked.json | omcid | when an OLT request arrived, at most every 5 s; ubus call omcid olt_asked answers from memory | every OLT request since omcid's start, one row per class + action + answer (+ why refused); per class what the OLT reads, writes, tests
library 38 age=no /var/run/omci-ng/library.json | omcid | at each load of the persona library | the devices gpon.onu.persona may name, the families, and the words a row option takes
unit_env 33 age=yes omng unit_env plan --json | omng unit_env | on demand; /etc/omci-ng/restore_report.json after a restore | the U-Boot env restore plan
unit_env_vars 6 age=yes omng unit_env plan --json | omng unit_env | on demand | per-variable rows of a unit_env plan
unit_env_reset 32 age=yes /var/run/omci-ng/unit_env_reset.json | omng unit_env reset | while a reset is planned or runs | a U-Boot env reset (one-way door uboot)
unit_env_envtest 32 age=yes /var/run/omci-ng/unit_env_envtest.json | omng unit_env envtest | while a test runs | a U-Boot env write test
unit_env_calgate 6 age=yes omng unit_env calgate --json | omng unit_env | on demand | the calibration gate
stick_id 65 age=yes omng stick_id --json | omng stick_id | on demand | which stick: board, flash, firmware images, boot loader
boot 21 age=yes /var/run/omci-ng/boot.json | config_onu boot | after every step of a start-up stage | the start-up's steps and results
assist 82 age=no omci_assist --json | omci_assist | computed on demand | the Connection assistant's diagnosis (codes: help assist)
agent 66 age=yes /var/run/omci-ng/agent.json | omng agent (write verbs) | after every journal change and at a boot with a journal | the agent API's experiment log
drops 94 age=yes /var/run/omci-ng/drops.json | omci_ngd | when a drop record changes, at most every 5 s (not while memory is low); a record closes 120 s after its last trigger | one frozen record per exit from O5 / host-link drop, 60 s before to 120 s after: PLOAM both ways, alarms, link, OMCI headers, 5-s and minute samples; the newest 4, kept apart from every ring
units by name suffix (int/number fields): _kbps=kbit/s _pps=packets/s _ps=0.001/s _hz=Hz _ms=ms _us=us _s=s _kb=KiB _bytes=B _pm=permille _permille=permille _c100=0.01C _x100=0.01 _nw=nW _mw=mW _uw=uW _dbm=dBm _ma=mA _v=V _c=C
fields legend: path type [class] [u=unit] [v=values] [m=meaning]. path: a.b = nested member, [] = list item, [N] = list of N, {} = any key of a map, ["k.x"] = a key that holds a dot (live's m["cpu.util_pm"]), a.<x|y>.b = one row for a.x.b and a.y.b (members alike in everything else). type: i int, n number, s string, b bool, x int|str, ? = may be null, o?/l? = the object/list may be null, o = a member as a whole (its note covers the fields below it), ->NAME = the object's fields are in help doc.defs under NAME. class (privacy): none = diagnostic, p personal (a report carries it only with the user's consent), s secret (credential: never leaves the module), own = the class its own row names (its `class` member, or `secret` true), authored = a model document's text: as none, but personal where the document says its model is installed (persona base.local, a library entry's installed), the family's or the module's words (its row's source) apart. unit: the name's suffix says it (the units line above); u= = another unit; neither = none (a count, an id, a code). A time point's clock (monotonic or epoch) is in its m= where known. A doc topic's second line: src = where to read it; key K = the fields are under member K of the envelope {schema, tool, version, pid, uptime_s, updated_s, K:{...}}; bare = they are the whole document.

[events] omng agent events: every kind and its fields
L: kind fields: meaning. Every event: t_ms (ms of this boot's monotonic clock, stored by its source: an event's t_ms and kind never change; the members of a run grow while it lasts — ploam_msg count / last_ms, refused count, drop state / exits / end_ms until closed, omcid_start running / mib_loaded / mib_error), kind and wall (t_ms on the wall clock, UTC, through the clock of the reply: help exit clock); a source's own `kind` member is renamed type. cursor = "BOOT8.T_MS.K" (K = rank among same-time events; BOOT8.T_MS.0 = from moment T_MS, BOOT8 = the reply's boot). The rings keep their newest 32 entries (PLOAM messages 48 + 32 kept near state changes, optic 8, rx_dip 8), drops its newest 4 records, the OMCI recording its newest records (a refused burst that may have begun in what it overwrote is left out): lost[] says, per kind, what its source no longer holds (dropped; null = not counted: an omci_ngd restart of this boot takes every ring's earlier entries) and from when it is complete (from_t_ms). A row with gap{from_ms, to_ms} is a window omci_ngd did not read that device at all (source onu|optic overflow — the driver's overflow flag, no count — | stall | unsubscribed; to_ms and from_t_ms null = not read now): nothing of that window is in any ring. The agent's own records come from history (help verbs history: its last 16-32 KiB).
boot: this boot (t_ms 0)
ploam state:i(0-7) previous:i(0-7) source:s(initial|event) driver_mono_ms:i?(ms): the PLOAM O-state timeline (help terms: ostate); entry of ngd_events timeline[] (help doc.ngd_events)
ploam_msg last_ms:i(ms) count:i dir:s id:i name:s onu_id:i? secret:b info:s ident:s? credential:o: a PLOAM message (help terms: ploam.down / ploam.up), from the 48-entry ring and the ones it pushed out near a state change; count / last_ms = a run of the same message; entry of ngd_events ploam[] (help doc.ngd_events)
alarm source:s(onu|optic) type:s(alarm|tx_fault|tx_disable_pin) code:i name:s set:b: entry of ngd_events alarms[] (help doc.ngd_events)
link type:s(link|lan_port_init|loop_detect|lan_tca|gpe_tca|bridge_tca|bridge_port_tca|gtc_tca|interval_end|gtc_status) port:i? index:i? old:i? new:i? speed:i? duplex:i?: entry of ngd_events link[] (help doc.ngd_events)
optic state:i name:s(boot|init|config|table_init|table_calc|nomode|reset|modechange|calibrate|run|measure|pll_error): entry of ngd_events optic_states[] (help doc.ngd_events)
drop id:i state:s(open|closed) trigger:s(o5_exit|host_link_down) from:i to:i port:i? exits:i link_drops:i last_trigger_ms:i(ms) start_ms:i(ms) end_ms:i(ms) closed_ms:i?(ms) restarted:b wall_off_ms:i(ms) clock_moved_ms:i(ms): a frozen drop record (one per exit from O5 or host-link drop, kept apart from every ring): its summary; the PLOAM messages, alarms, OMCI and samples of its window: get doc:drops; entry of drops records[] (help doc.drops)
mib_reset seq by: the OLT reset the MIB; seq = its record number in trace; by olt
mib_upload seq phase: the OLT started a MIB upload; phase begin
refused seq class inst action result class_name action_name result_name count: omcid answered with a result other than 0 (help terms: omci.action / omci.result); the same (class,action,result) within 2 s is one event with count
omcid_start pid start mib_loaded mib_error running: the running omcid's start (omcid.json start.mono_ms, stored once); running = still alive; an earlier omcid of this boot (start restart / respawn) is in lost[]
agent id record phase by note changes_n outcome verdict by_close why action rc doors_n: the agent API's own record: record experiment|action|run, phase started|joined|closed (experiment) or done (action, run); started: by note changes_n · joined: changes_n · closed: outcome verdict by_close why changes_n · done: action rc by note doors_n
rx_dip rx_nw:i(nW) mean_nw:i(nW) samples:i: an observation (nothing changed): the received light more than 1.5 dB under its mean of the 24 h before (in-service minutes only), at most one an hour; entry of ngd_events rx_dips[] (help doc.ngd_events)

[assist] the Connection assistant's codes: stages, findings, evidence, fixes, results
L: kind code level [stage] | text [| fix: KIND · TIER · RISK · LABEL · EFFECT (finding)]. Run omci_assist --json: stages[] {id,state,code,facts}, findings[] {id,code,severity,stage,facts,evidence[],fix,quiet}. stage levels: ok warn err wait unknown; finding severity err warn info; quiet true = the finding only explains how the module answers the OLT as the operator's own device would (omcid.persona, omcid.accepted, omci.other_refused when every refusal is harmless): no fault, nothing to do. A refusal line below with harmless=yes has no effect on the services. omci_assist apply ID = apply a finding's fix (a trial of its own: omci_assist undo ID); prefer it.
stage light.ok ok | Light from the OLT reaches the module.
stage light.none err | No light reaches the module.
stage light.low warn | The light from the fibre is weak.
stage light.high warn | The light from the fibre is stronger than the module is made for.
stage light.unknown unknown | The module cannot tell whether light arrives, because one of its status programs is not running.
stage reg.ok ok | The OLT accepted this module.
stage reg.wait_light wait | Registration can only start once light reaches the module.
stage reg.in_progress wait | The module is registering with the OLT.
stage reg.o1o2 err | The module receives light, but the OLT does not respond.
stage reg.no_id err | The OLT does not recognise this module's serial number.
stage reg.loid err | 2: The OLT refused this module's LOID.
stage reg.password err | The OLT refused this module's registration password.
stage reg.disabled err | The OLT has disabled this module.
stage reg.ranging err | The OLT started to register this module but did not finish.
stage reg.flap warn(atO5)/err | The connection to the OLT keeps dropping and coming back.
stage reg.reset_loop warn(atO5)/err | The OLT accepts this module, then keeps restarting its set-up.
stage reg.lost warn | The module briefly lost the OLT's signal and is reconnecting.
stage reg.unknown unknown | The module cannot tell whether the OLT accepted it, because one of its status programs is not running.
stage omci.ok ok | The OLT is communicating with this module.
stage omci.wait_reg wait | The OLT sends the configuration once the module is registered.
stage omci.in_progress wait | The operator is setting up this module.
stage omci.silent err | The module is registered, but the OLT sends it no configuration.
stage omci.stalled err | The OLT read this module's identity and then stopped.
stage omci.errors warn | The OLT requested some things this module could not do.
stage omci.unknown unknown | The module cannot tell what the OLT sends, because one of its status programs is not running.
stage svc.ok ok | The OLT provisioned an internet service on this module.
stage svc.wait_omci wait | The internet service is set up after the OLT has sent its configuration.
stage svc.owner_off warn | Every service the OLT set up is turned off in the module's settings, so none reaches the router.
stage svc.none err | The operator has not set up an internet service on this module yet.
stage svc.not_delivered err | The OLT set up its services, but none of them reaches the router.
stage svc.partial warn | Some of the services the OLT set up do not reach the router.
stage svc.settings warn | The service is set up, but the module's own settings need attention.
stage svc.unclear warn | The OLT set up a service, but the module cannot tell yet whether it reaches the router.
stage svc.unknown unknown | The module cannot tell which services the OLT provisioned, because the service overview is not available.
stage traffic.ok ok | Traffic passes in both directions.
stage traffic.wait_service wait | Traffic can flow once the service is set up.
stage traffic.none err | No traffic passes yet.
stage traffic.down_only warn | Traffic arrives from the OLT, but nothing from the router is sent.
stage traffic.up_only warn | The router sends traffic, but nothing comes back from the OLT.
stage traffic.unknown unknown | no-sampler: The module cannot count the traffic, because its traffic counter is not running.
finding id.serial err registered | The OLT does not recognise this module's serial number. | ask nSerial · 2 · needs_info · fix.enter_serial · effect reboot
finding reg.power_stepping warn registered | The OLT may not receive this module at the power it requested. | uci sn_power_cycling=1 · 2 · launch_power · fix.sn_power_cycling · live · counts_attempts false; none when on
finding id.loid err registered | 2: The OLT does not recognise this module's LOID. | 2: ask omci_loid · 2 · needs_info · fix.enter_loid · reregister — 3: ask omci_lpwd · fix.enter_loid_password · reregister — 4: none
finding id.password err registered | The OLT rejected the registration password. | ask ploam_password · 2 · needs_info · fix.enter_password · reboot
finding id.olt_checks_identity err omci | The OLT probably accepts only the make and model of the operator's own device. | ask persona — the model, judged by THE option validator; not typed: needs-values. The fix writes gpon.onu.persona — as a journal trial — and nothing else of the identity: every value the OLT reads is the model's, or the owner's own from ONU Configuration — its one editor, so no undo record of the assistant can put an older value back over one saved there; a value given for any other option is not read · 2 · needs_info · fix.choose_model · reregister
finding id.not_applied warn omci | The OLT received a different identity than the configured one. | none
finding me.unknown_class warn omci | (other:) The module answered "unknown item" to a request of the OLT. | none
finding reg.deact_omcc err registered | The OLT switches this module off again and again shortly after it registers. | uci omcc_version=128, a journal trial · 2 · reconnects · fix.set_omcc · reregister
finding reg.deact_loop err registered | The OLT switches this module off again and again shortly after it registers. | none
finding me.unknown_instance warn omci | The OLT expects the Ethernet port in a different place on this module. | uci pon_slot=N, a journal trial · 2 · reconnects · fix.set_slot · reregister
finding me.ip_hosts info omci | The OLT provisions more internet connections than this module provides. | uci ip_hosts=N, a journal trial · 2 · reconnects · fix.set_ip_hosts · reregister
finding me.uni_type warn service | The OLT expects a different kind of port on this module. | uci uni_type, a journal trial · 2 · reconnects · fix.set_uni_type · reregister
finding omci.reset_loop warn omci | The OLT keeps restarting this module's set-up because it rejects one of its answers. | none
finding omci.other_refused info omci | (harmless:) The module refused %d request(s) the services do not use. | none
finding id.host_serial info registered | The router wrote a serial number into the module that the module cannot use. | none
finding us.header_clip info registered | The OLT requested a longer upstream burst preamble than this module sends. | none
finding ploam.alloc_reorder info registered | The OLT re-registered this module and set up its upstream channels in a different order. | none
finding reg.ranging_loop info registered | The OLT keeps starting this module's registration without completing it. | none
finding mgmt.vlan_local info service | The management VLAN stays on the module. | none
finding svc.not_delivered_one warn service | A service the OLT set up does not reach the router. | none
finding svc.pbit_gap warn service | The OLT assigned no upstream channel for this service's priority. | uci gpon.onu.tvlan = the pairs in force with R:V@P · 1 · olt_sees · fix.remark_priority · live · trial: true. None when the router sends it untagged, no priority has a channel, vid is null or the pairs would pass 16
finding svc.conflict by owner | olt: The OLT set up a VLAN rule that the module cannot place exactly as sent. | none
finding svc.vlans_passed info service | The operator's VLAN(s) %s reach(es) the router tagged, as they are. | none
finding svc.absent_uni_duplicate info service | The OLT also set up a service / %d services for an Ethernet port this module does not have. | none
finding svc.same_vlan info service | The OLT also set up a service / %d services for another port of its device, with a VLAN / VLANs the router already gets. | none
finding svc.owner_off_one info service | A service the OLT set up is turned off in the module's settings. | none
finding mc.tv_off info service | TV is turned off in the module's settings. | none
finding mc.tv info, service | a multicast service the map calls delivered yes — STRUCTURAL: its set-up can reach the router — whose frames have NOT been seen reaching it. | none
finding mgmt.not_delivered warn service | The configured management VLAN does not reach the module. | none
finding omcid.not_answering warn omci | The GPON service does not answer. | none
finding omcid.persona info omci | The module presents itself to the OLT as %s. | none
finding omcid.accepted info omci | The module keeps %d setting(s) of the OLT as sent. | none
finding omcid.refused warn omci | The module could not carry out %d request(s) from the OLT. | none
finding id.persona_unusable warn omci | The module cannot answer as a %s. | none
finding router.advice info service | The router needs settings of its own on this line. | none
finding fw.boot_settings warn/err - | copy_bad (warn): Only one good copy of the boot settings is left | none
finding fw.push_blocked info omci | The operator tried to install its own software on this module. | none
finding fw.guard_off warn omci | Firmware protection is switched off. | uci olt_fw_guard=1 · 0 · safe · fix.guard_on · live
finding olt.remote_control warn omci | The OLT tried to take remote control of this module. | none
evidence ev.deactivations - | The OLT switched the module off %d times in the last 10 minutes, each time after it had registered.
evidence ev.omcc_version - | The module reports protocol version %d to a Huawei OLT while presenting itself as a Huawei device.
evidence ev.auto_tried - | The module already tried protocol version 128 by itself on this line: the OLT kept switching it off then too.
evidence ev.sn_no_id - | The module sent its serial number, but the OLT never assigned it its number on the fibre (ONU-ID).
evidence ev.loid_verdict - | The OLT checked the LOID and reported it as unknown.
evidence ev.password_then_stop - | The OLT requested the password, then deregistered the module immediately after the response.
evidence ev.stall - | The OLT stopped sending configuration and has been silent for over a minute.
evidence ev.identity_reads - | Just before it stopped, it read this module's make, model and software version.
evidence ev.no_recording - | No recording of the messages is available, so this is a likely cause, not a certain one.
evidence ev.identity_sent - | The OLT read "%s", and the module presents "%s".
evidence ev.unknown_me - | The module answered "unknown item" %d time(s).
evidence ev.reset_loop - | The OLT restarted the set-up %d times in the last %d minutes.
evidence ev.reset_trigger - | It came right before %d of the recorded restarts.
evidence ev.reset_resent - | The OLT sent that request %d times before giving up.
evidence ev.unknown_instance - | The module answered "unknown port" to requests for slot %d.
evidence ev.ip_hosts - | The module answered "unknown" to %d requests for another internet connection.
evidence ev.veip_pointer - | The module refused VLAN settings for a virtual port in slot %d (no such port here).
evidence ev.veip_pointer_stored - | The module stored the VLAN settings for a virtual port in slot %d.
evidence ev.unknown_instance_stored - | The module stored the settings for a port in slot %d.
evidence ev.services_lost - | %d service(s) the OLT set up there do(es) not reach the router.
evidence ev.other_refused - | one refused class by its item NUMBER (not its G.988 name — jargon) and a plain kind, counted reads vs set-ups: A performance-monitoring counter (item %d) / Item %d / An item this module uses for something else (item %d): the module refused %d read(s) [and %d set-up request(s)].
evidence ev.host_serial - | The serial number the router wrote is not 4 characters followed by 8 hex digits.
evidence ev.ranging_loop - | Registration started and stopped %d times in the last %d seconds.
evidence ev.header_clip - | The OLT requested a %d-bit upstream burst preamble; the limit is 1024.
evidence ev.alloc_reorder - | The OLT re-sent %d upstream channels in a new order after a reconnection.
evidence ev.uni_pointer - | The OLT set up its service on a virtual port (as a router-type device has).
evidence ev.service_traffic - | Traffic passes both ways on this service (%d kbit/s down, %d up).
evidence ev.service_map - | Its data travels on %d channel(s) from the OLT.
evidence ev.guard_blocked - | <kind text> — [N times, last ]<age>.
evidence ev.omcid_no_answer - | The GPON service gave no answer within 1.5 seconds.
evidence ev.guard_setting - | The protection setting is off.
evidence ev.mgmt_local - | A management VLAN is set, so the module keeps it and does not pass it to the LAN.
evidence ev.remote_control - | "The OLT tried to <X>[ (N times)]." X: run commands on this module (ONU remote debug, ME 158) · reset this module to factory defaults (ME 245, on HSGQ equipment) · open a command line on this module (Huawei's transparent channel, ME 65437) · reach a remote-control entry (ME <class>).
label fix.enter_serial - | Enter the serial number of the operator's device
label fix.sn_power_cycling - | Try full and lower power in turn
label fix.enter_loid - | Enter the LOID
label fix.enter_loid_password - | Enter the LOID password
label fix.enter_password - | Enter the registration password
label fix.choose_model - | Choose the model of the operator's device
label fix.set_slot - | Number the port as slot %d
label fix.set_ip_hosts - | Offer %d connections
label fix.set_uni_type - | Switch to the virtual port type (VEIP) / Switch to the Ethernet port type (PPTP)
label fix.set_omcc - | Report protocol version %d
label fix.rescue - | the setting's own title (gpon_keys.h label)
label fix.guard_on - | Switch the protection back on
label fix.remark_priority - | Send the upload with priority %d
label fix.none - | (no button)
risk safe 0 | Safe (only this module)
risk needs_info 2,kindask | Needs a value to be entered
risk reconnects 2,kinduci | Visible to the OLT — the module re-registers
risk launch_power 2,namedbythefix(reg.power_stepping) | Visible to the OLT — the module's launch power changes
risk olt_sees 1,namedbythefix | Visible to the OLT — tried first, undone if the line goes down
risk untested any:thefixsetsalast-resortsettingtheregistrymarksuntestedANDnamesnoriskofitsown(itwouldbesafe);afixwithitsownriskkeepsit,fix.untestedtruebesideit | Not yet tried on a line
result applied ok=yes | the fix is in place (committed and announced)
result undone ok=yes | restored exactly
result unchanged ok=yes | an ask fix whose EVERY value equals the one the unit holds (a serial number entered again; the PLOAM password compared in the unit's notation): nothing is written, recorded or counted as an attempt (nothing reaches the OLT) — changes [], effect null. Also when that ask is applied already (it stays applied; its undo is unchanged); a value that differs while it is applied is still already-applied
result nothing ok=yes | omci_assist auto (the module's own repair,) found no repair to make: no line that qualifies, the owner's own setting in place, or its one try for this line state already made; nothing is written, recorded or counted
result bad-id ok=no | not a finding id (a–z 0–9 _ . -, at most 44)
result busy ok=no | another assistant action holds the lock
result unknown-id ok=no | no current finding has this id
result no-fix ok=no | the finding has nothing to apply
result needs-values ok=no | an ask fix without a value for each field (ask lists them)
result bad-value ok=no | a value the module's option validator refuses — the ONE registry (config_onu key_check, gpon_keys.c gk_check), which LuCI's fields read too (option names it, error is its reason); also the persona of fix.choose_model that is not a device of the installed library
result already-applied ok=no | undo first (an identity fix: while its trial is open)
result experiment-open ok=no | an identity fix: another trial is open in the journal (the agent API's, or another fix's): close it first — the journal's reason in error
result no-trials ok=no | an identity fix: the journal (package omci-utils-ng-assist) is not installed; nothing was changed
result trial-failed ok=no | an identity fix: the journal refused or failed for another reason (its own error); nothing was changed
result keys-unreadable ok=no | the option table (config_onu keys) could not be read, so whether the fix writes an identity value cannot be told: nothing was changed
result attempt-limit ok=no | a tier-2 fix needs the owner's confirmation (i_understand) under the attempt rule, limit says which part: refused — 2 re-registrations within 24 h whose 10-min window ended with no acceptance and at least one real rejection (a Deactivate_ONU-ID / Disable_Serial_Number after our Password, the LOID verdict 2-4, or O7 — not being admitted yet is no rejection); accepted — 4 re-registrations within 24 h that were not refused (an O5 held 60 s with the OLT's OMCI at any point of the window, also after rejections; not judged yet; or neither); cooldown — the previous re-registration's outcome is not known yet and it is less than 10 min old (retry_in_s: the seconds left). attempts_24h = all of them
result write-failed ok=no | a file could not be written; nothing is left half-done
result not-applied ok=no | undo of a fix that is not applied
result changed-since ok=no | undo refused: the user changed an option since (options); force restores anyway
result bad-fix ok=no | a defect in the assistant itself
result internal ok=no | a defect in the assistant itself (also: the option validator could not run)
result bad-key ok=no | not a setting name (CFG.SEC.OPT or iop:0xNN)
result unknown-setting ok=no | not a last-resort setting the module lists now (a row a finding proposes is listed only while it does)
result no-model ok=no | an IOP bit: no model or custom profile is in force, the GPON service does not run, or the profile in force cannot be read as a profile document; nothing was changed
refusal identity harmless=yes | The OLT requested this module's identity, and the module refused.
refusal no_port harmless=yes | The module refused a filter for a port its services do not use.
refusal vendor_probe harmless=yes | The module refused a query for an item of the OLT maker's own devices.
refusal uni_probe harmless=yes | The module refused a query for a port its services do not use in its current port mode.
refusal pm harmless=yes | The module refused a performance counter the services do not use.
refusal maker_refuses harmless=yes | The device this module answers as does not have this item either, so this has no effect.
refusal outside harmless=yes | The OLT requested something that is not part of its services on this module.
refusal other harmless=no | The module refused this request.

[diagnose] symptom -> what to read -> what it means (analysis order: light, registration, OMCI, services, traffic)
L: sym symptom | read (commands) | meaning / next
sym no light, weak light | state (pon.los, pon.rx_dbm); get doc:monitor; get doc:sfp_i2c (ddm); inspect -- logread -e 'Low received' | los true / rx_dbm < -27: fibre, connector, splitter; > -8: too strong (attenuator). omcid logs the receiver's reading (the optic driver's raw units) at each raise / clear of the low-receive-power alarm it reports to the OLT, then each second while raised (at most 30). Assistant: light.*
sym internet dropped (now or hours ago) | get doc:drops first (records[]: every O5 exit / host-link drop of this boot, the newest 4, 60 s before to 120 s after; mono_ms + UTC wall); then state (pon.o5_losses, since_s), events --kinds ploam,ploam_msg,alarm,link --since BOOT8.T_MS.0 (T a minute before; each event has its wall time) and live --from-ms T (traffic, light, alarms by the minute) | a Deactivate_ONU-ID to our onu_id right before the exit and no alarm = the OLT deactivated the module; Assign_ONU-ID target=other in the same seconds = it re-ranged other ONUs too (OLT / PON side; neighbour=A, B …: which other module, by a name of this boot); LOS / rx_power_low first = light lost (the line); no record and O5 steady while traffic falls = beyond the PON (the router or the operator's network)
sym stuck O1-O2 | events --kinds ploam | light but no OLT answer: wrong port / no OLT laser; reg.o1o2
sym stuck O3, no ONU-ID | get uci:gpon.onu, get env:nSerial; events --kinds ploam,ploam_msg | the OLT does not know the serial: gpon.onu.nSerial = the operator's device's; reg.no_id / id.serial
sym Deactivate after password | events --kinds ploam_msg (Request_Password then Deactivate_ONU-ID / Disable_Serial_Number) | wrong PLOAM password (gpon.onu.ploam_password, ploam_password_fmt); id.password
sym LOID refused | get doc:olt_requests (logical_id_check); inspect -- omci_assist --json | gpon.onu.omci_loid / omci_lpwd; id.loid
sym O5 <-> O6/O2 cycling | events --kinds ploam,ploam_msg,alarm; state pon.o5_losses; live (light, errors by the minute) | light level and alarms first, then identity; reg.flap
sym O7 | events --kinds ploam,ploam_msg | the OLT disabled the serial: reg.disabled
sym MIB-reset loop (>= 3 OLT MIB resets in 10 min) | events --kinds mib_reset,refused; get doc:olt_asked (after.reset); trace | omci.reset_loop names what the OLT checks after its last write (trigger, check[]); the identity reads before every reset open any set-up
sym OMCI stops after identity reads (ONU-G 256, ONU2-G 257, software image 7) | trace --last 50 | the OLT rejects the identity: gpon.onu.vendor_id / equipment_id / ont_version / omcid_version of the operator's device; id.olt_checks_identity
sym what the OLT sees of the module, which ONT it answers as | get profile:; get doc:library; inspect -- profile export | name null = no stock ONT in force (the serial maker's family answers alone); base.by owner|identity = who chose it; base.identity_match false = the base is not the device the configured vendor / equipment ID name: the OLT may refuse the module; evidence.match provisional = unproven on a line; cells[] in_force.from module = the module's own value reaches the OLT, same false = the owner's value replaces the model's; doc:owner changes[] state refused|unused = an owner's value not in force (why). Another base, or one value: help profile
sym refused answers | get doc:olt_asked; events --kinds refused; get doc:omci_stats | result 4 unknown ME / 5 unknown instance the OLT received: the profile in force answers so (doc:persona persona.facts[] refusals / known_classes, the row unsupported in force refuse), or a full store; other requests are answered done or as present and listed in doc:persona persona.accepted[] (result = what omcid would have answered, never sent). Layout (pon_slot, uni_type, ip_hosts) matters only where a stored request costs a service: assistant me.unknown_instance, me.uni_type
sym what did the OLT ask, how was it answered | get doc:olt_asked | asked[]: answer + why per class/action; after.retried / after.reset = what the OLT insists on; expects[]: attributes it reads / writes
sym services set up, no traffic | state services.list (per service: delivered, why, its VLAN pairs and GEM ports); get doc:service_map (purpose, decision, reason, router, delivery, the filters); get me:171 (ext VLAN); inspect -- vlan_hw; inspect -- qos_hw | a service not delivered: its reason / why (owner_off = the owner turned it off on purpose: a tvlan pair x:V, not a fault); the router expects another VLAN: the delivery choice below; local.untag / local.tvlan placed false or local.refused[]: an owner setting that cannot be applied (its reason code / why); svc.*
sym a service on a second bridge is not delivered (the OLT set up two ports of its ONT model) | get doc:service_map (services[].reason, why; router_point.plan) | the router's port is in ONE bridge (router_point): reason same_vlan = the router gets that VLAN once, from the service `why` names (no action needed when both lead to the same network); other_bridge = a VLAN the router's bridge does not carry: it does not reach the router, and no setting joins the second bridge; needs_uni / no_router_point = the router has no port at all
sym a service reaches the router the wrong way (tagged / untagged / another VLAN) | get doc:service_map (services[].delivery: choice tagged|untagged|vlan|stacked|nested|wrapped|any|mixed|none, by engine|owner, olt_vid, outer; router.vid — null on a broadcast that reaches the router on several VLANs: its ds pairs) | the owner's choice per service (LuCI GPON > Connection, the service's Change...) is two existing options keyed on delivery.olt_vid = V: untagged = try uci:gpon.onu.uvlan=V · tagged as the operator sends it = a pair V:V in uci:gpon.onu.tvlan · router VLAN R = a pair R:V · the router's VLAN R (1-4094, not V) carried INSIDE V (the operator expects [V, R], the router cannot tag twice) = a pair R:V.R (choice nested; refused beside another pair or uvlan of V, or when R is another pair's router VLAN) · the router's untagged frames carried as [V, R] (R 1-4094; a router port without VLANs) = a pair u:V.R (choice wrapped, router.vid untagged, R = stacked[0].inner; one per router port: refused beside uvlan or another u: pair, or another pair of V) · automatic (as the OLT set up the router's port) = neither names V (remove V's pair; clear uvlan if it is V) · not delivered = a pair x:V (choice none, reason owner_off; refused beside a pair or uvlan that delivers V, local.refused[]; placed false + per_gem_rule = the OLT rewrites V per GEM port before the router's port, so the module cannot cut it there). Keep the other tvlan pairs; uvlan names ONE service; R must not carry another service (router.vid, a pair's router side). olt_vid null = not choosable. Effect live (omcid recompiles, no re-registration); the trial's verdict watches the router's DHCP / PPPoE requests (service_check)
sym a VLAN ends at the module, not the router (voice, management) | get doc:service_map (services[].ip_host, reason module_ip_host) | a VLAN the OLT ends at the module's own IP host also goes to the router, unless ip_host.kept: mgmt_vlan (the owner's gpon.onu.mgmt_vlan keeps it: clear that to give it to the router), olt_address (the OLT configured the address itself: the operator reaches the module there), two_services, router_filter, other_bridge. needs_phone = the operator's SIP voice: no phone port on the module
sym TV does not play | get doc:tv (services[] the OLT's TV set-up, watching.groups[] the router's joins — tv false + not_tv link_local|protocol|outside_list = the router's own IPv6 / discovery groups or outside the OLT's list, not TV; watching.channels = HOW MANY held groups are TV channels (a number, not a list: the TV ones are the groups with tv true) —, traffic measured, igmp counts; the OLT's bandwidths there (imputed_bw, the monitor's cur_bw) are B/s, x 8 / 10^6 = Mbit/s; the measured traffic.rx_kbps is kbit/s) | present false = no TV set up; a channel but traffic.forwarded flat = stopped at the module; no channel = the router asked for none, or igmp.refused / rate_dropped; igmp.malformed_why says what the module could not take, igmp.failed_why the step a join stopped at, igmp.outside_table = joins outside the OLT's channel table (sent on, never opened to the router), igmp.own = its own frames (not a fault); the router expects TV on another VLAN or untagged: try uci:gpon.onu.mc_vlan=u|N; TV not wanted at the router: mc_vlan=x (doc:tv choosable.off says it can be put in force; the router's channel requests are then not passed on) (doc:service_map local.tv says whether it is in force; the trial is judged by TV reaching the router: keep a channel playing); TV reaches the module but the multicast GEM's bridge port discards it (doc:tv traffic): get file:/proc/driver/onu/gpe_shortfwdipv4mc = a row per joined IPv4 group (no row = the join made none); its fid is the TV VLAN's FID (get file:/proc/driver/onu/gpe_fidass) or 0 = VLAN-unaware, the mode while no ME 309 / 65531 holds a dynamic ACL row (and on ALCL, or iop_mask bit 0x01)
sym the router's double-tagged (two-VLAN) frames do not pass | get doc:service_map (double_tagged; services[].stacked[]) | double_tagged dropped = the OLT's rules at the router's port drop two-tag frames of VLANs no rule names, as the operator's own ONT does (not the module's choice); passed = they go on unchanged; services[].stacked[] = the two-tag forms that do pass (router_outer -> olt_outer, inner kept, tpid): the router sends one of those, or single-tagged per router / delivery
sym the router's untagged frames go nowhere / to the wrong service | get doc:service_map (untagged{source,olt_vid,why}) | never picked by the module: source olt = the OLT's own handling of the router's port (ME 171 rows, ME 78, or its VLAN filter: one admitting only VLAN V tagged drops untagged frames, as the operator's device does); none = nothing set there (frames cross unchanged); owner = uvlan. Fix: the router sends what the OLT expects (VLAN V tagged), or uvlan=V
sym several VLANs fighting / no IP on the management VLAN | inspect -- omci_assist --json; get me:134 (IP host); inspect -- mgmt_probe --json | gpon.onu.mgmt_vlan, ip_hosts; mgmt.*
sym slow upload | inspect -- us_grant during an upload; get file:/proc/driver/onu/gtc_alarm; inspect -- qos_hw before and after it (drops.up) | drops.up.total grows by a few hundred during a saturated upload = the upstream queue doing its work (the bottleneck), a steady growth while idle is not (live tmu.us_drop_ps: the rate); load capped (lost_allocs 0) = the OLT's grant, not the module; load refused = the module refused some of the OLT's grants (lost_allocs, allocations_lost climbing): the rate is NOT the OLT's cap — gtc_alarm start_offset_mode / start_offset_last_* say whether the start offset was changed; uci:gpon.onu.start_offset (auto changes it after 3 s of refused grants with burst-timing evidence; header / zero force it)
sym the router shows no link to the module until it is re-seated (often after the router restarts) | get file:/proc/driver/onu/host_lane (the router lane: poll, speed, an, in_sync, decision, counts since load); twice, a minute apart | an=off in_sync=yes decision=fallback = the module stopped auto-negotiating after 2.5 s without the router's pages and keeps a fixed link until the lane is dark 4.5 s or the port is set up again; a router that insists on negotiating then gets no link. fallback_resumes = times that fixed link came back at once after a loss (no new wait for pages; decision then reads pending ~2.5 s while they are re-checked). an_first_try = when the router's first page came since the port was set up: 0 none yet, N = at the Nth half-second poll after sync (an_first_look 1 = within 20 ms of sync, before poll N). sync_losses / rekicks / an_fallbacks growing = the lane drops and recovers. A loss of sync is confirmed before the router's link goes down: loss_gone_reread / loss_gone_<N>ms = over within N ms, absorbed (no outage); loss_down_1s / _10s / _longer = the link went down, by how long sync stayed away (loss_down_open 1 = still away); link = what the router is given, look confirming|down = a loss being judged / watched; rx_code_errors growing (8b/10b errors; rx_code_errors_full > 0 = a lower bound) = the electrical lane itself is poor (contacts, the cage, the router's port): the likely cause of the losses
sym the whole-fibre downstream figure is empty, or pon.sweep_state 2 | live (pon.sweep_state, pon.tree_ds_pm); get file:/proc/driver/onu/pon_load (totals since load; read twice, a minute apart) | sweep_mode 0 = off (uci:gpon.onu.pon_load_sweep); sweep_latched 1 = a safety check switched it off: sweep_last_trip 0x001 the line left O5 or changed state while it measured · 0x004 the GEM receiver's faults · 0x008 packet buffers · 0x010 receive errors · 0x040 this module's own traffic fell · 0x080 open too long · 0x100 / 0x400 the Port-ID filter did not answer / read back wrong · 0x200 changed from an interrupt; the kernel log says it in one line; sweep_trip_clauses, sweep_trip_before / _after / _limit (the first counted check's numbers), sweep_trip_bits, sweep_trip_foreign_frames / _bytes, sweep_own_trip_* = its evidence. Re-arm: switch the option off and on (or a restart) — only when the line is fine. While it runs: sweep_own_short / sweep_own_judged and each sweep_err_<x>_against / _judged near 0.5 = no harm (each judged slice compares its open window with a closed one just before; a trip needs 58 of the last 64). Held off, never a fault: sweep_line_changes (60 s each, sweep_hold_rejoin), sweep_hold_signal, sweep_drop_signal / sweep_drop_fec (bad signal, uncorrectable FEC), sweep_deferred, sweep_aborts, sweep_fsqm_not_ours, sweep_budget_ends (looks ended early because they let in enough: a busy neighbour; sweep_intake_max = the most one look let in, in buffer segments — the 0x008 check needs more than max(256, free / 8))
sym operator pushed firmware: its version unknown, its copy not kept, how to receive it | get doc:olt_requests (sw_download: outcome, image_format + first_bytes, version_source / version_why, kept_as, capture / capture_reason, path, stream, sink) | answered as the original ONT would and never installed (the firmware guard, gpon.onu.olt_fw_guard); outcome rejected = a push shorter than 64 bytes (version_why too_short), or (any other version_why) an unreadable image the OLT had activated before, sent again. Version unknown (version_source null; version_why says why): set uci:gpon.onu.olt_fw_version to the version the operator's own ONT reports. The RAM copy: kept_as ram|ram_and_stream = at sw_download.path until a reboot or the next push (copy it off: scp -O root@MODULE:PATH .); not kept = capture_reason (memory_admission: the image + 11,152 kB was more than the free memory at the push's start). Any size, as it arrives: the owner over ssh, ssh root@MODULE omng olt_image follow --wait > image.bin (rc 0 = whole, its own CRC = the OLT's; it waits for the next push, so never through inspect), or uci:gpon.onu.olt_image_sink (tcp / tftp / ftp: the module sends each push itself); a copy exists only of a push that starts after the reader; fw.*
sym the router still reads the board chip's old vendor fields, or a chip write failed | get doc:sfp_i2c (chip_write: supported / why_not, armed, state, reason, journal); get file:/proc/driver/sfp_i2c/stats (chip_wp, chip_write); inspect -- stick_id --json (eeprom.chip_valid, chip_cc_ok, user_set.chip_*: what the chip holds now); inspect -- logread -e 'EEPROM chip' | armed false = the switch is off: try uci:sfp_eeprom.default.chip_write=1 with the a0_* values (written at the commit; help keys.guide: what a revert does to the chip); reason wp_control = the write protect does not follow its pin: read the pads (io34, below); nak / unchanged = protected in a way the module cannot lift (no fix); bus_busy = tried again at the next start; journal pending = a write cut short, completed at the next start while armed; chip_cc_ok false with chip_valid true = a write cut short, still the chip. The write path's check: run -- sfp_i2c --chip-test (needs chip_write 1; one unused byte written, read back, put back; four steps and the stats lines)
sym a board's pin does not do its job (RX_LOS to the router, the chip's write protect, module-present, tx_fault) | get file:/sys/kernel/debug/pinctrl/pinctrl/pinconf-pins, .../pinmux-pins; get file:/sys/kernel/debug/gpio (help files) | a GPIO request switches its pad to GPIO: io5 = RX_LOS (mux 1 once its line is taken); io34 = the board chip's write protect (mux 0 = still SPI: chip_write wp_control); io32 = the serial console's TX (mux 0) unless the board takes it (G-010S-A module-present: mux 1); io45 = SLIC (mux 0) unless the board's tx_fault (Zyxel)
sym which flash chip, is the flash healthy (a chip shown without a name, a slot check's limits read as errors) | inspect -- flash_health --json; get doc:uboot_env; inspect -- slot_verify --slot running --no-ecc --json | flash_health part / jedec name the chip (mx25l128xx = a Macronix c22018 part: several models share the id; unknown = the kernel's door does not know it, sysfs_part may); err_latch p_err / e_err true = a program / erase failed; uboot_env state not ok = the flash does not take the boot loader settings: back up, no slot switch or resize; unreadable, or write_failed with one entry in copies[] = no restart either, the module may not start again; sfdp.quad_enable.set false on a GigaDevice or S25FL129P = the kernel never writes that bit and reads with two lines (not a fault). slot_verify cannot_prove[] (multi_bit_errors, weak_cells) = what the check cannot see, never a finding; errors[] are the findings
sym module rebooted | get doc:boot; inspect -- logread; get env:rebootcause; get file:/sys/fs/pstore/console-ramoops-0 (the previous boot's last kernel lines, kept across a reset; absent after a power cut; dmesg-ramoops-N after a crash) | monitor policy (gpon.onu.tryreboot ...) or watchdog
sym the web pages get slower over hours or answer 502 | run -- sh -c 'for p in rpcd ubusd; do ls /proc/$(pidof $p)/fd | wc -l; done' twice, ten minutes apart | both rising together = a page leaves bus connections open (at about 1000 every page stops): run -- /etc/init.d/rpcd restart frees them: the line is not touched, web logins end, and over HTTP this call's own answer is lost; steady = look at memory (next line)
sym memory short, a program missing or restarting | state memory.avail_kb; get proc: (every process: rss_kb, age_s, cmd); live --metrics mem. (the day by the minute); get service:NAME | a small age_s beside the uptime = it restarted (why: inspect -- logread -e NAME); the largest rss_kb holds the memory; avail_kb under 16416 = the logger deletes its history to give memory back; under 9104 = where a burst of work (LuCI pages, big reads at once) has ended in a watchdog reset: read less at a time
sym omcid down / crash loop | get service:omcid (procd's view); get proc:omcid (age_s); state omcid; inspect -- logread -e omcid | revert the last change; omcid.not_answering
rule reads that change the driver (alarm latches, queues) are changes, get refuses them: they steal an alarm from omcid. Avoid.
rule a report reader's guide (patterns seen on real lines): /usr/share/pon_watch/README.md sections 7 (order), 9 (patterns), 10 (assistant)

[issue] drafting a GitHub issue for the firmware's maintainers (omng agent issue)
L: k v
when a bug the module cannot fix (after the diagnosis and your trials), or a feature the user wants
first search the existing issues (the project's repository: the draft's repo) for the same symptom; add to one rather than filing a twin
symptom --symptom = the user's own words; do not put a serial, password, LOID, MAC or address in it
owner gh_issue (/usr/libexec/omci-ng/gh_issue) composes and posts — the issue (title, body, labels), the gist, the report rule, the repository (the firmware's own), the owner's sentence; this verb adds the agent's section and hands it the words
body the issue (body: public) = the user's words, firmware, board and the gist's link; the gist (secret) = README.md, details.json (--country --isp --ont --olt-maker), INDEX.txt, the report, and the agent's section as agent_draft.md (section: the module, line state, the OLT's vendor / equipment / version, the assistant's stages + finding codes, the Service Map (counts, services not delivered + why), every experiment of this boot + the last N (old -> new only for options that hold no identity), what is still wrong)
report a bug carries /tmp/pon_report.tgz only when the logger packed it WITHOUT personal data (report null + report_note otherwise: never a report with personal data on a public page); report.sha256 names the file: the logger re-packs every few minutes, the maintainer matches the two by the digest. The draft shows the last pack; --submit asks for a fresh one (--wait)
draft the default posts nothing: gh_issue's dry run — exactly what --submit would post — plus fallback.new_issue_url (GitHub's new-issue form, prefilled; fallback.paste = the text it could not hold, pasted where the issue says): with no internet the USER opens it and drags the report file in
post --submit --accept-one-way=github: the module posts it under the owner's GitHub login (parts .000... past 675 KB of report). Never the details in the issue text. One send at a time: busy = the owner's own send from LuCI runs, wait for it
door ask the owner every time (the refusal's sentence: gh_issue's own, the same LuCI shows); the flag is the owner's consent for that one issue. Without it: rc 3 needs-ack, nothing sent
login once per module, by the owner: LuCI GPON > PON Logger > Report to the project, or over ssh `/usr/libexec/omci-ng/gh_issue login start` (a code the owner enters at github.com/login/device), then `gh_issue login poll` at its interval until logged-in. not-logged-in = do that first; login-expired = GitHub refused the login (revoked): the module forgot it, log in again
offline unreachable (stage route|dns|connect|tls|cert|clock|timeout; missing route|dns|answer) = the module cannot reach GitHub (usually: no gateway on its LAN side): fall back to the draft's fallback.new_issue_url — the user opens it and attaches the file; LuCI's Report page builds the same (luci.gpon gh_send action fallback). A refusal after the gist was posted names it (gist.kept): the gist stays and a second --submit of the same words within the hour reuses it (never posted twice)
who the USER sends a draft by hand; you post only with --submit and the owner's go; the token stays in gh_issue's file (0600): no read verb returns it (get file: refuses it); never read it with run (a root shell: the owner's credential for every public repository of the account)

[http] the same API over HTTP (no ssh): login, call, methods, the error codes you meet
L: step | request
login | POST http://MODULE/ubus {"jsonrpc":"2.0","id":1,"method":"call","params":["00000000000000000000000000000000","session","login",{"username":"omci-agent","password":"PASSWORD"}]} ; PASSWORD = the 32-hex token in the user's copy-paste text (never ask for the root password); result[1].ubus_rpc_session = TOKEN
https the same calls over https:// (the module's own certificate: curl -k): nobody on the LAN reads the token
login.scope the omci-agent login reaches only the omci.agent methods below, no other object; it exists while agent access is on: switching off (or omci_agent.main.idle_off s with no call; default 86400) removes it and ends its sessions. A session ends after 300 s without a call (pass "timeout":S in the login for longer): log in again
login.fail a wrong password = result [6] (permission denied), no delay or lockout; ask the user for the current text (switching off and on makes a new token)
call | {"jsonrpc":"2.0","id":2,"method":"call","params":["TOKEN","omci.agent","METHOD",{"args":["WORD",...]}]} ; args = the command line's words after the verb; reply result[1] = the verb's --json object + rc
file | a profile export's text: try {"args":["profile:-"],"stdin":"TEXT"} (stdin: the try method's only, <= 480 KiB; the HTTP door carries at most about 64 KiB per request (uhttpd's limit); checked as try profile:FILE); firmware and packages: never over HTTP (ssh, or the owner in LuCI)
read | every read is a method: state events trace get history status help, and the read-only programs of help inspect through inspect {"args":["--","PROGRAM","ARG",...]} (e.g. ["--","omci_assist","--json"], ["--","logread","-e","omcid"]); never run for a read (run is a write: recorded, door-scanned)
example | curl -s http://MODULE/ubus -d '{"jsonrpc":"2.0","id":2,"method":"call","params":["TOKEN","omci.agent","state",{}]}'
bound | a reply is at most 512 KiB and a call 30 s: what a larger answer, a longer read or a longer write gets is help exit (json.http); keep events / trace --wait and inspect --timeout <= 25; a call never holds rpcd (it is deferred: other calls, LuCI's too, are served meanwhile); args: <= 64 strings, <= 4096 bytes each
off | API off: every method but help and status answers rc 5 code off
list | the JSON-RPC "list" method answers {} for this login (it is not granted object listing): the methods are the ones below
codes JSON-RPC error (no result): -32700 parse error (malformed JSON, or params not [TOKEN,OBJECT,METHOD,{ARGS}] — a missing TOKEN is this) · -32600 invalid request · -32601 method not found (the jsonrpc method: call / list only) · -32602 invalid parameters (the 4th param not an object) · -32000 object not found · -32002 access denied (a wrong or expired TOKEN, a method this login may not call, or a method that does not exist) · -32003 timed out
codes result [N] with no object (ubus status, before the API saw the call): 2 invalid argument (args not a list of strings, stdin not a string, stdin to a method other than try, or another parameter) · 3 method not found · 4 not found · 6 permission denied (login) · 7 timeout. result [0, {...}] = the API answered: read its ok / code / rc (help exit)
methods read (this login): help status state events trace live get history report inspect wait telemetry model_report
methods write (this login; they change the module or send from it): try confirm revert extend do run issue
method VERB params {args:[WORD...] (<= 64 strings)} (try also stdin?:TEXT: profile:-): runs omng agent VERB --json WORD... ; reply = its --json object + rc

[monitor] the read-only monitoring key (Home Assistant, Prometheus): switch, login, the one call, examples
L: k v
what a second HTTP login, user omci-monitor, for a monitoring tool: it may call ONE method, omci.monitor telemetry (read only, help verbs: telemetry); no write, no other object, no uci, no file; reachable from the router side only, like the rest of the API (help about: reach). There is no login-free endpoint
switch the owner's: LuCI PON Logger page, or ssh: omng agent monitor_key on (prints the key); off = the login, the key and its sessions removed; rotate = a new key (the old one stops at once); the same: uci set omci_agent.main.monitor=1 (0 = off); uci commit omci_agent; /etc/init.d/omci_agent reload. Independent of agent access (it works while that is off); never switched through the HTTP door: do not switch it on for the user, tell them how
key the login's password: 32 hex digits (omng agent monitor_key token over ssh; the LuCI page shows it)
login POST http://MODULE/ubus {"jsonrpc":"2.0","id":1,"method":"call","params":["00000000000000000000000000000000","session","login",{"username":"omci-monitor","password":"KEY","timeout":3600}]} -> result[1].ubus_rpc_session = SID; a session ends after "timeout" s with no call (default 300) and at a reboot: log in again when a call answers access denied (-32002)
call POST http://MODULE/ubus {"jsonrpc":"2.0","id":2,"method":"call","params":["SID","omci.monitor","telemetry",{}]} -> result[1] = the snapshot
curl S=$(curl -s http://MODULE/ubus -d '{"jsonrpc":"2.0","id":1,"method":"call","params":["00000000000000000000000000000000","session","login",{"username":"omci-monitor","password":"KEY"}]}' | sed -n 's/.*"ubus_rpc_session": *"\([0-9a-f]*\)".*/\1/p'); curl -s http://MODULE/ubus -d '{"jsonrpc":"2.0","id":2,"method":"call","params":["'"$S"'","omci.monitor","telemetry",{}]}'
homeassistant a REST sensor sends one fixed request and cannot log in first: use a command_line sensor whose command is the curl line (scan_interval 60), value_template "{{ value_json.result[1].optic.rx_dbm }}", json_attributes_path "$.result[1]", json_attributes [unit, pon, optic, link, errors, services, omcid, persona]; each counter of errors then a template sensor with state_class total_increasing (state "{{ (state_attr('sensor.gpon_receive_power', 'errors') or {}).get('bip') }}"); a REST sensor works with a SID logged in with "timeout":86400 and polled more often than that, until the module reboots
prometheus the module has no scrape endpoint: run the curl line on the Prometheus side (json_exporter, or a textfile-collector script); gauges: pon.state, optic.rx_dbm, optic.tx_dbm, optic.laser_temp_c, unit.die_temp_c, unit.uptime_s, services.delivered, minute.m.*; counters: errors.* (rate() / increase() handle the reset at a reboot)
version telemetry_version (3): members are added, never removed, and renamed only where a name stopped saying what it carries (3: persona.stack is persona.family); every change moves it. A member the module cannot read now is null, never absent
fields.unit revision (the firmware revision) · build_date (when it was built) · uptime_s (s since the MODULE booted: the kernel's clock, not a daemon's) · boot (8 hex digits: changes at every reboot) · die_temp_c (the SoC's own temperature, C, newest minute sample) · serial_vendor (the 4-letter vendor code of the GPON serial in use, e.g. HWTC; the rest of the serial is never given)
fields.pon state (0-7; 5 = registered: O5) state_name o5 previous since_s (s in this state) los (true = no light)
fields.optic rx_dbm tx_dbm (dBm) · temp_c (C) vcc_v (V) bias_ma (mA): the SFP EEPROM's readings, what the router reads too · laser_on · laser_temp_c (the laser's temperature as the optics driver reads it, C, newest minute sample; temp_c is the same sensor through the EEPROM's calibration)
fields.errors the downstream error counters as TOTALS since the module booted (the driver's own counters: the hardware's, extended past their wrap): bip (BIP-8 errors: bit errors in the downstream frames) · hec_corrected (GEM headers with a corrected error) · hec_uncorrected (GEM frames dropped for an uncorrectable header) · fec_corrected_bytes (bytes the FEC corrected) · fec_corrected_codewords (FEC codewords that had errors, all corrected) · fec_uncorrectable_codewords (FEC codewords with errors it could not correct: lost data); FEC counts only while the OLT sends FEC. boot = unit.boot; t_ms / wall / age_s = when the driver was last read (every 5 s)
errors.reset the totals never go down while boot stays the same; when boot changes (a reboot) they start again from 0. Never sum minute.m's gtc.*_ps rates into a counter: those are rates in thousandths per second, and a missed poll loses their errors
fields.link up speed_mbps (the router link) · minute = omci_ngd's newest minute sample: traffic (uni.rx_kbps, uni.tx_kbps, gem.N.*), error rates (gtc.bip_ps, gtc.fec_*: thousandths of an event per second), alarms, CPU, memory (help doc.live_slow)
fields.rest services provisioned internet delivered list[]; omcid mib_resets_olt reregistrations olt_vendor (the OLT's 4-letter vendor code) olt_version olt_equipment_id (as the OLT sent them; null until it does); persona device label chosen_by family (the OMCI software family in force)
never on this login: the GPON serial, the PLOAM password, the LOID pair, a MAC address, the calibration
poll once a minute is enough (minute is a one-minute sample; the error totals keep counting between polls); a call runs one short program on the module

[model] how well the module knows the ONT model in force (its fidelity), what it gathers by itself, and how the owner improves it
L: k v
why a model is the module's copy of the original ONT it replaces; the fidelity statement says how much of that ONT the copy holds, graded by EVIDENCE, never by coverage: a model can match every record of the original's upload and still be wrong where nothing was measured. There is no score
mark grade 3 (●●●) = measured on the original ONT (its upload and Get answers recorded) AND matched on a line · 2 (●●○) = a recording of its upload, or a firmware decode stating every value an OLT decides on (unchecked against a real unit) · 1 (●○○) = partly known. ✓ = runs on users' lines. Generated from the project's evidence, never by hand
statement persona.json (omng agent get doc:persona) persona.fidelity: null with no model; else the library's entry, compact keys: g = the grade (1-3, above) · l = line (none | runs | matched: an OLT sent the module the original's set-up) · s = source (recording | firmware | display | text | identity: the strongest source of what the OLT reads) · k / i / u = the values an OLT decides on that are known / inferred / unknown (upload and Get both counted) · z = bytes of the upload sent as zero because nothing fixes them · ua = CLASS.ATTRIBUTE of every unknown or inferred value · asks = at most 3 ask ids (what would settle the most) · asked_unknown (below)
asked_unknown what the module gathered BY ITSELF: of ua, those this line's OLT read — [{"attr":"263.5","reads":N}], N = its Gets, Get current data and Get next naming the attribute since omcid started. A Set or Create does not count (the OLT then writes its own value over the module's); nor does the upload (it carries every attribute). Empty = the unknowns did not matter here so far
report omng agent model_report --json (help verbs: model_report): the body of the "it works on my line" report, posted publicly: nothing personal in it — the OLT's maker code is, its version and equipment id are not (personal; --personal adds them, as a PON Logger report made with personal data does). ready.ok false = not yet worth sending (an hour in O5 and an internet service delivered); report model_works only then, else not_proven (a line the OLT keeps switching off lists services that last seconds)
send two report kinds, posted by gh_issue (the login and one-send-at-a-time of help issue): model_works = the model report above (labels model-works, model:DEVICE); model_data = the ORIGINAL ONT's session log, scrubbed on the module as a PON Logger report without personal data (a hit of this unit's serial, passwords, LOID or MAC refuses it), and/or a SEALED block (labels model-data, model:DEVICE). The OWNER sends both from LuCI's report form (GPON > ONT Profile "Help improve this model", or the PON Logger page), which shows the text first; the consent is the owner's tick for that one send. No agent verb posts them: show the owner the model report and point to the page
sealed a file the module cannot read goes encrypted to the project's public key: the public issue carries an unreadable block, first line MA5671A-SEALED-1. Off by default
asks persona.fidelity.asks names at most 3 asks; each ask = where (original: on the original ONT the owner replaced · module: on this module), the ONT family, the commands to run there, and its how-to page (doc: the page docs/improve-a-model/DOC in the project's repository). Tell the owner the ask and its page; the owner runs the commands on the ORIGINAL ONT, never you (it is not this module)
you read persona.fidelity and asked_unknown (get doc:persona) to tell the owner how far the model can be trusted; the services' verdicts (state) say whether it works here. A model that works on a line the project did not know is worth the model_works report: suggest it to the owner, with ready.ok true

[files] where things are on the module
L: path what
/etc/omci-ng/agent/open.json the open experiment: every change's OLD and NEW value in clear, state, deadline (flash)
/etc/omci-ng/agent/history.jsonl one line per closed experiment / action / command (no credential value; rotated at 16 KiB)
/etc/omci-ng/agent/old a confirmed experiment's record (revert EID restores it); oldest pruned past 32 KiB
/var/run/omci-ng/agent.json the experiment log as a status document (help doc.agent)
/usr/share/omci-ng/agent/GUIDE.md this reference
/etc/omci-ng/assistant.state the re-registration attempts of the last 24 h, shared with the Connection assistant
/usr/share/pon_watch/README.md how to read a logger report
/etc/config/omci_agent the API switch (main.enabled, OFF by default), main.idle_off (s with no call before it switches itself off; 0 never), main.revert_after, main.max_revert_after, main.monitor (the read-only monitoring key: 0 off, the default; help monitor)
/etc/omci_agent.token the HTTP login's token (0600; line 1): only while the API is on; never in a report, a log or a backup
/etc/omci_monitor.token the monitoring key (0600; line 1): only while main.monitor is 1 (help monitor)
/etc/config/rpcd section omci_agent: the HTTP login (user omci-agent, the token's crypt hash, ACL group omci-agent-token); section omci_monitor: the monitoring login (user omci-monitor, ACL group omci-monitor-token: read omci.monitor telemetry, nothing else)
/etc/config/gpon the GPON settings (help keys); not usable at a start = the PON line held down (doc:boot settings_held)
/etc/config/sfp_eeprom the EEPROM identity the router reads
/proc/driver/sfp_i2c/stats the EEPROM engine's counters, what answered the router's bus at start (host_a0, host_a2; host_hold = how often and how long a device held its clock then; host_a0_read = the module holds a copy of the board chip's A0h) and the chip write's lines chip_wp (the write protect as its pad reads) and chip_write (the driver's last write: state reason pages polls retries lost away at_us): get file:
/proc/driver/sfp_i2c/chip_a0 the driver's copy of the board chip's A0h (256 bytes, binary, its vendor serial included); /etc/omci-ng/chip_a0.original = that chip's first content, kept before its first write and never overwritten (what restores it); /etc/omci-ng/chip_a0.journal = only while a chip write is unfinished (completed at the next start while chip_write is 1). A report never holds any of the three
/sys/kernel/debug/pinctrl/pinctrl/ the SoC pads: pinconf-pins (pin N (ioN): mux M = its function; GPIO is mux 1, on io1-io3 also 0), pinmux-pins (who holds each), gpio-ranges; /sys/kernel/debug/gpio = every GPIO line in use (name, direction, level); a report's BUILD.txt holds all four
/var/run/omci-ng/ status documents (help docs) + omci.log (the OMCI recording: omng omci_trace)
/var/run/pon_watch.json the logger's state (pid, pack_seq, pack_up, pack_agent)
/tmp/pon_report.tgz the logger's report (omng agent report)
/usr/share/omci-ng/status_schema_v1.json the documents' schema (types, privacy classes)
/etc/mibs/ MIB templates omcid loads (gpon.onu.mib_file); a file added here is kept by an upgrade and a backup, an edit of a shipped one is not: give it a name of its own. A mib_file with no such file costs the template only: the automatic one runs, every other setting applies (doc:owner changes[] state refused)
/etc/omci-ng/unit_env.snapshot the boot loader settings as a backup carries them (private: credentials and calibration in clear). Keeps the last good calibration (goi_config) when the boot settings lost it, a replaced one as `# kept goi_config VALUE`; none is installed by itself. In no report

[terms] GPON / G.988 terms: O-states, PLOAM messages, OMCI actions and results, optic states
L: kind id name [meaning]
ostate 1 O1 initial: waiting for downstream sync
ostate 2 O2 standby: synced, waiting for Upstream_Overhead
ostate 3 O3 serial number: answering the OLT's serial-number requests, waiting for Assign_ONU-ID
ostate 4 O4 ranging: ONU-ID assigned, being ranged
ostate 5 O5 operation: registered; OMCI, services and traffic follow (help about, stages 3 to 5)
ostate 6 O6 intermittent loss (POPUP): downstream lost, waiting to resume
ostate 7 O7 emergency stop: the OLT disabled this ONU (Disable_Serial_Number)
ostate 0 O0 driver initial / unknown
ploam.down 1=Upstream_Overhead 2=Serial_Number_Mask 3=Assign_ONU-ID 4=Ranging_Time 5=Deactivate_ONU-ID 6=Disable_Serial_Number 7=Configure_VP/VC 8=Encrypted_Port-ID 9=Request_Password 10=Assign_Alloc-ID 11=No_Message 12=POPUP 13=Request_Key 14=Configure_Port-ID 15=Physical_Equipment_Error 16=Change_Power_Level 17=PST 18=BER_Interval 19=Key_Switching_Time 20=Extended_Burst_Length 21=PON-ID 22=Swift_POPUP 23=Ranging_Adjustment
ploam.up 1=Serial_Number_ONU 2=Password 3=Dying_Gasp 4=No_Message 5=Encryption_Key 6=Physical_Equipment_Error 7=PST 8=REI 9=Acknowledge
optic.state 0=boot 1=init 2=config 3=table_init 4=table_calc 5=nomode 6=reset 7=modechange 8=calibrate 9=run 10=measure 11=pll_error
omci.action 4=Create 6=Delete 8=Set 9=Get 11=Get_all_alarms 12=Get_all_alarms_next 13=MIB_upload 14=MIB_upload_next 15=MIB_reset 16=Alarm 17=Attribute_value_change 18=Test 19=Start_software_download 20=Download_section 21=End_software_download 22=Activate_software 23=Commit_software 24=Synchronize_time 25=Reboot 26=Get_next 27=Test_result 28=Get_current_data 29=Set_table
omci.result 0=success 1=processing_error 2=not_supported 3=parameter_error 4=unknown_ME 5=unknown_ME_instance 6=device_busy 7=instance_exists 9=attribute(s)_failed_or_unknown
term ONU/ONT the module; OLT the operator's head-end; ME managed entity (class.instance, attributes 1-16); MIB all MEs; GEM port = a traffic flow id; T-CONT = an upstream bandwidth container (Alloc-ID); OMCC version gpon.onu.omcc_version; VEIP virtual Ethernet port (router-type ONT, ME 329); PPTP physical Ethernet UNI (ME 11); LOID logical ONU id (+ password); PLOAM password (registration id / SLID)
see help me = every ME class name

[me] OMCI managed-entity class names (G.988) the recording decoder knows
L: class name
2 ONU data
5 Cardholder
6 Circuit pack
7 Software image
11 Physical path termination point Ethernet UNI
12 Physical path termination point CES UNI
14 Interworking VCC termination point
16 AAL5 profile
18 AAL5 performance monitoring history data
21 CES service profile
24 Ethernet performance monitoring history data
45 MAC bridge service profile
46 MAC bridge configuration data
47 MAC bridge port configuration data
48 MAC bridge port designation data
49 MAC bridge port filter table data
50 MAC bridge port bridge table data
51 MAC bridge performance monitoring history data
52 MAC bridge port performance monitoring history data
53 Physical path termination point POTS UNI
58 Voice service profile
62 VP performance monitoring history data
78 VLAN tagging operation configuration data
79 MAC bridge port filter pre-assign table
82 Physical path termination point video UNI
83 Physical path termination point LCT UNI
84 VLAN tagging filter data
89 Ethernet performance monitoring history data 2
90 Physical path termination point video ANI
98 Physical path termination point xDSL UNI part 1
99 Physical path termination point xDSL UNI part 2
100 xDSL line inventory and status data part 1
101 xDSL line inventory and status data part 2
102 xDSL channel downstream status data
103 xDSL channel upstream status data
105 xDSL line configuration profile part 2
106 xDSL line configuration profile part 3
107 xDSL channel configuration profile
108 xDSL subcarrier masking downstream profile
109 xDSL subcarrier masking upstream profile
110 xDSL PSD mask profile
111 xDSL downstream RFI bands profile
112 xDSL xTU-C performance monitoring history data
113 xDSL xTU-R performance monitoring history data
114 xDSL xTU-C channel performance monitoring history data
115 xDSL xTU-R channel performance monitoring history data
116 TC adaptor performance monitoring history data xDSL
130 IEEE 802.1p mapper service profile
131 OLT-G
133 ONU power shedding
134 IP host config data
135 IP host performance monitoring history data
136 TCP/UDP config data
137 Network address
138 VoIP config data
139 VoIP voice CTP
140 Call control performance monitoring history data
141 VoIP line status
142 VoIP media profile
143 RTP profile data
144 RTP performance monitoring history data
145 Network dial plan table
146 VoIP application service profile
147 VoIP feature access codes
148 Authentication security method
149 SIP config portal
150 SIP agent config data
151 SIP agent performance monitoring history data
152 SIP call initiation performance monitoring history data
153 SIP user data
154 MGC config portal
155 MGC config data
156 MGC performance monitoring history data
157 Large string
158 ONU remote debug
159 Equipment protection profile
160 Equipment extension package
162 Physical path termination point MoCA UNI
163 MoCA Ethernet performance monitoring history data
164 MoCA interface performance monitoring history data
165 VDSL2 line configuration extensions
168 VDSL2 line inventory and status data part 1
169 VDSL2 line inventory and status data part 2
170 VDSL2 line inventory and status data part 3
171 Extended VLAN tagging operation configuration data
240 Vendor-specific 240
241 Vendor-specific 241
242 Vendor-specific 242
243 Vendor-specific 243
244 Vendor-specific 244
245 Vendor-specific 245
246 Vendor-specific 246
247 Vendor-specific 247
248 Vendor-specific 248
249 Vendor-specific 249
250 Vendor-specific 250
251 Vendor-specific 251
252 Vendor-specific 252
253 Vendor-specific 253
254 Vendor-specific 254
255 Vendor-specific 255
256 ONU-G
257 ONU2-G
262 T-CONT
263 ANI-G
264 UNI-G
266 GEM interworking termination point
267 GEM port performance monitoring history data
268 GEM port network CTP
269 VP network CTP
272 GAL Ethernet profile
273 Threshold data 1
274 Threshold data 2
276 GAL Ethernet performance monitoring history data
277 Priority queue
278 Traffic scheduler
279 Protection data
280 Traffic descriptor
281 Multicast GEM interworking termination point
282 Pseudowire termination point
283 RTP pseudowire parameters
284 Pseudowire maintenance profile
285 Pseudowire performance monitoring history data
286 Ethernet flow termination point
287 OMCI
288 Managed entity
289 Attribute
290 Dot1X port extension package
291 Dot1X configuration profile
292 Dot1X performance monitoring history data
293 RADIUS performance monitoring history data
296 Ethernet performance monitoring history data 3
297 Port mapping package
298 Dot1 rate limiter
299 Dot1ag maintenance domain
300 Dot1ag maintenance association
301 Dot1ag default MD level
302 Dot1ag MEP
303 Dot1ag MEP status
304 Dot1ag MEP CCM database
305 Dot1ag CFM stack
306 Dot1ag chassis-management info
307 Octet string
308 General purpose buffer
309 Multicast operations profile
310 Multicast subscriber config info
311 Multicast subscriber monitor
312 FEC performance monitoring history data
313 RE ANI-G
314 Physical path termination point RE UNI
315 RE upstream amplifier
316 RE downstream amplifier
318 File transfer controller
321 Ethernet frame performance monitoring history data downstream
322 Ethernet frame performance monitoring history data upstream
323 VDSL2 line configuration extensions 2
324 xDSL impulse noise monitor performance monitoring history data
325 xDSL line inventory and status data part 5
328 RE common amplifier parameters
329 Virtual Ethernet interface point
332 Enhanced security control
333 MPLS pseudowire termination point
334 Ethernet frame extended PM
335 SNMP configuration data
336 ONU dynamic power management control
337 PW ATM configuration data
338 PW ATM performance monitoring history data
339 PW Ethernet configuration data
340 BBF TR-069 management server
341 GEM port network CTP performance monitoring history data
342 TCP/UDP performance monitoring history data
343 Energy consumption performance monitoring history data
344 XG-PON TC performance monitoring history data
345 XG-PON downstream management performance monitoring history data
346 XG-PON upstream management performance monitoring history data
347 IPv6 host config data
348 MAC bridge port ICMPv6 process pre-assign table
349 PoE control
400 Ethernet pseudowire parameters
406 EPON downstream performance monitoring configuration
407 SIP agent config data 2
408 xDSL xTU-C performance monitoring history data part 2
410 VDSL2 line configuration extensions 3
412 xDSL channel configuration profile part 2
413 xTU data gathering configuration
414 xDSL line inventory and status data part 8
415 VDSL2 line inventory and status data part 4
418 EFM bonding group
419 EFM bonding link
420 EFM bonding group performance monitoring history data
421 EFM bonding group performance monitoring history data part 2
422 EFM bonding link performance monitoring history data
423 EFM bonding port performance monitoring history data
424 EFM bonding port performance monitoring history data part 2
425 Ethernet frame extended PM 64-bit
427 Physical path termination point xDSL UNI part 3
432 FAST channel configuration profile
433 FAST data path configuration profile
434 FAST vectoring line configuration extensions
436 FAST line inventory and status data part 2
437 FAST xTU-C performance monitoring history data
438 FAST xTU-R performance monitoring history data
440 Time status message
441 ONU3-G
443 TWDM channel
444 TWDM channel PHY/LODS performance monitoring history data
445 TWDM channel XGEM performance monitoring history data
446 TWDM channel PLOAM performance monitoring history data part 1
447 TWDM channel PLOAM performance monitoring history data part 2
448 TWDM channel PLOAM performance monitoring history data part 3
449 TWDM channel tuning performance monitoring history data part 1
450 TWDM channel tuning performance monitoring history data part 2
451 TWDM channel tuning performance monitoring history data part 3
452 TWDM channel OMCI performance monitoring history data
453 Enhanced FEC performance monitoring history data
454 Enhanced TC performance monitoring history data
456 ONU manufacturing data
457 ONU time configuration
65282 ZTE extended multicast operations profile
65528 ONU loop detection
65529 Vendor-specific 65529
65530 LOID authentication
65531 Extended multicast operations profile

[doc.uboot_env] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/uboot_env.json | key uboot_env
state s v=ok|write_failed|copy_bad|unreadable m=write_failed = a setting was not stored; copy_bad = none lost
copies[].<crc_ok|active> b
identical b m=false after a write: no fault
held b m=automatic writes wait for the next start
<writes|failed> i
last o?
last.written b
last.resync b m=no value changed, a copy renewed
last.<error|copy|tries|erase_ms|at_s> i
last.by s

[doc.cred_change] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/cred_change.json | key cred_change
state s v=compared|no_previous|previous_unreadable|env_unreadable|no_salt m=no_previous = first boot, factory reset or an upgrade without kept settings: nothing to compare
saved b
<serial|ploam>.<set|was_set|changed> b?
ploam.source s?
ploam.vendor_default b? m=the PLOAM password is the factory default
<logical_id|logical_id_auth>.<set|was_set|changed> b?

[doc.monitor] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/monitor.json | key monitor
tick i m=tick phase 0-59
ploam.state i? v=0-7 m=PLOAM O-state now (5 = O5 working)
ploam.previous i? v=0-7
optic.los b? m=loss of signal (no light)
optic.rx_power_raw i? m=raw 1490 nm receive-power word from the driver (dBm: state pon.rx_dbm, doc.live m["optic.rx_nw"])
optic.tx_enable b?
optic.<tx_bias_raw|tx_mod_raw> i?
checks.<sigstatus|txstatus|cop_reboot> b
los.<edges|edges_window|window_s> i
los.restore s v=off|idle|armed|confirm
los.restore_address s m=the LCT address a restore of the defaults (gpon.onu.los_restore) leaves, in the env and network.lct
los.restore_netmask s m=the LCT netmask that restore leaves
tx_reenables i
tx_guard s v=off|tx_on|tx_unknown|hold_start|hold_deliberate|hold_unknown|wait_o7|wait_psm|wait_state|reenabling m=the TX check's last decision
kmsg o?
kmsg.<fsm_o5|ploam_lost|fifo_overflow> i
cop_errorcode i?
olt_vendor s m=OLT vendor id, 8 hex digits, empty until known
reboot.<trynum|waitnum> i
reboot.<env_reboottry|env_rebootcause> s?
lct_restarts i
lct_port_off b
<env_writes|env_failures> i
last_env_write s m=name[+]@second
spawns i
last_action s m=name@second

[doc.sfp_i2c] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/sfp_i2c.json | key sfp_i2c
a2_110 o?
a2_110.raw i
a2_110.<data_not_ready|rx_los|tx_fault|tx_disable_state> b
thresholds_zero b?
thresholds_restored o?
thresholds_restored.at_s i
thresholds_restored.stored b
thresholds o?
thresholds.flag_table_current b
thresholds.<temperature|vcc|tx_bias>.unit s
thresholds.<temperature|vcc|tx_bias>.<high_alarm|low_alarm|high_warning|low_warning>.raw i
thresholds.<temperature|vcc|tx_bias>.<high_alarm|low_alarm|high_warning|low_warning>.value n
thresholds.<tx_power|rx_power> ->sfp_thr_qp
identity o?
identity.<vendor|vendor_oui|part_number|revision|vendor_sn|date_code> s p
identity.gpon_sn s? s
identity.auth_mode i
identity_original o?
identity_original.<vendor|vendor_oui|part_number|revision|vendor_sn|date_code> s p
br_nominal o?
br_nominal.<value|stored> i
br_nominal.source s
br_nominal.host_link s?
enh_options o? m=A0h byte 93 (SFF-8472 enhanced options) as the router reads it now and as stored; null where A0h was not loaded (the board's own chip answers)
enh_options.<value|stored> i
enh_options.source s v=factory | override (sfp_eeprom.default.a0_enh_options)
tod o?
tod.<enabled|pps> b
dying_gasp o?
dying_gasp.a2 i
host_writes.<count|last_at> i
host_writes.last s
host_commands[].<byte|value|at> i
host_commands[].action s
env.<writes|refused|failures|last_at> i
env.last_key s
env.pending_save b
policy.allow_host_boot_env b
policy.save_min_gap_s i
write_protect.<enabled|more> b
write_protect.sdk_set b?
write_protect.ranges.<a0|a2> l?
write_protect.ranges.<a0|a2>[].<from|to|mask> i
write_protect.host_writes_refused i?
chip_write o?
chip_write.supported b m=the module can write the board's own chip; armed = sfp_eeprom.default.chip_write is 1
chip_write.why_not s? v=no_chip|second_device|engine|kernel m=engine = the module answers A0h itself; kernel = the driver has no write
chip_write.armed b
chip_write.state s? v=never|ok|refused|failed m=the driver's last write (refused: nothing was put on the bus)
chip_write.reason s? v=target|no_chip|second_device|engine|router_unlocked|in_progress|bus_busy|wp_control|not_ready|nak|unchanged|verify|unread|journal|pending|unreadable|env_read|env_absent|env_shape|env_differs|env_write|env_verify m=why the last write was refused or failed (null: none, or ok): target = the new content changes more than the six vendor fields, byte 12 and the checksums; no_chip / second_device / engine as why_not; router_unlocked = the router unlocked the EEPROM with its password; in_progress = another write ran; bus_busy = the router kept the bus busy (tried again at the next start); wp_control = the write protect did not follow its pin (the pad io34: /sys/kernel/debug/pinctrl/pinctrl/pinconf-pins); not_ready = the chip stopped answering mid-write; nak / unchanged = the chip is protected in a way the module cannot lift (it cannot be written); verify = it holds other values than written; unread = not read back (checked at the next start); the module's own stops before the driver (state refused): journal = the record before a write not saved, pending = an unfinished write could not be completed first, unreadable = the chip could not be read; on a board whose boot loader copies the chip from the U-Boot environment at every start (the Zyxel), nothing written because that copy (eeproma0_1/2): env_read = the env could not be read, env_absent = is missing, env_shape = is not two values of 128 hex digits, env_differs = differs from the chip in a byte the module may not change, env_write = could not be written, env_verify = did not read back as written; a newer driver's word passes through
chip_write.at i? u=s m=end of that write, on the updated_s clock
chip_write.<pages|retries|lost> i?
chip_write.away i? m=own thread held off mid-bit, counted as a loss
chip_write.journal s v=none|pending|bad m=pending: completed at the next start while armed; bad: damaged, moved aside, never used
status_period_s i
eeprom_addr[2] i m=I2C addresses A0h, A2h as the module answers now: the address = served; 128 + the address = not decided yet (the router has not read); 255 = off (another device answers)
eeprom_state[2] s m=A0h, A2h in words: served / not decided yet (the router has not read) / off (another device answers the router there)
processing b
ploam_state i v=0-7
ddm o?
ddm.raw[5] i m=raw DDM words: temperature vcc bias tx rx
ddm.<temp_c|vcc_v|bias_ma|tx_mw|rx_mw> n
<alarm_flags|warning_flags> i?
host_reads o?
host_reads.<a0|a2> o?
host_reads.<a0|a2>.drains i
host_reads.a0.<identity|vendor>.<present|drains_seen> i
host_reads.a0.<identity|vendor>.last_seen_s i?
host_reads.a2.<thresholds|ddm_status|upper>.<present|drains_seen> i
host_reads.a2.<thresholds|ddm_status|upper>.last_seen_s i?
vpe1 o?
vpe1.present b
vpe1.<busy_ticks|txn|count_hz|aways|away_peak|margin_min> i?
vpe1.consistent b?
vpe1.delta o?
vpe1.delta.<ms|busy_ticks|txn> i
vpe1.delta.busy_permille i? u=permille
engine o?
engine.kind s
engine.<tc|vpe> i
engine.shared b

[doc.omci_ngd] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/ngd.json | key omci_ngd
state.<last_pid|instances|olts|last_reset_s> i
state.resets i m=MIB resets seen (olts: OLT identity writes; instances: omcid starts; last_pid: the omcid followed)
olt.known b
olt.<hex|ascii> s p
olt.vendor_id s?
olt.<equipment_id|olt_version> s? p
trace.<present|enabled> b
trace.records i m=OMCI messages recorded since the recording began (enabled = gpon.onu.omci_record)
ubus.connected b m=the daemon's connection to omcid's events (connects, lost, timeouts, objects = omcid starts followed)
ubus.subscribed b
ubus.<connects|lost|timeouts|objects|removed|bad> i
ubus.events.<mib_reset|olt_identity> i

[doc.ngd_events] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/events.json | key ngd_events
onu.subscribed b
onu.<error|since_ms|mask|fifo_bytes> i?
onu.<events|malformed|unknown|overflows|overflow_reads> i
onu.by_id[22] i
optic.<subscribed|servo_active> b
optic.<error|since_ms|fifo_bytes|state|state_ms|laser_age_s|tx_disable_pin|mode|loop_mode|seed_ms|seed_error> i?
optic.<events|malformed|unknown|servo_ticks> i
optic.by_id[9] i
optic.<state_name|state_source> s?
optic.<tx_fault|tx_disable_wired|tx_fault_wired> b?
guard.<running|blocked> b
guard.<starts|suspends|suspended_ms|overflow_trips> i
daemon.<wakes|wake_last_ms|wake_max_ms|wake_max_phase_ms|wake_slow> i
daemon.<renders|writes>.<ngd|events> i
daemon.wake_max_phase s?
daemon.wake_max_at_ms i?
ploam_state.<current|previous> i? v=0-7
ploam_state.since_ms i?
gtc o? m=the last GTC status event (pee = physical equipment error from the OLT); null: none yet
gtc.<mono_ms|ploam_waiting|ploam_overflow|ds_state|ds_sf_state|onu_id|ds_delay|response_time> i
gtc.<ds_fec|us_fec|pee|start_offset> b
timeline[].<mono_ms|elapsed_ms> i
timeline[].state i v=0-7 m=PLOAM O-state
timeline[].previous i v=0-7
timeline[].source s v=initial|event
timeline[].driver_ms i m=the driver's raw 32-bit ms clock (jiffies x 4) when the state was set: Linux starts it 300 s before the boot, so in the first 300 s of uptime it reads 4294667296 + uptime ms, and it wraps; driver_mono_ms is the same moment on the monotonic clock
timeline[].driver_mono_ms i?
ploam[].<mono_ms|last_ms|count|id> i
ploam[].<dir|name|info> s
ploam[].onu_id i?
ploam[].secret b
ploam[].ident s? p
ploam[].credential o?
ploam[].credential.secret b
ploam[].credential.kind s
ploam[].credential.<hex|text> s s
ploam_kept[].<mono_ms|last_ms|count|id> i
ploam_kept[].<dir|name|info> s
ploam_kept[].onu_id i?
ploam_kept[].secret b
ploam_kept[].ident s? p
ploam_kept[].credential o?
ploam_kept[].credential.secret b
ploam_kept[].credential.kind s
ploam_kept[].credential.<hex|text> s s
alarms[].<mono_ms|code> i
alarms[].source s v=onu|optic
alarms[].kind s v=alarm|tx_fault|tx_disable_pin
alarms[].name s m=onu: signal_degrade signal_fail; optic: tx_p0_intraburst rogue_ont_p0 temperature_yellow temperature_red bias_overload tx_current_high tx_current_low rx_power_high rx_power_low loss_of_signal
alarms[].set b m=true raised, false cleared
link[].mono_ms i
link[].kind s v=link|lan_port_init|loop_detect|lan_tca|gpe_tca|bridge_tca|bridge_port_tca|gtc_tca|interval_end|gtc_status
link[].<port|index|old|new|speed|duplex> i?
optic_states[].<mono_ms|state> i
optic_states[].name s v=boot|init|config|table_init|table_calc|nomode|reset|modechange|calibrate|run|measure|pll_error
gaps o m=the windows in which a device's events were not read while this omci_ngd ran (none of them is counted by a ring's lost), newest first, the newest 8 (older ones: lost.gaps)
gaps[].device s v=onu|optic m=onu: the PLOAM states and messages, ONU alarms and link events; optic: the optic states and alarms
gaps[].cause s v=overflow|stall|unsubscribed m=overflow = the driver's overflow flag on a read (it counts no element): from the previous read through omci_ngd's own pause, open for the rest of the boot once the overflow cap gave the handle up; stall = the guardian suspended the handles while omci_ngd did not read; unsubscribed = the handle went down until the next subscription
gaps[].from_ms i
gaps[].to_ms i? m=null = still open: the device's events are not being read now
rx_dips o m=an observation, nothing changed: the received light more than 1.5 dB under its mean, at most one entry an hour, newest first, the newest 8 (older ones: lost.rx_dips)
rx_dips[].<mono_ms|rx_nw> i
rx_dips[].mean_nw i m=the linear mean of the minute samples of the 24 h before mono_ms that were in O5 with a reading and at least 3 min after the newest one that was not
rx_dips[].samples i m=the minute samples in mean_nw (30 at least)
lost.<timeline|ploam|alarms|link|optic_states|ploam_kept|gaps|rx_dips> i

[doc.live] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/live_now.json | key live
seq i
<ring|tier> s
<period_ms|inv_seq> i
cost.<max_us|mean_us|ticks> i
t[] i
m["cpu.<util_pm|util0_pm|util1_pm>"][] i? u=permille
m["cpu.load1_x100"][] i? u=0.01
m["cpu.<ctxt_hz|irq_hz>"][] i?
m["mem.<avail_kb|free_kb|cached_kb|shmem_kb>"][] i?
m["net.conntrack"][] i?
m["<pon|psm>.state"][] i?
m["pon.prev_state"][] i?
m["live.sample_us"][] i?
m["pon.<los|lol>"][] i?
m["optic.rx_nw"][] i? m=receive power; dBm = 10*log10(nW/1e6)
m["optic.<tx_nw|tx_on|bias_ua|mod_ua>"][] i?
m["optic.laser_c100"][] i? u=0.01C
m["soc.die_c100"][] i? u=0.01C
m["optic.vcc_mv"][] i?
m["uni.<link|duplex|rx_kbps|tx_kbps|rx_pps|tx_pps>"][] i?
m["irq.<gtc_ds_hz|gtc_us_hz|fsqm_hz|tmu_hz|link_hz|config_hz|pma_rx_hz|pma_tx_hz|timer_hz>"][] i?
m["gtc.<hec_corr_ps|hec_uncorr_ps|bip_ps|fec_corr_ps|fec_uncorr_ps|drop_ps>"][] i? u=0.001/s
m["gtc.eqd"][] i?
m["pe.busy_pm"][] i? u=permille
m["<pe|tse>.<0|1|2|3|4|5>.busy_pm"][] i? u=permille
m["pe.<pool_free|view_us>"][] i?
m["iqm.<q0_pps|q1_pps|q2_pps|q3_pps|q4_pps|q5_pps|q6_pps|q7_pps|q8_pps|occ>"][] i?
m["<iqm|tmu>.drop_ps"][] i? u=0.001/s
m["tmu.<occ|free_pdu>"][] i?
m["pe.health"][] i?
m["sce.<exc_lost_ps|discard_ps>"][] i? u=0.001/s
m["gem.<0|1|2|3|4|5|6|7|8|9|10|11|12|13|14|15>.<rx_kbps|tx_kbps>"][] i?
m["cpu.irq_pm"][] i? u=permille
m["uni.speed_mbps"][] i?
m["pon.us_grant_kbps"][] i?
m["pon.us_alloc_ps"][] i? u=0.001/s
m["irq.<gtc_ds|gtc_us|tmu|link|config>.max_us"][] i?
m["irq.<gtc_ds|gtc_us|tmu|link|config>.cpu_pm"][] i? u=permille
m["fsqm.<peak_used|min_free|pool|peak_state|t4u_irqs>"][] i?
m["alarm.any"][] i? m=1 = any field of the driver's GTC alarm view is 1 (latched fields included)
m["alarm.<sig_fail|sig_degrade|loss_of_signal|gtc_lof|gtc_lsf|ploam_rx_error|ploam_rx_buffer_error|plen_warning|plen_error|ploam_dis|ploam_dact|ploam_mis|ploam_mem|ploam_suf|sets|latch_resets>"][] i?
m["alarm.<gem_lof|gem_stv|ploam_tx_buffer_error|counter_overflow>"][] i? m=1 = the hardware latched this event since its last acknowledge (no current state exists for it; only `onu gtcag` acknowledges, so an event at boot stays 1); not a live alarm, not reported to the OLT
m["alarm.loss_of_allocation"][] i? m=1 = a BW-map check latched since its last acknowledge (the whole latch word read as one); not a live alarm
m["alarm.<sig_fail|sig_degrade|loss_of_signal|gem_stv|gtc_lof|gtc_lsf|ploam_rx_error|ploam_rx_buffer_error|ploam_tx_buffer_error|counter_overflow|plen_warning|plen_error|loss_of_allocation>.sets"][] i?
m["alarm.gem_lof.sets"][] i? m=times loss of GEM delineation was latched since the GTC started (acknowledges + the open latch); a change between two samples = a new event
m["pon.tree_us_pm"][] i? u=permille m=how far into the 125-us upstream frame the OLT's allocations to ALL ONUs on this fibre tree reached, in the busiest frame of the driver's last finished period (it keeps one per reset, about once a second); what the OLT hands out, not traffic (idle-filled grants count); null out of O5, before the driver's first reset, or while its reset has stopped (power saving)
m["pon.tree_us_max_pm"][] i? u=permille m=the highest pon.tree_us_pm of the last 60 s (in live_slow: the minute's highest) - the figure to quote; read it with pon.tree_us_class
m["pon.tree_us_class"][] i? v=0-2 m=what the figure can say on this OLT: 0 = not known yet (fewer than 2 values over 30 s), 1 = varies (the OLT allocates on demand: the figure follows the tree's upstream demand), 2 = pinned (this OLT hands out the whole upstream frame every second whatever the load: no load figure exists here - never report it as a full or busy tree); one value below 990 permille makes it 1 for the rest of the O5 session; null out of O5
m["pon.tree_us_mean_pm"][] i? u=permille m=the mean of the driver's short upstream samples since the previous sample (about 8 a second; in live_slow: the minute's mean): how far into the 125-us upstream frame the OLT's allocations to ALL ONUs on this fibre reached - the typical figure beside pon.tree_us_max_pm's busiest one; what the OLT hands out, not traffic (idle-filled grants count); null while pon.tree_us_class is 2, when no sample was taken (out of O5, power saving), or with a driver that has no shared-fibre view
m["pon.own_ds_kbps"][] i? m=this module's own downstream: every GEM frame the OLT sent it (payload + its 5-byte header) less the shared multicast (pon.mc_ds_kbps) - about, the two are counted at two places; null for the first read, after a counter reset, or with a driver that has no shared-fibre view
m["pon.mc_ds_kbps"][] i? m=the shared TV multicast this module receives: everything the OLT sends on its multicast port, i.e. every channel any home on this fibre is watching there, not only this home's; null for one sample after the set of multicast ports changed
m["pon.tree_ds_pm"][] i? u=permille m=the whole fibre's downstream, all homes together, as a share of the downstream capacity (2,329,728 kbit/s with FEC, 2,486,400 without): this module's own rate plus the other homes' traffic the measurement sweep counted (the chip counts it and discards it; it is never read); only while the sweep runs (gpon.onu.pon_load_sweep, pon.sweep_state 1); a sample with no new figure repeats the last one for up to 5 s, then null; null out of O5 or while the sweep is not measuring (nothing held comes back) and for the one sample whose interval FEC switched in
m["pon.tree_ds_max_pm"][] i? u=permille m=the highest pon.tree_ds_pm of the last 60 s
m["pon.sweep_state"][] i? v=0-2 m=the whole-fibre downstream measurement (gpon.onu.pon_load_sweep): 0 = off, 1 = measuring, 2 = switched off by its safety check - it stays off until the owner switches the option off and on again
m["pon.ds_ports"][] i? m=this module's own downstream data ports (GEM ports, the OMCI channel and the multicast TV port excluded), read once a minute; 0 before the OLT set up the service
m["pon.ds_ports_enc"][] i? m=of pon.ds_ports, how many the OLT encrypts (AES, PLOAM Encrypted_Port-ID), as the chip's Port-ID filter holds it now
m["pon.us_refused_ps"][] i? u=0.001/s m=upstream allocations the module's GTC rejected (gtctcg allocations_lost); 0 out of O5
m["lane.rx_err_ps"][] i? u=0.001/s m=8b/10b receive errors on the lane from the router (host_lane rx_code_errors); above 0 = a poor lane (contacts, cage, the router's port)
m["lane.loss_absorbed"][] i? m=router-lane sync losses over before the link was taken down (host_lane loss_gone_*), since the driver loaded
m["lane.loss_down"][] i? m=router-lane sync losses that took the link down (host_lane loss_down_*), since the driver loaded, counted when the sync returned
m["lane.pause"][] i? m=the upstream pause (us_pause): 0 off · 1 on, the router accepts PAUSE · 2 on, sent unasked (no link page) · 3 the router declined · 4 not used at 1 Gbit/s · 5 waiting for the link · 6 its marks refused; null = no view
m["tmu.us_drop_ps"][] i? u=0.001/s m=frames the upstream egress queues (those of the T-CONTs) discarded because they were full, all colours; read every 5 s (once a minute with no page); a few hundred during a saturated upload = the bottleneck doing its work, a steady rate while idle is not; tmu.drop_ps counts only the shared buffer's discards. Per queue: inspect -- qos_hw (queues[].dropped). null before the first queue scan (the first minute)
m["tmu.ds_drop_ps"][] i? u=0.001/s m=frames the queues toward the router discarded because they were full, all colours; read as tmu.us_drop_ps
m["pon.ds_cap_kbps"][] i? m=the downstream capacity pon.tree_ds_pm is a share of, as the same read's FEC state says: 2,329,728 kbit/s with FEC, 2,486,400 without; a share of this module's own downstream or the TV is that rate over this one; null with a driver that has no shared-fibre view
peak.id[] s
peak.<v|t_ms|win_ms>[] i

[doc.live_slow] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng agent live (ubus call omci_ngd live, watch false) | key live_slow
seq i
<ring|tier> s
<period_ms|inv_seq> i
cost.<max_us|mean_us|ticks> i
t[] i
m["cpu.<util_pm|util0_pm|util1_pm>"][] i? u=permille
m["cpu.load1_x100"][] i? u=0.01
m["cpu.<ctxt_hz|irq_hz>"][] i?
m["mem.<avail_kb|free_kb|cached_kb|shmem_kb>"][] i?
m["net.conntrack"][] i?
m["pon.<state|prev_state>"][] i?
m["live.sample_us"][] i?
m["pon.los"][] i?
m["optic.<rx_nw|tx_nw|bias_ua>"][] i?
m["optic.laser_c100"][] i? u=0.01C
m["soc.die_c100"][] i? u=0.01C
m["optic.vcc_mv"][] i?
m["uni.<link|rx_kbps|tx_kbps|rx_pps|tx_pps>"][] i?
m["gtc.<hec_corr_ps|hec_uncorr_ps|bip_ps|fec_corr_ps|fec_uncorr_ps|drop_ps>"][] i? u=0.001/s
m["gtc.eqd"][] i?
m["pe.busy_pm"][] i? u=permille
m["pe.pool_free"][] i?
m["<iqm|tmu>.drop_ps"][] i? u=0.001/s
m["pe.health"][] i?
m["sce.<exc_lost_ps|discard_ps>"][] i? u=0.001/s
m["gem.<0|1|2|3|4|5|6|7>.<rx_kbps|tx_kbps>"][] i?
m["uni.speed_mbps"][] i?
m["pon.us_grant_kbps"][] i?
m["fsqm.peak_used"][] i?
m["alarm.<any|sets>"][] i?
m["pon.tree_us_max_pm"][] i? u=permille m=the highest pon.tree_us_pm of the last 60 s (in live_slow: the minute's highest) - the figure to quote; read it with pon.tree_us_class
m["pon.tree_us_class"][] i? v=0-2 m=what the figure can say on this OLT: 0 = not known yet (fewer than 2 values over 30 s), 1 = varies (the OLT allocates on demand: the figure follows the tree's upstream demand), 2 = pinned (this OLT hands out the whole upstream frame every second whatever the load: no load figure exists here - never report it as a full or busy tree); one value below 990 permille makes it 1 for the rest of the O5 session; null out of O5
m["pon.tree_us_mean_pm"][] i? u=permille m=the mean of the driver's short upstream samples since the previous sample (about 8 a second; in live_slow: the minute's mean): how far into the 125-us upstream frame the OLT's allocations to ALL ONUs on this fibre reached - the typical figure beside pon.tree_us_max_pm's busiest one; what the OLT hands out, not traffic (idle-filled grants count); null while pon.tree_us_class is 2, when no sample was taken (out of O5, power saving), or with a driver that has no shared-fibre view
m["pon.own_ds_kbps"][] i? m=this module's own downstream: every GEM frame the OLT sent it (payload + its 5-byte header) less the shared multicast (pon.mc_ds_kbps) - about, the two are counted at two places; null for the first read, after a counter reset, or with a driver that has no shared-fibre view
m["pon.tree_ds_pm"][] i? u=permille m=the whole fibre's downstream, all homes together, as a share of the downstream capacity (2,329,728 kbit/s with FEC, 2,486,400 without): this module's own rate plus the other homes' traffic the measurement sweep counted (the chip counts it and discards it; it is never read); only while the sweep runs (gpon.onu.pon_load_sweep, pon.sweep_state 1); a sample with no new figure repeats the last one for up to 5 s, then null; null out of O5 or while the sweep is not measuring (nothing held comes back) and for the one sample whose interval FEC switched in
m["tmu.<us_drop_ps|ds_drop_ps>"][] i? u=0.001/s
peak.id[] s
peak.<v|t_ms|win_ms>[] i
shaper_state.<t_ms|scan_t_ms> i?
shaper_state.<ticks|scans|window|enabled|skipped|calls|cost_us> i
shaper_state.measurable b?
shaper_state.errors[] s
shaper_state.shapers[].<idx|sbin|mode|cir|pir|cbs|pbs|samples|throttled|samples_1h|throttled_1h> i
shaper_state.shapers[].<queue|tcont|pass0|pass1|src0|src1|tbc0|tbc1|col|qosl|ts_tacc> i?
shaper_state.shapers[].capped b
shaper_state.shapers[].<fill0_pm|fill1_pm> i? u=permille
shaper_state.shapers[].throttling b?
tcont_grant o?
tcont_grant.<t_ms|read_ms|samples|window_us|entries_nonzero|entries_torn|entries_invalid|entries_repeat|ids_dropped|tcont_used|sum_kbps> i
tcont_grant.tcont_changed b
tcont_grant.allocs[].<alloc|hits|kbps|bytes|idx_mask|flags_or> i
tcont_grant.allocs[].<slot|sstart_min|sstart_max|sstop_min|sstop_max> i?
tcont_grant.allocs[].omcc b
tcont_grant.allocs[].share_pm i u=permille
gtc_totals o? m=the downstream error counters as totals since the module booted, as of the newest read of the driver (every 5 s); null before the first read. They never go down within a boot (a counter wrap is counted on; a reset of the driver's counters by hand counts from 0 again and moves driver_resets)
gtc_totals.t_ms i m=uptime ms of the newest read counted
gtc_totals.since_ms i m=uptime ms of this boot's first read (the totals include what the hardware counted before it)
gtc_totals.<reads|driver_resets> i
gtc_totals.restored b m=true = carried over from an earlier run of omci_ngd in this boot
gtc_totals.bip i m=BIP-8 errors: bit errors in the downstream frames
gtc_totals.hec_corrected i m=GEM headers whose error was corrected
gtc_totals.hec_uncorrected i m=GEM frames dropped for an uncorrectable header
gtc_totals.fec_corrected_bytes i m=bytes the downstream FEC corrected
gtc_totals.fec_corrected_codewords i m=FEC codewords that had errors, all corrected
gtc_totals.fec_uncorrectable_codewords i m=FEC codewords with errors the FEC could not correct (lost data)

[doc.live_inv] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/live_inv.json | key live_inv
inv_seq i
kernel s?
cmdline s? p
cmdline_credentials o?
cmdline_credentials.secret b
cmdline_credentials.text s s
start_uptime_s i
mem_total_kb i?
cpu_model s?
bogomips_x100 i? u=0.01
<onu_version|pe_fw_version|cop_versions|optic_version> s?
onu_id i?
<ds_fec|us_fec> b?
<response_time|pe_count|pe_vms|pool_segments> i?
gem_in_use[] i

[doc.qos_hw] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng qos_hw | key qos_hw
tconts[].<idx|alloc_id> i
tconts[].<egress_port|preempt_port> i?
gem_ports[].<id|idx|is_omci|is_mc|direction|enable|encryption> i
gem_ports[].<us_valid|ds_valid> i?
gem_ports[].<us|ds> o?
gem_ports[].us.<queue|queue_marking|color_marking|exception_profile> i
gem_ports[].us.<egress_port|tcont|meter|ext_vlan> i?
gem_ports[].ds.bridge_ports[] i
gem_ports[].ds.<loop|lan_port|queue_select|queue_offset|mc|interworking|color_marking|exception_profile> i
gem_ports[].ds.<meter|ext_vlan> i?
queues[].<idx|sbin|scheduler|input|weight|mode|sbin_enable|wred|avg_weight|size|reservation|thr_red|thr_green_max|thr_green_min|thr_yellow_max|thr_yellow_min|p_green|p_yellow> i
queues[].<egress_port|tcont|shaper> i?
queues[].path[] i
queues[].dir s? v=up|down m=up = on a T-CONT's egress port, down = on the router port's; null = neither (a CPU port, a queue of no T-CONT)
queues[].dropped o? m=frames this queue discarded because its own threshold was exceeded, per colour (green = the usual one), cumulative since the driver started (a read does not clear it): compare two reads; null = the read failed
queues[].dropped.<unassigned|green|yellow|red> i
schedulers[].<idx|weight|level|use_tcont|scheduler_id|port_idx|connected|use_regular|policy|priority_weight> i
shapers[].<idx|mode|cir|pir|cbs|pbs|sbin|scheduler|input> i
meters[].<idx|cir|pir|cbs|pbs|color_aware|mode> i
egress_ports[].<epn|enable|thr_unassigned|thr_green|thr_yellow|thr_red> i
drops o? m=queues[].dropped summed per direction: up / down {queues, unread (reads that failed), total, busiest {queue, dropped} or null when none dropped}; null = no device
drops.<up|down>.<queues|unread|total> i
drops.<up|down>.busiest o?
drops.<up|down>.busiest.<queue|dropped> i
us_pause o? m=the upstream pause (gpon.onu.us_pause; /proc/driver/onu/us_pause): the chip sends the router PAUSE while more than assert_used segments are in use, until fewer than release_used; null = no view
us_pause.mode s
us_pause.<in_force|assert_used|release_used|used_now> i
us_pause.why s? v=off|1g|marks|no_memory m=why in_force is 0; null = in force
us_pause.link s v=negotiated|router_declined|not_negotiated|none m=the router's page has the PAUSE bit / has not (switch PAUSE reception on at the router) / no page (sent unasked)
us_pause.partner_pause i? m=the router page's PAUSE and asymmetric bits (partner_asym); null without a page
us_pause.partner_asym i?
us_pause.flow_mac s?
calls i
errors[] s
cost_ms i

[doc.vlan_hw] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng vlan_hw | key vlan_hw
gem_ports[].<id|idx|is_omci|is_mc> i
gem_ports[].direction i m=1 up, 2 down, 3 both; us / ds = the port's upstream / downstream table row (null: void or not read)
gem_ports[].<us|ds> o?
gem_ports[].us.incremental i
gem_ports[].us.ext_vlan o? m={index = an ext_vlans[].idx, mode}; null = no VLAN operation there
gem_ports[].<us|ds>.ext_vlan.<index|mode> i
gem_ports[].ds.lan_port i
gem_ports[].ds.bridge_ports[] i
gem_ports[].ds.ext_vlan o?
lan_ports[].<idx|incremental> i
lan_ports[].<ingress|egress|egress2|mc_ingress|mc_egress> o?
lan_ports[].<ingress|egress|egress2|mc_ingress|mc_egress>.index i
lan_ports[].<ingress|egress|egress2>.mode i
lan_ports[].interworking.<option|base_queue> i
lan_ports[].interworking.bridge_port i m=the ONE bridge_ports[].idx a frame FROM the router enters: only that bridge's services can send upstream
bridge_ports[].<idx|bridge|tp_type|tp|state|ingress_untagged_drop|egress_untagged_drop> i
bridge_ports[].ingress_filter i? m=a tagging_filters[].idx (egress_filter too); null = no filter that way
bridge_ports[].egress_filter i?
tagging_filters[].<idx|tci_mask|pass_on_match|tagged_drop|tagged_pass> i
tagging_filters[].investigate s?
tagging_filters[].tagged s v=drop|pass|positive|negative m=positive = only the listed VLANs (vids[]) pass; negative = the listed are dropped (the OLT's ME 84 filter)
tagging_filters[].untagged_drop_bit i?
tagging_filters[].<tcis|vids>[] i
ext_vlans[].<idx|valid|input_tpid|output_tpid|rule_ptr|dscp_ptr|rule_count|rows_read> i
ext_vlans[].used_by[].by s v=gem_us|gem_ds|lan_ingress|lan_egress|lan_egress2|lan_mc_ingress|lan_mc_egress m=who points at this rule set (the OLT's ME 171 rules, plus the module's own)
ext_vlans[].used_by[].<gem|lan_port> i?
ext_vlans[].used_by[].mode i
ext_vlans[].rules[].<row|treatment_valid> i
ext_vlans[].rules[].raw s
ext_vlans[].rules[].filter.<tags|ethertype>[] i
ext_vlans[].rules[].filter.default b
ext_vlans[].rules[].filter.<outer|inner>.<prio|vid|de> i?
ext_vlans[].rules[].filter.<outer|inner>.input_tpid b
ext_vlans[].rules[].treatment.<discard|keep_outer|keep_inner> b
ext_vlans[].rules[].treatment.<taga|tagb>.<treatment|vid|tpid> i
ext_vlans[].rules[].from o? m=from -> to = the rule decoded: the tag(s) a frame arrives with -> what it leaves with (filter / treatment: the raw fields); the chip takes the FIRST matching rule
ext_vlans[].rules[].from.tags i
ext_vlans[].rules[].from.<vid|prio|inner_vid|inner_prio> i?
ext_vlans[].rules[].from.ethertype s?
ext_vlans[].rules[].to o?
ext_vlans[].rules[].to.discard b
ext_vlans[].rules[].to.<tags|vid|prio|added|removed> i?
ext_vlans[].rules[].to.<vid_copy|prio_copy> s?
ext_vlans[].rules[].to.stack[].src s
ext_vlans[].rules[].to.stack[].<vid_code|prio_code|tpid_code> i?
ext_vlans[].rules[].unnamed_bits b
ext_vlans[].end_seen b
calls i
errors[] s m=a table it could not read
cost_ms i

[doc.slot_inspect] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng slot_inspect /dev/mtdN --json | key slot_inspect
slot i?
dev s
dev_bytes i
uimage o?
uimage.<name|comp> s
uimage.<created_s|size|load|entry|header_crc|data_crc> i
uimage.data_crc_ok b?
rootfs.<type|compression> s?
rootfs.<offset|bytes|block_size|created_s> i?
files./etc/<openwrt_release|openwrt_version> s?
files./opt/lantiq/image_version s?
files./etc/peterpon_release s?
package_db s?
packages l?
packages[].<name|version> s
<cost_ms|cpu_ms|read_bytes> i
rss_peak_kb i?
errors[] s

[doc.uboot_inspect] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng uboot_inspect --json | key uboot_inspect
dev s
<dev_bytes|used_bytes> i
digest o?
digest.<used|whole>.<md5|sha256> s
version s?
banners[].offset i
banners[].text s
banners[].<release|date|time|ident|built> s?
<compiler|linker|board|build|prompt> s?
default_env o?
default_env.<offset|bytes|count> i
default_env.trimmed b
default_env.entries[].<name|value> s
other_env_blocks[].<offset|bytes|count> i
other_env_blocks[].<trimmed|same_as_first> b
other_env_blocks[].entries l?
other_env_blocks[].entries[].<name|value> s
<cost_ms|cpu_ms|read_bytes> i
rss_peak_kb i?
errors[] s

[doc.mib] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/mib.json | key mib
version i
<complete|cached|stale|busy|settling> b
settle_ms i
<shared|list_only> b
<built_s|build_ms> i?
phase_ms.<pipe|template|recording|parse|template_diff|history|links> i
cache_key s?
key o?
key.<mib_sync|resets|gen|seq> i?
key.ours s?
<mib_sync|me_count|omcc|tm_option|iphost|pipe_calls|pipe_rounds> i?
source s
<api_calls|api_pages> i
template o?
template.<path|error> s?
template.readable b
template.<entries|hidden> i?
recording o?
recording.<available|complete> b
recording.error s?
recording.<shown|written|held|first_seq|last_seq|reset_seq|reset_t|events> i?
recording.on b?
ours o?
ours.bridge_port o?
ours.bridge_port.inst i
ours.bridge_port.<bridge|tp_type|tp_inst> i?
ours.ds_split[].me171 i
ours.ds_split[].<mapper|vid> i?
counts.<template|olt|ours|onu|unknown> i
secret_rule.all[] i
secret_rule.attrs{}[] i
classes{}.<name|g988> s?
classes{}.flags i?
classes{}.attrs[].<n|size> i
classes{}.attrs[].<name|props|fmt> s
classes{}.attrs[].printed b
mes[].<class|inst|history_total> i
mes[].origin s v=template|olt|ours|onu|unknown m=who made the ME: the MIB template, the OLT's Create, the module's own placement (never uploaded), omcid itself (onu)
mes[].<origin_why|alarms> s?
mes[].upload b
mes[].error x?
mes[].attrs{}.class s
mes[].attrs{}.<secret|masked> b
mes[].attrs{}.raw s? own
mes[].attrs{}.rows l?
mes[].attrs{}.rows[] s own
mes[].attrs{}.v x? own m=attrs{N} = attribute N: raw hex, v decoded, rows[] a table's; class = its privacy class; history[] = the OLT's messages about the ME
mes[].attrs{}.error s own
mes[].attrs{}.hdr.<name|props|fmt> s
mes[].attrs{}.hdr.size i?
mes[].template o?
mes[].template.hidden b
mes[].template.diff{}.raw s? own
mes[].template.diff{}.class s
mes[].template.diff{}.<secret|unconverted|masked> b
mes[].history[].seq i
mes[].history[].<t|result|mask> i?
mes[].history[].<type|result_name> s?
mes[].history[].from s
mes[].history[].<attrs|reply>[].n i?
mes[].history[].<attrs|reply>[].text s own
mes[].history[].<attrs|reply>[].class s
mes[].history[].<attrs|reply>[].secret b?
mes[].history[].<attrs|reply>[].masked b
mes[].history[].secret b
links[][6] i
refused[].<type|result_name> s?
refused[].<action|first_seq|last_seq|last_t|mask> i?
refused[].<class|inst|result> i
refused[].count i m=refused[] = requests omcid refused; stored[] = requests answered done and only stored
refused[].exists b
stored[].<class|inst|count> i
stored[].actions[] s
errors[].code s
errors[].<class|inst> i?
errors[].text s?

[doc.qos_prov] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omci_qos_prov --json | key qos_prov
version i
complete b
source.mib s?
source.<mib_built_s|mib_sync> i?
source.<hardware|recording> b
source.recording_complete b?
<tm_option|iop_mask> i?
iop_known b
td_target s?
descriptors[].<inst|rate_scale> i
descriptors[].<exists|accepted> b
descriptors[].<cir|pir|cbs|pbs|color_mode|ingress_color_marking|egress_color_marking|meter_type> i?
descriptors[].reject s?
descriptors[].<created|set> o?
descriptors[].<created|set>.seq i
descriptors[].<created|set>.t i?
descriptors[].uses[].<class|inst|attr|td> i
descriptors[].uses[].dir s
descriptors[].uses[].gem_port i?
descriptors[].uses[].applied s v=yes|no m=the OLT's traffic descriptor is in the hardware for this use (no: why_not)
descriptors[].uses[].why_not s? v=direction|tm_option|tm_option_unknown|no_queue|td_missing|td_rejected|td_after_user|driver_rejects
descriptors[].uses[].target s?
descriptors[].uses[].<expect|hw> o?
descriptors[].uses[].expect.<cir|pir|cbs|pbs|mode> i
descriptors[].uses[].expect.color_aware i?
descriptors[].uses[].hw.kind s
descriptors[].uses[].hw.idx i
descriptors[].uses[].hw.queue i?
descriptors[].uses[].match s? v=exact|differs|rate_only|ambiguous|missing m=the hardware object (hw) against what the descriptor asks (expect); null = not compared
descriptors[].uses[].candidates[] i
descriptors[].uses[].order_known b
objects[].<kind|source> s
objects[].<idx|cir|pir|cbs|pbs|mode> i
objects[].<color_aware|td> i?
objects[].at_max b
objects[].<where|via> o?
objects[].where.<queue|tcont|scheduler|input|gem_port> i?
objects[].where.dir s?
objects[].td_alts[] i
objects[].via.<class|inst|attr> i
objects[].via.dir s
objects[].via.gem_port i?
objects[].confidence s?
counts.<descriptors|uses|applied|objects|from_omci> i
errors[] s

[doc.us_grant] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng us_grant --json | key us_grant
<version|window_ms|elapsed_ms|measured_ms> i
intervals.<valid|full|stalled|implausible> i
buckets.<count|loaded> i
ploam_state.<start|end> i?
o5 b
load s? v=capped|loaded|refused|idle|none m=capped = the grant sat at a ceiling (cap_kbps = its rate: the OLT's grant, not a limit of the module); refused = the module refused some of the OLT's grants while loaded (lost_allocs > 0): the rate is what it accepted, not the OLT's cap (see gpon.onu.start_offset); loaded = no stable run, measure longer; null = not O5 / no valid interval
<grant_kbps|cap_kbps> i?
lost_allocs i? m=allocations the module refused during the window (the driver's allocations_lost, /proc/driver/onu/gtc_alarm); null = not readable (errors no_lost)
plateau o?
plateau.<kbps|min_kbps|max_kbps|buckets|ms|start_ms|data_kbps> i
plateau.<spread_pm|data_pm|idle_pm> i u=permille
<data_kbps|idle_kbps> i?
<idle_pm|data_pm|line_pm> i? u=permille
<bytes_per_125us|allocs_per_s> i?
allocs_per_125us_pm i? u=permille
bytes_per_alloc i?
spread_kbps o?
spread_kbps.<min|max> i
split s?
alloc_ids[].<alloc|hits|bytes_per_hit> i
alloc_ids[].<slot|est_kbps> i?
alloc_ids[].omcc b
alloc_ids[].share_pm i? u=permille
errors[] s
cost_ms i

[doc.mgmt_probe] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng mgmt_probe --json | key mgmt_probe
version s
configured b
mgmt_vlan i?
<iface|device> s
fibre.ploam_state i?
fibre.o5 b
fibre.<carrier|up> b?
counters.present b
counters.<rx_packets|rx_bytes|tx_packets|tx_bytes|rx_errors|rx_dropped|tx_errors|tx_dropped> i
window o?
window.<ms|rx_packets|rx_bytes|tx_packets|tx_bytes> i
window.delta_ok b
lease.leased b
lease.ipv4 s? p
verdict s v=not_configured|no_netdev|not_o5|port_down|working|no_tx|vlan_not_served|vlan_not_reaching m=working = an address leased; no_tx = the module sends nothing; vlan_not_reaching = the VLAN is not carried to the module; vlan_not_served = carried, no DHCP answer
diagnosis s? v=a|b|working m=a = not carried to the module; b = carried, DHCP not served; null = no such answer (not configured, not O5, port down, no TX)
reason s
errors[] s
cost_ms i

[doc.flash_health] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng flash_health --json | key flash_health
version i
available b
reason s?
supported b m=internal ECC + error latch (S25FL128S): the bit-rot scan works; false on W25Q128 / GD25Q64 / Macronix / a part the kernel's door does not know (exit 1, no fault)
part s? v=s25fl128s0|s25fl128s1|w25q128|gd25q64|mx25l128xx|unknown m=mx25l128xx = Macronix c22018 (nine parts share the id); unknown = the kernel's door does not know the part (e.g. a gd25q64 on an older kernel: sysfs_part names it) and reads none of its registers
<jedec|sysfs_part> s?
part_match b? m=part == the kernel's name for the chip (false: exit 2)
registers.<sr1|sr2|sr3|cr1> i?
registers.scur i? m=Macronix security register: bit 7 WPSEL, 6 E_FAIL, 5 P_FAIL, 3/2 erase/program suspended, 1/0 OTP locked
err_latch.supported b?
err_latch.p_err b? m=a program failure latched (S25FL128S SR1 bit 6; Macronix with SFDP SCUR bit 5: E parts keep it until a power-down, F/G parts show the last program only; a write to a protected area sets it too)
err_latch.e_err b? m=an erase failure latched (S25FL128S SR1 bit 5; Macronix SCUR bit 6, as p_err)
err_latch.reason s?
ecc.supported b?
ecc.reason s?
unique_id s? p m=identifies the unit; null on Macronix and on a part the door does not know
unique_id_bits i?
sfdp o? m=the SFDP tables decoded: the door's on Macronix and GD25Q64, spi-nor's copy from start-up on a part the door does not know; null on the S25FL128S / W25Q128
sfdp.present b m=false = an MX25L12805D (no SFDP, no error flags)
sfdp.revision s?
sfdp.headers i
sfdp.tables[].<id|dwords|ptr> i
sfdp.tables[].revision s
sfdp.<bfpt_dwords|op_1_1_4|dummy_1_1_4> i?
sfdp.<read_1_1_2|read_1_2_2|read_1_1_4|read_1_4_4|read_4_4_4|suspend> b?
sfdp.qer i? m=quad-enable requirement, JESD216 DWORD15 (2 = SR1 bit 6, 6 = reserved by spi-nor); null when the table is shorter (E parts)
sfdp.four_byte_table b
sfdp.published_match s? m=Macronix c22018 only: the part whose datasheet publishes these tables (MX25L12835E/-36E/-45E/-73F/-45G); null: none (-35F/-33F/-72F publish none) or another maker
sfdp.source s? v=door|spi-nor
sfdp.density i? u=B m=the part's size, from the SFDP basic table
sfdp.quad_enable o? m=where spi-nor looks for the quad-enable bit for this qer: it reads the bit and writes it only when clear (W25Q128: SR2 read with 35h first); on a GD25Q64 / GD25Q128 / S25FL129P it never writes it (clear = reads stay on two lines); null: qer null or none
sfdp.quad_enable.register s v=sr1|sr2
sfdp.quad_enable.bit i
sfdp.quad_enable.from s v=sfdp|spi-nor default m=spi-nor default = a qer value spi-nor reserves (6, 7): it uses SR2 bit 1
sfdp.quad_enable.set b? m=the bit read from the door's sr1, or from its sr2 where that is the chip's 35h (W25Q128, GD25Q64); null for an SR2 bit on another part or a part the door does not know
sfdp.bytes s
scan o?
scan.mode s
scan.<start|end> i?
scan.<units_planned|units|unreadable|eccdi|eeccd|eecc|reads|busy_retries|ms> i
scan.<done|ecc_events_truncated|unreadable_truncated|runs_truncated> b
scan.<ecc_events|runs>[].<addr|eccsr> i
scan.unreadable_units[] i
scan.<runs|partitions>[].units i
scan.partitions[].<mtd|offset|size|units_planned|unreadable|eccdi|eeccd|eecc> i
scan.partitions[].name s
errors[] s
<busy_retries|cost_ms> i

[doc.flash_test] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/flash_test.json | key flash_test
version i
<mode|state|verdict> s
<slot|booted|committed|mtd> i?
<offset|size|blocks> i
refused[] s v=no_mtd|ram_boot|no_uboot_mtdparts|running_unknown|no_slot|booted|env|single_slot|running_invalid|start_unset|starts_target|retired|mtd0|mtd1|window|busy|device|write_protected|one_slot|part_limits m=a code of flash_map's refused[] (the text output prints its sentence)
part.name s?
part.<ecc|error_latch> b
part.<erase_max_ms|program_max_ms> i
<cannot_detect|patterns>[] s
<seed|estimate_s> i
progress o?
progress.<pass|passes|block> i
progress.phase s
result o?
result.<blocks_ok|blocks_failed|bits_stuck_1|bits_stuck_0|ecc_corrected_units|ecc_off_units|slow_blocks|erase_ms_max|erase_ms_avg|program_ms_max|program_ms_avg|operations> i
result.failed[].<block|addr|bits_stuck_1|bits_stuck_0|ecc_units> i
result.failed[].why[] s
result.<failed_truncated|ecc_status_unreadable> b
result.end_state s
env.<invalidated|retired> b
env.<flash_bad|error> s?
errors[] s
ms i

[doc.flash_map] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/flash_map.json | key flash_map
map o?
map.<flash_size|erase_size> i
map.<running|committed> i?
map.ram_boot b
map.layout.kind s v=two|single|one_slot|unsupported|unknown m=two, single: as the boot settings declare them; one_slot = the flash has one firmware partition (e.g. a Zyxel PMG3000-D20B): the partitions are the kernel's own, every job refused; unsupported / unknown = settings in another form / not readable
map.layout.<boundary|max_kernel_size> i?
map.layout.<factory|table_matches> b
map.layout.<why|pending> s?
map.partitions[].<name|alias_of> s
map.partitions[].<offset|size> i
map.partitions[].<mtd|valid|image_span> i?
map.partitions[].from_kernel b m=true with layout.kind unsupported / unknown / one_slot: the kernel's own partition at that offset
map.partitions[].<running|committed|retired> b
map.fit.<image_span|boundary_min|boundary_max> i?
map.fit.<overlay_min_blocks|factory_boundary|settings_max> i
map.refused.<copy|single|factory|boundary|upgrade|start_own|start_today>[].code s v=no_mtd|ram_boot|running_unknown|env|layout_unsupported|restart_needed|single_slot|running_invalid|start_unset|starts_target|retired|no_fit|span_unknown|busy|pending|not_image0|start_not_image0|same|boundary|settings|device|validator|kernel_size|one_slot|target_invalid|target_bad|image|other_firmware|trial_open|not_ours|env_copy m=start_unset = committed_image names neither slot, starts_target = it names the slot the action would write, start_not_image0 = a layout change and it names image1; text says the others
map.refused.<copy|single|factory|boundary|upgrade|start_own|start_today>[].text s
map.other o?
map.other.slot i
map.other.holds s? v=ours|other|none m=the slot that does not run: a release of ours, another firmware (upgrade replaces it only with --replace-other), none; null = unreadable
map.other.<revision|name> s?
map.other.settings_unfinished b m=a start --settings today was cut while it wrote them: repeat it
map.last_start o? m=why the last restart into the other slot did not happen
map.last_start.target i
map.last_start.error s
job o?
job.<verb|mode> s
job.state s v=idle|running|done|refused|failed|interrupted|restart_needed|restarting
job.<op|phase|seconds_from|error> s?
job.refused[].code s v=no_mtd|ram_boot|running_unknown|env|layout_unsupported|restart_needed|single_slot|running_invalid|start_unset|starts_target|retired|no_fit|span_unknown|busy|pending|not_image0|start_not_image0|same|boundary|settings|device|validator|kernel_size|one_slot|target_invalid|target_bad|image|other_firmware|trial_open|not_ours|env_copy m=start_unset = committed_image names neither slot, starts_target = it names the slot the action would write, start_not_image0 = a layout change and it names image1; text says the others
job.refused[].text s
job.<target|boundary|percent> i?
job.progress.<done|total> i
job.seconds i? m=the whole job (seconds_from: measured here, or on another module with this flash chip)
job.settings.included b
job.<settings|image>.bytes i
job.settings.blocks i
job.env.<invalidated|layout_written|marker|validated> b
job.verify.<source_sha256|target_sha256> s?
job.<image|other|models> o?
job.image.<revision|name|code|text> s?
job.other.slot i
job.other.<holds|revision|name> s?
job.other.settings_unfinished b
job.models.read b
job.models.missing[] s m=start --settings today, plan: the ONT model the settings name and the other firmware lacks
job.elapsed_ms i
backup.parts[].<name|file> s
backup.parts[].<offset|size> i
backup.parts[].live b
backup.tar_bytes i
backup.<layout|command> s
sums[].name s
sums[].size i
sums[].sha256 s p

[doc.service_map] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/service_map.json | bare
tool s
v i
pid i? m=the omcid process that compiled the map (null before the first compile)
mib_gen i
compiled_ms i m=monotonic time of the compile
router_point o? m=the module's point the router's LAN is realised on (class.inst: VEIP 329 or PPTP 11), chosen from the OLT's plan
router_point.<class|inst> i
router_point.source s? v=plan|routed|module m=plan = the OLT's own port there carries its services; routed = the OLT put them on a point the module lacks (or on another LAN of it) and they reach the router through this one; module = no service on a UNI-side point yet
router_point.held b m=kept against a later plan because traffic has passed on its services
router_point.why s
router_point.plan[].<port|bridge|class|inst> i
router_point.plan[].present b m=the module has this point (false: R5 routes its services when they are the plan's)
router_point.plan[].services i m=the OLT's unicast services on that point's bridge
lan o?
lan.<bridge|port> i?
lan.rule s?
untagged o? m=how the router's untagged frames are handled at the router point: the OLT's rule or the owner's PVID (the module never chooses a VLAN for them)
untagged.source s v=none|olt|owner m=olt = as the OLT set up the router's port (its VLAN rule, its filter, or no VLAN operation: unchanged), whether or not a service takes them; owner = the PVID setting (uvlan), or a tvlan pair u:V.R (olt_vid V, the outer of the two tags); none = no bridge at the router's port yet
untagged.olt_vid x? m=what the OLT receives for them: a VLAN id, untagged, null (dropped or not known)
untagged.pcp i?
untagged.why s
double_tagged s? v=dropped|passed|other m=what the router port's VLAN rules do with the router's DOUBLE-tagged frames of VLANs no rule names, on the way to the operator (its rules walked, first match): dropped = the OLT's rule drops them (the stock ONT does the same); passed = they go on with both tags unchanged; other = anything else (a tag added or changed); null = not known (no router port on a bridge yet, or rules the module does not walk). Frames whose outer VLAN a rule names are in services[].stacked
service_check o? m=the router's own DHCP / PPPoE requests watched for 3 minutes after omcid's start, a re-registration (an identity change lands through one) or a router-side setting change (the agent's trials read it); it only observes
service_check.state s v=off|watching|answered|unanswered|no_request|unavailable m=answered = the router's request got an answer; unanswered = it asked at least twice in 3 minutes, no answer; no_request = it asked nothing (nothing to judge); unavailable = the module cannot watch the router's requests on this image (nothing was watched: no verdict)
service_check.proto s?
service_check.vid x?
service_check.<requests|answers> i
service_check.since_s i? m=monotonic s the check was armed (the change it judges)
service_check.armed_by s? v=start|reregistration|router_setting m=what armed it (null while off): start = omcid started; reregistration = the line was re-registered (a change of what the OLT sees, or after an OLT firmware activation); router_setting = uvlan / tvlan / mgmt_vlan changed
service_check.watch_on b m=the module is receiving copies of the router's DHCP / PPPoE discovery frames now (the packet engine forwards the frames themselves)
service_check.reason s? v=observer_unavailable m=why the check could not watch (null: it could): observer_unavailable = the packet engine on this image does not copy the router's DHCP / PPPoE frames to the module, so nothing is switched on
not_run[] o m=what the OLT configured on a QoS entity the module presents (a bound T-CONT, queue or scheduler, or one shown alone) that it answered and keeps but does not run as asked: attrs the attributes, why refused (the module refused it, the OLT was answered done) | stored (kept, the hardware keeps its set-up: a policy, a queue's scheduler or port) | shown_only (no hardware behind it) | carried (a pointer carried on another queue) | nowhere (a pointer at what the module cannot run); empty while the model binds nothing
not_run[].<class|instance> i
not_run[].attrs[] i
not_run[].why s v=refused|stored|shown_only|carried|nowhere
not_run_more i m=entries past the record's bound (96), not listed
td_unit o? m=The unit the OLT's speed limits (ME 280 CIR / PIR) are read in, who chose it and why; null until an OLT-G Set or a descriptor decided it since the MIB was built or reset
td_unit.unit s v=kbit|bytes m=kbit: CIR / PIR x125 (the OLT's numbers are kbit/s); bytes: as G.988 states
td_unit.by s v=owner|line|model|default m=owner: the custom profile's iop_mask (or -i / the CLI's ims) with bit 0x10 set — an owner's mask without it states nothing about the unit; line: what the OLT showed (its OLT-G vendor id, the OMCC version and ONU-G vendor id presented, a limit too large for kbit/s); model: the model's iop_mask; default: bytes
td_unit.why s v=default|stated|huawei_kbit|huawei_omcc|huawei_omcc_open|huawei_vendor|other_olt|too_large m=huawei_kbit: a Huawei OLT, the ONT presented as HWTC at OMCC 0x80, no limit above 2,500,000 (kbit/s on three OLTs recorded); huawei_vendor: the same with another ONT vendor id (bytes: PTIN recorded on one OLT, any other vendor read so on that one case); huawei_omcc: 0x85 / 0xA0 (bytes, recorded); huawei_omcc_open: a version no line shows (bytes, the standard's unit, OPEN); the others: bytes per second
td_unit.text s m=the reason in one English line (the Connection page shows it)
td_unit.olt_vendor s? m=the OLT-G vendor id the OLT wrote this MIB session (null: none yet)
td_unit.onu_vendor s m=ONU-G attribute 1 as the OLT reads it (a key: a Huawei OLT sends kbit/s at 0x80 to HWTC only)
td_unit.omcc i m=ONU2-G attribute 2 (the OMCC version) as the OLT reads it
td_unit.largest i m=the largest CIR / PIR of the MIB's traffic descriptors as sent (above 2,500,000 no kbit/s reading is possible)
services[].<id|why> s
services[].bridge i?
services[].<ani|igmp|traffic> o?
services[].ani.<me47|port_num|class|inst> i?
services[].gems[] i
services[].gem_ports[].<id|ctp> i
services[].gem_ports[].direction s?
services[].gem_ports[].<tcont|queue> o?
services[].gem_ports[].<tcont|queue>.inst i
services[].gem_ports[].tcont.alloc_id i?
services[].gem_ports[].tcont.olt_inst i? m=the OLT's id of the T-CONT where the model's QoS presentation binds it to the module's (`inst`); null = the same id
services[].gem_ports[].pbits[] i
services[].gem_ports[].queue.<priority|weight> i
services[].gem_ports[].queue.policy s?
services[].gem_ports[].queue.olt_inst i? m=the OLT's id of the queue where the model's QoS presentation binds it to the module's (`inst`); null = the same id
services[].gem_ports[].rate_up o? m=the upstream limit of the GEM port's ME 280 (ME 268 attribute 5): cir / pir as the OLT sent them (no unit: td_unit says it), pir_kbps the limit as programmed (0: no limit sent)
services[].gem_ports[].<rate_up|rate_down>.<cir|pir|pir_kbps> i
services[].gem_ports[].rate_down o? m=the downstream limit (ME 268 attribute 9), as rate_up
services[].mc b
services[].us[].router_vid x? m=VLAN id the router sends; any / untagged where frames cross unchanged. Listed only when a frame of that form reaches this service: the router point's rules match first, so a form an earlier rule takes elsewhere is not listed here
services[].<us|ds>[].olt_vid x?
services[].us[].pcp i?
services[].us[].ethertype s v=ipv4|pppoe|arp|ipv6|eapol|code N m=the Ethertype the VLAN rule filters on (eapol = 0x888E, IEEE 802.1X; code N = another G.988 filter code)
services[].us[].router_pcp i m=the router-side priority the VLAN rule filters on (present only when it keys on one)
services[].ds[].router_vid x?
services[].stacked o m=the service's TWO-TAG forms at the router port: a router frame in that form reaches the operator with two tags whose outer is the service's VLAN, its own innermost tag kept as the inner, and the operator's frame comes back to the router in the same form (the router port's rules walked both ways, first match); [] = none. The OLT's forms are described, not chosen; the owner's outer tag (delivery.choice stacked, by owner) is listed first, olt_outer null; the owner's R:V.R (delivery.choice nested, by owner) is listed first too, router_outer null; so is the owner's u:V.R (delivery.choice wrapped, by owner), router_outer null, inner R: a tag the module adds, the router's frame being untagged
services[].stacked[].router_outer i? m=the outer VLAN the router's frame carries, which becomes olt_outer; null = the router's frame has no outer tag of its own: its tag rides inside olt_outer (the operator's VLAN is added over it)
services[].stacked[].olt_outer i? m=the outer VLAN the operator receives and sends; null = the owner's outer tag (tvlan outer.V:V, delivery.choice stacked by the owner): router_outer is taken off and the operator receives the inner tag alone
services[].stacked[].inner x m=the inner tag, kept unchanged both ways: a VLAN id, or any (every VLAN no other rule names)
services[].stacked[].tpid i? m=the TPID the outer tag reaches the operator with (33024 = 0x8100, or the port's output TPID the OLT set); null = copied from the router's own frame
services[].role s v=unicast|multicast|broadcast|rf m=broadcast = downstream only; rf = an RF video output the OLT set up (no GEM port: TV on the fibre's video wavelength)
services[].delivered s v=yes|no|unknown m=reaches the router point both ways (no: why says what); STRUCTURAL: the set-up can reach the router, not that frames do (a multicast service: traffic.state says that)
services[].rules[] s
services[].absent_uni b m=a service of a UNI this module does not have
services[].igmp.<subscriber|version|us_ctrl|ds_ctrl> i?
services[].igmp.profile o?
services[].igmp.profile.<class|inst> i
services[].igmp.groups i
services[].igmp.by o m=present only where the operator's ONT model decides a tag operation from its own classes instead of the multicast profile (a Nokia G-010G-R on an ISAM 4.0: us from the UNI's 65297, ds from its 65305 row for the multicast VLAN); us_ctrl / ds_ctrl are then the values realised
services[].igmp.by.<us|ds>.<class|inst> i
services[].traffic.state s v=seen|not_seen|unknown m=multicast: seen = 1000+ multicast frames passed the module toward the router since the first read of this MIB generation (latched); not_seen = counted, fewer; unknown = not counted (reason: no_bridge_port, not_read, read_failed). A unicast service placed nowhere (absent_uni, delivered no): seen = a frame on its GEM ports either way since the first read (latched), not_seen = counted, none; unknown = not counted (not_read, read_failed). Null for every other service
services[].traffic.reason s?
services[].traffic.forwarded i? m=multicast: frames the service's bridge port passed on toward the router since since_s (bridge-port totals: good - discarded); arrived = frames that came in on it from the OLT (the multicast GEM port is shared by every ONT on the fibre: arriving frames may be other subscribers' channels). Placed nowhere: forwarded null, arrived = frames its GEM ports received from the OLT since since_s
services[].traffic.<arrived|since_s|checked_s> i?
services[].traffic.sent i? m=placed nowhere only (null for multicast): frames its GEM ports sent to the OLT since since_s
services[].traffic.channels i? m=channels (groups) the module's multicast core holds for the router now, after its joins
services[].stored b m=the OLT's Create of this bridge port was stored and answered done, not carried out
services[].plan.point o? m=the UNI-side point the OLT bound the service's bridge to (class.inst; present = the module has it)
services[].plan.point.<class|inst> i
services[].plan.point.present b
services[].plan.any b
services[].plan.vids o m=the operator VLAN ids the service's ANI port admits ([] with any: every VLAN)
services[].plan.vids[] i
services[].plan.olt o m=the router-side > operator-side VLAN pairs the OLT's own rules give the service ([] = none reaches it)
services[].plan.olt[].<router_vid|olt_vid> x?
services[].decision s? v=passed|translated|routed|admitted|stored_only|owner_override|not_delivered m=what the module did: passed = VLANs cross unchanged; translated = a rule changes the VLAN; routed = the OLT put it on a point the module lacks; admitted = the OLT gave it no port at the router's point, so the module added its VLAN to the router port's VLAN filter (it reaches the router as the OLT sends it); stored_only = the OLT's request was kept, not carried out; owner_override = a setting of the owner's decides
services[].reason s? v=needs_uni|needs_phone|needs_rf|module_ip_host|mgmt_vlan|router_filter|same_vlan|other_bridge|no_bridge|no_router_point|no_gem_port|olt_incomplete|owner_setting|owner_off|no_vlan_match|duplicate_upstream|pbit_gap|not_realised|unknown m=why a service is not delivered (null when it is): needs_uni = a UNI the module lacks, and the router has no port at all; same_vlan = it is in a bridge the router is not in, and the router gets every VLAN of it from the service named in why; other_bridge = it is in a bridge the router is not in, with a VLAN the router's bridge does not carry; needs_phone = the operator's VoIP kept at the module's IP host (no phone port); needs_rf = RF video (no RF output); module_ip_host = it ends at the module's own IP host and stays there (ip_host.kept says why); mgmt_vlan = its VLAN is the owner's management VLAN, which the module ends (a uvlan / tvlan naming it lifts that); owner_off = the owner turned it off (tvlan x:V, mc_vlan x; decision owner_override, delivery.choice none); router_filter = the router port's VLAN filter cannot take its VLAN (not by the VLAN alone, or full); duplicate_upstream = two services take its VLAN; pbit_gap = the router's upload reaches the service's 802.1p mapper with a priority whose slot names no upstream GEM port, so the OLT never receives it (pbit_gap says which; a tvlan R:V@P re-marking to a slot with one lifts it)
services[].purpose s v=internet|tv|voice|management|unknown m=what the service is for, only as far as the OLT's set-up states it (purpose_src says how): tv, voice and management by an item the OLT created; internet only for the line's ONE delivered unicast service nothing else names; with two or more such services each stays unknown (which one takes the router's untagged frames names none)
services[].purpose_src s? v=multicast|rf_video|sip|mgmt_vlan|only_service m=how the purpose was decided: multicast / rf_video (tv), sip (voice), mgmt_vlan (management), only_service (internet: the line's one unnamed service); null with unknown
services[].router o? m=what the router sends and receives for the service: vid (a VLAN id, untagged, any) and pcp (the priority a rule keys on); null when not delivered. A downstream-only service (role broadcast): vid is the form the router receives its VLANs in when they all arrive in one, and null when they arrive on several VLANs (its ds pairs list them)
services[].router.vid x?
services[].router.pcp i?
services[].delivery.choice s? v=tagged|untagged|vlan|stacked|nested|wrapped|any|mixed|none m=how the service reaches the router now, as the router RECEIVES it (the router port's VLAN rules walked, first match; a priority tag counts as untagged): tagged = with the operator's VLAN; untagged; vlan = with another VLAN (router.vid); stacked = with two tags: the operator's VLAN inside the owner's outer VLAN (delivery.outer, tvlan outer.V:V), the outer removed towards the operator; nested = with the router's own VLAN (router.vid), which the module carries inside the operator's VLAN (delivery.olt_vid, tvlan R:V.R): the operator's VLAN added outside it towards the operator and removed towards the router; wrapped = untagged (router.vid untagged), the module carrying it inside the operator's VLAN (delivery.olt_vid) as the inner VLAN of stacked[0] (tvlan u:V.R): both tags added towards the operator and removed towards the router; any = every VLAN crosses; mixed = a downstream-only service whose VLANs reach the router in different ones of these forms (its ds pairs say each; router.vid null); none = not delivered; null = not known (delivered unknown). A downstream-only service (role broadcast) is walked per VLAN of its ds pairs; a VLAN the walk cannot follow is read off its first pair
services[].delivery.by s v=engine|owner m=whose choice that is: the module's own (engine), or a uvlan / tvlan setting of the owner's naming the service's VLAN that is in force and is what the router receives (owner)
services[].delivery.olt_vid i? m=the operator VLAN an owner's choice for this service keys on (uvlan N / tvlan R:N, R:N.R or u:N.R with N = it); null = the service has no VLAN of its own (none, several, every VLAN, or one another service also takes): not choosable
services[].delivery.outer i? m=with choice stacked: the owner's outer VLAN (tvlan outer.V:V) the router receives and sends the service inside (TPID 0x8100), taken off towards the operator; null = none
services[].ip_host o? m=the OLT ends one of the service's VLANs at the module's own IP host (null: it does not): port = that IP-host bridge port (ME 47), class.inst = the IP host (ME 134 / 347), vid = the VLAN; such a VLAN goes to the router too unless kept
services[].ip_host.<port|class|inst> i
services[].ip_host.vid i?
services[].ip_host.passed b
services[].ip_host.kept s? v=mgmt_vlan|olt_address|two_services|router_filter|other_bridge|owner_off m=why it stays on the module only (null: passed to the router): mgmt_vlan = the owner's management VLAN; olt_address = the OLT set the IP host's address itself (it reaches the module there); two_services = two services take the VLAN; router_filter = the router port's VLAN filter cannot take it; other_bridge = no port of the router's is in its bridge; owner_off = the owner turned the VLAN off (tvlan x:V)
services[].ip_host.address s? v=dhcp|static m=the IP host's addressing as the OLT configured it (null: the OLT configured none) — what the router must do there
services[].ip_host.sip b m=the OLT set up SIP (a SIP agent / user): the VLAN is the operator's voice
services[].ip_host.mac s? p m=the IP host's MAC as the OLT last read it (an operator may admit only this MAC on the VLAN)
services[].pbit_gap o? m=the 802.1p mapper's p-bit gap of a service whose reason is pbit_gap (null on every other): pbit = the priority the router's upload reaches the mapper with (the router point's VLAN rules walked from the delivered form, the router's own priority 0 where it keeps it; untagged at the mapper: its unmarked frame option); slots = the priorities that name a GEM port with an upstream direction (sorted; [] = none); to_pbit = the one a re-marking takes (a priority the OLT's own rules give the service with a GEM port, else the lowest such; null = none); router_vid = the router form judged (a VLAN, untagged); router_own = the priority is the router's own marking (a frame sent with another keeps that other); unmarked = the upload reaches the mapper untagged
services[].pbit_gap.pbit i
services[].pbit_gap.slots[] i
services[].pbit_gap.to_pbit i?
services[].pbit_gap.router_vid x
services[].pbit_gap.<router_own|unmarked> b
tconts[].<inst|alloc_id> i
tconts[].gems[] i
local o?
local.untag o?
local.<untag|tv>.router_vid x
local.untag.olt_vid x
local.untag.placed b m=the PVID's rule is in force on the router port (false: why says what stops it)
local.<untag|tv>.why s?
local.untag.reason s? v=olt_me78|lan_slot_held|no_local_id|no_bridge|no_router_point|write_failed|not_received|in_force|not_carried|filter_refuses|per_gem_rule|map_full m=why as a code (a page translates it)
local.untag.carried s? v=yes|no|unknown m=a service of the OLT passes the VLAN the PVID sends (null while not in force)
local.tvlan[].<router_vid|olt_vid> x
local.tvlan[].router_outer i? m=the owner's outer VLAN of a pair outer.V:V (the service on V reaches the router inside it); null = none
local.tvlan[].<router_pcp|olt_pcp> i?
local.tvlan[].placed b m=this translation pair's rule is in force (false: why says what stops it); a pair x:V (router_vid none) is in force when the router port's VLAN handling drops VLAN V both ways
local.<tvlan|refused>[].why s?
local.tvlan[].reason s? v=local.untag.reason's, pair_replaced m=why as a code
local.tvlan[].carried s? v=yes|no|unknown m=a service of the OLT passes the operator-side VLAN of the pair (for R:V.R and u:V.R: olt_outer, the VLAN outside; null while not in force)
local.tvlan[].olt_outer i? m=the operator's outer VLAN of a pair R:V.R or u:V.R: the inner tag the operator gets (olt_vid: for R:V.R the router's VLAN R, router_vid too; for u:V.R the tag R the module adds, router_vid untagged) travels inside it, added towards the operator and removed towards the router; null = none
local.mgmt_vid i?
local.mgmt_delivered b?
local.mgmt_placed b? m=the management VLAN's port on the module is in force (null: no management VLAN set)
local.mgmt_why s? m=where the management VLAN stands, in plain words
local.mgmt_reason s? v=olt_mgmt_port|no_bridge|no_router_point|no_ip_host|no_local_id|write_failed|in_force|not_carried m=mgmt_why as a code
local.tv o m=the owner's TV delivery (gpon.onu.mc_vlan) — present ONLY while the option is set; router_vid untagged, the VLAN the router gets the TV on, or none (x: not delivered — the router's channel requests are not passed on, join_vid null)
local.tv.placed b
local.tv.join_vid x? m=in force: the tag the router's channel requests leave the module with (the OLT's design; with no multicast subscriber, as the router port's VLAN rules send them)
local.tv.reason s? v=no_tv|profile_no_subscriber|no_port_vlan_set|joins_dropped|zte_tags|join_vlan_unknown|two_tags|olt_control|no_bridge|no_router_point|write_failed|in_force m=why as a code (a page translates it)
local.tv.carried s?
local.refused o m=parts of the PVID / translation / management VLAN / TV texts not used (a bad value, a 17th pair, two meanings for one operator VLAN: an x:V pair beside a pair or PVID that delivers V, or x:V twice - the delivery stands)
local.refused[].option s
local.refused[].text s?
overlay[].<op|rule|note> s
overlay[].<class|inst> i
overlay[].attr i?
conflicts[].rule s?
conflicts[].source s v=olt|owner|module m=whose intent the module could not place: olt = a rule or set-up the OLT sent; owner = a setting made on this module (gpon.onu.uvlan / tvlan / mgmt_vlan); module = a rule the module adds itself (passing the OLT's VLANs to the router) or its own limit; text = the engine's technical reason
conflicts[].text s
unknown[].<class|inst|raw> i
unknown[].field s
updated_s i? m=monotonic s of the compile that made the map (the age: /proc/uptime minus it; get doc: answers age_s)

[doc.tv] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/tv.json | bare
tool s
v i
<pid|mib_gen> i?
present b? m=the OLT set up multicast (null: not read yet)
why s
choice o? m=the owner's TV delivery (gpon.onu.mc_vlan; null = not set: the TV as the OLT set it up) — the Service Map's local.tv state, with the controls the module realises in place of the profile's
choice.source s
choice.router_vid x
choice.in_force b
choice.reason s? m=service_map local.tv.reason's codes
choice.why s?
choice.<up|down> o?
choice.<up|down>.ctrl i
choice.up.action s v=as_sent|add_tag|replace_tag|replace_vid|strip_tag m=the joins (strip_tag: ours, not G.988); up / down null while not in force, and with router_vid none (no tag control is changed)
choice.<up|down>.tci i
choice.<up|down>.<vid|pcp> i?
choice.down.action s v=as_sent|strip_tag|replace_vid
choosable o? m=always (null before the first compile): could the owner's TV choice be put in force at the router's port — the same checks a choice meets, evaluated with no choice set; ok false: reason / why say what refuses it
choosable.ok b
choosable.off b m=the choice not to deliver the TV (mc_vlan x) could be put in force: a TV service reaches the router's port and its LAN port is known — the tag checks behind ok do not apply to it
choosable.reason s? v=no_tv|profile_no_subscriber|no_port_vlan_set|zte_tags|join_vlan_unknown|two_tags|olt_control|no_bridge|no_router_point m=null when ok
choosable.why s?
choosable.now o? m=what the router gets now as the OLT set it (untagged, or vid); null when not known
choosable.now.untagged b
choosable.now.vid i?
services[].service s m=its id in doc:service_map, which keeps its delivery, VLAN pairs and traffic seen
services[].source s
services[].gems[] i
services[].<profile|subscriber|monitor> o?
services[].profile.<class|inst|version|robustness|query_interval_s> i
services[].profile.<protocol|querier> s?
services[].profile.function s v=snooping|snooping_proxy|proxy|code N
services[].profile.immediate_leave b
services[].profile.<max_response_ds|last_member_ds> i u=0.1 s
services[].profile.unauth_join s v=drop|forward
services[].profile.<up|down>.ctrl i
services[].profile.up.action s v=as_sent|add_tag|replace_tag|replace_vid|code N
services[].profile.<up|down>.tci i
services[].profile.up.<vid|pcp|rate_pps> i?
services[].profile.down.action s v=as_sent|strip_tag|add_tag|replace_tag|replace_vid|add_tag_uni_vid|replace_tag_uni_vid|replace_vid_uni_vid|code N m=realised: what the module does when it differs
services[].profile.down.realised s?
services[].profile.down.<vid|pcp> i?
services[].acl[].<list|first|last> s
services[].acl[].gem i?
services[].acl[].vid i
services[].acl[].source s?
services[].acl[].imputed_bw i u=B/s
services[].<acl_total|ranges_total> i
services[].ranges[].gem i
services[].ranges[].<first|last> s
services[].<subscriber|monitor>.inst i
services[].subscriber.<max_groups|lan> i?
services[].subscriber.max_bw i? u=B/s m=null = no limit
services[].subscriber.enforce b
services[].subscriber.packages[].vid x
services[].subscriber.packages[].max_groups i?
services[].subscriber.packages[].max_bw i? u=B/s m=null = no limit
services[].subscriber.packages[].profile i
services[].subscriber.packages_total i
services[].<monitor|traffic>.source s
services[].monitor.cur_bw i u=B/s
services[].monitor.<joins|bw_exceeded> i
services[].traffic o m=measured: gem_rx_* every channel on the fibre; to_router_packets what the router's port sent; rates over window_s
services[].traffic.<gem_rx_packets|gem_rx_bytes|rx_kbps|rx_pps|lan|to_router_packets|to_router_pps|window_s|read_s> i?
services_total i
watching.source s
watching.groups[].<port|sources_total|clients_total|report_s> i
watching.groups[].vid i?
watching.groups[].group s p
watching.groups[].tv b m=a TV channel (false: link_local / protocol / outside_list, said in not_tv)
watching.groups[].not_tv s? v=link_local|protocol|outside_list m=null = a TV channel; link_local 224.0.0.0/24, IPv6 scope <= 2; protocol 224.0.1.0/24, 239.255.255.250 (SSDP), IPv6 ff0X:: (permanent); outside_list = the OLT gave a channel list without it
watching.groups[].mode s v=include|exclude m=an IGMPv2 join: exclude, no source
watching.groups[].<sources|clients>[] s p
watching.groups[].imputed_bw i? u=B/s m=G.988's unit: x 8 / 1,000,000 = Mbit/s (6,630,000 = 53 Mbit/s)
watching.groups[].since_s i m=monotonic s of the join
watching.groups[].expires_s i? m=ages out then unless answered (null: no query pending)
watching.groups[].static b
watching.total i
watching.channels i m=the TV channels among every group held (watching.total)
igmp.source s
igmp.<reports|leaves|queries|rate_dropped|refused|failed> i
igmp.malformed i m=frames from the router or the OLT the module could not take: the sum of malformed_why
igmp.malformed_why o m=exception: no IGMP / MLD exception header · tagging · checksum (IPv4) · not_igmp (another protocol) · short (cut) · type (a message type not taken, malformed_type) · direction (a query from the router, a report from the OLT, IGMPv1)
igmp.malformed_why.<exception|tagging|checksum|not_igmp|short|type|direction> i
igmp.malformed_type i?
igmp.own i m=the module's own frames on its exception interface (its kernel's IPv6): never parsed, not malformed
igmp.failed_why o m=where failed frames stopped: subscriber (ME 310 / 309) · list (access lists) · bridge · table (ME 281 chain) · memory · forward · query
igmp.failed_why.<subscriber|list|bridge|table|memory|forward|query> i
igmp.outside_table i m=joins outside ME 281's address table: sent to the OLT, never opened to the router
igmp.query_vids o m=the VLANs the OLT's queries came on (vid untagged = untagged or priority-tagged), the first 8 in first-seen order, each with its count: the evidence for the TV's VLAN where the OLT names none; for reports and agents, never a page
igmp.query_vids[].vid x
igmp.query_vids[].queries i
igmp.query_vids_other i m=queries on a VLAN past the first 8
igmp.failed_last o? m=the last frame whose processing failed (null: none since the start): step (as failed_why), request (the driver request that failed in it, null: none failed), rc, at_s (the core's clock) — a join that made no forwarding entry
igmp.failed_last.step s
igmp.failed_last.request s?
igmp.failed_last.<rc|at_s> i
updated_s i? m=monotonic s of the last write

[doc.slot_verify] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/slot_verify.SLOT.json | key slot_verify
version i
verdict s
<slot|mtd> i?
dev s
running b
<committed|valid> b?
retired b
<offset|size> i
kernel o?
kernel.name s
kernel.size i
kernel.header_crc_ok b
kernel.data_crc_ok b?
rootfs.type s?
rootfs.<offset|bytes> i?
rootfs.superblock_crc_ok b?
rootfs.<walked|complete> b
rootfs.<dirs|files|links|other|file_bytes|unreadable|decoded_extents|extents_too_big> i
rootfs.unreadable_paths[] s
overlay o?
overlay.<offset|bytes> i
overlay.kind s?
ecc.part s?
ecc.<supported|requested|scanned|complete> b
ecc.regions[3].region s
ecc.regions[3].<units|eccdi|eeccd|eecc|unreadable> i
ecc.first_event i?
compare o?
compare.<done|file_unusable> b
compare.bytes i
compare.equal b?
compare.first_difference i?
<proves|cannot_prove|errors>[] s
<read_bytes|cost_ms> i

[doc.omcid] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/omcid.json | key omcid
version i
config s
mib.<template|path|error> s?
mib.source s v=uci|persona|auto|argv|default m=who named the MIB template: uci = gpon.onu.mib_file; persona = the base's own (help profile); auto = by the port type in force
mib.transforms[] s
mib.loaded b?
mib.mes i?
mib.builds i
mib.edits.<moved|values|identity|added>[].class i
mib.edits.moved[].<from|to> i
mib.edits.<values|identity|added>[].instance i
mib.edits.<values|identity>[].attr i
mib.edits.values[].hex s
mib.edits.identity[].hex s p
mib.edits.truncated b
omcc_version.value i m=the OMCI version omcid runs (gpon.onu.omcc_version, else 160); the OLT reads persona.json persona.cells[] row omcc, in_force
omcc_version.source s v=uci|default|argv
omcc_version.rejected s? m=a stored omcc_version omcid does not know, named by the validator's words (never its text): ignored as if empty
omcc_version.presented i
omcc_version.presented_from s
omcc_version.learned o?
omcc_version.learned.<value|for|was> s?
omcc_version.learned.<state|why> s
iop_mask.value i
iop_mask.source s
td_unit o? m=The unit the OLT's speed limits (ME 280 CIR / PIR) are read in, who chose it and why; null until an OLT-G Set or a descriptor decided it since the MIB was built or reset
td_unit.unit s v=kbit|bytes m=kbit: CIR / PIR x125 (the OLT's numbers are kbit/s); bytes: as G.988 states
td_unit.by s v=owner|line|model|default m=owner: the custom profile's iop_mask (or -i / the CLI's ims) with bit 0x10 set — an owner's mask without it states nothing about the unit; line: what the OLT showed (its OLT-G vendor id, the OMCC version and ONU-G vendor id presented, a limit too large for kbit/s); model: the model's iop_mask; default: bytes
td_unit.why s v=default|stated|huawei_kbit|huawei_omcc|huawei_omcc_open|huawei_vendor|other_olt|too_large m=huawei_kbit: a Huawei OLT, the ONT presented as HWTC at OMCC 0x80, no limit above 2,500,000 (kbit/s on three OLTs recorded); huawei_vendor: the same with another ONT vendor id (bytes: PTIN recorded on one OLT, any other vendor read so on that one case); huawei_omcc: 0x85 / 0xA0 (bytes, recorded); huawei_omcc_open: a version no line shows (bytes, the standard's unit, OPEN); the others: bytes per second
td_unit.text s m=the reason in one English line (the Connection page shows it)
td_unit.olt_vendor s? m=the OLT-G vendor id the OLT wrote this MIB session (null: none yet)
td_unit.onu_vendor s m=ONU-G attribute 1 as the OLT reads it (a key: a Huawei OLT sends kbit/s at 0x80 to HWTC only)
td_unit.omcc i m=ONU2-G attribute 2 (the OMCC version) as the OLT reads it
td_unit.largest i m=the largest CIR / PIR of the MIB's traffic descriptors as sent (above 2,500,000 no kbit/s reading is possible)
lct.port i?
lct.device s?
lct.source s
log.level i?
log.<level_source|target_source> s
log.level_rejected s? m=a stored omci_log_level that is not a level, named by the validator's words (never its text): omcid uses level 3
log.target s?
identity.vendor_id s? m=gpon.onu.vendor_id as read where the validator takes it; null when absent or refused (owner.json names a refused one)
identity.ont_version s? p m=gpon.onu.ont_version as read where the validator takes it; null when absent or refused (owner.json names a refused one)
identity.equipment_id s? p m=gpon.onu.equipment_id as read where the validator takes it; null when absent or refused (owner.json names a refused one)
identity.applied b
identity.me6 s
identity.<sources|presented> o?
identity.sources.<vendor_id|equipment_id|ont_version|tm_option> s
identity.sources.<sw_version|logical>[2] s
identity.presented.logical[2] s? s
interface.reload i
interface.ubus b
start.kind s v=boot|restart|respawn m=boot = the boot's first omcid; restart = another omcid ran in this boot (restarted); respawn = started again after a crash
start.line_cycled b
start.dying_gasp_result s? v=off m=the Dying_Gasp of this start's line cycle: always off, a re-registration sends none (the OLT re-admits a quick return sooner without it); null = the line was not cycled
start.mono_ms i m=when this omcid started: CLOCK_MONOTONIC ms of this boot, stored once (the agent's omcid_start event)
reregistrations.count i m=in-process re-registrations since this omcid started (active: one runs now)
reregistrations.active b
reregistrations.last o?
reregistrations.last.mono_s i
reregistrations.last.by s? m=config_onu | luci | SIGHUP | olt-fw-activate | olt-change (the OLT's maker changed the stock ONT's mode) | a caller's label
reregistrations.last.reasons[] s m=the options that made it (empty: an explicit re-register)
reregistrations.last.ms i?
reregistrations.last.result s? v=ok|partial|failed m=partial = the line not cycled, or an option refused
reregistrations.last.line s? v=cycled|not_enabled|not_off|failed|unknown
reregistrations.last.credentials s? m=null = not asked; same | set | set_line_off | failed | not_live:WHY (words, never a value)
reregistrations.last.dying_gasp_result s? v=off m=the Dying_Gasp before the line went off: always off, a re-registration sends none (the OLT re-admits a quick return sooner without it); null = the line was not enabled (or the re-registration is running)
last_reload o?
last_reload.mono_s i
last_reload.by s?
last_reload.live[] s m=the options applied at once (no re-registration); refused[] = a value the start would refuse: the running configuration kept
last_reload.refused[].<key|why> s?
last_reload.reregistered b
mib_fallback o? m=null = the MIB was built from the configuration; else that failed (error, line, template) and the MIB runs on `running`
mib_fallback.when s
mib_fallback.running s v=defaults|previous|none m=defaults = the shipped defaults, every gpon option ignored; previous = the configuration before the reload
mib_fallback.<mono_s|rc|omcc> i
mib_fallback.line i?
mib_fallback.<error|template> s?
session.<ploam_state|ploam_prev|since_mono_ms> i?
mib_state.<gen|me_count> i
mib_state.data_sync i m=the MIB data sync counter (ME 2 attribute 1)
mib_state.resets.olt i m=MIB resets by the OLT since omcid started
mib_state.resets.<cli|reregister> i
mib_state.last_reset.mono_ms i
mib_state.last_reset.by s v=start|olt|cli|reregister|onu
mib_state.upload.active b
mib_state.upload.last_mono_ms i
olt.known b
olt.vendor_id s? m=the OLT's maker code as hex (4 ASCII letters, e.g. HWTC Huawei, ALCL Nokia, ZTEG ZTE)
olt.<equipment_id|version> s? p
olt.set_mono_ms i?
start_offset.source s m=which of four sources chose the upstream timing this boot started with: owner (gpon.onu.start_offset set), hint (what worked last with this OLT), maker_default (the usual timing of its maker) or auto (the driver from 0); start = the flag applied (1 the header offset, 0 none, null none); record = the remembered timing and the OLT maker it is for (maker_default refused: it kept grants refused on this line); dropped = the starting timing was dropped this boot
start_offset.start i?
start_offset.why s?
start_offset.<learn|dropped> b
start_offset.record o?
start_offset.record.olt_vendor s
start_offset.record.hint i?
start_offset.record.maker_default x?
omci.<down|answers|send_failed> i
omci.requests i m=omci.down / requests / answers / send_failed since this omcid started: requests moving with no answers = omcid stuck (the monitor restarts it)
omci.sw_download.<start|end> i
detect.down_seen b
detect.cycles i m=the OLT's MIB resets (each starts a set-up cycle); signatures = distinct refusals (class, action, result) in this cycle
detect.cycle s v=none|reset|uploading|provisioned m=the OLT's set-up cycle: reset = a MIB reset came; uploading = a MIB upload followed; provisioned = the OLT went quiet after its writes
detect.<signatures|provisioned|refused|refused_fresh|stalls_routine|o5_silences> i
detect.stalls i m=detect.provisioned / refused (refused_fresh: first of its kind) / stalls (the OLT went silent in a set-up; stalls_routine: after one) / o5_silences = events omcid sent since its start

[doc.persona] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/persona.json | key persona
v i
key s p m=what the OLT sees, resolved (values, shape, answer facts): equal keys = the same profile; model_key = the same without the label values; base.key = the device entry's own content
model_key s
name s? m=the BASE: the stock ONT model in force (the identity's device, or gpon.onu.persona's); null = none
label s? p
oem s? authored
base.by s v=owner|identity|none m=who chose the base; base.option = gpon.onu.persona as read where the validator takes it (rejected: it names no device - its value then null, never quoted - or no section; the identity chooses)
base.local b
base.key s?
base.ident_pad s v=nul|space m=the padding the label texts are laid with for the OLT (the model's; nul where no model states one): space fills what a text leaves with blanks, every label but the vendor id — the label cells' hex show it laid
base.build o? m=the build rule: under a model the identity chose whose device has firmware builds, which build's shape the OLT is shown — null where the rule does not run (no such device, or the owner named the device)
base.build.presented s p m=the version the active image presents (an image version, as the software version cells)
base.build.shape_of s m=the build whose shape is in force: the presented one where the device holds it, else the device's default build
base.build.why s v=owner|olt|default m=what named the presented version: the owner's software version, the version an OLT's pushed image revealed (its pretence in force), else the device's default build
base.build.held b m=false = the presented version names no build of the device: the default build's shape is in force
base.option.value s?
base.option.rejected b
base.table o? m=the device chosen (by the identity or gpon.onu.persona) whose OEM table document did not load: device = its label, error = why; no device persona is in force until it loads (null = none failed)
base.table.<device|error> s
base.matched o?
base.matched.device s p
base.<matched|profile>.label s? p
base.matched.vendor_id s?
base.matched.equipment_id_prefix s? p
base.identity_match b? m=false = the base is not the device the configured vendor id / equipment id name: the OLT may refuse the module; null = no base, or one that names no identity
base.instances o? m=whose instances the OLT is shown and what the model knows of the stock ONT's own: source oem (the model's text is the shape in force, or rows it states are in force) | module (the module's own); known rows | text | no (what the model document holds); held = rows it states are held back (provisional, on a model the identity chose; or an installed model's rows of a class its profile did not have in force where it was exported); words = the model's own words on what its decode did not read (null = none); null = no model in force
base.instances.<source|known> s
base.instances.held b
base.instances.words s? authored
base.instances.value_unknown i
base.profile o? m=the custom profile in use (the section gpon.onu.persona names): name u_NAME, label the owner's text, base the model it is made on (auto, generic or a model's name) — a label or base null when none is set or THE validator refuses it (owner.json names a refused one); null = none
base.profile.name s p
base.profile.base s?
serial_maker_code s?
family o?
family.name s
family.<label|maker|software|answers> s?
family.by s v=model|serial m=what gives the family layer (the OMCI software family the module answers as, under the model): the model's own, else the serial's maker code; the family is never the owner's choice (persona.family null: no family layer)
evidence.match s? v=model|maker|provisional m=the base's evidence: model = the original device's own recorded answers; maker = its family's; provisional = unproven, used only when chosen by name; evidence.lines = lines it is proven on
evidence.lines i
evidence.from l?
evidence.from[] s
evidence.provisional_in_force o?
evidence.provisional_in_force.by s
evidence.provisional_in_force.date s?
fidelity o?
fidelity.<g|k|i|u|z> i
fidelity.<l|s> s
fidelity.p i?
fidelity.<ua|asks>[] s
fidelity.asked_unknown[].attr s
fidelity.asked_unknown[].reads i
cells[] o m=one row per single-valued setting the OLT is shown or the module answers by, in the tables' order (the attribute cells, the shape, the answer policy): the RESOLVED half only — a row's name, form, group and help are key_forms' (config_onu keys), joined by id
cells[].id s m=the row of PROFILE_FIELDS (a cell or a shape row) or of PROFILE_POLICY (a policy row)
cells[].model o m=what the layers under the owner give: value as an owner would type it, hex = the bytes the OLT reads — a label's as laid, its field filled by the padding in force (blanks under a model's ident_pad space, but the vendor id) — null where the row is no attribute or the value is not known
cells[].model.class s v=diagnostic|personal m=the report class of this half's value and hex (the table's report column; a policy row: diagnostic): the half carries it so that a report without consent keeps a diagnostic value and drops a personal one
cells[].<model|in_force>.value s? own
cells[].<model|owner|in_force>.hex s? own
cells[].model.state s v=value|per unit|not known m=per unit = each unit holds its own; not known = no layer states it and words says why
cells[].model.source s v=model|family|module m=which layer gives it: the model in force, its family, or the module's own value
cells[].model.words s? authored
cells[].model.inferred s? authored m=the value is taken from another unit, another operator or a naming rule, not read from this model: these words say which; null = read
cells[].owner o? m=the owner's own value of the row, null = none: store unit (a gpon.onu option) or profile (an item of the custom profile in use); value his text as typed, hex as the module lays it (as cells[].model.hex)
cells[].<owner|in_force>.class s v=diagnostic|personal m=the report class of this half's value and hex (as cells[].model.class)
cells[].owner.value s own
cells[].owner.store s
cells[].in_force o m=what the module presents or runs: value, hex and from (unit, profile, model, family or module: whose value it is); a label's hex and the OMCC version the identity in force presents, as the OLT reads them
cells[].in_force.from s
cells[].same b? m=true = the owner's value equals what the layers under him give in force (his fact switches counted: what would apply were his value removed), by meaning — a label's by its bytes as laid for the OLT; false = it replaces it — the one carrier of an owner's value that replaces the model's; null = no owner value. The row omcc: true only where his version is also the module's own run, 160 (his version is the one the module runs, a model's is presented only)
cells[].runs s? m=what the module itself runs where that differs from what it presents (the traffic management option: template; the OMCC version: the version run, 160 where a model's or a family's other version is presented); null = the same
mode o? m=what the stock ONT does per OLT maker: the mode in force of the model's modes (else the family's), decided on the OLT the module keeps and fixed at each MIB build; a new OLT whose mode differs makes the module re-register into it, as the stock ONT restarts; null = no persona in force states modes
mode.name s
mode.modes[] s
mode.from s v=model|family
mode.mib_known b m=false = the model does not know this mode's MIB: its text of another mode is uploaded as it is
mode.kept_olt o? m=the identification the mode in force was decided on (a family's list: as kept now; a model's: as its last MIB build read it): the OLT's vendor id and version as hex (a request that identifies names no version: spaces; four spaces = an OLT that names no vendor); null = none yet
mode.kept_olt.vendor s
mode.kept_olt.version s p
mode.kept_olt.by s m=what identified the OLT: olt_g = its own OLT-G Set (its vendor id); set N / create N = a request on ME N that only that maker's OLTs send (the model's or family's identify rule)
mode.changed_s i? m=when this omcid last stored a new OLT (monotonic seconds); null = not since its start
facts[] o m=every answer fact the layers state (scope model: the base; family: the family layer): kind, n, items (words / class ids) or rows (a refusal / fixed-answer table), evidence, applied, why not
facts[].scope s
facts[].kind s v=policy|known_classes|absent_classes|success_classes|refusals|fixed_answers|classes|ext_lengths|sink_classes|router_point|sw_images|test_readings|me_types|instances|omcc m=policy = the answer policy a layer states: items SLOT=WORD (unknown_class=4, absent_instance=5, get_undefined=1|3|9_bare|9_masks, table_with_others=all) and the behaviours by name, in the vocabulary's order (the slots, then the behaviours); an item of the custom profile's list policy replaces one slot or behaviour of it, a switch of its list fact names the kind
facts[].n i
facts[].<items|rows> l?
facts[].items[] x
facts[].rows[].class i
facts[].rows[].actions[] s
facts[].rows[].action s
facts[].rows[].<instance|mask|result> i?
facts[].evidence s v=model|maker|provisional
facts[].applied b
facts[].why s? v=provisional|set aside|shape not in force|the profile answers by its own rule|the model states its own|no class set is stated with it|the answer rule is the owner's choice|the model leaves it|not in force where the profile was exported
facts[].switch s? v=+|- m=the owner's switch of this layer and kind (the custom profile's list fact): + applies a provisional statement (why provisional), - sets it aside; null = none
router_advice[] o m=what the router must do outside OMCI for this base (shown; the module applies none)
router_advice[].kind s v=wan_vlan|wan_proto|dhcp_vendor_class|dhcp_client_id|wan_mac_gateway|igmp_version|mtu m=a row carries its kind's own members; required = the line needs it
router_advice[].<vid|v|bytes|lines> i
router_advice[].<tagged|required> b
router_advice[].<proto|form|evidence> s
router_advice[].text s authored
library.file s
library.loaded b
library.error s?
library.<devices|stacks> i
library.local[] o m=each local profile document of the owner (/etc/omci-ng/models/x_<name>.json): loaded, or error = why it is not in the library (it costs no other profile); a file of another name is not listed
library.local[].file s
library.local[].<name|error> s?
library.local[].loaded b
not_delivered[].class i m=items the OLT has set up (an ME in the MIB, or a stored request) that the module only stores
not_delivered[].name s? authored
accepted_unapplied i m=requests answered done or as present without being carried out since the profile came into force; by design, not a fault: the OLT received success
accepted[].<class|instance|count|last_s> i
accepted[].action s
accepted[].result i m=the answer omcid would have given; the OLT received success, never this
refused_total i
refused[] o m=writes the module drives and could not fit (cause driver, memory, mib_full); the OLT received result unless the answer rule is promiscuous; the service that needs it is not delivered
refused[].<class|instance|result|count|last_s> i
refused[].name s? authored
refused[].action s
refused[].cause s v=driver|memory|mib_full
presented[] o m=instances the OLT is shown that the module does not run: its model's rows state them at ids the module does not hold; answered and stored from their image, nothing driven; value_unknown = bytes no source gave (zero)
presented[].<class|instance|value_unknown> i
presented[].kind s v=shown|bound
presented[].uploaded b
presented[].engine i? m=a bound entity's instance in the module (the OLT knows it as `instance`); null for one shown alone
presented[].hw i? m=a bound entity's hardware index (a queue's egress queue, a scheduler's index, a T-CONT's egress port: the low byte of `engine`); null for one shown alone
not_run[] o m=what the OLT configured on a QoS entity the module presents (a bound T-CONT, queue or scheduler, or one shown alone) that it answered and keeps but does not run as asked: attrs the attributes, why refused (the module refused it, the OLT was answered done) | stored (kept, the hardware keeps its set-up: a policy, a queue's scheduler or port) | shown_only (no hardware behind it) | carried (a pointer carried on another queue) | nowhere (a pointer at what the module cannot run); empty while the model binds nothing
not_run[].<class|instance> i
not_run[].attrs[] i
not_run[].why s v=refused|stored|shown_only|carried|nowhere
not_run_more i m=entries past the record's bound (96), not listed

[doc.owner] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/owner.json | key owner
changes[] o m=one row per option set (but gpon.onu.persona: persona.json base.option) and per item of each list of the custom profile, in the list's order, and one more per list naming the items past its most: uci (the option or the list), n (the item's place in its list from 0; null for an option), value (the text only where the validator takes it, else null), field (the row of the identity it changes; null where it names none), state, why; changes_n = the applied ones
changes[].<uci|class> s
changes[].n i?
changes[].value s? own
changes[].<field|why> s?
changes[].state s v=applied|same|refused|unused
changes_n i

[doc.omci_stats] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/omci_stats.json | key omci_stats
page.created_s i
page.attaches i m=omcid processes that counted in this boot (2 = one restart); page.created_s = when counting began
down.messages i m=down = OLT to module, up = module to OLT: messages, last_s (monotonic s of the last; 0 none), ar requests, ak answers, neither notifications, extended, errors (answers with a result other than 0), actions[N] by message type and results[N] by result code (help terms)
down.<last_s|ar|ak|neither|extended|errors> i
down.actions[32] i
down.results[16] i
up.<messages|last_s|ar|ak|neither|extended|errors> i
up.actions[32] i
up.results[16] i
short i m=short / other_dev = frames too short / of another device id; send_fail = sends the driver refused
<other_dev|send_fail> i
mib.<resets|last_reset_s|uploads|last_upload_s> i
me.2.create i m=me.CLASS = the OLT's create / delete / set requests on that class, err = its refused answers (other: every class not named)
me.<2|7|47|84|130|131|171|256|257|262|266|268|other>.<delete|set|err> i
me.<7|47|84|130|131|171|256|257|262|266|268|other>.create i
last_errors[].direction s m=the newest 16 answers with a result other than 0, newest first
last_errors[].<class|instance|action|result|clock_s> i
refused o? m=every refused answer of the CURRENT set-up (create / delete / set since the last MIB reset, other actions since omcid started), kept after last_errors moved on; partial = a lower bound, lost / dropped = not counted
refused.partial b
refused.<lost|dropped|cycle_s> i
refused.items[].<class|instance|action|result|n|first_s|last_s> i

[doc.olt_requests] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/olt_requests.json | key olt_requests
counts.<requests|remote_debug_sets|remote_debug_commands|sw_download_starts|sw_download_ends|sw_activates|sw_commits|sw_kept|sw_failed> i
remote_debug.executed b
remote_debug.last o?
remote_debug.last.<seq|class|instance|action|result|up_s> i
remote_debug.last.<kind|what> s
remote_debug.last.<format|wall_s> i?
remote_debug.last.<command|note> s? p
recent[].<seq|class|instance|action|result|up_s> i
recent[].kind s v=remote_debug|sw_download m=remote_debug = an ME 158 command from the OLT: answered, NEVER run
recent[].what s v=set|start|end|rejected|crc_mismatch|size_mismatch|timeout|aborted|activate|commit
recent[].<format|wall_s> i?
recent[].<command|note> s? p
sw_download.mode s v=pretend|refuse m=pretend = the OLT's push runs into RAM and its Activate / Commit are answered done, nothing installed (gpon.onu.olt_fw_download)
sw_download.<started|kept> b
sw_download.state s v=idle|downloading|stored
sw_download.<instance|window|declared_size|capture_mem_kb|start_up_s|end_up_s|start_wall_s|end_wall_s> i?
sw_download.<extended|crc_ok> b?
sw_download.<source|crc_olt|crc_ours|not_kept|capture_reason> s?
sw_download.<received|windows|bad_windows> i
sw_download.outcome s v=none|stored|crc_mismatch|size_mismatch|timeout|aborted|rejected|refused m=stored = CRC and size right: stored and valid, with a version or without (version_source null); rejected = right bytes, not stored: shorter than 64 (version_why too_short), or the same image without a readable version that the OLT had activated before; crc_mismatch with bad_windows > 0 = sections lost
sw_download.path s? m=the kept RAM copy (with capture kept): there until a reboot or the next push; copy it off over ssh
sw_download.capture s v=none|writing|kept|not_kept|dropped|removed m=the copy kept in RAM; capture_reason: memory_admission (at the push's start the free memory was under the image + 11,152 kB) | memory_pressure (deleted: the free memory fell under 9,104 kB) | memory_unknown | capture_error | download_ended | empty_image — whether a copy is kept changes nothing the OLT sees
sw_download.<sha256|version|tail24> s? p
sw_download.<uimage|cramfs|sink> o?
sw_download.uimage.magic_ok b
sw_download.uimage.<arch|os|type|comp|time|data_size|load|entry|header_crc|data_crc> i
sw_download.uimage.name s p
sw_download.image_format s? v=uimage|cramfs|unknown|hwnp|zte_header|copyright_header|skyworth_hdr2|skyworth_g7220|vsol_header|mitrastar_header|sercomm_tail|dlink_tar m=the format the image was read as, from its own bytes; unknown = none the module knows (first_bytes names it); null before the End
sw_download.version_source s? v=uimage_trailer|cramfs_sys_cfg|hwnp_derived|header_field|tail|shape|owner m=where version came from: a format reader (uimage_trailer, cramfs_sys_cfg, hwnp_derived, header_field, tail), shape = the one string of the presented versions' shape the scan found, owner = gpon.onu.olt_fw_version; null = no version: version_why says why
sw_download.version_why s? v=not_kept|no_known_format|cramfs_malformed|truncated|no_sys_cfg|sys_cfg_unreadable|no_swver|swver_too_long|read_error|limit|stream_passed|no_field|release_not_derived|shape_ambiguous|too_short m=why no version was read (null: one was): no_known_format = no format reader knows the image and the shape scan found none; shape_ambiguous = several different candidate strings; too_short = a push under 64 bytes (outcome rejected); set gpon.onu.olt_fw_version to give the version
sw_download.cramfs.<offset|fs_size|files> i
sw_download.cramfs.endian s
sw_download.version_derived b? m=true = version was DERIVED from a longer release string (an HWNP V<d>00R<ddd>C<dd>SPC<ddd> -> V<d>R<ddd>C<dd>S<ddd>), not read as such; null: no version
sw_download.release s? p m=the HWNP release string as the image states it (the source of a derived version); null: none
sw_download.first_bytes s? m=the image's first bytes in hex (up to 4), whatever its format: what names an unknown one; null before a stored or rejected End
sw_download.kept_as s? v=ram|stream|ram_and_stream|none m=how the pushed image left the module: a RAM copy (capture) and / or a reader that got it whole from the stream (omng olt_image follow, the sink); none = capture_reason / stream.truncated_why say why
sw_download.stream.<readers|bytes> i
sw_download.stream.state s v=off|streaming|complete|truncated m=off = no reader when the push started; truncated = every reader fell behind and lost the copy (the push itself went on)
sw_download.stream.truncated_why s?
sw_download.stream.truncated_at i?
sw_download.sink.target s? p
sw_download.sink.state s? v=waiting|sending|done|failed m=the transport gpon.onu.olt_image_sink names (credentials never shown); failed = error says why
sw_download.sink.bytes i
sw_download.sink.error s? m=why the sink failed: the transport's exit, a URL it refuses, 30 s without finishing; the target never with credentials
pretend.active b m=the module REPORTS the OLT's image as running / committed (ME 7); it never installs it
pretend.<running|committed|since_wall_s> i?
pretend.images[].<instance|size> i
pretend.images[].<version|sha256> s p
remote_control.watching b
remote_control.dropped i
remote_control.items[].class i m=writes the OLT sent on a remote-control class (ME 245, 65437): recorded, never carried out
remote_control.items[].<instance|action|n|first_s|last_s> i
remote_control.items[].olt s? p
logical_id_check.status i? v=0-4 m=the OLT's own verdict on the LOID: 0 not checked · 1 accepted · 2 unknown LOID · 3 wrong password · 4 another ONU uses it; null = it wrote none
logical_id_check.meaning s?
logical_id_check.n i
logical_id_check.<first_s|last_s> i?

[doc.model_report] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng agent model_report --json | bare
ok b
code s
v i
report s
ready.ok b m=true = the line in O5 for need_o5_s seconds without a break and an internet service delivered: LuCI offers the report
ready.need_o5_s i
ready.why s?
model.<device|model_key|family|mode> s?
build.revision s?
fidelity o? m=persona.json persona.fidelity as it is: the library's statement of the model (help model); null with no model
fidelity.<g|k|i|u|z> i
fidelity.<l|s> s
fidelity.<ua|asks>[] s
fidelity.asked_unknown[].attr s
fidelity.asked_unknown[].reads i
asked_unknown l?
asked_unknown[] o m=of the model's unknown attributes, those this line's OLT read: attr CLASS.ATTRIBUTE, reads = Gets naming it
asked_unknown[].attr s
asked_unknown[].reads i
olt.vendor s? m=the OLT's 4-letter maker code as the OLT wrote OLT-G
olt.version s? p m=the OLT's version as the OLT wrote OLT-G: personal, only with --personal (never in the public report)
olt.equipment_id s? p m=the OLT's equipment id as the OLT wrote OLT-G: personal, only with --personal
line.<ploam|hours_o5|reregistrations> i?
line.o5_s i? u=s m=seconds in O5 without a break (omci_ngd's ploam_state)
services l?
services[].<role|purpose|delivered> s
services[].internet b
requests l?
requests[] o m=the OLT's requests since omcid started, summed by class and action (olt_asked.json)
requests[].<class|n> i
requests[].action s
requests_cut b
original_is_model s v=yes|no|unknown

[doc.olt_asked] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/olt_asked.json | key olt_asked
since_s i m=the record began (omcid's start)
rule s v=default|strict|promiscuous m=the answer rule in force, in this document's own words (doc:persona: the persona.cells[] row unsupported, in_force: default | refuse | success)
persona s?
requests i
retransmitted i m=the same TCI again (an answer lost or late)
mib_resets i
last_reset_s i?
totals.<carried_out|kept|as_oem|refused|owner> i
rows_dropped i
rows_evicted i m=carried_out rows replaced (192 rows full)
classes_dropped i
asked[].<class|mt|n|first_s|last_s> i
asked[].name s?
asked[].action s m=the message type's name (create, set, get, test, mib_reset ...); mt its number
asked[].answer s v=carried_out|kept|as_oem|refused|owner m=kept = answered done, never driven; as_oem = answered as the operator's device would; owner = a row of gpon.onu.persona_answer answered it, nothing carried out
asked[].result i? m=the OMCI result the OLT got (null: none asked)
asked[].why s? v=processing|not_supported|parameter|unknown_class|unknown_instance|busy|exists|attribute|other|driver|memory|mib_full|oem_refuses|own_entity|oem_lacks_class m=refused only: driver/memory/mib_full = did not fit; oem_refuses = the stock ONT refuses it too; own_entity = ME 2/7/256/257; oem_lacks_class = the stock ONT lacks the class; else the result's meaning
asked[].instances o m=the first 4
asked[].instances[] i
asked[].instances_more b
asked[].after o? m=refused only: the OLT's next request: the same (retried), a MIB reset (reset), other (moved_on); last_before_reset = the newest refusal before a reset
asked[].after.<retried|moved_on|reset|last_before_reset> i
asked[].row s? m=the gpon.onu.persona_answer row that answered these requests; null on every other entry
expects[].<class|creates|deletes|tests|first_s|last_s> i
expects[].name s?
expects[].read o m=attribute number -> times read
expects[].<read|written>{} i
expects[].written o m=attribute number -> times set
expects[].test_select o m=each distinct Test's first content byte
expects[].test_select[] i
expects[].test_select_more b

[doc.library] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/library.json | bare
v i
devices[].name s m=what gpon.onu.persona and try profile:NAME take (besides auto and generic)
devices[].label s? p
devices[].oem s? authored
devices[].family s? m=the family the model states (a name of families[]); null = it states none and the unit's serial decides
devices[].grade s v=model|maker|provisional m=the model's evidence grade; an installed model document is provisional
devices[].evidence_from l?
devices[].evidence_from[] s
devices[].lines i m=lines it is proven on
devices[].operators[] s authored
devices[].auto b m=the configured vendor / equipment ID chooses it without being named
devices[].installed b m=an installed model document (omng profile import), not one the firmware ships: its oem, lines, operators, router advice and cells are not listed (they are its owner's)
devices[].service_point o? m=where the model delivers service: class 11 (PPTP) or 329 (VEIP); null with words when its own MIB layout states none; null itself when the model states no shape (the module's own port type, or the owner's choice)
devices[].service_point.class i?
devices[].service_point.words s?
devices[].cells[] o m=the cells the model states, what the picker ranks, groups and searches by (id, value, state): a row's name and cell are key_forms', joined by id; a model's hex, words and inferred are the model in force's or a draft's (persona.cells[].model), never the index's
devices[].cells[].id s
devices[].cells[].value s?
devices[].cells[].state s v=value|per unit|not known
devices[].router_advice b
devices[].instances o m=what the model knows of the stock ONT's own instances: known rows | text | no (a model's own words are in its rows, read for the model in force: persona.json persona.base.instances.words)
devices[].instances.known s
devices[].<g|k|i|u|p|z> i?
devices[].<l|s> s?
families[] o m=every OMCI software family of the library: name (what an entry's family names), label, maker, software
families[].name s
families[].<label|maker|software> s?
actions[] s m=actions[] = the ACTION words an answer row of the custom profile's list answer takes
fidelity_asks{}.<where|doc> s
fidelity_asks{}.family s authored
fidelity_asks{}.cmds[] s authored
fidelity_asks{}.private b

[doc.unit_env] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng unit_env plan --json | key unit_env
version i
verb s
archive.snapshot s
archive.<snapshot_why|image> s?
unit.<same|chip_read|conflict> b
unit.<basis|calibration|chip|factory_serial> s
identity.restored b
identity.refused s?
files.<kept_own|edited>[] s
files.<installed|skipped|failed> i
env[].<name|class|action|reason> s
conflicts[] s
uboot_refused s?
env_write.changes i
env_write.<attempted|written> b
env_write.error i?
env_write.why s?
<ui_menu|eeprom|result> s

[doc.unit_env_vars] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng unit_env plan --json | key unit_env_vars
version i
vars[].<name|class|same_module|other_module> s
vars[].in_snapshot b

[doc.unit_env_reset] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/unit_env_reset.json | key unit_env_reset
version i
<verb|boot> s
slot.<running|committed> i?
marker.<present|this_slot> b
marker.<slot|stage> i?
<serial|eeprom> s
lct.<address|netmask> s
other_slot.<asked|present|erased> b
other_slot.slot i?
other_slot.blocks i
overlay.<present|erased> b
overlay.blocks i
env[].<name|class|action|reason> s
env_write.changes i
env_write.<attempted|written> b
env_write.error i?
env_write.why s?
refused s?
result s

[doc.unit_env_envtest] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/unit_env_envtest.json | key unit_env_envtest
version i
<verb|mode> s
patterns[] s
gate.state s
gate.ok b
gate.refused s?
device.<blocks|block_size> i
device.booted i?
device.copies[].<copy|block|flag> i
device.copies[].valid b
rebuild.<vars|used|residue> i
rebuild.refused s?
blocks[].<block|patterns|erase_ms|program_ms> i
blocks[].<role|result> s
blocks[].<holds_data|slow> b
blocks[].why s?
env_write.writes i
env_write.error i?
env_write.why s?
refused s?
result s

[doc.unit_env_calgate] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng unit_env calgate --json | key unit_env_calgate
version i
<verb|state> s
valid b
refused s?
result s

[doc.stick_id] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omng stick_id --json | key stick_id
version i
board.verdict s v=certain|converted_layout|likely|conflicting|unknown m=certain = U-Boot and the flash map name one row (or U-Boot with its row's converted map and that conversion's boot settings: board.converted); converted_layout = the row's U-Boot with exactly its converted map (this firmware's layout) but other boot settings: the board by its U-Boot; likely = one of the two matches; conflicting = they name two rows; unknown = neither
board.<id|name> s?
board.<models|fits>[] s
board.uboot.read b
board.uboot.<dev|sha256|release|match> s?
board.uboot.bytes i?
board.flash_map.source s
board.flash_map.<mtdparts|match> s?
board.flash_map.sizes_k[] i?
board.converted b m=true = this board's U-Boot with the flash map and boot settings of its layout conversion (the G-010S-A after g010sa.sh): the map is that conversion's, never another board's
board.model s? m=the one name to call this unit by: the board's model whose maker the factory marks name, else the one whose maker's MAC prefix the board's factory record holds, else the only model its EEPROM fits; null = not decided (board.name stands)
board.model_basis s? v=maker|factory_oui|eeprom
board.factory_record s? v=read|crc_bad|wrong_size|not_read m=the board's factory record (a partition its boot loader keeps: the T&W board's SECTION_EGIS), read-only: read = whole and its own checksum right; null = the board has none
board.factory_oui s? m=the MAC prefix (XX:XX:XX, a registry prefix) of the MAC in that record; null = not read
eeprom.verdict s v=chip|emulated|undecided|not_measured m=from the EEPROM driver's check of the router's own I2C bus at start, before the emulation answered: chip = another device answers at 0x50, emulated = nothing does, undecided = no clear answer, not_measured = no check, or one that could not drive the bus (in both the emulation listens and decides on the router's first read)
eeprom.basis s v=census|none
eeprom.census o? m=what answered the router's I2C bus at start: a0 = address 0x50, a2 = 0x51, each free|occupied|unknown; null = the driver measured nothing
eeprom.census.<a0|a2> s
eeprom.chip_valid b? m=the A0h bytes read from the device at 0x50 hold module data (the SFF-8472 identifier 03h 04h): true / false; null = nothing read
eeprom.chip_cc_ok b? m=both checksums of those bytes are right (CC_BASE, CC_EXT); false with chip_valid true = module data with a wrong checksum (a write cut short), still the chip; null = nothing read
eeprom.chip_br i? m=what the physical EEPROM chip states to the router (only when eeprom.verdict is chip; null = not read): A0h byte 12, the nominal bit rate in units of 100 MBd
eeprom.chip_diag i? m=the chip's A0h byte 92, the diagnostic monitoring type: bit 6 set = digital diagnostics implemented (a router that follows SFF-8472 reads the live readings at A2h only then, and only with eeprom.chip_sff8472 not 0)
eeprom.chip_sff8472 i? m=the chip's A0h byte 94, its SFF-8472 compliance: 0 = no digital diagnostics page (A2h)
eeprom.contention o m=[A0h, A2h]: transactions in which another device drove the I2C line while the emulated EEPROM answered (the emulation stopped and listened again)
eeprom.contention[2] i
safety s v=collision|ok|unknown m=collision = on one bank a contention followed by two foreign ACKs (another device answers there); ok = checked, no such case; unknown = no check
maker.verdict s
maker.<vendor|name|aka|gserial_vendor|swlog_version> s?
maker.marks[].<id|vendor|text> s
maker.marks[].name s?
maker.gserial_unexpected b
maker.swlog_entries i
user_set.<nserial_vendor|mac_oui|mac_oui_name|preboot> s?
user_set.<nserial_vendor_name|eeprom_vendor|eeprom_part_number|chip_pn|chip_rev|chip_date|image_name|image0_version|image1_version> s? p
user_set.chip_vendor s? p m=the physical EEPROM chip's own vendor name and part number (chip_pn) as it presents them to the router (A0h bytes 20-35 / 40-55): only when eeprom.verdict is chip; whatever its seller programmed, so it never names the board
user_set.chip_oui s? p m=the chip's vendor OUI (A0h bytes 37-39) as XX:XX:XX, revision (chip_rev, bytes 56-59) and date code (chip_date, bytes 84-91) as it presents them to the router: only when eeprom.verdict is chip; null when the field is blank (the OUI 00:00:00, SFF-8472's unspecified)
user_set.chip_sn s? p m=the chip's vendor serial number (A0h bytes 68-83) as it presents it to the router: only when eeprom.verdict is chip; personal like the emulated EEPROM's (sfp_i2c identity.vendor_sn): shown on the unit, never in a report made without consent
env.readable b
env.entries i
errors[] s
cost_ms i

[doc.boot] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/boot.json | key boot
complete b
incomplete s?
steps[].stage s v=early|optic|chain|lan|lct|ocal
steps[].<id|name|replaces|result> s
steps[].start_ms i m=monotonic ms at the step's start
steps[].<ms|rc> i
refused[].<stage|value|used|why> s
refused[].key s m=a driver option of the start-up the option registry refused; refused[].used is the value the start-up gave the driver instead
settings_held o?
settings_held.state s v=unread|restart m=/etc/config/gpon could not be used at the start: the PON line is held down (null: not held); unread = still so, the module runs on defaults; restart = corrected, a restart applies it (why: the options)
settings_held.line i? m=the file's line that is wrong; null: none (missing, empty, no section onu)
settings_held.why s
failsafe_held o?
failsafe_held.until_ms i m=the uptime at which gpon.onu.failsafe_delay lets the PON line go

[doc.assist] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src omci_assist --json | bare
version i
time_s i?
error s
stages[].<id|code> s
stages[].state s v=ok|warn|err|wait|unknown m=five stages in order: light, registered, omci, service, traffic (codes: help assist)
stages[].text s p
stages[].facts ->assist_facts
olt o?
olt.known b
olt.vendor_id s?
olt.<vendor_name|equipment_id|version> s? p
olt.<raw|alu> o?
olt.raw.vendor_id s?
olt.raw.<equipment_id|version> s? p
olt.alu.<platform|release|bytes> s? p
findings[].<id|code> s
findings[].severity s v=err|warn|info
findings[].<stage|applied_mode> s?
findings[].<text|detail> s p
findings[].applied b m=its fix is applied now (applied_mode: how)
findings[].quiet b? m=present and true = it only explains how the module answers the OLT: not a fault
findings[].facts ->assist_facts
findings[].evidence[].code s
findings[].evidence[].text s p
findings[].evidence[].facts ->assist_facts
findings[].fix ->assist_fix
loops.reset_loop b
loops.<deactivations|refused_writes> i
applied_fixes[].<id|kind|key|by> s
applied_fixes[].<code|from|to> s?
applied_fixes[].<tier|time_s|was> i?
applied_fixes[].mode s? v=apply|trial|auto m=auto = the module's own repair (codes: help assist): by module, was = the OMCC version it replaced
last_resort.line s
last_resort.settings[].key s
last_resort.settings[].by s?
attempts[] o m=omci_assist --json only (the report's assist.json): the re-registrations the assistant and the agent API made in the last 24 h, oldest first (help safety: attempts)
attempts[].time_s i m=wall clock (epoch s)
attempts[].age_s i
attempts[].by s v=assistant|agent
attempts[].id s
attempts[].what s v=apply|undo
attempts[].outcome s v=accepted|refused|pending|unknown
guard o?
guard.enabled b
guard.blocked[].what s
guard.blocked[].time_s i?
recording o?
recording.available b
recording.held i?
recording.records i? m=OMCI messages the diagnosis read (null: none read, reason says why)
recording.reason s?
inputs o?
inputs.missing[] s m=documents the diagnosis could not read (not_running: their writer is down): its verdicts are then weaker
inputs.not_running[] s
refusals[].direction s?
refusals[].<class|result> i
refusals[].<instance|action|clock_s> i?
refusals[].<source|meaning> s
refusals[].harmless b m=refusals[] = the newest refused answers, each with its meaning; harmless = a refusal with a known harmless meaning; maker_too = the maker's own devices refuse it too
refusals[].maker_too b
refusals[].text s p

[doc.agent] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/agent.json | key agent
enabled b
open o?
open.id s
open.state s v=applying|trial|reverting|kept
open.by s?
open.note s? p
open.started_s i? m=wall clock (epoch s)
open.revert_in_s i?
open.verdict s v=pending|settling|held|better|same|worse|no-signal
open.changes[].target s
open.changes[].kind s v=uci|env|service|file|cancel|profile|door
open.changes[].effect s? v=reregister|live|next_boot|uboot|action|ui|none|unknown
open.changes[].credential b
open.changes[].<old|new> s? p
open.changes[].text s?
open.changes[].door s? v=goi_config|uboot|slot|identity|wipe
open.changes[].outcome s? v=restored|changed-since|revert-failed
history[].<id|by|why|action> s?
history[].kind s? v=experiment|action|run
history[].by_close s? v=person|timer|boot|switch
history[].<note|argv> s? p
history[].<started_s|closed_s> i? m=wall clock (epoch s)
history[].outcome s? v=kept|reverted|partly|revert-failed|apply-failed|done
history[].verdict s? v=held|better|same|worse|no-signal|undecided|too-short|no-effect
history[].revertible b
history[].rc i?
history[].changes[].target s
history[].changes[].kind s v=uci|env|service|file|cancel|profile|door
history[].changes[].effect s? v=reregister|live|next_boot|uboot|action|ui|none|unknown
history[].changes[].credential b
history[].changes[].<old|new> s? p
history[].changes[].text s?
history[].changes[].door s? v=goi_config|uboot|slot|identity|wipe
history[].changes[].outcome s? v=restored|changed-since|revert-failed
history[].olt o?
history[].olt.says s? m=what the OLT did before vs after the trial, in one sentence (counts and the two windows' lengths)
history[].olt.<before|after> o?
history[].olt.before.window_s i? m=the window before the apply: as long as the trial's time (at most 1800 s)
history[].olt.before.mib_resets i? m=the OLT's MIB reset requests in the window (the OMCI recording)
history[].olt.before.<mib_uploads|answers|internet_services> i?
history[].olt.before.writes i? m=the OLT's Create / Delete / Set / Set-table requests in the window
history[].olt.before.refused i? m=the module's answers with a result other than 0 in the window
history[].olt.before.ploam i? m=the PLOAM state at the window's end
history[].olt.before.delivered i? m=the internet services that reach the router at the window's end
history[].olt.<before|after>.provisioned b?
history[].olt.after.window_s i? m=the apply to the close
history[].olt.after.<mib_resets|mib_uploads|writes|answers|refused|ploam|internet_services|delivered> i?
kept i

[doc.drops] fields
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
src /var/run/omci-ng/drops.json | key drops
<kept|recorded|replaced|before_ms|after_ms|max_ms|now_ms> i
wall_now s?
<wall_off_ms|restarts|samples_5s_taken> i
memory_low b
records[].<id|mono_ms|link_drops|last_trigger_ms|start_ms|end_ms|wall_off_ms> i
records[].state s v=open|closed
records[].trigger s v=o5_exit|host_link_down m=what opened the record: the PLOAM state left O5, or the host link (UNI) went down
records[].wall s? m=UTC time of mono_ms by the clock as the document was written
records[].from i m=o5_exit: the state left (5); host_link_down: the link word before (non-zero = up)
records[].to i m=o5_exit: the state entered (0-7: 2 = the OLT deactivated, 6 = signal lost); host_link_down: 0
records[].<port|closed_ms> i?
records[].exits i m=O5 exits inside the window (a second exit extends it: 120 s after the last, 600 s after the first at most)
records[].restarted b m=omci_ngd restarted while the record was open: entries of that gap are missing
records[].clock_moved_ms i m=the clock moved since the record's last update (NTP set or stepped it)
records[].<timeline|ploam|alarms|link|optic_states|omci>[].mono_ms i
records[].<timeline|ploam|alarms|link|optic_states|omci>[].wall s?
records[].<timeline|optic_states>[].state i
records[].timeline[].previous i
records[].ploam[].<last_ms|count|id> i
records[].<ploam|omci>[].dir s v=ds|us
records[].<ploam|alarms|optic_states>[].name s
records[].ploam[].onu_id i?
records[].ploam[].secret b
records[].ploam[].info s m=the decode; an Assign_ONU-ID / Serial_Number_Mask / Disable_Serial_Number adds target=self|other|unknown: whether the serial was this module's; another module is named neighbour=A, B … (the order this boot first saw it: the same module, the same letter), never by its ONU-ID or maker
records[].ploam[].maker s? m=the 4-letter maker code of the serial the message carried, this module's or another's (never the serial)
records[].alarms[].<source|kind> s
records[].alarms[].code i
records[].alarms[].set b
records[].link[].kind s
records[].link[].<port|index|old|new|speed|duplex> i?
records[].omci[].<last_ms|seq|tid|action|cls|inst|flags|len> i
records[].omci[].count i m=messages in this entry: a stream of MIB upload next / Get all alarms next / Get next / Download section is one entry
records[].omci[].<action_name|result_name|origin> s?
records[].omci[].<ar|ak> b
records[].omci[].<result|mask> i?
records[].<samples_5s|samples_min> ->drop_samples
records[].lost.<timeline|ploam|alarms|link|optic_states|omci|omci_unreadable|samples_5s|samples_min> i

[doc.defs] shared objects the doc.* topics point at (->NAME)
L: path type [class] [u= v= m=]; i int n number s string b bool x int|str, ? or null; o o? l? a member; ->NAME in doc.defs; <x|y> each; class p personal s secret own (none: diagnostic). What it holds, who writes it, when: help docs
assist_facts.<copies|deactivations|refused_writes|delivered|not_delivered|unclear|omcc|want|forwarded|arrived|channels|accepted|stored|stored_writes|unlisted|age_s|ago_s|answers|before_resets|bits|class|conflicts|count|current|cycles|cycling_s|delay_s|down_kbps|down_kbps_as_kbit|down_pps|dropped|errors|failed|failed_requests|first_s|first_time_s|gem_index|gem_port|guard|high_dbm|instance|iop_mask|last_s|last_time_s|loops|low_dbm|mask|max_instance|messages_down|mgmt_vlan|mib_resets|mib_uploads|multicast|multicast_services|o5_leaves_10min|offer|on_our_port|onu_id|paths|ploam_timeout_1_ms|pointer|devices|unknown|pbit|previous_alloc|quick|raise_ms|reads|refused|refused_shown|resets|result|samples|secs|sends|seq|silence_s|since_o5_s|since_s|slot|status|t1|t2|t3|tcont|time_s|uni|uni_class|unicast|untagged_services|up_kbps|up_kbps_as_kbit|up_pps|veip|verdicts|vid|vlan|window_s|write_errors|writes|written> i?
assist_facts.<key|presented_vendor|id|role|name|label|unsupported|answer|basis|case|decided_by|error|fallback|fix_applied_as|g988_name|group|has|how|in_effect|iop_source|iopmask|kind|los_source|mode|olt_fw_guard|olt_vendor|outcome|outranked|owner|rule|text|device|prio|reason|rx_source|source|split|stop|upstream|upstream_reason|virtual|wants|what|why> s?
assist_facts.router_point o?
assist_facts.router_point.<class|inst> i
assist_facts.router_point.source s?
assist_facts.router_point.held b
assist_facts.router_point.why s
assist_facts.router_point.plan[].<port|bridge|class|inst|services> i
assist_facts.router_point.plan[].present b
assist_facts.<gems|attributes|error_classes|gem_indices|gem_ports|harmless_refused|identity_reads|identity_refused|rules|slots|vids>[] i
assist_facts.<lost|duplicates|carried_by|actions|missing|not_running|programs|settings|virtuals>[] s
assist_facts.<requests|names|check|classes|items>[].class i
assist_facts.<requests|items>[].<instance|count> i
assist_facts.<requests|items>[].action s?
assist_facts.<names|items>[].name s?
assist_facts.<action|state|uvlan> x?
assist_facts.<alu_profile|collides|granted|harmless|id_assigned|includes_page|incomplete|listed_in_mock_mibs|los|maker_answers_done|maker_refuses|mode_mismatch|olt_known|on|over|overridden|recording|router_own|serial_sent|setting_used|splittable|stick_item|tag_added|tvlan_set|valid|version_empty|version_set|watching|your_vlan_settings> b?
assist_facts.alu_release.<platform|release|tables> s
assist_facts.check[].<instance|mask|result|sends> i?
assist_facts.check[].<action|answer> s
assist_facts.check[].attributes[] i
assist_facts.check[].owner s?
assist_facts.<chosen|gem_indices|identity_reads> l?
assist_facts.<chosen|groups|pairing|services>[].gem_ports[] i
assist_facts.<chosen|pairing>[].<mapper|path|vid> i
assist_facts.<classes|groups>[].kind s
assist_facts.classes[].<reads|writes> i
assist_facts.classes[].stick_item b
assist_facts.collisions[].<in_effect|paths>[].gem_ports[] i
assist_facts.collisions[].in_effect[].<mapper|path|vid> i
assist_facts.collisions[].<mappers|vids>[] i
assist_facts.<collisions|pairs>[].me171 i
assist_facts.collisions[].paths[].<mapper|path> i
assist_facts.collisions[].paths[].vid x?
assist_facts.collisions[].<prio|split> s
assist_facts.collisions[].tag_added b
assist_facts.collisions[].vlan i
assist_facts.<fields|groups|services>[].id s
assist_facts.fields[].<sent|setting> s p
assist_facts.fields[].seq i
assist_facts.fields[].from s?
assist_facts.groups[].classes i
assist_facts.<groups|services>[].role s
assist_facts.<isp|olt|profile|sent|setting> s? p
assist_facts.items[].cause s? v=driver|memory|mib_full m=omcid.refused: why the module could not carry out the OLT's request (the hardware had no room, short of memory, no room for another item)
assist_facts.asked i? m=omcid.accepted: the OLT's questions about items the module does not have, answered as a device that has them would
assist_facts.limits[].<dir|service> s
assist_facts.limits[].<kbps|kbps_as_kbit|td|via> i
assist_facts.meet.<ethertype|inner_tpid_de> x?
assist_facts.meet.<inner_prio|inner_vid|tags> i
assist_facts.observed.<down_kbps|samples|up_kbps|window_s> i
assist_facts.observed.gem_ports[] i
assist_facts.observed.group s
assist_facts.pairs[].meet.<ethertype|inner_tpid_de> x?
assist_facts.pairs[].meet.<inner_prio|inner_vid|tags> i
assist_facts.pairs[].rules[] i
assist_facts.pairs[].service s
assist_facts.advice[].kind s v=wan_vlan|wan_proto|dhcp_vendor_class|dhcp_client_id|wan_mac_gateway|igmp_version|mtu|igmp_proxy|tv_firewall|mld_version|igmp_snooping m=router.advice: one row per thing the router must do, from every source; one kind may have several rows (one TV proxy per VLAN)
assist_facts.advice[].required b
assist_facts.advice[].evidence s? v=olt|model|maker|provisional m=router.advice: the row's source: olt = the OLT's set-up of this line (the TV rows), else the device entry's grade; for each kind only the strongest source's rows are kept, in this order
assist_facts.advice[].<lines|vid|v|bytes> i?
assist_facts.advice[].<tagged|internet> b?
assist_facts.advice[].<proto|text|form|net> s?
assist_facts.advice[].services[] s
assist_facts.advice[].replaces o m=router.advice: the weaker source's rows of this kind that gave way to this one (its evidence and its own values), on the kind's first row; absent when none
assist_facts.advice[].replaces[].<evidence|proto|text|form|net> s?
assist_facts.advice[].replaces[].<vid|v|bytes> i?
assist_facts.advice[].replaces[].<tagged|internet> b?
assist_facts.reached.<gem_port|up_kbps> i
assist_facts.reached.source s
assist_facts.router_vid x? m=svc.pbit_gap: the router's form of the operator VLAN (a VLAN id, or untagged)
assist_facts.rx_dbm n?
assist_facts.service.roles[] s
assist_facts.service.router s
assist_facts.services[].<delivered|why|source|text> s
assist_facts.services[].<ds|us>[].<olt_vid|router_vid> x?
assist_facts.services[].<down_kbps|gem_index|gem_port|up_kbps|vid> i
assist_facts.services[].<gems|gem_indices|unfollowed>[] i
assist_facts.services[].us[].pcp i?
assist_facts.services[].<idle|multicast> b
assist_facts.services[].prio i?
assist_facts.services[].provisioned b?
assist_facts.services[].roles[] s
assist_facts.services[].router s?
assist_facts.slots o m=svc.pbit_gap: the priorities whose slot in the OLT's 802.1p mapper names a channel (GEM port)
assist_facts.to_pbit i? m=svc.pbit_gap: the priority the fix re-marks the upload to; null: no priority has a channel
assist_fix o?
assist_fix.kind s
assist_fix.tier i?
assist_fix.<effect|risk|label_code|label|tier_label|note> s?
assist_fix.<untested|observe_first|counts_attempts|trial> b
assist_fix.<ask|optional|items>[] s
assist_fix.uci[][] s? p
drop_samples.period_ms i
drop_samples.mono_ms[] i
drop_samples.wall_first s?
drop_samples.m["pon.<state|los>"][] i?
drop_samples.m["optic.<rx_nw|tx_nw|bias_ua>"][] i?
drop_samples.m["gtc.<bip_ps|hec_uncorr_ps|fec_uncorr_ps|drop_ps>"][] i? u=0.001/s
drop_samples.m["pon.us_grant_kbps"][] i?
drop_samples.m["uni.<link|speed_mbps|rx_kbps|tx_kbps>"][] i?
drop_samples.m["cpu.util_pm"][] i? u=permille
drop_samples.m["mem.avail_kb"][] i?
sfp_thr_qp.unit s
sfp_thr_qp.<high_alarm|low_alarm|high_warning|low_warning>.raw i
sfp_thr_qp.<high_alarm|low_alarm|high_warning|low_warning>.value n
sfp_thr_qp.<high_alarm|low_alarm|high_warning|low_warning>.dbm n?

