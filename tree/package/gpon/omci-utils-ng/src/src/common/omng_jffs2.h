/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_JFFS2_H
#define OMNG_JFFS2_H
/* JFFS2's cleanmarker, big-endian as this board writes it: these bytes, then 0xFF to the end, are an erase block that is empty and
 * wholly erased, and a mount takes it as it is */
#define OMNG_JFFS2_CLEAN { 0x19, 0x85, 0x20, 0x03, 0x00, 0x00, 0x00, 0x0c, 0xf0, 0x60, 0xdc, 0x98 }
#define OMNG_JFFS2_CLEAN_LEN 12u
#endif
