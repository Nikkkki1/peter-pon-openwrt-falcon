// SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause

#include <linux/module.h>
#include "pp_driver_rev.h"	/* PP_DRIVER_REV: the driver build tag (package Makefile) */
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/poll.h>
#include <linux/string.h>
#include <linux/uaccess.h>
#include <linux/firmware.h>
#include <linux/gpio.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/io.h>
#include <linux/interrupt.h>	/* the SMP handshake's handler (SECTION 5c) */
#include <linux/mutex.h>
#include <linux/cpumask.h>
#include <asm/cacheflush.h>     /* flush_icache_range: the engine runs from the KSEG0 copy */
#include <asm/time.h>          /* mips_hpt_frequency, printed by the stats view */
#include <asm/vpe.h>
#include <asm/mach-lantiq/falcon/lantiq_soc.h>
/* The MT-ASE CP0 accessors SECTION 5c's TC start/stop uses (settc, mftc0/mttc0, dmt/dvpe, MVPControl). ⚠ the VPEOpt ones
 * (read_c0_vpeopt, write_vpe_c0_vpeopt …) exist only because target/linux/lantiq/patches-6.18/152-lantiq-VPE.patch (upstream
 * OpenWrt's) adds them to mipsmtregs.h; the rest are upstream Linux. */
#include <asm/mipsmtregs.h>
#include <gpon_island.h>
#include <falcon_gpio.h>

#include "drv_sfp_i2c.h"
#include "sfp_i2c_tc.h"
#include <linux/mm.h>
#include <linux/ioport.h>	/* IORESOURCE_SYSTEM_RAM, IORES_DESC_NONE */
#include "sfp_tc_window.h"
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/mtd/mtd.h>
#include <linux/crc32.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/math64.h>
#include "sfp_chip_target.h"

#define SFP_I2C_NAME    "sfp_i2c"

static volatile struct sfp_i2c_region *i2c_slave_dev;

/* SECTION 5c (the TC engine), used by the stats view in 5b and by init/exit */
static void sfp_tc_stats_show(struct seq_file *m);
/* SECTION 5e (the early answer), used by the ioctl path (SECTION 4) and the stats view (5d) */
static bool sfpe_ioctl_seen;
static void sfp_early_end(void);
static void sfp_early_stats_show(struct seq_file *m);

/* The single global staging buffer. Its size is load-bearing: the dispatcher's size check is
 * literally "does the claimed payload fit in here", comparing against 672. */
static u8 io_buf[SFP_I2C_IO_BUF_SIZE];

static DEFINE_MUTEX(io_buf_lock);

static unsigned char sfp_i2c_debug = 4;
module_param_named(debug, sfp_i2c_debug, byte, 0);

static dev_t i2c_devt;
static struct cdev i2c_cdev;
static struct class *sfp_i2c_class;
static struct device *sfp_i2c_dev[SFP_I2C_INSTANCES];

/* ================================================================================================
 * SECTION 1 — the 14 ioctl handlers, in table (nr) order.
 *
 * Every handler returns a PAYLOAD status, never an errno: the dispatcher stores the value into the
 * caller's control block and ioctl() itself returns 0. SFP_I2C_ERR_RANGE (-3) is this module's own
 * range literal at 8 independent sites — it is NOT mod_onu's -5, and translating it is an ABI break.
 * ============================================================================================== */

static u8 sfp_bank_loaded[SFP_I2C_INSTANCES];

/* nr 0 — write a run of bytes into the emulated EEPROM.  size_in 644 = 4-byte header + 640 data. */
static int i2c_eeprom_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	(void)out;

	/* The bound is on the SUM and is evaluated in `int`. Two separate checks
	 * (`offs < 640 && len <= 640`) would admit inputs stock rejects. It is INCLUSIVE of 0x280:
	 * the highest index written is offs+len-1 <= 0x27F, the last byte of data[640]. Exact. */
	if ((int)offs + (int)len >= 0x281)
		return SFP_I2C_ERR_RANGE;

	/* len == 0 is legal and is a no-op, including when offs == 0x280. */
	for (i = 0; i < len; i++)
		inst->data[offs + i] = in[sizeof(*h) + i];
	if (!offs && len >= 256)
		sfp_bank_loaded[inst == &i2c_slave_dev->inst[1]] = 1;

	/* ⚠ NO write-protect consultation, NO dirty flag, NO cursor touch — mechanically verified as
	 * the complete access set of this function. That asymmetry with the byte-level write path is
	 * deliberate: inventing a wr_flags update here would fabricate host-write events that poll()
	 * reports to userland. */
	return 0;
}

/* nr 1 — read a run of bytes back.  ⚠ in == out (the dispatcher passes io_buf twice), so the reply's
 * 4-byte header is the request's header, echoed by aliasing. Do not memset `out` first. */
static int i2c_eeprom_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	if ((int)offs + (int)len >= 0x281)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < len; i++)
		out[sizeof(*h) + i] = inst->data[offs + i];

	return 0;
}

static int drv_sfp_i2c_addr_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)out;
	inst->i2c_addr = in[0];
	return 0;
}

/* nr 3 — read it back. size_in 0 / size_out 1. */
static int drv_sfp_i2c_addr_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)out;
	in[0] = inst->i2c_addr;
	return 0;
}

static int sfp_i2c_wp_range_fill(struct sfp_i2c_instance *inst, const u8 *in, u8 fill)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 num   = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 start = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	if ((int)start + (int)num > (int)SFP_I2C_WP_SIZE)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < num; i++)
		inst->wp[start + i] = fill;

	return 0;
}

static int i2c_eeprom_wp_range_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)out;
	return sfp_i2c_wp_range_fill(inst, in, 0xFF);
}

static int i2c_eeprom_wp_range_clear(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)out;
	return sfp_i2c_wp_range_fill(inst, in, 0x00);
}

static int sfp_i2c_flags_drain(struct sfp_i2c_instance *inst, const u8 *in, u8 *out, u8 *bitmap)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 num  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	u16 i;

	if ((int)offs + (int)num > (int)SFP_I2C_FLAG_BITS)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < num; i++) {
		unsigned int idx = (unsigned int)offs + i;

		out[sizeof(*h) + i] = (u8)((bitmap[idx >> 3] >> (idx & 7)) & 1);
		bitmap[idx >> 3] &= (u8)~(1u << (idx & 7));      /* clear-on-read */
	}

	return 0;
}

static int i2c_eeprom_wr_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	int ret = sfp_i2c_flags_drain(inst, in, out, (u8 *)inst->wr_flags);

	/* ⚠ ASYMMETRY WITH rd_get, AND IT IS REAL: only wr_get clears the host-write-pending latch, and
	 * only on the success path. sfp_i2c_poll() gates on that latch, so dropping this clear would
	 * leave poll() permanently reporting a pending write. */
	if (ret == 0)
		inst->write_pending = 0;

	return ret;
}

static int i2c_eeprom_rd_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	return sfp_i2c_flags_drain(inst, in, out, (u8 *)inst->rd_flags);
}

static int i2c_eeprom_current_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)inst; (void)in; (void)out;
	return 0;
}

/* nr 9 / nr 10 — bulk read/write of the write-protect array. These ARE i2c_eeprom_set/get with the
 * array displacement changed; the bound is ours (the vendor's checks the 640-byte data array's bound against this 256-byte array). */
static int i2c_eeprom_wp_mask_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	(void)out;

	if ((int)offs + (int)len > (int)SFP_I2C_WP_SIZE)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < len; i++)
		inst->wp[offs + i] = in[sizeof(*h) + i];

	return 0;
}

static int i2c_eeprom_wp_mask_get(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	const struct sfp_i2c_block_hdr *h = (const struct sfp_i2c_block_hdr *)in;
	u16 len  = SFP_I2C_BE16(h->count_hi, h->count_lo);
	u16 offs = SFP_I2C_BE16(h->start_hi, h->start_lo);
	int i;

	if ((int)offs + (int)len > (int)SFP_I2C_WP_SIZE)
		return SFP_I2C_ERR_RANGE;

	for (i = 0; i < len; i++)
		out[sizeof(*h) + i] = inst->wp[offs + i];

	return 0;
}

/*
 * nr 11 — merge one byte under a mask.
 *
 * ⚠⚠ THE MASK POLARITY HERE IS THE INVERSE OF i2c_eeprom_write_byte's. Here a SET mask bit means
 *    WRITE the new bit; in write_byte a set wp[] bit means KEEP the old bit. Two masked-byte-merge
 *    functions in one module with opposite conventions — sharing a helper between them compiles
 *    cleanly and writes the complement.
 * The bound is a single-address check (`addr < 0x280`), correct for data[640]; no deviation needed.
 */
static int i2c_eeprom_masked_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	u16 addr = SFP_I2C_BE16(in[0], in[1]);
	u8  val  = in[2];
	u8  mask = in[3];
	u8  old;

	(void)out;

	if (addr >= SFP_I2C_DATA_SIZE)
		return SFP_I2C_ERR_RANGE;

	old = inst->data[addr];
	inst->data[addr] = (u8)((old & (u8)~mask) | (val & mask));
	return 0;
}

static void sfp_i2c_processing_enable(u8 enable)
{
	i2c_slave_dev->processing_enable = (u32)(enable & 0xFFu);
}

/* nr 12 — booleanise the payload byte and ring the doorbell. */
static int i2c_processing_enable(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)inst; (void)out;
	sfp_i2c_processing_enable(in[0] ? 1 : 0);
	return 0;
}

static int drv_sfp_i2c_a0_eeprom_wp_set(struct sfp_i2c_instance *inst, u8 *in, u8 *out)
{
	(void)inst; (void)out;

	if (in[0] == 0x70 || in[0] == 0x80)
		return 0;

	return SFP_I2C_ERR_BADVALUE;
}

/* ================================================================================================
 * SECTION 2 — the dispatch table. NR ORDER IS THE ABI: the id in each row must equal its index, and
 * the dispatcher re-checks that per call as defence in depth.
 * ============================================================================================== */

static const struct sfp_i2c_entry sfp_i2c_eeprom_function_table[SFP_I2C_TABLE_ENTRIES] = {
	{ 0x82845300u, 644,   0, i2c_eeprom_set              },  /* _IOW ('S', 0, 644) */
	{ 0xc2845301u,   4, 644, i2c_eeprom_get              },  /* _IOWR('S', 1, 644) */
	{ 0x80015302u,   1,   0, drv_sfp_i2c_addr_set        },  /* _IOW ('S', 2,   1) */
	{ 0x40015303u,   0,   1, drv_sfp_i2c_addr_get        },  /* _IOR ('S', 3,   1) */
	{ 0x80045304u,   4,   0, i2c_eeprom_wp_range_set     },  /* _IOW ('S', 4,   4) */
	{ 0x80045305u,   4,   0, i2c_eeprom_wp_range_clear   },  /* _IOW ('S', 5,   4) */
	{ 0xc2845306u,   4, 644, i2c_eeprom_wr_get           },  /* _IOWR('S', 6, 644) */
	{ 0xc2845307u,   4, 644, i2c_eeprom_rd_get           },  /* _IOWR('S', 7, 644) */
	{ 0x20005308u,   0,   0, i2c_eeprom_current_set      },  /* _IO  ('S', 8)      */
	{ 0x82845309u, 644,   0, i2c_eeprom_wp_mask_set      },  /* _IOW ('S', 9, 644) */
	{ 0xc284530au,   4, 644, i2c_eeprom_wp_mask_get      },  /* _IOWR('S',10, 644) */
	{ 0x8004530bu,   4,   0, i2c_eeprom_masked_set       },  /* _IOW ('S',11,   4) */
	{ 0x8001530cu,   1,   0, i2c_processing_enable       },  /* _IOW ('S',12,   1) */
	{ 0x8001530du,   1,   0, drv_sfp_i2c_a0_eeprom_wp_set},  /* _IOW ('S',13,   1) */
};


static int sfp_i2c_ioctl_table_check(const struct sfp_i2c_entry *table, u32 count)
{
	u32 i;
	int ret = 0;

	for (i = 0; i < count; i++) {
		const struct sfp_i2c_entry *e = &table[i];
		u32 id = e->flags_id & 0xFFu;

		if (id != i) {
			pr_err("[%s] nr mismatch: expected %u, is %u\n", SFP_I2C_NAME, i, id);
			ret = -1;
		} else if ((e->flags_id & SFP_I2C_F_HAS_IN) && e->size_in == 0) {
			pr_err("[%s] dir mismatch: write with size_in 0\n", SFP_I2C_NAME);
			ret = -1;
		} else if ((e->flags_id & SFP_I2C_F_HAS_OUT) && e->size_out == 0) {
			pr_err("[%s] dir mismatch: read with size_out 0\n", SFP_I2C_NAME);
			ret = -1;
		}
	}
	return ret;
}


static long sfp_i2c_eeprom_ioctl(struct sfp_i2c_instance *inst, unsigned int cmd,
				 unsigned long arg, u8 *buf)
{
	struct sfp_i2c_ioctl_ctrl ctrl = { 0, 0, 0 };
	const struct sfp_i2c_entry *e;
	u32 nr, len;
	int rc;

	if (SFP_I2C_IOC_SIZE(cmd) >= SFP_I2C_IO_BUF_SIZE) {
		pr_err("[%s] buffer size", SFP_I2C_NAME);
		return SFP_I2C_ERR_BUFSIZE;
	}

	if (SFP_I2C_IOC_TYPE(cmd) != SFP_I2C_IOC_MAGIC)
		return SFP_I2C_ERR_DISPATCH;

	nr = cmd & 0xffu;
	if (nr >= SFP_I2C_TABLE_ENTRIES)
		return SFP_I2C_ERR_DISPATCH;

	e = &sfp_i2c_eeprom_function_table[nr];
	if ((e->flags_id & 0xffu) != nr)
		return SFP_I2C_ERR_DISPATCH;

	/* The block is read whole. Its rc field is pre-zeroed and never loaded, so whatever
	 * userland put there is irrelevant; the zeroing only matters on a path that copies the block
	 * back without having reached a handler. A failed copy leaves the zeros in place. */
	if (copy_from_user(&ctrl, (void __user *)arg, sizeof(ctrl))) {
		/* residual deliberately discarded */
	}
	ctrl.rc = 0;

	if (e->size_in) {
		/* UNSIGNED compare, and userland's length CAPS ours rather than overriding it. */
		len = (ctrl.len < e->size_in) ? ctrl.len : e->size_in;
		if (copy_from_user(buf, (void __user *)(uintptr_t)ctrl.pdata, len)) {
			/* residual deliberately discarded */
		}
		if (len < e->size_in)
			memset(buf + len, 0, e->size_in - len);
	}

	rc = e->handler(inst, buf, buf);

	ctrl.rc = (u32)rc;

	if (e->size_out) {
		if (copy_to_user((void __user *)(uintptr_t)ctrl.pdata, buf, e->size_out)) {
			/* residual deliberately discarded */
		}
	}

	ctrl.len = e->size_out;

	if (copy_to_user((void __user *)arg, &ctrl, sizeof(ctrl))) {
	}

	return 0;
}

/* ================================================================================================
 * SECTION 4 — the file operations.
 * ============================================================================================== */

static __attribute__((__noipa__)) int sfp_i2c_open(struct inode *inode, struct file *filp)
{
	unsigned int minor = iminor(inode);

	if (minor >= SFP_I2C_INSTANCES)
		return SFP_I2C_ERR_NODEV;
	if (!i2c_slave_dev)
		return SFP_I2C_ERR_NODEV;

	filp->private_data = (void *)&i2c_slave_dev->inst[minor];
	return 0;
}

static __attribute__((__noipa__)) long sfp_i2c_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
{
	struct sfp_i2c_instance *inst = filp->private_data;
	long ret;

	mutex_lock(&io_buf_lock);
	if (unlikely(!sfpe_ioctl_seen))
		sfp_early_end();
	ret = sfp_i2c_eeprom_ioctl(inst, cmd, arg, io_buf);
	mutex_unlock(&io_buf_lock);
	return ret;
}

static __attribute__((__noipa__)) __poll_t sfp_i2c_poll(struct file *filp, struct poll_table_struct *wait)
{
	struct sfp_i2c_instance *inst = filp->private_data;
	unsigned int i;

	(void)wait;

	for (i = 0; i < SFP_I2C_FLAG_BYTES; i++) {
		if (inst->wr_flags[i] && inst->write_pending)
			return 1;
	}

	return 0;
}

static __attribute__((__noipa__)) ssize_t sfp_i2c_read(struct file *filp, char __user *ubuf, size_t len, loff_t *ppos)
{
	struct sfp_i2c_instance *inst = filp->private_data;

	/* `inst->data` is deliberately `inst + 1`: data[] starts at instance +0x001 because +0x000 is
	 * the cursor. This is the call that proves it. */
	return simple_read_from_buffer(ubuf, len, ppos, (void *)inst->data, SFP_I2C_DATA_SIZE);
}

static __attribute__((__noipa__)) ssize_t sfp_i2c_write(struct file *filp, const char __user *ubuf, size_t len, loff_t *ppos)
{
	struct sfp_i2c_instance *inst = filp->private_data;

	return simple_write_to_buffer((void *)inst->data, SFP_I2C_DATA_SIZE, ppos, ubuf, len);
}

static int sfp_i2c_open_island(struct inode *inode, struct file *filp)
{
	int r = gpon_island_enter("sfp_i2c open");

	return r ? r : sfp_i2c_open(inode, filp);
}

static long sfp_i2c_ioctl_island(struct file *filp, unsigned int cmd, unsigned long arg)
{
	int r = gpon_island_enter("sfp_i2c ioctl");

	return r ? r : sfp_i2c_ioctl(filp, cmd, arg);
}

static __poll_t sfp_i2c_poll_island(struct file *filp, struct poll_table_struct *wait)
{
	return gpon_island_enter("sfp_i2c poll") ? EPOLLERR : sfp_i2c_poll(filp, wait);
}

static ssize_t sfp_i2c_read_island(struct file *filp, char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c read");

	return r ? r : sfp_i2c_read(filp, ubuf, len, ppos);
}

static ssize_t sfp_i2c_write_island(struct file *filp, const char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c write");

	return r ? r : sfp_i2c_write(filp, ubuf, len, ppos);
}

static const struct file_operations i2c_fops = {
	.owner		= THIS_MODULE,
	.read		= sfp_i2c_read_island,
	.write		= sfp_i2c_write_island,
	.poll		= sfp_i2c_poll_island,
	.unlocked_ioctl	= sfp_i2c_ioctl_island,
	.open		= sfp_i2c_open_island,
};


/* ⚠ MASK POLARITY IS THE OPPOSITE OF i2c_eeprom_masked_set's: a SET wp[] bit KEEPS the old bit. */
static void __maybe_unused i2c_eeprom_write_byte(struct sfp_i2c_instance *inst, u8 addr, u8 value)
{
	u8 keep = inst->wp[addr];

	inst->data[addr] = (u8)((inst->data[addr] & keep) | (value & (u8)~keep));
}

static void __maybe_unused i2c_eeprom_set_offs(struct sfp_i2c_instance *inst, u8 offs)
{
	inst->cursor = offs;
}

/* 8-bit WRAPPING read-modify-write of the cursor — the wrap is the semantic, not an accident. */
static void __maybe_unused i2c_eeprom_adjust_offs(struct sfp_i2c_instance *inst, u8 delta)
{
	inst->cursor = (u8)(inst->cursor + delta);
}

static u8 __maybe_unused i2c_eeprom_read_next_byte(struct sfp_i2c_instance *inst)
{
	u8 v = inst->data[inst->cursor];

	inst->cursor = (u8)(inst->cursor + 1);          /* wraps at 256 */
	return v;
}



#define GPIO1_PHYS		0x1E800100u	/* GPIO1 (pins 32-63): the census reads its pads, SECTION 5c its interrupt registers */
#define GPIO1_IN		0x04
#define HP_SDA(c, rel)	((void)(c), sfp_hp_line(i2c_slave_dev->gpio_sda, (rel)))
#define HP_SCL(c, rel)	((void)(c), sfp_hp_line(i2c_slave_dev->gpio_scl, (rel)))
#define HP_GET_SDA(c)	((void)(c), sfp_hp_pad(i2c_slave_dev->gpio_sda))
#define HP_GET_SCL(c)	((void)(c), sfp_hp_pad(i2c_slave_dev->gpio_scl))
#define HP_DELAY(c, us)	((void)(c), sfp_hp_delay(us))
#define HP_NOW(c)	((void)(c), (unsigned long)ktime_to_us(ktime_get()))
static unsigned long sfp_hp_flags;
#define HP_IRQ_OFF(c)	local_irq_save(sfp_hp_flags)
#define HP_IRQ_ON(c)	local_irq_restore(sfp_hp_flags)
/* the write half of sfp_host_probe.h (the chip write, SECTION 5f): the chip's write-protect pin, GPIO 34 */
static int sfp_cw_wp(int protect);
#define HP_WP(c, protect)	sfp_cw_wp(protect)

/* lines driven low since the counter was cleared: the chip write tells "nothing was put on the bus" from "something was" */
static unsigned int sfp_hp_drives;

static void sfp_hp_line(unsigned int gpio, int rel)
{
	int r = rel ? gpio_direction_input(gpio) : gpio_direction_output(gpio, 0);

	if (!rel)
		sfp_hp_drives++;
	if (r)
		pr_warn_once("[%s] the census could not set GPIO %u (%d)\n", SFP_I2C_NAME, gpio, r);
}

static void __iomem *sfp_hp_gpio1;

static __attribute__((__noinline__)) int sfp_hp_pad(unsigned int gpio)
{
	if (!sfp_hp_gpio1 || gpio / 32 != 1)
		return 1;
	return !!(__raw_readl(sfp_hp_gpio1 + GPIO1_IN) & BIT(gpio & 31));
}

static void sfp_hp_delay(unsigned long us)
{
	if (us >= 1000)
		usleep_range(us, us + 100);	/* the gaps between tries: no reason to spin */
	else
		udelay(us);
}

#include "sfp_host_probe.h"

static struct hp_result sfp_hp_res;

static void __init sfp_hp_run(void)
{
	struct hp_result *r = &sfp_hp_res;

	sfp_hp_gpio1 = ioremap(GPIO1_PHYS, 0x80);	/* kept: the chip write and chip_wp read pads through it (exit unmaps) */
	hp_probe(NULL, r);
	hp_release(NULL);	/* both pins inputs again: the engine sets them up itself */
	r->ran = 1;
	if (r->nodrive)
		pr_warn("[%s] the router's I2C bus before the emulation: not measured — the census's own START did not reach "
			"the pins\n", SFP_I2C_NAME);
	else
		pr_info("[%s] the router's I2C bus before the emulation: 0x50 %s, 0x51 %s (%u tr%s%s)\n", SFP_I2C_NAME,
			hp_verdict_name(r->verdict[0]), hp_verdict_name(r->verdict[1]), r->tries, r->tries == 1 ? "y" : "ies",
			r->stuck ? ", a device holds the clock" : r->busy == r->tries ? ", the bus never idle" : "");
	if (r->holds)
		pr_info("[%s] a device held the router's I2C clock low %u time(s) during that check, the longest %s%lu us%s\n",
			SFP_I2C_NAME, r->holds, r->hold_open ? "over " : "", r->hold_us,
			r->hold_sda_low ? " (the data line low as well)" : "");
}

static DEFINE_MUTEX(sfp_cw_lock);
static DEFINE_MUTEX(sfp_cw_data);
static void sfp_cw_stats_show(struct seq_file *m);
static ssize_t sfp_chip_a0_write_island(struct file *file, const char __user *ubuf, size_t len, loff_t *ppos);

static int sfp_i2c_stats_show(struct seq_file *m, void *v)
{
	const struct hp_result *r = &sfp_hp_res;
	unsigned char a0_read;

	(void)v;
	mutex_lock(&sfp_cw_data);	/* a chip write may drop the copy (SECTION 5f) */
	a0_read = r->a0_read;
	mutex_unlock(&sfp_cw_data);
	sfp_tc_stats_show(m);
	seq_printf(m, "host_census: %s\nhost_a0: %s acks %u naks %u\nhost_a2: %s acks %u naks %u\n"
		   "host_tries: %u lost %u busy %u stuck %u\nhost_hold: %u longest_us %lu%s sda_low %u\n"
		   "host_a0_read: %s\nloaded: %u %u\n",
		   !r->ran ? "not run" : r->nodrive ? "not measured" : "ran",
		   hp_verdict_name(r->verdict[0]), r->acks[0], r->naks[0], hp_verdict_name(r->verdict[1]), r->acks[1], r->naks[1],
		   r->tries, r->lost, r->busy, r->stuck, r->holds, r->hold_us, r->hold_open ? "+" : "", r->hold_sda_low,
		   a0_read ? "yes" : "no", sfp_bank_loaded[0], sfp_bank_loaded[1]);
	sfp_cw_stats_show(m);
	sfp_early_stats_show(m);
	return 0;
}

/* the chip's A0h: as the census read it, or as the last chip write read it back (root only: it carries the chip's vendor
 * serial) */
static int sfp_i2c_chip_a0_show(struct seq_file *m, void *v)
{
	(void)v;
	mutex_lock(&sfp_cw_data);
	if (sfp_hp_res.a0_read)
		seq_write(m, sfp_hp_res.a0, sizeof(sfp_hp_res.a0));
	mutex_unlock(&sfp_cw_data);
	return 0;
}

static int sfp_i2c_chip_a0_open_island(struct inode *inode, struct file *file)
{
	int r = gpon_island_enter("sfp_i2c chip_a0");

	(void)inode;
	return r ? r : single_open(file, sfp_i2c_chip_a0_show, NULL);
}

static ssize_t sfp_i2c_chip_a0_read_island(struct file *file, char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c chip_a0");

	return r ? r : seq_read(file, ubuf, len, ppos);
}

static loff_t sfp_i2c_chip_a0_lseek_island(struct file *file, loff_t off, int whence)
{
	int r = gpon_island_enter("sfp_i2c chip_a0");

	return r ? r : seq_lseek(file, off, whence);
}

/* read: the chip's 256 bytes; write: exactly 256 bytes at offset 0, the image the chip is to hold (SECTION 5f) */
static const struct proc_ops sfp_i2c_chip_a0_ops = {
	.proc_open	= sfp_i2c_chip_a0_open_island,
	.proc_read	= sfp_i2c_chip_a0_read_island,
	.proc_lseek	= sfp_i2c_chip_a0_lseek_island,
	.proc_release	= single_release,
	.proc_write	= sfp_chip_a0_write_island,
};

/* created LAST in init (after the engine start, or its failure), removed FIRST in exit; a failure only loses the view */
static void sfp_i2c_stats_create(void)
{
	struct proc_dir_entry *d = proc_mkdir("driver/sfp_i2c", NULL);

	if (!d || !proc_create_single("stats", 0444, d, sfp_i2c_stats_show))
		pr_err("[%s] no /proc/driver/sfp_i2c/stats\n", SFP_I2C_NAME);
	if (d && !proc_create_data("chip_a0", 0600, d, &sfp_i2c_chip_a0_ops, NULL))
		pr_err("[%s] no /proc/driver/sfp_i2c/chip_a0\n", SFP_I2C_NAME);
}



static int engine_cpu = -1;
module_param(engine_cpu, int, 0444);
MODULE_PARM_DESC(engine_cpu, "SMP: the CPU whose VPE the engine shares (-1 = the last online CPU, default)");

static bool tc_running;
static u32 tc_load;
static bool tc_smp;			/* VPE1 is a Linux CPU: the engine shares a VPE with Linux (SMP) */
static unsigned int tc_vpe;		/* the VPE TC2 is bound to */
static int tc_sda_irq = -1;		/* SMP: the pin's Linux IRQ */
static void __iomem *tc_gpio1;		/* SMP: GPIO1, for the handler's IRNENCLR / IRNENSET */
static unsigned long tc_sda_irqs, tc_sda_rearms;	/* SMP: handler entries; of those, re-arms (the engine read IDLE) */


#define GPIO1_EXINTCR0		0x18
#define GPIO1_IRNCR		0x20
#define GPIO1_IRNCFG		0x2C
#define GPIO1_IRNENSET		0x30
#define GPIO1_IRNENCLR		0x34
#define ICU0_IM1_IER_PHYS	0x1F880230u	/* VPE0's ICU, IM1 enable */
#define ICU1_IM1_IER_PHYS	0x1F880330u	/* VPE1's ICU, IM1 enable; IM1 drives IP3 */
#define ICU_GPIO1_BIT		BIT(5)		/* hwirq 45 = cascade 8 + IM1*32 + 5 */

/* SMP: Linux's half of the handshake — mask, sync, unmask while the engine reads IDLE. The edge capture is the
 * engine's to ack (owner ack), so a masked pin keeps its capture and the engine sees it at its next re-arm. */
static irqreturn_t sfp_tc_sda_isr(int irq, void *dev)
{
	const volatile struct sfp_tc_hdr *h = (const volatile struct sfp_tc_hdr *)(uintptr_t)(tc_load + SFP_TC_HDR_OFF);
	u32 sda = BIT(SFP_I2C_GPIO_SDA & 31);

	__raw_writel(sda, tc_gpio1 + GPIO1_IRNENCLR);
	mb();		/* the mask is out before the state is read: Dekker order with the engine's IDLE, sync, IRNENSET */
	tc_sda_irqs++;
	if (h->state == SFP_TC_ST_IDLE) {
		__raw_writel(sda, tc_gpio1 + GPIO1_IRNENSET);
		tc_sda_rearms++;
	}
	return IRQ_HANDLED;
}

/* SMP: the pin as a Linux IRQ, and the VPE whose ICU now carries GPIO1 — the one TC2 must share */
static int sfp_tc_hw_smp(bool on)
{
	void __iomem *icu0, *icu1;
	unsigned int cpu;
	u32 ier0, ier1;
	int irq, ret;

	if (!on) {
		if (tc_sda_irq >= 0)
			free_irq(tc_sda_irq, &tc_sda_irq);	/* gpio-falcon drops the owner ack and the capture */
		tc_sda_irq = -1;
		if (tc_gpio1)
			iounmap(tc_gpio1);
		tc_gpio1 = NULL;
		return 0;
	}
	tc_gpio1 = ioremap(GPIO1_PHYS, 0x80);
	icu0 = ioremap(ICU0_IM1_IER_PHYS, 4);
	icu1 = ioremap(ICU1_IM1_IER_PHYS, 4);
	ret = -ENOMEM;
	if (!tc_gpio1 || !icu0 || !icu1)
		goto out;
	irq = gpio_to_irq(SFP_I2C_GPIO_SDA);
	if (irq < 0) {
		pr_err("[%s] GPIO%d has no IRQ (%d)\n", SFP_I2C_NAME, SFP_I2C_GPIO_SDA, irq);
		ret = irq;
		goto out;
	}
	/* the engine's neighbour: the last online CPU (CPU1 on the SMP image), unless overridden — see SECTION 5c */
	cpu = engine_cpu >= 0 ? (unsigned int)engine_cpu : cpumask_last(cpu_online_mask);
	if (cpu) {
		ret = falcon_gpio_irq_route_cascade(irq, cpu);
		if (ret) {
			pr_warn("[%s] GPIO1 cannot be routed to CPU%u (%d): the engine shares CPU0's VPE\n", SFP_I2C_NAME, cpu, ret);
			cpu = 0;
		}
	}
	ret = request_irq(irq, sfp_tc_sda_isr, IRQF_TRIGGER_FALLING, "sfp_i2c_sda", &tc_sda_irq);
	if (ret) {
		pr_err("[%s] GPIO%d IRQ %d: request failed (%d)\n", SFP_I2C_NAME, SFP_I2C_GPIO_SDA, irq, ret);
		if (cpu)
			(void)falcon_gpio_irq_route_cascade(irq, 0);
		goto out;
	}
	tc_sda_irq = irq;
	ret = falcon_gpio_irq_set_owner_ack(irq, true);
	if (ret) {
		pr_err("[%s] GPIO%d IRQ %d: owner ack refused (%d)\n", SFP_I2C_NAME, SFP_I2C_GPIO_SDA, irq, ret);
		goto out;
	}
	/* the cascade is enabled now (the first child IRQ of the bank): exactly one ICU must carry it */
	ier0 = __raw_readl(icu0) & ICU_GPIO1_BIT;
	ier1 = __raw_readl(icu1) & ICU_GPIO1_BIT;
	if (!!ier0 == !!ier1) {
		pr_err("[%s] GPIO1's interrupt is enabled on %s ICU: no VPE to bind the engine to\n", SFP_I2C_NAME,
		       ier0 ? "both" : "neither");
		ret = -EIO;
		goto out;
	}
	tc_vpe = ier0 ? 0 : 1;
	if (tc_vpe != cpu)
		pr_warn("[%s] GPIO1 was routed to CPU%u but ICU%u delivers it: the engine follows the ICU (VPE%u)\n",
			SFP_I2C_NAME, cpu, tc_vpe, tc_vpe);
	ret = 0;
out:
	if (icu0)
		iounmap(icu0);
	if (icu1)
		iounmap(icu1);
	if (ret)
		sfp_tc_hw_smp(false);
	return ret;
}

/* the pins and the interrupt path, before the engine runs (it only writes the atomic GPIO1 registers) */
static int sfp_tc_hw(bool on)
{
	void __iomem *g, *icu;
	u32 sda = BIT(SFP_I2C_GPIO_SDA & 31);
	unsigned long flags;

	if (tc_smp)
		return sfp_tc_hw_smp(on);		/* (it maps what it needs itself) */
	g = ioremap(GPIO1_PHYS, 0x80);
	icu = ioremap(ICU1_IM1_IER_PHYS, 4);
	if (!g || !icu) {
		if (g)
			iounmap(g);
		if (icu)
			iounmap(icu);
		return -ENOMEM;
	}
	local_irq_save(flags);
	if (on) {
		__raw_writel(__raw_readl(g + GPIO1_IRNCFG) & ~sda, g + GPIO1_IRNCFG);	/* edge */
		__raw_writel(__raw_readl(g + GPIO1_EXINTCR0) | sda, g + GPIO1_EXINTCR0);	/* falling */
		__raw_writel(sda, g + GPIO1_IRNCR);
		__raw_writel(__raw_readl(icu) | ICU_GPIO1_BIT, icu);
	} else {
		__raw_writel(sda, g + GPIO1_IRNENCLR);
		__raw_writel(sda, g + GPIO1_IRNCR);
		__raw_writel(__raw_readl(icu) & ~ICU_GPIO1_BIT, icu);
	}
	local_irq_restore(flags);
	iounmap(g);
	iounmap(icu);
	return 0;
}

static int sfp_tc_load(u32 load_addr)
{
	const struct firmware *fw;
	const struct sfp_tc_hdr *h;
	int ret = -EINVAL;

	if (!sfp_tc_window_free(CPHYSADDR(load_addr), SFP_TC_WINDOW)) {
		pr_err("[%s] engine not started: its memory at 0x%08lx is Linux's RAM (the boot command line's mem= covers it; the "
		       "stock line is mem=63M)\n", SFP_I2C_NAME, (unsigned long)CPHYSADDR(load_addr));
		return -EBUSY;
	}
	if (request_firmware(&fw, SFP_TC_FW_NAME, IS_ERR_OR_NULL(sfp_i2c_dev[0]) ? NULL : sfp_i2c_dev[0])) {
		pr_err("[%s] Error loading engine: %s!\n", SFP_I2C_NAME, SFP_TC_FW_NAME);
		return -ENOENT;
	}
	h = (const struct sfp_tc_hdr *)(fw->data + SFP_TC_HDR_OFF);
	if (fw->size < SFP_TC_HDR_OFF + sizeof(*h) || h->magic != SFP_TC_MAGIC || h->version != SFP_TC_VERSION ||
	    h->hdr_size != sizeof(*h)) {
		pr_err("[%s] %s: not an engine image (magic 0x%08x)\n", SFP_I2C_NAME, SFP_TC_FW_NAME,
		       fw->size >= SFP_TC_HDR_OFF + 4 ? h->magic : 0);
		goto out;
	}
	/* ⚠ the bound is the WINDOW still hidden from Linux (16 KiB, F-VPE1-RAM), not vpe1_mem (1 MiB): the kernel took the rest
	 * back, so a larger image would be copied over Linux's own RAM */
	if (h->link != load_addr || h->image_size != fw->size || h->mem_size < h->image_size ||
	    h->mem_size > min_t(u32, vpe1_get_max_mem(0), SFP_TC_WINDOW)) {
		pr_err("[%s] %s: linked at 0x%08x for %u/%u B, VPE memory at 0x%08x (%u B)\n", SFP_I2C_NAME, SFP_TC_FW_NAME,
		       h->link, h->image_size, h->mem_size, load_addr, vpe1_get_max_mem(0));
		goto out;
	}
	memcpy((void *)load_addr, fw->data, fw->size);
	memset((void *)(load_addr + fw->size), 0, h->mem_size - fw->size);
	flush_icache_range(load_addr, load_addr + h->mem_size);
	tc_load = load_addr;		/* before the SMP handler can run: it reads the header there */
	pr_info("[%s] engine <%s> with size <%d bytes> loaded\n", SFP_I2C_NAME, SFP_TC_FW_NAME, (int)fw->size);
	ret = 0;
out:
	release_firmware(fw);
	return ret;
}

/* TC2: the vpe_run() sequence (arch/mips/kernel/vpe-mt.c) for a TC that is not its VPE's own. UP: bound to VPE1, which it
 * then has to itself. SMP: bound to tc_vpe (a Linux CPU's) — only the TC's own registers and VPEControl.TE are written */
static __attribute__((__noipa__)) void sfp_tc_start(u32 load_addr)
{
	unsigned long flags, mtflags, vpflags, val;

	local_irq_save(flags);
	mtflags = dmt();
	vpflags = dvpe();
	set_c0_mvpcontrol(MVPCONTROL_VPC);
	if (!tc_smp)
		write_c0_mvpcontrol(read_c0_mvpcontrol() | (1u << 3));
	settc(SFP_TC_TC);
	if ((read_tc_c0_tcstatus() & TCSTATUS_A) || !(read_tc_c0_tchalt() & TCHALT_H)) {
		pr_err("[%s] TC%d is active already\n", SFP_I2C_NAME, SFP_TC_TC);
		goto out;
	}
	write_tc_c0_tcrestart((unsigned long)load_addr);
	write_tc_c0_tccontext(0);
	val = read_tc_c0_tcstatus();
	val = (val & ~(TCSTATUS_DA | TCSTATUS_TKSU)) | TCSTATUS_A | TCSTATUS_IXMT;
	write_tc_c0_tcstatus(val);
	write_tc_c0_tcbind((read_tc_c0_tcbind() & ~TCBIND_CURVPE) | tc_vpe);
	back_to_back_c0_hazard();
	if (tc_smp) {
		/* the VPE is a Linux CPU's: its Status (IM3 set by Linux), Cause, VPEConf0 and VPEOpt stay Linux's; TE lets
		 * TC2 issue beside that CPU's TC (smp-mt's setup cleared it on every VPE) */
		write_vpe_c0_vpecontrol(read_vpe_c0_vpecontrol() | VPECONTROL_TE);
		goto run;
	}
	write_vpe_c0_vpeconf0(read_vpe_c0_vpeconf0() & ~VPECONF0_VPA);
	back_to_back_c0_hazard();
	write_vpe_c0_vpeconf0((read_vpe_c0_vpeconf0() & ~VPECONF0_XTC) | (SFP_TC_TC << VPECONF0_XTC_SHIFT));
	back_to_back_c0_hazard();
	write_vpe_c0_vpeopt((read_vpe_c0_vpeopt() & ~0xf00) | 0x700);	/* the engine: I-cache way 3 only */
	write_c0_vpeopt(read_c0_vpeopt() & ~0xf00);
	write_vpe_c0_status(STATUSF_IP3);				/* IM3 only, IE 0: WAIT wakes, nothing is taken */
	write_vpe_c0_cause(0);
	write_vpe_c0_vpeconf0(read_vpe_c0_vpeconf0() | VPECONF0_VPA);
run:
	write_tc_c0_tchalt(0);
	tc_running = true;
	tc_load = load_addr;
out:
	clear_c0_mvpcontrol(MVPCONTROL_VPC);
	evpe(EVPE_ENABLE);
	emt(mtflags);
	local_irq_restore(flags);
	(void)vpflags;
}

static __attribute__((__noipa__)) void sfp_tc_stop(void)
{
	unsigned long flags, mtflags, vpflags;

	if (!tc_running)
		return;
	local_irq_save(flags);
	mtflags = dmt();
	vpflags = dvpe();
	set_c0_mvpcontrol(MVPCONTROL_VPC);
	settc(SFP_TC_TC);
	write_tc_c0_tchalt(TCHALT_H);
	back_to_back_c0_hazard();
	write_tc_c0_tcstatus(read_tc_c0_tcstatus() & ~TCSTATUS_A);
	if (!tc_smp)				/* SMP: the VPE is a Linux CPU's — it stays active */
		write_vpe_c0_vpeconf0(read_vpe_c0_vpeconf0() & ~VPECONF0_VPA);
	clear_c0_mvpcontrol(MVPCONTROL_VPC);
	evpe(vpflags);
	emt(mtflags);
	local_irq_restore(flags);
	tc_running = false;
	sfp_tc_hw(false);
}

/* the engine's counters, read until two reads agree (it bumps hdr.seq after every update) */
static void sfp_tc_stats_show(struct seq_file *m)
{
	const volatile struct sfp_tc_hdr *h = (const volatile struct sfp_tc_hdr *)(uintptr_t)(tc_load + SFP_TC_HDR_OFF);
	struct sfp_tc_hdr a, b;
	int i, ok = 0;

	seq_printf(m, "engine: tc (TC%d on VPE%u%s)\nload_addr: 0x%08x\n", SFP_TC_TC, tc_vpe,
		   tc_smp ? ", shared with Linux CPU" : "", tc_load);
	if (tc_smp)
		seq_printf(m, "sda_irq: %d\nsda_irqs: %lu\nsda_rearms: %lu\n", tc_sda_irq, tc_sda_irqs, tc_sda_rearms);
	if (!tc_running || h->magic != SFP_TC_MAGIC) {
		seq_puts(m, "state: not present\n");
		return;
	}
	for (i = 0; i < 8 && !ok; i++) {
		memcpy_fromio(&a, (const void __iomem *)h, sizeof(a));
		memcpy_fromio(&b, (const void __iomem *)h, sizeof(b));
		ok = !memcmp(&a, &b, sizeof(a));
	}
	seq_printf(m, "state: present\nengine_state: %s\nwakes: %u\nstarts: %u\ntxn: %u\nnomatch: %u\nrd_bytes: %u\nwr_bytes: %u\n"
		   "timeouts: %u\njoined_late: %u\nrefused: %u\nbusy_ticks: %u\nbusy_max_ticks: %u\nseq: %u\nconsistent: %s\n"
		   "count_hz: %u\nwp_refused: %u\nstrays: %u\nclock_only: %u\nbit7_joins: %u\n"
		   "foreign_ack: %u %u\nlisten_free: %u %u\nlisten_undecided: %u %u\ncontention: %u %u\nheld: %u\n"
		   "bank: %02x %02x\naways: %u\naway_peak: %u\nmargin_min: %d\nrd_cut: %u\n",
		   a.state == SFP_TC_ST_IDLE ? "idle" : a.state == SFP_TC_ST_BUSY ? "busy" : "boot", a.wakes, a.starts, a.txn,
		   a.nomatch, a.rd_bytes, a.wr_bytes, a.timeouts, a.joined_late, a.refused, a.busy_ticks, a.busy_max, a.seq,
		   ok ? "yes" : "no", mips_hpt_frequency, a.wp_refused,	/* host bytes wp[] refused */
		   a.strays, a.clock_only, a.bit7_joins,
		   a.foreign_ack[0], a.foreign_ack[1], a.listen_free[0], a.listen_free[1],
		   a.listen_undecided[0], a.listen_undecided[1], a.contention[0], a.contention[1],	/* per bank, A0h A2h */
		   a.held, a.bank[0] & 0xFF, a.bank[1] & 0xFF,
		   a.aways, a.away_peak, a.margin_min == 0xFFFFFFFFu ? -1 : (int)a.margin_min,	/* holds seen; what each bank answers now */
		   a.rd_cut);		/* read bytes cut after the address ACK: the router read 1s (SFP-EO's reason) */
}

#define SFPE_CRC32_LE(seed, p, n) crc32_le((seed), (p), (n))
#include "sfp_early.h"

enum { SFPE_ST_NONE, SFPE_ST_SERVING, SFPE_ST_ENDED };
static int sfpe_state;
static const char *sfpe_why = "not started";	/* SFPE_ST_NONE: why nothing is served */
static u8 sfpe_banks;				/* the banks served (SFPE_BANK_*) */
static u64 sfpe_from_us, sfpe_until_us, sfpe_env_us;	/* ktime_get(), µs */
static u32 sfpe_txn0, sfpe_rd0, sfpe_txn, sfpe_rd;	/* the engine's txn / rd_bytes at the start; their growth at the end */
static struct work_struct sfpe_work;
static bool sfpe_queued;

static const volatile struct sfp_tc_hdr *sfpe_hdr(void)
{
	return (const volatile struct sfp_tc_hdr *)(uintptr_t)(tc_load + SFP_TC_HDR_OFF);
}

static u64 sfpe_now_us(void)
{
	return (u64)ktime_to_us(ktime_get());
}

static u32 sfpe_ms(u64 us)
{
	return (u32)div_u64(us, 1000);
}

static const char *sfpe_banks_name(u8 b)
{
	return b == (SFPE_BANK_A0 | SFPE_BANK_A2) ? "A0h at 0x50 and A2h at 0x51" : b == SFPE_BANK_A0 ? "A0h at 0x50"
	     : b == SFPE_BANK_A2 ? "A2h at 0x51" : "nothing";
}

static void sfpe_work_fn(struct work_struct *w)
{
	const volatile struct sfp_tc_hdr *h;
	struct mtd_info *mtd;
	u8 *buf = NULL, bin[SFPE_BIN_LEN], serve;
	u64 t0 = sfpe_now_us();
	u32 n, i, frac;
	int r, tries;

	(void)w;
	gpon_island_assert("sfp_i2c early");
	mtd = get_mtd_device_nm("uboot_env");
	if (IS_ERR(mtd)) {
		sfpe_why = "no uboot_env partition";
		goto out;
	}
	n = sfpe_copies(mtd->size);
	buf = n ? kvmalloc(n * SFPE_COPY_SIZE, GFP_KERNEL) : NULL;
	if (!buf) {
		put_mtd_device(mtd);
		sfpe_why = n ? "no memory for the U-Boot environment" : "the uboot_env partition holds no environment copy";
		goto out;
	}
	for (i = 0; i < n; i++) {
		size_t got = 0;

		r = mtd_read(mtd, i ? SFPE_COPY1_OFF : 0, SFPE_COPY_SIZE, &got, buf + i * SFPE_COPY_SIZE);
		if ((r && !mtd_is_bitflip(r)) || got != SFPE_COPY_SIZE) {
			put_mtd_device(mtd);
			sfpe_why = "the U-Boot environment could not be read";
			goto out;
		}
	}
	put_mtd_device(mtd);
	sfpe_env_us = sfpe_now_us() - t0;
	r = sfpe_load(n, buf, n == 2 ? buf + SFPE_COPY_SIZE : NULL, bin);
	if (r) {
		sfpe_why = sfpe_err_name(-r);
		goto out;
	}
	serve = sfpe_serve(bin[5], sfp_hp_res.verdict, HP_FREE);
	if (!serve) {
		sfpe_why = "the census found no address of the snapshot free";
		goto out;
	}
	/* the engine's data_init (both banks off, data zero) must be behind us: it ran when the state left BOOT */
	h = sfpe_hdr();
	for (tries = 0; tries < 100 && h->state == SFP_TC_ST_BOOT; tries++)
		usleep_range(1000, 1100);
	if (h->state == SFP_TC_ST_BOOT) {
		sfpe_why = "the engine did not reach its loop";
		goto out;
	}
	mutex_lock(&io_buf_lock);
	if (sfpe_ioctl_seen) {
		mutex_unlock(&io_buf_lock);
		sfpe_why = "userland's load came first";
		goto out;
	}
	/* processing is still 0 here (init zeroed it, only an ioctl sets it): the engine serves nothing while these are written */
	if (serve & SFPE_BANK_A0)
		memcpy((void *)i2c_slave_dev->inst[0].data, bin + SFPE_A0_OFF, SFPE_A0_LEN);
	if (serve & SFPE_BANK_A2)
		memcpy((void *)i2c_slave_dev->inst[1].data, bin + SFPE_A2_OFF, SFPE_A2_LEN);
	wmb();
	i2c_slave_dev->inst[0].i2c_addr = serve & SFPE_BANK_A0 ? 0x50 : SFP_TC_OFF;
	i2c_slave_dev->inst[1].i2c_addr = serve & SFPE_BANK_A2 ? 0x51 : SFP_TC_OFF;
	wmb();
	sfpe_txn0 = h->txn;
	sfpe_rd0 = h->rd_bytes;
	sfp_i2c_processing_enable(1);
	sfpe_banks = serve;
	sfpe_from_us = sfpe_now_us();
	sfpe_state = SFPE_ST_SERVING;
	mutex_unlock(&io_buf_lock);
	pr_info("[%s] early EEPROM: serving the stored snapshot, %s, from %llu.%06u s until userland loads the EEPROM "
		"(the environment read in %u ms; the census: 0x50 %s, 0x51 %s)\n", SFP_I2C_NAME, sfpe_banks_name(serve),
		div_u64_rem(sfpe_from_us, 1000000, &frac), frac, sfpe_ms(sfpe_env_us), hp_verdict_name(sfp_hp_res.verdict[0]),
		hp_verdict_name(sfp_hp_res.verdict[1]));
	kvfree(buf);
	return;
out:
	kvfree(buf);
	pr_info("[%s] early EEPROM: nothing served before userland's load: %s\n", SFP_I2C_NAME, sfpe_why);
}

static __attribute__((__noipa__)) void sfp_early_end(void)
{
	const volatile struct sfp_tc_hdr *h = sfpe_hdr();
	unsigned int m;
	int waited;
	u32 frac;

	sfpe_ioctl_seen = true;
	if (sfpe_state != SFPE_ST_SERVING)
		return;
	sfp_i2c_processing_enable(0);
	i2c_slave_dev->inst[0].i2c_addr = SFP_TC_OFF;
	i2c_slave_dev->inst[1].i2c_addr = SFP_TC_OFF;
	mb();
	/* a transaction under way runs to its end (BUSY); with processing off the engine starts no other one */
	for (waited = 0; waited < 50 && h->state != SFP_TC_ST_IDLE; waited++)
		usleep_range(1000, 1100);
	sfpe_txn = h->txn - sfpe_txn0;
	sfpe_rd = h->rd_bytes - sfpe_rd0;
	for (m = 0; m < SFP_I2C_INSTANCES; m++) {
		volatile struct sfp_i2c_instance *in = &i2c_slave_dev->inst[m];

		memset((void *)in, 0, offsetof(struct sfp_i2c_instance, state));	/* cursor, data, wp, wr_flags, rd_flags */
		in->write_pending = 0;
		in->password = 0;
		in->unlock_level = 0;
	}
	mb();
	sfpe_until_us = sfpe_now_us();
	sfpe_state = SFPE_ST_ENDED;
	pr_info("[%s] early EEPROM: ended at %llu.%06u s by userland's first ioctl after %u ms (%s; the router's transactions "
		"meanwhile %u, bytes it read %u)%s\n", SFP_I2C_NAME, div_u64_rem(sfpe_until_us, 1000000, &frac), frac,
		sfpe_ms(sfpe_until_us - sfpe_from_us), sfpe_banks_name(sfpe_banks), sfpe_txn, sfpe_rd,
		h->state == SFP_TC_ST_IDLE ? "" : " — the engine was still busy after 50 ms");
}

static void sfp_early_stats_show(struct seq_file *m)
{
	const volatile struct sfp_tc_hdr *h = sfpe_hdr();
	bool on = sfpe_state == SFPE_ST_SERVING;

	seq_printf(m, "early: %s\n", sfpe_state == SFPE_ST_SERVING ? "serving" : sfpe_state == SFPE_ST_ENDED ? "ended" : "none");
	if (sfpe_state == SFPE_ST_NONE)
		seq_printf(m, "early_why: %s\n", sfpe_why);
	seq_printf(m, "early_banks: %s\nearly_from_us: %llu\nearly_until_us: %llu\nearly_env_ms: %u\nearly_txn: %u\n"
		   "early_rd_bytes: %u\nat_us: %llu\n", sfpe_banks_name(sfpe_banks), sfpe_from_us, sfpe_until_us, sfpe_ms(sfpe_env_us),
		   on && tc_running ? h->txn - sfpe_txn0 : sfpe_txn, on && tc_running ? h->rd_bytes - sfpe_rd0 : sfpe_rd,
		   sfpe_now_us());
}

/* init, after the census and the engine's start: the work reads the flash, the boot goes on */
static void sfp_early_start(void)
{
	if (!tc_running) {
		sfpe_why = "the engine is not running";
		return;
	}
	INIT_WORK(&sfpe_work, sfpe_work_fn);
	sfpe_queued = true;
	queue_work_on(GPON_ISLAND_CPU, system_percpu_wq, &sfpe_work);
}

/*
 * Root writes the image the board's own SFP memory chip (a 24C02-class EEPROM at 0x50 on the router's I2C wires) is to hold:
 * one write(2) of exactly 256 bytes at offset 0. The call returns when the write is over. What the module decides, in this
 * order, before anything is put on the bus:
 *   - the length and offset (EINVAL "target"); another write running (EBUSY "in_progress");
 *   - the census: it ran and measured, 0x50 answered, its bytes were read (and no later write lost them) and hold a module's
 *     data (ENODEV "no_chip"), and 0x51 was free (ENXIO "second_device");
 *   - the target against the module's copy of the chip (sfp_chip_target.h): equal = done (256, nothing written); only the
 *     vendor fields, byte 12 (the bit rate) and right checksums, or byte 255 alone (the test write), or — when the copy's own
 *     checksum is wrong, as a write cut part-way leaves it — any byte of 8-95 with right checksums (the repair), else EINVAL
 *     "target";
 *   - with the ioctl lock held (no doorbell or bank change, no early answer meanwhile): the early answer is not serving, the
 *     engine answers nothing at 0x50 (EBUSY "engine"), the router has not unlocked the chip with its password (EBUSY
 *     "router_unlocked");
 *   - the engine paused (the doorbell off, then idle within 50 ms, else EBUSY "engine") and the last two looked at again, now
 *     that nothing can change them;
 *   - write protection: GPIO 34 driven high must read high AT THE PAD (EIO "wp_control").
 * Then hp_chip_write (sfp_host_probe.h) writes the pages that differ, lowering write protection for each page and raising it
 * on every loss and at its end, and reads the whole chip back; the module's copy becomes what was read back, and when the bus
 * was used but nothing could be read back the module has no copy until it starts again (EIO "unread"). Write protection
 * is not lowered for a new page more than SFP_CW_DEADLINE_US after the first. On every return GPIO 34 is high and the doorbell
 * holds what it held. No interruptible sleep: a signal does not cut a write short.
 */
#define SFP_CW_DEADLINE_US	1000000u	/* no new page later than this after the write began */
#define SFP_CW_IDLE_MS		50		/* the engine finishes a transaction under way within this */

enum { SFP_CW_NEVER, SFP_CW_OK, SFP_CW_REFUSED, SFP_CW_FAILED };
static const char *const sfp_cw_states[] = { "never", "ok", "refused", "failed" };

/* the last write, as the stats view shows it (under sfp_cw_data) */
static struct {
	u8 state, pages, retries, lost, away;
	u16 polls;
	const char *reason;
	u64 at_us;
} sfp_cw_last = { .state = SFP_CW_NEVER, .reason = "-" };

static u8 sfp_cw_target[256];		/* under sfp_cw_lock */
static struct hp_w_result sfp_cw_res;	/* under sfp_cw_lock */
static unsigned long sfp_cw_t0;		/* when the write began (HP_NOW) */
static bool sfp_cw_late;		/* a page was not begun: past the deadline */

/* the result of a write; a read-back, whatever the outcome, becomes the module's copy of the chip. A write that put anything on
 * the bus and could not read the chip back leaves the module with NO copy until it starts again: the chip may hold a mix of the
 * old and the new bytes, and a copy that is not what the chip holds would be wrong for every reader (chip_a0, host_a0_read, and
 * the next write's check, which then refuses no_chip before any bus traffic). Under sfp_cw_data, like every reader of the copy */
static void sfp_cw_record(int state, const char *reason, const struct hp_w_result *res)
{
	mutex_lock(&sfp_cw_data);
	sfp_cw_last.state = state;
	sfp_cw_last.reason = reason;
	sfp_cw_last.pages = res ? res->pages : 0;
	sfp_cw_last.retries = res ? res->retries : 0;
	sfp_cw_last.lost = res ? res->lost : 0;
	sfp_cw_last.away = res ? res->away : 0;
	sfp_cw_last.polls = res ? res->polls : 0;
	sfp_cw_last.at_us = (u64)ktime_to_us(ktime_get());
	if (res && res->read_ok)
		memcpy(sfp_hp_res.a0, res->chip, sizeof(sfp_hp_res.a0));
	else if (res && sfp_hp_drives)
		sfp_hp_res.a0_read = 0;
	mutex_unlock(&sfp_cw_data);
}

/* the routine's write-protect hook (HP_WP): drive GPIO 34 (low = the chip writable) and read the pad; 0 = it followed. A page
 * is not begun past the deadline: the hook then refuses to lower the pin and the routine stops with protection on */
static int sfp_cw_wp(int protect)
{
	if (!protect && HP_NOW(NULL) - sfp_cw_t0 > SFP_CW_DEADLINE_US) {
		sfp_cw_late = true;
		return 1;
	}
	gpio_set_value(SFP_I2C_GPIO_UNLOCK, protect ? 1 : 0);
	udelay(HP_HALF_US);
	return sfp_hp_pad(SFP_I2C_GPIO_UNLOCK) == !!protect ? 0 : 1;
}

/* a bank request or engine decision that answers no address: >= 0x80 and not LISTEN at 0x50 / 0x51 (sfp_i2c_tc.h) */
static bool sfp_cw_off(u32 v)
{
	return v >= SFP_TC_LISTEN && (v & 0x7F) != 0x50 && (v & 0x7F) != 0x51;
}

/* nothing of ours answers A0h: the request for bank 0 and, with the engine running, the engine's own decision for it */
static bool sfp_cw_a0_off(void)
{
	if (!sfp_cw_off(i2c_slave_dev->inst[0].i2c_addr))
		return false;
	return !tc_running || sfp_cw_off(sfpe_hdr()->bank[0] & 0xFF);
}

/* the router has given a password: an unlock level on either bank, or the engine's write level (it drives GPIO 34 low then) */
static bool sfp_cw_unlocked(void)
{
	if (i2c_slave_dev->inst[0].unlock_level || i2c_slave_dev->inst[1].unlock_level)
		return true;
	return tc_running && sfpe_hdr()->isa0write;
}

/* the engine stops serving: the doorbell off, then a transaction under way runs to its end (it reads IDLE). With the doorbell
 * off it starts no transaction, drives no line and never moves GPIO 34; it still wakes on SDA edges, ours too, and sleeps again */
static __attribute__((__noipa__)) int sfp_cw_pause(void)
{
	const volatile struct sfp_tc_hdr *h = sfpe_hdr();
	int waited;

	sfp_i2c_processing_enable(0);
	mb();		/* "processing off" is out before the state is read: the engine publishes BUSY, syncs, then reads it */
	for (waited = 0; waited < SFP_CW_IDLE_MS && h->state != SFP_TC_ST_IDLE; waited++)
		usleep_range(1000, 1100);
	return h->state == SFP_TC_ST_IDLE ? 0 : -EBUSY;
}

/* errno and reason word of a routine result other than OK / SAME */
static int sfp_cw_errno(int code, const char **reason)
{
	switch (code) {
	case HP_W_MASK:
	case HP_W_TOO_MANY:
		*reason = "target";
		return -EINVAL;
	case HP_W_WP_OFF:
		if (sfp_cw_late) {
			*reason = "bus_busy";	/* the pages took too long: the router's bus kept the routine waiting */
			return -EAGAIN;
		}
		*reason = "wp_control";
		return -EIO;
	case HP_W_WP_ON:
		*reason = "wp_control";
		return -EIO;
	case HP_W_ABSENT:
	case HP_W_NODRIVE:
		*reason = "no_chip";	/* no answer at 0x50, or our drive did not reach the wires: the chip cannot be reached */
		return -ENODEV;
	case HP_W_NOT_READY:
		*reason = "not_ready";
		return -EIO;
	case HP_W_LOST:
	case HP_W_BUSY:
	case HP_W_STUCK:
		*reason = "bus_busy";
		return -EAGAIN;
	case HP_W_DATA_NAK:
		*reason = "nak";	/* the chip refused the offset or a byte */
		return -EIO;
	case HP_W_UNCHANGED:
		*reason = "unchanged";	/* sent and acknowledged, and the chip kept what it held: it is protected by other means */
		return -EIO;
	case HP_W_UNREAD:		/* the pages went out, and the chip could not be read back: the module has no copy now */
		*reason = "unread";
		return -EIO;
	default:			/* HP_W_VERIFY: the chip holds bytes other than the target */
		*reason = "verify";
		return -EIO;
	}
}

/* Every write(2) the module judges rewrites the chip_write line, with a new at_us (the kernel's monotonic clock, µs): the wrong
 * length or offset and a second writer, each with its own early return, and every other path at the one label `out`, refusals
 * and "equal, nothing to write" included. Two returns leave the line alone, because nothing was judged: a fault copying the
 * caller's 256 bytes (EFAULT: the module never saw a target) and, before this function, a caller that cannot be placed on the
 * GPON CPU (sfp_chip_a0_write_island). */
static __attribute__((__noipa__)) ssize_t sfp_chip_write(const char __user *ubuf, size_t len, loff_t *ppos)
{
	const struct hp_result *cen = &sfp_hp_res;
	struct hp_w_result *res = &sfp_cw_res;
	const char *reason = "-";
	unsigned char allow[32];
	bool paused = false, ran = false;
	int state = SFP_CW_REFUSED, code;
	ssize_t ret;
	u32 was = 0;

	if (len != sizeof(sfp_cw_target) || *ppos != 0) {
		sfp_cw_record(SFP_CW_REFUSED, "target", NULL);
		return -EINVAL;
	}
	if (!mutex_trylock(&sfp_cw_lock)) {
		sfp_cw_record(SFP_CW_REFUSED, "in_progress", NULL);
		return -EBUSY;
	}
	if (copy_from_user(sfp_cw_target, ubuf, sizeof(sfp_cw_target))) {
		mutex_unlock(&sfp_cw_lock);
		return -EFAULT;
	}
	/* the census: a chip at 0x50 whose bytes were read and hold a module's data, and nothing at 0x51 */
	if (!cen->ran || cen->nodrive || cen->verdict[0] != HP_OCCUPIED || !cen->a0_read || !sfp_ct_copy_valid(cen->a0)) {
		reason = "no_chip";
		ret = -ENODEV;
		goto out;
	}
	if (cen->verdict[1] != HP_FREE) {
		reason = "second_device";
		ret = -ENXIO;
		goto out;
	}
	switch (sfp_ct_admit(cen->a0, sfp_cw_target, allow)) {
	case SFP_CT_SAME:
		state = SFP_CW_OK;
		ret = len;
		goto out;
	case SFP_CT_FIELDS:
	case SFP_CT_TEST255:
	case SFP_CT_REPAIR:
		break;
	default:
		reason = "target";
		ret = -EINVAL;
		goto out;
	}

	mutex_lock(&io_buf_lock);	/* no ioctl (the doorbell, a bank's address) and no early answer start meanwhile */
	ret = -EBUSY;
	if (sfpe_state == SFPE_ST_SERVING || !sfp_cw_a0_off()) {
		reason = "engine";
		goto out_io;
	}
	if (sfp_cw_unlocked()) {
		reason = "router_unlocked";
		goto out_io;
	}
	was = i2c_slave_dev->processing_enable;
	if (tc_running) {
		paused = true;
		if (sfp_cw_pause()) {
			reason = "engine";
			goto out_resume;
		}
		/* paused: neither can change now — looked at again */
		if (!sfp_cw_a0_off()) {
			reason = "engine";
			goto out_resume;
		}
		if (sfp_cw_unlocked()) {
			reason = "router_unlocked";
			goto out_resume;
		}
	}
	/* write protection on, and the pad follows the pin: high reads high (the routine checks low before each page) */
	gpio_set_value(SFP_I2C_GPIO_UNLOCK, 1);
	udelay(HP_HALF_US);
	if (!sfp_hp_pad(SFP_I2C_GPIO_UNLOCK)) {
		reason = "wp_control";
		ret = -EIO;
		goto out_resume;
	}

	sfp_hp_drives = 0;
	sfp_cw_late = false;
	sfp_cw_t0 = HP_NOW(NULL);
	code = hp_chip_write(NULL, cen->a0, sfp_cw_target, allow, res);
	ran = true;
	if (code == HP_W_OK || code == HP_W_SAME) {
		state = SFP_CW_OK;
		ret = len;
	} else {
		state = sfp_hp_drives ? SFP_CW_FAILED : SFP_CW_REFUSED;
		ret = sfp_cw_errno(code, &reason);
	}
out_resume:
	gpio_set_value(SFP_I2C_GPIO_UNLOCK, 1);		/* protection on, whatever happened (the routine raised it already) */
	if (paused)
		i2c_slave_dev->processing_enable = was;	/* the doorbell as it was */
out_io:
	mutex_unlock(&io_buf_lock);
out:
	sfp_cw_record(state, reason, ran ? res : NULL);
	mutex_unlock(&sfp_cw_lock);
	return ret;
}

/* the island: like every system-call entry of the GPON drivers, the writer runs on GPON_ISLAND_CPU from here on */
static ssize_t sfp_chip_a0_write_island(struct file *file, const char __user *ubuf, size_t len, loff_t *ppos)
{
	int r = gpon_island_enter("sfp_i2c chip write");

	(void)file;
	return r ? r : sfp_chip_write(ubuf, len, ppos);
}

static void sfp_cw_stats_show(struct seq_file *m)
{
	seq_printf(m, "chip_wp: %s\n", !sfp_hp_gpio1 ? "unknown" : sfp_hp_pad(SFP_I2C_GPIO_UNLOCK) ? "on" : "off");
	mutex_lock(&sfp_cw_data);
	seq_printf(m, "chip_write: %s %s pages %u polls %u retries %u lost %u away %u at_us %llu\n",
		   sfp_cw_states[sfp_cw_last.state], sfp_cw_last.reason, sfp_cw_last.pages, sfp_cw_last.polls,
		   sfp_cw_last.retries, sfp_cw_last.lost, sfp_cw_last.away, sfp_cw_last.at_us);
	mutex_unlock(&sfp_cw_data);
}


static __attribute__((__noipa__)) int __init sfp_i2c_init(void)
{
	u32 load_addr;
	unsigned int i;
	int ret;

	printk(KERN_INFO "GPON SFP I2C Slave Driver, Version 2.2.1 "
			 "(c) Copyright 2015, Lantiq Beteiligungs-GmbH & Co. KG\n");
	printk(KERN_INFO "Peter-Pon driver " PP_DRIVER_REV " (a port of the 2.2.1 driver above)\n");

	i2c_slave_dev = (volatile struct sfp_i2c_region *)SFP_I2C_SLAVE_BASE;
	memset((void *)i2c_slave_dev, 0, SFP_I2C_REGION_SIZE);

	ret = sfp_i2c_ioctl_table_check(sfp_i2c_eeprom_function_table,
					SFP_I2C_TABLE_ENTRIES);
	if (ret != 0) {
		pr_err("[%s] error in ioctl table found!\n", SFP_I2C_NAME);
		i2c_slave_dev = NULL;
		return ret;
	}

	i2c_slave_dev->gpio_sda = SFP_I2C_GPIO_SDA;
	i2c_slave_dev->gpio_scl = SFP_I2C_GPIO_SCL;

	ret = gpio_request(i2c_slave_dev->gpio_sda, "sfp_i2c:sda");
	if (ret)
		goto err_pin;
	ret = gpio_request(i2c_slave_dev->gpio_scl, "sfp_i2c:scl");
	if (ret) {
		gpio_free(i2c_slave_dev->gpio_sda);
		goto err_pin;
	}
	ret = gpio_request(SFP_I2C_GPIO_UNLOCK, "gpio34 request failed\n");
	if (ret) {
		gpio_free(i2c_slave_dev->gpio_scl);
		gpio_free(i2c_slave_dev->gpio_sda);
		goto err_pin;
	}
	/* Return value deliberately unchecked, as in stock. */
	gpio_direction_output(SFP_I2C_GPIO_UNLOCK, 1);

	ret = alloc_chrdev_region(&i2c_devt, 0, SFP_I2C_INSTANCES, SFP_I2C_NAME);
	if (ret) {
		pr_err("[%s] unable to allocate char dev region\n", SFP_I2C_NAME);
		goto err_gpio;
	}

	cdev_init(&i2c_cdev, &i2c_fops);
	ret = cdev_add(&i2c_cdev, i2c_devt, SFP_I2C_INSTANCES);
	if (ret)
		goto err_chrdev;

	sfp_i2c_class = class_create(SFP_I2C_NAME);
	if (IS_ERR(sfp_i2c_class)) {
		pr_err("[%s] Error creating sfp-i2c class!\n", SFP_I2C_NAME);
		cdev_del(&i2c_cdev);
		ret = PTR_ERR(sfp_i2c_class);
		goto err_chrdev;
	}

	for (i = 0; i < SFP_I2C_INSTANCES; i++)
		sfp_i2c_dev[i] = device_create(sfp_i2c_class, NULL,
					       MKDEV(MAJOR(i2c_devt), i), NULL,
					       "sfp_eeprom%u", i);

	ltq_sysctl_activate(SFP_I2C_SYSCTL_MODULE, SFP_I2C_SYSCTL_MASK);

	sfp_hp_run();

	tc_smp = num_possible_cpus() > 1;
	tc_vpe = SFP_TC_VPE;
	load_addr = vpe1_get_load_addr(0);
	if (!load_addr) {
		pr_err("[%s] Error: no memory address for vpe!\n", SFP_I2C_NAME);
	} else if (!sfp_tc_load(load_addr) && !sfp_tc_hw(true)) {
		sfp_tc_start(load_addr);
		if (!tc_running)
			sfp_tc_hw(false);
	}
	if (!tc_running)
		pr_err("[%s] engine <%s> did not start: the EEPROM is NOT emulated\n", SFP_I2C_NAME, SFP_TC_FW_NAME);
	sfp_early_start();

	sfp_i2c_stats_create();

	return 0;

err_chrdev:
	unregister_chrdev_region(i2c_devt, SFP_I2C_INSTANCES);
err_gpio:
	gpio_free(i2c_slave_dev->gpio_scl);
	gpio_free(i2c_slave_dev->gpio_sda);
	i2c_slave_dev = NULL;
	return ret;
err_pin:
	pr_err("[%s] I2C pin setup failed!\n", SFP_I2C_NAME);
	i2c_slave_dev = NULL;
	return ret;
}

static __attribute__((__noipa__)) void __exit sfp_i2c_exit(void)
{
	unsigned int i;

	remove_proc_subtree("driver/sfp_i2c", NULL);
	if (sfp_hp_gpio1)
		iounmap(sfp_hp_gpio1);
	sfp_hp_gpio1 = NULL;
	if (sfpe_queued)
		cancel_work_sync(&sfpe_work);

	sfp_tc_stop();
	gpio_direction_input(i2c_slave_dev->gpio_sda);
	gpio_direction_input(i2c_slave_dev->gpio_scl);
	ltq_sysctl_deactivate(SFP_I2C_SYSCTL_MODULE, SFP_I2C_SYSCTL_MASK);

	for (i = 0; i < SFP_I2C_INSTANCES; i++)
		device_destroy(sfp_i2c_class, MKDEV(MAJOR(i2c_devt), i));

	class_destroy(sfp_i2c_class);
	cdev_del(&i2c_cdev);
	unregister_chrdev_region(i2c_devt, SFP_I2C_INSTANCES);

	/* Stock frees these two by reading their numbers back out of the shared region. */
	gpio_free(i2c_slave_dev->gpio_scl);
	gpio_free(i2c_slave_dev->gpio_sda);
	gpio_free(SFP_I2C_GPIO_UNLOCK);

	i2c_slave_dev = NULL;
}

static long __init sfp_i2c_init_on_island(void *arg)
{
	return sfp_i2c_init();
}

static int __init sfp_i2c_init_island(void)
{
	return (int)gpon_island_call(sfp_i2c_init_on_island, NULL, "mod_sfp_i2c init");
}

static long __exit sfp_i2c_exit_on_island(void *arg)
{
	sfp_i2c_exit();
	return 0;
}

static void __exit sfp_i2c_exit_island(void)
{
	gpon_island_call(sfp_i2c_exit_on_island, NULL, "mod_sfp_i2c exit");
}

module_init(sfp_i2c_init_island);
module_exit(sfp_i2c_exit_island);

MODULE_DESCRIPTION("Lantiq FALC ON SFP EEPROM emulation (I2C slave)");
MODULE_AUTHOR("Peter Pon project");
MODULE_LICENSE("Dual BSD/GPL");
MODULE_VERSION("2.2.1");
MODULE_INFO(peterpon, PP_DRIVER_REV);
MODULE_FIRMWARE(SFP_TC_FW_NAME);
