# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

NGD_DIR   := src/omci_ngd
OMNG_SRC_ngd_guard := $(NGD_DIR)/ngd_guard.c
NGD_PURE  := $(NGD_DIR)/ngd_pure.c $(NGD_DIR)/ngd_ev.c $(NGD_DIR)/ngd_live.c $(NGD_DIR)/ngd_shaper.c $(NGD_DIR)/ngd_api.c \
             $(NGD_DIR)/ngd_drop.c src/trace/trace_dec.c src/common/omng_status.c
NGD_SYS   := $(NGD_DIR)/ngd_drv.c $(NGD_DIR)/ngd_live_sys.c
NGD_UBUS  := $(NGD_DIR)/ngd_ubus.c
OMNG_SRC_omci_ngd = $(NGD_DIR)/omci_ngd.c $(filter-out src/common/omng_status.c $(NGD_DIR)/ngd_live.c src/trace/trace_dec.c,$(NGD_PURE)) \
                    $(filter-out $(NGD_DIR)/ngd_drv.c,$(NGD_SYS)) $(NGD_UBUS) $(NGD_DIR)/ngd_mod.c $(SFP_DAEMON) $(OCAL_MODULE_SRC)
OMNG_FL_omci_ngd  = $(OMCID_GLUE_FL) -DNGD_MODULES -DSFP_I2C_MTD_WRITE=1 -DOCAL_MTD_WRITE=1
