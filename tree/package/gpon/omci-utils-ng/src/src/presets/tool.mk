# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

LIB_DIR      := src/presets
LIB_DIST     := $(B)/personas.json
# the MIB texts the library keeps as documents (persona/<name>.json): written into persona/<name>.ini by mib_text.py, which takes
# the module's own instances from the vendor's MIB template the build is given (tools/vendor_mibs.py); not kept in git
PERSONA_GEN  := $(shell python3 -B $(LIB_DIR)/mib_text.py --make-targets)
$(PERSONA_GEN) &: $(LIB_DIR)/mib_text.py $(LIB_DIR)/ident_cells.py tools/vendor_mibs.py $(shell python3 -B $(LIB_DIR)/mib_text.py --make-sources)
	python3 -B $(LIB_DIR)/mib_text.py --write
	@touch $(PERSONA_GEN)
LIB_FRAGS    := $(sort $(wildcard $(LIB_DIR)/oem_tables/*.json)) $(LIB_DIR)/gen_oem_classes.py $(LIB_DIR)/json_source.py $(LIB_DIR)/engines.json $(LIB_DIR)/labels.json $(sort $(wildcard $(LIB_DIR)/devices.d/*.json)) \
                $(sort $(wildcard $(LIB_DIR)/models/*.json)) $(sort $(wildcard $(LIB_DIR)/persona/*.ini) $(PERSONA_GEN)) $(LIB_DIR)/quirks.json \
                $(LIB_DIR)/ident_cells.py $(LIB_DIR)/mib_rows.py $(LIB_DIR)/lib_dist.py src/config_onu/co_pure.c \
                $(LIB_DIR)/fidelity.json

LIB_SCHEMA   := $(B)/profile_schema.json
release: $(LIB_DIST) $(LIB_SCHEMA)
$(LIB_SCHEMA): $(LIB_DIR)/profile_schema.py $(LIB_DIR)/ident_cells.py $(LIB_DIR)/mib_rows.py $(LIB_DIR)/lib_dist.py \
               src/common/profile_fields.h tools/profile_fields_src.py src/omcid/omcid_library.c src/profile/pf_doc.c $(LIB_DIST)
	@mkdir -p $(dir $@)
	python3 -B $(LIB_DIR)/profile_schema.py --out $@

$(LIB_DIST): $(LIB_FRAGS)
	@mkdir -p $(dir $@)
	python3 -B $(LIB_DIR)/lib_dist.py --out $@
	@touch $@
