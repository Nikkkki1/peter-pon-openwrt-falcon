/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/**
   \file drv_optic_tx.c
   \remarks TX module.
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_tx.h"
#include "drv_optic_ll_tx.h"


/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_TX_INTERNAL Common TX Interface - Internal
   @{
*/

enum optic_errorcode optic_tx_init ( const enum optic_manage_mode mode,
				     const uint32_t pi_control,
				     const int16_t delay_tx_enable,
				     const bool bias_polarity,
				     const bool mod_polarity)
{
	enum optic_errorcode ret;

	/* set data to 0, set flip bit, init polarity */
	ret = optic_ll_tx_path_init (mode, !bias_polarity, !mod_polarity);

	/* PI CTRL set */
	optic_ll_tx_pi_set (pi_control);

	if (mode == OPTIC_OMU)
		optic_ll_tx_fifo_set (delay_tx_enable, 0x10, 0x800);
	else
		optic_ll_tx_fifo_set (delay_tx_enable, 0, 0x800);
	optic_ll_tx_delay_set (OPTIC_TX_DATA_DELAY, OPTIC_TX_INTRINSIC_DELAY);
	optic_ll_tx_powersave_set (OPTIC_DISABLE);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_TX == ACTIVE))
	optic_ll_tx_dump ();
#endif

	return ret;
}


enum optic_errorcode optic_tx_status_get ( uint8_t *p_status )
{
	struct optic_control *p_ctrl = (struct optic_control *) &optic_ctrl[0];
	struct optic_device *p_dev = p_ctrl->p_dev_head;
	struct optic_bosa_tx_status status;
	enum optic_errorcode ret;

	if (p_status == NULL)
		return OPTIC_STATUS_ERR_NULL;

	if (p_dev == NULL)
		return OPTIC_STATUS_ERR_NULL;

	ret = bosa_tx_status_get ( p_dev, &status );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*p_status = (status.tx_enable != false) ? 1 : 0;

	return OPTIC_STATUS_OK;
}

/*! @} */

/*! @} */
