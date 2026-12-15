/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
/* The power-save-mode (PSM) ioctl table (magic 8, new in the vendor's 7.5.1 driver): one row per command with its
 * ioctl number and payload sizes. The handlers, which configure and run the PSM state machine, are in drv_onu_gpe.c. */
#include "drv_onu_config.h"
#include "ifxos_memory_alloc.h"
#include "ifxos_time.h"
#include "drv_onu_api.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_common_interface.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_abi751.h"

#include "drv_onu_psm_interface.h"

const struct onu_entry psm_func_tbl[] = {
	GE(0x80280800, "FIO_PSM_CFG_SET", 40, 0, 0, psm_cfg_set, 0, dump_psm_cfg_set),  /* nr 0 */
	GE(0x40280801, "FIO_PSM_CFG_GET", 0, 40, 0, psm_cfg_get, 0, dump_psm_cfg_get),  /* nr 1 */
	GE(0x40080802, "FIO_PSM_FSM_STATE_GET", 0, 8, 0, psm_fsm_state_get, 0, dump_psm_fsm_state_get),  /* nr 2 */
	GE(0x20000803, "FIO_PSM_FSM_ENABLE", 0, 0, psm_fsm_enable, 0, 0, dump_psm_fsm_enable),  /* nr 3 */
	GE(0x20000804, "FIO_PSM_FSM_DISABLE", 0, 0, psm_fsm_disable, 0, 0, dump_psm_fsm_disable),  /* nr 4 */
	GE(0x80040805, "FIO_PSM_FSM_EVENT_SET", 4, 0, 0, psm_fsm_event_set, 0, dump_psm_fsm_event_set),  /* nr 5 */
	GE(0x40040806, "FIO_PSM_FSM_EVENT_GET", 0, 4, 0, psm_fsm_event_get, 0, dump_psm_fsm_event_get),  /* nr 6 */
	GE(0x402c0807, "FIO_PSM_FSM_TIME_GET", 0, 44, 0, psm_fsm_time_get, 0, dump_psm_fsm_time_get),  /* nr 7 */
	GE(0x80080808, "FIO_PSM_FSM_CFG_SET", 8, 0, 0, psm_fsm_cfg_set, 0, dump_psm_fsm_cfg_set),  /* nr 8 */
	GE(0x40080809, "FIO_PSM_FSM_CFG_GET", 0, 8, 0, psm_fsm_cfg_get, 0, dump_psm_fsm_cfg_get),  /* nr 9 */
	GE(0x8004080a, "FIO_PSM_FSM_EVENT_MASK_SET", 4, 0, 0, psm_fsm_event_mask_set, 0, dump_psm_fsm_event_mask_set),  /* nr 10 */
	GE(0x4004080b, "FIO_PSM_FSM_EVENT_MASK_GET", 0, 4, 0, psm_fsm_event_mask_get, 0, dump_psm_fsm_event_mask_get),  /* nr 11 */
	GE(0xc020080c, "FIO_PSM_COUNTER_GET", 8, 32, 0, 0, psm_counter_get, dump_psm_counter_get),  /* nr 12 */
	GE(0x8008080d, "FIO_PSM_COUNTER_RESET", 8, 0, 0, psm_counter_reset, 0, dump_psm_counter_reset),  /* nr 13 */
	GE(0x4018080e, "FIO_PSM_TOTAL_COUNTER_GET", 0, 24, 0, psm_total_counter_get, 0, dump_psm_total_counter_get),  /* nr 14 */
};
const unsigned int psm_func_tbl_size = ARRAY_SIZE(psm_func_tbl);
