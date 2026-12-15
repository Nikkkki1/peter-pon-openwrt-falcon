# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

GTOP_DIR  := src/gtop
OMNG_SRC_gtop := $(addprefix $(GTOP_DIR)/,gtop.c gtop_fmt.c)
