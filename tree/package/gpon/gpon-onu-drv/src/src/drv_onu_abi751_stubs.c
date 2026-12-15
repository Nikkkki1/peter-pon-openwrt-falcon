/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
/* The 7.5.1 ioctl ABI: the handlers of commands new in 7.5.1 that belong to no subsystem file — the SCE debug
 * session, the pause-frame source MAC, the logical-to-physical LAN port map, the SSB RAR registers and the
 * deprecated PLOAM FSM "active" flag (a no-op, as in 7.5.1). The other 7.5.1 handlers live in their subsystem
 * files, most of them in drv_onu_gpe.c; drv_onu_abi751.h declares them all. */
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
#include "drv_onu_ll_sce.h"	/* sce_fw_debug_session_start/_stop */
#include "drv_onu_ll_eim.h"
#include "drv_onu_gtc_api.h"
#include "drv_onu_gpe_api.h"
#include "drv_onu_gpe_tables_api.h"
#include "drv_onu_event_interface.h"
#include "drv_onu_event_api.h"
#include "drv_onu_ll_ssb.h"	/* ssb_rar_get / ssb_rar_set (SBS0RED RAR register block) */
#include "drv_onu_abi751.h"


enum onu_errorcode sce_dbg_session_start(struct onu_device *p_dev)
{
	(void)p_dev;
	return (enum onu_errorcode)sce_fw_debug_session_start();
}

enum onu_errorcode sce_dbg_session_stop(struct onu_device *p_dev)
{
	(void)p_dev;
	return (enum onu_errorcode)sce_fw_debug_session_stop();
}
enum onu_errorcode lan_pause_mac_cfg_get(struct onu_device *p_dev, void *buf)
{
	uint8_t *p = (uint8_t *)buf;
	(void)p_dev;
	eim_pfsa_get(&p[1]);
	p[0] = eim_pfsa_mode_get();
	return ONU_STATUS_OK;
}
enum onu_errorcode lan_pause_mac_cfg_set(struct onu_device *p_dev, void *buf)
{
	const uint8_t *p = (const uint8_t *)buf;
	(void)p_dev;
	eim_pfsa_set(&p[1]);
	eim_pfsa_mode_set(p[0] ? 1 : 0);
	return ONU_STATUS_OK;
}
struct onu_portmap { uint8_t cnt_lport; uint8_t map[11]; };
struct onu_portmap onu_lport2pport;	/* global: shared w/ LAN cfg fns in drv_onu_gpe.c */
enum onu_errorcode onu_portmap_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	if (buf)
		memcpy(buf, &onu_lport2pport, sizeof(onu_lport2pport));
	return ONU_STATUS_OK;
}
enum onu_errorcode onu_portmap_set(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	if (buf) {
		memcpy(&onu_lport2pport, buf, sizeof(onu_lport2pport));
		if (onu_lport2pport.cnt_lport >= 12) { /* stock clamp */
			ONU_DEBUG_ERR("number of lports (%d) > ONU_LPORT2PPORT_MAX!",
				      onu_lport2pport.cnt_lport);
			onu_lport2pport.cnt_lport = 11;
		}
	}
	return ONU_STATUS_OK;
}
enum onu_errorcode onu_rar_get(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	return ssb_rar_get((uint32_t *)buf) ? ONU_STATUS_ERR : ONU_STATUS_OK;
}
enum onu_errorcode onu_rar_set(struct onu_device *p_dev, void *buf)
{
	(void)p_dev;
	return ssb_rar_set((const uint32_t *)buf) ? ONU_STATUS_ERR : ONU_STATUS_OK;
}
enum onu_errorcode ploam_fsm_active_get(struct onu_device *p_dev, void *buf)
{ (void)p_dev; (void)buf; return ONU_STATUS_OK; }
enum onu_errorcode ploam_fsm_active_set(struct onu_device *p_dev, void *buf)
{ (void)p_dev; (void)buf; return ONU_STATUS_OK; }
