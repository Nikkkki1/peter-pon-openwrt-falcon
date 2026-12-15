# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

FT_DIR  := src/flash_test
OMNG_SRC_flash_test := $(FT_DIR)/flash_test.c   # ft_core.c, fh_core.c: OMNG_FLASH_READERS
OMNG_FL_flash_test        := -DFLASH_TEST_MTD_WRITE=1
