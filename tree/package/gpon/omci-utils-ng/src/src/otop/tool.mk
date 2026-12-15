# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

OTOP_DIR  := src/otop
OMNG_SRC_otop := $(addprefix $(OTOP_DIR)/,otop.c otop_status.c otop_monitor.c otop_range.c otop_fusing.c otop_alarms.c \
                 otop_config.c)
