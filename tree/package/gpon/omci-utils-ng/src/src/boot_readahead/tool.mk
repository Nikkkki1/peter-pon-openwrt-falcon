# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

BRA_DIR       := src/boot_readahead
BRA_SRC       := $(BRA_DIR)/boot_readahead.c lib/crc32/crc32.c
BRA_HDR       := src/common/omng_bootjob.h src/common/omng_envsafe.h lib/crc32/crc32.h
$(BM)/boot_readahead: $(BRA_SRC) $(BRA_HDR)
	$(CC) $(STATICFL) -Isrc/common $(LTO_LD) $(LDDYN) -o $@ $(BRA_SRC)

$(BM)/boot_readahead.stripped: $(BM)/boot_readahead
	$(STRIP) -o $@ $<
