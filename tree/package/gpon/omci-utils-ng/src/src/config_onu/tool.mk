# SPDX-License-Identifier: GPL-2.0-only
CO_DIR   := src/config_onu
CO_APPLET_PURE := $(addprefix $(CO_DIR)/,co_stall.c co_cred.c boot/cb_pure.c)
CO_BOOT        := $(addprefix $(CO_DIR)/boot/,cb_main.c cb_sys.c cb_steps.c)
CO_APPLET_SYS  := $(addprefix $(CO_DIR)/,co_sys.c co_hold.c config_onu.c co_knobs.c co_uboot_cmd.c co_stall_sys.c co_cred_sys.c) $(CO_BOOT)
OMNG_SRC_config_onu := $(CO_APPLET_SYS) $(CO_APPLET_PURE)
OMNG_FL_config_onu  := -DCONFIG_ONU_MTD_WRITE=1
