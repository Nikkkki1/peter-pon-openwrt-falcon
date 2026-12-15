/* SPDX-License-Identifier: GPL-2.0-only */
#include "omci_cli_call.h"
#include "pipe_client.h"
#include "../common/omci_cli.h"
#include "../common/omng_ubus.h"
#include "str/str.h"
#include "io/io.h"
#include "mono/mono.h"
#include <string.h>
#include <errno.h>
#include <sys/mman.h>

/* one page's reply as the CLI prints it: every byte below 0x20 may print as \u00XX (6 bytes) */
#define CAP_REPLY (6u * OMCI_CLI_PAGE + 65536u)
/* one page's text, decoded, + 1: a page larger than OMCI_CLI_PAGE is a contract breach, not a cut */
#define CAP_TEXT  (OMCI_CLI_PAGE + 2u)
/* the request as JSON: the same worst case */
#define CAP_REQ   (6u * OMCI_CLI_LINE_MAX + 64u)
#define BUSY_MS   100u

#define err_say(fd, ...) do { if ((fd) >= 0) pc_say((fd), __VA_ARGS__); } while (0)

static char *g_mem;   /* [reply | text | request], mapped at the first call (a process makes many: omci_simulate) */

u32 omci_cli_total_ms(void)
{
	return pc_env_ms("OMCI_PIPE", "_TOTAL_MS", PC_DEF_TOTAL_MS);
}

/* the ubus CLI's exit code as a plain line (its own text goes to /dev/null). An error of the call itself is printed by the CLI as
 * -status, i.e. 256 - status, when its stderr is no terminal (ubus cli.c ubus_cli_error); a failed lookup returns the status */
static void say_exit(int fd, int rc, int spawn_err)
{
	char d[12], t[32];
	int st = rc > 128 ? 256 - rc : rc;
	if (rc < 0 && spawn_err)
		err_say(fd, "Error: cannot run " OMNG_UBUS_BIN " (", pc_strerror(spawn_err, t), ")\n", NULL);
	else if (rc < 0)
		err_say(fd, "Error: " OMNG_UBUS_BIN " did not finish (", pc_strerror(-rc, t), ")\n", NULL);
	else if (st == 4)
		err_say(fd, "Error: omcid is not running (no ubus object omcid)\n", NULL);
	else if (st == 7)
		err_say(fd, "Error: Timeout waiting for response\n", NULL);
	else if (st == 3)
		err_say(fd, "Error: this omcid has no command line method (cli)\n", NULL);
	else if (rc == 255)
		err_say(fd, "Error: cannot connect to ubus\n", NULL);
	else
		err_say(fd, "Error: the ubus call to omcid failed (exit ", pc_itoa(rc, d), ")\n", NULL);
}

static int deliver(struct omci_cli_out *out, const char *text, u32 n, int err_fd)
{
	if (out->buf) {
		u32 room = out->cap > out->len + 1u ? out->cap - 1u - out->len : 0u;
		u32 k = n < room ? n : room;
		memcpy(out->buf + out->len, text, k);
		out->len += k;
		if (out->cap)
			out->buf[out->len] = '\0';
		return 0;
	}
	if (n) {
		long w = io_write_all(out->fd, text, n);
		if (w < 0) {
			char t[32];
			if (w != -EPIPE)                     /* the reader left: nothing to tell it (the FIFO client's rule) */
				err_say(err_fd, "Error writing reply: ", pc_strerror((int)-w, t), "\n", NULL);
			return 1;
		}
		out->len += n;
	}
	return 0;
}

int omci_cli_call(const char *req, u32 len, struct omci_cli_out *out, u32 total_ms, int err_fd)
{
	char *rep, *text, *json;
	strbuf sb;
	u64 end = mono_ms() + total_ms;
	if (out->buf && out->cap)
		out->buf[0] = '\0';
	out->len = 0;
	if (len == 1u && req[0] == '\n')
		return 0;                                    /* lib_cli ran nothing for an empty request: nothing to ask */
	if (len > OMCI_CLI_LINE_MAX) {
		err_say(err_fd, "Error: command too long (max 63999 bytes incl. newline); nothing sent\n", NULL);
		return 1;
	}
	if (!g_mem) {
		void *m = mmap(NULL, CAP_REPLY + CAP_TEXT + CAP_REQ, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if (m == MAP_FAILED) {
			char t[32];
			err_say(err_fd, "Error: no memory for the answer (", pc_strerror(errno, t), ")\n", NULL);
			return 1;
		}
		g_mem = m;
	}
	rep = g_mem;
	text = rep + CAP_REPLY;
	json = text + CAP_TEXT;
	sb_init(&sb, json, CAP_REQ);
	sb_puts(&sb, "{\"line\":");
	omng_json_raw(&sb, req, len);
	sb_putc(&sb, '}');
	for (;;) {
		u64 now = mono_ms();
		u32 left = now < end ? (u32)MIN(end - now, 0xffffffffull) : 0u, rlen = 0, more = 0;
		bool cut = false;
		char e[24], d[200];
		long n;
		int rc, serr = 0;
		if (!left) {
			err_say(err_fd, "Error: Timeout waiting for response\n", NULL);
			return 1;
		}
		rc = omng_ubus_call_ex(OMCI_CLI_OBJECT, OMCI_CLI_METHOD, json, (left + 999u) / 1000u, rep, CAP_REPLY, true, &rlen,
				       &cut, &serr);
		if (rc != 0) {
			say_exit(err_fd, rc, serr);
			return 1;
		}
		if (cut) {
			err_say(err_fd, "Error: omcid's answer is larger than one page\n", NULL);
			return 1;
		}
		if (omng_json_member_str(rep, "error", e, sizeof e) >= 0) {
			if (str_eq(e, "busy") && mono_ms() + BUSY_MS < end) {
				mono_sleep_ms(BUSY_MS);             /* nothing ran: ask again */
				continue;
			}
			if (omng_json_member_str(rep, "detail", d, sizeof d) < 0)
				strlcpy(d, e, sizeof d);
			err_say(err_fd, str_eq(e, "gone") ? "Error: omcid no longer keeps the rest of the answer: " :
					str_eq(e, "busy") ? "Error: omcid stayed busy: " : "Error: omcid refused the request: ",
				d, "\n", NULL);
			return 1;
		}
		n = omng_json_member_str(rep, "text", text, CAP_TEXT);
		if (n < 0 || n > (long)OMCI_CLI_PAGE) {
			err_say(err_fd, n < 0 ? "Error: omcid's answer has no text\n" : "Error: omcid's answer is larger than one page\n",
				NULL);
			return 1;
		}
		if (deliver(out, text, (u32)n, err_fd))
			return 1;
		if (!omng_json_member_u32(rep, "more", &more))
			return 0;                                /* the last (or the only) page */
		sb_init(&sb, json, CAP_REQ);
		sb_puts(&sb, "{\"more\":");
		sb_putu(&sb, more);
		sb_putc(&sb, '}');
	}
}
