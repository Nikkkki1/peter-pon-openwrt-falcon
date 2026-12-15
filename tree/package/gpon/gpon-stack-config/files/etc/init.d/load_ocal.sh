#!/bin/sh /etc/rc.common
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (C) 2007 OpenWrt.org
# Copyright (C) 2011 lantiq.com
START=34
USE_PROCD=1


start_service() {
	:
}

service_started() {
	config_onu boot ocal --at-boot 1000>&-
}
