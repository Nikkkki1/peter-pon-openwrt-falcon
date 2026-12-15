/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_TC_IO_H
#define SFP_TC_IO_H

typedef unsigned char u8;
typedef unsigned int u32;

/* GPIO1 (pins 32-63): offsets of gpio_reg.h / gpio-falcon.c */
#define G_OUT		0x00
#define G_IN		0x04
#define G_IRNCR		0x20
#define G_IRNENSET	0x30
#define G_OUTSET	0x40
#define G_OUTCLR	0x44
#define G_DIRSET	0x48
#define G_DIRCLR	0x4C

#ifndef SFP_TC_HOST
#define GPIO1		((volatile u32 *)0xBE800100u)	/* KSEG1: uncached, no TLB */
#define REGION_ADDR	0x9F200200u			/* drv_sfp_i2c.h SFP_I2C_SLAVE_BASE (KSEG0) */

static inline u32 gin(void) { return GPIO1[G_IN / 4]; }
static inline u32 gpeek(void) { return GPIO1[G_IN / 4]; }
static inline u32 gcap(void) { return GPIO1[G_IRNCR / 4]; }
static inline void gw(u32 off, u32 v) { GPIO1[off / 4] = v; }
static inline u32 now(void)
{
	u32 c;

	__asm__ __volatile__("mfc0 %0, $9" : "=r"(c));
	return c;
}
static inline void park(void) { __asm__ __volatile__("wait" ::: "memory"); }
static inline void sync_mem(void) { __asm__ __volatile__("sync" ::: "memory"); }
#define COST(n)		do { } while (0)
#else
u32 gin(void);
u32 gpeek(void);
u32 gcap(void);
void gw(u32 off, u32 v);
u32 now(void);
void park(void);
static inline void sync_mem(void) { }
void sim_cost(unsigned int n);
#define COST(n)		sim_cost(n)
extern unsigned char sim_region[];
#define REGION_ADDR	((unsigned long)sim_region)
#endif

#define COUNT_PER_US	200u		/* Count runs at CPU/2 = 200 MHz on this SoC (count_hz in /proc/driver/sfp_i2c/stats) */

#endif
