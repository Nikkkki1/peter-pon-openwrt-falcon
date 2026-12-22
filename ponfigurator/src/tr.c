// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the transport's front (tr.h) — the address, and the two file primitives built on tr_run: a send is the bytes
 * streamed into `cat > PATH` with `md5sum PATH` after it in the same command; a fetch is `md5sum PATH >&2` then `cat PATH`, so
 * one command carries the bytes on stdout and the module's md5 on stderr. Either side's md5 must equal the md5 of the bytes
 * this program sent or received.
 */
#include "tr.h"
#include <stdlib.h>
#include <string.h>

void tr_res_free(struct tr_res *r)
{
	buf_free(&r->out);
	buf_free(&r->err);
	r->rc = -1;
	r->timed_out = false;
}

int tr_open(struct transport *t, const char *address, const char *login, const char *password, unsigned timeout_ms)
{
	memset(t, 0, sizeof *t);
	snprintf(t->address, sizeof t->address, "%s", address);
	if (!strncmp(address, "sim:", 4))
		return tr_sim_open(t, address + 4, login, password, timeout_ms);
	char host[256], port[16];
	const char *c = strrchr(address, ':');
	if (address[0] == '[') {                          /* [v6]:port or [v6] */
		const char *e = strchr(address, ']');
		if (!e || (size_t)(e - address - 1) >= sizeof host) {
			snprintf(t->err, sizeof t->err, "the address %s is not host, host:port or [v6]:port", address);
			return -1;
		}
		snprintf(host, sizeof host, "%.*s", (int)(e - address - 1), address + 1);
		snprintf(port, sizeof port, "%s", e[1] == ':' ? e + 2 : TR_DEFAULT_PORT);
	} else if (c && strchr(address, ':') == c) {      /* exactly one ':' — host:port */
		snprintf(host, sizeof host, "%.*s", (int)(c - address), address);
		snprintf(port, sizeof port, "%s", c + 1);
	} else {                                          /* no ':' (a name or v4), or a bare v6 address */
		snprintf(host, sizeof host, "%s", address);
		snprintf(port, sizeof port, TR_DEFAULT_PORT);
	}
	if (!host[0] || !port[0] || strspn(port, "0123456789") != strlen(port)) {
		snprintf(t->err, sizeof t->err, "the address %s is not host, host:port or [v6]:port", address);
		return -1;
	}
	return tr_ssh_open(t, host, port, login, password, timeout_ms);
}

void tr_close(struct transport *t)
{
	if (t->ops)
		t->ops->close(t);
	t->ops = NULL;
	t->impl = NULL;
}

int tr_run_sink(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, tr_sink sink,
		void *sctx, struct tr_res *r)
{
	memset(r, 0, sizeof *r);
	r->rc = -1;
	if (!t->ops || t->lost) {
		snprintf(t->err, sizeof t->err, "the connection to the module is gone");
		return -1;
	}
	return t->ops->run(t, cmd, in, inlen, timeout_ms, sink, sctx, r);
}

int tr_run(struct transport *t, const char *cmd, const void *in, size_t inlen, unsigned timeout_ms, struct tr_res *r)
{
	return tr_run_sink(t, cmd, in, inlen, timeout_ms, NULL, NULL, r);
}

/* the md5 at the start of md5sum's line: 32 hex digits then a blank; false when the text has no such line */
static bool md5_line(const char *s, char out[33])
{
	for (const char *l = s; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
		size_t n = strspn(l, "0123456789abcdef");
		if (n == 32 && (l[32] == ' ' || l[32] == '\t')) {
			memcpy(out, l, 32);
			out[32] = 0;
			return true;
		}
	}
	return false;
}

/* stderr without md5sum's line, joined with "; ", for a message */
void tr_err_text(const struct tr_res *r, char *out, size_t cap)
{
	size_t o = 0;
	out[0] = 0;
	for (const char *l = buf_str(&r->err); *l;) {
		const char *e = strchr(l, '\n');
		size_t n = e ? (size_t)(e - l) : strlen(l);
		bool md5 = n > 33 && strspn(l, "0123456789abcdef") == 32 && (l[32] == ' ' || l[32] == '\t');
		if (n && !md5 && o + 3 < cap) {
			if (o) {
				out[o++] = ';';
				out[o++] = ' ';
			}
			size_t k = n < cap - 1 - o ? n : cap - 1 - o;
			memcpy(out + o, l, k);
			o += k;
			out[o] = 0;
		}
		if (!e)
			break;
		l = e + 1;
	}
}

int tr_send(struct transport *t, const void *data, size_t n, const char *path, unsigned timeout_ms)
{
	char *q = sh_quote(path);
	struct buf cmd = { 0 };
	buf_printf(&cmd, TR_PATH_SET "cat > %s && md5sum %s", q, q);
	free(q);
	struct tr_res r;
	int rc = tr_run(t, buf_str(&cmd), data, n, timeout_ms, &r);
	buf_free(&cmd);
	if (rc < 0) {
		tr_res_free(&r);
		return -1;
	}
	char want[33], got[33], e[300];
	md5_hex(data, n, want);
	if (r.timed_out || r.rc != 0 || !md5_line(buf_str(&r.out), got)) {
		tr_err_text(&r, e, sizeof e);
		snprintf(t->err, sizeof t->err, "writing %s on the module %s%s%s", path,
			 r.timed_out ? "did not finish in time" : "failed", e[0] ? ": " : "", e);
		tr_res_free(&r);
		return -2;
	}
	tr_res_free(&r);
	if (strcmp(want, got)) {
		snprintf(t->err, sizeof t->err, "%s on the module (md5 %s) is not what was sent (md5 %s)", path, got, want);
		return -3;
	}
	return 0;
}

int tr_fetch(struct transport *t, const char *path, struct buf *out, unsigned timeout_ms)
{
	char *q = sh_quote(path);
	struct buf cmd = { 0 };
	buf_printf(&cmd, TR_PATH_SET "md5sum %s >&2 && cat %s", q, q);
	free(q);
	struct tr_res r;
	int rc = tr_run(t, buf_str(&cmd), NULL, 0, timeout_ms, &r);
	buf_free(&cmd);
	if (rc < 0) {
		tr_res_free(&r);
		return -1;
	}
	char want[33], got[33], e[300];
	if (r.timed_out || r.rc != 0 || !md5_line(buf_str(&r.err), want)) {
		tr_err_text(&r, e, sizeof e);
		snprintf(t->err, sizeof t->err, "reading %s on the module %s%s%s", path,
			 r.timed_out ? "did not finish in time" : "failed", e[0] ? ": " : "", e);
		tr_res_free(&r);
		return -2;
	}
	md5_hex(r.out.p ? r.out.p : (const uint8_t *)"", r.out.n, got);
	if (strcmp(want, got)) {
		snprintf(t->err, sizeof t->err, "what arrived of %s (md5 %s) is not what the module read (md5 %s)", path, got, want);
		tr_res_free(&r);
		return -3;
	}
	buf_free(out);
	*out = r.out;
	r.out.p = NULL;
	r.out.n = r.out.cap = 0;
	tr_res_free(&r);
	return 0;
}

struct count_sink {
	tr_sink sink;
	void *ctx;
	uint64_t n;
	bool stop;
};

static int count_fn(void *c, const void *p, size_t n)
{
	struct count_sink *k = c;
	k->n += n;
	if (k->sink(k->ctx, p, n))
		k->stop = true;
	return k->stop;
}

int tr_stream(struct transport *t, const char *path, tr_sink sink, void *sctx, unsigned timeout_ms, uint64_t *bytes,
	      char md5[33])
{
	char *q = sh_quote(path);
	struct buf cmd = { 0 };
	/* cat's exit code is kept apart from the pipeline's (tee's), through a file beside the fifo */
	buf_printf(&cmd, TR_PATH_SET "f=/tmp/.ponf_read.$$; rm -f \"$f\" \"$f.rc\"; mkfifo \"$f\" || exit 97; "
		       "md5sum < \"$f\" >&2 & { cat %s; echo $? > \"$f.rc\"; } | tee \"$f\"; wait; "
		       "r=$(cat \"$f.rc\" 2>/dev/null); rm -f \"$f\" \"$f.rc\"; exit ${r:-1}", q);
	free(q);
	struct count_sink k = { sink, sctx, 0, false };
	struct tr_res r;
	int rc = tr_run_sink(t, buf_str(&cmd), NULL, 0, timeout_ms, count_fn, &k, &r);
	buf_free(&cmd);
	if (rc < 0) {
		tr_res_free(&r);
		return -1;
	}
	char e[300];
	*bytes = k.n;
	if (r.timed_out || r.rc != 0 || k.stop || !md5_line(buf_str(&r.err), md5)) {
		tr_err_text(&r, e, sizeof e);
		snprintf(t->err, sizeof t->err, "reading %s on the module %s%s%s", path,
			 r.timed_out ? "did not finish in time" : k.stop ? "was stopped here" : r.rc == 97 ? "failed: no fifo in its /tmp"
			 : "failed", e[0] ? ": " : "", e);
		tr_res_free(&r);
		return -2;
	}
	tr_res_free(&r);
	return 0;
}
