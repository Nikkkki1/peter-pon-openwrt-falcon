/* SPDX-License-Identifier: GPL-2.0-only */
#include "ug.h"
#include "omng_status.h"
#include "str/str.h"
#include "gpon/gpon.h"
#include "parse/parse.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <signal.h>

#define OCTRLG_CAP  4096u
#define STATUS_CAP  65536u
#define TCONT_CAP   8192u
#define ALARM_CAP   4096u

static char octrlg_buf[OCTRLG_CAP];
static char status_buf[STATUS_CAP];
static char tcont_buf[TCONT_CAP];
static char alarm_buf[ALARM_CAP];
static char out[16384];
static volatile int stop_sig;

static void on_signal(int sig)
{
	stop_sig = sig;
}

#ifdef UG_SANDBOX
static u64 sbx_clock_us;

static long read_octrlg(u32 n)
{
	char path[64];
	strbuf sb;
	const char *p, *e;
	u64 v;
	long r;
	sb_init(&sb, path, sizeof path);
	sb_printf(&sb, "sbx/octrlg.%u", n);
	r = io_read_file(path, octrlg_buf, sizeof octrlg_buf);
	if (r < 0) return r;
	p = strstr(octrlg_buf, "t_us=");
	if (p && !parse_u64(p + 5, &e, 10, &v)) sbx_clock_us = v;
	p = strstr(octrlg_buf, "signal=");
	if (p && !parse_u64(p + 7, &e, 10, &v)) kill(getpid(), (int)v);
	return r;
}
static long read_status(u32 n)
{
	return io_read_file(n ? "sbx/status.1" : "sbx/status.0", status_buf, sizeof status_buf);
}
static long read_tcont(void)
{
	return io_read_file("sbx/tcont_grant", tcont_buf, sizeof tcont_buf);
}
static long read_alarm(u32 n)
{
	return io_read_file(n ? "sbx/gtc_alarm.1" : "sbx/gtc_alarm.0", alarm_buf, sizeof alarm_buf - 1);
}
static u64 now_us(void)
{
	return sbx_clock_us;
}
static void nap_ms(u32 ms)
{
	(void)ms;
}
#else
static long read_octrlg(u32 n)
{
	(void)n;
	return io_read_file("/proc/driver/onu/octrlg", octrlg_buf, sizeof octrlg_buf);
}
static long read_status(u32 n)
{
	(void)n;
	return io_read_file("/proc/driver/onu/status", status_buf, sizeof status_buf);
}
static long read_tcont(void)
{
	return io_read_file("/proc/driver/onu/tcont_grant", tcont_buf, sizeof tcont_buf);
}
static long read_alarm(u32 n)
{
	(void)n;
	return io_read_file("/proc/driver/onu/gtc_alarm", alarm_buf, sizeof alarm_buf - 1);
}
static u64 now_us(void)
{
	return mono_us();
}
static void nap_ms(u32 ms)
{
	mono_sleep_ms(ms);
}
#endif

static void usage_to(int fd)
{
	dprintf(fd, "usage: us_grant [--window MS] [--no-split]\n"
		      "  the upstream the OLT grants this ONU, from the OCTRLG counters over MS ms (default %u, %u-%u), read-only;\n"
		      "  one omci-ng/1 JSON document (tool us_grant) on stdout. Measure WHILE the router uploads: the cap shows only\n"
		      "  as a grant PLATEAU (load \"capped\"); load \"refused\" = the module refused some of the OLT's grants\n"
		      "  (lost_allocs), so the rate is not the OLT's. A diagnostic: never shown on a page.\n"
		      "  exit 0 ok, 2 a usage error or no OCTRLG view, 3 output not written\n",
		   UG_WINDOW_DEF_MS, UG_WINDOW_MIN_MS, UG_WINDOW_MAX_MS);
}

static int usage_bad(const char *what, const char *arg)
{
	dprintf(2, "us_grant: %s '%s'\n", what, arg);
	usage_to(2);
	return 2;
}

static int state_now(u32 n, struct ug_run *r)
{
	if (read_status(n) < 0) {
		r->errors |= UG_E_NO_STATUS;
		return -1;
	}
	int s = gpon_onu_status_state(status_buf);
	if (s < 0) r->errors |= UG_E_NO_STATUS;
	return s;
}

static bool lost_now(u32 n, u64 *v)
{
	long r = read_alarm(n);
	if (r < 0) return false;
	alarm_buf[r] = 0;
	return ug_parse_lost(alarm_buf, v) == 0;
}

/* one sample; 0 ok, else the UG_E_* bit that stops the window */
static u32 sample(u32 n, struct ug_ctr *c)
{
	if (read_octrlg(n) < 0) return n ? UG_E_LOST : UG_E_NO_OCTRLG;
	switch (ug_parse_octrlg(octrlg_buf, c)) {
	case UG_PARSE_OK: return 0;
	case UG_PARSE_INACTIVE: return UG_E_INACTIVE;
	default: return UG_E_PARSE;
	}
}

int main(int argc, char **argv, char **envp)
{
	static struct ug_acc acc;
	static struct ug_run run;
	struct ug_ctr prev, cur;
	u64 t0_ms = mono_ms(), t_first, t_prev, deadline, lost0 = 0, lost1 = 0;
	u32 n = 0, e;
	int rc = 0;
	bool have0;
	strbuf sb;
	(void)envp;

	memset(&run, 0, sizeof run);
	run.window_ms = UG_WINDOW_DEF_MS;
	run.split_wanted = true;
	for (int i = 1; i < argc; i++) {
		if (str_eq(argv[i], "--window") && i + 1 < argc) {
			if (parse_u32_full(argv[++i], 10, &run.window_ms) || run.window_ms < UG_WINDOW_MIN_MS ||
			    run.window_ms > UG_WINDOW_MAX_MS)
				return usage_bad("--window takes milliseconds in the range above, not", argv[i]);
		} else if (str_eq(argv[i], "--no-split")) {
			run.split_wanted = false;
		} else if (str_eq(argv[i], "--help") || str_eq(argv[i], "-h")) {
			usage_to(1);
			return 0;
		} else if (str_eq(argv[i], "--window")) {
			return usage_bad("this option needs a value:", argv[i]);
		} else {
			return usage_bad("unknown argument", argv[i]);
		}
	}
	sigaction(SIGINT, &(struct sigaction){ .sa_handler = on_signal }, NULL);
	sigaction(SIGTERM, &(struct sigaction){ .sa_handler = on_signal }, NULL);
	sigaction(SIGHUP, &(struct sigaction){ .sa_handler = on_signal }, NULL);
	ug_acc_init(&acc);

	run.state0 = state_now(0, &run);
	have0 = lost_now(0, &lost0);
	e = sample(n++, &prev);
	t_first = t_prev = now_us();
	if (e) {
		run.errors |= e;
		run.state1 = -1;
		rc = 2;
		/* a failure is said on stderr too (the document's errors carry the reason) */
		dprintf(2, "us_grant: the upstream grant counters cannot be read (not ranged, or no GPON driver); the document "
			   "says why\n");
	} else {
		deadline = t_first + (u64)run.window_ms * 1000u;
		for (;;) {
			u64 t;
			if (stop_sig) {
				run.errors |= UG_E_INTERRUPTED;
				break;
			}
			t = now_us();
			if (t >= deadline) break;
			nap_ms((u32)((deadline - t + 999u) / 1000u < UG_INTERVAL_MS ? (deadline - t + 999u) / 1000u : UG_INTERVAL_MS));
			e = sample(n++, &cur);
			if (e) {
				run.errors |= e;
				break;
			}
			t = now_us();
			(void)ug_acc_add(&acc, &prev, &cur, t - t_prev);
			prev = cur;
			t_prev = t;
		}
		run.elapsed_us = t_prev - t_first;
		run.state1 = state_now(1, &run);
		if (have0 && lost_now(1, &lost1) && lost1 >= lost0) {
			run.lost_have = true;
			run.lost_allocs = lost1 - lost0;
		} else {
			run.errors |= UG_E_NO_LOST;
		}
		if (run.split_wanted) {
			if (read_tcont() < 0) run.errors |= UG_E_NO_SPLIT;
			else if (ug_parse_tcont_grant(tcont_buf, run.ids, UG_MAX_IDS, &run.n_ids)) run.errors |= UG_E_SPLIT_PARSE;
			else run.split_read = true;
		}
	}
	run.cost_ms = mono_ms() - t0_ms;

	sb_init(&sb, out, sizeof out);
	omng_env_open(&sb, "us_grant", "omci-utils-ng us_grant " UG_VERSION, getpid());
	sb_puts(&sb, ",\"us_grant\":");
	ug_render(&sb, &acc, &run);
	omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	if (!sb_ok(&sb)) {
		dprintf(2, "us_grant: the document does not fit in %u bytes\n", (u32)sizeof out);
		return 3;
	}
	if (io_write_all(1, sb.buf, sb.len) != (long)sb.len) return 3;
	return rc;
}
