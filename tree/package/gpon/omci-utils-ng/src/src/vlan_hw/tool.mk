# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

VH_DIR  := src/vlan_hw
OMNG_SRC_vlan_hw := $(addprefix $(VH_DIR)/,vlan_hw.c vh.c)
