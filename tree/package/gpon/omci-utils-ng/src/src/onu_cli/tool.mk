# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

ONU_DIR   := src/onu_cli
OMNG_SRC_onu := $(addprefix $(ONU_DIR)/,onu_cli.c onu_sce.c)
