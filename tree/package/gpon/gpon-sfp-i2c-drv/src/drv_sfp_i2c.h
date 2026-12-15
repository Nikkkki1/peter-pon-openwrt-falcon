/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */

#ifndef _DRV_SFP_I2C_H
#define _DRV_SFP_I2C_H

#include <linux/types.h>
#include <linux/stddef.h>      /* offsetof() — not guaranteed by linux/types.h */
#include <linux/build_bug.h>   /* static_assert() */

#define SFP_I2C_SLAVE_BASE      0x9F200200u
#define SFP_I2C_REGION_SIZE     0x7ACu          /* 1964 B — memset to 0 as init's FIRST real act */
#define SFP_I2C_INSTANCES       2               /* two minors, "sfp_eeprom0" and "sfp_eeprom1" */
#define SFP_I2C_INSTANCE_STRIDE 0x3D0u          /* 976 B */

#define SFP_I2C_DATA_SIZE       640u
#define SFP_I2C_WP_SIZE         256u
#define SFP_I2C_FLAG_BYTES      32u             /* 32 B == a 256-bit bitmap, one bit per data byte */
#define SFP_I2C_FLAG_BITS       256u

struct sfp_i2c_instance {
	u8  cursor;                             /* +0x000 the byte cursor: +1 per byte, WRAPS at 256 */
	u8  data[SFP_I2C_DATA_SIZE];            /* +0x001 .. +0x280 emulated EEPROM contents */
	u8  wp[SFP_I2C_WP_SIZE];                /* +0x281 .. +0x380 write protect: one byte per data byte, a set bit protects that data bit from host writes */
	u8  wr_flags[SFP_I2C_FLAG_BYTES];       /* +0x381 .. +0x3A0 "written" bitmap; poll() scans these */
	u8  rd_flags[SFP_I2C_FLAG_BYTES];       /* +0x3A1 .. +0x3C0 "read" bitmap */
	u8  state;                              /* +0x3C1 — NOT a gate: the vendor's ioctl path loads it and never uses it */
	u8  i2c_addr;                           /* +0x3C2 this instance's I2C slave address */
	u8  write_pending;
	u32 password;                           /* +0x3C4 the host-entered unlock password */
	u8  unknown_3c8[4];
	u32 unlock_level;                       /* +0x3CC access level; MUST stay 32-bit (read as a word; a u8 lands on the wrong byte on big-endian) */
};


struct sfp_i2c_region {
	struct sfp_i2c_instance inst[SFP_I2C_INSTANCES];
	u32 gpio_sda;                           /* +0x7A0 = 39 */
	u32 gpio_scl;                           /* +0x7A4 = 40 */
	u32 processing_enable;                  /* +0x7A8 write-only doorbell to the engine */
};

/* Layout is load-bearing: it is an ABI with the EEPROM engine (engine/sfp_i2c_tc.c mirrors it with its own asserts)
 * and, through the ioctls, with 7.5.1's userland. Assert it so drift fails the BUILD instead of the EEPROM. */
static_assert(offsetof(struct sfp_i2c_instance, cursor)      == 0x000, "cursor moved");
static_assert(offsetof(struct sfp_i2c_instance, data)        == 0x001, "data must start at +1");
static_assert(offsetof(struct sfp_i2c_instance, wp)          == 0x281, "wp moved");
static_assert(offsetof(struct sfp_i2c_instance, wr_flags)    == 0x381, "wr_flags moved");
static_assert(offsetof(struct sfp_i2c_instance, rd_flags)    == 0x3A1, "rd_flags moved");
static_assert(offsetof(struct sfp_i2c_instance, state)       == 0x3C1, "state moved");
static_assert(offsetof(struct sfp_i2c_instance, i2c_addr)    == 0x3C2, "i2c_addr moved");
static_assert(offsetof(struct sfp_i2c_instance, write_pending) == 0x3C3, "write_pending moved");
static_assert(offsetof(struct sfp_i2c_instance, password)    == 0x3C4, "password moved");
static_assert(offsetof(struct sfp_i2c_instance, unlock_level) == 0x3CC, "unlock_level moved");
static_assert(sizeof(struct sfp_i2c_instance) == SFP_I2C_INSTANCE_STRIDE, "instance stride != 0x3D0");
static_assert(offsetof(struct sfp_i2c_region, gpio_sda)          == 0x7A0, "gpio_sda moved");
static_assert(offsetof(struct sfp_i2c_region, gpio_scl)          == 0x7A4, "gpio_scl moved");
static_assert(offsetof(struct sfp_i2c_region, processing_enable) == 0x7A8, "doorbell moved");
static_assert(sizeof(struct sfp_i2c_region) == SFP_I2C_REGION_SIZE, "region != 0x7AC");
static_assert(sizeof(u32) == 4, "u32 assumption");

#define SFP_I2C_GPIO_SDA        39
#define SFP_I2C_GPIO_SCL        40
#define SFP_I2C_GPIO_UNLOCK     34

/* Platform clock/reset gate, symmetric between init and cleanup. */
#define SFP_I2C_SYSCTL_MODULE   0
#define SFP_I2C_SYSCTL_MASK     0x02000000u     /* bit 25 */


#define SFP_I2C_IOC_NR(cmd)     ((cmd) & 0xffu)
#define SFP_I2C_IOC_SIZE(cmd)   (((cmd) >> 16) & 0x1fffu)   /* 13 bits — MIPS's own _IOC_SIZEBITS */
#define SFP_I2C_IO_BUF_SIZE     672u                        /* == 0x2A0, the size threshold */
#define SFP_I2C_IOC_MAGIC       0x53u   /* 'S' — the _IOC_TYPE every command must carry */
#define SFP_I2C_IOC_TYPE(cmd)   (((cmd) >> 8) & 0xffu)

#define SFP_I2C_ERR_BUFSIZE     (-0x16)  /* -22 EINVAL — dispatcher: claimed size >= 672 */
#define SFP_I2C_ERR_DISPATCH    (-5)     /* dispatcher: wrong _IOC_TYPE, nr >= 14, or id != nr */
#define SFP_I2C_ERR_RANGE       (-3)     /* a HANDLER's own payload-range violation */
#define SFP_I2C_ERR_BADVALUE    (-1)     /* only drv_sfp_i2c_a0_eeprom_wp_set's bad-value case */
#define SFP_I2C_ERR_NODEV       (-0x13)  /* -19 ENODEV — open(): bad minor, or region not set up */
/* ⚠ A HANDLER'S RETURN IS A PAYLOAD, NOT THE SYSCALL RESULT. The dispatcher stores it into the
 *   userland descriptor and ioctl() itself returns 0. The syscall can only ever return
 *   0, SFP_I2C_ERR_DISPATCH or SFP_I2C_ERR_BUFSIZE. So -3 and -1 are values userland READS, and
 *   changing them changes the wire ABI with the stock userland we run. */

struct sfp_i2c_block_hdr {
	u8 count_hi, count_lo;                  /* buf[0:2] — number of bytes to transfer */
	u8 start_hi, start_lo;                  /* buf[2:4] — first index */
};
static_assert(sizeof(struct sfp_i2c_block_hdr) == 4, "block header must be 4 bytes");

#define SFP_I2C_BE16(hi, lo)    ((u16)(((u16)(hi) << 8) | (u16)(lo)))

#define SFP_I2C_F_HAS_IN        0x80000000u     /* bit31 ⇒ size_in must be nonzero */
#define SFP_I2C_F_HAS_OUT       0x40000000u     /* bit30 ⇒ size_out must be nonzero */

struct sfp_i2c_instance;

struct sfp_i2c_ioctl_ctrl {
	u32 rc;
	u32 len;        /* +0x4 IN/OUT, UNSIGNED — in: userland's payload length, which CAPS the
	                 *   copy-in when it is (unsigned) less than size_in.
	                 *   out: size_out, or 0 when the verb has no out payload. */
	u32 pdata;
};

struct sfp_i2c_entry {
	u32 flags_id;                           /* SFP_I2C_F_* | id, and id == this row's index */
	u32 size_in;
	u32 size_out;
	int (*handler)(struct sfp_i2c_instance *inst, u8 *in, u8 *out);
};

#define SFP_I2C_TABLE_ENTRIES   14

#endif /* _DRV_SFP_I2C_H */
