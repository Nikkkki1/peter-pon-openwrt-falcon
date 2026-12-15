# SPDX-License-Identifier: GPL-2.0-only
omng_say() {
	local pri=13 sev=notice
	case "$3" in
	info) pri=14 sev=info ;;
	warn) pri=12 sev=warn ;;
	err) pri=11 sev=err ;;
	esac
	if [ -S "$IPKG_INSTROOT/dev/log" ]; then
		logger -t "$1" -p "user.$sev" "$2"
	else
		printf '<%d>%s: %s\n' "$pri" "$1" "$2" >> "$IPKG_INSTROOT/dev/kmsg" 2>/dev/null
	fi
}
