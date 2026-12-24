#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# g010sa.sh (v9) — the reversible flash-layout conversion of a Nokia G-010S-A (CIG board) to the
# G-010S-P / MA5671A two-slot layout, with our firmware written into its new image1 — and the way back to
# the stick's original flash, byte for byte, from a backup the owner keeps on a PC. Run ON the stick, as root:
#
#     sh /tmp/g010sa.sh status | backup | read NAME | verify-backup [NAME…] | convert IMAGE | restore    [--dry-run] [--machine]
#
# Tested off the board on a simulated A (its flash, its env, a model of its U-Boot with CIG's boot counter): both directions
# end to end, a power cut at every flash write, the refusals.
#
# THE A (DATA): U-Boot 2015.04-lantiq-gpon-1.3.6.1; map uboot 256k · uboot_env 512k · image0 6144k at 0xC0000 · image1 6144k
# at 0x6C0000 · configfs 1024k · logfs 2112k · ri · sfp · ribackup 64k each; the env exactly like ours (two 64 KiB copies at
# uboot_env+0/+0x40000, flag 1 active / 0 obsolete); Nokia's select_image picks the slot from commit / next_active; CIG's bootm
# adds one to boot_fail and SAVES the env at every start, and at 8 switches to the other slot.
# WHICH SLOT STARTS is what bootcmd runs: `run flash_flash` (as shipped) runs select_image, which decides; `run boot_image0`
# (DATA: an A on the community firmware) starts image0 at every start and never runs select_image — its text and commit /
# next_active then decide nothing. select_image is Nokia's, or (DATA: another A on the community firmware) that firmware's own: the
# same choice with committed_image in the place of commit, and boot_fail set to 0 at every start. All three are the stick's
# ORIGINAL state for this tool (backup, convert); any other bootcmd is refused.
#
# WHAT IT DOES
#   backup         read only: prints what this stick holds (partition, offset, size, md5) and the PC commands that copy each
#                  partition off it (`read`), one file per partition. Nothing is staged on the stick: /tmp is RAM.
#   read NAME      the partition's raw bytes to stdout (and nothing else): ssh <login>@<stick> 'sh /tmp/g010sa.sh read image0' > image0.bin
#                  (<login>: the login of the firmware the stick runs now (root on Peter-Pon; ONTUSER on Nokia's own firmware))
#                  The partition is read ONCE and hashed as it is sent (tee into md5sum through a fifo): the md5 of exactly the bytes
#                  sent goes to stderr ("[g010sa] read NAME md5 …", the PC helper checks its copy against it) and to
#                  /tmp/g010sa/read.NAME (only the md5 — the bytes are never kept on the stick).
#   verify-backup  each /tmp/g010sa/NAME.bin uploaded BACK from the PC is compared (cmp) with a fresh read of the flash; on a match
#                  its md5 is recorded in /tmp/g010sa/ok.NAME and the upload deleted. convert refuses until all nine match.
#                  An `asread` partition (PART_KEEP below: logfs, which the firmware rewrites at every login) is
#                  accepted when it equals the flash OR its md5 is the one `read NAME` sent in this start (read.NAME): the
#                  partition as it was at the moment of reading, one read, self-consistent; convert never compares it again.
#                  Every `exact` partition keeps the strict cmp and convert's re-check.
#   convert IMAGE  (from image0, Nokia's map; IMAGE = our …-sysupgrade.bin copied to /tmp) — after the preflight (the image's own
#                  checks too: uImage header, sysupgrade trailer, a root file system after the kernel, room for 5 erase blocks of
#                  settings in the 8 MiB slot), in this order, each step checked and skipped when done:
#                  M  the md5 of every verified partition into the env (g010sa_backup): the way back checks the PC files against
#                     it, and a convert interrupted by a power cut resumes without a new upload (the env survives; /tmp does not);
#                     in the same write boot_fail 0 (Nokia's firmware resets it after every start; the community one does not), so
#                     a power cut between W and E leaves eight starts on image0 whatever the counter read on arrival;
#                  U  (only on Nokia's own firmware, which mounts configfs on /configs and logfs on /logs) its system logger
#                     stopped and both unmounted, then checked unmounted (STOCK_MOUNTS below); a holder it may not stop is named
#                     and refused before M (nothing written);
#                  W  our firmware into the new image1 (0x800000-0x1000000) WHILE THE STOCK FIRMWARE STILL HAS ITS
#                     PARTITIONS AND ITS NETWORK, written over the stock partitions it replaces (W_PARTS: image1 — its first
#                     1.25 MiB 0xFF, the new image0's tail — configfs, logfs; ri, sfp, ribackup are left for our firmware's first start), each read back against the bytes it
#                     must hold;
#                  E  ONE env transaction (fw_setenv -s): the MA5671A select_image + `setenv boot_fail 0`, bootcmd run flash_flash
#                     (so that select_image runs at every start: its counter reset holds only then), addmtdparts0/1 7424k/8192k,
#                     kernel1_offs 0x800000, max_kernel_size when our kernel needs more, image0_is_valid 1, image1_is_valid 1,
#                     committed_image 1, asc0 3 (the serial console OFF — on this board it holds the SFP's
#                     module-present and TX_DISABLE pins, and a router that checks module-present does not see a module with
#                     the console on; 3 is the board's own built-in value and Nokia's) — the A's own boot commands (flash_flash,
#                     boot_image*, checked to be the A's chain first),
#                     goi_config and every identity variable untouched; read back.
#                  Then: reboot — our firmware starts. Our firmware is written BEFORE the layout switch because Nokia's own
#                  firmware needs configfs / logfs / ri, which the new map no longer names: started on that map it has no ONU
#                  driver and no network, so nothing could be installed from it afterwards. The stock firmware on image0
#                  stays only for the way back (restore stage 1 gives it its own map again).
#   restore        stage 1, from our firmware on image1: image0 written back from the PC copy (read back), then ONE env
#                  transaction: committed_image 0, image0_is_valid 1, addmtdparts0 = the backup's own (Nokia's map), so the
#                  firmware on image0 next starts on its own partitions. Stage 2, from that firmware on image0: (on Nokia's own
#                  firmware the same U as convert's first) image1, configfs,
#                  logfs, ri, sfp, ribackup written back (each read back), then the U-Boot env LAST: two throw-away env writes
#                  make both copies an env that starts image0, a third when needed puts the active copy where the backup has
#                  it, then ONE pass of the backup's 512 KiB over uboot_env (copy 0 first, then copy 1) — at every instant one
#                  valid copy exists with a flag pair U-Boot decides (1,0)/(0,1) or alone, and each one starts image0. The end
#                  is the backup's mtd1 byte for byte; image0 is byte for byte the backup's until the firmware on it next
#                  writes its own settings.
#
# THE INVARIANTS  · mtd0 (U-Boot) is never written; goi_config and every identity variable are never written by this script
#                   (the env pass of restore stage 2 puts back the backup's own bytes, checked to be the verified copy
#                   by the md5 the conversion recorded, or — without that record — to carry THIS stick's goi_config).
#                 · No write before every refusal check has passed; --dry-run runs every check and prints the plan.
#                 · Every write is read back; every step can be re-run after a power cut and finishes the same.
# SHELL: busybox ash 1.19+ (Nokia's image) and 1.36 (the community firmware, our image) under `set -eu`; applets: fw_printenv,
# fw_setenv (-s), mtd, dd, md5sum, cmp, hexdump, awk, tr, sed, cut, grep, wc, cat, rm, mkdir, sync, mkfifo, tee, mv, ls,
# readlink, sleep, umount, /bin/kill — the list both firmwares
# ship (DATA: the dump's rootfs = the vendor firmware's busybox/mtd/fw_printenv byte for byte; Nokia 3FE46398BGCB22; the last five in all nine
# Nokia builds read, the vendor firmware's and ours). No head -c, no od, no fuser, no readlink -f,
# no sha256sum (Nokia's busybox has none). Every function and loop body ends in a command that succeeds.
# EXIT  0 done (or nothing to do) · 1 a write or a read-back failed, or a step after the first write could not finish (the
#       message says the state and what to run) · 2 refused, nothing written · 3 usage · 129 / 130 / 143 stopped by a
#       signal (HUP / INT / TERM; the closing account says where)
# MACHINE RECORDS (--machine) — the contract a PC program is written against. Every human line stays exactly as it is; the
#   run ALSO prints, one per line, "@pp " followed by one JSON object (strings escape backslash, double quote and every control
#   character; no record holds an identity value: no serial, password, LOID, MAC or calibration), on stdout — and on stderr for
#   read, whose stdout is the partition's bytes. Without --machine none prints.
#   type     when                                   fields
#   facts    once, after the read-only checks      script, version, command, board (null: not a G-010S-A), boot_loader,
#            (absent when refused before them,      layout {kind nokia · ma · other, mtdparts}, phase, boot, scheme,
#            and for read)                          running_slot {id 0 · 1, name image0 · image1} or null, target, image
#                                                   {path, bytes, md5, kernel_span} or null, ours, release, record (a
#                                                   conversion's record is in the env), experimental (false),
#                                                   experimental_text (null), backup {required (how many verified copies
#                                                   convert needs), verified [partitions verified this start], complete
#                                                   (convert has its copies: all verified, or the record)}, boot_env
#                                                   {name: value}
#   backup   backup, after its lines               required, partitions [{name, dev, offset, bytes, md5, keep exact ·
#                                                   as_read}] in flash order (name: the file's, NAME.bin; keep: how
#                                                   verify-backup and convert compare the copy, as the lines say), upload
#                                                   (the folder verify-backup reads NAME.bin from), crc32 [] (the names
#                                                   whose CRC32 the PC adds to manifest.txt: none here)
#   read     read, after the bytes (on stderr)     name, dev, bytes, md5 (of the bytes sent, the md5 its last line says)
#   plan     once, before the first write, and     mode (convert · repair · restore-1 · restore-2), dry_run, steps
#            in a dry run                           [{id, text, done}] in order (the ids of the step records; done: the
#                                                   run will find the step done and skip it), flash [{region, dev, bytes,
#                                                   by, from}] in order, boot_settings [{key, now, to}] in order (one
#                                                   transaction per step), runtime [changes that last until the next
#                                                   restart], next_boot {id, name} or null, restart (user: the run ends
#                                                   with the restart left to the user · none: no restart is needed),
#                                                   restart_command (the command the lines name for it, or null),
#                                                   address, undo [commands]
#   step     at the start and the end of a stage   id (a plan step's id: M · U · W:<partition> · E · P:<partition> · ENV; and
#                                                   watchdog), state (start · done · failed); a stage found done already has
#                                                   no start
#   refused  when it refuses                        code (2 refused · 3 usage), reason (the sentence), command (the one
#                                                   command the sentence names, or null)
#   end      last                                   rc, outcome (done · dry · refused · stopped; verified for a
#                                                   verify-backup whose copies all matched; null for status, backup, read
#                                                   that end well: no account), heading, changed [lines], not_done [lines],
#                                                   now, next, back (the way back, or null), error, handed_to (null),
#                                                   verified [the partitions this run verified, in order]

set -eu
PATH=/usr/sbin:/usr/bin:/sbin:/bin:/usr/libexec/omci-ng:/opt/lantiq/bin:$PATH      # install.sh's: the stock firmware keeps onu in /opt/lantiq/bin
export PATH

ME=g010sa
VERSION=9
# the printed PC commands' login placeholder, worded as g010sa_pc.sh says it
LOGIN_NOTE="<login>: the login of the firmware the stick runs now (root on Peter-Pon; ONTUSER on Nokia's own firmware)"
DIR=/tmp/g010sa
BLK=65536
NAMES="uboot uboot_env image0 image1 configfs logfs ri sfp ribackup"
# the A's map from image0 (DATA): kernel name, size in hex as /proc/mtd prints it
NOKIA_SIZES="uboot:00040000 uboot_env:00080000 linux:00600000 image1:00600000 configfs:00100000 logfs:00210000 ri:00010000 sfp:00010000 ribackup:00010000"
NOKIA_TAIL=",1024k(configfs),2112k(logfs),64k(ri),64k(sfp),64k(ribackup)"
MAP_HEAD="mtdparts=sflash:256k(uboot)ro,512k(uboot_env),"
MA_MAP0="${MAP_HEAD}7424k(linux),8192k(image1)"
MA_MAP1="${MAP_HEAD}7424k(image0),8192k(linux)"
# HOW EACH PARTITION IS BACKED UP — a property of the partition, keyed by its name in the stock firmware's /proc/mtd
# (image0 = "linux" while it runs), never by a number. Every partition is read ONCE and its copy proved against the md5 of the
# bytes the read sent; then:
#   exact   the copy must still equal the flash when it is verified and when convert runs (and the record of the verified copies
#           is checked again on a resumed convert): the way back puts back exactly this. uboot (never written) · uboot_env (the boot
#           loader rewrites it at every START: a restart needs a new copy, the message says so) · image0 (the running firmware's
#           overlay, written when it saves a setting: a stale copy would lose that setting) · image1 · configfs (Nokia's settings —
#           the same reason) · ri · sfp · ribackup.
#   asread  rewritten by the running firmware at every LOGIN — logfs: login*.log, factory_reboot_monitor.log, syslogd's messages /
#           customer (DATA: a stock G-010S-A) — so no later read equals the copy: it is backed up as it was
#           at the moment of reading and never compared again; the way back writes the backup's copy over the newer logs.
# A partition missing from this table is refused at start (the tool's own check), never treated as either class by default.
PART_KEEP="uboot:exact uboot_env:exact image0:exact image1:exact configfs:exact logfs:asread ri:exact sfp:exact ribackup:exact"
HEAD_BLOCKS=20                 # 0x6C0000-0x800000: old image1's first 1.25 MiB = the new image0's tail
# WHERE OUR FIRMWARE LANDS: the new image1 (0x800000-0x1000000, 128 blocks) as the stock map's partitions see it —
# name : first block of the new slot it holds : blocks : leading 0xFF blocks (image1's first 20 = the new image0's tail). convert
# writes our image there FROM THE STOCK FIRMWARE, while it still has its partitions and its network, then one env write starts it.
W_PARTS="image1:0:76:20 configfs:76:16:0 logfs:92:33:0"   # ri, sfp, ribackup (blocks 125-127): not written, see below
# ri, sfp and ribackup (the last 3 blocks of the new slot, inside our firmware's settings area) are NOT written by convert
# while the stock firmware can still start — any power cut before E — it then finds its identity partitions as
# they are (what it does with a blank ri / sfp is not decoded: scfg.ko "init ri data, rewrite …"). Our firmware's first start
# formats its settings area from the 0xdeadc0de mark our sysupgrade image carries (DATA: the image ends with it on a block,
# before the fwtool trailer; INFERENCE: OpenWrt's fstools erases rootfs_data from that mark) — and its JFFS2 treats a block
# without nodes as dirty either way. They are in the PC backup like every partition, and the way back writes them.
OVERLAY_MIN=5                 # erase blocks of overlay our firmware needs after the image in its slot
# THE STOCK FIRMWARE'S OWN MOUNTS. DATA — every Nokia G-010S-A build read (3FE46398AFGA95 AFGB89 BFGA06 BFGB18 BFIB36
# BGCB22 BGCB22p03, 3FE47111AFGB89 BFHB32: lib/preinit/00_mount_configfs_logfs): Nokia's own firmware mounts configfs on /configs
# and logfs on /logs, JFFS2 read-write, at every start, finding them by their /proc/mtd names; the community firmware mounts
# neither. convert writes over both and restore stage 2 writes both back, and a partition is never written under a live JFFS2
# mount (the file system writes its own nodes over the new bytes). So those two commands release them themselves (step U), in the
# order the firmware's own shutdown does (etc/init.d/umount, BFGB18 and later: killall syslogd; fuser -m -k /logs; umount /logs;
# fuser -m -k /configs; umount /configs) — but they stop ONE writer, not every holder: the firmware's system logger (the processes
# its own syslog stop kills — etc/init.d/syslog: klogd syslogd rsyslogd), which keeps /logs/messages and /logs/customer open
# (stopping it is enough to unmount both). Anything else that
# holds a file, a working folder or a program there is NAMED and refused before any write: what stopping it does is not known
# (the firmware's watchdog feeder /usr/exe/daemon is such a process — killing it resets the stick). U runs in the same command as
# the writes and after the record M: a login between U and the writes would write its log (dropbear: /logs/login*.log) into the
# root file system's own /logs folder — image0's overlay — and only a convert WITHOUT its record compares image0. Until the next
# start the firmware then runs without its logger and those two partitions (its network, its login and its ONU stay up: DATA,
# /etc/passwd and /etc/fw_env.config are root file system files on every build; INFERENCE, nothing it runs re-reads them); its
# next start mounts them again. Never a lazy unmount (umount -l): it hides a file system that can still write.
STOCK_MOUNTS="logfs:/logs configfs:/configs"     # partition:mount point, in the order the firmware's own shutdown unmounts them
LOGGERS="syslogd rsyslogd klogd"
CIG_VER="U-Boot 2015.04-lantiq-gpon-1.3"
# the one build the firmware's board table knows (omng_board_gen.h): another 1.3.x is still
# a G-010S-A (detected above), but the image would bring it up on the default board row — refused until its row exists
CIG_KNOWN="U-Boot 2015.04-lantiq-gpon-1.3.6.1 ("
# the md5 of the goi_config this boot loader build carries in its BUILT-IN env (a generic value, the same on every stick of
# this build): a stick showing it had its settings reset at some point, and its laser runs on
# generic values, not its own calibration. A warning, not a refusal: the conversion neither needs nor changes it.
GOI_DEFAULT_MD5=3fda9b1a1cf908901c26426f23567099
GOI_DEFAULT_NOTE="WARNING: this stick's laser calibration (goi_config) is the boot loader's built-in default, not a calibration of this unit (its settings were reset at some time): the laser runs on generic values on any firmware. The conversion keeps it as it is."
# how to start image0 under Nokia's slot choice: commit + next_active 0, and the boot counter back to 0 — the counter counts EVERY
# start (a reboot too: a G-010S-A on a community firmware read boot_fail 4 -> 5 across one reboot) and at 8 switches back to
# the other slot, so without the reset a stick arriving with the counter near 8 returns to image1 a start or two later
IMAGE0_FIRST="fw_setenv commit 0 ; fw_setenv next_active 0 ; fw_setenv boot_fail 0 ; reboot"
# the MA5671A select_image (DATA: an MA5671A's env) with the boot counter's reset before its exit
SELECT_CONVERTED='setenv activate_image -1;if itest *${magic_addr} == ${magic_val} ; then if itest *${act_img_addr} == 0 ; then setenv activate_image 0;fi;if itest *${act_img_addr} == 1 ; then setenv activate_image 1;fi;mw ${magic_addr} 0x0;mw ${act_img_addr} 0x0;fi;if test $activate_image = -1 ; then setenv c_img $committed_image;else setenv c_img $activate_image;setenv activate_image -1;fi;if test $c_img = 0 && test $image0_is_valid = 0 ; then setenv c_img 1;fi;if test $c_img = 1 && test $image1_is_valid = 0 ; then setenv c_img 0;fi;if test $image0_is_valid = 0 && test $image1_is_valid = 0 ; then setenv c_img _err;fi;setenv boot_fail 0;exit 0'

say()  { echo "[$ME] $*"; }
err()  { echo "[$ME] $*" >&2; }
# die RC SENTENCE [COMMAND]: COMMAND = the one command the sentence names (the machine record's; the sentence is unchanged)
die()  { echo "[$ME] ERROR: $2" >&2; pp_refused "$1" "$2" "${3:-}"; exit "$1"; }
md5of() { md5sum | cut -d' ' -f1; }

# ---------------------------------------------------------------- --machine: the records (the table in the header)
# One line each on stdout, "@pp " and a JSON object, printed beside the human lines from the same variables. They go to fd 3, a
# copy of stdout taken here, so that a record made inside a $( ) reaches the reader too; the jobs started in the background
# close it (3>&-). Without --machine PP stays 0: nothing below prints and fd 3 is never opened.
PP=0
for _a in "$@"; do if [ "$_a" = --machine ]; then PP=1; fi; done
PP_SED=""; PP_STEP=""; PP_FACTS=0; PP_VOK=""; PP_SEC=""; PP_HEAD=""; PP_NOW=""; PP_NEXT=""; PP_BACK=""; PP_MSG=""; PP_HANDED=""; PP_EXEC=0
if [ "$PP" = 1 ]; then
	exec 3>&1
	# the sed script that writes each control character as JSON does (tab \t, CR \r, the others \u00XX; a newline joins lines)
	_i=1
	while [ "$_i" -lt 32 ]; do
		case "$_i" in
			9) PP_SED="$PP_SED;s/$(printf '\011')/\\\\t/g" ;;
			10) ;;
			13) PP_SED="$PP_SED;s/$(printf '\015')/\\\\r/g" ;;
			*) PP_SED="$PP_SED;s/$(printf "\\$(printf '%03o' "$_i")")/\\\\u00$(printf '%02x' "$_i")/g" ;;
		esac
		_i=$(( _i + 1 ))
	done
	PP_SED=${PP_SED#;}
fi
# pp_s VALUE: a JSON string · pp_sn VALUE: the same, null when empty · pp_n VALUE: a JSON number, null when not one · pp_b 0|1
pp_s() {
	printf '"'
	printf '%s\n' "$1" | sed -e 's/\\/\\\\/g' -e 's/"/\\"/g' -e "$PP_SED" | {
		_pf=1; while IFS= read -r _pl; do if [ "$_pf" = 0 ]; then printf '\\n'; fi; _pf=0; printf '%s' "$_pl"; done; }
	printf '"'
}
pp_sn() { if [ -z "$1" ]; then printf 'null'; else pp_s "$1"; fi; }
pp_n() { case "$1" in ""|*[!0-9]*|0?*) printf 'null' ;; *) printf '%s' "$1" ;; esac; }
pp_b() { if [ "$1" = 1 ]; then printf 'true'; else printf 'false'; fi; }
# pp_lines TEXT: its lines, leading blanks dropped, empty ones left out, as a JSON list of strings
pp_lines() {
	printf '%s\n' "$1" | {
		_pc=""; printf '['
		while IFS= read -r _pl; do
			while :; do case "$_pl" in " "*) _pl=${_pl# } ;; *) break ;; esac; done
			if [ -z "$_pl" ]; then continue; fi
			printf '%s%s' "$_pc" "$(pp_s "$_pl")"; _pc=,
		done
		printf ']'; }
}
# imgw NAME: a partition name as a sentence says it ("image1" -> "image 1") · partw NAME: the same at a line's start ("Image 1",
# "Partition configfs")
imgw() { case "$1" in image[0-9]) printf 'image %s' "${1#image}" ;; *) printf '%s' "$1" ;; esac; }
partw() { case "$1" in image[0-9]) printf 'Image %s' "${1#image}" ;; *) printf 'Partition %s' "$1" ;; esac; }
# pp_sentence TEXT: TEXT as a record's sentence — its first letter a capital, a full stop at its end ("" stays "")
pp_sentence() {
	if [ -z "$1" ]; then return 0; fi
	_ps1=$(printf '%s' "$1" | cut -c1 | tr 'a-z' 'A-Z'); _psr=${1#?}
	case "$1" in *[.!?:]) printf '%s%s' "$_ps1" "$_psr" ;; *) printf '%s%s.' "$_ps1" "$_psr" ;; esac
}
pp_rec() { if [ "$PP" = 1 ]; then printf '@pp {"type":"%s"%s}\n' "$1" "${2:+,$2}" >&3; fi; return 0; }
pp_step() { # ID start|done|failed
	[ "$PP" = 1 ] || return 0
	if [ "$2" = start ]; then PP_STEP=$1; elif [ "$PP_STEP" = "$1" ]; then PP_STEP=""; fi
	pp_rec step "\"id\":$(pp_s "$1"),\"state\":\"$2\""
}
pp_refused() { # RC SENTENCE COMMAND (from die)
	[ "$PP" = 1 ] || return 0
	PP_MSG=$2
	case "$1" in 2|3) pp_rec refused "\"code\":$1,\"reason\":$(pp_s "$2"),\"command\":$(pp_sn "$3")" ;; esac
	return 0
}
# pp_acc LINE: a line of the closing account as acc_line prints it — the heading, Now and Next are kept for the end record
pp_acc() {
	[ "$PP" = 1 ] || return 0
	case "$PP_SEC:$1" in
		*:"---- what this run did ----") PP_SEC=head ;;
		head:*) PP_HEAD=$1; PP_SEC=body ;;
		*:"Now: "*) PP_NOW=${1#Now: }; PP_SEC=now ;;
		*:"Next: "*) PP_NEXT=${1#Next: }; PP_SEC=next ;;
		*:"Changed:"*|*:"Not done:"*) PP_SEC=body ;;
		now:"  "*) PP_NOW="$PP_NOW ${1#  }" ;;
		next:"  "*) PP_NEXT="$PP_NEXT ${1#  }" ;;
	esac
	return 0
}
# pp_end RC: the last record, from the closing account's own variables (acc_print's _ch and _todo, ACC_KIND); a step still
# open when the run ends with an error is closed as failed first
pp_end() {
	[ "$PP" = 1 ] || return 0
	if [ -n "$PP_STEP" ] && [ "$1" != 0 ]; then pp_step "$PP_STEP" failed; fi
	_pt=""; if [ "${ACC_KIND:-}" = stopped ]; then _pt=${_todo:-}; fi
	_prc=$(pp_n "$1"); if [ "$PP_EXEC" = 1 ]; then _prc=null; fi
	# a verify-backup that ends well prints no account: its outcome is said here (every copy it was given matched)
	_po=${ACC_KIND:-}; if [ -z "$_po" ] && [ "${CMD:-}" = verify-backup ] && [ "$1" = 0 ]; then if [ "${DRY:-0}" = 1 ]; then _po=dry; else _po=verified; fi; fi
	_pv=""; for _n in $PP_VOK; do _pv="$_pv${_pv:+,}$(pp_s "$_n")"; done
	PP_HEAD=$(pp_sentence "$PP_HEAD"); PP_NOW=$(pp_sentence "$PP_NOW"); PP_NEXT=$(pp_sentence "$PP_NEXT")
	pp_rec end "\"rc\":$_prc,\"outcome\":$(pp_sn "$_po"),\"heading\":$(pp_sn "$PP_HEAD"),\"changed\":$(pp_lines "${_ch:-}"),\"not_done\":$(pp_lines "$_pt"),\"now\":$(pp_sn "$PP_NOW"),\"next\":$(pp_sn "$PP_NEXT"),\"back\":$(pp_sn "$PP_BACK"),\"error\":$(pp_sn "$PP_MSG"),\"handed_to\":$(pp_sn "$PP_HANDED"),\"verified\":[$_pv]"
	PP=0
	return 0
}


# ---------------------------------------------------------------------------------------------------------------- the closing account
# Every run ends with ONE block, after every other message, saying what THIS run did: the outcome; each change, in the order
# done, as it was -> as it is (read back); the planned steps not reached; the state the stick is left in (the slot the boot
# loader starts, read from the boot settings as they are NOW); what comes next and the one way back. A change is recorded when
# its step completed and was checked (this shell's variables: never inside a pipeline or a $( )); a boot settings write is
# judged by reading its variables back at the end against the values they had before it (FILE.old beside the script handed to
# fw_setenv -s, in this tool's work folder), so a write that stopped half-way is described as it really is. The EXIT trap prints
# it (a refusal, a failure, set -e, a signal); stdout after rc 0, else stderr beside the error. The commands that never write
# and that the PC helper runs print it only when they fail: `read` (its stdout is the partition's bytes, its last stderr line
# the md5 the PC checks), `verify-backup` and `status` (their own lines already say what they found).
ACC_CHANGED=""        # one line per change, in order
ACC_PLAN=""           # KEY|text per planned step, in order — the "Not done" list is the ones not marked done
ACC_OK=" "            # the planned steps done
ACC_STEP=""           # the step running now (named in a STOPPED heading)
ACC_SIG=""            # the signal that ended the run
ACC_SHOWN=0
ACC_BF_OLD=""         # boot_fail before a resumed convert's single reset
ACC_REL=0             # 1 once step U began (the logger and the mounts are then judged as they are at the end)
ACC_DRY=0             # 1 when the run ended at its dry-run line
ACC_VBAD=""           # verify-backup: the copies that did not match
ACC_PART=""           # the partition being written while the run stopped (its account line), empty once read back
ACC_END=""            # how the run ended when it ended well: converted · stage1 · stage2
acc_changed() { ACC_CHANGED="${ACC_CHANGED}  $1
"; }
acc_plan() { ACC_PLAN="${ACC_PLAN}$1|$2
"; }
acc_done() { ACC_OK="$ACC_OK$1 "; case "
$ACC_PLAN" in *"
$1|"*) pp_step "$1" done ;; esac; }
acc_line() { if [ "$ACC_FD" = 2 ]; then echo "[$ME] $*" >&2; else echo "[$ME] $*"; fi; pp_acc "$*"; }
# acc_env FILE [NAME…]: the values FILE's variables (or the NAMEs) hold before they are written (FILE.old, name=value per line)
acc_env() {
	_af=$1; shift
	: > "$_af.old"
	if [ $# -gt 0 ]; then for _ak in "$@"; do echo "$_ak=$(getenv "$_ak")" >> "$_af.old"; done
	else while read -r _ak _av; do if [ -n "$_ak" ]; then echo "$_ak=$(getenv "$_ak")" >> "$_af.old"; fi; done < "$_af"; fi
	ACC_CHANGED="${ACC_CHANGED}@ENV $_af
"
	return 0
}
# acc_val NAME VALUE: a value as the account shows it — the long boot scripts by what they are, other long values cut
acc_val() {
	case "$1:$2" in
		*:) echo "<unset>" ;;
		select_image:"$SELECT_CONVERTED") echo "the two-slot choice, counter reset" ;;
		select_image:*'setenv c_img $committed_image;'*'$next_active'*) echo "the community firmware's choice" ;;
		select_image:*'$next_active'*) echo "Nokia's choice" ;;
		select_image:*'setenv c_img $committed_image'*) echo "the two-slot choice, no counter reset" ;;
		addmtdparts*:*"(configfs)"*) echo "Nokia's map" ;;
		addmtdparts*:*"7424k"*"8192k"*) echo "the two-slot map" ;;
		g010sa_backup:*) echo "the md5 of the nine verified copies" ;;
		*) if [ "${#2}" -gt 44 ]; then echo "$(printf '%s' "$2" | cut -c1-40)..."; else echo "$2"; fi ;;
	esac
}
# acc_slot: the slot the boot loader starts at the next power-up, from the boot settings as they read NOW ("?" = cannot tell)
acc_slot() {
	case "$(squash "$(getenv bootcmd)")" in
		'run boot_image0') echo 0; return 0 ;;
		'run boot_image1') echo 1; return 0 ;;
		'run flash_flash') ;;
		*) echo "?"; return 0 ;;
	esac
	case "$(getenv select_image)" in
		*'setenv c_img $committed_image;'*'$next_active'*)      # (the valid flags are not read)
			_as=$(getenv next_active)
			if [ "$_as" = -1 ]; then _as=$(getenv committed_image); fi
			case "$_as" in 0|1) echo "$_as" ;; *) echo "?" ;; esac ;;
		*'setenv c_img $committed_image'*)
			_as=$(getenv committed_image)
			case "$_as" in 0|1) ;; *) echo "?"; return 0 ;; esac
			if [ "$_as" = 0 ] && [ "$(getenv image0_is_valid)" = 0 ]; then _as=1
			elif [ "$_as" = 1 ] && [ "$(getenv image1_is_valid)" = 0 ]; then _as=0; fi
			echo "$_as" ;;
		*'setenv c_img $commit;'*)
			_as=$(getenv next_active)
			case "$_as" in 0|1) echo "$_as" ;; *) _as=$(getenv commit); case "$_as" in 0|1) echo "$_as" ;; *) echo "?" ;; esac ;; esac ;;
		*) echo "?" ;;
	esac
	return 0
}
acc_print() { # RC
	[ "$ACC_SHOWN" = 0 ] || return 0
	ACC_SHOWN=1
	case "$CMD:$1" in read:0|verify-backup:0|status:0) pp_end "$1"; return 0 ;; esac
	ACC_FD=1; if [ "$1" != 0 ] || [ "$CMD" = read ]; then ACC_FD=2; fi
	# the changes in the order made; a marker stands where a step whose outcome is judged NOW began
	_ch=""
	while IFS= read -r _l; do
		case "$_l" in
			"") ;;
			"@REL")         # step U as it stands now: the logger's processes gone, each mount point no longer mounted
				_gone=""; for _p in $REL_STOP; do if [ ! -d "/proc/$_p" ]; then _gone="$_gone $_p"; fi; done
				if [ -n "$_gone" ]; then _ch="$_ch  the stock firmware's system logger ($REL_HOLD) stopped, until the next start
"; fi
				for _m in $REL_MPS; do
					if ! grep -q "^[^ ]* $_m " /proc/mounts 2>/dev/null; then _ch="$_ch  $_m unmounted, until the next start mounts it again
"; fi
				done ;;
			"@ENV "*)       # a boot settings write: each variable as it was -> as it reads now
				_f=${_l#@ENV }
				if [ -f "$_f.old" ]; then
					while IFS= read -r _e; do
						_k=${_e%%=*}; _o=${_e#*=}; _g=$(getenv "$_k" </dev/null)
						if [ "$_g" != "$_o" ]; then _ch="$_ch  boot setting $_k: $(acc_val "$_k" "$_o") -> $(acc_val "$_k" "$_g") (read back)
"; fi
					done < "$_f.old"
				fi ;;
			"@BF")
				_g=$(getenv boot_fail </dev/null)
				if [ "$_g" != "$ACC_BF_OLD" ]; then _ch="$_ch  boot setting boot_fail: $ACC_BF_OLD -> $_g (read back)
"; fi ;;
			*) _ch="$_ch$_l
" ;;
		esac
	done <<EOF
$ACC_CHANGED
EOF
	if [ -n "$ACC_PART" ]; then _ch="$_ch  $ACC_PART
"; fi
	if [ -n "$ACC_SIG" ]; then ACC_KIND=stopped
	elif [ "$1" = 0 ] && [ "$ACC_DRY" = 1 ]; then ACC_KIND=dry
	elif [ "$1" = 0 ]; then ACC_KIND=done
	elif [ "$CMD" = verify-backup ] && [ "$1" = 1 ] && [ -n "$ACC_VBAD" ]; then ACC_KIND=done
	elif [ -z "$_ch" ] && [ "$1" != 1 ]; then ACC_KIND=refused
	else ACC_KIND=stopped; fi
	acc_line "---- what this run did ----"
	case "$ACC_KIND" in
		done) if [ -n "$ACC_VBAD" ]; then acc_line "done, but these copies did not match:$ACC_VBAD"; else acc_line "done"; fi ;;
		dry) acc_line "dry run: nothing was changed" ;;
		refused) acc_line "nothing was changed: the conversion was refused" ;;
		*) if [ -n "$ACC_SIG" ]; then acc_line "Stopped part-way: $ACC_SIG${ACC_STEP:+ while $ACC_STEP}"
			else acc_line "Stopped part-way${ACC_STEP:+ while $ACC_STEP}"; fi ;;
	esac
	if [ -z "$_ch" ]; then
		case "$CMD" in status|backup) acc_line "Changed: nothing (this command only reads)" ;; *) acc_line "Changed: nothing" ;; esac
	else acc_line "Changed:"; printf '%s' "$_ch" | while IFS= read -r _l; do acc_line "$_l"; done; fi
	if [ "$ACC_KIND" = stopped ]; then
		_todo=$(printf '%s' "$ACC_PLAN" | while IFS='|' read -r _k _t; do case "$ACC_OK" in *" $_k "*) ;; *) echo "  $_t" ;; esac; done)
		if [ -n "$_todo" ]; then acc_line "Not done:"; printf '%s\n' "$_todo" | while IFS= read -r _l; do acc_line "$_l"; done; fi
	fi
	acc_state "$1"
	pp_end "$1"
	return 0
}
# acc_now: the "Now:" lines for a command that may have written the flash — the slot the next start runs, read back NOW
acc_now() {
	_s=$(acc_slot)
	case "$_s:$(getenv select_image)" in
		"1:$SELECT_CONVERTED") acc_line "Now: image 1, Peter-Pon, starts at the next power-up (read back from the boot settings)." ;;
		0:*) acc_line "Now: image 0, the stock firmware, starts at the next power-up (read back from the boot settings)." ;;
		1:*) acc_line "Now: image 1 starts at the next power-up (read back from the boot settings)." ;;
		*) acc_line "Now: the boot settings, read back, do not say which image starts at the next power-up." ;;
	esac
	return 0
}
acc_state() { # RC
	_c=$CMD; if [ "$ACC_KIND" = refused ]; then _c=refused; fi
	case "$_c" in
	refused|status|backup|read)
		acc_line "Now: as before this run: nothing on the flash or in the boot settings was written."
		case "$_c" in
			status) acc_line "Next: nothing restarts. The status names the next step." ;;
			backup) acc_line "Next: nothing restarts. Copy each partition to the PC with the commands the backup printed." ;;
			*) acc_line "Next: nothing restarts. What to do is said with the refusal." ;;
		esac ;;
	verify-backup)
		acc_line "Now: the flash and the boot settings are untouched; a verified copy counts for this start only (RAM)."
		acc_line "Next: nothing restarts. The check says what is still to verify, or that convert can run." ;;
	convert|restore)
		acc_now
		if [ "$ACC_REL" = 1 ]; then acc_line "  Until the next start the stock firmware runs on with its logger stopped and its mounts released."; fi
		if [ "$ACC_KIND" = dry ]; then acc_line "Next: nothing restarts. To run it, the same command without --dry-run."
		elif [ "$ACC_KIND" = stopped ]; then
			acc_line "Next: nothing restarts by itself. Safest next step: run the same command again (it goes on from"
			acc_line "  what is done); if it stops at the same step again, send this output."
		elif [ "$CMD:${ACC_END:-}" = convert:converted ]; then
			acc_line "Next: it does not restart by itself: reboot, and Peter-Pon starts. The way back, later, with"
			acc_line "  the nine files: sh $0 restore (two stages)"; PP_BACK="sh $0 restore"
		elif [ "$CMD:${ACC_END:-}" = restore:stage1 ]; then
			acc_line "Next: it does not restart by itself: reboot; then upload the other seven files and run"
			acc_line "  sh $0 restore again (stage 2)."
		elif [ "$CMD:${ACC_END:-}" = restore:stage2 ]; then
			acc_line "Next: reboot when ready: the module starts its original firmware. There is nothing to go back from."
		else acc_line "Next: nothing restarts by itself. What comes next is said in this run's messages."; fi ;;
	esac
	return 0
}
acc_exit() { _acc_rc=$?; set +e; acc_print "$_acc_rc"; exit "$_acc_rc"; }
trap acc_exit EXIT
trap 'ACC_SIG=interrupted; exit 130' INT
trap 'ACC_SIG="the terminal closed"; exit 129' HUP
trap 'ACC_SIG="stopped by a TERM signal"; exit 143' TERM

usage() { # --help: stdout, rc 0; a usage error: stderr, rc 3
	if [ "${1:-3}" = 0 ]; then ACC_SHOWN=1; fi      # the help is not a run: no account after it
	if [ "${1:-3}" = 0 ]; then usage_text; exit 0; fi
	usage_text >&2
	pp_refused "${1:-3}" "no command given" "sh $0 --help"
	exit "${1:-3}"
}
usage_text() {
	cat <<EOF
$ME v$VERSION — convert a Nokia G-010S-A to the two-slot layout our firmware uses, and back. Run ON the stick, as root:
  sh $0 status                what this stick is and the next step (reads only)
  sh $0 backup                the commands that copy every partition to a PC (reads only)
  sh $0 read NAME             one partition's bytes to stdout, for the PC
  sh $0 verify-backup [NAME]  compare the copies uploaded back to $DIR/NAME.bin with the flash
  sh $0 convert /tmp/FIRMWARE  the conversion, our firmware written into the new image1 (after every partition is verified)
  sh $0 restore               the way back (two stages)
  --dry-run                   with any command: every check, the plan, no write
EOF
}

# ---------------------------------------------------------------------------------------------------------------- arguments
CMD=""; DRY=0; ARGS=""
while [ $# -gt 0 ]; do
	case "$1" in
		--dry-run|-n) DRY=1 ;;
		--machine) ;;                               # the records (taken before this loop: PP)
		-h|--help|help) usage 0 ;;
		-*) die 3 "unknown option $1 (try: sh $0 --help)" "sh $0 --help" ;;
		*) if [ -z "$CMD" ]; then CMD=$1; else ARGS="$ARGS $1"; fi ;;
	esac
	shift
done
case "$CMD" in status|backup|read|verify-backup|convert|restore) ;; "") usage 3 ;; *) die 3 "unknown command '$CMD' (try: sh $0 --help)" "sh $0 --help" ;; esac
if [ "$CMD" = read ] && [ "$PP" = 1 ]; then exec 3>&2; fi      # read's stdout is the partition's bytes: its records go to stderr

# ---------------------------------------------------------------------------------------------------------------- tools
for t in fw_printenv fw_setenv mtd dd md5sum cmp hexdump awk tr sed cut grep wc cat rm mkdir sync mkfifo tee mv ls readlink sleep umount /bin/kill; do
	command -v "$t" >/dev/null 2>&1 || die 2 "the tool '$t' is not on this firmware — nothing was written. Send the maintainer: busybox --list"
done
if command -v id >/dev/null 2>&1; then [ "$(id -u)" = 0 ] || die 2 "run it as root — nothing was written"; fi
for n in $NAMES; do
	case " $PART_KEEP " in *" $n:exact "*|*" $n:asread "*) ;; *) die 2 "this tool has no backup rule for the partition $n — nothing was written" ;; esac
done
FW_PRINTENV=$(command -v fw_printenv); FW_SETENV=$(command -v fw_setenv)
getenv() { "$FW_PRINTENV" "$1" 2>/dev/null | sed -n "s/^$1=//p"; }
mtd_line() { sed -n "s/^\(mtd[0-9]*\): \([0-9a-fA-F]*\) [0-9a-fA-F]* \"$1\"\$/\1 \2/p" /proc/mtd; }
mtd_dev() { _l=$(mtd_line "$1"); if [ -n "$_l" ]; then echo "/dev/${_l%% *}"; fi; return 0; }
mtd_size() { _l=$(mtd_line "$1"); if [ -n "$_l" ]; then printf '%d' "0x${_l#* }"; fi; return 0; }
# script mode: the batch writer both firmwares' fw_setenv carry (one env write for many variables). Probed by the usage text
# in the binary, never by running it: a fw_setenv without -s would store a variable named "-s".
fw_has_script() { grep -q -e '--script' "$FW_SETENV" 2>/dev/null || grep -q -e 'fw_setenv -s' "$FW_SETENV" 2>/dev/null; }
ff_md5() { dd if=/dev/zero bs=$BLK count="$1" 2>/dev/null | tr '\000' '\377' | md5of; }
part_md5() { dd if="$1" bs=$BLK 2>/dev/null | md5of; }
range_md5() { dd if="$1" bs=$BLK skip="$2" count="$3" 2>/dev/null | md5of; }

# crc32 of 65531 bytes at byte offset $2 of $1 (an env copy's data) — busybox awk's xor/and/rshift. Printed as two 16-bit
# halves: busybox awk's printf %x clamps a value above 0x7fffffff to 7fffffff
crc_at() {
	hexdump -v -s "$2" -n 65531 -e '/1 "%u\n"' "$1" | awk '
	BEGIN { for (i = 0; i < 256; i++) { c = i; for (k = 0; k < 8; k++) { if (and(c, 1)) c = xor(rshift(c, 1), 3988292384); else c = rshift(c, 1) } T[i] = c }; crc = 4294967295 }
	{ crc = xor(rshift(crc, 8), T[and(xor(crc, $1), 255)]) }
	END { crc = xor(crc, 4294967295); hi = int(crc / 65536); printf "%04x%04x\n", hi, crc - hi * 65536 }'
}
hex_at() { hexdump -v -s "$2" -n "$3" -e '1/1 "%02x"' "$1"; }
# env_state FILE BASE -> "v0 f0 v1 f1": each copy valid (1/0) and its flag byte (decimal); FILE = /dev/mtdN or a backup file
env_state() {
	_o=""
	for _c in 0 262144; do
		_b=$(( $2 + _c ))
		_stored=$(hex_at "$1" "$_b" 4)
		_calc=$(crc_at "$1" $(( _b + 5 )))
		_f=$(hexdump -v -s $(( _b + 4 )) -n 1 -e '1/1 "%u"' "$1")
		if [ "$_stored" = "$_calc" ]; then _o="$_o 1 $_f"; else _o="$_o 0 $_f"; fi
	done
	echo $_o
}
# env_active "v0 f0 v1 f1" -> 0 / 1 = the copy U-Boot boots (one valid copy, or two with flags (1,0)/(0,1)); "?" otherwise
env_active() {
	set -- $1
	if [ "$1" = 1 ] && [ "$3" = 0 ]; then echo 0; return 0; fi
	if [ "$1" = 0 ] && [ "$3" = 1 ]; then echo 1; return 0; fi
	if [ "$1" = 1 ] && [ "$3" = 1 ]; then
		if [ "$2" = 1 ] && [ "$4" = 0 ]; then echo 0; return 0; fi
		if [ "$2" = 0 ] && [ "$4" = 1 ]; then echo 1; return 0; fi
	fi
	echo "?"
}
# file_var FILE COPY NAME — one variable of a backup file's env copy (COPY 0 / 1)
file_var() {
	dd if="$1" bs=1 skip=$(( $2 * 262144 + 5 )) count=65531 2>/dev/null | tr '\000' '\n' | sed -n "s/^$3=//p" | sed -n 1p
}
val_md5() { printf '%s' "$1" | md5of; }
goi_default() { [ "$(val_md5 "$(getenv goi_config)")" = "$GOI_DEFAULT_MD5" ]; }
# rd4 FILE OFF: a big-endian 32-bit word, decimal (nothing when the file is shorter)
rd4() { _x=$(hexdump -v -s "$2" -n 4 -e '1/1 "%02x"' "$1"); if [ "${#_x}" = 8 ]; then printf '%d' "0x$_x"; fi; return 0; }
# ub_hex VALUE: the number U-Boot reads from a `sf read` size (an optional lowercase 0x, hex digits) — install.sh's rule
ub_hex() {
	_h=$1
	case "$_h" in 0x[0-9a-fA-F]*) _h=${_h#0x} ;; esac
	case "$_h" in ""|*[!0-9a-fA-F]*) return 0 ;; esac
	while [ "${#_h}" -gt 1 ] && [ "${_h#0}" != "$_h" ]; do _h=${_h#0}; done
	if [ "${#_h}" -le 8 ]; then printf '%d' "0x$_h"; fi
	return 0
}
ff_blocks() { dd if=/dev/zero bs="$1" count="$2" 2>/dev/null | tr '\000' '\377'; }
# slot_range START COUNT: COUNT 64 KiB blocks of the new image1 from block START — our image, then 0xFF
slot_range() {
	_s=$1; _c=$2; _bytes=0
	if [ "$_s" -lt "$IMG_BLOCKS" ]; then
		_h=$(( IMG_BLOCKS - _s )); if [ "$_h" -gt "$_c" ]; then _h=$_c; fi
		_e=$(( (_s + _h) * BLK )); if [ "$_e" -gt "$IMG_SIZE" ]; then _e=$IMG_SIZE; fi
		_bytes=$(( _e - _s * BLK ))
		dd if="$IMAGE" bs=$BLK skip="$_s" count="$_h" 2>/dev/null
	fi
	_pad=$(( _c * BLK - _bytes )); _pr=$(( _pad % BLK )); _pb=$(( _pad / BLK ))
	if [ "$_pr" -gt 0 ]; then ff_blocks "$_pr" 1; fi
	if [ "$_pb" -gt 0 ]; then ff_blocks $BLK "$_pb"; fi
	return 0
}
# w_target NAME: the bytes the stock partition NAME holds once our firmware is in the new image1 (the whole partition)
w_target() {
	for _p in $W_PARTS; do
		_n=${_p%%:*}; _r=${_p#*:}; _st=${_r%%:*}; _r=${_r#*:}; _ct=${_r%%:*}; _ff=${_r#*:}
		if [ "$_n" != "$1" ]; then continue; fi
		if [ "$_ff" -gt 0 ]; then ff_blocks $BLK "$_ff"; fi
		slot_range "$_st" "$_ct"
	done
	return 0
}
# a weak flash cell reads two values: these name the bytes, they never retry them away
# unsteady DEV: the byte offsets (up to 8) where two reads of DEV differ, with both values (octal, as cmp -l prints them)
unsteady() {
	mkdir -p "$DIR"
	dd if="$1" bs=$BLK 2>/dev/null > "$DIR/.read1"
	dd if="$1" bs=$BLK 2>/dev/null | cmp -l "$DIR/.read1" - 2>/dev/null | sed -n 1,8p | while read -r _a _b _c; do printf '0x%x (%s/%s) ' $(( _a - 1 )) "$_b" "$_c"; done
	rm -f "$DIR/.read1"
	return 0
}
# differ_at DEV FILE: the first byte offsets (up to 8) where DEV and FILE differ
differ_at() {
	dd if="$1" bs=$BLK 2>/dev/null | cmp -l "$2" - 2>/dev/null | sed -n 1,8p | while read -r _a _b _c; do printf '0x%x ' $(( _a - 1 )); done
	return 0
}
# wd_off: the GPON driver's no-fibre restart off for this start, before long writes (install.sh does the same; DATA: Nokia's
# 3FE46398BGCB22 `onu` has gtc_watchdog_set; a stick without fibre restarted every 1-2 minutes in Linux)
wd_off() {
	if command -v onu >/dev/null 2>&1; then
		pp_step watchdog start
		if onu gtc_watchdog_set 0 >/dev/null 2>&1; then say "the GPON driver's no-fibre restart is off until the next restart"
			acc_changed "the GPON driver's no-fibre restart: switched off until the next restart (nothing stored)"
		else say "could not switch off the GPON driver's no-fibre restart: without fibre the stick may restart during the writes (then run the same command again)"; fi
		pp_step watchdog done
	fi
	return 0
}
# flash_note NAME DEV: one sentence on whether DEV reads the same twice (said after a read-back or a verify mismatch)
flash_note() {
	_u=$(unsteady "$2")
	if [ -n "$_u" ]; then echo "the flash of $1 reads differently from one read to the next at offset(s) $_u— a weak memory cell; that is the flash, not the copy: send this output"; else echo "two reads of $1 agree"; fi
	return 0
}

# ---------------------------------------------------------------------------------------------------------------- what this stick is
VER=$(getenv ver)
IS_CIG=0; case "$VER" in *"$CIG_VER"*) IS_CIG=1 ;; esac
MP=""; for w in $(cat /proc/cmdline); do case "$w" in mtdparts=*) MP=$w ;; esac; done
MAP=other; RUN=""
case "$MP" in
	"${MAP_HEAD}6144k(linux),6144k(image1)$NOKIA_TAIL") MAP=nokia; RUN=0 ;;
	"${MAP_HEAD}6144k(image0),6144k(linux)$NOKIA_TAIL") MAP=nokia; RUN=1 ;;
	"$MA_MAP0") MAP=ma; RUN=0 ;;
	"$MA_MAP1") MAP=ma; RUN=1 ;;
esac
# HOW THE BOOT LOADER PICKS THE SLOT — what bootcmd runs, never the text of a script it may not run. The A ships with
# bootcmd = run flash_flash (flash_flash = run select_image boot_image; boot_image = run boot_image${c_img}): select_image decides.
# A bootcmd of `run boot_image0` starts image0 at every start and select_image is never run (DATA: a G-010S-A on the
# community firmware, whose unused select_image is that firmware's own committed_image form): its text then decides
# nothing, and neither do commit / next_active (CIG's boot counter only writes them).
squash() { echo "$1" | sed 's/  */ /g; s/^ //; s/ $//; s/;$//'; }
BOOTCMD=$(getenv bootcmd)
case "$(squash "$BOOTCMD")" in
	'run flash_flash') BOOT=select ;;
	'run boot_image0') BOOT=image0 ;;
	'run boot_image1') BOOT=image1 ;;
	*) BOOT=other ;;
esac
# the chain `run flash_flash` reaches (the conversion points bootcmd there: its select_image must run at every start)
CHAIN_WHY=""
[ "$(squash "$(getenv flash_flash)")" = "run select_image boot_image" ] || CHAIN_WHY="$CHAIN_WHY flash_flash='$(getenv flash_flash)'"
case "$(squash "$(getenv boot_image)")" in 'run boot_image${c_img}') ;; *) CHAIN_WHY="$CHAIN_WHY boot_image='$(getenv boot_image)'" ;; esac
for _v in boot_image0 boot_image1; do [ -n "$(getenv $_v)" ] || CHAIN_WHY="$CHAIN_WHY $_v missing"; done
SEL=$(getenv select_image)
SCHEME=other
case "$SEL" in
	"$SELECT_CONVERTED") SCHEME=converted ;;
	*'setenv c_img $commit;'*'$next_active'*) SCHEME=nokia ;;
	*'setenv c_img $committed_image;'*'$next_active'*) SCHEME=community ;;
	*'setenv c_img $committed_image'*) SCHEME=ma ;;
esac
# THE COMMUNITY FIRMWARE'S select_image: next_active -1 starts committed_image; else next_active starts, and when the two differ both
# are first saved as the OTHER slot (a start of next_active for once). So image0 keeps starting only when committed_image is 0 and
# next_active is 0 or -1; anything else is a switch to come, whatever slot runs now
SWITCH=0
if [ "$SCHEME" = community ]; then
	IMAGE0_FIRST="fw_setenv committed_image 0 ; fw_setenv next_active 0 ; fw_setenv boot_fail 0 ; reboot"
	case "$(getenv committed_image):$(getenv next_active)" in 0:0|0:-1) ;; *) SWITCH=1 ;; esac
fi
MARK=$(getenv g010sa_backup)
# PHASE = where the stick is. original: Nokia's map and the stick's own way of starting — Nokia's or the community firmware's
# select_image run by bootcmd, or bootcmd starting image0 directly whatever select_image holds · switching: image0 runs, and the
# community firmware's select_image will not start it again · converted: the conversion's select_image and the 7424k map in
# addmtdparts0 · restoring: the way back's stage 1 has run (the conversion's select_image with Nokia's map) · ma: the converted
# map with an MA5671A select_image that lost the counter's reset (convert repairs it) · other: a state this tool does not know
case "$SCHEME" in
	converted) case "$(getenv addmtdparts0)" in "setenv mtdparts $MA_MAP0") PHASE=converted ;; *"(configfs)"*) PHASE=restoring ;; *) PHASE=other ;; esac ;;
	*) case "$MAP:$BOOT:$SCHEME" in
		nokia:select:nokia|nokia:image0:*) PHASE=original ;;
		nokia:select:community) if [ "$RUN:$SWITCH" = 0:1 ]; then PHASE=switching; else PHASE=original; fi ;;
		ma:select:ma|ma:select:community) PHASE=ma ;;
		*) PHASE=other ;;
	esac ;;
esac
boot_desc() {
	case "$BOOT" in
		select) echo "select_image decides ($SCHEME)" ;;
		image0) echo "always image0 (bootcmd '$BOOTCMD'; select_image is not run)" ;;
		image1) echo "always image1 (bootcmd '$BOOTCMD')" ;;
		*) echo "bootcmd '${BOOTCMD:-<unset>}', a start command this tool does not know" ;;
	esac
}
OURS=0; if [ -f /etc/peterpon_release ]; then OURS=1; fi

# ---- the machine records' facts and plan (g010sa.sh's)
# the boot settings this tool reads or writes — never an identity variable (goi_config, the serial, the password, the MAC) and
# not the record g010sa_backup (named by its presence: record)
PP_ENV_NAMES="bootcmd flash_flash boot_image boot_image0 boot_image1 select_image commit next_active committed_image image0_is_valid image1_is_valid boot_fail max_kernel_size kernel0_offs kernel1_offs addmtdparts0 addmtdparts1 asc0 ipaddr ver"
pp_facts() { # TARGET: once, after the read-only checks
	[ "$PP" = 1 ] && [ "$PP_FACTS" = 0 ] || return 0
	PP_FACTS=1
	_pe=""; for _k in $PP_ENV_NAMES; do _pe="$_pe${_pe:+,}$(pp_s "$_k"):$(pp_sn "$(getenv "$_k")")"; done
	_pv=""; for _n in $NAMES; do if [ -f "$DIR/ok.$_n" ]; then _pv="$_pv${_pv:+,}$(pp_s "$_n")"; fi; done
	_pi=null
	if [ -n "${IMAGE:-}" ]; then _pi="{\"path\":$(pp_s "$IMAGE"),\"bytes\":$(pp_n "${IMG_SIZE:-}"),\"md5\":$(pp_sn "${IMG_MD5:-}"),\"kernel_span\":$(pp_n "${KSPAN:-}")}"; fi
	_pr=""; if [ -f /etc/peterpon_release ]; then _pr=$(sed -n 's/^PETERPON_REVISION="\(.*\)"$/\1/p' /etc/peterpon_release | sed -n 1p); fi
	_pb=""; if [ "$IS_CIG" = 1 ]; then _pb="Nokia G-010S-A"; fi
	_pm=0; if [ -n "$MARK" ]; then _pm=1; fi
	_pc=0; if [ -n "$MARK" ] || [ "$(pp_count "$_pv")" = "$(pp_need)" ]; then _pc=1; fi
	pp_rec facts "\"script\":\"g010sa.sh\",\"version\":$(pp_s "$VERSION"),\"command\":$(pp_s "$CMD"),\"board\":$(pp_sn "$_pb"),\"boot_loader\":$(pp_sn "$VER"),\"layout\":{\"kind\":$(pp_s "$MAP"),\"mtdparts\":$(pp_sn "${MP#mtdparts=}")},\"phase\":$(pp_s "$PHASE"),\"boot\":$(pp_s "$BOOT"),\"scheme\":$(pp_s "$SCHEME"),\"running_slot\":$(pp_slot "$RUN"),\"target\":$(pp_sn "$1"),\"image\":$_pi,\"ours\":$(pp_b "$OURS"),\"release\":$(pp_sn "$_pr"),\"record\":$(pp_b "$_pm"),\"experimental\":false,\"experimental_text\":null,\"backup\":{\"required\":$(pp_need),\"verified\":[$_pv],\"complete\":$(pp_b "$_pc")},\"boot_env\":{$_pe}"
}
# pp_steps: the planned steps (ACC_PLAN, the account's own list) as [{id, text, done}]
pp_steps() {
	printf '%s' "$ACC_PLAN" | {
		_pc=""; printf '['
		while IFS='|' read -r _k _t; do if [ -z "$_k" ]; then continue; fi; printf '%s{"id":%s,"text":%s,"done":%s}' "$_pc" "$(pp_s "$_k")" "$(pp_s "$_t")" "$(pp_b "$(pp_done "$_k")")"; _pc=,; done
		printf ']'; }
}
# pp_done ID -> 1 when the run will find the step done and skip it, by the test the step itself makes: a W part that holds its
# part of our firmware already, a P part or uboot_env equal to its upload; 0 for the others (they always run)
pp_done() {
	case "$1" in
		W:*) if [ "$(part_md5 "$(dev_of "${1#W:}")")" = "$(w_target "${1#W:}" | md5of)" ]; then echo 1; else echo 0; fi ;;
		P:*) _f="$DIR/${1#P:}.bin"; _n=$(( $(wc -c < "$_f" | sed 's/[^0-9]//g') / BLK ))
			if [ "$(range_md5 "$(dev_of "${1#P:}")" 0 "$_n")" = "$(md5sum "$_f" | cut -d' ' -f1)" ]; then echo 1; else echo 0; fi ;;
		ENV) if dd if="$ENV_DEV" bs=$BLK 2>/dev/null | cmp -s - "$DIR/uboot_env.bin"; then echo 1; else echo 0; fi ;;
		*) echo 0 ;;
	esac
}
# pp_slot N: a slot as {id, name} (its number, and image<N> as the lines name it), null when N is not 0 / 1
pp_slot() { case "$1" in 0|1) printf '{"id":%s,"name":"image%s"}' "$1" "$1" ;; *) printf 'null' ;; esac; }
# pp_need: how many verified copies convert needs (one per partition) · pp_count LIST: the entries of a JSON list's body
pp_need() { set -- $NAMES; echo $#; }
pp_count() { if [ -z "$1" ]; then echo 0; else printf '%s\n' "$1" | tr ',' '\n' | wc -l | sed 's/[^0-9]//g'; fi; }
# pp_kv: "name value" lines on stdin (what fw_setenv -s is handed) as {key, now, to} entries, comma-separated
pp_kv() {
	_ps=""
	while read -r _n _v; do
		if [ -z "$_n" ]; then continue; fi
		_ps="$_ps${_ps:+,}{\"key\":$(pp_s "$_n"),\"now\":$(pp_sn "$(getenv "$_n" </dev/null)"),\"to\":$(pp_s "$_v")}"
	done
	printf '%s' "$_ps"
}
pp_region() { # NAME DEV BYTES FROM -> one flash region of a plan (written by mtd)
	printf '{"region":%s,"dev":%s,"bytes":%s,"by":"mtd","from":%s}' "$(pp_s "$1")" "$(pp_sn "$2")" "$(pp_n "$3")" "$(pp_s "$4")"
}
pp_plan() { # MODE FLASH SETTINGS RUNTIME NEXT_BOOT ADDRESS UNDO RESTART RESTART_COMMAND (JSON lists already; NEXT_BOOT a slot
	# or empty; RESTART user · none)
	[ "$PP" = 1 ] || return 0
	pp_rec plan "\"mode\":\"$1\",\"dry_run\":$(pp_b "$DRY"),\"steps\":$(pp_steps),\"flash\":$2,\"boot_settings\":$3,\"runtime\":$4,\"next_boot\":$(pp_slot "$5"),\"restart\":\"$8\",\"restart_command\":$(pp_sn "$9"),\"address\":$(pp_sn "$6"),\"undo\":$7"
}
pp_wd() { if command -v onu >/dev/null 2>&1; then printf '%s' "$(pp_s "The GPON driver's no-fibre restart off until the next restart.")"; fi; }

# the backup name of a partition -> this boot's /dev/mtdN (image0 is "linux" when it runs)
dev_of() {
	_n=$1
	if [ "$MAP" = nokia ] && [ "$RUN" = 0 ] && [ "$_n" = image0 ]; then _n=linux; fi
	if [ "$MAP" = ma ] && [ "$RUN" = 1 ] && [ "$_n" = image1 ]; then _n=linux; fi
	if [ "$MAP" = ma ] && [ "$RUN" = 0 ] && [ "$_n" = image0 ]; then _n=linux; fi
	mtd_dev "$_n"
}
mtdname_of() {
	if [ "$MAP" = nokia ] && [ "$RUN" = 0 ] && [ "$1" = image0 ]; then echo linux; return 0; fi
	echo "$1"
}
keep_of() { for _p in $PART_KEEP; do if [ "${_p%%:*}" = "$1" ]; then echo "${_p#*:}"; return 0; fi; done; return 0; }
as_read() { [ "$(keep_of "$1")" = asread ]; }
exact_of() { _o=""; for _n in "$@"; do if ! as_read "$_n"; then _o="$_o $_n"; fi; done; echo $_o; }    # the list, asread dropped
asread_list() { _o=""; for _n in $NAMES; do if as_read "$_n"; then _o="$_o $_n"; fi; done; echo $_o; }
asread_note() { echo "the log partition ($1) changes at every login: it is backed up as it was at the moment of reading"; }
size_of() { for _p in $NOKIA_SIZES; do _k=${_p%%:*}; [ "$_k" = linux ] && _k=image0; if [ "$_k" = "$1" ]; then printf '%d' "0x${_p#*:}"; return 0; fi; done; return 0; }
mark_md5() { for _p in $MARK; do if [ "${_p%%=*}" = "$1" ]; then _v=${_p#*=}; echo "${_v%%,*}"; return 0; fi; done; return 0; }
mark_tail() { for _p in $MARK; do if [ "${_p%%=*}" = "$1" ]; then _v=${_p#*=}; case "$_v" in *,*) echo "${_v#*,}" ;; esac; return 0; fi; done; return 0; }
mounted() { # NAME -> the mount point when the partition's mtdblock is mounted
	_d=$(dev_of "$1"); [ -n "$_d" ] || return 0
	_b="/dev/mtdblock${_d#/dev/mtd}"
	sed -n "s|^$_b \([^ ]*\) .*|\1|p" /proc/mounts | sed -n 1p
}

# ---- step U: the stock firmware's own mounts (STOCK_MOUNTS above) — scanned by status, convert and restore, released by the
# last two just before their first partition write
in_list() { case " $2 " in *" $1 "*) return 0 ;; esac; return 1; }
# real_path PATH: the path with a symlinked file and its folder resolved (no readlink -f on Nokia's busybox); a link into a
# folder that does not resolve keeps its target as written
real_path() {
	_rp=$1
	if [ -L "$_rp" ]; then _rl=$(readlink "$_rp" 2>/dev/null || true); case "$_rl" in /*) _rp=$_rl ;; ?*) _rp=${_rp%/*}/$_rl ;; esac; fi
	case "$_rp" in */*) _rd=${_rp%/*} ;; *) _rd=. ;; esac
	[ -n "$_rd" ] || _rd=/
	_rr=$(cd "$_rd" 2>/dev/null && pwd -P || true)
	echo "${_rr:-$_rd}/${_rp##*/}"
}
# holders MOUNTPOINT…: one line per process whose working folder, program, open file or mapped file lies under one of them —
# "PID NAME MOUNTPOINT PATH". The whole /proc once, each process's links read in the shell (a few applets per process)
holders() {
	for _hp in /proc/[0-9]*; do
		[ -d "$_hp" ] || continue
		_ht="$(readlink "$_hp/cwd" 2>/dev/null || true)
$(readlink "$_hp/exe" 2>/dev/null || true)
$(ls -l "$_hp/fd" 2>/dev/null | sed -n 's/^.* -> //p')
$(sed -n 's|^[^/]*\(/.*\)$|\1|p' "$_hp/maps" 2>/dev/null || true)"
		_hw=""
		while IFS= read -r _hl; do
			for _hm in "$@"; do case "$_hl" in "$_hm"|"$_hm"/*) _hw="$_hm $_hl"; break ;; esac; done
			if [ -n "$_hw" ]; then break; fi
		done <<EOF
$_ht
EOF
		if [ -n "$_hw" ]; then _hn=$(cat "$_hp/comm" 2>/dev/null | tr ' ' '_' || true); echo "${_hp##*/} ${_hn:-?} $_hw"; fi
	done
	return 0
}
# release_scan PARTITION…: which of them the running firmware has mounted and what holds them. Sets REL_MPS (the mount points
# U unmounts, in STOCK_MOUNTS order), REL_STOP (the logger's pids that hold them: U stops them), REL_HOLD (their names, said in
# the plan) and REL_BLOCK (one line per reason U cannot run: a mount this tool does not undo, any other holder, a file this
# command still needs after U lying on one of them — REL_NEED, set by the caller). Writes nothing.
REL_MPS=""; REL_STOP=""; REL_HOLD=""; REL_BLOCK=""; REL_NEED=""
release_scan() {
	REL_MPS=""; REL_STOP=""; REL_HOLD=""; REL_BLOCK=""
	_rs_mp=""
	for _n in "$@"; do
		_m=$(mounted "$_n")
		[ -n "$_m" ] || continue
		if in_list "$_n:$_m" "$STOCK_MOUNTS"; then _rs_mp="$_rs_mp $_m"
		else REL_BLOCK="${REL_BLOCK}the running firmware uses $_n (mounted at $_m), a mount this tool does not undo — send this output
"; fi
	done
	for _p in $STOCK_MOUNTS; do if in_list "${_p#*:}" "$_rs_mp"; then REL_MPS="$REL_MPS ${_p#*:}"; fi; done
	REL_MPS=${REL_MPS# }
	[ -n "$REL_MPS" ] || return 0
	for _m in $REL_MPS; do
		_mr=$(cd "$_m" 2>/dev/null && pwd -P || true); [ -n "$_mr" ] || _mr=$_m     # the mount point as pwd -P names it
		case "$(pwd -P)/" in "$_m"/*|"$_mr"/*) REL_BLOCK="${REL_BLOCK}this command was started inside $_m, which it unmounts: run it from another folder (cd /tmp)
" ;; esac
		for _f in $REL_NEED; do
			case "$(real_path "$_f")" in "$_m"/*|"$_mr"/*) REL_BLOCK="${REL_BLOCK}$_f lies on $_m, which this command unmounts: copy it to /tmp and run it from there
" ;; esac
		done
	done
	# this command's own folder or files on a mount it takes away: said alone (its own processes would be listed as holders)
	[ -z "$REL_BLOCK" ] || return 0
	_rs_h=$(holders $REL_MPS)
	while read -r _pid _name _m _path; do
		[ -n "$_pid" ] || continue
		if [ "$_pid" = "$$" ]; then continue; fi           # this command itself: its folder and its files are checked above
		if in_list "$_name" "$LOGGERS"; then
			if ! in_list "$_pid" "$REL_STOP"; then REL_STOP="$REL_STOP $_pid"; REL_HOLD="$REL_HOLD $_name"; fi
		else
			REL_BLOCK="${REL_BLOCK}$_m is in use by $_name (pid $_pid: $_path) — this tool stops only the firmware's system logger. Close it (or restart the stick) and run the same command again; if it is part of the firmware, send this output
"
		fi
	done <<EOF
$_rs_h
EOF
	REL_STOP=${REL_STOP# }; REL_HOLD=${REL_HOLD# }
	return 0
}
release_plan() { # one line: what U does (after release_scan)
	_s=""; if [ -n "$REL_HOLD" ]; then _s="its system logger stopped ($REL_HOLD), "; fi
	echo "U  the stock firmware's own mounts, just before the first write: ${_s}$(echo "$REL_MPS" | sed 's/ / and /g') unmounted — until the next start, which mounts them again"
}
# release_do RC STATE: step U — stop the logger, unmount REL_MPS in order, check that nothing of PARTITIONS (the rest of the
# arguments) is mounted. On a failure: exit RC with the holders and STATE (what was written, what to run)
release_do() {
	_rc=$1; _state=$2; shift 2
	[ -n "$REL_MPS" ] || return 0
	say "$(release_plan)"
	pp_step U start
	ACC_REL=1; ACC_STEP="releasing the stock firmware's mounts"; ACC_CHANGED="${ACC_CHANGED}@REL
"
	for _p in $REL_STOP; do /bin/kill -TERM "$_p" 2>/dev/null || true; done
	_i=0
	while [ "$_i" -lt 10 ]; do
		_left=""; for _p in $REL_STOP; do if [ -d "/proc/$_p" ]; then _left="$_left $_p"; fi; done
		[ -n "$_left" ] || break
		if [ "$_i" = 5 ]; then for _p in $_left; do /bin/kill -KILL "$_p" 2>/dev/null || true; done; fi
		sleep 1
		_i=$(( _i + 1 ))
	done
	for _m in $REL_MPS; do
		if umount "$_m" 2>/dev/null; then say "  $_m unmounted"; continue; fi
		_h=$(holders "$_m" | sed 's/^\([^ ]*\) \([^ ]*\) [^ ]* \(.*\)$/\2 (pid \1: \3)/' | tr '\n' ' ' | sed 's/ *$//')
		die "$_rc" "$_m could not be unmounted: in use by ${_h:-no process this tool can see (the kernel)} — $_state"
	done
	for _n in "$@"; do
		_m=$(mounted "$_n")
		[ -z "$_m" ] || die "$_rc" "$_n is still mounted (at $_m) — $_state"
	done
	return 0
}

need_cig() {
	[ "$IS_CIG" = 1 ] || die 2 "this module's boot loader is not the Nokia G-010S-A's (ver='${VER:-<unset>}') — this tool is only for that module; nothing was written. On a G-010S-P or an MA5671A run install.sh."
	case "$VER" in *"$CIG_KNOWN"*) ;; *) die 2 "this Nokia G-010S-A's boot loader build (ver='$VER') is not the one Peter-Pon knows (1.3.6.1): the firmware would start it with the wrong pins. Nothing was written. Send this line with the report so it can be added." ;; esac
	return 0
}
envcfg_check() {
	_ed=$(mtd_dev uboot_env)
	[ -n "$_ed" ] || die 2 "/proc/mtd has no uboot_env — nothing was written"
	[ "$(mtd_size uboot_env)" = 524288 ] || die 2 "uboot_env is not 512 KiB — nothing was written"
	[ -r /etc/fw_env.config ] || die 2 "this firmware has no /etc/fw_env.config — nothing was written"
	_n=0; _offs=""
	while read -r _d _o _s _rest; do
		case "$_d" in ''|'#'*) continue ;; esac
		_n=$(( _n + 1 ))
		[ "$_d" = "$_ed" ] || die 2 "/etc/fw_env.config names $_d, not $_ed (uboot_env) — nothing was written"
		[ "$(( _s ))" = 65536 ] || die 2 "/etc/fw_env.config: env size $_s, this module's is 0x10000 — nothing was written"
		_offs="$_offs $(( _o ))"
	done < /etc/fw_env.config
	[ "$_n:$_offs" = "2: 0 262144" ] || die 2 "/etc/fw_env.config does not hold the two copies at 0x0 and 0x40000 — nothing was written"
	for _v in env_offs:262144 env_offs_redund:524288; do
		_x=$(getenv "${_v%%:*}")
		[ -z "$_x" ] || [ "$(( _x ))" = "${_v#*:}" ] || die 2 "the boot loader keeps its settings elsewhere (${_v%%:*}=$_x) — nothing was written"
	done
	ENV_DEV=$_ed
	return 0
}
env_check_live() { # both copies valid, a pair U-Boot decides; -> ENV_ACT
	_st=$(env_state "$ENV_DEV" 0)
	ENV_ACT=$(env_active "$_st")
	[ "$ENV_ACT" != "?" ] || die 2 "the two copies of the U-Boot settings are in a state this tool does not write over (valid, flag: $_st) — nothing was written. Restart the module once (the boot loader rewrites them) and run it again."
	set -- $_st
	[ "$1" = 1 ] && [ "$3" = 1 ] || die 2 "one copy of the U-Boot settings is damaged (valid, flag: $_st) — nothing was written. Restart the module once (the boot loader rewrites it) and run it again."
	return 0
}
upload_ok() { # NAME -> the upload's path; refuses an absent / wrong-size / not-a-plain-file upload
	_f="$DIR/$1.bin"
	[ -e "$_f" ] || die 2 "$_f is missing: upload the PC copy first (scp -O $1.bin <login>@<module>:$_f; $LOGIN_NOTE) — nothing was written"
	[ -f "$_f" ] && [ ! -L "$_f" ] || die 2 "$_f is not a plain file (a link or a device): upload the PC copy itself — nothing was written"
	_sz=$(wc -c < "$_f" | sed 's/[^0-9]//g')
	[ "$_sz" = "$(size_of "$1")" ] || die 2 "$_f is $_sz bytes, the partition $1 is $(size_of "$1"): not a copy of it — nothing was written"
	echo "$_f"
}
mark_check_file() { # NAME FILE: the upload is the copy verified before the conversion (when the stick holds that record)
	if [ -z "$MARK" ]; then return 0; fi
	_want=$(mark_md5 "$1")
	[ -n "$_want" ] || die 2 "the record of the verified copies names no $1 — nothing was written"
	_got=$(md5sum "$2" | cut -d' ' -f1)
	[ "$_got" = "$_want" ] || die 2 "$2 (md5 $_got) is not the copy of $1 verified before the conversion (md5 $_want) — nothing was written. Upload the file from that backup."
	return 0
}
envfile_check() { # FILE: a backup of uboot_env that U-Boot can boot from and — without the record — holds THIS stick's goi_config
	_st=$(env_state "$1" 0)
	set -- "$1" $_st
	[ "$2" = 1 ] && [ "$4" = 1 ] || die 2 "$1: a copy of the U-Boot settings in it is damaged (valid, flag: $_st) — nothing was written"
	FILE_ACT=$(env_active "$_st")
	[ "$FILE_ACT" != "?" ] || die 2 "$1: its two copies have flags this tool does not write ($_st) — nothing was written"
	# with the record, the md5 already proved it is THIS stick's verified copy (and our firmware may have stored a calibration
	# since, so the live goi_config can legitimately differ); without it, the calibration is what tells this stick's backup apart
	if [ -n "$MARK" ]; then return 0; fi
	_fg=$(file_var "$1" "$FILE_ACT" goi_config)
	_lg=$(getenv goi_config)
	[ -n "$_lg" ] && [ "$(val_md5 "$_fg")" = "$(val_md5 "$_lg")" ] || die 2 "$1 does not hold this module's laser calibration (goi_config): it is not this module's backup — nothing was written"
	return 0
}
write_part() { # NAME FILE: write when different, read back
	_d=$(dev_of "$1"); _m=$(mtdname_of "$1")
	_n=$(( $(wc -c < "$2" | sed 's/[^0-9]//g') / BLK ))
	if [ "$(range_md5 "$_d" 0 "$_n")" = "$(md5sum "$2" | cut -d' ' -f1)" ]; then say "  $1: already equal to the copy — not rewritten"; acc_done "P:$1"; return 0; fi
	say "  writing $1 ($_m, $_d) from $2 — do NOT power off"
	pp_step "P:$1" start
	ACC_STEP="writing $(imgw "$1")"; ACC_PART="$(imgw "$1"): being written from its PC copy when the run stopped: it does not hold the copy"
	mtd write "$2" "$_m" >/dev/null 2>&1 || die 1 "mtd write $1 failed — run the same command again"
	dd if="$_d" bs=$BLK count="$_n" 2>/dev/null | cmp -s - "$2" || die 1 "$1 does not read back equal to $2 (first differences at $(differ_at "$_d" "$2")— $(flash_note "$1" "$_d")). Run the same command again; if the same offsets fail again, send this output"
	say "  $1 written and read back equal"
	ACC_PART=""; acc_done "P:$1"; acc_changed "$(imgw "$1"): written back from its PC copy ($(( _n * BLK )) bytes), read back equal"
	return 0
}
setenv_script() { # FILE: one transaction; every line read back after
	acc_env "$1"
	"$FW_SETENV" -s "$1" || die 1 "fw_setenv -s failed — run the same command again"
	while read -r _k _v; do
		[ -n "$_k" ] || continue
		[ "$(getenv "$_k")" = "$_v" ] || die 1 "the U-Boot setting $_k did not take (read back '$(getenv "$_k")') — run the same command again"
		say "  $_k read back OK"
	done < "$1"
	return 0
}

# ---------------------------------------------------------------------------------------------------------------- read
if [ "$CMD" = read ]; then
	need_cig
	set -- $ARGS
	[ $# = 1 ] || die 3 "read needs one partition name: $NAMES"
	case " $NAMES " in *" $1 "*) ;; *) die 3 "unknown partition '$1' (one of: $NAMES)" ;; esac
	[ "$MAP" = nokia ] && [ "$RUN" = 0 ] || die 2 "read works on the module's original layout, started from image 0 (this start: ${MP:-no mtdparts})"
	_d=$(dev_of "$1")
	[ -n "$_d" ] || die 2 "/proc/mtd has no partition for $1"
	if [ "$DRY" = 1 ]; then err "dry run: would stream $_d ($1, $(mtd_size "$(mtdname_of "$1")") bytes)"; exit 0; fi
	# ONE read, hashed while it is sent: tee hands the same bytes to stdout (the PC) and to md5sum (a fifo), so the md5 is of
	# exactly what left the stick — for logfs, which the firmware rewrites at every login, a second read would differ
	mkdir -p "$DIR"
	_fifo="$DIR/.stream.$1"
	rm -f "$_fifo" "$DIR/read.$1" "$DIR/read.$1.new"
	mkfifo "$_fifo" || die 1 "cannot make $_fifo (is /tmp full?)"
	md5of < "$_fifo" > "$DIR/read.$1.new" &
	dd if="$_d" bs=$BLK 2>/dev/null | tee "$_fifo"
	wait
	rm -f "$_fifo"
	_m=$(cat "$DIR/read.$1.new")
	case "$_m" in [0-9a-f]*) ;; *) rm -f "$DIR/read.$1.new"; die 1 "reading $1: no md5 of the bytes sent" ;; esac
	mv "$DIR/read.$1.new" "$DIR/read.$1"
	err "read $1 md5 $_m"
	if [ "$PP" = 1 ]; then pp_rec read "\"name\":$(pp_s "$1"),\"dev\":$(pp_s "$_d"),\"bytes\":$(pp_n "$(size_of "$1")"),\"md5\":$(pp_s "$_m")"; fi
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- status
next_step() {
	if [ "$IS_CIG" != 1 ]; then echo "not a Nokia G-010S-A: nothing to do here"; return 0; fi
	case "$MAP:$RUN:$PHASE" in
		nokia:0:original)
			if [ -n "$MARK" ]; then echo "a conversion was started: copy our firmware image to /tmp again and run convert /tmp/<image> again (or restore to undo it)"; return 0; fi
			_ok=0; _all=0; _miss=""
			for _n in $NAMES; do _all=$(( _all + 1 )); if [ -f "$DIR/ok.$_n" ]; then _ok=$(( _ok + 1 )); else _miss="$_miss $_n"; fi; done
			if [ "$_ok" = "$_all" ]; then echo "the backup is verified: copy our firmware image to /tmp and run convert /tmp/<image>"
			elif [ "$_ok" = 0 ]; then echo "backup, then verify-backup, then copy our firmware image to /tmp and run convert /tmp/<image>"
			else echo "verify-backup the rest ($(echo $_miss)), then copy our firmware image to /tmp and run convert /tmp/<image>"; fi ;;
		nokia:1:original) echo "start image0 first: $IMAGE0_FIRST" ;;
		nokia:0:switching) echo "a later start runs image1 (committed_image=$(getenv committed_image) next_active=$(getenv next_active)); keep image0 first: $IMAGE0_FIRST" ;;
		nokia:0:converted) if [ "$(getenv committed_image)" = 1 ]; then echo "the conversion is written, our firmware is in image1: reboot"; else echo "the conversion is written: reboot, then install our firmware with install.sh"; fi ;;
		nokia:0:restoring) echo "the way back's second stage: upload the files and run restore" ;;
		ma:0:converted) echo "converted: install our firmware with install.sh" ;;
		ma:1:converted) echo "converted, our firmware on image1: nothing to do (restore goes back)" ;;
		*) echo "a state this tool does not know (layout $MAP, slot ${RUN:-?}, boot $BOOT, select_image $SCHEME): send the maintainer this output and: fw_printenv bootcmd flash_flash boot_image select_image commit next_active committed_image image0_is_valid image1_is_valid" ;;
	esac
}
if [ "$CMD" = status ]; then
	pp_facts ""
	say "v$VERSION · boot loader: ${VER:-<unset>}"
	k=0; all=0; for n in $NAMES; do all=$(( all + 1 )); if [ -f "$DIR/ok.$n" ]; then k=$(( k + 1 )); fi; done
	# the record in the U-Boot settings exists only once convert began; the copies checked so far are counted apart
	say "this start: image${RUN:-?} · layout $MAP · state $PHASE · copies verified in this start: $k of $all · conversion started: $([ -n "$MARK" ] && echo yes || echo no)"
	say "how it starts: $(boot_desc)"
	if goi_default; then say "$GOI_DEFAULT_NOTE"; fi
	for n in $NAMES; do if [ -f "$DIR/ok.$n" ]; then say "  verified this start: $n"; fi; done
	# Nokia's own firmware: what the next writing command does about its mounts, said before the user reaches it
	c=""
	if [ "$IS_CIG" = 1 ] && [ "$MAP" = nokia ] && [ "$RUN" = 0 ]; then
		case "$PHASE" in
			original) c=convert; REL_NEED="$0"; release_scan image1 configfs logfs ri sfp ribackup ;;
			restoring) c=restore; REL_NEED="$0"; release_scan image1 configfs logfs ri sfp ribackup uboot_env ;;
		esac
	fi
	if [ -n "$c" ] && [ -n "$REL_MPS" ]; then
		say "the stock firmware has mounted $(echo "$REL_MPS" | sed 's/ / and /g'): $c stops its system logger and unmounts them itself, just before it writes (the next start mounts them again)"
	fi
	if [ -n "$c" ] && [ -n "$REL_BLOCK" ]; then
		printf '%s' "$REL_BLOCK" | while IFS= read -r l; do say "before $c can run: $l"; done
	fi
	say "next: $(next_step)"
	exit 0
fi

need_cig
envcfg_check
if [ "$CMD" != convert ]; then pp_facts ""; fi

# ---------------------------------------------------------------------------------------------------------------- backup
if [ "$CMD" = backup ]; then
	[ "$MAP" = nokia ] && [ "$RUN" = 0 ] && [ "$PHASE" = original ] || die 2 "backup is taken on the original layout started from image 0 (this start: image ${RUN:-?}, layout $MAP, state $PHASE). Next: $(next_step)"
	for p in $NOKIA_SIZES; do
		n=${p%%:*}; s=$(printf '%d' "0x${p#*:}")
		[ "$(mtd_size "$n")" = "$s" ] || die 2 "the partition $n is not the size of the G-010S-A's ($s bytes): an unknown layout — nothing was written. Send the maintainer: cat /proc/mtd"
	done
	say "this stick's flash (16 MiB), one file per partition:"
	off=0; _pp=""
	for n in $NAMES; do
		d=$(dev_of "$n"); s=$(size_of "$n"); m=$(part_md5 "$d")
		say "  $(printf '%-10s %-11s 0x%07x %8d B' "$n" "$d" "$off" "$s")  md5 $m"
		if [ "$PP" = 1 ]; then _k=exact; if as_read "$n"; then _k=as_read; fi; _pp="$_pp${_pp:+,}{\"name\":$(pp_s "$n"),\"dev\":$(pp_sn "$d"),\"offset\":$off,\"bytes\":$(pp_n "$s"),\"md5\":$(pp_s "$m"),\"keep\":\"$_k\"}"; fi
		off=$(( off + s ))
	done
	for n in $(asread_list); do say "$(asread_note "$n")"; done
	say "backed up as read, never compared again: $(asread_list)"
	say "boot loader: $VER"
	say "U-Boot settings (names only): $("$FW_PRINTENV" 2>/dev/null | cut -d= -f1 | tr '\n' ' ')"
	say "on the PC, in an empty folder (the stick's address instead of <stick>; or all of it at once: sh g010sa_pc.sh backup <login>@<stick>):"
	say "  ($LOGIN_NOTE)"
	for n in $NAMES; do say "  ssh <login>@<stick> 'sh $0 read $n' > $n.bin"; done
	say "then upload each file back and check it (one at a time, /tmp is RAM):"
	say "  scp -O <name>.bin <login>@<stick>:$DIR/<name>.bin ; ssh <login>@<stick> 'sh $0 verify-backup <name>'"
	say "Keep the nine files (twice, e.g. a second disk): they are the only way back. They hold this stick's identity and laser calibration — never send them to anyone."
	if [ "$PP" = 1 ]; then pp_rec backup "\"required\":$(pp_need),\"partitions\":[$_pp],\"upload\":$(pp_s "$DIR"),\"crc32\":[]"; fi
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- verify-backup
if [ "$CMD" = verify-backup ]; then
	[ "$MAP" = nokia ] && [ "$RUN" = 0 ] || die 2 "verify-backup works on the original layout started from image 0 (this start: image ${RUN:-?}, layout $MAP). Next: $(next_step)"
	set -- $ARGS
	if [ $# = 0 ]; then for n in $NAMES; do if [ -e "$DIR/$n.bin" ]; then set -- "$@" "$n"; fi; done; fi
	[ $# -gt 0 ] || die 2 "nothing uploaded in $DIR: upload a copy (scp -O <name>.bin <login>@<module>:$DIR/<name>.bin; $LOGIN_NOTE) and run it again"
	mkdir -p "$DIR"
	if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
	bad=0
	for n in "$@"; do
		case " $NAMES " in *" $n "*) ;; *) die 3 "unknown partition '$n' (one of: $NAMES)" ;; esac
		f=$(upload_ok "$n"); d=$(dev_of "$n")
		sent=""; if as_read "$n" && [ -f "$DIR/read.$n" ]; then sent=$(cat "$DIR/read.$n"); fi
		if dd if="$d" bs=$BLK 2>/dev/null | cmp -s - "$f"; then
			if [ "$DRY" = 1 ]; then say "  $n: the copy equals the flash (dry run: not recorded)"; continue; fi
			m=$(md5sum "$f" | cut -d' ' -f1)
			t=""; if [ "$n" = image1 ]; then t=",$(dd if="$f" bs=$BLK skip=$HEAD_BLOCKS 2>/dev/null | md5of)"; fi
			echo "$m$t" > "$DIR/ok.$n"
			rm -f "$f"
			PP_VOK="$PP_VOK $n"
			say "  $n: the copy equals the flash (md5 $m) — recorded, upload deleted"
			acc_changed "$n: its copy recorded as verified for this start (RAM), the upload deleted"
		elif [ -n "$sent" ] && [ "$(md5sum "$f" | cut -d' ' -f1)" = "$sent" ]; then
			# an asread partition: the copy is exactly what `read` sent in this start (its md5 taken from the same single read)
			say "  $(asread_note "$n")"
			if [ "$DRY" = 1 ]; then say "  $n: the copy is what the stick sent when it was read (dry run: not recorded)"; continue; fi
			echo "$sent" > "$DIR/ok.$n"
			rm -f "$f"
			PP_VOK="$PP_VOK $n"
			say "  $n: the copy is what the stick sent when it was read (md5 $sent) — recorded, upload deleted"
			acc_changed "$n: its copy recorded as verified for this start (RAM), the upload deleted"
		else
			bad=1
			ACC_VBAD="$ACC_VBAD $n"
			if as_read "$n"; then
				err "  $n: the copy is not what the stick sent when it was last read: read $n again and upload that copy (the log partition changes at every login, so only the copy of the latest read is checked)."
			else case "$n" in
				uboot_env) err "  uboot_env: the copy differs from the flash. The boot loader rewrites these settings at every start (and the firmware when it saves one): copy uboot_env again, without restarting the stick before convert." ;;
				image0) err "  image0: the copy differs from the flash. The running firmware saves its settings there: copy image0 again." ;;
				*) err "  $n: the copy differs from the flash: copy $n again (a transfer cut short, or the wrong file)." ;;
			esac
			err "  $n: first differences at $(differ_at "$d" "$f")— $(flash_note "$n" "$d")"; fi
		fi
	done
	missing=""; for n in $NAMES; do if [ ! -f "$DIR/ok.$n" ]; then missing="$missing $n"; fi; done
	if [ -z "$missing" ]; then say "every partition verified: convert can run (sh $0 convert --dry-run first)"; else say "still to verify:$missing"; fi
	[ "$bad" = 0 ] || exit 1
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- convert
if [ "$CMD" = convert ]; then
	case "$MAP:$RUN:$PHASE" in
		nokia:0:original) ;;
		nokia:0:switching) die 2 "an image switch is pending (committed_image=$(getenv committed_image) next_active=$(getenv next_active)). Keep image 0 first: $IMAGE0_FIRST — nothing was written" ;;
		nokia:0:restoring) die 2 "the way back is half done (its first stage ran): finish it with sh $0 restore — nothing was written" ;;
		nokia:0:converted)
			if [ "$(getenv committed_image)" = 1 ]; then say "the conversion is written, our firmware is in image1: reboot now (reboot) — our firmware starts"
			else say "the conversion is already written to the U-Boot settings: reboot now (reboot), then install our firmware with install.sh"; fi
			exit 0 ;;
		nokia:1:*) die 2 "this start runs image 1; the conversion runs from image 0. Start image 0 first: $IMAGE0_FIRST — nothing was written" ;;
		ma:*:converted) die 2 "this module is already converted — nothing was written. Next: $(next_step)" ;;
		ma:*:ma)
			# converted once, but select_image is an MA5671A form without the boot counter's reset (a firmware rewrote it)
			[ "$(getenv kernel1_offs)" = 0x800000 ] || die 2 "a state this tool does not repair (kernel1_offs $(getenv kernel1_offs)) — nothing was written. Send the maintainer: sh $0 status"
			env_check_live
			say "this stick is converted, but its slot choice lost the boot counter's reset: putting it back (select_image, one U-Boot setting)"
			acc_plan E "The boot setting select_image: the two-image choice with the boot counter reset."
			pp_facts ""
			# the choice put back reads the valid flags, which the community firmware's does not: both are set, as convert does
			repair_env() {
				echo "select_image $SELECT_CONVERTED"
				if [ "$SCHEME" = community ]; then echo "image0_is_valid 1"; echo "image1_is_valid 1"; fi
			}
			_nb=$(acc_slot); if [ "$SCHEME" = community ]; then _nb=$(getenv committed_image); fi
			pp_plan repair "[]" "[$(repair_env | pp_kv)]" "[]" "$_nb" "" "[]" none ""
			if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
			if [ "$DRY" = 1 ]; then say "DRY RUN — nothing was written. To repair it: sh $0 convert"; exit 0; fi
			ACC_STEP="writing select_image"
			mkdir -p "$DIR"
			repair_env > "$DIR/repair.env"
			pp_step E start
			setenv_script "$DIR/repair.env"
			acc_done E
			say "repaired: the boot counter is reset at every start again"
			exit 0 ;;
		*) die 2 "a state this tool does not convert (layout $MAP, image ${RUN:-?}, boot $BOOT, select_image $SCHEME) — nothing was written. Send the maintainer: sh $0 status ; fw_printenv bootcmd flash_flash boot_image select_image ; cat /proc/mtd" ;;
	esac
	# our firmware goes into the new image1 HERE, from the stock firmware while it still has its partitions and its
	# network — the conversion's map would take them from it (Nokia's own firmware then has no configfs / logfs / ri, no ONU driver
	# and no network: DATA, a converted stick) — and the same env write that changes the layout starts it
	set -- $ARGS
	[ $# -le 1 ] || die 3 "convert takes one argument: Peter-Pon's firmware image (…-sysupgrade.bin) copied to /tmp"
	IMAGE=${1:-}
	[ -n "$IMAGE" ] || die 2 "convert needs Peter-Pon's firmware image on the module: scp -O <…>-sysupgrade.bin <login>@<module>:/tmp/ ($LOGIN_NOTE) then sh $0 convert /tmp/<…>-sysupgrade.bin — nothing was written"
	[ -f "$IMAGE" ] || die 2 "$IMAGE is not on the module (/tmp is emptied at every start: copy it again) — nothing was written"
	IMG_SIZE=$(wc -c < "$IMAGE" | sed 's/[^0-9]//g')
	[ "$IMG_SIZE" -gt 4096 ] && [ "$(hex_at "$IMAGE" 0 4)" = 27051956 ] || die 2 "$IMAGE is not a firmware image (no uImage header): use our …-sysupgrade.bin — nothing was written"
	[ "$(dd if="$IMAGE" bs=1 skip=$(( IMG_SIZE - 16 )) count=4 2>/dev/null)" = FWx0 ] || die 2 "$IMAGE has no sysupgrade trailer at its end: the copy is incomplete or it is not our sysupgrade image; copy it again — nothing was written"
	IHSIZE=$(rd4 "$IMAGE" 12); KSPAN=$(( 64 + ${IHSIZE:-0} ))
	[ -n "$IHSIZE" ] && [ "$KSPAN" -lt "$IMG_SIZE" ] || die 2 "$IMAGE has no root file system after its kernel: not our sysupgrade image — nothing was written"
	IMG_BLOCKS=$(( (IMG_SIZE + BLK - 1) / BLK ))
	[ "$IMG_BLOCKS" -le $(( 128 - OVERLAY_MIN )) ] || die 2 "$IMAGE ($IMG_SIZE B) leaves less than $OVERLAY_MIN erase blocks for settings in the 8 MiB image — nothing was written"
	MKS_HEX=$(getenv max_kernel_size); MKS=$(ub_hex "$MKS_HEX"); MKS_PFX=""; case "$MKS_HEX" in 0x*) MKS_PFX=0x ;; esac
	MKS_SET=""; if [ "${MKS:-0}" -lt "$KSPAN" ]; then MKS_SET=$MKS_PFX$(printf '%x' $(( ((KSPAN * 11 / 10) + 65535) / 65536 * 65536 ))); fi
	# E's one transaction (fw_setenv -s): the lines it is handed, in its order
	convert_env() {
		echo "select_image $SELECT_CONVERTED"
		echo "bootcmd run flash_flash"
		echo "addmtdparts0 setenv mtdparts $MA_MAP0"
		echo "addmtdparts1 setenv mtdparts $MA_MAP1"
		echo "kernel1_offs 0x800000"
		if [ -n "$MKS_SET" ]; then echo "max_kernel_size $MKS_SET"; fi
		echo "image0_is_valid 1"
		echo "image1_is_valid 1"
		echo "committed_image 1"
		echo "asc0 3"
	}
	fw_has_script || die 2 "this firmware's fw_setenv has no script mode (-s): the conversion needs one env write for all its settings — nothing was written"
	for p in $NOKIA_SIZES; do
		n=${p%%:*}; s=$(printf '%d' "0x${p#*:}")
		[ "$(mtd_size "$n")" = "$s" ] || die 2 "the partition $n is not the size of the G-010S-A's: an unknown layout — nothing was written. Send the maintainer: cat /proc/mtd"
	done
	# step 2 points bootcmd at run flash_flash: the chain behind it must be the A's, or the conversion's select_image never runs
	[ -z "$CHAIN_WHY" ] || die 2 "the boot loader's start commands are not the G-010S-A's (${CHAIN_WHY# }): the conversion starts the module through them — nothing was written. Send the maintainer: fw_printenv bootcmd flash_flash boot_image boot_image0 boot_image1"
	# until step 2 the stick starts as it does today: Nokia's select_image reads commit / next_active (a pending switch would start
	# the half-erased old image1); a bootcmd that starts image0 directly reads neither (the boot counter only writes them)
	# (the community firmware's own select_image: PHASE said already that image0 keeps starting)
	if [ "$BOOT:$SCHEME" = select:nokia ]; then
		[ "$(getenv commit)" = 0 ] && [ "$(getenv next_active)" = 0 ] || die 2 "an image switch is pending (commit=$(getenv commit) next_active=$(getenv next_active)): restart the module once, then run it again — nothing was written"
	fi
	[ -n "$(getenv goi_config)" ] || die 2 "this module has no laser calibration (goi_config) in its U-Boot settings: refusing — nothing was written"
	if goi_default; then err "$GOI_DEFAULT_NOTE"; fi
	env_check_live
	# the backup: verified this start (ok.NAME), or recorded in the env by a convert that already began
	if [ -z "$MARK" ]; then
		NEWMARK=""
		for n in $NAMES; do
			[ -f "$DIR/ok.$n" ] || die 2 "$n has no verified PC copy yet (sh $0 backup, then verify-backup) — nothing was written. Without the nine verified files there is no way back."
			rec=$(cat "$DIR/ok.$n")
			if as_read "$n"; then NEWMARK="$NEWMARK $n=$rec"; continue; fi
			now=$(part_md5 "$(dev_of "$n")")
			[ "$now" = "${rec%%,*}" ] || die 2 "$n changed since its copy was verified: copy it again and verify it — nothing was written"
			NEWMARK="$NEWMARK $n=$rec"
		done
		NEWMARK=${NEWMARK# }
	else
		# a convert that already began (the record exists) — the stock firmware may have started in between (a power cut)
		# and written its own overlay (image0) and configfs at that start, or formatted a configfs / logfs our write had begun to
		# replace. The way back writes every one of them from the backup, which holds them as they were BEFORE the conversion
		# began — the original, which is what the owner gets back. Comparing them again could only refuse a resume that is safe
		# (and leave the way back as the only exit); the boot loader, which nothing writes, is compared again
		now=$(part_md5 "$(dev_of uboot)")
		[ "$now" = "$(mark_md5 uboot)" ] || die 2 "the boot loader partition changed since its copy was verified ($now, recorded $(mark_md5 uboot)) — nothing was written. Send the maintainer this output."
		say "a conversion that already began: going on from its record (the partitions are not compared again: the way back writes them all from the backup, as they were before the conversion began)"
	fi
	# U's scan (Nokia's own firmware mounts configfs and logfs): after the backup's checks, so that a missing backup is said first
	REL_NEED="$0 $IMAGE /etc/fw_env.config $FW_SETENV $FW_PRINTENV $(command -v mtd)"
	release_scan image1 configfs logfs ri sfp ribackup
	[ -z "$REL_BLOCK" ] || die 2 "$(printf '%s' "$REL_BLOCK" | sed -n 1p) — nothing was written$(printf '%s' "$REL_BLOCK" | sed -n '2,$p' | sed 's/^/; and: /' | tr -d '\n')"
	for n in $(asread_list); do say "$(asread_note "$n") (not compared again)"; done
	IMG_MD5=$(md5sum "$IMAGE" | cut -d' ' -f1)
	pp_facts image1
	say "v$VERSION · Nokia G-010S-A · image0 runs · its backup: verified ($([ -n "$MARK" ] && echo "recorded in the U-Boot settings" || echo "this start"))"
	say "our firmware: $IMAGE ($IMG_SIZE B, md5 $IMG_MD5)"
	say "the plan:"
	[ -n "$MARK" ] || say "  M  record the md5 of the nine verified copies in the U-Boot settings (g010sa_backup), and the boot counter back to 0 (boot_fail)"
	[ -z "$REL_MPS" ] || say "  $(release_plan)"
	say "  W  our firmware into the new image1 (0x800000-0x1000000), over the stock partitions it replaces — image1 (its first 1.25 MiB erased: the new image0's tail), configfs, logfs — each read back; ri, sfp, ribackup stay as they are until our firmware formats its settings area at its first start (from then on all of them exist only in the PC backup)"
	say "  E  the U-Boot settings, one write: select_image (with the boot counter's reset), bootcmd run flash_flash, addmtdparts0/1 7424k/8192k, kernel1_offs 0x800000,${MKS_SET:+ max_kernel_size $MKS_SET,} image0_is_valid 1, image1_is_valid 1, committed_image 1, asc0 3 (the serial console off)"
	say "  then: reboot — our firmware starts from image1; the stock firmware stays in image0 for the way back"
	if [ -z "$MARK" ]; then acc_plan M "The record of the nine verified copies and boot_fail 0, in the boot settings."; fi
	if [ -n "$REL_MPS" ]; then acc_plan U "The stock firmware's logger stopped and its mounts released."; fi
	for _p in $W_PARTS; do acc_plan "W:${_p%%:*}" "$(partw "${_p%%:*}"): its part of Peter-Pon, read back."; done
	acc_plan E "The boot settings, one write: the two-image layout, Peter-Pon in image 1 starts."
	if [ "$PP" = 1 ]; then
		_pf=""; for _p in $W_PARTS; do _pf="$_pf${_pf:+,}$(pp_region "${_p%%:*}" "$(dev_of "${_p%%:*}")" "$(mtd_size "${_p%%:*}")" "Peter-Pon's part of the new image 1")"; done
		_pk=""
		if [ -z "$MARK" ]; then _pk=$(printf 'g010sa_backup %s\nboot_fail 0\n' "$NEWMARK" | pp_kv)
		elif [ "$(getenv boot_fail)" != 0 ]; then _pk=$(echo "boot_fail 0" | pp_kv); fi
		_pk="$_pk${_pk:+,}$(convert_env | pp_kv)"
		_pr=$(pp_wd)
		if [ -n "$REL_MPS" ]; then _pr="$_pr${_pr:+,}$(pp_s "the stock firmware's system logger stopped and $REL_MPS unmounted, until the next start")"; fi
		pp_plan convert "[$_pf]" "[$_pk]" "[$_pr]" 1 "$(getenv ipaddr)" "[$(pp_s "sh $0 restore")]" user reboot
	fi
	if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
	if [ "$DRY" = 1 ]; then say "DRY RUN — nothing was written. To convert: sh $0 convert $IMAGE"; exit 0; fi
	wd_off
	mkdir -p "$DIR"
	GOI=$(val_md5 "$(getenv goi_config)")
	# the boot counter goes back to 0 before any write, with the record (one env write): a power cut between W and E then leaves
	# eight starts on image0 before the boot loader would switch to image1, whatever the counter read when the stick arrived (it
	# counts every start and only Nokia's own firmware resets it)
	if [ -z "$MARK" ]; then
		say "M  recording the verified copies in the U-Boot settings, and the boot counter back to 0"
		pp_step M start
		ACC_STEP="writing the record of the verified copies"; acc_env "$DIR/record.env" g010sa_backup boot_fail
		printf 'g010sa_backup %s\nboot_fail 0\n' "$NEWMARK" > "$DIR/record.env"
		"$FW_SETENV" -s "$DIR/record.env" || die 1 "fw_setenv -s failed — nothing else was written; run it again"
		[ "$(getenv g010sa_backup)" = "$NEWMARK" ] || die 1 "the record did not read back — nothing else was written; run it again"
		[ "$(getenv boot_fail)" = 0 ] || die 1 "the boot counter did not read back 0 — nothing else was written; run it again"
		MARK=$NEWMARK
		acc_done M
	elif [ "$(getenv boot_fail)" != 0 ]; then
		say "M  the boot counter back to 0 (boot_fail)"
		ACC_STEP="resetting the boot counter"; ACC_BF_OLD=$(getenv boot_fail); ACC_CHANGED="${ACC_CHANGED}@BF
"
		"$FW_SETENV" boot_fail 0 || die 1 "fw_setenv boot_fail failed — nothing else was written; run it again"
	fi
	# U: after the record, in this same command — see STOCK_MOUNTS. Nothing of the partitions W writes is mounted after it
	release_do 1 "the conversion's record is written, nothing else was; the stock firmware starts as before. Run the same command again" image1 configfs logfs ri sfp ribackup
	acc_done U
	# W: image1 first (its head = the new image0's tail), then configfs, logfs. Until E the stock firmware still starts from image0 on its own map;
	# a partition it finds unreadable it formats (Nokia's preinit does that to configfs / logfs) — a re-run writes it again
	for p in $W_PARTS; do
		n=${p%%:*}; d=$(dev_of "$n")
		want=$(w_target "$n" | md5of)
		if [ "$(part_md5 "$d")" = "$want" ]; then say "W  $n holds its part of our firmware already"; acc_done "W:$n"; continue; fi
		say "W  writing $n ($d) — do NOT power off"
		pp_step "W:$n" start
		ACC_STEP="writing $(imgw "$n")"; ACC_PART="$(imgw "$n"): being written with its part of Peter-Pon when the run stopped: not read back as written"
		w_target "$n" | mtd write - "$n" >/dev/null 2>&1 || die 1 "mtd write $n failed — the stock firmware still starts; run the same command again"
		[ "$(part_md5 "$d")" = "$want" ] || die 1 "$n does not read back as written ($(flash_note "$n" "$d")) — the stock firmware still starts; run the same command again"
		ACC_PART=""; acc_done "W:$n"; acc_changed "$(imgw "$n"): its part of Peter-Pon written over it ($(mtd_size "$n") bytes), read back"
	done
	say "W  our firmware is in the new image1, read back"
	env_check_live
	# E: ONE transaction makes the converted way of starting and starts our firmware — bootcmd runs the chain to select_image (its
	# counter reset holds only when select_image runs at every start), both slots valid (the select_image reads both flags and
	# starts nothing when both are 0; CIG's counter clears image0_is_valid when it switches away from image0), committed 1
	S="$DIR/convert.env"
	convert_env > "$S"
	say "E  writing the U-Boot settings (one write)"
	ACC_STEP="writing the boot settings"
	pp_step E start
	setenv_script "$S"
	acc_done E
	[ "$(val_md5 "$(getenv goi_config)")" = "$GOI" ] || die 1 "goi_config does not read back unchanged — do NOT reboot; send the maintainer this output"
	env_check_live
	sync
	ACC_END=converted
	cat <<EOF
[$ME] ==================================================================
[$ME] DONE: the flash is laid out like a G-010S-P (image0 7424k, image1 8192k) and our firmware is in image1.
[$ME] Next: reboot — our firmware starts (on the boot loader's address, ipaddr=$(getenv ipaddr)).
[$ME] The stock firmware stays in image0 only for the way back: keep the nine files; sh $0 restore (two stages) puts the
[$ME] stick back byte for byte.
[$ME] ==================================================================
EOF
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- restore
if [ "$CMD" = restore ]; then
	fw_has_script || die 2 "this firmware's fw_setenv has no script mode (-s) — nothing was written"
	if [ -z "$MARK" ]; then say "note: this stick holds no record of a verified backup: the files are checked by their content only"; fi
	# ---- stage 1: from image1 (our firmware) on the converted layout
	if [ "$MAP" = ma ] && [ "$RUN" = 1 ]; then
		[ "$SCHEME" = converted ] || die 2 "the boot loader's image choice is not the conversion's (select_image $SCHEME) — nothing was written. Send the maintainer: fw_printenv select_image"
		f0=$(upload_ok image0); fe=$(upload_ok uboot_env)
		mark_check_file image0 "$f0"; mark_check_file uboot_env "$fe"
		[ "$(hex_at "$f0" 0 4)" = 27051956 ] || die 2 "$f0 does not start with a kernel image: not a copy of image 0 — nothing was written"
		envfile_check "$fe"
		A0=$(file_var "$fe" "$FILE_ACT" addmtdparts0)
		case "$A0" in *"(configfs)"*"(ribackup)"*) ;; *) die 2 "$fe: its addmtdparts0 is not the G-010S-A's map — nothing was written" ;; esac
		env_check_live
		say "stage 1 of 2 (from image1): image0 back from $f0, then the U-Boot settings: committed_image 0, image0_is_valid 1, addmtdparts0 = the stick's original map"
		acc_plan "P:image0" "Image 0: written back from its PC copy, read back."
		acc_plan E "The boot settings, one write: committed_image 0, image0_is_valid 1, Nokia's map."
		restore1_env() { echo "addmtdparts0 $A0"; echo "image0_is_valid 1"; echo "committed_image 0"; }
		pp_plan restore-1 "[$(pp_region image0 "$(dev_of image0)" "$(size_of image0)" "$f0")]" "[$(restore1_env | pp_kv)]" "[]" 0 "" "[]" user reboot
		if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
		if [ "$DRY" = 1 ]; then say "DRY RUN — nothing was written. To run it: sh $0 restore"; exit 0; fi
		mkdir -p "$DIR"
		write_part image0 "$f0"
		S="$DIR/restore1.env"
		restore1_env > "$S"
		say "writing the U-Boot settings (one write)"
		ACC_STEP="writing the boot settings"
		pp_step E start
		setenv_script "$S"
		acc_done E
		env_check_live
		rm -f "$f0"
		sync
		ACC_END=stage1
		say "stage 1 done: the next start runs the original firmware on image0, on its own partitions."
		say "Next: reboot; then upload image1 configfs logfs ri sfp ribackup uboot_env to $DIR and run: sh $0 restore"
		exit 0
	fi
	# ---- stage 2: from image0 on the original map
	if [ "$MAP" = nokia ] && [ "$RUN" = 0 ]; then
		if [ "$SCHEME" != converted ] && [ -z "$MARK" ]; then
			# a re-run after the env pass (a power cut before its end message): the converted settings are gone, so the env
			# pass ran; with every partition equal to its upload the way back is complete (uboot_env equal too, or rewritten
			# once since by the boot loader's own counter at a start, as at every start)
			same=1
			for n in $(exact_of image1 configfs logfs ri sfp ribackup); do     # asread: written before the env pass, changed at every login since
				f="$DIR/$n.bin"
				if [ -f "$f" ] && dd if="$(dev_of "$n")" bs=$BLK 2>/dev/null | cmp -s - "$f"; then :; else same=0; fi
			done
			if [ "$same" = 1 ]; then
				if [ -f "$DIR/uboot_env.bin" ] && dd if="$ENV_DEV" bs=$BLK 2>/dev/null | cmp -s - "$DIR/uboot_env.bin"; then
					say "the flash already equals the backup, byte for byte: the way back is complete"
				else
					say "the partitions already equal the backup and the U-Boot settings are the original ones (the boot loader has started once since and rewrote them, as at every start): the way back is complete"
				fi
				for n in image1 configfs logfs ri sfp ribackup uboot_env; do rm -f "$DIR/$n.bin"; done
				exit 0
			fi
			die 2 "this module is not converted (image choice $SCHEME, no record of a conversion) — nothing to restore, nothing was written"
		fi
		for p in $NOKIA_SIZES; do
			n=${p%%:*}; s=$(printf '%d' "0x${p#*:}")
			[ "$(mtd_size "$n")" = "$s" ] || die 2 "the partition $n is not the size of the G-010S-A's — nothing was written"
		done
		PARTS="image1 configfs logfs ri sfp ribackup"
		for n in $PARTS uboot_env; do f=$(upload_ok "$n"); mark_check_file "$n" "$f"; done
		fe=$DIR/uboot_env.bin
		envfile_check "$fe"
		REL_NEED="$0 /etc/fw_env.config $FW_SETENV $FW_PRINTENV $(command -v mtd)"
		release_scan $PARTS uboot_env
		[ -z "$REL_BLOCK" ] || die 2 "$(printf '%s' "$REL_BLOCK" | sed -n 1p) — nothing was written$(printf '%s' "$REL_BLOCK" | sed -n '2,$p' | sed 's/^/; and: /' | tr -d '\n')"
		env_check_live
		say "stage 2 of 2 (from image0): $PARTS back from $DIR, then the U-Boot settings LAST (the backup's 512 KiB, copy 0 then copy 1)"
		[ -z "$REL_MPS" ] || say "$(release_plan)"
		if [ -n "$REL_MPS" ]; then acc_plan U "The stock firmware's logger stopped and its mounts released."; fi
		for _n in $PARTS; do acc_plan "P:$_n" "$(partw "$_n"): written back from its PC copy, read back."; done
		acc_plan ENV "Partition uboot_env: the backup's copy written back (512 KiB), read back."
		if [ "$PP" = 1 ]; then
			# each partition and then uboot_env are written where they differ from their copy (said as each is reached);
			# before the env pass, two or three throw-away writes of g010sa_restore make both settings copies start image0
			_pf=""; for _n in $PARTS; do _pf="$_pf$(pp_region "$_n" "$(dev_of "$_n")" "$(size_of "$_n")" "$DIR/$_n.bin"),"; done
			_pf="$_pf$(pp_region uboot_env "$ENV_DEV" "$(size_of uboot_env)" "$fe")"
			_pr=$(pp_wd)
			if [ -n "$REL_MPS" ]; then _pr="$_pr${_pr:+,}$(pp_s "the stock firmware's system logger stopped and $REL_MPS unmounted, until the next start")"; fi
			pp_plan restore-2 "[$_pf]" "[$(printf 'g010sa_restore 1\ng010sa_restore 2\n' | pp_kv)]" "[$_pr]" 0 "" "[]" user reboot
		fi
		if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
		if [ "$DRY" = 1 ]; then say "DRY RUN — nothing was written. To run it: sh $0 restore"; exit 0; fi
		wd_off
		release_do 2 "nothing was written; run the same command again" $PARTS uboot_env
		acc_done U
		for n in $PARTS; do write_part "$n" "$DIR/$n.bin"; done
		if dd if="$ENV_DEV" bs=$BLK 2>/dev/null | cmp -s - "$fe"; then
			say "  uboot_env: already equal to the copy"
			acc_done ENV
		else
			# both copies first become an env that starts image0 (the copy U-Boot falls back to while the other is written)
			say "  preparing the U-Boot settings: both copies made to start image0"
			pp_step ENV start
			ACC_STEP="preparing the boot settings"; acc_env "$DIR/restore2.env" g010sa_restore
			"$FW_SETENV" g010sa_restore 1 || die 1 "fw_setenv failed — run the same command again"
			"$FW_SETENV" g010sa_restore 2 || die 1 "fw_setenv failed — run the same command again"
			env_check_live
			if [ "$ENV_ACT" != "$FILE_ACT" ]; then
				"$FW_SETENV" g010sa_restore 3 || die 1 "fw_setenv failed — run the same command again"
				env_check_live
			fi
			[ "$ENV_ACT" = "$FILE_ACT" ] || die 1 "the U-Boot settings' active copy is not where the backup has it — run the same command again"
			say "  writing uboot_env back from $fe — do NOT power off"
			ACC_STEP="writing uboot_env back"; ACC_PART="uboot_env: being written back when the run stopped: not read back equal to the copy"
			mtd write "$fe" uboot_env >/dev/null 2>&1 || die 1 "mtd write uboot_env failed — the module starts image 0; run the same command again"
			dd if="$ENV_DEV" bs=$BLK 2>/dev/null | cmp -s - "$fe" || die 1 "uboot_env does not read back equal to the copy — the module starts image 0; run the same command again"
			say "  uboot_env written and read back equal"
			ACC_PART=""; acc_done ENV; acc_changed "uboot_env: the backup's copy written back (512 KiB, both settings copies), read back equal"
		fi
		for n in $PARTS uboot_env; do rm -f "$DIR/$n.bin"; done
		sync
		ACC_END=stage2
		cat <<EOF
[$ME] ==================================================================
[$ME] DONE: the flash is back to the backup, byte for byte (image0 until its firmware next saves a setting).
[$ME] The boot loader adds one to its boot counter at every start, as it always did. Reboot when ready.
[$ME] ==================================================================
EOF
		exit 0
	fi
	if [ "$MAP" = ma ] && [ "$RUN" = 0 ]; then die 2 "this start runs image 0 on the converted layout; stage 1 runs from image 1. Start image 1 first: fw_setenv committed_image 1 ; reboot — nothing was written"; fi
	die 2 "a state this tool does not restore from (layout $MAP, image ${RUN:-?}, image choice $SCHEME) — nothing was written. Send the maintainer: sh $0 status ; cat /proc/mtd"
fi
