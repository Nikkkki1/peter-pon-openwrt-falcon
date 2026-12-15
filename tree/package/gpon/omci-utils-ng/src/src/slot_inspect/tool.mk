# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

OMNG_SRC_slot_inspect     := src/slot_inspect/slot_inspect.c   # its decoders: OMNG_FLASH_READERS (shared with slot_verify)
$(BM)/omngobj/sh/si_xz.o: $(wildcard src/slot_inspect/xz-embedded/*.h src/slot_inspect/xz-embedded/*.c)
