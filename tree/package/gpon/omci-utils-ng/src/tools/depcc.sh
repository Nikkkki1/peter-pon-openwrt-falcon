#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
flat=
target=
while :; do
	case $1 in
	--flat) flat=${2%/}; shift 2 ;;
	--target) target=$2; shift 2 ;;
	*) break ;;
	esac
done
out=
prev=
src=
for a in "$@"; do
	[ "$prev" = -o ] && out=$a
	case $prev:$a in
	-o:*) ;;
	*.c|*.S|*.s|*.cc|*.cpp) src="$src $a" ;;
	esac
	prev=$a
done
[ -n "$out" ] && [ -n "$src" ] || exec "$@"
dep=$out.d
if [ -n "$flat" ]; then
	case $out in
	"$flat"/*) dep=$flat/$(printf '%s' "${out#"$flat"/}" | tr / ,).d ;;
	esac
fi
tmp=$dep.tmp.$$
rm -f "$tmp"
rc=0
DEPENDENCIES_OUTPUT="$tmp ${target:-$out}" "$@" -MP || rc=$?
if [ "$rc" -eq 0 ] && [ ! -s "$tmp" ]; then
	echo "depcc.sh: the compiler wrote no dependency file for $out (does it honour DEPENDENCIES_OUTPUT?)" >&2
	rc=1
fi
# -MP's empty rules cover the headers, not the sources: one for each source too, so a source deleted with its line in the
# Makefile rebuilds the target (its new command rewrites this file) instead of stopping make ("No rule to make target")
[ "$rc" -eq 0 ] && for a in $src; do printf '%s:\n' "$a"; done >> "$tmp"
if [ "$rc" -ne 0 ]; then
	rm -f "$tmp" "$out"
	exit "$rc"
fi
mv -f "$tmp" "$dep"
