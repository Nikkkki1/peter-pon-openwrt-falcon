/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_VALIDATE_H
#define OMCID_VALIDATE_H
#include "omcid.h"
#include "base/base.h"

struct omcid_vd_attr {          /* one attribute descriptor D = record + (n-1)*88, the fields default_me_validate reads */
	u8  n;                  /* attribute number */
	u16 offset;             /* D+8: offset in the ME data */
	u8  size;               /* D+12 top byte */
	u16 prop;               /* D+16: R 0x1, W 0x2, S 0x4, ... N (not supported) 0x100 */
	u16 omcc;               /* D+20: the OMCC versions it exists in */
	u8  getter;             /* D+24 != 0: the attribute has a get handler */
	u8  fmt;                /* D+28: 1 PTR, 2 BF, 3 SINT, 4 UINT, 5 STR, 6 ENUM, 7 TBL */
	u64 min, max;           /* D+32/36, D+40/44 */
	u32 bfmask;             /* D+48 */
	u8  ncp;                /* D+56 (ENUM) */
	const u16 *cp;          /* D+52 (ENUM) */
};
struct omcid_vd_class {
	u16 class_id;
	u8  kind;
	u8  nattr;
	const struct omcid_vd_attr *attrs;
};
extern const struct omcid_vd_class omcid_vd_classes[];   /* sorted by class id */
extern const u32 omcid_vd_nclasses;
extern const struct omcid_vd_class omcid_vd_a4[];        /* the OMCC 0xA4 / 0xB4 layouts (8.19.3's records) */
extern const u32 omcid_vd_a4_n;

const struct omcid_vd_class *omcid_vd_class(u16 class_id);
enum omci_result omcid_default_validate(struct mib *mib, const struct me *me, const u8 *data, u16 *exec_mask);

#endif
