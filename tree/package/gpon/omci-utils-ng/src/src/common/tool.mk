# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

COMMON_DIR := src/common
SCHEMA_DIST := $(B)/status_schema_v1.json
release: $(SCHEMA_DIST)
$(B)/personas.json: | $(SCHEMA_DIST)
$(SCHEMA_DIST): $(COMMON_DIR)/status_schema_v1.json $(COMMON_DIR)/schema_dist.py
	@mkdir -p $(dir $@)
	python3 $(COMMON_DIR)/schema_dist.py $< $@

STRIP_LIB_API := omng_strip_schema_load omng_strip_schema_free omng_strip_schema_bytes omng_strip_path omng_strip_doc
$(BM)/libomng_strip.a: $(COMMON_DIR)/omng_strip.c lib/arena/arena.c lib/str/str.c | $(BM)/obj
	rm -f $(BM)/obj,strip_lib.*.d && rm -rf $(BM)/obj/strip_lib.$$$$ && mkdir -p $(BM)/obj/strip_lib.$$$$ && d=$(BM)/obj/strip_lib.$$$$ && \
	$(CC) $(STATICFL) -DOMNG_STRIP_LIB -I$(COMMON_DIR) -c -o $$d/omng_strip.o $(COMMON_DIR)/omng_strip.c && \
	$(CC) $(STATICFL) -c -o $$d/arena.o lib/arena/arena.c && \
	$(CC) $(STATICFL) -c -o $$d/str.o lib/str/str.c && \
	$(CROSS)ld -r -o $$d/strip.rel $$d/omng_strip.o $$d/arena.o $$d/str.o && \
	$(CROSS)objcopy $(addprefix --keep-global-symbol=,$(STRIP_LIB_API)) $$d/strip.rel $$d/libomng_strip.o && \
	$(CROSS)ar rcs $$d/libomng_strip.a $$d/libomng_strip.o && \
	g=$$($(CROSS)nm -g --defined-only $$d/libomng_strip.a | awk 'NF == 3 { print $$3 }' | sort | tr '\n' ' ') && \
	test "$$g" = "$$(printf '%s\n' $(STRIP_LIB_API) | sort | tr '\n' ' ')" || { echo "libomng_strip.a: globals '$$g'" >&2; exit 1; } && \
	mv -f $$d/libomng_strip.a $@ && rm -rf $$d
release: $(BM)/libomng_strip.a
PROC_LIB_API := proc_spawn
$(BM)/libomng_proc.a: lib/proc/proc.c lib/str/str.c | $(BM)/obj
	rm -f $(BM)/obj,proc_lib.*.d && rm -rf $(BM)/obj/proc_lib.$$$$ && mkdir -p $(BM)/obj/proc_lib.$$$$ && d=$(BM)/obj/proc_lib.$$$$ && \
	$(CC) $(STATICFL) -c -o $$d/proc.o lib/proc/proc.c && \
	$(CC) $(STATICFL) -c -o $$d/str.o lib/str/str.c && \
	$(CROSS)ld -r --gc-sections $(addprefix -u ,$(PROC_LIB_API)) -o $$d/proc.rel $$d/proc.o $$d/str.o && \
	$(CROSS)objcopy --strip-unneeded $(addprefix --keep-global-symbol=,$(PROC_LIB_API)) $$d/proc.rel $$d/libomng_proc.o && \
	$(CROSS)ar rcs $$d/libomng_proc.a $$d/libomng_proc.o && \
	g=$$($(CROSS)nm -g --defined-only $$d/libomng_proc.a | awk 'NF == 3 { print $$3 }' | sort | tr '\n' ' ') && \
	test "$$g" = "$$(printf '%s\n' $(PROC_LIB_API) | sort | tr '\n' ' ')" || { echo "libomng_proc.a: globals '$$g'" >&2; exit 1; } && \
	u=$$($(CROSS)nm -u $$d/libomng_proc.a | awk '{ print $$NF }' | grep -E '^(io|mono|sb|str|arena|parse|slog|evloop)_' | tr '\n' ' ') && \
	test -z "$$u" || { echo "libomng_proc.a: undefined lib/ symbols '$$u'" >&2; exit 1; } && \
	mv -f $$d/libomng_proc.a $@ && rm -rf $$d
release: $(BM)/libomng_proc.a
KEYS_LIB_SRC := src/common/gpon_keys.c src/common/gpon_keys_table.c src/common/omng_intent.c src/common/omng_prof_rows.c \
                src/config_onu/co_pure.c src/sfp_i2c/sfp_img.c lib/str/str.c
KEYS_LIB_API := gk_check gk_check_items gk_row gk_persona_devices_set gk_profile_section PROFILE_FIELDS
$(BM)/libomng_keys.a: $(KEYS_LIB_SRC) | $(BM)/obj
	rm -f $(BM)/obj,keys_lib.*.d && rm -rf $(BM)/obj/keys_lib.$$$$ && mkdir -p $(BM)/obj/keys_lib.$$$$ && d=$(BM)/obj/keys_lib.$$$$ && \
	for s in $(KEYS_LIB_SRC); do $(CC) $(STATICFL) -DGK_NO_TEXTS -I$(COMMON_DIR) -c -o $$d/$$(basename $$s .c).o $$s || exit 1; done && \
	$(CROSS)ld -r --gc-sections $(addprefix -u ,$(KEYS_LIB_API)) -o $$d/keys.rel $$d/*.o && \
	$(CROSS)objcopy --strip-unneeded $(addprefix --keep-global-symbol=,$(KEYS_LIB_API)) $$d/keys.rel $$d/libomng_keys.o && \
	$(CROSS)ar rcs $$d/libomng_keys.a $$d/libomng_keys.o && \
	g=$$($(CROSS)nm -g --defined-only $$d/libomng_keys.a | awk 'NF == 3 { print $$3 }' | sort | tr '\n' ' ') && \
	test "$$g" = "$$(printf '%s\n' $(KEYS_LIB_API) | sort | tr '\n' ' ')" || { echo "libomng_keys.a: globals '$$g'" >&2; exit 1; } && \
	mv -f $$d/libomng_keys.a $@ && rm -rf $$d
release: $(BM)/libomng_keys.a
