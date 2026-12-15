/* SPDX-License-Identifier: GPL-2.0-only */
#include "qh.h"

static char out[512 * 1024];                       /* the largest walk (every GEM port ID valid) fits; real ones are ~50 KB */

static const struct qh_tool QOS_HW = {
	"qos_hw", "omci-utils-ng qos_hw " QH_VERSION,
	"the GPE QoS configuration and each queue's discards, read back (getters only), one omci-ng/1 JSON document (tool qos_hw) "
	"on stdout",
	"{\"tconts\":[],\"gem_ports\":[],\"queues\":[],\"schedulers\":[],\"shapers\":[],\"meters\":[],"
	"\"egress_ports\":[],\"drops\":null,\"us_pause\":null,\"calls\":0,\"errors\":[\"no_device\"],\"cost_ms\":0}",
	out, sizeof out, qh_collect,
	"{\"queues\":[],\"drops\":null,\"us_pause\":null,\"calls\":0,\"errors\":[\"no_device\"],\"cost_ms\":0}",
};

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	return qh_main(&QOS_HW, argc, argv);
}
