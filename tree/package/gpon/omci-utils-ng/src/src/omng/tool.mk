# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

OMNG_DIR     := src/omng
OMNG_APPLETS := config_onu monitor sfp_i2c omci_pipe ocal_pipe omci_trace
OMNG_INC     := -Isrc/common -Isrc/pipes -Isrc/config_onu -Isrc/monitor -Isrc/sfp_i2c -Isrc/trace \
                -Isrc/omci_ngd -Isrc/top
OMNG_GOI_ENGINE := src/optic/optic_cal.c src/goi_decode/gd_core.c src/goi_decode/gd_fields.c \
                   src/config_onu/co_goi.c src/config_onu/co_goirec.c src/config_onu/co_inflate.c src/config_onu/co_pure.c \
                   src/common/omng_board.c src/common/omng_board_sys.c
OMNG_SEALED_TO_SHARED := src/config_onu/co_uboot.c src/qos_hw/qh.c src/qos_hw/qh_main.c src/omci_ngd/ngd_drv.c src/omci_ngd/ngd_live.c \
                         src/trace/trace_dec.c src/otop/otop_common.c
OMNG_FLASH_READERS := $(addprefix src/slot_inspect/,si_core.c si_sqfs.c si_erofs.c si_pkg.c si_xz.c) \
                      src/flash_health/fh_core.c src/flash_test/ft_core.c \
                      src/uboot_inspect/ui_core.c src/uboot_inspect/ui_hash.c
OMNG_SHARED  := src/common/omng_soe.c src/common/omng_gpio.c src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/gpon_keys_tsv.c src/common/gpon_keys_facts.c src/common/omng_service.c src/common/omng_prof_rows.c src/common/omng_draft.c src/common/omng_intent.c src/common/omng_status.c src/common/omng_reboot.c src/common/omng_line.c src/common/omng_env.c src/common/omng_envdoc.c src/common/omng_unitsnap.c src/common/omng_release.c src/common/omng_cmdline.c src/pipes/pipe_client.c src/pipes/pipe_cli.c src/pipes/omci_cli_call.c src/sfp_i2c/sfp_img.c \
                src/common/omng_ubus.c src/common/omng_fwzone.c src/common/omng_fwzone_sys.c \
                src/top/top_core.c \
                $(OMNG_GOI_ENGINE) $(OMNG_FLASH_READERS) $(OMNG_SEALED_TO_SHARED) $(SFP_OMNG_SHARED) $(SID_OMNG_SHARED)

OMNG_APPLETS              += qos_hw
OMNG_INC                  += -Isrc/qos_hw
OMNG_APPLETS              += vlan_hw
OMNG_INC                  += -Isrc/vlan_hw
OMNG_APPLETS              += slot_inspect
OMNG_INC                  += -Isrc/slot_inspect -Isrc/slot_inspect/xz-embedded
OMNG_APPLETS              += uboot_inspect
OMNG_INC                  += -Isrc/uboot_inspect
OMNG_APPLETS              += flash_test
OMNG_INC                  += -Isrc/flash_test
OMNG_APPLETS              += slot_verify
OMNG_INC                  += -Isrc/slot_verify
OMNG_APPLETS              += flash_map
OMNG_INC                  += -Isrc/flash_map
OMNG_APPLETS              += stick_id
OMNG_INC                  += -Isrc/stick_id
OMNG_APPLETS              += reboot_unit
OMNG_APPLETS              += olt_image
OMNG_APPLETS              += mib
OMNG_APPLETS              += goi_decode
OMNG_INC                  += -Isrc/goi_decode
OMNG_APPLETS              += goi_normalise

OMNG_APPLETS              += us_grant
OMNG_INC                  += -Isrc/us_grant

OMNG_APPLETS              += mgmt_probe
OMNG_INC                  += -Isrc/mgmt_probe

OMNG_APPLETS              += flash_health
OMNG_INC                  += -Isrc/flash_health

OMNG_APPLETS              += unit_env
OMNG_INC                  += -Isrc/unit_env


OMNG_APPLETS              += onu

OMNG_APPLETS              += otop gtop
OMNG_INC                  += -Isrc/otop

OMNG_APPLETS              += optic
OMNG_INC                  += -Isrc/optic

OMNG_APPLETS              += omci_simulate

OMNG_APPLETS              += gexdump

OMNG_APPLETS              += ocal
OMNG_INC                  += -Isrc/ocal

OMNG_APPLETS              += omci_ngd

OMNG_APPLETS              += ngd_guard

OMNG_APPLETS              += agent
OMNG_INC                  += -Isrc/agent

OMNG_APPLETS              += profile
OMNG_INC                  += -Isrc/profile

OMNG_APPLETS              += lldp_mndp
OMNG_INC                  += -Isrc/lldp_mndp

$(foreach a,$(OMNG_APPLETS),$(if $(strip $(OMNG_SRC_$(a))),,$(error src/omng/tool.mk: applet '$(a)' has no OMNG_SRC_$(a) - define it in its own tool.mk)))

OMNG_SH_OBJS := $(patsubst %.c,$(BM)/omngobj/sh/%.o,$(notdir $(OMNG_SHARED)))
OMNG_AP_OBJS := $(foreach a,$(OMNG_APPLETS),$(BM)/omngobj/ap/$(a).o)

$(BM)/omngobj/sh $(BM)/omngobj/ap $(BL)/omngobj/sh:
	mkdir -p $@

OMNG_CC_SH   = $(CC) $(STATICFL) $(3) $(OMNG_INC) $(OMNG_SH_FL_$(basename $(notdir $(1)))) -c $(1) -o $(2)
OMNG_CC_AP   = $(CC) $(STATICFL) $(OMNG_INC) $(OMNG_FL_$(1)) -Dmain=omng_$(1)_main -include $(OMNG_DIR)/applet.h -c $(2) -o $(3)$(if $(4), $(4))
OMNG_LD_AP   = $(CROSS)ld -r -o $(BM)/omngobj/ap/$(1).rel $(BM)/omngobj/ap/$(1).d/*.o
OMNG_OC_AP   = $(CROSS)objcopy --keep-global-symbol=omng_$(1)_main $(BM)/omngobj/ap/$(1).rel $(BM)/omngobj/ap/$(1).o
OMNG_CC_MAIN = $(CC) $(STATICFL) $(3) '-DOMNG_NAME="omng"' '-DOMNG_APPLETS=$(foreach a,$(OMNG_APPLETS),X($(a)))' -c $(1) -o $(2)

# ($(1) a source, $(2) the object directory, $(3) the extra flags)
define OMNG_SHARED_RULE
$(2)/omngobj/sh/$(basename $(notdir $(1))).o: $(1) | $(2)/omngobj/sh
	$$(call OMNG_CC_SH,$$<,$$@,$(3))
endef
$(foreach s,$(OMNG_SHARED),$(eval $(call OMNG_SHARED_RULE,$(s),$(BM))))
$(foreach s,$(OMNG_SHARED),$(eval $(call OMNG_SHARED_RULE,$(s),$(BL),$(LTO_FL))))

define OMNG_APPLET_RULE
$(BM)/omngobj/ap/$(1).o: $$(OMNG_SRC_$(1)) $(OMNG_DIR)/tool.mk \
		$$(wildcard $$(dir $$(firstword $$(OMNG_SRC_$(1))))tool.mk) | $(BM)/omngobj/ap
	rm -rf $(BM)/omngobj/ap/$(1).d && mkdir -p $(BM)/omngobj/ap/$(1).d && rm -f $(BM)/omngobj,ap,$(1).d,*.o.d
	set -e; for f in $$(OMNG_SRC_$(1)); do \
	  $$(call OMNG_CC_AP,$(1),$$$$f,$(BM)/omngobj/ap/$(1).d/$$$$(basename $$$$f .c).o); done
	$$(call OMNG_LD_AP,$(1))
	$$(call OMNG_OC_AP,$(1))
endef
$(foreach a,$(OMNG_APPLETS),$(eval $(call OMNG_APPLET_RULE,$(a))))

OMNG_AP_LOBJ  = $(BL)/omngobj/ap/$(1).d/$(basename $(notdir $(2))).o
OMNG_AP_LOBJS = $(foreach a,$(OMNG_APPLETS),$(foreach f,$(OMNG_SRC_$(a)),$(call OMNG_AP_LOBJ,$(a),$(f))))
define OMNG_APPLET_LTO_RULE
$(call OMNG_AP_LOBJ,$(1),$(2)): $(2) $(OMNG_DIR)/tool.mk $$(wildcard $$(dir $$(firstword $$(OMNG_SRC_$(1))))tool.mk)
	@mkdir -p $$(@D)
	$$(call OMNG_CC_AP,$(1),$(2),$$@,$(LTO_FL))
endef
$(foreach a,$(OMNG_APPLETS),$(foreach f,$(OMNG_SRC_$(a)),$(eval $(call OMNG_APPLET_LTO_RULE,$(a),$(f)))))
OMNG_UNSEAL_CHK = python3 $(OMNG_DIR)/unseal_check.py --nm $(CROSS)gcc-nm \
	$(foreach a,$(OMNG_APPLETS),--applet '$(a)=$(foreach f,$(OMNG_SRC_$(a)),$(call OMNG_AP_LOBJ,$(a),$(f)))') \
	--other '$(BL)/omngobj/main.o $(patsubst $(BM)/%,$(BL)/%,$(OMNG_SH_OBJS) $(BM)/libng.a) $(OMNG_UB_LIBS) \
	         $(shell $(MIPSCC) $(STATICFL) -print-file-name=libc.a) $(shell $(MIPSCC) $(STATICFL) -print-libgcc-file-name)'

$(BM)/omngobj/main.o: $(OMNG_DIR)/omng.c $(OMNG_DIR)/tool.mk | $(BM)/omngobj/ap
	$(call OMNG_CC_MAIN,$<,$@)
$(BL)/omngobj/main.o: $(OMNG_DIR)/omng.c $(OMNG_DIR)/tool.mk | $(BL)/omngobj/sh
	$(call OMNG_CC_MAIN,$<,$@,$(LTO_FL))

OMNG_UB_LIBS = $(TARGET_STAGING)/usr/lib/libubus.a $(TARGET_STAGING)/usr/lib/libubox.a
OMNG_LINK_IN = $(patsubst $(BM)/%,$(1)/%,$(BM)/omngobj/main.o) $(if $(filter $(BL),$(1)),$(OMNG_AP_LOBJS),$(OMNG_AP_OBJS)) \
               $(patsubst $(BM)/%,$(1)/%,$(OMNG_SH_OBJS) $(BM)/libng.a)
OMNG_LINK    = $(CC) $(STATICFL) $(LDSTATIC) $(3) -o $(1) $(call OMNG_LINK_IN,$(2)) $(OMNG_UB_LIBS) -lpthread -lm
OMNG_STRIP   = $(STRIP) -o $(1) $(2)
$(BM)/omng.full: $(call OMNG_LINK_IN,$(REL)) $(if $(TARGET_STAGING),$(OMNG_UB_LIBS))
	$(OMCID_GLUE_CHK)
	$(if $(LTO_ON),$(OMNG_UNSEAL_CHK))
	$(call OMNG_LINK,$@,$(REL),$(LTO_LD))
$(BM)/omng: $(BM)/omng.full
	$(call OMNG_STRIP,$@,$<)
