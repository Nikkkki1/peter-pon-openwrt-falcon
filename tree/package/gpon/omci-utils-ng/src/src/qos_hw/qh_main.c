/* SPDX-License-Identifier: GPL-2.0-only */
#include "qh.h"
#include "ngd_drv.h"
#include "omng_status.h"
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>

_Static_assert(QH_REPLY_CAP == GPON_CLI_BUF, "the reply buffer is what gpon_cli requires");
static char reply[QH_REPLY_CAP];
static const struct qh_tool *g_tool;

static void usage_to(int fd)
{
	dprintf(fd, "usage: %s [--gem-ids ID[,ID…] | --gem-max N]%s\n"
		      "  %s\n"
		      "  --gem-ids: only these GEM port IDs (0-%u); --gem-max N: the IDs below N\n"
		      "%s"
		      "  exit 0 ok, 2 a usage error or no ONU device, 3 output not written\n", g_tool->name,
		g_tool->empty_drops ? " | --drops" : "", g_tool->what, QH_GEM_IDS - 1u,
		g_tool->empty_drops ? "  --drops: only each queue's discards (drops, and the queues that dropped), a small document\n" : "");
}

static int usage_bad(const char *what, const char *arg)
{
	dprintf(2, "%s: %s '%s'\n", g_tool->name, what, arg);
	usage_to(2);
	return 2;
}

static long call(void *ctx, const char *cmd, char *rep, u32 cap)
{
	return ngd_drv_cli(NGD_DEV_ONU, *(int *)ctx, cmd, rep, cap);
}

static long read_view(void *ctx, char *buf, u32 cap)
{
	(void)ctx;
	return io_read_file(QH_US_PAUSE_VIEW, buf, cap);
}

static bool parse_ids(const char *s, u16 *ids, u32 *n, u32 max)
{
	*n = 0;
	while (*s) {
		const char *e;
		u32 v;
		if (*n >= max || parse_u32(s, &e, 10, &v) || v >= QH_GEM_IDS || e == s) return false;
		ids[(*n)++] = (u16)v;
		if (*e == ',') e++;
		else if (*e) return false;
		s = e;
	}
	return *n > 0;
}

int qh_main(const struct qh_tool *t, int argc, char **argv)
{
	static u16 ids[64];
	struct qh_opts o = { QH_GEM_IDS, NULL, 0, false };
	struct qh_io io;
	strbuf sb;
	int fd, rc = 0;
	g_tool = t;
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--gem-ids") && i + 1 < argc) {
			if (!parse_ids(argv[++i], ids, &o.n_gem_ids, ARRAY_LEN(ids)))
				return usage_bad("--gem-ids takes up to 64 GEM port IDs, comma-separated, each below the limit, not", argv[i]);
			o.gem_ids = ids;
		} else if (str_eq(argv[i], "--gem-max") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 10, &o.gem_id_end) || o.gem_id_end > QH_GEM_IDS)
				return usage_bad("--gem-max takes a number up to the GEM port ID count, not", argv[i]);
		} else if (str_eq(argv[i], "--drops") && t->empty_drops) {
			o.drops_only = true;                         /* (the GEM options then have nothing to walk) */
		} else if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_to(1);
			return 0;
		} else if (str_eq(argv[i], "--gem-ids") || str_eq(argv[i], "--gem-max")) {
			return usage_bad("this option needs a value:", argv[i]);
		} else {
			return usage_bad("unknown argument", argv[i]);
		}
	}
	memset(&io, 0, sizeof io);
	io.call = call;
	io.reply = reply;
	io.cap = sizeof reply;
	io.now_ms = mono_ms;
	if (str_eq(t->name, "qos_hw")) io.read_view = read_view;   /* (vlan_hw's walk has no such member) */
	sb_init(&sb, t->out, t->out_cap);
	omng_env_open(&sb, t->name, t->version, getpid());
	sb_printf(&sb, ",\"%s\":", t->name);
	fd = ngd_drv_open_live(NGD_DEV_ONU);
	if (fd < 0) {
		sb_puts(&sb, o.drops_only ? t->empty_drops : t->empty);
		rc = 2;
		/* a failure is said on stderr too (the document carries no_device) */
		dprintf(2, "%s: cannot open the GPON driver (/dev/onu0); the document says no_device\n", t->name);
	} else {
		io.ctx = &fd;
		t->collect(&io, &sb, &o);
		ngd_drv_close(fd);
	}
	{
		u64 now = mono_ms();
		omng_env_close(&sb, 0, (u32)(now / 1000u));
	}
	if (!sb_ok(&sb)) {
		dprintf(2, "%s: the document does not fit in %u bytes\n", t->name, t->out_cap);
		return 3;
	}
	if (io_write_all(1, sb.buf, sb.len) != (long)sb.len) return 3;
	return rc;
}
