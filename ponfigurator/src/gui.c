// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the pages (engine.h gui_serve) — a small HTTP/1.1 server on 127.0.0.1, one request at a time, everything it
 * serves embedded in the program: the page (src/page.html), its style sheet (src/app.css) and its script (src/app.js), through
 * build/gen/page.h.
 *
 * WHO MAY ASK: only this computer (the socket is bound to 127.0.0.1), and only a page opened from the address the program
 * printed: every request must carry the token made at start (32 random hex digits) — the printed address's `t=` the first time,
 * then the cookie the answer sets (SameSite=Strict, HttpOnly: a page of another site can neither send nor read it). A request
 * whose Host is not 127.0.0.1 / localhost at this port is refused too (a name that another site points at 127.0.0.1 cannot
 * borrow the cookie). The API takes JSON only (a form of another site cannot post it); the release upload takes its bytes with a
 * header a form cannot set (X-Ponf-Filename).
 * EVERY ANSWER carries a strict policy: no script or style but the program's own two files, no request but to the program, no
 * frame, no form target (Content-Security-Policy), and is never cached, sniffed or sent a referrer.
 * THE ROUTES:
 *   GET  /  /app.css  /app.js                the page
 *   GET  /api/about                         the About page's facts (about.c: the build-time facts, the version, the system)
 *   GET  /api/version · /api/defaults        the program's version · a suggested backup folder (a new one under the user's
 *                                            home: peter-pon-backup-YYYYMMDD-HHMM) and the version
 *   POST /api/detect {"address","login","password"} -> {"rc","error","detect"} (at once)
 *   POST /api/release   the archive as the body (application/octet-stream, at most RELEASE_MAX bytes; its file name in
 *                       X-Ponf-Filename, percent-encoded), kept in a private directory of the program's own (0700; removed
 *                       when another one replaces it and at the end) and opened and proven at once -> {"release_id","file",
 *                       "label","image","proven","too_old": null | {"first_release"}}; anything that is not a release: 422
 *   POST /api/backup {"address","login","password","folder"[, "release" | "release_id"]} and POST /api/setup {"address",
 *        "login","password","show","values":{KEY: VALUE, …}} (the --from file's keys; without "values" only the state is read)
 *        -> {"job":ID}, then GET /api/job?id=ID -> the job's state, its live steps and wait, progress lines and result (jobs.c);
 *        409 while another job runs
 *   POST /api/install {"address","login","password","release" | "release_id","backup","dry_run","where","start","carry"}
 *        -> {"job"} (the plan; where / start / carry: install.h THE CHOICES) and
 *   POST /api/start {"address","login","password","image"} -> {"job"} (the plan of the firmware's slot switch alone), then
 *   POST /api/install/confirm {"job": PLAN} -> {"job"} (the run of that plan, on its session)
 *   POST /api/quit
 * The password and the values live in the request's buffer (and the job, until it ends) and are wiped after; they are never
 * logged.
 */
#include "engine.h"
#include "jobs.h"
#include "setup.h"
#include "release.h"
#include "lang.h"
#include "json/json.h"
#include "omng_status.h"
#include "page.h"
#include "about.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define REQ_MAX (128u << 10)
#define RELEASE_MAX (64u << 20)

static const char CSP[] = "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; connect-src 'self'; "
			  "img-src 'self' data:; form-action 'none'; base-uri 'none'; frame-ancestors 'none'\r\n";

struct req {
	char method[8], path[256], query[256];
	char host[128], cookie[512], ctype[96], filename[600];
	size_t clen;
	bool has_clen, body_read;     /* body_read: the whole body was taken (read, or streamed to its file) */
	struct buf raw;          /* the request as read: the head, and the body (all of it but for /api/release) */
	size_t body_off;
};

static char g_token[33];
static unsigned short g_port;

/* the release the page uploaded: its file in the program's private directory */
static char g_rel_dir[512], g_rel_file[1200];
static int g_rel_id;

static void release_drop(void)
{
	if (g_rel_file[0])
		remove_path(g_rel_file);
	if (g_rel_dir[0])
		remove_path(g_rel_dir);
	g_rel_file[0] = g_rel_dir[0] = 0;
}

static bool tok_eq(const char *a, size_t an)
{
	/* constant time over the token's length: the difference of every byte is folded in before the answer */
	unsigned d = an != 32;
	for (size_t i = 0; i < 32; i++)
		d |= (unsigned)(uint8_t)(i < an ? a[i] : 0) ^ (uint8_t)g_token[i];
	return d == 0;
}

/* the value of name=… in a query or cookie text (sep '&' or ';'): its start and length, NULL none */
static const char *param(const char *s, const char *name, char sep, size_t *len)
{
	size_t nl = strlen(name);
	for (const char *p = s; p && *p;) {
		while (*p == ' ')
			p++;
		if (!strncmp(p, name, nl) && p[nl] == '=') {
			const char *v = p + nl + 1;
			*len = strcspn(v, sep == '&' ? "&" : ";");
			return v;
		}
		p = strchr(p, sep);
		if (p)
			p++;
	}
	return NULL;
}

static bool authorised(const struct req *r, bool *from_query)
{
	size_t n;
	const char *v = param(r->query, "t", '&', &n);
	*from_query = v && tok_eq(v, n);
	if (*from_query)
		return true;
	v = param(r->cookie, "ponf_t", ';', &n);
	return v && tok_eq(v, n);
}

static bool host_ok(const struct req *r)
{
	char a[64], b[64];
	snprintf(a, sizeof a, "127.0.0.1:%u", g_port);
	snprintf(b, sizeof b, "localhost:%u", g_port);
	return !strcmp(r->host, a) || !strcmp(r->host, b);
}

static void hdr_copy(const char *line, size_t n, const char *name, char *out, size_t cap)
{
	size_t nl = strlen(name);
	if (n <= nl || strncasecmp(line, name, nl) || line[nl] != ':')
		return;
	const char *v = line + nl + 1;
	while (v < line + n && *v == ' ')
		v++;
	size_t k = (size_t)(line + n - v);
	if (k >= cap)
		k = cap - 1;
	memcpy(out, v, k);
	out[k] = 0;
}

/* read a request's head (and what came of its body with it): 0, -1 malformed / too big / closed */
static int read_head(sock_t s, struct req *r)
{
	memset(r, 0, sizeof *r);
	char b[8192];
	uint64_t dl = now_ms() + 15000;
	for (;;) {
		if (now_ms() > dl || net_wait(s, true, false, 1000) < 0)
			return -1;
		long n = net_recv(s, b, sizeof b);
		if (n <= 0)
			return -1;
		buf_add(&r->raw, b, (size_t)n);
		const char *e = strstr(buf_str(&r->raw), "\r\n\r\n");
		if (!e) {
			if (r->raw.n > REQ_MAX)
				return -1;
			continue;
		}
		/* the request line and the headers this server reads */
		const char *l = buf_str(&r->raw);
		const char *le = strstr(l, "\r\n");
		char target[600] = "";
		if (sscanf(l, "%7s %599s", r->method, target) != 2)
			return -1;
		char *q = strchr(target, '?');
		if (q) {
			*q++ = 0;
			snprintf(r->query, sizeof r->query, "%s", q);
		}
		snprintf(r->path, sizeof r->path, "%s", target);
		for (const char *h = le + 2; h < e;) {
			const char *he = strstr(h, "\r\n");
			size_t hn = (size_t)(he - h);
			hdr_copy(h, hn, "Host", r->host, sizeof r->host);
			hdr_copy(h, hn, "Cookie", r->cookie, sizeof r->cookie);
			hdr_copy(h, hn, "Content-Type", r->ctype, sizeof r->ctype);
			hdr_copy(h, hn, "X-Ponf-Filename", r->filename, sizeof r->filename);
			char cl[24] = "";
			hdr_copy(h, hn, "Content-Length", cl, sizeof cl);
			if (cl[0]) {
				r->clen = strtoul(cl, NULL, 10);
				r->has_clen = true;
			}
			h = he + 2;
		}
		r->body_off = (size_t)(e - buf_str(&r->raw)) + 4;
		return 0;
	}
}

/* the rest of a body of at most REQ_MAX bytes: 0, -1 too big / cut short */
static int read_body(sock_t s, struct req *r)
{
	if (r->clen > REQ_MAX)
		return -1;
	char b[8192];
	uint64_t dl = now_ms() + 15000;
	while (r->raw.n < r->body_off + r->clen) {
		if (now_ms() > dl || net_wait(s, true, false, 1000) < 0)
			return -1;
		long n = net_recv(s, b, sizeof b);
		if (n <= 0)
			return -1;
		buf_add(&r->raw, b, (size_t)n);
	}
	r->body_read = true;
	return 0;
}

/* a body the answer did not take (a refusal sent before it was read), read and dropped before the connection closes: a peer
 * still sending when the socket closes gets a reset instead of the answer (bounded: RELEASE_MAX and a few seconds) */
static void drain(sock_t s, const struct req *r)
{
	if (r->body_read || r->raw.n >= r->body_off + r->clen)
		return;
	size_t left = r->body_off + r->clen - r->raw.n;
	if (left > RELEASE_MAX + (1u << 20))
		left = RELEASE_MAX + (1u << 20);
	static char b[65536];
	uint64_t dl = now_ms() + 5000;
	while (left && now_ms() < dl && net_wait(s, true, false, 500) > 0) {
		long n = net_recv(s, b, left < sizeof b ? left : sizeof b);
		if (n <= 0)
			break;
		left -= (size_t)n;
	}
}

static void send_all(sock_t s, const void *p, size_t n)
{
	const char *c = p;
	while (n) {
		if (net_wait(s, false, true, 10000) <= 0)
			return;
		long w = net_send(s, c, n);
		if (w <= 0)
			return;
		c += w;
		n -= (size_t)w;
	}
}

static void respond(sock_t s, int code, const char *ctype, const void *body, size_t n, const char *extra)
{
	const char *txt = code == 200 ? "OK" : code == 400 ? "Bad Request" : code == 403 ? "Forbidden" : code == 404 ? "Not Found"
			: code == 405 ? "Method Not Allowed" : code == 409 ? "Conflict" : code == 411 ? "Length Required"
			: code == 413 ? "Content Too Large" : code == 415 ? "Unsupported Media Type"
			: code == 422 ? "Unprocessable Content" : "Error";
	struct buf h = { 0 };
	buf_printf(&h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n"
		       "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
		       "X-Frame-Options: DENY\r\nCross-Origin-Resource-Policy: same-origin\r\n%s%s\r\n",
		   code, txt, ctype, n, CSP, extra ? extra : "");
	send_all(s, h.p, h.n);
	send_all(s, body, n);
	buf_free(&h);
}

static void respond_text(sock_t s, int code, const char *msg)
{
	respond(s, code, "text/plain; charset=utf-8", msg, strlen(msg), NULL);
}

static void put_json_str(struct buf *out, const char *s)
{
	u32 cap = (u32)(strlen(s) * 6 + 8);
	char *e = xmalloc(cap);
	strbuf sb;
	sb_init(&sb, e, cap);
	omng_json_str(&sb, s);
	if (sb_ok(&sb))
		buf_add(out, e, sb.len);
	else
		buf_adds(out, "null");
	free(e);
}

static void json_reply(sock_t s, int code, const char *fmt, const char *msg)
{
	struct buf v = { 0 }, out = { 0 };
	put_json_str(&v, msg);
	buf_printf(&out, fmt, buf_str(&v));
	respond(s, code, "application/json", out.p, out.n, NULL);
	buf_free(&v);
	buf_free(&out);
}

static void api_detect(sock_t s, struct req *r)
{
	const char *body = buf_str(&r->raw) + r->body_off;
	struct jv doc = jv_at(body, body + r->clen);
	char address[256] = "", login[64] = "root";
	static char password[512];
	struct jv v;
	if (!doc.n || !jv_is(doc, '{') || !jv_get_str(doc, "address", address, sizeof address) || !address[0]) {
		respond_text(s, 400, "the request needs {\"address\": …}");
		return;
	}
	jv_get_str(doc, "login", login, sizeof login);
	password[0] = 0;
	if (jv_get(doc, "password", &v))
		jv_str(v, password, sizeof password);
	struct buf json = { 0 }, text = { 0 }, out = { 0 };
	char err[700] = "";
	int rc = engine_detect(address, login[0] ? login : "root", password, &json, &text, err, sizeof err);
	volatile char *pw = password;
	for (size_t i = 0; i < sizeof password; i++)
		pw[i] = 0;
	buf_wipe(&r->raw);                          /* the request held the password */
	buf_printf(&out, "{\"rc\":%d,\"error\":", rc);
	if (err[0])
		put_json_str(&out, err);
	else
		buf_adds(&out, "null");
	buf_adds(&out, ",\"detect\":");
	if (rc == RC_OK && json.n)
		buf_add(&out, json.p, json.n - (json.p[json.n - 1] == '\n'));
	else
		buf_adds(&out, "null");
	buf_adds(&out, "}\n");
	respond(s, 200, "application/json", out.p, out.n, NULL);
	buf_free(&json);
	buf_free(&text);
	buf_free(&out);
}

/* the release a request names — "release_id" (the one uploaded) or "release" (a path on this computer) — into out; false when a
 * release_id names none (another one replaced it, or the program started again). named: a release was named at all */
static bool release_of(struct jv doc, char *out, size_t cap, bool *named)
{
	struct jv v;
	s64 id = 0;
	out[0] = 0;
	*named = false;
	if (jv_get(doc, "release_id", &v) && jv_s64(v, &id)) {
		*named = true;
		if (!g_rel_file[0] || id != g_rel_id)
			return false;
		snprintf(out, cap, "%s", g_rel_file);
		return true;
	}
	if (jv_get_str(doc, "release", out, (u32)cap) && out[0])
		*named = true;
	return true;
}

/* POST /api/backup and /api/setup: a job */
static void api_job(sock_t s, struct req *r, int kind)
{
	const char *body = buf_str(&r->raw) + r->body_off;
	struct jv doc = jv_at(body, body + r->clen), v, vals;
	char address[256] = "", login[64] = "root", folder[1024] = "", release[1300] = "";
	static char password[512];
	static struct su_values sv;
	memset(&sv, 0, sizeof sv);
	bool named = false;
	if (!doc.n || !jv_is(doc, '{') || !jv_get_str(doc, "address", address, sizeof address) || !address[0] ||
	    (kind == JOB_BACKUP && (!jv_get_str(doc, "folder", folder, sizeof folder) || !folder[0]))) {
		json_reply(s, 400, "{\"error\":%s}\n", kind == JOB_BACKUP ? "the request needs address and backup folder" : "the request needs address");
		return;
	}
	if (kind == JOB_BACKUP && !release_of(doc, release, sizeof release, &named)) {
		json_reply(s, 404, "{\"error\":%s}\n", "Choose the release again.");
		return;
	}
	jv_get_str(doc, "login", login, sizeof login);
	password[0] = 0;
	if (jv_get(doc, "password", &v))
		jv_str(v, password, sizeof password);
	bool show = false, with = false;
	if (jv_get(doc, "show", &v))
		jv_bool(v, &show);
	if (kind == JOB_SETUP && jv_get(doc, "values", &vals) && jv_is(vals, '{')) {
		struct jit it;
		struct jv key, val;
		with = true;
		if (jit_start(vals, &it))
			while (jit_next(&it, &key, &val)) {
				char k[64], x[1024], e[400];
				if (!jv_str(key, k, sizeof k) || !jv_str(val, x, sizeof x) || su_set(&sv, k, x, e, sizeof e)) {
					volatile char *w = x;
					for (size_t i = 0; i < sizeof x; i++)
						w[i] = 0;
					su_values_free(&sv);
					json_reply(s, 400, "{\"error\":%s}\n", jv_str(key, k, sizeof k) ? e : "a value is not text");
					return;
				}
				volatile char *w = x;
				for (size_t i = 0; i < sizeof x; i++)
					w[i] = 0;
			}
	}
	int id = jobs_start(kind, address, login[0] ? login : "root", password, kind == JOB_BACKUP ? folder : NULL,
			    kind == JOB_BACKUP && named ? release : NULL, with ? &sv : NULL, show);
	volatile char *pw = password;
	for (size_t i = 0; i < sizeof password; i++)
		pw[i] = 0;
	if (id < 0) {
		su_values_free(&sv);
		json_reply(s, 409, "{\"error\":%s}\n", "Another task is still running. Wait for it to finish.");
		return;
	}
	memset(&sv, 0, sizeof sv);                  /* moved into the job */
	char out[64];
	int n = snprintf(out, sizeof out, "{\"job\":%d}\n", id);
	respond(s, 200, "application/json", out, (size_t)n, NULL);
}

/* POST /api/install {address, login, password, release | release_id, backup, dry_run, where, start, carry,
 * language} -> {"job"};
 * POST /api/start {address, login, password, image} -> {"job"} (the switch alone: its plan); /api/install/confirm {"job"} */
static void api_install(sock_t s, struct req *r, bool confirm, bool sw)
{
	const char *body = buf_str(&r->raw) + r->body_off;
	struct jv doc = jv_at(body, body + r->clen), v;
	int id;
	if (confirm) {
		s64 plan = 0;
		if (!doc.n || !jv_get(doc, "job", &v) || !jv_s64(v, &plan)) {
			json_reply(s, 400, "{\"error\":%s}\n", "the request needs {\"job\": the plan's job}");
			return;
		}
		id = jobs_install_confirm((int)plan);
		if (id == -2) {
			json_reply(s, 409, "{\"error\":%s}\n", "no plan of that job to confirm (refused, a dry run, or another job came in "
				   "between): make the plan again");
			return;
		}
	} else {
		char address[256] = "", login[64] = "root", release[2048] = "", backup[2048] = "", where[16] = "", start[16] = "",
		     image[16] = "", lang[16] = "";
		static char password[512];
		bool dry = false, named = false, carry = true;
		if (!doc.n || !jv_is(doc, '{') || !jv_get_str(doc, "address", address, sizeof address) || !address[0]) {
			json_reply(s, 400, "{\"error\":%s}\n", sw ? "the request needs address and image" : "the request needs address and release");
			return;
		}
		if (sw && (!jv_get_str(doc, "image", image, sizeof image) || (strcmp(image, "image0") && strcmp(image, "image1")))) {
			json_reply(s, 400, "{\"error\":%s}\n", "the request needs image: image0 or image1");
			return;
		}
		if (sw)
			named = true;
		else if (!release_of(doc, release, sizeof release, &named)) {
			json_reply(s, 404, "{\"error\":%s}\n", "Choose the release again.");
			return;
		}
		if (!named) {
			json_reply(s, 400, "{\"error\":%s}\n", "the request needs address and release");
			return;
		}
		jv_get_str(doc, "login", login, sizeof login);
		jv_get_str(doc, "backup", backup, sizeof backup);
		password[0] = 0;
		if (jv_get(doc, "password", &v))
			jv_str(v, password, sizeof password);
		if (jv_get(doc, "dry_run", &v))
			jv_bool(v, &dry);
		jv_get_str(doc, "where", where, sizeof where);
		jv_get_str(doc, "start", start, sizeof start);
		jv_get_str(doc, "language", lang, sizeof lang);
		if (jv_get(doc, "carry", &v))
			jv_bool(v, &carry);
		id = jobs_install_plan(address, login[0] ? login : "root", password, sw ? NULL : release, backup, dry, where, start, !carry,
				       lang, sw ? image : NULL);
		volatile char *pw = password;
		for (size_t i = 0; i < sizeof password; i++)
			pw[i] = 0;
	}
	if (id < 0) {
		json_reply(s, 409, "{\"error\":%s}\n", "Another task is still running. Wait for it to finish.");
		return;
	}
	char out[64];
	int n = snprintf(out, sizeof out, "{\"job\":%d}\n", id);
	respond(s, 200, "application/json", out, (size_t)n, NULL);
}

/* the upload's file name: percent-decoded, its last path element, only letters, digits and . _ - (any other byte becomes _) */
static void safe_name(const char *in, char *out, size_t cap)
{
	char dec[600];
	size_t d = 0, o = 0;
	for (const char *p = in; *p && d + 1 < sizeof dec; p++) {
		unsigned x;
		if (*p == '%' && p[1] && p[2] && sscanf(p + 1, "%2x", &x) == 1) {
			dec[d++] = (char)x;
			p += 2;
		} else
			dec[d++] = *p;
	}
	dec[d] = 0;
	const char *b = dec;
	for (const char *p = dec; *p; p++)
		if (*p == '/' || *p == '\\')
			b = p + 1;
	for (const char *p = b; *p && o + 1 < cap && o < 120; p++) {
		char c = *p;
		out[o++] = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' ? c : '_';
	}
	out[o] = 0;
	if (!o || out[0] == '.')
		snprintf(out, cap, "release");
}

/* release_open's message with the private path written as the file's own name */
static void named_err(const char *err, const char *path, const char *name, char *out, size_t cap)
{
	const char *h = strstr(err, path);
	if (h)
		snprintf(out, cap, "%.*s%s%s", (int)(h - err), err, name, h + strlen(path));
	else
		snprintf(out, cap, "%s", err);
}

/* POST /api/release: the body streamed to a file of the program's own, then opened and proven */
static void api_release(sock_t s, struct req *r)
{
	if (strcmp(r->method, "POST")) {
		respond_text(s, 405, "POST only");
		return;
	}
	if (!r->has_clen) {
		json_reply(s, 411, "{\"error\":%s}\n", "the release's size (Content-Length) is needed");
		return;
	}
	if (r->clen > RELEASE_MAX) {
		json_reply(s, 413, "{\"error\":%s}\n", "this file is larger than a release can be (64 MiB): it is not one");
		return;
	}
	if (strncmp(r->ctype, "application/octet-stream", 24) || !r->filename[0]) {
		json_reply(s, 415, "{\"error\":%s}\n", "the release is sent as its bytes (application/octet-stream) with its name in "
			   "X-Ponf-Filename");
		return;
	}
	char name[160];
	safe_name(r->filename, name, sizeof name);
	release_drop();                             /* one release at a time: the one before is gone */
	g_rel_id++;
	if (private_dir(g_rel_dir, sizeof g_rel_dir)) {
		g_rel_dir[0] = 0;
		json_reply(s, 500, "{\"error\":%s}\n", "no private folder could be made for the release in the system's temporary folder");
		return;
	}
	snprintf(g_rel_file, sizeof g_rel_file, "%s/%s", g_rel_dir, name);
	FILE *f = fopen(g_rel_file, "wb");
	bool ok = f != NULL;
	size_t have = r->raw.n - r->body_off;
	if (have > r->clen)
		have = r->clen;
	if (ok && have)
		ok = fwrite(r->raw.p + r->body_off, 1, have, f) == have;
	static char b[65536];
	uint64_t dl = now_ms() + 30000;
	while (ok && have < r->clen) {
		if (now_ms() > dl || net_wait(s, true, false, 1000) < 0) {
			ok = false;
			break;
		}
		long n = net_recv(s, b, sizeof b);
		if (n <= 0) {
			ok = false;
			break;
		}
		size_t k = (size_t)n > r->clen - have ? r->clen - have : (size_t)n;
		ok = fwrite(b, 1, k, f) == k;
		have += k;
		dl = now_ms() + 30000;                  /* a slow sender: the limit is a silence, not the whole upload */
	}
	if (f && fclose(f))
		ok = false;
	r->body_read = have == r->clen;
	if (!ok) {
		release_drop();
		json_reply(s, 400, "{\"error\":%s}\n", "The release could not be read. Choose the release again.");
		return;
	}
	static struct release rel;
	char err[900], msg[900];
	int rc = release_open(g_rel_file, &rel, err, sizeof err);
	if (rc) {
		named_err(err, g_rel_file, name, msg, sizeof msg);
		release_close(&rel);
		release_drop();
		json_reply(s, rc == RC_REFUSED ? 422 : 400, "{\"error\":%s}\n", msg);
		return;
	}
	/* proven: the image and each script SHA256SUMS lists and matches; too old: a release whose scripts its SHA256SUMS does not list */
	struct buf doc = { 0 }, out = { 0 };
	release_json(&rel, &doc);
	struct jv d = jv_at(buf_str(&doc), buf_str(&doc) + doc.n), sc, val;
	struct jit it;
	unsigned proven = 1;
	if (jv_get(d, "scripts", &sc) && jit_start(sc, &it))
		while (jit_next(&it, NULL, &val)) {
			char st[16] = "";
			jv_str(val, st, sizeof st);
			proven += !strcmp(st, "proven");
		}
	struct buf one = { 0 };
	char e2[256];
	int k = release_get(&rel, "install.sh", &one, e2, sizeof e2);
	buf_free(&one);
	buf_printf(&out, "{\"release_id\":%d,\"file\":", g_rel_id);
	put_json_str(&out, name);
	buf_adds(&out, ",\"label\":");
	put_json_str(&out, rel.label);
	buf_adds(&out, ",\"image\":");
	put_json_str(&out, rel.image);
	buf_adds(&out, ",\"languages\":");
	lang_list_json(&rel, &out);
	buf_printf(&out, ",\"proven\":%u,\"too_old\":%s}\n", proven,
		   k == REL_UNLISTED ? "{\"first_release\":\"" PONF_FIRST_RELEASE "\"}" : "null");
	release_close(&rel);
	respond(s, 200, "application/json", out.p, out.n, NULL);
	buf_free(&doc);
	buf_free(&out);
}

/* GET /api/defaults: a backup folder that does not exist yet, under the user's home, and the program's version */
static void api_defaults(sock_t s)
{
#ifdef _WIN32
	const char sep = '\\';
#else
	const char sep = '/';
#endif
	char folder[1200] = "", stamp[32] = "";
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	if (tm)
		strftime(stamp, sizeof stamp, "%Y%m%d-%H%M", tm);
	const char *home = home_dir();
	if (home && stamp[0])
		for (int i = 1; i < 100; i++) {
			if (i == 1)
				snprintf(folder, sizeof folder, "%s%cpeter-pon-backup-%s", home, sep, stamp);
			else
				snprintf(folder, sizeof folder, "%s%cpeter-pon-backup-%s-%d", home, sep, stamp, i);
			struct buf tmp = { 0 };
			bool exists = path_is_dir(folder) || read_file(folder, &tmp, 1) != -1;
			buf_free(&tmp);
			if (!exists)
				break;
			folder[0] = 0;
		}
	struct buf out = { 0 };
	buf_adds(&out, "{\"backup_folder\":");
	if (folder[0])
		put_json_str(&out, folder);
	else
		buf_adds(&out, "null");
	buf_adds(&out, ",\"program\":\"" PONF_NAME "\",\"version\":\"" PONF_VERSION "\"}\n");
	respond(s, 200, "application/json", out.p, out.n, NULL);
	buf_free(&out);
}

int gui_serve(unsigned short port, bool open)
{
	uint8_t rb[16];
	char err[256];
	if (net_init() || random_bytes(rb, sizeof rb)) {
		say("no randomness for the pages' token: the pages are not started");
		return RC_FAIL;
	}
	hex_of(rb, sizeof rb, g_token);
	g_port = port;
	sock_t ls = net_listen_local(&g_port, err, sizeof err);
	if (ls == SOCK_BAD) {
		say("%s", err);
		return RC_FAIL;
	}
	atexit(release_drop);
	char url[128];
	snprintf(url, sizeof url, "http://127.0.0.1:%u/?t=%s", g_port, g_token);
	printf("The pages are at %s\n(only this computer can open them; close this window or press Ctrl-C to stop the program)\n",
	       url);
	fflush(stdout);
	if (open && !open_browser(url))
		say("the browser did not start by itself: open the address above");
	bool stop = false;
	while (!stop) {
		sock_t c = net_accept(ls);
		if (c == SOCK_BAD)
			continue;
		struct req r;
		if (read_head(c, &r)) {
			buf_wipe(&r.raw);
			net_close(c);
			continue;
		}
		bool fq = false;
		const char *p = r.path;
		if (!host_ok(&r))
			respond_text(c, 403, "this address is not the one the program printed");
		else if (!authorised(&r, &fq))
			respond_text(c, 403, "open the address the program printed (it carries this session's token)");
		else if (!strcmp(p, "/api/release"))
			api_release(c, &r);                 /* (its body is streamed to its file, not read here) */
		else if (r.clen > REQ_MAX)
			json_reply(c, 413, "{\"error\":%s}\n", "the request is too large");
		else if (read_body(c, &r))
			;                                   /* cut short: nothing to answer */
		else if (!strcmp(p, "/") || !strcmp(p, "/app.css") || !strcmp(p, "/app.js")) {
			if (strcmp(r.method, "GET"))
				respond_text(c, 405, "GET only");
			else if (!strcmp(p, "/app.css"))
				respond(c, 200, "text/css; charset=utf-8", ponf_css, sizeof ponf_css - 1, NULL);
			else if (!strcmp(p, "/app.js"))
				respond(c, 200, "text/javascript; charset=utf-8", ponf_js, sizeof ponf_js - 1, NULL);
			else {
				char ck[128];
				snprintf(ck, sizeof ck, "Set-Cookie: ponf_t=%s; Path=/; HttpOnly; SameSite=Strict\r\n", g_token);
				respond(c, 200, "text/html; charset=utf-8", ponf_page, sizeof ponf_page - 1, ck);
			}
		} else if (!strcmp(p, "/api/version")) {
			const char *v = "{\"program\":\"" PONF_NAME "\",\"version\":\"" PONF_VERSION "\",\"schema\":\"" PONF_SCHEMA "\"}\n";
			respond(c, 200, "application/json", v, strlen(v), NULL);
		} else if (!strcmp(p, "/api/defaults"))
			api_defaults(c);
		else if (!strcmp(p, "/api/about")) {
			struct buf out = { 0 };
			about_json(&out);
			respond(c, 200, "application/json", out.p, out.n, NULL);
			buf_free(&out);
		}
		else if (!strcmp(p, "/api/job")) {
			size_t n = 0;
			const char *q = param(r.query, "id", '&', &n);
			struct buf out = { 0 };
			if (q && jobs_status(atoi(q), &out) == 0)
				respond(c, 200, "application/json", out.p, out.n, NULL);
			else
				respond_text(c, 404, "no such job");
			buf_free(&out);
		} else if (!strcmp(p, "/api/detect") || !strcmp(p, "/api/quit") || !strcmp(p, "/api/backup") ||
			   !strcmp(p, "/api/setup") || !strcmp(p, "/api/install") || !strcmp(p, "/api/install/confirm") ||
			   !strcmp(p, "/api/start") || !strcmp(p, "/api/job/stop")) {
			if (strcmp(r.method, "POST"))
				respond_text(c, 405, "POST only");
			else if (strncmp(r.ctype, "application/json", 16))
				respond_text(c, 415, "JSON only");
			else if (!strcmp(p, "/api/quit")) {
				respond(c, 200, "application/json", "{\"rc\":0}\n", 9, NULL);
				stop = true;
			} else if (!strcmp(p, "/api/backup"))
				api_job(c, &r, JOB_BACKUP);
			else if (!strcmp(p, "/api/setup"))
				api_job(c, &r, JOB_SETUP);
			else if (!strcmp(p, "/api/install"))
				api_install(c, &r, false, false);
			else if (!strcmp(p, "/api/start"))
				api_install(c, &r, false, true);
			else if (!strcmp(p, "/api/install/confirm"))
				api_install(c, &r, true, false);
			else if (!strcmp(p, "/api/job/stop")) {
				const char *body = buf_str(&r.raw) + r.body_off;
				if (jobs_stop((int)jv_get_s64(jv_at(body, body + r.clen), "job", 0)))
					respond(c, 200, "application/json", "{\"stopping\":true}\n", 18, NULL);
				else
					json_reply(c, 409, "{\"error\":%s}\n", "This task cannot be stopped now.");
			}
			else if (jobs_busy())
				json_reply(c, 409, "{\"rc\":1,\"error\":%s,\"detect\":null}\n", "Another task is still running. Wait for it to finish.");
			else
				api_detect(c, &r);
		} else
			respond_text(c, 404, "no such page");
		drain(c, &r);
		buf_wipe(&r.raw);
		net_close(c);
	}
	net_close(ls);
	jobs_quit();
	release_drop();
	return RC_OK;
}
