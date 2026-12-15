#!/bin/sh /etc/rc.common
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2011 OpenWrt.org
# Copyright (C) 2011 lantiq.com

START=33

USE_PROCD=1

OMCID_BIN=/usr/sbin/omcid

start_service() {
	local failsafe_delay why

	if [ -e /var/run/omci-ng/boot_incomplete ]; then
		why=
		{ read -r why < /var/run/omci-ng/boot_incomplete; } 2>/dev/null
		logger -p daemon.err -t "[omcid]" "omcid not started: the module's start-up did not complete (${why:-reason unknown}); the PON line stays off until a reboot completes it"
		return 0
	fi

	failsafe_delay=$(uci -q get gpon.onu.failsafe_delay)
	set -f
	set -- $failsafe_delay
	set +f
	failsafe_delay=$*
	if [ -n "$failsafe_delay" ] && ! printf 'gpon.onu.failsafe_delay=%s\n' "$failsafe_delay" | config_onu key_check >/dev/null 2>&1; then
		logger -p daemon.err -t "[omcid]" "gpon.onu.failsafe_delay '$failsafe_delay' is not a number of seconds from 0 to 3600: omcid starts without a delay"
		failsafe_delay=
	fi
	if [ ! -e /var/run/omci-ng/omcid.json ] && [ -n "$failsafe_delay" ] && [ "$failsafe_delay" -gt 0 ] 2>/dev/null; then
		logger -t "[omcid]" "Failsafe delay: waiting $failsafe_delay seconds before starting omcid ..."
		sleep "$failsafe_delay"
	fi

	config_onu cred_check

	procd_open_instance
	procd_set_param respawn
	procd_set_param command ${OMCID_BIN}
	procd_set_param stdout 1
	procd_set_param stderr 1
	procd_set_param nice -5
	procd_set_param env PATH=/usr/libexec/omci-ng/guard:/usr/sbin:/usr/bin:/sbin:/bin
	procd_close_instance
}

reload_service() {
	procd_send_signal omcid.sh '*' HUP
}
