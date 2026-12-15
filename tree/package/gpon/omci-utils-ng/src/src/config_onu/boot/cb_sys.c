/* SPDX-License-Identifier: GPL-2.0-only */
#include "cb.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static char g_reply[GPON_CLI_BUF];
static u32 g_fail;

void cb_fail(void)
{
	g_fail++;
}

u32 cb_failures(void)
{
	return g_fail;
}

void cb_wipe_reply(void)
{
	explicit_bzero(g_reply, sizeof g_reply);
}

bool cb_exists(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0;
}

bool cb_is_reg(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

bool cb_nonempty(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && st.st_size > 0;
}

bool cb_exec_ok(const char *p)
{
	return access(p, X_OK) == 0;
}

long cb_read(const char *path, char *buf, size_t cap)
{
	if (!cap) return -1;
	long n = io_read_file(path, buf, cap - 1);
	if (n < 0) {
		buf[0] = 0;
		return -1;
	}
	buf[n] = 0;
	return (long)strlen(buf);
}

void cb_cat(const char *path, char *out, size_t cap)
{
	if (cb_read(path, out, cap) < 0) out[0] = 0;
	cb_strip_nl(out);
}

void cb_out(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vdprintf(1, fmt, ap);
	va_end(ap);
}

int cb_echo_to(const char *path, const char *text)
{
	char line[1024];
	int l = snprintf(line, sizeof line, "%s\n", text);
	if (l < 0) return -EINVAL;
	if ((size_t)l >= sizeof line) {
		l = (int)sizeof line - 1;
		line[l - 1] = '\n';
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	if (fd < 0) {
		int e = errno;
		dprintf(2, "config_onu: can't create %s: %s\n", path, strerror(e));
		return -e;
	}
	long w = io_write_all(fd, line, (size_t)l);
	int e = w == l ? 0 : (w < 0 ? (int)-w : EIO);
	close(fd);
	if (e) dprintf(2, "config_onu: write error on %s: %s\n", path, strerror(e));
	return -e;
}

void cb_env_f2(const char *name, char *out, size_t cap)
{
	static char text[CO_V + 64];
	const char *v = co_env_peek(name);
	text[0] = 0;
	if (v) snprintf(text, sizeof text, "%s=%s", name, v);     /* fw_printenv's line; $(…) strips its newline */
	cb_strip_nl(text);
	cb_cut_f2(text, out, cap);
	explicit_bzero(text, sizeof text);
}

void cb_cfg(const char *key, const char *def, char *out, size_t cap)
{
	if (co_uci_get(key, out, cap) != 0) out[0] = 0;
	if (def && !out[0]) strlcpy(out, def, cap);
}

void cb_argv_init(struct cb_argv *a)
{
	a->n = a->used = 0;
	a->v[0] = NULL;
}

static void arg_n(struct cb_argv *a, const char *w, size_t n)
{
	if (a->n + 2 > sizeof a->v / sizeof a->v[0] || a->used + n + 1 > sizeof a->buf) return;
	char *d = a->buf + a->used;
	memcpy(d, w, n);
	d[n] = 0;
	a->used += (u32)n + 1;
	a->v[a->n++] = d;
	a->v[a->n] = NULL;
}

void cb_arg(struct cb_argv *a, const char *w)
{
	arg_n(a, w, strlen(w));
}

void cb_arg_split(struct cb_argv *a, const char *v)
{
	for (const char *p = v; p && *p;) {
		while (*p && cb_is_ifs(*p)) p++;
		if (!*p) break;
		const char *e = p;
		while (*e && !cb_is_ifs(*e)) e++;
		arg_n(a, p, (size_t)(e - p));
		p = e;
	}
}

/* lan.sh: `debug=${V:-0}` … `[ $debug -eq 1 ] && dbg="echo"` */
static bool lan_debug(void)
{
	const char *v = getenv("V");
	return v && co_digits(v) && co_atoi(v) == 1;
}

bool cb_onu(const struct cb_cmd *c, int how)
{
	char shown[1024];
	bool secret = how & CB_ONU_SECRET;
	how &= ~CB_ONU_SECRET;
	cb_cmd_shown(c, shown, sizeof shown);
	if (secret) {
		char *sp = strchr(shown, ' ');
		if (sp) *sp = 0;
	}
	bool dbg = how == CB_ONU_LAN && lan_debug();
	if (dbg) cb_out("onu %s\n", shown);
	(void)co_onu_cli(c->s, g_reply, sizeof g_reply);        /* "" on a driver / device failure, as `onu`'s stdout */
	if (dbg) cb_out("result %s\n", g_reply);
	if (!cb_onu_failed(g_reply)) {
		explicit_bzero(shown, sizeof shown);
		return true;
	}
	g_fail++;
	if (how == CB_ONU_ECHO) cb_out("onu %s failed: %s\n", shown, g_reply);
	else co_logt_err("[onu]", "onu %s failed: %s", shown, g_reply);
	explicit_bzero(shown, sizeof shown);
	return false;
}

bool cb_onu_lit(const char *words, int how)
{
	static struct cb_cmd c;
	cb_cmd_init(&c, GPON_ONU_CLI_DROP);
	cb_split(&c, words);
	return cb_onu(&c, how);
}

bool cb_optic(const struct cb_cmd *c)
{
	char shown[1024];
	cb_cmd_shown(c, shown, sizeof shown);
	(void)co_optic_cli(c->s, g_reply, sizeof g_reply);
	if (!cb_optic_failed(g_reply)) return true;
	g_fail++;
	cb_out("optic %s failed: %s\n", shown, g_reply);
	return false;
}

const char *cb_board(void)
{
	static char name[128], cmdline[4096], cpuinfo[8192], model[256];
	static bool done;
	if (!done) {
		bool c = cb_read("/proc/cmdline", cmdline, sizeof cmdline) >= 0;
		bool i = cb_read("/proc/cpuinfo", cpuinfo, sizeof cpuinfo) >= 0;
		bool m = cb_exists("/proc/device-tree/model") && cb_read("/proc/device-tree/model", model, sizeof model) >= 0;
		cb_board_name(c ? cmdline : NULL, i ? cpuinfo : NULL, m ? model : NULL, name, sizeof name);
		done = true;
	}
	return name;
}
