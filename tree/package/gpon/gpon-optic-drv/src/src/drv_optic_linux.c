/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_LINUX_INTERNAL Linux Specific Implementation - Internal
   @{
*/
#ifdef HAVE_CONFIG_H
#include "drv_optic_config.h"
#include "pp_driver_rev.h"	/* PP_DRIVER_REV: the driver build tag (package Makefile) */
#endif

#ifdef EVENT_LOGGER_DEBUG
#define IFXOS_LIBRARY_USED
#include <el_log_macros.h>
#endif /* EVENT_LOGGER_DEBUG */

#if defined(LINUX) && !defined(OPTIC_SIMULATION)

#ifdef __KERNEL__
#  include <linux/kernel.h>
#endif

#ifdef MODULE
#  include <linux/module.h>
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
#  include <linux/proc_fs.h>
#  include <linux/seq_file.h>
#endif

#include <linux/version.h>
/** \todo doxygen problem, LINUX_VERSION_CODE not found */
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,33))
#   include <linux/utsrelease.h>
#else
#   include <generated/utsrelease.h>
#endif
#include <linux/interrupt.h>
#include <linux/of.h>
#include <linux/gpio.h>
#include <linux/of_irq.h>
#include <linux/irqdomain.h>
#include <linux/random.h>
#include <linux/vmalloc.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/delay.h>

#include <linux/skbuff.h>
#include <linux/netlink.h>
#include <net/sock.h>
#include <linux/kobject.h>
#include <asm/uaccess.h>
#include <linux/leds.h>
#include <linux/sched.h>
#include <linux/timer.h>
#include <linux/hrtimer.h>
#include <linux/math64.h>
#include <linux/workqueue.h>
#include <gpon_island.h>

/* for reboot notification */
#include <linux/notifier.h>
#include <linux/reboot.h>

/* for die notification */
#include <linux/kdebug.h>
#ifndef ST0_NMI
#define ST0_NMI                   0x00080000
#endif

#ifdef CONFIG_IFXMIPS
#  if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,30))
#     include <asm/ifxmips/ifxmips.h>
#     include <asm/ifxmips/ifxmips_irq.h>
#     include <asm/ifxmips/ifxmips_gpio.h>
#     include <gpio.h>
#  else
#     include <ifxmips.h>
#     include <ifxmips_irq.h>
#     include <ifxmips_gpio.h>
#  endif
#elif CONFIG_LANTIQ
# include <lantiq.h>
# include <falcon_irq.h>
#else
#  include <asm/ifx/ifx_regs.h>
#  include <asm/ifx/ifx_gpio.h>
#endif

#include "ifxos_device_io.h"
#include "ifxos_memory_alloc.h"
#include "ifxos_time.h"

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_calc.h"
#include "drv_optic_bosa.h"
#include "drv_optic_mpd.h"
#include "drv_optic_cli_core.h"
#include "drv_optic_timer.h"
#include "drv_optic_register.h"
#include "drv_optic_event_interface.h"
#include "drv_optic_dcdc_apd.h"

#include "drv_optic_reg_base.h"
#include "drv_optic_ll_fcsi.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_tx.h"
#include "drv_optic_ll_gtc.h"	/* optic_ll_gtc_dsdly_get, exported below */
#include "drv_optic_ll_dcdc_apd.h"
#include "drv_optic_ll_dcdc_core.h"
#include "drv_optic_rx.h"		/* optic_rx_pma_rx_data_reset EXPORT_SYMBOL */
#include "drv_optic_ll_rx.h"
#define OPTIC_COPY_FROM_USER(dst, src, n)				\
	do {								\
		unsigned long _ucn = (unsigned long)(n);			\
		unsigned long _ucr = copy_from_user((dst), (src), _ucn);	\
		if (unlikely(_ucr) && _ucr <= _ucn)			\
			memset((uint8_t *)(dst) + (_ucn - _ucr), 0, _ucr);\
	} while (0)

#define OPTIC_COPY_TO_USER(dst, src, n)					\
	do {								\
		unsigned long _ucr = copy_to_user((dst), (src), (n));	\
		(void)_ucr;						\
	} while (0)

#include "drv_optic_tx.h"		/* optic_tx_status_get EXPORT_SYMBOL (999g) */


typedef irqreturn_t (*irq_hndl_fct_t)(int irq, void *ctrl);

struct optic_irq_table
{
	/** IRQ line number*/
	uint32_t irq_num;
	/** IRQ name. Will be displayed under /proc/..*/
	const char *irq_name;
	/** IRQ flags */
	uint32_t irq_flag;
	/** ISR*/
	irq_hndl_fct_t irq_hndl;
};

STATIC struct hrtimer optic_timer[OPTIC_TIMER_GLOBAL_MAX];
STATIC bool optic_timers_live;

/** common timer handler */
STATIC enum hrtimer_restart optic_timer_handler ( struct hrtimer *t );

STATIC struct workqueue_struct *optic_ota_recal_wq;
STATIC struct work_struct optic_ota_recal_work;
STATIC void optic_ota_recal_work_fn ( struct work_struct *work );

STATIC irqreturn_t optic_isr_pma_rx ( int irq, void *ctrl );
STATIC irqreturn_t optic_isr_pma_tx ( int irq, void *ctrl );
STATIC irqreturn_t optic_isr_tx_disable ( int irq, void *ctrl );
STATIC irqreturn_t optic_isr_gpio_sd ( int irq, void *ctrl );

struct optic_irq_table optic_irq_tbl_omu[] =
{
	{0, "gpio_sd", IRQ_TYPE_EDGE_BOTH , optic_isr_gpio_sd}
};

struct optic_irq_table optic_irq_tbl_bosa[] =
{
	{FALCON_IRQ_PMA_RX, "pma_rx", IRQ_LEVEL, optic_isr_pma_rx},
	{FALCON_IRQ_PMA_TX, "pma_tx", IRQ_LEVEL, optic_isr_pma_tx},
};

struct optic_reg_pma *pma;
struct optic_reg_dcdc *dcdc_core;
struct optic_reg_dcdc *dcdc_ddr;
struct optic_reg_dcdc *dcdc_apd;
struct optic_reg_fcsic *fcsic;
struct optic_reg_fcsi *fcsi;
struct optic_reg_gtc_pma *gtc_pma;
struct optic_reg_pma_intrx *pma_intrx;
struct optic_reg_pma_inttx *pma_inttx;
struct optic_reg_status *status;
struct optic_reg_sys1 *sys1;
struct optic_reg_sys_gpon *sys_gpon;
struct optic_reg_gtc *gtc;

static struct class *optic_class;

STATIC __attribute__((__noipa__)) int optic_open ( struct inode *inode,
                        struct file *filp);
STATIC __attribute__((__noipa__)) int optic_release ( struct inode *inode,
                           struct file *filp );
STATIC __attribute__((__noipa__)) ssize_t optic_write ( struct file *filp,
                             const char *buf,
                             size_t count,
                             loff_t *p_pos );
STATIC __attribute__((__noipa__)) ssize_t optic_read ( struct file *filp,
                            char *buf,
                            size_t length,
                            loff_t *ppos );
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,36))
STATIC int optic_ioctl ( struct inode *inode,
                         struct file *filp,
                         unsigned int cmd,
                         unsigned long arg );
#else
STATIC __attribute__((__noipa__)) long optic_ioctl ( struct file *filp,
                         unsigned int cmd,
                         unsigned long arg );
#endif
STATIC __attribute__((__noipa__)) unsigned int optic_poll ( struct file *filp,
                                 poll_table *table );

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
STATIC void optic_proc_version_get ( struct seq_file *s );
STATIC void optic_proc_status_get ( struct seq_file *s );
STATIC int optic_proc_install ( void );
#endif

#if 0
STATIC unsigned char rw_buf[256];
#endif

#ifdef DEFINE_SEMAPHORE
STATIC DEFINE_SEMAPHORE(rw_buf_sem, 1);
#else
STATIC DECLARE_MUTEX(rw_buf_sem);
#endif

STATIC unsigned char major_number = 0;

extern u64 uevent_next_seqnum(void);

/** install parameter debug: off (4), msg (0), warn (1), err (2) */
STATIC unsigned char debug = OPTIC_DBG_ERR;

module_param(debug, byte, 0);
MODULE_PARM_DESC(debug, "off (4), msg (0), warn (1), err (2)");

static long optic_rx_los_host_disable_on_island ( void *arg )
{
	return optic_rx_los_host_disable_set ( (uint8_t)(unsigned long)arg );
}

STATIC int optic_rx_los_host_disable_param_set ( const char *val,
						 const struct kernel_param *kp )
{
	uint8_t disable;
	int ret;

	if (val == NULL)
		return -EINVAL;

	ret = kstrtou8 ( val, 0, &disable );
	if (ret != 0)
		return ret;

	if (gpon_island_call ( optic_rx_los_host_disable_on_island, (void *)(unsigned long)disable,
			       "optic rx_los_host_disable" ) != OPTIC_STATUS_OK)
		return -ERANGE;

	return 0;
}

STATIC const struct kernel_param_ops optic_rx_los_host_disable_ops = {
	.set	= optic_rx_los_host_disable_param_set,
	.get	= param_get_byte,
};

module_param_cb(rx_los_host_disable, &optic_rx_los_host_disable_ops,
		&optic_rx_los_host_disable, 0644);
MODULE_PARM_DESC(rx_los_host_disable,
	"host RX_LOS pin: 1 = never assert, the LAN link survives a fibre outage (default); "
	"0 = 7.5.1 behaviour, assert RX_LOS toward the SFP host while the fibre is down");

STATIC int optic_open_island ( struct inode *inode, struct file *filp )
{
	int r = gpon_island_enter ( "optic open" );

	return r ? r : optic_open ( inode, filp );
}

struct optic_island_release { struct inode *inode; struct file *filp; };

static long optic_release_on_island ( void *arg )
{
	struct optic_island_release *a = arg;

	return optic_release ( a->inode, a->filp );
}

STATIC int optic_release_island ( struct inode *inode, struct file *filp )
{
	struct optic_island_release a = { inode, filp };

	return (int)gpon_island_call ( optic_release_on_island, &a, "optic release" );
}

STATIC ssize_t optic_write_island ( struct file *filp, const char *buf, size_t count, loff_t *p_pos )
{
	int r = gpon_island_enter ( "optic write" );

	return r ? r : optic_write ( filp, buf, count, p_pos );
}

STATIC ssize_t optic_read_island ( struct file *filp, char *buf, size_t length, loff_t *ppos )
{
	int r = gpon_island_enter ( "optic read" );

	return r ? r : optic_read ( filp, buf, length, ppos );
}

STATIC unsigned int optic_poll_island ( struct file *filp, poll_table *table )
{
	return gpon_island_enter ( "optic poll" ) ? POLLERR : optic_poll ( filp, table );
}

STATIC long optic_ioctl_island ( struct file *filp, unsigned int cmd, unsigned long arg )
{
	int r = gpon_island_enter ( "optic ioctl" );

	return r ? r : optic_ioctl ( filp, cmd, arg );
}

STATIC struct file_operations optic_fops =
{
	owner:		THIS_MODULE,
	read:		optic_read_island,
	write:		optic_write_island,
	poll:		optic_poll_island,
	unlocked_ioctl:	optic_ioctl_island,
	open:		optic_open_island,
	release:	optic_release_island
};

enum optic_debug_levels optic_debug_level = OPTIC_DBG_ERR;


#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,33))
extern struct sock *uevent_sock;
int broadcast_uevent(struct sk_buff *skb, __u32 pid, __u32 group,
		     gfp_t allocation)
{
	if (!uevent_sock) {
		kfree_skb(skb);
		return -ENODEV;
	}

	return netlink_broadcast(uevent_sock, skb, pid, group, allocation);;
}
#endif

uint32_t optic_register_read ( uint32_t form, void *reg)
{
	vuint32_t *addr = (vuint32_t *) ((ulong_t) reg | KSEG1);
	uint32_t value = 0xFFFFFFFF;

	if ((form == 16) &&
	    (optic_in_range(reg, OPTIC_FCSI_BASE, OPTIC_FCSI_END))) {
		optic_ll_fcsi_read ( (vuint16_t *) ((ulong_t)reg & 0xFF),
		                            &value );
	} else
	if (form == 32) {
#if (OPTIC_CHECK_ADDRESSES == ACTIVE)
		if ((!optic_in_range(reg, OPTIC_PMA_BASE, OPTIC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_SYS_GPON_BASE,
		    		          OPTIC_SYS_GPON_END)) &&
		    (!optic_in_range(reg, OPTIC_STATUS_BASE,
		                          OPTIC_STATUS_END)) &&
		    (!optic_in_range(reg, OPTIC_GTC_PMA_BASE,
		                          OPTIC_GTC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_APD_BASE,
		    			  OPTIC_DCDC_APD_END)) &&
		    (!optic_in_range(reg, OPTIC_P0_BASE, OPTIC_P0_END)) &&
		    (!optic_in_range(reg, OPTIC_P1_BASE, OPTIC_P1_END)) &&
		    (!optic_in_range(reg, OPTIC_P2_BASE, OPTIC_P2_END)) &&
		    (!optic_in_range(reg, OPTIC_P3_BASE, OPTIC_P3_END)) &&
		    (!optic_in_range(reg, OPTIC_P4_BASE, OPTIC_P4_END))) {
		    	ret = OPTIC_STATUS_POOR;
		    	value = 0xFFFFFFFF;
		} else
#endif
			value = *addr;
	} else {
		value = 0xFFFFFFFF;
	}

#ifdef EVENT_LOGGER_DEBUG
	if (!(optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		!in_interrupt() ) {
		EL_LOG_EVENT_REG_RD (1, 0, 0,
			(uint32_t)reg, &value, form / 16);
	}
#endif
#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_REG_R == ACTIVE))
	OPTIC_DEBUG_WRN(" reg read @0x%08X: 0x%08X", (ulong_t) reg, value );
#endif

	return value;
}

enum optic_errorcode optic_register_write ( uint32_t form,
                                            void *reg,
                                            uint32_t value )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	vuint32_t *addr = (vuint32_t *) ((ulong_t) reg | KSEG1);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_REG_W == ACTIVE))
	OPTIC_DEBUG_WRN(" reg write @0x%08X: 0x%08X", (ulong_t) reg, value );
#endif

	if ((form == 16) &&
	    (optic_in_range(reg, OPTIC_FCSI_BASE, OPTIC_FCSI_END))) {

		ret = optic_ll_fcsi_write ( (vuint16_t *) ((ulong_t)reg & 0xFF),
				            value );
	} else
	if (form == 32) {
#if (OPTIC_CHECK_ADDRESSES == ACTIVE)
		if ((!optic_in_range(reg, OPTIC_PMA_BASE, OPTIC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_SYS_GPON_BASE,
		    		          OPTIC_SYS_GPON_END)) &&
		    (!optic_in_range(reg, OPTIC_STATUS_BASE,
		                          OPTIC_STATUS_END)) &&
		    (!optic_in_range(reg, OPTIC_GTC_PMA_BASE,
		                          OPTIC_GTC_PMA_END)) &&
		    (!optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_APD_BASE,
		                          OPTIC_DCDC_APD_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_CORE_BASE,
		                          OPTIC_DCDC_CORE_END)) &&
		    (!optic_in_range(reg, OPTIC_DCDC_DDR_BASE,
		                          OPTIC_DCDC_DDR_END)) &&
		    (!optic_in_range(reg, OPTIC_P0_BASE, OPTIC_P0_END)) &&
		    (!optic_in_range(reg, OPTIC_P1_BASE, OPTIC_P1_END)) &&
		    (!optic_in_range(reg, OPTIC_P2_BASE, OPTIC_P2_END)) &&
		    (!optic_in_range(reg, OPTIC_P3_BASE, OPTIC_P3_END)) &&
		    (!optic_in_range(reg, OPTIC_P4_BASE, OPTIC_P4_END))) {
		    	ret = OPTIC_STATUS_POOR;
		} else
#endif
			*addr = value;
	} else {
		ret = OPTIC_STATUS_POOR;
	}

#ifdef EVENT_LOGGER_DEBUG
	if (!(optic_in_range(reg, OPTIC_FCSIC_BASE, OPTIC_FCSIC_END)) &&
		!in_interrupt() ) {
		EL_LOG_EVENT_REG_WR (1, 0, 0,
			(uint32_t)reg, &value, form / 16);
	}
#endif

	return ret;
}

/**
   Open the device.

   At the first time:
   - allocating internal memory for each new device
   - initialize the device
   - set up the interrupt

   \param inode pointer to the inode
   \param filp pointer to the file descriptor

   \return
   - 0 - if no error,
   - otherwise error code
*/
STATIC int optic_open ( struct inode *inode,
                        struct file *filp )
{
	int result = -1, num;
	struct optic_device *p_dev = NULL;

	num = MINOR(inode->i_rdev);

	if (num >= OPTIC_INSTANCES_MAX) {
		OPTIC_DEBUG_ERR("max. device number exceeded.");
		result = -ENODEV;
		goto OPEN_ERROR;
	}
	p_dev = (struct optic_device *)
		IFXOS_MemAlloc (sizeof(struct optic_device));
	if (p_dev == NULL) {
		OPTIC_DEBUG_ERR("allocation failure.");
		result = -ENODEV;
		goto OPEN_ERROR;
	}
	if (optic_device_open ( &optic_ctrl[num], p_dev ) != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("device open failed.");
		goto OPEN_ERROR;
	}

	filp->private_data = p_dev;
	return 0;

OPEN_ERROR:
	optic_device_close ( p_dev );
	return result;
}

/**
   Release the device.

   \param inode pointer to the inode
   \param filp pointer to the file descriptor

   \return
   - 0 - on success
   - otherwise error code
*/
STATIC int optic_release ( struct inode *inode,
                           struct file *filp )
{
	struct optic_device *p_dev =
				(struct optic_device *) filp->private_data;

	if (p_dev == NULL)
		return -1;

	if (optic_devicelist_delete ( p_dev->p_ctrl,
				      p_dev) == OPTIC_STATUS_ERR )
		return -1;

	optic_device_close ( p_dev );
	return 0;
}

/**
   Writes data to the device.

   \param filp pointer to the file descriptor
   \param buf source buffer
   \param count data length
   \param ppos unused

   \return
   - length or a negative error code
*/
STATIC ssize_t optic_write ( struct file *filp,
                             const char *buf,
                             size_t count,
                             loff_t *p_pos )
{
	int total = 0;

	/* struct optic_device *p_dev = (struct optic_device *)filp->private_data; */

#if 0
	down(&rw_buf_sem);
	do {
		int c = count;

		if (c > sizeof(rw_buf))
			c = sizeof(rw_buf);

		if (copy_from_user(rw_buf, buf, c)) {
			OPTIC_DEBUG_ERR("copy_from_user() failed.");
			/* error during copy */
		if (!total)
			total = -EFAULT;
			break;
		}

		/* put data */
		/* ... */
	}
	while (count);

	up(&rw_buf_sem);
#endif

	return total;
}

/**
   Reads data from the device.

   \param filp pointer to the file descriptor
   \param buf destination buffer
   \param count max size of data to read
   \param ppos unused

   \return
   - len - data length
*/
STATIC ssize_t optic_read ( struct file *filp,
                            char *buf,
                            size_t count,
                            loff_t *p_pos )
{
	int len = 0;

	/* struct optic_device *p_dev = (struct optic_device *)filp->private_data; */

#if 0
	down(&rw_buf_sem);

	/* get data */
	/* ... */

	if (copy_to_user(buf, rw_buf, len)) {
		OPTIC_DEBUG(OPTIC_DBG_LOW, ("copy_to_user() failed!"));
		/* error during copy */
		len = -EFAULT;
	}

	up(&rw_buf_sem);
#endif
	return len;
}

/**
   The select function of the driver.
   A user space program may sleep until the driver it wakes up.

   \param
         filp - pointer to the file descriptor
   \param
         wait   - wait table

   \return
      - POLLIN - data available
      - 0 - no data
      - POLLERR - device pointer is zero
*/
STATIC unsigned int optic_poll ( struct file *filp,
                                 poll_table *wait )
{
	struct optic_device *p_dev = (struct optic_device *)
				      filp->private_data;

	poll_wait (filp, &p_dev->select_queue, wait);
	if (IFX_Var_Fifo_getCount (&p_dev->fifo_nfc.data)) {
		return POLLIN;
	}
	return 0;
}

STATIC int optic_table_check ( const char *name,
			       const struct optic_entry *tbl,
			       const uint32_t num, const uint32_t size)
{
	uint32_t i;
	int ret = 0;

	if (num != size)
		OPTIC_DEBUG_ERR("%s - size doesn't match (%d - %d)",
				name, num, size);

	for (i=0; i<num; i++) {
		if (_IOC_NR(tbl[i].id == 0))
			continue;
		if (_IOC_NR(tbl[i].id) != i) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"id not in ascending order",
					name, i, tbl[i].name, tbl[i].id);
			ret = -1;
		}
		if ((_IOC_DIR(tbl[i].id) & _IOC_READ) &&
		    (tbl[i].size_out == 0)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"read size 0",
				      	name, i, tbl[i].name, tbl[i].id);
			ret = -1;
		}
		if ((_IOC_DIR(tbl[i].id) & _IOC_WRITE) &&
		    (tbl[i].size_in == 0)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"write size 0",
					name, i, tbl[i].name, tbl[i].id);
			ret = -1;
		}
		if (((_IOC_DIR(tbl[i].id) & _IOC_READ) == 0) &&
		    (tbl[i].size_out)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"read size %d but _IOC_READ not set",
					name, i, tbl[i].name, tbl[i].id,
					tbl[i].size_out);
			ret = -1;
		}
		if (((_IOC_DIR(tbl[i].id) & _IOC_WRITE) == 0) &&
		    (tbl[i].size_in)) {
			OPTIC_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x: "
					"write size %d but _IOC_WRITE not set",
					name, i, tbl[i].name, tbl[i].id,
					tbl[i].size_out);
			ret = -1;
		}
	}
	return ret;
}

STATIC void optic_ll_copy ( struct optic_device *p_dev,
                            const struct optic_entry *table,
                            struct optic_exchange *p_exchange,
                            uint32_t nr, uint8_t *buf )
{
	if (_IOC_DIR(table[nr].id) & _IOC_WRITE) {
		OPTIC_COPY_FROM_USER(buf, p_exchange->p_data, table[nr].size_in);
	}
	if (table[nr].p_entry0) {
		p_exchange->error = table[nr].p_entry0(p_dev);
	} else if (table[nr].p_entry1) {
		p_exchange->error = table[nr].p_entry1(p_dev, p_dev->io_buf);
	} else if (table[nr].p_entry2) {
		p_exchange->error = table[nr].p_entry2(p_dev, p_dev->io_buf, p_dev->io_buf);
	}
	if (_IOC_DIR(table[nr].id) & _IOC_READ) {
		OPTIC_COPY_TO_USER(p_exchange->p_data, buf, table[nr].size_out);
		p_exchange->length = table[nr].size_out;
	} else {
		p_exchange->length = 0;
	}
}

/**
   Configuration and control interface of the device.

   \param inode pointer to the inode
   \param filp pointer to the file descriptor
   \param cmd function id's
   \param arg optional argument

   \return
   - 0 and positive values - success,
   - negative value - ioctl failed
*/
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,36))
STATIC int optic_ioctl ( struct inode *inode,
                         struct file *filp,
                         unsigned int cmd,
                         unsigned long arg )
#else
STATIC long optic_ioctl ( struct file *filp,
                         unsigned int cmd,
                         unsigned long arg )
#endif
{
	int32_t ret = -EINVAL;
	struct optic_device *p_dev = (struct optic_device *)
				       filp->private_data;
	enum optic_errorcode errorcode;
	uint8_t *buf = &p_dev->io_buf[0];
	struct optic_exchange temp_exchange;
	struct optic_exchange *p_exchange = &temp_exchange;
	uint32_t type = _IOC_TYPE(cmd);
	uint32_t nr = _IOC_NR(cmd);
	uint32_t size = _IOC_SIZE(cmd);
	uint8_t width;
	uint8_t table_type;

	void *p_mem = NULL;
	void *p_mem_original;
	uint8_t number;
	struct optic_transfer_table_set *p_transtable_set;
	struct optic_transfer_table_get_in *p_transtable_get_in;
	struct optic_transfer_table_get_out *p_transtable_get_out;
	struct optic_measure_rssi_1490_get_in *p_measure_rssi_1490_get_in;
	struct optic_measure_rssi_1490_get_out *p_measure_rssi_1490_get_out;

   /* uint32_t dir = _IOC_DIR(cmd); */
   	if (size >= OPTIC_IO_BUF_SIZE) {
		OPTIC_DEBUG_ERR("buffer size");
		return ret;
	}

	OPTIC_COPY_FROM_USER(p_exchange, (void *)arg, sizeof(struct optic_exchange));

	if ((type == OPTIC_MAGIC) && (nr < OPTIC_MAX) &&
	    (nr == _IOC_NR(optic_function_table[nr].id))) {
		optic_ll_copy ( p_dev, optic_function_table, p_exchange, nr, buf );
	} else
	if ((type == OPTIC_GOI_MAGIC) && (nr < OPTIC_GOI_MAX) &&
	    (nr == _IOC_NR(goi_function_table[nr].id))) {
		if (nr == _IOC_NR(FIO_GOI_TABLE_SET)) {
			/* transfer parameters into kernel space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_WRITE)
				OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
						goi_function_table[nr].size_in);

			p_transtable_set = (struct optic_transfer_table_set *)
			                   buf;

			/* transfer table from user space to kernel space */
			table_type = p_transtable_set->table_type;
			errorcode = optic_temptrans_size_get ( table_type,
			                                       &width );
			if (errorcode != OPTIC_STATUS_OK)
				return ret;

			p_mem = IFXOS_MemAlloc(width *
			                       p_transtable_set->table_depth);
			if (p_mem != NULL)
				OPTIC_COPY_FROM_USER ( p_mem, p_transtable_set->p_data,
					 width * p_transtable_set->table_depth);
			p_transtable_set->p_data = p_mem;

			/* call API routine */
			if (goi_function_table[nr].p_entry1) {
				p_exchange->error =
					goi_function_table[nr].p_entry1 ( p_dev,
								p_dev->io_buf );
         		} else
         		if (goi_function_table[nr].p_entry2) {
				p_exchange->error =
					goi_function_table[nr].p_entry2 ( p_dev,
						p_dev->io_buf, p_dev->io_buf );
         		}

			/* transfer return parameters back into user space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_READ) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf,
					     goi_function_table[nr].size_out);
				p_exchange->length =
						goi_function_table[nr].size_out;
			} else {
				p_exchange->length = 0;
			}

			if (p_mem != NULL)
				IFXOS_MemFree(p_mem);

		} else
		if (nr == _IOC_NR(FIO_GOI_TABLE_GET)) {
			/* transfer parameters into kernel space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_WRITE)
				OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
						goi_function_table[nr].size_in);

			p_transtable_get_in = (struct
					       optic_transfer_table_get_in *)
					       buf;
			p_transtable_get_out = (struct
					        optic_transfer_table_get_out *)
					        buf;

			/* transfer (temporarly allocated) table from kernel
			   space to user space */
			table_type = p_transtable_get_in->table_type;
			errorcode = optic_temptrans_size_get ( table_type,
			                                       &width );
			if (errorcode != OPTIC_STATUS_OK)
				return ret;

			p_mem = IFXOS_MemAlloc(width *
			                      p_transtable_get_in->table_depth);
			p_mem_original = p_transtable_get_in->p_data;
			p_transtable_get_in->p_data = p_mem;

			/* call API routine */
			if (goi_function_table[nr].p_entry1) {
				p_exchange->error =
					goi_function_table[nr].p_entry1 ( p_dev,
								p_dev->io_buf );
         		} else
         		if (goi_function_table[nr].p_entry2) {
				p_exchange->error =
					goi_function_table[nr].p_entry2 ( p_dev,
						p_dev->io_buf, p_dev->io_buf );
         		}

			OPTIC_COPY_TO_USER ( p_mem_original, p_mem, width *
			               p_transtable_get_out->table_depth);

			/* transfer return parameters back into user space */
			if (_IOC_DIR(goi_function_table[nr].id) & _IOC_READ) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf,
					     goi_function_table[nr].size_out);
				p_exchange->length =
						goi_function_table[nr].size_out;
			} else {
				p_exchange->length = 0;
			}

			if (p_mem != NULL)
				IFXOS_MemFree(p_mem);
		} else {
			optic_ll_copy ( p_dev, goi_function_table, p_exchange,
			                nr, buf );
		}
	} else
	if ((type == OPTIC_FCSI_MAGIC) && (nr < OPTIC_FCSI_MAX) &&
	    (nr == _IOC_NR(fcsi_function_table[nr].id))) {
		optic_ll_copy ( p_dev, fcsi_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_MM_MAGIC) && (nr < OPTIC_MM_MAX) &&
	    (nr == _IOC_NR(mm_function_table[nr].id))) {
		optic_ll_copy ( p_dev, mm_function_table, p_exchange, nr, buf );
	} else
	if ((type == OPTIC_MPD_MAGIC) && (nr < OPTIC_MPD_MAX) &&
	    (nr == _IOC_NR(mpd_function_table[nr].id))) {
		optic_ll_copy ( p_dev, mpd_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_BERT_MAGIC) && (nr < OPTIC_BERT_MAX) &&
            (nr == _IOC_NR(bert_function_table[nr].id))) {
		optic_ll_copy ( p_dev, bert_function_table, p_exchange, nr,
				buf );
	} else
	if ((type == OPTIC_OMU_MAGIC) && (nr < OPTIC_OMU_MAX) &&
	    (nr == _IOC_NR(omu_function_table[nr].id))) {
		optic_ll_copy ( p_dev, omu_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_BOSA_MAGIC) && (nr < OPTIC_BOSA_MAX) &&
	    (nr == _IOC_NR(bosa_function_table[nr].id))) {
		optic_ll_copy ( p_dev, bosa_function_table, p_exchange, nr,
		                buf );
	} else
	if ((type == OPTIC_CAL_MAGIC) && (nr < OPTIC_CAL_MAX) &&
	    (nr == _IOC_NR(cal_function_table[nr].id))) {
		if (nr == _IOC_NR(FIO_CAL_MEASURE_RSSI_1490_GET)) {
			/* transfer parameters into kernel space */
			if (_IOC_DIR(cal_function_table[nr].id) & _IOC_WRITE)
				OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
						cal_function_table[nr].size_in);

			p_measure_rssi_1490_get_in = (struct
					optic_measure_rssi_1490_get_in *) buf;
			p_measure_rssi_1490_get_out = (struct
					optic_measure_rssi_1490_get_out *) buf;

			number = p_measure_rssi_1490_get_in->number;
			p_mem_original = p_measure_rssi_1490_get_in->p_data;

			if (p_mem_original != NULL)
				p_mem = IFXOS_MemAlloc( sizeof(uint16_t) *
							number);
			else
				p_mem = NULL;
			/* the samples a sweep did not take (refused, timed out, stopped early) read back as 0, never as old
			 * kernel memory */
			if (p_mem != NULL)
				memset ( p_mem, 0, sizeof(uint16_t) * number );

			p_measure_rssi_1490_get_in->p_data = p_mem;

			/* call API routine */
			if (cal_function_table[nr].p_entry1) {
				p_exchange->error =
					cal_function_table[nr].p_entry1 ( p_dev,
								p_dev->io_buf );
         		} else
         		if (cal_function_table[nr].p_entry2) {
				p_exchange->error =
					cal_function_table[nr].p_entry2 ( p_dev,
						p_dev->io_buf, p_dev->io_buf );
         		}

			if ((p_mem != NULL) && (p_mem_original != NULL))
				OPTIC_COPY_TO_USER ( p_mem_original, p_mem,
					       sizeof(uint16_t) * number);

			/* transfer return parameters back into user space */
			if (_IOC_DIR(cal_function_table[nr].id) & _IOC_READ) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf,
					     cal_function_table[nr].size_out);
				p_exchange->length =
						cal_function_table[nr].size_out;
			} else {
				p_exchange->length = 0;
			}


			if (p_mem != NULL)
				IFXOS_MemFree(p_mem);

		} else {
			optic_ll_copy ( p_dev, cal_function_table, p_exchange,
			                nr, buf );
		}
	} else
	if ((type == OPTIC_DCDC_APD_MAGIC) && (nr < OPTIC_DCDC_APD_MAX) &&
	    (nr == _IOC_NR(dcdc_apd_function_table[nr].id))) {
		optic_ll_copy ( p_dev, dcdc_apd_function_table, p_exchange, nr,
				buf );
	} else
	if ((type == OPTIC_LDO_MAGIC) && (nr < OPTIC_LDO_MAX) &&
	    (nr == _IOC_NR(ldo_function_table[nr].id))) {
		optic_ll_copy ( p_dev, ldo_function_table, p_exchange, nr,
				buf );
	} else
	if ((type == OPTIC_EVENT_MAGIC) && (nr < OPTIC_EVENT_MAX) &&
	    (nr > _IOC_NR(FIO_OPTIC_EVENT_GET)) &&
	    (nr == _IOC_NR(event_function_table[nr].id))) {
		optic_ll_copy ( p_dev, event_function_table, p_exchange, nr,
				buf );
	} else
#ifdef INCLUDE_CLI_SUPPORT
	if ((type == _IOC_TYPE(FIO_OPTIC_CLI)) &&
	    (nr == _IOC_NR(FIO_OPTIC_CLI))) {
		if (p_exchange->length<(OPTIC_IO_BUF_SIZE-1)) {
			OPTIC_COPY_FROM_USER(buf, p_exchange->p_data,
							p_exchange->length + 1);
			buf[p_exchange->length + 1] = 0;
			size = optic_cli ( p_dev, buf );

			if (size >= 0 && size<(OPTIC_IO_BUF_SIZE-1)) {
				OPTIC_COPY_TO_USER(p_exchange->p_data, buf, size + 1);
				p_exchange->length = size + 1;
				p_exchange->error = 0;
			} else {
				p_exchange->length = 0;
				p_exchange->error = -1;
			}
		} else {
			p_exchange->length = 0;
			p_exchange->error = -1;
		}
	} else
#else
#  warning CLI support not enabled
#endif
	if ((type == _IOC_TYPE(FIO_OPTIC_EVENT_FIFO)) &&
	    (nr == _IOC_NR(FIO_OPTIC_EVENT_FIFO))) {
		uint32_t len = 0;
		if (optic_fifo_read ( &p_dev->fifo_nfc, buf, &len )
		    == OPTIC_STATUS_OK) {
			OPTIC_COPY_TO_USER ( p_exchange->p_data, buf, len );
			p_exchange->length = len;
			p_exchange->error = 0;
		} else {
			p_exchange->length = 0;
			p_exchange->error = -1;
		}
	} else
	if ((type == _IOC_TYPE(FIO_OPTIC_EVENT_SET)) &&
	    (nr == _IOC_NR(FIO_OPTIC_EVENT_SET))) {
		enum optic_activation *p_data = (enum optic_activation *) &buf[0];
		OPTIC_COPY_FROM_USER ( buf, p_exchange->p_data,
		                 sizeof(enum optic_activation) );
		if (p_exchange->length == sizeof(enum optic_activation)) {
			p_dev->fifo_nfc.enable = (*p_data == OPTIC_ENABLE) ?
								true : false;
		} else {
			return ret;
		}
	} else
	if ((type == _IOC_TYPE(FIO_OPTIC_EVENT_GET)) &&
	    (nr == _IOC_NR(FIO_OPTIC_EVENT_GET))) {
		enum optic_activation *p_data = (enum optic_activation *)&buf[0];
		*p_data = (p_dev->fifo_nfc.enable == true) ?
						OPTIC_ENABLE : OPTIC_DISABLE;
		OPTIC_COPY_TO_USER ( p_exchange->p_data, p_data,
		               sizeof(enum optic_activation) );
		p_exchange->length = sizeof(enum optic_activation);
		p_exchange->error = 0;
	} else {
		return ret;
	}

	OPTIC_COPY_TO_USER((void *)arg, p_exchange, sizeof(struct optic_exchange));
	return 0;
}

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the version information from the driver.

   \param buf destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_version_get ( struct seq_file *s )
{
	seq_printf(s, "%s" OPTIC_CRLF, &optic_whatversion[4]);
	seq_printf(s, "Compiled for Linux kernel %s" OPTIC_CRLF, UTS_RELEASE);
	seq_printf(s, "ONU Device Type, %s" OPTIC_CRLF,
		   optic_chip_name[optic_ll_status_part_type_get()]);
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the Temperature Table details from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_temptable_get ( struct seq_file *s )
{
	int i, temp;
	struct optic_control *p_ctrl;
	int16_t bias_high[3], mod_high[3], vapd_high,
	        ith_high, se_high, rx1490_high;
	uint16_t bias_low[3], mod_low[3], vapd_low,
	         ith_low, se_low, rx1490_low;
	struct optic_table_temperature_corr *tab;
	uint8_t *quality;
	uint8_t j;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
		*/
		p_ctrl = &optic_ctrl[i];
		if (p_ctrl->table_temperature_corr == NULL)
			continue;

		tab = p_ctrl->table_temperature_corr;

		/**
		300K:  Ibias,Imod,age (qual) ref:   1.00  1.00  12345  (1)
		       Ibias,Imod,age (qual) -3dB:  1.00  1.00  12345  (1)
		       Ibias,Imod,age (qual) +3dB:  1.00  1.00  12345  (1)
		       Vapd (qual):
		300K: Ibias/Imod[ref|-3dB|-6dB]:  11.00/11.00  11.00/11.00  11.00/11.00 (3)
		      Vapd, MPDresp_corr, age:    10.00 (1)     1.123 (2)   90000:11 (3)
		*/


		for (temp=p_ctrl->config.range.tabletemp_extcorr_min;
		     temp<=p_ctrl->config.range.tabletemp_extcorr_max; temp++) {
			i = temp - p_ctrl->config.range.tabletemp_extcorr_min;
			quality = p_ctrl->table_temperature_corr[i].quality;

			for (j=0; j<3; j++) {
				optic_float2int ( tab[i].ibiasimod.ibias[j],
		                	  	  OPTIC_FLOAT2INTSHIFT_CURRENT,
						  100, &(bias_high[j]),
						  &(bias_low[j]) );

				optic_float2int ( tab[i].ibiasimod.imod[j],
		                	  	  OPTIC_FLOAT2INTSHIFT_CURRENT,
						  100, &(mod_high[j]),
						  &(mod_low[j]) );
			}

			optic_float2int ( tab[i].laserref.ith,
					  OPTIC_FLOAT2INTSHIFT_CURRENT,
					  100, &ith_high, &ith_low );

			optic_float2int ( tab[i].laserref.se,
					  OPTIC_FLOAT2INTSHIFT_SLOPEEFFICIENCY,
					  100, &se_high, &se_low );

			optic_float2int ( tab[i].vapd.vref,
					  OPTIC_FLOAT2INTSHIFT_VOLTAGE,
					  100, &vapd_high, &vapd_low );

			optic_float2int ( tab[i].factor[OPTIC_CFACTOR_RX1490_751].
					  corr_factor,
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &rx1490_high, &rx1490_low );

			seq_printf(s, "%03dK: Ibias/Imod [normal|low|v.low]:  %2d.%02d/%2d.%02d   %2d.%02d/%2d.%02d   %2d.%02d/%2d.%02d (%d)%s",
					temp, bias_high[0], bias_low[0],
					mod_high[0], mod_low[0],
					bias_high[1], bias_low[1],
					mod_high[1], mod_low[1],
					bias_high[2], bias_low[2],
					mod_high[2], mod_low[2],
					quality[OPTIC_TABLETYPE_IBIASIMOD-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					OPTIC_CRLF);

			if (p_ctrl->config.dcdc_apd.enable == 1) {
				seq_printf(s, "      Vapd/sat, Ith/SE, age:          %2d.%02d/%d (%1d) %2d.%02d/%3d.%02d (%1d)   %4d:%02d:%02d%s",
					vapd_high, vapd_low,
					tab[i].vapd.sat,
					quality[OPTIC_TABLETYPE_VAPD-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					ith_high, ith_low,
					se_high, se_low,
					quality[OPTIC_TABLETYPE_LASERREF-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					tab[i].laserref.age / 3600,
					(tab[i].laserref.age / 60) % 60,
					tab[i].laserref.age % 60,
					OPTIC_CRLF);
			} else {
				seq_printf(s, "      Vapd/sat, Ith/SE, age:         not available  %2d.%02d/%3d.%02d (%1d)   %4d:%02d:%02d%s",
					ith_high, ith_low,
					se_high, se_low,
					quality[OPTIC_TABLETYPE_LASERREF-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					tab[i].laserref.age / 3600,
					(tab[i].laserref.age / 60) % 60,
					tab[i].laserref.age % 60,
					OPTIC_CRLF);
			}

			seq_printf(s, "      RX1490 factor:                   %1d.%03d (%1d)%s",
					rx1490_high, rx1490_low,
					quality[OPTIC_TABLETYPE_RSSI1490-
						OPTIC_TABLETYPE_TEMP_CORR_MIN],
					OPTIC_CRLF);

		}

	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the Temperature Translation Table from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_temptrans_get ( struct seq_file *s )
{
	int i, temp;
	struct optic_control *p_ctrl;
	struct optic_temptrans *trans;
	uint8_t *quality;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
		*/
		p_ctrl = &optic_ctrl[i];
		if (p_ctrl->table_temperature_nom == NULL)
			continue;

		/**
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		300K -> 300K (1)   301K -> 302K (2)   302K -> 302K (3)   303K -> 303K (4)
		*/

		for (temp=p_ctrl->config.range.tabletemp_extnom_min;
		     temp<=p_ctrl->config.range.tabletemp_extnom_max; temp++) {
			i = temp - p_ctrl->config.range.tabletemp_extnom_min;
			quality = p_ctrl->table_temperature_nom[i].quality;
			trans = &(p_ctrl->table_temperature_nom[i].temptrans);


			seq_printf(s, "%03dK -> %03dK (%1d)   ", temp,
			           trans->temp_corr,
			           quality[OPTIC_TABLETYPE_TEMPTRANS-
			            	   OPTIC_TABLETYPE_TEMP_NOM_MIN]);
			if (((i+1) % 4) == 0)
				seq_printf(s, OPTIC_CRLF);
		}
		if (((i + 1) % 4) != 0)
			seq_printf(s, OPTIC_CRLF);
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the gain settings details from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_gainsettings_get ( struct seq_file *s )
{
	int i;
	struct optic_control *p_ctrl;
	int16_t factor_high, corr_high;
	uint16_t factor_low, corr_low;
	struct optic_measurement *measure;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
*/
		p_ctrl = &optic_ctrl[i];
		measure = &(p_ctrl->calibrate.measurement);

		seq_printf(s,    "gain selector   gain factor   offset   gain correction ");
		/*                     1              0,25        133        1234,993         */
		for (i=0; i<OPTIC_GAIN_SELECTOR_MAX; i++) {

			optic_float2int ( measure->gain[i].factor,
					  OPTIC_FLOAT2INTSHIFT_GAINFACTOR,
					  100, &factor_high, &factor_low );

			optic_float2int ( measure->gain[i].correction,
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &corr_high, &corr_low  );

			seq_printf(s, "     %d             %2d.%02d      %5d        %2d.%03d ",
				i, factor_high, factor_low,
				measure->gain[i].offset,
				corr_high,corr_low);
		}
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the gain settings details from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_monitor_get ( struct seq_file *s )
{
	int i, j;
	struct optic_control *p_ctrl;
	struct optic_config_monitor *mon;
	struct optic_config_debug *dbg;
	uint16_t cfr;
	int16_t hi[4];
	uint16_t lo[4];
	char mark[OPTIC_POWERLEVEL_MAX];
	char manual;
	uint8_t sel;

	/* 7.5.1's MPD reference current table, the names optic_proc_monitor_get
	   prints; the setter accepts only indices 2 and 3. */
	static const char * const cal_current_name[4] = {
		" off ", " open", "100uA", " 1mA "
	};

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		p_ctrl = &optic_ctrl[i];
		mon = &p_ctrl->config.monitor;
		dbg = &p_ctrl->config.debug;

		manual = (p_ctrl->config.debug_mode != 0) ? '*' : ' ';
		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			mark[j] = (manual == ' ' &&
				   (int) p_ctrl->calibrate.powerlevel == j) ?
				  '*' : ' ';

		seq_printf(s, " power level:          %4d/%4duW %c %4d/%4duW %c %4d/%4duW %c    manual %c%s",
			p_ctrl->config.bosa.p0[0], p_ctrl->config.bosa.p1[0], mark[0],
			p_ctrl->config.bosa.p0[1], p_ctrl->config.bosa.p1[1], mark[1],
			p_ctrl->config.bosa.p0[2], p_ctrl->config.bosa.p1[2], mark[2],
			manual, OPTIC_CRLF);

		/* the three per-level columns, then the debug shadow */
		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++) {
			sel = mon->tia_gain_selector[j];
			cfr = 0;
			(void) optic_tiagain_to_cfratio (
				(uint8_t) ((p_ctrl->config.fcsi.gvs >> (4 * sel)) & 0xf),
				&cfr );
			optic_float2int ( cfr, 11, 10, &(hi[j]), &(lo[j]) );
		}
		if (dbg->tia_gain_selector == 0xff) {
			seq_printf(s, " tia gain sel (0x%04X):   %1d (%2d.%1d)      %1d (%2d.%1d)      %1d (%2d.%1d)        inval%s",
				p_ctrl->config.fcsi.gvs,
				mon->tia_gain_selector[0], hi[0], lo[0],
				mon->tia_gain_selector[1], hi[1], lo[1],
				mon->tia_gain_selector[2], hi[2], lo[2],
				OPTIC_CRLF);
		} else {
			sel = dbg->tia_gain_selector;
			cfr = 0;
			(void) optic_tiagain_to_cfratio (
				(uint8_t) ((p_ctrl->config.fcsi.gvs >> (4 * sel)) & 0xf),
				&cfr );
			optic_float2int ( cfr, 11, 10, &(hi[3]), &(lo[3]) );
			seq_printf(s, " tia gain sel (0x%04X):   %1d (%2d.%1d)      %1d (%2d.%1d)      %1d (%2d.%1d)      %1d (%2d.%1d)%s",
				p_ctrl->config.fcsi.gvs,
				mon->tia_gain_selector[0], hi[0], lo[0],
				mon->tia_gain_selector[1], hi[1], lo[1],
				mon->tia_gain_selector[2], hi[2], lo[2],
				dbg->tia_gain_selector, hi[3], lo[3],
				OPTIC_CRLF);
		}

#define CAL_CUR_NAME(v) (cal_current_name[(unsigned)(v) & 3])
		seq_printf(s, " MPD reference current:  %s (%1d)     %s (%1d)     %s (%1d)     %s (%1d)%s",
			CAL_CUR_NAME(mon->cal_current[0]), mon->cal_current[0],
			CAL_CUR_NAME(mon->cal_current[1]), mon->cal_current[1],
			CAL_CUR_NAME(mon->cal_current[2]), mon->cal_current[2],
			CAL_CUR_NAME(dbg->cal_current), dbg->cal_current,
			OPTIC_CRLF);
#undef CAL_CUR_NAME

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.gain_correct_p0[j],
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_gain_correct_p0,
				  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
				  1000, &(hi[3]), &(lo[3]) );
		seq_printf(s, " gain correct factor P0:   %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.gain_correct_p1[j],
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_gain_correct_p1,
				  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
				  1000, &(hi[3]), &(lo[3]) );
		seq_printf(s, " gain correct factor P1:   %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( mon->scalefactor_mod[j],
					  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
					  1000, &(hi[j]), &(lo[j]) );
		optic_float2int ( dbg->scalefactor_mod,
				  OPTIC_FLOAT2INTSHIFT_CORRFACTOR,
				  1000, &(hi[3]), &(lo[3]) );
		seq_printf(s, " scale factor Imod:        %1d.%03d         %1d.%03d         %1d.%03d         %1d.%03d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		seq_printf(s, " P0 MPD current ref.:       %4d          %4d          %4d          %4d%s",
			mon->dcal_ref_p0[0], mon->dcal_ref_p0[1],
			mon->dcal_ref_p0[2], dbg->dcal_ref_p0, OPTIC_CRLF);
		seq_printf(s, " P1 MPD current ref.:       %4d          %4d          %4d          %4d%s",
			mon->dcal_ref_p1[0], mon->dcal_ref_p1[1],
			mon->dcal_ref_p1[2], dbg->dcal_ref_p1, OPTIC_CRLF);
		seq_printf(s, " P0 MPD target ref.:        %4d          %4d          %4d          %4d%s",
			mon->dref_p0[0], mon->dref_p0[1],
			mon->dref_p0[2], dbg->dref_p0, OPTIC_CRLF);
		seq_printf(s, " P1 MPD target ref.:        %4d          %4d          %4d          %4d%s",
			mon->dref_p1[0], mon->dref_p1[1],
			mon->dref_p1[2], dbg->dref_p1, OPTIC_CRLF);

		seq_printf(s, " MPD offset c/f:           %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d%s",
			p_ctrl->calibrate.dac_offset_tia_c[0],
			p_ctrl->calibrate.dac_offset_tia_f[0],
			p_ctrl->calibrate.dac_offset_tia_c[1],
			p_ctrl->calibrate.dac_offset_tia_f[1],
			p_ctrl->calibrate.dac_offset_tia_c[2],
			p_ctrl->calibrate.dac_offset_tia_f[2],
			p_ctrl->calibrate.dbg_dac_offset_tia_c,
			p_ctrl->calibrate.dbg_dac_offset_tia_f, OPTIC_CRLF);
		seq_printf(s, " P0 delta offset c/f:      %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d%s",
			p_ctrl->calibrate.dac_offset_delta_p0_c[0],
			p_ctrl->calibrate.dac_offset_delta_p0_f[0],
			p_ctrl->calibrate.dac_offset_delta_p0_c[1],
			p_ctrl->calibrate.dac_offset_delta_p0_f[1],
			p_ctrl->calibrate.dac_offset_delta_p0_c[2],
			p_ctrl->calibrate.dac_offset_delta_p0_f[2],
			p_ctrl->calibrate.dbg_dac_offset_delta_p0_c,
			p_ctrl->calibrate.dbg_dac_offset_delta_p0_f, OPTIC_CRLF);
		seq_printf(s, " P1 delta offset c/f:      %3d/%-4d      %3d/%-4d      %3d/%-4d      %3d/%-4d%s",
			p_ctrl->calibrate.dac_offset_delta_p1_c[0],
			p_ctrl->calibrate.dac_offset_delta_p1_f[0],
			p_ctrl->calibrate.dac_offset_delta_p1_c[1],
			p_ctrl->calibrate.dac_offset_delta_p1_f[1],
			p_ctrl->calibrate.dac_offset_delta_p1_c[2],
			p_ctrl->calibrate.dac_offset_delta_p1_f[2],
			p_ctrl->calibrate.dbg_dac_offset_delta_p1_c,
			p_ctrl->calibrate.dbg_dac_offset_delta_p1_f, OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->coarse_fine_ratio_mpd[j], 9,
					  100, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->dbg_coarse_fine_ratio_mpd, 9,
				  100, &(hi[3]), &(lo[3]) );
		seq_printf(s, " MPD coarse/fine ratio:    %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.ratio_p0[j], 9,
					  100, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_ratio_p0, 9,
				  100, &(hi[3]), &(lo[3]) );
		seq_printf(s, " P0 coarse/fine ratio:     %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);

		for (j = 0; j < OPTIC_POWERLEVEL_MAX; j++)
			optic_float2int ( p_ctrl->calibrate.ratio_p1[j], 9,
					  100, &(hi[j]), &(lo[j]) );
		optic_float2int ( p_ctrl->calibrate.dbg_ratio_p1, 9,
				  100, &(hi[3]), &(lo[3]) );
		seq_printf(s, " P1 coarse/fine ratio:     %3d.%02d        %3d.%02d        %3d.%02d        %3d.%02d%s",
			hi[0], lo[0], hi[1], lo[1], hi[2], lo[2], hi[3], lo[3],
			OPTIC_CRLF);
	}

}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the Temperature Translation Table from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_temperatures_get ( struct seq_file *s )
{
	uint8_t i;
	struct optic_control *p_ctrl;
	struct optic_state *stat;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		/*
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);
		*/
		p_ctrl = &optic_ctrl[i];
		stat = &p_ctrl->state;

		/**
		jiffies temp_int temp_ext
		*/

		/* exactly one pass over the history, oldest first: the same lines in the same order as 7.5.1 prints for
		 * every index that lets its walk end (1..32) */
		{
			const uint8_t start = stat->index_temperature % OPTIC_TEMPERATURE_HISTORY_DEPTH;
			uint8_t n;

			for (n = 0; n < OPTIC_TEMPERATURE_HISTORY_DEPTH; n++) {
				const uint8_t k = (uint8_t)((start + n) % OPTIC_TEMPERATURE_HISTORY_DEPTH);

				if (stat->temperatures[k].timestamp != 0) {
					seq_printf(s, "[ %u, %d, %d ]," OPTIC_CRLF,
						stat->temperatures[k].timestamp,
						stat->temperatures[k].temp_int,
						stat->temperatures[k].temp_ext);
				}
			}
		}
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the status information from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void optic_proc_status_get ( struct seq_file *s )
{
	int i, k;
	struct optic_device *p_dev;

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		seq_printf(s, "OPTIC[%d]" OPTIC_CRLF, i);

		seq_printf(s, "OPTIC FIFO enable = %d" OPTIC_CRLF,
		           optic_ctrl[i].fifo_worker.enable);
		seq_printf(s, "OPTIC FIFO avail = %d" OPTIC_CRLF,
			IFX_Var_Fifo_getCount(&optic_ctrl[i].fifo_worker.data));
		seq_printf(s, "OPTIC FIFO lost = %d" OPTIC_CRLF,
			   optic_ctrl[i].fifo_worker.lost);
		if (IFXOS_MutexGet(&optic_ctrl[i].list_lock) == IFX_SUCCESS) {
			p_dev = optic_ctrl[i].p_dev_head;
			k = 0;
			while (p_dev) {
				seq_printf(s, "Device[%d][%d]" OPTIC_CRLF,
				           i, k);
				seq_printf(s, "NFC FIFO enable = %d" OPTIC_CRLF,
					   p_dev->fifo_nfc.enable);
				seq_printf(s, "NFC FIFO avail = %d" OPTIC_CRLF,
				  IFX_Var_Fifo_getCount(&p_dev->fifo_nfc.data));
				seq_printf(s, "NFC FIFO lost = %d" OPTIC_CRLF,
					   p_dev->fifo_nfc.lost);
				p_dev = p_dev->p_next;
				k++;
			}
			IFXOS_MutexRelease(&optic_ctrl[i].list_lock);
		}
	}
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
STATIC void optic_proc_rx_events_get ( struct seq_file *s )
{
	static const char *const name[OPTIC_RXEV_N] = { "dsm_reset", "itemp_range", "apd_off",
		"apd_on", "intrx_lol", "lol_recheck" };
	struct optic_rx_event_data d;
	unsigned int k, i, n, sq;

	seq_printf(s, "clock=monotonic now_ms=%llu" OPTIC_CRLF,
		   (unsigned long long)div_u64(ktime_get_ns(), NSEC_PER_MSEC));
	for (k = 0; k < OPTIC_RXEV_N; k++) {
		const bool hex = k == OPTIC_RXEV_INTRX_LOL || k == OPTIC_RXEV_LOL_RECHECK;

		do {
			sq = read_seqcount_begin(&optic_rx_events[k].seq);
			d = optic_rx_events[k].d;
		} while (read_seqcount_retry(&optic_rx_events[k].seq, sq));
		seq_printf(s, "kind=%s count=%u last_ms=%llu", name[k], d.count,
			   d.count ? (unsigned long long)div_u64(d.ring_ns[(d.count - 1) % OPTIC_RXEV_RING],
								 NSEC_PER_MSEC) : 0ULL);
		switch (k) {
		case OPTIC_RXEV_DSM_RESET:
			seq_printf(s, " dsm=%d low=%d high=%d checks=%u", d.val[0], d.val[1], d.val[2], d.checks);
			if (d.seen)
				seq_printf(s, " dsm_min=%d dsm_max=%d", d.min, d.max);
			else
				seq_puts(s, " dsm_min=none dsm_max=none");
			break;
		case OPTIC_RXEV_ITEMP_RANGE:
			seq_printf(s, " rc=%d temp_int=%d min=%d max=%d", d.val[0], d.val[1], d.val[2], d.val[3]);
			break;
		case OPTIC_RXEV_APD_OFF:
		case OPTIC_RXEV_APD_ON:
			seq_printf(s, " temp_int=%d", d.val[0]);
			break;
		case OPTIC_RXEV_INTRX_LOL:
			seq_printf(s, " irncr=0x%08x latched=%u", (uint32_t)d.val[0],
				   optic_ctrl[0].state.interrupts.rx_lock_lost ? 1 : 0);
			break;
		default:
			seq_printf(s, " irncr=0x%08x", (uint32_t)d.val[0]);
			break;
		}
		seq_puts(s, " recent=");
		n = d.count < OPTIC_RXEV_RING ? d.count : OPTIC_RXEV_RING;
		if (!n)
			seq_puts(s, "none");
		for (i = 0; i < n; i++) {
			unsigned int slot = (d.count - 1 - i) % OPTIC_RXEV_RING;

			unsigned long long ms = div_u64(d.ring_ns[slot], NSEC_PER_MSEC);

			if (hex)
				seq_printf(s, "%s%llu:0x%x", i ? "," : "", ms, (uint32_t)d.ring_val[slot]);
			else
				seq_printf(s, "%s%llu:%d", i ? "," : "", ms, d.ring_val[slot]);
		}
		seq_puts(s, OPTIC_CRLF);
	}
}

typedef void (*optic_dump) (struct seq_file *s);

STATIC int optic_proc_show ( struct seq_file *s, void *p )
{
	optic_dump dump = s->private;

	if (dump != NULL)
		dump(s);

	return 0;
}

STATIC __attribute__((__noipa__)) int optic_proc_open ( struct inode *inode, struct file *file )	/* noipa: gpon cpu0 island */
{
	return single_open ( file, optic_proc_show, pde_data(inode) );
}

struct proc_entry
{
	const char *name;
	void *callback;
	struct proc_ops ops;
};

static struct proc_entry proc_entries[] =
{
	{ "version", optic_proc_version_get},
	{ "temptable", optic_proc_temptable_get},
	{ "temptrans", optic_proc_temptrans_get},
	{ "gainset", optic_proc_gainsettings_get},
	{ "monitor", optic_proc_monitor_get},
	{ "temperatures", optic_proc_temperatures_get},
	{ "status", optic_proc_status_get},
	{ "rx_events", optic_proc_rx_events_get},
};
#define optic_permission (S_IFREG | S_IRUGO)


STATIC int optic_proc_open_island ( struct inode *inode, struct file *file )
{
	int r = gpon_island_enter ( "optic proc open" );

	return r ? r : optic_proc_open ( inode, file );
}

STATIC ssize_t optic_proc_read_island ( struct file *file, char __user *buf, size_t size, loff_t *ppos )
{
	int r = gpon_island_enter ( "optic proc read" );

	return r ? r : seq_read ( file, buf, size, ppos );
}

STATIC loff_t optic_proc_lseek_island ( struct file *file, loff_t offset, int whence )
{
	int r = gpon_island_enter ( "optic proc lseek" );

	return r ? r : seq_lseek ( file, offset, whence );
}

STATIC void optic_proc_entrycreate ( struct proc_dir_entry *parent_node,
				     struct proc_entry *proc_entry)
{
	memset(&proc_entry->ops, 0, sizeof(struct proc_ops));
	proc_entry->ops.proc_open    = optic_proc_open_island;
	proc_entry->ops.proc_read    = optic_proc_read_island;
	proc_entry->ops.proc_lseek   = optic_proc_lseek_island;
	proc_entry->ops.proc_release = single_release;

	proc_create_data ( proc_entry->name, optic_permission, parent_node,
			   &proc_entry->ops, proc_entry->callback);
}


/**
   Initialize and install the proc entry

   \return
   -1 or 0 on success

   \remarks
   Called by the kernel.
*/
STATIC int optic_proc_install ( void )
{
	struct proc_dir_entry *driver_proc_node;
	int i;

	driver_proc_node = proc_mkdir("driver/" GPON_OPTIC_NAME, NULL);
	if (driver_proc_node == NULL) {
		OPTIC_DEBUG_ERR("cannot create proc entry");
		return -1;
	}

	for(i=0; i<sizeof(proc_entries)/sizeof(proc_entries[0]);i++) {
		optic_proc_entrycreate ( driver_proc_node, &proc_entries[i] );
	}

	return 0;
}
#endif

STATIC irqreturn_t optic_isr_pma_rx ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
	optic_ll_int_bosa_handle ( OPTIC_IRQ_TYPE_INTRX ,
			           p_ctrl->calibrate.thresh_codeword_los,
			           p_ctrl->calibrate.thresh_codeword_ovl,
			           &(p_ctrl->state.interrupts) );

	return IRQ_HANDLED;
}

STATIC irqreturn_t optic_isr_pma_tx ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
	struct optic_interrupts *live = &(p_ctrl->state.interrupts);
	struct optic_interrupts s;

	memset ( &s, 0x00, sizeof(struct optic_interrupts) );

	optic_ll_int_bosa_handle ( OPTIC_IRQ_TYPE_INTTX ,
			           p_ctrl->calibrate.thresh_codeword_los,
			           p_ctrl->calibrate.thresh_codeword_ovl,
			           &s );

	if (s.tx_bias_limit != live->tx_bias_limit)
		optic_alarm ( p_ctrl, OPTIC_ALARM_BIAS_OVERLOAD,
			      s.tx_bias_limit ? 1 : 0 );
	live->tx_bias_limit = s.tx_bias_limit;

	if ((s.tx_p0_interburst_alarm != live->tx_p0_interburst_alarm) &&
	    (s.tx_p0_interburst_alarm == true))
		optic_alarm ( p_ctrl, OPTIC_ALARM_ROGUE_ONT_P0, 1 );
	live->tx_p0_interburst_alarm = s.tx_p0_interburst_alarm;

	if ((s.tx_p0_intraburst_alarm != live->tx_p0_intraburst_alarm) &&
	    (s.tx_p0_intraburst_alarm == true))
		optic_alarm ( p_ctrl, OPTIC_ALARM_TX_P0_INTRA, 1 );
	live->tx_p0_intraburst_alarm = s.tx_p0_intraburst_alarm;

	if (((s.tx_mod_limit   != live->tx_mod_limit)   && (s.tx_mod_limit   == true)) ||
	    ((s.tx_overcurrent != live->tx_overcurrent) && (s.tx_overcurrent == true))) {
		if (p_ctrl->tx_fault_pin != OPTIC_PIN_UNUSED) {
			uint32_t txf_msg = 1;

			(void) optic_fifo_write ( &(p_ctrl->event_worker),
						  &(p_ctrl->fifo_worker),
						  OPTIC_FIFO_TX_FAULT,
						  (void *) &txf_msg,
						  sizeof(txf_msg) );
		}
	}

	live->tx_mod_limit   = s.tx_mod_limit;
	live->tx_overcurrent = s.tx_overcurrent;

	return IRQ_HANDLED;
}

STATIC irqreturn_t optic_isr_tx_disable ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;
	uint32_t level;

	(void) irq;

	if (p_ctrl->tx_disable_pin == OPTIC_PIN_UNUSED)
		return IRQ_HANDLED;

	level = (uint32_t) optic_gpio_get ( p_ctrl->tx_disable_pin );

	(void) optic_fifo_write ( &(p_ctrl->event_worker),
				  &(p_ctrl->fifo_worker),
				  OPTIC_FIFO_TX_DISABLE,
				  (void *) &level, sizeof(level) );

	return IRQ_HANDLED;
}

/* register (enable == 1) or free the TX_DISABLE interrupt: 0, or the error of a request that failed (already logged) */
int optic_irq_tx_disable_init ( const uint8_t irq, const int enable )
{
	int ret;

	if (enable != 1) {
		free_irq ( irq, &optic_ctrl[0] );
		return 0;
	}

	ret = request_threaded_irq ( irq, optic_isr_tx_disable, NULL, 3,
				     "gpio_tx_disable", &optic_ctrl[0] );
	if (ret != 0)
		printk ( KERN_ERR "[optic] Failed to request IRQ %d\n", irq );
	return ret;
}

STATIC irqreturn_t optic_isr_gpio_sd ( int irq, void *ctrl )
{
	struct optic_control *p_ctrl = (struct optic_control *) ctrl;

	if (p_ctrl->config.omu.signal_detect_avail != 0) {
		optic_ll_int_omu_handle ( OPTIC_IRQ_TYPE_GPIO_SD ,
				          p_ctrl->config.omu.signal_detect_port,
				          &(p_ctrl->state.interrupts) );
	}

	return IRQ_HANDLED;
}

void optic_irq_omu_init ( const uint8_t signal_detect_irq )
{
	uint8_t i;

	for (i=0; i<ARRAY_SIZE(optic_irq_tbl_omu); i++) {
		if (optic_irq_tbl_omu[i].irq_hndl == optic_isr_gpio_sd) {
			optic_irq_tbl_omu[i].irq_num = signal_detect_irq;
			break;
		}
	}
}

void optic_enable_irq (uint32_t irq)
{
	enable_irq (irq);
}

void optic_disable_irq (uint32_t irq)
{
	disable_irq (irq);
}

void optic_irq_set ( enum optic_manage_mode mode,
                     enum optic_activation act )
{
	int result = -1;
	uint8_t i, max;
	static enum optic_activation act_old = OPTIC_DISABLE;
	struct optic_irq_table *optic_irq_tbl;

	/* 6.12: request_irq() needs the ICU-mapped Linux virq, not the raw
	 * Falcon hwirq. Map the BOSA PMA hwirqs (pma_rx 57 / pma_tx 56) through
	 * the "lantiq,icu" irqdomain once, overwriting irq_num with the virq.
	 * Same technique as the onu driver onu_irq_mask_set(). */
	{
		static bool pma_mapped;

		if (!pma_mapped) {
			struct device_node *np = of_find_compatible_node(
					NULL, NULL, "lantiq,icu");
			struct irq_domain *dom = np ? irq_find_host(np) : NULL;
			unsigned int v, k;

			for (k = 0; k < ARRAY_SIZE(optic_irq_tbl_bosa); k++) {
				v = dom ? irq_create_mapping(dom,
					optic_irq_tbl_bosa[k].irq_num) : 0;
				if (v)
					optic_irq_tbl_bosa[k].irq_num = v;
			}
			of_node_put(np);
			pma_mapped = true;
		}
	}

	if (act_old == act)
		return;

	switch (mode) {
	case OPTIC_OMU:
		optic_irq_tbl = optic_irq_tbl_omu;
		max = ARRAY_SIZE(optic_irq_tbl_omu);
		break;
	case OPTIC_BOSA:
	case OPTIC_BOSA_2:
		optic_irq_tbl = optic_irq_tbl_bosa;
		max = ARRAY_SIZE(optic_irq_tbl_bosa);
		break;
	default:
		return;
	}

	if (act == OPTIC_ENABLE) {
		for (i=0; i<max; i++) {
			result = request_irq ( optic_irq_tbl[i].irq_num,
					       optic_irq_tbl[i].irq_hndl,
					       optic_irq_tbl[i].irq_flag | IRQF_NOBALANCING,
					       optic_irq_tbl[i].irq_name,
					       &optic_ctrl[0]);

			if (result)
				printk(KERN_ERR DEBUG_PREFIX
					" Failed to request %s IRQ %d\n",
					optic_irq_tbl[i].irq_name,
					optic_irq_tbl[i].irq_num);
		}
	} else {
		for (i=0; i<max; i++)
			free_irq ( optic_irq_tbl[i].irq_num, &optic_ctrl[0] );
	}

	act_old = act;
	return;
}


void optic_udelay ( uint32_t u_sec )
{
	udelay(u_sec);
}

/** Timer Handler

   \param timer Indicates the timer index
*/
STATIC void optic_ota_recal_work_fn ( struct work_struct *work )
{
	(void) work;

	(void) optic_mpd_ota_calibration ( &optic_ctrl[0] );
}

STATIC enum hrtimer_restart optic_timer_handler(struct hrtimer *t)
{
	struct optic_control *ctrl = &optic_ctrl[0];
	unsigned long timer_no = t - optic_timer;

	if (timer_no == OPTIC_TIMER_ID_MEASURE)
		optic_timer_measure (ctrl);
	if (timer_no == OPTIC_TIMER_ID_APD_ADAPT)
		optic_timer_dcdc_apd_adapt (ctrl);
	if (timer_no == OPTIC_TIMER_ID_OTA_RECAL && optic_ota_recal_wq != NULL)
		queue_work_on (GPON_ISLAND_CPU, optic_ota_recal_wq, &optic_ota_recal_work);	/* gpon cpu0 island */
	return HRTIMER_NORESTART;
}

static __always_inline ktime_t optic_timer_expiry(uint32_t timeout)
{
	uint32_t q = timeout * HZ / 1000;
	u64 now = ktime_get_ns();
	u32 phase;

	div_u64_rem(now, TICK_NSEC, &phase);
	q += (q == 0);			/* 3.10's `expires == jiffies' fires on the next tick */
	return ns_to_ktime(now - phase + (u64)q * TICK_NSEC);
}

/**
   Start optic timer

   \param timer Timer Reference
   \param timeout  Timeout in mseconds.
*/
void optic_timer_start(const uint32_t timer_no, uint32_t timeout)
{
	/*printk("start timer %d" OPTIC_CRLF, timer_no); */
	if (READ_ONCE(optic_timers_live) && !hrtimer_is_queued(&optic_timer[timer_no]))
		hrtimer_start(&optic_timer[timer_no], optic_timer_expiry(timeout),
			      HRTIMER_MODE_ABS_PINNED_SOFT);	/* gpon cpu0 island: armed there, fires there */
}

/**
   Stop Timer

   \param timer_no Timer Index
*/
void optic_timer_stop(const uint32_t timer_no)
{
	/*printk("stop timer %d" OPTIC_CRLF, timer_no); */
	if (READ_ONCE(optic_timers_live))
		(void) hrtimer_try_to_cancel(&optic_timer[timer_no]);
}

int32_t optic_spinlock_init ( optic_lock *id, const char *name )
{
	spin_lock_init(id);
	return 0;
}

int32_t optic_spinlock_delete ( optic_lock *id)
{
	return 0;
}

int32_t optic_spinlock_get ( optic_lock *id, ulong_t *flags )
{
	spin_lock_irqsave ( id, *flags );
	return 0;
}

int32_t optic_spinlock_release ( optic_lock *id, ulong_t flags )
{
	spin_unlock_irqrestore(id, flags);
	return 0;
}

static struct { unsigned long start, size; } optic_region[16];
static unsigned int optic_region_n;

void * optic_probe(const unsigned long addr, const unsigned long size,
		 const char *name)
{
	const unsigned long phys = addr & ~KSEG1;
	struct resource *ioarea;
	void *ptr;

	ioarea = request_mem_region(phys, size, name);
	if (ioarea == NULL) {
		printk(KERN_ERR DEBUG_PREFIX " Requesting mem reqion failed"
		       " (%s at 0x%08lX), try anyway\n", name, phys);
		ptr = ioremap(phys, size);
	} else {
		ptr = ioremap(ioarea->start, resource_size(ioarea));
	}
	if (ptr == NULL) {
		if (ioarea != NULL)
			release_mem_region(phys, size);
		printk(KERN_ERR DEBUG_PREFIX " Error probing mem reqion (%s)\n", name);
		return NULL;
	}
	if (ioarea != NULL && optic_region_n < ARRAY_SIZE(optic_region)) {
		optic_region[optic_region_n].start = phys;
		optic_region[optic_region_n].size = size;
		optic_region_n++;
	}
	return ptr;
}

static void *optic_map_shared(const unsigned long addr, const unsigned long size, const char *name)
{
	void *ptr = ioremap(addr & ~KSEG1, size);

	if (ptr == NULL)
		printk(KERN_ERR DEBUG_PREFIX " Error probing mem reqion (%s)\n", name);
	return ptr;
}

STATIC inline void optic_message_add ( struct sk_buff *skb, char *msg )
{
	char *scratch;
	scratch = skb_put(skb, strlen(msg) + 1);
	sprintf(scratch, msg);
}

#ifdef OPTIC_STATE_HOTPLUG_EVENT
void optic_hotplug_state ( const enum optic_statetype state )
{
	struct sk_buff *skb;
	char buf[128];
	static uint16_t cnt = 0;
	static enum optic_statetype old_state = 0;
	u64 seq;

	skb = alloc_skb(1024, GFP_KERNEL);
	if (skb == NULL)
		return;

	snprintf(buf, 128, "%d@", state);
	optic_message_add(skb, buf);
	optic_message_add(skb, "HOME=/");
	optic_message_add(skb, "PATH=/sbin:/bin:/usr/sbin:/usr/bin");
	optic_message_add(skb, "SUBSYSTEM=gpon");
	optic_message_add(skb, "DEVICENAME=optic");
	snprintf(buf, 128, "STATE=%d", state);
	optic_message_add(skb, buf);
	snprintf(buf, 128, "OLD_STATE=%d", old_state);
	optic_message_add(skb, buf);
	snprintf(buf, 128, "COUNTER=%d", cnt++);
	optic_message_add(skb, buf);
	seq = uevent_next_seqnum();
	snprintf(buf, 128, "SEQNUM=%llu", (unsigned long long)seq);
	optic_message_add(skb, buf);

	NETLINK_CB(skb).dst_group = 1;
	broadcast_uevent(skb, 0, 1, GFP_KERNEL);

	old_state = state;
}
#endif

void optic_hotplug_timestamp ( const uint32_t timestamp )
{
	struct sk_buff *skb;
	char buf[128];
	u64 seq;

	skb = alloc_skb(1024, GFP_KERNEL);
	if (skb == NULL)
		return;

	snprintf(buf, 128, "%u@", timestamp);
	optic_message_add(skb, buf);
	optic_message_add(skb, "HOME=/");
	optic_message_add(skb, "PATH=/sbin:/bin:/usr/sbin:/usr/bin");
	optic_message_add(skb, "SUBSYSTEM=gpon");
	optic_message_add(skb, "DEVICENAME=optic");
	optic_message_add(skb, "DEVPATH=optic");
	snprintf(buf, 128, "TIMESTAMP=%u", timestamp);
	optic_message_add(skb, buf);
	seq = uevent_next_seqnum();
	snprintf(buf, 128, "SEQNUM=%llu", (unsigned long long)seq);
	optic_message_add(skb, buf);

	NETLINK_CB(skb).dst_group = 1;
	broadcast_uevent(skb, 0, 1, GFP_KERNEL);
}

int optic_signal_pending(void *sig)
{
	return signal_pending((struct task_struct*)sig);
}


#if (OPTIC_DYING_GASP_SHUTDOWN == ACTIVE)
static int optic_die_notify(struct notifier_block *self, unsigned long cmd,
			void *ptr)
{
	struct die_args *args = (struct die_args *)ptr;
	struct pt_regs *regs = args->regs;
	enum optic_errorcode ret;

	if (regs->cp0_status & ST0_NMI) {
		ret = optic_ll_dcdc_apd_set ( OPTIC_DISABLE );
		if (ret != OPTIC_STATUS_OK)
			return ret;
		printk(KERN_ERR DEBUG_PREFIX " DCDC APD disabled\n");
	}

	/* return NOTIFY_STOP to don't call further notifiers */
	return NOTIFY_DONE;
}

static struct notifier_block optic_die_notifier = {
	.notifier_call = optic_die_notify,
};
#endif


static long optic_reboot_on_island(void *arg)
{
	unsigned long irqflags;

	local_irq_save(irqflags);
	optic_ll_dcdc_core_restore_hw_values();
	local_irq_restore(irqflags);
	return 0;
}

static int optic_reboot_notify(struct notifier_block *self, unsigned long event,
			void *ptr)
{
	gpon_island_call(optic_reboot_on_island, NULL, "optic reboot notifier");
	printk(KERN_ERR DEBUG_PREFIX " DCDC Core: restored HW values\n");
	return NOTIFY_OK;
}

static struct notifier_block optic_reboot_notifier = {
	.notifier_call = optic_reboot_notify,
};

/**
   Initialize the driver module.

   \return
   - 0 on success
   - Error code

   \remarks
   Called by the kernel.
*/
void optic_register_los_pin_update ( void (*cb)(uint32_t los) )
{
	optic_ctrl[0].los_pin_update = cb;
}
EXPORT_SYMBOL(optic_register_los_pin_update);

void optic_register_laser_age_update ( void (*cb)(uint32_t *seconds) )
{
	optic_ctrl[0].laser_age_update = cb;
}
EXPORT_SYMBOL(optic_register_laser_age_update);

void optic_sgmii_clk_set_register ( void (*cb)(int32_t *word) )
{
	optic_ctrl[0].sgmii_clk_set = cb;
}
EXPORT_SYMBOL(optic_sgmii_clk_set_register);

int __init optic_init ( void )
{
	int result=0, i;
	struct device *dev;

	printk(KERN_INFO "%s" OPTIC_CRLF, &optic_whatversion[4]);
	printk(KERN_INFO "Peter-Pon driver " PP_DRIVER_REV " (a port of the 7.5.1.0 driver above)" OPTIC_CRLF);


	result = optic_table_check ( "common", &optic_function_table[0],
				     ARRAY_SIZE(optic_function_table),
				     OPTIC_MAX);
	result = optic_table_check ( "goi", &goi_function_table[0],
				     ARRAY_SIZE(goi_function_table),
				     OPTIC_GOI_MAX);
	result = optic_table_check ( "fcsi", &fcsi_function_table[0],
				     ARRAY_SIZE(fcsi_function_table),
				     OPTIC_FCSI_MAX);
	result = optic_table_check ( "mm", &mm_function_table[0],
				     ARRAY_SIZE(mm_function_table),
				     OPTIC_MM_MAX);
	result = optic_table_check ( "mpd", &mpd_function_table[0],
				     ARRAY_SIZE(mpd_function_table),
				     OPTIC_MPD_MAX);
	result = optic_table_check ( "bert", &bert_function_table[0],
				     ARRAY_SIZE(bert_function_table),
				     OPTIC_BERT_MAX);
	result = optic_table_check ( "omu", &omu_function_table[0],
				     ARRAY_SIZE(omu_function_table),
				     OPTIC_OMU_MAX);
	result = optic_table_check ( "bosa", &bosa_function_table[0],
				     ARRAY_SIZE(bosa_function_table),
				     OPTIC_BOSA_MAX);
	result = optic_table_check ( "cal", &cal_function_table[0],
				     ARRAY_SIZE(cal_function_table),
				     OPTIC_CAL_MAX);
	result = optic_table_check ( "dcdc_apd", &dcdc_apd_function_table[0],
				     ARRAY_SIZE(dcdc_apd_function_table),
				     OPTIC_DCDC_APD_MAX);

	if (optic_gpio_init ( OPTIC_GPIO_PIN_RX_LOS, 1, NULL, "RX_LOS" )
	    != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("[los]gpio%d request failed", OPTIC_GPIO_PIN_RX_LOS);
	} else {
		optic_rx_los_host_pin_claimed ();
	}
	major_number = register_chrdev(0, GPON_OPTIC_NAME, &optic_fops);
	if (!major_number) {
		OPTIC_DEBUG_ERR("can't get major number");
		result = -ENODEV;
		goto out;
	}

	optic_class = class_create("gpon-optic");
	if (IS_ERR(optic_class)) {
		result = PTR_ERR(optic_class);
		OPTIC_DEBUG_ERR("can't get major number");
		goto out_unreg_chrdev;
	}

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		dev = device_create ( optic_class, NULL,
				      MKDEV(major_number, i),
				      NULL, "optic%d", i);
		if (IS_ERR(dev)) {
			result = PTR_ERR(dev);
			while (i-- > 0)
				device_destroy ( optic_class, MKDEV(major_number, i) );
			goto out_unreg_class;
		}
	}

	memset(optic_ctrl, 0x00, sizeof(optic_ctrl));

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	optic_proc_install();
#endif

	INIT_WORK(&optic_ota_recal_work, optic_ota_recal_work_fn);
	optic_ota_recal_wq = alloc_workqueue("optic_ota_recal", 0, 1);
	if (optic_ota_recal_wq == NULL)
		OPTIC_DEBUG_ERR("can't create the OTA re-calibration workqueue");

	for (i = 0; i < OPTIC_TIMER_GLOBAL_MAX; i++) {
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6,15,0))
		hrtimer_setup(&optic_timer[i], optic_timer_handler, CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
#else
		hrtimer_init(&optic_timer[i], CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
		optic_timer[i].function = optic_timer_handler;
#endif
	}
	WRITE_ONCE(optic_timers_live, true);

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		if (optic_context_init(&optic_ctrl[i], i) != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("can't init context %d", i);
			continue;
		}
	}
	pma = optic_probe(OPTIC_PMA_BASE, OPTIC_PMA_SIZE, "optic|pma");

	if (!pma)
		result = -ENODEV;
	dcdc_core = (struct optic_reg_dcdc *) optic_probe (OPTIC_DCDC_CORE_BASE,
		OPTIC_DCDC_CORE_SIZE, "optic|dcdc_core");
	dcdc_apd = (struct optic_reg_dcdc *)optic_probe (OPTIC_DCDC_APD_BASE,
		OPTIC_DCDC_APD_SIZE, "optic|dcdc_apd");
	fcsic = (struct optic_reg_fcsic *)optic_probe (OPTIC_FCSIC_BASE,
		OPTIC_FCSIC_SIZE, "optic|fcsic");
	gtc_pma = (struct optic_reg_gtc_pma *)optic_probe (OPTIC_GTC_PMA_BASE,
		OPTIC_GTC_PMA_SIZE, "optic|gtc_pma");
	pma_intrx = (struct optic_reg_pma_intrx *) optic_probe (OPTIC_PMA_INTRX_BASE,
		OPTIC_PMA_INTRX_SIZE, "optic|pma_intrx");
	pma_inttx =(struct optic_reg_pma_inttx *) optic_probe (OPTIC_PMA_INTTX_BASE,
		OPTIC_PMA_INTTX_SIZE, "optic|pma_inttx");
	status = (struct optic_reg_status *)OPTIC_STATUS_BASE;
	/*
	status = (struct optic_reg_status *)optic_probe (OPTIC_STATUS_BASE,
		OPTIC_STATUS_SIZE, "optic|status");
	*/
	sys1 = (struct optic_reg_sys1 *)optic_map_shared (OPTIC_SYS1_BASE,
		OPTIC_SYS1_SIZE, "optic|sys1");
	sys_gpon = (struct optic_reg_sys_gpon *) optic_probe (OPTIC_SYS_GPON_BASE,
		OPTIC_SYS_GPON_SIZE, "optic|sys_gpon");
	gtc = (struct optic_reg_gtc *)OPTIC_GTC_BASE;
#ifdef INCLUDE_CLI_SUPPORT
	optic_cli_init();
#endif
#ifdef EVENT_LOGGER_DEBUG
	EL_REG_Register ("optic", 1, 0, NULL);
#endif

	register_die_notifier(&optic_die_notifier);
	register_reboot_notifier(&optic_reboot_notifier);

	return 0;

out_unreg_class:
	class_destroy ( optic_class );
out_unreg_chrdev:
	unregister_chrdev(major_number, GPON_OPTIC_NAME);
out:
	optic_rx_los_host_pin_release ();

	return result;
}

/**
   Clean up the module if unloaded.

   \remarks
   Called by the kernel.
*/
void __exit optic_exit ( void )
{
	int i;
#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	char buf[64];
#endif

	unregister_reboot_notifier(&optic_reboot_notifier);
	unregister_die_notifier (&optic_die_notifier);

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		device_destroy (optic_class, MKDEV(major_number, i));
	}
	unregister_chrdev (major_number, GPON_OPTIC_NAME);
	class_destroy (optic_class);

	WRITE_ONCE(optic_timers_live, false);
	for (i = 0; i < OPTIC_TIMER_GLOBAL_MAX; i++) {
		hrtimer_cancel (&optic_timer[i]);
	}

	cancel_work_sync (&optic_ota_recal_work);
	if (optic_ota_recal_wq != NULL) {
		destroy_workqueue (optic_ota_recal_wq);
		optic_ota_recal_wq = NULL;
	}

#ifdef INCLUDE_CLI_SUPPORT
	optic_cli_shutdown();
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	for(i=0;i<sizeof(proc_entries)/sizeof(proc_entries[0]);i++) {
		sprintf(buf, "driver/" GPON_OPTIC_NAME "/%s",
			proc_entries[i].name);
		remove_proc_entry (buf, 0);
	}
	remove_proc_entry ("driver/" GPON_OPTIC_NAME, 0);
#endif

	for (i = 0; i < OPTIC_INSTANCES_MAX; i++) {
		optic_context_free ( &optic_ctrl[i] );
	}

	optic_rx_los_host_pin_release ();
	while (optic_region_n) {
		optic_region_n--;
		release_mem_region(optic_region[optic_region_n].start, optic_region[optic_region_n].size);
	}

	OPTIC_DEBUG_MSG("cleanup successful");
}

EXPORT_SYMBOL(optic_register_read);
EXPORT_SYMBOL(optic_register_write);
EXPORT_SYMBOL(optic_rx_enable);
EXPORT_SYMBOL(optic_rx_status_get);
EXPORT_SYMBOL(optic_tx_status_get);
EXPORT_SYMBOL(optic_ll_tx_fifo_set);
EXPORT_SYMBOL(optic_ll_tx_fifo_get);
EXPORT_SYMBOL(optic_ll_tx_laserdelay_set);
EXPORT_SYMBOL(optic_ll_tx_laserdelay_get);
EXPORT_SYMBOL(optic_ll_gtc_dsdly_get);
EXPORT_SYMBOL(optic_ntr_enable);
EXPORT_SYMBOL(optic_ntr8k_enable);
EXPORT_SYMBOL(optic_ntr_freq_set);
EXPORT_SYMBOL(optic_dll_enable);
EXPORT_SYMBOL(optic_powerlevel_set);
EXPORT_SYMBOL(optic_powerlevel_get);
EXPORT_SYMBOL(goi_lts_trigger);
EXPORT_SYMBOL(optic_tx_enable);
EXPORT_SYMBOL(optic_rx_pma_rx_data_reset);	/* cross-module callee of mod_onu's onu_gtc_ds_handle */

MODULE_AUTHOR("lantiq.com");
MODULE_DESCRIPTION("GPON optic driver - www.lantiq.com");
MODULE_LICENSE("Dual BSD/GPL");
MODULE_VERSION(OPTIC_VER_STR);
MODULE_INFO(peterpon, PP_DRIVER_REV);


static long __init optic_init_on_island(void *arg)
{
	return optic_init();
}

static int __init optic_init_island(void)
{
	return (int)gpon_island_call(optic_init_on_island, NULL, "mod_optic init");
}

static long __exit optic_exit_on_island(void *arg)
{
	optic_exit();
	return 0;
}

static void __exit optic_exit_island(void)
{
	gpon_island_call(optic_exit_on_island, NULL, "mod_optic exit");
}

module_init(optic_init_island);
module_exit(optic_exit_island);

#endif /* LINUX */

/*! @} */

/*! @} */
