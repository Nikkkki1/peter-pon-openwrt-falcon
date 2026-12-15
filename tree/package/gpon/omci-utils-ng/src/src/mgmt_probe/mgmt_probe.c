/* SPDX-License-Identifier: GPL-2.0-only */
#include "mp.h"
#include "omng_status.h"
#include "str/str.h"
#include "gpon/gpon.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include "ucf/ucf.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <signal.h>

#ifndef MP_SANDBOX
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <net/if.h>
#include "ucf/ucf.h"
#endif

#define NETDEV_CAP  65536u
#define STATUS_CAP  65536u

static char netdev_buf[NETDEV_CAP];
static char status_buf[STATUS_CAP];
static char out[8192];
static volatile int stop_sig;

static void on_signal(int sig)
{
	stop_sig = sig;
}

/* ---------------------------------------------------------------------------------- the I/O (real / sandbox split) */
#ifdef MP_SANDBOX
static u64 sbx_clock_ms;

static long read_netdev(u32 n)
{
	char path[64];
	strbuf sb;
	const char *p, *e;
	u64 v;
	long r;
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "sbx/net_dev.%u", n);
	r = io_read_file(path, netdev_buf, sizeof netdev_buf);
	if (r < 0) return r;
	p = strstr(netdev_buf, "t_ms=");
	if (p && !parse_u64(p + 5, &e, 10, &v)) sbx_clock_ms = v;
	p = strstr(netdev_buf, "signal=");
	if (p && !parse_u64(p + 7, &e, 10, &v)) kill(getpid(), (int)v);
	return r;
}
static long read_status(void)
{
	return io_read_file("sbx/status", status_buf, sizeof status_buf);
}
static int read_carrier(const char *dev, bool *carrier)
{
	char b[8];
	long r;
	(void)dev;
	r = io_read_file("sbx/carrier", b, sizeof b);
	if (r <= 0) return -1;
	*carrier = b[0] == '1';
	return 0;
}
/* fill link from ./sbx/ifaddr; return 0 read, -1 the file is missing (device-unknowable) */
static int read_link(const char *dev, struct mp_link *lk)
{
	char b[128];
	const char *p, *e;
	u32 v;
	long r;
	(void)dev;
	memset(lk, 0, sizeof *lk);
	r = io_read_file("sbx/ifaddr", b, sizeof b);
	if (r < 0) return -1;
	if ((p = strstr(b, "have=")) && !parse_u32(p + 5, &e, 10, &v)) lk->have = v != 0;
	if (!lk->have) return 0;
	if ((p = strstr(b, "up=")) && !parse_u32(p + 3, &e, 10, &v)) lk->up = v != 0;
	if ((p = strstr(b, "running=")) && !parse_u32(p + 8, &e, 10, &v)) lk->running = v != 0;
	if ((p = strstr(b, "leased=")) && !parse_u32(p + 7, &e, 10, &v)) lk->leased = v != 0;
	if ((p = strstr(b, "ipv4="))) {
		p += 5;
		u32 i = 0;
		while (p[i] && p[i] != ' ' && p[i] != '\n' && i < sizeof lk->ipv4 - 1) { lk->ipv4[i] = p[i]; i++; }
		lk->ipv4[i] = 0;
	}
	return 0;
}
static int read_vlan(char *out_s, u32 cap)
{
	long r = io_read_file("sbx/mgmt_vlan", out_s, cap);
	if (r < 0) return -1;
	for (long i = 0; i < r; i++) if (out_s[i] == '\n' || out_s[i] == ' ') { out_s[i] = 0; break; }
	out_s[r < (long)cap ? r : (long)cap - 1] = 0;
	return 0;
}
static u64 now_ms(void)
{
	return sbx_clock_ms;
}
static void nap_ms(u32 ms)
{
	sbx_clock_ms += ms;        /* no real sleep; advance the virtual clock so a window is bounded in the tests */
}
#else
static long read_netdev(u32 n)
{
	(void)n;
	return io_read_file("/proc/net/dev", netdev_buf, sizeof netdev_buf);
}
static long read_status(void)
{
	return io_read_file("/proc/driver/onu/status", status_buf, sizeof status_buf);
}
static int read_carrier(const char *dev, bool *carrier)
{
	char path[96], b[8];
	strbuf sb;
	long r;
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "/sys/class/net/%s/carrier", dev);
	r = io_read_file(path, b, sizeof b);
	if (r <= 0) return -1;                /* an operstate-down device returns EINVAL here: carrier unknown */
	*carrier = b[0] == '1';
	return 0;
}
static int read_link(const char *dev, struct mp_link *lk)
{
	struct ifreq ifr;
	int fd, r;
	memset(lk, 0, sizeof *lk);
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) return -1;
	memset(&ifr, 0, sizeof ifr);
	strlcpy(ifr.ifr_name, dev, IFNAMSIZ);
	r = ioctl(fd, SIOCGIFFLAGS, &ifr);
	if (r < 0) r = -errno;
	if (r < 0) { close(fd); return r == -ENODEV ? 0 : -1; }   /* no such device: have=false, not an error */
	lk->have = true;
	lk->up = (ifr.ifr_flags & IFF_UP) != 0;
	lk->running = (ifr.ifr_flags & IFF_RUNNING) != 0;
	memset(&ifr, 0, sizeof ifr);
	strlcpy(ifr.ifr_name, dev, IFNAMSIZ);
	if (ioctl(fd, SIOCGIFADDR, &ifr) == 0) {
		const struct sockaddr_in *sin = (const struct sockaddr_in *)(void *)&ifr.ifr_addr;
		u32 a = sin->sin_addr.s_addr;                            /* network byte order */
		strbuf sb;
		sb_init(&sb, lk->ipv4, sizeof lk->ipv4);
		sb_printf(&sb, "%u.%u.%u.%u", a & 0xff, (a >> 8) & 0xff, (a >> 16) & 0xff, (a >> 24) & 0xff);
		lk->leased = sb_ok(&sb);
	}
	close(fd);
	return 0;
}
static int read_vlan(char *out_s, u32 cap)
{
	return ucf_get_str("gpon.onu.mgmt_vlan", out_s, cap);
}
static u64 now_ms(void)
{
	return mono_ms();
}
static void nap_ms(u32 ms)
{
	mono_sleep_ms(ms);
}
#endif

static void usage_to(int fd)
{
	dprintf(fd, "usage: mgmt_probe [--window MS] [--vlan N] [--dev NAME] [--iface NAME] [--json]\n"
		      "  does the management-VLAN IP-host path work (gpon.onu.mgmt_vlan), and if not, is the OLT not\n"
		      "  carrying the VLAN to us (a) or is the BNG not serving DHCP on it (b). Read-only. --json = one\n"
		      "  omci-ng/1 document; else a short human summary. --window samples the counters over MS ms (%u-%u).\n"
		      "  A diagnostic: never shown on a page. exit 0 ok, 2 a usage error, 3 output not written\n",
		   MP_WINDOW_MIN_MS, MP_WINDOW_MAX_MS);
}

static int usage_bad(const char *what, const char *arg)
{
	dprintf(2, "mgmt_probe: %s '%s'\n", what, arg);
	usage_to(2);
	return 2;
}

/* a /proc/net/dev sample into c; returns true present */
static bool sample(u32 n, const char *dev, struct mp_ctr *c)
{
	if (read_netdev(n) < 0) { memset(c, 0, sizeof *c); return false; }
	return mp_parse_netdev(netdev_buf, dev, c) == 0;
}

int main(int argc, char **argv, char **envp)
{
	struct mp_run run;
	char vlanbuf[32];
	u64 t0_ms = now_ms();
	bool json = false;
	const char *e2;
	u32 vlan_cli = 0;
	bool have_vlan_cli = false;
	strbuf sb;
	(void)envp;

	memset(&run, 0, sizeof run);
	run.mgmt_vlan = -1;
	run.state = -1;
	run.iface = MP_IFACE_DEFAULT;
	run.device = MP_DEV_DEFAULT;

	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--window") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 10, &run.window_ms) || run.window_ms < MP_WINDOW_MIN_MS ||
			    run.window_ms > MP_WINDOW_MAX_MS)
				return usage_bad("--window takes milliseconds in the range above, not", argv[i]);
			run.windowed = true;
		} else if (str_eq(argv[i], "--vlan") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 10, &vlan_cli) || vlan_cli > 65535)
				return usage_bad("--vlan takes a number 0-65535, not", argv[i]);
			have_vlan_cli = true;
		} else if (str_eq(argv[i], "--dev") && i + 1 < argc) {
			run.device = argv[++i];
		} else if (str_eq(argv[i], "--iface") && i + 1 < argc) {
			run.iface = argv[++i];
		} else if (str_eq(argv[i], "--json")) {
			json = true;
		} else if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_to(1);
			return 0;
		} else if (str_eq(argv[i], "--window") || str_eq(argv[i], "--vlan") || str_eq(argv[i], "--dev") ||
			   str_eq(argv[i], "--iface")) {
			return usage_bad("this option needs a value:", argv[i]);
		} else {
			return usage_bad("unknown argument", argv[i]);
		}
	}

	/* handlers installed before any read: a --window is a plain sleep, so a signal just ends it early (the sandbox
	 * can raise one from inside the first read, so install before it) */
	sigaction(SIGINT, &(struct sigaction){ .sa_handler = on_signal }, NULL);
	sigaction(SIGTERM, &(struct sigaction){ .sa_handler = on_signal }, NULL);
	sigaction(SIGHUP, &(struct sigaction){ .sa_handler = on_signal }, NULL);

	/* the configured management VLAN */
	if (have_vlan_cli) {
		if (vlan_cli >= 1 && vlan_cli <= 4094) { run.configured = true; run.mgmt_vlan = (int)vlan_cli; }
	} else if (read_vlan(vlanbuf, sizeof vlanbuf) == 0) {
		u32 v;
		if (!parse_u32(vlanbuf, &e2, 10, &v) && v >= 1 && v <= 4094) { run.configured = true; run.mgmt_vlan = (int)v; }
	} else {
		run.errors |= MP_E_NO_UCI;
	}

	/* the PLOAM state */
	if (read_status() < 0) run.errors |= MP_E_NO_STATUS;
	else { run.state = gpon_onu_status_state(status_buf); if (run.state < 0) run.errors |= MP_E_NO_STATUS; }

	/* the link / lease */
	if (read_link(run.device, &run.link) < 0) run.errors |= MP_E_LINK_UNREADABLE;
	{
		bool car;
		if (read_carrier(run.device, &car) == 0) { run.link.carrier_known = true; run.link.carrier = car; }
	}
	if (run.link.carrier_known && !run.link.carrier) run.errors |= MP_E_NO_CARRIER;

	/* the counters (+ an optional window) */
	run.c0.present = sample(0, run.device, &run.c0);
	if (!run.c0.present) run.errors |= MP_E_NO_NETDEV;
	if (run.windowed && run.c0.present) {
		u64 deadline = now_ms() + run.window_ms;
		for (;;) {
			u64 t = now_ms();
			if (stop_sig) { run.errors |= MP_E_INTERRUPTED; break; }
			if (t >= deadline) break;
			nap_ms((u32)(deadline - t < 200u ? deadline - t : 200u));
		}
		struct mp_ctr c1;
		if (sample(1, run.device, &c1) && c1.rx_packets >= run.c0.rx_packets && c1.tx_packets >= run.c0.tx_packets &&
		    c1.rx_bytes >= run.c0.rx_bytes && c1.tx_bytes >= run.c0.tx_bytes) {
			run.c1 = c1;
			run.delta_ok = true;
		} else {
			run.errors |= MP_E_WINDOW_TORN;       /* a counter went backwards (a reset) or the device vanished */
		}
	}
	if (run.state >= 0 && run.state != MP_O5) run.errors |= MP_E_NOT_O5;

	run.cost_ms = now_ms() - t0_ms;

	sb_init(&sb, out, sizeof out);
	if (json) {
		omng_env_open(&sb, "mgmt_probe", "omci-utils-ng mgmt_probe " MP_VERSION, getpid());
		sb_puts(&sb, ",\"mgmt_probe\":");
		mp_render(&sb, &run);
		omng_env_close(&sb, 0, (u32)(now_ms() / 1000u));
	} else {
		mp_render_text(&sb, &run);
	}
	if (!sb_ok(&sb)) {
		dprintf(2, "mgmt_probe: the document does not fit in %u bytes\n", (u32)sizeof out);
		return 3;
	}
	if (io_write_all(1, sb.buf, sb.len) != (long)sb.len) return 3;
	return 0;
}
