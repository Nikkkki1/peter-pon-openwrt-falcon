/* SPDX-License-Identifier: GPL-2.0-only */
/* sha512crypt.c — SHA-512 crypt (PURE): musl's crypt_sha512.c (beside this file, third-party, MIT) compiled as ONE translation
 * unit of ours, so the imported file stays upstream's text (README.md here: what was changed) while the tree's strict warnings
 * are relaxed for it only — the same arrangement as src/slot_inspect/si_xz.c for xz-embedded. sha512crypt.h is its prototype. */
#include "sha512crypt/sha512crypt.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-braces"
#include "sha512crypt/crypt_sha512.c"
#pragma GCC diagnostic pop
