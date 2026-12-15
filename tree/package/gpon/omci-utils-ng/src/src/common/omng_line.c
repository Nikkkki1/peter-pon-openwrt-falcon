/* SPDX-License-Identifier: GPL-2.0-only */
#include "base/base.h"
#include <string.h>
#include "omng_line.h"
#include "omng_status.h"   /* OMNG_PERSONA_DOC, OMNG_PERSONA_DOC_MAX */
#include "json/json.h"     /* the identity document walked to its one row */

const char *omng_line_why_name(enum omng_line_why why)
{
	switch (why) {
	case OMNG_LINE_REREGISTER: return "re-registration";
	case OMNG_LINE_REBOOT: return "reboot";
	case OMNG_LINE_UPGRADE: return "upgrade";
	}
	return "leave";
}

const char *omng_line_dg_word(u8 dg)
{
	switch (dg) {
	case OMNG_LINE_DG_OFF: return "off";
	case OMNG_LINE_DG_SENT: return "sent";
	case OMNG_LINE_DG_NOT_O5: return "not_in_o5";
	case OMNG_LINE_DG_NO_ONU_ID: return "no_onu_id";
	case OMNG_LINE_DG_NO_STATE: return "state_unreadable";
	case OMNG_LINE_DG_SEND_FAILED: return "send_failed";
	}
	return "off";
}

const char *omng_line_dg_text(u8 dg)
{
	switch (dg) {
	case OMNG_LINE_DG_SENT: return "Dying_Gasp sent to the OLT";
	case OMNG_LINE_DG_NOT_O5: return "no Dying_Gasp (the ONU was not registered with the OLT)";
	case OMNG_LINE_DG_NO_ONU_ID: return "no Dying_Gasp (the ONU had no ONU-ID)";
	case OMNG_LINE_DG_NO_STATE: return "no Dying_Gasp (the PON state could not be read)";
	case OMNG_LINE_DG_SEND_FAILED: return "no Dying_Gasp (the driver refused to send it)";
	}
	return "";
}

static u32 be32_at(const u8 *b, u32 off)
{
	return (u32)b[off] << 24 | (u32)b[off + 1] << 16 | (u32)b[off + 2] << 8 | b[off + 3];
}

static void dying_gasp(const struct omng_line_ops *ops, struct omng_line_res *r)
{
	u32 st[3] = { 0, 0, 0 };
	int e = ops->ioctl(ops->user, OMNG_LINE_FIO_PLOAM_STATE_GET, st, sizeof st);
	r->dg = OMNG_LINE_DG_NO_STATE;
	if (e != 0) { r->rc = e < 0 ? e : -5; return; }
	r->o_state = st[0] <= 7 ? (s8)st[0] : -1;
	r->dg = OMNG_LINE_DG_NOT_O5;
	if (r->o_state != 5) return;
	u8 gs[OMNG_LINE_GTC_STATUS_SIZE];
	memset(gs, 0, sizeof gs);
	e = ops->ioctl(ops->user, OMNG_LINE_FIO_GTC_STATUS_GET, gs, sizeof gs);
	r->dg = OMNG_LINE_DG_NO_STATE;
	if (e != 0) { r->rc = e < 0 ? e : -5; return; }
	u32 id = be32_at(gs, OMNG_LINE_ONU_ID_OFF);
	r->dg = OMNG_LINE_DG_NO_ONU_ID;
	if (id > 253) return;                              /* 254 / 255: no ONU-ID assigned (G.984.3 broadcast / unassigned) */
	u8 m[13];
	memset(m, 0, sizeof m);
	m[0] = (u8)id;
	m[1] = OMNG_LINE_PLOAM_DYING_GASP;                 /* m[2..11]: the ten unspecified bytes, 0 */
	m[12] = OMNG_LINE_DG_REPEAT;
	e = ops->ioctl(ops->user, OMNG_LINE_FIO_GTC_PLOAM_SEND, m, sizeof m);
	r->dg = OMNG_LINE_DG_SEND_FAILED;
	if (e != 0) { r->rc = e < 0 ? e : -5; return; }
	r->onu_id = (s16)id;
	r->gasp_sent = true;
	r->dg = OMNG_LINE_DG_SENT;
	if (ops->sleep_ms) ops->sleep_ms(ops->user, OMNG_LINE_DG_GRACE_MS);
}

int omng_line_leave(const struct omng_line_ops *ops, enum omng_line_why why, bool dying_gasp_on, struct omng_line_res *r)
{
	memset(r, 0, sizeof *r);
	r->o_state = -1;
	r->onu_id = -1;
	r->dg = OMNG_LINE_DG_OFF;
	if (!ops || !ops->ioctl) { r->rc = -22; return r->rc; }
	bool announce = dying_gasp_on;
	if (why == OMNG_LINE_REREGISTER) announce = false;
	if (announce)
		dying_gasp(ops, r);
	if (why != OMNG_LINE_REREGISTER && !r->gasp_sent) return r->rc;
	u32 off = 0, le = 1;
	int e = ops->ioctl(ops->user, OMNG_LINE_FIO_LINE_ENABLE_SET, &off, sizeof off);
	if (e != 0) { r->rc = e < 0 ? e : -5; return r->rc; }
	r->line_asked = true;
	e = ops->ioctl(ops->user, OMNG_LINE_FIO_LINE_ENABLE_GET, &le, sizeof le);
	if (e != 0) { r->rc = e < 0 ? e : -5; return r->rc; }
	r->line_off = le != 1;                             /* omci_api_start's own test: on == 1 */
	if (!r->line_off) r->rc = -5;
	return r->rc;
}

/* the decision is the row
 * `dying_gasp` of persona.cells[] — its in_force.value, on | off (what the module runs; `model` is what the layers under the
 * owner give, never the decision). The document is first checked to be ONE whole JSON text (a cut or a corrupt file decides
 * nothing: a truncated document could still hold the row before its cut), then walked by lib/json to that one row: the
 * members before `cells` and the rows before it are skipped as spans, never interpreted. */
int omng_line_doc_dying_gasp(const char *doc, u32 len)
{
	struct jv d, whole, cells, row;
	struct jit it;
	char w[16];
	if (!doc || !len) return OMNG_LINE_DOC_BAD;
	d = jv_at(doc, doc + len);
	if (!jv_strict(doc, len, 32, true, &whole)) return OMNG_LINE_DOC_BAD;
	if (!jv_get_str(d, "tool", w, sizeof w) || strcmp(w, "omcid")) return OMNG_LINE_DOC_BAD;
	if (!jv_get(d, "persona.cells", &cells) || !jit_start(cells, &it)) return OMNG_LINE_DOC_NO_ROW;
	while (jit_next(&it, NULL, &row)) {
		if (!jv_get_str(row, "id", w, sizeof w) || strcmp(w, "dying_gasp")) continue;
		if (!jv_get_str(row, "in_force.value", w, sizeof w)) return OMNG_LINE_DOC_NO_ROW;
		if (!strcmp(w, "on")) return 1;
		if (!strcmp(w, "off")) return 0;
		return OMNG_LINE_DOC_NO_ROW;
	}
	return OMNG_LINE_DOC_NO_ROW;
}

#if defined(__mips__)
#include "io/io.h"
#include <errno.h>

bool omng_line_dying_gasp_wanted(const char *path, const char **why)
{
	static char b[OMNG_PERSONA_DOC_MAX];
	const char *no = NULL;
	long n = path ? io_read_file(path, b, sizeof b) : -ENOENT;
	int w = n > 0 ? omng_line_doc_dying_gasp(b, (u32)n) : OMNG_LINE_DOC_BAD;
	if (n == -ENOENT) no = "there is no identity document: omcid has not written one";
	else if (n == -EFBIG) no = "the identity document is larger than omcid ever writes one";
	else if (n <= 0) no = "the identity document could not be read";
	else if (w == OMNG_LINE_DOC_BAD) no = "the identity document is not omcid's, or not a whole JSON text";
	else if (w == OMNG_LINE_DOC_NO_ROW) no = "the identity document holds no Dying Gasp setting";
	if (why) *why = no;
	return w < 0 ? OMNG_LINE_DYING_GASP_NO_PERSONA : w == 1;
}

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <syslog.h>
#include <sys/ioctl.h>
#include "gpon/gpon.h"
#include "mono/mono.h"
#include "slog/slog.h"

static int dev_ioctl(void *user, u32 req, void *buf, u32 len)
{
	struct gpon_exchange x = { 0, len, buf };
	if (ioctl(*(int *)user, req, &x) < 0) return -errno;
	return x.error;
}

static void dev_sleep(void *user, u32 ms) { (void)user; mono_sleep_ms(ms); }

int omng_line_leave_dev(const char *who, enum omng_line_why why, bool dying_gasp_on, struct omng_line_res *res)
{
	struct omng_line_res r;
	memset(&r, 0, sizeof r);
	r.o_state = -1;
	r.onu_id = -1;
	r.dg = OMNG_LINE_DG_OFF;
	if (why != OMNG_LINE_REREGISTER && !dying_gasp_on) {
		if (res) *res = r;
		return 0;                                  /* 7.5.1: nothing before the reset (omng_line.h) */
	}
	int fd = gpon_open(GPON_ONU);
	if (fd < 0) {
		slog(LOG_DAEMON | LOG_ERR, "%s: line leave (%s): /dev/onu0 cannot be opened (%d)", who, omng_line_why_name(why), fd);
		r.dg = dying_gasp_on ? OMNG_LINE_DG_NO_STATE : OMNG_LINE_DG_OFF;
		r.rc = fd;
		if (res) *res = r;
		return fd;
	}
	struct omng_line_ops ops = { dev_ioctl, dev_sleep, &fd };
	omng_line_leave(&ops, why, dying_gasp_on, &r);
	close(fd);
	slog(LOG_DAEMON | (r.rc ? LOG_ERR : LOG_NOTICE), "%s: line leave (%s): %s%s%s (%d)", who, omng_line_why_name(why),
	     omng_line_dg_text(r.dg), r.dg != OMNG_LINE_DG_OFF ? ", " : "",
	     r.line_off ? "line off" : r.line_asked ? "line off asked, still on" : "line untouched", r.rc);
	if (res) *res = r;
	return r.rc;
}
#endif
