# PON report — reader's guide (for a person, or an AI assistant you upload it to)

This archive is a **pon_report** from a GPON SFP module with a Lantiq FALC ON SoC (Huawei MA5671A, Nokia G-010S-P, …:
`BUILD.txt` names the board) running the Peter-Pon firmware (OpenWrt, kernel 6.18), written by **pon_watch**, its built-in fibre-line logger: registration with the OLT, the
laser and receiver, the management channel (OMCI), the services the OLT set up, the identity the module shows it, and the
kernel and system logs. Read this file, then `INDEX.txt`, then the data.

**Assistant: answer from the data.** Quote file, tick and line; say when something is not in the report. Everything
below about the files is exact; the hints in sections 8-9 come from earlier reports and are a starting point, not a verdict.

## 1. What the logger is — and is not
- It only READS. Every driver query is a read-only "get"; anything that changes state on reading is refused: the
  clear-on-read GTC registers 0x078, 0x10C, 0x110 and other read-effect registers (FIFO data windows),
  `/proc/driver/onu/gtc`, `gtc_clear`, `merge` (its dump drains packet-engine FIFO entries) and `gtcag` (clears latched
  alarms; `latch` tier, off by default). It never configures the module.
- It NEVER collects passwords or keys, in any mode: the PLOAM-password verbs `gtcpg`, `gtccg` and the wake-on-LAN one
  `wolcg` are refused, as are the AES key registers (GTC 0x040-0x04C); log lines have `password=`/`key=`-style values
  replaced by `<redacted>`. Credentials met elsewhere the logger blanks itself: in the OMCI recording and the MIB
  dump (ONU-G and circuit-pack serial, logical ONU ID / password; the whole of MEs 65530, 148, 250, 65296, 65317, 65323, 65349; ME 247
  attribute 10; password-named attributes), in JSON documents (`"secret": true` — a PLOAM Password / Encryption_Key row
  keeps its timing, loses `info` / `credential` —, keys naming loid / passw /
  pwd / goi / secret / frame / payload / psk), and in UCI / U-Boot lines (those names, the stored EEPROM images
  `sfp_a2_info` / `sfp_a0_low_128` / `sfp_snapshot`, `gpon.onu.olt_image_sink` (an ftp URL may hold a password; the whole value, anywhere), any value with 32+ hex digits but a custom profile's items) → `<blanked>`. A shape it
  cannot parse is left out. A `uci show` value its option's own rules refuse is never quoted, in any mode: `<refused>` (a list,
  item by item); a device name the logger could not check (no library.json: omcid down) reads `<unjudged>`, not quoted.
  It never copies the OLT's software image (`gpe_omci_dl_data`) or `/proc/net/nf_conntrack` (only its count), and never
  reads a board EEPROM chip's copies (`/proc/driver/sfp_i2c/chip_a0`, `/etc/omci-ng/chip_a0.journal`, `chip_a0.original`:
  the chip's whole A0h, its serial included), in any mode.
- **Never included, even with consent: the GPON serial number (only its 4-letter vendor code is kept), the PLOAM password,
  the LOID and the LOID password.** They read `HWTC********`, `<loid>`, `<credential>`. A LOID or password that is an
  ordinary word or number (`user`, `default`, `100000`) in the module's own text (logs, CLI replies, `/proc`) reads
  `<credential>` only where it is printed as one (after a credential's name: `omci_lpwd=…`, `Setting LOID Password: …`); the
  same word elsewhere in that text is ordinary text, left as it is.
  A credential is known by its bytes, in any spelling: escaped as `\xHH` (`ZQ\x20…`), with JSON escapes, or as the hex of
  its bytes (the serial's text, a password's; contiguous, or in pairs apart by a blank, `:` or `-`, maybe `0x`-prefixed — the
  boot loader's form). Inside any configured value (`uci show`, the U-Boot env: a custom profile's item, `gpon.onu.ont_version`,
  any option) and any string of a JSON document it takes that value or string with it (`<blanked>`) — an ordinary word or
  number there when it stands as a whole word in the exact bytes learned; in any other text it reads `<credential>`. Every
  report is written with the credentials read first — by the logger's run, and by `--pack-only` (LuCI's report while the
  logger is stopped, the consent re-pack) itself.
- **Other modules on the fibre: never themselves, in any mode.** A broadcast PLOAM for another module (Assign_ONU-ID,
  Serial_Number_Mask, Disable_Serial_Number) reads `target=other neighbour=A` (`B`, … `AA` …: the order this boot first
  saw it — the same module, the same letter, all boot) and keeps its 4-letter `maker`: never its ONU-ID or serial
  (`target=unknown` = before this module sent its own serial; the module's own keeps `assign=N target=self`).
- **Maker codes are kept, in every mode** (they identify no user; they show which identity and OLT behaviour apply): the
  serial's first four (`INDEX.txt` `serial_vendor=`), the vendor id the module sends (`gpon.onu.vendor_id`, omcid's
  `vendor=`, ONU-G 256 attr 1, circuit pack 6 attr 5, its change in `profile.json`) and the OLT's (omcid.json `olt.vendor_id`, monitor `olt_vendor`, OLT-G
  131 attr 1).
- **Personal data only with consent.** Each run's `CONSENT` file names its mode:
  - `personal data: masked (no consent)` (the default): GPON serial → its 4-letter vendor code + `********`; MAC →
    `OUI:xx:xx:xx`; IP addresses → a role such as `<lct-ip>` or `<ip-N>` / `<ip6-N>` (one per address); LOID, DUID, host names, user names, DHCP client names, the SFP vendor serial → `<loid>`, `<duid>`,
    `<hostname>`, `<username>`, `<client-name>`, `<vendor-sn>`; an SSH key's fingerprint in a login line → `<ssh-key-N>` (one per
    key); names and notes the owner typed in `uci show system / network / dhcp / firewall` (descriptions, leases, domains, rules,
    client ids) → `<owner-text>` (OpenWrt's own names stay); `gtcpig` `pon_id` and `lanpmcg` `mac_addr` →
    `<withheld>`; packet-buffer words in `/proc/driver/onu/ssb` → `****`; the address tables `gpe_shortfwdmac`,
    `gpe_shortfwdmacalt`, `gpe_shortfwdmacmc`, `gpe_shortfwdipv4`, `gpe_ipv6reduct`,
    `gpe_ipv6reducthash`, `gpe_dsmcipv4`, `gpe_macfilter` and `/proc/net/route`, `ipv6_route`, `if_inet6` are not read;
    `gpe_shortfwdipv4mc` is read with its `ip_address` column `<withheld>`;
    in the MIB and OMCI recording the SERVICE STRUCTURE is kept (ME pointers, GEM / T-CONT / Alloc-IDs, VLAN rules,
    queues) and identity / address attributes read `[masked: personal, no consent]` (an ME class the logger does not
    know is masked whole; an extended-format record by the same per-attribute rule); omci-ng documents keep only their diagnostic fields; the identity texts — the owner's
    (`gpon.onu.equipment_id`, `ont_version`, `omcid_version`, `omcid_version2`) and the OLT's (omcid.json `olt` equipment
    id, version) — read `<equipment_id>`, `<ont_version>`, `<sw_version_0>`, `<sw_version_1>`, `<olt.equipment_id>`,
    `<olt.version>` in any line (BUILD.txt, syslog): one placeholder = one value, so equal values still read equal. The
    card identity of the operator's ONT (`gpon.onu.unit_cell`, items `CLASS.INSTANCE.ATTR=VALUE`) reads `<unit_cell>` for every
    value in any line and as the hex of its bytes, but a circuit pack's vendor id (`6.I.5`, a maker code). A
    custom profile (`gpon.u_NAME`, `config profile`): its name and label read `<profile.name>`, `<profile.label>` in
    `uci show`, whatever their length; the name also as a whole word anywhere else (`gpon.onu.persona`, a document, a log
    line), and wherever our programs print a profile's name (after `custom profile`, `persona`, `names`, in `gpon.u_NAME.`)
    even when the configuration no longer has it; no program of the module logs a custom profile's label (a label in a log line is masked from 4 characters on);
    omcid's start lines name the MODEL's label — an installed model's reads `<model.label>`. Each list
    item is judged alone: a personal `cell` (equipment id, versions) reads `COORD=<equipment_id>` …, an option the logger
    does not know `<profile.OPTION>`; `base`, `class`, `attr`, `answer`, `policy`, `fact` and the other cells (TM option,
    product codes, image flags, hashes) stay. An installed model (`omng profile import`): its own free texts — `oem`, the
    cells' `words` / `inferred`, `base.instances.words`, advice `text`, class `name`s, `operators` — are personal (they are
    whoever made the file's); a shipped model's, the family's and the module's words stay. `olt_asked.json`'s class names
    are the module's own under every model, and stay.
  - `personal data: included (user consent)`: all of the above as read, except the credentials; such a report
    identifies the line: share it only with someone trusted.
  - Switching consent off deletes the runs recorded with it (at the logger's restart, or at once when it is stopped) and leaves
    them out of later archives (`left_out_runs=N`), and deletes a report file whose `INDEX.txt` does not say it was made
    without consent.

## 2. Archive layout
| path | what it is |
|---|---|
| `README.md` | this guide |
| `INDEX.txt` | made when this archive was packed: build, consent, every run with its ticks and files, the fibre timeline, the OLT's MIB resets and what came right before each |
| `assist.json` | the Connection assistant's diagnosis when the archive was packed (§10), through the same stripper as §5 |
| `service_map.json` | the services the OLT set up, as omcid decoded them, at pack time (§5): read it first |
| `profile.json` | the identity in force as its export (§5) |
| `library.json` | the devices and OMCI stacks the module can answer as (§5) |
| `agent.json` | an AI agent's experiments (§13) |
| `drops.json` | a frozen record of each recent drop (O5 exit, host link down), 60 s before to 120 s after (§5, §9) |
| `flash_health.json` | the flash chip: part, JEDEC ID, registers (§5) |
| `model.json` | the model in force: how well the module knows it, which of its unknown values this OLT read, the line's tallies (§5) |
| `pon_watch/<run>/` | one directory per logger start: `<UTC start YYYYMMDDTHHMMSSZ>-<boot id>`; `once/` = a one-shot capture |
| `NNNN.txt` | a snapshot; NNNN = the tick (every 5 s). SLOW ticks (§3): every 12th (`slow_divisor 12`, the default: once a minute), sooner on an O5 reading when the last one missed O5 (`pulled forward`); at 0 one per dark stretch, 5 min in, never lit |
| `BUILD.txt` | once per run, ~1 min in (later while memory is short): kernel (the GPON drivers are built into it), cmdline, the md5 of every program the GPON packages install, flash layout, U-Boot env, the OLT type and emergency-stop files of `/etc/omci-ng`, UCI, packages, both slots, the module (board/EEPROM/maker), the SoC pads and GPIO lines (§9), sysctl |
| `PLAN.txt` | the exact driver queries per tier and the logger's settings; its counts are what this run reads: a part switched off counts 0, its entries read `# off: …`, and an `OFF` line says why |
| `CONSENT` | the run's personal-data mode |
| `kernel.log`, `syslog.log`, `omci_trace.log` | EVERY kernel-log line, syslog line and OMCI message of the run, each section headed `# pon_watch tick=N uptime=S`. `syslog.log`'s `[omcid] Low received optical power alarm raised / cleared at uptime S s: power_val= voltage_fine_val= power_threshold_low= power_threshold_high=` lines are the 1490 nm receiver's reading (the optic driver's raw units) at each change of the ANI-G low-receive-power alarm the module reports to the OLT |
| `system.log` | memory and the web server, a line every 5 slow ticks (§4) |
| `mib.log` | the OMCI MIB the OLT built, as the module holds it (the MIB page's `mib.json`), each time it changed |
| `omci_first.log`, `omci_latest.log`, `omci_refused.log` | kept by the module since boot (§4): the OLT's first set-up, its latest, every refused request |
| `change.log` | every CHANGE-tier pass of the run (section 3), headed like the logs above |
| `steptrace_NNNN.txt` | when the PLOAM state changed since the previous tick (or on `kill -USR2`): the logger's steps since the previous trace (at most 150 s; read them in order), `<s> cpu<N> <ev> <text>` (S step · I/i driver call · F/X program, X `rc u<ms> s<ms> mj<n>` · m MemAvailable · M trim) + `rx_events`, `lof_events`; `events.json`'s `mono_ms` clock |
| `once.txt` | the snapshot of a one-shot capture (`once/`) |

**Gaps are normal.** The tree lives in RAM, capped at 4 MB: the oldest ticks go first (snapshot and step trace). Kept:
`0000` (boot), the last dark snapshots before light, the first minute after it, the first O5 tick, the first 3 slow ticks in
O5 (`o5_slow_ticks`), and the `.log` files (512 KB each, `change.log` 1 MB; then one `# <file> is full` line where it was cut — after a whole message or line; `mib.log`
drops its oldest collections, `# mib.log` says so: it ENDS with the newest MIB; `system.log` drops its older half at 256 KB, `# system.log` says so). `INDEX.txt` lists `present=` / `rotated_out=` ticks; a delta lost with a
snapshot is in the `.log` files. An earlier run gives up its files first. **Short of memory** (MemAvailable under `yield_kb`, or a program asked) it
deletes more in the same order — never the newest snapshot, the current run's `.log` files, its pins, BUILD.txt or
PLAN.txt (those only under the floor, last) — and delays re-packs; one that stops trims to 21,344 kB free. syslog.log has `memory is low` / `memory is back` /
`asked for` / `stopping:`, INDEX.txt a `memory` line. The device clock is often wrong (no time sync before the
internet is up): use **uptime** (s since boot) as the time axis (`drops.json` gives both).

### INDEX.txt
`packed_utc / packed_uptime_s / by / pon_watch / clock_synced` (when, by the daemon or `--pack-only`, logger version;
`no`: the clock was never set, wall times are wrong) · `serial_vendor`
(the serial's 4-letter maker code, `-` before one was read) · `release`
(firmware name, revision, build date, kernel) · `archive_personal_data` (this archive's mode; the module sends to GitHub only
one whose first such line says `masked`) · `archive_never_included` (§1's sentence) ·
`left_out_runs` · per directory a `run` (or
`dir`) line with its consent and `current=1` for the run being recorded, `snapshots / bytes / present / rotated_out`, its
`first` and `last` HEALTH line, and every other file with its size · the `## timeline` line (`source=` the status it came
from): `state` = `starting` · `baseline` (collecting 5 min of dark first) · `wait_fibre` · `ranging` (light, no O5 yet) ·
`no_o5` (5 min of light without O5: a complete failure capture) · `o5_settling` · `ready` (20 min after light with O5);
`ready`, `ploam`/`max_ploam` (O-state now / highest), `lit`, `attempts` (light after 5+ min dark = a new attempt),
`light_up`, `dark_before_s`, `dark_ok` (dark baseline captured), `baseline_tick`/`baseline_kept` (its snapshot: 1 kept, 0 deleted,
`baseline_lost` says why), `o5_first_up`, `o5_total_s`, `o5_entries`, `o5_losses` (exits from O5: a 5-s tick out of O5, or the
driver's PLOAM state change stamp moved between two ticks in O5 — an exit undone within the tick; two inside one tick count as one), `o5_slow_ticks` (those kept), `ready_at_up`, `now_up`,
`tick`, `evicted`, `history_from_up` (unbroken snapshots from this uptime), `pack_seq`. Uptimes in s; -1 = not yet.
`memory` (only when a count is non-zero): `yield_kb`,
`trims`/`trimmed_kb` (files deleted for memory alone), `first_trim_up`/`last_trim_up`, `low_reads`, `min_avail_kb`,
`pack_deferred`, `older_run_files`/`older_runs_removed`, `requests`/`given_kb`. `previous_boot` — how the boot before this one ended (what
`/sys/fs/pstore` kept): `requested` (`requested=` the `omci-ng: reboot requested by <who>: <why>` line and / or procd's
`… requested by …`: an upgrade, SSH) · `panic` (an oops / panic record) · `unrequested` (a warm reset nobody asked for: the watchdog after a hang or after the thrash of very low memory)
· `no_console` (power-up: nothing kept); `rebootcause=` the monitor's code (1 not in O5, 2 OMCI FIFO overflow, 3 omcid
restart, 4 packet-engine error), `oom_kills=`, `memory_low=` the logger's last low-memory line, `last_line=` the console's last. `assist` (`assist.json bytes=…`, or
`not collected:` and why — `not run, the unit is short of memory (MemAvailable N kB)`: tried again at the next pack). `service_map`, `profile`, `library`, `agent`, `drops`, `flash`, `model` (likewise).
`last_resort` — the last-resort settings in force when the archive was packed, each with who set it (`you`, `module` = a
fix of the Connection assistant, `model`, `auto` = the module repaired the line itself — `applied_fixes` `auto.deact_omcc`
names the OMCC version it replaced), `none`, `unknown` (the assistant could not read the module's option table) or
`not collected` (no `assist.json`). A last-resort setting exists only to reach O5 or to make a service work where the
module's automation did not: every one listed is a case the automation missed — read `assist.json` `last_resort` and the
findings for why, and `uci show` for its value.
`## mib resets`, read from each run's `omci_trace.log`: a `run` line (`records`, the `seq`/`t` window, `rings` when omcid's
recording restarted, `restarts` = the OLT's MIB resets with back-to-back re-sends counted once, `reset_messages`,
`newest_restart`). It counts; WHICH request made the OLT restart is the Connection assistant's `omci.reset_loop` finding
(`assist.json`, §9).

## 3. A snapshot (`NNNN.txt`)
Line 1 is the summary, then the raw data:
- `HEALTH PLOAM=<O-state now> prev=<before> onu_id=<id the OLT gave> ds_state=<downstream sync, 0 = hunting, no signal>
  ranged=<1 if ranged>/<equalisation delay> optic_fsm=<optic state, 9 = RUN> los=<loss of signal> lol=<loss of lock>
  tx_en=<laser on> p1490=<RX power, raw> psm=<power-saving state> synce=<SyncE lock> dmesg_new=<new kernel lines>
  missing=<queries that answered nothing>`.
- `# pon_watch snapshot <UTC> tick=N uptime=S`, then `# ⚠ fibre-less readings are EXPECTED …` — in EVERY snapshot: ignore it.
- `RAW <query> <reply>` then one `<query> key=value` row per value (`errorcode=0` = the query worked); `onurg <addr>` =
  a register read (GTC base 0xBDC00000, FSQM 0xBD500000). `MISSING <query>` = no data (driver not up yet, or absent).
- Every tick: the core queries (PLOAM, GTC, optic status, 6 registers), `/proc/interrupts` (a count column per CPU, an IRQ's total their sum; `/proc/softirqs` likewise; `/proc/stat` a `cpuN`
  line each), one `netif` line per interface, and the new kernel (`== dmesg total=… new=…`) and syslog (`== logread …`)
  lines. Tick 0 holds the whole boot log. `===== /proc/driver/optic/rx_events =====`: receive-path event counts since
  load (§9), whole on slow ticks and when a count moved, else `== <path>: counts unchanged since tick N`.
- SLOW ticks (`# --- slow tier`): counters (`gtctcg` = GTC error/traffic totals since boot — compare two slow ticks;
  `gtctg`/`gtcctg` other views), LAN/GEM/T-CONT counters, optics (`mmltg`/`mmdtg` laser/chip temperature, `dcdcasg` APD
  voltage, `goisg`/`goircg`), `===== top` (below), IRQ threads, `/proc/driver/onu|optic/*` dumps (`gpe_gem_port` = the
  hardware's GEM ports, `tcont_grant` = upstream grant per Alloc-ID, `gtc_alarm` (with the start offset, and the first and latest stay in O1, §9 "A slow start"), `host_lane` = the router lane,
  `pon_load` = the shared-fibre measurement, §9; a planned file the driver lacks: `== <path> not present: <why>`; the whole
  tier switched off: `== proc-tier NOT COLLECTED: <why>`, as PLAN.txt's `OFF` line), `===== per-GEM traffic` (one `gem
  idx=<hw idx> port_id=<GEM port id> rx_bytes=… tx_bytes=… rx_frames=… tx_frames=…` line per active GEM, cumulative, from
  `gpegtcg`), `/proc/meminfo`, `/proc/net/dev`, … (`not present` when this kernel lacks one), a `netstat` line per interface, `/proc/gpon_island` and
  `/proc/driver/sfp_i2c/stats` (or `== <path> not present: <why>`), the omci-ng documents (§5), the new OMCI messages
  (`===== omci-trace`) and the MIB key (`== omci-mib: key sync=0x.. resets=N`; N = MIB resets this omcid ran;
  `== omci-mib: no MIB key (omcid not running)`). `== omci-mib: key … settled; omci_mib --build: not run, the unit is short of
  memory (MemAvailable N kB)` = not read this time, so memory did not drop further; the next slow tick tries again
  (`assist` in INDEX.txt likewise). A unit low on memory, not a logger fault.
- `===== top` (slow ticks; CPU over the last slow interval, none on the first): `cpu busy=…% idle=…% processes=N
  cpus=C` (all CPUs), one `percpu cpu=N busy=…% idle=…%` line per CPU, then the table `PID CPU% CHILD% RSS_KB S LAST ALLOWED
  COMM`, sorted by CPU% + CHILD%: CPU% is a share of ALL C CPUs (one whole CPU of 2 = 50 %); CHILD% = on the same scale, its
  children that ENDED in the interval (and theirs): what started and finished between two ticks, which has no row of its own —
  netifd's = the interface hotplug scripts (the firewall's reload among them), procd's = the kernel-event hotplug scripts and
  restarted services, a shell's = its commands. A busy figure far above the rows' CPU% sum is such work. LAST = the CPU it last
  ran on, ALLOWED = the CPUs it may use.
  `pinned <pid> allowed=… last=… <comm>` = a process not allowed on every CPU (per-CPU kernel threads left out). The GPON
  drivers run on CPU0 only, so their callers (`omcid`, `onu`, `optic`, this logger) read `pinned … allowed=0`;
  `/proc/gpon_island` counts the pins (`pinned_tasks`), calls handed to CPU0 (`remote_calls`), calls refused (`refused`)
  and GPON code caught off CPU0 (`violations` — must stay 0).
- CHANGE tier (`# --- change tier, pass N: <why>`), once the OLT's set-up has been quiet for a minute (by the 10th slow
  tick at the latest): every configuration read-back, hardware and packet-engine tables (each with a `# cost` line) and
  `ubus` network/system documents, in `change.log`; the snapshot keeps `== change tier, pass N: <bytes> bytes -> change.log`
  (when `change.log` is full the pass stays in the snapshot, `(kept from rotation)`: after a re-ranging the OLT's SECOND
  set-up is only there; a one-shot puts it in `once.txt`). `# the provisioned view at this pass` then copies the
  tick's traffic, `vlan_hw` and `mgmt_probe` sections, kept after the tick is rotated out.
- A NUL byte read is written as the two characters `\0`.
- `# captured=N missing=M` closes the snapshot. `== … NOT COLLECTED: <why>` lines say what was skipped and why.

## 4. The run logs
`kernel.log`, `syslog.log`: every line as it arrived (masked like the snapshots). `omci_trace.log`: the OMCI recording
— one header per message, `#<seq> t=<s> down|up OLT>ONU|ONU>OLT tci=0x.. <type> class <ME> (<name>) inst 0x..[ result
N (<name>)][ mask 0x..]`, then indented `attr N <name> = <value>` lines (a Create: its set-by-create
values); `t=` is uptime; the first section: the last 1023 messages. Nothing is dropped for its size: a large round is read
in pieces (`# omci-trace: that read went over N bytes: kept to record #S`, the next piece starts after it); a tick stops
near the file's bound and says `… the records after #S follow at the next slow tick`; records omcid's ring overwrote before
they were read are named (`# omci-trace: records #A to #B were overwritten …`).
`system.log`: a line every 5 slow ticks: `tick= up=` · `avail= free= cached= shmem= slab= sunreclaim=` (kB, meminfo; shmem
includes /tmp) · `tmp_used= tmp_free=` · `load1=` · `majflt= refault= oom_kill=` (cumulative: fast-rising refaults = the page
cache thrashes) · `procs=` · `rpcd_ms=` (one rpcd call, timed: every web request waits on rpcd, and a blocked rpcd stalls the
whole web server; `timeout` > 3 s) · `web=uhttpd:<processes>:<rss>:<anon>:<fds>,rpcd:…,ubusd:…` (uhttpd > 1 process =
requests in flight) · `top=<program>:<rss>:<anon>,…` (the 8 largest, kB). -1 = unreadable. A trend: `avail` falling with one
program's `anon` rising = it grows; with `shmem` rising = /tmp files; with `sunreclaim` = kernel memory. `change.log`: the CHANGE-tier passes (§3). `mib.log`: per
collection `# omci-mib: collection N at tick T (…)` and `===== omci-ng mib.json (tool mib; …) =====`, then ONE JSON line —
the module's MIB (LuCI GPON → MIB): `mib.mes[]` = every ME (`class`, `inst`, `origin` template/olt/ours/onu,
`attrs` = `{"<attribute number>": {raw hex, v decoded, rows for a table, class}}`, `history` = the OLT's messages about
it), `mib.links` = the pointers between MEs (`[from class, inst, attr, to class, inst, exists]`), `mib.refused` = what
omcid refused. Every value carries its data `class`: without consent only `diagnostic` values have their bytes (the
service structure: pointers, GEM / T-CONT / alloc ids, VLAN filters and rules); `personal` ones (identity strings, MAC /
IP addresses) keep only their class; with consent their bytes too, never cut by the 32-hex rule. Credentials never appear.
`omci_first.log` / `omci_latest.log`: the same text, from 60 s before the OLT's MIB reset to 60 s without an OLT message
(line 1: how it ended; a reset loop fills the first, the latest holds its newest pass). `omci_refused.log`: each distinct
request refused or unanswered (`[no answer: …]`), once, then the answer; under each message `[hex: <bytes>]` (a Test's
test select: byte 8; no consent: service-structure bytes only).

## 5. omci-ng status documents (slow ticks)
**`service_map.json` (archive root).** The OLT's set-up as omcid decoded it: `router_point` (ME 11 PPTP or 329 VEIP; `source`
plan/routed/module, `why`), `lan`, `services[]` per OLT-side bridge port: `gems`, `us[]`/`ds[]` (`router_vid` ↔ `olt_vid`),
`purpose` (tv / voice / management = stated by what the OLT created; `internet` only for a line's ONE delivered unnamed
service, `purpose_src` `only_service`: with two or more each is `unknown`, the page titling it by the OLT's VLAN), `us[]` (a
router form is listed only when the router's frames of it reach that service), `plan.olt[]` (the OLT's pairs: empty = its rules give the router nothing, an
HGU profile), `decision` (`passed` VLANs unchanged · `translated` · `routed` from a port the module lacks · `stored_only` · `owner_override` ·
`not_delivered`), `router` (what the router sends), `delivered` (set-up: `yes` both ways, `no` + `reason`: `needs_uni` /
`needs_phone` / `needs_rf` = a port the module lacks, `module_ip_host`, `no_vlan_match`, `owner_setting`, `olt_incomplete` …,
`owner_off` = the user chose "Do not deliver" (§8); TV
seen: `traffic`), `delivery` (as the router RECEIVES it: `choice` `tagged` · `untagged` · `vlan` (`router.vid`) · `stacked` (two
tags) · `nested` (the router's own VLAN, carried inside the operator's) · `any` ·
`none`; `by` `engine` = the module's own · `owner` = a setting; `olt_vid` = the VLAN a setting keys on), `ip_host` (a VLAN the
OLT ends at the module's own IP host: `kept` = why it stays there, null = it also goes to the router).
`untagged` = the router's untagged frames (`source` none/olt/owner, `olt_vid`);
`td_unit` = the unit the OLT's speed limits (ME 280) are read in: `unit` `kbit` (×125) or `bytes` (G.988), `by` `owner` (the
custom profile's compatibility switch `rate_x125`, iop_mask bit 0x10) · `line` (the OLT showed it: a Huawei OLT at OMCC 0x80 sends
kbit/s to an ONT presented as HWTC and bytes per second to its PTIN one, at 0x85 / 0xA0 bytes per second, other versions are not yet
recorded; a limit above 2,500,000 is never kbit/s) · `model` · `default`,
`why` / `text` the reason, `olt_vendor` / `onu_vendor` / `omcc` / `largest` its evidence; each GEM port's `rate_up` /
`rate_down` = `cir` / `pir` AS SENT (no unit) and `pir_kbps` = the limit as programmed;
`service_check` = was the router's DHCP / PPPoE answered in the 3 minutes after omcid's start, a re-registration or a VLAN setting change (`armed_by`; `unavailable` = this image cannot watch them). `local` = the user's settings (`untag`,
`tvlan[]` (`router_vid` `none` = a pair `x:V` of `gpon.onu.tvlan`: VLAN V switched off; `olt_outer` = V of a pair `R:V.R`: the
router's VLAN R reaches the operator inside V, V added upstream and removed downstream), `tv` (`gpon.onu.mc_vlan` `x` = TV
switched off), the management VLAN: `placed` false + `reason` / `why` = not in force — `per_gem_rule`: the operator changes
that VLAN per channel before the router's port, so it cannot be switched off there); `overlay[]` =
omcid's own changes (never sent to the OLT); `conflicts[]` = settings it could not apply, and OLT rules at the router's port it reports as not carried out (a two-tag
rule that removes the outer tag and adds one, taken by one port only, is carried as the OLT made it: not listed). `delivered: no` services come first.
Two tags: `double_tagged` = what the OLT's rules at the router's port do with the router's double-tagged frames of VLANs no
rule names (`dropped` = as the operator's own ONT does: not the module), `services[].stacked[]` = the two-tag forms that pass
(`router_outer` → `olt_outer`, `inner` kept, `tpid`).

**The identity: what the OLT sees** (`persona.json` `persona`, `owner.json` `owner`, `profile.json`, `library.json`).
`persona.cells[]`, one row (`id`) per value the OLT reads, layout setting and
answer rule: `model` (the base's: `value`, `hex`, `state` `value` / `per unit` / `not known`, `source`, `words`), `owner` (the
user's, `store` `unit` / `profile`; null = none), `in_force` (`value`, `hex`, `from` `unit` / `profile` / `model` / `family` /
`module`), `same` (true = the user's value is what applies without it), `runs` (what the module runs, where it differs). Each
half carries its value's `class`: without consent a `personal` value (equipment ID, versions) is left out, a `diagnostic` one
(vendor id, OMCC version, TM option, product codes, image flags and hashes, the layout, the answer rules) kept, its hex digits
too (with consent a personal one's). `base.ident_pad` = how the label texts are padded for the OLT (`nul` / `space`;
kept without consent); `presented[]`, `shape`, `accept`, `dying_gasp` = the same values in an older report's form. The base: `name` / `label` = the stock ONT it answers as
(`base.by` `owner` chose it · `identity` found by vendor / equipment ID · `none`; `base.profile` = the user's custom profile).
`owner.json` `owner.changes[]` = every item the user set of what the OLT sees, one row each: `uci` (+ `n`, its place in a
list), `field`, `class`, `value` (null = a text the validator refused, never quoted; without consent a personal one goes),
`state` `applied` · `same` (= the base) · `refused` (a `mib_file` with no such file too: the automatic template runs, the rest
applies) · `unused`, `why`; `changes_n` applied. Evidence, two axes:
`evidence.match` (`model` = matches the original's recording · `maker` = its family · `provisional` = unproven, used only
when chosen by name) and `lines` (works on N lines). `family` = the OMCI software family. `facts[]` = answer rules (`applied`,
`why`). A request it cannot carry out is answered by `cells[id=unsupported]` (`default`: done and kept, listed in `accepted[]` ·
`refuse` · `success`); `refused[]` = writes that did not fit (`cause` `driver` = a hardware
table full · `memory` · `mib_full`): the service that needs one is not delivered.
`router_advice[]` = what the ROUTER must do (WAN VLAN, protocol, MAC): advice, not checked by the module. `library.json` =
what the base is chosen from (`devices[]`: `family`, `grade`, `lines`, `operators`, `installed`, `cells[]`; `families[]`).
A custom profile may SHOW an entity the original lacks (its rows of a class listed in `instances.ids_alone`): the OLT finds it in
the MIB upload after the original's, a Get is answered from its values, a Set kept; nothing reaches the hardware (an ME 336 so
shown never makes the module sleep). A profile whose rows the loader refuses is not installed: the refusal names the class.
`profile.json` = the identity as an export (`device` with the changes folded in, `based_on`, `changes`, `line`, `verdict`; one holding a credential is refused: `profile=` names the field and the kind of value found there — `this unit's own value: the GPON serial`, `what looks like a MAC address` … — never the value); without consent only `based_on` (name, key) and
the changes whose value is diagnostic — the vendor id's among them, no other label value (`withheld` = how many left out).

**`drops.json` (archive root).** One record per exit from O5 (`trigger` `o5_exit`, `from`→`to`) or host-link drop
(`host_link_down`), the newest 4, 60 s before to 120 s after (an exit inside extends it: `exits`): `timeline[]`, `ploam[]` both ways (`dir`; Assign_ONU-ID `info` `target=self|other`, another module as `neighbour=A`…; `maker`), `alarms[]`, `link[]`,
`omci[]` (headers; a "next" stream is one entry, `count`), `samples_5s` / `samples_min` (light, errors, host link `uni.*`).
Entries: `mono_ms` + UTC `wall`; `lost.*` > 0 = a list was full.

**`model.json` (archive root): the model section.** `omng agent model_report --json` at pack time — the document the module's
"it works on my line" report posts publicly. No value of the unit's identity is in it; with consent it also has the OLT's
version and equipment id (`olt.version`, `olt.equipment_id`: personal, like ME 131's in §5), else only its maker code. `model` = the stock ONT the module answers as (`device`, `family`, `mode`). `fidelity` = how well the module knows that
ONT (null: no model), graded by evidence, not coverage: `g` 3 = measured on the real ONT and matched on a line · 2 = a recording
of its upload, or a firmware decode (not checked against a real unit) · 1 = partly known; `l` `none` / `runs` (works on users'
lines) / `matched` (an OLT sent the same set-up as to the original); `s` = the strongest source; `k` / `i` / `u` = values an OLT
decides on that are known / inferred / unknown; `z` = upload bytes sent as zero for want of data; `ua` = the unknown or inferred
values (`CLASS.ATTRIBUTE`); `asks` = what would settle the most. `asked_unknown` = of `ua`, those THIS OLT read (`reads` = its
Gets naming the value): a value it read may decide what it does; one it never read did not matter here. `olt` = the OLT's maker
code (+ version, equipment id with consent), `line` = PLOAM state, `o5_s` / `hours_o5` without a break, `reregistrations`; `services` (role, purpose,
delivered); `requests` = the OLT's requests by class and action; `ready.ok` false = under an hour in O5, or no internet
delivered (`why`).

**`flash_health.json` (archive root).** The flash chip, read once per run: `part`, `jedec`, `registers`, `err_latch`
(`p_err`/`e_err` true = a program/erase failed; with `U-Boot environment write failed` in `syslog.log` = a block does not erase:
the settings stand in their other copy, new ones are not stored), `sfdp` (Macronix: which model). Quad reads measured on
`s25fl128s1`/`w25q128` only: name any other part. `sfdp.quad_enable.set` false on a GD25Q64 / GD25Q128 / S25FL129P = the
kernel never writes that bit there and reads with two lines (not a fault); a W25Q128's bit is read first, written only if clear.

On slow ticks, under `===== omci-ng <file> (tool …) =====`, one JSON object each:
`monitor.json` (PLOAM state, LOS edges, laser checks, the monitor's actions), `sfp_i2c.json` (the SFP EEPROM the router
reads: `ddm` = temperature °C, voltage, laser bias mA, TX/RX power mW; alarm/warning flags), `omci_stats.json` (omcid: OMCI
counters per direction, refusals `last_errors`, MIB resets/uploads), `ngd.json` (the OLT's
identity `olt`), `events.json` (the PLOAM state timeline
and the last PLOAM messages — a short ring; `drops.json` keeps those around each drop; `rx_dips[]`: the received light
> 1.5 dB under its 24-h in-service mean, `rx_nw` / `mean_nw` in nW, at most one an hour, an observation only), `live_now.json` / `live_inv.json`
(the live sampler's last sample, inventory; no memory series: read slow ticks' `/proc/meminfo`; `pon.tree_us_*` = the fibre tree's upstream ALLOCATION for all modules together, never traffic or one module's share: `pon.tree_us_class` 2 = this OLT hands out the whole frame every second (no load figure: never read it as a full tree), 1 = `pon.tree_us_max_pm` (‰, the last minute's highest) follows the tree's demand; the raw register is `onurg_0xBDC002D8` on slow ticks, MIN SSTART in bits 31:16, MAX SSTOP in 15:0, of a 19,440-byte frame, `pon.tree_us_mean_pm` the typical value; `pon.own_ds_kbps` this module's own downstream, `pon.mc_ds_kbps` the shared TV (every home's channels); `pon.tree_ds_pm` / `_max_pm` = the whole fibre's downstream, all homes, ‰ of capacity, only while the owner's sweep runs: `pon.sweep_state` 1, 2 = it switched itself off, §9 `pon_load`; `pon.ds_ports` / `pon.ds_ports_enc` = this home's downstream data ports and how many the OLT encrypts (counts, once a minute), `pon.us_refused_ps` = upstream grants the module rejected, `lane.rx_err_ps` = errors on the lane from the router, `lane.loss_absorbed` / `lane.loss_down` = its losses of sync absorbed / that took the link down, since load), `service_map.json` (as at the archive root, on change),
`olt_asked.json` (what the OLT asked and how the module answered, per class / action / answer: `n`, `first_s` / `last_s`,
`answer` `carried_out` · `kept` (stored, not done) · `as_oem` (as the operator's device) · `refused` + `why` (`oem_refuses` =
the stock ONT refuses it too · `oem_lacks_class` · `own_entity` (ME 2/7/256/257) · `driver` / `memory` / `mib_full` = it did
not fit) · `owner` (a `persona_answer` setting answered it, `row`; nothing carried out); `after` a refusal: `retried` /
`moved_on` / `reset`; `expects[]` the attributes the OLT reads / writes and the tests it runs),
`tv.json` (TV: `services[]` the OLT's set-up, `watching.groups[]` every group the router joined — `tv: false` + `not_tv`
`link_local` / `protocol` / `outside_list` = the router's own IPv6 (ff02::…), discovery (SSDP) or outside the OLT's list:
NOT TV, never a fault —, `watching.channels` the TV channels; `igmp` counts: `malformed` by `malformed_why` (`direction` = a
query from the router's side, `type` = a type the module does not take, number in `malformed_type`), `own` = the module's
own frames, `failed` by `failed_why` (the step a report stopped at: `subscriber` ME 310 / 309 · `list` its access lists ·
`bridge` · `table` the chain to ME 281 · `memory` · `forward` · `query`), `outside_table` = joins outside ME 281's table (sent
to the OLT, never opened to the router), `refused` / `rate_dropped` = joins the OLT's list or rate limit dropped; `choice` =
the user's TV delivery (`in_force`, `why`; `x` = switched off: `choosable.off` = it could be), `choosable` = could a choice be in force (`ok`, `reason`); `traffic` MEASURED: `rx_kbps` all channels on fibre, `to_router_pps` reaching the router (few, with channels held = TV passes, little: information, not "none passes"); the OLT's rates
(`imputed_bw`, `max_bw`, `cur_bw`) are BYTES/s (x 8 / 10^6 = Mbit/s); `present: false` = no TV; no address without consent),
`boot.json` (each start-up step's time and result; `settings_held`, `failsafe_held`: the PON line is held down, and why), `uboot_env.json` (the boot loader settings: `state` ok · write_failed · copy_bad =
one of two copies unusable · unreadable; this start's `writes` / `failed`; `last`: `error`, `tries`, `erase_ms`: data sheets give 130-150 typical,
at most 650 on S25FL128S, 2000 on W25Q128; `identical` false is normal after a write),
`cred_change.json` (written once per boot: whether serial, PLOAM password, LOID and LOID password CHANGED
since the previous boot, and whether the PLOAM password is the vendor default — yes/no only, never a value; `state`
`no_previous` = first boot, factory reset or upgrade without settings), `olt_requests.json` (omcid: what the OLT asked the module to do that it never does —
`counts`, `recent[]` (ME 158 remote-debug commands: answered, NEVER run; the command text only with consent), `sw_download`
(the OLT's firmware push: `state`, `declared_size`/`received`, `source` driver|message, `windows`/`bad_windows`, `outcome`,
`crc_ok`, `kept` + `not_kept`, `uimage`, `image_format` + `first_bytes` (hex: names an unknown format), `version` +
`version_source` (a format reader, `shape` = the scan, `owner` = `gpon.onu.olt_fw_version`; null = unknown, `version_why`
says why) + `version_derived` / `release` (HWNP), `kept_as` (`ram` / `stream` / `ram_and_stream` / `none`: whether a copy left
the module; `capture_reason` why not in RAM), `stream` (a reader of the push as it arrives), `sink` (`gpon.onu.olt_image_sink`:
`state`, `error`; `target` personal, never with its password)), `pretend` (after the OLT's Activate the module REPORTS that image as
running; it never installs it) and `logical_id_check` (the OLT's LOID verdict: 1 accepted, 2 unknown, 3 wrong password, 4 in use)), `omcid.json` (how omcid configured itself at its start: the MIB template and why (`source` uci / persona = the base's own / auto / argv), its
changes to it (`transforms`, `slot`, `edits`: ids moved by pon_slot / veip_layout, the VEIP pointer, the identity bytes),
the OMCC version, IOP mask, LCT port and log level with their source; `loaded` false + `error` = the template did not load
(omcid exits, is restarted); `start`, `reregistrations`, `last_reload` (in-process reloads: by whom, why, result)),
`persona.json` (`persona`: the identity, above; `accepted[]`: requests answered done, kept), `owner.json` (`owner`: the user's
settings as read, above). Not here: `mib.json` (`mib.log`, §4),
`library.json` (archive root).
**The forwarding plane (slow ticks).** Read these side by side to pin a provisioned service that carries no traffic
(the GEM, VID and bridge it rides):
- `===== VLAN hardware tables (omng vlan_hw)`: the chip's VLAN/forwarding tables DECODED, one JSON document. `gem_ports[]`
  per GEM port id: `direction`, `ds.lan_port` / `ds.bridge_ports[]` / `ext_vlan`, `us.ext_vlan`; `lan_ports[]`: the UNI/VEIP
  side's ext-VLAN pointers and `interworking.bridge_port` — the ONE bridge port a frame FROM the router enters, so the one
  bridge whose services can send; `bridge_ports[]`: `bridge`, `tp_type`/`tp`, `ingress_filter`/`egress_filter` (a
  `tagging_filters[]` index); `tagging_filters[]`: the ME 84 filters' `vids`; `ext_vlans[]`: the ME 171 rules, `used_by[]`
  (GEM / LAN port) and decoded `rules[]` (`from`/`to`: tag(s) received → leaving). `errors` = a table it could not read.
- `service_map.json`: a service it calls delivered must have its GEMs, filters and rules in `vlan_hw`.
- The raw packet-engine tables `===== /proc/driver/onu/gpe_bridge` (per-bridge FLOOD map: where unknown/broadcast frames
  go), `gpe_fidass` / `gpe_fidassmasked` (the forwarding id (FID) of each bridge/VLAN), `gpe_vlan` (VID→FID), `gpe_dsgem` /
  `gpe_usgem` (GEM→FID) and `gpe_shortfwdmac` (LEARNED MAC→port: addresses, consent only). A MAC flip-flopping between
  GEMs, or two VLANs in one FID, shows between slow ticks. `gpe_shortfwdipv4mc`: a row per joined IPv4 group; a playing
  channel needs one whose `fid` is the TV VLAN's FID (`gpe_fidass`) or 0 (VLAN-unaware: the mode while no ME 309 / 65531
  holds a dynamic ACL row, and on ALCL).
- `===== per-bridge-port traffic (gpebptcg <i>)`: one `bp idx=… role=… tp_type=… tp=… egress_filter_mask=… ibp_good=…
  ibp_discard=… ebp_good=… ebp_discard=… learning_discard=…` line per bridge port, CUMULATIVE (difference two slow ticks).
  `ibp_*` = frames INTO the bridge from that port, `ebp_*` = frames the bridge sent OUT of it (`_discard` = dropped there).
  `role=ip-host` (tp_type 0, tp 4) is the module's own IP host = LAN port 4 = the `host` interface; `gem` = a GEM port, `lan` =
  the router side. `egress_filter_mask` bit 0 set = IPv4 broadcast dropped toward that port. `gpe_bridgeport` (DA filter,
  tagging-filter enables), `gpe_lanport_vlan` (each LAN port's ext-VLAN enables) and `gpe_tagg` are dumped every slow tick too.
- `===== QoS hardware and queue discards (omng qos_hw)` (a run's 1st slow tick, then every 30th): T-CONTs, egress queues
  (thresholds, scheduler path, shaper), meters, each GEM port's queue; `===== queue discards (omng qos_hw --drops)` (the other
  slow ticks): the same `drops` and only the queues that dropped. **Queue drops are here**: per queue `dir` (`up` = a T-CONT's,
  `down` = the router port's), `dropped` (discarded when full, per colour, CUMULATIVE); `drops.up` / `.down` = totals, `busiest`
  queue. Difference two slow ticks: a few hundred in a saturated transfer = that direction's bottleneck at work; a steady count
  while idle is not. `tmu.drop_ps` is only the shared buffer's.

`===== omcid-stall: … =====` (once per capture): `omcid_stall.txt`, what the OMCI daemon omcid was doing when the monitor
restarted it because it had stopped taking the OLT's OMCI messages — per thread its state, kernel wait point, syscall, signal
masks and the CODE addresses on its stack (file+offset; never a data word). Its presence means omcid stalled during this boot.

## 6. Units, states and terms
- **RX power** (`p1490`, `meas_power_1490_rssi`): mW = raw / 131072, dBm = 10·log10(raw / 131072). 1850 → 0.0141 mW →
  −18.5 dBm. The module's own assistant calls < −27 dBm weak and > −8 dBm too strong. `sfp_i2c.json` `ddm.rx_mw` /
  `tx_mw` are already in mW (TX of this module ≈ 1.3-1.6 mW ≈ +1.5 dBm). `rx_offset`, `bias_current`,
  `modulation_current`, `laser_threshold` are driver codewords, not physical units.
- **Temperature**: `mmltg` (laser) and `mmdtg` (chip) are in kelvin (325 K = 52 °C); `ddm.temp_c` in °C.
- **The SFP EEPROM engine** (`/proc/driver/sfp_i2c/stats`): answers what the host router reads from the module
  (`engine:` = where it runs); `txn` = I2C transactions, `rd_bytes`/`wr_bytes`, `timeouts`, `busy_ticks` at
  `count_hz` per second. A rising `timeouts` or `refused` while the host reports a missing or flapping module is the lead.
  `rd_cut` = bytes of a read the engine gave up inside after it had acknowledged the address (each also one of `timeouts`): the
  router got 1s for the rest of that byte — a status byte (A2h 110) read so shows TX fault and loss of signal set. A rising
  `rd_cut` beside a router that takes the link down "for a TX fault" on a cage without those pins is the lead
  (sfp_eeprom.default.a0_enh_options can stop such a router from polling them).
  `joined_late` = reads the engine reached after their start (`bit7_joins` = the latest it still serves), `strays` = wakes
  for something else (normal: ~1,500-2,000/s), `clock_only` = of those, the host's clock moving without the module's data
  line — another module's traffic on a shared clock line, ignored: a fact about the host, not a fault.
  Whether ANOTHER device shares the module's EEPROM addresses (a board with its own EEPROM chip, e.g. the Nokia G-010S-P):
  `host_a0` / `host_a2` = what answered 0x50 / 0x51 on the router's bus when the driver loaded, before the emulation started
  (`free` = nothing: the module answers · `occupied` = another device answers there: the module stays silent at that address ·
  `unknown` = no clear answer: the module listens and decides on the router's first read; `host_census: not run` = the
  driver took no census); `host_hold: N longest_us U sda_low B` = N times a device held the router's clock low past 1 ms
  during that census (waited up to 25 ms more: let go = the census went on; `+` after U = still held, the census stopped);
  `bank` (A0h A2h, hex) = what each address does NOW (sfp_i2c.json `eeprom_state` says it in words): its
  address = answered, 0x80 + it (d0 / d1) = not decided yet (the router has not read the module since it started), ff = off;
  `foreign_ack` / `listen_free` / `listen_undecided` = the listening decisions (two foreign ACKs in a row
  switch an address off; a read nobody acknowledged frees it); `contention` = reads in which another device drove the data line
  while the module answered — the module stopped and listened again: a contention FOLLOWED by two foreign ACKs on the same address
  means two devices answer the router there; one alone may be a timing accident. `held` = transactions during which the engine's
  thread was held — a bus phase longer than two of its kind, a sample or an ACK that missed its clock: it judges nothing in them
  and serves nothing after a missed ACK (the router then reads a NAK or 0xFF and retries). `loaded` (A0h A2h) = the module's EEPROM content was loaded this start.
  On a board whose own chip answers A0h (`bank` ff …), the router reads its identity from that chip, never from the module:
  BUILD.txt's `EEPROM:` line (the module section) says what the chip states — whether it declares digital diagnostics (A0h
  byte 92 bit 6, byte 94 not 0; a router that follows SFF-8472 reads the live readings at A2h only then) and its nominal bit
  rate (byte 12). `nomatch` = address bytes the router sent to a device that is not the module (there: the chip); `txn` 0
  beside a rising `nomatch` = the router reads the chip and never the module's A2h. `checksum wrong` on that line = module
  data whose checksums do not add up (a write cut short): still the chip, still read by the router.
  **Writing that chip** (`sfp_eeprom.default.chip_write` `1` in BUILD.txt's `uci show`: the six `a0_*` vendor fields are
  written into it at a save, only they and the two checksums change): `chip_wp:` = its write-protect line as the pad reads
  now (`on` at rest) · `chip_write: <state> <reason> pages … retries … lost … away … at_us …` = the driver's last write:
  `never` · `ok` · `refused` (nothing put on the bus) · `failed` (something was) · `host_a0_read: no` = the module holds no copy
  of the chip (after a write whose read-back failed: until the next start). `sfp_i2c.json` `chip_write`: `supported` /
  `why_not` (`no_chip`, `second_device`, `engine` = the module answers A0h itself, `kernel`), `armed` (the option), `state`,
  `reason`, `journal` (`pending` = a write cut short, completed at the next start while armed; `bad` = its record damaged).
  Reasons: `target` (content beyond the six fields) · `no_chip` · `second_device` · `engine` · `router_unlocked` (the router
  unlocked the EEPROM with its password) · `in_progress` · `bus_busy` (the router kept the bus busy) · `wp_control` (the
  protect line did not follow: read the pads, §9) · `not_ready` · `nak` / `unchanged` (the chip is protected some other way:
  it cannot be written) · `verify` (it holds other values) · `unread` (not read back) · the monitor's own `journal` (its
  record not saved), `pending`, `unreadable`. `syslog.log`: `A0 vendor fields written into the module's own EEPROM chip` /
  `… not written … (<fields>): <why>`, `chip test (sfp_i2c --chip-test): passed` / `FAILED` (a check: one unused
  byte written, read back, put back). Field names only: a value never.
- **Power saving** (ME 336): `gpon.onu.power_saving` (BUILD.txt; empty = `never`): `never` = the module stays awake whatever
  the OLT sets, `olt` = it dozes or sleeps as the OLT sets. `syslog.log`: `[omcid] The OLT set power saving (mode N): handed to
  the driver` / `kept and answered, not used` at each OLT Set, `Power saving switched to 'olt'` / `'never'` at a change. The
  OLT's last mode: ME 336 attribute 2 in `mib.log` (as written, whatever the option); HEALTH `psm=` = the driver's state.
- **O-states** (G.984.3): O1 initial (no downstream) · O2 standby (synchronised) · O3 serial number · O4 ranging ·
  O5 operation (registered: the only working state) · O6 intermittent loss of downstream (POPUP) · O7 emergency stop (the OLT switched the module off; BUILD.txt `/etc/omci-ng/ploam_emergency_stop_state: 1` = it stays off across restarts until the OLT ends it — a factory reset clears it).
- **OMCI** (ITU-T G.988): the OLT sends requests (Create, Delete, Set, Get, Get current data, MIB reset, MIB upload / next,
  Test, Synchronize time, Get all alarms …), the module answers; `Alarm` / `Attribute value change` are the module's own
  notifications. Result codes: 0 success · 1 processing error · 2 not supported · 3 parameter error · 4 unknown ME ·
  5 unknown ME instance · 6 device busy · 7 instance exists · 9 attribute(s) failed or unknown. An ME (managed entity)
  is `class` + `inst`: e.g. 256 ONU-G, 257 ONU2-G, 7 software image, 11 Ethernet UNI, 329 VEIP, 47 bridge port, 84 VLAN
  filter, 171 extended VLAN tagging, 130 802.1p mapper, 266 GEM interworking point, 268 GEM port, 262 T-CONT,
  309/310/311 multicast, 134 IP host, 131 OLT-G.
- **GEM, T-CONT, Alloc-ID**: the OLT sends frames in GEM ports (one per service; one is OMCI); upstream the module sends
  only in the slots granted to an Alloc-ID (a T-CONT ties GEM ports to it; the default Alloc-ID = the ONU-ID, carries OMCI).
  A service = GEM port ↔ mapper/bridge ↔ the Ethernet port (PPTP UNI) or virtual port (VEIP), VLAN rules on the way.
- **Mapping a `gem` line to a service / VLAN**: `idx` = hardware index, `port_id` = the GEM port ID = the ME 268
  instance in `mib.log`; the ME 266 naming it (attr 1) points by attr 3 to the 802.1p mapper (ME 130) or bridge port (ME 47);
  there ME 171 / ME 84 name the VLAN(s), and the path reaches the UNI / VEIP (ME 11 / 329).
- **The module's interfaces**: `lct0` the management LAN (stays up whatever the fibre does), `host` the module's own IP host
  on the PON side (its carrier follows O5), `exc`/`dbg`/`dbc` internal.

## 7. Analysis order
1. `INDEX.txt`: build, consent, runs, `present`/`rotated_out`, timeline `state`, `o5_first_up`, `o5_losses`.
2. HEALTH lines over the run (first line of every `NNNN.txt`): when light came (`ds_state` ≠ 0, PLOAM ≥ 2), the climb
   O1→O5, every exit from O5, LOS/LOL, `p1490` (convert to dBm), `missing`.
3. The PLOAM timeline in the newest `events.json` (`timeline[]`: from→to state, uptime in ms); per drop its `drops.json` record.
4. Around every state change: `gtctcg` differences between the slow ticks on either side (BIP, HEC, BWmap, FEC errors,
   `allocations_lost`), RX power, optic alarms (`bosaasg`), and `kernel.log`/`syslog.log` at that uptime.
5. OMCI: INDEX.txt's `## mib resets` first (more than one restart = §9's MIB-reset loop). `omci_trace.log` (`omci_first.log` if it
   starts late): MIB reset → MIB upload → the OLT's Creates/Sets; then every refusal (`omci_refused.log`); a stop after the OLT read ONU-G/ONU2-G/software image (identity) is significant: read `persona` (§5).
   Then `olt_requests.json`: a firmware push or remote-debug command by the OLT explains a re-registration or a
   changed software version.
6. The services: `mib.log` (GEM ports, mappers, bridge ports, ME 84 filters, ME 171 rules) — which VLAN the router must
   send; then the counters (`lantcg` LAN, `gpegtcg`/`gpegcg` GEM, `bp` bridge ports, `netstat`). Difference each `gem` line's
   `rx_bytes`/`tx_bytes` between slow ticks: a GEM that stops climbing while HEALTH stays `PLOAM=5` stopped forwarding (its
   `port_id` → service, §6). With SEVERAL services follow each through the forwarding plane (§5, §9 "Several VLANs":
   a service in another bridge than the LAN port's has no upstream path; FIDs matter only for learned unicast). A router MAC moving between GEMs
   in `gpe_shortfwdmac` (consent only) is a forwarding collision. `vlan_hw` disagreeing with `service_map.json` = the
   hardware is not programmed as omcid decided.
7. The system: `===== top` (CPU), `/proc/meminfo`, kernel errors (`Oops`, `Call Trace`, `BUG`, `RT throttling`), restarts
   of programs in `syslog.log`, `BUILD.txt` for the firmware and settings.
Correlate everything on uptime; a slow tick happens once a minute, so a counter jump is known to ±60 s, HEALTH to ±5 s.

## 8. Known normal (seen in earlier reports; not a fault by itself)
- The `# ⚠ fibre-less readings …` line (section 3). The 4-digit tick gaps (section 2). A wrong wall clock.
- Kernel lines: `drv_ifxos: loading out-of-tree module taints kernel.` ·
  `[onu] GPIO5 stuck detected :
  PPS/LOS/NTR8K features are not available` (stock too; only timing outputs are lost) · once per
  registration `[onu] PLOAM Rx - message lost` + `PLOAM loss detected, but not in O5` (during O1→O2) · `FSM O5 - re-use
  Alloc-Id 0x…` at each O5 entry.
- `loss_of_lock=1` after a boot without fibre (a latch; stock shows it too).
- Some slow queries answer a non-zero `errorcode` on a working module (e.g. `gpegpg` −3011, `lanplsg` −6006), and `gpetssg`
  prints huge numbers (ToD is off; its fields are text bytes read as numbers).
- OMCI refusals with service working, at each MIB reset: ONU-G (256) Set → 9 / Gets → 1; ZTE: Test ME 247 → 5 (the F601
  too); Huawei: ME 341 Get → 1. Most else: answered done, kept (`persona.accepted[]`).
- A multicast GEM port (often 4095) without a multicast profile (ME 309): many OLTs add it to every line, TV or not. A
  TV VLAN filter that appears and disappears with channel joins is the OLT's doing.
- A short O5 → O6 → O2 → O5 dip (BWmap/HEC burst, steady RX power): re-registered in ~10 s, `host` down/up, `lct0` up.
  Repeated dips are not normal: see each one's `steptrace_NNNN.txt`.
- A re-registration right after `[omcid] The ONU re-registered with the OLT in-process (by …)`: deliberate (a setting,
  Re-register Now, the OLT's Activate).
- MemAvailable down ~4-5 MB in the first ~20 min, then flat: the logger's own files in RAM (the `memory` line).
- `events.json` `elapsed_ms` values near 4,294,967,296: a timestamp that wrapped, not a duration.
- `dmesg total` with `new=0` for long stretches; `== omci-mib: key … (unchanged …)`.
- A service or the TV the user switched off ("Do not deliver": `reason` `owner_off`, `delivery.choice` `none`; §10).
- The whole-fibre sweep held off or its slices dropped on a noisy line (`pon_load` `sweep_deferred`, `sweep_hold_*`,
  `sweep_drop_*` climbing; §9): it waits for a clean signal; only `sweep_latched=1` is a finding.

## 9. Problem patterns
- **No light**: PLOAM 1, `ds_state=0`, `los=1`, `p1490` near 0 → fibre unplugged, dirty or broken, or the wrong port.
- **Weak / strong light**: dBm < −27 (or rising error counters with low RX) → dirty connector, bend, splitter loss;
  > −8 dBm → overload.
- **Light but no registration**: stuck in O1/O2 (OLT not answering: wrong PON port/type); O3 with no ONU-ID (the OLT does
  not know this serial: most accept only the registered device's; two modules with one serial collide); a Deactivate right after the password is asked: a wrong PLOAM password / registration ID (or the LOID when
  `olt_requests.json` `logical_id_check.status` is 2-4) — or an OLT refusing a quick return after this module left abruptly
  (the timeline shows a drop or restart just before); the `ploam[]` `Request_Password` / `Password` rows' `mono_ms` / `count`
  show if and when the module answered; O7 (the OLT disabled the module).
- **A slow start**: `gtc_alarm`'s `o1_first` (ms of uptime): `enter` = the PON line enabled, `sync` = the OLT's frames found, `back` =
  found again after the receiver's reset = O2 (normally within 0.2 s of `enter`; `lost` = the last look without them; `fast:0` = 1 s
  looks, after a recent drop). A late `sync` = light or receiver; O2→O3 waits for the OLT's request (a round every 5-10 s).
- **O5 ↔ O6/O1 cycling**: repeated O5 exits (count `o5_losses`, timeline), with or without error bursts; note the
  interval (a fixed period suggests the module, random ones the line).
- **O5, Deactivate every few s, no upstream GEM** (tx GEM + idle frames 0): `0xBDC002F8` (rejected T-CONTs) or `gtc_alarm`
  `loss_of_allocation_acks` climbing = grants refused; `bwmstat_*_acks` names the check (`plogap`: no header room). Read
  them in the `o5_slow_ticks` snapshots, with `tcont_grant` (our Alloc-ID's `hits`, `bytes`, `flags_or`; `sstart_min`…`sstop_max`:
  its grants' byte range).
- **Upload far below the subscription, O5 steady**: `gtc_alarm`'s `allocations_lost` (grants the module refused, this 15-min
  interval) climbing during an upload = its start offset does not suit this OLT's BW-map scheme (`bwm_early_*` /
  `bwm_late_*` = the evidence), not an OLT cap. The start offset: `start_offset_mode` (`auto` = changed in service after 3 s of
  that evidence, at most once each way per start; `off` = only at an OLT Deactivate, as the original firmware;
  `header` / `zero` forced), `start_offset_enable` (the flag now), `start_offset_bytes`, `start_offset_streak`,
  `start_offset_changes`; after a change `start_offset_last` (flag), `_by`, `_bytes`, `_age_s`, `_early` / `_late` / `_lost`
  (the evidence it acted on) and the kernel line `… start offset X bytes applied in service`. It adapted: a change, then
  `allocations_lost` and `bwmstat_plogap_acks` stop climbing, no Deactivate within a minute. It did not: no change in `auto`
  (`_streak` keeps restarting = intermittent evidence), or still climbing after one (send the report).
- **Upload held near 1/125 of the plan** (e.g. 4 or 10 Mbit/s on a 500-Mbit/s line): `service_map.json` `rate_up.pir_kbps` is
  that low and `td_unit.unit` is `bytes` — the OLT sent kbit/s (its `pir` is round in kbit/s: 512000, 1342177 = no limit) and the
  module read bytes per second. `td_unit.by` / `why` say why; the fix is the custom profile's compatibility switch `rate_x125`
  (then `by` `owner`). The opposite (`kbit` where the OLT counts bytes) leaves the upload unlimited by the module, never capped.
- **MIB-reset loop** (the OLT restarts the set-up again and again): O5 entered and left every 6-60 s, `o5_entries` and
  `omci_stats.json` `mib.resets` climbing together, later `Deactivate_ONU-ID` (`events.json`) when the OLT gives up;
  INDEX.txt's `## mib resets` counts the restarts. The cause is `assist.json`'s `omci.reset_loop` (`trigger`, `check`,
  `basis`): among the requests after the cycle's last write, the one refused or re-sent (often a vendor ME:
  350, 373 on Huawei), else a refused last write, else a maker-specific read. NOT the last request before the reset: a Get
  ONU2-G (257) OMCC version read starts EVERY set-up, looping or not. Fixed when a new report's `restarts` stops growing.
- **OMCI stall or silence**: `The MIB could not be copied for the OLT's upload` = memory was short: uploads go unanswered until a
  copy succeeds. In O5 but no OMCI after a MIB upload, or the OLT reads ONU-G (256) / ONU2-G (257) / software
  image (7) and stops → it expects its own device's identity (vendor id, equipment id, versions): in `persona` (§5)
  the label rows of `cells[]` `in_force.from: module` = no base in force; a change `refused` / `unused`; `evidence.match` `provisional`.
- **The router sees no link until the module is re-seated**: `/proc/driver/onu/host_lane` (slow ticks). `an=off in_sync=yes
  decision=fallback` = the lane fell back to a forced link after 2.5 s without the router's auto-negotiation pages and stays
  so until the lane is dark 4.5 s or the port is re-configured; a router that insists on negotiating gets no link. That
  forced link comes back at once after a loss (`fallback_resumes` counts it; `link=up decision=pending` for ~2.5 s after = the pages re-checked behind it). `an_first_try` = when the router's
  first page came since the port was set up: 0 none yet, N = at the Nth half-second poll after sync (`an_first_look=1`: within
  20 ms of sync, before poll N) — how soon this router negotiates. Counters
  since load (`sync_losses`, `rekicks`, `an_fallbacks`, `an_pages`): compare two slow ticks. A loss of sync is
  confirmed before the router's link goes down: `loss_gone_reread` / `loss_gone_<N>ms` = over within N ms, absorbed (no
  outage); `loss_down_1s` / `_10s` / `_longer` = the link went down, by how
  long sync stayed away (`loss_down_open=1`: still away); `link` = what the router is given, `look` `confirming` / `down` = a
  loss being judged / watched. `rx_code_errors` (8b/10b errors; `_full` > 0 = more than counted) climbing = the electrical lane
  itself is poor (contacts, cage, the router's port), the likely cause of the losses.
- **The shared-fibre measurement** (`/proc/driver/onu/pon_load`, slow ticks; totals only, never one home's):
  numbers since load, so difference two slow ticks. Upstream (`us_*`) and this module's own downstream (`ds_rx_*`, `ds_mc_*`
  the shared TV) are always read. The downstream sweep runs only when the user switched it on (`gpon.onu.pon_load_sweep`):
  `sweep_mode` 0 off · 1 on · 2 one sweep · 3 one slice; `sweeps` = figures made (`ds_foreign_bps_sum` / `sweeps` = the
  other homes' mean bit/s). `sweep_latched=1` = a safety check switched it off (until the user switches it off and on,
  or a restart; kernel line `shared-fibre sweep switched itself off: <why>`); `sweep_last_trip` says which: 0x001 PLOAM
  left O5 or changed state while it measured · 0x004 the GEM receiver's faults · 0x008 packet buffers · 0x010 receive
  errors · 0x040 this module's own traffic fell · 0x080 open too long · 0x100 the Port-ID filter did not answer · 0x200
  changed from an interrupt · 0x400 a restored filter row read back wrong. Its evidence: `sweep_trip_clauses` (the
  checks that fired), `sweep_trip_before` / `_after` / `_limit` (the first counted check's numbers: e.g. free buffers
  before, after, the floor), `sweep_trip_bits` (error bits that rose), `sweep_trip_foreign_frames` / `_bytes` (what that
  slice let in), `sweep_own_trip_*` (the 0x040 window). Health while it runs: each judged slice compares its open window
  with a closed one just before, so `sweep_own_short` / `sweep_own_judged` ≈ 0.5 = our own traffic unharmed, and
  `sweep_err_<x>_against` / `_judged` ≈ 0.5 per error class (hec header errors · fcs · omci · dmaw DMA writes · ictrlg
  receiver faults · dfifo data FIFO; `_ctrl` / `_dwell` = windows that saw it: a noisy line shows both alike); a trip needs
  58 of the last 64 (`sweep_own_window_short` / `sweep_own_window`). Not faults: `sweep_line_changes` (each holds it 60 s:
  `sweep_hold_rejoin`), `sweep_hold_signal`, `sweep_drop_signal` / `sweep_drop_fec` (bad signal / uncorrectable FEC:
  held off, the slice's figure dropped), `sweep_deferred`, `sweep_aborts`, `sweep_fsqm_not_ours` (buffers moved by something
  else, e.g. an upload). `rxpid_timeouts_*` / `rxpid_mismatches` > 0 = the Port-ID filter's RAM misbehaved.
  `sweep_budget_ends` = looks ended early because they let in enough (a busy neighbour: not a fault, the figure kept);
  `sweep_intake_max` = the most one look let in (buffer segments); the 0x008 check trips past max(256, free / 8).
- **Service/VLAN mismatch**: the services exist but the router gets no traffic: `service_map.json` says per service which
  VLAN the router must use (`us[].router_vid`) and whether it reaches the router at all (`delivered`, `why`); compare with what
  the router sends and with `persona.router_advice[]` (§5); LAN counters moving one way only; a service on a port type the module does not offer (VEIP vs Ethernet
  UNI → result 5 on ME 11/329). An `absent_uni` service is lost only if one of its `plan.vids` has no delivered carrier or its
  `traffic` is `seen`; else `svc.absent_uni_duplicate`.
- **A VLAN that works then stops** (DHCP dies after minutes, PON still O5, `mib.log` unchanged): a `gem` whose
  `rx_bytes`/`tx_bytes` flatline between slow ticks while HEALTH stays `PLOAM=5` (`los=0`, steady `p1490`) names, via its
  `port_id` (section 6), the service whose datapath (OLT side or a GEM/bridge state) stopped — not the fibre.
- **Several VLANs "fighting"** (services never up at once, typically VEIP: an IP on one VLAN, then another, the first
  drops): ONE GEM grows both ways, the others froze. Seen on ALCL/Nokia: SEVERAL MAC bridges with a port on the module's one
  LAN port, which enters only ONE (`vlan_hw` `lan_ports[].interworking.bridge_port`); a service in another bridge receives
  but never sends. Per service: VID →
  `tagging_filters` → mapper bridge port → its `bridge` → GEM; `service_map.json` `lan` (rule `R1`: the port at the router
  point) and each service's `delivered` / `why`.
- **Management VLAN gets no lease** (`gpon.onu.mgmt_vlan` set, syslog `mgmt … udhcpc: broadcasting discover`, no `lease
  obtained`): (1) `omci_trace.log` must show `Create response class 171 … inst 0xfffd … result 0` (else the module's fault).
  (2) `gpe_lanport_vlan` row 4: ingress AND egress ext VLAN on, else `host` sends untagged. (3) The `role=ip-host` bp line
  between slow ticks, with `/proc/net/dev` `host`: `ibp_good` grows with host's tx = DISCOVERs enter; `ebp_good` and
  `ebp_discard` 0 = no reply came (operator side, or another tag expected); `ebp_discard` grows = dropped at the IP host's
  egress filters (module); `ebp_good` grows, `host` rx 0 = lost before the netdev (driver). The router's pass-through on that
  VLAN proves the OLT carries it, not that the BNG answers a second client.
- **The OLT pushes firmware** (ME 7, `olt_requests.json` `sw_download`): `crc_mismatch` + `bad_windows` > 0 = sections
  lost; every ~15 min = a restarted push; `rejected` = shorter than 64 bytes (not firmware); `stored` with `version_source`
  null = taken without a version (the owner can set `gpon.onu.olt_fw_version`); `stored` + `pretend.active` = taken: the unit runs its
  own, re-registered after Activate (`OLT ACTIVATE … PRETENDED`); `not_kept` changes nothing the OLT sees. Repeats after
  `stored` = the OLT reads a version it did not push. `… a real slot` = an Activate with no push: the next upload must show it
  active; committed too, unless the line says `stays committed` (the model's ONT waits for the OLT's Commit; a restart without one
  brings the committed image back).
- **A drop: who acted first** (`drops.json`): O5 → O2, no alarm, a `Deactivate_ONU-ID` to our `onu_id` just before = the
  OLT deactivated the module (O6 = signal lost); `Assign_ONU-ID` `target=other` in the same seconds = it re-ranged other ONUs
  too (an OLT / PON event; `neighbour=A`, `B` … = how many, and whether the same one again); a second exit right after O5 = a refused quick return.
- **A drop (O5 → O6) on a clean line**: read the end of its `steptrace_NNNN.txt`. `# lof_events`: `lof` = the IRQ first saw
  loss of frame (`dsstat` = sync state), `ploam` = a PLOAM arrived, `fsm O5>O6` = the decision (`thread_start` = its
  thread began). `Deactivate_ONU-ID` before `lof` = the OLT acted first; `fsm` ≥ 20 ms after `lof` = a late thread; `lof` a
  few ms after an `F`/`X` = that program came first. `# rx_events` (`recent=<ms>:<v>`, `driver_mono_ms`
  clock), an event just BEFORE O6: `dsm_reset` = clock recovery reset (`dsm` outside `low`..`high`); `apd_off`/`apd_on` =
  photodiode supply off/on (`itemp_range`); `intrx_lol`/`lol_recheck` = the receiver lost lock (light loss too). After O6
  or at start-up = effects. `checks` growing = the DSM check runs.
- **Software trouble**: `Oops` / `Call Trace` / `BUG` / `RT throttling activated` / a storm of one kernel line / a daemon
  restarting in `syslog.log` / `missing>0` after start / `== dmesg WRAPPED` (lines lost). A `Call Trace` whose epc is
  `optic_cli_sscanf` in the `optic` tool is a known harmless unaligned-access report. A restart nobody asked for: INDEX.txt
  `previous_boot` first, then BUILD.txt's `previous boot's kept kernel log` = the kernel's last lines before it (empty after a
  power cut); a `pon_watch: memory is low` line there = memory ran out before it (the run that recorded the growth is gone with
  that boot's /tmp: `system.log` of the run since shows whether it grows again).
- **Slow web pages** (timeouts, `502`): `system.log` `rpcd_ms` (rpcd blocked), `avail` / `refault` (thrash), `web=` (each
  login holds ~40 KB in rpcd for an hour; the `<fds>` of rpcd and ubusd rising together, line after line = a page leaves bus
  connections open: at about 1,000 the pages stop; `/etc/init.d/rpcd restart` frees them). A kernel
  line costs microseconds and none goes to the serial pins with the console off.
- **Logger gaps**: `NOT COLLECTED` with `exit 2` for omci-trace = omcid is not running (or recorded nothing yet).
- **A board's pin that does not do its job** (RX_LOS, the chip's write protect, module-present, tx_fault): BUILD.txt
  `===== SoC pads and GPIO lines …`. `pinconf-pins`: `pin N (ioN): mux M` = the pad's function, M its place in that pin's
  list: GPIO is `mux 1` on every pin but io1-io3 (GPIO at 0 and 1); `pinmux-pins` = who holds each pin; `gpio` = each line in
  use (name, direction, level). A GPIO request switches its pad to GPIO.
  Read: `io5` = RX_LOS to the router (`mux 1` once its line is taken) · `io34` = the board chip's write protect (`mux 0` =
  still SPI: the chip cannot be unprotected, `chip_write` `wp_control`) · `io32` = the serial console's TX (`mux 0`) unless the
  board takes it (the G-010S-A's module-present: `mux 1`) · `io45` = SLIC (`mux 0`) unless the board's tx_fault (the Zyxel).

## 10. The module's Connection assistant (GPON → Connection page)
Five stages from the same sources, live, each `ok` / `warn` / `err` / `wait` / `unknown`:
`light.*` (ok · none · low · high) → `reg.*` (ok · in_progress · o1o2 · no_id · password · loid · disabled · ranging · flap ·
lost) → `omci.*` (ok · in_progress · silent · stalled · errors; a refusal outside the services is never
`errors`) → `svc.*` (ok · none · not_delivered · partial · unclear · settings: omcid's Service Map's `delivered` verdicts) →
`traffic.*` (ok · none · down_only · up_only). Frequent findings: `id.serial` (enter the operator device's serial),
`id.password`, `id.loid`, `id.olt_checks_identity` (copy the operator device's maker/model/versions), `me.unknown_class` (an
item answered "unknown"; no fix) / `me.unknown_instance` / `me.uni_type` (port layout VEIP ↔ PPTP),
`svc.not_delivered_<id>` (a service not reaching the router: `why`), `svc.conflict_<n>` (a VLAN setting of yours not
applied), `svc.owner_off_one` / `mc.tv_off` / stage `svc.owner_off` (a service, the TV, every service switched off by the
user), `fw.push_blocked` (the operator's software push, blocked); `quiet` ones (`omcid.persona`, `.accepted`,
`omci.other_refused`): no faults.
`assist.json` = its diagnosis at pack time: `stages[]`, `findings[]` (`code`, `facts`, `fix`), `attempts[]` (24 h of
re-registrations; `outcome` after 10 min: accepted = O5 held with OMCI · refused = only rejections (Password, LOID, O7) ·
pending · unknown); without consent no text or OLT identity.

## 11. Asking for help
Send the whole `pon_report.tgz` and say: what you did and when (time since power-on), the symptom, the operator and
connection type (PPPoE / IPoE / VLAN), the router, PPTP or VEIP, whether the operator's own device works on the same
fibre, and a screenshot of GPON → Connection. With consent on, share it privately (§1). Download it from GPON → PON Logger, or copy
`/tmp/pon_report.tgz` (re-packed at each download and stop, every 5 min with the slow tier on; `kill -USR1 $(pidof pon_watch)` = now).

## 12. Marker index (every file and marker pon_watch writes; checked against its code)
- Files: `NNNN.txt` `BUILD.txt` `PLAN.txt` `CONSENT` `once` `once.txt` `kernel.log` `syslog.log` `omci_trace.log` `system.log` (§4)
  `mib.log` `mib.json` `omci_first.log` `omci_latest.log` `omci_refused.log` (§4) `change.log` `steptrace_NNNN.txt` `omcid_stall.txt` (§5) `README.md` `INDEX.txt` `assist.json` (§10) `service_map.json` `profile.json` `library.json` (§5) `agent.json` (§13) `drops.json` `flash_health.json` `model.json` (§5) `/tmp/pon_watch` `/tmp/pon_report.tgz` `/var/run/pon_watch.json` (the LuCI page's status, not packed)
  `/usr/share/pon_watch/README.md` (this guide on the module).
- omci-ng documents: `monitor.json` `sfp_i2c.json` `ngd.json` `events.json` `live_now.json`
  `live_inv.json` `mib.json` `service_map.json` `olt_asked.json` `tv.json` `boot.json` `uboot_env.json` `agent.json` `drops.json` `cred_change.json` `omcid.json` `persona.json` `owner.json` `olt_requests.json` `omci_stats.json` · skipped:
  `mib.json` (§4), `agent.json` (§13), `drops.json` `library.json` (§5).
- Section markers: `===== <path or command> =====` (a /proc file, a kernel file, a BUILD.txt command) · `== <path> not present`
  (a file this kernel lacks) ·
  `== <path>: counts unchanged since tick N` (`rx_events`, §3) ·
  `===== /proc/interrupts` · `===== top` · `===== irq threads` · `===== per-GEM traffic (gpegtcg <i>)` ·
  `===== per-bridge-port traffic (gpebptcg <i>)` (§5) ·
  `===== mgmt VLAN probe (omng mgmt_probe)` (§9) ·
  `== mgmt-probe NOT COLLECTED` ·
  `===== VLAN hardware tables (omng vlan_hw)` (§5) · `== vlan_hw NOT COLLECTED` ·
  `===== QoS hardware and queue discards (omng qos_hw)` · `===== queue discards (omng qos_hw --drops)` (§5) ·
  `== qos_hw NOT COLLECTED` ·
  `===== omci-ng status documents` · `===== omci-ng <file>` ·
  `===== omci-trace` · `===== omci-kept` · `== omci-kept` · `===== ubus call` · `===== omcid-stall` · `== omcid-stall NOT COLLECTED` · `== <path> NOT COLLECTED` · `== dmesg total` ·
  `== dmesg UNAVAILABLE` · `== dmesg WRAPPED` (lines lost) · `== logread total` · `== logread UNAVAILABLE` (no logd) ·
  `== logread follower ended` (logd gone 10 s) · `== omci-ng <file> NOT COLLECTED` · `== omci-trace NOT COLLECTED` · `== omci-kept NOT COLLECTED` · `== proc-tier NOT COLLECTED` (§3) · `== omci-mib` (key,
  collection note) · `== ubus call … NOT COLLECTED` · `== change tier` (§3).
- Comment lines: `# pon_watch snapshot` · `# ⚠ fibre-less readings are EXPECTED to show PLOAM O1` · `# --- slow tier` ·
  `# --- LATCH tier` · `# --- change tier` · `# the provisioned view at this pass` · `# pon_watch step trace` · `# rx_events at the dump` · `# lof_events at the dump`
  (a step trace's last lines, §9) · `# cost` (time and bytes of one table read) · `# NOT READ` (change pass over
  its budget) · `# (cut at N bytes)` · `# captured` · `# pon_watch tick` (section head in the .log files) · `# <file> is full` · `# mib.log` · `# system.log`
  · `# omci_trace` (the recorder's own first line) · `# omci-trace`, `# omci-kept` and `# omci-mib` (counts of masked / blanked values; a read or a tick cut, records overwritten: §4) ·
  `# vlan_hw` (count of credential-shaped values blanked, defence only) ·
  `# pon_watch --scrub-omci` and `# scrub-omci` (not in a report: the head and the counts of `pon_watch --scrub-omci FILE`, the same export over an OMCI log that is not this unit's — the original ONT's session a user sends with a model report) ·
  `# pon_watch` (BUILD.txt: values blanked) · `# (pon_watch: …)` (BUILD.txt: a command stopped at 30 s or
  cut at 1 MB) · `# pon_watch build info` · `# the plan itself` · `# off` (PLAN.txt: an entry that does not run in this run) ·
  `# pon_report INDEX` · `## runs` · `## timeline` · `## mib resets` · `# pon_watch report` (README.md when this guide is missing) ·
  `# CPU%` (the top table's legend).
- Line kinds: `HEALTH` · `RAW` · `MISSING` · `serial_vendor` (INDEX.txt) · `gem` (per-GEM traffic) · `bp` (per-bridge-port traffic) · `netif` · `netstat` · `PID` (the top table) · `percpu` · `pinned` (top) ·
  system.log: `tick` (`up` `tmp_used` `majflt` `procs` `rpcd_ms` `web` `top`) ·
  INDEX.txt: `packed_utc` `release` `kernel` `archive_personal_data` `archive_never_included` `left_out_runs` `run` `file` `snapshots` `rotated_out` `memory` `previous_boot` (`requested` `memory_low` `last_line`)
  `assist` `last_resort` `service_map` `profile` `library` `agent` `drops` `flash` `model`
  `status` `source` · PLAN.txt: `pon_watch` `CORE` `SLOW` `CHANGE` `LATCH` `OFF` (a part switched off, and why) `NEVER` `OMCI-MIB` `OMCI-NG` `OMCI-TRACE` `interval`.

## 13. Working with an AI agent (`omng agent`)
The module has an agent API (off by default; GPON → PON Logger switches it on). To ACT on a unit use its guide, `omng agent help`;
to READ a report, this one.
- Every change through it is a trial that undoes itself unless confirmed — also when the line got worse (omcid down, O5 lost, a
  reset loop), the agent went quiet, or after a restart.
- `agent.json` (archive root) is its log: `open` (the trial now: changes, `revert_in_s`, `verdict`) and `history[]`
  (`changes[]`: `target`, `old` → `new`, `effect` (`none`: nothing reads it); `outcome` kept / reverted /
  partly / revert-failed / apply-failed (`done`: an action or a command); `verdict` held / better / same (a reset loop went
  on) / worse / no-signal / undecided / too-short / no-effect; `by_close` timer / boot / person / switch;
  `why`; `olt` = what the OLT did in the window `before` the apply vs `after` it — `mib_resets`, `writes`, `refused`, `ploam`,
  `delivered`, `window_s` — and `says`, the two in one sentence). Credential values read "(hidden)"; without consent `old` / `new` /
  `note` are gone. A `persona_answer` change = a fixed answer to that request
  (olt_asked.json `answer` `owner`).
- With §9: `reverted` by `timer` with `why` "omcid …" or "a reset loop" = that change broke the line (what NOT to do); `kept` = it
  worked on this line; `olt.after.mib_resets` above `before` = the OLT rejected the change even where the line came back.
