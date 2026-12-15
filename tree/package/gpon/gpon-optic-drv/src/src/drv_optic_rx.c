/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/**
   \file drv_optic_rx.c
   \remarks RX module.
*/

#include "drv_optic_api.h"
#include "drv_optic_common.h"
#include "drv_optic_rx.h"
#include "drv_optic_ll_rx.h"
#include "drv_optic_ll_tx.h"		/* optic_ll_tx_path_bert_get */
#include "drv_optic_ll_sys_gpon.h"	/* optic_ll_sys_gpon_gtc_rx_reset */


/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_RX_INTERNAL Common RX Interface - Internal
   @{
*/

enum optic_errorcode optic_rx_init ( const enum optic_manage_mode mode,
				     const bool dead_zone_elimination,
				     const uint8_t threshold_lol_clear,
				     const uint8_t threshold_lol_set,
				     const bool rx_polarity_regular,
				     int32_t *p_rx_offset )
{
	enum optic_errorcode ret = OPTIC_STATUS_OK;
	enum optic_rx_type rx_mode;
	uint32_t temp;
	bool invert;

	if (p_rx_offset == NULL)
		return OPTIC_STATUS_ERR;

	switch (mode) {
	case OPTIC_OMU:
		ret = optic_ll_rx_cdr_init ( false, dead_zone_elimination );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_cdr_init: %d",
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}

		if (rx_polarity_regular == true)
			invert = false;
		else
			invert = true;

		rx_mode = OPTIC_RX_DATA_HIGH;
		break;
	case OPTIC_BOSA:
		ret = optic_ll_rx_cdr_init ( true, dead_zone_elimination );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_cdr_init: %d",
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}

		if (rx_polarity_regular == true)
			invert = true;
		else
			invert = false;

		rx_mode = OPTIC_RX_DATA_LOW;
		break;

	default:
		return OPTIC_STATUS_POOR;
	}

	/* thresholds */
	ret = optic_ll_rx_lolalarm_thresh_set ( threshold_lol_clear,
						threshold_lol_set );
	if (ret != OPTIC_STATUS_OK) {
		OPTIC_DEBUG_ERR("optic_ll_rx_lolalarm_thresh_set: %d",
				ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_DATA_LOW, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_DATA_HIGH, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_EDGE_FALL, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_EDGE_RISE, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_MONITOR, true, invert );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	ret = optic_ll_rx_flipinvert_set ( OPTIC_RX_XTALK, false, false );
	if (ret != OPTIC_STATUS_OK)
		return OPTIC_STATUS_INIT_FAIL;

	temp = abs (*p_rx_offset);

	ret = optic_ll_rx_dac_set ( OPTIC_RX_DATA_LOW,
				    (*p_rx_offset >= 0) ? true : false,
				    temp & 0xFF, 0 );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_dac_set: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_ll_rx_dac_set ( OPTIC_RX_DATA_HIGH, true, 0, 0 );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_dac_set: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	ret = optic_ll_rx_dac_sel ( OPTIC_RX_DATA_LOW );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_dac_sel: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	/* enable to GTC */
	ret = optic_ll_rx_afectrl_config ( OPTIC_RX_AFECTRL_RTERM,
					   OPTIC_RX_AFECTRL_EMP );
	if (ret != OPTIC_STATUS_OK) {
	 	OPTIC_DEBUG_ERR("optic_ll_rx_afectrl_config: %d", ret);
		return OPTIC_STATUS_INIT_FAIL;
	}

	if ((mode == OPTIC_BOSA) && (*p_rx_offset == 0)) {
		/* AFE enable is part of rx offset correction */
		ret = optic_ll_rx_offset_cancel ( rx_mode, p_rx_offset );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_offset_cancel: %d",
					 ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
	} else {
		ret = optic_ll_rx_afectrl_set ( OPTIC_ENABLE, false );
		if (ret != OPTIC_STATUS_OK) {
			OPTIC_DEBUG_ERR("optic_ll_rx_afectrl_set: %d",
					ret);
			return OPTIC_STATUS_INIT_FAIL;
		}
	}

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_RX == ACTIVE))
	optic_ll_rx_dump ();
#endif

	return ret;
}


enum optic_errorcode optic_rx_enable ( const uint32_t enable )
{
	struct optic_control *p_ctrl = (struct optic_control *) &optic_ctrl[0];
	struct optic_device *p_dev = p_ctrl->p_dev_head;

	if (enable)
		return bosa_rx_enable ( p_dev );

	return bosa_rx_disable ( p_dev );
}

enum optic_errorcode optic_rx_status_get ( uint8_t *p_status )
{
	struct optic_control *p_ctrl = (struct optic_control *) &optic_ctrl[0];
	struct optic_device *p_dev = p_ctrl->p_dev_head;
	struct optic_bosa_rx_status status;
	enum optic_errorcode ret;

	if (p_status == NULL)
		return OPTIC_STATUS_ERR_NULL;

	if (p_dev == NULL)
		return OPTIC_STATUS_ERR_NULL;

	ret = bosa_rx_status_get ( p_dev, &status );
	if (ret != OPTIC_STATUS_OK)
		return ret;

	*p_status = (status.rx_enable != false) ? 1 : 0;

	return OPTIC_STATUS_OK;
}

enum optic_errorcode optic_rx_pma_rx_data_reset ( void )
{
	bool bert_active = false;

	optic_ll_tx_path_bert_get ( &bert_active );
	if (bert_active == true)
		return OPTIC_STATUS_OK;

	optic_ll_rx_afectrl_set ( OPTIC_DISABLE, false );
	optic_ll_sys_gpon_gtc_rx_reset ();
	optic_ll_rx_afectrl_set ( OPTIC_ENABLE, false );

	return OPTIC_STATUS_OK;
}


/*! @} */

/*! @} */
