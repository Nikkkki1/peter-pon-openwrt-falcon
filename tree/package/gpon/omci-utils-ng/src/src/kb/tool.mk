# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

KB_DIR  := src/kb
KB_DIST := $(B)/kb.json

release: $(KB_DIST)
$(KB_DIST): $(KB_DIR)/kb.json $(KB_DIR)/kb_dist.py
	@mkdir -p $(dir $@)
	python3 $(KB_DIR)/kb_dist.py $< $@
