/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_SELFDESC_H
#define OMCID_SELFDESC_H
#include "omcid.h"
#include "base/base.h"
#include <unistd.h>

struct omcid_sd_cp {            /* one ENUM attribute's code points (descriptor +52 pointer / +56 count) */
	u8 attr;
	u8 n;
	const u16 *v;
};
struct omcid_sd_class {
	u16 class_id;
	u8  access;
	u8  support;
	u8  nalarm;
	const u8 *alarms;
	u8  ncp;
	const struct omcid_sd_cp *cp;
	const char *name;           /* the Managed entity's Name (attribute 1): at most 25 bytes, NUL-padded on the wire */
};
extern const struct omcid_sd_class omcid_sd_classes[];   /* sorted by class id */
extern const u32 omcid_sd_nclasses;

#endif
