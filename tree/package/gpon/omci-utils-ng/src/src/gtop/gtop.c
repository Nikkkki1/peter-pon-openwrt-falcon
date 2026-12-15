/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "top.h"
#include <stdio.h>
#include <string.h>

static const struct top_group gtop_groups[] = {
    { 0,   '?',  "Help", NULL, gtop_fmt_help, NULL, NULL },             /* PORTED: fixed key legend + group table */
    { 0,   '1',  "OCTRLG dump", "octrlg", NULL, NULL, NULL },
    { 0,   '2',  "LAN port out", "octrll", NULL, NULL, NULL },
    { 0,   '3',  "ICTRLG dump", "ictrlg", NULL, NULL, NULL },
    { 0,   '4',  "LAN port in", "ictrll", NULL, NULL, NULL },
    { 0,   '5',  "FSQM dump", "fsqm", NULL, NULL, NULL },
    { 0,   '6',  "IQM dump", "iqm", NULL, NULL, NULL },
    { 0,   '7',  "EIM dump", "eim", NULL, NULL, NULL },
    { 0,   '8',  "GTC dump", "gtc", NULL, NULL, NULL },
    { 0,   '9',  "SSB dump", "ssb", NULL, NULL, NULL },
    { 0,   '0',  "GPE arbiter dump", "gpearb", NULL, NULL, NULL },
    { 0,   'a',  "Status", NULL, gtop_fmt_status, NULL, NULL },         /* PORTED: 2 _IOR + 10 fixed fields + GEM-port rows */
    { 0,   'b',  "Configuration", NULL, gtop_fmt_config, NULL, NULL },
    { 0,   'd',  "GPE info", "gpe_gem_port", NULL, NULL, NULL },
    { 0,   'e',  "GEM port", "gpe_gem_port_cnt", NULL, NULL, NULL },
    { 0,   'f',  "Alloc ID", NULL, gtop_fmt_alloc_id, NULL, NULL },     /* PORTED: 32 rows; stack-leak input zeroed+masked */
    { 0,   'g',  "TMU dump", "tmu", NULL, NULL, NULL },
    { 0,   'h',  "TMU EQT dump", "tmu_eqt", NULL, NULL, NULL },
    { 0,   'i',  "TMU EPT dump", "tmu_ept", NULL, NULL, NULL },
    { 0,   'j',  "TMU SBIT dump", "tmu_sbit", NULL, NULL, NULL },
    { 0,   'k',  "TMU SBOT dump", "tmu_sbot", NULL, NULL, NULL },
    { 0,   'm',  "TMU TBST dump", "tmu_tbst", NULL, NULL, NULL },
    { 0,   'o',  "MERGE dump", "merge", NULL, NULL, NULL },
    { 0,   's',  "Bridge port counter", NULL, gtop_fmt_bridge_port, NULL, NULL }, /* PORTED: 32 rows, 64-bit */
    { 0,   'u',  "Upstream flow", NULL, gtop_fmt_upstream_flow, NULL, NULL }, /* PORTED: header + per-GEM scan rows */
    { 0,   'v',  "Version", "version", NULL, NULL, NULL },
    { 0,   'w',  "GPE capability", NULL, gtop_fmt_gpe_capability, NULL, NULL }, /* PORTED: 5 lines from CAPABILITY reply */
    { 0,   'x',  "FW perfmeter", NULL, gtop_fmt_fw_perfmeter, /* the sampler thread's two lines */
      gtop_fw_perfmeter_enter, gtop_fw_perfmeter_leave },
    { 'c', 'a',  "GPE status", "gpe_status", NULL, NULL, NULL },
    { 'c', 'b',  "GPE exception", "gpe_exp", NULL, NULL, NULL },
    { 'c', 'd',  "GPE ipv6 Reduction hash", "gpe_ipv6reducthash", NULL, NULL, NULL },
    { 'c', 'e',  "GPE ipv6 Reduction", "gpe_ipv6reduct", NULL, NULL, NULL },
    { 'c', '1',  "GPE ACL LANE0", "gpe_aclfltlane0", NULL, NULL, NULL },
    { 'c', '2',  "GPE ACL LANE1", "gpe_aclfltlane1", NULL, NULL, NULL },
    { 'c', '3',  "GPE ACL LANE2", "gpe_aclfltlane2", NULL, NULL, NULL },
    { 'c', '4',  "GPE ACL LANE3", "gpe_aclfltlane3", NULL, NULL, NULL },
    { 'c', '5',  "GPE VLAN Start ID", "gpe_vlan_start_id", NULL, NULL, NULL },
    { 'c', 'g',  "GPE DS GEM port", "gpe_dsgem", NULL, NULL, NULL },
    { 'c', 'h',  "GPE US GEM port", "gpe_usgem", NULL, NULL, NULL },
    { 'c', 'i',  "GPE DS MC IPV4", "gpe_dsmcipv4", NULL, NULL, NULL },
    { 'c', 'j',  "GPE DS MC IPV6", "gpe_dsmcipv6", NULL, NULL, NULL },
    { 'c', 'k',  "GPE tagging filter", "gpe_tagg", NULL, NULL, NULL },
    { 'c', 'n',  "GPE FID assignment", "gpe_fidass", NULL, NULL, NULL },
    { 'c', 'o',  "GPE FID hash", "gpe_fidhash", NULL, NULL, NULL },
    { 'c', 'l',  "GPE L4 filter", "gpe_l4filter", NULL, NULL, NULL },
    { 'c', 'p',  "GPE learning limitation", "gpe_learnlim", NULL, NULL, NULL },
    { 'c', 'q',  "GPE short forward hash", "gpe_shortfwdhash", NULL, NULL, NULL },
    { 'c', 'r',  "GPE short forward ipv4", "gpe_table_shortfwdipv4", NULL, NULL, NULL },
    { 'c', 's',  "GPE short forward ipv4 mc", "gpe_shortfwdipv4mc", NULL, NULL, NULL },
    { 'c', 't',  "GPE short forward MAC", "gpe_shortfwdmac", NULL, NULL, NULL },
    { 'c', 'u',  "GPE short forward MAC mc", "gpe_shortfwdmacmc", NULL, NULL, NULL },
    { 'c', 'v',  "GPE VLAN", "gpe_vlan", NULL, NULL, NULL },
    { 'c', 'w',  "GPE extended VLAN", "gpe_extvlan", NULL, NULL, NULL },
    { 'c', 'x',  "GPE VLAN rule", "gpe_vlanrule", NULL, NULL, NULL },
    { 'c', 'y',  "GPE VLAN treatment", "gpe_vlantreatment", NULL, NULL, NULL },
    { 'c', 'z',  "GPE cop dump", "gpe_table", NULL, NULL, NULL },
    { 'l', '1',  "GPE LAN port General", "gpe_lanport_general", NULL, NULL, NULL },
    { 'l', '2',  "GPE LAN port VLAN", "gpe_lanport_vlan", NULL, NULL, NULL },
    { 'l', '3',  "GPE LAN port Access Ctrl", "gpe_lanport_acc_ctrl", NULL, NULL, NULL },
    { 'l', '4',  "GPE LAN port Traffic Mgmt", "gpe_lanport_tfc_mgmt", NULL, NULL, NULL },
    { 'l', '5',  "GPE LAN port OAM", "gpe_lanport_oam", NULL, NULL, NULL },
    { 'p', 'a',  "GPE constants", "gpe_const", NULL, NULL, NULL },
    { 'p', 'b',  "GPE bridge port", "gpe_bridgeport", NULL, NULL, NULL },
    { 'p', 'c',  "GPE PMapper", "gpe_pmapper", NULL, NULL, NULL },
    { 'p', 'd',  "GPE LAN port", "gpe_lanport", NULL, NULL, NULL },
    { 'p', 'e',  "GPE policer", "gpe_policer", NULL, NULL, NULL },
    { 'p', 'f',  "GPE PCP decoding", "gpe_pcpdec", NULL, NULL, NULL },
    { 'p', 'g',  "GPE DSCP decoding", "gpe_dscpdec", NULL, NULL, NULL },
    { 'p', 'h',  "GPE PCP encoding", "gpe_pcpenc", NULL, NULL, NULL },
    { 'p', 'i',  "GPE DSCP encoding", "gpe_dscpenc", NULL, NULL, NULL },
    { 'p', 'j',  "GPE redirection", "gpe_redir", NULL, NULL, NULL },
    { 'p', 'k',  "GPE activity", "gpe_act", NULL, NULL, NULL },
    { 'p', 'm',  "GPE bridge", "gpe_bridge", NULL, NULL, NULL },
    { 'p', 'o',  "GPE MAC filter", "gpe_macfilter", NULL, NULL, NULL },
    { 'p', 'p',  "GPE Counter", "gpe_copcounter", NULL, NULL, NULL },
    { 'p', 'q',  "GPE ethertype exception", "gpe_ethertype_exp", NULL, NULL, NULL },
    { 't', '1',  "OCTRLG table dump", "octrlg_table", NULL, NULL, NULL },
    { 't', '3',  "ICTRLG table dump", "ictrlg_table", NULL, NULL, NULL },
    { 't', 'a',  "GTC alarms", NULL, gtop_fmt_gtc_alarms, NULL, NULL },  /* PORTED: 1 _IOR + 20 lines (PEE bitmask) */
    { 't', 'b',  "BWM trace", NULL, gtop_fmt_bwm_trace, NULL, NULL },    /* PORTED: 2 _IOR + 21 lines */
    { 't', 'c',  "GTC counters", NULL, gtop_fmt_gtc_counters, NULL, NULL }, /* PORTED: 1 _IOR + 20 %llu lines */
    { 't', 'd',  "FW detailed status", NULL, gtop_fmt_fw_detailed, NULL, NULL }, /* PORTED: shared fetch + 9-line PE blocks */
    { 't', 'e',  "Meter", NULL, gtop_fmt_meter, NULL, NULL },           /* PORTED: 256-meter 2D loop; leak inputs zeroed+masked */
    { 't', 's',  "FW status", NULL, gtop_fmt_fw_status, NULL, NULL },    /* PORTED: 1 _IOR + header + PE/reason rows */
};

static int gtop_open_check(struct top_ctx *c)
{
	memset(c->cap, 0, sizeof c->cap);
	return gtop_iocmd(c->fd, TOP_FIO_GPE_CAPABILITY_GET, c->cap, (u32)sizeof c->cap);
}

static int gtop_activity_check(const struct top_ctx *c, int fd)
{
	unsigned char st[28];
	memset(st, 0, sizeof st);
	u32 terr = 0;
	if (gtop_iocmd(c->fd, TOP_FIO_GPE_SCE_STATUS_GET, st, (u32)sizeof st) == 0)
		terr = get_be32(st + 4);
	if (!terr)
		return 0;
	dprintf(fd, "ERROR: FW TERR = %u\n", terr);
	return -1;
}

static int gtop_custom_key(const struct top_ctx *c, int key)
{
	unsigned char b[32];
	memset(b, 0, sizeof b);
	if (key == 18) {                                        /* Ctrl-R */
		set_be32(b, 1);
		gtop_iocmd(c->fd, TOP_FIO_ONU_COUNTERS_RESET, b, 4);
		return 0;
	}
	if (key == 22 || key == 2) {                            /* Ctrl-V / Ctrl-B */
		memcpy(b, key == 22 ? "raw_mode=1" : "raw_mode=0", sizeof "raw_mode=1");
		gtop_iocmd(c->fd, TOP_FIO_ONU_TEST_MODE_SET, b, (u32)sizeof b);
		return 0;
	}
	return -1;
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	struct top_ctx c = {
		.dev = "/dev/onu0",
		.procdir = "/proc/driver/onu",
		.groups = gtop_groups,
		.ngroups = (int)(sizeof gtop_groups / sizeof gtop_groups[0]),
		.open_check = gtop_open_check,
		.activity_check = gtop_activity_check,
		.custom_key = gtop_custom_key,
		.open_fail_msg = "Can't open device /dev/onu0",
		.cap_fail_msg = "Can't get device capabilities",
		.fd = -1,
	};
	return top_main(&c, argc, argv);
}
