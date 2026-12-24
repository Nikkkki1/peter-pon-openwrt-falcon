/* SPDX-License-Identifier: GPL-2.0-only */
/* fm_models.h — the model library of the firmware in a slot (fm_models.c) */
#ifndef FM_MODELS_H
#define FM_MODELS_H
#include "base/base.h"
/* the slot's own library (rd reads the slot, slot-relative): *have = a bit per name it has an entry of (n <= 32), *format = its
 * format number (-1 not stated). 0, or -1 when it could not be read (a firmware without one, an unreadable slot) */
int fm_library_has(long (*rd)(void *ctx, void *buf, u32 n, u64 off), void *ctx, u32 size, const char *const *names, u32 n,
		   u32 *have, s32 *format);
#endif
