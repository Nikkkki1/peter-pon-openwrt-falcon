# SPDX-License-Identifier: GPL-2.0-only

GUARD_RUN="${OMCI_NG_RUN:-/var/run/omci-ng}"
GUARD_LOG="$GUARD_RUN/fw_guard.log"
GUARD_SHADOW="$GUARD_RUN/fw_guard.shadow"

guard_on() {
	[ "$(uci -q get gpon.onu.olt_fw_guard)" != "0" ]
}

# the U-Boot variables omcid writes for an OLT software download (and nothing else it writes)
guard_protected() {
	case "$1" in
		committed_image|image0_is_valid|image1_is_valid|image0_version|image1_version|goi_config) return 0 ;;
	esac
	return 1
}

# guard_log <what>: one line, no values
guard_log() {
	logger -t omci-fw-guard "OLT software download: blocked $1 (the flash and the U-Boot env are unchanged; LuCI: GPON > Connection)"
	mkdir -p "$GUARD_RUN" 2>/dev/null
	{ [ -f "$GUARD_LOG" ] && tail -n 19 "$GUARD_LOG"; echo "$(date +%s) $1"; } > "$GUARD_LOG.tmp" 2>/dev/null &&
		mv -f "$GUARD_LOG.tmp" "$GUARD_LOG"
}
