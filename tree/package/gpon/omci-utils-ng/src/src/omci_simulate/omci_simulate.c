/* SPDX-License-Identifier: GPL-2.0-only */
#include "pipe_client.h"
#include "omci_cli_call.h"
#include "str/str.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "../common/omng_paths.h"
#include "../common/omng_build.h" /* -v: which build of omci-utils-ng this is */
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>

#define SIM_LINE_MAX 8192           /* vendor: char buf[8192], fgets */
#define ONU_BIN OMNG_BIN_ONU
#define ONU_WAIT_MS 30000
#define REQ_MAX  (SIM_LINE_MAX + 32)
#define REPLY_MAX 512

int main(int argc, char **argv, char **envp);
extern char **environ;                 /* POSIX: the program declares it (musl: <unistd.h> only with _GNU_SOURCE) */

static char line[SIM_LINE_MAX];
static char req[REQ_MAX];
static char reply[REPLY_MAX];
static struct { int fd; u32 pos, len; bool eof; int err; char buf[8192]; } in;

/* a signal asks us to stop; the restore then runs from normal context (async-signal-safe: only a flag is set). */
static volatile int g_stop;
static void on_signal(int sig) { (void)sig; g_stop = 1; }

/* fgets(line, SIM_LINE_MAX, fp): at most SIM_LINE_MAX-1 bytes, keeps the trailing '\n' (the vendor does NOT strip it). */
static bool read_line(void)
{
	u32 n = 0;
	while (n < SIM_LINE_MAX - 1) {
		if (in.pos == in.len) {
			if (in.eof) break;
			long k = read(in.fd, in.buf, sizeof in.buf);
			if (k < 0) k = -errno;
			if (k == -EINTR) continue;
			if (k <= 0) {
				in.eof = true;
				if (k < 0) in.err = (int)-k;
				break;
			}
			in.pos = 0;
			in.len = (u32)k;
		}
		char ch = in.buf[in.pos++];
		line[n++] = ch;
		if (ch == '\n') break;
	}
	line[n] = 0;
	return n > 0;
}

/* parse a signed decimal that follows the first occurrence of `key` in `s`. false if `key` is absent or no digit
 * follows it. Models the vendor's sscanf("errorcode=%d ...") field by field. */
static bool parse_after(const char *s, const char *key, int *out)
{
	const char *p = strstr(s, key);
	if (!p)
		return false;
	p += strlen(key);
	while (*p == ' ' || *p == '\t')
		p++;
	bool neg = false;
	if (*p == '-') { neg = true; p++; }
	else if (*p == '+') p++;
	if (*p < '0' || *p > '9')
		return false;
	int v = 0;
	for (; *p >= '0' && *p <= '9'; p++)
		v = v * 10 + (*p - '0');
	*out = neg ? -v : v;
	return true;
}

/* one request to omcid's command line: the reply is captured in `reply` (NOT echoed to stdout). 0 = the reply came whole;
 * 1 = a failure, said on stderr (omci_cli_call.h) */
static u32 g_total_ms;
static int xact(const char *request)
{
	struct omci_cli_out out = { -1, reply, sizeof reply, 0 };
	return omci_cli_call(request, (u32)strlen(request), &out, g_total_ms, 2);
}

/* action_timeout_get -> *saved. The vendor: send `action_timeout_get`, read ack, sscanf `errorcode=%d action_timeout=%d`
 * (needs 2 fields), errorcode must be >= 0. */
static bool atg(int *saved)
{
	if (xact("action_timeout_get\n") != 0)
		return false;
	int ec;
	if (!parse_after(reply, "errorcode=", &ec) || ec < 0)
		return false;
	return parse_after(reply, "action_timeout=", saved);
}

/* action_timeout_set <val>. The vendor: sprintf `action_timeout_set %u`, send, sscanf `errorcode=%d`, ok iff ec >= 0. */
static bool ats(unsigned val)
{
	char r[48];
	strbuf sb;
	sb_init(&sb, r, sizeof r);
	sb_puts(&sb, "action_timeout_set ");
	sb_putu(&sb, val);
	sb_putc(&sb, '\n');
	if (!sb_ok(&sb) || xact(r) != 0)
		return false;
	int ec;
	return parse_after(reply, "errorcode=", &ec) && ec >= 0;
}

/* msg_num_get: 1 and *num set on success, 0 on any failure (the vendor's -1). num == 0 is a valid "queue empty". */
static int mng(int *num)
{
	if (xact("msg_num_get\n") != 0)
		return 0;
	int ec;
	if (!parse_after(reply, "errorcode=", &ec) || ec < 0)
		return 0;
	return parse_after(reply, "num=", num) ? 1 : 0;
}

/* Replay ONE rx line: send `raw_message_recv <rest>` (WHOLE, no cut), retrying up to 100x while the reply is
 * errorcode=-15 (the exact vendor framing: the vendor does `fprintf(cmd, "%s\n", "raw_message_recv <rest>")`, and
 * <rest> still carries its trailing '\n' from fgets, so the wire request ends in "\n\n"). Returns false on a transport
 * failure (the vendor then abandons the replay and goes straight to the drain). */
static bool replay_rx(const char *rest)
{
	strbuf sb;
	sb_init(&sb, req, sizeof req);
	sb_puts(&sb, "raw_message_recv ");
	sb_puts(&sb, rest);      /* rest keeps its trailing '\n' */
	sb_putc(&sb, '\n');      /* the send format is "%s\n" */
	if (!sb_ok(&sb))
		return true;            /* an over-long line: skip it, as the vendor's bounded buffers would */
	for (int tries = 0; tries < 100 && !g_stop; tries++) {
		if (xact(req) != 0)
			return false;       /* send/read failure: vendor jumps to the drain */
		int ec;
		if (!parse_after(reply, "errorcode=", &ec) || ec != -15)
			break;              /* done (success, or an error that is not -15) */
	}
	return true;
}

/* `ploam ds|` (THE ONE ADDITION above): field 2 of '|' (a trailing '\n' dropped), cut at its 12th space, the words (space /
 * tab / newline separated) each as 0x<word> -> `onu ploamdi 0x.. …`, then `onu ploamsg` */
static void run_onu(const char *const *av)
{
	signal(SIGPIPE, SIG_DFL);                   /* the child must not inherit our SIG_IGN */
	int pid = proc_spawn(av, (const char *const *)environ, NULL, NULL);
	signal(SIGPIPE, SIG_IGN);
	if (pid < 0) {
		char t[32];
		pc_say(2, av[0], ": ", pc_strerror(-pid, t), "\n", NULL);
		return;
	}
	(void)proc_wait(pid, ONU_WAIT_MS);
}

static void replay_ploam(const char *l)
{
	static char f[SIM_LINE_MAX], words[SIM_LINE_MAX * 2];
	const char *av[64];                                 /* 12 words after the cut (more only with tabs) */
	const char *p = strchr(l, '|');
	if (!p) return;
	p++;
	u32 n = 0, spaces = 0;
	for (; *p && *p != '|' && n + 1 < sizeof f; p++) {
		if (*p == ' ' && ++spaces >= 12) break;            /* truncate_fields(msg, 12) */
		f[n++] = *p;
	}
	if (n && f[n - 1] == '\n') n--;
	f[n] = 0;
	u32 na = 0, w = 0;
	av[na++] = ONU_BIN;
	av[na++] = "ploamdi";
	for (char *s = f; *s && na < ARRAY_LEN(av) - 1;) {
		while (*s == ' ' || *s == '\t' || *s == '\n') s++;
		if (!*s) break;
		char *e = s;
		while (*e && *e != ' ' && *e != '\t' && *e != '\n') e++;
		u32 k = (u32)(e - s);
		if (w + k + 3 > sizeof words) break;
		av[na++] = words + w;
		words[w++] = '0';
		words[w++] = 'x';
		memcpy(words + w, s, k);
		w += k;
		words[w++] = 0;
		s = e;
	}
	av[na] = NULL;
	run_onu(av);
	const char *sg[] = { ONU_BIN, "ploamsg", NULL };
	run_onu(sg);
}

/* the rest of the line after the 7th '|', iff the line STARTS with "rx" and has >= 7 '|'. NULL otherwise. */
static const char *rx_rest(const char *l)
{
	if (l[0] != 'r' || l[1] != 'x')
		return NULL;
	int bars = 0;
	for (const char *p = l; *p; p++)
		if (*p == '|' && ++bars == 7)
			return p + 1;
	return NULL;
}

/* the usage text and the -v line are ours: what the tool does, and which build of omci-utils-ng it is */
static const char USAGE_FWD[] =
	"Replays a recording into the running OMCI daemon, with no OLT: each OMCI message the\n"
	"recording holds as received is given to the daemon, and each downstream PLOAM line to the driver.\n"
	"FILE is a daemon log (an onu_control.log).\n";

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	pc_process_init();

	const char *file = NULL;
	if (argc > 1 && !str_eq(argv[1], "-h") && !str_eq(argv[1], "--help"))
		file = (str_eq(argv[1], "-v") || str_eq(argv[1], "--version")) ? NULL : argv[1];
	/* -h / --help and -v / --version exit 0 (the vendor: 255, as for an error); no FILE is a usage error, on stderr,
	 * rc 2 (the vendor: the usage on stdout, 255); an unknown option is named (the vendor opened it as the input file) */
	if (argc > 1 && (str_eq(argv[1], "-h") || str_eq(argv[1], "--help"))) {
		pc_say(1, "Usage: ", argv[0], " [FILE]\n", NULL);   /* vendor: printf("Usage: %s [FILE]\n", argv[0]) */
		pc_say(1, USAGE_FWD, NULL);
		return 0;
	}
	if (argc < 2 || (argv[1][0] == '-' && argv[1][1] && !str_eq(argv[1], "-v") && !str_eq(argv[1], "--version"))) {
		if (argc >= 2)
			pc_say(2, "omci_simulate: unknown option '", argv[1], "'\n", NULL);
		else
			pc_say(2, "omci_simulate: name the input FILE\n", NULL);
		pc_say(2, "Usage: ", argv[0], " [FILE]\n", NULL);
		pc_say(2, USAGE_FWD, NULL);
		return 2;
	}
	if (str_eq(argv[1], "-v") || str_eq(argv[1], "--version")) {
		const char *rec = omng_build_record(), *a0 = strrchr(argv[0], '/');
		a0 = a0 ? a0 + 1 : argv[0];
		pc_say(1, a0, ", part of ", rec ? rec : "omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)", "\n", NULL);
		return 0;
	}

	if (access(file, 0) != 0 || (in.fd = open(file, O_RDONLY | O_CLOEXEC)) < 0) {
		pc_say(2, "Can't open input file '", file, "'\n", NULL);
		return -1;
	}

	sigaction(SIGINT, &(struct sigaction){ .sa_handler = on_signal }, NULL);
	sigaction(SIGTERM, &(struct sigaction){ .sa_handler = on_signal }, NULL);
	sigaction(SIGHUP, &(struct sigaction){ .sa_handler = on_signal }, NULL);

	g_total_ms = omci_cli_total_ms();

	int saved = 0;
	if (!atg(&saved)) {
		close(in.fd);
		pc_say(2, "Can't get action timeout\n", NULL);      /* nothing to restore: ats was never changed */
		return -1;
	}
	if (!ats(10000)) {
		close(in.fd);
		pc_say(2, "Can't set action timeout\n", NULL);
		return -1;
	}
	/* from here ats is 10000 and MUST be restored on EVERY exit path (THE FIX). */

	bool transport_ok = true;
	while (transport_ok && !g_stop && read_line()) {
		const char *rest = rx_rest(line);
		if (rest)
			transport_ok = replay_rx(rest);
		if (transport_ok && !g_stop && strstr(line, "ploam ds|"))
			replay_ploam(line);
	}
	close(in.fd);

	int rc = 0;
	if (!g_stop) {
		pc_say(1, "Wait until all messages are handled", NULL);   /* vendor: printf, no newline */
		int prev = 0;
		bool first = true;
		for (;;) {
			if (g_stop)
				break;
			int num;
			if (!mng(&num)) {
				pc_say(1, "\n", NULL);
				pc_say(2, "Can't get number of messages in the queue; restoring action timeout anyway\n", NULL);
				rc = -1;
				break;
			}
			if (num == 0) {
				pc_say(1, "\n", NULL);
				break;
			}
			if (!first && num > prev) {
				pc_say(1, "\n", NULL);
				pc_say(2, "Number of messages increased while waiting for all messages to be handled; "
				       "restoring action timeout anyway\n", NULL);
				rc = -1;
				break;
			}
			pc_say(1, ".", NULL);
			prev = num;
			first = false;
			mono_sleep_ms(1000);
		}
	}

	/* THE FIX: restore on normal exit, drain error (rc == -1 above) AND a signal (g_stop). */
	if (!ats((unsigned)saved))
		pc_say(2, "Can't restore action timeout\n", NULL);
	return rc;
}
