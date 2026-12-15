/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_dcdc_apd_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON ONU driver, DCDC DDR block.
*/
#ifndef _drv_optic_dcdc_ddr_interface_h_
#define _drv_optic_dcdc_ddr_interface_h_

#include "drv_optic_std_defs.h"


#ifndef __PACKED__
#  if defined (__GNUC__) || defined (__GNUG__)
   /* GNU C or C++ compiler */
#    define __PACKED__ __attribute__ ((packed))
#  else
   /* Byte alignment adjustment */
#    pragma pack(1)
#    if !defined (_PACKED_)
#      define __PACKED__        /* nothing */
#    endif
#  endif
#  define __PACKED_DEFINED__
#endif

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI Optical Interface API Reference
   @{
*/

/** \defgroup OPTIC_DCDC_DDR DC/DC DDR Interface

    This chapter describes the software interface to access and configure the
    GPON Optical Interface for DCDC DDR configuration.
   @{
*/


/* struct optic_dcdc_ddr_config / _status, FIO_DCDC_DDR_CFG_SET / _CFG_GET /
   _ENABLE / _DISABLE / _STATUS_GET and OPTIC_DCDC_DDR_MAX are deleted with the ours-only SoC DDR rail surface
   (7.5.1 has no such ioctls and no magic 211). */


/*! @} */

/*! @} */

EXTERN_C_END

#ifdef __PACKED_DEFINED__
#  if !defined (__GNUC__) && !defined (__GNUG__)
#    pragma pack()
#  endif
#  undef __PACKED_DEFINED__
#  undef __PACKED__
#endif
#endif                          /* _drv_optic_dcdc_apd_interface_h_ */
