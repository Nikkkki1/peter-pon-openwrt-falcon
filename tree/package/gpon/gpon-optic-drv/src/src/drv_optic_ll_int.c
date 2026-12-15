/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/** \file
   Device Driver, PMA INT Module - Implementation
*/

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \defgroup OPTIC_INT_INTERNAL Interrupt Module - Internal
   @{
*/
#include "drv_optic_api.h"
#include "drv_optic_register.h"
#include "drv_optic_ll_int.h"
#include "drv_optic_ll_gpio.h"
#include "drv_optic_ll_mm.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_pll.h"

#include "drv_optic_reg_pma_int200.h"
#include "drv_optic_reg_pma_inttx.h"
#include "drv_optic_reg_pma_intrx.h"
#include "drv_optic_reg_pma.h"

#if defined(LINUX) && !defined(OPTIC_SIMULATION)
DEFINE_SPINLOCK(irq_lock);
#endif


static enum optic_errorcode optic_ll_int_reset ( struct optic_interrupts *irq )
{
	irq->signal_overload = false;
	irq->signal_valid = false;
	irq->signal_lost = false;

	irq->rx_lock_lost = false;

	irq->tx_overcurrent = false;
	irq->tx_p0_interburst_alarm = false;
	irq->tx_p0_intraburst_alarm = false;
	/*
	irq->tx_p1_interburst_alarm = false;
	irq->tx_p1_intraburst_alarm = false;
	*/
	irq->tx_bias_limit = false;
	irq->tx_mod_limit = false;

	irq->temp_alarm_yellow = false;
	irq->temp_alarm_red = false;

	irq->rx_threshold_high = false;
	irq->rx_threshold_low = false;
	irq->tx_threshold_high = false;
	irq->tx_threshold_low = false;

	return OPTIC_STATUS_OK;
}

struct optic_alarm_announce {
	/** offsetof() into struct optic_interrupts — the bool this bit lives in on our side */
	unsigned int member_off;
	/** the alarm code 7.5.1 announces for it */
	uint32_t code;
	unsigned int bit;
};

#define OPTIC_ALARM_ROW(m, c, b) \
	{ (unsigned int) offsetof(struct optic_interrupts, m), (c), (b) }

static const struct optic_alarm_announce optic_alarm_table[] = {
	OPTIC_ALARM_ROW(temp_alarm_yellow,      5, 14),
	OPTIC_ALARM_ROW(temp_alarm_red,         6, 13),
	OPTIC_ALARM_ROW(signal_lost,           12, 29),
	OPTIC_ALARM_ROW(rx_threshold_high,     10, 26),
	OPTIC_ALARM_ROW(rx_threshold_low,      11, 25),
	OPTIC_ALARM_ROW(tx_threshold_high,      8, 24),
	OPTIC_ALARM_ROW(tx_threshold_low,       9, 23),
	OPTIC_ALARM_ROW(tx_bias_limit,          7, 16),
	OPTIC_ALARM_ROW(tx_p0_interburst_alarm, 3, 22),
	OPTIC_ALARM_ROW(tx_p0_intraburst_alarm, 1, 20),
};

enum optic_errorcode optic_alarm_state_reset ( struct optic_control *p_ctrl )
{
	enum optic_errorcode ret;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(optic_alarm_table); i++) {
		const bool *flag = (const bool *) ((const char *)
				&(p_ctrl->state.interrupts)
				+ optic_alarm_table[i].member_off);

		if (*flag == false)
			continue;

		ret = optic_alarm ( p_ctrl, optic_alarm_table[i].code, 0 );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("alarm %d reset failed, ret=%d",
					optic_alarm_table[i].code, ret);
			return ret;		/* the clear is SKIPPED — see the header */
		}
	}

	return optic_ll_int_reset ( &(p_ctrl->state.interrupts) );
}

enum optic_errorcode optic_ll_int_all_set ( const enum optic_activation mode )
{
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	unsigned long flags;
#endif
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_lock_irqsave(&irq_lock, flags);
#endif

	switch (mode) {
	case OPTIC_ENABLE:
		pma_intrx_w32 ( OPTIC_INTRX_SET , irnen);
		/* rogue interrupts are separately set */
		pma_inttx_w32 (PMA_INTTX_IRNCR_MODL | PMA_INTTX_IRNCR_BIASL |
			PMA_INTTX_IRNICR_OV, irnen);
		break;
	case OPTIC_DISABLE:
		pma_intrx_w32 ( OPTIC_INTRX_RESET , irnen);
		pma_inttx_w32 ( OPTIC_INTTX_RESET , irnen);
		break;
	default:
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
		spin_unlock_irqrestore(&irq_lock, flags);
#endif
		return OPTIC_STATUS_POOR;
	}

#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_unlock_irqrestore(&irq_lock, flags);
#endif
	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_int_omu_handle ( const enum optic_irq_type type,
					       const uint8_t signal_detect_port,
					       struct optic_interrupts *irq )
{
	switch (type) {
	case OPTIC_IRQ_TYPE_GPIO_SD:
		if (optic_gpio_get ( signal_detect_port )) {
			irq->signal_valid = true;
			irq->signal_lost = false;

			optic_ll_rx_cdr_bpd ( OPTIC_ENABLE );
			OPTIC_DEBUG_WRN("IRQ gpio: Signal Detect");
		} else {
			irq->signal_valid = false;
			irq->signal_lost = true;
			irq->rx_lock_lost = true;

			optic_ll_rx_cdr_bpd ( OPTIC_DISABLE );
			OPTIC_DEBUG_WRN("IRQ gpio: Loss Of Signal");
		}

		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}


enum optic_errorcode optic_ll_int_omu_get ( const bool signal_detect_avail,
					    struct optic_interrupts *irq,
					    uint32_t *loss_of_signal,
					    uint32_t *loss_of_lock )
{
	enum optic_errorcode ret;

	if ((loss_of_signal == NULL) || (loss_of_lock == NULL))
		return OPTIC_STATUS_ERR;

	if (signal_detect_avail == false) {
		*loss_of_signal = true;
		*loss_of_lock = true;
		return OPTIC_STATUS_OK;
	}

	*loss_of_signal = irq->signal_lost;

	/* get LOL status */
	if (irq->signal_valid == true) {
		ret = optic_ll_rx_lol_get ( &(irq->rx_lock_lost) );
		if (ret != OPTIC_STATUS_OK)
			return ret;

		*loss_of_lock = irq->rx_lock_lost;
	} else {
		*loss_of_lock = true;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_int_bosa_handle ( const enum optic_irq_type type,
					        const uint16_t thresh_cw_los,
					        const uint16_t thresh_cw_ovl,
					        struct optic_interrupts *irq )
{
	uint32_t reg, mask;

	switch (type) {
	case OPTIC_IRQ_TYPE_INTRX:
		reg = pma_intrx_r32 ( irncr );
		if (reg & PMA_INTRX_IRNCR_LOL) {
			pma_intrx_w32_mask ( PMA_INTRX_IRNCR_LOL, 0, irnen);

			irq->rx_lock_lost = true;

			OPTIC_DEBUG_WRN("IRQ INTRX: Loss Of Lock");
		}
		pma_intrx_w32 ( reg, irncr );
		if (reg & PMA_INTRX_IRNCR_LOL)
			optic_rx_event_note ( OPTIC_RXEV_INTRX_LOL, (int32_t)reg, 0, 0, 0 );
		break;
	case OPTIC_IRQ_TYPE_INTTX:
		reg = pma_inttx_r32 ( irncr );
		mask = 0;
		if (reg & PMA_INTTX_IRNCR_OV) {
			mask |= PMA_INTTX_IRNCR_OV;

			irq->tx_overcurrent = true;

			OPTIC_DEBUG_WRN("IRQ INTTX: Overcurrent");
		}
#if 0
		/* disabled for further investigation */
		if (reg & PMA_INTTX_IRNCR_BP1IBA) {
			mask |= PMA_INTTX_IRNCR_BP1IBA;

			irq->tx_p1_interburst_alarm = true;

			OPTIC_DEBUG_WRN("IRQ INTTX: P1 Interburst Alarm");
		}
		if (reg & PMA_INTTX_IRNCR_BP1BA) {
			mask |= PMA_INTTX_IRNCR_BP1BA;

			irq->tx_p1_intraburst_alarm = true;

			OPTIC_DEBUG_WRN("IRQ INTTX: P1 Intraburst Alarm");
		}
#endif
		if (reg & PMA_INTTX_IRNCR_BP0IBA) {
			mask |= PMA_INTTX_IRNCR_BP0IBA;
			irq->tx_p0_interburst_alarm = true;

			optic_ll_pll_rogue();
			OPTIC_DEBUG_ERR("P0 Interburst Alarm -> TX Disabled");
		}
		if (reg & PMA_INTTX_IRNCR_BP0BA) {
			mask |= PMA_INTTX_IRNCR_BP0BA;
			irq->tx_p0_intraburst_alarm = true;

			optic_ll_pll_module_set (OPTIC_PLL_TX, OPTIC_DISABLE);
			OPTIC_DEBUG_ERR("P0 Intraburst Alarm -> TX Disabled");
		}
		if (reg & PMA_INTTX_IRNCR_BIASL) {
			mask |= PMA_INTTX_IRNCR_BIASL;

			irq->tx_bias_limit = true;

		}
		if (reg & PMA_INTTX_IRNCR_MODL) {
			mask |= PMA_INTTX_IRNCR_MODL;

			irq->tx_mod_limit = true;

			/* SILENT, like 7.5.1 -- see the BIASL block above. */
		}

		pma_inttx_w32_mask (mask, 0, irnen);
		pma_inttx_w32 ( reg, irncr );
		break;
	default:
		return OPTIC_STATUS_POOR;
	}

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_ll_int_lol_recheck ( struct optic_interrupts *irq )
{
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	unsigned long flags;
#endif
	uint32_t reg;

#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_lock_irqsave(&irq_lock, flags);
#endif
	reg = pma_intrx_r32 ( irncr );
	if (reg & PMA_INTRX_IRNCR_LOL) {
		pma_intrx_w32 ( PMA_INTRX_IRNCR_LOL, irncr );
		irq->rx_lock_lost = true;
	} else {
		irq->rx_lock_lost = false;
		pma_intrx_w32_mask ( PMA_INTRX_IRNCR_LOL, PMA_INTRX_IRNCR_LOL, irnen );
	}
#if defined(LINUX) && !defined(OPTIC_SIMULATION)
	spin_unlock_irqrestore(&irq_lock, flags);
#endif
	if (reg & PMA_INTRX_IRNCR_LOL)
		optic_rx_event_note ( OPTIC_RXEV_LOL_RECHECK, (int32_t)reg, 0, 0, 0 );
	return OPTIC_STATUS_OK;
}





/*! @} */
/*! @} */
