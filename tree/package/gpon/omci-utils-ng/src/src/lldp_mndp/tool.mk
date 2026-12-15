# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

LM_DIR  := src/lldp_mndp
OMNG_SRC_lldp_mndp := $(addprefix $(LM_DIR)/,lldp_mndp.c lm_core.c)
