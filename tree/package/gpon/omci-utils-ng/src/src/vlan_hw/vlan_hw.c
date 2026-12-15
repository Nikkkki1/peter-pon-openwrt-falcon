/* SPDX-License-Identifier: GPL-2.0-only */
#include "vh.h"
#include "qh.h"

_Static_assert(VH_GEM_IDS == QH_GEM_IDS, "qh_main.c bounds --gem-ids / --gem-max by QH_GEM_IDS");

static char out[1024 * 1024];             /* 64 rules of 128 sets would not fit, and cannot exist: 16 sets x 64 rows fill the
                                             1024-row rule table; a real answer is a few KB */

static const struct qh_tool VLAN_HW = {
	"vlan_hw", "omci-utils-ng vlan_hw " VH_VERSION,
	"the GPE's VLAN tables read back (getters only), one omci-ng/1 JSON document (tool vlan_hw) on stdout",
	"{\"gem_ports\":[],\"lan_ports\":[],\"bridge_ports\":[],\"tagging_filters\":[],\"ext_vlans\":[],"
	"\"calls\":0,\"errors\":[\"no_device\"],\"cost_ms\":0}",
	out, sizeof out, vh_collect, NULL,
};

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return qh_main(&VLAN_HW, argc, argv);
}
