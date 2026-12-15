/* SPDX-License-Identifier: GPL-2.0-only */
#include "gd.h"
#include "omng_board.h"
#include <errno.h>
#include "str/str.h"
#include "io/io.h"
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>

#define CFG_CAP  (32 * 1024)
#define DEF_CAP  (32 * 1024)
#define OVL_CAP  (DEF_CAP + 2048)

static char g_cfg[CFG_CAP], g_def[DEF_CAP], g_ovl[OVL_CAP + 2048], g_brd[DEF_CAP + 2048];
static struct gd_norm g_norm;
static char p_cfg[512], p_def[512];

static void usage_fd(int fd);
static void usage(void) { usage_fd(2); }
static void usage_fd(int fd)
{
	io_write_str(fd, "usage: goi_normalise --plan | --overlay [--root DIR]\n"
	                "  what the boot hands optic config_apply when this unit's goi_config holds transmitter.P0_n/P1_n: the\n"
	                "  keys it adds as transmit_power.* (--plan), or the goi_defaults text it hands over (--overlay).\n"
	                "  Nothing is written.\n");
}

static bool path(char *out, const char *root, const char *rel)
{
	strbuf sb;
	sb_init(&sb, out, 512);
	sb_puts(&sb, root);
	if (!sb.len || sb.buf[sb.len - 1] != '/') sb_putc(&sb, '/');
	sb_puts(&sb, rel);
	return sb_ok(&sb);
}

static void say(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void say(const char *fmt, ...)
{
	char b[512];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	dprintf(1, "goi_normalise: %s\n", b);
}

/* the verdict line: keys only */
static void keys(strbuf *sb)
{
	for (u32 i = 0; i < g_norm.n; i++) {
		sb_putc(sb, i ? ',' : ' ');
		sb_puts(sb, g_norm.key[i]);
	}
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	enum { M_NONE, M_PLAN, M_OVERLAY } mode = M_NONE;
	const char *root = "/";
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		int m = str_eq(a, "--plan") ? M_PLAN : str_eq(a, "--overlay") ? M_OVERLAY : M_NONE;
		if (m != M_NONE && mode == M_NONE) mode = m;
		else if (str_eq(a, "--root") && i + 1 < argc && argv[i + 1][0] == '/') root = argv[++i];
		else if (str_eq(a, "--help") || str_eq(a, "-h")) { usage_fd(1); return 0; }
		else {
			dprintf(2, "goi_normalise: %s '%s'\n", m != M_NONE ? "one of --plan --overlay; also given" :
				str_eq(a, "--root") ? "--root takes an absolute directory:" :
				a[0] == '-' ? "unknown option" : "unexpected argument", a);
			usage();
			return 2;
		}
	}
	if (mode == M_NONE) {
		dprintf(2, "goi_normalise: give one of --plan --overlay\n");
		usage();
		return 2;
	}
	if (!path(p_cfg, root, "etc/config/goi_config") || !path(p_def, root, "etc/config/goi_defaults")) {
		usage();
		return 2;
	}
	long nc = io_read_file(p_cfg, g_cfg, sizeof g_cfg);
	long nd = io_read_file(p_def, g_def, sizeof g_def);
	if (nc == -ENOENT) {
		if (mode != M_OVERLAY) say("nothing to add (no %s)", p_cfg);
		return 0;
	}
	if (nc < 0 || nd < 0) {
		say("refused: cannot read %s: %s", nc < 0 ? p_cfg : p_def, strerror((int)-(nc < 0 ? nc : nd)));
		return 1;
	}
	u32 olen = 0;
	/* the text step O plans on — goi_defaults + this unit's board values (root / only; src/common/omng_board.h) */
	u32 bl = str_eq(root, "/") ? omng_board_goi_text(omng_board_get(NULL, NULL), g_def, (u32)nd, g_brd, sizeof g_brd) : 0;
	gd_norm(g_cfg, (u32)nc, bl ? g_brd : g_def, bl ? bl : (u32)nd, &g_norm, g_ovl, sizeof g_ovl, &olen);
	char kb[256];
	strbuf ks;
	sb_init(&ks, kb, sizeof kb);
	keys(&ks);
	if (g_norm.verdict == GD_NORM_REFUSED) {
		say("refused: %s%s%s; nothing changed, config_apply reads the files as they are", g_norm.why,
		    g_norm.why_key[0] ? " " : "", g_norm.why_key);
		return 1;
	}
	if (g_norm.verdict == GD_NORM_NOTHING) {
		if (mode != M_OVERLAY) say("nothing to add");
		return 0;
	}
	if (mode == M_OVERLAY) return io_write_all(1, g_ovl, olen) < 0 ? 1 : 0;
	say("would add%s", kb);
	return 0;
}
