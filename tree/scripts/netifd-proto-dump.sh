#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
#
# netifd-proto-dump.sh SCRIPT HELPERS JSHN > SCRIPT.dump
#
# What a netifd protocol handler (SCRIPT, a /lib/netifd/proto/*.sh) answers to `SCRIPT '' dump`: its name, its options and
# their types. netifd asks every handler at each start, and on a small device each answer costs a shell with four libraries and a
# JSON program; the answer is a constant of the script, so it is written here, when the package is built, by the script itself
# (our netifd reads it). HELPERS: the directory with netifd's netifd-proto.sh and utils.sh; JSHN: libubox's jshn.sh.
# The host's jshn must be in PATH.
#
# Left out of the run: the libraries of the target (/lib/...), which only a set-up needs, and a test for the program the
# handler runs (`[ -x ... ] || exit 0`): the package that installs the handler brings or requires it.
set -e
[ -f "$1" ] && [ -f "$2/netifd-proto.sh" ] && [ -f "$2/utils.sh" ] && [ -f "$3" ] || {
	echo "usage: $0 SCRIPT HELPERS JSHN" >&2
	exit 2
}
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/proto"
cp "$2/utils.sh" "$tmp/"
sed -e "s#/usr/share/libubox/jshn.sh#$tmp/jshn.sh#g" "$2/netifd-proto.sh" > "$tmp/netifd-proto.sh"
cp "$3" "$tmp/jshn.sh"
sed -e '/^\. \/lib\//d' -e '/^\[ -x .* \] || exit 0$/d' "$1" > "$tmp/proto/handler.sh"
cd "$tmp/proto"
NETIFD_MAIN_DIR="$tmp" bash ./handler.sh '' dump > "$tmp/out"
grep -q '^{ "name": "[a-z0-9_-]*", "config": \[ .* }$' "$tmp/out" || {
	echo "$0: $1 gave no description" >&2
	exit 1
}
cat "$tmp/out"
