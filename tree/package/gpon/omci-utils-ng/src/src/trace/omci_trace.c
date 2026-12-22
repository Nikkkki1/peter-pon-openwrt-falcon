/* SPDX-License-Identifier: GPL-2.0-only */
#include "trace_dec.h"
#include "omci_keep.h"
#include "str/str.h"
#include "parse/parse.h"
#include "io/io.h"
#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <poll.h>
#include <signal.h>

#define FOLLOW_MS 250           /* --follow: how often the recording is looked at (a stat of the path, its header's head) */

static struct trc_rec rec;
static char obuf[65536];      /* (a format-3 record of a 2 KB message renders to ~20 KB of JSON) */

#define USAGE_TEXT \
	"usage: omci_trace [--json | --assist | --pcap FILE | --raw] [--mask | --no-mask] [--since SEQ] [--last N]\n" \
	"                  [--hex] [--follow] [--file PATH]\n" \
	"  the OMCI messages omcid exchanged with the OLT (both directions, as sent), oldest first. Credentials are KEPT and\n" \
	"  MARKED: a text/raw line holding one ends with \"[secret]\", a JSON record or attribute holding one has\n" \
	"  \"secret\": true (the record's \"secret_mask\" marks its hex)\n" \
	"  --mask        blank every marked byte (for a report that leaves the unit); --no-mask: the default\n" \
	"  --json        one JSON document (records with decoded type, class, result, attributes)\n" \
	"  --assist      the records the Connection Assistant reads, as one JSON document\n" \
	"  --pcap FILE   a libpcap file (\"-\" = stdout) for Wireshark: one Ethernet frame per message, ethertype 0x88B5,\n" \
	"                the recorded bytes (with --mask the masked ones); the direction is in the MAC addresses\n" \
	"                (OLT 02:00:00:4f:4c:54, ONU 02:00:00:4f:4e:55). Wireshark needs an OMCI plugin for 0x88B5.\n" \
	"  --keep LIST   (--mask --pcap) mask every value but the attributes LIST names, as CLASS:MASK,... (MASK in hex, its\n" \
	"                top bit attribute 1): masked bytes read 'x', the checksum is made anew (pon_watch --scrub-omci --pcap)\n" \
	"  --raw         seq clock_s dir len flags hex, one line per record\n" \
	"  --since SEQ   only records with seq > SEQ;  --last N  only the newest N\n" \
	"  --hex         (text) each message's bytes on a line under it: \"      [hex: …]\" (with --mask, masked bytes read 00)\n" \
	"  --follow      (text, --raw, --pcap) then keep printing new messages as they come, also after omcid made its\n" \
	"                recording anew; ends on Ctrl-C or when the output is closed (exit 0). Live in Wireshark:\n" \
	"                ssh root@<module> omci_trace --pcap - --follow | wireshark -k -i -\n" \
	"  --file PATH   read PATH instead of " OLOG_PATH ", or one of the\n" \
	"                logs omcid keeps for the whole boot: " OKEEP_FIRST_PATH " (the first provisioning),\n" \
	"                " OKEEP_LATEST_PATH " (the latest one), " OKEEP_REFUSED_PATH "\n" \
	"                (every distinct OLT request omcid refused or did not answer, with its answer)\n" \
	"  exit 0 ok, 2 a usage error or no recording to read, 3 the output could not be written\n"

static int usage(void)
{
	io_write_str(2, USAGE_TEXT);
	return 2;
}

static int usage_bad(const char *what, const char *arg)
{
	dprintf(2, "omci_trace: %s%s%s\n", what, arg ? " " : "", arg ? arg : "");
	return usage();
}

static const char *g_out_name = "the output";
static const char *g_keep;      /* --keep LIST */
static bool g_follow, g_gone;   /* --follow; its output's reader has gone (EPIPE): the end, rc 0, said nowhere */
static int out_failed(void)
{
	static bool said;
	int e = errno;
	if (g_follow && e == EPIPE) g_gone = true;
	else if (!said)
		dprintf(2, "omci_trace: cannot write %s: %s\n", g_out_name, e ? strerror(e) : "the record does not fit");
	said = true;
	return 3;
}

/* write the buffer out when it is past half full (or at the end) */
static int flush(int fd, strbuf *sb, bool force)
{
	if (!sb_ok(sb)) { errno = 0; out_failed(); return -1; }
	if (!force && sb->len < sizeof obuf / 2u) return 0;
	errno = 0;
	if (sb->len && io_write_all(fd, sb->buf, sb->len) != (long)sb->len) { out_failed(); return -1; }
	sb_reset(sb);
	return 0;
}

static int out_rc(void)
{
	return g_gone ? 0 : 3;
}

static void get(const struct trc_src *src, u32 i, bool mask)
{
	trc_get(src, i, &rec);
	if (mask && g_keep) { trc_mask_but(&rec, g_keep); return; }
	if (mask) trc_mask(&rec);
}

/* the recording, mapped read-only, and the work memory of its snapshot (one copy: trc_load) */
struct ring {
	void *map, *work;
	u64 size;
	u32 wb;
	dev_t dev;
	ino_t ino;
};

static void ring_drop(struct ring *g)
{
	if (g->map) munmap(g->map, (size_t)g->size);
	if (g->work) munmap(g->work, g->wb);
	memset(g, 0, sizeof *g);
}

/* map path and load its snapshot into src / inf: 0, else 2 (said on stderr unless quiet; nothing of g changed) */
static int ring_open(const char *path, struct ring *g, struct trc_src *src, struct trc_info *inf, bool quiet)
{
	struct ring n = { 0 };
	struct stat st;
	int fd, r, me;

	fd = open(path, O_RDONLY | O_CLOEXEC, 0);
	if (fd < 0) fd = -errno;
	if (fd < 0) {
		if (!quiet) dprintf(2, "omci_trace: cannot open %s: %s; no OMCI recording (is omcid running?)\n", path, strerror(-fd));
		return 2;
	}
	if (fstat(fd, &st) || st.st_size < 64 || st.st_size > (s64)(64u << 20)) {
		close(fd);
		if (!quiet) dprintf(2, "omci_trace: %s is not an OMCI recording (its size)\n", path);
		return 2;
	}
	n.size = (u64)st.st_size;
	n.dev = st.st_dev;
	n.ino = st.st_ino;
	n.map = mmap(NULL, (size_t)n.size, PROT_READ, MAP_SHARED, fd, 0);
	me = n.map == MAP_FAILED ? errno : 0;
	close(fd);
	if (n.map == MAP_FAILED) {
		if (!quiet) dprintf(2, "omci_trace: cannot read %s: %s\n", path, strerror(me));
		return 2;
	}
	n.wb = trc_work_bytes(n.map, n.size);
	n.work = n.wb ? mmap(NULL, n.wb, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) : NULL;
	if (n.wb && n.work == MAP_FAILED) {
		n.work = NULL;
		if (!quiet) dprintf(2, "omci_trace: cannot get %u bytes of memory for the copy\n", n.wb);
		ring_drop(&n);
		return 2;
	}
	r = trc_load(n.map, n.size, n.work, n.wb, src, inf);
	if (r) {
		static const char *const why[] = { "", "too small", "bad magic", "another version", "another layout", "memory" };
		if (!quiet) dprintf(2, "omci_trace: %s is not an OMCI recording this reader knows (%s)\n", path, why[-r]);
		ring_drop(&n);
		return 2;
	}
	ring_drop(g);
	*g = n;
	return 0;
}

/* the selection's records into out: a pcap frame, a --raw line or the text (+ --hex); each = written out per record (--follow) */
static int emit(int out, strbuf *sb, const struct trc_src *src, const char *pcap, bool raw, bool hex, bool mask, bool each)
{
	static u8 b[TRC_PCAP_REC_MAX];
	for (u32 i = src->lo; i < src->hi; i++) {
		get(src, i, mask);
		if (pcap) {
			u32 n = trc_pcap_rec(b, &rec);
			if (sb->len + n > sizeof obuf && flush(out, sb, true)) return -1;
			sb_putn(sb, b, n);
		} else {
			if (raw) trc_raw(sb, &rec);
			else trc_text(sb, &rec);
			if (hex) trc_hex(sb, &rec);
		}
		if (flush(out, sb, each)) return -1;
	}
	return 0;
}

static volatile sig_atomic_t g_stop;
static void on_stop(int sig)
{
	(void)sig;
	g_stop = 1;
}

/* --follow: every FOLLOW_MS, the records after the last one read (seen = the recording's count at the last snapshot); the
 * recording made anew (another file at the path) is read from its first record. Ends on SIGINT / SIGTERM or the output's
 * reader gone: 0; a write that failed otherwise: 3. *frames / *skipped count what it wrote / what was gone before it read. */
static int follow(const char *path, struct ring *g, struct trc_src *src, int out, strbuf *sb, const char *pcap, bool raw,
		  bool hex, bool mask, u32 *frames, u32 *skipped)
{
	u32 seen = src->w1;
	for (;;) {
		struct pollfd p = { .fd = out, .events = 0, .revents = 0 };
		struct trc_info inf;
		struct stat st;
		bool anew;
		if (g_stop) return 0;
		/* a pipe whose reader closed reports POLLERR at once; a file, a tty or a live pipe only the timeout */
		if (poll(&p, 1, FOLLOW_MS) > 0 && (p.revents & (POLLERR | POLLHUP | POLLNVAL))) return 0;
		if (g_stop) return 0;
		if (stat(path, &st)) continue;                       /* removed: omcid makes the next one */
		/* (the old file stays mapped here, so a new one never has its inode) */
		anew = st.st_dev != g->dev || st.st_ino != g->ino;
		if (anew) {
			if (ring_open(path, g, src, &inf, true)) continue;
			seen = 0;
			if (!pcap && !raw)
				sb_puts(sb, "# omci_trace: the recording was made anew (omcid's log replaced): its records follow, "
					     "numbered from 1\n");
		} else {
			const struct olog_hdr *h = g->map;
			if (__atomic_load_n(&h->head, __ATOMIC_ACQUIRE) == seen) continue;
			if (trc_load(g->map, g->size, g->work, g->wb, src, &inf)) continue;
		}
		trc_select(src, true, seen, 0);
		*frames += src->hi - src->lo;
		*skipped += src->skipped;
		if (emit(out, sb, src, pcap, raw, hex, mask, true) || flush(out, sb, true)) return out_rc();
		seen = src->w1;
	}
}

int main(int argc, char **argv, char **envp)
{
	const char *path = OLOG_PATH, *pcap = NULL;
	bool json = false, raw = false, assist = false, since_set = false, mask = false, no_mask = false, hex = false;
	u32 since = 0, last = 0, i, frames, skipped;
	int out = 1, r;
	struct trc_info inf;
	struct trc_src src;
	struct ring g = { 0 };
	strbuf sb;
	(void)envp;

	for (int k = 1; k < argc; k++) {
		const char *a = argv[k], *v = k + 1 < argc ? argv[k + 1] : NULL;
		if (str_eq(a, "--json")) json = true;
		else if (str_eq(a, "--assist")) assist = true;
		else if (str_eq(a, "--raw")) raw = true;
		else if (str_eq(a, "--hex")) hex = true;
		else if (str_eq(a, "--mask")) mask = true;
		else if (str_eq(a, "--no-mask")) no_mask = true;
		else if (str_eq(a, "--follow")) g_follow = true;
		else if (str_eq(a, "--pcap") && v) { pcap = v; k++; }
		else if (str_eq(a, "--file") && v) { path = v; k++; }
		else if (str_eq(a, "--keep") && v) { g_keep = v; k++; }
		else if (str_eq(a, "--since") && v) {
			if (parse_u32_full(v, 10, &since) != 0) return usage_bad("--since takes a record number 0 or more, not", v);
			since_set = true;
			k++;
		} else if (str_eq(a, "--last") && v) {
			if (parse_u32_full(v, 10, &last) != 0 || !last) return usage_bad("--last takes a count 1 or more, not", v);
			k++;
		} else if (str_eq(a, "--help") || str_eq(a, "-h")) {
			io_write_str(1, USAGE_TEXT);
			return 0;
		} else if (!v && (str_eq(a, "--pcap") || str_eq(a, "--file") || str_eq(a, "--keep") || str_eq(a, "--since") || str_eq(a, "--last"))) {
			return usage_bad(a, "needs a value");
		} else {
			return usage_bad(a[0] == '-' ? "unknown option" : "unexpected argument", a);
		}
	}
	if ((json ? 1 : 0) + (raw ? 1 : 0) + (assist ? 1 : 0) + (pcap ? 1 : 0) > 1)
		return usage_bad("give only one of --json, --assist, --pcap, --raw", NULL);
	if (mask && no_mask) return usage_bad("give --mask or --no-mask, not both", NULL);
	if (hex && (json || raw || assist || pcap)) return usage_bad("--hex is for the text output (--json and --raw carry the bytes)", NULL);
	if (g_follow && (json || assist)) return usage_bad("--follow is for the text, --raw and --pcap outputs (a JSON document ends)", NULL);
	if (g_keep && (!mask || !pcap)) return usage_bad("--keep goes with --mask --pcap", NULL);
	(void)no_mask;                                       /* a pcap is no longer masked by default */

	if ((r = ring_open(path, &g, &src, &inf, false))) return r;
	trc_select(&src, since_set, since, last);
	if (g_follow) {
		/* ends with rc 0: Ctrl-C / a kill, or the reader of the output gone (EPIPE instead of a SIGPIPE death) */
		struct sigaction sa;
		memset(&sa, 0, sizeof sa);
		sa.sa_handler = on_stop;                     /* (no SA_RESTART: the wait returns at once) */
		sigaction(SIGINT, &sa, NULL);
		sigaction(SIGTERM, &sa, NULL);
		signal(SIGPIPE, SIG_IGN);
	}
	frames = src.hi - src.lo;
	skipped = src.skipped;

	if (pcap) {
		static u8 b[TRC_PCAP_HDR];
		if (!str_eq(pcap, "-")) {
			out = open(pcap, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
			if (out < 0) out = -errno;
			if (out < 0) {
				dprintf(2, "omci_trace: cannot create %s: %s\n", pcap, strerror(-out));
				return 3;
			}
			g_out_name = pcap;
		}
		sb_init(&sb, obuf, sizeof obuf);
		trc_pcap_header(b);
		sb_putn(&sb, b, TRC_PCAP_HDR);
		if (emit(out, &sb, &src, pcap, false, false, mask, false) || flush(out, &sb, true)) return out_rc();
		if (g_follow && (r = follow(path, &g, &src, out, &sb, pcap, false, false, mask, &frames, &skipped))) return r;
		if (g_gone) return 0;
		if (out != 1 && close(out)) return out_failed();
		dprintf(2, "omci_trace: %u frames written (%u skipped: being written or overwritten)\n", frames, skipped);
		return 0;
	}

	sb_init(&sb, obuf, sizeof obuf);
	if (assist) {
		/* trace_norm's document (diagnose.uc): "assist" marks it (read_trace drops it); held = what the recording holds now */
		u32 held = inf.held, used = 0;
		bool any = false;
		if (!inf.enabled) {
			sb_printf(&sb, "{\"assist\":1,\"available\":false,\"reason\":\"off\",\"records\":[],\"held\":%u}\n", held);
			return flush(1, &sb, true) ? 3 : 0;
		}
		sb_puts(&sb, "{\"assist\":1,\"available\":true,\"reason\":null,\"records\":[");
		for (i = src.lo; i < src.hi; i++) {
			get(&src, i, mask);
			used += rec.len >= 8u;
			any |= trc_assist_rec(&sb, &rec, any);
			if (flush(1, &sb, false)) return 3;
		}
		sb_printf(&sb, "\n],\"count\":%u,\"total\":%u,\"held\":%u,\"identity\":[", used, src.hi - src.lo, held);
		any = false;
		for (i = src.lo; i < src.hi; i++) {
			get(&src, i, mask);
			any |= trc_assist_ident(&sb, &rec, any);
			if (flush(1, &sb, false)) return 3;
		}
		sb_puts(&sb, "\n]}\n");
	} else if (json) {
		sb_printf(&sb, "{\"version\":2,\"tool\":\"%s\",\"ring\":{\"written\":%u,\"slots\":%u,\"created_s\":%u,"
			     "\"enabled\":%s", TRC_VERSION, inf.head, inf.slots, inf.created_s, inf.enabled ? "true" : "false");
		sb_printf(&sb, ",\"bytes\":%u", inf.bytes);    /* (slots = the records the log holds) */
		if (inf.kind) {                /* a kept log (omci_keep.h) */
			const char *k = olog_kind_name(inf.kind), *e = olog_end_name(inf.state);
			sb_puts(&sb, ",\"kept\":{\"kind\":");
			if (k) omng_json_str(&sb, k);
			else sb_puts(&sb, "null");
			sb_printf(&sb, ",\"open\":%s,\"ended\":", inf.kind != OLOG_KIND_REFUSED && !inf.state ? "true" : "false");
			if (e) omng_json_str(&sb, e);
			else sb_puts(&sb, "null");
			sb_printf(&sb, ",\"opened_s\":%u,\"not_kept\":%u}", inf.opened_s, inf.not_kept);
		}
		sb_printf(&sb, "},\"masked\":%s,\"skipped\":%u,\"records\":[", mask ? "true" : "false", src.skipped);
		for (i = src.lo; i < src.hi; i++) {
			get(&src, i, mask);
			if (i > src.lo) sb_putc(&sb, ',');
			sb_putc(&sb, '\n');
			trc_json(&sb, &rec);
			if (flush(1, &sb, false)) return 3;
		}
		sb_puts(&sb, "\n]}\n");
	} else {
		static const char *const ended[OLOG_END_N] = { "still open", "ended: 60 s without an OLT message",
			"ended: 600 s after its MIB reset, the OLT still talking", "ended: it was full, and the OLT's next MIB reset began the next one",
			"ended: omci.log was made anew" };
		_Static_assert(OLOG_KEEP_QUIET_S == 60u && OLOG_KEEP_CAP_S == 600u, "the header line names the rule's numbers");
		if (!raw && (inf.kind == OLOG_KIND_FIRST || inf.kind == OLOG_KIND_LATEST))
			sb_printf(&sb, "# omci_trace: %u record(s) shown; the %s, kept by omcid apart from the ring: from %u s before the "
				     "OLT's MIB reset at t=%us; %s; %u record(s) not kept (it was full); credentials %s\n", src.hi - src.lo,
				     inf.kind == OLOG_KIND_FIRST ? "first provisioning since the boot" : "latest re-provisioning",
				     OLOG_KEEP_QUIET_S, inf.opened_s, inf.state < OLOG_END_N ? ended[inf.state] : "ended",
				     inf.not_kept, mask ? "MASKED" : "SHOWN (a line holding one is tagged [secret] at its end)");
		else if (!raw && inf.kind == OLOG_KIND_REFUSED)
			sb_printf(&sb, "# omci_trace: %u record(s) shown; every distinct OLT request omcid refused or did not answer since the "
				     "boot, the first time it came, each followed by omcid's answer (numbered by this log; t= is the "
				     "recording's clock); %u request(s) not kept (it was full); credentials %s\n", src.hi - src.lo,
				     inf.not_kept, mask ? "MASKED" : "SHOWN (a line holding one is tagged [secret] at its end)");
		else if (!raw)
			sb_printf(&sb, "# omci_trace: %u record(s) shown, %u written since the ring was created (it holds the "
				     "last %u), %u skipped (being written or overwritten); recording %s; credentials %s\n", src.hi - src.lo,
				     inf.head, inf.slots, src.skipped, inf.enabled ? "ON" : "OFF (gpon.onu.omci_record = 0)",
				     mask ? "MASKED" : "SHOWN (a line holding one is tagged [secret] at its end)");
		if (emit(1, &sb, &src, NULL, raw, hex, mask, false)) return out_rc();
		if (g_follow) {
			if (flush(1, &sb, true)) return out_rc();
			return follow(path, &g, &src, 1, &sb, NULL, raw, hex, mask, &frames, &skipped);
		}
	}
	return flush(1, &sb, true) ? 3 : 0;
}
