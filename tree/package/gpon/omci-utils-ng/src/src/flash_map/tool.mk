# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

FM_DIR  := src/flash_map
OMNG_SRC_flash_map := $(FM_DIR)/flash_map.c $(FM_DIR)/fm_core.c $(FM_DIR)/fm_models.c
OMNG_FL_flash_map  := -DFLASH_MAP_MTD_WRITE=1
