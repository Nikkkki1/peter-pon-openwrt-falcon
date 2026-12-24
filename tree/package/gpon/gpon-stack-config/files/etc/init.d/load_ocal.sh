#!/bin/sh /etc/rc.common
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2007 OpenWrt.org
# Copyright (C) 2011 lantiq.com
# (behind the web server, 36: a test signal and the clock outputs, which no page needs)
START=37
USE_PROCD=1


start_service() {
	:
}

service_started() {
	# what the hardware set-up printed while it ran beside the scripts (gpon_early)
	cat /var/run/omci-ng/boot.out 2>/dev/null
	config_onu boot ocal --at-boot 1000>&-
}
