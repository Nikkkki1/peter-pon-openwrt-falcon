#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# pmg3000_pc.sh (v3) — EXPERIMENTAL: the PC side of pmg3000.sh (the Zyxel PMG3000-D20B conversion): copies every
# partition of the module to a folder on this PC and proves each copy on the module, and for the way back uploads the six files
# and starts it. POSIX sh on Linux / macOS with the system's own ssh and scp; on Windows, and for a module whose vendor firmware
# has no ssh, the same steps typed one by one are in PMG3000.txt.
#
#     sh pmg3000_pc.sh backup  root@<module> [FOLDER]   the six files + MD5SUMS + SHA256SUMS + manifest.txt, each verified on the module
#     sh pmg3000_pc.sh restore root@<module> FOLDER     the way back (from our firmware, or what is left of it from the vendor's)
#     sh pmg3000_pc.sh compare root@<module> FOLDER     on the vendor firmware: every partition read again and compared with FOLDER
#
# pmg3000.sh is taken from beside this script (or $PMG3000_TOOL) and copied to the module's /tmp each time (memory: a restart
# loses it). Each partition is read ONCE: the module hashes the bytes while it sends them and names that md5 on stderr; every copy
# must match it. The settings/log partition (config), which the vendor firmware writes while it runs, is backed up as it was at the
# moment of reading (the module's tool says which partitions are so: "backed up as read, never compared again: …").
# Extra ssh / scp options: SSH_OPTS (an old dropbear may need -o HostKeyAlgorithms=+ssh-rsa -o KexAlgorithms=+diffie-hellman-group1-sha1).
# Tested off the board with ssh / scp stubs on a simulated module.
# EXIT 0 done · 1 a copy or a check failed (the message says which) · 2 refused, nothing done · 3 usage

set -eu
ME=pmg3000_pc
NAMES="boot env imagea imageb config egis"
asread_in() { # MANIFEST: the partitions the module's tool backs up as read (empty = none: every partition strict)
	if [ -f "$1" ]; then sed -n 's/^\[pmg3000\] backed up as read, never compared again: *//p' "$1" | sed -n 1p; fi
	return 0
}
is_in() { case " $2 " in *" $1 "*) return 0 ;; esac; return 1; }
HERE=$(cd "$(dirname "$0")" && pwd)
TOOL=${PMG3000_TOOL:-$HERE/pmg3000.sh}
SSH_OPTS=${SSH_OPTS:-}

say() { echo "[$ME] $*"; }
die() { echo "[$ME] ERROR: $2" >&2; exit "$1"; }

# ---- the closing account: what THIS run did — what it sent to the module, what the module answered, what it saved on this PC —
# printed once at the end of every run (the EXIT trap: done, a refusal, a failure, a signal), after every other message;
# stdout after rc 0, else stderr. Each item is recorded when its step has completed and been checked.
ACC_STEP=""; ACC_SIG=""; ACC_SHOWN=0; ACC_TOOL=0; ACC_MAN=0; ACC_READ=""; ACC_VER=""; ACC_SUMS=0; ACC_SENT=""; ACC_STAGE=""; ACC_CMP=""; ACC_CRC=""
acc_line() { if [ "$ACC_FD" = 2 ]; then echo "[$ME] $*" >&2; else echo "[$ME] $*"; fi; }
acc_print() { # RC
	[ "$ACC_SHOWN" = 0 ] || return 0
	ACC_SHOWN=1
	ACC_FD=1; if [ "$1" != 0 ]; then ACC_FD=2; fi
	_ch=""
	if [ "$ACC_TOOL" = 1 ]; then _ch="$_ch  sent: pmg3000.sh to the module's /tmp (memory: gone at its next restart)
"; fi
	if [ "$ACC_MAN" = 1 ]; then _ch="$_ch  saved on this PC in ${DIR:-?}: manifest.txt (what the module listed)
"; fi
	if [ -n "$ACC_READ" ]; then _ch="$_ch  saved on this PC in ${DIR:-?}, each equal to the md5 the module sent (NAME.bin):
   $ACC_READ
"; fi
	if [ -n "$ACC_VER" ]; then _ch="$_ch  uploaded back to the module, which found each equal to its flash:
   $ACC_VER
"; fi
	if [ "$ACC_SUMS" = 1 ]; then _ch="$_ch  saved on this PC in ${DIR:-?}: MD5SUMS and SHA256SUMS of the six files
"; fi
	if [ -n "$ACC_SENT" ]; then _ch="$_ch  sent to the module's /tmp/pmg3000:$ACC_SENT
"; fi
	if [ -n "$ACC_STAGE" ]; then _ch="$_ch  the module ran restore and answered (its own account is above)
"; fi
	if [ -n "$ACC_SIG" ]; then _k="STOPPED PART-WAY: $ACC_SIG${ACC_STEP:+ while $ACC_STEP}"
	elif [ "$1" = 0 ]; then _k="done"
	elif [ "$1" = 2 ] || [ "$1" = 3 ]; then _k="nothing was changed (refused: the reason is above)"
	else _k="STOPPED PART-WAY${ACC_STEP:+ while $ACC_STEP} (the error is above)"; fi
	acc_line "---- what this run did ----"
	acc_line "$_k"
	if [ -z "$_ch" ]; then acc_line "Changed: nothing"
	elif [ "$1" = 2 ] || [ "$1" = 3 ]; then acc_line "Changed: nothing, but pmg3000.sh was copied to the module's /tmp (memory)"
	else acc_line "Changed:"; printf '%s' "$_ch" | while IFS= read -r _l; do acc_line "$_l"; done; fi
	case "${CMD:-}:$1" in
		backup:0)
			acc_line "Now: the module's flash is untouched (it was only read); the copies it checked count until its next"
			acc_line "  restart."
			acc_line "Next: keep the folder twice; then convert, as said above (without restarting the module first)." ;;
		backup:*)
			acc_line "Now: the module's flash is untouched (it was only read)."
			if [ "$ACC_CRC" = missing ]; then acc_line "Next: compute imageb.bin's CRC32 as PMG3000.txt says and add it to manifest.txt; convert only then."
			else acc_line "Next: run the backup again into a new, empty folder (this one is not a complete backup)."; fi ;;
		compare:*)
			acc_line "Now: the module's flash is untouched (it was only read)."
			if [ -n "$ACC_CMP" ]; then acc_line "  Different from the backup:$ACC_CMP"; fi
			acc_line "Next: nothing restarts." ;;
		restore:0)
			acc_line "Now: what the module does is in its own account above: the way back started from memory (it then"
			acc_line "  restarts by itself), or it was complete already. This helper does not see the module's end."
			acc_line "Next: as said above: after its restart, run this same command once more." ;;
		restore:*)
			acc_line "Now: what the module holds is in its own account above (this helper only sent the files)."
			acc_line "Next: safest is to run the same command again; if it stops at the same step, send this output." ;;
		*)
			acc_line "Now: nothing was sent to the module."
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
$ME (EXPERIMENTAL) — the PC side of pmg3000.sh (Zyxel PMG3000-D20B):
  sh $0 backup  root@<module> [FOLDER]   copy every partition to FOLDER and check each copy on the module
  sh $0 restore root@<module> FOLDER     the way back, with the six files in FOLDER
  sh $0 compare root@<module> FOLDER     read every partition again and compare it with FOLDER (reads only)
EOF
}
case "${1:-}" in -h|--help) usage 0 ;; esac
[ $# -ge 2 ] || usage 3
CMD=$1; STICK=$2; DIRARG=${3:-}
case "$CMD" in backup|restore|compare) ;; -h|--help) usage 0 ;; *) usage 3 ;; esac
[ -r "$TOOL" ] || die 2 "pmg3000.sh is not beside this script ($TOOL)"
# shellcheck disable=SC2086
on_stick() { ssh $SSH_OPTS "$STICK" "$1"; }
# shellcheck disable=SC2086
to_stick() { scp -O $SSH_OPTS "$1" "$STICK:$2"; }
md5_of() { if command -v md5sum >/dev/null 2>&1; then md5sum "$1" | cut -d' ' -f1; else md5 -q "$1"; fi; }
sums() { # FOLDER: MD5SUMS + SHA256SUMS of the six files
	( cd "$1"
	  : > MD5SUMS; : > SHA256SUMS
	  for n in $NAMES; do
		echo "$(md5_of "$n.bin")  $n.bin" >> MD5SUMS
		if command -v sha256sum >/dev/null 2>&1; then sha256sum "$n.bin" >> SHA256SUMS
		elif command -v shasum >/dev/null 2>&1; then shasum -a 256 "$n.bin" >> SHA256SUMS; fi
	  done )
}

say "copying pmg3000.sh to the module"
to_stick "$TOOL" /tmp/pmg3000.sh || die 1 "scp to $STICK failed (scp -O needs the module's ssh; a firmware without ssh: the steps by hand are in PMG3000.txt)"
ACC_TOOL=1

if [ "$CMD" = backup ]; then
	DIR=${DIRARG:-pmg3000_backup_$(date +%Y%m%d_%H%M%S)}
	if [ -d "$DIR" ] && [ -n "$(ls -A "$DIR" 2>/dev/null)" ]; then die 2 "$DIR is not empty: give a new folder (a backup is never written over another)"; fi
	mkdir -p "$DIR"
	on_stick 'sh /tmp/pmg3000.sh backup' > "$DIR/manifest.txt" || die 1 "the module refused the backup (see above; the reason is in $DIR/manifest.txt)"
	ACC_MAN=1
	ASREAD=$(asread_in "$DIR/manifest.txt")
	for n in $NAMES; do
		say "reading $n"
		ACC_STEP="reading $n"
		err="$DIR/.read.err"
		if on_stick "sh /tmp/pmg3000.sh read $n" > "$DIR/$n.bin" 2> "$err"; then rc=0; else rc=$?; fi
		grep -v "^\[pmg3000\] read $n md5 " "$err" >&2 || true
		sent=$(sed -n "s/^\[pmg3000\] read $n md5 \([0-9a-f]*\)\$/\1/p" "$err" | sed -n 1p)
		rm -f "$err"
		[ "$rc" = 0 ] || die 1 "reading $n failed"
		got=$(md5_of "$DIR/$n.bin")
		[ -n "$sent" ] && [ "$got" = "$sent" ] || die 1 "$n: the copy (md5 $got) is not what the module sent (md5 ${sent:-?}) — run the backup again into a new folder"
		if is_in "$n" "$ASREAD"; then say "  $n changes while the vendor firmware runs: it is backed up as it was at the moment of reading"; ACC_READ="$ACC_READ $n"; continue; fi
		want=$(sed -n "s/^\[pmg3000\]   *$n  *.* md5 \([0-9a-f]*\)\$/\1/p" "$DIR/manifest.txt" | sed -n 1p)
		[ -n "$want" ] && [ "$got" = "$want" ] || die 1 "$n: the copy (md5 $got) is not what the module read a moment ago (md5 ${want:-?}) — run the backup again into a new folder"
		ACC_READ="$ACC_READ $n"
	done
	on_stick 'mkdir -p /tmp/pmg3000'
	for n in $NAMES; do
		say "checking $n on the module (uploaded back, compared with the flash)"
		ACC_STEP="checking $n on the module"
		to_stick "$DIR/$n.bin" "/tmp/pmg3000/$n.bin" || die 1 "uploading $n failed"
		on_stick "sh /tmp/pmg3000.sh verify-backup $n" || die 1 "$n: the module says the copy is not equal to its flash (see above) — run the backup again into a new folder"
		ACC_VER="$ACC_VER $n"
	done
	sums "$DIR"
	ACC_SUMS=1
	# for the guide's serial recovery of the vendor firmware: the CRC32 the boot loader's own crc32 command prints for imageb.bin
	# (the last-but-one word of a gzip trailer, little-endian there)
	ACC_STEP="computing imageb.bin's CRC32"
	c=$(gzip -c "$DIR/imageb.bin" | tail -c 8 | od -An -tx1 -N4 | tr -d ' \n') || c=""
	case "$c" in *[!0-9a-f]*) c="" ;; esac
	if [ "${#c}" != 8 ]; then ACC_CRC=missing; die 1 "imageb.bin's CRC32 could not be computed on this PC (gzip, tail and od are needed): without it the guide's serial recovery cannot check imageb.bin. The six files are saved and checked; compute the CRC32 as PMG3000.txt says and add its line to $DIR/manifest.txt before you convert"; fi
	c3=${c#??????}; c2=${c#????}; c2=${c2%??}; c1=${c#??}; c1=${c1%????}; c0=${c%??????}
	echo "imageb.bin CRC32 $c3$c2$c1$c0" >> "$DIR/manifest.txt"
	say "for the guide's serial recovery: imageb.bin's CRC32 is $c3$c2$c1$c0 (also in $DIR/manifest.txt)"
	say "DONE: six files in $DIR, each checked on the module; MD5SUMS and SHA256SUMS beside them; imageb.bin's CRC32 in manifest.txt."
	say "Keep this folder twice (a second disk or a USB stick): it is the only way back, and the only other copy of the module's laser calibration and identity — never send it to anyone."
	say "Next, without restarting the module first: scp -O <…>-erofs-sysupgrade.bin $STICK:/tmp/ then ssh $STICK 'sh /tmp/pmg3000.sh convert --dry-run /tmp/<…>-erofs-sysupgrade.bin' > $DIR/convert_plan.txt (the plan: keep it with the backup) and the same without --dry-run. The lines to type at the boot loader's prompt are printed only once Peter-Pon runs: sh /tmp/pmg3000.sh recovery"
	exit 0
fi

# ---- compare (reads only): the module's flash now vs the backup, partition by partition
if [ "$CMD" = compare ]; then
	[ -n "$DIRARG" ] && [ -d "$DIRARG" ] || die 3 "compare needs the backup folder"
	tmp="$DIRARG/.compare.bin"; bad=0
	ASREAD=$(asread_in "$DIRARG/manifest.txt")
	for n in $NAMES; do
		[ -f "$DIRARG/$n.bin" ] || die 2 "$DIRARG/$n.bin is missing"
		ACC_STEP="reading $n"
		on_stick "sh /tmp/pmg3000.sh read $n" > "$tmp" || die 1 "reading $n failed (compare runs on the vendor firmware)"
		if cmp -s "$tmp" "$DIRARG/$n.bin"; then say "  $n: equal to the backup"
		else
			bad=1
			ACC_CMP="$ACC_CMP $n"
			if is_in "$n" "$ASREAD"; then say "  $n: differs (the vendor firmware writes it while it runs: expected)"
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
on_stick 'sh /tmp/pmg3000.sh status' || die 1 "the module did not answer (status)"
on_stick 'mkdir -p /tmp/pmg3000'
for n in $NAMES; do
	say "uploading $n"
	ACC_STEP="uploading $n"
	to_stick "$DIR/$n.bin" "/tmp/pmg3000/$n.bin" || die 1 "uploading $n failed"
	ACC_SENT="$ACC_SENT $n"
done
ACC_STEP="restore on the module"
on_stick 'sh /tmp/pmg3000.sh restore' || die 1 "the way back did not start (see above)"
ACC_STAGE=1
say "if the module said it works by itself now: wait for it to restart by itself (the serial console shows each step), then run this same command once more — it ends with \"the way back is complete\" (config, which the vendor firmware writes again at once, may be named as still different)."
exit 0
