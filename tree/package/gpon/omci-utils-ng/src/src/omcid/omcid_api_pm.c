/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_pm.h"
#include "omcid_qos.h"
#include "base/base.h"
#include <string.h>
#include <sys/socket.h>

/* ------------------------------------------------------------------------------------------------ word helpers */
static u64 get64(const u32 *w, u32 wi) { return ((u64)w[wi] << 32) | w[wi + 1]; }
static void put64(u32 *w, u32 wi, u64 v) { w[wi] = (u32)(v >> 32); w[wi + 1] = (u32)v; }
/* lan_cnt_val field at byte offset b inside a struct whose val starts at word vw */
#define VW(vw, b) ((vw) + (b) / 4u)

/* --------------------------------------------------------------------------------------------- the resolvers */
static int pptp_lan(struct omci_ctx *ctx, u16 me_id, u32 *lan)
{
	return omci_map_index_get(ctx, OMCI_MAP_PPTPETHUNI, me_id, lan);
}

int omci_pm_bp_lan_get(struct omci_ctx *ctx, u16 bp_me_id, u8 *lan)
{
	u32 bp;
	struct gpe_table_entry e;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, bp_me_id, &bp) != OMCI_API_SUCCESS)
		return 1;
	rc = omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, 32u, &e);
	if (rc != 0)
		return rc;
	if (gte_get(&e, BP_TP_TYPE) != 0u) {
		*lan = 0;
		return OMCI_API_NOT_FOUND;
	}
	*lan = (u8)gte_get(&e, BP_TP_POINTER);
	return OMCI_API_SUCCESS;
}

int omci_pm_gemctp_gpix(struct omci_ctx *ctx, u16 ctp_me_id, u32 *gpix)
{
	u32 v;
	int rc = omci_qos_map_index_get(ctx, QOS_MAP_GEMCTP, ctp_me_id, &v);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	*gpix = v & 0xffffu;
	return OMCI_API_SUCCESS;
}

/* ------------------------------------------------------------------------------------------------ LAN helpers */
static int lan_counter_get(struct omci_ctx *ctx, u32 lan, bool curr, u64 reset_mask, u32 w[PM_LAN_GET_WORDS])
{
	memset(w, 0, PM_LAN_GET_WORDS * 4u);
	w[0] = lan;                 /* lan_cnt_interval.index */
	put64(w, 1, reset_mask);    /* .reset_mask (u64 @4) */
	w[3] = curr ? 1u : 0u;      /* .curr @12 */
	return omci_api_issue(ctx, PM_IOC_LAN_COUNTER_GET, w, PM_LAN_GET_WORDS * 4u);
}

static int lan_counter_reset(struct omci_ctx *ctx, u32 lan, u64 reset_mask)
{
	u32 w[4];
	w[0] = lan;
	put64(w, 1, reset_mask);
	w[3] = 1u;
	return omci_api_issue(ctx, PM_IOC_LAN_COUNTER_RESET, w, (u32)sizeof w);
}

static int lan_thr_get(struct omci_ctx *ctx, u32 lan, u32 w[PM_LAN_THR_WORDS])
{
	memset(w, 0, PM_LAN_THR_WORDS * 4u);
	w[0] = lan;
	return omci_api_issue(ctx, PM_IOC_LAN_THRESHOLD_GET, w, PM_LAN_THR_WORDS * 4u);
}

static int lan_thr_set(struct omci_ctx *ctx, u32 lan, u32 w[PM_LAN_THR_WORDS])
{
	w[0] = lan;
	return omci_api_issue(ctx, PM_IOC_LAN_THRESHOLD_SET, w, PM_LAN_THR_WORDS * 4u);
}

static int lan_total_get(struct omci_ctx *ctx, u32 lan, u32 w[PM_LAN_THR_WORDS])
{
	memset(w, 0, PM_LAN_THR_WORDS * 4u);
	w[0] = lan;
	return omci_api_issue(ctx, PM_IOC_LAN_TOTAL_COUNTER_GET, w, PM_LAN_THR_WORDS * 4u);
}

#define LG(w, b)  get64((w), VW(4u, (b)))     /* a lan_counter_get_u out field */
#define LT(w, b)  get64((w), VW(1u, (b)))     /* a lan_cnt_threshold / total val field */
#define LTSET(w, b, v) put64((w), VW(1u, (b)), (u64)(v))

#define ETH_PMHD_RST 0x00000fec60002808ull
int omci_api_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? ETH_PMHD_RST : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = LG(w, LAN_MAC_FCS);        out[1] = LG(w, LAN_MAC_EXC_COL);   out[2] = LG(w, LAN_MAC_LATE_COL);
	out[3] = LG(w, LAN_RX_OVERSIZED);   out[4] = LG(w, LAN_RX_BUF_OVF);    out[5] = LG(w, LAN_MAC_TX_BUF_OVF);
	out[6] = LG(w, LAN_MAC_SGL_COL);    out[7] = LG(w, LAN_MAC_MUL_COL);   out[8] = LG(w, LAN_MAC_SQE);
	out[9] = LG(w, LAN_MAC_DEF_TRANS);  out[10] = LG(w, LAN_MAC_TX_MAC_ERR); out[11] = LG(w, LAN_MAC_CARRIER);
	out[12] = LG(w, LAN_MAC_ALGN);      out[13] = LG(w, LAN_RX_MAC_ERROR);
	return 0;
}

int omci_api_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[14])
{
	static const u16 field[14] = {
		LAN_MAC_FCS, LAN_MAC_EXC_COL, LAN_MAC_LATE_COL, LAN_RX_OVERSIZED, LAN_RX_BUF_OVF, LAN_MAC_TX_BUF_OVF,
		LAN_MAC_SGL_COL, LAN_MAC_MUL_COL, LAN_MAC_SQE, LAN_MAC_DEF_TRANS, LAN_MAC_TX_MAC_ERR, LAN_MAC_CARRIER,
		LAN_MAC_ALGN, LAN_RX_MAC_ERROR,
	};
	u32 lan, w[PM_LAN_THR_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	for (u32 i = 0; i < 14u; i++)
		LTSET(w, field[i], thr[i]);
	return lan_thr_set(ctx, lan, w);
}

int omci_api_ethernet_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id)
{
	u32 lan;
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	return lan_counter_reset(ctx, lan, ETH_PMHD_RST);
}

int omci_api_ethernet_pmhd2_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *pppoe)
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? 0x20000ull : 0u, w);
	if (rc != 0)
		return rc;
	*pppoe = LG(w, LAN_SCE_NON_PPPOE);
	return 0;
}

int omci_api_ethernet_pmhd2_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0)
{
	u32 lan, w[PM_LAN_THR_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	LTSET(w, LAN_SCE_NON_PPPOE, thr0);
	return lan_thr_set(ctx, lan, w);
}

int omci_api_ethernet_pmhd3_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? 0x8000c3f3ull : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = (u32)((u32)LG(w, LAN_RX_UNDERSIZED) + (u32)LG(w, LAN_RX_OVERSIZED) + (u32)LG(w, LAN_MAC_FCS));
	out[1] = LG(w, LAN_RX_BYTES);      out[2] = LG(w, LAN_RX_FRAMES);
	out[3] = LG(w, LAN_SCE_RX_BC);     out[4] = LG(w, LAN_SCE_RX_MC);
	out[5] = LG(w, LAN_RX_UNDERSIZED); out[6] = LG(w, LAN_MAC_RX_FRAG);  out[7] = LG(w, LAN_RX_OVERSIZED);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LG(w, LAN_RX64 + 8u * i);
	return 0;
}

int omci_api_ethernet_pmhd3_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4])
{
	u32 lan, w[PM_LAN_THR_WORDS];
	int rc = pptp_lan(ctx, me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	LTSET(w, LAN_RX_UNDERSIZED, thr[1]);
	LTSET(w, LAN_MAC_RX_FRAG, thr[2]);
	LTSET(w, LAN_RX_OVERSIZED, thr[3]);
	return lan_thr_set(ctx, lan, w);
}

#define EFR_DS_RST 0x000010001ffc0000ull
int omci_api_ethernet_ds_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u8 lan;
	u32 w[PM_LAN_GET_WORDS];
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND) {
		memset(out, 0, 14u * sizeof out[0]);
		return 0;
	}
	if (rc != 0)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? EFR_DS_RST : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = LG(w, LAN_TX_DROP);    out[1] = LG(w, LAN_TX_BYTES);  out[2] = LG(w, LAN_TX_FRAMES);
	out[3] = LG(w, LAN_SCE_TX_BC);  out[4] = LG(w, LAN_SCE_TX_MC);
	out[5] = 0;                     out[6] = 0;                    out[7] = LG(w, LAN_TX1519);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LG(w, LAN_TX64 + 8u * i);
	return 0;
}

int omci_api_ethernet_ds_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND)
		return 0;
	if (rc != 0)
		return rc;
	return lan_counter_reset(ctx, lan, EFR_DS_RST);
}

#define EFR_US_RST 0x2000c3ffull
int omci_api_ethernet_us_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 out[14])
{
	u8 lan;
	u32 w[PM_LAN_GET_WORDS];
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND) {
		memset(out, 0, 14u * sizeof out[0]);
		return 0;
	}
	if (rc != 0)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? EFR_US_RST : 0u, w);
	if (rc != 0)
		return rc;
	out[0] = LG(w, LAN_RX_UNDERSIZED) + LG(w, LAN_RX_OVERSIZED) + LG(w, LAN_MAC_FCS);
	out[1] = LG(w, LAN_RX_BYTES);      out[2] = LG(w, LAN_RX_FRAMES);
	out[3] = LG(w, LAN_SCE_RX_BC);     out[4] = LG(w, LAN_SCE_RX_MC);
	out[5] = LG(w, LAN_MAC_FCS);       out[6] = LG(w, LAN_RX_UNDERSIZED);  out[7] = LG(w, LAN_RX_OVERSIZED);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LG(w, LAN_RX64 + 8u * i);
	return 0;
}

int omci_api_ethernet_us_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[4])
{
	u8 lan;
	u32 w[PM_LAN_THR_WORDS];
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc != 0)
		return rc;
	rc = lan_thr_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	LTSET(w, LAN_RX_UNDERSIZED, thr[2]);
	LTSET(w, LAN_RX_OVERSIZED, thr[3]);
	return lan_thr_set(ctx, lan, w);
}

int omci_api_ethernet_us_pmhd_cnt_reset(struct omci_ctx *ctx, u16 me_id)
{
	u8 lan;
	int rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc == OMCI_API_NOT_FOUND)
		return 0;
	if (rc != 0)
		return rc;
	return lan_counter_reset(ctx, lan, EFR_US_RST);
}

static int bridge_idx(struct omci_ctx *ctx, u16 me_id, u32 *idx)
{
	return omci_map_index_get(ctx, OMCI_MAP_MACBRIDGE, me_id, idx) == OMCI_API_SUCCESS ? 0 : OMCI_API_ERROR;
}

int omci_api_mac_bridge_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 *learn_discard)
{
	u32 idx, w[5];
	int rc = bridge_idx(ctx, me_id, &idx);
	if (rc != 0)
		return rc;
	w[0] = idx;
	w[1] = reset ? 1u : 0u;
	w[2] = curr ? 1u : 0u;
	w[3] = 0;
	w[4] = 0;
	rc = omci_api_issue(ctx, PM_IOC_BRIDGE_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*learn_discard = w[4];
	return 0;
}

int omci_api_mac_bridge_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0)
{
	u32 idx, w[3];
	int rc = bridge_idx(ctx, me_id, &idx);
	if (rc != 0)
		return rc;
	w[0] = idx;
	w[1] = 0;
	w[2] = 0;
	rc = omci_api_issue(ctx, PM_IOC_BRIDGE_THRESHOLD_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	w[0] = idx;
	w[1] = 0;
	w[2] = thr0;
	return omci_api_issue(ctx, PM_IOC_BRIDGE_THRESHOLD_SET, w, (u32)sizeof w);
}

int omci_api_mac_bridge_port_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *fwd, u64 *delay,
					   u64 *recv, u64 *recv_discard)
{
	u32 idx, w[13];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	memset(w, 0, sizeof w);
	w[0] = idx;
	w[1] = reset ? 255u : 0u;
	w[2] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_BP_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*recv = get64(w, 3u + BPC_IBP_GOOD / 4u);
	*recv_discard = get64(w, 3u + BPC_IBP_DISCARD / 4u);
	*fwd = get64(w, 3u + BPC_EBP_GOOD / 4u);
	*delay = 0;
	return 0;
}

int omci_api_mac_bridge_port_total_get(struct omci_ctx *ctx, u16 me_id, u64 *in_good, u64 *in_discard)
{
	u32 idx, w[11];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &idx) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	memset(w, 0, sizeof w);
	w[0] = idx;
	rc = omci_api_issue(ctx, PM_IOC_BP_TOTAL_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*in_good = get64(w, 1u + BPC_IBP_GOOD / 4u);
	*in_discard = get64(w, 1u + BPC_IBP_DISCARD / 4u);
	return 0;
}

int omci_api_mac_bridge_port_eth_pmhd_mtu_exceeded_discard_cnt_get(struct omci_ctx *ctx, u16 pptp_me_id, bool curr,
								    bool reset, u64 *cnt)
{
	u32 lan, w[PM_LAN_GET_WORDS];
	int rc = pptp_lan(ctx, pptp_me_id, &lan);
	if (rc != OMCI_API_SUCCESS)
		return rc;
	rc = lan_counter_get(ctx, lan, curr, reset ? 8ull : 0u, w);
	if (rc != 0)
		return rc;
	*cnt = LG(w, LAN_RX_OVERSIZED);
	return 0;
}

int omci_api_gem_port_pmhd_cnt_get(struct omci_ctx *ctx, u32 gpix, bool reset, bool curr, u64 *tx_frames,
				   u64 *rx_frames, u64 *rx_bytes, u64 *tx_bytes, u32 *lost)
{
	u32 g[44], w[11];
	int rc;
	memset(g, 0, sizeof g);
	g[0] = reset ? 0x8000u : 0u;
	g[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	memset(w, 0, sizeof w);
	w[0] = gpix;
	w[1] = reset ? 15u : 0u;
	w[2] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GEM_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	if (lost)
		*lost = 0;
	if (rx_frames)
		*rx_frames = get64(w, 3u + GEM_RX_FRAMES / 4u);
	if (tx_frames)
		*tx_frames = get64(w, 3u + GEM_TX_FRAMES / 4u);
	if (rx_bytes)
		*rx_bytes = get64(w, 3u + GEM_RX_BYTES / 4u);
	if (tx_bytes)
		*tx_bytes = get64(w, 3u + GEM_TX_BYTES / 4u);
	return 0;
}

int omci_api_gem_port_pmhd_thr_set(struct omci_ctx *ctx, u32 gpix, u32 a, u32 b, u32 c, u32 d, u32 e)
{
	u32 g[42], w[9];
	int rc;
	memset(g, 0, sizeof g);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	put64(g, GTC_RX_GEM_DROPPED / 4u, e);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_SET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	memset(w, 0, sizeof w);
	w[0] = gpix;
	rc = omci_api_issue(ctx, PM_IOC_GEM_THRESHOLD_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	w[0] = gpix;
	put64(w, 1u + GEM_RX_FRAMES / 4u, b);
	put64(w, 1u + GEM_RX_BYTES / 4u, c);
	put64(w, 1u + GEM_TX_FRAMES / 4u, a);
	put64(w, 1u + GEM_TX_BYTES / 4u, d);
	return omci_api_issue(ctx, PM_IOC_GEM_THRESHOLD_SET, w, (u32)sizeof w);
}

int omci_api_gem_port_pmhd_cnt_reset(struct omci_ctx *ctx, u32 gpix)
{
	u32 g[2], w[3];
	int rc;
	g[0] = 0x8000u;
	g[1] = 1u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_RESET, g, (u32)sizeof g);
	if (rc != 0 || gpix == OMCID_PM_GPIX_NONE)
		return rc;
	w[0] = gpix;
	w[1] = 15u;
	w[2] = 1u;
	return omci_api_issue(ctx, PM_IOC_GEM_COUNTER_RESET, w, (u32)sizeof w);
}

int omci_api_fec_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool reset, bool curr, u32 out[4], u16 *fec_seconds)
{
	u32 st[11], g[44];
	int rc;
	(void)me_id;
	memset(st, 0, sizeof st);
	rc = omci_api_issue(ctx, PM_IOC_GTC_STATUS_GET, st, (u32)sizeof st);
	if (rc != 0)
		return rc;
	if (st[0] == 0u) {
		out[0] = out[1] = out[2] = out[3] = 0;
		*fec_seconds = 0;
		return 0;
	}
	memset(g, 0, sizeof g);
	g[0] = reset ? 480u : 0u;
	g[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	out[0] = (u32)get64(g, 2u + GTC_FEC_ERROR_CORR / 4u);
	out[1] = (u32)get64(g, 2u + GTC_FEC_WORDS_CORR / 4u);
	out[2] = (u32)get64(g, 2u + GTC_FEC_WORDS_UNCORR / 4u);
	out[3] = (u32)get64(g, 2u + GTC_FEC_WORDS_TOTAL / 4u);
	*fec_seconds = (u16)get64(g, 2u + GTC_FEC_SECONDS / 4u);
	return 0;
}

int omci_api_fec_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, const u32 thr[5])
{
	u32 g[42];
	int rc;
	(void)me_id;
	memset(g, 0, sizeof g);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	put64(g, GTC_FEC_ERROR_CORR / 4u, thr[0]);
	put64(g, GTC_FEC_WORDS_CORR / 4u, thr[1]);
	put64(g, GTC_FEC_WORDS_UNCORR / 4u, thr[2]);
	put64(g, GTC_FEC_WORDS_TOTAL / 4u, thr[3]);
	put64(g, GTC_FEC_SECONDS / 4u, thr[4]);
	return omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_SET, g, (u32)sizeof g);
}

int omci_api_gal_ethernet_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *discarded)
{
	u32 g[44];
	int rc;
	(void)me_id;
	memset(g, 0, sizeof g);
	g[0] = reset ? 0x20000u : 0u;
	g[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_GTC_COUNTER_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	*discarded = get64(g, 2u + GTC_DROP / 4u);
	return 0;
}

int omci_api_gal_ethernet_pmhd_thr_set(struct omci_ctx *ctx, u16 me_id, u32 thr0)
{
	u32 g[42];
	int rc;
	(void)me_id;
	memset(g, 0, sizeof g);
	rc = omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_GET, g, (u32)sizeof g);
	if (rc != 0)
		return rc;
	put64(g, GTC_DROP / 4u, thr0);
	return omci_api_issue(ctx, PM_IOC_GTC_THRESHOLD_SET, g, (u32)sizeof g);
}

int omci_api_energy_consumption_pmhd_cnt_get(struct omci_ctx *ctx, u16 me_id, bool curr, bool reset, u64 *doze,
					     u64 *cyclic)
{
	u32 w[8];
	int rc;
	(void)me_id;
	memset(w, 0, sizeof w);
	w[0] = reset ? 3u : 0u;
	w[1] = curr ? 1u : 0u;
	rc = omci_api_issue(ctx, PM_IOC_PSM_COUNTER_GET, w, (u32)sizeof w);
	if (rc != 0)
		return rc;
	*doze = get64(w, 2);
	*cyclic = get64(w, 4);
	return 0;
}


static int tmu_get(struct omci_ctx *ctx, u32 type, u32 index, u32 w[6])
{
	memset(w, 0, 6u * 4u);
	w[0] = type;
	w[1] = index;
	return omci_api_issue(ctx, PM_IOC_TMU_COUNTER_GET, w, 6u * 4u);
}

static int sce_get(struct omci_ctx *ctx, u32 type, u32 index, u32 *counter)
{
	u32 w[3];
	int rc;
	w[0] = type;
	w[1] = index;
	w[2] = 0;
	rc = omci_api_issue(ctx, PM_IOC_SCE_COUNTER_GET, w, (u32)sizeof w);
	if (rc == 0)
		*counter = w[2];
	return rc;
}

static int gem_total_get(struct omci_ctx *ctx, u32 gpix, u32 w[9])
{
	memset(w, 0, 9u * 4u);
	w[0] = gpix;
	return omci_api_issue(ctx, PM_IOC_GEM_TOTAL_COUNTER_GET, w, 9u * 4u);
}

int omci_api_gem_rx_total_get(struct omci_ctx *ctx, u32 gpix, u64 *frames, u64 *bytes)
{
	u32 w[9];
	int rc = gem_total_get(ctx, gpix & 0xffffu, w);
	if (rc != 0)
		return rc;
	*frames = get64(w, 1u + GEM_RX_FRAMES / 4u);
	*bytes = get64(w, 1u + GEM_RX_BYTES / 4u);
	return 0;
}

/* the frames a GEM port carried both ways since the driver loaded — the same totals, received (from
 * the OLT) and sent (to it): the Service Map's evidence of whether the OLT uses a service the module could not place */
int omci_api_gem_frames_total_get(struct omci_ctx *ctx, u32 gpix, u64 *rx_frames, u64 *tx_frames)
{
	u32 w[9];
	int rc = gem_total_get(ctx, gpix & 0xffffu, w);
	if (rc != 0)
		return rc;
	*rx_frames = get64(w, 1u + GEM_RX_FRAMES / 4u);
	*tx_frames = get64(w, 1u + GEM_TX_FRAMES / 4u);
	return 0;
}

int omci_api_lan_tx_mc_total_get(struct omci_ctx *ctx, u32 lan, u64 *mc)
{
	u32 w[PM_LAN_THR_WORDS];
	int rc = lan_total_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	*mc = LT(w, LAN_SCE_TX_MC);
	return 0;
}

static int uni2port(struct omci_ctx *ctx, u32 lan, u32 *port)
{
	u8 p;
	if (lan > 0xffu || omci_api_lport2port(ctx, (u8)lan, &p) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	*port = p;
	return 0;
}

static const u8 uni_us_base[4] = { 3, 2, 1, 0 };
static const u8 uni_ds_base[4] = { 0x80, 0x88, 0x90, 0x98 };
#define PM_LAN_TOTAL_UNAVAILABLE (-6011)

static int ext_uni_us(struct omci_ctx *ctx, u32 lan, u64 out[14])
{
	u32 port, t[6], sce, w[PM_LAN_THR_WORDS];
	int rc = uni2port(ctx, lan, &port);
	if (rc != 0 || port >= 4u)
		return OMCI_API_ERROR;
	rc = tmu_get(ctx, 1u, uni_us_base[port], t);
	if (rc != 0)
		return rc;
	out[0] = t[2];
	rc = sce_get(ctx, 3u, uni_us_base[port], &sce);
	if (rc != 0)
		return rc;
	out[0] += sce;
	rc = lan_total_get(ctx, lan, w);
	if (rc == PM_LAN_TOTAL_UNAVAILABLE)
		return PM_EXT_UNAVAILABLE;
	if (rc != 0)
		return rc;
	out[1] = LT(w, LAN_RX_BYTES);
	out[2] = LT(w, LAN_RX_FRAMES) + LT(w, LAN_MAC_FCS) + LT(w, LAN_RX_OVERSIZED);
	out[3] = LT(w, LAN_SCE_RX_BC);
	out[4] = LT(w, LAN_SCE_RX_MC);
	out[5] = LT(w, LAN_MAC_FCS);
	out[6] = LT(w, LAN_RX_UNDERSIZED);
	out[7] = LT(w, LAN_RX_OVERSIZED);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LT(w, LAN_RX64 + 8u * i);
	return 0;
}

static int ext_uni_ds(struct omci_ctx *ctx, u32 lan, u64 out[14])
{
	u32 port, t[6], w[PM_LAN_THR_WORDS];
	int rc = uni2port(ctx, lan, &port);
	if (rc != 0 || port >= 4u)
		return OMCI_API_ERROR;
	out[0] = 0;
	for (u32 q = uni_ds_base[port]; q <= uni_ds_base[port] + 7u; q++) {
		rc = tmu_get(ctx, 0u, q, t);
		if (rc != 0)
			return rc;
		out[0] += (u64)t[2] + t[3] + t[4] + t[5];
	}
	rc = lan_total_get(ctx, lan, w);
	if (rc == PM_LAN_TOTAL_UNAVAILABLE)
		return PM_EXT_UNAVAILABLE;
	if (rc != 0)
		return rc;
	out[1] = LT(w, LAN_TX_BYTES);
	out[2] = LT(w, LAN_TX_FRAMES);
	out[3] = LT(w, LAN_SCE_TX_BC);
	out[4] = LT(w, LAN_SCE_TX_MC);
	out[5] = out[6] = out[7] = 0;
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LT(w, LAN_TX64 + 8u * i);
	return 0;
}

static int bp_ani(struct omci_ctx *ctx, u32 bp, u8 *ani)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, 32u, &e) != 0)
		return OMCI_API_ERROR;
	*ani = (u8)(gte_get(&e, BP_TP_TYPE) >> 1);
	return 0;
}

static int bp_local_switching(struct omci_ctx *ctx, u32 bp, u8 *ls)
{
	struct gpe_table_entry e;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE_PORT, bp, OMCID_GPE_SZ_BRIDGE_PORT, &e) != 0)
		return OMCI_API_ERROR;
	*ls = (u8)gte_get(&e, BP_LOCAL_SWITCHING);
	return 0;
}

static int ext_bridge(struct omci_ctx *ctx, u16 me_id, u8 dir, u64 out[14])
{
	u32 idx, en;
	struct gpe_table_entry e;
	u64 acc = 0;
	if (bridge_idx(ctx, me_id, &idx) != 0)
		return OMCI_API_ERROR;
	if (omci_api_table_read(ctx, OMCID_GPE_TBL_BRIDGE, idx, OMCID_GPE_SZ_BRIDGE, &e) != 0)
		return OMCI_API_ERROR;
	en = gte_get(&e, BR_FLOODING_EN);
	for (u32 i = 0; i < OMCID_BRIDGE_FLOOD_SLOTS; i++) {
		u32 bp = gte_bridge_egress_get(&e, i), c;
		u8 ani;
		int rc;
		if (!(en & (1u << i)))
			continue;
		if (bp_ani(ctx, bp, &ani) != 0)
			return OMCI_API_ERROR;
		if ((dir == 2u) != (ani == 0u))
			continue;
		rc = sce_get(ctx, 6u, bp, &c);
		if (rc != 0)
			return rc;
		acc += c;
	}
	memset(out, 0, 14u * sizeof out[0]);
	out[2] = acc;
	return 0;
}

static int ext_bridge_port(struct omci_ctx *ctx, u16 me_id, u8 dir, u64 out[14])
{
	u32 bp, c, w[PM_LAN_THR_WORDS];
	u8 ani, lan, ls;
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_MACBRIDGEPORT, me_id, &bp) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	if (bp_ani(ctx, bp, &ani) != 0)
		return OMCI_API_ERROR;
	if (dir == 1u) {
		if (ani) {   /* an ANI-side port: frames = SCE {6, bp} */
			rc = sce_get(ctx, 6u, bp, &c);
			if (rc != 0)
				return rc;
			out[2] = c;
			return 0;
		}
		rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
		if (rc != 0)
			return rc;
		rc = lan_total_get(ctx, lan, w);
		if (rc != 0)
			return rc;
		if (bp_local_switching(ctx, bp, &ls) != 0)
			return OMCI_API_ERROR;
		if (ls == 0u) {
			out[1] = LT(w, LAN_RX_BYTES);
			out[2] = LT(w, LAN_RX_FRAMES);
		}
		for (u32 i = 0; i < 6u; i++)
			out[8 + i] = LT(w, LAN_RX64 + 8u * i);
		return 0;
	}
	rc = sce_get(ctx, ani == 0u ? 6u : 5u, bp, &c);
	if (rc != 0)
		return rc;
	out[2] = c;
	if (ani)
		return 0;
	rc = omci_pm_bp_lan_get(ctx, me_id, &lan);
	if (rc != 0)
		return rc;
	rc = lan_total_get(ctx, lan, w);
	if (rc != 0)
		return rc;
	out[1] = LT(w, LAN_TX_BYTES);
	for (u32 i = 0; i < 6u; i++)
		out[8 + i] = LT(w, LAN_TX64 + 8u * i);
	return 0;
}

static int ext_gem_iwtp(struct omci_ctx *ctx, u16 me_id, u8 dir, u64 out[14])
{
	u32 gpix, c, t[6], w[9];
	int rc;
	if (omci_map_index_get(ctx, OMCI_MAP_GEMITP_GPIX, me_id, &gpix) != OMCI_API_SUCCESS)
		return OMCI_API_ERROR;
	gpix &= 0xffffu;
	if (dir != 1u) {   /* downstream: drop = SCE {3, 5}; GEM totals rx */
		rc = sce_get(ctx, 3u, 5u, &c);
		if (rc != 0)
			return rc;
		out[0] = c;
		rc = gem_total_get(ctx, gpix, w);
		if (rc != 0)
			return rc;
		out[1] = get64(w, 1u + GEM_RX_BYTES / 4u);
		out[2] = get64(w, 1u + GEM_RX_FRAMES / 4u);
		return 0;
	}
	{
		struct gpe_table_entry e;
		if (omci_api_table_read(ctx, OMCID_GPE_TBL_US_GEM_PORT, gpix, OMCID_GPE_SZ_US_GEM_PORT, &e) != 0)
			return OMCI_API_ERROR;
		rc = tmu_get(ctx, 0u, gte_get(&e, 0, 0, 0xffu), t);
		if (rc != 0)
			return rc;
		out[0] = (u64)t[2] + t[3] + t[4] + t[5];
	}
	rc = gem_total_get(ctx, gpix, w);
	if (rc != 0)
		return rc;
	out[1] = get64(w, 1u + GEM_TX_BYTES / 4u);
	out[2] = get64(w, 1u + GEM_TX_FRAMES / 4u);
	return 0;
}

int omci_api_eth_ext_pmhd_total_cnt_get(struct omci_ctx *ctx, u16 parent_class, u16 parent_me, u8 dir, u64 out[14])
{
	u32 lan;
	memset(out, 0, 14u * sizeof out[0]);
	switch (parent_class) {
	case 11:
		if (pptp_lan(ctx, parent_me, &lan) != OMCI_API_SUCCESS)
			return OMCI_API_ERROR;
		return dir == 1u ? ext_uni_us(ctx, lan, out) : ext_uni_ds(ctx, lan, out);
	case 46:
		return ext_bridge(ctx, parent_me, dir, out);
	case 47:
		return ext_bridge_port(ctx, parent_me, dir, out);
	case 266:
		return ext_gem_iwtp(ctx, parent_me, dir, out);
	case 281:
		return dir == 1u ? 0 : OMCI_API_ERROR;
	case 329:
		return OMCI_API_ERROR;
	default:
		return -3;
	}
}
