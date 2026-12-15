/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
/* The 7.5.1 ioctl ABI: the function-table entry macro, which carries each command's literal 7.5.1 ioctl id, and the
 * declarations of the handlers of the commands new in 7.5.1 and of the PSM table. */
#ifndef _DRV_ONU_ABI751_H
#define _DRV_ONU_ABI751_H

#include "drv_onu_api.h"
#include "drv_onu_error.h"

#ifndef PSM_MAGIC
#define PSM_MAGIC 8
#endif

#ifdef INCLUDE_DEBUG_SUPPORT
#  ifdef INCLUDE_CLI_DUMP_SUPPORT
#    define GE(id, nm, si, so, p0, p1, p2, d) \
        {(id), (nm), (si), (so), (onu_function0_t)(p0), (onu_function1_t)(p1), (onu_function2_t)(p2), (onu_dump_function_t)(d)}
#  else
#    define GE(id, nm, si, so, p0, p1, p2, d) \
        {(id), (nm), (si), (so), (onu_function0_t)(p0), (onu_function1_t)(p1), (onu_function2_t)(p2)}
#  endif
#else
#  ifdef INCLUDE_CLI_DUMP_SUPPORT
#    define GE(id, nm, si, so, p0, p1, p2, d) \
        {(id), (si), (so), (onu_function0_t)(p0), (onu_function1_t)(p1), (onu_function2_t)(p2), (onu_dump_function_t)(d)}
#  else
#    define GE(id, nm, si, so, p0, p1, p2, d) \
        {(id), (si), (so), (onu_function0_t)(p0), (onu_function1_t)(p1), (onu_function2_t)(p2)}
#  endif
#endif

/* the handlers of the commands new in 7.5.1 (drv_onu_abi751_stubs.c, drv_onu_gpe.c and the subsystem files) */
enum onu_errorcode gpe_fwd_tables_cleanup(struct onu_device *p_dev);
enum onu_errorcode lan_netdev_os_init(struct onu_device *p_dev);
enum onu_errorcode psm_fsm_disable(struct onu_device *p_dev);
enum onu_errorcode psm_fsm_enable(struct onu_device *p_dev);
enum onu_errorcode sce_dbg_session_start(struct onu_device *p_dev);
enum onu_errorcode sce_dbg_session_stop(struct onu_device *p_dev);
enum onu_errorcode gpe_acl_filter_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_acl_init(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_acl_layout_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_acl_rule_add(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_enqueue_enable_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_gem_loop_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_long_fwd_ipv6_mc_filter_add(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_long_fwd_ipv6_mc_port_add(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_long_fwd_ipv6_mc_port_delete(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_long_fwd_ipv6_mc_port_modify(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_mac_filter_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_ntr_pin_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_ntr_pin_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_omci_mt_enable_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_omci_window_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_short_fwd_ipv4_mc_filter_add(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_tod_nmea_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_tod_nmea_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_tod_pin_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_tod_pin_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_tod_status_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_tod_sync_status_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vinax_tag_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vlan_meter_disable(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vlan_meter_enable(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vlan_mode_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vlan_segment_delete(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vlan_segment_map_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vlan_tagging_filter_delete(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_vlan_tagging_filter_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode gtc_total_counter_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gtc_total_counter_reset(struct onu_device *p_dev, void *buf);
enum onu_errorcode gtc_watchdog_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gtc_watchdog_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_netdev_init_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_pause_mac_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_pause_mac_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_802_1x_auth_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_common_led_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_individual_led_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_lct_vlan_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_loop_detection_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_loop_detection_packet_send(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_mac_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_mac_disable(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_port_mac_enable(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_aging_time_modify_apply(struct onu_device *p_dev, uint32_t aging_time);
extern uint32_t gpe_aging_time_stored;


struct gpe_table_entry;
enum onu_errorcode general_add(struct onu_device *p_dev, struct gpe_table_entry *in,
				uint32_t hash_id, uint32_t table_id);
enum onu_errorcode general_delete(struct onu_device *p_dev, struct gpe_table_entry *in,
				   uint32_t hash_id, uint32_t table_id, const uint32_t *rb_expect);
enum onu_errorcode short_fwd_row_delete(struct onu_device *p_dev,
					const struct gpe_table_entry *row);

enum onu_errorcode lan_synce_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_synce_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_synce_pin_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_synce_pin_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode lan_synce_status_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_asc0_pin_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_asc0_pin_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_los_pin_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_los_pin_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_portmap_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_portmap_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_rar_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode onu_rar_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode ploam_fsm_active_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode ploam_fsm_active_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_counter_reset(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_cfg_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_cfg_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_event_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_event_mask_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_event_mask_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_event_set(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_state_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_fsm_time_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode psm_total_counter_get(struct onu_device *p_dev, void *buf);
enum onu_errorcode gpe_acl_filter_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_acl_layout_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_bridge_port_total_counter_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_bridge_total_counter_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_enqueue_enable_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_gem_loop_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_gem_total_counter_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_ipv6_reduction_unuse(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_ipv6_reduction_use(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_long_fwd_ipv6_mc_port_activity_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_mac_filter_add(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_mac_filter_delete(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_meter_block_create(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_short_fwd_ipv4_mc_port_activity_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vinax_tag_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vlan_entry_add(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vlan_entry_remove(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vlan_mode_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vlan_segment_create(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vlan_segment_map_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vlan_tagging_filter_create(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode gpe_vlan_tagging_filter_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_netdev_init_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_port_802_1x_auth_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_port_common_led_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_port_individual_led_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_port_lct_vlan_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_port_loop_detection_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_port_lpi_status_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_port_mac_cfg_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode lan_total_counter_get(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode onu_ssb_check(struct onu_device *p_dev, const void *in, void *out);
enum onu_errorcode psm_counter_get(struct onu_device *p_dev, const void *in, void *out);

/* magic-8 PSM table (new in 7.5.1) */
extern const struct onu_entry psm_func_tbl[];
extern const unsigned int psm_func_tbl_size;

#endif /* _DRV_ONU_ABI751_H */
