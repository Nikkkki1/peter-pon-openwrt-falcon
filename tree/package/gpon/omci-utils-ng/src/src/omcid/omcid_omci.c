/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "crc32/crc32.h"
#include <string.h>
#include <errno.h>


u32 omci_mic_baseline(const u8 *buf44)
{
	return crc32_aal5(buf44, OMCI_BASELINE_LEN - OMCI_MIC_LEN);   /* over bytes 0..43 */
}

int omci_parse(const u8 *buf, u32 len, struct omci_msg *m)
{
	u8 dev;
	if (!buf || !m || len < OMCI_HDR_LEN)
		return -EINVAL;
	memset(m, 0, sizeof *m);
	dev = buf[3];
	if (dev != OMCI_DEV_BASELINE && dev != OMCI_DEV_EXTENDED)
		return -EPROTO;

	m->tci      = get_be16(buf);
	m->mt       = buf[2];
	m->dev_id   = dev;
	m->class_id = get_be16(buf + 4);
	m->instance = get_be16(buf + 6);
	m->action   = (u8)(m->mt & OMCI_MT_ACTION);
	m->ar       = (m->mt & OMCI_MT_AR) != 0;
	m->ak       = (m->mt & OMCI_MT_AK) != 0;
	m->db       = (m->mt & OMCI_MT_DB) != 0;
	m->extended = dev == OMCI_DEV_EXTENDED;

	if (!m->extended) {
		if (len < OMCI_HDR_LEN + OMCI_BASELINE_CONTENT)
			return -EBADMSG;
		if (len >= OMCI_BASELINE_LEN)
			m->mic_bad = get_be32(buf + OMCI_BASELINE_LEN - OMCI_MIC_LEN) != omci_mic_baseline(buf);
		m->content     = buf + OMCI_HDR_LEN;
		m->content_len = OMCI_BASELINE_CONTENT;
	} else {
		u32 clen;
		if (len < OMCI_EXT_HDR_LEN)
			return -EBADMSG;
		clen = get_be16(buf + OMCI_HDR_LEN);
		if (clen >= 1967u || len < OMCI_EXT_HDR_LEN + clen)
			return -EBADMSG;
		if (len >= OMCI_EXT_HDR_LEN + clen + OMCI_MIC_LEN)
			m->mic_bad = get_be32(buf + OMCI_EXT_HDR_LEN + clen) != crc32_aal5(buf, OMCI_EXT_HDR_LEN + clen);
		m->content     = buf + OMCI_EXT_HDR_LEN;
		m->content_len = (u16)clen;
	}
	return 0;
}

u32 omci_tx_wire_len(const u8 *frame, u32 len)
{
	u32 clen;
	if (!frame || len < OMCI_HDR_LEN)
		return 0;
	if (frame[3] == OMCI_DEV_BASELINE)
		return len >= OMCI_HDR_LEN + OMCI_BASELINE_CONTENT + 4u ? OMCI_HDR_LEN + OMCI_BASELINE_CONTENT + 4u : 0;
	if (frame[3] != OMCI_DEV_EXTENDED || len < OMCI_EXT_HDR_LEN)
		return 0;
	clen = get_be16(frame + OMCI_HDR_LEN);
	if (clen > 1966u)
		clen = 1966u;
	return len >= OMCI_EXT_HDR_LEN + clen ? OMCI_EXT_HDR_LEN + clen : 0;
}

bool omci_rsp_wants_reply(const u8 *frame, u32 len)
{
	return frame && len > 2 && (frame[2] & OMCI_MT_AK) != 0;
}

int omci_frame_baseline(u8 *buf48, u16 tci, u8 mt, u16 class_id, u16 instance, const u8 *content, u32 clen)
{
	if (!buf48 || clen > OMCI_BASELINE_CONTENT)
		return -EINVAL;
	memset(buf48, 0, OMCI_BASELINE_LEN);
	set_be16(buf48, tci);
	buf48[2] = mt;
	buf48[3] = OMCI_DEV_BASELINE;
	set_be16(buf48 + 4, class_id);
	set_be16(buf48 + 6, instance);
	if (content && clen)
		memcpy(buf48 + OMCI_HDR_LEN, content, clen);
	/* content bytes 8..39 already zero-padded; trailer at 40..43 */
	set_be32(buf48 + OMCI_HDR_LEN + OMCI_BASELINE_CONTENT, OMCI_BASELINE_TRAILER);
	set_be32(buf48 + OMCI_BASELINE_LEN - OMCI_MIC_LEN, omci_mic_baseline(buf48));
	return OMCI_BASELINE_LEN;
}

void omci_rsp_start(struct omci_rsp *rsp, const struct omci_msg *req)
{
	memset(rsp, 0, sizeof *rsp);
	rsp->tci      = req->tci;
	rsp->class_id = req->class_id;
	rsp->instance = req->instance;
	rsp->dev_id   = req->dev_id;
	rsp->extended = req->extended;
	rsp->mt = (u8)((req->mt & OMCI_MT_ACTION) | (req->ar ? OMCI_MT_AK : 0));
}

void omci_rsp_put_bytes(struct omci_rsp *rsp, const u8 *p, u32 n)
{
	u32 cap = rsp->extended ? OMCI_EXT_CONTENT_MAX : OMCI_BASELINE_CONTENT;
	if (rsp->overflow)
		return;
	if (rsp->clen + n > cap) {
		rsp->overflow = true;
		return;
	}
	if (p && n)
		memcpy(rsp->content + rsp->clen, p, n);
	rsp->clen += n;
}

void omci_rsp_put_u8(struct omci_rsp *rsp, u8 v)
{
	omci_rsp_put_bytes(rsp, &v, 1);
}

void omci_rsp_put_be16(struct omci_rsp *rsp, u16 v)
{
	u8 b[2];
	set_be16(b, v);
	omci_rsp_put_bytes(rsp, b, 2);
}

int omci_rsp_finalize(const struct omci_rsp *rsp, u8 *buf, u32 cap, u32 *out_len)
{
	if (!rsp || !buf || !out_len)
		return -EINVAL;
	if (rsp->overflow)
		return -ENOBUFS;

	if (!rsp->extended) {
		if (cap < OMCI_BASELINE_LEN)
			return -ENOBUFS;
		/* the staged content is already <= 32 B (put latched overflow); pad to 32 inside the frame */
		if (omci_frame_baseline(buf, rsp->tci, rsp->mt, rsp->class_id, rsp->instance,
					rsp->content, rsp->clen) < 0)
			return -EINVAL;
		*out_len = OMCI_BASELINE_LEN;
		return 0;
	}
	{
		u32 frame = OMCI_EXT_HDR_LEN + rsp->clen + OMCI_MIC_LEN;
		if (cap < frame)
			return -ENOBUFS;
		memset(buf, 0, frame);
		set_be16(buf, rsp->tci);
		buf[2] = rsp->mt;
		buf[3] = OMCI_DEV_EXTENDED;
		set_be16(buf + 4, rsp->class_id);
		set_be16(buf + 6, rsp->instance);
		set_be16(buf + OMCI_HDR_LEN, (u16)rsp->clen);
		if (rsp->clen)
			memcpy(buf + OMCI_EXT_HDR_LEN, rsp->content, rsp->clen);
		set_be32(buf + OMCI_EXT_HDR_LEN + rsp->clen, crc32_aal5(buf, OMCI_EXT_HDR_LEN + rsp->clen));
		*out_len = frame;
		return 0;
	}
}
