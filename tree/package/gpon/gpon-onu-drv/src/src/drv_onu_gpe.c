/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_onu_gpe.c
   This is the Packet Engine program file, used for Lantiq's FALCON GPON Modem
   driver.
*/

#if (defined (LINUX) && !defined(ONU_SIMULATION) && defined(__KERNEL__))
#  include <linux/kernel.h>
#  include <linux/uaccess.h>
#endif

#include "drv_onu_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_resource.h"
#include "drv_onu_resource_gpe.h"
#include "drv_onu_register.h"
#include "drv_onu_pon_load.h"
#include <linux/semaphore.h>	/* counter-engine coarse lock */
#include <linux/gpio.h>		/* #68/930: gpio_direction_input + gpio_to_irq */
#include <linux/interrupt.h>	/* #68/930: enable_irq / disable_irq_nosync */
#include <linux/platform_device.h>
#include <linux/pinctrl/consumer.h>	/* #68/950: devm_pinctrl_get + pinctrl_lookup/select_state */
#include <linux/mod_devicetable.h>	/* #68/950: struct of_device_id — platform_device.h only fwd-declares it */
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_gpearb.h"
#include "drv_onu_ll_iqm.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_ictrlg.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_ll_octrlg.h"
#include "drv_onu_ll_eim.h"	/* eim_mac_cnt_get + struct mac_counter (lan_total_counter_get) */
#include <linux/reboot.h>

typedef char onu_lan_cnt_val_is_368[
	(sizeof(struct lan_cnt_val) == 368) ? 1 : -1];
typedef char onu_ictrll_counter_is_112[
	(sizeof(struct ictrll_counter) == 112) ? 1 : -1];
typedef char onu_sce_lan_counter_is_56[
	(sizeof(struct sce_lan_counter) == 56) ? 1 : -1];
typedef char onu_octrll_counter_is_72[
	(sizeof(struct octrll_counter) == 72) ? 1 : -1];
typedef char onu_mac_counter_is_120[
	(sizeof(struct mac_counter) == 120) ? 1 : -1];
/* The two wrapper payloads that carry a 4-byte port echo ahead of the block.
   FIO_LAN_TCA_GET and FIO_LAN_COUNTER_THRESHOLD_GET both declare out = 372 in the
   LIVE table (id 0xc174070e / 0xc174070d, 0x174 = 372). */
typedef char onu_lan_tca_is_372[
	(sizeof(struct lan_tca) == 372) ? 1 : -1];
typedef char onu_lan_cnt_threshold_is_372[
	(sizeof(struct lan_cnt_threshold) == 372) ? 1 : -1];
/* Third member of the same family: FIO_LAN_TOTAL_COUNTER_GET, id 0xc1740724. */
typedef char onu_lan_total_cnt_is_372[
	(sizeof(struct lan_total_cnt) == 372) ? 1 : -1];
typedef char onu_gtc_cfg_is_58[
	(sizeof(struct gtc_cfg) == 58) ? 1 : -1];
typedef char onu_gtc_dgasp_msg_is_20[
	(sizeof(struct gtc_dgasp_msg) == 20) ? 1 : -1];
typedef char onu_gpe_tod_sync_is_20[
	(sizeof(struct gpe_tod_sync) == 20) ? 1 : -1];
#include "drv_onu_ll_ssb.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_reg_tod.h"	/* #68: tod_r32(wcns) for gpe_tod_status_get */
#include "drv_onu_ll_tod.h"	/* the four ToD conversion leaves + struct onu_tod_nmea_ctx */
#include "drv_onu_ll_tod_asc.h"	/* onu_asc1_puts — the ser_pin_mode 1 NMEA sink */
#include "ifxos_thread.h"	/* the ToD thread: IFXOS_ThreadInit + IFXOS_ThreadParams_t */
#include "ifxos_event.h"	/* the ToD event: IFXOS_EventInit/Wait/WakeUp/Delete */
#include "ifxos_time.h"	/* IFXOS_ElapsedTimeMSecGet — the PSM thread's per-iteration dwell clock */
#include "drv_onu_ploam_api.h"	/* ploam_msg_send — the four PSM Sleep_Request senders */
#include "drv_onu_timer.h"	/* ONU_TIMER_PSM + onu_timer_start/stop, for psm_timer_arm */
#include "drv_onu_reg_gtc.h"	/* #68: gtc_r32(downstr_gtc_dsstat_1) for the DS-superframe state */
#include "drv_onu_event_interface.h"
#include "drv_onu_ll_sce.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_tmu.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_tbm.h"
#include "drv_onu_ll_tod.h"
#include "drv_onu_tse.h"
#include "drv_onu_tse_config.h"	/* cop_tbl_cfg[] for the COP block-alignment test */
#include "drv_onu_lan_api_intern.h"	/* net_uni_get + the two net_* prototypes */
#include "drv_onu_abi751.h"	/* the ABI handler prototypes THIS FILE DEFINES — without
				   this, ~100 -Wmissing-prototypes fire on handlers that ARE
				   declared, just not visible here. Including the header is also
				   a CHECK: a declaration that disagreed with its definition
				   would now be a compile error instead of silence. */

#define UNUSED_PARAM_DEV (void)p_dev
#define UNUSED_PARAM (void)param

static struct gpe_capability gpe_cap_cache;

static struct fsq fsq_init_values;

/* COP interface container for tool chain loader */
extern tse_interface_t tse_interface[ONU_GPE_COP_LABEL_MAX];
/* mapping structure for all COP microcode labels */
extern labelmapping_t labelmapping[ONU_GPE_ALL_COP_LABEL_MAX];

extern enum gpe_arb_mode arbiter_mode;

extern onu_lock_t meter_lock;
extern onu_lock_t enqueue_lock;
extern onu_lock_t exception_lock;
extern onu_lock_t ipv6_reduction_lock;
extern onu_lock_t gpe_cfg_lock;
extern onu_lock_t mac_filter_lock;

int gem_port_remove(const uint16_t gem_port_id)
{
	uint16_t gpix;
	int error = 0;

	if (ictrlg_gpix_get(gem_port_id, &gpix) != 0)
		return 0;

	error |= gtc_port_id_encryption_set(gem_port_id, false);
	error |= gtc_port_id_enable(gem_port_id, false);
	error |= ictrlg_gem_port_delete(gem_port_id);
	error |= octrlg_gem_port_delete(gpix);

	return error;
}

/**
   Add a new GEM port table entry.
   \param gem_port_id        GEM port ID (0-4095)
   \param gem_port_is_omci   PDU type information
   \param gem_port_is_mc     Ingress Queue number information
                             (IQN: 5= Unicast, 6=Multicast, 7=OMCI)
   \param data_direction     Data direction of GEM port
 */
/** Hardware Programming Details
    Each GEM Port is identified by its 12-bit GEM Port ID. The hardware supports
    up to 256 GEM Ports at a time and identifies these by an 8-bit GEM Port
    Index (GPIX). The relationship between GEM Port ID and GEM Port Index must
    be unambiguous within the complete system, although the data is held in the
    software and at several locations in the hardware.

    \remark At no time a Port ID may be connected with more than one Port Index
            or the same index be used for different Port IDs in different parts
            of the hardware.

    - GPE/ICTRLG: The Ingress Controller of the SDMA provides a table that is
                  addressed by the 12-bit GEM Port ID and holds the 8-bit GEM
                  Port Index (together with a validity information bit).
                  This table must be updated each time a GEM Port ID is added.
                  It must be guaranteed that at no time more than 256 GEM Ports
                  are activated in this table. The GPT (GEM Port Table)
                  registers are used for configuration
    - GPE/OCTRLG: The Output Controller of the FDMA provides an inverse table
                  that is addressed by the GEM Port Index and which holds
                  the GEM Port IDs that are assigned to the GEM Ports.
                  The GPIXTABLE[n] registers are used for configuration.

    There are other configurations that are needed per GEM port which are not
    covered by the PLOAM or OMCI protocol and thus need application-specific
    implementation. These are:

    - GPE/IQM: For each active GEM port there must be an ingress queue assigned.
               This is configured in the ICTRLG register GPIX_CFG.IQN. There
               are three queues available for GEM data traffic:
               - Port ID is used for OMCI (gem_port_is_omci == true):
                  GPIX_CFG.IQN  = GPE_INGRESS_QUEUE_OMCI
                  GPIX_CFG.PDUT = GPE_PDU_TYPE_OMCI
               - Port ID is used for unicast data
                  ((bGEM_PortIsOMCI_ == false)&&(gem_port_is_mc == false):
                  GPIX_CFG.IQN  = ONU_GPE_INGRESS_QUEUE_GEM_UC
                  GPIX_CFG.PDUT = GPE_PDU_TYPE_ETH
               - Port ID is used for multicast data
                  ((gem_port_is_omci == false)&&(gem_port_is_mc == true):
                  GPIX_CFG.IQN  = ONU_GPE_INGRESS_QUEUE_GEM_MC
                  GPIX_CFG.PDUT = GPE_PDU_TYPE_ETH
*/
STATIC int gem_port_add(const uint16_t gem_port_id,
			const bool gem_port_is_omci,
			const bool gem_port_is_mc,
			const enum gpe_direction data_direction)
{
	int error;
	uint16_t gpix = ictrlg_gpix_free_get();

	if (gem_port_remove(gem_port_id) < 0)
		return -2;

	if (gpix >= ONU_GPE_MAX_GPIX)
		return -1;

	error = ictrlg_gem_port_set(gem_port_id, gem_port_is_omci,
				    gem_port_is_mc, gpix, data_direction);
	if (error == 0)
		error = octrlg_gem_port_set(gem_port_id, gpix, data_direction);

	return error;
}

int onu_cop_version_get(struct onu_control *ctrl,
			int cop_id,
			char *cop_name,
			int *major,
			int *minor)
{
	char tmp[256];
	char *tmp2;
	char version[6];
	uint16_t cnt;
	char *full_str;

	if (cop_id >= 6)
		return -1;

	full_str = &(mc_version_string[cop_id][0]);

	for (cnt = 0; cnt < 255; cnt++) {
		tmp[cnt] = full_str[cnt];
		if (full_str[cnt] != 0)
			continue;
		tmp[cnt] = '\n';
		if (full_str[cnt+1] == 0) {
			tmp[cnt] = 0;
			break;
		}
	}
	tmp[255] = 0;

	tmp2 = strstr(&tmp[0], "TITLE:");
	if (tmp2 == NULL)
		return -1;

	if (cop_name) {
		strncpy(cop_name, tmp2 + 7, 3);
		cop_name[3]='\0';
	}

	tmp2 = strstr(&tmp[0], "VERSION:");
	if (tmp2 == NULL)
		return -1;

	strncpy(version, tmp2 + 9, 5);
	version[4]='\0';

	return sscanf(version, "%d.%d", major, minor) != 2;
}

STATIC int onu_cop_version_print(struct onu_control *ctrl)
{
	char name[4];
	uint16_t cop_id;
	int major=0, minor=0;

	for (cop_id = 0; cop_id < 6; cop_id++) {
		if (onu_cop_version_get(ctrl, cop_id, name, &major, &minor)) {
			ONU_DEBUG_ERR("COP information get error");
			return -1;
		}

		ONU_DEBUG_MSG(" %s Microcode loaded V%d.%02d ",
			      name, major, minor);
	}

	return 0;
}

STATIC int gpe_scheduler_free_input_get(struct onu_control *ctrl,
					const uint16_t idx,
					uint8_t *leaf)
{
	int i;
	uint8_t leaf_mask;

	leaf_mask = ctrl->gpe_sched_track[idx].leaf_mask;
	/* get any free leaf out of 0..7*/
	for (i = 0; i < 8; i++) {
		if (!((leaf_mask >> i) & 0x1)) {
			leaf_mask |= (1 << i);
			break;
		}
	}
	if (i >= 8)
		return -1;

	ctrl->gpe_sched_track[idx].leaf_mask = leaf_mask;
	*leaf = i;

	return 0;
}

STATIC enum onu_errorcode gpe_redirection_table_init(struct onu_device *p_dev)
{
	enum onu_errorcode err;
	struct gpe_exception_queue_cfg cfg;
	uint8_t i;

	cfg.exception_queue = 0xFF;
	cfg.snooping_enable = false;
	cfg.no_exception_policer = 0;
	cfg.remove_meta_data_header = 0;

	for (i = 0; i < ONU_GPE_REDIRECTION_TABLE_SIZE; i++) {
		cfg.exception_index = i;

		err = gpe_exception_queue_cfg_set(p_dev, &cfg);
		if (err != ONU_STATUS_OK)
			return err;
	}

	return ONU_STATUS_OK;
}

STATIC enum onu_errorcode gpe_ds_gem_port_table_init(struct onu_device *p_dev)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t i;
	struct gpe_table_entry entry;

	for (i = 0; i < ONU_GPE_DS_GEM_PORT_TABLE_SIZE; i++) {
		memset(&entry, 0x00, sizeof(entry));

		entry.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;
		entry.instance = 0xFF;
		entry.index = i;

		ret = gpe_table_entry_set(p_dev, &entry);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	return ret;
}

enum onu_errorcode gpe_exception_profile_setup(struct onu_control *ctrl, uint32_t profile,
	uint32_t ing_set, uint32_t ing_clr, uint32_t egr_set, uint32_t egr_clr);
enum onu_errorcode gpe_exception_profile_curr_cfg_get(struct onu_control *ctrl, uint32_t profile,
	uint32_t *p_ing, uint32_t *p_egr);
static void gpe_host_shaper_rates(uint32_t *rate, uint32_t *burst);
static void gpe_host_shaper_created(uint16_t index);

STATIC enum onu_errorcode gpe_lan_port_table_init(struct onu_device *p_dev)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t i;
	struct gpe_table_entry entry;

	for (i = 0; i < ONU_GPE_LAN_PORT_TABLE_SIZE; i++) {
		memset(&entry, 0x00, sizeof(entry));

		entry.id = ONU_GPE_LAN_PORT_TABLE_ID;
		entry.instance = ONU_GPE_ALL_PE_MASK;
		entry.index = i;
		entry.data.lan_port.per_vlan_meter_enable = 1;

		ret = gpe_table_entry_set(p_dev, &entry);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	return ret;
}

STATIC enum onu_errorcode gpe_enqueue_table_init(struct onu_device *p_dev)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	gpe_enqueue_modify(p_dev->ctrl, ONU_GPE_MAX_QUEUE, true);		/* 255 */
	gpe_enqueue_modify(p_dev->ctrl, ONU_GPE_QUEUE_INDEX_OMCI_HI_US, true);	/* 254 */
	gpe_enqueue_modify(p_dev->ctrl, 250, true);

	return ret;
}

static uint32_t gpe_acl_end_idx[4];
static const uint32_t gpe_acl_backing_tbl[4] = { 0x2d, 0x14, 0x1c, 0x04 };
static uint8_t gpe_acl_rule_count[4];


enum onu_errorcode gpe_acl_init(struct onu_device *p_dev, void *buf)
{
	uint32_t port = *(const uint32_t *)buf;
	uint32_t end_idx, t, row, i, field, v;
	uint8_t start = 0;
	struct gpe_table in;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	int acc;
	unsigned long flags = 0;

	if (port >= 4) {
		ONU_DEBUG_ASSERT751("gpe_acl_init", 6441, "in->lport >= ONU_ACL_SUPPORTED_LPORTS");
		return ONU751_VALUE_RANGE_ERR;
	}

	for (i = 0; i < port; i++)
		if (gpe_acl_end_idx[i] != 0)
			start = (uint8_t)(start + gpe_acl_end_idx[i] + 2);

	if (gpe_acl_end_idx[port] != 0) {
		uint32_t lim = cop_tbl_cfg[gpe_acl_backing_tbl[0]].size;

		for (t = 1; t < 4; t++)
			if (cop_tbl_cfg[gpe_acl_backing_tbl[t]].size < lim)
				lim = cop_tbl_cfg[gpe_acl_backing_tbl[t]].size;
		if (gpe_acl_end_idx[port] > lim ||
		    (uint32_t)start + gpe_acl_end_idx[port] + 2 > lim) {
			ONU_DEBUG_ERR("gpe_acl_init: ACL layout exceeds table (port %u)", port);
			return ONU751_VALUE_RANGE_ERR;
		}
	}

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);

	memset(&in, 0, sizeof(in));
	in.id = ONU_GPE_LAN_PORT_TABLE_ID;	/* 67 */
	in.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3F */
	in.index = port;
	ret = gpe_table_entry_get(p_dev, &in, &entry);
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"gpe_acl_init");
		return ret;
	}

	end_idx = gpe_acl_end_idx[port];	/* default ACL_FILTER_TABLE_SIZE-2 = 30 */
	field = end_idx ? ((uint32_t)start + end_idx - 1) & 0x7F : 0;
	v = entry.data.message.data[6];
	v = (v & ~(0x7Fu << 16)) | (field << 16);	/* bits[22:16] */
	v = (v & ~(0x7Fu << 24)) | (field << 24);	/* bits[30:24] */
	v &= ~(1u << 31);				/* clear bit31 */
	entry.data.message.data[6] = v;

	ret = gpe_table_entry_set(p_dev, &entry);
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"gpe_acl_init");
	if (end_idx == 0 || ret != ONU_STATUS_OK)
		return ret;

	acc = 0;
	for (t = 0; t < 4; t++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = gpe_acl_backing_tbl[t];
		entry.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3F */
		for (i = 0; i < 8; i++)
			entry.data.message.data[i] = 0xFFFFFFFF;
		for (row = 0; row < end_idx + 2; row++) {
			entry.index = (uint32_t)start + row;
			if (row == end_idx + 1 || row == end_idx)
				entry.data.message.data[7] &= ~0xC0000000u;
			else if (row != end_idx - 1)
				entry.data.message.data[7] &= ~0x40000000u;
			acc |= (int)gpe_table_entry_write(p_dev, &entry);
		}
	}

	if (acc == -1)
		return (enum onu_errorcode)acc;
	gpe_acl_rule_count[port] = 0;
	return (enum onu_errorcode)acc;
}

STATIC enum onu_errorcode gpe_acl_table_init(struct onu_device *p_dev)
{
	enum onu_errorcode ret;
	uint32_t port, sum = 0;

#define ACL_LAYOUT_SUM_MAX 128
	for (port = 0; port < 4; port++)
		if (gpe_acl_end_idx[port] != 0)
			sum += gpe_acl_end_idx[port] + 2;
	if (sum == 0) {
		ONU_DEBUG_MSG("ACL using default layout");
		for (port = 0; port < 4; port++)
			gpe_acl_end_idx[port] = ONU_GPE_ACL_FILTER_TABLE_SIZE - 2;
	} else if (sum > ACL_LAYOUT_SUM_MAX) {
		return GPE_STATUS_CONFIG_MISMATCH;
	}

	for (port = 0; port < 4; port++) {
		ret = gpe_acl_init(p_dev, &port);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("ACL init failed, ret=%d", ret);
			return ret;
		}
	}

	return ONU_STATUS_OK;
}

static inline void acl_row_st32(uint8_t *d, unsigned off, uint32_t v)
{
	d[off] = (uint8_t)(v >> 24); d[off + 1] = (uint8_t)(v >> 16);
	d[off + 2] = (uint8_t)(v >> 8); d[off + 3] = (uint8_t)v;
}
static inline uint32_t acl_row_ld32(const uint8_t *b, unsigned off)
{
	return ((uint32_t)b[off] << 24) | ((uint32_t)b[off + 1] << 16) |
	       ((uint32_t)b[off + 2] << 8) | (uint32_t)b[off + 3];
}
#define ACL_BE4(a, b, c, e) acl_row_st32(d, (a), \
	((uint32_t)rule[(b)] << 24) | ((uint32_t)rule[(c)] << 16) | \
	((uint32_t)rule[(e)] << 8) | (uint32_t)rule[(e) + 1])

static void gpe_acl_pack_lane0(const uint8_t *rule, uint8_t *d)
{
	uint32_t d4 = 0, flags = 0;

	memset(d, 0, 32);
	acl_row_st32(d, 0x00, ((uint32_t)rule[0x16] << 24) | ((uint32_t)rule[0x17] << 16) |
			      ((uint32_t)rule[0x18] << 8) | rule[0x19]);	/* mac_sa[2..5] */
	d[0x06] = rule[0x14]; d[0x07] = rule[0x15];			/* mac_sa[0..1] */
	d4 |= ((uint32_t)(rule[0x1a] & 0xf) << 8) | rule[0x1b];		/* mac_sa_mask[11:0] */
	d[0x04] = rule[0x5c]; d[0x05] = rule[0x5d];			/* ethertype */
	if (((uint32_t)rule[0x5e] << 8) | rule[0x5f]) d4 |= 0xf000;	/* ethertype_enable nibble */
	acl_row_st32(d, 0x08, ((uint32_t)rule[0x1e] << 24) | ((uint32_t)rule[0x1f] << 16) |
			      ((uint32_t)rule[0x20] << 8) | rule[0x21]);	/* mac_da[2..5] */
	d[0x0e] = rule[0x1c]; d[0x0f] = rule[0x1d];			/* mac_da[0..1] */
	d4 |= ((uint32_t)(rule[0x22] & 0xf) << 24) | ((uint32_t)rule[0x23] << 16);	/* mac_da_mask[27:16] */
	d[0x0c] = (uint8_t)((rule[0x60] & 7) << 5);			/* pcp[7:5] */
	if (rule[0x61]) d4 |= 1u << 31;					/* pcp_enable */
	d[0x0d] = rule[0x62];						/* fid */
	if (rule[0x63]) d4 |= 0x3u << 28;				/* fid_enable */
	if (acl_row_ld32(rule, 0x10)) { d[0x0c] |= 0x0f; d4 |= 1u << 30; }	/* non_ip */
	acl_row_st32(d, 0x10, d4);
	acl_row_st32(d, 0x14, acl_row_ld32(rule, 0x0c));		/* exception_flag_mask */
	if (acl_row_ld32(rule, 0x04)) flags |= 0x02;			/* action presence */
	if (acl_row_ld32(rule, 0x08)) flags |= 0x01;			/* exception_enable presence */
	d[0x1b] = (uint8_t)flags;
}

static void gpe_acl_pack_lane1(const uint8_t *rule, uint8_t *d)
{
	uint32_t d4 = 0;
	uint8_t bd = 0, be = 0;

	memset(d, 0, 32);
	acl_row_st32(d, 0x00, ((uint32_t)rule[0x24] << 24) | ((uint32_t)rule[0x25] << 16) |
			      ((uint32_t)rule[0x26] << 8) | rule[0x27]);	/* ipv4_sa */
	acl_row_st32(d, 0x04, ((uint32_t)rule[0x2c] << 24) | ((uint32_t)rule[0x2d] << 16) |
			      ((uint32_t)rule[0x2e] << 8) | rule[0x2f]);	/* ipv4_da */
	d4 |= acl_row_ld32(rule, 0x28) & 0xff;				/* ipv4_sa_mask low-8 */
	d4 |= (acl_row_ld32(rule, 0x30) & 0xff) << 8;			/* ipv4_da_mask low-8 */
	d[0x08] = rule[0x64]; d[0x09] = rule[0x65];			/* l4_dp */
	if (((uint32_t)rule[0x66] << 8) | rule[0x67]) d4 |= 0x00f00000;	/* l4_dp_enable */
	d[0x0a] = rule[0x68]; d[0x0b] = rule[0x69];			/* l4_sp */
	if (((uint32_t)rule[0x6a] << 8) | rule[0x6b]) d4 |= 0x000f0000;	/* l4_sp_enable */
	d[0x0c] = rule[0x79];						/* dscp low byte */
	if (((uint32_t)rule[0x7a] << 8) | rule[0x7b]) d4 |= 0xc0000000;	/* dscp_enable */
	if (rule[0x70]) bd |= 0xf0;					/* tcp_flag */
	if (rule[0x71]) d4 |= 1u << 29;					/* tcp_enable */
	if (rule[0x72]) bd |= 0x0f;					/* tcp_or_udp_flag */
	if (rule[0x73]) d4 |= 1u << 28;					/* tcp_or_udp_enable */
	if (rule[0x74]) be |= 0xf0;					/* ipv4_flag */
	if (rule[0x75]) d4 |= 1u << 27;					/* ipv4_enable */
	if (rule[0x76]) be |= 0x0f;					/* ipv6_flag */
	if (rule[0x77]) d4 |= 1u << 26;					/* ipv6_enable */
	d[0x0d] = bd; d[0x0e] = be;
	d[0x0f] = rule[0x6d];						/* ip_prot low byte */
	if (((uint32_t)rule[0x6e] << 8) | rule[0x6f]) d4 |= 0x03000000;	/* ip_prot_enable */
	acl_row_st32(d, 0x10, d4);
}

static void gpe_acl_pack_lane2(const uint8_t *rule, uint8_t *d)
{
	memset(d, 0, 32);
	acl_row_st32(d, 0x00, ((uint32_t)rule[0x40] << 24) | ((uint32_t)rule[0x41] << 16) |
			      ((uint32_t)rule[0x42] << 8) | rule[0x43]);
	acl_row_st32(d, 0x04, ((uint32_t)rule[0x3c] << 24) | ((uint32_t)rule[0x3d] << 16) |
			      ((uint32_t)rule[0x3e] << 8) | rule[0x3f]);
	acl_row_st32(d, 0x08, ((uint32_t)rule[0x38] << 24) | ((uint32_t)rule[0x39] << 16) |
			      ((uint32_t)rule[0x3a] << 8) | rule[0x3b]);
	acl_row_st32(d, 0x0c, ((uint32_t)rule[0x34] << 24) | ((uint32_t)rule[0x35] << 16) |
			      ((uint32_t)rule[0x36] << 8) | rule[0x37]);
	memcpy(&d[0x10], &rule[0x44], 4);				/* ipv6_sa_mask, native word */
}

static void gpe_acl_pack_lane3(const uint8_t *rule, uint8_t *d)
{
	memset(d, 0, 32);
	acl_row_st32(d, 0x00, ((uint32_t)rule[0x54] << 24) | ((uint32_t)rule[0x55] << 16) |
			      ((uint32_t)rule[0x56] << 8) | rule[0x57]);
	acl_row_st32(d, 0x04, ((uint32_t)rule[0x50] << 24) | ((uint32_t)rule[0x51] << 16) |
			      ((uint32_t)rule[0x52] << 8) | rule[0x53]);
	acl_row_st32(d, 0x08, ((uint32_t)rule[0x4c] << 24) | ((uint32_t)rule[0x4d] << 16) |
			      ((uint32_t)rule[0x4e] << 8) | rule[0x4f]);
	acl_row_st32(d, 0x0c, ((uint32_t)rule[0x48] << 24) | ((uint32_t)rule[0x49] << 16) |
			      ((uint32_t)rule[0x4a] << 8) | rule[0x4b]);
	memcpy(&d[0x10], &rule[0x58], 4);				/* ipv6_da_mask, native word */
}

static void (* const gpe_acl_packers[4])(const uint8_t *, uint8_t *) = {
	gpe_acl_pack_lane0, gpe_acl_pack_lane1, gpe_acl_pack_lane2, gpe_acl_pack_lane3
};

extern enum onu_errorcode gpe_acl_rule_add(struct onu_device *p_dev, void *buf);

enum onu_errorcode gpe_acl_rule_add(struct onu_device *p_dev, void *buf)
{
	const uint8_t *rule = (const uint8_t *)buf;
	uint32_t lport = *(const uint32_t *)buf;
	uint32_t acl_max, start, end, delta, index;
	struct gpe_table in;
	struct gpe_table_entry lan_port, entry;
	enum onu_errorcode ret;
	int lane, found;
	bool first_rule;
	unsigned long acl_lock_flags = 0;

	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("gpe_acl_rule_add", 6318, "in->lport >= ONU_ACL_SUPPORTED_LPORTS");
		return ONU751_VALUE_RANGE_ERR;			/* -5 */
	}
	acl_max = gpe_acl_end_idx[lport];
	if (acl_max == 0)
		return GPE_STATUS_NOT_AVAILABLE;		/* -0xbc3 */

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &acl_lock_flags);

	/* read the LAN_PORT window (start = data[6][22:16], end = data[6][30:24]) */
	memset(&in, 0, sizeof(in));
	in.id = ONU_GPE_LAN_PORT_TABLE_ID;			/* 0x43 */
	in.instance = ONU_GPE_ALL_PE_MASK;			/* 0x3f */
	in.index = lport;
	ret = gpe_table_entry_get(p_dev, &in, &lan_port);
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
					"gpe_acl_rule_add");
		return ret;
	}
	start = (lan_port.data.message.data[6] >> 16) & 0x7f;
	end   = (lan_port.data.message.data[6] >> 24) & 0x7f;
	if (end < start) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
					"gpe_acl_rule_add");
		return GPE_STATUS_CONFIG_MISMATCH;		/* -0xbc4 */
	}

	delta = end - start;
	if (delta >= acl_max - 1 && !(gpe_acl_rule_count[lport] < acl_max)) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
					"gpe_acl_rule_add");
		return GPE_STATUS_NOT_AVAILABLE;		/* -0xbc3 */
	}

	first_rule = (gpe_acl_rule_count[lport] == 0);		/* the first rule also skips the search */
	index = first_rule ? start : start - 1;

	if (!first_rule) {
		found = 0;
		for (lane = 0; lane < 4; lane++) {
			memset(&in, 0, sizeof(in));
			in.id = gpe_acl_backing_tbl[lane];
			in.instance = ONU_GPE_ALL_PE_MASK;
			in.index = index;
			gpe_acl_packers[lane](rule, (uint8_t *)in.data.message.data);
			ret = gpe_table_entry_get(p_dev, &in, &entry);	/* cmd 5 GET; LIST search */
			if (ret == ONU_STATUS_OK)
				found++;
			else if (ret != GPE_STATUS_COP_ENTRY_NOT_FOUND) {	/* -0x1020 = not found */
				(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
							"gpe_acl_rule_add");
				return ret;
			}
		}
		if (found == 4) {				/* all 4 lanes already present */
			(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
						"gpe_acl_rule_add");
			return GPE_STATUS_COP_ENTRY_EXISTS;	/* -0xfa4 */
		}
	}

	for (lane = 0; lane < 4; lane++) {			/* WRITE pass */
		memset(&entry, 0, sizeof(entry));
		entry.id = gpe_acl_backing_tbl[lane];
		entry.instance = ONU_GPE_ALL_PE_MASK;
		entry.index = index;
		gpe_acl_packers[lane](rule, (uint8_t *)entry.data.message.data);
		entry.data.message.data[7] |= 1u << 31;		/* valid, unconditional */
		if (first_rule)
			entry.data.message.data[7] |= 1u << 30;	/* first-rule marker */
		ret = gpe_table_entry_write(p_dev, &entry);	/* cmd 4 WRITE */
		if (ret != ONU_STATUS_OK) {
			(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
						"gpe_acl_rule_add");
			return ret;
		}
	}

	/* the window's start field = index (start on a port's first rule, start - 1 after); end untouched */
	lan_port.data.message.data[6] =
		(lan_port.data.message.data[6] & ~(0x7fu << 16)) | ((index & 0x7f) << 16);
	ret = gpe_table_entry_set(p_dev, &lan_port);		/* cmd 0 SET */
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
					"gpe_acl_rule_add");
		return ret;
	}

	gpe_acl_rule_count[lport]++;
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, acl_lock_flags,
				"gpe_acl_rule_add");
	return ONU_STATUS_OK;
}


enum onu_errorcode gpe_acl_layout_cfg_get(struct onu_device *p_dev,
					  const void *in, void *out)
{
	uint32_t port = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;

	(void)p_dev;
	if (port >= 4) {
		ONU_DEBUG_ASSERT751("gpe_acl_layout_cfg_get", 6595, "in->lport >= ONU_ACL_SUPPORTED_LPORTS");
		return ONU751_VALUE_RANGE_ERR;
	}
	o[0] = port;
	o[1] = gpe_acl_end_idx[port];
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_acl_layout_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t port = in[0], value = in[1];

	(void)p_dev;
	if (port >= 4) {
		ONU_DEBUG_ASSERT751("gpe_acl_layout_cfg_set", 6576, "in->lport >= ONU_ACL_SUPPORTED_LPORTS");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (value == 0) {
		ONU_DEBUG_ASSERT751("gpe_acl_layout_cfg_set", 6577, "in->acl_rule_max == 0");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (((struct onu_control *)p_dev->ctrl)->gpe_init)
		return GPE_STATUS_NOT_AVAILABLE;
	gpe_acl_end_idx[port] = value;
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_acl_filter_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t port = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (port >= 4) {
		ONU_DEBUG_ASSERT751("gpe_acl_filter_cfg_get", 6554, "in->lport >= ONU_ACL_SUPPORTED_LPORTS");
		return ONU751_VALUE_RANGE_ERR;
	}
	o[0] = port;
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;	/* 0x43 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3F */
	tbl.index = port;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	o[1] = (entry.data.message.data[6] >> 31) & 0x1;	/* bit31 */
	o[2] = (entry.data.message.data[6] >> 23) & 0x1;	/* bit23 */
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_acl_filter_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t port = in[0], v;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	if (port >= 4) {
		ONU_DEBUG_ASSERT751("gpe_acl_filter_cfg_set", 6522, "in->lport >= ONU_ACL_SUPPORTED_LPORTS");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (gpe_acl_end_idx[port] == 0)
		return GPE_STATUS_NOT_AVAILABLE;	/* -3011 */
	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index = port;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"gpe_acl_filter_cfg_set");
		return ret;
	}
	v = entry.data.message.data[6];
	v = (v & ~(1u << 31)) | (in[1] ? (1u << 31) : 0);	/* bit31 = (in[1]!=0) */
	v = (v & ~(1u << 23)) | (in[2] ? (1u << 23) : 0);	/* bit23 = (in[2]!=0) */
	entry.data.message.data[6] = v;
	ret = gpe_table_entry_set(p_dev, &entry);
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"gpe_acl_filter_cfg_set");
	return ret;
}

enum onu_errorcode gpe_enqueue_enable_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t qid = in[0];

	if (qid >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_enqueue_enable_set", 1649, "in->index >= ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	return gpe_enqueue_modify(p_dev->ctrl, (uint16_t)qid, in[1] != 0);
}

enum onu_errorcode lan_port_mac_enable(struct onu_device *p_dev, void *buf)
{
	uint32_t port = *(const uint32_t *)buf;

	if (port >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_mac_enable", 3014, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	return gpe_enqueue_modify(p_dev->ctrl, (uint16_t)(port + 0xa8), true);
}

enum onu_errorcode lan_port_mac_disable(struct onu_device *p_dev, void *buf)
{
	uint32_t port = *(const uint32_t *)buf;

	if (port >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_mac_disable", 3033, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	return gpe_enqueue_modify(p_dev->ctrl, (uint16_t)(port + 0xa8), false);
}

enum onu_errorcode gpe_gem_loop_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (i[0] >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_gem_loop_cfg_get", 2963, "in->val >= ONU_GPE_DS_GEM_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;	/* 0x19 */
	tbl.instance = 0;
	tbl.index = i[0];
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	o[0] = i[0];					/* echo gem index */
	o[1] = entry.data.message.data[0] & 0x7f;	/* bridge_port_index0 / loop QID */
	o[2] = (entry.data.message.data[3] >> 28) & 0x1;	/* gem_loopback_enable */
	o[3] = (entry.data.message.data[3] >> 29) & 0x1;	/* gem_mac_swap_enable */
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_gem_loop_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t gpix = in[0], val = in[1], loop_en = in[2], mac_swap = in[3];
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t d3;

	if (gpix >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_gem_loop_cfg_set", 2929, "in->gem_port_index >= ONU_GPE_DS_GEM_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (loop_en != 0) {
		if (val >= 0xff) {
			ONU_DEBUG_ASSERT751("gpe_gem_loop_cfg_set", 2931, "in->gem_port_loop_en && in->aux_index >= ONU_GPE_MAX_QUEUE");
			return ONU751_VALUE_RANGE_ERR;
		}
	} else {
		if (val >= 0x58) {
			ONU_DEBUG_ASSERT751("gpe_gem_loop_cfg_set", 2933, "!in->gem_port_loop_en && in->aux_index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE");
			return ONU751_VALUE_RANGE_ERR;
		}
		if (mac_swap != 0)
			return GPE_STATUS_CONFIG_MISMATCH;
	}
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;
	tbl.instance = 0;
	tbl.index = gpix;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	entry.data.message.data[0] =
		(entry.data.message.data[0] & ~0x7fu) | (val & 0x7f);		/* bits[6:0] */
	d3 = entry.data.message.data[3];
	d3 = (d3 & ~(1u << 28)) | (loop_en  ? (1u << 28) : 0);			/* bit28 */
	d3 = (d3 & ~(1u << 29)) | (mac_swap ? (1u << 29) : 0);			/* bit29 */
	entry.data.message.data[3] = d3;
	return gpe_table_entry_set(p_dev, &entry);	/* COP_SET (VARRAY -> write) */
}

enum onu_errorcode gpe_vlan_segment_map_get(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (i[0] >= 0xc) {
		ONU_DEBUG_ASSERT751("gpe_vlan_segment_map_get", 8592, "in->val >= ONU_GPE_VLAN_START_ID_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = 0x4a;
	tbl.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3F */
	tbl.index = i[0];
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	o[0] = i[0];						/* echo index */
	o[1] = (entry.data.message.data[0] >> 31) & 0x1;	/* valid (bit31) */
	o[2] = (entry.data.message.data[0] >> 16) & 0x3ff;	/* pointer (bits[25:16]) */
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vlan_segment_map_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t index = in[0], valid = in[1], pointer = in[2];
	struct gpe_table_entry entry;

	if (index >= 0xc) {
		ONU_DEBUG_ASSERT751("gpe_vlan_segment_map_set", 8564, "in->index >= ONU_GPE_VLAN_START_ID_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (pointer >= 0x400) {
		ONU_DEBUG_ASSERT751("gpe_vlan_segment_map_set", 8565, "in->segment_index >= ONU_GPE_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&entry, 0, sizeof(entry));
	entry.id = 0x4a;
	entry.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3F */
	entry.index = index;
	/* data[0] upper halfword: bit31=valid, bits[25:16]=pointer; rest zeroed (full SET). */
	entry.data.message.data[0] = (valid ? (1u << 31) : 0) | ((pointer & 0x3ff) << 16);
	return gpe_table_entry_set(p_dev, &entry);
}

enum onu_errorcode gpe_vlan_mode_get(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t lan_bit, gem_bit;

	if (i[1] >= 4) {
		ONU_DEBUG_ASSERT751("gpe_vlan_mode_get", 2839, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (i[0] >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_vlan_mode_get", 2840, "in->gem_port_index >= ONU_GPE_DS_GEM_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;	/* 0x43 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3F */
	tbl.index = i[1];
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	lan_bit = (entry.data.message.data[2] >> 29) & 0x1;
	o[1] = i[1];
	o[2] = lan_bit;

	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;	/* 0x19 */
	tbl.instance = 0;
	tbl.index = i[0];
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	gem_bit = (entry.data.message.data[3] >> 30) & 0x1;

	o[0] = i[0];
	if ((lan_bit ^ gem_bit) != 0)
		return GPE_STATUS_CONFIG_MISMATCH;
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vlan_mode_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *w = (const uint32_t *)buf;
	uint32_t gpix = w[0], lan_port = w[1], enable = (w[2] != 0);
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t v;
	unsigned long flags = 0;

	if (lan_port >= 4) {
		ONU_DEBUG_ASSERT751("gpe_vlan_mode_set", 2794, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (gpix >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_vlan_mode_set", 2795, "in->gem_port_index >= ONU_GPE_DS_GEM_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);
	memset(&tbl, 0, sizeof(tbl));		/* LAN_PORT[lan_port] data[2] bit29 = enable */
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index = lan_port;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"gpe_vlan_mode_set");
		return ret;
	}
	v = entry.data.message.data[2];
	v = (v & ~(1u << 29)) | (enable ? (1u << 29) : 0);
	entry.data.message.data[2] = v;
	ret = gpe_table_entry_set(p_dev, &entry);
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"gpe_vlan_mode_set");
	if (ret != ONU_STATUS_OK)
		return ret;

	memset(&tbl, 0, sizeof(tbl));		/* DS_GEM_PORT[gpix] data[3] bit30 = enable */
	tbl.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;
	tbl.instance = 0;
	tbl.index = gpix;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	v = entry.data.message.data[3];
	v = (v & ~(1u << 30)) | (enable ? (1u << 30) : 0);
	entry.data.message.data[3] = v;
	return gpe_table_entry_set(p_dev, &entry);
}

static struct onu_tod_nmea_ctx tod_nmea_ctx;

enum onu_errorcode gpe_tod_nmea_cfg_get(struct onu_device *p_dev, void *buf)
{
	uint32_t *o = (uint32_t *)buf;

	(void)p_dev;
	o[0] = tod_nmea_ctx.format;
	o[1] = tod_nmea_ctx.format ? 0x13 :
			(uint32_t)(int32_t)tod_nmea_ctx.time_offset;
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_tod_nmea_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *i = (const uint32_t *)buf;

	(void)p_dev;
	if (i[0] >= 2) {
		ONU_DEBUG_ASSERT751("gpe_tod_nmea_cfg_set", 3353, "param->format > 1");
		return ONU751_VALUE_RANGE_ERR;
	}
	tod_nmea_ctx.format = (uint16_t)i[0];
	tod_nmea_ctx.time_offset = i[0] ? 0x13 : (int16_t)i[1];
	return ONU_STATUS_OK;
}

static uint32_t tod_wcns_get(void)
{
	return tod_r32(wcns);
}

static uint32_t gtc_ll_ds_sf_state_get(void)
{
	uint32_t field = gtc_r32(downstr_gtc_dsstat_1) & 0x600;

	if (field == 0x400 || field == 0x600)
		return 3;
	return (field == 0x200) ? 1 : 0;
}

static uint32_t tod_status_check(void)
{
	uint32_t a = tod_wcns_get();

	onu_udelay(1);
	if (tod_wcns_get() == a)
		return 2;
	return (gtc_ll_ds_sf_state_get() == 3) ? 0 : 1;
}

enum onu_errorcode gpe_tod_status_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	*(uint32_t *)buf = tod_status_check();
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_gem_total_counter_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t gem_id = *(const uint32_t *)in;
	struct gpe_cnt_ictrlg_gem_val ic;
	struct gpe_cnt_octrlg_gem_val oc;

	(void)p_dev;
	if (gem_id >= 0x100) {
		ONU_DEBUG_ASSERT751("gem_total_counter_get", 5165, "gpix >= ONU_GPE_MAX_GPIX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (octrlg_gem_counter_get(gem_id, &oc) != 0)
		return ONU_STATUS_ERR;
	if (ictrlg_gem_counter_get(gem_id, &ic) != 0)
		return ONU_STATUS_ERR;
	memcpy((uint8_t *)out + 4, &ic, sizeof(ic));		/* out[1..4] = ictrlg */
	memcpy((uint8_t *)out + 4 + sizeof(ic), &oc, sizeof(oc));	/* out[5..8] = octrlg */
	*(uint32_t *)out = gem_id;				/* out[0] = gem (written last) */
	return ONU_STATUS_OK;
}

extern enum onu_errorcode psm_fsm_disable(struct onu_device *p_dev);	/* drv_onu_abi751.h */
extern enum onu_errorcode psm_fsm_enable(struct onu_device *p_dev);

static uint32_t psm_cfg_store[10];			/* 40B; psm_init: all zero */
static uint32_t psm_fsm_cfg_store[2] = { 1000, 100 };	/* psm_init: watch=1000, active_free=100 */
static uint16_t psm_event_mask_store;			/* psm_init: 0 */
static uint16_t psm_event_pending_store;		/* pending events; psm_init: 0 */
static uint32_t psm_state_store[2];			/* FSM state words; idle = 0 */

static onu_lock_t psm_lock = { .name = "psm" };


enum onu_errorcode psm_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	memcpy(buf, psm_cfg_store, sizeof(psm_cfg_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	if (in[0] >= 3 && in[0] != 4) {
		ONU_DEBUG_ASSERT751("psm_cfg_set", 1234, "param->mode != PSM_OFF && param->mode != PSM_DOZE && param->mode != PSM_CYCLIC_SLEEP && param->mode != PSM_WATCHFUL_SLEEP");
		return ONU751_VALUE_RANGE_ERR;
	}
	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	if (memcmp(psm_cfg_store, in, sizeof(psm_cfg_store)) == 0) {
		onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);
		return ONU_STATUS_OK;
	}
	memcpy(psm_cfg_store, in, sizeof(psm_cfg_store));
	onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);
	ret = psm_fsm_disable(p_dev);
	if (ret != ONU_STATUS_OK)
		return ret;
	return psm_fsm_enable(p_dev);
}

enum onu_errorcode psm_fsm_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	memcpy(buf, psm_fsm_cfg_store, sizeof(psm_fsm_cfg_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;

	(void)p_dev;
	if (in[0] < 1000) {
		ONU_DEBUG_ASSERT751("psm_fsm_cfg_set", 1333, "param->watch_poll_time < PSM_WATCH_POLL_TIME_MIN");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[1] < 10) {
		ONU_DEBUG_ASSERT751("psm_fsm_cfg_set", 1335, "param->active_free_poll_time < PSM_ACTIVE_FREE_POLL_TIME_MIN");
		return ONU751_VALUE_RANGE_ERR;
	}
	memcpy(psm_fsm_cfg_store, in, sizeof(psm_fsm_cfg_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_event_mask_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	*(uint32_t *)buf = psm_event_mask_store;
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_event_mask_set(struct onu_device *p_dev, void *buf)
{
	uint32_t v = *(const uint32_t *)buf;

	(void)p_dev;
	if (v & 0xFFFF8000)
		return ONU751_VALUE_RANGE_ERR;
	psm_event_mask_store = (uint16_t)v;
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_state_get(struct onu_device *p_dev, void *buf)
{
	uint32_t *out = (uint32_t *)buf;
	unsigned long flags = 0;

	(void)p_dev;
	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	out[0] = psm_state_store[0];
	out[1] = psm_state_store[1];
	onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_event_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	*(uint32_t *)buf = psm_event_pending_store & 0x7fffu;
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_event_set(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	return psm_event_set(*(const uint32_t *)buf & 0xffffu);
}

static uint32_t psm_state_get_locked(void)
{
	unsigned long flags = 0;
	uint32_t v;

	/* ⚠ The lock/read/unlock is written out here rather than routed through
	   `psm_locked_get32` (the same shape, in the engine block) purely for DECLARATION ORDER:
	   this function has to sit next to psm_fsm_disable, its only caller, and that is ~9000
	   lines above where the engine block declares that helper. Same three instructions. */
	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	v = psm_state_store[0];
	(onu_spin_lock_release)(&psm_lock, ONU_LOCK_MODE_NONE, flags,
				"psm_state_get");
	return v;
}

enum onu_errorcode psm_fsm_enable(struct onu_device *p_dev)
{
	(void)p_dev;
	if (psm_state_get_locked() != 0)
		return ONU_STATUS_ERR;
	psm_event_set(0x800);
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_disable(struct onu_device *p_dev)
{
	uint32_t i;

	(void)p_dev;
	if (psm_state_get_locked() == 0)
		return ONU_STATUS_OK;

	psm_event_set(0x1000);

	for (i = 100; i != 0; i--) {
		uint32_t v = psm_state_get_locked();

		IFXOS_MSecSleep(10);
		if (v == 0)
			return ONU_STATUS_OK;
	}

	ONU_DEBUG_ERR("PSM IDLE state wait timeout");
	return ONU_STATUS_ERR;
}
uint8_t gpe_vinax_tag_shadow[4];

enum onu_errorcode gpe_vinax_tag_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t instance = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (instance >= 4) {
		ONU_DEBUG_ASSERT751("gpe_vinax_tag_cfg_get", 2907, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;	/* 0x43 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3f */
	tbl.index = instance;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	o[0] = instance;
	o[1] = (entry.data.message.data[2] >> 30) & 0x1;
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vinax_tag_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t instance = in[0], v;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	if (instance >= 4) {
		ONU_DEBUG_ASSERT751("gpe_vinax_tag_cfg_set", 2876, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index = instance;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"gpe_vinax_tag_cfg_set");
		return ret;
	}
	v = entry.data.message.data[2];
	v = (v & ~(1u << 30)) | (in[1] ? (1u << 30) : 0);
	entry.data.message.data[2] = v;
	ret = gpe_table_entry_set(p_dev, &entry);
	gpe_vinax_tag_shadow[instance] = (uint8_t)in[1];
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"gpe_vinax_tag_cfg_set");
	return ret;
}

enum onu_errorcode gpe_omci_mt_enable_set(struct onu_device *p_dev, void *buf)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;

	p_dev->omci_mt_enable = (int32_t)*(const uint32_t *)buf;
	IFXOS_MutexRelease(&ctrl->list_lock);
	return ONU_STATUS_OK;
}

static uint8_t gtc_watchdog_enable;

enum onu_errorcode gtc_watchdog_set(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	gtc_watchdog_enable = (*(const uint32_t *)buf) ? 1 : 0;
	return ONU_STATUS_OK;
}

enum onu_errorcode gtc_watchdog_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	*(uint32_t *)buf = gtc_watchdog_enable;
	return ONU_STATUS_OK;
}

struct onu_lct_vlan_cfg lan_lct_vlan_cfg[4];

enum onu_errorcode lan_port_lct_vlan_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t lport = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	uint8_t *ob = (uint8_t *)out;

	(void)p_dev;
	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_lct_vlan_cfg_get", 3961, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	o[0] = lport;						/* out[0] = lport */
	o[1] = lan_lct_vlan_cfg[lport].enable;			/* out+4 = enable (zero-ext byte) */
	ob[8] = (uint8_t)(lan_lct_vlan_cfg[lport].vlan >> 8);	/* out+8 = vlan hi */
	ob[9] = (uint8_t)(lan_lct_vlan_cfg[lport].vlan);	/* out+9 = vlan lo */
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_port_lct_vlan_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	const uint8_t *inb = (const uint8_t *)buf;
	uint32_t lport = in[0];

	(void)p_dev;
	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_lct_vlan_cfg_set", 3946, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	lan_lct_vlan_cfg[lport].enable = (in[1] != 0) ? 1 : 0;		/* booleanized in[4] */
	lan_lct_vlan_cfg[lport].vlan = ((uint16_t)inb[8] << 8) | inb[9];
	return ONU_STATUS_OK;
}

struct onu_portmap { uint8_t cnt_lport; uint8_t map[11]; };
extern struct onu_portmap onu_lport2pport;

static struct {
	uint8_t field_a;	/* detection_enable */
	uint8_t latch;		/* already-reported latch */
	uint8_t field_c;	/* lan_port_auto_shutdown */
	uint32_t seq[3];
} lan_loop_det[4];

void lan_loop_det_latch_clear(const uint8_t pport)
{
	if (pport < 4)
		lan_loop_det[pport].latch = 0;
}


static __attribute__((__noipa__))
int lan_ingress_port_enable(uint32_t port, uint8_t enable)
{
	static const uint32_t phys[4] = { 3, 2, 1, 0 };

	iqm_iqueue_enable_set(phys[port & 3], (enable & 0xff) ? true : false);
	return 0;
}

enum onu_errorcode lan_port_loop_detection_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t lport = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	uint8_t pport;

	(void)p_dev;
	if (lport >= onu_lport2pport.cnt_lport) {
		ONU_DEBUG_ASSERT751("lan_port_loop_detection_cfg_get", 3550, "in->lport >= ctrl->lport2pport.cnt_lport");
		return ONU751_VALUE_RANGE_ERR;
	}
	pport = onu_lport2pport.map[lport];
	if (pport >= ARRAY_SIZE(lan_loop_det))
		return ONU751_VALUE_RANGE_ERR;
	o[0] = lport;
	o[1] = lan_loop_det[pport].field_a;		/* out+4 = detection_enable */
	o[2] = lan_loop_det[pport].field_c;		/* out+8 = lan_port_auto_shutdown */
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_port_loop_detection_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t lport = in[0];
	uint8_t pport, new_c;

	(void)p_dev;
	if (lport >= onu_lport2pport.cnt_lport) {
		ONU_DEBUG_ASSERT751("lan_port_loop_detection_cfg_set", 3526, "param->lport >= ctrl->lport2pport.cnt_lport");
		return ONU751_VALUE_RANGE_ERR;
	}
	pport = onu_lport2pport.map[lport];
	if (pport >= ARRAY_SIZE(lan_loop_det))
		return ONU751_VALUE_RANGE_ERR;
	new_c = (in[2] != 0) ? 1 : 0;			/* in[8] booleanized (lan_port_auto_shutdown) */
	if (lan_loop_det[pport].field_c != new_c)
		lan_loop_det[pport].latch = 0;
	lan_loop_det[pport].field_c = new_c;
	lan_loop_det[pport].field_a = (in[1] != 0) ? 1 : 0;	/* in[4] booleanized (detection_enable) */
	return ONU_STATUS_OK;
}

static uint8_t lan_mac_cache[11][6];

static enum onu_errorcode lan_port_mac_set_ll(struct onu_control *ctrl, uint32_t lport, const uint8_t *mac)
{
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;	/* 0x43 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3f */
	tbl.index = lport;
	memcpy(&entry, &tbl, sizeof(struct gpe_table));
	entry.result = 0;
	ret = TABLE_GET(ctrl, &entry);
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"lan_port_mac_set");
		return ret;
	}
	entry.data.message.data[6] = (entry.data.message.data[6] & 0xffff0000u) |
				     ((uint32_t)mac[0] << 8) | mac[1];
	entry.data.message.data[7] = ((uint32_t)mac[2] << 24) | ((uint32_t)mac[3] << 16) |
				     ((uint32_t)mac[4] << 8) | mac[5];
	/* ⚠ SIDE EFFECT ACCEPTED KNOWINGLY: going straight to intcmd skips
	   gpe_table_entry_set's ONU_DEBUG_MSG("tes SET id=...") trace for LAN-port MAC writes.
	   MSG is silent at ONU_DBG_ERR, so it is diagnostic-only and not observable. */
	ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);
	if (ret == ONU_STATUS_OK && lport < 11)
		memcpy(lan_mac_cache[lport], mac, 6);
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"lan_port_mac_set");
	return ret;
}

/* The p_dev form, for the single pre-existing caller (lan_port_mac_cfg_set). */
static enum onu_errorcode lan_port_mac_set(struct onu_device *p_dev, uint32_t lport, const uint8_t *mac)
{
	return lan_port_mac_set_ll(p_dev->ctrl, lport, mac);
}

enum onu_errorcode lan_port_mac_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t pport = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	uint8_t *ob = (uint8_t *)out;
	uint32_t lport, d6, d7;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (pport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_mac_cfg_get", 2973, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	o[0] = pport;					/* echo */
	for (lport = 0; lport < onu_lport2pport.cnt_lport; lport++)	/* reverse map search */
		if (onu_lport2pport.map[lport] == pport)
			break;
	if (lport >= onu_lport2pport.cnt_lport)
		return ONU_STATUS_ERR;
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index = lport;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	d6 = entry.data.message.data[6];
	d7 = entry.data.message.data[7];
	ob[4] = (uint8_t)(d6 >> 8);	/* mac[0] */
	ob[5] = (uint8_t)(d6);		/* mac[1] */
	ob[6] = (uint8_t)(d7 >> 24);	/* mac[2] */
	ob[7] = (uint8_t)(d7 >> 16);	/* mac[3] */
	ob[8] = (uint8_t)(d7 >> 8);	/* mac[4] */
	ob[9] = (uint8_t)(d7);		/* mac[5] */
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_port_mac_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	const uint8_t *mac = (const uint8_t *)buf + 4;
	uint32_t pport = in[0], lport;

	if (pport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_mac_cfg_set", 2953, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	for (lport = 0; lport < onu_lport2pport.cnt_lport; lport++)	/* every match, no break */
		if (onu_lport2pport.map[lport] == pport)
			(void)lan_port_mac_set(p_dev, lport, mac);
	return ONU_STATUS_OK;
}

static struct {
	uint32_t sent;
	uint32_t rsvd1, rsvd2;		/* rest of the 12B stride: untouched here (RX-side loop handler, out of scope) */
} loop_test_stat[4];

enum onu_errorcode lan_port_loop_detection_packet_send(struct onu_device *p_dev, void *buf)
{
	const uint8_t *in = (const uint8_t *)buf;
	uint32_t lport = *(const uint32_t *)buf;
	uint8_t frame[64];
	uint8_t pport;
	unsigned tag_off;
	int ret;

	(void)p_dev;

	if (lport >= onu_lport2pport.cnt_lport) {
		ONU_DEBUG_ASSERT751("lan_port_loop_detection_packet_send", 3575, "param->lport >= ctrl->lport2pport.cnt_lport");
		return ONU751_VALUE_RANGE_ERR;
	}
	pport = onu_lport2pport.map[lport];
	if (pport >= ARRAY_SIZE(loop_test_stat))
		return ONU751_VALUE_RANGE_ERR;

	memset(frame, 0, sizeof(frame));

	frame[0] = (uint8_t)((lport + 16) * 8);		/* egress_qid = LOW8(lport*8 + 0x80) */
	frame[1] = 0;					/* ingress_info */
	frame[2] = 0xFF;				/* gpix (don't-care in ex_dir=0 path) */
	frame[3] = 0x20;				/* ctrl: ext_bytes=bit5; ex_side=ex_dir=0 */

	memset(&frame[8], 0xFF, 6);
	memcpy(&frame[14], lan_mac_cache[lport], 6);

	tag_off = 20;					/* first tag position, right after src MAC */

	if (in[4] != 0 || in[5] != 0) {
		frame[20] = 0x88; frame[21] = 0xa8;
		frame[22] = in[4];
		frame[23] = in[5];
		tag_off = 24;
	}

	if (in[6] != 0 || in[7] != 0) {
		frame[tag_off]     = 0x81;
		frame[tag_off + 1] = 0x00;
		frame[tag_off + 2] = in[6];
		frame[tag_off + 3] = in[7];
		tag_off += 4;
	}

	frame[tag_off]     = 0xFF;
	frame[tag_off + 1] = 0xFA;
	loop_test_stat[pport].sent++;
	frame[tag_off + 2] = (uint8_t)(loop_test_stat[pport].sent >> 24);
	frame[tag_off + 3] = (uint8_t)(loop_test_stat[pport].sent >> 16);
	frame[tag_off + 4] = (uint8_t)(loop_test_stat[pport].sent >> 8);
	frame[tag_off + 5] = (uint8_t)(loop_test_stat[pport].sent);

	snprintf((char *)&frame[tag_off + 6], (size_t)(0x3a - tag_off), "Loop Test%u", lport);

	ret = net_pdu_write(ONU_NET_NETDEV_EXC_PORT, sizeof(frame), frame);	/* port 5, plen 0x40 */
	return (ret != 0) ? (enum onu_errorcode)-1 : ONU_STATUS_OK;
}


static uint32_t onu_asc0_pin_value;
static int32_t onu_los_pin_value = -1;
static uint8_t  tod_pin_store[20];

static uint32_t tod_pin_word0_get(void)
{
	uint32_t w;

	memcpy(&w, tod_pin_store, sizeof(w));
	return w;
}

static void tod_pin_word0_set(const uint32_t w)
{
	memcpy(tod_pin_store, &w, sizeof(w));
}

static int onu_los_pin_setup(const int32_t old_pin, const int32_t new_pin);
static int onu_asc0_pin_function_set(const uint32_t function);

enum onu_errorcode onu_asc0_pin_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	*(uint32_t *)buf = onu_asc0_pin_value;
	return ONU_STATUS_OK;
}

enum onu_errorcode onu_asc0_pin_cfg_set(struct onu_device *p_dev, void *buf)
{
	uint32_t value = *(const uint32_t *)buf;

	(void)p_dev;
	if ((value - 1) >= 4) {
		ONU_DEBUG_ASSERT751("onu_asc0_pin_cfg_set", 1957, "param->function <= ONU_ASC0_PIN_FUNCTION_NONE || param->function > ONU_ASC0_PIN_FUNCTION_3");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (onu_asc0_pin_function_set(value) != 0)
		return ONU_STATUS_ERR;
	onu_asc0_pin_value = value;
	return ONU_STATUS_OK;
}

enum onu_errorcode onu_los_pin_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	*(uint32_t *)buf = onu_los_pin_value;
	return ONU_STATUS_OK;
}

enum onu_errorcode onu_los_pin_cfg_set(struct onu_device *p_dev, void *buf)
{
	uint32_t value = *(const uint32_t *)buf;

	(void)p_dev;
	if (value == 5 && tod_pin_word0_get() != 0)
		return ONU_STATUS_ERR;
	if (onu_los_pin_setup(onu_los_pin_value, (int32_t)value) != 0)
		return ONU_STATUS_ERR;
	if (value == 5)
		tod_pin_word0_set(4);
	if (onu_los_pin_value == 5)
		tod_pin_word0_set(0);
	onu_los_pin_value = (int32_t)value;
	return ONU_STATUS_OK;
}


static enum onu_errorcode gpe_enqueue_row_read(struct onu_device *p_dev, uint32_t qid,
					       uint32_t *cnt, uint32_t *en)
{
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t row = qid >> 5;

	if (row >= 8)
		return ONU751_VALUE_RANGE_ERR;
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = 0x44;
	tbl.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3f */
	tbl.index = row;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	if (cnt)
		*cnt = entry.data.message.data[0];
	if (en)
		*en = (entry.data.message.data[0] & (1u << (qid & 0x1f))) != 0;
	return ONU_STATUS_OK;
}

static enum onu_errorcode gpe_enqueue_row_write(struct onu_device *p_dev, uint32_t qid,
						uint32_t value)
{
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	uint32_t row = (qid >> 5) & 0x7ff;

	if (row >= 8)
		return ONU751_VALUE_RANGE_ERR;

	memset(&tbl, 0, sizeof(tbl));
	memset(&entry, 0, sizeof(entry));
	tbl.id = 0x44;
	tbl.instance = ONU_GPE_ALL_PE_MASK;		/* 0x3f */
	tbl.index = row;
	entry.id = tbl.id;
	entry.instance = tbl.instance;
	entry.index = tbl.index;
	entry.data.message.data[0] = value;		/* semantic word 0, formula-derived */

	return gpe_table_entry_set(p_dev, &entry);
}

enum onu_errorcode gpe_enqueue_enable_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t qid = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	uint32_t en = 0;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	if (qid >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_enqueue_enable_get", 1665, "in->val >= ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	onu_spin_lock_get(&enqueue_lock, ONU_LOCK_MODE_NONE, &flags);
	ret = gpe_enqueue_row_read(p_dev, qid, NULL, &en);
	o[0] = qid;				/* out[0] = qid echo */
	o[1] = en;				/* out[1] = enable bool */
	(onu_spin_lock_release)(&enqueue_lock, ONU_LOCK_MODE_NONE, flags,
				"gpe_enqueue_enable_get");
	return ret;
}

enum onu_errorcode gpe_bridge_total_counter_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t bridge = *(const uint32_t *)in;
	enum onu_errorcode ret;

	if (bridge >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_bridge_total_counter_get", 5198, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}
	ret = gpe_bridge_cnt_get(p_dev->ctrl, bridge,
				 (struct gpe_cnt_bridge_val *)((uint8_t *)out + 4));
	if (ret != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	*(uint32_t *)out = bridge;
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_bridge_port_total_counter_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t port = *(const uint32_t *)in;

	if (port >= gpe_cap_cache.max_bridge_port) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_total_counter_get", 5217, "in->index >= ONU_GPE_CAP_MAX_BRIDGE_PORT(ctrl)");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (!gpe_bridge_port_valid(p_dev->ctrl, port)) {
		memset((uint8_t *)out + 4, 0, sizeof(struct gpe_cnt_bridge_port_val));
		return ONU_STATUS_ERR;
	}
	if (gpe_bridge_port_cnt_get(p_dev->ctrl, port,
				    (struct gpe_cnt_bridge_port_val *)((uint8_t *)out + 4)) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
	*(uint32_t *)out = port;			/* echo */
	return ONU_STATUS_OK;
}

static uint32_t mac_filter_cnt[256];

static void mac_filter_pack(struct gpe_table_entry *e, uint32_t index, const uint8_t *mac)
{
	memset(e, 0, sizeof(*e));
	e->id = 0x13;					/* MAC filter table */
	e->instance = ONU_GPE_ALL_PE_MASK;		/* 0x3f */
	e->index = index;
	e->data.message.data[0] = ((uint32_t)mac[2] << 24) | ((uint32_t)mac[3] << 16) |
				  ((uint32_t)mac[4] << 8) | mac[5];
	e->data.message.data[1] = ((uint32_t)mac[0] << 8) | mac[1];	/* hi16 = 0 */
}

static enum onu_errorcode mac_filter_use(struct onu_device *p_dev, uint32_t idx_or_auto,
					 const uint8_t *mac, uint32_t *out_index)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t index;
	unsigned long flags = 0;

	onu_spin_lock_get(&mac_filter_lock, ONU_LOCK_MODE_NONE, &flags);
	mac_filter_pack(&entry, (idx_or_auto == 0xffffffff) ? 0 : idx_or_auto, mac);
	entry.nil = (idx_or_auto == 0xffffffff) ? 1u : 0u;
	ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_ADD);
	if (ret != ONU_STATUS_OK && ret != GPE_STATUS_COP_ENTRY_EXISTS) {	/* -0xfa4 = success-like */
		(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
					"mac_filter_use");
		return ret;
	}
	index = entry.index;				/* HW-assigned, read back */
	if (index >= 256) {
		(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
					"mac_filter_use");
		return GPE_STATUS_COP_OUT_OF_MEMORY;	/* -0xfa3 */
	}
	if (out_index)
		*out_index = index;
	mac_filter_cnt[index]++;
	(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
				"mac_filter_use");
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_mac_filter_add(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	uint32_t idx = 0;
	enum onu_errorcode ret;

	ret = mac_filter_use(p_dev, i[0], (const uint8_t *)in + 4, &idx);
	o[0] = (i[0] != 0xffffffff) ? i[0] : idx;	/* out[0] = caller idx or assigned */
	o[1] = idx;					/* out[1] = assigned */
	return ret;
}

enum onu_errorcode gpe_mac_filter_delete(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table_entry entry;
	uint32_t found;
	unsigned long flags = 0;

	onu_spin_lock_get(&mac_filter_lock, ONU_LOCK_MODE_NONE, &flags);
	mac_filter_pack(&entry, i[0], (const uint8_t *)in + 4);
	if (gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_GET) != ONU_STATUS_OK) {
		o[0] = 0; o[1] = 0;			/* not found */
		(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
					"mac_filter_unuse");
		return ONU_STATUS_OK;
	}
	found = entry.index;
	if (found < 256)
		mac_filter_cnt[found] = 0;
	entry.index = i[0];				/* restore before DELETE */
	if (gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_DELETE) != ONU_STATUS_OK) {
		o[0] = 0; o[1] = 0;
		(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
					"mac_filter_unuse");
		return ONU_STATUS_OK;
	}
	o[0] = entry.nil ? 0xffffffffu : ((entry.index == found) ? i[0] : entry.index);
	o[1] = found;
	(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
				"mac_filter_unuse");
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_mac_filter_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *i = (const uint32_t *)buf;
	const uint8_t *mac = (const uint8_t *)buf + 4;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	onu_spin_lock_get(&mac_filter_lock, ONU_LOCK_MODE_NONE, &flags);
	memset(&entry, 0, sizeof(entry));
	entry.id = 0x13;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = i[0];
	ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);	/* precheck (cmd3) */
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
					"mac_filter_set");
		return ret;
	}
	entry.data.message.data[0] = ((uint32_t)mac[2] << 24) | ((uint32_t)mac[3] << 16) |
				     ((uint32_t)mac[4] << 8) | mac[5];
	entry.data.message.data[1] = (entry.data.message.data[1] & 0xffff0000u) |
				     ((uint32_t)mac[0] << 8) | mac[1];
	ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);	/* cmd4 */
	(onu_spin_lock_release)(&mac_filter_lock, ONU_LOCK_MODE_NONE, flags,
				"mac_filter_set");
	return ret;
}



/** Big-endian 32-bit read from an arbitrary byte pointer (used for packing
 *  raw ioctl-buffer bytes into .data.message.data[] words — every multi-byte
 *  field in the ioctl `buf`/`in` layouts is big-endian, matching the target's
 *  own endianness and every existing packer in this file, e.g.
 *  gpe_acl_pack_lane0's acl_row_st32/ld32 helpers). */
static inline uint32_t mc_be32_at(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8)  |  (uint32_t)p[3];
}

static inline uint8_t bridge_egress_port_byte(const struct gpe_table_entry *row, unsigned i)
{
	unsigned data_rel;	/* byte offset relative to row->data, 0..31 */
	unsigned word, shift;

	if (i >= 16)
		return 0;
	data_rel = 23u - i;		/* RESOLVED: == (0x27 - i) - 0x10 (post-nil-fix data base) */
	word = data_rel / 4;
	shift = (3 - (data_rel % 4)) * 8;	/* byte within word, BE: byte0=MSB */
	return (uint8_t)((row->data.message.data[word] >> shift) & 0x7f);
}


static enum onu_errorcode pe_lan_bridge_lookup(struct onu_device *p_dev,
					  uint32_t port_index, uint32_t out2[2])
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t index2, bridge_index, hi16;

	if (port_index >= 4) {
		ONU_DEBUG_ERR("LAN port index error, %u vs %u", port_index, 4u);
		return ONU751_VALUE_RANGE_ERR;
	}

	/* --- step 1: LAN_PORT (0x43), idx = port_index --- */
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;		/* 0x43 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index = port_index;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	if (entry.data.message.data[4] & 0x80u) {
		ONU_DEBUG_ERR("bridging interworking option expected for MC MAC forwarding");
		return GPE_STATUS_CONFIG_MISMATCH;
	}
	if ((entry.data.message.data[0] & 0x80000000u) == 0)
		return GPE_STATUS_NOT_AVAILABLE;
	index2 = entry.data.message.data[4] & 0x7f;

	/* --- step 2: BRIDGE_PORT (0x41), idx = index2 --- */
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;		/* 0x41 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index = index2;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	if ((entry.data.message.data[0] & 0x80000000u) == 0)	/* RESOLVED: data[0], same site as step 1 */
		return GPE_STATUS_NOT_AVAILABLE;
	/* bits[18:16] of data[3], as the vendor's driver extracts them. This is
	 * ALSO the value step 3 must index the BRIDGE table by. */
	bridge_index = (entry.data.message.data[3] >> 16) & 0x7;
	out2[1] = bridge_index;

	memset(&entry, 0, sizeof(entry));
	entry.id = ONU_GPE_BRIDGE_TABLE_ID;		/* 0x4c */
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = bridge_index;			/* RESOLVED: bridge_index, not index2 */
	ret = gpe_table_entry_intresp(ctrl, &entry, ONU_GPE_COP_GET);
	if (ret != ONU_STATUS_OK)
		return ret;
	hi16 = (entry.data.message.data[6] >> 16) & 0xffffu;	/* CONFIRMED CORRECT (item 4), ==
								   .bridge.flooding_bridge_port_enable;
								   see this function's header comment for
								   the cross-check that resolves the old
								   note (E) contradiction */
	if (bridge_egress_port_byte(&entry, port_index) != index2)
		return GPE_STATUS_NOT_AVAILABLE;
	if (((hi16 >> port_index) & 1) == 0)
		return GPE_STATUS_NOT_AVAILABLE;
	out2[0] = 1u << port_index;
	return ONU_STATUS_OK;
}


static __attribute__((__noipa__)) enum onu_errorcode cop_hash_list_probe(struct onu_device *p_dev,
					 uint32_t hash_id, uint32_t list_id,
					 const uint8_t *key, uint32_t key_bits,
					 struct gpe_table_entry *out_row)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry probe;
	enum onu_errorcode ret;
	uint32_t key_words = (key_bits + 16) / 32;	/* mirrors cop_table_entry_searchr's own rounding */
	uint32_t i, bucket;

	memset(&probe, 0, sizeof(probe));
	probe.id = hash_id;
	probe.instance = ONU_GPE_ALL_PE_MASK;
	for (i = 0; i < key_words && i < 8; i++)
		probe.data.message.data[i] = mc_be32_at(key + i * 4);

	ret = gpe_table_entry_intresp(ctrl, &probe, ONU_GPE_COP_GET);
	if (ret != ONU_STATUS_OK)
		return ret;
	if (probe.result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;

	bucket = (probe.data.message.data[0] >> 16) & 0x3fffu;

	memset(out_row, 0, sizeof(*out_row));
	out_row->id = list_id;
	out_row->instance = ONU_GPE_ALL_PE_MASK;
	out_row->index = bucket;
	for (i = 0; i < key_words && i < 8; i++)
		out_row->data.message.data[i] = mc_be32_at(key + i * 4);
	ret = gpe_table_entry_intresp(ctrl, out_row, ONU_GPE_COP_GET);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_MSG("Error occoured: %d", ret);
		return ret;
	}
	if (out_row->result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;

	return gpe_table_entry_intresp(ctrl, out_row, ONU_GPE_COP_READ);
}
/* NOTE on `instance` above: gpe_table_entry_intresp/intcmd RECOMPUTE
 * `instance = GPE_TABLE_COP(id)` internally for every non-PE (COP) id and
 * overwrite whatever the caller passed (verified by reading both functions'
 * COP branches directly) — the value here is genuinely a don't-care, set to
 * ONU_GPE_ALL_PE_MASK only to visually match this file's other COP-table
 * callers (e.g. mac_filter_pack), not because it does anything. */

static enum onu_errorcode cop_hash_list_find(struct onu_control *ctrl, uint32_t hash_id,
					uint32_t list_id, struct gpe_table_entry *row)
{
	struct gpe_table_entry e;
	enum onu_errorcode ret;

	memset(&e, 0, sizeof(e));
	e.id = hash_id;
	e.instance = ONU_GPE_ALL_PE_MASK;		/* don't-care: intresp recomputes it (NOTE above) */
	e.index = 0;
	memcpy(&e.data, &row->data, sizeof(e.data));
	ret = gpe_table_entry_intresp(ctrl, &e, ONU_GPE_COP_GET);
	if (ret != ONU_STATUS_OK)
		return ret;
	if (e.result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;

	e.index = (e.data.message.data[0] >> 16) & 0x3fffu;
	e.id = list_id;
	memcpy(&e.data, &row->data, sizeof(e.data));
	ret = gpe_table_entry_intresp(ctrl, &e, ONU_GPE_COP_GET);
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_MSG("Error occoured: %d", ret);
		return ret;
	}
	if (e.result != COP_STATUS_SUCCESS)
		return GPE_STATUS_COP_ENTRY_NOT_FOUND;
	row->index = e.index;
	return ONU_STATUS_OK;
}


/* Bare-numbering avoided per this task's HARD RULE ("Missing ID -> PROPOSE
 * (COP<<OFFSET)|n ... don't bare-number") — computed exactly like every
 * existing ONU_GPE_*_TABLE_ID macro, so these can be deleted verbatim once
 * the real ONU_GPE_IPV6_REDUCTION_{HASH_,}TABLE_ID defines (header item 2
 * above) land in include/drv_onu_resource_gpe_tables.h. */
#define MC_IPV6_REDUCTION_HASH_ID	((ONU_GPE_COP_TBL << GPE_TABLE_COP_OFFSET) | 2)	/* = 26 */
#define MC_IPV6_REDUCTION_LIST_ID	((ONU_GPE_COP_TBL << GPE_TABLE_COP_OFFSET) | 3)	/* = 27 */

static void ipv6_reduction_row_init(struct gpe_table_entry *row, const uint8_t key[16]);

static enum onu_errorcode ipv6_reduction_lookup(struct onu_device *p_dev,
						const uint8_t key[16],
						struct gpe_table_entry *out)
{
	ipv6_reduction_row_init(out, key);
	return cop_hash_list_find(p_dev->ctrl, MC_IPV6_REDUCTION_HASH_ID, MC_IPV6_REDUCTION_LIST_ID,
			     out);
}

static noinline enum onu_errorcode ipv6_reduct_entry_find(struct onu_device *p_dev,
						 const uint8_t key[16],
						 struct gpe_table_entry *out)
{
	enum onu_errorcode ret;
	unsigned long flags = 0;

	ipv6_reduction_row_init(out, key);
	onu_spin_lock_get(&ipv6_reduction_lock, ONU_LOCK_MODE_NONE, &flags);
	ret = cop_hash_list_find(p_dev->ctrl, MC_IPV6_REDUCTION_HASH_ID, MC_IPV6_REDUCTION_LIST_ID,
			    out);
	onu_spin_lock_release(&ipv6_reduction_lock, ONU_LOCK_MODE_NONE, flags);
	return ret;
}

static void ipv6_reduction_row_init(struct gpe_table_entry *row, const uint8_t key[16])
{
	memset(row, 0, sizeof(*row));
	row->id = MC_IPV6_REDUCTION_LIST_ID;
	row->data.message.data[3] = mc_be32_at(&key[0]);
	row->data.message.data[2] = mc_be32_at(&key[4]);
	row->data.message.data[1] = mc_be32_at(&key[8]);
	row->data.message.data[0] = mc_be32_at(&key[12]);
}

static enum onu_errorcode ipv6_reduction_use_row(struct onu_device *p_dev,
						 const uint8_t key[16],
						 struct gpe_table_entry *row)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	ipv6_reduction_row_init(row, key);
	onu_spin_lock_get(&ipv6_reduction_lock, ONU_LOCK_MODE_NONE, &flags);

	ret = cop_hash_list_find(ctrl, MC_IPV6_REDUCTION_HASH_ID, MC_IPV6_REDUCTION_LIST_ID, row);
	if (ret == ONU_STATUS_OK) {
		row->id = MC_IPV6_REDUCTION_LIST_ID;
		row->result = 0;
		ret = gpe_table_entry_intresp(ctrl, row, ONU_GPE_COP_READ);
		if (ret == ONU_STATUS_OK) {
			uint16_t refcount = row->data.message.data[4] & 0xffffu;

			if (refcount == 0xffffu) {
				ret = GPE_STATUS_COP_OUT_OF_MEMORY;
			} else {
				row->data.message.data[4] = (row->data.message.data[4] & 0xffff0000u) |
									    (uint16_t)(refcount + 1);
				ret = gpe_table_entry_intcmd(ctrl, row, ONU_GPE_COP_WRITE);
			}
		}
	} else if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND) {
		ret = general_add(p_dev, row, MC_IPV6_REDUCTION_HASH_ID,
				  MC_IPV6_REDUCTION_LIST_ID);
	}

	(onu_spin_lock_release)(&ipv6_reduction_lock, ONU_LOCK_MODE_NONE, flags,
				"ipv6_reduct_entry_use");
	return ret;
}

static enum onu_errorcode ipv6_reduction_unuse_entry(struct onu_device *p_dev,
							     struct gpe_table_entry *row)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode rc;
	uint32_t saved_index = 0;
	uint16_t refcount = 0;
	unsigned long flags = 0;

	row->id = MC_IPV6_REDUCTION_LIST_ID;
	onu_spin_lock_get(&ipv6_reduction_lock, ONU_LOCK_MODE_NONE, &flags);

	rc = cop_hash_list_find(ctrl, MC_IPV6_REDUCTION_HASH_ID, MC_IPV6_REDUCTION_LIST_ID, row);
	if (rc == ONU_STATUS_OK)
		rc = gpe_table_entry_intresp(ctrl, row, ONU_GPE_COP_READ);
	if (rc == ONU_STATUS_OK) {
		refcount = row->data.message.data[4] & 0xffffu;
		saved_index = row->index;
		if (refcount == 0) {
			rc = general_delete(p_dev, row, MC_IPV6_REDUCTION_HASH_ID,
					    MC_IPV6_REDUCTION_LIST_ID, NULL);
		} else {
			row->data.message.data[4] = (row->data.message.data[4] & 0xffff0000u) |
							    (uint16_t)(refcount - 1);
			rc = gpe_table_entry_intcmd(ctrl, row, ONU_GPE_COP_WRITE);
		}
	}

	(onu_spin_lock_release)(&ipv6_reduction_lock, ONU_LOCK_MODE_NONE, flags,
				"ipv6_reduct_entry_unuse2");
	row->index = saved_index;
	row->data.message.data[4] = (row->data.message.data[4] & 0xffff0000u) | refcount;
	return rc;
}

static enum onu_errorcode ipv6_reduction_unuse_row(struct onu_device *p_dev,
						   const uint8_t key[16],
						   struct gpe_table_entry *row)
{
	ipv6_reduction_row_init(row, key);
	return ipv6_reduction_unuse_entry(p_dev, row);
}


#define MC_SHORT_FWD_HASH_ID	ONU_GPE_SHORT_FWD_HASH_TABLE_ID		/* 9 */
#define MC_SHORT_FWD_LIST_ID	ONU_GPE_SHORT_FWD_TABLE_MAC_ID		/* 10 */

static enum onu_errorcode mc_short_fwd_find_read(struct onu_device *p_dev, const uint8_t key8[8],
						 struct gpe_table_entry *row)
{
	enum onu_errorcode ret;

	memset(row, 0, sizeof(*row));
	row->id = MC_SHORT_FWD_LIST_ID;
	row->instance = ONU_GPE_ALL_PE_MASK;	/* don't-care: intresp recomputes it for COP ids */
	row->data.message.data[0] = mc_be32_at(key8);
	row->data.message.data[1] = mc_be32_at(key8 + 4);
	ret = cop_hash_list_find(p_dev->ctrl, MC_SHORT_FWD_HASH_ID, MC_SHORT_FWD_LIST_ID, row);
	if (ret != ONU_STATUS_OK)
		return ret;			/* incl. GPE_STATUS_COP_ENTRY_NOT_FOUND (-0x1020) */
	row->id = MC_SHORT_FWD_LIST_ID;		/* 10 */
	row->instance = 1;
	row->result = 0;
	(void)gpe_table_entry_intresp(p_dev->ctrl, row, ONU_GPE_COP_READ);	/* rc NOT tested, as 7.5.1 */
	return ONU_STATUS_OK;
}

static enum onu_errorcode mc_fwd_row_lookup(struct onu_device *p_dev,
					    uint32_t key_code /* 4 = IPv4-MC, 6 = long/IPv6-MC */ ,
					    uint32_t bridge_index /* 3 bits */ ,
					    uint32_t fid /* stored as 8 bits */ ,
					    const uint8_t key4[4] /* arg5 */,
					    struct gpe_table_entry *out_row /* arg6 */)
{
	uint8_t key8[8];

	memset(key8, 0, sizeof(key8));
	memcpy(key8, key4, 4);					/* data[0] */
	key8[4] = (uint8_t)(((key_code & 0xfu) << 4) | (bridge_index & 0x7u));
	key8[5] = (uint8_t)(fid & 0xffu);
	return cop_hash_list_probe(p_dev, MC_SHORT_FWD_HASH_ID, MC_SHORT_FWD_LIST_ID,
			      key8, 64, out_row);
}
static enum onu_errorcode mc_activity_probe(struct onu_device *p_dev,
					    uint32_t key_code ,
					    uint32_t bridge_index ,
					    uint32_t fid ,
					    const uint8_t key4[4],
					    uint32_t *out_activity)
{
	struct gpe_table_entry row;
	uint8_t key8[8];
	enum onu_errorcode ret;

	memset(key8, 0, sizeof(key8));
	memcpy(key8, key4, 4);					/* data[0] */
	key8[4] = (uint8_t)(((key_code & 0xfu) << 4) | (bridge_index & 0x7u));
	key8[5] = (uint8_t)(fid & 0xffu);			/* 8-bit store, see header */
	ret = cop_hash_list_probe(p_dev, MC_SHORT_FWD_HASH_ID, MC_SHORT_FWD_LIST_ID, key8, 64, &row);
	if (ret != ONU_STATUS_OK)
		return ret;

	if (row.data.short_fwd_table_mac_mc.igmp == 0) {
		ONU_DEBUG_ERR("%d.%d.%d.%d MC IPv4 entry IGMP flag mismatch",
			      key4[0], key4[1], key4[2], key4[3]);
		return GPE_STATUS_CONFIG_MISMATCH;
	}

	*out_activity = row.data.short_fwd_table_mac_mc.activity;
	row.data.short_fwd_table_mac_mc.activity = 0;

	return gpe_table_entry_intcmd_masked(p_dev->ctrl, &row, 0x200);
}


#define MC_FWD_MSF_ENABLE	(1u << 11)

static enum onu_errorcode release_mc_filter_channel(struct onu_device *p_dev,
						    uint32_t mode, uint32_t base_index);

static enum onu_errorcode short_fwd_key_commit(struct onu_device *p_dev,
					uint32_t mode /* 4 or 6, == key_code */,
					bool is_mac_key,
					const uint8_t mac_key[6] /* is_mac_key==true only */,
					uint32_t key0 /* is_mac_key==false only: raw data[0] value
							 (mode==6: resolved ipv6-reduction row index) */,
					uint32_t bridge_index /* 3 bits */ ,
					uint32_t fid /* 8 bits, arg10 */,
					bool direct_overwrite /* outer_a1: true -> branch A */,
					bool or_merge /* outer_a2: true -> branch C, else branch B
							 (only consulted when !direct_overwrite;
							  branch B = REMOVE, reached by the short
							  modify verbs with port_add == 0) */,
					uint32_t include_enable_bits /* 4 bits, arg7 */,
					uint32_t port_map_bits /* 16 bits: the port bit (mode=6) or the
								   port bitmask (mode=4) */
,
					bool msf_enable /* arg8 */,
					uint32_t source_filter_pointer /* 9 bits, arg9 */,
					uint32_t igmp )
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row;
	uint8_t key8[8];
	uint32_t data0, hi16;
	enum onu_errorcode ret;

	if (is_mac_key) {
		data0 = ((uint32_t)mac_key[2] << 24) | ((uint32_t)mac_key[3] << 16) |
			((uint32_t)mac_key[4] << 8)  |  (uint32_t)mac_key[5];
		hi16  = ((uint32_t)mac_key[0] << 8) | mac_key[1];
	} else {
		data0 = key0;
		hi16  = 0;
	}

	/* (9,10) hash-probe key == data[0..1] verbatim (2 words / 8 bytes,
	 * matching key_len=64 for cop_tbl_cfg[9] — this IS the actual hash
	 * input). */
	memset(key8, 0, sizeof(key8));
	key8[0] = (uint8_t)(data0 >> 24); key8[1] = (uint8_t)(data0 >> 16);
	key8[2] = (uint8_t)(data0 >> 8);  key8[3] = (uint8_t)data0;
	key8[4] = (uint8_t)(((mode & 0xfu) << 4) | (bridge_index & 0x7u));
	key8[5] = (uint8_t)(fid & 0xffu);
	key8[6] = (uint8_t)(hi16 >> 8);   key8[7] = (uint8_t)hi16;

	ret = mc_short_fwd_find_read(p_dev, key8, &row);
	if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND) {
		memset(&row, 0, sizeof(row));
		row.id = MC_SHORT_FWD_LIST_ID;
		row.instance = ONU_GPE_ALL_PE_MASK;
		row.data.message.data[0] = data0;
		row.data.message.data[1] = ((mode & 0xfu) << 28) | ((bridge_index & 0x7u) << 24) |
					   ((fid & 0xffu) << 16) | (hi16 & 0xffffu);
		row.data.message.data[2] = (1u << 7) |					/* one_port_map_indicator */
					   ((igmp ? 1u : 0u) << 21) |
					   ((source_filter_pointer & 0x1ffu) << 12) |
					   ((msf_enable ? 1u : 0u) << 11) |
					   (include_enable_bits & 0xfu);
		row.data.message.data[3] = port_map_bits & 0xffffu;	/* valid/end/next_entry: HW-managed */
		return gpe_table_entry_do(p_dev, &row, IF_FWD_ADD);
	} else if (ret == ONU_STATUS_OK) {
		uint32_t cur2 = row.data.message.data[2];
		uint32_t cur3lo = row.data.message.data[3] & 0xffffu;
		uint32_t new_ie, new_pm;

		if (igmp != ((cur2 >> 21) & 1u)) {
			if (igmp == 1u && (cur2 & (1u << 21)) == 0u) {
				ONU_DEBUG_WRN("MC entry IGMP flag mismatch found, switch to persistent");
			} else {
				uint32_t d0 = row.data.message.data[0];
				uint32_t h16 = row.data.message.data[1] & 0xffffu;	/* data[1] low half */

				if (is_mac_key)
					ONU_DEBUG_ERR("%02X:%02X:%02X:%02X:%02X:%02X MC MAC entry IGMP flag mismatch",
						      h16 >> 8, h16 & 0xffu, d0 >> 24, (d0 >> 16) & 0xffu,
						      (d0 >> 8) & 0xffu, d0 & 0xffu);
				else
					ONU_DEBUG_ERR("%d.%d.%d.%d MC IPv4 entry IGMP flag mismatch",
						      d0 >> 24, (d0 >> 16) & 0xffu, (d0 >> 8) & 0xffu, d0 & 0xffu);
				return GPE_STATUS_CONFIG_MISMATCH;
			}
		}

		if (direct_overwrite) {
			new_ie = include_enable_bits & 0xfu;
			new_pm = port_map_bits & 0xffffu;
		} else if (or_merge) {
			new_ie = (cur2 & 0xfu) | (include_enable_bits & 0xfu);
			new_pm = cur3lo | (port_map_bits & 0xffffu);
		} else {
			new_ie = (cur2 & 0xfu) & ~(include_enable_bits & 0xfu);
			new_pm = cur3lo & ~(port_map_bits & 0xffffu);
		}
		if ((cur2 & MC_FWD_MSF_ENABLE) != 0u && !msf_enable)
			(void)release_mc_filter_channel(p_dev, mode == 6u ? 6u : 4u, (cur2 >> 12) & 0x1ffu);

		row.data.message.data[2] = (cur2 & ~0x1ff80fu) | new_ie |
					   ((source_filter_pointer & 0x1ffu) << 12) |
					   ((msf_enable ? 1u : 0u) << 11);
		row.data.message.data[3] = (row.data.message.data[3] & 0xffff0000u) | new_pm;
		(void)gpe_table_entry_intcmd(ctrl, &row, ONU_GPE_COP_WRITE);
		return ONU_STATUS_OK;
	}
	return ret;
}


static enum onu_errorcode mc_capability_bitmask(struct onu_device *p_dev,
						uint32_t index /* port_or_vid_index */,
						uint32_t out2[2])
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry bridge_row, bp_row;
	enum onu_errorcode ret;
	uint32_t i, hi16, candidate;

	out2[0] = 0;
	out2[1] = index;

	memset(&bridge_row, 0, sizeof(bridge_row));
	bridge_row.id = ONU_GPE_BRIDGE_TABLE_ID;
	bridge_row.instance = ONU_GPE_ALL_PE_MASK;
	bridge_row.index = index;
	ret = gpe_table_entry_intresp(ctrl, &bridge_row, ONU_GPE_COP_GET);
	if (ret != ONU_STATUS_OK)
		return ret;
	hi16 = (bridge_row.data.message.data[6] >> 16) & 0xffffu;

	for (i = 0; i < 16; i++) {
		candidate = bridge_egress_port_byte(&bridge_row, i);

		memset(&bp_row, 0, sizeof(bp_row));
		bp_row.id = ONU_GPE_BRIDGE_PORT_TABLE_ID;		/* 0x41 */
		bp_row.instance = ONU_GPE_ALL_PE_MASK;		/* 0x3f */
		bp_row.index = candidate;
		ret = gpe_table_entry_intresp(ctrl, &bp_row, ONU_GPE_COP_GET);
		if (ret != ONU_STATUS_OK)
			return ret;
		if ((bp_row.data.message.data[0] & 0x80000000u) == 0)
			continue;
		if (((bp_row.data.message.data[0] >> 8) & 3u) - 2u >= 2u)
			continue;
		if (((hi16 >> i) & 1u) == 0)
			continue;
		out2[0] |= 1u << i;
	}
	return ONU_STATUS_OK;
}



#define MC_DS_SRC_FILTER_ID	((ONU_GPE_COP_MSF << GPE_TABLE_COP_OFFSET) | 2)	/* = 34 */
#define MC_SRC_FILTER_LAST_HEAD	(ONU_GPE_DS_MC_IPV4_SOURCE_FILTER_TABLE_SIZE - 8u)

static enum onu_errorcode find_free_mc_filter_channel(struct onu_device *p_dev, uint32_t *out_index)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row;
	enum onu_errorcode ret;
	uint32_t i;

	for (i = 0; i < 512; i += 8) {
		memset(&row, 0, sizeof(row));
		row.id = MC_DS_SRC_FILTER_ID;
		row.instance = 1;
		row.index = i;
		ret = gpe_table_entry_intresp(ctrl, &row, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if ((row.data.message.data[3] & 0x80000000u) == 0) {	/* the row's valid bit */
			*out_index = i;
			return ONU_STATUS_OK;
		}
	}
	return GPE_STATUS_NOT_AVAILABLE;
}

static enum onu_errorcode write_mc_filter_channel(struct onu_device *p_dev,
						  uint32_t mode /* 4 or 6 */,
						  uint32_t base_index,
						  const uint8_t *entries
,
						  uint32_t count)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row;
	enum onu_errorcode ret;
	uint32_t i;
	const uint8_t *key6 = NULL;

	if (base_index > MC_SRC_FILTER_LAST_HEAD)
		return ONU751_VALUE_RANGE_ERR;

	if (entries != NULL)
		key6 = entries + 4;

	for (i = 0; i < 8; i++) {
		memset(&row, 0, sizeof(row));
		row.id = MC_DS_SRC_FILTER_ID;
		row.instance = 1;
		row.index = base_index + i;

		if (i < count) {
			uint32_t tag_nibble = 0, cross_ref = 0;

			if (entries != NULL) {
				tag_nibble = mc_be32_at(entries + i * 20) & 0xf;
				if (mode == 4)
					cross_ref = mc_be32_at(entries + i * 20 + 4);
			}
			if (mode == 6) {
				/* per-slot use/create of SOURCE 0's row */
				struct gpe_table_entry ipv6_row;

				ret = ipv6_reduction_use_row(p_dev, key6, &ipv6_row);
				if (ret != ONU_STATUS_OK)
					return ret;
				cross_ref = ipv6_row.index;
			}
			row.data.message.data[0] = cross_ref;
			row.data.message.data[1] = mode & 0x7u;
			row.data.message.data[2] = tag_nibble;
			row.data.message.data[3] = 0x80000000u | ((i == count - 1) ? 0x40000000u : 0);
		}

		ret = gpe_table_entry_intcmd(ctrl, &row, ONU_GPE_COP_WRITE);
		if (ret != ONU_STATUS_OK)
			return ret;
	}
	return ONU_STATUS_OK;
}

static enum onu_errorcode release_mc_filter_channel(struct onu_device *p_dev,
						    uint32_t mode, uint32_t base_index)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row, ref;
	enum onu_errorcode ret;
	uint32_t i;

	if (base_index > MC_SRC_FILTER_LAST_HEAD)
		return ONU751_VALUE_RANGE_ERR;

	for (i = 0; i < 8; i++) {
		if (mode == 6) {
			memset(&row, 0, sizeof(row));
			row.id = MC_DS_SRC_FILTER_ID;
			row.instance = 1;
			row.index = base_index + i;
			ret = gpe_table_entry_intresp(ctrl, &row, ONU_GPE_COP_READ);
			if (ret != ONU_STATUS_OK)
				return ret;
			if ((row.data.message.data[3] & 0x80000000u) &&
			    (row.data.message.data[1] & 0x7u) == mode) {
				memset(&ref, 0, sizeof(ref));
				ref.id = MC_IPV6_REDUCTION_LIST_ID;
				ref.instance = 1;
				ref.index = row.data.message.data[0];
				ret = gpe_table_entry_intresp(ctrl, &ref, ONU_GPE_COP_READ);
				if (ret != ONU_STATUS_OK)
					return ret;
				ret = ipv6_reduction_unuse_entry(p_dev, &ref);
				if (ret != ONU_STATUS_OK)
					return ret;
			}
		}
		memset(&row, 0, sizeof(row));
		row.id = MC_DS_SRC_FILTER_ID;
		row.instance = 1;
		row.index = base_index + i;
		ret = gpe_table_entry_intcmd(ctrl, &row, ONU_GPE_COP_WRITE);
		if (ret != ONU_STATUS_OK)
			return ret;
	}
	return ONU_STATUS_OK;
}


_Static_assert(sizeof(struct gpe_mac_mc_port) == 18,
	       "gpe_mac_mc_port: FIO_GPE_SHORT_FWD_MAC_MC_PORT_ADD/DELETE size_in is 18");
_Static_assert(__builtin_offsetof(struct gpe_mac_mc_port, lport) == 0x04 &&
	       __builtin_offsetof(struct gpe_mac_mc_port, igmp) == 0x08 &&
	       __builtin_offsetof(struct gpe_mac_mc_port, mc_mac) == 0x0c,
	       "gpe_mac_mc_port: the 7.5.1 handlers' member offsets");
_Static_assert(sizeof(struct gpe_mac_mc_port_modify) == 26,
	       "gpe_mac_mc_port_modify: FIO_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY size_in is 26");
_Static_assert(__builtin_offsetof(struct gpe_mac_mc_port_modify, port_map_index) == 0x04 &&
	       __builtin_offsetof(struct gpe_mac_mc_port_modify, port_add) == 0x08 &&
	       __builtin_offsetof(struct gpe_mac_mc_port_modify, fid) == 0x0c &&
	       __builtin_offsetof(struct gpe_mac_mc_port_modify, igmp) == 0x10 &&
	       __builtin_offsetof(struct gpe_mac_mc_port_modify, mc_mac) == 0x14,
	       "gpe_mac_mc_port_modify: the 7.5.1 handlers' member offsets");
_Static_assert(sizeof(struct gpe_ipv4_mc_port) == 20,
	       "gpe_ipv4_mc_port: FIO_GPE_SHORT_FWD_IPV4_MC_PORT_ADD/DELETE size_in is 20");
_Static_assert(__builtin_offsetof(struct gpe_ipv4_mc_port, fid) == 0x04 &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port, lport) == 0x08 &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port, igmp) == 0x0c &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port, ip) == 0x10,
	       "gpe_ipv4_mc_port: the 7.5.1 handlers' member offsets");
_Static_assert(sizeof(struct gpe_ipv4_mc_port_modify) == 28,
	       "gpe_ipv4_mc_port_modify: FIO_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY size_in is 28");
_Static_assert(__builtin_offsetof(struct gpe_ipv4_mc_port_modify, bridge_index) == 0x04 &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port_modify, port_map_index) == 0x08 &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port_modify, port_add) == 0x0c &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port_modify, fid) == 0x10 &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port_modify, igmp) == 0x14 &&
	       __builtin_offsetof(struct gpe_ipv4_mc_port_modify, ip) == 0x18,
	       "gpe_ipv4_mc_port_modify: the 7.5.1 handlers' member offsets");

static bool is_mac_mc(const uint8_t mc_mac[6])
{
	if ((mc_mac[0] != 0x01 || mc_mac[1] != 0x00 ||
	     mc_mac[2] != 0x5E) ||
	    (mc_mac[0] == 0x01 && mc_mac[1] == 0x00 &&
	     mc_mac[2] == 0x5E && (mc_mac[3] & 0x80))) {
		ONU_DEBUG_ERR("%02X:%02X:%02X:%02X:%02X:%02X "
			      "is not a MC MAC address",
				  mc_mac[0], mc_mac[1], mc_mac[2],
				  mc_mac[3], mc_mac[4], mc_mac[5]);
		return false;
	} else {
		return true;
	}
}

enum onu_errorcode short_fwd_row_delete(struct onu_device *p_dev,
					const struct gpe_table_entry *row)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	memset(&entry, 0, sizeof(entry));
	entry.id = row->id;
	entry.index = 0;
	memcpy(&entry.data, &row->data, sizeof(entry.data));
	ret = cop_hash_list_find(p_dev->ctrl, MC_SHORT_FWD_HASH_ID, MC_SHORT_FWD_LIST_ID, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	if (entry.id >= COP_TABLE_CFG_SIZE)
		return (enum onu_errorcode)-3995;
	return gpe_table_entry_do(p_dev, &entry, IF_FWD_REMOVE);
}

static enum onu_errorcode short_fwd_mc_port_delete(struct onu_device *p_dev,
						   uint32_t fid, uint32_t lport,
						   bool is_mac, const uint8_t *key)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row;
	uint32_t gate[2], data0, hi16, pm;
	uint8_t key8[8];
	enum onu_errorcode ret;

	if (is_mac && !is_mac_mc(key))
		return ONU751_VALUE_RANGE_ERR;
	ret = pe_lan_bridge_lookup(p_dev, lport, gate);
	if (ret != ONU_STATUS_OK)
		return ret;
	if (is_mac) {
		data0 = ((uint32_t)key[2] << 24) | ((uint32_t)key[3] << 16) |
			((uint32_t)key[4] << 8)  |  (uint32_t)key[5];
		hi16  = ((uint32_t)key[0] << 8) | key[1];
	} else {
		data0 = mc_be32_at(key);
		hi16  = 0;
	}
	memset(key8, 0, sizeof(key8));
	key8[0] = (uint8_t)(data0 >> 24); key8[1] = (uint8_t)(data0 >> 16);
	key8[2] = (uint8_t)(data0 >> 8);  key8[3] = (uint8_t)data0;
	key8[4] = (uint8_t)(((is_mac ? 0u : 4u) << 4) | (gate[1] & 0x7u));
	key8[5] = (uint8_t)(fid & 0xffu);
	key8[6] = (uint8_t)(hi16 >> 8);   key8[7] = (uint8_t)hi16;
	ret = mc_short_fwd_find_read(p_dev, key8, &row);
	if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND)
		return GPE_STATUS_NOT_AVAILABLE;
	if (ret != ONU_STATUS_OK)
		return ret;

	pm = (row.data.message.data[3] & 0xffffu) & ~gate[0];
	row.data.message.data[3] = (row.data.message.data[3] & 0xffff0000u) | pm;
	if ((pm & 0xfu) != 0) {
		(void)gpe_table_entry_intcmd(ctrl, &row, ONU_GPE_COP_WRITE);
		return ONU_STATUS_OK;
	}
	if ((row.data.message.data[2] & MC_FWD_MSF_ENABLE) != 0u)
		(void)release_mc_filter_channel(p_dev, 4, (row.data.message.data[2] >> 12) & 0x1ffu);
	(void)short_fwd_row_delete(p_dev, &row);
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_short_fwd_mac_mc_port_add(struct onu_device *p_dev,
						 const struct gpe_mac_mc_port *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	uint32_t gate[2], cap[2];
	enum onu_errorcode ret;

	if (!is_mac_mc(in->mc_mac))
		return ONU751_VALUE_RANGE_ERR;
	ret = pe_lan_bridge_lookup(p_dev, in->lport & 0xffu, gate);
	if (ret != ONU_STATUS_OK)
		return ret;
	ret = mc_capability_bitmask(p_dev, gate[1] & 0xffu, cap);
	if (ret != ONU_STATUS_OK)
		return ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_key_commit(p_dev, 0, true, in->mc_mac, 0, gate[1], in->fid,
			    false, true, 0, cap[0] | gate[0],
			    false, 0, in->igmp);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

enum onu_errorcode gpe_short_fwd_mac_mc_port_modify(struct onu_device *p_dev,
						    const struct gpe_mac_mc_port_modify *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	enum onu_errorcode ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_key_commit(p_dev, 0, true, in->mc_mac, 0, in->bridge_index, in->fid,
			    false, in->port_add != 0, 0, 1u << (in->port_map_index & 31u),
			    false, 0, in->igmp);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

enum onu_errorcode gpe_short_fwd_ipv4_mc_port_add(struct onu_device *p_dev,
						  const struct gpe_ipv4_mc_port *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	uint32_t gate[2], cap[2];
	enum onu_errorcode ret;

	ret = pe_lan_bridge_lookup(p_dev, in->lport & 0xffu, gate);
	if (ret != ONU_STATUS_OK)
		return ret;
	ret = mc_capability_bitmask(p_dev, gate[1] & 0xffu, cap);
	if (ret != ONU_STATUS_OK)
		return ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_key_commit(p_dev, 4, false, NULL, mc_be32_at(in->ip), gate[1], in->fid,
			    false, true, 0, cap[0] | gate[0],
			    false, 0, in->igmp);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

enum onu_errorcode gpe_short_fwd_ipv4_mc_port_modify(struct onu_device *p_dev,
						     const struct gpe_ipv4_mc_port_modify *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	enum onu_errorcode ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_key_commit(p_dev, 4, false, NULL, mc_be32_at(in->ip), in->bridge_index, in->fid,
			    false, in->port_add != 0, 0, 1u << (in->port_map_index & 31u),
			    false, 0, in->igmp);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

enum onu_errorcode gpe_short_fwd_mac_mc_port_delete(struct onu_device *p_dev,
						    const struct gpe_mac_mc_port *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	enum onu_errorcode ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_mc_port_delete(p_dev, in->fid & 0xffu, in->lport & 0xffu, true, in->mc_mac);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

enum onu_errorcode gpe_short_fwd_ipv4_mc_port_delete(struct onu_device *p_dev,
						     const struct gpe_ipv4_mc_port *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	enum onu_errorcode ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = short_fwd_mc_port_delete(p_dev, in->fid & 0xffu, in->lport & 0xffu, false, in->ip);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}


static noinline enum onu_errorcode long_fwd_row_bind(struct onu_device *p_dev,
						     const uint8_t key16[16],
						     uint32_t bridge_index, uint32_t fid,
						     uint32_t include_enable_bits, uint32_t port_map_bits,
						     bool msf_enable, uint32_t source_filter_pointer,
						     uint32_t igmp ,
						     uint32_t *out_index /* NULL from gpe_long_fwd_add */)
{
	struct gpe_table_entry ipv6_row, fwd;
	enum onu_errorcode ret, rb;
	bool created = false;					/* $20 */
	uint32_t index;

	ret = ipv6_reduct_entry_find(p_dev, key16, &ipv6_row);
	if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND) {
		ret = ipv6_reduction_use_row(p_dev, key16, &ipv6_row);
		if (ret != ONU_STATUS_OK)
			return ret;
		created = true;
	}
	if (ret != ONU_STATUS_OK)
		return ret;

	index = ipv6_row.index;

	memset(&fwd, 0, sizeof(fwd));
	fwd.id = MC_SHORT_FWD_LIST_ID;
	fwd.data.message.data[0] = index;
	fwd.data.message.data[1] = (6u << 28) | ((bridge_index & 0x7u) << 24) |
				   ((fid & 0xffu) << 16);
	ret = cop_hash_list_find(p_dev->ctrl, MC_SHORT_FWD_HASH_ID, MC_SHORT_FWD_LIST_ID, &fwd);
	if (ret == ONU_STATUS_OK) {
		fwd.id = MC_SHORT_FWD_LIST_ID;
		fwd.instance = 1;
		fwd.result = 0;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &fwd, ONU_GPE_COP_READ);
	}
	if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND) {
		if (!created) {
			ret = ipv6_reduction_use_row(p_dev, key16, &ipv6_row);
			if (ret != ONU_STATUS_OK)
				return ret;
		}
	} else {
		rb = ONU_STATUS_OK;
		if (ret != ONU_STATUS_OK)
			ONU_DEBUG_ERR("IPv4 fwd entry get failed, ret=%d", ret);
		if (created) {
			rb = ipv6_reduction_unuse_row(p_dev, key16, &ipv6_row);
			if (rb != ONU_STATUS_OK)
				ONU_DEBUG_ERR("IPv6 reduction entry unuse failed, ret=%d", rb);
		}
		if (ret == ONU_STATUS_OK)
			ret = rb;
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	if (out_index != NULL)
		*out_index = index;
	return short_fwd_key_commit(p_dev, 6, false, NULL, index,
			     bridge_index, fid,
			     false, true ,
			     include_enable_bits, port_map_bits,
			     msf_enable, source_filter_pointer, igmp);
}

static enum onu_errorcode commit_long_fwd_row(struct onu_device *p_dev,
					      const uint8_t key16[16],
					      uint32_t bridge_index, uint32_t fid,
					      bool port_op,
					      uint32_t include_enable_bits, uint32_t port_map_bits,
					      bool msf_enable, uint32_t source_filter_pointer,
					      uint32_t igmp )
{
	uint32_t index = 0;
	enum onu_errorcode ret;

	ret = long_fwd_row_bind(p_dev, key16, bridge_index, fid, include_enable_bits, port_map_bits,
				msf_enable, source_filter_pointer, igmp, &index);
	if (ret != ONU_STATUS_OK)
		return ret;
	return short_fwd_key_commit(p_dev, 6, false, NULL, index,
			     bridge_index, fid,
			     !port_op /* a5 = direct overwrite (filter_add) */,
			     port_op  /* a6 = OR-merge (port_add / port_modify) */,
			     include_enable_bits, port_map_bits,
			     msf_enable, source_filter_pointer, igmp);
}


enum onu_errorcode gpe_long_fwd_add(struct onu_device *p_dev,
				    const struct gpe_table_entry *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->instance >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_add", 4923, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	(void)long_fwd_row_bind(p_dev, (const uint8_t *)&in->data.message.data[4],
				in->instance, in->nil,
				in->data.message.data[0], in->index,
				in->data.message.data[1] != 0, in->data.message.data[2],
				in->data.message.data[3] /* igmp: RAW */, NULL);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_long_fwd_delete(	struct onu_device *p_dev,
					const struct gpe_table_entry *in)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row, fwd;
	enum onu_errorcode ret;

	if (in->instance >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_delete", 4948, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&row, 0, sizeof(row));
	row.id = MC_IPV6_REDUCTION_LIST_ID;
	row.data.message.data[0] = in->data.message.data[7];
	row.data.message.data[1] = in->data.message.data[6];
	row.data.message.data[2] = in->data.message.data[5];
	row.data.message.data[3] = in->data.message.data[4];
	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = cop_hash_list_find(ctrl, MC_IPV6_REDUCTION_HASH_ID, MC_IPV6_REDUCTION_LIST_ID, &row);
	if (ret != ONU_STATUS_OK)
		goto unlock;

	memset(&fwd, 0, sizeof(fwd));
	fwd.id = MC_SHORT_FWD_LIST_ID;
	fwd.data.message.data[0] = row.index;
	fwd.data.message.data[1] = (6u << 28) | ((in->instance & 0x7u) << 24) |
				   ((in->nil & 0x3fu) << 16);
	ret = cop_hash_list_find(ctrl, MC_SHORT_FWD_HASH_ID, MC_SHORT_FWD_LIST_ID, &fwd);
	if (ret != ONU_STATUS_OK)
		goto unlock;
	ret = gpe_table_entry_intresp(ctrl, &fwd, ONU_GPE_COP_READ);
	if (ret != ONU_STATUS_OK)
		goto unlock;

	if (((fwd.data.message.data[2] >> 21) & 1u) != in->data.message.data[3]) {
		ret = GPE_STATUS_CONFIG_MISMATCH;
		goto unlock;
	}

	ret = gpe_table_entry_intresp(ctrl, &row, ONU_GPE_COP_READ);
	if (ret != ONU_STATUS_OK)
		goto unlock;
	ret = ipv6_reduction_unuse_entry(p_dev, &row);
	if (ret != ONU_STATUS_OK)
		goto unlock;
	ret = short_fwd_row_delete(p_dev, &fwd);
unlock:
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

enum onu_errorcode gpe_long_fwd_forward(struct onu_device *p_dev,
					struct gpe_table_entry *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct gpe_table_entry row;
	enum onu_errorcode ret;

	if (in->instance >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_forward", 5025, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	ret = ipv6_reduction_lookup(p_dev, (const uint8_t *)&in->data.message.data[4], &row);
	if (ret != ONU_STATUS_OK)
		return ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	(void)short_fwd_key_commit(p_dev, 6, false, NULL, row.index,
			    in->instance, in->nil,
			    false, true,		/* arg5 = 0 (no overwrite), arg6 = 1 (OR-merge) */
			    in->data.message.data[0], in->index,
			    in->data.message.data[1] != 0, in->data.message.data[2],
			    in->data.message.data[3]
);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}


static enum onu_errorcode mc_port_lookup_insert_age_commit(struct onu_device *p_dev,
							   uint32_t fid /* buf[0x4] */,
							   uint32_t lport /* buf[0x8] */,
							   uint32_t igmp_check /* buf[0xc] */,
							   const uint8_t key16[16])
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t gate[2];
	struct gpe_table_entry ipv6_row, mac_row;
	enum onu_errorcode ret;
	uint8_t key8[8];

	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("long_fwd_mc_port_delete", 4765, "lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	ret = pe_lan_bridge_lookup(p_dev, lport, gate);
	if (ret != ONU_STATUS_OK)
		return ret;

	ret = ipv6_reduct_entry_find(p_dev, key16, &ipv6_row);
	if (ret != ONU_STATUS_OK) {
		if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND)
			ONU_DEBUG_WRN("IPv6 reduced entry not found");
		else
			ONU_DEBUG_ERR("IPv6 reduced entry get failed, ret=%d", ret);
		return ret;			/* GPE_STATUS_COP_ENTRY_NOT_FOUND if absent */
	}

	memset(key8, 0, sizeof(key8));
	memcpy(key8, (const uint8_t *)&ipv6_row.index, 4);	/* data[0], MSB-first (big-endian) */
	key8[4] = (uint8_t)((6u << 4) | (gate[1] & 0x7u));	/* key_code 6 | bridge_index */
	key8[5] = (uint8_t)(fid & 0xffu);			/* an 8-bit store into a 6-bit field,
								   reproduced — see mc_fwd_row_lookup */

	ret = cop_hash_list_probe(p_dev, MC_SHORT_FWD_HASH_ID, MC_SHORT_FWD_LIST_ID, key8, 64, &mac_row);
	if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND)
		return GPE_STATUS_NOT_AVAILABLE;
	if (ret != ONU_STATUS_OK)
		return ret;

	if (mac_row.data.short_fwd_table_mac_mc.igmp != igmp_check)
		return GPE_STATUS_CONFIG_MISMATCH;

	mac_row.data.short_fwd_table_mac_mc.port_map &= ~gate[0];
	if ((mac_row.data.short_fwd_table_mac_mc.port_map & 0xf) != 0)
		return gpe_table_entry_intcmd(ctrl, &mac_row, ONU_GPE_COP_WRITE);

	if (mac_row.data.short_fwd_table_mac_mc.msf_enable) {
		ret = release_mc_filter_channel(p_dev, 6,
			mac_row.data.short_fwd_table_mac_mc.source_filter_pointer);
		if (ret != ONU_STATUS_OK)
			return ret;
	}

	ret = ipv6_reduction_unuse_entry(p_dev, &ipv6_row);
	if (ret != ONU_STATUS_OK)
		return ret;
	return short_fwd_row_delete(p_dev, &mac_row);
}


extern enum onu_errorcode gpe_ipv6_reduction_use(struct onu_device *p_dev, const void *in, void *out);

enum onu_errorcode gpe_ipv6_reduction_use(struct onu_device *p_dev, const void *in, void *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row;
	enum onu_errorcode ret;
	uint32_t *o = (uint32_t *)out;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = ipv6_reduction_use_row(p_dev, (const uint8_t *)in, &row);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	if (ret != ONU_STATUS_OK)
		return ret;
	o[0] = row.index;
	o[1] = (row.data.message.data[4] & 0xffffu) + 1;
	return ONU_STATUS_OK;
}

extern enum onu_errorcode gpe_ipv6_reduction_unuse(struct onu_device *p_dev, const void *in, void *out);

enum onu_errorcode gpe_ipv6_reduction_unuse(struct onu_device *p_dev, const void *in, void *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry row;
	enum onu_errorcode ret;
	uint32_t *o = (uint32_t *)out;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = ipv6_reduction_unuse_row(p_dev, (const uint8_t *)in, &row);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	if (ret != ONU_STATUS_OK)
		return ret;
	o[0] = row.index;
	o[1] = row.data.message.data[4] & 0xffffu;
	return ONU_STATUS_OK;
}

extern enum onu_errorcode gpe_short_fwd_ipv4_mc_port_activity_get(struct onu_device *p_dev, const void *in, void *out);

enum onu_errorcode gpe_short_fwd_ipv4_mc_port_activity_get(struct onu_device *p_dev,
							    const void *in, void *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	const uint8_t *i = (const uint8_t *)in;
	uint8_t port = (uint8_t)(mc_be32_at(&i[0x8]) & 0xffu);	/* RESOLVED: word+mask, not i[0x8] */
	uint32_t gate[2];
	uint32_t activity = 0;
	enum onu_errorcode ret;

	ret = pe_lan_bridge_lookup(p_dev, port, gate);
	if (ret != ONU_STATUS_OK)
		return ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = mc_activity_probe(p_dev, 4, gate[1], mc_be32_at(&i[0x4]),
				&i[0x10], &activity);
	onu_lock_release(&ctrl->gpe_fwd_lock);

	memmove(out, in, 0x14);
	*(uint32_t *)((uint8_t *)out + 0x10) = activity;
	return ret;
}

extern enum onu_errorcode gpe_long_fwd_ipv6_mc_port_activity_get(struct onu_device *p_dev, const void *in, void *out);

enum onu_errorcode gpe_long_fwd_ipv6_mc_port_activity_get(struct onu_device *p_dev,
							  const void *in, void *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	const uint8_t *i = (const uint8_t *)in;
	uint32_t port;
	const uint8_t *key16;
	uint32_t gate[2];
	struct gpe_table_entry ipv6_row;
	uint32_t activity = 0;
	enum onu_errorcode ret;

	port = mc_be32_at(&i[0x8]);			/* RESOLVED: full word, not memcpy 1 byte */
	if (port >= 4) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_ipv6_mc_port_activity_get", 5156, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	key16 = &i[0x10];

	ret = pe_lan_bridge_lookup(p_dev, port, gate);
	if (ret != ONU_STATUS_OK)
		return ret;

	ret = ipv6_reduction_lookup(p_dev, key16, &ipv6_row);
	if (ret != ONU_STATUS_OK)
		return ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = mc_activity_probe(p_dev, 6, gate[1], mc_be32_at(&i[0x4]),
				(const uint8_t *)&ipv6_row.index, &activity);
	onu_lock_release(&ctrl->gpe_fwd_lock);

	memmove(out, in, 0x20);
	*(uint32_t *)((uint8_t *)out + 0x1c) = activity;
	return ret;
}

extern enum onu_errorcode gpe_long_fwd_ipv6_mc_port_delete(struct onu_device *p_dev, void *buf);

enum onu_errorcode gpe_long_fwd_ipv6_mc_port_delete(struct onu_device *p_dev, void *buf)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	const uint32_t *b = (const uint32_t *)buf;
	enum onu_errorcode ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = mc_port_lookup_insert_age_commit(p_dev, b[0x4 / 4], b[0x8 / 4], b[0xc / 4],
					       (const uint8_t *)buf + 0x10);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

extern enum onu_errorcode gpe_long_fwd_ipv6_mc_port_modify(struct onu_device *p_dev, void *buf);

enum onu_errorcode gpe_long_fwd_ipv6_mc_port_modify(struct onu_device *p_dev, void *buf)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	const uint32_t *b = (const uint32_t *)buf;
	uint8_t key16[16];
	uint32_t bridge_index, port_map_bits, fid;
	uint32_t igmp;
	enum onu_errorcode ret;

	if (b[0x4 / 4] >= 8) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_ipv6_mc_port_modify", 5123, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	bridge_index = b[0x4 / 4];		/* row_buf[+4]: the bridge index */
	port_map_bits = 1u << b[0x8 / 4];	/* row_buf[+8]: the port bit */
	fid = b[0xc / 4];			/* RESOLVED (item 1): row_buf[+0xc] -> arg10 */
	igmp = b[0x10 / 4];
	memcpy(key16, (const uint8_t *)buf + 0x14, 16);

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = commit_long_fwd_row(p_dev, key16, bridge_index, fid,
				  true /* port_op: OR-merge, RESOLVED item 1 */,
				  0 /* include_enable_bits: hard-zeroed by this caller */,
				  port_map_bits,
				  false /* msf_enable: hard-zeroed by this caller */,
				  0 /* source_filter_pointer: hard-zeroed by this caller */,
				  igmp);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

extern enum onu_errorcode gpe_long_fwd_ipv6_mc_port_add(struct onu_device *p_dev, void *buf);

enum onu_errorcode gpe_long_fwd_ipv6_mc_port_add(struct onu_device *p_dev, void *buf)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	const uint8_t *b = (const uint8_t *)buf;
	uint8_t port;
	uint32_t gate[2], cap[2];
	uint32_t fid;
	uint32_t igmp;
	uint8_t key16[16];
	enum onu_errorcode ret;

	port = (uint8_t)(mc_be32_at(&b[0x8]) & 0xffu);
	ret = pe_lan_bridge_lookup(p_dev, port, gate);
	if (ret != ONU_STATUS_OK)
		return ret;

	ret = mc_capability_bitmask(p_dev, gate[1] & 0xffu, cap);
	if (ret != ONU_STATUS_OK)
		return ret;

	fid = mc_be32_at(&b[0x4]);		/* RESOLVED (item 1): row_buf[+0xc] -> arg10 */
	igmp = mc_be32_at(&b[0xc]);
	memcpy(key16, &b[0x10], 16);		/* the key is at +0x10 */

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = commit_long_fwd_row(p_dev, key16, gate[1] /* bridge_index */, fid,
				  true /* port_op: OR-merge, RESOLVED item 1 */,
				  0 /* include_enable_bits: hard-zeroed by this caller */,
				  cap[0] | gate[0] /* port_map_bits, CORRECTED */,
				  false /* msf_enable: hard-zeroed by this caller */,
				  0 /* source_filter_pointer: hard-zeroed by this caller */,
				  igmp);
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

extern enum onu_errorcode gpe_short_fwd_ipv4_mc_filter_add(struct onu_device *p_dev, void *buf);

enum onu_errorcode gpe_short_fwd_ipv4_mc_filter_add(struct onu_device *p_dev, void *buf)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	const uint8_t *b = (const uint8_t *)buf;
	uint8_t key4[4];
	struct gpe_table_entry mc_row;
	uint32_t base_idx, count, port_word, fid, wire_port_map;
	uint32_t cap[2];
	enum onu_errorcode ret;
	port_word = mc_be32_at(&b[0x8]);
	count = mc_be32_at(&b[0x1c]);
	if (port_word >= 8) {
		ONU_DEBUG_ASSERT751("gpe_short_fwd_ipv4_mc_filter_add", 4131, "in->bridge_index >= ONU_GPE_BRIDGE_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (count > 8) {
		ONU_DEBUG_ASSERT751("gpe_short_fwd_ipv4_mc_filter_add", 4132, "in->sa_list_count > ONU_GPE_SRC_FLT_LIST_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (mc_be32_at(&b[0xc]) & ~0xFu) {
		ONU_DEBUG_ASSERT751("gpe_short_fwd_ipv4_mc_filter_add", 4134, "in->port_map & ~PORT_MAP_MASK");
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(key4, &b[0x14], 4);
	fid = mc_be32_at(&b[0x4]);
	wire_port_map = mc_be32_at(&b[0xc]);

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = mc_fwd_row_lookup(p_dev, 4, port_word, fid, key4, &mc_row);
	if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND) {
		ret = find_free_mc_filter_channel(p_dev, &base_idx);
		if (ret != ONU_STATUS_OK)
			goto unlock;
	} else if (ret < 0) {
		goto unlock;
	} else if ((mc_row.data.message.data[2] & MC_FWD_MSF_ENABLE) == 0u) {
		ret = find_free_mc_filter_channel(p_dev, &base_idx);
		if (ret != ONU_STATUS_OK)
			goto unlock;
	} else {
		base_idx = (mc_row.data.message.data[2] >> 12) & 0x1ffu;
	}

	ret = write_mc_filter_channel(p_dev, 4, base_idx,
				      &b[0x20], count);
	if (ret != ONU_STATUS_OK)
		goto unlock;

	ret = mc_capability_bitmask(p_dev, port_word, cap);
	if (ret != ONU_STATUS_OK)
		goto unlock;

	ret = short_fwd_key_commit(p_dev, 4, false , NULL,
			    mc_be32_at(&b[0x14]) /* key0 = the 4-byte group address */,
			    port_word ,
			    fid,
			    true ,
			    true ,
			    mc_be32_at(&b[0x18]) != 0 ? wire_port_map : 0,
			    cap[0] | wire_port_map,
			    count != 0 /* msf_enable */,
			    base_idx /* source_filter_pointer — REAL now */,
			    mc_be32_at(&b[0x10])
);

	if (ret != ONU_STATUS_OK)
		release_mc_filter_channel(p_dev, 4, base_idx);
unlock:
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

extern enum onu_errorcode gpe_long_fwd_ipv6_mc_filter_add(struct onu_device *p_dev, void *buf);

enum onu_errorcode gpe_long_fwd_ipv6_mc_filter_add(struct onu_device *p_dev, void *buf)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	const uint8_t *b = (const uint8_t *)buf;
	uint8_t key16[16];
	uint32_t cap[2], base_idx, count, port_word;
	struct gpe_table_entry found_row;
	enum onu_errorcode ret;

	/* CORRECTED this revision: same big-endian-word-not-byte class of fix
	 * as 2.7/2.8 above (buf[8]/buf[0x28]/buf[0xc] are all WORDS). */
	port_word = mc_be32_at(&b[0x8]);
	count = mc_be32_at(&b[0x28]);
	if (port_word >= 8) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_ipv6_mc_filter_add", 5213, "in->bridge_index >= ONU_GPE_BRIDGE_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (count > 8) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_ipv6_mc_filter_add", 5214, "in->sa_list_count > ONU_GPE_SRC_FLT_LIST_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (mc_be32_at(&b[0xc]) & ~0xFu) {
		ONU_DEBUG_ASSERT751("gpe_long_fwd_ipv6_mc_filter_add", 5216, "in->port_map & ~PORT_MAP_MASK");
		return ONU751_VALUE_RANGE_ERR;
	}
	memcpy(key16, &b[0x14], 16);

	ret = mc_capability_bitmask(p_dev, port_word, cap);
	if (ret != ONU_STATUS_OK)
		return ret;

	_onu_lock_get(&ctrl->gpe_fwd_lock, "&ctrl->gpe_fwd_lock");
	ret = ipv6_reduct_entry_find(p_dev, key16, &found_row);
	if (ret == GPE_STATUS_COP_ENTRY_NOT_FOUND) {
		ret = find_free_mc_filter_channel(p_dev, &base_idx);
		if (ret != ONU_STATUS_OK)
			goto unlock;
	} else if (ret < 0) {
		goto unlock;
	} else {
		uint32_t old_key = found_row.index;
		struct gpe_table_entry mc_row;

		ret = mc_fwd_row_lookup(p_dev, 6, port_word, mc_be32_at(&b[0x4]),
					(const uint8_t *)&old_key, &mc_row);
		if (ret != ONU_STATUS_OK)
			goto unlock;
		if ((mc_row.data.message.data[2] & MC_FWD_MSF_ENABLE) == 0u) {
			ret = find_free_mc_filter_channel(p_dev, &base_idx);
			if (ret != ONU_STATUS_OK)
				goto unlock;
		} else {
			base_idx = (mc_row.data.message.data[2] >> 12) & 0x1ffu;
			ret = release_mc_filter_channel(p_dev, 6, base_idx);
			if (ret != ONU_STATUS_OK)
				goto unlock;
		}
	}

	ret = write_mc_filter_channel(p_dev, 6, base_idx, &b[0x2c], count);
	if (ret != ONU_STATUS_OK)
		goto unlock;

	{
		uint32_t bridge_index = port_word;
		uint32_t fid = mc_be32_at(&b[0x4]);
		uint32_t include_enable_bits = mc_be32_at(&b[0x24]);
		uint32_t port_map_bits = cap[0] | mc_be32_at(&b[0xc]);
		bool msf_enable = (count != 0);
		uint32_t igmp = mc_be32_at(&b[0x10]);

		ret = commit_long_fwd_row(p_dev, key16, bridge_index, fid,
					  false /* port_op: DIRECT overwrite, RESOLVED item 2 */,
					  include_enable_bits, port_map_bits,
					  msf_enable, base_idx /* source_filter_pointer */, igmp);
		if (ret != ONU_STATUS_OK)
			release_mc_filter_channel(p_dev, 6, base_idx);
	}
unlock:
	onu_lock_release(&ctrl->gpe_fwd_lock);
	return ret;
}

static uint8_t vlan_seg_array[256];

static enum onu_errorcode vlan_lookup(struct onu_device *p_dev, uint32_t vlan_id, uint32_t key2,
				      struct gpe_table_entry *out)
{
	uint32_t count = vlan_seg_array[vlan_id >> 2];
	uint32_t index;
	enum onu_errorcode ret;

	if (count == 0)
		return GPE_STATUS_NOT_AVAILABLE;			/* -0xbc3 */
	for (index = vlan_id; index < vlan_id + count; index++) {
		memset(out, 0, sizeof(*out));
		out->id = 0x12;
		out->index = index;
		ret = gpe_table_entry_intresp(p_dev->ctrl, out, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if ((out->data.message.data[0] & 0x80000000u) &&	/* valid */
		    (out->data.message.data[0] & 0xffff) == key2)
			return ONU_STATUS_OK;				/* match */
	}
	return GPE_STATUS_COP_ENTRY_NOT_FOUND;				/* -0x1020 */
}

static enum onu_errorcode vlan_entry_write(struct onu_device *p_dev, uint32_t vlan_id, uint32_t key2,
					   uint32_t *out_index)
{
	uint32_t count = vlan_seg_array[vlan_id >> 2];
	uint32_t index;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (count == 0)
		return GPE_STATUS_NOT_AVAILABLE;			/* -0xbc3 */
	for (index = vlan_id; index < vlan_id + count; index++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = 0x12;
		entry.index = index;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if ((entry.data.message.data[0] & 0x80000000u) == 0) {	/* free slot */
			entry.data.message.data[0] = 0x80000000u |
					(entry.data.message.data[0] & 0x7fff0000u) |
					(key2 & 0xffff);
			ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
			if (ret != ONU_STATUS_OK)
				return ret;
			if (entry.result != COP_STATUS_SUCCESS)
				return ONU_STATUS_OK;
			if (out_index)
				*out_index = index;
			return ONU_STATUS_OK;
		}
	}
	return GPE_STATUS_COP_OUT_OF_MEMORY;				/* -0xfa3 */
}

static enum onu_errorcode vlan_recompute_last(struct onu_device *p_dev, uint32_t vlan_id)
{
	uint32_t count = vlan_seg_array[vlan_id >> 2];
	uint32_t index, last = 0xffffffff;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	for (index = vlan_id; index < vlan_id + count; index++) {	/* pass 1: find last valid */
		memset(&entry, 0, sizeof(entry));
		entry.id = 0x12;
		entry.index = index;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if (entry.data.message.data[0] & 0x80000000u)
			last = index;
	}
	for (index = vlan_id; index < vlan_id + count; index++) {	/* pass 2: set/clear b30 */
		memset(&entry, 0, sizeof(entry));
		entry.id = 0x12;
		entry.index = index;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if (index == last)
			entry.data.message.data[0] |= 0x40000000u;
		else
			entry.data.message.data[0] &= ~0x40000000u;
		ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
		if (ret != ONU_STATUS_OK)
			return ret;
		if (entry.result != COP_STATUS_SUCCESS)
			return ONU_STATUS_OK;
	}
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vlan_meter_enable(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (in[0] >= 0x400) {			/* segment_index < ONU_GPE_VLAN_TABLE_SIZE */
		ONU_DEBUG_ASSERT751("gpe_vlan_meter_enable", 6044, "in->segment_index >= ONU_GPE_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;	/* -5 */
	}
	if (in[1] & 0xffff0000u) {		/* tci: only the low 16 bits are valid */
		ONU_DEBUG_ASSERT751("gpe_vlan_meter_enable", 6045, "in->tci & 0xFFFF0000");
		return ONU751_VALUE_RANGE_ERR;
	}
	ret = vlan_lookup(p_dev, in[0], in[1], &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	/* set enable (bit29) + meter-block index (bits[28:22] = in[2] & 0x7f) */
	entry.data.message.data[0] = (entry.data.message.data[0] & ~0x3fc00000u) |
				     0x20000000u | ((in[2] & 0x7fu) << 22);
	return gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
}

enum onu_errorcode gpe_vlan_meter_disable(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (in[0] >= 0x400) {
		ONU_DEBUG_ASSERT751("gpe_vlan_meter_disable", 6075, "in->segment_index >= ONU_GPE_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[1] & 0xffff0000u) {
		ONU_DEBUG_ASSERT751("gpe_vlan_meter_disable", 6076, "in->tci & 0xFFFF0000");
		return ONU751_VALUE_RANGE_ERR;
	}
	ret = vlan_lookup(p_dev, in[0], in[1], &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	/* clear enable (bit29) + meter-block index (bits[28:22]) */
	entry.data.message.data[0] &= ~0x3fc00000u;
	return gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
}

static INLINE int gpe_vlan_index_aligned(uint32_t index)
{
	uint32_t ew = cop_tbl_cfg[ONU_GPE_VLAN_TABLE_ID].entry_width / 32;

	if (ew == 0 || ew >= 4)
		return 1;

	return (index % (4 / ew)) == 0;
}

enum onu_errorcode gpe_vlan_segment_create(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t size = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	uint32_t pos, k, ok;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (size - 1 >= 64) {
		ONU_DEBUG_ASSERT751("gpe_vlan_segment_create", 8059, "in->val > ONU_GPE_MAX_VLANS || !in->val");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (cop_tbl_cfg[ONU_GPE_VLAN_TABLE_ID].entry_width < 128 && (size & 3u))
		size = (size & ~3u) + 4;
	for (pos = 0; pos < 0x400; ) {			/* free-run search over the 1024 VLAN rows */
		if (vlan_seg_array[pos >> 2] != 0) {	/* occupied: hop past by its recorded size */
			pos += vlan_seg_array[pos >> 2];
			continue;
		}
		ok = 1;					/* verify `size` consecutive free rows */
		for (k = 0; k < size; k++) {
			if (pos + k >= 0x400) {
				ONU_DEBUG_ERR("VLAN table is full");
				return GPE_STATUS_COP_OUT_OF_MEMORY;
			}
			memset(&entry, 0, sizeof(entry));
			entry.id = 0x12;
			entry.index = pos + k;
			ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
			if (ret != ONU_STATUS_OK)
				return ret;
			if (entry.data.message.data[0] & 0x80000000u) {
				ok = 0;
				break;
			}
		}
		if (!ok) {
			pos += 4;
			continue;
		}
		vlan_seg_array[pos >> 2] = (uint8_t)size;		/* allocate */
		for (k = 0; k < size; k++) {				/* init each row data[0]=0 */
			memset(&entry, 0, sizeof(entry));
			entry.id = 0x12;
			entry.index = pos + k;
			ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
			if (ret != ONU_STATUS_OK)
				return ret;
			if (entry.result != COP_STATUS_SUCCESS)
				return ONU_STATUS_OK;
		}
		o[0] = pos;
		return ONU_STATUS_OK;
	}
	ONU_DEBUG_ERR("VLAN table is full");
	return GPE_STATUS_COP_OUT_OF_MEMORY;		/* -0xfa3: table exhausted */
}

enum onu_errorcode gpe_vlan_segment_delete(struct onu_device *p_dev, void *buf)
{
	uint32_t seg = *(const uint32_t *)buf;
	uint32_t count, k;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (seg >= 0x400) {
		ONU_DEBUG_ASSERT751("gpe_vlan_segment_delete", 8132, "in->val >= ONU_GPE_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (!gpe_vlan_index_aligned(seg))
		return GPE_STATUS_COP_INDEX_ALIGNMENT;
	count = vlan_seg_array[seg >> 2];
	if (count == 0)
		return GPE_STATUS_NOT_AVAILABLE;	/* -0xbc3 */
	for (k = 0; k < count; k++) {			/* clear each row data[0]=0 */
		memset(&entry, 0, sizeof(entry));
		entry.id = 0x12;
		entry.index = seg + k;
		ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
		if (ret != ONU_STATUS_OK)
			return ret;
		if (entry.result != COP_STATUS_SUCCESS)
			return ONU_STATUS_OK;
	}
	vlan_seg_array[seg >> 2] = 0;
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vlan_entry_add(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (i[0] >= 0x400) {
		ONU_DEBUG_ASSERT751("gpe_vlan_entry_add", 8243, "in->segment_index >= ONU_GPE_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (!gpe_vlan_index_aligned(i[0]))
		return GPE_STATUS_COP_INDEX_ALIGNMENT;
	ret = vlan_lookup(p_dev, i[0], i[1], &entry);
	if (ret == ONU_STATUS_OK) {			/* already exists */
		o[0] = entry.index;
		return GPE_STATUS_COP_ENTRY_EXISTS;	/* -0xfa4 */
	}
	if (ret != GPE_STATUS_COP_ENTRY_NOT_FOUND)	/* propagate real errors */
		return ret;
	ret = vlan_entry_write(p_dev, i[0], i[1], o);
	if (ret == ONU_STATUS_OK)
		ret = vlan_recompute_last(p_dev, i[0]);
	return ret;
}

enum onu_errorcode gpe_vlan_entry_remove(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t found;

	if (i[0] >= 0x400) {
		ONU_DEBUG_ASSERT751("gpe_vlan_entry_remove", 8280, "in->segment_index >= ONU_GPE_VLAN_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (!gpe_vlan_index_aligned(i[0]))
		return GPE_STATUS_COP_INDEX_ALIGNMENT;
	ret = vlan_lookup(p_dev, i[0], i[1], &entry);
	if (ret != ONU_STATUS_OK)			/* not found (or error) propagates */
		return ret;
	found = entry.index;
	entry.data.message.data[0] = 0;			/* clear the row */
	ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
	if (ret != ONU_STATUS_OK)
		return ret;
	if (entry.result != COP_STATUS_SUCCESS)
		return ONU_STATUS_OK;
	o[0] = found;
	return vlan_recompute_last(p_dev, i[0]);
}

enum onu_errorcode gpe_vlan_tagging_filter_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t vlan_id = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t seg, index, k, d0;

	if (vlan_id >= 0x80) {
		ONU_DEBUG_ASSERT751("gpe_vlan_tagging_filter_get", 8424, "in->val >= ONU_GPE_TAGGING_FILTER_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&entry, 0, sizeof(entry));
	entry.id = 0x11;
	entry.index = vlan_id;
	ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
	if (ret != ONU_STATUS_OK)
		return ret;
	if ((entry.data.message.data[1] & 0x80000000u) == 0)	/* not populated */
		return GPE_STATUS_NOT_AVAILABLE;		/* -0xbc3 */
	d0 = entry.data.message.data[0];
	o[0] = vlan_id;
	o[1] = 0;						/* count */
	o[66] = d0 & 0xffff;					/* +0x108 tci */
	o[67] = (d0 >> 19) & 1;					/* +0x10c */
	o[68] = (d0 >> 18) & 1;					/* +0x110 */
	o[69] = (d0 >> 17) & 1;					/* +0x114 */
	seg = (entry.data.message.data[1] >> 16) & 0x3fff;	/* segment_id */
	k = 0;
	for (index = seg; index < seg + 64 && index < 0x400; index++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = 0x12;
		entry.index = index;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if ((entry.data.message.data[0] & 0x80000000u) == 0)	/* invalid -> truncate */
			return ONU_STATUS_OK;
		if (k < 64)
			o[2 + k] = entry.data.message.data[0] & 0xffff;	/* key (zero-init idx: no $22 bug) */
		o[1] = ++k;
		if (entry.data.message.data[0] & 0x40000000u)		/* last-marker -> done */
			return ONU_STATUS_OK;
	}
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_vlan_tagging_filter_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *i = (const uint32_t *)buf;
	uint32_t vlan_id = i[0];
	struct gpe_table_entry entry, e;
	enum onu_errorcode ret;
	uint32_t seg, index, n, count, d0;

	if (vlan_id >= 0x80) {
		ONU_DEBUG_ASSERT751("gpe_vlan_tagging_filter_set", 8483, "in->index >= ONU_GPE_TAGGING_FILTER_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&entry, 0, sizeof(entry));
	entry.id = 0x11;
	entry.index = vlan_id;
	ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
	if (ret != ONU_STATUS_OK)
		return ret;
	if ((entry.data.message.data[1] & 0x80000000u) == 0)
		return GPE_STATUS_NOT_AVAILABLE;		/* -0xbc3 */
	seg = (entry.data.message.data[1] >> 16) & 0x3fff;
	count = 0;						/* pass 1: count current valid rows */
	for (index = seg; index < seg + 64 && index < 0x400; index++) {
		memset(&e, 0, sizeof(e));
		e.id = 0x12;
		e.index = index;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &e, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if ((e.data.message.data[0] & 0x80000000u) == 0)
			break;
		count++;
		if (e.data.message.data[0] & 0x40000000u)
			break;
	}
	if (count != i[1])					/* optimistic-concurrency count check */
		return GPE_STATUS_CONFIG_MISMATCH;		/* -0xbc4 */
	for (index = seg, n = 0; n < i[1] && index < 0x400; index++, n++) {
		memset(&e, 0, sizeof(e));
		e.id = 0x12;
		e.index = index;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &e, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		e.data.message.data[0] = (e.data.message.data[0] & ~0xffffu) | (i[2 + n] & 0xffff);
		ret = gpe_table_entry_intcmd(p_dev->ctrl, &e, ONU_GPE_COP_WRITE);
		if (ret != ONU_STATUS_OK)
			return ret;
	}
	d0 = (entry.data.message.data[0] & ~((1u << 19) | (1u << 18) | (1u << 17) | 0xffffu));
	d0 |= (i[66] & 0xffff) | ((i[67] & 1) << 19) | ((i[68] & 1) << 18) | ((i[69] & 1) << 17);
	entry.data.message.data[0] = d0;
	return gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
}

enum onu_errorcode gpe_vlan_tagging_filter_create(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	uint32_t count = i[1], free_idx, seg = 0, k;
	uint32_t addbuf[2], addout[2];
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (count >= 0x40) {
		ONU_DEBUG_ASSERT751("gpe_vlan_tagging_filter_create", 8321, "in->vlan_count >= ONU_GPE_MAX_VLANS");
		return ONU751_VALUE_RANGE_ERR;
	}
	for (free_idx = 0; free_idx < 0x80; free_idx++) {	/* find a free header row */
		memset(&entry, 0, sizeof(entry));
		entry.id = 0x11;
		entry.index = free_idx;
		ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
		if (ret != ONU_STATUS_OK)
			return ret;
		if ((entry.data.message.data[1] & 0x80000000u) == 0)
			break;
	}
	if (free_idx >= 0x80)
		return GPE_STATUS_NOT_AVAILABLE;		/* -0xbc3 */
	ret = gpe_vlan_segment_create(p_dev, &count, &seg);
	if (ret != ONU_STATUS_OK)
		return ret;
	for (k = 0; k < count; k++) {
		addbuf[0] = seg;
		addbuf[1] = i[2 + k];			/* list at in+8 */
		ret = gpe_vlan_entry_add(p_dev, addbuf, addout);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("VLAN %u segment %u entry %u add failed, ret=%d",
				      i[2 + k], seg, k, ret);
			return ret;
		}
	}
	entry.data.message.data[0] = (entry.data.message.data[0] &
				      ~((1u << 19) | (1u << 18) | (1u << 17) | 0xffffu)) |
				     (i[66] & 0xffff) | ((i[67] & 1) << 19) |
				     ((i[68] & 1) << 18) | ((i[69] & 1) << 17);
	entry.data.message.data[1] = (entry.data.message.data[1] & ~(0x80000000u | (0x3fffu << 16))) |
				     0x80000000u | ((seg & 0x3fff) << 16);
	ret = gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_SET);
	if (ret == ONU_STATUS_OK)
		o[0] = free_idx;
	return ret;
}

enum onu_errorcode gpe_vlan_tagging_filter_delete(struct onu_device *p_dev, void *buf)
{
	uint32_t vlan_id = *(const uint32_t *)buf;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint32_t seg;

	if (vlan_id >= 0x80) {
		ONU_DEBUG_ASSERT751("gpe_vlan_tagging_filter_delete", 8386, "in->val >= ONU_GPE_TAGGING_FILTER_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&entry, 0, sizeof(entry));
	entry.id = 0x11;
	entry.index = vlan_id;
	ret = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_READ);
	if (ret != ONU_STATUS_OK)
		return ret;
	if ((entry.data.message.data[1] & 0x80000000u) == 0)
		return GPE_STATUS_NOT_AVAILABLE;	/* -0xbc3 */
	seg = (entry.data.message.data[1] >> 16) & 0x3fff;
	ret = gpe_vlan_segment_delete(p_dev, &seg);
	if (ret != ONU_STATUS_OK)
		return ret;
	entry.data.message.data[0] = 0;
	entry.data.message.data[1] = 0;
	return gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_WRITE);
}



static void *asc_base[2];
static void *asc_cur_base;

static const uint32_t asc_baud_tab[5] = { 14400, 19200, 38400, 57600, 115200 };
static const struct { unsigned long phys; unsigned long len; const char *name; }
asc_probe_tab[2] = {
	{ 0x1E100C00UL, 0x100UL, "onu|asc0" },
	{ 0x1E100B00UL, 0x100UL, "onu|asc1" },
};
static const unsigned int asc_reset_mask[2] = { 0x1000, 0x800 };

static void asc_rmw(void *reg, uint32_t clr, uint32_t set)
{
	onu_register_write(reg, (onu_register_read(reg) & ~clr) | set);
}

STATIC int onu_asc_init(const uint32_t idx_a0, const uint32_t baud_sel,
			const uint32_t parity, const uint32_t bits)
{
	unsigned int idx = idx_a0 & 0xff;
	unsigned char *b;
	uint32_t mode, target, n, best_err, best_fdv, best_brd, fdv;

	if (idx >= 2)
		return -2;

	/* TRAP 1: unconditional, every call, BEFORE the lazy probe. */
	ltq_sysctl_reboot(0, asc_reset_mask[idx]);

	if (asc_base[idx] == NULL) {
		void *p = onu_probe(asc_probe_tab[idx].phys, asc_probe_tab[idx].len,
				    asc_probe_tab[idx].name);
		asc_base[idx] = p;
		if (p == NULL)
			return -1;
	}
	asc_cur_base = asc_base[idx];
	b = (unsigned char *)asc_base[idx];

	mode = (bits == 1) ? 0x02u : 0x00u;
	if (parity == 1)
		mode |= 0x60u;
	else if (parity == 2)
		mode |= 0x40u;

	asc_rmw(b + 0x00, 0x00000002u, 0);			/* #1,#2   &= ~0x2 */
	asc_rmw(b + 0x00, 0x0000FF00u, 0x00000100u);		/* #3,#4   = (v & ~0xFF00) | 0x100 */
	onu_register_write(b + 0x10, mode);			/* #5      PLAIN — wipes everything */
	onu_register_write(b + 0x04, 0x00000000u);		/* #6      PLAIN */
	asc_rmw(b + 0x44, 0x00003F00u, 0x00000100u);		/* #7,#8   = (v & 0xFFFFC0FF) | 0x100 */
	asc_rmw(b + 0x44, 0, 0x00000001u);			/* #9,#10  |= 0x1 */
	asc_rmw(b + 0x44, 0x00003F00u, 0x00000100u);
	asc_rmw(b + 0x40, 0, 0x00000001u);			/* #13,#14 |= 0x1 */
	asc_rmw(b + 0x10, 0x00008000u, 0);			/* #15,#16 &= ~0x8000 (run bit off) */
	asc_rmw(b + 0x10, 0, 0x00000200u);			/* #17,#18 |= 0x200 */

	target = ((baud_sel - 1u) < 5u) ? (asc_baud_tab[baud_sel - 1u] << 9) : 0x004B0000u;

	n	 = 3200000000u;		/* = 6250000 * 512 */
	best_err = target;		/* "no candidate yet" */
	best_brd = 0;
	best_fdv = 512;
	fdv	 = 512;
	for (;;) {
		uint32_t brd = n / target;
		uint32_t achieved, err;

		if (brd == 0)
			break;
		achieved = n / brd;		/* uses the OLD n */
		n -= 6250000u;
		err = (achieved > target) ? (achieved - target) : (target - achieved);
		if (err < best_err)		/* STRICT — first best wins ties */
			best_fdv = fdv;
		if (err == 0)
			break;			/* EXACT. ⚠ best_brd is NOT updated on this path,
						   as in the vendor's driver — and unreachable: this
						   algorithm over all six legal bauds gives best
						   errors 1/81/2/658/987/1975, never 0. */
		if (err < best_err) {
			best_err = err;
			best_brd = brd;
		}
		if (--fdv == 0)
			break;
	}
	if (best_fdv == 512)
		best_fdv = 0;

	onu_register_write(b + 0x58, best_fdv);		/* #19 PLAIN = FDV */
	onu_register_write(b + 0x50, best_brd - 1u);	/* #20 PLAIN = BG = BRD-1 */
	asc_rmw(b + 0x10, 0, 0x00008000u);		/* #21,#22 |= 0x8000 (run bit on) */
	onu_register_write(b + 0x80, 0x00010300u);	/* #23 PLAIN */
	asc_rmw(b + 0x18, 0, 0x001A0002u);		/* #24,#25 |= 0x001A0002 */

	return 0;
}


static void asc_putc(const int c)
{
	unsigned char *b = (unsigned char *)asc_cur_base;

	if (c == '\n')
		asc_putc('\r');

	while ((onu_register_read((unsigned char *)asc_cur_base + 0x48) & 0x3F000000u) == 0)
		;

	*(volatile unsigned char *)(b + 0x23) = (unsigned char)c;

	if (onu_register_read((unsigned char *)asc_cur_base + 0x14) & (1u << 20)) {
		void *p = (unsigned char *)asc_cur_base + 0x18;
		onu_register_write(p, onu_register_read(p) | 0x40u);
	}
}

static void onu_asc1_puts(const char *s)
{
	signed char c;

	while ((c = *(const signed char *)s) != 0) {
		s++;
		asc_putc(c);
	}
}

static uint8_t  ntr_pin_store[8];
static uint32_t synce_status_word;
uint8_t  synce_cfg_store[8];
static uint8_t  synce_pin_store[8];
static uint8_t  synce_isr_seen;
static uint32_t synce_quiet_ticks;
static uint8_t  synce_locked;
uint8_t  synce_holdoff;
static uint8_t  synce_lol_irq_shadow;

static uint8_t synce_capability;
static uint32_t synce_gpio_irq = 0xFFFFFFFFu;

static inline uint32_t synce_u32(const uint8_t *p)
{
	uint32_t v;

	memcpy(&v, p, sizeof(v));
	return v;
}

static int onu_gpio_dir_input_set(const uint32_t gpio)
{
	return gpio_direction_input(gpio & 0xff);
}

static int onu_gpio_val_set(const uint32_t pin, const uint8_t val, const uint8_t dir)
{
	if ((dir & 0xff) && (val & 0xff))
		return gpio_direction_input(pin);

	return gpio_direction_output(pin, val & 0xff);
}

void onu_los_pin_update(const uint32_t val)
{
	if (onu_los_pin_value == -1)
		return;

	(void)onu_gpio_val_set((uint32_t)onu_los_pin_value,
			       (uint8_t)(val != 0), 1);
}

static void onu_irq_fx700_lol_set(const uint8_t enable)
{
	uint8_t en = enable & 0xff;
	int irq;

	if ((synce_lol_irq_shadow & 0x01) == en)
		return;

	synce_lol_irq_shadow = (uint8_t)((synce_lol_irq_shadow & 0xfe) | en);

	irq = gpio_to_irq(synce_u32(&synce_pin_store[0]));
	if (irq < 0)
		return;

	if (en)
		enable_irq(irq);
	else
		disable_irq_nosync(irq);
}
static struct { uint8_t valid; uint32_t f1, f2; } netdev_init_cfg[4];
static uint32_t netdev_os_init_done;

enum onu_errorcode gpe_tod_pin_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	memcpy(buf, tod_pin_store, sizeof(tod_pin_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_ntr_pin_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	memcpy(buf, ntr_pin_store, sizeof(ntr_pin_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode optic_ntr_enable ( const uint32_t enable );
enum onu_errorcode optic_ntr_freq_set ( const uint32_t freq );
void optic_register_los_pin_update ( void (*cb)(uint32_t los) );
enum onu_errorcode optic_dll_enable ( const uint32_t enable );
enum onu_errorcode optic_ntr8k_enable ( const uint32_t enable );

enum onu_errorcode gpe_ntr_pin_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	uint32_t ntr_enable, ntr_frequency;

	(void)p_dev;
	if (!in)
		return ONU_STATUS_ERR;

	ntr_enable    = in[0];
	ntr_frequency = in[1];

	if (ntr_frequency >= 7) {
		ONU_DEBUG_ASSERT751("gpe_ntr_pin_cfg_set", 5264, "in->ntr_frequency > GPE_NTR_FREQUENCY_8192KHZ");
		return ONU751_VALUE_RANGE_ERR;
	}

	(void)optic_ntr_enable(ntr_enable);
	(void)optic_ntr_freq_set(ntr_frequency);
	if (ntr_enable)
		(void)optic_dll_enable(1);

	memcpy(ntr_pin_store, in, sizeof(ntr_pin_store));
	return ONU_STATUS_OK;
}


static struct pinctrl *onu_pinctrl_asc1;
static struct pinctrl *onu_pinctrl_asc0;
static struct pinctrl *onu_pinctrl_ntr;

static int onu_pinctrl_state_select(struct pinctrl *p, const char *name)
{
	struct pinctrl_state *st;

	if (p == NULL) {
		ONU_DEBUG_ERR("pinctrl not available");
		return -2;
	}
	st = pinctrl_lookup_state(p, name);
	if (IS_ERR(st)) {
		ONU_DEBUG_ERR("pinctrl state %s lookup failed", name);
		return -1;
	}
	if (pinctrl_select_state(p, st) < 0) {
		ONU_DEBUG_ERR("pinctrl state %s select failed", name);
		return -1;
	}
	return 0;
}

static int onu_pinctrl_probe_one(struct platform_device *pdev, struct pinctrl **slot)
{
	struct pinctrl *p = devm_pinctrl_get(&pdev->dev);

	*slot = p;
	if (IS_ERR(p)) {
		ONU_DEBUG_ERR("pinctrl for dev %s get failed!", pdev->name);	/* $LC57 */
		*slot = NULL;
		return -1;
	}
	return 0;
}

static int onu_pinctrl_asc1_probe(struct platform_device *pdev)
{ return onu_pinctrl_probe_one(pdev, &onu_pinctrl_asc1); }
static int onu_pinctrl_asc0_probe(struct platform_device *pdev)
{ return onu_pinctrl_probe_one(pdev, &onu_pinctrl_asc0); }
static int onu_pinctrl_ntr_probe(struct platform_device *pdev)
{ return onu_pinctrl_probe_one(pdev, &onu_pinctrl_ntr); }

static void onu_pinctrl_asc1_remove(struct platform_device *pdev)
{ (void)pdev; onu_pinctrl_asc1 = NULL; }
static void onu_pinctrl_asc0_remove(struct platform_device *pdev)
{ (void)pdev; onu_pinctrl_asc0 = NULL; }
static void onu_pinctrl_ntr_remove(struct platform_device *pdev)
{ (void)pdev; onu_pinctrl_ntr = NULL; }

static const struct of_device_id onu_pinctrl_asc1_match[] = {
	{ .compatible = "lantiq,onu-asc1" },
	{ .compatible = "lantiq,pinselect-asc1" },
	{ /* sentinel */ },
};
static const struct of_device_id onu_pinctrl_asc0_match[] = {
	{ .compatible = "lantiq,pinselect-asc0" },
	{ /* sentinel */ },
};
static const struct of_device_id onu_pinctrl_ntr_match[] = {
	{ .compatible = "lantiq,onu-ntr" },
	{ .compatible = "lantiq,pinselect-ntr" },
	{ /* sentinel */ },
};

static struct platform_driver onu_pinctrl_asc1_driver = {
	.remove = onu_pinctrl_asc1_remove,
	.driver = { .name = "lantiq,pinselect-asc1", .of_match_table = onu_pinctrl_asc1_match },
};
static struct platform_driver onu_pinctrl_asc0_driver = {
	.remove = onu_pinctrl_asc0_remove,
	.driver = { .name = "lantiq,pinselect-asc0", .of_match_table = onu_pinctrl_asc0_match },
};
static struct platform_driver onu_pinctrl_ntr_driver = {
	.remove = onu_pinctrl_ntr_remove,
	.driver = { .name = "lantiq,pinselect-ntr", .of_match_table = onu_pinctrl_ntr_match },
};

/* Which registrations actually took. NEEDED, not defensive: 6.12's __platform_driver_probe()
   returns -ENODEV and UNREGISTERS THE DRIVER ITSELF when no device binds, so unregistering
   unconditionally would hit driver_unregister()'s "Unexpected driver unregister!" WARN. */
static bool onu_pinctrl_bound[3];

int onu_pinctrl_drivers_register(void)
{
	onu_pinctrl_bound[2] = (platform_driver_probe(&onu_pinctrl_ntr_driver,
						      onu_pinctrl_ntr_probe) == 0);
	if (!onu_pinctrl_bound[2])
		ONU_DEBUG_WRN("probe '%s' failed", onu_pinctrl_ntr_driver.driver.name);
	onu_pinctrl_bound[1] = (platform_driver_probe(&onu_pinctrl_asc0_driver,
						      onu_pinctrl_asc0_probe) == 0);
	if (!onu_pinctrl_bound[1])
		ONU_DEBUG_WRN("probe '%s' failed", onu_pinctrl_asc0_driver.driver.name);
	onu_pinctrl_bound[0] = (platform_driver_probe(&onu_pinctrl_asc1_driver,
						      onu_pinctrl_asc1_probe) == 0);
	if (!onu_pinctrl_bound[0])
		ONU_DEBUG_WRN("probe '%s' failed", onu_pinctrl_asc1_driver.driver.name);
	return 0;
}

void onu_pinctrl_drivers_unregister(void)
{
	if (onu_pinctrl_bound[2]) platform_driver_unregister(&onu_pinctrl_ntr_driver);
	if (onu_pinctrl_bound[1]) platform_driver_unregister(&onu_pinctrl_asc0_driver);
	if (onu_pinctrl_bound[0]) platform_driver_unregister(&onu_pinctrl_asc1_driver);
	onu_pinctrl_bound[0] = onu_pinctrl_bound[1] = onu_pinctrl_bound[2] = false;
}

#define ONU_FALCON_GPIO_NUM	(5 * 32)
static DECLARE_BITMAP(onu_gpio_claim_map, ONU_FALCON_GPIO_NUM);	/* OURS: integer GPIOs held by us */

static int onu_gpio_claim(const uint32_t gpio, const char *label)
{
	int ret;

	/* no falcon GPIO (the (uint32_t)-1 sentinel included): 3.10's gpio_request answered an invalid number with an
	   error too, and every caller maps a non-zero return to -1 */
	if (gpio >= ONU_FALCON_GPIO_NUM)
		return -EINVAL;
	ret = gpio_request(gpio, label);	/* a held pin -> -EBUSY, as on 3.10 */
	if (ret == 0)
		__set_bit(gpio, onu_gpio_claim_map);
	return ret;
}

static void onu_gpio_unclaim(const uint32_t gpio)
{
	if (gpio >= ONU_FALCON_GPIO_NUM)
		return;
	if (!test_bit(gpio, onu_gpio_claim_map))
		return;					/* not ours — see the banner above */
	gpio_free(gpio);
	__clear_bit(gpio, onu_gpio_claim_map);
}

static int onu_gpio005_mode_set(const uint32_t mode)
{
	static const char * const state[5] = {
		"gpio",
		"gpio",
		"pps",
		"ntr8k",
		"gpio",
	};

	onu_gpio_unclaim(5);

	if (mode >= 5)
		return -1;

	if (onu_pinctrl_state_select(onu_pinctrl_ntr, state[mode]) != 0)
		return -1;

	if (mode == 1) {
		if (onu_gpio_claim(5, "gpio5/los") != 0) {
			ONU_DEBUG_ERR("gpio5 request failed");
			return -1;
		}
	}
	return 0;
}

static int onu_los_pin_setup(const int32_t old_pin, const int32_t new_pin)
{
	int ret;

	if (new_pin != -1) {
		ret = onu_gpio_claim((uint32_t)new_pin, "los");
		if (ret != 0)
			return ret;
	}
	if (old_pin != -1)
		onu_gpio_unclaim((uint32_t)old_pin);
	return 0;
}

static int onu_asc1_pin_enable(const uint32_t enable)
{
	return onu_pinctrl_state_select(onu_pinctrl_asc1, enable ? "asc1" : "default");
}

static int onu_asc0_pin_function_set(const uint32_t function)
{
	static const char * const state[5] = {
		"none", "asc0", "func1", "func2", "func3",
	};

	if (function >= 5)
		return -1;
	return onu_pinctrl_state_select(onu_pinctrl_asc0, state[function]);
}

static uint8_t tod_pin_latch;

void onu_tod_pin_latch_probe(void)
{
	int v;

	if (gpio_request(5, "gpio5/los") != 0) {
		ONU_DEBUG_ERR_INFO("GPIO5 stuck detected (pin is in use) : "
			      "PPS/LOS/NTR8K features are not available");
		tod_pin_latch = 1;
		return;
	}

	gpio_direction_output(5, 1);
	gpio_set_value(5, 1);
	gpio_direction_input(5);
	v = gpio_get_value(5);

	if (v == 0)
		ONU_DEBUG_ERR_INFO("GPIO5 stuck detected : "
			      "PPS/LOS/NTR8K features are not available");

	gpio_free(5);

	tod_pin_latch = (v == 0) ? 1 : 0;
}

enum onu_errorcode gpe_tod_pin_cfg_set(struct onu_device *p_dev, void *buf)
{
	uint32_t in[5];

	(void)p_dev;
	if (!buf)
		return ONU_STATUS_ERR;

	memcpy(in, buf, sizeof(in));

	if (in[0] >= 5) {
		ONU_DEBUG_ASSERT751("gpe_tod_pin_cfg_set", 5086, "in->pps_pin_mode > GPE_TOD_PPS_PIN_MODE_LOS");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[1] >= 4) {
		ONU_DEBUG_ASSERT751("gpe_tod_pin_cfg_set", 5087, "in->ser_pin_mode > GPE_TOD_SER_PIN_MODE_ASC0");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[2] >= 6) {
		ONU_DEBUG_ASSERT751("gpe_tod_pin_cfg_set", 5088, "in->asc1_baud_rate > GPE_TOD_ASC1_BAUD_RATE_115200");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[3] >= 3) {
		ONU_DEBUG_ASSERT751("gpe_tod_pin_cfg_set", 5089, "in->asc1_parity > GPE_TOD_ASC1_PARITY_EVEN");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[4] >= 2) {
		ONU_DEBUG_ASSERT751("gpe_tod_pin_cfg_set", 5090, "in->asc1_data_bits > GPE_TOD_ASC1_DATA_BITS_7");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tod_pin_latch != 0)
		return ONU_STATUS_ERR;

	/* ---- PPS / NTR pin leg ---------------------------------------------------------- */
	if (onu_gpio005_mode_set(in[0]) != 0)
		return ONU_STATUS_ERR;

	if (in[0] == 4) {
		if (onu_los_pin_setup(onu_los_pin_value, 5) != 0)
			return ONU_STATUS_ERR;
		onu_los_pin_value = 5;
	} else if (onu_los_pin_value == 5) {
		onu_los_pin_value = -1;
	}

	if (optic_ntr8k_enable(in[0] == 3) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;

	if ((uint32_t)(in[0] - 2) < 2)
		(void)optic_dll_enable(1);

	/* ---- serial pin leg ------------------------------------------------------------- */
	if (onu_asc1_pin_enable(in[1] == 1) != 0)
		return ONU_STATUS_ERR;


	if (in[1] != 0) {
		if (in[1] == 3) {
			ONU_DEBUG_ERR("can't initialize ASC0");
			return ONU_STATUS_ERR;
		}
		if (in[1] == 1) {
			if (onu_asc_init(1, in[2], in[3], in[4]) != 0) {
				ONU_DEBUG_ERR("can't initialize ASC1");
				return ONU_STATUS_ERR;
			}
		}
	}

	/* Committed LAST, only on the fully successful path: every failure above leaves the
	   shadow stale, which is what gpe_tod_pin_cfg_get then reports. */
	memcpy(tod_pin_store, buf, sizeof(tod_pin_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_synce_status_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	if (synce_capability == 0)
		ONU_DEBUG_WRN("GPIO's pins for SyncE are not configured. "
			      "SyncE not available.");
	*(uint32_t *)buf = synce_status_word;
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_synce_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	if (synce_capability == 0)
		ONU_DEBUG_WRN("GPIO's pins for SyncE are not configured. "
			      "SyncE not available.");
	memcpy(buf, synce_cfg_store, sizeof(synce_cfg_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_synce_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint8_t *in = (const uint8_t *)buf;
	uint32_t mode;

	(void)p_dev;	/* ctrl is reached through our file-statics; see the field map in the spec */

	if (synce_capability == 0) {
		ONU_DEBUG_WRN("GPIO's pins for SyncE are not configured. "
		              "SyncE not available.");
		return ONU_STATUS_OK;
	}

	mode = synce_u32(&in[0]);
	if (mode >= 3) {
		ONU_DEBUG_ASSERT751("lan_synce_cfg_set", 3844, "in->synce_mode > SYNCE_MODE_TEST");
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(synce_cfg_store, in, sizeof(synce_cfg_store));

	switch (synce_u32(&synce_cfg_store[0])) {
	case 0:
		onu_irq_fx700_lol_set(0);
		(void)onu_gpio_dir_input_set(synce_u32(&synce_pin_store[4]));
		(void)optic_ntr_enable(0);
		{
			uint32_t st = synce_status_word;

			synce_isr_seen = 0;
			synce_quiet_ticks = 0;
			synce_locked = 0;
			synce_holdoff = 0;
			if (st)
				ONU_DEBUG_WRN("Ethernet synchronization has been lost.");
		}
		synce_status_word = 0;
		lan_sgmii_intf_squelch_force(0);
		break;
	case 1:
		if (synce_u32(&synce_cfg_store[4]) == 0)
			lan_sgmii_intf_squelch_force(0);
		break;
	case 2:
		lan_sgmii_intf_squelch_force(0);
		break;
	default:
		break;
	}

	return ONU_STATUS_OK;
}


uint8_t onu_synce_gtc_lof_flag;

void lan_synce_fail_handle(struct onu_control *ctrl);

static void onu_synce_teardown(struct onu_control *ctrl)
{
	lan_synce_fail_handle(ctrl);
	(void)onu_gpio_dir_input_set(synce_u32(&synce_pin_store[4]) & 0xff);
	(void)optic_ntr_enable(0);
	synce_holdoff = 0;
	synce_status_word = 0;
}

void lan_synce_fail_handle(struct onu_control *ctrl)
{
	(void)ctrl;

	onu_los_pin_update(1);

	if (synce_u32(&synce_cfg_store[4])) {
		if (synce_u32(&synce_cfg_store[0]) == 1)
			lan_sgmii_intf_squelch_force(1);
	}

	onu_irq_fx700_lol_set(0);

	synce_locked = 0;

	if (synce_status_word)
		ONU_DEBUG_WRN("Ethernet synchronization has been lost.");	/* $LC71 */
}

void onu_synce_gtc_lof_handle(struct onu_control *ctrl)
{
	uint32_t mode;

	if (!((onu_lofev.dsistat_rd = gtc_r32(downstr_gtc_dsistat_1)) & GTC_DSISTAT_1_GTCLOF))
		return;

	mode = synce_u32(&synce_cfg_store[0]);

	if (mode == 2)
		return;

	if (mode == 0) {
		onu_los_pin_update(1);
	} else {
		if (synce_locked == 0 && synce_holdoff != 0)
			return;
		onu_synce_teardown(ctrl);
	}

	if (!onu_synce_gtc_lof_flag)
		ONU_DEBUG_WRN("LOS pin asserted by GTC LOF");

	onu_synce_gtc_lof_flag = 1;
}


static inline void onu_gpio_release(const uint32_t gpio)
{
	gpio_free(gpio);
}

void lan_sgmii_intf_squelch(struct onu_control *ctrl, const uint8_t squelch)
{
	(void)ctrl;	/* our SyncE state is file-static in this TU, not reached through ctrl */

	if (synce_u32(&synce_cfg_store[4]) == 0)
		return;
	if (synce_u32(&synce_cfg_store[0]) != 1)
		return;

	lan_sgmii_intf_squelch_force(squelch & 0xff);
}


static volatile uint8_t synce_los_prev;


noinline int synce_los_pin_hold(void)
{
	const uint32_t mode = synce_u32(&synce_cfg_store[0]);
	const int d = (synce_los_prev != 0);

	if (mode == 1) {
		if (d)
			return 1;
		if (onu_synce_gtc_lof_flag)
			return 1;
		return synce_locked ^ 1;
	}
	if (mode == 0) {
		if (d)
			return 1;
		return (onu_synce_gtc_lof_flag != 0);
	}
	if (mode == 2) {
		if (d)
			return 1;
		return synce_locked ^ 1;
	}
	return d;
}

static irqreturn_t onu_irq_fx700_lol_isr(int irq, void *dev_id)
{
	(void)irq;
	lan_synce_fail_handle((struct onu_control *)dev_id);
	synce_isr_seen = 1;
	ONU_DEBUG_WRN("LOS pin asserted by FX700 LOL");
	return IRQ_HANDLED;
}

static int onu_irq_fx700_ld_cfg(void)
{
	const uint32_t pin = synce_u32(&synce_pin_store[0]);
	int rc = 0;
	int irq;

	if ((int32_t)synce_gpio_irq >= 0)
		return 0;

	irq = gpio_to_irq(pin);
	synce_gpio_irq = (uint32_t)irq;

	if (irq < 0) {
		ONU_DEBUG_ERR("gpio_to_irq(%u) failed", pin);
		rc = -1;
		gpio_free(pin);
		return rc;
	}

	rc = request_threaded_irq((unsigned int)irq,
				  onu_irq_fx700_lol_isr,
				  NULL,
				  2,
				  "fx700_lol",
				  &onu_control[0]);
	if (rc == 0)
		return 0;

	gpio_free(pin);
	ONU_DEBUG_ERR("irq request for gpio_irq %d failed", (int32_t)synce_gpio_irq);
	return rc;
}

/** One SyncE tick. */

static void synce_los_teardown(void)
{
	lan_synce_fail_handle(&onu_control[0]);
	(void)onu_gpio_dir_input_set(synce_u32(&synce_pin_store[4]) & 0xff);
	(void)optic_ntr_enable(0);
	synce_holdoff = 0;
	synce_status_word = 0;
}

void onu_rssi_synce_los_handle(const uint32_t los)
{
	if (los != 0) {
		if (synce_los_prev == 0) {
			synce_los_teardown();
			ONU_DEBUG_WRN("LOS pin asserted by RSSI LOS");
		}
	}
	synce_los_prev = (uint8_t)los;
}

void onu_rssi_los_handle(const uint32_t los)
{
	if (los != 0) {
		onu_los_pin_update(los);
		if (synce_los_prev == 0)
			ONU_DEBUG_WRN("LOS pin asserted by RSSI LOS");
	}
	synce_los_prev = (uint8_t)los;
}

static uint8_t gtc_o1_stuck_cnt;
static uint8_t gtc_psync_same_cnt;
static uint8_t gtc_psync_prev;
static bool gtc_o1_reboot_fired;

void gtc_o1_watchdog_tick(struct onu_control *ctrl)
{
	uint8_t psync;

	if (gtc_watchdog_enable == 0)
		return;

	if ((uint32_t)ctrl->ploam_ctx.curr_state != PLOAM_STATE_O1) {
		gtc_psync_same_cnt = 0;
		gtc_o1_stuck_cnt = 0;
		return;
	}

	psync = gtc_psync_delay_get();
	if (psync != gtc_psync_prev) {
		gtc_psync_prev = psync;
		gtc_psync_same_cnt = 0;
	} else {
		gtc_psync_same_cnt = (uint8_t)(gtc_psync_same_cnt + 1);
		if (gtc_psync_same_cnt >= 10) {
			gtc_psync_same_cnt = 0;
			gtc_o1_stuck_cnt = 0;
		}
	}

	if (synce_los_prev != 0) {
		gtc_psync_same_cnt = 0;
		gtc_o1_stuck_cnt = 0;
		return;
	}

	gtc_o1_stuck_cnt = (uint8_t)(gtc_o1_stuck_cnt + 1);
	if (gtc_o1_stuck_cnt < 120)
		return;

	if (gtc_o1_reboot_fired)
		return;
	gtc_o1_reboot_fired = true;
	ONU_DEBUG_ERR("Reboot forced due GTC stuck in O1");
	orderly_reboot();
}

void lan_synce_timer_tick(struct onu_control *ctrl)
{
	const uint32_t mode = synce_u32(&synce_cfg_store[0]);
	uint32_t lockv;

	if (mode == 0) {
		if (synce_los_pin_hold() == 0)
			onu_los_pin_update(0);
		return;
	}

	if (synce_capability == 0)
		return;

	lockv = synce_status_word;
	if (lockv == 0) {
		lan_sgmii_intf_squelch(ctrl, 1);

		if (synce_los_prev != 0) {
			lockv = synce_status_word;
		} else if (mode != 2 &&
			   (uint32_t)ctrl->ploam_ctx.curr_state < 2) {
			lockv = synce_status_word;
		} else {
			synce_status_word = 1;
			onu_irq_fx700_lol_set(1);
			(void)optic_ntr_freq_set(0);
			(void)optic_ntr_enable(1);
			(void)onu_gpio_val_set(synce_u32(&synce_pin_store[4]), 1, 0);
			(void)optic_dll_enable(1);
			(void)onu_irq_fx700_ld_cfg();
			lockv = synce_status_word;
		}
	}

	if (lockv != 1)
		return;

	lan_sgmii_intf_squelch(ctrl, 1);

	if (synce_locked == 0) {
		onu_irq_fx700_lol_set(1);

		if (synce_isr_seen != 0) {
			synce_isr_seen = 0;
			synce_quiet_ticks = 0;
		} else if ((int32_t)synce_quiet_ticks < 5) {
			synce_quiet_ticks = synce_quiet_ticks + 1;
			if (synce_quiet_ticks == 4) {
				synce_locked = (uint8_t)lockv;
				synce_holdoff = 0;
				goto declare_synchronized;
			}
		}
		/* synce_quiet_ticks >= 5 saturates: no store, no increment. */

		if (synce_holdoff != 0) {
			if (mode == 1) {
				synce_holdoff = (uint8_t)(synce_holdoff - 1);
				if (synce_holdoff == 0 &&
				    (uint32_t)ctrl->ploam_ctx.curr_state == 1) {
					(void)onu_gpio_dir_input_set(
						synce_u32(&synce_pin_store[4]) & 0xff);
					(void)optic_ntr_enable(0);
				}
			}
		}

		if (synce_locked == 0)
			return;
	}

declare_synchronized:
	onu_los_pin_update(0);
	lan_sgmii_intf_squelch(ctrl, 0);
	synce_status_word = 2;
	ONU_DEBUG_WRN("Synchronous Ethernet changed to synchronized.");
}

static int32_t onu_gpio_fx700_ts_cfg(void)
{
	uint32_t pin = synce_u32(&synce_pin_store[4]);

	if (gpio_request(pin, "fx700_tristate")) {
		ONU_DEBUG_ERR("gpio%d request failed", (int)pin);
		return -1;
	}
	return 0;
}

static int32_t onu_gpio_fx700_ld_cfg(void)
{
	uint32_t pin = synce_u32(&synce_pin_store[0]);

	if (gpio_request(pin, "fx700_lol")) {
		ONU_DEBUG_ERR("gpio%d request failed", (int)pin);
		return -1;
	}
	return 0;
}

enum onu_errorcode lan_synce_pin_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint8_t *in = (const uint8_t *)buf;
	int32_t ret;
	uint32_t neg1 = 0xFFFFFFFFu;

	(void)p_dev;

	if (memcmp(synce_pin_store, in, sizeof(synce_pin_store)) == 0)
		return ONU_STATUS_OK;					/* unchanged -> total no-op */

	if (synce_capability != 0) {
		onu_gpio_release(synce_u32(&synce_pin_store[4]));
		onu_gpio_release(synce_u32(&synce_pin_store[0]));
	}

	synce_capability = 0;
	synce_gpio_irq = neg1;
	memcpy(synce_pin_store, in, sizeof(synce_pin_store));

	if ((int32_t)synce_u32(&synce_pin_store[4]) < 0 ||
	    (int32_t)synce_u32(&synce_pin_store[0]) < 0) {
		optic_register_los_pin_update(onu_rssi_los_handle);
		return ONU_STATUS_OK;
	}

	ret = onu_gpio_fx700_ts_cfg();
	if (ret != 0) {
		memcpy(&synce_pin_store[4], &neg1, 4);
		return (enum onu_errorcode)ret;
	}
	(void)onu_gpio_dir_input_set(synce_u32(&synce_pin_store[4]));

	ret = onu_gpio_fx700_ld_cfg();
	if (ret != 0) {
		memcpy(&synce_pin_store[0], &neg1, 4);
		return (enum onu_errorcode)ret;
	}

	(void)optic_ntr_enable(0);
	synce_capability = 1;
	optic_register_los_pin_update(onu_rssi_synce_los_handle);
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_synce_pin_cfg_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	if (synce_capability == 0)
		ONU_DEBUG_WRN("GPIO's pins for SyncE are not configured. "
			      "SyncE not available.");
	memcpy(buf, synce_pin_store, sizeof(synce_pin_store));
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_netdev_init_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t lport = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;

	(void)p_dev;
	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_netdev_init_cfg_get", 4001, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	o[0] = lport;
	o[1] = 0xffffffff;
	o[2] = 0xffffffff;
	if (netdev_init_cfg[lport].valid) {
		o[1] = netdev_init_cfg[lport].f1;
		o[2] = netdev_init_cfg[lport].f2;
	}
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_netdev_init_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *i = (const uint32_t *)buf;
	uint32_t lport = i[0];

	(void)p_dev;
	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_netdev_init_cfg_set", 3977, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (netdev_os_init_done)
		return ONU_STATUS_OK;
	netdev_init_cfg[lport].f1 = i[1];
	netdev_init_cfg[lport].f2 = i[2];
	netdev_init_cfg[lport].valid = (i[1] != 0xffffffff) ? 1 : 0;	/* valid = (field1 != -1) */
	return ONU_STATUS_OK;
}

static struct platform_device *lan_netdev_pdev;

enum onu_errorcode lan_netdev_os_init(struct onu_device *p_dev);	/* drv_onu_abi751.h; the table's handler */
enum onu_errorcode lan_netdev_os_init(struct onu_device *p_dev)
{
	struct platform_device *pdev;
	int ret;

	(void)p_dev;
	if (!lan_cfg_configured_get())
		return LAN_STATUS_NOT_INITIALIZED;
	if (netdev_os_init_done)
		return ONU_STATUS_ERR;
	netdev_os_init_done = 1;

	pdev = platform_device_alloc("onu_netdev", PLATFORM_DEVID_NONE);
	if (!pdev) {
		printk(KERN_ERR "Error %d allocating platform device %d\n", -ENOMEM, PLATFORM_DEVID_NONE);
		return (enum onu_errorcode)-ENOMEM;
	}
	ret = platform_device_add(pdev);
	if (ret) {
		platform_device_put(pdev);
		printk(KERN_ERR "Error %d allocating platform device %d\n", ret, PLATFORM_DEVID_NONE);
		return (enum onu_errorcode)ret;
	}
	lan_netdev_pdev = pdev;
	return ONU_STATUS_OK;
}

void lan_netdev_os_exit(void);
void lan_netdev_os_exit(void)
{
	if (lan_netdev_pdev) {
		platform_device_unregister(lan_netdev_pdev);
		lan_netdev_pdev = NULL;
	}
}

static uint8_t lan_led_capability;
uint32_t lan_common_led_cfg[4][6];
uint32_t lan_individual_led_cfg[4][3][6];

void lan_led_cfg_defaults_apply(void)
{
	uint32_t p;

	for (p = 0; p < 4; p++) {
		/* common: scan, nacs, complex_blink, slow_blink_freq all NONE/F02HZ; fast = F04HZ */
		lan_common_led_cfg[p][1] = 0;
		lan_common_led_cfg[p][2] = 0;
		lan_common_led_cfg[p][3] = 0;
		lan_common_led_cfg[p][4] = 0;
		lan_common_led_cfg[p][5] = 1;

		/* LED 0 — link indicator */
		lan_individual_led_cfg[p][0][2] = 7;
		lan_individual_led_cfg[p][0][3] = 0;
		lan_individual_led_cfg[p][0][4] = 0;
		lan_individual_led_cfg[p][0][5] = 0;

		/* LED 1 — activity indicator */
		lan_individual_led_cfg[p][1][2] = 0;
		lan_individual_led_cfg[p][1][3] = 0;
		lan_individual_led_cfg[p][1][4] = 0;
		lan_individual_led_cfg[p][1][5] = 7;

		/* LED 2 — diagnostic indicator (no 4.5.0 twin; 7.5.1-only) */
		lan_individual_led_cfg[p][2][2] = 0xb;
		lan_individual_led_cfg[p][2][3] = 0xa;
		lan_individual_led_cfg[p][2][4] = 9;
		lan_individual_led_cfg[p][2][5] = 4;
	}

	lan_led_capability = 1;
}

int32_t lan_wire751_mdio_get(const uint8_t port);

bool lan_cfg_configured_get(void)
{
	return lan_led_capability != 0;
}

void lan_cfg_configured_clear(void)
{
	lan_led_capability = 0;
}

enum onu_errorcode lan_port_802_1x_auth_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t lport = *(const uint32_t *)in;
	uint32_t *o = (uint32_t *)out;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_802_1x_auth_cfg_get", 3500, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;	/* 0x43 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3f */
	tbl.index = lport;
	o[0] = lport;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;
	o[1] = !((entry.data.message.data[4] >> 28) & 1);	/* auth-enable = inverted bit28 */
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_port_802_1x_auth_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *i = (const uint32_t *)buf;
	uint32_t lport = i[0], state = i[1], c;
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_802_1x_auth_cfg_set", 3453, "param->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);
	memset(&tbl, 0, sizeof(tbl));
	tbl.id = ONU_GPE_LAN_PORT_TABLE_ID;
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index = lport;
	ret = gpe_table_entry_get(p_dev, &tbl, &entry);
	if (ret != ONU_STATUS_OK) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"lan_port_802_1x_auth_cfg_set");
		return ret;
	}
	entry.data.message.data[4] = (entry.data.message.data[4] & ~(1u << 28)) |
				     ((state != 1u ? 1u : 0u) << 28);
	ret = gpe_table_entry_set(p_dev, &entry);
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"lan_port_802_1x_auth_cfg_set");
	if (ret != ONU_STATUS_OK)
		return ret;
	ret = gpe_sce_constant_get(p_dev->ctrl, 1, &c);	/* master 802.1x-active flag */
	if (ret != ONU_STATUS_OK)
		return ret;
	if (state == 1u)
		c |= 1u;
	else
		c &= ~1u;
	return gpe_sce_constant_set(p_dev->ctrl, 1, c);
}

enum onu_errorcode lan_port_common_led_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t pport;
	int8_t phy_addr;
	enum onu_errorcode ret;

	if (!in)
		return ONU_STATUS_ERR;

	if (lan_led_capability == 0)
		return (enum onu_errorcode)-0x177c;	/* LAN_STATUS_NOT_INITIALIZED */

	pport = in[0];
	if (pport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_common_led_cfg_set", 2819, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[1] >= 8) {
		ONU_DEBUG_ASSERT751("lan_port_common_led_cfg_set", 2820, "param->scan > LAN_LED_STATE_SCAN_TEST");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[2] >= 8) {
		ONU_DEBUG_ASSERT751("lan_port_common_led_cfg_set", 2821, "param->nacs > LAN_LED_STATE_SCAN_TEST");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[3] >= 8) {
		ONU_DEBUG_ASSERT751("lan_port_common_led_cfg_set", 2822, "param->complex_blink > LAN_LED_STATE_COMPLEX_BLINK_TEST");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[4] >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_common_led_cfg_set", 2823, "param->slow_blink_freq > LAN_LED_BLINK_FREQUENCY_F16HZ");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[5] >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_common_led_cfg_set", 2824, "param->fast_blink_freq > LAN_LED_BLINK_FREQUENCY_F16HZ");
		return ONU751_VALUE_RANGE_ERR;
	}

	phy_addr = (int8_t)lan_wire751_mdio_get(pport & 0x3);
	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)
		return (enum onu_errorcode)-0x1776;	/* LAN_STATUS_NO_SUPPORT */

	ret = lan_phy_led_c_set(ctrl, phy_addr, in[1], in[2], in[3], in[4], in[5]);
	memcpy(lan_common_led_cfg[pport], in,
	       sizeof(lan_common_led_cfg[pport]));
	return (ret == ONU_STATUS_OK) ? ONU_STATUS_OK : (enum onu_errorcode)0x1771;
}

uint32_t lan_individual_led_cfg[4][3][6];

enum onu_errorcode lan_port_lpi_status_get(struct onu_device *p_dev,
					   const void *in, void *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t *o = (uint32_t *)out;
	struct tmu_low_pwr_idle_status tmu;
	struct lan_eee_status eee;
	uint8_t eim[4];
	uint32_t pport_echo, pport;
	uint8_t idx;
	int8_t mdio;
	enum onu_errorcode ret;

	if (!in || !out)
		return ONU_STATUS_ERR;

	pport_echo = *(const uint32_t *)in;	/* (1) LATCHED FIRST, before the memset */
	memset(out, 0, 0x3c);			/* (2) 60 B, unconditionally, before any check */
	pport = *(const uint32_t *)in;		/* (3) RE-READ; over the ioctl this is 0
						       because in == out */

	if (pport >= 4) {			/* unsigned; unreachable via the ioctl */
		ONU_DEBUG_ASSERT751("lan_port_lpi_status_get", 2767, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;	/* literal -5 */
	}

	mdio = (int8_t)lan_wire751_mdio_get(pport & 0x3);
	idx  = (uint8_t)(3 - pport);		/* ⛔ THE INVERSION IS REAL — both non-PHY calls
						   index the MAC/TMU block by (3 - pport) */
	if (mdio == ONU_LAN_MDIO_ADDR_NULL)
		return (enum onu_errorcode)LAN_STATUS_NO_SUPPORT;	/* -6006, no print */

	tmu_low_power_idle_status_get(idx, &tmu);	/* return ignored (it has none) */
	o[1] = tmu.lpstate ? 1 : 0;
	o[2] = tmu.lpireq  ? 1 : 0;
	o[3] = tmu.lptimer;

	eim_mac_lpi_status_get(idx, eim);		/* return ignored (it has none) */
	o[4] = eim[0];
	o[5] = eim[1];
	o[6] = eim[2];
	o[7] = eim[3];

	ret = lan_phy_eee_status_get(ctrl, mdio, &eee);	/* return TESTED */
	if (ret != ONU_STATUS_OK) {
		ONU_DEBUG_ERR("PHY(%d) EEE status get failed, %d!", mdio, ret);
		return ret;				/* VERBATIM; TMU+EIM stay written, pport 0 */
	}
	o[8]  = eee.phy_txclk;
	o[9]  = eee.phy_rx_ind;
	o[10] = eee.phy_tx_ind;
	o[11] = eee.phy_rx_rcvd;
	o[12] = eee.phy_tx_rcvd;
	o[13] = eee.eee_capability;
	o[14] = eee.wake_err_cnt;

	o[0] = pport_echo & 0xff;			/* (4) WRITTEN LAST, from the LATCHED value */
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_port_individual_led_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint32_t *in = (const uint32_t *)buf;
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t pport, idx;
	int8_t phy_addr;
	enum onu_errorcode ret;

	if (!in)
		return ONU_STATUS_ERR;

	if (lan_led_capability == 0)
		return (enum onu_errorcode)LAN_STATUS_NOT_INITIALIZED;	/* -6012 */

	pport = in[0];
	idx   = in[1];

	if (pport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_set", 2870, "param->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (idx >= 3) {
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_set", 2871, "param->lan_led_index >= ONU_LAN_PORT_PHY_LED_COUNT");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[2] > 14) {		/* LAN_LED_STATE_ON_FIBER, bound sltiu 0xf */
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_set", 2872, "param->on > LAN_LED_STATE_ON_FIBER");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[3] > 12) {		/* LAN_LED_STATE_BLINK_CDIAG, bound sltiu 0xd */
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_set", 2873, "param->slow_blink > LAN_LED_STATE_BLINK_CDIAG");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[4] > 12) {
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_set", 2874, "param->fast_blink > LAN_LED_STATE_BLINK_CDIAG");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (in[5] > 7) {		/* LAN_LED_STATE_PULSE_COL_TXACT_RXACT, bound sltiu 0x8 */
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_set", 2875, "param->pulse > LAN_LED_STATE_PULSE_COL_TXACT_RXACT");
		return ONU751_VALUE_RANGE_ERR;
	}

	phy_addr = (int8_t)lan_wire751_mdio_get(pport & 0x3);
	if (phy_addr == ONU_LAN_MDIO_ADDR_NULL)		/* G7 — skips the leaf AND the cache */
		return (enum onu_errorcode)LAN_STATUS_NO_SUPPORT;	/* -6006 */

	/* (ctrl, mdio, in[1], in[2], in[3], in[4], in[5]); in[0] is never passed. */
	ret = lan_phy_led_i_set(ctrl, phy_addr, in[1], in[2], in[3], in[4], in[5]);

	memcpy(lan_individual_led_cfg[pport][idx], in,
	       sizeof(lan_individual_led_cfg[pport][idx]));	/* 24 B, unconditional */

	/* on leaf SUCCESS return 0, on ANY leaf failure return +6001. */
	return (ret == ONU_STATUS_OK) ? ONU_STATUS_OK : (enum onu_errorcode)0x1771;
}

enum onu_errorcode lan_port_common_led_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	uint32_t lport = *(const uint32_t *)in;

	(void)p_dev;
	if (lan_led_capability == 0)
		return (enum onu_errorcode)-0x177c;
	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_common_led_cfg_get", 2852, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	memcpy(out, lan_common_led_cfg[lport], sizeof(lan_common_led_cfg[lport]));
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_port_individual_led_cfg_get(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *i = (const uint32_t *)in;
	uint32_t lport = i[0], led = i[1];

	(void)p_dev;
	if (lan_led_capability == 0)
		return (enum onu_errorcode)-0x177c;
	if (lport >= 4) {
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_get", 2904, "in->pport >= ONU_LAN_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (led >= 3) {
		ONU_DEBUG_ASSERT751("lan_port_individual_led_cfg_get", 2905, "in->lan_led_index >= ONU_LAN_PORT_PHY_LED_COUNT");
		return ONU751_VALUE_RANGE_ERR;
	}
	memcpy(out, lan_individual_led_cfg[lport][led],
	       sizeof(lan_individual_led_cfg[lport][led]));
	return ONU_STATUS_OK;
}

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_GPE_INTERNAL
   @{
*/

/** The gpe_init function is called upon GPON software startup to provide
    initial settings for the Packet Engine hardware module.
*/

/** Hardware Programming Details:
    The following hardware functions need to be initialized:
    - Table set-up
      Some of the configuration tables need to be cleared or pre-set.
      Table access is provided through ONU_GPE_TABLE_SET.

      SCE Tables
      ----------
      See the related chapter in the internal UMPR document.

    - TMU initializaiton

      IQM.IQT[n]0.QE = EN, [n] = 0 ... number of ingress queues - 1
      IQM.IQT[n]1.QB = EN, [n] = 0 ... number of ingress queues - 1

      For the LAN ports the scheduler block number is set to the same value as
      the egress port number
      for(nEgressPortIndex=64, nEgressPortIndex=<67, ++){
      EPMT.SBID = nEgressPortIndex;
      }

     Map the LAN queues to egress ports and schedulers (fixed setting):
     for(nQueueIndex=0, nQueueIndex=<7, ++){
      QSMT.SBIN = 64*8 + nQueueIndex;
      QEMT.EPN  = 64;
      QMTC.QID  = nQueueIndex;
     }
     for(nQueueIndex=8, nQueueIndex=<15, ++){
      QSMT.SBIN = 65*8 + nQueueIndex;
      QEMT.EPN  = 65;
      QMTC.QID  = nQueueIndex;
     }
     for(nQueueIndex=16, nQueueIndex=<23, ++){
      QSMT.SBIN = 66*8 + nQueueIndex;
      QEMT.EPN  = 66;
      QMTC.QID  = nQueueIndex;
     }
     for(nQueueIndex=24, nQueueIndex=<31, ++){
      QSMT.SBIN = 67*8 + nQueueIndex;
      QEMT.EPN  = 67;
      QMTC.QID  = nQueueIndex;
     }

   Map the LAN port scheduler inputs to LAN port queues:
     for(nQueueIndex=0, nQueueIndex=<7, ++){
      SBITR0.QSID = nQueueIndex;
      SBITC.SBIN  = 64*8 + nQueueIndex;
     }
     for(nQueueIndex=8, nQueueIndex=<15, ++){
      SBITR0.QSID = nQueueIndex;
      SBITC.SBIN  = 65*8 + nQueueIndex;
     }
     for(nQueueIndex=16, nQueueIndex=<23, ++){
      SBITR0.QSID = nQueueIndex;
      SBITC.SBIN  = 66*8 + nQueueIndex;
     }
     for(nQueueIndex=24, nQueueIndex=<31, ++){
      SBITR0.QSID = nQueueIndex;
      SBITC.SBIN  = 67*8 + nQueueIndex;
     }

   Map the scheduler outputs to egress ports:
     for(nEgressPortIndex=64, nEgressPortIndex<=67, ++){
      SBOTR0.OMID = nEgressPortIndex;
      SBOTR0.V    = 0;
      SBOTR0.LVL  = 0;
      SBOTR0.SOE  = 1;
      SBOTC.SBID  = nEgressPoretIndex;
     }

   -  Block ingress queue 7 for SW access
      IQM.IQT71.QB = blocked (0b1)
    - Clear the packet egress queues

    - Microengine firmware loading & configuration.
      Each of the microengines needs to be loaded with its firmware code.
      Each of the microengines needs to be loaded with its specific
      configuration.
      The configuration depends on the FW version!
      The Microcode engines are loaded with the output of the Assembler
      toolchain. The binaries hold information of code, configuration and
      optionally data initialization.
      Special configuration is required for some MC tables, like:
      ONU_GPE_COP_FWD: The aging time prescaler must be configured
                       according to the target aging time range
                       (8-bit counter wrap-around time).

    - Copy fuse information from FBS0.STATUS.FUSE1 to firmware configuration.

    - PCTRL configuration
      The PCTRL module is initialized by activating dispatcher, merger and
      processing elements (PE). FW can be loaded after successful activation.
      Tables resident on PE memory needs to be configured and initialized.
      Special configuration is required for some PE tables, like:
      Parser configuration (load the default values for VLAN
      Ethertypes (TPID))
      FIO_GPE_PARSER_CFG_SET

    - GPE hardware fixed pre-configuration
      Several parts of the GPE-related hardware must be pre-configured,
      which are:
      OCTRLL0.CFG.EPN     = 64
      OCTRLL1.CFG.EPN     = 65
        OCTRLL2.CFG.EPN     = 66
        OCTRLL3.CFG.EPN     = 67

    - GPE hardware activation
      Several parts of the GPE-related hardware must be actively switched on,
      which are:
        OCTRLG.CTRL.ACT     = EN after tables have been initialized
        OCTRLL0.CTRL.ACT    = EN if LAN port 0 is used, else = DIS
        OCTRLL0.CTRL.TOUTEN = EN if LAN port 0 timeout is used, else = DIS
        OCTRLL1.CTRL.ACT    = EN if LAN port 1 is used, else = DIS
        OCTRLL1.CTRL.TOUTEN = EN if LAN port 1 timeout is used, else = DIS
        OCTRLL2.CTRL.ACT    = EN if LAN port 2 is used, else = DIS
        OCTRLL2.CTRL.TOUTEN = EN if LAN port 2 timeout is used, else = DIS
        OCTRLL3.CTRL.ACT    = EN if LAN port 3 is used, else = DIS
        OCTRLL3.CTRL.TOUTEN = EN if LAN port 3 timeout is used, else = DIS
        TBM.CTRL.ACT        = EN
        TBM.CTRL.FRZ        = DIS
        TBM.CTRL.EPOC       = 0
        TBM.CTRL.CPERIOD    = 0
        IQM.CTRL.ACT        = SET
        FSQM.CTRL.ACT       = SET
        FSQM.CTRL.IOB_EN    = SET
        PCTRL.CTRL.ACT      = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE0     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE1     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE2     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE3     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE4     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE5     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE6     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.PE7     = SET after the microengine firmware has been loaded
        SYS_GPE.ACT.GPON    = SET
        SYS_GPE.ACT.LAN0    = SET if LAN port 0 is used,
            else SYS_GPE.DEACT.LAN0 = CLR
        SYS_GPE.ACT.LAN1    = SET if LAN port 1 is used,
            else SYS_GPE.DEACT.LAN1 = CLR
        SYS_GPE.ACT.LAN2    = SET if LAN port 2 is used,
            else SYS_GPE.DEACT.LAN2 = CLR
        SYS_GPE.ACT.LAN3    = SET if LAN port 3 is used,
            else SYS_GPE.DEACT.LAN3 = CLR

        The Learning Limitation Table must be set to nLimit = 0x3FF for all
        bridge ports (unlimited learning).

   - GPE Arbiter, disabled after initialization
      GPEARB.CNTR.PERIOD = 0
      GPEARB.PID0        = 0
      ...
      GPEARB.PID63       = 0

   - Maximum Ethernet frame size
      ICTRLG.MAXSIZE0 = ONU_GPE_DEFAULT_MAX_ETHERNET_FRAME_LENGTH
      ICTRLL0.MAXSIZE0 = ONU_GPE_DEFAULT_MAX_ETHERNET_FRAME_LENGTH
      ICTRLL1.MAXSIZE0 = ONU_GPE_DEFAULT_MAX_ETHERNET_FRAME_LENGTH
      ICTRLL2.MAXSIZE0 = ONU_GPE_DEFAULT_MAX_ETHERNET_FRAME_LENGTH
      ICTRLL3.MAXSIZE0 = ONU_GPE_DEFAULT_MAX_ETHERNET_FRAME_LENGTH
      EIM_MACS_TOP_PDI.MAC_FLEN.LEN = ONU_GPE_DEFAULT_MAX_ETHERNET_FRAME_LENGTH
      EIM_MAC_PDI_0.MAC_CTRL_2.MLEN = JUMBO
      EIM_MAC_PDI_1.MAC_CTRL_2.MLEN = JUMBO
      EIM_MAC_PDI_2.MAC_CTRL_2.MLEN = JUMBO
      EIM_MAC_PDI_3.MAC_CTRL_2.MLEN = JUMBO

   - Maximum OMCI frame size
      ICTRLG.MAXSIZE3 = ONU_GPE_DEFAULT_MAX_OMCI_FRAME_LENGTH

   - Maximum IP frame size
      ICTRLG.MAXSIZE1 = ONU_GPE_DEFAULT_MAX_IP_FRAME_LENGTH

   - Maximum MPLS frame size
      ICTRLG.MAXSIZE2 = ONU_GPE_DEFAULT_MAX_MPLS_FRAME_LENGTH
*/
static uint16_t gpe_fsqm_llt_min_store;
static uint16_t gpe_fsqm_llt_max_store;
static uint32_t gpe_olt_type_store;

static uint16_t gpe_dbg_channel_port_id = 0xFFFF;

static enum onu_errorcode gpe_vuni_egress_path_create(struct onu_device *p_dev,
						      const uint32_t epn)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_eport_create ep;
	struct gpe_egress_port_cfg epc;
	struct gpe_sched_create sch;
	struct gpe_equeue_create eq;
	enum onu_errorcode err;
	uint32_t i;

	memset(&ep, 0, sizeof(ep));
	ep.index        = epn - ONU_GPE_UNI0_EGRESS_PORT_NUMBER;
	ep.is_uni       = 1;
	ep.regular_epn  = epn;
	ep.regular_sbid = epn;
	err = gpe_egress_port_create(p_dev, &ep);
	if (err != ONU_STATUS_OK)
		return err;

	memset(&epc, 0, sizeof(epc));
	epc.epn                          = epn;
	epc.enable                       = 1;
	epc.egress_port_threshold_max    = 0x406;
	epc.egress_port_threshold_green  = 0x406;
	epc.egress_port_threshold_yellow = 0x406;
	epc.egress_port_threshold_red    = 0x406;
	err = gpe_egress_port_cfg_set(p_dev, &epc);
	if (err != ONU_STATUS_OK)
		return err;

	memset(&sch, 0, sizeof(sch));
	sch.index            = epn;
	sch.level            = 0;
	sch.port_idx         = epn;
	sch.use_regular      = 1;
	sch.scheduler_policy = GPE_POLICY_WRR;
	err = gpe_scheduler_create(p_dev, &sch);
	if (err != ONU_STATUS_OK)
		return err;

	memset(&sch, 0, sizeof(sch));
	sch.index                    = epn + 4;
	sch.level                    = 1;
	sch.connected_scheduler_index = epn;
	sch.use_regular              = 0;
	sch.scheduler_policy         = GPE_POLICY_HOL;
	err = gpe_scheduler_create(p_dev, &sch);
	if (err != ONU_STATUS_OK)
		return err;

	for (i = 0; i < 8; i++) {
		memset(&eq, 0, sizeof(eq));
		eq.index = i + ((epn - ONU_GPE_UNI0_EGRESS_PORT_NUMBER) + 0x10) * 8;
		eq.egress_port_number = epn;
		eq.scheduler_input    = i + (epn + 4) * 8;
		err = gpe_egress_queue_create(p_dev, &eq);
		if (err != ONU_STATUS_OK)
			return err;

		if (i == 0) {
			uint32_t rate, burst;

			switch (epn) {
			case ONU_GPE_EPN_VUNI0:
				gpe_host_shaper_rates(&rate, &burst); break;
			case ONU_GPE_EPN_VUNI1:
			case ONU_GPE_EPN_VUNI3:
				rate = 0xa01cc5; burst = 0x2710; break;
			default:
				rate = 0; burst = 0; break;
			}
			if (rate) {
				uint16_t host_index = 0;

				err = gpe_shaper_create(p_dev, epn * 8,
							rate, rate,
							burst, burst,
							epn == ONU_GPE_EPN_VUNI0 ? &host_index : NULL);
				if (err != ONU_STATUS_OK)
					return err;
				if (epn == ONU_GPE_EPN_VUNI0)
					gpe_host_shaper_created(host_index);
			}
		}
	}

	gpe_enqueue_enable(ctrl, epn, true);

	return ONU_STATUS_OK;
}

static enum onu_errorcode gpe_dbg_channel_init(struct onu_device *p_dev)
{
	gpe_dbg_channel_port_id = 0xFFFF;

	if (gpe_olt_type_store != 1 && gpe_olt_type_store != 2) {
		ONU_DEBUG_MSG("Skip Debug Channel initialization");
		return ONU_STATUS_OK;
	}

	{
		enum onu_errorcode err = gpe_exception_profile_setup(p_dev->ctrl, 6, 0x1, 0, 0, 0);
		if (err != ONU_STATUS_OK)
			return err;
	}

	{
		struct gpe_ani_exception_idx aidx;
		struct gpe_ani_exception_cfg acfg;
		enum onu_errorcode err;
		struct gpe_table_entry entry;

		aidx.gem_port_index = 254;
		err = gpe_ani_exception_cfg_get(p_dev, &aidx, &acfg);
		if (err != ONU_STATUS_OK)
			return err;
		acfg.ds_exception_profile = 6;
		err = gpe_ani_exception_cfg_set(p_dev, &acfg);
		if (err != ONU_STATUS_OK)
			return err;

		memset(&entry, 0, sizeof(entry));
		entry.id       = ONU_GPE_DS_GEM_PORT_TABLE_ID;
		entry.instance = 0;	/* COP table: the COP arm overwrites this with cop_id */
		entry.index    = 254;

		err = gpe_table_entry_intresp(p_dev->ctrl, &entry, ONU_GPE_COP_GET);
		if (err != ONU_STATUS_OK)
			return err;

		entry.data.message.data[3] =
			(entry.data.message.data[3] & ~0x7u) | 6u;	/* ins bits[2:0] = 6 */
		entry.data.message.data[3] |= 0x80000000u;		/* ins bit 31    = 1 */

		return gpe_table_entry_intcmd(p_dev->ctrl, &entry, ONU_GPE_COP_SET);
	}
}

static enum onu_errorcode gpe_modules_init(struct onu_device *p_dev,
					   const bool debug,
					   const struct gpe_init_data *param)
{
	enum onu_errorcode err;
	struct onu_control *ctrl = p_dev->ctrl;
	uint16_t i;
	uint8_t num_pe = (uint8_t)param->num_pe;
	static const uint32_t pe_run_mask[ONU_GPE_NUMBER_OF_PE_MAX] = {
		0x7, 0x77, 0x777, 0x7777, 0x77777, 0x777777
	};

	if (param->olt_type >= 3) {
		ONU_DEBUG_ASSERT751("gpe_modules_init", 542, "param->olt_type > ONU_OLT_TYPE_ALU_ISAM");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->arb_mode < ARB_MODE_NA || param->arb_mode > ARB_MODE_GIG2_5) {
		ONU_DEBUG_ASSERT751("gpe_modules_init", 544, "param->arb_mode < ARB_MODE_NA || param->arb_mode > ARB_MODE_GIG2_5");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (num_pe > ONU_GPE_NUMBER_OF_PE_MAX || !num_pe) {
		ONU_DEBUG_ASSERT751("gpe_modules_init", 545, "num_pe > ONU_GPE_NUMBER_OF_PE_MAX || !num_pe");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!ctrl->gpe_init) {
		sys_eth_hw_deactivate(0xf);
		sys_eth_hw_clk_disable(0xf);
		sys_gpe_hw_deactivate(0xffffffff);
		sys_gpe_hw_clk_disable(0xffffffff);
	}

	gpe_fsqm_llt_min_store = (uint16_t)(param->llt_min ? param->llt_min : ONU_GPE_LLT_MIN);
	gpe_fsqm_llt_max_store = (uint16_t)(param->llt_max ? param->llt_max : ONU_GPE_LLT_MAX);
	gpe_olt_type_store = param->olt_type;

	/* store the number of PEs in the context*/
	ctrl->num_pe = num_pe;

	/* initialize default queue weights */
	{
		unsigned int w;

		for (w = 0; w < ONU_GPE_MAX_EGRESS_QUEUES; w++)
			ctrl->gpe_equeue_weight[w] = 0x3ff;
	}

	gpearb_init(param->arb_mode);

	/* FSQM initialization */
	if (param->ll_mod_sel.fsqm) {
		fsq_init_values.head = gpe_fsqm_llt_min_store;
		fsq_init_values.tail = gpe_fsqm_llt_max_store;
		fsqm_init(&fsq_init_values);
	}

	if (param->ll_mod_sel.iqm)
		iqm_init();

	/* activate PEs, MRG and DISP module */
	sce_init(num_pe);

	memset(&onu_lport2pport, 0, sizeof(onu_lport2pport));
	onu_lport2pport.cnt_lport = 4;
	onu_lport2pport.map[0] = 0;
	onu_lport2pport.map[1] = 1;
	onu_lport2pport.map[2] = 2;
	onu_lport2pport.map[3] = 3;

	/* activate hardware coprocessor, load code, load definitions,
	   initializes table contents */
	if (cop_init(p_dev) != 0)
		return ONU_STATUS_COP_INIT_ERR;
	else
		onu_cop_version_print(ctrl);

	tbm_init();

	/* Initialize dispatcher
	 * No special initialization is needed
	 */
	if (param->ll_mod_sel.tmu)
		if (tmu_init() != 0)
			return ONU_STATUS_ERR;

	/* Initialize OCTRLG and OCTRLL */
	if (param->ll_mod_sel.octrlg)
		if (octrlg_init() != 0)
			return ONU_STATUS_ERR;

	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i ++) {
		if (param->ll_mod_sel.octrll[i])
			octrll_init(3 - i);
	}

	/* Initialize ICTRLG and ICTRLL */
	if (param->ll_mod_sel.ictrlg)
		ictrlg_init();

	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i ++) {
		if (param->ll_mod_sel.ictrll[i])
			ictrll_init((uint16_t)(3 - i));
	}

	/* Initialize merge */
	if (sce_merge_init() != 0)
		return ONU_STATUS_MRG_INIT_ERR;

	/* load PE firmware */
	err = gpe_sce_selected_download(p_dev, &param->fw_name[0], num_pe);
	if (err != ONU_STATUS_OK)
		return err;

	if (debug == false) {
		/*sce_process_mode_set (SCE_MODE_COMMAND);*/
		/* activating the firmware */
		sce_fw_pe_run(pe_run_mask[num_pe - 1]);

		/* initializes PE table contents */
		if (gpe_sce_pe_init(p_dev) != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("FW can't init PE tables");
			return ONU_STATUS_FW_INIT_ERR;
		}

		/* initialize redirection table */
		err = gpe_redirection_table_init(p_dev);
		if (err != ONU_STATUS_OK)
			return err;

		/* initialize DS GEM port table*/
		err = gpe_ds_gem_port_table_init(p_dev);
		if (err != ONU_STATUS_OK)
			return err;

		/* initialize LAN port table*/
		err = gpe_lan_port_table_init(p_dev);
		if (err != ONU_STATUS_OK)
			return err;

		err = gpe_acl_table_init(p_dev);
		if (err != ONU_STATUS_OK)
			return err;

		/* initialize enqueue table*/
		err = gpe_enqueue_table_init(p_dev);
		if (err != ONU_STATUS_OK)
			return err;
		}

	/* init SW trigger data for the Aging Process */
	ctrl->gpe_aging_trigger.lsa = ONU_GPE_LLT_NIL;
	ctrl->gpe_aging_trigger.ttrig = 0;

	ssb_init();
	ONU_DEBUG_MSG("GPE initialization done");
	((struct onu_control *)p_dev->ctrl)->gpe_init = true;

	{
		struct gpe_flat_egress_path fep = {
			.num_ports = 1, .base_epn = ONU_GPE_EPN_VUNI2 /*70*/,
			.base_sbid = 70, .base_qid = 176, .qid_per_sb = 8 };

		err = gpe_vuni_egress_path_create(p_dev, ONU_GPE_EPN_VUNI0 /*68*/);
		if (err != ONU_STATUS_OK)
			return err;

		err = gpe_vuni_egress_path_create(p_dev, ONU_GPE_EPN_VUNI1 /*69*/);
		if (err != ONU_STATUS_OK)
			return err;

		err = gpe_flat_egress_path_create(p_dev, &fep);
		if (err != ONU_STATUS_OK)
			return err;

		err = gpe_vuni_egress_path_create(p_dev, ONU_GPE_EPN_VUNI3 /*71*/);
		if (err != ONU_STATUS_OK)
			return err;

		err = gpe_dbg_channel_init(p_dev);
		if (err != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("ANI debug channel init failed, err=%d", err);
			return err;
		}
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_init(struct onu_device *p_dev,
			    const struct gpe_init_data *param)
{
	return gpe_modules_init(p_dev, false, param);
}

enum onu_errorcode gpe_debug_init(struct onu_device *p_dev,
				  const struct gpe_init_data *param)
{
	return gpe_modules_init(p_dev, true, param);
}

extern uint32_t gpe_aging_time_stored;
extern enum onu_errorcode gpe_aging_time_modify_apply(struct onu_device *p_dev,
						      uint32_t aging_time);

enum onu_errorcode
gpe_low_level_modules_enable(struct onu_device *p_dev,
			     const struct gpe_ll_mod_sel *param)
{
	enum onu_errorcode onu_errorcode = ONU_STATUS_OK;
	int i;

	UNUSED_PARAM_DEV;
	/* GPE arbiter is always enabled */
	/* activation sequence, do not change ! */
	if (param->fsqm && fsqm_is_enabled()) {
		ONU_DEBUG_ERR("FSQM enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		fsqm_enable(param->fsqm != 0);
	}

	if (param->iqm && iqm_is_enabled()) {
		ONU_DEBUG_ERR("IQM enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		iqm_enable(param->iqm != 0);
	}

	if (tbm_is_enabled()) {
		ONU_DEBUG_ERR("TBM enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		tbm_enable(1);
	}

	if (param->tmu && tmu_is_enabled()) {
		ONU_DEBUG_ERR("TMU enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		tmu_enable(param->tmu != 0);
	}

	if (param->octrlg && octrlg_is_enabled()) {
		ONU_DEBUG_ERR("OCTRLG enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		octrlg_enable(param->octrlg);
	}

	for (i = ONU_GPE_MAX_ETH_UNI - 1; i >= 0; i--) {
		uint32_t w = param->octrll[ONU_GPE_MAX_ETH_UNI - 1 - i];

		if (w && octrll_is_enabled(i)) {
			ONU_DEBUG_ERR("OCTRLL%d enable failed, already "
				      "enabled!", i);
			onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
		} else {
			octrll_enable(i, w != 0);
		}
	}

	if (param->ictrlg && ictrlg_is_enabled()) {
		ONU_DEBUG_ERR("ICTRLG enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		ictrlg_enable(param->ictrlg);
	}

	for (i = ONU_GPE_MAX_ETH_UNI - 1; i >= 0; i--) {
		uint32_t w = param->ictrll[ONU_GPE_MAX_ETH_UNI - 1 - i];

		if (w && ictrll_is_enabled((uint16_t)i)) {
			ONU_DEBUG_ERR("ICTRLL%d enable failed, already "
				      "enabled!", i);
			onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
		} else {
			ictrll_enable((uint16_t)i, w != 0);
		}
	}

	/* DISPATCHER is always mandatory  */
	if (sce_dispatcher_is_enabled()) {
		ONU_DEBUG_ERR("DISPATCHER enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		sce_dispatcher_enable(true);
	}


	/* MERGER is always mandatory  */
	if (sce_merge_is_enabled()) {
		ONU_DEBUG_ERR("MERGER enable failed, already enabled!");
		onu_errorcode = GPE_STATUS_VALUE_LL_MODULE_ENABLE_ERR;
	} else {
		sce_merge_enable(true);
	}


	if (gpe_aging_time_stored != 0) {
		uint32_t aging = gpe_aging_time_stored;

		gpe_aging_time_stored = 0;
		(void)gpe_aging_time_modify_apply(p_dev, aging);
	}

	((struct onu_control*)p_dev->ctrl)->init = true;

	return onu_errorcode;
}

/** The gpe_cfg_set function is used to provide basic configurations of the
    Packet Engine hardware module.
*/

/** Hardware Programming Details:
   - gem_blk_len:OCTRLG.CFG0.IBS
   - gem_payload_size_max: OCTRLG.CFG1.GEMPLSIZE
   - pdu_size_max_eth: ICTRLG.MAXSIZE0.SIZE
                       and ICTRLL0...3.MAXSIZE0.SIZE
   - pdu_size_max_omci: ICTRLG.MAXSIZE3.SIZE
   - pdu_size_max_ip: ICTRLG.MAXSIZE1.SIZE
   - pdu_size_max_mpls: ICTRLG.MAXSIZE2.SIZE

    dbru_mode:
    - GPE_DBRU_MODE_OFF: Enable DBRu debug mode and set data to a fixed value
      of 0 to ensure that if the OLT sends DBRu requests and the ONT shall be
      non-status-reporting, an all-zero value is reported.
      OCTRLG.DBRUDBG = 0000 0000
      OCTRLG.CFG1.DBRUDBG = 1 (EN)
   - GPE_DBRU_MODE_[others]: Disable DBRu debug mode
      OCTRLG.CFG1.DBRUDBG = 0 (DIS)
*/
enum onu_errorcode gpe_cfg_set(struct onu_device *p_dev,
			       const struct gpe_cfg *param)
{
	uint32_t pdu_sz_max[8] = {0};
	UNUSED_PARAM_DEV;

	if (param->pdu_size_max_eth  >= 9991U) {
		ONU_DEBUG_ASSERT751("gpe_cfg_set", 903, "param->pdu_size_max_eth > ONU_GPE_MAX_ETHERNET_FRAME_LENGTH");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->pdu_size_max_omci >= 1985U) {
		ONU_DEBUG_ASSERT751("gpe_cfg_set", 905, "param->pdu_size_max_omci > ONU_GPE_MAX_OMCI_FRAME_LENGTH + 4");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->pdu_size_max_ip   >= 0x10000U) {
		ONU_DEBUG_ASSERT751("gpe_cfg_set", 907, "param->pdu_size_max_ip > ONU_GPE_MAX_IP_FRAME_LENGTH");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->pdu_size_max_mpls >= 0x10000U) {
		ONU_DEBUG_ASSERT751("gpe_cfg_set", 909, "param->pdu_size_max_mpls > ONU_GPE_MAX_MPLS_FRAME_LENGTH");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* gem_blk_len:OCTRLG.CFG0.IBS,
	   gem_payload_size_max: OCTRLG.CFG1.GEMPLSIZE */
	octrlg_config_set(param->gem_blk_len, param->gem_payload_size_max);

	/* pdu_size_max_eth: ICTRLG.MAXSIZE0.SIZE
                        and ICTRLL0...3.MAXSIZE0.SIZE

	   pdu_size_max_omci: ICTRLG.MAXSIZE3.SIZE
	   pdu_size_max_ip: ICTRLG.MAXSIZE1.SIZE
	   pdu_size_max_mpls: ICTRLG.MAXSIZE2.SIZE */
	pdu_sz_max[0] = param->pdu_size_max_eth;
	pdu_sz_max[1] = param->pdu_size_max_ip;
	pdu_sz_max[2] = param->pdu_size_max_mpls;
	pdu_sz_max[3] = param->pdu_size_max_omci;

	ictrlg_pdu_size_set(pdu_sz_max);

	/* GPE_DBRU_MODE_OFF: Enable DBRu debug mode and set data to a fixed
	   value of 0 to ensure that if the OLT sends DBRu requests and the ONT
	   shall be non-status-reporting, an all-zero value is reported.
	   OCTRLG.DBRUDBG = 0000 0000
	   OCTRLG.CFG1.DBRUDBG = 1 (EN)

	   GPE_DBRU_MODE_<others>: Disable DBRu debug mode
	   OCTRLG.CFG1.DBRUDBG = 0 (DIS) */
	octrlg_dbru_mode_dbg_set(param->dbru_dbg_mode);

	octrlg_dbru_debug_set(0, 0, 0);

	return ONU_STATUS_OK;
}

/** Hardware Programming Details:
    For gpe_cfg_get hardware programming details see gpe_cfg_set.
*/
enum onu_errorcode gpe_cfg_get(struct onu_device *p_dev, struct gpe_cfg *param)
{
	uint32_t pdu_sz_max[8] = {0};

	UNUSED_PARAM_DEV;
	octrlg_config_get(&param->gem_blk_len, &param->gem_payload_size_max);

	ictrlg_pdu_size_get(pdu_sz_max);
	param->pdu_size_max_eth = pdu_sz_max[0];
	param->pdu_size_max_ip = pdu_sz_max[1];
	param->pdu_size_max_mpls = pdu_sz_max[2];
	param->pdu_size_max_omci = pdu_sz_max[3];

	octrlg_dbru_mode_dbg_get(&param->dbru_dbg_mode);

	param->aging_time = gpe_aging_time_stored;

	return ONU_STATUS_OK;
}

/** The gpe_status_get function provides a summary of status information that
    is available for the Packet Engine hardware module.
*/
/** Hardware Programming Details:
    The status information is read from the following hardware registers:
     -
     \todo define GPE status registers/memories
*/
enum onu_errorcode gpe_status_get(struct onu_device *p_dev,
				  struct gpe_status *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memset(param, 0, sizeof(struct gpe_status));

	octrlg_dbru_mode_get(&param->dbru_mode);

	param->ssb_size = (uint32_t)(gpe_fsqm_llt_max_store - gpe_fsqm_llt_min_store);
	param->num_pe = ctrl->num_pe;
	param->flags = 1;
	param->olt_type = gpe_olt_type_store;

	return ONU_STATUS_OK;
}

int gpe_dbg_channel_activate(struct onu_control *ctrl)
{
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	uint16_t omci = ploam_ctx->omci_port_id;
	uint16_t dbg;
	int err = 0;

	if (omci == 0xFF) {
		ONU_DEBUG_ERR("OMCI GEM port ID not set");
		return -1;
	}

	if (gpe_dbg_channel_port_id != 0xFFFF)
		err = gem_port_remove(gpe_dbg_channel_port_id);

	if (gpe_olt_type_store == 1) {
		dbg = (uint16_t)(omci + 0xFBA);
	} else if (gpe_olt_type_store == 2) {
		dbg = (uint16_t)(0x7FC - omci);
	} else {
		ONU_DEBUG_MSG("Skip Debug Channel connection");
		return 0;
	}

	if (dbg >= 0x1000) {
		ONU_DEBUG_ERR("Invalid Debug channel GEM port ID %hu", dbg);
		return -1;
	}

	err |= gtc_port_id_type_set(dbg, 0);
	err |= gtc_port_id_enable(dbg, true);
	err |= ictrlg_gem_port_set(dbg, false, false, 0xFE,
				   GPE_DIRECTION_BIDIRECTIONAL);
	err |= octrlg_gem_port_set(dbg, 0xFE, GPE_DIRECTION_BIDIRECTIONAL);

	gpe_dbg_channel_port_id = dbg;

	if (err != 0) {
		ONU_DEBUG_ERR("Activate new Debug Channel connection failed");
		return -1;
	}

	ONU_DEBUG_MSG("Activate new Debug Channel connection %d", dbg);

	return 0;
}

int gpe_dbg_channel_deactivate(struct onu_control *ctrl)
{
	(void)ctrl;

	if (gpe_dbg_channel_port_id != 0xFFFF) {
		if (gem_port_remove(gpe_dbg_channel_port_id) != 0)
			ONU_DEBUG_ERR("GEM port ID %hu remove failed",
				      gpe_dbg_channel_port_id);
	}

	gpe_dbg_channel_port_id = 0xFFFF;

	ONU_DEBUG_MSG("Deactivate Debug Channel connection");

	return 0;
}

/** The gpe_arbiter_get function is used to get an the setting of
    the GPE arbiter
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_arbiter_get(struct onu_device *p_dev,
				   struct gpe_arbiter *param)
{
	uint32_t i;

	if (sys_gpe_hw_is_activated(SYS_GPE_ACT_ARB_SET) == 0)
		return GPE_STATUS_NOT_AVAILABLE;

	for (i = 0; i < 16; i++)
		param->data_25g[i] = gpearb_r32(pid[i]);

	param->arb_mode = arbiter_mode;

	return ONU_STATUS_OK;
}

/** The gpe_arbiter_set function is used to set a configuration
    for the GPE arbiter
*/
/** Hardware Programming Details
*/
enum onu_errorcode gpe_arbiter_set(struct onu_device *p_dev,
				   const struct gpe_arbiter *param)
{
	UNUSED_PARAM_DEV;

	if (param->arb_mode < ARB_MODE_NA || param->arb_mode > ARB_MODE_GIG2_5) {
		ONU_DEBUG_ASSERT751("gpe_arbiter_set", 1018, "param->arb_mode < ARB_MODE_NA || param->arb_mode > ARB_MODE_GIG2_5");
		return ONU751_VALUE_RANGE_ERR;
	}

	gpearb_init(param->arb_mode);

	return ONU_STATUS_OK;
}

/** The gpe_gem_port_add function is used to add a GEM port to the system.
*/
/** Hardware Programming Details
    Each GEM Port is identified by its 12-bit GEM Port ID. The hardware supports
    up to 256 GEM Ports at a time and identifies these by an 8-bit GEM Port
    Index (GPIX).
    The relationship between GEM Port ID and GEM Port Index must
    be unambiguous within the complete system, although the data is held in the
    software and at several locations in the hardware.

    \remark At no time a Port ID may be connected with more than one Port Index
            or the same index be used for different Port IDs in different parts
            of the hardware.

    - GPE/SCE:    The GEM Port Upstream Table is addressed by the 8-bit GEM Port
                  Index and holds up to 256 GEM Port ID validity
                  information bits and some other data). This table must be
                  updated each time a GEM Port ID is added.
                  The generic table access function is used to configure the
                  table.

    \note
    The gem_port_index is managed internally and can not be passed from OMCI
*/
enum onu_errorcode gpe_gem_port_add(struct onu_device *p_dev,
				    const struct gpe_gem_port *in,
				    struct gpe_gem_port *out)
{
	uint32_t valid = false;

	UNUSED_PARAM_DEV;

	if (in->gem_port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ASSERT751("gpe_gem_port_add", 1035, "in->gem_port_id >= ONU_GPE_MAX_GEM_PORT_ID");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->gem_port_id = in->gem_port_id;

	if (gem_port_add(in->gem_port_id,
			 in->gem_port_is_omci,
			 in->gem_port_is_mc,
			 in->data_direction) != 0)
		return GPE_STATUS_NOT_AVAILABLE;

	/* - re-use the encryption settings here
	   - it could be already be configured by PLOAM message
	   - don't overwrite from user space
	*/
	if (gtc_port_id_enable(in->gem_port_id, true) != 0)
		return ONU751_VALUE_RANGE_ERR;

	if (ictrlg_gem_port_get(out->gem_port_id,
				&out->gem_port_enable,
				&out->gem_port_is_omci,
				&out->gem_port_is_mc,
				&out->gem_port_index,
				&out->data_direction) != 0)
		return GPE_STATUS_NOT_AVAILABLE;

	if (gtc_port_id_get(out->gem_port_id,
			    &valid, &out->encryption_enable) != 0)
		return ONU751_VALUE_RANGE_ERR;


	return ONU_STATUS_OK;
}

/** The gpe_gem_port_set function is used,
    to set a GEM port at a specific GPIX entry.
*/
enum onu_errorcode gpe_gem_port_set(struct onu_device *p_dev,
				    const struct gpe_gem_port *in)
{
	UNUSED_PARAM_DEV;

	if (in->gem_port_id >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ASSERT751("gpe_gem_port_set", 1076, "in->gem_port_id >= ONU_GPE_MAX_GEM_PORT_ID");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->gem_port_index >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_gem_port_set", 1077, "in->gem_port_index >= ONU_GPE_MAX_GPIX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (ictrlg_gem_port_set(in->gem_port_id,
				in->gem_port_is_omci,
				in->gem_port_is_mc,
				in->gem_port_index,
				in->data_direction) != 0)
		return GPE_STATUS_NOT_AVAILABLE;

	if (octrlg_gem_port_set(in->gem_port_id,
				in->gem_port_index,
				in->data_direction) != 0)
		return GPE_STATUS_NOT_AVAILABLE;

	if (gtc_port_id_encryption_set(in->gem_port_id,
		in->encryption_enable) != 0)
		return ONU751_VALUE_RANGE_ERR;

	if (gtc_port_id_enable(in->gem_port_id, true) != 0)
		return ONU751_VALUE_RANGE_ERR;

	return ONU_STATUS_OK;
}

/** The gpe_gem_port_delete function is used to remove a GEM port.
*/
/** Hardware Programming Details
    This function performs the inverse action of gpe_gem_port_add.
    The required hardware actions are:

    - GPE/SCE: Mark the GEM Port Index invalid in the GEM Port Upstream
               Table.

    \note
    The gem_port_index is managed internally and can not be passed from OMCI
*/
enum onu_errorcode gpe_gem_port_delete(	struct onu_device *p_dev,
					const struct gem_port_id *param)
{
	UNUSED_PARAM_DEV;

	if (param->val >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ASSERT751("gpe_gem_port_delete", 1106, "param->val >= ONU_GPE_MAX_GEM_PORT_ID");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (gem_port_remove(param->val) != 0)
		return GPE_STATUS_NOT_AVAILABLE;

	return ONU_STATUS_OK;
}

/** The gpe_gem_port_get function is used to report for a GEM port ID.
*/
/** Hardware Programming Details

    \note
    The gem_port_index is managed internally and can not be passed from OMCI
*/
enum onu_errorcode gpe_gem_port_get(struct onu_device *p_dev,
				    const struct gem_port_id *in,
				    struct gpe_gem_port *out)
{
	uint32_t valid = false;

	UNUSED_PARAM_DEV;

	if (in->val >= ONU_GPE_MAX_GEM_PORT_ID) {
		ONU_DEBUG_ASSERT751("gem_port_get", 1119, "gem_port_id >= ONU_GPE_MAX_GEM_PORT_ID");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->gem_port_id = in->val;

	if (ictrlg_gem_port_get(in->val,
				&out->gem_port_enable,
				&out->gem_port_is_omci,
				&out->gem_port_is_mc,
				&out->gem_port_index,
				&out->data_direction) != 0) {
		out->encryption_enable = false;
		return GPE_STATUS_NOT_AVAILABLE;
	}
	(void)gtc_port_id_get(in->val, &valid, &out->encryption_enable);

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_tcont_create(struct onu_device *p_dev,
				 const struct gpe_tcont_cfg *param)
{
	enum onu_errorcode ret;
	struct gpe_sched_create sched;
	struct gpe_scheduler_idx in;

	if (param->epn >= ONU_GPE_MAX_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_tcont_create", 1155, "param->epn >= ONU_GPE_MAX_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&sched, 0x00, sizeof(sched));

	in.index = ONU_GPE_SCHEDULER_INDEX_TCONT + param->epn;
	ret = gpe_scheduler_get(p_dev, &in, &sched);
	if(ret != ONU_STATUS_OK)
		return ret;

	if(sched.use_tcont == false) {
		memset(&sched, 0x00, sizeof(sched));
		sched.index = ONU_GPE_SCHEDULER_INDEX_TCONT + param->epn;
		sched.scheduler_id = 0;
		sched.scheduler_policy = (enum gpe_policy) param->policy;
		sched.use_regular = 1;
		sched.priority_weight = 0;
		sched.level = 0;
		sched.port_idx = param->epn;
		sched.use_tcont = true;
		ret = gpe_scheduler_create(p_dev, &sched);
		if (ret == ONU_STATUS_OK) {
			struct gpe_epn egress_port;
			egress_port.epn = param->epn;
			ret = gpe_egress_port_enable(p_dev, &egress_port);
		}
	}

	return ret;
}

/** The gpe_tcont_set function is used to add Allocation ID information to
    the T-CONT table.
*/
enum onu_errorcode gpe_tcont_set(struct onu_device *p_dev,
				 const struct gpe_tcont *param)
{
	UNUSED_PARAM_DEV;

	if (param->alloc_id >= ONU_GPE_MAX_ALLOCATION_ID) {
		ONU_DEBUG_ASSERT751("gpe_tcont_set", 1193, "param->alloc_id >= ONU_GPE_MAX_ALLOCATION_ID");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->tcont_idx >= ONU_GPE_MAX_TCONT) {
		ONU_DEBUG_ASSERT751("gpe_tcont_set", 1194, "param->tcont_idx >= ONU_GPE_MAX_TCONT");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->reg_egress_port != 127 &&
	   param->reg_egress_port > ONU_GPE_MAX_ANI_TMU_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_tcont_set", 1197, "param->reg_egress_port != 127 && param->reg_egress_port > ONU_GPE_MAX_ANI_TMU_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->pre_egress_port != 127 &&
	    param->pre_egress_port > ONU_GPE_MAX_ANI_TMU_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_tcont_set", 1200, "param->pre_egress_port != 127 && param->pre_egress_port > ONU_GPE_MAX_ANI_TMU_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	octrlg_tcont_set(param->tcont_idx, param->alloc_id);
	octrlg_epn_set(param->tcont_idx, param->reg_egress_port,
		       param->pre_egress_port);
	gtc_tcont_set(param->tcont_idx, param->alloc_id);

	if (param->reg_egress_port != 127) {
		gpe_enqueue_enable(p_dev->ctrl, param->reg_egress_port, true);
	}

	return ONU_STATUS_OK;
}

/** The gpe_tcont_get function is used to evaluate the tcont
    parameters.
*/
enum onu_errorcode gpe_tcont_get(struct onu_device *p_dev,
				 const struct tcont_index *in,
				 struct gpe_tcont *out)
{
	uint32_t  repn, pepn;
	uint32_t  alloc_id;
	bool      used;
	UNUSED_PARAM_DEV;
	ONU_DEBUG_MSG("gpe_tcont_get tcont %d", in->tcont_idx);

	out->tcont_idx = in->tcont_idx;

	if (in->tcont_idx >= ONU_GPE_MAX_TCONT) {
		ONU_DEBUG_ASSERT751("gpe_tcont_get", 1229, "in->tcont_idx >= ONU_GPE_MAX_TCONT");
		return ONU751_VALUE_RANGE_ERR;
	}
	gtc_tcont_get(in->tcont_idx, &alloc_id, &used);
	if (octrlg_epn_get(in->tcont_idx, &repn, &pepn) != 0)
		return GPE_STATUS_NOT_AVAILABLE;
	out->pre_egress_port = pepn;
	out->reg_egress_port = repn;
	out->alloc_id = used? alloc_id:0xFF;

	return ONU_STATUS_OK;
}

static enum onu_errorcode gpe_tcont_shutdown(struct onu_device *p_dev,
										const uint32_t tcont_idx)
{
	uint32_t alloc_id;
	uint32_t  repn, pepn;
	bool used;

	gtc_tcont_get(tcont_idx, &alloc_id, &used);

	if (!used)
		return ONU_STATUS_OK;

	if (octrlg_epn_get(tcont_idx, &repn, &pepn) != 0)
		return GPE_STATUS_NOT_AVAILABLE;
	if (repn == 127)
		goto GPE_TCONT_SHUTDOWN;
	gpe_enqueue_enable(p_dev->ctrl, repn, false);

GPE_TCONT_SHUTDOWN:
	if (gtc_tcont_delete(tcont_idx) != 0)
		return GTC_STATUS_NOT_AVAILABLE;
	if (octrlg_epn_set(tcont_idx, 127, 127) != 0)
		return GTC_STATUS_NOT_AVAILABLE;
	if (octrlg_tcont_alloc_id_delete(alloc_id) != 0)
		return GPE_STATUS_NOT_AVAILABLE;

	return ONU_STATUS_OK;
}

/** The gpe_tcont_delete function is used to remove a T-CONT ID for a given
    T-CONT index from the T-CONT table.
*/
enum onu_errorcode gpe_tcont_delete(struct onu_device *p_dev,
				    const struct tcont_index *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	if (param->tcont_idx >= ONU_GPE_MAX_TCONT) {
		ONU_DEBUG_ASSERT751("gpe_tcont_delete", 1279, "param->tcont_idx >= ONU_GPE_MAX_TCONT");
		return ONU751_VALUE_RANGE_ERR;
	}


	if(param->tcont_idx == OMCI_TCIX) {
		if (octrlg_epn_set(param->tcont_idx, 127, ONU_GPE_OMCI_EGRESS_PORT) != 0)
			return GTC_STATUS_NOT_AVAILABLE;
	} else {
		ret = gpe_tcont_shutdown(p_dev, param->tcont_idx);
	}

	return ret;
}

/** The gpe_egress_port_create function is used to connect a UNI port
    (LAN port) or a T-CONT with a TMU egress port.
*/
/** Hardware Programming Details

    Assume scheduler blocks for the egress ports to be created
    have been created beforehand.

    call ll driver functions:
    octrll_port_set
    octrlg_epn_set
    tmu_egress_port_link_set
*/
enum onu_errorcode gpe_egress_port_create(struct onu_device *p_dev,
					  const struct gpe_eport_create *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	UNUSED_PARAM_DEV;

	if (param->is_uni) {
		if (param->index >= ONU_GPE_MAX_ETH_UNI + ONU_GPE_MAX_VUNI) {
			ONU_DEBUG_ASSERT751("gpe_egress_port_create", 1304, "param->index >= (ONU_GPE_MAX_VUNI + ONU_LAN_LPORT_MAX)");
			return ONU751_VALUE_RANGE_ERR;
		}
	} else if (param->index >= ONU_GPE_MAX_TCONT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_create", 1321, "param->index >= ONU_GPE_MAX_TCONT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->is_uni) {
		int uni_ok;
		if (param->index < ONU_GPE_MAX_ETH_UNI)
			uni_ok = (octrll_port_set(ONU_GPE_MAX_ETH_UNI - 1 - param->index,
						  param->regular_epn) == 0);
		else
			uni_ok = 1;	/* VUNI (4-7): no OCTRLL, TMU-only */
		if (uni_ok) {
			if (tmu_egress_port_link_set(param->regular_epn,
						     param->regular_sbid) != 0)
				ret = ONU_STATUS_ERR;
		} else {
			ret = ONU_STATUS_ERR;
		}
	} else {
		if (octrlg_epn_set(param->index, param->regular_epn,
				   param->preempting_epn) == 0) {
			if (tmu_egress_port_link_set(param->regular_epn,
						     param->regular_sbid) != 0 ||
			    tmu_egress_port_link_set(param->preempting_epn,
						     param->preempting_sbid) != 0)
				ret = ONU_STATUS_ERR;
		} else {
			ret = ONU_STATUS_ERR;
		}
	}

	return ret;
}

enum onu_errorcode gpe_egress_port_get(struct onu_device *p_dev,
				       const struct gpe_epn *in,
				       struct gpe_eport_create *out)
{
	uint32_t epe, sbid;
	uint32_t in_epn = in->epn, epn, pepn;
	int ret;
	uint32_t i;
	UNUSED_PARAM_DEV;

	if (in_epn >= ONU_GPE_MAX_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_get", 1350, "in_epn >= ONU_GPE_MAX_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->is_uni = false;
	out->index = 0xFF;
	out->regular_epn = 0xFF;
	out->preempting_epn = 0xFF;
	out->preempting_sbid = 0xFF;
	out->regular_sbid = 0xFF;

	/* check whether EPN belongs to LAN */
	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		ret = octrll_port_get(ONU_GPE_MAX_ETH_UNI - 1 - i, &epn);
		if (ret)
			return ONU_STATUS_ERR;

		if (epn == in_epn) {
			out->is_uni = true;
			out->index = (uint8_t)i;
			out->regular_epn = epn;
			break;
		}
	}

	/* check whether EPN belongs to "virtual" LAN */
	if (out->is_uni == false) {
		if (in_epn == ONU_GPE_EPN_VUNI0 ||
		    in_epn == ONU_GPE_EPN_VUNI1 ||
		    in_epn == ONU_GPE_EPN_VUNI2 ||
		    in_epn == ONU_GPE_EPN_VUNI3) {
			out->is_uni = true;
			out->index = ONU_GPE_MAX_ETH_UNI
				+ in_epn - ONU_GPE_EPN_VUNI0;
			out->regular_epn = in_epn;
		}
	}

	/* check whether EPN belongs to ANI */
	if (out->is_uni == false) {
		for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
			ret = octrlg_epn_get((uint8_t)i, &epn, &pepn);
			if (ret)
				return ONU_STATUS_ERR;

			if (in_epn == epn || in_epn == pepn) {
				out->is_uni = false;
				out->index = (uint8_t)i;
				out->regular_epn = epn;
				out->preempting_epn = pepn;

				if (tmu_epmt_read(out->preempting_epn, &epe, &sbid) != 0)
					return ONU_STATUS_ERR;
				out->preempting_sbid = (uint8_t)sbid;

				break;
			}
		}
	}

	if (out->regular_epn != 0xFF) {
		if (tmu_epmt_read(out->regular_epn, &epe, &sbid) != 0)
			return ONU_STATUS_ERR;
		out->regular_sbid = (uint8_t)sbid;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_port_index_get(struct onu_device *p_dev,
				      const struct gpe_egress_port *in,
				      struct gpe_eport_create *out)
{
	uint32_t epe, sbid;
	UNUSED_PARAM_DEV;

	if (in->is_uni) {
		if (in->index >= ONU_GPE_MAX_ETH_UNI) {
			ONU_DEBUG_ASSERT751("gpe_port_index_get", 1427, "in->index >= ONU_GPE_LAN_MAX");
			return ONU751_VALUE_RANGE_ERR;
		}
		if (octrll_port_get(ONU_GPE_MAX_ETH_UNI - 1 - in->index,
				    &out->regular_epn) != 0)
			return ONU_STATUS_ERR;
	} else {
		if (in->index >= ONU_GPE_MAX_TCONT) {
			ONU_DEBUG_ASSERT751("gpe_port_index_get", 1432, "in->index >= ONU_GPE_MAX_TCONT");
			return ONU751_VALUE_RANGE_ERR;
		}
		if (octrlg_epn_get(in->index, &out->regular_epn,
				   &out->preempting_epn) != 0)
			return ONU_STATUS_ERR;
	}
	if (tmu_epmt_read(out->regular_epn, &epe, &sbid) != 0)
		return ONU_STATUS_ERR;
	out->regular_sbid = (uint8_t)sbid;

	if (!in->is_uni) {
		if (tmu_epmt_read(out->preempting_epn, &epe, &sbid) != 0)
			return ONU_STATUS_ERR;
		out->preempting_sbid = (uint8_t)sbid;
	}
	out->index = in->index;
	out->is_uni = in->is_uni;

	return ONU_STATUS_OK;
}

/** The gpe_egress_port_delete function is used to remove the link between a TMU
    egress port and the ANI / UNI egress port.
*/
enum onu_errorcode gpe_egress_port_delete(struct onu_device *p_dev,
					  const struct gpe_egress_port *param)
{
	UNUSED_PARAM_DEV;

	if (!param->is_uni && param->index >= ONU_GPE_MAX_TCONT_PORT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_delete", 1460, "!param->is_uni && param->index >= ONU_GPE_MAX_TCONT_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_egress_port_link_set(param->index, 0x3F) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_NOT_IMPLEMENTED;
}


/** The gpe_egress_port_cfg_set function is used to configure an egress port.
*/
/** Hardware Programming Details

*/
enum onu_errorcode
gpe_egress_port_cfg_set(struct onu_device *p_dev,
			const struct gpe_egress_port_cfg *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct tmu_egress_port_thr epth;

	UNUSED_PARAM_DEV;

	if (param->epn >= ONU_GPE_MAX_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_cfg_set", 1479, "param->epn >= ONU_GPE_MAX_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_egress_port_enable(param->epn, param->enable) != 0)
		return ONU_STATUS_ERR;

	epth.epth[0] = param->egress_port_threshold_max;
	epth.epth[1] = param->egress_port_threshold_green;
	epth.epth[2] = param->egress_port_threshold_yellow;
	epth.epth[3] = param->egress_port_threshold_red;
	if (tmu_egress_port_tail_drop_thr_set(param->epn, &epth) != 0)
		return ONU_STATUS_ERR;

	return ret;
}

enum onu_errorcode gpe_egress_port_cfg_get(struct onu_device *p_dev,
					   const struct gpe_epn *in,
					   struct gpe_egress_port_cfg *out)
{
	struct tmu_egress_port_thr epth;
	bool ena;
	UNUSED_PARAM_DEV;

	if (in->epn >= ONU_GPE_MAX_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_cfg_get", 1503, "in->epn >= ONU_GPE_MAX_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_egress_port_tail_drop_thr_get(in->epn, &epth) != 0 ||
	    tmu_is_egress_port_enabled(in->epn, &ena) != 0)
		return ONU_STATUS_ERR;

	out->enable			  = ena;
	out->egress_port_threshold_max	  = epth.epth[0];
	out->egress_port_threshold_green  = epth.epth[1];
	out->egress_port_threshold_yellow = epth.epth[2];
	out->egress_port_threshold_red	  = epth.epth[3];
	out->epn = in->epn;

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_egress_port_status_get(struct onu_device *p_dev,
			   const struct gpe_epn *in,
			   struct gpe_egress_port_status *param)
{
	struct tmu_egress_port_status epot;

	UNUSED_PARAM_DEV;

	if (in->epn >= ONU_GPE_MAX_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_status_get", 1530, "in->epn >= ONU_GPE_MAX_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_egress_port_seg_occupancy_get(in->epn, epot.epoc) != 0)
		return ONU_STATUS_ERR;

	param->egress_port_occupancy_max    = epot.epoc[0];
	param->egress_port_occupancy_green  = epot.epoc[1];
	param->egress_port_occupancy_yellow = epot.epoc[2];
	param->egress_port_occupancy_red    = epot.epoc[3];

	param->epn = in->epn;

	return ONU_STATUS_OK;
}

/** The gpe_backpressure_cfg_set function is used to configure the
    backpressure (flow control) behavior of a LAN port.
*/
enum onu_errorcode
gpe_backpressure_cfg_set(struct onu_device *p_dev,
			 const struct gpe_backpressure_cfg *param)
{
	struct iqm_iqt_entry bkp;
	int iqn;
	UNUSED_PARAM_DEV;

	for (iqn = 0; iqn < 4; iqn++) {
		iqm_iqueue_cfg_get(iqn, &bkp);
		bkp.qbth = param->lan_queue_backpressure_high[iqn];
		bkp.qbtl = param->lan_queue_backpressure_low[iqn];
		iqm_iqueue_cfg_set(iqn, &bkp);
	}

	fsqm_free_segment_threshold_set(&param->free_segment_threshold[0]);

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_backpressure_cfg_get(struct onu_device *p_dev,
					    struct gpe_backpressure_cfg *param)
{
	struct iqm_iqt_entry bkp;
	int iqn;

	UNUSED_PARAM_DEV;
	for (iqn = 0; iqn < 4; iqn++) {
		iqm_iqueue_cfg_get(iqn, &bkp);
		param->lan_queue_backpressure_high[iqn] = bkp.qbth;
		param->lan_queue_backpressure_low[iqn] = bkp.qbtl;
	}

	fsqm_free_segment_threshold_get(&param->free_segment_threshold[0]);

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_ingress_queue_cfg_get(struct onu_device *p_dev,
					     const struct gpe_iqueue *in,
					     struct gpe_iqueue_cfg *out)
{
	struct iqm_iqt_entry iqm_cfg;
	UNUSED_PARAM_DEV;

	if (in->index >= ONU_GPE_MAX_INGRESS_QUEUES) {
		ONU_DEBUG_ASSERT751("gpe_ingress_queue_cfg_get", 1598, "in->index >= ONU_GPE_MAX_INGRESS_QUEUES");
		return ONU751_VALUE_RANGE_ERR;
	}

	iqm_iqueue_cfg_get(in->index, &iqm_cfg);

	out->index = in->index;
	out->qe	   = iqm_cfg.qe;
	out->qb	   = iqm_cfg.qb;
	out->qdth  = (iqm_cfg.qdth)<<3;
	out->qrth  = (iqm_cfg.qrth)<<3;
	out->qbth  = (iqm_cfg.qbth)<<3;
	out->qbtl  = (iqm_cfg.qbtl)<<3;
	out->tmask = iqm_cfg.tmask;

	return ONU_STATUS_OK;
}

/** The gpe_ingress_queue_cfg_set function is used to set the
    configuration of an ingress queue.
*/
enum onu_errorcode gpe_ingress_queue_cfg_set(struct onu_device *p_dev,
					     const struct gpe_iqueue_cfg *param)
{
	struct iqm_iqt_entry iqm_cfg;
	UNUSED_PARAM_DEV;

	if (param->index >= ONU_GPE_MAX_INGRESS_QUEUES) {
		ONU_DEBUG_ASSERT751("gpe_ingress_queue_cfg_set", 1623, "param->index >= ONU_GPE_MAX_INGRESS_QUEUES");
		return ONU751_VALUE_RANGE_ERR;
	}

	iqm_iqueue_cfg_get(param->index, &iqm_cfg);
	iqm_cfg.qe    = param->qe;
	iqm_cfg.qb    = param->qb;
	iqm_cfg.qdth  = (param->qdth)>>3;
	iqm_cfg.qrth  = (param->qrth)>>3;
	iqm_cfg.qbth  = (param->qbth)>>3;
	iqm_cfg.qbtl  = (param->qbtl)>>3;
	iqm_cfg.tmask = param->tmask;
	iqm_iqueue_cfg_set(param->index, &iqm_cfg);

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_ingress_queue_status_get(struct onu_device *p_dev,
						const struct gpe_iqueue *in,
						struct gpe_iqueue_status *out)
{

	struct iqm_iqt_entry iq_stat;
	UNUSED_PARAM_DEV;

	if (in->index >= ONU_GPE_MAX_INGRESS_QUEUES) {
		ONU_DEBUG_ASSERT751("gpe_ingress_queue_status_get", 1649, "in->index >= ONU_GPE_MAX_INGRESS_QUEUES");
		return ONU751_VALUE_RANGE_ERR;
	}

	iqm_iqueue_status_get(in->index, &iq_stat);

	out->index = in->index;

	out->qf    = iq_stat.qf;
	out->bp    = iq_stat.bp;
	out->pocc  = iq_stat.pocc;
	out->qocc  = iq_stat.qocc;
	out->qdc   = iq_stat.qdc;
	out->tick  = iq_stat.tick;

	return ONU_STATUS_OK;
}

static uint8_t gpe_equeue_iwgt_stale[ONU_GPE_MAX_EGRESS_QUEUES];

/** The gpe_egress_queue_create function is used to assign the scheduler and
      egress port to an egress queue.
*/
enum onu_errorcode
gpe_egress_queue_create(struct onu_device *p_dev,
			const struct gpe_equeue_create *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct tmu_sched_blk_in_link sblink;
	uint32_t old_sbin, old_idx = 0;
	bool old_link = false, old_leaf = false;
	uint16_t idx, scheduler_input;
	uint8_t leaf;
	int ret;

	ONU_DEBUG_MSG("gpe_egress_queue_create %d %d %d",
		      param->index,
		      param->scheduler_input,
		      param->egress_port_number);

	if (param->index >= EGRESS_QUEUE_ID_MAX ||
	    param->egress_port_number >= ONU_GPE_MAX_EGRESS_PORT ||
	    param->scheduler_input >= ONU_GPE_MAX_SCHEDULER * 8) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_create", 1687, "param->index >= ONU_TMU_EGRESS_QUEUE_ID_MAX || param->egress_port_number >= ONU_TMU_EGRESS_PORT_ID_MAX || param->scheduler_input >= ONU_TMU_SCHEDULER_BLOCK_INPUT_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* not allowed if TMU is enabled */
	if (tmu_is_enabled())
		return ONU_STATUS_OK;

	scheduler_input = param->scheduler_input;
	idx = param->scheduler_input >> 3;
	if (idx >= ONU_GPE_MAX_SCHEDULER) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_create", 1696, "idx >= ONU_TMU_SCHEDULER_BLOCK_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (ctrl->gpe_sched_track[idx].in_use == 0)
		return GPE_STATUS_NOT_AVAILABLE;

	if (tmu_qsmt_read(param->index, &old_sbin) != 0)
		return ONU_STATUS_ERR;
	old_sbin &= TMU_QSMT_SBIN_MASK;
	if (old_sbin != NULL_SCHEDULER_INPUT_ID) {
		old_idx = old_sbin >> 3;
		if (old_idx < ONU_GPE_MAX_SCHEDULER &&
		    ctrl->gpe_sched_track[old_idx].in_use) {
			if (tmu_sched_blk_in_link_get(old_sbin, &sblink) != 0)
				return ONU_STATUS_ERR;
			if (sblink.sit == 0 && sblink.qsid == param->index) {
				old_link = true;
				old_leaf = ctrl->gpe_sched_track[old_idx].policy ==
					   GPE_POLICY_WRR;
			}
		}
	}
	if (old_leaf && old_idx == idx)
		ctrl->gpe_sched_track[idx].leaf_mask &= ~(1u << (old_sbin & 7));

	if (ctrl->gpe_sched_track[idx].policy == GPE_POLICY_WRR) {
		scheduler_input &= ~7;
		ret = gpe_scheduler_free_input_get(ctrl, idx, &leaf);
		if (ret < 0)
			return GPE_STATUS_NOT_AVAILABLE;
		scheduler_input |= leaf;
	}

	if (old_leaf && old_idx != idx)
		ctrl->gpe_sched_track[old_idx].leaf_mask &=
			~(1u << (old_sbin & 7));
	if (old_link && old_sbin != scheduler_input)
		if (tmu_sched_blk_in_enable(old_sbin, false) != 0)
			return ONU_STATUS_ERR;

	if (tmu_egress_queue_create(param->index, scheduler_input,
				    param->egress_port_number) != 0)
		return ONU_STATUS_ERR;
	gpe_equeue_iwgt_stale[param->index] = 1;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_egress_queue_get(struct onu_device *p_dev,
					const struct gpe_equeue *in,
					struct gpe_equeue_create *out)
{
	uint32_t sbin, epn;

	UNUSED_PARAM_DEV;

	if (in->index >= EGRESS_QUEUE_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_get", 1744, "in->index >= ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_qsmt_read(in->index, &sbin) != 0 ||
	    tmu_qemt_read(in->index, &epn) != 0)
		return ONU_STATUS_ERR;

	out->index = in->index;
	out->egress_port_number = epn;
	out->scheduler_input = sbin;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_egress_queue_delete(struct onu_device *p_dev,
					   const struct gpe_equeue *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct tmu_sched_blk_in_link sblink;
	uint32_t sbin, idx;

	if (param->index >= EGRESS_QUEUE_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_delete", 1761, "param->index >= ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* not allowed if TMU is enabled */
	if (tmu_is_enabled())
		return ONU_STATUS_OK;

	if (tmu_qsmt_read(param->index, &sbin) != 0)
		return ONU_STATUS_ERR;
	sbin &= TMU_QSMT_SBIN_MASK;
	if (sbin != NULL_SCHEDULER_INPUT_ID) {
		idx = sbin >> 3;
		if (idx < ONU_GPE_MAX_SCHEDULER &&
		    ctrl->gpe_sched_track[idx].in_use) {
			if (tmu_sched_blk_in_link_get(sbin, &sblink) != 0)
				return ONU_STATUS_ERR;
			if (sblink.sit == 0 && sblink.qsid == param->index) {
				if (ctrl->gpe_sched_track[idx].policy ==
				    GPE_POLICY_WRR)
					ctrl->gpe_sched_track[idx].leaf_mask &=
						~(1u << (sbin & 7));
				if (tmu_sched_blk_in_enable(sbin, false) != 0)
					return ONU_STATUS_ERR;
			}
		}
	}

	if (tmu_qemt_write(param->index, EPNNULL_EGRESS_PORT_ID) != 0 ||
	    tmu_qsmt_write(param->index, NULL_SCHEDULER_INPUT_ID) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

static int gpe_scheduler_queues_weight_refresh(struct onu_control *ctrl,
					       uint32_t scheduler_index)
{
	uint32_t i;
	uint32_t queue_scheduler_index;
	struct tmu_equeue_link equeue_link;
	uint32_t c = 255;
	uint32_t weight;

	for (i = 0; i < ONU_GPE_MAX_EGRESS_QUEUES; i++) {
		if (tmu_equeue_link_get(i, &equeue_link) != 0)
			return ONU_STATUS_ERR;
		queue_scheduler_index = (equeue_link.sbin & ~0x7) >> 3;

		if (queue_scheduler_index != scheduler_index)
			continue;

		if (equeue_link.epn == EPNNULL_EGRESS_PORT_ID)
			continue;

		if (ctrl->gpe_equeue_weight[i] == 0)
			continue;

		if (ctrl->gpe_equeue_weight[i] < c)
			c = ctrl->gpe_equeue_weight[i];
	}

	c *= 1023;

	for (i = 0; i < ONU_GPE_MAX_EGRESS_QUEUES; i++) {
		if (tmu_equeue_link_get(i, &equeue_link) != 0)
			return ONU_STATUS_ERR;
		queue_scheduler_index = (equeue_link.sbin & ~0x7) >> 3;

		if (queue_scheduler_index != scheduler_index)
			continue;

		if (equeue_link.epn == EPNNULL_EGRESS_PORT_ID)
			continue;

		if (ctrl->gpe_equeue_weight[i] == 0)
			continue;

		weight = (c + ctrl->gpe_equeue_weight[i] / 2) /
			ctrl->gpe_equeue_weight[i];

		tmu_sched_blk_in_weight_set(equeue_link.sbin, weight);
	}
	return 0;
}

/** The gpe_egress_queue_cfg_set function is used to configure a priority queue.
*/
/** Hardware Programming Details

   Assumes /ref gpe_scheduler_create has been called beforehand.
   Assumes /ref gpe_egress_queue_create has been called beforehand.

   scheduler_input must not be changed by this command, unless equal to
   NULL_SCHEDULER_INPUT_ID
   egress_port_number must not be changed by this command, unless equal to
   EPNNULL_EGRESS_PORT_ID

   The egress queue parameters are configured through the TMU hardware module.

   The following hardware functions can be configured:
   - index                               -> TMU.QMTC.QID; QMTC.RWS = WR
   - enable                              -> TMU.QTHT0.QE
   - egress_port_number                  -> TMU.QEMT.EPN  (if undefined)
   - scheduler_input                     -> TMU.QSMT.SBIN (if undefined)
   - weight                              -> TMU.SBIT[scheduler_input].IWGT
   - avg_weight                          -> TMU.QOCT0.WQ
   - wred_enable                         -> TMU.QTHT0.DMOD
   - reservation_threshold               -> TMU.QOCT0.QRTH
   - size                                -> TMU.QTHT4.QTTH0
   - drop_threshold_red                  -> TMU.QTHT4.QTTH1
   - drop_threshold_green_max            -> TMU.QTHT2.MATH0
   - drop_threshold_green_min            -> TMU.QTHT1.MITH0
   - drop_threshold_yellow_max           -> TMU.QTHT2.MATH1
   - drop_threshold_yellow_min           -> TMU.QTHT1.MITH1
   - drop_probability_green              -> TMU.QTHT3.SLOPE1
   - drop_probability_yellow             -> TMU.QTHT3.SLOPE0
   - coloring_mode                       -> forward to SCE firmware
   - discard_block_cnt_reset_interval    -> manage in counter SW

   \remarks the thresholds in the driver are expressed in units of
            segments (64 bytes)

   ask scheduler attribute for policy (HOL or WRR)
   HOL:
   strict prio if all inputs on weight 0
   scheduler leaf indicates priority
   select leaf accordingly
   WRR: use weight directle for IWGT
*/
enum onu_errorcode gpe_egress_queue_cfg_set(struct onu_device *p_dev,
					    const struct gpe_equeue_cfg *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct tmu_equeue_drop_params thx;
	struct tmu_equeue_link equeue_link;
	uint32_t scheduler_index;
	uint32_t eq_working[8], eq_shadow[8];
	int eq_i;
	enum onu_errorcode ret;
	int tmu_ret = 0;
	unsigned long eq_lock_flags = 0;

	if (param->index >= EGRESS_QUEUE_ID_MAX ||
	    param->enable > 1 ||
	    param->sbin_enable >1 ||
	    param->weight > 1023 ||
	    param->wred_enable > 1 ||
	    param->avg_weight > 15 ||
	    param->size > 2304 ||
	    param->reservation_threshold > 2304 ||
	    param->drop_threshold_red > 2304 ||
	    param->drop_threshold_green_max > 2304 ||
	    param->drop_threshold_green_min > 2304 ||
	    param->drop_threshold_yellow_max > 2304 ||
	    param->drop_threshold_yellow_min > 2304 ||
	    param->drop_probability_green > 0xFFF ||
	    param->drop_probability_yellow > 0xFFF) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_cfg_set", 1844, "param->index >= ONU_TMU_EGRESS_QUEUE_ID_MAX || param->enable > 1 || param->sbin_enable > 1 || param->weight > 1023 || param->wred_enable > 1 || param->avg_weight > 15 || param->drop_threshold_unassigned > 2304 || param->reservation_threshold > 2304 || param->drop_threshold_red > 2304 || param->drop_threshold_green_max > 2304 || param->drop_threshold_green_min > 2304 || param->drop_threshold_yellow_max > 2304 || param->drop_threshold_yellow_min > 2304 || param->drop_probability_green > 4095 || param->drop_probability_yellow > 4095");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->drop_threshold_green_max < param->drop_threshold_green_min) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_cfg_set", 1847, "param->drop_threshold_green_max < param->drop_threshold_green_min");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->drop_threshold_yellow_max < param->drop_threshold_yellow_min) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_cfg_set", 1849, "param->drop_threshold_yellow_max < param->drop_threshold_yellow_min");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_spin_lock_get(&enqueue_lock, ONU_LOCK_MODE_NONE, &eq_lock_flags);
	{
		uint32_t qemt0;

		if (tmu_qemt_read(param->index, &qemt0) != 0) {
			(onu_spin_lock_release)(&enqueue_lock, ONU_LOCK_MODE_NONE, eq_lock_flags,
						"gpe_egress_queue_cfg_set");
			return ONU_STATUS_ERR;
		}

		for (eq_i = 0; eq_i < 8; eq_i++) {		/* loop 1 */
			ret = gpe_enqueue_row_read(p_dev, (uint32_t)eq_i * 32,
						   &eq_working[eq_i], NULL);
			if (ret != ONU_STATUS_OK) {
				(onu_spin_lock_release)(&enqueue_lock, ONU_LOCK_MODE_NONE, eq_lock_flags,
							"gpe_egress_queue_cfg_set");
				return ret;
			}
			eq_shadow[eq_i] = eq_working[eq_i];
		}

		{
			uint32_t qemt_i;

			if (tmu_qemt_read(param->index, &qemt_i) != 0) {
				(onu_spin_lock_release)(&enqueue_lock, ONU_LOCK_MODE_NONE, eq_lock_flags,
							"gpe_egress_queue_cfg_set");
				return ONU_STATUS_ERR;
			}
			for (eq_i = 0; eq_i < 256; eq_i++)
				if (qemt_i == qemt0)
					eq_shadow[eq_i >> 5] &= ~(1u << (eq_i & 31));
		}

		for (eq_i = 0; eq_i < 8; eq_i++)		/* loop 3 — STOP enqueue */
			if (eq_shadow[eq_i] != eq_working[eq_i]) {
				ret = gpe_enqueue_row_write(p_dev, (uint32_t)eq_i * 32,
							    eq_shadow[eq_i]);
				if (ret != ONU_STATUS_OK) {
					int eq_j;

					for (eq_j = 0; eq_j <= eq_i; eq_j++)
						if (eq_shadow[eq_j] != eq_working[eq_j])
							(void)gpe_enqueue_row_write(p_dev,
								(uint32_t)eq_j * 32,
								eq_working[eq_j]);
					(onu_spin_lock_release)(&enqueue_lock, ONU_LOCK_MODE_NONE, eq_lock_flags,
								"gpe_egress_queue_cfg_set");
					return ret;
				}
			}

		gpe_enqueue_flush(ctrl, (uint16_t)(qemt0 & 0xffff));

		/* the reconfigure below runs with enqueue stopped; loop 4 restores it at the tail */
	}

	if (tmu_equeue_drop_params_get(param->index, &thx) != 0) {
		tmu_ret = ONU_STATUS_ERR;
		goto eq_restore;
	}

	thx.mith0 = param->drop_threshold_green_min;
	thx.math0 = param->drop_threshold_green_max;
	thx.mith1 = param->drop_threshold_yellow_min;
	thx.math1 = param->drop_threshold_yellow_max;
	thx.maxp0 = param->drop_probability_green >> 4;
	thx.maxp1 = param->drop_probability_yellow >> 4;
	thx.dmod  = param->wred_enable;
	thx.qe    = param->enable;
	thx.wq    = param->avg_weight;
	thx.qrth  = param->reservation_threshold;
	thx.qtth0 = param->size;
	thx.qtth1 = param->drop_threshold_red;

	if (tmu_equeue_drop_params_set(param->index, &thx) != 0) {
		tmu_ret = ONU_STATUS_ERR;
		goto eq_restore;
	}
	tmu_wred_curve_max_px_set(0, param->index,
				  param->drop_probability_green);
	tmu_wred_curve_max_px_set(1, param->index,
				  param->drop_probability_yellow);
	if (tmu_equeue_link_get(param->index, &equeue_link) != 0) {
		tmu_ret = ONU_STATUS_ERR;
		goto eq_restore;
	}

	if (equeue_link.epn != EPNNULL_EGRESS_PORT_ID)
		if (tmu_sched_blk_in_enable(equeue_link.sbin, param->sbin_enable) != 0) {
			tmu_ret = ONU_STATUS_ERR;
			goto eq_restore;
		}
	if (ctrl->gpe_equeue_weight[param->index] != param->weight ||
	    gpe_equeue_iwgt_stale[param->index]) {
		ctrl->gpe_equeue_weight[param->index] = param->weight;

		if (equeue_link.epn != EPNNULL_EGRESS_PORT_ID) {
			gpe_equeue_iwgt_stale[param->index] = 0;

			scheduler_index = (equeue_link.sbin & ~0x7) >> 3;

			if (param->weight == 0)
				tmu_sched_blk_in_weight_set(equeue_link.sbin, 0);
			else if (gpe_scheduler_queues_weight_refresh(ctrl,
								     scheduler_index) != 0) {
				/* the weights were not all written: force a rewrite next time */
				gpe_equeue_iwgt_stale[param->index] = 1;
				tmu_ret = ONU_STATUS_ERR;
			}
		}
	}

eq_restore:

	for (eq_i = 0; eq_i < 8; eq_i++)
		if (eq_shadow[eq_i] != eq_working[eq_i]) {
			ret = gpe_enqueue_row_write(p_dev, (uint32_t)eq_i * 32,
						    eq_working[eq_i]);
			if (ret != ONU_STATUS_OK) {
				(onu_spin_lock_release)(&enqueue_lock, ONU_LOCK_MODE_NONE, eq_lock_flags,
							"gpe_egress_queue_cfg_set");
				return ret;
			}
		}

	(onu_spin_lock_release)(&enqueue_lock, ONU_LOCK_MODE_NONE, eq_lock_flags,
				"gpe_egress_queue_cfg_set");
	return tmu_ret ? ONU_STATUS_ERR : ONU_STATUS_OK;
}

enum onu_errorcode gpe_egress_queue_cfg_get(struct onu_device *p_dev,
					    const struct gpe_equeue *in,
					    struct gpe_equeue_cfg *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct tmu_equeue_drop_params thx;
	struct tmu_equeue_link equeue_link;
	struct tmu_sched_blk_in_link sblink;

	if (in->index >= EGRESS_QUEUE_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_cfg_get", 1957, "in->index >= ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_equeue_drop_params_get(in->index, &thx) != 0 ||
	    tmu_equeue_link_get(in->index, &equeue_link) != 0 ||
	    tmu_sched_blk_in_link_get(equeue_link.sbin, &sblink) != 0)
		return ONU_STATUS_ERR;

	out->enable = thx.qe;
	out->sbin_enable = sblink.sie;
	out->weight = ctrl->gpe_equeue_weight[in->index];
	out->avg_weight = thx.wq;
	out->wred_enable = thx.dmod;
	out->reservation_threshold = thx.qrth;
	out->size = thx.qtth0;
	out->drop_threshold_red = thx.qtth1;
	out->drop_threshold_green_max = thx.math0;
	out->drop_threshold_green_min = thx.mith0;
	out->drop_threshold_yellow_max = thx.math1;
	out->drop_threshold_yellow_min = thx.mith1;
	out->drop_probability_green = tmu_wred_curve_max_px_get(0, in->index);
	out->drop_probability_yellow = tmu_wred_curve_max_px_get(1, in->index);

	out->index = in->index;

	/* This parameter is not handled by this function. */
	out->coloring_mode = 000000;

	return ONU_STATUS_OK;
}

/** Hardware Programming Details
    The following hardware functions must be read:
    - index: selects the egress queue
                                 TMU, QMTC.QID = index
                                 TMU, QMTC.RWS = RD
                                 TMU, QMTC.RWC = RD
    - fill: number of segments, currently in the egress queue
           TMU, QMT1.QOCC
    - fill_avg: number of bytes, average value
          TMU, QMT2.QAVG
    - frames: number of frames, currently in the egress queue TMU, QMT1.POCC

   Queue configuration option: shared maximum queue size to be reported
*/
enum onu_errorcode gpe_egress_queue_status_get(struct onu_device *p_dev,
					       const struct gpe_equeue *in,
					       struct gpe_equeue_status *out)
{
	struct tmu_equeue_link equeue_link;
	struct tmu_sched_blk_in_link sblink;
	uint32_t wq, qrth, qocc, qavg;
	uint32_t qfm[3];

	UNUSED_PARAM_DEV;

	if (in->index >= EGRESS_QUEUE_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_status_get", 1999, "in->index > ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_qoct_read(in->index, &wq, &qrth, &qocc, &qavg) != 0 ||
	    tmu_qfmt_read(in->index, &qfm[0]) != 0)
		return ONU_STATUS_ERR;

	out->index = in->index;

	out->config_opt = 1;

	out->fill = get_val(qocc, TMU_QOCT1_QOCC_MASK,
				  TMU_QOCT1_QOCC_OFFSET);

	out->fill_avg = get_val(qavg, TMU_QOCT2_QAVG_MASK,
				      TMU_QOCT2_QAVG_OFFSET);

	out->frames = get_val(qfm[0], TMU_QFMT0_POCC_MASK,
				      TMU_QFMT0_POCC_OFFSET);

	out->fill_max = out->fill;

	if (tmu_equeue_link_get(in->index, &equeue_link) != 0 ||
	    tmu_sched_blk_in_link_get(equeue_link.sbin, &sblink) != 0)
		return ONU_STATUS_ERR;
	out->iwgt = sblink.iwgt;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_egress_queue_path_get(struct onu_device *p_dev,
					     const struct gpe_equeue *in,
					     struct gpe_equeue_path *out)
{
	struct tmu_equeue_link        qmt;
	struct tmu_sched_blk_in_link  sbit;
	struct tmu_sched_blk_out_link sbot;
	struct tmu_eport_link         epmt;
	uint8_t lvl;

	UNUSED_PARAM_DEV;

	if (in->index >= EGRESS_QUEUE_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_egress_queue_path_get", 2043, "in->index > ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_equeue_link_get(in->index, &qmt) != 0 ||
	    tmu_sched_blk_in_link_get(qmt.sbin, &sbit) != 0 ||
	    tmu_sched_blk_out_link_get(qmt.sbin>>3, &sbot) != 0)
		return ONU_STATUS_ERR;
	lvl = 0;

	ONU_DEBUG_MSG("QID       %4u", in->index);
	ONU_DEBUG_MSG("QE        %4u", qmt.qe);
	ONU_DEBUG_MSG("EPN       %4u", qmt.epn);
	out->qe = qmt.qe;
	out->epn = qmt.epn;

	ONU_DEBUG_MSG("SBID[%3d] %4u", lvl, qmt.sbin >> 3);
	ONU_DEBUG_MSG("LEAF[%3d] %4u", lvl, qmt.sbin &  7);
	ONU_DEBUG_MSG("SIE [%3d] %4u", lvl, sbit.sie);
	ONU_DEBUG_MSG("SIT [%3d] %4u", lvl, sbit.sit);
	ONU_DEBUG_MSG("IWGT[%3d] %4u", lvl, sbit.iwgt);
	ONU_DEBUG_MSG("QSID[%3d] %4u", lvl, sbit.qsid);
	ONU_DEBUG_MSG("SOE [%3d] %4u", lvl, sbot.soe);
	ONU_DEBUG_MSG("LVL [%3d] %4u", lvl, sbot.lvl);
	ONU_DEBUG_MSG("==============");

	out->info[lvl].sbid = qmt.sbin >> 3;
	out->info[lvl].leaf = qmt.sbin &  7;
	out->info[lvl].sie = sbit.sie;
	out->info[lvl].sit = sbit.sit;
	out->info[lvl].iwgt = sbit.iwgt;
	out->info[lvl].qsid = sbit.qsid;
	out->info[lvl].soe = sbot.soe;
	out->info[lvl].lvl = sbot.lvl;

	while ((sbot.v==1) && (lvl<8)) {
		lvl++;
		ONU_DEBUG_MSG("SBID[%3d] %4u", lvl, sbot.omid >> 3);
		ONU_DEBUG_MSG("LEAF[%3d] %4u", lvl, sbot.omid &  7);
		out->info[lvl].sbid = sbot.omid >> 3;
		out->info[lvl].leaf = sbot.omid &  7;
		if (tmu_sched_blk_in_link_get(sbot.omid, &sbit) != 0 ||
		    tmu_sched_blk_out_link_get(sbot.omid>>3, &sbot) != 0)
			return ONU_STATUS_ERR;
		out->info[lvl].sie = sbit.sie;
		out->info[lvl].sit = sbit.sit;
		out->info[lvl].iwgt = sbit.iwgt;
		out->info[lvl].qsid = sbit.qsid;
		out->info[lvl].soe = sbot.soe;
		out->info[lvl].lvl = sbot.lvl;
		ONU_DEBUG_MSG("SIE [%3d] %4u", lvl, sbit.sie);
		ONU_DEBUG_MSG("SIT [%3d] %4u", lvl, sbit.sit);
		ONU_DEBUG_MSG("IWGT[%3d] %4u", lvl, sbit.iwgt);
		ONU_DEBUG_MSG("QSID[%3d] %4u", lvl, sbit.qsid);
		ONU_DEBUG_MSG("SOE [%3d] %4u", lvl, sbot.soe);
		ONU_DEBUG_MSG("LVL [%3d] %4u", lvl, sbot.lvl);
		ONU_DEBUG_MSG("==============");
	}

	ONU_DEBUG_MSG("EPN       %4u", sbot.omid);
	if (tmu_egress_port_link_get(sbot.omid, &epmt) != 0)
		return ONU_STATUS_ERR;
	ONU_DEBUG_MSG("EPE       %4u", epmt.epe);
	ONU_DEBUG_MSG("SBID      %4u", epmt.sbid);

	out->lvl = lvl;
	out->omid = sbot.omid;
	out->epe = epmt.epe;
	out->sbid = epmt.sbid;

	return ONU_STATUS_OK;
}

/** The gpe_scheduler_cfg_set function is used to configure a scheduler's
    parameters and scheduling policy.
*/
/** Hardware Programming Details
    Scheduler blocks are located in the TMU hardware module.
    The following hardware functions must be configured:
    - index: selects the scheduler to be configured
                       TMU, SBITC.SBIN = index
                            SBITC.RWS  = RD
                            SBITC.RWC  = WR

      An error code is returned(GPE_STATUS_VALUE_RANGE_ERR), if
      index > ONU_GPE_MAX_SCHEDULER - 1

    - use_tcont: This flag decides, if the scheduler's output is directed to
                 another shceduler's input (false) or to a T-CONT (true).

      - Case 1 (scheduler): TMU, SBOTR0.V    = SB
                                 SBOTR0.OMID = connected_scheduler_index
                            TMU, SBOTC.SBID  = index
                                 SBOTC.RWS   = RD
                                 SBOTC.RWC   = WR

        For the selected next-stage scheduler, the input type and source
        scheduler index must be configured as well:

                            TMU, SBITC.SBIN  = connected_scheduler_index
                                 SBITC.RWS   = RD
                                 SBITC.RWC   = WR
                            TMU, SBITR0.SIT  = SBID
                                 SBITR0.QSID = index

        An error code is returned (GPE_STATUS_VALUE_RANGE_ERR), if
        connected_scheduler_index > ONU_GPE_MAX_SCHEDULER - 1

      - Case 2 (T-CONT):    TMU, SBOTR0.V = EPN

        If the same T-CONT has already been referenced by more than one other
        scheduler, an error code is responded (GPE_STATUS_NOT_AVAILABLE).

        We can not configure the tcont_idx directly here, first we need to
        find out
        (a) to which egress port (EPN) the T-CONT is assigned. Then (b) we
       figure out the queue that is connected to this EPN and configure the
       queue to the scheduler.

        (a1) FDMA, egress_port_number = OCTRLG.TCTABLE<n/2>.REPN[n] with
        n = tcont_idx contains the egress port number that is assigned to
        the first tcont_idx.

        (a2) FDMA, egress_port_number = OCTRLG.TCTABLE<n/2>.PEPN[n] with
        n = tcont_idx contains the egress port number that is assigned to
        the second tcont_idx.

        (b) The T-CONT has not been used by any other scheduler yet:
            SCE, TMU.QMT0.EPN1 contains the egress port number
       egress_port_number that is assigned to an egress queue
       (identified by its egress_queue_index).

        The configuration sequence is as follows:
        - Check the egress port for the given tcont_idx
        - Check which egress_queue_index is assigned to this egress port
        - Set this queue in TMU, SBOTR0.OMID = egress_queue_index

        An error code is returned, if either no egress port is assigned to the
        T-CONT or no queue is assigned to the egress port
       (GPE_STATUS_NOT_AVAILABLE).
        An error code is also returned, if tcont_idx >= ONU_GPE_MAX_TCONT

    - priority_weight

      The weight parameter is provided for the _connected_ scheduler or T-CONT

      - Case 1 (scheduler):
                            TMU, SBITC.SBIN  = connected_scheduler_index
                                 SBITC.RWS   = RD
                                 SBITC.RWC   = WR
                            TMU, SBITR0.IWGT = 1023 - priority_weight

      An error code is returned if priority_weight > 1023
      (GPE_STATUS_VALUE_RANGE_ERR).

      - Case 2 (T-CONT):

      This attribute is ignored.

    - scheduler_policy

    - As the last action, activate the scheduler output:
      TMU, SBOTR0.SBO = EN (note the register description!)
*/
enum onu_errorcode gpe_scheduler_cfg_set(struct onu_device *p_dev,
					 const struct gpe_scheduler_cfg *param)
{
	uint32_t sbot[2];
	struct tmu_sched_blk_out_link sb;
	struct tmu_sched_blk_in_weights weights;

	UNUSED_PARAM_DEV;

	if (param->index >= ONU_GPE_MAX_SCHEDULER) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_cfg_set", 2138, "param->index >= ONU_GPE_MAX_SCHEDULER");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->weight > 1023) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_cfg_set", 2139, "param->weight > 1023");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_sched_blk_out_enable(param->index, param->output_enable) != 0 ||
	    tmu_sched_blk_out_link_get(param->index, &sb) != 0)
		return ONU_STATUS_ERR;

	/* set the WRR in the connected scheduler if applicable */
	if (tmu_sbot_read(param->index, &sbot[0]) != 0)
		return ONU_STATUS_ERR;
	if (sb.v == 1) {
		if (tmu_sched_blk_in_weights_get(sb.omid>>3, &weights) != 0)
			return ONU_STATUS_ERR;
		weights.iwgt[sb.omid&0x7] = param->weight;
		tmu_sched_blk_in_weights_set(sb.omid>>3, &weights);
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_scheduler_cfg_get(struct onu_device *p_dev,
					 const struct gpe_scheduler_idx *in,
					 struct gpe_scheduler_cfg *out)
{
	struct tmu_sched_blk_out_link sb;
	struct tmu_sched_blk_in_weights weights;

	UNUSED_PARAM_DEV;

	if (in->index >= ONU_GPE_MAX_SCHEDULER) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_cfg_get", 2168, "in->index >= ONU_GPE_MAX_SCHEDULER");
		return ONU751_VALUE_RANGE_ERR;
	}

	{
		bool soe;

		if (tmu_is_sched_blk_out_enabled(in->index, &soe) != 0)
			return ONU_STATUS_ERR;
		out->output_enable = soe;
	}
	out->index = in->index;

	if (tmu_sched_blk_out_link_get(in->index, &sb) != 0)
		return ONU_STATUS_ERR;

	/* get the WRR in the connected scheduler if applicable */
	if (sb.v == 1) {
		if (tmu_sched_blk_in_weights_get(sb.omid>>3, &weights) != 0)
			return ONU_STATUS_ERR;
		out->weight = weights.iwgt[sb.omid&0x7];
	} else {
		out->weight = 0;
	}

	return ONU_STATUS_OK;
}

/** The gpe_scheduler_create function is used to create a scheduler ID in the
    scheduler table.
*/
/** Hardware Programming Details

    The following parameters must be configured:
    - scheduler_id            : Managed Entity ID of the scheduler
                                Return an error if this number is already in use
                                (GPE_STATUS_NOT_AVAILABLE).
    - index                   : Identifies one of the available schedulers.
                                Return an error, if no more scheduler is
            available (GPE_STATUS_NOT_AVAILABLE).
                                Else return the selected value.
                                The relationship between scheduler_id and
                                index is stored in a software variable.
    - use_tcont               : Defines if the scheduler output is connected to
                                a T-CONT identified by port_idx via
                                a regular or a preempting egress port
            (use_tcont==1) or if the options of use_regular
            apply (use_tcont==0).
    - use_regular             : If use_tcont==1, this parameter selects if the
                                scheduler is attached to the regular or the
            preempting egress port.
                                If use_tcont==0, this parameter selects
                                if the scheduler is attached to the egress port
            identified by port_idx (use_regular==1) or to
            the input of another scheduler identified by
            connected_scheduler_index (use_regular==0).
    - port_idx                : T-CONT index, if use_tcont==1, else
            UNI egress port, if use_regular==1, else ignore
    - connected_scheduler_index
                              : If both use_tcont==0 and use_regular==0
                 Scheduler index (range 0..127),
                                Return an error code
            (GPE_STATUS_VALUE_RANGE_ERR),
                                else continue with priority_weight
    - priority_weight         : Priority/Weight value is used to determine both
                                the leaf of the connected_scheduler_index and
                                the weight of that leaf, to be set in IWGT.
                                The scheduler_leaf  will then be treated as a
                                hidden resource from the pool of 8 inputs per
                                scheduler. SW shall keep track of already
                                assigned inputs, taking into consideration that
                                each input will receive a weight (0 in case of
                                strict priority) and the leaf number indicates
                                 the priority in case of strict priority.

    - scheduler_policy        : returns the scheduler's policy as
                                GPE_POLICY_NULL: if nothing is connected to the
                                scheduler's input
                                GPE_POLICY_HOL : if a single
                                queue or a single scheduler is connected to the
                                scheduler's input
                                GPE_POLICY_WRR : if more than one
            queue/scheduler are connected to the scheduler's
                                input
*/
enum onu_errorcode gpe_scheduler_create(struct onu_device *p_dev,
				        const struct gpe_sched_create *param)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	uint32_t omid;
	uint8_t  v;
	uint8_t leaf=0;
	uint16_t weight;
	uint8_t idx = (uint8_t)param->connected_scheduler_index;

	omid   = param->port_idx;
	v      = 0;
	weight = 0;

	/* not allowed if TMU is enabled */
	if (tmu_is_enabled())
		return ONU_STATUS_OK;

	if (param->index >= ONU_GPE_MAX_SCHEDULER) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2208, "param->index >= ONU_GPE_MAX_SCHEDULER");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->level > ONU_GPE_MAX_SCHEDULER_LEVEL) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2209, "param->level > ONU_GPE_MAX_SCHEDULER_LEVEL");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (ctrl->gpe_sched_track[param->index].in_use)
		return GPE_STATUS_NOT_AVAILABLE;

	if ((param->use_tcont == 0) && (param->use_regular == 0)) {
		if (param->connected_scheduler_index >= ONU_GPE_MAX_SCHEDULER) {
			ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2216, "idx >= ONU_GPE_MAX_SCHEDULER");
			return ONU751_VALUE_RANGE_ERR;
		}
		if (ctrl->gpe_sched_track[idx].in_use == 0)
			return GPE_STATUS_NOT_AVAILABLE;

		/* check for the correct level configuration */
		if (ctrl->gpe_sched_track[idx].level >= param->level) {
			ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2223, "ctrl->gpe_sched_track[idx].level >= param->level");
			return ONU751_VALUE_RANGE_ERR;
		}
		if (ctrl->gpe_sched_track[idx].level != (param->level - 1)) {
			ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2225, "ctrl->gpe_sched_track[idx].level != (param->level - 1)");
			return ONU751_VALUE_RANGE_ERR;
		}

		switch (ctrl->gpe_sched_track[idx].policy) {
		case GPE_POLICY_NULL:
			/* connected scheduler is a head */
			return GPE_STATUS_NOT_AVAILABLE;
		case GPE_POLICY_HOL:
			if (param->priority_weight > 7) {
				ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2232, "param->priority_weight > 7");
				return ONU751_VALUE_RANGE_ERR;
			}
			leaf = (uint8_t)param->priority_weight;
			weight = 0;
			break;
		case GPE_POLICY_WRR:
			if (param->priority_weight > 1023) {
				ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2238, "param->priority_weight > 1023");
				return ONU751_VALUE_RANGE_ERR;
			}
			if (gpe_scheduler_free_input_get(ctrl,
					param->connected_scheduler_index,
					&leaf) < 0)
				return GPE_STATUS_NOT_AVAILABLE;
			weight = param->priority_weight;
			break;
		default:
			ONU_DEBUG_ASSERT751("gpe_scheduler_create", 2247, "1");
			return ONU751_VALUE_RANGE_ERR;
		}
		omid = (uint32_t) (
			(param->connected_scheduler_index << 3) |
			(leaf & 0x7));
		v = 1;
	}

	if (tmu_sched_blk_create(param->index, param->level, omid, v, weight) != 0)
		return ONU_STATUS_ERR;

	/* mark scheduler as used*/
	ctrl->gpe_sched_track[param->index].in_use = true;
	/* set scheduler id*/
	ctrl->gpe_sched_track[param->index].id = param->scheduler_id;
	/* remember the policy */
	ctrl->gpe_sched_track[param->index].policy = param->scheduler_policy;
	/* remember scheduler level*/
	ctrl->gpe_sched_track[param->index].level = param->level;
	ctrl->gpe_sched_track[param->index].leaf_mask = 0;

	return ret;
}

/** The gpe_scheduler_delete function is used to remove a scheduler from the
    scheduler table.
*/
/** Hardware Programming Details
    The index is used to identify the scheduler resource that shall be
    deactivated.

    TMU, SBITR0.SIE  = DIS
    TMU, SBITR1.TB0  = DIS
         SBITR1.TB1  = DIS
    TMU, SBITC.RWS   = RD
         SBITC.RWC   = WR
         SBITC.SBIN  = index
    TMU, SBOTR0.SOE  = DIS
    TMU, SBOTC.RWS   = RD
         SBOTC.RWC   = WR
         SBOTC.SBIN  = index

    The relationship between scheduler index and scheduler ID is removed from
    the software variable.
*/
enum onu_errorcode gpe_scheduler_delete(struct onu_device *p_dev,
				        const struct gpe_scheduler_idx *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	uint32_t sbot[2];
	uint32_t sbit[4];
	uint32_t omid, leaf, connected_scheduler_index;
	uint32_t sbin;

	UNUSED_PARAM_DEV;

	/* not allowed if TMU is enabled */
	if (tmu_is_enabled())
		return ONU_STATUS_OK;

	if (param->index >= ONU_GPE_MAX_SCHEDULER) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_delete", 2298, "param->index >= ONU_GPE_MAX_SCHEDULER");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (!ctrl->gpe_sched_track[param->index].in_use)
		return GPE_STATUS_NOT_AVAILABLE;

	if (tmu_sbot_read(param->index, &sbot[0]) != 0)
		return ONU_STATUS_ERR;

	/* remove leaf from the connected scheduler leaf mask */
	if (sbot[0] & TMU_SBOTR0_V_SBIN) {
		omid = get_val(sbot[0], TMU_SBOTR0_OMID_MASK,
			       TMU_SBOTR0_OMID_OFFSET);

		leaf = omid & 7;
		connected_scheduler_index = omid >> 3;

		ctrl->gpe_sched_track[connected_scheduler_index].leaf_mask &=
			~(1u << leaf);
	}

	/* disable Scheduler Block Output */
	sbot[0] &= ~TMU_SBOTR0_SOE_EN;
	if (tmu_sbot_write(param->index, &sbot[0]) != 0)
		return ONU_STATUS_ERR;

	/* disable all Scheduler Block Inputs for this scheduler */
	for (leaf = 0; leaf < 8; leaf++) {
		sbin = (param->index << 3) + leaf;
		if (tmu_sbit_read(sbin, &sbit[0]) != 0)
			return ONU_STATUS_ERR;
		sbit[0] &= ~TMU_SBITR0_SIE_EN;
		if (tmu_sbit_write(sbin, &sbit[0]) != 0)
			return ONU_STATUS_ERR;
	}

	ctrl->gpe_sched_track[param->index].in_use = false;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_scheduler_get(struct onu_device *p_dev,
				     const struct gpe_scheduler_idx *in,
				     struct gpe_sched_create *out)
{
	uint32_t ret, i, index;
	uint32_t epn, pepn;
	struct tmu_sched_blk_out_link sb;
	struct tmu_sched_blk_in_weights weights;
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	UNUSED_PARAM_DEV;

	if (in->index >= ONU_GPE_MAX_SCHEDULER) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_get", 2349, "in->index >= ONU_GPE_MAX_SCHEDULER");
		return ONU751_VALUE_RANGE_ERR;
	}

	index = in->index;
	out->index = index;
	if (tmu_sched_blk_out_link_get(index, &sb) != 0)
		return ONU_STATUS_ERR;
	out->level = sb.lvl;
	out->scheduler_id = ctrl->gpe_sched_track[index].id;
	out->scheduler_policy = ctrl->gpe_sched_track[index].policy;

	if (sb.v == 0) {
		out->connected_scheduler_index = 0xFF;
		out->priority_weight = 0;

		/* find tcont_id by epn */
		for (i = 0; i < ONU_GPE_MAX_TCONT; i++) {
			ret = octrlg_epn_get(i, &epn, &pepn);
			if (ret)
				continue;

			if (sb.omid == epn) {
				out->use_tcont = true;
				out->use_regular = true;
				out->port_idx = i;
				return ONU_STATUS_OK;
			}

			if (sb.omid == pepn) {
				out->use_tcont = true;
				out->use_regular = false;
				out->port_idx = i;
				return ONU_STATUS_OK;
			}
		}

		/* check 4 uni ports */
		for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
			ret = octrll_port_get(ONU_GPE_MAX_ETH_UNI - 1 - i, &epn);
			if (ret)
				continue;

			if (epn == sb.omid) {
				out->use_tcont = false;
				out->use_regular = true;
				out->port_idx = i;
				return ONU_STATUS_OK;
			}
		}

		/* check 4 cpu ports */
		if (sb.omid == ONU_GPE_EPN_VUNI0 ||
		    sb.omid == ONU_GPE_EPN_VUNI1 ||
		    sb.omid == ONU_GPE_EPN_VUNI2 ||
		    sb.omid == ONU_GPE_EPN_VUNI3) {

			out->use_tcont = false;
			out->use_regular = true;
			out->port_idx = sb.omid - ONU_GPE_EPN_VUNI0 + 4;
		}
	} else {
		out->use_tcont = false;
		out->use_regular = false;
		out->port_idx = 0xFF;
		out->connected_scheduler_index = sb.omid >> 3;

		if (tmu_sched_blk_in_weights_get(sb.omid >> 3, &weights) != 0)
			return ONU_STATUS_ERR;
		out->priority_weight = weights.iwgt[sb.omid&0x7];
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_scheduler_status_get(struct onu_device *p_dev,
					    const struct gpe_scheduler_idx *in,
					    struct gpe_scheduler_status *out)
{

	struct tmu_sched_blk_out_status stat;

	UNUSED_PARAM_DEV;

	if (in->index >= ONU_GPE_MAX_SCHEDULER) {
		ONU_DEBUG_ASSERT751("gpe_scheduler_status_get", 2433, "in->index >= ONU_GPE_MAX_SCHEDULER");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_sched_blk_out_status_get(in->index, &stat) != 0)
		return ONU_STATUS_ERR;

	out->index = in->index;
	out->sof   = stat.sof;
	out->wl    = stat.wl;
	out->wqid  = stat.wqid;

	return ONU_STATUS_OK;

}

static void octrlg_counter_reset(uint32_t mask)
{
	if ((onu_register_read((void *)octrlg) & 1) == 0)
		return;
	if (mask & 0x02) onu_register_write((uint8_t *)octrlg + 0x980c, 0);
	if (mask & 0x01) onu_register_write((uint8_t *)octrlg + 0x9800, 0);
	if (mask & 0x04) onu_register_write((uint8_t *)octrlg + 0x9810, 0);
	if (mask & 0x08) onu_register_write((uint8_t *)octrlg + 0x9814, 0);
	if (mask & 0x10) {
		onu_register_write((uint8_t *)octrlg + 0x9804, 0);
		onu_register_write((uint8_t *)octrlg + 0x9808, 0);
	}
}

static void ictrlg_counter_reset(uint32_t mask)
{
	if ((onu_register_read((void *)ictrlg) & 1) == 0)
		return;
	if (mask & 0x20)
		onu_pon_load_before_counter_zero(PON_LOAD_CNT_REASSERR);
	if (mask & 0x01) onu_register_write((uint8_t *)ictrlg + 0x64, 0);
	if (mask & 0x02) onu_register_write((uint8_t *)ictrlg + 0x6c, 0);
	if (mask & 0x04) onu_register_write((uint8_t *)ictrlg + 0x74, 0);
	if (mask & 0x08) onu_register_write((uint8_t *)ictrlg + 0x58, 0);
	if (mask & 0x10) onu_register_write((uint8_t *)ictrlg + 0x60, 0);
	if (mask & 0x20) onu_register_write((uint8_t *)ictrlg + 0x68, 0);
}

static void gtc_cnt_reset(uint32_t mask)
{
	if (mask & 0x100)
		onu_pon_load_before_counter_zero(PON_LOAD_CNT_FRAMES);
	if (mask & 0x001) onu_register_write((uint8_t *)gtc + 0x80, 0);
	if (mask & 0x002) onu_register_write((uint8_t *)gtc + 0x84, 0);
	if (mask & 0x004) onu_register_write((uint8_t *)gtc + 0x88, 0);
	if (mask & 0x008) onu_register_write((uint8_t *)gtc + 0x8c, 0);
	if (mask & 0x010) onu_register_write((uint8_t *)gtc + 0xa4, 0);
	if (mask & 0x020) onu_register_write((uint8_t *)gtc + 0x98, 0);
	if (mask & 0x040) onu_register_write((uint8_t *)gtc + 0x9c, 0);
	if (mask & 0x080) onu_register_write((uint8_t *)gtc + 0xa0, 0);
	if (mask & 0x100) onu_register_write((uint8_t *)gtc + 0x90, 0);
	if (mask & 0x200) onu_register_write((uint8_t *)gtc + 0x2f4, 0);
	if (mask & 0x400) onu_register_write((uint8_t *)gtc + 0x2f8, 0);
}



int _onu_lock_get(onu_sema_t *sem, const char *name)
{
	(void)name;
	down(sem);
	return 0;
}

int onu_lock_release(onu_sema_t *sem)
{
	up(sem);
	return 0;
}

static void gtc_counter_total_reset(struct onu_control *ctrl, uint32_t rmask)
{
	uint32_t m = rmask, t;
	unsigned int i, bank;
	uint64_t *shadow;

	if (m & 0x00040004u) m |= 0x00020000u;	/* bit2|bit18 -> bit17 */
	if (m & 0x00020000u) m |= 0x00040004u;	/* bit17 -> bit2,bit18 */
	if (m & 0x000000c0u) m |= 0x00000200u;	/* bit6|bit7 -> bit9 */
	if (m & 0x00000200u) m |= 0x000000c0u;	/* bit9 -> bit6,bit7 */

	t = (m >> 10) & 1u;			/* octrlg: bit0=src10 */
	if (m & 0x1000u) t |= 0x2u;		/*         bit1=src12 */
	if (m & 0x0800u) t |= 0x4u;		/*         bit2=src11 */
	octrlg_counter_reset(t);

	t = (m & 0x40000u) ? 0x8u : 0u;		/* ictrlg: bit3=src18 */
	if (m & 0x10000u) t |= 0x10u;		/*         bit4=src16 */
	if (m & 0x20000u) t |= 0x21u;		/*         bit0,bit5=src17 */
	ictrlg_counter_reset(t);

	t = (m >> 1) & 1u;			/* gtc_cnt: bit0=src1 */
	if (m & 0x00004u)  t |= 0x002u;		/*          bit1=src2 */
	if (m & 0x08000u)  t |= 0x002u;		/*          bit1|=src15 */
	if (m & 0x00008u)  t |= 0x004u;		/*          bit2=src3 */
	if (m & 0x00010u)  t |= 0x008u;		/*          bit3=src4 */
	if (m & 0x00020u)  t |= 0x010u;		/*          bit4=src5 */
	if (m & 0x00040u)  t |= 0x020u;		/*          bit5=src6 */
	if (m & 0x00080u)  t |= 0x040u;		/*          bit6=src7 */
	if (m & 0x00100u)  t |= 0x080u;		/*          bit7=src8 */
	if (m & 0x02000u)  t |= 0x100u;		/*          bit8=src13 */
	if (m & 0x80000u)  t |= 0x200u;		/*          bit9=src19 */
	if (m & 0x100000u) t |= 0x400u;		/*          bit10=src20 */
	gtc_cnt_reset(t);

	/* these three now clear the LIVE state. See the block comment above. */
	if (m & 0x1u) ctrl->gtc_total_berr = 0;			/* bit0 -> software accumulator A */
	if (m & 0x200u) ctrl->gtc_fec_seconds_mirror = 0;	/* bit9 -> E814 */

	bank = ctrl->current_counter ? 1u : 0u;
	shadow = (uint64_t *)&ctrl->gtc_counter[bank][ONU_COUNTER_SHADOW];
	for (i = 0; i < 21; i++)
		if ((m >> i) & 1u)
			shadow[i] = 0;
}

static enum onu_errorcode onu_counter_total_reset(struct onu_control *ctrl,
						  uint32_t id_filter, uint32_t category,
						  uint32_t rmask)
{
	_onu_lock_get(&ctrl->cnt_lock, "&ctrl->cnt_lock");
	if ((id_filter & 0xffff) == 0xffff || category == 8)
		gtc_counter_total_reset(ctrl, rmask);
	onu_lock_release(&ctrl->cnt_lock);
	return ONU_STATUS_OK;
}

enum onu_errorcode gtc_total_counter_reset(struct onu_device *p_dev, void *buf)
{
	return onu_counter_total_reset(p_dev->ctrl, 0, 8, *(const uint32_t *)buf);
}

static uint32_t psm_fsm_time[11];	/* *(PSM_BASE+0xb0): 11-word FSM timing buffer (thread-filled) */
static uint64_t psm_cnt_acc[2][3];	/* PSM_BASE+bank+{0xb4,0xbc,0xc4}: value accumulators (dest) */
static uint64_t psm_cnt_sec[2][3];	/* PSM_BASE+bank+{0xcc,0xd4,0xdc}: per-value "sec" snapshots */

static void psm_fsm_time_pick(uint32_t out[11])
{
	unsigned long flags = 0;
	int i;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	for (i = 0; i < 11; i++)
		out[i] = psm_fsm_time[i];
	onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);
}

void psm_counter_update(struct onu_control *ctrl, uint32_t word0, bool fresh, void *outptr)
{
	unsigned int bank;
	int i;

	if (fresh) {
		uint32_t pick[11];

		bank = ctrl->current_counter ? 1u : 0u;
		psm_fsm_time_pick(pick);
		onu_counter_value_update(&psm_cnt_acc[bank][1], 0, NULL,
					 &psm_cnt_sec[bank][1], (uint64_t)pick[4] * 1000u);
		onu_counter_value_update(&psm_cnt_acc[bank][0], 0, NULL,
					 &psm_cnt_sec[bank][0], (uint64_t)pick[5] * 1000u);
		onu_counter_value_update(&psm_cnt_acc[bank][2], 0, NULL,
					 &psm_cnt_sec[bank][2], (uint64_t)pick[6] * 1000u);
	} else {
		bank = ctrl->current_counter ? 0u : 1u;
	}

	if (outptr)
		memcpy(outptr, &psm_cnt_acc[bank][0], 24);

	for (i = 0; i < 3; i++)
		if (word0 & (1u << i))
			psm_cnt_acc[bank][i] = 0;
}

extern enum onu_errorcode psm_counter_get(struct onu_device *p_dev, const void *in, void *out);
extern enum onu_errorcode psm_counter_reset(struct onu_device *p_dev, void *buf);
extern enum onu_errorcode psm_fsm_time_get(struct onu_device *p_dev, void *buf);
extern enum onu_errorcode psm_total_counter_get(struct onu_device *p_dev, void *buf);

enum onu_errorcode psm_counter_get(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *w = (const uint32_t *)in;
	struct onu_control *ctrl = p_dev->ctrl;

	(void)onu_interval_counter_update(ctrl, 0, PSM_COUNTER, w[0], w[1] != 0,
					  false, (uint8_t *)out + 8);
	memmove(out, in, 8);
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_counter_reset(struct onu_device *p_dev, void *buf)
{
	const uint32_t *w = (const uint32_t *)buf;
	struct onu_control *ctrl = p_dev->ctrl;

	(void)onu_interval_counter_update(ctrl, 0, PSM_COUNTER, w[0], w[1] != 0,
					  false, NULL);
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_fsm_time_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	psm_fsm_time_pick((uint32_t *)buf);
	return ONU_STATUS_OK;
}

enum onu_errorcode psm_total_counter_get(struct onu_device *p_dev, void *buf)
{
	uint32_t pick[11];
	uint64_t v[3];

	(void)p_dev;
	psm_fsm_time_pick(pick);
	v[0] = (uint64_t)(pick[5] + pick[7]) * 1000u;
	v[1] = (uint64_t)(pick[4] + pick[9]) * 1000u;
	v[2] = (uint64_t)(pick[6] + pick[8]) * 1000u;
	memcpy(buf, v, sizeof(v));
	return ONU_STATUS_OK;
}


extern int optic_tx_status_get(uint8_t *status);

static uint32_t psm_wait_timeout_ms = 1000;

static uint32_t psm_timer_reason;


static uint8_t psm_rx_off_flag;

static IFXOS_event_t      psm_event;
static IFXOS_ThreadCtrl_t psm_thread_ctx;


/* ---- forward declarations -------------------------------------------------------------- */

static enum onu_errorcode psm_fsm_s0_idle(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s1_active(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s2_active_held(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s3_active_free(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s4_asleep(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s5_listen(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s6_watch(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s7_doze_aware(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s8_watch_aware(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s9_sleep_aware(struct onu_control *ctrl);
static enum onu_errorcode psm_fsm_s10(struct onu_control *ctrl);

/* The engine.  Declared up front so definition order is free and so the handlers (which are
   the only callers of most of these) can be written in any sibling fragment. */
static uint16_t           psm_event_is_set(uint16_t mask);
static void               psm_event_clr(uint16_t mask);
static void               psm_state_set(uint32_t new_state);
static void               psm_timer_arm(uint32_t reason, uint32_t timeout);
static enum onu_errorcode psm_lwi_enable(struct onu_control *ctrl, bool en);
static enum onu_errorcode psm_leave(struct onu_control *ctrl);
static enum onu_errorcode psm_rx_set(struct onu_control *ctrl, bool en);
enum onu_errorcode psm_on_timer(struct onu_control *ctrl);


/* Defined below with the two laser handlers; used by six of the eleven. */
static uint32_t psm_locked_get32(const uint32_t *src);
extern int optic_tx_enable(bool enable);

static uint32_t psm_locked_get32(const uint32_t *src)
{
	unsigned long flags = 0;
	uint32_t v;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	v = *src;
	(onu_spin_lock_release)(&psm_lock, ONU_LOCK_MODE_NONE, flags,
				"psm_locked_memcpy");
	return v;
}


static void psm_timer_arm(uint32_t reason, uint32_t timeout)
{
	unsigned long flags = 0;
	uint32_t ticks;

	if (timeout == 0)
		return;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	psm_timer_reason = reason;
	(onu_spin_lock_release)(&psm_lock, ONU_LOCK_MODE_NONE, flags,
				"psm_locked_memcpy");

	ticks = timeout >> 3;
	if (ticks == 0)
		ticks = 1;
	onu_timer_start(ONU_TIMER_PSM, ticks);
}


static enum onu_errorcode psm_lwi_enable(struct onu_control *ctrl, bool en)
{
	struct gpe_table_entry entry;

	memset(&entry, 0, sizeof(entry));
	entry.id       = ONU_GPE_COUNTER_TABLE_ID;
	entry.instance = 1;
	entry.index    = 0x2bc;
	entry.data.message.data[0] = en ? 1u : 0u;

	return gpe_table_entry_intcmd(ctrl, &entry, 0);
}


static uint16_t psm_event_is_set(uint16_t mask)
{
	unsigned long flags = 0;
	uint16_t pending;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	pending = psm_event_pending_store;
	onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);

	return (uint16_t)(mask & pending);
}


static void psm_event_clr(uint16_t mask)
{
	unsigned long flags = 0, irqf;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	local_irq_save(irqf);
	psm_event_pending_store &= (uint16_t)~mask;
	local_irq_restore(irqf);
	onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);
}


static enum onu_errorcode psm_leave(struct onu_control *ctrl)
{
	unsigned long flags = 0;
	enum onu_errorcode ret;

	onu_timer_stop(ONU_TIMER_PSM);

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	psm_timer_reason = 0;
	(onu_spin_lock_release)(&psm_lock, ONU_LOCK_MODE_NONE, flags,
				"psm_locked_memcpy");

	ret = psm_lwi_enable(ctrl, false);
	if (ret != ONU_STATUS_OK)
		ONU_DEBUG_ERR("PSM LWI disable failed, ret=%d", ret);	/* level 2 */

	psm_event_clr(0x33ff);
	return ONU_STATUS_OK;			/* == psm_event_clr's literal 0 */
}


enum onu_errorcode psm_on_timer(struct onu_control *ctrl)
{
	static const uint16_t psm_timer_event[4] = { 0x0000, 0x0100, 0x0200, 0x0080 };
	unsigned long flags = 0;
	uint32_t reason;

	(void)ctrl;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	reason = psm_timer_reason;
	(onu_spin_lock_release)(&psm_lock, ONU_LOCK_MODE_NONE, flags,
				"psm_locked_memcpy");

	if (reason >= 4) {
		ONU_DEBUG_ERR("PSM unknown timer %u", reason);	/* level 2 */
		return ONU_STATUS_ERR;
	}

	return psm_event_set(psm_timer_event[reason]);
}


static enum onu_errorcode psm_rx_set(struct onu_control *ctrl, bool en)
{
	uint32_t i;
	uint16_t pid;

	if (!en)
		onu_irq_remove(ctrl, 0x41);

	for (i = 0; i < 0x100; i++) {
		if (ictrlg_gem_port_id_get(i, &pid) != 0)
			continue;
		if (!ictrlg_gem_port_is_valid(pid))
			continue;
		gtc_port_id_enable(pid, en ? 1u : 0u);
	}

	if (en)
		onu_irq_add(ctrl, 0x41);

	psm_rx_off_flag = en ? 0u : 1u;

	return ONU_STATUS_OK;
}


static void psm_state_set(uint32_t new_state)
{
	unsigned long flags = 0;
	uint32_t old_state;
	bool changed;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	old_state = psm_state_store[0];
	changed = (old_state != new_state);
	if (changed) {
		psm_state_store[1] = old_state;
		psm_state_store[0] = new_state;
	}
	onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);

	if (!changed)
		return;

	ONU_DEBUG_MSG("PSM state change %u -> %u",
		      psm_state_store[1], psm_state_store[0]);	/* level 0 */

	(void)psm_event_set(0x2000);
}

enum onu_errorcode psm_event_set(uint32_t ev)
{
	unsigned long flags = 0, irqf;

	ev &= 0xffff;
	if (ev & 0x8000)
		return ONU751_VALUE_RANGE_ERR;

	onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
	local_irq_save(irqf);
	if ((ev & 1) && psm_state_store[0] < 3)
		ev &= ~1u;
	psm_event_pending_store = (uint16_t)((ev & ~(uint32_t)psm_event_mask_store) |
					     psm_event_pending_store);
	local_irq_restore(irqf);
	onu_spin_lock_release(&psm_lock, ONU_LOCK_MODE_NONE, flags);

	if (ev != 0)
		(void)IFXOS_EventWakeUp(&psm_event);

	return ONU_STATUS_OK;
}





static enum onu_errorcode psm_fsm_s0_idle(struct onu_control *ctrl)
{
	uint16_t ev = psm_event_is_set(0x2800);

	if (ev & 0x2000) {				/* entered IDLE */
		ONU_DEBUG_MSG("PSM state IDLE");
		(void)psm_leave(ctrl);
		psm_wait_timeout_ms = 1000;
	}

	if (ev & 0x800) {				/* enable requested (psm_fsm_enable) */
		psm_event_clr(0x800);
		psm_state_set(1);			/* -> ACTIVE */
	}

	/* ASYMMETRY WORTH KEEPING (DATA): 0x800 is cleared here explicitly, but 0x2000
	   never is -- psm_leave() tail-calls psm_event_clr(0x33ff), and 0x33ff covers
	   bit 13 (0x2000) but NOT bit 11 (0x800).  The two clears are complementary. */
	return ONU_STATUS_OK;
}


static enum onu_errorcode psm_fsm_s1_active(struct onu_control *ctrl)
{
	uint32_t mode;

	uint16_t ev = psm_event_is_set(0x3000);

	if (ev & 0x2000) {				/* entered ACTIVE */
		ONU_DEBUG_MSG("PSM state ACTIVE");
		(void)psm_leave(ctrl);

		mode = psm_locked_get32(&psm_cfg_store[0]);

		if (mode != 0) {
			psm_wait_timeout_ms = 100;
			psm_state_set(2);
		}
	}

	if (ev & 0x1000) {				/* disable requested (psm_fsm_disable) */
		psm_event_clr(0x1000);
		psm_state_set(0);
	}

	return ONU_STATUS_OK;
}


static enum onu_errorcode psm_fsm_s5_listen(struct onu_control *ctrl)
{
	uint32_t iv;

	(void)ctrl;

	uint16_t ev = psm_event_is_set(0x327d);

	/* Gate 1: consume-and-drop.  0x2c = 0x20|0x08|0x04.  No state change, no exit --
	   control falls into gate 2 either way. */
	if (ev & 0x2c)
		psm_event_clr(0x2c);

	if (ev & 0x2000) {				/* entered LISTEN */
		ONU_DEBUG_MSG("PSM state LISTEN");

		iv = 0;

		psm_event_clr(0x2000);

		gtc_dozing_enable(1);

		iv = psm_locked_get32(&psm_cfg_store[5]);
		if (iv == 0)
			iv = psm_locked_get32(&psm_cfg_store[1]);

		psm_timer_arm(2, iv);
	}

	if (ev & 0x1251) {				/* 0x1000|0x200|0x40|0x10|0x01 */
		/* Unconditional at the top of the gate, BEFORE the three-way chain --
		   the doze bit is cleared on ANY leave reason. */
		gtc_dozing_enable(0);

		if (ev & 0x1000) {			/* disable requested */
			psm_event_clr(0x1000);
			psm_state_set(0);
		} else if (ev & 0x51) {			/* wake */
			psm_state_set(2);
		} else if (ev & 0x200) {		/* sleep timer expired */
			psm_event_clr(0x200);
			psm_state_set(7);
		}
	}

	/* ASYMMETRY TO REPRODUCE (DATA): the doze bit is SET only under 0x2000 but CLEARED
	   under all five bits of 0x1251 -- so a psm_fsm_disable() issued while in LISTEN
	   both clears doze and returns to IDLE, in that order. */
	return ONU_STATUS_OK;
}


static enum onu_errorcode psm_fsm_s3_active_free(struct onu_control *ctrl)
{
	enum onu_errorcode ret;
	uint32_t t;
	uint16_t rest;

	uint16_t ev = psm_event_is_set(0x307f);

	/* Gate 1: consumed, no state change, and -- unlike every other gate -- NO exit. */
	if (ev & 0x21)
		psm_event_clr(0x21);

	/* Gate 2: disable requested. */
	if (ev & 0x1000) {
		psm_event_clr(0x1000);
		psm_state_set(0);
		return ONU_STATUS_OK;
	}

	/* Gate 3: entered ACTIVE_FREE. */
	if (ev & 0x2000) {
		t = 0;
		ONU_DEBUG_MSG("PSM state ACTIVE_FREE");
		psm_event_clr(0x2000);

		t = psm_locked_get32(&psm_fsm_cfg_store[1]);

		psm_wait_timeout_ms = t;
		return ONU_STATUS_OK;
	}

	/* Gate 4. */
	if (ev & 0x50) {
		psm_event_clr(0x50);
		psm_state_set(2);
		return ONU_STATUS_OK;
	}

	if (ev & 0xe) {
		psm_event_clr(0xe);

		if (ev & 0x2) {				/* CYCLIC_SLEEP */
			psm_state_set(9);
			rest = (uint16_t)(ev & 0xeu & ~0x2u);
		} else if (ev & 0x8) {			/* WATCHFUL_SLEEP */
			psm_state_set(8);
			rest = (uint16_t)(ev & 0xeu & ~0x8u);
		} else if (ev & 0x4) {			/* DOZE */
			psm_state_set(7);
			rest = (uint16_t)(ev & 0xeu & ~0x4u);
		} else {
			rest = 0xe;
		}

		if (rest) {
			/* TRAP 1: this runs AFTER the transition above -- two state changes. */
			ONU_DEBUG_ERR("PSM multiple local mode switch events detected, force IDLE");
			psm_state_set(0);
			return ONU_STATUS_OK;
		}

		ret = psm_lwi_enable(ctrl, true);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("PSM LWI enable failed, ret=%d", ret);
			return ret;
		}
		return ONU_STATUS_OK;
	}

	if (ev & 0x1) {
		psm_event_clr(0x1);

		IFXOS_MSecSleep(10);

		ret = psm_lwi_enable(ctrl, true);
		if (ret != ONU_STATUS_OK) {
			ONU_DEBUG_ERR("PSM LWI enable failed, ret=%d", ret);	/* level 2 */
			return ret;
		}
	}

	return ONU_STATUS_OK;
}



#ifndef PLOAM_UP_SLEEP_REQUEST
#define PLOAM_UP_SLEEP_REQUEST            0x0A
#endif

static enum onu_errorcode psm_fsm_s7_doze_aware(struct onu_control *ctrl)
{
	union ploam_up_msg msg_up;
	uint32_t timeout = 0;
	uint16_t m;
	int ret;

	m = psm_event_is_set(0x30fd);

	if (m & 0x2c)
		psm_event_clr(0x2c);

	if (m & 0x2000) {
		ONU_DEBUG_MSG("PSM state DOZE_AWARE");

		psm_event_clr(0x2000);

		psm_wait_timeout_ms = 50;

		memset(&msg_up, 0, sizeof(msg_up));
		msg_up.message.onu_id = ctrl->ploam_ctx.onu_id;
		msg_up.message.msg_id = PLOAM_UP_SLEEP_REQUEST;		/* 0x0A */
		msg_up.message.content[0] = 0x01;			/* mode octet */

		ret = ploam_msg_send(&ctrl->ploam_ctx, &msg_up, 1);

		if (ret != 0)
			ONU_DEBUG_MSG("PSM SR DOZE send failed, ret=%d", ret);

		timeout = psm_locked_get32(&psm_cfg_store[3]);

		psm_timer_arm(3, timeout);

	}

	/* ===== exits.  These three ARE mutually exclusive (each ends in a `j` to the
	   epilogue or is the last arm), unlike the entry block above. ============ */
	if (m & 0x1000) {
		psm_event_clr(0x1000);
		psm_state_set(0);
	} else if (m & 0x51) {
		psm_state_set(2);
	} else if (m & 0x80) {
		psm_event_clr(0x80);
		psm_state_set(5);
	}

	return ONU_STATUS_OK;
}

static enum onu_errorcode psm_fsm_s2_active_held(struct onu_control *ctrl)
{
	union ploam_up_msg msg_up;
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t timeout = 0;
	uint32_t prev;
	uint16_t m;
	int sret;

	m = psm_event_is_set(0x3171);

	if (m & 0x51)
		psm_event_clr(0x51);

	if (m & 0x1000) {
		psm_event_clr(0x1000);
		psm_state_set(0);
		return ONU_STATUS_OK;
	}

	if (m & 0x2000) {
		ONU_DEBUG_MSG("PSM state ACTIVE_HELD");

		psm_event_clr(0x2000);

		(void)psm_leave(ctrl);

		prev = psm_state_store[1];

		if ((prev & ~2u) != 1u) {
			memset(&msg_up, 0, sizeof(msg_up));
			msg_up.message.onu_id = ctrl->ploam_ctx.onu_id;
			msg_up.message.msg_id = PLOAM_UP_SLEEP_REQUEST;	/* 0x0A */
			msg_up.message.content[0] = 0x00;		/* mode octet */

			sret = ploam_msg_send(&ctrl->ploam_ctx, &msg_up, 1);

			if (sret != 0)
				ONU_DEBUG_MSG("PSM SR AWAKE send failed, ret=%d",
					      sret);
		}

		timeout = psm_locked_get32(&psm_cfg_store[4]);

		psm_timer_arm(1, timeout);

		return ONU_STATUS_OK;
	}

	if ((m & 0x120) == 0x120) {
		psm_event_clr(0x120);
		psm_state_set(3);

		ret = psm_lwi_enable(ctrl, true);

		if (ret != ONU_STATUS_OK)
			ONU_DEBUG_ERR("PSM LWI enable failed, ret=%d", (int)ret);
	}

	return ret;
}


static enum onu_errorcode psm_fsm_s4_asleep(struct onu_control *ctrl)
{
	uint16_t e;
	uint32_t v;

	(void)ctrl;
	e = psm_event_is_set(0x3203);

	if (e & 0x0002)
		psm_event_clr(0x0002);

	if (e & 0x2000) {
		ONU_DEBUG_MSG("PSM state ASLEEP");
		psm_event_clr(0x2000);

		(void)psm_rx_set(ctrl, false);

		if (optic_tx_enable(false) != 0)
			ONU_DEBUG_ERR("PSM failed to disable Tx");

		gtc_us_tx_control(0);

		v = psm_locked_get32(&psm_cfg_store[6]);
		if (v == 0)
			v = psm_locked_get32(&psm_cfg_store[1]);
		psm_timer_arm(2, v);
	}

	if (e & 0x1201) {
		(void)psm_rx_set(ctrl, true);
		if (optic_tx_enable(true) != 0)
			ONU_DEBUG_ERR("PSM failed to enable Tx");
		gtc_us_tx_control(1);

		if (e & 0x1000) {
			psm_event_clr(0x1000);
			psm_state_set(0);
		} else if (e & 0x0200) {
			psm_event_clr(0x0200);
			psm_state_set(9);
		} else if (e & 0x0001) {
			psm_event_clr(0x0001);
			psm_state_set(10);
		}
	}
	return ONU_STATUS_OK;
}

static enum onu_errorcode psm_fsm_s6_watch(struct onu_control *ctrl)
{
	uint16_t e;
	uint32_t v;

	(void)ctrl;
	e = psm_event_is_set(0x727d);

	if (e & 0x002c)
		psm_event_clr(0x002c);

	if (e & 0x2000) {
		ONU_DEBUG_MSG("PSM state WATCH");
		psm_event_clr(0x2000);

		/* Queues FIRST on the way down — the outermost bracket. */
		iqm_iqueue_enable_set(5, false);
		iqm_iqueue_enable_set(6, false);

		(void)psm_rx_set(ctrl, false);
		if (optic_tx_enable(false) != 0)
			ONU_DEBUG_ERR("PSM failed to disable Tx");
		gtc_us_tx_control(0);

		v = psm_locked_get32(&psm_cfg_store[1]);
		psm_timer_arm(2, v);

		psm_wait_timeout_ms = psm_locked_get32(&psm_fsm_cfg_store[0]);
	} else if (e & 0x1251) {
		iqm_iqueue_enable_set(5, true);
		iqm_iqueue_enable_set(6, true);

		(void)psm_rx_set(ctrl, true);
		if (optic_tx_enable(true) != 0)
			ONU_DEBUG_ERR("PSM failed to enable Tx");
		gtc_us_tx_control(1);

		if (e & 0x1000) {
			psm_event_clr(0x1000);
			psm_state_set(0);
		} else if (e & 0x0051) {
			psm_event_clr(0x0051);
			psm_state_set(10);
		} else if (e & 0x0200) {
			psm_event_clr(0x0200);
			psm_state_set(8);
		}
	} else if (e & 0x4000) {
		bool en = (psm_rx_off_flag != 0);

		(void)psm_rx_set(ctrl, en);
		psm_event_clr(0x4000);
	}
	return ONU_STATUS_OK;
}


static enum onu_errorcode psm_fsm_s10(struct onu_control *ctrl)
{
	uint16_t ev;

	(void)ctrl;

	ev = psm_event_is_set(0x3400);

	if (ev & 0x2000) {
		ONU_DEBUG_MSG("PSM state WAIT");
		psm_event_clr(0x2000);
	}

	if (ev & 0x1000) {
		psm_event_clr(0x1000);
		psm_state_set(0);
	} else if (ev & 0x400) {
		psm_event_clr(0x400);
		psm_state_set(2);
	}

	return ONU_STATUS_OK;
}

static enum onu_errorcode psm_fsm_s9_sleep_aware(struct onu_control *ctrl)
{
	uint16_t ev;
	union ploam_up_msg msg;
	int ret;

	ev = psm_event_is_set(0x30f3);

	if (ev & 0x22)
		psm_event_clr(0x22);

	if (ev & 0x2000) {
		ONU_DEBUG_MSG("PSM state SLEEP_AWARE");
		psm_event_clr(0x2000);

		psm_wait_timeout_ms = 50;

		memset(&msg, 0, sizeof(msg));
		msg.message.onu_id = ctrl->ploam_ctx.onu_id;
		msg.message.msg_id = 0x0a;
		msg.message.content[0] = 0x02;

		ret = ploam_msg_send(&ctrl->ploam_ctx, &msg, 1);
		if (ret != 0)
			ONU_DEBUG_MSG("PSM SR CYCLIC SLEEP send failed, ret=%d", ret);

		psm_timer_arm(3, psm_locked_get32(&psm_cfg_store[3]));
	}

	if (ev & 0x1000) {
		psm_event_clr(0x1000);
		psm_state_set(0);
	} else if (ev & 0x51) {
		/* ⚠ FAITHFUL: 0x51 is deliberately NOT cleared, as in the vendor's
		   driver: the bits stay pending for the next state's handler. Do not
		   "fix" this. */
		psm_state_set(2);
	} else if (ev & 0x80) {
		psm_event_clr(0x80);
		psm_state_set(4);
	}

	return ONU_STATUS_OK;
}

static enum onu_errorcode psm_fsm_s8_watch_aware(struct onu_control *ctrl)
{
	uint16_t ev;
	union ploam_up_msg msg;
	int ret;

	ev = psm_event_is_set(0x30fd);

	if (ev & 0x2c)
		psm_event_clr(0x2c);

	if (ev & 0x2000) {
		ONU_DEBUG_MSG("PSM state WATCH_AWARE");
		psm_event_clr(0x2000);

		psm_wait_timeout_ms = 50;

		memset(&msg, 0, sizeof(msg));
		msg.message.onu_id = ctrl->ploam_ctx.onu_id;
		msg.message.msg_id = 0x0a;
		msg.message.content[0] = 0x03;

		ret = ploam_msg_send(&ctrl->ploam_ctx, &msg, 1);
		if (ret != 0)
			ONU_DEBUG_MSG("PSM SR WATCHFUL SLEEP send failed, ret=%d", ret);

		psm_timer_arm(3, psm_locked_get32(&psm_cfg_store[3]));
	}

	if (ev & 0x1000) {
		psm_event_clr(0x1000);
		psm_state_set(0);
	} else if (ev & 0x51) {
		/* ⚠ FAITHFUL: 0x51 deliberately NOT cleared, same as state 9. */
		psm_state_set(2);
	} else if (ev & 0x80) {
		psm_event_clr(0x80);
		psm_state_set(6);
	}

	return ONU_STATUS_OK;
}

static enum onu_errorcode (* const psm_fsm_handler[11])(struct onu_control *ctrl) = {
	psm_fsm_s0_idle,
	psm_fsm_s1_active,
	psm_fsm_s2_active_held,
	psm_fsm_s3_active_free,
	psm_fsm_s4_asleep,
	psm_fsm_s5_listen,
	psm_fsm_s6_watch,
	psm_fsm_s7_doze_aware,
	psm_fsm_s8_watch_aware,
	psm_fsm_s9_sleep_aware,
	psm_fsm_s10,
};

typedef char psm_fsm_handler_is_11[
	(sizeof(psm_fsm_handler) / sizeof(psm_fsm_handler[0]) == 11) ? 1 : -1];
typedef char psm_state_time_is_11[
	(sizeof(psm_fsm_time) / sizeof(psm_fsm_time[0]) == 11) ? 1 : -1];


static int32_t psm_fsm_thread(IFXOS_ThreadParams_t *param)
{
	struct onu_control *ctrl = (struct onu_control *)param->nArg1;
	unsigned long flags = 0;
	uint32_t t0, elapsed, state, mode;
	uint16_t pending;
	uint8_t optic_tx;
	int32_t rc;
	enum onu_errorcode ret;

	ONU_DEBUG_MSG("PSM thread started...");

	while (param->bRunning == IFX_TRUE && param->bShutDown == IFX_FALSE) {

		t0 = (uint32_t)IFXOS_ElapsedTimeMSecGet(0);
		rc = 0;

		if (IFXOS_EventWait(&psm_event, psm_wait_timeout_ms, &rc) != IFX_SUCCESS) {
			if (rc != 1)
				break;

			state = psm_state_store[0];

			if ((state & ~2u) != 0 && state != 4) {

				optic_tx = 0;

				gtc_frm_reset();

				if (state == 6) {
					(void)psm_event_set(0x4000);
				} else if (state == 10) {
					if (optic_tx_status_get(&optic_tx) != 0) {
						ONU_DEBUG_MSG("PSM Optic Tx status get failed");
						ONU_DEBUG_ERR("PSM event poll failed, ret=%d", -1);
					} else if (gtc_ll_ds_sf_state_get() == 3 && optic_tx != 0) {
						(void)psm_event_set(0x400);
					}
				} else if (state == 3) {
					onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
					mode = psm_cfg_store[0];
					(onu_spin_lock_release)(&psm_lock,
								ONU_LOCK_MODE_NONE, flags,
								"psm_locked_memcpy");

					if (mode == 2)
						(void)psm_event_set(0x0002);
					else if (mode == 4)
						(void)psm_event_set(0x0008);
					else if (mode == 1)
						(void)psm_event_set(0x0004);
				}
			}
			/* ===== end POLL BLOCK ===== */
		}


		elapsed = (uint32_t)IFXOS_ElapsedTimeMSecGet((IFX_time_t)t0);

		onu_spin_lock_get(&psm_lock, ONU_LOCK_MODE_NONE, &flags);
		psm_fsm_time[psm_state_store[0]] += elapsed;
		(onu_spin_lock_release)(&psm_lock, ONU_LOCK_MODE_NONE, flags,
					"psm_fsm_time_update");

		pending = psm_event_is_set(0x7fff);
		if (pending != 0) {
			ONU_DEBUG_MSG("PSM got event(s) 0x%04X", pending);

			state = psm_state_store[0];

			ret = psm_fsm_handler[state](ctrl);

			if (ret != ONU_STATUS_OK)
				ONU_DEBUG_ERR("PSM FSM failed, ret=%d", ret);
		}
	}

	ONU_DEBUG_MSG("PSM thread stopped");
	return 0;
}


int psm_init(struct onu_control *ctrl)
{
	psm_state_store[0]    = 0;
	psm_state_store[1]    = 0;
	psm_timer_reason      = 0;
	psm_cfg_store[0]      = 0;
	psm_fsm_cfg_store[0]  = 1000;
	psm_fsm_cfg_store[1]  = 100;
	psm_wait_timeout_ms   = 1000;

	if (onu_spin_lock_init(&psm_lock, "psm") != 0)
		return -1;


	if (IFXOS_EventInit(&psm_event) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("PSM wakeup event init failed!");	/* $LC40, level 2 */
		return -1;
	}

	if (IFXOS_ThreadInit(&psm_thread_ctx, "psm", psm_fsm_thread,
			     0x1000, 5, (ulong_t)ctrl, 0) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("PSM thread init failed!");	/* $LC41, level 2 */
		return -1;
	}

	return 0;
}


void psm_thread_stop(void)
{
	if (psm_thread_ctx.bValid != IFX_TRUE)
		return;			/* psm_init never ran, or already stopped */

	psm_thread_ctx.thrParams.bShutDown = IFX_TRUE;	/* 1. RAISE */
	(void)IFXOS_EventWakeUp(&psm_event);		/* 2. WAKE (self-validating) */
	(void)IFXOS_ThreadDelete(&psm_thread_ctx, 2000);
}

static void octrlg_totals_read(void *out)
{
	uint32_t *o = (uint32_t *)out;

	if ((onu_register_read((void *)octrlg) & 1) == 0) {
		memset(out, 0, 0x28);			/* gate off: zeroed struct */
		return;
	}
	o[5] = onu_register_read((uint8_t *)octrlg + 0x980c);
	o[1] = onu_register_read((uint8_t *)octrlg + 0x9800);
	o[4] = 0;						/* 0x10 */
	o[0] = 0;						/* 0x00 */
	o[3] = onu_register_read((uint8_t *)octrlg + 0x9810);
	o[7] = onu_register_read((uint8_t *)octrlg + 0x9814);
	o[2] = 0;						/* 0x08 */
	o[9] = onu_register_read((uint8_t *)octrlg + 0x9804);
	o[6] = 0;						/* 0x18 */
	o[8] = onu_register_read((uint8_t *)octrlg + 0x9808);
}

static void ictrlg_totals_read(void *out)
{
	uint32_t *o = (uint32_t *)out;
	uint64_t comp;

	if ((onu_register_read((void *)ictrlg) & 1) == 0) {
		memset(out, 0, 0x48);
		return;
	}
	o[7]  = onu_register_read((uint8_t *)ictrlg + 0x64);
	o[6]  = 0;						/* 0x18 */
	o[11] = onu_register_read((uint8_t *)ictrlg + 0x6c);
	o[10] = 0;						/* 0x28 */
	o[15] = onu_register_read((uint8_t *)ictrlg + 0x74);
	o[14] = 0;						/* 0x38 */
	o[1]  = onu_register_read((uint8_t *)ictrlg + 0x58);
	o[0]  = 0;						/* 0x00 */
	o[5]  = onu_register_read((uint8_t *)ictrlg + 0x60);
	o[4]  = 0;						/* 0x10 */
	comp  = (uint64_t)onu_register_read((uint8_t *)gtc + 0x84);
	comp += onu_register_read((uint8_t *)ictrlg + 0x64);
	comp += o[1];
	comp += onu_pon_load_comp_reasserr(onu_register_read((uint8_t *)ictrlg + 0x68));
	o[16] = (uint32_t)(comp >> 32);				/* 0x40 hi */
	o[17] = (uint32_t)comp;					/* 0x44 lo */
}


extern enum onu_errorcode gtc_total_counter_get(struct onu_device *p_dev, void *buf);

enum onu_errorcode gtc_total_counter_get(struct onu_device *p_dev, void *buf)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t f[42];			/* 0xa8 / 4 = 42 words = 21 x 64-bit BE (hi@even, lo@odd) */
	uint32_t oc[10] = { 0 };	/* octrlg 0x28 */
	uint32_t ic[18] = { 0 };
	uint32_t gc[11];		/* gtc_cnt P1..P11 */

	memset(f, 0, sizeof(f));
	octrlg_totals_read(oc);
	ictrlg_totals_read(ic);
	gtc_cnt_get(&gc[0], &gc[1], &gc[2], &gc[3], &gc[4], &gc[5],
		    &gc[6], &gc[7], &gc[8], &gc[9], &gc[10]);

	/* 0  SW accum A (high word, then low word) = ctrl->gtc_total_berr, big-endian word order */
	f[0]  = (uint32_t)(ctrl->gtc_total_berr >> 32);
	f[1]  = (uint32_t)ctrl->gtc_total_berr;
	f[3]  = gc[0];					/* 1  gtc 0x80 */
	f[5]  = gc[1];					/* 2  gtc 0x84 */
	f[7]  = gc[2];					/* 3  gtc 0x88 */
	f[9]  = gc[3];					/* 4  gtc 0x8c */
	f[11] = gc[4];					/* 5  gtc 0xa4 */
	f[13] = gc[5];					/* 6  gtc 0x98 */
	f[15] = gc[6];					/* 7  gtc 0x9c */
	f[17] = gc[7];					/* 8  gtc 0xa0 */
	f[19] = ctrl->gtc_fec_seconds_mirror;		/* 9 SW accum C = fec_seconds low word */
	f[21] = oc[1];					/* 10 octrlg 0x9800 */
	f[23] = oc[3];					/* 11 octrlg 0x9810 */
	f[25] = oc[5];					/* 12 octrlg 0x980c */
	f[27] = gc[8];					/* 13 gtc 0x90 */
	f[31] = gc[1];					/* 15 DUP of field 2 (gtc 0x84) */
	f[33] = ic[5];					/* 16 ictrlg 0x60 */
	f[34] = ic[16]; f[35] = ic[17];			/* 17 ictrlg composite (hi/lo) */
	f[37] = ic[1];					/* 18 ictrlg 0x58 */
	f[39] = gc[9];					/* 19 gtc 0x2f4 */
	f[41] = gc[10];					/* 20 gtc 0x2f8 */

	memcpy(buf, f, 0xa8);
	return ONU_STATUS_OK;
}

enum onu_errorcode lan_egress_discard_total(struct onu_control *ctrl, uint8_t uni, void *out8)
{
	struct gpe_table_entry entry;
	const uint8_t *eb = (const uint8_t *)&entry;
	uint32_t *o = (uint32_t *)out8;
	enum onu_errorcode ret;
	uint64_t total = 0;
	unsigned int i, q0;

	o[0] = 0;
	o[1] = 0;
	memset(&entry, 0, sizeof(entry));
	entry.id = 0x43;
	entry.instance = 0x3f;
	entry.index = uni;
	ret = gpe_table_entry_intresp(ctrl, &entry, ONU_GPE_COP_GET);
	if (ret != ONU_STATUS_OK)
		return ret;
	if ((eb[0x10] & 0x80) == 0)
		return (enum onu_errorcode)-6011;
	q0 = eb[0x22];
	for (i = 0; i < 8; i++) {
		uint32_t qdc[4] = { 0 };
		if (tmu_equeue_discard_counters_get((q0 + i) & 0xff, qdc) != 0)
			return ONU_STATUS_ERR;
		total += (uint64_t)qdc[0] + qdc[1] + qdc[2] + qdc[3];
	}
	o[0] = (uint32_t)(total >> 32);		/* out8 hi */
	o[1] = (uint32_t)total;			/* out8 lo */
	return ONU_STATUS_OK;
}

extern enum onu_errorcode lan_total_counter_get(struct onu_device *p_dev, const void *in, void *out);

enum onu_errorcode lan_total_counter_get(struct onu_device *p_dev, const void *in, void *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	const uint8_t *ib = (const uint8_t *)in;
	uint8_t *ob = (uint8_t *)out;
	uint32_t port_idx = *(const uint32_t *)in;
	uint8_t rev, in_b3;
	enum onu_errorcode ret;

	if (port_idx >= 4) {
		ONU_DEBUG_ASSERT751("lan_total_counter_get", 3410, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;		/* -5 */
	}
	rev = (uint8_t)(3u - onu_lport2pport.map[port_idx]);
	in_b3 = ib[3];
	memset(ob + 4, 0, 0x170);

	if (octrll_counter_get(rev, (struct octrll_counter *)(ob + 0xac)) != 0)
		return (enum onu_errorcode)-1;
	if (ictrll_counter_get(rev, (struct ictrll_counter *)(ob + 0x4)) != 0)
		return (enum onu_errorcode)-1;

	*(uint32_t *)(ob + 0x5c) = 0;			/* iqm 64-bit BE: hi = 0 */
	*(uint32_t *)(ob + 0x60) = iqm_iqueue_discard_counter_get(port_idx);	/* lo = retval */

	ret = sce_lan_cnt_get(ctrl, in_b3, (struct sce_lan_counter *)(ob + 0x74));
	if (ret != ONU_STATUS_OK)
		return ret;				/* passthrough */

	eim_mac_cnt_get(rev, (struct mac_counter *)(ob + 0xf4));

	ret = lan_egress_discard_total(ctrl, in_b3, ob + 0x16c);
	if (ret != ONU_STATUS_OK)
		return ret;				/* passthrough */

	*(uint32_t *)ob = port_idx;			/* echo port index on full success */
	return ONU_STATUS_OK;
}

static enum onu_errorcode meter_cfg_set(struct onu_device *p_dev,
					const bool enable,
					const struct gpe_meter_cfg *cfg)
{
	uint16_t index = (uint16_t)cfg->index;
	struct tbm_token_bucket_meter_params tbmt;
	uint32_t pir, cir, pbs, cbs;
	int16_t mod;

	UNUSED_PARAM_DEV;

	/* always set both meters, hardware does the logic if really both are
	   used in the end */
	/* set first bucket meter */
	if (index > ONU_GPE_MAX_TBM - 2) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2460, "index > ONU_GPE_MAX_TBM - 2");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (index & 1) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2461, "index & 1");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* The default value 0 accepts the ONU's factory default policy */
	pir = cfg->pir == 0 ? ONU_GPE_METER_PIR_DEF : cfg->pir;
	/* The default value 0 accepts the ONU's factory default policy */
	pbs = cfg->pbs == 0 ? ONU_GPE_METER_PBS_DEF : cfg->pbs;
	cbs = cfg->cbs == 0 ? ONU_GPE_METER_CBS_DEF : cfg->cbs;

	/* Treat values < ONU_GPE_METER_PIR_MIN as ONU_GPE_METER_PIR_MIN */
	pir = pir < ONU_GPE_METER_PIR_MIN ?
					ONU_GPE_METER_PIR_MIN : pir;
	/* Treat values < ONU_GPE_METER_CIR_MIN as ONU_GPE_METER_CIR_MIN */
	cir = cfg->cir < ONU_GPE_METER_CIR_MIN ?
					ONU_GPE_METER_CIR_MIN : cfg->cir;

	if(pir > ONU_GPE_METER_PIR_MAX) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2476, "pir > ONU_GPE_METER_PIR_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if(pbs > ONU_GPE_METER_PBS_MAX) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2477, "pbs > ONU_GPE_METER_PBS_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if(cir > ONU_GPE_METER_CIR_MAX) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2478, "cir > ONU_GPE_METER_CIR_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if(cbs > ONU_GPE_METER_CBS_MAX) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2479, "cbs > ONU_GPE_METER_CBS_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (pir > ONU_GPE_METER_ACCURACY_LIMIT)
		ONU_DEBUG_WRN("PIR value %u > %lu may reduce meter accuracy",
			      pir, (unsigned long)ONU_GPE_METER_ACCURACY_LIMIT);
	if (cir > ONU_GPE_METER_ACCURACY_LIMIT)
		ONU_DEBUG_WRN("CIR value %u > %lu may reduce meter accuracy",
			      cir, (unsigned long)ONU_GPE_METER_ACCURACY_LIMIT);

	tbmt.tbe  = enable ? 1 : 0;
	tbmt.tbid = index;
	mod  = find_meter_mode(cfg);
	if (mod < 0) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2491, "mod < 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	tbmt.mod = mod;

	tbmt.rate = cir;
	tbmt.mbs  = cbs;
	tbm_meter_cfg_set(&tbmt);

	tbmt.tbe  = enable ? 1 : 0;
	tbmt.tbid = index + 1;
	mod  = find_meter_mode(cfg);
	if (mod < 0) {
		ONU_DEBUG_ASSERT751("meter_cfg_set", 2502, "mod < 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	tbmt.mod = mod;

	tbmt.rate = pir;
	tbmt.mbs  = pbs;
	tbm_meter_cfg_set(&tbmt);

	return ONU_STATUS_OK;
}

static enum onu_errorcode meter_cfg_get(struct onu_device *p_dev,
					const uint16_t meter_idx,
					bool *enabled,
					struct gpe_meter_cfg *cfg)
{
	uint16_t index = (uint16_t)meter_idx;
	struct tbm_token_bucket_meter_params tbmt;

	UNUSED_PARAM_DEV;

	if (index > ONU_GPE_MAX_TBM - 2) {
		ONU_DEBUG_ASSERT751("meter_cfg_get", 2523, "index > ONU_GPE_MAX_TBM - 2");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (index & 1) {
		ONU_DEBUG_ASSERT751("meter_cfg_get", 2524, "index & 1");
		return ONU751_VALUE_RANGE_ERR;
	}

	cfg->index = meter_idx;

	/* read first meter */
	tbmt.tbid = index;
	tbm_meter_cfg_get(&tbmt);

	*enabled = tbmt.tbe ? true : false;
	cfg->cir = tbmt.rate;
	cfg->cbs = tbmt.mbs;

	/* read second meter */
	tbmt.tbid = index + 1;
	tbm_meter_cfg_get(&tbmt);

	*enabled = tbmt.tbe ? true : false;
	cfg->pir = tbmt.rate;
	cfg->pbs = tbmt.mbs;

	/* both meters have the same color awareness */
	cfg->color_aware = (tbmt.mod == 1 || tbmt.mod == 3) ? true : false;

	/* both meters have the same mode */
	cfg->mode = (tbmt.mod == 0 || tbmt.mod == 1) ?
					GPE_METER_RFC4115 : GPE_METER_RFC2698;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_meter_create(struct onu_device *p_dev,
				    struct gpe_meter *param)
{
	enum onu_errorcode ret;
	uint16_t i;
	bool enabled;
	struct gpe_meter_cfg cfg;
	unsigned long flags = 0;

	onu_spin_lock_get(&meter_lock, ONU_LOCK_MODE_NONE, &flags);

	for (i = 0; i < ONU_GPE_MAX_TBM; i+=2) {
		ret = meter_cfg_get(p_dev, i, &enabled, &cfg);
		if (ret != ONU_STATUS_OK)
			break;

		if (enabled)
			continue;

		/* set default values */
		cfg.cir = ONU_GPE_METER_CIR_DEF;
		cfg.pir = ONU_GPE_METER_PIR_DEF;
		cfg.cbs = ONU_GPE_METER_CBS_DEF;
		cfg.pbs = ONU_GPE_METER_PBS_DEF;
		cfg.mode = GPE_METER_RFC4115;

		ret = meter_cfg_set(p_dev, true, &cfg);
		param->index = i;
		break;
	}

	if (enabled && ret == ONU_STATUS_OK)
		ret = GPE_STATUS_NOT_AVAILABLE;

	onu_spin_lock_release(&meter_lock, ONU_LOCK_MODE_NONE, flags);

	return ret;
}

enum onu_errorcode gpe_meter_block_create(struct onu_device *p_dev, const void *in, void *out)
{
	const uint32_t *pin = (const uint32_t *)in;
	uint32_t *pout = (uint32_t *)out;
	uint32_t count = pin[0];
	uint16_t id, run_start = 0, run = 0, i;
	bool enabled;
	struct gpe_meter_cfg cfg;
	enum onu_errorcode ret = GPE_STATUS_NOT_AVAILABLE;	/* -0xbc3 until a free run is claimed */
	unsigned long flags = 0;

	if (count > (ONU_GPE_MAX_TBM / 2)) {
		ONU_DEBUG_ASSERT751("gpe_meter_block_create", 2699, "in->val > (ONU_GPE_MAX_TBM / 2)");
		return ONU751_VALUE_RANGE_ERR;			/* -5 */
	}
	if (count == 0) {
		ONU_DEBUG_ASSERT751("gpe_meter_block_create", 2700, "in->val == 0");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_spin_lock_get(&meter_lock, ONU_LOCK_MODE_NONE, &flags);

	/* phase 1: find `count` consecutive free meter-pairs */
	for (id = 0; id < ONU_GPE_MAX_TBM; id += 2) {
		if (meter_cfg_get(p_dev, id, &enabled, &cfg) == ONU_STATUS_OK && !enabled) {
			if (run == 0)
				run_start = id;
			if (++run >= (uint16_t)count)
				break;
		} else {
			run = 0;
		}
	}

	if (run >= (uint16_t)count) {
		ret = ONU_STATUS_OK;
		for (i = 0; i < (uint16_t)count; i++) {
			cfg.index = run_start + i * 2;
			cfg.cir   = ONU_GPE_METER_CIR_MAX;
			cfg.pir   = ONU_GPE_METER_PIR_MAX;
			cfg.cbs   = ONU_GPE_METER_CBS_MAX;
			cfg.pbs   = ONU_GPE_METER_PBS_MAX;
			cfg.mode  = GPE_METER_RFC4115;
			ret = meter_cfg_set(p_dev, true, &cfg);
			if (ret != ONU_STATUS_OK)
				break;
		}
	}

	onu_spin_lock_release(&meter_lock, ONU_LOCK_MODE_NONE, flags);

	pout[0] = count;		/* echo */
	pout[1] = run_start;		/* allocated base meter id */
	return ret;
}

enum onu_errorcode gpe_meter_delete(struct onu_device *p_dev,
				    const struct gpe_meter *param)
{
	enum onu_errorcode ret;
	bool enabled = false;
	struct gpe_meter_cfg cfg;
	unsigned long flags = 0;

	onu_spin_lock_get(&meter_lock, ONU_LOCK_MODE_NONE, &flags);

	ret = meter_cfg_get(p_dev, param->index, &enabled, &cfg);
	if (ret == ONU_STATUS_OK) {
		if (!enabled) {
			ret = GPE_STATUS_NOT_AVAILABLE;
		} else {
			cfg.index = param->index;
			ret = meter_cfg_set(p_dev, false, &cfg);
		}
	}

	onu_spin_lock_release(&meter_lock, ONU_LOCK_MODE_NONE, flags);

	return ret;
}

/** The gpe_meter_cfg_set function is used to configure two selected Token
    Bucket Meters (TBM) for CIR/CBS and PIR/PBS, respectively. If only a single
    meter shall be configured, both indexes are set to the same value.
*/
/** Hardware Programming Details
    The following hardware functions must be configured:
    - token_bucket_index_cir: select a free Token Bucket Meter (TBM) with
                              0 =< nTokenBucketMeterCirIndex <
                                  ONU_GPE_METER_TABLE_SIZE - 1
                            TBM, TBMTC.TBID = nTokenBucketMeterCirIndex
                                 TBMTC.SEL  = SELCFG
                                 TBMTC.RW   = WR

    - token_bucket_cir:      TBM, TBMTR0.EN  = EN
                                 TBMTR0.MOD = ingress_coloring_mode
                                 TBMTR0.MRE = max(ceil(log2(bTokenBucketCir*
                  ONU_GPE_IQM_CLOCK_RATE))-12,0)
                                 TBMTR0.MRM = ceil(bTokenBucketCir*
               ONU_GPE_IQM_CLOCK_RATE/(2**TBMTR0.MRE))

    - token_bucket_index_pir: if (token_bucket_index_cir ==
                     token_bucket_index_pir),
                            ignore the second configuration (PIR/PBS), else
                            select a free Token Bucket Meter (TBM) with
                            0 =< nTokenBucketMeterIndex <
                   ONU_GPE_METER_TABLE_SIZE - 1
                            TBM, TBMTC.TBID = nTokenBucketMeterPirIndex
                                 TBMTC.SEL  = SELCFG
                                 TBMTC.RW   = WR
                            If available, use token_bucket_index_pir =
                       token_bucket_index_cir + 1

    - token_bucket_pir:      TBM, TBMTR0.EN  = EN
                                 TBMTR0.MOD = ingress_coloring_mode
                                 TBMTR0.MRE = max(ceil(log2(bTokenBucketPir*
                  ONU_GPE_IQM_CLOCK_RATE))-12,0)
                                 TBMTR0.MRM = ceil(bTokenBucketPir*
               ONU_GPE_IQM_CLOCK_RATE/(2**TBMTR0.MRE))

    - token_bucket_cbs:      TBM, TBMTC.TBID = nTokenBucketMeterCirIndex
                                 TBMTC.SEL  = SELCFG
                                 TBMTC.RW   = WR
                                 TBMTR2.MBS = token_bucket_cbs

    - token_bucket_pbs:      TBM, TBMTC.TBID = nTokenBucketMeterPirIndex
                                 TBMTC.SEL  = SELCFG
                                 TBMTC.RW   = WR
                                 TBMTR2.MBS = token_bucket_pbs

    - mode:        TBM, TBMTC.TBID = nTokenBucketMeterCirIndex
    - color_aware:               TBMTC.SEL  = SELCFG
                                 TBMTC.RW   = WR
                                 TBMTR0.MOD = set the selected mode (see below)

                                 TBMTC.TBID = nTokenBucketMeterPirIndex
                                 TBMTC.SEL  = SELCFG
                                 TBMTC.RW   = WR
                                 TBMTR0.MOD = set the selected mode (see below)

       (mode == GPE_METER_RFC4115) && (color_aware == false): MOD = 0
       (mode == GPE_METER_RFC4115) && (color_aware == true) : MOD = 1
       (mode == GPE_METER_RFC2698) && (color_aware == false): MOD = 2
       (mode == GPE_METER_RFC2698) && (color_aware == true) : MOD = 3

    - egress_coloring_mode:

      The handling of the egress coloring mode depends on the meter
      position in the system (as defined by the OMCI MIB).

      Case 1: The Meter (Traffic Descriptor) is connected to a GEM port
              (GEM Port Network CTP)

      meter_position == GPE_METER_GEM_PORT

      Configure the egress coloring mode in the GEM Port upstream table with
        nTableId = ONU_GPE_US_GEM_PORT_TABLE_ID
        egress_color_marking = (uint8_t)egress_coloring_mode

      Case 2: The Meter (Traffic Descriptor) is connected to a bridge port
              (MAC Bridge Port Configuration data)

      meter_position == GPE_METER_BRIDGE_PORT

      Configure the egress coloring mode in the Bridge Port table with
        nTableId = ONU_GPE_BRIDGE_PORT_TABLE_ID
        egress_color_marking = (uint8_t)egress_coloring_mode

    - ingress_coloring_mode:
      The handling of the ingress coloring mode depends on the meter
      position in the system (as defined by the OMCI MIB).

      Case 1: The Meter (Traffic Descriptor) is connected to a GEM port
              (GEM Port Network CTP)

      meter_position == GPE_METER_GEM_PORT

      Configure the egress coloring mode in the GEM Port downstream table with
        nTableId = ONU_GPE_US_GEM_PORT_TABLE_ID
        ingress_color_marking = (uint8_t)ingress_coloring_mode
      \remark This is currently not supported by the GEM port downstream table

      Case 2: The Meter (Traffic Descriptor) is connected to a bridge port
              (MAC Bridge Port Configuration data)

      meter_position == GPE_METER_BRIDGE_PORT

      Configure the egress coloring mode in the Bridge Port table with
        nTableId = ONU_GPE_BRIDGE_PORT_TABLE_ID
        ingress_color_marking = (uint8_t)ingress_coloring_mode
*/
enum onu_errorcode gpe_meter_cfg_set(struct onu_device *p_dev,
				     const struct gpe_meter_cfg *param)
{
	enum onu_errorcode ret;
	bool enabled = false;
	struct gpe_meter_cfg cfg;
	unsigned long flags = 0;

	onu_spin_lock_get(&meter_lock, ONU_LOCK_MODE_NONE, &flags);

	ret = meter_cfg_get(p_dev, param->index, &enabled, &cfg);
	if (ret == ONU_STATUS_OK) {
		if (!enabled) {
			ret = GPE_STATUS_NOT_AVAILABLE;
		} else {
			ret = meter_cfg_set(p_dev, true, param);
		}
	}

	onu_spin_lock_release(&meter_lock, ONU_LOCK_MODE_NONE, flags);

	return ret;
}

/** Hardware Programming Details
    \remark gpe_meter_cfg_get hardware programming details:

    See \ref gpe_meter_cfg. If only a single meter needs to be read,
    use the same index for CIR/CBS and PIR/PBS.
    The identical parameters are reported for both.
*/
enum onu_errorcode gpe_meter_cfg_get(struct onu_device *p_dev,
				     const struct gpe_meter *in,
				     struct gpe_meter_cfg *out)
{
	enum onu_errorcode ret;
	bool enabled = false;
	unsigned long flags = 0;

	onu_spin_lock_get(&meter_lock, ONU_LOCK_MODE_NONE, &flags);

	ret = meter_cfg_get(p_dev, in->index, &enabled, out);
	if (!enabled && ret == ONU_STATUS_OK)
		ret = GPE_STATUS_NOT_AVAILABLE;

	onu_spin_lock_release(&meter_lock, ONU_LOCK_MODE_NONE, flags);

	return ret;
}

enum onu_errorcode gpe_meter_status_get(struct onu_device *p_dev,
					const struct gpe_meter *in,
					struct gpe_meter_status *out)
{
	/** \todo implementation to be completed*/
	struct tbm_tbmt_entry tbmt;

	if (in->index > ONU_GPE_MAX_TBM - 1) {
		ONU_DEBUG_ASSERT751("gpe_meter_status_get", 2674, "in->index > ONU_GPE_MAX_TBM - 1");
		return ONU751_VALUE_RANGE_ERR;
	}

	tbmt.tbid = in->index;
	tbm_meter_get(&tbmt);

	out->index = in->index;
	out->tbc = tbmt.tbc;
	out->lts = tbmt.lts;
	out->ets = tbmt.ets;
	out->vts = tbmt.vts;

	return ONU_STATUS_OK;
}


/** The gpe_parser_cfg_set function is used to configure the ingress packet
    parser module.
*/
/** Hardware Programming Details
    The following parameters can be configured:
    - Ethertype to detect VLAN tags
      Up to four different Ethertypes can be configured (4 x 2 byte)
      - default: 0x8100, 0x88a8, 0x9100, 0x8100
    - Ethertype to detect Lantiq-specific "Special Tags" (1 x 2 byte)
      - default: 0x809b

    The GPE initialization sets the parser's default values. This can be done by
    calling this function. No need to call this function from the application
    code if the default setting is sufficient for the application.
*/
enum onu_errorcode gpe_parser_cfg_set(struct onu_device *p_dev,
				      const struct gpe_parser_cfg *param)
{
	enum onu_errorcode ret;
	struct gpe_table_entry entry;

	memset(&entry, 0x00, sizeof(entry));

	entry.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;

	entry.index = ONU_GPE_CONST_TPID_AB;
	entry.data.constants.entry_data = param->tpid[1] << 16 | param->tpid[0];
	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;

	entry.index = ONU_GPE_CONST_TPID_CD;
	entry.data.constants.entry_data = param->tpid[3] << 16 | param->tpid[2];
	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;


	entry.id = ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = 0;
	entry.data.ethertype_exception.spec_ethertype =	param->special_tag &
									0xFFFF;
	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;

	return ONU_STATUS_OK;
}

/** Hardware Programming Details
    \remark gpe_parser_cfg_get hardware programming details:

    See \ref gpe_parser_cfg_set.
*/
enum onu_errorcode gpe_parser_cfg_get(struct onu_device *p_dev,
				      struct gpe_parser_cfg *out)
{
	enum onu_errorcode ret;
	struct gpe_table entry_in;
	struct gpe_table_entry entry_out;

	entry_in.id = ONU_GPE_CONSTANTS_TABLE_ID;
	entry_in.instance = ONU_GPE_ALL_PE_MASK;

	entry_in.index = ONU_GPE_CONST_TPID_AB;
	ret = gpe_table_entry_get(p_dev, &entry_in, &entry_out);
	if (ret != ONU_STATUS_OK)
		return ret;

	out->tpid[0] = entry_out.data.constants.entry_data & 0x0000FFFF;
	out->tpid[1] = (entry_out.data.constants.entry_data & 0xFFFF0000) >> 16;

	entry_in.index = ONU_GPE_CONST_TPID_CD;
	ret = gpe_table_entry_get(p_dev, &entry_in, &entry_out);
	if (ret != ONU_STATUS_OK)
		return ret;

	out->tpid[2] = entry_out.data.constants.entry_data & 0x0000FFFF;
	out->tpid[3] = (entry_out.data.constants.entry_data & 0xFFFF0000) >> 16;

	entry_in.id = ONU_GPE_ETHERTYPE_EXCEPTION_TABLE_ID;
	entry_in.instance = ONU_GPE_ALL_PE_MASK;
	entry_in.index = 0;
	ret = gpe_table_entry_get(p_dev, &entry_in, &entry_out);
	if (ret != ONU_STATUS_OK)
		return ret;

	out->special_tag = entry_out.data.ethertype_exception.spec_ethertype;

	return ONU_STATUS_OK;
}

/** The gpe_ethertype_filter_cfg_set function is used to set the
    Ethertype filter table and its corresponding LAN port table
*/
enum onu_errorcode
gpe_ethertype_filter_cfg_set(struct onu_device *p_dev,
			     const struct gpe_ethertype_filter_cfg *param)
{
	enum onu_errorcode ret;
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	uint16_t ethcnt;
	unsigned long flags = 0;

	if (param->num_valid_ethertypes > ONU_GPE_MAX_ETHFILT ||
	    param->ethertype_filter_pointer > ONU_GPE_MAX_ETHFILT) {
		ONU_DEBUG_ASSERT751("gpe_ethertype_filter_cfg_set", 7013, "param->num_valid_ethertypes > ONU_GPE_MAX_ETHFILT || param->ethertype_filter_pointer > ONU_GPE_MAX_ETHFILT");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);

	/* 1.) table entry get with idx on LAN port table */
	entry.id = ONU_GPE_LAN_PORT_TABLE_ID;
	entry.index = param->lanport_index;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	ret = TABLE_GET(ctrl, &entry);

	if (ret) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"gpe_ethertype_filter_cfg_set");
		return ret;
	}

	entry.data.lan_port.ethertype_filter_pointer =
				       param->ethertype_filter_pointer;
	entry.data.lan_port.ethertype_filter_mode =
				       param->whitelist_mode;
	entry.data.lan_port.ethertype_filter_enable =
				       param->num_valid_ethertypes == 0 ? 0 : 1;

	/* 2.) table entry set with modified values at idx on LAN port table */
	entry.id = ONU_GPE_LAN_PORT_TABLE_ID;
	entry.index = param->lanport_index;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	ret = gpe_table_entry_set(p_dev, &entry);
	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"gpe_ethertype_filter_cfg_set");
	if (ret)
		return ret;

	/* 3.) perform multiple table entry set on Ethertype filter table
	       starting with index ethertype_filter_pointer and increment */
	for (ethcnt = 0; ethcnt < param->num_valid_ethertypes; ethcnt++) {

		/* write Ethertype filter table */
		entry.id = ONU_GPE_ETHERTYPE_FILTER_TABLE_ID;
		entry.data.ethertype.ethertype = param->ethertype[ethcnt];
		entry.data.ethertype.unused = 0;
		entry.data.ethertype.valid = 1; /* always valid */
		entry.data.ethertype.end = 0;

		if (ethcnt == param->num_valid_ethertypes-1)
			entry.data.ethertype.end = 1;

		entry.index = param->ethertype_filter_pointer + ethcnt;
		ret = gpe_table_entry_write(p_dev, &entry);

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;
	}

	return ONU_STATUS_OK;
}

/** The gpe_ethertype_filter_cfg_get function is used to get all entries
 	from the Ethertype filter table for its corresponding LAN port index
*/
enum onu_errorcode
gpe_ethertype_filter_cfg_get(struct onu_device *p_dev,
			     const struct gpe_ethertype_filter_index *in,
			     struct gpe_ethertype_filter_cfg *out)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	uint16_t ethcnt;
	uint16_t valid_eth;
	uint32_t end, valid;
	uint16_t ethertype_filter_pointer;

	/* 1.) table entry get with idx on LAN port table table */
	entry.id = ONU_GPE_LAN_PORT_TABLE_ID;
	entry.index = in->lanport_index;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	ret = TABLE_GET(ctrl, &entry);

	if (ret)
		return ret;

	out->lanport_index = in->lanport_index;
	out->whitelist_mode = entry.data.lan_port.ethertype_filter_mode;
	out->ethertype_filter_pointer =
				entry.data.lan_port.ethertype_filter_pointer;

	ethertype_filter_pointer = entry.data.lan_port.ethertype_filter_pointer;

	/* 2.) perform multiple table entry get on Ethertype filter table
	       and check for valid bits, stop at end bit */
	valid_eth = 0;
	for (ethcnt = 0; ethcnt < ONU_GPE_MAX_ETHFILT; ethcnt++) {

		entry.id = ONU_GPE_ETHERTYPE_FILTER_TABLE_ID;
		entry.index = ethertype_filter_pointer + ethcnt;
		ret = TABLE_READ(ctrl, &entry);

		if (ret || entry.result != COP_STATUS_SUCCESS)
			return ret;

		end = entry.data.ethertype.end;
		valid = entry.data.ethertype.valid;

		if (valid) {
			valid_eth++;
			out->ethertype[ethcnt] = entry.data.ethertype.ethertype;
		}
		if (end)
			break;
	}

	out->num_valid_ethertypes = valid_eth;

	return ONU_STATUS_OK;
}

/** The gpe_token_bucket_shaper_create function is used to attach a Token
    Bucket Shaper (TBS) to a scheduler input and enable it.
*/
enum onu_errorcode
gpe_token_bucket_shaper_create(struct onu_device *p_dev,
			       const struct gpe_token_bucket_shaper *param)
{
	struct tmu_token_bucket_shaper_params tbs;
	UNUSED_PARAM_DEV;

	if (param->index >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_create", 2759, "param->index >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->tbs_scheduler_block_input >= SCHEDULER_BLOCK_INPUT_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_create", 2761, "param->tbs_scheduler_block_input >= ONU_TMU_SCHEDULER_BLOCK_INPUT_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* not allowed if TMU is enabled */
	if (tmu_is_enabled())
		return ONU_STATUS_OK;

	if (tmu_token_bucket_shaper_create(param->index,
					   param->tbs_scheduler_block_input) != 0)
		return ONU_STATUS_ERR;

	tbs.tbe0 = 1;
	tbs.tbe1 = 1;
	tbs.mod  = 0;

	tbs.pir  = ONU_GPE_TBS_PIR_DEF;
	tbs.pbs  = ONU_GPE_TBS_PBS_DEF;
	tbs.cir  = ONU_GPE_TBS_CIR_DEF;
	tbs.cbs  = ONU_GPE_TBS_CBS_DEF;

	if (tmu_token_bucket_shaper_cfg_set(param->index, &tbs) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

/** The gpe_token_bucket_shaper_delete function is used to remove a Token
    Bucket Shaper (TBS) from a scheduler input and disable it.
*/
enum onu_errorcode
gpe_token_bucket_shaper_delete(struct onu_device *p_dev,
			       const struct gpe_token_bucket_shaper *param)
{
	UNUSED_PARAM_DEV;

	if (param->index >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_delete", 2793, "param->index >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->tbs_scheduler_block_input >= SCHEDULER_BLOCK_INPUT_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_delete", 2795, "param->tbs_scheduler_block_input >= ONU_TMU_SCHEDULER_BLOCK_INPUT_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* not allowed if TMU is enabled */
	if (tmu_is_enabled())
		return ONU_STATUS_OK;

	if (tmu_token_bucket_shaper_delete(param->index,
					   param->tbs_scheduler_block_input) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_token_bucket_shaper_get(struct onu_device *p_dev,
			    const struct gpe_token_bucket_shaper_idx *in,
			    struct gpe_token_bucket_shaper *out)
{
	uint32_t sbin;
	UNUSED_PARAM_DEV;

	if (in->index >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_get", 2818, "in->index >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_token_bucket_shaper_link_get(in->index, &sbin) != 0)
		return ONU_STATUS_ERR;

	out->tbs_scheduler_block_input = sbin;
	out->index = in->index;

	return ONU_STATUS_OK;
}


/** The gpe_token_bucket_shaper_cfg_set function is used to configure a Token
    Bucket Scheduler (TBS) for CIR/CBS or PIR/PBS, respectively. If only a
    single shaper shall be configured, both indexes are set to the same value.
*/
enum onu_errorcode
gpe_token_bucket_shaper_cfg_set(struct onu_device *p_dev,
				const struct gpe_token_bucket_shaper_cfg *param)
{
	struct tmu_token_bucket_shaper_params tbs;
	uint32_t pir, cir, pbs, cbs;

	UNUSED_PARAM_DEV;

	if (param->index >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_cfg_set", 2843, "param->index >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* The default value 0 accepts the ONU's factory default policy */
	pir = param->pir == 0 ? ONU_GPE_TBS_PIR_DEF : param->pir;
	/* The default value 0 accepts the ONU's factory default policy */
	pbs = param->pbs == 0 ? ONU_GPE_TBS_PBS_DEF : param->pbs;
	cbs = param->cbs == 0 ? ONU_GPE_TBS_CBS_DEF : param->cbs;

	/* Treat values < ONU_GPE_TBS_PIR_MIN as ONU_GPE_TBS_PIR_MIN */
	pir = pir < ONU_GPE_TBS_PIR_MIN ? ONU_GPE_TBS_PIR_MIN : pir;
	/* Treat values < ONU_GPE_TBS_CIR_MIN as ONU_GPE_TBS_CIR_MIN */
	cir = param->cir < ONU_GPE_TBS_CIR_MIN ? ONU_GPE_TBS_CIR_MIN : param->cir;

	if (pir > ONU_GPE_TBS_PIR_MAX) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_cfg_set", 2861, "pir > ONU_GPE_TBS_PIR_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (pbs > ONU_GPE_TBS_PBS_MAX) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_cfg_set", 2862, "pbs > ONU_GPE_TBS_PBS_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (cir > ONU_GPE_TBS_CIR_MAX) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_cfg_set", 2863, "cir > ONU_GPE_TBS_CIR_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (cbs > ONU_GPE_TBS_CBS_MAX) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_cfg_set", 2864, "cbs > ONU_GPE_TBS_CBS_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	tbs.tbe0 = param->enable;
	tbs.tbe1 = param->enable;
	tbs.mod  = param->mode;
	tbs.pir  = pir;
	tbs.pbs  = pbs;
	tbs.cir  = cir;
	tbs.cbs  = cbs;

	if (tmu_token_bucket_shaper_cfg_set(param->index, &tbs) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_token_bucket_shaper_cfg_get(struct onu_device *p_dev,
				const struct gpe_token_bucket_shaper_idx *in,
				struct gpe_token_bucket_shaper_cfg *out)
{
	struct tmu_token_bucket_shaper_params tbs;

	UNUSED_PARAM_DEV;

	if (in->index >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_cfg_get", 2891, "in->index >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_token_bucket_shaper_cfg_get(in->index, &tbs) != 0)
		return ONU_STATUS_ERR;

	out->index  = in->index;
	out->enable = tbs.tbe0 & tbs.tbe1;
	out->mode   = tbs.mod;
	out->pir    = tbs.pir;
	out->pbs    = tbs.pbs;
	out->cir    = tbs.cir;
	out->cbs    = tbs.cbs;

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_token_bucket_shaper_status_get(struct onu_device *p_dev,
				   const struct gpe_token_bucket_shaper_idx *in,
				   struct gpe_token_bucket_shaper_status *out)
{
	struct tmu_token_bucket_shaper_status sts;
	uint32_t index;

	UNUSED_PARAM_DEV;

	/* `in' and `out' are one union in the ioctl path: take the index before the first store. */
	index = in->index;
	if (index >= ONU_GPE_MAX_SHAPER) {
		ONU_DEBUG_ASSERT751("gpe_token_bucket_shaper_status_get", 2916, "in->index >= ONU_GPE_MAX_SHAPER");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_token_bucket_shaper_status_get(index, &sts) != 0)
		return ONU_STATUS_ERR;

	out->index = index;
	out->pass0 = sts.pass0 ? 1 : 0;
	out->pass1 = sts.pass1 ? 1 : 0;
	out->src0 = sts.src0;
	out->src1 = sts.src1;
	out->tbc0 = sts.tbc0;
	out->tbc1 = sts.tbc1;
	out->col = sts.col;
	out->qosl = sts.qosl;
	out->ts_tacc = sts.ts;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_shaper_create(struct onu_device *p_dev,
				     uint32_t tbs_scheduler_block_input,
				     uint32_t pir, uint32_t cir,
				     uint32_t pbs, uint32_t cbs,
				     uint16_t *out_index)
{
	const uint32_t pool_first = 0x40;
	struct gpe_token_bucket_shaper probe;
	struct gpe_token_bucket_shaper found;
	struct gpe_token_bucket_shaper_cfg cfg;
	enum onu_errorcode ret;
	uint32_t i;

	found.index                     = 0;
	found.tbs_scheduler_block_input = 0;
	probe.tbs_scheduler_block_input = 0;

	for (i = pool_first; i < ONU_GPE_MAX_SHAPER; i++) {
		probe.index = i;
		ret = gpe_token_bucket_shaper_get(p_dev,
				(const struct gpe_token_bucket_shaper_idx *)&probe,
				&probe);
		if (ret != ONU_STATUS_OK)
			return ret;

		if (probe.tbs_scheduler_block_input == NULL_SCHEDULER_INPUT_ID) {
			found.index = i;
			break;
		}
	}

	found.tbs_scheduler_block_input = tbs_scheduler_block_input;
	ret = gpe_token_bucket_shaper_create(p_dev, &found);
	if (ret != ONU_STATUS_OK)
		return ret;

	cfg.index  = found.index;
	cfg.enable = 1;
	cfg.mode   = 0;
	cfg.cir    = cir;
	cfg.pir    = pir;
	cfg.cbs    = cbs;
	cfg.pbs    = pbs;
	ret = gpe_token_bucket_shaper_cfg_set(p_dev, &cfg);
	if (ret != ONU_STATUS_OK)
		return ret;

	if (out_index != NULL)
		*out_index = (uint16_t)found.index;

	return ONU_STATUS_OK;
}

/** The gpe_shared_buffer_cfg_set function is used to configure the
    gpe shared segment buffer global thresholds for ingress and egress
    queuing.
*/
enum onu_errorcode
gpe_shared_buffer_cfg_set(struct onu_device *p_dev,
			  const struct gpe_shared_buffer_cfg *param)
{
	uint32_t iqmgoth;
	struct tmu_global_thr tmugoth;
	UNUSED_PARAM_DEV;

	if (param->iqm_global_segments_max >= gpe_fsqm_llt_max_store) {
		ONU_DEBUG_ASSERT751("gpe_shared_buffer_cfg_set", 3004, "param->iqm_global_segments_max >= ctrl->fsq_tail");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->tmu_global_segments_max >= gpe_fsqm_llt_max_store) {
		ONU_DEBUG_ASSERT751("gpe_shared_buffer_cfg_set", 3005, "param->tmu_global_segments_max >= ctrl->fsq_tail");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->tmu_global_segments_green >= gpe_fsqm_llt_max_store) {
		ONU_DEBUG_ASSERT751("gpe_shared_buffer_cfg_set", 3006, "param->tmu_global_segments_green >= ctrl->fsq_tail");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->tmu_global_segments_yellow >= gpe_fsqm_llt_max_store) {
		ONU_DEBUG_ASSERT751("gpe_shared_buffer_cfg_set", 3007, "param->tmu_global_segments_yellow >= ctrl->fsq_tail");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->tmu_global_segments_red >= gpe_fsqm_llt_max_store) {
		ONU_DEBUG_ASSERT751("gpe_shared_buffer_cfg_set", 3008, "param->tmu_global_segments_red >= ctrl->fsq_tail");
		return ONU751_VALUE_RANGE_ERR;
	}

	iqmgoth		= param->iqm_global_segments_max;
	tmugoth.goth[0] = param->tmu_global_segments_max;
	tmugoth.goth[1] = param->tmu_global_segments_green;
	tmugoth.goth[2] = param->tmu_global_segments_yellow;
	tmugoth.goth[3] = param->tmu_global_segments_red;

	iqm_global_tail_drop_thr_set(iqmgoth);
	tmu_global_tail_drop_thr_set(&tmugoth);

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_shared_buffer_cfg_get(struct onu_device *p_dev,
					     struct gpe_shared_buffer_cfg *out)
{
	uint32_t iqmgoth;
	struct tmu_global_thr tmugoth;
	UNUSED_PARAM_DEV;

	iqm_global_tail_drop_thr_get(&iqmgoth);
	tmu_global_tail_drop_thr_get(&tmugoth);

	out->iqm_global_segments_max	= iqmgoth;
	out->tmu_global_segments_max	= tmugoth.goth[0];
	out->tmu_global_segments_green	= tmugoth.goth[1];
	out->tmu_global_segments_yellow = tmugoth.goth[2];
	out->tmu_global_segments_red	= tmugoth.goth[3];

	return ONU_STATUS_OK;
}

#define GPE_PSM_EVENT_EGRESS_TRAFFIC	0x1

/** The gpe_omci_send function is used to send an OMCI control message to
    the OLT.
*/
enum onu_errorcode gpe_omci_send(struct onu_device *p_dev,
				 const struct gpe_omci_msg *param)
{
	enum onu_errorcode ret;
	struct onu_control *ctrl = p_dev->ctrl;
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;

	if (ploam_ctx->curr_state != PLOAM_STATE_O5) {
		ONU_DEBUG_MSG
		    ("Skip OMCI upstream message (state %d instead state O5)",
		     ploam_ctx->curr_state);
		return ONU_STATUS_OK;
	}

	if (!onu_is_initialized())
		return ONU_STATUS_ERR;

	if (onu_omci_delay_tx_enable_get())
		IFXOS_MSecSleep(50);

	event_add(ctrl, ONU_EVENT_OMCI_SENT, param, param->length);

	ctrl->omci_upstream++;

	if (IFXOS_MutexGet(&ctrl->omci_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;

	ret = ssb_equeue_write(ONU_GPE_QUEUE_INDEX_OMCI_HI_US, OMCI_GPIX,
			       GPE_PDU_TYPE_OMCI, param->length,
			       &param->message[0], NULL, 0);

	IFXOS_MutexRelease(&ctrl->omci_lock);

	if (ret == -1) {
		ONU_DEBUG_ERR("ingress alloc failed %d", ret);
		return ONU_STATUS_ALLOC_ERR;
	}
	if (ret != 0) {
		ONU_DEBUG_ERR("ingress write failed %d", ret);
		return ONU_STATUS_ERR;
	}

	(void)psm_event_set(GPE_PSM_EVENT_EGRESS_TRAFFIC);

	return ONU_STATUS_OK;
}

/** Maximum PPS Pulse Width in multiples of 100us */
#define ONU_TOD_PPS_PW_STEP_MAX	  (TOD_CFG_PW_MASK >> TOD_CFG_PW_OFFSET)
/** Maximum PPS Interrupt Delay in multiples of 100us */
#define ONU_TOD_PPS_INT_DELAY_MAX (TOD_CFG_INTDEL_MASK >> TOD_CFG_INTDEL_OFFSET)
/** Maximum Superframe counter value*/
#define ONU_TOD_SFRAME_CNT_MAX	  (TOD_SFCC_SFCC_MASK >> TOD_SFCC_SFCC_OFFSET)


/** The gpe_tod_init function is used to initialize the ToD serial interface.
*/
/** Hardware Programming Details
   pps_pulse_width:  --> SBS2.TOD.CFG.PW
   interrupt_delay: --> SBS2.TOD.CFG.INTDEL
*/

static IFXOS_ThreadCtrl_t      tod_thread_ctx;
static IFXOS_event_t           tod_event;
static uint8_t                 tod_isr_stopping;	/* ours: set first by tod_thread_stop, closes the ISR path */

static uint32_t tod_ser_pin_mode_get(void)
{
	uint32_t mode;

	memcpy(&mode, &tod_pin_store[4], sizeof(mode));
	return mode;
}

static void (*tod_ptp_event_cb)(uint32_t sec_tai);

static void tod_nmea_printk_puts(const char *s)
{
	printk(KERN_ERR "%s", s);
}

int onu_ptp_event_set(void (*cb)(uint32_t sec_tai))
{
	tod_ptp_event_cb = cb;
	return 0;
}
EXPORT_SYMBOL(onu_ptp_event_set);

void tod_thread_wakeup(void)
{
	if (tod_isr_stopping)
		return;
	(void)IFXOS_EventWakeUp(&tod_event);
	if (tod_ptp_event_cb)
		tod_ptp_event_cb(tod_pps_get());
}

static int32_t tod_nmea_thread(IFXOS_ThreadParams_t *param)
{
	struct onu_control *ctrl = (struct onu_control *)param->nArg1;
	uint32_t payload[14];
	uint32_t tai, gps[4];
	int32_t rc;

	ONU_DEBUG_MSG("ToD thread started...");

	while (param->bRunning == IFX_TRUE && param->bShutDown == IFX_FALSE) {
		rc = 0;				/* zeroed BEFORE the wait (order fact 2) */
		if (IFXOS_EventWait(&tod_event, 2000, &rc) != IFX_SUCCESS) {
			if (rc != 1)		/* not a timeout -> stop (order fact 3) */
				break;
			continue;
		}

		tod_tai_get(&tai);
		(void)tod_tai2nmea(&tai, &tod_nmea_ctx);
		tod_tai2gps(&tai, gps);

		payload[0] = gps[3];
		payload[1] = gps[2];

		switch (tod_status_check()) {
		case 0:						/* wcns moving, DS superframe synced */
			payload[2] = 0;
			payload[3] = 1;
			break;
		case 1:						/* wcns moving, not synced */
			payload[2] = 1;
			payload[3] = 0xFF;
			break;
		default:					/* 2 = wcns NOT advancing */
			payload[2] = 0xFF;
			payload[3] = 0xFF;
			break;
		}

		memcpy(&payload[4], tod_nmea_ctx.buf, sizeof(tod_nmea_ctx.buf));

		(void)event_add(ctrl, ONU_EVENT_TOD, payload, sizeof(payload));

		switch (tod_ser_pin_mode_get()) {
		case 1:						/* ASC1 */
			tod_asc_handle(&tod_nmea_ctx, onu_asc1_puts);
			break;
		case 2:						/* MIX -> the kernel log */
			tod_asc_handle(&tod_nmea_ctx, tod_nmea_printk_puts);
			break;
		default:
			break;
		}
	}

	ONU_DEBUG_MSG("ToD thread stopped");
	return 0;
}

enum onu_errorcode gpe_tod_init(struct onu_device *p_dev,
			        const struct gpe_tod_init_data *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (param->interrupt_delay > ONU_TOD_PPS_INT_DELAY_MAX ||
	    param->pps_pulse_width > ONU_TOD_PPS_PW_STEP_MAX) {
		ONU_DEBUG_ASSERT751("gpe_tod_init", 3216, "param->interrupt_delay > ONU_TOD_PPS_INT_DELAY_MAX || param->pps_pulse_width > ONU_TOD_PPS_PW_STEP_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	/* init low level part*/
	tod_init(param->interrupt_delay, param->pps_pulse_width);

	tod_frm_enable(param->frm_enable != 0);

	/* add IRQ to list*/
	onu_irq_add(ctrl, IRQ_TOD_FLAG);

	(void)IFXOS_EventInit(&tod_event);

	if (tod_thread_ctx.bValid != IFX_TRUE) {
		if (IFXOS_ThreadInit(&tod_thread_ctx, "tod", tod_nmea_thread,
				     0xc00, 5, (ulong_t)ctrl, 0) != IFX_SUCCESS) {
			ONU_DEBUG_ERR("can't start ToD thread");
			return ONU_STATUS_ERR;
		}
	}

	/** \todo activate TOD domain
	sys_gpon_hw_activate_or_reboot(ACT_TOD);*/

	return ONU_STATUS_OK;
}

void tod_thread_stop(void)
{
	tod_isr_stopping = 1;		/* OURS: close the ISR's path to the wake and tod_ptp_event_cb first */

	if (tod_thread_ctx.bValid == IFX_TRUE) {
		tod_thread_ctx.thrParams.bShutDown = IFX_TRUE;	/* OURS: flag before wake */
		(void)IFXOS_EventWakeUp(&tod_event);		/* OURS */
		(void)IFXOS_ThreadDelete(&tod_thread_ctx, 2000);
	}

	(void)IFXOS_EventDelete(&tod_event);
}

/** The gpe_tod_sync_set function is used to update the Time of Day hardware
    clock synchronously.
*/
/** Hardware Programming Details
   multiframe_count:    --> SBS2.TOD.SFCC.SFCC(29:0), bits 31:30 = 0b00
   tod_seconds:         --> SBS2.TOD.RLDS.SEC(30:0), bit 15 = 0b0
                        --> SBS2.TOD.RLDNS.RLDNSHI(13:0), bits 14:15 = 0b00
   tod_extended_seconds: --> ignored until year 2106
   tod_nano_seconds:     --> multiply by 100000/31104 , then
                            SBS2.TOD.RLDNS.RLDNSLO(14:0), bit 15 = 0b0

*/
enum onu_errorcode gpe_tod_sync_set(struct onu_device *p_dev,
				    const struct gpe_tod_sync *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	struct tod_sync_shadow sync;
	int ret;

	if (param->multiframe_count > ONU_TOD_SFRAME_CNT_MAX) {
		ONU_DEBUG_ASSERT751("gpe_tod_sync_set", 3259, "param->multiframe_count > ONU_TOD_SFRAME_CNT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	sync.multiframe_count       = param->multiframe_count;
	sync.tod_seconds            = param->tod_seconds;
	sync.tod_nano_seconds       = param->tod_nano_seconds;
	sync.tod_offset_pico_seconds = param->tod_offset_pico_seconds;

	ret = tod_reload_update(&sync, ctrl->ploam_ctx.ranged_delay);

	return (enum onu_errorcode)(ret >> 31);
}

/** Hardware Programming Details
    \todo define programming details
    Note: The hardware clock's time is related to TAI, which differs from UTC
          by the number of leap seconds.

   sec  =
   min  =
   hour =
   mday =
   mon  =
   year =
   wday =
   yday =

   sec_tai =
*/
enum onu_errorcode gpe_tod_get(struct onu_device *p_dev, struct gpe_tod *param)
{
	struct onu_tm tm_time;

	UNUSED_PARAM_DEV;

	param->sec_tai = tod_pps_get();

	onu_time_to_tm(param->sec_tai, 0, &tm_time);

	param->sec = tm_time.tm_sec;
	param->min = tm_time.tm_min;
	param->hour = tm_time.tm_hour;
	param->mday = tm_time.tm_mday;
	param->mon = tm_time.tm_mon;
	param->year = tm_time.tm_year;
	param->wday = tm_time.tm_wday;
	param->yday = tm_time.tm_yday;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_tod_sync_get(struct onu_device *p_dev,
				    struct gpe_tod_sync *param)
{
	struct tod_sync_shadow shadow;

	UNUSED_PARAM_DEV;

	tod_sync_get(&shadow);
	param->multiframe_count        = shadow.multiframe_count;
	param->tod_seconds             = shadow.tod_seconds;
	param->tod_nano_seconds        = shadow.tod_nano_seconds;
	param->tod_offset_pico_seconds = shadow.tod_offset_pico_seconds;
	/* Ignore extended seconds till the year 2106 :-) */
	param->tod_extended_seconds = 0;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_tod_sync_status_get(struct onu_device *p_dev, void *buf)
{
	struct gpe_tod_sync *param = (struct gpe_tod_sync *)buf;
	struct tod_reload_hw reload;
	struct tod_sync_shadow shadow;

	UNUSED_PARAM_DEV;

	tod_reload_hw_get(&reload);
	tod_sync_get(&shadow);

	param->multiframe_count	= reload.sfcc;
	param->tod_seconds	= reload.sec;
	param->tod_extended_seconds = 0;
	param->tod_nano_seconds	= tod_hilo2nsec(reload.nsec_high, reload.nsec_low);
	param->tod_offset_pico_seconds = shadow.tod_offset_pico_seconds;

	return ONU_STATUS_OK;
}

/** Hardware Programming Details:
    General counter handling:
    All hardware counters roll over if they reach the maximum count value. When
    reading the counter registers, the current value is checked with the most
    recent value and the difference is added to the logical counter.

    If the difference is positive, the increment is
    nIncrement = nHW_Counter(gem_port_index) - nHW_CounterKeep(gem_port_index).

    If the difference is negative, the counter has wrapped around and the
    increment is
    nIncrement = nCounterSize - nHW_CounterKeep(gem_port_index) +
       nHW_Counter(gem_port_index).

    \remark All hardware counters must be read regularly within one wrap-around
            period to avoid incorrect results.

    - gem_port_id: Selects one of the 12-bit GEM Port IDs. The index of the
                  selected Port ID (gem_port_index) must be looked up in a
                  table that holds the reference between assigned Port IDs
                  and the physical index (read from OCTRLG.GPT, GEM Port Table).

    The following hardware information is read:
    - nCntRxGEM_Frames:       ICTRLG.RXPCNT(gem_port_index)
    - nCntRxGEM_Blocks:       ICTRLG.RXBCNTH(gem_port_index)*2^32 +
               ICTRLG.RXBCNTL(gem_port_index),
                              divide by the GEM block length (nGEM_BlockLength)
    - nCntDiscardOMCI_Frames: ICTRLG.BADOMCI

    The byte counters RXBCNT are 64 bit wide, the byte counters TXBCNT are
    40 bit wide, all other hardware counters are 32 bit wide.
    If counters are wider than 32 bit, the hardware provides two registers.
    The register that contains the lower part must be read first.
*/
enum onu_errorcode gpe_gem_cnt_update(struct onu_control *ctrl,
				      const uint16_t index,
				      const uint64_t reset_mask,
				      const bool curr,
				      void *p_data)
{
	struct gpe_cnt_octrlg_gem_val tx_gem_cnt;
	struct gpe_cnt_ictrlg_gem_val rx_gem_cnt;
	struct gpe_cnt_gem_val *gem_data = p_data;
	uint64_t *dest, *threshold, *tca, *shadow;
	uint64_t *src;
	uint8_t i, k, ret = 0;

	if (index >= ONU_GPE_MAX_GPIX) {
		ONU_DEBUG_ASSERT751("gpe_gem_cnt_update", 3388, "index >= ONU_GPE_MAX_GPIX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (curr)
		k = ctrl->current_counter ? 1 : 0;
	else
		k = ctrl->current_counter ? 0 : 1;

	if (curr) {
		dest = (uint64_t *) &ctrl->
				gem_cnt[k][ONU_COUNTER_ACC][index].tx;
		threshold = (uint64_t *) &ctrl->
				gem_cnt[0][ONU_COUNTER_THRESHOLD][index].tx;
		tca = (uint64_t *) &ctrl->
				gem_cnt[1][ONU_COUNTER_THRESHOLD][index].tx;
		shadow = (uint64_t *) &ctrl->
				gem_cnt[k][ONU_COUNTER_SHADOW][index].tx;
		src = octrlg_gem_counter_get(index, &tx_gem_cnt) != 0 ?
				shadow : (uint64_t *) &tx_gem_cnt;
		for (i = 0; i < sizeof(tx_gem_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}

		dest = (uint64_t *) &ctrl->
				gem_cnt[k][ONU_COUNTER_ACC][index].rx;
		threshold = (uint64_t *) & ctrl->
				gem_cnt[0][ONU_COUNTER_THRESHOLD][index].rx;
		tca = (uint64_t *) &ctrl->
				gem_cnt[1][ONU_COUNTER_THRESHOLD][index].rx;
		shadow = (uint64_t *) &ctrl->
				gem_cnt[k][ONU_COUNTER_SHADOW][index].rx;
		src = ictrlg_gem_counter_get(index, &rx_gem_cnt) != 0 ?
				shadow : (uint64_t *) &rx_gem_cnt;
		for (i = 0; i < sizeof(rx_gem_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}
		if (ret)
			event_add(ctrl, ONU_EVENT_GPE_TCA,
				  &index, sizeof(index));
	}
	if (p_data) {
		memcpy(gem_data,
		       &ctrl->gem_cnt[k][ONU_COUNTER_ACC][index],
		       sizeof(struct gpe_cnt_gem_val));
	}
	dest = (uint64_t *) &ctrl->gem_cnt[k][ONU_COUNTER_ACC][index];
	tca = (uint64_t *) &ctrl->gem_cnt[1][ONU_COUNTER_THRESHOLD][index];
	for (i = 0; i < sizeof(struct gpe_cnt_gem_val) / sizeof(uint64_t); i++) {
		if (reset_mask & (1ULL << i)) {
			dest[i] = 0;
			tca[i] = 0;
		}
	}

	return ret ? ONU_STATUS_TCA : ONU_STATUS_OK;
}

static enum onu_errorcode gpe_bridge_cnt_update_src(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data,
					 const struct gpe_cnt_bridge_val *pre,
					 enum onu_errorcode pre_ret)
{
	struct gpe_cnt_bridge_val bridge_cnt;

	struct gpe_cnt_bridge_val *bridge_data = p_data;
	uint64_t *dest, *threshold, *tca, *shadow;
	uint64_t *src;
	uint8_t i, k, ret = 0;

	if (curr)
		k = ctrl->current_counter ? 1 : 0;
	else
		k = ctrl->current_counter ? 0 : 1;

	if (curr) {
		dest = (uint64_t *) &ctrl->
			bridge_cnt[k][ONU_COUNTER_ACC][index].
			learning_discard;
		threshold = (uint64_t *) &ctrl->
			bridge_cnt[0][ONU_COUNTER_THRESHOLD][index].
			learning_discard;
		tca = (uint64_t *) &ctrl->
			bridge_cnt[1][ONU_COUNTER_THRESHOLD][index].
			learning_discard;
		shadow = (uint64_t *) &ctrl->
			bridge_cnt[k][ONU_COUNTER_SHADOW][index].
			learning_discard;
		if (pre)
			bridge_cnt = *pre;
		else
			pre_ret = gpe_bridge_cnt_get(ctrl, index, &bridge_cnt);
		src = pre_ret != ONU_STATUS_OK ?
		      shadow : (uint64_t *) &bridge_cnt;
		for (i = 0; i < sizeof(bridge_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}

		if (ret)
			event_add(ctrl, ONU_EVENT_BRIDGE_TCA,
				  &index, sizeof(index));
	}
	if (p_data) {
		memcpy(&bridge_data->learning_discard,
		       &ctrl->bridge_cnt[k][ONU_COUNTER_ACC][index].
		       learning_discard,
		       sizeof(bridge_cnt));
	}
	dest = (uint64_t *) &ctrl->
			bridge_cnt[k][ONU_COUNTER_ACC][index].learning_discard;
	tca = (uint64_t *) &ctrl->
			bridge_cnt[1][ONU_COUNTER_THRESHOLD][index].learning_discard;
	for (i = 0; i < sizeof(bridge_cnt) / sizeof(uint64_t); i++) {
		if (reset_mask & (1ULL << i)) {
			dest[i] = 0;
			tca[i] = 0;
		}
	}

	return ret ? ONU_STATUS_TCA : ONU_STATUS_OK;
}

enum onu_errorcode gpe_bridge_cnt_update(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data)
{
	return gpe_bridge_cnt_update_src(ctrl, index, reset_mask, curr, p_data,
					 NULL, ONU_STATUS_OK);
}

void gpe_bridge_cnt_update_all(struct onu_control *ctrl,
			       const uint64_t reset_mask,
			       const bool curr,
			       void *p_data,
			       struct gpe_bridge_port_snapshot *snap)
{
	struct gpe_cnt_bridge_val cnt[ONU_GPE_MAX_BRIDGES];
	enum onu_errorcode status[ONU_GPE_MAX_BRIDGES];
	uint16_t k;

	snap->n_read = 0;	/* !curr: nothing read this tick -> every user falls back to its own read */
	if (curr)
		gpe_bridge_cnt_get_sweep(ctrl, cnt, status, snap);

	for (k = 0; k < ONU_GPE_MAX_BRIDGES; k++)
		(void)gpe_bridge_cnt_update_src(ctrl, k, reset_mask, curr, p_data,
						curr ? &cnt[k] : NULL,
						curr ? status[k] : ONU_STATUS_OK);
}

static enum onu_errorcode gpe_bridge_port_cnt_update_src(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data,
					 const struct gpe_bridge_port_snapshot *snap)
{
	struct gpe_cnt_bridge_port_val bridge_port_cnt;
	struct gpe_cnt_bridge_port_val *bridge_port_data = p_data;
	uint64_t *dest, *threshold, *tca, *shadow;
	uint64_t *src;
	uint8_t i, k, ret = 0;

	if (index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_cnt_update", 3530, "index >= ONU_GPE_BRIDGE_PORT_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (curr)
		k = ctrl->current_counter ? 1 : 0;
	else
		k = ctrl->current_counter ? 0 : 1;

	if (curr) {
		dest = (uint64_t *) &ctrl->
			bridge_port_cnt[k][ONU_COUNTER_ACC][index].
			learning_discard;
		threshold = (uint64_t *) &ctrl->
			bridge_port_cnt[0][ONU_COUNTER_THRESHOLD][index].
			learning_discard;
		tca = (uint64_t *) &ctrl->
			bridge_port_cnt[1][ONU_COUNTER_THRESHOLD][index].
			learning_discard;
		shadow = (uint64_t *) &ctrl->
			bridge_port_cnt[k][ONU_COUNTER_SHADOW][index].
			learning_discard;
		if (!(snap && index < snap->n_read ?
		      snap->member[index] != 0xFF :
		      gpe_bridge_port_valid(ctrl, index))) src = shadow;
		else
			src = gpe_bridge_port_cnt_get(ctrl, index, &bridge_port_cnt)
								!= ONU_STATUS_OK ?
			      shadow : (uint64_t *) &bridge_port_cnt;
		for (i = 0; i < sizeof(bridge_port_cnt) / sizeof(uint64_t); i++) {
			ret |= onu_counter_value_update(&dest[i], threshold[i],
							&tca[i], &shadow[i],
							src[i]);
		}

		if (ret)
			event_add(ctrl, ONU_EVENT_BRIDGE_PORT_TCA,
				  &index, sizeof(index));
	}
	if (p_data) {
		memcpy(bridge_port_data,
		       &ctrl->bridge_port_cnt[k][ONU_COUNTER_ACC][index],
		       sizeof(*bridge_port_data));
	}
	dest = (uint64_t *) &ctrl->
			bridge_port_cnt[k][ONU_COUNTER_ACC][index].learning_discard;
	tca = (uint64_t *) &ctrl->
			bridge_port_cnt[1][ONU_COUNTER_THRESHOLD][index].learning_discard;
	for (i = 0; i < sizeof(bridge_port_cnt) / sizeof(uint64_t); i++) {
		if (reset_mask & (1ULL << i)) {
			dest[i] = 0;
			tca[i] = 0;
		}
	}

	return ret ? ONU_STATUS_TCA : ONU_STATUS_OK;
}

enum onu_errorcode gpe_bridge_port_cnt_update(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data)
{
	return gpe_bridge_port_cnt_update_src(ctrl, index, reset_mask, curr, p_data, NULL);
}

enum onu_errorcode gpe_bridge_port_cnt_update_snap(struct onu_control *ctrl,
					 const uint16_t index,
					 const uint64_t reset_mask,
					 const bool curr,
					 void *p_data,
					 const struct gpe_bridge_port_snapshot *snap)
{
	return gpe_bridge_port_cnt_update_src(ctrl, index, reset_mask, curr, p_data, snap);
}

/** The gpe_iqm_global_cfg_set function is used to configure global IQM
    parameters
*/
enum onu_errorcode
gpe_iqm_global_cfg_set(struct onu_device *p_dev,
		       const struct gpe_iqm_global_cfg *param)
{
	int i;
	struct iqm_wrr_cfg wrr;

	UNUSED_PARAM_DEV;

	iqm_global_tail_drop_thr_set(param->goth);

	wrr.per = param->wrrper;

	for (i = 0; i < 36; i++)
		wrr.wrrq[i] = param->wrrq[i];

	iqm_wrr_sched_cfg_set(&wrr);

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_iqm_global_cfg_get(struct onu_device *p_dev,
					  struct gpe_iqm_global_cfg *param)
{
	int i;
	uint32_t goth;
	struct iqm_wrr_cfg wrr;

	UNUSED_PARAM_DEV;

	iqm_global_tail_drop_thr_get(&goth);
	iqm_wrr_sched_cfg_get(&wrr);

	param->goth   = goth;
	param->wrrper = wrr.per;

	for (i = 0; i < 36; i++)
		param->wrrq[i] = wrr.wrrq[i];

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_iqm_global_status_get(struct onu_device *p_dev,
			  struct gpe_iqm_global_status *param)
{
	uint32_t gocc;
	uint32_t gpdc;
	uint32_t sfree0;
	uint32_t sfree1;

	UNUSED_PARAM_DEV;

	iqm_global_occupancy_get(&gocc);
	iqm_global_discard_counter_get(&gpdc);
	iqm_sfree_get(&sfree0, &sfree1);

	param->gocc   = (uint16_t) gocc;
	param->gpdc   = gpdc;
	param->sfree0 = sfree0;
	param->sfree1 = sfree1;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_tmu_global_cfg_get(struct onu_device *p_dev,
					  struct gpe_tmu_global_cfg *param)
{
	uint32_t maxtb;
	uint32_t lfsr;
	uint32_t cp;
	uint32_t erd;
	uint32_t tacp;

	UNUSED_PARAM_DEV;
	tmu_max_token_bucket_get(&maxtb);
	tmu_random_number_get(&lfsr);
	tmu_crawler_period_get(&cp);
	tmu_enqueue_delay_get(&erd);
	tmu_tacc_period_get(&tacp);

	param->rps   = tmu_is_relog_sequential();
	param->dta   = tmu_is_token_accumulation_disabled();
	param->maxtb = (uint8_t) maxtb;
	param->lfsr  = (uint16_t)lfsr;
	param->cp    = (uint8_t) cp;
	param->erd   = (uint16_t)erd;
	param->tacp  = (uint8_t) tacp;

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_tmu_global_status_get(struct onu_device *p_dev,
			  struct gpe_tmu_global_status *param)
{
	uint32_t fpcr;
	uint32_t gocc;
	uint32_t gpdc[4];
	uint32_t qfill[8];
	uint32_t epf[3];
	uint32_t i;

	UNUSED_PARAM_DEV;

	tmu_free_pointer_counter_get(&fpcr);
	tmu_global_occupancy_get(&gocc);
	tmu_global_discard_counters_get(&gpdc[0]);
	tmu_equeue_fill_status_get(&qfill[0]);
	tmu_egress_port_fill_status_get(&epf[0]);

	param->fpcr = (uint16_t)fpcr;
	param->gocc = (uint16_t)gocc;
	for (i = 0; i < 4; i++)
		param->gpdc[i] = gpdc[i];
	for (i = 0; i < 8; i++)
		param->qfill[i] = qfill[i];
	for (i = 0; i < 3; i++)
		param->epf[i] = epf[i];

	return ONU_STATUS_OK;
}

/** Hardware Programming Details
     tmu_counter_type == GPE_TMU_COUNTER_EGRESS_QUEUE
      index  - PBM, QMTC.QID: Write the index of the queue to be checked.
                                 - PBM, QMTC.RWS: Activate a read access.
      dropped_frames         - PBM, QMT3.QDC0...3

     tmu_counter_type == GPE_TMU_COUNTER_INGRESS_QUEUE
        dropped_frames  - IQM, IQT3[n].QDC ([n] is the
                  Ingress Queue Index
                  (0 to ONU_GPE_MAX_INGRESS_QUEUES - 1)

     tmu_counter_type == GPE_TMU_COUNTER_TCONT
      Find the egress port that is assigned to the T-CONT index by checking
      EPN = OCTRLG.TCTABLE[index].REPN

      index - PBM, EPMTC.EPN: Write the egress port number to be checked.
                                - PBM, EPMTC.RWS: Activate a read access.
      dropped_frames        - PBM, EPMTR3.EPDC0...3

     tmu_counter_type == GPE_TMU_COUNTER_UNI
      Find the egress port that is assigned to the UNI index by checking
      EPN = OCTRLL[index].CFG.EPN

      index - PBM, EPMTC.EPN: Write the egress port number to be checked.
                                - PBM, EPMTC.RWS: Activate a read access.
      dropped_frames        - PBM, EPMTR3.EPDC0...3

     tmu_counter_type == GPE_TMU_COUNTER_VUNI
      Find the egress port that is assigned to the virtual UNI index by checking
      EPN = [index] + 68

      index - PBM, EPMTC.EPN: Write the egress port number to be checked.
                                - PBM, EPMTC.RWS: Activate a read access.
      dropped_frames        - PBM, EPMTR3.EPDC0...3
*/
enum onu_errorcode gpe_tmu_counter_get(struct onu_device *p_dev,
				       const struct gpe_cnt_tmu_sel *in,
				       struct gpe_cnt_tmu_val *out)
{
	uint32_t epn, pepn;
	bool eport_cnt = true;

	UNUSED_PARAM_DEV;

	out->cnt_type = in->cnt_type;
	out->index = in->index;

	switch (in->cnt_type) {
	case GPE_TMU_COUNTER_EGRESS_QUEUE:
		if (in->index >= ONU_GPE_MAX_QUEUE) {
			ONU_DEBUG_ASSERT751("gpe_tmu_counter_get", 3754, "in->index >= ONU_GPE_MAX_QUEUE");
			return ONU751_VALUE_RANGE_ERR;
		}
		eport_cnt = false;
		if (tmu_equeue_discard_counters_get((uint32_t) in->index,
						    out->dropped_frames) != 0)
			return ONU_STATUS_ERR;
		break;
	case GPE_TMU_COUNTER_INGRESS_QUEUE:
		if (in->index >= ONU_GPE_MAX_INGRESS_QUEUES) {
			ONU_DEBUG_ASSERT751("gpe_tmu_counter_get", 3761, "in->index >= ONU_GPE_MAX_INGRESS_QUEUES");
			return ONU751_VALUE_RANGE_ERR;
		}
		eport_cnt = false;
		out->dropped_frames[0] =
			iqm_iqueue_discard_counter_get((uint32_t) in->index);
		break;
	case GPE_TMU_COUNTER_TCONT:
		if (in->index >= ONU_GPE_MAX_TCONT) {
			ONU_DEBUG_ASSERT751("gpe_tmu_counter_get", 3768, "in->index >= ONU_GPE_MAX_TCONT");
			return ONU751_VALUE_RANGE_ERR;
		}
		octrlg_epn_get(in->index, &epn, &pepn);
		break;
	case GPE_TMU_COUNTER_UNI:
		if (in->index >= ONU_GPE_MAX_ETH_UNI) {
			ONU_DEBUG_ASSERT751("gpe_tmu_counter_get", 3773, "in->index >= ONU_GPE_LAN_MAX");
			return ONU751_VALUE_RANGE_ERR;
		}
		octrll_port_get((const uint16_t)(ONU_GPE_MAX_ETH_UNI - 1 - in->index),
				&epn);
		break;
	case GPE_TMU_COUNTER_VUNI:
		if (in->index >= ONU_GPE_MAX_VUNI) {
			ONU_DEBUG_ASSERT751("gpe_tmu_counter_get", 3777, "in->index >= ONU_GPE_MAX_VUNI");
			return ONU751_VALUE_RANGE_ERR;
		}
		epn = ONU_GPE_EPN_VUNI0 + in->index;
		break;
	default:
		ONU_DEBUG_ASSERT751("gpe_tmu_counter_get", 3782, "1");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (eport_cnt)
		if (tmu_eport_discard_counters_get((const uint32_t)epn,
						   out->dropped_frames) != 0)
			return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}


/** Hardware Programming Details:
    - egress_queue_index: Select one of the egress queues
                         (from 0 up to ONU_GPE_MAX_QUEUE-1).
    - egress_priority_queue_dropped_frames_green: Dropped frames of color
                       "green"
    - egress_priority_queue_dropped_frames_yellow: Dropped frames of color
                       "yellow"
    - egress_priority_queue_dropped_frames_red: Dropped frames of color
                       "red"
    - fill: Current filling status (bytes)
    - frames: Current filling status (frames)
    - fill_avg: Average filling status (bytes)

    Use the generic function \ref gpe_tmu_counter_get to read the queue
    counters.
*/
__maybe_unused static enum onu_errorcode gpe_egress_queue_cnt_get(struct onu_device *p_dev,
					    struct gpe_cnt_equeue_val *param)
{
	UNUSED_PARAM_DEV;
	memset(param, 0, sizeof(struct gpe_cnt_equeue_val));

	return ONU_STATUS_NOT_IMPLEMENTED;
}

/** The gpe_egress_queue_cnt_reset function is used to reset the egress queue
    based counters. The counters are reset commonly for all queues.
*/
__maybe_unused static enum onu_errorcode
gpe_egress_queue_cnt_reset(struct onu_device *p_dev,
			   const struct gpe_cnt_equeue_reset *param)
{
	UNUSED_PARAM_DEV;
	UNUSED_PARAM;
	return ONU_STATUS_NOT_IMPLEMENTED;
}

enum onu_errorcode gpe_gem_counter_get(struct onu_device *p_dev,
				       const struct gpe_gem_cnt_interval *in,
				       struct gpe_gem_counter *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->gem_port_index >= ONU_GPE_MAX_GPIX) {
		ONU_DEBUG_ASSERT751("gpe_gem_counter_get", 3803, "in->gem_port_index >= ONU_GPE_MAX_GPIX");
		memset(out, 0x00, sizeof(*out));
		return ONU751_VALUE_RANGE_ERR;
	}

	out->cnt_ctrl.gem_port_index = in->gem_port_index;
	out->cnt_ctrl.reset_mask = in->reset_mask;
	out->cnt_ctrl.curr = in->curr;

	onu_interval_counter_update(ctrl, in->gem_port_index, GEM_COUNTER,
				    (uint64_t)in->reset_mask, in->curr,
				    false,
				    &(out->cnt_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_gem_counter_threshold_get(struct onu_device *p_dev,
			      const struct gem_port_index *in,
			      struct gpe_cnt_gem_val *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->val >= ONU_GPE_MAX_GPIX) {
		memset(out, 0x00, sizeof(*out));
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(out,
	       &ctrl->gem_cnt[0][ONU_COUNTER_THRESHOLD][in->val],
	       sizeof(struct gpe_cnt_gem_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_gem_tca_get(struct onu_device *p_dev,
				   const struct gem_port_index *in,
				   struct gpe_gem_tca_val *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->val >= ONU_GPE_MAX_GPIX) {
		memset(out, 0x00, sizeof(*out));
		return ONU751_VALUE_RANGE_ERR;
	}

	out->index.val = in->val;

	onu_locked_memcpy(&ctrl->cnt_lock,
			  &out->cnt_val,
			  &ctrl->gem_cnt[1][ONU_COUNTER_THRESHOLD][in->val],
			  sizeof(struct gpe_cnt_gem_val));

	return ONU_STATUS_OK;
}

/** The gpe_gem_counter_threshold_set function is used to write the GEM-based
    counter thresholds.
*/
enum onu_errorcode
gpe_gem_counter_threshold_set(struct onu_device *p_dev,
			      const struct gpe_cnt_gem_threshold *in)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->gem_port_index >= ONU_GPE_MAX_GPIX) {
		ONU_DEBUG_ASSERT751("gpe_gem_counter_threshold_set", 3871, "in->gem_port_index >= ONU_GPE_MAX_GPIX");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &ctrl->gem_cnt[0][ONU_COUNTER_THRESHOLD][in->gem_port_index],
	     &in->threshold,
	     sizeof(struct gpe_cnt_gem_val));

	return ONU_STATUS_OK;
}

/** The gpe_gem_counter_reset function is used to reset the Port ID-based
    counters. The counters are reset commonly for all Port IDs.
*/
/** Hardware Programming Details:
    The counter software variables are set to 0 for all GEM-related counters.
    All hardware counters are read and the current value is stored as the new
    reference (nHW_CounterKeep).
*/
enum onu_errorcode
gpe_gem_counter_reset(struct onu_device *p_dev,
		      const struct gpe_gem_cnt_interval *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (param->gem_port_index >= ONU_GPE_MAX_GPIX) {
		ONU_DEBUG_ASSERT751("gpe_gem_counter_reset", 3890, "param->gem_port_index >= ONU_GPE_MAX_GPIX");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_interval_counter_update(ctrl, param->gem_port_index, GEM_COUNTER,
				    (uint64_t)param->reset_mask, param->curr,
				    false,
				    NULL);

	return ONU_STATUS_OK;
}

/** CRC-32 table */
static uint32_t crc32_i363_table[256] = {
	0x00000000L, 0x04c11db7L, 0x09823b6eL, 0x0d4326d9L,
	0x130476dcL, 0x17c56b6bL, 0x1a864db2L, 0x1e475005L,
	0x2608edb8L, 0x22c9f00fL, 0x2f8ad6d6L, 0x2b4bcb61L,
	0x350c9b64L, 0x31cd86d3L, 0x3c8ea00aL, 0x384fbdbdL,
	0x4c11db70L, 0x48d0c6c7L, 0x4593e01eL, 0x4152fda9L,
	0x5f15adacL, 0x5bd4b01bL, 0x569796c2L, 0x52568b75L,
	0x6a1936c8L, 0x6ed82b7fL, 0x639b0da6L, 0x675a1011L,
	0x791d4014L, 0x7ddc5da3L, 0x709f7b7aL, 0x745e66cdL,
	0x9823b6e0L, 0x9ce2ab57L, 0x91a18d8eL, 0x95609039L,
	0x8b27c03cL, 0x8fe6dd8bL, 0x82a5fb52L, 0x8664e6e5L,
	0xbe2b5b58L, 0xbaea46efL, 0xb7a96036L, 0xb3687d81L,
	0xad2f2d84L, 0xa9ee3033L, 0xa4ad16eaL, 0xa06c0b5dL,
	0xd4326d90L, 0xd0f37027L, 0xddb056feL, 0xd9714b49L,
	0xc7361b4cL, 0xc3f706fbL, 0xceb42022L, 0xca753d95L,
	0xf23a8028L, 0xf6fb9d9fL, 0xfbb8bb46L, 0xff79a6f1L,
	0xe13ef6f4L, 0xe5ffeb43L, 0xe8bccd9aL, 0xec7dd02dL,
	0x34867077L, 0x30476dc0L, 0x3d044b19L, 0x39c556aeL,
	0x278206abL, 0x23431b1cL, 0x2e003dc5L, 0x2ac12072L,
	0x128e9dcfL, 0x164f8078L, 0x1b0ca6a1L, 0x1fcdbb16L,
	0x018aeb13L, 0x054bf6a4L, 0x0808d07dL, 0x0cc9cdcaL,
	0x7897ab07L, 0x7c56b6b0L, 0x71159069L, 0x75d48ddeL,
	0x6b93dddbL, 0x6f52c06cL, 0x6211e6b5L, 0x66d0fb02L,
	0x5e9f46bfL, 0x5a5e5b08L, 0x571d7dd1L, 0x53dc6066L,
	0x4d9b3063L, 0x495a2dd4L, 0x44190b0dL, 0x40d816baL,
	0xaca5c697L, 0xa864db20L, 0xa527fdf9L, 0xa1e6e04eL,
	0xbfa1b04bL, 0xbb60adfcL, 0xb6238b25L, 0xb2e29692L,
	0x8aad2b2fL, 0x8e6c3698L, 0x832f1041L, 0x87ee0df6L,
	0x99a95df3L, 0x9d684044L, 0x902b669dL, 0x94ea7b2aL,
	0xe0b41de7L, 0xe4750050L, 0xe9362689L, 0xedf73b3eL,
	0xf3b06b3bL, 0xf771768cL, 0xfa325055L, 0xfef34de2L,
	0xc6bcf05fL, 0xc27dede8L, 0xcf3ecb31L, 0xcbffd686L,
	0xd5b88683L, 0xd1799b34L, 0xdc3abdedL, 0xd8fba05aL,
	0x690ce0eeL, 0x6dcdfd59L, 0x608edb80L, 0x644fc637L,
	0x7a089632L, 0x7ec98b85L, 0x738aad5cL, 0x774bb0ebL,
	0x4f040d56L, 0x4bc510e1L, 0x46863638L, 0x42472b8fL,
	0x5c007b8aL, 0x58c1663dL, 0x558240e4L, 0x51435d53L,
	0x251d3b9eL, 0x21dc2629L, 0x2c9f00f0L, 0x285e1d47L,
	0x36194d42L, 0x32d850f5L, 0x3f9b762cL, 0x3b5a6b9bL,
	0x0315d626L, 0x07d4cb91L, 0x0a97ed48L, 0x0e56f0ffL,
	0x1011a0faL, 0x14d0bd4dL, 0x19939b94L, 0x1d528623L,
	0xf12f560eL, 0xf5ee4bb9L, 0xf8ad6d60L, 0xfc6c70d7L,
	0xe22b20d2L, 0xe6ea3d65L, 0xeba91bbcL, 0xef68060bL,
	0xd727bbb6L, 0xd3e6a601L, 0xdea580d8L, 0xda649d6fL,
	0xc423cd6aL, 0xc0e2d0ddL, 0xcda1f604L, 0xc960ebb3L,
	0xbd3e8d7eL, 0xb9ff90c9L, 0xb4bcb610L, 0xb07daba7L,
	0xae3afba2L, 0xaafbe615L, 0xa7b8c0ccL, 0xa379dd7bL,
	0x9b3660c6L, 0x9ff77d71L, 0x92b45ba8L, 0x9675461fL,
	0x8832161aL, 0x8cf30badL, 0x81b02d74L, 0x857130c3L,
	0x5d8a9099L, 0x594b8d2eL, 0x5408abf7L, 0x50c9b640L,
	0x4e8ee645L, 0x4a4ffbf2L, 0x470cdd2bL, 0x43cdc09cL,
	0x7b827d21L, 0x7f436096L, 0x7200464fL, 0x76c15bf8L,
	0x68860bfdL, 0x6c47164aL, 0x61043093L, 0x65c52d24L,
	0x119b4be9L, 0x155a565eL, 0x18197087L, 0x1cd86d30L,
	0x029f3d35L, 0x065e2082L, 0x0b1d065bL, 0x0fdc1becL,
	0x3793a651L, 0x3352bbe6L, 0x3e119d3fL, 0x3ad08088L,
	0x2497d08dL, 0x2056cd3aL, 0x2d15ebe3L, 0x29d4f654L,
	0xc5a92679L, 0xc1683bceL, 0xcc2b1d17L, 0xc8ea00a0L,
	0xd6ad50a5L, 0xd26c4d12L, 0xdf2f6bcbL, 0xdbee767cL,
	0xe3a1cbc1L, 0xe760d676L, 0xea23f0afL, 0xeee2ed18L,
	0xf0a5bd1dL, 0xf464a0aaL, 0xf9278673L, 0xfde69bc4L,
	0x89b8fd09L, 0x8d79e0beL, 0x803ac667L, 0x84fbdbd0L,
	0x9abc8bd5L, 0x9e7d9662L, 0x933eb0bbL, 0x97ffad0cL,
	0xafb010b1L, 0xab710d06L, 0xa6322bdfL, 0xa2f33668L,
	0xbcb4666dL, 0xb8757bdaL, 0xb5365d03L, 0xb1f740b4L
};

/** Count CRC-32 as defined in ITU-T I.363.5

   \param data Data pointer
   \param data_size Size of data in bytes

   \return CRC-32
*/
static inline uint32_t crc32_i363_calc(const uint8_t *data, size_t data_size)
{
	uint32_t crc;
	unsigned int i;

	crc = 0xffffffff;

	for (i = 0; i < data_size; i++)
		crc = (crc << 8) ^ crc32_i363_table[((crc >> 24) ^ data[i]) &
			0xff];

	return crc ^ 0xffffffff;
}

#define OMCI_DL_BUF_SIZE	0x2010u
#define OMCI_DL_MIN_SECTION	0x34u
#define OMCI_DL_OVERHEAD	0x15u
#define OMCI_OFF_MSG_TYPE	6u
#define OMCI_OFF_SECTION	12u
#define OMCI_OFF_SECTION_DATA	13u
#define OMCI_MT_START_DOWNLOAD	0x53u
#define OMCI_MT_END_DOWNLOAD	0x54u
#define OMCI_MT_DOWNLOAD_SECT	0x14u
#define OMCI_MT_AR_MASK		0xbfu

static uint32_t omci_dl_total;
static uint32_t omci_dl_size;
static uint32_t omci_dl_section;
static uint8_t  omci_dl_buffer[OMCI_DL_BUF_SIZE];


static enum onu_errorcode onu_omci_window_set(const void *data, uint32_t len)
{
	if (len >= 0x2011)
		return ONU751_VALUE_RANGE_ERR;
	if (omci_dl_total != 0)
		return ONU_STATUS_ERR;
	memcpy(omci_dl_buffer, data, len);
	omci_dl_size = len;
	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_omci_window_set(struct onu_device *p_dev, void *buf)
{
	uint32_t len = *(const uint32_t *)buf;

	(void)p_dev;
	if (len >= 0x1f01) {
		ONU_DEBUG_ASSERT751("gpe_omci_window_set", 5998, "param->data_size > sizeof(param->data)");
		return ONU751_VALUE_RANGE_ERR;
	}
	return onu_omci_window_set((const uint8_t *)buf + 4, len);
}

uint32_t onu_omci_download_size_get(void)
{
	return omci_dl_size;
}

const uint8_t *onu_omci_download_data_get(void)
{
	return omci_dl_buffer;
}

/** One pass of the download state machine.

    \return true when the frame must still be delivered to userland. */
STATIC bool omci_download_handle(struct onu_control *ctrl,
				 const struct onu_pdu_info *info)
{
	uint8_t mt = ctrl->ds_buffer[OMCI_OFF_MSG_TYPE];
	uint32_t chunk;

	if (mt == OMCI_MT_START_DOWNLOAD) {
		omci_dl_total = 0;
		omci_dl_size = 0;
		omci_dl_section = 0;
		return true;
	}

	if ((mt & OMCI_MT_AR_MASK) != OMCI_MT_DOWNLOAD_SECT)
		return true;		/* not a section: deliver */

	/* a latched failure short-circuits straight to the tail */
	if (omci_dl_total == (uint32_t)-1)
		goto tail;

	if (info->len < OMCI_DL_MIN_SECTION) {
		ONU_DEBUG_ERR("too less OMCI download data");
		omci_dl_total = (uint32_t)-1;
		goto tail;
	}

	/* computed after the length floor */
	chunk = info->len - OMCI_DL_OVERHEAD;

	if (omci_dl_section != ctrl->ds_buffer[OMCI_OFF_SECTION]) {
		/* ⛔ an END message on a FRESH counter skips the finalise block
		   AND event_add -- it is silently ignored, NOT completed and NOT
		   delivered. Returning true here (or falling into the tail) would
		   differ from the vendor's driver. */
		if (mt == OMCI_MT_END_DOWNLOAD && omci_dl_section == 0)
			return false;
		ONU_DEBUG_ERR("OMCI download sequence error");
		omci_dl_total = (uint32_t)-1;
		goto tail;
	}

	if (omci_dl_total + chunk >= OMCI_DL_BUF_SIZE) {
		ONU_DEBUG_ERR("OMCI buffer overflow");
		omci_dl_total = (uint32_t)-1;
		goto tail;
	}

	memcpy(&omci_dl_buffer[omci_dl_total],
	       &ctrl->ds_buffer[OMCI_OFF_SECTION_DATA], chunk);
	omci_dl_total += chunk;
	omci_dl_section++;

tail:					/* every arm above converges here */
	if (mt != OMCI_MT_END_DOWNLOAD)
		return false;		/* consumed, not delivered */

	/* publish the size, reset, and DELIVER. A latched -1 is clamped to 0,
	   so a FAILED download reports 0 rather than 0xFFFFFFFF. */
	omci_dl_size = (omci_dl_total == (uint32_t)-1) ? 0u : omci_dl_total;
	omci_dl_total = 0;
	omci_dl_section = 0;
	return true;
}

STATIC int omci_read(struct onu_control *ctrl, struct onu_pdu_info *info)
{
	int ret;
	uint32_t rx_crc;
	uint32_t crc;
	uint32_t off;

	if (info->len >= ONU_GPE_DS_BUF_SIZE) {
		ONU_DEBUG_ERR("packet length %d exceed buff length %d", info->len, ONU_GPE_DS_BUF_SIZE);
		return -1;
	}

	if(is_falcon_chip_a2x())
		off = 0;
	else
		off = 4;

	ret = ssb_ingress_data_read(info,
				    &ctrl->ds_buffer[off]);
	if (ret != 0) {
		ONU_DEBUG_ERR("ingress data failed %d", ret);
		return -1;
	}

	if(is_falcon_chip_a1x()) {
		memcpy(&rx_crc, &ctrl->ds_buffer[info->len], 4);

		crc = crc32_i363_calc(&ctrl->ds_buffer[4], info->len - 4);
		if (crc != rx_crc) {
			ONU_DEBUG_ERR("OMCI CRC error");
			ctrl->omci_downstream_dropped++;
			return ONU_STATUS_ERR;
		}
		memcpy(&ctrl->ds_buffer[0], &info->len, 4);
		event_add(ctrl, ONU_EVENT_OMCI_RECEIVE, &ctrl->ds_buffer[0],
			  info->len + 4);
	} else {
		if (!onu_omci_download_enable_get() ||
		    omci_download_handle(ctrl, info)) {
			memcpy(&ctrl->ds_buffer[0], &info->len, 4);
			event_add(ctrl, ONU_EVENT_OMCI_RECEIVE,
				  &ctrl->ds_buffer[0], info->len);
		}
	}

	/* the frame counter is incremented on BOTH the delivered and the
	   consumed path -- it counts frames handled, not frames forwarded. */
	ctrl->omci_downstream++;

	return 0;
}

/**
   GPE OMCI interrupt handler

   \param ctrl - device control

   \return ONU_STATUS_OK if command was successfully handled
   \return ONU_STATUS_ERR on error

*/
enum onu_errorcode onu_gpe_omci_handle(struct onu_control *ctrl)
{
	int ret;
	struct onu_pdu_info info;

	ret = link_fifo_read(1, &ctrl->link_fifo_pos,
						   ONU_GPE_LINK_BUF_SIZE, &ctrl->link_fifo_data[0]);
	if (ret == 0) {
		link_info_read(&ctrl->link_fifo_data[0], &info);
		omci_read(ctrl, &info);
	}
	link_data_request(1);

	return ONU_STATUS_OK;
}

#define ONU_GPE_EXCEPTION_SPECTAG_FAMILY_MASK 0x1du

STATIC int onu_gpe_lan_exception_handle(struct onu_control *ctrl,
					struct net_buf *net_buf)
{
	union u_onu_exception_pkt_hdr *hdr =
		(union u_onu_exception_pkt_hdr *)net_buf->data;
	uint32_t hdr_len = sizeof(*hdr);
	uint8_t ex_idx, lan_port_idx;
	int netdev_port;

	(void)ctrl;

	if (net_buf->len < hdr_len)
		return -1;

	/* exception header byte[3] == ctrl: bits(4:0) = exception index */
	ex_idx = hdr->byte.ctrl & 0x1f;

	if ((ex_idx & ONU_GPE_EXCEPTION_SPECTAG_FAMILY_MASK) ==
	    ONU_GPE_EXCEPTION_OFFSET_SPECTAG) {
		if (net_buf->len >= 9 &&
		    ex_idx == ONU_GPE_EXCEPTION_OFFSET_SPECTAG) {
			const uint8_t *pkt = net_buf->data;
			uint8_t idx = (pkt[1] >> 6) & 0x3;	/* LOGICAL port */
			uint8_t hlen = pkt[7];
			uint16_t etype;

			if ((uint32_t)hlen + 9u < net_buf->len) {
				etype = ((uint16_t)pkt[8 + hlen] << 8) | pkt[9 + hlen];
				if (etype == 0xFFFAu &&
				    memcmp(pkt + 14, lan_mac_cache[idx], 6) == 0) {
					uint8_t v = onu_lport2pport.map[idx];
					uint32_t seq;

					/* an UNALIGNED 32-bit read */
					memcpy(&seq, pkt + hlen + 10, sizeof(seq));

					if (v < ARRAY_SIZE(lan_loop_det)) {
						lan_loop_det[v].seq[1] = seq;

						if (seq != lan_loop_det[v].seq[2] &&
						    lan_loop_det[v].field_a &&	/* enable */
						    !lan_loop_det[v].latch) {	/* latch */
							lan_loop_det[v].seq[2] = seq;
							lan_ingress_port_enable(v, 0);
							event_add(ctrl,
								  ONU_EVENT_LAN_LOOP_DETECT,
								  &idx, 1);
							/* 🔴 the latch is set on this path whatever follows */
							lan_loop_det[v].latch = 1;
						}
					}
					return -1;	/* our own probe: FREED on every exit */
				}
			}
		}
		return ONU_NET_NETDEV_EXC_PORT;
	}

	if (ex_idx == 0 && hdr->byte.gpix == 0xFEu) {
		const uint8_t *pkt = net_buf->data;

		if ((pkt[4] & 0x80) != 0) {
			const uint32_t hl = pkt[7];	/* read BEFORE the strip */
			const uint32_t stripped = net_buf->len - hdr_len;

			if (hl < 12u || hl > stripped)
				return -1;

			memmove(net_buf->data, net_buf->data + hdr_len,
				stripped);
			memmove(net_buf->data + 12, net_buf->data + hl,
				stripped - hl);			/* count bounded */
			net_buf->len = stripped + 12u - hl;

			return ONU_NET_NETDEV_FE_PORT;		/* slot 7 */
		}
	}

	/* exception header byte[1] == ingress_info: bits(7:6) = LAN port index */
	lan_port_idx = (hdr->byte.ingress_info >> 6) & 0x3;
	netdev_port = net_port_get(lan_port_idx);
	if (netdev_port < 0)
		return -1;

	{
		const uint8_t pport = onu_lport2pport.map[lan_port_idx];

		if (pport < ARRAY_SIZE(lan_lct_vlan_cfg) &&
		    lan_lct_vlan_cfg[pport].enable) {
			const uint8_t *pkt = net_buf->data;
			uint16_t vid;

			if ((pkt[4] & 0x80) == 0)		/* untagged */
				return -1;
			vid = (uint16_t)(((pkt[4] & 0x0F) << 8) | pkt[5]);
			if ((lan_lct_vlan_cfg[pport].vlan & 0x0FFF) != vid)
				return -1;
			if (net_buf->len >= 24) {		/* our guard */
				memmove(net_buf->data + 12,
					net_buf->data + 8, 12);
				hdr_len = 12;
			}
		}
	}

	if (hdr_len < net_buf->len) {
		net_buf->len -= hdr_len;
		net_buf->off += hdr_len;
	}

	return netdev_port;
}

/**
   Handle TMU interrupt for the CPU egress ports

   \param ctrl device control
   \param irnicr Interrupt capture register value

   \return ONU_STATUS_OK if command was successfully handled
   \return ONU_STATUS_ERR on error

*/
#define ONU_NET_BUF_PUT(pbuf) \
	do { if (net_buf_put) net_buf_put(pbuf); } while (0)

int onu_gpe_egress_cpu_port_handle(struct onu_control *ctrl,
				   const uint32_t irnicr)
{
	int port;
	uint32_t mask = TMU_IRNCR_EPFC0;
	onu_net_buf_alloc_t net_buf_get = ctrl->net_dev.onu_net_buf_alloc;
	onu_net_buf_free_t net_buf_put = ctrl->net_dev.onu_net_buf_free;

	for (port = 0; port < ONU_GPE_MAX_EGRESS_CPU_PORT; port++, mask <<= 1) {
		struct onu_pdu_info info;
		struct net_buf net_buf;
		int netdev_port;
		const struct net_cb_ops *ops;
		void *netdev_handle;

		if ((irnicr & mask) == 0)
			continue;

		/* maps port -> EPN and checks onu_is_initialized() */
		if (net_pdu_info_get((uint8_t)port, &info) < 0)
			continue;

		/* no buffer allocator registered -> drain the FIFO and drop */
		if (net_buf_get == NULL) {
			net_pdu_read(&info, NULL);
			continue;
		}

		/* allocator returns 0 on success; on failure drain and drop */
		if (net_buf_get(info.len, &net_buf) != 0) {
			net_pdu_read(&info, NULL);
			continue;
		}

		if (port == 0) {
			if (net_pdu_read(&info, net_buf.data) < 0) {
				ONU_NET_BUF_PUT(&net_buf);
				continue;
			}
			/* WAN: no exception header, delivered as received */
			netdev_port = ONU_NET_NETDEV_WAN_PORT;
		} else if (port == 2) {
			if (net_pdu_read(&info, net_buf.data) < 0) {
				ONU_NET_BUF_PUT(&net_buf);
				continue;
			}

			if (net_buf_get != NULL &&
			    ctrl->net_cb_list[ONU_NET_NETDEV_TAP_PORT].ops != NULL &&
			    ctrl->net_cb_list[ONU_NET_NETDEV_TAP_PORT].ops->rx != NULL) {
				struct net_buf tap_buf;

				if (net_buf_get(net_buf.len, &tap_buf) == 0) {
					const struct net_cb_ops *tap_ops;
					void *tap_dev;

					memcpy(tap_buf.data, net_buf.data, net_buf.len);
					/* re-read, do not cache */
					tap_ops = ctrl->net_cb_list[ONU_NET_NETDEV_TAP_PORT].ops;
					tap_dev = ctrl->net_cb_list[ONU_NET_NETDEV_TAP_PORT]
							.net_dev;
					if (tap_ops != NULL && tap_ops->rx != NULL)
						(void)tap_ops->rx(tap_dev, &tap_buf);
					/* no free: ownership passes on */
				}
			}

			/* LAN / LCT / exception punt path */
			netdev_port = onu_gpe_lan_exception_handle(ctrl, &net_buf);
			if (netdev_port < 0) {
				ONU_NET_BUF_PUT(&net_buf);
				continue;
			}
		} else {
			net_pdu_read(&info, NULL);
			ONU_NET_BUF_PUT(&net_buf);
			continue;
		}

		ops = ctrl->net_cb_list[netdev_port].ops;
		netdev_handle = ctrl->net_cb_list[netdev_port].net_dev;

		if (ops == NULL || ops->rx == NULL) {
			ONU_NET_BUF_PUT(&net_buf);
			continue;
		}

		if (ops->rx(netdev_handle, &net_buf) < 0)
			ONU_NET_BUF_PUT(&net_buf);
	}

	return ONU_STATUS_OK;
}

#if defined(INCLUDE_SCE_DEBUG)
enum onu_errorcode sce_break_set(struct onu_device *p_dev,
				 const struct sce_break_point *param)
{
	enum vm vm = (enum vm)param->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_break_set", 4084, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	return sce_fw_breakpoint_set(vm, param->addr);
}

/** For CLI usage only */
enum onu_errorcode sce_break_autocheck_enable(struct onu_device *p_dev,
					      const bool enable)
{
	struct onu_control *ctrl = p_dev->ctrl;

	if (enable)
		onu_irq_add(ctrl, IRQ_CONFIG_BREAK_FLAG);
	else
		onu_irq_remove(ctrl, IRQ_CONFIG_BREAK_FLAG);

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_break_get(struct onu_device *p_dev,
				 const struct sce_break_index *in,
				 struct sce_break_point *out)
{
	enum vm vm = (enum vm)in->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_break_get", 4111, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->tid = in->tid;
	return sce_fw_breakpoint_get(vm, in->idx, &out->addr);
}

enum onu_errorcode sce_break_remove(struct onu_device *p_dev,
				    const struct sce_break_point *param)
{
	enum vm vm = (enum vm)param->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_break_remove", 4124, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	return sce_fw_breakpoint_remove(param->tid, param->addr);
}

enum onu_errorcode sce_break(struct onu_device *p_dev,
			     const struct sce_thread *in,
			     struct sce_break_info *out)
{
	int ret;
	enum vm vm = (enum vm)in->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_break", 4138, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	ret = sce_fw_pe_break(1 << vm);
	if (ret == 0)
		ret = sce_fw_pe_pc_get(vm, &out->addr);
	else
		out->addr = 0;

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_single_step(struct onu_device *p_dev,
				   const struct sce_thread *in,
				   struct sce_break_info *out)
{
	int ret;
	enum vm vm = (enum vm)in->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_single_step", 4158, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	ret = sce_fw_pe_single_step(vm);
	if (ret == 0)
		ret = sce_fw_pe_pc_get(vm, &out->addr);
	else
		out->addr = 0;

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_run(struct onu_device *p_dev,
			   const struct sce_thread *param)
{
	enum vm vm = (enum vm)param->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_run", 4176, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	sce_fw_pe_run (1 << vm);

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_restart_vm(struct onu_device *p_dev,
				  const struct sce_restart_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct sce_download_cfg download_cfg;
	uint8_t pe_idx;

	if (param->pid >= ctrl->num_pe && param->pid != 0xFF) {
		ONU_DEBUG_ASSERT751("sce_restart_vm", 4190, "param->pid >= ctrl->num_pe && param->pid != 0xFF");
		return ONU751_VALUE_RANGE_ERR;
	}

	pe_idx = param->pid != 0xFF ? param->pid : 0;

	memcpy(download_cfg.fw_name, ctrl->pe_fw[pe_idx].fw_name,
		ONU_PE_FIRMWARE_NAME_MAX);
	download_cfg.pid = param->pid;

	return gpe_sce_download(p_dev, &download_cfg);
}

enum onu_errorcode sce_run_mask(struct onu_device *p_dev,
				const struct sce_thread_mask *param)
{
	UNUSED_PARAM_DEV;

	sce_fw_pe_run(param->mask);

	return ONU_STATUS_OK;
}

enum onu_errorcode sce_break_mask(struct onu_device *p_dev,
				  const struct sce_thread_mask *param)
{
	int ret;
	UNUSED_PARAM_DEV;

	ret = sce_fw_pe_break(param->mask);

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_status_get(struct onu_device *p_dev,
				  struct sce_status *param)
{
	int ret;

	UNUSED_PARAM_DEV;

	ret = sce_fw_status_get(&param->tstat0,
				&param->terr,
				&param->tctrl0,
				&param->tdebug0,
				&param->bctrl0,
				&param->bstat0,
				&param->bdis0);

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

#define SCE_REG_BOUND_LAST	REG_SP

enum onu_errorcode sce_reg_set(struct onu_device *p_dev,
			       const struct sce_register_val *param)
{
	int ret;

	UNUSED_PARAM_DEV;

	if (param->tid > VM52 || param->reg > SCE_REG_BOUND_LAST)
		return ONU751_VALUE_RANGE_ERR;

	ret = sce_fw_pe_reg_set(param->tid, param->reg, param->val);

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_reg_get(struct onu_device *p_dev,
			       const struct sce_register *in,
			       struct sce_register_val *out)
{
	int ret;
	enum vm vm = (enum vm)in->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_reg_get", 4243, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (in->reg > SCE_REG_BOUND_LAST)
		return ONU751_VALUE_RANGE_ERR;

	out->tid = in->tid;
	out->reg = in->reg;
	ret = sce_fw_pe_reg_get(vm, in->reg, &out->val);

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_mem_set(struct onu_device *p_dev,
			       const struct sce_memory_val *param)
{
	int ret;
	enum vm vm = (enum vm)param->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_mem_set", 4260, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	ret = sce_fw_pe_memset(vm, param->addr, param->val);

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_mem_get(struct onu_device *p_dev,
			       const struct sce_memory *in,
			       struct sce_memory_val *out)
{
	int ret;
	enum vm vm = (enum vm)in->tid;

	UNUSED_PARAM_DEV;

	if (vm > VM52) {
		ONU_DEBUG_ASSERT751("sce_mem_get", 4276, "vm > VM52");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->tid = in->tid;
	out->addr = in->addr;
	ret = sce_fw_pe_memget(vm, in->addr, &out->val);

	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode sce_break_check(struct onu_device *p_dev,
				   struct sce_thread_mask *out)
{
	int ret;

	UNUSED_PARAM_DEV;

	ret = sce_fw_pe_break_check(&out->mask);
	return ret == 0 ? ONU_STATUS_OK : ONU_STATUS_ERR;
}
#endif /* defined(INCLUDE_SCE_DEBUG)*/

enum onu_errorcode gpe_cop_download(struct onu_device *p_dev,
				    const struct cop_download_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	tse_loader_t loader;
	uint32_t label_idx;
	uint32_t cop_label_idx;
	char names_buf[ONU_GPE_COP_NAMES_BUF_SIZE];

	if (param->cop_id >= ONU_GPE_NUMBER_OF_COP)
		return ONU751_VALUE_RANGE_ERR;

	/* reboot and activate */
	sys_gpe_hw_activate_or_reboot(SYS_GPE_ACTS_COP0 << param->cop_id);

	if (onu_microcode_load(ctrl, &param->mc_name[0]) != 0)
		return ONU_STATUS_FW_LOAD_ERR;

	loader.tse     = param->cop_id;
	loader.pbuffer = mc_version_string[param->cop_id];
	loader.NamesBufLen = sizeof(names_buf);
	loader.names_buffer = &names_buf[0];
	loader.BufLen = sizeof(names_buf);
	loader.image  = (char *)&ctrl->cop_microcode_bin[0];
	loader.image_len = ctrl->cop_microcode_len;
	loader.tse_if  = &(tse_interface[0]);
	loader.data_init = 0;
	if (tse_load(&loader) > 0)
		return (enum onu_errorcode)COP_INIT_ERR;

	/* remap the physical address of microcode function pointers to
	   logical IDs, new labels will not be updated! */
	cop_label_idx = 0;
	label_idx = 0;
  while (cop_label_idx < ONU_GPE_COP_LABEL_MAX &&
         label_idx < ONU_GPE_COP_LABEL_MAX &&
         tse_interface[cop_label_idx].id != 0) {
    const uint16_t _lid = tse_interface[label_idx].id;

    if (_lid < ONU_GPE_ALL_COP_LABEL_MAX &&
        strcmp(labelmapping[_lid].label_name,
               tse_interface[cop_label_idx].name) == 0) {
      labelmapping[_lid].func_addr =
          tse_interface[cop_label_idx].addr >> 1;
      cop_label_idx++;
    }
    label_idx++;
  }

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_sce_version_get(struct onu_device *p_dev,
				       const struct sce_pe_index *in,
				       struct sce_version *out)
{
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t i, tmp;

	entry.id = ONU_GPE_STATUS_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = ONU_GPE_STATUS_VERS;
	out->pid = in->pid;
	ret = gpe_table_entry_intresp(ctrl, &entry, ONU_GPE_COP_READ);
	if (ret != 0)
		return ret;

	tmp = entry.data.status.entry_data;
	for (i = 0; i < 4; i++)
		out->data[3-i] = (uint8_t)(tmp >> (8*i));

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_sce_download(struct onu_device *p_dev,
				    const struct sce_download_cfg *param)
{
	int ret = 0;
	struct onu_control *ctrl = p_dev->ctrl;
	struct sce_fw_init fw_init;
	struct onu_fw pe_fw;
	uint8_t idx, start, stop;
	uint32_t code_len;

	if (!ctrl->num_pe)
		return GPE_STATUS_NOT_AVAILABLE;
	if (ctrl->num_pe > ONU_GPE_NUMBER_OF_PE_MAX) {
		ONU_DEBUG_ASSERT751("gpe_sce_download", 4372, "ctrl->num_pe > ONU_GPE_NUMBER_OF_PE_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (param->pid == 0xFF) {
		start = 0;
		stop = ctrl->num_pe - 1;
	} else {
		if (param->pid >= ctrl->num_pe) {
			ONU_DEBUG_ASSERT751("gpe_sce_download", 4378, "param->pid >= ctrl->num_pe");
			return ONU751_VALUE_RANGE_ERR;
		}
		start = stop = param->pid;
	}

	memset(&pe_fw, 0, sizeof(pe_fw));

	ret = onu_pe_fw_load(&param->fw_name[0], &pe_fw);
	if (ret == -3) {
		ONU_DEBUG_ERR("PE fw %s request failed", &param->fw_name[0]);
		return ONU_STATUS_FW_REQUEST_ERR;
	} else if (ret != 0) {
		ONU_DEBUG_ERR("PE fw %s load failed", &param->fw_name[0]);
		return ONU_STATUS_FW_LOAD_ERR;
	}

	for (idx = start; idx <= stop; idx++) {
		onu_pe_fw_info_release(&ctrl->pe_fw[idx]);

		ret = onu_pe_fw_info_load(&pe_fw, &ctrl->pe_fw[idx]);
		if (ret != 0)
			break;
	}

	if (ret != 0) {
		onu_fw_release(&pe_fw);
		return ONU_STATUS_FW_INIT_ERR;
	}

	if (ret == 0) {
		idx -= 1;

		fw_init.code.pe_index = param->pid;
		fw_init.code.data = (uint32_t *)(pe_fw.bin + PE_FW_HEADER_SIZE +
						 ctrl->pe_fw[idx].opt_hdr_len);

		code_len = pe_fw.len - PE_FW_HEADER_SIZE -
						ctrl->pe_fw[idx].opt_hdr_len;
		fw_init.code.len = code_len;
		fw_init.data.pe_index = param->pid;
		fw_init.data.data = NULL;
		fw_init.data.len = 0;

		if (code_len > sizeof(((struct onu_pe *)0)->prog))
			ret = -1;
		else
			ret = sce_fw_init(&fw_init, ctrl->num_pe);

		if (ret == 0)
			ONU_DEBUG_ERR_INFO("PE[%u] firmware loaded v%u.%u.%u.%u",
						param->pid,
						ctrl->pe_fw[idx].ver.major,
						ctrl->pe_fw[idx].ver.minor,
						ctrl->pe_fw[idx].ver.patch,
						ctrl->pe_fw[idx].ver.internal);
	}

	sce_ictrl_set(2, 0, 0x10000000);

	onu_fw_release(&pe_fw);

	return ret != 0 ? ONU_STATUS_FW_INIT_ERR : ONU_STATUS_OK;
}

enum onu_errorcode gpe_sce_selected_download(struct onu_device *p_dev,
					     const char *name,
					     const uint8_t num_pe)
{
	struct sce_download_cfg dwnld_cfg;
	uint8_t idx;
	char *s, str1[ONU_PE_FIRMWARE_NAME_MAX];

	if (strlen(name) > ONU_PE_FIRMWARE_NAME_MAX - 1) {
		ONU_DEBUG_ERR("PE fw file name length error");
		return ONU_STATUS_ERR;
	}

	s = strstr(name, ".bin");
	if (!s) {
		ONU_DEBUG_ERR("Wrong PE fw file extension, expecting .bin");
		return ONU_STATUS_ERR;
	}
	strncpy(str1, name, strlen(name) + 1);
	s = strstr(str1, "1.bin");
	if (!s) {
		/* download the specified binary for all PEs*/
		dwnld_cfg.pid = 0xFF;
		strncpy(dwnld_cfg.fw_name, name, ONU_PE_FIRMWARE_NAME_MAX);

		return gpe_sce_download(p_dev, &dwnld_cfg);
	}
	*s = '\0';

	for (idx = 0; idx < num_pe; idx++) {
		dwnld_cfg.pid = idx;
		onu_snprintf(dwnld_cfg.fw_name, ONU_PE_FIRMWARE_NAME_MAX,
			     "%s%u.bin", str1, idx + 1);
		(void)gpe_sce_download(p_dev, &dwnld_cfg);
	}

	return ONU_STATUS_OK;
}

/** gpe_sce_counter_get function directly reports SCE firmware counters
*/
enum onu_errorcode gpe_sce_counter_get(struct onu_device *p_dev,
				       const struct gpe_cnt_sce_sel *in,
				       struct gpe_cnt_sce_val *out)
{
	enum onu_errorcode ret = ONU751_VALUE_RANGE_ERR;
	struct gpe_table_entry gpe_tbl_entry;
	struct sce_cnt_get_helper map[] = {
		{GPE_SCE_UNICAST,
			COP_COUNT_BASE_UC, ONU_GPE_MAX_INGRESS_QUEUES},
		{GPE_SCE_BROADCAST,
			COP_COUNT_BASE_BC, ONU_GPE_MAX_INGRESS_QUEUES},
		{GPE_SCE_MULTICAST,
			COP_COUNT_BASE_MC, ONU_GPE_MAX_INGRESS_QUEUES},
		{GPE_SCE_DISCARDED,
			COP_COUNT_BASE_IPN_DISCARD, ONU_GPE_MAX_INGRESS_QUEUES},
		{GPE_SCE_LEARNING_FAIL,
			COP_COUNT_BASE_LIM, ONU_GPE_MAX_BRIDGES},
		{GPE_SCE_DISCARDED_INGRESS,
			COP_COUNT_BASE_IBP_DISCARD, ONU_GPE_BRIDGE_PORT_TABLE_SIZE},
		{GPE_SCE_ACCEPTED_INGRESS,
			COP_COUNT_BASE_IBP_GOOD, ONU_GPE_BRIDGE_PORT_TABLE_SIZE},
		{GPE_SCE_ACCEPTED_EGRESS,
			COP_COUNT_BASE_EBP_GOOD, ONU_GPE_BRIDGE_PORT_TABLE_SIZE},
		{GPE_SCE_DISCARDED_EGRESS,
			COP_COUNT_BASE_EBP_DISCARD, ONU_GPE_BRIDGE_PORT_TABLE_SIZE},
		{GPE_SCE_DISCARDED_PPPOE,
			COP_COUNT_BASE_PPPOE, ONU_GPE_MAX_BRIDGES},
		/* ⚠ The GPE_SCE_EXCEPTION_POLICER row (COP_COUNT_BASE_ANI_EXCEPTION_POLICER,
		   max 3) is DELETED, not remapped: that cnt_type does not exist in 7.5.1 and
		   its presence at value 10 is what shifted every later type by one. */
		{GPE_SCE_EXCEPTION_LOST,
			COP_COUNT_BASE_EXCEPTIONS_LOST, 1},
		{GPE_SCE_BROADCAST_EGRESS,
			COP_COUNT_BASE_BC_EGRESS, 4},
		{GPE_SCE_MULTICAST_EGRESS,
			COP_COUNT_BASE_MC_EGRESS, 4},
		{GPE_SCE_DISCARDED_BROADCAST_INGRESS,
			COP_COUNT_BASE_DISCARDED_BC_INGRESS, 4},
		{GPE_SCE_DISCARDED_MULTICAST_INGRESS,
			COP_COUNT_BASE_DISCARDED_MC_INGRESS, 4},
		{GPE_SCE_UNICAST_EGRESS,
			COP_COUNT_BASE_UC_EGRESS, 4},
		{GPE_SCE_TRAFFIC_CLASS,
			COP_COUNT_BASE_TRAFFIC_CLASS, 0}
	};
	uint32_t idx;
	uint8_t i;

	out->cnt_type = in->cnt_type;
	out->index = in->index;
	for (i = 0; i < ARRAY_SIZE(map); i++) {
		if (map[i].type == in->cnt_type) {
			if (in->index >= map[i].offset_max)
				goto gpe_sce_counter_get_err;
			idx = (uint32_t)(map[i].cop_base + in->index);
			break;
		}
	}
	if (i >= ARRAY_SIZE(map))
		goto gpe_sce_counter_get_err;

	ret = sce_cnt_get(p_dev->ctrl, &gpe_tbl_entry, idx);
	if (ret != ONU_STATUS_OK)
		goto gpe_sce_counter_get_err;

	out->counter = gpe_tbl_entry.data.counter.counter_value;

	return ret;

gpe_sce_counter_get_err:
	out->counter = 0;

	return ret;
}


#define ONU_TMU_EGRESS_PORT_ID_MAX        72
#define ONU_TMU_EGRESS_QUEUE_ID_MAX      256
#define ONU_TMU_SCHEDULER_BLOCK_ID_MAX   128
typedef char tmu_epn_max_is_72[(ONU_TMU_EGRESS_PORT_ID_MAX == 72) ? 1 : -1];
typedef char tmu_qid_max_is_256[(ONU_TMU_EGRESS_QUEUE_ID_MAX == 256) ? 1 : -1];
typedef char tmu_sbid_max_is_128[(ONU_TMU_SCHEDULER_BLOCK_ID_MAX == 128) ? 1 : -1];

enum onu_errorcode
gpe_flat_egress_path_create(struct onu_device *p_dev,
			    const struct gpe_flat_egress_path *param)
{
	UNUSED_PARAM_DEV;

	if (param->base_epn >= ONU_TMU_EGRESS_PORT_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_flat_egress_path_create", 4582, "param->base_epn >= ONU_TMU_EGRESS_PORT_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->base_qid >= ONU_TMU_EGRESS_QUEUE_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_flat_egress_path_create", 4583, "param->base_qid >= ONU_TMU_EGRESS_QUEUE_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->base_sbid >= ONU_TMU_SCHEDULER_BLOCK_ID_MAX) {
		ONU_DEBUG_ASSERT751("gpe_flat_egress_path_create", 4584, "param->base_sbid >= ONU_TMU_SCHEDULER_BLOCK_ID_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->qid_per_sb > 8 || param->num_ports > 8) {
		ONU_DEBUG_ASSERT751("gpe_flat_egress_path_create", 4585, "param->qid_per_sb > 8 || param->num_ports > 8");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_create_flat_egress_path(param->num_ports,
					param->base_epn,
					param->base_sbid,
					param->base_qid,
					param->qid_per_sb) != 0)
		return ONU_STATUS_ERR;

	gpe_enqueue_enable(p_dev->ctrl, param->base_epn, true);

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_counter_get(struct onu_device *p_dev,
		       const struct gpe_bridge_cnt_interval *in,
		       struct gpe_bridge_counter *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->bridge_index >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_bridge_counter_get", 4606, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	memcpy(&(out->cnt_ctrl), in, sizeof(out->cnt_ctrl));

	onu_interval_counter_update(ctrl, in->bridge_index, BRIDGE_COUNTER,
				    (uint64_t)in->reset_mask, in->curr,
				    false,
				    &(out->cnt_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_counter_threshold_set(struct onu_device *p_dev,
				 const struct gpe_cnt_bridge_threshold *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (param->bridge_index >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_bridge_counter_threshold_set", 4623, "param->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &ctrl->bridge_cnt[0][ONU_COUNTER_THRESHOLD][param->bridge_index],
	     &param->threshold,
	     sizeof(struct gpe_cnt_bridge_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_counter_threshold_get(struct onu_device *p_dev,
				 const struct gpe_bridge *in,
				 struct gpe_cnt_bridge_threshold *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->bridge_index >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_bridge_counter_threshold_get", 4640, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->bridge_index = in->bridge_index;

	memcpy(&(out->threshold), &ctrl->
	       bridge_cnt[0][ONU_COUNTER_THRESHOLD][in->bridge_index],
	       sizeof(struct gpe_cnt_bridge_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_bridge_tca_get(struct onu_device *p_dev,
				      const struct gpe_bridge *in,
				      struct gpe_cnt_bridge_threshold *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (in->bridge_index >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_bridge_tca_get", 4657, "in->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->bridge_index = in->bridge_index;

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &(out->threshold), &ctrl->
	     bridge_cnt[1][ONU_COUNTER_THRESHOLD][in->bridge_index],
	     sizeof(struct gpe_cnt_bridge_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_counter_reset(struct onu_device *p_dev,
			 const struct gpe_bridge_cnt_interval *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if (param->bridge_index >= ONU_GPE_MAX_BRIDGES) {
		ONU_DEBUG_ASSERT751("gpe_bridge_counter_reset", 4675, "param->bridge_index >= ONU_GPE_MAX_BRIDGES");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_interval_counter_update(ctrl, param->bridge_index, BRIDGE_COUNTER,
				    (uint64_t)param->reset_mask,
				    (param->curr != 0),
				    false,
				    NULL);

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_port_counter_get(struct onu_device *p_dev,
		       const struct gpe_bridge_port_cnt_interval *in,
		       struct gpe_bridge_port_counter *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if(in->index >= gpe_cap_cache.max_bridge_port) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_counter_get", 4691, "in->index >= ONU_GPE_CAP_MAX_BRIDGE_PORT(ctrl)");
		return ONU751_VALUE_RANGE_ERR;
	}

	memmove(&(out->ctrl), in, sizeof(out->ctrl));

	if(gpe_bridge_port_valid(ctrl, in->index) == false) {
		memset(&(out->val), 0, sizeof(out->val));
		return ONU_STATUS_ERR;
	}

	onu_interval_counter_update(ctrl, in->index, BRIDGE_PORT_COUNTER,
				    (uint64_t)in->reset_mask, in->curr,
				    false,
				    &(out->val));

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_port_counter_threshold_set(struct onu_device *p_dev,
				 const struct gpe_cnt_bridge_port_threshold *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if(param->index >= gpe_cap_cache.max_bridge_port) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_counter_threshold_set", 4714, "param->index >= ONU_GPE_CAP_MAX_BRIDGE_PORT(ctrl)");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &ctrl->bridge_port_cnt[0][ONU_COUNTER_THRESHOLD][param->index],
	     &param->threshold,
	     sizeof(struct gpe_cnt_bridge_port_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_port_counter_threshold_get(struct onu_device *p_dev,
				 const struct gpe_bridge_port_index *in,
				 struct gpe_cnt_bridge_port_threshold *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if(in->index >= gpe_cap_cache.max_bridge_port) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_counter_threshold_get", 4732, "in->index >= ONU_GPE_CAP_MAX_BRIDGE_PORT(ctrl)");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->index = in->index;

	if(gpe_bridge_port_valid(ctrl, in->index) == false) {
		memset(&(out->threshold), 0, sizeof(out->threshold));
		return ONU_STATUS_ERR;
	}

	memcpy(&(out->threshold), &ctrl->
	       bridge_port_cnt[0][ONU_COUNTER_THRESHOLD][in->index],
	       sizeof(struct gpe_cnt_bridge_port_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_bridge_port_tca_get(struct onu_device *p_dev,
				      const struct gpe_bridge_port_index *in,
				      struct gpe_cnt_bridge_port_threshold *out)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if(in->index >= gpe_cap_cache.max_bridge_port) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_tca_get", 4754, "in->index >= ONU_GPE_CAP_MAX_BRIDGE_PORT(ctrl)");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->index = in->index;

	if(gpe_bridge_port_valid(ctrl, in->index) == false) {
		memset(&(out->threshold), 0, sizeof(out->threshold));
		return ONU_STATUS_ERR;
	}

	onu_locked_memcpy(&ctrl->cnt_lock,
	     &(out->threshold), &ctrl->
	     bridge_port_cnt[1][ONU_COUNTER_THRESHOLD][in->index],
	     sizeof(struct gpe_cnt_bridge_port_val));

	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_bridge_port_counter_reset(struct onu_device *p_dev,
			 const struct gpe_bridge_port_cnt_interval *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;

	if(param->index >= gpe_cap_cache.max_bridge_port) {
		ONU_DEBUG_ASSERT751("gpe_bridge_port_counter_reset", 4777, "param->index >= ONU_GPE_CAP_MAX_BRIDGE_PORT(ctrl)");
		return ONU751_VALUE_RANGE_ERR;
	}

	if(gpe_bridge_port_valid(ctrl, param->index) == false)
		return ONU_STATUS_ERR;

	onu_interval_counter_update(ctrl, param->index, BRIDGE_PORT_COUNTER,
				    (uint64_t)param->reset_mask,
				    (param->curr != 0),
				    false,
				    NULL);

	return ONU_STATUS_OK;
}

#if !defined(ONU_LIBRARY)
enum onu_errorcode gpe_fsqm_check(struct onu_device *p_dev, uint32_t len_arg)
{
	UNUSED_PARAM_DEV;
	return (enum onu_errorcode)(fsqm_check(len_arg & 0xffffU) ^ 1);
}
#endif

enum onu_errorcode gpe_iqueue_write_debug(struct onu_device *p_dev,
					  const struct ictrlc_write *param)
{
	uint32_t plen;

	/* avoid early access on Ethernet start to ONU resources */
	if (!onu_is_initialized())
		return ONU_STATUS_OK;

	plen = param->plen;
	if (plen > 16) {
		ONU_DEBUG_WRN("gpe_iqueue_write_debug() supports plen <= %d", 16);
		plen = 16;
	}

	return (enum onu_errorcode)ssb_iqueue_write(param->qid, 0xFF,
						    param->pdu_type,
						    plen, param->data,
						    NULL, 0);
}

enum onu_errorcode
gpe_lan_exception_cfg_set(struct onu_device *p_dev,
			  const struct gpe_lan_exception_cfg *param)
{
	enum onu_errorcode ret;
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;
	unsigned long flags = 0;

	if (param->lan_port_index >= ONU_GPE_MAX_ETH_UNI ||
	    param->exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_lan_exception_cfg_set", 6769, "param->lport >= ONU_LAN_LPORT_MAX || param->exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);

	/* Read the LAN port row: table id 67, row index = lan_port_index,
	   instance mask = ONU_GPE_ALL_PE_MASK (0x3F, all six PEs). */
	entry.id = ONU_GPE_LAN_PORT_TABLE_ID;
	entry.index = param->lan_port_index;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	ret = TABLE_GET(ctrl, &entry);

	if (ret) {
		(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
					"gpe_lan_exception_cfg_set");
		return ret;
	}

	/* Modify only the exception fields; leave the rest of the row intact. */
	entry.data.lan_port.exception_profile = param->exception_profile;
	entry.data.lan_port.uni_except_meter_id = param->uni_except_meter_id;
	entry.data.lan_port.uni_except_meter_enable =
						param->uni_except_meter_enable;
	/* igmp_except_meter_id / igmp_except_meter_enable are unused in the
	   7.5.1 lan_port row (input struct is only the first 16 bytes). */

	ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);

	(onu_spin_lock_release)(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags,
				"gpe_lan_exception_cfg_set");
	return ret;
}

enum onu_errorcode
gpe_lan_exception_cfg_get(struct onu_device *p_dev,
			  const struct gpe_lan_exception_idx *in,
			  struct gpe_lan_exception_cfg *out)
{
	enum onu_errorcode ret;
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;

	if (in->lan_port_index >= ONU_GPE_MAX_ETH_UNI) {
		ONU_DEBUG_ASSERT751("gpe_lan_exception_cfg_get", 6803, "in->lport >= ONU_LAN_LPORT_MAX");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->lan_port_index = in->lan_port_index;

	entry.id = ONU_GPE_LAN_PORT_TABLE_ID;
	entry.index = in->lan_port_index;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	ret = TABLE_GET(ctrl, &entry);

	if (ret)
		return ret;

	out->exception_profile = entry.data.lan_port.exception_profile;
	out->uni_except_meter_id = entry.data.lan_port.uni_except_meter_id;
	out->uni_except_meter_enable =
				entry.data.lan_port.uni_except_meter_enable;
	out->igmp_except_meter_id = 0;
	out->igmp_except_meter_enable = 0;

	return ret;
}

enum onu_errorcode
gpe_ani_exception_cfg_set(struct onu_device *p_dev,
			  const struct gpe_ani_exception_cfg *param)
{
	enum onu_errorcode ret;
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;

	if (param->gem_port_index >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_ani_exception_cfg_set", 6668, "param->gem_port_index >= ONU_GPE_MAX_GPIX");
		return ONU751_VALUE_RANGE_ERR;
	}
	if (param->ds_exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE ||
	    param->us_exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_ani_exception_cfg_set", 6672, "param->ds_exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE || param->us_exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	/*
		set exception profile for DS GEM port
	*/
	entry.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;
	entry.index = param->gem_port_index;
	entry.instance = 0;
	ret = TABLE_GET(ctrl, &entry);

	if (ret)
		return ret;

	entry.data.ds_gem_port.exception_profile = param->ds_exception_profile;

	entry.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;
	entry.index = param->gem_port_index;
	entry.instance = 0;
	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret)
		return ret;

	/*
		set exception profile for US GEM port
	*/
	entry.id = ONU_GPE_US_GEM_PORT_TABLE_ID;
	entry.index = param->gem_port_index;
	entry.instance = 0;
	ret = TABLE_GET(ctrl, &entry);

	if (ret)
		return ret;

	entry.data.us_gem_port.exception_profile = param->us_exception_profile;

	entry.id = ONU_GPE_US_GEM_PORT_TABLE_ID;
	entry.index = param->gem_port_index;
	entry.instance = 0;
	ret = gpe_table_entry_set(p_dev, &entry);
	if (ret)
		return ret;

	return ret;
}

enum onu_errorcode
gpe_ani_exception_cfg_get(struct onu_device *p_dev,
			  const struct gpe_ani_exception_idx *in,
			  struct gpe_ani_exception_cfg *out)
{
	enum onu_errorcode ret;
	struct onu_control *ctrl = p_dev->ctrl;
	struct gpe_table_entry entry;

	if (in->gem_port_index >= 0x100) {
		ONU_DEBUG_ASSERT751("gpe_ani_exception_cfg_get", 6726, "in->gem_port_index >= ONU_GPE_MAX_GPIX");
		return ONU751_VALUE_RANGE_ERR;
	}

	out->gem_port_index = in->gem_port_index;

	/*
		get DS GEM port exception profile
	*/
	entry.id = ONU_GPE_DS_GEM_PORT_TABLE_ID;
	entry.index = in->gem_port_index;
	entry.instance = 0;
	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	out->ds_exception_profile = entry.data.ds_gem_port.exception_profile;


	/*
		get US GEM port exception profile
	*/
	entry.id = ONU_GPE_US_GEM_PORT_TABLE_ID;
	entry.index = in->gem_port_index;
	entry.instance = 0;
	ret = TABLE_GET(ctrl, &entry);
	if (ret)
		return ret;

	out->us_exception_profile = entry.data.us_gem_port.exception_profile;

	return ret;
}

enum onu_errorcode
gpe_exception_queue_cfg_set(struct onu_device *p_dev,
			    const struct gpe_exception_queue_cfg *param)
{
	struct gpe_table_entry entry;

	memset(&entry, 0x00, sizeof(entry));

	entry.id = ONU_GPE_REDIRECTION_TABLE_ID;   /* table id 73 (64+9) */
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = param->exception_index;      /* ROW index 0..31 */

	entry.data.redirection.redirection_queue_index = param->exception_queue;                  /* bits 0-7 */
	entry.data.redirection.snooping_enable = param->snooping_enable ? 1 : 0;                   /* bit 8 */
	entry.data.redirection.remove_meta_data_header = param->remove_meta_data_header ? 1 : 0;   /* bit 9 */
	entry.data.redirection.no_exception_policer = param->no_exception_policer ? 1 : 0;         /* bit 10 */

	if (entry.index >= ONU_GPE_REDIRECTION_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_exception_queue_cfg_set", 6613, "param->exception_index >= ONU_GPE_REDIRECTION_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	return gpe_table_entry_set(p_dev, &entry);
}

enum onu_errorcode
gpe_exception_queue_cfg_get(struct onu_device *p_dev,
			    const struct gpe_exception_queue_idx *in,
			    struct gpe_exception_queue_cfg *out)
{
	struct gpe_table table;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	memset(&entry, 0, sizeof(entry));
	memset(&table, 0, sizeof(table));
	out->exception_index = in->exception_index;

	table.id = ONU_GPE_REDIRECTION_TABLE_ID;
	table.instance = ONU_GPE_ALL_PE_MASK;
	table.index = in->exception_index;

	if (table.index >= ONU_GPE_REDIRECTION_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_exception_queue_cfg_get", 6643, "in->exception_index >= ONU_GPE_REDIRECTION_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	ret = gpe_table_entry_get(p_dev, &table, &entry);

	out->exception_queue = entry.data.redirection.redirection_queue_index;
	out->snooping_enable = entry.data.redirection.snooping_enable ?
								true : false;
	out->remove_meta_data_header =
		entry.data.redirection.remove_meta_data_header ? true : false; /* bit 9 */
	out->no_exception_policer =
		entry.data.redirection.no_exception_policer ? true : false;    /* bit 10 */

	return ret;
}

enum onu_errorcode
gpe_tr181_counter_get(struct onu_device *p_dev,
		      const struct gpe_tr181_counters_cfg *in,
		      struct gpe_tr181_counters *out)
{
	struct gpe_cnt_octrlg_val octrlg_cnt;
	struct gpe_cnt_ictrlg_val ictrlg_cnt;
	struct ictrll_counter ictrll_cnt;
	uint32_t qdc[4];
	uint8_t i;

	if (in->us_egress_queue_num >= ARRAY_SIZE(in->us_egress_queue_list) ||
	    in->ds_egress_queue_num >= ARRAY_SIZE(in->ds_egress_queue_list)) {
		ONU_DEBUG_ASSERT751("gpe_tr181_counter_get", 4837, "in->us_egress_queue_num >= ARRAY_SIZE(in->us_egress_queue_list) || in->ds_egress_queue_num >= ARRAY_SIZE(in->ds_egress_queue_list)");
		return ONU751_VALUE_RANGE_ERR;
	}
	for (i = 0; i < in->us_egress_queue_num; i++)
		if (in->us_egress_queue_list[i] >= EGRESS_QUEUE_ID_MAX)
			return ONU751_VALUE_RANGE_ERR;
	for (i = 0; i < in->ds_egress_queue_num; i++)
		if (in->ds_egress_queue_list[i] >= EGRESS_QUEUE_ID_MAX)
			return ONU751_VALUE_RANGE_ERR;

	(void)octrlg_counter_get(&octrlg_cnt);
	(void)ictrlg_counter_get(&ictrlg_cnt);

	out->bytes_sent = octrlg_cnt.tx_gem_pdu_bytes_total +
			  octrlg_cnt.tx_gem_idle_frames_total *
				octrlg_idle_len_get() +
			  octrlg_cnt.tx_tcont_total *
				gtc_upstream_header_len_get();
	out->bytes_received = gtc_gem_rxbcnt_get() + gtc_gem_rxfcnt_get() * 5;
	out->packets_sent = octrlg_cnt.tx_gem_frames_total;
	out->packets_received = ictrlg_cnt.rx_gem_frames_total;
	out->errors_received = (uint32_t)(gtc_gem_fuerrcnt_get() +
				ictrlg_cnt.fcserror +
				ictrlg_cnt.undersize_error +
				ictrlg_cnt.omci_drop);

	out->errors_sent = 0;
	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++) {
		out->errors_sent += ictrll_pdc_get(i);
		(void)ictrll_counter_get(i, &ictrll_cnt);
		out->errors_sent += (uint32_t)ictrll_cnt.rx_undersized_frames;
	}

	out->discard_packets_sent = 0;
	for (i = 0; i < in->us_egress_queue_num; i++) {
		if (tmu_equeue_discard_counters_get(
			(uint32_t)in->us_egress_queue_list[i], qdc) != 0)
			return ONU_STATUS_ERR;
		out->discard_packets_sent += qdc[0] + qdc[1] + qdc[2] + qdc[3];
	}
	for (i = 0; i < ONU_GPE_MAX_ETH_UNI; i++)
		out->discard_packets_sent += iqm_iqueue_discard_counter_get(i);

	out->discard_packets_received = 0;
	for (i = 0; i < in->ds_egress_queue_num; i++) {
		if (tmu_equeue_discard_counters_get(
			(uint32_t)in->ds_egress_queue_list[i], qdc) != 0)
			return ONU_STATUS_ERR;
		out->discard_packets_received += qdc[0] + qdc[1] + qdc[2] +
						 qdc[3];
	}
	out->discard_packets_received += iqm_iqueue_discard_counter_get(5) +
				         iqm_iqueue_discard_counter_get(6) +
					 iqm_iqueue_discard_counter_get(7);

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_device_capability_get(struct gpe_capability *cap)
{
	uint32_t analog, fuse0, sel;

	if (gpe_chip_version == GPE_CHIP_UNKNOWN)
		gpe_chip_version = onu_chip_get();
	if (gpe_chip_version == GPE_CHIP_UNKNOWN)
		return GPE_STATUS_NOT_AVAILABLE;

	cap->hw_version = gpe_chip_version;
	cap->max_bridge_port = 88;

	status_fuses_get(&analog, &fuse0);

	if (((analog & STATUS_ANALOG_FS_MASK) >> STATUS_ANALOG_FS_OFFSET) == 0)
		sel = 0;
	else
		sel = (fuse0 & STATUS_FUSE0_F0_MASK) >> STATUS_FUSE0_F0_OFFSET;

	cap->max_gpix = 256;					/* 0x100 on every row */
	switch (sel) {
	case 0:
		cap->max_meter = 64;  cap->max_eth_uni = 2; cap->max_pots_uni = 0; cap->device_type = 1;
		break;
	case 1:
		cap->max_meter = 128; cap->max_eth_uni = 4; cap->max_pots_uni = 4; cap->device_type = 2;
		break;
	case 2:
		cap->max_meter = 256; cap->max_eth_uni = 4; cap->max_pots_uni = 0; cap->device_type = 3;
		break;
	case 3:
		cap->max_meter = 256; cap->max_eth_uni = 1; cap->max_pots_uni = 0; cap->device_type = 4;
		break;
	case 4:
		cap->max_meter = 64;  cap->max_eth_uni = 1; cap->max_pots_uni = 0; cap->device_type = 5;
		break;
	case 5:
		cap->max_meter = 256; cap->max_eth_uni = 1; cap->max_pots_uni = 0; cap->device_type = 6;
		break;
	case 6:
		cap->max_meter = 128; cap->max_eth_uni = 2; cap->max_pots_uni = 2; cap->device_type = 7;
		break;
	case 12:
		cap->max_meter = 64;  cap->max_eth_uni = 2; cap->max_pots_uni = 0; cap->device_type = 8;
		break;
	default:
		cap->max_meter = 64;  cap->max_eth_uni = 2; cap->max_pots_uni = 0; cap->device_type = 0;
		break;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_capability_cache_init(void)
{
	return gpe_device_capability_get(&gpe_cap_cache);
}

uint32_t gpe_capability_max_bridge_port_get(void)
{
	return gpe_cap_cache.max_bridge_port;
}

enum onu_errorcode gpe_capability_get(struct onu_device *p_dev,
				      struct gpe_capability *param)
{
	UNUSED_PARAM_DEV;

	memcpy(param, &gpe_cap_cache, sizeof(*param));
	return ONU_STATUS_OK;
}

enum onu_errorcode
gpe_exception_profile_setup(struct onu_control *ctrl,
			       uint32_t profile,
			       uint32_t ing_set, uint32_t ing_clr,
			       uint32_t egr_set, uint32_t egr_clr)
{
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;
	unsigned long flags = 0;

	if (profile >= ONU_GPE_EXCEPTION_TABLE_SIZE)
		return ONU751_VALUE_RANGE_ERR;

	onu_spin_lock_get(&exception_lock, ONU_LOCK_MODE_NONE, &flags);

	tbl.id       = ONU_GPE_EXCEPTION_TABLE_ID;   /* 78 */
	tbl.instance = ONU_GPE_ALL_PE_MASK;          /* 0x3F */
	tbl.index    = profile;

	/* gpe_table_entry_get() open-coded on ctrl — it IS these three lines
	   (drv_onu_gpe_tables.c), and it is the only reason that helper needed a p_dev. */
	memcpy(&entry, &tbl, sizeof(struct gpe_table));
	entry.result = 0;
	ret = TABLE_GET(ctrl, &entry);
	if (ret == ONU_STATUS_OK) {
		/* Masked RMW: new = (SET | current) & ~CLR, per word. */
		entry.data.exception.ingress_exception_flag_mask =
			(ing_set |
			 entry.data.exception.ingress_exception_flag_mask) &
			~ing_clr;
		entry.data.exception.egress_exception_flag_mask =
			(egr_set |
			 entry.data.exception.egress_exception_flag_mask) &
			~egr_clr;

		/* Re-assert the addressing fields: our gpe_table_entry_intcmd
		   expects the LOGICAL table id (it applies GPE_IS_PE_TABLE /
		   GPE_TABLE_ID), so we must pass 78 here even though a raw read
		   helper may have rewritten entry.id. Commit all six PEs. */
		entry.id       = ONU_GPE_EXCEPTION_TABLE_ID;
		entry.instance = ONU_GPE_ALL_PE_MASK;
		entry.index    = profile;

		ret = gpe_table_entry_intcmd(ctrl, &entry,
					     ONU_GPE_COP_SET);
	}

	onu_spin_lock_release(&exception_lock, ONU_LOCK_MODE_NONE, flags);

	return ret;
}

enum onu_errorcode
gpe_exception_profile_curr_cfg_get(struct onu_control *ctrl, uint32_t profile,
				      uint32_t *p_ing, uint32_t *p_egr)
{
	struct gpe_table tbl;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	if (profile >= ONU_GPE_EXCEPTION_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_exception_profile_curr_cfg_get", 6887, "exc_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	memset(&tbl, 0, sizeof(tbl));
	tbl.id       = ONU_GPE_EXCEPTION_TABLE_ID;
	tbl.instance = ONU_GPE_ALL_PE_MASK;
	tbl.index    = profile;

	memcpy(&entry, &tbl, sizeof(struct gpe_table));
	entry.result = 0;
	ret = TABLE_GET(ctrl, &entry);
	if (ret != ONU_STATUS_OK)
		return ret;

	if (p_ing)
		*p_ing = entry.data.exception.ingress_exception_flag_mask;
	if (p_egr)
		*p_egr = entry.data.exception.egress_exception_flag_mask;

	return ONU_STATUS_OK;
}

int net_lan_promisc_mode_enable(uint32_t netdev_port, uint8_t enable)
{
	static uint32_t saved_ing[4];
	struct onu_control *ctrl = &onu_control[0];
	uint32_t ing = 0, egr = 0;
	enum onu_errorcode ret;
	int idx;

	if (!ctrl->gpe_init)
		return -1;

	idx = net_uni_get((uint8_t)netdev_port);
	if (idx < 0 || idx >= 4)		/* desc[].f4 != 1 or f8 == -1 -> -1 */
		return -1;

	if (enable) {
		ret = gpe_exception_profile_curr_cfg_get(ctrl, 1, &ing, &egr);
		if (ret != ONU_STATUS_OK)
			return (int)ret;
		saved_ing[idx] = ing;
		return (int)gpe_exception_profile_setup(ctrl, 1, 1, 0, 0, 0);
	}

	ing = saved_ing[idx];
	return (int)gpe_exception_profile_setup(ctrl, 1, ing, !(ing & 1) ? 1 : 0, 0, 0);
}

int net_mac_set(uint32_t netdev_port, const uint8_t *mac)
{
	struct onu_control *ctrl = &onu_control[0];
	uint32_t i;
	int pport, rc = 0;

	if ((int32_t)netdev_port >= 8)
		return -1;
	if (!ctrl->gpe_init)
		return 0;			/* ⚠ ZERO, unlike the promisc sibling's -1 */
	if (netdev_port >= 8u)
		return 0;
	if ((1u << netdev_port) & 0xe1u)	/* ports 0,5,6,7: silent success, no write */
		return 0;

	pport = net_uni_get((uint8_t)netdev_port);
	if (pport < 0)
		return -1;

	for (i = 0; i < onu_lport2pport.cnt_lport; i++)
		if (onu_lport2pport.map[i] == (uint8_t)pport)
			rc = (int)lan_port_mac_set_ll(ctrl, i, mac);	/* LAST rc wins */

	return rc;
}

enum onu_errorcode
gpe_exception_profile_cfg_set(struct onu_device *p_dev,
			      const struct gpe_exception_profile_cfg *param)
{
	if (param->exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_exception_profile_cfg_set", 6870, "param->exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}

	return gpe_exception_profile_setup(p_dev->ctrl,
			param->exception_profile,
			param->ingress_exception_mask,
			~param->ingress_exception_mask,
			param->egress_exception_mask,
			~param->egress_exception_mask);
}

enum onu_errorcode
gpe_exception_profile_cfg_get(struct onu_device *p_dev,
			      const struct gpe_exception_profile_idx *in,
			      struct gpe_exception_profile_cfg *out)
{
	struct gpe_table table;
	struct gpe_table_entry entry;
	enum onu_errorcode ret;

	memset(&entry, 0, sizeof(entry));
	memset(&table, 0, sizeof(table));		/*... and `table' too */

	table.id = ONU_GPE_EXCEPTION_TABLE_ID;
	table.instance = ONU_GPE_ALL_PE_MASK;	/* 0x3F */
	table.index = in->exception_profile;

	if (table.index >= ONU_GPE_EXCEPTION_TABLE_SIZE) {
		ONU_DEBUG_ASSERT751("gpe_exception_profile_cfg_get", 6909, "in->exception_profile >= ONU_GPE_EXCEPTION_TABLE_SIZE");
		return ONU751_VALUE_RANGE_ERR;
	}
	out->exception_profile = in->exception_profile;

	ret = gpe_table_entry_get(p_dev, &table, &entry);

	out->ingress_exception_mask =
			entry.data.exception.ingress_exception_flag_mask;
	out->egress_exception_mask =
			entry.data.exception.egress_exception_flag_mask;

	return ret;
}

enum onu_errorcode gpe_egress_port_enable(struct onu_device *p_dev,
					  const struct gpe_epn *param)
{
	UNUSED_PARAM_DEV;

	if (param->epn >= ONU_GPE_MAX_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_enable", 4999, "param->epn >= ONU_GPE_MAX_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_egress_port_enable(param->epn, true) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

enum onu_errorcode gpe_egress_port_disable(struct onu_device *p_dev,
					   const struct gpe_epn *param)
{
	UNUSED_PARAM_DEV;

	if (param->epn >= ONU_GPE_MAX_EGRESS_PORT) {
		ONU_DEBUG_ASSERT751("gpe_egress_port_disable", 5011, "param->epn >= ONU_GPE_MAX_EGRESS_PORT");
		return ONU751_VALUE_RANGE_ERR;
	}

	if (tmu_egress_port_enable(param->epn, false) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

uint32_t gpe_enqueue_flush(struct onu_control *ctrl, const uint16_t epn)
{
	int ret;
	uint32_t cnt=0;
	struct onu_pdu_info info;

	if(epn == 127)
		return 0;

#define GPE_ENQUEUE_FLUSH_MAX_ROUNDS	ONU_GPE_LLT_MAX

	while (cnt < GPE_ENQUEUE_FLUSH_MAX_ROUNDS) {
		ret = ssb_egress_info_read(epn, &info);
		if (ret != 0 || info.hlsa == ONU_GPE_LLT_NIL)
			break;
		ssb_egress_data_read(&info, NULL);
		cnt++;
	}

	if (cnt >= GPE_ENQUEUE_FLUSH_MAX_ROUNDS)
		ONU_DEBUG_ERR("gpe_enqueue_flush(epn %u): drain hit the %u-round bound - the SSB "
			      "egress FIFO is not draining (tlsa/hlsa NIL mismatch?)",
			      epn, (uint32_t)GPE_ENQUEUE_FLUSH_MAX_ROUNDS);

	if (ctrl && epn < ONU_GPE_MAX_EGRESS_PORT)
		ctrl->gc_count[epn] += cnt;

	return cnt;
}

enum onu_errorcode gpe_enqueue_modify(struct onu_control *ctrl, const uint16_t qid, const bool ena)
{
	unsigned long flags = 0;
	struct gpe_table_entry entry;
	uint32_t index = qid / 32;
	uint32_t mask = 1 << (qid % 32);
	enum onu_errorcode ret;

	if (index >= ONU_GPE_ENQUEUE_TABLE_SIZE)
		return ONU751_VALUE_RANGE_ERR;

	memset(&entry, 0x00, sizeof(entry));

	onu_spin_lock_get(&enqueue_lock, ONU_LOCK_MODE_NONE, &flags);

	entry.id = ONU_GPE_ENQUEUE_TABLE_ID;
	entry.instance = ONU_GPE_ALL_PE_MASK;
	entry.index = index;
	ret = TABLE_GET(ctrl, &entry);
	if (ret != ONU_STATUS_OK) {
		onu_spin_lock_release(&enqueue_lock, ONU_LOCK_MODE_NONE, flags);
		return ret;
	}

	if(ena)
		entry.data.enqueue.enable |= mask;
	else
		entry.data.enqueue.enable &= ~mask;

	entry.id = ONU_GPE_ENQUEUE_TABLE_ID;
	entry.index = index;
	entry.instance = ONU_GPE_ALL_PE_MASK;

	ret = gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET);

	onu_spin_lock_release(&enqueue_lock, ONU_LOCK_MODE_NONE, flags);
	return ret;
}

static int gpe_enqueue_find(struct onu_control *ctrl, const uint32_t sbid, const bool ena)
{
	int i,k=sbid<<3;
	struct tmu_sched_blk_in_link sbit;

	for(i=0;i<8;i++,k++) {
		if (tmu_sched_blk_in_link_get(k, &sbit) != 0)
			return ONU_STATUS_ERR;
		if(sbit.sie == 0)
			continue;
		if(sbit.sit == 1) {
			if (gpe_enqueue_find(ctrl, sbit.qsid, ena) != 0)
				return ONU_STATUS_ERR;
			continue;
		}
		gpe_enqueue_modify(ctrl, sbit.qsid, ena);
	}
	return 0;
}

void gpe_enqueue_enable(struct onu_control *ctrl, const uint32_t epn, const bool ena)
{
	struct tmu_eport_link epmt;

	if (tmu_egress_port_link_get(epn, &epmt) != 0)
		return;
	if (epmt.epe != 1)
		return;

	if (gpe_enqueue_find(ctrl, epmt.sbid, ena) != 0)
		return;

	if(ena == false)
		gpe_enqueue_flush(ctrl, epn);
}

/*! @} */

/*! @} */

#include <linux/moduleparam.h>
#include <linux/kernel.h>	/* kstrtou32 */
#include <linux/string.h>
#include <linux/errno.h>
#include <linux/sysfs.h>	/* sysfs_emit */
#include <gpon_island.h>

static struct {
	uint32_t cir, cbs;		/* the policy; cir 0 = off (the default) */
	int32_t meter;			/* the pair this module programmed, -1 = none */
	uint32_t prog_cir, prog_cbs;	/* the policy values that pair was programmed with */
	uint32_t hw_cir, hw_cbs;	/* what the pair read back right after (cir quantised by the TBM) */
	bool full_said;			/* "no free meter pair" was printed (once per policy) */
} lan_exc_pol = { .meter = -1 };

/* true when the recorded pair is still enabled and still holds what this module wrote there */
static bool lan_exc_pol_meter_ours(void)
{
	struct gpe_meter_cfg cfg;
	bool en = false;

	if (lan_exc_pol.meter < 0)
		return false;
	if (meter_cfg_get(NULL, (uint16_t)lan_exc_pol.meter, &en, &cfg) != ONU_STATUS_OK)
		return false;
	return en && cfg.cir == lan_exc_pol.hw_cir && cfg.cbs == lan_exc_pol.hw_cbs;
}

/* a pair holding the current policy, claimed and programmed as needed; 0, or -ENOSPC / -EIO */
static int lan_exc_pol_meter_ensure(void)
{
	struct gpe_meter_cfg cfg;
	bool en = false;
	uint16_t i;

	if (lan_exc_pol_meter_ours()) {
		if (lan_exc_pol.prog_cir == lan_exc_pol.cir && lan_exc_pol.prog_cbs == lan_exc_pol.cbs)
			return 0;
	} else {
		lan_exc_pol.meter = -1;
		for (i = 0; i < ONU_GPE_MAX_TBM; i += 2) {
			if (meter_cfg_get(NULL, i, &en, &cfg) == ONU_STATUS_OK && !en) {
				lan_exc_pol.meter = i;
				break;
			}
		}
		if (lan_exc_pol.meter < 0)
			return -ENOSPC;
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.index = (uint32_t)lan_exc_pol.meter;
	cfg.cir = lan_exc_pol.cir;
	cfg.pir = lan_exc_pol.cir;
	cfg.cbs = lan_exc_pol.cbs;
	cfg.pbs = lan_exc_pol.cbs;
	cfg.mode = GPE_METER_RFC2698;
	cfg.color_aware = 0;
	if (meter_cfg_set(NULL, true, &cfg) != ONU_STATUS_OK ||
	    meter_cfg_get(NULL, (uint16_t)lan_exc_pol.meter, &en, &cfg) != ONU_STATUS_OK || !en) {
		lan_exc_pol.meter = -1;
		return -EIO;
	}
	lan_exc_pol.prog_cir = lan_exc_pol.cir;
	lan_exc_pol.prog_cbs = lan_exc_pol.cbs;
	lan_exc_pol.hw_cir = cfg.cir;
	lan_exc_pol.hw_cbs = cfg.cbs;
	return 0;
}

/* gives the policer's pair back to the free list -- only a pair that is still ours */
static void lan_exc_pol_meter_release(void)
{
	struct gpe_meter_cfg cfg;
	bool en = false;

	if (lan_exc_pol_meter_ours() &&
	    meter_cfg_get(NULL, (uint16_t)lan_exc_pol.meter, &en, &cfg) == ONU_STATUS_OK) {
		cfg.index = (uint32_t)lan_exc_pol.meter;
		(void)meter_cfg_set(NULL, false, &cfg);
	}
	lan_exc_pol.meter = -1;
}

void gpe_lan_exc_policer_row(struct gpe_lan_port_table *row)
{
	if (lan_exc_pol.cir) {
		if (lan_exc_pol_meter_ensure() == 0) {
			row->uni_except_meter_id = (uint32_t)lan_exc_pol.meter;
			row->uni_except_meter_enable = 1;
			return;
		}
		if (!lan_exc_pol.full_said) {
			ONU_DEBUG_ERR("lan_exc_policer: no meter pair could be claimed and programmed -- the LAN exception path is NOT policed");
			lan_exc_pol.full_said = true;
		}
	}
	row->uni_except_meter_enable = 0;
}

struct lan_exc_pol_req {
	uint32_t cir, cbs;
};

/* on the island: store the policy and rewrite every LAN-port row through the choke point */
static long lan_exc_pol_apply(void *arg)
{
	const struct lan_exc_pol_req *r = arg;
	struct onu_control *ctrl = &onu_control[0];
	struct gpe_table_entry entry;
	unsigned long flags = 0;
	uint32_t lport;
	long rc = 0;

	lan_exc_pol.cir = r->cir;
	lan_exc_pol.cbs = r->cbs;
	lan_exc_pol.full_said = false;
	if (!onu_is_initialized())
		return 0;	/* the GPE is not up: each LAN-port row takes the policy when it is written */

	onu_spin_lock_get(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, &flags);
	for (lport = 0; lport < ONU_GPE_MAX_ETH_UNI; lport++) {
		memset(&entry, 0, sizeof(entry));
		entry.id = ONU_GPE_LAN_PORT_TABLE_ID;
		entry.index = lport;
		entry.instance = ONU_GPE_ALL_PE_MASK;
		if (TABLE_GET(ctrl, &entry) != ONU_STATUS_OK ||
		    gpe_table_entry_intcmd(ctrl, &entry, ONU_GPE_COP_SET) != ONU_STATUS_OK)
			rc = -EIO;
	}
	onu_spin_lock_release(&gpe_cfg_lock, ONU_LOCK_MODE_NONE, flags);

	if (!lan_exc_pol.cir && lan_exc_pol.meter >= 0)
		lan_exc_pol_meter_release();
	return rc;
}

static int lan_exc_policer_set(const char *val, const struct kernel_param *kp)
{
	struct lan_exc_pol_req r = { 0, 0 };
	char buf[32], *comma;
	size_t n = strcspn(val, "\n");

	if (n == 0 || n >= sizeof(buf))
		return -EINVAL;
	memcpy(buf, val, n);
	buf[n] = '\0';
	if (strcmp(buf, "off") != 0 && strcmp(buf, "0") != 0) {
		comma = strchr(buf, ',');
		if (!comma)
			return -EINVAL;
		*comma = '\0';
		if (kstrtou32(buf, 10, &r.cir) || kstrtou32(comma + 1, 10, &r.cbs))
			return -EINVAL;
		if (r.cir < ONU_GPE_METER_CIR_MIN || r.cir > ONU_GPE_METER_CIR_MAX ||
		    r.cbs == 0 || r.cbs > ONU_GPE_METER_CBS_MAX)
			return -ERANGE;
	}
	return (int)gpon_island_call(lan_exc_pol_apply, &r, "onu lan_exc_policer");
}

static int lan_exc_policer_get(char *buf, const struct kernel_param *kp)
{
	if (!lan_exc_pol.cir)
		return sysfs_emit(buf, "off\n");
	return sysfs_emit(buf, "%u,%u\n", lan_exc_pol.cir, lan_exc_pol.cbs);
}

static const struct kernel_param_ops lan_exc_policer_ops = {
	.set = lan_exc_policer_set,
	.get = lan_exc_policer_get,
};
module_param_cb(lan_exc_policer, &lan_exc_policer_ops, NULL, 0644);
MODULE_PARM_DESC(lan_exc_policer,
	"LAN exception (to-CPU) policer: off (default) or <cir>,<cbs> in the meter API's units (omcid's: 8000000,240000)");

static struct {
	uint32_t rate, burst;	/* the limit; rate 0 = none (the default) */
	int32_t index;		/* the EPN 68 shaper gpe_init created, -1 = not yet */
} host_shp = { .index = -1 };

static void gpe_host_shaper_rates(uint32_t *rate, uint32_t *burst)
{
	if (host_shp.rate) {
		*rate = host_shp.rate;
		*burst = host_shp.burst;
	} else {
		*rate = ONU_GPE_TBS_PIR_DEF;	/* == ONU_GPE_TBS_CIR_DEF == ONU_GPE_TBS_CIR_MAX */
		*burst = ONU_GPE_TBS_PBS_DEF;	/* == ONU_GPE_TBS_CBS_DEF */
	}
}

static void gpe_host_shaper_created(uint16_t index)
{
	host_shp.index = index;
}

struct host_shp_req {
	uint32_t rate, burst;
};

/* on the island: store the policy and, once gpe_init has created the shaper, program it */
static long host_shaper_apply(void *arg)
{
	const struct host_shp_req *r = arg;
	struct gpe_token_bucket_shaper_idx idx;
	struct gpe_token_bucket_shaper link;
	struct gpe_token_bucket_shaper_cfg cfg;
	uint32_t rate, burst;

	host_shp.rate = r->rate;
	host_shp.burst = r->burst;
	if (!onu_is_initialized() || host_shp.index < 0)
		return 0;	/* gpe_init has not run: it creates the shaper with this policy */

	idx.index = (uint32_t)host_shp.index;
	if (gpe_token_bucket_shaper_get(NULL, &idx, &link) != ONU_STATUS_OK)
		return -EIO;
	if (link.tbs_scheduler_block_input != ONU_GPE_EPN_VUNI0 * 8) {
		ONU_DEBUG_ERR("host_shaper: shaper %u is linked to scheduler input %u, not the host path's %u -- left alone",
			      idx.index, link.tbs_scheduler_block_input, ONU_GPE_EPN_VUNI0 * 8);
		return -EBUSY;
	}
	memset(&cfg, 0, sizeof(cfg));
	cfg.index = idx.index;
	cfg.enable = 1;		/* gpe_shaper_create's */
	cfg.mode = 0;		/* gpe_shaper_create's */
	gpe_host_shaper_rates(&rate, &burst);	/* locals: the cfg struct is packed */
	cfg.pir = rate;
	cfg.cir = rate;
	cfg.pbs = burst;
	cfg.cbs = burst;
	return gpe_token_bucket_shaper_cfg_set(NULL, &cfg) == ONU_STATUS_OK ? 0 : -EIO;
}

static int host_shaper_set(const char *val, const struct kernel_param *kp)
{
	struct host_shp_req r = { 0, 0 };
	char buf[32], *comma;
	size_t n = strcspn(val, "\n");

	(void)kp;
	if (n == 0 || n >= sizeof(buf))
		return -EINVAL;
	memcpy(buf, val, n);
	buf[n] = '\0';
	if (strcmp(buf, "off") != 0 && strcmp(buf, "0") != 0) {
		comma = strchr(buf, ',');
		if (!comma)
			return -EINVAL;
		*comma = '\0';
		if (kstrtou32(buf, 10, &r.rate) || kstrtou32(comma + 1, 10, &r.burst))
			return -EINVAL;
		if (r.rate < ONU_GPE_TBS_CIR_MIN || r.rate > ONU_GPE_TBS_CIR_MAX ||
		    r.burst == 0 || r.burst > ONU_GPE_TBS_CBS_MAX)
			return -ERANGE;
	}
	return (int)gpon_island_call(host_shaper_apply, &r, "onu host_shaper");
}

static int host_shaper_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	if (!host_shp.rate)
		return sysfs_emit(buf, "off\n");
	return sysfs_emit(buf, "%u,%u\n", host_shp.rate, host_shp.burst);
}

static const struct kernel_param_ops host_shaper_ops = {
	.set = host_shaper_set,
	.get = host_shaper_get,
};
module_param_cb(host_shaper, &host_shaper_ops, NULL, 0644);
MODULE_PARM_DESC(host_shaper,
	"Shaper of the host netdev's path (what the OLT sends the module's own IP host): off (default, no limit) or "
	"<rate>,<burst> in bytes/s and bytes (7.5.1's: 64000,2048)");
