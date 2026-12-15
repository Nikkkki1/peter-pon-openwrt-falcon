/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#include "drv_onu_api.h"
#include "drv_onu_register.h"
#include "drv_onu_ll_fsqm.h"
#include "drv_onu_ll_eim.h"
#include "drv_onu_lan_api.h"
#include "drv_onu_us_pause.h"
#include "drv_onu_fsqm_pause.h"
#include <linux/moduleparam.h>
#include <linux/seq_file.h>
#include <linux/string.h>
#include <linux/sysfs.h>
#include <gpon_island.h>

static enum fsqm_pause_mode usp_mode = FSQM_PAUSE_AUTO;
static unsigned int usp_assert = 6144;		/* segments in use (of 18,432): pause_1 asserted above */
static unsigned int usp_release = 5120;		/* and released below */
static bool usp_lane_2500;			/* the router's lane rate as last programmed (false until it reports) */
static enum fsqm_pause_why usp_refused;		/* the marks' refusal as last judged (FSQM_PAUSE_OK = taken) */
static unsigned int usp_applies;		/* writes of the pair since load */
static int usp_link_case = -1;			/* -1 none yet · 0 negotiated · 1 not negotiated (no page) */
static uint16_t usp_link_page;			/* the router's page as the poll read it */
static uint32_t usp_link_flow;			/* the flow mode the poll wrote */

static const char *const usp_mode_word[] = { "off", "on", "auto" };

/* the pair as the switch, the lane and the marks want it now — written only where it differs from what was written */
static void usp_apply(void)
{
	struct fsqm_pause_state st;
	uint32_t ta = 0, tr = 0;
	enum fsqm_pause_why why = FSQM_PAUSE_OK;
	bool on;

	gpon_island_assert("onu us_pause");
	fsqm_pause_state(&st);
	if (!st.ready)
		return;					/* fsqm_init calls again once the free list exists */
	on = fsqm_pause_in_force(usp_mode, usp_lane_2500);
	if (on) {
		why = fsqm_pause_marks(st.pool, usp_assert, usp_release, &ta, &tr);
		if (why != FSQM_PAUSE_OK) {
			if (why != usp_refused)
				ONU_DEBUG_ERR("us_pause: marks %u / %u segments in use of %u refused (%d): no PAUSE frames",
					      usp_assert, usp_release, st.pool, (int)why);
			on = false;
		}
	}
	usp_refused = why;
	if (on ? (st.thr_assert == ta && st.thr_release == tr) : (st.thr_assert == 0 && st.thr_release == 0))
		return;
	fsqm_pause_write(on, ta, tr);
	usp_applies++;
}

void onu_us_pause_fsqm_ready(void)
{
	usp_apply();
}

void onu_us_pause_lane_speed(const bool lane_2500)
{
	usp_lane_2500 = lane_2500;
	usp_apply();
}

uint32_t onu_us_pause_page_flow(const uint32_t stored)
{
	return usp_mode != FSQM_PAUSE_OFF && stored == (uint32_t)LAN_FLOW_CONTROL_MODE_TX ? (uint32_t)LAN_FLOW_CONTROL_MODE_AUTO
											     : stored;
}

uint32_t onu_us_pause_resolve(const uint32_t stored, const uint32_t ps1, const uint32_t resolved)
{
	if (usp_mode == FSQM_PAUSE_OFF || stored != (uint32_t)LAN_FLOW_CONTROL_MODE_TX)
		return resolved;
	return ps1 ? (uint32_t)LAN_FLOW_CONTROL_MODE_TX : (uint32_t)LAN_FLOW_CONTROL_MODE_NONE;
}

uint32_t onu_us_pause_unasked_flow(const uint32_t resolved)
{
	return usp_mode != FSQM_PAUSE_OFF ? (uint32_t)LAN_FLOW_CONTROL_MODE_TX : resolved;
}

void onu_us_pause_link(const bool no_page, const uint16_t page, const uint32_t flow)
{
	usp_link_case = no_page ? 1 : 0;
	usp_link_page = page;
	usp_link_flow = flow;
}

/* ---- the module parameters: /sys/module/mod_onu/parameters/us_pause{,_assert,_release} ---- */

static long usp_param_apply(void *arg)
{
	(void)arg;
	usp_apply();
	return 0;
}

static long usp_mode_store(void *arg)
{
	usp_mode = *(const enum fsqm_pause_mode *)arg;
	usp_apply();
	return 0;
}

static int usp_mode_set(const char *val, const struct kernel_param *kp)
{
	enum fsqm_pause_mode m;

	(void)kp;
	if (sysfs_streq(val, "auto"))
		m = FSQM_PAUSE_AUTO;
	else if (sysfs_streq(val, "on"))
		m = FSQM_PAUSE_ON;
	else if (sysfs_streq(val, "off"))
		m = FSQM_PAUSE_OFF;
	else
		return -EINVAL;
	return (int)gpon_island_call(usp_mode_store, &m, "onu us_pause");
}

static int usp_mode_get(char *buf, const struct kernel_param *kp)
{
	(void)kp;
	return sysfs_emit(buf, "%s\n", usp_mode_word[usp_mode]);
}

static int usp_mark_set(const char *val, const struct kernel_param *kp)
{
	int rc = param_set_uint(val, kp);

	return rc ? rc : (int)gpon_island_call(usp_param_apply, NULL, "onu us_pause marks");
}

static const struct kernel_param_ops usp_mode_ops = { .set = usp_mode_set, .get = usp_mode_get };
static const struct kernel_param_ops usp_mark_ops = { .set = usp_mark_set, .get = param_get_uint };

module_param_cb(us_pause, &usp_mode_ops, NULL, 0644);
MODULE_PARM_DESC(us_pause, "Let the chip send the router PAUSE frames while its packet memory fills: auto (default: only while "
		 "the router's link runs at 2.5 Gbit/s), on, off");
module_param_cb(us_pause_assert, &usp_mark_ops, &usp_assert, 0644);
MODULE_PARM_DESC(us_pause_assert, "PAUSE frames start above this many 64-byte segments in use of the packet memory (default 6144)");
module_param_cb(us_pause_release, &usp_mark_ops, &usp_release, 0644);
MODULE_PARM_DESC(us_pause_release, "and stop below this many (default 5120; below us_pause_assert)");

/* ---- the view ---- */

#if defined(CONFIG_PROC_FS) && defined(INCLUDE_PROCFS_SUPPORT)
void onu_us_pause_dump(struct seq_file *s)
{
	static const char *const flow[] = { "auto", "rx", "tx", "rxtx", "none" };
	struct fsqm_pause_state st;
	struct lan_host_lane h;
	uint32_t ta, tr;
	int stored = -1, mac = -1;
	bool want, in_force;
	const char *why;

	fsqm_pause_state(&st);
	want = fsqm_pause_in_force(usp_mode, usp_lane_2500);
	in_force = st.thr_assert != 0 && st.thr_release != 0;
	why = in_force ? "-" : !st.ready ? "no_memory" : usp_mode == FSQM_PAUSE_OFF ? "off" : !want ? "1g"
	    : fsqm_pause_marks(st.pool, usp_assert, usp_release, &ta, &tr) != FSQM_PAUSE_OK ? "marks" : "-";
	seq_printf(s, "us_pause_version=1\nmode=%s\nlane_2500=%u\nin_force=%u\nwhy=%s\n", usp_mode_word[usp_mode],
		   usp_lane_2500 ? 1U : 0U, in_force ? 1U : 0U, why);
	seq_printf(s, "assert_used=%u\nrelease_used=%u\npool=%u\nfsqt1=%u\nfsqt3=%u\nfsqt1_read=%u\nfsqt3_read=%u\n"
		   "free_now=%u\nused_now=%u\napplies=%u\n", usp_assert, usp_release, st.pool, st.thr_assert, st.thr_release,
		   st.rd_assert, st.rd_release, st.free_now, st.pool >= st.free_now ? st.pool - st.free_now : 0U, usp_applies);
	lan_host_lane_get(&onu_control[0], &h);
	if (h.port >= 0 && h.port < ONU_GPE_MAX_ETH_UNI) {
		stored = (int)onu_control[0].lan_port_cfg[h.port].flow_control_mode;
		mac = eim_flow_ctrl_get((uint8_t)(3 - h.port));
	}
	seq_printf(s, "lane_port=%d\nflow_stored=%s\nflow_mac=%s\n", (int)h.port,
		   stored >= 0 && stored < (int)ARRAY_SIZE(flow) ? flow[stored] : "-",
		   mac >= 0 && mac < (int)ARRAY_SIZE(flow) ? flow[mac] : "-");
	/* the link: negotiated (the router's page has the PAUSE bit) · router_declined (a page without it: the thresholds stay,
	   the MAC sends nothing) · not_negotiated (no page: sent unasked) · none (the 1000BASE-X poll has not resolved one); the
	   router's two pause bits only where a page came */
	if (usp_link_case == 0)
		seq_printf(s, "link=%s\npartner_page=0x%04x\npartner_pause=%u\npartner_asym=%u\n",
			   ((usp_link_page >> 7) & 1) ? "negotiated" : "router_declined", (uint32_t)usp_link_page,
			   (uint32_t)((usp_link_page >> 7) & 1), (uint32_t)((usp_link_page >> 8) & 1));
	else
		seq_printf(s, "link=%s\npartner_page=-\npartner_pause=-\npartner_asym=-\n",
			   usp_link_case < 0 ? "none" : "not_negotiated");
	seq_printf(s, "flow_resolved=%s\n", usp_link_case < 0 ? "-" : usp_link_flow < ARRAY_SIZE(flow) ? flow[usp_link_flow] : "-");
}
#endif
