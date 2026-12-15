/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMNG_FWZONE_H
#define OMNG_FWZONE_H

#include "base/base.h"
#include "str/str.h"
#include "ucf/ucf.h"

/* THE table: every interface this tree creates and the stock zone it belongs in. Only `lct` is in an input-ACCEPT zone. */
struct omng_fw_home { const char *iface, *zone; };
extern const struct omng_fw_home omng_fw_homes[];

/* ---- the plan (PURE) ---- */
#define OMNG_FW_OPS 48
enum omng_fw_opk { OMNG_FW_DELETE, OMNG_FW_ADD_LIST, OMNG_FW_DEL_LIST };   /* ucf's op enum is MIPS-only */
struct omng_fw_op { enum omng_fw_opk op; char sec[24], opt[16], val[64]; };
struct omng_fw_plan {
	u32 nfw, nnet;
	struct omng_fw_op fw[OMNG_FW_OPS], net[16];    /* uci ops on package firewall / network, in order */
	char done[512];                                /* what the ops do, one sentence per change ("" = nothing due) */
	char why[256];                                 /* what was left alone, and why ("" = nothing) */
};
/* only = NULL: every interface of the table (an image's first boot, a restore); "mgmt": that interface alone (config_onu's
 * management-VLAN reconcile). fw = NULL (no firewall package) -> no op at all. 0, or -E2BIG (more ops than the plan holds:
 * nothing to apply) */
int omng_fw_plan(const ucf_pkg *fw, const ucf_pkg *net, const char *only, struct omng_fw_plan *p);

/* ---- reachability (PURE compute + text / JSON, SYS read) ---- */
#define OMNG_FW_NPORTS 3
extern const u16 omng_fw_ports[OMNG_FW_NPORTS];          /* 22 80 443 */
enum { OMNG_FW_CLOSED = 0, OMNG_FW_OPEN = 1, OMNG_FW_OPEN_SOME = 2 };   /* OPEN_SOME: a conditional accept */
#define OMNG_FW_MAXIF 32
struct omng_fw_reach_if {
	char iface[32], device[32], zone[32];             /* zone "" = in no zone (the defaults' policy) */
	u8 port[OMNG_FW_NPORTS];
};
struct omng_fw_reach {
	bool fw_enabled, fw_read;                         /* fw_read: /etc/config/firewall could be read */
	u32 n;
	struct omng_fw_reach_if ifs[OMNG_FW_MAXIF];
};
void omng_fw_reach_compute(const ucf_pkg *fw, const ucf_pkg *net, bool fw_enabled, struct omng_fw_reach *r);
/* "reachable from: lct (lan zone) only" and its variants — one line, no newline */
void omng_fw_reach_text(const struct omng_fw_reach *r, strbuf *sb);
/* {"firewall":"on","reachable_from":"<the text>","interfaces":[{"interface":..,"device":..,"zone":..,"ssh":..,"http":..,
 * "https":..}]} — each port "open" / "some sources" / "closed" */
void omng_fw_reach_json(const struct omng_fw_reach *r, strbuf *sb);
/* SYS: read /etc/config/firewall + network (confdir NULL = /etc/config) and /etc/rc.d (rcdir NULL = /etc/rc.d), compute.
 * 0, or -errno when /etc/config/network cannot be read (r then says nothing). An unreadable firewall = fw_read false: the
 * text and the JSON say the reachability is unknown (no verdict per interface). */
int omng_fw_reach_read(const char *confdir, const char *rcdir, struct omng_fw_reach *r);

#endif
