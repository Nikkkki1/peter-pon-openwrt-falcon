/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_CRC32_H
#define LIB_CRC32_H

#include "base/base.h"

/* IEEE 802.3 / zlib / U-Boot env: reflected poly 0xEDB88320, pre- and post-inverted. crc32_ieee(0, p, n) equals zlib's
 * crc32(0, p, n) and U-Boot's; chainable: crc32_ieee(crc32_ieee(0, a, na), b, nb) == the CRC of a||b. */
u32 crc32_ieee(u32 crc, const void *p, size_t n);
/* ITU-T I.363.5 (AAL5 / OMCI baseline message CRC): MSB-first poly 0x04C11DB7, init 0xFFFFFFFF, final invert. */
u32 crc32_aal5(const void *p, size_t n);

#endif
