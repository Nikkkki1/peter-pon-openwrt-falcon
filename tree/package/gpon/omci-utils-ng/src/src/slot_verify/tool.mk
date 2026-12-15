# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

SV_DIR  := src/slot_verify
OMNG_SRC_slot_verify := $(addprefix $(SV_DIR)/,slot_verify.c sv_core.c)   # the decoders: OMNG_FLASH_READERS
