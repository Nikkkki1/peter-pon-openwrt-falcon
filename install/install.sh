#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# install.sh (v5.12) — THE one installer of Peter-Pon (OpenWrt) for a Lantiq Falcon GPON SFP stick (Huawei MA5671A,
# Nokia/Alcatel-Lucent G-010S-P and relatives): run ON the stick, as root, from whatever it runs now:
#
#     sh /tmp/install.sh
#
# It takes the image named on its command line — else /tmp/fw.bin, else the one /tmp/*sysupgrade*.bin; with /tmp/fw.bin
# and a *sysupgrade*.bin both there, or two *sysupgrade*.bin, it refuses until the image is named — and:
#   · on one of OUR Peter-Pon releases (/etc/peterpon_release says PETERPON_REVISION="…", booted from flash), on any slot
#     layout: UPGRADES IN PLACE with OpenWrt's sysupgrade — the settings are kept (`sysupgrade -T`, the running firmware's own
#     image check, first: a refusal there stops it with nothing written; then, on two slots, raising max_kernel_size when the
#     new kernel needs it; when committed_image names the other slot, it says so before writing);
#   · with --free-slot on one of our releases, r708 or newer: hands the image to the running firmware (omng flash_map), which
#     writes it with the settings into the other slot while the module goes on working, then starts it, the settings of that
#     moment with it;
#   · on anything else (vendor stock, a vendor mod, Nokia/ALU stock, another build), or with --free-slot on an older release: writes the image to the UNUSED flash
#     slot, reads it back, points U-Boot at that slot for good (`committed_image`, fixing a `bootcmd` that bypasses the slot
#     choice) and reboots into it. The slot it runs from now is never touched: the closing text prints, with the real slot
#     numbers, the command that goes back to the old firmware and the one that comes back to ours (`fw_setenv`, which every
#     Falcon firmware we know ships as /usr/sbin/fw_setenv — and which this script needs anyway to install).
# WHAT IT DOES, AND WHY IN THIS ORDER. It first reads what the stick runs and what its boot loader will do next, and refuses
#   — before anything is written, with a plain message — whatever it cannot vouch for: a Nokia G-010S-A that g010sa.sh has not
#   converted to the G-010S-P two-slot layout (or one whose boot loader is not the build the firmware knows, 1.3.6.1); a U-Boot
#   settings layout other than ours (/etc/fw_env.config must name two 0x10000 copies at uboot_env+0x0 / +0x40000, and
#   env_offs / env_offs_redund, when set, must agree), since an env written in another layout is not the one U-Boot reads; a
#   boot counter that could switch back to the old firmware by itself (bootlimit / altbootcmd / upgrade_available /
#   bootcount); a boot chain it cannot model; boot settings that already start the free slot it must write (a power cut
#   during the write would leave nothing to start). The slot it runs from comes from what U-Boot told the kernel (/proc/cmdline
#   mtdparts, cross-checked with /proc/mtd), never from `committed_image`, and U-Boot's next choice is MODELLED from the env
#   (bootcmd -> flash_flash -> select_image -> boot_image<N>): a `bootcmd` that boots a slot directly (run boot_image0/1, as
#   some Alcatel-Lucent units ship) never reads `committed_image`, so it becomes `run flash_flash`, the chain the env already
#   holds. Only one of our releases (/etc/peterpon_release states PETERPON_REVISION="…") upgrades in place: every release of
#   ours writes only the slot it booted from, while another build's upgrade script may take a successful write for a
#   failure and never switch. Before a free-slot write it switches off the GPON driver's no-fibre restart (`onu
#   gtc_watchdog_set 0`, this boot only): a vendor firmware turns it on for every calibrated stick, which then restarts about
#   two minutes into every boot without fibre — in the middle of the erase. The free slot is written and read back BEFORE the
#   env is touched, and the env is written last, one variable per write in an order checked for this stick before anything
#   is written (the invariants below), so a stop at any point leaves a stick that boots.
#   Every install commits (there is no boot-once trial: an automatic revert reads as "the new firmware does not work"), and
#   the closing text prints, with the real slot numbers, the command that goes back to the old firmware and the one that
#   comes back to ours. Every run ends with ONE closing account: the outcome (done / nothing was changed / STOPPED PART-WAY /
#   dry run), each change made in the order done (as it was -> as it is, read back), the planned steps it did not reach, the
#   state the stick is left in, what happens next and the one way back.
#
#  THE INVARIANTS — each belongs to one path
#  On every path: mtd0 (U-Boot) is never written, nothing is written before every refusal check has passed, and this script
#  writes the U-Boot env (mtd1 — it also holds this unit's laser calibration goi_config) ONLY with fw_setenv, one variable at
#  a time, each read back.
#  The FREE-SLOT install (any firmware that is not one of our releases booted from flash, or --free-slot on one older than r708):
#    1. It writes ONLY the FREE slot (the one the running system did NOT boot), never the running slot.
#    2. The env is written only after the free slot is written and read back equal to the image. Every prefix of the env
#       writes leaves a normal boot on the running slot, on the verified new one with everything it needs, or on what the env
#       started before the run; the free slot is never written while the env starts it. This is checked on the stick's own
#       env before anything is written (walk_plan), and refused (rc 2, nothing written) when it does not hold.
#  The IN-PLACE upgrade (one of our releases, booted from flash, any slot layout): the RUNNING slot is handed to OpenWrt's
#    sysupgrade, which writes it and keeps the settings; the other slot is not written. Before that hand-over the script's one
#    possible write, on two slots and only after `sysupgrade -T` accepted the image, is max_kernel_size, raised (fw_setenv,
#    read back) when the new kernel needs more than the env allows — a larger value still starts the firmware that runs now.
#  --free-slot on one of our releases, r708 or newer: the running firmware (omng flash_map upgrade, then start) writes the other
#    slot and the boot settings; the script itself writes nothing.
#  The COPY of the running firmware (--free-slot with the image the stick runs, on one of our releases older than r708): the flash
#    engine (omng flash_map copy) writes the other slot; the script itself writes nothing.
#
# USAGE
#   sh install.sh [IMAGE]             install (free slot) or, on one of our Peter-Pon releases, upgrade in place keeping the
#                                     settings (the default); on another Peter-Pon build: the free-slot install
#   sh install.sh [IMAGE] --dry-run   only print what it would do (writes nothing)
#   sh install.sh [IMAGE] --free-slot on Peter-Pon too: into the other image. With r708 or newer the settings go along and the module
#                                     works on during the write, then restarts into it. On an older release the settings are
#                                     NOT carried over; when IMAGE is the firmware it runs: the flash engine's copy instead
#                                     (settings carried, no reboot, the engine's exit code; never on another build)
#      ... --free-slot --no-start      (r708 or newer) only write it: no restart, the running image still starts
#      ... --free-slot --no-settings   (r708 or newer) the new image starts with its own defaults
#      ... --free-slot --replace-other (r708 or newer) needed when the other image holds another firmware, e.g. the vendor's
#   sh install.sh [IMAGE] --backup DIR   (free-slot install) also save mtd0, mtd1, the env and the free slot to DIR first
#   IMAGE = our ...-erofs-sysupgrade.bin; default /tmp/fw.bin, else the only /tmp/*sysupgrade*.bin (refused, rc 2, when
#   /tmp/fw.bin and a *sysupgrade*.bin are both there, or two *sysupgrade*.bin: name the one to install).
#   --go and --fix-bootcmd are accepted and change nothing (installing and fixing bootcmd are what it does anyway); --trial and
#   --commit are refused (rc 3).
#   sh install.sh [IMAGE] [OPTIONS] --machine   the same run, and records for a program on a PC (below)
# MACHINE RECORDS (--machine) — the contract a PC program is written against. Every human line stays exactly as it is; the run
#   ALSO prints on stdout, one per line, "@pp " followed by one JSON object (strings escape backslash, double quote and every
#   control character; no record holds an identity value: no serial, password, LOID or MAC). Without --machine none prints.
#   type     when                                   fields
#   facts    once, after the read-only checks      script, version, board (null: not known), layout {kind two_slots ·
#            (absent when refused before them)      one_slot, mtdparts}, running_slot {id 0 · 1, name image0 · image1}
#                                                   (null: a one-slot layout), target, image {path, bytes, md5,
#                                                   kernel_span}, ours, release, upgrade_in_place, experimental (false),
#                                                   experimental_text (null), backup {required 0, verified [], complete
#                                                   true: this script needs no copy on a PC}, boot_env {name: value}
#   plan     once, before the first write, and     mode (install · upgrade · copy), dry_run, steps [{id, text, done}] in
#            in a dry run                           order (the ids of the step records; done: the run will find the step
#                                                   done and skip it), flash [{region, dev, bytes, md5, by, write}] in
#                                                   order, boot_settings [{key, now, to}] in order, runtime [changes that
#                                                   last until the next restart], backup (the --backup folder, or null),
#                                                   next_boot {id, name} (null: a one-slot layout), restart (script: the
#                                                   run or sysupgrade restarts the stick · none: nothing restarts it),
#                                                   restart_command (null: a restart is never left to the user here),
#                                                   address (null = the address it has now), undo [commands],
#                                                   settings_kept
#   progress while the running firmware writes      id (write_slot), percent (0..100). --free-slot, r708 or newer only
#            the other slot
#   step     at the start and the end of a stage   id (compare · image_test · max_kernel_size · handover · copy · backup ·
#                                                   watchdog · write_slot · write_env · check_env · restart), state (start ·
#                                                   done · failed). copy and restart have no done: what they start ends the
#                                                   run; a stage found done already has no start
#   refused  when it refuses                        code (2 refused · 3 usage), reason (the sentence), command (the one
#                                                   command the sentence names, or null)
#   end      last                                   rc (null when the run ends in another program: handed_to), outcome
#                                                   (done · dry · refused · stopped), heading, changed [lines], not_done
#                                                   [lines], now, next, back (the way back, or null), error, handed_to,
#                                                   verified ([]: the conversion scripts' field)
# EXIT 0 ok · 1 a write/verify failed (the message says what state the unit is in) · 2 refused, nothing written · 3 usage ·
#      129 / 130 / 143 stopped by a signal (HUP / INT / TERM; the closing account says where it stopped). The in-place
#      upgrade ends with 0 once sysupgrade has handed over (whatever the running firmware's sysupgrade said about it), 1 when
#      sysupgrade stopped before that; the free-slot copy ends with the flash engine's own code
#
# THE MODEL'S BASIS: the select_image script of the Huawei and the ALU U-Boot envs (the same chain). fw_setenv and reboot:
# /usr/sbin/fw_setenv and /sbin/reboot on every Falcon firmware, both on its login PATH.
# SHELL NOTE: it runs under `set -e` on old busybox ash (the ALU reference ships 1.19.4) — every function and loop body ends
# in a command that succeeds, never in a `[ … ] && …` list (whether such a list fails a compound under -e varies by shell).

set -eu
# the vendor directory LAST: a stock or older unit keeps its GPON programs there (our image has no such directory)
PATH=/usr/sbin:/usr/bin:/sbin:/bin:/usr/libexec/omci-ng:/opt/lantiq/bin:$PATH
export PATH

ME=install
VERSION=5.12
LOCK=/tmp/ma5671a_flash.lock
MARK=/tmp/ma5671a_mtd.done
MLOG=/tmp/ma5671a_mtd.log
DOFLASH=/tmp/ma5671a_doflash.sh

EXP_UBOOT_HEX=00040000          # mtd "uboot"      256 KiB
EXP_ENV_HEX=00080000            # mtd "uboot_env"  512 KiB (HOLDS goi_config)
EXP_IMG0_HEX=00740000           # image0 at 0xC0000  7424 KiB
EXP_IMG1_HEX=00800000           # image1 at 0x800000 8192 KiB
MAX_KERNEL_INITRAMFS=3145728

say()  { echo "[$ME] $*"; }
# die RC SENTENCE [COMMAND]: COMMAND = the one command the sentence names (the machine record's; the sentence is unchanged)
die()  { echo "[$ME] ERROR: $2" >&2; pp_refused "$1" "$2" "${3:-}"; exit "$1"; }
h2d()  { printf '%d' "0x$1"; }
# imgw NAME: a partition name as a sentence says it ("image1" -> "image 1"; any other name as it is)
imgw() { case "$1" in image[0-9]) printf 'image %s' "${1#image}" ;; *) printf '%s' "$1" ;; esac; }

# ---------------------------------------------------------------- --machine: the records (the table in the header)
# One line each on stdout, "@pp " and a JSON object, printed beside the human lines from the same variables. They go to fd 3, a
# copy of stdout taken here, so that a record made inside a $( ) reaches the reader too; the jobs started in the background
# close it (3>&-). Without --machine PP stays 0: nothing below prints and fd 3 is never opened.
PP=0
for _a in "$@"; do if [ "$_a" = --machine ]; then PP=1; fi; done
PP_SED=""; PP_STEP=""; PP_FACTS=0; PP_SEC=""; PP_HEAD=""; PP_NOW=""; PP_NEXT=""; PP_BACK=""; PP_MSG=""; PP_HANDED=""; PP_EXEC=0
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
	case "$1" in *[.!?]) printf '%s%s' "$_ps1" "$_psr" ;; *) printf '%s%s.' "$_ps1" "$_psr" ;; esac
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
	PP_HEAD=$(pp_sentence "$PP_HEAD"); PP_NOW=$(pp_sentence "$PP_NOW"); PP_NEXT=$(pp_sentence "$PP_NEXT")
	pp_rec end "\"rc\":$_prc,\"outcome\":$(pp_sn "${ACC_KIND:-}"),\"heading\":$(pp_sn "$PP_HEAD"),\"changed\":$(pp_lines "${_ch:-}"),\"not_done\":$(pp_lines "$_pt"),\"now\":$(pp_sn "$PP_NOW"),\"next\":$(pp_sn "$PP_NEXT"),\"back\":$(pp_sn "$PP_BACK"),\"error\":$(pp_sn "$PP_MSG"),\"handed_to\":$(pp_sn "$PP_HANDED"),\"verified\":[]"
	PP=0
	return 0
}

# ---------------------------------------------------------------- the closing account: what THIS run did, on every exit path
# Printed ONCE, after every other message: the outcome; each change made, in the order done, as it was and as it is (read back);
# the planned steps not reached; the state the stick is left in, from what was read back; what happens next and the one way
# back. Each change is recorded when its step has completed and been checked — in this shell, never in a pipeline or a $( )
# (their variables die with them): the env writes, which run in a pipeline, are read back here instead. The EXIT trap prints
# it (a refusal, a failure, set -e, a signal); the ends that never return (exec of the flash engine, the restart) call
# acc_print first, and the hand-over to sysupgrade prints it once sysupgrade has returned (it says which way it went). stdout
# when the run ends with 0, else stderr (beside the error it follows).
ACC_CHANGED=""        # one line per change, in order
ACC_MODE=check        # check (nothing planned yet) · dry · upgrade · copy · slot (the running firmware writes the other one) · install
ACC_STEP=""           # the step running now (named in a STOPPED heading)
ACC_SIG=""            # the signal that ended the run
ACC_SHOWN=0
ACC_FLASH=""          # the free slot's write: started · ok · same · failed · badread
ACC_ENV=0             # 1 once the env writes began
ACC_REBOOT=0          # 1 once the restart was started
ACC_SU=""             # the hand-over to sysupgrade: handed · failed (SU_RC: its exit code)
SU_RC=0
acc_changed() { ACC_CHANGED="${ACC_CHANGED}$1
"; }
# acc_short VALUE: a value as the account shows it (a long one cut, so that every line stays under 100 characters)
acc_short() { if [ "${#1}" -gt 44 ]; then printf '%s...' "$(printf '%s' "$1" | cut -c1-40)"; else printf '%s' "${1:-<unset>}"; fi; }
acc_line() { if [ "$ACC_FD" = 2 ]; then echo "[$ME] $*" >&2; else echo "[$ME] $*"; fi; pp_acc "$*"; }
acc_print() { # RC
	[ "$ACC_SHOWN" = 0 ] || return 0
	ACC_SHOWN=1
	ACC_FD=1; if [ "$1" != 0 ]; then ACC_FD=2; fi
	_ch=$ACC_CHANGED; _todo=""
	if [ -n "${ACC_SAVED:-}" ]; then _ch="  saved in $BACKUP (RAM: lost at a restart): copies of
    $ACC_SAVED
$_ch"; fi
	case "$ACC_FLASH" in
		started) _ch="$_ch  $(imgw "$FREE_NAME"): being erased and written by a job that goes on in the background (not checked)
" ;;
		failed) _ch="$_ch  $(imgw "$FREE_NAME"): erased and written, but the write reported a failure (not usable)
" ;;
		badread) _ch="$_ch  $(imgw "$FREE_NAME"): written, but it does not read back equal to the image (not usable)
" ;;
	esac
	# the env writes: what each planned variable holds NOW (read back), against what it held before this run
	if [ "$ACC_ENV" = 1 ]; then
		_ch=$_ch$(echo "${PLAN:-}" | while read -r _n _v; do
			if [ -z "$_n" ]; then continue; fi
			_o=$(acc_old "$_n"); _g=$(getenv "$_n")
			if [ "$_g" = "$_o" ]; then continue; fi
			if [ "$_g" = "$_v" ]; then echo "  boot setting $_n: $(acc_short "$_o") -> $(acc_short "$_v") (read back)"
			else echo "  boot setting $_n: $(acc_short "$_o") -> $(acc_short "$_g") (read back; $(acc_short "$_v") was meant)"; fi
		done)
		if [ "$1" != 0 ]; then _todo=$(echo "${PLAN:-}" | while read -r _n _v; do
			if [ -n "$_n" ] && [ "$(getenv "$_n")" != "$_v" ]; then echo "  boot setting $_n -> $(acc_short "$_v")"; fi
		done); fi
	elif [ "$ACC_MODE" = install ] && [ "$1" != 0 ]; then
		_todo=$(echo "${PLAN:-}" | while read -r _n _v; do if [ -n "$_n" ]; then echo "  boot setting $_n -> $(acc_short "$_v")"; fi; done)
	fi
	if [ "$ACC_MODE" = install ] && [ "$1" != 0 ]; then
		case "$ACC_FLASH" in ok|same) ;; *) _todo="  $(imgw "$FREE_NAME"): the new firmware, read back equal
$_todo" ;; esac
		_todo="$_todo
  restart into the new firmware"
	fi
	if [ "$ACC_MODE" = slot ] && [ "$1" != 0 ]; then
		case "$ACC_FLASH" in ok) ;; *) _todo="  $(imgw "$FREE_NAME"): the new firmware, read back equal" ;; esac
		if [ "$NO_START" = 0 ]; then _todo="$_todo
  restart into the new firmware"; fi
	fi
	if [ -n "$ACC_SIG" ]; then ACC_KIND=stopped
	elif [ "$1" = 0 ] && [ "$ACC_MODE" = dry ]; then ACC_KIND=dry
	elif [ "$1" = 0 ]; then ACC_KIND=done
	elif [ -z "$_ch" ] && [ "$1" != 1 ]; then ACC_KIND=refused
	else ACC_KIND=stopped; fi
	acc_line "---- what this run did ----"
	case "$ACC_KIND:$ACC_MODE" in
		done:upgrade) acc_line "done: handed over to sysupgrade, which goes on by itself (its end is not seen here)"
			if [ "${SU_RC:-0}" != 0 ]; then
				acc_line "  The \"Command failed ... (Connection failed)\" line above is how the firmware running now reports"
				acc_line "  that hand-over (sysupgrade rc $SU_RC): it is not an error."
			fi ;;
		done:copy) acc_line "done: handed over to the flash engine (its own result follows)" ;;
		done:*) acc_line "done" ;;
		dry:*) acc_line "dry run: nothing was changed on the flash" ;;
		refused:*) acc_line "nothing was changed: the installation was refused" ;;
		*) if [ -n "$ACC_SIG" ]; then acc_line "Stopped part-way: $ACC_SIG${ACC_STEP:+ while $ACC_STEP}"
			else acc_line "Stopped part-way${ACC_STEP:+ while $ACC_STEP}"; fi ;;
	esac
	if [ -z "$_ch" ]; then acc_line "Changed: nothing"
	else acc_line "Changed:"; printf '%s\n' "$_ch" | while IFS= read -r _l; do if [ -n "$_l" ]; then acc_line "$_l"; fi; done; fi
	if [ "$ACC_KIND" = stopped ] && [ -n "$(echo $_todo)" ]; then
		acc_line "Not done:"; printf '%s\n' "$_todo" | while IFS= read -r _l; do if [ -n "$_l" ]; then acc_line "$_l"; fi; done
	fi
	acc_state "$1"
	pp_end "$1"
	return 0
}
# acc_old NAME: what an env variable held before this run's writes (the values read when the plan was made)
acc_old() {
	case "$1" in
		bootcmd) echo "${OLD_BOOTCMD:-}" ;; committed_image) echo "${OLD_COMMITTED:-}" ;; image0_is_valid) echo "${OLD_V0:-}" ;;
		image1_is_valid) echo "${OLD_V1:-}" ;; max_kernel_size) echo "${OLD_MKS:-}" ;; *) echo "" ;;
	esac
}
# acc_state RC: the "Now:" and "Next:" lines — what the stick will start, from what this run read back, and what comes next
acc_state() {
	_backc="${FWS:-fw_setenv} committed_image ${RUN:-?} ; reboot"
	_back="  to go back to the old firmware: $_backc"
	_mode=$ACC_MODE; if [ "$ACC_KIND" = refused ]; then _mode=check; fi
	case "$_mode" in
	check|dry)
		acc_line "Now: as before this run: nothing on the flash or in the boot settings was written."
		if [ "$ACC_MODE" = dry ] && [ "$1" = 0 ]; then acc_line "Next: nothing restarts. To install, run the same command without --dry-run."
		else acc_line "Next: nothing restarts. What to do is said with the refusal."; fi ;;
	upgrade)
		if [ "$1" = 0 ] && [ -z "$ACC_SIG" ] && [ -z "$RUN" ]; then
			acc_line "Now: sysupgrade takes over now with $IMAGE: it writes the module's single firmware image, keeps the"
			acc_line "  settings and restarts. This script does not see its end."
			acc_line "Next: it restarts by itself (about 3 minutes) on the same address. GPON > About on the web page"
			acc_line "  shows the revision it runs then. There is no second firmware image to go back to."
		elif [ "$1" = 0 ] && [ -z "$ACC_SIG" ]; then
			acc_line "Now: sysupgrade takes over now with $IMAGE: it writes image $RUN (the image this firmware runs from),"
			acc_line "  keeps the settings and restarts. This script does not see its end. Image $FREE is not touched."
			if [ "${NEXT_OTHER:-0}" = 1 ]; then
				acc_line "Next: it restarts by itself (about 3 minutes) into image $FREE, which $NX_BY selects — not"
				acc_line "  the new firmware. To start the new firmware then: ${FWS:-fw_setenv} $(start_set "$RUN") ; reboot"
				if [ -n "${ACC_OTHER:-}" ]; then acc_line "  Image $FREE holds \"$ACC_OTHER\" (its header, read now)."
				else acc_line "  Image $FREE holds no firmware image (its header, read now)."; fi
			else
				acc_line "Next: it restarts by itself (about 3 minutes) on the same address. GPON > About on the web page"
				acc_line "  shows the revision it runs then."
				if [ -n "${ACC_OTHER:-}" ]; then
					acc_line "  Image $FREE holds \"$ACC_OTHER\" (its header, read now); to start it instead:"
					PP_BACK="${FWS:-fw_setenv} $(start_set "$FREE") ; reboot"; acc_line "  $PP_BACK"
				else acc_line "  Image $FREE holds no firmware image: there is no second firmware to go back to."; fi
			fi
		else
			_this="this firmware (image $RUN)"; if [ -z "$RUN" ]; then _this="this firmware"; fi
			if [ "${ACC_SU:-}" = failed ]; then acc_line "Now: sysupgrade stopped before it took over; $_this is untouched and starts again at the next"
			else acc_line "Now: sysupgrade was not started; $_this is untouched and starts again at the next"; fi
			acc_line "  power-up. max_kernel_size reads '$(acc_short "$(getenv max_kernel_size)")' (read back)."
			acc_line "Next: nothing restarts. Safest next step: run the same command again."
		fi ;;
	copy)
		acc_line "Now: the flash engine was started: it copies this firmware (image $RUN) with the settings to image $FREE"
		acc_line "  and prints its own result. Image $RUN keeps starting at the next power-up."
		acc_line "Next: no restart. To start the copy once it is done: ${FWS:-fw_setenv} committed_image $FREE ; reboot" ;;
	slot)
		_start="omng flash_map start run --go --settings $SET_FROM"; if [ "$NO_SETTINGS" = 1 ]; then _start="$_start ; reboot"; fi
		case "$ACC_FLASH:$ACC_REBOOT" in
			ok:1) acc_line "Now: image $FREE, the new firmware, starts with this restart, with $SET_WORDS." ;;
			ok:*) acc_line "Now: image $FREE holds the new firmware, read back equal. Image $RUN still starts at the next power-up." ;;
			started:*) acc_line "Now: image $RUN still starts at the next power-up. The running firmware goes on writing image $FREE." ;;
			failed:*) acc_line "Now: image $RUN still starts at the next power-up. Image $FREE does not hold a usable firmware." ;;
			*) acc_line "Now: image $RUN still starts at the next power-up. Image $FREE is as it was." ;;
		esac
		acc_line "  Image $RUN, the firmware that was running, is untouched."
		if [ "$ACC_REBOOT" = 1 ]; then
			acc_line "Next: it restarts by itself now; in about 2 minutes: ssh root@${OUR_IP:-<the same address>}"
			acc_line "$_back"; PP_BACK=$_backc
			if [ "$NO_SETTINGS" = 0 ]; then acc_line "  Does it come back with the old firmware? GPON > Flash says why."; fi
		else case "$ACC_FLASH" in
			ok) acc_line "Next: nothing restarts. To start image $FREE: $_start" ;;
			started) acc_line "Next: nothing restarts. When the write has ended (omng flash_map status), start image $FREE with:"
				acc_line "  $_start" ;;
			*) acc_line "Next: nothing restarts. Safest next step: run the same command again." ;;
		esac; fi ;;
	install)
		if [ "$ACC_ENV" = 1 ]; then
			_nb=$(predict "$(bootmode "$(getenv bootcmd)")" "$(getenv committed_image)" "$(getenv image0_is_valid)" "$(getenv image1_is_valid)")
			case "$_nb" in
				"$FREE") if free_ready_now; then acc_line "Now: image $FREE, the new firmware, starts at the next power-up (read back)."
					else acc_line "Now: the boot settings, read back, start image $FREE at the next power-up without everything it"
						acc_line "  needs (max_kernel_size, addmtdparts$FREE, kernel${FREE}_offs): it would not start."; fi ;;
				"$RUN") acc_line "Now: image $RUN, the old firmware, still starts at the next power-up (read back)." ;;
				*) acc_line "Now: the boot settings, read back, do not say which image starts at the next power-up." ;;
			esac
		else
			case "${NOW_NORMAL:-?}" in
				0|1) acc_line "Now: the boot settings are as they were (none written): image $NOW_NORMAL starts at the next power-up." ;;
				*) acc_line "Now: the boot settings are as they were (none written): the module starts as it did before." ;;
			esac
			case "$ACC_FLASH" in
				ok|same) acc_line "  $(imgw "$FREE_NAME") holds the new firmware, read back equal, but nothing starts it yet." ;;
				started) acc_line "  $(imgw "$FREE_NAME") is still being written by a job that goes on in the background (not checked)." ;;
				failed|badread) acc_line "  $(imgw "$FREE_NAME") does not hold a usable firmware now." ;;
			esac
		fi
		acc_line "  Image $RUN, the firmware that was running, is untouched."
		if [ "$1" = 0 ] && [ "$ACC_REBOOT" = 1 ]; then
			acc_line "Next: it restarts by itself in about a second; in about 2 minutes: ssh root@$OUR_IP"
			acc_line "$_back"; PP_BACK=$_backc
		elif [ "$ACC_FLASH" = started ]; then
			acc_line "Next: nothing restarts. Wait about five minutes for the background write to end, then run the"
			acc_line "  same command again: it reads the image back and goes on."
		else
			acc_line "Next: nothing restarts by itself. Safest next step: run the same command again (it writes only what"
			acc_line "  is missing); if it stops at the same step again, send this output."
		fi ;;
	esac
	return 0
}
# acc_other: what the slot this firmware does NOT run from holds — the name in its uImage header (its first 64 bytes, read),
# or ACC_OTHER empty when it holds no image. The hand-over's way back is stated from this read, never guessed.
acc_other() {
	ACC_OTHER=""
	[ -n "$FREE_DEV" ] || return 0      # one firmware slot: there is no other slot to read
	_h=$(dd if="$FREE_DEV" bs=64 count=1 2>/dev/null | {
		if command -v hexdump >/dev/null 2>&1; then hexdump -v -e '/1 "%02x"' 2>/dev/null
		elif command -v od >/dev/null 2>&1; then od -A n -t x1 -v 2>/dev/null | tr -d ' \n'
		fi; } || true)
	case "$_h" in 27051956*) ;; *) return 0 ;; esac
	_h=$(printf '%s' "$_h" | cut -c65-128)
	while [ -n "$_h" ]; do
		_p=${_h%"${_h#??}"}; _h=${_h#??}
		if [ "$_p" = 00 ]; then break; fi
		_d=$(( 0x$_p ))
		if [ "$_d" -ge 32 ] && [ "$_d" -le 126 ]; then ACC_OTHER="$ACC_OTHER$(printf "\\$(printf '%03o' "$_d")")"; fi
	done
	ACC_OTHER=${ACC_OTHER:-an image without a name}
	return 0
}
acc_exit() { _acc_rc=$?; set +e; acc_print "$_acc_rc"; exit "$_acc_rc"; }
trap acc_exit EXIT
trap 'ACC_SIG=interrupted; exit 130' INT
trap 'ACC_SIG="the terminal closed"; exit 129' HUP
trap 'ACC_SIG="stopped by a TERM signal"; exit 143' TERM
md5of() { md5sum | cut -d' ' -f1; }
is_ipv4() {
	case "$1" in ""|*[!0-9.]*) return 1 ;; esac
	( IFS=.; set -- $1; [ $# -eq 4 ] || exit 1; for o in "$@"; do case "$o" in ""|*[!0-9]*) exit 1;; esac; [ "$o" -le 255 ] || exit 1; done; exit 0 )
}
rd4() {
	_hx=$(dd if="$1" bs=1 skip="$2" count=4 2>/dev/null | {
		if   command -v hexdump >/dev/null 2>&1; then hexdump -v -e '/1 "%02x"' 2>/dev/null
		elif command -v od      >/dev/null 2>&1; then od -A n -t x1 2>/dev/null | sed 's/ //g' | sed -n 1p
		elif command -v xxd     >/dev/null 2>&1; then xxd -p 2>/dev/null | sed -n 1p
		fi
	} || true)
	case "$_hx" in ''|*[!0-9a-fA-F]*) return 0 ;; esac
	if [ ${#_hx} -eq 8 ]; then printf '%d' "0x$_hx"; fi
	return 0
}
usage() {
	if [ "${1:-3}" = 0 ]; then ACC_SHOWN=1; fi      # the help is not a run: no account after it
	cat >&2 <<EOF
$ME v$VERSION — install Peter-Pon (OpenWrt) on a Falcon GPON SFP stick. Run ON the stick, as root:
  sh $0                      install /tmp/fw.bin (unused slot) — or, on one of our Peter-Pon releases,
                             upgrade keeping the settings (another Peter-Pon build gets the unused slot)
  sh $0 --free-slot          on Peter-Pon too: write the unused slot instead. With r708 or newer the settings go along
                             and the module works on meanwhile (--no-start: write only; --no-settings: start with
                             the defaults; --replace-other: when another firmware is in that slot). On an older
                             release the settings are not carried over, except when it is the firmware it already
                             runs: that is copied there WITH the settings, no reboot
  sh $0 IMAGE                the same with another image file
  sh $0 --dry-run            only print what it would do
  sh $0 --backup DIR         save mtd0, mtd1, the env and the unused slot to DIR first
It installs for good and prints how to go back to the old firmware.
EOF
	exit "${1:-3}"
}

# ---------------------------------------------------------------- arguments
IMAGE=""; DRY=0; BACKUP=""; FREE_SLOT=0; NO_START=0; NO_SETTINGS=0; REPLACE=0
while [ $# -gt 0 ]; do
	case "$1" in
		--dry-run|-n) DRY=1 ;;
		--trial|--commit) die 3 "$1 no longer exists: every install now starts the new firmware for good and prints how to go back" ;;
		--free-slot) FREE_SLOT=1 ;;
		--no-start) NO_START=1 ;;
		--no-settings) NO_SETTINGS=1 ;;
		--replace-other) REPLACE=1 ;;
		--go|--fix-bootcmd) ;;                      # accepted, no effect: installing and fixing bootcmd are what it does anyway
		--machine) ;;                               # the records (taken before this loop: PP)
		--backup) shift; [ $# -gt 0 ] || die 3 "--backup needs a directory"; BACKUP="$1" ;;
		--backup=*) BACKUP="${1#--backup=}" ;;
		-h|--help) usage 0 ;;
		-*) die 3 "unknown option $1 (try: sh $0 --help)" "sh $0 --help" ;;
		*) [ -z "$IMAGE" ] || die 3 "more than one image given ($IMAGE, $1)"; IMAGE="$1" ;;
	esac
	shift
done

# Every tool used is checked here — nothing optional is assumed (a stock busybox may lack od/xxd/cmp/tr/…; the reference ALU
# dump ships busybox 1.19.4 with hexdump but no od/xxd). Required: the env tools, md5sum, dd, sed, cut, wc, sleep (+ mtd below).
for t in fw_printenv fw_setenv sed cut wc dd md5sum sleep; do
	command -v "$t" >/dev/null 2>&1 || die 2 "required tool '$t' not found on this firmware — refusing (send the maintainer: busybox --list)" "busybox --list"
done
if command -v id >/dev/null 2>&1; then [ "$(id -u)" = 0 ] || die 2 "must run as root"; fi
FW_PRINTENV=$(command -v fw_printenv); FW_SETENV=$(command -v fw_setenv)
# how the printed ways back name fw_setenv: /usr/sbin/fw_setenv on our firmware and on every Falcon firmware we know (the
# Huawei, Nokia, Zyxel and OEM images and the community firmware — a bare name on each login PATH), so the lines work on either
# firmware; on a firmware that keeps it elsewhere the line names the path this run used.
case "$FW_SETENV" in /usr/sbin/fw_setenv|/usr/bin/fw_setenv|/sbin/fw_setenv|/bin/fw_setenv) FWS=fw_setenv; EITHER="each works on either firmware" ;;
	*) FWS=$FW_SETENV; EITHER="on our firmware the command is plain fw_setenv" ;; esac
getenv() { "$FW_PRINTENV" "$1" 2>/dev/null | sed -n "s/^$1=//p"; }
HEADC=0; if [ "$(printf 'abc' | head -c 2 2>/dev/null || true)" = "ab" ]; then HEADC=1; fi
# readlen <file> <len>: the first <len> bytes to stdout — `head -c` when it works, else two dd's (whole 4 KiB blocks, then the tail)
readlen() {
	if [ "$HEADC" = 1 ]; then head -c "$2" "$1"; return 0; fi
	_q=$(( $2 / 4096 )); _r=$(( $2 % 4096 ))
	dd if="$1" bs=4096 count="$_q" 2>/dev/null
	if [ "$_r" -gt 0 ]; then dd if="$1" bs=1 skip=$(( _q * 4096 )) count="$_r" 2>/dev/null; fi
	return 0
}
# start_set N: the boot setting that makes slot N start, as fw_setenv takes it — on a boot command that starts one slot directly
# (run boot_image0/1; committed_image is not read then) that command itself
start_set() {
	case "$(getenv bootcmd)" in
		"run boot_image0"|"run boot_image1") printf "bootcmd 'run boot_image%s'" "$1" ;;
		*) printf 'committed_image %s' "$1" ;;
	esac
}
mtd_line() { sed -n "s/^\(mtd[0-9]*\): \([0-9a-fA-F]*\) [0-9a-fA-F]* \"$1\"\$/\1 \2/p" /proc/mtd; }
setenv_rb() { # name value — write one variable, read it back
	"$FW_SETENV" "$1" "$2"
	_got=$(getenv "$1")
	[ "$_got" = "$2" ] || die 1 "fw_setenv $1 did not take (read back '${_got}')"
	say "  $1 = $2 (read back OK)"
}
# ub_hex VALUE: the number U-Boot reads from a `sf read` size, in decimal — nothing when U-Boot would refuse or misread it.
# U-Boot 2011.12's simple_strtoul(arg, &end, 16) over the whole word: an optional "0x" (lowercase x, before a hex
# digit), then hex digits; "0X…" or any other byte stops it (`sf read` refuses); above 0xFFFFFFFF it wraps (co_uboot.h
# cu_uboot_hex). Both forms are in the field: 180000 (stock) and 0x400000 (another unit).
ub_hex() {
	_h=$1
	case "$_h" in 0x[0-9a-fA-F]*) _h=${_h#0x} ;; esac
	case "$_h" in ""|*[!0-9a-fA-F]*) return 0 ;; esac
	while [ "${#_h}" -gt 1 ] && [ "${_h#0}" != "$_h" ]; do _h=${_h#0}; done
	if [ "${#_h}" -le 8 ]; then printf '%d' "0x$_h"; fi
}
# mks_read: MKS_CUR_HEX = the env's max_kernel_size as written, MKS_CUR = what U-Boot reads from it (0 when unset or
# unreadable), MKS_PFX = "0x" when the env writes it that way — a raised value keeps the env's own form
mks_read() {
	MKS_CUR_HEX=$(getenv max_kernel_size); MKS_CUR=$(ub_hex "$MKS_CUR_HEX"); MKS_PFX=""
	if [ -z "$MKS_CUR" ]; then MKS_CUR=0; else case "$MKS_CUR_HEX" in 0x*) MKS_PFX=0x ;; esac; fi
}

# ---------------------------------------------------------------- the machine records' facts and plan (install.sh's)
PP_BOARD=""
# pp_env NAME: a boot setting as this run read it (the variable it decided from when there is one, else the env)
pp_env() {
	case "$1" in
		bootcmd) printf '%s' "${BOOTCMD-$(getenv bootcmd)}" ;; flash_flash) printf '%s' "${FLASH_FLASH-$(getenv flash_flash)}" ;;
		select_image) printf '%s' "${SELECT-$(getenv select_image)}" ;; boot_image) printf '%s' "${BOOT_IMAGE-$(getenv boot_image)}" ;;
		committed_image) printf '%s' "${COMMITTED-$(getenv committed_image)}" ;; image0_is_valid) printf '%s' "${V0-$(getenv image0_is_valid)}" ;;
		image1_is_valid) printf '%s' "${V1-$(getenv image1_is_valid)}" ;; max_kernel_size) printf '%s' "${MKS_CUR_HEX-$(getenv max_kernel_size)}" ;;
		*) getenv "$1" ;;
	esac
	return 0
}
# the boot settings a plan of this script depends on — never an identity variable
PP_ENV_NAMES="bootcmd flash_flash select_image boot_image boot_image0 boot_image1 kernel0_from_sf kernel1_from_sf committed_image image0_is_valid image1_is_valid max_kernel_size kernel0_offs kernel1_offs addmtdparts0 addmtdparts1 ipaddr flash_bad ver"
pp_facts() { # TARGET: once, after the read-only checks
	[ "$PP" = 1 ] && [ "$PP_FACTS" = 0 ] || return 0
	PP_FACTS=1
	_pe=""; for _k in $PP_ENV_NAMES; do _pe="$_pe${_pe:+,}$(pp_s "$_k"):$(pp_sn "$(pp_env "$_k")")"; done
	_pk=two_slots; if [ "$ONE_SLOT" = 1 ]; then _pk=one_slot; fi
	pp_rec facts "\"script\":\"install.sh\",\"version\":$(pp_s "$VERSION"),\"board\":$(pp_sn "$PP_BOARD"),\"layout\":{\"kind\":\"$_pk\",\"mtdparts\":$(pp_sn "$MP")},\"running_slot\":$(pp_slot "$RUN"),\"target\":$(pp_sn "$1"),\"image\":{\"path\":$(pp_s "$IMAGE"),\"bytes\":$(pp_n "$IMG_SIZE"),\"md5\":$(pp_sn "$(pp_md5)"),\"kernel_span\":$(pp_n "${KSPAN:-}")},\"ours\":$(pp_b "$OURS"),\"release\":$(pp_sn "$_rev"),\"upgrade_in_place\":$(pp_b "$UPGRADE"),\"experimental\":false,\"experimental_text\":null,\"backup\":{\"required\":0,\"verified\":[],\"complete\":true},\"boot_env\":{$_pe}"
}
# pp_md5: the image's md5 — the free-slot install's own (IMG_MD5) once it has it; before that (the in-place upgrade, the copy)
# read for the record alone
pp_md5() { if [ -n "${IMG_MD5:-}" ]; then printf '%s' "$IMG_MD5"; else md5sum "$IMAGE" | cut -d' ' -f1; fi; }
# pp_plan MODE FLASH SETTINGS RUNTIME NEXT_BOOT RESTART ADDRESS UNDO KEPT STEPS: once, before the first write (and in a dry
# run); FLASH / SETTINGS / RUNTIME / UNDO / STEPS are JSON lists already, NEXT_BOOT a slot number or empty, RESTART script ·
# none, KEPT 0 / 1
pp_plan() {
	[ "$PP" = 1 ] || return 0
	pp_rec plan "\"mode\":\"$1\",\"dry_run\":$(pp_b "$DRY"),\"steps\":${10},\"flash\":$2,\"boot_settings\":$3,\"runtime\":$4,\"backup\":$(pp_sn "$BACKUP"),\"next_boot\":$(pp_slot "$5"),\"restart\":\"$6\",\"restart_command\":null,\"address\":$(pp_sn "$7"),\"undo\":$8,\"settings_kept\":$(pp_b "$9")"
}
# pp_slot N: a slot as {id, name} (its number, and image<N> as the lines name it), null when N is not 0 / 1
pp_slot() { case "$1" in 0|1) printf '{"id":%s,"name":"image%s"}' "$1" "$1" ;; *) printf 'null' ;; esac; }
# pp_st ID TEXT DONE: one planned step {id, text, done} (DONE 0 / 1), with a comma before it when PP_SC is one (the caller
# sets PP_SC after the first: a $( ) cannot)
pp_st() { printf '%s{"id":%s,"text":%s,"done":%s}' "$PP_SC" "$(pp_s "$1")" "$(pp_s "$2")" "$(pp_b "$3")"; }
# pp_region NAME DEV BY WRITE: one flash region of a plan (the image file's bytes and md5)
pp_region() { printf '[{"region":%s,"dev":%s,"bytes":%s,"md5":%s,"by":%s,"write":%s}]' "$(pp_s "$1")" "$(pp_sn "$2")" "$(pp_n "$IMG_SIZE")" "$(pp_sn "$(pp_md5)")" "$(pp_s "$3")" "$(pp_b "$4")"; }
# pp_settings: the free-slot install's env writes, PLAN in its order, each with what it holds now (acc_old: the account's own)
pp_settings() {
	_ps=""
	while read -r _n _v; do
		if [ -z "$_n" ]; then continue; fi
		_ps="$_ps${_ps:+,}{\"key\":$(pp_s "$_n"),\"now\":$(pp_sn "$(acc_old "$_n")"),\"to\":$(pp_s "$_v")}"
	done <<EOF
$PLAN
EOF
	printf '[%s]' "$_ps"
}
pp_list1() { if [ -z "$1" ]; then printf '[]'; else printf '[%s]' "$(pp_s "$1")"; fi; }

# ---------------------------------------------------------------- the Nokia G-010S-A: only once converted
# The Nokia G-010S-A (a CIG board): U-Boot 2015.04-lantiq-gpon-1.3.6.1; two 6 MiB slots
# then Nokia's configfs / logfs / ri / sfp / ribackup; a select_image that picks the slot from commit / next_active (a one-shot
# trial when they differ), not committed_image; and a boot counter inside U-Boot's bootm (env boot_fail, saved at every start:
# at 8 it moves next_active / commit to the other slot and marks this one invalid). Our image does not fit its slots, so an
# UNCONVERTED A is refused on ANY one of its three marks, before any write: the boot loader's own version, its commit /
# next_active slot choice (gone when an MA5671A-line community sysupgrade rewrote select_image — the other two marks stay),
# Nokia's partitions in the map. A CONVERTED one (g010sa.sh convert: the G-010S-P / MA5671A two-slot map, the MA5671A
# select_image with `setenv boot_fail 0` before its exit — so the counter never reaches 8 — and kernel1_offs 0x800000) is
# installed as a G-010S-P; a converted env whose select_image lost the counter's reset is refused (its boot loader would switch
# slots by itself after eight starts).
cig_check() {
	_seen=""; _cig=0; _map=0
	case "$(getenv ver)" in *"U-Boot 2015.04-lantiq-gpon-1.3"*) _cig=1; _seen="$_seen, U-Boot 2015.04" ;; esac
	_sel=$(getenv select_image)
	case "$_sel" in *'$next_active'*'$commit;'*|*'$next_active'*'$commit '*) _seen="$_seen, a commit / next_active slot choice" ;; esac
	case " $(cat /proc/cmdline) " in *"(configfs)"*"(ribackup)"*) _map=1 ;; esac
	if [ -n "$(mtd_line configfs)" ] && [ -n "$(mtd_line ribackup)" ]; then _map=1; fi
	if [ "$_map" = 1 ]; then _seen="$_seen, Nokia's configfs and ribackup partitions"; fi
	[ -n "$_seen" ] || return 0
	_conv=0
	case "$_sel" in *'setenv c_img $committed_image'*'image1_is_valid = 0'*'setenv boot_fail 0;exit 0') _conv=1 ;; esac
	if [ "$_cig" = 1 ] && [ "$_seen" = ", U-Boot 2015.04" ]; then
		# the one build the firmware's board table knows (omng_board_gen.h): another 1.3.x would start on the default row's pins
		case "$(getenv ver)" in *"U-Boot 2015.04-lantiq-gpon-1.3.6.1 ("*) ;; *) die 2 "this Nokia G-010S-A's boot loader build ($(getenv ver)) is not the one Peter-Pon knows (1.3.6.1): the firmware would start it with the wrong pins. Nothing was written. Send this line with the report so it can be added." ;; esac
		[ "$_conv" = 1 ] || die 2 "this Nokia G-010S-A is converted, but its boot loader would switch images by itself after eight starts (select_image lost its boot counter reset). Nothing was written. Run: sh g010sa.sh convert (it puts the reset back)" "sh g010sa.sh convert"
		[ "$(getenv kernel1_offs)" = 0x800000 ] || die 2 "this Nokia G-010S-A's boot loader reads image 1 at $(getenv kernel1_offs), not 0x800000: the conversion is incomplete. Nothing was written. Run: sh g010sa.sh status" "sh g010sa.sh status"
		say "a Nokia G-010S-A converted to the two-slot layout: installing as on a G-010S-P"
		PP_BOARD="Nokia G-010S-A, converted to the two-slot layout"
		return 0
	fi
	if [ "$_cig" = 1 ] && [ "$_conv" = 1 ] && [ "$(getenv addmtdparts0)" = "setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)" ]; then
		die 2 "this Nokia G-010S-A's conversion is written but not started yet: reboot, then run install.sh again. Nothing was written." "reboot"
	fi
	die 2 "this module is a Nokia G-010S-A (${_seen#, }). Peter-Pon needs its flash converted first (its images are 6 MiB and its boot loader switches images by itself): see G010SA.txt and g010sa.sh, which keep a backup to go back. Nothing was written."
}
cig_check

# ---------------------------------------------------------------- which path: one of our releases upgrades in place
# Our own firmware, booted from flash (the EROFS /rom — a RAM boot also carries mtdparts=, and its sysupgrade would write the
# slot named "linux"), upgrades in place unless --free-slot asks for the free-slot install (--backup needs --free-slot).
# "Our own" is what the unit states: /etc/peterpon_release holds PETERPON_REVISION="…", the release file's KEY="VALUE" form.
# It is decided here, before any slot arithmetic: sysupgrade writes the partition the kernel calls "linux" at its real size on
# any layout (two slots at the factory sizes, a boundary moved on the Flash page, one slot) and judges the image against it
# with its own check. The slot sizes, the free slot and the env layout below are needs of the free-slot install only.
OURS=0; _rev=""
if [ -f /etc/peterpon_release ] && grep -q '^PETERPON_REVISION="[^"][^"]*"$' /etc/peterpon_release; then
	OURS=1
	_rev=$(sed -n 's/^PETERPON_REVISION="\(.*\)"$/\1/p' /etc/peterpon_release | sed -n 1p)
fi
UPGRADE=0
if [ "$OURS" = 1 ] && [ "$FREE_SLOT" = 0 ] \
   && grep -q '^[^ ]* /rom erofs ' /proc/mounts && command -v sysupgrade >/dev/null 2>&1; then UPGRADE=1; fi
# With r708 or newer our firmware writes an image into its other slot itself: --free-slot hands the image over, below (ENGINE).
ENGINE=0; _rn=0
case "$_rev" in r[0-9]*) _rn=${_rev#r}; _rn=${_rn%%[!0-9]*} ;; esac
if [ "$FREE_SLOT" = 1 ] && [ "$OURS" = 1 ] && [ "$_rn" -ge 708 ] && grep -q '^[^ ]* /rom erofs ' /proc/mounts \
   && command -v omng >/dev/null 2>&1 && command -v jsonfilter >/dev/null 2>&1; then ENGINE=1; fi
if [ "$ENGINE" = 0 ] && [ "$NO_START$NO_SETTINGS$REPLACE" != 000 ]; then
	die 3 "--no-start, --no-settings and --replace-other go with --free-slot on a module that runs Peter-Pon r708 or newer"
fi

# ---------------------------------------------------------------- the running slot: what U-Boot told the kernel
# The partition named "linux" is the running one, and its sibling's name says which slot that is: image1 beside it, image0
# runs; image0 beside it, image1 runs; neither, the module has one firmware slot.
RUN=""; ONE_SLOT=0
MP=""; for w in $(cat /proc/cmdline); do case "$w" in mtdparts=*) MP=${w#mtdparts=} ;; esac; done
case "$MP" in
	*"(linux)"*"(image1)"*) RUN=0 ;;
	*"(image0)"*"(linux)"*) RUN=1 ;;
esac
case "$RUN:$MP" in :*"(linux)"*) case "$MP" in *"(image0)"*|*"(image1)"*) ;; *) ONE_SLOT=1 ;; esac ;; esac
if [ "$ONE_SLOT" = 1 ] && [ "$UPGRADE" = 0 ]; then
	if [ "$OURS" = 1 ] && [ "$FREE_SLOT" = 1 ]; then
		die 2 "this module has a single firmware image: there is no other image to install into, so --free-slot cannot be done here. Without --free-slot, install.sh upgrades the running firmware in place (it keeps the settings). Nothing was written." "sh $0"
	fi
	die 2 "this module has a single firmware image: there is no other image to install into. To upgrade the firmware it runs: sysupgrade /tmp/<the .bin file> (it keeps the settings). Nothing was written." "sysupgrade /tmp/<the .bin file>"
fi
[ -n "$RUN" ] || [ "$ONE_SLOT" = 1 ] || die 2 "the kernel command line names no booted image (mtdparts= without linux/image0/image1) — not a flash boot of the expected layout; refusing"
FREE=""; FREE_NAME=""; FREE_DEV=""; FREE_SIZE_HEX=""; FREE_SIZE=0
if [ -n "$RUN" ]; then
	FREE=$((1 - RUN))
	FREE_NAME="image$FREE"
	FREE_LINE=$(mtd_line "$FREE_NAME")
	[ -n "$FREE_LINE" ] || [ "$UPGRADE" = 1 ] || die 2 "/proc/mtd has no \"$FREE_NAME\" although the kernel was booted from image $RUN — refusing"
	if [ -n "$FREE_LINE" ]; then
		FREE_DEV="/dev/$(echo "$FREE_LINE" | cut -d' ' -f1)"
		FREE_SIZE_HEX=$(echo "$FREE_LINE" | cut -d' ' -f2)
		FREE_SIZE=$(h2d "$FREE_SIZE_HEX")
	fi
fi
[ -n "$(mtd_line linux)" ] || die 2 "/proc/mtd has no \"linux\" (the running image) — refusing"

command -v mtd >/dev/null 2>&1 || die 2 "mtd not found"
MTD=$(command -v mtd)

# ---------------------------------------------------------------- the image (default /tmp/fw.bin, else the one *sysupgrade*.bin)
if [ -z "$IMAGE" ]; then
	# /tmp/fw.bin beside an uploaded *sysupgrade*.bin: which one is meant cannot be told — refused, as two *sysupgrade*.bin are
	for f in /tmp/*sysupgrade*.bin; do if [ -f "$f" ] && [ -f /tmp/fw.bin ]; then die 2 "there are /tmp/fw.bin and $f — name the one to install: sh $0 /tmp/<file>.bin" "sh $0 /tmp/<file>.bin"; fi; done
	if [ -f /tmp/fw.bin ]; then IMAGE=/tmp/fw.bin
	else
		_n=0
		for f in /tmp/*sysupgrade*.bin; do if [ -f "$f" ]; then _n=$((_n + 1)); IMAGE=$f; fi; done
		if [ "$_n" -gt 1 ]; then die 2 "there are $_n *sysupgrade*.bin files in /tmp — name the one to install: sh $0 /tmp/<file>.bin" "sh $0 /tmp/<file>.bin"; fi
		[ "$_n" = 1 ] || die 2 "no firmware found: copy Peter-Pon's ...-erofs-sysupgrade.bin to the module as /tmp/fw.bin first (from your PC: scp -O <file>.bin root@<stick-ip>:/tmp/fw.bin)" "scp -O <file>.bin root@<stick-ip>:/tmp/fw.bin"
	fi
fi
[ -f "$IMAGE" ] && [ -r "$IMAGE" ] || die 2 "image '$IMAGE' does not exist or is not readable"

# ---------------------------------------------------------------- layout (the free-slot install's need)
chk_part() {
	_l=$(mtd_line "$1"); [ -n "$_l" ] || die 2 "layout: no partition named \"$1\" — refusing"
	_g=$(echo "$_l" | cut -d' ' -f2); [ "$_g" = "$2" ] || die 2 "layout: \"$1\" is 0x$_g, expected 0x$2 — refusing"
}
# slot_size NAME SIZE-HEX EXPECTED-HEX: a slot at a size other than the factory one = a moved slot boundary
slot_size() {
	[ "$2" != "$3" ] || return 0
	_on=""; if [ "$OURS" = 1 ] && [ "$FREE_SLOT" = 1 ]; then _on=" Without --free-slot, install.sh upgrades the running firmware in place on this layout (it keeps the settings)."; fi
	die 2 "the image boundary is not the factory one ($1 is 0x$2, the factory size 0x$3): the --free-slot install needs the factory layout (image 0 7424 KiB, image 1 8192 KiB).$_on Nothing was written."
}
if [ "$UPGRADE" = 0 ] && [ "$ENGINE" = 0 ]; then
	chk_part uboot "$EXP_UBOOT_HEX"; chk_part uboot_env "$EXP_ENV_HEX"
	if [ "$FREE" = 0 ]; then EXP_FREE_HEX=$EXP_IMG0_HEX; EXP_RUN_HEX=$EXP_IMG1_HEX; else EXP_FREE_HEX=$EXP_IMG1_HEX; EXP_RUN_HEX=$EXP_IMG0_HEX; fi
	slot_size "$FREE_NAME" "$FREE_SIZE_HEX" "$EXP_FREE_HEX"
	slot_size "image$RUN" "$(mtd_line linux | cut -d' ' -f2)" "$EXP_RUN_HEX"
fi
UBOOT_DEV="/dev/$(mtd_line uboot | cut -d' ' -f1)"
ENV_DEV="/dev/$(mtd_line uboot_env | cut -d' ' -f1)"

# ---------------------------------------------------------------- the U-Boot settings layout
# OUR firmware reads and writes the env as TWO copies at uboot_env+0x0 and +0x40000, 0x10000 bytes each (the layout of every
# Huawei / ALU / Nokia unit seen so far). On a stick whose U-Boot keeps it elsewhere, our first env write could make U-Boot boot
# an older copy — or, with upstream tools, write a blank env over this unit's calibration. So the stick's own config, and
# U-Boot's own idea of where the env is, must match ours before anything is written.
hexnum() { case "$1" in 0x*|0X*) echo $(( $1 ));; [0-9a-fA-F]*) echo $(( 0x$1 ));; *) echo -1;; esac; }
envcfg_check() {
	[ -r /etc/fw_env.config ] || die 2 "this firmware has no /etc/fw_env.config: the U-Boot settings layout cannot be checked — refusing. Send the maintainer: cat /proc/mtd ; fw_printenv | cut -d= -f1" "cat /proc/mtd ; fw_printenv | cut -d= -f1"
	_n=0; _offs=""
	while read -r _d _o _s _rest; do
		case "$_d" in ''|'#'*) continue ;; esac
		_n=$(( _n + 1 ))
		case "$_d" in "$ENV_DEV") ;; *) die 2 "/etc/fw_env.config names $_d, not $ENV_DEV (uboot_env) — an env layout this script does not know; refusing. Send the maintainer: cat /etc/fw_env.config /proc/mtd" "cat /etc/fw_env.config /proc/mtd" ;; esac
		case "$_o$_s" in *[!0-9a-fA-FxX]*) die 2 "/etc/fw_env.config line '$_d $_o $_s' is not numeric — refusing" ;; esac
		[ "$(( _s ))" = $(( 0x10000 )) ] || die 2 "/etc/fw_env.config: env size $_s, ours is 0x10000 — refusing. Send the maintainer: cat /etc/fw_env.config" "cat /etc/fw_env.config"
		_offs="$_offs $(( _o ))"
	done < /etc/fw_env.config
	case "$_n:$_offs" in "2: 0 $(( 0x40000 ))"|"2: $(( 0x40000 )) 0") ;;
		*) die 2 "/etc/fw_env.config holds $_n env cop(ies) at$_offs — ours are two, at 0x0 and 0x40000; refusing. Send the maintainer: cat /etc/fw_env.config /proc/mtd" "cat /etc/fw_env.config /proc/mtd" ;; esac
	for _v in env_offs:$(( 0x40000 )) env_offs_redund:$(( 0x80000 )); do
		_x=$(getenv "${_v%%:*}")
		[ -z "$_x" ] || [ "$(hexnum "$_x")" = "${_v#*:}" ] || die 2 "U-Boot keeps its env elsewhere (${_v%%:*}=$_x) — refusing"
	done
	for _v in bootlimit altbootcmd upgrade_available bootcount; do
		[ -z "$(getenv $_v)" ] || die 2 "U-Boot has '$_v' (a boot counter that can switch back to the old firmware by itself) — this script does not know that logic; refusing. Send the maintainer: fw_printenv | cut -d= -f1" "fw_printenv | cut -d= -f1"
	done
	return 0
}
# (the in-place upgrade runs it only before its own env write, max_kernel_size, below)
if [ "$UPGRADE" = 0 ] && [ "$ENGINE" = 0 ]; then envcfg_check; fi

# ---------------------------------------------------------------- the image's own checks (no cmp/od needed: md5 of the bytes)
IMG_SIZE=$(wc -c < "$IMAGE" | sed 's/[^0-9]//g')
[ "$IMG_SIZE" -gt 4096 ] || die 2 "'$IMAGE' is only $IMG_SIZE B — not a firmware image"
# uImage magic 0x27051956 at the start
[ "$(dd if="$IMAGE" bs=4 count=1 2>/dev/null | md5of)" = "$(printf '\047\005\031\126' | md5of)" ] \
	|| die 2 "'$IMAGE' is not a uImage — not a flashable image (it must be our ...-erofs-sysupgrade.bin)"
# the sysupgrade metadata trailer (fwtool "FWx0") in the last 16 bytes: a copy cut short loses it
[ "$(dd if="$IMAGE" bs=1 skip=$(( IMG_SIZE - 16 )) count=4 2>/dev/null | md5of)" = "$(printf 'FWx0' | md5of)" ] \
	|| die 2 "'$IMAGE' has no sysupgrade trailer at its end — the copy is incomplete or it is not our sysupgrade image; copy it again"
IHSIZE=$(rd4 "$IMAGE" 12)
if [ -n "$IHSIZE" ]; then
	KSPAN=$((64 + IHSIZE))
	[ "$KSPAN" -le "$MAX_KERNEL_INITRAMFS" ] || die 2 "this looks like the RAM/initramfs image — flash the ...-erofs-sysupgrade.bin"
	[ "$KSPAN" -lt "$IMG_SIZE" ] || die 2 "the image has no rootfs after the kernel — not a sysupgrade image"
else
	KSPAN=""
fi
# ---------------------------------------------------------------- UPGRADE: one of our releases from flash -> sysupgrade, settings kept
# Taken on any slot layout (decided above, with OURS and UPGRADE). Anything else takes the free-slot install, whose every need
# (fw_printenv / fw_setenv, mtd, /proc/mtd and the kernel's mtdparts= in our layout, /etc/fw_env.config in our env layout) was
# checked above — a missing one has refused already (rc 2, nothing written).
# On one firmware slot this script writes no env variable: sysupgrade's own check sets max_kernel_size there, and only when
# the module's boot command reads it.
if [ "$UPGRADE" = 1 ] && [ -n "$BACKUP" ]; then die 3 "--backup belongs to the free-slot install — add --free-slot (an in-place upgrade keeps the other image as it is)"; fi
if [ "$UPGRADE" = 1 ]; then
	mks_read
	MKS_SET=""
	if [ -n "$KSPAN" ] && [ "$MKS_CUR" -lt "$KSPAN" ] && [ "$ONE_SLOT" = 0 ]; then MKS_SET=$MKS_PFX$(printf '%x' $(( ((KSPAN * 11 / 10) + 65535) / 65536 * 65536 ))); fi
	if [ -n "$MKS_SET" ]; then envcfg_check; fi
	# which slot the boot loader starts next: committed_image, or a boot command that starts one slot directly, naming the other
	# slot is said before anything is written
	NEXT_OTHER=0; NX_BY=committed_image; _nx=$(getenv committed_image)
	case "$(getenv bootcmd)" in "run boot_image"[01]) NX_BY=bootcmd; _nx=$(getenv bootcmd); _nx=${_nx#run boot_image} ;; esac
	if [ -n "$RUN" ] && [ "$_nx" = "$FREE" ]; then NEXT_OTHER=1; fi
	PP_TG=linux; if [ -n "$RUN" ]; then PP_TG=image$RUN; fi
	pp_facts "$PP_TG"
	if [ "$ONE_SLOT" = 1 ]; then
		say "this stick runs Peter-Pon ${_rev:-?} from its one firmware slot: upgrading it in place with sysupgrade — your settings are kept"
	else
		say "this stick runs Peter-Pon ${_rev:-?} from image$RUN: upgrading it in place with sysupgrade — your settings are kept"
	fi
	if [ -n "$MKS_SET" ]; then say "  first: max_kernel_size ${MKS_CUR_HEX:-<unset>} -> $MKS_SET (the new kernel is $KSPAN B)"; fi
	if [ "$NEXT_OTHER" = 1 ]; then
		say "NOTE: the boot loader's $NX_BY is $(getenv "$NX_BY"): the restart after this upgrade starts the firmware in image$FREE,"
		say "  not the one written now to image$RUN. To start the new firmware, select image$RUN first (GPON > Flash, or:"
		say "  $FWS $(start_set "$RUN")), or after that restart: $FWS $(start_set "$RUN") ; reboot"
	fi
	# the running firmware's own image check first (sysupgrade -T: the platform's check, no flash written), before the dry
	# run's verdict and before any boot-setting write
	pp_step image_test start
	if _t=$(sysupgrade -T "$IMAGE" 2>&1); then _trc=0; else _trc=$?; fi
	if [ "$_trc" != 0 ]; then
		printf '%s\n' "$_t" | while IFS= read -r _l; do echo "[$ME]   sysupgrade -T: $_l" >&2; done
		die 2 "the firmware this module runs refuses this image (sysupgrade -T, rc $_trc). Nothing was written."
	fi
	say "sysupgrade -T (the running firmware's own image check) accepts this image"
	pp_step image_test done
	if [ "$PP" = 1 ]; then
		# the plan: the running slot by sysupgrade (settings kept), max_kernel_size first when it is raised; the way back
		# is the other slot when its header (read now, as the account reads it) names an image
		_pset="[]"; if [ -n "$MKS_SET" ]; then _pset="[{\"key\":\"max_kernel_size\",\"now\":$(pp_sn "$MKS_CUR_HEX"),\"to\":$(pp_s "$MKS_SET")}]"; fi
		acc_other || true
		_pun="[]"; if [ "$NEXT_OTHER" = 0 ] && [ -n "$ACC_OTHER" ]; then _pun=$(pp_list1 "$FWS $(start_set "$FREE") ; reboot"); fi
		_pnb=$RUN; if [ "$NEXT_OTHER" = 1 ]; then _pnb=$FREE; fi
		PP_SC=""; _pst=""
		if [ -n "$MKS_SET" ]; then _pst=$(pp_st max_kernel_size "The boot setting max_kernel_size raised to $MKS_SET, read back." 0); PP_SC=,; fi
		_pst="[$_pst$(pp_st handover "The upgrade (sysupgrade) writes $(imgw "$PP_TG"), keeps the settings and restarts the module." 0)]"
		pp_plan upgrade "$(pp_region "$PP_TG" "/dev/$(mtd_line linux | cut -d' ' -f1)" sysupgrade 1)" "$_pset" "[]" "$_pnb" script "" "$_pun" 1 "$_pst"
	fi
	if [ "$DRY" = 1 ]; then ACC_MODE=dry; else ACC_MODE=upgrade; ACC_STEP="raising max_kernel_size"; fi
	if [ "$DRY" = 1 ]; then say "dry run — nothing written (sysupgrade -T accepted the image; would run: sysupgrade $IMAGE)"; exit 0; fi
	if [ -n "$MKS_SET" ]; then pp_step max_kernel_size start; fi
	if [ -n "$MKS_SET" ]; then setenv_rb max_kernel_size "$MKS_SET"; fi
	if [ -n "$MKS_SET" ]; then acc_changed "  boot setting max_kernel_size: ${MKS_CUR_HEX:-<unset>} -> $MKS_SET (read back)"; fi
	if [ -n "$MKS_SET" ]; then pp_step max_kernel_size done; fi
	if [ "$NEXT_OTHER" = 1 ]; then
		say "writing and rebooting by itself (about 3 minutes); this connection closes now. It restarts into image$FREE (see the NOTE above)."
	else
		say "writing and rebooting by itself (about 3 minutes); this connection closes now. It comes back on the same address."
	fi
	acc_other || true
	# The hand-over. sysupgrade asks procd (ubus call system sysupgrade), and procd starts its upgrader in its own place
	# without answering: the call's connection drops, and that drop IS the hand-over. How the firmware running now reports
	# it is that firmware's sysupgrade's: a current OpenWrt's ends with rc 0 and says nothing; an older one's ubus prints
	# "Command failed: ... (Connection failed)" and its sysupgrade ends with rc
	# 10, or 246 (-10) when its error output is not a terminal. Those are the hand-over too; any other rc is sysupgrade
	# stopping before it handed over (its lines above). The run therefore waits for sysupgrade and closes with what
	# happened, instead of ending on the old firmware's message and exit code. A dropped connection during the hand-over
	# (HUP) stops neither this shell nor sysupgrade, which inherits the ignored signal.
	ACC_STEP="handing over to sysupgrade"
	PP_HANDED=sysupgrade; pp_step handover start
	trap '' HUP
	if sysupgrade "$IMAGE"; then SU_RC=0; else SU_RC=$?; fi
	case "$SU_RC" in
		0|10|246) ACC_SU=handed; pp_step handover done ;;
		*) ACC_SU=failed; echo "[$ME] ERROR: sysupgrade stopped with rc $SU_RC before it took over (its lines above)" >&2; exit 1 ;;
	esac
	acc_print 0 || true      # (errexit off inside it: an account that fails never stops the run)
	exit 0
fi
# ---------------------------------------------------------------- the --backup DIR copies and the new firmware's address
# save_backup: U-Boot, the boot settings and the slot about to be written into DIR (read only)
save_backup() {
	pp_step backup start
	mkdir -p "$BACKUP" || die 2 "cannot create $BACKUP"
	dd if="$ENV_DEV" of="$BACKUP/mtd_uboot_env.bin" bs=65536 2>/dev/null || die 2 "backup of $ENV_DEV failed"
	ACC_SAVED="the boot settings"
	dd if="$UBOOT_DEV" of="$BACKUP/mtd_uboot.bin" bs=65536 2>/dev/null || die 2 "backup of $UBOOT_DEV failed"
	ACC_SAVED="$ACC_SAVED, U-Boot"
	dd if="$FREE_DEV" of="$BACKUP/$FREE_NAME.before.bin" bs=65536 2>/dev/null || die 2 "backup of $FREE_DEV failed"
	ACC_SAVED="$ACC_SAVED, $FREE_NAME"
	"$FW_PRINTENV" > "$BACKUP/fw_printenv.txt" 2>/dev/null || true
	ACC_SAVED="$ACC_SAVED and the settings as text"
	say "backups in $BACKUP (mtd_uboot_env.bin = YOUR calibration + identity; fw_printenv.txt holds your GPON serial/password — keep it private)"
	if [ "$DRY" = 1 ]; then say "⚠ /tmp is RAM: copy them off now (scp -O 'root@<stick-ip>:$BACKUP/*' .)"
	else say "⚠ /tmp is RAM and this run reboots at the end — for backups you can copy off, run with --dry-run --backup first"; fi
	pp_step backup done
	return 0
}
# fresh_ip: OUR_IP = the address our firmware will answer on (it adopts U-Boot's ip=, which boot_image<N> builds with addip)
# (only when the new slot's boot_image<N> runs addip: on a unit whose boot_image0 has none, the running kernel's ip= came
#  from boot_image1's addip, and the new slot boots with NO ip= and answers on OpenWrt's default 192.168.1.1)
fresh_ip() {
	UBOOT_IPADDR=$(getenv ipaddr)
	case "$(getenv "boot_image$FREE")" in *addip*) KEEP_IP=$UBOOT_IPADDR ;; *) KEEP_IP="" ;; esac
	is_ipv4 "$KEEP_IP" || KEEP_IP=""
	OUR_IP=${KEEP_IP:-192.168.1.1}
	return 0
}

# ---------------------------------------------------------------- --free-slot, r708 or newer: the running firmware does it
# `omng flash_map upgrade` checks the image, writes it with the settings into the other slot in the background, reads it back and
# marks it bootable; the module works on meanwhile. `omng flash_map start` then saves the settings of that moment into the slot
# and restarts into it: the slot it runs from now is never written, and starts again should anything fail before its last step.
# Every check of the image, of the slot and of the boot settings is the firmware's; its sentences are printed as they are.
# a member of the document's `flash_map` part ({"schema":…,"flash_map":{"map":…,"job":…}}): @.job.state
fj() { printf '%s\n' "$FJ" | jsonfilter -e "@.flash_map${1#@}" 2>/dev/null || true; }
# fj_why: why the firmware refused or stopped, in its own words
fj_why() {
	_fi=0; _fw=""
	while :; do
		_fc=$(fj "@.job.refused[$_fi].code"); [ -n "$_fc" ] || break
		if [ "$_fc" = image ]; then _ft=$(fj '@.job.image.text'); else _ft=$(fj "@.job.refused[$_fi].text"); fi
		_fw="$_fw${_fw:+ }$_ft"; _fi=$(( _fi + 1 ))
	done
	if [ -z "$_fw" ]; then _fw=$(fj '@.job.error'); fi
	pp_sentence "${_fw:-The firmware gave no reason}"
}
if [ "$ENGINE" = 1 ]; then
	SET_FROM=today; SET_WORDS="the settings of now"; _set=""; OUR_IP=""
	if [ "$NO_SETTINGS" = 1 ]; then SET_FROM=own; SET_WORDS="its own defaults"; _set=--no-settings; fresh_ip; fi
	_rep=""; if [ "$REPLACE" = 1 ]; then _rep=--replace-other; fi
	_i=""; if [ "$IMAGE" != /tmp/fw.bin ]; then _i=" $IMAGE"; fi
	_same="sh $0$_i --free-slot"; if [ "$NO_START" = 1 ]; then _same="$_same --no-start"; fi
	pp_facts "$FREE_NAME"
	FJ=$(omng flash_map upgrade plan "$IMAGE" $_set $_rep --json 2>/dev/null) || true
	case "$(fj '@.job.state')" in
		idle) ;;
		refused)
			case " $(fj '@.job.refused[*].code' | tr '\n' ' ')" in *" other_firmware "*)
				_again="$_same --replace-other"; if [ "$NO_SETTINGS" = 1 ]; then _again="$_again --no-settings"; fi
				_n=$(fj '@.job.other.name')
				die 2 "image $FREE holds another firmware${_n:+ ($_n)}, which this would replace: afterwards the module has no way back to it. Nothing was written. To replace it: $_again" "$_again" ;;
			esac
			die 2 "$(fj_why) Nothing was written." ;;
		*) die 2 "the running firmware did not answer (omng flash_map upgrade plan). Nothing was written." ;;
	esac
	if [ "$NO_SETTINGS" = 0 ] && [ -z "$(fj '@.job.image.revision')" ]; then
		_again="$_same${_rep:+ $_rep} --no-settings"
		die 2 "this image is not one of our releases: it cannot use this module's settings. Nothing was written. To install it with its own defaults: $_again" "$_again"
	fi
	_new=$(fj '@.job.image.name'); _secs=$(fj '@.job.seconds'); _about=""
	if [ -n "$_secs" ]; then _about=" (about $_secs s)"; fi
	say "this stick runs Peter-Pon $_rev from image$RUN: it writes ${_new:-the new firmware} into image$FREE itself and works on meanwhile$_about"
	if [ "$NO_START" = 1 ]; then say "  then: nothing restarts, image$RUN still starts"
	else say "  then: it restarts into image$FREE with $SET_WORDS"; fi
	if [ "$PP" = 1 ]; then
		COMMITTED=$(getenv committed_image); mks_read; _pset=""
		if [ "$(getenv "image${FREE}_is_valid")" != 1 ]; then _pset="{\"key\":\"image${FREE}_is_valid\",\"now\":$(pp_sn "$(getenv "image${FREE}_is_valid")"),\"to\":\"1\"}"; fi
		if [ -n "$KSPAN" ] && [ "$MKS_CUR" -lt "$KSPAN" ]; then
			_pset="$_pset${_pset:+,}{\"key\":\"max_kernel_size\",\"now\":$(pp_sn "$MKS_CUR_HEX"),\"to\":$(pp_s "$MKS_PFX$(printf '%x' $(( ((KSPAN * 11 / 10) + 65535) / 65536 * 65536 )))")}"; fi
		PP_SC=""; _pst=""; _pun="[]"; _pnb=$RUN; _pre=none
		if [ -n "$BACKUP" ]; then _pst=$(pp_st backup "U-Boot, the boot settings and $(imgw "$FREE_NAME") saved to $BACKUP." 0); PP_SC=,; fi
		_with=" with the settings"; if [ "$NO_SETTINGS" = 1 ]; then _with=""; fi
		_pst="$_pst$(pp_st write_slot "Peter-Pon written to $(imgw "$FREE_NAME")$_with, read back; the module works on meanwhile." 0)"; PP_SC=,
		if [ "$NO_START" = 0 ]; then
			if [ "$COMMITTED" != "$FREE" ]; then _pset="$_pset${_pset:+,}{\"key\":\"committed_image\",\"now\":$(pp_sn "$COMMITTED"),\"to\":\"$FREE\"}"; fi
			# (a bootcmd that starts one slot directly: the start makes it the chain that reads committed_image, both slots valid)
			_pbc=$(getenv bootcmd)
			case "$_pbc" in "run boot_image0"|"run boot_image1")
				_pset="$_pset${_pset:+,}{\"key\":\"bootcmd\",\"now\":$(pp_s "$_pbc"),\"to\":\"run flash_flash\"}"
				if [ "$(getenv "image${RUN}_is_valid")" != 1 ]; then _pset="$_pset,{\"key\":\"image${RUN}_is_valid\",\"now\":$(pp_sn "$(getenv "image${RUN}_is_valid")"),\"to\":\"1\"}"; fi ;;
			esac
			_pst="$_pst$(pp_st restart "The restart into image $FREE with $SET_WORDS." 0)"
			_pnb=$FREE; _pre=script; _pun=$(pp_list1 "$FWS committed_image $RUN ; reboot")
		fi
		_kept=1; if [ "$NO_SETTINGS" = 1 ]; then _kept=0; fi
		pp_plan install "$(pp_region "$FREE_NAME" "$FREE_DEV" "omng flash_map upgrade" 1)" "[$_pset]" "[]" "$_pnb" "$_pre" "$OUR_IP" "$_pun" "$_kept" "[$_pst]"
	fi
	if [ -n "$BACKUP" ]; then save_backup; fi
	if [ "$DRY" = 1 ]; then ACC_MODE=dry; say "dry run — nothing written (the running firmware accepts this image)"; exit 0; fi
	ACC_MODE=slot; ACC_STEP="writing $(imgw "$FREE_NAME")"
	pp_step write_slot start
	FJ=$(omng flash_map upgrade run "$IMAGE" --go $_set $_rep --background --json 2>/dev/null 3>&-) || true
	_i=0; _pc=""; _shown=-10
	while [ "$(fj '@.job.state')" = running ]; do
		ACC_FLASH=started
		_p=$(fj '@.job.percent')
		if [ -n "$_p" ] && [ "$_p" != "$_pc" ]; then
			_pc=$_p; pp_rec progress "\"id\":\"write_slot\",\"percent\":$(pp_n "$_p")"
			if [ "$_p" -ge $(( _shown + 10 )) ]; then say "  $_p %"; _shown=$_p; fi
		fi
		_i=$(( _i + 1 )); [ "$_i" -le 450 ] || break
		sleep 2
		# (its exit code says whether the job still runs: 5 = its program ended without saying how)
		_src=0; FJ=$(omng flash_map status --json 2>/dev/null) || _src=$?
		if [ "$_src" = 5 ]; then break; fi
	done
	_st=$(fj '@.job.state')
	if [ "$_st" != done ]; then
		if [ "$_st" = running ] && [ "${_src:-0}" != 5 ]; then die 1 "the write into image $FREE has not ended after 15 minutes"; fi
		if [ "$(fj '@.job.env.invalidated')" = true ]; then ACC_FLASH=failed; else ACC_FLASH=""; fi
		if [ "$_st" = refused ]; then die 2 "$(fj_why) Nothing was written."; fi      # (it refuses before it changes anything)
		die 1 "the write into image $FREE did not finish: $(fj_why)"
	fi
	ACC_FLASH=ok
	acc_changed "  $FREE_NAME: the new firmware written ($IMG_SIZE bytes) over what it held, read back equal"
	pp_step write_slot done
	if [ "$NO_START" = 1 ]; then exit 0; fi
	# an older release may not have the ONT model these settings name: said, not refused (the settings keep the name)
	if [ "$NO_SETTINGS" = 0 ]; then
		FJ=$(omng flash_map start plan --settings today --json 2>/dev/null) || true
		_m=$(fj '@.job.models.missing[0]')
		if [ -n "$_m" ]; then say "NOTE: the settings use the ONT model $_m, which the firmware in image$FREE does not have"
			SET_WORDS="$SET_WORDS (they use the ONT model $_m, which it does not have)"; fi
	fi
	cat <<EOT
[$ME] ==================================================================
[$ME] image$FREE holds the new firmware. Restarting into it with $SET_WORDS.
[$ME] The firmware of now stays in image$RUN. Keep these two lines ($EITHER):
[$ME]   start the old firmware from now on:  $FWS committed_image $RUN ; reboot
[$ME]   start the new firmware from now on:  $FWS committed_image $FREE ; reboot
[$ME] ==================================================================
EOT
	ACC_STEP="starting image $FREE"
	pp_step restart start
	FJ=$(omng flash_map start run --go --settings "$SET_FROM" --json 2>/dev/null 3>&-) || true
	case "$(fj '@.job.state')" in restarting|restart_needed) ;; *) die 1 "image $FREE was not started: $(fj_why)" ;; esac
	acc_changed "  image$FREE: starts from now on, with $SET_WORDS"
	ACC_REBOOT=1
	acc_print 0 || true      # (errexit off inside it: an account that fails never stops the run)
	if [ "$NO_SETTINGS" = 1 ]; then sync; ( sleep 1; reboot ) </dev/null >/dev/null 2>&1 3>&- & fi
	exit 0      # (with the settings of now the firmware restarts the module itself)
fi
# ---------------------------------------------------------------- --free-slot with the RUNNING firmware: the Flash page's copy
# On our firmware older than r708 booted from flash, --free-slot with the very image the stick runs is GPON >
# Flash's "copy the running firmware to the other slot": our flash engine writes it WITH the settings, reads it back, marks it
# bootable, and changes neither the running slot nor committed_image (no reboot). Whether the image IS the running firmware is
# the engine's answer, not a hash of ours: `omng slot_verify --slot running --compare` (the running slot's kernel + root file
# system byte for byte the image's first bytes; read-only). This arm runs the engine and nothing else, and exits with its code
# (0 done · 1 failed · 2 error / interrupted · 3 refused). --backup keeps the free-slot install below.
# Only on one of our releases: another build's omng may lack the engine or carry an older one.
if [ "$FREE_SLOT" = 1 ] && [ -z "$BACKUP" ] && [ "$OURS" = 1 ] \
   && grep -q '^[^ ]* /rom erofs ' /proc/mounts && command -v omng >/dev/null 2>&1; then
	say "comparing the image with the firmware this stick runs (read-only)..."
	pp_step compare start
	if omng slot_verify --slot running --compare "$IMAGE" --no-ecc --json 2>/dev/null | grep -q '"identical_to_file"'; then
		pp_step compare done
		say "this image is the firmware the stick runs (image$RUN): the flash engine copies it to image$FREE WITH your settings and does not reboot (image$RUN still starts); to start the copy afterwards: fw_setenv committed_image $FREE ; reboot"
		pp_facts "$FREE_NAME"
		_pst=""; if [ "$PP" = 1 ]; then PP_SC=""; _pst="[$(pp_st copy "The flash engine copies the running firmware to $(imgw "$FREE_NAME"), with the settings." 0)]"; fi
		pp_plan copy "$(pp_region "$FREE_NAME" "$FREE_DEV" "omng flash_map copy run --go" 1)" "[]" "[]" "$RUN" none "" "[]" 1 "$_pst"
		if [ "$DRY" = 1 ]; then ACC_MODE=dry; else ACC_MODE=copy; fi
		if [ "$DRY" = 1 ]; then say "dry run — nothing written (would run: omng flash_map copy run --go)"; exit 0; fi
		PP_HANDED="omng flash_map copy run --go"; PP_EXEC=1; pp_step copy start
		acc_print 0 || true      # (errexit off inside it: an account that fails never stops the run)
		exec omng flash_map copy run --go
	fi
	pp_step compare done
fi
[ "$IMG_SIZE" -le "$FREE_SIZE" ] || die 2 "image is $IMG_SIZE B but $FREE_NAME holds only $FREE_SIZE B"
# our firmware retires a slot whose flash failed a test (`omng flash_test`: env flash_bad names it) and never writes it again
case " $(getenv flash_bad) " in *" $FREE_NAME"[:\ ]*) die 2 "$FREE_NAME was retired after a flash failure (flash_bad=$(getenv flash_bad)) — refusing to write it";; esac
# our firmware's flash jobs (a copy, a change of the slot sizes, a flash test) write that slot too, each holding these two locks:
# taken here and held to the end of the run, by the background write as well (it inherits them)
if command -v omng >/dev/null 2>&1 && command -v flock >/dev/null 2>&1 && [ -d /var/lock ]; then
	exec 8>>/var/lock/omng_flash_map.lock 9>>/var/lock/omng_flash_test.lock
	if ! flock -n 8 || ! flock -n 9; then
		die 2 "a flash job of the running firmware (a copy, a change of the image sizes or a flash test) is running. Nothing was written. Run this again when it has finished"
	fi
fi
IMG_MD5=$(md5sum "$IMAGE" | cut -d' ' -f1)

# ---------------------------------------------------------------- MODEL U-Boot's choice from the env
# The chain both the Huawei and the ALU envs carry (DATA): bootcmd='run flash_flash'; flash_flash='run select_image boot_image';
# boot_image='run boot_image${c_img};'; select_image: c_img = committed_image (U-Boot's one-shot mailbox, magic_addr ==
# magic_val -> c_img = *act_img_addr, is never armed by this script or our firmware), then a slot whose image<N>_is_valid is 0
# is swapped for the other.
BOOTCMD=$(getenv bootcmd); FLASH_FLASH=$(getenv flash_flash); SELECT=$(getenv select_image); BOOT_IMAGE=$(getenv boot_image)
COMMITTED=$(getenv committed_image); V0=$(getenv image0_is_valid); V1=$(getenv image1_is_valid)
squash() { echo "$1" | sed 's/  */ /g; s/^ //; s/ $//; s/;$//'; }
CHAIN_OK=1; CHAIN_WHY=""
[ "$(squash "$FLASH_FLASH")" = "run select_image boot_image" ] || { CHAIN_OK=0; CHAIN_WHY="flash_flash='$FLASH_FLASH'"; }
case "$(squash "$BOOT_IMAGE")" in 'run boot_image${c_img}') ;; *) CHAIN_OK=0; CHAIN_WHY="$CHAIN_WHY boot_image='$BOOT_IMAGE'";; esac
case "$SELECT" in *'setenv c_img $committed_image'*'image0_is_valid'*'image1_is_valid'*) ;; *) CHAIN_OK=0; CHAIN_WHY="$CHAIN_WHY select_image has no committed_image/validity logic";; esac
for v in boot_image0 boot_image1 "kernel${FREE}_from_sf"; do
	if [ -z "$(getenv "$v")" ]; then CHAIN_OK=0; CHAIN_WHY="$CHAIN_WHY $v missing"; fi
done
bootmode() {
	case "$(squash "$1")" in
		'run flash_flash') echo chain ;;
		'run boot_image0') echo fixed0 ;;
		'run boot_image1') echo fixed1 ;;
		*) echo unknown ;;
	esac
}
BOOTMODE=$(bootmode "$BOOTCMD")
# predict(bootcmd-mode, committed, v0, v1) -> slot U-Boot boots ("?" = cannot tell)
predict() {
	case "$1" in fixed0) echo 0; return 0;; fixed1) echo 1; return 0;; chain) ;; *) echo "?"; return 0;; esac
	if [ "$CHAIN_OK" != 1 ]; then echo "?"; return 0; fi
	_c=$2
	case "$_c" in 0|1) ;; *) echo "?"; return 0;; esac
	if [ "$3" = 0 ] && [ "$4" = 0 ]; then echo "?"; return 0; fi
	if [ "$_c" = 0 ] && [ "$3" = 0 ]; then _c=1; elif [ "$_c" = 1 ] && [ "$4" = 0 ]; then _c=0; fi
	echo "$_c"
}
NOW_NORMAL=$(predict "$BOOTMODE" "$COMMITTED" "$V0" "$V1")
# free_ready MKS ADDMTDPARTS KERNEL_OFFS: success when the new slot has what U-Boot needs to start it — max_kernel_size (the
# number U-Boot reads) covering its kernel, and its addmtdparts<N> and kernel<N>_offs set
free_ready() {
	if [ "$1" -ge "$MKS_NEED" ] && [ -n "$2" ] && [ -n "$3" ]; then return 0; fi
	return 1
}
# free_ready_now: the same, on the env as it is stored now (read back)
free_ready_now() {
	_frm=$(ub_hex "$(getenv max_kernel_size)")
	if free_ready "${_frm:-0}" "$(getenv "addmtdparts$FREE")" "$(getenv "kernel${FREE}_offs")"; then return 0; fi
	return 1
}
# walk_plan: invariant 2, checked before anything is written, on every state this run passes through: the free slot while it
# is written, the same once it is written, then the env after each planned write, in the plan's order. Each state must start
# the running slot; or what the env starts today (the same slot with the same content: on a stick whose next boot the model
# cannot tell today, still nothing the model names); or the new slot, once it is written, with everything it needs. The last
# state must start the new slot with everything it needs. WALK_BAD = the first state that does not, in words (empty when every
# one does); WALK_WRITE=1 when that state is the write of the free slot itself (the env starts that slot today).
walk_plan() {
	WALK_BAD=""; WALK_WRITE=0
	_wb=$BOOTMODE; _wc=$COMMITTED; _w0=$V0; _w1=$V1; _wm=$MKS_CUR
	_wa=$(getenv "addmtdparts$FREE"); _wk=$(getenv "kernel${FREE}_offs"); _wnb=$NOW_NORMAL; _wi=0
	# two states before the first env write (the here-document's empty line and PLAN's own first line), then one per write
	while IFS= read -r _wl; do
		_wi=$((_wi + 1)); _wwr=0
		if [ -n "$_wl" ]; then
			_wn=${_wl%% *}; _wv=${_wl#* }; _ws="after $_wn"
			case "$_wn" in
				bootcmd) _wb=$(bootmode "$_wv") ;;
				committed_image) _wc=$_wv ;;
				image0_is_valid) _w0=$_wv ;;
				image1_is_valid) _w1=$_wv ;;
				max_kernel_size) _wm=$(ub_hex "$_wv"); _wm=${_wm:-0} ;;
				"addmtdparts$FREE") _wa=$_wv ;;
				"kernel${FREE}_offs") _wk=$_wv ;;
			esac
		elif [ "$_wi" = 1 ]; then _ws="while $FREE_NAME is written"; if [ "$HAVE" != "$IMG_MD5" ]; then _wwr=1; fi
		else _ws="once $FREE_NAME is written"; fi
		_wnb=$(predict "$_wb" "$_wc" "$_w0" "$_w1")
		if [ "$_wnb" = "$RUN" ]; then continue; fi
		if [ "$_wnb" = "$NOW_NORMAL" ] && { [ "$_wnb" != "$FREE" ] || [ "$HAVE" = "$IMG_MD5" ]; }; then continue; fi
		if [ "$_wnb" = "$FREE" ] && [ "$_wwr" = 0 ] && free_ready "$_wm" "$_wa" "$_wk"; then continue; fi
		if [ "$_wwr" = 1 ]; then WALK_WRITE=1
			WALK_BAD="the boot loader would start image $FREE at the next power-up, and that is the image this install must write"
		elif [ "$_wnb" = "$FREE" ]; then WALK_BAD="$_ws, the boot loader would start image $FREE before it has everything it needs"
		else WALK_BAD="$_ws, the boot settings would name no image the boot loader can start"; fi
		break
	done <<EOF

$PLAN
EOF
	if [ -z "$WALK_BAD" ] && { [ "$_wnb" != "$FREE" ] || ! free_ready "$_wm" "$_wa" "$_wk"; }; then
		WALK_BAD="after the last write, the boot loader would not start image $FREE with everything it needs"
	fi
	return 0
}

# ---------------------------------------------------------------- PLAN the env (applied only after the slot verifies)
# Order matters: each fw_setenv is its own erase and write of the env, so a power loss can stop the run between any two of
# them, and every prefix of the plan must leave a NORMAL boot on the running slot or on the verified new slot. First what the
# new slot needs, while nothing starts it yet; then the two writes that can switch the boot, each once everything is in place:
#   max_kernel_size (a larger value still starts the running firmware) · addmtdparts<N> / kernel<N>_offs · the validity ·
#   committed_image=FREE (the switch for the select chain) · the bootcmd fix LAST (the switch for a bootcmd that boots a slot
#   directly: until it is written, committed_image and the validity are not read at all)
# walk_plan below checks every prefix, from this stick's own env, before anything is written.
PLAN=""          # lines "name value"
plan() { PLAN="$PLAN
$1 $2"; }
case "$BOOTMODE" in
	fixed0|fixed1)
		[ "$CHAIN_OK" = 1 ] || die 2 "bootcmd is '$BOOTCMD' (it ignores committed_image) and the env's own select chain is not the expected one ($CHAIN_WHY) — this script will not rebuild U-Boot logic blind. Send the maintainer: fw_printenv bootcmd flash_flash select_image boot_image boot_image0 boot_image1" "fw_printenv bootcmd flash_flash select_image boot_image boot_image0 boot_image1"
		NEED_FIX=1 ;;
	chain) [ "$CHAIN_OK" = 1 ] || die 2 "the env's boot chain is not the expected one ($CHAIN_WHY) — refusing; send the maintainer: fw_printenv bootcmd flash_flash select_image boot_image boot_image0 boot_image1" "fw_printenv bootcmd flash_flash select_image boot_image boot_image0 boot_image1"; NEED_FIX=0 ;;
	*) die 2 "bootcmd is '$BOOTCMD' — not a boot scheme this script knows; refusing. Send the maintainer: fw_printenv bootcmd flash_flash select_image boot_image" "fw_printenv bootcmd flash_flash select_image boot_image" ;;
esac
NEW_BOOTMODE=chain
# max_kernel_size: U-Boot reads this many bytes of the slot before bootm; too small = "Bad Data CRC"
mks_read
if [ -n "$KSPAN" ]; then MKS_NEED=$KSPAN; MKS_TGT=$(( ((KSPAN * 11 / 10) + 65535) / 65536 * 65536 ))
else MKS_TGT=$(( (IMG_SIZE + 65535) / 65536 * 65536 )); if [ "$MKS_TGT" -gt "$FREE_SIZE" ]; then MKS_TGT=$FREE_SIZE; fi; MKS_NEED=$MKS_TGT; fi
if [ "$MKS_CUR" -lt "$MKS_NEED" ]; then plan max_kernel_size "$MKS_PFX$(printf '%x' "$MKS_TGT")"; fi
for kv in "addmtdparts0 setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(linux),8192k(image1)" \
          "addmtdparts1 setenv mtdparts mtdparts=sflash:256k(uboot)ro,512k(uboot_env),7424k(image0),8192k(linux)" \
          "kernel0_offs 0xC0000" "kernel1_offs 0x800000"; do
	_n=${kv%% *}; if [ -z "$(getenv "$_n")" ]; then plan "$_n" "${kv#* }"; fi
done
# both slots valid: the new one so select_image takes it, the running one so it stays the fallback
if [ "$V0" != 1 ]; then plan image0_is_valid 1; fi
if [ "$V1" != 1 ]; then plan image1_is_valid 1; fi
NEW_V0=1; NEW_V1=1
if [ "$COMMITTED" != "$FREE" ]; then plan committed_image "$FREE"; fi
NEW_COMMITTED=$FREE
if [ "$NEED_FIX" = 1 ]; then plan bootcmd 'run flash_flash'; fi
WANT_NORMAL=$FREE
AFTER_NORMAL=$(predict "$NEW_BOOTMODE" "$NEW_COMMITTED" "$NEW_V0" "$NEW_V1")
# (the closing account) what the planned variables hold before any write: an addmtdparts / kernel offset is planned only unset
OLD_BOOTCMD=$BOOTCMD; OLD_COMMITTED=$COMMITTED; OLD_V0=$V0; OLD_V1=$V1; OLD_MKS=$MKS_CUR_HEX

fresh_ip

# ---------------------------------------------------------------- print everything (always)
echo "=================================================================="
say "v$VERSION · kernel $(cut -d' ' -f3 /proc/version) · running slot image$RUN (from the kernel command line) · FREE slot $FREE_NAME -> $FREE_DEV (0x$FREE_SIZE_HEX)"
say "U-Boot env: bootcmd='$BOOTCMD'  committed_image=${COMMITTED:-<unset>}  image0_is_valid=${V0:-?}  image1_is_valid=${V1:-?}"
case "$BOOTMODE" in fixed*) say "  ⚠ bootcmd boots image${BOOTMODE#fixed} directly and IGNORES committed_image — it becomes 'run flash_flash'";; esac
[ "$COMMITTED" = "$RUN" ] || say "  ⚠ committed_image=$COMMITTED but the unit runs image$RUN — U-Boot did not follow committed_image"
say "  next normal boot as the env stands now: image$NOW_NORMAL"
say "image: $IMAGE  $IMG_SIZE B  md5 $IMG_MD5  kernel span ${KSPAN:-unreadable} B"
say "mode: INSTALL — $FREE_NAME boots from now on"
say "env writes, in this order, only after $FREE_NAME is written and read back:"
echo "$PLAN" | while read -r n v; do if [ -n "$n" ]; then say "    $n = $v"; fi; done
say "  after them: every boot -> image$AFTER_NORMAL"
say "our firmware will answer at: ssh root@$OUR_IP"
echo "=================================================================="
# whether the free slot must be written (it may already hold the image: a run stopped after its read-back), then every state
# the run would pass through, judged before anything is written (a dry run too)
HAVE=$(readlen "$FREE_DEV" "$IMG_SIZE" | md5of)
walk_plan
if [ "$PP" = 1 ]; then
	pp_facts "$FREE_NAME"
	_pw=1; if [ "$HAVE" = "$IMG_MD5" ]; then _pw=0; fi
	_prt="[]"; if [ "$_pw" = 1 ] && command -v onu >/dev/null 2>&1; then _prt=$(pp_list1 "The GPON driver's no-fibre restart off until the next restart."); fi
	# the steps in the order they run; write_slot is found done when the free slot holds the image already (HAVE)
	PP_SC=""; _pst=""
	if [ -n "$BACKUP" ]; then _pst=$(pp_st backup "U-Boot, the boot settings and $(imgw "$FREE_NAME") saved to $BACKUP." 0); PP_SC=,; fi
	if [ "$_pw" = 1 ] && command -v onu >/dev/null 2>&1; then _pst="$_pst$(pp_st watchdog "The GPON driver's no-fibre restart off until the next restart." 0)"; PP_SC=,; fi
	_pd=1; if [ "$_pw" = 1 ]; then _pd=0; fi
	_pst="$_pst$(pp_st write_slot "Peter-Pon written to $(imgw "$FREE_NAME"), read back." "$_pd")"; PP_SC=,
	_pst="$_pst$(pp_st write_env "The boot settings written, each read back." 0)"
	_pst="$_pst$(pp_st check_env "The stored boot settings checked: they start image $AFTER_NORMAL." 0)"
	_pst="[$_pst$(pp_st restart "The restart." 0)]"
	pp_plan install "$(pp_region "$FREE_NAME" "$FREE_DEV" mtd "$_pw")" "$(pp_settings)" "$_prt" "$AFTER_NORMAL" script "$OUR_IP" "$(pp_list1 "$FWS committed_image $RUN ; reboot")" 0 "$_pst"
fi
if [ "$WALK_WRITE" = 1 ]; then
	if [ "$BOOTMODE" = chain ]; then
		_vr=$V1; if [ "$RUN" = 0 ]; then _vr=$V0; fi
		_how=""; if [ "$_vr" = 0 ]; then _how="$FWS image${RUN}_is_valid 1 ; "; fi
		if [ "$COMMITTED" != "$RUN" ]; then _how="$_how$FWS committed_image $RUN"; else _how="${_how% ; }"; fi
	else _how="$FWS bootcmd 'run boot_image$RUN'"; fi
	die 2 "$WALK_BAD: a power cut during the write would leave a module that starts nothing. Nothing was written. Make the boot loader start the firmware that runs now (image $RUN) first: $_how — then run this again." "$_how"
fi
[ -z "$WALK_BAD" ] || die 2 "the boot settings cannot be changed here so that the module starts after every single change ($WALK_BAD). Nothing was written. Send the maintainer this output."

# ---------------------------------------------------------------- backups (read-only)
if [ -n "$BACKUP" ]; then save_backup; fi
if [ "$DRY" = 1 ]; then ACC_MODE=dry; else ACC_MODE=install; fi
if [ "$DRY" = 1 ]; then
	_i=""; if [ "$IMAGE" != /tmp/fw.bin ]; then _i=" $IMAGE"; fi
	_t=""; if [ "$FREE_SLOT" = 1 ] && [ -f /etc/peterpon_release ]; then _t=" --free-slot"; fi
	say "DRY RUN — nothing was written. To install: sh $0$_i$_t"
	exit 0
fi

# ---------------------------------------------------------------- write the free slot (skip if it already holds the image: HAVE, above)
if [ "$HAVE" = "$IMG_MD5" ]; then
	say "$FREE_NAME already holds this image (md5 $IMG_MD5) — not rewriting"
	ACC_FLASH=same
	pp_step write_slot done
else
	mkdir "$LOCK" 2>/dev/null || die 2 "lock $LOCK is held — another flash is running (or one was interrupted: rmdir $LOCK); refusing" "rmdir $LOCK"
	rm -f "$MARK" "$MLOG"
	# the GPON driver's "stuck in O1" watchdog restarts a stick without fibre about two minutes into every boot
	# when it is on — the vendor's bring-up turns it on for every calibrated unit (the vendor's onu.sh: `onu gtc_watchdog_set 1`;
	# mod_onu 7.5.1 prints "Reboot forced due GTC stuck in O1"). It is a flag in the driver, nothing stored: off for this
	# boot only, best effort (a firmware without the command keeps its watchdog — a restart then still boots the old slot).
	if command -v onu >/dev/null 2>&1; then
		pp_step watchdog start
		if onu gtc_watchdog_set 0 >/dev/null 2>&1; then say "the GPON driver's no-fibre restart is off until the next restart"
			acc_changed "  the GPON driver's no-fibre restart: switched off until the next restart (nothing stored)"
		else say "⚠ could not switch off the GPON driver's no-fibre restart: without fibre the stick may restart during the write (the old firmware still starts; run this again)"; fi
		pp_step watchdog done
	fi
	say "erasing + writing $FREE_NAME (a few minutes — do NOT power off)..."
	pp_step write_slot start
	ACC_STEP="writing $(imgw "$FREE_NAME")"
	# the job's text is fixed (a quoted here-document) and the values are its arguments, so no file name is ever read as
	# shell code: $1 mtd, $2 the image, $3 the partition, $4 the log, $5 the end marker, $6 the lock
	cat > "$DOFLASH" <<'EOF'
#!/bin/sh
trap "" HUP INT TERM
"$1" erase "$3" >"$4" 2>&1
e=$?
"$1" -n write "$2" "$3" >>"$4" 2>&1
echo "ERASE_RC=$e WRITE_RC=$?" > "$5"
rmdir "$6" 2>/dev/null
EOF
	chmod +x "$DOFLASH"
	sh "$DOFLASH" "$MTD" "$IMAGE" "$FREE_NAME" "$MLOG" "$MARK" "$LOCK" </dev/null >/dev/null 2>&1 3>&- &
	ACC_FLASH=started
	R=""; i=0
	while [ "$i" -lt 90 ]; do sleep 10; i=$((i + 1)); if [ -f "$MARK" ]; then R=$(cat "$MARK"); break; fi; printf .; done
	echo
	case "$R" in "") ;; "ERASE_RC=0 WRITE_RC=0") ACC_FLASH=badread ;; *) ACC_FLASH=failed ;; esac    # badread until read back
	[ "$R" = "ERASE_RC=0 WRITE_RC=0" ] || die 1 "write NOT confirmed (${R:-no marker after 15 min}): $(sed -n '$p' "$MLOG" 2>/dev/null || true) — the env is untouched, the unit still boots as before; run the script again"
	BACK=$(readlen "$FREE_DEV" "$IMG_SIZE" | md5of)
	[ "$BACK" = "$IMG_MD5" ] || die 1 "read-back md5 $BACK != image $IMG_MD5 — $FREE_NAME is bad; the env is untouched, the unit still boots as before; run the script again"
	say "written and read back equal (md5 $IMG_MD5)"
	ACC_FLASH=ok
	acc_changed "  $FREE_NAME: the new firmware written ($IMG_SIZE bytes) over what it held, read back equal"
	pp_step write_slot done
fi

# ---------------------------------------------------------------- env, then re-check the model against what is really stored
say "writing the U-Boot env (fw_setenv, each read back)..."
ACC_STEP="writing the boot settings"; ACC_ENV=1
pp_step write_env start
echo "$PLAN" | { while read -r n v; do if [ -n "$n" ]; then setenv_rb "$n" "$v"; fi; done; } \
	|| die 1 "an env write failed — $(imgw "$FREE_NAME") holds Peter-Pon; NOT rebooting. Stored now: bootcmd='$(getenv bootcmd)' committed_image=$(getenv committed_image)"
pp_step write_env done
BM=$(bootmode "$(getenv bootcmd)"); COMMITTED=$(getenv committed_image); V0=$(getenv image0_is_valid); V1=$(getenv image1_is_valid)
ACC_STEP="checking the stored boot settings"
pp_step check_env start
[ "$(predict "$BM" "$COMMITTED" "$V0" "$V1")" = "$WANT_NORMAL" ] && free_ready_now \
	|| die 1 "the stored env does not boot image $WANT_NORMAL normally — NOT rebooting. Send the maintainer this output."
pp_step check_env done
# the two ways back, with this stick's slot numbers (FWS / EITHER are set beside FW_SETENV, at the top)
cat <<EOF
[$ME] ==================================================================
[$ME] DONE: our firmware is in image$FREE and starts from now on. Rebooting; in ~2 minutes: ssh root@$OUR_IP
[$ME] Your old firmware stays in image$RUN. Keep these two lines ($EITHER):
[$ME]   start the old firmware from now on:  $FWS committed_image $RUN ; reboot
[$ME]   start our firmware from now on:      $FWS image${FREE}_is_valid 1 ; $FWS committed_image $FREE ; reboot
[$ME] Our firmware never answers? Serial console, at the FALCON => prompt: run boot_image$RUN — then the first line.
[$ME] ==================================================================
EOF
ACC_REBOOT=1
pp_step restart start
acc_print 0 || true      # (errexit off inside it: an account that fails never stops the run)
sync
( sleep 1; reboot ) </dev/null >/dev/null 2>&1 3>&- &
sleep 15
# a stock shell may lack a working reboot: sysrq-b (the env is on flash)
if [ -w /proc/sysrq-trigger ]; then echo 1 > /proc/sys/kernel/sysrq 2>/dev/null || true; echo b > /proc/sysrq-trigger 2>/dev/null || true; fi
