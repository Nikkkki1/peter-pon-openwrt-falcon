# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

FH_DIR  := src/flash_health
OMNG_SRC_flash_health := $(FH_DIR)/flash_health.c   # fh_core.c: OMNG_FLASH_READERS
