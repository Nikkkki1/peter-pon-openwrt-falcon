# catalogues.awk — which LuCI catalogues the IMAGE ships, per language (luci-i18n-peterpon).
#
#   awk -f catalogues.awk <TOPDIR>/.config <TOPDIR>/tmp/.packageinfo
#
# prints one line per stock translation package luci.mk defines (LuciTranslation) whose app the image installs:
#   <po language dir> <stock package name> <its source dir, relative to TOPDIR>
# e.g. "ru luci-i18n-base-ru package/luci-overrides/modules/luci-base". A stock translation package is recognised by what
# LuciTranslation gives it, never by its name: `Default: LUCI_LANG_<po dir>||(ALL&&m)` and `Depends: +libc <its app>`; the app
# is in the image when the .config has CONFIG_PACKAGE_<app>=y. The catalogues themselves are <source dir>/po/<po dir>/*.po —
# what LuciTranslation compiles. luci-i18n-peterpon-* (whose Default is "m if LUCI_LANG_…") never matches.
FNR == NR {
	if ($0 ~ /^CONFIG_PACKAGE_[^=]+=y$/) { s = $0; sub(/^CONFIG_PACKAGE_/, "", s); sub(/=y$/, "", s); inimage[s] = 1 }
	next
}
/^Source-Makefile: / { src = $2; sub(/\/Makefile$/, "", src); next }
/^Package: / { pkg = $2; dflt = ""; next }
/^Default: / { dflt = $2; next }
/^Depends: / {
	if (pkg !~ /^luci-i18n-/ || pkg ~ /^luci-i18n-peterpon-/ || dflt !~ /^LUCI_LANG_[A-Za-z_]+\|\|/) next
	lang = dflt; sub(/^LUCI_LANG_/, "", lang); sub(/\|\|.*$/, "", lang)
	n = 0; ok = 1
	for (i = 2; i <= NF; i++) {
		d = $i; sub(/^\+/, "", d)
		if (d == "libc") continue
		n++
		if (!(d in inimage)) ok = 0
	}
	if (n > 0 && ok) print lang, pkg, src
	next
}
