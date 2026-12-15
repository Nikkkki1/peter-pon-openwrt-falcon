/* SPDX-License-Identifier: GPL-2.0-only */
#include "lm.h"
#include "io/io.h"
#include "slog/slog.h"
#include "str/str.h"
#include "omng_paths.h"
#include "omng_release.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <signal.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>
#include <net/if.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <linux/if_packet.h>

#define ME "lldp_mndp"

static bool g_daemon;              /* run: messages to syslog; once: to stderr */
static char g_last[160];           /* the last problem said (each said once until a round succeeds) */

static void usage_to(int fd)
{
	dprintf(fd,
		"usage: " ME " run  --dev IFNAME   announce the module on its host link now and every %u s until stopped\n"
		"       " ME " once --dev IFNAME   announce it once\n"
		"Sends LLDP (IEEE 802.1AB) and MNDP (MikroTik neighbour discovery, UDP %u) frames with the module's hostname,\n"
		"model, firmware version and its address on the host link. It sends nothing else and receives nothing.\n"
		"IFNAME: lct0 to lct3, the module's interfaces toward the router; any other name is refused.\n"
		"The service /etc/init.d/lldp_mndp runs it while the GPON option onu.lldp_mndp is 1 (off by default).\n"
		"Exit: 0 sent · 1 once: a frame could not be sent · 2 usage error\n", LM_INTERVAL_S, LM_MNDP_PORT);
}

static int usage_bad(const char *what, const char *arg)
{
	dprintf(2, ME ": %s %s\n", what, arg);
	usage_to(2);
	return 2;
}

/* a problem, said once until the next good round */
static void say(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void say(const char *fmt, ...)
{
	char m[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(m, sizeof m, fmt, ap);
	va_end(ap);
	if (!strcmp(m, g_last)) return;
	strlcpy(g_last, m, sizeof g_last);
	if (g_daemon) slog(LOG_WARNING, "%s", m);
	else dprintf(2, ME ": %s\n", m);
}

/* what this round announces; false (and said why) when the device cannot be announced */
static bool gather(int sock, const char *dev, struct lm_info *in)
{
	struct ifreq ifr;
	struct utsname u;
	struct sysinfo si;
	static char rel[LM_TEXT_MAX * 2], model[LM_TEXT_MAX];
	memset(in, 0, sizeof *in);
	strlcpy(in->ifname, dev, sizeof in->ifname);
	in->ifindex = if_nametoindex(dev);
	if (!in->ifindex) {
		say("%s is not present: nothing sent", dev);
		return false;
	}
	memset(&ifr, 0, sizeof ifr);
	strlcpy(ifr.ifr_name, dev, sizeof ifr.ifr_name);
	if (ioctl(sock, SIOCGIFFLAGS, &ifr) < 0 || !(ifr.ifr_flags & IFF_UP)) {
		say("%s is down: nothing sent", dev);
		return false;
	}
	if (ioctl(sock, SIOCGIFHWADDR, &ifr) < 0) {
		say("%s has no MAC address: nothing sent", dev);
		return false;
	}
	memcpy(in->mac, ifr.ifr_hwaddr.sa_data, 6);
	memset(&ifr, 0, sizeof ifr);
	strlcpy(ifr.ifr_name, dev, sizeof ifr.ifr_name);
	ifr.ifr_addr.sa_family = AF_INET;
	if (ioctl(sock, SIOCGIFADDR, &ifr) == 0) {
		struct sockaddr_in sin;
		memcpy(&sin, &ifr.ifr_addr, sizeof sin);
		memcpy(in->ip, &sin.sin_addr.s_addr, 4);
		in->has_ip = true;
	}
	if (uname(&u) == 0) lm_text_clean(in->hostname, u.nodename, sizeof in->hostname);
	if (io_read_file("/tmp/sysinfo/model", model, sizeof model) > 0) {
		model[strcspn(model, "\n")] = 0;
		lm_text_clean(in->model, model, sizeof in->model);
	}
	if (omng_release_get(OMNG_OS_RELEASE, "NAME", rel, sizeof rel)) lm_text_clean(in->platform, rel, sizeof in->platform);
	if (omng_release_get(OMNG_OS_RELEASE, "PRETTY_NAME", rel, sizeof rel)) lm_text_clean(in->version, rel, sizeof in->version);
	if (sysinfo(&si) == 0) in->uptime_s = si.uptime > 0 ? (u32)si.uptime : 0;
	return true;
}

static bool send_frame(int sock, const struct lm_info *in, const u8 *f, u32 n, u16 proto, const char *what)
{
	struct sockaddr_ll ll;
	memset(&ll, 0, sizeof ll);
	ll.sll_family = AF_PACKET;
	ll.sll_protocol = htons(proto);
	ll.sll_ifindex = (int)in->ifindex;
	ll.sll_halen = 6;
	memcpy(ll.sll_addr, f, 6);
	if (sendto(sock, f, n, 0, (const struct sockaddr *)&ll, sizeof ll) == (ssize_t)n) return true;
	say("the %s frame could not be sent: %s", what, strerror(errno));
	return false;
}

static u8 g_frame[LM_FRAME_MAX];
static u16 g_seq;

/* one round: the LLDPDU and the MNDP datagram (ttl_s 0: the shutdown LLDPDU alone) */
static bool round_send(int sock, const char *dev, u32 ttl_s)
{
	struct lm_info in;
	bool ok;
	u32 n;
	if (!gather(sock, dev, &in)) return false;
	n = lm_lldp_frame(&in, ttl_s, g_frame, sizeof g_frame);
	ok = n && send_frame(sock, &in, g_frame, n, 0x88cc, "LLDP");
	if (!ttl_s) return ok;
	n = lm_mndp_frame(&in, g_seq++, g_frame, sizeof g_frame);
	ok = (n && send_frame(sock, &in, g_frame, n, 0x0800, "MNDP")) && ok;
	if (ok) g_last[0] = 0;
	return ok;
}

int main(int argc, char **argv, char **envp)
{
	const char *dev = NULL, *verb = NULL;
	(void)envp;
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_to(1);
			return 0;
		} else if (str_eq(argv[i], "--dev")) {
			if (i + 1 >= argc) return usage_bad("this option needs a value:", argv[i]);
			dev = argv[++i];
		} else if (argv[i][0] == '-') {
			return usage_bad("unknown option", argv[i]);
		} else if (!verb && (str_eq(argv[i], "run") || str_eq(argv[i], "once"))) {
			verb = argv[i];
		} else {
			return usage_bad(verb ? "unexpected argument" : "unknown verb (run or once)", argv[i]);
		}
	}
	if (!verb) {
		dprintf(2, ME ": a verb is needed: run or once\n");
		usage_to(2);
		return 2;
	}
	if (!dev) {
		dprintf(2, ME ": --dev is needed (lct0 to lct3)\n");
		usage_to(2);
		return 2;
	}
	if (!lm_dev_ok(dev))
		return usage_bad("only the module's interfaces toward the router (lct0 to lct3) are accepted, not", dev);

	int sock = socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, 0);    /* protocol 0: this socket receives nothing (packet(7)) */
	if (sock < 0) {
		int e = errno;
		dprintf(2, ME ": no packet socket: %s\n", strerror(e));
		return 1;
	}
	if (str_eq(verb, "once")) return round_send(sock, dev, LM_TTL_S) ? 0 : 1;

	g_daemon = true;
	slog_open(ME, 0, LOG_DAEMON);
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGTERM);
	sigaddset(&set, SIGINT);
	sigprocmask(SIG_BLOCK, &set, NULL);
	slog(LOG_INFO, "announcing the module on %s every %u s (LLDP, MNDP)", dev, LM_INTERVAL_S);
	for (;;) {
		struct timespec ts = { LM_INTERVAL_S, 0 };
		int sig;
		round_send(sock, dev, LM_TTL_S);
		do sig = sigtimedwait(&set, NULL, &ts); while (sig < 0 && errno == EINTR);
		if (sig == SIGTERM || sig == SIGINT) break;
	}
	round_send(sock, dev, 0);                 /* the shutdown LLDPDU: the router drops the entry now, not after the TTL */
	slog(LOG_INFO, "stopped announcing on %s", dev);
	close(sock);
	return 0;
}
