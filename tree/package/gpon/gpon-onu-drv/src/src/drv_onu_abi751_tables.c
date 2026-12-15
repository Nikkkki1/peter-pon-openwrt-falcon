/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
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

const struct onu_entry common_function_table[] = {
	GE(0x800c0100, "FIO_ONU_REGISTER_SET", 12, 0, 0, onu_register_set, 0, dump_onu_register_set),  /* nr 0 */
	GE(0xc0080101, "FIO_ONU_REGISTER_GET", 8, 8, 0, 0, onu_register_get, dump_onu_register_get),  /* nr 1 */
	GE(0x80040102, "FIO_ONU_DEBUG_LEVEL_SET", 4, 0, 0, onu_debug_level_set, 0, dump_onu_debug_level_set),  /* nr 2 */
	GE(0x40040103, "FIO_ONU_DEBUG_LEVEL_GET", 0, 4, 0, onu_debug_level_get, 0, dump_onu_debug_level_get),  /* nr 3 */
	GE(0x41e00104, "FIO_ONU_VERSION_GET", 0, 480, 0, onu_version_get, 0, dump_onu_version_get),  /* nr 4 */
	GE(0x20000105, "FIO_ONU_INIT", 0, 0, 0, 0, 0, dump_NULL),  /* nr 5 */
	GE(0x20000106, "FIO_ONU_RESET", 0, 0, onu_reset, 0, 0, dump_onu_reset),  /* nr 6 */
	GE(0x80040107, "FIO_ONU_LINE_ENABLE_SET", 4, 0, 0, onu_line_enable_set, 0, dump_onu_line_enable_set),  /* nr 7 */
	GE(0x40040108, "FIO_ONU_LINE_ENABLE_GET", 0, 4, 0, onu_line_enable_get, 0, dump_onu_line_enable_get),  /* nr 8 */
	GE(0x80080109, "FIO_ONU_SYNC_TIME_SET", 8, 0, 0, onu_sync_time_set, 0, dump_onu_sync_time_set),  /* nr 9 */
	GE(0x4008010a, "FIO_ONU_SYNC_TIME_GET", 0, 8, 0, onu_sync_time_get, 0, dump_onu_sync_time_get),  /* nr 10 */
	GE(0x8020010b, "FIO_ONU_TEST_MODE_SET", 32, 0, 0, onu_test_mode_set, 0, dump_onu_test_mode_set),  /* nr 11 */
	GE(0x8004010c, "FIO_ONU_COUNTERS_CFG_SET", 4, 0, 0, onu_counters_cfg_set, 0, dump_onu_counters_cfg_set),  /* nr 12 */
	GE(0x4004010d, "FIO_ONU_COUNTERS_CFG_GET", 0, 4, 0, onu_counters_cfg_get, 0, dump_onu_counters_cfg_get),  /* nr 13 */
	GE(0x8004010e, "FIO_ONU_COUNTERS_RESET", 4, 0, 0, onu_counters_reset, 0, dump_onu_counters_reset),  /* nr 14 */
	GE(0x8004010f, "FIO_ONU_ASC0_PIN_CFG_SET", 4, 0, 0, onu_asc0_pin_cfg_set, 0, dump_onu_asc0_pin_cfg_set),  /* nr 15 */
	GE(0x40040110, "FIO_ONU_ASC0_PIN_CFG_GET", 0, 4, 0, onu_asc0_pin_cfg_get, 0, dump_onu_asc0_pin_cfg_get),  /* nr 16 */
	GE(0x400c0111, "FIO_ONU_PORTMAP_GET", 0, 12, 0, onu_portmap_get, 0, dump_onu_portmap_get),  /* nr 17 */
	GE(0x80040112, "FIO_ONU_LOS_PIN_CFG_SET", 4, 0, 0, onu_los_pin_cfg_set, 0, dump_onu_los_pin_cfg_set),  /* nr 18 */
	GE(0x40040113, "FIO_ONU_LOS_PIN_CFG_GET", 0, 4, 0, onu_los_pin_cfg_get, 0, dump_onu_los_pin_cfg_get),  /* nr 19 */
	GE(0x800c0114, "FIO_ONU_PORTMAP_SET", 12, 0, 0, onu_portmap_set, 0, dump_onu_portmap_set),  /* nr 20 */
	GE(0xc0440115, "FIO_ONU_SSB_CHECK", 8, 68, 0, 0, onu_ssb_check, dump_onu_ssb_check),  /* nr 21 */
	GE(0x40240116, "FIO_ONU_RAR_GET", 0, 36, 0, onu_rar_get, 0, dump_onu_rar_get),  /* nr 22 */
	GE(0x80240117, "FIO_ONU_RAR_SET", 36, 0, 0, onu_rar_set, 0, dump_onu_rar_set),  /* nr 23 */
};
const unsigned int common_function_table_size = ARRAY_SIZE(common_function_table);

const struct onu_entry ploam_function_table[] = {
	GE(0x800c0600, "(((4U) << (((0+8)+8)+13)) | (((6)) << (0+8)) | (((0)) << 0) | (((((sizeof(struct ploam_message) == sizeof(struct ploam_message[1]) && sizeof(struct ploam_message) < (1 << 13)) ? sizeof(struct ploam_message) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 12, 0, 0, ploam_ds_insert, 0, dump_ploam_ds_insert),  /* nr 0 */
	GE(0x400c0601, "(((2U) << (((0+8)+8)+13)) | (((6)) << (0+8)) | (((1)) << 0) | (((((sizeof(struct ploam_message) == sizeof(struct ploam_message[1]) && sizeof(struct ploam_message) < (1 << 13)) ? sizeof(struct ploam_message) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 0, 12, 0, ploam_ds_extract, 0, dump_ploam_ds_extract),  /* nr 1 */
	GE(0x800c0602, "(((4U) << (((0+8)+8)+13)) | (((6)) << (0+8)) | (((2)) << 0) | (((((sizeof(struct ploam_message) == sizeof(struct ploam_message[1]) && sizeof(struct ploam_message) < (1 << 13)) ? sizeof(struct ploam_message) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 12, 0, 0, ploam_us_insert, 0, dump_ploam_us_insert),  /* nr 2 */
	GE(0x400c0603, "(((2U) << (((0+8)+8)+13)) | (((6)) << (0+8)) | (((3)) << 0) | (((((sizeof(struct ploam_message) == sizeof(struct ploam_message[1]) && sizeof(struct ploam_message) < (1 << 13)) ? sizeof(struct ploam_message) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 0, 12, 0, ploam_us_extract, 0, dump_ploam_us_extract),  /* nr 3 */
	GE(0x400c0604, "FIO_PLOAM_STATE_GET", 0, 12, 0, ploam_state_get, 0, dump_ploam_state_get),  /* nr 4 */
	GE(0x80040605, "FIO_PLOAM_STATE_SET", 4, 0, 0, ploam_state_set, 0, dump_ploam_state_set),  /* nr 5 */
	GE(0x20000606, "FIO_PLOAM_INIT", 0, 0, ploam_init, 0, 0, dump_ploam_init),  /* nr 6 */
	GE(0x80040307, "FIO_PLOAM_FSM_ACTIVE_SET", 4, 0, 0, ploam_fsm_active_set, 0, dump_ploam_fsm_active_set),  /* nr 7 */
	GE(0x40040308, "FIO_PLOAM_FSM_ACTIVE_GET", 0, 4, 0, ploam_fsm_active_get, 0, dump_ploam_fsm_active_get),  /* nr 8 */
};
const unsigned int ploam_function_table_size = ARRAY_SIZE(ploam_function_table);

const struct onu_entry gtc_func_tbl[] = {
	GE(0x80200300, "FIO_GTC_INIT", 32, 0, 0, gtc_init, 0, dump_gtc_init),  /* nr 0 */
	GE(0x803a0301, "FIO_GTC_CFG_SET", 58, 0, 0, gtc_cfg_set, 0, dump_gtc_cfg_set),  /* nr 1 */
	GE(0x403a0302, "FIO_GTC_CFG_GET", 0, 58, 0, gtc_cfg_get, 0, dump_gtc_cfg_get),  /* nr 2 */
	GE(0x40840303, "FIO_GTC_US_HEADER_CFG_GET", 0, 132, 0, gtc_us_header_cfg_get, 0, dump_gtc_us_header_cfg_get),  /* nr 3 */
	GE(0x402c0304, "FIO_GTC_STATUS_GET", 0, 44, 0, gtc_status_get, 0, dump_gtc_status_get),  /* nr 4 */
	GE(0x40540305, "FIO_GTC_ALARM_GET", 0, 84, 0, gtc_alarm_get, 0, dump_gtc_alarm_get),  /* nr 5 */
	GE(0x40100306, "FIO_GTC_RANGING_GET", 0, 16, 0, gtc_ranging_get, 0, dump_gtc_ranging_get),  /* nr 6 */
	GE(0x80140307, "FIO_GTC_DYING_GASP_CFG_SET", 20, 0, 0, gtc_dying_gasp_cfg_set, 0, dump_gtc_dying_gasp_cfg_set),  /* nr 7 */
	GE(0x40140308, "FIO_GTC_DYING_GASP_CFG_GET", 0, 20, 0, gtc_dying_gasp_cfg_get, 0, dump_gtc_dying_gasp_cfg_get),  /* nr 8 */
	GE(0x80100309, "FIO_GTC_NO_MESSAGE_CFG_SET", 16, 0, 0, gtc_no_message_cfg_set, 0, dump_gtc_no_message_cfg_set),  /* nr 9 */
	GE(0x4010030a, "FIO_GTC_NO_MESSAGE_CFG_GET", 0, 16, 0, gtc_no_message_cfg_get, 0, dump_gtc_no_message_cfg_get),  /* nr 10 */
	GE(0x8028030b, "FIO_GTC_POWER_SAVING_MODE_SET", 40, 0, 0, gtc_power_saving_mode_set, 0, dump_gtc_power_saving_mode_set),  /* nr 11 */
	GE(0x4028030c, "FIO_GTC_POWER_SAVING_MODE_GET", 0, 40, 0, gtc_power_saving_mode_get, 0, dump_gtc_power_saving_mode_get),  /* nr 12 */
	GE(0x800d030d, "(((4U) << (((0+8)+8)+13)) | (((3)) << (0+8)) | (((0x0D)) << 0) | (((((sizeof(struct gtc_ploamu) == sizeof(struct gtc_ploamu[1]) && sizeof(struct gtc_ploamu) < (1 << 13)) ? sizeof(struct gtc_ploamu) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 13, 0, 0, gtc_ploam_send, 0, dump_gtc_ploam_send),  /* nr 13 */
	GE(0xc0b0030e, "FIO_GTC_COUNTER_GET", 8, 176, 0, 0, gtc_counter_get, dump_gtc_counter_get),  /* nr 14 */
	GE(0x80a8030f, "FIO_GTC_COUNTER_THRESHOLD_SET", 168, 0, 0, gtc_counter_threshold_set, 0, dump_gtc_counter_threshold_set),  /* nr 15 */
	GE(0x40a80310, "FIO_GTC_COUNTER_THRESHOLD_GET", 0, 168, 0, gtc_counter_threshold_get, 0, dump_gtc_counter_threshold_get),  /* nr 16 */
	GE(0x40a80311, "FIO_GTC_TCA_GET", 0, 168, 0, gtc_tca_get, 0, dump_gtc_tca_get),  /* nr 17 */
	GE(0x80080312, "FIO_GTC_COUNTER_RESET", 8, 0, 0, gtc_counter_reset, 0, dump_gtc_counter_reset),  /* nr 18 */
	GE(0x80080313, "FIO_GTC_SERIAL_NUMBER_SET", 8, 0, 0, gtc_serial_number_set, 0, dump_gtc_serial_number_set),  /* nr 19 */
	GE(0x40080314, "FIO_GTC_SERIAL_NUMBER_GET", 0, 8, 0, gtc_serial_number_get, 0, dump_gtc_serial_number_get),  /* nr 20 */
	GE(0x800a0315, "FIO_GTC_PASSWORD_SET", 10, 0, 0, gtc_password_set, 0, dump_gtc_password_set),  /* nr 21 */
	GE(0x400a0316, "FIO_GTC_PASSWORD_GET", 0, 10, 0, gtc_password_get, 0, dump_gtc_password_get),  /* nr 22 */
	GE(0x80140317, "FIO_GTC_FORCED_ALLOC_SET", 20, 0, 0, gtc_forced_alloc_set, 0, dump_gtc_forced_alloc_set),  /* nr 23 */
	GE(0x40140318, "FIO_GTC_FORCED_ALLOC_GET", 0, 20, 0, gtc_forced_alloc_get, 0, dump_gtc_forced_alloc_get),  /* nr 24 */
	GE(0x802c0319, "FIO_GTC_BWMT_CFG_SET", 44, 0, 0, gtc_bwmt_cfg_set, 0, dump_gtc_bwmt_cfg_set),  /* nr 25 */
	GE(0x402c031a, "FIO_GTC_BWMT_CFG_GET", 0, 44, 0, gtc_bwmt_cfg_get, 0, dump_gtc_bwmt_cfg_get),  /* nr 26 */
	GE(0x8004031b, "FIO_GTC_BWMT_NEXT", 4, 0, 0, gtc_bwmt_next, 0, dump_gtc_bwmt_next),  /* nr 27 */
	GE(0x4028031c, "FIO_GTC_BWMT_STATUS_GET", 0, 40, 0, gtc_bwmt_status_get, 0, dump_gtc_bwmt_status_get),  /* nr 28 */
	GE(0x4004031d, "FIO_GTC_LAST_CHANGE_TIME_GET", 0, 4, 0, gtc_last_change_time_get, 0, dump_gtc_last_change_time_get),  /* nr 29 */
	GE(0x400c031e, "FIO_GTC_PON_ID_GET", 0, 12, 0, gtc_pon_id_get, 0, dump_gtc_pon_id_get),  /* nr 30 */
	GE(0x40a8031f, "FIO_GTC_TOTAL_COUNTER_GET", 0, 168, 0, gtc_total_counter_get, 0, dump_gtc_total_counter_get),  /* nr 31 */
	GE(0x80040320, "FIO_GTC_TOTAL_COUNTER_RESET", 4, 0, 0, gtc_total_counter_reset, 0, dump_gtc_total_counter_reset),  /* nr 32 */
	GE(0x80040321, "FIO_GTC_WATCHDOG_SET", 4, 0, 0, gtc_watchdog_set, 0, dump_gtc_watchdog_set),  /* nr 33 */
	GE(0x40040322, "FIO_GTC_WATCHDOG_GET", 0, 4, 0, gtc_watchdog_get, 0, dump_gtc_watchdog_get),  /* nr 34 */
};
const unsigned int gtc_func_tbl_size = ARRAY_SIZE(gtc_func_tbl);

/* Kept as the vendor's driver has it: GCC 15 -Wcast-function-type fires 7 times on the TE and GE macros
   in this table, and every one is CORRECT about the C and WRONG about what to do.
   The table is a uniform onu_function{0,1,2}_t array fed heterogeneous handlers, which is
   how 7.5.1 builds it too. SIX of the seven casts are pointer->pointer and inert on this
   ABI. The SEVENTH is not, and it is worth knowing about:
     GE(0x80040454, ..., 2, 0, 0, gpe_fsqm_check, 0)   -- slot 84
   wires `enum onu_errorcode gpe_fsqm_check(struct onu_device *, uint16_t)` -- a BY-VALUE
   16-bit parameter -- into onu_function1_t, which is `(struct onu_device *, void *)`.
   All THREE dispatchers pass a POINTER (`table[nr].p_entry1(p_dev, p_dev->io_buf)` at
   drv_onu_devio.c:269, drv_onu_base.c:255 and drv_onu_linux.c:725), so the handler receives
   the LOW 16 BITS OF THE io_buf KERNEL POINTER as its `len` -- never the 2-byte payload the
   caller sent. Reachable from an unprivileged ioctl.
   ⛔ AND STOCK DOES EXACTLY THE SAME, so this is REPRODUCED ON PURPOSE, not overlooked.
   The vendor's 7.5.1 `gpe_fsqm_check` takes that second argument as a VALUE: it masks it to
   16 bits and passes it on to fsqm_check, and never reads through it as a pointer.
   ⇒ FIO_GPE_FSQM_CHECK is broken in 7.5.1 itself, and we keep its behaviour as the
   vendor's driver has it. Do NOT "fix" the signature to take a pointer:
   that would make our slot 84 behave differently from every shipped MA5671A. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
const struct onu_entry gpe_function_table[] = {
	GE(0x80680400, "FIO_GPE_INIT", 104, 0, 0, gpe_init, 0, dump_gpe_init),  /* nr 0 */
	GE(0x80200401, "FIO_GPE_CFG_SET", 32, 0, 0, gpe_cfg_set, 0, dump_gpe_cfg_set),  /* nr 1 */
	GE(0x40200402, "FIO_GPE_CFG_GET", 0, 32, 0, gpe_cfg_get, 0, dump_gpe_cfg_get),  /* nr 2 */
	GE(0x40140403, "FIO_GPE_STATUS_GET", 0, 20, 0, gpe_status_get, 0, dump_gpe_status_get),  /* nr 3 */
	GE(0xc01c0404, "FIO_GPE_GEM_PORT_ADD", 28, 28, 0, 0, gpe_gem_port_add, dump_gpe_gem_port_add),  /* nr 4 */
	GE(0x80040405, "FIO_GPE_GEM_PORT_DELETE", 4, 0, 0, gpe_gem_port_delete, 0, dump_gpe_gem_port_delete),  /* nr 5 */
	GE(0xc01c0406, "FIO_GPE_GEM_PORT_GET", 4, 28, 0, 0, gpe_gem_port_get, dump_gpe_gem_port_get),  /* nr 6 */
	GE(0x800c0407, "FIO_GPE_EGRESS_QUEUE_CREATE", 12, 0, 0, gpe_egress_queue_create, 0, dump_gpe_egress_queue_create),  /* nr 7 */
	GE(0x80040408, "FIO_GPE_EGRESS_QUEUE_DELETE", 4, 0, 0, gpe_egress_queue_delete, 0, dump_gpe_egress_queue_delete),  /* nr 8 */
	GE(0x80400409, "FIO_GPE_EGRESS_QUEUE_CFG_SET", 64, 0, 0, gpe_egress_queue_cfg_set, 0, dump_gpe_egress_queue_cfg_set),  /* nr 9 */
	GE(0xc040040a, "FIO_GPE_EGRESS_QUEUE_CFG_GET", 4, 64, 0, 0, gpe_egress_queue_cfg_get, dump_gpe_egress_queue_cfg_get),  /* nr 10 */
	GE(0xc01c040b, "FIO_GPE_EGRESS_QUEUE_STATUS_GET", 4, 28, 0, 0, gpe_egress_queue_status_get, dump_gpe_egress_queue_status_get),  /* nr 11 */
	GE(0x8020040c, "FIO_GPE_INGRESS_QUEUE_CFG_SET", 32, 0, 0, gpe_ingress_queue_cfg_set, 0, dump_gpe_ingress_queue_cfg_set),  /* nr 12 */
	GE(0xc020040d, "FIO_GPE_INGRESS_QUEUE_CFG_GET", 4, 32, 0, 0, gpe_ingress_queue_cfg_get, dump_gpe_ingress_queue_cfg_get),  /* nr 13 */
	GE(0x800c040e, "FIO_GPE_SCHEDULER_CFG_SET", 12, 0, 0, gpe_scheduler_cfg_set, 0, dump_gpe_scheduler_cfg_set),  /* nr 14 */
	GE(0xc00c040f, "FIO_GPE_SCHEDULER_CFG_GET", 4, 12, 0, 0, gpe_scheduler_cfg_get, dump_gpe_scheduler_cfg_get),  /* nr 15 */
	GE(0x40040410, "FIO_GPE_METER_CREATE", 0, 4, 0, gpe_meter_create, 0, dump_gpe_meter_create),  /* nr 16 */
	GE(0x80040411, "FIO_GPE_METER_DELETE", 4, 0, 0, gpe_meter_delete, 0, dump_gpe_meter_delete),  /* nr 17 */
	GE(0x801c0412, "FIO_GPE_METER_CFG_SET", 28, 0, 0, gpe_meter_cfg_set, 0, dump_gpe_meter_cfg_set),  /* nr 18 */
	GE(0xc01c0413, "FIO_GPE_METER_CFG_GET", 4, 28, 0, 0, gpe_meter_cfg_get, dump_gpe_meter_cfg_get),  /* nr 19 */
	GE(0xc0140414, "FIO_GPE_METER_STATUS_GET", 4, 20, 0, 0, gpe_meter_status_get, dump_gpe_meter_status_get),  /* nr 20 */
	GE(0xc0080415, "FIO_GPE_METER_BLOCK_CREATE", 4, 8, 0, 0, gpe_meter_block_create, dump_gpe_meter_block_create),  /* nr 21 */
	GE(0xc0140416, "FIO_GPE_BRIDGE_COUNTER_GET", 12, 20, 0, 0, gpe_bridge_counter_get, dump_gpe_bridge_counter_get),  /* nr 22 */
	GE(0x800c0417, "FIO_GPE_BRIDGE_COUNTER_THRESHOLD_SET", 12, 0, 0, gpe_bridge_counter_threshold_set, 0, dump_gpe_bridge_counter_threshold_set),  /* nr 23 */
	GE(0xc00c0418, "FIO_GPE_BRIDGE_COUNTER_THRESHOLD_GET", 4, 12, 0, 0, gpe_bridge_counter_threshold_get, dump_gpe_bridge_counter_threshold_get),  /* nr 24 */
	GE(0xc00c0419, "FIO_GPE_BRIDGE_TCA_GET", 4, 12, 0, 0, gpe_bridge_tca_get, dump_gpe_bridge_tca_get),  /* nr 25 */
	GE(0x800c041a, "FIO_GPE_BRIDGE_COUNTER_RESET", 12, 0, 0, gpe_bridge_counter_reset, 0, dump_gpe_bridge_counter_reset),  /* nr 26 */
	GE(0x8008041b, "FIO_GPE_TCONT_CREATE", 8, 0, 0, gpe_tcont_create, 0, dump_gpe_tcont_create),  /* nr 27 */
	GE(0x8010041c, "FIO_GPE_TCONT_SET", 16, 0, 0, gpe_tcont_set, 0, dump_gpe_tcont_set),  /* nr 28 */
	GE(0xc010041d, "FIO_GPE_TCONT_GET", 4, 16, 0, 0, gpe_tcont_get, dump_gpe_tcont_get),  /* nr 29 */
	GE(0x8004041e, "FIO_GPE_TCONT_DELETE", 4, 0, 0, gpe_tcont_delete, 0, dump_gpe_tcont_delete),  /* nr 30 */
	GE(0x8024041f, "FIO_GPE_SCHEDULER_CREATE", 36, 0, 0, gpe_scheduler_create, 0, dump_gpe_scheduler_create),  /* nr 31 */
	GE(0x80040420, "FIO_GPE_SCHEDULER_DELETE", 4, 0, 0, gpe_scheduler_delete, 0, dump_gpe_scheduler_delete),  /* nr 32 */
	GE(0xc0180421, "FIO_GPE_TMU_COUNTER_GET", 8, 24, 0, 0, gpe_tmu_counter_get, dump_gpe_tmu_counter_get),  /* nr 33 */
	GE(0x801c0422, "FIO_GPE_TOKEN_BUCKET_SHAPER_CFG_SET", 28, 0, 0, gpe_token_bucket_shaper_cfg_set, 0, dump_gpe_token_bucket_shaper_cfg_set),  /* nr 34 */
	GE(0xc01c0423, "FIO_GPE_TOKEN_BUCKET_SHAPER_CFG_GET", 4, 28, 0, 0, gpe_token_bucket_shaper_cfg_get, dump_gpe_token_bucket_shaper_cfg_get),  /* nr 35 */
	GE(0x87c00424, "FIO_GPE_OMCI_SEND", 1984, 0, 0, gpe_omci_send, 0, dump_gpe_omci_send),  /* nr 36 */
	GE(0x800c0425, "FIO_GPE_TOD_INIT", 12, 0, 0, gpe_tod_init, 0, dump_gpe_tod_init),  /* nr 37 */
	GE(0x80140426, "FIO_GPE_TOD_SYNC_SET", 20, 0, 0, gpe_tod_sync_set, 0, dump_gpe_tod_sync_set),  /* nr 38 */
	GE(0x40240427, "FIO_GPE_TOD_GET", 0, 36, 0, gpe_tod_get, 0, dump_gpe_tod_get),  /* nr 39 */
	GE(0x40140428, "FIO_GPE_TOD_SYNC_GET", 0, 20, 0, gpe_tod_sync_get, 0, dump_gpe_tod_sync_get),  /* nr 40 */
	GE(0x40140429, "FIO_GPE_TOD_SYNC_STATUS_GET", 0, 20, 0, gpe_tod_sync_status_get, 0, dump_gpe_tod_sync_status_get),  /* nr 41 */
	GE(0x4004042a, "FIO_GPE_TOD_STATUS_GET", 0, 4, 0, gpe_tod_status_get, 0, dump_gpe_tod_status_get),  /* nr 42 */
	GE(0x8018042b, "FIO_GPE_EGRESS_PORT_CFG_SET", 24, 0, 0, gpe_egress_port_cfg_set, 0, dump_gpe_egress_port_cfg_set),  /* nr 43 */
	GE(0xc018042c, "FIO_GPE_EGRESS_PORT_CFG_GET", 4, 24, 0, 0, gpe_egress_port_cfg_get, dump_gpe_egress_port_cfg_get),  /* nr 44 */
	GE(0x8034042d, "FIO_GPE_BACKPRESSURE_CFG_SET", 52, 0, 0, gpe_backpressure_cfg_set, 0, dump_gpe_backpressure_cfg_set),  /* nr 45 */
	GE(0x4034042e, "FIO_GPE_BACKPRESSURE_CFG_GET", 0, 52, 0, gpe_backpressure_cfg_get, 0, dump_gpe_backpressure_cfg_get),  /* nr 46 */
	GE(0xc02c042f, "FIO_GPE_GEM_COUNTER_GET", 12, 44, 0, 0, gpe_gem_counter_get, dump_gpe_gem_counter_get),  /* nr 47 */
	GE(0x80240430, "FIO_GPE_GEM_COUNTER_THRESHOLD_SET", 36, 0, 0, gpe_gem_counter_threshold_set, 0, dump_gpe_gem_counter_threshold_set),  /* nr 48 */
	GE(0xc0240431, "FIO_GPE_GEM_COUNTER_THRESHOLD_GET", 4, 32, 0, 0, gpe_gem_counter_threshold_get, dump_gpe_gem_counter_threshold_get),  /* nr 49 */
	GE(0xc0240432, "FIO_GPE_GEM_TCA_GET", 4, 36, 0, 0, gpe_gem_tca_get, dump_gpe_gem_tca_get),  /* nr 50 */
	GE(0x800c0433, "FIO_GPE_GEM_COUNTER_RESET", 12, 0, 0, gpe_gem_counter_reset, 0, dump_gpe_gem_counter_reset),  /* nr 51 */
	GE(0x20000434, "FIO_GPE_SCE_DBG_SESSION_START", 0, 0, sce_dbg_session_start, 0, 0, dump_sce_dbg_session_start),  /* nr 52 */
	/* The vendor's 7.5.1 row nr 53 carries sce_dbg_session_START and dump_sce_dbg_session_START (the row was
	 * copied from nr 52, only the id and the name edited), so the STOP ioctl opened a session and nothing but the text CLI could close
	 * one. Ours dispatches the stop function and its dump: a vendor bug, fixed. */
	GE(0x20000435, "FIO_GPE_SCE_DBG_SESSION_STOP", 0, 0, sce_dbg_session_stop, 0, 0, dump_sce_dbg_session_stop),  /* nr 53 */
	GE(0x80080436, "FIO_GPE_SCE_BREAK_SET", 8, 0, 0, sce_break_set, 0, dump_sce_break_set),  /* nr 54 */
	GE(0xc0080437, "FIO_GPE_SCE_BREAK_GET", 8, 8, 0, 0, sce_break_get, dump_sce_break_get),  /* nr 55 */
	GE(0x80080438, "FIO_GPE_SCE_BREAK_REMOVE", 8, 0, 0, sce_break_remove, 0, dump_sce_break_remove),  /* nr 56 */
	GE(0xc0040439, "FIO_GPE_SCE_BREAK", 4, 4, 0, 0, sce_break, dump_sce_break),  /* nr 57 */
	GE(0xc004043a, "FIO_GPE_SCE_SINGLE_STEP", 4, 4, 0, 0, sce_single_step, dump_sce_single_step),  /* nr 58 */
	GE(0x8004043b, "FIO_GPE_SCE_RUN", 4, 0, 0, sce_run, 0, dump_sce_run),  /* nr 59 */
	GE(0x8024043c, "FIO_GPE_SCE_DOWNLOAD", 36, 0, 0, gpe_sce_download, 0, dump_gpe_sce_download),  /* nr 60 */
	GE(0x8004043d, "FIO_GPE_SCE_RESTART_VM", 4, 0, 0, sce_restart_vm, 0, dump_sce_restart_vm),  /* nr 61 */
	GE(0x8004043e, "FIO_GPE_SCE_RUN_MASK", 4, 0, 0, sce_run_mask, 0, dump_sce_run_mask),  /* nr 62 */
	GE(0xc004043f, "FIO_GPE_SCE_BREAK_MASK", 4, 4, 0, 0, sce_break_mask, dump_sce_break_mask),  /* nr 63 */
	GE(0x401c0440, "FIO_GPE_SCE_STATUS_GET", 0, 28, 0, sce_status_get, 0, dump_sce_status_get),  /* nr 64 */
	GE(0x800c0441, "FIO_GPE_SCE_REGISTER_SET", 8, 0, 0, sce_reg_set, 0, dump_sce_reg_set),  /* nr 65 */
	GE(0xc00c0442, "FIO_GPE_SCE_REGISTER_GET", 8, 12, 0, 0, sce_reg_get, dump_sce_reg_get),  /* nr 66 */
	GE(0x800c0443, "FIO_GPE_SCE_MEMORY_SET", 8, 0, 0, sce_mem_set, 0, dump_sce_mem_set),  /* nr 67 */
	GE(0xc00c0444, "FIO_GPE_SCE_MEMORY_GET", 8, 12, 0, 0, sce_mem_get, dump_sce_mem_get),  /* nr 68 */
	GE(0x80340445, "FIO_GPE_LOW_LEVEL_MODULES_ENABLE", 52, 0, 0, gpe_low_level_modules_enable, 0, dump_gpe_low_level_modules_enable),  /* nr 69 */
	GE(0x80080446, "FIO_GPE_TOKEN_BUCKET_SHAPER_CREATE", 8, 0, 0, gpe_token_bucket_shaper_create, 0, dump_gpe_token_bucket_shaper_create),  /* nr 70 */
	GE(0x80080447, "FIO_GPE_TOKEN_BUCKET_SHAPER_DELETE", 8, 0, 0, gpe_token_bucket_shaper_delete, 0, dump_gpe_token_bucket_shaper_delete),  /* nr 71 */
	GE(0xc0080448, "FIO_GPE_TOKEN_BUCKET_SHAPER_GET", 4, 8, 0, 0, gpe_token_bucket_shaper_get, dump_gpe_token_bucket_shaper_get),  /* nr 72 */
	GE(0xc0280449, "FIO_GPE_TOKEN_BUCKET_SHAPER_STATUS_GET", 4, 40, 0, 0, gpe_token_bucket_shaper_status_get, dump_gpe_token_bucket_shaper_status_get),  /* nr 73 */
	GE(0xc00c044a, "FIO_GPE_EGRESS_QUEUE_GET", 4, 12, 0, 0, gpe_egress_queue_get, dump_gpe_egress_queue_get),  /* nr 74 */
	GE(0xc024044b, "FIO_GPE_SCHEDULER_GET", 4, 36, 0, 0, gpe_scheduler_get, dump_gpe_scheduler_get),  /* nr 75 */
	GE(0xc010044c, "FIO_GPE_SCHEDULER_STATUS_GET", 4, 16, 0, 0, gpe_scheduler_status_get, dump_gpe_scheduler_status_get),  /* nr 76 */
	GE(0x8018044d, "FIO_GPE_EGRESS_PORT_CREATE", 24, 0, 0, gpe_egress_port_create, 0, dump_gpe_egress_port_create),  /* nr 77 */
	GE(0xc018044e, "FIO_GPE_EGRESS_PORT_GET", 4, 24, 0, 0, gpe_egress_port_get, dump_gpe_egress_port_get),  /* nr 78 */
	GE(0x8008044f, "FIO_GPE_EGRESS_PORT_DELETE", 8, 0, 0, gpe_egress_port_delete, 0, dump_gpe_egress_port_delete),  /* nr 79 */
	GE(0xc0140450, "FIO_GPE_EGRESS_PORT_STATUS_GET", 4, 20, 0, 0, gpe_egress_port_status_get, dump_gpe_egress_port_status_get),  /* nr 80 */
	GE(0x80140451, "FIO_GPE_FLAT_EGRESS_PATH_CREATE", 20, 0, 0, gpe_flat_egress_path_create, 0, dump_gpe_flat_egress_path_create),  /* nr 81 */
	GE(0x40140452, "FIO_GPE_SHARED_BUFFER_CFG_GET", 0, 20, 0, gpe_shared_buffer_cfg_get, 0, dump_gpe_shared_buffer_cfg_get),  /* nr 82 */
	GE(0x80140453, "FIO_GPE_SHARED_BUFFER_CFG_SET", 20, 0, 0, gpe_shared_buffer_cfg_set, 0, dump_gpe_shared_buffer_cfg_set),  /* nr 83 */
	GE(0x80040454, "(((4U) << (((0+8)+8)+13)) | (((4)) << (0+8)) | (((0x54)) << 0) | (((((sizeof(uint32_t) == sizeof(uint32_t[1]) && sizeof(uint32_t) < (1 << 13)) ? sizeof(uint32_t) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 2, 0, 0, gpe_fsqm_check, 0, dump_gpe_fsqm_check),  /* nr 84 */
	GE(0xc1380455, "FIO_GPE_EGRESS_QUEUE_PATH_GET", 4, 312, 0, 0, gpe_egress_queue_path_get, dump_gpe_egress_queue_path_get),  /* nr 85 */
	GE(0x80980456, "FIO_GPE_IQM_GLOBAL_CFG_SET", 152, 0, 0, gpe_iqm_global_cfg_set, 0, dump_gpe_iqm_global_cfg_set),  /* nr 86 */
	GE(0x40980457, "FIO_GPE_IQM_GLOBAL_CFG_GET", 0, 152, 0, gpe_iqm_global_cfg_get, 0, dump_gpe_iqm_global_cfg_get),  /* nr 87 */
	GE(0x40100458, "FIO_GPE_IQM_GLOBAL_STATUS_GET", 0, 16, 0, gpe_iqm_global_status_get, 0, dump_gpe_iqm_global_status_get),  /* nr 88 */
	GE(0x401c0459, "FIO_GPE_TMU_GLOBAL_CFG_GET", 0, 28, 0, gpe_tmu_global_cfg_get, 0, dump_gpe_tmu_global_cfg_get),  /* nr 89 */
	GE(0x4044045a, "FIO_GPE_TMU_GLOBAL_STATUS_GET", 0, 68, 0, gpe_tmu_global_status_get, 0, dump_gpe_tmu_global_status_get),  /* nr 90 */
	GE(0xc01c045b, "FIO_GPE_INGRESS_QUEUE_STATUS_GET", 4, 28, 0, 0, gpe_ingress_queue_status_get, dump_gpe_ingress_queue_status_get),  /* nr 91 */
	GE(0x801c045c, "FIO_GPE_GEM_PORT_SET", 28, 0, 0, gpe_gem_port_set, 0, dump_gpe_gem_port_set),  /* nr 92 */
	GE(0x8024045d, "(((4U) << (((0+8)+8)+13)) | (((4)) << (0+8)) | (((0x5D)) << 0) | (((((sizeof(struct cop_download_cfg) == sizeof(struct cop_download_cfg[1]) && sizeof(struct cop_download_cfg) < (1 << 13)) ? sizeof(struct cop_download_cfg) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 36, 0, 0, gpe_cop_download, 0, dump_gpe_cop_download),  /* nr 93 */
	GE(0x801c045e, "FIO_GPE_ICTRLC_WRITE", 28, 0, 0, gpe_iqueue_write_debug, 0, dump_gpe_iqueue_write_debug),  /* nr 94 */
	GE(0xc800045f, "FIO_GPE_TR181_COUNTER_GET", 2048, 48, 0, 0, gpe_tr181_counter_get, dump_gpe_tr181_counter_get),  /* nr 95 */
	GE(0xc0180460, "FIO_GPE_PORT_INDEX_GET", 8, 24, 0, 0, gpe_port_index_get, dump_gpe_port_index_get),  /* nr 96 */
	GE(0x401c0461, "FIO_GPE_CAPABILITY_GET", 0, 28, 0, gpe_capability_get, 0, dump_gpe_capability_get),  /* nr 97 */
	GE(0x80040462, "FIO_GPE_EGRESS_PORT_ENABLE", 4, 0, 0, gpe_egress_port_enable, 0, dump_gpe_egress_port_enable),  /* nr 98 */
	GE(0x80040463, "FIO_GPE_EGRESS_PORT_DISABLE", 4, 0, 0, gpe_egress_port_disable, 0, dump_gpe_egress_port_disable),  /* nr 99 */
	GE(0x80680464, "FIO_GPE_DEBUG_INIT", 104, 0, 0, gpe_debug_init, 0, dump_gpe_debug_init),  /* nr 100 */
	GE(0xc0340465, "FIO_GPE_BRIDGE_PORT_COUNTER_GET", 12, 52, 0, 0, gpe_bridge_port_counter_get, dump_gpe_bridge_port_counter_get),  /* nr 101 */
	GE(0x802c0466, "FIO_GPE_BRIDGE_PORT_COUNTER_THRESHOLD_SET", 44, 0, 0, gpe_bridge_port_counter_threshold_set, 0, dump_gpe_bridge_port_counter_threshold_set),  /* nr 102 */
	GE(0xc02c0467, "FIO_GPE_BRIDGE_PORT_COUNTER_THRESHOLD_GET", 4, 44, 0, 0, gpe_bridge_port_counter_threshold_get, dump_gpe_bridge_port_counter_threshold_get),  /* nr 103 */
	GE(0xc02c0468, "FIO_GPE_BRIDGE_PORT_TCA_GET", 4, 44, 0, 0, gpe_bridge_port_tca_get, dump_gpe_bridge_port_tca_get),  /* nr 104 */
	GE(0x800c0469, "FIO_GPE_BRIDGE_PORT_COUNTER_RESET", 12, 0, 0, gpe_bridge_port_counter_reset, 0, dump_gpe_bridge_port_counter_reset),  /* nr 105 */
	GE(0xc00c046a, "FIO_GPE_SCE_COUNTER_GET", 8, 12, 0, 0, gpe_sce_counter_get, dump_gpe_sce_counter_get),  /* nr 106 */
	GE(0x8014046b, "FIO_GPE_TOD_PIN_CFG_SET", 20, 0, 0, gpe_tod_pin_cfg_set, 0, dump_gpe_tod_pin_cfg_set),  /* nr 107 */
	GE(0x4014046c, "FIO_GPE_TOD_PIN_CFG_GET", 0, 20, 0, gpe_tod_pin_cfg_get, 0, dump_gpe_tod_pin_cfg_get),  /* nr 108 */
	GE(0xc024046d, "FIO_GPE_GEM_TOTAL_COUNTER_GET", 4, 36, 0, 0, gpe_gem_total_counter_get, dump_gpe_gem_total_counter_get),  /* nr 109 */
	GE(0xc00c046e, "FIO_GPE_BRIDGE_TOTAL_COUNTER_GET", 4, 12, 0, 0, gpe_bridge_total_counter_get, dump_gpe_bridge_total_counter_get),  /* nr 110 */
	GE(0xc02c046f, "FIO_GPE_BRIDGE_PORT_TOTAL_COUNTER_GET", 4, 44, 0, 0, gpe_bridge_port_total_counter_get, dump_gpe_bridge_port_total_counter_get),  /* nr 111 */
	GE(0x80080470, "FIO_GPE_NTR_PIN_CFG_SET", 8, 0, 0, gpe_ntr_pin_cfg_set, 0, dump_gpe_ntr_pin_cfg_set),  /* nr 112 */
	GE(0x40080471, "FIO_GPE_NTR_PIN_CFG_GET", 0, 8, 0, gpe_ntr_pin_cfg_get, 0, dump_gpe_ntr_pin_cfg_get),  /* nr 113 */
	GE(0x20000472, "FIO_GPE_FTTDP_PAUSE_STATS_RESET", 0, 0, 0, 0, 0, dump_NULL),  /* nr 114 */
	GE(0x40040473, "FIO_GPE_FTTDP_PAUSE_STATS_GET", 0, 4, 0, 0, 0, dump_NULL),  /* nr 115 */
	GE(0xc02c0474, "FIO_GPE_ROUTER_PORT_TOTAL_COUNTER_GET", 4, 44, 0, 0, 0, dump_NULL),  /* nr 116 */
	GE(0x80140475, "FIO_GPE_FTTDP_IF_CFG_SET", 20, 0, 0, 0, 0, dump_NULL),  /* nr 117 */
	GE(0x40140476, "FIO_GPE_FTTDP_IF_CFG_GET", 0, 20, 0, 0, 0, dump_NULL),  /* nr 118 */
	GE(0x9f040477, "FIO_GPE_OMCI_WINDOW_SET", 7940, 0, 0, gpe_omci_window_set, 0, dump_gpe_omci_window_set),  /* nr 119 */
	GE(0x80040478, "FIO_GPE_OMCI_MT_ENABLE_SET", 4, 0, 0, gpe_omci_mt_enable_set, 0, dump_gpe_omci_mt_enable_set),  /* nr 120 */
	GE(0xc0040479, "FIO_GPE_FTTDP_DS_FLOW_SHAPER_GET", 4, 4, 0, 0, 0, dump_NULL),  /* nr 121 */
	GE(0x8008047a, "FIO_GPE_FTTDP_DS_FLOW_SHAPER_RATE_SET", 8, 0, 0, 0, 0, dump_NULL),  /* nr 122 */
	GE(0x4008047b, "FIO_GPE_FTTDP_DS_FLOW_SHAPER_RATE_GET", 0, 8, 0, 0, 0, dump_NULL),  /* nr 123 */
	GE(0x8008047c, "FIO_GPE_FTTDP_DS_FLOW_PAUSE_MASK_SET", 8, 0, 0, 0, 0, dump_NULL),  /* nr 124 */
	GE(0xc004047d, "FIO_GPE_FTTDP_DS_FLOW_PAUSE_MASK_GET", 4, 4, 0, 0, 0, dump_NULL),  /* nr 125 */
	GE(0x8008047e, "FIO_GPE_TOD_NMEA_CFG_SET", 8, 0, 0, gpe_tod_nmea_cfg_set, 0, dump_gpe_tod_nmea_cfg_set),  /* nr 126 */
	GE(0x4008047f, "FIO_GPE_TOD_NMEA_CFG_GET", 0, 8, 0, gpe_tod_nmea_cfg_get, 0, dump_gpe_tod_nmea_cfg_get),  /* nr 127 */
};
#pragma GCC diagnostic pop
const unsigned int gpe_function_table_size = ARRAY_SIZE(gpe_function_table);

/* Kept as the vendor's driver has it: the SECOND non-uniform GE cast in this file (the
   first is in gpe_function_table[], above). This file holds SIX
   onu_entry tables (common, ploam, gtc_func_tbl, gpe, gpe_table, lan) and GE is used in all
   six; exactly TWO produce a -Wcast-function-type diagnostic, so the other four
   are uniform pointer-to-pointer and need nothing. The one here is
     GE(0xc004051c, "FIO_GPE_AGING_TIME_GET", 4, 4, 0, 0, gpe_aging_time_get)  -- nr 28
   casting `(struct onu_device *, struct sce_aging_time *)` to the uniform
   onu_function2_t `(struct onu_device *, const void *, void *)`. Pointer to pointer, so it
   is inert on this ABI -- unlike slot 84's by-value uint16_t, whose full decode is in the
   comment on gpe_function_table[] above. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
const struct onu_entry gpe_table_function_table[] = {
	GE(0x80540500, "FIO_GPE_TABLE_ENTRY_SET", 84, 0, 0, gpe_table_entry_set, 0, dump_gpe_table_entry_set),  /* nr 0 */
	GE(0xc0540501, "FIO_GPE_TABLE_ENTRY_GET", 48, 84, 0, 0, gpe_table_entry_get, dump_gpe_table_entry_get),  /* nr 1 */
	GE(0x80540502, "FIO_GPE_TABLE_ENTRY_ADD", 84, 0, 0, gpe_table_entry_add, 0, dump_gpe_table_entry_add),  /* nr 2 */
	GE(0x80540503, "FIO_GPE_TABLE_ENTRY_DELETE", 84, 0, 0, gpe_table_entry_delete, 0, dump_gpe_table_entry_delete),  /* nr 3 */
	GE(0xc0540504, "FIO_GPE_TABLE_ENTRY_READ", 48, 84, 0, 0, gpe_table_entry_read, dump_gpe_table_entry_read),  /* nr 4 */
	GE(0x80540505, "FIO_GPE_TABLE_ENTRY_WRITE", 84, 0, 0, gpe_table_entry_write, 0, dump_gpe_table_entry_write),  /* nr 5 */
	GE(0xc0180506, "FIO_GPE_BRIDGE_PORT_CFG_GET", 4, 24, 0, 0, gpe_bridge_port_cfg_get, dump_gpe_bridge_port_cfg_get),  /* nr 6 */
	GE(0x80180507, "FIO_GPE_BRIDGE_PORT_CFG_SET", 24, 0, 0, gpe_bridge_port_cfg_set, 0, dump_gpe_bridge_port_cfg_set),  /* nr 7 */
	GE(0xc4140508, "FIO_GPE_EXT_VLAN_GET", 4, 1042, 0, 0, gpe_ext_vlan_get, dump_gpe_ext_vlan_get),  /* nr 8 */
	GE(0x84120509, "FIO_GPE_EXT_VLAN_SET", 1042, 0, 0, gpe_ext_vlan_set, 0, dump_gpe_ext_vlan_set),  /* nr 9 */
	GE(0xc020050a, "FIO_GPE_EXT_VLAN_DO", 32, 32, 0, 0, gpe_ext_vlan_do, dump_gpe_ext_vlan_do),  /* nr 10 */
	GE(0x8054050b, "FIO_GPE_FID_ADD", 84, 0, 0, gpe_fid_add, 0, dump_gpe_fid_add),  /* nr 11 */
	GE(0x8054050c, "FIO_GPE_FID_DELETE", 84, 0, 0, gpe_fid_delete, 0, dump_gpe_fid_delete),  /* nr 12 */
	GE(0x8030050d, "FIO_GPE_LONG_FWD_ADD", 48, 0, 0, gpe_long_fwd_add, 0, dump_gpe_long_fwd_add),  /* nr 13 */
	GE(0x8030050e, "FIO_GPE_LONG_FWD_DELETE", 48, 0, 0, gpe_long_fwd_delete, 0, dump_gpe_long_fwd_delete),  /* nr 14 */
	GE(0x8054050f, "(((4U) << (((0+8)+8)+13)) | (((5)) << (0+8)) | (((0xF)) << 0) | (((((sizeof(struct gpe_table_entry) == sizeof(struct gpe_table_entry[1]) && sizeof(struct gpe_table_entry) < (1 << 13)) ? sizeof(struct gpe_table_entry) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 84, 0, 0, gpe_cop_table0_read, 0, dump_gpe_cop_table0_read),  /* nr 15 */
	GE(0x80540510, "FIO_GPE_SHORT_FWD_ADD", 84, 0, 0, gpe_short_fwd_add, 0, dump_gpe_short_fwd_add),  /* nr 16 */
	GE(0x80540511, "FIO_GPE_SHORT_FWD_DELETE", 84, 0, 0, gpe_short_fwd_delete, 0, dump_gpe_short_fwd_delete),  /* nr 17 */
	GE(0x80080512, "(((4U) << (((0+8)+8)+13)) | (((5)) << (0+8)) | (((0x12)) << 0) | (((((sizeof(struct gpe_cop_tracing) == sizeof(struct gpe_cop_tracing[1]) && sizeof(struct gpe_cop_tracing) < (1 << 13)) ? sizeof(struct gpe_cop_tracing) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 84, 0, 0, gpe_cop_debug_set, 0, dump_gpe_cop_debug_set),  /* nr 18 */
	GE(0x80540513, "FIO_GPE_SHORT_FWD_RELEARN", 84, 0, 0, gpe_short_fwd_relearn, 0, dump_gpe_short_fwd_relearn),  /* nr 19 */
	GE(0x80200514, "FIO_GPE_EXT_VLAN_CUSTOM_SET", 84, 0, 0, gpe_ext_vlan_custom_set, 0, dump_gpe_ext_vlan_custom_set),  /* nr 20 */
	GE(0x80040515, "(((4U) << (((0+8)+8)+13)) | (((5)) << (0+8)) | (((0x15)) << 0) | (((((sizeof(uint32_t) == sizeof(uint32_t[1]) && sizeof(uint32_t) < (1 << 13)) ? sizeof(uint32_t) : __invalid_size_argument_for_IOC))) << ((0+8)+8)))", 84, 0, 0, gpe_cop_debug_server, 0, dump_gpe_cop_debug_server),  /* nr 21 */
	GE(0x80540516, "FIO_GPE_SHORT_FWD_FORWARD", 84, 0, 0, gpe_short_fwd_forward, 0, dump_gpe_short_fwd_forward),  /* nr 22 */
	GE(0x80540517, "FIO_GPE_TABLE_ENTRY_SEARCH", 84, 0, 0, gpe_table_entry_search, 0, dump_gpe_table_entry_search),  /* nr 23 */
	GE(0x80040518, "FIO_GPE_TABLE_REINIT", 4, 0, 0, gpe_table_reinit, 0, dump_gpe_table_reinit),  /* nr 24 */
	GE(0x80300519, "FIO_GPE_LONG_FWD_FORWARD", 48, 0, 0, gpe_long_fwd_forward, 0, dump_gpe_long_fwd_forward),  /* nr 25 */
	GE(0x4020051a, "FIO_GPE_EXT_VLAN_CUSTOM_GET", 0, 32, 0, gpe_ext_vlan_custom_get, 0, dump_gpe_ext_vlan_custom_get),  /* nr 26 */
	GE(0x8004051b, "FIO_GPE_AGING_TIME_SET", 4, 0, 0, gpe_aging_time_set, 0, dump_gpe_aging_time_set),  /* nr 27 */
	GE(0xc004051c, "FIO_GPE_AGING_TIME_GET", 4, 4, 0, 0, gpe_aging_time_get, dump_gpe_aging_time_get),  /* nr 28 */
	GE(0xc008051d, "FIO_GPE_AGE_GET", 84, 8, 0, 0, gpe_age_get, dump_gpe_age_get),  /* nr 29 */
	GE(0x8054051e, "FIO_GPE_AGE", 84, 0, 0, gpe_age, 0, dump_gpe_age),  /* nr 30 */
	GE(0x8004051f, "FIO_GPE_AGING_TIME_SET_DEBUG", 4, 0, 0, gpe_aging_time_set_debug, 0, dump_gpe_aging_time_set_debug),  /* nr 31 */
	GE(0x807c0520, "FIO_GPE_ACL_RULE_ADD", 124, 0, 0, gpe_acl_rule_add, 0, dump_gpe_acl_rule_add),  /* nr 32 */
	GE(0x80040521, "FIO_GPE_ACL_INIT", 4, 0, 0, gpe_acl_init, 0, dump_gpe_acl_init),  /* nr 33 */
	GE(0x800c0522, "FIO_GPE_ACL_FILTER_CFG_SET", 12, 0, 0, gpe_acl_filter_cfg_set, 0, dump_gpe_acl_filter_cfg_set),  /* nr 34 */
	GE(0xc00c0523, "FIO_GPE_ACL_FILTER_CFG_GET", 4, 12, 0, 0, gpe_acl_filter_cfg_get, dump_gpe_acl_filter_cfg_get),  /* nr 35 */
	GE(0x40b00524, "FIO_GPE_SCE_CONSTANTS_GET", 0, 176, 0, gpe_sce_constants_get, 0, dump_gpe_sce_constants_get),  /* nr 36 */
	GE(0x80b00525, "FIO_GPE_SCE_CONSTANTS_SET", 176, 0, 0, gpe_sce_constants_set, 0, dump_gpe_sce_constants_set),  /* nr 37 */
	GE(0x80120526, "FIO_GPE_SHORT_FWD_MAC_MC_PORT_ADD", 18, 0, 0, gpe_short_fwd_mac_mc_port_add, 0, dump_gpe_short_fwd_mac_mc_port_add),  /* nr 38 */
	GE(0x80120527, "FIO_GPE_SHORT_FWD_MAC_MC_PORT_DELETE", 18, 0, 0, gpe_short_fwd_mac_mc_port_delete, 0, dump_gpe_short_fwd_mac_mc_port_delete),  /* nr 39 */
	GE(0x801a0528, "FIO_GPE_SHORT_FWD_MAC_MC_PORT_MODIFY", 26, 0, 0, gpe_short_fwd_mac_mc_port_modify, 0, dump_gpe_short_fwd_mac_mc_port_modify),  /* nr 40 */
	GE(0xc0040529, "FIO_GPE_VLAN_FID_ADD", 4, 4, 0, 0, gpe_vlan_fid_add, dump_gpe_vlan_fid_add),  /* nr 41 */
	GE(0xc004052a, "FIO_GPE_VLAN_FID_GET", 4, 4, 0, 0, gpe_vlan_fid_get, dump_gpe_vlan_fid_get),  /* nr 42 */
	GE(0x8004052b, "FIO_GPE_VLAN_FID_DELETE", 4, 0, 0, gpe_vlan_fid_delete, 0, dump_gpe_vlan_fid_delete),  /* nr 43 */
	GE(0x8014052c, "FIO_GPE_SHORT_FWD_IPV4_MC_PORT_ADD", 20, 0, 0, gpe_short_fwd_ipv4_mc_port_add, 0, dump_gpe_short_fwd_ipv4_mc_port_add),  /* nr 44 */
	GE(0x8014052d, "FIO_GPE_SHORT_FWD_IPV4_MC_PORT_DELETE", 20, 0, 0, gpe_short_fwd_ipv4_mc_port_delete, 0, dump_gpe_short_fwd_ipv4_mc_port_delete),  /* nr 45 */
	GE(0x801c052e, "FIO_GPE_SHORT_FWD_IPV4_MC_PORT_MODIFY", 28, 0, 0, gpe_short_fwd_ipv4_mc_port_modify, 0, dump_gpe_short_fwd_ipv4_mc_port_modify),  /* nr 46 */
	GE(0xc014052f, "FIO_GPE_SHORT_FWD_IPV4_MC_PORT_ACTIVITY_GET", 20, 20, 0, 0, gpe_short_fwd_ipv4_mc_port_activity_get, dump_gpe_short_fwd_ipv4_mc_port_activity_get),  /* nr 47 */
	GE(0x80c00530, "FIO_GPE_SHORT_FWD_IPV4_MC_FILTER_ADD", 192, 0, 0, gpe_short_fwd_ipv4_mc_filter_add, 0, dump_gpe_short_fwd_ipv4_mc_filter_add),  /* nr 48 */
	GE(0x20000531, "FIO_GPE_FWD_TABLES_CLEANUP", 0, 0, gpe_fwd_tables_cleanup, 0, 0, dump_gpe_fwd_tables_cleanup),  /* nr 49 */
	GE(0x800c0532, "FIO_GPE_VLAN_MODE_SET", 12, 0, 0, gpe_vlan_mode_set, 0, dump_gpe_vlan_mode_set),  /* nr 50 */
	GE(0xc00c0533, "FIO_GPE_VLAN_MODE_GET", 8, 12, 0, 0, gpe_vlan_mode_get, dump_gpe_vlan_mode_get),  /* nr 51 */
	GE(0x80100534, "FIO_GPE_GEM_LOOP_CFG_SET", 16, 0, 0, gpe_gem_loop_cfg_set, 0, dump_gpe_gem_loop_cfg_set),  /* nr 52 */
	GE(0xc0100735, "FIO_GPE_GEM_LOOP_CFG_GET", 4, 16, 0, 0, gpe_gem_loop_cfg_get, dump_gpe_gem_loop_cfg_get),  /* nr 53 */
	GE(0x80200536, "FIO_GPE_LONG_FWD_IPV6_MC_PORT_ADD", 32, 0, 0, gpe_long_fwd_ipv6_mc_port_add, 0, dump_gpe_long_fwd_ipv6_mc_port_add),  /* nr 54 */
	GE(0x80200537, "FIO_GPE_LONG_FWD_IPV6_MC_PORT_DELETE", 32, 0, 0, gpe_long_fwd_ipv6_mc_port_delete, 0, dump_gpe_long_fwd_ipv6_mc_port_delete),  /* nr 55 */
	GE(0x80240538, "FIO_GPE_LONG_FWD_IPV6_MC_PORT_MODIFY", 36, 0, 0, gpe_long_fwd_ipv6_mc_port_modify, 0, dump_gpe_long_fwd_ipv6_mc_port_modify),  /* nr 56 */
	GE(0x80cc0539, "FIO_GPE_LONG_FWD_IPV6_MC_FILTER_ADD", 204, 0, 0, gpe_long_fwd_ipv6_mc_filter_add, 0, dump_gpe_long_fwd_ipv6_mc_filter_add),  /* nr 57 */
	GE(0xc020053a, "FIO_GPE_LONG_FWD_IPV6_MC_PORT_ACTIVITY_GET", 32, 32, 0, 0, gpe_long_fwd_ipv6_mc_port_activity_get, dump_gpe_long_fwd_ipv6_mc_port_activity_get),  /* nr 58 */
	GE(0x8008053b, "FIO_GPE_VINAX_TAG_CFG_SET", 8, 0, 0, gpe_vinax_tag_cfg_set, 0, dump_gpe_vinax_tag_cfg_set),  /* nr 59 */
	GE(0xc008053c, "FIO_GPE_VINAX_TAG_CFG_GET", 4, 8, 0, 0, gpe_vinax_tag_cfg_get, dump_gpe_vinax_tag_cfg_get),  /* nr 60 */
	GE(0xc058053d, "FIO_GPE_NAPT_ADD", 0, 0, 0, 0, 0, dump_NULL),  /* nr 61 */
	GE(0x803c053e, "FIO_GPE_NAPT_DELETE", 0, 0, 0, 0, 0, dump_NULL),  /* nr 62 */
	GE(0xc040053f, "FIO_GPE_NAPT_STATUS_GET", 0, 0, 0, 0, 0, dump_NULL),  /* nr 63 */
	GE(0xc00a0540, "FIO_GPE_MAC_FILTER_ADD", 10, 8, 0, 0, gpe_mac_filter_add, dump_gpe_mac_filter_add),  /* nr 64 */
	GE(0xc00a0541, "FIO_GPE_MAC_FILTER_DELETE", 10, 8, 0, 0, gpe_mac_filter_delete, dump_gpe_mac_filter_delete),  /* nr 65 */
	GE(0x800a0542, "FIO_GPE_MAC_FILTER_SET", 10, 0, 0, gpe_mac_filter_set, 0, dump_gpe_mac_filter_set),  /* nr 66 */
	GE(0x80140543, "FIO_GPE_EXCEPTION_QUEUE_CFG_SET", 20, 0, 0, gpe_exception_queue_cfg_set, 0, dump_gpe_exception_queue_cfg_set),  /* nr 67 */
	GE(0xc0140544, "FIO_GPE_EXCEPTION_QUEUE_CFG_GET", 4, 20, 0, 0, gpe_exception_queue_cfg_get, dump_gpe_exception_queue_cfg_get),  /* nr 68 */
	GE(0x800c0545, "FIO_GPE_ANI_EXCEPTION_CFG_SET", 12, 0, 0, gpe_ani_exception_cfg_set, 0, dump_gpe_ani_exception_cfg_set),  /* nr 69 */
	GE(0xc00c0546, "FIO_GPE_ANI_EXCEPTION_CFG_GET", 4, 12, 0, 0, gpe_ani_exception_cfg_get, dump_gpe_ani_exception_cfg_get),  /* nr 70 */
	GE(0x80100547, "FIO_GPE_LAN_EXCEPTION_CFG_SET", 16, 0, 0, gpe_lan_exception_cfg_set, 0, dump_gpe_lan_exception_cfg_set),  /* nr 71 */
	GE(0xc0100548, "FIO_GPE_LAN_EXCEPTION_CFG_GET", 4, 16, 0, 0, gpe_lan_exception_cfg_get, dump_gpe_lan_exception_cfg_get),  /* nr 72 */
	GE(0x800c0549, "FIO_GPE_EXCEPTION_PROFILE_CFG_SET", 12, 0, 0, gpe_exception_profile_cfg_set, 0, dump_gpe_exception_profile_cfg_set),  /* nr 73 */
	GE(0xc00c054a, "FIO_GPE_EXCEPTION_PROFILE_CFG_GET", 4, 12, 0, 0, gpe_exception_profile_cfg_get, dump_gpe_exception_profile_cfg_get),  /* nr 74 */
	GE(0x8014054b, "FIO_GPE_PARSER_CFG_SET", 20, 0, 0, gpe_parser_cfg_set, 0, dump_gpe_parser_cfg_set),  /* nr 75 */
	GE(0x4014054c, "FIO_GPE_PARSER_CFG_GET", 0, 20, 0, gpe_parser_cfg_get, 0, dump_gpe_parser_cfg_get),  /* nr 76 */
	GE(0x8090054d, "FIO_GPE_ETHERTYPE_FILTER_CFG_SET", 144, 0, 0, gpe_ethertype_filter_cfg_set, 0, dump_gpe_ethertype_filter_cfg_set),  /* nr 77 */
	GE(0xc090054e, "FIO_GPE_ETHERTYPE_FILTER_CFG_GET", 4, 144, 0, 0, gpe_ethertype_filter_cfg_get, dump_gpe_ethertype_filter_cfg_get),  /* nr 78 */
	GE(0xc008054f, "FIO_GPE_SCE_VERSION_GET", 4, 8, 0, 0, gpe_sce_version_get, dump_gpe_sce_version_get),  /* nr 79 */
	GE(0xc0100550, "FIO_GPE_IPV6_REDUCTION_USE", 16, 8, 0, 0, gpe_ipv6_reduction_use, dump_gpe_ipv6_reduction_use),  /* nr 80 */
	GE(0xc0100551, "FIO_GPE_IPV6_REDUCTION_UNUSE", 16, 8, 0, 0, gpe_ipv6_reduction_unuse, dump_gpe_ipv6_reduction_unuse),  /* nr 81 */
	GE(0x800c0552, "FIO_GPE_VLAN_METER_ENABLE", 12, 0, 0, gpe_vlan_meter_enable, 0, dump_gpe_vlan_meter_enable),  /* nr 82 */
	GE(0x800c0553, "FIO_GPE_VLAN_METER_DISABLE", 12, 0, 0, gpe_vlan_meter_disable, 0, dump_gpe_vlan_meter_disable),  /* nr 83 */
	GE(0xc0100554, "FIO_GPE_ROUTER_PORT_ADD", 0, 0, 0, 0, 0, dump_NULL),  /* nr 84 */
	GE(0xc0100555, "FIO_GPE_ROUTER_PORT_DELETE", 0, 0, 0, 0, 0, dump_NULL),  /* nr 85 */
	GE(0x80010556, "FIO_GPE_ROUTER_PORT_INDEX_DELETE", 0, 0, 0, 0, 0, dump_NULL),  /* nr 86 */
	GE(0xc0040557, "FIO_GPE_VLAN_SEGMENT_CREATE", 4, 4, 0, 0, gpe_vlan_segment_create, dump_gpe_vlan_segment_create),  /* nr 87 */
	GE(0x80040558, "FIO_GPE_VLAN_SEGMENT_DELETE", 4, 0, 0, gpe_vlan_segment_delete, 0, dump_gpe_vlan_segment_delete),  /* nr 88 */
	GE(0xc0100559, "FIO_GPE_VLAN_ENTRY_ADD", 16, 4, 0, 0, gpe_vlan_entry_add, dump_gpe_vlan_entry_add),  /* nr 89 */
	GE(0xc010055a, "FIO_GPE_VLAN_ENTRY_REMOVE", 16, 4, 0, 0, gpe_vlan_entry_remove, dump_gpe_vlan_entry_remove),  /* nr 90 */
	GE(0xc118055b, "FIO_GPE_VLAN_TAGGING_FILTER_CREATE", 280, 4, 0, 0, gpe_vlan_tagging_filter_create, dump_gpe_vlan_tagging_filter_create),  /* nr 91 */
	GE(0x8004055c, "FIO_GPE_VLAN_TAGGING_FILTER_DELETE", 4, 0, 0, gpe_vlan_tagging_filter_delete, 0, dump_gpe_vlan_tagging_filter_delete),  /* nr 92 */
	GE(0x800c055d, "FIO_GPE_VLAN_SEGMENT_MAP_SET", 12, 0, 0, gpe_vlan_segment_map_set, 0, dump_gpe_vlan_segment_map_set),  /* nr 93 */
	GE(0xc00c055e, "FIO_GPE_VLAN_SEGMENT_MAP_GET", 4, 12, 0, 0, gpe_vlan_segment_map_get, dump_gpe_vlan_segment_map_get),  /* nr 94 */
	GE(0x8008055f, "FIO_GPE_ACL_LAYOUT_CFG_SET", 8, 0, 0, gpe_acl_layout_cfg_set, 0, dump_gpe_acl_layout_cfg_set),  /* nr 95 */
	GE(0xc0080560, "FIO_GPE_ACL_LAYOUT_CFG_GET", 4, 8, 0, 0, gpe_acl_layout_cfg_get, dump_gpe_acl_layout_cfg_get),  /* nr 96 */
	GE(0x80080561, "FIO_GPE_ENQUEUE_ENABLE_SET", 8, 0, 0, gpe_enqueue_enable_set, 0, dump_gpe_enqueue_enable_set),  /* nr 97 */
	GE(0xc0080562, "FIO_GPE_ENQUEUE_ENABLE_GET", 4, 8, 0, 0, gpe_enqueue_enable_get, dump_gpe_enqueue_enable_get),  /* nr 98 */
	GE(0xc1180563, "FIO_GPE_VLAN_TAGGING_FILTER_GET", 4, 280, 0, 0, gpe_vlan_tagging_filter_get, dump_gpe_vlan_tagging_filter_get),  /* nr 99 */
	GE(0x81180564, "FIO_GPE_VLAN_TAGGING_FILTER_SET", 280, 0, 0, gpe_vlan_tagging_filter_set, 0, dump_gpe_vlan_tagging_filter_set),  /* nr 100 */
};
#pragma GCC diagnostic pop
const unsigned int gpe_table_function_table_size = ARRAY_SIZE(gpe_table_function_table);

const struct onu_entry lan_function_table[] = {
	GE(0x20000700, "FIO_LAN_INIT", 0, 0, lan_init, 0, 0, dump_lan_init),  /* nr 0 */
	/* the 16-B wire is struct lan_cfg_751, marshalled by the _751 pair -- the 4.5.0 20-B struct
	   lan_cfg copied 16 B at a time would put every word in the wrong place. */
	GE(0x80100701, "FIO_LAN_CFG_SET", 16, 0, 0, lan_cfg_set_751, 0, dump_lan_cfg_set),  /* nr 1 */
	GE(0x40100702, "FIO_LAN_CFG_GET", 0, 16, 0, lan_cfg_get_751, 0, dump_lan_cfg_get),  /* nr 2 */
	/* THIS is the LIVE dispatch table -- onu_ioctl()
	   in drv_onu_linux.c walks lan_function_table (the 4.5.0 TE*() table in
	   drv_onu_lan.c was never dispatched and is deleted). omcid's 52-B request
	   must be translated in BOTH directions: parsed as the 40-B 4.5.0 struct,
	   its "is this port configured" gate (wire +0x10 = mode) reads
	   flow_control_mode = 0 ("lan port 0 isn't configured yet, skip
	   configuration") and the SET direction fails ("lan port cfg set error -6008"). */
	GE(0x80340703, "FIO_LAN_PORT_CFG_SET", 52, 0, 0, lan_port_cfg_set_751, 0, dump_lan_port_cfg_set),  /* nr 3 */
	GE(0xc0340704, "FIO_LAN_PORT_CFG_GET", 4, 52, 0, 0, lan_port_cfg_get_751, dump_lan_port_cfg_get),  /* nr 4 */
	GE(0x80040705, "FIO_LAN_PORT_ENABLE", 4, 0, 0, lan_port_enable, 0, dump_lan_port_enable),  /* nr 5 */
	GE(0x80040706, "FIO_LAN_PORT_DISABLE", 4, 0, 0, lan_port_disable, 0, dump_lan_port_disable),  /* nr 6 */
	GE(0x80200707, "FIO_LAN_LOOP_CFG_SET", 32, 0, 0, lan_loop_cfg_set, 0, dump_lan_loop_cfg_set),  /* nr 7 */
	GE(0xc0200708, "FIO_LAN_LOOP_CFG_GET", 4, 32, 0, 0, lan_loop_cfg_get, dump_lan_loop_cfg_get),  /* nr 8 */
	GE(0xc0140709, "FIO_LAN_PORT_STATUS_GET", 4, 20, 0, 0, lan_port_status_get, dump_lan_port_status_get),  /* nr 9 */
	GE(0xc180070a, "FIO_LAN_COUNTER_GET", 16, 384, 0, 0, lan_counter_get, dump_lan_counter_get),  /* nr 10 */
	GE(0x8010070b, "FIO_LAN_COUNTER_RESET", 16, 0, 0, lan_counter_reset, 0, dump_lan_counter_reset),  /* nr 11 */
	GE(0x8174070c, "FIO_LAN_COUNTER_THRESHOLD_SET", 372, 0, 0, lan_counter_threshold_set, 0, dump_lan_counter_threshold_set),  /* nr 12 */
	GE(0xc174070d, "FIO_LAN_COUNTER_THRESHOLD_GET", 4, 372, 0, 0, lan_counter_threshold_get, dump_lan_counter_threshold_get),  /* nr 13 */
	GE(0xc174070e, "FIO_LAN_TCA_GET", 4, 372, 0, 0, lan_tca_get, dump_lan_tca_get),  /* nr 14 */
	GE(0x8018070f, "FIO_WOL_CFG_SET", 24, 0, 0, wol_cfg_set, 0, dump_wol_cfg_set),  /* nr 15 */
	GE(0xc0180710, "FIO_WOL_CFG_GET", 4, 24, 0, 0, wol_cfg_get, dump_wol_cfg_get),  /* nr 16 */
	GE(0xc0080711, "FIO_WOL_STATUS_GET", 4, 8, 0, 0, wol_status_get, dump_wol_status_get),  /* nr 17 */
	GE(0xc0020712, "FIO_MDIO_DATA_READ", 2, 2, 0, 0, mdio_data_read, dump_mdio_data_read),  /* nr 18 */
	GE(0x80040713, "FIO_MDIO_DATA_WRITE", 4, 0, 0, mdio_data_write, 0, dump_mdio_data_write),  /* nr 19 */
	GE(0x80040714, "FIO_MDIO_ENABLE", 4, 0, 0, mdio_enable, 0, dump_mdio_enable),  /* nr 20 */
	GE(0x80040715, "FIO_MDIO_DISABLE", 4, 0, 0, mdio_disable, 0, dump_mdio_disable),  /* nr 21 */
	GE(0x80800716, "FIO_LAN_GPHY_FIRMWARE_DOWNLOAD", 128, 0, 0, lan_gphy_firmware_download, 0, dump_lan_gphy_firmware_download),  /* nr 22 */
	GE(0xc0040717, "FIO_MMD_DATA_READ", 4, 2, 0, 0, mmd_data_read, dump_mmd_data_read),  /* nr 23 */
	GE(0x80060718, "FIO_MMD_DATA_WRITE", 6, 0, 0, mmd_data_write, 0, dump_mmd_data_write),  /* nr 24 */
	GE(0x80240719, "FIO_LAN_PORT_CAPABILITY_CFG_SET", 36, 0, 0, lan_port_capability_cfg_set, 0, dump_lan_port_capability_cfg_set),  /* nr 25 */
	GE(0xc024071a, "FIO_LAN_PORT_CAPABILITY_CFG_GET", 4, 36, 0, 0, lan_port_capability_cfg_get, dump_lan_port_capability_cfg_get),  /* nr 26 */
	GE(0xc03c071b, "FIO_LAN_PORT_LPI_STATUS_GET", 4, 60, 0, 0, lan_port_lpi_status_get, dump_lan_port_lpi_status_get),  /* nr 27 */
	GE(0x8018071c, "FIO_LAN_PORT_COMMON_LED_CFG_SET", 24, 0, 0, lan_port_common_led_cfg_set, 0, dump_lan_port_common_led_cfg_set),  /* nr 28 */
	GE(0xc018071d, "FIO_LAN_PORT_COMMON_LED_CFG_GET", 4, 24, 0, 0, lan_port_common_led_cfg_get, dump_lan_port_common_led_cfg_get),  /* nr 29 */
	GE(0x8018071e, "FIO_LAN_PORT_INDIVIDUAL_LED_CFG_SET", 24, 0, 0, lan_port_individual_led_cfg_set, 0, dump_lan_port_individual_led_cfg_set),  /* nr 30 */
	GE(0xc018071f, "FIO_LAN_PORT_INDIVIDUAL_LED_CFG_GET", 8, 24, 0, 0, lan_port_individual_led_cfg_get, dump_lan_port_individual_led_cfg_get),  /* nr 31 */
	GE(0x800a0720, "FIO_LAN_PORT_MAC_CFG_SET", 10, 0, 0, lan_port_mac_cfg_set, 0, dump_lan_port_mac_cfg_set),  /* nr 32 */
	GE(0xc00a0721, "FIO_LAN_PORT_MAC_CFG_GET", 4, 10, 0, 0, lan_port_mac_cfg_get, dump_lan_port_mac_cfg_get),  /* nr 33 */
	GE(0x80040722, "FIO_LAN_PORT_MAC_ENABLE", 4, 0, 0, lan_port_mac_enable, 0, dump_lan_port_mac_enable),  /* nr 34 */
	GE(0x80040723, "FIO_LAN_PORT_MAC_DISABLE", 4, 0, 0, lan_port_mac_disable, 0, dump_lan_port_mac_disable),  /* nr 35 */
	GE(0xc1740724, "FIO_LAN_TOTAL_COUNTER_GET", 4, 372, 0, 0, lan_total_counter_get, dump_lan_total_counter_get),  /* nr 36 */
	GE(0x80080725, "FIO_LAN_PORT_802_1X_AUTH_CFG_SET", 8, 0, 0, lan_port_802_1x_auth_cfg_set, 0, dump_lan_port_802_1x_auth_cfg_set),  /* nr 37 */
	GE(0xc0080726, "FIO_LAN_PORT_802_1X_AUTH_CFG_GET", 4, 8, 0, 0, lan_port_802_1x_auth_cfg_get, dump_lan_port_802_1x_auth_cfg_get),  /* nr 38 */
	GE(0x800c0727, "FIO_LAN_PORT_LOOP_DETECTION_CFG_SET", 12, 0, 0, lan_port_loop_detection_cfg_set, 0, dump_lan_port_loop_detection_cfg_set),  /* nr 39 */
	GE(0xc00c0728, "FIO_LAN_PORT_LOOP_DETECTION_CFG_GET", 4, 12, 0, 0, lan_port_loop_detection_cfg_get, dump_lan_port_loop_detection_cfg_get),  /* nr 40 */
	GE(0x80080729, "FIO_LAN_PORT_LOOP_DETECTION_PACKET_SEND", 8, 0, 0, lan_port_loop_detection_packet_send, 0, dump_lan_port_loop_detection_packet_send),  /* nr 41 */
	GE(0x8007072a, "FIO_LAN_PAUSE_MAC_CFG_SET", 7, 0, 0, lan_pause_mac_cfg_set, 0, dump_lan_pause_mac_cfg_set),  /* nr 42 */
	GE(0x4007072b, "FIO_LAN_PAUSE_MAC_CFG_GET", 0, 7, 0, lan_pause_mac_cfg_get, 0, dump_lan_pause_mac_cfg_get),  /* nr 43 */
	GE(0x8020072c, "FIO_LAN_PORT_OAM_CFM_CFG_SET", 0, 0, 0, 0, 0, dump_NULL),  /* nr 44 */
	GE(0xc020072d, "FIO_LAN_PORT_OAM_CFM_CFG_GET", 0, 0, 0, 0, 0, dump_NULL),  /* nr 45 */
	GE(0x8008042e, "FIO_LAN_SYNCE_PIN_CFG_SET", 8, 0, 0, lan_synce_pin_cfg_set, 0, dump_lan_synce_pin_cfg_set),  /* nr 46 */
	GE(0x4008042f, "FIO_LAN_SYNCE_PIN_CFG_GET", 0, 8, 0, lan_synce_pin_cfg_get, 0, dump_lan_synce_pin_cfg_get),  /* nr 47 */
	GE(0x80080430, "FIO_LAN_SYNCE_CFG_SET", 8, 0, 0, lan_synce_cfg_set, 0, dump_lan_synce_cfg_set),  /* nr 48 */
	GE(0x40080431, "FIO_LAN_SYNCE_CFG_GET", 0, 8, 0, lan_synce_cfg_get, 0, dump_lan_synce_cfg_get),  /* nr 49 */
	GE(0x40040432, "FIO_LAN_SYNCE_STATUS_GET", 0, 4, 0, lan_synce_status_get, 0, dump_lan_synce_status_get),  /* nr 50 */
	GE(0x800a0733, "FIO_LAN_PORT_LCT_VLAN_CFG_SET", 10, 0, 0, lan_port_lct_vlan_cfg_set, 0, dump_lan_port_lct_vlan_cfg_set),  /* nr 51 */
	GE(0xc00a0734, "FIO_LAN_PORT_LCT_VLAN_CFG_GET", 4, 10, 0, 0, lan_port_lct_vlan_cfg_get, dump_lan_port_lct_vlan_cfg_get),  /* nr 52 */
	GE(0x800c0735, "FIO_LAN_PORT_NETDEV_INIT_CFG_SET", 12, 0, 0, lan_netdev_init_cfg_set, 0, dump_lan_netdev_init_cfg_set),  /* nr 53 */
	GE(0xc00c0736, "FIO_LAN_PORT_NETDEV_INIT_CFG_GET", 4, 12, 0, 0, lan_netdev_init_cfg_get, dump_lan_netdev_init_cfg_get),  /* nr 54 */
	GE(0x20000737, "FIO_LAN_NETDEV_OS_INIT", 0, 0, lan_netdev_os_init, 0, 0, dump_lan_netdev_os_init),  /* nr 55 */
};
const unsigned int lan_function_table_size = ARRAY_SIZE(lan_function_table);
