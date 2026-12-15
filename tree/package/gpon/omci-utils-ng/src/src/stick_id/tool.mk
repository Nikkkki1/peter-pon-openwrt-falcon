# SPDX-License-Identifier: GPL-2.0-only
.DEFAULT_GOAL := all

OMNG_SRC_stick_id         := src/stick_id/stick_id.c   # ui_core.c + ui_hash.c: OMNG_SHARED
SID_OMNG_SHARED           := src/stick_id/sid_core.c src/stick_id/sid_read.c
