/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_bosa.h
*/
#ifndef _drv_optic_bosa_h
#define _drv_optic_bosa_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_BOSA_INTERNAL BOSA Module - Internal
   @{
*/


enum optic_errorcode optic_bosa_init ( struct optic_control *p_ctrl );
/* the body behind bosa_tx_enable, as in the vendor's 7.5.1 driver — see drv_optic_bosa.c for the
   TX_DISABLE interlock and its field mapping. */
enum optic_errorcode optic_bosa_tx_enable ( struct optic_control *p_ctrl );
enum optic_errorcode optic_bosa_tx_disable ( struct optic_control *p_ctrl );
void bosa_openloop_ctrl ( struct optic_control *p_ctrl );
void bosa_singleloop_ctrl ( struct optic_control *p_ctrl );
void bosa_dualloop_ctrl ( struct optic_control *p_ctrl );
enum optic_errorcode optic_event_tx_disable ( struct optic_control *p_ctrl,
                                              const uint32_t pin_level );
/** read the temperature-corrected laser threshold current / slope efficiency
    (7.5.1 optic_bosa_ith_se_get). Both out-pointers are optional. */
void optic_bosa_ith_se_get ( struct optic_control *p_ctrl,
			     uint16_t *ith,
			     uint16_t *se );
enum optic_errorcode optic_powerlevel_set ( const uint8_t powerlevel );
enum optic_errorcode optic_powerlevel_get ( uint8_t *powerlevel );
enum optic_errorcode optic_bosa_powerlevel_set ( struct optic_control *p_ctrl,
                                                 const enum optic_powerlevel
                                                 powerlevel );
enum optic_errorcode optic_bosa_powerlevel_get ( struct optic_control *p_ctrl,
                                                 enum optic_powerlevel
                                                 *powerlevel );


/*! @} */

/*! @} */

EXTERN_C_END

enum optic_errorcode bosa_avg_current_limit ( struct optic_control *p_ctrl );

#endif
