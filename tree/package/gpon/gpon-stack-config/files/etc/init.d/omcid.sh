#!/bin/sh /etc/rc.common
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2011 OpenWrt.org
# Copyright (C) 2011 lantiq.com

# START=14: right after /etc/init.d/gpon (13), the whole hardware set-up — the PON line first. The firewall (19) and the network
# service (20) start after it, and the log daemon (15) too: until netifd takes the interfaces up the drivers hand no frame of theirs to the kernel, so the
# ruleset is in place before one can arrive. What omcid asks netifd for waits until netifd runs.
START=14

USE_PROCD=1

OMCID_BIN=/usr/sbin/omcid

# (the log daemon starts after this script)
. /lib/functions/omng_say.sh

start_service() {
	local failsafe_delay why

	# the hardware set-up runs beside the start's first scripts (gpon_early): this one waits for its end
	if [ -e /var/run/omci-ng/boot.lock ]; then
		exec 9< /var/run/omci-ng/boot.lock
		flock 9
		exec 9<&-
	fi

	if [ -e /var/run/omci-ng/boot_incomplete ]; then
		why=
		{ read -r why < /var/run/omci-ng/boot_incomplete; } 2>/dev/null
		omng_say "[omcid]" "omcid not started: the module's start-up did not complete (${why:-reason unknown}); the PON line stays off until a reboot completes it" err
		return 0
	fi

	# omcid starts at once all the same: the LAN port, SSH and the web interface, which the window is for, work only once it runs.
	# The PON line is held down instead (`config_onu failsafe_hold`), and a second instance lets it go when the time is over.
	failsafe_delay=$(uci -q get gpon.onu.failsafe_delay)
	set -f
	set -- $failsafe_delay
	set +f
	failsafe_delay=$*
	if [ -n "$failsafe_delay" ] && ! printf 'gpon.onu.failsafe_delay=%s\n' "$failsafe_delay" | config_onu key_check >/dev/null 2>&1; then
		omng_say "[omcid]" "gpon.onu.failsafe_delay '$failsafe_delay' is not a number of seconds from 0 to 3600: omcid starts without a delay" err
		failsafe_delay=
	fi
	if [ ! -e /var/run/omci-ng/omcid.json ] && [ -n "$failsafe_delay" ] && [ "$failsafe_delay" -gt 0 ] 2>/dev/null; then
		config_onu failsafe_hold "$failsafe_delay" || failsafe_delay=
	else
		failsafe_delay=
	fi
	# (started again while the delay runs: the rest of it)
	[ -e /var/run/omci-ng/line_hold.failsafe ] && failsafe_delay=1

	procd_open_instance
	procd_set_param respawn
	procd_set_param command ${OMCID_BIN}
	procd_set_param stdout 1
	procd_set_param stderr 1
	procd_set_param nice -5
	procd_set_param env PATH=/usr/libexec/omci-ng/guard:/usr/sbin:/usr/bin:/sbin:/bin
	procd_close_instance

	[ -z "$failsafe_delay" ] || {
		procd_open_instance failsafe
		procd_set_param command /usr/sbin/config_onu failsafe_wait
		procd_close_instance
	}
}

# After procd has started omcid, which does not read the result. Nothing to say about a start that was held.
service_started() {
	[ -e /var/run/omci-ng/boot_incomplete ] || config_onu cred_check
}

reload_service() {
	procd_send_signal omcid.sh instance1 HUP
}
