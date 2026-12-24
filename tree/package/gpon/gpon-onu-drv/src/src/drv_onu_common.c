/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#ifdef HAVE_CONFIG_H
#include "drv_onu_config.h"
#endif

#ifndef ONU_LIBRARY
#include "ifxos_memory_alloc.h"
#endif
#include "ifxos_time.h"

#if defined(__GNUC__) && ! defined(__KERNEL__)
#include <stdarg.h>
#endif

#include "drv_onu_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_cli_core.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_timer.h"
#include "drv_onu_common_interface.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_ll_gtc.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_ll_sys.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_ll_ictrll.h"
#include "drv_onu_ll_octrll.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_register.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_ll_sce.h"
#include "drv_onu_ll_cop.h"
#include "drv_onu_ll_ssb.h"
#include "drv_onu_o1.h"
#include <linux/moduleparam.h>
#include <linux/sysfs.h>
#include <linux/delay.h>
#include <linux/ktime.h>
#include <linux/reboot.h>
#include <gpon_island.h>


static uint8_t tm_omci_download_enable;
static uint8_t tm_omci_delay_tx_enable;
static uint8_t tm_ignore_ploam_rx_loss_enable;

uint8_t onu_omci_download_enable_get(void)
{
	return tm_omci_download_enable;
}

uint8_t onu_omci_delay_tx_enable_get(void)
{
	return tm_omci_delay_tx_enable;
}

/** dump tables instead of using detailed printout */
uint8_t raw_mode = 0;

#ifdef INCLUDE_DEBUG_SUPPORT
#  if defined(__GNUC__)
#     if defined(__KERNEL__)
const char *onu_dbg_str[] = { KERN_INFO, KERN_WARNING, KERN_ERR, "" };
#else
const char *onu_dbg_str[] = { " msg - ", " wrn - ", " err - ", "" };
#endif

int onu_debug_print(const enum onu_debug_level level_in, const char *format, ...)
{
	int ret = 0;
	va_list ap;
	const enum onu_debug_level level = (level_in == ONU_DBG_ERR_INFO) ? ONU_DBG_ERR : level_in;

	if ((level < ONU_DBG_OFF) && (level >= onu_debug_lvl)) {
		va_start(ap, format);
#     if defined(__KERNEL__)
		{
			struct va_format vaf;

			vaf.fmt = format;
			vaf.va = &ap;
			ret = printk("%s" DEBUG_PREFIX " %pV" ONU_CRLF,
				     (level_in == ONU_DBG_ERR_INFO) ? KERN_INFO : onu_dbg_str[level], &vaf);
		}
#     else
		ret = printf(DEBUG_PREFIX "%s", onu_dbg_str[level]);
		ret = vprintf(format, ap);
		ret = printf(ONU_CRLF);
#     endif
		va_end(ap);
	}
	return ret;
}
#  else
int onu_debug_print_err(const char *format, ...)
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = printf(DEBUG_PREFIX " err - ");
	ret = vprintf(format, ap);
	ret = printf(ONU_CRLF);
	va_end(ap);

	return ret;
}

int onu_debug_print_wrn(const char *format, ...)
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = printf(DEBUG_PREFIX " wrn - ");
	ret = vprintf(format, ap);
	ret = printf(ONU_CRLF);
	va_end(ap);

	return ret;
}

int onu_debug_print_msg(const char *format, ...)
{
	va_list ap;
	int ret = 0;

	va_start(ap, format);
	ret = printf(DEBUG_PREFIX " msg - ");
	ret = vprintf(format, ap);
	ret = printf(ONU_CRLF);
	va_end(ap);

	return ret;
}
#  endif
#endif

/** \addtogroup ONU_MAPI_REFERENCE_INTERNAL
   @{
*/

/** \addtogroup ONU_COMMON_INTERNAL
   @{
*/

/** what string support, driver version string */
const char onu_whatversion[] = ONU_WHAT_STR;

/** pointer to control structures. */
struct onu_control onu_control[MAX_ONU_INSTANCES];

/** chip version */
enum gpe_chip gpe_chip_version = GPE_CHIP_UNKNOWN;

enum onu_errorcode onu_fifo_init(struct onu_fifo *fifo, const char *p_name,
				 const uint32_t size)
{
	fifo->name = p_name;
	fifo->mask = 0;
	fifo->overflow = 0;
	fifo->lost = 0;

	fifo->buf = IFXOS_MemAlloc(size + 4);
	if (fifo->buf == NULL) {
		ONU_DEBUG_ERR("Can't allocate buffer for fifo %s.", p_name);
		return ONU_STATUS_ALLOC_ERR;
	}

	if (IFX_Var_Fifo_Init(&fifo->data,
			      (ulong_t *) &fifo->buf[0],
			      (ulong_t *) &(fifo->buf[size]),
			      size) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("Can't initialize fifo %s.", p_name);
		IFXOS_MemFree(fifo->buf);
		fifo->buf = NULL;
		return ONU_STATUS_ERR;
	}

	if (onu_spin_lock_init(&fifo->lock, p_name) != 0)
		return ONU_STATUS_ERR;

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_fifo_delete(struct onu_fifo *fifo)
{
	enum onu_errorcode ret = ONU_STATUS_OK;

	if (onu_spin_lock_delete(&fifo->lock) != 0)
		ret = ONU_STATUS_ERR;

	if (fifo->buf != NULL) {
		IFXOS_MemFree(fifo->buf);
		fifo->buf = NULL;
	}
	memset(&fifo->data, 0, sizeof(fifo->data));
	fifo->mask = 0;
	fifo->lost = 0;
	fifo->overflow = false;

	return ret;
}

STATIC enum onu_errorcode onu_fifo_clone_entry(struct onu_fifo *fifo,
					       const void *buf,
					       const uint32_t len)
{
	void *p_data;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	p_data = IFX_Var_Fifo_writeElement(&fifo->data, len);
	if (p_data) {
		memcpy(p_data, buf, len);
		fifo->overflow = false;
	} else {
		fifo->lost++;
		fifo->overflow = true;
	}
	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return p_data ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode onu_fifo_write(struct onu_fifo *fifo,
				  const uint32_t control,
				  const void *buf, const uint32_t len)
{
	uint8_t *p_data, *pBuffer;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	p_data =
	    (uint8_t *)IFX_Var_Fifo_writeElement(&fifo->data,
						 sizeof(struct onu_fifo_header)
						 + len);
	if (p_data) {
		((struct onu_fifo_header *) p_data)->id = control;
		((struct onu_fifo_header *) p_data)->len = len;
		if (len) {
			pBuffer = p_data + sizeof(struct onu_fifo_header);
			memcpy(&pBuffer[0], buf, len);
		}
		fifo->overflow = false;
	} else {
		fifo->lost++;
		fifo->overflow = true;
	}
	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return p_data ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode onu_fifo_write_value(struct onu_fifo *fifo,
					const uint32_t control,
					const uint32_t value)
{
	uint8_t *p_data, *buff;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	p_data = (uint8_t *)IFX_Var_Fifo_writeElement(
				&fifo->data,
				sizeof(struct onu_fifo_header) + 4);
	if (p_data) {
		((struct onu_fifo_header *) p_data)->id = control;
		((struct onu_fifo_header *) p_data)->len = 4;
		buff = p_data + sizeof(struct onu_fifo_header);
		*((uint32_t *)buff) = value;
		fifo->overflow = false;
	} else {
		fifo->lost++;
		fifo->overflow = true;
	}
	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return p_data ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

enum onu_errorcode onu_fifo_read(struct onu_fifo *fifo, void *buf,
				 uint32_t *len)
{
	void *ptr;
	unsigned long flags = 0;

	onu_spin_lock_get(&fifo->lock, ONU_LOCK_MODE_NONE, &flags);
	ptr = (struct onu_fifo_header *) IFX_Var_Fifo_readElement(&fifo->data,
								  len);
	if (ptr && buf && *len)
		memcpy(buf, ptr, *len);

	onu_spin_lock_release(&fifo->lock, ONU_LOCK_MODE_NONE, flags);

	return ptr ? ONU_STATUS_OK : ONU_STATUS_ERR;
}

#ifndef ONU_LIBRARY
static void event_clone(struct onu_control *ctrl,
			struct onu_fifo_header *src,
			uint32_t len)
{
	struct onu_device *p_dev;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return;

	p_dev = ctrl->p_dev_head;

	while (p_dev) {
		if (p_dev->nfc_fifo.mask & (1 << src->id)) {
			if (src->id == ONU_EVENT_OMCI_RECEIVE &&
			    !((uint32_t)p_dev->omci_mt_enable &
			      (1u << (((const struct gpe_omci_msg *)(src + 1))->message[2] & 31u)))) {
				p_dev = p_dev->p_next;
				continue;
			}
			if (onu_fifo_clone_entry(&p_dev->nfc_fifo, src, len) ==
			    ONU_STATUS_OK) {
				IFXOS_DrvSelectQueueWakeUp(
					&p_dev->select_queue,
					IFXOS_DRV_SEL_WAKEUP_TYPE_RD);
			} else {
				ONU_DEBUG_ERR("FIFO[%s] overflow, count=%d, lost=%u, src->id=%u",
					      p_dev->nfc_fifo.name,
					      IFX_Var_Fifo_getCount(&p_dev->nfc_fifo.data),
					      p_dev->nfc_fifo.lost,
					      (uint32_t)src->id);
			}
		}
		p_dev = p_dev->p_next;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);
}

int32_t onu_worker_thread(IFXOS_ThreadParams_t *param)
{
	struct onu_control *ctrl = (struct onu_control *)param->nArg1;
	struct onu_fifo_header *src;
	uint32_t len = 0;
	int ret;

	while (ctrl->run_worker) {
		ret = event_queue_wait(ctrl);
		if (ret)
			break;

		len = 0;
		src =
		    (struct onu_fifo_header *) IFX_Var_Fifo_peekElement(
						&ctrl->nfc_fifo.data, &len);
		if (src == NULL)
			continue;

		if (src->id == ONU_EVENT_STATE_CHANGE) {
			struct onu_fifo_data *p =
						(struct onu_fifo_data *) src;
			onu_hot_plug_state(p->data.state.curr_state,
					 p->data.state.previous_state);
		}

		if (ctrl->p_dev_head == NULL) {
			onu_fifo_read(&ctrl->nfc_fifo, NULL, &len);
			continue;
		}

		event_clone(ctrl, src, len);
		onu_fifo_read(&ctrl->nfc_fifo, NULL, &len);
	}

	return 0;
}

#endif /* ONU_LIBRARY */

void onu_ploam_log(const uint32_t id, void *data, const uint16_t size)
{
	event_add(&onu_control[0], id, data, size);
}

static uint8_t onu_gtc_alarm_flag[2];

STATIC enum onu_errorcode onu_gtc_alarm_set(struct onu_control *ctrl,
                                            const uint32_t alarm_id,
                                            const uint32_t set)
{
	uint32_t payload[2];

	if (alarm_id >= 2)
		return ONU751_VALUE_RANGE_ERR;

	if (!!onu_gtc_alarm_flag[alarm_id] == !!set)
		return ONU_STATUS_OK;

	onu_gtc_alarm_flag[alarm_id] ^= 1;

	payload[0] = alarm_id;
	payload[1] = set;
	return event_add(ctrl, ONU_EVENT_ALARM, payload, sizeof(payload));
}

#define PSM_EVENT_PLOAM_O5_ENTER            0x800
#define PSM_EVENT_PLOAM_O5_LEAVE            0x1000

void onu_ploam_state_change(struct onu_control *ctrl,
				const enum ploam_state curr_state,
				const enum ploam_state previous_state,
				const uint32_t elapsed_msec)
{
	struct ploam_state_data_get param;

	onu_lofev_fsm_note(curr_state, previous_state, elapsed_msec);
	param.curr_state = curr_state;
	param.previous_state = previous_state;
	param.elapsed_msec = elapsed_msec;

	event_add(ctrl, ONU_EVENT_STATE_CHANGE,
		  &param, sizeof(param));

	if (curr_state == PLOAM_STATE_O5) {
		(void)onu_net_status_ani(1);

		(void)psm_event_set(PSM_EVENT_PLOAM_O5_ENTER);

		if (previous_state != curr_state)
			return;
	} else if (previous_state == PLOAM_STATE_O5) {
		(void)onu_net_status_ani(0);
	} else {
		return;
	}
	(void)psm_event_set(PSM_EVENT_PLOAM_O5_LEAVE);
}


void optic_rx_pma_rx_data_reset(void);


#define GTC_DSSTAT_1_SYNC_MASK \
	(GTC_DSSTAT_1_STATE_MASK | GTC_DSSTAT_1_SFSTATE_MASK)
#define GTC_DSSTAT_1_SYNC_BOTH \
	(GTC_DSSTAT_1_STATE_SYNC | GTC_DSSTAT_1_SFSTATE_SF_SYNC)
#define GTC_DS_IN_SYNC(stat) \
	(((stat) & GTC_DSSTAT_1_SYNC_MASK) == GTC_DSSTAT_1_SYNC_BOTH)

#define ONU_TIMER_O6_RESYNC_VALUE	(10)

extern void ploam_fsm_state_set(struct ploam_context *ploam_ctx,
				enum ploam_state new_state);

extern void onu_synce_gtc_lof_handle(struct onu_control *ctrl);
extern uint8_t onu_synce_gtc_lof_flag;
extern uint8_t synce_holdoff;
extern uint8_t synce_cfg_store[8];

#define ONU_PLOAM_DS_DRAIN_MAX		(2 * PLOAM_DS_RING_SIZE)

static unsigned int onu_ds_ploam_loss_o5;

int onu_gtc_ds_ploam_handle(struct onu_control *ctrl)
{
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	int read_msg = -1;
	uint8_t oldprod, newprod;

	onu_lofev_now(&onu_lofev.pass_t);
	if ((gtc_r32(downstr_gtc_dsistat_1) & GTC_DSISTAT_1_RXDAT)
	    || ((onu_lofev.dsstat_rd = gtc_r32(downstr_gtc_dsstat_1)) & GTC_DSSTAT_1_RXDAT)) {
		unsigned int drain_guard = 0;

		while (((onu_lofev.dsstat_rd = gtc_r32(downstr_gtc_dsstat_1)) & GTC_DSSTAT_1_RXDAT)
		       && drain_guard++ < ONU_PLOAM_DS_DRAIN_MAX) {
			oldprod = ploam_ctx->ds_ring_prod;
			newprod = (uint8_t)((oldprod + 1) & PLOAM_DS_RING_MASK);

			if (ploam_ctx->ds_ring_cons == newprod) {
				ONU_DEBUG_ERR("PLOAM Rx - fifo overflow");
				read_msg = -3;
				break;
			}

			ploam_ctx->ds_ring_repeat[newprod] =
					ploam_ctx->ds_ring_repeat[oldprod];

			read_msg =
			    gtc_ploam_rd(&ploam_ctx->ds_ring[newprod],
					 &ploam_ctx->ds_ring[oldprod],
					 &ploam_ctx->ds_ring_repeat[newprod],
					 tm_ignore_ploam_rx_loss_enable);

			if (read_msg == 0) {
				ploam_ctx->ds_ring_prod = newprod;
				onu_lofev_ploam_note(ploam_ctx->ds_ring[newprod].msg_id,
						     ploam_ctx->ds_ring[newprod].onu_id,
						     ploam_ctx->ds_ring_repeat[newprod], 0);
			} else if (read_msg == -3)
				break;
		}

		if (drain_guard > ONU_PLOAM_DS_DRAIN_MAX)	/* only the bound failing with RXDAT still set leaves it above MAX */
			ONU_DEBUG_ERR("PLOAM ds drain loop hit the %u-iteration bound",
				      (unsigned int)ONU_PLOAM_DS_DRAIN_MAX);

		if (read_msg == -3) {
			gtc_ploam_rd_flush();
			gtc_w32(GTC_DSISTAT_1_RXDAT,
				downstr_gtc_dsistat_1);
			ploam_ctx->ds_ring_cons = 0;
			ploam_ctx->ds_ring_prod = 0;
			onu_lofev_ploam_note((uint8_t)ploam_ctx->curr_state, 0, 0, 1);
			if (ploam_ctx->curr_state == PLOAM_STATE_O5) {
				ONU_DEBUG_ERR("PLOAM loss detected, it could cause "
					      "unencrypted GEM ports, forcing OLT "
					      "reconfig");
				gtc_tx_control(0, 1);
				WRITE_ONCE(onu_ds_ploam_loss_o5, 1);
			} else {
				ONU_DEBUG_ERR("PLOAM loss detected, but not in O5");
			}
		} else {
			gtc_w32(GTC_DSISTAT_1_RXDAT, downstr_gtc_dsistat_1);
		}
	}

	return 0;
}

void onu_gtc_ds_ploam_loss_handle(struct onu_control *ctrl)
{
	if (READ_ONCE(onu_ds_ploam_loss_o5) == 0)
		return;
	WRITE_ONCE(onu_ds_ploam_loss_o5, 0);
	if (ctrl->ploam_ctx.curr_state == PLOAM_STATE_O5)
		ploam_fsm_state_set(&ctrl->ploam_ctx, PLOAM_STATE_O1);
}

enum onu_errorcode onu_gtc_ds_handle(struct onu_control *ctrl,
				     uint32_t timer_no)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t synce_mode;
#if 0				/* (defined(LINUX) && defined(__KERNEL__)) */
	static unsigned long old_jiffies;
#endif
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	vuint32_t downstr_gtc_dsistat_1, downstr_gtc_dsstat_1;
	if (!ctrl->ploam_fsm_enable)
		return ret;
	downstr_gtc_dsistat_1 = gtc_r32(downstr_gtc_dsistat_1);
	downstr_gtc_dsstat_1 = gtc_r32(downstr_gtc_dsstat_1);
	onu_lofev_ds_note(downstr_gtc_dsistat_1, downstr_gtc_dsstat_1);

	if (timer_no == ONU_MAX_TIMER) {
		if ((downstr_gtc_dsistat_1 &
		     (GTC_DSISTAT_1_GTCLSF |
		      GTC_DSISTAT_1_GTCLOF | GTC_DSISTAT_1_DLOS |
		      GTC_DSISTAT_1_BERINTV | GTC_DSISTAT_1_SF)) == 0) {
			if (ploam_ctx->ds_ring_cons == ploam_ctx->ds_ring_prod)
				return ret;
		}
	}

	if (ploam_ctx->curr_state == PLOAM_STATE_O1) {
		const bool in_sync = GTC_DS_IN_SYNC(downstr_gtc_dsstat_1);
		const uint32_t now = (uint32_t)jiffies;
		const bool fast = onu_o1_fast(&onu_o1, now, HZ);
		const uint32_t next_ms = fast ? ONU_O1_LOOK_MS : ONU_TIMER_SYNC_VALUE;
		const enum onu_o1_act act = onu_o1_look(&onu_o1, fast, in_sync, ploam_ctx->sync_latch != 0,
							timer_no == ONU_MAX_TIMER, now, HZ);

		onu_o1_note_look(act);
		if (in_sync) {
			if (ploam_ctx->sync_latch == 0) {
				/* FIRST sighting: re-arm the PMA, latch, restart TO0. */
				optic_rx_pma_rx_data_reset();
				ploam_ctx->sync_latch = 1;
				onu_timer_stop(ONU_TIMER_TO0);
				onu_timer_start(ONU_TIMER_TO0,
						next_ms);
			} else {
				/* SECOND sighting: now it counts. */
				ploam_ctx->sync_latch = 0;
				ploam_ctx->event |= PLOAM_GTC_FRAME_SYNC;
				memcpy(&synce_mode, &synce_cfg_store[0],
				       sizeof(synce_mode));
				if (synce_mode == 0) {
					if (synce_los_pin_hold() == 0)
						onu_los_pin_update(0);
				} else if (synce_mode == 1) {
					synce_holdoff = 5;
				}
				onu_synce_gtc_lof_flag = 0;
			}
		} else if (act == ONU_O1_WAIT) {
			/* a message's pass goes on as ever, and TO0 is still armed; TO0's own pass has nothing else to do */
			if (timer_no == ONU_TIMER_TO0) {
				onu_timer_stop(ONU_TIMER_TO0);
				onu_timer_start(ONU_TIMER_TO0, ONU_O1_LOOK_MS);
				return ret;
			}
		} else {
			onu_timer_stop(ONU_TIMER_TO0);
			onu_timer_start(ONU_TIMER_TO0,
					next_ms);
			optic_rx_pma_rx_data_reset();
		}
	}

	if (timer_no == ONU_TIMER_TO0 &&
	    ploam_ctx->curr_state == PLOAM_STATE_O6) {
		if (GTC_DS_IN_SYNC(downstr_gtc_dsstat_1)) {
			if (ploam_ctx->sync_latch == 0) {
				optic_rx_pma_rx_data_reset();
				ploam_ctx->sync_latch = 1;
				onu_timer_start(ONU_TIMER_TO0,
					ONU_TIMER_O6_RESYNC_VALUE);
			} else {
				ploam_ctx->sync_latch = 0;
			}
		} else {
			onu_timer_start(ONU_TIMER_TO0,
					ONU_TIMER_O6_RESYNC_VALUE);
		}
	}

	if (downstr_gtc_dsistat_1 & GTC_DSISTAT_1_GTCLOF) {
		if (ploam_ctx->curr_state != PLOAM_STATE_O1) {
			onu_synce_gtc_lof_flag = 1;
			ploam_ctx->event |= (PLOAM_LOS | PLOAM_LOF);
		}
	}

	/* SF */
	gtc_refresh_rdi();

	/* BER interval expired */
	if ((downstr_gtc_dsistat_1 & ploam_ctx->
	     dsimask) & GTC_DSISTAT_1_BERINTV) {
#if 0				/* (defined(LINUX) && defined(__KERNEL__)) */
		unsigned long tmp;
		tmp = jiffies - old_jiffies;
		old_jiffies = jiffies;
		ONU_DEBUG_ERR("IRQ REI %u", tmp / HZ);
#endif
		ret = onu_gtc_alarm_set(ctrl, 0,
			(downstr_gtc_dsstat_1 & GTC_DSSTAT_1_SD) ? 1u : 0u);
		if (ret != ONU_STATUS_OK)
			goto err;
		ret = onu_gtc_alarm_set(ctrl, 1,
			(downstr_gtc_dsstat_1 & GTC_DSSTAT_1_SF) ? 1u : 0u);
		if (ret != ONU_STATUS_OK)
			goto err;
		ploam_ctx->event |= PLOAM_BER_EXPIRED;
		gtc_total_berr_update(ctrl);
	}
	switch (timer_no) {
	case ONU_TIMER_TO1:
		ploam_ctx->event |= PLOAM_TO1_EXPIRED;
		break;
	case ONU_TIMER_TO2:
		ploam_ctx->event |= PLOAM_TO2_EXPIRED;
		break;
	}

	if (timer_no != ONU_TIMER_TO0 && ploam_ctx->event == 0 &&
	    ploam_ctx->ds_ring_cons == ploam_ctx->ds_ring_prod) {
		ret = ONU_STATUS_ERR;
		goto err;
	}

	if ((ret = ploam_fsm(ploam_ctx)) < 0) {
		ret = ONU_STATUS_ERR;
		goto err;
	}

	if (ret & PLOAM_FSM_STATE_CHANGED)
		onu_ploam_state_change(ctrl,
				  ploam_ctx->curr_state,
				  ploam_ctx->previous_state,
				  ploam_ctx->elapsed_msec);

err:
	{
		const uint32_t ack = downstr_gtc_dsistat_1 & ploam_ctx->dsimask;

		gtc_ll_alarm_latch_acked(GTC_ALARM_LATCH_DSISTAT, ack);
		gtc_w32(ack, downstr_gtc_dsistat_1);
	}

	return ret;

}

#ifndef ONU_LIBRARY
enum onu_errorcode onu_device_list_add(struct onu_control *ctrl,
				       struct onu_device *p_dev)
{
	struct onu_device *old;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;

	if (ctrl->p_dev_head == NULL) {
		ctrl->p_dev_head = p_dev;
	} else {
		old = ctrl->p_dev_head;
		while (old->p_next)
			old = old->p_next;

		old->p_next = p_dev;
		p_dev->p_previous = old;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_device_list_delete(struct onu_control *ctrl,
					  struct onu_device *p_dev)
{
	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;

	if (p_dev->p_previous && p_dev->p_next) {
		((struct onu_device *)p_dev->p_previous)->p_next =
							p_dev->p_next;
		((struct onu_device *)p_dev->p_next)->p_previous =
							p_dev->p_previous;
	} else if (p_dev->p_previous && (p_dev->p_next == NULL)) {
		((struct onu_device *)p_dev->p_previous)->p_next = NULL;
	} else if ((p_dev->p_previous == NULL) && p_dev->p_next) {
		((struct onu_device *)p_dev->p_next)->p_previous = NULL;
		ctrl->p_dev_head = p_dev->p_next;
	} else {
		ctrl->p_dev_head = NULL;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);

	return ONU_STATUS_OK;
}
#endif

#ifdef INCLUDE_DEBUG_SUPPORT
enum onu_errorcode onu_debug_level_set(struct onu_device *p_dev,
				       const struct onu_dbg_level *param)
{
	(void)p_dev;

	if (param->level >= 4) {
		ONU_DEBUG_ASSERT751("onu_debug_level_set", 816, "param->level > ONU_DBG_OFF");
		return ONU751_VALUE_RANGE_ERR;
	}

	onu_debug_lvl = param->level;

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_debug_level_get(struct onu_device *p_dev,
				       struct onu_dbg_level *param)
{
	(void)p_dev;

	param->level = onu_debug_lvl;

	return ONU_STATUS_OK;
}
#endif

enum gpe_chip onu_chip_get(void)
{
	uint32_t chipid, config;
	uint16_t ver;

	status_chipid_get(&chipid, &config);

	ver = 0xA00 + ((((config & STATUS_CONFIG_SUBVERS_MASK) >>
			 STATUS_CONFIG_SUBVERS_OFFSET) >> 2) << 8);
	ver |= ((((config & STATUS_CONFIG_SUBVERS_MASK) >>
		  STATUS_CONFIG_SUBVERS_OFFSET) & 3) + 1);
	ver |= (((chipid & STATUS_CHIPID_VERSION_MASK) >>
		 STATUS_CHIPID_VERSION_OFFSET) << 4);

	switch (ver) {
	case 0xA11:
		return GPE_CHIP_A11;
	case 0xA12:
		return GPE_CHIP_A12;
	case 0xA21:
		return GPE_CHIP_A21;
	case 0xA22:
	case 0xA23:
		return GPE_CHIP_A22;
	default:
		return GPE_CHIP_UNKNOWN;
	}
}

static const char * const onu_device_type_str[] = {
	"UNKNOWN",
	"PEB/PEF 98010, FALC ON-D",
	"PEB/PEF 98020, FALC ON-V",
	"PEB/PEF 98030, FALC ON-M",
	"PEB/PEF 98035, FALC ON-S",
	"PEB/PEF 98011, FALC ON-D2",
	"PEB/PEF 98036, FALC ON-SR",
	"PEB/PEF 98021, FALC ON-V2",
	"PEB/PEF 98001, FALC ON-PHY",
};

/* defined in drv_onu_gpe.c; the 4.5.0 tree ships no public header prototype
   (drv_onu_lan.c:net_lan_max_port_get calls it the same way). */
extern enum onu_errorcode gpe_device_capability_get(struct gpe_capability *cap);

const char *onu_device_type_string_get(void)
{
	struct gpe_capability cap;

	if (gpe_device_capability_get(&cap) != ONU_STATUS_OK ||
	    cap.device_type >= ARRAY_SIZE(onu_device_type_str))
		return "UNKNOWN";

	return onu_device_type_str[cap.device_type];
}

enum onu_errorcode onu_version_get(struct onu_device *p_dev,
				   struct onu_version_string *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	int cop_id;
	int cop_major = 0, cop_minor = 0;
	int max_cop_major = 0, max_cop_minor = 0;
	uint32_t chipid, chipid_partnr, chipid_version;
	uint32_t config, config_subvers;

	/* ONU driver */
	strncpy(&param->onu_version[0],
		onu_ver_str,
		sizeof(param->onu_version));
	param->onu_version[sizeof(param->onu_version) - 1] = '\0';

	{
		unsigned int pe_idx;
		unsigned int off = 0;
		uint32_t prev = 0;

		param->fw_version[0] = '\0';

		for (pe_idx = 0; pe_idx < ONU_GPE_NUMBER_OF_PE_MAX; pe_idx++) {
			uint32_t word = ONU_FW_VERSION(ctrl, pe_idx);
			int written;

			if (word == 0)
				continue;
			if (word == prev)
				continue;
			if (off >= 0x30)
				continue;

			written = onu_snprintf(&param->fw_version[off],
					 sizeof(param->fw_version) - off,
					 "%s%u.%u.%u.%u",
					 off != 0 ? ", " : "",
					 ctrl->pe_fw[pe_idx].ver.major,
					 ctrl->pe_fw[pe_idx].ver.minor,
					 ctrl->pe_fw[pe_idx].ver.patch,
					 ctrl->pe_fw[pe_idx].ver.internal);
			prev = word;
			if (written <= 0)
				continue;
			off += (unsigned int) written;
		}
	}

	/* max. COP */
	for (cop_id = 0; cop_id < 6; cop_id++) {
		if (onu_cop_version_get(ctrl, cop_id, NULL,
					&cop_major, &cop_minor))
			return ONU_STATUS_ERR;

		if (cop_major > max_cop_major ||
		    (cop_major == max_cop_major &&
		     cop_minor > max_cop_minor)) {
			max_cop_major = cop_major;
			max_cop_minor = cop_minor;
		}
	}

	onu_snprintf(&param->cop_version[0],
		 sizeof(param->cop_version),
		 "%u.%u", max_cop_major, max_cop_minor);

	strncpy(&param->sce_interface_version[0],
		"9.90.6",
		sizeof(param->sce_interface_version));
	param->sce_interface_version[sizeof(param->sce_interface_version) - 1] =
		'\0';

	/* Chip id */
	status_chipid_get(&chipid, &config);
	if ((chipid & STATUS_CHIPID_CONST1) != STATUS_CHIPID_CONST1) {
		strcpy(param->chip_id, "n\\a");
	} else {
		chipid_partnr = (chipid & STATUS_CHIPID_PARTNR_MASK)
			>> STATUS_CHIPID_PARTNR_OFFSET;
		chipid_version = (chipid & STATUS_CHIPID_VERSION_MASK)
			>> STATUS_CHIPID_VERSION_OFFSET;
		config_subvers = (config & STATUS_CONFIG_SUBVERS_MASK)
			>> STATUS_CONFIG_SUBVERS_OFFSET;

		if (chipid_partnr != 0x01B8) {
			strcpy(param->chip_id, "n\\a");
		} else {
			onu_snprintf(&param->chip_id[0],
				 sizeof(param->chip_id),
				 "%c%d%d",
				 'A' + (config_subvers >> 2),
				 chipid_version, (config_subvers & 3) + 1);
		}
	}

	strncpy(&param->device_type[0], onu_device_type_string_get(),
		sizeof(param->device_type));
	param->device_type[sizeof(param->device_type) - 1] = '\0';

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_device_open(struct onu_control *ctrl,
				   struct onu_device *p_dev)
{
	if (p_dev == NULL)
		return ONU_STATUS_ERR;

	memset(p_dev, 0x00, sizeof(struct onu_device));


#ifndef ONU_LIBRARY
	IFXOS_DrvSelectQueueInit(&p_dev->select_queue);
#endif

	p_dev->ploam_ctx = &ctrl->ploam_ctx;
	p_dev->ctrl = ctrl;
	/*ctrl->cnt_cfg.disable_update = true;*/

#ifndef ONU_LIBRARY
	if (IFXOS_MutexInit(&p_dev->io_buf_lock) != IFX_SUCCESS) {
		ONU_DEBUG_ERR("can't init io_buf_lock mutex");
		return ONU_STATUS_ERR;
	}

	if (onu_device_list_add(ctrl, p_dev) != ONU_STATUS_OK)
		return ONU_STATUS_ERR;
#endif

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_device_close(struct onu_device *p_dev)
{
	if (p_dev == NULL)
		return ONU_STATUS_ERR;

	onu_fifo_delete(&p_dev->nfc_fifo);
#ifndef ONU_LIBRARY
	IFXOS_MutexDelete(&p_dev->io_buf_lock);
	IFXOS_MemFree(p_dev);
#endif
	return ONU_STATUS_OK;
}

enum onu_errorcode onu_reset(struct onu_device *p_dev)
{
	(void)p_dev;

	ONU_DEBUG_MSG("Reset device");

	return ONU_STATUS_ERR;
}

enum onu_errorcode onu_register_set(struct onu_device *p_dev,
				    const struct onu_reg_addr_val *param)
{
	(void)p_dev;

	switch (param->form) {
	case 32:
		reg_w32(param->value,
			(unsigned long *)(KSEG1 | param->address));
		break;

	default:
		return ONU_STATUS_ERR;
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_register_get(struct onu_device *p_dev,
				    const struct onu_reg_addr *param_in,
				    struct onu_reg_val *param_out)
{
	(void)p_dev;

	param_out->form = param_in->form;

	switch (param_in->form) {
	case 32:
		param_out->value =
			reg_r32((unsigned long *)(KSEG1 | param_in->address));
		gtc_ll_latch_note(KSEG1 | param_in->address, param_out->value);
		break;

	default:
		return ONU_STATUS_ERR;
	}

	return ONU_STATUS_OK;
}

#ifndef ONU_LIBRARY
/* add test mode key here*/
/** Handles certain (temporarly) test modes */

enum onu_errorcode onu_test_mode_set(struct onu_device *p_dev,
				     const struct onu_test_mode *param)
{
	struct onu_control *ctrl = (struct onu_control *)p_dev->ctrl;
	enum onu_errorcode ret = ONU_STATUS_ERR;

	if (strstr(param->mode, ONU_TESTMODE_IOCTL_TRACE_KEY)) {
		ctrl->ioctl_trace =
			(param->mode[strlen(ONU_TESTMODE_IOCTL_TRACE_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_RAW_KEY)) {
		raw_mode = (param->mode[strlen(ONU_TESTMODE_RAW_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_OMCI_DOWNLOAD_KEY)) {
		tm_omci_download_enable =
			(param->mode[strlen(ONU_TESTMODE_OMCI_DOWNLOAD_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_OMCI_DELAY_TX_KEY)) {
		tm_omci_delay_tx_enable =
			(param->mode[strlen(ONU_TESTMODE_OMCI_DELAY_TX_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	if (strstr(param->mode, ONU_TESTMODE_IGNORE_PLOAM_RX_LOSS_KEY)) {
		tm_ignore_ploam_rx_loss_enable =
			(param->mode[strlen(ONU_TESTMODE_IGNORE_PLOAM_RX_LOSS_KEY)+1] != '0');
		ret = ONU_STATUS_OK;
	}
	return ret;
}
#endif /* ONU_LIBRARY */

#ifdef INCLUDE_CLI_SUPPORT
enum onu_errorcode onu_cli(struct onu_device *p_dev, char *param)
{
	return onu_cli_command_execute(p_dev, param, ONU_IO_BUF_SIZE);
}
#endif

enum onu_errorcode ploam_ds_insert(struct onu_device *p_dev,
				   const struct ploam_message *msg)
{
	enum onu_errorcode ret = ONU_STATUS_OK;
	struct onu_control *ctrl = p_dev->ctrl;
	struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
	uint8_t ins_slot;
	unsigned long irqf;

	local_irq_save(irqf);
	ins_slot = (uint8_t)((ploam_ctx->ds_ring_prod + 1) & PLOAM_DS_RING_MASK);
	memcpy(&ploam_ctx->ds_ring[ins_slot], msg, 12);
	barrier();
	ploam_ctx->ds_ring_prod = ins_slot;
	local_irq_restore(irqf);

	if (ploam_ctx->curr_state == 1)
		ploam_ctx->event |= PLOAM_GTC_FRAME_SYNC;

	if ((ret = ploam_fsm(ploam_ctx)) < 0) {
		ret = ONU_STATUS_ERR;
	} else {
		if (ret & PLOAM_FSM_STATE_CHANGED) {
			onu_ploam_state_change(ctrl,
					  ploam_ctx->curr_state,
					  ploam_ctx->previous_state,
					  ploam_ctx->elapsed_msec);
		}
	}

	return ret;
}

STATIC bool line_off_set;	/* the switch: true = the line stays down; written on the island */
STATIC bool line_asked;		/* the last FIO_ONU_LINE_ENABLE_SET asked the line up (enable == 1) */

enum onu_errorcode onu_line_enable_set(struct onu_device *p_dev,
				       const struct onu_enable *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	struct ploam_state_data_set fsm;
	static bool once = false;
	uint32_t pe_run_mask[ONU_GPE_NUMBER_OF_PE_MAX] = {
		0x7, 0x77, 0x777, 0x7777, 0x77777, 0x777777
	};

	ctrl->ploam_fsm_enable = param->enable;
	line_asked = param->enable == true;

	if (param->enable == true) {
		if (once == false) {
			once = true;
			onu_timer_start(ONU_TIMER_LAN_PORT_POLL,
					ONU_TIMER_LAN_PORT_POLL_VALUE);
			onu_timer_start(ONU_TIMER_COUNTER,
					ONU_TIMER_COUNTER_VALUE);
			sce_fw_pe_run(pe_run_mask[ctrl->num_pe - 1]);
			if (gpe_sce_process_mode_set(ctrl, SCE_MODE_PACKET)) {
				ONU_DEBUG_ERR(	"FW run error in "
						"sce_process_mode_set!");
			}
			onu_timer_start(ONU_TIMER_STUCK_WD, 
				ONU_TIMER_STUCK_WD_VALUE);
		}
		if (!line_off_set) {
			fsm.state = PLOAM_STATE_O0;
			ploam_state_set(p_dev, &fsm);
			onu_timer_start(ONU_TIMER_TO0, 1);
			onu_irq_enable(ctrl, IRQ_TMU_FLAG |
				       IRQ_GTC_US_FlAG | IRQ_GTC_DS_FLAG | IRQ_LINK_FLAG |
				       IRQ_SCE_FLAG);
			return ONU_STATUS_OK;
		}
		ctrl->ploam_fsm_enable = false;
	}
	onu_irq_enable(ctrl, IRQ_TMU_FLAG | IRQ_LINK_FLAG);
	gtc_tx_control(false, 1);
	onu_timer_stop(ONU_TIMER_TO0);
	onu_timer_stop(ONU_TIMER_TO1);
	onu_timer_stop(ONU_TIMER_TO2);
	fsm.state = PLOAM_STATE_O0;
	ploam_state_set(p_dev, &fsm);
#ifdef ONU_LIBRARY
	/*gtc_downstream_imask_set(0);*/
#endif
	onu_hot_plug_state(0, 0);

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_line_enable_get(struct onu_device *p_dev,
				       struct onu_enable *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	param->enable = line_off_set ? line_asked : ctrl->ploam_fsm_enable;
	return ONU_STATUS_OK;
}

STATIC long line_off_apply(void *arg)
{
	struct onu_control *ctrl = &onu_control[0];
	const struct onu_enable up = { 1 };
	const bool off = *(const bool *)arg;

	if (off == line_off_set)
		return 0;
	line_off_set = off;
	if (!line_asked)
		return 0;
	if (ctrl->p_dev_head) {
		(void)onu_line_enable_set(ctrl->p_dev_head, &up);
	} else if (off) {
		ctrl->ploam_fsm_enable = false;
		onu_irq_enable(ctrl, IRQ_TMU_FLAG | IRQ_LINK_FLAG);
		gtc_tx_control(false, 1);
		onu_timer_stop(ONU_TIMER_TO0);
		onu_timer_stop(ONU_TIMER_TO1);
		onu_timer_stop(ONU_TIMER_TO2);
		ploam_fsm_state_set(&ctrl->ploam_ctx, PLOAM_STATE_O0);
		onu_hot_plug_state(0, 0);
	} else {
		ctrl->ploam_fsm_enable = true;
		ploam_fsm_state_set(&ctrl->ploam_ctx, PLOAM_STATE_O0);
		onu_timer_start(ONU_TIMER_TO0, 1);
		onu_irq_enable(ctrl, IRQ_TMU_FLAG | IRQ_GTC_US_FlAG | IRQ_GTC_DS_FLAG | IRQ_LINK_FLAG | IRQ_SCE_FLAG);
	}
	ONU_DEBUG_MSG("PON line %s (pon_line)", off ? "taken down" : "back on");
	return 0;
}

STATIC int pon_line_set(const char *val, const struct kernel_param *kp)
{
	bool off;

	(void)kp;
	if (sysfs_streq(val, "on"))
		off = false;
	else if (sysfs_streq(val, "off"))
		off = true;
	else
		return -EINVAL;
	return (int)gpon_island_call(line_off_apply, &off, "onu pon_line");
}

STATIC int pon_line_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", line_off_set ? "off" : "on");
}

static const struct kernel_param_ops pon_line_ops = {
	.set = pon_line_set,
	.get = pon_line_get,
};
module_param_cb(pon_line, &pon_line_ops, NULL, 0644);
MODULE_PARM_DESC(pon_line,
	"The PON line: on (default) or off (the module leaves the PON as if the fibre were unplugged: upstream off, PLOAM at O0)");

/*
 * The goodbye: before a restart the OLT is told that the ONU leaves (G.984.3's upstream message Dying_Gasp), and the line goes
 * off. It is the last thing before the reset: the kernel calls onu_goodbye_notify when every program has ended, so the line
 * carries traffic until then, whichever way the restart was asked for.
 *
 * The module parameter dying_gasp decides, and userland writes it: off (the default) restarts as 7.5.1 does, "on" says
 * goodbye at the restart, and "now" says it at once, for a restart that does not come by here (sysrq).
 *
 * The message goes out three times, as the driver sends its other important ones, each with the next upstream slot the OLT
 * gives. When the last has left the transmitter's buffer is known (gtc_ploam_left), so the wait is as long as that takes.
 */
#define ONU_GOODBYE_WAIT_MS	1000	/* and no longer than this */

STATIC bool goodbye_on;

/* 0: on its way; -ENOTCONN: not registered with an OLT, which would not hear it */
STATIC long goodbye_send(void *arg)
{
	struct ploam_context *ploam_ctx = &onu_control[0].ploam_ctx;
	union ploam_up_msg msg;
	int i;

	(void)arg;
	if (ploam_ctx->curr_state != PLOAM_STATE_O5 || ploam_ctx->onu_id > 253)
		return -ENOTCONN;

	memset(&msg, 0, sizeof(msg));
	msg.message.onu_id = ploam_ctx->onu_id;
	msg.message.msg_id = PLOAM_UP_DYING_GASP;
	for (i = 0; i < 3; i++)
		if (gtc_ploam_last_wr(&msg))
			return -EIO;

	return 0;
}

STATIC void onu_goodbye(void)
{
	const ktime_t start = ktime_get();
	bool off = true, left;
	long ret;

	ret = gpon_island_call(goodbye_send, NULL, "onu goodbye");
	if (ret == -ENOTCONN) {
		pr_notice("omci-ng: before the restart: no Dying_Gasp (the ONU was not registered with the OLT)\n");
		return;
	}
	while (!ret && !gtc_ploam_left() && ktime_ms_delta(ktime_get(), start) < ONU_GOODBYE_WAIT_MS)
		usleep_range(500, 1000);
	left = gtc_ploam_left();
	pr_notice("omci-ng: before the restart: Dying_Gasp %s (%lld ms), the PON line off\n",
		  ret ? "not sent, the transmitter's queue is full" : left ? "sent to the OLT" :
		  "given to the transmitter, but the OLT gave it no time to send", ktime_ms_delta(ktime_get(), start));
	gpon_island_call(line_off_apply, &off, "onu goodbye");
}

STATIC int onu_goodbye_notify(struct notifier_block *nb, unsigned long event, void *cmd)
{
	(void)nb;
	(void)event;
	(void)cmd;
	if (goodbye_on)
		onu_goodbye();

	return NOTIFY_DONE;
}

STATIC struct notifier_block onu_goodbye_notifier = {
	.notifier_call = onu_goodbye_notify,
	.priority = 10,		/* before mod_optic's, which gives the laser's supply back to the hardware */
};

void onu_goodbye_init(void)
{
	register_reboot_notifier(&onu_goodbye_notifier);
}

void onu_goodbye_exit(void)
{
	unregister_reboot_notifier(&onu_goodbye_notifier);
}

STATIC int dying_gasp_set(const char *val, const struct kernel_param *kp)
{
	(void)kp;
	if (sysfs_streq(val, "on"))
		goodbye_on = true;
	else if (sysfs_streq(val, "off"))
		goodbye_on = false;
	else if (!sysfs_streq(val, "now"))
		return -EINVAL;
	else if (goodbye_on)
		onu_goodbye();

	return 0;
}

STATIC int dying_gasp_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", goodbye_on ? "on" : "off");
}

static const struct kernel_param_ops dying_gasp_ops = {
	.set = dying_gasp_set,
	.get = dying_gasp_get,
};
module_param_cb(dying_gasp, &dying_gasp_ops, NULL, 0644);
MODULE_PARM_DESC(dying_gasp,
	"Tell the OLT before a restart: off (default) or on; now does it at once (with on: Dying_Gasp, then the line off)");

STATIC void onu_counter_reset(struct onu_control *ctrl)
{
	_onu_lock_get(&ctrl->cnt_lock, "&ctrl->cnt_lock");
	/* switch intervals*/
	ctrl->current_counter = ctrl->current_counter ? 0 : 1;
	onu_lock_release(&ctrl->cnt_lock);

	/* reset all current interval GPE counters*/
	onu_interval_counter_update(ctrl, 0xFFFF, 0, UINT64_MAX, true, false,
				    NULL);
}

enum onu_errorcode onu_counters_reset(struct onu_device *p_dev,
					   const struct onu_cnt_reset *param)
{
	/* reset all interval GPE counters*/
	onu_interval_counter_update(p_dev->ctrl,
				   0xFFFF, 0, UINT64_MAX, param->curr, false,
				   NULL);

	return ONU_STATUS_OK;
}

#define ONU_INTRVL_SUPERVISION_EXT_POLL_TIME	10

enum onu_errorcode onu_sync_time_set(struct onu_device *p_dev,
				     const struct onu_sync_time *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	uint32_t to_cnt = 2 * ONU_TIMER_COUNTER_VALUE/
				ONU_INTRVL_SUPERVISION_EXT_POLL_TIME;

	ctrl->b15_min_supervision = param->interval_enable;
	ctrl->interval_supervision_ext = param->interval_supervision_ext;

	if (param->interval_supervision_ext) {
		ctrl->interval_trigger_ext = true;
		while (ctrl->interval_trigger_ext && --to_cnt)
			IFXOS_MSecSleep(ONU_INTRVL_SUPERVISION_EXT_POLL_TIME);

		if (to_cnt == 0) {
			ONU_DEBUG_ERR("External interval supervision"
				      " not handled!");
			return ONU_STATUS_ERR;
		}
	} else {
		if (ctrl->b15_min_supervision) {
			ctrl->b15_min_second = 0;
			onu_counter_reset(ctrl);
		}
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_counters_cfg_set(struct onu_device *p_dev,
					const struct onu_cnt_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(&ctrl->cnt_cfg, param, sizeof(struct onu_cnt_cfg));

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_counters_cfg_get(struct onu_device *p_dev,
					struct onu_cnt_cfg *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	memcpy(param, &ctrl->cnt_cfg, sizeof(struct onu_cnt_cfg));

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_sync_time_get(struct onu_device *p_dev,
				     struct onu_sync_time *param)
{
	struct onu_control *ctrl = p_dev->ctrl;

	param->interval_enable = ctrl->b15_min_supervision;
	param->interval_supervision_ext = ctrl->interval_supervision_ext;

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_interval_counter_update(	struct onu_control *ctrl,
						const uint16_t index,
						const uint32_t sel,
						const uint64_t rst_mask,
						const bool curr,
						const bool fec_tick,
						void *data)
{
	uint32_t k;
	uint32_t bp_n;
	struct gpe_bridge_port_snapshot bp_snap;

	_onu_lock_get(&ctrl->cnt_lock, "&ctrl->cnt_lock");

	if (index == 0xFFFF) {
		for (k = 0; k < ONU_GPE_MAX_GPIX; k++)
			gpe_gem_cnt_update(ctrl, k, rst_mask, curr, data);

		for (k = 0; k < ONU_GPE_MAX_ETH_UNI; k++)
			lan_cnt_update(ctrl, (uint8_t)k, rst_mask, curr, data);

		gpe_bridge_cnt_update_all(ctrl, rst_mask, curr, data, &bp_snap);

		bp_n = gpe_capability_max_bridge_port_get();
		for (k = 0; k < bp_n; k++)
			gpe_bridge_port_cnt_update_snap(ctrl, k, rst_mask, curr, data,
							&bp_snap);

		gtc_counter_update(ctrl, rst_mask, curr, fec_tick, data);

		psm_counter_update(ctrl, (uint32_t)rst_mask, curr, data);
	} else {
		switch (sel) {
		case GEM_COUNTER:
			gpe_gem_cnt_update(ctrl, index, rst_mask, curr, data);
			break;
		case LAN_COUNTER:
			lan_cnt_update(ctrl, (uint8_t)index, rst_mask, curr, data);
			break;
		case BRIDGE_COUNTER:
			gpe_bridge_cnt_update(ctrl, index, rst_mask, curr, data);
			break;
		case GTC_COUNTER:
			gtc_counter_update(ctrl, rst_mask, curr, fec_tick, data);
			break;
		case BRIDGE_PORT_COUNTER:
			gpe_bridge_port_cnt_update(ctrl, index, rst_mask, curr, data);
			break;
		case PSM_COUNTER:
			psm_counter_update(ctrl, (uint32_t)rst_mask, curr, data);
			break;
		default:
			break;
		}
	}

	onu_lock_release(&ctrl->cnt_lock);

	return ONU_STATUS_OK;
}

static enum onu_errorcode onu_counter_update(struct onu_control *ctrl)
{
	/* GPE counters update*/
	onu_interval_counter_update(ctrl, 0xFFFF, 0, 0, true, true, NULL);

	if (!ctrl->interval_supervision_ext)
		ctrl->b15_min_second++;

	if (ctrl->b15_min_second == 900 || ctrl->interval_trigger_ext) {
		ONU_DEBUG_MSG("counter interval expired");

		ctrl->b15_min_second = 0;
		if (ctrl->b15_min_supervision) {
			onu_counter_reset(ctrl);
		}
		ctrl->interval_trigger_ext = false;

		event_add(ctrl, ONU_EVENT_15MIN_INTERVAL_END, NULL, 0);
	}

	/**
	\todo make counters poll time adjustments if required*/
	return ONU_STATUS_OK;
}

/*
    General counter handling:
    All hardware counters roll over if they reach the maximum count value. When
    reading the counter registers, the current value is checked with the most
    recent value and the difference is added to the logical counter.

    If the difference is positive, the increment is
    nIncrement = nHW_Counter - nHW_CounterKeep.

    If the difference is negative, the counter has wrapped around and the
    increment is nIncrement = nCounterSize - nHW_CounterKeep + nHW_Counter.
*/

int onu_counter_value_update(uint64_t *const dest, const uint64_t threshold,
			     uint64_t *const tca, uint64_t *const shadow,
			     const uint64_t cnt)
{
	int ret = 0;
	uint64_t max_val;

	if (cnt == *shadow)
		return ret;

	if (cnt > *shadow) {
		*dest += (cnt - *shadow);
	} else {
		if (*shadow <= (uint64_t)UINT16_MAX)
			max_val = (uint64_t)UINT16_MAX;
		else if (*shadow <= (uint64_t)0xFFFFFFUL)
			max_val = (uint64_t)0xFFFFFFUL;
		else if (*shadow <= (uint64_t)UINT32_MAX)
			max_val = (uint64_t)UINT32_MAX;
		else
			max_val = (uint64_t)UINT64_MAX;

		*dest += (max_val - *shadow + cnt);
	}

	*shadow = cnt;

	if (tca == NULL)
		return ret;

	if ((*dest >= threshold) && (*tca == 0)) {
		*tca = *dest;
		ret = 1;
	}

	return ret;
}

_Static_assert(sizeof(struct lan_link_status) == 12,
	       "onu_lan_status_update compares the vendor's 12-byte status block");

enum onu_errorcode onu_lan_status_update(struct onu_control *ctrl, const uint8_t port)
{
	struct lan_link_status prev;
	struct onu_link_state link_state;
	uint32_t up;

	if (port >= ONU_GPE_MAX_ETH_UNI)
		return ONU751_VALUE_RANGE_ERR;

	if (!ctrl->lan_port_sts_fct[port])
		return ONU_STATUS_OK;

	prev = ctrl->lan_link_status[port];

	if (!ctrl->lan_port_en_status[port]) {
		ctrl->lan_link_status[port].up = 0;
		up = 0;
	} else {
		if (ctrl->lan_port_sts_fct[port](ctrl, port) != ONU_STATUS_OK)
			return ONU_STATUS_OK;
		up = ctrl->lan_link_status[port].up;
	}

	if (prev.up != up)
		(void)onu_net_status_uni(port, up != 0);

	if (memcmp(&prev, &ctrl->lan_link_status[port], sizeof(prev)) == 0)
		return ONU_STATUS_OK;

	link_state.port = port;
	link_state.old = prev.up;
	link_state.new = ctrl->lan_link_status[port].up;
	link_state.speed  = (uint32_t)ctrl->lan_link_status[port].speed;
	link_state.duplex = (uint32_t)ctrl->lan_link_status[port].duplex;
	event_add(ctrl, ONU_EVENT_LINK_STATE_CHANGE, &link_state, sizeof(link_state));

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_timer_exec(struct onu_control *ctrl, ulong_t timer_no)
{
	if (timer_no <= ONU_TIMER_TO2) {
		struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
		gtc_downstream_imask_set(ploam_ctx->dsimask & GTC_DSIMASK_1_RXDAT);
		onu_gtc_ds_handle(ctrl, timer_no);
		gtc_downstream_imask_set(ploam_ctx->dsimask);
	} else if (timer_no == ONU_TIMER_COUNTER) {
		struct ploam_context *ploam_ctx = &ctrl->ploam_ctx;
		ploam_start_offset_tick(ctrl);
		ploam_ctx->bwm_early_prev = ploam_ctx->bwm_early_cur;
		ploam_ctx->bwm_late_prev = ploam_ctx->bwm_late_cur;
		ploam_ctx->bwm_early_cur = 0;
		ploam_ctx->bwm_late_cur = 0;

		lan_synce_timer_tick(ctrl);

		if (ploam_ctx->ds_pee) {
			bool status_change = false;

			if (ploam_ctx->ds_count_pee == 0)
				status_change = true;

			ploam_ctx->ds_count_pee++;
			if (ploam_ctx->ds_count_pee > 3) {
				ploam_ctx->ds_pee = false;
				status_change = true;
			}
			if (status_change) {
				struct gtc_status param;
				gtc_ll_status_get(&param);
				/* Physical Equipment Error (PEE) received from
				   OLT through PLOAMd */
				param.ds_physical_equipment_error =
				    ploam_ctx->ds_pee;
				event_add(ctrl, ONU_EVENT_GTC_STATUS_CHANGE,
					  &param, sizeof(param));
			}
		}

		if (!ctrl->cnt_cfg.disable_update)
			onu_counter_update(ctrl);

		gtc_o1_watchdog_tick(ctrl);

		onu_timer_start(ONU_TIMER_COUNTER, ONU_TIMER_COUNTER_VALUE);
	} else if (timer_no == ONU_TIMER_LAN_PORT_POLL) {
		const int look = lan_poll_look_port(ctrl);
		uint8_t port;

		if (look >= 0) {
			_onu_lock_get(&ctrl->lan_lock[look], "&ctrl->lan_port[i].lock");
			lan_poll_look_mark(true);
			(void)onu_lan_status_update(ctrl, (uint8_t)look);
			lan_poll_look_mark(false);
			onu_lock_release(&ctrl->lan_lock[look]);
		} else if (look == LAN_POLL_REGULAR) {
			for (port = 0; port < ONU_GPE_MAX_ETH_UNI; port++) {
				_onu_lock_get(&ctrl->lan_lock[port], "&ctrl->lan_port[i].lock");
				if (onu_lan_status_update(ctrl, port) < ONU_STATUS_OK)
					ONU_DEBUG_WRN("LAN[%u] status update failed!", port);
				onu_lock_release(&ctrl->lan_lock[port]);
			}
		}

		onu_timer_start(ONU_TIMER_LAN_PORT_POLL, lan_poll_next_ms());	/* 7.5.1: ONU_TIMER_LAN_PORT_POLL_VALUE */
	} else if (timer_no == ONU_TIMER_AGING_TRIG) {
		if (gpe_aging_trigger_set(ctrl) != ONU_STATUS_OK)
			ONU_DEBUG_WRN("GPE Aging Trigger failed!");

		if (ctrl->gpe_aging_trigger.ttrig)
			onu_timer_start(ONU_TIMER_AGING_TRIG,
					ctrl->gpe_aging_trigger.ttrig);
	} else if (timer_no == ONU_TIMER_STUCK_WD) {
		if (lan_traffic_watchdog (ctrl) != ONU_STATUS_OK) {
			/* event_add(ctrl, ONU_EVENT_GTC_STATUS_CHANGE,
					  &param, sizeof(param));*/
		}
		onu_timer_start(ONU_TIMER_STUCK_WD, ONU_TIMER_STUCK_WD_VALUE);
	} else if (timer_no == ONU_TIMER_PSM) {
		(void)psm_on_timer(ctrl);
	}

	return ONU_STATUS_OK;
}

enum onu_errorcode onu_event_enable_set(struct onu_device *p_dev,
					const struct onu_event_mask *param)
{
	struct onu_control *ctrl = p_dev->ctrl;
	enum onu_errorcode ret = ONU_STATUS_OK;
	uint32_t mask, size;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return ONU_STATUS_ERR;

	if (p_dev->nfc_fifo.buf != NULL)
		onu_fifo_delete(&p_dev->nfc_fifo);

	mask = param->val;
	if (mask == 0)
		goto out;

	size = (mask & 0x1000)     ? 0x4000 :
	       (mask & 0x0010)     ? 0x2000 :
	       (mask & 0x8000)     ? 0x1000 :
	       (mask & (1u << 19)) ? 0x80   : 0x200;

	p_dev->omci_mt_enable = -1;

	ret = onu_fifo_init(&p_dev->nfc_fifo, "device", size);
	if (ret != ONU_STATUS_OK) {
		ret = ONU_STATUS_ERR;
		goto out;
	}

	p_dev->nfc_fifo.mask = mask;
out:
	IFXOS_MutexRelease(&ctrl->list_lock);
	return ret;
}

enum onu_errorcode onu_event_enable_get(struct onu_device *p_dev,
					struct onu_event_mask *param)
{
	param->val = p_dev->nfc_fifo.mask;
	return ONU_STATUS_OK;
}

enum onu_errorcode onu_locked_memcpy(	onu_sema_t *lock,
					void *to, const void *from,
					size_t sz_byte)
{
	/* the coarse counter semaphore, so these copies actually exclude against
	   onu_interval_counter_update() and the PSM counter ioctls. */
	_onu_lock_get(lock, "&ctrl->cnt_lock");
	memcpy(to, from, sz_byte);
	onu_lock_release(lock);

	return ONU_STATUS_OK;
}

/**
  Return the module initialization status set after all low level
  modules are enabled.

  \remarks only working for one device as this is a global function
*/
bool onu_is_initialized(void)
{
	return onu_control[0].init;
}

static void event_trace_clone(struct onu_control *ctrl,
			      const unsigned long event_id,
			      const void *data,
			      const size_t data_size)
{
#ifndef ONU_LIBRARY
	struct onu_device *p_dev;

	if (IFXOS_MutexGet(&ctrl->list_lock) != IFX_SUCCESS)
		return;

	p_dev = ctrl->p_dev_head;

	while (p_dev) {
		if (p_dev->nfc_fifo.mask & (1 << event_id)) {
			if (onu_fifo_write(&p_dev->nfc_fifo,
					   event_id,
					   data, data_size) == ONU_STATUS_OK) {
				IFXOS_DrvSelectQueueWakeUp(
					&p_dev->select_queue,
					IFXOS_DRV_SEL_WAKEUP_TYPE_RD);
			} else {
				ONU_DEBUG_ERR("FIFO[%s] overflow, count=%d, lost=%u",
					      p_dev->nfc_fifo.name,
					      IFX_Var_Fifo_getCount(&p_dev->nfc_fifo.data),
					      p_dev->nfc_fifo.lost);
			}
		}
		p_dev = p_dev->p_next;
	}

	IFXOS_MutexRelease(&ctrl->list_lock);
#endif /* ONU_LIBRARY */
}

enum onu_errorcode event_add(struct onu_control *ctrl,
			     const unsigned long event_id,
			     const void *data,
			     const size_t data_size)
{
	enum onu_errorcode ret;
	static const char *event_name[] = {
		"ONU_EVENT_HARDWARE",
		"ONU_EVENT_PLOAM_DS",
		"ONU_EVENT_PLOAM_US",
		"ONU_EVENT_STATE_CHANGE",
		"ONU_EVENT_OMCI_RECEIVE",
		"ONU_EVENT_GTC_TCA",
		"ONU_EVENT_GPE_TCA",
		"ONU_EVENT_LAN_TCA",
		"ONU_EVENT_GTC_STATUS_CHANGE",
		"ONU_EVENT_SCE_BP_REACHED",
		"ONU_EVENT_BWMAP_TRACE",
		"ONU_EVENT_OMCI_SENT",
		"ONU_EVENT_IOCTL_TRACE",
		"ONU_EVENT_LINK_STATE_CHANGE",
		"ONU_EVENT_15MIN_INTERVAL_END",
		"ONU_EVENT_EXCEPTION_PACKET",
		"ONU_EVENT_BRIDGE_TCA",
		"ONU_EVENT_BRIDGE_PORT_TCA",
		"ONU_EVENT_ALARM",
		"ONU_EVENT_TOD",
		"ONU_EVENT_LAN_PORT_INIT",
		"ONU_EVENT_LOOP_DETECT"
	};

	if (event_id == ONU_EVENT_IOCTL_TRACE) {
		event_trace_clone(ctrl, event_id, data, data_size);
		return ONU_STATUS_OK;
	}

	ret = onu_fifo_write(&ctrl->nfc_fifo,
			     event_id,
			     data,
			     data_size);

	if (ret)
		ONU_DEBUG_ERR("FIFO[%s] overflow (%lu - %s) %d",
			      ctrl->nfc_fifo.name,
			      event_id,
			      event_id < ARRAY_SIZE(event_name) ?
			      event_name[event_id] : "?",
			      IFX_Var_Fifo_getCount(&ctrl->nfc_fifo.data));

	event_queue_wakeup(ctrl);

	return ret;
}

uint32_t onu_round_div(const uint32_t x, const uint32_t y)
{
	uint64_t z;

	z = (uint64_t)2*x + y;
	do_div(z, 2 * y);

	return (uint32_t)z;
}

int64_t onu_i64div(int64_t num, uint32_t den)
{
	int neg = (num < 0);
	uint64_t n = neg ? (uint64_t)0 - (uint64_t)num : (uint64_t)num;

	do_div(n, den);

	return neg ? (int64_t)((uint64_t)0 - n) : (int64_t)n;
}

uint32_t onu_bit_rev(uint32_t x)
{
	x = ((x & 0x55555555) << 1) | ((x >> 1) & 0x55555555);
	x = ((x & 0x33333333) << 2) | ((x >> 2) & 0x33333333);
	x = ((x & 0x0f0f0f0f) << 4) | ((x >> 4) & 0x0f0f0f0f);
	x = (x << 24) | ((x & 0xff00) << 8) | ((x >> 8) & 0xff00) | (x >> 24);
	return x;
}

/*! @} */

/*! @} */
