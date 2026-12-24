# Peter-Pon for the FALC ON SoC

Current OpenWrt for GPON SFP modules built on the Lantiq FALC ON chip. Plug the module into your router's SFP cage: to the
operator's OLT it is the operator's own ONT, and every service the OLT sets up arrives at your router.

**See it run:** https://metal-stress.github.io/peter-pon-falcon/ · **Chat:** https://discord.gg/QAzWsfbXxh

![Status › Realtime Graphs: traffic, optics, temperatures and errors, one sample a second](media/live_realtime.gif)
<sub>Status › Realtime Graphs. The firmware's real page, served by its real web stack; the module behind it is simulated, so the readings are examples.</sub>

## What it is

A GPON SFP module is a complete fibre terminal and a small Linux computer. The vendor's firmware for these modules is a
2014 OpenWrt fork on Linux 3.10. Peter-Pon replaces it:

- **Base:** the current OpenWrt (Linux 6.18, apk packages, the nftables firewall), built from OpenWrt's source at a pinned
  commit. The image has no default package feed: it runs 16 KiB memory pages, whose packages (`mips_34kc_16k`) OpenWrt's
  feeds do not carry, so an extra package is built with this tree and installed from its file (below).
  Every setting is in UCI, services run under procd, an upgrade keeps your settings, and on the 16 MiB modules two firmware
  slots give you a way back (the 8 MiB Zyxel PMG3000-D20B has room for one). The web pages answer over HTTP and HTTPS.
- **Drivers:** the vendor's five GPON drivers, ported to the new kernel and built into it. About 100 of their bugs are fixed,
  memory-safety holes among them, and they differ from the vendor's behaviour in 120-odd deliberate places.
- **Hardware:** Linux uses both of the chip's virtual processors (the vendor's firmware gives one of them to its EEPROM
  program), all six packet processors are used (the vendor's uses four), and the EEPROM your router reads is served by our own
  engine.
- **OMCI:** our own daemon. To the OLT the module is the operator's own ONT: a library of 29 ONT models (the ONT Profile page says how
  far each is known), 84 more known by their identity, and custom profiles you can share. Each service is delivered the way you choose: as the OLT set it up, untagged,
  on another VLAN, or QinQ. Firmware an OLT pushes is never installed.
- **It finds and repairs:** the connection assistant knows 163 conditions, says what stops a line and applies the fix it knows,
  with undo.
- **Web interface:** GPON pages for the status with a live drawing of the fibre, Connection, ONT Profile, ONU Configuration,
  PON Logger, Flash, Under the hood and About. English, and seven more languages as separate packages.
- **Tools:** one program for everything (`omng`), the PON Logger (reports with personal data masked by default), a report
  form that opens an issue here, and an API for scripts and AI agents (`omng agent`).
- **From a PC:** [ponfigurator](ponfigurator/README.md) (Linux, Windows, macOS; pages in the browser, or a console) reads the
  module, makes the backup, shows what will be written, installs Peter-Pon after one confirmation and sets the module up. It has run
  on a real MA5671A, from Linux and from Windows, and a user has installed with it on a real Nokia G-010S-A; not yet on a real
  Zyxel PMG3000-D20B, nor on a Mac.
  [add-languages](lang_repack/README.md) (Linux, Windows) builds a language of the web interface into a copy of the firmware file.
- **Fast to start, restart and upgrade:** the module answers on the LAN 14 s after the boot loader starts it, against 53 s for
  a community build of the vendor's firmware on the same module, while running far more. After a restart it answers again
  in 17 s, and the internet runs until the last moment. An upgrade writes only what changed, or goes into the other firmware slot,
  while the line stays up; the internet is gone for one restart, about 20 s on our test line.

![ONU Configuration: authentication, what the OLT sees, delivery](media/config_flow.gif)
<sub>GPON › ONU Configuration: the three steps from the operator to your router. Real pages; a simulated module and example data.</sub>

## Where it stands

It carries real GPON traffic, and people running it on their own lines have sent more than 170 reports so far, from OLTs of several makers.

| Module | State |
|---|---|
| Huawei MA5671A | supported |
| FS GPON-ONU-34-20BI | supported (the same board) |
| Nokia G-010S-P | supported (the same board) |
| Nokia G-010S-A | experimental: a serial adapter for the first install; it has carried a line |
| Zyxel PMG3000-D20B | experimental: a serial adapter for the first install; it has run off fibre only |

Also experimental: writing the router-facing speed into a module's own EEPROM chip (untested on hardware).

**Still the vendor's:** the packet engine's firmware, the default tables and the default EEPROM contents. This repository ships
none of them: the build takes them from firmware you already have (your module's original firmware, a community build or a
flash dump) and checks every file. The ONT models the module can present to an OLT are our own data, from which the build
writes the daemon's MIB texts.

![GPON › Connection: one lane per service, from the operator to the router](media/delivery_lanes.png)
<sub>GPON › Connection: what the OLT set up, what the module does, what the router gets. Rendered from the project's test data; the VLANs are examples.</sub>

![Choosing how a service reaches the router](media/delivery_choice.gif)
<sub>Click a lane's router side to choose how that service arrives. Real page; a simulated module and example data.</sub>

![Status › Under the hood](media/live_hood.gif)
<sub>Status › Under the hood: the module part by part, live. Real page; a simulated module, so the readings are examples.</sub>

## What is planned

- **Router mode, in stages.** Today the module is a bridge: every service goes to your router. First, an opt-in mode in which
  the module itself terminates the internet service (PPPoE, IPoE or DHCP) and routes it to the router in software, with its
  throughput limit stated; TV and the other services stay on the hardware path. Then services that can end on the module
  itself, such as the operator's management client and voice. Then routing in the packet engine, with the layer-3 acceleration
  firmware a contributor has written for it (see the credits).
- **Our own boot loader, for those who want it.** A still faster start, the EEPROM answered from the first moment, and a
  fall-back to the other slot when an image does not boot. It stays optional: every release works with the boot loader the module has.
- **Registering again at once when the OLT changes,** instead of at the module's next wake-up.
- **Our own packet-engine firmware,** written from a specification of what each stage does, with the vendor's behaviour as the
  bar and less space used, which leaves room for router mode.

## Build

You need a Linux host with OpenWrt's usual build packages, `unsquashfs` (the `squashfs-tools` package) and about 15 GB of
disk, and a copy of the module's original firmware for the vendor files (below). Start in an empty working folder and put
the firmware file there (`FIRMWARE.bin` below stands for its name); every command below says where it runs.

```sh
# in the working folder
git clone https://github.com/metal-stress/peter-pon-openwrt-falcon.git
./peter-pon-openwrt-falcon/setup.sh openwrt
cd openwrt
# from here on, in the working folder's openwrt/
./scripts/fetch-vendor-files.py --image ../FIRMWARE.bin
make -j"$(nproc)"
```

`setup.sh` clones OpenWrt at the pinned commit (`openwrt.pin`) into `openwrt/`, applies `patches/` (our changes to OpenWrt's
own files), copies `tree/` (our packages) over it, takes the feeds at their pinned commits (`feeds.pin`) and seeds `.config`
from `config.seed`.

`fetch-vendor-files.py` takes the vendor's files (the packet engine's firmware, the default tables, the default EEPROM images)
and checks each against the checksum the build expects. `--image FILE` reads the vendor's SquashFS root
file system out of a firmware image of the module (a uImage followed by SquashFS), a .zip holding such images, a dump of an
image partition or a whole-flash dump; `unsquashfs` does the unpacking. Instead of an image: `--rootfs DIR` (an unpacked root
file system) or `--ssh root@ADDRESS` (a module running its original firmware or this one, read only; one running this firmware
holds no default EEPROM images). `./scripts/fetch-vendor-files.py --check` lists every file still missing and the inputs known
to hold it. The fetched files are the vendor's: the script lists them in the OpenWrt checkout's local Git excludes, so they
stay out of a commit there. Changes to this project are made in this repository, not in the OpenWrt checkout.

The build writes the firmware to `bin/targets/lantiq/falcon/openwrt-lantiq-falcon-huawei_ma5671a-erofs-sysupgrade.bin` (one
image for every supported module). The seven translations are separate packages, not part of the image:
`bin/packages/mips_34kc_16k/base/luci-i18n-peterpon-<language>-*.apk` (ar, it, ms, pt, ru, tr, zh-cn). To add one, open
System › Software › Upload Package... on the module and choose its file; install it again after each upgrade. If the pages
stay in English, choose the language on System › System › Language and Style.

The two PC programs have their own source and build steps, outside the firmware build: [ponfigurator/](ponfigurator/) (its
`SOURCES.txt`) and [lang_repack/](lang_repack/) (its `README.md`). Both are built with one pinned Zig toolchain.

## Install or upgrade

From a PC with [ponfigurator](ponfigurator/README.md): give it the module's address and a release archive. By hand, the rest of
this section. First, which module:

- **Nokia G-010S-A, Zyxel PMG3000-D20B:** the first install converts the flash and follows that board's own guide, not the
  steps below: [install/G010SA.txt](install/G010SA.txt), [install/PMG3000.txt](install/PMG3000.txt). Once converted, both
  upgrade with the steps below.
- **Huawei MA5671A, FS GPON-ONU-34-20BI, Nokia G-010S-P:** the steps below, from any firmware.

From the working folder's `openwrt/` (where the build ran), with the module's address in place of `MODULE` (and its login
in place of `root` where its firmware uses another):

```sh
img=openwrt-lantiq-falcon-huawei_ma5671a-erofs-sysupgrade.bin
scp -O ../peter-pon-openwrt-falcon/install/install.sh "bin/targets/lantiq/falcon/$img" root@MODULE:/tmp/
ssh root@MODULE "sh /tmp/install.sh /tmp/$img --dry-run"
```

The dry run writes nothing: it says which path it takes and what it would write. When that is what you want, the same
without `--dry-run`, in the same shell (it uses `$img`):

```sh
ssh root@MODULE "sh /tmp/install.sh /tmp/$img"
```

On a module that already runs Peter-Pon (a build of this source, started from flash), the installer upgrades the running
firmware in place with OpenWrt's `sysupgrade`, which keeps the settings, on any slot layout the Flash page can set; the module
comes back on the same address (if the boot loader is set to start the other slot next, the installer says so first). On a
module that runs r708 or later, `--free-slot` writes the other slot instead, with your settings, while the line stays up; so does
System › Backup / Flash Firmware, where you choose when to restart into it.
From any other firmware the installer writes the other firmware slot and starts Peter-Pon with its default settings: nothing of
the old firmware's settings is carried over except what the boot loader's settings hold (the laser calibration, and the GPON
serial number and password where the old firmware kept them there), and the old firmware stays in its slot, with the command
that starts it again printed at the end.
Either way the module restarts by itself within a few minutes; after a first install, open the address
the script printed, user `root`. It is the boot loader's own address (its `ipaddr` setting, 192.168.1.10 unless it was
changed) when the boot loader passes it to the firmware, and 192.168.1.1 when it passes none.

## A problem, or an idea

In LuCI, GPON › PON Logger › Download report gives one file with what we need to look at a problem; personal data (MAC and IP
addresses, host names, the equipment ID and versions of the module and the OLT) is masked by default, and the page's "Include
personal data" option keeps it. For a public issue, make the report with that option off (the page's Personal data line reads
"masked (no consent)", and so does the report's `INDEX.txt`) and look at what the file holds before you attach it. Open an issue here and attach it, or use Report to the project on the same page.

A security problem: report it privately, on this repository's Security tab (Report a vulnerability), not in a public issue.
One thing to know: a LuCI login given only read access to the GPON pages cannot change the module, but it does see the
line's credentials (serial, PLOAM password, LOID). OpenWrt creates no such login by itself.

## Licences

Each part keeps the licence of what it is or builds on, and every source file names its own. The copyright notices are in
each component's own `LICENSE` file and in the source files' headers; `LICENSES/` holds the licences' standard texts (the
`<year> <owner>` line of `LICENSES/BSD-2-Clause.txt` and the `<year> by <author>` line of `LICENSES/0BSD.txt` are the
templates'). What the OMCI tools' package holds beside its own code, and under which terms, is listed in
`tree/package/gpon/omci-utils-ng/src/LICENSES/README.md`. The vendor's files the build takes from your firmware (above) are
not in this repository, and none of these licences covers them.

| Part | Licence |
|---|---|
| The GPON and optic drivers (`package/gpon/gpon-onu-drv`, `gpon-optic-drv`) | GPL-2.0-only OR BSD-2-Clause, as their vendor published them |
| Their build helpers from GNU Automake (`compile`, `depcomp`, `install-sh`, `missing`: in `gpon-onu-drv/src/build-aux/` and `gpon-optic-drv/src/`) | GPL-2.0-or-later with the Autoconf exception, and the X11 licence for `install-sh`, as each file says |
| The network and LED drivers (`gpon-onu-drv/src/netdev`, `led-trigger`), the vendor's own sources | GPL-2.0-only, as their headers say |
| The EEPROM driver (`gpon-sfp-i2c-drv`), written to stand for the vendor's module | GPL-2.0-only OR BSD-2-Clause, as that module declares; its EEPROM engine (`src/engine/`) GPL-2.0-only |
| The OMCI daemon and tools, the EEPROM engine, the logger, our kernel patches and build files, the watchcat override | GPL-2.0-only |
| Two imported pieces the OMCI tools link (`package/gpon/omci-utils-ng/src`): the XZ decoder (`src/slot_inspect/xz-embedded`) and musl's SHA-512 crypt (`lib/sha512crypt`) | 0BSD and MIT, as their files say |
| The two PC programs (`ponfigurator/`, `lang_repack/`) | GPL-2.0-only; what they link is listed in each folder's `SOURCES.txt` |
| The LuCI pages, the translations, and our changes to LuCI and to its Footstrap theme | Apache-2.0, as LuCI |
| This README, the guides under `docs/` and the pictures under `media/` | CC BY 4.0 (`LICENSES/CC-BY-4.0.txt`): copy, adapt and republish them with credit to Peter-Pon and a link to this repository |

## Credits

- **Wacke Cao** (https://www.right.com.cn/forum/thread-8220173-1-1.html) — for the firmwares he released for the MA5671A and its
  sister modules — among them 基于新版固件修改 (beta 2026.08.14), whose userland Peter-Pon started from — and his omci-utils, the
  base our omci-utils-ng grew from (https://github.com/wackejohn/OpenWrt-Ponstick, published here with his permission); and for
  testing Peter-Pon on his own fibre.
- **Daniil (shteudguy)** (https://github.com/shteudguy) — for working out the complete instruction set of the chip's packet
  engine, writing a compiler for it and a fully working layer-3 acceleration firmware for that engine, with its tooling — to be
  included in Peter-Pon at a later time; and for testing Peter-Pon on his own fibre: his reports found real bugs.
- **Optic00** (https://github.com/Optic00) — for his careful review of the first public release — two reports that made the
  firmware safer, and the project's first pull requests, six fixes, all merged; and for testing Peter-Pon on his own fibre.
- **Anthropic** — for creating Claude, the AI that built this firmware together with us — this project would not have been
  possible without it.
- **SpaceX AI** — for creating Grok, and for the compute Claude runs on.
- **Google** — for creating Gemini: Gemini Carbon, along with Neon agents, reviewed the code and the release with us.
- **OpenAI** — for creating Astra, which joined the party late but quickly made decisive contributions.
- **The OpenWrt project** (https://openwrt.org/) — the operating system and the web interface (LuCI) this firmware is built on.
- **Anime4000** (https://github.com/Anime4000) — for his fixes and improvements to the Lantiq and Realtek GPON module firmwares,
  when agentic AI was not yet a thing.
- **The people who published sources and firmwares along the way** — 鲜牛奶 (Fresh Milk), 色铁 and 封印帝国, whose work Wacke Cao's
  firmware builds on, T-0's calibration recovery, Carlitoxx's V1 firmware, and more.
- **The FALC ON chip** — the silicon all of this runs on.
- **hack-gpon.org** (https://hack-gpon.org/) — and the OpenWrt forum — where most of what is known about these modules was first
  written down.
- **Contributors** — for firmware dumps, OMCI recordings of their operators' own ONTs, beta testing and reports: JPatas, notjones,
  @AliBabacan_0 (Telegram), GBember, [@micallan17](https://github.com/micallan17), sudo,
  [@simonebortolin](https://github.com/simonebortolin), spektykles, [@Thaad-QR](https://github.com/Thaad-QR),
  [@KYTECHNGAMING](https://github.com/KYTECHNGAMING), [@Tersinemuhendis007](https://github.com/Tersinemuhendis007).
- **Beta testers** — for running the firmware on their own lines and sending reports:
  Surveil, [essarouri](https://essarouri.com) (@essarouri, Discord), Pavel (@welder_pb, Telegram),
  DS8 ([@x5abeerx](https://github.com/x5abeerx)), Abdulrahman (@NetworksGuru, Telegram).
