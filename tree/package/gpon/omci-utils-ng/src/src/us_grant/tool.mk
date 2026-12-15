# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

UG_DIR  := src/us_grant
OMNG_SRC_us_grant := $(addprefix $(UG_DIR)/,us_grant.c ug_core.c)
