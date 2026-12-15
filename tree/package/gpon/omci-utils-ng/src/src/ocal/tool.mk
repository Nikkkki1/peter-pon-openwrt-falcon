# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

OCAL_DIR := src/ocal
OCAL_MODULE_SRC := $(addprefix $(OCAL_DIR)/,ocal_cli.c ocal_cal.c ocal_goi.c ocal_table.c ocal_sscanf.c ocal_server.c)
OMNG_SRC_ocal := $(OCAL_DIR)/ocal_main.c
