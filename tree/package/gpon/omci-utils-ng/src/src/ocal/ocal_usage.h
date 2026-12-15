/* SPDX-License-Identifier: GPL-2.0-only */
/* ocal_usage.h - the usage text of every ocal verb, kept in one place: printed for a help token and when a verb's
 * arguments do not parse. Each first line is "Usage: <short>|<long> <arguments>", the arguments named as the verb's handler
 * (ocal_cli.c, ocal_cal.c, ocal_table.c) reads them; the lines after it say what the verb does and, where the reply has
 * fields, which. A reply's first field is always errorcode (0 = done). Shared by
 * ocal_cli.c, ocal_cal.c and ocal_table.c. */
#ifndef OCAL_USAGE_H
#define OCAL_USAGE_H

/* ------------------------------------------------------------------------------------- laser and BOSA control */
#define U_BLS  "Usage: ocalbls|ocal_bosa_loopmode_set <loop_mode>\n  Sets the BOSA control loop mode.\n"
#define U_BLG  "Usage: ocalblg|ocal_bosa_loopmode_get\n  Reply: loop_mode, the BOSA control loop mode.\n"
#define U_BRS  "Usage: ocalbrs|ocal_bosa_rx_set <0|1>\n  Turns the BOSA receiver off (0) or on (any other value).\n"
#define U_BMS  "Usage: ocalbms|ocal_bert_mode_set <bert_mode>\n  Selects the bit error rate test pattern.\n"
#define U_BMG  "Usage: ocalbmg|ocal_bert_mode_get\n  Reply: bert_mode, the selected bit error rate test pattern.\n"
#define U_BS   "Usage: ocalbs|ocal_bert_set <bert_state>\n  1 starts the bit error rate test; any other value stops it.\n"
#define U_BG   "Usage: ocalbg|ocal_bert_get\n  Reply: bert_state, whether the bit error rate test runs.\n"
#define U_LAS  "Usage: ocallas|ocal_laser_age_set <seconds>\n  Sets the laser's age (its operating time) in the driver.\n"
#define U_LAG  "Usage: ocallag|ocal_laser_age_get\n  Reply: seconds, the laser's age as the driver counts it.\n"
#define U_TG   "Usage: ocaltg|ocal_laser_temperature_get\n  Reply: temperature, the laser temperature reading.\n"
#define U_LCS  "Usage: ocallcs|ocal_laser_current_set <bias> <modulation>\n" \
	"  Sets the laser's bias and modulation currents (a negative value leaves that one as it is). Refused unless the\n" \
	"  BOSA control loop mode is 0 or 1.\n"
#define U_LCG  "Usage: ocallcg|ocal_laser_current_get\n  Reply: bias_current, modulation_current.\n"
#define U_LG   "Usage: ocallg|ocal_laser_get <bias> <modulation> <tia_gain_selector> <tx_level>\n" \
	"  Drives the laser open loop with the given currents while it sends test pattern <tx_level> (the value\n" \
	"  ocalbms takes), then measures the monitor levels.\n" \
	"  Reply: ref_dig_val, tia_offset_coarse, tia_offset_fine, tia_offset_p1_coarse, tia_offset_p1_fine, level_p0, level_p1.\n"
#define U_TLG  "Usage: ocaltlg|ocal_target_level_get <bias> <modulation> <bias_target> <modulation_target>\n" \
	"  Asks the driver for the monitor target levels of these currents.\n  Reply: level_p0, level_p1.\n"
#define U_AISG "Usage: ocalaisg|ocal_actual_ith_se_get\n" \
	"  Reply: ith (threshold current), se (slope efficiency) of the laser model in use.\n"
#define U_GRG  "Usage: ocalgrg|ocal_goi_ranges_get\n  Reply: ibias_min, imod_min, the lower limits of the current ranges.\n"
#define U_CFRG "Usage: ocalcfrg|ocal_cfratio_get\n  Reply: cfratio_mpd, cfratio_p0, cfratio_p1, the monitor diode's correction ratios.\n"
#define U_LTG  "Usage: ocalltg|ocal_laser_thr_get <step_coarse> <step_fine> <current_max>\n" \
	"  Finds the laser threshold by sweeping the bias current up to <current_max> in the two step sizes.\n" \
	"  Reply: laser_thr_current, dref0_ith, tia_offset_coarse, tia_offset_fine, tia_offset_p1_coarse, tia_offset_p1_fine.\n"
#define U_MCG  "Usage: ocalmcg|ocal_mpd_characteristic_get <zero_measurements> <step_coarse> <step_fine> <current_max> <tia_gain_selector>\n" \
	"  Measures the laser's characteristic through the monitor diode: zero levels, a coarse and a fine current sweep\n" \
	"  up to <current_max>, then fits threshold, slope and curvature.\n" \
	"  Reply: ith, se, curvature, ibias_min, ibias_max, imod_min, imod_max, i_max, zero_p0, zero_p1.\n"
#define U_TRG  "Usage: ocaltrg|ocal_tscal_ref_get <temp_ext_val>\n" \
	"  Reply: temp_scale_ref, the temperature scale reference for an external temperature of <temp_ext_val>.\n"

/* ---------------------------------------------------------------------------------- the monitor diode (MPD) */
#define U_MCCS "Usage: ocalmccs|ocal_mpd_cal_current_set <powerlevel> <cal_current>\n" \
	"  Sets the monitor calibration current of power level 0-3 (3: the debug setting); above 3 answers -22.\n"
#define U_MCCG "Usage: ocalmccg|ocal_mpd_cal_current_get <powerlevel>\n" \
	"  Reply: cal_current, quality of power level 0-3; above 3 answers -22.\n"
#define U_MGS  "Usage: ocalmgs|ocal_mpd_gain_set <powerlevel> <tia_gain_selector>\n" \
	"  Sets the monitor amplifier gain of power level 0-3 (3: the debug setting); above 3 answers -22.\n"
#define U_MGG  "Usage: ocalmgg|ocal_mpd_gain_get <powerlevel>\n" \
	"  Reply: tia_gain_selector, quality of power level 0-3; above 3 answers -22.\n"
#define U_MTS  "Usage: ocalmts|ocal_mpd_target_set <powerlevel> <dref_p0> <dref_p1>\n" \
	"  Sets the monitor target levels of a power level (0-3), keeping its other values.\n"
#define U_MTG  "Usage: ocalmtg|ocal_mpd_target_get <powerlevel>\n  Reply: dref_p0, dref_p1, quality of power level 0-3.\n"
#define U_MGRS "Usage: ocalmgrs|ocal_mpd_gainref_set <powerlevel> <dcal_ref_p0> <dcal_ref_p1>\n" \
	"  Sets the monitor gain reference levels of a power level (0-3), keeping its other values.\n"
#define U_MLG  "Usage: ocalmlg|ocal_mpd_level_get <tia_input>\n" \
	"  Reads the monitor levels once; <tia_input> selects the amplifier input as the optic driver numbers it.\n" \
	"  Reply: level_p0, level_p1.\n"
#define U_CLG  "Usage: ocalclg|ocal_current_level_get <tia_input> <burst>\n" \
	"  As ocalmlg, averaged over five readings.\n  Reply: level_p0, level_p1.\n"
#define U_MOF  "Usage: ocalmof|ocal_mpd_offset_find\n  Runs the monitor amplifier's offset calibration.\n"
#define U_MGF  "Usage: ocalmgf|ocal_mpd_gain_find <tia_gain_selector>\n" \
	"  Calibrates the monitor amplifier with this gain and reads its one and zero levels.\n" \
	"  Reply: one_level, zero_level, tia_offset_coarse, tia_offset_fine, tia_offset_p1_coarse, tia_offset_p1_fine.\n"
#define U_TGS  "Usage: ocaltgs|ocal_tia_gain_set <gvs>\n  Sets the receive amplifier gain, then runs the offset calibration.\n"
#define U_TGG  "Usage: ocaltgg|ocal_tia_gain_get\n  Reply: gvs, the receive amplifier gain setting.\n"
#define U_CR   "Usage: ocalcr|ocal_calibration_ready\n  Reply: ready, 1 when the driver's calibration has no pending step.\n"
#define U_DE   "Usage: ocalde|ocal_debug_enable <0|1>\n  Turns the driver's calibration debug mode off (0) or on.\n"

/* ------------------------------------------------------------------------------- the receiver and the APD */
#define U_RACG "Usage: ocalracg|ocal_rssi_1490_av_current_get\n  Reply: av_curr, the average received (1490 nm) photocurrent.\n"
#define U_DAE  "Usage: ocaldae|ocal_dcdc_apd_enable\n  Switches the APD bias supply on.\n"
#define U_DAD  "Usage: ocaldad|ocal_dcdc_apd_disable\n  Switches the APD bias supply off.\n"
#define U_ACG  "Usage: ocalacg|ocal_apd_current_get\n  Switches the APD supply on and reads the received current.\n  Reply: apd_current_val.\n"
#define U_ALG  "Usage: ocalalg|ocal_apd_leak_get\n  Switches the APD supply off and reads the leakage current.\n  Reply: leakage_current_val.\n"
#define U_ADG  "Usage: ocaladg|ocal_apd_dark_get <apd_voltage> <error_limit>\n" \
	"  Sets the APD to <apd_voltage> and reads the dark current.\n  Reply: dark_current_val.\n"
#define U_ABG  "Usage: ocalabg|ocal_apd_break_get <max_current> <min_voltage> <max_voltage_err> <max_voltage>\n" \
	"  Searches the APD breakdown voltage between <min_voltage> and <max_voltage>: where the current crosses\n" \
	"  <max_current>. <max_voltage_err> is read and not used.\n  Reply: breakdown_voltage_val.\n"

/* ------------------------------------------------------------------------------------ clock and debug level */
#define U_CLKG "Usage: ocalclkg|ocal_clk_get\n  Not supported on this optic: answers -99 with clk_div_factor 0.\n"
#define U_CS   "Usage: ocalcs|ocal_clk_set <clk_div_factor>\n  Not supported on this optic: answers -99.\n"
#define U_CCG  "Usage: ocalccg|ocal_clk_cfg_get\n  Not supported on this optic: answers -99 with ref_clk_select and ref_clk_freq 0.\n"
#define U_CCS  "Usage: ocalccs|ocal_clk_cfg_set <ref_clk_select> <ref_clk_freq>\n  Not supported on this optic: answers -99.\n"
#define U_DLS  "Usage: ocaldls|ocal_dbg_lvl_set <level>\n" \
	"  Sets which of ocal's own messages are printed: 0 all, 1 warnings and errors, 2 errors only.\n"
#define U_DLG  "Usage: ocaldlg|ocal_dbg_lvl_get\n  Reply: dbg_lvl, the level ocaldls sets (1 at start).\n"

/* --------------------------------------------------------------------- the driver's calibration and versions */
#define U_ODI  "Usage: ocalodi|ocal_optic_drv_init\n" \
	"  Re-initialises the optic driver, applies the calibration (goi_config over goi_defaults) and waits until the\n" \
	"  driver reports it ready.\n"
#define U_CSG  "Usage: ocalcsg|ocal_calibration_status_get\n  Reply: goi_calibrated, the U-Boot environment's calibration mark.\n"
#define U_CSS  "Usage: ocalcss|ocal_calibration_status_set <value>\n  Writes the calibration mark goi_calibrated into the U-Boot environment.\n"
#define U_CDVG "Usage: ocalcdvg|ocal_calibration_data_version_get\n" \
	"  Reply: timestamp, cal_script_ver, ocal_ver, fw_ver of the stored calibration (global.CalibrationTimestamp).\n"
#define U_CDVS "Usage: ocalcdvs|ocal_calibration_data_version_set <YYYY-MM-DDThh:mm> <script version x.y.z>\n" \
	"  Records when and with which script version the unit was calibrated, with ocal's and the image's versions.\n"
#define U_SVG  "Usage: ocalsvg|ocal_software_version_get\n  Reply: uboot_version, image_version, os_version.\n"
#define U_VIG  "Usage: vig|version_information_get\n  Reply: ocal_version.\n"

/* -------------------------------------------------------------------------------- the calibration settings */
#define U_CFGG "Usage: ocalcfgg|ocal_cfg_get <section.option>\n" \
	"  Reads one calibration setting (goi_config over goi_defaults).\n  Reply: name, value.\n"
#define U_CNG  "Usage: ocalcng|ocal_cfg_next_get <0|1> <section.option>\n" \
	"  Steps through the settings of goi_config (0) or goi_defaults (1): the one listed after the named one; a name\n" \
	"  that is not there gives the first. errorcode=1 when none is left.\n  Reply: name, value.\n"
#define U_CFGS "Usage: ocalcfgs|ocal_cfg_set <section.option> <value>\n" \
	"  Writes one setting into goi_config; an empty value deletes it.\n"

/* --------------------------------------------------------------- the calibration tables under /etc/optic */
#define U_LTS  "Usage: ocallts|ocal_laserref_table_size\n  Reply: size, the number of rows in the laser reference table.\n"
#define U_VTS  "Usage: ocalvts|ocal_vapd_table_size\n  Reply: size, the number of rows in the APD voltage table.\n"
#define U_LTI  "Usage: ocallti|ocal_laserref_table_init <type> <file>\n" \
	"  Empties a table file, keeping its comments and type line; <type> 3 RSSI correction, 6 laser reference,\n" \
	"  7 temperature correction, 8 APD voltage.\n"
#define U_VTI  "Usage: ocalvti|ocal_vapd_table_init\n  Empties the APD voltage table file, keeping its comments and type line.\n"
#define U_LTEI "Usage: ocalltei|ocal_laserref_table_entry_init\n  Empties the laser reference table and its base file.\n"
#define U_LTER "Usage: ocallter|ocal_laserref_table_entry_read <index>\n" \
	"  Reply: temp, ith, se, age of row <index> of the laser reference table.\n"
#define U_VTER "Usage: ocalvter|ocal_vapd_table_entry_read <index>\n  Reply: temp, vref of row <index> of the APD voltage table.\n"
#define U_LTEW "Usage: ocalltew|ocal_laserref_table_entry_write <temp> <ith> <se> <age>\n" \
	"  Writes the laser reference row of temperature <temp>.\n"
#define U_VTEW "Usage: ocalvtew|ocal_vapd_table_entry_write <temp> <vref>\n  Writes the APD voltage row of temperature <temp>.\n"
#define U_LTED "Usage: ocallted|ocal_laserref_table_entry_delete <temp>\n  Deletes the laser reference rows of temperature <temp>.\n"
#define U_VTED "Usage: ocalvted|ocal_vapd_table_entry_delete <temp>\n  Deletes the APD voltage rows of temperature <temp>.\n"
#define U_LTR  "Usage: ocalltr|ocal_laserref_table_read <file> <tmin> <tmax>\n" \
	"  Reply: low_temp, high_temp, nFormat and nData: the rows (temp,ith,se,age) between <tmin> and <tmax>.\n"
#define U_VTR  "Usage: ocalvtr|ocal_vapd_table_read <file> <tmin> <tmax>\n" \
	"  Reply: low_temp, high_temp, nFormat and nData: the rows (temp,vref) between <tmin> and <tmax>.\n"
#define U_TTR  "Usage: ocalttr|ocal_temptrans_table_read <file> <tmin> <tmax>\n" \
	"  Reply: low_temp, high_temp, nFormat and nData: the rows (temp,temp_corr) between <tmin> and <tmax>.\n"
#define U_FTR  "Usage: ocalftr|ocal_factor_table_read 3 <file> <tmin> <tmax>\n" \
	"  Reply: low_temp, high_temp, nFormat and nData: the rows (temp,corr_factor) between <tmin> and <tmax>.\n"
#define U_LTW  "Usage: ocalltw|ocal_laserref_table_write <file> <tmin> <tmax> <first> <last> {<ith> <se> <age> <valid>} ...\n" \
	"  Writes the rows of temperatures <first> to <last> (within <tmin>..<tmax>, 256 at most), four values per row.\n"
#define U_VTW  "Usage: ocalvtw|ocal_vapd_table_write <file> <tmin> <tmax> <first> <last> {<vref> <valid>} ...\n" \
	"  Writes the rows of temperatures <first> to <last> (within <tmin>..<tmax>, 256 at most), two values per row.\n"
#define U_TTW  "Usage: ocalttw|ocal_temptrans_table_write <file> <tmin> <tmax> <first> <last> {<temp_corr> <valid>} ...\n" \
	"  Writes the rows of temperatures <first> to <last> (within <tmin>..<tmax>, 256 at most), two values per row.\n"
#define U_FTW  "Usage: ocalftw|ocal_factor_table_write 3 <file> <tmin> <tmax> <first> <last> {<corr_factor> <valid>} ...\n" \
	"  Writes the rows of temperatures <first> to <last> (within <tmin>..<tmax>, 256 at most), two values per row.\n"

#endif
