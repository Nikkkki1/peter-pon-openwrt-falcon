/******************************************************************************

                               Copyright (c) 2011
                            Lantiq Deutschland GmbH

  For licensing information, see the file 'LICENSE' in the root folder of
  this software module.

******************************************************************************/

#include "drv_onu_std_defs.h"
#include "drv_onu_error.h"
#include "drv_onu_interface.h"
#include "drv_onu_api.h"
#include "drv_onu_common_interface.h"
#include "drv_onu_ploam_interface.h"
#include "drv_onu_ploam_api.h"
#include "drv_onu_gtc_interface.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_interface.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_interface.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_lan_interface.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"


#ifdef INCLUDE_CLI_DUMP_SUPPORT

/** \addtogroup ONU_CLI_DUMP_COMMANDS
   @{
*/

int dump_onu_event_enable_set(char *p_out, const void *p_data_in)
{
	const struct onu_event_mask *param = p_data_in;

	return sprintf(p_out, "onu_event_enable_set %u%s", param->val, ONU_CRLF);
}

int dump_onu_event_enable_get(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_event_enable_get" ONU_CRLF);
}

int dump_NULL(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_onu_reset(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_reset" ONU_CRLF);
}

int dump_gpe_table_reinit(char *p_out, const void *p_data_in)
{
	return 0;
}

static int dump_gpe_table_entry(char *p_out, const void *p_data_in, const char *cmd)
{
	const struct gpe_table_entry *param = p_data_in;
	int cnt, i;

	cnt = sprintf(p_out, "%s %u %u %u ", cmd, param->id, param->index, 8U);
	for (i = 0; i < 8; i++)
		cnt += sprintf(p_out + cnt, "0x%08x ", dump_rd32(&param->data, 4 * i));
	cnt += sprintf(p_out + cnt, "%s", ONU_CRLF);
	return cnt;
}

int dump_gpe_table_entry_set(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_set");
}

int dump_gpe_table_entry_get(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_get");
}

int dump_gpe_table_entry_add(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_add");
}

int dump_gpe_table_entry_delete(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_delete");
}

int dump_gpe_table_entry_search(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_entry_search");
}

int dump_gpe_table_entry_read(char *p_out, const void *p_data_in)
{
	const struct gpe_table *param = p_data_in;

	return sprintf(p_out, "%s %u %u" ONU_CRLF, "gpe_table_read", param->id, param->index);
}

int dump_gpe_table_entry_write(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_table_write");
}

int dump_gpe_bridge_port_cfg_set(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_ext_vlan_get(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_ext_vlan_set(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_ext_vlan_do(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_fid_add(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_fid_delete(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_cop_table0_read(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_short_fwd_add(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_add");
}

int dump_gpe_short_fwd_delete(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_delete");
}

int dump_gpe_short_fwd_relearn(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_relearn");
}

int dump_gpe_short_fwd_forward(char *p_out, const void *p_data_in)
{
	return dump_gpe_table_entry(p_out, p_data_in, "gpe_short_fwd_forward");
}

int dump_gpe_short_fwd_ipv4_mc_filter_add(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_long_fwd_ipv6_mc_filter_add(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_age_get(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_age(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_ext_vlan_custom_set(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_ext_vlan_custom_get(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_ploam_ds_extract(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_ploam_us_insert(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_ploam_us_extract(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_activity_get(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_tr181_counter_get(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "gpe_tr181_counter_get" ONU_CRLF);
}

int dump_gpe_vlan_tagging_filter_create(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_vlan_tagging_filter_get(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_vlan_tagging_filter_set(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_omci_window_set(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_gpe_omci_mt_enable_set(char *p_out, const void *p_data_in)
{
	return 0;
}

int dump_onu_ssb_check(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_ssb_check %u %u%s", dump_rd32(p_data_in, 0), dump_rd32(p_data_in, 4), ONU_CRLF);
}

int dump_onu_rar_get(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_rar_get" ONU_CRLF);
}

int dump_onu_rar_set(char *p_out, const void *p_data_in)
{
	return sprintf(p_out, "onu_rar_set \"0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X 0x%08X\"%s", dump_rd32(p_data_in, 0), dump_rd32(p_data_in, 4), dump_rd32(p_data_in, 8), dump_rd32(p_data_in, 12), dump_rd32(p_data_in, 16), dump_rd32(p_data_in, 20), dump_rd32(p_data_in, 24), dump_rd32(p_data_in, 28), dump_rd32(p_data_in, 32), ONU_CRLF);
}

/*! @} */

#endif
