#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# pages_id.sh DIR... — one short identifier of the files under the directories given: the first 12 hex digits of a SHA-256
# over each directory's name and, in a fixed order, every file's path inside it with its content's SHA-256 (a symbolic link:
# its target, never followed). Two trees whose files differ in one byte, one name or one link give two identifiers; the
# same files give the same one on any host and in any place on disk.
# The omci-utils-ng package writes it into /etc/peterpon_release as PETERPON_PAGES_ID from the page files the image ships
# (package/luci-app-gpon/htdocs, package/luci-overrides), and LuCI adds it to every page script's and style's URL, so a
# browser fetches the new ones after an upgrade even when the release label and the build date are the same.
# Prints the identifier and a line break · rc 2: a DIR that is not a directory, or no SHA-256 program (sha256sum, or
# OpenWrt's mkhash).
[ $# -gt 0 ] || { echo "pages_id: usage: pages_id.sh DIR..." >&2; exit 2; }
for d in "$@"; do
	[ -d "$d" ] || { echo "pages_id: not a directory: $d" >&2; exit 2; }
done
if command -v sha256sum >/dev/null 2>&1; then
	sha() { sha256sum | cut -d' ' -f1; }
elif command -v mkhash >/dev/null 2>&1; then
	sha() { mkhash sha256; }
else
	echo "pages_id: no sha256sum or mkhash on PATH" >&2
	exit 2
fi
for d in "$@"; do
	printf 'dir %s\n' "${d##*/}"
	( cd "$d" && find . \( -type f -o -type l \) -print | LC_ALL=C sort | while IFS= read -r f; do
		if [ -L "$f" ]; then
			printf '%s link %s\n' "$f" "$(readlink "$f")"
		else
			printf '%s %s\n' "$f" "$(sha < "$f")"
		fi
	done )
done | sha | cut -c1-12
