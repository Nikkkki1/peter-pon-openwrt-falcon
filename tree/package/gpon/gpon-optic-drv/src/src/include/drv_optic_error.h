/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

/**
   \file drv_optic_error.h
   This file contains the error code definitions
   used by the FALC(tm) ON Optic Driver.
*/
#ifndef _drv_optic_error_h_
#define _drv_optic_error_h_

#include "drv_optic_std_defs.h"

EXTERN_C_BEGIN

/** \addtogroup MAPI_REFERENCE_GOI Optical Interface API Reference
   @{
*/

/** \defgroup OPTIC_ERROR Optical Interface Error Codes

    This chapter describes the error codes of the optical device driver.
   @{
*/


/** Enumeration for function status return.
    The upper four bits are reserved for error classification.
*/

enum optic_errorcode {
	/* Common error codes */
	/** No error */
	OPTIC_STATUS_OK = 0,
	/** Generic or unknown warning occurred */
	OPTIC_STATUS_WRN = 1,
	/** Generic or unknown error occurred */
	OPTIC_STATUS_ERR = -1,
	OPTIC_STATUS_ERR_NULL = -2,
	/** Not supported by software yet */
	OPTIC_STATUS_NOT_IMPLEMENTED = -4000,
	/** Parameter Out Of Range */
	OPTIC_STATUS_POOR = -4001,
	/** Init failure */
	OPTIC_STATUS_INIT_FAIL = -4002,
	/** Memory Allocation error */
	OPTIC_STATUS_ALLOC_ERR = -4003,
	/** Threshold Crossing Alarm */
	OPTIC_STATUS_TCA = 4004,
	/** State change not allowed */
	OPTIC_STATUS_NO_STATECHANGE = 4005,
	/** Measured internal temperature is out of configured range */
	OPTIC_STATUS_INTTEMP_UNDERRUN = -4006,
	/** Measured internal temperature is out of configured range */
	OPTIC_STATUS_INTTEMP_OVERFLOW = -4007,
	/** Measured external temperature is out of configured range */
	OPTIC_STATUS_EXTTEMP_UNDERRUN = -4008,
	/** Measured external temperature is out of configured range */
	OPTIC_STATUS_EXTTEMP_OVERFLOW = -4009,
	/** Requested temperature table is not (yet) initialized */
	OPTIC_STATUS_TABLE_UNINIT = -4010,
	/** More table entries found as memory was allocated,
	    not all found entries are returned */
	OPTIC_STATUS_MORE_ENTRIES = 4011,
	/** No valid calculation, but gain selector was adapted */
	OPTIC_STATUS_GAIN_SELECTOR_UPDATED = 4012,
	/** Mode switching currently not possible, try again */
	OPTIC_STATUS_MODESET_FAIL = -4013,
	/** Parameter invalid */
	OPTIC_STATUS_INVAL = -4014,
	/** Driver is not in the correct state */
	OPTIC_STATUS_WRONG_STATE = -4015,
	/** Parameter for overcurrent invalid, = 0 or exceed bias or imod max */
	OPTIC_STATUS_INVAL_OCTHR = -4016,
	/** No action was needed the calling function may continue */
	OPTIC_STATUS_IGNORE = 4017,
	OPTIC_STATUS_GPIO_REQUEST_FAIL = -4018,
	OPTIC_STATUS_GPIO_DIRECTION_FAIL = -4019,
	OPTIC_STATUS_GPIO_IRQ_FAIL = -4020,
	OPTIC_STATUS_FUSE_FORMAT = -4021,
	OPTIC_STATUS_TX_DISABLED = -4024,

	/* FCSI register hardware access */
	/** FCSIC timeout read */
	OPTIC_STATUS_FCSI_READTIMEOUT = -4101,
	/** FCSIC timeout write */
	OPTIC_STATUS_FCSI_WRITETIMEOUT = -4102,

	/* PLL error codes */
	/** PLL timeout wait for locking */
	OPTIC_STATUS_PLL_LOCKTIMEOUT = -4201,
	/** PLL locked */
	OPTIC_STATUS_PLL_LOCKED = 4202,
	/** PLL not locked */
	OPTIC_STATUS_PLL_NOTLOCKED = 4203,

	/* MPD error codes */
	/** Level/offset DAC saturation */
	OPTIC_STATUS_MPD_SATURATION = -4301,
	/** Comparator didn't react */
	OPTIC_STATUS_MPD_COMPTIMEOUT = -4302,
	/** The dual loop either on P0 or on P1 is still
	    active for the level search */
	OPTIC_STATUS_MPD_ACTIVE_DL = -4303,
	/** MPD stable criteria still adds values for average */
	OPTIC_STATUS_MPD_AVERAGE_NOT_COMPLETE = 4304,
	/** Update of bias/mod value not performed because of update
	    threshold */
	OPTIC_STATUS_MPD_UPDATE_THRES_NOT_REACHED = 4305,
	/** Update counter timeout */
	OPTIC_STATUS_MPD_NOUPDATE_TIMEOUT = 4306,

	/** P0, P1 coarse and fine dac value share sign -> should never differ */
	OPTIC_STATUS_DAC_SIGN_CONFLICT = -4307,
	/** Coarse and fine level search type seems not to be aligned */
	OPTIC_STATUS_LEVELSEARCH_TYPE_CONFLICT = -4308,

	/** MPD: measured duty < 77 at BOTH extremes — the level is too HIGH for the comparator */
	OPTIC_STATUS_MPD_LEVEL_TOO_HIGH = -4309,
	/** MPD: measured duty >= 179 at BOTH extremes — the level is too LOW for the comparator */
	OPTIC_STATUS_MPD_LEVEL_TOO_LOW = -4310,
	OPTIC_STATUS_IPOL_APD = -4602,
	OPTIC_STATUS_APD_TBL = -4603,
	OPTIC_STATUS_REGULATION = -4604,

	/** Gain correction not possible (soft, non-fatal — optic_bosa_init tolerates it) */
	OPTIC_STATUS_MPD_GAIN_CORR_IMPOSSIBLE = 4313,
	/** Current reference level not found */
	OPTIC_STATUS_MPD_REF_LEVEL_NOT_FOUND = -4314,
	/** MPD offset not found */
	OPTIC_STATUS_MPD_OFFSET_NOT_FOUND = -4315,
	/** biasmod_learn reported something; the dual-loop caller treats it as non-fatal */
	OPTIC_STATUS_MPD_LEARN_REPORTED = 4316,
	/** The fine-index sweep ran off max_index without crossing both thresholds */
	OPTIC_STATUS_MPD_LEVEL_NOT_FOUND = -4317,

	/** 32-bit multiplication overflowed */
	OPTIC_STATUS_MULT_OVERFLOW = -4705,
	/** multiplication result lost its sign on negation */
	OPTIC_STATUS_MULT_SIGN_LOSS = -4704,

	/** divisor was zero */
	OPTIC_STATUS_DIV_BY_ZERO = -4701,
	/** quotient lost its sign on negation */
	OPTIC_STATUS_DIV_SIGN_LOSS = -4702,
	/** quotient * divisor did not reproduce the dividend */
	OPTIC_STATUS_DIV_OVERFLOW = -4703,
	/** shift result lost its sign on negation */
	OPTIC_STATUS_SHIFT_SIGN_LOSS = -4706,
	/** left shift discarded significant bits */
	OPTIC_STATUS_SHIFT_OVERFLOW = -4707,

	/** Level/offset DAC saturation */
	OPTIC_STATUS_RXDAC_SATURATION = -4401,

	/** DCDC APD sw ramp needed */
	OPTIC_STATUS_DCDC_APD_RAMP = 4501,
	/** DCDC APD target voltage reached */
	OPTIC_STATUS_DCDC_APD_CHANGE= 4502,
	/** DCDC APD target voltage wait for ramp step */
	OPTIC_STATUS_DCDC_APD_RAMP_WAIT = 4503,
	OPTIC_STATUS_DCDC_APD_RANGE = -4504,

	/** a config the calibration step depends on has not been read yet */
	OPTIC_STATUS_CAL_CONFIG_INCOMPLETE = -4802,
	/** calibration debug mode is disabled, so the debug setter did nothing */
	OPTIC_STATUS_CAL_DEBUG_DISABLED = 4801,

	/** the APD DC/DC converter is disabled, so the VAPD table verb did nothing */
	OPTIC_STATUS_DCDC_APD_DISABLED = 4505,


#if 0
   /* GOI specific errors */
   /** Invalid function parameter */
   OPTIC_STATUS_INVALID_CTL
   /** The operation is not supported by hardware */
   OPTIC_STATUS_NO_SUPPORT
   /** Timeout */
   OPTIC_STATUS_TIMEOUT
   /** Counter overflow */
   OPTIC_STATUS_COUNTER_ERR
   /** Resource not available */
   OPTIC_STATUS_NOT_AVAILABLE
   /** Self-test failure or similar */
   OPTIC_STATUS_SELF_TEST_FAIL
   /** Self-test failure or similar */
   OPTIC_STATUS_CALIBRATION_FAIL
#endif

};

/*! @} */

/*! @} */

EXTERN_C_END

#endif /* _drv_optic_error_h_ */
