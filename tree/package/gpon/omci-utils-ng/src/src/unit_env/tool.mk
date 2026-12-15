# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

UE_DIR   := src/unit_env
OMNG_SRC_unit_env := $(addprefix $(UE_DIR)/,unit_env.c ue_core.c ue_envtest.c)
OMNG_FL_unit_env          := -DUNIT_ENV_MTD_WRITE=1
