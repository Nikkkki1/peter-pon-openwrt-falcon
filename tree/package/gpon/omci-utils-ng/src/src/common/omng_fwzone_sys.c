/* SPDX-License-Identifier: GPL-2.0-only */
#include <dirent.h>
#include <string.h>
#include "omng_fwzone.h"

/* the firewall service is enabled when /etc/rc.d holds its start link (S<nn>firewall), as `/etc/init.d/firewall enabled`
 * tests it (rc.common: ls /etc/rc.d/S??firewall) */
static bool fw_service_enabled(const char *rcdir)
{
	DIR *d = opendir(rcdir ? rcdir : "/etc/rc.d");
	bool on = false;
	if (!d) return false;
	for (struct dirent *e; !on && (e = readdir(d));) {
		const char *n = e->d_name;
		on = n[0] == 'S' && n[1] >= '0' && n[1] <= '9' && n[2] >= '0' && n[2] <= '9' && str_eq(n + 3, "firewall");
	}
	closedir(d);
	return on;
}

int omng_fw_reach_read(const char *confdir, const char *rcdir, struct omng_fw_reach *r)
{
	struct ucf_dirs dirs = { confdir, NULL };
	struct ucf_big bf = { 0 }, bn = { 0 };
	struct arena af, an;
	ucf_pkg fw, net;
	memset(r, 0, sizeof *r);
	int rn = ucf_load_grow(&net, &an, "network", &dirs, &bn);
	if (rn) { ucf_big_free(&bn); return rn; }
	int rf = ucf_load_grow(&fw, &af, "firewall", &dirs, &bf);
	omng_fw_reach_compute(rf ? NULL : &fw, &net, fw_service_enabled(rcdir), r);
	ucf_big_free(&bf);
	ucf_big_free(&bn);
	return 0;
}
