/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef SFP_TC_WINDOW_GUARD_H
#define SFP_TC_WINDOW_GUARD_H

/* 1 when no byte of [phys, phys + size) is System RAM, 0 otherwise */
static int sfp_tc_window_free(unsigned long phys, unsigned long size)
{
	return region_intersects(phys, size, IORESOURCE_SYSTEM_RAM, IORES_DESC_NONE) == REGION_DISJOINT;
}

#endif
