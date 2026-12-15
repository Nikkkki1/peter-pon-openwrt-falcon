# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

BRA_DIR       := src/boot_readahead
$(BM)/boot_readahead: $(BRA_DIR)/boot_readahead.c
	$(CC) $(STATICFL) $(LTO_LD) $(LDDYN) -o $@ $(BRA_DIR)/boot_readahead.c

$(BM)/boot_readahead.stripped: $(BM)/boot_readahead
	$(STRIP) -o $@ $<
