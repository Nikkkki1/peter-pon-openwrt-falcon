/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \defgroup ONU_LINUX_INTERNAL Linux Specific Implementation
   @{
*/

#ifdef HAVE_CONFIG_H
#include "drv_onu_config.h"
#include "pp_driver_rev.h"	/* PP_DRIVER_REV: the driver build tag (package Makefile) */
#endif

#if defined(LINUX) && !defined(ONU_SIMULATION)

#ifdef __KERNEL__
#  include <linux/kernel.h>
#  include <linux/time.h>
#endif

#ifdef MODULE
#  include <linux/module.h>
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
#  include <linux/proc_fs.h>
#  include <linux/seq_file.h>
#endif

#include <linux/version.h>
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,33))
#   include <linux/utsrelease.h>
#else
#   include <generated/utsrelease.h>
#endif
#include <linux/semaphore.h>
#include <linux/completion.h>
#include <linux/kthread.h>
#include <linux/sched.h>
#include <linux/interrupt.h>
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/irqdomain.h>
#include <linux/random.h>
#include <linux/vmalloc.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/delay.h>
#include <linux/jiffies.h>
#include <linux/hrtimer.h>
#include <linux/math64.h>
#include <asm/mipsregs.h>
#include <asm/time.h>

#include <linux/skbuff.h>
#include <linux/netlink.h>
#include <net/sock.h>
#include <linux/kobject.h>
#include <asm/uaccess.h>
#include <linux/leds.h>
#include <linux/firmware.h>

/* for die notification */
#include <linux/kdebug.h>
#include <gpon_island.h>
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
#  ifdef CONFIG_SOC_FALCON
#     include <falcon/falcon_irq.h>
#  endif
#elif CONFIG_LANTIQ
#  include <lantiq.h>
#  include <falcon_irq.h>
#else
#  include <asm/ifx/ifx_regs.h>
#  include <asm/ifx/ifx_gpio.h>
#  define IFXMIPS_EIU_IR0 IFX_EIU_IR0
#  define IFXMIPS_EIU_EXIN_C IFX_ICU_EIU_EXIN_C
#  define IFXMIPS_EIU_INEN IFX_ICU_EIU_INEN
#  define ifxmips_w32 IFX_REG_W32
#  define ifxmips_r32 IFX_REG_R32
#endif

#include "ifxos_device_io.h"
#include "ifxos_memory_alloc.h"
#include "ifxos_time.h"

#include "drv_onu_api.h"
#include "drv_onu_reg_gtc.h"
#include "drv_onu_cli_core.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_timer.h"
#include "drv_onu_register.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_ll_gpearb.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_octrlg.h"

void optic_register_laser_age_update ( void (*cb)(uint32_t *seconds) );
void optic_register_los_pin_update ( void (*cb)(uint32_t los) );
#include "drv_onu_ll_octrll.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_ll_sce.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_ll_tmu.h"
#include "drv_onu_reg_ictrlc.h"
#include "drv_onu_reg_sbs0ctrl.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_tbm.h"
#include "drv_onu_ll_tod.h"
#include "drv_onu_o1.h"
#include "drv_onu_pon_load.h"
#include "drv_onu_us_pause.h"

typedef irqreturn_t (*irq_hndl_fct_t)(int irq, void *ctrl);

struct onu_irq_table {
	/** IRQ line number*/
	uint32_t irq_num;
	/** IRQ name. Will be displayed under /proc/interrupts */
	char *irq_name;
	irq_hndl_fct_t irq_prim;
	irq_hndl_fct_t irq_hndl;
	/** true if irq handler requested */
	bool installed;
	/** true if enabled */
	bool enabled;
	volatile uint32_t max_ticks;
};

STATIC irqreturn_t onu_isr_gtc_ds_primary(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_gtc_ds(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_gtc_us(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_iqm(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_tmu(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_config_break(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_tod(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_link(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_sce(int irq, void *ctrl);
STATIC irqreturn_t onu_isr_fsqm(int irq, void *dev_id);
STATIC irqreturn_t onu_isr_fsqm_err(int irq, void *dev_id);
STATIC irqreturn_t onu_isr_pre_wdt(int irq, void *dev_id);
void fsqm_irq_handle(uint32_t is_err);	/* drv_onu_ll_fsqm.c */
int sce_istat_get(uint32_t istat[4]);	/* drv_onu_ll_sce.c */

struct onu_irq_table onu_irq_tbl[] = {
	{FALCON_IRQ_GTC_DS,	  "gtc_ds",  onu_isr_gtc_ds_primary,	onu_isr_gtc_ds,	   false, 0},
	{FALCON_IRQ_GTC_US,	  "gtc_us",  NULL,	onu_isr_gtc_us,	   false, 0},
	{FALCON_IRQ_IQM,	  "iqm",     NULL,	onu_isr_iqm,	   false, 0},
	{FALCON_IRQ_TMU,    	  "tmu",     NULL,	onu_isr_tmu,	   false, 0},
	{FALCON_IRQ_CONFIG_BREAK, "cfg_brk", NULL,	onu_isr_config_break, false, 0},
	{FALCON_IRQ_TOD,    	  "tod",     NULL,	onu_isr_tod,	   false, 0},
	{FALCON_IRQ_LINK1,    	  "link",    NULL,	onu_isr_link,	   false, 0},
	{FALCON_IRQ_SCE,    	  "config",  NULL,	onu_isr_sce,	   false, 0}
};

STATIC uint32_t onu_gtc_ds_state_max[8];

static struct class *gpon_class;
static struct device *dev[MAX_ONU_INSTANCES];

/** common callbacks used by ioctl() */
extern const struct onu_entry common_function_table[];
extern const unsigned int common_function_table_size;
extern const struct onu_entry ploam_function_table[];
extern const unsigned int ploam_function_table_size;

STATIC __attribute__((__noipa__)) int onu_open(struct inode *inode, struct file *filp);
STATIC __attribute__((__noipa__)) int onu_release(struct inode *inode, struct file *filp);
STATIC __attribute__((__noipa__)) ssize_t onu_write(struct file *filp,
			 const char *buf, size_t count, loff_t *ppos);
STATIC __attribute__((__noipa__)) ssize_t onu_read(struct file *filp,
			char *buf, size_t length, loff_t *ppos);
#if (LINUX_VERSION_CODE < KERNEL_VERSION(2,6,36))
STATIC int onu_ioctl(struct inode *inode, struct file *filp, unsigned int cmd,
		     unsigned long arg);
#else
STATIC __attribute__((__noipa__)) long onu_ioctl(struct file *filp, unsigned int cmd, unsigned long arg);
#endif
STATIC __attribute__((__noipa__)) unsigned int onu_poll(struct file *filp, poll_table *table);

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
STATIC void onu_proc_version_get(struct seq_file *s);
STATIC void onu_proc_status_get(struct seq_file *s);
STATIC int onu_proc_install(void);
#endif


struct onu_timer_slot {
	struct hrtimer timer;
	uint32_t max_run;
	struct completion done;
	struct task_struct *task;
	bool stop;
	bool live;
	bool stale;
};

STATIC struct onu_timer_slot onu_timer[ONU_MAX_TIMER];

STATIC const uint8_t onu_timer_deferred[ONU_MAX_TIMER] = {
	[ONU_TIMER_TO0]		= 1,
	[ONU_TIMER_TO1]		= 1,
	[ONU_TIMER_TO2]		= 1,
	[ONU_TIMER_COUNTER]	= 1,
	[ONU_TIMER_AGING_TRIG]	= 1,
	[ONU_TIMER_STUCK_WD]	= 1,
	[ONU_TIMER_LAN_PORT_POLL] = 1,
	[ONU_TIMER_PSM]		= 0,
};

STATIC const uint8_t onu_timer_vendor_slot[8] = {
	ONU_TIMER_TO0, ONU_TIMER_TO1, ONU_TIMER_TO2, ONU_TIMER_COUNTER,
	ONU_TIMER_AGING_TRIG, ONU_TIMER_STUCK_WD, ONU_TIMER_LAN_PORT_POLL, ONU_TIMER_PSM
};
_Static_assert(ONU_TIMER_TO0 == 0 && ONU_TIMER_TO1 == 1 && ONU_TIMER_TO2 == 2 &&
	       ONU_TIMER_COUNTER == 3 && ONU_TIMER_AGING_TRIG == 4 && ONU_TIMER_STUCK_WD == 5 &&
	       ONU_TIMER_LAN_PORT_POLL == 6 && ONU_TIMER_PSM == 7 && ONU_MAX_TIMER == 8,
	       "onu timer ids must be the vendor's 7.5.1 driver's (timer/onu-N and /proc 'timer N' name the same timer)");

static uint32_t get_cp0_count(void);

#ifdef DEFINE_SEMAPHORE
STATIC DEFINE_SEMAPHORE(RW_buf_sem, 1);
#else
STATIC DECLARE_MUTEX(RW_buf_sem);
#endif

STATIC unsigned char major_number = 0;

onu_lock_t mailbox_lock;
onu_lock_t exception_lock;
onu_lock_t cop_lock;
onu_lock_t ictrlc_lock;
onu_lock_t octrlc_lock;
onu_lock_t link_lock;
onu_lock_t sce_lock;
onu_lock_t meter_lock;
onu_lock_t tmu_lock;
onu_lock_t enqueue_lock;
onu_lock_t ipv6_reduction_lock;
onu_lock_t tod_lock;
onu_lock_t gpe_cfg_lock;
onu_lock_t mac_filter_lock;

extern onu_lock_t ploam_tx_lock;
STATIC onu_lock_t onu_napt_table_lock_slot;
STATIC onu_lock_t *const onu_global_lock_tbl[16] = {
	&ictrlc_lock, &octrlc_lock, &link_lock, &sce_lock,
	&tmu_lock, &tod_lock, &mailbox_lock, &cop_lock,
	&meter_lock, &gpe_cfg_lock, &exception_lock, &mac_filter_lock,
	&enqueue_lock, &onu_napt_table_lock_slot, &ipv6_reduction_lock, &ploam_tx_lock
};
STATIC const char *const onu_global_lock_name[16] = {
	"ictrlc", "octrlc", "link0", "sce", "tmu", "tod", "mailbox", "cop",
	"meter", "lan_table", "exc_table", "mac_table", "enq_table", "napt_table",
	"ipv6_reduct_table", "ploam_us"
};

extern u64 uevent_next_seqnum(void);

/** install parameter debug: off (4), msg (0), warn (1), err (2) */
STATIC unsigned char debug = ONU_DBG_ERR;

module_param(debug, byte, 0);
MODULE_PARM_DESC(debug, "off (4), msg (0), warn (1), err (2)");

STATIC int onu_open_island(struct inode *inode, struct file *filp)
{
	int r = gpon_island_enter("onu open");

	return r ? r : onu_open(inode, filp);
}

struct onu_island_release { struct inode *inode; struct file *filp; };

static long onu_release_on_island(void *arg)
{
	struct onu_island_release *a = arg;

	return onu_release(a->inode, a->filp);
}

STATIC int onu_release_island(struct inode *inode, struct file *filp)
{
	struct onu_island_release a = { inode, filp };

	return (int)gpon_island_call(onu_release_on_island, &a, "onu release");
}

STATIC ssize_t onu_write_island(struct file *filp, const char *buf, size_t count, loff_t *ppos)
{
	int r = gpon_island_enter("onu write");

	return r ? r : onu_write(filp, buf, count, ppos);
}

STATIC ssize_t onu_read_island(struct file *filp, char *buf, size_t length, loff_t *ppos)
{
	int r = gpon_island_enter("onu read");

	return r ? r : onu_read(filp, buf, length, ppos);
}

STATIC unsigned int onu_poll_island(struct file *filp, poll_table *table)
{
	return gpon_island_enter("onu poll") ? POLLERR : onu_poll(filp, table);
}

STATIC long onu_ioctl_island(struct file *filp, unsigned int cmd, unsigned long arg)
{
	int r = gpon_island_enter("onu ioctl");

	return r ? r : onu_ioctl(filp, cmd, arg);
}

STATIC struct file_operations onu_fops = {
      owner:THIS_MODULE,
      read:onu_read_island,
      write:onu_write_island,
      poll:onu_poll_island,
      unlocked_ioctl:onu_ioctl_island,
      open:onu_open_island,
      release:onu_release_island
};

enum onu_debug_level onu_debug_lvl = ONU_DBG_OFF;
struct onu_reg_gtc *gtc = NULL;
struct onu_reg_gpearb *gpearb = NULL;
union onu_reg_eim *eim = NULL;
struct onu_reg_sxgmii *sxgmii = NULL;
struct onu_reg_sgmii *sgmii = NULL;
struct onu_reg_iqm *iqm = NULL;
struct onu_reg_fsqm *fsqm = NULL;
struct onu_reg_ictrlc *ictrlc = NULL;
struct onu_reg_octrlc *octrlc = NULL;
struct onu_reg_ictrll *ictrll = NULL;
struct onu_reg_ictrlg *ictrlg = NULL;
struct onu_reg_octrll *octrll = NULL;
struct onu_reg_octrlg *octrlg = NULL;
struct onu_reg_sys_eth *sys_eth = NULL;
struct onu_reg_sys_gpe *sys_gpe = NULL;
struct onu_reg_tmu *tmu = NULL;
struct onu_reg_sbs0ctrl *sbs0ctrl = NULL;
void *sbs0red = NULL;
struct onu_reg_merge *merge = NULL;
struct onu_reg_disp *disp = NULL;
struct onu_reg_link *link = NULL;
struct onu_reg_pe *pe = NULL;
struct onu_reg_tbm *tbm = NULL;
struct onu_reg_pctrl *pctrl = NULL;
struct onu_reg_tod *tod = NULL;
struct onu_reg_status *status = NULL;
struct onu_reg_sys1 *sys1 = NULL;

struct onu_reg_table {
	/** register pointer reference */
	void **reg;
	/** base address */
	uint32_t base;
	/** register block size */
	uint32_t size;
	/** resource name. Will be displayed under /proc/iomem */
	const char *name;
	/** a window of OUR ltq_sysctl shim, owned by a mainline kernel driver: mapped, never claimed */
	bool shared;
};
static const struct onu_reg_table onu_reg_tbl[] =
{
	{ (void **)&gtc, ONU_GTC_BASE, ONU_GTC_SIZE, "onu|gtc" },
	{ (void **)&gpearb, ONU_GPEARB_BASE, ONU_GPEARB_SIZE, "onu|gpearb" },
	{ (void **)&eim, ONU_EIM_BASE, ONU_EIM_SIZE, "onu|eim" },
	{ (void **)&sxgmii, ONU_SXGMII_BASE, ONU_SXGMII_SIZE, "onu|sxgmii" },
	{ (void **)&sgmii, ONU_SGMII_BASE, ONU_SGMII_SIZE, "onu|sgmii" },
	{ (void **)&iqm, ONU_IQM_BASE, ONU_IQM_SIZE, "onu|iqm" },
	{ (void **)&fsqm, ONU_FSQM_BASE, ONU_FSQM_SIZE, "onu|fsqm" },
	{ (void **)&ictrlc, ONU_ICTRLC0_BASE, 2*ONU_ICTRLC0_SIZE, "onu|ictrlc"},
	{ (void **)&octrlc, ONU_OCTRLC_BASE, ONU_OCTRLC_SIZE, "onu|octrlc"},
	{ (void **)&ictrll, ONU_ICTRLL0_BASE, 4*ONU_ICTRLL0_SIZE, "onu|ictrll"},
	{ (void **)&ictrlg, ONU_ICTRLG_BASE, ONU_ICTRLG_SIZE, "onu|ictrlg"},
	{ (void **)&octrll, ONU_OCTRLL0_BASE, 4*ONU_OCTRLL0_SIZE, "onu|octrll"},
	{ (void **)&octrlg, ONU_OCTRLG_BASE, ONU_OCTRLG_SIZE, "onu|octrlg"},
	{ (void **)&sys_eth, ONU_SYS_ETH_BASE, ONU_SYS_ETH_SIZE, "onu|sys_eth", true},
	{ (void **)&sys_gpe, ONU_SYS_GPE_BASE, ONU_SYS_GPE_SIZE, "onu|sys_gpe", true},
	{ (void **)&tmu, ONU_TMU_BASE, ONU_TMU_SIZE, "onu|tmu"},
	{ (void **)&sbs0ctrl,
			  ONU_SBS0CTRL_BASE, ONU_SBS0CTRL_SIZE, "onu|sbs0ctrl"},
	{ (void **)&merge, ONU_MERGE_BASE, ONU_MERGE_SIZE, "onu|merge"},
	{ (void **)&disp, ONU_DISP_BASE, ONU_DISP_SIZE, "onu|disp"},
	{ (void **)&link, ONU_LINK0_BASE, 3*ONU_LINK0_SIZE, "onu|link"},
	{ (void **)&pe, ONU_PE0_BASE, 6*ONU_PE0_SIZE, "onu|pe"},
	{ (void **)&tbm, ONU_TBM_BASE, ONU_TBM_SIZE, "onu|tbm"},
	{ (void **)&pctrl, ONU_PCTRL_BASE, ONU_PCTRL_SIZE, "onu|pctrl"},
	{ (void **)&tod, ONU_TOD_BASE, ONU_TOD_SIZE, "onu|tod"},
	{ (void **)&sbs0red, ONU_SBS0RED_BASE, ONU_SBS0RED_SIZE, "onu|sbs0red"},
	{ (void **)&status, ONU_STATUS_BASE, ONU_STATUS_SIZE, "onu|status", true},
	{ (void **)&sys1, ONU_SYS1_BASE, ONU_SYS1_SIZE, "onu|sys1", true}
};

int reg_dump_enable;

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

#include <asm/io.h>
uint32_t onu_register_read(void *reg)
{
	uint32_t val = 0;
	val = *(const volatile uint32_t *)reg;
	if (reg_dump_enable)
		printk(KERN_ERR "r[0x%x]=0x%x\n", (uint32_t)reg, val);
	return val;
}

void onu_register_write(void *reg, uint32_t val)
{
	if (reg_dump_enable)
		printk(KERN_ERR "w[0x%x]=0x%x\n", (uint32_t)reg, val);
	*(volatile uint32_t *)reg = val;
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
struct onu_device *onu_mod_open(const unsigned int num)
{
	struct onu_device *p_dev;

	if (num >= MAX_ONU_INSTANCES) {
		ONU_DEBUG_ERR("max. device number exceeded.");
		return NULL;
	}
	p_dev = (struct onu_device *)IFXOS_MemAlloc(sizeof(struct onu_device));
	if (p_dev == NULL) {
		ONU_DEBUG_ERR("allocation failure.");
		return NULL;
	}

	if (gpe_chip_version == GPE_CHIP_UNKNOWN)
		gpe_chip_version = onu_chip_get();

	if (onu_device_open(&onu_control[num], p_dev) != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("device open failed.");
		onu_device_close(p_dev);
		return NULL;
	}

	return p_dev;
}

int onu_mod_close(struct onu_device *p_dev)
{
	if (p_dev == NULL)
		return -1;

	if (onu_device_list_delete(p_dev->ctrl, p_dev) == ONU_STATUS_ERR)
		return -1;

	onu_device_close(p_dev);
	return 0;
}

STATIC int onu_open(struct inode *inode, struct file *filp)
{
	struct onu_device *p_dev = onu_mod_open(MINOR(inode->i_rdev));

	if (p_dev == NULL)
		return -ENODEV;

	filp->private_data = p_dev;
	return 0;
}

/**
   Release the device.

   \param inode pointer to the inode
   \param filp pointer to the file descriptor

   \return
   - 0 - on success
   - otherwise error code
*/
STATIC int onu_release(struct inode *inode, struct file *filp)
{
	return onu_mod_close((struct onu_device *)filp->private_data);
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
STATIC ssize_t onu_write(struct file *filp, const char *buf, size_t count,
			 loff_t *ppos)
{
	int total = 0;

	/*struct onu_device *p_dev = (struct onu_device *)filp->private_data;*/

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
STATIC ssize_t onu_read(struct file *filp, char *buf, size_t count,
			loff_t *ppos)
{
	int len = 0;

	/*struct onu_device *p_dev = (struct onu_device *)filp->private_data;*/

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
STATIC unsigned int onu_poll(struct file *filp, poll_table *wait)
{
	struct onu_device *p_dev = (struct onu_device *)filp->private_data;

	poll_wait(filp, &p_dev->select_queue, wait);
	if (IFX_Var_Fifo_getCount(&p_dev->nfc_fifo.data))
		return POLLIN;

	return 0;
}

/* psm_func_tbl is declared again further down, next to the ioctl dispatch; this compatible
   redeclaration only makes it visible here (drv_onu_abi751.h is not included by this file). */
extern const struct onu_entry psm_func_tbl[];
extern const unsigned int psm_func_tbl_size;

#ifdef INCLUDE_DEBUG_SUPPORT
#  define ONU_IOCTL_ROW_NAME(row)	((row)->name)
#else
#  define ONU_IOCTL_ROW_NAME(row)	""
#endif

STATIC int onu_ioctl_table_check(const char *tbl, const struct onu_entry *row,
				 unsigned int n)
{
	unsigned int i;
	int ret = 0;

	for (i = 0; i < n; i++, row++) {
		uint32_t dir;

		if (row->id == 0)
			continue;
		if (row->p_entry0 == NULL && row->p_entry1 == NULL &&
		    row->p_entry2 == NULL)
			continue;
		if ((row->id & 0xff) != i) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - id not in ascending order",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id);
			ret = -1;
		}
		dir = row->id >> 29;
		if ((dir & 2) && row->size_out == 0) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - read size 0",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id);
			ret = -1;
		}
		if ((dir & 4) && row->size_in == 0) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - write size 0",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id);
			ret = -1;
		}
		if (!(dir & 2) && row->size_out != 0) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - read size %d but _IOC_READ not set",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id, row->size_out);
			ret = -1;
		}
		if (!(dir & 4) && row->size_in != 0) {
			ONU_DEBUG_ERR("%s[%02d] %s - cmd 0x%08x - write size %d but _IOC_WRITE not set",
				      tbl, i, ONU_IOCTL_ROW_NAME(row), row->id, row->size_out);
			ret = -1;
		}
	}
	return ret;
}

STATIC int onu_ioctl_check(void)
{
	int ret;

	if ((ret = onu_ioctl_table_check("common", common_function_table,
					 common_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("gtc", gtc_func_tbl, gtc_func_tbl_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("ploam", ploam_function_table,
					 ploam_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("gpe", gpe_function_table,
					 gpe_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("gpe_table", gpe_table_function_table,
					 gpe_table_function_table_size)) != 0)
		return ret;
	if ((ret = onu_ioctl_table_check("lan", lan_function_table,
					 lan_function_table_size)) != 0)
		return ret;
	return onu_ioctl_table_check("psm", psm_func_tbl, psm_func_tbl_size);
}

enum onu_errorcode gpe_acl_layout_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_cfg_set(struct onu_device *p_dev, void *buf);

/**
   Check whether given IOCTL (with handler passed via `f`) is allowed to be
   executed. All commands are allowed after GPE init, only a subset of
   commands - \ref PRE_GPE_INIT_COMMANDS - is allowed prior to GPE init.
*/
STATIC bool is_cmd_allowed(struct onu_device *p_dev, void *f)
{
	static const void *preinit_cmds[] = { PRE_GPE_INIT_COMMANDS };
	int i;

	if (((struct onu_control*)p_dev->ctrl)->gpe_init == false) {
		for (i = 0; i < ARRAY_SIZE(preinit_cmds); i++)
			if (preinit_cmds[i] == f)
				return true;

		return false;
	} else {
		return true;
	}
}

#ifndef PSM_MAGIC
#define PSM_MAGIC 8
#endif
extern const struct onu_entry psm_func_tbl[];
extern const unsigned int psm_func_tbl_size;

#define ONU_COPY_FROM_USER(dst, src, n)					\
	do {								\
		unsigned long _ucn = (unsigned long)(n);			\
		unsigned long _ucr = copy_from_user((dst), (src), _ucn);	\
		if (unlikely(_ucr) && _ucr <= _ucn)			\
			memset((uint8_t *)(dst) + (_ucn - _ucr), 0, _ucr);\
	} while (0)

#define ONU_COPY_TO_USER(dst, src, n)					\
	do {								\
		unsigned long _ucr = copy_to_user((dst), (src), (n));	\
		(void)_ucr;						\
	} while (0)

STATIC void onu_io_copy(struct onu_device *p_dev, const struct onu_entry *table,
			struct fio_exchange *exchange, uint8_t *buf)
{
#ifdef INCLUDE_CLI_DUMP_SUPPORT
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	int len;
#endif

	ONU_DEBUG_MSG("ioctl %s", table->name);

	if (_IOC_DIR(table->id) & _IOC_WRITE) {
		if(exchange->length < table->size_in)
			ONU_COPY_FROM_USER(buf, exchange->p_data, exchange->length);
		else
			ONU_COPY_FROM_USER(buf, exchange->p_data, table->size_in);
	}

#ifdef INCLUDE_CLI_DUMP_SUPPORT
	/* check if the ioctl trace was enabled and we can add a trace*/
	if (table->p_entry_dump && ctrl->ioctl_trace) {
		len = table->p_entry_dump(p_dev->io_trace_buf, (void*)buf);

		if (len > 0)
			event_add(ctrl, ONU_EVENT_IOCTL_TRACE,
				  (void*)p_dev->io_trace_buf,
				  (uint32_t)(len+1));
	}
#endif

	if (table->p_entry0) {
		if (is_cmd_allowed(p_dev, table->p_entry0))
			exchange->error = table->p_entry0(p_dev);
		else
			exchange->error = ONU_STATUS_GPE_NOT_INITIALIZED;
	} else if (table->p_entry1) {
		if (is_cmd_allowed(p_dev, table->p_entry1))
			exchange->error = table->p_entry1(p_dev, p_dev->io_buf);
		else
			exchange->error = ONU_STATUS_GPE_NOT_INITIALIZED;
	} else if (table->p_entry2) {
		if (is_cmd_allowed(p_dev, table->p_entry2))
			exchange->error = table->p_entry2(p_dev, p_dev->io_buf,
							  p_dev->io_buf);
		else
			exchange->error = ONU_STATUS_GPE_NOT_INITIALIZED;
	} else {
		exchange->error = ONU_STATUS_IOCTL_NOT_FOUND_ERR;
		exchange->length = 0;
		ONU_DEBUG_WRN("ioctl %s (0x%08x) has no handler - not dispatched",
			      table->name, table->id);
		return;
	}

	if (_IOC_DIR(table->id) & _IOC_READ) {
		ONU_COPY_TO_USER(exchange->p_data, buf, table->size_out);
		exchange->length = table->size_out;
	} else {
		exchange->length = 0;
	}
}

STATIC void onu_ioctl_lock_release(struct onu_device *p_dev)
{
	(void)IFXOS_MutexRelease(&p_dev->io_buf_lock);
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
STATIC int onu_ioctl(struct inode *inode, struct file *filp, unsigned int cmd,
		     unsigned long arg)
#else
STATIC long onu_ioctl(struct file *filp, unsigned int cmd, unsigned long arg)
#endif
{
	int32_t ret = 0;
	struct onu_device *p_dev = (struct onu_device *)filp->private_data;
	uint8_t *buf = &p_dev->io_buf[0];
	struct fio_exchange temp_exchange;
	struct fio_exchange *exchange = &temp_exchange;
	uint32_t type = _IOC_TYPE(cmd);
	uint32_t nr = _IOC_NR(cmd);
	uint32_t size = _IOC_SIZE(cmd);
	unsigned long t = jiffies, diff;

	/* uint32_t dir = _IOC_DIR(cmd); */
	if (size >= ONU_IO_BUF_SIZE) {
		ONU_DEBUG_ERR("buffer size");
		return (-EINVAL);
	}

	if (p_dev->ploam_ctx == NULL) {
		ONU_DEBUG_ERR("ONU context invalid");
		return (-EINVAL);
	}

	if (IFXOS_MutexGet(&p_dev->io_buf_lock) != IFX_SUCCESS)
		return (-EIO);

	ONU_DEBUG_MSG("ioctl (cmd 0x%x, type 0x%x, nr 0x%x)", cmd, type, nr);
	ONU_COPY_FROM_USER(exchange, (void *)arg, sizeof(struct fio_exchange));
	if ((type == ONU_MAGIC) && (nr < common_function_table_size)
	    && (nr == _IOC_NR(common_function_table[nr].id))) {
		onu_io_copy(p_dev, &common_function_table[nr], exchange, buf);
	} else if ((type == PLOAM_MAGIC) && (nr < ploam_function_table_size)
		   && (nr == _IOC_NR(ploam_function_table[nr].id))) {
		onu_io_copy(p_dev, &ploam_function_table[nr], exchange, buf);
	} else if ((type == GTC_MAGIC) && (nr < gtc_func_tbl_size)
		   && (nr == _IOC_NR(gtc_func_tbl[nr].id))) {
		onu_io_copy(p_dev, &gtc_func_tbl[nr], exchange, buf);
	} else if ((type == GPE_MAGIC) && (nr < gpe_function_table_size)
		   && (nr == _IOC_NR(gpe_function_table[nr].id))) {
		onu_io_copy(p_dev, &gpe_function_table[nr], exchange, buf);
	} else if ((type == GPE_TABLE_MAGIC) &&
		   (nr < gpe_table_function_table_size) &&
		   (nr == _IOC_NR(gpe_table_function_table[nr].id))) {
		onu_io_copy(p_dev, &gpe_table_function_table[nr],
			    exchange, buf);
	} else if ((type == LAN_MAGIC) && (nr < lan_function_table_size) &&
		   (nr == _IOC_NR(lan_function_table[nr].id))) {
		onu_io_copy(p_dev, &lan_function_table[nr], exchange, buf);
	} else if ((type == PSM_MAGIC) && (nr < psm_func_tbl_size) &&
		   (nr == _IOC_NR(psm_func_tbl[nr].id))) {
		onu_io_copy(p_dev, &psm_func_tbl[nr], exchange, buf);
#ifdef INCLUDE_CLI_SUPPORT
	} else if ((type == _IOC_TYPE(FIO_ONU_CLI))
		   && (nr == _IOC_NR(FIO_ONU_CLI))) {
		if (exchange->length < (ONU_IO_BUF_SIZE - 1)) {
			ONU_COPY_FROM_USER(buf, exchange->p_data,
					   exchange->length + 1);
			buf[exchange->length + 1] = 0;
			ONU_DEBUG_MSG("ioctl (%s)", buf);
			size = onu_cli(p_dev, buf);
			ONU_DEBUG_MSG("ioctl (%s)", buf);
			if (size >= 0 && size < (ONU_IO_BUF_SIZE - 1)) {
				ONU_COPY_TO_USER(exchange->p_data, buf, size + 1);
				exchange->length = size + 1;
				exchange->error = 0;
			} else {
				exchange->length = 0;
				exchange->error = -1;
			}
		} else {
			exchange->length = 0;
			exchange->error = -1;
		}
#endif
	} else if ((type == _IOC_TYPE(FIO_ONU_EVENT_FIFO))
		   && (nr == _IOC_NR(FIO_ONU_EVENT_FIFO))) {
		uint32_t len = 0;
		struct onu_fifo_header *p_data =
		    (struct onu_fifo_header *) IFX_Var_Fifo_peekElement(
						&p_dev->nfc_fifo.data, &len);
		if (p_data) {
			ONU_COPY_TO_USER(exchange->p_data, p_data, len);
			exchange->length = len;
			if (p_dev->nfc_fifo.overflow)
				exchange->error = 1;
			else
				exchange->error = 0;

			onu_fifo_read(&p_dev->nfc_fifo, NULL, &len);
		} else {
			exchange->length = 0;
			exchange->error = -1;
		}
	} else if ((type == _IOC_TYPE(FIO_ONU_EVENT_ENABLE_SET))
		   && (nr == _IOC_NR(FIO_ONU_EVENT_ENABLE_SET))) {
		if (exchange->length == sizeof(struct onu_event_mask)) {
			ONU_COPY_FROM_USER(buf, exchange->p_data,
					   sizeof(struct onu_event_mask));
			onu_event_enable_set(p_dev,
					(struct onu_event_mask *) & buf[0]);
		} else {
			onu_ioctl_lock_release(p_dev);
			return (-EINVAL);
		}
	} else if ((type == _IOC_TYPE(FIO_ONU_EVENT_ENABLE_GET))
		   && (nr == _IOC_NR(FIO_ONU_EVENT_ENABLE_GET))) {
		struct onu_event_mask *p_data =
					(struct onu_event_mask *) & buf[0];
		onu_event_enable_get(p_dev, p_data);
		ONU_COPY_TO_USER(exchange->p_data, p_data,
				 sizeof(struct onu_event_mask));
		exchange->length = sizeof(struct onu_event_mask);
		exchange->error = 0;
	} else {
		ONU_DEBUG_ERR("onu_status_ioctl_not_found_err "
			      "(cmd 0x%x, type 0x%x, nr 0x%x)\n",
			      cmd, type, nr);
		exchange->error = (int)ONU_STATUS_IOCTL_NOT_FOUND_ERR;
		ret = (-EIO);
	}
	ONU_COPY_TO_USER((void *)arg, exchange, sizeof(struct fio_exchange));

	onu_ioctl_lock_release(p_dev);

	diff = (long)jiffies - (long)t;
	if (diff > onu_control[0].ioctrl_duration) {
		onu_control[0].ioctrl_duration = diff;
		onu_control[0].ioctrl_cmd = cmd;
	}

	return ret;
}

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
/**
   Read the version information from the driver.

   \param buf destination buffer

   \return
   - length of the string
*/
STATIC void onu_proc_version_get(struct seq_file *s)
{
	seq_printf(s, "%s" ONU_CRLF, &onu_whatversion[4]);
	seq_printf(s, "Compiled for Linux kernel %s" ONU_CRLF, UTS_RELEASE);
	seq_printf(s, "ONU Device Type, %s" ONU_CRLF, onu_device_type_string_get());
}

STATIC noinline void onu_proc_lock_print(struct seq_file *s, const onu_lock_t *lock)
{
	seq_printf(s, "%10s-spinlock max duration = %8u ticks (%5u usec) fname = %s count = %d flags = 0x%x"
		   ONU_CRLF, lock->name, lock->max_hold, lock->max_hold / 200,
		   lock->worst ? lock->worst : "unknown", lock->count, lock->ctx_flags);
}

/**
   Read the status information from the driver.

   \param buf  destination buffer

   \return
   - length of the string
*/
STATIC void onu_proc_status_get(struct seq_file *s)
{
	struct onu_control *ctrl = &onu_control[0];
	uint32_t m, ticks;
	int k;

	seq_printf(s, "spinlocks" ONU_CRLF);
	for (m = 0; m < ARRAY_SIZE(onu_global_lock_tbl); m++)
		onu_proc_lock_print(s, onu_global_lock_tbl[m]);
	seq_printf(s, "PLOAM[%d]" ONU_CRLF, 0);
	seq_printf(s, "current state = %d" ONU_CRLF, ctrl->ploam_ctx.curr_state);
	seq_printf(s, "previous state = %d" ONU_CRLF, ctrl->ploam_ctx.previous_state);
	seq_printf(s, "NFC FIFO mask = 0x%x" ONU_CRLF, ctrl->nfc_fifo.mask);
	seq_printf(s, "NFC FIFO avail = %d" ONU_CRLF,
		   IFX_Var_Fifo_getCount(&ctrl->nfc_fifo.data));
	seq_printf(s, "NFC FIFO lost = %d" ONU_CRLF, ctrl->nfc_fifo.lost);
	onu_proc_lock_print(s, &ctrl->nfc_fifo.lock);
#ifndef ONU_LIBRARY
	seq_printf(s, "OMCI downstream = %d" ONU_CRLF, ctrl->omci_downstream);
	seq_printf(s, "OMCI dropped downstream = %d" ONU_CRLF,
		   ctrl->omci_downstream_dropped);
	seq_printf(s, "OMCI upstream = %d" ONU_CRLF, ctrl->omci_upstream);
	seq_printf(s, "max ioctrl duration = %lu msec (cmd: 0x%lx)" ONU_CRLF,
		   ctrl->ioctrl_duration * 1000 / HZ, ctrl->ioctrl_cmd);
	for (m = 0; m < ARRAY_SIZE(onu_irq_tbl); m++)
		seq_printf(s, "%7s-isr max duration = %8u ticks (%5u usec)" ONU_CRLF,
			   onu_irq_tbl[m].irq_name, onu_irq_tbl[m].max_ticks,
			   onu_irq_tbl[m].max_ticks / 200);
	for (k = 0; k < (int)ARRAY_SIZE(onu_gtc_ds_state_max); k++) {
		ticks = onu_gtc_ds_state_max[k];
		seq_printf(s, "ploam-state[%d] max gtc_ds duration = %8u ticks (%5u usec)"
			   ONU_CRLF, k, ticks, ticks / 200);
	}
	for (k = 0; k < (int)ARRAY_SIZE(onu_timer_vendor_slot); k++) {
		ticks = onu_timer[onu_timer_vendor_slot[k]].max_run;
		seq_printf(s, "timer %d max duration = %8u ticks (%6u usec)" ONU_CRLF,
			   k, ticks, ticks / 200);
	}
	seq_printf(s, "GC: " ONU_CRLF);
	for (m = 0; m < ONU_GPE_MAX_EGRESS_PORT;) {
		seq_printf(s, "%010d ", ctrl->gc_count[m]);
		if ((++m % 8) == 0)
			seq_printf(s, ONU_CRLF);
	}
	seq_printf(s, ONU_CRLF);
#endif
}
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
typedef void (*proc_single_callback_t)(struct seq_file *);
typedef int (*proc_callback_t)(struct seq_file *, int);
typedef int (*proc_init_callback_t)(void);

struct proc_file_entry {
	proc_callback_t callback;
	int pos;
};

struct proc_entry {
	char *name;
	proc_single_callback_t single_callback;
	proc_callback_t callback;
	proc_init_callback_t init_callback;
	struct proc_ops ops;
};

STATIC void *onu_seq_start(struct seq_file *s, loff_t *pos)
{
	struct proc_file_entry *p = s->private;

	if (p->pos < 0)
		return NULL;

	return p;
}

STATIC void *onu_seq_next(struct seq_file *s, void *v, loff_t *pos)
{
	struct proc_file_entry *p = s->private;

	*pos = p->pos;

	if (p->pos >= 0)
		return p;
	else
		return NULL;
}

STATIC void onu_seq_stop(struct seq_file *s, void *v)
{
}

STATIC int onu_seq_show(struct seq_file *s, void *v)
{
	struct proc_file_entry *p = s->private;

	if (p->pos >= 0)
		p->pos = p->callback(s, p->pos);

	return 0;
}

STATIC __attribute__((__noipa__)) int onu_proc_open(struct inode *inode, struct file *file);	/* noipa: gpon cpu0 island */

static const struct seq_operations onu_seq_ops = {
	.start	= onu_seq_start,
	.next	= onu_seq_next,
	.stop	= onu_seq_stop,
	.show	= onu_seq_show
};

STATIC int onu_proc_open(struct inode *inode, struct file *file)
{
	struct seq_file *s;
	struct proc_file_entry *p;
	struct proc_entry *entry;
	int ret;

	ret = seq_open(file, &onu_seq_ops);
	if (ret)
		return ret;

	s = file->private_data;
	p = kmalloc(sizeof(*p), GFP_KERNEL);

	if (!p) {
		(void)seq_release(inode, file);
		return -ENOMEM;
	}

	entry = pde_data(inode);

	p->callback = entry->callback;
	if (entry->init_callback)
		p->pos = entry->init_callback();
	else
		p->pos = 0;

	s->private = p;

	return 0;
}

STATIC int onu_proc_release(struct inode *inode, struct file *file)
{
	struct seq_file *s;

	s = file->private_data;
	kfree(s->private);

	return seq_release(inode, file);
}

STATIC int onu_seq_single_show(struct seq_file *s, void *v)
{
	struct proc_entry *p = s->private;

	p->single_callback(s);
	return 0;
}

STATIC __attribute__((__noipa__)) int onu_proc_single_open(struct inode *inode, struct file *file)	/* noipa: gpon cpu0 island */
{
	return single_open(file, onu_seq_single_show, pde_data(inode));
}

STATIC int onu_proc_open_island(struct inode *inode, struct file *file)
{
	int r = gpon_island_enter("onu proc open");

	return r ? r : onu_proc_open(inode, file);
}

STATIC int onu_proc_single_open_island(struct inode *inode, struct file *file)
{
	int r = gpon_island_enter("onu proc open");

	return r ? r : onu_proc_single_open(inode, file);
}

STATIC ssize_t onu_proc_read_island(struct file *file, char __user *buf, size_t size, loff_t *ppos)
{
	int r = gpon_island_enter("onu proc read");

	return r ? r : seq_read(file, buf, size, ppos);
}

STATIC loff_t onu_proc_lseek_island(struct file *file, loff_t offset, int whence)
{
	int r = gpon_island_enter("onu proc lseek");

	return r ? r : seq_lseek(file, offset, whence);
}

static int gpe_omci_dl_data(struct seq_file *s, int pos)
{
	int size = (int)onu_omci_download_size_get();
	int n;

	if (pos >= size)
		return -1;
	n = size - pos;
	if (n > 0x200)
		n = 0x200;
	if (seq_write(s, onu_omci_download_data_get() + pos, n) == 0)
		pos += n;
	return pos;
}

#define ONU_PE_LIVE_SAMPLES	4096
#define ONU_PE_LIVE_VM_MASK	0x00777777	/* EN00..EN52 / T00..T52: 6 PEs x VM 0..2 (drv_onu_reg_pctrl.h) */
#define ONU_PE_LIVE_TSE_EVERY	4	/* power of two: one TSESTAT read per 4 TSTAT0 reads => 1024 per window */
#define ONU_PE_LIVE_TSE_MASK	0x3f	/* PCTRL_TSESTAT_S0..S5 */
#define ONU_PE_LIVE_TSE_N	6

STATIC void onu_pe_live_dump(struct seq_file *s)
{
	uint16_t cnt[24] = { 0 };	/* index = TSTAT0 bit; the highest valid bit is 22 */
	uint32_t en = 0, t0 = 0, t1 = 0, n, run, i;
	uint16_t tse_idle[ONU_PE_LIVE_TSE_N] = { 0 };
	uint32_t tse_n = 0, tse_and = ONU_PE_LIVE_TSE_MASK, tse_or = 0, tse;

	if (pctrl != NULL && sys_gpe_hw_is_activated(SYS_GPE_ACT_PE0_SET)) {
		en = pctrl_r32(tctrl0) & ONU_PE_LIVE_VM_MASK;
		t0 = get_cp0_count();
		for (n = 0; n < ONU_PE_LIVE_SAMPLES; n++) {
			run = pctrl_r32(tstat0) & en;
			while (run) {
				cnt[__ffs(run)]++;
				run &= run - 1;
			}
			if ((n & (ONU_PE_LIVE_TSE_EVERY - 1)) == 0) {
				tse = pctrl_r32(tsestat) & ONU_PE_LIVE_TSE_MASK;
				tse_and &= tse;
				tse_or |= tse;
				tse_n++;
				tse ^= ONU_PE_LIVE_TSE_MASK;	/* the IDLE bits */
				while (tse) {
					tse_idle[__ffs(tse)]++;
					tse &= tse - 1;
				}
			}
		}
		t1 = get_cp0_count();
		seq_printf(s, "samples=%u\nwindow_ticks=%u\ntctrl0=0x%08x\n",
			   ONU_PE_LIVE_SAMPLES, t1 - t0, en);
		for (i = 0; i < ARRAY_SIZE(cnt); i++)
			if (en & (1U << i))
				seq_printf(s, "pe%u_vm%u=%u\n", i >> 2, i & 3, cnt[i]);
	} else {
		seq_printf(s, "samples=0\n");
	}

	if (iqm != NULL && sys_gpe_hw_is_activated(SYS_GPE_ACT_IQM_SET))
		for (i = 0; i < ARRAY_SIZE(iqm->iqt); i++)
			seq_printf(s, "iqt4_%u=%u\n", i, iqm_r32(iqt[i].iqt4));

	if (fsqm != NULL && sys_gpe_hw_is_activated(SYS_GPE_ACT_FSQM_SET))
		seq_printf(s, "fsqm_free=%u\n",
			   (fsqm_r32(ofsc) & FSQM_OFSC_FSC_MASK) >> FSQM_OFSC_FSC_OFFSET);

	if (tse_n) {
		seq_printf(s, "tse_samples=%u\ntsestat_and=0x%02x\ntsestat_or=0x%02x\n",
			   tse_n, tse_and, tse_or);
		for (i = 0; i < ONU_PE_LIVE_TSE_N; i++)
			seq_printf(s, "tse%u_idle=%u\n", i, tse_idle[i]);
	}

	if (fsqm != NULL) {
		struct fsqm_peak pk;

		fsqm_peak_get(&pk);
		seq_printf(s, "fsqm_peak_state=%u\nfsqm_pool=%u\nfsqm_min_free=%u\nfsqm_peak_used=%u\n"
			   "fsqm_threshold=%u\nfsqm_t4u_irqs=%u\nfsqm_t4u_unconfirmed=%u\nfsqm_peak_arms=%u\n",
			   pk.state, pk.pool, pk.min_free, pk.pool - pk.min_free, pk.threshold, pk.irqs,
			   pk.unconfirmed, pk.arms);
	}
}

STATIC void onu_o1_view(struct seq_file *s);
STATIC void onu_gtc_alarm_dump(struct seq_file *s)
{
	const struct ploam_context *p = &onu_control[0].ploam_ctx;

	gtc_ll_alarm_view(s, READ_ONCE(p->alarm));
	seq_printf(s, "bwm_early_cur=%u\nbwm_late_cur=%u\nbwm_early_prev=%u\nbwm_late_prev=%u\nstart_offset_enable=%u\n",
		   READ_ONCE(p->bwm_early_cur), READ_ONCE(p->bwm_late_cur), READ_ONCE(p->bwm_early_prev),
		   READ_ONCE(p->bwm_late_prev), (uint32_t)READ_ONCE(p->start_offset_enable));
	ploam_soe_view(s, &onu_control[0]);
	onu_o1_view(s);
}

static const char *const onu_lofev_ds_name[] = {
	"unknown", "Upstream_Overhead", "Serial_Number_Mask", "Assign_ONU-ID", "Ranging_Time", "Deactivate_ONU-ID",
	"Disable_Serial_Number", "Configure_VP/VC", "Encrypted_Port-ID", "Request_Password", "Assign_Alloc-ID",
	"No_Message", "POPUP", "Request_Key", "Configure_Port-ID", "Physical_Equipment_Error", "Change_Power_Level",
	"PST", "BER_Interval", "Key_Switching_Time", "Extended_Burst_Length", "PON-ID", "Swift_POPUP",
	"Ranging_Adjustment"
};
struct onu_lofev_clk {
	u64 now_ns;		/* ktime_get_ns() */
	uint32_t cnt;		/* the CP0 Count at that moment */
	uint32_t jif;		/* jiffies at that moment */
	uint32_t hz;		/* the Count's rate */
	u64 wrap_ns;		/* the Count's period: 2^32 / hz */
};
STATIC u64 onu_lofev_ns(const struct onu_lofev_clk *k, const struct onu_lofev_t *t)
{
	const u64 fine = div_u64((u64)(uint32_t)(k->cnt - t->cnt) * NSEC_PER_SEC, k->hz);
	const int32_t dj = (int32_t)(k->jif - t->jif);	/* a record cannot be newer: a tick read apart counts as 0 */
	const u64 coarse = dj > 0 ? (u64)dj * (NSEC_PER_SEC / HZ) : 0;
	u64 age = fine;

	/* the Count wrapped (every 2^32 / hz s): jiffies say how many times */
	if (coarse > fine + k->wrap_ns / 2)
		age += div64_u64(coarse - fine + k->wrap_ns / 2, k->wrap_ns) * k->wrap_ns;
	return age < k->now_ns ? k->now_ns - age : 0;
}
STATIC void onu_lofev_put_t(struct seq_file *s, const char *pre, const u64 ns)
{
	uint32_t rem;
	const u64 sec = div_u64_rem(ns, NSEC_PER_SEC, &rem);

	seq_printf(s, "%s%llu.%06u", pre, (unsigned long long)sec, rem / 1000);
}
/* copy one slot by assignment (a constant size); false = an empty slot, or a writer kept it busy for 8 tries */
#define onu_lofev_copy(dst, src) ({                                   \
	bool ok_ = false;                                                  \
	int i_;                                                            \
	for (i_ = 0; i_ < 8; i_++) {                                       \
		const uint32_t v_ = READ_ONCE((src)->ver);                     \
		if (v_ & 1) {                                                  \
			cpu_relax();                                               \
			continue;                                                  \
		}                                                              \
		smp_rmb();                                                     \
		*(dst) = *(src);                                               \
		smp_rmb();                                                     \
		if (READ_ONCE((src)->ver) == v_) {                             \
			ok_ = (dst)->num != 0;                                     \
			break;                                                     \
		}                                                              \
	}                                                                  \
	ok_;                                                               \
})
/* "now" on both clocks, from reads no interrupt split by more than 50 us; false = the Count's rate is unknown */
STATIC bool onu_lofev_clk_read(struct onu_lofev_clk *k)
{
	uint32_t c0, c1, j;
	int tries;

	k->hz = mips_hpt_frequency;
	if (!k->hz)
		return false;
	k->wrap_ns = div_u64((u64)NSEC_PER_SEC << 32, k->hz);
	for (tries = 0; ; tries++) {
		c0 = read_c0_count();
		k->now_ns = ktime_get_ns();
		j = (uint32_t)jiffies;
		c1 = read_c0_count();
		if (c1 - c0 <= k->hz / 20000 || tries == 3)
			break;
	}
	k->cnt = c0 + (c1 - c0) / 2;
	k->jif = j;
	return true;
}
STATIC void onu_o1_view(struct seq_file *s)
{
	struct onu_lofev_clk k;
	uint32_t i, j;

	if (!onu_lofev_clk_read(&k))
		return;
	for (i = 0; i <= READ_ONCE(onu_o1_cur); i++) {
		const struct onu_o1_rec r = onu_o1_rec[i];
		const struct onu_lofev_t *const t[] = { &r.enter, &r.sync, &r.lost, &r.back };
		static const char *const name[] = { "enter", "sync", "lost", "back" };

		if (!r.got)
			continue;
		seq_printf(s, "%s=fast:%u", i ? "o1_last" : "o1_first", (uint32_t)r.fast);
		for (j = 0; j < ARRAY_SIZE(t); j++)
			if (r.got & (1U << j))
				seq_printf(s, " %s:%llu", name[j],
					   (unsigned long long)div_u64(onu_lofev_ns(&k, t[j]), NSEC_PER_MSEC));
			else
				seq_printf(s, " %s:-", name[j]);
		seq_printf(s, " looks:%u resets:%u\n", r.looks, r.resets);
	}
}
STATIC void onu_lof_events_dump(struct seq_file *s)
{
	struct onu_lofev *x = kmalloc(sizeof(*x), GFP_KERNEL);
	struct onu_lofev_clk k;
	uint32_t ln, pn, fn, lo, i, a, b, f;

	if (!x) {
		seq_puts(s, "lof_events: out of memory\n");
		return;
	}
	if (!onu_lofev_clk_read(&k)) {
		seq_puts(s, "lof_events: the CPU counter rate is unknown, so no time can be given\n");
		kfree(x);
		return;
	}

	ln = READ_ONCE(onu_lofev.lof_n);
	lo = READ_ONCE(onu_lofev.lof_open);
	pn = READ_ONCE(onu_lofev.ploam_n);
	fn = READ_ONCE(onu_lofev.fsm_n);
	for (i = 0; i < ONU_LOFEV_LOF_N; i++)
		if (!onu_lofev_copy(&x->lof[i], &onu_lofev.lof[i]))
			x->lof[i].num = 0;
	for (i = 0; i < ONU_LOFEV_PLOAM_N; i++)
		if (!onu_lofev_copy(&x->ploam[i], &onu_lofev.ploam[i]))
			x->ploam[i].num = 0;
	for (i = 0; i < ONU_LOFEV_FSM_N; i++)
		if (!onu_lofev_copy(&x->fsm[i], &onu_lofev.fsm[i]))
			x->fsm[i].num = 0;

	onu_lofev_put_t(s, "clock=monotonic now=", k.now_ns);
	seq_printf(s, " drv_ms=%u count_hz=%u lof=%u lof_open=%u ploam=%u fsm=%u\n",
		   (uint32_t)IFXOS_ElapsedTimeMSecGet(0), k.hz, ln, lo, pn, fn);

	/* the three rings, each oldest first, merged by time */
	a = ln > ONU_LOFEV_LOF_N ? ln - ONU_LOFEV_LOF_N : 0;
	b = pn > ONU_LOFEV_PLOAM_N ? pn - ONU_LOFEV_PLOAM_N : 0;
	f = fn > ONU_LOFEV_FSM_N ? fn - ONU_LOFEV_FSM_N : 0;
	for (;;) {
		const struct onu_lofev_lof *el = NULL;
		const struct onu_lofev_ploam *ep = NULL;
		const struct onu_lofev_fsm *ef = NULL;
		u64 tl = 0, tp = 0, tf = 0;

		while (a < ln && x->lof[a & (ONU_LOFEV_LOF_N - 1)].num != a + 1)
			a++;
		while (b < pn && x->ploam[b & (ONU_LOFEV_PLOAM_N - 1)].num != b + 1)
			b++;
		while (f < fn && x->fsm[f & (ONU_LOFEV_FSM_N - 1)].num != f + 1)
			f++;
		if (a < ln) {
			el = &x->lof[a & (ONU_LOFEV_LOF_N - 1)];
			tl = onu_lofev_ns(&k, &el->first);
		}
		if (b < pn) {
			ep = &x->ploam[b & (ONU_LOFEV_PLOAM_N - 1)];
			tp = onu_lofev_ns(&k, &ep->t);
		}
		if (f < fn) {
			ef = &x->fsm[f & (ONU_LOFEV_FSM_N - 1)];
			tf = onu_lofev_ns(&k, &ef->t);
		}
		if (el && (!ep || tl <= tp) && (!ef || tl <= tf)) {
			onu_lofev_put_t(s, "", tl);
			seq_printf(s, " lof dsistat=0x%08x dsstat=0x%08x state=O%u seen=%u",
				   el->dsistat, el->dsstat, (uint32_t)el->state, (uint32_t)el->seen);
			if (el->cleared)
				onu_lofev_put_t(s, " clear=", onu_lofev_ns(&k, &el->clear));
			else
				seq_puts(s, " clear=open");
			seq_puts(s, "\n");
			a++;
		} else if (ep && (!ef || tp <= tf)) {
			onu_lofev_put_t(s, "", tp);
			if (ep->kind)
				seq_printf(s, " ploam ring_reset state=O%u\n", (uint32_t)ep->msg_id);
			else
				seq_printf(s, " ploam id=%u(%s) onu=%u rep=%u\n", (uint32_t)ep->msg_id,
					   ep->msg_id < ARRAY_SIZE(onu_lofev_ds_name) ? onu_lofev_ds_name[ep->msg_id] : "unknown",
					   (uint32_t)ep->onu_id, (uint32_t)ep->rep);
			b++;
		} else if (ef) {
			onu_lofev_put_t(s, "", tf);
			seq_printf(s, " fsm O%u>O%u drv_ms=%u pid=%d", (uint32_t)ef->prev, (uint32_t)ef->curr,
				   ef->elapsed_msec, ef->pid);
			if (ef->in_thr) {
				/* the pass began (t.cnt - thr_cnt) Count ticks before the change it made (one pass: far below a wrap) */
				const u64 back = div_u64((u64)(uint32_t)(ef->t.cnt - ef->thr_cnt) * NSEC_PER_SEC, k.hz);

				onu_lofev_put_t(s, " thread_start=", back < tf ? tf - back : 0);
			}
			else
				seq_puts(s, " thread_start=-");
			if (ef->in_ds)
				seq_printf(s, " dsistat=0x%08x dsstat=0x%08x", ef->ds_dsistat, ef->ds_dsstat);
			seq_puts(s, "\n");
			f++;
		} else {
			break;
		}
	}
	kfree(x);
}

STATIC void onu_host_lane_dump(struct seq_file *s)
{
	static const char *const poll[] = { "none", "serdes", "sgmii", "fixed" };
	static const char *const dec[] = { "none", "pending", "page", "fallback" };
	struct lan_host_lane h;

	lan_host_lane_get(&onu_control[0], &h);
	seq_printf(s, "port=%d\npoll=%s\nspeed=%s\nan=%s\nin_sync=%s\ndecision=%s\n", (int)h.port,
		   h.poll < ARRAY_SIZE(poll) ? poll[h.poll] : "none",
		   h.speed == LAN_MODE_SPEED_1000 ? "1000" : h.speed == LAN_MODE_SPEED_2500 ? "2500" : "auto",
		   h.an < 0 ? "unset" : h.an ? "on" : "off",
		   h.in_sync < 0 ? "unknown" : h.in_sync ? "yes" : "no",
		   h.decision < ARRAY_SIZE(dec) ? dec[h.decision] : "none");
	seq_printf(s, "polls=%u\nsync_losses=%u\nrekicks=%u\nrate_switches=%u\nbringups=%u\nan_pages=%u\nan_fallbacks=%u\n"
		   "sgmii_swaps=%u\n", h.polls, h.sync_losses, h.rekicks, h.rate_switches, h.bringups, h.an_pages,
		   h.an_fallbacks, h.sgmii_swaps);
	{
		static const char *const look[] = { "none", "confirming", "down" };
		unsigned int i;

		seq_printf(s, "link=%s\nlook=%s\nlooks=%u\nloss_gone_reread=%u\n",
			   h.link < 0 ? "unknown" : h.link ? "up" : "down",
			   h.look < ARRAY_SIZE(look) ? look[h.look] : "none", h.looks, h.loss_gone[0]);
		for (i = 1; i < LAN_HOST_LANE_GONE_N; i++)
			seq_printf(s, "loss_gone_%ums=%u\n", (unsigned int)h.loss_gone_ms[i], h.loss_gone[i]);
		seq_printf(s, "loss_down_1s=%u\nloss_down_10s=%u\nloss_down_longer=%u\nloss_down_open=%u\n"
			   "rx_code_errors=%u\nrx_code_errors_full=%u\nfallback_resumes=%u\nan_first_try=%u\nan_first_look=%u\n",
			   h.loss_down[0], h.loss_down[1], h.loss_down[2], (unsigned int)h.loss_down_open, h.rx_code_errors,
			   h.rx_code_errors_full, h.fallback_resumes, (unsigned int)h.an_first_try, (unsigned int)h.an_first_look);
	}
}

static struct proc_entry proc_entries[] = {
	{"version",		onu_proc_version_get, NULL, NULL},
	{"status",		onu_proc_status_get, NULL, NULL},
	{"eim",			eim_dump, NULL, NULL},
	{"sys",			sys_dump, NULL, NULL},
	{"octrlg",		octrlg_dump, NULL, NULL},
	{"octrlg_table",	octrlg_table_dump, NULL, NULL},
	{"octrll",		octrll_dump, NULL, NULL},
	{"ictrlg",		ictrlg_dump, NULL, NULL},
	{"ictrlg_table",	ictrlg_table_dump, NULL, NULL},
	{"ictrll",		ictrll_dump, NULL, NULL},
	{"fsqm",		fsqm_dump, NULL, NULL},
	{"fsqm_llt",		NULL, fsqm_llt, NULL},
	{"fsqm_rcnt",		NULL, fsqm_rcnt, NULL},
	{"iqm",			iqm_dump, NULL, NULL},
	{"ssb",			ssb_dump, NULL, NULL},
	{"gpearb",		gpearb_dump, NULL, NULL},
	{"sce",			sce_dump, NULL, NULL},
	{"merge",		merge_dump, NULL, NULL},
	{"tmu",			tmu_dump, NULL, NULL},
	{"tmu_eqt",		tmu_eqt_dump, NULL, NULL},
	{"tmu_ept",		tmu_ept_dump, NULL, NULL},
	{"tmu_sbit",		tmu_sbit_dump, NULL, NULL},
	{"tmu_sbot",		tmu_sbot_dump, NULL, NULL},
	{"tmu_tbst",		tmu_tbst_dump, NULL, NULL},
	{"tmu_ppt",		NULL, tmu_ppt_dump, tmu_ppt_dump_start},
	{"tbm",			tbm_dump, NULL, NULL},
	{"gpe_gem_port",	gpe_gem_port_dump, NULL, NULL},
	{"gpe_gem_port_cnt",	gpe_gem_port_counters_dump, NULL, NULL},
	{"gpe_table",		gpe_table_dump, NULL, NULL},
	{"gpe_dsgem",		gpe_table_dsgem, NULL, NULL},
	{"gpe_usgem",		gpe_table_usgem, NULL, NULL},
	{"gpe_fidhash",		gpe_table_fidhash, NULL, NULL},
	{"gpe_fidass",		gpe_table_fidass, NULL, NULL},
	{"gpe_fidassmasked",	gpe_table_fidassmasked, NULL, NULL},	/* after gpe_fidass  */
	{"gpe_tagg",		gpe_table_tagg, NULL, NULL},
	{"gpe_vlan",		gpe_table_vlan, NULL, NULL},
	{"gpe_extvlan",		gpe_table_extvlan, NULL, NULL},
	{"gpe_vlanrule",	gpe_table_vlanrule, NULL, NULL},
	{"gpe_vlantreatment",	gpe_table_vlantreatment,NULL, NULL},
	{"gpe_shortfwdhash",	gpe_table_shortfwdhash, NULL, NULL},
	{"gpe_l4filter",	gpe_table_l4filter, NULL, NULL},
	{"gpe_shortfwdmac",	gpe_table_shortfwdmac, NULL, NULL},
	{"gpe_shortfwdmacalt",	gpe_table_shortfwdmacalt, NULL, NULL},
	{"gpe_shortfwdmacmc",	gpe_table_shortfwdmacmc, NULL, NULL},
	{"gpe_shortfwdipv4",	gpe_table_shortfwdipv4, NULL, NULL},
	{"gpe_shortfwdipv4mc",	gpe_table_shortfwdipv4mc, NULL, NULL},
	{"gpe_ipv6reducthash",	gpe_table_ipv6reducthash, NULL, NULL},
	{"gpe_ipv6reduct",	gpe_table_ipv6reduct, NULL, NULL},
	{"gpe_aclfltlane0",	gpe_table_aclfltlane0, NULL, NULL},
	{"gpe_aclfltlane1",	gpe_table_aclfltlane1, NULL, NULL},
	{"gpe_aclfltlane2",	gpe_table_aclfltlane2, NULL, NULL},
	{"gpe_aclfltlane3",	gpe_table_aclfltlane3, NULL, NULL},
	{"gpe_dsmcipv4",	gpe_table_dsmcipv4, NULL, NULL},
	{"gpe_learnlim",	gpe_table_learnlim, NULL, NULL},
	{"gpe_exp",		gpe_table_exp, NULL, NULL},
	{"gpe_ethertype_exp",	gpe_table_ethertype_exp, NULL, NULL},
	{"gpe_vlan_start_id",	gpe_table_vlan_start_id, NULL, NULL},
	{"gpe_macfilter",	gpe_table_macfilter, NULL, NULL},
	{"gpe_copcounter",	gpe_table_counter, NULL, NULL},
	{"gpe_bridgeport",	gpe_table_bridgeport, NULL, NULL},
	{"gpe_pmapper",		gpe_table_pmapper, NULL, NULL},
	{"gpe_lanport",		gpe_table_lanport, NULL, NULL},
	{"gpe_lanport_general",	gpe_table_lanport_general, NULL, NULL},
	{"gpe_lanport_vlan",	gpe_table_lanport_vlan, NULL, NULL},
	{"gpe_lanport_acc_ctrl", gpe_table_lanport_acc_ctrl, NULL, NULL},
	{"gpe_lanport_tfc_mgmt", gpe_table_lanport_tfc_mgmt, NULL, NULL},
	{"gpe_lanport_oam",	gpe_table_lanport_oam, NULL, NULL},
	{"gpe_pcpdec",		gpe_table_pcpdec, NULL, NULL},
	{"gpe_dscpdec",		gpe_table_dscpdec, NULL, NULL},
	{"gpe_pcpenc",		gpe_table_pcpenc, NULL, NULL},
	{"gpe_dscpenc",		gpe_table_dscpenc, NULL, NULL},
	{"gpe_redir",		gpe_table_redir, NULL, NULL},
	{"gpe_bridge",		gpe_table_bridge, NULL, NULL},
	{"gpe_const",		gpe_table_const, NULL, NULL},
	{"gpe_status",		gpe_table_status, NULL, NULL},
	{"gpe_ethfilter",	gpe_table_ethertype_filter, NULL, NULL},
	{"gtc",			gtc_dump, NULL, NULL},
	{"gpe_enqueue",		gpe_table_enqueue, NULL, NULL},
	{"gpe_omci_dl_data",	NULL, gpe_omci_dl_data, NULL},
	{"ssb_statistics",	ssb_statistics_dump, NULL, NULL},
	{"ssb_checked",		ssb_checked_dump, NULL, NULL},
	{"ssb_errors",		ssb_errors_dump, NULL, NULL},
	{"ssb_rar",		ssb_rar_dump, NULL, NULL},
	{"gtc_clear",		gtc_dump_clear, NULL, NULL},
	{"pe_live",		onu_pe_live_dump, NULL, NULL},
	{"cop_trace",		cop_trace_proc_dump, NULL, NULL},
	{"gtc_alarm",		onu_gtc_alarm_dump, NULL, NULL},
	{"tcont_grant",		gtc_ll_tcont_grant_view, NULL, NULL},
	{"lof_events",		onu_lof_events_dump, NULL, NULL},
	{"host_lane",		onu_host_lane_dump, NULL, NULL},
	{"pon_load",		onu_pon_load_dump, NULL, NULL},
	{"us_pause",		onu_us_pause_dump, NULL, NULL}
};

STATIC void onu_proc_entry_create(struct proc_dir_entry *parent_node,
				  struct proc_entry *proc_entry)
{
		memset(&proc_entry->ops, 0, sizeof(struct proc_ops));

	if (proc_entry->single_callback) {
		proc_entry->ops.proc_open = onu_proc_single_open_island;
		proc_entry->ops.proc_release = single_release;
	} else {
		proc_entry->ops.proc_open = onu_proc_open_island;
		proc_entry->ops.proc_release = onu_proc_release;
	}

	proc_entry->ops.proc_read = onu_proc_read_island;
	proc_entry->ops.proc_lseek = onu_proc_lseek_island;

	proc_create_data(proc_entry->name,
			 (S_IFREG | S_IRUGO),
			 parent_node, &proc_entry->ops, proc_entry);
}

/**
   Initialize and install the proc entry

   \return
   -1 or 0 on success

   \remarks
   Called by the kernel.
*/
STATIC int onu_proc_install(void)
{
	struct proc_dir_entry *driver_proc_node;

	driver_proc_node = proc_mkdir("driver/" ONU_NAME, NULL);
	if (driver_proc_node != NULL) {
		int i;
		for (i = 0; i < ARRAY_SIZE(proc_entries); i++)
			onu_proc_entry_create(driver_proc_node,
					      &proc_entries[i]);
	} else {
		ONU_DEBUG_ERR("cannot create proc entry");
		return -1;
	}
	return 0;
}
#endif

/* As long as the idx is different from different interrupt calls
   we may not protect this function from concurrent
   interrupts to minimize the time where interrupts are disabled. */
STATIC __always_inline uint32_t isr_statistics_update(int idx, uint32_t start)
{
	const uint32_t dt = get_cp0_count() - start;

	if (dt > onu_irq_tbl[idx].max_ticks)
		onu_irq_tbl[idx].max_ticks = dt;
	return dt;
}

struct onu_lofev onu_lofev;
struct onu_o1 onu_o1;
struct onu_o1_rec onu_o1_rec[2];
uint8_t onu_o1_cur;

static __always_inline void onu_lofev_primary_note(const struct onu_control *c)
{
	const uint32_t dsistat = onu_lofev.dsistat_rd;
	struct onu_lofev_lof *e = &onu_lofev.lof[(onu_lofev.lof_n - 1) & (ONU_LOFEV_LOF_N - 1)];

	if (dsistat & GTC_DSISTAT_1_GTCLOF) {
		if (!onu_lofev.lof_open) {
			const uint32_t n = onu_lofev.lof_n++;

			e = &onu_lofev.lof[n & (ONU_LOFEV_LOF_N - 1)];
			onu_lofev_wbegin(&e->ver);
			e->num = n + 1;
			e->first = onu_lofev.pass_t;
			e->clear.cnt = 0;
			e->clear.jif = 0;
			e->cleared = 0;
			e->dsistat = dsistat;
			e->dsstat = onu_lofev.dsstat_rd;
			e->seen = 1;
			e->state = (uint8_t)c->ploam_ctx.curr_state;
			onu_lofev_wend(&e->ver);
			onu_lofev.lof_open = 1;
		} else if (e->seen != 0xffff) {
			onu_lofev_wbegin(&e->ver);
			e->seen++;
			onu_lofev_wend(&e->ver);
		}
	} else if (onu_lofev.lof_open) {
		onu_lofev_wbegin(&e->ver);
		e->clear = onu_lofev.pass_t;
		e->cleared = 1;
		onu_lofev_wend(&e->ver);
		onu_lofev.lof_open = 0;
	}
}

STATIC irqreturn_t onu_isr_gtc_ds_primary(int irq, void *ctrl)
{
	struct onu_control *c = (struct onu_control *)ctrl;

	(void)onu_gtc_ds_ploam_handle(c);
	onu_synce_gtc_lof_handle(c);
	gtc_downstream_imask_set(c->ploam_ctx.dsimask &
				 GTC_DSIMASK_1_RXDAT);
	onu_lofev_primary_note(c);
	return IRQ_WAKE_THREAD;
}

STATIC irqreturn_t onu_isr_gtc_ds(int irq, void *ctrl)
{
	struct onu_control *c = (struct onu_control *)ctrl;
	uint32_t t, state, dt;

	onu_gtc_ds_ploam_loss_handle(c);

	t = get_cp0_count();
	state = (uint32_t)c->ploam_ctx.curr_state;

	onu_lofev.thr_task = current;
	onu_lofev.thr_cnt = t;

	/* runs as the line's thread_fn (process context) -- no local_irq_save */
	onu_gtc_ds_handle(c, ONU_MAX_TIMER);

	gtc_downstream_imask_set(c->ploam_ctx.dsimask);

	dt = isr_statistics_update(0, t);
	if (state < ARRAY_SIZE(onu_gtc_ds_state_max) && dt > onu_gtc_ds_state_max[state])
		onu_gtc_ds_state_max[state] = dt;

	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_gtc_us(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();

	gtc_us_handle((struct onu_control *)ctrl);

	isr_statistics_update(1, t);

	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_iqm(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();
	uint32_t irnicr = iqm_r32(irnicr);

	if (irnicr & IQM_IRNCR_QF7)
		onu_gpe_omci_handle((struct onu_control *)ctrl);
	isr_statistics_update(2, t);

	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_link(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();

	onu_gpe_omci_handle((struct onu_control *)ctrl);

	isr_statistics_update(6, t);

	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_sce(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();
	uint32_t istat[4];

	(void)irq;
	(void)ctrl;

	sce_istat_get(istat);
	if (istat[2] & (1u << 28))
		(void)psm_event_set(1);

	isr_statistics_update(7, t);
	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_fsqm(int irq, void *dev_id)
{
	(void)irq;
	(void)dev_id;
	fsqm_irq_handle(0);
	return IRQ_HANDLED;
}

STATIC irqreturn_t onu_isr_fsqm_err(int irq, void *dev_id)
{
	(void)irq;
	(void)dev_id;
	fsqm_irq_handle(1);
	return IRQ_HANDLED;
}

#define ONU_PRE_WDT_POLL_MS 1000
static DEFINE_SPINLOCK(onu_pre_wdt_lock);
static struct hrtimer onu_pre_wdt_timer;
static bool onu_pre_wdt_live;			/* the poll may be armed and may unmask the line */
static unsigned int onu_pre_wdt_virq;		/* the line, recorded by its first run */
static bool onu_pre_wdt_open;			/* an episode is open: the line is masked by us */
static bool onu_pre_wdt_refired;		/* the line fired since the poll last unmasked it */
static unsigned long onu_pre_wdt_t0;		/* jiffies at the episode's first fire */
static unsigned int onu_pre_wdt_episodes;	/* since module load */

STATIC irqreturn_t onu_isr_pre_wdt(int irq, void *dev_id)
{
	unsigned long flags;
	unsigned int n = 0;
	bool arm;

	(void)dev_id;
	disable_irq_nosync(irq);
	spin_lock_irqsave(&onu_pre_wdt_lock, flags);
	onu_pre_wdt_virq = irq;
	onu_pre_wdt_refired = true;
	if (!onu_pre_wdt_open) {
		onu_pre_wdt_open = true;
		onu_pre_wdt_t0 = jiffies;
		n = ++onu_pre_wdt_episodes;
	}
	arm = onu_pre_wdt_live;
	if (arm)
		hrtimer_start(&onu_pre_wdt_timer, ms_to_ktime(ONU_PRE_WDT_POLL_MS), HRTIMER_MODE_REL_PINNED_SOFT);	/* gpon cpu0 island */
	spin_unlock_irqrestore(&onu_pre_wdt_lock, flags);
	if (n) {
		/* the episode's start: 7.5.1's own print and stack dump */
		ONU_DEBUG_ERR("onu_isr_pre_watchdog called");
		dump_stack();
	}
	return IRQ_HANDLED;
}

static enum hrtimer_restart onu_pre_wdt_poll(struct hrtimer *t)
{
	unsigned long flags;
	unsigned int irq = 0, n = 0, ms = 0;

	spin_lock_irqsave(&onu_pre_wdt_lock, flags);
	if (onu_pre_wdt_live && onu_pre_wdt_open) {
		if (!onu_pre_wdt_refired) {
			/* unmasked for a whole period and it did not fire: the watchdog was pinged */
			onu_pre_wdt_open = false;
			n = onu_pre_wdt_episodes;
			ms = jiffies_to_msecs(jiffies - onu_pre_wdt_t0);
		} else {
			irq = onu_pre_wdt_virq;
			onu_pre_wdt_refired = false;	/* cleared BEFORE the unmask: a fire at enable_irq() sets it again */
			hrtimer_forward_now(t, ms_to_ktime(ONU_PRE_WDT_POLL_MS));	/* before the unmask: the handler may re-arm */
		}
	}
	spin_unlock_irqrestore(&onu_pre_wdt_lock, flags);
	if (n)
		ONU_DEBUG_ERR("watchdog pre-warning #%u cleared after %u ms", n, ms);
	if (!irq)
		return HRTIMER_NORESTART;
	enable_irq(irq);	/* still asserted -> the handler runs again now, quietly */
	return HRTIMER_RESTART;
}

STATIC irqreturn_t onu_isr_tmu(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();
	uint32_t irnicr = tmu_r32(irnicr);

	onu_gpe_egress_cpu_port_handle((struct onu_control *)ctrl, irnicr);

	isr_statistics_update(3, t);

	return IRQ_HANDLED;
}

#if defined(INCLUDE_SCE_DEBUG)
STATIC irqreturn_t onu_isr_config_break(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();
	uint32_t vm_group;
	uint32_t pc;
	uint32_t tid;
	struct sce_break_point sce_break_point;
	struct onu_control *ctrl_ = (struct onu_control *)ctrl;

	sce_fw_pe_break_check(&vm_group);

	for (tid = 0; tid < ctrl_->num_pe*4; ++tid) {
		if (vm_group & (0x1 << tid)) {
			sce_fw_pe_pc_get(tid, &pc);
			sce_break_point.tid = tid;
			sce_break_point.addr = pc;
			event_add(ctrl_, ONU_EVENT_SCE_BP_REACHED,
				  &sce_break_point,
				  sizeof(sce_break_point));
		}
	}

	isr_statistics_update(4, t);

	return IRQ_HANDLED;
}
#else
STATIC irqreturn_t onu_isr_config_break(int irq, void *ctrl)
{
	(void)irq;
	(void)ctrl;

	return IRQ_HANDLED;
}
#endif

STATIC irqreturn_t onu_isr_tod(int irq, void *ctrl)
{
	uint32_t t = get_cp0_count();

	tod_isr_handle();

	isr_statistics_update(5, t);

	tod_w32(tod_r32(irncr), irncr);
	return IRQ_HANDLED;
}


STATIC enum hrtimer_restart onu_timer_handler(struct hrtimer *t)
{
	struct onu_timer_slot *slot = container_of(t, struct onu_timer_slot, timer);
	unsigned long timer_no = slot - onu_timer;
	uint32_t num = timer_no & 0xFFFF;
	struct onu_control *ctrl = &onu_control[timer_no >> 16];
	uint32_t t0, dt;

	if (slot->stale) {
		slot->stale = false;
		return HRTIMER_NORESTART;
	}

	if (onu_timer_deferred[num]) {
		complete(&slot->done);
		return HRTIMER_NORESTART;
	}

	t0 = get_cp0_count();
	onu_timer_exec(ctrl, num);
	dt = get_cp0_count() - t0;
	if (slot->max_run < dt)
		slot->max_run = dt;
	return HRTIMER_NORESTART;
}

STATIC int onu_timer_thread(void *arg)
{
	unsigned long timer_no = (unsigned long)arg;
	uint32_t num = timer_no & 0xFFFF;
	struct onu_control *ctrl = &onu_control[timer_no >> 16];
	struct onu_timer_slot *slot = &onu_timer[num];
	uint32_t t0, dt;

	ONU_DEBUG_MSG("Timer-%d thread started...", num);

	for (;;) {
		if (wait_for_completion_interruptible(&slot->done))
			break;
		if (kthread_should_stop() || slot->stop)
			break;

		t0 = get_cp0_count();
		onu_timer_exec(ctrl, num);
		dt = get_cp0_count() - t0;
		if (slot->max_run < dt)
			slot->max_run = dt;
	}

	ONU_DEBUG_MSG("Timer-%d thread stopped", num);

	while (!kthread_should_stop()) {
		set_current_state(TASK_INTERRUPTIBLE);
		schedule();
	}
	__set_current_state(TASK_RUNNING);

	return 0;
}

STATIC void onu_timer_threads_stop(void)
{
	uint32_t i;

	for (i = 0; i < ONU_MAX_TIMER; i++) {
		unsigned long irqf;

		local_irq_save(irqf);
		onu_timer[i].live = false;
		local_irq_restore(irqf);
		hrtimer_cancel(&onu_timer[i].timer);

		if (!onu_timer[i].task)
			continue;

		onu_timer[i].stop = true;
		complete(&onu_timer[i].done);
		kthread_stop(onu_timer[i].task);
		onu_timer[i].task = NULL;
	}
}

STATIC void onu_irq_mask_set(uint32_t mask)
{
	int res = -1;
	bool force_free = mask == 0 ? true : false;
	uint32_t i;


	/* map the table's falcon hardware IRQ numbers through the ICU
	   irqdomain once (virq != hwirq; request_irq of an unmapped number fails) */
	{
		static bool mapped;

		if (!mapped) {
			struct device_node *np =
				of_find_compatible_node(NULL, NULL, "lantiq,icu");
			struct irq_domain *dom = np ? irq_find_host(np) : NULL;
			unsigned int v;

			for (i = 0; i < ARRAY_SIZE(onu_irq_tbl); i++) {
				v = dom ? irq_create_mapping(dom,
						onu_irq_tbl[i].irq_num) : 0;
				if (v)
					onu_irq_tbl[i].irq_num = v;
			}
			of_node_put(np);
			mapped = true;
		}
	}

	for (i = 0; i < ARRAY_SIZE(onu_irq_tbl); i++) {
		if ((1 << i) & mask) {
			if (onu_irq_tbl[i].installed == false) {
				ONU_DEBUG_MSG("request irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
				res = request_threaded_irq(onu_irq_tbl[i].irq_num,
					     onu_irq_tbl[i].irq_prim,
					     onu_irq_tbl[i].irq_hndl,
					     (onu_irq_tbl[i].irq_prim ? 0 : IRQF_ONESHOT) | IRQF_NOBALANCING,
					     onu_irq_tbl[i].irq_name,
					     &onu_control[0]);
				if (res) {
					printk(KERN_ERR DEBUG_PREFIX
						"Failed to request %s IRQ\n",
						onu_irq_tbl[i].irq_name);
				} else {
					onu_irq_tbl[i].installed = true;
				}
			} else {
				if (onu_irq_tbl[i].enabled == false) {
					ONU_DEBUG_MSG("enable irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
					enable_irq(onu_irq_tbl[i].irq_num);
				}
			}
			/* enabled only if the line is ours: a failed request is retried the next time the bit is set */
			onu_irq_tbl[i].enabled = onu_irq_tbl[i].installed;
		} else {
			if (force_free) {
				if (onu_irq_tbl[i].installed) {
					ONU_DEBUG_MSG("free irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
					free_irq(onu_irq_tbl[i].irq_num,
							&onu_control[0]);
					onu_irq_tbl[i].installed = false;
				}
			} else {
				if (onu_irq_tbl[i].enabled) {
					ONU_DEBUG_MSG("disable irq: %d %s",
						onu_irq_tbl[i].irq_num,
						onu_irq_tbl[i].irq_name);
					disable_irq(onu_irq_tbl[i].irq_num);
				}
			}
			onu_irq_tbl[i].enabled = false;
		}
	}
}

void onu_irq_enable(struct onu_control *ctrl, uint32_t mask)
{
	if (!ctrl)
		return;

	down(&ctrl->irq_mask_sema);
	ctrl->irq_enabled_mask = mask;
	onu_irq_mask_set(ctrl->irq_enabled_mask);
	up(&ctrl->irq_mask_sema);
}

void onu_irq_add(struct onu_control *ctrl, uint32_t mask)
{
	if (!ctrl)
		return;

	down(&ctrl->irq_mask_sema);
	ctrl->irq_enabled_mask = (ctrl->irq_enabled_mask) | mask;
	onu_irq_mask_set(ctrl->irq_enabled_mask);
	up(&ctrl->irq_mask_sema);
}

void onu_irq_remove(struct onu_control *ctrl, uint32_t mask)
{
	if (!ctrl)
		return;

	down(&ctrl->irq_mask_sema);
	ctrl->irq_enabled_mask = (ctrl->irq_enabled_mask) & (~mask);
	onu_irq_mask_set(ctrl->irq_enabled_mask);
	up(&ctrl->irq_mask_sema);
}

void onu_udelay(uint32_t u_sec)
{
	udelay(u_sec);
}

static __always_inline ktime_t onu_timer_expiry(uint32_t timeout)
{
	uint32_t q = timeout * HZ / 1000;
	u64 now = ktime_get_ns();
	u32 phase;

	div_u64_rem(now, TICK_NSEC, &phase);
	q += (q == 0);			/* 3.10's `expires == jiffies' fires on the next tick */
	return ns_to_ktime(now - phase + (u64)q * TICK_NSEC);
}

/**
   Start ONU timer

   \param timer_no Timer Index
   \param timeout  Timeout in mseconds.
*/
void onu_timer_start(const uint32_t timer_no, uint32_t timeout)
{
	struct onu_timer_slot *slot = &onu_timer[timer_no];
	ktime_t expiry = onu_timer_expiry(timeout);
	unsigned long irqf;
	bool pending = false;

	/*printk("start timer %d" ONU_CRLF, timer_no); */
	local_irq_save(irqf);
	if (slot->live) {
		pending = hrtimer_is_queued(&slot->timer) && !slot->stale;
		if (!pending) {
			slot->stale = false;
			hrtimer_start(&slot->timer, expiry, HRTIMER_MODE_ABS_PINNED_SOFT);	/* gpon cpu0 island: armed there, fires there */
		}
	}
	local_irq_restore(irqf);
	if (pending)
		printk(KERN_ERR "timer %d is pending" ONU_CRLF, timer_no);
}

/**
   Stop Timer

   \param timer_no Timer Index
*/
void onu_timer_stop(const uint32_t timer_no)
{
	struct onu_timer_slot *slot = &onu_timer[timer_no];
	unsigned long irqf;

	/*printk("stop timer %d" ONU_CRLF, timer_no); */
	local_irq_save(irqf);
	if (slot->live && hrtimer_try_to_cancel(&slot->timer) < 0 &&
	    hrtimer_is_queued(&slot->timer))
		slot->stale = true;
	local_irq_restore(irqf);
}

/*
 * This helper function is required for accessing the count register.
 */
static uint32_t get_cp0_count(void)
{
	return read_c0_count();
}

/**
   Retrieve pseudo random number within a specified range

   \param range_min   lowest value
   \param range_max   highest value
*/
uint32_t onu_random_get(const uint32_t range_min,
			const uint32_t range_max)
{
	return (get_cp0_count() % range_max);
}

void onu_random_bytes_get(void *buf, const uint32_t len)
{
	get_random_bytes(buf, len);
}

int32_t onu_spin_lock_init(onu_lock_t *id, const char *p_name)
{
	id->max_hold = 0;
	id->name = p_name;
	id->worst = NULL;
	id->count = 0;
	id->ctx_flags = 0;
	return 0;
}

int32_t onu_spin_lock_delete(onu_lock_t *id)
{
	return 0;
}

int32_t onu_spin_lock_get(onu_lock_t *id, uint32_t mode, ulong_t *flags)
{
	(void)flags;

	gpon_island_assert("onu_spin_lock_get");

	switch (mode) {
	case ONU_LOCK_MODE_NONE:
		id->stamp = get_cp0_count();
		return 0;
	case ONU_LOCK_MODE_BH:
		local_bh_disable();
		id->stamp = get_cp0_count();
		return 0;
	default:
		return -1;
	}
}

static uint32_t onu_context_flag_get(void)
{
	const uint32_t pc = (uint32_t)preempt_count();

	if (pc & 0x03FF0000u)
		return 2;
	if (pc & 0x0000FF00u)
		return 4;
	if (pc & 0x07FFFF00u)
		return 8;
	return 1;
}

int32_t (onu_spin_lock_release)(onu_lock_t *id, uint32_t mode, ulong_t flags,
				const char *name)
{
	uint32_t held;

	(void)flags;

	held = get_cp0_count() - id->stamp;
	if (id->max_hold < held) {
		id->max_hold = held;
		id->worst = name;
	}
	id->count++;
	id->ctx_flags |= onu_context_flag_get();

	switch (mode) {
	case ONU_LOCK_MODE_NONE:
		return 0;
	case ONU_LOCK_MODE_BH:
		local_bh_enable();
		return 0;
	default:
		return -1;
	}
}

STATIC inline void onu_message_add(struct sk_buff *skb, char *msg)
{
	char *scratch;
	scratch = skb_put(skb, strlen(msg) + 1);
	sprintf(scratch, msg);
}

void onu_hot_plug_state(const uint32_t state, const uint32_t old_state)
{
	struct sk_buff *skb;
	char buf[128];
	u64 seq;
	size_t len;
	char *scratch;

	len = strlen("0") + 2;
	skb = alloc_skb(len + 2048, GFP_KERNEL);
	if (!skb)
		return;

	scratch = skb_put(skb, len);
	sprintf(scratch, "%d@", state);
	onu_message_add(skb, "HOME=/");
	onu_message_add(skb, "PATH=/sbin:/bin:/usr/sbin:/usr/bin");
	onu_message_add(skb, "SUBSYSTEM=gpon");
	onu_message_add(skb, "DEVICENAME=onu0");
	onu_message_add(skb, "DEVPATH=onu0");
	snprintf(buf, 128, "STATE=%d", state);
	onu_message_add(skb, buf);
	snprintf(buf, 128, "OLD_STATE=%d", old_state);
	onu_message_add(skb, buf);
	seq = uevent_next_seqnum();
	snprintf(buf, 128, "SEQNUM=%llu", (unsigned long long)seq);
	onu_message_add(skb, buf);

	NETLINK_CB(skb).dst_group = 1;
	broadcast_uevent(skb, 0, 1, GFP_KERNEL);
}

uint8_t *firmware_data;
uint32_t *firmware_len;

int onu_pe_fw_load(const char *name, struct onu_fw *pe_fw)
{
#ifdef PE_FW_SIMULATION
	(void) name;
	(void) pe_fw;

	return 0;
#else
	int ret = 0;
	const struct firmware *fw;
	char dirname[96];

	if (dev[0] == NULL) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading firmware (device invalid)\n");
		return -2;
	}
	snprintf(dirname, sizeof(dirname), "sfu/%s", name);

	if (request_firmware(&fw, dirname, dev[0])) {
		if (!pe_fw->bin || !pe_fw->len) {
			return -3;
		} else {
			/* use the provided firmware*/
			return 0;
		}
	} else {
		onu_fw_release(pe_fw);
	}

	if (fw->size <= PE_FW_HEADER_SIZE) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading firmware (invalid firmware binary)\n");
		release_firmware(fw);
		return -4;
	}

	pe_fw->len = fw->size;
	pe_fw->bin = (uint8_t *)vmalloc(pe_fw->len);

	if (pe_fw->bin) {
		memcpy(pe_fw->bin, fw->data, pe_fw->len);
		strncpy(pe_fw->fw_name, name, ONU_PE_FIRMWARE_NAME_MAX);
	} else {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading firmware (allocate %d bytes)\n",
		       pe_fw->len);
		memset(pe_fw, 0, sizeof(*pe_fw));
		ret = -1;
	}

	release_firmware(fw);

	return ret;
#endif
}

int onu_pe_fw_info_load(const struct onu_fw *pe_fw, struct pe_fw_info *info)
{
	uint32_t opt_hdr_len;
	uint8_t *opt_hdr;
	unsigned long flags = 0;

	if (info->opt_hdr)
		return -1;

	strncpy(info->fw_name, pe_fw->fw_name, ONU_PE_FIRMWARE_NAME_MAX);

	info->flags[0] = ((uint32_t*)pe_fw->bin)[PE_FW_FLAG0_OFFSET_WORD];
	info->flags[1] = ((uint32_t*)pe_fw->bin)[PE_FW_FLAG1_OFFSET_WORD];

	opt_hdr_len = info->flags[0] & PE_FW_FLAG0_OPT_HEADER_MASK ?
		   ((uint32_t*)pe_fw->bin)[PE_FW_OPT_HDR_LEN_OFFSET_WORD] : 0;

	memcpy(&info->ver, pe_fw->bin, 4);

	if (!opt_hdr_len)
		return 0;

	if (opt_hdr_len % sizeof(uint32_t))
		return -1;

	if (opt_hdr_len > pe_fw->len - PE_FW_HEADER_SIZE)
		return -1;

	opt_hdr = vmalloc(opt_hdr_len);

	if (!opt_hdr) {
		printk(KERN_ERR DEBUG_PREFIX
			" Error alloc opt header (allocate %d bytes)\n",
				opt_hdr_len);
		return -2;
	} else {
		onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);
		info->opt_hdr_len = opt_hdr_len;
		info->opt_hdr = opt_hdr;
		memcpy(info->opt_hdr, pe_fw->bin + PE_FW_HEADER_SIZE,
		       info->opt_hdr_len);
		onu_spin_lock_release(&mailbox_lock, ONU_LOCK_MODE_NONE, flags);
	}

	return 0;
}

void onu_pe_fw_info_release(struct pe_fw_info *info)
{
	unsigned long flags = 0;

	onu_spin_lock_get(&mailbox_lock, ONU_LOCK_MODE_NONE, &flags);

	if (info->opt_hdr && info->opt_hdr_len)
		vfree(info->opt_hdr);
	memset(info, 0, sizeof(*info));

	onu_spin_lock_release(&mailbox_lock, ONU_LOCK_MODE_NONE, flags);
}

void onu_fw_release(struct onu_fw *pe_fw)
{
	if (pe_fw->bin)
		vfree(pe_fw->bin);
	memset(pe_fw, 0, sizeof(*pe_fw));
}

int onu_microcode_load(struct onu_control *ctrl, const char *name)
{
	const struct firmware *fw;

#ifdef PE_FW_SIMULATION
	return 0;
#else
	char dirname[96];

	if (dev[0] == NULL) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading microcode (device invalid)\n");
		return -2;
	}
	snprintf(dirname, sizeof(dirname), "sfu/%s", name);
	if (request_firmware(&fw, dirname, dev[0])) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading microcode %s (microcode not available)\n",
		       dirname);
		return -3;
	}
	if (fw->size < 32 || fw->size >= ONU_MAX_COP_SIZE) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading microcode (invalid microcode binary)\n");
		release_firmware(fw);
		return -4;
	}

	memcpy(ctrl->cop_microcode_bin, fw->data, fw->size);
	ctrl->cop_microcode_len = fw->size;

	release_firmware(fw);

	return 0;
#endif
}

static unsigned int gphy_firmware_version_get(const uint8_t *data,
					      size_t data_len,
					      uint8_t *version,
					      size_t version_len)
{
	size_t i, version_pos;
	int begin_found = 0;

	for (i = 0; i + 2 < data_len; i++) {
		if (data[i] == 0x7E &&
		    data[i + 1] == 0x81 &&
		    data[i + 2] == 0x7E) {
			begin_found = 1;
			version_pos = 0;
			i += 2;
		} else if (data[i] == 0x81 &&
		    data[i + 1] == 0x7E &&
		    data[i + 2] == 0x81) {
			if (begin_found)
				return version_pos;
		} else {
			if (begin_found && version_pos < version_len)
				version[version_pos++] = data[i];
		}
	}

	return 0;
}

static int gphy_firmware_download(struct onu_control *ctrl,
				  const char *name,
				  int check_version)
{
	const char *error_cause = NULL;
	const struct firmware *fw;
	uint32_t load_offset = (16 << 10); /* gphy needs 16k alignment */
	uint8_t version[ONU_GPHY_FIRMWARE_VERSION_MAX];

	if (ctrl->lan_gphy_fw_ram_addr) {
		error_cause = "already loaded";
		goto error_out;
	}

	if (dev[0] == NULL) {
		error_cause = "device invalid";
		goto error_out;
	}

	if (request_firmware(&fw, name, dev[0])) {
		error_cause = "no firmware";
		goto error_out;
	}

	if (fw->size < 8) {
		error_cause = "invalid binary";
		goto error_release;
	}

	if (fw->size > (48 << 10)) {
		error_cause = "invalid binary size (too big)";
		goto error_release;
	}

	if (check_version) {
		if (gphy_firmware_version_get(fw->data, fw->size,
					      version, sizeof(version))) {
			if (memcmp(version, "PHY_1V5", 7) != 0 &&
			    memcmp(version, "PHY_1V6", 7) != 0) {
				error_cause = "wrong firmware device";
				goto error_release;
			}
			memcpy(ctrl->lan_gphy_fw_version, version, sizeof(version));
		}
	}

	/* copy firmware data*/
	memcpy((void*)(ONU_SBS0RAM_BASE | load_offset), fw->data, fw->size);
	ctrl->lan_gphy_fw_ram_addr = (ONU_SBS0RAM_BASE | load_offset);

	printk(KERN_INFO DEBUG_PREFIX " GPHY Firmware loaded into RAM (%s)\n", name);

error_release:
	release_firmware(fw);

error_out:
	if (error_cause) {
		printk(KERN_ERR DEBUG_PREFIX
		       " Error loading GPHY firmware '%s' (%s)\n",
		       name, error_cause);
		return -1;
	}

	return 0;
}

int onu_gphy_firmware_download(struct onu_control *ctrl, const char *name)
{
	int ret;

	ret = gphy_firmware_download(ctrl, name, 1);

	return ret;
}

static void *onu_map_shared(const unsigned long addr, const unsigned long size, const char *name)
{
	unsigned long phys_addr = (addr & ~KSEG1);
	void *ptr = ioremap(phys_addr, size);

	if (!ptr)
		printk(KERN_ERR DEBUG_PREFIX " Error in ioremap (%s at 0x%08lX)\n", name, phys_addr);
	return ptr;
}

static struct { unsigned long start, size; } onu_region[40];
static unsigned int onu_region_n;

void * onu_probe(const unsigned long addr, const unsigned long size,
		 const char *name)
{
	struct resource *ioarea;
	void *ptr;
	unsigned long phys_addr = (addr & ~KSEG1);

	ioarea = request_mem_region(phys_addr, size, name);
	if (!ioarea) {
		printk(KERN_WARNING DEBUG_PREFIX
			" Requesting mem reqion failed (%s at 0x%08lX), "
			"try anyway\n", name, phys_addr);

		/* WORKAROUND: try to remap even if request has failed! */
		ptr = ioremap(phys_addr, size);
		if (!ptr) {
			printk(KERN_ERR DEBUG_PREFIX
				" Error in ioremap (%s at 0x%08lX)\n",
				name, phys_addr);
			return NULL;
		} else
			return ptr;
	}
	ptr = ioremap(ioarea->start, resource_size(ioarea));
	if (!ptr)
		goto err_release_mem_region;
	if (onu_region_n < ARRAY_SIZE(onu_region)) {
		onu_region[onu_region_n].start = phys_addr;
		onu_region[onu_region_n].size = size;
		onu_region_n++;
	}
	return ptr;

err_release_mem_region:
	printk(KERN_ERR DEBUG_PREFIX " Error probing mem reqion (%s)\n", name);
	release_mem_region(phys_addr, size);
	return NULL;
}

u32 onu_gpon_link_status_get(void)
{
	return onu_control[0].ploam_ctx.curr_state == PLOAM_STATE_O5 ? 1 : 0;
}

u32 onu_gpon_packet_count_get(const u8 rx)
{
	if(rx) {
		struct gpe_cnt_ictrlg_val rx;
		ictrlg_counter_get(&rx);
		return rx.rx_gem_frames_total;
	} else {
		struct gpe_cnt_octrlg_val tx;
		octrlg_counter_get(&tx);
		return tx.tx_gem_frames_total;
	}
	return 0;
}

u32 onu_mac_link_status_get(const u8 idx)
{
	if (idx >= ONU_GPE_MAX_ETH_UNI)
		return 0;
	return onu_control[0].lan_link_status[idx].up;
}

u32 onu_mac_packet_count_get(const u8 idx, const u8 rx)
{
	if (onu_control[0].lan_link_status[idx].up)
		return rx ? ictrll_pcnt_get(3 - idx) : octrll_pcnt_get(3 - idx);
	else
		return 0;
}

void onu_time_to_tm(uint32_t totalsecs, int offset, struct onu_tm *result)
{
	struct tm tm_time;

	time64_to_tm((time64_t)totalsecs, offset, &tm_time);

	result->tm_sec 	= (uint8_t)tm_time.tm_sec;
	result->tm_min 	= (uint8_t)tm_time.tm_min;
	result->tm_hour = (uint8_t)tm_time.tm_hour;
	result->tm_mday = (uint8_t)tm_time.tm_mday;
	result->tm_mon 	= (uint8_t)(tm_time.tm_mon + 1);
	result->tm_year = (uint16_t)(tm_time.tm_year + 1900);
	result->tm_wday = (uint8_t)tm_time.tm_wday;
	result->tm_yday = (uint16_t)tm_time.tm_yday;
}

unsigned long onu_elapsed_time_sec_get(unsigned long ref)
{
	unsigned long time_sec = jiffies / HZ;

	return time_sec >= ref ? time_sec - ref :
				 (ULONG_MAX/HZ - ref) + time_sec;
}

#ifdef INCLUDE_CLI_SUPPORT
char *onu_strsep(char **stringp, const char *delim)
{
	return strsep(stringp, delim);
}
#endif

static int onu_die_notify(struct notifier_block *self, unsigned long cmd,
			  void *ptr)
{
	struct die_args *args = (struct die_args *)ptr;
	struct pt_regs *regs = args->regs;

	if (regs->cp0_status & ST0_NMI)
		printk(KERN_ERR DEBUG_PREFIX " NMI!\n");

	/* return NOTIFY_STOP to don't call further notifiers */
	return NOTIFY_DONE;
}

static struct notifier_block onu_die_notifier = {
	.notifier_call = onu_die_notify,
};

/**
   Initialize the driver module.

   \return
   - 0 on success
   - Error code

   \remarks
   Called by the kernel.
*/
static unsigned int onu_aux_virq[3];
static unsigned int onu_aux_virq_n;

static void __init onu_aux_irq_request(unsigned int hwirq, irq_handler_t handler,
				       unsigned long flags, const char *name)
{
	struct device_node *np = of_find_compatible_node(NULL, NULL, "lantiq,icu");
	struct irq_domain *dom = np ? irq_find_host(np) : NULL;
	unsigned int virq = dom ? irq_create_mapping(dom, hwirq) : 0;

	of_node_put(np);
	if (!virq)
		return;
	if (request_threaded_irq(virq, handler, NULL, flags | IRQF_ONESHOT | IRQF_NOBALANCING,	/* gpon cpu0 island */
				 name, NULL) == 0 &&
	    onu_aux_virq_n < ARRAY_SIZE(onu_aux_virq))
		onu_aux_virq[onu_aux_virq_n++] = virq;
}

/* #68/950: the pin-select platform drivers live with the rest of the pinctrl layer in
   drv_onu_gpe.c, next to its consumers (onu_gpio005_mode_set / onu_asc1_pin_enable /
   onu_asc0_pin_function_set). Declared here in the extern style this file already uses for
   cross-TU symbols (cf. common_function_table, psm_func_tbl). */
extern int onu_pinctrl_drivers_register(void);
extern void onu_pinctrl_drivers_unregister(void);
extern void lan_netdev_os_exit(void);

int __init onu_init(void)
{
	int res = 0, i, j;

	printk(KERN_INFO "%s" ONU_CRLF, &onu_whatversion[4]);
	printk(KERN_INFO "Peter-Pon driver " PP_DRIVER_REV " (a port of the 7.5.1.0 driver above)" ONU_CRLF);

	onu_debug_lvl = ONU_DBG_ERR;

	(void)onu_pinctrl_drivers_register();

	reg_dump_enable = 0;

	if (onu_ioctl_check() != 0) {
		ONU_DEBUG_ERR("IOCTL consistency check failed");
		res = -5;
		goto out;
	}

	major_number = register_chrdev(0, ONU_NAME, &onu_fops);
	if (!major_number) {
		ONU_DEBUG_ERR("can't get major number");
		res = -ENODEV;
		goto out;
	}

	gpon_class = class_create("gpondev");
	if (IS_ERR(gpon_class)) {
		res = PTR_ERR(gpon_class);
		ONU_DEBUG_ERR("can't create class");
		goto out_unreg_chrdev;
	}

	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		dev[i] = device_create(gpon_class, NULL, MKDEV(major_number, i),
				       NULL, "onu%d", i);
		if (IS_ERR(dev[i])) {
			res = PTR_ERR(dev[i]);
			goto out_destroy_devices;
		}
	}

	memset(onu_control, 0x00, sizeof(onu_control));

	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		sema_init(&onu_control[i].cnt_lock, 1);
		sema_init(&onu_control[i].gpe_fwd_lock, 1);
	}

	for (i = 0; i < ARRAY_SIZE(onu_reg_tbl); i++) {
		*onu_reg_tbl[i].reg = onu_reg_tbl[i].shared
			? onu_map_shared(onu_reg_tbl[i].base, onu_reg_tbl[i].size, onu_reg_tbl[i].name)
			: onu_probe(onu_reg_tbl[i].base, onu_reg_tbl[i].size, onu_reg_tbl[i].name);
		if (*onu_reg_tbl[i].reg == NULL) {
			res = -ENOMEM;
			goto out_release_regions;
		}
	}

	onu_aux_irq_request(FALCON_IRQ_FSQM, onu_isr_fsqm,
			    IRQF_PROBE_SHARED, "fsqm");
	onu_aux_irq_request(FALCON_IRQ_FSQM_ERR, onu_isr_fsqm_err,
			    IRQF_PROBE_SHARED, "fsqm_err");
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6,15,0))
	hrtimer_setup(&onu_pre_wdt_timer, onu_pre_wdt_poll, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
#else
	hrtimer_init(&onu_pre_wdt_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
	onu_pre_wdt_timer.function = onu_pre_wdt_poll;
#endif
	onu_pre_wdt_live = true;
	onu_aux_irq_request(FALCON_IRQ_PRE_WDT, onu_isr_pre_wdt, 0, "pre_wdt");

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	onu_proc_install();
#endif

	for (i = 0; i < ONU_MAX_TIMER; i++) {
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6,15,0))
		hrtimer_setup(&onu_timer[i].timer, onu_timer_handler, CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
#else
		hrtimer_init(&onu_timer[i].timer, CLOCK_MONOTONIC, HRTIMER_MODE_ABS_SOFT);
		onu_timer[i].timer.function = onu_timer_handler;
#endif
		onu_timer[i].stale = false;
		onu_timer[i].live = true;
		onu_timer[i].max_run = 0;
		onu_timer[i].stop = false;
		onu_timer[i].task = NULL;

		if (!onu_timer_deferred[i])
			continue;

		init_completion(&onu_timer[i].done);
		onu_timer[i].task = kthread_create(onu_timer_thread,
						   (void *)(unsigned long)i,
						   "timer/onu-%d", i);
		if (IS_ERR(onu_timer[i].task)) {
			onu_timer[i].task = NULL;
			continue;
		}
		gpon_island_kthread_bind(onu_timer[i].task);
		wake_up_process(onu_timer[i].task);
	}

	for (i = 0; i < ARRAY_SIZE(onu_global_lock_tbl); i++) {
		onu_lock_t *slot = onu_global_lock_tbl[i];

		slot->name = onu_global_lock_name[i];
		slot->max_hold = 0;
		slot->worst = NULL;
		slot->count = 0;
		slot->ctx_flags = 0;
	}

	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		/* cnt_lock is sema_init()ed above, right after the onu_control memset */
		sema_init(&onu_control[i].mdio_lock, 1);

		for (j = 0; j < ONU_GPE_MAX_ETH_UNI; j++)
			sema_init(&onu_control[i].lan_lock[j], 1);

		if (IFXOS_MutexInit(&onu_control[i].list_lock) != IFX_SUCCESS) {
			ONU_DEBUG_ERR("can't init list_lock mutex %d", i);
			continue;
		}
		if (IFXOS_MutexInit(&onu_control[i].omci_lock) != IFX_SUCCESS) {
			ONU_DEBUG_ERR("can't init omci_lock mutex %d", i);
			continue;
		}

		sema_init(&onu_control[i].irq_mask_sema, 1);
	}


	res = (int)gpe_capability_cache_init();
	if (res != 0) {
		ONU_DEBUG_ERR("GPE capability get failed, ret=%d", res);
		ONU_DEBUG_ERR("device %u init failed", 0);
		res = -ENODEV;
		goto out_stop_timer_threads;	/* the cache read the STATUS block through the mapped base */
	}

	res = psm_init(&onu_control[0]);
	if (res != 0) {
		ONU_DEBUG_ERR("PSM init failed, ret=%d", res);
		ONU_DEBUG_ERR("device %u init failed", 0);
		res = -ENODEV;
		goto out_stop_timer_threads;
	}

	onu_tod_pin_latch_probe();

	onu_pon_load_init();

#ifdef INCLUDE_CLI_SUPPORT
	onu_cli_init();
#endif

	onu_hot_plug_state(0, 0);

	register_die_notifier(&onu_die_notifier);

	optic_register_laser_age_update(octrlg_laser_ageupdate);
	optic_register_los_pin_update(onu_rssi_los_handle);
	onu_goodbye_init();

	return 0;

out_stop_timer_threads:
	while (onu_aux_virq_n)
		free_irq(onu_aux_virq[--onu_aux_virq_n], NULL);
	onu_timer_threads_stop();
#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	remove_proc_subtree("driver/" ONU_NAME, NULL);
#endif
out_release_regions:
	while (onu_region_n) {
		onu_region_n--;
		release_mem_region(onu_region[onu_region_n].start,
				   onu_region[onu_region_n].size);
	}
out_destroy_devices:
	for (i = 0; i < MAX_ONU_INSTANCES; i++)
		if (!IS_ERR_OR_NULL(dev[i]))
			device_destroy(gpon_class, MKDEV(major_number, i));
	class_destroy(gpon_class);
out_unreg_chrdev:
	unregister_chrdev(major_number, ONU_NAME);
out:
	onu_pinctrl_drivers_unregister();
	return res;
}

/**
   Clean up the module if unloaded.

   \remarks
   Called by the kernel.
*/
void __exit onu_exit(void)
{
	int i, j;
	char buf[64];
	struct onu_device *p_dev, *pDelete;

	onu_goodbye_exit();
	unregister_die_notifier(&onu_die_notifier);

	optic_register_laser_age_update(NULL);
	optic_register_los_pin_update(NULL);

	lan_netdev_os_exit();

	onu_irq_mask_set(0);
	onu_pon_load_exit();
	{
		unsigned long flags;

		spin_lock_irqsave(&onu_pre_wdt_lock, flags);
		onu_pre_wdt_live = false;
		spin_unlock_irqrestore(&onu_pre_wdt_lock, flags);
		hrtimer_cancel(&onu_pre_wdt_timer);
	}
	while (onu_aux_virq_n)
		free_irq(onu_aux_virq[--onu_aux_virq_n], NULL);

	psm_thread_stop();

	for (i = 0; i < MAX_ONU_INSTANCES; i++)
		device_destroy(gpon_class, MKDEV(major_number, i));

	unregister_chrdev(major_number, ONU_NAME);
	class_destroy(gpon_class);

	onu_timer_threads_stop();

	onu_pinctrl_drivers_unregister();

#ifdef INCLUDE_CLI_SUPPORT
	onu_cli_shutdown();
#endif

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
	for (i = 0; i < ARRAY_SIZE(proc_entries); i++) {
		sprintf(buf, "driver/" ONU_NAME "/%s", proc_entries[i].name);
		remove_proc_entry(buf, 0);
	}
	remove_proc_entry("driver/" ONU_NAME, 0);
#endif

	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		onu_control[i].run_worker = false;
		for (j = 0; j < onu_control[i].num_pe; j++)
			onu_pe_fw_info_release(&(onu_control[i].pe_fw[j]));
	}
	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		IFXOS_ThreadDelete(&onu_control[i].worker_ctx, 2000);
		if (IFXOS_MutexGet(&onu_control[i].list_lock) == IFX_SUCCESS) {
			p_dev = onu_control[i].p_dev_head;
			while (p_dev) {
				pDelete = p_dev;
				p_dev = p_dev->p_next;
				onu_device_close(pDelete);
			}
			IFXOS_MutexRelease(&onu_control[i].list_lock);
		}
		IFXOS_MutexDelete(&onu_control[i].list_lock);
		IFXOS_MutexDelete(&onu_control[i].omci_lock);
		ploam_context_free(&onu_control[i]);
	}
	tod_thread_stop();
	for (i = 0; i < MAX_ONU_INSTANCES; i++) {
		(void)i;
	}

	while (onu_region_n) {
		onu_region_n--;
		release_mem_region(onu_region[onu_region_n].start, onu_region[onu_region_n].size);
	}

	cop_trace_cleanup();
	ploam_sn_pl_exit();

	ONU_DEBUG_MSG("cleanup successful");
}

void event_queue_init(struct onu_control *ctrl)
{
	init_completion(&ctrl->worker_completion);
}

int event_queue_wait(struct onu_control *ctrl)
{
	int ret;

	if (IFX_Var_Fifo_isEmpty(&ctrl->nfc_fifo.data)) {
		ret = wait_for_completion_interruptible_timeout(
			&ctrl->worker_completion, HZ);

		if (ret < 0)
			return ret;
	}

	return 0;
}

void event_queue_wakeup(struct onu_control *ctrl)
{
	if (!ctrl->run_worker)
		return;
	complete(&ctrl->worker_completion);
}

EXPORT_SYMBOL(gpe_iqueue_write_debug);
EXPORT_SYMBOL(gpe_ethertype_filter_cfg_get);
EXPORT_SYMBOL(gpe_ethertype_filter_cfg_set);
EXPORT_SYMBOL(gpe_long_fwd_add);
EXPORT_SYMBOL(gpe_short_fwd_relearn);
EXPORT_SYMBOL(gpe_short_fwd_delete);
EXPORT_SYMBOL(gpe_ext_vlan_custom_get);
EXPORT_SYMBOL(gpe_ext_vlan_custom_set);
EXPORT_SYMBOL(gpe_ext_vlan_do);
EXPORT_SYMBOL(gpe_ext_vlan_get);
EXPORT_SYMBOL(gpe_ext_vlan_set);
EXPORT_SYMBOL(gpe_fid_add);
EXPORT_SYMBOL(gpe_table_entry_get);
EXPORT_SYMBOL(gpe_table_entry_read);
EXPORT_SYMBOL(gpe_table_entry_write);
EXPORT_SYMBOL(gpe_table_entry_delete);
EXPORT_SYMBOL(gpe_table_reinit);
EXPORT_SYMBOL(gpe_table_entry_add);
EXPORT_SYMBOL(gpe_table_entry_set);
EXPORT_SYMBOL(tod_tcns_get);
EXPORT_SYMBOL(tod_tcs_get);
EXPORT_SYMBOL(onu_mod_close);
EXPORT_SYMBOL(onu_mod_open);
EXPORT_SYMBOL(cop_message);
#ifdef INCLUDE_COP_DEBUG
EXPORT_SYMBOL(cop_debug_get);
EXPORT_SYMBOL(cop_debug_set);
#endif
EXPORT_SYMBOL(tmu_low_power_idle_status_get);
EXPORT_SYMBOL(tmu_low_power_idle_cfg_get);
EXPORT_SYMBOL(tmu_low_power_idle_cfg_set);
EXPORT_SYMBOL(net_lan_promisc_mode_enable);
EXPORT_SYMBOL(net_mac_set);
EXPORT_SYMBOL(net_buf_ops_register);
EXPORT_SYMBOL(net_cb_list_register);
EXPORT_SYMBOL(net_rx_enable);
EXPORT_SYMBOL(net_pdu_write);
EXPORT_SYMBOL(net_is_port_up);
EXPORT_SYMBOL(net_lan_max_port_get);

MODULE_AUTHOR("ralph.hempel@lantiq.com");
MODULE_DESCRIPTION("GPON ONU Driver - www.lantiq.com");
MODULE_LICENSE("Dual BSD/GPL");
MODULE_VERSION(onu_ver_str);
MODULE_INFO(peterpon, PP_DRIVER_REV);

static long __init onu_init_on_island(void *arg)
{
	return onu_init();
}

static int __init onu_init_island(void)
{
	return (int)gpon_island_call(onu_init_on_island, NULL, "mod_onu init");
}

static long __exit onu_exit_on_island(void *arg)
{
	onu_exit();
	return 0;
}

static void __exit onu_exit_island(void)
{
	gpon_island_call(onu_exit_on_island, NULL, "mod_onu exit");
}

module_init(onu_init_island);
module_exit(onu_exit_island);

#endif				/* LINUX */

/*! @} */

/*! @} */
