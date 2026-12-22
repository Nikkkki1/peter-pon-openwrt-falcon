#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# pmg3000.sh (v5) — EXPERIMENTAL: the
# reversible conversion of a Zyxel PMG3000-D20B (a T&W FALC ON GPON SFP, 8 MiB flash) to OUR firmware — the same
# …-erofs-sysupgrade.bin every stick gets — in one slot, and the way back to the module's original flash, byte for byte, from a
# backup the owner keeps on a PC. Run ON the module, as root:
#
#     sh /tmp/pmg3000.sh status | backup | read NAME | verify-backup [NAME…] | convert IMAGE | restore | recovery  [--dry-run]
#                                                                                                       [--machine]
#
# Tested off the board on a simulated module (its flash, its env, a model of T&W's U-Boot and of the two firmwares'
# dependencies): both directions end to end, a power cut at every flash write, the guide's recovery at the prompt, the
# refusals.
#
# THE MODULE:
#   Boot 384k · Env 64k (ONE copy — a power cut during a write of it loses it, and the boot loader then SAVES its built-in
#   settings) · ImageA 3648k at 0x70000 · ImageB 3648k at 0x400000 · Config 384k (JFFS2) · SECTION_EGIS 64k (the last block).
#   bootcmd = tw_boot, a command inside the boot loader: it reads active_image (A / B), checks the slot's 512-byte T&W header and
#   the CRC of the image behind it, and on a failure flips active_image, saves the env and tries the other slot; both bad = the
#   boot loader's prompt (serial console). It hands the kernel the vendor's partition names, always. SECTION_EGIS holds the
#   unit's laser calibration (a tar.gz), its factory identity and its MAC; the boot loader reads it at EVERY start and REWRITES
#   the block with built-in defaults when its CRC fails — so that block stays what it is, on any firmware.
# THE TARGET: Boot · Env · linux 7680k at 0x70000 (our image as it is: kernel, root file system, settings) · SECTION_EGIS. tw_boot
#   cannot start our image (it has no T&W header, and tw_boot names the vendor's partitions), so the env gets a boot chain made
#   of the boot loader's own commands — the Lantiq chain boot_image0 its built-in settings already carry, unused — with our map:
#     bootcmd=run boot_image0
#     boot_image0=run kernel0_from_sf flashargs addmtdparts0 addmisc && bootm ${ram_addr}
#     kernel0_from_sf=sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}
#     kernel0_offs=0x70000 · max_kernel_size=<the kernel + 10 %, the rule sysupgrade keeps> · ram_addr=80F00000 · machtype=SFP
#     flashargs=setenv bootargs rootfstype=squashfs,jffs2
#     addmtdparts0=setenv mtdparts mtdparts=sflash:384k(uboot)ro,64k(uboot_env),7680k(linux),64k(SECTION_EGIS)ro
#     addmisc=setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype} ignore_loglevel vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M ${mtdparts}
#     ethaddr=<the MAC in SECTION_EGIS: the one tw_boot hands the vendor firmware>
#   No console= and no ip= (tw_boot passes neither: the console stays as the board has it, our firmware answers on 192.168.1.1).
#   ⚠ A LOST env (a power cut while anything writes it) brings back the boot loader's built-in settings: tw_boot, which finds no
#   image it starts — the module stops at the boot loader's PROMPT. `recovery` prints what to type there.
#   The laser calibration is NOT converted: our firmware reads it from SECTION_EGIS at every start.
#
# WHAT IT DOES
#   backup         read only: what this module holds (partition, offset, size, md5) and the PC commands that copy each one.
#   read NAME      the partition's raw bytes to stdout; the md5 of exactly the bytes sent to stderr and $DIR/read.NAME.
#   verify-backup  each $DIR/NAME.bin uploaded BACK from the PC is compared with the flash; convert refuses until all six match
#                  (config, which the vendor firmware rewrites while it runs, is accepted as the copy `read` sent in this start).
#   convert IMAGE  from the vendor firmware; IMAGE = our …-erofs-sysupgrade.bin, copied to /tmp. After every check:
#                  M  ONE write of the Env block: the md5 of the six verified copies (pmg3000_backup). Nothing else changes.
#                  W1 the part of our image that lies in the slot the vendor firmware is NOT running from — the running firmware
#                     and its slot stay intact: a power cut here starts it again.
#                  W2 from RAM (the vendor firmware stopped, its file systems unmounted, this tool running from a copy of its
#                     programs in memory): first the quiet period — QUIET seconds in that state with nothing written, so that
#                     a reset it brings (a watchdog nobody feeds) starts the vendor firmware untouched; then the rest of our
#                     image over the slot the vendor firmware ran from; the whole image read back.
#                  W3 LAST, from RAM: ONE write of the Env block: the boot chain, read back. Then restart: ours starts.
#                  ⚠ from the first block of W2 to the end of W3 (about 50 blocks) no image the boot loader starts exists: a
#                    power cut there leaves the module at the boot loader's PROMPT (never our kernel on a half-written root:
#                    the chain is written only after the whole image read back). The guide has the serial recovery.
#   restore        from our firmware: the way back, from RAM — the same quiet period, then Config, the Env block (the backup's: tw_boot again), ImageB (its
#                  first block last: from then on the vendor firmware starts), ImageA (its first block last); then restart. The
#                  same rule while ImageB is written. From the vendor firmware (after an interrupted way back, or to
#                  undo a convert): ImageA, ImageB and the Env block are written where they still differ from the backup (never
#                  the slot it runs from; never Config, which the way back writes before that firmware starts and which it then
#                  writes itself).
#   recovery       read only: the lines that start our firmware again from the boot loader's prompt when the settings are lost
#                  later (this module's MAC and kernel size in them); on our firmware only. Typed while our image is not whole
#                  on the flash they start a half image, so nothing prints them while the vendor firmware runs (a power cut
#                  inside W3 itself: the guide's recovery of the vendor firmware; status then names the next step).
#
# THE INVARIANTS  · Boot and SECTION_EGIS are never written. · No write before every refusal check has passed; --dry-run runs
#                   every check and prints the plan. · Every write is read back.
# SHELL: busybox ash 1.19+ (the vendor's V1.00 / V2.50) and ours, under `set -eu`; every function and loop body ends in a
#   command that succeeds; programs: mtd (plain `write` / `erase` by partition name on the vendor firmware; `-p` only on ours)
#   and busybox's dd md5sum cmp hexdump awk tr sed cut grep wc cat rm mkdir sync mkfifo tee mv cp ln gzip gunzip tar sleep mount
#   umount pivot_root kill reboot (the RAM stage is detached by the shell itself: neither vendor firmware has setsid
#   on its PATH). No fw_setenv, no fw_printenv: the Env block is read and written as a whole (its CRC
#   checked here).
# EXIT  0 done (or nothing to do) · 1 a write or a read-back failed (the message says the state) · 2 refused, nothing written ·
#       3 usage · 129 / 130 / 143 stopped by a signal (HUP / INT / TERM; the closing account says where)
# MACHINE RECORDS (--machine; the RAM stage, which reports on the serial console and in its log, prints none) — the contract a
#   PC program is written against. Every human line stays exactly as it is; the run ALSO prints, one per line, "@pp " followed
#   by one JSON object (strings escape backslash, double quote and every control character; no record holds an identity value:
#   no serial, password, LOID, MAC or calibration — ethaddr is named, its value never), on stdout — and on stderr for read,
#   whose stdout is the partition's bytes. Without --machine none prints.
#   type     when                                   fields
#   facts    once, after the read-only checks      script, version, command, board (null: not a PMG3000-D20B), boot_loader,
#            (absent when refused before them,      boot_build, firmware (stock · ours · other), phase, running_slot {id A ·
#            and for read)                          B, name ImageA · ImageB} or null (our firmware runs), target, image
#                                                   {path, bytes, md5, kernel_span} or null, env_ok, record, memory, ours,
#                                                   release, experimental (true), experimental_text (the sentence),
#                                                   backup {required (how many verified copies convert needs), verified
#                                                   [partitions verified this start], complete (convert has its copies:
#                                                   all verified, or the record)}, boot_env {name: value}
#   backup   backup, after its lines               required, partitions [{name, dev, offset, bytes, md5, keep exact ·
#                                                   as_read}] in flash order (name: the file's, NAME.bin; keep: how
#                                                   verify-backup and convert compare the copy, as the lines say), upload
#                                                   (the folder verify-backup reads NAME.bin from), crc32 [imageb] (the
#                                                   names whose CRC32 the PC adds to manifest.txt as "NAME.bin CRC32
#                                                   xxxxxxxx", as the lines ask: the serial recovery needs it)
#   read     read, after the bytes (on stderr)     name, dev, bytes, md5 (of the bytes sent, the md5 its last line says)
#   plan     once, before the first write, and     mode (convert · restore · restore-finish), dry_run, steps [{id, text,
#            in a dry run                           done}] in order (the ids of the step records; done: the run will find
#                                                   the step done and skip it), flash [{region, dev, bytes, by, from}] in
#                                                   order (by: mtd here, or the RAM stage after the hand-over),
#                                                   boot_settings [{key, now, to}] in order (ethaddr: now and to null),
#                                                   runtime [], next_boot {id ours · vendor, name Peter-Pon · the vendor
#                                                   firmware}, restart (script: the RAM stage restarts the module),
#                                                   restart_command (null), address, undo [commands]
#   step     at the start and the end of a stage   id (a plan step's id: M · W1 · W23 · R), state (start · done · failed);
#                                                   W23 and R have no done here: the RAM stage takes over; a stage found
#                                                   done already has no start
#   refused  when it refuses                        code (2 refused · 3 usage), reason (the sentence), command (the one
#                                                   command the sentence names, or null)
#   end      last                                   rc, outcome (done · dry · refused · stopped; verified for a
#                                                   verify-backup whose copies all matched; null for status, backup, read
#                                                   that end well: no account), heading, changed [lines], not_done [lines],
#                                                   now, next, back (the way back, or null), error, handed_to (the RAM
#                                                   stage's job, when it took over), verified [the partitions this run
#                                                   verified, in order]

set -eu
PATH=/usr/sbin:/usr/bin:/sbin:/bin:/usr/libexec/omci-ng:/opt/lantiq/bin:/usr/local/bin:$PATH
export PATH

ME=pmg3000
VERSION=5
# what the machine records say of this tool's state (the guide's own words)
EXPERIMENTAL_TEXT="EXPERIMENTAL. Peter-Pon runs on real modules in this single-image layout; the conversion steps are tested on a simulated module only. Before you start, connect a serial adapter (3.3 V TTL, 115200 8N1) to the module's UART pins and have a terminal program that can send a file with YMODEM: it is the only way back from a power cut at the wrong moment."
DIR=/tmp/pmg3000
BLK=65536
BB=/bin/busybox
case "$0" in /*) SELF=$0 ;; *) SELF=$(pwd)/$0 ;; esac
NAMES="boot env imagea imageb config egis"
# the vendor's map (DATA): the name in /proc/mtd, size in hex as /proc/mtd prints it
TW_SIZES="Boot:00060000 Env:00010000 ImageA:00390000 ImageB:00390000 Config:00060000 SECTION_EGIS:00010000"
OUR_SIZES="uboot:00060000 uboot_env:00010000 linux:00780000 SECTION_EGIS:00010000"
# the map the chain hands our kernel: the names our firmware reads partitions by (linux: the kernel / root split; uboot_env: the
# settings, one 64 KiB copy; uboot: which board this is; SECTION_EGIS: the laser calibration), the two never-written ones ro
OUR_MTDPARTS="mtdparts=sflash:384k(uboot)ro,64k(uboot_env),7680k(linux),64k(SECTION_EGIS)ro"
# how each partition is backed up: exact = the copy must equal the flash when verified and when convert runs; asread = the
# vendor firmware writes it while it runs (Config: its settings and logs), so it is backed up as it was at the moment of reading
PART_KEEP="boot:exact env:exact imagea:exact imageb:exact config:asread egis:exact"
SLOT_BLOCKS=57                # ImageA / ImageB: 0x390000
LINUX_BLOCKS=120              # our slot: ImageA + ImageB + Config
OVERLAY_MIN=5                 # erase blocks of settings our firmware needs after the image
TW_VER="U-Boot 2011.12-lantiq-gpon-1.2.16"
# the boot loader builds whose start-up this tool was written against (md5 of the whole 384 KiB Boot partition : release)
BOOT_KNOWN="a040a841999efafe44391f704edbc3c8:svn24575 073455446a6d5f611cb083897f596c2a:gDCC7715"
CHAIN_NAMES="bootcmd boot_image0 kernel0_from_sf kernel0_offs max_kernel_size ram_addr flashargs addmtdparts0 addmisc machtype ethaddr"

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
# Every run ends with ONE block, after every other message, saying what THIS run did: the outcome; each change in the order made
# (as it was -> as it is, read back); the planned steps not reached; the state the module is left in, from what was read back;
# what comes next and the one way back. A change is recorded when its step completed and was checked (this shell's variables).
# The EXIT trap prints it (a refusal, a failure, set -e, a signal), on stdout after rc 0, else stderr. The commands that never
# write and that the PC helper runs print it only when they fail: `read` (its stdout is the partition's bytes), `verify-backup`
# and `status` (their own lines already say what they found). The RAM stage (__stage2 / __stage3) prints it through note() — its log and the
# serial console — and, since it ends in a restart that never returns, from the one place every restart passes: restart_now
# itself, whose first statement prints it. A command that hands the rest to the RAM stage says so: it cannot see that stage's
# end.
ACC_CHANGED=""        # one line per change, in order
ACC_PLAN=""           # KEY|text per planned step, in order — "Not done" lists the ones not marked done
ACC_OK=" "            # the planned steps done
ACC_STEP=""           # the step running now (named in a STOPPED heading)
ACC_SIG=""            # the signal that ended the run
ACC_SHOWN=0
ACC_DRY=0             # 1 when the run ended at its dry-run line
ACC_PART=""           # the write running when the run stopped (its account line), empty once read back
ACC_HANDED=""         # the job handed to the RAM stage: convert · restore · finish
ACC_RC=1              # the RAM stage: the outcome its restart reports (0 once its job is done)
ACC_VBAD=""           # verify-backup: the copies that did not match
ACC_W1=""             # convert: "had" when the slot already held our firmware's first part
acc_changed() { ACC_CHANGED="${ACC_CHANGED}  $1
"; }
acc_plan() { ACC_PLAN="${ACC_PLAN}$1|$2
"; }
acc_done() { ACC_OK="$ACC_OK$1 "; case "
$ACC_PLAN" in *"
$1|"*) pp_step "$1" done ;; esac; }
acc_line() {
	case "$CMD" in __stage2|__stage3) note "$*" ;; *) if [ "$ACC_FD" = 2 ]; then echo "[$ME] $*" >&2; else echo "[$ME] $*"; fi ;; esac
	pp_acc "$*"
}
acc_print() { # RC
	[ "$ACC_SHOWN" = 0 ] || return 0
	ACC_SHOWN=1
	case "$CMD:$1" in read:0|verify-backup:0|status:0) pp_end "$1"; return 0 ;; esac
	ACC_FD=1; if [ "$1" != 0 ] || [ "$CMD" = read ]; then ACC_FD=2; fi
	_ch=$ACC_CHANGED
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
		done) if [ -n "$ACC_VBAD" ]; then acc_line "done, but these copies did not match:$ACC_VBAD"
			elif [ -n "$ACC_HANDED" ]; then acc_line "done: this command's part; the rest runs by itself from memory (its end is not seen here)"
			else acc_line "done"; fi ;;
		dry) acc_line "dry run: nothing was changed" ;;
		refused) acc_line "nothing was changed: the conversion was refused" ;;
		*) if [ -n "$ACC_SIG" ]; then acc_line "Stopped part-way: $ACC_SIG${ACC_STEP:+ while $ACC_STEP}"
			else acc_line "Stopped part-way${ACC_STEP:+ while $ACC_STEP}"; fi ;;
	esac
	if [ -z "$_ch" ]; then
		case "$CMD" in status|backup|recovery) acc_line "Changed: nothing (this command only reads)" ;; *) acc_line "Changed: nothing" ;; esac
	else acc_line "Changed:"; printf '%s' "$_ch" | while IFS= read -r _l; do acc_line "$_l"; done; fi
	if [ "$ACC_KIND" = stopped ]; then
		_todo=$(printf '%s' "$ACC_PLAN" | while IFS='|' read -r _k _t; do case "$ACC_OK" in *" $_k "*) ;; *) echo "  $_t" ;; esac; done)
		if [ -n "$_todo" ]; then acc_line "Not done:"; printf '%s\n' "$_todo" | while IFS= read -r _l; do acc_line "$_l"; done; fi
	fi
	acc_state "$1"
	pp_end "$1"
	return 0
}
# acc_envnow: one line on the boot loader settings block as it reads NOW (a read of the flash; its checksum)
acc_envnow() {
	if [ -n "$ENV_DEV" ] && env_load "$ENV_DEV" "$DIR/.acc_env" 2>/dev/null; then      # (its tr | awk may say "broken pipe")
		if [ "$(env_of "$DIR/.acc_env" bootcmd)" = tw_boot ]; then echo "the boot settings read back valid: tw_boot starts the vendor firmware as before."
		else echo "the boot settings read back valid (bootcmd '$(env_of "$DIR/.acc_env" bootcmd)')."; fi
	else echo "the boot settings do NOT read back valid: the boot loader puts its built-in ones at the next start."; fi
	rm -f "$DIR/.acc_env"
	return 0
}
acc_state() { # RC
	_c=$CMD; if [ "$ACC_KIND" = refused ]; then _c=refused; fi
	case "$_c" in
	refused|status|backup|read|recovery)
		acc_line "Now: as before this run: nothing on the flash was written."
		case "$_c" in
			status) acc_line "Next: nothing restarts. The status names the next step." ;;
			backup) acc_line "Next: nothing restarts. Copy each partition to the PC with the commands the backup printed." ;;
			recovery) acc_line "Next: nothing restarts. Keep these lines with the backup." ;;
			*) acc_line "Next: nothing restarts. What to do is said with the refusal." ;;
		esac ;;
	verify-backup)
		acc_line "Now: the flash is untouched; a verified copy counts for this start only (memory)."
		acc_line "Next: nothing restarts. The check says what is still to verify, or that convert can run." ;;
	convert|restore)
		if [ "$ACC_KIND" = dry ]; then
			acc_line "Now: as before this run: nothing on the flash was written; $(boot_desc) runs."
			acc_line "Next: nothing restarts. To run it, the same command without --dry-run."
		elif [ "$ACC_KIND:$ACC_HANDED" = done:convert ]; then
			acc_line "Now: the rest goes on by itself from memory: the vendor firmware is stopped,"
			acc_line "  the rest of Peter-Pon goes over Image$RUN, then the boot chain; then the module"
			acc_line "  restarts by itself. This command does not see their end. From the first block of"
			acc_line "  that write to the end of the boot chain, a power cut leaves no firmware the boot loader starts."
			acc_line "Next: do NOT power it off; the serial console shows the progress. Afterwards Peter-Pon"
			acc_line "  answers on 192.168.1.1 (GPON > About shows the revision). The way back,"
			acc_line "  later, with the six files: sh $SELF restore"; PP_BACK="sh $SELF restore"
		elif [ "$ACC_KIND" = done ] && [ -n "$ACC_HANDED" ]; then
			acc_line "Now: the way back goes on by itself from memory (${PLAN:-Config, settings, ImageB, ImageA});"
			acc_line "  then the module restarts into the vendor firmware by itself. This"
			acc_line "  command does not see its end."
			acc_line "Next: do NOT power it off. Afterwards, from the vendor firmware, run the same command"
			acc_line "  once more: it ends with \"the way back is complete\"."
		elif [ "$ACC_KIND" = done ]; then
			acc_line "Now: $(boot_desc) runs;"
			acc_line "  $(acc_envnow)"
			acc_line "Next: nothing restarts. There is nothing to go back from."
		else
			acc_line "Now: $(boot_desc) still runs, from an image this run did not write;"
			acc_line "  $(acc_envnow)"
			acc_line "Next: nothing restarts by itself. Safest next step: run the same command again before"
			acc_line "  any restart; if it stops at the same step again, send this output."
		fi ;;
	__stage2)
		acc_line "Now: nothing was written in this step: the module restarts into the firmware it was running."
		acc_line "Next: it restarts by itself now. Send this output; then run the same command again." ;;
	__stage3)
		case "$ACC_KIND:$JOB" in
			done:convert)
				acc_line "Now: Peter-Pon and its boot chain are on the flash, read back: it restarts into it."
				acc_line "Next: it restarts by itself now; Peter-Pon then answers on 192.168.1.1." ;;
			done:*)
				if [ -n "${ACC_AFAIL:-}" ]; then acc_line "Now: ImageB holds the vendor firmware again and starts; ImageA did not read back."
				else acc_line "Now: the vendor firmware is back from the backup: the module restarts into it."; fi
				acc_line "Next: it restarts by itself now; then, from the vendor firmware, run restore once more." ;;
			*)
				if [ "${ACC_SAFE:-0}" = 1 ]; then
					acc_line "Now: nothing of the firmware was touched in this step: the module restarts into Peter-Pon."
					acc_line "Next: it restarts by itself now; then run restore again."
				elif [ "${ACC_WIN:-0}" != 1 ]; then
					acc_line "Now: nothing was written in this step: the firmware it was running is whole and starts again."
					acc_line "Next: it restarts by itself now; then run the same command again; send this log."
				else
					acc_line "Now: NO firmware the boot loader starts: after a restart it stops at its prompt."
					acc_line "Next: with a serial console, do not power it off: send this log; then the guide's serial"
					acc_line "  recovery (imageb.bin) brings the vendor firmware back."
				fi ;;
		esac ;;
	esac
	return 0
}
# acc_chain OLD NEW: the boot chain's variables as they were -> as they are (W3, read back whole); ethaddr by what it is, never
# its value (a MAC); a long command by what it is
acc_chain() {
	for _v in $CHAIN_NAMES; do
		_o=$(env_of "$1" "$_v"); _n=$(env_of "$2" "$_v")
		if [ "$_o" = "$_n" ]; then continue; fi
		if [ "$_v" = ethaddr ]; then acc_changed "boot setting ethaddr: set to the module's own address (from its factory record)"; continue; fi
		_os=${_o:-<unset>}; if [ "${#_o}" -gt 30 ]; then _os="its earlier command"; fi
		_ns=$_n; if [ "${#_n}" -gt 30 ]; then _ns="the boot chain's command"; fi
		acc_changed "boot setting $_v: $_os -> $_ns (read back)"
	done
	return 0
}
# (a RAM stage that holds the job and ends before its first write into the firmware it stopped restarts the module: that
# firmware is whole and starts again; one that wrote there stays as it is — the account says the prompt follows a restart)
acc_exit() {
	_acc_rc=$?; set +e; acc_print "$_acc_rc"
	if [ "${STAGE_OWN:-0}" = 1 ] && [ "${ACC_WIN:-0}" != 1 ] && [ -z "${RESTARTED:-}" ]; then restart_now; fi
	exit "$_acc_rc"
}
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
$ME v$VERSION (EXPERIMENTAL) — put our firmware on a Zyxel PMG3000-D20B, and go back. Run ON the module, as root:
  sh $0 status                what this module is and the next step (reads only)
  sh $0 backup                the commands that copy every partition to a PC (reads only)
  sh $0 read NAME             one partition's bytes to stdout, for the PC
  sh $0 verify-backup [NAME]  compare the copies uploaded back to $DIR/NAME.bin with the flash
  sh $0 convert /tmp/FIRMWARE the conversion: our firmware written over the vendor's two slots, then its boot settings
  sh $0 restore               the way back, from the six files uploaded to $DIR
  sh $0 recovery             on our firmware: what to type at the boot loader's prompt if its settings are ever lost (reads only)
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
case "$CMD" in status|backup|read|verify-backup|convert|restore|recovery|__stage2|__stage3) ;; "") usage 3 ;; *) die 3 "unknown command '$CMD' (try: sh $0 --help)" "sh $0 --help" ;; esac
case "$CMD" in __stage2|__stage3) if [ "$PP" = 1 ]; then PP=0; exec 3>&-; fi ;; esac      # the RAM stage prints no record
if [ "$CMD" = read ] && [ "$PP" = 1 ]; then exec 3>&2; fi      # read's stdout is the partition's bytes: its records go to stderr
if [ "$CMD" = __stage3 ]; then STAGE_OWN=1; fi      # (stage 2 holds the job once it took it: the hand-over below)

# ---------------------------------------------------------------------------------------------------------------- tools
APPLETS="dd md5sum cmp hexdump awk tr sed cut grep wc cat rm mkdir sync mkfifo tee mv cp ln gzip gunzip tar sleep chmod dirname"
for t in mtd $APPLETS; do
	command -v "$t" >/dev/null 2>&1 || die 2 "the program '$t' is not on this firmware — nothing was written. Send the maintainer: busybox --list"
done
if [ "$CMD" != __stage3 ] && command -v id >/dev/null 2>&1; then [ "$(id -u)" = 0 ] || die 2 "run it as root — nothing was written"; fi
for n in $NAMES; do
	case " $PART_KEEP " in *" $n:exact "*|*" $n:asread "*) ;; *) die 2 "this tool has no backup rule for the partition $n — nothing was written" ;; esac
done
mkdir -p "$DIR"

mtd_line() { sed -n "s/^\(mtd[0-9]*\): \([0-9a-fA-F]*\) [0-9a-fA-F]* \"$1\"\$/\1 \2/p" /proc/mtd; }
mtd_dev() { _l=$(mtd_line "$1"); if [ -n "$_l" ]; then echo "/dev/${_l%% *}"; fi; return 0; }
mtd_size() { _l=$(mtd_line "$1"); if [ -n "$_l" ]; then printf '%d' "0x${_l#* }"; fi; return 0; }
hex_at() { hexdump -v -s "$2" -n "$3" -e '1/1 "%02x"' "$1"; }
# rev4 HEX8: the four bytes in the opposite order (a little-endian field read as a number, or back)
rev4() { _x=$1; _a=${_x%??????}; _b=${_x#??}; _b=${_b%????}; _c=${_x#????}; _c=${_c%??}; _d=${_x#??????}; echo "$_d$_c$_b$_a"; }
le4() { _x=$(hex_at "$1" "$2" 4); if [ "${#_x}" = 8 ]; then printf '%d' "0x$(rev4 "$_x")"; fi; return 0; }
be4() { _x=$(hex_at "$1" "$2" 4); if [ "${#_x}" = 8 ]; then printf '%d' "0x$_x"; fi; return 0; }
# crc32_stdin: the CRC32 of stdin as 8 hex digits — the last-but-one word of gzip's trailer (little-endian there)
crc32_stdin() {
	gzip -c > "$DIR/.z"
	_n=$(wc -c < "$DIR/.z" | sed 's/[^0-9]//g')
	_x=$(hex_at "$DIR/.z" $(( _n - 8 )) 4)
	rm -f "$DIR/.z"
	rev4 "$_x"
}
crc32_file() { crc32_stdin < "$1"; }
ff_blocks() { dd if=/dev/zero bs="$1" count="$2" 2>/dev/null | tr '\000' '\377'; }
fsize() { wc -c < "$1" | sed 's/[^0-9]//g'; }
part_md5() { dd if="$1" bs=$BLK 2>/dev/null | md5of; }
range_md5() { dd if="$1" bs=$BLK skip="$2" count="$3" 2>/dev/null | md5of; }
# byte NUM: one byte to stdout (octal escape: every printf has it)
byte() { printf "\\$(printf '%03o' "$1")"; }
unsteady() { # DEV: the byte offsets (up to 8) where two reads of DEV differ — a weak flash cell is named, never retried away
	dd if="$1" bs=$BLK 2>/dev/null > "$DIR/.read1"
	dd if="$1" bs=$BLK 2>/dev/null | cmp -l "$DIR/.read1" - 2>/dev/null | sed -n 1,8p | while read -r _a _b _c; do printf '0x%x (%s/%s) ' $(( _a - 1 )) "$_b" "$_c"; done
	rm -f "$DIR/.read1"
	return 0
}
flash_note() { # NAME DEV
	_u=$(unsteady "$2")
	if [ -n "$_u" ]; then echo "the flash of $1 reads differently from one read to the next at offset(s) $_u— a weak memory cell; that is the flash, not the copy: send this output"; else echo "two reads of $1 agree"; fi
	return 0
}

# ---------------------------------------------------------------------------------------------------------------- the formats
# tw_check SRC: the boot loader's two checks on a vendor slot (a file or a device). 0 = tw_boot would start it; 1 = the header's
# CRC fails; 2 = the image's CRC (or its length) fails
tw_check() {
	TW_LEN=0
	dd if="$1" bs=512 count=1 2>/dev/null > "$DIR/.hdr"
	[ "$(fsize "$DIR/.hdr")" = 512 ] || return 1
	_stored=$(rev4 "$(hex_at "$DIR/.hdr" 32 4)")
	_c=$({ dd if="$DIR/.hdr" bs=1 count=32; dd if=/dev/zero bs=1 count=4; dd if="$DIR/.hdr" bs=1 skip=36 count=476; } 2>/dev/null | crc32_stdin)
	[ "$_c" = "$_stored" ] || { rm -f "$DIR/.hdr"; return 1; }
	TW_LEN=$(le4 "$DIR/.hdr" 0); _icrc=$(rev4 "$(hex_at "$DIR/.hdr" 28 4)")
	rm -f "$DIR/.hdr"
	[ "$TW_LEN" -ge 1024 ] && [ "$TW_LEN" -le $(( SLOT_BLOCKS * BLK )) ] && [ $(( TW_LEN % 512 )) = 0 ] || return 2
	_c=$(dd if="$1" bs=512 skip=1 count=$(( TW_LEN / 512 - 1 )) 2>/dev/null | crc32_stdin)
	[ "$_c" = "$_icrc" ] || return 2
	return 0
}
# img_check IMAGE: our ordinary sysupgrade image (falcon.mk Device/huawei_ma5671a: a uImage named "Peter-Pon …" padded to whole
# 64 KiB blocks, the EROFS root file system at its span, fwtool's trailer) whose kernel bootm will accept: the uImage's header and
# data CRC. 0 = so, and IMG_SIZE IMG_BLOCKS SPAN A_N B_N C_N are set; 1 = not, IMG_WHY says why
img_check() {
	IMG_WHY=""
	IMG_SIZE=$(fsize "$1")
	if [ "$IMG_SIZE" -le 131072 ]; then IMG_WHY="it is not a firmware image (too small)"; return 1; fi
	if [ "$(hex_at "$1" 0 4)" != 27051956 ]; then
		if tw_check "$1"; then IMG_WHY="it is a Zyxel (T&W) firmware image, not ours"; else IMG_WHY="it does not start with a kernel (no uImage)"; fi
		return 1
	fi
	_nm=$(dd if="$1" bs=32 skip=1 count=1 2>/dev/null | tr -d '\000')
	case "$_nm" in "Peter-Pon "*) ;; *) IMG_WHY="its kernel is not ours (it is named '$_nm')"; return 1 ;; esac
	SPAN=$(( 64 + $(be4 "$1" 12) ))
	if [ $(( SPAN % BLK )) != 0 ] || [ "$SPAN" -ge "$IMG_SIZE" ]; then IMG_WHY="its root file system does not start on a block after its kernel"; return 1; fi
	_c=$({ dd if="$1" bs=4 count=1; dd if=/dev/zero bs=4 count=1; dd if="$1" bs=8 skip=1 count=7; } 2>/dev/null | crc32_stdin)
	if [ "$_c" != "$(hex_at "$1" 4 4)" ]; then IMG_WHY="the kernel's header checksum fails (a damaged copy: copy it again)"; return 1; fi
	_c=$({ dd if="$1" bs=64 skip=1 count=1023; dd if="$1" bs=$BLK skip=1 count=$(( SPAN / BLK - 1 )); } 2>/dev/null | crc32_stdin)
	if [ "$_c" != "$(hex_at "$1" 24 4)" ]; then IMG_WHY="the kernel's checksum fails (a damaged copy: copy it again)"; return 1; fi
	if [ "$(hex_at "$1" $(( SPAN + 1024 )) 4)" != e2e1f5e0 ]; then IMG_WHY="it has no EROFS root file system after its kernel"; return 1; fi
	if [ "$(dd if="$1" bs=1 skip=$(( IMG_SIZE - 16 )) count=4 2>/dev/null)" != FWx0 ]; then IMG_WHY="it has no sysupgrade trailer at its end: the copy is incomplete, or it is not our sysupgrade image"; return 1; fi
	IMG_BLOCKS=$(( (IMG_SIZE + BLK - 1) / BLK ))
	if [ "$IMG_BLOCKS" -gt $(( LINUX_BLOCKS - OVERLAY_MIN )) ]; then IMG_WHY="it ($IMG_SIZE B) leaves less than $OVERLAY_MIN erase blocks for settings in the 7680 KiB slot"; return 1; fi
	A_N=$IMG_BLOCKS; if [ "$A_N" -gt $SLOT_BLOCKS ]; then A_N=$SLOT_BLOCKS; fi
	B_N=$(( IMG_BLOCKS - A_N )); if [ "$B_N" -gt $SLOT_BLOCKS ]; then B_N=$SLOT_BLOCKS; fi
	C_N=$(( IMG_BLOCKS - A_N - B_N ))
	return 0
}
# mks SPAN: what the chain reads of the flash for the kernel — sysupgrade's own rule (platform.sh check 6): the kernel + 10 %,
# up to a whole 64 KiB, in the env's form (hex without 0x, as the board's built-in max_kernel_size)
mks() { printf '%x' $(( ($1 + $1 / 10 + 65535) / 65536 * 65536 )); }
# env_load SRC OUT: the Env block (a device or a file) checked and listed into OUT (one name=value per line). 1 = bad CRC
env_load() {
	dd if="$1" bs=$BLK count=1 2>/dev/null > "$DIR/.envb"
	[ "$(fsize "$DIR/.envb")" = $BLK ] || { rm -f "$DIR/.envb"; return 1; }
	dd if="$DIR/.envb" bs=4 skip=1 2>/dev/null > "$DIR/.envd"
	_c=$(crc32_file "$DIR/.envd"); _s=$(hex_at "$DIR/.envb" 0 4)
	rm -f "$DIR/.envb"
	[ "$_c" = "$_s" ] || { rm -f "$DIR/.envd"; return 1; }
	tr '\000' '\n' < "$DIR/.envd" | awk 'length($0) == 0 { exit } { print }' > "$2"
	rm -f "$DIR/.envd"
	return 0
}
env_of() { sed -n "s/^$2=//p" "$1" | sed -n 1p; }          # FILE NAME
getenv() { if [ -f "$DIR/env.txt" ]; then env_of "$DIR/env.txt" "$1"; fi; return 0; }
# env_build IN OUT: the name=value lines of IN as a 64 KiB Env block
env_build() {
	tr '\n' '\000' < "$1" > "$DIR/.envd"
	_n=$(fsize "$DIR/.envd")
	[ "$_n" -le 65530 ] || { rm -f "$DIR/.envd"; return 1; }
	dd if=/dev/zero bs=1 count=$(( 65532 - _n )) 2>/dev/null >> "$DIR/.envd"
	_c=$(crc32_file "$DIR/.envd")
	{ byte "0x${_c%??????}"; _t=${_c#??}; byte "0x${_t%????}"; _t=${_c#????}; byte "0x${_t%??}"; byte "0x${_c#??????}"; cat "$DIR/.envd"; } > "$2"
	rm -f "$DIR/.envd"
	[ "$(fsize "$2")" = $BLK ]
}
# chain MAC MKS: the boot chain's name=value lines — every variable it runs, in the order the recovery types them
chain() {
	echo "bootcmd=run boot_image0"
	echo 'boot_image0=run kernel0_from_sf flashargs addmtdparts0 addmisc && bootm ${ram_addr}'
	echo 'kernel0_from_sf=sf probe 0;sf read ${ram_addr} ${kernel0_offs} ${max_kernel_size}'
	echo "kernel0_offs=0x70000"
	echo "max_kernel_size=$2"
	echo "ram_addr=80F00000"
	echo "flashargs=setenv bootargs rootfstype=squashfs,jffs2"
	echo "addmtdparts0=setenv mtdparts $OUR_MTDPARTS"
	echo 'addmisc=setenv bootargs ${bootargs} ethaddr=${ethaddr} machtype=${machtype} ignore_loglevel vpe1_load_addr=0x83f00000 vpe1_mem=1M mem=63M ${mtdparts}'
	echo "machtype=SFP"
	echo "ethaddr=$1"
}
# env_chain IN OUT MAC MKS: the env lines of IN with the chain's variables replaced by the chain
env_chain() {
	_e=""; for _v in $CHAIN_NAMES; do _e="$_e -e ^$_v="; done
	grep -v $_e "$1" > "$2" || true
	chain "$3" "$4" >> "$2"
}
# the recovery at the prompt: the chain as `setenv` lines (a value with a space, ;, $, & or a parenthesis in single quotes, so
# that the boot loader stores it as typed), then saveenv and boot
print_recovery() { # MAC MKS
	say "at the boot loader's prompt (FALCON =>: press Ctrl+C during its countdown), when the boot loader's settings were lost after"
	say "the conversion while our firmware was whole on the flash: type these lines, one at a time, then our firmware starts again:"
	chain "$1" "$2" | while IFS= read -r _l; do
		case "${_l#*=}" in *[\ \;\$\&\(\)]*) echo "setenv ${_l%%=*} '${_l#*=}'" ;; *) echo "setenv ${_l%%=*} ${_l#*=}" ;; esac
	done
	echo "saveenv"
	echo "boot"
	say "in any other case (a power cut during the conversion or the way back, or when unsure): the guide's recovery of the vendor firmware (imageb.bin)"
}
# egis_ok SRC: the sector's own CRC (what the boot loader checks at every start)
egis_ok() {
	dd if="$1" bs=$BLK count=1 2>/dev/null > "$DIR/.eg"
	_c=$(dd if="$DIR/.eg" bs=4 skip=1 2>/dev/null | crc32_stdin); _s=$(hex_at "$DIR/.eg" 0 4)
	rm -f "$DIR/.eg"
	[ "$_c" = "$_s" ]
}
# egis_cal SRC: 0 = the record block reads (its CRC) and holds this unit's laser calibration — the archive at 0x2088 whose own
# CRC and length are at 0x2000, a gzip'd tar with egis/config/goi_config: what our firmware reads at its start.
# 1 = not, EGIS_WHY says why
egis_cal() {
	EGIS_WHY=""
	if ! egis_ok "$1"; then EGIS_WHY="its checksum fails"; return 1; fi
	_len=$(be4 "$1" 8196)
	if [ -z "$_len" ] || [ "$_len" -lt 64 ] || [ "$_len" -gt 57208 ]; then EGIS_WHY="it holds no calibration file"; return 1; fi
	dd if="$1" bs=8328 skip=1 count=7 2>/dev/null | dd bs=1 count="$_len" 2>/dev/null > "$DIR/.egis.tgz"
	if [ "$(crc32_file "$DIR/.egis.tgz")" != "$(hex_at "$1" 8192 4)" ]; then rm -f "$DIR/.egis.tgz"; EGIS_WHY="its calibration file fails its own checksum"; return 1; fi
	if ! gunzip -c "$DIR/.egis.tgz" 2>/dev/null | tar -t -f - 2>/dev/null | awk '$0 == "egis/config/goi_config" { f = 1 } END { exit !f }'; then
		rm -f "$DIR/.egis.tgz"; EGIS_WHY="its calibration file holds no goi_config"; return 1
	fi
	rm -f "$DIR/.egis.tgz"
	return 0
}
egis_mac() { hex_at "$1" 12 6 | sed 's/\(..\)/\1:/g; s/:$//'; }    # DEV: the MAC tw_boot passes (SECTION_EGIS + 12)

# ---------------------------------------------------------------------------------------------------------------- what this module is
FW=other
if [ -n "$(mtd_line ImageA)" ] && [ -n "$(mtd_line ImageB)" ] && [ -n "$(mtd_line SECTION_EGIS)" ]; then FW=stock; fi
if [ -n "$(mtd_line linux)" ] && [ -n "$(mtd_line SECTION_EGIS)" ] && [ -z "$(mtd_line ImageA)" ]; then FW=ours; fi
RUN=""; MEMARG=""
for w in $(cat /proc/cmdline); do case "$w" in ACTIVE=A) RUN=A ;; ACTIVE=B) RUN=B ;; mem=*) if [ -z "$MEMARG" ]; then MEMARG=${w#mem=}; fi ;; esac; done
case "$FW" in stock) BOOT_DEV=$(mtd_dev Boot); ENV_DEV=$(mtd_dev Env) ;; ours) BOOT_DEV=$(mtd_dev uboot); ENV_DEV=$(mtd_dev uboot_env) ;; *) BOOT_DEV=""; ENV_DEV="" ;; esac
EGIS_DEV=$(mtd_dev SECTION_EGIS)
ENV_OK=0; rm -f "$DIR/env.txt"
if [ -n "$ENV_DEV" ] && env_load "$ENV_DEV" "$DIR/env.txt"; then ENV_OK=1; fi
VER=$(getenv ver); MARK=$(getenv pmg3000_backup); BOOTCMD=$(getenv bootcmd)
BOOT_MD5=""; BOOT_REL=""
if [ -n "$BOOT_DEV" ] && [ "$CMD" != __stage3 ]; then
	BOOT_MD5=$(part_md5 "$BOOT_DEV")
	for _p in $BOOT_KNOWN; do if [ "${_p%%:*}" = "$BOOT_MD5" ]; then BOOT_REL=${_p#*:}; fi; done
fi
IS_TW=0; case "$VER" in *"$TW_VER"*) IS_TW=1 ;; esac; if [ -n "$BOOT_REL" ]; then IS_TW=1; fi
# PHASE: original (the vendor firmware, no record) · converting (the vendor firmware, the record of a verified backup is in the
# env: a convert began) · converted (ours) · other
case "$FW" in
	stock) if [ -n "$MARK" ]; then PHASE=converting; else PHASE=original; fi ;;
	ours) PHASE=converted ;;
	*) PHASE=other ;;
esac

# ---- the machine records' facts and plan (pmg3000.sh's)
# the boot loader settings this tool reads or writes; ethaddr (a MAC) and every identity value are never in a record
PP_ENV_NAMES="bootcmd active_image softMode boot_image0 kernel0_from_sf kernel0_offs max_kernel_size ram_addr flashargs addmtdparts0 addmisc machtype ver"
pp_facts() { # TARGET: once, after the read-only checks
	[ "$PP" = 1 ] && [ "$PP_FACTS" = 0 ] || return 0
	PP_FACTS=1
	_pe=""; for _k in $PP_ENV_NAMES; do _pe="$_pe${_pe:+,}$(pp_s "$_k"):$(pp_sn "$(getenv "$_k")")"; done
	_pv=""; for _n in $NAMES; do if [ -f "$DIR/ok.$_n" ]; then _pv="$_pv${_pv:+,}$(pp_s "$_n")"; fi; done
	_pi=null
	if [ -n "${IMAGE:-}" ]; then _pi="{\"path\":$(pp_s "$IMAGE"),\"bytes\":$(pp_n "${IMG_SIZE:-}"),\"md5\":$(pp_sn "${IMG_MD5:-}"),\"kernel_span\":$(pp_n "${SPAN:-}")}"; fi
	_pr=""; if [ -f /etc/peterpon_release ]; then _pr=$(sed -n 's/^PETERPON_REVISION="\(.*\)"$/\1/p' /etc/peterpon_release | sed -n 1p); fi
	_po=0; if [ "$FW" = ours ]; then _po=1; fi
	_pb=""; if [ "$IS_TW" = 1 ]; then _pb="Zyxel PMG3000-D20B"; fi
	_pm=0; if [ -n "$MARK" ]; then _pm=1; fi
	_pc=0; if [ -n "$MARK" ] || [ "$(pp_count "$_pv")" = "$(pp_need)" ]; then _pc=1; fi
	pp_rec facts "\"script\":\"pmg3000.sh\",\"version\":$(pp_s "$VERSION"),\"command\":$(pp_s "$CMD"),\"board\":$(pp_sn "$_pb"),\"boot_loader\":$(pp_sn "$VER"),\"boot_build\":$(pp_sn "$BOOT_REL"),\"firmware\":$(pp_s "$FW"),\"phase\":$(pp_s "$PHASE"),\"running_slot\":$(pp_slot "$RUN"),\"target\":$(pp_sn "$1"),\"image\":$_pi,\"env_ok\":$(pp_b "$ENV_OK"),\"record\":$(pp_b "$_pm"),\"memory\":$(pp_sn "$MEMARG"),\"ours\":$(pp_b "$_po"),\"release\":$(pp_sn "$_pr"),\"experimental\":true,\"experimental_text\":$(pp_s "$EXPERIMENTAL_TEXT"),\"backup\":{\"required\":$(pp_need),\"verified\":[$_pv],\"complete\":$(pp_b "$_pc")},\"boot_env\":{$_pe}"
}
pp_steps() { # the planned steps (ACC_PLAN, the account's own list) as [{id, text, done}]
	printf '%s' "$ACC_PLAN" | {
		_pc=""; printf '['
		while IFS='|' read -r _k _t; do if [ -z "$_k" ]; then continue; fi; printf '%s{"id":%s,"text":%s,"done":%s}' "$_pc" "$(pp_s "$_k")" "$(pp_s "$_t")" "$(pp_b "$(pp_done "$_k")")"; _pc=,; done
		printf ']'; }
}
# pp_done ID -> 1 when the run will find the step done and skip it, by the test the step itself makes: M when the settings
# hold the record already, W1 when the slot the vendor firmware is not running from holds its part; 0 for the others
pp_done() {
	case "$1" in
		M) if [ "$(getenv pmg3000_backup)" = "${MARK:-${NEWMARK:-}}" ]; then echo 1; else echo 0; fi ;;
		W1) if [ "$RUN" = B ]; then if w_done ImageA 0 "$A_N"; then echo 1; else echo 0; fi
			elif [ "$B_N" = 0 ] || w_done ImageB $SLOT_BLOCKS "$B_N"; then echo 1; else echo 0; fi ;;
		*) echo 0 ;;
	esac
}
# pp_slot A|B: the vendor slot as {id, name} (Image<A|B>, as the lines name it), null when none runs (our firmware)
pp_slot() { case "$1" in A|B) printf '{"id":"%s","name":"Image%s"}' "$1" "$1" ;; *) printf 'null' ;; esac; }
# pp_boot ours|vendor: what starts next as {id, name}
pp_boot() { case "$1" in ours) printf '{"id":"ours","name":"Peter-Pon"}' ;; vendor) printf '{"id":"vendor","name":"the vendor firmware"}' ;; *) printf 'null' ;; esac; }
# pp_need: how many verified copies convert needs (one per partition) · pp_count LIST: the entries of a JSON list's body
pp_need() { set -- $NAMES; echo $#; }
pp_count() { if [ -z "$1" ]; then echo 0; else printf '%s\n' "$1" | tr ',' '\n' | wc -l | sed 's/[^0-9]//g'; fi; }
# pp_kv: "name=value" lines on stdin (what goes into the boot loader settings block) as {key, now, to} entries, comma-separated;
# ethaddr's values (a MAC) are null
pp_kv() {
	_ps=""
	while IFS= read -r _l; do
		_n=${_l%%=*}; _v=${_l#*=}
		if [ -z "$_n" ]; then continue; fi
		if [ "$_n" = ethaddr ]; then _ps="$_ps${_ps:+,}{\"key\":\"ethaddr\",\"now\":null,\"to\":null}"; continue; fi
		_ps="$_ps${_ps:+,}{\"key\":$(pp_s "$_n"),\"now\":$(pp_sn "$(getenv "$_n" </dev/null)"),\"to\":$(pp_s "$_v")}"
	done
	printf '%s' "$_ps"
}
pp_region() { # NAME DEV BYTES BY FROM -> one flash region of a plan
	printf '{"region":%s,"dev":%s,"bytes":%s,"by":%s,"from":%s}' "$(pp_s "$1")" "$(pp_sn "$2")" "$(pp_n "$3")" "$(pp_s "$4")" "$(pp_s "$5")"
}
pp_plan() { # MODE FLASH SETTINGS NEXT_BOOT ADDRESS UNDO (JSON lists already)
	[ "$PP" = 1 ] || return 0
	pp_rec plan "\"mode\":\"$1\",\"dry_run\":$(pp_b "$DRY"),\"steps\":$(pp_steps),\"flash\":$2,\"boot_settings\":$3,\"runtime\":[],\"next_boot\":$(pp_boot "$4"),\"restart\":\"script\",\"restart_command\":null,\"address\":$(pp_sn "$5"),\"undo\":$6"
}

stock_name() { case "$1" in boot) echo Boot ;; env) echo Env ;; imagea) echo ImageA ;; imageb) echo ImageB ;; config) echo Config ;; egis) echo SECTION_EGIS ;; esac; }
size_of() { for _p in $TW_SIZES; do if [ "${_p%%:*}" = "$(stock_name "$1")" ]; then printf '%d' "0x${_p#*:}"; fi; done; return 0; }
dev_of() { mtd_dev "$(stock_name "$1")"; }
keep_of() { for _p in $PART_KEEP; do if [ "${_p%%:*}" = "$1" ]; then echo "${_p#*:}"; return 0; fi; done; return 0; }
as_read() { [ "$(keep_of "$1")" = asread ]; }
asread_list() { _o=""; for _n in $NAMES; do if as_read "$_n"; then _o="$_o $_n"; fi; done; echo $_o; }
mark_md5() { for _p in $MARK; do if [ "${_p%%=*}" = "$1" ]; then echo "${_p#*=}"; return 0; fi; done; return 0; }
need_tw() {
	[ "$IS_TW" = 1 ] || die 2 "this is not a Zyxel PMG3000-D20B (T&W) boot loader (ver='${VER:-<unset>}') — this tool is only for that module; nothing was written"
	[ -n "$BOOT_REL" ] || die 2 "this module's boot loader build (md5 $BOOT_MD5, ver='${VER:-<unset>}') is not one this tool was written against: how it starts an image is not known for it — nothing was written. Send this line with the report."
	return 0
}
need_map() { # stock | ours: the map is exactly the one this tool knows
	if [ "$1" = stock ]; then _t=$TW_SIZES; else _t=$OUR_SIZES; fi
	for _p in $_t; do
		[ "$(mtd_size "${_p%%:*}")" = "$(printf '%d' "0x${_p#*:}")" ] || die 2 "the partition ${_p%%:*} is not the size this tool knows (${_p#*:}): an unknown layout — nothing was written. Send the maintainer: cat /proc/mtd"
	done
	return 0
}
slots_bad() { # the vendor slots tw_boot would NOT start (names), on the vendor firmware
	_o=""
	for _n in imagea imageb; do if ! tw_check "$(dev_of "$_n")"; then _o="$_o $(stock_name "$_n")"; fi; done
	echo ${_o# }
}
upload_ok() { # NAME -> the upload's path
	_f="$DIR/$1.bin"
	[ -e "$_f" ] || die 2 "$_f is missing: upload the PC copy first — nothing was written"
	[ -f "$_f" ] && [ ! -L "$_f" ] || die 2 "$_f is not a plain file (a link or a device): upload the PC copy itself — nothing was written"
	[ "$(fsize "$_f")" = "$(size_of "$1")" ] || die 2 "$_f is $(fsize "$_f") bytes, the partition $1 is $(size_of "$1"): not a copy of it — nothing was written"
	echo "$_f"
}
boot_desc() {
	case "$FW" in
		stock) echo "the vendor firmware from Image${RUN:-?}" ;;
		ours) echo "our firmware" ;;
		*) echo "a firmware this tool does not know" ;;
	esac
}

# ---------------------------------------------------------------------------------------------------------------- read
if [ "$CMD" = read ]; then
	need_tw
	set -- $ARGS
	[ $# = 1 ] || die 3 "read needs one partition name: $NAMES"
	case " $NAMES " in *" $1 "*) ;; *) die 3 "unknown partition '$1' (one of: $NAMES)" ;; esac
	[ "$FW" = stock ] || die 2 "read works on the vendor firmware, with the module's original layout (this start: $(boot_desc))"
	_d=$(dev_of "$1")
	[ -n "$_d" ] || die 2 "/proc/mtd has no partition for $1"
	if [ "$DRY" = 1 ]; then err "dry run: would stream $_d ($1, $(size_of "$1") bytes)"; exit 0; fi
	# ONE read, hashed while it is sent (tee into md5sum through a fifo): the md5 is of exactly the bytes that left the module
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
	if [ "$IS_TW" != 1 ]; then echo "not a Zyxel PMG3000-D20B: nothing to do here"; return 0; fi
	case "$PHASE" in
		original) if [ -n "${BAD_SLOTS:-}" ]; then echo "$BAD_SLOTS does not hold the vendor firmware (a conversion or a way back stopped part-way): upload the six files of your backup and run restore — it writes it back; then backup, verify-backup and convert"
			else echo "backup, then verify-backup, then copy our firmware image to /tmp and run convert /tmp/<image>"; fi ;;
		converting) echo "a conversion began: copy our firmware image to /tmp again and run convert /tmp/<image> again — or restore (with the six files uploaded) to undo it" ;;
		converted) echo "converted: nothing to do (restore, with the six files uploaded, goes back; recovery prints what to type at the boot loader's prompt)" ;;
		*) echo "a state this tool does not know: send the maintainer this output and: cat /proc/mtd /proc/cmdline" ;;
	esac
}
if [ "$CMD" = status ]; then
	pp_facts ""
	say "v$VERSION (EXPERIMENTAL) · boot loader: ${VER:-<unset>} · build ${BOOT_REL:-not known to this tool (md5 ${BOOT_MD5:-?})}"
	say "this start: $(boot_desc) · state $PHASE · record of a verified backup: $([ -n "$MARK" ] && echo yes || echo no)"
	if [ "$ENV_OK" = 1 ]; then
		if [ "$FW" = ours ]; then
			if [ "$BOOTCMD" = "run boot_image0" ] && [ "$(getenv kernel0_offs)" = 0x70000 ] && [ "$(getenv addmtdparts0)" = "setenv mtdparts $OUR_MTDPARTS" ]; then say "boot loader settings: readable · they hold the boot chain that starts our firmware"
			else say "boot loader settings: readable · bootcmd '${BOOTCMD:-<unset>}' — not the boot chain this tool writes"; fi
		else say "boot loader settings: readable · it starts images with: ${BOOTCMD:-<unset>} · active_image ${RUN:+(this start $RUN) }$(getenv active_image)"; fi
	else say "boot loader settings: NOT readable (their checksum fails): the boot loader will put its built-in ones at the next start"; fi
	say "memory the boot loader reported: mem=${MEMARG:-?} (our firmware needs 63M = a 64 MiB module)"
	if [ -n "$EGIS_DEV" ]; then
		if egis_cal "$EGIS_DEV"; then say "the module's factory record (SECTION_EGIS): intact, it holds the laser calibration our firmware reads"
		else say "the module's factory record (SECTION_EGIS): $EGIS_WHY — this module is not converted"; fi
	fi
	BAD_SLOTS=""
	if [ "$FW" = stock ]; then BAD_SLOTS=$(slots_bad); say "vendor slots the boot loader starts: $(for _n in ImageA ImageB; do case " $BAD_SLOTS " in *" $_n "*) ;; *) printf '%s ' "$_n" ;; esac; done)"; fi
	for n in $NAMES; do if [ -f "$DIR/ok.$n" ]; then say "  verified this start: $n"; fi; done
	say "next: $(next_step)"
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- the RAM stage
# (W2-W3 and the way back write the flash the running firmware lives on: they run from a copy of the needed programs in memory,
# after the firmware is stopped — the same steps the vendor's own sysupgrade takes: /lib/upgrade/common.sh of V1.00)
RR=$DIR/root
LOG=$DIR/stage.log
note() { { echo "[$ME] $*" >> "$LOG"; } 2>/dev/null || true; { echo "[$ME] $*" > /dev/console; } 2>/dev/null || true; echo "[$ME] $*"; }
# (the RAM stage's closing account is printed first, so every restart carries it; ACC_RC says how the stage ended)
restart_now() { RESTARTED=1; acc_print "$ACC_RC" || true; sync; echo b > /proc/sysrq-trigger 2>/dev/null || true; sleep 5; $BB reboot -f 2>/dev/null || reboot -f; }
ram_prepare() { # the programs stage 3 runs, and their libraries, into $RR
	rm -rf "$RR"
	mkdir -p "$RR/bin" "$RR/sbin" "$RR/lib" "$RR/proc" "$RR/sys" "$RR/dev" "$RR/tmp" "$RR/mnt"
	cp "$BB" "$RR/bin/busybox" || return 1
	for _a in sh ash mount umount pivot_root reboot $APPLETS; do ln -s busybox "$RR/bin/$_a"; done
	cp "$(command -v mtd)" "$RR/sbin/mtd" || return 1
	if command -v ldd >/dev/null 2>&1 && ldd "$(command -v mtd)" >/dev/null 2>&1; then
		for _l in $( { ldd "$(command -v mtd)"; ldd "$BB" 2>/dev/null || true; } | sed -n 's/.*=> \(\/[^ ]*\).*/\1/p; s/^[ 	]*\(\/[^ ]*\) (.*/\1/p'); do
			mkdir -p "$RR$(dirname "$_l")"; cp -L "$_l" "$RR$_l" || return 1
		done
	else
		cp -a /lib/*.so* "$RR/lib/" || return 1
	fi
	return 0
}
# stage_tools: checked before any write — every program the RAM stage runs: the names it links to busybox in memory are applets
# of this busybox (busybox --list), and rmmod exists while the process monitor is loaded. 0 = so; else STAGE_MISSING names them
stage_tools() {
	STAGE_MISSING=""
	_bl=$("$BB" --list 2>/dev/null || true)
	for _a in sh ash mount umount pivot_root reboot kill $APPLETS; do
		case "
$_bl
" in *"
$_a
"*) ;; *) STAGE_MISSING="$STAGE_MISSING $_a" ;; esac
	done
	if grep -q '^watchDog ' /proc/modules 2>/dev/null && ! command -v rmmod >/dev/null 2>&1; then STAGE_MISSING="$STAGE_MISSING rmmod"; fi
	STAGE_MISSING=${STAGE_MISSING# }
	[ -z "$STAGE_MISSING" ]
}
kill_remaining() { # SIGNAL | -: every process but init, the watchdog feeder and this one (the vendor sysupgrade's rule, logins not
	# spared); - = only name them (the quiet period's check)
	for _st in /proc/[0-9]*/stat; do
		[ -f "$_st" ] || continue
		read -r _pid _name _state _ppid _rest < "$_st" || continue
		_name=${_name#(}; _name=${_name%)}
		_cl=""; read -r _cl < "/proc/$_pid/cmdline" || true
		[ -n "$_cl" ] || continue
		if [ "$_pid" = 1 ] || [ "$_pid" = "$$" ] || [ "$_ppid" = "$$" ]; then continue; fi
		case "$_name" in *init*|*procd*|*watchdog*) continue ;; esac
		if [ "$1" = - ]; then printf '%s ' "$_name"; else $BB kill "-$1" "$_pid" 2>/dev/null || true; fi
	done
	return 0
}
# quiet: the quiet period before the first write into the flash the stopped firmware lives on, in the state those writes run in
# (everything stopped, the process monitor removed, this stage in memory). QUIET seconds pass with nothing written: a hardware
# watchdog nobody feeds any more, or anything else that resets the module, does it now — on the firmware it was running, untouched.
# Its programs found running again are stopped once more (QUIET_BACK counts the times); a fourth time = 1, nothing written.
QUIET=90        # no hardware watchdog timeout is stated by either vendor firmware (V1.00 starts its feeder with -t 5, a feed period)
quiet() {
	QUIET_BACK=0; _q=0
	note "everything is stopped; waiting $QUIET seconds before the first write into the flash this firmware runs from — if the module restarts now, this firmware starts again as it was"
	while [ "$_q" -lt "$QUIET" ]; do
		sleep 5; _q=$(( _q + 5 ))
		_back=$(kill_remaining -)
		[ -n "$_back" ] || continue
		QUIET_BACK=$(( QUIET_BACK + 1 ))
		if [ "$QUIET_BACK" -gt 3 ]; then QUIET_WHY="programs of the stopped firmware keep starting again (${_back% })"; return 1; fi
		note "programs of the stopped firmware started again (${_back% }): stopping them once more"
		kill_remaining TERM; sleep 2
		kill_remaining KILL
	done
	if [ "$QUIET_BACK" -gt 0 ]; then acc_changed "nothing written: programs of the stopped firmware started again $QUIET_BACK time(s) during the wait and were stopped"; fi
	return 0
}
feeder() { # TERM | COUNT: the hardware watchdog's feeder where it is a program of its own; COUNT leaves how many run in LEFT
	LEFT=0
	for _st in /proc/[0-9]*/stat; do
		[ -f "$_st" ] || continue
		read -r _pid _name _rest < "$_st" || continue
		[ "$_name" = "(watchdog)" ] || continue
		_cl=""; read -r _cl < "/proc/$_pid/cmdline" || true
		[ -n "$_cl" ] || continue
		if [ "$1" = COUNT ]; then LEFT=$(( LEFT + 1 )); else $BB kill -TERM "$_pid" 2>/dev/null || true; fi
	done
	return 0
}
stop_all() { # 0 = the firmware is stopped and nothing of it can restart the module or write the flash
	if command -v onu >/dev/null 2>&1; then onu gtc_watchdog_set 0 >/dev/null 2>&1 || true; fi
	if [ "$FW" = ours ] && command -v ubus >/dev/null 2>&1; then
		for _s in $(ubus call service list 2>/dev/null | sed -n 's/^	"\([^"]*\)": {$/\1/p'); do ubus call service delete "{\"name\":\"$_s\"}" >/dev/null 2>&1 || true; done
	fi
	# the hardware watchdog's feeder, where it is a program on the flash (V1.00: busybox watchdog): asked to stop first - its
	# clean end closes the watchdog - and seen gone, as the vendor's own upgrade does (its platform.sh disable_watchdog)
	feeder TERM; sleep 1; feeder COUNT
	if [ "$LEFT" -gt 0 ]; then STOP_WHY="the hardware watchdog's feeder (watchdog) does not stop"; return 1; fi
	kill_remaining TERM; sleep 2; kill_remaining KILL
	# T&W's process monitor (watchDog.ko) restarts the module when a program that registered with it stops answering: it
	# must be gone before the long writes — nothing is written yet, so a failure here ends with a plain restart
	if grep -q '^watchDog ' /proc/modules 2>/dev/null; then
		_i=0
		while grep -q '^watchDog ' /proc/modules 2>/dev/null && [ "$_i" -lt 5 ]; do rmmod watchDog 2>/dev/null || true; _i=$(( _i + 1 )); sleep 1; done
		if grep -q '^watchDog ' /proc/modules 2>/dev/null; then STOP_WHY="the vendor firmware's process monitor (watchDog) could not be removed"; return 1; fi
	fi
	return 0
}
unmount_flash() { # no file system on the flash may write any more: each JFFS2 unmounted, or read-only (then detached); 0 = so
	for _m in $(sed -n 's|^/dev/mtdblock[0-9]* \([^ ]*\) jffs2 .*|\1|p' /proc/mounts); do
		umount "$_m" 2>/dev/null || mount -o remount,ro "$_m" 2>/dev/null || true
	done
	# read /proc/mounts BEFORE any lazy unmount: a detached file system leaves the list while it can still write
	if grep -q '^/dev/mtdblock[0-9]* [^ ]* jffs2 rw' /proc/mounts 2>/dev/null; then STOP_WHY="a file system on the flash could be neither unmounted nor made read-only"; return 1; fi
	for _m in $(sed -n 's|^/dev/mtdblock[0-9]* \([^ ]*\) jffs2 .*|\1|p' /proc/mounts); do umount -l "$_m" 2>/dev/null || true; done
	return 0
}
launch_stage2() { # JOB: detached from this login; it reports on the serial console and in $LOG
	case "${IMAGE:-}${PLAN:-}" in *\'*) die 2 "a file name with a quote in it — nothing was written in this step" ;; esac
	{ echo "JOB='$1'"; echo "IMAGE='${IMAGE:-}'"; echo "PLAN='${PLAN:-}'"; echo "MAC='${MAC:-}'"; echo "MKS='${MKS:-}'"; echo "FGPID='$$'"; } > "$DIR/stage.env"
	: > "$LOG"
	rm -rf "$DIR/stage.claim"
	case "$SELF" in /tmp/*) ;; *) die 2 "this step runs from memory: copy this tool to /tmp and run it from there (sh /tmp/pmg3000.sh …) — nothing was written in this step" ;; esac
	ram_prepare || die 1 "could not copy the programs into memory (is /tmp full?) — nothing was written in this step; run the same command again"
	# detached by the shell itself (no setsid: neither vendor firmware has one on its PATH): HUP, INT, QUIT and TERM ignored from
	# its start — a shell started with a signal ignored cannot trap it again — so the end of this login cannot end the stage
	( trap '' HUP INT QUIT TERM; exec "$BB" ash "$SELF" __stage2 ) </dev/null >/dev/null 2>&1 3>&- &
	# the hand-over: the stage takes the job by creating stage.claim (mkdir: only one of the two can). Not taken within 30 s, this
	# command takes it — the stage, should it start later, then ends before doing anything — and says that the step did not start
	_i=0
	while [ ! -d "$DIR/stage.claim" ] && [ "$_i" -lt 30 ]; do sleep 1; _i=$(( _i + 1 )); done
	if mkdir "$DIR/stage.claim" 2>/dev/null; then
		die 1 "the step that runs from memory did not start — nothing more was written and nothing was stopped: $(boot_desc) runs and starts again at a restart. Run the same command again; if it stops here again, send this output"
	fi
	say "from here the module works by itself and restarts when it is done. Do NOT power it off. This login stops answering now; the serial console shows each step."
	ACC_HANDED=$1; PP_HANDED="the step that runs from memory ($1)"
	exit 0
}
if [ "$CMD" = __stage2 ]; then
	# the hand-over: take the job, or end at once when the command that started this stage has given up on it
	if ! mkdir "$DIR/stage.claim" 2>/dev/null; then ACC_SHOWN=1; exit 0; fi
	STAGE_OWN=1
	. "$DIR/stage.env"
	# that command prints its last lines and ends first
	_i=0
	while [ -d "/proc/$FGPID" ] && [ "$_i" -lt 10 ]; do sleep 1; _i=$(( _i + 1 )); done
	STOP_WHY=""
	ACC_STEP="stopping the running firmware"
	if ! stop_all || ! unmount_flash; then
		note "STOPPED before any write of this step: $STOP_WHY. The module restarts into the firmware it was running; nothing is lost. Send this line."
		restart_now; exit 1
	fi
	# into the copy in memory (the vendor sysupgrade's pivot): / becomes $RR, the old root is detached
	mount -o bind "$RR" "$RR" && mount -o move /proc "$RR/proc" && pivot_root "$RR" "$RR/mnt" || {
		note "STOPPED before any write of this step: could not switch to the programs in memory. The module restarts into the firmware it was running. Send this line."
		restart_now; exit 1; }
	cd /
	mount -o move /mnt/sys /sys 2>/dev/null || true
	mount -o move /mnt/dev /dev 2>/dev/null || true
	mount -o move /mnt/tmp /tmp || {
		note "STOPPED before any write of this step: the memory file system did not follow the switch. The module restarts into the firmware it was running. Send this line."
		restart_now; exit 1; }
	mount -o remount,ro /mnt 2>/dev/null || true
	umount -l /mnt 2>/dev/null || true
	exec /bin/busybox ash "$SELF" __stage3
fi
# img_range START COUNT: our image's blocks [START, START+COUNT), 0xFF past its end
img_range() {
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
# w_range NAME START COUNT: our image's blocks [START, START+COUNT) written from the start of the vendor partition NAME (whole-
# partition writes only: the vendor's mtd has no usable offset) and read back; 3 tries
w_done() { [ "$(range_md5 "$(mtd_dev "$1")" 0 "$3")" = "$(img_range "$2" "$3" | md5of)" ]; }
w_range() {
	_try=0
	while [ "$_try" -lt 3 ]; do
		_try=$(( _try + 1 ))
		img_range "$2" "$3" | mtd write - "$1" >/dev/null 2>&1 || true
		if w_done "$@"; then return 0; fi
	done
	return 1
}
# f_range FILE SKIP COUNT NAME OFFSETBLOCKS: COUNT blocks of FILE from block SKIP written at block OFFSETBLOCKS of NAME, read back
f_range() {
	_try=0; _want=$(dd if="$1" bs=$BLK skip="$2" count="$3" 2>/dev/null | md5of)
	while [ "$_try" -lt 3 ]; do
		_try=$(( _try + 1 ))
		if [ "$5" = 0 ]; then dd if="$1" bs=$BLK skip="$2" count="$3" 2>/dev/null | mtd write - "$4" >/dev/null 2>&1 || true
		else dd if="$1" bs=$BLK skip="$2" count="$3" 2>/dev/null | mtd -p $(( $5 * BLK )) write - "$4" >/dev/null 2>&1 || true; fi
		if [ "$(range_md5 "$(mtd_dev "$4")" "$5" "$3")" = "$_want" ]; then return 0; fi
	done
	return 1
}
# env_write NAME FILE: the Env block FILE written whole into the partition NAME and read back; 3 tries
env_write() {
	_try=0
	while [ "$_try" -lt 3 ]; do
		_try=$(( _try + 1 ))
		mtd write "$2" "$1" >/dev/null 2>&1 || true
		if dd if="$(mtd_dev "$1")" bs=$BLK count=1 2>/dev/null | cmp -s - "$2"; then return 0; fi
	done
	return 1
}
if [ "$CMD" = __stage3 ]; then
	PATH=/bin:/sbin; export PATH
	. "$DIR/stage.env"
	fail_window() { note "WRITE FAILED: $1. The module has NO firmware the boot loader starts now. Do not power it off if you have a serial console: send this log. After a restart it stops at the boot loader's prompt — the serial recovery in the guide brings the vendor firmware back from there."; exit 1; }
	if [ "$JOB" = convert ] || [ "$JOB" = restore ]; then
		ACC_STEP="waiting before the first write"
		if ! quiet; then
			note "STOPPED before any write of this step: $QUIET_WHY. The module restarts into the firmware it was running. Send this line."
			restart_now; exit 1
		fi
	fi
	if [ "$JOB" = convert ]; then
		acc_plan W2 "The rest of Peter-Pon, read back whole."
		acc_plan W3 "The boot chain in the boot loader settings, read back."
		if ! img_check "$IMAGE"; then
			note "STOPPED before any write of this step: the image in memory no longer passes its checks ($IMG_WHY). The module restarts into the firmware it was running. Send this line."
			restart_now; exit 1
		fi
		ACC_STEP="writing the rest of Peter-Pon"
		note "W2: the vendor firmware is stopped; writing the rest of our firmware — do NOT power off"
		ACC_WIN=1; ACC_PART="the rest of Peter-Pon: being written when the stage stopped: not read back as written"
		if [ "$RUN" = A ]; then w_range ImageA 0 "$A_N" || fail_window "ImageA did not read back"
		elif [ "$B_N" -gt 0 ]; then w_range ImageB $SLOT_BLOCKS "$B_N" || fail_window "ImageB did not read back"; fi
		if [ "$RUN" = A ]; then acc_changed "ImageA: the rest of Peter-Pon written over the vendor firmware ($A_N blocks), read back"
		elif [ "$B_N" -gt 0 ]; then acc_changed "ImageB: the rest of Peter-Pon written over the vendor firmware ($B_N blocks), read back"; fi
		if [ "$C_N" -gt 0 ]; then w_range Config $(( 2 * SLOT_BLOCKS )) "$C_N" || fail_window "Config did not read back"; fi
		if [ "$C_N" -gt 0 ]; then acc_changed "Config: the end of Peter-Pon written over it ($C_N blocks), read back"; fi
		# the whole image once more, as the boot loader and the kernel will read it: the boot chain is written only over a whole image
		w_done ImageA 0 "$A_N" || fail_window "ImageA does not read back as our image"
		if [ "$B_N" -gt 0 ]; then w_done ImageB $SLOT_BLOCKS "$B_N" || fail_window "ImageB does not read back as our image"; fi
		if [ "$C_N" -gt 0 ]; then w_done Config $(( 2 * SLOT_BLOCKS )) "$C_N" || fail_window "Config does not read back as our image"; fi
		ACC_PART=""; acc_done W2; ACC_STEP="writing the boot chain"
		note "W3: our firmware reads back whole; the boot chain into the boot loader settings, last"
		env_load "$(mtd_dev Env)" "$DIR/env.txt" || fail_window "the boot loader settings do not read (their checksum fails)"
		env_chain "$DIR/env.txt" "$DIR/env.new" "$MAC" "$MKS"
		env_build "$DIR/env.new" "$DIR/env.new.bin" || fail_window "the boot settings do not fit the 64 KiB block"
		ACC_PART="the boot loader settings block: being written when the stage stopped: not read back as written"
		env_write Env "$DIR/env.new.bin" || fail_window "the boot loader settings did not read back as written"
		ACC_PART=""; acc_done W3; acc_chain "$DIR/env.txt" "$DIR/env.new"; ACC_RC=0
		note "our firmware and its boot chain are written and read back: restarting — it starts by itself (the first start takes about two minutes)"
		restart_now
		exit 0
	fi
	if [ "$JOB" = restore ]; then
		# from our firmware: one partition, "linux" = ImageA (57 blocks) + ImageB (57) + Config (6)
		note "the way back: our firmware is stopped; writing the vendor firmware back — do NOT power off"
		acc_plan C "Config: the backup's copy, read back."; acc_plan E "The boot loader settings: the backup's copy, read back."
		acc_plan B "ImageB: the backup's copy, read back."; acc_plan A "ImageA: the backup's copy, read back."
		ACC_STEP="writing Config"; ACC_SAFE=1
		f_range "$DIR/config.bin" 0 6 linux $(( 2 * SLOT_BLOCKS )) || { note "Config did not read back: stopping before the firmware is touched. Restarting into our firmware; run restore again."; restart_now; exit 1; }
		ACC_SAFE=0; acc_done C; acc_changed "Config: the backup's copy written back (6 blocks), read back"
		ACC_STEP="writing the boot loader settings"; ACC_WIN=1
		ACC_PART="the boot loader settings block: being written when the stage stopped: not read back as written"
		note "the boot loader settings: the backup's (tw_boot again — from here the vendor firmware starts once ImageB is back)"
		env_write uboot_env "$DIR/env.bin" || fail_window "the boot loader settings did not read back"
		ACC_PART=""; acc_done E; acc_changed "the boot loader settings block: the backup's copy written back (tw_boot again), read back"
		ACC_STEP="writing ImageB"; ACC_PART="ImageB: being written when the stage stopped: not read back as the backup's copy"
		f_range "$DIR/imageb.bin" 1 $(( SLOT_BLOCKS - 1 )) linux $(( SLOT_BLOCKS + 1 )) || fail_window "ImageB did not read back"
		f_range "$DIR/imageb.bin" 0 1 linux $SLOT_BLOCKS || fail_window "the first block of ImageB did not read back"
		ACC_PART=""; acc_done B; acc_changed "ImageB: the backup's copy written back ($SLOT_BLOCKS blocks, its first one last), read back"
		ACC_STEP="writing ImageA"; ACC_RC=0
		note "ImageB is back (the boot loader starts it again); ImageA"
		f_range "$DIR/imagea.bin" 1 $(( SLOT_BLOCKS - 1 )) linux 1 || { note "ImageA did not read back. ImageB starts; run restore again from the vendor firmware."; }
		f_range "$DIR/imagea.bin" 0 1 linux 0 || { note "the first block of ImageA did not read back. ImageB starts; run restore again from the vendor firmware."; }
		# (the account: ImageA's two writes go on past a failure, so it is judged by reading the slot back once)
		if [ "$(range_md5 "$(mtd_dev linux)" 0 $SLOT_BLOCKS)" = "$(md5of < "$DIR/imagea.bin")" ]; then
			acc_done A; acc_changed "ImageA: the backup's copy written back ($SLOT_BLOCKS blocks, its first one last), read back"
		else ACC_AFAIL=1; acc_changed "ImageA: written back, but it does not read back as the backup's copy"; fi
		note "the way back is written: restarting into the vendor firmware"
		restart_now
		exit 0
	fi
	if [ "$JOB" = finish ]; then
		# from the vendor firmware: whatever still differs from the backup, the running slot excepted (PLAN = the names)
		note "the way back, from the vendor firmware: writing $PLAN — do NOT power off"
		for _n in $PLAN; do
			case "$_n" in
				imagea) { ff_blocks $BLK 1; dd if="$DIR/imagea.bin" bs=$BLK skip=1 2>/dev/null; } > "$DIR/.a_rest"
					f_range "$DIR/.a_rest" 0 $SLOT_BLOCKS ImageA 0 || note "ImageA did not read back"
					rm -f "$DIR/.a_rest"
					f_range "$DIR/imagea.bin" 0 1 ImageA 0 || note "the first block of ImageA did not read back" ;;
				imageb) { ff_blocks $BLK 1; dd if="$DIR/imageb.bin" bs=$BLK skip=1 2>/dev/null; } > "$DIR/.b_rest"
					f_range "$DIR/.b_rest" 0 $SLOT_BLOCKS ImageB 0 || note "ImageB did not read back"
					rm -f "$DIR/.b_rest"
					f_range "$DIR/imageb.bin" 0 1 ImageB 0 || note "the first block of ImageB did not read back" ;;
				env) env_write Env "$DIR/env.bin" || note "the boot loader settings did not read back" ;;
			esac
		done
		# (the account: each write goes on past a failure, so each partition is judged by reading it back once)
		for _n in $PLAN; do
			case "$_n" in imagea) _p=ImageA ;; imageb) _p=ImageB ;; *) _p=Env ;; esac
			if dd if="$(mtd_dev "$_p")" bs=$BLK 2>/dev/null | cmp -s - "$DIR/$_n.bin"; then acc_changed "$_p: the backup's copy written back, read back"
			else acc_changed "$_p: written back, but it does not read back as the backup's copy"; fi
		done
		ACC_RC=0
		note "written: restarting into the vendor firmware"
		restart_now
		exit 0
	fi
	note "unknown job '$JOB'"; exit 1
fi

need_tw
if [ "$CMD" != convert ]; then pp_facts ""; fi

# ---------------------------------------------------------------------------------------------------------------- recovery
if [ "$CMD" = recovery ]; then
	set -- $ARGS
	case "$FW" in
		stock) die 2 "the vendor firmware runs: there are no lines to type at the boot loader's prompt for it (it starts with tw_boot). Peter-Pon prints them once it runs: sh $0 recovery. Lines typed before Peter-Pon is whole on the flash start a half image." ;;
		ours) [ $# = 0 ] || die 3 "on Peter-Pon recovery takes no argument (it reads the kernel on the flash)"
			_l=$(mtd_dev linux)
			[ "$(hex_at "$_l" 0 4)" = 27051956 ] || die 2 "the partition linux does not start with a kernel: nothing to print"
			SPAN=$(( 64 + $(be4 "$_l" 12) )) ;;
		*) die 2 "a firmware and layout this tool does not know" ;;
	esac
	print_recovery "$(egis_mac "$EGIS_DEV")" "$(mks "$SPAN")"
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- backup
if [ "$CMD" = backup ]; then
	[ "$FW" = stock ] || die 2 "the backup is taken on the vendor firmware, with the module's original layout (this start: $(boot_desc), state $PHASE)"
	need_map stock
	if [ -z "$MARK" ]; then
		_b=$(slots_bad)
		[ -z "$_b" ] || die 2 "$_b does not hold the vendor firmware (a conversion or a way back stopped part-way): a backup now would not be the module's original. Restore from your earlier backup first (sh $0 status says how)"
	fi
	say "this module's flash (8 MiB), one file per partition:"
	off=0; _pp=""
	for n in $NAMES; do
		d=$(dev_of "$n"); s=$(size_of "$n"); m=$(part_md5 "$d")
		say "  $(printf '%-8s %-13s %-11s 0x%06x %8d B' "$n" "$(stock_name "$n")" "$d" "$off" "$s")  md5 $m"
		if [ "$PP" = 1 ]; then _k=exact; if as_read "$n"; then _k=as_read; fi; _pp="$_pp${_pp:+,}{\"name\":$(pp_s "$n"),\"dev\":$(pp_sn "$d"),\"offset\":$off,\"bytes\":$(pp_n "$s"),\"md5\":$(pp_s "$m"),\"keep\":\"$_k\"}"; fi
		off=$(( off + s ))
	done
	say "the settings/log partition (config) changes while the vendor firmware runs: it is backed up as it was at the moment of reading"
	say "backed up as read, never compared again: $(asread_list)"
	say "boot loader: ${VER:-<unset>} (build ${BOOT_REL})"
	if [ "$ENV_OK" = 1 ]; then say "boot loader settings (names only): $(cut -d= -f1 "$DIR/env.txt" | tr '\n' ' ')"; fi
	say "on the PC, in an empty folder (the module's address instead of <module>; or all of it at once: sh pmg3000_pc.sh backup root@<module>):"
	for n in $NAMES; do say "  ssh root@<module> 'sh $0 read $n' > $n.bin"; done
	say "then upload each file back and check it (one at a time, /tmp is memory):"
	say "  scp -O <name>.bin root@<module>:$DIR/<name>.bin ; ssh root@<module> 'sh $0 verify-backup <name>'"
	say "then, on the PC in that folder, add imageb.bin's CRC32 as the last line of manifest.txt, with the python3 line of PMG3000.txt"
	say "  (its part \"NO ssh (telnet only), or Windows\"): the serial recovery needs it. Do not convert without it (pmg3000_pc.sh backup adds it itself)."
	say "Keep the six files and manifest.txt (twice, e.g. a second disk): they are the only way back, and the only other copy of this module's laser calibration and identity — never send them to anyone."
	if [ "$PP" = 1 ]; then pp_rec backup "\"required\":$(pp_need),\"partitions\":[$_pp],\"upload\":$(pp_s "$DIR"),\"crc32\":[\"imageb\"]"; fi
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- verify-backup
if [ "$CMD" = verify-backup ]; then
	[ "$FW" = stock ] || die 2 "verify-backup works on the vendor firmware, with the module's original layout (this start: $(boot_desc))"
	set -- $ARGS
	if [ $# = 0 ]; then for n in $NAMES; do if [ -e "$DIR/$n.bin" ]; then set -- "$@" "$n"; fi; done; fi
	[ $# -gt 0 ] || die 2 "nothing uploaded in $DIR: upload a copy (scp -O <name>.bin root@<module>:$DIR/<name>.bin) and run it again"
	bad=0
	for n in "$@"; do
		case " $NAMES " in *" $n "*) ;; *) die 3 "unknown partition '$n' (one of: $NAMES)" ;; esac
		f=$(upload_ok "$n"); d=$(dev_of "$n")
		sent=""; if as_read "$n" && [ -f "$DIR/read.$n" ]; then sent=$(cat "$DIR/read.$n"); fi
		if dd if="$d" bs=$BLK 2>/dev/null | cmp -s - "$f"; then
			if [ "$DRY" = 1 ]; then say "  $n: the copy equals the flash (dry run: not recorded)"; continue; fi
			m=$(md5sum "$f" | cut -d' ' -f1)
			echo "$m" > "$DIR/ok.$n"; rm -f "$f"; PP_VOK="$PP_VOK $n"
			say "  $n: the copy equals the flash (md5 $m) — recorded, upload deleted"
			acc_changed "$n: its copy recorded as verified for this start (memory), the upload deleted"
		elif [ -n "$sent" ] && [ "$(md5sum "$f" | cut -d' ' -f1)" = "$sent" ]; then
			if [ "$DRY" = 1 ]; then say "  $n: the copy is what the module sent when it was read (dry run: not recorded)"; continue; fi
			echo "$sent" > "$DIR/ok.$n"; rm -f "$f"; PP_VOK="$PP_VOK $n"
			say "  $n: the copy is what the module sent when it was read (md5 $sent; the vendor firmware has written it since) — recorded, upload deleted"
			acc_changed "$n: its copy recorded as verified for this start (memory), the upload deleted"
		else
			bad=1
			ACC_VBAD="$ACC_VBAD $n"
			if as_read "$n"; then err "  $n: the copy is not what the module sent when it was last read: read $n again and upload that copy."
			else err "  $n: the copy differs from the flash: copy $n again (a transfer cut short, the wrong file, or — for env — a setting the firmware saved since). $(flash_note "$n" "$d")"; fi
		fi
	done
	missing=""; for n in $NAMES; do if [ ! -f "$DIR/ok.$n" ]; then missing="$missing $n"; fi; done
	if [ -z "$missing" ]; then say "every partition verified: convert can run (sh $0 convert --dry-run /tmp/<image> first)"; else say "still to verify:$missing"; fi
	[ "$bad" = 0 ] || exit 1
	exit 0
fi

# ---------------------------------------------------------------------------------------------------------------- convert
if [ "$CMD" = convert ]; then
	case "$PHASE" in
		original|converting) ;;
		converted) die 2 "this module already runs Peter-Pon — nothing was written. Next: $(next_step)" ;;
		*) die 2 "a firmware and layout this tool does not convert — nothing was written. Send the maintainer: sh $0 status ; cat /proc/mtd /proc/cmdline" ;;
	esac
	need_map stock
	set -- $ARGS
	[ $# -le 1 ] || die 3 "convert takes one argument: Peter-Pon's firmware image (…-erofs-sysupgrade.bin) copied to /tmp"
	IMAGE=${1:-}
	[ -n "$IMAGE" ] || die 2 "convert needs Peter-Pon's firmware image on the module: scp -O <…>-erofs-sysupgrade.bin root@<module>:/tmp/ then sh $0 convert /tmp/<…>-erofs-sysupgrade.bin — nothing was written"
	[ -f "$IMAGE" ] || die 2 "$IMAGE is not on the module (/tmp is emptied at every start: copy it again) — nothing was written"
	case "$IMAGE" in /tmp/*) ;; *) die 2 "$IMAGE: the image must be in /tmp (memory) — nothing was written" ;; esac
	[ "$ENV_OK" = 1 ] || die 2 "the boot loader settings do not read (their checksum fails) — nothing was written. Restart the module once and look at: sh $0 status"
	[ "$BOOTCMD" = tw_boot ] || die 2 "this module's boot loader starts images with '$BOOTCMD', not with tw_boot: a set-up this tool does not know — nothing was written. Send the maintainer: sh $0 status"
	[ "$(getenv softMode)" = NORMAL ] || die 2 "the boot loader's softMode is '$(getenv softMode)', not NORMAL (a factory mode): refusing — nothing was written"
	[ -n "$RUN" ] || die 2 "the kernel's command line does not say which image runs (no ACTIVE=): not started by tw_boot — nothing was written"
	[ "$MEMARG" = 63M ] || die 2 "the boot loader reports mem=$MEMARG: this module does not have the 64 MiB of memory Peter-Pon is built for — nothing was written. Send the maintainer: cat /proc/cmdline /proc/meminfo"
	img_check "$IMAGE" || die 2 "$IMAGE is not Peter-Pon's firmware image: $IMG_WHY — nothing was written"
	egis_cal "$EGIS_DEV" || die 2 "the module's factory record (SECTION_EGIS): $EGIS_WHY. A module whose laser calibration cannot be read is not converted — nothing was written. Send the maintainer: sh $0 status"
	MAC=$(egis_mac "$EGIS_DEV"); MKS=$(mks "$SPAN")
	stage_tools || die 2 "this firmware lacks what the step that runs from memory needs: $STAGE_MISSING — nothing was written. Send the maintainer: busybox --list ; cat /proc/modules"
	# the backup: verified this start (ok.NAME), or recorded in the env by a convert that already began
	if [ -z "$MARK" ]; then
		_b=$(slots_bad)
		[ -z "$_b" ] || die 2 "$_b does not hold the vendor firmware: this is not the module's original flash (sh $0 status says what to do) — nothing was written"
		NEWMARK=""
		for n in $NAMES; do
			[ -f "$DIR/ok.$n" ] || die 2 "$n has no verified PC copy yet (sh $0 backup, then verify-backup) — nothing was written. Without the six verified files there is no way back."
			rec=$(cat "$DIR/ok.$n")
			if ! as_read "$n"; then
				now=$(part_md5 "$(dev_of "$n")")
				[ "$now" = "$rec" ] || die 2 "$n changed since its copy was verified: copy it again and verify it — nothing was written"
			fi
			NEWMARK="$NEWMARK $n=$rec"
		done
		NEWMARK=${NEWMARK# }
	else
		# a convert that already began: the boot loader and the calibration record, which nothing writes, are compared again
		[ "$BOOT_MD5" = "$(mark_md5 boot)" ] || die 2 "the boot loader partition changed since its copy was verified — nothing was written. Send the maintainer this output."
		[ "$(part_md5 "$EGIS_DEV")" = "$(mark_md5 egis)" ] || die 2 "the module's calibration record (SECTION_EGIS) changed since its copy was verified — nothing was written. Send the maintainer this output."
		say "a conversion that already began: going on from its record (the way back writes every partition from the backup, as it was before the conversion began)"
	fi
	if [ "$RUN" = A ]; then OTHER=B; else OTHER=A; fi
	IMG_MD5=$(md5sum "$IMAGE" | cut -d' ' -f1)
	pp_facts linux
	say "v$VERSION · Zyxel PMG3000-D20B · the vendor firmware runs from Image$RUN · its backup: verified ($([ -n "$MARK" ] && echo "recorded in the boot loader settings" || echo "this start"))"
	say "our firmware: $IMAGE ($IMG_SIZE B, $IMG_BLOCKS blocks, md5 $IMG_MD5)"
	say "the plan:"
	say "  M  one write of the boot loader settings block: the md5 of the six verified copies (pmg3000_backup); nothing else changes"
	say "  W1 our firmware's part in Image$OTHER, the slot the vendor firmware is not running from — a power cut here starts the vendor firmware again"
	say "  W2 from memory, the vendor firmware stopped: the rest over Image$RUN, then the whole image read back"
	say "  W3 last: one write of the boot loader settings block — the boot chain that starts our firmware"
	say "  from the first block of W2 to the end of W3 (about 50 blocks) a power cut leaves NO firmware the boot loader starts: it stops at its prompt (serial recovery: the guide)"
	say "  then: the module restarts by itself into our firmware. Boot and SECTION_EGIS are never written."
	acc_plan M "The record of the six verified backup copies, in the boot loader settings."
	acc_plan W1 "Peter-Pon's first part in Image$OTHER, read back."
	acc_plan W23 "From memory: the rest of Peter-Pon over Image$RUN, then the boot chain, then the restart."
	if [ "$PP" = 1 ]; then
		# M, W1 (the slot the vendor firmware does not run from: ImageA's A_N blocks, or ImageB's B_N), then the RAM stage's W2
		# (the rest over Image$RUN and Config) and W3 (the settings block: the chain)
		if [ "$OTHER" = A ]; then _pw=$(pp_region ImageA "$(mtd_dev ImageA)" $(( A_N * BLK )) mtd "Peter-Pon's first part")
		else _pw=$(pp_region ImageB "$(mtd_dev ImageB)" $(( B_N * BLK )) mtd "Peter-Pon's second part"); fi
		_pf="$(pp_region Env "$ENV_DEV" $BLK mtd "the boot loader settings with the record of the six verified backup copies"),$_pw"
		_pf="$_pf,$(pp_region "Image$RUN" "$(mtd_dev "Image$RUN")" $(( SLOT_BLOCKS * BLK )) "the RAM stage" "the rest of Peter-Pon")"
		if [ "$C_N" -gt 0 ]; then _pf="$_pf,$(pp_region Config "$(mtd_dev Config)" $(( C_N * BLK )) "the RAM stage" "the end of Peter-Pon")"; fi
		_pf="$_pf,$(pp_region Env "$ENV_DEV" $BLK "the RAM stage" "the boot loader settings with the boot chain")"
		_pk=$(echo "pmg3000_backup=${MARK:-$NEWMARK}" | pp_kv)
		_pk="$_pk,$(chain "$MAC" "$MKS" | pp_kv)"
		pp_plan convert "[$_pf]" "[$_pk]" ours 192.168.1.1 "[$(pp_s "sh $SELF restore")]"
	fi
	if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
	if [ "$DRY" = 1 ]; then say "DRY RUN — nothing was written. Keep this output with your backup. To convert: sh $0 convert $IMAGE"; exit 0; fi
	# M
	if [ "$(getenv pmg3000_backup)" != "${MARK:-$NEWMARK}" ]; then
		say "M  writing the boot loader settings — do NOT power off"
		pp_step M start
		ACC_STEP="writing the record of the verified backup copies"; ACC_OLDREC=$(getenv pmg3000_backup)
		ACC_PART="the boot loader settings block: being written when the run stopped: not read back as written"
		grep -v -e '^pmg3000_backup=' "$DIR/env.txt" > "$DIR/env.new" || true
		echo "pmg3000_backup=${MARK:-$NEWMARK}" >> "$DIR/env.new"
		env_build "$DIR/env.new" "$DIR/env.new.bin" || die 1 "the new settings do not fit the 64 KiB block — nothing was written"
		mtd write "$DIR/env.new.bin" Env >/dev/null 2>&1 || die 1 "mtd write Env failed. The vendor firmware still starts; if the module is restarted now its boot loader puts its built-in settings: then upload the six files and run restore. Otherwise run the same command again."
		dd if="$ENV_DEV" bs=$BLK count=1 2>/dev/null | cmp -s - "$DIR/env.new.bin" || die 1 "the boot loader settings do not read back as written ($(flash_note Env "$ENV_DEV")). Run the same command again before any restart."
		rm -f "$DIR/env.new" "$DIR/env.new.bin"
		MARK=${MARK:-$NEWMARK}
		say "M  written and read back"
		ACC_PART=""; acc_done M
		acc_changed "boot setting pmg3000_backup: ${ACC_OLDREC:+an older record}${ACC_OLDREC:-<unset>} -> the md5 of the six verified copies (read back)"
	else say "M  the boot loader settings already hold the record"; acc_done M; fi
	ACC_STEP="writing Peter-Pon's first part"
	ACC_PART="Image$OTHER: being written with Peter-Pon's first part when the run stopped: not read back as written"
	# W1: the slot the vendor firmware does not run from (its step record starts only when it is written: one found done has none)
	if [ "$RUN" = B ]; then
		if w_done ImageA 0 "$A_N"; then say "W1 ImageA holds its part of our firmware already"; ACC_W1=had
		else pp_step W1 start; say "W1 writing ImageA — do NOT power off"; w_range ImageA 0 "$A_N" || die 1 "ImageA does not read back as written ($(flash_note ImageA "$(mtd_dev ImageA)")). The vendor firmware still starts; run the same command again"; say "W1 written and read back"; fi
	else
		if [ "$B_N" = 0 ] || w_done ImageB $SLOT_BLOCKS "$B_N"; then say "W1 ImageB holds its part of our firmware already"; ACC_W1=had
		else pp_step W1 start; say "W1 writing ImageB — do NOT power off"; w_range ImageB $SLOT_BLOCKS "$B_N" || die 1 "ImageB does not read back as written ($(flash_note ImageB "$(mtd_dev ImageB)")). The vendor firmware still starts; run the same command again"; say "W1 written and read back"; fi
	fi
	ACC_PART=""; acc_done W1
	if [ "$ACC_W1" != had ] && [ "$OTHER" = A ]; then acc_changed "ImageA (not the running image): Peter-Pon's first part written ($A_N blocks), read back"
	elif [ "$ACC_W1" != had ]; then acc_changed "ImageB (not the running image): Peter-Pon's second part written ($B_N blocks), read back"; fi
	ACC_STEP="starting the rest from memory"
	say "W2 starts now"
	pp_step W23 start
	launch_stage2 convert
fi

# ---------------------------------------------------------------------------------------------------------------- restore
if [ "$CMD" = restore ]; then
	case "$FW" in stock|ours) ;; *) die 2 "a firmware and layout this tool does not know — nothing was written. Send the maintainer: sh $0 status ; cat /proc/mtd" ;; esac
	need_map "$FW"
	for n in $NAMES; do upload_ok "$n" >/dev/null; done
	# this module's backup: the two partitions nothing ever writes must equal their copies
	dd if="$BOOT_DEV" bs=$BLK 2>/dev/null | cmp -s - "$DIR/boot.bin" || die 2 "$DIR/boot.bin is not this module's boot loader: not this module's backup — nothing was written"
	dd if="$EGIS_DEV" bs=$BLK 2>/dev/null | cmp -s - "$DIR/egis.bin" || die 2 "$DIR/egis.bin is not this module's calibration record (SECTION_EGIS): not this module's backup — nothing was written"
	if [ -n "$MARK" ]; then
		for n in $NAMES; do
			_w=$(mark_md5 "$n"); _g=$(md5sum "$DIR/$n.bin" | cut -d' ' -f1)
			[ "$_g" = "$_w" ] || die 2 "$DIR/$n.bin (md5 $_g) is not the copy of $n verified before the conversion (md5 ${_w:-?}) — nothing was written. Upload the file from that backup."
		done
	else
		env_load "$DIR/env.bin" "$DIR/env.bak.txt" || die 2 "$DIR/env.bin: its checksum fails: not a copy of the boot loader settings — nothing was written"
		rm -f "$DIR/env.bak.txt"
	fi
	stage_tools || die 2 "this firmware lacks what the step that runs from memory needs: $STAGE_MISSING — nothing was written. Send the maintainer: busybox --list ; cat /proc/modules"
	VALID=""
	for n in imagea imageb; do if tw_check "$DIR/$n.bin"; then VALID="$VALID $n"; fi; done
	[ -n "$VALID" ] || die 2 "neither imagea.bin nor imageb.bin is an image the boot loader would start: the way back would leave the module without firmware — nothing was written"
	if [ "$FW" = ours ]; then
		case " $VALID " in *" imageb "*) ;; *) die 2 "imageb.bin is not an image the boot loader would start (the way back makes ImageB startable first) — nothing was written. Send the maintainer this line." ;; esac
		say "v$VERSION · Zyxel PMG3000-D20B · our firmware runs · the six files are this module's backup"
		say "the plan (from memory, our firmware stopped): Config · the boot loader settings (the backup's) · ImageB, its first block last — while it is written a power cut leaves NO firmware the boot loader starts (serial recovery: the guide) · ImageA · restart into the vendor firmware"
		acc_plan R "The way back, from memory: Config, the boot loader settings, ImageB, ImageA, then the restart."
		if [ "$PP" = 1 ]; then
			_ld=$(mtd_dev linux)
			pp_plan restore "[$(pp_region Config "$_ld" $(( 6 * BLK )) "the RAM stage" "$DIR/config.bin"),$(pp_region Env "$ENV_DEV" $BLK "the RAM stage" "$DIR/env.bin"),$(pp_region ImageB "$_ld" $(( SLOT_BLOCKS * BLK )) "the RAM stage" "$DIR/imageb.bin"),$(pp_region ImageA "$_ld" $(( SLOT_BLOCKS * BLK )) "the RAM stage" "$DIR/imagea.bin")]" "[]" vendor "" "[]"
		fi
		if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
		if [ "$DRY" = 1 ]; then say "DRY RUN — nothing was written. To go back: sh $0 restore"; exit 0; fi
		ACC_STEP="starting the way back from memory"
		pp_step R start
		launch_stage2 restore
	fi
	# from the vendor firmware: what still differs, the running slot excepted
	PLAN=""
	if [ "$RUN" = A ]; then _run=imagea; else _run=imageb; fi
	for n in imagea imageb env; do
		if dd if="$(dev_of "$n")" bs=$BLK 2>/dev/null | cmp -s - "$DIR/$n.bin"; then continue; fi
		if [ "$n" = "$_run" ]; then die 2 "the image the vendor firmware runs from (Image$RUN) is not the backup's: it cannot be rewritten while it runs. Make the other image the active one first (it is written by this command when $n is left out): send the maintainer this output — nothing was written"; fi
		PLAN="$PLAN $n"
	done
	PLAN=${PLAN# }
	# config: the way back wrote the backup's copy before the vendor firmware started again, and that firmware writes it
	# while it runs (its settings and logs) — it is compared for the record, never rewritten under the running firmware
	if dd if="$(dev_of config)" bs=$BLK 2>/dev/null | cmp -s - "$DIR/config.bin"; then CFG_NOTE=""; else CFG_NOTE=" (config differs: the vendor firmware has written its settings/log partition since it started — expected)"; fi
	if [ -z "$PLAN" ]; then say "boot, env, imagea, imageb and egis equal the backup: the way back is complete$CFG_NOTE"; exit 0; fi
	say "v$VERSION · Zyxel PMG3000-D20B · the vendor firmware runs from Image$RUN · still different from the backup: $PLAN"
	say "the plan (from memory, the vendor firmware stopped): write $PLAN from the backup, each read back; restart"
	acc_plan R "From memory: $PLAN written from the backup, then the restart."
	if [ "$PP" = 1 ]; then
		_pf=""; for _n in $PLAN; do _pf="$_pf${_pf:+,}$(pp_region "$(stock_name "$_n")" "$(dev_of "$_n")" "$(size_of "$_n")" "the RAM stage" "$DIR/$_n.bin")"; done
		pp_plan restore-finish "[$_pf]" "[]" vendor "" "[]"
	fi
	if [ "$DRY" = 1 ]; then ACC_DRY=1; fi
	if [ "$DRY" = 1 ]; then say "DRY RUN — nothing was written. To write them: sh $0 restore"; exit 0; fi
	ACC_STEP="starting the way back from memory"
	pp_step R start
	launch_stage2 finish
fi
exit 0
