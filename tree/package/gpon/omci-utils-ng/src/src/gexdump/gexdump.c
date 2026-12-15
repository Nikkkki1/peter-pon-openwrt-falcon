/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include "proc/proc.h"
#include "gpon/gpon.h"
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <net/if.h>               /* struct ifreq, IFF_* */
#include <netpacket/packet.h>     /* struct sockaddr_ll */
#include "../common/omng_build.h" /* -v: which build of omci-utils-ng this is */

/* ---- GPE exception ioctl ABI (7.5.1 abi751 literals + 4.5.0 struct layouts, see header block) ---- */
#define FIO_GPE_CAPABILITY_GET            0x401c0461u
#define FIO_GPE_ANI_EXCEPTION_CFG_GET     0xc00c0546u
#define FIO_GPE_LAN_EXCEPTION_CFG_GET     0xc0100548u
#define FIO_GPE_EXCEPTION_PROFILE_CFG_GET 0xc00c054au
#define FIO_GPE_EXCEPTION_PROFILE_CFG_SET 0x800c0549u
#define FIO_GPE_EXCEPTION_QUEUE_CFG_GET   0xc0140544u
#define FIO_GPE_EXCEPTION_QUEUE_CFG_SET   0x80140543u

#define GX_PKT_MAX 2048
#define ETH_P_ALL_BE 3           /* htons(ETH_P_ALL) on big-endian */

/* ---- options ---- */
static u32 o_mask; static int o_mask_set;
static u32 o_gpix, o_lpix, o_dir, o_side, o_action, o_option;
static int o_timestamp, o_verbose, o_help, o_version;
static u32 o_timeout, o_count;
static const char *o_file;

/* ---- restore state ---- */
#define GX_DBG_QUEUE 176

static int g_applied, g_restored;
static u32 g_profile;                     /* the resolved exception-profile index used for APPLY */
static u32 g_save_prof[3];
static u32 g_save_q[32][5];
static u32 g_save_q_bits;                 /* which bits were saved (so restore writes the same set) */
static volatile int g_stop;

static int g_out_fd = 1;                  /* output sink: stdout or the -f log file */

static int iocmd(int fd, u32 req, void *data, u32 len)
{
	struct gpon_exchange x = { 0, len, data };
	int r = ioctl(fd, req, &x);
	if (r != 0)
		return -1;
	return x.error;
}

/* ---- the AF_PACKET / clock / shell seams (real here; the test replaces them, --wrap, with fakes) ---- */
long gx_dev_ioctl(int fd, u32 req, void *data, u32 len);    /* a thin alias so the record axis is one place */
long gx_dev_ioctl(int fd, u32 req, void *data, u32 len) { return iocmd(fd, req, data, len); }

int  gx_socket_open(void);
int  gx_if_flags(int sfd, const char *ifname, int *flags);
int  gx_if_setflags(int sfd, const char *ifname, int flags);
int  gx_if_index(int sfd, const char *ifname, int *idx);
int  gx_if_bind(int sfd, int ifindex);
long gx_capture_wait(int sfd);                              /* >0 ready, 0 timeout, <0 error */
long gx_capture_recv(int sfd, void *buf, u32 cap);
long gx_capture_send(int sfd, const void *buf, u32 n);
int  gx_system(const char *cmd);
long gx_time_now(void);
void gx_localtime(long t, int tm[9]);

/* The real seam bodies (shipped). A test build compiles with -DGX_TEST_SEAMS to OMIT them and links its own
 * definitions of the same gx_* symbols — a cross-object reference, so those bind (a same-object direct call cannot
 * be intercepted by -Wl,--wrap). */
#ifndef GX_TEST_SEAMS
int gx_socket_open(void) { return socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, ETH_P_ALL_BE); }

int gx_if_flags(int sfd, const char *ifname, int *flags)
{
	struct ifreq ifr;
	memset(&ifr, 0, sizeof ifr);
	strlcpy(ifr.ifr_name, ifname, sizeof ifr.ifr_name);
	int r = ioctl(sfd, SIOCGIFFLAGS, &ifr);
	if (r == 0) *flags = (unsigned short)ifr.ifr_flags;
	return r;
}
int gx_if_setflags(int sfd, const char *ifname, int flags)
{
	struct ifreq ifr;
	memset(&ifr, 0, sizeof ifr);
	strlcpy(ifr.ifr_name, ifname, sizeof ifr.ifr_name);
	ifr.ifr_flags = (short)flags;
	return ioctl(sfd, SIOCSIFFLAGS, &ifr);
}
int gx_if_index(int sfd, const char *ifname, int *idx)
{
	struct ifreq ifr;
	memset(&ifr, 0, sizeof ifr);
	strlcpy(ifr.ifr_name, ifname, sizeof ifr.ifr_name);
	int r = ioctl(sfd, SIOCGIFINDEX, &ifr);
	if (r == 0) *idx = ifr.ifr_ifindex;
	return r;
}
int gx_if_bind(int sfd, int ifindex)
{
	struct sockaddr_ll sll;
	memset(&sll, 0, sizeof sll);
	sll.sll_family = AF_PACKET;
	sll.sll_protocol = ETH_P_ALL_BE;
	sll.sll_ifindex = ifindex;
	return bind(sfd, (const struct sockaddr *)&sll, sizeof sll);
}
long gx_capture_wait(int sfd)
{
	struct pollfd p = { sfd, POLLIN, 0 };
	return poll(&p, 1, o_timeout ? (int)(o_timeout * 1000) : -1);
}
long gx_capture_recv(int sfd, void *buf, u32 cap) { return recv(sfd, buf, cap, 0); }
long gx_capture_send(int sfd, const void *buf, u32 n) { return send(sfd, buf, n, 0); }
int  gx_system(const char *cmd)
{
	const char *argv[] = { "sh", "-c", cmd, 0 };
	struct proc_io io = { PROC_INHERIT, PROC_INHERIT, PROC_INHERIT };
	int pid = proc_spawn(argv, 0, &io, NULL);
	if (pid < 0) return -1;
	int st = 0; waitpid(pid, &st, 0);
	return st;
}
long gx_time_now(void)
{
	struct timespec ts = { 0, 0 };
	clock_gettime(CLOCK_REALTIME, &ts);
	return (long)ts.tv_sec;
}
/* minimal UTC breakdown into tm[sec,min,hour,mday,mon,year,wday,yday,isdst] (real path only; tests fake it). */
void gx_localtime(long t, int tm[9])
{
	long days = t / 86400, rem = t % 86400;
	if (rem < 0) { rem += 86400; days--; }
	tm[0] = (int)(rem % 60); tm[1] = (int)((rem / 60) % 60); tm[2] = (int)(rem / 3600);
	tm[6] = (int)((days + 4) % 7); if (tm[6] < 0) tm[6] += 7;
	int y = 1970;
	for (;;) {
		int leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
		long dy = leap ? 366 : 365;
		if (days < dy) break;
		days -= dy; y++;
	}
	int leap = (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
	tm[5] = y - 1900; tm[7] = (int)days;
	static const int ml[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	int mo = 0;
	for (; mo < 12; mo++) {
		int dim = ml[mo] + (mo == 1 && leap ? 1 : 0);
		if (days < dim) break;
		days -= dim;
	}
	tm[4] = mo; tm[3] = (int)days + 1; tm[8] = 0;
}
#endif /* GX_TEST_SEAMS */

/* ---- small output helpers (the vendor's FILE* sink = stdout by default or the -f file) ---- */
static void outf(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void outf(const char *fmt, ...)
{
	char b[1024]; strbuf sb; sb_init(&sb, b, sizeof b);
	va_list ap; va_start(ap, fmt); sb_vprintf(&sb, fmt, ap); va_end(ap);
	io_write_all(g_out_fd, sb.buf, sb.len);
}
#define errf(...) dprintf(2, __VA_ARGS__)

/* ---- -v / -h ---- */
static void gx_version_fd(int fd, const char *a0)
{
	const char *rec = omng_build_record(), *sl = strrchr(a0, '/');
	if (sl)
		a0 = sl + 1;
	if (rec)
		dprintf(fd, "%s, part of %s\n", a0, rec);
	else
		dprintf(fd, "%s, part of omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)\n", a0);
}

/* -h: which build this is, then the usage. The usage follows the help of the gexdump tool published with the Lantiq GPON
 * driver package (gpon_onu_drv 4.5.0, tools/gexdump, BSD-2-Clause OR GPL-2.0); the values of -d and -s and the defaults
 * marked are this tool's own, and -e, accepted and without effect here, is not listed. Written to stdout for -h, to stderr
 * for a usage error; "Usage:" names argv[0]. */
static void gx_usage_fd(int ufd, const char *a0)
{
	gx_version_fd(ufd, a0);
	dprintf(ufd, "Usage: %s [options]\n\nOptions:\n", a0);
	dprintf(ufd, "\t-m, --mask <VAL>        VAL used as an exception mask, mandatory option\n");
	dprintf(ufd, "\t-g, --gpix <GPIX>       sets GEM port index to GPIX (default 0)\n");
	dprintf(ufd, "\t-l, --lpix <LPIX>       sets LAN port index to LPIX (default 0)\n");
	dprintf(ufd, "\t-d, --dir <DIR>         the direction of the exceptions to capture:\n");
	dprintf(ufd, "\t                           0 - egress (default)\n");
	dprintf(ufd, "\t                           1 - ingress\n");
	dprintf(ufd, "\t                           2 - egress and ingress\n");
	dprintf(ufd, "\t-s, --side <SIDE>       the side of the exceptions to capture:\n");
	dprintf(ufd, "\t                           0 - host, the GEM port (default)\n");
	dprintf(ufd, "\t                           1 - LAN, the LAN port\n");
	dprintf(ufd, "\t-a, --action <ACTION>   what is done with each exception packet:\n");
	dprintf(ufd, "\t                           0 - passthrough (default)\n");
	dprintf(ufd, "\t                           1 - drop\n");
	dprintf(ufd, "\t-t, --timestamp         include timestamp\n");
	dprintf(ufd, "\t-o, --option <FORMAT>   set dump option to specified FORMAT\n");
	dprintf(ufd, "\t                           0 - exception header (default)\n");
	dprintf(ufd, "\t                           1 - eth packet info\n");
	dprintf(ufd, "\t                           2 - packet hex dump\n");
	dprintf(ufd, "\t-f, --file <FILE>       log packet dump to a FILE\n");
	dprintf(ufd, "\t-T, --timeout <VAL>     sets timeout in seconds for capturing\n");
	dprintf(ufd, "\t-C, --count <VAL>       sets the number of packets for capturing\n\n");
	dprintf(ufd, "\t-h, --help              Print help (this message)\n");
	dprintf(ufd, "\t-v, --version           Print version information\n");
}

static void gx_usage(const char *a0) { gx_usage_fd(1, a0); }

static const char *g_badnum_opt, *g_badnum_val;
static u32 gx_num(const char *opt, const char *s)
{
	u32 v = 0;
	if (parse_u32_full(s, 0, &v) != 0 && !g_badnum_opt) {
		g_badnum_opt = opt;
		g_badnum_val = s;
	}
	return v;
}

static int g_dbg_sfd = -1, g_dbg_orig;
int gx_if_setflags(int sfd, const char *ifname, int flags);
static void dbg_put_back(void)
{
	if (g_dbg_sfd >= 0) gx_if_setflags(g_dbg_sfd, "dbg", g_dbg_orig);
	g_dbg_sfd = -1;
}

/* ---- the exception-config writer: APPLY (save originals, write new) and RESTORE (write saved back) ---- */
/* Resolve the exception-profile index for the selected side; fill g_profile. Returns 0 or -1. */
static int ex_resolve_profile(int fd)
{
	if (o_side == 0) {                 /* HOST → ANI (GEM port) */
		u32 a[3] = { o_gpix, 0, 0 };
		if (iocmd(fd, FIO_GPE_ANI_EXCEPTION_CFG_GET, a, 12) != 0) {
			errf("FIO_GPE_ANI_EXCEPTION_CFG_GET failed\n");
			return -1;
		}
		g_profile = (o_dir == 1) ? a[1] : a[2];
	} else {                           /* LAN */
		u32 l[4] = { o_lpix, 0, 0, 0 };
		if (iocmd(fd, FIO_GPE_LAN_EXCEPTION_CFG_GET, l, 16) != 0) {
			errf("FIO_GPE_LAN_EXCEPTION_CFG_GET failed\n");
			return -1;
		}
		g_profile = l[1];
	}
	return 0;
}

/* APPLY: save + write the new profile masks and the per-mask-bit queue config. */
static int ex_cfg_apply(void)
{
	int fd = open(GPON_ONU_DEV, O_RDWR | O_CLOEXEC, 0644);
	if (fd < 0) fd = -errno;
	if (fd < 0) { errf("can't open device /dev/onu0\n"); return -1; }
	if (ex_resolve_profile(fd) != 0) { close(fd); return -1; }

	u32 pg[3] = { g_profile, 0, 0 };
	if (iocmd(fd, FIO_GPE_EXCEPTION_PROFILE_CFG_GET, pg, 12) != 0) {
		errf("FIO_GPE_EXCEPTION_PROFILE_CFG_GET failed\n");
		close(fd); return -1;
	}
	g_save_prof[0] = pg[0]; g_save_prof[1] = pg[1]; g_save_prof[2] = pg[2];   /* save GET struct verbatim */
	const char *side = (o_side == 0) ? "HOST" : "LAN";
	u32 new_ingress = (o_dir == 1 || o_dir == 2) ? o_mask : 0;
	u32 new_egress  = (o_dir == 0 || o_dir == 2) ? o_mask : 0;
	outf("set INGRESS mask 0x%08X and EGRESS mask 0x%08X for %s\n", new_ingress, new_egress, side);
	u32 ps[3] = { g_profile, new_ingress, new_egress };
	if (iocmd(fd, FIO_GPE_EXCEPTION_PROFILE_CFG_SET, ps, 12) != 0)
		errf("FIO_GPE_EXCEPTION_PROFILE_CFG_SET failed\n");

	g_save_q_bits = 0;
	for (int i = 0; i < 32; i++) {
		if (!((o_mask >> i) & 1))
			continue;
		u32 qg[5] = { (u32)i, 0, 0, 0, 0 };
		if (iocmd(fd, FIO_GPE_EXCEPTION_QUEUE_CFG_GET, qg, 20) != 0) {
			errf("FIO_GPE_EXCEPTION_QUEUE_CFG_GET failed\n");
			continue;
		}
		for (int k = 0; k < 5; k++) g_save_q[i][k] = qg[k];   /* save the GET struct verbatim (restore writes it back) */
		g_save_q_bits |= (1u << i);
		outf("set snooping_enable %u and exception_queue %u for exception %d\n", 0u, (u32)GX_DBG_QUEUE, i);
		u32 qs[5] = { (u32)i, GX_DBG_QUEUE, 0, 0, 0 };
		if (iocmd(fd, FIO_GPE_EXCEPTION_QUEUE_CFG_SET, qs, 20) != 0)
			errf("FIO_GPE_EXCEPTION_QUEUE_CFG_SET failed\n");
	}
	close(fd);
	g_applied = 1;
	return 0;
}

/* RESTORE: write the saved profile masks + queue config back (idempotent via g_restored). */
static void ex_cfg_restore(void)
{
	if (!g_applied || g_restored)
		return;
	g_restored = 1;                   /* set first: a second signal must not re-enter */
	int fd = open(GPON_ONU_DEV, O_RDWR | O_CLOEXEC, 0644);
	if (fd < 0) fd = -errno;
	if (fd < 0) { errf("%s exception config clear failed, GPIX=%u, LPIX=%u!\n", "dbg", o_gpix, o_lpix); return; }
	const char *side = (o_side == 0) ? "HOST" : "LAN";
	u32 ps[3] = { g_save_prof[0], g_save_prof[1], g_save_prof[2] };
	outf("set INGRESS mask 0x%08X and EGRESS mask 0x%08X for %s\n", g_save_prof[1], g_save_prof[2], side);
	iocmd(fd, FIO_GPE_EXCEPTION_PROFILE_CFG_SET, ps, 12);
	for (int i = 0; i < 32; i++) {
		if (!((g_save_q_bits >> i) & 1))
			continue;
		u32 qs[5];
		for (int k = 0; k < 5; k++) qs[k] = g_save_q[i][k];
		outf("set snooping_enable %u and exception_queue %u for exception %d\n", qs[2], qs[1], (int)qs[0]);
		iocmd(fd, FIO_GPE_EXCEPTION_QUEUE_CFG_SET, qs, 20);
	}
	close(fd);
}

/* ---- the signal handler: restore wherever we are, then exit. ---- */
static void gx_sig(int sig)
{
	(void)sig;
	g_stop = 1;
	if (g_applied && !g_restored) {
		ex_cfg_restore();
		dbg_put_back();
		_exit(0);               /* restored from the handler: robust in the apply→loop window too */
	}
}

/* ---- the per-packet decode ---- */
static u32 g_pkt_count;

/* returns 1 if the packet passed the filter and was printed, 0 if it was dropped (the vendor counts only
 * PRINTED packets toward -C, so an all-filtered capture loops until a signal/timeout — same on both sides). */
static int decode_packet(const unsigned char *hdr, long pktlen)
{
	u32 code = hdr[3] & 0x1f;
	int ingress = (hdr[3] & 0x40) != 0;
	int side_lan = (hdr[3] & 0x80) != 0;
	int ext = (hdr[3] & 0x20) != 0;

	if ((u32)side_lan != o_side) return 0;
	if (hdr[2] != o_gpix) return 0;
	if (o_dir < 2 && (u32)ingress != o_dir) return 0;
	if (!((o_mask >> code) & 1)) return 0;

	if (o_timestamp) {
		int tm[9];
		gx_localtime(gx_time_now(), tm);
		char ts[32]; snprintf(ts, sizeof ts, "%4d-%02d-%02d %02d:%02d:%02d",
					 tm[5] + 1900, tm[4] + 1, tm[3], tm[2], tm[1], tm[0]);
		outf("%s ", ts);
	}

	char g[96]; strbuf sb; sb_init(&sb, g, sizeof g);
	sb_printf(&sb, "GPIX(0x%02X) LAN(0x%1X), FID(0x%02X), QID(0x%02X)",
		     hdr[2], hdr[1] >> 6, hdr[1] & 0x3f, hdr[0]);
	if (ext)
		sb_printf(&sb, ", EXT[0x%02X 0x%02X 0x%02X 0x%02X]", hdr[4], hdr[5], hdr[6], hdr[7]);

	const char *dir = ingress ? "INGRESS" : "EGRESS ";
	const char *side = side_lan ? "LAN" : "HOST";
	outf("[%s] exception (%02u) from %s %s, %s, pkt_len=%d\n", "dbg", code, dir, side, g, (int)pktlen);

	if (o_option >= 2) {                 /* -o 2: hex dump of `pktlen` bytes starting PAST the 8-byte exception
	                                        header (vendor reads buf+8 and runs to pktlen, into the zeroed tail). */
		for (long off = 0; off < pktlen; off += 16) {
			char line[80]; strbuf lb; sb_init(&lb, line, sizeof line);
			for (long j = off; j < off + 16 && j < pktlen; j++)
				sb_printf(&lb, " %02X", hdr[8 + j]);
			outf("%04X: %s\n", (unsigned)off, line);
		}
	}
	return 1;
}

static int streq(const char *a, const char *b) { return strcmp(a, b) == 0; }

/* getopt: a contiguous leading-option run (the only shape any caller uses — gexdump has none). */
static int long_is(const char *n, const char *name)
{
	while (*name) { if (*n != *name) return 0; n++; name++; }
	return *n == 0 || *n == '=';
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	sigaction(2, &(struct sigaction){ .sa_handler = gx_sig }, NULL);    /* SIGINT */
	sigaction(15, &(struct sigaction){ .sa_handler = gx_sig }, NULL);   /* SIGTERM */

	/* option parse (leading-option run; getopt_long "hvm:g:l:d:s:a:to:f:T:C:e").
	 * On an option error getopt_long prints its own message to stderr and the program then prints the usage
	 * to stdout and exits 1 (DATA: -Z / --nope runs). */
	int i = 1, o_badopt = 0;
	for (; i < argc; i++) {
		char *a = argv[i];
		if (a[0] != '-' || a[1] == 0) break;
		if (a[1] == '-') {
			char *n = a + 2;
			if (!n[0]) { i++; break; }
			char *eq = n; while (*eq && *eq != '=') eq++;
			const char *val = (*eq == '=') ? eq + 1 : (i + 1 < argc ? argv[i + 1] : 0);
			int took = (*eq == '=') ? 0 : 1;
			if (long_is(n, "help")) o_help = 1;
			else if (long_is(n, "version")) o_version = 1;
			else if (long_is(n, "timestamp")) o_timestamp = 1;
			else if (long_is(n, "verbose")) o_verbose = 1;
			else if (long_is(n, "mask")) { if (!val) goto needarg; o_mask = gx_num("--mask", val); o_mask_set = 1; i += took; }
			else if (long_is(n, "gpix")) { if (!val) goto needarg; o_gpix = gx_num("--gpix", val); i += took; }
			else if (long_is(n, "lpix")) { if (!val) goto needarg; o_lpix = gx_num("--lpix", val); i += took; }
			else if (long_is(n, "dir"))  { if (!val) goto needarg; o_dir = gx_num("--dir", val); i += took; }
			else if (long_is(n, "side")) { if (!val) goto needarg; o_side = gx_num("--side", val); i += took; }
			else if (long_is(n, "action")) { if (!val) goto needarg; o_action = gx_num("--action", val); i += took; }
			else if (long_is(n, "option")) { if (!val) goto needarg; o_option = gx_num("--option", val); i += took; }
			else if (long_is(n, "file")) { if (!val) goto needarg; o_file = val; i += took; }
			else if (long_is(n, "timeout")) { if (!val) goto needarg; o_timeout = gx_num("--timeout", val); i += took; }
			else if (long_is(n, "count")) { if (!val) goto needarg; o_count = gx_num("--count", val); i += took; }
			else { errf("%s: unrecognized option `%s'\n", argv[0], a); o_badopt = 1; goto done_parse; }
		} else {
			for (char *c = a + 1; *c; c++) {
				int ch = *c;
				if (ch == 'h') o_help = 1;
				else if (ch == 'v') o_version = 1;
				else if (ch == 't') o_timestamp = 1;
				else if (ch == 'e') o_verbose = 1;
				else if (ch == 'm' || ch == 'g' || ch == 'l' || ch == 'd' || ch == 's' ||
					 ch == 'a' || ch == 'o' || ch == 'f' || ch == 'T' || ch == 'C') {
					const char *val = c[1] ? c + 1 : (i + 1 < argc ? argv[++i] : 0);
					if (!val) { errf("%s: option requires an argument -- %c\n", argv[0], ch); o_badopt = 1; goto done_parse; }
					switch (ch) {
					case 'm': o_mask = gx_num("-m", val); o_mask_set = 1; break;
					case 'g': o_gpix = gx_num("-g", val); break;
					case 'l': o_lpix = gx_num("-l", val); break;
					case 'd': o_dir = gx_num("-d", val); break;
					case 's': o_side = gx_num("-s", val); break;
					case 'a': o_action = gx_num("-a", val); break;
					case 'o': o_option = gx_num("-o", val); break;
					case 'f': o_file = val; break;
					case 'T': o_timeout = gx_num("-T", val); break;
					case 'C': o_count = gx_num("-C", val); break;
					}
					break;              /* the argument consumed the cluster */
				} else { errf("%s: invalid option -- %c\n", argv[0], ch); o_badopt = 1; goto done_parse; }
			}
		}
		continue;
	needarg:
		errf("%s: option `--%s' requires an argument\n", argv[0], a + 2);
		o_badopt = 1; goto done_parse;
	}
done_parse:;

	if (o_badopt) { gx_usage_fd(2, argv[0]); return 2; }
	if (o_help) { gx_usage(argv[0]); return 0; }
	if (o_version) { gx_version_fd(1, argv[0]); return 0; }
	if (g_badnum_opt) {
		errf("gexdump: %s '%s' is not a number\n", g_badnum_opt, g_badnum_val);
		gx_usage_fd(2, argv[0]);
		return 2;
	}
	if (!o_mask_set) {
		errf("gexdump: -m MASK is required (the exceptions to capture)\n");
		gx_usage_fd(2, argv[0]);
		return 2;
	}

	int fd = open(GPON_ONU_DEV, O_RDWR | O_CLOEXEC, 0644);
	if (fd < 0) fd = -errno;
	if (fd < 0) { errf("can't open device /dev/onu0\n"); return -1; }

	u32 cap[7];
	memset(cap, 0, sizeof cap);
	if (gx_dev_ioctl(fd, FIO_GPE_CAPABILITY_GET, cap, 28) != 0) {
		errf("Can't get device capability!\n");
		close(fd); return -1;
	}
	u32 lan_max = cap[1];

	/* the -l bound against capability[4] then the mandatory -m: each prints the usage and exits 1 (DATA: `-l 9`
	 * prints "wrong LAN port index 9, max is 3" [= lan_max-1] to stdout first, then the usage; noarg → usage). */
	if (lan_max && o_lpix >= lan_max) {
		errf("wrong LAN port index %u, max is %u\n", o_lpix, lan_max - 1);
		gx_usage_fd(2, argv[0]); close(fd); return 2;
	}
	(void)o_verbose; (void)streq;

	if (o_file) {
		int lf = open(o_file, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (lf < 0) lf = -errno;
		if (lf < 0) { errf("can't open log file %s\n", o_file); close(fd); return -1; }
		g_out_fd = lf;
	}
	if (o_timeout && o_count) { errf("-C option ignored\n"); o_count = 0; }

	int sfd = gx_socket_open();
	if (sfd < 0) { errf("socket open failed!\n"); if (g_out_fd != 1) close(g_out_fd); close(fd); return -1; }

	int flags = 0;
	if (gx_if_flags(sfd, "dbg", &flags) != 0) {
		errf("[%s] ioctl SIOCGIFFLAGS failed\n", "dbg");
		close(sfd); if (g_out_fd != 1) close(g_out_fd); close(fd); return -1;
	}
	g_dbg_sfd = sfd;                           /* dbg_put_back restores these flags on every exit below */
	g_dbg_orig = flags;
	if ((flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING)) {
		errf("try to bring device up: %s\n", "ifconfig dbg up");
		gx_system("ifconfig dbg up");
		if (gx_if_flags(sfd, "dbg", &flags) != 0 || (flags & (IFF_UP | IFF_RUNNING)) != (IFF_UP | IFF_RUNNING)) {
			errf("[%s] the device is not up\n", "dbg");
			dbg_put_back(); close(sfd); if (g_out_fd != 1) close(g_out_fd); close(fd); return -1;
		}
	}
	gx_if_setflags(sfd, "dbg", flags | IFF_PROMISC);
	int ifindex = 0;
	if (gx_if_index(sfd, "dbg", &ifindex) != 0) {
		errf("[%s] ioctl SIOCGIFINDEX failed\n", "dbg");
		dbg_put_back(); close(sfd); if (g_out_fd != 1) close(g_out_fd); close(fd); return -1;
	}
	if (gx_if_bind(sfd, ifindex) != 0) {
		errf("[%s] bind error\n", "dbg");
		dbg_put_back(); close(sfd); if (g_out_fd != 1) close(g_out_fd); close(fd); return -1;
	}

	errf("gexdump: writing GPE exception config; it is restored on exit (incl. SIGINT/SIGTERM). A SIGKILL (-9) cannot restore it - avoid it.\n");

	if (ex_cfg_apply() != 0) {
		/* a partial apply still needs restoring: */
		ex_cfg_restore();
		dbg_put_back(); close(sfd); if (g_out_fd != 1) close(g_out_fd); close(fd); return -1;
	}

	/* capture loop */
	static unsigned char pkt[GX_PKT_MAX + 8];   /* +8 headroom: -o 2 dumps `pktlen` (=recv len n ≤ GX_PKT_MAX) bytes
	                                               from offset 8, so it reads up to pkt[8+n-1] = pkt[2055] at the max.
	                                               recv below still caps at GX_PKT_MAX, so these 8 stay static-zero =
	                                               the vendor's "zeroed tail", and the read stays in-bounds. */
	while (!g_stop) {
		if (o_count && g_pkt_count >= o_count) break;
		long r = gx_capture_wait(sfd);
		if (g_stop) break;
		if (r <= 0) {
			if (o_timeout) break;         /* select timeout with -T ends capture */
			continue;
		}
		long n = gx_capture_recv(sfd, pkt, GX_PKT_MAX);
		if (n < 8) {
			if (n > 0) errf("[%s] wrong packet size %d!\n", "dbg", (int)n);
			continue;
		}
		if (o_action == 0) {
			if (gx_capture_send(sfd, pkt, n) != n)
				errf("[%s] packet pass failed!\n", "dbg");
		}
		if (decode_packet(pkt, n))
			g_pkt_count++;
	}

	ex_cfg_restore();                          /* single teardown restore (idempotent) */
	dbg_put_back();                            /* clear PROMISC; down again when this run brought it up */
	close(sfd);
	if (g_out_fd != 1) close(g_out_fd);
	close(fd);
	outf("\npkt_count=%u\n", g_pkt_count);   /* DATA: a blank line precedes pkt_count */
	return 0;
}
