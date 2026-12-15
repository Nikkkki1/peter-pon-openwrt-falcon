#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-only
# setup.sh [DIR] — make an OpenWrt build tree that holds this firmware's source.
#
# Clones OpenWrt at the commit in openwrt.pin into DIR (default: ./openwrt), applies patches/ (our changes to OpenWrt's own
# files, made against that commit), lays tree/ over it, takes the feeds at the commits in feeds.pin (a feeds.conf: one
# `src-git NAME URL^COMMIT` per feed), removes the feed copies of the packages tree/ carries its own versions of, and seeds the
# configuration from config.seed. It changes nothing outside DIR and refuses a DIR that exists.
# Afterwards, in DIR: ./scripts/fetch-vendor-files.py --image FILE (or --rootfs DIR, --ssh root@ADDRESS), then make.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
dir=${1:-openwrt}
openwrt_url=${OPENWRT_URL:-https://github.com/openwrt/openwrt.git}

die() { echo "setup.sh: $*" >&2; exit 1; }

for f in openwrt.pin feeds.pin config.seed; do
	[ -s "$here/$f" ] || die "$f is missing beside this script"
done
[ -d "$here/tree" ] && [ -d "$here/patches" ] || die "tree/ and patches/ must be beside this script"
[ ! -e "$dir" ] || die "$dir exists: name a directory that does not"
command -v git >/dev/null || die "git is needed"

pin=$(cat "$here/openwrt.pin")
echo "setup.sh: OpenWrt at $pin into $dir"
git clone "$openwrt_url" "$dir"
git -C "$dir" checkout -q "$pin" || die "OpenWrt has no commit $pin"

# our changes to OpenWrt's own files first (they are made against the pin), then our own files
for p in "$here"/patches/*.patch; do
	git -C "$dir" apply --whitespace=nowarn "$p" || die "$(basename "$p") does not apply"
done
cp -a "$here/tree/." "$dir/"

# the feeds at the commits we built with; a package we carry our own version of must not also come from a feed
cp "$here/feeds.pin" "$dir/feeds.conf"
(
	cd "$dir"
	./scripts/feeds update -a
	./scripts/feeds install -a
	own=$(find package/luci-overrides package/feed-overrides -mindepth 1 -name Makefile 2>/dev/null |
		sed 's#/Makefile$##; s#.*/##' | sort -u | tr '\n' ' ')
	[ -z "$own" ] || ./scripts/feeds uninstall $own
	cp "$here/config.seed" .config
	make defconfig
)

cat <<EOF

setup.sh: done. Next, in $dir:
  ./scripts/fetch-vendor-files.py --image FILE   (a firmware image of the module; needs unsquashfs, from squashfs-tools)
      or --rootfs DIR, or --ssh root@ADDRESS of a module; --check: what is still missing
  make -j\$(nproc)
EOF
