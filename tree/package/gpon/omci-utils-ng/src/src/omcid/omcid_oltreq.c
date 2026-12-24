/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_oltreq.c — the record of what the OLT asked for and this ONU never does. Interface and
 * rules: omcid_oltreq.h. PURE tier: no syscall, no heap; every effect goes through the daemon's hooks.
 *
 * ⛔ No write, exec or ioctl primitive may appear in this file: it only RENDERS (the daemon's publish hook writes). */
#include "omcid_oltreq.h"
#include "omcid_swimage.h"
#include "omcid_equip.h"
#include "omng_oltimg.h"
#include "omcid_swstream.h"
#include <stdarg.h>
#include "str/str.h"
#include "io/io.h"
#include "proc/proc.h"
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>

#pragma GCC poison system popen execl execlp execle execv execvp execve fork vfork posix_spawn posix_spawnp
#pragma GCC poison fopen freopen open openat creat write pwrite fwrite unlink rename truncate ftruncate ioctl
#pragma GCC poison io_write_all io_write_str io_replace_file proc_spawn
#pragma GCC poison omci_api_issue dev_issue env_set reboot

static struct omcid_oltreq_hooks g_h;
static struct omcid_oltreq_ent g_ring[OMCID_OLTREQ_RING];
static u32 g_n;                                   /* entries ever made (g_ring[(g_n - 1) % RING] is the newest) */
static struct omcid_oltreq_counts g_c;
static struct omcid_swdl_status g_dl;
static struct omcid_swdl_pretend g_pr;
static char g_doc[OMCID_OLTREQ_DOC];
static struct { u16 cls, inst; u8 action, have_olt; u8 olt[4]; u32 n, first_s, last_s; } g_rc[OMCID_RC_N];
static u32 g_rc_n, g_rc_dropped;
static struct { bool have; u8 status; u32 n, first_s, last_s; } g_loid;   /* the OLT's LOID verdict */

void omcid_oltreq_hooks_set(const struct omcid_oltreq_hooks *h)
{
	if (h)
		g_h = *h;
	else
		memset(&g_h, 0, sizeof g_h);
}

void omcid_oltreq_reset(void)
{
	memset(&g_h, 0, sizeof g_h);
	memset(g_ring, 0, sizeof g_ring);
	g_n = 0;
	memset(&g_c, 0, sizeof g_c);
	memset(&g_dl, 0, sizeof g_dl);
	memset(&g_pr, 0, sizeof g_pr);
	memset(g_rc, 0, sizeof g_rc);
	g_rc_n = g_rc_dropped = 0;
	memset(&g_loid, 0, sizeof g_loid);
}

/* ================================================================================ clocks */
static u32 up_s(void)
{
	u64 us;
	return omcid_equip_uptime_us(&us) ? (u32)(us / 1000000u) : 0u;
}

static u64 wall_s(void)
{
	u64 s = 0;
	if (g_h.wall_s && g_h.wall_s(g_h.user, &s))
		return s;
	return 0;
}

u64 omcid_oltreq_wall(void) { return wall_s(); }

u32 omcid_oltreq_mono(void)
{
	u64 s = 0;
	if (g_h.mono_s && g_h.mono_s(g_h.user, &s))
		return (u32)s;
	return up_s();
}

/* ================================================================================ text helpers */
u32 omcid_oltreq_escape(const u8 *p, u32 n, char *out, u32 cap)
{
	u32 o = 0;
	static const char hx[] = "0123456789abcdef";
	if (!cap)
		return 0;
	while (n && p[n - 1] == 0)
		n--;
	for (u32 i = 0; i < n; i++) {
		u8 c = p[i];
		if (c >= 0x20 && c <= 0x7e && c != '\\') {
			if (o + 1 >= cap)
				break;
			out[o++] = (char)c;
		} else if (c == '\\') {
			if (o + 2 >= cap)
				break;
			out[o++] = '\\';
			out[o++] = '\\';
		} else {
			if (o + 4 >= cap)
				break;
			out[o++] = '\\';
			out[o++] = 'x';
			out[o++] = hx[c >> 4];
			out[o++] = hx[c & 15];
		}
	}
	out[o] = 0;
	return o;
}

/* a JSON string: '"' and '\\' escaped, bytes < 0x20 and >= 0x7f as \u00XX (one byte = one code point: always valid JSON).
 * The same rule as src/common/omng_status.c's omng_json_strn (not linked here: omcid's PURE tier is self-contained). */
static void jstr(strbuf *sb, const char *s)
{
	static const char hx[] = "0123456789abcdef";
	sb_putc(sb, '"');
	for (; *s; s++) {
		u8 c = (u8)*s;
		if (c == '"' || c == '\\') {
			sb_putc(sb, '\\');
			sb_putc(sb, (char)c);
		} else if (c < 0x20 || c >= 0x7f) {
			sb_puts(sb, "\\u00");
			sb_putc(sb, hx[c >> 4]);
			sb_putc(sb, hx[c & 15]);
		} else {
			sb_putc(sb, (char)c);
		}
	}
	sb_putc(sb, '"');
}

static void jkey(strbuf *sb, const char *k, bool *first)
{
	if (!*first)
		sb_putc(sb, ',');
	*first = false;
	jstr(sb, k);
	sb_putc(sb, ':');
}
static void jint(strbuf *sb, const char *k, u64 v, bool *first) { jkey(sb, k, first); sb_putu64(sb, v); }
static void jbool(strbuf *sb, const char *k, bool v, bool *first) { jkey(sb, k, first); sb_puts(sb, v ? "true" : "false"); }
static void jnull(strbuf *sb, const char *k, bool *first) { jkey(sb, k, first); sb_puts(sb, "null"); }
static void jtxt(strbuf *sb, const char *k, const char *v, bool *first)
{
	jkey(sb, k, first);
	if (v)
		jstr(sb, v);
	else
		sb_puts(sb, "null");
}
static void jintn(strbuf *sb, const char *k, bool have, u64 v, bool *first)
{
	if (have)
		jint(sb, k, v, first);
	else
		jnull(sb, k, first);
}
/* a byte string as printable text (trailing NULs trimmed): "" for all zero */
static void jbytes(strbuf *sb, const char *k, const u8 *p, u32 n, bool *first)
{
	char t[OMCID_OLTREQ_TEXT];
	(void)omcid_oltreq_escape(p, n, t, sizeof t);
	jtxt(sb, k, t, first);
}
static void hexs(const u8 *p, u32 n, char *out)
{
	static const char hx[] = "0123456789abcdef";
	for (u32 i = 0; i < n; i++) {
		out[2 * i] = hx[p[i] >> 4];
		out[2 * i + 1] = hx[p[i] & 15];
	}
	out[2 * n] = 0;
}

/* ================================================================================ the ring */
static struct omcid_oltreq_ent *ring_add(u8 kind, u8 action, u16 cls, u16 inst, const char *what, u8 result)
{
	struct omcid_oltreq_ent *e = &g_ring[g_n % OMCID_OLTREQ_RING];
	memset(e, 0, sizeof *e);
	e->seq = ++g_n;
	g_c.seq = g_n;
	e->up_s = omcid_oltreq_mono();
	e->wall_s = wall_s();
	e->kind = kind;
	e->action = action;
	e->cls = cls;
	e->inst = inst;
	e->result = result;
	e->fmt = 0xff;
	strlcpy(e->what, what ? what : "", sizeof e->what);
	return e;
}

const struct omcid_oltreq_ent *omcid_oltreq_recent(u32 i)
{
	u32 have = g_n < OMCID_OLTREQ_RING ? g_n : OMCID_OLTREQ_RING;
	if (i >= have)
		return NULL;
	return &g_ring[(g_n - 1u - i) % OMCID_OLTREQ_RING];
}

void omcid_oltreq_counts(struct omcid_oltreq_counts *c)
{
	if (c)
		*c = g_c;
}

void omcid_oltreq_log(int prio, const char *fmt, ...)
{
	char line[256];
	va_list ap;
	if (!g_h.log)
		return;
	va_start(ap, fmt);
	vsnprintf(line, sizeof line, fmt, ap);
	va_end(ap);
	g_h.log(g_h.user, prio, line);
}

/* ================================================================================ the document */
static const char *state_name(u8 s)
{
	return s == 1 ? "downloading" : s == 3 ? "stored" : "idle";
}
static const char *outcome_name(u8 o)
{
	static const char *const n[] = { "none", "stored", "crc_mismatch", "size_mismatch", "timeout", "aborted", "rejected",
					 "refused" };
	return o < ARRAY_LEN(n) ? n[o] : "none";
}
/* the memory rule's words */
static const char *cap_name(u8 c)
{
	static const char *const n[] = { "none", "writing", "kept", "not_kept", "dropped", "removed" };
	return c < ARRAY_LEN(n) ? n[c] : "none";
}

static const char *why_name(u8 w)
{
	static const char *const n[] = { NULL, "memory_admission", "memory_pressure", "memory_unknown", "capture_error",
					 "download_ended", "empty_image" };
	return w < ARRAY_LEN(n) ? n[w] : NULL;
}

static const char *source_name(u8 s)
{
	return s == OMCID_SWDL_SRC_DRIVER ? "driver" : s == OMCID_SWDL_SRC_MESSAGE ? "message" : NULL;
}

static void render_ent(strbuf *sb, const struct omcid_oltreq_ent *e)
{
	bool f = true;
	sb_putc(sb, '{');
	jint(sb, "seq", e->seq, &f);
	jtxt(sb, "kind", e->kind == OMCID_OLTREQ_RDEBUG ? "remote_debug" : "sw_download", &f);
	jint(sb, "class", e->cls, &f);
	jint(sb, "instance", e->inst, &f);
	jint(sb, "action", e->action, &f);
	jtxt(sb, "what", e->what, &f);
	jint(sb, "result", e->result, &f);
	jintn(sb, "format", e->kind == OMCID_OLTREQ_RDEBUG && e->fmt != 0xff, e->fmt, &f);
	jtxt(sb, "command", e->kind == OMCID_OLTREQ_RDEBUG && (e->mask & 0x4000u) ? e->text : NULL, &f);
	jtxt(sb, "note", e->kind == OMCID_OLTREQ_SWDL && e->text[0] ? e->text : NULL, &f);
	jint(sb, "up_s", e->up_s, &f);
	jintn(sb, "wall_s", e->wall_s != 0, e->wall_s, &f);
	sb_putc(sb, '}');
}

static void render_uimage(strbuf *sb, const u8 *h)
{
	bool f = true;
	char name[33];
	memcpy(name, h + 32, 32);
	name[32] = 0;
	sb_putc(sb, '{');
	jbool(sb, "magic_ok", get_be32(h) == 0x27051956u, &f);
	jint(sb, "arch", h[29], &f);
	jint(sb, "os", h[28], &f);
	jint(sb, "type", h[30], &f);
	jint(sb, "comp", h[31], &f);
	jint(sb, "time", get_be32(h + 8), &f);
	jint(sb, "data_size", get_be32(h + 12), &f);
	jint(sb, "load", get_be32(h + 16), &f);
	jint(sb, "entry", get_be32(h + 20), &f);
	jint(sb, "header_crc", get_be32(h + 4), &f);
	jint(sb, "data_crc", get_be32(h + 24), &f);
	jbytes(sb, "name", (const u8 *)name, 32, &f);
	sb_putc(sb, '}');
}

static void render_stream(strbuf *sb, const struct omcid_swdl_status *d, bool *f)
{
	struct omcid_swstream_status ss;
	bool g = true, streamed;
	static const char *const sname[] = { "off", "streaming", "complete", "truncated" };
	omcid_swstream_status(&ss);
	streamed = d->any && ss.state == OMCID_SWSTREAM_COMPLETE;
	jtxt(sb, "kept_as", !d->any ? NULL : d->kept && streamed ? "ram_and_stream" : d->kept ? "ram" : streamed ? "stream" : "none", f);
	jkey(sb, "stream", f);
	sb_putc(sb, '{');
	jint(sb, "readers", ss.readers, &g);
	jtxt(sb, "state", d->any && ss.state < ARRAY_LEN(sname) ? sname[ss.state] : "off", &g);
	jint(sb, "bytes", d->any ? ss.bytes : 0u, &g);
	jtxt(sb, "truncated_why", d->any && ss.state == OMCID_SWSTREAM_TRUNCATED && ss.why[0] ? ss.why : NULL, &g);
	jintn(sb, "truncated_at", d->any && ss.state == OMCID_SWSTREAM_TRUNCATED && ss.why[0], ss.why_at, &g);
	sb_putc(sb, '}');
	jkey(sb, "sink", f);
	if (!ss.sink) {
		sb_puts(sb, "null");
		return;
	}
	g = true;
	sb_putc(sb, '{');
	jtxt(sb, "target", ss.sink_target[0] && strcmp(ss.sink_target, "-") ? ss.sink_target : NULL, &g);
	jtxt(sb, "state", ss.sink_state[0] ? ss.sink_state : NULL, &g);
	jint(sb, "bytes", ss.sink_bytes, &g);
	jtxt(sb, "error", ss.sink_error[0] ? ss.sink_error : NULL, &g);
	sb_putc(sb, '}');
}

static void render_dl(strbuf *sb)
{
	const struct omcid_swdl_status *d = &g_dl;
	bool f = true;
	char sha[65], c8[9];
	sb_putc(sb, '{');
	jtxt(sb, "mode", omcid_swimage_mode() == OMCID_SWDL_REFUSE ? "refuse" : "pretend", &f);   /* the mode in force */
	jbool(sb, "started", d->any, &f);
	jtxt(sb, "state", state_name(d->state), &f);
	jintn(sb, "instance", d->any, d->instance, &f);
	jintn(sb, "window", d->any, d->window, &f);
	jkey(sb, "extended", &f);
	sb_puts(sb, d->any ? (d->extended ? "true" : "false") : "null");
	jtxt(sb, "source", d->any ? source_name(d->source) : NULL, &f);
	jintn(sb, "declared_size", d->any, d->declared, &f);
	jint(sb, "received", d->received, &f);
	jint(sb, "windows", d->windows, &f);
	jint(sb, "bad_windows", d->bad_windows, &f);
	jtxt(sb, "outcome", outcome_name(d->outcome), &f);
	if (d->crc_known) {
		snprintf(c8, sizeof c8, "%08x", d->crc_olt);
		jtxt(sb, "crc_olt", c8, &f);
		snprintf(c8, sizeof c8, "%08x", d->crc_ours);
		jtxt(sb, "crc_ours", c8, &f);
		jbool(sb, "crc_ok", d->crc_olt == d->crc_ours, &f);
	} else {
		jnull(sb, "crc_olt", &f);
		jnull(sb, "crc_ours", &f);
		jnull(sb, "crc_ok", &f);
	}
	jbool(sb, "kept", d->kept, &f);
	jtxt(sb, "not_kept", d->any && !d->kept && d->not_kept[0] ? d->not_kept : NULL, &f);
	jtxt(sb, "path", d->kept && d->path[0] ? d->path : NULL, &f);
	jtxt(sb, "capture", cap_name(d->capture), &f);
	jtxt(sb, "capture_reason", d->capture_reason ? why_name(d->capture_reason) : NULL, &f);
	jintn(sb, "capture_mem_kb", d->capture != OMCID_SWDL_CAP_NONE && d->capture_mem_kb >= 0, (u64)(u32)d->capture_mem_kb, &f);
	if (d->have_sha) {
		hexs(d->sha256, 32, sha);
		jtxt(sb, "sha256", sha, &f);
	} else {
		jnull(sb, "sha256", &f);
	}
	jkey(sb, "uimage", &f);
	if (d->have_hdr)
		render_uimage(sb, d->hdr);
	else
		sb_puts(sb, "null");
	jtxt(sb, "image_format", omcid_fwver_format_name(d->fw.format), &f);
	jtxt(sb, "version_source", d->have_version ? omcid_fwver_source_name(d->fw.source) : NULL, &f);
	jtxt(sb, "version_why", d->have_version ? NULL : omcid_fwver_why_name(d->fw.why), &f);
	jkey(sb, "cramfs", &f);
	if (d->fw.cramfs) {
		bool g = true;
		sb_putc(sb, '{');
		jint(sb, "offset", d->fw.offset, &g);
		jtxt(sb, "endian", d->fw.big_endian ? "big" : "little", &g);
		jint(sb, "fs_size", d->fw.fs_size, &g);
		jint(sb, "files", d->fw.files, &g);
		sb_putc(sb, '}');
	} else {
		sb_puts(sb, "null");
	}
	if (d->have_version)
		jbytes(sb, "version", d->version, 14, &f);
	else
		jnull(sb, "version", &f);
	if (d->have_tail)
		jbytes(sb, "tail24", d->tail24, 24, &f);
	else
		jnull(sb, "tail24", &f);
	jkey(sb, "version_derived", &f);
	sb_puts(sb, d->have_version ? (d->fw.derived ? "true" : "false") : "null");
	jtxt(sb, "release", d->fw.release[0] ? d->fw.release : NULL, &f);
	/* the image's first bytes (hex; up to 4), whatever the format — what names an unknown one; null before the End */
	if ((d->outcome == OMCID_SWDL_OUT_OK || d->outcome == OMCID_SWDL_OUT_REJECTED) && d->received) {
		char h4[9];
		hexs(d->hdr, d->received < 4u ? d->received : 4u, h4);
		jtxt(sb, "first_bytes", h4, &f);
	} else {
		jnull(sb, "first_bytes", &f);
	}
	render_stream(sb, d, &f);
	jintn(sb, "start_up_s", d->any, d->t_start, &f);
	jintn(sb, "end_up_s", d->t_end != 0, d->t_end, &f);
	jintn(sb, "start_wall_s", d->w_start != 0, d->w_start, &f);
	jintn(sb, "end_wall_s", d->w_end != 0, d->w_end, &f);
	sb_putc(sb, '}');
}

static void render_pretend(strbuf *sb)
{
	const struct omcid_swdl_pretend *p = &g_pr;
	bool f = true, fi;
	char sha[65];
	sb_putc(sb, '{');
	jbool(sb, "active", p->valid, &f);
	jintn(sb, "running", p->valid, p->active, &f);
	jintn(sb, "committed", p->valid, p->committed, &f);
	jkey(sb, "images", &f);
	sb_putc(sb, '[');
	fi = true;
	for (u32 i = 0; p->valid && i < 2; i++) {
		bool g = true;
		if (!(p->over & (1u << i)))
			continue;
		if (!fi)
			sb_putc(sb, ',');
		fi = false;
		sb_putc(sb, '{');
		jint(sb, "instance", i, &g);
		jbytes(sb, "version", p->ver[i], 14, &g);
		hexs(p->sha256[i], 32, sha);
		jtxt(sb, "sha256", sha, &g);
		jint(sb, "size", p->size[i], &g);
		sb_putc(sb, '}');
	}
	sb_putc(sb, ']');
	jintn(sb, "since_wall_s", p->valid && p->since_wall_s, p->since_wall_s, &f);
	sb_putc(sb, '}');
}

/* ngd_attr_text's rule (the text ngd.json carried): trailing NULs dropped, a byte outside 0x20..0x7e or a backslash as \xNN */
static void rc_text(const u8 *b, u32 n, char *out)
{
	static const char hx[] = "0123456789abcdef";
	u32 k = 0;
	while (n && b[n - 1u] == 0)
		n--;
	for (u32 i = 0; i < n; i++) {
		if (b[i] >= 0x20 && b[i] < 0x7f && b[i] != '\\') {
			out[k++] = (char)b[i];
		} else {
			out[k++] = '\\';
			out[k++] = 'x';
			out[k++] = hx[b[i] >> 4];
			out[k++] = hx[b[i] & 15];
		}
	}
	out[k] = 0;
}

bool omcid_oltreq_rc_class(u32 cls)
{
	return cls == 245u || cls == 65437u;
}

bool omcid_oltreq_rc(u16 cls, u16 inst, u8 action, const u8 *olt)
{
	u32 i, now = omcid_oltreq_mono();
	bool fresh = false;
	if (!omcid_oltreq_rc_class(cls))
		return false;
	for (i = 0; i < g_rc_n; i++)
		if (g_rc[i].cls == cls && g_rc[i].inst == inst && g_rc[i].action == action)
			break;
	if (i == g_rc_n) {
		if (g_rc_n >= OMCID_RC_N) {
			g_rc_dropped++;
			omcid_oltreq_publish();
			return false;
		}
		memset(&g_rc[i], 0, sizeof g_rc[i]);
		g_rc[i].cls = cls;
		g_rc[i].inst = inst;
		g_rc[i].action = action;
		g_rc[i].first_s = now;
		g_rc_n++;
		fresh = true;
	}
	g_rc[i].n++;
	g_rc[i].last_s = now;
	g_rc[i].have_olt = olt != NULL;
	if (olt)
		memcpy(g_rc[i].olt, olt, 4);
	else
		memset(g_rc[i].olt, 0, 4);
	if (fresh)
		omcid_oltreq_log(OMCID_LOG_WARNING, "[omcid] the OLT wrote ME %u (instance %u, action %u), a remote-control entry "
				 "(%s): recorded, see the Connection page", cls, inst, action,
				 cls == 245u ? "factory reset on HSGQ equipment" : "Huawei's remote command line");
	omcid_oltreq_publish();
	return fresh;
}

/* ================================================================================ the OLT's LOID verdict */
const char *omcid_oltreq_loid_meaning(u8 status)
{
	static const char *const m[] = { "not checked yet", "accepted", "the OLT does not know this LOID",
					 "the LOID password is wrong", "this LOID is already in use by another ONU" };
	return status < ARRAY_LEN(m) ? m[status] : "an unknown value";
}

void omcid_oltreq_loid(u8 status)
{
	u32 now = omcid_oltreq_mono();
	bool changed = !g_loid.have || g_loid.status != status;
	if (!g_loid.have)
		g_loid.first_s = now;
	g_loid.have = true;
	g_loid.status = status;
	g_loid.n++;
	g_loid.last_s = now;
	if (changed)
		omcid_oltreq_log(status == 2 || status == 3 || status == 4 ? OMCID_LOG_WARNING : OMCID_LOG_NOTICE,
				 "[omcid] The OLT checked the LOID: %s (status %u)%s", omcid_oltreq_loid_meaning(status), status,
				 status == 2 || status == 3 ? " - enter the LOID and LOID password the operator assigned "
				 "(GPON > ONU Configuration)" : status == 4 ? " - another ONU on this fibre uses the same LOID" : "");
	omcid_oltreq_publish();
}

static void render_loid(strbuf *sb)
{
	bool f = true;
	sb_putc(sb, '{');
	jintn(sb, "status", g_loid.have, g_loid.status, &f);
	if (g_loid.have)
		jtxt(sb, "meaning", omcid_oltreq_loid_meaning(g_loid.status), &f);
	else
		jnull(sb, "meaning", &f);
	jint(sb, "n", g_loid.n, &f);
	jintn(sb, "first_s", g_loid.have, g_loid.first_s, &f);
	jintn(sb, "last_s", g_loid.have, g_loid.last_s, &f);
	sb_putc(sb, '}');
}

static void render_rc(strbuf *sb)
{
	sb_printf(sb, "{\"watching\":true,\"dropped\":%u,\"items\":[", g_rc_dropped);
	for (u32 i = 0; i < g_rc_n; i++) {
		char t[4 * 4 + 1];
		sb_printf(sb, "%s{\"class\":%u,\"instance\":%u,\"action\":%u,\"n\":%u,\"first_s\":%u,\"last_s\":%u,\"olt\":",
			     i ? "," : "", g_rc[i].cls, g_rc[i].inst, g_rc[i].action, g_rc[i].n, g_rc[i].first_s, g_rc[i].last_s);
		if (g_rc[i].have_olt) {
			rc_text(g_rc[i].olt, 4, t);
			jstr(sb, t);
		} else {
			sb_puts(sb, "null");
		}
		sb_putc(sb, '}');
	}
	sb_puts(sb, "]}");
}

void omcid_oltreq_render(strbuf *sb, u32 up, u32 mono)
{
	bool f = true;
	const struct omcid_oltreq_ent *last = NULL;
	u32 i;
	/* the envelope */
	sb_puts(sb, "{\"schema\":\"omci-ng/1\",\"tool\":\"" OMCID_OLTREQ_TOOL "\",\"version\":\"omci-utils-ng omcid 1\",\"pid\":");
	sb_printf(sb, "%d", (int)g_h.pid);
	sb_puts(sb, ",\"" OMCID_OLTREQ_TOOL "\":{");
	/* counts */
	jkey(sb, "counts", &f);
	{
		bool g = true;
		sb_putc(sb, '{');
		jint(sb, "requests", g_c.seq, &g);
		jint(sb, "remote_debug_sets", g_c.rdebug_sets, &g);
		jint(sb, "remote_debug_commands", g_c.rdebug_commands, &g);
		jint(sb, "sw_download_starts", g_c.sw_starts, &g);
		jint(sb, "sw_download_ends", g_c.sw_ends, &g);
		jint(sb, "sw_activates", g_c.sw_activates, &g);
		jint(sb, "sw_commits", g_c.sw_commits, &g);
		jint(sb, "sw_kept", g_c.sw_kept, &g);
		jint(sb, "sw_failed", g_c.sw_failed, &g);
		sb_putc(sb, '}');
	}
	/* remote debug: never executed — the newest command */
	for (i = 0; (last = omcid_oltreq_recent(i)) != NULL; i++)
		if (last->kind == OMCID_OLTREQ_RDEBUG)
			break;
	jkey(sb, "remote_debug", &f);
	{
		bool g = true;
		sb_putc(sb, '{');
		jbool(sb, "executed", false, &g);
		jkey(sb, "last", &g);
		if (last)
			render_ent(sb, last);
		else
			sb_puts(sb, "null");
		sb_putc(sb, '}');
	}
	/* the ring, oldest first */
	jkey(sb, "recent", &f);
	sb_putc(sb, '[');
	{
		u32 have = g_n < OMCID_OLTREQ_RING ? g_n : OMCID_OLTREQ_RING;
		for (i = have; i > 0; i--) {
			if (i != have)
				sb_putc(sb, ',');
			render_ent(sb, omcid_oltreq_recent(i - 1u));
		}
	}
	sb_putc(sb, ']');
	jkey(sb, "sw_download", &f);
	render_dl(sb);
	jkey(sb, "pretend", &f);
	render_pretend(sb);
	jkey(sb, "remote_control", &f);
	render_rc(sb);
	jkey(sb, "logical_id_check", &f);
	render_loid(sb);
	sb_putc(sb, '}');
	/* the envelope's tail: omcid's uptime, then CLOCK_MONOTONIC */
	sb_printf(sb, ",\"uptime_s\":%u,\"updated_s\":%u}\n", up, mono);
}

void omcid_oltreq_publish(void)
{
	strbuf sb;
	if (!g_h.publish)
		return;
	sb_init(&sb, g_doc, sizeof g_doc);
	omcid_oltreq_render(&sb, up_s(), omcid_oltreq_mono());
	if (sb_ok(&sb))
		g_h.publish(g_h.user, sb.buf, sb.len);
	else
		omcid_oltreq_log(OMCID_LOG_ERR, "[omcid] %s not written: larger than %u bytes", OMCID_OLTREQ_PATH,
				 (unsigned)sizeof g_doc);
}

/* ================================================================================ recording */
void omcid_oltreq_rdebug(u16 instance, u16 mask, u8 fmt, const u8 cmd[25], u8 result)
{
	struct omcid_oltreq_ent *e = ring_add(OMCID_OLTREQ_RDEBUG, OMCI_ACT_SET, 158, instance, "set", result);
	e->mask = mask;
	e->fmt = (mask & 0x8000u) ? fmt : 0xff;
	g_c.rdebug_sets++;
	if (mask & 0x4000u) {
		g_c.rdebug_commands++;
		(void)omcid_oltreq_escape(cmd, 25, e->text, sizeof e->text);
		omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] OLT remote debug (ME 158 instance %u): command \"%s\" (format %u) "
				 "accepted, NOT executed", instance, e->text, fmt);
	} else {
		omcid_oltreq_log(OMCID_LOG_NOTICE, "[omcid] OLT remote debug (ME 158 instance %u): a Set without a command "
				 "(attribute mask 0x%04x, answered %u), nothing executed", instance, mask, result);
	}
	omcid_oltreq_publish();
}

void omcid_oltreq_swdl_step(u8 action, u16 instance, const char *what, u8 result, int prio, const char *line)
{
	struct omcid_oltreq_ent *e = ring_add(OMCID_OLTREQ_SWDL, action, OMCID_SWIMAGE_CLASS, instance, what, result);
	if (line) {
		/* the note: the log line without its "[omcid] " prefix, cut to the entry */
		const char *n = line;
		if (strncmp(n, "[omcid] ", 8) == 0)
			n += 8;
		strlcpy(e->text, n, sizeof e->text);
		if (g_h.log)
			g_h.log(g_h.user, prio, line);
	}
	switch (action) {
	case OMCI_ACT_SW_DL_START: g_c.sw_starts++; break;
	case OMCI_ACT_SW_DL_END:   g_c.sw_ends++; break;
	case OMCI_ACT_SW_ACTIVATE: g_c.sw_activates++; break;
	case OMCI_ACT_SW_COMMIT:   g_c.sw_commits++; break;
	default: break;
	}
	omcid_oltreq_publish();
}

void omcid_oltreq_swdl(const struct omcid_swdl_status *st)
{
	if (!st)
		return;
	/* each download's outcome is counted once: when it first appears for that download (gen) */
	if (st->outcome != OMCID_SWDL_OUT_NONE && (st->gen != g_dl.gen || g_dl.outcome == OMCID_SWDL_OUT_NONE)) {
		if (st->outcome == OMCID_SWDL_OUT_OK && st->kept)
			g_c.sw_kept++;
		else if (st->outcome != OMCID_SWDL_OUT_OK)
			g_c.sw_failed++;
	}
	g_dl = *st;
}

void omcid_oltreq_pretend(const struct omcid_swdl_pretend *p)
{
	if (p)
		g_pr = *p;
	else
		memset(&g_pr, 0, sizeof g_pr);
}

/* ================================================================================ the pretence's file format */
static void put_hex(strbuf *sb, const char *k, const u8 *p, u32 n)
{
	char h[2 * 32 + 1];
	hexs(p, n, h);
	sb_printf(sb, "%s=%s\n", k, h);
}

void omcid_swdl_pretend_render(const struct omcid_swdl_pretend *p, strbuf *sb)
{
	sb_printf(sb, "omci-ng olt_fw.state %u\n", OMCID_SWDL_PRETEND_VERSION);
	sb_printf(sb, "active=%u\ncommitted=%u\nover=%u\n", p->active, p->committed, p->over);
	put_hex(sb, "ver0", p->ver[0], 14);
	put_hex(sb, "ver1", p->ver[1], 14);
	put_hex(sb, "sha0", p->sha256[0], 32);
	put_hex(sb, "sha1", p->sha256[1], 32);
	sb_printf(sb, "size0=%u\nsize1=%u\n", p->size[0], p->size[1]);
	sb_puts(sb, "since=");
	sb_putu64(sb, p->since_wall_s);
	sb_printf(sb, "\nbasis_active=%u\nbasis_committed=%u\nbasis_valid0=%u\nbasis_valid1=%u\n", p->basis_active,
		     p->basis_committed, p->basis_valid[0], p->basis_valid[1]);
	put_hex(sb, "basis_ver0", p->basis_ver[0], 14);
	put_hex(sb, "basis_ver1", p->basis_ver[1], 14);
	if (p->boot_set && p->active != p->committed)
		put_hex(sb, "boot", p->boot, 16);
	if (p->unread_set)
		put_hex(sb, "unread", p->unread, 32);
}

/* exactly 2n hex digits */
static bool get_hex(const char *v, u32 vl, u8 *out, u32 n)
{
	if (vl != 2u * n)
		return false;
	for (u32 i = 0; i < n; i++) {
		int a = hex_digit(v[2 * i]), b = hex_digit(v[2 * i + 1]);
		if (a < 0 || b < 0)
			return false;
		out[i] = (u8)(a << 4 | b);
	}
	return true;
}
/* a decimal of at most 20 digits into a u64 (no overflow check past that: 20 digits fit) */
static bool get_dec(const char *v, u32 vl, u64 max, u64 *out)
{
	u64 x = 0;
	if (!vl || vl > 20)
		return false;
	for (u32 i = 0; i < vl; i++) {
		if (v[i] < '0' || v[i] > '9')
			return false;
		x = x * 10u + (u64)(v[i] - '0');
	}
	if (x > max)
		return false;
	*out = x;
	return true;
}

int omcid_swdl_pretend_parse(const char *text, u32 len, struct omcid_swdl_pretend *p)
{
	static const char hdr[] = "omci-ng olt_fw.state 1\n";
	u32 pos, seen = 0;
	memset(p, 0, sizeof *p);
	if (!text || len < sizeof hdr - 1u || memcmp(text, hdr, sizeof hdr - 1u) != 0)
		return -1;
	pos = sizeof hdr - 1u;
	while (pos < len) {
		const char *l = text + pos, *eq;
		u32 ll = 0, kl, vl;
		u64 x = 0;
		bool ok;
		while (pos + ll < len && l[ll] != '\n')
			ll++;
		pos += ll + 1u;
		if (!ll)
			continue;
		eq = NULL;
		for (u32 k = 0; k < ll; k++)
			if (l[k] == '=') {
				eq = l + k;
				break;
			}
		if (!eq)
			goto bad;
		kl = (u32)(eq - l);
		vl = ll - kl - 1u;
#define KEY(s) (kl == sizeof(s) - 1u && memcmp(l, s, kl) == 0)
		if (KEY("active"))         { ok = get_dec(eq + 1, vl, 1, &x); p->active = (u8)x; seen |= 1; }
		else if (KEY("committed")) { ok = get_dec(eq + 1, vl, 1, &x); p->committed = (u8)x; seen |= 2; }
		else if (KEY("over"))      { ok = get_dec(eq + 1, vl, 3, &x); p->over = (u8)x; seen |= 4; }
		else if (KEY("ver0"))      ok = get_hex(eq + 1, vl, p->ver[0], 14);
		else if (KEY("ver1"))      ok = get_hex(eq + 1, vl, p->ver[1], 14);
		else if (KEY("sha0"))      ok = get_hex(eq + 1, vl, p->sha256[0], 32);
		else if (KEY("sha1"))      ok = get_hex(eq + 1, vl, p->sha256[1], 32);
		else if (KEY("size0"))     { ok = get_dec(eq + 1, vl, 0xffffffffu, &x); p->size[0] = (u32)x; }
		else if (KEY("size1"))     { ok = get_dec(eq + 1, vl, 0xffffffffu, &x); p->size[1] = (u32)x; }
		else if (KEY("since"))     ok = get_dec(eq + 1, vl, ~(u64)0, &p->since_wall_s);
		else if (KEY("basis_active"))    { ok = get_dec(eq + 1, vl, 1, &x); p->basis_active = (u8)x; seen |= 8; }
		else if (KEY("basis_committed")) { ok = get_dec(eq + 1, vl, 1, &x); p->basis_committed = (u8)x; seen |= 16; }
		else if (KEY("basis_valid0"))    { ok = get_dec(eq + 1, vl, 1, &x); p->basis_valid[0] = (u8)x; }
		else if (KEY("basis_valid1"))    { ok = get_dec(eq + 1, vl, 1, &x); p->basis_valid[1] = (u8)x; }
		else if (KEY("basis_ver0"))      ok = get_hex(eq + 1, vl, p->basis_ver[0], 14);
		else if (KEY("basis_ver1"))      ok = get_hex(eq + 1, vl, p->basis_ver[1], 14);
		else if (KEY("boot"))            ok = p->boot_set = get_hex(eq + 1, vl, p->boot, 16);
		else if (KEY("unread"))          ok = p->unread_set = get_hex(eq + 1, vl, p->unread, 32);
		else ok = true;          /* a key a later version adds: ignored */
#undef KEY
		if (!ok)
			goto bad;
	}
	if ((seen & 31u) != 31u)
		goto bad;
	p->valid = true;
	return 0;
bad:
	memset(p, 0, sizeof *p);
	return -1;
}

/* ================================================================================ the write allowlist */
bool omcid_swdl_path_ok(const char *path)
{
	static const char *const ok[] = {
		OMCID_SWDL_CAPTURE_PART, OMCID_SWDL_CAPTURE_FILE, OMCID_SWDL_STATE_PATH, OMCID_SWDL_STATE_PATH ".tmp",
		OMCID_OLTREQ_PATH, OMCID_OLTREQ_PATH ".tmp",
		OMCID_YIELD_REQ, OMCID_YIELD_TMP, OMCID_YIELD_ACK,
		OMNG_OLTIMG_SOCK,
	};
	if (!path)
		return false;
	for (u32 i = 0; i < ARRAY_LEN(ok); i++)
		if (str_eq(path, ok[i]))
			return true;
	return false;
}
