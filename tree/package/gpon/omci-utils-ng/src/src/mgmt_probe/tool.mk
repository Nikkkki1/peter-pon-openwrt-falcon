# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

MP_DIR  := src/mgmt_probe
OMNG_SRC_mgmt_probe := $(addprefix $(MP_DIR)/,mgmt_probe.c mp_core.c)
