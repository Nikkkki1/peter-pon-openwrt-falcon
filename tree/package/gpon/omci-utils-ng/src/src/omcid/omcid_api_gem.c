/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_place.h"
#include "omcid_qos.h"   /* the QoS group finishes the T-CONT and GEM-CTP legs */
#include "omcid_uni.h"
#include "omcid_persona.h"   /* a failed driver request marks the RESOURCE REFUSAL's cause */
#include "base/base.h"
#include <string.h>

static u32 g_issue_failed, g_issue_failed_cmd;   /* the multicast core's igmp.failed_last */

u32 omci_api_issue_failed(u32 *cmd)
{
	if (cmd)
		*cmd = g_issue_failed_cmd;
	return g_issue_failed;
}

int omci_api_issue(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (ctx && ctx->dev_issue) {
		int rc = ctx->dev_issue(ctx, cmd, data, size);
		if (rc < 0)
			omcid_resource_mark(OMCID_RES_DRIVER);
		if (rc != 0) {
			g_issue_failed++;
			g_issue_failed_cmd = cmd;
		}
		return rc;
	}
	return 0;
}

int omci_api_issue_optic(struct omci_ctx *ctx, u32 cmd, void *data, u32 size)
{
	if (ctx && ctx->dev_issue_optic) {
		int rc = ctx->dev_issue_optic(ctx, cmd, data, size);
		if (rc < 0)
			omcid_resource_mark(OMCID_RES_DRIVER);
		return rc;
	}
	return 0;
}

/* ================================================================================ T-CONT (262) ============ */
int omci_api_tcont_create(struct omci_ctx *ctx, u16 me_id, u16 policy)
{
	struct gpe_tcont_cfg cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.epn = (u32)(me_id & 0xff);
	cfg.policy = policy ? policy : 1u;
	return omci_api_issue(ctx, OMCID_IOC_GPE_TCONT_CREATE, &cfg, sizeof cfg);   /* 8 B */
}



int omci_api_tcont_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 idx;
	if (ctx && omci_qos_map_index_get(ctx, QOS_MAP_TCONT, me_id, &idx) == OMCI_API_SUCCESS)
		(void)omci_qos_map_id_remove(ctx, QOS_MAP_TCONT, me_id);
	return 0;
}

/* ===================================================================== GEM port network CTP (268) ========= */
int omci_api_gem_port_network_ctp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 tcont_ptr,
					 u8 direction, u16 us_tm_ptr, u16 us_td_ptr, u16 ds_pq_ptr, u16 ds_td_ptr)
{
	struct gpe_gem_port g;
	u32 v = 0, gpix = 0xffffffffu;
	u32 exc = OMCID_EXC_IGMP_MLD;   /* mcc_enable = 1 */
	u8 tm;
	int rc;
	(void)tcont_ptr;
	memset(&g, 0, sizeof g);
	if (omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, me_id, &v) != OMCI_API_SUCCESS) {
		g.gem_port_id = gem_port_id;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, sizeof g) != 0) {
			memset(&g, 0, sizeof g);
			g.gem_port_id = gem_port_id;
			g.data_direction = direction;
			g.encryption_enable = 0;
			if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_ADD, &g, sizeof g) != 0)
				goto err;   /* "FIO_GPE_GEM_PORT_ADD %d failed" */
		}   /* else "gem_port_id %d already defined (gpix %d)" */
		gpix = g.gem_port_index;
		if (omci_qos_map_explicit(ctx, QOS_MAP_GEMCTP, me_id, ((u32)gem_port_id << 16) | gpix) != OMCI_API_SUCCESS)
			goto err;
	} else {
		struct gpe_gem_port cur;
		gpix = v & 0xffffu;   /* "map gem_port_id %d - gpix %d already defined" */
		memset(&cur, 0, sizeof cur);
		cur.gem_port_id = gem_port_id;
		memset(&g, 0, sizeof g);
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &cur, sizeof cur) == 0) {
			g.encryption_enable = cur.encryption_enable;
			if (cur.gem_port_index == gpix && (cur.data_direction & 2u)) {
				g.gem_port_is_omci = cur.gem_port_is_omci;
				g.gem_port_is_mc = cur.gem_port_is_mc;
			}
		}
		g.gem_port_index = gpix;
		g.gem_port_id = gem_port_id;
		g.data_direction = direction;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_SET, &g, sizeof g) != 0)
			goto err;   /* "FIO_GPE_GEM_PORT_SET %d" */
	}
	if (direction & 1u) {
		(void)omci_api_gem_port_us_add(ctx, (u16)gpix, (u8)us_tm_ptr);
		rc = omci_api_ani_exception_setup(ctx, (u8)gpix, 1, OMCID_EXC_PROFILE_GEM, 0, 0, exc, 0);
		if (rc != 0)
			return rc;   /* "GEM port %d US exc profile set failed, %d" */
	}
	if (direction & 2u) {
		(void)omci_api_gem_port_ds_ingress_color_marking_set(ctx, (u16)gpix, 3);
		rc = omci_api_ani_exception_setup(ctx, (u8)gpix, 2, OMCID_EXC_PROFILE_GEM, exc, 0, 0, 0);
		if (rc != 0)
			return rc;   /* "GEM port %d DS exc profile set failed, %d" */
		(void)omci_api_gemport_meter_add(ctx, 2, (u16)gpix, me_id, ds_td_ptr);
	}
	if (direction & 1u) {
		tm = omcid_traffic_management_opt(ctx);
		if (tm == 1 && (u16)(us_tm_ptr - 1u) < 0xfffeu)
			(void)omci_api_gem_port_shaper_add(ctx, (u16)gpix, us_tm_ptr, us_td_ptr);
		if (tm == 2)
			(void)omci_api_gemport_meter_add(ctx, 1, (u16)gpix, me_id, us_td_ptr);
	}
	if ((u16)(ds_pq_ptr - 1u) < 0xfffeu) {
		struct gpe_equeue_cfg c;
		memset(&c, 0, sizeof c);
		c.index = ds_pq_ptr;
		if (omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_CFG_GET, &c, sizeof c) == 0) {
			struct gpe_equeue_path p;
			if (!c.enable)
				return OMCI_API_SUCCESS;
			memset(&p, 0, sizeof p);
			p.lvl = ds_pq_ptr;   /* the request union's `in.index` overlays the first word */
			if (omci_api_issue(ctx, OMCID_IOC_GPE_EQUEUE_PATH_GET, &p, sizeof p) != 0)
				return OMCI_API_SUCCESS;
			if (p.epn - 64u < 4u)
				(void)omci_api_gem_port_ds_prio_selection_modify(ctx, (u16)gpix, 0, (u16)p.info[0].leaf);
			return OMCI_API_SUCCESS;
		}
	}
	(void)omci_api_gem_port_ds_prio_selection_modify(ctx, (u16)gpix, 0, 0);
	return OMCI_API_SUCCESS;
err:
	if (gpix != 0xffffffffu) {
		rc = omci_qos_map_id_remove(ctx, QOS_MAP_GEMCTP, me_id);
		if (rc != OMCI_API_SUCCESS)
			return rc;
	}
	return OMCI_API_ERROR;
}

int omci_api_gem_port_network_ctp_destroy(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u16 us_td_ptr)
{
	struct gpe_gem_port g;
	u32 v = 0;
	u16 gpix;
	if (omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, me_id, &v) != OMCI_API_SUCCESS)
		return OMCI_API_SUCCESS;
	gpix = (u16)(v & 0xffffu);
	(void)omci_api_gemport_meter_delete(ctx, 2, gpix, me_id);
	(void)omci_api_gemport_meter_delete(ctx, 1, gpix, me_id);
	(void)omci_api_gemport_shaper_delete(ctx, gpix, us_td_ptr);
	(void)omci_api_gem_port_us_delete(ctx, gpix);
	(void)omci_api_gem_port_ds_delete(ctx, gpix);
	memset(&g, 0, sizeof g);
	g.gem_port_id = gem_port_id;
	(void)omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_DELETE, &g, 4u);          /* 4 B: gem_port_id only */
	return omci_qos_map_id_remove(ctx, QOS_MAP_GEMCTP, me_id);
}

/* ===================================================================== GEM interworking TP (266) ========== */
#define OMCID_IOC_GPE_GEM_LOOP_CFG_SET 0x80100534u
struct gpe_gem_loop_cfg {
	u32 gem_port_index;
	u32 aux_index;        /* loop on: the US egress queue; off: the bridge port to restore */
	u32 gem_port_loop_en;
	u32 mac_swap;
};

static u8 iwtp_loop_saved[256];

static int gem_port_loop_modify(struct omci_ctx *ctx, u16 gpix, u16 loop, u8 *saved)
{
	struct gpe_table_entry ds, us;
	struct gpe_gem_loop_cfg c;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_DS_GEM_PORT, gpix, OMCID_GPE_SZ_DS_GEM_PORT, &ds) != 0)
		return OMCI_API_ERROR;
	memset(&c, 0, sizeof c);
	c.gem_port_index = gpix;
	if (loop) {
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &us) != 0)
			return OMCI_API_ERROR;
		if (!gte_get(&ds, DSG_VALID) || !gte_get(&us, USG_VALID))
			return OMCI_API_ERROR;   /* "DS/US_GEM_PORT_TABLE[%d]: not valid port for loop setting" */
		if (*saved == 0xffu)
			*saved = (u8)(ds.data[0] & 0x7fu);
		c.aux_index = us.data[0] & 0xffu;
		c.gem_port_loop_en = 1;
		c.mac_swap = 1;
	} else {
		c.aux_index = *saved != 0xffu ? *saved : (ds.data[0] & 0x7fu);
	}
	return omci_api_issue(ctx, OMCID_IOC_GPE_GEM_LOOP_CFG_SET, &c, (u32)sizeof c);
}

int omci_api_gem_interworking_tp_update(struct omci_ctx *ctx, u16 me_id, u16 gem_port_id, u8 iw_option,
					u16 svc_profile_ptr, u16 iwtp_ptr, u8 gal_loopback,
					const struct omcid_iwtp_ports *ports)
{
	struct gpe_gem_port g;
	u32 tmp, gpix, bridge_idx = 0;
	int rc;
	(void)iwtp_ptr;
	memset(&g, 0, sizeof g);
	g.gem_port_id = gem_port_id;
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_GEM_PORT_GET, &g, sizeof g);         /* 28 B */
	if (rc < 0)
		return OMCI_API_ERROR;
	if (g.gem_port_index >= 256u)
		return OMCI_API_ERROR;
	gpix = g.gem_port_index;
	if (ctx && omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, me_id, &tmp) != OMCI_API_SUCCESS) {
		rc = omci_map_explicit(ctx, OMCI_MAP_GEMITP_GPIX, me_id, gpix);
		if (rc != OMCI_API_SUCCESS)
			return rc;
		iwtp_loop_saved[gpix] = 0xffu;
	}
	if (iw_option != 6)
		(void)gem_port_loop_modify(ctx, (u16)gpix, gal_loopback, &iwtp_loop_saved[gpix]);
	if (g.data_direction == 3u && ports) {
		for (u32 i = 0; i < ports->count && i < OMCID_IWTP_PORTS; i++) {
			u8 tp = ports->e[i].tp_type;
			u32 bp = 0, lan = 0;
			if (tp != 1 && tp != 4 && tp != 7)
				continue;
			if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, ports->e[i].me_id, &bp) != OMCI_API_SUCCESS)
				continue;
			if ((tp == 1 || tp == 7) && !omcid_place_lan_owner(ctx, ports->e[i].me_id))
				continue;
			if (tp == 1 && omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, ports->e[i].tp_ptr, &lan) == OMCI_API_SUCCESS)
				(void)omci_api_lan_port_interworking_modify(ctx, (u16)lan, (u8)((lan + 16u) << 3), 0, (u8)bp);
			if (tp == 7 && omcid_uni_map_index_get(OMCID_UNI_MAP_XDSL, ports->e[i].tp_ptr, &lan) == OMCI_API_SUCCESS)
				(void)omci_api_lan_port_interworking_modify(ctx, (u16)lan, (u8)((lan + 64u) << 1), 0, (u8)bp);
			if (tp == 4) {
				(void)omci_api_lan_port_interworking_modify(ctx, 4, 160, 0, (u8)bp);
				(void)omci_api_lan_port_valid_set(ctx, 4, 1);
				(void)omci_api_lan_port_dot1x_state_set(ctx, 4, 0);
			}
		}
	}
	if (iw_option == 1 && omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, svc_profile_ptr, &bridge_idx) == OMCI_API_SUCCESS)
		omci_api_mac_bridge_direction_set(ctx, bridge_idx, (u8)g.data_direction);
	return 0;
}

/* DATA (4.5.0 omci_api_gem_interworking_tp_destroy l.145-168): mapper-only cleanup, no ioctl — drop the GEMITP->GPIX
 * binding if there is one. */
int omci_api_gem_interworking_tp_destroy(struct omci_ctx *ctx, u16 me_id)
{
	u32 tmp;
	if (!ctx || omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, me_id, &tmp) != OMCI_API_SUCCESS)
		return 0;
	return omci_map_id_remove(ctx, OMCI_MAP_GEMITP_GPIX, me_id);
}

/* ===================================================================== GAL Ethernet profile (272) ========= */
int omci_api_gal_ethernet_profile_update(struct omci_ctx *ctx, u16 me_id, u16 max_gem_payload_size)
{
	struct gpe_cfg cfg;
	int rc;
	(void)me_id;
	if (max_gem_payload_size > OMCID_GEM_PAYLOAD_SIZE_MAX)
		return 0;
	memset(&cfg, 0, sizeof cfg);
	rc = omci_api_issue(ctx, OMCID_IOC_GPE_CFG_GET, &cfg, sizeof cfg);          /* 32 B */
	return rc < 0 ? rc : 0;
}

/* DATA (4.5.0 omci_api_gal_ethernet_profile_destroy l.47-52): no ioctl. */
int omci_api_gal_ethernet_profile_destroy(struct omci_ctx *ctx, u16 me_id)
{
	(void)ctx; (void)me_id;
	return 0;
}
