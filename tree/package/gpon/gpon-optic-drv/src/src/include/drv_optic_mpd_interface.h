/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/
/**
   \file drv_optic_mpd_interface.h
   This is the GPON Optical Interface header file,
   used for the FALC(tm) ON GPON ONU driver, MPD block.
*/
#ifndef _drv_optic_mpd_interface_h_
#define _drv_optic_mpd_interface_h_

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

/** \defgroup OPTIC_MPD Monitor Photo Diode (MPD) Interface

    This chapter describes the software interface to access and configure the
    GPON Optical Interface for MPD configuration.
   @{
*/

#define OPTIC_MPD_WIRE_GAINBANKS	3
/** Number of transmit power levels on the wire (== OPTIC_POWERLEVEL_MAX). */
#define OPTIC_MPD_WIRE_POWERLEVELS	3

struct optic_mpd_config {
	/** TIA gain configuration, one per transmit power level:
	   - 0: Power level 0 (0 dB).
	   - 1: Power level 1 (-3 dB).
	   - 2: Power level 2 (-6 dB).
	   goi_config supplies exactly TiaGain_PL0..PL2 -- there is no 4th value. */
	uint8_t tia_gain_selector[OPTIC_MPD_WIRE_GAINBANKS];
	/** Calibration current definition, per gain bank selection
	    (100uA or 1mA), according to the tia_gain_selector settings.
	    goi_config: MPD_Calibration_PL0..PL2. */
	uint8_t cal_current[OPTIC_MPD_WIRE_GAINBANKS];

	/** Scaling factor for the translation between Imod and Dmod per transmit
	    power level, ~1	<<OPTIC_FLOAT2INTSHIFT_CORRFACTOR
	    (ocal: monitor.ImodScalCorr_PL%d; defaults to 2048 = 1<<11) */
	uint16_t scalefactor_mod[OPTIC_MPD_WIRE_POWERLEVELS];

	/** DcalrefP0 at Tref, individual values per transmit power level. */
	int32_t dcal_ref_p0[OPTIC_MPD_WIRE_POWERLEVELS];
	/** DcalrefP1 at Tref, individual values per transmit power level. */
	int32_t dcal_ref_p1[OPTIC_MPD_WIRE_POWERLEVELS];
	/** DrefP0, individual values per transmit power level. */
	int32_t dref_p0[OPTIC_MPD_WIRE_POWERLEVELS];
	/** DrefP1, individual values per transmit power level. */
	int32_t dref_p1[OPTIC_MPD_WIRE_POWERLEVELS];

	/** Power-save mode (ocal: monitor.PowerSave) */
	enum optic_activation powersave;
	/** Rogue-ONU interburst alarm enable (ocal: monitor.rogue_onu_interburst).
	    Widened from 4.5.0's bool to uint32_t by 7.5.1. */
	uint32_t rogue_interburst;
	uint32_t rogue_intraburst;

	enum optic_activation old_cal_dualloop_reg;
	enum optic_activation old_cal_offset_subst;
	/** Use the old gain-correction behaviour (read by optic_mpd_p_calibration). */
	enum optic_activation old_gain_correction;
	/** Use the old FCSI/BFD register behaviour (read by optic_bosa_init). */
	enum optic_activation old_cal_fcsi_bfd_reg;

	/** MPD crosstalk compensation per transmit power level.
	    7.5.1-only; goi_config: MPDxt_PL0..PL2 (ocal: monitor.MPDxt_PL%d). */
	int16_t mpd_xt[OPTIC_MPD_WIRE_POWERLEVELS];
	/** Imod reference per transmit power level.
	    7.5.1-only; goi_config: Imodref_PL0..PL2 (ocal: monitor.Imodref_PL%d). */
	int16_t imodref[OPTIC_MPD_WIRE_POWERLEVELS];
} __PACKED__;

/** MPD trace buffer contents. Used by \ref FIO_MPD_TRACE_GET. */
struct optic_mpd_trace {
	/** 16-bit trace pattern P0. */
	uint16_t trace_pattern_p0;
	/** 16-bit trace pattern P1. */
	uint16_t trace_pattern_p1;
	/** 16-bit tx data P0. */
	uint16_t correlator_trace_p0;
	/** 16-bit tx data P1. */
	uint16_t correlator_trace_p1;
} __PACKED__;


/**
   Set the configuration for the Monitor Photo Diode (MPD).

   \param optic_mpd_config Pointer to \ref optic_mpd_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MPD_CFG_SET _IOW(OPTIC_MPD_MAGIC, 0, struct optic_mpd_config)

/**
   Read back the Monitor Photo Diode (MPD) configuration.

   \param optic_mpd_config Pointer to \ref optic_mpd_config.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MPD_CFG_GET _IOR(OPTIC_MPD_MAGIC, 1, struct optic_mpd_config)

/**
   Read back the MPD trace buffer information (16-bit pattern).

   \param optic_mpd_trace Pointer to \ref optic_mpd_trace.

   \remarks The function returns an error code in case of error.
            The error code is described in \ref optic_errorcode.

   \return Return value as follows:
   - OPTIC_STATUS_OK, if successful
   - An error code in case of error.
*/
#define FIO_MPD_TRACE_GET _IOR(OPTIC_MPD_MAGIC, 2, struct optic_mpd_trace)

struct optic_mpd_param {
	/** number of comparator reads per MPD sample, CLI format "%u" */
	uint16_t comp_reads;
} __PACKED__;

#define FIO_MPD_PARAM_SET _IOW(OPTIC_MPD_MAGIC, 3, struct optic_mpd_param)

#define OPTIC_MPD_MAX 4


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
#endif                          /* _drv_optic_mpd_interface_h_ */
