# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

MON_DIR  := src/monitor
OMNG_SRC_monitor := $(addprefix $(MON_DIR)/,monitor.c mon_core.c)
OMNG_FL_monitor  := -DMONITOR_MTD_WRITE=1
