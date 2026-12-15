#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# g010sa_pc.sh (v4) — the PC side of g010sa.sh (the Nokia G-010S-A layout conversion): copies every partition
# of the stick to a folder on this PC and proves each copy on the stick, and for the way back uploads the files the next stage
# needs and runs it. POSIX sh on Linux / macOS with the system's own ssh and scp; on Windows the same commands, typed one by one,
# are in G010SA.txt.
#
#     sh g010sa_pc.sh backup  <login>@<stick> [FOLDER]  the nine files + MD5SUMS + SHA256SUMS + manifest.txt, each verified on the stick
#     sh g010sa_pc.sh restore <login>@<stick> FOLDER    the next stage of the way back (stage 1 on our firmware, stage 2 after it)
#     sh g010sa_pc.sh compare <login>@<stick> FOLDER    after the way back: every partition read again and compared with FOLDER
# <login> is the login of the firmware the stick runs at that moment: root on ours, the old firmware's own (ONTUSER on Nokia's)
# for the backup, stage 2 of the way back and compare.
#
# g010sa.sh is taken from beside this script (or $G010SA_TOOL) and copied to the stick's /tmp each time (RAM: a restart loses it).
# Each partition is read ONCE: the stick hashes the bytes while it sends them and names that md5 on stderr; every copy must match
# it. How each partition is backed up is a property the STICK's tool holds (g010sa.sh PART_KEEP) and names in its manifest
# ("backed up as read, never compared again: …"): an `exact` partition must also match the md5 the manifest printed a moment
# before; an `asread` one (logfs, rewritten by Nokia's firmware at every ssh login) is backed up as it was at the moment of
# reading, and `compare` says it differs as expected. A manifest without that line = every partition exact (the strict default).
# Extra ssh / scp options: SSH_OPTS (an old stick's dropbear may need -o HostKeyAlgorithms=+ssh-rsa). Tested off the board
# with ssh / scp stubs on a simulated stick.
# EXIT 0 done · 1 a copy or a check failed (the message says which) · 2 refused, nothing done · 3 usage

set -eu
ME=g010sa_pc
NAMES="uboot uboot_env image0 image1 configfs logfs ri sfp ribackup"
asread_in() { # MANIFEST: the partitions the stick's tool backs up as read (empty = none: every partition strict)
	if [ -f "$1" ]; then sed -n 's/^\[g010sa\] backed up as read, never compared again: *//p' "$1" | sed -n 1p; fi
	return 0
}
is_in() { case " $2 " in *" $1 "*) return 0 ;; esac; return 1; }
HERE=$(cd "$(dirname "$0")" && pwd)
TOOL=${G010SA_TOOL:-$HERE/g010sa.sh}
SSH_OPTS=${SSH_OPTS:-}

say() { echo "[$ME] $*"; }
die() { echo "[$ME] ERROR: $2" >&2; exit "$1"; }

# ---- the closing account: what THIS run did — what it sent to the stick, what the stick answered, what it saved on this PC —
# printed once at the end of every run (the EXIT trap: done, a refusal, a failure, a signal), after every other message;
# stdout after rc 0, else stderr. Each item is recorded when its step has completed and been checked.
ACC_STEP=""; ACC_SIG=""; ACC_SHOWN=0; ACC_TOOL=0; ACC_MAN=0; ACC_READ=""; ACC_VER=""; ACC_SUMS=0; ACC_SENT=""; ACC_STAGE=""; ACC_CMP=""
acc_line() { if [ "$ACC_FD" = 2 ]; then echo "[$ME] $*" >&2; else echo "[$ME] $*"; fi; }
acc_print() { # RC
	[ "$ACC_SHOWN" = 0 ] || return 0
	ACC_SHOWN=1
	ACC_FD=1; if [ "$1" != 0 ]; then ACC_FD=2; fi
	_ch=""
	if [ "$ACC_TOOL" = 1 ]; then _ch="$_ch  sent: g010sa.sh to the stick's /tmp (memory: gone at its next restart)
"; fi
	if [ "$ACC_MAN" = 1 ]; then _ch="$_ch  saved on this PC in ${DIR:-?}: manifest.txt (what the stick listed)
"; fi
	if [ -n "$ACC_READ" ]; then _ch="$_ch  saved on this PC in ${DIR:-?}, each equal to the md5 the stick sent (NAME.bin):
   $ACC_READ
"; fi
	if [ -n "$ACC_VER" ]; then _ch="$_ch  uploaded back to the stick, which found each equal to its flash:
   $ACC_VER
"; fi
	if [ "$ACC_SUMS" = 1 ]; then _ch="$_ch  saved on this PC in ${DIR:-?}: MD5SUMS and SHA256SUMS of the nine files
"; fi
	if [ -n "$ACC_SENT" ]; then _ch="$_ch  sent to the stick's /tmp/g010sa:$ACC_SENT
"; fi
	if [ -n "$ACC_STAGE" ]; then _ch="$_ch  the stick ran stage $ACC_STAGE of the way back and answered done (its own account is above)
"; fi
	if [ -n "$ACC_SIG" ]; then _k="STOPPED PART-WAY: $ACC_SIG${ACC_STEP:+ while $ACC_STEP}"
	elif [ "$1" = 0 ]; then _k="done"
	elif [ "$1" = 2 ] || [ "$1" = 3 ]; then _k="nothing was changed (refused: the reason is above)"
	else _k="STOPPED PART-WAY${ACC_STEP:+ while $ACC_STEP} (the error is above)"; fi
	acc_line "---- what this run did ----"
	acc_line "$_k"
	if [ -z "$_ch" ]; then acc_line "Changed: nothing"
	elif [ "$1" = 2 ] || [ "$1" = 3 ]; then acc_line "Changed: nothing, but g010sa.sh was copied to the stick's /tmp (memory)"
	else acc_line "Changed:"; printf '%s' "$_ch" | while IFS= read -r _l; do acc_line "$_l"; done; fi
	case "${CMD:-}:$1" in
		backup:0)
			acc_line "Now: the stick's flash and boot settings are untouched (it was only read); the copies it checked"
			acc_line "  count until its next restart."
			acc_line "Next: keep the folder twice; then convert, as said above (without restarting the stick first)." ;;
		backup:*)
			acc_line "Now: the stick's flash and boot settings are untouched (it was only read)."
			acc_line "Next: run the backup again into a new, empty folder (this one is not a complete backup)." ;;
		compare:*)
			acc_line "Now: the stick's flash and boot settings are untouched (it was only read)."
			if [ -n "$ACC_CMP" ]; then acc_line "  Different from the backup:$ACC_CMP"; fi
			acc_line "Next: nothing restarts." ;;
		restore:0)
			if [ "$ACC_STAGE" = 1 ]; then
				acc_line "Now: as the stick answered: its next start runs the stock firmware on image0, on its own map."
				acc_line "Next: the stick does not restart by itself: ssh $STICK reboot, wait, then run restore again with the"
				acc_line "  stock firmware's login (ONTUSER on Nokia's own) at the address it answers on, with the same folder."
			else
				acc_line "Now: as the stick answered: its flash is the backup's; its next start runs the stock firmware."
				acc_line "Next: reboot the stick when ready. There is nothing to go back from."
			fi ;;
		restore:*)
			acc_line "Now: what the stick holds is in its own account above (this helper only sent the files)."
			acc_line "Next: safest is to run the same command again; if it stops at the same step, send this output." ;;
		*)
			acc_line "Now: nothing was sent to the stick."
			acc_line "Next: what to do is in the message above." ;;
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
	exit "${1:-3}"
}
usage_text() {
	cat <<EOF
$ME — the PC side of g010sa.sh (Nokia G-010S-A):
  sh $0 backup  <login>@<stick> [FOLDER]   copy every partition to FOLDER and check each copy on the stick
  sh $0 restore <login>@<stick> FOLDER     run the next stage of the way back with the files in FOLDER
  sh $0 compare <login>@<stick> FOLDER     read every partition again and compare it with FOLDER (reads only)
<login>: the login of the firmware the stick runs now (root on Peter-Pon; ONTUSER on Nokia's own firmware).
EOF
}
case "${1:-}" in -h|--help) usage 0 ;; esac
[ $# -ge 2 ] || usage 3
CMD=$1; STICK=$2; DIRARG=${3:-}
case "$CMD" in backup|restore|compare) ;; -h|--help) usage 0 ;; *) usage 3 ;; esac
[ -r "$TOOL" ] || die 2 "g010sa.sh is not beside this script ($TOOL)"
# shellcheck disable=SC2086
on_stick() { ssh $SSH_OPTS "$STICK" "$1"; }
# shellcheck disable=SC2086
to_stick() { scp -O $SSH_OPTS "$1" "$STICK:$2"; }
md5_of() { if command -v md5sum >/dev/null 2>&1; then md5sum "$1" | cut -d' ' -f1; else md5 -q "$1"; fi; }
sums() { # FOLDER: MD5SUMS + SHA256SUMS of the nine files
	( cd "$1"
	  : > MD5SUMS; : > SHA256SUMS
	  for n in $NAMES; do
		echo "$(md5_of "$n.bin")  $n.bin" >> MD5SUMS
		if command -v sha256sum >/dev/null 2>&1; then sha256sum "$n.bin" >> SHA256SUMS
		elif command -v shasum >/dev/null 2>&1; then shasum -a 256 "$n.bin" >> SHA256SUMS; fi
	  done )
}

say "copying g010sa.sh to the stick"
to_stick "$TOOL" /tmp/g010sa.sh || die 1 "scp to $STICK failed (scp -O needs the stick's ssh; with an old stick add: SSH_OPTS='-o HostKeyAlgorithms=+ssh-rsa')"
ACC_TOOL=1

if [ "$CMD" = backup ]; then
	DIR=${DIRARG:-g010sa_backup_$(date +%Y%m%d_%H%M%S)}
	if [ -d "$DIR" ] && [ -n "$(ls -A "$DIR" 2>/dev/null)" ]; then die 2 "$DIR is not empty: give a new folder (a backup is never written over another)"; fi
	mkdir -p "$DIR"
	on_stick 'sh /tmp/g010sa.sh backup' > "$DIR/manifest.txt" || die 1 "the stick refused the backup (see above; the reason is in $DIR/manifest.txt)"
	ACC_MAN=1
	ASREAD=$(asread_in "$DIR/manifest.txt")
	for n in $NAMES; do
		say "reading $n"
		ACC_STEP="reading $n"
		err="$DIR/.read.err"
		if on_stick "sh /tmp/g010sa.sh read $n" > "$DIR/$n.bin" 2> "$err"; then rc=0; else rc=$?; fi
		grep -v "^\[g010sa\] read $n md5 " "$err" >&2 || true
		sent=$(sed -n "s/^\[g010sa\] read $n md5 \([0-9a-f]*\)\$/\1/p" "$err" | sed -n 1p)
		rm -f "$err"
		[ "$rc" = 0 ] || die 1 "reading $n failed"
		got=$(md5_of "$DIR/$n.bin")
		[ -n "$sent" ] && [ "$got" = "$sent" ] || die 1 "$n: the copy (md5 $got) is not what the stick sent (md5 ${sent:-?}) — run the backup again into a new folder"
		if is_in "$n" "$ASREAD"; then say "  the log partition ($n) changes at every login: it is backed up as it was at the moment of reading"; ACC_READ="$ACC_READ $n"; continue; fi
		want=$(sed -n "s/^\[g010sa\]   *$n  *.* md5 \([0-9a-f]*\)\$/\1/p" "$DIR/manifest.txt" | sed -n 1p)
		[ -n "$want" ] && [ "$got" = "$want" ] || die 1 "$n: the copy (md5 $got) is not what the stick read a moment ago (md5 ${want:-?}) — run the backup again into a new folder"
		ACC_READ="$ACC_READ $n"
	done
	on_stick 'mkdir -p /tmp/g010sa'
	for n in $NAMES; do
		say "checking $n on the stick (uploaded back, compared with the flash)"
		ACC_STEP="checking $n on the stick"
		to_stick "$DIR/$n.bin" "/tmp/g010sa/$n.bin" || die 1 "uploading $n failed"
		on_stick "sh /tmp/g010sa.sh verify-backup $n" || die 1 "$n: the stick says the copy is not equal to its flash (see above) — run the backup again into a new folder"
		ACC_VER="$ACC_VER $n"
	done
	sums "$DIR"
	ACC_SUMS=1
	say "DONE: nine files in $DIR, each checked on the stick; MD5SUMS and SHA256SUMS beside them."
	say "Keep this folder twice (a second disk or a USB stick): it is the only way back. It holds the stick's identity and laser calibration — never send it to anyone."
	say "Next, without restarting the stick first: scp -O <…>-sysupgrade.bin $STICK:/tmp/ then ssh $STICK 'sh /tmp/g010sa.sh convert --dry-run /tmp/<…>-sysupgrade.bin' and the same without --dry-run"
	exit 0
fi

# ---- compare (reads only): the stick's flash now vs the backup, partition by partition
if [ "$CMD" = compare ]; then
	[ -n "$DIRARG" ] && [ -d "$DIRARG" ] || die 3 "compare needs the backup folder"
	tmp="$DIRARG/.compare.bin"; bad=0
	ASREAD=$(asread_in "$DIRARG/manifest.txt")
	for n in $NAMES; do
		[ -f "$DIRARG/$n.bin" ] || die 2 "$DIRARG/$n.bin is missing"
		ACC_STEP="reading $n"
		on_stick "sh /tmp/g010sa.sh read $n" > "$tmp" || die 1 "reading $n failed (compare runs on the original layout, from image0)"
		if cmp -s "$tmp" "$DIRARG/$n.bin"; then say "  $n: equal to the backup"
		else
			bad=1
			ACC_CMP="$ACC_CMP $n"
			if [ "$n" = uboot_env ]; then say "  uboot_env: differs (the boot loader rewrites it at every start: expected after a restart)"
			elif is_in "$n" "$ASREAD"; then say "  $n: differs (the log partition changes at every login: expected)"
			else say "  $n: DIFFERS from the backup"; fi
		fi
	done
	rm -f "$tmp"
	[ "$bad" = 0 ] && say "the flash equals the backup, byte for byte" || true
	exit 0
fi

# ---- restore
[ -n "$DIRARG" ] && [ -d "$DIRARG" ] || die 3 "restore needs the backup folder"
DIR=$DIRARG
for n in $NAMES; do [ -f "$DIR/$n.bin" ] || die 2 "$DIR/$n.bin is missing: this is not a complete backup folder"; done
if [ -f "$DIR/MD5SUMS" ]; then
	while read -r m f; do
		[ "$(md5_of "$DIR/$f")" = "$m" ] || die 2 "$DIR/$f does not match its MD5SUMS line: the file was changed or damaged — use the second copy of the backup"
	done < "$DIR/MD5SUMS"
fi
st=$(on_stick 'sh /tmp/g010sa.sh status') || die 1 "the stick did not answer (status)"
case "$st" in
	*"this start: image1 · layout ma"*) files="image0 uboot_env"; stage=1 ;;
	*"this start: image0 · layout nokia"*) files="image1 configfs logfs ri sfp ribackup uboot_env"; stage=2 ;;
	*) echo "$st"; die 2 "the stick is in neither stage of the way back (see its status above)" ;;
esac
on_stick 'mkdir -p /tmp/g010sa'
for n in $files; do
	say "uploading $n"
	ACC_STEP="uploading $n"
	to_stick "$DIR/$n.bin" "/tmp/g010sa/$n.bin" || die 1 "uploading $n failed"
	ACC_SENT="$ACC_SENT $n"
done
ACC_STEP="stage $stage of the way back on the stick"
on_stick 'sh /tmp/g010sa.sh restore' || die 1 "stage $stage of the way back stopped (see above); run the same command again"
ACC_STAGE=$stage
if [ "$stage" = 1 ]; then say "stage 1 done. Reboot the stick (ssh $STICK reboot) and wait for it: it starts the stock firmware. Then run stage 2 with that firmware's login (ONTUSER on Nokia's own) at the address it answers on: sh $0 restore <login>@<address> $DIR"; fi
if [ "$stage" = 2 ]; then say "the way back is complete."; fi
exit 0
