#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
out=$1
[ -n "$out" ] || { echo "release_write: usage: release_write.sh OUT KEY..." >&2; exit 2; }
shift
tmp="$out.tmp.$$"
: > "$tmp" || exit 1
nl='
'
for k in "$@"; do
	case $k in
	''|[!A-Za-z_]*|*[!A-Za-z0-9_]*) echo "release_write: not a key name: '$k'" >&2; rm -f "$tmp"; exit 2 ;;
	esac
	eval "v=\${$k-}"
	case $v in
	*"$nl"*) echo "release_write: the value of $k holds a line break" >&2; rm -f "$tmp"; exit 2 ;;
	esac
	e=$(printf '%s' "$v" | sed 's/[\\"$`]/\\&/g') || { rm -f "$tmp"; exit 1; }
	printf '%s="%s"\n' "$k" "$e" >> "$tmp" || { rm -f "$tmp"; exit 1; }
done
mv -f "$tmp" "$out"
