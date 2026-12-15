/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_ll_dcdc_core.h
*/
#ifndef _drv_optic_ll_dcdc_core_h
#define _drv_optic_ll_dcdc_core_h

#include "drv_optic_std_defs.h"
#include "drv_optic_error.h"
#include "drv_optic_common.h"


EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI_INTERNAL Optical Interface API Reference - Internal
   @{
*/

/** \addtogroup OPTIC_DCDC_CORE_INTERNAL DC/DC CORE Converter Module - Internal
   @{
*/

enum optic_errorcode optic_ll_dcdc_core_restore_hw_values (void);

#if ((OPTIC_DEBUG == ACTIVE) && (OPTIC_DEBUG_PRINTOUT_DUMP_DCDC == ACTIVE))
enum optic_errorcode optic_ll_dcdc_core_dump ( void );
#endif


/*! @} */

/*! @} */

EXTERN_C_END

#endif
